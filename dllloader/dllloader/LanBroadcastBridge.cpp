#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#include <iphlpapi.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "LoaderDetourUtils.h"
#include "LoaderWinUtils.h"
#include "LanBroadcastBridge.h"

namespace LanBroadcastBridge {
namespace {

using SendToFn = int (WSAAPI*)(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen);
using WsaGetLastErrorFn = int (WSAAPI*)();
using WsaSetLastErrorFn = void (WSAAPI*)(int iError);
using GetIpAddrTableFn = ULONG (WINAPI*)(PMIB_IPADDRTABLE pIpAddrTable, PULONG pdwSize, BOOL bOrder);

SendToFn g_origSendTo = nullptr;
WsaGetLastErrorFn g_wsaGetLastError = nullptr;
WsaSetLastErrorFn g_wsaSetLastError = nullptr;
GetIpAddrTableFn g_getIpAddrTable = nullptr;

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_stop{false};
bool g_initialized = false;

SRWLOCK g_cfgLock = SRWLOCK_INIT;
struct ParsedPeerSpec {
    uint32_t addrNbo = 0;
    uint16_t explicitPortHost = 0; // 0 = use War3 packet's destination port (e.g. 6112)
};
std::vector<ParsedPeerSpec> g_peerSpecs;

SRWLOCK g_subnetLock = SRWLOCK_INIT;
ULONGLONG g_lastSubnetRefreshTick = 0;
std::vector<uint32_t> g_cachedDirectedBroadcasts;

thread_local bool t_inFanout = false;

uint16_t HostToNet16(uint16_t v) noexcept {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

uint16_t NetToHost16(uint16_t v) noexcept {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

uint32_t HostToNet32(uint32_t v) noexcept {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

uint32_t NetToHost32(uint32_t v) noexcept {
    return HostToNet32(v);
}

bool ParseIpv4Dotted(const char* begin, const char* end, uint32_t& outAddrNbo) noexcept {
    if (!begin || !end || begin >= end) return false;
    uint32_t octets[4]{};
    int part = 0;
    const char* p = begin;
    while (p < end) {
        if (part >= 4) return false;
        if (*p < '0' || *p > '9') return false;
        uint32_t val = 0;
        int digits = 0;
        while (p < end && *p >= '0' && *p <= '9') {
            val = val * 10u + static_cast<uint32_t>(*p - '0');
            if (val > 255u || ++digits > 3) return false;
            ++p;
        }
        octets[part++] = val;
        if (p < end) {
            if (*p != '.') return false;
            ++p;
            if (p == end) return false;
        }
    }
    if (part != 4) return false;
    const uint32_t host = (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
    if (host == 0u || host == 0xFFFFFFFFu || (host >> 24) == 127u) return false;
    outAddrNbo = HostToNet32(host);
    return true;
}

using SharedLockGuard = LoaderWinUtils::ScopedSrwShared;
using ExclusiveLockGuard = LoaderWinUtils::ScopedSrwExclusive;

void InvalidateSubnetCache() noexcept {
    ExclusiveLockGuard guard(g_subnetLock);
    g_lastSubnetRefreshTick = 0;
}

void RefreshDirectedBroadcastsIfNeeded(std::vector<uint32_t>& outList) {
    outList.clear();
    if (!g_getIpAddrTable) return;

    const ULONGLONG now = GetTickCount64();
    bool cacheFresh = false;
    {
        SharedLockGuard guard(g_subnetLock);
        const ULONGLONG ttlMs = g_cachedDirectedBroadcasts.empty() ? 500ULL : 1500ULL;
        cacheFresh = (g_lastSubnetRefreshTick != 0 && (now - g_lastSubnetRefreshTick) < ttlMs);
        if (cacheFresh) {
            outList = g_cachedDirectedBroadcasts;
        }
    }
    if (cacheFresh) return;

    ULONG bufSize = 0;
    ULONG rc = g_getIpAddrTable(nullptr, &bufSize, FALSE);
    if (rc != ERROR_INSUFFICIENT_BUFFER || bufSize < sizeof(MIB_IPADDRTABLE) || bufSize > 1024u * 1024u) {
        return;
    }
    std::vector<uint8_t> raw(bufSize);
    auto* table = reinterpret_cast<PMIB_IPADDRTABLE>(raw.data());
    if (g_getIpAddrTable(table, &bufSize, FALSE) != NO_ERROR) {
        return;
    }

    std::vector<uint32_t> computed;
    computed.reserve(8);
    for (DWORD i = 0; i < table->dwNumEntries && computed.size() < 32; ++i) {
        const auto& row = table->table[i];
        // MIB_IPADDR_DISCONNECTED (0x0008) / MIB_IPADDR_DELETED (0x0040) / MIB_IPADDR_TRANSIENT (0x0080): skip inactive or tentative addresses
        if ((row.wType & (0x0008u | 0x0040u | 0x0080u)) != 0) continue;
        const uint32_t bcastNbo = ComputeDirectedBroadcastNbo(row.dwAddr, row.dwMask);
        if (bcastNbo != 0 && std::find(computed.begin(), computed.end(), bcastNbo) == computed.end()) {
            computed.push_back(bcastNbo);
        }
    }

    std::vector<uint32_t> cacheCopy = computed;
    {
        ExclusiveLockGuard guard(g_subnetLock);
        g_cachedDirectedBroadcasts = std::move(cacheCopy);
        g_lastSubnetRefreshTick = now ? now : 1ULL;
    }

    outList = std::move(computed);
}

int WSAAPI HookSendTo(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen) {
    const int origResult = g_origSendTo(s, buf, len, flags, to, tolen);
    if (!g_enabled.load(std::memory_order_relaxed) ||
        g_stop.load(std::memory_order_relaxed) ||
        t_inFanout ||
        !to ||
        tolen < static_cast<int>(sizeof(sockaddr_in)) ||
        to->sa_family != AF_INET ||
        !IsWar3LanSearchPacket(buf, len)) {
        return origResult;
    }

    const auto* sin = reinterpret_cast<const sockaddr_in*>(to);
    if (sin->sin_addr.s_addr != INADDR_BROADCAST) {
        return origResult;
    }

    const int savedWsaError = g_wsaGetLastError ? g_wsaGetLastError() : 0;
    const DWORD savedWinError = GetLastError();
    t_inFanout = true;
    try {
        const uint16_t origPortNbo = sin->sin_port;
        const uint16_t origPortHost = NetToHost16(origPortNbo);

        std::vector<Endpoint> targets;
        targets.reserve(64);

        auto addUniqueTarget = [&](uint32_t addrNbo, uint16_t portNbo) {
            if (addrNbo == 0 || addrNbo == INADDR_BROADCAST || portNbo == 0) return;
            for (const auto& existing : targets) {
                if (existing.addrNbo == addrNbo && existing.portNbo == portNbo) return;
            }
            if (targets.size() < 64) {
                targets.push_back(Endpoint{ addrNbo, portNbo });
            }
        };

        std::vector<uint32_t> subnetBcasts;
        RefreshDirectedBroadcastsIfNeeded(subnetBcasts);
        for (uint32_t bcastNbo : subnetBcasts) {
            addUniqueTarget(bcastNbo, origPortNbo);
        }

        {
            SharedLockGuard guard(g_cfgLock);
            for (const auto& peer : g_peerSpecs) {
                const uint16_t pHost = peer.explicitPortHost != 0 ? peer.explicitPortHost : (origPortHost != 0 ? origPortHost : 6112u);
                addUniqueTarget(peer.addrNbo, HostToNet16(pHost));
            }
        }

        bool subnetSendFailed = false;
        for (const auto& ep : targets) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_addr.s_addr = ep.addrNbo;
            dst.sin_port = ep.portNbo;
            if (g_origSendTo(s, buf, len, flags, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst)) == SOCKET_ERROR && g_wsaGetLastError) {
                const int wsaErr = g_wsaGetLastError();
                if (wsaErr == WSAENETDOWN || wsaErr == WSAENETUNREACH || wsaErr == WSAEADDRNOTAVAIL) {
                    subnetSendFailed = true;
                }
            }
        }
        if (subnetSendFailed) {
            InvalidateSubnetCache();
        }
    } catch (...) {
    }
    t_inFanout = false;

    if (g_wsaSetLastError) g_wsaSetLastError(savedWsaError);
    SetLastError(savedWinError);
    return origResult;
}

} // namespace

bool ParsePeerEndpoint(const std::string& text, uint16_t defaultPortHost, Endpoint& out) noexcept {
    out = Endpoint{};
    const std::string trimmed = LanBroadcastSettings::TrimAscii(text);
    if (trimmed.empty() || trimmed.size() > 128) return false;

    const char* begin = trimmed.data();
    const char* end = begin + trimmed.size();
    const char* colon = static_cast<const char*>(std::memchr(begin, ':', trimmed.size()));

    uint32_t addrNbo = 0;
    uint16_t portHost = defaultPortHost;
    if (colon != nullptr) {
        if (!ParseIpv4Dotted(begin, colon, addrNbo)) return false;
        const char* p = colon + 1;
        if (p >= end) return false;
        uint32_t parsedPort = 0;
        int digits = 0;
        while (p < end) {
            if (*p < '0' || *p > '9') return false;
            parsedPort = parsedPort * 10u + static_cast<uint32_t>(*p - '0');
            if (parsedPort > 65535u || ++digits > 5) return false;
            ++p;
        }
        if (parsedPort == 0) return false;
        portHost = static_cast<uint16_t>(parsedPort);
    } else {
        if (!ParseIpv4Dotted(begin, end, addrNbo)) return false;
    }

    out.addrNbo = addrNbo;
    out.portNbo = HostToNet16(portHost);
    return true;
}

bool IsWar3LanSearchPacket(const char* buf, int len) noexcept {
    return buf != nullptr &&
           len >= 4 &&
           static_cast<uint8_t>(buf[0]) == 0xF7u &&
           static_cast<uint8_t>(buf[1]) == 0x2Fu;
}

uint32_t ComputeDirectedBroadcastNbo(uint32_t addrNbo, uint32_t maskNbo) noexcept {
    const uint32_t addrHost = NetToHost32(addrNbo);
    const uint32_t maskHost = NetToHost32(maskNbo);
    if (addrHost == 0u || maskHost == 0u || maskHost == 0xFFFFFFFFu) return 0u;
    const uint32_t firstOctet = addrHost >> 24;
    if (firstOctet == 127u || firstOctet >= 224u) return 0u; // Loopback / Multicast / Reserved
    if ((addrHost >> 16) == 0xA9FEu) return 0u;              // 169.254.0.0/16 APIPA

    // Require a valid contiguous or non-trivial host mask
    const uint32_t bcastHost = addrHost | (~maskHost);
    if (bcastHost == 0xFFFFFFFFu || bcastHost == addrHost) return 0u;
    return HostToNet32(bcastHost);
}

void UpdateConfig(const LanBroadcastSettings& settings) {
    std::vector<ParsedPeerSpec> specs;
    specs.reserve(settings.peerIps.size());
    for (const auto& entry : settings.peerIps) {
        Endpoint ep{};
        if (ParsePeerEndpoint(entry, 0, ep) && ep.addrNbo != 0) {
            ParsedPeerSpec spec{ ep.addrNbo, NetToHost16(ep.portNbo) };
            bool duplicate = false;
            for (const auto& existing : specs) {
                if (existing.addrNbo == spec.addrNbo && existing.explicitPortHost == spec.explicitPortHost) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate && specs.size() < 64) {
                specs.push_back(spec);
            }
        }
    }

    {
        ExclusiveLockGuard guard(g_cfgLock);
        g_peerSpecs = std::move(specs);
    }

    {
        ExclusiveLockGuard guard(g_subnetLock);
        g_lastSubnetRefreshTick = 0; // Force fresh adapter scan on next search packet
    }

    g_enabled.store(settings.enhance && !g_stop.load(std::memory_order_relaxed), std::memory_order_release);
}

const char* Initialize(const LanBroadcastSettings& initial) {
    UpdateConfig(initial);
    if (g_initialized) return nullptr;

    HMODULE ws2 = GetModuleHandleW(L"ws2_32.dll");
    if (!ws2) ws2 = LoadLibraryW(L"ws2_32.dll");
    if (!ws2) {
        g_enabled.store(false, std::memory_order_release);
        return "ws2_32.dll is not available for LAN broadcast enhancement.";
    }

    g_origSendTo = reinterpret_cast<SendToFn>(GetProcAddress(ws2, "sendto"));
    g_wsaGetLastError = reinterpret_cast<WsaGetLastErrorFn>(GetProcAddress(ws2, "WSAGetLastError"));
    g_wsaSetLastError = reinterpret_cast<WsaSetLastErrorFn>(GetProcAddress(ws2, "WSASetLastError"));
    if (!g_origSendTo) {
        g_enabled.store(false, std::memory_order_release);
        return "ws2_32!sendto could not be resolved.";
    }

    HMODULE iphlp = GetModuleHandleW(L"iphlpapi.dll");
    if (!iphlp) iphlp = LoadLibraryW(L"iphlpapi.dll");
    if (iphlp) {
        g_getIpAddrTable = reinterpret_cast<GetIpAddrTableFn>(GetProcAddress(iphlp, "GetIpAddrTable"));
    }

    if (LoaderDetourUtils::AttachOne(reinterpret_cast<void*&>(g_origSendTo), reinterpret_cast<void*>(HookSendTo)) != NO_ERROR) {
        g_enabled.store(false, std::memory_order_release);
        return "Cannot attach LAN broadcast sendto hook.";
    }

    g_initialized = true;
    return nullptr;
}

void RequestStop() noexcept {
    g_stop.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
}

} // namespace LanBroadcastBridge

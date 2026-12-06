#include "../../dllloader/dllloader/LanBroadcastBridge.cpp"
#include <iostream>
#include <string>
#include <vector>

namespace {

ULONG WINAPI MockGetIpAddrTable(PMIB_IPADDRTABLE pTable, PULONG pdwSize, BOOL) {
    constexpr DWORD kCount = 4;
    const ULONG needed = static_cast<ULONG>(sizeof(MIB_IPADDRTABLE) + (kCount - 1) * sizeof(MIB_IPADDRROW));
    if (!pTable || !pdwSize || *pdwSize < needed) {
        if (pdwSize) *pdwSize = needed;
        return ERROR_INSUFFICIENT_BUFFER;
    }
    *pdwSize = needed;
    std::memset(pTable, 0, needed);
    pTable->dwNumEntries = kCount;

    // 0: Radmin VPN 26.45.67.89 / 255.0.0.0 (active) -> 26.255.255.255
    pTable->table[0].dwAddr = LanBroadcastBridge::HostToNet32(0x1A2D4359u);
    pTable->table[0].dwMask = LanBroadcastBridge::HostToNet32(0xFF000000u);
    pTable->table[0].wType = 0x0001u;

    // 1: Disconnected 10.0.0.5 / 255.0.0.0 -> skipped due to MIB_IPADDR_DISCONNECTED (0x0008)
    pTable->table[1].dwAddr = LanBroadcastBridge::HostToNet32(0x0A000005u);
    pTable->table[1].dwMask = LanBroadcastBridge::HostToNet32(0xFF000000u);
    pTable->table[1].wType = 0x0008u;

    // 2: APIPA 169.254.12.34 / 255.255.0.0 -> skipped
    pTable->table[2].dwAddr = LanBroadcastBridge::HostToNet32(0xA9FE0C22u);
    pTable->table[2].dwMask = LanBroadcastBridge::HostToNet32(0xFFFF0000u);
    pTable->table[2].wType = 0x0001u;

    // 3: LAN 192.168.1.50 / 255.255.255.0 -> 192.168.1.255
    pTable->table[3].dwAddr = LanBroadcastBridge::HostToNet32(0xC0A80132u);
    pTable->table[3].dwMask = LanBroadcastBridge::HostToNet32(0xFFFFFF00u);
    pTable->table[3].wType = 0x0001u;

    return NO_ERROR;
}

bool RecvWithTimeout(SOCKET sock, char* buf, int cap, int& outLen) {
    outLen = 0;
    fd_set rfds{};
    FD_ZERO(&rfds);
    FD_SET(sock, &rfds);
    timeval tv{ 0, 50000 }; // 50 ms
    int ready = ::select(0, &rfds, nullptr, nullptr, &tv);
    if (ready <= 0) return false;
    sockaddr_in from{};
    int fromLen = sizeof(from);
    int n = ::recvfrom(sock, buf, cap, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
    if (n <= 0) return false;
    outLen = n;
    return true;
}

} // namespace

int main() {
    std::cout << std::unitbuf;
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
        if (!ok) ++failures;
    };

    WSADATA wsa{};
    check(WSAStartup(MAKEWORD(2, 2), &wsa) == 0, "WSAStartup initializes Winsock 2.2");

    // 1. ParsePeerEndpoint validation
    LanBroadcastBridge::Endpoint ep{};
    check(LanBroadcastBridge::ParsePeerEndpoint("  26.12.34.56  ", 6112, ep) &&
          ep.addrNbo == LanBroadcastBridge::HostToNet32(0x1A0C2238u) &&
          ep.portNbo == LanBroadcastBridge::HostToNet16(6112),
        "ParsePeerEndpoint parses trimmed IPv4 with default port");
    check(LanBroadcastBridge::ParsePeerEndpoint("100.64.0.10:6115", 6112, ep) &&
          ep.addrNbo == LanBroadcastBridge::HostToNet32(0x6440000Au) &&
          ep.portNbo == LanBroadcastBridge::HostToNet16(6115),
        "ParsePeerEndpoint parses explicit custom UDP port");
    check(!LanBroadcastBridge::ParsePeerEndpoint("127.0.0.1", 6112, ep) &&
          !LanBroadcastBridge::ParsePeerEndpoint("0.0.0.0", 6112, ep) &&
          !LanBroadcastBridge::ParsePeerEndpoint("255.255.255.255", 6112, ep) &&
          !LanBroadcastBridge::ParsePeerEndpoint("26.1.2.3:0", 6112, ep) &&
          !LanBroadcastBridge::ParsePeerEndpoint("26.1.2.3:65536", 6112, ep) &&
          !LanBroadcastBridge::ParsePeerEndpoint("26.999.1.1", 6112, ep) &&
          !LanBroadcastBridge::ParsePeerEndpoint("not-an-ip", 6112, ep),
        "ParsePeerEndpoint rejects loopback, 0.0.0.0, limited broadcast, invalid octets, and out-of-range ports");

    // 2. ComputeDirectedBroadcastNbo validation
    check(LanBroadcastBridge::ComputeDirectedBroadcastNbo(
              LanBroadcastBridge::HostToNet32(0x1A010203u),
              LanBroadcastBridge::HostToNet32(0xFF000000u)) == LanBroadcastBridge::HostToNet32(0x1AFFFFFFu),
        "ComputeDirectedBroadcastNbo computes 26.255.255.255 for Radmin VPN 26.0.0.0/8");
    check(LanBroadcastBridge::ComputeDirectedBroadcastNbo(
              LanBroadcastBridge::HostToNet32(0xC0A80132u),
              LanBroadcastBridge::HostToNet32(0xFFFFFF00u)) == LanBroadcastBridge::HostToNet32(0xC0A801FFu),
        "ComputeDirectedBroadcastNbo computes 192.168.1.255 for 192.168.1.0/24");
    check(LanBroadcastBridge::ComputeDirectedBroadcastNbo(
              LanBroadcastBridge::HostToNet32(0x7F000001u),
              LanBroadcastBridge::HostToNet32(0xFF000000u)) == 0u &&
          LanBroadcastBridge::ComputeDirectedBroadcastNbo(
              LanBroadcastBridge::HostToNet32(0xA9FE0102u),
              LanBroadcastBridge::HostToNet32(0xFFFF0000u)) == 0u &&
          LanBroadcastBridge::ComputeDirectedBroadcastNbo(
              LanBroadcastBridge::HostToNet32(0x1A010203u),
              LanBroadcastBridge::HostToNet32(0xFFFFFFFFu)) == 0u,
        "ComputeDirectedBroadcastNbo skips loopback, APIPA 169.254/16, and /32 host masks");

    // 3. Packet signature & adapter refresh cache test
    const char searchPkt[16] = {
        '\xF7', '\x2F', '\x10', '\x00', 'P', 'X', '3', 'W',
        '\x1B', '\x00', '\x00', '\x00', '\x00', '\x00', '\x00', '\x00'
    };
    const char otherPkt[8] = { '\xF7', '\x30', '\x08', '\x00', 1, 2, 3, 4 };
    check(LanBroadcastBridge::IsWar3LanSearchPacket(searchPkt, sizeof(searchPkt)) &&
          !LanBroadcastBridge::IsWar3LanSearchPacket(otherPkt, sizeof(otherPkt)) &&
          !LanBroadcastBridge::IsWar3LanSearchPacket(searchPkt, 3),
        "IsWar3LanSearchPacket matches only W3GS_SEARCHGAME (0xF7 0x2F) packets >= 4 bytes");

    LanBroadcastSettings initCfg{};
    initCfg.enhance = false;
    check(LanBroadcastBridge::Initialize(initCfg) == nullptr, "LanBroadcastBridge::Initialize attaches Detour onto ws2_32!sendto");

    LanBroadcastBridge::g_getIpAddrTable = &MockGetIpAddrTable;
    LanBroadcastBridge::g_lastSubnetRefreshTick = 0;
    std::vector<uint32_t> bcasts;
    LanBroadcastBridge::RefreshDirectedBroadcastsIfNeeded(bcasts);
    check(bcasts.size() == 2 &&
          bcasts[0] == LanBroadcastBridge::HostToNet32(0x1AFFFFFFu) &&
          bcasts[1] == LanBroadcastBridge::HostToNet32(0xC0A801FFu),
        "RefreshDirectedBroadcastsIfNeeded filters disconnected/APIPA adapters and caches active subnet broadcasts");

    // 3b. Round 24: Verify MIB_IPADDR_TRANSIENT (0x0080) exclusion and InvalidateSubnetCache fast recovery
    auto transientMock = [](PMIB_IPADDRTABLE pTable, PULONG pdwSize, BOOL) -> ULONG {
        constexpr DWORD kCount = 2;
        const ULONG needed = static_cast<ULONG>(sizeof(MIB_IPADDRTABLE) + (kCount - 1) * sizeof(MIB_IPADDRROW));
        if (!pTable || !pdwSize || *pdwSize < needed) {
            if (pdwSize) *pdwSize = needed;
            return ERROR_INSUFFICIENT_BUFFER;
        }
        *pdwSize = needed;
        std::memset(pTable, 0, needed);
        pTable->dwNumEntries = kCount;
        // 0: Transient DAD VPN IP (0x0080) -> skipped
        pTable->table[0].dwAddr = LanBroadcastBridge::HostToNet32(0x64400102u);
        pTable->table[0].dwMask = LanBroadcastBridge::HostToNet32(0xFFC00000u);
        pTable->table[0].wType = 0x0080u;
        // 1: Ready VPN IP 100.64.5.6 / 255.192.0.0 -> 100.127.255.255
        pTable->table[1].dwAddr = LanBroadcastBridge::HostToNet32(0x64400506u);
        pTable->table[1].dwMask = LanBroadcastBridge::HostToNet32(0xFFC00000u);
        pTable->table[1].wType = 0x0001u;
        return NO_ERROR;
    };
    LanBroadcastBridge::g_getIpAddrTable = transientMock;
    LanBroadcastBridge::InvalidateSubnetCache();
    bcasts.clear();
    LanBroadcastBridge::RefreshDirectedBroadcastsIfNeeded(bcasts);
    check(bcasts.size() == 1 && bcasts[0] == LanBroadcastBridge::HostToNet32(0x647FFFFFu),
        "Round 24 InvalidateSubnetCache + RefreshDirectedBroadcastsIfNeeded skips transient DAD adapters and refreshes active VPN subnet immediately");

    // 4. Live loopback UDP socket test through real detoured ws2_32!sendto (zero external network traffic)
    LanBroadcastBridge::g_getIpAddrTable = nullptr;
    LanBroadcastBridge::g_cachedDirectedBroadcasts.clear();
    LanBroadcastBridge::g_lastSubnetRefreshTick = GetTickCount64();

    SOCKET peerSock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    SOCKET senderSock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    check(peerSock != INVALID_SOCKET && senderSock != INVALID_SOCKET, "Loopback UDP test sockets created");

    sockaddr_in loopBind{};
    loopBind.sin_family = AF_INET;
    loopBind.sin_addr.s_addr = LanBroadcastBridge::HostToNet32(0x7F000001u);
    loopBind.sin_port = 0;
    check(::bind(peerSock, reinterpret_cast<const sockaddr*>(&loopBind), sizeof(loopBind)) == 0 &&
          ::bind(senderSock, reinterpret_cast<const sockaddr*>(&loopBind), sizeof(loopBind)) == 0,
        "Loopback UDP test sockets bound to 127.0.0.1:0");

    sockaddr_in peerBound{};
    int peerBoundLen = sizeof(peerBound);
    ::getsockname(peerSock, reinterpret_cast<sockaddr*>(&peerBound), &peerBoundLen);
    const uint16_t peerPortHost = LanBroadcastBridge::NetToHost16(peerBound.sin_port);

    AcquireSRWLockExclusive(&LanBroadcastBridge::g_cfgLock);
    LanBroadcastBridge::g_peerSpecs = { { LanBroadcastBridge::HostToNet32(0x7F000001u), peerPortHost } };
    ReleaseSRWLockExclusive(&LanBroadcastBridge::g_cfgLock);

    sockaddr_in limitedBcast{};
    limitedBcast.sin_family = AF_INET;
    limitedBcast.sin_addr.s_addr = INADDR_BROADCAST;
    limitedBcast.sin_port = peerBound.sin_port;

    char recvBuf[64]{};
    int recvLen = 0;

    // Disabled -> no fan-out
    LanBroadcastBridge::g_enabled.store(false);
    ::sendto(senderSock, searchPkt, sizeof(searchPkt), 0, reinterpret_cast<const sockaddr*>(&limitedBcast), sizeof(limitedBcast));
    check(!RecvWithTimeout(peerSock, recvBuf, sizeof(recvBuf), recvLen),
        "Disabled LanBroadcastEnhance passes sendto through without unicast/directed-broadcast fan-out");

    // Enabled -> non-W3GS_SEARCHGAME packet not fanned out
    LanBroadcastBridge::g_enabled.store(true);
    ::sendto(senderSock, otherPkt, sizeof(otherPkt), 0, reinterpret_cast<const sockaddr*>(&limitedBcast), sizeof(limitedBcast));
    check(!RecvWithTimeout(peerSock, recvBuf, sizeof(recvBuf), recvLen),
        "Enabled LanBroadcastEnhance ignores non-W3GS_SEARCHGAME UDP broadcasts");

    // Enabled -> W3GS_SEARCHGAME packet IS fanned out to peer endpoint, while preserving original error codes
    WSASetLastError(10013);
    const int sendRc = ::sendto(senderSock, searchPkt, sizeof(searchPkt), 0, reinterpret_cast<const sockaddr*>(&limitedBcast), sizeof(limitedBcast));
    const int afterWsaErr = WSAGetLastError();
    check(RecvWithTimeout(peerSock, recvBuf, sizeof(recvBuf), recvLen) &&
          recvLen == sizeof(searchPkt) &&
          std::memcmp(recvBuf, searchPkt, sizeof(searchPkt)) == 0,
        "Enabled LanBroadcastEnhance fans out W3GS_SEARCHGAME (0xF7 0x2F) to configured peer endpoint over real ws2_32!sendto");
    check(sendRc == SOCKET_ERROR && afterWsaErr != 0,
        "HookSendTo preserves original sendto return value and WSAGetLastError from the primary broadcast call");

    LanBroadcastBridge::RequestStop();
    ::closesocket(senderSock);
    ::closesocket(peerSock);
    WSACleanup();
    return failures ? 1 : 0;
}

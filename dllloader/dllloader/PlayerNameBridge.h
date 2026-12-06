#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>
#include "AssistGameMemory.h"
#include "AssistSourceHooks.h"
#include "JapiEmbeddedRuntime.h"
#include "LoaderWinUtils.h"
#include "WarcraftTextInput.h"
#if defined(DLLLOADER_EXPORTS)
#include "LoaderDetourUtils.h"
#endif

namespace PlayerNameBridge {

constexpr DWORD kRegistryConfig = 0xBB8080;
constexpr DWORD kGetConfigString = 0x023E60;
constexpr DWORD kSetConfigString = 0x025930;
constexpr DWORD kSaveSlot = 0x025550;
constexpr DWORD kStartGame = 0x283320;
constexpr DWORD kGetPlayerName = 0x24A890;
constexpr DWORD kSetPlayerName = 0x051310;
constexpr DWORD kGameWar3 = 0xBE4238;

constexpr uint32_t kSlotUserBnet = 0x40;
constexpr uint32_t kSlotUserLocal = 0x41;
constexpr uint32_t kSlotCampaignProfile = 0x49;
constexpr size_t kMaxUtf8NameBytes = 31;

// On x86, __thiscall(ecx, stack...) is ABI-identical to __fastcall(ecx, unused edx, stack...).
using GetConfigStringFn = uint32_t(__fastcall*)(uintptr_t self, uintptr_t edx, uint32_t slot, char* outBuf, uint32_t maxLen);
using SetConfigStringFn = uint32_t(__fastcall*)(uintptr_t self, uintptr_t edx, uint32_t slot, const char* value);
using SaveSlotFn = uint32_t(__fastcall*)(uintptr_t self, uintptr_t edx, uint32_t slot);
using StartGameFn = uint32_t(__fastcall*)(
    const char* gameName, uintptr_t edx, const char* mapPath,
    uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6,
    char* playerName, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11);
using GetPlayerNameFn = const char*(__fastcall*)(uintptr_t cPlayer, uintptr_t edx, int fallbackToDefault);
using SetPlayerNameFn = void(__fastcall*)(uintptr_t cPlayer, uintptr_t edx, const char* name);

namespace Detail {
inline SRWLOCK g_lock = SRWLOCK_INIT;
inline SRWLOCK g_installLock = SRWLOCK_INIT;
inline std::string g_activeName;
inline WfeSource::GameImage g_image{};
inline bool g_hooksInstalled = false;
inline bool g_writeRegistryEnabled = true;

inline GetConfigStringFn g_getConfigString = nullptr;
inline SetConfigStringFn g_setConfigString = nullptr;
inline SaveSlotFn g_saveSlot = nullptr;
inline StartGameFn g_startGame = nullptr;
inline GetPlayerNameFn g_getPlayerName = nullptr;
inline SetPlayerNameFn g_setPlayerName = nullptr;

inline std::string_view TrimWhitespaceView(std::string_view text) noexcept {
    size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t' || text[start] == '\r' || text[start] == '\n' || text[start] == '\0')) ++start;
    size_t end = text.size();
    while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n' || text[end - 1] == '\0')) --end;
    return text.substr(start, end - start);
}

inline std::string TrimWhitespace(const std::string& text) {
    return std::string(TrimWhitespaceView(text));
}

inline bool IsValidUtf8(std::string_view text) noexcept {
    return !text.empty() && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0) > 0;
}

inline std::string ClampUtf8(const std::string& text, size_t maxBytes = kMaxUtf8NameBytes) {
    return text.substr(0, LoaderWinUtils::ClampUtf8Len(text.data(), text.size(), maxBytes));
}

inline bool HasCorruptedQuestionMarks(std::string_view text) noexcept {
    if (text.empty()) return true;
    for (unsigned char c : text) {
        if (c != '?' && c != ' ' && c != '\t') {
            return false;
        }
    }
    return true;
}

inline bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && _strnicmp(a.data(), b.data(), a.size()) == 0;
}

inline bool IsDefaultPlaceholder(std::string_view text) noexcept {
    const std::string_view trimmed = TrimWhitespaceView(text);
    if (trimmed.empty()) return true;
    if (HasCorruptedQuestionMarks(trimmed)) return true;
    if (!IsValidUtf8(trimmed)) return true;
    return trimmed == u8"填入ID" ||
           trimmed == u8"請輸入玩家名稱" ||
           trimmed == u8"本地玩家" ||
           trimmed == u8"局域网玩家" ||
           trimmed == u8"本地玩家1" ||
           EqualsIgnoreCaseAscii(trimmed, "Local Player") ||
           EqualsIgnoreCaseAscii(trimmed, "LOCAL_PLAYER") ||
           EqualsIgnoreCaseAscii(trimmed, "WorldEdit");
}

inline void CopyUtf8ToBuffer(const std::string& src, char* dst, size_t maxLen) {
    if (!dst || maxLen == 0) return;
    if (maxLen == 1) {
        dst[0] = '\0';
        return;
    }
    const std::string clamped = ClampUtf8(src, maxLen - 1);
    std::memcpy(dst, clamped.data(), clamped.size());
    dst[clamped.size()] = '\0';
}

inline void WriteRegistryUserLocalUtf8(const std::string& utf8Name) {
    if (!g_writeRegistryEnabled || utf8Name.empty()) return;
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Blizzard Entertainment\\Warcraft III\\String",
            0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    std::vector<BYTE> bytes(utf8Name.begin(), utf8Name.end());
    bytes.push_back(0);
    RegSetValueExW(hKey, L"userlocal", 0, REG_BINARY, bytes.data(), static_cast<DWORD>(bytes.size()));
    RegCloseKey(hKey);
}

inline std::string ReadRegistryUserLocalUtf8() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Blizzard Entertainment\\Warcraft III\\String",
            0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return {};
    }
    DWORD type = 0;
    DWORD size = 0;
    std::string result;
    if (RegQueryValueExW(hKey, L"userlocal", nullptr, &type, nullptr, &size) == ERROR_SUCCESS && size > 0 && size <= 512) {
        if (type == REG_BINARY) {
            std::vector<char> buf(size, '\0');
            DWORD actualType = 0;
            DWORD actualSize = size;
            if (RegQueryValueExW(hKey, L"userlocal", nullptr, &actualType, reinterpret_cast<LPBYTE>(buf.data()), &actualSize) == ERROR_SUCCESS &&
                actualType == REG_BINARY) {
                const size_t bound = (std::min)(static_cast<size_t>(actualSize), buf.size());
                size_t len = 0;
                while (len < bound && buf[len] != '\0') ++len;
                std::string candidate = TrimWhitespace(std::string(buf.data(), len));
                if (!IsDefaultPlaceholder(candidate)) result = ClampUtf8(candidate);
            }
        } else if (type == REG_SZ || type == REG_EXPAND_SZ) {
            wchar_t wbuf[260]{};
            DWORD actualSize = sizeof(wbuf) - sizeof(wchar_t);
            if (RegGetValueW(hKey, nullptr, L"userlocal", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                    nullptr, wbuf, &actualSize) == ERROR_SUCCESS) {
                wbuf[_countof(wbuf) - 1] = L'\0';
                std::string candidate = TrimWhitespace(LoaderWinUtils::WideToUtf8(wbuf));
                if (!IsDefaultPlaceholder(candidate)) result = ClampUtf8(candidate);
            }
        }
    }
    RegCloseKey(hKey);
    return result;
}

inline std::string ReadEverConfigFile(const std::filesystem::path& cfgPath) {
    std::ifstream file(cfgPath, std::ios::binary);
    if (!file.is_open()) return {};
    std::string line;
    bool inMapTest = false;
    while (std::getline(file, line)) {
        const std::string trimmed = TrimWhitespace(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') continue;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            inMapTest = (_stricmp(trimmed.c_str(), "[MapTest]") == 0);
            continue;
        }
        if (!inMapTest) continue;
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = TrimWhitespace(trimmed.substr(0, eq));
        if (_stricmp(key.c_str(), "UserName") == 0) {
            const std::string val = TrimWhitespace(trimmed.substr(eq + 1));
            if (!IsDefaultPlaceholder(val)) return ClampUtf8(val);
        }
    }
    return {};
}

inline std::string ReadEverConfigUserName(const std::string& basePath) {
    if (basePath.empty()) return {};
    std::wstring wideBase = JapiEmbeddedRuntime::NormalizeDriveRootPath(LoaderWinUtils::Utf8ToWide(basePath));
    if (wideBase.empty()) return {};

    const std::filesystem::path baseDir(wideBase);
    std::error_code ec;
    const bool hasExternalYdwe =
        std::filesystem::exists(baseDir / L"war3launch" / L"bin" / L"YDWEConfig.exe", ec) &&
        std::filesystem::exists(baseDir / L"war3launch" / L"bin" / L"ydbase.dll", ec) &&
        std::filesystem::exists(baseDir / L"war3launch" / L"plugin" / L"warcraft3" / L"yd_loader.dll", ec);

    std::vector<std::filesystem::path> candidates;
    if (hasExternalYdwe) {
        candidates.push_back(baseDir / L"war3launch" / L"bin" / L"EverConfig.cfg");
        candidates.push_back(JapiEmbeddedRuntime::GetRuntimeDirectory(wideBase) / L"bin" / L"EverConfig.cfg");
    } else {
        candidates.push_back(JapiEmbeddedRuntime::GetRuntimeDirectory(wideBase) / L"bin" / L"EverConfig.cfg");
        candidates.push_back(baseDir / L"war3launch" / L"bin" / L"EverConfig.cfg");
    }
    candidates.push_back(baseDir / L"EverConfig.cfg");

    for (const auto& candidate : candidates) {
        std::string found = ReadEverConfigFile(candidate);
        if (!found.empty()) return found;
    }
    return {};
}

inline void SetActiveNameLocked(const std::string& utf8Name) {
    g_activeName = ClampUtf8(TrimWhitespace(utf8Name));
}

inline std::string GetActiveNameCopy() {
    LoaderWinUtils::ScopedSrwShared guard(g_lock);
    return g_activeName;
}

inline bool IsSinglePlayerNonReplay(const WfeSource::GameImage& image) {
    using namespace WfeSource;
    if (!image.base) return false;
    uintptr_t tls = Memory::FastValue<uintptr_t>(image.Address(0xBE3740, sizeof(uintptr_t)));
    if (!tls) {
        DWORD tlsIdx = 0;
        if (Memory::FastRead(image.Address(0xBB8628, sizeof(DWORD)), tlsIdx) && tlsIdx != TLS_OUT_OF_INDEXES) {
            tls = reinterpret_cast<uintptr_t>(TlsGetValue(tlsIdx));
        }
    }
    if (!tls) return false;
    const uintptr_t node = Memory::FastValue<uintptr_t>(Memory::Add(tls, 0x34));
    const uintptr_t container = Memory::FastValue<uintptr_t>(Memory::Add(node, 0x10));
    const uintptr_t netData = Memory::FastValue<uintptr_t>(Memory::Add(container, 0x08));
    if (!netData) return false;
    uint32_t mode = 0, replay = 0;
    if (!Memory::FastRead(Memory::Add(netData, 0x2288), mode) || mode != 0x4C4F4F50u) return false;
    if (!Memory::FastRead(Memory::Add(netData, 0x610), replay) || replay == 1u) return false;
    return true;
}

inline uintptr_t LocalHumanPlayer(const WfeSource::GameImage& image) {
    using namespace WfeSource;
    if (!IsSinglePlayerNonReplay(image)) return 0;
    const auto gw = Memory::FastValue<uintptr_t>(image.Address(kGameWar3, sizeof(uintptr_t)));
    if (!gw) return 0;
    uint16_t slot = 0xFFFF;
    if (!Memory::FastRead(Memory::Add(gw, 0x28), slot) || slot >= 16) return 0;
    const auto player = Memory::FastValue<uintptr_t>(Memory::Add(gw, 0x58 + static_cast<size_t>(slot) * 4));
    uint32_t probe = 0;
    if (!player || !Memory::FastRead(Memory::Add(player, 0x270), probe)) return 0;
    // +0x268 == 0 indicates a User/Human controller (as opposed to Computer).
    if (Memory::FastValue<uint32_t>(player + 0x268) != 0) return 0;
    return player;
}

inline void ApplyToGameStructures(const WfeSource::GameImage& image, const std::string& name) {
    using namespace WfeSource;
    if (!image.base || name.empty()) return;

    // 1. Update CRegistryConfig in-memory slots 0x41 ("userlocal") and 0x40 ("userbnet").
    const auto regConfig = Memory::Value<uintptr_t>(image.Address(kRegistryConfig, sizeof(uintptr_t)));
    if (regConfig) {
        if (g_setConfigString) {
            g_setConfigString(regConfig, 0, kSlotUserLocal, name.c_str());
            g_setConfigString(regConfig, 0, kSlotUserBnet, name.c_str());
        } else {
            for (uint32_t slot : {kSlotUserLocal, kSlotUserBnet}) {
                const uintptr_t slotBuf = Memory::Add(regConfig, static_cast<size_t>(slot) * 0x104 + 4);
                if (Memory::Range(slotBuf, 0x40, Memory::Writable)) {
                    CopyUtf8ToBuffer(name, reinterpret_cast<char*>(slotBuf), 0x40);
                }
            }
        }
    }

    // 2. Update active in-game local human CPlayer name only if it is currently empty or a default/corrupted placeholder,
    // preserving JASS SetPlayerName changes and multiplayer LAN synchronization across peers.
    if (const auto localPlayer = LocalHumanPlayer(image)) {
        const char* existing = g_getPlayerName ? g_getPlayerName(localPlayer, 0, 1) : nullptr;
        char existingBuf[65]{};
        size_t existingLen = 0;
        const std::string current = (existing && Memory::FastReadCString(reinterpret_cast<uintptr_t>(existing), existingBuf, sizeof(existingBuf), existingLen))
            ? std::string(existingBuf, existingLen)
            : std::string();
        if ((current.empty() || IsDefaultPlaceholder(current)) &&
            g_setPlayerName && Memory::Range(localPlayer + 0x24, 0x10, Memory::Writable)) {
            g_setPlayerName(localPlayer + 0x24, 0, name.c_str());
        }
    }
}

inline uint32_t __fastcall GetConfigStringHook(uintptr_t self, uintptr_t edx, uint32_t slot, char* outBuf, uint32_t maxLen) {
    const uint32_t result = g_getConfigString ? g_getConfigString(self, edx, slot, outBuf, maxLen) : 0;
    if (!outBuf || maxLen <= 1) return result;
    if (slot != kSlotUserLocal && slot != kSlotUserBnet && slot != kSlotCampaignProfile) return result;
    const std::string active = GetActiveNameCopy();
    if (active.empty()) return result;

    if (slot == kSlotUserLocal || slot == kSlotUserBnet) {
        const std::string current = (result && outBuf[0]) ? std::string(outBuf, strnlen(outBuf, maxLen)) : std::string();
        if (current.empty() || IsDefaultPlaceholder(current)) {
            CopyUtf8ToBuffer(active, outBuf, maxLen);
            const uintptr_t slotBuf = WfeSource::Memory::Add(self, static_cast<size_t>(slot) * 0x104 + 4);
            if (WfeSource::Memory::Range(slotBuf, 0x40, WfeSource::Memory::Writable)) {
                CopyUtf8ToBuffer(active, reinterpret_cast<char*>(slotBuf), 0x40);
            }
            return 1;
        }
    } else if (slot == kSlotCampaignProfile) {
        const std::string current = (result && outBuf[0]) ? std::string(outBuf, strnlen(outBuf, maxLen)) : std::string();
        if (current.empty() || HasCorruptedQuestionMarks(current) || !IsValidUtf8(current)) {
            CopyUtf8ToBuffer(active, outBuf, maxLen);
            return 1;
        }
    }
    return result;
}

inline uint32_t __fastcall SetConfigStringHook(uintptr_t self, uintptr_t edx, uint32_t slot, const char* value) {
    if (slot == kSlotUserLocal) {
        const std::string incoming = value ? TrimWhitespace(std::string(value, strnlen(value, 255))) : std::string();
        if (!incoming.empty() && !IsDefaultPlaceholder(incoming)) {
            std::string published;
            {
                LoaderWinUtils::ScopedSrwExclusive guard(g_lock);
                SetActiveNameLocked(incoming);
                published = g_activeName;
            }
            WriteRegistryUserLocalUtf8(published);
            return g_setConfigString ? g_setConfigString(self, edx, slot, published.c_str()) : 0;
        }
        const std::string active = GetActiveNameCopy();
        if (!active.empty()) {
            return g_setConfigString ? g_setConfigString(self, edx, slot, active.c_str()) : 0;
        }
    }
    return g_setConfigString ? g_setConfigString(self, edx, slot, value) : 0;
}

inline uint32_t __fastcall SaveSlotHook(uintptr_t self, uintptr_t edx, uint32_t slot) {
    const uint32_t result = g_saveSlot ? g_saveSlot(self, edx, slot) : 0;
    if (slot == kSlotUserLocal) {
        const std::string active = GetActiveNameCopy();
        if (!active.empty()) {
            // Restore UTF-8 REG_BINARY immediately after Storm!SRegSaveString writes ANSI REG_SZ.
            WriteRegistryUserLocalUtf8(active);
        }
    }
    return result;
}

inline uint32_t __fastcall StartGameHook(
    const char* gameName, uintptr_t edx, const char* mapPath,
    uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6,
    char* playerName, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) {
    char fallbackBuf[64]{};
    char* effectiveName = playerName;
    const std::string active = GetActiveNameCopy();
    if (!active.empty()) {
        char curBuf[65]{};
        size_t curLen = 0;
        const std::string current = (playerName && WfeSource::Memory::FastReadCString(reinterpret_cast<uintptr_t>(playerName), curBuf, sizeof(curBuf), curLen))
            ? std::string(curBuf, curLen)
            : std::string();
        if (current.empty() || IsDefaultPlaceholder(current)) {
            CopyUtf8ToBuffer(active, fallbackBuf, sizeof(fallbackBuf));
            effectiveName = fallbackBuf;
        }
    }
    return g_startGame
        ? g_startGame(gameName, edx, mapPath, a2, a3, a4, a5, a6, effectiveName, a8, a9, a10, a11)
        : 0;
}

inline const char* __fastcall GetPlayerNameHook(uintptr_t cPlayer, uintptr_t edx, int fallbackToDefault) {
    static thread_local char tlsActiveNameBuf[64]{};
    const char* original = g_getPlayerName ? g_getPlayerName(cPlayer, edx, fallbackToDefault) : nullptr;
    if (!cPlayer || cPlayer != LocalHumanPlayer(g_image)) return original;
    char curBuf[65]{};
    size_t curLen = 0;
    const std::string_view current = (original && WfeSource::Memory::FastReadCString(reinterpret_cast<uintptr_t>(original), curBuf, sizeof(curBuf), curLen))
        ? std::string_view(curBuf, curLen)
        : std::string_view{};
    if (!current.empty() && !IsDefaultPlaceholder(current)) return original;
    const std::string active = GetActiveNameCopy();
    if (!active.empty()) {
        CopyUtf8ToBuffer(active, tlsActiveNameBuf, sizeof(tlsActiveNameBuf));
        if (g_setPlayerName && WfeSource::Memory::Range(cPlayer + 0x24, 0x10, WfeSource::Memory::Writable)) {
            g_setPlayerName(cPlayer + 0x24, 0, tlsActiveNameBuf);
            if (g_getPlayerName) {
                const char* updated = g_getPlayerName(cPlayer, edx, fallbackToDefault);
                if (updated && updated[0]) return updated;
            }
        }
        return tlsActiveNameBuf;
    }
    return original;
}

inline bool SignaturesMatch(const WfeSource::GameImage& image) {
    return image.base &&
           image.Code(kGetConfigString, {0x55, 0x8B, 0xEC, 0x8B, 0x55, 0x08, 0x57, 0x8B, 0xF9, 0x83, 0xFA, 0x4F, 0x7C, 0x07}) &&
           image.Code(kSetConfigString, {0x55, 0x8B, 0xEC, 0x83, 0x7D, 0x0C, 0x00, 0x56, 0x57, 0x8B, 0xF9, 0x74, 0x5D}) &&
           image.Code(kSaveSlot, {0x55, 0x8B, 0xEC, 0xB8, 0x0C, 0x11, 0x00, 0x00, 0xE8}) &&
           image.Code(kStartGame, {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0xD8, 0x00, 0x00, 0x00}) &&
           image.Code(kGetPlayerName, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x34, 0xA1}) &&
           image.Code(kSetPlayerName, {0x55, 0x8B, 0xEC, 0x56, 0x57, 0x8B, 0x7D, 0x08, 0x8B, 0xF1});
}

inline bool InstallHooks(const WfeSource::GameImage& image) {
    LoaderWinUtils::ScopedSrwExclusive installGuard(g_installLock);
    if (g_hooksInstalled && g_image.base == image.base) return true;
    if (g_hooksInstalled || !SignaturesMatch(image)) return false;

    LoaderWinUtils::PinModuleByAddress(reinterpret_cast<const void*>(&InstallHooks));
    g_image = image;
    g_getConfigString = reinterpret_cast<GetConfigStringFn>(image.Address(kGetConfigString));
    g_setConfigString = reinterpret_cast<SetConfigStringFn>(image.Address(kSetConfigString));
    g_saveSlot = reinterpret_cast<SaveSlotFn>(image.Address(kSaveSlot));
    g_startGame = reinterpret_cast<StartGameFn>(image.Address(kStartGame));
    g_getPlayerName = reinterpret_cast<GetPlayerNameFn>(image.Address(kGetPlayerName));
    g_setPlayerName = reinterpret_cast<SetPlayerNameFn>(image.Address(kSetPlayerName));

#if defined(DLLLOADER_EXPORTS)
    const LoaderDetourUtils::Entry entries[] = {
        { reinterpret_cast<void**>(&g_getConfigString), reinterpret_cast<void*>(GetConfigStringHook) },
        { reinterpret_cast<void**>(&g_setConfigString), reinterpret_cast<void*>(SetConfigStringHook) },
        { reinterpret_cast<void**>(&g_saveSlot), reinterpret_cast<void*>(SaveSlotHook) },
        { reinterpret_cast<void**>(&g_startGame), reinterpret_cast<void*>(StartGameHook) },
        { reinterpret_cast<void**>(&g_getPlayerName), reinterpret_cast<void*>(GetPlayerNameHook) },
    };
    if (LoaderDetourUtils::AttachBatch(entries, _countof(entries)) != NO_ERROR) {
        g_image = {};
        g_getConfigString = nullptr;
        g_setConfigString = nullptr;
        g_saveSlot = nullptr;
        g_startGame = nullptr;
        g_getPlayerName = nullptr;
        g_setPlayerName = nullptr;
        return false;
    }
#endif

    g_hooksInstalled = true;
    return true;
}
} // namespace Detail

inline std::string ResolveConfiguredName(const std::string& basePath, const std::string& configName) {
    const std::string trimmedConfig = Detail::TrimWhitespace(configName);
    if (!Detail::IsDefaultPlaceholder(trimmedConfig)) {
        return Detail::ClampUtf8(trimmedConfig);
    }
    const std::string everName = Detail::ReadEverConfigUserName(basePath);
    if (!everName.empty()) {
        return everName;
    }
    const std::string regName = Detail::ReadRegistryUserLocalUtf8();
    if (!regName.empty()) {
        return regName;
    }
    return Detail::GetActiveNameCopy();
}

inline std::string ActiveName() {
    return Detail::GetActiveNameCopy();
}

inline bool SyncWithImage(const std::string& basePath, const std::string& configName, const WfeSource::GameImage& image) {
    const std::string resolved = ResolveConfiguredName(basePath, configName);
    if (!resolved.empty()) {
        {
            LoaderWinUtils::ScopedSrwExclusive guard(Detail::g_lock);
            Detail::SetActiveNameLocked(resolved);
        }
        Detail::WriteRegistryUserLocalUtf8(resolved);
    }
    if (image.base && Detail::InstallHooks(image)) {
        const std::string active = Detail::GetActiveNameCopy();
        if (!active.empty()) {
            Detail::ApplyToGameStructures(image, active);
        }
    }
    return !Detail::GetActiveNameCopy().empty();
}

inline bool Sync(const std::string& basePath, const std::string& configName) {
    return SyncWithImage(basePath, configName, WarcraftTextInput::Detail::InspectLoadedGame());
}

} // namespace PlayerNameBridge

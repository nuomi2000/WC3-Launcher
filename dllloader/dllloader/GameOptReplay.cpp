#include "GameOptCore.h"
#include "DeflateDecode.h"
#include "LoaderWinUtils.h"
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

namespace {
std::wstring ExtendedReplayPath(const std::wstring& path) {
    if (path.compare(0, 4, L"\\\\?\\") == 0 || path.compare(0, 4, L"\\\\.\\") == 0) return path;
    return path.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + path.substr(2) : L"\\\\?\\" + path;
}

bool CheckNwgReplay(const wchar_t* source, const wchar_t* destination) {
    LoaderWinUtils::ScopedHandle input(CreateFileW(source, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!input.Valid()) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(input.handle, &size)) return false;
    if (size.QuadPart <= 0) { SetLastError(ERROR_INVALID_DATA); return false; }
    const size_t headerLength = std::strlen(WarcraftRecordHeader);
    std::string window;
    window.reserve(4096 + headerLength);
    char buffer[4096];
    LONGLONG scanned = 0, offset = -1;
    while (scanned < size.QuadPart) {
        DWORD wanted = static_cast<DWORD>((std::min)(size.QuadPart - scanned, static_cast<LONGLONG>(sizeof(buffer)))), read = 0;
        if (!ReadFile(input.handle, buffer, wanted, &read, nullptr)) return false;
        if (read != wanted) { SetLastError(ERROR_READ_FAULT); return false; }
        scanned += read;
        window.append(buffer, read);
        const size_t found = window.find(WarcraftRecordHeader);
        if (found != std::string::npos) { offset = scanned - static_cast<LONGLONG>(window.size()) + found; break; }
        if (window.size() >= headerLength) window.erase(0, window.size() - headerLength + 1);
    }
    if (offset < 0) { SetLastError(ERROR_INVALID_DATA); return false; }
    LARGE_INTEGER position{};
    position.QuadPart = offset;
    if (!SetFilePointerEx(input.handle, position, nullptr, FILE_BEGIN)) return false;
    LoaderWinUtils::ScopedHandle output(CreateFileW(destination, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!output.Valid()) return false;
    bool ok = true;
    for (LONGLONG remaining = size.QuadPart - offset; remaining > 0;) {
        DWORD wanted = static_cast<DWORD>((std::min)(remaining, static_cast<LONGLONG>(sizeof(buffer)))), read = 0, written = 0;
        if (!ReadFile(input.handle, buffer, wanted, &read, nullptr) || read != wanted ||
            !WriteFile(output.handle, buffer, read, &written, nullptr) || written != read) {
            ok = false;
            break;
        }
        remaining -= read;
    }
    if (!ok) {
        const DWORD error = GetLastError();
        output.Reset();
        DeleteFileW(destination);
        SetLastError(error ? error : ERROR_WRITE_FAULT);
    }
    return ok;
}

struct ReplayFileState {
    bool known = false, exists = false, hasChangeTime = false;
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER changeTime{};
};

ReplayFileState ReadReplayState(const std::wstring& path) {
    ReplayFileState state;
    LoaderWinUtils::ScopedHandle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.Valid()) {
        const DWORD error = GetLastError();
        state.known = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        return state;
    }
    if (!GetFileInformationByHandle(file.handle, &state.info) || (state.info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return state;
    state.known = state.exists = true;
    FILE_BASIC_INFO basic{};
    state.hasChangeTime = GetFileInformationByHandleEx(file.handle, FileBasicInfo, &basic, sizeof(basic)) != FALSE;
    state.changeTime = basic.ChangeTime;
    return state;
}

bool RecordingChanged(const ReplayFileState& before, const ReplayFileState& after) {
    if (!before.known || !after.known || !after.exists) return false;
    if (after.info.nFileSizeHigh == 0 && after.info.nFileSizeLow == 0) return false;
    return !before.exists || before.info.dwVolumeSerialNumber != after.info.dwVolumeSerialNumber ||
        before.info.nFileIndexHigh != after.info.nFileIndexHigh || before.info.nFileIndexLow != after.info.nFileIndexLow ||
        before.info.nFileSizeHigh != after.info.nFileSizeHigh || before.info.nFileSizeLow != after.info.nFileSizeLow ||
        CompareFileTime(&before.info.ftLastWriteTime, &after.info.ftLastWriteTime) != 0 ||
        (before.hasChangeTime && after.hasChangeTime && before.changeTime.QuadPart != after.changeTime.QuadPart);
}

struct ReplaySaveState {
    std::wstring source, platform;
    ReplayFileState normal, wrapped;
};

ReplaySaveState CaptureReplaySave(const char* path) {
    ReplaySaveState state;
    if (!path) return state;
    const char* leaf = std::strrchr(path, '\\');
    const char* slash = std::strrchr(path, '/');
    if (slash && (!leaf || slash > leaf)) leaf = slash;
    if (_stricmp(leaf ? leaf + 1 : path, "LastReplay.w3g") != 0) return state;
    const std::wstring decoded = LoaderWinUtils::MultiByteToWideStr(CP_ACP, MB_ERR_INVALID_CHARS, path, -1);
    if (decoded.empty()) return state;
    std::vector<wchar_t> full(32768);
    const DWORD fullLength = GetFullPathNameW(decoded.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (!fullLength || fullLength >= full.size()) return state;
    state.source = ExtendedReplayPath(full.data());
    state.platform = state.source.substr(0, state.source.size() - 3) + L"nwg";
    state.normal = ReadReplayState(state.source);
    state.wrapped = ReadReplayState(state.platform);
    return state;
}

std::wstring SanitizeReplayMapLeafName(const std::wstring& rawPath) {
    if (rawPath.empty()) return {};
    const size_t sep = rawPath.find_last_of(L"\\/");
    std::wstring leaf = (sep == std::wstring::npos) ? rawPath : rawPath.substr(sep + 1);
    if (leaf.size() >= 4) {
        const wchar_t* ext = leaf.c_str() + leaf.size() - 4;
        if (_wcsicmp(ext, L".w3x") == 0 || _wcsicmp(ext, L".w3m") == 0) leaf.resize(leaf.size() - 4);
    }

    std::wstring cleaned;
    cleaned.reserve(leaf.size());
    auto isHex = [](wchar_t ch) noexcept {
        return (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
    };
    for (size_t i = 0; i < leaf.size();) {
        const wchar_t ch = leaf[i];
        if (ch == L'|' && i + 1 < leaf.size()) {
            const wchar_t tag = leaf[i + 1];
            if ((tag == L'c' || tag == L'C') && i + 10 <= leaf.size()) {
                bool hexOk = true;
                for (size_t k = 2; k < 10 && hexOk; ++k) hexOk = isHex(leaf[i + k]);
                if (hexOk) { i += 10; continue; }
            } else if (tag == L'r' || tag == L'R' || tag == L'n' || tag == L'N') {
                i += 2;
                continue;
            }
        }
        if (ch < 0x20 || wcschr(L"<>:\"/\\|?*", ch) != nullptr) {
            if (cleaned.empty() || cleaned.back() != L'_') cleaned.push_back(L'_');
        } else {
            cleaned.push_back(ch);
        }
        ++i;
    }

    auto isTrim = [](wchar_t c) noexcept { return c == L' ' || c == L'.' || c == L'_' || c == L'\x3000'; };
    size_t head = 0;
    while (head < cleaned.size() && isTrim(cleaned[head])) ++head;
    if (head > 0) cleaned.erase(0, head);
    auto trimTail = [&]() {
        while (!cleaned.empty() && isTrim(cleaned.back())) cleaned.pop_back();
    };
    trimTail();
    if (cleaned.size() > 48) {
        cleaned.resize(48);
        if (!cleaned.empty() && cleaned.back() >= 0xD800 && cleaned.back() <= 0xDBFF) cleaned.pop_back();
        trimTail();
    }
    if (cleaned.empty()) return {};

    static constexpr const wchar_t* kReservedNames[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    const size_t dotPos = cleaned.find(L'.');
    const std::wstring stem = (dotPos == std::wstring::npos) ? cleaned : cleaned.substr(0, dotPos);
    for (const wchar_t* reserved : kReservedNames) {
        if (_wcsicmp(stem.c_str(), reserved) == 0) {
            cleaned.insert(cleaned.begin(), L'_');
            break;
        }
    }
    return cleaned;
}

std::wstring TryExtractReplayMapFromFile(const std::wstring& sourceFile) {
    LoaderWinUtils::ScopedHandle input(CreateFileW(sourceFile.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!input.Valid()) return {};
    std::vector<uint8_t> head(65536);
    DWORD bytesRead = 0;
    if (!ReadFile(input.handle, head.data(), static_cast<DWORD>(head.size()), &bytesRead, nullptr) || bytesRead < 76) return {};

    const size_t sigLen = std::strlen(WarcraftRecordHeader);
    size_t hdrPos = std::string::npos;
    for (size_t i = 0; i + sigLen + 48 <= bytesRead; ++i) {
        if (head[i] == static_cast<uint8_t>(WarcraftRecordHeader[0]) &&
            std::memcmp(head.data() + i, WarcraftRecordHeader, sigLen) == 0) {
            hdrPos = i;
            break;
        }
    }
    if (hdrPos == std::string::npos || hdrPos + 36 > bytesRead) return {};
    uint32_t headerSize = 0;
    std::memcpy(&headerSize, head.data() + hdrPos + 28, sizeof(uint32_t));
    if ((headerSize != 64u && headerSize != 68u) || hdrPos + headerSize + 10u > bytesRead) return {};

    const size_t blkPos = hdrPos + headerSize;
    uint32_t compSize = 0, decompSize = 0;
    size_t zlibOffset = 0;
    uint16_t comp16 = 0, decomp16 = 0;
    std::memcpy(&comp16, head.data() + blkPos, sizeof(uint16_t));
    std::memcpy(&decomp16, head.data() + blkPos + 2, sizeof(uint16_t));
    if (comp16 >= 2u && decomp16 >= 16u && decomp16 <= 32768u &&
        blkPos + 8u + comp16 <= bytesRead && (head[blkPos + 8u] & 0x0Fu) == 8u) {
        compSize = comp16;
        decompSize = decomp16;
        zlibOffset = blkPos + 8u;
    } else if (blkPos + 14u <= bytesRead) {
        std::memcpy(&compSize, head.data() + blkPos, sizeof(uint32_t));
        std::memcpy(&decompSize, head.data() + blkPos + 4, sizeof(uint32_t));
        if (compSize >= 2u && compSize <= 65536u && decompSize >= 16u && decompSize <= 32768u &&
            blkPos + 12u + compSize <= bytesRead && (head[blkPos + 12u] & 0x0Fu) == 8u) {
            zlibOffset = blkPos + 12u;
        }
    }
    if (zlibOffset == 0) return {};

    std::vector<uint8_t> block0(decompSize);
    size_t actualOut = 0;
    if (!DeflateDecode::InflateZlib(head.data() + zlibOffset, compSize, block0.data(), block0.size(), &actualOut, true) || actualOut <= 16) {
        return {};
    }
    size_t pos = 6; // 4-byte preamble + host recordId + playerId
    auto skipCString = [&]() {
        while (pos < actualOut && block0[pos] != 0) ++pos;
        if (pos < actualOut) ++pos;
    };
    while (pos < actualOut && block0[pos] != 0) ++pos;
    if (pos + 1 >= actualOut) return {};
    ++pos;
    pos += block0[pos++];
    skipCString(); // roomName
    skipCString(); // privateString

    const size_t statStart = pos;
    while (pos < actualOut && block0[pos] != 0) ++pos;
    const size_t statLen = pos - statStart;
    if (statLen <= 14) return {};
    std::vector<uint8_t> decoded;
    decoded.reserve(statLen);
    uint8_t mask = 0;
    for (size_t i = 0; i < statLen; ++i) {
        const uint8_t b = block0[statStart + i];
        if ((i % 8u) == 0u) mask = b;
        else decoded.push_back((mask & static_cast<uint8_t>(1u << (i % 8u))) != 0 ? b : static_cast<uint8_t>(b - 1u));
    }
    if (decoded.size() <= 14) return {};
    size_t mapEnd = 13;
    while (mapEnd < decoded.size() && decoded[mapEnd] != 0) ++mapEnd;
    if (mapEnd <= 13) return {};
    return SanitizeReplayMapLeafName(LoaderWinUtils::MultiByteToWideAuto(reinterpret_cast<const char*>(decoded.data() + 13), static_cast<int>(mapEnd - 13)));
}

std::wstring TryExtractReplayMapLeafName(const std::wstring& sourceFile) {
    std::wstring leaf = TryExtractReplayMapFromFile(sourceFile);
    if (!leaf.empty()) return leaf;
    if (HMODULE hYdbase = GetModuleHandleW(L"ydbase.dll")) {
        using GetActiveMapFn = uint32_t(__cdecl*)(char*, uint32_t);
        if (auto fn = reinterpret_cast<GetActiveMapFn>(GetProcAddress(hYdbase, "ydbase_get_active_map_path"))) {
            char mapBuf[768]{};
            const uint32_t len = fn(mapBuf, sizeof(mapBuf));
            if (len > 0 && mapBuf[0] != '\0') {
                return SanitizeReplayMapLeafName(LoaderWinUtils::MultiByteToWideAuto(mapBuf, static_cast<int>(len)));
            }
        }
    }
    return {};
}

void ArchiveReplay(const ReplaySaveState& before) {
    if (before.source.empty()) return;
    const bool changedNormal = RecordingChanged(before.normal, ReadReplayState(before.source));
    const bool changedWrapped = RecordingChanged(before.wrapped, ReadReplayState(before.platform));
    if (!changedNormal && !changedWrapped) return;
    const bool useNwg = !changedNormal && changedWrapped;
    std::vector<wchar_t> module(32768);
    const DWORD moduleLength = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!moduleLength || moduleLength >= module.size()) return;
    const std::wstring root(module.data());
    const size_t separator = root.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return;
    const std::wstring replayParent = ExtendedReplayPath(root.substr(0, separator) + L"\\Replay");
    const std::wstring directory = replayParent + L"\\WHReplay";
    if (!LoaderWinUtils::EnsureNonReparseDirW(replayParent.c_str()) ||
        !LoaderWinUtils::EnsureNonReparseDirW(directory.c_str())) return;

    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t stamp[40];
    swprintf_s(stamp, L"%04u_%02u_%02u_%02u_%02u_%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    const std::wstring mapLeaf = TryExtractReplayMapLeafName(useNwg ? before.platform : before.source);
    const std::wstring baseName = mapLeaf.empty() ? std::wstring(stamp) : (std::wstring(stamp) + L"_" + mapLeaf);
    for (unsigned suffix = 0; suffix < 1000; ++suffix) {
        const std::wstring destination = directory + L"\\" + baseName + (suffix ? L"-" + std::to_wstring(suffix) : L"") + L".w3g";
        const bool ok = useNwg
            ? CheckNwgReplay(before.platform.c_str(), destination.c_str())
            : CopyFileW(before.source.c_str(), destination.c_str(), TRUE) != FALSE;
        if (ok) return;
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return;
    }
}
} // namespace

int (__fastcall* orgSaveRep)(DWORD pthis, DWORD unused, const char* path) = nullptr;

int __fastcall SaveRep(DWORD pthis, DWORD unused, const char* path) {
    ReplaySaveState before;
    const DWORD incomingError = GetLastError();
    if (GetConfig()->m_autoRep) {
        try { before = CaptureReplaySave(path); } catch (...) {}
    }
    SetLastError(incomingError);
    const int result = orgSaveRep(pthis, unused, path);
    const DWORD error = GetLastError();
    if (result) {
        try { ArchiveReplay(before); } catch (...) {}
    }
    SetLastError(error);
    return result;
}

void AutoRep::Start() {
    m_startFailed = false;
    if (!GetConfig()->m_autoRep) return;
    m_startFailed = true;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    if (!base) return;
    struct Row { Version ver; DWORD rva; };
    static constexpr Row kRows[] = {
        {Version::v120e, 0x28D320},
        {Version::v124e, 0x53EE60},
        {Version::v126a, 0x53E360},
        {Version::v127a, 0x3122C0},
        {Version::v127b, 0x32FA30},
    };
    const Version ver = GetGameInstance()->GetGameVersion();
    DWORD rva = 0;
    for (const auto& row : kRows) {
        if (row.ver == ver) { rva = row.rva; break; }
    }
    if (!rva) return;
    Game::InlineHook(reinterpret_cast<void*>(base + rva), SaveRep, reinterpret_cast<void*&>(orgSaveRep));
    m_startFailed = false;
}
void AutoRep::Stop() {}

#pragma once
#include <Windows.h>
#include <aclapi.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "DeflateDecode.h"
#include "LoaderWinUtils.h"

#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Advapi32.lib")

namespace JapiEmbeddedRuntime {

struct ResourceSpec {
    WORD id;
    const wchar_t* relativePath;
};

inline constexpr ResourceSpec kResources[] = {
    { 5201, L"bin\\YDWEConfig.exe" },
    { 5202, L"bin\\ydbase.dll" },
    { 5203, L"bin\\scriptrunner.dll" },
    { 5204, L"plugin\\warcraft3\\yd_loader.dll" },
    { 5205, L"plugin\\warcraft3\\yd_jass_api.dll" },
    { 5206, L"plugin\\warcraft3\\yd_lua_engine.dll" },
    { 5207, L"plugin\\warcraft3\\kkapi.dll" },
    { 5208, L"plugin\\warcraft3\\kkapi_local_plugin.dll" }
};

inline bool IsAsciiDriveLetter(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

inline bool HasExtendedDevicePrefix(const std::wstring& path) noexcept {
    return path.size() >= 4 &&
           path[0] == L'\\' && path[1] == L'\\' &&
           (path[2] == L'?' || path[2] == L'.') &&
           (path[3] == L'\\' || path[3] == L'/');
}

inline bool IsDriveRootWithSlash(const std::wstring& path) noexcept {
    const size_t off = (path.size() == 7 && HasExtendedDevicePrefix(path)) ? 4u : 0u;
    return path.size() == off + 3u &&
           IsAsciiDriveLetter(path[off]) && path[off + 1] == L':' &&
           (path[off + 2] == L'\\' || path[off + 2] == L'/');
}

inline std::wstring StripExtendedDevicePrefix(std::wstring path) {
    if (!HasExtendedDevicePrefix(path)) return path;
    if (path.size() >= 8 &&
        _wcsnicmp(path.c_str() + 4, L"UNC", 3) == 0 &&
        (path[7] == L'\\' || path[7] == L'/')) {
        return L"\\\\" + path.substr(8);
    }
    if (path.size() >= 6 && IsAsciiDriveLetter(path[4]) && path[5] == L':') {
        return path.substr(4);
    }
    return path;
}

inline std::wstring NormalizeDriveRootPath(std::wstring path) {
    const size_t off = (path.size() == 6 && HasExtendedDevicePrefix(path)) ? 4u : 0u;
    if (path.size() == off + 2u && IsAsciiDriveLetter(path[off]) && path[off + 1] == L':') {
        path.push_back(L'\\');
    }
    return path;
}

inline std::wstring Utf8ToWidePath(const std::string& utf8) {
    return NormalizeDriveRootPath(LoaderWinUtils::Utf8ToWide(utf8));
}

inline std::string WideToLowerUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    std::wstring norm = NormalizeDriveRootPath(StripExtendedDevicePrefix(wide));
    for (wchar_t& ch : norm) {
        if (ch == L'/') ch = L'\\';
    }
    while (!IsDriveRootWithSlash(norm) && !norm.empty() && norm.back() == L'\\') {
        norm.pop_back();
    }
    if (norm.empty()) return {};

    std::wstring lowered;
    const int mappedLen = LCMapStringEx(
        LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
        norm.data(), static_cast<int>(norm.size()),
        nullptr, 0, nullptr, nullptr, 0);
    if (mappedLen > 0) {
        lowered.resize(static_cast<size_t>(mappedLen));
        if (LCMapStringEx(
                LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                norm.data(), static_cast<int>(norm.size()),
                lowered.data(), mappedLen, nullptr, nullptr, 0) <= 0) {
            lowered.clear();
        }
    }
    if (lowered.empty()) {
        lowered = norm;
        CharLowerBuffW(lowered.data(), static_cast<DWORD>(lowered.size()));
    }
    return LoaderWinUtils::WideToUtf8(lowered);
}

inline std::wstring ComputeFolderHash(const std::wstring& gameDirectory) {
    const std::wstring normalizedDir = NormalizeDriveRootPath(StripExtendedDevicePrefix(gameDirectory));
    wchar_t fullBuf[32768] = {};
    const DWORD fullLen = GetFullPathNameW(normalizedDir.c_str(), _countof(fullBuf), fullBuf, nullptr);
    const std::wstring fullPath = (fullLen > 0 && fullLen < _countof(fullBuf))
        ? std::wstring(fullBuf, fullLen)
        : normalizedDir;
    const std::string normUtf8 = WideToLowerUtf8(fullPath);

    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char b : normUtf8) {
        hash ^= b;
        hash *= 1099511628211ULL;
    }
    wchar_t hex[17] = {};
    swprintf_s(hex, L"%016llx", static_cast<unsigned long long>(hash));
    return std::wstring(hex);
}

inline std::wstring QueryKnownFolderWithoutLoading(const GUID& folderId) {
    using FnSHGetKnownFolderPath = HRESULT(WINAPI*)(const GUID&, DWORD, HANDLE, PWSTR*);
    using FnCoTaskMemFree = void(WINAPI*)(LPVOID);
    HMODULE hShell32 = GetModuleHandleW(L"shell32.dll");
    HMODULE hCom = GetModuleHandleW(L"combase.dll");
    if (!hCom) hCom = GetModuleHandleW(L"ole32.dll");
    if (!hShell32 || !hCom) return {};

    auto fnGetFolder = reinterpret_cast<FnSHGetKnownFolderPath>(GetProcAddress(hShell32, "SHGetKnownFolderPath"));
    auto fnFree = reinterpret_cast<FnCoTaskMemFree>(GetProcAddress(hCom, "CoTaskMemFree"));
    if (!fnGetFolder || !fnFree) return {};

    std::wstring result;
    PWSTR pszPath = nullptr;
    if (SUCCEEDED(fnGetFolder(folderId, 0, nullptr, &pszPath)) && pszPath) {
        if (*pszPath) result.assign(pszPath);
        fnFree(pszPath);
    }
    return result;
}

inline bool IsNonReparseDirectory(const std::filesystem::path& dir) noexcept {
    return LoaderWinUtils::IsNonReparseDirW(dir.c_str());
}

inline bool HasNonEmptyTargetFile(const std::filesystem::path& target) noexcept {
    return LoaderWinUtils::HasNonEmptyRegularFileW(target.c_str());
}

inline std::filesystem::path GetRuntimeDirectory(const std::wstring& gameDirectory, bool allowKnownFolderApi = false) {
    static constexpr GUID kFolderIdLocalAppData = {
        0xF1B32785u, 0x6FBAu, 0x4FCFu, { 0x9Du, 0x55u, 0x7Bu, 0x8Eu, 0x7Fu, 0x15u, 0x70u, 0x91u }
    };
    std::filesystem::path root = LoaderWinUtils::ReadEnvTrimmedW(L"LOCALAPPDATA");
    if (root.empty()) {
        if (const std::wstring upVal = LoaderWinUtils::ReadEnvTrimmedW(L"USERPROFILE"); !upVal.empty()) {
            std::error_code ec;
            std::filesystem::path candidate = std::filesystem::path(upVal) / L"AppData" / L"Local";
            if (std::filesystem::exists(candidate, ec)) root = std::move(candidate);
        }
    }
    if (root.empty() && allowKnownFolderApi) {
        if (std::wstring known = QueryKnownFolderWithoutLoading(kFolderIdLocalAppData); !known.empty()) {
            root = std::move(known);
        }
    }
    if (root.empty()) {
        wchar_t tempBuf[MAX_PATH * 2] = {};
        const DWORD tempLen = GetTempPathW(_countof(tempBuf), tempBuf);
        root = (tempLen > 0 && tempLen < _countof(tempBuf))
            ? std::filesystem::path(std::wstring(tempBuf, tempLen))
            : std::filesystem::path(L".");
    }
    return root / L"WC3" / L"SodaFat" / L"Runtime" / ComputeFolderHash(gameDirectory);
}

inline bool IsProcessElevated() noexcept {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD retLen = 0;
    const bool elevated =
        GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &retLen) &&
        retLen >= sizeof(elevation) &&
        elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return elevated;
}

inline std::filesystem::path GetProtectedElevatedRuntimeDirectory(
    const std::wstring& gameDirectory,
    bool allowKnownFolderApi = false) {
    static constexpr GUID kFolderIdProgramData = {
        0x62AB5D82u, 0xFDC1u, 0x4DC3u, { 0xA9u, 0xDDu, 0x07u, 0x0Du, 0x1Du, 0x49u, 0x5Du, 0x97u }
    };
    std::filesystem::path root = LoaderWinUtils::ReadEnvTrimmedW(L"ProgramData");
    if (root.empty() && allowKnownFolderApi) {
        if (std::wstring known = QueryKnownFolderWithoutLoading(kFolderIdProgramData); !known.empty()) {
            root = std::move(known);
        }
    }
    if (root.empty() || !IsNonReparseDirectory(root)) return {};
    return root / L"WC3" / L"SodaFat" / L"Runtime" / ComputeFolderHash(gameDirectory);
}

struct ScopedSid {
    PSID sid = nullptr;
    ~ScopedSid() noexcept { if (sid) FreeSid(sid); }
    bool Init(BYTE subAuthCount, DWORD sa0, DWORD sa1 = 0) noexcept {
        SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
        return AllocateAndInitializeSid(&ntAuth, subAuthCount, sa0, sa1, 0, 0, 0, 0, 0, 0, &sid) != FALSE;
    }
};

inline void TryEnableTokenPrivilege(const wchar_t* privilegeName) noexcept {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return;
    LUID luid{};
    if (LookupPrivilegeValueW(nullptr, privilegeName, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(token);
}

inline bool IsTrustedAdminSid(PSID sid) noexcept {
    if (!sid || !IsValidSid(sid)) return false;
    ScopedSid adminSid, systemSid;
    if (adminSid.Init(2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS) && EqualSid(sid, adminSid.sid)) {
        return true;
    }
    return systemSid.Init(1, SECURITY_LOCAL_SYSTEM_RID) && EqualSid(sid, systemSid.sid);
}

inline bool IsHandleOwnedByAdminOrSystem(HANDLE handle) noexcept {
    if (!handle || handle == INVALID_HANDLE_VALUE) return false;
    PSID ownerSid = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
            &ownerSid, nullptr, nullptr, nullptr, &sd) != ERROR_SUCCESS) {
        return false;
    }
    const bool trusted = IsTrustedAdminSid(ownerSid);
    if (sd) LocalFree(sd);
    return trusted;
}

inline bool HandleMatchesObjectType(HANDLE h, bool isDirectory) noexcept {
    BY_HANDLE_FILE_INFORMATION bhfi{};
    return GetFileInformationByHandle(h, &bhfi) &&
           (bhfi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 &&
           (((bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == isDirectory);
}

inline bool IsPathOwnedByAdminOrSystem(const std::filesystem::path& path, bool isDirectory) noexcept {
    HANDLE h = LoaderWinUtils::OpenNoReparseFileW(
        path.c_str(), READ_CONTROL, isDirectory ? FILE_FLAG_BACKUP_SEMANTICS : 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = HandleMatchesObjectType(h, isDirectory) && IsHandleOwnedByAdminOrSystem(h);
    CloseHandle(h);
    return ok;
}

inline bool ApplyProtectedAdminSecurityToHandle(HANDLE handle, bool isDirectory) noexcept {
    if (!handle || handle == INVALID_HANDLE_VALUE) return false;
    ScopedSid adminSid, systemSid, usersSid;
    if (!adminSid.Init(2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS) ||
        !systemSid.Init(1, SECURITY_LOCAL_SYSTEM_RID) ||
        !usersSid.Init(2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_USERS)) {
        return false;
    }

    if (!IsHandleOwnedByAdminOrSystem(handle)) {
        TryEnableTokenPrivilege(L"SeTakeOwnershipPrivilege");
        TryEnableTokenPrivilege(L"SeRestorePrivilege");
        if (SetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
                adminSid.sid, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            return false;
        }
    }

    const DWORD inherit = isDirectory ? (CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE) : NO_INHERITANCE;
    struct AclSpec { DWORD perms; TRUSTEE_TYPE type; PSID sid; };
    const AclSpec specs[3] = {
        { FILE_ALL_ACCESS, TRUSTEE_IS_GROUP, adminSid.sid },
        { FILE_ALL_ACCESS, TRUSTEE_IS_WELL_KNOWN_GROUP, systemSid.sid },
        { FILE_GENERIC_READ | FILE_GENERIC_EXECUTE, TRUSTEE_IS_GROUP, usersSid.sid },
    };
    EXPLICIT_ACCESSW ea[3]{};
    for (int i = 0; i < 3; ++i) {
        ea[i].grfAccessPermissions = specs[i].perms;
        ea[i].grfAccessMode = SET_ACCESS;
        ea[i].grfInheritance = inherit;
        ea[i].Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea[i].Trustee.TrusteeType = specs[i].type;
        ea[i].Trustee.ptstrName = reinterpret_cast<LPWSTR>(specs[i].sid);
    }

    PACL dacl = nullptr;
    bool ok = false;
    if (SetEntriesInAclW(3, ea, nullptr, &dacl) == ERROR_SUCCESS && dacl != nullptr) {
        ok = SetSecurityInfo(handle, SE_FILE_OBJECT,
                DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                nullptr, nullptr, dacl, nullptr) == ERROR_SUCCESS;
        LocalFree(dacl);
    }
    return ok && IsHandleOwnedByAdminOrSystem(handle);
}

inline bool EnsureProtectedAdminObject(const std::filesystem::path& path, bool isDirectory) noexcept {
    if (isDirectory && !CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        return false;
    }
    const DWORD extra = isDirectory ? FILE_FLAG_BACKUP_SEMANTICS : 0;
    const DWORD desired = READ_CONTROL | WRITE_DAC | WRITE_OWNER;
    HANDLE h = LoaderWinUtils::OpenNoReparseFileW(path.c_str(), desired, extra);
    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED) {
        TryEnableTokenPrivilege(L"SeTakeOwnershipPrivilege");
        TryEnableTokenPrivilege(L"SeRestorePrivilege");
        HANDLE hOwn = LoaderWinUtils::OpenNoReparseFileW(path.c_str(), WRITE_OWNER | READ_CONTROL, FILE_FLAG_BACKUP_SEMANTICS);
        if (hOwn != INVALID_HANDLE_VALUE) {
            ScopedSid adminSid;
            if (HandleMatchesObjectType(hOwn, isDirectory) &&
                adminSid.Init(2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS)) {
                SetSecurityInfo(hOwn, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, adminSid.sid, nullptr, nullptr, nullptr);
            }
            CloseHandle(hOwn);
            h = LoaderWinUtils::OpenNoReparseFileW(path.c_str(), desired, extra);
        }
    }
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = HandleMatchesObjectType(h, isDirectory) && ApplyProtectedAdminSecurityToHandle(h, isDirectory);
    CloseHandle(h);
    return ok;
}

inline bool TargetMatchesExactBytes(
    const std::filesystem::path& target,
    const BYTE* expected,
    DWORD expectedSize,
    bool requireAdminOwner = false) {
    if (expectedSize > 0 && !expected) return false;
    std::vector<BYTE> existing;
    if (!LoaderWinUtils::ReadRegularFileBytesW(
            target.c_str(), existing, expectedSize,
            requireAdminOwner ? READ_CONTROL : 0,
            requireAdminOwner ? &IsHandleOwnedByAdminOrSystem : nullptr)) {
        return false;
    }
    return existing.size() == expectedSize &&
           (expectedSize == 0 || std::memcmp(existing.data(), expected, expectedSize) == 0);
}

inline void CleanUnexpectedProtectedBinaries(
    const std::filesystem::path& dir,
    const std::vector<const wchar_t*>& allowedNames) {
    if (!IsNonReparseDirectory(dir)) return;
    static constexpr const wchar_t* kBinaryExts[] = {
        L".dll", L".exe", L".asi", L".mix", L".flt", L".m3d", L".manifest", L".local"
    };
    WIN32_FIND_DATAW ffd{};
    HANDLE hFind = FindFirstFileW((dir / L"*").c_str(), &ffd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (std::wcscmp(ffd.cFileName, L".") == 0 || std::wcscmp(ffd.cFileName, L"..") == 0) continue;
        const std::filesystem::path entry = dir / ffd.cFileName;
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) RemoveDirectoryW(entry.c_str());
            else DeleteFileW(entry.c_str());
            continue;
        }
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        bool allowed = false;
        for (const wchar_t* name : allowedNames) {
            if (_wcsicmp(ffd.cFileName, name) == 0) { allowed = true; break; }
        }
        if (allowed) continue;
        const wchar_t* dot = std::wcsrchr(ffd.cFileName, L'.');
        if (!dot) continue;
        for (const wchar_t* ext : kBinaryExts) {
            if (_wcsicmp(dot, ext) == 0) {
                EnsureProtectedAdminObject(entry, false);
                LoaderWinUtils::DeleteFileClearReadOnlyW(entry.c_str(), ffd.dwFileAttributes);
                break;
            }
        }
    } while (FindNextFileW(hFind, &ffd));
    FindClose(hFind);
}

inline bool EnsureSafeDirectory(const std::filesystem::path& dir) noexcept {
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        return false;
    }
    return IsNonReparseDirectory(dir);
}

inline bool EnsureRuntimeDirectories(const std::filesystem::path& runtimeDir, bool protectedElevated = false) {
    const std::filesystem::path runtimeRoot = runtimeDir.parent_path();
    const std::filesystem::path sodafatRoot = runtimeRoot.parent_path();
    const std::filesystem::path wc3Root = sodafatRoot.parent_path();
    if (wc3Root.empty() || sodafatRoot.empty() || runtimeRoot.empty()) return false;
    if (protectedElevated) {
        if (wc3Root.parent_path().empty() || !IsNonReparseDirectory(wc3Root.parent_path())) return false;
    } else if (!wc3Root.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(wc3Root.parent_path(), ec);
    }
    const std::filesystem::path dirs[] = {
        wc3Root, sodafatRoot, runtimeRoot, runtimeDir,
        runtimeDir / L"bin", runtimeDir / L"plugin", runtimeDir / L"plugin" / L"warcraft3"
    };
    for (const auto& d : dirs) {
        const bool ok = protectedElevated ? EnsureProtectedAdminObject(d, true) : EnsureSafeDirectory(d);
        if (!ok) return false;
    }
    return true;
}

inline bool TargetMatchesSizeAndCrc32(const std::filesystem::path& target, uint32_t expectedSize, uint32_t expectedCrc32);

inline bool WriteFileIfDifferent(
    const std::filesystem::path& target,
    const BYTE* data,
    DWORD size,
    bool protectedElevated = false) {
    if (protectedElevated) {
        if (!IsPathOwnedByAdminOrSystem(target.parent_path(), true)) return false;
    } else if (!IsNonReparseDirectory(target.parent_path())) {
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
        if (!IsNonReparseDirectory(target.parent_path())) return false;
    }

    const DWORD preAttrs = GetFileAttributesW(target.c_str());
    if (preAttrs != INVALID_FILE_ATTRIBUTES &&
        (preAttrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        return false;
    }

    if (TargetMatchesExactBytes(target, data, size, protectedElevated)) {
        return !protectedElevated || EnsureProtectedAdminObject(target, false);
    }

    static std::atomic<uint32_t> s_tmpCounter{0};
    std::filesystem::path tmp;
    HANDLE hOut = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 4; ++attempt) {
        wchar_t suffix[96] = {};
        swprintf_s(
            suffix, L".tmp.%lu.%lu.%llu.%u",
            GetCurrentProcessId(), GetCurrentThreadId(),
            static_cast<unsigned long long>(GetTickCount64()),
            s_tmpCounter.fetch_add(1, std::memory_order_relaxed));
        tmp = target;
        tmp += suffix;
        hOut = CreateFileW(
            tmp.c_str(), GENERIC_WRITE, 0, nullptr,
            protectedElevated ? CREATE_NEW : CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (hOut != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (hOut == INVALID_HANDLE_VALUE) return false;

    DWORD totalWritten = 0;
    bool writeOk = true;
    while (totalWritten < size) {
        DWORD chunkWritten = 0;
        if (!WriteFile(hOut, data + totalWritten, size - totalWritten, &chunkWritten, nullptr) || chunkWritten == 0) {
            writeOk = false;
            break;
        }
        totalWritten += chunkWritten;
    }
    CloseHandle(hOut);
    if (!writeOk || totalWritten != size || (protectedElevated && !EnsureProtectedAdminObject(tmp, false))) {
        DeleteFileW(tmp.c_str());
        return false;
    }

    const DWORD existingAttrs = GetFileAttributesW(target.c_str());
    if (existingAttrs != INVALID_FILE_ATTRIBUTES) {
        if ((existingAttrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            DeleteFileW(tmp.c_str());
            return false;
        }
        if (protectedElevated) EnsureProtectedAdminObject(target, false);
        if (existingAttrs & FILE_ATTRIBUTE_READONLY) {
            SetFileAttributesW(target.c_str(), existingAttrs & ~FILE_ATTRIBUTE_READONLY);
        }
    }

    if (MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return !protectedElevated || EnsureProtectedAdminObject(target, false);
    }

    const DWORD moveErr = GetLastError();
    DeleteFileW(tmp.c_str());
    if (moveErr == ERROR_SHARING_VIOLATION || moveErr == ERROR_ACCESS_DENIED) {
        if (protectedElevated) {
            return TargetMatchesExactBytes(target, data, size, true) &&
                   EnsureProtectedAdminObject(target, false);
        }
        return TargetMatchesSizeAndCrc32(target, size, DeflateDecode::Crc32(data, size));
    }
    return false;
}

inline constexpr uint32_t kMaxSfz1UncompressedBytes = 64u * 1024u * 1024u;

inline constexpr const char kLegacyNativeDefaultEverConfig[] =
    "[MapTest]\r\n"
    "LaunchRenderingEngine = Direct3D 8\r\n"
    "LaunchWindowed = 1\r\n"
    "LaunchFullWindowed = 0\r\n"
    "LaunchWideScreenSupport = 1\r\n"
    "LaunchLockingMouse = 0\r\n"
    "LaunchFixedRatioWindowed = 0\r\n"
    "LaunchDisableSecurityAccess = 1\r\n";

#define WC3_DEFAULT_EVER_CONFIG_BODY(NL) \
    "[FeatureToggle]" NL \
    "EnableManualNewId = 0" NL \
    "EnableShowInternalAttributeId = 0" NL \
    "EnableTriggerCopyEncodingAutoConversion = 1" NL \
    "[Font]" NL \
    "FontEnable = 0" NL \
    "FontName = " NL \
    "FontSize = 12" NL \
    "[HostTest]" NL \
    "Option = 0" NL \
    "[MapSave]" NL \
    "Option = 0" NL \
    "[MapTest]" NL \
    "EnableHost = 0" NL \
    "EnableMapSlk = 0" NL \
    "EnableMlScript = 0" NL \
    "LaunchDisableSecurityAccess = 0" NL \
    "LaunchFastLoad = 0" NL \
    "LaunchFixedRatioWindowed = 0" NL \
    "LaunchFullWindowed = 1" NL \
    "LaunchLockingMouse = 1" NL \
    "LaunchRenderingEngine = OpenGL" NL \
    "LaunchWideScreenSupport = 1" NL \
    "LaunchWindowed = 1" NL \
    "MlScriptFolder =  " NL \
    "UserName = " NL \
    "VirtualMpq =  " NL \
    "[PJass]" NL \
    "Option = 0" NL \
    "[ScriptCompiler]" NL \
    "EnableCJass = 0" NL \
    "EnableJassHelper = 1" NL \
    "EnableJassHelperDebug = 0" NL \
    "EnableJassHelperOptimization = 0" NL \
    "EnableJassHelperScriptOnly = 0" NL \
    "[ScriptInjection]" NL \
    "Option = 0" NL \
    "[ThirdPartyPlugin]" NL \
    "EnableDarkMode = 0" NL \
    "EnableDotNetSupport = 0" NL \
    "EnableMapHelper = 0" NL \
    "EnableTesh = 1" NL \
    "EnableYDTrigger = 1" NL \
    "[War3Patch]" NL \
    "Option = 0"

inline constexpr const char kDefaultEverConfig[] = WC3_DEFAULT_EVER_CONFIG_BODY("\r\n") "\r\n";
inline constexpr const char kLauncherDefaultEverConfigLf[] = WC3_DEFAULT_EVER_CONFIG_BODY("\n");
#undef WC3_DEFAULT_EVER_CONFIG_BODY

inline constexpr const char kDefaultPluginConfig[] =
    "[Enable]\r\n"
    "yd_jass_api.dll = 1\r\n"
    "yd_jass_debug.dll = 0\r\n"
    "yd_lua_engine.dll = 1\r\n"
    "kkapi.dll = 1\r\n"
    "kkapi_local_plugin.dll = 1\r\n";

inline constexpr const char kLauncherDefaultPluginConfigLf[] =
    "[Enable]\n"
    "kkapi.dll = 1\n"
    "kkapi_local_plugin.dll = 1\n"
    "yd_jass_api.dll = 1\n"
    "yd_jass_debug.dll = 0\n"
    "yd_leak_monitor.dll = 1\n"
    "yd_lua_engine.dll = 1\n"
    "yd_mutil_warcraft3.dll = 1\n"
    "yd_size_limit.dll = 1\n"
    "yd_virtual_mpq.dll = 1";

inline std::string NormalizeIniLineEndings(const char* data, size_t len) {
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '\r' && i + 1 < len && data[i + 1] == '\n') continue;
        out.push_back(data[i]);
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

inline bool TargetMatchesDefaultConfigTemplate(const std::filesystem::path& target, bool isEverConfig) {
    std::vector<BYTE> buf;
    if (!LoaderWinUtils::ReadRegularFileBytesW(target.c_str(), buf, 4096u) || buf.empty()) return false;
    const std::string actual = NormalizeIniLineEndings(reinterpret_cast<const char*>(buf.data()), buf.size());
    const auto matchesText = [&](const char* tpl) {
        return actual == NormalizeIniLineEndings(tpl, std::strlen(tpl));
    };
    if (isEverConfig) {
        return matchesText(kDefaultEverConfig) ||
               matchesText(kLegacyNativeDefaultEverConfig) ||
               matchesText(kLauncherDefaultEverConfigLf);
    }
    return matchesText(kDefaultPluginConfig) || matchesText(kLauncherDefaultPluginConfigLf);
}

inline bool MigrateLegacyConfigIfNeeded(
    const std::filesystem::path& legacyFile,
    const std::filesystem::path& runtimeTarget,
    bool isEverConfig = true,
    bool protectedElevated = false) {
    std::vector<BYTE> buffer;
    if (!LoaderWinUtils::ReadRegularFileBytesW(legacyFile.c_str(), buffer, 1024ULL * 1024ULL)) {
        const DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
    }
    if (buffer.empty()) return true;
    if (HasNonEmptyTargetFile(runtimeTarget) &&
        !TargetMatchesDefaultConfigTemplate(runtimeTarget, isEverConfig)) {
        return true;
    }
    return WriteFileIfDifferent(runtimeTarget, buffer.data(), static_cast<DWORD>(buffer.size()), protectedElevated) &&
           HasNonEmptyTargetFile(runtimeTarget);
}

inline void CleanupResidualWar3LaunchDirectory(const std::filesystem::path& legacyDir, const std::filesystem::path& runtimeDir) {
    if (!IsNonReparseDirectory(legacyDir)) return;
    std::error_code ec;
    if (std::filesystem::exists(legacyDir / L"YDWE.exe", ec)) return;

    const bool runtimeReady = EnsureRuntimeDirectories(runtimeDir);
    const auto legacyBin = legacyDir / L"bin";
    const auto legacyW3 = legacyDir / L"plugin" / L"warcraft3";
    const bool hasLegacyBin = IsNonReparseDirectory(legacyBin);
    const bool hasLegacyW3 = IsNonReparseDirectory(legacyDir / L"plugin") && IsNonReparseDirectory(legacyW3);
    const bool everSafeToDelete = runtimeReady && hasLegacyBin &&
        MigrateLegacyConfigIfNeeded(legacyBin / L"EverConfig.cfg", runtimeDir / L"bin" / L"EverConfig.cfg", true);
    const bool pluginCfgSafeToDelete = runtimeReady && hasLegacyW3 &&
        MigrateLegacyConfigIfNeeded(legacyW3 / L"config.cfg", runtimeDir / L"plugin" / L"warcraft3" / L"config.cfg", false);

    const std::filesystem::path cacheDir = legacyDir / L"cache";
    if (IsNonReparseDirectory(cacheDir)) {
        bool hasLink = false;
        std::vector<std::filesystem::path> files, dirs, stack{ cacheDir };
        while (!hasLink && !stack.empty()) {
            std::filesystem::path cur = std::move(stack.back());
            stack.pop_back();
            dirs.push_back(cur);
            WIN32_FIND_DATAW ffd{};
            HANDLE hFind = FindFirstFileW((cur / L"*").c_str(), &ffd);
            if (hFind == INVALID_HANDLE_VALUE) continue;
            do {
                if (std::wcscmp(ffd.cFileName, L".") == 0 || std::wcscmp(ffd.cFileName, L"..") == 0) continue;
                if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) { hasLink = true; break; }
                std::filesystem::path child = cur / ffd.cFileName;
                ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? stack : files).push_back(std::move(child));
            } while (FindNextFileW(hFind, &ffd));
            FindClose(hFind);
        }
        if (!hasLink) {
            for (const auto& f : files) {
                const DWORD a = GetFileAttributesW(f.c_str());
                if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
                    LoaderWinUtils::DeleteFileClearReadOnlyW(f.c_str(), a);
                }
            }
            for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) RemoveDirectoryW(it->c_str());
        }
    }

    auto deleteOrphanIfSafe = [](const std::filesystem::path& orphanPath, const std::filesystem::path* requiredTarget, bool migrated) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(orphanPath.c_str(), GetFileExInfoStandard, &fad)) return;
        if ((fad.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) return;
        const uint64_t orphanSize = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (orphanSize > 0 && requiredTarget != nullptr &&
            (!migrated || orphanSize > 1024ULL * 1024ULL || !HasNonEmptyTargetFile(*requiredTarget))) {
            return;
        }
        LoaderWinUtils::DeleteFileClearReadOnlyW(orphanPath.c_str(), fad.dwFileAttributes);
    };

    if (hasLegacyBin) {
        const auto runtimeEver = runtimeDir / L"bin" / L"EverConfig.cfg";
        deleteOrphanIfSafe(legacyBin / L"EverConfig.cfg", &runtimeEver, everSafeToDelete);
        deleteOrphanIfSafe(legacyBin / L"YDWEConfig.exe", nullptr, true);
    }
    if (hasLegacyW3) {
        const auto runtimePluginCfg = runtimeDir / L"plugin" / L"warcraft3" / L"config.cfg";
        deleteOrphanIfSafe(legacyW3 / L"config.cfg", &runtimePluginCfg, pluginCfgSafeToDelete);
    }

    for (const auto& d : { legacyW3, legacyDir / L"plugin", legacyBin, legacyDir }) {
        if (IsNonReparseDirectory(d)) RemoveDirectoryW(d.c_str());
    }
}

inline bool TargetMatchesSizeAndCrc32(const std::filesystem::path& target, uint32_t expectedSize, uint32_t expectedCrc32) {
    HANDLE hExisting = LoaderWinUtils::OpenNoReparseFileW(target.c_str(), GENERIC_READ, FILE_FLAG_SEQUENTIAL_SCAN);
    if (hExisting == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION bhfi{};
    LARGE_INTEGER fileSize{};
    bool matched = false;
    if (GetFileInformationByHandle(hExisting, &bhfi) &&
        (bhfi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
        GetFileSizeEx(hExisting, &fileSize) &&
        fileSize.QuadPart == static_cast<LONGLONG>(expectedSize)) {
        if (expectedSize == 0) {
            matched = (expectedCrc32 == DeflateDecode::Crc32(nullptr, 0));
        } else {
            uint8_t chunk[65536];
            uint32_t crc = 0xFFFFFFFFu;
            uint32_t remaining = expectedSize;
            bool readOk = true;
            while (remaining > 0) {
                const DWORD toRead = remaining < sizeof(chunk) ? remaining : static_cast<DWORD>(sizeof(chunk));
                DWORD bytesRead = 0;
                if (!ReadFile(hExisting, chunk, toRead, &bytesRead, nullptr) || bytesRead == 0) {
                    readOk = false;
                    break;
                }
                crc = DeflateDecode::Crc32Update(crc, chunk, bytesRead);
                remaining -= bytesRead;
            }
            matched = readOk && ((crc ^ 0xFFFFFFFFu) == expectedCrc32);
        }
    }
    CloseHandle(hExisting);
    return matched;
}

struct WarmManifestEntry {
    WORD id;
    uint16_t reserved;
    uint32_t rawSize;
    uint32_t rawCrc;
    DWORD volumeSerial;
    DWORD fileIndexHigh;
    DWORD fileIndexLow;
    DWORD writeTimeHigh;
    DWORD writeTimeLow;
};

struct WarmRuntimeManifest {
    uint32_t magic;      // '1MFS' ("SFM1")
    uint32_t version;    // 1
    uint32_t peStamp;
    uint32_t peSizeOfImage;
    uint32_t peCheckSum;
    uint32_t entryCount;
    WarmManifestEntry entries[_countof(kResources)];
    uint32_t manifestCrc;
};

inline void ReadModuleBuildStamp(HMODULE hModule, uint32_t& stamp, uint32_t& imageSize, uint32_t& checkSum) noexcept {
    stamp = imageSize = checkSum = 0;
    if (!hModule) return;
    const auto base = reinterpret_cast<uintptr_t>(hModule);
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<size_t>(dos->e_lfanew));
        if (nt->Signature != IMAGE_NT_SIGNATURE) return;
        stamp = nt->FileHeader.TimeDateStamp;
        imageSize = nt->OptionalHeader.SizeOfImage;
        checkSum = nt->OptionalHeader.CheckSum;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        stamp = imageSize = checkSum = 0;
    }
}

inline bool QueryFileIdentity(const std::filesystem::path& path, uint32_t& outSize, WarmManifestEntry& outEntry) noexcept {
    HANDLE h = LoaderWinUtils::OpenNoReparseFileW(path.c_str(), FILE_READ_ATTRIBUTES);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION bhfi{};
    const bool ok = GetFileInformationByHandle(h, &bhfi) &&
        (bhfi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
        bhfi.nFileSizeHigh == 0;
    CloseHandle(h);
    if (!ok) return false;
    outSize = bhfi.nFileSizeLow;
    outEntry.volumeSerial = bhfi.dwVolumeSerialNumber;
    outEntry.fileIndexHigh = bhfi.nFileIndexHigh;
    outEntry.fileIndexLow = bhfi.nFileIndexLow;
    outEntry.writeTimeHigh = bhfi.ftLastWriteTime.dwHighDateTime;
    outEntry.writeTimeLow = bhfi.ftLastWriteTime.dwLowDateTime;
    return true;
}

inline bool TryVerifyWarmManifest(
    HMODULE hModule,
    const std::filesystem::path& runtimeDir,
    const uint32_t expectedSizes[_countof(kResources)],
    const uint32_t expectedCrcs[_countof(kResources)]) noexcept {
    HANDLE h = LoaderWinUtils::OpenNoReparseFileW((runtimeDir / L"runtime_manifest.bin").c_str(), GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) return false;
    WarmRuntimeManifest m{};
    DWORD readBytes = 0;
    BY_HANDLE_FILE_INFORMATION mInfo{};
    const bool readOk = GetFileInformationByHandle(h, &mInfo) &&
        (mInfo.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
        mInfo.nFileSizeHigh == 0 && mInfo.nFileSizeLow == sizeof(m) &&
        ReadFile(h, &m, sizeof(m), &readBytes, nullptr) && readBytes == sizeof(m);
    CloseHandle(h);
    if (!readOk || m.magic != 0x314D4653u || m.version != 1u || m.entryCount != _countof(kResources)) return false;
    if (DeflateDecode::Crc32(reinterpret_cast<const uint8_t*>(&m), offsetof(WarmRuntimeManifest, manifestCrc)) != m.manifestCrc) {
        return false;
    }
    uint32_t peStamp = 0, peSize = 0, peSum = 0;
    ReadModuleBuildStamp(hModule, peStamp, peSize, peSum);
    if (m.peStamp != peStamp || m.peSizeOfImage != peSize || m.peCheckSum != peSum) return false;

    for (size_t i = 0; i < _countof(kResources); ++i) {
        const auto& e = m.entries[i];
        if (e.id != kResources[i].id || e.rawSize != expectedSizes[i] || e.rawCrc != expectedCrcs[i]) return false;
        uint32_t actualSize = 0;
        WarmManifestEntry cur{};
        if (!QueryFileIdentity(runtimeDir / kResources[i].relativePath, actualSize, cur) ||
            actualSize != e.rawSize ||
            cur.volumeSerial != e.volumeSerial ||
            cur.fileIndexHigh != e.fileIndexHigh || cur.fileIndexLow != e.fileIndexLow ||
            cur.writeTimeHigh != e.writeTimeHigh || cur.writeTimeLow != e.writeTimeLow) {
            return false;
        }
    }
    return HasNonEmptyTargetFile(runtimeDir / L"bin" / L"EverConfig.cfg") &&
           HasNonEmptyTargetFile(runtimeDir / L"plugin" / L"warcraft3" / L"config.cfg");
}

inline void WriteWarmManifest(
    HMODULE hModule,
    const std::filesystem::path& runtimeDir,
    const uint32_t expectedSizes[_countof(kResources)],
    const uint32_t expectedCrcs[_countof(kResources)]) noexcept {
    WarmRuntimeManifest m{};
    m.magic = 0x314D4653u;
    m.version = 1u;
    ReadModuleBuildStamp(hModule, m.peStamp, m.peSizeOfImage, m.peCheckSum);
    m.entryCount = _countof(kResources);
    for (size_t i = 0; i < _countof(kResources); ++i) {
        m.entries[i].id = kResources[i].id;
        m.entries[i].rawSize = expectedSizes[i];
        m.entries[i].rawCrc = expectedCrcs[i];
        uint32_t actualSize = 0;
        if (!QueryFileIdentity(runtimeDir / kResources[i].relativePath, actualSize, m.entries[i]) ||
            actualSize != expectedSizes[i]) {
            return;
        }
    }
    m.manifestCrc = DeflateDecode::Crc32(reinterpret_cast<const uint8_t*>(&m), offsetof(WarmRuntimeManifest, manifestCrc));
    WriteFileIfDifferent(runtimeDir / L"runtime_manifest.bin", reinterpret_cast<const BYTE*>(&m), static_cast<DWORD>(sizeof(m)), false);
}

inline bool ExtractFromModule(HMODULE hModule, const std::filesystem::path& runtimeDir, bool protectedElevated = false, bool allowParallel = true) {
    if (!hModule || !EnsureRuntimeDirectories(runtimeDir, protectedElevated)) return false;
    if (protectedElevated) {
        CleanUnexpectedProtectedBinaries(runtimeDir / L"bin", { L"YDWEConfig.exe", L"ydbase.dll", L"scriptrunner.dll", L"EverConfig.cfg" });
        CleanUnexpectedProtectedBinaries(runtimeDir / L"plugin" / L"warcraft3", { L"yd_loader.dll", L"yd_jass_api.dll", L"yd_lua_engine.dll", L"kkapi.dll", L"kkapi_local_plugin.dll", L"config.cfg" });
    }

    struct ResolvedResource {
        const BYTE* bytes = nullptr;
        DWORD size = 0;
        bool isSfz1 = false;
        uint32_t rawSize = 0;
        uint32_t rawCrc = 0;
    };
    constexpr size_t kResCount = _countof(kResources);
    ResolvedResource resolved[kResCount]{};
    uint32_t expectedSizes[kResCount]{};
    uint32_t expectedCrcs[kResCount]{};
    bool allResolved = true;
    for (size_t i = 0; i < kResCount; ++i) {
        HRSRC hResInfo = FindResourceW(hModule, MAKEINTRESOURCEW(kResources[i].id), MAKEINTRESOURCEW(10));
        HGLOBAL hResData = hResInfo ? LoadResource(hModule, hResInfo) : nullptr;
        const BYTE* bytes = hResData ? static_cast<const BYTE*>(LockResource(hResData)) : nullptr;
        const DWORD size = hResInfo ? SizeofResource(hModule, hResInfo) : 0;
        if (!bytes || size == 0) { allResolved = false; continue; }
        resolved[i].bytes = bytes;
        resolved[i].size = size;
        if (DeflateDecode::ParseSfz1Header(bytes, size, resolved[i].rawSize, resolved[i].rawCrc)) {
            resolved[i].isSfz1 = true;
            if (resolved[i].rawSize == 0 || resolved[i].rawSize > kMaxSfz1UncompressedBytes) {
                allResolved = false;
                continue;
            }
            expectedSizes[i] = resolved[i].rawSize;
            expectedCrcs[i] = resolved[i].rawCrc;
        } else {
            expectedSizes[i] = size;
            expectedCrcs[i] = DeflateDecode::Crc32(bytes, size);
        }
    }

    // Non-elevated warm startup fast path: O(1) NTFS handle metadata stat vs reading/CRCing 5.6MB.
    if (!protectedElevated && allResolved && TryVerifyWarmManifest(hModule, runtimeDir, expectedSizes, expectedCrcs)) {
        return true;
    }

    std::atomic<bool> allPresent{ allResolved };
    const auto processOne = [&](size_t i) {
        const auto& r = resolved[i];
        if (!r.bytes || r.size == 0) { allPresent.store(false, std::memory_order_relaxed); return; }
        const std::filesystem::path targetPath = runtimeDir / kResources[i].relativePath;
        if (r.isSfz1) {
            if (r.rawSize == 0 || r.rawSize > kMaxSfz1UncompressedBytes) {
                allPresent.store(false, std::memory_order_relaxed);
                return;
            }
            if (!protectedElevated && TargetMatchesSizeAndCrc32(targetPath, r.rawSize, r.rawCrc)) return;
            std::vector<BYTE> unpacked(r.rawSize);
            if (!DeflateDecode::UnpackSfz1ToBuffer(r.bytes, r.size, unpacked.data(), r.rawSize) ||
                !WriteFileIfDifferent(targetPath, unpacked.data(), r.rawSize, protectedElevated)) {
                allPresent.store(false, std::memory_order_relaxed);
            }
        } else if (!WriteFileIfDifferent(targetPath, r.bytes, r.size, protectedElevated)) {
            allPresent.store(false, std::memory_order_relaxed);
        }
    };

    std::atomic<size_t> nextIndex{ 0 };
    const unsigned hw = allowParallel ? std::thread::hardware_concurrency() : 1u;
    const size_t workerCount = (allowParallel && hw > 1u) ? (hw < kResCount ? hw : kResCount) : 1u;
    if (workerCount > 1u) {
        std::vector<std::thread> workers;
        workers.reserve(workerCount - 1u);
        const auto loop = [&]() {
            for (;;) {
                const size_t idx = nextIndex.fetch_add(1u, std::memory_order_relaxed);
                if (idx >= kResCount) break;
                processOne(idx);
            }
        };
        try {
            for (size_t w = 1; w < workerCount; ++w) workers.emplace_back(loop);
        } catch (...) {
        }
        loop();
        for (auto& t : workers) {
            if (t.joinable()) t.join();
        }
    } else {
        for (size_t i = 0; i < kResCount; ++i) processOne(i);
    }

    auto ensureDefaultCfg = [&](const std::filesystem::path& cfgPath, const char* content, size_t len) {
        if (!HasNonEmptyTargetFile(cfgPath)) {
            WriteFileIfDifferent(cfgPath, reinterpret_cast<const BYTE*>(content), static_cast<DWORD>(len), protectedElevated);
        } else if (protectedElevated) {
            EnsureProtectedAdminObject(cfgPath, false);
        }
    };
    ensureDefaultCfg(runtimeDir / L"bin" / L"EverConfig.cfg", kDefaultEverConfig, sizeof(kDefaultEverConfig) - 1);
    ensureDefaultCfg(runtimeDir / L"plugin" / L"warcraft3" / L"config.cfg", kDefaultPluginConfig, sizeof(kDefaultPluginConfig) - 1);

    const bool ok = allPresent.load(std::memory_order_acquire);
    if (ok && !protectedElevated) {
        WriteWarmManifest(hModule, runtimeDir, expectedSizes, expectedCrcs);
    }
    return ok;
}

enum class GameDllVersionStatus {
    Exact127a,
    UnsupportedVersion,
    Unknown
};

// Reads RT_VERSION directly from the mapped module image without version.dll or LoadLibrary.
inline GameDllVersionStatus CheckGameDllVersion127a(
    HMODULE hGameDll,
    uint16_t* outMajor = nullptr,
    uint16_t* outMinor = nullptr,
    uint16_t* outBuild = nullptr,
    uint16_t* outRevision = nullptr) noexcept {
    uint16_t major = 0, minor = 0, build = 0, rev = 0;
    if (!LoaderWinUtils::ReadModuleFixedVersion(hGameDll, &major, &minor, &build, &rev)) {
        if (outMajor) *outMajor = 0;
        if (outMinor) *outMinor = 0;
        if (outBuild) *outBuild = 0;
        if (outRevision) *outRevision = 0;
        return GameDllVersionStatus::Unknown;
    }
    if (outMajor) *outMajor = major;
    if (outMinor) *outMinor = minor;
    if (outBuild) *outBuild = build;
    if (outRevision) *outRevision = rev;
    return (major == 1u && minor == 27u && build == 0u && rev == 52240u)
        ? GameDllVersionStatus::Exact127a
        : GameDllVersionStatus::UnsupportedVersion;
}

inline void RepairRelocatedLanguageFixPatch(HMODULE hGameDll) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(hGameDll);
    if (base == 0 || base == 0x6F000000u) return;
    if (CheckGameDllVersion127a(hGameDll) == GameDllVersionStatus::UnsupportedVersion) return;
    auto* patchSite = reinterpret_cast<uint8_t*>(base + 0x000E8EEAu);
    MEMORY_BASIC_INFORMATION mbi{};
    constexpr DWORD kReadableMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if (VirtualQuery(patchSite, &mbi, sizeof(mbi)) != sizeof(mbi) ||
        mbi.State != MEM_COMMIT ||
        mbi.AllocationBase != reinterpret_cast<PVOID>(hGameDll) ||
        (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 ||
        (mbi.Protect & kReadableMask) == 0) {
        return;
    }
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    if (regionEnd < reinterpret_cast<uintptr_t>(patchSite) ||
        (regionEnd - reinterpret_cast<uintptr_t>(patchSite)) < 6u) {
        return;
    }
    const uint32_t expectedCorrupted = 0x90000003u + static_cast<uint32_t>(base - 0x6F000000u);
    if (patchSite[0] == 0xB8 && patchSite[1] == 0xA8 &&
        *reinterpret_cast<const uint32_t*>(patchSite + 2) == expectedCorrupted) {
        const uint32_t fixed = 0x90000003u;
        LoaderWinUtils::PatchCodeBytes(patchSite + 2, &fixed, sizeof(fixed));
    }
}

inline bool InitializeIfNeeded(const std::string& basePathUtf8, bool underLoaderLock = false) {
    if (HMODULE hGameEarly = GetModuleHandleW(L"Game.dll")) {
        RepairRelocatedLanguageFixPatch(hGameEarly);
    }
    if (GetModuleHandleW(L"ydbase.dll") != nullptr || GetModuleHandleW(L"yd_loader.dll") != nullptr) {
        return true;
    }
    HMODULE hGame = GetModuleHandleW(L"Game.dll");
    if (!hGame || GetProcAddress(hGame, "GameMain") == nullptr) return false;
    {
        uint16_t verMajor = 0, verMinor = 0, verBuild = 0, verRev = 0;
        if (CheckGameDllVersion127a(hGame, &verMajor, &verMinor, &verBuild, &verRev) == GameDllVersionStatus::UnsupportedVersion) {
            char msg[192] = {};
            std::snprintf(msg, sizeof(msg),
                "[JapiEmbeddedRuntime] Warning: Game.dll version %u.%u.%u.%u is not 1.27.0.52240; "
                "skipping 1.27a embedded JAPI runtime initialization.\n",
                verMajor, verMinor, verBuild, verRev);
            OutputDebugStringA(msg);
            return false;
        }
    }
    HMODULE hSelf = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&InitializeIfNeeded), &hSelf) || !hSelf) {
        return false;
    }

    const std::wstring wideBase = Utf8ToWidePath(basePathUtf8);
    if (wideBase.empty()) return false;

    auto prependToPathEnv = [](const std::wstring& dirToPrepend) {
        std::wstring currentPath;
        for (;;) {
            const DWORD needed = GetEnvironmentVariableW(L"PATH", nullptr, 0);
            if (needed == 0) { currentPath.clear(); break; }
            currentPath.resize(needed);
            const DWORD written = GetEnvironmentVariableW(L"PATH", currentPath.data(), needed);
            if (written == 0) { currentPath.clear(); break; }
            if (written < needed) { currentPath.resize(written); break; }
        }
        const std::wstring newPath = dirToPrepend + (currentPath.empty() ? L"" : (L";" + currentPath));
        SetEnvironmentVariableW(L"PATH", newPath.c_str());
    };
    auto loadAndInitLoader = [](const std::filesystem::path& loaderPath) -> bool {
        HMODULE hLoader = LoadLibraryW(loaderPath.c_str());
        if (!hLoader) return false;
        if (auto fnInit = reinterpret_cast<void(__cdecl*)()>(GetProcAddress(hLoader, "Initialize"))) {
            fnInit();
        }
        return true;
    };

    const bool elevated = IsProcessElevated();
    const std::filesystem::path runtimeDir = elevated
        ? GetProtectedElevatedRuntimeDirectory(wideBase, !underLoaderLock)
        : GetRuntimeDirectory(wideBase, !underLoaderLock);
    if (runtimeDir.empty()) return false;

    const std::filesystem::path legacyDir = std::filesystem::path(wideBase) / L"war3launch";
    if (IsNonReparseDirectory(legacyDir)) {
        const std::filesystem::path extLoader = legacyDir / L"plugin" / L"warcraft3" / L"yd_loader.dll";
        const bool hasExternalLauncher =
            IsNonReparseDirectory(legacyDir / L"bin") &&
            IsNonReparseDirectory(legacyDir / L"plugin") &&
            IsNonReparseDirectory(legacyDir / L"plugin" / L"warcraft3") &&
            HasNonEmptyTargetFile(legacyDir / L"bin" / L"YDWEConfig.exe") &&
            HasNonEmptyTargetFile(legacyDir / L"bin" / L"ydbase.dll") &&
            HasNonEmptyTargetFile(extLoader);
        const bool externalTrusted = !elevated ||
            (IsPathOwnedByAdminOrSystem(legacyDir, true) &&
             IsPathOwnedByAdminOrSystem(legacyDir / L"bin" / L"ydbase.dll", false) &&
             IsPathOwnedByAdminOrSystem(extLoader, false));
        if (hasExternalLauncher && externalTrusted) {
            prependToPathEnv((legacyDir / L"bin").wstring());
            if (loadAndInitLoader(extLoader)) return true;
        } else if (!hasExternalLauncher && !elevated) {
            CleanupResidualWar3LaunchDirectory(legacyDir, runtimeDir);
        }
    }

    if (!ExtractFromModule(hSelf, runtimeDir, elevated, !underLoaderLock)) return false;

    if (elevated) {
        const std::filesystem::path userRuntimeDir = GetRuntimeDirectory(wideBase, !underLoaderLock);
        if (!userRuntimeDir.empty() && userRuntimeDir != runtimeDir) {
            const auto migrateOne = [&](const wchar_t* rel, bool isEver) {
                const auto dst = runtimeDir / rel;
                if (MigrateLegacyConfigIfNeeded(userRuntimeDir / rel, dst, isEver, true)) {
                    EnsureProtectedAdminObject(dst, false);
                }
            };
            migrateOne(L"bin\\EverConfig.cfg", true);
            migrateOne(L"plugin\\warcraft3\\config.cfg", false);
        }
    }

    prependToPathEnv((runtimeDir / L"bin").wstring());
    const std::filesystem::path loaderPath = runtimeDir / L"plugin" / L"warcraft3" / L"yd_loader.dll";
    if (!HasNonEmptyTargetFile(loaderPath)) return false;
    if (elevated &&
        (!IsPathOwnedByAdminOrSystem(loaderPath, false) ||
         !IsPathOwnedByAdminOrSystem(runtimeDir / L"bin" / L"ydbase.dll", false))) {
        return false;
    }
    return loadAndInitLoader(loaderPath);
}

} // namespace JapiEmbeddedRuntime

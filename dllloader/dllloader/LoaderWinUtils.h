#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace LoaderWinUtils {

inline std::wstring MultiByteToWideStr(UINT codePage, DWORD flags, const char* src, int len) {
    if (!src || len == 0) return {};
    const int needed = MultiByteToWideChar(codePage, flags, src, len, nullptr, 0);
    if (needed <= 0) return {};
    const size_t outLen = (len < 0) ? static_cast<size_t>(needed - 1) : static_cast<size_t>(needed);
    std::wstring out(outLen, L'\0');
    if (outLen > 0) {
        MultiByteToWideChar(codePage, flags, src, len, out.data(), needed);
    }
    return out;
}

inline std::wstring Utf8ToWide(std::string_view utf8, DWORD flags = 0) {
    if (utf8.empty()) return {};
    return MultiByteToWideStr(CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()));
}

inline std::wstring MultiByteToWideAuto(const char* src, int len) {
    if (!src || len == 0) return {};
    std::wstring wide = MultiByteToWideStr(CP_UTF8, MB_ERR_INVALID_CHARS, src, len);
    return wide.empty() ? MultiByteToWideStr(CP_ACP, 0, src, len) : wide;
}

inline std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline std::wstring ReadEnvTrimmedW(const wchar_t* name) {
    wchar_t buf[4096] = {};
    const DWORD len = GetEnvironmentVariableW(name, buf, _countof(buf));
    if (len == 0 || len >= _countof(buf)) return {};
    std::wstring val(buf, len);
    if (val.find_first_not_of(L" \t\r\n") == std::wstring::npos) return {};
    return val;
}

inline bool IsNonReparseDirW(const wchar_t* path) noexcept {
    const DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

inline bool EnsureNonReparseDirW(const wchar_t* path) noexcept {
    if (!CreateDirectoryW(path, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    return IsNonReparseDirW(path);
}

struct ScopedHandle {
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit ScopedHandle(HANDLE h = INVALID_HANDLE_VALUE) noexcept : handle(h) {}
    ~ScopedHandle() { Reset(); }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    bool Valid() const noexcept { return handle && handle != INVALID_HANDLE_VALUE; }
    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (Valid()) CloseHandle(handle);
        handle = h;
    }
};

template <bool Exclusive>
struct ScopedSrwLock {
    SRWLOCK* lock;
    explicit ScopedSrwLock(SRWLOCK& l) noexcept : lock(&l) {
        if constexpr (Exclusive) AcquireSRWLockExclusive(lock);
        else AcquireSRWLockShared(lock);
    }
    explicit ScopedSrwLock(SRWLOCK* l) noexcept : lock(l) {
        if constexpr (Exclusive) AcquireSRWLockExclusive(lock);
        else AcquireSRWLockShared(lock);
    }
    ~ScopedSrwLock() {
        if constexpr (Exclusive) ReleaseSRWLockExclusive(lock);
        else ReleaseSRWLockShared(lock);
    }
    ScopedSrwLock(const ScopedSrwLock&) = delete;
    ScopedSrwLock& operator=(const ScopedSrwLock&) = delete;
};

using ScopedSrwExclusive = ScopedSrwLock<true>;
using ScopedSrwShared = ScopedSrwLock<false>;

inline bool HasNonEmptyRegularFileW(const wchar_t* path) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    return fad.nFileSizeHigh != 0 || fad.nFileSizeLow != 0;
}

inline HANDLE OpenNoReparseFileW(const wchar_t* path, DWORD access, DWORD extraFlags = 0) noexcept {
    return CreateFileW(
        path, access,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | extraFlags,
        nullptr);
}

inline bool ReadHandleExactBytes(HANDLE h, void* dst, DWORD size) noexcept {
    DWORD total = 0;
    while (total < size) {
        DWORD chunk = 0;
        if (!ReadFile(h, static_cast<uint8_t*>(dst) + total, size - total, &chunk, nullptr) || chunk == 0) {
            return false;
        }
        total += chunk;
    }
    return true;
}

inline bool ReadRegularFileBytesW(
    const wchar_t* path,
    std::vector<BYTE>& out,
    uint64_t maxSize,
    DWORD extraAccess = 0,
    bool (*handleCheck)(HANDLE) = nullptr) {
    out.clear();
    HANDLE h = OpenNoReparseFileW(path, GENERIC_READ | extraAccess);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION bhfi{};
    LARGE_INTEGER li{};
    bool ok = GetFileInformationByHandle(h, &bhfi) &&
        (bhfi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
        (!handleCheck || handleCheck(h)) &&
        GetFileSizeEx(h, &li) &&
        li.QuadPart >= 0 &&
        static_cast<uint64_t>(li.QuadPart) <= maxSize;
    if (ok && li.QuadPart > 0) {
        const DWORD sz = static_cast<DWORD>(li.QuadPart);
        out.resize(sz);
        ok = ReadHandleExactBytes(h, out.data(), sz);
        if (!ok) out.clear();
    }
    CloseHandle(h);
    return ok;
}

inline void DeleteFileClearReadOnlyW(const wchar_t* path, DWORD knownAttrs = INVALID_FILE_ATTRIBUTES) noexcept {
    const DWORD attrs = (knownAttrs == INVALID_FILE_ATTRIBUTES) ? GetFileAttributesW(path) : knownAttrs;
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(path, attrs & ~FILE_ATTRIBUTE_READONLY);
    }
    DeleteFileW(path);
}

inline bool IsMemoryAccessible(const void* ptr, size_t bytes, bool executable = false, bool writable = false) noexcept;

inline bool ReadModuleFixedVersion(
    HMODULE hModule,
    uint16_t* outMajor = nullptr,
    uint16_t* outMinor = nullptr,
    uint16_t* outBuild = nullptr,
    uint16_t* outRevision = nullptr,
    bool allowDataFileFallback = false) noexcept {
    if (outMajor) *outMajor = 0;
    if (outMinor) *outMinor = 0;
    if (outBuild) *outBuild = 0;
    if (outRevision) *outRevision = 0;
    if (!hModule) return false;

    auto readFromHandle = [&](HMODULE target) noexcept -> bool {
        const LPCWSTR kRtVersionW = MAKEINTRESOURCEW(16);
        HRSRC hRes = FindResourceW(target, MAKEINTRESOURCEW(1), kRtVersionW);
        if (!hRes) {
            struct Ctx { HRSRC found = nullptr; } ctx{};
            EnumResourceNamesW(
                target, kRtVersionW,
                [](HMODULE m, LPCWSTR type, LPWSTR name, LONG_PTR lp) -> BOOL {
                    reinterpret_cast<Ctx*>(lp)->found = FindResourceW(m, name, type);
                    return FALSE;
                },
                reinterpret_cast<LONG_PTR>(&ctx));
            hRes = ctx.found;
        }
        if (!hRes) return false;
        const DWORD resSize = SizeofResource(target, hRes);
        if (resSize < sizeof(VS_FIXEDFILEINFO) || resSize > 1024u * 1024u) return false;
        HGLOBAL hResData = LoadResource(target, hRes);
        const BYTE* raw = hResData ? static_cast<const BYTE*>(LockResource(hResData)) : nullptr;
        if (!raw) return false;
        for (DWORD off = 0; off + sizeof(VS_FIXEDFILEINFO) <= resSize; off += 4u) {
            VS_FIXEDFILEINFO ffi{};
            std::memcpy(&ffi, raw + off, sizeof(ffi));
            if (ffi.dwSignature == 0xFEEF04BDu && ffi.dwStrucVersion == 0x00010000u) {
                if (outMajor) *outMajor = HIWORD(ffi.dwFileVersionMS);
                if (outMinor) *outMinor = LOWORD(ffi.dwFileVersionMS);
                if (outBuild) *outBuild = HIWORD(ffi.dwFileVersionLS);
                if (outRevision) *outRevision = LOWORD(ffi.dwFileVersionLS);
                return true;
            }
        }
        return false;
    };

    const auto base = reinterpret_cast<uintptr_t>(hModule);
    const bool isDataFile = (base & 3u) != 0;
    bool hasPeHeader = isDataFile;
    if (!isDataFile && IsMemoryAccessible(hModule, sizeof(IMAGE_DOS_HEADER))) {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        hasPeHeader = dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew >= 0 && dos->e_lfanew <= 0x100000;
    }
    if (hasPeHeader && readFromHandle(hModule)) return true;
    if (!allowDataFileFallback) return false;

    wchar_t path[MAX_PATH * 4]{};
    const DWORD len = GetModuleFileNameW(hModule, path, _countof(path));
    if (!len || len >= _countof(path)) return false;
    HMODULE dataMod = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_AS_DATAFILE);
    if (!dataMod) return false;
    const bool ok = readFromHandle(dataMod);
    FreeLibrary(dataMod);
    return ok;
}

inline bool ReadModuleVersionDword(HMODULE hModule, DWORD& ms, DWORD& ls) noexcept {
    uint16_t maj = 0, min = 0, bld = 0, rev = 0;
    if (!ReadModuleFixedVersion(hModule, &maj, &min, &bld, &rev, true)) return false;
    ms = MAKELONG(min, maj);
    ls = MAKELONG(rev, bld);
    return true;
}

inline bool PinModuleByAddress(const void* addr, HMODULE* outMod = nullptr) noexcept {
    HMODULE mod = nullptr;
    const bool ok = GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(addr), &mod) != FALSE;
    if (outMod) *outMod = ok ? mod : nullptr;
    return ok;
}

inline bool IsMemoryAccessible(const void* ptr, size_t bytes, bool executable, bool writable) noexcept {
    if (!ptr || !bytes) return false;
    const auto start = reinterpret_cast<uintptr_t>(ptr);
    const auto end = start + bytes;
    if (end < start) return false;
    auto cursor = start;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi)) ||
            mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const DWORD prot = mbi.Protect & 0xFFu;
        const bool canRead = prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
            prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
        const bool canExec = prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
        const bool canWrite = prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
            prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
        if (!canRead || (executable && !canExec) || (writable && !canWrite)) return false;
        const auto next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= cursor) return false;
        cursor = next;
    }
    return true;
}

inline bool ValidatePe32Image(HMODULE module, size_t minImageSize, size_t* outSize = nullptr) noexcept {
    if (!IsMemoryAccessible(module, sizeof(IMAGE_DOS_HEADER))) return false;
    const auto base = reinterpret_cast<uintptr_t>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x100000) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + static_cast<size_t>(dos->e_lfanew));
    if (!IsMemoryAccessible(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->OptionalHeader.SizeOfImage < minImageSize) return false;
    if (outSize) *outSize = nt->OptionalHeader.SizeOfImage;
    return true;
}

inline size_t ClampUtf8Len(const char* text, size_t len, size_t maxBytes) noexcept {
    if (len <= maxBytes) return len;
    size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return cut;
}

inline bool IsCurrentProcessWindow(
    HWND hwnd,
    DWORD* outTid = nullptr,
    bool requireCurrentThread = false) noexcept {
    if (outTid) *outTid = 0;
    if (!hwnd || !IsWindow(hwnd)) return false;
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (!tid || pid != GetCurrentProcessId()) return false;
    if (requireCurrentThread && tid != GetCurrentThreadId()) return false;
    if (outTid) *outTid = tid;
    return true;
}

inline HWND FindWarcraftProcessWindow(
    DWORD pid = GetCurrentProcessId(),
    bool strictTopLevel = false,
    DWORD* outTid = nullptr) noexcept {
    struct State {
        HWND hwnd = nullptr;
        DWORD pid = 0;
        DWORD tid = 0;
        bool strict = false;
    } state{nullptr, pid, 0, strictTopLevel};

    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* s = reinterpret_cast<State*>(lParam);
        DWORD procId = 0;
        const DWORD tid = GetWindowThreadProcessId(hwnd, &procId);
        if (!tid || procId != s->pid || !IsWindowVisible(hwnd)) return TRUE;
        if (s->strict && ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || GetWindow(hwnd, GW_OWNER) != nullptr)) {
            return TRUE;
        }
        wchar_t className[128]{};
        if (!GetClassNameW(hwnd, className, _countof(className))) return TRUE;
        if (_wcsicmp(className, L"Black Warcraft III") == 0) {
            if (HWND child = FindWindowExW(hwnd, nullptr, L"Warcraft III", nullptr)) {
                DWORD childPid = 0;
                const DWORD childTid = GetWindowThreadProcessId(child, &childPid);
                if (!s->strict && (!childTid || childPid != s->pid)) return TRUE;
                s->hwnd = child;
                s->tid = childTid;
                return FALSE;
            }
        }
        bool isGame = _wcsicmp(className, L"Warcraft III") == 0;
        if (!isGame && s->strict) {
            wchar_t title[128]{};
            GetWindowTextW(hwnd, title, _countof(title));
            isGame = _wcsicmp(title, L"Warcraft III") == 0;
        }
        if (isGame) {
            s->hwnd = hwnd;
            s->tid = tid;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&state));

    if (outTid) *outTid = state.tid;
    return state.hwnd;
}

inline bool PatchCodeBytes(void* addr, const void* bytes, size_t size, DWORD protect = PAGE_EXECUTE_READWRITE) noexcept {
    DWORD oldProtect = 0;
    if (!VirtualProtect(addr, size, protect, &oldProtect)) return false;
    std::memcpy(addr, bytes, size);
    VirtualProtect(addr, size, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), addr, size);
    return true;
}

inline bool WritePointerSlot(void* slotAddr, uintptr_t value) noexcept {
    DWORD oldProtect = 0;
    if (!VirtualProtect(slotAddr, sizeof(uintptr_t), PAGE_READWRITE, &oldProtect)) return false;
    *reinterpret_cast<uintptr_t*>(slotAddr) = value;
    VirtualProtect(slotAddr, sizeof(uintptr_t), oldProtect, &oldProtect);
    return true;
}

} // namespace LoaderWinUtils

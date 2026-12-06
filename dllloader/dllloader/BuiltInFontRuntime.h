#pragma once
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include "DeflateDecode.h"
#include "LoaderWinUtils.h"

namespace BuiltInFontRuntime {

inline constexpr WORD kPanCjkFontResourceId = 5209;

inline bool HasFontExtensionFast(const char* filename) noexcept {
    if (!filename) return false;
    const size_t len = std::strlen(filename);
    if (len < 4) return false;
    const char* ext = filename + len - 4;
    if (ext[0] != '.') return false;
    const unsigned char c1 = static_cast<unsigned char>(ext[1]) | 0x20u;
    const unsigned char c2 = static_cast<unsigned char>(ext[2]) | 0x20u;
    const unsigned char c3 = static_cast<unsigned char>(ext[3]) | 0x20u;
    return (c1 == 't' && c2 == 't' && c3 == 'f') || (c1 == 'o' && c2 == 't' && c3 == 'f');
}

inline std::string NormalizeLowerBackslash(const char* filename) {
    std::string norm;
    norm.reserve(std::strlen(filename));
    for (const char* p = filename; *p; ++p) {
        unsigned char ch = static_cast<unsigned char>(*p);
        if (ch == '/') ch = '\\';
        else if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
        norm.push_back(static_cast<char>(ch));
    }
    return norm;
}

inline bool MatchesKnownWc3FontBase(const std::string& base) noexcept {
    static constexpr const char* kKnownWc3Fonts[] = {
        "dfst-m3u.ttf", "frizqt__.ttf", "nimrodmt.ttf", "tt5500m_.ttf", "arialn.ttf",
        "arheiuhk_bd.ttf", "dffn_b31.ttf", "dfheimd.ttf", "nim_____.ttf", "edosz.ttf"
    };
    for (const char* known : kKnownWc3Fonts) {
        if (base == known) return true;
    }
    return false;
}

inline bool IsBuiltInFontTarget(const char* filename) {
    if (!HasFontExtensionFast(filename)) return false;
    const std::string norm = NormalizeLowerBackslash(filename);
    size_t start = 0;
    while (start < norm.size()) {
        if (norm[start] == '\\') ++start;
        else if (start + 1 < norm.size() && norm[start] == '.' && norm[start + 1] == '\\') start += 2;
        else break;
    }
    if (start >= norm.size()) return false;
    const std::string rel = norm.substr(start);
    if (rel.rfind("fonts\\", 0) == 0) return true;
    const size_t slashPos = rel.find_last_of('\\');
    return MatchesKnownWc3FontBase(slashPos == std::string::npos ? rel : rel.substr(slashPos + 1));
}

inline bool IsKnownDefaultWc3Font(const char* filename) {
    if (!HasFontExtensionFast(filename)) return false;
    const std::string norm = NormalizeLowerBackslash(filename);
    const size_t slashPos = norm.find_last_of('\\');
    return MatchesKnownWc3FontBase(slashPos == std::string::npos ? norm : norm.substr(slashPos + 1));
}

inline const std::filesystem::path& GetGameDirectoryPath() {
    static std::once_flag s_dirOnce;
    static std::filesystem::path s_gameDir;
    std::call_once(s_dirOnce, []() {
        wchar_t exeBuf[32768] = {};
        const DWORD len = GetModuleFileNameW(nullptr, exeBuf, _countof(exeBuf));
        if (len > 0 && len < _countof(exeBuf)) {
            s_gameDir = std::filesystem::path(std::wstring(exeBuf, len)).parent_path();
        }
    });
    return s_gameDir;
}

struct LocalFontNegativeCache {
    SRWLOCK lock = SRWLOCK_INIT;
    std::unordered_map<std::string, DWORD> missingTicks;
    static constexpr DWORD kTtlMs = 2000u;
    static constexpr size_t kMaxEntries = 64u;
};

inline LocalFontNegativeCache& GetLocalFontNegativeCache() {
    static LocalFontNegativeCache s_cache;
    return s_cache;
}

inline void ClearLocalFontNegativeCache() {
    auto& cache = GetLocalFontNegativeCache();
    AcquireSRWLockExclusive(&cache.lock);
    cache.missingTicks.clear();
    ReleaseSRWLockExclusive(&cache.lock);
}

inline bool ResolveLocalDiskFontPath(const char* filename, std::filesystem::path& outPath) {
    if (!filename || !*filename) return false;
    const auto& gameDir = GetGameDirectoryPath();
    if (gameDir.empty()) return false;

    std::string cacheKey = NormalizeLowerBackslash(filename);
    const DWORD nowTick = GetTickCount();
    {
        auto& cache = GetLocalFontNegativeCache();
        AcquireSRWLockShared(&cache.lock);
        const auto it = cache.missingTicks.find(cacheKey);
        const bool hit = (it != cache.missingTicks.end() &&
            static_cast<DWORD>(nowTick - it->second) < LocalFontNegativeCache::kTtlMs);
        ReleaseSRWLockShared(&cache.lock);
        if (hit) return false;
    }

    std::wstring wide = LoaderWinUtils::MultiByteToWideStr(CP_UTF8, MB_ERR_INVALID_CHARS, filename, -1);
    if (wide.empty()) wide = LoaderWinUtils::MultiByteToWideStr(CP_ACP, 0, filename, -1);
    if (wide.empty()) return false;

    for (wchar_t& ch : wide) {
        if (ch == L'/') ch = L'\\';
    }
    size_t start = 0;
    while (start < wide.size()) {
        if (wide[start] == L'\\') ++start;
        else if (start + 1 < wide.size() && wide[start] == L'.' && wide[start + 1] == L'\\') start += 2;
        else break;
    }
    if (start >= wide.size()) return false;
    const std::wstring rel = wide.substr(start);
    if (rel.find(L':') != std::wstring::npos || rel.find(L"..") != std::wstring::npos) return false;

    std::filesystem::path direct = gameDir / rel;
    if (LoaderWinUtils::IsNonReparseDirW(direct.parent_path().c_str()) &&
        LoaderWinUtils::HasNonEmptyRegularFileW(direct.c_str())) {
        outPath = std::move(direct);
        return true;
    }
    if (rel.find(L'\\') == std::wstring::npos) {
        std::filesystem::path fontsDir = gameDir / L"Fonts";
        std::filesystem::path underFonts = fontsDir / rel;
        if (LoaderWinUtils::IsNonReparseDirW(fontsDir.c_str()) &&
            LoaderWinUtils::HasNonEmptyRegularFileW(underFonts.c_str())) {
            outPath = std::move(underFonts);
            return true;
        }
    }
    {
        auto& cache = GetLocalFontNegativeCache();
        AcquireSRWLockExclusive(&cache.lock);
        if (cache.missingTicks.size() >= LocalFontNegativeCache::kMaxEntries) cache.missingTicks.clear();
        cache.missingTicks[std::move(cacheKey)] = nowTick;
        ReleaseSRWLockExclusive(&cache.lock);
    }
    return false;
}

inline bool HasLocalDiskFont(const char* filename) {
    std::filesystem::path dummy;
    return ResolveLocalDiskFontPath(filename, dummy);
}

inline uintptr_t ResolveStormOrdinalCached(std::atomic<uintptr_t>& slot, WORD ordinal) noexcept {
    uintptr_t fn = slot.load(std::memory_order_acquire);
    if (!fn) {
        if (HMODULE hStorm = GetModuleHandleW(L"Storm.dll")) {
            fn = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(ordinal)));
            if (fn) slot.store(fn, std::memory_order_release);
        }
    }
    return fn;
}

inline std::atomic<uintptr_t> g_fallbackStormFree{0};
inline std::atomic<uintptr_t> g_fallbackStormAlloc{0};
inline std::atomic<uintptr_t> g_fallbackStormLoadFile{0};
inline std::atomic<uintptr_t> g_fallbackStormLoadFileEx{0};
inline std::atomic<uintptr_t> g_fallbackStormHasFile{0};
inline std::atomic<uintptr_t> g_fallbackStormHasFileEx{0};

inline void FallbackStormFree(void* ptr) {
    if (!ptr) return;
    if (const uintptr_t freeFn = ResolveStormOrdinalCached(g_fallbackStormFree, 403)) {
        reinterpret_cast<BOOL(__stdcall*)(void*, const char*, int, uint32_t)>(freeFn)(ptr, "", 0, 0);
    }
}

inline void* FallbackStormAlloc(uint32_t n) {
    const uintptr_t allocFn = ResolveStormOrdinalCached(g_fallbackStormAlloc, 401);
    if (!allocFn) return nullptr;
    return reinterpret_cast<void*(__stdcall*)(uint32_t, const char*, uint32_t, uint32_t)>(allocFn)(n, "", 0xFE8, 0);
}

template <typename AllocFn, typename FreeFn = void(*)(void*)>
inline bool TryLoadLocalDiskFont(
    const char* filename,
    const void** pbuf,
    uint32_t* psize,
    uint32_t reserve_size,
    AllocFn allocFn,
    FreeFn freeFn = &FallbackStormFree) {
    if (!filename || !pbuf) return false;
    std::filesystem::path localPath;
    if (!ResolveLocalDiskFontPath(filename, localPath)) return false;
    HANDLE hFile = LoaderWinUtils::OpenNoReparseFileW(localPath.c_str(), GENERIC_READ);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION bhfi{};
    LARGE_INTEGER li{};
    if (!GetFileInformationByHandle(hFile, &bhfi) ||
        (bhfi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        !GetFileSizeEx(hFile, &li) || li.QuadPart <= 0 || li.QuadPart > 0x7FFFFFFFLL) {
        CloseHandle(hFile);
        return false;
    }
    const uint32_t fileSize = static_cast<uint32_t>(li.QuadPart);
    if (reserve_size > 0x7FFFFFFFu - fileSize) { CloseHandle(hFile); return false; }
    void* mem = allocFn(fileSize + reserve_size);
    if (!mem) { CloseHandle(hFile); return false; }
    const bool readOk = LoaderWinUtils::ReadHandleExactBytes(hFile, mem, fileSize);
    CloseHandle(hFile);
    if (!readOk) { freeFn(mem); return false; }
    if (reserve_size > 0) std::memset(static_cast<uint8_t*>(mem) + fileSize, 0, reserve_size);
    *pbuf = mem;
    if (psize) *psize = fileSize;
    return true;
}

inline bool TryLoadResourceFromModule(HMODULE hMod, const uint8_t** outData, uint32_t* outSize) {
    if (!hMod) return false;
    HRSRC hResInfo = FindResourceW(hMod, MAKEINTRESOURCEW(kPanCjkFontResourceId), MAKEINTRESOURCEW(10));
    HGLOBAL hResData = hResInfo ? LoadResource(hMod, hResInfo) : nullptr;
    const auto* bytes = hResData ? static_cast<const uint8_t*>(LockResource(hResData)) : nullptr;
    const DWORD size = hResInfo ? SizeofResource(hMod, hResInfo) : 0;
    if (!bytes || size == 0) return false;

    uint32_t rawSize = 0, rawCrc = 0;
    if (DeflateDecode::ParseSfz1Header(bytes, size, rawSize, rawCrc)) {
        if (rawSize == 0 || rawSize > 64u * 1024u * 1024u) return false;
        auto* unpacked = static_cast<uint8_t*>(VirtualAlloc(nullptr, rawSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!unpacked) return false;
        if (!DeflateDecode::UnpackSfz1ToBuffer(bytes, size, unpacked, rawSize)) {
            VirtualFree(unpacked, 0, MEM_RELEASE);
            return false;
        }
        DWORD oldProt = 0;
        VirtualProtect(unpacked, rawSize, PAGE_READONLY, &oldProt);
        *outData = unpacked;
        *outSize = rawSize;
        return true;
    }
    *outData = bytes;
    *outSize = static_cast<uint32_t>(size);
    return true;
}

inline bool GetBuiltInFontBytes(const uint8_t** outData, uint32_t* outSize) {
    if (!outData || !outSize) return false;
    static std::once_flag s_initOnce;
    static const uint8_t* s_cachedData = nullptr;
    static uint32_t s_cachedSize = 0;
    static HMODULE s_mappedDataFile = nullptr;

    std::call_once(s_initOnce, []() {
        HMODULE hSelf = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&GetBuiltInFontBytes), &hSelf) &&
            TryLoadResourceFromModule(hSelf, &s_cachedData, &s_cachedSize)) {
            return;
        }
        for (const wchar_t* modName : { L"SodaFat.mix", L"dllloader.dll" }) {
            if (HMODULE hLoaded = GetModuleHandleW(modName)) {
                if (TryLoadResourceFromModule(hLoaded, &s_cachedData, &s_cachedSize)) return;
            }
        }
        const auto& exeDir = GetGameDirectoryPath();
        if (!exeDir.empty()) {
            std::error_code ec;
            for (const wchar_t* fileName : { L"SodaFat.mix", L"dllloader.dll" }) {
                std::filesystem::path candidate = exeDir / fileName;
                if (std::filesystem::exists(candidate, ec)) {
                    s_mappedDataFile = LoadLibraryExW(
                        candidate.c_str(), nullptr,
                        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
                    if (s_mappedDataFile) {
                        if (TryLoadResourceFromModule(s_mappedDataFile, &s_cachedData, &s_cachedSize)) return;
                        FreeLibrary(s_mappedDataFile);
                        s_mappedDataFile = nullptr;
                    }
                }
            }
        }
    });
    if (s_cachedData && s_cachedSize > 0) {
        *outData = s_cachedData;
        *outSize = s_cachedSize;
        return true;
    }
    return false;
}

template <typename AllocFn>
inline bool TryLoadFont(const char* filename, const void** pbuf, uint32_t* psize, uint32_t reserve_size, AllocFn allocFn) {
    if (!filename || !pbuf || !IsBuiltInFontTarget(filename)) return false;
    const uint8_t* fontData = nullptr;
    uint32_t fontSize = 0;
    if (!GetBuiltInFontBytes(&fontData, &fontSize) || reserve_size > UINT32_MAX - fontSize) return false;
    void* mem = allocFn(fontSize + reserve_size);
    if (!mem) return false;
    std::memcpy(mem, fontData, fontSize);
    if (reserve_size > 0) std::memset(static_cast<uint8_t*>(mem) + fontSize, 0, reserve_size);
    *pbuf = mem;
    if (psize) *psize = fontSize;
    return true;
}

inline bool HasFont(const char* filename) {
    if (!filename || !IsBuiltInFontTarget(filename)) return false;
    const uint8_t* fontData = nullptr;
    uint32_t fontSize = 0;
    return GetBuiltInFontBytes(&fontData, &fontSize);
}

inline std::atomic<uint8_t> g_ydbaseCachedState{0};
inline std::atomic<DWORD> g_ydbaseLastCheckTick{0};

inline bool IsYdbaseLoadedCached() noexcept {
    const DWORD now = GetTickCount();
    const uint8_t state = g_ydbaseCachedState.load(std::memory_order_acquire);
    const DWORD prev = g_ydbaseLastCheckTick.load(std::memory_order_relaxed);
    if (state != 0 && static_cast<DWORD>(now - prev) < 1000u) return state == 2;
    const bool loaded = GetModuleHandleW(L"ydbase.dll") != nullptr;
    g_ydbaseLastCheckTick.store(now, std::memory_order_relaxed);
    g_ydbaseCachedState.store(loaded ? 2u : 1u, std::memory_order_release);
    return loaded;
}

template <typename CallOrigFn>
inline BOOL HandleFallbackLoadFont(
    bool allowFallback, const char* filename, const void** pbuf, uint32_t* psize,
    uint32_t reserve_size, OVERLAPPED* lpOverlapped, bool hasOrig, CallOrigFn&& callOrig) {
    if (allowFallback && HasFontExtensionFast(filename)) {
        try {
            if (!IsYdbaseLoadedCached() && IsBuiltInFontTarget(filename)) {
                if (TryLoadLocalDiskFont(filename, pbuf, psize, reserve_size, &FallbackStormAlloc)) {
                    if (lpOverlapped && lpOverlapped->hEvent) SetEvent(lpOverlapped->hEvent);
                    return TRUE;
                }
                if (!IsKnownDefaultWc3Font(filename) && hasOrig && callOrig()) return TRUE;
                if (TryLoadFont(filename, pbuf, psize, reserve_size, &FallbackStormAlloc)) {
                    if (lpOverlapped && lpOverlapped->hEvent) SetEvent(lpOverlapped->hEvent);
                    return TRUE;
                }
            }
        } catch (...) {
        }
    }
    return hasOrig ? callOrig() : FALSE;
}

inline bool TryFallbackHasFont(bool allowFallback, const char* filename) noexcept {
    if (!allowFallback || !HasFontExtensionFast(filename)) return false;
    try {
        if (!IsYdbaseLoadedCached() && IsBuiltInFontTarget(filename)) {
            return HasLocalDiskFont(filename) || HasFont(filename);
        }
    } catch (...) {
    }
    return false;
}

inline BOOL __stdcall FallbackSFileLoadFile(
    const char* filename, const void** pbuf, uint32_t* psize, uint32_t reserve_size, OVERLAPPED* lpOverlapped) {
    const uintptr_t origFn = g_fallbackStormLoadFile.load(std::memory_order_acquire);
    return HandleFallbackLoadFont(true, filename, pbuf, psize, reserve_size, lpOverlapped, origFn != 0, [&]() {
        return reinterpret_cast<BOOL(__stdcall*)(const char*, const void**, uint32_t*, uint32_t, OVERLAPPED*)>(origFn)(
            filename, pbuf, psize, reserve_size, lpOverlapped);
    });
}

inline BOOL __stdcall FallbackSFileLoadFileEx(
    HANDLE hMpq, const char* filename, const void** pbuf, uint32_t* psize,
    uint32_t reserve_size, uint32_t searchScope, OVERLAPPED* lpOverlapped) {
    const uintptr_t origFn = g_fallbackStormLoadFileEx.load(std::memory_order_acquire);
    return HandleFallbackLoadFont(!hMpq, filename, pbuf, psize, reserve_size, lpOverlapped, origFn != 0, [&]() {
        return reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, const void**, uint32_t*, uint32_t, uint32_t, OVERLAPPED*)>(origFn)(
            hMpq, filename, pbuf, psize, reserve_size, searchScope, lpOverlapped);
    });
}

inline BOOL __stdcall FallbackSFileHasFile(const char* filename) {
    if (TryFallbackHasFont(true, filename)) return TRUE;
    const uintptr_t origFn = g_fallbackStormHasFile.load(std::memory_order_acquire);
    return origFn ? reinterpret_cast<BOOL(__stdcall*)(const char*)>(origFn)(filename) : FALSE;
}

inline BOOL __stdcall FallbackSFileHasFileEx(HANDLE hMpq, const char* filename, uint32_t flags) {
    if (TryFallbackHasFont(!hMpq, filename)) return TRUE;
    const uintptr_t origFn = g_fallbackStormHasFileEx.load(std::memory_order_acquire);
    return origFn ? reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, uint32_t)>(origFn)(hMpq, filename, flags) : FALSE;
}

inline uintptr_t PatchStormOrdinalIat(HMODULE hMod, WORD ordinal, uintptr_t targetOrigProc, uintptr_t newFunc) {
    if (!hMod) return 0;
    auto* base = reinterpret_cast<uint8_t*>(hMod);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return 0;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) ||
        nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
        return 0;
    }
    const DWORD imageSize = nt->OptionalHeader.SizeOfImage;
    if (static_cast<uint64_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS32) > imageSize) return 0;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size || dir.VirtualAddress >= imageSize) return 0;
    const uintptr_t imageEnd = reinterpret_cast<uintptr_t>(base) + imageSize;
    const DWORD maxImportBytes = (dir.Size <= imageSize - dir.VirtualAddress) ? dir.Size : (imageSize - dir.VirtualAddress);
    const uintptr_t importDirEnd = reinterpret_cast<uintptr_t>(base) + dir.VirtualAddress + maxImportBytes;

    auto replaceSlot = [&](DWORD& slot) -> uintptr_t {
        const uintptr_t prev = slot;
        if (prev == newFunc) return prev;
        return LoaderWinUtils::WritePointerSlot(&slot, newFunc) ? prev : 0;
    };

    for (auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
         reinterpret_cast<uintptr_t>(desc) + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= importDirEnd && desc->Name;
         ++desc) {
        if (desc->Name >= imageSize || !desc->FirstThunk || desc->FirstThunk > imageSize - sizeof(IMAGE_THUNK_DATA32)) continue;
        const char* modName = reinterpret_cast<const char*>(base + desc->Name);
        const size_t maxNameLen = imageSize - desc->Name;
        if (strnlen(modName, maxNameLen) >= maxNameLen || _stricmp(modName, "Storm.dll") != 0) continue;
        auto* origThunk = (desc->OriginalFirstThunk && desc->OriginalFirstThunk <= imageSize - sizeof(IMAGE_THUNK_DATA32))
            ? reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->OriginalFirstThunk)
            : nullptr;
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->FirstThunk);
        if (origThunk) {
            for (; reinterpret_cast<uintptr_t>(origThunk) + sizeof(IMAGE_THUNK_DATA32) <= imageEnd &&
                   reinterpret_cast<uintptr_t>(iatThunk) + sizeof(IMAGE_THUNK_DATA32) <= imageEnd &&
                   origThunk->u1.AddressOfData;
                 ++origThunk, ++iatThunk) {
                if (IMAGE_SNAP_BY_ORDINAL32(origThunk->u1.Ordinal) &&
                    IMAGE_ORDINAL32(origThunk->u1.Ordinal) == ordinal) {
                    if (const uintptr_t prev = replaceSlot(iatThunk->u1.Function)) return prev;
                }
            }
        } else if (targetOrigProc) {
            for (; reinterpret_cast<uintptr_t>(iatThunk) + sizeof(IMAGE_THUNK_DATA32) <= imageEnd &&
                   iatThunk->u1.Function;
                 ++iatThunk) {
                if (iatThunk->u1.Function == newFunc) return newFunc;
                if (iatThunk->u1.Function == targetOrigProc) {
                    if (const uintptr_t prev = replaceSlot(iatThunk->u1.Function)) return prev;
                }
            }
        }
    }
    return 0;
}

inline void EnsureHooksInstalled() {
    static std::atomic<bool> s_hooksInstalled{false};
    static std::mutex s_hookMutex;
    if (s_hooksInstalled.load(std::memory_order_acquire) || GetModuleHandleW(L"ydbase.dll") != nullptr) return;
    std::lock_guard<std::mutex> lock(s_hookMutex);
    if (s_hooksInstalled.load(std::memory_order_relaxed) || GetModuleHandleW(L"ydbase.dll") != nullptr) return;

    HMODULE hGame = GetModuleHandleW(L"Game.dll");
    HMODULE hStorm = GetModuleHandleW(L"Storm.dll");
    if (!hGame || !hStorm) return;

    struct IatHookSpec {
        WORD ordinal;
        std::atomic<uintptr_t>* origSlot;
        uintptr_t hookAddr;
        uintptr_t proc;
    };
    IatHookSpec specs[] = {
        { 279, &g_fallbackStormLoadFile,   reinterpret_cast<uintptr_t>(&FallbackSFileLoadFile),   0 },
        { 281, &g_fallbackStormLoadFileEx, reinterpret_cast<uintptr_t>(&FallbackSFileLoadFileEx), 0 },
        { 288, &g_fallbackStormHasFile,    reinterpret_cast<uintptr_t>(&FallbackSFileHasFile),    0 },
        { 289, &g_fallbackStormHasFileEx,  reinterpret_cast<uintptr_t>(&FallbackSFileHasFileEx),  0 },
    };
    for (auto& s : specs) {
        s.proc = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(s.ordinal)));
        if (!s.proc || s.proc == s.hookAddr) return;
    }
    if (const auto procAlloc = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(401)))) {
        g_fallbackStormAlloc.store(procAlloc, std::memory_order_release);
    }
    for (const auto& s : specs) {
        s.origSlot->store(s.proc, std::memory_order_release);
        if (const uintptr_t prev = PatchStormOrdinalIat(hGame, s.ordinal, s.proc, s.hookAddr); prev && prev != s.hookAddr) {
            s.origSlot->store(prev, std::memory_order_release);
        }
    }
    s_hooksInstalled.store(true, std::memory_order_release);
}

} // namespace BuiltInFontRuntime

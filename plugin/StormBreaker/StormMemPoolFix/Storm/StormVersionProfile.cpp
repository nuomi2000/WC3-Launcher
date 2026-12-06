#include "pch.h"
#include "StormVersionProfile.h"

#include <bcrypt.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace StormVersionProfile {
namespace {

constexpr uint8_t kExpectedStormSha256[32] = {
    0xF8, 0xF5, 0x19, 0xCF, 0xAA, 0x62, 0x75, 0xA5, 0x17, 0x2A, 0x01, 0x4F, 0x0A, 0xBE, 0xD2, 0x21,
    0x22, 0x84, 0x39, 0x0A, 0x33, 0xF1, 0x19, 0x46, 0x77, 0x15, 0x5A, 0x7D, 0x40, 0x8E, 0x63, 0xEB,
};
constexpr uint32_t kExpectedTimestamp = 0x56BD0E34u;
constexpr uint32_t kExpectedImageSize = 0x00061000u;
constexpr uint64_t kExpectedFileSize = 334312u;

struct ExportProfile { uint16_t ordinal; uint32_t rva; uint8_t prologLength; uint8_t prolog[8]; };

constexpr ExportProfile kExports[] = {
    {401, 0x2B830, 6, {0x55, 0x8B, 0xEC, 0x51, 0x83, 0x3D, 0x7C, 0x6F}},
    {403, 0x2BE40, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {404, 0x2C000, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {405, 0x2C8B0, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {406, 0x2BF10, 7, {0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08, 0xA1, 0x8C}},
    {481, 0x2BB20, 8, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x83, 0x3D}},
    {482, 0x2BD10, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {483, 0x2BF40, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {484, 0x2BF90, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {485, 0x2C0A0, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {486, 0x2C180, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {487, 0x2C300, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {488, 0x2C3A0, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {489, 0x2C5E0, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {490, 0x2C6D0, 5, {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x7C, 0x6F, 0x05}},
    {496, 0x2C980, 8, {0x55, 0x8B, 0xEC, 0x8B, 0x55, 0x0C, 0x8B, 0x4D}},
};

bool FailWith(wchar_t* out, size_t cap, const wchar_t* fmt, ...) noexcept {
    if (out && cap != 0) {
        va_list args; va_start(args, fmt);
        _vsnwprintf_s(out, cap, _TRUNCATE, fmt, args);
        va_end(args);
    }
    return false;
}

bool HashFile(HMODULE module, uint8_t output[32], uint64_t* fileSize) noexcept {
    constexpr DWORD kMaxPathChars = 32768u;
    HANDLE heap = GetProcessHeap();
    wchar_t* path = nullptr;
    for (DWORD cap = 1024u;;) {
        path = static_cast<wchar_t*>(HeapAlloc(heap, HEAP_ZERO_MEMORY, cap * sizeof(wchar_t)));
        if (!path) return false;
        SetLastError(ERROR_SUCCESS);
        const DWORD len = GetModuleFileNameW(module, path, cap);
        if (len == 0) { HeapFree(heap, 0, path); return false; }
        if (len < cap && GetLastError() != ERROR_INSUFFICIENT_BUFFER) break;
        HeapFree(heap, 0, path);
        if (cap >= kMaxPathChars) return false;
        cap = (cap * 2u > kMaxPathChars) ? kMaxPathChars : cap * 2u;
    }

    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HeapFree(heap, 0, path);
    if (file == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length)) { CloseHandle(file); return false; }
    if (fileSize) *fileSize = static_cast<uint64_t>(length.QuadPart);

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    PUCHAR hashObj = nullptr, buf = nullptr;
    DWORD objSz = 0, resSz = 0;
    bool ok = false;

    if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
        BCRYPT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSz), sizeof(objSz), &resSz, 0))) {
        hashObj = static_cast<PUCHAR>(HeapAlloc(heap, 0, objSz));
        buf = static_cast<PUCHAR>(HeapAlloc(heap, 0, 64u * 1024u));
        if (hashObj && buf && BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, hashObj, objSz, nullptr, 0, 0))) {
            ok = true;
            for (DWORD n = 0; ReadFile(file, buf, 64u * 1024u, &n, nullptr) && n != 0;) {
                if (!BCRYPT_SUCCESS(BCryptHashData(hash, buf, n, 0))) { ok = false; break; }
            }
            if (ok) ok = BCRYPT_SUCCESS(BCryptFinishHash(hash, output, 32, 0));
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    if (buf) HeapFree(heap, 0, buf);
    if (hashObj) HeapFree(heap, 0, hashObj);
    CloseHandle(file);
    return ok;
}

} // namespace

bool ResolveVerified127a(HMODULE stormModule, StormApi::ResolvedApi* output,
                         wchar_t* failureReason, size_t failureCap) noexcept {
    if (!stormModule || !output) return FailWith(failureReason, failureCap, L"missing Storm module or output table");
    *output = {};

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(stormModule);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return FailWith(failureReason, failureCap, L"invalid DOS header");
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(reinterpret_cast<const uint8_t*>(stormModule) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->FileHeader.TimeDateStamp != kExpectedTimestamp || nt->OptionalHeader.SizeOfImage != kExpectedImageSize) {
        return FailWith(failureReason, failureCap, L"PE identity is not Warcraft III 1.27a Storm.dll");
    }

    uint8_t digest[32]{};
    uint64_t fileSize = 0;
    if (!HashFile(stormModule, digest, &fileSize) || fileSize != kExpectedFileSize ||
        std::memcmp(digest, kExpectedStormSha256, sizeof(digest)) != 0) {
        return FailWith(failureReason, failureCap, L"Storm.dll SHA-256 or file size mismatch");
    }

    const uintptr_t base = reinterpret_cast<uintptr_t>(stormModule);
    StormApi::ResolvedApi r{};
    r.module = stormModule;
    r.base = base;
    void** const targets[] = {
        reinterpret_cast<void**>(&r.alloc), reinterpret_cast<void**>(&r.free),
        reinterpret_cast<void**>(&r.getSize), reinterpret_cast<void**>(&r.reAlloc),
        reinterpret_cast<void**>(&r.getAllocated), reinterpret_cast<void**>(&r.findNextBlock),
        reinterpret_cast<void**>(&r.findNextHeap), reinterpret_cast<void**>(&r.getHeapByCaller),
        reinterpret_cast<void**>(&r.getHeapByPtr), reinterpret_cast<void**>(&r.heapAlloc),
        reinterpret_cast<void**>(&r.heapCreate), reinterpret_cast<void**>(&r.heapDestroy),
        reinterpret_cast<void**>(&r.heapFree), reinterpret_cast<void**>(&r.heapReAlloc),
        reinterpret_cast<void**>(&r.heapSize), reinterpret_cast<void**>(&r.setOption),
    };
    static_assert(ARRAYSIZE(targets) == ARRAYSIZE(kExports));

    for (size_t i = 0; i < ARRAYSIZE(kExports); ++i) {
        const auto& p = kExports[i];
        FARPROC addr = GetProcAddress(stormModule, MAKEINTRESOURCEA(static_cast<WORD>(p.ordinal)));
        if (!addr) return FailWith(failureReason, failureCap, L"Storm ordinal %u is missing", p.ordinal);
        const uintptr_t actualRva = reinterpret_cast<uintptr_t>(addr) - base;
        if (actualRva != p.rva) {
            return FailWith(failureReason, failureCap, L"Storm ordinal %u RVA mismatch: 0x%08X != 0x%08X",
                            p.ordinal, static_cast<uint32_t>(actualRva), p.rva);
        }
        if (std::memcmp(addr, p.prolog, p.prologLength) != 0) {
            return FailWith(failureReason, failureCap, L"Storm ordinal %u prolog mismatch", p.ordinal);
        }
        *targets[i] = reinterpret_cast<void*>(addr);
    }

    constexpr uint8_t kCleanupProlog[8] = {0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0xB9, 0x00};
    void* cleanupAddr = reinterpret_cast<void*>(base + 0x2AB50u);
    if (std::memcmp(cleanupAddr, kCleanupProlog, sizeof(kCleanupProlog)) != 0) {
        return FailWith(failureReason, failureCap, L"Storm memory export RVA or prolog mismatch");
    }

    r.cleanupAll = reinterpret_cast<StormApi::CleanupAllFn>(cleanupAddr);
    r.memorySystemInitialized = reinterpret_cast<volatile uint8_t*>(base + 0x56F7Cu);
    r.debugMemoryEnabled = reinterpret_cast<volatile uint32_t*>(base + 0x5536Cu);
    r.errorHandlingEnabled = reinterpret_cast<volatile uint32_t*>(base + 0x57388u);
    r.protectMemoryEnabled = reinterpret_cast<volatile uint32_t*>(base + 0x56F74u);
    r.fillPatternEnabled = reinterpret_cast<volatile uint32_t*>(base + 0x56F70u);
    r.reallocShuffleEnabled = reinterpret_cast<volatile uint32_t*>(base + 0x56F78u);
    r.nativeAllocatedBytes = reinterpret_cast<volatile uint32_t*>(base + 0x5738Cu);

    *output = r;
    if (failureReason && failureCap != 0) failureReason[0] = L'\0';
    return true;
}

} // namespace StormVersionProfile

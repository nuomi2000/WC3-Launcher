#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace wc3_common {

struct RcDataView {
    const uint8_t* data = nullptr;
    size_t size = 0;
};

inline RcDataView LoadRcDataResource(HMODULE hMod, uint16_t resId) noexcept {
    if (!hMod) return {};
    HRSRC hRes = ::FindResourceW(hMod, MAKEINTRESOURCEW(resId), MAKEINTRESOURCEW(10));
    if (!hRes) return {};
    const DWORD sz = ::SizeofResource(hMod, hRes);
    if (sz == 0u) return {};
    HGLOBAL hMem = ::LoadResource(hMod, hRes);
    if (!hMem) return {};
    const void* ptr = ::LockResource(hMem);
    if (!ptr) return {};
    return { static_cast<const uint8_t*>(ptr), static_cast<size_t>(sz) };
}

class ScopedVirtualProtect {
public:
    ScopedVirtualProtect(void* addr, size_t size, DWORD newProt) noexcept
        : m_addr(addr), m_size(size) {
        if (m_addr && m_size > 0u) {
            m_ok = (::VirtualProtect(m_addr, m_size, newProt, &m_oldProt) != FALSE);
        }
    }
    ~ScopedVirtualProtect() noexcept {
        if (m_ok && m_restore) {
            DWORD tmp = 0;
            ::VirtualProtect(m_addr, m_size, m_oldProt, &tmp);
        }
    }
    ScopedVirtualProtect(const ScopedVirtualProtect&) = delete;
    ScopedVirtualProtect& operator=(const ScopedVirtualProtect&) = delete;

    bool ok() const noexcept { return m_ok; }
    DWORD old_protect() const noexcept { return m_oldProt; }
    void release() noexcept { m_restore = false; }

private:
    void* m_addr = nullptr;
    size_t m_size = 0;
    DWORD m_oldProt = 0;
    bool m_ok = false;
    bool m_restore = true;
};

// Apply strict W^X per-section page protections (.text -> ER, header/.rdata -> R, .data -> RW; zero RWX pages).
inline bool ApplyStrictWxSectionProtections(uint8_t* imageBase, uint32_t virtualImageSize) noexcept {
    if (!imageBase || virtualImageSize < 0x1000u) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(imageBase);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        static_cast<uint32_t>(dos->e_lfanew) >= 0x1000u) {
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(imageBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    DWORD firstSecRva = virtualImageSize;
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec) {
        if (sec->VirtualAddress >= virtualImageSize) continue;
        if (sec->VirtualAddress < firstSecRva) firstSecRva = sec->VirtualAddress;
        DWORD sz = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (sz == 0u) continue;
        if (sz > virtualImageSize - sec->VirtualAddress) sz = virtualImageSize - sec->VirtualAddress;
        DWORD targetProt = PAGE_READONLY;
        if ((sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u) targetProt = PAGE_EXECUTE_READ;
        else if ((sec->Characteristics & IMAGE_SCN_MEM_WRITE) != 0u) targetProt = PAGE_READWRITE;
        DWORD oldProt = 0;
        if (!::VirtualProtect(imageBase + sec->VirtualAddress, sz, targetProt, &oldProt)) return false;
    }
    if (firstSecRva > 0u && firstSecRva <= virtualImageSize) {
        DWORD oldHdrProt = 0;
        if (!::VirtualProtect(imageBase, firstSecRva, PAGE_READONLY, &oldHdrProt)) return false;
    }
    return true;
}

inline bool PatchRel32CallIfMatches(
    uint8_t* imageBase,
    uint32_t callSiteRva,
    const uint8_t expected5[5],
    uintptr_t targetAddr) noexcept {
    if (!imageBase || std::memcmp(imageBase + callSiteRva, expected5, 5u) != 0) return false;
    const uintptr_t nextIp = reinterpret_cast<uintptr_t>(imageBase + callSiteRva + 5u);
    const int32_t rel = static_cast<int32_t>(targetAddr - nextIp);
    std::memcpy(imageBase + callSiteRva + 1u, &rel, sizeof(rel));
    return true;
}

// LAA-safe (2GB-4GB) Warcraft III TSHashTable node validity guard.
// Rejects low/null addresses, unaligned pointers, and both bitwise-inverted bucket sentinels
// (~bucketAddr and ~(bucketAddr + 4u)) across the full unsigned 32-bit address space.
inline bool IsValidTsHashNode(uintptr_t node, uintptr_t bucketAddr) noexcept {
    return node >= 0x10000u &&
           (node & 3u) == 0u &&
           node != ~bucketAddr &&
           node != ~(bucketAddr + 4u);
}

inline bool IsValidTsHashNodePtr(const void* node, uintptr_t bucketAddr) noexcept {
    return IsValidTsHashNode(reinterpret_cast<uintptr_t>(node), bucketAddr);
}

inline bool ValidatePeModule(uint8_t* base, IMAGE_NT_HEADERS** outNt, size_t* outImageSize) noexcept {
    if (!base || !outNt || !outImageSize) return false;
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) || dos->e_lfanew > 0x01000000L) {
        return false;
    }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const size_t imageSize = nt->OptionalHeader.SizeOfImage;
    if (imageSize < static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS)) return false;
    *outNt = nt;
    *outImageSize = imageSize;
    return true;
}

inline bool IsRvaRangeInImage(size_t rva, size_t len, size_t imageSize) noexcept {
    return rva != 0 && rva <= imageSize && len <= (imageSize - rva);
}

inline bool IsRvaStringInImage(const uint8_t* base, size_t rva, size_t imageSize) noexcept {
    return rva != 0 && rva < imageSize && std::memchr(base + rva, '\0', imageSize - rva) != nullptr;
}

template <typename Fn>
inline void ForEachImportDescriptor(HMODULE hModule, const char* targetDllName, Fn&& fn) noexcept {
    if (!hModule) return;
    auto* base = reinterpret_cast<uint8_t*>(hModule);
    IMAGE_NT_HEADERS* nt = nullptr;
    size_t imageSize = 0;
    if (!ValidatePeModule(base, &nt, &imageSize) || nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) return;
    const auto& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir.VirtualAddress == 0 || impDir.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR) ||
        !IsRvaRangeInImage(impDir.VirtualAddress, impDir.Size, imageSize)) {
        return;
    }
    const size_t maxDesc = impDir.Size / sizeof(IMAGE_IMPORT_DESCRIPTOR);
    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
    for (size_t i = 0; i < maxDesc && desc->Name != 0; ++i, ++desc) {
        if (desc->FirstThunk == 0 || !IsRvaStringInImage(base, desc->Name, imageSize) ||
            !IsRvaRangeInImage(desc->FirstThunk, sizeof(IMAGE_THUNK_DATA), imageSize)) {
            continue;
        }
        const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
        if (targetDllName && _stricmp(dllName, targetDllName) != 0) continue;
        fn(base, imageSize, desc, dllName);
    }
}

inline uintptr_t PeekModuleOrdinalIat(HMODULE hMod, const char* dll_name, WORD ordinal) noexcept {
    if (!hMod || !dll_name) return 0;
    uintptr_t found = 0;
    ForEachImportDescriptor(hMod, dll_name, [&](uint8_t* base, size_t imageSize, IMAGE_IMPORT_DESCRIPTOR* desc, const char*) noexcept {
        if (found || !desc->OriginalFirstThunk || !IsRvaRangeInImage(desc->OriginalFirstThunk, sizeof(IMAGE_THUNK_DATA), imageSize)) return;
        const size_t maxOrig = (imageSize - desc->OriginalFirstThunk) / sizeof(IMAGE_THUNK_DATA);
        const size_t maxIat = (imageSize - desc->FirstThunk) / sizeof(IMAGE_THUNK_DATA);
        const size_t lim = (maxOrig < maxIat) ? maxOrig : maxIat;
        const auto* orig = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + desc->OriginalFirstThunk);
        const auto* iat = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (size_t i = 0; i < lim && orig[i].u1.AddressOfData != 0; ++i) {
            if (IMAGE_SNAP_BY_ORDINAL(orig[i].u1.Ordinal) && IMAGE_ORDINAL(orig[i].u1.Ordinal) == ordinal) {
                found = static_cast<uintptr_t>(iat[i].u1.Function);
                return;
            }
        }
    });
    return found;
}

inline bool PatchModuleIatByName(HMODULE hModule, const char* targetDllName, const char* targetFuncName, void* newFunc, void** ppOrigFunc) noexcept {
    if (!hModule || !targetFuncName || !newFunc) return false;
    bool patched = false;
    auto writeSlot = [&](IMAGE_THUNK_DATA* slot) noexcept {
        if (slot->u1.Function == reinterpret_cast<ULONG_PTR>(newFunc)) { patched = true; return; }
        ScopedVirtualProtect vp(&slot->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE);
        if (!vp.ok()) return;
        if (ppOrigFunc && *ppOrigFunc == nullptr) {
            *ppOrigFunc = reinterpret_cast<void*>(slot->u1.Function);
            std::atomic_thread_fence(std::memory_order_release);
        }
        ::InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&slot->u1.Function), newFunc);
        patched = true;
    };
    ForEachImportDescriptor(hModule, targetDllName, [&](uint8_t* base, size_t imageSize, IMAGE_IMPORT_DESCRIPTOR* desc, const char* dllName) noexcept {
        const size_t maxIat = (imageSize - desc->FirstThunk) / sizeof(IMAGE_THUNK_DATA);
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        if (desc->OriginalFirstThunk == 0) {
            HMODULE hTarget = ::GetModuleHandleA(dllName);
            FARPROC targetProc = hTarget ? ::GetProcAddress(hTarget, targetFuncName) : nullptr;
            if (!targetProc) return;
            for (size_t i = 0; i < maxIat && iatThunk->u1.Function != 0; ++i, ++iatThunk) {
                if (iatThunk->u1.Function == reinterpret_cast<ULONG_PTR>(newFunc) ||
                    iatThunk->u1.Function == reinterpret_cast<ULONG_PTR>(targetProc)) {
                    writeSlot(iatThunk);
                }
            }
            return;
        }
        if (!IsRvaRangeInImage(desc->OriginalFirstThunk, sizeof(IMAGE_THUNK_DATA), imageSize)) return;
        const size_t maxOrig = (imageSize - desc->OriginalFirstThunk) / sizeof(IMAGE_THUNK_DATA);
        const size_t lim = (maxIat < maxOrig) ? maxIat : maxOrig;
        auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->OriginalFirstThunk);
        for (size_t i = 0; i < lim && origThunk->u1.AddressOfData != 0; ++i, ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) continue;
            const size_t entryRva = static_cast<size_t>(origThunk->u1.AddressOfData);
            const size_t strRva = entryRva + offsetof(IMAGE_IMPORT_BY_NAME, Name);
            if (strRva < entryRva || !IsRvaStringInImage(base, strRva, imageSize)) continue;
            auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + entryRva);
            if (std::strcmp(reinterpret_cast<const char*>(ibn->Name), targetFuncName) == 0) writeSlot(iatThunk);
        }
    });
    return patched;
}

inline void RestoreModuleIatIfCurrent(HMODULE hModule, const char* targetDllName, const char* targetFuncName, void* expectedCurrentFunc, void* origFunc) noexcept {
    if (!hModule || !targetFuncName || !expectedCurrentFunc || !origFunc) return;
    ForEachImportDescriptor(hModule, targetDllName, [&](uint8_t* base, size_t imageSize, IMAGE_IMPORT_DESCRIPTOR* desc, const char*) noexcept {
        const size_t maxIat = (imageSize - desc->FirstThunk) / sizeof(IMAGE_THUNK_DATA);
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (size_t i = 0; i < maxIat && iatThunk->u1.Function != 0; ++i, ++iatThunk) {
            if (iatThunk->u1.Function == reinterpret_cast<ULONG_PTR>(expectedCurrentFunc)) {
                ScopedVirtualProtect vp(&iatThunk->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE);
                if (vp.ok()) {
                    ::InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(&iatThunk->u1.Function), origFunc, expectedCurrentFunc);
                }
            }
        }
    });
}

} // namespace wc3_common

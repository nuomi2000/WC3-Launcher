#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>
#include <optional>
#include "CodePatchThreads.h"

namespace WfeSource {
namespace Memory {
constexpr DWORD Readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD Writable = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD Executable = PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
inline bool Range(uintptr_t address, size_t length, DWORD access = Readable) {
    MEMORY_BASIC_INFORMATION info{};
    if (!address || !length || !VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(info.Protect & access)) return false;
    const auto start = reinterpret_cast<uintptr_t>(info.BaseAddress);
    return address >= start && address - start < info.RegionSize && length <= info.RegionSize - (address - start);
}
inline int Exception(DWORD code) {
    return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR ?
        EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
template<class T> bool Read(uintptr_t address, T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!Range(address, sizeof(T))) return false;
    __try { std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T)); return true; }
    __except (Exception(GetExceptionCode())) { return false; }
}
template<class T> T Value(uintptr_t address, T fallback = {}) {
    T value{};
    return Read(address, value) ? value : fallback;
}
template<class T> bool Write(uintptr_t address, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!Range(address, sizeof(T), Writable)) return false;
    __try { std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(T)); return true; }
    __except (Exception(GetExceptionCode())) { return false; }
}
template<class T> bool FastRead(uintptr_t address, T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (address < 0x10000 || address > (std::numeric_limits<uintptr_t>::max)() - sizeof(T)) return false;
    __try { std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T)); return true; }
    __except (Exception(GetExceptionCode())) { return false; }
}
template<class T> T FastValue(uintptr_t address, T fallback = {}) {
    T value{};
    return FastRead(address, value) ? value : fallback;
}
template<class T> bool FastWrite(uintptr_t address, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (address < 0x10000 || address > (std::numeric_limits<uintptr_t>::max)() - sizeof(T)) return false;
    __try { std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(T)); return true; }
    __except (Exception(GetExceptionCode())) { return false; }
}
inline bool FastReadCString(uintptr_t address, char* buffer, size_t capacity, size_t& outLength) {
    outLength = 0;
    if (address < 0x10000 || !buffer || !capacity) return false;
    __try {
        for (size_t i = 0; i < capacity; ++i) {
            const char ch = *reinterpret_cast<const char*>(address + i);
            if (!ch) { buffer[i] = '\0'; outLength = i; return true; }
            buffer[i] = ch;
        }
        return false;
    }
    __except (Exception(GetExceptionCode())) { return false; }
}
inline uintptr_t Add(uintptr_t address, size_t offset) {
    return address && offset <= (std::numeric_limits<uintptr_t>::max)() - address ? address + offset : 0;
}
inline bool Matches(uintptr_t address, const void* data, size_t size) {
    if (!data || !size || !Range(address, size)) return false;
    __try { return std::memcmp(reinterpret_cast<const void*>(address), data, size) == 0; }
    __except (Exception(GetExceptionCode())) { return false; }
}
inline bool Matches(uintptr_t address, const std::vector<BYTE>& bytes) {
    return Matches(address, bytes.data(), bytes.size());
}
}

struct GameImage {
    uintptr_t base = 0;
    DWORD size = 0;
    uintptr_t Address(DWORD rva, size_t length = 1) const {
        return base && rva <= size && length <= size - rva ? Memory::Add(base, rva) : 0;
    }
    bool Code(DWORD rva, const void* expected, size_t length) const {
        const auto address = Address(rva, length);
        return Memory::Range(address, length, Memory::Executable) && Memory::Matches(address, expected, length);
    }
    bool Code(DWORD rva, const std::vector<BYTE>& expected) const {
        return Code(rva, expected.data(), expected.size());
    }
};
// Header and version checks are read-only. No game entry points are executed.
GameImage InspectGame(HMODULE module, DWORD versionMS, DWORD versionLS);
GameImage LoadedGame();

// Explicit game-thread lifetime: no destructor performs writes or API calls.
// An existing identical patch is accepted but never claimed/restored as ours.
class OwnedPatches {
    friend class PatchReload;
public:
    struct Entry { DWORD rva; std::vector<BYTE> original, patched; bool owned = false; };
    explicit OwnedPatches(std::vector<Entry> entries = {}) : entries_(std::move(entries)) {}
    bool Install(const GameImage& image);
    bool Restore(const GameImage& image);
    const std::vector<Entry>& Entries() const { return entries_; }
private:
    std::vector<Entry> entries_;
};
// Owns an all-or-rollback replacement of this module's instruction edits.
// The caller keeps it alive until all settings candidates have published.
class PatchReload {
    struct Write {uintptr_t address;std::vector<BYTE> before,after;};
    std::vector<Write> writes_;
    std::vector<CodePatchThreads::Range> ranges_;
    OwnedPatches* target_=nullptr;
    GameImage image_{};
    std::optional<OwnedPatches> previous_;
public:
    PatchReload()=default;
    PatchReload(const PatchReload&)=delete;
    PatchReload& operator=(const PatchReload&)=delete;
    bool Prepare(OwnedPatches& target,const GameImage& image,OwnedPatches next);
    void Commit() noexcept {previous_.reset();target_=nullptr;}
    ~PatchReload();
};
}

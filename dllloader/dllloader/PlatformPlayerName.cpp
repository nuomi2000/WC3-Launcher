#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <array>
#include <utility>
#include <set>
#include "PlatformPlayerName.h"
#include "LoaderDetourUtils.h"
#include "LoaderWinUtils.h"

static_assert(sizeof(void*) == 4, "Warcraft III 1.27a requires an x86 plugin.");

namespace PlatformPlayerName {
namespace {
using Word = std::uint32_t;
// JASS strings are VM handles, NOT char* or std::string. Calling the actual
// GetPlayerName native preserves ownership, encoding and the null-player result.
using GetName = Word (__cdecl*)(Word);
using RandomInt = Word (__cdecl*)(Word, Word);
using ExtraString = Word (__cdecl*)(Word, Word, Word, Word, Word, Word, Word, Word);
using RegisterNative = void (__fastcall*)(Word, const char*, const char*);
using JapiAdd = bool (__cdecl*)(Word, const char*, const char*);
using AddValue = bool (__cdecl*)(const char*, Word, const char*);
using ApiHook = bool (__cdecl*)(const char*, Word*, Word);
using FindValue = const void* (__cdecl*)(const char*);
using GetAddress = Word (__thiscall*)(const void*);

constexpr char kName[] = "DzAPI_Map_GetPlayerUserName";
constexpr char kLegacyName[] = "EXGetPlayerRealName";
constexpr char kLegacySave[] = "EXNetSaveRemoteData";
constexpr char kLegacySaveSignature[] = "(ISS)B";
constexpr char kNameSignature[] = "(Hplayer;)S";
constexpr char kExtra[] = "RequestExtraStringData";
constexpr char kExtraSignature[] = "(IHplayer;SSBIII)S";
constexpr Word kNameRequest = 81;

struct LuaBindings {
    JapiAdd add = nullptr;
    AddValue addValue = nullptr;
    ApiHook hook = nullptr;
    ApiHook tableHook = nullptr;
    FindValue find = nullptr;
    GetAddress address = nullptr;
};
RegisterNative g_register = nullptr;
GetName g_getName = nullptr;
RandomInt g_randomInt = nullptr;
bool g_playerNameEnabled = true;
bool g_localValuesEnabled = false;
PlatformSimulationSettings g_simulation;
LuaBindings g_lua;
bool g_installed = false;
DWORD g_settingsThread=0;
bool g_luaInstalled = false;
bool g_nameSignatureSeen = false;
bool g_extraSignatureSeen = false;
bool g_legacyNameSignatureSeen = false;

bool Accessible(const void* pointer, size_t bytes, bool executable = false, bool writable = false) {
    return LoaderWinUtils::IsMemoryAccessible(pointer, bytes, executable, writable);
}

bool Equal(const char* input, const char* expected) noexcept {
    // Native registration can be called by third-party modules. Bound each read
    // byte-by-byte and stop immediately on mismatch or NUL so short strings near
    // a page or heap-allocation boundary never over-read past their terminator.
    if (!input || !expected) return false;
    const size_t length = std::strlen(expected) + 1;
    __try {
        for (size_t i = 0; i < length; ++i) {
            const unsigned char c = *reinterpret_cast<const volatile unsigned char*>(input + i);
            if (c != static_cast<unsigned char>(expected[i])) return false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using CacheInit = Word (__cdecl*)(Word);
using CacheReadInteger = Word (__cdecl*)(Word, Word, Word);
using CacheStoreString = Word (__cdecl*)(Word, Word, Word, Word);
using CacheFlush = void (__cdecl*)(Word);
using ReadStringId = const char* (__cdecl*)(Word);
CacheInit g_cacheInit = nullptr;
CacheReadInteger g_cacheReadInteger = nullptr, g_cacheHasInteger = nullptr;
CacheStoreString g_cacheStoreString = nullptr;
CacheFlush g_cacheFlush = nullptr;
GetName g_player = nullptr;
ReadStringId g_readStringId = nullptr;
bool g_stringLayoutVerified = false;
std::atomic<Word> g_remoteCache{0};
std::set<Word> g_billingCaches;
SRWLOCK g_simulationLock = SRWLOCK_INIT;
std::set<std::string> g_itemKeys;
std::atomic<bool> g_legacyBillingAtomic{false};
std::atomic<uint32_t> g_billingCacheCount{0};
std::atomic<uint64_t> g_billingBloom{0};

uint64_t BillingBloomMask(Word cache) noexcept {
    const uint32_t h = cache * 2654435761u;
    return (uint64_t{1} << (h & 63u)) | (uint64_t{1} << ((h >> 6) & 63u));
}

void SyncBillingFastLocked() noexcept {
    uint64_t mask = 0;
    for (Word handle : g_billingCaches) {
        mask |= BillingBloomMask(handle);
    }
    const auto count = static_cast<uint32_t>(g_billingCaches.size());
    g_billingBloom.store(mask, std::memory_order_release);
    g_billingCacheCount.store(count, std::memory_order_release);
}

struct SharedSimLock : LoaderWinUtils::ScopedSrwShared {
    SharedSimLock() noexcept : LoaderWinUtils::ScopedSrwShared(g_simulationLock) {}
};
struct ExclusiveSimLock : LoaderWinUtils::ScopedSrwExclusive {
    ExclusiveSimLock() noexcept : LoaderWinUtils::ScopedSrwExclusive(g_simulationLock) {}
};

bool ReadTextFast(const char* value, char* outBuf, size_t bufSize, size_t limit, size_t& outLen) noexcept {
    outLen = 0;
    if (!value || reinterpret_cast<std::uintptr_t>(value) < 0x10000u || !outBuf || bufSize == 0) return false;
    const size_t maxChars = limit < (bufSize - 1) ? limit : (bufSize - 1);
    __try {
        for (size_t i = 0; i <= maxChars; ++i) {
            const char c = *reinterpret_cast<const volatile char*>(value + i);
            if (c == '\0') {
                outBuf[i] = '\0';
                outLen = i;
                return true;
            }
            if (i == maxChars) return false;
            outBuf[i] = c;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outLen = 0;
        return false;
    }
    return false;
}

bool InputTextFast(Word handle, char* outBuf, size_t bufSize, size_t limit, size_t& outLen) noexcept {
    outLen = 0;
    if (!g_stringLayoutVerified || handle < 0x10000u) return false;
    const char* text = nullptr;
    __try {
        const Word object = reinterpret_cast<const volatile Word*>(handle)[2];
        if (object < 0x10000u) return false;
        text = reinterpret_cast<const char*>(reinterpret_cast<const volatile Word*>(object)[7]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return ReadTextFast(text, outBuf, bufSize, limit, outLen);
}

bool ReadText(const char* value, std::string& result, size_t limit) {
    result.clear();
    if (!value) return false;
    if (limit <= 1024) {
        char buf[1025]{};
        size_t len = 0;
        if (!ReadTextFast(value, buf, sizeof(buf), limit, len)) return false;
        result.assign(buf, len);
        return true;
    }
    std::uintptr_t validEnd = 0;
    for (size_t i = 0; i <= limit; ++i) {
        const auto addr = reinterpret_cast<std::uintptr_t>(value + i);
        if (addr >= validEnd) {
            MEMORY_BASIC_INFORMATION memory{};
            if (!VirtualQuery(value + i, &memory, sizeof(memory)) ||
                memory.State != MEM_COMMIT || (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
            const DWORD protection = memory.Protect & 0xff;
            const bool canRead = protection == PAGE_READONLY || protection == PAGE_READWRITE ||
                protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_READ ||
                protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
            if (!canRead) return false;
            validEnd = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
            if (validEnd <= addr) return false;
        }
        if (!value[i]) return true;
        if (i == limit) return false;
        result.push_back(value[i]);
    }
    return false;
}
bool InputText(Word handle, std::string& result, size_t limit = 256) {
    // Verified string_fake/from_string layout in both supported ydbase versions.
    // Input string objects differ from the string IDs returned by GetPlayerName.
    result.clear();
    if (limit <= 1024) {
        char buf[1025]{};
        size_t len = 0;
        if (!InputTextFast(handle, buf, sizeof(buf), limit, len)) return false;
        result.assign(buf, len);
        return true;
    }
    if (!g_stringLayoutVerified || !Accessible(reinterpret_cast<void*>(handle), 12)) return false;
    const auto object = reinterpret_cast<const Word*>(handle)[2];
    if (!Accessible(reinterpret_cast<void*>(object), 32)) return false;
    return ReadText(reinterpret_cast<const char*>(reinterpret_cast<const Word*>(object)[7]), result, limit);
}
Word __cdecl CacheInitHook(Word filename) {
    const Word cache = g_cacheInit(filename);
    if (!cache) return 0;
    try {
        char nameBuf[36]{};
        size_t nameLen = 0;
        if (InputTextFast(filename, nameBuf, sizeof(nameBuf), 32, nameLen)) {
            if (nameLen == 4 && std::memcmp(nameBuf, "11.s", 4) == 0) {
                ExclusiveSimLock lock;
                g_remoteCache = cache;
            } else if (nameLen == 11 && std::memcmp(nameBuf, "11billing@", 10) == 0 &&
                       nameBuf[10] >= 'A' && nameBuf[10] <= 'P') {
                ExclusiveSimLock lock;
                g_billingCaches.insert(cache);
                g_billingBloom.fetch_or(BillingBloomMask(cache), std::memory_order_release);
                g_billingCacheCount.store(static_cast<uint32_t>(g_billingCaches.size()), std::memory_order_release);
            }
        }
    } catch (...) {
    }
    return cache;
}
void __cdecl CacheFlushHook(Word cache) {
    try {
        if (g_billingCacheCount.load(std::memory_order_acquire) != 0 || g_remoteCache != 0) {
            ExclusiveSimLock lock;
            if (g_billingCaches.erase(cache) > 0) {
                SyncBillingFastLocked();
            }
            if (cache == g_remoteCache) g_remoteCache = 0;
        }
    } catch (...) {
    }
    g_cacheFlush(cache);
}
#include "PlatformBillingSimulation.h"

// The shipped YDWE exposes opaque func_value objects across DLL boundaries.
// Do not reinterpret its std::vector using our CRT. These three tiny accessors
// establish the old x86 layout before reading/patching the address DWORD.
bool VerifiedValueLayout(const void* address, const void* result, const void* params) {
    constexpr unsigned char a[] = {0x8b, 0x41, 0x10, 0xc3}; // mov eax,[ecx+10h]; ret
    constexpr unsigned char r[] = {0x8b, 0xc1, 0xc3};       // mov eax,ecx; ret
    constexpr unsigned char p[] = {0x8d, 0x41, 0x04, 0xc3}; // lea eax,[ecx+4]; ret
    return Accessible(address, sizeof(a), true) && std::memcmp(address, a, sizeof(a)) == 0 &&
        Accessible(result, sizeof(r), true) && std::memcmp(result, r, sizeof(r)) == 0 &&
        Accessible(params, sizeof(p), true) && std::memcmp(params, p, sizeof(p)) == 0;
}

bool ValueSignature(const void* opaque, const char* signature) {
    if (reinterpret_cast<std::uintptr_t>(opaque) % alignof(Word) || !Accessible(opaque, 0x14)) return false;
    const auto value = static_cast<const Word*>(opaque);
    std::array<Word, 8> expected{};
    size_t count = 0;
    const char* token = signature + 1;
    while (*token && *token != ')') {
        if (count == expected.size()) return false;
        expected[count++] = static_cast<Word>(*token);
        if (*token++ == 'H') {
            while (*token && *token != ';') ++token;
            if (!*token) return false;
            ++token;
        }
    }
    if (*token != ')' || value[0] != static_cast<Word>(token[1])) return false;
    const Word begin = value[1], end = value[2];
    const size_t bytes = count * sizeof(Word);
    return end >= begin && end - begin == bytes &&
        Accessible(reinterpret_cast<const void*>(begin), bytes) &&
        std::memcmp(reinterpret_cast<const void*>(begin), expected.data(), bytes) == 0;
}
bool ValueSignature(const void* opaque, bool extra) {
    return ValueSignature(opaque, extra ? kExtraSignature : kNameSignature);
}
Word Replacement(Word function, const char* name, const char* signature);
bool PatchValue(const char* name, const char* signature) {
    if (!g_lua.find) return false;
    const void* value = g_lua.find(name);
    if (!ValueSignature(value, signature)) return false;
    auto slot = reinterpret_cast<volatile LONG*>(reinterpret_cast<std::uintptr_t>(value) + 0x10);
    if (!Accessible(const_cast<LONG*>(slot), sizeof(LONG), false, true)) return false;
    const Word previous = static_cast<Word>(*slot);
    const Word next = Replacement(previous, name, signature);
    // Cached Lua closures keep the func_value pointer; update it in place.
    InterlockedExchange(slot, static_cast<LONG>(next));
    if (next != previous && g_lua.tableHook) g_lua.tableHook(name, nullptr, next);
    return true;
}
bool PatchValue(const char* name, bool extra) {
    return PatchValue(name, extra ? kExtraSignature : kNameSignature);
}
void PatchRegistered(const char* name) {
    if (g_playerNameEnabled) {
        if (Equal(name, kName)) PatchValue(kName, false);
        if (Equal(name, kLegacyName)) PatchValue(kLegacyName, false);
        if (Equal(name, kExtra)) PatchValue(kExtra, true);
    }
    if (g_localValuesEnabled) {
        for (const auto& api : g_simulatedApis)
            if (Equal(name, api.name)) PatchValue(api.name, api.signature);
    }
}
void PatchAll() {
    if (g_playerNameEnabled) { PatchValue(kName, false); PatchValue(kLegacyName, false); PatchValue(kExtra, true); }
    if (g_localValuesEnabled)
        for (const auto& api : g_simulatedApis) PatchValue(api.name, api.signature);
}

Word Replacement(Word function, const char* name, const char* signature) {
    if (g_playerNameEnabled && Equal(name, kName)) {
        g_nameSignatureSeen = Equal(signature, kNameSignature);
        if (g_nameSignatureSeen) return reinterpret_cast<Word>(g_getName);
    }
    if (g_playerNameEnabled && Equal(name, kLegacyName)) {
        g_legacyNameSignatureSeen = Equal(signature, kNameSignature);
        if (g_legacyNameSignatureSeen) return reinterpret_cast<Word>(g_getName);
    }
    if (g_playerNameEnabled && Equal(name, kExtra)) {
        g_extraSignatureSeen = Equal(signature, kExtraSignature);
        if (g_extraSignatureSeen) return WrapExtra(function);
    }
    if (g_localValuesEnabled) {
        for (auto& api : g_simulatedApis) {
            if (!Equal(name, api.name)) continue;
            api.seen = Equal(signature, api.signature);
            if (api.seen) return SimulatedReplacement(api, function);
        }
    }
    return function;
}

void __fastcall RegisterHook(Word function, const char* name, const char* signature) {
    g_register(Replacement(function, name, signature), name, signature);
    if (Equal(name, "GetPlayerName") && Equal(signature, kNameSignature)) {
        // Every new JASS VM gets the alias, even when no platform DLL provides it.
        g_nameSignatureSeen = g_playerNameEnabled;
        g_legacyNameSignatureSeen = g_playerNameEnabled;
        g_extraSignatureSeen = false;
        {
            ExclusiveSimLock lock;
            g_remoteCache = 0;
            g_billingCaches.clear();
            SyncBillingFastLocked();
        }
        if (g_playerNameEnabled) {
            g_register(reinterpret_cast<Word>(g_getName), kName, kNameSignature);
            g_register(reinterpret_cast<Word>(g_getName), kLegacyName, kNameSignature);
            g_register(reinterpret_cast<Word>(&LocalSaveRemoteData), kLegacySave, kLegacySaveSignature);
        }
        if (g_localValuesEnabled) {
            for (auto& api : g_simulatedApis) {
                api.seen = api.replacement != 0;
                if (api.seen) g_register(SimulatedReplacement(api,0), api.name, api.signature);
            }
        }
    }
    PatchRegistered(name);
}

bool __cdecl AddHook(Word function, const char* name, const char* signature) {
    const bool result = g_lua.add(Replacement(function, name, signature), name, signature);
    PatchRegistered(name);
    return result; // Preserve YDWE's insertion/collision result.
}

bool __cdecl AddValueHook(const char* name, Word function, const char* signature) {
    // YDWE rebuilds Lua metadata internally from its async vector, including
    // entries queued BEFORE this DLL was loaded. Correct the address before
    // insertion so the first Lua call during map initialization also works.
    const bool result = g_lua.addValue(name, Replacement(function, name, signature), signature);
    PatchRegistered(name);
    return result;
}

AddValue ResolveAddValue(HMODULE module, const void* add) {
    // Resolve the internal factory from the published japi_add call site, not
    // from an unverified guessed RVA. Verified against 1.1.0.2309, 2.0.9.2522,
    // and our native C++ ydbase implementation.
    constexpr unsigned char arguments[] = {0xff,0x74,0x24,0x0c, 0xff,0x74,0x24,0x08, 0xff,0x74,0x24,0x10, 0xe8};
    constexpr unsigned char prologue[] = {0x55,0x8b,0xec,0x6a,0xff};
    const auto base = reinterpret_cast<const unsigned char*>(module);
    const auto code = static_cast<const unsigned char*>(add);
    if (!module || !code || !Accessible(code + 0x18, 17, true) ||
        std::memcmp(code + 0x18, arguments, sizeof(arguments)) != 0) return nullptr;
    std::int32_t displacement{};
    std::memcpy(&displacement, code + 0x25, sizeof(displacement));
    const auto target = code + 0x29 + displacement;
    const unsigned char* expectedTarget = target;
    if (code == base + 0x17280) expectedTarget = base + 0x15aa0;
    else if (code == base + 0x176f0) expectedTarget = base + 0x15d60;
    if (target != expectedTarget || !Accessible(target, sizeof(prologue), true) ||
        std::memcmp(target, prologue, sizeof(prologue)) != 0) return nullptr;
    return reinterpret_cast<AddValue>(const_cast<unsigned char*>(target));
}

Word HookReplacement(const char* name, Word function) {
    if (g_playerNameEnabled && Equal(name, kName) && (g_nameSignatureSeen || ValueSignature(g_lua.find(name), false)))
        return reinterpret_cast<Word>(g_getName);
    if (g_playerNameEnabled && Equal(name, kLegacyName) && (g_legacyNameSignatureSeen || ValueSignature(g_lua.find(name), false)))
        return reinterpret_cast<Word>(g_getName);
    if (g_playerNameEnabled && Equal(name, kExtra) && (g_extraSignatureSeen || ValueSignature(g_lua.find(name), true))) {
        return WrapExtra(function);
    }
    if (g_localValuesEnabled) {
        for (const auto& api : g_simulatedApis)
            if (Equal(name, api.name) && (api.seen || ValueSignature(g_lua.find(name), api.signature)))
                return SimulatedReplacement(api, function);
    }
    return function;
}

bool __cdecl JapiHook(const char* name, Word* old, Word function) {
    const bool result = g_lua.hook(name, old, HookReplacement(name, function));
    PatchRegistered(name);
    return result;
}

bool __cdecl TableHook(const char* name, Word* old, Word function) {
    const bool result = g_lua.tableHook(name, old, HookReplacement(name, function));
    PatchRegistered(name);
    return result;
}

LONG Attach(void** original, void* replacement) {
    if (!original || !*original) return ERROR_INVALID_PARAMETER;
    return LoaderDetourUtils::AttachOne(*original, replacement);
}

bool ValidateGame(const unsigned char* base, size_t size) {
    // Checked against the bundled 1.27.0.52240 Game.dll, with ASLR-aware operands.
    // Refuse other layouts rather than writing to guessed addresses.
    constexpr size_t registration = 0x1ea301;
    constexpr size_t name = 0x967e20, signature = 0x967e14, function = 0x1e3d40, binder = 0x7e3710;
    if (size < 0x967e40 || !Accessible(base + registration, 20) ||
        !Accessible(base + function, 0x22, true) || !Accessible(base + binder, 9, true) ||
        !Equal(reinterpret_cast<const char*>(base + name), "GetPlayerName") ||
        !Equal(reinterpret_cast<const char*>(base + signature), kNameSignature)) return false;
    const auto code = base + registration;
    Word sig{}, namePtr{}, fn{};
    std::int32_t displacement{};
    std::memcpy(&sig, code + 1, 4);
    std::memcpy(&namePtr, code + 6, 4);
    std::memcpy(&fn, code + 11, 4);
    std::memcpy(&displacement, code + 16, 4);
    constexpr unsigned char getNameCode[] = {0x55,0x8b,0xec,0x8b,0x4d,0x08,0xe8,0x85,0xc6,0xfe,0xff,
        0x85,0xc0,0x75,0x02,0x5d,0xc3,0x6a,0x01,0x8b,0xc8,0xe8,0x36,0x6b,0x06,0x00,
        0x8b,0xc8,0x5d,0xe9,0xbe,0x67,0xff,0xff};
    constexpr unsigned char binderCode[] = {0x55, 0x8b, 0xec, 0x81, 0xec, 0x0c, 0x01, 0, 0};
    return code[0] == 0x68 && code[5] == 0xba && code[10] == 0xb9 && code[15] == 0xe8 &&
        sig == reinterpret_cast<Word>(base + signature) && namePtr == reinterpret_cast<Word>(base + name) &&
        fn == reinterpret_cast<Word>(base + function) && code + 20 + displacement == base + binder &&
        std::memcmp(base + function, getNameCode, sizeof(getNameCode)) == 0 &&
        (std::memcmp(base + binder, binderCode, sizeof(binderCode)) == 0 || base[binder] == 0xe9);
}

bool GameImage(HMODULE module, size_t* size) {
    if (!LoaderWinUtils::ValidatePe32Image(module, 0, size)) return false;
    return ValidateGame(reinterpret_cast<const unsigned char*>(module), *size);
}

Word ResolveNative(const unsigned char* base, size_t size, const char* expectedName, const char* expectedSignature) {
    // The Game image has already passed ValidateGame. Resolve this native from
    // its actual registration record instead of guessing another function RVA.
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    const auto sections = IMAGE_FIRST_SECTION(nt);
    if (!Accessible(sections, nt->FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER))) return 0;
    const Word start = reinterpret_cast<Word>(base);
    for (WORD section = 0; section < nt->FileHeader.NumberOfSections; ++section) {
        const auto& header = sections[section];
        const size_t bytes = header.Misc.VirtualSize;
        if (!(header.Characteristics & IMAGE_SCN_MEM_EXECUTE) || bytes < 20 ||
            header.VirtualAddress > size || bytes > size - header.VirtualAddress) continue;
        const auto begin = base + header.VirtualAddress;
        if (!Accessible(begin, bytes, true)) continue;
        for (size_t i = 0; i <= bytes - 20; ++i) {
            const auto code = begin + i;
            if (code[0] != 0x68 || code[5] != 0xba || code[10] != 0xb9 || code[15] != 0xe8) continue;
            Word sig{}, name{}, function{};
            std::int32_t displacement{};
            std::memcpy(&sig, code + 1, 4); std::memcpy(&name, code + 6, 4);
            std::memcpy(&function, code + 11, 4); std::memcpy(&displacement, code + 16, 4);
            if (sig < start || static_cast<size_t>(sig - start) >= size ||
                name < start || static_cast<size_t>(name - start) >= size ||
                function < start || static_cast<size_t>(function - start) >= size) continue;
            if (code + 20 + displacement == base + 0x7e3710 &&
                Equal(reinterpret_cast<const char*>(name), expectedName) &&
                Equal(reinterpret_cast<const char*>(sig), expectedSignature) &&
                Accessible(reinterpret_cast<const void*>(function), 1, true))
                return function;
        }
    }
    return 0;
}
RandomInt ResolveRandomInt(const unsigned char* base, size_t size) {
    return reinterpret_cast<RandomInt>(ResolveNative(base, size, "GetRandomInt", "(II)I"));
}

uintptr_t(__cdecl* g_getJassVm)() = nullptr;

const char* __cdecl ReadRuntimeStringId(Word strid) {
    if (strid == 0 || !g_getJassVm) return nullptr;
    __try {
        const uintptr_t vm = g_getJassVm();
        if (vm <= 0x10000u) return nullptr;
        const uintptr_t ht = *reinterpret_cast<const uintptr_t*>(vm + 0x2874);
        if (ht <= 0x10000u) return nullptr;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(ht + 4);
        const uintptr_t arr = *reinterpret_cast<const uintptr_t*>(ht + 8);
        if (arr <= 0x10000u || strid >= count) return nullptr;
        const uintptr_t rcstr = arr + static_cast<size_t>(strid) * 16u;
        const uintptr_t rep = *reinterpret_cast<const uintptr_t*>(rcstr + 8);
        if (rep <= 0x10000u) return nullptr;
        const char* s = *reinterpret_cast<const char* const*>(rep + 0x1C);
        return (reinterpret_cast<uintptr_t>(s) > 0x10000u) ? s : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool ResolveStringLayout(HMODULE module) {
    if (!module) return false;
    const auto input = reinterpret_cast<const unsigned char*>(GetProcAddress(module, "?from_string@jass@warcraft3@base@@YAPBDI@Z"));
    const auto construct = reinterpret_cast<const unsigned char*>(GetProcAddress(module, "??0string_fake@jass@warcraft3@base@@QAE@PBD@Z"));
    const auto fromId = reinterpret_cast<const unsigned char*>(GetProcAddress(module, "?from_stringid@jass@warcraft3@base@@YAPBDI@Z"));
    constexpr unsigned char inputCode[] = {0x8b,0x44,0x24,0x04,0x85,0xc0,0x74,0x0b,0x8b,0x40,0x08,0x85,0xc0,0x74,0x04,0x8b,0x40,0x1c,0xc3};
    constexpr unsigned char constructCode[] = {0x8b,0x44,0x24,0x04,0x89,0x41,0x1c,0x8b,0xc1,0x89,0x49,0x08,0xc2,0x04,0x00};
    constexpr unsigned char fromIdCode[] = {0x8b,0x80,0x58,0x28,0x00,0x00,0x8b,0x40,0x08,0x8b,0x48,0x08,0x8b,0x44,0x24,0x04,0x8b,0x04,0x81,0x8b,0x40,0x14,0xc3};
    if (!Accessible(input, sizeof(inputCode), true) || std::memcmp(input, inputCode, sizeof(inputCode)) ||
        !Accessible(construct, sizeof(constructCode), true) || std::memcmp(construct, constructCode, sizeof(constructCode)) ||
        !Accessible(fromId, 5 + sizeof(fromIdCode), true) || fromId[0] != 0xe8 || std::memcmp(fromId + 5, fromIdCode, sizeof(fromIdCode))) return false;
    const auto getVmTarget = fromId + 5 + *reinterpret_cast<const int32_t*>(fromId + 1);
    if (!Accessible(getVmTarget, 1, true)) return false;
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(fromId), &pinned)) return false;
    g_getJassVm = reinterpret_cast<uintptr_t(__cdecl*)()>(const_cast<unsigned char*>(getVmTarget));
    g_readStringId = &ReadRuntimeStringId;
    g_stringLayoutVerified = true;
    return true;
}

const char* InstallLua(LuaBindings bindings) {
    g_lua = bindings;
    const LoaderDetourUtils::Entry entries[] = {
        { reinterpret_cast<void**>(&g_lua.add), reinterpret_cast<void*>(&AddHook) },
        { reinterpret_cast<void**>(&g_lua.addValue), reinterpret_cast<void*>(&AddValueHook) },
        { reinterpret_cast<void**>(&g_lua.hook), reinterpret_cast<void*>(&JapiHook) },
        { reinterpret_cast<void**>(&g_lua.tableHook), reinterpret_cast<void*>(&TableHook) },
    };
    if (LoaderDetourUtils::AttachBatch(entries, _countof(entries)) != NO_ERROR) {
        g_lua = {};
        return "Cannot install YDWE hooks.";
    }
    g_luaInstalled = true;
    // japi_add queues the alias for future VMs and exposes it to jass.japi now.
    // Its false result may mean an existing entry, which PatchValue fixes safely.
    if (g_playerNameEnabled) {
        g_nameSignatureSeen = true;
        g_lua.add(reinterpret_cast<Word>(g_getName), kName, kNameSignature);
        g_legacyNameSignatureSeen = true;
        g_lua.add(reinterpret_cast<Word>(g_getName), kLegacyName, kNameSignature);
        // A real platform saving implementation takes precedence over our local fallback.
        if (!g_lua.find(kLegacySave)) g_lua.add(reinterpret_cast<Word>(&LocalSaveRemoteData), kLegacySave, kLegacySaveSignature);
    }
    if (g_localValuesEnabled) {
        for (auto& api : g_simulatedApis) {
            if (!api.replacement) continue;
            api.seen = true;
            // If kkapi_local_plugin already registered the real native, let PatchAll()
            // wrap it in place rather than queuing a zero-original slot [0] entry.
            if (!g_lua.find || !g_lua.find(api.name)) {
                g_lua.add(SimulatedReplacement(api, 0), api.name, api.signature);
            }
        }
    }
    PatchAll();
    return nullptr;
}
} // namespace

const char* Reload(const PlatformSimulationSettings& settings){
    if(!g_installed||g_settingsThread!=GetCurrentThreadId())return "Platform compatibility is not ready on this thread";
    if(!settings.Valid())return "Invalid platform simulation settings";
    if(g_localValuesEnabled&&settings.rankMode=="random"&&!g_randomInt)return "Platform random native is unavailable";
    auto next=settings;const auto keys=settings.ItemKeys();std::set<std::string> nextKeys(keys.begin(),keys.end());
    {
        ExclusiveSimLock lock;
        using std::swap;swap(g_simulation,next);swap(g_itemKeys,nextKeys);
        g_legacyBillingAtomic.store(g_simulation.legacyBilling, std::memory_order_release);
    }
    return nullptr;
}
const char* Configure(bool playerName, bool localValues, const PlatformSimulationSettings& settings) {
    if (!settings.Valid()) return "Invalid platform simulation settings.";
    if (g_installed) {
        SharedSimLock lock;
        if (playerName != g_playerNameEnabled || localValues != g_localValuesEnabled || !(settings == g_simulation))
            return "Platform options changed after initialization; restart the game to apply them.";
    }
    const auto keys = settings.ItemKeys();
    std::set<std::string> nextKeys(keys.begin(), keys.end());
    ExclusiveSimLock lock;
    g_playerNameEnabled = playerName;
    g_localValuesEnabled = localValues;
    g_simulation = settings;
    g_itemKeys = std::move(nextKeys);
    g_legacyBillingAtomic.store(g_simulation.legacyBilling, std::memory_order_release);
    return nullptr;
}

struct ActiveNativeNode {
    Word unk0;
    Word hash;
    Word unk2;
    ActiveNativeNode* next;
    Word unk4;
    Word unk5;
    const char* name;
    Word funcAddress;
};

Word NativeHash(const char* str) noexcept {
    if (!str) return 0;
    unsigned char buf[0x400]{};
    Word length = 0;
    for (; str[length] != '\0' && length < 0x3ffu; ++length) {
        unsigned char ch = static_cast<unsigned char>(str[length]);
        if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 0x20u);
        else if (ch == '/') ch = '\\';
        buf[length] = ch;
    }
    auto mix = [](Word& a, Word& b, Word& c) noexcept {
        a -= b; a -= c; a ^= (c >> 13);
        b -= c; b -= a; b ^= (a << 8);
        c -= a; c -= b; c ^= (b >> 13);
        a -= b; a -= c; a ^= (c >> 12);
        b -= c; b -= a; b ^= (a << 16);
        c -= a; c -= b; c ^= (b >> 5);
        a -= b; a -= c; a ^= (c >> 3);
        b -= c; b -= a; b ^= (a << 10);
        c -= a; c -= b; c ^= (b >> 15);
    };
    Word a = 0x9e3779b9u, b = 0x9e3779b9u, c = 0u, len = length;
    const unsigned char* k = buf;
    while (len >= 12u) {
        a += k[0] + (static_cast<Word>(k[1]) << 8) + (static_cast<Word>(k[2]) << 16) + (static_cast<Word>(k[3]) << 24);
        b += k[4] + (static_cast<Word>(k[5]) << 8) + (static_cast<Word>(k[6]) << 16) + (static_cast<Word>(k[7]) << 24);
        c += k[8] + (static_cast<Word>(k[9]) << 8) + (static_cast<Word>(k[10]) << 16) + (static_cast<Word>(k[11]) << 24);
        mix(a, b, c);
        k += 12;
        len -= 12u;
    }
    c += length;
    switch (len) {
    case 11: c += static_cast<Word>(k[10]) << 24; [[fallthrough]];
    case 10: c += static_cast<Word>(k[9]) << 16; [[fallthrough]];
    case 9:  c += static_cast<Word>(k[8]) << 8; [[fallthrough]];
    case 8:  b += static_cast<Word>(k[7]) << 24; [[fallthrough]];
    case 7:  b += static_cast<Word>(k[6]) << 16; [[fallthrough]];
    case 6:  b += static_cast<Word>(k[5]) << 8; [[fallthrough]];
    case 5:  b += k[4]; [[fallthrough]];
    case 4:  a += static_cast<Word>(k[3]) << 24; [[fallthrough]];
    case 3:  a += static_cast<Word>(k[2]) << 16; [[fallthrough]];
    case 2:  a += static_cast<Word>(k[1]) << 8; [[fallthrough]];
    case 1:  a += k[0]; break;
    default: break;
    }
    mix(a, b, c);
    return c;
}

ActiveNativeNode* FindActiveNative(Word buckets, Word mask, const char* name) noexcept {
    if (!buckets || mask == 0xffffffffu || !name) return nullptr;
    const Word hash = NativeHash(name);
    const std::uint64_t bucketOffset = 12ull * static_cast<std::uint64_t>(hash & mask);
    if (bucketOffset + 12ull > 0xffffffffull - static_cast<std::uint64_t>(buckets)) return nullptr;
    const std::uintptr_t bucketAddr = static_cast<std::uintptr_t>(buckets) + static_cast<std::uintptr_t>(bucketOffset);
    const std::uintptr_t slotAddr = bucketAddr + 8u;
    if (!Accessible(reinterpret_cast<const void*>(slotAddr), sizeof(ActiveNativeNode*))) return nullptr;
    const std::uintptr_t sentinelHead = ~bucketAddr;
    const std::uintptr_t sentinelTail = ~(bucketAddr + 4u);
    auto* node = *reinterpret_cast<ActiveNativeNode* const*>(slotAddr);
    for (size_t steps = 0; steps < 4096u; ++steps) {
        const auto addr = reinterpret_cast<std::uintptr_t>(node);
        // Support full 4GB LAA address space: reject null/low guard pages and unaligned TSExplicitList sentinels (~bucketHead).
        if (addr < 0x10000u || (addr & 3u) != 0u || addr == sentinelHead || addr == sentinelTail) break;
        if (!Accessible(node, sizeof(ActiveNativeNode))) return nullptr;
        if (node->hash == hash && Equal(node->name, name)) return node;
        node = node->next;
    }
    return nullptr;
}

void SeedActiveJassVm(const unsigned char* base, size_t size) {
    // Under deferred loading (LegacyExtensionLoading=false), Game.dll startup
    // (RVA 0x0282C6 -> 0x1E9A50) creates and populates TLS instance(5) before
    // PlatformPlayerName::Initialize attaches. Seed that active table now so the
    // very first LAN room creation finds EXGetPlayerRealName / EXNetSaveRemoteData.
    if (!base || size < 0xbb8630u || !g_register || !g_getName) return;
    if (!Accessible(base + 0x04efb0u, 0x50u, true) || !Accessible(base + 0xbb8624u, 8u)) return;
    constexpr unsigned char tlsGetterPrefix[] = {0x56, 0x8b, 0xf1, 0x8b, 0x0d};
    if (std::memcmp(base + 0x04efb0u, tlsGetterPrefix, sizeof(tlsGetterPrefix)) != 0 ||
        base[0x04eff3u] != 0xc7 || base[0x04eff4u] != 0x05) return;
    Word tlsIdxAddr{}, tlsReadyAddr{};
    std::memcpy(&tlsIdxAddr, base + 0x04efb5u, sizeof(tlsIdxAddr));
    std::memcpy(&tlsReadyAddr, base + 0x04eff5u, sizeof(tlsReadyAddr));
    if (tlsIdxAddr != reinterpret_cast<Word>(base + 0xbb8628u) ||
        tlsReadyAddr != reinterpret_cast<Word>(base + 0xbb8624u)) return;
    if (*reinterpret_cast<const DWORD*>(base + 0xbb8624u) != 1u) return;
    const DWORD tlsIndex = *reinterpret_cast<const DWORD*>(base + 0xbb8628u);
    if (tlsIndex == TLS_OUT_OF_INDEXES) return;
    const auto* slots = static_cast<const Word*>(TlsGetValue(tlsIndex));
    if (!Accessible(slots, 6u * sizeof(Word))) return;
    const Word inst5 = slots[5];
    if (!Accessible(reinterpret_cast<const void*>(inst5), 0x40u)) return;
    const Word buckets = *reinterpret_cast<const Word*>(inst5 + 0x34u);
    const Word mask = *reinterpret_cast<const Word*>(inst5 + 0x3cu);
    if (!FindActiveNative(buckets, mask, "GetPlayerName")) return;
    if (g_playerNameEnabled) {
        g_nameSignatureSeen = true;
        g_legacyNameSignatureSeen = true;
        for (const char* alias : { kName, kLegacyName }) {
            if (auto* n = FindActiveNative(buckets, mask, alias)) {
                if (Accessible(n, sizeof(ActiveNativeNode), false, true)) n->funcAddress = reinterpret_cast<Word>(g_getName);
            } else {
                g_register(reinterpret_cast<Word>(g_getName), alias, kNameSignature);
            }
        }
        if (!FindActiveNative(buckets, mask, kLegacySave)) {
            g_register(reinterpret_cast<Word>(&LocalSaveRemoteData), kLegacySave, kLegacySaveSignature);
        }
        if (auto* extraNode = FindActiveNative(buckets, mask, kExtra)) {
            if (Accessible(extraNode, sizeof(ActiveNativeNode), false, true)) {
                g_extraSignatureSeen = true;
                extraNode->funcAddress = WrapExtra(extraNode->funcAddress);
            }
        }
    }
    if (g_localValuesEnabled) {
        for (auto& api : g_simulatedApis) {
            if (auto* node = FindActiveNative(buckets, mask, api.name)) {
                if (Accessible(node, sizeof(ActiveNativeNode), false, true)) {
                    api.seen = true;
                    node->funcAddress = SimulatedReplacement(api, node->funcAddress);
                }
            } else if (api.replacement != 0) {
                api.seen = true;
                g_register(SimulatedReplacement(api, 0), api.name, api.signature);
            }
        }
    }
}

const char* Initialize() {
    if (g_installed) return nullptr;
    if (!g_playerNameEnabled && !g_localValuesEnabled) return "Platform compatibility options are disabled.";
    const HMODULE game = GetModuleHandleW(L"Game.dll");
    if (!game) return "Game.dll is not loaded yet.";
    size_t size{};
    if (!GameImage(game, &size)) return "Unsupported Game.dll; requires the bundled Warcraft III 1.27a (1.27.0.52240) layout.";
    auto base = reinterpret_cast<unsigned char*>(game);
    if (g_localValuesEnabled) {
        g_randomInt = ResolveRandomInt(base, size);
        if (!g_randomInt) return "Cannot verify the game's GetRandomInt native; platform simulation was not installed.";
    }
    g_getName = reinterpret_cast<GetName>(base + 0x1e3d40);
    g_register = reinterpret_cast<RegisterNative>(base + 0x7e3710);
    std::vector<LoaderDetourUtils::Entry> hooks{{reinterpret_cast<void**>(&g_register), reinterpret_cast<void*>(&RegisterHook)}};
    if (g_playerNameEnabled || g_localValuesEnabled) {
        g_cacheInit = reinterpret_cast<CacheInit>(ResolveNative(base, size, "InitGameCache", "(S)Hgamecache;"));
        g_cacheFlush = reinterpret_cast<CacheFlush>(ResolveNative(base, size, "FlushGameCache", "(Hgamecache;)V"));
        if (!g_cacheInit || !g_cacheFlush) return "Cannot verify legacy platform game-cache natives.";
        hooks.push_back({reinterpret_cast<void**>(&g_cacheInit), reinterpret_cast<void*>(&CacheInitHook)});
        hooks.push_back({reinterpret_cast<void**>(&g_cacheFlush), reinterpret_cast<void*>(&CacheFlushHook)});
    }
    if (g_playerNameEnabled) {
        g_player = reinterpret_cast<GetName>(ResolveNative(base, size, "Player", "(I)Hplayer;"));
        g_cacheStoreString = reinterpret_cast<CacheStoreString>(ResolveNative(base, size, "StoreString", "(Hgamecache;SSS)B"));
        if (!g_player || !g_cacheStoreString) return "Cannot verify local remote-data fallback natives.";
    }
    if (g_localValuesEnabled) {
        g_cacheReadInteger = reinterpret_cast<CacheReadInteger>(ResolveNative(base, size, "GetStoredInteger", "(Hgamecache;SS)I"));
        g_cacheHasInteger = reinterpret_cast<CacheReadInteger>(ResolveNative(base, size, "HaveStoredInteger", "(Hgamecache;SS)B"));
        if (!g_cacheReadInteger || !g_cacheHasInteger) return "Cannot verify legacy billing natives.";
        hooks.push_back({reinterpret_cast<void**>(&g_cacheReadInteger), reinterpret_cast<void*>(&CacheReadIntegerHook)});
        hooks.push_back({reinterpret_cast<void**>(&g_cacheHasInteger), reinterpret_cast<void*>(&CacheHasIntegerHook)});
    }
    ResolveStringLayout(GetModuleHandleW(L"ydbase.dll")); // It can become available later through RefreshLua.
    if (LoaderDetourUtils::AttachBatch(hooks.data(), hooks.size()) != NO_ERROR) {
        g_getName = nullptr;
        g_register = nullptr;
        return "Cannot install JASS native registration hook.";
    }
    g_settingsThread=GetCurrentThreadId();g_installed = true;
    SeedActiveJassVm(base, size);
    return nullptr;
}

const char* RefreshLua() {
    if (!g_installed) return "Initialize the JASS hook first.";
    if (g_luaInstalled) {
        PatchAll();
        return nullptr;
    }
    const HMODULE yd = GetModuleHandleW(L"ydbase.dll");
    if (!yd) return "Waiting for ydbase.dll (JASS compatibility is active).";
    if (!ResolveStringLayout(yd)) return "Unsupported YDWE input-string ABI; legacy platform cache compatibility is unavailable.";
    const auto add = GetProcAddress(yd, "?japi_add@jass@warcraft3@base@@YA_NIPBD0@Z");
    const auto find = GetProcAddress(yd, "?japi_func@jass@warcraft3@base@@YAPBVfunc_value@123@PBD@Z");
    const auto address = GetProcAddress(yd, "?get_address@func_value@jass@warcraft3@base@@QBEIXZ");
    const auto result = GetProcAddress(yd, "?get_return@func_value@jass@warcraft3@base@@QBEABW4variable_type@234@XZ");
    const auto params = GetProcAddress(yd, "?get_param@func_value@jass@warcraft3@base@@QBEABV?$vector@W4variable_type@jass@warcraft3@base@@V?$allocator@W4variable_type@jass@warcraft3@base@@@std@@@std@@XZ");
    const auto addValue = add ? ResolveAddValue(yd, add) : nullptr;
    if (!add || !find || !addValue || !VerifiedValueLayout(address, result, params))
        return "Unsupported YDWE Lua ABI; requires the ydbase.dll shipped with this launcher.";
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(add), &pinned)) return "Cannot keep YDWE loaded for the lifetime of the native hooks.";
    LuaBindings bindings;
    bindings.add = reinterpret_cast<JapiAdd>(add);
    bindings.addValue = addValue;
    bindings.find = reinterpret_cast<FindValue>(find);
    bindings.address = reinterpret_cast<GetAddress>(address);
    bindings.hook = reinterpret_cast<ApiHook>(GetProcAddress(yd, "?japi_hook@jass@warcraft3@base@@YA_NPBDPAII@Z"));
    bindings.tableHook = reinterpret_cast<ApiHook>(GetProcAddress(yd, "?table_hook@jass@warcraft3@base@@YA_NPBDPAII@Z"));
    return InstallLua(bindings);
}

bool Ready() { return g_installed; }
bool LuaReady() { return g_luaInstalled; }
} // namespace PlatformPlayerName

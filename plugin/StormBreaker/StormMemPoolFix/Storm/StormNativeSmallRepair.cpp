#include "pch.h"
#include "StormNativeSmallRepair.h"
#include "StormHook.h"

#include <detours.h>
#include <atomic>
#include <cstring>

#ifndef STORMBREAKER_DEFAULT_NATIVE_SMALL_REPAIR
#define STORMBREAKER_DEFAULT_NATIVE_SMALL_REPAIR 0
#endif

static_assert(STORMBREAKER_DEFAULT_NATIVE_SMALL_REPAIR >= 0 && STORMBREAKER_DEFAULT_NATIVE_SMALL_REPAIR <= 2,
              "native small repair default must be off/search/coalesce");

namespace StormNativeSmallRepair {
namespace {

constexpr uint32_t kAllocPageRva = 0x2A510u;
constexpr uint32_t kRebuildFreeListRva = 0x2A920u;
constexpr uint8_t kFreeFlag = 0x02u;
constexpr uint32_t kSmallRequestLimit = 0xFE7Bu;
constexpr uint32_t kMaximumArenaReserve = 0x10000000u;
constexpr Mode kCompiledDefaultMode = static_cast<Mode>(STORMBREAKER_DEFAULT_NATIVE_SMALL_REPAIR);

using AllocPageFn = void*(__fastcall*)(NativeArena*, uint32_t, uint32_t);
using RebuildFreeListFn = void(__fastcall*)(NativeArena*);

struct alignas(64) HotConfig {
    std::atomic<Mode> mode{Mode::Off};
    alignas(sizeof(PVOID)) PVOID originalAllocPage = nullptr;
    std::atomic<uintptr_t> rebuildFreeList{0};
    std::atomic<uintptr_t> debugMemoryEnabled{0};
    std::atomic<uintptr_t> protectMemoryEnabled{0};
};

struct alignas(64) RuntimeCounters {
    std::atomic<uint32_t> calls{0};
    std::atomic<uint32_t> bypasses{0};
    alignas(64) std::atomic<uint32_t> promotions{0};
    std::atomic<uint32_t> rebuilds{0};
    std::atomic<uint32_t> invalidArenaSkips{0};
};

HotConfig g_hotConfig{};
RuntimeCounters g_counters{};

inline AllocPageFn LoadOrigAllocPage(bool acquire = false) noexcept {
    PVOID const raw = *static_cast<PVOID const volatile*>(&g_hotConfig.originalAllocPage);
    if (acquire) std::atomic_thread_fence(std::memory_order_acquire);
    return reinterpret_cast<AllocPageFn>(raw);
}

inline void StoreOrigAllocPage(AllocPageFn fn) noexcept {
    std::atomic_thread_fence(std::memory_order_release);
    *static_cast<PVOID volatile*>(&g_hotConfig.originalAllocPage) = reinterpret_cast<PVOID>(fn);
}

inline uint32_t BinForBytes(uint32_t bytes) noexcept {
    const uint32_t raw = bytes >> 5;
    return raw < 8u ? raw : 8u;
}

struct Candidate { NativeFreeBlock* block = nullptr; NativeFreeBlock** link = nullptr; bool valid = true; };

bool ReadMode(Mode* mode) noexcept {
    char v[32]{};
    SetLastError(ERROR_SUCCESS);
    const DWORD len = GetEnvironmentVariableA("STORMBREAKER_NATIVE_SMALL_REPAIR", v, static_cast<DWORD>(sizeof(v)));
    if (len == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) { *mode = kCompiledDefaultMode; return true; }
    if (len == 0 || len >= sizeof(v)) return false;
    if (_stricmp(v, "off") == 0) { *mode = Mode::Off; return true; }
    if (_stricmp(v, "search") == 0) { *mode = Mode::Search; return true; }
    if (_stricmp(v, "coalesce") == 0) { *mode = Mode::Coalesce; return true; }
    return false;
}

bool IsArenaLayoutPlausible(const NativeArena* a) noexcept {
    if (!a || !a->dataStart || !a->bumpEnd || a->reservedBytes < 0x1000u ||
        a->reservedBytes > kMaximumArenaReserve || a->committedBytes > a->reservedBytes) return false;
    const uint64_t base = reinterpret_cast<uintptr_t>(a);
    const uint64_t data = reinterpret_cast<uintptr_t>(a->dataStart);
    const uint64_t bump = reinterpret_cast<uintptr_t>(a->bumpEnd);
    return data >= base + 108u && data <= bump && bump <= base + a->reservedBytes && (data & 7u) == 0 && (bump & 7u) == 0;
}

bool IsFreeBlockPlausible(const NativeArena* a, const NativeFreeBlock* b) noexcept {
    if (!a || !b) return false;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(b);
    const uintptr_t data = reinterpret_cast<uintptr_t>(a->dataStart);
    const uintptr_t bump = reinterpret_cast<uintptr_t>(a->bumpEnd);
    if (addr < data || addr >= bump || (addr & 7u) != 0 || bump - addr < sizeof(NativeFreeBlock)) return false;
    const uint32_t total = b->totalBytes;
    return total >= sizeof(NativeFreeBlock) && (total & 7u) == 0 && total <= bump - addr && (b->flags & kFreeFlag) != 0;
}

Candidate FindCandidate(NativeArena* arena, uint32_t bin, uint32_t required, bool firstFit) noexcept {
    Candidate result{};
    NativeFreeBlock** link = &arena->freeBins[bin];
    uint32_t bestRem = 0x7FFFFFFFu, tol = 16u;
    const size_t maxNodes = (reinterpret_cast<uintptr_t>(arena->bumpEnd) - reinterpret_cast<uintptr_t>(arena->dataStart)) / 8u + 1u;

    for (size_t visited = 0; *link; ++visited) {
        if (visited >= maxNodes || !IsFreeBlockPlausible(arena, *link) || BinForBytes((*link)->totalBytes) != bin) {
            return {nullptr, nullptr, false};
        }
        if (visited >= kMaxTargetScanNodes) break;
        NativeFreeBlock* block = *link;
        if (block->totalBytes >= required) {
            if (firstFit) { result.block = block; result.link = link; break; }
            const uint32_t rem = block->totalBytes - required;
            if (rem < bestRem) {
                result.block = block; result.link = link; bestRem = rem;
                if (rem < tol) break;
                tol += 4u;
            }
        }
        link = &block->next;
    }
    return result;
}

void PromoteCandidateToBinHead(NativeArena* arena, uint32_t bin, const Candidate& c) noexcept {
    if (!c.block || !c.link) return;
    NativeFreeBlock** const headSlot = &arena->freeBins[bin];
    if (c.link == headSlot) return;
    *c.link = c.block->next;
    c.block->next = *headSlot;
    *headSlot = c.block;
}

RepairResult RepairFreeListsValidated(NativeArena* arena, uint32_t requiredTotalBytes) noexcept {
    if (requiredTotalBytes < 8u || requiredTotalBytes > 0xFFFFu || (requiredTotalBytes & 7u) != 0) {
        return RepairResult::InvalidArena;
    }

    const uint32_t target = BinForBytes(requiredTotalBytes);
    const Candidate tc = FindCandidate(arena, target, requiredTotalBytes, false);
    if (!tc.valid) return RepairResult::InvalidArena;
    if (tc.block) { PromoteCandidateToBinHead(arena, target, tc); return RepairResult::FitAlreadyAvailable; }

    const bool targetEmpty = arena->freeBins[target] == nullptr;
    for (uint32_t bin = target + 1u; bin < 9u; ++bin) {
        if (!arena->freeBins[bin]) continue;
        const Candidate hi = FindCandidate(arena, bin, requiredTotalBytes, true);
        if (!hi.valid) return RepairResult::InvalidArena;
        if (targetEmpty) {
            if (hi.block) { PromoteCandidateToBinHead(arena, bin, hi); return RepairResult::FitAlreadyAvailable; }
            return RepairResult::NoFit;
        }
        if (!hi.block) continue;
        *hi.link = hi.block->next;
        hi.block->next = arena->freeBins[target];
        arena->freeBins[target] = hi.block;
        return RepairResult::PromotedHigherBin;
    }
    return RepairResult::NoFit;
}

void* __fastcall HookedAllocPage(NativeArena* arena, uint32_t requested, uint32_t headerFlags) noexcept {
    const bool stats = StormHook::IsRuntimeStatsEnabledFast();
    if (stats) g_counters.calls.fetch_add(1u, std::memory_order_relaxed);
    const Mode mode = g_hotConfig.mode.load(std::memory_order_acquire);
    const AllocPageFn orig = LoadOrigAllocPage();
    if (!orig) return nullptr;

    const auto* prot = reinterpret_cast<const volatile uint32_t*>(g_hotConfig.protectMemoryEnabled.load(std::memory_order_relaxed));
    auto bypass = [&]() { if (stats) g_counters.bypasses.fetch_add(1u, std::memory_order_relaxed); return orig(arena, requested, headerFlags); };
    if (mode == Mode::Off || !arena || requested > kSmallRequestLimit || !prot || *prot != 0) return bypass();

    const auto* dbg = reinterpret_cast<const volatile uint32_t*>(g_hotConfig.debugMemoryEnabled.load(std::memory_order_relaxed));
    const uint32_t required = (requested + 8u + (dbg && *dbg != 0 ? 2u : 0u) + 7u) & ~7u;
    if (!IsArenaLayoutPlausible(arena)) { g_counters.invalidArenaSkips.fetch_add(1u, std::memory_order_relaxed); return orig(arena, requested, headerFlags); }

    const uint32_t target = BinForBytes(required);
    NativeFreeBlock* const head = arena->freeBins[target];
    if (!head) return bypass();
    if (!IsFreeBlockPlausible(arena, head) || BinForBytes(head->totalBytes) != target) {
        g_counters.invalidArenaSkips.fetch_add(1u, std::memory_order_relaxed);
        return orig(arena, requested, headerFlags);
    }
    if (head->totalBytes >= required || (target == 8u && mode == Mode::Search)) return bypass();

    auto noteResult = [](RepairResult r) {
        if (r == RepairResult::PromotedHigherBin) g_counters.promotions.fetch_add(1u, std::memory_order_relaxed);
        else if (r == RepairResult::InvalidArena) g_counters.invalidArenaSkips.fetch_add(1u, std::memory_order_relaxed);
    };
    const RepairResult res = RepairFreeListsValidated(arena, required);
    noteResult(res);
    if (res == RepairResult::NoFit && mode == Mode::Coalesce && arena->adjacentFreeHint >= 4u) {
        if (auto rebuild = reinterpret_cast<RebuildFreeListFn>(g_hotConfig.rebuildFreeList.load(std::memory_order_relaxed))) {
            rebuild(arena);
            g_counters.rebuilds.fetch_add(1u, std::memory_order_relaxed);
            noteResult(RepairFreeLists(arena, required));
        }
    }
    return orig(arena, requested, headerFlags);
}

bool MatchInstructions(const void* addr, const void* expected, size_t size) noexcept {
    __try { return std::memcmp(addr, expected, size) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

} // namespace

RepairResult RepairFreeLists(NativeArena* arena, uint32_t requiredTotalBytes) noexcept {
    if (!IsArenaLayoutPlausible(arena)) return RepairResult::InvalidArena;
    return RepairFreeListsValidated(arena, requiredTotalBytes);
}

bool Configure(const StormApi::ResolvedApi& api) noexcept {
    Reset();
    g_counters.calls.store(0u, std::memory_order_relaxed);
    g_counters.promotions.store(0u, std::memory_order_relaxed);
    g_counters.rebuilds.store(0u, std::memory_order_relaxed);
    g_counters.invalidArenaSkips.store(0u, std::memory_order_relaxed);
    g_counters.bypasses.store(0u, std::memory_order_relaxed);

    Mode req = Mode::Off;
    if (!ReadMode(&req)) return false;
    g_hotConfig.debugMemoryEnabled.store(reinterpret_cast<uintptr_t>(const_cast<uint32_t*>(api.debugMemoryEnabled)), std::memory_order_release);
    g_hotConfig.protectMemoryEnabled.store(reinterpret_cast<uintptr_t>(const_cast<uint32_t*>(api.protectMemoryEnabled)), std::memory_order_release);
    if (!api.module || !api.base || !api.debugMemoryEnabled || !api.protectMemoryEnabled) return req == Mode::Off;

    auto* allocPage = reinterpret_cast<uint8_t*>(api.base + kAllocPageRva);
    auto* rebuild = reinterpret_cast<uint8_t*>(api.base + kRebuildFreeListRva);
    constexpr uint8_t kAllocProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x48, 0x83, 0x3D};
    constexpr uint8_t kRebuildProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x2C, 0xA1};
    if (!MatchInstructions(allocPage, kAllocProlog, sizeof(kAllocProlog)) ||
        !MatchInstructions(rebuild, kRebuildProlog, sizeof(kRebuildProlog))) {
        g_hotConfig.mode.store(Mode::Off, std::memory_order_release);
        return req == Mode::Off;
    }
    StoreOrigAllocPage(reinterpret_cast<AllocPageFn>(allocPage));
    g_hotConfig.rebuildFreeList.store(reinterpret_cast<uintptr_t>(rebuild), std::memory_order_release);
    g_hotConfig.mode.store(req, std::memory_order_release);
    return true;
}

LONG Attach() noexcept {
    if (!LoadOrigAllocPage(true)) return GetMode() == Mode::Off ? NO_ERROR : ERROR_INVALID_FUNCTION;
    return DetourAttach(&g_hotConfig.originalAllocPage, reinterpret_cast<PVOID>(HookedAllocPage));
}

LONG Detach() noexcept {
    if (!LoadOrigAllocPage(true)) return GetMode() == Mode::Off ? NO_ERROR : ERROR_INVALID_FUNCTION;
    return DetourDetach(&g_hotConfig.originalAllocPage, reinterpret_cast<PVOID>(HookedAllocPage));
}

void Reset() noexcept {
    g_hotConfig.mode.store(Mode::Off, std::memory_order_release);
    StoreOrigAllocPage(nullptr);
    g_hotConfig.rebuildFreeList.store(0, std::memory_order_release);
    g_hotConfig.debugMemoryEnabled.store(0, std::memory_order_release);
    g_hotConfig.protectMemoryEnabled.store(0, std::memory_order_release);
}

bool SetMode(Mode mode) noexcept {
    if (mode != Mode::Off && !LoadOrigAllocPage(true)) return false;
    g_hotConfig.mode.store(mode, std::memory_order_release);
    return true;
}

Mode GetMode() noexcept { return g_hotConfig.mode.load(std::memory_order_acquire); }

const char* GetModeName() noexcept {
    switch (GetMode()) {
    case Mode::Search: return "search";
    case Mode::Coalesce: return "coalesce";
    default: return "off";
    }
}

RuntimeStats GetRuntimeStats() noexcept {
    return {g_counters.calls.load(std::memory_order_relaxed), g_counters.promotions.load(std::memory_order_relaxed),
            g_counters.rebuilds.load(std::memory_order_relaxed), g_counters.invalidArenaSkips.load(std::memory_order_relaxed),
            g_counters.bypasses.load(std::memory_order_relaxed)};
}

} // namespace StormNativeSmallRepair

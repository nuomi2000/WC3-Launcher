#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/MemoryPool.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/MemoryBackend.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/StormHook.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/StormTakeover.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/StormApi.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/StormHeapRegistry.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/StormNativeSmallRepair.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/StormOffsets.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Storm/tlsf.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
#include <vector>
#include "../../plugin/StormBreaker/StormMemPoolFix/Base/MemorySafety.h"

bool InstallStormHooks();
namespace StormBreaker { bool AreHooksInstalled(); }

namespace {
std::atomic<int> g_np02NativeFreePassthroughs{0};
std::atomic<int> g_np02NativeReallocPassthroughs{0};
std::atomic<int> g_np02NativeGetSizePassthroughs{0};

int __stdcall Np02StubStormFree(void*, const char*, int, DWORD) {
    g_np02NativeFreePassthroughs.fetch_add(1, std::memory_order_relaxed);
    return 1;
}

void* __fastcall Np02StubStormReAlloc(int, int, void*, size_t, const char*, DWORD, DWORD) {
    g_np02NativeReallocPassthroughs.fetch_add(1, std::memory_order_relaxed);
    return nullptr;
}

int __stdcall Np02StubStormGetSize(void*, const char*, int) {
    g_np02NativeGetSizePassthroughs.fetch_add(1, std::memory_order_relaxed);
    return -1;
}

std::atomic<int> g_pp04NativeAllocCalls{0};
std::atomic<int> g_pp04NativeFreeCalls{0};
std::atomic<int> g_pp04NativeReallocCalls{0};
std::atomic<int> g_pp04NativeGetSizeCalls{0};
void* g_pp04StubAllocReturn = nullptr;
void* g_pp04StubReallocReturn = nullptr;

void* __fastcall Pp04StubStormAlloc(int, int, size_t, const char*, DWORD, DWORD) {
    g_pp04NativeAllocCalls.fetch_add(1, std::memory_order_relaxed);
    return g_pp04StubAllocReturn;
}

int __stdcall Pp04StubStormFree(void*, const char*, int, DWORD) {
    g_pp04NativeFreeCalls.fetch_add(1, std::memory_order_relaxed);
    return 1;
}

void* __fastcall Pp04StubStormReAlloc(int, int, void*, size_t, const char*, DWORD, DWORD) {
    g_pp04NativeReallocCalls.fetch_add(1, std::memory_order_relaxed);
    return g_pp04StubReallocReturn;
}

int __stdcall Pp04StubStormGetSize(void*, const char*, int) {
    g_pp04NativeGetSizeCalls.fetch_add(1, std::memory_order_relaxed);
    return 1234;
}
} // namespace

int main() {
    int failures = 0;
    auto check = [&](bool passed, const char* name) {
        std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
        if (!passed) ++failures;
    };
    // Link and exercise the same production static library, without a game or hooks.
    check(!InstallStormHooks() && !StormBreaker::AreHooksInstalled(),
        "integrated production optimizer refuses hooks without verified game modules");
    SetEnvironmentVariableA("STORMBREAKER_MEMORY_BACKEND", "mimalloc");
    const bool initialized = MemoryPool::Initialize();
    check(initialized && MemoryPool::GetBackendKind() == MemoryPool::BackendKind::Tlsf,
        "production optimizer remains locked to TLSF");
    if (initialized) {
        auto* block = static_cast<unsigned char*>(MemoryPool::Allocate(128 * 1024));
        check(block != nullptr, "integrated TLSF allocates a large block");
        if (block) {
            std::fill_n(block, 128 * 1024, static_cast<unsigned char>(0x5a));
            auto* larger = static_cast<unsigned char*>(MemoryPool::Reallocate(block, 256 * 1024));
            check(larger && std::all_of(larger, larger + 128 * 1024, [](unsigned char c) { return c == 0x5a; }),
                "integrated TLSF reallocation preserves the original contents");
            MemoryPool::Free(larger ? larger : block);
        }
        MemoryPool::Shutdown();
        check(!MemoryPool::IsInitialized(), "isolated TLSF fixture releases its pool");
    }
    check(StormHook::Initialize(), "N1 production Storm allocator initializes without installing game hooks");
    constexpr size_t size = 128 * 1024;
    auto allocate = [](size_t bytes, DWORD flags) {
        return static_cast<unsigned char*>(Hooked_Storm_MemAlloc(0, 0, bytes, "fixture", 1, flags));
    };
    auto release = [](void* block) { if (block) Hooked_Storm_MemFree(block, "fixture", 1, 0); };
    auto* dirty = allocate(size, 0);
    if (dirty) { std::fill_n(dirty, size, 0xa5); release(dirty); }
    auto* zero = allocate(size, StormApi::kFlagZeroMemory);
    check(zero && std::all_of(zero, zero + size, [](unsigned char c) { return c == 0; }),
        "N1 zero-memory allocation clears a recycled dirty block");
    if (zero) {
        std::fill_n(zero, size, 0x5a);
        auto* grown = static_cast<unsigned char*>(Hooked_Storm_MemReAlloc(0, 0, zero, size * 2, "fixture", 1, StormApi::kFlagZeroMemory));
        check(grown && std::all_of(grown, grown + size, [](unsigned char c) { return c == 0x5a; }) &&
            std::all_of(grown + size, grown + size * 2, [](unsigned char c) { return c == 0; }),
            "N1 zero-memory realloc preserves old contents and clears only the grown tail");
        release(grown ? grown : zero);
    }
    auto* fixed = allocate(size, 0);
    auto* blocker = allocate(size, 0);
    if (fixed) {
        std::fill_n(fixed, size, 0x77);
        void* zeroSize = Hooked_Storm_MemReAlloc(0, 0, fixed, 0, "fixture", 1, StormApi::kFlagNoMove);
        check(zeroSize == nullptr && StormHook::IsOurBlock(fixed) && Hooked_Storm_MemGetSize(fixed, "fixture", 0) == size,
            "N1 no-move zero-size request preserves the original allocation and header");
        void* result = Hooked_Storm_MemReAlloc(0, 0, fixed, size * 8, "fixture", 1, StormApi::kFlagNoMove);
        check((result == nullptr || result == fixed) && StormHook::IsOurBlock(fixed),
            "N1 no-move growth never relocates or releases the caller's old block");
        if (result == nullptr || result == fixed) {
            check(std::all_of(fixed, fixed + size, [](unsigned char c) { return c == 0x77; }), "N1 no-move realloc keeps the original payload");
            void* shrunk = Hooked_Storm_MemReAlloc(0, 0, fixed, 4096, "fixture", 1, StormApi::kFlagNoMove);
            check(shrunk == fixed && Hooked_Storm_MemGetSize(fixed, "fixture", 0) == 4096,
                "N1 no-move shrink retains the address and updates the requested size");
            if (shrunk == fixed) {
                void* regrown = Hooked_Storm_MemReAlloc(0, 0, fixed, 8192, "fixture", 1, StormApi::kFlagNoMove | StormApi::kFlagZeroMemory);
                check(regrown == fixed && std::all_of(fixed, fixed + 4096, [](unsigned char c) { return c == 0x77; }) &&
                    std::all_of(fixed + 4096, fixed + 8192, [](unsigned char c) { return c == 0; }),
                    "N1 no-move in-place growth preserves the prefix and clears the new tail below the large threshold");
            }
            release(shrunk ? shrunk : fixed);
        } else { release(result); }
    }
    release(blocker);
    check(StormHook::GetManagedBlockCount() == 0 && StormHook::GetTotalManagedSize() == 0 && MemoryPool::GetRequestedLiveBytes() == 0,
        "N1 in-place realloc and free leave no managed blocks or live budget charge");
    {
        auto* dbl = allocate(size, 0);
        int firstFree = dbl ? Hooked_Storm_MemFree(dbl, "fixture", 1, 0) : 0;
        int secondFree = dbl ? Hooked_Storm_MemFree(dbl, "fixture", 1, 0) : 1;
        check(firstFree == 1 && secondFree == 0,
            "Round 10 Hooked_Storm_MemFree returns 1 on valid free and 0 on rejected double-free");

        bool raceOk = true;
        for (int iter = 0; iter < 64 && raceOk; ++iter) {
            auto* victim = allocate(size, 0);
            if (!victim) { raceOk = false; break; }
            std::atomic<int> ready{0};
            std::atomic<bool> go{false};
            std::atomic<int> successes{0};
            std::thread workers[4];
            for (int t = 0; t < 4; ++t) {
                workers[t] = std::thread([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    if (Hooked_Storm_MemFree(victim, "race", 1, 0) != 0) {
                        successes.fetch_add(1, std::memory_order_acq_rel);
                    }
                });
            }
            while (ready.load(std::memory_order_acquire) < 4) {}
            go.store(true, std::memory_order_release);
            for (auto& w : workers) w.join();
            if (successes.load(std::memory_order_acquire) != 1) raceOk = false;
        }
        check(raceOk && StormHook::GetManagedBlockCount() == 0 && StormHook::GetTotalManagedSize() == 0,
            "Round 10 concurrent Hooked_Storm_MemFree serializes header poison under poolMutex_ with exactly one winner");
    }
    auto& safety=MemorySafety::GetInstance();auto config=MemorySafety::GetDefaultConfig();
    config.enableTracking=config.enableValidation=config.enableDeferredFree=config.enableLeakDetection=config.enableCorruptionDetection=false;
    check(safety.Initialize(config),"memory safety can start inert before its inner switch is enabled live");
    safety.SetConfig(config);
    unsigned char tracking[8]{};MemoryBlockInfo info{};
    check(!safety.RegisterMemoryBlock(tracking,tracking,sizeof(tracking),"fixture",1),"disabled live block tracking does not capture allocations");
    config.enableTracking=true;safety.SetConfig(config);
    check(safety.RegisterMemoryBlock(tracking,tracking,sizeof(tracking),"fixture",1)&&safety.GetMemoryBlockInfo(tracking,info)&&info.size==sizeof(tracking),"enabling the tracking checkbox captures subsequent allocations without restarting the allocator");
    std::thread allocations([&]{for(unsigned n=0;n<10000;++n){safety.RegisterMemoryBlock(tracking,tracking,sizeof(tracking),"fixture",1);safety.TryUnregisterBlock(tracking);}});
    for(unsigned n=0;n<128;++n){config.enableTracking=n%2!=0;safety.SetConfig(config);}
    allocations.join();config.enableTracking=false;safety.SetConfig(config);
    check(!safety.GetMemoryBlockInfo(tracking,info)&&safety.GetStats().currentBlocks==0,"concurrent live tracking toggles retire old records and leave no stale allocation ownership");
    safety.Shutdown();
    StormHook::Shutdown();

    // Round 11: StormTakeover FreeManagedRaw & ReallocateInPlaceRouted serialize header updates/poison under poolMutex_ during concurrent ReAlloc + Free races
    if (StormTakeover::Initialize()) {
        constexpr uint32_t kTestHeapId = 0x80001001u;
        bool takeoverRaceOk = StormTakeover::Testing::RegisterManagedHeap(kTestHeapId, true, "r11_heap", 1);
        for (int inPlaceMode = 0; inPlaceMode < 2 && takeoverRaceOk; ++inPlaceMode) {
            StormTakeover::Testing::SetInPlaceReallocateEnabled(inPlaceMode != 0);
            for (int fastMode = 0; fastMode < 2 && takeoverRaceOk; ++fastMode) {
                StormTakeover::Testing::SetFastFreeEnabled(fastMode != 0);
                for (int iter = 0; iter < 48 && takeoverRaceOk; ++iter) {
                    void* victim = HookedFull_SMemHeapAlloc(kTestHeapId, 0, 128 * 1024);
                    if (!victim) { takeoverRaceOk = false; break; }
                    std::memset(victim, 0x42, 128 * 1024);
                    std::atomic<int> ready{0};
                    std::atomic<bool> go{false};
                    void* reallocOut = nullptr;
                    int freeOut = 0;
                    std::thread tRealloc([&]() {
                        ready.fetch_add(1, std::memory_order_acq_rel);
                        while (!go.load(std::memory_order_acquire)) {}
                        reallocOut = HookedFull_SMemHeapReAlloc(kTestHeapId, StormApi::kFlagZeroMemory, victim, 256 * 1024);
                    });
                    std::thread tFree([&]() {
                        ready.fetch_add(1, std::memory_order_acq_rel);
                        while (!go.load(std::memory_order_acquire)) {}
                        freeOut = HookedFull_SMemHeapFree(kTestHeapId, 0, victim);
                    });
                    while (ready.load(std::memory_order_acquire) < 2) {}
                    go.store(true, std::memory_order_release);
                    tRealloc.join();
                    tFree.join();
                    if (reallocOut != nullptr && reallocOut != victim) {
                        // Moved realloc: must never both move-realloc and free victim!
                        if (freeOut != 0) takeoverRaceOk = false;
                        if (HookedFull_SMemHeapFree(kTestHeapId, 0, reallocOut) == 0) takeoverRaceOk = false;
                    } else if (reallocOut == victim) {
                        // In-place realloc: if tFree ran before tRealloc it would have rejected tRealloc (reallocOut==nullptr);
                        // if tFree ran after tRealloc it already freed victim (freeOut==1), otherwise free victim now.
                        if (inPlaceMode == 0) takeoverRaceOk = false;
                        if (freeOut == 0) {
                            if (HookedFull_SMemHeapFree(kTestHeapId, 0, reallocOut) == 0) takeoverRaceOk = false;
                        }
                    } else {
                        if (freeOut == 0) {
                            if (HookedFull_SMemHeapFree(kTestHeapId, 0, victim) == 0) takeoverRaceOk = false;
                        }
                    }
                    // Allocate & free another block to confirm TLSF free-list pointers were never corrupted
                    void* canaryAlloc = HookedFull_SMemHeapAlloc(kTestHeapId, StormApi::kFlagZeroMemory, 128 * 1024);
                    if (!canaryAlloc || HookedFull_SMemHeapFree(kTestHeapId, 0, canaryAlloc) == 0) {
                        takeoverRaceOk = false;
                    }
                }
            }
        }
        StormTakeover::Testing::SetInPlaceReallocateEnabled(true);
        StormTakeover::Testing::SetFastFreeEnabled(true);
        StormTakeover::Testing::SetTakeoverMode(StormTakeover::TakeoverMode::Full, 0);
        // Round 12 (R12-10): Same-size in-place ReAlloc racing with Free on small blocks must also serialize under poolMutex_
        bool sameSizeRaceOk = true;
        for (int iter = 0; iter < 64 && sameSizeRaceOk; ++iter) {
            void* smallVictim = HookedFull_SMemHeapAlloc(kTestHeapId, 0, 256);
            if (!smallVictim) { sameSizeRaceOk = false; break; }
            std::memset(smallVictim, 0x5C, 256);
            std::atomic<int> ready{0};
            std::atomic<bool> go{false};
            void* reallocOut = nullptr;
            int freeOut = 0;
            std::thread tRealloc([&]() {
                ready.fetch_add(1, std::memory_order_acq_rel);
                while (!go.load(std::memory_order_acquire)) {}
                reallocOut = HookedFull_SMemHeapReAlloc(kTestHeapId, 0, smallVictim, 256);
            });
            std::thread tFree([&]() {
                ready.fetch_add(1, std::memory_order_acq_rel);
                while (!go.load(std::memory_order_acquire)) {}
                freeOut = HookedFull_SMemHeapFree(kTestHeapId, 0, smallVictim);
            });
            while (ready.load(std::memory_order_acquire) < 2) {}
            go.store(true, std::memory_order_release);
            tRealloc.join();
            tFree.join();
            if (reallocOut == smallVictim) {
                if (freeOut == 0) {
                    if (HookedFull_SMemHeapFree(kTestHeapId, 0, reallocOut) == 0) sameSizeRaceOk = false;
                }
            } else if (reallocOut != nullptr) {
                if (freeOut != 0) sameSizeRaceOk = false;
                if (HookedFull_SMemHeapFree(kTestHeapId, 0, reallocOut) == 0) sameSizeRaceOk = false;
            } else {
                if (freeOut == 0) {
                    if (HookedFull_SMemHeapFree(kTestHeapId, 0, smallVictim) == 0) sameSizeRaceOk = false;
                }
            }
        }
        StormTakeover::Testing::SetTakeoverMode(StormTakeover::TakeoverMode::Large, StormApi::kNativeLargeThreshold);
        check(takeoverRaceOk && StormTakeover::GetRuntimeStats().liveBlocks == 0,
            "Round 11 StormTakeover FreeManagedRaw and ReallocateInPlaceRouted serialize header transitions under poolMutex_ during concurrent ReAlloc and Free");
        check(sameSizeRaceOk && StormTakeover::GetRuntimeStats().liveBlocks == 0,
            "Round 12 StormTakeover same-size in-place ReAlloc validates ownership and canary atomically under poolMutex_");
        // Round 18 (R18-09): ValidatePool inspects main TLSF arena, FreeRoutedBatch rejects sb_control_t metadata addresses,
        // and tlsf_block_is_valid_in_range stays strictly inside [range_base, range_base + range_size) bounded by PAGE_NOACCESS guard pages.
        {
            void* ctrlBase = MemoryPool::Internal::GetTLSFHandle();
            bool r18CtrlRejected = false;
            if (ctrlBase) {
                auto* fakePtrInCtrl = static_cast<unsigned char*>(ctrlBase) + 32;
                MemoryPool::BatchFreeEntry badEntry{ fakePtrInCtrl, 0 };
                auto batchRes = MemoryPool::FreeRoutedBatch(&badEntry, 1, MemoryPool::BackendRoute::Tlsf);
                r18CtrlRejected = (batchRes.freedCount == 0) && MemoryPool::Internal::ValidatePool();
            }
            SYSTEM_INFO sys{};
            GetSystemInfo(&sys);
            const size_t pageSz = sys.dwPageSize ? sys.dwPageSize : 4096;
            auto* guarded = static_cast<unsigned char*>(
                VirtualAlloc(nullptr, pageSz * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            bool r18GuardArenaOk = false;
            if (guarded) {
                DWORD oldProt = 0;
                const bool g0 = VirtualProtect(guarded, pageSz, PAGE_NOACCESS, &oldProt) != FALSE;
                const bool g2 = VirtualProtect(guarded + pageSz * 2, pageSz, PAGE_NOACCESS, &oldProt) != FALSE;
                std::vector<unsigned char> ctrlBuf(tlsf_size() + 16, 0);
                uintptr_t ctrlAligned = (reinterpret_cast<uintptr_t>(ctrlBuf.data()) + 7u) & ~static_cast<uintptr_t>(7u);
                tlsf_t isoTlsf = tlsf_create(reinterpret_cast<void*>(ctrlAligned));
                unsigned char* arena = guarded + pageSz;
                pool_t isoPool = (g0 && g2 && isoTlsf) ? tlsf_add_pool(isoTlsf, arena, pageSz) : nullptr;
                if (isoPool) {
                    void* pFirst = tlsf_malloc(isoTlsf, 64);
                    const bool validLive = pFirst && tlsf_block_is_valid_in_range(pFirst, arena, pageSz) == 1;
                    // Forge kFlagPrevFree (2u) on the very first physical block; must return 0 without reading page 0!
                    auto* sizeAndFlags = reinterpret_cast<size_t*>(static_cast<unsigned char*>(pFirst) - sizeof(size_t));
                    const size_t savedFlags = *sizeAndFlags;
                    *sizeAndFlags = savedFlags | static_cast<size_t>(2u);
                    const bool forgedFirstRejected = (tlsf_block_is_valid_in_range(pFirst, arena, pageSz) == 0);
                    *sizeAndFlags = savedFlags;
                    // Probe near sentinel / end of page 1; must return 0 without reading page 2!
                    const bool nearEndRejected =
                        (tlsf_block_is_valid_in_range(arena, arena, pageSz) == 0) &&
                        (tlsf_block_is_valid_in_range(arena + pageSz - sizeof(size_t), arena, pageSz) == 0) &&
                        (tlsf_block_is_valid_in_range(arena + pageSz - 2 * sizeof(size_t), arena, pageSz) == 0);
                    tlsf_free(isoTlsf, pFirst);
                    r18GuardArenaOk = validLive && forgedFirstRejected && nearEndRejected && (tlsf_check_pool(isoPool) == 0);
                }
                VirtualFree(guarded, 0, MEM_RELEASE);
            }
            check(r18CtrlRejected && r18GuardArenaOk,
                "Round 18 TLSF ValidatePool checks main arena, rejects sb_control_t pointers, and keeps tlsf_block_is_valid_in_range strictly within guard-page bounds");
        }
        // NP-01: TryFastManagedFree enforces snapshot heapId/requestedSize under poolMutex_ to block cross-heap ABA free/poison
        {
            constexpr uint32_t kHeapA = 0x80002001u;
            constexpr uint32_t kHeapB = 0x80002002u;
            bool np01Ok =
                StormTakeover::Testing::RegisterManagedHeap(kHeapA, true, "np01_heap_a", 1) &&
                StormTakeover::Testing::RegisterManagedHeap(kHeapB, true, "np01_heap_b", 2);
            StormTakeover::Testing::SetFastFreeEnabled(true);
            StormTakeover::Testing::SetRegistryAccountingEnabled(true);
            for (int iter = 0; iter < 64 && np01Ok; ++iter) {
                constexpr uint32_t kBlockSize = 128u * 1024u;
                void* victim = HookedFull_SMemHeapAlloc(kHeapA, 0, kBlockSize);
                if (!victim) { np01Ok = false; break; }
                std::memset(victim, 0xA5, kBlockSize);
                std::atomic<int> ready{0};
                std::atomic<bool> go{false};
                int freeA = 0;
                int freeB = 0;
                void* reallocatedInB = nullptr;
                std::thread tStaleFree([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    freeA = HookedFull_SMemHeapFree(kHeapA, 0, victim);
                });
                std::thread tFreeAndReallocB([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    freeB = HookedFull_SMemHeapFree(kHeapA, 0, victim);
                    if (freeB != 0) {
                        reallocatedInB = HookedFull_SMemHeapAlloc(kHeapB, 0, kBlockSize);
                        if (reallocatedInB) {
                            std::memset(reallocatedInB, 0xB7, kBlockSize);
                        }
                    }
                });
                while (ready.load(std::memory_order_acquire) < 2) {}
                go.store(true, std::memory_order_release);
                tStaleFree.join();
                tFreeAndReallocB.join();

                if (((freeA != 0) ? 1 : 0) + ((freeB != 0) ? 1 : 0) != 1) {
                    np01Ok = false;
                }
                if (reallocatedInB) {
                    auto* bytes = static_cast<unsigned char*>(reallocatedInB);
                    uint32_t qSize = 0;
                    uint32_t qHeap = 0;
                    const bool intact =
                        StormTakeover::QueryPointer(reallocatedInB, &qSize, &qHeap) ==
                            StormTakeover::BlockQueryResult::Managed &&
                        qHeap == kHeapB && qSize == kBlockSize &&
                        std::all_of(bytes, bytes + kBlockSize,
                                    [](unsigned char c) { return c == 0xB7; });
                    if (!intact || HookedFull_SMemHeapFree(kHeapB, 0, reallocatedInB) == 0) {
                        np01Ok = false;
                    }
                }
            }
            check(np01Ok && StormTakeover::GetRuntimeStats().liveBlocks == 0 &&
                      MemoryPool::GetRequestedLiveBytes() == 0,
                  "NP-01 TryFastManagedFree enforces snapshot heapId/requestedSize under poolMutex_ during cross-heap ABA reuse");
        }
        // NP-34: BuildManagedBlockEnumeration dynamically handles >64 blocks and concurrent allocations without failing
        {
            constexpr uint32_t kEnumHeap = 0x80002003u;
            bool np34Ok = StormTakeover::Testing::RegisterManagedHeap(kEnumHeap, true, "np34_enum", 1);
            StormTakeover::Testing::SetTakeoverMode(StormTakeover::TakeoverMode::Full, 0);
            std::vector<void*> blocks;
            blocks.reserve(96);
            for (int i = 0; i < 96 && np34Ok; ++i) {
                void* p = HookedFull_SMemHeapAlloc(kEnumHeap, 0, 128);
                if (!p) { np34Ok = false; break; }
                blocks.push_back(p);
            }
            if (np34Ok) {
                void* cursor = nullptr;
                void* next = nullptr;
                StormApi::BlockInfo481 info{};
                info.structSize = sizeof(info);
                size_t visitedCount = 0;
                while (HookedFull_SMemFindNextBlock(kEnumHeap, cursor, &next, &info) != 0 && next != nullptr) {
                    ++visitedCount;
                    cursor = next;
                    next = nullptr;
                }
                if (visitedCount != blocks.size()) {
                    np34Ok = false;
                }
            }
            for (void* p : blocks) {
                if (HookedFull_SMemHeapFree(kEnumHeap, 0, p) == 0) {
                    np34Ok = false;
                }
            }
            StormTakeover::Testing::SetTakeoverMode(StormTakeover::TakeoverMode::Large, StormApi::kNativeLargeThreshold);
            check(np34Ok && StormTakeover::GetRuntimeStats().liveBlocks == 0,
                  "NP-34 BuildManagedBlockEnumeration enumerates all managed blocks cleanly with headroom and retry capacity");
        }
        StormTakeover::Shutdown();
    } else {
        check(false, "Round 11 StormTakeover initializes cleanly for concurrent ReAlloc/Free test");
    }

    // NP-03 & NP-37: tlsf_remove_pool ignores non-empty pools, TlsfBackend::Shutdown survives live ExtraPools,
    // and FreeConditional empty ExtraPool reclamation preserves extendCount.
    {
        MemoryPool::Shutdown();
        std::vector<unsigned char> ctrlBuf(tlsf_size() + 16, 0);
        uintptr_t ctrlAligned = (reinterpret_cast<uintptr_t>(ctrlBuf.data()) + 7u) & ~static_cast<uintptr_t>(7u);
        std::vector<unsigned char> poolBuf(64 * 1024 + 16, 0);
        uintptr_t poolAligned = (reinterpret_cast<uintptr_t>(poolBuf.data()) + 7u) & ~static_cast<uintptr_t>(7u);
        tlsf_t isoTlsf = tlsf_create(reinterpret_cast<void*>(ctrlAligned));
        pool_t isoPool = isoTlsf ? tlsf_add_pool(isoTlsf, reinterpret_cast<void*>(poolAligned), 64 * 1024) : nullptr;
        bool np03DirectOk = false;
        if (isoPool) {
            auto* live = static_cast<unsigned char*>(tlsf_malloc(isoTlsf, 128));
            if (live) {
                std::memset(live, 0xCC, 128);
                tlsf_remove_pool(isoTlsf, isoPool);
                const bool stillIntact = (tlsf_pool_is_empty(isoPool) == 0) &&
                    std::all_of(live, live + 128, [](unsigned char c) { return c == 0xCC; });
                tlsf_free(isoTlsf, live);
                const bool nowEmpty = (tlsf_pool_is_empty(isoPool) == 1) && (tlsf_check(isoTlsf) == 0);
                tlsf_remove_pool(isoTlsf, isoPool);
                np03DirectOk = stillIntact && nowEmpty && (tlsf_check(isoTlsf) == 0);
            }
        }

        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 32u * 1024u * 1024u;
        smallConfig.extendGranularity = 256u * 1024u;
        smallConfig.alignment = 16u;
        bool np37ExtendPreserved = false;
        bool np03ShutdownLiveExtraOk = false;
        if (MemoryPool::SetConfig(smallConfig) && MemoryPool::Initialize()) {
            void* extraBlock = MemoryPool::Allocate(2u * 1024u * 1024u);
            const uint64_t extendAfterAlloc = MemoryPool::GetExtendedStats().extendCount;
            if (extraBlock) {
                MemoryPool::Free(extraBlock);
            }
            const auto statsAfterFree = MemoryPool::GetExtendedStats();
            np37ExtendPreserved = (extraBlock != nullptr) &&
                (extendAfterAlloc >= 1u) &&
                (statsAfterFree.extendCount == extendAfterAlloc) &&
                (statsAfterFree.trimCount >= 1u);
            MemoryPool::Shutdown();
        }
        if (auto isoBackend = MemoryPool::Internal::CreateTlsfBackend()) {
            if (isoBackend->Initialize(smallConfig)) {
                size_t usable = 0;
                auto* liveExtra = static_cast<unsigned char*>(
                    isoBackend->Allocate(2u * 1024u * 1024u, &usable));
                if (liveExtra) {
                    std::memset(liveExtra, 0xCC, 2u * 1024u * 1024u);
                }
                const bool grewPool = isoBackend->GetPoolCount() >= 2u;
                isoBackend->Shutdown();
                np03ShutdownLiveExtraOk = (liveExtra != nullptr) && grewPool &&
                    (isoBackend->GetPoolCount() == 0u);
            }
        }
        MemoryPool::SetConfig(savedConfig);
        check(np03DirectOk && np03ShutdownLiveExtraOk,
              "NP-03 tlsf_remove_pool rejects non-empty pools and TlsfBackend::Shutdown survives live ExtraPools");
        check(np37ExtendPreserved,
              "NP-37 FreeConditional empty ExtraPool reclamation preserves extendCount while incrementing trimCount");
    }

    // NP-02: Lock-free MayOwnAddress -> IsRecentlyFreedPointer ordering and SEH-protected native passthrough
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 32u * 1024u * 1024u;
        smallConfig.extendGranularity = 256u * 1024u;
        smallConfig.alignment = 16u;
        bool np02Ok = MemoryPool::SetConfig(smallConfig) && StormHook::Initialize();
        if (np02Ok) {
            const auto savedFree = g_origStormFree;
            const auto savedReAlloc = g_origStormReAlloc;
            const auto savedGetSize = g_origStormGetSize;
            g_np02NativeFreePassthroughs.store(0, std::memory_order_relaxed);
            g_np02NativeReallocPassthroughs.store(0, std::memory_order_relaxed);
            g_np02NativeGetSizePassthroughs.store(0, std::memory_order_relaxed);
            g_origStormFree = &Np02StubStormFree;
            g_origStormReAlloc = &Np02StubStormReAlloc;
            g_origStormGetSize = &Np02StubStormGetSize;

            for (int iter = 0; iter < 32 && np02Ok; ++iter) {
                constexpr size_t kExtraSize = 2u * 1024u * 1024u;
                void* victim = Hooked_Storm_MemAlloc(0, 0, kExtraSize, "np02", 1, 0);
                if (!victim) { np02Ok = false; break; }
                std::memset(victim, 0x33, kExtraSize);
                std::atomic<int> ready{0};
                std::atomic<bool> go{false};
                int free0 = 0;
                int free1 = 0;
                int sizeResult = 0;
                void* reallocResult = nullptr;
                std::thread t0([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    free0 = Hooked_Storm_MemFree(victim, "np02", 1, 0);
                });
                std::thread t1([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    free1 = Hooked_Storm_MemFree(victim, "np02", 1, 0);
                });
                std::thread t2([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    sizeResult = Hooked_Storm_MemGetSize(victim, "np02", 0);
                });
                std::thread t3([&]() {
                    ready.fetch_add(1, std::memory_order_acq_rel);
                    while (!go.load(std::memory_order_acquire)) {}
                    reallocResult = Hooked_Storm_MemReAlloc(
                        0, 0, victim, kExtraSize * 2u, "np02", 1, StormApi::kFlagNoMove);
                });
                while (ready.load(std::memory_order_acquire) < 4) {}
                go.store(true, std::memory_order_release);
                t0.join();
                t1.join();
                t2.join();
                t3.join();

                if (((free0 != 0) ? 1 : 0) + ((free1 != 0) ? 1 : 0) != 1 ||
                    reallocResult != nullptr ||
                    (sizeResult != -1 && sizeResult != static_cast<int>(kExtraSize)) ||
                    MemoryPool::MayOwnAddress(victim, nullptr)) {
                    np02Ok = false;
                }
            }
            if (g_np02NativeFreePassthroughs.load(std::memory_order_acquire) != 0 ||
                g_np02NativeReallocPassthroughs.load(std::memory_order_acquire) != 0 ||
                g_np02NativeGetSizePassthroughs.load(std::memory_order_acquire) != 0) {
                np02Ok = false;
            }

            // Verify null/SEH-protected passthrough when original Storm pointers are null.
            g_origStormFree = nullptr;
            g_origStormReAlloc = nullptr;
            g_origStormGetSize = nullptr;
            alignas(16) unsigned char fakeNativeBuf[64]{};
            void* fakeNativePtr = fakeNativeBuf + 32;
            const bool nullPassthroughSafe =
                Hooked_Storm_MemFree(fakeNativePtr, "np02-null", 1, 0) == 0 &&
                Hooked_Storm_MemReAlloc(0, 0, fakeNativePtr, 64, "np02-null", 1, 0) == nullptr;
            if (!nullPassthroughSafe) {
                np02Ok = false;
            }

            g_origStormFree = savedFree;
            g_origStormReAlloc = savedReAlloc;
            g_origStormGetSize = savedGetSize;
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
        }
        MemoryPool::SetConfig(savedConfig);
        check(np02Ok,
              "NP-02 lock-free MayOwnAddress -> IsRecentlyFreedPointer ordering blocks native passthrough during ExtraPool reclaim and guards native calls");
    }

    // NP-04: StormNativeSmallRepair::RepairFreeLists validates free-block bounds/alignment/overflow before dereferencing
    {
        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        const size_t pageSz = sys.dwPageSize ? sys.dwPageSize : 4096u;
        auto* guarded = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, pageSz * 3u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        bool np04Ok = false;
        if (guarded) {
            DWORD oldProt = 0;
            const bool g0 = VirtualProtect(guarded, pageSz, PAGE_NOACCESS, &oldProt) != FALSE;
            const bool g2 = VirtualProtect(guarded + pageSz * 2u, pageSz, PAGE_NOACCESS, &oldProt) != FALSE;
            if (g0 && g2) {
                auto* arenaPage = guarded + pageSz;
                std::memset(arenaPage, 0, pageSz);
                auto* arena = reinterpret_cast<StormNativeSmallRepair::NativeArena*>(arenaPage);
                arena->dataStart = arenaPage + 128u;
                arena->bumpEnd = arenaPage + pageSz;
                arena->reservedBytes = static_cast<uint32_t>(pageSz);
                arena->committedBytes = static_cast<uint32_t>(pageSz);

                // 1) Corrupted pointer into lower PAGE_NOACCESS guard page
                arena->freeBins[1] = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(guarded + 64u);
                const bool rejectLowerGuard =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;

                // 2) Corrupted pointer right at bumpEnd (upper PAGE_NOACCESS guard page)
                arena->freeBins[1] = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(arena->bumpEnd);
                const bool rejectUpperGuard =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;

                // 3) Truncated tail pointer (bumpEnd - 4) whose 8-byte header crosses into upper PAGE_NOACCESS guard page
                arena->freeBins[1] = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(arena->bumpEnd - 4u);
                const bool rejectTruncatedTail =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;

                // 4) Low address & near-0xFFFFFFFF wrap-around address
                arena->freeBins[1] = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(static_cast<uintptr_t>(0x10u));
                const bool rejectLow =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;
                arena->freeBins[1] = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(static_cast<uintptr_t>(0xFFFFFFF8u));
                const bool rejectWrap =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;

                // 5) Block inside [dataStart, bumpEnd) whose totalBytes exceeds bumpEnd - address
                auto* tailBlock = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(arena->bumpEnd - 8u);
                tailBlock->totalBytes = 64u;
                tailBlock->flags = 0x02u;
                tailBlock->next = nullptr;
                arena->freeBins[1] = tailBlock;
                const bool rejectOversize =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;

                // 6) Valid free-list promotion still succeeds
                auto* smallBlock = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(arena->dataStart);
                smallBlock->totalBytes = 32u;
                smallBlock->flags = 0x02u;
                smallBlock->next = nullptr;
                auto* biggerBlock = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(arena->dataStart + 64u);
                biggerBlock->totalBytes = 64u;
                biggerBlock->flags = 0x02u;
                biggerBlock->next = nullptr;
                arena->freeBins[1] = smallBlock;
                arena->freeBins[2] = biggerBlock;
                const bool validPromote =
                    StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                        StormNativeSmallRepair::RepairResult::PromotedHigherBin &&
                    arena->freeBins[1] == biggerBlock &&
                    arena->freeBins[2] == nullptr;

                np04Ok = rejectLowerGuard && rejectUpperGuard && rejectTruncatedTail &&
                         rejectLow && rejectWrap && rejectOversize && validPromote;
            }
            VirtualFree(guarded, 0, MEM_RELEASE);
        }
        check(np04Ok,
              "NP-04 StormNativeSmallRepair::RepairFreeLists validates bounds, alignment and overflow before reading NativeFreeBlock");
    }

    // NP-06: StormHeapRegistry SaturatingSubtract CAS never transiently wraps live/peak bytes to ~4 GiB
    {
        StormHeapRegistry::Registry reg;
        bool np06Ok = reg.Initialize();
        constexpr uint32_t kRegHeap = 0x80003001u;
        if (np06Ok) {
            np06Ok = reg.RegisterManaged(kRegHeap, StormHeapRegistry::HeapKind::Explicit, "np06_heap", 1) ==
                     StormHeapRegistry::CreateResult::CreatedManaged;
            for (int iter = 0; iter < 64 && np06Ok; ++iter) {
                StormHeapRegistry::Registry::OperationGuard seedGuard;
                if (reg.Acquire(kRegHeap, &seedGuard) != StormHeapRegistry::AccessResult::Managed) {
                    np06Ok = false;
                    break;
                }
                seedGuard.RecordAllocation(100u, 128u);
                seedGuard.Reset();

                std::atomic<int> ready{0};
                std::atomic<bool> go{false};
                std::thread workers[4];
                for (int t = 0; t < 4; ++t) {
                    workers[t] = std::thread([&]() {
                        StormHeapRegistry::Registry::OperationGuard g;
                        if (reg.Acquire(kRegHeap, &g) == StormHeapRegistry::AccessResult::Managed) {
                            ready.fetch_add(1, std::memory_order_acq_rel);
                            while (!go.load(std::memory_order_acquire)) {}
                            g.RecordFree(4096u, 4096u);
                        } else {
                            ready.fetch_add(1, std::memory_order_acq_rel);
                        }
                    });
                }
                while (ready.load(std::memory_order_acquire) < 4) {}
                go.store(true, std::memory_order_release);
                for (auto& w : workers) w.join();

                StormHeapRegistry::HeapSnapshot snap{};
                const auto copied = reg.CopySnapshots(&snap, 1u);
                if (copied.written != 1u ||
                    snap.liveRequestedBytes != 0u ||
                    snap.liveUsableBytes != 0u ||
                    snap.peakRequestedBytes > 100u ||
                    snap.peakUsableBytes > 128u) {
                    np06Ok = false;
                }
            }
            StormHeapRegistry::DestroyToken token{};
            const bool destroyed =
                reg.BeginDestroy(kRegHeap, &token) == StormHeapRegistry::DestroyResult::BegunManaged &&
                reg.FinishDestroy(&token, StormHeapRegistry::FinishMode::RequireEmpty) ==
                    StormHeapRegistry::DestroyResult::Finished;
            np06Ok = np06Ok && destroyed && reg.Shutdown();
        }
        check(np06Ok,
              "NP-06 StormHeapRegistry SaturatingSubtract CAS avoids underflow wrap-around and preserves FinishDestroy(RequireEmpty)");
    }

    // NP-38: JVM_MemPool::Free and IsFromPool verify bounds and g_jvmBlocks membership before dereferencing header->magic
    {
        bool np38Ok = JVM_MemPool::Initialize();
        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        const size_t pageSz = sys.dwPageSize ? sys.dwPageSize : 4096u;
        void* noAccessPage = VirtualAlloc(nullptr, pageSz, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
        if (np38Ok && noAccessPage) {
            void* lowPtr = reinterpret_cast<void*>(static_cast<uintptr_t>(4u));
            void* guardedPtr = static_cast<unsigned char*>(noAccessPage) + 64u;
            alignas(16) unsigned char stackForeign[64]{};
            void* foreignPtr = stackForeign + 32u;

            JVM_MemPool::Free(lowPtr);
            JVM_MemPool::Free(guardedPtr);
            JVM_MemPool::Free(foreignPtr);
            const bool rejectedForeign =
                !JVM_MemPool::IsFromPool(lowPtr) &&
                !JVM_MemPool::IsFromPool(guardedPtr) &&
                !JVM_MemPool::IsFromPool(foreignPtr);

            void* validJvm = JVM_MemPool::Allocate(0x28A8u);
            const bool allocOk = validJvm != nullptr && JVM_MemPool::IsFromPool(validJvm) &&
                                 JVM_MemPool::GetUsedSize() == 0x28A8u;
            JVM_MemPool::Free(validJvm);
            // Second free on already VirtualFree'd block must reject cleanly without reading header->magic
            JVM_MemPool::Free(validJvm);
            const bool freeOk = !JVM_MemPool::IsFromPool(validJvm) && JVM_MemPool::GetUsedSize() == 0u;

            np38Ok = rejectedForeign && allocOk && freeOk;
        } else {
            np38Ok = false;
        }
        if (noAccessPage) {
            VirtualFree(noAccessPage, 0, MEM_RELEASE);
        }
        JVM_MemPool::Cleanup();
        check(np38Ok,
              "NP-38 JVM_MemPool::Free rejects low, unmapped PAGE_NOACCESS, foreign and double-freed pointers before dereferencing header");
    }

    // PP-04a: FastFilter [minAddr, maxAddrInclusive] range fast-reject, dynamic ExtraPool expansion/contraction, 8 KiB bitset gap rejection, and isolated backend non-pollution
    {
        MemoryPool::Shutdown();
        const auto emptyBounds = MemoryPool::FastFilter::GetBoundsSnapshot();
        alignas(16) unsigned char stackSample[64]{};
        const bool emptyOk =
            emptyBounds.minAddr == UINTPTR_MAX &&
            emptyBounds.maxAddrInclusive == 0u &&
            !MemoryPool::FastFilter::MayOwnAddressFast(nullptr) &&
            !MemoryPool::FastFilter::MayOwnAddressFast(stackSample + 16) &&
            !MemoryPool::MayOwnAddress(stackSample + 16, nullptr);

        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 32u * 1024u * 1024u;
        smallConfig.extendGranularity = 256u * 1024u;
        smallConfig.alignment = 16u;

        bool rangeOk = emptyOk && MemoryPool::SetConfig(smallConfig) && StormHook::Initialize();
        if (rangeOk) {
            const auto initialBounds = MemoryPool::FastFilter::GetBoundsSnapshot();
            void* pMain = Hooked_Storm_MemAlloc(0, 0, 128u * 1024u, "pp04a-main", 1, 0);
            const uintptr_t mainAddr = reinterpret_cast<uintptr_t>(pMain);
            const bool mainInside =
                pMain != nullptr &&
                initialBounds.minAddr <= initialBounds.maxAddrInclusive &&
                mainAddr >= initialBounds.minAddr &&
                mainAddr <= initialBounds.maxAddrInclusive &&
                MemoryPool::FastFilter::MayOwnAddressFast(pMain) &&
                MemoryPool::MayOwnAddress(pMain, nullptr);
            const bool outOfBoundsRejected =
                (initialBounds.minAddr < 0x10000u ||
                 !MemoryPool::FastFilter::MayOwnAddressFast(
                     reinterpret_cast<const void*>(initialBounds.minAddr - 0x10000u))) &&
                (initialBounds.maxAddrInclusive == UINTPTR_MAX ||
                 !MemoryPool::FastFilter::MayOwnAddressFast(
                     reinterpret_cast<const void*>(initialBounds.maxAddrInclusive + 1u)));

            // Isolated backend (registerInGlobalFilter=false) must not pollute global FastFilter.
            bool isolatedClean = false;
            if (auto iso = MemoryPool::Internal::CreateTlsfBackend()) {
                if (iso->Initialize(smallConfig)) {
                    size_t isoUsable = 0;
                    void* pIso = iso->Allocate(128u * 1024u, &isoUsable);
                    isolatedClean =
                        pIso != nullptr &&
                        iso->MayContainAddress(pIso) &&
                        !MemoryPool::FastFilter::MayOwnAddressFast(pIso);
                    if (pIso) {
                        iso->Free(pIso);
                    }
                    iso->Shutdown();
                }
            }

            // Force ExtraPool growth (2 MiB > 1 MiB initialSize) and verify dynamic bounds expansion.
            void* pExtra = Hooked_Storm_MemAlloc(0, 0, 2u * 1024u * 1024u, "pp04a-extra", 1, 0);
            const uintptr_t extraAddr = reinterpret_cast<uintptr_t>(pExtra);
            const auto grownBounds = MemoryPool::FastFilter::GetBoundsSnapshot();
            const bool expandedOk =
                pExtra != nullptr &&
                extraAddr >= grownBounds.minAddr &&
                extraAddr <= grownBounds.maxAddrInclusive &&
                MemoryPool::FastFilter::MayOwnAddressFast(pExtra) &&
                MemoryPool::MayOwnAddress(pExtra, nullptr) &&
                grownBounds.minAddr <= initialBounds.minAddr &&
                grownBounds.maxAddrInclusive >= initialBounds.maxAddrInclusive &&
                (grownBounds.minAddr < initialBounds.minAddr ||
                 grownBounds.maxAddrInclusive > initialBounds.maxAddrInclusive);

            // If there is a 64 KiB gap between mainPool and extraPool inside [min, max], bitset must reject it.
            bool gapCheckOk = true;
            const uintptr_t initSpan = initialBounds.maxAddrInclusive - initialBounds.minAddr + 1u;
            const uintptr_t grownSpan = grownBounds.maxAddrInclusive - grownBounds.minAddr + 1u;
            if (grownSpan > initSpan + 2u * 1024u * 1024u + 0x10000u) {
                for (uintptr_t probe = grownBounds.minAddr;
                     probe < grownBounds.maxAddrInclusive;
                     probe += 0x10000u) {
                    const bool inInit =
                        probe >= initialBounds.minAddr && probe <= initialBounds.maxAddrInclusive;
                    if (!inInit && !MemoryPool::OwnsAddress(reinterpret_cast<const void*>(probe), nullptr)) {
                        gapCheckOk = !MemoryPool::FastFilter::MayOwnAddressFast(
                            reinterpret_cast<const void*>(probe));
                        break;
                    }
                }
            }

            // Freeing pExtra reclaims the ExtraPool and contracts bounds back while preserving pMain.
            const bool extraFreed = pExtra && Hooked_Storm_MemFree(pExtra, "pp04a-extra", 1, 0) == 1;
            const auto contractedBounds = MemoryPool::FastFilter::GetBoundsSnapshot();
            const bool contractedOk =
                extraFreed &&
                !MemoryPool::FastFilter::MayOwnAddressFast(pExtra) &&
                !MemoryPool::MayOwnAddress(pExtra, nullptr) &&
                MemoryPool::FastFilter::MayOwnAddressFast(pMain) &&
                contractedBounds.minAddr == initialBounds.minAddr &&
                contractedBounds.maxAddrInclusive == initialBounds.maxAddrInclusive;

            if (pMain) {
                Hooked_Storm_MemFree(pMain, "pp04a-main", 1, 0);
            }
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();

            const auto resetBounds = MemoryPool::FastFilter::GetBoundsSnapshot();
            const bool resetOk =
                resetBounds.minAddr == UINTPTR_MAX &&
                resetBounds.maxAddrInclusive == 0u &&
                !MemoryPool::FastFilter::MayOwnAddressFast(pMain);

            rangeOk = mainInside && outOfBoundsRejected && isolatedClean &&
                      expandedOk && gapCheckOk && contractedOk && resetOk;
        }
        MemoryPool::SetConfig(savedConfig);
        check(rangeOk,
              "PP-04a FastFilter [minAddr, maxAddrInclusive] and 8 KiB bitset reject out-of-range/gap addresses, expand/contract across ExtraPool lifecycle, and isolate standalone backends");
    }

    // PP-04b: Small-block no-SEH fast path, MayOwnAddressFast -> IsRecentlyFreedPointer ordering invariant, and native large counter-fix cold path
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 32u * 1024u * 1024u;
        smallConfig.extendGranularity = 256u * 1024u;
        smallConfig.alignment = 16u;

        bool pp04bOk = MemoryPool::SetConfig(smallConfig) && StormHook::Initialize();
        if (pp04bOk) {
            StormHook::SetRuntimeStatsEnabled(false);
            const auto savedAlloc = g_origStormAlloc;
            const auto savedFree = g_origStormFree;
            const auto savedReAlloc = g_origStormReAlloc;
            const auto savedGetSize = g_origStormGetSize;
            const uintptr_t savedStormBase = gStormDllBase;
            const uintptr_t savedTotalOffset = OFFSET_g_TotalAllocatedMemory;

            alignas(16) unsigned char fakeSmallBuf[64]{};
            unsigned char* fakeSmallUser = fakeSmallBuf + 32;
            *(fakeSmallUser - 5) = 0x00u; // native small block header flag

            alignas(16) unsigned char fakeLargeBuf[64]{};
            alignas(4) uint8_t fakeStormHdr[8]{};
            *reinterpret_cast<uint16_t*>(fakeStormHdr) = 0x1000u;
            fakeStormHdr[3] = 0x04u;
            unsigned char* fakeLargeUser = fakeLargeBuf + 32;
            *reinterpret_cast<uint32_t*>(fakeLargeUser - 16) = 0x20000u;
            *reinterpret_cast<uint16_t**>(fakeLargeUser - 12) =
                reinterpret_cast<uint16_t*>(fakeStormHdr);
            *(fakeLargeUser - 5) = 0x08u; // native large block header flag

            g_pp04NativeAllocCalls.store(0, std::memory_order_relaxed);
            g_pp04NativeFreeCalls.store(0, std::memory_order_relaxed);
            g_pp04NativeReallocCalls.store(0, std::memory_order_relaxed);
            g_pp04NativeGetSizeCalls.store(0, std::memory_order_relaxed);
            g_pp04StubAllocReturn = fakeSmallUser;
            g_pp04StubReallocReturn = fakeSmallUser;
            g_origStormAlloc = &Pp04StubStormAlloc;
            g_origStormFree = &Pp04StubStormFree;
            g_origStormReAlloc = &Pp04StubStormReAlloc;
            g_origStormGetSize = &Pp04StubStormGetSize;

            // 1) Small native allocations/frees/reallocs/getSize take the direct fast path.
            void* smallAlloc = Hooked_Storm_MemAlloc(0, 0, 128u, "pp04b", 1, 0);
            const int smallSize = Hooked_Storm_MemGetSize(fakeSmallUser, "pp04b", 0);
            void* smallRealloc1 = Hooked_Storm_MemReAlloc(0, 0, nullptr, 128u, "pp04b", 1, 0);
            void* smallRealloc2 = Hooked_Storm_MemReAlloc(0, 0, fakeSmallUser, 256u, "pp04b", 1, 0);
            const int smallFree = Hooked_Storm_MemFree(fakeSmallUser, "pp04b", 1, 0);
            const int nullFree = Hooked_Storm_MemFree(nullptr, "pp04b", 1, 0);
            const bool fastSmallOk =
                smallAlloc == fakeSmallUser &&
                smallSize == 1234 &&
                smallRealloc1 == fakeSmallUser &&
                smallRealloc2 == fakeSmallUser &&
                smallFree == 1 &&
                nullFree == 1 &&
                g_pp04NativeAllocCalls.load(std::memory_order_relaxed) == 1 &&
                g_pp04NativeGetSizeCalls.load(std::memory_order_relaxed) == 1 &&
                g_pp04NativeReallocCalls.load(std::memory_order_relaxed) == 2 &&
                g_pp04NativeFreeCalls.load(std::memory_order_relaxed) == 1;

            // 2) After freeing an ExtraPool block, MayOwnAddressFast returns false, yet
            //    IsRecentlyFreedPointer MUST still block native passthrough (NP-02 invariant).
            void* extraVictim = Hooked_Storm_MemAlloc(0, 0, 2u * 1024u * 1024u, "pp04b-extra", 1, 0);
            const int freeCountBefore = g_pp04NativeFreeCalls.load(std::memory_order_relaxed);
            const int reallocCountBefore = g_pp04NativeReallocCalls.load(std::memory_order_relaxed);
            const int sizeCountBefore = g_pp04NativeGetSizeCalls.load(std::memory_order_relaxed);
            const bool freedExtra = extraVictim && Hooked_Storm_MemFree(extraVictim, "pp04b-extra", 1, 0) == 1;
            const bool extraReclaimed = freedExtra && !MemoryPool::FastFilter::MayOwnAddressFast(extraVictim);
            const int staleFree = extraVictim ? Hooked_Storm_MemFree(extraVictim, "pp04b-stale", 1, 0) : 1;
            const int staleSize = extraVictim ? Hooked_Storm_MemGetSize(extraVictim, "pp04b-stale", 0) : 0;
            void* staleRealloc = extraVictim ? Hooked_Storm_MemReAlloc(0, 0, extraVictim, 256u, "pp04b-stale", 1, 0) : fakeSmallUser;
            const bool staleRejectedOk =
                extraReclaimed &&
                staleFree == 0 &&
                staleSize == -1 &&
                staleRealloc == nullptr &&
                g_pp04NativeFreeCalls.load(std::memory_order_relaxed) == freeCountBefore &&
                g_pp04NativeReallocCalls.load(std::memory_order_relaxed) == reallocCountBefore &&
                g_pp04NativeGetSizeCalls.load(std::memory_order_relaxed) == sizeCountBefore;

            // 3) Native large block counter-fix (userFlags & 0x08) triggers when gStormDllBase != 0,
            //    while native small block skips counter-fix completely.
            alignas(16) volatile LONG fakeTotalAllocated = 0x50000;
            gStormDllBase = reinterpret_cast<uintptr_t>(&fakeTotalAllocated);
            OFFSET_g_TotalAllocatedMemory = 0u;

            const int smallFreeWithBase = Hooked_Storm_MemFree(fakeSmallUser, "pp04b-small-base", 1, 0);
            const LONG afterSmallFree = fakeTotalAllocated;
            const int largeFreeWithBase = Hooked_Storm_MemFree(fakeLargeUser, "pp04b-large-base", 1, 0);
            const LONG afterLargeFree = fakeTotalAllocated;
            void* largeReallocWithBase = Hooked_Storm_MemReAlloc(
                0, 0, fakeLargeUser, 0x30000u, "pp04b-large-realloc", 1, 0);
            const LONG afterLargeRealloc = fakeTotalAllocated;

            gStormDllBase = savedStormBase;
            OFFSET_g_TotalAllocatedMemory = savedTotalOffset;
            g_origStormAlloc = savedAlloc;
            g_origStormFree = savedFree;
            g_origStormReAlloc = savedReAlloc;
            g_origStormGetSize = savedGetSize;

            const bool counterFixOk =
                smallFreeWithBase == 1 && afterSmallFree == 0x50000 &&
                largeFreeWithBase == 1 && afterLargeFree == 0x31000 &&
                largeReallocWithBase == fakeSmallUser && afterLargeRealloc == 0x12000;

            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
            pp04bOk = fastSmallOk && staleRejectedOk && counterFixOk;
        }
        MemoryPool::SetConfig(savedConfig);
        check(pp04bOk,
              "PP-04b LARGE_ONLY small-block fast path uses single-SEH native check, enforces MayOwnAddressFast -> IsRecentlyFreedPointer ordering, and preserves native large counter-fix");
    }

    // PP-04c (A-1): Single-SEH native fast path survives page-aligned guard-page pointers, PAGE_NOACCESS invalid pointers, and non-Storm heap/stack buffers under ASan
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 32u * 1024u * 1024u;
        smallConfig.extendGranularity = 1u * 1024u * 1024u;
        smallConfig.alignment = 16u;

        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        const size_t pageSz = sys.dwPageSize ? sys.dwPageSize : 4096u;
        auto* guarded = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, pageSz * 2u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        bool pp04cOk = false;
        if (guarded && MemoryPool::SetConfig(smallConfig) && StormHook::Initialize()) {
            DWORD oldProt = 0;
            const bool guardSet = VirtualProtect(guarded, pageSz, PAGE_NOACCESS, &oldProt) != FALSE;
            StormHook::SetRuntimeStatsEnabled(false);
            const auto savedFree = g_origStormFree;
            const auto savedReAlloc = g_origStormReAlloc;
            const uintptr_t savedStormBase = gStormDllBase;
            const uintptr_t savedTotalOffset = OFFSET_g_TotalAllocatedMemory;

            alignas(16) volatile LONG fakeTotalAllocated = 0x50000;
            alignas(16) unsigned char rawStackBuf[32]{};
            gStormDllBase = reinterpret_cast<uintptr_t>(&fakeTotalAllocated);
            OFFSET_g_TotalAllocatedMemory = 0u;
            g_pp04StubReallocReturn = rawStackBuf;
            g_origStormFree = &Pp04StubStormFree;
            g_origStormReAlloc = &Pp04StubStormReAlloc;

            if (guardSet) {
                // 1) Page-aligned pointer right after PAGE_NOACCESS guard page (ptr - 5 crosses into guard page)
                void* pageAlignedPtr = guarded + pageSz;
                const int pageFree = Hooked_Storm_MemFree(pageAlignedPtr, "pp04c-page", 1, 0);
                void* pageRealloc = Hooked_Storm_MemReAlloc(0, 0, pageAlignedPtr, 64u, "pp04c-page", 1, 0);

                // 2) Non-page-aligned invalid pointer inside PAGE_NOACCESS page
                void* noAccessPtr = guarded + 64u;
                const int invalidFree = Hooked_Storm_MemFree(noAccessPtr, "pp04c-noaccess", 1, 0);
                void* invalidRealloc = Hooked_Storm_MemReAlloc(0, 0, noAccessPtr, 64u, "pp04c-noaccess", 1, 0);

                // 3) Non-Storm heap buffer at offset 0 (ASan heap-buffer-underflow resistance)
                void* heapPtr = std::malloc(32u);
                const int heapFree = heapPtr ? Hooked_Storm_MemFree(heapPtr, "pp04c-heap", 1, 0) : -1;
                void* heapRealloc = heapPtr ? Hooked_Storm_MemReAlloc(0, 0, heapPtr, 64u, "pp04c-heap", 1, 0) : nullptr;
                std::free(heapPtr);

                // 4) Non-Storm stack buffer at offset 0 (ASan stack-buffer-underflow resistance)
                const int stackFree = Hooked_Storm_MemFree(rawStackBuf, "pp04c-stack", 1, 0);
                void* stackRealloc = Hooked_Storm_MemReAlloc(0, 0, rawStackBuf, 64u, "pp04c-stack", 1, 0);

                pp04cOk =
                    pageFree == 0 && pageRealloc == nullptr &&
                    invalidFree == 0 && invalidRealloc == nullptr &&
                    heapPtr != nullptr && (heapFree == 0 || heapFree == 1) &&
                    (heapRealloc == nullptr || heapRealloc == rawStackBuf) &&
                    (stackFree == 0 || stackFree == 1) &&
                    (stackRealloc == nullptr || stackRealloc == rawStackBuf) &&
                    fakeTotalAllocated == 0x50000;
            }

            gStormDllBase = savedStormBase;
            OFFSET_g_TotalAllocatedMemory = savedTotalOffset;
            g_origStormFree = savedFree;
            g_origStormReAlloc = savedReAlloc;
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
        }
        if (guarded) {
            VirtualFree(guarded, 0, MEM_RELEASE);
        }
        MemoryPool::SetConfig(savedConfig);
        check(pp04cOk,
              "PP-04c single-SEH native fast path handles page-aligned guard-page, PAGE_NOACCESS invalid, and non-Storm heap/stack pointers safely under ASan");
    }

    // PP-05: StormNativeSmallRepair bounded scan cap, FitAlreadyAvailable head promotion, O(1) higher-bin first-fit, and small-arena cycle detection
    {
        constexpr size_t kArenaBytes = 64u * 1024u;
        auto* arenaMem = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, kArenaBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        bool pp05Ok = false;
        if (arenaMem) {
            auto resetArena = [&](size_t usableSpan) {
                std::memset(arenaMem, 0, kArenaBytes);
                auto* a = reinterpret_cast<StormNativeSmallRepair::NativeArena*>(arenaMem);
                a->dataStart = arenaMem + 128u;
                a->bumpEnd = a->dataStart + usableSpan;
                a->reservedBytes = static_cast<uint32_t>(kArenaBytes);
                a->committedBytes = static_cast<uint32_t>(kArenaBytes);
                return a;
            };
            auto makeBlock = [](unsigned char* ptr, uint16_t totalBytes,
                                StormNativeSmallRepair::NativeFreeBlock* next) {
                auto* blk = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(ptr);
                blk->totalBytes = totalBytes;
                blk->alignmentPadding = 0u;
                blk->flags = 0x02u;
                blk->next = next;
                return blk;
            };

            // A) Head promotion on FitAlreadyAvailable (middle node, repeat idempotency, tail node)
            auto* arena = resetArena(kArenaBytes - 128u);
            auto* n3 = makeBlock(arena->dataStart + 192u, 32u, nullptr);
            auto* n2 = makeBlock(arena->dataStart + 128u, 48u, n3);
            auto* n1 = makeBlock(arena->dataStart + 64u, 32u, n2);
            auto* n0 = makeBlock(arena->dataStart + 0u, 32u, n1);
            arena->freeBins[1] = n0;

            const bool promoteMiddle =
                StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::FitAlreadyAvailable &&
                arena->freeBins[1] == n2 &&
                n2->next == n0 && n0->next == n1 && n1->next == n3 && n3->next == nullptr;
            // Repeating when fit is already at head must not create a self-loop.
            const bool repeatHeadSafe =
                StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::FitAlreadyAvailable &&
                arena->freeBins[1] == n2 &&
                n2->next == n0 && n0->next == n1 && n1->next == n3 && n3->next == nullptr;

            // Tail promotion: t0(32) -> t1(32) -> t2(56) -> nullptr
            arena = resetArena(kArenaBytes - 128u);
            auto* t2 = makeBlock(arena->dataStart + 128u, 56u, nullptr);
            auto* t1 = makeBlock(arena->dataStart + 64u, 32u, t2);
            auto* t0 = makeBlock(arena->dataStart + 0u, 32u, t1);
            arena->freeBins[1] = t0;
            const bool promoteTail =
                StormNativeSmallRepair::RepairFreeLists(arena, 48u) ==
                    StormNativeSmallRepair::RepairResult::FitAlreadyAvailable &&
                arena->freeBins[1] == t2 &&
                t2->next == t0 && t0->next == t1 && t1->next == nullptr;

            // B) Bounded scan cap: fitting block past kMaxTargetScanNodes falls back to higher bin (or NoFit),
            //    while fitting block at index kMaxTargetScanNodes - 1 IS found and promoted.
            arena = resetArena(kArenaBytes - 128u);
            constexpr size_t kCap = StormNativeSmallRepair::kMaxTargetScanNodes;
            constexpr size_t kChainCount = kCap + 6u;
            auto* farFit = makeBlock(arena->dataStart + kChainCount * 64u, 56u, nullptr);
            StormNativeSmallRepair::NativeFreeBlock* head = farFit;
            for (size_t i = kChainCount; i-- > 0;) {
                head = makeBlock(arena->dataStart + i * 64u, 32u, head);
            }
            auto* higherBlock = makeBlock(arena->dataStart + (kChainCount + 2u) * 64u, 64u, nullptr);
            arena->freeBins[1] = head;
            arena->freeBins[2] = higherBlock;
            const bool boundedStopsAndPromotesHigher =
                StormNativeSmallRepair::RepairFreeLists(arena, 48u) ==
                    StormNativeSmallRepair::RepairResult::PromotedHigherBin &&
                arena->freeBins[1] == higherBlock &&
                higherBlock->next == head &&
                arena->freeBins[2] == nullptr;

            // Same long chain with empty higher bins returns NoFit (not InvalidArena) without mutating head.
            arena->freeBins[1] = head;
            const bool boundedNoFitWhenHigherEmpty =
                StormNativeSmallRepair::RepairFreeLists(arena, 48u) ==
                    StormNativeSmallRepair::RepairResult::NoFit &&
                arena->freeBins[1] == head;

            // Fitting block at the exact last scanned slot (index kCap - 1) IS promoted to head.
            arena = resetArena(kArenaBytes - 128u);
            auto* edgeFit = makeBlock(arena->dataStart + (kCap - 1u) * 64u, 56u, nullptr);
            StormNativeSmallRepair::NativeFreeBlock* edgeHead = edgeFit;
            for (size_t i = kCap - 1u; i-- > 0;) {
                edgeHead = makeBlock(arena->dataStart + i * 64u, 32u, edgeHead);
            }
            arena->freeBins[1] = edgeHead;
            const bool withinCapPromotes =
                StormNativeSmallRepair::RepairFreeLists(arena, 48u) ==
                    StormNativeSmallRepair::RepairResult::FitAlreadyAvailable &&
                arena->freeBins[1] == edgeFit &&
                edgeFit->next == edgeHead;

            // C) Higher bin uses O(1) first-fit (picks head b0(512) rather than scanning to smaller b1(256)).
            arena = resetArena(kArenaBytes - 128u);
            auto* s0 = makeBlock(arena->dataStart + 0u, 32u, nullptr);
            auto* b1 = makeBlock(arena->dataStart + 1024u, 256u, nullptr);
            auto* b0 = makeBlock(arena->dataStart + 64u, 512u, b1);
            arena->freeBins[1] = s0;
            arena->freeBins[8] = b0;
            const bool higherFirstFit =
                StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::PromotedHigherBin &&
                arena->freeBins[1] == b0 &&
                b0->next == s0 &&
                arena->freeBins[8] == b1 &&
                b1->next == nullptr;

            // D) Small arena cycle detection still returns InvalidArena.
            arena = resetArena(64u);
            auto* c0 = makeBlock(arena->dataStart + 0u, 32u, nullptr);
            auto* c1 = makeBlock(arena->dataStart + 32u, 32u, c0);
            c0->next = c1;
            arena->freeBins[1] = c0;
            const bool cycleRejected =
                StormNativeSmallRepair::RepairFreeLists(arena, 40u) ==
                    StormNativeSmallRepair::RepairResult::InvalidArena;

            VirtualFree(arenaMem, 0, MEM_RELEASE);
            pp05Ok = promoteMiddle && repeatHeadSafe && promoteTail &&
                     boundedStopsAndPromotesHigher && boundedNoFitWhenHigherEmpty &&
                     withinCapPromotes && higherFirstFit && cycleRejected;
        }
        check(pp05Ok,
              "PP-05 StormNativeSmallRepair bounds target scan, promotes FitAlreadyAvailable to head without breaking list invariants, uses O(1) first-fit on higher bins, and rejects cycles");
    }

    // R-10a: Production TlsfWarmEmptyPoolLimit() == 1 prevents 16 MiB boundary VirtualAlloc/VirtualFree ping-pong,
    // caps warm empty regular pools at 1, releases 100% on TrimFreePages(), and reclaims warm pool before OOM/maxSize growth.
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config warmConfig = savedConfig;
        warmConfig.initialSize = 1u * 1024u * 1024u;
        warmConfig.maxSize = 6u * 1024u * 1024u;
        warmConfig.extendGranularity = 1u * 1024u * 1024u;
        warmConfig.alignment = 16u;

        bool r10aOk = false;
        if (MemoryPool::SetConfig(warmConfig) && MemoryPool::Initialize()) {
            constexpr size_t kChunk = 768u * 1024u;
            void* pMain = MemoryPool::Allocate(kChunk);
            void* pExtra1 = MemoryPool::Allocate(kChunk);
            const auto statsAfterGrow1 = MemoryPool::GetExtendedStats();
            const size_t poolsAfterGrow1 = MemoryPool::Internal::GetPoolCount();

            if (pExtra1) {
                MemoryPool::Free(pExtra1);
            }
            const auto statsAfterFree1 = MemoryPool::GetExtendedStats();
            const size_t poolsAfterFree1 = MemoryPool::Internal::GetPoolCount();
            const bool warmRetained =
                pMain != nullptr && pExtra1 != nullptr &&
                poolsAfterGrow1 == 2u && statsAfterGrow1.extendCount == 1u &&
                poolsAfterFree1 == 2u && statsAfterFree1.trimCount == 0u &&
                statsAfterFree1.reservedBytes == 2u * 1024u * 1024u;

            // Repeated boundary alloc/free must reuse the warm pool with zero extra VirtualAlloc/VirtualFree.
            bool noPingPong = warmRetained;
            for (int iter = 0; iter < 16 && noPingPong; ++iter) {
                void* p = MemoryPool::Allocate(kChunk);
                if (!p) {
                    noPingPong = false;
                    break;
                }
                MemoryPool::Free(p);
            }
            const auto statsAfterBounce = MemoryPool::GetExtendedStats();
            noPingPong = noPingPong &&
                statsAfterBounce.extendCount == 1u &&
                statsAfterBounce.trimCount == 0u &&
                MemoryPool::Internal::GetPoolCount() == 2u;

            // Growing a second regular extra pool and freeing both caps empty warm pools at 1.
            void* pA = MemoryPool::Allocate(kChunk);
            void* pB = MemoryPool::Allocate(kChunk);
            const size_t poolsWithTwoExtras = MemoryPool::Internal::GetPoolCount();
            if (pA) MemoryPool::Free(pA);
            if (pB) MemoryPool::Free(pB);
            const auto statsAfterSecondFree = MemoryPool::GetExtendedStats();
            const bool capAtOneWarm =
                pA != nullptr && pB != nullptr &&
                poolsWithTwoExtras == 3u &&
                MemoryPool::Internal::GetPoolCount() == 2u &&
                statsAfterSecondFree.trimCount == 1u &&
                statsAfterSecondFree.reservedBytes == 2u * 1024u * 1024u;

            // Explicit TrimFreePages() must release 100% of empty extra pools (including the warm pool).
            MemoryPool::TrimFreePages();
            const auto statsAfterTrim = MemoryPool::GetExtendedStats();
            const bool trimReleasedAll =
                MemoryPool::Internal::GetPoolCount() == 1u &&
                statsAfterTrim.reservedBytes == warmConfig.initialSize &&
                statsAfterTrim.trimCount >= 2u;

            // OOM/maxSize budget enforcement: a warm empty 1 MiB pool must be reclaimed before growing a 4.5 MiB pool
            // inside maxSize == 6 MiB (1 MiB main + 1 MiB warm + 4.5 MiB would exceed 6 MiB without reclaiming warm first).
            void* pWarmSeed = MemoryPool::Allocate(kChunk);
            if (pWarmSeed) MemoryPool::Free(pWarmSeed);
            const bool warmSeeded = MemoryPool::Internal::GetPoolCount() == 2u;
            if (pMain) {
                MemoryPool::Free(pMain);
                pMain = nullptr;
            }
            void* pBig = MemoryPool::Allocate(4500u * 1024u);
            const auto statsDuringBig = MemoryPool::GetExtendedStats();
            const bool oomReclaimedWarmOk =
                warmSeeded && pBig != nullptr &&
                statsDuringBig.reservedBytes <= warmConfig.maxSize &&
                statsDuringBig.peakReservedBytes <= warmConfig.maxSize;
            if (pBig) {
                MemoryPool::Free(pBig);
            }
            MemoryPool::TrimFreePages();
            const auto statsFinal = MemoryPool::GetExtendedStats();
            const bool finalClean =
                MemoryPool::Internal::GetPoolCount() == 1u &&
                statsFinal.reservedBytes == warmConfig.initialSize &&
                MemoryPool::GetRequestedLiveBytes() == 0u &&
                MemoryPool::Internal::ValidatePool();

            r10aOk = warmRetained && noPingPong && capAtOneWarm &&
                     trimReleasedAll && oomReclaimedWarmOk && finalClean;
            MemoryPool::Shutdown();
        }
        MemoryPool::SetConfig(savedConfig);
        check(r10aOk,
              "R-10a TlsfWarmEmptyPoolLimit retains 1 warm regular pool to stop boundary ping-pong, releases 100% on TrimFreePages, and reclaims warm pool under maxSize pressure");
    }

    // R-10b: Verified Storm debug/protect flag pointers enable no-SEH native small-block tail-call when (ptr & 0xFFFFu) != 0x10u,
    // while preserving 0x10u native large-block counter correction and falling back to SEH when debug/protect != 0 or unresolved.
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 32u * 1024u * 1024u;
        smallConfig.extendGranularity = 256u * 1024u;
        smallConfig.alignment = 16u;

        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        const size_t pageSz = sys.dwPageSize ? sys.dwPageSize : 4096u;
        auto* guarded = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, pageSz * 2u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        auto* base64k = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, pageSz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        bool r10bOk = false;
        if (guarded && base64k && MemoryPool::SetConfig(smallConfig) && StormHook::Initialize()) {
            DWORD oldProt = 0;
            const bool guardSet = VirtualProtect(guarded, pageSz, PAGE_NOACCESS, &oldProt) != FALSE;
            StormHook::SetRuntimeStatsEnabled(false);

            const auto savedFree = g_origStormFree;
            const auto savedReAlloc = g_origStormReAlloc;
            const uintptr_t savedStormBase = gStormDllBase;
            const uintptr_t savedTotalOffset = OFFSET_g_TotalAllocatedMemory;

            alignas(16) volatile LONG fakeTotalAllocated = 0xA0000;
            alignas(4) uint8_t fakeStormHdr[8]{};
            *reinterpret_cast<uint16_t*>(fakeStormHdr) = 0x1000u;
            fakeStormHdr[3] = 0x04u;

            // Prepare 0x10-aligned native large block (VirtualAlloc + 0x10) and non-0x10 native large block (0x40).
            unsigned char* nativeLarge0x10 = base64k + 0x10u;
            *reinterpret_cast<uint32_t*>(nativeLarge0x10 - 16) = 0x20000u;
            *reinterpret_cast<uint16_t**>(nativeLarge0x10 - 12) = reinterpret_cast<uint16_t*>(fakeStormHdr);
            *(nativeLarge0x10 - 5) = 0x08u;

            unsigned char* nativeLargeNon0x10 = base64k + 0x40u;
            *reinterpret_cast<uint32_t*>(nativeLargeNon0x10 - 16) = 0x20000u;
            *reinterpret_cast<uint16_t**>(nativeLargeNon0x10 - 12) = reinterpret_cast<uint16_t*>(fakeStormHdr);
            *(nativeLargeNon0x10 - 5) = 0x08u;

            void* const stubReallocResult = base64k + 0x80u;
            // Guard-page oracle: ptr - 5 is in PAGE_NOACCESS; SEH path faults & returns 0/nullptr without calling stub,
            // whereas no-SEH bypass skips *(ptr - 5) and tail-calls the stub directly returning 1 / stubReallocResult.
            void* const pageAlignedOracle = guarded + pageSz;
            const bool alignmentPreconditions =
                ((reinterpret_cast<uintptr_t>(nativeLarge0x10) & 0xFFFFu) == 0x10u) &&
                ((reinterpret_cast<uintptr_t>(nativeLargeNon0x10) & 0xFFFFu) != 0x10u) &&
                ((reinterpret_cast<uintptr_t>(pageAlignedOracle) & 0xFFFFu) != 0x10u);

            gStormDllBase = reinterpret_cast<uintptr_t>(&fakeTotalAllocated);
            OFFSET_g_TotalAllocatedMemory = 0u;
            g_pp04StubReallocReturn = stubReallocResult;
            g_origStormFree = &Pp04StubStormFree;
            g_origStormReAlloc = &Pp04StubStormReAlloc;

            volatile uint32_t mockDebug = 0u;
            volatile uint32_t mockProtect = 0u;
            StormHook::ConfigureNativeMemoryFlags(&mockDebug, &mockProtect);

            if (guardSet && alignmentPreconditions) {
                // 1) debug==0 && protect==0: non-0x10 oracle takes no-SEH tail-call; 0x10 large block still corrects counter.
                const int freeBefore1 = g_pp04NativeFreeCalls.load(std::memory_order_relaxed);
                const int reallocBefore1 = g_pp04NativeReallocCalls.load(std::memory_order_relaxed);
                const int oracleFreeBypass = Hooked_Storm_MemFree(pageAlignedOracle, "r10b-bypass", 1, 0);
                void* oracleReallocBypass = Hooked_Storm_MemReAlloc(0, 0, pageAlignedOracle, 64u, "r10b-bypass", 1, 0);
                const LONG totalAfterBypass = fakeTotalAllocated;

                const int large0x10Free = Hooked_Storm_MemFree(nativeLarge0x10, "r10b-large-free", 1, 0);
                const LONG totalAfterLargeFree = fakeTotalAllocated;
                void* large0x10Realloc = Hooked_Storm_MemReAlloc(0, 0, nativeLarge0x10, 0x30000u, "r10b-large-realloc", 1, 0);
                const LONG totalAfterLargeRealloc = fakeTotalAllocated;
                void* large0x10NoMove = Hooked_Storm_MemReAlloc(0, 0, nativeLarge0x10, 0x30000u, "r10b-nomove", 1, StormApi::kFlagNoMove);
                const LONG totalAfterNoMove = fakeTotalAllocated;

                const bool bypassAnd0x10Ok =
                    oracleFreeBypass == 1 &&
                    oracleReallocBypass == stubReallocResult &&
                    g_pp04NativeFreeCalls.load(std::memory_order_relaxed) == freeBefore1 + 2 &&
                    g_pp04NativeReallocCalls.load(std::memory_order_relaxed) == reallocBefore1 + 3 &&
                    totalAfterBypass == 0xA0000 &&
                    large0x10Free == 1 && totalAfterLargeFree == 0x81000 &&
                    large0x10Realloc == stubReallocResult && totalAfterLargeRealloc == 0x62000 &&
                    large0x10NoMove == stubReallocResult && totalAfterNoMove == 0x62000;

                // 2) debug != 0: disables no-SEH bypass so oracle faults into SEH and non-0x10 large block still corrects counter.
                mockDebug = 1u;
                mockProtect = 0u;
                const int freeBefore2 = g_pp04NativeFreeCalls.load(std::memory_order_relaxed);
                const int oracleFreeDebug = Hooked_Storm_MemFree(pageAlignedOracle, "r10b-debug", 1, 0);
                void* oracleReallocDebug = Hooked_Storm_MemReAlloc(0, 0, pageAlignedOracle, 64u, "r10b-debug", 1, 0);
                const int largeNon0x10Debug = Hooked_Storm_MemFree(nativeLargeNon0x10, "r10b-debug-large", 1, 0);
                const bool debugFallbackOk =
                    oracleFreeDebug == 0 &&
                    oracleReallocDebug == nullptr &&
                    largeNon0x10Debug == 1 &&
                    g_pp04NativeFreeCalls.load(std::memory_order_relaxed) == freeBefore2 + 1 &&
                    fakeTotalAllocated == 0x43000;

                // 3) protect != 0: disables no-SEH bypass for both Free and ReAlloc.
                mockDebug = 0u;
                mockProtect = 1u;
                const int oracleFreeProtect = Hooked_Storm_MemFree(pageAlignedOracle, "r10b-protect", 1, 0);
                void* oracleReallocProtect = Hooked_Storm_MemReAlloc(0, 0, pageAlignedOracle, 64u, "r10b-protect", 1, 0);
                void* largeNon0x10Protect = Hooked_Storm_MemReAlloc(0, 0, nativeLargeNon0x10, 0x30000u, "r10b-protect-large", 1, 0);
                const bool protectFallbackOk =
                    oracleFreeProtect == 0 &&
                    oracleReallocProtect == nullptr &&
                    largeNon0x10Protect == stubReallocResult &&
                    fakeTotalAllocated == 0x24000;

                // 3b) P2 #4 monotonic latch: flipping mockDebug & mockProtect back to 0 must keep the bypass
                //     permanently disabled so previously allocated non-0x10 native large blocks still fix counters.
                mockDebug = 0u;
                mockProtect = 0u;
                const int oracleFreeLatched = Hooked_Storm_MemFree(pageAlignedOracle, "r10b-latched", 1, 0);
                void* oracleReallocLatched = Hooked_Storm_MemReAlloc(0, 0, pageAlignedOracle, 64u, "r10b-latched", 1, 0);
                const LONG totalBeforeLatchedLarge = fakeTotalAllocated;
                const int largeNon0x10Latched = Hooked_Storm_MemFree(nativeLargeNon0x10, "r10b-latched-large", 1, 0);
                const bool monotonicLatchOk =
                    oracleFreeLatched == 0 &&
                    oracleReallocLatched == nullptr &&
                    largeNon0x10Latched == 1 &&
                    fakeTotalAllocated == totalBeforeLatchedLarge - 0x1F000;
                fakeTotalAllocated = 0x24000;

                // 4) Unresolved / partial null flags: disables no-SEH bypass even when mockDebug==0 && mockProtect==0.
                mockDebug = 0u;
                mockProtect = 0u;
                StormHook::ConfigureNativeMemoryFlags(&mockDebug, nullptr);
                const int oraclePartialNull = Hooked_Storm_MemFree(pageAlignedOracle, "r10b-partial", 1, 0);
                StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
                const int oracleUnresolved = Hooked_Storm_MemFree(pageAlignedOracle, "r10b-null", 1, 0);
                const int largeUnresolved = Hooked_Storm_MemFree(nativeLargeNon0x10, "r10b-null-large", 1, 0);
                const bool unresolvedFallbackOk =
                    oraclePartialNull == 0 &&
                    oracleUnresolved == 0 &&
                    largeUnresolved == 1 &&
                    fakeTotalAllocated == 0x05000;

                r10bOk = bypassAnd0x10Ok && debugFallbackOk && protectFallbackOk &&
                         monotonicLatchOk && unresolvedFallbackOk;
            }

            StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
            gStormDllBase = savedStormBase;
            OFFSET_g_TotalAllocatedMemory = savedTotalOffset;
            g_origStormFree = savedFree;
            g_origStormReAlloc = savedReAlloc;
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
        }
        if (base64k) VirtualFree(base64k, 0, MEM_RELEASE);
        if (guarded) VirtualFree(guarded, 0, MEM_RELEASE);
        MemoryPool::SetConfig(savedConfig);
        check(r10bOk,
              "R-10b verified debug/protect flags bypass SEH on (ptr & 0xFFFFu) != 0x10u native small blocks while preserving 0x10u counter correction and non-zero/unresolved SEH fallback");
    }

    // R-10c: Single-lock large-block Free and in-place ReAlloc via explicit BackendRoute::Tlsf and lock-free Automatic candidate routing.
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 2u * 1024u * 1024u;
        smallConfig.maxSize = 16u * 1024u * 1024u;
        smallConfig.extendGranularity = 1u * 1024u * 1024u;
        smallConfig.alignment = 16u;

        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        const size_t pageSz = sys.dwPageSize ? sys.dwPageSize : 4096u;
        void* noAccessForeign = VirtualAlloc(nullptr, pageSz, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
        bool r10cOk = false;
        if (noAccessForeign && MemoryPool::SetConfig(smallConfig) && StormHook::Initialize()) {
            constexpr size_t kRawBytes = 128u * 1024u;
            bool routesOk = true;
            const MemoryPool::BackendRoute routes[] = {
                MemoryPool::BackendRoute::Automatic,
                MemoryPool::BackendRoute::Tlsf
            };
            for (MemoryPool::BackendRoute route : routes) {
                void* raw = MemoryPool::AllocateAlignedKnownSize(kRawBytes, 16u);
                if (!raw) {
                    routesOk = false;
                    break;
                }
                std::memset(raw, 0x6B, kRawBytes);
                void* interior = static_cast<unsigned char*>(raw) + 64u;
                void* foreign = static_cast<unsigned char*>(noAccessForeign) + 64u;

                size_t dummyUsable = 0;
                const bool rejectForeign = !MemoryPool::FreeRoutedConditional(
                    foreign, kRawBytes, route, nullptr, nullptr, &dummyUsable);
                const bool rejectInterior = !MemoryPool::FreeRoutedConditional(
                    interior, kRawBytes, route, nullptr, nullptr, &dummyUsable);
                const bool rejectForeignInPlace =
                    MemoryPool::ReallocateInPlaceRouted(
                        foreign, kRawBytes, kRawBytes / 2u, kRawBytes / 2u, route) ==
                    MemoryPool::InPlaceReallocateStatus::NotOwned;
                const bool rejectInteriorInPlace =
                    MemoryPool::ReallocateInPlaceRouted(
                        interior, kRawBytes, kRawBytes / 2u, kRawBytes / 2u, route) ==
                    MemoryPool::InPlaceReallocateStatus::NotOwned;

                size_t shrunkUsable = 0;
                const bool inPlaceShrink =
                    MemoryPool::ReallocateInPlaceRouted(
                        raw, kRawBytes, 64u * 1024u, 64u * 1024u, route, &shrunkUsable) ==
                    MemoryPool::InPlaceReallocateStatus::Succeeded &&
                    shrunkUsable >= 64u * 1024u;

                int validatorCalls = 0;
                auto validator = [](void*, size_t usable, void* ctx) noexcept -> bool {
                    ++(*static_cast<int*>(ctx));
                    return usable >= 64u * 1024u;
                };
                size_t freedUsable = 0;
                const bool freedValid = MemoryPool::FreeRoutedConditional(
                    raw, 64u * 1024u, route, validator, &validatorCalls, &freedUsable);
                const bool rejectDoubleFree = !MemoryPool::FreeRoutedConditional(
                    raw, 64u * 1024u, route, nullptr, nullptr, &dummyUsable);

                if (!rejectForeign || !rejectInterior || !rejectForeignInPlace ||
                    !rejectInteriorInPlace || !inPlaceShrink || !freedValid ||
                    validatorCalls != 1 || freedUsable < 64u * 1024u || !rejectDoubleFree) {
                    routesOk = false;
                    break;
                }
            }

            // End-to-end Hooked_Storm_MemAlloc -> NoMove ReAlloc -> Free exercises kManagedHookRoute (BackendRoute::Tlsf).
            void* managed = Hooked_Storm_MemAlloc(0, 0, 128u * 1024u, "r10c", 1, 0);
            void* managedShrunk = managed
                ? Hooked_Storm_MemReAlloc(0, 0, managed, 64u * 1024u, "r10c", 1, StormApi::kFlagNoMove)
                : nullptr;
            const int managedFreed = managedShrunk
                ? Hooked_Storm_MemFree(managedShrunk, "r10c", 1, 0)
                : 0;
            const bool hookRoundtripOk =
                managed != nullptr &&
                managedShrunk == managed &&
                managedFreed == 1 &&
                StormHook::GetManagedBlockCount() == 0u &&
                StormHook::GetTotalManagedSize() == 0u &&
                MemoryPool::GetRequestedLiveBytes() == 0u &&
                MemoryPool::Internal::ValidatePool();

            r10cOk = routesOk && hookRoundtripOk;
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
        }
        if (noAccessForeign) VirtualFree(noAccessForeign, 0, MEM_RELEASE);
        MemoryPool::SetConfig(savedConfig);
        check(r10cOk,
              "R-10c single-lock large-block Free and in-place ReAlloc route cleanly via Tlsf and lock-free Automatic candidate filter while rejecting interior, double-free, and PAGE_NOACCESS pointers");
    }

    // P1 #9: Native Storm alloc/realloc clears recently-freed pointer tracking (StormHook & StormTakeover)
    // so OS VA reuse of a released ExtraPool segment never rejects a live native allocation.
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 1u * 1024u * 1024u;
        smallConfig.maxSize = 8u * 1024u * 1024u;
        smallConfig.extendGranularity = 256u * 1024u;
        smallConfig.alignment = 16u;

        bool stormHookReuseOk = false;
        if (MemoryPool::SetConfig(smallConfig) && StormHook::Initialize()) {
            // In StormBreakerIntegrated (STORMBREAKER_LARGE_ONLY=1), SetRuntimeStatsEnabled(false)
            // enables MinimalLargeHookPathEnabled() and SetRuntimeStatsEnabled(true) exercises the full path.
            StormHook::SetRuntimeStatsEnabled(false);

            const auto savedAlloc = g_origStormAlloc;
            const auto savedFree = g_origStormFree;
            const auto savedReAlloc = g_origStormReAlloc;
            const auto savedGetSize = g_origStormGetSize;
            const uintptr_t savedStormBase = gStormDllBase;
            gStormDllBase = 0;

            // Exceed smallConfig.initialSize (1 MiB) so pExtra/pExtra2 are guaranteed to land in
            // dedicated ExtraPools under both single-shard (1 MiB main) and 4-shard (256 KiB/shard) TLSF.
            void* pMain = Hooked_Storm_MemAlloc(0, 0, 128u * 1024u, "p1_9_main", 1, 0);
            void* pExtra = Hooked_Storm_MemAlloc(0, 0, 1200u * 1024u, "p1_9_extra", 1, 0);
            void* pExtra2 = Hooked_Storm_MemAlloc(0, 0, 1200u * 1024u, "p1_9_extra2", 1, 0);
            void* const reusedAddr = pExtra;
            void* const reusedAddr2 = pExtra2;
            const bool freedExtra = (pExtra && Hooked_Storm_MemFree(pExtra, "p1_9_free", 1, 0) == 1) &&
                                    (pExtra2 && Hooked_Storm_MemFree(pExtra2, "p1_9_free2", 1, 0) == 1);
            MemoryPool::TrimFreePages();
            const bool unmappedAfterTrim =
                reusedAddr != nullptr && reusedAddr2 != nullptr &&
                !MemoryPool::FastFilter::MayOwnAddressFast(reusedAddr) &&
                !MemoryPool::FastFilter::MayOwnAddressFast(reusedAddr2);

            g_origStormAlloc = &Pp04StubStormAlloc;
            g_origStormFree = &Pp04StubStormFree;
            g_origStormReAlloc = &Pp04StubStormReAlloc;
            g_origStormGetSize = &Pp04StubStormGetSize;

            // Before native reuse, both released ExtraPool addresses MUST be rejected (NP-02).
            const bool rejectedBeforeReuse =
                unmappedAfterTrim &&
                Hooked_Storm_MemGetSize(reusedAddr, "p1_9_pre", 1) == -1 &&
                Hooked_Storm_MemFree(reusedAddr, "p1_9_pre", 1, 0) == 0 &&
                Hooked_Storm_MemGetSize(reusedAddr2, "p1_9_pre2", 1) == -1 &&
                Hooked_Storm_MemFree(reusedAddr2, "p1_9_pre2", 1, 0) == 0;

            // Re-map released 64 KiB regions to simulate OS VA reuse by native Storm cleanly under ASan.
            void* const reusePage1 = reusedAddr
                ? reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(reusedAddr) & ~static_cast<uintptr_t>(0xFFFFu))
                : nullptr;
            void* const reusePage2 = reusedAddr2
                ? reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(reusedAddr2) & ~static_cast<uintptr_t>(0xFFFFu))
                : nullptr;
            void* remapped1 = (unmappedAfterTrim && reusePage1)
                ? VirtualAlloc(reusePage1, 64u * 1024u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)
                : nullptr;
            void* remapped2 = (unmappedAfterTrim && reusePage2 && reusePage2 != reusePage1)
                ? VirtualAlloc(reusePage2, 64u * 1024u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)
                : nullptr;

            // Simulate native Storm returning reusedAddr via SMemAlloc -> clears g_recentlyFreedPointers!
            g_pp04StubAllocReturn = reusedAddr;
            g_pp04StubReallocReturn = reusedAddr;
            void* nativeAllocPtr = Hooked_Storm_MemAlloc(0, 0, 64u, "p1_9_native_alloc", 1, 0);
            const int sizeAfterAlloc = Hooked_Storm_MemGetSize(nativeAllocPtr, "p1_9_size", 1);
            void* reallocAfterAlloc = Hooked_Storm_MemReAlloc(0, 0, nativeAllocPtr, 128u, "p1_9_realloc", 1, 0);
            const int freeAfterAlloc = Hooked_Storm_MemFree(nativeAllocPtr, "p1_9_free_native", 1, 0);

            // Simulate native Storm returning reusedAddr2 via SMemReAlloc(nullptr, smallSize) on the full
            // stats-enabled path -> clears g_recentlyFreedPointers on the cold fallback path too!
            StormHook::SetRuntimeStatsEnabled(true);
            g_pp04StubReallocReturn = reusedAddr2;
            void* nativeReallocPtr = Hooked_Storm_MemReAlloc(0, 0, nullptr, 64u, "p1_9_native_realloc", 1, 0);
            const int sizeAfterRealloc = Hooked_Storm_MemGetSize(nativeReallocPtr, "p1_9_size2", 1);
            const int freeAfterRealloc = Hooked_Storm_MemFree(nativeReallocPtr, "p1_9_free_native2", 1, 0);
            StormHook::SetRuntimeStatsEnabled(false);

            if (remapped2) VirtualFree(remapped2, 0, MEM_RELEASE);
            if (remapped1) VirtualFree(remapped1, 0, MEM_RELEASE);
            if (pMain) Hooked_Storm_MemFree(pMain, "p1_9_main_free", 1, 0);

            stormHookReuseOk =
                pMain != nullptr && freedExtra && rejectedBeforeReuse &&
                nativeAllocPtr == reusedAddr && sizeAfterAlloc == 1234 &&
                reallocAfterAlloc == reusedAddr && freeAfterAlloc == 1 &&
                nativeReallocPtr == reusedAddr2 && sizeAfterRealloc == 1234 &&
                freeAfterRealloc == 1;
            if (!stormHookReuseOk) {
                std::cout << "  [P1#9 StormHook diag] pMain=" << (pMain != nullptr)
                          << " freedExtra=" << freedExtra
                          << " unmapped=" << unmappedAfterTrim
                          << " rejPre=" << rejectedBeforeReuse
                          << " allocMatch=" << (nativeAllocPtr == reusedAddr)
                          << " sz1=" << sizeAfterAlloc
                          << " reallocMatch=" << (reallocAfterAlloc == reusedAddr)
                          << " free1=" << freeAfterAlloc
                          << " realloc2Match=" << (nativeReallocPtr == reusedAddr2)
                          << " sz2=" << sizeAfterRealloc
                          << " free2=" << freeAfterRealloc << '\n';
            }

            gStormDllBase = savedStormBase;
            g_origStormAlloc = savedAlloc;
            g_origStormFree = savedFree;
            g_origStormReAlloc = savedReAlloc;
            g_origStormGetSize = savedGetSize;
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
        }

        bool takeoverReuseOk = false;
        if (MemoryPool::SetConfig(smallConfig) && MemoryPool::Initialize() && StormTakeover::Initialize()) {
            constexpr uint32_t kReuseHeap = 0x80003001u;
            StormTakeover::Testing::RegisterManagedHeap(kReuseHeap, true, "p1_9_tk_heap", 1);
            StormTakeover::Testing::SetTakeoverMode(StormTakeover::TakeoverMode::Large, StormApi::kNativeLargeThreshold);

            struct TakeoverReuseStub {
                static void* __fastcall Alloc(int, int, uint32_t, const char*, int32_t, uint32_t) {
                    return g_pp04StubAllocReturn;
                }
                static void* __fastcall ReAlloc(int, int, void*, uint32_t, const char*, int32_t, uint32_t) {
                    return g_pp04StubAllocReturn;
                }
                static int __stdcall GetSize(const void*, const char*, int32_t) {
                    return 2345;
                }
                static int __stdcall Free(void*, const char*, int32_t, uint32_t) {
                    return 1;
                }
            };
            StormApi::ResolvedApi mockApi{};
            mockApi.alloc = &TakeoverReuseStub::Alloc;
            mockApi.reAlloc = &TakeoverReuseStub::ReAlloc;
            mockApi.getSize = &TakeoverReuseStub::GetSize;
            mockApi.free = &TakeoverReuseStub::Free;
            StormTakeover::Testing::SetNativeApi(&mockApi);

            // Exceed smallConfig.initialSize (1 MiB) so pExtra is guaranteed to land in a dedicated ExtraPool.
            void* pMain = HookedFull_SMemHeapAlloc(kReuseHeap, 0, 128u * 1024u);
            void* pExtra = HookedFull_SMemHeapAlloc(kReuseHeap, 0, 1200u * 1024u);
            void* const reusedAddr = pExtra;
            const bool freedExtra = pExtra && HookedFull_SMemHeapFree(kReuseHeap, 0, pExtra) == 1;
            MemoryPool::TrimFreePages();

            const bool rejectedBefore =
                reusedAddr != nullptr &&
                !MemoryPool::FastFilter::MayOwnAddressFast(reusedAddr) &&
                StormTakeover::QueryPointer(reusedAddr, nullptr, nullptr) ==
                    StormTakeover::BlockQueryResult::Rejected;

            // Re-map the released 64 KiB VA region to simulate OS VA reuse by native Storm
            // cleanly without triggering an unmapped access violation under ASan.
            void* const reusePageBase = (rejectedBefore && reusedAddr)
                ? reinterpret_cast<void*>(
                    reinterpret_cast<uintptr_t>(reusedAddr) & ~static_cast<uintptr_t>(0xFFFFu))
                : nullptr;
            void* remappedNative = reusePageBase
                ? VirtualAlloc(reusePageBase, 64u * 1024u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)
                : nullptr;

            g_pp04StubAllocReturn = reusedAddr;
            void* nativeAlloc = HookedFull_SMemAlloc(0, 0, 64u, "p1_9_tk", 1, 0);
            const bool clearedToNative =
                nativeAlloc == reusedAddr &&
                StormTakeover::QueryPointer(reusedAddr, nullptr, nullptr) ==
                    StormTakeover::BlockQueryResult::Native;
            const int tkSize = HookedFull_SMemGetSize(reusedAddr, "p1_9_tk", 1);
            const int tkFree = remappedNative
                ? HookedFull_SMemFree(reusedAddr, "p1_9_tk", 1, 0)
                : 1;
            g_pp04StubAllocReturn = nullptr;
            if (remappedNative) {
                VirtualFree(remappedNative, 0, MEM_RELEASE);
            }

            if (pMain) HookedFull_SMemHeapFree(kReuseHeap, 0, pMain);
            StormTakeover::Testing::SetNativeApi(nullptr);
            takeoverReuseOk = pMain != nullptr && freedExtra && rejectedBefore &&
                              clearedToNative && tkSize == 2345 && tkFree == 1;
            if (!takeoverReuseOk) {
                std::cout << "  [P1#9 Takeover diag] pMain=" << (pMain != nullptr)
                          << " freedExtra=" << freedExtra
                          << " rejPre=" << rejectedBefore
                          << " cleared=" << clearedToNative
                          << " tkSize=" << tkSize
                          << " tkFree=" << tkFree << '\n';
            }
            StormTakeover::Shutdown();
            MemoryPool::Shutdown();
        }
        MemoryPool::SetConfig(savedConfig);
        check(stormHookReuseOk && takeoverReuseOk,
              "P1 #9 native Storm SMemAlloc/SMemReAlloc clears g_recentlyFreedPointers so OS VA reuse of freed ExtraPool blocks is never rejected");
    }

    // P1 #10: Concurrent lock-free QueryManagedBlock/SMemGetSize vs single-lock CommitManagedHookInPlace (kFlagNoMove)
    // must never observe a torn (requestedSize, sizeCookie) pair or falsely reject a live block.
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();
        MemoryPool::Config smallConfig = savedConfig;
        smallConfig.initialSize = 2u * 1024u * 1024u;
        smallConfig.maxSize = 16u * 1024u * 1024u;
        smallConfig.extendGranularity = 1u * 1024u * 1024u;
        smallConfig.alignment = 16u;

        bool tornRaceOk = false;
        if (MemoryPool::SetConfig(smallConfig) && StormHook::Initialize()) {
            StormHook::SetRuntimeStatsEnabled(true);
            constexpr size_t kSizeA = 64u * 1024u;
            constexpr size_t kSizeB = 128u * 1024u;
            void* block = Hooked_Storm_MemAlloc(0, 0, kSizeB, "p1_10_torn", 1, 0);
            if (block) {
                std::atomic<bool> stopReader{false};
                std::atomic<bool> readerSawError{false};
                std::atomic<uint64_t> readerProbes{0};
                std::thread reader([&]() {
                    while (!stopReader.load(std::memory_order_acquire)) {
                        if (!StormHook::IsOurBlock(block)) {
                            readerSawError.store(true, std::memory_order_release);
                            break;
                        }
                        const int sz = Hooked_Storm_MemGetSize(block, "p1_10_probe", 1);
                        if (sz != static_cast<int>(kSizeA) && sz != static_cast<int>(kSizeB)) {
                            readerSawError.store(true, std::memory_order_release);
                            break;
                        }
                        readerProbes.fetch_add(1, std::memory_order_relaxed);
                    }
                });

                bool writerOk = true;
                for (int i = 0; i < 4000 && writerOk; ++i) {
                    const size_t targetSize = (i % 2 == 0) ? kSizeA : kSizeB;
                    void* resized = Hooked_Storm_MemReAlloc(
                        0, 0, block, targetSize, "p1_10_inplace", 1, StormApi::kFlagNoMove);
                    if (resized != block) {
                        writerOk = false;
                    }
                }
                stopReader.store(true, std::memory_order_release);
                reader.join();

                const uint64_t hookFailures = StormHook::GetRuntimeStats().failures;
                const int freed = Hooked_Storm_MemFree(block, "p1_10_free", 1, 0);
                tornRaceOk = writerOk &&
                             !readerSawError.load(std::memory_order_acquire) &&
                             readerProbes.load(std::memory_order_relaxed) > 0 &&
                             hookFailures == 0 &&
                             freed == 1 &&
                             StormHook::GetManagedBlockCount() == 0 &&
                             MemoryPool::Internal::ValidatePool();
            }
            StormHook::SetRuntimeStatsEnabled(false);
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
        }
        MemoryPool::SetConfig(savedConfig);
        check(tornRaceOk,
              "P1 #10 atomic 64-bit StormAllocHeader::sizeAndCookie eliminates torn-read rejection during concurrent SMemGetSize vs kFlagNoMove SMemReAlloc");
    }

    // P1 #11 & P2 #3: Extend() and 4-shard cross-shard growth reclaim warm empty pools before failing,
    // IsWarmPoolEligible aligns to 1 * extendGranularity (16 MiB default), and over-cap evicts largest empty pool first.
    {
        MemoryPool::Shutdown();
        const MemoryPool::Config savedConfig = MemoryPool::GetConfig();

        // 1) Single-shard ExtendPool reclaims warm empty pool under maxSize budget,
        //    oversized (> 1 * extendGranularity) empty pool is released immediately,
        //    and over-cap eviction removes the LARGEST eligible empty pool first.
        MemoryPool::Config singleCfg = savedConfig;
        singleCfg.initialSize = 1u * 1024u * 1024u;
        singleCfg.maxSize = 3u * 1024u * 1024u;
        singleCfg.extendGranularity = 1u * 1024u * 1024u;
        singleCfg.alignment = 16u;

        bool singleExtendReclaimOk = false;
        if (MemoryPool::SetConfig(singleCfg) && MemoryPool::Initialize()) {
            void* pMain = MemoryPool::Allocate(768u * 1024u);
            void* pExtra = MemoryPool::Allocate(768u * 1024u);
            if (pExtra) MemoryPool::Free(pExtra);
            const bool warmBeforeExtend =
                MemoryPool::Internal::GetPoolCount() == 2u &&
                MemoryPool::GetExtendedStats().reservedBytes == 2u * 1024u * 1024u;
            // With 2 MiB reserved (1 MiB main + 1 MiB warm) and maxSize == 3 MiB,
            // ExtendPool(2 MiB) MUST reclaim the 1 MiB warm pool first and succeed.
            const bool extended = MemoryPool::ExtendPool(2u * 1024u * 1024u);
            const auto statsAfter = MemoryPool::GetExtendedStats();
            singleExtendReclaimOk =
                pMain != nullptr && warmBeforeExtend && extended &&
                statsAfter.reservedBytes == 3u * 1024u * 1024u &&
                statsAfter.trimCount >= 1u;
            if (pMain) MemoryPool::Free(pMain);
            MemoryPool::Shutdown();
        }

        MemoryPool::Config capCfg = savedConfig;
        capCfg.initialSize = 1u * 1024u * 1024u;
        capCfg.maxSize = 8u * 1024u * 1024u;
        capCfg.extendGranularity = 1u * 1024u * 1024u;
        capCfg.alignment = 16u;

        bool warmMultiplier1xAndLargestEvictOk = false;
        if (MemoryPool::SetConfig(capCfg) && MemoryPool::Initialize()) {
            // 1.5 MiB allocation grows an extra pool > 1 * extendGranularity (1 MiB):
            // under kWarmGranularityMultiplier == 1 it must NOT be retained warm on Free.
            void* pOversize = MemoryPool::Allocate(1536u * 1024u);
            const bool oversizeGrew = pOversize != nullptr && MemoryPool::Internal::GetPoolCount() == 2u;
            if (pOversize) MemoryPool::Free(pOversize);
            const bool oversizeReleasedImmediately =
                oversizeGrew &&
                MemoryPool::Internal::GetPoolCount() == 1u &&
                MemoryPool::GetExtendedStats().reservedBytes == capCfg.initialSize;

            // Create two eligible empty extra pools of different sizes (1 MiB and 512 KiB):
            // when both are empty, the 1 MiB (largest) empty pool must be evicted and 512 KiB retained.
            void* pMainFill = MemoryPool::Allocate(800u * 1024u);
            const bool extLarge = MemoryPool::ExtendPool(1u * 1024u * 1024u);
            const bool extSmall = MemoryPool::ExtendPool(512u * 1024u);
            void* pInLarge = MemoryPool::Allocate(768u * 1024u); // fits only in 1 MiB extra pool
            void* pInSmall = MemoryPool::Allocate(384u * 1024u); // fits in 512 KiB extra pool
            if (pInLarge) MemoryPool::Free(pInLarge); // 1 MiB pool becomes empty & kept warm (1 <= 1)
            const size_t poolsWith1Warm = MemoryPool::Internal::GetPoolCount();
            if (pInSmall) MemoryPool::Free(pInSmall); // 512 KiB pool also empty (2 > 1) -> evicts 1 MiB, keeps 512 KiB!
            const auto statsAfterEvict = MemoryPool::GetExtendedStats();
            const bool largestEvictedOk =
                pMainFill != nullptr && extLarge && extSmall &&
                pInLarge != nullptr && pInSmall != nullptr &&
                poolsWith1Warm == 3u &&
                MemoryPool::Internal::GetPoolCount() == 2u &&
                statsAfterEvict.reservedBytes == (1u * 1024u * 1024u + 512u * 1024u);

            if (pMainFill) MemoryPool::Free(pMainFill);
            MemoryPool::Shutdown();
            warmMultiplier1xAndLargestEvictOk = oversizeReleasedImmediately && largestEvictedOk;
        }

        // 2) 4-shard TlsfShardedBackend: Extend() and cross-shard Allocate() reclaim warm empty pools across all shards.
        bool shardedReclaimOk = false;
        {
            auto sharded = MemoryPool::Internal::CreateTlsfShardedBackend(false);
            MemoryPool::Config shardedCfg = savedConfig;
            shardedCfg.initialSize = 4u * 1024u * 1024u;       // 1 MiB per shard
            shardedCfg.maxSize = 6u * 1024u * 1024u;           // 2 MiB growth budget total
            shardedCfg.extendGranularity = 4u * 1024u * 1024u; // 1 MiB per shard
            shardedCfg.alignment = 16u;
            if (sharded && sharded->Initialize(shardedCfg)) {
                size_t u = 0;
                // Fill all 4 shards' 1 MiB main pools so next alloc forces an extra pool on one shard.
                void* mains[4]{};
                bool mainsOk = true;
                for (int i = 0; i < 4; ++i) {
                    mains[i] = sharded->Allocate(768u * 1024u, &u);
                    if (!mains[i]) mainsOk = false;
                }
                void* extra = sharded->Allocate(768u * 1024u, &u);
                if (extra) sharded->Free(extra); // leaves 1 MiB warm empty pool -> 5 MiB reserved
                const bool seededWarm = mainsOk && extra != nullptr &&
                    sharded->GetStats().reservedBytes == 5u * 1024u * 1024u;

                // Extend(2 MiB) exceeds remaining 1 MiB budget unless warm pool is reclaimed across all shards.
                // Once it succeeds, each of the 4 shards holds a 512 KiB empty extra pool (6 MiB total reserved).
                const bool shardedExtendOk = seededWarm && sharded->Extend(2u * 1024u * 1024u) &&
                    sharded->GetStats().reservedBytes == 6u * 1024u * 1024u;

                // Allocate 1.5 MiB while all 2 MiB of headroom is split across 4 shards' empty extra pools:
                // no single shard can reclaim enough alone, forcing TlsfShardedBackend::Allocate to invoke
                // ReclaimEmptyExtraPoolsAcrossAllShards() and retry cleanly within 6 MiB maxSize.
                void* bigCrossShard = shardedExtendOk
                    ? sharded->Allocate(1536u * 1024u, &u)
                    : nullptr;
                const bool crossShardAllocOk =
                    bigCrossShard != nullptr &&
                    sharded->GetStats().reservedBytes <= shardedCfg.maxSize;
                if (bigCrossShard) sharded->Free(bigCrossShard);
                for (int i = 0; i < 4; ++i) {
                    if (mains[i]) sharded->Free(mains[i]);
                }
                sharded->Trim();
                shardedReclaimOk = shardedExtendOk && crossShardAllocOk && sharded->Validate();
                sharded->Shutdown();
            }
        }

        MemoryPool::SetConfig(savedConfig);
        check(singleExtendReclaimOk && warmMultiplier1xAndLargestEvictOk && shardedReclaimOk,
              "P1 #11 & P2 #3 single/4-shard Extend and cross-shard Allocate reclaim warm empty pools, align warm threshold to 1x extendGranularity, and evict largest empty pools first");
    }

    return failures == 0 ? 0 : 1;
}

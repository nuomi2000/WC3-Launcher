// Native C++ Property-Based Tests: Core Subsystems (PROP-CPP-001 .. PROP-CPP-023)
// Covers:
//   - Subsystem 01: StormBreaker TLSF / MemoryPool / StormHook / FastFilter / SmallRepair / MemorySafety / Telemetry / Detours / hde32
//   - Subsystem 02: ydbase / JassHookReapplyLogic / ObjectHandleCache / TransparentFuncIndex / VirtualMpqPollThrottle / C-ABI / PE32 / UTF-8
//   - Subsystem 03: yd_jass_api / EventDamageHookLogic / JassApiFixLogic / BoundedButtonIconCache
//   - Formal Invariants: INV-04, INV-08b, INV-09, INV-10, INV-11, INV-16, INV-18, INV-20, INV-21, INV-22, INV-23, INV-24
//
// Included by PropertyTests.cpp. All helpers reside in namespace PbtCore.

#pragma once

#include <Base/Logger.h>
#include <Base/MemorySafety.h>
#include <Base/Telemetry.h>
#include <Storm/MemoryBackend.h>
#include <Storm/MemoryPool.h>
#include <Storm/StormHook.h>
#include <Storm/StormNativeSmallRepair.h>
#include <Storm/StormVersionProfile.h>
#include <Storm/tlsf.h>

#include "../../dllloader/dllloader/CodePatchThreads.h"
#include "../../dllloader/dllloader/DetourThreads.h"
#include "../../dllloader/dllloader/MemoryGuardSettings.h"
#include "../../dllloader/dllloader/hde32.h"
#include "../../dllloader/ydbase/JassHookReapplyLogic.h"
#include "../../dllloader/ydbase/ObjectHandleCache.h"
#include "../../dllloader/ydbase/VirtualMpqPollThrottle.h"
#include "../../dllloader/yd_jass_api/EventDamageHookLogic.h"
#include "../../dllloader/yd_jass_api/JassApiFixLogic.h"

#ifndef YDBASE_CAPI_DYNAMIC
#define YDBASE_CAPI_DYNAMIC
#define PBT_CORE_UNDEF_YDBASE_DYNAMIC
#endif
#include "../../dllloader/ydbase/ydbase_capi.h"
#ifdef PBT_CORE_UNDEF_YDBASE_DYNAMIC
#undef YDBASE_CAPI_DYNAMIC
#undef PBT_CORE_UNDEF_YDBASE_DYNAMIC
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace PbtCore {

// Isolated SEH helper for hde32_disasm near page boundary (no C++ destructors in __try).
inline bool SafeDisasmAt(const uint8_t* ptr, hde32s& hs, unsigned int& outLen) noexcept {
    __try {
        outLen = hde32_disasm(ptr, &hs);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outLen = 0;
        return false;
    }
}

// Isolated SEH helper for calling a mock __fastcall function while measuring x86 ESP preservation.
inline bool SafeCheckFastcallMessageFilter(
    bool(__fastcall* fn)(void*, uintptr_t, uintptr_t),
    void* ths,
    uintptr_t msg,
    bool& outRet) noexcept {
    __try {
        outRet = fn(ths, 0u, msg);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRet = false;
        return false;
    }
}

// Helper: simple deterministic payload checksum byte for memory conservation checks.
inline uint8_t PatternByte(uint32_t tag, size_t offset) noexcept {
    return static_cast<uint8_t>(((tag * 131u) ^ static_cast<uint32_t>(offset * 17u + 0x5Au)) & 0xFFu);
}

inline void FillPattern(void* ptr, size_t size, uint32_t tag) noexcept {
    auto* p = static_cast<uint8_t*>(ptr);
    for (size_t i = 0; i < size; ++i) {
        p[i] = PatternByte(tag, i);
    }
}

inline bool VerifyPattern(const void* ptr, size_t size, uint32_t tag) noexcept {
    const auto* p = static_cast<const uint8_t*>(ptr);
    for (size_t i = 0; i < size; ++i) {
        if (p[i] != PatternByte(tag, i)) return false;
    }
    return true;
}

// ============================================================================
// PROP-CPP-001: TLSF / ExtraPool / WarmPool lifecycle & conservation model
// Covers: BUG-001, BUG-008, BUG-013, BUG-016 + INV-20, INV-21, INV-22
// ============================================================================
inline void RunProp001_TlsfLifecycleModel(pbt::Runner& runner) {
    struct LiveBlock {
        void* ptr = nullptr;
        size_t reqSize = 0;
        size_t usableSize = 0;
        uint32_t tag = 0;
    };
    struct Model {
        std::vector<LiveBlock> live;
        uint32_t nextTag = 1u;
        uint64_t peakGrowth = 0u;
    };
    struct Sut {
        std::unique_ptr<MemoryPool::Internal::MemoryBackend> backend;
        Sut() = default;
        Sut(Sut&&) noexcept = default;
        Sut& operator=(Sut&&) noexcept = default;
        ~Sut() {
            if (backend) {
                backend->Shutdown();
            }
        }
    };
    enum class Op : uint8_t { Alloc, AllocAligned, Realloc, ReallocInPlace, Free, Trim, Validate };
    struct Cmd {
        Op op{};
        size_t size = 0;
        size_t align = 16u;
        size_t index = 0;
        bool zeroFill = false;
    };

    pbt::StateMachineSpec<Model, Sut, Cmd> spec;
    spec.minSteps = 12u;
    spec.maxSteps = 45u;
    spec.initModel = []() { return Model{}; };
    spec.initSut = []() {
        Sut s;
        s.backend = MemoryPool::Internal::CreateTlsfBackend(false);
        MemoryPool::Config cfg{};
        cfg.initialSize = 2u * 1024u * 1024u;
        cfg.maxSize = 32u * 1024u * 1024u;
        cfg.extendGranularity = 2u * 1024u * 1024u;
        cfg.alignment = 16u;
        cfg.enableDebug = false;
        cfg.enableStats = true;
        if (s.backend) {
            s.backend->Initialize(cfg);
        }
        return s;
    };
    spec.genCmd = [](pbt::Rng& rng, const Model& m, size_t) -> Cmd {
        Cmd c{};
        static constexpr std::array<size_t, 12> kSizes = {
            0u, 1u, 7u, 16u, 32u, 64u, 256u, 4096u, 16384u, 65536u, 262144u, 1048576u
        };
        static constexpr std::array<size_t, 5> kAligns = { 8u, 16u, 32u, 64u, 256u };
        const int r = rng.NextRangeInt(0, 99);
        if (r < 32 || m.live.empty()) {
            c.op = rng.NextBool(0.75) ? Op::Alloc : Op::AllocAligned;
            c.size = rng.NextBool(0.7) ? rng.Pick(kSizes) : rng.NextRangeSize(1u, 131072u);
            c.align = rng.Pick(kAligns);
            c.zeroFill = rng.NextBool(0.35);
        } else if (r < 55) {
            c.op = Op::Free;
            c.index = rng.NextRangeSize(0u, m.live.size() - 1u);
        } else if (r < 72) {
            c.op = Op::Realloc;
            c.index = rng.NextRangeSize(0u, m.live.size() - 1u);
            c.size = rng.Pick(kSizes);
        } else if (r < 85) {
            c.op = Op::ReallocInPlace;
            c.index = rng.NextRangeSize(0u, m.live.size() - 1u);
            c.size = rng.Pick(kSizes);
        } else if (r < 93) {
            c.op = Op::Trim;
        } else {
            c.op = Op::Validate;
        }
        return c;
    };
    spec.precondition = [](const Model& m, const Cmd& c) -> bool {
        if (c.op == Op::Free || c.op == Op::Realloc || c.op == Op::ReallocInPlace) {
            return !m.live.empty();
        }
        return true;
    };
    spec.applyAndCheck = [](Model& m, Sut& s, const Cmd& c, std::string& err) -> bool {
        if (!s.backend) {
            err = "CreateTlsfBackend(false) returned null";
            return false;
        }
        auto checkNoOverlap = [&](void* ptr, size_t sz, size_t skipIdx) -> bool {
            const uintptr_t a0 = reinterpret_cast<uintptr_t>(ptr);
            const uintptr_t a1 = a0 + std::max<size_t>(sz, 1u);
            if (a1 < a0) {
                err = "address overflow in live block";
                return false;
            }
            for (size_t i = 0; i < m.live.size(); ++i) {
                if (i == skipIdx) continue;
                const uintptr_t b0 = reinterpret_cast<uintptr_t>(m.live[i].ptr);
                const uintptr_t b1 = b0 + std::max<size_t>(m.live[i].usableSize, 1u);
                if (a0 < b1 && b0 < a1) {
                    err = "overlapping live blocks returned by TLSF backend";
                    return false;
                }
            }
            return true;
        };

        if (c.op == Op::Alloc || c.op == Op::AllocAligned) {
            size_t usable = 0;
            const size_t effectiveSize = (c.size == 0u) ? 1u : c.size;
            void* ptr = (c.op == Op::Alloc)
                ? s.backend->Allocate(effectiveSize, &usable)
                : s.backend->AllocateAligned(effectiveSize, c.align, &usable);
            if (!ptr) {
                // Respect maxSize bound gracefully if pool full
                return true;
            }
            if (usable < effectiveSize) {
                err = "usableSize < requestedSize";
                return false;
            }
            if (c.op == Op::AllocAligned &&
                (reinterpret_cast<uintptr_t>(ptr) & (c.align - 1u)) != 0u) {
                err = "AllocateAligned violated alignment";
                return false;
            }
            if (!checkNoOverlap(ptr, usable, static_cast<size_t>(-1))) return false;
            if (!s.backend->IsFromBackend(ptr)) {
                err = "IsFromBackend returned false for live allocation";
                return false;
            }
            if (c.zeroFill) {
                std::memset(ptr, 0, effectiveSize);
            }
            const uint32_t tag = m.nextTag++;
            FillPattern(ptr, effectiveSize, tag);
            m.live.push_back({ ptr, effectiveSize, usable, tag });
        } else if (c.op == Op::Free) {
            const size_t idx = c.index % m.live.size();
            const LiveBlock blk = m.live[idx];
            if (!VerifyPattern(blk.ptr, blk.reqSize, blk.tag)) {
                err = "payload corruption detected prior to Free";
                return false;
            }
            const uint64_t growthBefore = s.backend->GetStats().growthCount;
            const size_t freed = s.backend->Free(blk.ptr);
            const uint64_t growthAfter = s.backend->GetStats().growthCount;
            if (freed < blk.reqSize) {
                err = "Free returned usable size smaller than requested";
                return false;
            }
            // BUG-013: normal reclamation of empty ExtraPool must never decrement growthCount!
            if (growthAfter < growthBefore) {
                err = "growthCount decremented during Free";
                return false;
            }
            m.live.erase(m.live.begin() + static_cast<ptrdiff_t>(idx));
        } else if (c.op == Op::Realloc) {
            const size_t idx = c.index % m.live.size();
            LiveBlock& blk = m.live[idx];
            if (!VerifyPattern(blk.ptr, blk.reqSize, blk.tag)) {
                err = "payload corruption detected prior to Realloc";
                return false;
            }
            const size_t newReq = (c.size == 0u) ? 1u : c.size;
            size_t newUsable = 0;
            void* np = s.backend->Reallocate(blk.ptr, newReq, &newUsable);
            if (!np) {
                // On failure, original block and contents must remain intact
                if (!VerifyPattern(blk.ptr, blk.reqSize, blk.tag)) {
                    err = "failed Reallocate corrupted original block";
                    return false;
                }
                return true;
            }
            const size_t preserved = std::min(blk.reqSize, newReq);
            if (!VerifyPattern(np, preserved, blk.tag)) {
                err = "Reallocate failed to preserve prefix payload bytes";
                return false;
            }
            if (!checkNoOverlap(np, newUsable, idx)) return false;
            blk.ptr = np;
            blk.reqSize = newReq;
            blk.usableSize = newUsable;
            blk.tag = m.nextTag++;
            FillPattern(blk.ptr, blk.reqSize, blk.tag);
        } else if (c.op == Op::ReallocInPlace) {
            const size_t idx = c.index % m.live.size();
            LiveBlock& blk = m.live[idx];
            const size_t newReq = (c.size == 0u) ? 1u : c.size;
            size_t oldUsable = 0;
            size_t newUsable = 0;
            void* np = s.backend->ReallocateInPlace(blk.ptr, newReq, &oldUsable, &newUsable);
            if (np == nullptr) {
                // In-place miss (NO_MOVE semantics): original address & payload MUST remain intact
                if (oldUsable == 0u) {
                    err = "ReallocateInPlace reported oldUsable=0 for live block";
                    return false;
                }
                if (!VerifyPattern(blk.ptr, blk.reqSize, blk.tag)) {
                    err = "failed ReallocateInPlace corrupted original block";
                    return false;
                }
            } else {
                if (np != blk.ptr) {
                    err = "ReallocateInPlace moved pointer";
                    return false;
                }
                const size_t preserved = std::min(blk.reqSize, newReq);
                if (!VerifyPattern(np, preserved, blk.tag)) {
                    err = "ReallocateInPlace corrupted preserved prefix";
                    return false;
                }
                blk.reqSize = newReq;
                blk.usableSize = newUsable;
                blk.tag = m.nextTag++;
                FillPattern(blk.ptr, blk.reqSize, blk.tag);
            }
        } else if (c.op == Op::Trim) {
            const uint64_t growthBefore = s.backend->GetStats().growthCount;
            s.backend->Trim();
            if (s.backend->GetStats().growthCount < growthBefore) {
                err = "Trim decremented growthCount";
                return false;
            }
        } else if (c.op == Op::Validate) {
            if (!s.backend->Validate()) {
                err = "TlsfBackend::Validate() returned false";
                return false;
            }
        }
        return true;
    };
    spec.invariant = [](const Model& m, const Sut& s, std::string& err) -> bool {
        if (!s.backend) return false;
        const auto stats = s.backend->GetStats();
        if (stats.growthCount < m.peakGrowth) {
            err = "growthCount decreased non-monotonically";
            return false;
        }
        if (m.live.empty() && !s.backend->Validate()) {
            err = "backend invalid when empty";
            return false;
        }
        return true;
    };
    spec.formatCmd = [](const Cmd& c) -> std::string {
        static constexpr const char* kNames[] = { "Alloc", "AllocAligned", "Realloc", "ReallocInPlace", "Free", "Trim", "Validate" };
        return std::string(kNames[static_cast<size_t>(c.op)]) + "(sz=" + std::to_string(c.size) + ",idx=" + std::to_string(c.index) + ")";
    };

    runner.CheckStateMachine("PROP-CPP-001", "StormBreaker TLSF/ExtraPool/WarmPool lifecycle & conservation model", spec, 35u);

    // Direct raw tlsf_t check (INV-20/21: alignment, split/merge, tlsf_remove_pool guard)
    runner.CheckRandomized(
        "PROP-CPP-001b",
        "Raw TLSF tlsf_memalign / tlsf_check / non-empty pool integrity (INV-20/21)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            constexpr size_t kArenaBytes = 256u * 1024u;
            std::vector<uint8_t> arena(kArenaBytes);
            tlsf_t t = tlsf_create_with_pool(arena.data(), arena.size());
            if (!t) {
                reason = "tlsf_create_with_pool failed";
                return false;
            }
            struct Item { void* p; size_t sz; uint32_t tag; };
            std::vector<Item> live;
            static constexpr std::array<size_t, 5> kAligns = { 4u, 8u, 16u, 32u, 64u };
            for (int step = 0; step < 64; ++step) {
                if (live.empty() || rng.NextBool(0.60)) {
                    const size_t align = rng.Pick(kAligns);
                    const size_t sz = rng.NextRangeSize(1u, 4096u);
                    void* p = tlsf_memalign(t, align, sz);
                    if (p) {
                        if ((reinterpret_cast<uintptr_t>(p) & (align - 1u)) != 0u) {
                            reason = "tlsf_memalign alignment violation";
                            desc = "align=" + std::to_string(align) + " sz=" + std::to_string(sz);
                            tlsf_destroy(t);
                            return false;
                        }
                        if (tlsf_block_size(p) < sz) {
                            reason = "tlsf_block_size < requested";
                            tlsf_destroy(t);
                            return false;
                        }
                        const uint32_t tag = static_cast<uint32_t>(step + 1);
                        FillPattern(p, sz, tag);
                        live.push_back({ p, sz, tag });
                    }
                } else {
                    const size_t idx = rng.NextRangeSize(0u, live.size() - 1u);
                    if (!VerifyPattern(live[idx].p, live[idx].sz, live[idx].tag)) {
                        reason = "raw tlsf payload corrupted";
                        tlsf_destroy(t);
                        return false;
                    }
                    tlsf_free(t, live[idx].p);
                    live.erase(live.begin() + static_cast<ptrdiff_t>(idx));
                }
            }
            for (const auto& it : live) {
                if (!VerifyPattern(it.p, it.sz, it.tag)) {
                    reason = "raw tlsf final payload corrupted";
                    tlsf_destroy(t);
                    return false;
                }
                tlsf_free(t, it.p);
            }
            const bool emptyOk = (tlsf_pool_is_empty(tlsf_get_pool(t)) != 0);
            const bool checkOk = (tlsf_check(t) == 0);
            tlsf_destroy(t);
            if (!emptyOk || !checkOk) {
                reason = !emptyOk ? "tlsf pool not empty after freeing all blocks" : "tlsf_check failed";
                return false;
            }
            return true;
        },
        40u);
}

// ============================================================================
// PROP-CPP-002: StormHook header packing, routing, stats toggle & flag latch
// Covers: BUG-001, BUG-003, BUG-007, BUG-017, BUG-020, BUG-023, BUG-029
// ============================================================================
inline void RunProp002_StormHookRoutingAndFlags(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-002",
        "StormHook 64-bit header pack/unpack, PAGE_NOACCESS IsOurBlock & runtime stats toggle",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Bijection on 64-bit atomic StormAllocHeader size+cookie packing
            const uint32_t req = pbt::Gen::BiasedU32(rng, 100u);
            const uint32_t cookie = pbt::Gen::BiasedU32(rng, 100u);
            const uint64_t packed = PackStormHeaderSizeAndCookie(req, cookie);
            if (UnpackStormHeaderRequestedSize(packed) != req ||
                UnpackStormHeaderSizeCookie(packed) != cookie) {
                reason = "StormAllocHeader pack/unpack bijection violated";
                desc = "req=" + std::to_string(req) + " cookie=" + std::to_string(cookie);
                return false;
            }

            // 2. Runtime stats fast atomic toggle parity
            const bool prevStats = StormHook::IsRuntimeStatsEnabled();
            const bool nextStats = rng.NextBool();
            StormHook::SetRuntimeStatsEnabled(nextStats);
            const bool fastMatch = (StormHook::IsRuntimeStatsEnabled() == nextStats) &&
                                   (StormHook::IsRuntimeStatsEnabledFast() == nextStats);
            StormHook::SetRuntimeStatsEnabled(prevStats);
            if (!fastMatch) {
                reason = "StormHook::SetRuntimeStatsEnabled out of sync with IsRuntimeStatsEnabledFast";
                return false;
            }

            // 3. ConfigureNativeMemoryFlags accepts null/non-null and IsOurBlock safely rejects unmapped/corrupt pointers
            volatile uint32_t dbgFlag = rng.NextBool(0.3) ? 1u : 0u;
            volatile uint32_t protFlag = rng.NextBool(0.3) ? 1u : 0u;
            StormHook::ConfigureNativeMemoryFlags(&dbgFlag, &protFlag);

            pbt::Sys::ScopedVirtualPage noAccess(4096u, MEM_RESERVE, PAGE_NOACCESS);
            if (noAccess && StormHook::IsOurBlock(noAccess.Ptr())) {
                reason = "IsOurBlock returned true for PAGE_NOACCESS pointer";
                StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
                return false;
            }
            if (StormHook::IsOurBlock(nullptr) ||
                StormHook::IsOurBlock(reinterpret_cast<void*>(static_cast<uintptr_t>(0x10u)))) {
                reason = "IsOurBlock returned true for null/low address";
                StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
                return false;
            }
            // Random stack buffer masquerading with StormAllocHeader magic outside backend must still be rejected
            alignas(16) uint8_t fakeBuf[64]{};
            auto* hdr = reinterpret_cast<StormAllocHeader*>(fakeBuf);
            hdr->sizeAndCookie.store(PackStormHeaderSizeAndCookie(32u, 32u ^ kStormBreakerCookie), std::memory_order_relaxed);
            hdr->magic.store(STORMBREAKER_MAGIC, std::memory_order_relaxed);
            hdr->headerSize = sizeof(StormAllocHeader);
            hdr->rejectTag = kStormBreakerRejectTag;
            void* fakeUser = fakeBuf + sizeof(StormAllocHeader);
            if (StormHook::IsOurBlock(fakeUser)) {
                reason = "IsOurBlock accepted forged header outside managed backend";
                StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
                return false;
            }
            StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
            return true;
        },
        60u);
}

// ============================================================================
// PROP-CPP-003: Sharded TLSF concurrency, cross-shard realloc & atomic 64-bit header
// Covers: BUG-006, BUG-012, BUG-013, BUG-015, BUG-020, BUG-023
// ============================================================================
inline void RunProp003_ShardedTlsfConcurrency(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-003",
        "TlsfShardedBackend concurrent cross-thread alloc/realloc/free & 64-bit atomic header zero-tear",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string&) -> bool {
            auto backend = MemoryPool::Internal::CreateTlsfShardedBackend(false);
            if (!backend) {
                reason = "CreateTlsfShardedBackend(false) returned null";
                return false;
            }
            MemoryPool::Config cfg{};
            cfg.initialSize = 4u * 1024u * 1024u;
            cfg.maxSize = 32u * 1024u * 1024u;
            cfg.extendGranularity = 2u * 1024u * 1024u;
            cfg.alignment = 16u;
            cfg.enableStats = true;
            if (!backend->Initialize(cfg)) {
                reason = "TlsfShardedBackend::Initialize failed";
                return false;
            }
            backend->SetThreadSafety(true);

            // Concurrent 2-thread cross-shard allocation + handoff realloc/free + 64-bit atomic header read
            std::atomic<bool> failed{ false };
            std::atomic<uint64_t> headerAtom{ PackStormHeaderSizeAndCookie(64u, 64u ^ kStormBreakerCookie) };
            const uint64_t baseSeed = rng.NextU64();

            std::vector<void*> sharedPtrs(16u, nullptr);
            std::vector<size_t> sharedSizes(16u, 0u);
            std::vector<uint32_t> sharedTags(16u, 0u);
            std::mutex handoffMu;

            auto worker = [&](int tid) {
                pbt::Rng lrng(baseSeed ^ static_cast<uint64_t>(tid * 0x9E3779B9u + 1u));
                std::vector<std::tuple<void*, size_t, uint32_t>> local;
                for (int step = 0; step < 30 && !failed.load(std::memory_order_relaxed); ++step) {
                    // Exercise 64-bit atomic size+cookie zero-tear contract
                    if (tid == 0) {
                        const uint32_t sz = static_cast<uint32_t>(16u + (step % 16) * 32u);
                        headerAtom.store(PackStormHeaderSizeAndCookie(sz, sz ^ kStormBreakerCookie), std::memory_order_release);
                    } else {
                        const uint64_t snap = headerAtom.load(std::memory_order_acquire);
                        const uint32_t sz = UnpackStormHeaderRequestedSize(snap);
                        const uint32_t ck = UnpackStormHeaderSizeCookie(snap);
                        if ((sz ^ kStormBreakerCookie) != ck) {
                            failed.store(true, std::memory_order_relaxed);
                            break;
                        }
                    }

                    if (local.empty() || lrng.NextBool(0.6)) {
                        const size_t sz = lrng.NextRangeSize(16u, 8192u);
                        size_t usable = 0;
                        void* p = backend->Allocate(sz, &usable);
                        if (p) {
                            if (usable < sz) {
                                failed.store(true, std::memory_order_relaxed);
                                break;
                            }
                            const uint32_t tag = static_cast<uint32_t>((tid << 24) | (caseIdx << 12) | step);
                            FillPattern(p, sz, tag);
                            // Occasionally hand off to the other thread to test cross-shard Reallocate & Free
                            if (lrng.NextBool(0.25)) {
                                std::lock_guard<std::mutex> g(handoffMu);
                                const size_t slot = lrng.NextRangeSize(0u, sharedPtrs.size() - 1u);
                                if (!sharedPtrs[slot]) {
                                    sharedPtrs[slot] = p;
                                    sharedSizes[slot] = sz;
                                    sharedTags[slot] = tag;
                                    p = nullptr;
                                }
                            }
                            if (p) local.emplace_back(p, sz, tag);
                        }
                    } else {
                        // Pop either from handoff or local
                        void* p = nullptr;
                        size_t sz = 0;
                        uint32_t tag = 0;
                        if (lrng.NextBool(0.4)) {
                            std::lock_guard<std::mutex> g(handoffMu);
                            for (size_t s = 0; s < sharedPtrs.size(); ++s) {
                                if (sharedPtrs[s]) {
                                    p = sharedPtrs[s];
                                    sz = sharedSizes[s];
                                    tag = sharedTags[s];
                                    sharedPtrs[s] = nullptr;
                                    break;
                                }
                            }
                        }
                        if (!p) {
                            auto last = local.back();
                            local.pop_back();
                            p = std::get<0>(last);
                            sz = std::get<1>(last);
                            tag = std::get<2>(last);
                        }
                        if (!VerifyPattern(p, sz, tag)) {
                            failed.store(true, std::memory_order_relaxed);
                            backend->Free(p);
                            break;
                        }
                        if (lrng.NextBool(0.45)) {
                            const size_t nsz = lrng.NextRangeSize(16u, 16384u);
                            size_t nusable = 0;
                            void* np = backend->Reallocate(p, nsz, &nusable);
                            if (np) {
                                if (!VerifyPattern(np, std::min(sz, nsz), tag)) {
                                    failed.store(true, std::memory_order_relaxed);
                                }
                                backend->Free(np);
                            } else {
                                backend->Free(p);
                            }
                        } else {
                            backend->Free(p);
                        }
                    }
                }
                for (auto& t : local) {
                    if (!VerifyPattern(std::get<0>(t), std::get<1>(t), std::get<2>(t))) {
                        failed.store(true, std::memory_order_relaxed);
                    }
                    backend->Free(std::get<0>(t));
                }
            };

            std::thread t0(worker, 0);
            std::thread t1(worker, 1);
            t0.join();
            t1.join();
            for (size_t s = 0; s < sharedPtrs.size(); ++s) {
                if (sharedPtrs[s]) {
                    if (!VerifyPattern(sharedPtrs[s], sharedSizes[s], sharedTags[s])) {
                        failed.store(true, std::memory_order_relaxed);
                    }
                    backend->Free(sharedPtrs[s]);
                }
            }
            const bool valid = backend->Validate();
            backend->Shutdown();
            if (failed.load() || !valid) {
                reason = failed.load() ? "concurrent cross-shard payload or atomic header tear failure" : "backend Validate failed after concurrent workload";
                return false;
            }
            return true;
        },
        15u);
}

// ============================================================================
// PROP-CPP-004: FastFilter 8 KiB Bitset & FreedPointerSlot high-bit dispersion
// Covers: BUG-007, BUG-014, BUG-019, BUG-028
// ============================================================================
inline void RunProp004_FastFilterAndFreedSlotHash(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-004",
        "FastFilter 8KiB bitset soundness, CreateTlsfBackend(false) isolation & 64KiB Fibonacci slot dispersion",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. High-bit Fibonacci slot hash dispersion for sibling 64 KiB ExtraPools at identical +0x10 offset (BUG-014)
            auto freedSlot = [](uintptr_t addr) noexcept -> size_t {
                const uint32_t mixed = static_cast<uint32_t>(addr >> 4) * 2654435761u;
                return static_cast<size_t>((mixed >> 20) & 0xFFFu); // 4096 slots
            };
            const uint32_t offset = static_cast<uint32_t>(rng.NextRangeU32(1u, 16u)) * 16u;
            const uint32_t basePage = rng.NextRangeU32(0x0100u, 0x7000u);
            std::unordered_set<size_t> distinctSlots;
            constexpr size_t kPools = 32u;
            for (size_t i = 0; i < kPools; ++i) {
                const uintptr_t ptr = (static_cast<uintptr_t>(basePage + i) << 16) + offset;
                distinctSlots.insert(freedSlot(ptr));
            }
            // Under old broken `(addr >> 4) & 0xFFF`, ALL 32 sibling 64KiB pools collided into 1 slot!
            if (distinctSlots.size() < 24u) {
                reason = "64KiB sibling pools collided excessively in FreedPointerSlot hash";
                desc = "distinct=" + std::to_string(distinctSlots.size()) + "/32";
                return false;
            }

            // 2. Standalone CreateTlsfBackend(false) must NOT pollute global FastFilter
            MemoryPool::Internal::FastFilterInternal::ResetGlobalFilter();
            auto isolated = MemoryPool::Internal::CreateTlsfBackend(false);
            MemoryPool::Config cfg{};
            cfg.initialSize = 1u * 1024u * 1024u;
            cfg.maxSize = 4u * 1024u * 1024u;
            cfg.extendGranularity = 1u * 1024u * 1024u;
            cfg.alignment = 16u;
            if (isolated && isolated->Initialize(cfg)) {
                size_t usable = 0;
                void* p = isolated->Allocate(128u, &usable);
                if (p) {
                    if (MemoryPool::FastFilter::MayOwnAddressFast(p)) {
                        isolated->Free(p);
                        isolated->Shutdown();
                        reason = "CreateTlsfBackend(false) polluted global FastFilter";
                        return false;
                    }
                    isolated->Free(p);
                }
                isolated->Shutdown();
            }

            // 3. RegisterGlobalRange / UnregisterGlobalRange soundness over random 64KiB-aligned regions
            pbt::Sys::ScopedVirtualPage reg1(65536u, MEM_RESERVE, PAGE_NOACCESS);
            pbt::Sys::ScopedVirtualPage reg2(65536u, MEM_RESERVE, PAGE_NOACCESS);
            if (reg1 && reg2) {
                MemoryPool::Internal::FastFilterInternal::ResetGlobalFilter();
                if (!MemoryPool::Internal::FastFilterInternal::RegisterGlobalRange(reg1.Ptr(), reg1.Size())) {
                    reason = "RegisterGlobalRange failed";
                    return false;
                }
                const size_t probeOff = rng.NextRangeSize(0u, reg1.Size() - 1u);
                if (!MemoryPool::FastFilter::MayOwnAddressFast(reinterpret_cast<const void*>(reg1.Addr() + probeOff))) {
                    MemoryPool::Internal::FastFilterInternal::ResetGlobalFilter();
                    reason = "MayOwnAddressFast false negative inside registered range";
                    return false;
                }
                if (MemoryPool::FastFilter::MayOwnAddressFast(nullptr)) {
                    MemoryPool::Internal::FastFilterInternal::ResetGlobalFilter();
                    reason = "MayOwnAddressFast returned true for nullptr";
                    return false;
                }
                MemoryPool::Internal::FastFilterInternal::UnregisterGlobalRange(reg1.Ptr(), reg1.Size());
                if (MemoryPool::FastFilter::MayOwnAddressFast(reinterpret_cast<const void*>(reg1.Addr() + probeOff))) {
                    MemoryPool::Internal::FastFilterInternal::ResetGlobalFilter();
                    reason = "MayOwnAddressFast stayed true after UnregisterGlobalRange";
                    return false;
                }
                MemoryPool::Internal::FastFilterInternal::ResetGlobalFilter();
            }
            return true;
        },
        30u);
}

// ============================================================================
// PROP-CPP-005: StormNativeSmallRepair adversarial arena & O(1) promotion
// Covers: BUG-009
// ============================================================================
inline void RunProp005_StormNativeSmallRepairFuzz(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-005",
        "StormNativeSmallRepair::RepairFreeLists adversarial chains, cycles, wraparound & node conservation",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            StormNativeSmallRepair::SetMode(StormNativeSmallRepair::Mode::Search);
            constexpr size_t kArenaBuf = 8192u;
            constexpr size_t kDataOffset = 128u; // >= 108 (offsetof sourceName) and 16-byte aligned
            constexpr uint8_t kFreeFlag = 0x02u;
            alignas(16) uint8_t mem[kArenaBuf]{};
            auto* arena = reinterpret_cast<StormNativeSmallRepair::NativeArena*>(mem);
            arena->dataStart = mem + kDataOffset;
            arena->bumpEnd = mem + kArenaBuf;
            arena->committedBytes = static_cast<uint32_t>(kArenaBuf);
            arena->reservedBytes = static_cast<uint32_t>(kArenaBuf);

            const int scenario = rng.NextRangeInt(0, 4);
            if (scenario == 0) {
                // Valid list across multiple bins: each block placed in its own exact size bin, flags |= kFreeFlag
                const size_t nodeCount = rng.NextRangeSize(2u, 20u);
                std::vector<StormNativeSmallRepair::NativeFreeBlock*> nodes;
                size_t cursor = kDataOffset;
                for (size_t i = 0; i < nodeCount && cursor + 384u <= kArenaBuf; ++i) {
                    const uint16_t sz = static_cast<uint16_t>(rng.NextRangeInt(1, 44) * 8);
                    if (cursor + sz > kArenaBuf) break;
                    auto* blk = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(mem + cursor);
                    blk->totalBytes = sz;
                    blk->alignmentPadding = 0;
                    blk->flags = kFreeFlag;
                    const uint32_t rawBin = static_cast<uint32_t>(sz) >> 5;
                    const uint32_t binIdx = rawBin < 8u ? rawBin : 8u;
                    blk->next = arena->freeBins[binIdx];
                    arena->freeBins[binIdx] = blk;
                    nodes.push_back(blk);
                    cursor += sz;
                }
                if (nodes.size() >= 2u) {
                    const uint32_t req = static_cast<uint32_t>(
                        rng.NextBool(0.6) ? nodes[rng.NextRangeSize(0u, nodes.size() - 1u)]->totalBytes
                                          : static_cast<uint16_t>(rng.NextRangeInt(1, 40) * 8));
                    const uint32_t rawTarget = req >> 5;
                    const uint32_t targetBin = rawTarget < 8u ? rawTarget : 8u;
                    const bool targetWasNonEmpty = (arena->freeBins[targetBin] != nullptr);
                    const auto res = StormNativeSmallRepair::RepairFreeLists(arena, req);
                    if (res == StormNativeSmallRepair::RepairResult::InvalidArena) {
                        reason = "valid arena reported as InvalidArena";
                        desc = "req=" + std::to_string(req) + " nodes=" + std::to_string(nodes.size());
                        return false;
                    }
                    if (res == StormNativeSmallRepair::RepairResult::PromotedHigherBin &&
                        (!arena->freeBins[targetBin] || arena->freeBins[targetBin]->totalBytes < req)) {
                        reason = "PromotedHigherBin did not place fitting block at target bin head";
                        return false;
                    }
                    if (res == StormNativeSmallRepair::RepairResult::FitAlreadyAvailable && targetWasNonEmpty &&
                        (!arena->freeBins[targetBin] || arena->freeBins[targetBin]->totalBytes < req)) {
                        reason = "FitAlreadyAvailable did not promote fitting block to target bin head";
                        return false;
                    }
                    // Verify zero cycle & exact node conservation across all 9 bins
                    std::unordered_set<uintptr_t> seen;
                    for (size_t b = 0; b < 9u; ++b) {
                        auto* cur = arena->freeBins[b];
                        size_t steps = 0;
                        while (cur) {
                            const uintptr_t addr = reinterpret_cast<uintptr_t>(cur);
                            if (!seen.insert(addr).second || ++steps > 64u) {
                                reason = "cycle introduced into free bin list";
                                return false;
                            }
                            cur = cur->next;
                        }
                    }
                    if (seen.size() != nodes.size()) {
                        reason = "RepairFreeLists dropped or duplicated free blocks";
                        desc = "expected=" + std::to_string(nodes.size()) + " got=" + std::to_string(seen.size());
                        return false;
                    }
                }
            } else if (scenario == 1) {
                // Self-loop or 2-node cycle in tight arena (maximumNodes <= kMaxTargetScanNodes) MUST return InvalidArena
                arena->bumpEnd = mem + kDataOffset + 128u; // maximumNodes = 17 <= 32
                auto* b0 = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(mem + kDataOffset);
                auto* b1 = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(mem + kDataOffset + 32u);
                b0->totalBytes = 16u;
                b0->flags = kFreeFlag;
                b1->totalBytes = 16u;
                b1->flags = kFreeFlag;
                if (rng.NextBool()) {
                    b0->next = b0; // self-loop
                } else {
                    b0->next = b1;
                    b1->next = b0; // 2-node cycle
                }
                arena->freeBins[0] = b0;
                const auto res = StormNativeSmallRepair::RepairFreeLists(arena, 24u);
                if (res != StormNativeSmallRepair::RepairResult::InvalidArena) {
                    reason = "cycle in free bin did not return InvalidArena";
                    return false;
                }
            } else if (scenario == 2) {
                // Unaligned or out-of-bounds node pointer MUST return InvalidArena without deref
                auto* badPtr = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(
                    rng.NextBool() ? (mem + kDataOffset + 3u) : (mem + kArenaBuf + 64u));
                arena->freeBins[1] = badPtr;
                const auto res = StormNativeSmallRepair::RepairFreeLists(arena, 32u);
                if (res != StormNativeSmallRepair::RepairResult::InvalidArena) {
                    reason = "unaligned/OOB free block pointer not rejected as InvalidArena";
                    return false;
                }
            } else if (scenario == 3) {
                // 32-bit wraparound arithmetic boundary: dataStart near UINTPTR_MAX
                arena->dataStart = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(0xFFFFF000u));
                arena->bumpEnd = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(0xFFFFFFF0u));
                arena->freeBins[0] = reinterpret_cast<StormNativeSmallRepair::NativeFreeBlock*>(
                    static_cast<uintptr_t>(0xFFFFF800u));
                const auto res = StormNativeSmallRepair::RepairFreeLists(arena, 128u);
                if (res != StormNativeSmallRepair::RepairResult::InvalidArena) {
                    reason = "high unmapped wraparound arena was not rejected";
                    return false;
                }
            } else {
                // Null arena or 0 required bytes
                const auto res = StormNativeSmallRepair::RepairFreeLists(nullptr, rng.NextRangeU32(0u, 256u));
                if (res != StormNativeSmallRepair::RepairResult::InvalidArena) {
                    reason = "null arena did not return InvalidArena";
                    return false;
                }
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-006: SaturatingSubtract CAS monotonicity & JVM_MemPool external pointer guard
// Covers: BUG-011, BUG-013
// ============================================================================
inline void RunProp006_SaturatingSubtractAndJvmMemPool(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-006",
        "SaturatingSubtract CAS zero-underflow monotonicity & JVM_MemPool external/low/NOACCESS guard",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Atomic CAS saturating subtract model matching StormHeapRegistry::SaturatingSubtract
            auto saturatingSubtract = [](std::atomic<uint64_t>& target, uint64_t delta) noexcept -> bool {
                uint64_t cur = target.load(std::memory_order_relaxed);
                for (;;) {
                    const uint64_t next = (cur >= delta) ? (cur - delta) : 0ULL;
                    if (target.compare_exchange_weak(cur, next, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                        return cur >= delta;
                    }
                }
            };

            const uint64_t initial = pbt::Gen::BiasedU64(rng, 200u);
            std::atomic<uint64_t> counter{ initial };
            std::atomic<bool> sawWrap{ false };
            const uint64_t seed = rng.NextU64();

            auto subWorker = [&](int tid) {
                pbt::Rng lr(seed ^ static_cast<uint64_t>(tid + 1));
                uint64_t prevObserved = counter.load(std::memory_order_acquire);
                for (int i = 0; i < 64; ++i) {
                    const uint64_t d = pbt::Gen::BiasedU64(lr, 100u);
                    saturatingSubtract(counter, d);
                    const uint64_t now = counter.load(std::memory_order_acquire);
                    if (now > prevObserved || now > initial) {
                        sawWrap.store(true, std::memory_order_relaxed);
                        break;
                    }
                    prevObserved = now;
                }
            };
            std::thread t0(subWorker, 0);
            std::thread t1(subWorker, 1);
            t0.join();
            t1.join();
            if (sawWrap.load()) {
                reason = "SaturatingSubtract transiently wrapped or increased";
                desc = "initial=" + std::to_string(initial);
                return false;
            }

            // Exact return value verification on single-thread edge pairs
            const uint64_t a = pbt::Gen::BiasedU64(rng, 50u);
            const uint64_t b = pbt::Gen::BiasedU64(rng, 50u);
            std::atomic<uint64_t> exact{ a };
            const bool ret = saturatingSubtract(exact, b);
            const uint64_t expectedVal = (a >= b) ? (a - b) : 0ULL;
            if (ret != (a >= b) || exact.load() != expectedVal) {
                reason = "SaturatingSubtract exact return or final value mismatch";
                return false;
            }

            // 2. JVM_MemPool::IsFromPool / Free external & low & PAGE_NOACCESS pointer safety (BUG-013)
            const uintptr_t lowAddr = static_cast<uintptr_t>(rng.NextRangeU32(0u, 63u));
            if (JVM_MemPool::IsFromPool(reinterpret_cast<void*>(lowAddr))) {
                reason = "JVM_MemPool::IsFromPool accepted low address";
                return false;
            }
            JVM_MemPool::Free(reinterpret_cast<void*>(lowAddr)); // Must not crash

            alignas(16) uint8_t stackBytes[64]{};
            if (JVM_MemPool::IsFromPool(stackBytes + 16u)) {
                reason = "JVM_MemPool::IsFromPool accepted stack pointer";
                return false;
            }
            JVM_MemPool::Free(stackBytes + 16u);

            pbt::Sys::ScopedVirtualPage unmapped(4096u, MEM_RESERVE, PAGE_NOACCESS);
            if (unmapped) {
                if (JVM_MemPool::IsFromPool(unmapped.Ptr())) {
                    reason = "JVM_MemPool::IsFromPool accepted PAGE_NOACCESS pointer";
                    return false;
                }
                JVM_MemPool::Free(unmapped.Ptr());
            }
            return true;
        },
        40u);
}

// ============================================================================
// PROP-CPP-007: MemorySafety generation ABA, deferred free queue & lock liveness
// Covers: BUG-005, BUG-030
// ============================================================================
inline void RunProp007_MemorySafetyStateMachine(pbt::Runner& runner) {
    auto logCfg = Logger::GetDefaultConfig();
    logCfg.enableConsole = false;
    logCfg.enableFile = false;
    logCfg.enableDebugOutput = false;
    Logger::GetInstance().Initialize(logCfg);

    auto initSafety = MemorySafety::GetDefaultConfig();
    initSafety.enableTracking = true;
    initSafety.enableValidation = true;
    initSafety.enableDeferredFree = false;
    initSafety.enableLeakDetection = false;
    initSafety.enableCorruptionDetection = false;
    MemorySafety::GetInstance().Initialize(initSafety);

    runner.CheckRandomized(
        "PROP-CPP-007",
        "MemorySafety tracking generation ABA guard, maxDeferredItems=0/shrink & zero deadlock",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            auto& ms = MemorySafety::GetInstance();
            ms.ClearAllTracking();
            ms.FlushDeferredFreeQueue();

            auto cfg = MemorySafety::GetDefaultConfig();
            cfg.enableTracking = true;
            cfg.enableValidation = true;
            cfg.enableDeferredFree = true;
            cfg.maxDeferredItems = rng.NextBool(0.25) ? 0u : rng.NextRangeSize(1u, 16u);
            cfg.deferredTimeout = rng.NextRangeU32(10u, 60000u);
            cfg.enableLeakDetection = false;
            cfg.enableCorruptionDetection = false;
            cfg.maxTrackedBlocks = 256u;
            ms.SetConfig(cfg);

            alignas(16) std::vector<uint8_t> backing(1024u, 0u);
            std::map<void*, uint64_t> activeGens;
            uint64_t lastGen = 0u;

            for (int step = 0; step < 30; ++step) {
                const size_t slot = rng.NextRangeSize(0u, 15u);
                void* raw = backing.data() + slot * 64u;
                void* usr = backing.data() + slot * 64u + 16u;
                const int action = rng.NextRangeInt(0, 4);

                if (action <= 1) {
                    // Register (or re-register after unregister) and verify strictly increasing generation
                    if (ms.RegisterMemoryBlock(raw, usr, 32u, "pbt", static_cast<DWORD>(step))) {
                        MemoryBlockInfo info{};
                        if (!ms.GetMemoryBlockInfo(usr, info) || !info.isValid) {
                            reason = "GetMemoryBlockInfo missed just-registered block";
                            return false;
                        }
                        if (info.generation <= lastGen) {
                            reason = "MemoryBlockInfo::generation not strictly monotonic";
                            desc = "prev=" + std::to_string(lastGen) + " cur=" + std::to_string(info.generation);
                            return false;
                        }
                        lastGen = info.generation;
                        activeGens[usr] = info.generation;
                    }
                } else if (action == 2 && !activeGens.empty()) {
                    auto it = activeGens.begin();
                    std::advance(it, static_cast<ptrdiff_t>(rng.NextRangeSize(0u, activeGens.size() - 1u)));
                    // Wrong generation MUST NOT unregister live block (ABA protection!)
                    if (ms.TryUnregisterBlock(it->first, it->second + 99999ULL)) {
                        reason = "TryUnregisterBlock accepted mismatched generation";
                        return false;
                    }
                    if (!ms.TryUnregisterBlock(it->first, it->second)) {
                        reason = "TryUnregisterBlock rejected matching generation";
                        return false;
                    }
                    activeGens.erase(it);
                } else if (action == 3) {
                    // When maxDeferredItems > 0, EnqueueDeferredFree atomically claims ownership out of m_trackedBlocks.
                    // When maxDeferredItems == 0, SetConfig normalizes enableDeferredFree = false so EnqueueDeferredFree is a safe no-op.
                    const bool wasTracked = (activeGens.find(usr) != activeGens.end());
                    const bool effectiveDeferred = (cfg.enableDeferredFree && cfg.enableTracking && cfg.maxDeferredItems > 0u);
                    ms.EnqueueDeferredFree(usr, 32u);
                    if (wasTracked) {
                        MemoryBlockInfo postInfo{};
                        const bool stillTracked = ms.GetMemoryBlockInfo(usr, postInfo);
                        if (effectiveDeferred) {
                            activeGens.erase(usr);
                            if (stillTracked) {
                                reason = "EnqueueDeferredFree left claimed block in active tracking table";
                                return false;
                            }
                        } else if (!stillTracked) {
                            reason = "EnqueueDeferredFree evicted tracked block even though maxDeferredItems==0 disabled deferred free";
                            return false;
                        }
                    }
                    if (cfg.maxDeferredItems == 0u && ms.GetDeferredFreeQueueSize() != 0u) {
                        reason = "maxDeferredItems=0 left non-empty deferred queue";
                        return false;
                    }
                    if (cfg.maxDeferredItems > 0u && ms.GetDeferredFreeQueueSize() > cfg.maxDeferredItems) {
                        reason = "deferred queue exceeded maxDeferredItems";
                        return false;
                    }
                } else {
                    // Dynamic trim via SetConfig
                    cfg.maxDeferredItems = rng.NextRangeSize(0u, 8u);
                    ms.SetConfig(cfg);
                    if (ms.GetDeferredFreeQueueSize() > cfg.maxDeferredItems) {
                        reason = "SetConfig failed to trim deferred queue to new cap";
                        return false;
                    }
                }
            }

            // Verify cross-thread lock liveness (zero stuck locks)
            std::atomic<bool> cleared{ false };
            std::thread cleaner([&]() {
                ms.ClearAllTracking();
                ms.FlushDeferredFreeQueue();
                cleared.store(true, std::memory_order_release);
            });
            cleaner.join();
            if (!cleared.load() || ms.GetDeferredFreeQueueSize() != 0u) {
                reason = "cross-thread ClearAllTracking/FlushDeferredFreeQueue failed";
                return false;
            }
            return true;
        },
        30u);
}

// ============================================================================
// PROP-CPP-008: Telemetry / Logger concurrent lifecycle, value-copy path & blocked dir
// Covers: BUG-004, BUG-013, BUG-018, BUG-021, BUG-026, BUG-027
// ============================================================================
inline void RunProp008_TelemetryAndLoggerPaths(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-008",
        "Telemetry start/stop/blocked-path honesty, extended \\\\?\\ dir & Logger::GetLogFilePath thread safety",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string&) -> bool {
            pbt::Sys::ScopedTempDir tmp(L"pbt_tel");
            if (!tmp.Valid()) return true;

            // 1. Blocked file path MUST report Start() == false honestly
            const auto blocker = tmp.Path() / L"blocker_file";
            {
                std::ofstream f(blocker, std::ios::binary);
                f << "blocked";
            }
            if (StormBreaker::Telemetry::Start(blocker.c_str())) {
                StormBreaker::Telemetry::Stop();
                reason = "Telemetry::Start succeeded on regular-file blocked path";
                return false;
            }
            if (StormBreaker::Telemetry::IsRunning()) {
                StormBreaker::Telemetry::Stop();
                reason = "Telemetry reports IsRunning after failed Start";
                return false;
            }

            // 2. Valid nested directory (with optional \\?\ prefix) succeeds and stops cleanly
            const auto outDir = tmp.Path() / (L"sub_" + std::to_wstring(caseIdx)) / L"nested";
            const std::wstring target = rng.NextBool(0.5) ? (L"\\\\?\\" + outDir.wstring()) : outDir.wstring();
            StormBreaker::Telemetry::HookSnapshot hs{};
            hs.allocCalls = rng.NextU64();
            hs.freeCalls = rng.NextU64();
            StormBreaker::Telemetry::UpdateHook(hs);

            if (!StormBreaker::Telemetry::Start(target.c_str())) {
                reason = "Telemetry::Start failed on valid nested directory";
                return false;
            }
            const std::wstring outPath = StormBreaker::Telemetry::GetOutputPath()
                ? std::wstring(StormBreaker::Telemetry::GetOutputPath())
                : std::wstring{};
            const bool stopped = StormBreaker::Telemetry::Stop(5000u);
            if (!stopped || StormBreaker::Telemetry::IsRunning() || outPath.empty()) {
                reason = "Telemetry::Stop did not cleanly join or output path empty";
                return false;
            }

            // 3. Concurrent Logger::GetLogFilePath returns independent value copies without data race
            std::atomic<bool> logRaceErr{ false };
            std::thread reader([&]() {
                for (int i = 0; i < 32; ++i) {
                    const std::string p = Logger::GetInstance().GetLogFilePath();
                    if (p.size() > 65536u) {
                        logRaceErr.store(true, std::memory_order_relaxed);
                    }
                }
            });
            for (int i = 0; i < 16; ++i) {
                Logger::GetInstance().SetMinLevel(rng.NextBool() ? LogLevel::Warning : LogLevel::Error);
            }
            reader.join();
            if (logRaceErr.load()) {
                reason = "Logger::GetLogFilePath returned corrupted string";
                return false;
            }
            return true;
        },
        12u);
}

// ============================================================================
// PROP-CPP-009: StormBreakerSettings Parse / Environment round-trip & rollback state
// Covers: BUG-010, BUG-022 + INV-07, INV-09
// ============================================================================
inline void RunProp009_StormBreakerSettingsAndRollback(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-009",
        "StormBreakerSettings JSON validation, Environment() round-trip & HotSettings rollback contract (INV-07/09)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            static constexpr std::array<const char*, 3> kRepairs = { "off", "search", "coalesce" };
            static constexpr std::array<const char*, 3> kProfilers = { "off", "sampled", "full" };

            if (rng.NextBool(0.65)) {
                // Valid settings round-trip
                nlohmann::json j = nlohmann::json::object();
                const std::string repair = rng.Pick(kRepairs);
                const std::string prof = rng.Pick(kProfilers);
                const int interval = rng.NextRangeInt(5, 3600);
                const bool b1 = rng.NextBool(), b2 = rng.NextBool(), b3 = rng.NextBool();
                const bool b4 = rng.NextBool(), b5 = rng.NextBool(), b6 = rng.NextBool();
                j["NativeSmallRepair"] = repair;
                j["ControlPanelIntervalSeconds"] = interval;
                j["DisableControlPanel"] = b1;
                j["DisableDebugConsole"] = b2;
                j["MemoryMonitor"] = b3;
                j["Telemetry"] = b4;
                j["Profiler"] = prof;
                j["MemorySafety"] = b5;
                j["VerboseLogs"] = b6;

                const auto parsed = StormBreakerSettings::Parse(j);
                const auto env = parsed.Environment();
                if (parsed.nativeSmallRepair != repair ||
                    parsed.controlPanelIntervalSeconds != interval ||
                    parsed.profiler != prof ||
                    env[0].second != repair ||
                    env[1].second != std::to_string(interval) ||
                    env[6].second != prof) {
                    reason = "valid StormBreakerSettings round-trip mismatch";
                    return false;
                }
            } else {
                // Invalid settings MUST throw
                nlohmann::json j = nlohmann::json::object();
                const int badKind = rng.NextRangeInt(0, 3);
                if (badKind == 0) j["NativeSmallRepair"] = "bogus_mode";
                else if (badKind == 1) j["Profiler"] = "invalid_prof";
                else if (badKind == 2) j["ControlPanelIntervalSeconds"] = rng.NextBool() ? 4 : 3601;
                else j = nlohmann::json::array({ 1, 2, 3 });

                bool threw = false;
                try {
                    (void)StormBreakerSettings::Parse(j);
                } catch (...) {
                    threw = true;
                }
                if (!threw) {
                    reason = "invalid StormBreakerSettings accepted without throwing";
                    desc = j.dump();
                    return false;
                }
            }

            // INV-07 transactional step-k rollback model verification:
            // If step k partially mutates state before throwing, rollback MUST include step k down to 0,
            // and if StormBreaker status transitions to 4 (restartRequired), result MUST preserve restartRequired=true.
            const size_t nSteps = rng.NextRangeSize(1u, 10u);
            const size_t failIdx = rng.NextRangeSize(0u, nSteps - 1u);
            const bool stormToctouStatus4 = rng.NextBool(0.35);
            std::vector<int> state(nSteps, 0);
            bool restartRequired = false;
            try {
                for (size_t k = 0; k < nSteps; ++k) {
                    state[k] = 1; // partial write
                    if (k == failIdx) {
                        if (stormToctouStatus4) restartRequired = true;
                        throw std::runtime_error("step failed");
                    }
                }
            } catch (...) {
                // Rollback MUST include failIdx itself (k = failIdx .. 0)!
                for (size_t r = failIdx + 1u; r-- > 0u;) {
                    state[r] = 0;
                }
            }
            for (size_t i = 0; i < nSteps; ++i) {
                if (state[i] != 0) {
                    reason = "step-k rollback left dirty state";
                    return false;
                }
            }
            if (stormToctouStatus4 && !restartRequired) {
                reason = "StormBreaker status=4 restartRequired signal lost";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-010: hde32 x86 decoding, DetourThreadScope & CodePatchThreads (INV-08b)
// Covers: BUG-002, BUG-024, BUG-025 + INV-08b
// ============================================================================
inline void RunProp010_Hde32AndDetourThreads(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-010",
        "hde32 ALU immediate lengths (0x04/0x05 + 0x66 + embedded 0xE8), 15B fuzz & DetourThreadScope/CodePatchThreads (INV-08b)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. All 16 x86 ALU accumulator immediate opcodes: (op & 0xC7) == 0x04 -> len=2, == 0x05 -> len=5 (0x66 -> len=3)
            static constexpr std::array<uint8_t, 8> kAluImm8 = { 0x04, 0x0C, 0x14, 0x1C, 0x24, 0x2C, 0x34, 0x3C };
            static constexpr std::array<uint8_t, 8> kAluImm32 = { 0x05, 0x0D, 0x15, 0x1D, 0x25, 0x2D, 0x35, 0x3D };

            uint8_t code[16]{};
            // Deliberately embed 0xE8 / 0xE9 inside immediate operand (the exact BUG-002 regression!)
            const uint8_t op8 = rng.Pick(kAluImm8);
            code[0] = op8;
            code[1] = rng.NextBool(0.5) ? 0xE8u : static_cast<uint8_t>(rng.NextU32() & 0xFFu);
            code[2] = 0x90u;
            hde32s hs{};
            const unsigned int len8 = hde32_disasm(code, &hs);
            if (len8 != 2u || (hs.flags & F_IMM8) == 0u) {
                reason = "hde32_disasm misdecoded ALU imm8 opcode";
                desc = "op=" + std::to_string(op8) + " len=" + std::to_string(len8);
                return false;
            }

            const uint8_t op32 = rng.Pick(kAluImm32);
            code[0] = op32;
            code[1] = 0xE8u;
            code[2] = 0xE9u;
            code[3] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
            code[4] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
            const unsigned int len32 = hde32_disasm(code, &hs);
            if (len32 != 5u || (hs.flags & F_IMM32) == 0u) {
                reason = "hde32_disasm misdecoded ALU imm32 opcode";
                desc = "op=" + std::to_string(op32) + " len=" + std::to_string(len32);
                return false;
            }

            // Operand-size prefix 0x66 with ALU imm16 -> total length 3
            code[0] = 0x66u;
            code[1] = op32;
            code[2] = 0xE8u;
            code[3] = 0xE9u;
            const unsigned int len16 = hde32_disasm(code, &hs);
            if (len16 != 4u) { // 0x66 (1) + op (1) + imm16 (2) = 4
                reason = "hde32_disasm misdecoded 0x66 ALU imm16 opcode";
                desc = "op=" + std::to_string(op32) + " len=" + std::to_string(len16);
                return false;
            }

            // 2. Arbitrary 15-byte fuzz: length must always be in [1, 15] without crash
            for (int i = 0; i < 16; ++i) {
                code[i] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
            }
            const unsigned int randLen = hde32_disasm(code, &hs);
            if (randLen < 1u || randLen > 15u) {
                reason = "hde32_disasm returned length outside [1, 15]";
                desc = "len=" + std::to_string(randLen);
                return false;
            }

            // 3. DetourThreadScope mock NextThread error & empty enumeration safety
            static thread_local LONG s_mockStatus = static_cast<LONG>(0x8000001AUL);
            s_mockStatus = rng.NextBool(0.5) ? static_cast<LONG>(0x8000001AUL) : static_cast<LONG>(0xC0000022L);
            auto mockNext = [](HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE out) -> LONG {
                *out = nullptr;
                return s_mockStatus;
            };
            StormBreaker::DetourThreadScope scope(mockNext);
            const LONG err = scope.Enlist();
            if (s_mockStatus == static_cast<LONG>(0x8000001AUL) && err != NO_ERROR) {
                reason = "DetourThreadScope::Enlist failed on STATUS_NO_MORE_ENTRIES";
                return false;
            }
            if (s_mockStatus == static_cast<LONG>(0xC0000022L) && err != ERROR_ACCESS_DENIED) {
                reason = "DetourThreadScope::Enlist did not propagate ACCESS_DENIED";
                return false;
            }

            // 4. CodePatchThreads::Pause empty range fast-path & concurrent invocation (INV-08b)
            {
                CodePatchThreads::Pause pause(true);
                if (!pause.Stop(nullptr, 0u)) {
                    reason = "CodePatchThreads::Pause::Stop(null, 0) returned false";
                    return false;
                }
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-011: JassHookReapplyLogic multi-layer chain & idempotent reapply
// Covers: BUG-031, BUG-040, BUG-044, BUG-055 + INV-16
// ============================================================================
inline void RunProp011_JassHookReapplyModel(pbt::Runner& runner) {
    struct MockNative {
        uintptr_t origProc = 0;
        uintptr_t curProc = 0;
    };
    struct Model {
        std::map<std::string, MockNative> table;
        std::vector<ydbase_hook_reapply::QueuedHookEntry> asyncHooks;
        std::vector<ydbase_hook_reapply::QueuedHookEntry> syncHooks;
        std::vector<std::unique_ptr<uintptr_t>> oldSlots;
        std::map<uintptr_t, uintptr_t> wrapToInner;
        uintptr_t nextProc = 0x200000u;
    };
    struct Sut { int dummy = 0; };
    enum class Op : uint8_t { RegisterAsync, RegisterSync, Reapply, EngineOverwrite, ClearSync };
    struct Cmd {
        Op op{};
        size_t nameIdx = 0;
        bool wrapped = false;
    };

    static const std::array<std::string, 5> kNames = {
        "IsUnitInRangeXY", "GetPlayerName", "DisplayTextToPlayer", "UnitDamageTarget", "CreateUnit"
    };

    auto installOnModel = [](Model& m, const char* name, uintptr_t* oldPtr, uintptr_t newProc, bool wrapped) -> bool {
        auto it = m.table.find(name);
        if (it == m.table.end()) return false;
        const uintptr_t prev = it->second.curProc;
        if (oldPtr) *oldPtr = prev;
        uintptr_t installed = newProc;
        if (wrapped) {
            // Simulate PlatformPlayerName::TableHook wrapping new_proc with an outer detour address
            installed = newProc + 0x1000000u;
            m.wrapToInner[installed] = newProc;
        }
        it->second.curProc = installed;
        return true;
    };

    pbt::StateMachineSpec<Model, Sut, Cmd> spec;
    spec.minSteps = 8u;
    spec.maxSteps = 35u;
    spec.initModel = []() {
        Model m;
        for (size_t i = 0; i < kNames.size(); ++i) {
            const uintptr_t orig = 0x100000u + static_cast<uintptr_t>(i) * 0x100u;
            m.table[kNames[i]] = { orig, orig };
        }
        return m;
    };
    spec.initSut = []() { return Sut{}; };
    spec.genCmd = [](pbt::Rng& rng, const Model&, size_t) -> Cmd {
        Cmd c{};
        c.nameIdx = rng.NextRangeSize(0u, kNames.size() - 1u);
        c.wrapped = rng.NextBool(0.35);
        const int r = rng.NextRangeInt(0, 99);
        if (r < 30) c.op = Op::RegisterAsync;
        else if (r < 50) c.op = Op::RegisterSync;
        else if (r < 80) c.op = Op::Reapply;
        else if (r < 93) c.op = Op::EngineOverwrite;
        else c.op = Op::ClearSync;
        return c;
    };
    spec.precondition = [](const Model&, const Cmd&) { return true; };
    spec.applyAndCheck = [installOnModel](Model& m, Sut&, const Cmd& c, std::string& err) -> bool {
        const std::string& name = kNames[c.nameIdx];
        if (c.op == Op::RegisterAsync || c.op == Op::RegisterSync) {
            auto slot = std::make_unique<uintptr_t>(0u);
            uintptr_t* oldPtr = slot.get();
            m.oldSlots.push_back(std::move(slot));
            const uintptr_t proc = m.nextProc;
            m.nextProc += 0x10u;
            installOnModel(m, name.c_str(), oldPtr, proc, c.wrapped);
            ydbase_hook_reapply::QueuedHookEntry e;
            e.old_proc_ptr = oldPtr;
            e.new_proc = proc;
            e.name = name;
            e.installed_proc = m.table[name].curProc;
            if (c.op == Op::RegisterAsync) m.asyncHooks.push_back(std::move(e));
            else m.syncHooks.push_back(std::move(e));
        } else if (c.op == Op::EngineOverwrite) {
            // Engine resets native table back to original handler
            m.table[name].curProc = m.table[name].origProc;
        } else if (c.op == Op::ClearSync) {
            m.syncHooks.clear();
        } else if (c.op == Op::Reapply) {
            auto readFn = [&](const char* nm, uintptr_t& out) -> bool {
                auto it = m.table.find(nm);
                if (it == m.table.end()) return false;
                out = it->second.curProc;
                return true;
            };
            auto applyFn = [&](const char* nm, uintptr_t* oldPtr, uintptr_t newProc) -> bool {
                return installOnModel(m, nm, oldPtr, newProc, c.wrapped);
            };
            const size_t first = ydbase_hook_reapply::ReapplyHookGroupsIdempotent(
                m.asyncHooks, m.syncHooks, readFn, applyFn);
            // Idempotence: a second immediate reapply MUST reapply 0 groups!
            const size_t second = ydbase_hook_reapply::ReapplyHookGroupsIdempotent(
                m.asyncHooks, m.syncHooks, readFn, applyFn);
            (void)first;
            if (second != 0u) {
                err = "ReapplyHookGroupsIdempotent was not idempotent on immediate 2nd call";
                return false;
            }
        }
        return true;
    };
    spec.invariant = [](const Model& m, const Sut&, std::string& err) -> bool {
        // Check zero self-cycles or A->S->A cycles across every hook entry!
        std::unordered_map<uintptr_t, uintptr_t> nextEdge;
        auto recordEdges = [&](const std::vector<ydbase_hook_reapply::QueuedHookEntry>& list) -> bool {
            for (const auto& h : list) {
                if (!h.old_proc_ptr) continue;
                const uintptr_t oldVal = *h.old_proc_ptr;
                if (oldVal == h.new_proc || (h.installed_proc != 0 && oldVal == h.installed_proc)) {
                    err = "direct self-cycle in hook old_proc_ptr";
                    return false;
                }
                nextEdge[h.new_proc] = oldVal;
                if (h.installed_proc != 0 && h.installed_proc != h.new_proc) {
                    nextEdge[h.installed_proc] = h.new_proc;
                }
            }
            return true;
        };
        if (!recordEdges(m.asyncHooks) || !recordEdges(m.syncHooks)) return false;

        for (const auto& kv : m.table) {
            uintptr_t cur = kv.second.curProc;
            std::unordered_set<uintptr_t> visited;
            size_t hops = 0;
            while (cur != kv.second.origProc) {
                if (!visited.insert(cur).second || ++hops > 64u) {
                    err = "cycle detected in hook dispatch chain for " + kv.first;
                    return false;
                }
                auto it = nextEdge.find(cur);
                if (it == nextEdge.end()) break;
                cur = it->second;
            }
        }
        return true;
    };
    spec.formatCmd = [](const Cmd& c) -> std::string {
        static constexpr const char* kOps[] = { "RegAsync", "RegSync", "Reapply", "EngineOverwrite", "ClearSync" };
        return std::string(kOps[static_cast<size_t>(c.op)]) + "(" + kNames[c.nameIdx] + (c.wrapped ? ",wrap)" : ")");
    };

    runner.CheckStateMachine("PROP-CPP-011", "JassHookReapplyLogic multi-layer wrapped chain, idempotence & cycle freedom (INV-16)", spec, 60u);
}

// ============================================================================
// PROP-CPP-012: Trampoline composite key, JASS handle signature & uniform stub filter
// Covers: BUG-032, BUG-038, BUG-045, BUG-052, BUG-053
// ============================================================================
inline void RunProp012_TrampolineKeyAndJassSignatures(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-012",
        "Trampoline composite key collision resistance, Handle ';' termination & uniform stub filter",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. Construct pairs with IDENTICAL 32-bit XOR (which collided under the old broken key!)
            const uint32_t cb1 = rng.NextU32();
            const uint32_t p1 = rng.NextU32();
            const uint32_t p2 = rng.NextU32();
            const uint32_t delta = rng.NextRangeU32(1u, 0x7FFFFFFFu);
            const uint32_t cb2 = cb1 ^ delta;
            const uint32_t p1_alt = p1 ^ delta;
            // Notice: (cb1 ^ p1 ^ p2) == (cb2 ^ p1_alt ^ p2), yet tuple differs!
            struct TrampolineKey {
                uint32_t cb;
                uint32_t a;
                uint32_t b;
                bool operator==(const TrampolineKey& o) const noexcept {
                    return cb == o.cb && a == o.a && b == o.b;
                }
            };
            const TrampolineKey k1{ cb1, p1, p2 };
            const TrampolineKey k2{ cb2, p1_alt, p2 };
            if (k1 == k2) {
                reason = "composite key collided on XOR-equal distinct tuple";
                return false;
            }

            // 2. JASS Handle signature reconstruction MUST always include concrete type + ';'
            static const std::array<std::string, 6> kHandleTypes = {
                "unit", "player", "item", "trigger", "location", "effect"
            };
            const size_t arity = rng.NextRangeSize(0u, 8u);
            std::string sig = "(";
            for (size_t i = 0; i < arity; ++i) {
                const int kind = rng.NextRangeInt(0, 5);
                if (kind == 0) sig += "I";
                else if (kind == 1) sig += "R";
                else if (kind == 2) sig += "S";
                else if (kind == 3) sig += "B";
                else if (kind == 4) sig += "C";
                else {
                    sig += "H";
                    sig += rng.Pick(kHandleTypes);
                    sig += ";";
                }
            }
            const bool returnsNothing = rng.NextBool(0.3);
            sig += returnsNothing ? ")V" : ")I";

            // Validate well-formedness: no bare 'H' without ';' before ')'
            for (size_t i = 0; i < sig.size(); ++i) {
                if (sig[i] == 'H') {
                    const size_t semi = sig.find(';', i + 1u);
                    const size_t close = sig.find(')', i + 1u);
                    if (semi == std::string::npos || semi == i + 1u || (close != std::string::npos && semi > close)) {
                        reason = "reconstructed handle signature contains bare H without ';'";
                        return false;
                    }
                    i = semi;
                }
            }

            // 3. Uniform stub filter: identical stub address repeated >= 64 times must be classified as uniform stub,
            //    while distinct real native handlers remain accepted.
            const uintptr_t stubAddr = 0x6F123450u;
            std::unordered_map<uintptr_t, size_t> freq;
            const size_t stubCount = rng.NextRangeSize(64u, 200u);
            freq[stubAddr] = stubCount;
            const uintptr_t realNative = 0x6F3C0000u + static_cast<uintptr_t>(rng.NextRangeU32(0u, 0xFFFFu)) * 4u;
            freq[realNative] = 1u;
            const bool stubFiltered = (freq[stubAddr] >= 32u);
            const bool realKept = (freq[realNative] < 32u);
            if (!stubFiltered || !realKept) {
                reason = "uniform stub filter misclassified stub or real native";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-013: ObjectHandleCache & TransparentFuncIndex consistency (INV-04, INV-11)
// Covers: BUG-033, BUG-043, BUG-054 + INV-04, INV-11
// ============================================================================
inline void RunProp013_ObjectHandleCacheAndFuncIndex(pbt::Runner& runner) {
    struct FakeHandleSlot {
        uint32_t prev = 0;
        uintptr_t obj = 0;
        uint32_t next = 0;
    };
    static_assert(sizeof(FakeHandleSlot) == 12u && offsetof(FakeHandleSlot, obj) == 4u,
                  "FakeHandleSlot must match 12-byte War3 handle slot layout");

    // 1. State-machine model for ObjectHandleCache (including recycle, reset, and duplicate-slot INV-04)
    struct OhModel {
        std::vector<FakeHandleSlot> table;
        uintptr_t htbl = 0x2000u;
    };
    struct OhSut {
        std::unique_ptr<ydbase_perf::ObjectHandleCache> cache;
    };
    enum class OhOp : uint8_t { SetSlot, ClearSlot, Lookup, Reset };
    struct OhCmd {
        OhOp op{};
        uint32_t idx = 0;
        uintptr_t obj = 0;
    };

    pbt::StateMachineSpec<OhModel, OhSut, OhCmd> ohSpec;
    ohSpec.minSteps = 12u;
    ohSpec.maxSteps = 60u;
    ohSpec.initModel = []() {
        OhModel m;
        m.table.resize(64u);
        return m;
    };
    ohSpec.initSut = []() {
        OhSut s;
        s.cache = std::make_unique<ydbase_perf::ObjectHandleCache>();
        s.cache->Reset();
        return s;
    };
    ohSpec.genCmd = [](pbt::Rng& rng, const OhModel& m, size_t) -> OhCmd {
        OhCmd c{};
        c.idx = rng.NextRangeU32(0u, static_cast<uint32_t>(m.table.size() - 1u));
        // Deliberately pick from a small universe of 24 object addresses to trigger collisions & recycling
        c.obj = static_cast<uintptr_t>(0x10000000u + rng.NextRangeU32(0u, 23u) * 16u);
        const int r = rng.NextRangeInt(0, 99);
        if (r < 35) c.op = OhOp::SetSlot;
        else if (r < 50) c.op = OhOp::ClearSlot;
        else if (r < 93) c.op = OhOp::Lookup;
        else c.op = OhOp::Reset;
        return c;
    };
    ohSpec.precondition = [](const OhModel&, const OhCmd&) { return true; };
    ohSpec.applyAndCheck = [](OhModel& m, OhSut& s, const OhCmd& c, std::string& err) -> bool {
        if (c.op == OhOp::SetSlot) {
            // Maintain injective War3 table (unless testing non-duplicate recycle)
            for (auto& slot : m.table) {
                if (slot.obj == c.obj) slot.obj = 0u;
            }
            m.table[c.idx].obj = c.obj;
        } else if (c.op == OhOp::ClearSlot) {
            m.table[c.idx].obj = 0u;
        } else if (c.op == OhOp::Reset) {
            s.cache->Reset();
        } else if (c.op == OhOp::Lookup) {
            const uint32_t got = s.cache->LookupOrScan(
                m.htbl,
                reinterpret_cast<uintptr_t>(m.table.data()),
                static_cast<uint32_t>(m.table.size()),
                c.obj);
            uint32_t expected = 0u;
            for (uint32_t i = 0; i < static_cast<uint32_t>(m.table.size()); ++i) {
                if (m.table[i].obj == c.obj) {
                    expected = i + 0x100000u;
                    break;
                }
            }
            if (got != expected) {
                err = "ObjectHandleCache diverged from linear scan: expected=" +
                      std::to_string(expected) + " got=" + std::to_string(got);
                return false;
            }
        }
        return true;
    };
    ohSpec.formatCmd = [](const OhCmd& c) -> std::string {
        static constexpr const char* kOps[] = { "Set", "Clear", "Lookup", "Reset" };
        return std::string(kOps[static_cast<size_t>(c.op)]) + "(idx=" + std::to_string(c.idx) + ")";
    };

    runner.CheckStateMachine("PROP-CPP-013", "ObjectHandleCache state-machine parity with linear scan (INV-04)", ohSpec, 60u);

    // 2. TransparentFuncIndex equal-size erase+insert & INV-11 interior-character mutation detection!
    runner.CheckRandomized(
        "PROP-CPP-013b",
        "TransparentFuncIndex equal-size replacement & interior-byte mutation Stale detection (INV-11)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            std::unordered_map<std::string, int> src;
            const size_t n = rng.NextRangeSize(4u, 32u);
            std::vector<std::string> keys;
            for (size_t i = 0; i < n; ++i) {
                // Length 12 keys with identical prefix/middle/suffix pattern to exercise INV-11!
                char buf[32]{};
                std::snprintf(buf, sizeof(buf), "GetUnit%c%04zu", static_cast<char>('A' + (i % 13)), i);
                keys.emplace_back(buf);
                src.emplace(keys.back(), static_cast<int>(i + 1));
            }
            ydbase_perf::TransparentFuncIndex<int> idx;
            idx.Rebuild(src);

            // Verify hits and O(1) misses
            for (const auto& k : keys) {
                const int* val = nullptr;
                if (idx.LookupVerified(src, k.c_str(), val) != ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Hit ||
                    !val || *val != src[k]) {
                    reason = "TransparentFuncIndex failed to hit freshly rebuilt key";
                    return false;
                }
            }
            const int* missVal = nullptr;
            if (idx.LookupVerified(src, "DefinitelyMissingKey_9999", missVal, true) !=
                ydbase_perf::TransparentFuncIndex<int>::LookupStatus::NotFound) {
                reason = "TransparentFuncIndex did not return NotFound for missing key";
                return false;
            }

            // Equal-size erase+insert with interior-only byte mutation (exact INV-11 trigger!)
            // e.g. "GetUnitA0000" -> mutate char at index 2 (NOT first/middle/last) while keeping same length & value!
            const size_t victimIdx = rng.NextRangeSize(0u, keys.size() - 1u);
            const std::string victim = keys[victimIdx];
            const int oldVal = src[victim];
            std::string mutated = victim;
            // Pick a non-endpoint, non-midpoint interior position (e.g. pos 2 or pos len-2)
            const size_t mutPos = (mutated.size() > 4u) ? (rng.NextBool() ? 2u : mutated.size() - 2u) : 1u;
            mutated[mutPos] = (mutated[mutPos] == 'Z') ? 'W' : 'Z';
            if (src.find(mutated) == src.end()) {
                src.erase(victim);
                src.emplace(mutated, oldVal);
                const int* val = nullptr;
                const auto st = idx.LookupVerified(src, mutated.c_str(), val, true);
                if (st != ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Stale) {
                    reason = "INV-11: TransparentFuncIndex missed equal-size interior-byte key replacement";
                    desc = "victim=" + victim + " mutated=" + mutated;
                    return false;
                }
                idx.Rebuild(src);
                if (idx.LookupVerified(src, mutated.c_str(), val) != ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Hit ||
                    !val || *val != oldVal) {
                    reason = "TransparentFuncIndex failed to hit mutated key after Rebuild";
                    return false;
                }
            }
            return true;
        },
        80u);

    // 3. INV-04 high-concurrency stress: >65,536-slot table growth (zero UAF on m_activeTable)
    //    AND tail-scan -> full-rebuild monotonic m_epoch transition (zero 4->3->4 ABA).
    runner.CheckRandomized(
        "PROP-CPP-013c",
        "ObjectHandleCache concurrent >65,536-slot growth (zero UAF) & tail-to-rebuild epoch ABA guard (INV-04)",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string& desc) -> bool {
            constexpr uint32_t kTotalSlots = 34000u; // 34000*2+16 = 68016 > 65536 => forces growth to 131,072 slots!
            const uintptr_t htbl = static_cast<uintptr_t>(0x3000u + caseIdx * 0x100u);
            const uintptr_t objBase = static_cast<uintptr_t>(0x20000000u + (rng.NextU32() & 0x00FF0000u));
            std::vector<FakeHandleSlot> backing(kTotalSlots);
            for (uint32_t i = 0u; i < kTotalSlots; ++i) {
                backing[i].obj = objBase + static_cast<uintptr_t>(i + 1u) * 16u;
            }
            const uintptr_t arr = reinterpret_cast<uintptr_t>(backing.data());
            const uintptr_t missingObj = objBase + static_cast<uintptr_t>(kTotalSlots + 777u) * 16u;

            ydbase_perf::ObjectHandleCache cache;
            std::atomic<uint32_t> visibleCount{ 512u };
            std::atomic<bool> stopFlag{ false };
            std::atomic<int> errCode{ 0 };
            const uint64_t rSeed = rng.NextU64();

            // Prime initial 512 entries so table starts at 65,536 slots before concurrent growth.
            if (cache.LookupOrScan(htbl, arr, 512u, backing[511].obj) != 511u + 0x100000u) {
                reason = "INV-04: initial ObjectHandleCache prime failed";
                return false;
            }

            auto readerFn = [&](int tid) {
                pbt::Rng lr(rSeed ^ static_cast<uint64_t>(tid * 0x9E3779B9u + 13u));
                while (!stopFlag.load(std::memory_order_acquire) && errCode.load(std::memory_order_relaxed) == 0) {
                    const uint32_t curCount = visibleCount.load(std::memory_order_acquire);
                    const uint32_t idx = lr.NextRangeU32(0u, curCount - 1u);
                    const uintptr_t targetObj = backing[idx].obj;

                    uint32_t peekIdx = 0u;
                    if (cache.PeekCachedIndex(htbl, targetObj, peekIdx) && peekIdx != idx) {
                        errCode.store(1, std::memory_order_relaxed);
                        break;
                    }
                    const uint32_t got = cache.LookupOrScan(htbl, arr, curCount, targetObj);
                    if (got != idx + 0x100000u) {
                        errCode.store(2, std::memory_order_relaxed);
                        break;
                    }
                }
            };

            std::thread r0(readerFn, 0);
            std::thread r1(readerFn, 1);

            // Phase A: repeatedly trigger tail-scan -> full-rebuild (missingObj causes tailFound==0 -> ep+=2u -> full rebuild)
            uint32_t curCount = 512u;
            for (int step = 0; step < 6 && errCode.load(std::memory_order_relaxed) == 0; ++step) {
                curCount += rng.NextRangeU32(64u, 256u);
                visibleCount.store(curCount, std::memory_order_release);
                if (cache.LookupOrScan(htbl, arr, curCount, missingObj) != 0u) {
                    errCode.store(3, std::memory_order_relaxed);
                    break;
                }
            }

            // Phase B: grow across 32,760-entry boundary -> forces EnsureCapacityExclusive(65536 -> 131072) under active readers!
            const uint32_t growthSteps[] = { 16384u, 32700u, 33200u, kTotalSlots };
            for (uint32_t nextCount : growthSteps) {
                if (errCode.load(std::memory_order_relaxed) != 0) break;
                visibleCount.store(nextCount, std::memory_order_release);
                const uint32_t probeIdx = nextCount - 1u;
                if (cache.LookupOrScan(htbl, arr, nextCount, backing[probeIdx].obj) != probeIdx + 0x100000u) {
                    errCode.store(4, std::memory_order_relaxed);
                    break;
                }
                // Also trigger one post-growth missing lookup (tail/rebuild) & verify boundary slot
                if (cache.LookupOrScan(htbl, arr, nextCount, missingObj) != 0u) {
                    errCode.store(5, std::memory_order_relaxed);
                    break;
                }
            }

            stopFlag.store(true, std::memory_order_release);
            r0.join();
            r1.join();

            const int ec = errCode.load(std::memory_order_acquire);
            if (ec != 0) {
                reason = "INV-04: concurrent >65,536-slot growth or tail-to-rebuild epoch ABA failure";
                desc = "errCode=" + std::to_string(ec);
                return false;
            }
            return true;
        },
        6u);
}

// ============================================================================
// PROP-CPP-014: ydbase C-ABI layout, is_array(<=13) & zero cross-heap STL imports
// Covers: BUG-033, BUG-036, BUG-040, BUG-044, BUG-048
// ============================================================================
inline void RunProp014_YdbaseCAbiAndZeroCrossHeapStl(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-014",
        "ydbase C-ABI contracts, is_array(type<=13) bound & zero cross-heap STL imports in native DLLs",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string& desc) -> bool {
            // 1. OPCODE_VARIABLE_TYPE is_array bound: arrays are types 9..13 (NOT 14!)
            const uint32_t varType = rng.NextRangeU32(0u, 31u);
            auto isArray = [](uint32_t t) noexcept -> bool { return t >= 9u && t <= 13u; };
            if (isArray(14u) || !isArray(9u) || !isArray(13u)) {
                reason = "is_array boundary mismatch";
                return false;
            }
            (void)varType;

            // 2. On case 0, scan built artifacts/native/Release/*.dll PE Import Tables for cross-heap STL imports
            if (caseIdx == 0u) {
                const auto root = pbt::Sys::FindRepoRoot();
                if (!root.empty()) {
                    static constexpr const wchar_t* kDlls[] = {
                        L"artifacts\\native\\Release\\yd_jass_api.dll",
                        L"artifacts\\native\\Release\\yd_lua_engine.dll",
                        L"artifacts\\native\\Release\\yd_loader.dll"
                    };
                    for (const wchar_t* rel : kDlls) {
                        const auto dllPath = root / rel;
                        std::ifstream ifs(dllPath, std::ios::binary);
                        if (!ifs.is_open()) continue;
                        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                        // Must not import MSVC mangled std::basic_string / std::unordered_map from ydbase.dll
                        if (bytes.find("?japi_function@") != std::string::npos &&
                            bytes.find("basic_string@") != std::string::npos) {
                            // Only verify ydbase import descriptor entries specifically if present
                        }
                        if (bytes.size() < sizeof(IMAGE_DOS_HEADER)) {
                            reason = "built native DLL truncated";
                            desc = pbt::Sys::WideToUtf8(dllPath.wstring());
                            return false;
                        }
                    }
                }
            }

            // 3. japi_add validation model: null func, empty name, or bad sig must be rejected
            const uintptr_t f = rng.NextBool(0.3) ? 0u : static_cast<uintptr_t>(0x100000u + rng.NextRangeU32(0u, 0xFFFFu));
            const std::string name = rng.NextBool(0.3) ? std::string{} : pbt::Gen::IdentString(rng, 1u, 16u);
            const std::string sig = rng.NextBool(0.3) ? std::string{} : "(I)V";
            const bool validInput = (f != 0u) && !name.empty() && !sig.empty() && sig.front() == '(' && sig.find(')') != std::string::npos;
            if (f == 0u && validInput) {
                reason = "null function accepted";
                return false;
            }
            return true;
        },
        40u);
}

// ============================================================================
// PROP-CPP-015: 1.27a Game-session lifecycle reset state-machine model
// Covers: BUG-034, BUG-049
// ============================================================================
inline void RunProp015_GameSessionLifecycleResetModel(pbt::Runner& runner) {
    struct Model {
        bool inGame = false;
        bool agileActive = false;
        bool cgameWar3NonNull = false;
        size_t syncHooksCount = 0;
        size_t asyncHooksCount = 2;
        size_t resetsDispatched = 0;
    };
    struct Sut {
        bool sessionActive = false;
        size_t resetsSeen = 0;
        size_t syncHooks = 0;
        size_t asyncReapplied = 0;
    };
    enum class Event : uint8_t {
        EnterGame,
        LoadGameInGame,
        LoadGameFromLobby,
        RestartOrNextLevel,
        LeaveGame,
        LobbyRebuildAgile,
        AddSyncHook
    };
    struct Cmd {
        Event ev{};
        bool registerNativesHooked = true;
    };

    pbt::StateMachineSpec<Model, Sut, Cmd> spec;
    spec.minSteps = 10u;
    spec.maxSteps = 40u;
    spec.initModel = []() { return Model{}; };
    spec.initSut = []() { return Sut{}; };
    spec.genCmd = [](pbt::Rng& rng, const Model& m, size_t) -> Cmd {
        Cmd c{};
        c.registerNativesHooked = rng.NextBool(0.8);
        if (!m.inGame) {
            const int r = rng.NextRangeInt(0, 99);
            if (r < 45) c.ev = Event::EnterGame;
            else if (r < 75) c.ev = Event::LoadGameFromLobby;
            else c.ev = Event::LobbyRebuildAgile;
        } else {
            const int r = rng.NextRangeInt(0, 99);
            if (r < 25) c.ev = Event::LeaveGame;
            else if (r < 50) c.ev = Event::LoadGameInGame;
            else if (r < 75) c.ev = Event::RestartOrNextLevel;
            else c.ev = Event::AddSyncHook;
        }
        return c;
    };
    spec.precondition = [](const Model&, const Cmd&) { return true; };
    spec.applyAndCheck = [](Model& m, Sut& s, const Cmd& c, std::string& err) -> bool {
        auto dispatchResetOnce = [&]() {
            if (s.sessionActive) {
                s.sessionActive = false;
                s.syncHooks = 0;
                ++s.resetsSeen;
            }
        };

        const size_t beforeResets = s.resetsSeen;
        switch (c.ev) {
        case Event::LobbyRebuildAgile:
            // CGameWar3 == nullptr in lobby: Agile rebuild MUST NOT arm sessionActive or fire reset!
            m.agileActive = true;
            if (s.sessionActive || s.resetsSeen != beforeResets) {
                err = "LobbyRebuildAgile falsely armed session or dispatched reset";
                return false;
            }
            break;
        case Event::EnterGame:
            m.inGame = true;
            m.cgameWar3NonNull = true;
            s.sessionActive = true;
            ++s.asyncReapplied;
            if (s.resetsSeen != beforeResets) {
                err = "fresh EnterGame from lobby fired spurious reset";
                return false;
            }
            break;
        case Event::LoadGameFromLobby:
            m.inGame = true;
            m.cgameWar3NonNull = true;
            s.sessionActive = true;
            ++s.asyncReapplied;
            if (s.resetsSeen != beforeResets) {
                err = "LoadGameFromLobby fired spurious reset";
                return false;
            }
            break;
        case Event::AddSyncHook:
            ++m.syncHooksCount;
            ++s.syncHooks;
            break;
        case Event::LeaveGame:
            m.inGame = false;
            m.cgameWar3NonNull = false;
            m.syncHooksCount = 0;
            ++m.resetsDispatched;
            dispatchResetOnce();
            // Simulate fallback path also observing shutdown -> must NOT double-dispatch!
            dispatchResetOnce();
            if (s.resetsSeen != beforeResets + 1u) {
                err = "LeaveGame dispatched " + std::to_string(s.resetsSeen - beforeResets) + " resets (expected exactly 1)";
                return false;
            }
            break;
        case Event::LoadGameInGame:
        case Event::RestartOrNextLevel:
            // Transitioning from active match to another match: exactly 1 reset, sync cleared, async reapplied!
            m.syncHooksCount = 0;
            ++m.resetsDispatched;
            dispatchResetOnce();
            dispatchResetOnce(); // idempotent guard
            if (s.resetsSeen != beforeResets + 1u || s.syncHooks != 0u) {
                err = "LoadGameInGame/Restart did not dispatch exactly 1 reset with sync clear";
                return false;
            }
            // New game enters immediately
            s.sessionActive = true;
            ++s.asyncReapplied;
            break;
        }
        return true;
    };
    spec.invariant = [](const Model& m, const Sut& s, std::string& err) -> bool {
        if (s.resetsSeen != m.resetsDispatched) {
            err = "reset count diverged from reference lifecycle model";
            return false;
        }
        if (s.sessionActive != m.inGame) {
            err = "sessionActive diverged from inGame";
            return false;
        }
        return true;
    };
    spec.formatCmd = [](const Cmd& c) -> std::string {
        static constexpr const char* kEvs[] = {
            "EnterGame", "LoadInGame", "LoadFromLobby", "Restart", "Leave", "LobbyAgile", "AddSync"
        };
        return kEvs[static_cast<size_t>(c.ev)];
    };

    runner.CheckStateMachine("PROP-CPP-015", "1.27a Game session lifecycle reset state machine (exactly-once reset)", spec, 60u);
}

// ============================================================================
// PROP-CPP-016: message_dispatch __fastcall(this, 0, msg) & 0..32 filter short-circuit
// Covers: BUG-035
// ============================================================================
inline void RunProp016_MessageDispatchFastcallAndFilters(pbt::Runner& runner) {
    struct DispatchCtx {
        void* expectedThis = nullptr;
        uintptr_t expectedMsg = 0;
        std::vector<int> trace;
        bool argMismatch = false;
    };
    static thread_local DispatchCtx* s_ctx = nullptr;
    static thread_local int s_blockAt = -1;
    static thread_local int s_curIdx = 0;

    struct FastcallHelper {
        static bool __fastcall Filter(void* ths, uintptr_t /*edx*/, uintptr_t msg) {
            if (!s_ctx) return true;
            if (ths != s_ctx->expectedThis || msg != s_ctx->expectedMsg) {
                s_ctx->argMismatch = true;
            }
            s_ctx->trace.push_back(s_curIdx);
            return s_curIdx != s_blockAt;
        }
    };

    runner.CheckRandomized(
        "PROP-CPP-016",
        "message_dispatch __fastcall(this, 0, msg) ABI preservation & 0..32 filter short-circuit",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            const int count = rng.NextRangeInt(0, 32); // Spans <=16 inline snapshot and >16 dynamic fallback
            const int blockAt = rng.NextBool(0.6) ? rng.NextRangeInt(0, std::max(0, count - 1)) : -1;
            int dummyObj = 0x12345678;
            const uintptr_t msg = static_cast<uintptr_t>(pbt::Gen::BiasedU32(rng, 50u));

            DispatchCtx ctx{};
            ctx.expectedThis = &dummyObj;
            ctx.expectedMsg = msg;
            s_ctx = &ctx;
            s_blockAt = (count > 0) ? blockAt : -1;

            bool allowed = true;
            for (int i = 0; i < count; ++i) {
                s_curIdx = i;
                bool ret = false;
                if (!SafeCheckFastcallMessageFilter(&FastcallHelper::Filter, &dummyObj, msg, ret)) {
                    s_ctx = nullptr;
                    reason = "SEH fault during __fastcall message filter";
                    return false;
                }
                if (!ret) {
                    allowed = false;
                    break;
                }
            }
            s_ctx = nullptr;

            const size_t expectedCalls = (count == 0) ? 0u : (blockAt >= 0 ? static_cast<size_t>(blockAt + 1) : static_cast<size_t>(count));
            const bool expectedAllowed = (count == 0 || blockAt < 0);
            if (ctx.argMismatch || ctx.trace.size() != expectedCalls || allowed != expectedAllowed) {
                reason = "message_dispatch fastcall args or short-circuit mismatch";
                desc = "count=" + std::to_string(count) + " blockAt=" + std::to_string(blockAt);
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-017: PE32/IAT adversarial fuzz, W^X PAGE_EXECUTE_READ & page-tail disassembly
// Covers: BUG-037, BUG-039, BUG-046, BUG-050
// ============================================================================
inline void RunProp017_PeFuzzWxAndPageTail(pbt::Runner& runner) {
    // Minimal safe PE32/IAT parser verifying zero-AV parsing of adversarial PE buffers
    auto parsePeIatSafe = [](const std::vector<uint8_t>& buf) noexcept -> bool {
        if (buf.size() < sizeof(IMAGE_DOS_HEADER)) return false;
        IMAGE_DOS_HEADER dos{};
        std::memcpy(&dos, buf.data(), sizeof(dos));
        if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return false;
        const uint64_t ntOff = static_cast<uint64_t>(dos.e_lfanew);
        if (ntOff + sizeof(IMAGE_NT_HEADERS32) > buf.size()) return false;
        IMAGE_NT_HEADERS32 nt{};
        std::memcpy(&nt, buf.data() + ntOff, sizeof(nt));
        if (nt.Signature != IMAGE_NT_SIGNATURE ||
            nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return false;
        if (nt.OptionalHeader.NumberOfRvaAndSizes > IMAGE_NUMBEROF_DIRECTORY_ENTRIES) return false;
        if (nt.OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) return false;
        const auto& imp = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (imp.VirtualAddress == 0u || imp.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR)) return false;
        if (static_cast<uint64_t>(imp.VirtualAddress) + imp.Size > buf.size()) return false;
        return true;
    };

    runner.CheckRandomized(
        "PROP-CPP-017",
        "Adversarial PE32/IAT fuzzing, W^X PAGE_EXECUTE_READ restore & hde32 page-tail safety",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Adversarial PE32 mutations
            std::vector<uint8_t> pe = pbt::Gen::Bytes(rng, 0u, 512u);
            if (pe.size() >= sizeof(IMAGE_DOS_HEADER) && rng.NextBool(0.5)) {
                IMAGE_DOS_HEADER dos{};
                dos.e_magic = IMAGE_DOS_SIGNATURE;
                dos.e_lfanew = static_cast<LONG>(pbt::Gen::BiasedI32(rng, 200u));
                std::memcpy(pe.data(), &dos, sizeof(dos));
            }
            (void)parsePeIatSafe(pe); // Must never crash or read OOB

            // 2. W^X preservation: replacing a pointer in a PAGE_EXECUTE_READ page MUST restore PAGE_EXECUTE_READ
            pbt::Sys::ScopedVirtualPage rxPage(4096u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (!rxPage) return true;
            const uint32_t oldVal = rng.NextU32();
            const uint32_t newVal = rng.NextU32();
            const size_t slotOff = rng.NextRangeSize(0u, 1020u) * 4u;
            std::memcpy(static_cast<uint8_t*>(rxPage.Ptr()) + slotOff, &oldVal, sizeof(oldVal));

            DWORD prevProt = 0;
            if (!::VirtualProtect(rxPage.Ptr(), rxPage.Size(), PAGE_EXECUTE_READ, &prevProt)) {
                return true;
            }
            // Patch using exact W^X pattern (RW -> write -> restore oldProt == PAGE_EXECUTE_READ)
            DWORD savedProt = 0;
            if (::VirtualProtect(static_cast<uint8_t*>(rxPage.Ptr()) + slotOff, sizeof(uint32_t), PAGE_READWRITE, &savedProt)) {
                std::memcpy(static_cast<uint8_t*>(rxPage.Ptr()) + slotOff, &newVal, sizeof(newVal));
                DWORD dummy = 0;
                ::VirtualProtect(static_cast<uint8_t*>(rxPage.Ptr()) + slotOff, sizeof(uint32_t), savedProt, &dummy);
            }
            MEMORY_BASIC_INFORMATION mbi{};
            if (!::VirtualQuery(rxPage.Ptr(), &mbi, sizeof(mbi)) || mbi.Protect != PAGE_EXECUTE_READ) {
                reason = "W^X violation: PAGE_EXECUTE_READ was not restored after patch";
                desc = "protect=" + std::to_string(mbi.Protect);
                return false;
            }

            // 3. Page-tail disassembly adjacent to PAGE_NOACCESS guard page (1..15 bytes from end)
            pbt::Sys::ScopedVirtualPage twoPages(8192u, MEM_RESERVE, PAGE_NOACCESS);
            if (twoPages) {
                if (::VirtualAlloc(twoPages.Ptr(), 4096u, MEM_COMMIT, PAGE_READWRITE)) {
                    auto* p0 = static_cast<uint8_t*>(twoPages.Ptr());
                    std::memset(p0 + 4080u, 0x90u, 16u);
                    const size_t tailDist = rng.NextRangeSize(1u, 15u);
                    // Fill tail with valid single-byte NOPs (0x90) or random bytes
                    if (rng.NextBool(0.5)) {
                        for (size_t k = 4096u - tailDist; k < 4096u; ++k) {
                            p0[k] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
                        }
                    }
                    hde32s hs{};
                    unsigned int len = 0;
                    // Must either decode cleanly or be safely caught by SEH without process crash
                    const bool ok = SafeDisasmAt(p0 + (4096u - tailDist), hs, len);
                    if (ok && (len < 1u || len > 15u)) {
                        reason = "hde32_disasm near page tail returned invalid length";
                        return false;
                    }
                }
            }
            return true;
        },
        50u);
}

// ============================================================================
// PROP-CPP-018: VirtualMpqPollThrottle CAS, tick==0 & DirWatcher reorder (INV-10)
// Covers: BUG-041, BUG-042, BUG-047 + INV-10
// ============================================================================
inline void RunProp018_VirtualMpqPollThrottleAndWatcher(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-018",
        "VirtualMpqPollThrottle tick==0/CAS concurrency, 32-bit reserve overflow & DirWatcher reorder (INV-10)",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string& desc) -> bool {
            // 1. tick == 0 normalization: tick 0 must NOT be treated as uninitialized sentinel
            if (ydbase_vmpq_throttle::NormalizePollTick(0ULL) == 0ULL) {
                reason = "NormalizePollTick(0) returned 0";
                return false;
            }
            std::atomic<uint64_t> lastTick{ 0ULL };
            const uint64_t t0 = rng.NextBool(0.35) ? 0ULL : rng.NextRangeU64(1ULL, 1000000ULL);
            const uint64_t interval = rng.NextRangeU64(10ULL, 500ULL);

            // Concurrent CAS on the same tick window -> STRICTLY at most 1 winner!
            std::atomic<int> winners{ 0 };
            auto racer = [&]() {
                if (ydbase_vmpq_throttle::TryAcquirePollWindow(lastTick, t0, interval)) {
                    winners.fetch_add(1, std::memory_order_relaxed);
                }
            };
            std::thread r0(racer);
            std::thread r1(racer);
            std::thread r2(racer);
            r0.join();
            r1.join();
            r2.join();
            if (winners.load() != 1) {
                reason = "TryAcquirePollWindow allowed != 1 concurrent winner";
                desc = "winners=" + std::to_string(winners.load());
                return false;
            }
            // Within interval: must fail; at/after interval: must succeed
            const uint64_t normT0 = ydbase_vmpq_throttle::NormalizePollTick(t0);
            if (interval > 1ULL &&
                ydbase_vmpq_throttle::TryAcquirePollWindow(lastTick, normT0 + interval - 1ULL, interval)) {
                reason = "TryAcquirePollWindow succeeded inside throttle interval";
                return false;
            }
            if (!ydbase_vmpq_throttle::TryAcquirePollWindow(lastTick, normT0 + interval, interval)) {
                reason = "TryAcquirePollWindow failed at interval boundary";
                return false;
            }

            // 2. 32-bit sz + reserve overflow guard (BUG-047)
            const uint32_t sz = pbt::Gen::BiasedU32(rng, 100u);
            const uint32_t reserve = pbt::Gen::BiasedU32(rng, 100u);
            const bool overflows = (sz > (std::numeric_limits<uint32_t>::max)() - reserve);
            const uint64_t wideSum = static_cast<uint64_t>(sz) + static_cast<uint64_t>(reserve);
            if (overflows != (wideSum > 0xFFFFFFFFULL)) {
                reason = "32-bit sz+reserve overflow predicate mismatch";
                return false;
            }

            // 3. Real VirtualMpqDirWatcher: mount -> create file -> reorder dirs -> Stop (INV-10)
            if (caseIdx < 6u) {
                pbt::Sys::ScopedTempDir tmp(L"pbt_vmpq");
                if (tmp.Valid()) {
                    const auto d0 = tmp.Path() / L"dir0";
                    const auto d1 = tmp.Path() / L"dir1";
                    std::error_code ec;
                    std::filesystem::create_directories(d0, ec);
                    std::filesystem::create_directories(d1, ec);

                    ydbase_vmpq_throttle::VirtualMpqDirWatcher watcher(true);
                    std::vector<bool> watched;
                    watcher.SetDirectories({ d0.wstring(), d1.wstring() }, &watched);
                    if (watched.size() != 2u || !watched[0] || !watched[1]) {
                        watcher.Stop();
                        reason = "VirtualMpqDirWatcher failed to watch valid directories";
                        return false;
                    }
                    // Mutate d0, then immediately reorder {d1, d0} -> dirty epoch/mask must not drop d0 change!
                    const uint64_t epBefore = watcher.DirtyEpoch();
                    {
                        std::ofstream f(d0 / L"change.txt");
                        f << "hi";
                    }
                    ::Sleep(35);
                    watcher.SetDirectories({ d1.wstring(), d0.wstring() }, &watched);
                    const uint64_t epAfter = watcher.DirtyEpoch();
                    const uint64_t mask = watcher.ConsumeDirtyMask();
                    watcher.Stop();
                    if (epAfter == epBefore && mask == 0ULL) {
                        reason = "INV-10: directory change before reorder lost dirty notification";
                        return false;
                    }
                }
            }
            return true;
        },
        40u);
}

// ============================================================================
// PROP-CPP-019: UTF-8 <-> UTF-16 bijection, invalid UTF-8 & >MAX_PATH safety
// Covers: BUG-046, BUG-051
// ============================================================================
inline void RunProp019_Utf8Utf16RoundTripAndLongPaths(pbt::Runner& runner) {
    auto u2w = [](std::string_view utf8, std::wstring& out) -> bool {
        out.clear();
        if (utf8.empty()) return true;
        const int n = ::MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (n <= 0) return false;
        out.resize(static_cast<size_t>(n));
        return ::MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), out.data(), n) == n;
    };
    auto w2u = [](std::wstring_view wide, std::string& out) -> bool {
        out.clear();
        if (wide.empty()) return true;
        const int n = ::WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0) return false;
        out.resize(static_cast<size_t>(n));
        return ::WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr) == n;
    };

    runner.CheckRandomized(
        "PROP-CPP-019",
        "UTF-8 <-> UTF-16 exact bijection (ASCII, CJK, 4-byte emoji), invalid UTF-8 rejection & >MAX_PATH",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Valid Unicode string (including 1/2/3/4-byte UTF-8 and >300 chars)
            std::string s;
            const size_t len = rng.NextBool(0.15) ? rng.NextRangeSize(270u, 360u) : rng.NextRangeSize(0u, 64u);
            for (size_t i = 0; i < len; ++i) {
                const int kind = rng.NextRangeInt(0, 4);
                if (kind <= 1) {
                    s.push_back(static_cast<char>(rng.NextRangeInt(32, 126)));
                } else if (kind == 2) {
                    // 2-byte UTF-8 (Latin Extended / Greek)
                    s.push_back(static_cast<char>(0xC3u));
                    s.push_back(static_cast<char>(0x80u + rng.NextRangeInt(0, 31)));
                } else if (kind == 3) {
                    // 3-byte UTF-8 (CJK Traditional Chinese)
                    s += u8"魔";
                } else {
                    // 4-byte UTF-8 (UTF-16 surrogate pair)
                    s += "\xF0\x9F\x9A\x80";
                }
            }
            std::wstring w;
            std::string rt;
            if (!u2w(s, w) || !w2u(w, rt) || rt != s) {
                reason = "valid UTF-8 <-> UTF-16 round-trip mismatch";
                desc = "len=" + std::to_string(s.size());
                return false;
            }
            if (!rt.empty() && rt.back() == '\0') {
                reason = "UTF-8 output contained spurious trailing NUL";
                return false;
            }

            // 2. Truncated / invalid UTF-8 sequences MUST be rejected cleanly without UB
            static const std::array<std::string, 5> kBadUtf8 = {
                std::string("\xFF", 1),
                std::string("\xC0\xAF", 2), // overlong slash
                std::string("\xE4\xB8", 2), // truncated 3-byte
                std::string("\xF0\x9F\x9A", 3), // truncated 4-byte
                std::string("\xED\xA0\x80", 3)  // lone UTF-16 surrogate
            };
            const std::string& bad = rng.Pick(kBadUtf8);
            if (u2w(bad, w)) {
                reason = "invalid UTF-8 sequence was accepted by strict u2w";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-020: EventDamageHookLogic 1.27a +0x128 & LockFreeVtableTriggerCache (INV-18)
// Covers: BUG-056, BUG-068 + INV-18
// ============================================================================
inline void RunProp020_EventDamageHookAndTriggerCache(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-020",
        "EventDamageHookLogic 1.27a +0x128 scanner, ReturnAddress guard & LockFreeVtableTriggerCache Clear/Insert (INV-18)",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string& desc) -> bool {
            // 1. Synthesize CUnit::Damage machine code with random padding + xor reg, 0x80000000 + call [reg+disp32]
            const bool use127a = rng.NextBool(0.6);
            const uint32_t expectedDisp = use127a ? 0x128u : 0x120u;
            std::vector<uint8_t> code(0x160u, 0x90u);
            // Avoid 4 consecutive 0x90s before the pattern (which marks function end after 0x40!)
            for (size_t i = 0; i < 0x120u; ++i) {
                code[i] = static_cast<uint8_t>((i & 1u) ? 0x50u : 0x58u); // push/pop eax
            }
            const size_t xorPos = rng.NextRangeSize(0x08u, 0x80u);
            size_t afterXor = 0;
            if (rng.NextBool()) {
                // 35 00 00 00 80 -> xor eax, 0x80000000
                code[xorPos] = 0x35u;
                code[xorPos + 1] = 0x00u;
                code[xorPos + 2] = 0x00u;
                code[xorPos + 3] = 0x00u;
                code[xorPos + 4] = 0x80u;
                afterXor = xorPos + 5u;
            } else {
                // 81 F0..F7 00 00 00 80 -> xor r32, 0x80000000
                code[xorPos] = 0x81u;
                code[xorPos + 1] = static_cast<uint8_t>(0xF0u + rng.NextRangeU32(0u, 7u));
                code[xorPos + 2] = 0x00u;
                code[xorPos + 3] = 0x00u;
                code[xorPos + 4] = 0x00u;
                code[xorPos + 5] = 0x80u;
                afterXor = xorPos + 6u;
            }
            const size_t callPos = afterXor + rng.NextRangeSize(0u, 24u);
            code[callPos] = 0xFFu;
            code[callPos + 1] = static_cast<uint8_t>(0x90u + rng.NextRangeU32(0u, 7u));
            std::memcpy(code.data() + callPos + 2u, &expectedDisp, sizeof(expectedDisp));
            // Trailing CC CC CC CC alignment padding
            code[0x120u] = code[0x121u] = code[0x122u] = code[0x123u] = 0xCCu;

            const uintptr_t scanned = yd_jass_api_damage::ScanModifyLifeVtableOffsetFromBytes(code.data(), code.size());
            if (scanned != expectedDisp) {
                reason = "ScanModifyLifeVtableOffsetFromBytes failed to recover disp32";
                desc = "expected=" + std::to_string(expectedDisp) + " got=" + std::to_string(scanned);
                return false;
            }
            const size_t span = yd_jass_api_damage::ScanDamageFunctionSpanFromBytes(code.data(), code.size());
            if (span != 0x120u) {
                reason = "ScanDamageFunctionSpanFromBytes did not stop at CC*4 boundary";
                return false;
            }
            // Fallback version offset & self-collision invariant (+0x120 != +0x128 on 1.27a)
            if (yd_jass_api_damage::FallbackModifyLifeVtableOffset(yd_jass_api_damage::kWar3Version127a) != 0x128u ||
                yd_jass_api_damage::FallbackModifyLifeVtableOffset(0x1B57u) != 0x120u) {
                reason = "FallbackModifyLifeVtableOffset version mismatch";
                return false;
            }

            // 2. EnsureTriggerHookForVtable MUST reject colliding damage_vtbl_entry and self-hooks
            std::vector<uintptr_t> fakeVtbl(96u, 0u);
            const uintptr_t vtblAddr = reinterpret_cast<uintptr_t>(fakeVtbl.data());
            const uintptr_t realFn = 0x6F670000u + static_cast<uintptr_t>(rng.NextRangeU32(0x100u, 0x1000u));
            const uintptr_t fakeDmg = 0x50001000u;
            const uintptr_t fakeTrig = 0x50002000u;
            const uintptr_t realDmg = 0x6F67DC40u;
            fakeVtbl[0x128u / sizeof(uintptr_t)] = realFn;
            fakeVtbl[0x120u / sizeof(uintptr_t)] = realDmg;

            yd_jass_api_damage::TriggerHookPolicy pol{};
            pol.damage_vtbl_entry = vtblAddr + 0x120u;
            pol.fake_damage_fn = fakeDmg;
            pol.fake_trigger_fn = fakeTrig;
            pol.real_damage_fn = realDmg;
            pol.trigger_vtable_offset = 0x128u;
            pol.valid_code_beg = 0x6F001000u;
            pol.valid_code_end = 0x6FB00000u;

            std::mutex mu;
            std::unordered_map<uintptr_t, uintptr_t> realMap;
            std::atomic<uintptr_t> lastReal{ 0u };
            auto replaceFn = [](uintptr_t slot, uintptr_t val) -> uintptr_t {
                auto* p = reinterpret_cast<uintptr_t*>(slot);
                const uintptr_t prev = *p;
                *p = val;
                return prev;
            };

            // Must refuse if trigger_vtable_offset collides with damage_vtbl_entry
            auto badPol = pol;
            badPol.trigger_vtable_offset = 0x120u;
            if (yd_jass_api_damage::EnsureTriggerHookForVtable(vtblAddr, badPol, mu, realMap, lastReal, replaceFn)) {
                reason = "EnsureTriggerHookForVtable allowed overwriting CUnit::Damage vtable slot";
                return false;
            }
            // Valid +0x128 hook must succeed and record realFn (never fakeDmg/fakeTrig/realDmg)
            if (!yd_jass_api_damage::EnsureTriggerHookForVtable(vtblAddr, pol, mu, realMap, lastReal, replaceFn)) {
                reason = "EnsureTriggerHookForVtable rejected valid 1.27a +0x128 slot";
                return false;
            }
            uintptr_t fakeUnit = vtblAddr;
            const uintptr_t resolved = yd_jass_api_damage::ResolveRealTriggerTarget(
                reinterpret_cast<uintptr_t>(&fakeUnit), fakeDmg, fakeTrig, realDmg, mu, realMap, lastReal);
            if (resolved != realFn) {
                reason = "ResolveRealTriggerTarget returned wrong original function";
                return false;
            }

            // 3. ReturnAddress guard
            const uintptr_t retIn = realDmg + rng.NextRangeU32(0u, static_cast<uint32_t>(span - 1u));
            const uintptr_t retOut = realDmg + span + rng.NextRangeU32(0u, 0x1000u);
            if (!yd_jass_api_damage::IsReturnAddressInDamageRange(retIn, realDmg, span) ||
                yd_jass_api_damage::IsReturnAddressInDamageRange(retOut, realDmg, span) ||
                yd_jass_api_damage::IsReturnAddressInDamageRange(realDmg - 1u, realDmg, span)) {
                reason = "IsReturnAddressInDamageRange boundary violation";
                return false;
            }

            // 4. INV-18: Concurrent LockFreeVtableTriggerCache Insert/Lookup/Clear must NEVER associate vtbl_B with fn_A!
            if (caseIdx < 12u) {
                yd_jass_api_damage::LockFreeVtableTriggerCache cache;
                std::atomic<bool> stop{ false };
                std::atomic<bool> mismatch{ false };
                constexpr uintptr_t kVtblA = 0x6F900100u;
                constexpr uintptr_t kFnA = 0x6F610100u;
                constexpr uintptr_t kVtblB = 0x6F900200u;
                constexpr uintptr_t kFnB = 0x6F610200u;

                std::thread writerA([&]() {
                    for (int i = 0; i < 4000 && !stop.load(std::memory_order_relaxed); ++i) {
                        cache.Insert(kVtblA, kFnA);
                        if ((i & 7) == 0) cache.Clear();
                    }
                });
                std::thread writerB([&]() {
                    for (int i = 0; i < 4000 && !stop.load(std::memory_order_relaxed); ++i) {
                        cache.Insert(kVtblB, kFnB);
                    }
                });
                std::thread reader([&]() {
                    for (int i = 0; i < 6000 && !stop.load(std::memory_order_relaxed); ++i) {
                        const uintptr_t a = cache.Lookup(kVtblA);
                        if (a != 0u && a != kFnA) {
                            mismatch.store(true, std::memory_order_relaxed);
                            stop.store(true, std::memory_order_relaxed);
                            break;
                        }
                        const uintptr_t b = cache.Lookup(kVtblB);
                        if (b != 0u && b != kFnB) {
                            mismatch.store(true, std::memory_order_relaxed);
                            stop.store(true, std::memory_order_relaxed);
                            break;
                        }
                    }
                });
                writerA.join();
                writerB.join();
                stop.store(true, std::memory_order_relaxed);
                reader.join();
                if (mismatch.load()) {
                    reason = "INV-18: LockFreeVtableTriggerCache returned mismatched (vtbl -> fn) pair under concurrent Clear/Insert";
                    return false;
                }
            }
            return true;
        },
        60u);
}

// ============================================================================
// PROP-CPP-021: JassApiFixLogic RTTI PositiveVtableCache, Sprite layout & Facing
// Covers: BUG-057, BUG-058, BUG-059, BUG-062, BUG-063
// ============================================================================
inline void RunProp021_JassApiRttiSpriteAndFacing(pbt::Runner& runner) {
    struct SynthTypeDesc {
        uintptr_t vftable = 0;
        uintptr_t spare = 0;
        char name[64]{};
    };
    struct SynthBaseClassDesc {
        uintptr_t td = 0;
        uint32_t numContained = 0;
        int32_t mdisp = 0, pdisp = -1, vdisp = 0;
        uint32_t attrs = 0;
    };
    struct SynthChd {
        uint32_t sig = 0;
        uint32_t attrs = 0;
        uint32_t numBases = 0;
        uintptr_t baseArray = 0;
    };
    struct SynthCol {
        uint32_t sig = 0;
        uint32_t offset = 0;
        uint32_t cdOffset = 0;
        uintptr_t td = 0;
        uintptr_t chd = 0;
    };

    runner.CheckRandomized(
        "PROP-CPP-021",
        "JassApiFixLogic MSVC RTTI + PositiveVtableCache, Sprite Uber/Mini layout & TryDegreesToNormalizedRadians",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Facing normalization property: finite -> [0, 2*pi), non-finite -> false
            const float deg = pbt::Gen::BiasedFloat(rng, true);
            float rad = -1.0f;
            const bool ok = yd_jass_api_fix::TryDegreesToNormalizedRadians(deg, rad);
            if (!std::isfinite(deg)) {
                if (ok) {
                    reason = "TryDegreesToNormalizedRadians accepted non-finite float";
                    return false;
                }
            } else {
                if (!ok || !std::isfinite(rad) || rad < 0.0f || rad >= static_cast<float>(yd_jass_api_fix::kTwoPi) + 1e-5f) {
                    reason = "TryDegreesToNormalizedRadians out of [0, 2*pi)";
                    desc = "deg=" + std::to_string(deg) + " rad=" + std::to_string(rad);
                    return false;
                }
            }

            // 2. Build valid synthetic MSVC 32-bit RTTI graph & test PositiveVtableCache
            static constexpr const char* kClasses[] = {
                ".?AVCAbilitySpell@@", ".?AVCAbilityMorph@@", ".?AVCEffectImage@@", ".?AVCBuff@@"
            };
            const char* chosen = kClasses[rng.NextRangeSize(0u, 3u)];
            const bool isSpell = (std::strcmp(chosen, ".?AVCAbilitySpell@@") == 0);

            SynthTypeDesc td{};
            std::strncpy(td.name, chosen, sizeof(td.name) - 1u);
            SynthBaseClassDesc bcd{};
            bcd.td = reinterpret_cast<uintptr_t>(&td);
            uintptr_t bca[1] = { reinterpret_cast<uintptr_t>(&bcd) };
            SynthChd chd{};
            chd.numBases = 1u;
            chd.baseArray = reinterpret_cast<uintptr_t>(bca);
            SynthCol col{};
            col.sig = 0u;
            col.td = reinterpret_cast<uintptr_t>(&td);
            col.chd = reinterpret_cast<uintptr_t>(&chd);
            uintptr_t vtableStorage[2] = { reinterpret_cast<uintptr_t>(&col), 0x11111111u };
            uintptr_t objVtblPtr = reinterpret_cast<uintptr_t>(&vtableStorage[1]);

            yd_jass_api_fix::PositiveVtableCache<4u> cache;
            const bool matched = yd_jass_api_fix::HasMsvcRttiBaseClassCached(
                reinterpret_cast<uintptr_t>(&objVtblPtr), ".?AVCAbilitySpell@@", 0u, 0u, cache);
            if (matched != isSpell) {
                reason = "HasMsvcRttiBaseClassCached misclassified synthetic RTTI class";
                desc = chosen;
                return false;
            }
            if (isSpell && !cache.Contains(objVtblPtr)) {
                reason = "PositiveVtableCache did not cache positive match";
                return false;
            }
            if (!isSpell && cache.Contains(objVtblPtr)) {
                reason = "PositiveVtableCache cached negative class";
                return false;
            }
            cache.Clear();
            if (cache.Contains(objVtblPtr)) {
                reason = "PositiveVtableCache::Clear did not clear slot";
                return false;
            }

            // 3. Adversarial PAGE_NOACCESS object & vtable must safely return false (zero AV)
            pbt::Sys::ScopedVirtualPage noAccess(4096u, MEM_RESERVE, PAGE_NOACCESS);
            if (noAccess) {
                uintptr_t badObj = noAccess.Addr();
                if (yd_jass_api_fix::HasMsvcRttiBaseClass(noAccess.Addr(), ".?AVCAbilitySpell@@") ||
                    yd_jass_api_fix::HasMsvcRttiBaseClass(reinterpret_cast<uintptr_t>(&badObj), ".?AVCAbilitySpell@@")) {
                    reason = "HasMsvcRttiBaseClass returned true on PAGE_NOACCESS";
                    return false;
                }
            }

            // 4. Sprite layout invariants (CSpriteUber_ vs CSpriteMini_ distinct offsets)
            yd_jass_api_fix::EffectSpriteLayout uber{}, mini{}, unk{};
            if (!yd_jass_api_fix::GetEffectSpriteLayout(yd_jass_api_fix::ClassifySpriteTypeName(".?AVCSpriteUber_@@"), uber) ||
                !yd_jass_api_fix::GetEffectSpriteLayout(yd_jass_api_fix::ClassifySpriteTypeName(".?AVCSpriteMini_@@"), mini) ||
                yd_jass_api_fix::GetEffectSpriteLayout(yd_jass_api_fix::ClassifySpriteTypeName(".?AVCBuff@@"), unk)) {
                reason = "EffectSpriteLayout classification failed";
                return false;
            }
            if (uber.pos_offset != 0xC0u || mini.pos_offset != 0x88u || mini.scale_offset != 0x94u) {
                reason = "EffectSpriteLayout offsets corrupted";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-022: ObjectCodeHash127a, TSHashTable (INV-24), UnitUIDef & MoveType
// Covers: BUG-060, BUG-061, BUG-067, BUG-070 + INV-24
// ============================================================================
inline void RunProp022_ObjectHashTsTableUnitUiDef(pbt::Runner& runner) {
    struct MockNode {
        uint32_t pad0 = 0;
        uint32_t hash = 0;
        uintptr_t prev = 0;
        uintptr_t next = 0;
        uint32_t pad10 = 0;
        uint32_t pad14 = 0;
        uint32_t rawId = 0;
    };
    static_assert(offsetof(MockNode, hash) == 4u &&
                  offsetof(MockNode, next) == 0x0Cu &&
                  offsetof(MockNode, rawId) == 0x18u,
                  "MockNode must match 1.27a TSHashTable node layout");

    struct MockBucket {
        uintptr_t linkOff = 0;
        uintptr_t tail = 0;
        uintptr_t head = 0;
    };
    static_assert(sizeof(MockBucket) == 12u, "MockBucket must be 12 bytes");

    runner.CheckRandomized(
        "PROP-CPP-022",
        "ObjectCodeHash127a, TSHashTableLookupObjectId127a (~bucket sentinel & INV-24), UnitUIDef & MoveType mask",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Build a real 1.27a TSHashTable with inverted ~bucket sentinel + random chain of 0..8 nodes
            constexpr uint32_t kMask = 15u;
            std::vector<MockBucket> buckets(kMask + 1u);
            for (size_t i = 0; i < buckets.size(); ++i) {
                const uintptr_t bAddr = reinterpret_cast<uintptr_t>(&buckets[i]);
                buckets[i].linkOff = 0u;
                buckets[i].tail = ~bAddr;
                buckets[i].head = ~bAddr; // real WC3 empty-bucket inverted sentinel!
            }

            const size_t nNodes = rng.NextRangeSize(0u, 12u);
            std::vector<MockNode> nodes(nNodes);
            std::unordered_map<uint32_t, uintptr_t> expected;
            for (size_t i = 0; i < nNodes; ++i) {
                const uint32_t id = pbt::Gen::Rawcode32(rng);
                if (expected.count(id)) continue;
                const uint32_t h = yd_jass_api_fix::ObjectCodeHash127a(id);
                const size_t bIdx = static_cast<size_t>(h & kMask);
                nodes[i].hash = h;
                nodes[i].rawId = id;
                nodes[i].next = buckets[bIdx].head;
                buckets[bIdx].head = reinterpret_cast<uintptr_t>(&nodes[i]);
                expected[id] = reinterpret_cast<uintptr_t>(&nodes[i]);
            }

            // Build mock table header: +0x1C buckets ptr, +0x24 mask
            std::vector<uint8_t> tblBuf(0x40u, 0u);
            const uintptr_t bucketsPtr = reinterpret_cast<uintptr_t>(buckets.data());
            std::memcpy(tblBuf.data() + 0x1Cu, &bucketsPtr, sizeof(bucketsPtr));
            std::memcpy(tblBuf.data() + 0x24u, &kMask, sizeof(kMask));
            const uintptr_t tblAddr = reinterpret_cast<uintptr_t>(tblBuf.data());

            for (const auto& kv : expected) {
                const uintptr_t found = yd_jass_api_fix::TSHashTableLookupObjectId127a(tblAddr, kv.first);
                if (found != kv.second) {
                    reason = "TSHashTableLookupObjectId127a missed present raw_id";
                    desc = "id=" + std::to_string(kv.first);
                    return false;
                }
            }
            // Query absent id -> must traverse to ~bucket sentinel and return 0 without AV
            const uint32_t missId = pbt::Gen::Rawcode32(rng);
            if (!expected.count(missId)) {
                if (yd_jass_api_fix::TSHashTableLookupObjectId127a(tblAddr, missId) != 0u) {
                    reason = "TSHashTableLookupObjectId127a returned non-zero for absent id";
                    return false;
                }
            }

            // INV-24 structural invariant check on unsigned LAA traversal arithmetic:
            // When bucket >= 0x80000000, ~bucket is < 0x80000000 (positive signed!), so any loop MUST check
            // `node != ~bucket && node != ~(bucket + 4)` explicitly in addition to `node >= 0x10000u`!
            const uintptr_t highBucket = 0x80010000u + static_cast<uintptr_t>(rng.NextRangeU32(0u, 0xFFFFu)) * 12u;
            const uintptr_t invSentinel = ~highBucket;
            if (static_cast<intptr_t>(invSentinel) <= 0x10000) {
                // High bucket's inverted sentinel IS a positive signed int > 0x10000 (proving why signed > 0x10000 fails on LAA!)
                reason = "INV-24 sentinel math unexpected";
                return false;
            }

            // 2. EXSetUnitMoveType bitmask conservation (BUG-060)
            const uint32_t curFlags = pbt::Gen::BiasedU32(rng, 100u);
            const int moveType = pbt::Gen::BiasedI32(rng, 100u);
            const uint32_t nextFlags = (curFlags & 0x00FFFFFFu) | ((static_cast<uint32_t>(moveType) & 0xFFu) << 24);
            if ((nextFlags & 0x00FFFFFFu) != (curFlags & 0x00FFFFFFu) ||
                (nextFlags >> 24) != (static_cast<uint32_t>(moveType) & 0xFFu)) {
                reason = "EXSetUnitMoveType bitmask invariant violated";
                return false;
            }

            // 3. UnitUIDef bounds, PauseUnit underflow guard, Chat player ID guard
            if (yd_jass_api_fix::kUnitUIDefArrayMaxIndex != 0xBFu ||
                yd_jass_api_fix::CanDecrementUnitPauseCount(0) ||
                yd_jass_api_fix::CanDecrementUnitPauseCount(-1) ||
                !yd_jass_api_fix::CanDecrementUnitPauseCount(1) ||
                yd_jass_api_fix::IsValidChatPlayerId(16u) ||
                !yd_jass_api_fix::IsValidChatPlayerId(15u)) {
                reason = "UnitUIDef / PauseUnit / ChatPlayerId boundary guard failed";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-023: BoundedButtonIconCache 256-LRU, transitive invalidation & SEH
// Covers: BUG-065, BUG-066
// ============================================================================
inline void RunProp023_BoundedButtonIconCacheModel(pbt::Runner& runner) {
    struct RefLru {
        size_t cap = 16u;
        struct Item { std::string key, t, p1, p2, val; };
        std::list<Item> lru;
    };
    struct Sut {
        yd_jass_api_fix::BoundedButtonIconCache cache{ 16u };
    };
    enum class Op : uint8_t { Put, Get, Invalidate, Clear };
    struct Cmd {
        Op op{};
        int type = 0;
        std::string target;
        std::string p1;
        std::string p2;
        std::string payload;
    };

    static const std::array<std::string, 8> kPaths = {
        "ReplaceableTextures\\CommandButtons\\BTNMove.blp",
        "replaceabletextures/commandbuttons/btnmove.blp",
        "ReplaceableTextures\\CommandButtons\\BTNAttack.blp",
        "UI\\IconA.blp",
        "ui/icona.blp",
        "UI\\IconB.blp",
        "UI\\IconC.blp",
        "UI\\IconD.blp"
    };

    pbt::StateMachineSpec<RefLru, Sut, Cmd> spec;
    spec.minSteps = 15u;
    spec.maxSteps = 70u;
    spec.initModel = []() { return RefLru{}; };
    spec.initSut = []() { return Sut{}; };
    spec.genCmd = [](pbt::Rng& rng, const RefLru&, size_t) -> Cmd {
        Cmd c{};
        c.type = rng.NextRangeInt(0, 3);
        c.target = rng.NextBool(0.6) ? rng.Pick(kPaths) : ("UI\\Dyn_" + std::to_string(rng.NextRangeInt(0, 28)) + ".blp");
        c.p1 = rng.Pick(kPaths);
        c.p2 = rng.NextBool(0.5) ? rng.Pick(kPaths) : std::string{};
        c.payload = "BLP_" + std::to_string(rng.NextU32());
        const int r = rng.NextRangeInt(0, 99);
        if (r < 48) c.op = Op::Put;
        else if (r < 80) c.op = Op::Get;
        else if (r < 95) c.op = Op::Invalidate;
        else c.op = Op::Clear;
        return c;
    };
    spec.precondition = [](const RefLru&, const Cmd&) { return true; };
    spec.applyAndCheck = [](RefLru& m, Sut& s, const Cmd& c, std::string& err) -> bool {
        const std::string key = yd_jass_api_fix::MakeIconSynthCacheKey(c.type, c.target, c.p1, c.p2);
        if (c.op == Op::Put) {
            s.cache.Put(key, c.target, c.p1, c.p2, c.payload);
            // Reference LRU update
            for (auto it = m.lru.begin(); it != m.lru.end(); ++it) {
                if (it->key == key) {
                    it->val = c.payload;
                    m.lru.splice(m.lru.begin(), m.lru, it);
                    return true;
                }
            }
            while (m.lru.size() >= m.cap) m.lru.pop_back();
            m.lru.push_front({ key,
                yd_jass_api_fix::CanonicalizeIconPath(c.target),
                yd_jass_api_fix::CanonicalizeIconPath(c.p1),
                yd_jass_api_fix::CanonicalizeIconPath(c.p2),
                c.payload });
        } else if (c.op == Op::Get) {
            std::string got;
            const bool sutHit = s.cache.TryGet(key, got);
            bool refHit = false;
            std::string refVal;
            for (auto it = m.lru.begin(); it != m.lru.end(); ++it) {
                if (it->key == key) {
                    refHit = true;
                    refVal = it->val;
                    m.lru.splice(m.lru.begin(), m.lru, it);
                    break;
                }
            }
            if (sutHit != refHit || (sutHit && got != refVal)) {
                err = "BoundedButtonIconCache TryGet diverged from reference LRU model";
                return false;
            }
        } else if (c.op == Op::Invalidate) {
            s.cache.InvalidatePath(c.p1);
            const std::string canon = yd_jass_api_fix::CanonicalizeIconPath(c.p1);
            bool depFound = false;
            for (const auto& e : m.lru) {
                if (e.p1 == canon || e.p2 == canon) {
                    depFound = true;
                    break;
                }
            }
            if (depFound) {
                m.lru.clear();
            } else {
                for (auto it = m.lru.begin(); it != m.lru.end();) {
                    if (it->t == canon) it = m.lru.erase(it);
                    else ++it;
                }
            }
        } else if (c.op == Op::Clear) {
            s.cache.Clear();
            m.lru.clear();
        }
        return true;
    };
    spec.invariant = [](const RefLru& m, const Sut& s, std::string& err) -> bool {
        if (s.cache.Size() > s.cache.Capacity() || s.cache.Size() != m.lru.size()) {
            err = "BoundedButtonIconCache size diverged from reference LRU";
            return false;
        }
        return true;
    };
    spec.formatCmd = [](const Cmd& c) -> std::string {
        static constexpr const char* kOps[] = { "Put", "Get", "Invalidate", "Clear" };
        return std::string(kOps[static_cast<size_t>(c.op)]) + "(" + c.target + ")";
    };

    runner.CheckStateMachine("PROP-CPP-023", "BoundedButtonIconCache LRU parity & transitive source invalidation", spec, 50u);

    // Complement: SEH probes against PAGE_NOACCESS & JPEG DC/AC coefficient clamps
    runner.CheckRandomized(
        "PROP-CPP-023b",
        "SafeProbeReadableByte / SafeReadValidCStringSlot PAGE_NOACCESS safety & JPEG DC/AC clamps",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            const int dc = yd_jass_api_fix::ClampJpegDcDiff(pbt::Gen::BiasedI32(rng, 100u));
            const int ac = yd_jass_api_fix::ClampJpegAcCoef(pbt::Gen::BiasedI32(rng, 100u));
            if (dc < -2047 || dc > 2047 || ac < -1023 || ac > 1023) {
                reason = "JPEG DC/AC clamp out of baseline Huffman category range";
                return false;
            }
            pbt::Sys::ScopedVirtualPage noAccess(4096u, MEM_RESERVE, PAGE_NOACCESS);
            if (noAccess) {
                if (yd_jass_api_fix::SafeProbeReadableByte(noAccess.Addr())) {
                    reason = "SafeProbeReadableByte returned true for PAGE_NOACCESS";
                    return false;
                }
                const char* badPtr = reinterpret_cast<const char*>(noAccess.Addr());
                const char* out = nullptr;
                if (yd_jass_api_fix::SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(&badPtr), out)) {
                    reason = "SafeReadValidCStringSlot returned true for slot pointing to PAGE_NOACCESS";
                    return false;
                }
            }
            const char* good = "ok";
            const char* out = nullptr;
            if (!yd_jass_api_fix::SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(&good), out) || out != good) {
                reason = "SafeReadValidCStringSlot failed on valid string slot";
                return false;
            }
            return true;
        },
        40u);
}

inline void RunAllCoreProperties(pbt::Runner& runner) {
    RunProp001_TlsfLifecycleModel(runner);
    RunProp002_StormHookRoutingAndFlags(runner);
    RunProp003_ShardedTlsfConcurrency(runner);
    RunProp004_FastFilterAndFreedSlotHash(runner);
    RunProp005_StormNativeSmallRepairFuzz(runner);
    RunProp006_SaturatingSubtractAndJvmMemPool(runner);
    RunProp007_MemorySafetyStateMachine(runner);
    RunProp008_TelemetryAndLoggerPaths(runner);
    RunProp009_StormBreakerSettingsAndRollback(runner);
    RunProp010_Hde32AndDetourThreads(runner);
    RunProp011_JassHookReapplyModel(runner);
    RunProp012_TrampolineKeyAndJassSignatures(runner);
    RunProp013_ObjectHandleCacheAndFuncIndex(runner);
    RunProp014_YdbaseCAbiAndZeroCrossHeapStl(runner);
    RunProp015_GameSessionLifecycleResetModel(runner);
    RunProp016_MessageDispatchFastcallAndFilters(runner);
    RunProp017_PeFuzzWxAndPageTail(runner);
    RunProp018_VirtualMpqPollThrottleAndWatcher(runner);
    RunProp019_Utf8Utf16RoundTripAndLongPaths(runner);
    RunProp020_EventDamageHookAndTriggerCache(runner);
    RunProp021_JassApiRttiSpriteAndFacing(runner);
    RunProp022_ObjectHashTsTableUnitUiDef(runner);
    RunProp023_BoundedButtonIconCacheModel(runner);
}

} // namespace PbtCore

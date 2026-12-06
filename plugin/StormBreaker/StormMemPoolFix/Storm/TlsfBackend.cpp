#include "pch.h"

#include "MemoryBackend.h"
#include "StormInternalUtils.h"
#include "Base/Logger.h"
#include "tlsf.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using StormInternalUtils::AtomicLatencyHistogram;
using StormInternalUtils::AtomicUpdateMax;
using StormInternalUtils::ExpandAddrEnvelope;
using StormInternalUtils::MergeLatencyHistogram;
using StormInternalUtils::PageRange64K;
using StormInternalUtils::ParsePageRange64K;
using StormInternalUtils::RegisterPageBits64K;
using StormInternalUtils::SafeMemCopyBytes;
using StormInternalUtils::ScopedSrwExclusive;
using StormInternalUtils::UnregisterPageBits64K;

constexpr size_t kTlsfShardCount = 4;
constexpr size_t kTlsfShardBudgetAlignment = 64u * 1024u;
constexpr size_t kTlsfShardAutoGrowthMaximum = 4u * 1024u * 1024u;
constexpr size_t kTlsfShardDirectorySlots = size_t{1} << 16;
constexpr size_t kTlsfPageBitsetWords = kTlsfShardDirectorySlots / 32u;
constexpr uintptr_t kStormSignedAddressLimit = 0x80000000u;

std::atomic<uint32_t> g_nextTlsfShardAffinity{0};
thread_local uint32_t g_tlsfShardAffinity = UINT32_MAX;

#if defined(STORMBREAKER_TESTING)
std::atomic<bool> g_tlsfRangeIndexEnabled{true};
std::atomic<int32_t> g_tlsfShardExtendFailure{-1};
std::atomic<bool> g_tlsfMainPoolDecommitEnabled{false};
std::atomic<bool> g_tlsfTopDownEnabled{false};
std::atomic<bool> g_tlsfConstantTimeEmptyCheckEnabled{true};
std::atomic<size_t> g_tlsfWarmEmptyPoolLimit{0};
thread_local int32_t g_tlsfShardAffinityOverride = -1;
#endif

size_t PreferredTlsfShard() noexcept {
#if defined(STORMBREAKER_TESTING)
    if (g_tlsfShardAffinityOverride >= 0) return static_cast<size_t>(g_tlsfShardAffinityOverride);
#endif
    if (g_tlsfShardAffinity == UINT32_MAX) {
        g_tlsfShardAffinity = g_nextTlsfShardAffinity.fetch_add(1, std::memory_order_relaxed) % kTlsfShardCount;
    }
    return g_tlsfShardAffinity;
}

void RememberPreferredTlsfShard(size_t shard) noexcept {
#if defined(STORMBREAKER_TESTING)
    if (g_tlsfShardAffinityOverride >= 0) return;
#endif
    g_tlsfShardAffinity = static_cast<uint32_t>(shard);
}

bool SplitTlsfShardBudget(size_t total, size_t minimumPerShard,
                          std::array<size_t, kTlsfShardCount>& split) noexcept {
    if (total == 0 || total % kTlsfShardBudgetAlignment != 0) return false;
    const size_t minUnits = (minimumPerShard + kTlsfShardBudgetAlignment - 1) / kTlsfShardBudgetAlignment;
    const size_t totalUnits = total / kTlsfShardBudgetAlignment;
    if (minUnits == 0 || totalUnits < minUnits * kTlsfShardCount) return false;
    const size_t baseUnits = totalUnits / kTlsfShardCount;
    const size_t rem = totalUnits % kTlsfShardCount;
    for (size_t s = 0; s < kTlsfShardCount; ++s) {
        const size_t units = baseUnits + (s < rem ? 1u : 0u);
        if (units < minUnits) return false;
        split[s] = units * kTlsfShardBudgetAlignment;
    }
    return true;
}

class SharedTlsfReservationBudget {
public:
    void Configure(size_t maximumBytes) noexcept {
        maximumBytes_ = maximumBytes;
        reservedBytes_.store(0, std::memory_order_relaxed);
        peakReservedBytes_.store(0, std::memory_order_relaxed);
    }

    bool TryReserve(size_t bytes) noexcept {
        size_t cur = reservedBytes_.load(std::memory_order_relaxed);
        for (;;) {
            if (cur > maximumBytes_ || bytes > maximumBytes_ - cur) return false;
            const size_t updated = cur + bytes;
            if (reservedBytes_.compare_exchange_weak(cur, updated, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                AtomicUpdateMax(peakReservedBytes_, updated);
                return true;
            }
        }
    }

    void Release(size_t bytes) noexcept {
        if (bytes == 0) return;
        size_t cur = reservedBytes_.load(std::memory_order_relaxed);
        for (;;) {
            if (bytes > cur) return;
            if (reservedBytes_.compare_exchange_weak(cur, cur - bytes, std::memory_order_acq_rel, std::memory_order_relaxed)) return;
        }
    }

    size_t GetReservedBytes() const noexcept { return reservedBytes_.load(std::memory_order_relaxed); }
    size_t GetAvailableBytes() const noexcept {
        const size_t r = GetReservedBytes();
        return r < maximumBytes_ ? maximumBytes_ - r : 0;
    }
    size_t GetPeakReservedBytes() const noexcept { return peakReservedBytes_.load(std::memory_order_relaxed); }
    void ResetPeak() noexcept { peakReservedBytes_.store(GetReservedBytes(), std::memory_order_relaxed); }

private:
    size_t maximumBytes_ = 0;
    std::atomic<size_t> reservedBytes_{0};
    std::atomic<size_t> peakReservedBytes_{0};
};

class TlsfPageBitset {
public:
    bool RegisterRange(void* base, size_t size) noexcept {
        return RegisterPageBits64K(writerLock_, minAddr_, maxAddrInclusive_, pageBits_.data(), base, size);
    }

    void UnregisterRange(void* base, size_t size) noexcept {
        UnregisterPageBits64K(writerLock_, minAddr_, maxAddrInclusive_, pageBits_.data(), kTlsfPageBitsetWords, base, size);
    }

    bool Contains(const void* pointer) const noexcept {
        if (!pointer) return false;
        const uintptr_t addr = reinterpret_cast<uintptr_t>(pointer);
        if (addr < minAddr_.load(std::memory_order_acquire) ||
            addr > maxAddrInclusive_.load(std::memory_order_acquire)) return false;
        const uint32_t page = static_cast<uint32_t>(addr >> 16);
        return (pageBits_[page >> 5].load(std::memory_order_acquire) & (uint32_t{1} << (page & 31u))) != 0;
    }

private:
    static_assert(std::atomic<uintptr_t>::is_always_lock_free);
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    SRWLOCK writerLock_ = SRWLOCK_INIT;
    std::atomic<uintptr_t> minAddr_{UINTPTR_MAX};
    std::atomic<uintptr_t> maxAddrInclusive_{0};
    std::array<std::atomic<uint32_t>, kTlsfPageBitsetWords> pageBits_{};
};

class TlsfShardDirectory {
public:
    bool RegisterRange(void* base, size_t size, size_t shard) noexcept {
        PageRange64K range{};
        if (shard >= kTlsfShardCount || !ParsePageRange64K(base, size, range)) return false;
        const uint8_t encoded = static_cast<uint8_t>(shard + 1u);

        ScopedSrwExclusive guard(writerLock_);
        for (uint32_t slot = range.firstPage; slot <= range.lastPage; ++slot) {
            uint8_t expected = 0;
            if (!owners_[slot].compare_exchange_strong(expected, encoded, std::memory_order_release, std::memory_order_relaxed)) {
                while (slot != range.firstPage) {
                    --slot;
                    expected = encoded;
                    owners_[slot].compare_exchange_strong(expected, 0, std::memory_order_release, std::memory_order_relaxed);
                }
                return false;
            }
        }
        ExpandAddrEnvelope(minAddr_, maxAddrInclusive_, range.firstPage, range.lastPage);
        return true;
    }

    void UnregisterRange(void* base, size_t size, size_t shard) noexcept {
        PageRange64K range{};
        if (shard >= kTlsfShardCount || !ParsePageRange64K(base, size, range)) return;
        const uint8_t encoded = static_cast<uint8_t>(shard + 1u);

        ScopedSrwExclusive guard(writerLock_);
        for (uint32_t slot = range.firstPage; slot <= range.lastPage; ++slot) {
            uint8_t expected = encoded;
            owners_[slot].compare_exchange_strong(expected, 0, std::memory_order_acq_rel, std::memory_order_relaxed);
        }
        size_t newMin = kTlsfShardDirectorySlots;
        for (size_t s = 0; s < kTlsfShardDirectorySlots; ++s) {
            if (owners_[s].load(std::memory_order_relaxed) != 0) { newMin = s; break; }
        }
        if (newMin >= kTlsfShardDirectorySlots) {
            minAddr_.store(UINTPTR_MAX, std::memory_order_release);
            maxAddrInclusive_.store(0, std::memory_order_release);
            return;
        }
        size_t newMax = newMin;
        for (size_t s = kTlsfShardDirectorySlots; s-- > 0;) {
            if (owners_[s].load(std::memory_order_relaxed) != 0) { newMax = s; break; }
        }
        minAddr_.store(static_cast<uintptr_t>(newMin) << 16, std::memory_order_release);
        maxAddrInclusive_.store((static_cast<uintptr_t>(newMax) << 16) | 0xFFFFu, std::memory_order_release);
    }

    size_t Lookup(const void* pointer) const noexcept {
        if (!pointer) return kTlsfShardCount;
        const uintptr_t addr = reinterpret_cast<uintptr_t>(pointer);
        if (addr < minAddr_.load(std::memory_order_acquire) ||
            addr > maxAddrInclusive_.load(std::memory_order_acquire)) return kTlsfShardCount;
        const uint8_t enc = owners_[addr >> 16].load(std::memory_order_acquire);
        return (enc >= 1u && enc <= kTlsfShardCount) ? static_cast<size_t>(enc - 1u) : kTlsfShardCount;
    }

    size_t CountRegisteredSlots() const noexcept {
        size_t count = 0;
        for (const auto& owner : owners_) count += owner.load(std::memory_order_relaxed) != 0 ? 1u : 0u;
        return count;
    }

    void Reset() noexcept {
        ScopedSrwExclusive guard(writerLock_);
        minAddr_.store(UINTPTR_MAX, std::memory_order_release);
        maxAddrInclusive_.store(0, std::memory_order_release);
        for (auto& owner : owners_) owner.store(0, std::memory_order_relaxed);
    }

private:
    static_assert(std::atomic<uint8_t>::is_always_lock_free);
    SRWLOCK writerLock_ = SRWLOCK_INIT;
    std::atomic<uintptr_t> minAddr_{UINTPTR_MAX};
    std::atomic<uintptr_t> maxAddrInclusive_{0};
    std::array<std::atomic<uint8_t>, kTlsfShardDirectorySlots> owners_{};
};

bool TlsfRangeIndexEnabled() noexcept {
#if defined(STORMBREAKER_TESTING)
    return g_tlsfRangeIndexEnabled.load(std::memory_order_relaxed);
#else
    return true;
#endif
}

bool TlsfMainPoolDecommitEnabled() noexcept {
#if defined(STORMBREAKER_TESTING)
    return g_tlsfMainPoolDecommitEnabled.load(std::memory_order_relaxed);
#else
    return false;
#endif
}

bool TlsfConstantTimeEmptyCheckEnabled() noexcept {
#if defined(STORMBREAKER_TESTING)
    return g_tlsfConstantTimeEmptyCheckEnabled.load(std::memory_order_relaxed);
#else
    return true;
#endif
}

size_t TlsfWarmEmptyPoolLimit() noexcept {
#if defined(STORMBREAKER_TESTING)
    return g_tlsfWarmEmptyPoolLimit.load(std::memory_order_relaxed);
#else
    return 1;
#endif
}

bool ResolveTlsfTopDownEnabled(bool* enabled) noexcept {
    if (!enabled) return false;
#if defined(STORMBREAKER_TESTING)
    *enabled = g_tlsfTopDownEnabled.load(std::memory_order_relaxed);
    return true;
#else
    char policy[24]{};
    const DWORD length = GetEnvironmentVariableA("STORMBREAKER_TLSF_ADDRESS_POLICY", policy, static_cast<DWORD>(sizeof(policy)));
    if (length == 0) { *enabled = false; return true; }
    if (length >= sizeof(policy)) {
        Logger::GetInstance().LogError("STORMBREAKER_TLSF_ADDRESS_POLICY is too long");
        return false;
    }
    if (_stricmp(policy, "clustered") == 0 || _stricmp(policy, "top-down") == 0 || std::strcmp(policy, "1") == 0) {
        *enabled = true;
        return true;
    }
    if (_stricmp(policy, "system") == 0 || _stricmp(policy, "bottom-up") == 0 || std::strcmp(policy, "0") == 0) {
        *enabled = false;
        return true;
    }
    Logger::GetInstance().LogError("Invalid STORMBREAKER_TLSF_ADDRESS_POLICY=%s; expected clustered or system", policy);
    return false;
#endif
}

DWORD TlsfReserveCommitFlags(bool topDown) noexcept {
    return MEM_COMMIT | MEM_RESERVE | (topDown ? MEM_TOP_DOWN : 0u);
}

bool IsStormCompatibleAddressRange(const void* base, size_t size) noexcept {
    if (!base || size == 0) return false;
    const uintptr_t start = reinterpret_cast<uintptr_t>(base);
    return start < kStormSignedAddressLimit && size <= kStormSignedAddressLimit - start;
}

void* EnforceStormCompatibleAddressRange(void* base, size_t size, const char* purpose) noexcept {
    if (!base || IsStormCompatibleAddressRange(base, size)) return base;
    Logger::GetInstance().LogWarning(
        "TLSF rejected >=0x80000000 address range: purpose=%s, base=%p, size=%zu",
        purpose ? purpose : "unknown", base, size);
    VirtualFree(base, 0, MEM_RELEASE);
    return nullptr;
}

class GrowthLatencyScope {
public:
    GrowthLatencyScope()
        : enabled_(MemoryPool::IsLatencyTrackingEnabled()),
          start_(enabled_ ? Clock::now() : Clock::time_point{}) {}
    ~GrowthLatencyScope() {
        if (!enabled_) return;
        const uint64_t ns = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_).count());
        MemoryPool::RecordGrowthLatency(ns);
    }
private:
    bool enabled_;
    Clock::time_point start_;
};

bool IsPointerInRange(void* ptr, void* base, size_t size) noexcept {
    if (!ptr || !base) return false;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t start = reinterpret_cast<uintptr_t>(base);
    return addr >= start && addr - start < size;
}

void* SafeTlsfMalloc(tlsf_t tlsf, size_t size) {
    __try { return tlsf_malloc(tlsf, size); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF malloc exception: size=%zu, code=0x%08X", size, GetExceptionCode());
        return nullptr;
    }
}

void* SafeTlsfMemalign(tlsf_t tlsf, size_t alignment, size_t size) {
    __try { return tlsf_memalign(tlsf, alignment, size); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF memalign exception: align=%zu, size=%zu, code=0x%08X", alignment, size, GetExceptionCode());
        return nullptr;
    }
}

void* SafeTlsfRealloc(tlsf_t tlsf, void* ptr, size_t size) {
    __try { return tlsf_realloc(tlsf, ptr, size); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF realloc exception: ptr=%p, size=%zu, code=0x%08X", ptr, size, GetExceptionCode());
        return nullptr;
    }
}

void* SafeTlsfReallocInPlace(tlsf_t tlsf, void* ptr, size_t size) {
    __try { return tlsf_realloc_in_place(tlsf, ptr, size); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF in-place realloc exception: ptr=%p, size=%zu, code=0x%08X", ptr, size, GetExceptionCode());
        return nullptr;
    }
}

bool SafeTlsfFree(tlsf_t tlsf, void* ptr) {
    __try { tlsf_free(tlsf, ptr); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF free exception: ptr=%p, code=0x%08X", ptr, GetExceptionCode());
        return false;
    }
}

size_t SafeTlsfBlockSize(void* ptr) {
    __try { return tlsf_block_size(ptr); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF block_size exception: ptr=%p, code=0x%08X", ptr, GetExceptionCode());
        return 0;
    }
}

void TlsfUsedBlockWalker(void*, size_t, int used, void* user) {
    if (used) *static_cast<bool*>(user) = true;
}

bool SafeTlsfPoolIsEmpty(pool_t pool) {
    bool hasAllocated = false;
    __try {
        if (TlsfConstantTimeEmptyCheckEnabled()) return tlsf_pool_is_empty(pool) != 0;
        tlsf_walk_pool(pool, TlsfUsedBlockWalker, &hasAllocated);
        return !hasAllocated;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF pool empty-check exception: pool=%p, code=0x%08X", pool, GetExceptionCode());
        return false;
    }
}

bool SafeTlsfExactBlock(void* ptr, void* rangeBase, size_t rangeSize) {
    __try { return tlsf_block_is_valid_in_range(ptr, rangeBase, rangeSize) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogError("TLSF exact-block validation exception: ptr=%p, code=0x%08X", ptr, GetExceptionCode());
        return false;
    }
}

struct CrossShardMoveContext {
    void* destination;
    size_t expectedOldUsableSize;
    size_t newSize;
};

bool CopyBlockForCrossShardMove(void* ptr, size_t actualUsableSize, void* context) noexcept {
    const auto* move = static_cast<const CrossShardMoveContext*>(context);
    if (!move || !move->destination || actualUsableSize == 0 || actualUsableSize != move->expectedOldUsableSize) return false;
    return SafeMemCopyBytes(move->destination, ptr, (std::min)(actualUsableSize, move->newSize));
}

struct TlsfVisitContext {
    MemoryPool::Internal::BackendBlockVisitor visitor;
    void* context;
    bool keepVisiting;
};

void TlsfBlockWalker(void* ptr, size_t size, int used, void* user) {
    auto* visit = static_cast<TlsfVisitContext*>(user);
    if (used && visit->keepVisiting) visit->keepVisiting = visit->visitor(ptr, size, visit->context);
}

class TlsfShardedBackend;

class TlsfBackend final : public MemoryPool::Internal::MemoryBackend {
public:
    explicit TlsfBackend(SharedTlsfReservationBudget* sharedReservationBudget = nullptr,
                         TlsfShardDirectory* shardDirectory = nullptr,
                         size_t shardIndex = 0, bool registerInGlobalFilter = false)
        : sharedReservationBudget_(sharedReservationBudget),
          shardDirectory_(shardDirectory), shardIndex_(shardIndex),
          registerInGlobalFilter_(registerInGlobalFilter) {}

    ~TlsfBackend() override { Shutdown(); }

    MemoryPool::BackendKind GetKind() const override { return MemoryPool::BackendKind::Tlsf; }
    const char* GetName() const override { return "tlsf"; }

    bool Initialize(const MemoryPool::Config& config) override {
        if (tlsfHandle_) return true;
        config_ = config;
        if (!ResolveTlsfTopDownEnabled(&topDownEnabled_)) return false;
        tlsf_toggle_optimized_memory_locality(0);
        Logger::GetInstance().LogInfo(
            "Initializing TLSF backend: initial=%zu MB, max=%zu MB, growth=%zu MB, address=%s",
            config_.initialSize / (1024 * 1024), config_.maxSize / (1024 * 1024),
            config_.extendGranularity / (1024 * 1024), topDownEnabled_ ? "clustered" : "system");

        if (sharedReservationBudget_ && !sharedReservationBudget_->TryReserve(config_.initialSize)) {
            Logger::GetInstance().LogError("TLSF shard initial reservation exceeds aggregate budget: size=%zu", config_.initialSize);
            return false;
        }
        auto failInit = [&]() {
            if (mainPool_) { VirtualFree(mainPool_, 0, MEM_RELEASE); mainPool_ = nullptr; }
            tlsfHandle_ = nullptr;
            if (sharedReservationBudget_) sharedReservationBudget_->Release(config_.initialSize);
            return false;
        };

        mainPool_ = EnforceStormCompatibleAddressRange(
            VirtualAlloc(nullptr, config_.initialSize, TlsfReserveCommitFlags(topDownEnabled_), PAGE_READWRITE),
            config_.initialSize, "main");
        if (!mainPool_ && topDownEnabled_) {
            Logger::GetInstance().LogWarning("TLSF clustered main-pool allocation failed; retrying system placement");
            topDownEnabled_ = false;
            mainPool_ = EnforceStormCompatibleAddressRange(
                VirtualAlloc(nullptr, config_.initialSize, TlsfReserveCommitFlags(false), PAGE_READWRITE),
                config_.initialSize, "main-system-fallback");
        }
        if (!mainPool_) {
            Logger::GetInstance().LogError("TLSF main pool VirtualAlloc failed: size=%zu, error=%lu", config_.initialSize, GetLastError());
            return failInit();
        }
        tlsfHandle_ = tlsf_create_with_pool(mainPool_, config_.initialSize);
        if (!tlsfHandle_) {
            Logger::GetInstance().LogError("TLSF main pool creation failed");
            return failInit();
        }
        if (!RegisterManagedRange(mainPool_, config_.initialSize)) {
            Logger::GetInstance().LogError("TLSF address directory rejected main pool: shard=%zu, base=%p, size=%zu",
                                           shardIndex_, mainPool_, config_.initialSize);
            return failInit();
        }

        ConfigureMainPoolDecommitRange();
        reservedBytes_.store(config_.initialSize, std::memory_order_relaxed);
        committedBytes_.store(config_.initialSize, std::memory_order_relaxed);
        peakReservedBytes_.store(config_.initialSize, std::memory_order_relaxed);
        peakCommittedBytes_.store(config_.initialSize, std::memory_order_relaxed);
        return true;
    }

    void Shutdown() override {
        if (!mainPool_ && !tlsfHandle_) return;
        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        for (const ExtraPool& pool : extraPools_) {
            UnregisterManagedRange(pool.base, pool.size);
            if (pool.base) VirtualFree(pool.base, 0, MEM_RELEASE);
        }
        extraPools_.clear();
        if (mainPool_) {
            UnregisterManagedRange(mainPool_, config_.initialSize);
            VirtualFree(mainPool_, 0, MEM_RELEASE);
            mainPool_ = nullptr;
        }
        tlsfHandle_ = nullptr;
        const size_t released = static_cast<size_t>(reservedBytes_.exchange(0, std::memory_order_relaxed));
        committedBytes_.store(0, std::memory_order_relaxed);
        if (sharedReservationBudget_) sharedReservationBudget_->Release(released);
    }

    void* Allocate(size_t size, size_t* usableSize) override {
        return AllocateWithGrowth(size, tlsf_align_size(), nullptr, usableSize,
                                  [this, size]() { return SafeTlsfMalloc(tlsfHandle_, size); });
    }

    void* AllocateAligned(size_t size, size_t alignment, size_t* usableSize) override {
        return AllocateWithGrowth(size, alignment, nullptr, usableSize,
                                  [this, alignment, size]() { return SafeTlsfMemalign(tlsfHandle_, alignment, size); });
    }

    void* Reallocate(void* ptr, size_t newSize, size_t* usableSize) override {
        if (usableSize) *usableSize = 0;
        if (!ptr) return Allocate(newSize, usableSize);
        if (newSize == 0) { Free(ptr); return nullptr; }
        return AllocateWithGrowth(newSize, tlsf_align_size(), ptr, usableSize,
                                  [this, ptr, newSize]() { return SafeTlsfRealloc(tlsfHandle_, ptr, newSize); });
    }

    void* ReallocateInPlace(void* ptr, size_t newSize, size_t* oldUsableSize, size_t* newUsableSize,
                            MemoryPool::Internal::BackendFreeValidator validator = nullptr,
                            MemoryPool::Internal::BackendInPlaceCommit onCommit = nullptr,
                            void* context = nullptr) override {
        if (oldUsableSize) *oldUsableSize = 0;
        if (newUsableSize) *newUsableSize = 0;
        if (!ptr || newSize == 0) return nullptr;

        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        if (!EnsureMainPoolCommittedLocked() || !tlsfHandle_ || !IsExactAllocatedBlockLocked(ptr)) return nullptr;

        const size_t prevUsable = SafeTlsfBlockSize(ptr);
        if (prevUsable == 0 || (validator && !validator(ptr, prevUsable, context))) return nullptr;
        if (oldUsableSize) *oldUsableSize = prevUsable;

        void* result = SafeTlsfReallocInPlace(tlsfHandle_, ptr, newSize);
        if (result) {
            size_t committedUsable = 0;
            SetUsableSize(result, newSize, &committedUsable);
            if (newUsableSize) *newUsableSize = committedUsable;
            if (onCommit) onCommit(result, committedUsable, context);
        }
        return result;
    }

    size_t Free(void* ptr) override { return FreeConditional(ptr, nullptr, nullptr); }

    size_t FreeConditional(void* ptr, MemoryPool::Internal::BackendFreeValidator validator, void* context) override {
        if (!ptr) return 0;
        std::vector<void*> deferredFrees;
        size_t usable = 0;
        {
            std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
            LockIfEnabled(lock);
            if (!tlsfHandle_ || !IsExactAllocatedBlockLocked(ptr)) return 0;

            pool_t extraHandle = nullptr;
            if (!IsPointerInRange(ptr, mainPool_, config_.initialSize)) {
                if (const ExtraPool* ep = FindExtraPoolLocked(ptr)) extraHandle = ep->handle;
            }
            usable = SafeTlsfBlockSize(ptr);
            if (usable == 0 || (validator && !validator(ptr, usable, context))) return 0;
            if (!SafeTlsfFree(tlsfHandle_, ptr)) return 0;

            if (extraHandle && SafeTlsfPoolIsEmpty(extraHandle) &&
                ReclaimEmptyExtraPoolsLocked(TlsfWarmEmptyPoolLimit(), &deferredFrees) != 0) {
                trimCount_.fetch_add(1, std::memory_order_relaxed);
            }
        }
        // INV-21: UnregisterManagedRange already completed under poolMutex_; run VirtualFree unlocked.
        for (void* base : deferredFrees) {
            VirtualFree(base, 0, MEM_RELEASE);
        }
        return usable;
    }

    MemoryPool::BatchFreeResult FreeBatch(const MemoryPool::BatchFreeEntry* entries, size_t count) override {
        MemoryPool::BatchFreeResult result{};
        if ((!entries && count != 0) || !tlsfHandle_) return result;
        std::vector<void*> deferredFrees;
        {
            std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
            LockIfEnabled(lock);
            for (; result.freedCount < count; ++result.freedCount) {
                void* const ptr = entries[result.freedCount].pointer;
                if (!ptr || !IsExactAllocatedBlockLocked(ptr)) break;
                const size_t usable = SafeTlsfBlockSize(ptr);
                if (usable == 0 || !SafeTlsfFree(tlsfHandle_, ptr)) break;
                result.usableBytes += usable;
            }
            if (result.freedCount != 0 && ReclaimEmptyExtraPoolsLocked(TlsfWarmEmptyPoolLimit(), &deferredFrees) != 0) {
                trimCount_.fetch_add(1, std::memory_order_relaxed);
            }
        }
        for (void* base : deferredFrees) {
            VirtualFree(base, 0, MEM_RELEASE);
        }
        return result;
    }

    bool IsFromBackend(void* ptr) const override {
        if (!ptr || !mainPool_) return false;
        std::shared_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        return IsFromBackendLocked(ptr);
    }

    bool MayContainAddress(const void* ptr) const override {
        return mainPool_ && addressDirectory_.Contains(ptr);
    }

    bool QueryAllocation(void* ptr, size_t* usableSize) const override {
        if (usableSize) *usableSize = 0;
        if (!ptr || !mainPool_) return false;
        std::shared_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        if (!IsExactAllocatedBlockLocked(ptr)) return false;
        const size_t measured = SafeTlsfBlockSize(ptr);
        if (measured == 0) return false;
        if (usableSize) *usableSize = measured;
        return true;
    }

    size_t GetBlockSize(void* ptr) const override {
        size_t usable = 0;
        return QueryAllocation(ptr, &usable) ? usable : 0;
    }

    bool VisitAllocatedBlocks(MemoryPool::Internal::BackendBlockVisitor visitor, void* context) const override {
        if (!visitor || !tlsfHandle_) return false;
        std::shared_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        return VisitAllocatedBlocksLocked(visitor, context);
    }

    bool Extend(size_t additionalSize) override {
        if (!tlsfHandle_ || additionalSize == 0) return false;
        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        bool reclaimed = false;
        auto fitsBudget = [&]() {
            const size_t cur = static_cast<size_t>(reservedBytes_.load(std::memory_order_relaxed));
            return cur < config_.maxSize && additionalSize <= config_.maxSize - cur;
        };
        auto tryReclaim = [&]() {
            reclaimed = true;
            if (ReclaimEmptyExtraPoolsLocked(0) == 0) return false;
            trimCount_.fetch_add(1, std::memory_order_relaxed);
            return true;
        };
        if (!fitsBudget()) {
            tryReclaim();
            if (!fitsBudget()) return false;
        }
        if (AddExtraPool(additionalSize)) return true;
        if (!reclaimed && tryReclaim() && fitsBudget()) return AddExtraPool(additionalSize);
        return false;
    }

    size_t ReclaimAllEmptyExtraPools() {
        if (!tlsfHandle_) return 0;
        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        const size_t reclaimed = ReclaimEmptyExtraPoolsLocked(0);
        if (reclaimed != 0) trimCount_.fetch_add(1, std::memory_order_relaxed);
        return reclaimed;
    }

    void Trim() override {
        if (!tlsfHandle_) return;
        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        ReclaimEmptyExtraPoolsLocked();
        DecommitEmptyMainPoolLocked();
        trimCount_.fetch_add(1, std::memory_order_relaxed);
    }

    void Compact() override {}
    void SetThreadSafety(bool enabled) override { threadSafeEnabled_.store(enabled, std::memory_order_release); }

    MemoryPool::Internal::BackendStats GetStats() const override {
        return {
            reservedBytes_.load(std::memory_order_relaxed),
            committedBytes_.load(std::memory_order_relaxed),
            peakReservedBytes_.load(std::memory_order_relaxed),
            peakCommittedBytes_.load(std::memory_order_relaxed),
            growthCount_.load(std::memory_order_relaxed),
            trimCount_.load(std::memory_order_relaxed),
            lockWaitCount_.load(std::memory_order_relaxed),
            lockWaitNanoseconds_.load(std::memory_order_relaxed),
            maxLockWaitNanoseconds_.load(std::memory_order_relaxed),
            lockWaitLatency_.Snapshot()
        };
    }

    void ResetStats() override {
        peakReservedBytes_.store(reservedBytes_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        peakCommittedBytes_.store(committedBytes_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        growthCount_.store(0, std::memory_order_relaxed);
        trimCount_.store(0, std::memory_order_relaxed);
        lockWaitCount_.store(0, std::memory_order_relaxed);
        lockWaitNanoseconds_.store(0, std::memory_order_relaxed);
        maxLockWaitNanoseconds_.store(0, std::memory_order_relaxed);
        lockWaitLatency_.Reset();
    }

    void* GetNativeHandle() const override { return tlsfHandle_; }

    size_t GetPoolCount() const override {
        if (!mainPool_) return 0;
        std::shared_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        return 1 + extraPools_.size();
    }

    void DumpPoolInfo() const override {
        std::shared_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        Logger::GetInstance().LogInfo("TLSF main pool: base=%p, size=%zu MB", mainPool_, config_.initialSize / (1024 * 1024));
        for (size_t i = 0; i < extraPools_.size(); ++i) {
            Logger::GetInstance().LogInfo("TLSF extra pool #%zu: base=%p, size=%zu MB",
                                          i + 1, extraPools_[i].base, extraPools_[i].size / (1024 * 1024));
        }
    }

    bool Validate() const override {
        if (!tlsfHandle_) return false;
        std::shared_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        return ValidateLocked();
    }

private:
    friend class TlsfShardedBackend;

    template <typename TryFn>
    void* AllocateWithGrowth(size_t size, size_t alignment, void* exactCheckPtr,
                             size_t* usableSize, TryFn&& tryOp) {
        if (usableSize) *usableSize = 0;
        if (size == 0) return nullptr;
        {
            std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
            LockIfEnabled(lock);
            if (!EnsureMainPoolCommittedLocked()) return nullptr;
            if (exactCheckPtr && !IsExactAllocatedBlockLocked(exactCheckPtr)) return nullptr;
            if (void* ptr = tryOp()) {
                SetUsableSize(ptr, size, usableSize);
                return ptr;
            }
        }
        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        if (!EnsureMainPoolCommittedLocked()) return nullptr;
        if (exactCheckPtr && !IsExactAllocatedBlockLocked(exactCheckPtr)) return nullptr;
        if (void* ptr = tryOp()) {
            SetUsableSize(ptr, size, usableSize);
            return ptr;
        }
        if (ReclaimEmptyExtraPoolsLocked() != 0) trimCount_.fetch_add(1, std::memory_order_relaxed);
        const size_t extendSize = CalculateExtendSize(size, alignment);
        void* addedPoolBase = nullptr;
        void* ptr = nullptr;
        if (extendSize != 0 && AddExtraPool(extendSize, &addedPoolBase)) {
            ptr = tryOp();
            if (!ptr && addedPoolBase) RemoveEmptyExtraPoolLocked(addedPoolBase);
        }
        if (ptr) SetUsableSize(ptr, size, usableSize);
        return ptr;
    }

    template <typename TryFn>
    void* AllocateNoGrowth(size_t size, size_t* usableSize, TryFn&& tryOp) {
        if (usableSize) *usableSize = 0;
        std::unique_lock<std::shared_mutex> lock(poolMutex_, std::defer_lock);
        LockIfEnabled(lock);
        if (!EnsureMainPoolCommittedLocked()) return nullptr;
        void* ptr = tryOp();
        if (ptr) SetUsableSize(ptr, size, usableSize);
        return ptr;
    }

    void* AllocateWithoutGrowth(size_t size, size_t* usableSize) {
        return AllocateNoGrowth(size, usableSize, [this, size]() { return SafeTlsfMalloc(tlsfHandle_, size); });
    }

    void* AllocateAlignedWithoutGrowth(size_t size, size_t alignment, size_t* usableSize) {
        return AllocateNoGrowth(size, usableSize, [this, alignment, size]() { return SafeTlsfMemalign(tlsfHandle_, alignment, size); });
    }

    bool ValidateLocked() const {
        if (tlsf_check(tlsfHandle_) != 0) return false;
        if (!mainPoolInteriorDecommitted_ && tlsf_check_pool(tlsf_get_pool(tlsfHandle_)) != 0) return false;
        for (const ExtraPool& pool : extraPools_) {
            if (tlsf_check_pool(pool.handle) != 0) return false;
        }
        return true;
    }

    bool VisitAllocatedBlocksLocked(MemoryPool::Internal::BackendBlockVisitor visitor, void* context) const {
        TlsfVisitContext visit{visitor, context, true};
        tlsf_walk_pool(tlsf_get_pool(tlsfHandle_), TlsfBlockWalker, &visit);
        for (const ExtraPool& pool : extraPools_) {
            if (!visit.keepVisiting) break;
            tlsf_walk_pool(pool.handle, TlsfBlockWalker, &visit);
        }
        return visit.keepVisiting;
    }

    struct ExtraPool { void* base; size_t size; pool_t handle; };

    template <typename Lock>
    void LockIfEnabled(Lock& lock) const {
        if (!threadSafeEnabled_.load(std::memory_order_acquire) || lock.try_lock()) return;
        if (!MemoryPool::IsLatencyTrackingEnabled()) { lock.lock(); return; }
        const Clock::time_point start = Clock::now();
        lock.lock();
        const uint64_t waitNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
        lockWaitCount_.fetch_add(1, std::memory_order_relaxed);
        lockWaitNanoseconds_.fetch_add(waitNs, std::memory_order_relaxed);
        AtomicUpdateMax(maxLockWaitNanoseconds_, waitNs);
        lockWaitLatency_.Record(waitNs);
    }

    static void SetUsableSize(void* ptr, size_t requestedSize, size_t* usableSize) {
        if (!usableSize) return;
        const size_t measured = SafeTlsfBlockSize(ptr);
        *usableSize = measured < requestedSize ? requestedSize : measured;
    }

    void ConfigureMainPoolDecommitRange() {
        mainPoolDecommitBase_ = nullptr;
        mainPoolDecommitSize_ = 0;
        mainPoolInteriorDecommitted_ = false;
        if (!TlsfMainPoolDecommitEnabled() || shardDirectory_ || !mainPool_ || !tlsfHandle_) return;

        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        const uintptr_t pageSize = si.dwPageSize;
        if (pageSize == 0 || (pageSize & (pageSize - 1u)) != 0u) return;
        const uintptr_t mask = pageSize - 1u;
        const uintptr_t poolStart = reinterpret_cast<uintptr_t>(tlsf_get_pool(tlsfHandle_));
        const uintptr_t allocEnd = reinterpret_cast<uintptr_t>(mainPool_) + config_.initialSize;
        if (poolStart >= allocEnd || allocEnd == 0) return;
        const uintptr_t interiorBegin = (poolStart + pageSize) & ~mask;
        const uintptr_t lastPage = (allocEnd - 1u) & ~mask;
        if (interiorBegin >= lastPage) return;
        mainPoolDecommitBase_ = reinterpret_cast<void*>(interiorBegin);
        mainPoolDecommitSize_ = lastPage - interiorBegin;
    }

    bool EnsureMainPoolCommittedLocked() {
        if (!mainPoolInteriorDecommitted_) return true;
        if (VirtualAlloc(mainPoolDecommitBase_, mainPoolDecommitSize_, MEM_COMMIT, PAGE_READWRITE) != mainPoolDecommitBase_) {
            Logger::GetInstance().LogError("TLSF main-pool recommit failed: base=%p, size=%zu, error=%lu",
                                           mainPoolDecommitBase_, mainPoolDecommitSize_, GetLastError());
            return false;
        }
        mainPoolInteriorDecommitted_ = false;
        committedBytes_.fetch_add(mainPoolDecommitSize_, std::memory_order_relaxed);
        return true;
    }

    bool DecommitEmptyMainPoolLocked() {
        if (!mainPoolDecommitBase_ || mainPoolDecommitSize_ == 0 || mainPoolInteriorDecommitted_) return false;
        if (!SafeTlsfPoolIsEmpty(tlsf_get_pool(tlsfHandle_)) ||
            !VirtualFree(mainPoolDecommitBase_, mainPoolDecommitSize_, MEM_DECOMMIT)) return false;
        mainPoolInteriorDecommitted_ = true;
        committedBytes_.fetch_sub(mainPoolDecommitSize_, std::memory_order_relaxed);
        return true;
    }

    bool IsFromBackendLocked(void* ptr) const {
        if (IsPointerInRange(ptr, mainPool_, config_.initialSize)) return true;
        if (TlsfRangeIndexEnabled()) return FindExtraPoolLocked(ptr) != nullptr;
        for (const ExtraPool& pool : extraPools_) {
            if (IsPointerInRange(ptr, pool.base, pool.size)) return true;
        }
        return false;
    }

    bool IsExactAllocatedBlockLocked(void* ptr) const {
        void* const mainArena = tlsfHandle_ ? tlsf_get_pool(tlsfHandle_) : nullptr;
        const size_t mainArenaSize = (mainArena && config_.initialSize > tlsf_size()) ? (config_.initialSize - tlsf_size()) : 0;
        if (TlsfRangeIndexEnabled()) {
            if (IsPointerInRange(ptr, mainPool_, config_.initialSize)) {
                return !mainPoolInteriorDecommitted_ && IsPointerInRange(ptr, mainArena, mainArenaSize) &&
                       SafeTlsfExactBlock(ptr, mainArena, mainArenaSize);
            }
            const ExtraPool* pool = FindExtraPoolLocked(ptr);
            return pool && SafeTlsfExactBlock(ptr, pool->base, pool->size);
        }
        if (!mainPoolInteriorDecommitted_ && IsPointerInRange(ptr, mainArena, mainArenaSize) &&
            SafeTlsfExactBlock(ptr, mainArena, mainArenaSize)) return true;
        for (const ExtraPool& pool : extraPools_) {
            if (SafeTlsfExactBlock(ptr, pool.base, pool.size)) return true;
        }
        return false;
    }

    const ExtraPool* FindExtraPoolLocked(void* ptr) const {
        if (!ptr || extraPools_.empty()) return nullptr;
        const uintptr_t address = reinterpret_cast<uintptr_t>(ptr);
        auto it = std::upper_bound(extraPools_.begin(), extraPools_.end(), address,
                                   [](uintptr_t v, const ExtraPool& p) { return v < reinterpret_cast<uintptr_t>(p.base); });
        if (it == extraPools_.begin()) return nullptr;
        --it;
        return IsPointerInRange(ptr, it->base, it->size) ? &*it : nullptr;
    }

    size_t CalculateExtendSize(size_t requestSize, size_t alignment) const {
        constexpr size_t kGrowthSlack = 64 * 1024;
        const size_t minPool = tlsf_allocation_pool_size(requestSize, alignment);
        if (minPool == 0 || minPool > SIZE_MAX - kGrowthSlack) return 0;
        const size_t required = minPool + kGrowthSlack;
        const size_t gran = required > config_.extendGranularity ? kTlsfShardBudgetAlignment : config_.extendGranularity;
        if (gran == 0 || required > SIZE_MAX - (gran - 1)) return 0;

        size_t extendSize = ((required + gran - 1) / gran) * gran;
        const size_t totalSize = static_cast<size_t>(reservedBytes_.load(std::memory_order_relaxed));
        if (totalSize >= config_.maxSize) return 0;

        size_t remaining = config_.maxSize - totalSize;
        if (sharedReservationBudget_) remaining = (std::min)(remaining, sharedReservationBudget_->GetAvailableBytes());
        if (extendSize > remaining) {
            if (remaining < required) return 0;
            extendSize = remaining;
        }
        return extendSize;
    }

    size_t ReclaimEmptyExtraPoolsLocked(size_t warmRegularPoolLimit = 0, std::vector<void*>* deferredFrees = nullptr) {
        size_t reclaimedBytes = 0;
        bool deferOom = false;
        auto tryReleasePool = [&](std::vector<ExtraPool>::iterator it, std::vector<ExtraPool>::iterator& nextIt) -> bool {
            if (deferredFrees && deferredFrees->size() == deferredFrees->capacity()) {
                try {
                    deferredFrees->reserve(deferredFrees->size() + 1);
                } catch (...) {
                    // Abort reclamation before mutating address directory or TLSF state on OOM.
                    deferOom = true;
                    nextIt = it;
                    return false;
                }
            }
            UnregisterManagedRange(it->base, it->size);
            tlsf_remove_pool(tlsfHandle_, it->handle);
            if (deferredFrees) {
                deferredFrees->push_back(it->base);
            } else {
                VirtualFree(it->base, 0, MEM_RELEASE);
            }
            reclaimedBytes += it->size;
            nextIt = extraPools_.erase(it);
            return true;
        };

        size_t emptyEligibleCount = 0;
        for (auto it = extraPools_.begin(); it != extraPools_.end();) {
            if (!SafeTlsfPoolIsEmpty(it->handle)) { ++it; continue; }
            if (warmRegularPoolLimit == 0 || it->size > config_.extendGranularity) {
                std::vector<ExtraPool>::iterator nextIt;
                if (!tryReleasePool(it, nextIt)) break;
                it = nextIt;
                continue;
            }
            ++emptyEligibleCount;
            ++it;
        }
        while (!deferOom && emptyEligibleCount > warmRegularPoolLimit) {
            auto victim = extraPools_.end();
            for (auto it = extraPools_.begin(); it != extraPools_.end(); ++it) {
                if (!SafeTlsfPoolIsEmpty(it->handle) || it->size > config_.extendGranularity) continue;
                if (victim == extraPools_.end() || it->size > victim->size) victim = it;
            }
            if (victim == extraPools_.end()) break;
            std::vector<ExtraPool>::iterator nextIt;
            if (!tryReleasePool(victim, nextIt)) break;
            --emptyEligibleCount;
        }
        if (reclaimedBytes != 0) {
            reservedBytes_.fetch_sub(reclaimedBytes, std::memory_order_relaxed);
            committedBytes_.fetch_sub(reclaimedBytes, std::memory_order_relaxed);
            if (sharedReservationBudget_) sharedReservationBudget_->Release(reclaimedBytes);
        }
        return reclaimedBytes;
    }

    bool IsExtraPoolEmptyLocked(void* poolBase) const {
        const auto found = std::find_if(extraPools_.begin(), extraPools_.end(),
                                        [poolBase](const ExtraPool& p) { return p.base == poolBase; });
        return found != extraPools_.end() && SafeTlsfPoolIsEmpty(found->handle);
    }

    void* AllocateExtraPoolRegion(size_t size) const noexcept {
        if (topDownEnabled_ && mainPool_ && size != 0) {
            uintptr_t lowAddress = reinterpret_cast<uintptr_t>(mainPool_);
            if (!extraPools_.empty()) {
                lowAddress = (std::min)(lowAddress, reinterpret_cast<uintptr_t>(extraPools_.front().base));
            }
            if (lowAddress > size) {
                const uintptr_t candidate = (lowAddress - size) & ~(static_cast<uintptr_t>(kTlsfShardBudgetAlignment) - 1u);
                if (candidate >= kTlsfShardBudgetAlignment) {
                    void* exact = EnforceStormCompatibleAddressRange(
                        VirtualAlloc(reinterpret_cast<void*>(candidate), size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE),
                        size, "growth-clustered");
                    if (exact != nullptr) return exact;
                }
            }
        }
        void* region = EnforceStormCompatibleAddressRange(
            VirtualAlloc(nullptr, size, TlsfReserveCommitFlags(topDownEnabled_), PAGE_READWRITE), size, "growth");
        if (!region && topDownEnabled_) {
            // INV-22: if MEM_TOP_DOWN landed >= 2GB under LAA, retry bottom-up.
            region = EnforceStormCompatibleAddressRange(
                VirtualAlloc(nullptr, size, TlsfReserveCommitFlags(false), PAGE_READWRITE), size, "growth-bottom-up");
        }
        return region;
    }

    bool AddExtraPool(size_t size, void** addedPoolBase = nullptr) {
        GrowthLatencyScope growthLatency;
        if (addedPoolBase) *addedPoolBase = nullptr;
        if (sharedReservationBudget_ && !sharedReservationBudget_->TryReserve(size)) return false;

        void* newPool = AllocateExtraPoolRegion(size);
        if (!newPool) {
            Logger::GetInstance().LogError("TLSF growth VirtualAlloc failed: size=%zu, error=%lu", size, GetLastError());
            if (sharedReservationBudget_) sharedReservationBudget_->Release(size);
            return false;
        }
        pool_t poolHandle = tlsf_add_pool(tlsfHandle_, newPool, size);
        if (!poolHandle) {
            Logger::GetInstance().LogError("tlsf_add_pool failed: base=%p, size=%zu", newPool, size);
            VirtualFree(newPool, 0, MEM_RELEASE);
            if (sharedReservationBudget_) sharedReservationBudget_->Release(size);
            return false;
        }
        if (!RegisterManagedRange(newPool, size)) {
            Logger::GetInstance().LogError("TLSF address directory rejected growth pool: shard=%zu, base=%p, size=%zu",
                                           shardIndex_, newPool, size);
            tlsf_remove_pool(tlsfHandle_, poolHandle);
            VirtualFree(newPool, 0, MEM_RELEASE);
            if (sharedReservationBudget_) sharedReservationBudget_->Release(size);
            return false;
        }
        try {
            const uintptr_t addr = reinterpret_cast<uintptr_t>(newPool);
            const auto pos = std::lower_bound(extraPools_.begin(), extraPools_.end(), addr,
                                              [](const ExtraPool& p, uintptr_t v) { return reinterpret_cast<uintptr_t>(p.base) < v; });
            extraPools_.insert(pos, {newPool, size, poolHandle});
        } catch (...) {
            UnregisterManagedRange(newPool, size);
            tlsf_remove_pool(tlsfHandle_, poolHandle);
            VirtualFree(newPool, 0, MEM_RELEASE);
            if (sharedReservationBudget_) sharedReservationBudget_->Release(size);
            return false;
        }

        const uint64_t reserved = reservedBytes_.fetch_add(size, std::memory_order_relaxed) + size;
        const uint64_t committed = committedBytes_.fetch_add(size, std::memory_order_relaxed) + size;
        AtomicUpdateMax(peakReservedBytes_, reserved);
        AtomicUpdateMax(peakCommittedBytes_, committed);
        growthCount_.fetch_add(1, std::memory_order_relaxed);
        if (addedPoolBase) *addedPoolBase = newPool;
        Logger::GetInstance().LogDebug("TLSF pool extended: base=%p, size=%zu MB", newPool, size / (1024 * 1024));
        return true;
    }

    bool RemoveEmptyExtraPoolLocked(void* poolBase, bool rollbackGrowthCount = true) {
        const auto found = std::find_if(extraPools_.begin(), extraPools_.end(),
                                        [poolBase](const ExtraPool& p) { return p.base == poolBase; });
        if (found == extraPools_.end() || !SafeTlsfPoolIsEmpty(found->handle)) return false;

        const size_t size = found->size;
        UnregisterManagedRange(found->base, found->size);
        tlsf_remove_pool(tlsfHandle_, found->handle);
        VirtualFree(found->base, 0, MEM_RELEASE);
        extraPools_.erase(found);
        reservedBytes_.fetch_sub(size, std::memory_order_relaxed);
        committedBytes_.fetch_sub(size, std::memory_order_relaxed);
        if (sharedReservationBudget_) sharedReservationBudget_->Release(size);
        if (rollbackGrowthCount) StormInternalUtils::SaturatingSubtract(growthCount_, uint64_t{1});
        return true;
    }

    bool RegisterManagedRange(void* base, size_t size) noexcept {
        if (!addressDirectory_.RegisterRange(base, size)) return false;
        if (shardDirectory_ && !shardDirectory_->RegisterRange(base, size, shardIndex_)) {
            addressDirectory_.UnregisterRange(base, size);
            return false;
        }
        if (registerInGlobalFilter_ && !MemoryPool::Internal::FastFilterInternal::RegisterGlobalRange(base, size)) {
            if (shardDirectory_) shardDirectory_->UnregisterRange(base, size, shardIndex_);
            addressDirectory_.UnregisterRange(base, size);
            return false;
        }
        return true;
    }

    void UnregisterManagedRange(void* base, size_t size) noexcept {
        if (registerInGlobalFilter_) MemoryPool::Internal::FastFilterInternal::UnregisterGlobalRange(base, size);
        if (shardDirectory_) shardDirectory_->UnregisterRange(base, size, shardIndex_);
        addressDirectory_.UnregisterRange(base, size);
    }

    MemoryPool::Config config_{};
    tlsf_t tlsfHandle_ = nullptr;
    void* mainPool_ = nullptr;
    void* mainPoolDecommitBase_ = nullptr;
    size_t mainPoolDecommitSize_ = 0;
    bool mainPoolInteriorDecommitted_ = false;
    bool topDownEnabled_ = false;
    std::vector<ExtraPool> extraPools_;
    mutable std::shared_mutex poolMutex_;
    std::atomic<bool> threadSafeEnabled_{true};
    std::atomic<uint64_t> reservedBytes_{0};
    std::atomic<uint64_t> committedBytes_{0};
    std::atomic<uint64_t> peakReservedBytes_{0};
    std::atomic<uint64_t> peakCommittedBytes_{0};
    std::atomic<uint64_t> growthCount_{0};
    std::atomic<uint64_t> trimCount_{0};
    mutable std::atomic<uint64_t> lockWaitCount_{0};
    mutable std::atomic<uint64_t> lockWaitNanoseconds_{0};
    mutable std::atomic<uint64_t> maxLockWaitNanoseconds_{0};
    mutable AtomicLatencyHistogram lockWaitLatency_;
    SharedTlsfReservationBudget* sharedReservationBudget_ = nullptr;
    TlsfShardDirectory* shardDirectory_ = nullptr;
    TlsfPageBitset addressDirectory_{};
    size_t shardIndex_ = 0;
    bool registerInGlobalFilter_ = false;
};

class TlsfShardedBackend final : public MemoryPool::Internal::MemoryBackend {
public:
    explicit TlsfShardedBackend(bool registerInGlobalFilter = false)
        : registerInGlobalFilter_(registerInGlobalFilter) {}

    ~TlsfShardedBackend() override { Shutdown(); }

    MemoryPool::BackendKind GetKind() const override { return MemoryPool::BackendKind::TlsfSharded; }
    const char* GetName() const override { return "tlsf-sharded"; }

    bool Initialize(const MemoryPool::Config& config) override {
        if (initialized_) return true;
        const size_t minPool = tlsf_size() + tlsf_pool_overhead() + tlsf_block_size_min();
        std::array<size_t, kTlsfShardCount> initialSizes{}, maxValid{}, growthSizes{};
        if (!SplitTlsfShardBudget(config.initialSize, minPool, initialSizes) ||
            !SplitTlsfShardBudget(config.maxSize, minPool, maxValid) ||
            !SplitTlsfShardBudget(config.extendGranularity, tlsf_pool_overhead() + tlsf_block_size_min(), growthSizes)) {
            Logger::GetInstance().LogError(
                "Invalid 4-shard TLSF budget: initial=%zu, max=%zu, growth=%zu; each total must be 64 KiB aligned and large enough for four pools",
                config.initialSize, config.maxSize, config.extendGranularity);
            return false;
        }

        config_ = config;
        shardDirectory_.Reset();
        sharedReservationBudget_.Configure(config.maxSize);
        try {
            for (size_t s = 0; s < kTlsfShardCount; ++s) {
                MemoryPool::Config sc = config;
                sc.initialSize = initialSizes[s];
                sc.maxSize = config.maxSize;
                sc.extendGranularity = (std::min)(growthSizes[s], kTlsfShardAutoGrowthMaximum);
                shardConfigs_[s] = sc;
                shards_[s] = std::make_unique<TlsfBackend>(&sharedReservationBudget_, &shardDirectory_, s, registerInGlobalFilter_);
                shards_[s]->SetThreadSafety(threadSafeEnabled_.load(std::memory_order_acquire));
                if (!shards_[s]->Initialize(sc)) {
                    Logger::GetInstance().LogError("TLSF shard initialization failed: shard=%zu", s);
                    Shutdown();
                    return false;
                }
            }
        } catch (const std::bad_alloc&) {
            Logger::GetInstance().LogError("Failed to allocate 4-shard TLSF backend state");
            Shutdown();
            return false;
        }
        initialized_ = true;
        Logger::GetInstance().LogInfo(
            "Initialized 4-shard TLSF backend: total initial=%zu MB, max=%zu MB, aggregate growth=%zu MB",
            config.initialSize / (1024 * 1024), config.maxSize / (1024 * 1024), config.extendGranularity / (1024 * 1024));
        return true;
    }

    void Shutdown() override {
        for (auto& shard : shards_) shard.reset();
        const size_t leaked = sharedReservationBudget_.GetReservedBytes();
        if (leaked != 0) Logger::GetInstance().LogError("4-shard TLSF reservation accounting leaked %zu bytes during shutdown", leaked);
        sharedReservationBudget_.Configure(0);
        shardDirectory_.Reset();
        initialized_ = false;
        trimCount_.store(0, std::memory_order_relaxed);
    }

    void* Allocate(size_t size, size_t* usableSize) override {
        return AllocateSharded(size, usableSize,
            [size, usableSize](TlsfBackend& s) { return s.AllocateWithoutGrowth(size, usableSize); },
            [size, usableSize](TlsfBackend& s) { return s.Allocate(size, usableSize); });
    }

    void* AllocateAligned(size_t size, size_t alignment, size_t* usableSize) override {
        return AllocateSharded(size, usableSize,
            [size, alignment, usableSize](TlsfBackend& s) { return s.AllocateAlignedWithoutGrowth(size, alignment, usableSize); },
            [size, alignment, usableSize](TlsfBackend& s) { return s.AllocateAligned(size, alignment, usableSize); });
    }

    void* Reallocate(void* ptr, size_t newSize, size_t* usableSize) override {
        if (usableSize) *usableSize = 0;
        if (!ptr) return Allocate(newSize, usableSize);
        if (newSize == 0) { Free(ptr); return nullptr; }
        if (!initialized_) return nullptr;

        size_t oldUsable = 0;
        const size_t owner = FindExactShard(ptr, &oldUsable);
        if (owner == kTlsfShardCount || oldUsable == 0) return nullptr;
        if (void* res = shards_[owner]->Reallocate(ptr, newSize, usableSize)) return res;

        const size_t preferred = PreferredTlsfShard();
        auto tryCrossShardMove = [&]() -> void* {
            for (size_t off = 0; off < kTlsfShardCount; ++off) {
                const size_t target = ProbeIndex(preferred, off);
                if (target == owner) continue;
                size_t targetUsable = 0;
                void* moved = shards_[target]->Allocate(newSize, &targetUsable);
                if (!moved) continue;
                CrossShardMoveContext ctx{moved, oldUsable, newSize};
                if (shards_[owner]->FreeConditional(ptr, &CopyBlockForCrossShardMove, &ctx) == 0) {
                    shards_[target]->Free(moved);
                    return nullptr;
                }
                if (usableSize) *usableSize = targetUsable;
                return moved;
            }
            return nullptr;
        };

        if (void* moved = tryCrossShardMove()) return moved;
        if (ReclaimEmptyExtraPoolsAcrossAllShards() != 0) {
            if (void* retry = shards_[owner]->Reallocate(ptr, newSize, usableSize)) return retry;
            return tryCrossShardMove();
        }
        return nullptr;
    }

    void* ReallocateInPlace(void* ptr, size_t newSize, size_t* oldUsableSize, size_t* newUsableSize,
                            MemoryPool::Internal::BackendFreeValidator validator = nullptr,
                            MemoryPool::Internal::BackendInPlaceCommit onCommit = nullptr,
                            void* context = nullptr) override {
        if (oldUsableSize) *oldUsableSize = 0;
        if (newUsableSize) *newUsableSize = 0;
        if (!initialized_ || !ptr || newSize == 0) return nullptr;
        const size_t owner = shardDirectory_.Lookup(ptr);
        return owner == kTlsfShardCount ? nullptr
            : shards_[owner]->ReallocateInPlace(ptr, newSize, oldUsableSize, newUsableSize, validator, onCommit, context);
    }

    size_t Free(void* ptr) override { return FreeConditional(ptr, nullptr, nullptr); }

    size_t FreeConditional(void* ptr, MemoryPool::Internal::BackendFreeValidator validator, void* context) override {
        if (!initialized_ || !ptr) return 0;
        const size_t shard = shardDirectory_.Lookup(ptr);
        return shard == kTlsfShardCount ? 0 : shards_[shard]->FreeConditional(ptr, validator, context);
    }

    bool IsFromBackend(void* ptr) const override {
        return initialized_ && ptr && shardDirectory_.Lookup(ptr) != kTlsfShardCount;
    }

    bool MayContainAddress(const void* ptr) const override {
        return initialized_ && shardDirectory_.Lookup(ptr) != kTlsfShardCount;
    }

    bool QueryAllocation(void* ptr, size_t* usableSize) const override {
        if (usableSize) *usableSize = 0;
        return initialized_ && FindExactShard(ptr, usableSize) != kTlsfShardCount;
    }

    size_t GetBlockSize(void* ptr) const override {
        size_t usable = 0;
        return QueryAllocation(ptr, &usable) ? usable : 0;
    }

    bool VisitAllocatedBlocks(MemoryPool::Internal::BackendBlockVisitor visitor, void* context) const override {
        if (!initialized_ || !visitor) return false;
        auto locks = LockAllShards<std::shared_lock<std::shared_mutex>>();
        for (const auto& shard : shards_) {
            if (!shard->VisitAllocatedBlocksLocked(visitor, context)) return false;
        }
        return true;
    }

    bool Extend(size_t additionalSize) override {
        if (!initialized_ || additionalSize == 0 || additionalSize % kTlsfShardBudgetAlignment != 0) return false;
        auto locks = LockAllShards<std::unique_lock<std::shared_mutex>>();

        bool reclaimedAll = false;
        auto reclaimAllLocked = [&]() -> size_t {
            reclaimedAll = true;
            size_t total = 0;
            for (size_t s = 0; s < kTlsfShardCount; ++s) {
                if (const size_t r = shards_[s]->ReclaimEmptyExtraPoolsLocked(0)) {
                    shards_[s]->trimCount_.fetch_add(1, std::memory_order_relaxed);
                    total += r;
                }
            }
            if (total != 0) trimCount_.fetch_add(1, std::memory_order_relaxed);
            return total;
        };

        for (int attempt = 0; attempt < 2; ++attempt) {
            if (additionalSize > sharedReservationBudget_.GetAvailableBytes() &&
                (reclaimedAll || reclaimAllLocked() == 0 || additionalSize > sharedReservationBudget_.GetAvailableBytes())) {
                return false;
            }
            std::array<size_t, kTlsfShardCount> extension{}, capUnits{};
            size_t aggCap = 0;
            auto computeCap = [&]() -> bool {
                capUnits.fill(0);
                aggCap = 0;
                for (size_t s = 0; s < kTlsfShardCount; ++s) {
                    const size_t res = static_cast<size_t>(shards_[s]->reservedBytes_.load(std::memory_order_relaxed));
                    if (res > shardConfigs_[s].maxSize) return false;
                    capUnits[s] = (shardConfigs_[s].maxSize - res) / kTlsfShardBudgetAlignment;
                    aggCap += capUnits[s];
                }
                return true;
            };
            size_t remUnits = additionalSize / kTlsfShardBudgetAlignment;
            if ((!computeCap() || remUnits > aggCap) &&
                (reclaimedAll || reclaimAllLocked() == 0 || !computeCap() || remUnits > aggCap)) {
                return false;
            }
            while (remUnits != 0) {
                bool assigned = false;
                for (size_t s = 0; s < kTlsfShardCount && remUnits != 0; ++s) {
                    if (extension[s] / kTlsfShardBudgetAlignment >= capUnits[s]) continue;
                    extension[s] += kTlsfShardBudgetAlignment;
                    --remUnits;
                    assigned = true;
                }
                if (!assigned) return false;
            }

            std::array<void*, kTlsfShardCount> addedPools{};
            bool failed = false, forced = false;
            for (size_t s = 0; s < kTlsfShardCount; ++s) {
                if (extension[s] == 0) continue;
                bool forceFail = false;
#if defined(STORMBREAKER_TESTING)
                forceFail = g_tlsfShardExtendFailure.load(std::memory_order_relaxed) == static_cast<int32_t>(s);
#endif
                if (forceFail || !shards_[s]->AddExtraPool(extension[s], &addedPools[s])) {
                    failed = true;
                    forced = forceFail;
                    break;
                }
            }
            if (!failed) return true;

            bool rolledBack = true;
            for (size_t s = 0; s < kTlsfShardCount; ++s) {
                if (addedPools[s] && !shards_[s]->RemoveEmptyExtraPoolLocked(addedPools[s])) rolledBack = false;
            }
            if (!rolledBack) {
                Logger::GetInstance().LogError("4-shard TLSF exact Extend rollback failed");
                return false;
            }
            if (forced || reclaimedAll || reclaimAllLocked() == 0) return false;
        }
        return false;
    }

    size_t ReclaimEmptyExtraPoolsAcrossAllShards() {
        size_t total = 0;
        for (auto& shard : shards_) {
            if (shard) total += shard->ReclaimAllEmptyExtraPools();
        }
        if (total != 0) trimCount_.fetch_add(1, std::memory_order_relaxed);
        return total;
    }

    void Trim() override {
        if (!initialized_) return;
        for (auto& shard : shards_) shard->Trim();
        trimCount_.fetch_add(1, std::memory_order_relaxed);
    }

    void Compact() override {
        for (auto& shard : shards_) { if (shard) shard->Compact(); }
    }

    void SetThreadSafety(bool enabled) override {
        threadSafeEnabled_.store(enabled, std::memory_order_release);
        for (auto& shard : shards_) { if (shard) shard->SetThreadSafety(enabled); }
    }

    MemoryPool::Internal::BackendStats GetStats() const override {
        MemoryPool::Internal::BackendStats agg{};
        agg.reservedBytes = sharedReservationBudget_.GetReservedBytes();
        agg.committedBytes = agg.reservedBytes;
        agg.peakReservedBytes = sharedReservationBudget_.GetPeakReservedBytes();
        agg.peakCommittedBytes = agg.peakReservedBytes;
        for (const auto& shard : shards_) {
            if (!shard) continue;
            const auto st = shard->GetStats();
            agg.growthCount += st.growthCount;
            agg.trimCount += st.trimCount;
            agg.lockWaitCount += st.lockWaitCount;
            agg.lockWaitNanoseconds += st.lockWaitNanoseconds;
            agg.maxLockWaitNanoseconds = (std::max)(agg.maxLockWaitNanoseconds, st.maxLockWaitNanoseconds);
            MergeLatencyHistogram(agg.lockWaitLatency, st.lockWaitLatency);
        }
        agg.trimCount += trimCount_.load(std::memory_order_relaxed);
        return agg;
    }

    void ResetStats() override {
        for (auto& shard : shards_) { if (shard) shard->ResetStats(); }
        sharedReservationBudget_.ResetPeak();
        trimCount_.store(0, std::memory_order_relaxed);
    }

    void* GetNativeHandle() const override { return nullptr; }

    size_t GetPoolCount() const override {
        size_t count = 0;
        for (const auto& shard : shards_) { if (shard) count += shard->GetPoolCount(); }
        return count;
    }

    void DumpPoolInfo() const override {
        Logger::GetInstance().LogInfo("4-shard TLSF pool state: pools=%zu", GetPoolCount());
        for (size_t s = 0; s < kTlsfShardCount; ++s) {
            if (!shards_[s]) continue;
            Logger::GetInstance().LogInfo("TLSF shard #%zu", s);
            shards_[s]->DumpPoolInfo();
        }
    }

    bool Validate() const override {
        if (!initialized_) return false;
        auto locks = LockAllShards<std::shared_lock<std::shared_mutex>>();
        size_t childReserved = 0;
        auto checkRange = [&](const void* base, size_t size, size_t idx) {
            return shardDirectory_.Lookup(base) == idx &&
                   shardDirectory_.Lookup(static_cast<const uint8_t*>(base) + size - 1u) == idx;
        };
        for (size_t s = 0; s < kTlsfShardCount; ++s) {
            const auto& shard = shards_[s];
            if (!shard || !shard->ValidateLocked() || !checkRange(shard->mainPool_, shard->config_.initialSize, s)) return false;
            for (const auto& pool : shard->extraPools_) {
                if (!checkRange(pool.base, pool.size, s)) return false;
            }
            childReserved += static_cast<size_t>(shard->reservedBytes_.load(std::memory_order_relaxed));
        }
        return childReserved == sharedReservationBudget_.GetReservedBytes() &&
               childReserved <= config_.maxSize &&
               shardDirectory_.CountRegisteredSlots() == childReserved / kTlsfShardBudgetAlignment;
    }

private:
    static size_t ProbeIndex(size_t preferred, size_t offset) noexcept {
        return (preferred + offset) % kTlsfShardCount;
    }

    template <typename LockType>
    std::array<LockType, kTlsfShardCount> LockAllShards() const {
        std::array<LockType, kTlsfShardCount> locks{
            LockType(shards_[0]->poolMutex_, std::defer_lock),
            LockType(shards_[1]->poolMutex_, std::defer_lock),
            LockType(shards_[2]->poolMutex_, std::defer_lock),
            LockType(shards_[3]->poolMutex_, std::defer_lock),
        };
        for (size_t s = 0; s < kTlsfShardCount; ++s) shards_[s]->LockIfEnabled(locks[s]);
        return locks;
    }

    template <typename FastFn, typename GrowFn>
    void* AllocateSharded(size_t size, size_t* usableSize, FastFn&& fastOp, GrowFn&& growOp) {
        if (usableSize) *usableSize = 0;
        if (size == 0 || !initialized_) return nullptr;
        const size_t preferred = PreferredTlsfShard();
        auto tryPass = [&](auto&& op) -> void* {
            for (size_t off = 0; off < kTlsfShardCount; ++off) {
                const size_t s = ProbeIndex(preferred, off);
                if (void* ptr = op(*shards_[s])) {
                    RememberPreferredTlsfShard(s);
                    return ptr;
                }
            }
            return nullptr;
        };
        if (void* ptr = tryPass(fastOp)) return ptr;
        if (void* ptr = tryPass(growOp)) return ptr;
        if (ReclaimEmptyExtraPoolsAcrossAllShards() != 0) return tryPass(growOp);
        return nullptr;
    }

    size_t FindExactShard(void* ptr, size_t* usableSize) const {
        if (usableSize) *usableSize = 0;
        if (!ptr) return kTlsfShardCount;
        const size_t shard = shardDirectory_.Lookup(ptr);
        if (shard == kTlsfShardCount) return kTlsfShardCount;
        size_t measured = 0;
        if (!shards_[shard]->QueryAllocation(ptr, &measured)) return kTlsfShardCount;
        if (usableSize) *usableSize = measured;
        return shard;
    }

    MemoryPool::Config config_{};
    std::array<MemoryPool::Config, kTlsfShardCount> shardConfigs_{};
    TlsfShardDirectory shardDirectory_{};
    SharedTlsfReservationBudget sharedReservationBudget_{};
    std::array<std::unique_ptr<TlsfBackend>, kTlsfShardCount> shards_{};
    std::atomic<bool> threadSafeEnabled_{true};
    std::atomic<uint64_t> trimCount_{0};
    bool registerInGlobalFilter_ = false;
    bool initialized_ = false;
};

} // namespace

namespace MemoryPool {
namespace Internal {

std::unique_ptr<MemoryBackend> CreateTlsfBackend(bool registerInGlobalFilter) {
    return std::make_unique<TlsfBackend>(nullptr, nullptr, 0, registerInGlobalFilter);
}

std::unique_ptr<MemoryBackend> CreateTlsfShardedBackend(bool registerInGlobalFilter) {
    return std::make_unique<TlsfShardedBackend>(registerInGlobalFilter);
}

#if defined(STORMBREAKER_TESTING)
void SetTlsfRangeIndexEnabledForTesting(bool enabled) { g_tlsfRangeIndexEnabled.store(enabled, std::memory_order_relaxed); }
void SetTlsfMainPoolDecommitEnabledForTesting(bool enabled) { g_tlsfMainPoolDecommitEnabled.store(enabled, std::memory_order_relaxed); }
void SetTlsfTopDownEnabledForTesting(bool enabled) { g_tlsfTopDownEnabled.store(enabled, std::memory_order_relaxed); }
void SetTlsfConstantTimeEmptyCheckEnabledForTesting(bool enabled) { g_tlsfConstantTimeEmptyCheckEnabled.store(enabled, std::memory_order_relaxed); }
void SetTlsfWarmEmptyPoolLimitForTesting(size_t limit) { g_tlsfWarmEmptyPoolLimit.store((std::min)(limit, size_t{8}), std::memory_order_relaxed); }
void SetTlsfShardAffinityForTesting(size_t shardIndex) {
    g_tlsfShardAffinityOverride = shardIndex < kTlsfShardCount ? static_cast<int32_t>(shardIndex) : -1;
}
void SetTlsfShardExtendFailureForTesting(size_t shardIndex) {
    g_tlsfShardExtendFailure.store(shardIndex < kTlsfShardCount ? static_cast<int32_t>(shardIndex) : -1, std::memory_order_relaxed);
}
#endif

} // namespace Internal
} // namespace MemoryPool

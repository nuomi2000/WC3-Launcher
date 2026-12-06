#pragma once

#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <intrin.h>

#include "MemoryPool.h"

namespace StormInternalUtils {

template <typename T>
inline void AtomicUpdateMax(std::atomic<T>& target, T value,
                            std::memory_order order = std::memory_order_relaxed) noexcept {
    T cur = target.load(std::memory_order_relaxed);
    while (value > cur && !target.compare_exchange_weak(cur, value, order, std::memory_order_relaxed)) {}
}

template <typename T>
inline void AtomicUpdateMin(std::atomic<T>& target, T value,
                            std::memory_order order = std::memory_order_relaxed) noexcept {
    T cur = target.load(std::memory_order_relaxed);
    while (value < cur && !target.compare_exchange_weak(cur, value, order, std::memory_order_relaxed)) {}
}

// Returns true when no underflow occurred; clamps to 0 monotonically under concurrency (PROP-CPP-006).
template <typename T>
inline bool SaturatingSubtract(std::atomic<T>& target, T amount) noexcept {
    T cur = target.load(std::memory_order_relaxed);
    for (;;) {
        const bool underflow = cur < amount;
        const T next = underflow ? T{0} : static_cast<T>(cur - amount);
        if (target.compare_exchange_weak(cur, next, std::memory_order_relaxed, std::memory_order_relaxed)) {
            return !underflow;
        }
    }
}

template <typename LockT, void (WINAPI* Acquire)(LockT*), void (WINAPI* Release)(LockT*)>
class ScopedWinLock {
public:
    explicit ScopedWinLock(LockT& lock) noexcept : lock_(&lock) { Acquire(lock_); }
    ~ScopedWinLock() noexcept { Unlock(); }
    void Unlock() noexcept {
        if (lock_) {
            Release(lock_);
            lock_ = nullptr;
        }
    }
    ScopedWinLock(const ScopedWinLock&) = delete;
    ScopedWinLock& operator=(const ScopedWinLock&) = delete;
private:
    LockT* lock_;
};

using ScopedSrwExclusive = ScopedWinLock<SRWLOCK, AcquireSRWLockExclusive, ReleaseSRWLockExclusive>;
using ScopedSrwShared = ScopedWinLock<SRWLOCK, AcquireSRWLockShared, ReleaseSRWLockShared>;
using ScopedCriticalSection = ScopedWinLock<CRITICAL_SECTION, EnterCriticalSection, LeaveCriticalSection>;

// --- 64-KiB Page Range & Bitset Utilities ---

struct PageRange64K {
    uint32_t firstPage = 0;
    uint32_t lastPage = 0;
};

inline bool ParsePageRange64K(const void* base, size_t size, PageRange64K& out) noexcept {
    if (!base || size == 0) return false;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(base);
    if ((begin & 0xFFFFu) != 0 || size > UINTPTR_MAX - begin) return false;
    const uintptr_t end = begin + size;
    const uint32_t firstPage = static_cast<uint32_t>(begin >> 16);
    const uint32_t lastPage = static_cast<uint32_t>((end - 1u) >> 16);
    if (lastPage >= 0x10000u) return false;
    out = {firstPage, lastPage};
    return true;
}

inline uint32_t WordMaskForPageRange(uint32_t wordIdx, uint32_t firstPage, uint32_t lastPage) noexcept {
    const uint32_t wordStart = wordIdx << 5;
    const uint32_t wordEnd = wordStart + 31u;
    const uint32_t lo = firstPage > wordStart ? (firstPage - wordStart) : 0u;
    const uint32_t hi = lastPage < wordEnd ? (lastPage - wordStart) : 31u;
    const uint32_t width = hi - lo + 1u;
    return width == 32u ? 0xFFFFFFFFu : (((uint32_t{1} << width) - 1u) << lo);
}

inline uint32_t LowestSetBit32(uint32_t value) noexcept {
    unsigned long idx = 0;
    _BitScanForward(&idx, value);
    return static_cast<uint32_t>(idx);
}

inline uint32_t HighestSetBit32(uint32_t value) noexcept {
    unsigned long idx = 0;
    _BitScanReverse(&idx, value);
    return static_cast<uint32_t>(idx);
}

inline void ExpandAddrEnvelope(std::atomic<uintptr_t>& minAddr,
                               std::atomic<uintptr_t>& maxAddrInclusive,
                               uint32_t firstPage, uint32_t lastPage) noexcept {
    const uintptr_t rangeMin = static_cast<uintptr_t>(firstPage) << 16;
    const uintptr_t rangeMax = (static_cast<uintptr_t>(lastPage) << 16) | 0xFFFFu;
    const uintptr_t curMin = minAddr.load(std::memory_order_relaxed);
    const uintptr_t curMax = maxAddrInclusive.load(std::memory_order_relaxed);
    if (curMin > curMax) {
        minAddr.store(rangeMin, std::memory_order_release);
        maxAddrInclusive.store(rangeMax, std::memory_order_release);
    } else {
        if (rangeMin < curMin) minAddr.store(rangeMin, std::memory_order_release);
        if (rangeMax > curMax) maxAddrInclusive.store(rangeMax, std::memory_order_release);
    }
}

inline bool RegisterPageBits64K(SRWLOCK& lock, std::atomic<uintptr_t>& minAddr,
                                std::atomic<uintptr_t>& maxAddrInclusive,
                                std::atomic<uint32_t>* pageBits,
                                const void* base, size_t size) noexcept {
    PageRange64K range{};
    if (!ParsePageRange64K(base, size, range)) return false;
    const uint32_t firstWord = range.firstPage >> 5;
    const uint32_t lastWord = range.lastPage >> 5;

    ScopedSrwExclusive guard(lock);
    for (uint32_t w = firstWord; w <= lastWord; ++w) {
        const uint32_t mask = WordMaskForPageRange(w, range.firstPage, range.lastPage);
        if ((pageBits[w].load(std::memory_order_relaxed) & mask) != 0) return false;
    }
    for (uint32_t w = firstWord; w <= lastWord; ++w) {
        pageBits[w].fetch_or(WordMaskForPageRange(w, range.firstPage, range.lastPage), std::memory_order_release);
    }
    ExpandAddrEnvelope(minAddr, maxAddrInclusive, range.firstPage, range.lastPage);
    return true;
}

inline void UnregisterPageBits64K(SRWLOCK& lock, std::atomic<uintptr_t>& minAddr,
                                  std::atomic<uintptr_t>& maxAddrInclusive,
                                  std::atomic<uint32_t>* pageBits, size_t wordCount,
                                  const void* base, size_t size) noexcept {
    PageRange64K range{};
    if (!ParsePageRange64K(base, size, range)) return;
    const uint32_t firstWord = range.firstPage >> 5;
    const uint32_t lastWord = range.lastPage >> 5;

    ScopedSrwExclusive guard(lock);
    for (uint32_t w = firstWord; w <= lastWord; ++w) {
        pageBits[w].fetch_and(~WordMaskForPageRange(w, range.firstPage, range.lastPage), std::memory_order_acq_rel);
    }
    uint32_t newMinPage = 0x10000u;
    for (uint32_t w = 0; w < wordCount; ++w) {
        const uint32_t bits = pageBits[w].load(std::memory_order_relaxed);
        if (bits != 0) {
            newMinPage = (w << 5) + LowestSetBit32(bits);
            break;
        }
    }
    if (newMinPage > 0xFFFFu) {
        minAddr.store(UINTPTR_MAX, std::memory_order_release);
        maxAddrInclusive.store(0, std::memory_order_release);
        return;
    }
    uint32_t newMaxPage = newMinPage;
    for (uint32_t w = static_cast<uint32_t>(wordCount); w-- > 0;) {
        const uint32_t bits = pageBits[w].load(std::memory_order_relaxed);
        if (bits != 0) {
            newMaxPage = (w << 5) + HighestSetBit32(bits);
            break;
        }
    }
    minAddr.store(static_cast<uintptr_t>(newMinPage) << 16, std::memory_order_release);
    maxAddrInclusive.store((static_cast<uintptr_t>(newMaxPage) << 16) | 0xFFFFu, std::memory_order_release);
}

// --- Shared Latency Histogram ---

inline constexpr uint64_t kLatencyUpperBounds[] = {
    100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000, 100000, 250000, 1000000
};
static_assert(sizeof(kLatencyUpperBounds) / sizeof(kLatencyUpperBounds[0]) ==
                  MemoryPool::kLatencyHistogramBucketCount,
              "Latency histogram bounds must match public snapshot.");

class AtomicLatencyHistogram {
public:
    void Record(uint64_t nanoseconds) noexcept {
        size_t bucket = 0;
        while (bucket < MemoryPool::kLatencyHistogramBucketCount &&
               nanoseconds > kLatencyUpperBounds[bucket]) {
            ++bucket;
        }
        buckets_[bucket].fetch_add(1, std::memory_order_relaxed);
        samples_.fetch_add(1, std::memory_order_relaxed);
        total_.fetch_add(nanoseconds, std::memory_order_relaxed);
        AtomicUpdateMax(maximum_, nanoseconds);
    }

    MemoryPool::LatencyHistogramStats Snapshot() const noexcept {
        MemoryPool::LatencyHistogramStats result{};
        for (size_t i = 0; i < MemoryPool::kLatencyHistogramBucketCount; ++i) {
            result.upperBoundsNanoseconds[i] = kLatencyUpperBounds[i];
        }
        for (size_t i = 0; i < MemoryPool::kLatencyHistogramBucketCount + 1; ++i) {
            result.bucketCounts[i] = buckets_[i].load(std::memory_order_relaxed);
        }
        result.sampleCount = samples_.load(std::memory_order_relaxed);
        result.totalNanoseconds = total_.load(std::memory_order_relaxed);
        result.maxNanoseconds = maximum_.load(std::memory_order_relaxed);
        return result;
    }

    void Reset() noexcept {
        for (auto& b : buckets_) b.store(0, std::memory_order_relaxed);
        samples_.store(0, std::memory_order_relaxed);
        total_.store(0, std::memory_order_relaxed);
        maximum_.store(0, std::memory_order_relaxed);
    }

private:
    std::atomic<uint64_t> buckets_[MemoryPool::kLatencyHistogramBucketCount + 1]{};
    std::atomic<uint64_t> samples_{0};
    std::atomic<uint64_t> total_{0};
    std::atomic<uint64_t> maximum_{0};
};

inline void MergeLatencyHistogram(MemoryPool::LatencyHistogramStats& dst,
                                  const MemoryPool::LatencyHistogramStats& src) noexcept {
    for (size_t i = 0; i < MemoryPool::kLatencyHistogramBucketCount; ++i) {
        dst.upperBoundsNanoseconds[i] = kLatencyUpperBounds[i];
    }
    for (size_t i = 0; i < MemoryPool::kLatencyHistogramBucketCount + 1; ++i) {
        dst.bucketCounts[i] += src.bucketCounts[i];
    }
    dst.sampleCount += src.sampleCount;
    dst.totalNanoseconds += src.totalNanoseconds;
    dst.maxNanoseconds = (std::max)(dst.maxNanoseconds, src.maxNanoseconds);
}

// --- Recently-Freed Pointer Ring + Monotonic Envelope ---

template <size_t Capacity, unsigned PtrShift, uintptr_t AlignMask, uintptr_t MinValidAddr>
class RecentFreedRing {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of two");
    static constexpr unsigned kHashShift = (Capacity == 4096) ? 20u : 16u;
    static constexpr uint32_t kHashMul = (Capacity == 4096) ? 2654435761u : 0x9E3779B9u;

    static size_t SlotOf(const void* ptr) noexcept {
        uint32_t v = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ptr) >> PtrShift);
        if constexpr (Capacity == 4096) v ^= v >> 16;
        return static_cast<size_t>(((v * kHashMul) >> kHashShift) & (Capacity - 1u));
    }

public:
    void Reset() noexcept {
        for (auto& s : slots_) s.store(0, std::memory_order_relaxed);
        minAddr_.store(UINTPTR_MAX, std::memory_order_release);
        maxAddr_.store(0, std::memory_order_release);
    }

    void Remember(const void* ptr) noexcept {
        const uintptr_t v = reinterpret_cast<uintptr_t>(ptr);
        slots_[SlotOf(ptr)].store(v, std::memory_order_release);
        AtomicUpdateMin(minAddr_, v, std::memory_order_release);
        AtomicUpdateMax(maxAddr_, v, std::memory_order_release);
    }

    void Forget(const void* ptr) noexcept {
        const uintptr_t v = reinterpret_cast<uintptr_t>(ptr);
        auto& slot = slots_[SlotOf(ptr)];
        uintptr_t obs = slot.load(std::memory_order_relaxed);
        if (obs == v) {
            slot.compare_exchange_strong(obs, 0, std::memory_order_release, std::memory_order_relaxed);
        }
    }

    inline void ForgetIfInEnvelope(const void* ptr) noexcept {
        if (!ptr) return;
        const uintptr_t v = reinterpret_cast<uintptr_t>(ptr);
        if ((v & AlignMask) != 0) return;
        if (v < minAddr_.load(std::memory_order_acquire) ||
            v > maxAddr_.load(std::memory_order_acquire)) return;
        Forget(ptr);
    }

    inline bool Contains(const void* ptr) const noexcept {
        const uintptr_t v = reinterpret_cast<uintptr_t>(ptr);
        if (v < MinValidAddr || (v & AlignMask) != 0) return false;
        if (v < minAddr_.load(std::memory_order_acquire) ||
            v > maxAddr_.load(std::memory_order_acquire)) return false;
        return slots_[SlotOf(ptr)].load(std::memory_order_acquire) == v;
    }

private:
    alignas(64) std::atomic<uintptr_t> minAddr_{UINTPTR_MAX};
    std::atomic<uintptr_t> maxAddr_{0};
    std::atomic<uintptr_t> slots_[Capacity]{};
};

// --- Native Storm Large Block Counter Correction (Shared by StormHook & StormTakeover) ---

struct NativeLargeBlockInfo {
    bool valid = false;
    uint32_t actualSize = 0;
    uint32_t stormAccountedSize = 0;
    uint32_t counterCorrection = 0;
};

inline bool NativeReallocReleasedOldPointer(const void* oldPtr, const void* newPtr,
                                            size_t newSize, uint32_t flags,
                                            uint32_t noMoveFlag) noexcept {
    return oldPtr != nullptr && (flags & noMoveFlag) == 0 &&
           ((newPtr && newPtr != oldPtr) || (!newPtr && newSize == 0));
}

#if defined(__SANITIZE_ADDRESS__)
__declspec(no_sanitize_address)
#endif
inline NativeLargeBlockInfo QueryNativeLargeBlock(const void* userPtr, uint32_t largeThreshold) noexcept {
    NativeLargeBlockInfo info{};
    const uintptr_t addr = reinterpret_cast<uintptr_t>(userPtr);
    if (!userPtr || addr < 16u || (addr & 7u) != 0) return info;
    __try {
        const auto* ptr = static_cast<const uint8_t*>(userPtr);
        if ((*(ptr - 5) & 0x08u) == 0) return info;
        const auto* stormHdr = *reinterpret_cast<uint16_t* const*>(ptr - 12);
        if (!stormHdr || (*(reinterpret_cast<const uint8_t*>(stormHdr) + 3) & 0x04u) == 0) return info;
        const uint32_t actualSize = *reinterpret_cast<const uint32_t*>(ptr - 16);
        const uint32_t accountedSize = *stormHdr;
        if (actualSize < largeThreshold || actualSize <= accountedSize) return info;
        info.valid = true;
        info.actualSize = actualSize;
        info.stormAccountedSize = accountedSize;
        info.counterCorrection = actualSize - accountedSize;
        return info;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
}

inline bool SubtractVolatileCounter32(volatile LONG* counter, uint32_t amount,
                                      DWORD* outException = nullptr) noexcept {
    if (!counter || amount == 0) return true;
    __try {
        LONG observed = *counter;
        for (;;) {
            const uint32_t current = static_cast<uint32_t>(observed);
            const uint32_t desired = current > amount ? current - amount : 0;
            const LONG prev = InterlockedCompareExchange(counter, static_cast<LONG>(desired), observed);
            if (prev == observed) return true;
            observed = prev;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (outException) *outException = GetExceptionCode();
        return false;
    }
}

inline bool SafeMemCopyBytes(void* dst, const void* src, size_t size,
                             DWORD* outException = nullptr) noexcept {
    if (size == 0) return true;
    if (!dst || !src) return false;
    __try {
        std::memcpy(dst, src, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (outException) *outException = GetExceptionCode();
        return false;
    }
}

} // namespace StormInternalUtils

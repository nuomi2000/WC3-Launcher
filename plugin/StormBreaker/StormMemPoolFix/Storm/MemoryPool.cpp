#include "pch.h"

#include "MemoryPool.h"
#include "MemoryBackend.h"
#include "StormInternalUtils.h"
#include "Base/Logger.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef STORMBREAKER_BENCHMARK_PINNED_HOTPATH
#define STORMBREAKER_BENCHMARK_PINNED_HOTPATH 0
#endif
#ifndef STORMBREAKER_DEFAULT_BACKEND
#define STORMBREAKER_DEFAULT_BACKEND 0
#endif
#ifndef STORMBREAKER_LOCK_MEMORY_BACKEND
#define STORMBREAKER_LOCK_MEMORY_BACKEND 1
#endif
#ifndef STORMBREAKER_PINNED_RUNTIME
#define STORMBREAKER_PINNED_RUNTIME 0
#endif

static_assert(sizeof(size_t) == 4, "StormBreaker MemoryPool supports Win32/x86 only.");
static_assert(STORMBREAKER_DEFAULT_BACKEND == 0 || STORMBREAKER_DEFAULT_BACKEND == 3,
              "STORMBREAKER_DEFAULT_BACKEND must be 0 (TLSF) or 3 (TLSF-sharded).");
static_assert(STORMBREAKER_LOCK_MEMORY_BACKEND != 0,
              "StormBreaker build requires STORMBREAKER_LOCK_MEMORY_BACKEND=1.");

namespace {

using Clock = std::chrono::steady_clock;
using MemoryPool::BackendKind;
using MemoryPool::BackendRoute;
using MemoryPool::ExtendedPoolStats;
using MemoryPool::Internal::BackendStats;
using MemoryPool::Internal::MemoryBackend;
using StormInternalUtils::AtomicLatencyHistogram;
using StormInternalUtils::AtomicUpdateMax;
using StormInternalUtils::MergeLatencyHistogram;
using StormInternalUtils::SaturatingSubtract;
using StormInternalUtils::ScopedSrwExclusive;

constexpr BackendKind kCompiledDefaultBackend =
    STORMBREAKER_DEFAULT_BACKEND == 3 ? BackendKind::TlsfSharded : BackendKind::Tlsf;
#if STORMBREAKER_DEFAULT_BACKEND == 3
constexpr char kBuildBackendIdentity[] = "locked-tlsf-sharded";
#else
constexpr char kBuildBackendIdentity[] = "locked-tlsf";
#endif
constexpr size_t kRequestedLiveBudgetBytes = size_t{1} << 30;

enum class OperationKind : uint8_t { Allocate, Free, Reallocate };

struct BackendSet {
    BackendKind kind = BackendKind::Tlsf;
    MemoryBackend* tlsf = nullptr;
};

struct AllocationRecord {
    size_t requestedBytes;
    size_t usableBytes;
    BackendRoute route;
};

std::mutex g_lifecycleMutex;
std::atomic<BackendSet*> g_backendSet{nullptr};
std::atomic<bool> g_backendClosing{false};
std::atomic<uint32_t> g_activeBackendOperations{0};
thread_local uint32_t tls_backendOperationDepth = 0;
std::atomic<bool> g_latencyTrackingEnabled{false};
std::atomic<BackendKind> g_selectedBackend{kCompiledDefaultBackend};

MemoryPool::Config g_config = {
    64u * 1024u * 1024u, 1024u * 1024u * 1024u, 16u * 1024u * 1024u, 16u, false, true
};

std::mutex g_allocationMutex;
std::unordered_map<void*, AllocationRecord> g_allocations;
std::atomic<uint64_t> g_metadataLockWaitCount{0};
std::atomic<uint64_t> g_metadataLockWaitNanoseconds{0};
std::atomic<uint64_t> g_metadataMaxLockWaitNanoseconds{0};

std::atomic<size_t> g_budgetInUseBytes{0};
std::atomic<size_t> g_usableLiveBytes{0};
std::atomic<size_t> g_peakRequestedLiveBytes{0};
std::atomic<size_t> g_peakUsableLiveBytes{0};
std::atomic<uint32_t> g_allocCount{0};
std::atomic<uint32_t> g_freeCount{0};
std::atomic<uint32_t> g_reallocCount{0};
std::atomic<uint64_t> g_failureCount{0};

AtomicLatencyHistogram g_operationLatency;
AtomicLatencyHistogram g_allocateLatency;
AtomicLatencyHistogram g_freeLatency;
AtomicLatencyHistogram g_reallocateLatency;
AtomicLatencyHistogram g_copyLatency;
AtomicLatencyHistogram g_growthLatency;

class BackendOperationPin final {
public:
    BackendOperationPin() {
#if STORMBREAKER_PINNED_RUNTIME || STORMBREAKER_BENCHMARK_PINNED_HOTPATH
        active_ = true;
#else
        if (tls_backendOperationDepth != 0) {
            ++tls_backendOperationDepth;
            active_ = true;
            return;
        }
        if (g_backendClosing.load(std::memory_order_acquire)) return;
        g_activeBackendOperations.fetch_add(1, std::memory_order_acq_rel);
        if (g_backendClosing.load(std::memory_order_acquire)) {
            g_activeBackendOperations.fetch_sub(1, std::memory_order_release);
            return;
        }
        tls_backendOperationDepth = 1;
        active_ = true;
        outermost_ = true;
#endif
    }

    ~BackendOperationPin() {
#if !(STORMBREAKER_PINNED_RUNTIME || STORMBREAKER_BENCHMARK_PINNED_HOTPATH)
        if (!active_) return;
        --tls_backendOperationDepth;
        if (outermost_) g_activeBackendOperations.fetch_sub(1, std::memory_order_release);
#endif
    }

    explicit operator bool() const { return active_; }

private:
    bool active_ = false;
    bool outermost_ = false;
};

class ScopedOpLatency final {
public:
    explicit ScopedOpLatency(OperationKind kind) noexcept
        : kind_(kind),
          start_(g_latencyTrackingEnabled.load(std::memory_order_relaxed) ? Clock::now() : Clock::time_point{}) {}

    ~ScopedOpLatency() noexcept {
        if (!armed_ || start_ == Clock::time_point{}) return;
        const uint64_t ns = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_).count());
        g_operationLatency.Record(ns);
        (kind_ == OperationKind::Allocate ? g_allocateLatency
            : kind_ == OperationKind::Free ? g_freeLatency : g_reallocateLatency).Record(ns);
    }

    void Disarm() noexcept { armed_ = false; }

private:
    OperationKind kind_;
    Clock::time_point start_;
    bool armed_ = true;
};

template <typename T>
void IncrementDetailedCounter(std::atomic<T>& counter) noexcept {
    if (g_config.enableStats) counter.fetch_add(1, std::memory_order_relaxed);
}

void AddDetailedOperationCounter(OperationKind kind, uint32_t amount = 1u) noexcept {
    if (!g_config.enableStats || amount == 0) return;
    (kind == OperationKind::Allocate ? g_allocCount
        : kind == OperationKind::Free ? g_freeCount : g_reallocCount).fetch_add(amount, std::memory_order_relaxed);
}

const char* BackendName(BackendKind kind) noexcept {
    static constexpr const char* kNames[] = {"tlsf", "mimalloc", "tlsf-sharded", "hybrid"};
    const size_t idx = static_cast<size_t>(kind);
    return idx < _countof(kNames) ? kNames[idx] : "unknown";
}

bool IsValidConfig(const MemoryPool::Config& c) noexcept {
    return c.initialSize != 0 && c.maxSize != 0 && c.extendGranularity != 0 &&
           c.initialSize <= c.maxSize && c.alignment >= sizeof(void*) &&
           (c.alignment & (c.alignment - 1)) == 0;
}

BackendSet* PublishedBackendSet() noexcept { return g_backendSet.load(std::memory_order_acquire); }

MemoryBackend* BackendForRoute(BackendSet* backends, BackendRoute route) noexcept {
    return (backends && route == BackendRoute::Tlsf) ? backends->tlsf : nullptr;
}

BackendRoute ResolveRoute(const BackendSet* backends, BackendRoute requested) noexcept {
    if (!backends) return BackendRoute::Automatic;
    return requested != BackendRoute::Automatic ? requested : BackendRoute::Tlsf;
}

bool LocateBackend(BackendSet* backends, const void* ptr, BackendRoute requested,
                   bool exact, MemoryBackend** outBackend, BackendRoute* outRoute) {
    if (outBackend) *outBackend = nullptr;
    if (outRoute) *outRoute = BackendRoute::Automatic;
    if (!backends || !ptr || !backends->tlsf) return false;
    if (requested != BackendRoute::Automatic && requested != BackendRoute::Tlsf) return false;
    const bool hit = exact ? backends->tlsf->IsFromBackend(const_cast<void*>(ptr))
                           : backends->tlsf->MayContainAddress(ptr);
    if (!hit) return false;
    if (outBackend) *outBackend = backends->tlsf;
    if (outRoute) *outRoute = BackendRoute::Tlsf;
    return true;
}

void DestroyBackendSet(BackendSet* backends) {
    if (!backends) return;
    if (backends->tlsf) { backends->tlsf->Shutdown(); delete backends->tlsf; }
    delete backends;
}

std::unique_lock<std::mutex> AcquireAllocationLock() {
    std::unique_lock<std::mutex> lock(g_allocationMutex, std::defer_lock);
    if (lock.try_lock()) return lock;
    if (!g_latencyTrackingEnabled.load(std::memory_order_relaxed)) { lock.lock(); return lock; }
    const Clock::time_point start = Clock::now();
    lock.lock();
    const uint64_t waitNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
    g_metadataLockWaitCount.fetch_add(1, std::memory_order_relaxed);
    g_metadataLockWaitNanoseconds.fetch_add(waitNs, std::memory_order_relaxed);
    AtomicUpdateMax(g_metadataMaxLockWaitNanoseconds, waitNs);
    return lock;
}

bool InsertAllocation(void* ptr, size_t requested, size_t usable, BackendRoute route) {
    auto lock = AcquireAllocationLock();
    try { return g_allocations.emplace(ptr, AllocationRecord{requested, usable, route}).second; }
    catch (const std::bad_alloc&) { return false; }
}

bool FindOrRemoveAllocation(void* ptr, AllocationRecord& record, bool remove) {
    auto lock = AcquireAllocationLock();
    const auto it = g_allocations.find(ptr);
    if (it == g_allocations.end()) return false;
    record = it->second;
    if (remove) g_allocations.erase(it);
    return true;
}

bool UpdateAllocation(void* oldPtr, void* newPtr, size_t requested, size_t usable, BackendRoute route) {
    auto lock = AcquireAllocationLock();
    auto node = g_allocations.extract(oldPtr);
    if (node.empty()) return false;
    node.key() = newPtr;
    node.mapped() = {requested, usable, route};
    g_allocations.insert(std::move(node));
    return true;
}

bool TryReserveBudget(size_t bytes) noexcept {
    if (bytes == 0) return true;
    size_t cur = g_budgetInUseBytes.load(std::memory_order_relaxed);
    for (;;) {
        if (bytes > kRequestedLiveBudgetBytes - cur) return false;
        if (g_budgetInUseBytes.compare_exchange_weak(cur, cur + bytes, std::memory_order_acq_rel, std::memory_order_relaxed)) return true;
    }
}

void ReleaseBudget(size_t bytes) noexcept {
    if (bytes != 0) SaturatingSubtract(g_budgetInUseBytes, bytes);
}

void CaptureLivePeaks() noexcept {
    if (!g_config.enableStats) return;
    AtomicUpdateMax(g_peakRequestedLiveBytes, g_budgetInUseBytes.load(std::memory_order_relaxed));
    AtomicUpdateMax(g_peakUsableLiveBytes, g_usableLiveBytes.load(std::memory_order_relaxed));
}

void AdjustLiveBytes(size_t oldUsable, size_t newUsable) noexcept {
    if (newUsable >= oldUsable) g_usableLiveBytes.fetch_add(newUsable - oldUsable, std::memory_order_relaxed);
    else SaturatingSubtract(g_usableLiveBytes, oldUsable - newUsable);
}

void ResetCoreStats() noexcept {
    g_peakRequestedLiveBytes.store(g_budgetInUseBytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
    g_peakUsableLiveBytes.store(g_usableLiveBytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
    g_allocCount.store(0, std::memory_order_relaxed);
    g_freeCount.store(0, std::memory_order_relaxed);
    g_reallocCount.store(0, std::memory_order_relaxed);
    g_failureCount.store(0, std::memory_order_relaxed);
    g_metadataLockWaitCount.store(0, std::memory_order_relaxed);
    g_metadataLockWaitNanoseconds.store(0, std::memory_order_relaxed);
    g_metadataMaxLockWaitNanoseconds.store(0, std::memory_order_relaxed);
    g_operationLatency.Reset();
    g_allocateLatency.Reset();
    g_freeLatency.Reset();
    g_reallocateLatency.Reset();
    g_copyLatency.Reset();
    g_growthLatency.Reset();
}

size_t ToLegacySize(uint64_t value) noexcept {
    const uint64_t maximum = (std::numeric_limits<size_t>::max)();
    return static_cast<size_t>(value > maximum ? maximum : value);
}

MemoryPool::RoutedAllocation AllocateRoutedImpl(size_t physicalSize, size_t requestedCharge, size_t alignment,
                                                BackendRoute requestedRoute, bool trackAllocation) {
    ScopedOpLatency timer(OperationKind::Allocate);
    MemoryPool::RoutedAllocation result{nullptr, 0, BackendRoute::Automatic};
    BackendOperationPin operation;
    if (!operation) { timer.Disarm(); return result; }
    BackendSet* backends = PublishedBackendSet();
    if (!backends || physicalSize == 0) return result;
    if (alignment != 0 && (alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0)) {
        IncrementDetailedCounter(g_failureCount);
        return result;
    }

    const BackendRoute route = ResolveRoute(backends, requestedRoute);
    MemoryBackend* backend = BackendForRoute(backends, route);
    if (!backend || !TryReserveBudget(requestedCharge)) {
        IncrementDetailedCounter(g_failureCount);
        return result;
    }

    size_t usableSize = 0;
    void* ptr = alignment == 0 ? backend->Allocate(physicalSize, &usableSize)
                               : backend->AllocateAligned(physicalSize, alignment, &usableSize);
    if (!ptr) {
        ReleaseBudget(requestedCharge);
        IncrementDetailedCounter(g_failureCount);
        return result;
    }
    if (usableSize < physicalSize) usableSize = physicalSize;
    if (trackAllocation && !InsertAllocation(ptr, requestedCharge, usableSize, route)) {
        backend->Free(ptr);
        ReleaseBudget(requestedCharge);
        IncrementDetailedCounter(g_failureCount);
        return result;
    }

    g_usableLiveBytes.fetch_add(usableSize, std::memory_order_relaxed);
    AddDetailedOperationCounter(OperationKind::Allocate);
    if (g_config.enableDebug) {
        Logger::GetInstance().LogDebug(
            "%s allocate: ptr=%p, physical=%zu, charge=%zu, usable=%zu, align=%zu",
            backend->GetName(), ptr, physicalSize, requestedCharge, usableSize, alignment);
    }
    return {ptr, usableSize, route};
}

struct RoutedVisitContext {
    MemoryPool::AllocationVisitor visitor;
    void* context;
    BackendRoute route;
};

bool ForwardRoutedVisit(void* ptr, size_t usableSize, void* user) {
    auto* visit = static_cast<RoutedVisitContext*>(user);
    return visit->visitor(ptr, usableSize, visit->route, visit->context);
}

} // namespace

namespace MemoryPool {

namespace FastFilter {

static_assert(std::atomic<uintptr_t>::is_always_lock_free, "FastFilter bounds require lock-free atomic uintptr_t");
static_assert(std::atomic<uint32_t>::is_always_lock_free, "FastFilter bitset requires lock-free atomic uint32_t");

GlobalState g_state{};

BoundsSnapshot GetBoundsSnapshot() noexcept {
    return {g_state.minAddr.load(std::memory_order_acquire),
            g_state.maxAddrInclusive.load(std::memory_order_acquire)};
}

} // namespace FastFilter

namespace Internal {
namespace FastFilterInternal {

namespace { SRWLOCK g_fastFilterLock = SRWLOCK_INIT; }

bool RegisterGlobalRange(void* base, size_t size) noexcept {
    return StormInternalUtils::RegisterPageBits64K(
        g_fastFilterLock, FastFilter::g_state.minAddr, FastFilter::g_state.maxAddrInclusive,
        FastFilter::g_state.pageBits, base, size);
}

void UnregisterGlobalRange(void* base, size_t size) noexcept {
    StormInternalUtils::UnregisterPageBits64K(
        g_fastFilterLock, FastFilter::g_state.minAddr, FastFilter::g_state.maxAddrInclusive,
        FastFilter::g_state.pageBits, FastFilter::kPageBitsetWords, base, size);
}

void ResetGlobalFilter() noexcept {
    ScopedSrwExclusive guard(g_fastFilterLock);
    FastFilter::g_state.minAddr.store(UINTPTR_MAX, std::memory_order_release);
    FastFilter::g_state.maxAddrInclusive.store(0, std::memory_order_release);
    for (size_t w = 0; w < FastFilter::kPageBitsetWords; ++w) {
        FastFilter::g_state.pageBits[w].store(0, std::memory_order_release);
    }
}

} // namespace FastFilterInternal
} // namespace Internal

bool Initialize() {
    std::lock_guard<std::mutex> lifecycleLock(g_lifecycleMutex);
    if (PublishedBackendSet()) return true;
    if (!IsValidConfig(g_config)) {
        Logger::GetInstance().LogError("MemoryPool configuration is invalid");
        return false;
    }

    const BackendKind selected = kCompiledDefaultBackend;
    Logger::GetInstance().LogInfo("Memory backend is locked by this build: %s (%s)", BackendName(selected), kBuildBackendIdentity);

    std::unique_ptr<BackendSet> backends(new (std::nothrow) BackendSet{selected, nullptr});
    if (!backends) {
        Logger::GetInstance().LogError("Failed to allocate the immutable backend route set");
        return false;
    }

    std::unique_ptr<MemoryBackend> tlsf;
    try {
        tlsf = selected == BackendKind::TlsfSharded
            ? Internal::CreateTlsfShardedBackend(true)
            : Internal::CreateTlsfBackend(true);
    } catch (const std::bad_alloc&) {
        Logger::GetInstance().LogError("Failed to allocate memory backend state");
        return false;
    }
    if (!tlsf) {
        Logger::GetInstance().LogError("Selected memory backend '%s' has no active TLSF instance", BackendName(selected));
        return false;
    }
    tlsf->SetThreadSafety(true);
    if (!tlsf->Initialize(g_config)) {
        Logger::GetInstance().LogError("TLSF backend initialization failed");
        return false;
    }

    { auto lock = AcquireAllocationLock(); g_allocations.clear(); }
    g_budgetInUseBytes.store(0, std::memory_order_relaxed);
    g_usableLiveBytes.store(0, std::memory_order_relaxed);
    ResetCoreStats();

    g_backendClosing.store(false, std::memory_order_release);
    backends->tlsf = tlsf.release();
    g_selectedBackend.store(selected, std::memory_order_release);
    g_backendSet.store(backends.release(), std::memory_order_release);
    Logger::GetInstance().LogInfo("MemoryPool initialized with backend=%s, requested-live budget=1024 MB", BackendName(selected));
    return true;
}

void Shutdown() {
    std::lock_guard<std::mutex> lifecycleLock(g_lifecycleMutex);
    bool expectedClosing = false;
    if (!g_backendClosing.compare_exchange_strong(expectedClosing, true, std::memory_order_acq_rel)) return;

    const ULONGLONG drainDeadline = GetTickCount64() + 20000u;
    for (uint32_t wait = 0; g_activeBackendOperations.load(std::memory_order_acquire) != 0; ++wait) {
        if (GetTickCount64() >= drainDeadline) {
            Logger::GetInstance().LogError("MemoryPool shutdown timed out waiting for active operations");
            g_backendClosing.store(false, std::memory_order_release);
            return;
        }
        if ((wait & 63u) == 63u) Sleep(wait >= 256u ? 1u : 0u);
        else YieldProcessor();
    }
    BackendSet* backends = PublishedBackendSet();
    if (!backends) { g_backendClosing.store(false, std::memory_order_release); return; }

    const uint64_t reqLive = g_budgetInUseBytes.load(std::memory_order_acquire);
    const uint64_t useLive = g_usableLiveBytes.load(std::memory_order_acquire);
    if (reqLive != 0 || useLive != 0) {
        Logger::GetInstance().LogWarning("MemoryPool shutdown refused with requested=%llu, usable=%llu bytes still live",
                                         static_cast<unsigned long long>(reqLive), static_cast<unsigned long long>(useLive));
        g_backendClosing.store(false, std::memory_order_release);
        return;
    }

    g_backendSet.store(nullptr, std::memory_order_release);
    DestroyBackendSet(backends);
    Internal::FastFilterInternal::ResetGlobalFilter();
    { auto lock = AcquireAllocationLock(); g_allocations.clear(); }
    g_budgetInUseBytes.store(0, std::memory_order_relaxed);
    g_usableLiveBytes.store(0, std::memory_order_relaxed);
    g_backendClosing.store(false, std::memory_order_release);
    Logger::GetInstance().LogInfo("MemoryPool shutdown complete");
}

bool IsInitialized() { return PublishedBackendSet() != nullptr; }
void* Allocate(size_t size) { return AllocateRoutedImpl(size, size, 0, BackendRoute::Automatic, true).pointer; }

void* AllocateAligned(size_t size, size_t alignment) {
    return AllocateRoutedImpl(size, size, alignment ? alignment : g_config.alignment, BackendRoute::Automatic, true).pointer;
}

void* AllocateAlignedKnownSize(size_t size, size_t alignment) {
    return AllocateRoutedImpl(size, size, alignment ? alignment : g_config.alignment, BackendRoute::Automatic, false).pointer;
}

BackendRoute SelectRoute(size_t /*stormRequestedSize*/) {
    BackendOperationPin operation;
    return operation ? ResolveRoute(PublishedBackendSet(), BackendRoute::Automatic) : BackendRoute::Automatic;
}

RoutedAllocation AllocateRouted(size_t size, size_t alignment, BackendRoute route) {
    return AllocateRoutedImpl(size, size, alignment, route, false);
}

RoutedAllocation AllocateRouted(size_t physicalSize, size_t requestedCharge, size_t alignment, BackendRoute route) {
    return AllocateRoutedImpl(physicalSize, requestedCharge, alignment, route, false);
}

void* Reallocate(void* ptr, size_t newSize) {
    if (!ptr) return Allocate(newSize);
    if (newSize == 0) { Free(ptr); return nullptr; }

    ScopedOpLatency timer(OperationKind::Reallocate);
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    if (!backends) return nullptr;

    AllocationRecord oldRec{};
    if (!FindOrRemoveAllocation(ptr, oldRec, false)) { IncrementDetailedCounter(g_failureCount); return nullptr; }
    MemoryBackend* oldBackend = BackendForRoute(backends, oldRec.route);
    if (!oldBackend || oldRec.usableBytes == 0) { IncrementDetailedCounter(g_failureCount); return nullptr; }

    const size_t growth = newSize > oldRec.requestedBytes ? newSize - oldRec.requestedBytes : 0;
    if (growth != 0 && !TryReserveBudget(growth)) { IncrementDetailedCounter(g_failureCount); return nullptr; }

    const BackendRoute targetRoute = ResolveRoute(backends, BackendRoute::Automatic);
    if (!BackendForRoute(backends, targetRoute)) {
        ReleaseBudget(growth);
        IncrementDetailedCounter(g_failureCount);
        return nullptr;
    }

    size_t usableSize = 0;
    void* newPtr = oldBackend->Reallocate(ptr, newSize, &usableSize);
    if (!newPtr) {
        ReleaseBudget(growth);
        IncrementDetailedCounter(g_failureCount);
        return nullptr;
    }
    if (usableSize < newSize) usableSize = newSize;
    if (!UpdateAllocation(ptr, newPtr, newSize, usableSize, targetRoute) &&
        !InsertAllocation(newPtr, newSize, usableSize, targetRoute)) {
        Logger::GetInstance().LogError("Failed to track reallocated block: ptr=%p", newPtr);
    }

    CaptureLivePeaks();
    if (newSize < oldRec.requestedBytes) ReleaseBudget(oldRec.requestedBytes - newSize);
    AdjustLiveBytes(oldRec.usableBytes, usableSize);
    AddDetailedOperationCounter(OperationKind::Reallocate);
    return newPtr;
}

InPlaceReallocateStatus ReallocateInPlaceRouted(void* ptr, size_t oldRequestedSize, size_t newRequestedSize,
                                                BackendRoute route, size_t* newUsableSize) {
    return ReallocateInPlaceRouted(ptr, oldRequestedSize, newRequestedSize, newRequestedSize, route, newUsableSize);
}

InPlaceReallocateStatus ReallocateInPlaceRouted(void* ptr, size_t oldRequestedCharge, size_t newPhysicalSize,
                                                size_t newRequestedCharge, BackendRoute route,
                                                size_t* newUsableSize, FreeValidator validator,
                                                InPlaceCommitCallback onCommit, void* context) {
    if (newUsableSize) *newUsableSize = 0;
    ScopedOpLatency timer(OperationKind::Reallocate);
    BackendOperationPin operation;
    if (!operation) return InPlaceReallocateStatus::NotOwned;
    if (!ptr || newPhysicalSize == 0) return InPlaceReallocateStatus::InvalidArgument;

    BackendSet* backends = PublishedBackendSet();
    MemoryBackend* backend = route == BackendRoute::Automatic ? nullptr : BackendForRoute(backends, route);
    if (!backend && !LocateBackend(backends, ptr, route, false, &backend, nullptr)) {
        return InPlaceReallocateStatus::NotOwned;
    }
    const size_t growth = newRequestedCharge > oldRequestedCharge ? newRequestedCharge - oldRequestedCharge : 0;
    if (growth != 0 && !TryReserveBudget(growth)) {
        IncrementDetailedCounter(g_failureCount);
        return InPlaceReallocateStatus::BudgetExceeded;
    }

    size_t oldUsable = 0, usableSize = 0;
    void* result = backend->ReallocateInPlace(ptr, newPhysicalSize, &oldUsable, &usableSize, validator, onCommit, context);
    if (result != ptr) {
        ReleaseBudget(growth);
        return oldUsable == 0 ? InPlaceReallocateStatus::NotOwned : InPlaceReallocateStatus::Failed;
    }
    if (usableSize < newPhysicalSize) usableSize = newPhysicalSize;
    CaptureLivePeaks();
    if (newRequestedCharge < oldRequestedCharge) ReleaseBudget(oldRequestedCharge - newRequestedCharge);
    AdjustLiveBytes(oldUsable, usableSize);
    AddDetailedOperationCounter(OperationKind::Reallocate);
    if (newUsableSize) *newUsableSize = usableSize;
    return InPlaceReallocateStatus::Succeeded;
}

static void FreeKnownSizeImpl(void* ptr, size_t knownSize, bool lookupTracked) {
    if (!ptr) return;
    ScopedOpLatency timer(OperationKind::Free);
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    if (!backends) return;

    AllocationRecord rec{};
    const bool tracked = lookupTracked && FindOrRemoveAllocation(ptr, rec, true);
    MemoryBackend* backend = nullptr;
    if (tracked) backend = BackendForRoute(backends, rec.route);
    else if (!LocateBackend(backends, ptr, BackendRoute::Automatic, false, &backend, &rec.route)) return;

    const size_t freedUsable = backend ? backend->Free(ptr) : 0;
    if (freedUsable == 0) {
        if (tracked) InsertAllocation(ptr, rec.requestedBytes, rec.usableBytes, rec.route);
        return;
    }
    if (!tracked) {
        rec.requestedBytes = knownSize != 0 ? knownSize : freedUsable;
        rec.usableBytes = freedUsable;
    }
    CaptureLivePeaks();
    ReleaseBudget(rec.requestedBytes);
    SaturatingSubtract(g_usableLiveBytes, rec.usableBytes);
    AddDetailedOperationCounter(OperationKind::Free);
    if (g_config.enableDebug) {
        Logger::GetInstance().LogDebug("%s free: ptr=%p, requested=%llu", backend->GetName(), ptr,
                                       static_cast<unsigned long long>(rec.requestedBytes));
    }
}

void FreeKnownSizeUntracked(void* ptr, size_t knownSize) { FreeKnownSizeImpl(ptr, knownSize, false); }
void Free(void* ptr) { FreeKnownSizeImpl(ptr, 0, true); }

bool FreeRouted(void* ptr, size_t knownSize, BackendRoute route, size_t* freedUsableSize) {
    return FreeRoutedConditional(ptr, knownSize, route, nullptr, nullptr, freedUsableSize);
}

bool FreeRoutedConditional(void* ptr, size_t knownSize, BackendRoute route,
                           FreeValidator validator, void* context, size_t* freedUsableSize) {
    if (freedUsableSize) *freedUsableSize = 0;
    if (!ptr) return false;
    ScopedOpLatency timer(OperationKind::Free);
    BackendOperationPin operation;
    if (!operation) return false;

    BackendSet* backends = PublishedBackendSet();
    MemoryBackend* backend = nullptr;
    BackendRoute actualRoute = route;
    if (route == BackendRoute::Automatic) {
        if (!LocateBackend(backends, ptr, route, false, &backend, &actualRoute)) return false;
    } else {
        backend = BackendForRoute(backends, route);
    }
    if (!backend) return false;

    const size_t usable = validator ? backend->FreeConditional(ptr, validator, context) : backend->Free(ptr);
    if (usable == 0) return false;
    CaptureLivePeaks();
    ReleaseBudget(knownSize);
    SaturatingSubtract(g_usableLiveBytes, usable);
    AddDetailedOperationCounter(OperationKind::Free);
    if (freedUsableSize) *freedUsableSize = usable;
    return true;
}

BatchFreeResult FreeRoutedBatch(const BatchFreeEntry* entries, size_t count, BackendRoute route) {
    BatchFreeResult result{};
    if ((!entries && count != 0) || count == 0 || route == BackendRoute::Automatic) return result;
    ScopedOpLatency timer(OperationKind::Free);
    BackendOperationPin operation;
    MemoryBackend* backend = operation ? BackendForRoute(PublishedBackendSet(), route) : nullptr;
    if (!backend) return result;

    result = backend->FreeBatch(entries, count);
    if (result.freedCount > count || result.usableBytes > (std::numeric_limits<size_t>::max)()) {
        IncrementDetailedCounter(g_failureCount);
        return {};
    }
    if (result.freedCount != 0) {
        CaptureLivePeaks();
        for (size_t i = 0; i < result.freedCount; ++i) ReleaseBudget(entries[i].requestedCharge);
        SaturatingSubtract(g_usableLiveBytes, static_cast<size_t>(result.usableBytes));
        AddDetailedOperationCounter(OperationKind::Free, static_cast<uint32_t>(result.freedCount));
    }
    return result;
}

bool IsFromPool(void* ptr) { return OwnsAddress(ptr, nullptr); }

size_t GetBlockSize(void* ptr) {
    AllocationOwnership own{};
    return QueryAllocation(ptr, &own) ? own.usableSize : 0;
}

bool OwnsAddress(const void* ptr, BackendRoute* route) {
    if (route) *route = BackendRoute::Automatic;
    BackendOperationPin operation;
    if (!operation) return false;
    BackendRoute actual = BackendRoute::Automatic;
    const bool owned = LocateBackend(PublishedBackendSet(), ptr, BackendRoute::Automatic, true, nullptr, &actual);
    if (route && owned) *route = actual;
    return owned;
}

bool MayOwnAddress(const void* ptr, BackendRoute* route) {
    if (route) *route = BackendRoute::Automatic;
    if (!ptr || !FastFilter::MayOwnAddressFast(ptr)) return false;
    if (!route) return PublishedBackendSet() != nullptr;
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    if (backends && backends->tlsf && backends->tlsf->MayContainAddress(ptr)) {
        *route = BackendRoute::Tlsf;
        return true;
    }
    return false;
}

bool QueryAllocation(void* ptr, AllocationOwnership* ownership) {
    return QueryAllocation(ptr, BackendRoute::Automatic, ownership);
}

bool QueryAllocation(void* ptr, BackendRoute requestedRoute, AllocationOwnership* ownership) {
    if (ownership) *ownership = {BackendRoute::Automatic, 0};
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    if (!backends || !backends->tlsf) return false;
    if (requestedRoute != BackendRoute::Automatic && requestedRoute != BackendRoute::Tlsf) return false;
    size_t usable = 0;
    if (!backends->tlsf->QueryAllocation(ptr, &usable) || usable == 0) return false;
    if (ownership) *ownership = {BackendRoute::Tlsf, usable};
    return true;
}

bool VisitAllocations(BackendRoute route, AllocationVisitor visitor, void* context) {
    if (!visitor) return false;
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    if (!backends) return false;
    if (route != BackendRoute::Automatic && route != BackendRoute::Tlsf) return false;
    if (!backends->tlsf) return route == BackendRoute::Automatic;
    RoutedVisitContext visit{visitor, context, BackendRoute::Tlsf};
    return backends->tlsf->VisitAllocatedBlocks(ForwardRoutedVisit, &visit);
}

size_t GetUsedSize() { return ToLegacySize(g_budgetInUseBytes.load(std::memory_order_relaxed)); }

bool ExtendPool(size_t additionalSize) {
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    return backends && backends->tlsf && additionalSize != 0 && backends->tlsf->Extend(additionalSize);
}

void TrimRoute(BackendRoute route) {
    BackendOperationPin operation;
    BackendSet* backends = operation ? PublishedBackendSet() : nullptr;
    if (backends && backends->tlsf && (route == BackendRoute::Automatic || route == BackendRoute::Tlsf)) {
        backends->tlsf->Trim();
    }
}

void TrimFreePages() { TrimRoute(BackendRoute::Automatic); }

ExtendedPoolStats GetExtendedStats() {
    BackendOperationPin operation;
    BackendSet* backends = PublishedBackendSet();
    ExtendedPoolStats r{};
    r.backendKind = g_selectedBackend.load(std::memory_order_acquire);
    r.initialized = operation && backends != nullptr;
    r.requestedLiveBytes = g_budgetInUseBytes.load(std::memory_order_relaxed);
    r.requestedLiveBudgetBytes = kRequestedLiveBudgetBytes;
    r.usableLiveBytes = g_usableLiveBytes.load(std::memory_order_relaxed);
    r.peakRequestedLiveBytes = (std::max)(static_cast<uint64_t>(g_peakRequestedLiveBytes.load(std::memory_order_relaxed)), r.requestedLiveBytes);
    r.peakUsableLiveBytes = (std::max)(static_cast<uint64_t>(g_peakUsableLiveBytes.load(std::memory_order_relaxed)), r.usableLiveBytes);
    r.allocCount = g_allocCount.load(std::memory_order_relaxed);
    r.freeCount = g_freeCount.load(std::memory_order_relaxed);
    r.reallocCount = g_reallocCount.load(std::memory_order_relaxed);
    r.failureCount = g_failureCount.load(std::memory_order_relaxed);

    BackendStats bs{};
    if (operation && backends && backends->tlsf) {
        const auto raw = backends->tlsf->GetStats();
        bs = raw;
        MergeLatencyHistogram(bs.lockWaitLatency, MemoryPool::LatencyHistogramStats{});
    }
    r.reservedBytes = bs.reservedBytes;
    r.committedBytes = bs.committedBytes;
    r.peakReservedBytes = bs.peakReservedBytes;
    r.peakCommittedBytes = bs.peakCommittedBytes;
    r.extendCount = bs.growthCount;
    r.trimCount = bs.trimCount;
    r.lockWaitCount = bs.lockWaitCount + g_metadataLockWaitCount.load(std::memory_order_relaxed);
    r.lockWaitNanoseconds = bs.lockWaitNanoseconds + g_metadataLockWaitNanoseconds.load(std::memory_order_relaxed);
    r.maxLockWaitNanoseconds = (std::max)(bs.maxLockWaitNanoseconds, g_metadataMaxLockWaitNanoseconds.load(std::memory_order_relaxed));
    r.lockWaitLatency = bs.lockWaitLatency;
    r.operationLatency = g_operationLatency.Snapshot();
    r.allocateLatency = g_allocateLatency.Snapshot();
    r.freeLatency = g_freeLatency.Snapshot();
    r.reallocateLatency = g_reallocateLatency.Snapshot();
    r.copyLatency = g_copyLatency.Snapshot();
    r.growthLatency = g_growthLatency.Snapshot();
    return r;
}

uint64_t GetRequestedLiveBytes() { return g_budgetInUseBytes.load(std::memory_order_relaxed); }
BackendKind GetBackendKind() { return g_selectedBackend.load(std::memory_order_acquire); }
const char* GetBackendName() { return BackendName(GetBackendKind()); }
const char* GetBuildBackendIdentity() { return kBuildBackendIdentity; }

PoolStats GetStats() {
    const ExtendedPoolStats ext = GetExtendedStats();
    return {
        ToLegacySize(ext.reservedBytes),
        ToLegacySize(ext.requestedLiveBytes),
        ToLegacySize(ext.reservedBytes > ext.requestedLiveBytes ? ext.reservedBytes - ext.requestedLiveBytes : 0),
        ToLegacySize(ext.peakRequestedLiveBytes),
        ToLegacySize(ext.allocCount),
        ToLegacySize(ext.freeCount),
        ToLegacySize(ext.extendCount),
        ToLegacySize(ext.trimCount)
    };
}

void PrintStats() {
    const ExtendedPoolStats s = GetExtendedStats();
    auto& log = Logger::GetInstance();
    constexpr uint64_t MB = 1024 * 1024;
    log.LogInfo("=== MemoryPool stats (%s) ===", BackendName(s.backendKind));
    log.LogInfo("requested-live=%llu MB, usable-live=%llu MB, peak=%llu MB",
                static_cast<unsigned long long>(s.requestedLiveBytes / MB),
                static_cast<unsigned long long>(s.usableLiveBytes / MB),
                static_cast<unsigned long long>(s.peakRequestedLiveBytes / MB));
    log.LogInfo("reserved=%llu MB, committed=%llu MB",
                static_cast<unsigned long long>(s.reservedBytes / MB),
                static_cast<unsigned long long>(s.committedBytes / MB));
    log.LogInfo("alloc=%llu, free=%llu, realloc=%llu, failures=%llu",
                static_cast<unsigned long long>(s.allocCount), static_cast<unsigned long long>(s.freeCount),
                static_cast<unsigned long long>(s.reallocCount), static_cast<unsigned long long>(s.failureCount));
    log.LogInfo("growth=%llu, trim=%llu, lock-wait=%llu ns (%llu acquisitions)",
                static_cast<unsigned long long>(s.extendCount), static_cast<unsigned long long>(s.trimCount),
                static_cast<unsigned long long>(s.lockWaitNanoseconds), static_cast<unsigned long long>(s.lockWaitCount));
}

void ResetStats() {
    BackendOperationPin operation;
    if (!operation) return;
    ResetCoreStats();
    if (BackendSet* backends = PublishedBackendSet(); backends && backends->tlsf) backends->tlsf->ResetStats();
}

void SetLatencyTrackingEnabled(bool enabled) { g_latencyTrackingEnabled.store(enabled, std::memory_order_release); }
bool IsLatencyTrackingEnabled() { return g_latencyTrackingEnabled.load(std::memory_order_acquire); }
void RecordCopyLatency(uint64_t ns) { if (g_latencyTrackingEnabled.load(std::memory_order_relaxed)) g_copyLatency.Record(ns); }
void RecordGrowthLatency(uint64_t ns) { if (g_latencyTrackingEnabled.load(std::memory_order_relaxed)) g_growthLatency.Record(ns); }

bool SetConfig(const Config& config) {
    std::lock_guard<std::mutex> lifecycleLock(g_lifecycleMutex);
    if (PublishedBackendSet()) { Logger::GetInstance().LogWarning("MemoryPool configuration cannot change while initialized"); return false; }
    if (!IsValidConfig(config)) { Logger::GetInstance().LogError("Rejected invalid MemoryPool configuration"); return false; }
    g_config = config;
    return true;
}

Config GetConfig() { std::lock_guard<std::mutex> lifecycleLock(g_lifecycleMutex); return g_config; }

namespace Internal {

void* GetTLSFHandle() {
    BackendOperationPin op;
    BackendSet* b = op ? PublishedBackendSet() : nullptr;
    return (b && b->tlsf) ? b->tlsf->GetNativeHandle() : nullptr;
}

size_t GetPoolCount() {
    BackendOperationPin op;
    BackendSet* b = op ? PublishedBackendSet() : nullptr;
    return (b && b->tlsf) ? b->tlsf->GetPoolCount() : 0;
}

void DumpPoolInfo() {
    BackendOperationPin op;
    if (BackendSet* b = op ? PublishedBackendSet() : nullptr; b && b->tlsf) b->tlsf->DumpPoolInfo();
}

bool ValidatePool() {
    BackendOperationPin op;
    BackendSet* b = op ? PublishedBackendSet() : nullptr;
    return b && (!b->tlsf || b->tlsf->Validate());
}

} // namespace Internal
} // namespace MemoryPool

namespace JVM_MemPool {
namespace {
    constexpr size_t kJvmBlockSize = 0x28A8;
    constexpr uint32_t kJvmMagic = 0xDEADBEEF;
    struct JVMBlockHeader { uint32_t magic; size_t size; };
    std::mutex g_jvmMutex;
    std::vector<void*> g_jvmBlocks;
    std::atomic<bool> g_jvmInitialized{false};
}

bool Initialize() {
    if (!g_jvmInitialized.exchange(true, std::memory_order_acq_rel)) Logger::GetInstance().LogInfo("初始化JassVM内存池");
    return true;
}

void Cleanup() {
    if (!g_jvmInitialized.exchange(false, std::memory_order_acq_rel)) return;
    std::lock_guard<std::mutex> lock(g_jvmMutex);
    Logger::GetInstance().LogInfo("清理JassVM内存池，共%zu个块", g_jvmBlocks.size());
    for (void* ptr : g_jvmBlocks) VirtualFree(ptr, 0, MEM_RELEASE);
    g_jvmBlocks.clear();
}

void* Allocate(size_t size) {
    if (!g_jvmInitialized.load(std::memory_order_acquire) || size != kJvmBlockSize) return nullptr;
    std::lock_guard<std::mutex> lock(g_jvmMutex);
    void* rawPtr = VirtualAlloc(nullptr, size + sizeof(JVMBlockHeader), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!rawPtr) { Logger::GetInstance().LogError("JassVM分配失败: size=%zu", size); return nullptr; }
    auto* header = static_cast<JVMBlockHeader*>(rawPtr);
    header->magic = kJvmMagic;
    header->size = size;
    try { g_jvmBlocks.push_back(rawPtr); }
    catch (const std::bad_alloc&) { VirtualFree(rawPtr, 0, MEM_RELEASE); return nullptr; }
    return static_cast<uint8_t*>(rawPtr) + sizeof(JVMBlockHeader);
}

void Free(void* ptr) {
    if (!ptr || !g_jvmInitialized.load(std::memory_order_acquire)) return;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr < sizeof(JVMBlockHeader)) return;
    std::lock_guard<std::mutex> lock(g_jvmMutex);
    void* rawPtr = reinterpret_cast<void*>(addr - sizeof(JVMBlockHeader));
    auto it = std::find(g_jvmBlocks.begin(), g_jvmBlocks.end(), rawPtr);
    if (it == g_jvmBlocks.end()) return;
    if (static_cast<JVMBlockHeader*>(rawPtr)->magic != kJvmMagic) return;
    g_jvmBlocks.erase(it);
    VirtualFree(rawPtr, 0, MEM_RELEASE);
}

void* Realloc(void* oldPtr, size_t newSize) {
    if (newSize != kJvmBlockSize) return nullptr;
    return oldPtr ? oldPtr : Allocate(newSize);
}

bool IsFromPool(void* ptr) {
    if (!ptr || !g_jvmInitialized.load(std::memory_order_acquire)) return false;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr < sizeof(JVMBlockHeader)) return false;
    std::lock_guard<std::mutex> lock(g_jvmMutex);
    void* rawPtr = reinterpret_cast<void*>(addr - sizeof(JVMBlockHeader));
    return std::find(g_jvmBlocks.begin(), g_jvmBlocks.end(), rawPtr) != g_jvmBlocks.end();
}

size_t GetUsedSize() { std::lock_guard<std::mutex> lock(g_jvmMutex); return g_jvmBlocks.size() * kJvmBlockSize; }

void PrintStats() {
    std::lock_guard<std::mutex> lock(g_jvmMutex);
    Logger::GetInstance().LogInfo("=== JassVM内存池: 块=%zu, 总大小=%zu KB ===",
                                  g_jvmBlocks.size(), (g_jvmBlocks.size() * kJvmBlockSize) / 1024);
}
} // namespace JVM_MemPool

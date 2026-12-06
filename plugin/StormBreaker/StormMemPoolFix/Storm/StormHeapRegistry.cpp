#include "pch.h"
#include "StormHeapRegistry.h"
#include "StormInternalUtils.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <cstring>
#include <new>

namespace StormHeapRegistry {
namespace {

constexpr uint32_t kLifecycleUninitialized = 0;
constexpr uint32_t kLifecycleInitializing = 1;
constexpr uint32_t kLifecycleReady = 2;
constexpr uint32_t kLifecycleShuttingDown = 3;
constexpr uint32_t kNameTruncated = 1u;

bool TryIncrementReference(std::atomic<uint32_t>& refs) noexcept {
    if (refs.load(std::memory_order_relaxed) == UINT32_MAX) return false;
    if (refs.fetch_add(1u, std::memory_order_acq_rel) != UINT32_MAX) return true;
    refs.fetch_sub(1u, std::memory_order_release);
    return false;
}

bool TryDecrementReference(std::atomic<uint32_t>& refs) noexcept {
    if (refs.fetch_sub(1u, std::memory_order_release) != 0) return true;
    refs.fetch_add(1u, std::memory_order_relaxed);
    return false;
}

void CopyTruncatedName(char (&dst)[kHeapRegistryNameCapacity], uint32_t* flags, const char* src) noexcept {
    std::memset(dst, 0, sizeof(dst));
    *flags = 0;
    if (!src) return;
    uint32_t i = 0;
    for (; i + 1u < kHeapRegistryNameCapacity && src[i] != '\0'; ++i) dst[i] = src[i];
    dst[i] = '\0';
    if (i + 1u == kHeapRegistryNameCapacity && src[i] != '\0') *flags |= kNameTruncated;
}

uint32_t NextGeneration(uint32_t cur) noexcept { return ++cur == 0 ? 1u : cur; }

} // namespace

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct alignas(64) Registry::Entry {
    std::atomic<uint32_t> state{static_cast<uint32_t>(HeapState::Empty)};
    std::atomic<uint32_t> generation{0};
    std::atomic<uint32_t> operationReferences{0};
    std::atomic<uintptr_t> reservedSentinel{0};
    uint32_t heapId = kInvalidHeapId;
    HeapKind kind = HeapKind::Main;
    uint32_t sourceLine = 0;
    uint32_t nameFlags = 0;
    char name[kHeapRegistryNameCapacity]{};
    std::atomic<uint32_t> liveRequestedBytes{0};
    std::atomic<uint32_t> liveUsableBytes{0};
    std::atomic<uint32_t> peakRequestedBytes{0};
    std::atomic<uint32_t> peakUsableBytes{0};
    std::atomic<uint32_t> allocationCount{0};
    std::atomic<uint32_t> freeCount{0};
    std::atomic<uint32_t> reallocationCount{0};

    void ResetCounters() noexcept {
        liveRequestedBytes.store(0, std::memory_order_relaxed);
        liveUsableBytes.store(0, std::memory_order_relaxed);
        peakRequestedBytes.store(0, std::memory_order_relaxed);
        peakUsableBytes.store(0, std::memory_order_relaxed);
        allocationCount.store(0, std::memory_order_relaxed);
        freeCount.store(0, std::memory_order_relaxed);
        reallocationCount.store(0, std::memory_order_relaxed);
    }

    bool ConsumeOldUsage(uint64_t reqBytes, uint64_t useBytes) noexcept {
        StormInternalUtils::AtomicUpdateMax(peakRequestedBytes, liveRequestedBytes.load(std::memory_order_relaxed));
        StormInternalUtils::AtomicUpdateMax(peakUsableBytes, liveUsableBytes.load(std::memory_order_relaxed));
        const bool reqOk = StormInternalUtils::SaturatingSubtract(liveRequestedBytes, static_cast<uint32_t>(reqBytes));
        const bool useOk = StormInternalUtils::SaturatingSubtract(liveUsableBytes, static_cast<uint32_t>(useBytes));
        return reqOk && useOk;
    }
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

Registry::OperationGuard::~OperationGuard() noexcept { Reset(); }

Registry::OperationGuard::OperationGuard(OperationGuard&& other) noexcept
    : owner_(other.owner_), slot_(other.slot_), heapId_(other.heapId_), generation_(other.generation_),
      kind_(other.kind_), acquiredState_(other.acquiredState_), referenceHeld_(other.referenceHeld_) {
    other.owner_ = nullptr; other.heapId_ = kInvalidHeapId; other.generation_ = 0;
    other.acquiredState_ = HeapState::Empty; other.referenceHeld_ = false;
}

Registry::OperationGuard& Registry::OperationGuard::operator=(OperationGuard&& other) noexcept {
    if (this != &other) {
        Reset();
        owner_ = other.owner_; slot_ = other.slot_; heapId_ = other.heapId_; generation_ = other.generation_;
        kind_ = other.kind_; acquiredState_ = other.acquiredState_; referenceHeld_ = other.referenceHeld_;
        other.owner_ = nullptr; other.heapId_ = kInvalidHeapId; other.generation_ = 0;
        other.acquiredState_ = HeapState::Empty; other.referenceHeld_ = false;
    }
    return *this;
}

void Registry::OperationGuard::RecordAllocation(uint64_t req, uint64_t use) noexcept {
    if (owner_) owner_->RecordAllocation(slot_, req, use);
}
void Registry::OperationGuard::RecordFree(uint64_t req, uint64_t use) noexcept {
    if (owner_) owner_->RecordFree(slot_, req, use);
}
void Registry::OperationGuard::RecordReallocation(uint64_t oReq, uint64_t oUse, uint64_t nReq, uint64_t nUse) noexcept {
    if (owner_) owner_->RecordReallocation(slot_, oReq, oUse, nReq, nUse);
}

void Registry::OperationGuard::Reset() noexcept {
    if (owner_ && referenceHeld_) owner_->ReleaseOperation(slot_);
    owner_ = nullptr; heapId_ = kInvalidHeapId; generation_ = 0;
    acquiredState_ = HeapState::Empty; referenceHeld_ = false;
}

Registry::~Registry() noexcept { Shutdown(); }

bool Registry::Initialize() noexcept {
    static_assert(alignof(Entry) == 64, "Registry entries must remain cache-line aligned");
    static_assert(sizeof(Entry) == 128, "Registry entry footprint changed unexpectedly");
    static_assert(sizeof(Entry) * kHeapRegistryCapacity == 2u * 1024u * 1024u, "Registry fixed storage must remain exactly 2 MiB");

    uint32_t expected = kLifecycleUninitialized;
    if (!lifecycle_.compare_exchange_strong(expected, kLifecycleInitializing, std::memory_order_acq_rel, std::memory_order_acquire)) {
        if (expected == kLifecycleReady) return true;
        while (expected == kLifecycleInitializing) {
            PauseForTransition(64);
            expected = lifecycle_.load(std::memory_order_acquire);
        }
        return expected == kLifecycleReady;
    }
    void* storage = VirtualAlloc(nullptr, sizeof(Entry) * kHeapRegistryCapacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!storage) { lifecycle_.store(kLifecycleUninitialized, std::memory_order_release); return false; }
    entries_ = static_cast<Entry*>(storage);
    for (uint32_t i = 0; i < kHeapRegistryCapacity; ++i) new (&entries_[i]) Entry();
    occupiedSlots_.store(0, std::memory_order_relaxed);
    insertionCollisionProbes_.store(0, std::memory_order_relaxed);
    capacityFailures_.store(0, std::memory_order_relaxed);
    degradedEvents_.store(0, std::memory_order_relaxed);
    lifecycle_.store(kLifecycleReady, std::memory_order_release);
    return true;
}

bool Registry::Shutdown() noexcept {
    uint32_t expected = kLifecycleReady;
    if (!lifecycle_.compare_exchange_strong(expected, kLifecycleShuttingDown, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return expected == kLifecycleUninitialized;
    }
    for (uint32_t i = 0; i < kHeapRegistryCapacity; ++i) {
        if (entries_[i].operationReferences.load(std::memory_order_acquire) != 0) {
            lifecycle_.store(kLifecycleReady, std::memory_order_release);
            return false;
        }
    }
    Entry* storage = entries_;
    entries_ = nullptr;
    for (uint32_t i = 0; i < kHeapRegistryCapacity; ++i) storage[i].~Entry();
    VirtualFree(storage, 0, MEM_RELEASE);
    lifecycle_.store(kLifecycleUninitialized, std::memory_order_release);
    return true;
}

bool Registry::IsInitialized() const noexcept { return lifecycle_.load(std::memory_order_acquire) == kLifecycleReady; }

uint32_t Registry::HashHeapId(uint32_t v) noexcept {
    v ^= v >> 16; v *= 0x7FEB352Du; v ^= v >> 15; v *= 0x846CA68Bu; return v ^ (v >> 16);
}

void Registry::PauseForTransition(uint32_t iter) noexcept {
    if (iter < 64u) YieldProcessor();
    else if (iter < 256u) SwitchToThread();
    else Sleep(1);
}

bool Registry::FindSlot(uint32_t heapId, uint32_t* outSlot) const noexcept {
    const uint32_t start = HashHeapId(heapId) & (kHeapRegistryCapacity - 1u);
    for (uint32_t probe = 0; probe < kHeapRegistryCapacity; ++probe) {
        const uint32_t slot = (start + probe) & (kHeapRegistryCapacity - 1u);
        const Entry& entry = entries_[slot];
        uint32_t wait = 0;
        HeapState st = static_cast<HeapState>(entry.state.load(std::memory_order_acquire));
        while (st == HeapState::Initializing) {
            PauseForTransition(wait++);
            st = static_cast<HeapState>(entry.state.load(std::memory_order_acquire));
        }
        if (st == HeapState::Empty) return false;
        if (entry.heapId == heapId) { *outSlot = slot; return true; }
    }
    return false;
}

Registry::InsertResult Registry::InsertOrReactivate(uint32_t heapId, HeapKind kind, HeapState desiredState,
                                                    const char* name, uint32_t sourceLine, bool allowReactivate,
                                                    uint32_t* outSlot, bool* outCreated) noexcept {
    const uint32_t start = HashHeapId(heapId) & (kHeapRegistryCapacity - 1u);
    uint64_t probes = 0;
    for (uint32_t probe = 0; probe < kHeapRegistryCapacity; ++probe) {
        const uint32_t slot = (start + probe) & (kHeapRegistryCapacity - 1u);
        Entry& e = entries_[slot];
        uint32_t wait = 0;
        HeapState st = static_cast<HeapState>(e.state.load(std::memory_order_acquire));
        while (st == HeapState::Initializing) {
            PauseForTransition(wait++);
            st = static_cast<HeapState>(e.state.load(std::memory_order_acquire));
        }

        if (st == HeapState::Empty) {
            uint32_t exp = static_cast<uint32_t>(HeapState::Empty);
            if (!e.state.compare_exchange_strong(exp, static_cast<uint32_t>(HeapState::Initializing),
                                                 std::memory_order_acq_rel, std::memory_order_acquire)) { --probe; continue; }
            e.heapId = heapId; e.kind = kind; e.sourceLine = sourceLine;
            CopyTruncatedName(e.name, &e.nameFlags, name);
            e.operationReferences.store(0, std::memory_order_relaxed);
            e.ResetCounters();
            e.generation.store(1, std::memory_order_relaxed);
            e.state.store(static_cast<uint32_t>(desiredState), std::memory_order_release);
            occupiedSlots_.fetch_add(1, std::memory_order_acq_rel);
            insertionCollisionProbes_.fetch_add(probes, std::memory_order_relaxed);
            *outSlot = slot; *outCreated = true;
            return InsertResult::Created;
        }
        if (e.heapId != heapId) { ++probes; continue; }

        *outSlot = slot; *outCreated = false;
        if (e.kind != kind) return InsertResult::KindConflict;
        if (st == HeapState::Active) return InsertResult::ExistingActive;
        if (st == HeapState::Native) return InsertResult::ExistingNative;
        if (st == HeapState::Destroying) return InsertResult::ExistingDestroying;
        if (st != HeapState::Tombstone || !allowReactivate) return InsertResult::ExistingTombstone;

        uint32_t exp = static_cast<uint32_t>(HeapState::Tombstone);
        if (!e.state.compare_exchange_strong(exp, static_cast<uint32_t>(HeapState::Initializing),
                                             std::memory_order_acq_rel, std::memory_order_acquire)) { --probe; continue; }
        e.ResetCounters();
        e.generation.store(NextGeneration(e.generation.load(std::memory_order_relaxed)), std::memory_order_relaxed);
        e.state.store(static_cast<uint32_t>(desiredState), std::memory_order_release);
        insertionCollisionProbes_.fetch_add(probes, std::memory_order_relaxed);
        *outCreated = true;
        return InsertResult::Created;
    }
    insertionCollisionProbes_.fetch_add(probes, std::memory_order_relaxed);
    capacityFailures_.fetch_add(1, std::memory_order_relaxed);
    return InsertResult::CapacityExhausted;
}

AccessResult Registry::AcquireSlot(uint32_t slot, uint32_t heapId, OperationGuard* outGuard, bool pinGen) noexcept {
    Entry& e = entries_[slot];
    const HeapKind expectedKind = IsMainHeapId(heapId) ? HeapKind::Main : HeapKind::Explicit;
    for (;;) {
        const HeapState st = static_cast<HeapState>(e.state.load(std::memory_order_acquire));
        if (st == HeapState::Empty || st == HeapState::Initializing) return AccessResult::NotFound;
        if (e.heapId != heapId || e.kind != expectedKind) return AccessResult::NotFound;
        if (st == HeapState::Destroying) return AccessResult::Destroying;
        if (st == HeapState::Tombstone) return AccessResult::Tombstone;
        if (st != HeapState::Active && st != HeapState::Native) return AccessResult::NotFound;

        const uint32_t gen = e.generation.load(std::memory_order_acquire);
        if (pinGen && !TryIncrementReference(e.operationReferences)) { MarkDegraded(); return AccessResult::Destroying; }

        const HeapState vSt = static_cast<HeapState>(e.state.load(std::memory_order_acquire));
        const uint32_t vGen = e.generation.load(std::memory_order_acquire);
        if (vSt == st && vGen == gen && e.heapId == heapId) {
            outGuard->owner_ = this; outGuard->slot_ = slot; outGuard->heapId_ = heapId;
            outGuard->generation_ = gen; outGuard->kind_ = e.kind;
            outGuard->acquiredState_ = st; outGuard->referenceHeld_ = pinGen;
            return st == HeapState::Active ? AccessResult::Managed : AccessResult::Native;
        }
        if (pinGen && !TryDecrementReference(e.operationReferences)) MarkDegraded();
        if (e.heapId != heapId || e.kind != expectedKind) return AccessResult::NotFound;
        if (vSt == HeapState::Active || vSt == HeapState::Native) continue;
        return vSt == HeapState::Tombstone ? AccessResult::Tombstone : AccessResult::Destroying;
    }
}

AccessResult Registry::Acquire(uint32_t heapId, OperationGuard* outGuard, bool pinGen) noexcept {
    if (!outGuard) return AccessResult::InvalidArgument;
    outGuard->Reset();
    if (heapId == kInvalidHeapId) return AccessResult::InvalidArgument;
    if (!IsInitialized()) return AccessResult::NotInitialized;
    uint32_t slot = 0;
    return FindSlot(heapId, &slot) ? AcquireSlot(slot, heapId, outGuard, pinGen) : AccessResult::NotFound;
}

AccessResult Registry::AcquireOrCreateMain(uint32_t heapId, const char* name, uint32_t sourceLine,
                                           OperationGuard* outGuard, bool* outCreated, bool pinGen) noexcept {
    if (outCreated) *outCreated = false;
    if (!outGuard) return AccessResult::InvalidArgument;
    outGuard->Reset();
    if (!IsMainHeapId(heapId)) return AccessResult::InvalidArgument;
    if (!IsInitialized()) return AccessResult::NotInitialized;

    uint32_t slot = 0;
    bool created = false;
    const InsertResult ins = InsertOrReactivate(heapId, HeapKind::Main, HeapState::Active, name, sourceLine, true, &slot, &created);
    if (outCreated) *outCreated = created;
    switch (ins) {
    case InsertResult::Created:
    case InsertResult::ExistingActive:
    case InsertResult::ExistingNative: return AcquireSlot(slot, heapId, outGuard, pinGen);
    case InsertResult::ExistingDestroying: return AccessResult::Destroying;
    case InsertResult::ExistingTombstone: return AccessResult::Tombstone;
    case InsertResult::CapacityExhausted: return AccessResult::CapacityExhausted;
    default: return AccessResult::NotFound;
    }
}

CreateResult Registry::RegisterManaged(uint32_t heapId, HeapKind kind, const char* name, uint32_t sourceLine) noexcept {
    if (heapId == 0 || heapId == kInvalidHeapId) return CreateResult::InvalidArgument;
    if (!IsInitialized()) return CreateResult::NotInitialized;
    uint32_t slot = 0; bool created = false;
    static constexpr CreateResult kMap[] = {
        CreateResult::CreatedManaged, CreateResult::AlreadyManaged, CreateResult::AlreadyNative,
        CreateResult::Destroying, CreateResult::Tombstone, CreateResult::CapacityExhausted, CreateResult::IdConflict
    };
    const size_t idx = static_cast<size_t>(InsertOrReactivate(heapId, kind, HeapState::Active, name, sourceLine, true, &slot, &created));
    return idx < _countof(kMap) ? kMap[idx] : CreateResult::IdConflict;
}

DestroyResult Registry::BeginDestroy(uint32_t heapId, DestroyToken* outToken) noexcept {
    if (!outToken || heapId == kInvalidHeapId) return DestroyResult::InvalidArgument;
    std::memset(outToken, 0, sizeof(*outToken));
    outToken->heapId = kInvalidHeapId;
    if (!IsInitialized()) return DestroyResult::NotInitialized;
    uint32_t slot = 0;
    if (!FindSlot(heapId, &slot)) return DestroyResult::NotFound;

    Entry& e = entries_[slot];
    for (;;) {
        const HeapState st = static_cast<HeapState>(e.state.load(std::memory_order_acquire));
        if (st == HeapState::Destroying || st == HeapState::Initializing) return DestroyResult::AlreadyDestroying;
        if (st == HeapState::Tombstone) return DestroyResult::Tombstone;
        if (st != HeapState::Active && st != HeapState::Native) return DestroyResult::NotFound;
        uint32_t exp = static_cast<uint32_t>(st);
        if (!e.state.compare_exchange_weak(exp, static_cast<uint32_t>(HeapState::Destroying),
                                           std::memory_order_acq_rel, std::memory_order_acquire)) continue;

        const uint32_t dGen = NextGeneration(e.generation.load(std::memory_order_relaxed));
        e.generation.store(dGen, std::memory_order_release);
        uint32_t wait = 0;
        while (e.operationReferences.load(std::memory_order_acquire) != 0) {
            if (wait >= 5000u) { e.state.store(static_cast<uint32_t>(st), std::memory_order_release); return DestroyResult::AlreadyDestroying; }
            PauseForTransition(wait++);
        }
        *outToken = {heapId, slot, dGen, st, 1u};
        return st == HeapState::Active ? DestroyResult::BegunManaged : DestroyResult::BegunNative;
    }
}

bool Registry::ValidateDestroyToken(const DestroyToken& tok, Entry** outEntry) noexcept {
    if (!IsInitialized() || tok.valid == 0 || tok.heapId == kInvalidHeapId || tok.slot >= kHeapRegistryCapacity) return false;
    Entry& e = entries_[tok.slot];
    if (e.heapId != tok.heapId || e.state.load(std::memory_order_acquire) != static_cast<uint32_t>(HeapState::Destroying) ||
        e.generation.load(std::memory_order_acquire) != tok.generation) return false;
    *outEntry = &e;
    return true;
}

DestroyResult Registry::FinishDestroy(DestroyToken* token, FinishMode mode) noexcept {
    if (!token) return DestroyResult::InvalidArgument;
    if (!IsInitialized()) return DestroyResult::NotInitialized;
    Entry* e = nullptr;
    if (!ValidateDestroyToken(*token, &e)) return DestroyResult::StaleToken;
    if (e->operationReferences.load(std::memory_order_acquire) != 0) return DestroyResult::AlreadyDestroying;

    const uint64_t liveReq = e->liveRequestedBytes.load(std::memory_order_acquire);
    const uint64_t liveUse = e->liveUsableBytes.load(std::memory_order_acquire);
    auto clearTok = [&]() { std::memset(token, 0, sizeof(*token)); token->heapId = kInvalidHeapId; };
    if (mode == FinishMode::RequireEmpty && (liveReq != 0 || liveUse != 0)) {
        e->state.store(static_cast<uint32_t>(token->previousState), std::memory_order_release);
        clearTok();
        return DestroyResult::LiveAllocationsRemain;
    }
    if (mode == FinishMode::DiscardLiveStatistics) {
        e->liveRequestedBytes.store(0, std::memory_order_relaxed);
        e->liveUsableBytes.store(0, std::memory_order_relaxed);
        if (token->previousState == HeapState::Active && (liveReq != 0 || liveUse != 0)) MarkDegraded();
    }
    e->state.store(static_cast<uint32_t>(HeapState::Tombstone), std::memory_order_release);
    clearTok();
    return DestroyResult::Finished;
}

SnapshotCopyResult Registry::CopySnapshots(HeapSnapshot* output, uint32_t outCap, uint32_t stateMask) const noexcept {
    SnapshotCopyResult r{};
    if ((output == nullptr && outCap != 0) || !IsInitialized()) { r.invalidArgument = 1; return r; }
    for (uint32_t i = 0; i < kHeapRegistryCapacity; ++i) {
        const Entry& e = entries_[i];
        HeapSnapshot s{};
        bool captured = false;
        for (uint32_t attempt = 0; attempt < 4u && !captured; ++attempt) {
            const HeapState bSt = static_cast<HeapState>(e.state.load(std::memory_order_acquire));
            if (bSt == HeapState::Empty || bSt == HeapState::Initializing) break;
            const uint32_t sv = static_cast<uint32_t>(bSt);
            if (sv >= 32u || (stateMask & (1u << sv)) == 0u) break;
            const uint32_t bGen = e.generation.load(std::memory_order_acquire);
            s.heapId = e.heapId; s.state = bSt; s.kind = e.kind; s.sourceLine = e.sourceLine; s.generation = bGen;
            s.operationReferences = e.operationReferences.load(std::memory_order_relaxed);
            s.liveRequestedBytes = e.liveRequestedBytes.load(std::memory_order_relaxed);
            s.liveUsableBytes = e.liveUsableBytes.load(std::memory_order_relaxed);
            s.peakRequestedBytes = e.peakRequestedBytes.load(std::memory_order_relaxed);
            s.peakUsableBytes = e.peakUsableBytes.load(std::memory_order_relaxed);
            s.allocationCount = e.allocationCount.load(std::memory_order_relaxed);
            s.freeCount = e.freeCount.load(std::memory_order_relaxed);
            s.reallocationCount = e.reallocationCount.load(std::memory_order_relaxed);
            std::memcpy(s.name, e.name, sizeof(s.name));
            s.flags = (e.nameFlags & kNameTruncated) != 0 ? HeapSnapshotFlagNameTruncated : HeapSnapshotFlagNone;
            captured = bGen == e.generation.load(std::memory_order_acquire) &&
                       bSt == static_cast<HeapState>(e.state.load(std::memory_order_acquire));
        }
        if (!captured) continue;
        if (s.peakRequestedBytes < s.liveRequestedBytes) s.peakRequestedBytes = s.liveRequestedBytes;
        if (s.peakUsableBytes < s.liveUsableBytes) s.peakUsableBytes = s.liveUsableBytes;
        ++r.available;
        if (r.written < outCap) output[r.written++] = s;
    }
    r.truncated = r.available > r.written ? 1u : 0u;
    return r;
}

RegistryStats Registry::GetStats() const noexcept {
    RegistryStats st{};
    st.capacity = kHeapRegistryCapacity;
    st.occupiedSlots = occupiedSlots_.load(std::memory_order_relaxed);
    st.insertionCollisionProbes = insertionCollisionProbes_.load(std::memory_order_relaxed);
    st.capacityFailures = capacityFailures_.load(std::memory_order_relaxed);
    st.degradedEvents = degradedEvents_.load(std::memory_order_relaxed);
    if (!IsInitialized()) return st;
    uint32_t* const counters[] = {
        nullptr, &st.activeHeaps, &st.destroyingHeaps, &st.tombstoneHeaps, &st.nativeHeaps, &st.initializingHeaps
    };
    for (uint32_t i = 0; i < kHeapRegistryCapacity; ++i) {
        const uint32_t s = entries_[i].state.load(std::memory_order_acquire);
        if (s > 0u && s < ARRAYSIZE(counters)) ++(*counters[s]);
    }
    return st;
}

void Registry::MarkDegraded(uint64_t count) noexcept { degradedEvents_.fetch_add(count, std::memory_order_relaxed); }

void Registry::ReleaseOperation(uint32_t slot) noexcept {
    if (!TryDecrementReference(entries_[slot].operationReferences)) MarkDegraded();
}

void Registry::RecordAllocation(uint32_t slot, uint64_t req, uint64_t use) noexcept {
    Entry& e = entries_[slot];
    e.liveRequestedBytes.fetch_add(static_cast<uint32_t>(req), std::memory_order_relaxed);
    e.liveUsableBytes.fetch_add(static_cast<uint32_t>(use), std::memory_order_relaxed);
    e.allocationCount.fetch_add(1, std::memory_order_relaxed);
}

void Registry::RecordFree(uint32_t slot, uint64_t req, uint64_t use) noexcept {
    Entry& e = entries_[slot];
    const bool ok = e.ConsumeOldUsage(req, use);
    e.freeCount.fetch_add(1, std::memory_order_relaxed);
    if (!ok) MarkDegraded();
}

void Registry::RecordReallocation(uint32_t slot, uint64_t oReq, uint64_t oUse, uint64_t nReq, uint64_t nUse) noexcept {
    Entry& e = entries_[slot];
    const bool ok = e.ConsumeOldUsage(oReq, oUse);
    e.liveRequestedBytes.fetch_add(static_cast<uint32_t>(nReq), std::memory_order_relaxed);
    e.liveUsableBytes.fetch_add(static_cast<uint32_t>(nUse), std::memory_order_relaxed);
    e.reallocationCount.fetch_add(1, std::memory_order_relaxed);
    if (!ok) MarkDegraded();
}

} // namespace StormHeapRegistry

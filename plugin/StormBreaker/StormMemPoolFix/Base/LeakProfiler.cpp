#include "pch.h"

#include "DiagnosticOutput.h"
#include "LeakProfiler.h"
#include "Storm/StormInternalUtils.h"

#include <TlHelp32.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

namespace StormBreaker {
namespace LeakProfiler {

namespace Detail { alignas(64) std::atomic<Mode> g_mode{Mode::Off}; }

namespace {

constexpr std::uint16_t kRecordHeaderSize = 24;
constexpr std::uint16_t kFileVersion = kBinaryStreamVersion;
constexpr std::size_t kFileHeaderSize = 32;
constexpr std::size_t kMaxRecordSize = 2048;
constexpr DWORD kConsumerPollMilliseconds = 10;
constexpr ULONGLONG kCheckpointMilliseconds = 1000;

constexpr std::uint16_t kFlagNativeSampled = 0x0001;
constexpr std::uint16_t kReallocOldFreed = 0x0001;
constexpr std::uint16_t kReallocNewAllocated = 0x0002;
constexpr std::uint16_t kReallocInPlace = 0x0004;
constexpr std::uint16_t kReallocOldTracked = 0x0008;
constexpr std::uint16_t kReallocNewTracked = 0x0010;
constexpr std::uint16_t kReallocOldSampled = 0x0020;
constexpr std::uint16_t kReallocNewSampled = 0x0040;
constexpr std::uint16_t kReallocNewDomainManaged = 0x0080;
constexpr std::uint16_t kCheckpointPayloadVersion = 2;

using DiagnosticOutput::AtomicSnapshotStore;
using DiagnosticOutput::DecodeTakeoverSnapshot;
using DiagnosticOutput::EncodeTakeoverSnapshot;
using DiagnosticOutput::kTakeoverFieldCount;
using StormInternalUtils::ScopedSrwExclusive;
using StormInternalUtils::ScopedSrwShared;

struct ProfileEvent {
    EventType type = EventType::Alloc;
    AllocationDomain domain = AllocationDomain::Native;
    AllocationDomain secondDomain = AllocationDomain::Native;
    std::uint8_t stackDepth = 0;
    std::uint16_t flags = 0;
    std::uint32_t threadId = 0;
    std::uint64_t timestampQpc = 0;
    std::uint64_t pointer = 0;
    std::uint64_t secondPointer = 0;
    std::uint64_t size = 0;
    std::uint64_t secondSize = 0;
    std::uint64_t epoch = 0;
    std::uint32_t reason = 0;
    EventMetadata metadata{};
    EventMetadata secondMetadata{};
    std::uint64_t stack[kMaxStackDepth]{};
};

struct alignas(64) RingSlot {
    RingSlot() noexcept : sequence(0), event{} {}
    std::atomic<std::uint64_t> sequence;
    ProfileEvent event;
};

class BoundedMpscRing {
public:
    explicit BoundedMpscRing(RingSlot* slots) noexcept : slots_(slots), enqueuePosition_(0), dequeuePosition_(0) {}

    void Reset() noexcept {
        enqueuePosition_.store(0, std::memory_order_relaxed);
        dequeuePosition_.store(0, std::memory_order_relaxed);
        for (std::uint64_t i = 0; i < kRingCapacity; ++i) slots_[i].sequence.store(i, std::memory_order_relaxed);
    }

    bool TryPush(const ProfileEvent& event) noexcept {
        std::uint64_t pos = enqueuePosition_.load(std::memory_order_relaxed);
        for (;;) {
            RingSlot& slot = slots_[pos & (kRingCapacity - 1)];
            const std::int64_t diff = static_cast<std::int64_t>(slot.sequence.load(std::memory_order_acquire) - pos);
            if (diff == 0) {
                if (enqueuePosition_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed, std::memory_order_relaxed)) {
                    slot.event = event;
                    slot.sequence.store(pos + 1, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) return false;
            else pos = enqueuePosition_.load(std::memory_order_relaxed);
        }
    }

    bool TryPop(ProfileEvent& event) noexcept {
        const std::uint64_t pos = dequeuePosition_.load(std::memory_order_relaxed);
        RingSlot& slot = slots_[pos & (kRingCapacity - 1)];
        if (static_cast<std::int64_t>(slot.sequence.load(std::memory_order_acquire) - (pos + 1)) != 0) return false;
        event = slot.event;
        dequeuePosition_.store(pos + 1, std::memory_order_relaxed);
        slot.sequence.store(pos + kRingCapacity, std::memory_order_release);
        return true;
    }

    std::uint32_t Depth() const noexcept {
        const std::uint64_t enq = enqueuePosition_.load(std::memory_order_acquire);
        const std::uint64_t deq = dequeuePosition_.load(std::memory_order_acquire);
        if (enq < deq) return 0;
        const std::uint64_t d = enq - deq;
        return static_cast<std::uint32_t>(d > kRingCapacity ? kRingCapacity : d);
    }

    void DestroySlots() noexcept {
        for (std::size_t i = 0; i < kRingCapacity; ++i) slots_[i].~RingSlot();
    }

private:
    static_assert((kRingCapacity & (kRingCapacity - 1)) == 0, "ring capacity must be a power of two");
    RingSlot* slots_ = nullptr;
    alignas(64) std::atomic<std::uint64_t> enqueuePosition_;
    alignas(64) std::atomic<std::uint64_t> dequeuePosition_;
};

struct TrackingDecision { bool tracked; bool sampled; };

BoundedMpscRing* g_ring = nullptr;
using Detail::g_mode;
std::atomic<bool> g_accepting{false};
std::atomic<bool> g_started{false};
std::atomic<bool> g_writerRunning{false};
std::atomic<bool> g_incomplete{false};
std::atomic<std::uint32_t> g_activeProducers{0};
std::atomic<std::uint64_t> g_eventsEnqueued{0};
std::atomic<std::uint64_t> g_eventsWritten{0};
std::atomic<std::uint64_t> g_dropped{0};
std::atomic<std::uint64_t> g_recursionSkips{0};
std::atomic<std::uint64_t> g_writeErrors{0};
std::atomic<std::uint64_t> g_recordSequence{0};
std::atomic<std::uint64_t> g_managedEvents{0};
std::atomic<std::uint64_t> g_nativeEvents{0};
std::atomic<std::uint64_t> g_fallbackEvents{0};
std::atomic<std::uint64_t> g_degradedEvents{0};
AtomicSnapshotStore<kTakeoverFieldCount> g_takeover;
thread_local std::uint32_t g_recursionDepth = 0;
DiagnosticOutput::WriterLifecycle g_writer;

bool EnsureRing() noexcept {
    if (g_ring) return true;
    constexpr std::size_t kAlign = alignof(RingSlot);
    const std::size_t off = (sizeof(BoundedMpscRing) + kAlign - 1) & ~(kAlign - 1);
    void* mem = VirtualAlloc(nullptr, off + sizeof(RingSlot) * kRingCapacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!mem) return false;
    auto* slots = reinterpret_cast<RingSlot*>(static_cast<std::uint8_t*>(mem) + off);
    for (std::size_t i = 0; i < kRingCapacity; ++i) new (&slots[i]) RingSlot();
    g_ring = new (mem) BoundedMpscRing(slots);
    return true;
}

void ReleaseRing() noexcept {
    BoundedMpscRing* ring = g_ring;
    if (!ring) return;
    g_ring = nullptr;
    ring->DestroySlots();
    ring->~BoundedMpscRing();
    VirtualFree(ring, 0, MEM_RELEASE);
}

void CleanupWriterResourcesLocked(bool clearPath) noexcept {
    g_writer.CloseFileAndEvent(clearPath);
    ReleaseRing();
}

struct ScopedRecursionGuard {
    ScopedRecursionGuard() noexcept { ++g_recursionDepth; }
    ~ScopedRecursionGuard() noexcept { --g_recursionDepth; }
};

struct ScopedProducer {
    bool active_ = false;
    ScopedProducer() noexcept {
        g_activeProducers.fetch_add(1, std::memory_order_acq_rel);
        active_ = g_accepting.load(std::memory_order_acquire);
    }
    ~ScopedProducer() noexcept { g_activeProducers.fetch_sub(1, std::memory_order_release); }
    bool IsActive() const noexcept { return active_; }
};

void ResetCounters() noexcept {
    g_eventsEnqueued.store(0, std::memory_order_relaxed);
    g_eventsWritten.store(0, std::memory_order_relaxed);
    g_dropped.store(0, std::memory_order_relaxed);
    g_recursionSkips.store(0, std::memory_order_relaxed);
    g_writeErrors.store(0, std::memory_order_relaxed);
    g_recordSequence.store(0, std::memory_order_relaxed);
    g_managedEvents.store(0, std::memory_order_relaxed);
    g_nativeEvents.store(0, std::memory_order_relaxed);
    g_fallbackEvents.store(0, std::memory_order_relaxed);
    g_degradedEvents.store(0, std::memory_order_relaxed);
    g_activeProducers.store(0, std::memory_order_relaxed);
    g_incomplete.store(false, std::memory_order_relaxed);
}

std::uint64_t PointerHash(const void* ptr) noexcept {
    std::uint64_t v = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ptr));
    v ^= v >> 33; v *= 0xff51afd7ed558ccdULL;
    v ^= v >> 33; v *= 0xc4ceb9fe1a85ec53ULL;
    return v ^ (v >> 33);
}

TrackingDecision DecideTracking(Mode mode, AllocationDomain domain, const void* ptr, std::uint64_t size) noexcept {
    if (mode == Mode::Off || !ptr) return {false, false};
    if (mode == Mode::Full || domain == AllocationDomain::Managed || size > kNativeSmallBlockLimit) return {true, false};
    const bool sel = (PointerHash(ptr) & (kNativeSmallSampleRate - 1u)) == 0;
    return {sel, sel};
}

std::uint64_t QueryQpc() noexcept {
    LARGE_INTEGER v{};
    QueryPerformanceCounter(&v);
    return static_cast<std::uint64_t>(v.QuadPart);
}

std::uint8_t CaptureFrames(std::uint64_t* frames) noexcept {
    void* cap[kMaxStackDepth]{};
    const USHORT n = CaptureStackBackTrace(3, static_cast<DWORD>(kMaxStackDepth), cap, nullptr);
    for (USHORT i = 0; i < n; ++i) frames[i] = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(cap[i]));
    return static_cast<std::uint8_t>(n);
}

ProfileEvent MakeEvent(EventType type, AllocationDomain domain, const EventMetadata& meta, bool withStack) noexcept {
    ProfileEvent ev{};
    ev.type = type; ev.domain = domain; ev.metadata = meta;
    ev.threadId = GetCurrentThreadId();
    ev.timestampQpc = QueryQpc();
    if (withStack) ev.stackDepth = CaptureFrames(ev.stack);
    return ev;
}

void QueueEvent(const ProfileEvent& ev) noexcept {
    BoundedMpscRing* ring = g_ring;
    if (!ring || !ring->TryPush(ev)) {
        g_dropped.fetch_add(1, std::memory_order_relaxed);
        g_incomplete.store(true, std::memory_order_release);
        return;
    }
    g_eventsEnqueued.fetch_add(1, std::memory_order_relaxed);
    if (ev.type != EventType::Alloc && ev.type != EventType::Free &&
        ev.type != EventType::ReallocOutcome && ev.type != EventType::StormApi) return;
    const bool isRealloc = ev.type == EventType::ReallocOutcome;
    if (ev.domain == AllocationDomain::Managed || (isRealloc && ev.secondDomain == AllocationDomain::Managed))
        g_managedEvents.fetch_add(1, std::memory_order_relaxed);
    if (ev.domain == AllocationDomain::Native || (isRealloc && ev.secondDomain == AllocationDomain::Native))
        g_nativeEvents.fetch_add(1, std::memory_order_relaxed);
    if (IsFallback(ev.metadata.disposition) || (isRealloc && IsFallback(ev.secondMetadata.disposition)))
        g_fallbackEvents.fetch_add(1, std::memory_order_relaxed);
    if (IsDegraded(ev.metadata.disposition) || ev.metadata.reason != DegradedReason::None ||
        (isRealloc && (IsDegraded(ev.secondMetadata.disposition) || ev.secondMetadata.reason != DegradedReason::None)))
        g_degradedEvents.fetch_add(1, std::memory_order_relaxed);
}

template <typename BuildFn>
void SubmitEventGuarded(BuildFn&& build) noexcept {
    if (g_recursionDepth != 0) { g_recursionSkips.fetch_add(1, std::memory_order_relaxed); return; }
    ScopedProducer producer;
    if (!producer.IsActive()) return;
    ScopedRecursionGuard guard;
    QueueEvent(build());
}

template <typename T>
void PutLe(std::uint8_t* buf, std::size_t& off, T val) noexcept {
    for (std::size_t b = 0; b < sizeof(T); ++b) buf[off++] = static_cast<std::uint8_t>(val >> (b * 8));
}

void PutEventMetadata(std::uint8_t* buf, std::size_t& off, const EventMetadata& m) noexcept {
    PutLe<std::uint32_t>(buf, off, m.heapId);
    PutLe<std::uint32_t>(buf, off, m.stormFlags);
    PutLe<std::uint16_t>(buf, off, m.exportedOrdinal);
    buf[off++] = static_cast<std::uint8_t>(m.route);
    buf[off++] = static_cast<std::uint8_t>(m.reason);
    buf[off++] = static_cast<std::uint8_t>(m.disposition);
    buf[off++] = 0;
    PutLe<std::uint16_t>(buf, off, 0);
}

std::uint32_t Crc32(const std::uint8_t* data, std::size_t len) noexcept {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320u & static_cast<std::uint32_t>(-static_cast<std::int32_t>(crc & 1u)));
        }
    }
    return ~crc;
}

bool WriteAll(const void* data, std::size_t len) noexcept {
    return DiagnosticOutput::WriteAllToHandle(g_writer.file, data, len);
}

bool WriteFileHeader(Mode mode) noexcept {
    std::uint8_t h[kFileHeaderSize]{};
    std::size_t o = 4;
    std::memcpy(h, "SBLP", 4);
    PutLe<std::uint16_t>(h, o, kFileVersion);
    PutLe<std::uint16_t>(h, o, static_cast<std::uint16_t>(kFileHeaderSize));
    h[o++] = 1; h[o++] = static_cast<std::uint8_t>(sizeof(void*)); h[o++] = static_cast<std::uint8_t>(mode); h[o++] = 0;
    PutLe<std::uint32_t>(h, o, GetCurrentProcessId());
    PutLe<std::uint64_t>(h, o, DiagnosticOutput::UnixTime100ns() * 100ULL);
    LARGE_INTEGER freq{}; QueryPerformanceFrequency(&freq);
    PutLe<std::uint64_t>(h, o, static_cast<std::uint64_t>(freq.QuadPart));
    return o == kFileHeaderSize && WriteAll(h, sizeof(h));
}

bool WriteRecord(EventType type, const std::uint8_t* payload, std::size_t payloadLen) noexcept {
    if (payloadLen + kRecordHeaderSize + sizeof(std::uint32_t) > kMaxRecordSize) return false;
    std::uint8_t rec[kMaxRecordSize]{};
    std::size_t o = 4;
    std::memcpy(rec, "SBLR", 4);
    const std::uint32_t totalLen = static_cast<std::uint32_t>(kRecordHeaderSize + payloadLen + sizeof(std::uint32_t));
    PutLe<std::uint32_t>(rec, o, totalLen);
    PutLe<std::uint16_t>(rec, o, static_cast<std::uint16_t>(type));
    PutLe<std::uint16_t>(rec, o, kRecordHeaderSize);
    PutLe<std::uint64_t>(rec, o, g_recordSequence.fetch_add(1, std::memory_order_relaxed) + 1);
    PutLe<std::uint32_t>(rec, o, static_cast<std::uint32_t>(payloadLen));
    std::memcpy(rec + o, payload, payloadLen);
    o += payloadLen;
    PutLe<std::uint32_t>(rec, o, Crc32(rec, o));
    return o == totalLen && WriteAll(rec, o);
}

bool WriteModuleSnapshot() noexcept {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W mod{}; mod.dwSize = sizeof(mod);
    bool ok = Module32FirstW(snap, &mod) != FALSE;
    while (ok) {
        char path[1100]{};
        const int enc = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, mod.szExePath, -1, path, static_cast<int>(sizeof(path)), nullptr, nullptr);
        if (enc <= 1) { CloseHandle(snap); return false; }
        const std::size_t pathLen = static_cast<std::size_t>(enc - 1);
        std::uint8_t payload[sizeof(std::uint64_t) * 2 + sizeof(std::uint16_t) + sizeof(path)]{};
        std::size_t o = 0;
        PutLe<std::uint64_t>(payload, o, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mod.modBaseAddr)));
        PutLe<std::uint64_t>(payload, o, static_cast<std::uint64_t>(mod.modBaseSize));
        PutLe<std::uint16_t>(payload, o, static_cast<std::uint16_t>(pathLen));
        std::memcpy(payload + o, path, pathLen);
        o += pathLen;
        if (!WriteRecord(EventType::ModuleSnapshot, payload, o)) { CloseHandle(snap); return false; }
        ok = Module32NextW(snap, &mod) != FALSE;
    }
    const DWORD err = GetLastError();
    CloseHandle(snap);
    return err == ERROR_NO_MORE_FILES;
}

bool WriteProfileEvent(const ProfileEvent& ev) noexcept {
    std::uint8_t p[256]{};
    std::size_t o = 0;
    if (ev.type == EventType::EpochMarker) {
        PutLe<std::uint64_t>(p, o, ev.timestampQpc); PutLe<std::uint64_t>(p, o, ev.epoch);
        PutLe<std::uint32_t>(p, o, ev.reason); PutLe<std::uint32_t>(p, o, ev.threadId);
        return WriteRecord(ev.type, p, o);
    }
    PutLe<std::uint64_t>(p, o, ev.timestampQpc);
    PutLe<std::uint32_t>(p, o, ev.threadId);
    p[o++] = static_cast<std::uint8_t>(ev.domain);
    p[o++] = ev.stackDepth;
    PutLe<std::uint16_t>(p, o, ev.flags);
    PutEventMetadata(p, o, ev.metadata);
    if (ev.type == EventType::ReallocOutcome) {
        PutLe<std::uint64_t>(p, o, ev.pointer); PutLe<std::uint64_t>(p, o, ev.secondPointer);
        PutLe<std::uint64_t>(p, o, ev.size); PutLe<std::uint64_t>(p, o, ev.secondSize);
        p[o++] = static_cast<std::uint8_t>(ev.secondDomain); p[o++] = 0; PutLe<std::uint16_t>(p, o, 0);
        PutEventMetadata(p, o, ev.secondMetadata);
    } else if (ev.type == EventType::StormApi) {
        PutLe<std::uint64_t>(p, o, ev.pointer); PutLe<std::uint64_t>(p, o, ev.secondPointer);
    } else {
        PutLe<std::uint64_t>(p, o, ev.pointer); PutLe<std::uint64_t>(p, o, ev.size);
    }
    for (std::uint8_t i = 0; i < ev.stackDepth; ++i) PutLe<std::uint64_t>(p, o, ev.stack[i]);
    return WriteRecord(ev.type, p, o);
}

bool WriteCheckpoint() noexcept {
    std::uint8_t p[512]{};
    std::size_t o = 0;
    PutLe<std::uint64_t>(p, o, QueryQpc());
    PutLe<std::uint64_t>(p, o, g_eventsEnqueued.load(std::memory_order_acquire));
    PutLe<std::uint64_t>(p, o, g_eventsWritten.load(std::memory_order_acquire));
    PutLe<std::uint64_t>(p, o, g_dropped.load(std::memory_order_acquire));
    PutLe<std::uint32_t>(p, o, g_ring ? g_ring->Depth() : 0);
    p[o++] = g_incomplete.load(std::memory_order_acquire) ? 1u : 0u;
    p[o++] = g_writeErrors.load(std::memory_order_acquire) != 0 ? 1u : 0u;
    PutLe<std::uint16_t>(p, o, kCheckpointPayloadVersion);
    PutLe<std::uint64_t>(p, o, g_managedEvents.load(std::memory_order_acquire));
    PutLe<std::uint64_t>(p, o, g_nativeEvents.load(std::memory_order_acquire));
    PutLe<std::uint64_t>(p, o, g_fallbackEvents.load(std::memory_order_acquire));
    PutLe<std::uint64_t>(p, o, g_degradedEvents.load(std::memory_order_acquire));

    std::uint64_t vals[kTakeoverFieldCount]{};
    g_takeover.Read(vals);
    const TakeoverSnapshot tk = DecodeTakeoverSnapshot(vals);
    PutLe<std::uint64_t>(p, o, tk.managedApiCalls); PutLe<std::uint64_t>(p, o, tk.nativeApiCalls);
    PutLe<std::uint64_t>(p, o, tk.managedFallbackCalls); PutLe<std::uint64_t>(p, o, tk.nativeFallbackCalls);
    PutLe<std::uint64_t>(p, o, tk.degradedCalls); PutLe<std::uint64_t>(p, o, tk.registryInsertFailures);
    PutLe<std::uint32_t>(p, o, tk.registryCapacity); PutLe<std::uint32_t>(p, o, tk.registryActive);
    PutLe<std::uint32_t>(p, o, tk.registryDestroying); PutLe<std::uint32_t>(p, o, tk.registryTombstones);
    PutLe<std::uint32_t>(p, o, tk.registryNativeDelegated); PutLe<std::uint32_t>(p, o, tk.stormOptionFlags);
    PutLe<std::uint32_t>(p, o, tk.lastHeapId); PutLe<std::uint32_t>(p, o, tk.lastStormFlags);
    PutLe<std::uint16_t>(p, o, tk.lastExportedOrdinal);
    p[o++] = static_cast<std::uint8_t>(tk.lastRoute);
    p[o++] = static_cast<std::uint8_t>(tk.lastDegradedReason);
    p[o++] = static_cast<std::uint8_t>(kBackendRouteCount);
    p[o++] = 0; PutLe<std::uint16_t>(p, o, 0);
    for (std::size_t r = 0; r < kBackendRouteCount; ++r) {
        const auto& l = tk.routeLatency[r];
        PutLe<std::uint64_t>(p, o, l.sampleCount); PutLe<std::uint64_t>(p, o, l.totalNanoseconds);
        PutLe<std::uint64_t>(p, o, l.maxNanoseconds); PutLe<std::uint64_t>(p, o, l.p50Nanoseconds);
        PutLe<std::uint64_t>(p, o, l.p95Nanoseconds); PutLe<std::uint64_t>(p, o, l.p99Nanoseconds);
    }
    return WriteRecord(EventType::Checkpoint, p, o);
}

void NoteWriteError() noexcept {
    g_writeErrors.fetch_add(1, std::memory_order_relaxed);
    g_incomplete.store(true, std::memory_order_release);
}

void FlushCheckpoint() noexcept {
    if (!WriteCheckpoint()) NoteWriteError();
    if (!FlushFileBuffers(g_writer.file)) NoteWriteError();
}

DWORD WINAPI WriterThreadMain(void*) noexcept {
    g_writerRunning.store(true, std::memory_order_release);
    ULONGLONG nextCheckpoint = GetTickCount64() + kCheckpointMilliseconds;
    for (;;) {
        std::uint32_t drained = 0;
        ProfileEvent ev{};
        while (drained < 4096 && g_ring && g_ring->TryPop(ev)) {
            if (WriteProfileEvent(ev)) g_eventsWritten.fetch_add(1, std::memory_order_relaxed);
            else NoteWriteError();
            ++drained;
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= nextCheckpoint && (GetMode() != Mode::Off || drained > 0)) {
            FlushCheckpoint();
            nextCheckpoint = now + kCheckpointMilliseconds;
        }
        if (WaitForSingleObject(g_writer.stopEvent, 0) == WAIT_OBJECT_0 &&
            g_activeProducers.load(std::memory_order_acquire) == 0 && (!g_ring || g_ring->Depth() == 0)) {
            FlushCheckpoint();
            break;
        }
        if (drained == 0) {
            WaitForSingleObject(g_writer.stopEvent, GetMode() != Mode::Off ? kConsumerPollMilliseconds : 250);
        }
    }
    g_writerRunning.store(false, std::memory_order_release);
    return 0;
}

Mode ReadModeFromEnvironment() noexcept {
    char v[32]{};
    const DWORD len = GetEnvironmentVariableA("STORMBREAKER_PROFILER", v, static_cast<DWORD>(sizeof(v)));
    if (len == 0 || len >= sizeof(v)) return Mode::Off;
    if (_stricmp(v, "sampled") == 0) return Mode::Sampled;
    if (_stricmp(v, "full") == 0) return Mode::Full;
    return Mode::Off;
}

void RecordAllocOrFree(EventType type, void* ptr, std::uint64_t size, AllocationDomain domain, const EventMetadata& meta) noexcept {
    const TrackingDecision d = DecideTracking(GetMode(), domain, ptr, size);
    if (!d.tracked || !g_accepting.load(std::memory_order_acquire)) return;
    SubmitEventGuarded([&]() noexcept {
        ProfileEvent ev = MakeEvent(type, domain, meta, true);
        ev.pointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ptr));
        ev.size = size;
        if (d.sampled) ev.flags |= kFlagNativeSampled;
        return ev;
    });
}

} // namespace

const char* ModeName(Mode mode) noexcept {
    static constexpr const char* kNames[] = {"off", "sampled", "full"};
    const size_t idx = static_cast<size_t>(mode);
    return idx < ARRAYSIZE(kNames) ? kNames[idx] : "off";
}

bool Start(Mode mode, const wchar_t* artifactDirectory) noexcept {
    if (mode == Mode::Off) { g_mode.store(Mode::Off, std::memory_order_release); return true; }
    ScopedSrwExclusive guard(g_writer.lock);
    if (g_writer.stopping || g_writer.stopTimedOut) return false;
    if (g_started.load(std::memory_order_acquire)) {
        return g_accepting.load(std::memory_order_acquire) && g_mode.load(std::memory_order_acquire) == mode;
    }
    if (g_writer.thread != nullptr) return false;

    g_writer.outputPath[0] = L'\0';
    if (!DiagnosticOutput::BuildArtifactOutputPath(artifactDirectory, L"leak_profile", L".sblp", g_writer.outputPath, _countof(g_writer.outputPath))) return false;
    g_writer.file = CreateFileW(g_writer.outputPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (g_writer.file == INVALID_HANDLE_VALUE) return false;
    g_writer.stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_writer.stopEvent || !EnsureRing()) { CleanupWriterResourcesLocked(true); return false; }

    g_ring->Reset();
    ResetCounters();
    if (!WriteFileHeader(mode) || !WriteModuleSnapshot() || !FlushFileBuffers(g_writer.file)) {
        CleanupWriterResourcesLocked(true);
        return false;
    }
    g_mode.store(mode, std::memory_order_release);
    g_writerRunning.store(true, std::memory_order_release);
    g_writer.thread = CreateThread(nullptr, 0, WriterThreadMain, nullptr, 0, nullptr);
    if (!g_writer.thread) {
        g_writerRunning.store(false, std::memory_order_release);
        g_mode.store(Mode::Off, std::memory_order_release);
        CleanupWriterResourcesLocked(true);
        return false;
    }
    g_started.store(true, std::memory_order_release);
    g_accepting.store(true, std::memory_order_release);
    return true;
}

bool StartFromEnvironment(const wchar_t* artifactDirectory) noexcept { return Start(ReadModeFromEnvironment(), artifactDirectory); }

void RequestStop() noexcept {
    g_accepting.store(false, std::memory_order_release);
    g_mode.store(Mode::Off, std::memory_order_release);
    g_writer.RequestStop();
}

void Stop(std::uint32_t timeoutMilliseconds) noexcept {
    g_writer.Stop(timeoutMilliseconds, g_started,
                  []() noexcept {
                      g_accepting.store(false, std::memory_order_release);
                      g_mode.store(Mode::Off, std::memory_order_release);
                  },
                  CleanupWriterResourcesLocked);
}

bool Reconfigure(Mode mode) noexcept {
    {
        ScopedSrwExclusive guard(g_writer.lock);
        if (g_writer.stopping || g_writer.stopTimedOut) return false;
        if (g_started.load(std::memory_order_acquire)) {
            if (!g_accepting.load(std::memory_order_acquire)) return false;
            g_mode.store(mode, std::memory_order_release);
            return true;
        }
    }
    return Start(mode);
}

Mode GetMode() noexcept { return g_mode.load(std::memory_order_acquire); }
bool IsEnabled() noexcept { return GetMode() != Mode::Off; }

void RecordAlloc(void* p, std::uint64_t sz, AllocationDomain d) noexcept {
    if (GetMode() != Mode::Off) RecordAllocOrFree(EventType::Alloc, p, sz, d, EventMetadata{});
}
void RecordAlloc(void* p, std::uint64_t sz, AllocationDomain d, const EventMetadata& m) noexcept {
    RecordAllocOrFree(EventType::Alloc, p, sz, d, m);
}
void RecordFree(void* p, std::uint64_t sz, AllocationDomain d) noexcept {
    if (GetMode() != Mode::Off) RecordAllocOrFree(EventType::Free, p, sz, d, EventMetadata{});
}
void RecordFree(void* p, std::uint64_t sz, AllocationDomain d, const EventMetadata& m) noexcept {
    RecordAllocOrFree(EventType::Free, p, sz, d, m);
}

void RecordReallocOutcome(const ReallocOutcome& o) noexcept {
    const Mode mode = GetMode();
    const TrackingDecision oldD = DecideTracking(mode, o.domain, o.oldPointer, o.oldSize);
    const TrackingDecision newD = DecideTracking(mode, o.newDomain, o.newPointer, o.newSize);
    if ((!oldD.tracked && !newD.tracked) || !g_accepting.load(std::memory_order_acquire)) return;
    SubmitEventGuarded([&]() noexcept {
        ProfileEvent ev = MakeEvent(EventType::ReallocOutcome, o.domain, o.metadata, true);
        ev.secondDomain = o.newDomain; ev.secondMetadata = o.newMetadata;
        ev.pointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(o.oldPointer));
        ev.secondPointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(o.newPointer));
        ev.size = o.oldSize; ev.secondSize = o.newSize;
        ev.flags = static_cast<std::uint16_t>(
            (o.oldFreed ? kReallocOldFreed : 0) | (o.newAllocated ? kReallocNewAllocated : 0) |
            (o.inPlace ? kReallocInPlace : 0) | (oldD.tracked ? kReallocOldTracked : 0) |
            (newD.tracked ? kReallocNewTracked : 0) | (oldD.sampled ? kReallocOldSampled : 0) |
            (newD.sampled ? kReallocNewSampled : 0) | (o.newDomain == AllocationDomain::Managed ? kReallocNewDomainManaged : 0));
        return ev;
    });
}

void RecordStormApi(const StormApiEvent& api) noexcept {
    const Mode mode = GetMode();
    if (mode == Mode::Off || !g_accepting.load(std::memory_order_acquire)) return;
    bool sampled = false;
    bool tracked = mode == Mode::Full || api.domain == AllocationDomain::Managed;
    if (!tracked && api.primaryValue != 0) {
        const auto* ptr = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(api.primaryValue));
        sampled = tracked = (PointerHash(ptr) & (kNativeSmallSampleRate - 1u)) == 0;
    }
    if (!tracked) return;
    SubmitEventGuarded([&]() noexcept {
        ProfileEvent ev = MakeEvent(EventType::StormApi, api.domain, api.metadata, api.captureStack);
        ev.pointer = api.primaryValue; ev.secondPointer = api.secondaryValue;
        if (sampled) ev.flags |= kFlagNativeSampled;
        return ev;
    });
}

void UpdateTakeoverSnapshot(const TakeoverSnapshot& s) noexcept {
    std::uint64_t v[kTakeoverFieldCount]{};
    EncodeTakeoverSnapshot(s, v);
    g_takeover.Publish(v);
}

HealthSnapshot GetHealthSnapshot() noexcept {
    ScopedSrwShared guard(g_writer.lock);
    HealthSnapshot s{};
    s.mode = GetMode();
    s.queueDepth = g_ring ? g_ring->Depth() : 0;
    s.eventsEnqueued = g_eventsEnqueued.load(std::memory_order_acquire);
    s.eventsWritten = g_eventsWritten.load(std::memory_order_acquire);
    s.dropped = g_dropped.load(std::memory_order_acquire);
    s.recursionSkips = g_recursionSkips.load(std::memory_order_acquire);
    s.writeErrors = g_writeErrors.load(std::memory_order_acquire);
    s.managedEvents = g_managedEvents.load(std::memory_order_acquire);
    s.nativeEvents = g_nativeEvents.load(std::memory_order_acquire);
    s.fallbackEvents = g_fallbackEvents.load(std::memory_order_acquire);
    s.degradedEvents = g_degradedEvents.load(std::memory_order_acquire);
    s.incomplete = g_incomplete.load(std::memory_order_acquire);
    s.writerRunning = g_writerRunning.load(std::memory_order_acquire);
    std::uint64_t v[kTakeoverFieldCount]{};
    g_takeover.Read(v);
    s.takeover = DecodeTakeoverSnapshot(v);
    return s;
}

const wchar_t* GetOutputPath() noexcept { return g_writer.outputPath; }

} // namespace LeakProfiler
} // namespace StormBreaker

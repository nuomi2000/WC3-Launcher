#include "pch.h"

#include "DiagnosticOutput.h"
#include "Telemetry.h"
#include "Storm/StormInternalUtils.h"

#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace StormBreaker {
namespace Telemetry {
namespace {

constexpr DWORD kPublishIntervalMilliseconds = 1000;
using DiagnosticOutput::AtomicSnapshotStore;
using DiagnosticOutput::DecodeTakeoverSnapshot;
using DiagnosticOutput::EncodeTakeoverSnapshot;
using DiagnosticOutput::kTakeoverFieldCount;
using StormInternalUtils::ScopedSrwExclusive;

AtomicSnapshotStore<2> g_runtime;
AtomicSnapshotStore<8> g_hook;
AtomicSnapshotStore<8> g_backend;
AtomicSnapshotStore<18> g_pool;
AtomicSnapshotStore<12> g_latency;
AtomicSnapshotStore<14> g_profiler;
AtomicSnapshotStore<kTakeoverFieldCount> g_takeover;

std::atomic<bool> g_running{false};
std::atomic<std::uint64_t> g_writeErrors{0};
std::atomic<SnapshotProvider> g_snapshotProvider{nullptr};
DiagnosticOutput::WriterLifecycle g_writer;

const char* LookupName(std::size_t idx, const char* const* names, std::size_t count, const char* fallback) noexcept {
    return idx < count ? names[idx] : fallback;
}

const char* ProfilerModeName(std::uint64_t m) noexcept {
    static constexpr const char* k[] = {"off", "sampled", "full"};
    return LookupName(static_cast<std::size_t>(m), k, _countof(k), "off");
}

const char* BackendName(std::uint64_t b) noexcept {
    static constexpr const char* k[] = {"off", "tlsf", "mimalloc", "tlsf-sharded", "hybrid"};
    return LookupName(static_cast<std::size_t>(b), k, _countof(k), "off");
}

const char* RouteName(BackendRoute r) noexcept {
    static constexpr const char* k[] = {"unknown", "native-storm", "tlsf", "mimalloc", "tlsf-sharded"};
    return LookupName(static_cast<std::size_t>(r), k, _countof(k), "unknown");
}

const char* DegradedReasonName(DegradedReason r) noexcept {
    static constexpr const char* k[] = {
        "none", "intentional-native", "hook-bypass", "unsafe-period",
        "below-takeover-threshold", "unknown-heap", "registry-capacity",
        "backend-unavailable", "backend-out-of-memory", "requested-budget-exceeded",
        "unsupported-flags", "protect-memory", "pointer-rejected",
        "native-exception", "initialization-failure", "explicit-native-heap"
    };
    return LookupName(static_cast<std::size_t>(r), k, _countof(k), "none");
}

template <std::size_t Capacity> class FixedLineBuilder {
public:
    bool Append(const char* fmt, ...) noexcept {
        if (!valid_ || len_ >= Capacity) { valid_ = false; return false; }
        va_list args;
        va_start(args, fmt);
        const int n = std::vsnprintf(data_ + len_, Capacity - len_, fmt, args);
        va_end(args);
        if (n < 0 || static_cast<std::size_t>(n) >= Capacity - len_) { valid_ = false; return false; }
        len_ += static_cast<std::size_t>(n);
        return true;
    }

    bool AppendU64Fields(const char* const* keys, const std::uint64_t* vals, std::size_t count, bool leadComma = false) noexcept {
        for (std::size_t i = 0; i < count; ++i) {
            if (!Append("%s\"%s\":%llu", (leadComma || i > 0) ? "," : "", keys[i], static_cast<unsigned long long>(vals[i]))) return false;
        }
        return true;
    }

    bool IsValid() const noexcept { return valid_; }
    const char* Data() const noexcept { return data_; }
    std::size_t Length() const noexcept { return len_; }

private:
    char data_[Capacity]{};
    std::size_t len_ = 0;
    bool valid_ = true;
};

bool WriteMetricsLine(std::uint64_t sequence) noexcept {
    std::uint64_t runtime[2]{}, hook[8]{}, backend[8]{}, pool[18]{}, latency[12]{}, profiler[14]{};
    std::uint64_t takeoverVals[kTakeoverFieldCount]{};
    g_runtime.Read(runtime); g_hook.Read(hook); g_backend.Read(backend);
    g_pool.Read(pool); g_latency.Read(latency); g_profiler.Read(profiler);
    g_takeover.Read(takeoverVals);

    const TakeoverSnapshot tk = DecodeTakeoverSnapshot(takeoverVals);
    const std::uint64_t freeBytes = pool[2] > pool[0] ? pool[2] - pool[0] : 0;
    const char* backendName = BackendName(runtime[1]);

    static constexpr const char* kHookKeys[] = {
        "allocCalls", "freeCalls", "reallocCalls", "getSizeCalls", "cleanupCalls", "resetCalls", "bypassCalls", "failures"};
    static constexpr const char* kBackendKeys[] = {
        "managedAllocations", "managedFrees", "nativeAllocations", "nativeFrees", "managedBytes", "nativeBytes", "fallbackAllocations", "failures"};
    static constexpr const char* kPoolKeys[] = {
        "requestedLiveBytes", "usableLiveBytes", "reservedBytes", "committedBytes",
        "peakRequestedLiveBytes", "peakUsableLiveBytes", "peakReservedBytes", "peakCommittedBytes",
        "requestedLiveBudgetBytes", "allocationCount", "freeCount", "reallocCount",
        "failureCount", "extendCount", "trimCount", "lockWaitCount", "lockWaitNanoseconds", "maxLockWaitNanoseconds"};
    static constexpr const char* kLatencyKeys[] = {
        "sampleCount", "totalNanoseconds", "maxNanoseconds", "p50Nanoseconds",
        "p95Nanoseconds", "p99Nanoseconds", "allocateP99Nanoseconds", "freeP99Nanoseconds",
        "reallocateP99Nanoseconds", "copyP99Nanoseconds", "growthP99Nanoseconds", "lockWaitP99Nanoseconds"};
    static constexpr const char* kProfilerKeys[] = {
        "eventsEnqueued", "eventsWritten", "dropped", "recursionSkips", "writeErrors",
        "managedEvents", "nativeEvents", "fallbackEvents", "degradedEvents", "queueCapacity", "queueDepth"};

    FixedLineBuilder<16384> line;
    line.Append("{\"schema\":\"stormbreaker.metrics.v2\",\"timestampUnixMs\":%llu,\"pid\":%lu,\"sequence\":%llu,\"hooksInstalled\":%s,\"memoryBackend\":\"%s\",",
                static_cast<unsigned long long>(DiagnosticOutput::UnixTime100ns() / 10000ULL),
                static_cast<unsigned long>(GetCurrentProcessId()), static_cast<unsigned long long>(sequence),
                runtime[0] ? "true" : "false", backendName);
    line.Append("\"hook\":{"); line.AppendU64Fields(kHookKeys, hook, _countof(kHookKeys));
    line.Append("},\"backend\":{\"name\":\"%s\"", backendName); line.AppendU64Fields(kBackendKeys, backend, _countof(kBackendKeys), true);
    line.Append("},\"pool\":{\"totalBytes\":%llu,\"usedBytes\":%llu,\"freeBytes\":%llu,\"peakUsedBytes\":%llu",
                static_cast<unsigned long long>(pool[2]), static_cast<unsigned long long>(pool[0]),
                static_cast<unsigned long long>(freeBytes), static_cast<unsigned long long>(pool[4]));
    line.AppendU64Fields(kPoolKeys, pool, _countof(kPoolKeys), true);
    line.Append("},\"latency\":{"); line.AppendU64Fields(kLatencyKeys, latency, _countof(kLatencyKeys));
    line.Append("},\"profiler\":{\"mode\":\"%s\"", ProfilerModeName(profiler[11]));
    line.AppendU64Fields(kProfilerKeys, profiler, _countof(kProfilerKeys), true);
    line.Append(",\"incomplete\":%s,\"writerRunning\":%s},", profiler[12] ? "true" : "false", profiler[13] ? "true" : "false");
    line.Append("\"takeover\":{\"managedApiCalls\":%llu,\"nativeApiCalls\":%llu,\"managedFallbackCalls\":%llu,\"nativeFallbackCalls\":%llu,"
                "\"degradedCalls\":%llu,\"stormOptionFlags\":%u,\"last\":{\"heapId\":%u,\"stormFlags\":%u,\"exportedOrdinal\":%u,"
                "\"route\":\"%s\",\"degradedReason\":\"%s\",\"degradedReasonCode\":%u},\"registry\":{\"capacity\":%u,\"active\":%u,"
                "\"destroying\":%u,\"tombstones\":%u,\"nativeDelegated\":%u,\"insertFailures\":%llu}},\"routeLatency\":{",
                static_cast<unsigned long long>(tk.managedApiCalls), static_cast<unsigned long long>(tk.nativeApiCalls),
                static_cast<unsigned long long>(tk.managedFallbackCalls), static_cast<unsigned long long>(tk.nativeFallbackCalls),
                static_cast<unsigned long long>(tk.degradedCalls), static_cast<unsigned>(tk.stormOptionFlags),
                static_cast<unsigned>(tk.lastHeapId), static_cast<unsigned>(tk.lastStormFlags),
                static_cast<unsigned>(tk.lastExportedOrdinal), RouteName(tk.lastRoute),
                DegradedReasonName(tk.lastDegradedReason), static_cast<unsigned>(tk.lastDegradedReason),
                static_cast<unsigned>(tk.registryCapacity), static_cast<unsigned>(tk.registryActive),
                static_cast<unsigned>(tk.registryDestroying), static_cast<unsigned>(tk.registryTombstones),
                static_cast<unsigned>(tk.registryNativeDelegated), static_cast<unsigned long long>(tk.registryInsertFailures));
    for (std::size_t r = 0; r < LeakProfiler::kBackendRouteCount; ++r) {
        const auto& rl = tk.routeLatency[r];
        line.Append("%s\"%s\":{\"sampleCount\":%llu,\"totalNanoseconds\":%llu,\"maxNanoseconds\":%llu,\"p50Nanoseconds\":%llu,\"p95Nanoseconds\":%llu,\"p99Nanoseconds\":%llu}",
                    r == 0 ? "" : ",", RouteName(static_cast<BackendRoute>(r)),
                    static_cast<unsigned long long>(rl.sampleCount), static_cast<unsigned long long>(rl.totalNanoseconds),
                    static_cast<unsigned long long>(rl.maxNanoseconds), static_cast<unsigned long long>(rl.p50Nanoseconds),
                    static_cast<unsigned long long>(rl.p95Nanoseconds), static_cast<unsigned long long>(rl.p99Nanoseconds));
    }
    line.Append("},\"telemetryWriteErrors\":%llu}\n", static_cast<unsigned long long>(g_writeErrors.load(std::memory_order_acquire)));
    return line.IsValid() && DiagnosticOutput::WriteAllToHandle(g_writer.file, line.Data(), line.Length());
}

DWORD WINAPI WriterThreadMain(void*) noexcept {
    std::uint64_t sequence = 1;
    for (;;) {
        if (SnapshotProvider provider = g_snapshotProvider.load(std::memory_order_acquire)) provider();
        const auto h = LeakProfiler::GetHealthSnapshot();
        UpdateProfilerHealth({h.eventsEnqueued, h.eventsWritten, h.dropped, h.recursionSkips, h.writeErrors,
                              h.managedEvents, h.nativeEvents, h.fallbackEvents, h.degradedEvents,
                              h.queueCapacity, h.queueDepth, static_cast<std::uint8_t>(h.mode), h.incomplete, h.writerRunning});
        if (!WriteMetricsLine(sequence++)) g_writeErrors.fetch_add(1, std::memory_order_relaxed);
        if (!FlushFileBuffers(g_writer.file)) g_writeErrors.fetch_add(1, std::memory_order_relaxed);
        if (WaitForSingleObject(g_writer.stopEvent, kPublishIntervalMilliseconds) == WAIT_OBJECT_0) break;
    }
    return 0;
}

} // namespace

void UpdateRuntime(const RuntimeSnapshot& s) noexcept {
    const std::uint64_t v[2] = {s.hooksInstalled ? 1u : 0u, static_cast<std::uint8_t>(s.memoryBackend)};
    g_runtime.Publish(v);
}

void UpdateHook(const HookSnapshot& s) noexcept {
    const std::uint64_t v[8] = {s.allocCalls, s.freeCalls, s.reallocCalls, s.getSizeCalls,
                                s.cleanupCalls, s.resetCalls, s.bypassCalls, s.failures};
    g_hook.Publish(v);
}

void UpdateBackend(const BackendSnapshot& s) noexcept {
    const std::uint64_t v[8] = {s.managedAllocations, s.managedFrees, s.nativeAllocations, s.nativeFrees,
                                s.managedBytes, s.nativeBytes, s.fallbackAllocations, s.failures};
    g_backend.Publish(v);
}

void UpdatePool(const PoolSnapshot& s) noexcept {
    const std::uint64_t v[18] = {
        s.requestedLiveBytes, s.usableLiveBytes, s.reservedBytes, s.committedBytes,
        s.peakRequestedLiveBytes, s.peakUsableLiveBytes, s.peakReservedBytes, s.peakCommittedBytes,
        s.requestedLiveBudgetBytes, s.allocationCount, s.freeCount, s.reallocCount,
        s.failureCount, s.extendCount, s.trimCount, s.lockWaitCount, s.lockWaitNanoseconds, s.maxLockWaitNanoseconds};
    g_pool.Publish(v);
}

void UpdateLatency(const LatencySnapshot& s) noexcept {
    const std::uint64_t v[12] = {
        s.sampleCount, s.totalNanoseconds, s.maxNanoseconds, s.p50Nanoseconds, s.p95Nanoseconds, s.p99Nanoseconds,
        s.allocateP99Nanoseconds, s.freeP99Nanoseconds, s.reallocateP99Nanoseconds,
        s.copyP99Nanoseconds, s.growthP99Nanoseconds, s.lockWaitP99Nanoseconds};
    g_latency.Publish(v);
}

void UpdateProfilerHealth(const ProfilerHealthSnapshot& s) noexcept {
    const std::uint64_t v[14] = {
        s.eventsEnqueued, s.eventsWritten, s.dropped, s.recursionSkips, s.writeErrors,
        s.managedEvents, s.nativeEvents, s.fallbackEvents, s.degradedEvents,
        s.queueCapacity, s.queueDepth, s.mode, s.incomplete ? 1u : 0u, s.writerRunning ? 1u : 0u};
    g_profiler.Publish(v);
}

void UpdateTakeover(const TakeoverSnapshot& s) noexcept {
    std::uint64_t v[kTakeoverFieldCount]{};
    EncodeTakeoverSnapshot(s, v);
    g_takeover.Publish(v);
    LeakProfiler::UpdateTakeoverSnapshot(s);
}

void SetSnapshotProvider(SnapshotProvider provider) noexcept {
    g_snapshotProvider.store(provider, std::memory_order_release);
}

bool Start(const wchar_t* artifactDirectory) noexcept {
    ScopedSrwExclusive guard(g_writer.lock);
    if (g_writer.stopping || g_writer.stopTimedOut) return false;
    if (g_running.load(std::memory_order_acquire)) return true;
    if (g_writer.thread != nullptr) return false;

    g_writer.outputPath[0] = L'\0';
    if (!DiagnosticOutput::BuildArtifactOutputPath(artifactDirectory, L"metrics", L".jsonl", g_writer.outputPath, _countof(g_writer.outputPath))) return false;
    g_writer.file = CreateFileW(g_writer.outputPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (g_writer.file == INVALID_HANDLE_VALUE) return false;
    g_writer.stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_writer.stopEvent) { g_writer.CloseFileAndEvent(false); return false; }
    g_writeErrors.store(0, std::memory_order_relaxed);
    g_writer.thread = CreateThread(nullptr, 0, WriterThreadMain, nullptr, 0, nullptr);
    if (!g_writer.thread) { g_writer.CloseFileAndEvent(false); return false; }
    g_running.store(true, std::memory_order_release);
    return true;
}

void RequestStop() noexcept { g_writer.RequestStop(); }

bool Stop(std::uint32_t timeoutMilliseconds) noexcept {
    return g_writer.Stop(timeoutMilliseconds, g_running, []() noexcept {},
                         [](bool clearPath) noexcept { g_writer.CloseFileAndEvent(clearPath); });
}

bool IsRunning() noexcept { return g_running.load(std::memory_order_acquire); }
const wchar_t* GetOutputPath() noexcept { return g_writer.outputPath; }

} // namespace Telemetry
} // namespace StormBreaker

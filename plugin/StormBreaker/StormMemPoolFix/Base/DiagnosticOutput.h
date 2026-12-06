#pragma once

#include "LeakProfiler.h"

#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cwchar>

namespace StormBreaker {
namespace DiagnosticOutput {

inline constexpr wchar_t kDefaultArtifactDirectory[] = L".\\StormBreaker";
inline constexpr std::size_t kTakeoverScalarFieldCount = 17;
inline constexpr std::size_t kRouteLatencyFieldCount = 6;
inline constexpr std::size_t kTakeoverFieldCount =
    kTakeoverScalarFieldCount + LeakProfiler::kBackendRouteCount * kRouteLatencyFieldCount;

template <std::size_t FieldCount> class AtomicSnapshotStore {
public:
    void Publish(const std::uint64_t (&values)[FieldCount]) noexcept {
        std::uint64_t ver = version_.load(std::memory_order_acquire);
        for (;;) {
            if ((ver & 1u) != 0) { ver = version_.load(std::memory_order_acquire); continue; }
            if (version_.compare_exchange_weak(ver, ver + 1, std::memory_order_acq_rel, std::memory_order_acquire)) break;
        }
        for (std::size_t i = 0; i < FieldCount; ++i) fields_[i].store(values[i], std::memory_order_relaxed);
        version_.store(ver + 2, std::memory_order_release);
    }

    void Read(std::uint64_t (&values)[FieldCount]) const noexcept {
        for (;;) {
            const std::uint64_t before = version_.load(std::memory_order_acquire);
            if ((before & 1u) != 0) continue;
            for (std::size_t i = 0; i < FieldCount; ++i) values[i] = fields_[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (before == version_.load(std::memory_order_acquire)) return;
        }
    }

private:
    mutable std::atomic<std::uint64_t> version_{0};
    std::atomic<std::uint64_t> fields_[FieldCount]{};
};

inline void EncodeTakeoverSnapshot(const LeakProfiler::TakeoverSnapshot& s,
                                   std::uint64_t (&v)[kTakeoverFieldCount]) noexcept {
    std::size_t o = 0;
    v[o++] = s.managedApiCalls; v[o++] = s.nativeApiCalls; v[o++] = s.managedFallbackCalls;
    v[o++] = s.nativeFallbackCalls; v[o++] = s.degradedCalls; v[o++] = s.registryInsertFailures;
    v[o++] = s.registryCapacity; v[o++] = s.registryActive; v[o++] = s.registryDestroying;
    v[o++] = s.registryTombstones; v[o++] = s.registryNativeDelegated; v[o++] = s.stormOptionFlags;
    v[o++] = s.lastHeapId; v[o++] = s.lastStormFlags; v[o++] = s.lastExportedOrdinal;
    v[o++] = static_cast<std::uint8_t>(s.lastRoute);
    v[o++] = static_cast<std::uint8_t>(s.lastDegradedReason);
    for (std::size_t r = 0; r < LeakProfiler::kBackendRouteCount; ++r) {
        const auto& l = s.routeLatency[r];
        v[o++] = l.sampleCount; v[o++] = l.totalNanoseconds; v[o++] = l.maxNanoseconds;
        v[o++] = l.p50Nanoseconds; v[o++] = l.p95Nanoseconds; v[o++] = l.p99Nanoseconds;
    }
}

inline LeakProfiler::TakeoverSnapshot DecodeTakeoverSnapshot(const std::uint64_t (&v)[kTakeoverFieldCount]) noexcept {
    LeakProfiler::TakeoverSnapshot s{};
    std::size_t o = 0;
    s.managedApiCalls = v[o++]; s.nativeApiCalls = v[o++]; s.managedFallbackCalls = v[o++];
    s.nativeFallbackCalls = v[o++]; s.degradedCalls = v[o++]; s.registryInsertFailures = v[o++];
    s.registryCapacity = static_cast<std::uint32_t>(v[o++]);
    s.registryActive = static_cast<std::uint32_t>(v[o++]);
    s.registryDestroying = static_cast<std::uint32_t>(v[o++]);
    s.registryTombstones = static_cast<std::uint32_t>(v[o++]);
    s.registryNativeDelegated = static_cast<std::uint32_t>(v[o++]);
    s.stormOptionFlags = static_cast<std::uint32_t>(v[o++]);
    s.lastHeapId = static_cast<std::uint32_t>(v[o++]);
    s.lastStormFlags = static_cast<std::uint32_t>(v[o++]);
    s.lastExportedOrdinal = static_cast<std::uint16_t>(v[o++]);
    s.lastRoute = static_cast<LeakProfiler::BackendRoute>(v[o++]);
    s.lastDegradedReason = static_cast<LeakProfiler::DegradedReason>(v[o++]);
    for (std::size_t r = 0; r < LeakProfiler::kBackendRouteCount; ++r) {
        auto& l = s.routeLatency[r];
        l.sampleCount = v[o++]; l.totalNanoseconds = v[o++]; l.maxNanoseconds = v[o++];
        l.p50Nanoseconds = v[o++]; l.p95Nanoseconds = v[o++]; l.p99Nanoseconds = v[o++];
    }
    return s;
}

inline bool CopyWide(const wchar_t* src, wchar_t* dst, std::size_t cap) noexcept {
    if (!src || !dst || cap == 0) return false;
    const std::size_t len = std::wcslen(src);
    if (len >= cap) return false;
    std::wmemcpy(dst, src, len + 1);
    return true;
}

inline bool ReadEnvironmentDirectory(const wchar_t* name, wchar_t* dst, std::size_t cap) noexcept {
    const DWORD len = GetEnvironmentVariableW(name, dst, static_cast<DWORD>(cap));
    return len > 0 && len < cap;
}

inline bool ResolveArtifactDirectory(const wchar_t* overrideDir, wchar_t* dst, std::size_t cap) noexcept {
    if (overrideDir && *overrideDir) return CopyWide(overrideDir, dst, cap);
    if (ReadEnvironmentDirectory(L"STORMBREAKER_ARTIFACT_DIR", dst, cap)) return true;
    if (ReadEnvironmentDirectory(L"DXVK_WAR3_AUTOTEST_ARTIFACT_DIR", dst, cap)) return true;
    return CopyWide(kDefaultArtifactDirectory, dst, cap);
}

inline bool EnsureDirectoryTree(const wchar_t* directory) noexcept {
    wchar_t path[32768]{};
    if (!CopyWide(directory, path, _countof(path)) || path[0] == L'\0') return false;
    const auto isSep = [](wchar_t ch) noexcept { return ch == L'\\' || ch == L'/'; };
    const auto ensureOne = [](const wchar_t* c) noexcept -> bool {
        if (CreateDirectoryW(c, nullptr) != FALSE || GetLastError() == ERROR_ALREADY_EXISTS) return true;
        const DWORD attrs = GetFileAttributesW(c);
        return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    };
    const auto skipUncShare = [&isSep](wchar_t* p) noexcept -> wchar_t* {
        for (int i = 0; i < 2; ++i) {
            while (*p && !isSep(*p)) ++p;
            while (isSep(*p)) ++p;
        }
        return p;
    };

    wchar_t* start = path;
    if (isSep(path[0]) && isSep(path[1])) {
        if ((path[2] == L'?' || path[2] == L'.') && isSep(path[3])) {
            if ((path[4] == L'U' || path[4] == L'u') && (path[5] == L'N' || path[5] == L'n') &&
                (path[6] == L'C' || path[6] == L'c') && isSep(path[7])) {
                start = skipUncShare(path + 8);
            } else {
                start = path + (path[4] != L'\0' && path[5] == L':' ? 6 : 4);
                while (isSep(*start)) ++start;
            }
        } else {
            start = skipUncShare(path + 2);
        }
    } else {
        if (path[0] != L'\0' && path[1] == L':') start = path + 2;
        while (isSep(*start)) ++start;
    }

    for (wchar_t* cur = start; *cur; ++cur) {
        if (!isSep(*cur)) continue;
        const wchar_t sep = *cur;
        *cur = L'\0';
        const bool ok = ensureOne(path);
        *cur = sep;
        if (!ok) return false;
        while (isSep(*(cur + 1))) ++cur;
    }
    return ensureOne(path);
}

inline bool BuildArtifactOutputPath(const wchar_t* artifactDirectory, const wchar_t* prefix,
                                    const wchar_t* ext, wchar_t* outPath, std::size_t outCap) noexcept {
    wchar_t dir[32768]{};
    if (!ResolveArtifactDirectory(artifactDirectory, dir, _countof(dir)) || !EnsureDirectoryTree(dir)) return false;
    const std::size_t len = std::wcslen(dir);
    const bool hasSep = len > 0 && (dir[len - 1] == L'\\' || dir[len - 1] == L'/');
    const int n = std::swprintf(outPath, outCap, hasSep ? L"%ls%ls_%lu%ls" : L"%ls\\%ls_%lu%ls",
                                dir, prefix, static_cast<unsigned long>(GetCurrentProcessId()), ext);
    return n > 0 && static_cast<std::size_t>(n) < outCap;
}

inline bool WriteAllToHandle(HANDLE file, const void* data, std::size_t length) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    while (length != 0) {
        const DWORD chunk = static_cast<DWORD>(length > MAXDWORD ? MAXDWORD : length);
        DWORD written = 0;
        if (!WriteFile(file, bytes, chunk, &written, nullptr) || written == 0) return false;
        bytes += written;
        length -= written;
    }
    return true;
}

inline std::uint64_t UnixTime100ns() noexcept {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ticks{};
    ticks.LowPart = ft.dwLowDateTime;
    ticks.HighPart = ft.dwHighDateTime;
    return ticks.QuadPart - 116444736000000000ULL;
}

inline void CloseHandleReset(HANDLE& h, HANDLE invalidVal) noexcept {
    if (h != invalidVal) { CloseHandle(h); h = invalidVal; }
}

// Shared lifecycle controller for background diagnostic writers (Telemetry & LeakProfiler).
struct WriterLifecycle {
    SRWLOCK lock = SRWLOCK_INIT;
    CONDITION_VARIABLE cv = CONDITION_VARIABLE_INIT;
    bool stopping = false;
    bool stopTimedOut = false;
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE stopEvent = nullptr;
    HANDLE thread = nullptr;
    wchar_t outputPath[32768]{};

    void CloseFileAndEvent(bool clearPath) noexcept {
        CloseHandleReset(stopEvent, nullptr);
        CloseHandleReset(file, INVALID_HANDLE_VALUE);
        if (clearPath) outputPath[0] = L'\0';
    }

    void RequestStop() noexcept {
        AcquireSRWLockShared(&lock);
        if (stopEvent) SetEvent(stopEvent);
        ReleaseSRWLockShared(&lock);
    }

    template <typename BeforeSignalFn, typename CleanupFn>
    bool Stop(std::uint32_t timeoutMs, std::atomic<bool>& activeFlag,
              BeforeSignalFn&& beforeSignal, CleanupFn&& cleanupLocked) noexcept {
        const ULONGLONG deadline = timeoutMs == INFINITE ? 0 : GetTickCount64() + timeoutMs;
        AcquireSRWLockExclusive(&lock);
        while (stopping) {
            DWORD waitMs = INFINITE;
            if (timeoutMs != INFINITE) {
                const ULONGLONG now = GetTickCount64();
                if (now >= deadline) { ReleaseSRWLockExclusive(&lock); return false; }
                waitMs = static_cast<DWORD>(deadline - now);
            }
            if (!SleepConditionVariableSRW(&cv, &lock, waitMs, 0) && GetLastError() == ERROR_TIMEOUT && stopping) {
                ReleaseSRWLockExclusive(&lock);
                return false;
            }
        }
        beforeSignal();
        if (!activeFlag.load(std::memory_order_acquire) && !thread) {
            stopTimedOut = false;
            ReleaseSRWLockExclusive(&lock);
            return true;
        }
        if (stopEvent) SetEvent(stopEvent);
        HANDLE t = thread;
        if (!t) {
            cleanupLocked(false);
            activeFlag.store(false, std::memory_order_release);
            stopTimedOut = false;
            ReleaseSRWLockExclusive(&lock);
            return true;
        }
        stopping = true;
        ReleaseSRWLockExclusive(&lock);

        DWORD waitMs = INFINITE;
        if (timeoutMs != INFINITE) {
            const ULONGLONG now = GetTickCount64();
            waitMs = now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
        }
        const DWORD waitRes = WaitForSingleObject(t, waitMs);

        AcquireSRWLockExclusive(&lock);
        if (waitRes != WAIT_OBJECT_0) {
            stopTimedOut = true;
            stopping = false;
            WakeAllConditionVariable(&cv);
            ReleaseSRWLockExclusive(&lock);
            return false;
        }
        if (thread == t) {
            CloseHandleReset(thread, nullptr);
            cleanupLocked(false);
            activeFlag.store(false, std::memory_order_release);
            stopTimedOut = false;
        }
        stopping = false;
        WakeAllConditionVariable(&cv);
        ReleaseSRWLockExclusive(&lock);
        return true;
    }
};

} // namespace DiagnosticOutput
} // namespace StormBreaker

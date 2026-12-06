#include "pch.h"
#include "Base/LeakProfiler.h"
#include "Base/Telemetry.h"
#include "Base/DetourThreads.h"
#include "Storm/MemoryPool.h"
#include "StormBreakerVersion.h"
#include <Base/Logger.h>
#include <Base/MemorySafety.h>
#include <Storm/StormHook.h>
#include <Storm/StormNativeSmallRepair.h>
#include <Storm/StormOffsets.h>
#include <Storm/StormVersionProfile.h>
#include <cstdio>
#include <cstdlib>
#include <detours.h>
#include <mutex>
#include <windows.h>

#ifdef STORMBREAKER_EMBEDDED_SETTINGS
#include "../../../dllloader/dllloader/MemoryGuardRuntime.h"
#include <optional>
#endif

static bool g_runtimeOwnConsole = false;

#ifndef STORMBREAKER_LARGE_ONLY
#define STORMBREAKER_LARGE_ONLY 1
#endif
static_assert(STORMBREAKER_LARGE_ONLY != 0, "StormBreaker build requires STORMBREAKER_LARGE_ONLY=1.");

namespace {

bool ReadEnvFlag(const char* name) {
    char buf[8]{};
    const DWORD sz = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (sz == 0 || sz >= sizeof(buf)) return false;
    return _stricmp(buf, "1") == 0 || _stricmp(buf, "true") == 0 ||
           _stricmp(buf, "yes") == 0 || _stricmp(buf, "on") == 0;
}

static HMODULE g_pinnedModule = nullptr;
static char g_artifactLogDirectory[32768]{};

bool PinModuleUntilProcessExit() {
    if (g_pinnedModule) return true;
    HMODULE pinned = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCSTR>(&PinModuleUntilProcessExit), &pinned)) {
        g_pinnedModule = pinned;
        OutputDebugStringA("StormBreaker: module pinned until process exit to survive ASI loader unload\n");
        return true;
    }
    OutputDebugStringA("StormBreaker: failed to pin module\n");
    return false;
}

} // namespace

void ReleaseOwnedConsoleIfAny() noexcept {
    if (!g_runtimeOwnConsole) return;
    g_runtimeOwnConsole = false;
    if (GetConsoleWindow() != nullptr) {
        FILE* fp = nullptr;
        freopen_s(&fp, "NUL", "w", stdout);
        freopen_s(&fp, "NUL", "w", stderr);
        freopen_s(&fp, "NUL", "r", stdin);
        FreeConsole();
    }
}

void CreateConsole() {
    if (GetConsoleWindow() != nullptr) return;
    if (!AllocConsole()) { OutputDebugStringA("StormBreaker: 无法分配控制台\n"); return; }
    g_runtimeOwnConsole = true;

    FILE* fp = nullptr;
    freopen_s(&fp, "CONOUT$", "w", stdout);
    freopen_s(&fp, "CONOUT$", "w", stderr);
    freopen_s(&fp, "CONIN$", "r", stdin);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleTitleA("Memory Guard Debug Console");

    HANDLE hCon = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hCon && hCon != INVALID_HANDLE_VALUE) {
        const COORD bufSz{120, 300};
        SetConsoleScreenBufferSize(hCon, bufSz);
        const SMALL_RECT winSz{0, 0, 119, 29};
        SetConsoleWindowInfo(hCon, TRUE, &winSz);
    }
    printf("Memory Guard v%s debug console enabled.\nLog file: .\\StormBreaker\\StormMemory.log\n\n"
           "Set STORMBREAKER_DISABLE_DEBUG_CONSOLE=1 to disable this console.\n"
           "Set STORMBREAKER_VERBOSE_LOG=1 for per-allocation debug logs.\n"
           "Set STORMBREAKER_MEMORY_SAFETY=1 for full block tracking.\n"
           "Control panel status is flushed immediately every 60 seconds.\n\n",
           StormBreakerVersion::kVersion);
}

namespace {

static std::mutex g_lifecycleMutex;
static std::atomic<bool> g_processAttachStarted{false};
static std::atomic<bool> g_systemInitialized{false};
static std::atomic<bool> g_hooksInstalled{false};
static std::atomic<bool> g_telemetryStarted{false};
static HANDLE g_controlPanelStopEvent = nullptr;
static HANDLE g_controlPanelThread = nullptr;
void ShutdownStormBreakerLocked();

#ifdef STORMBREAKER_EMBEDDED_SETTINGS
static HANDLE g_runtimeSettingsEvent = nullptr;
static std::mutex g_runtimeSettingsMutex;
static std::optional<StormBreakerSettings> g_runtimeSettings;
static unsigned g_runtimeSettingsVersion = 0;
static std::atomic<unsigned> g_runtimeSettingsState{1};
static bool g_runtimeStopping = false;
bool ApplyRuntimeSettings();
#endif

StormBreaker::Telemetry::MemoryBackend GetTelemetryBackend() {
    if (!MemoryPool::IsInitialized()) return StormBreaker::Telemetry::MemoryBackend::Off;
    static constexpr StormBreaker::Telemetry::MemoryBackend kMap[] = {
        StormBreaker::Telemetry::MemoryBackend::Tlsf, StormBreaker::Telemetry::MemoryBackend::Mimalloc,
        StormBreaker::Telemetry::MemoryBackend::TlsfSharded, StormBreaker::Telemetry::MemoryBackend::Hybrid
    };
    const size_t idx = static_cast<size_t>(MemoryPool::GetBackendKind());
    return idx < ARRAYSIZE(kMap) ? kMap[idx] : StormBreaker::Telemetry::MemoryBackend::Off;
}

uint64_t HistogramPercentile(const MemoryPool::LatencyHistogramStats& stats, uint64_t pct) {
    if (stats.sampleCount == 0) return 0;
    const uint64_t target = (stats.sampleCount / 100) * pct + ((stats.sampleCount % 100) * pct + 99) / 100;
    uint64_t cum = 0;
    for (size_t i = 0; i < MemoryPool::kLatencyHistogramBucketCount + 1; ++i) {
        cum += stats.bucketCounts[i];
        if (cum >= target) {
            return i < MemoryPool::kLatencyHistogramBucketCount ? stats.upperBoundsNanoseconds[i] : stats.maxNanoseconds;
        }
    }
    return stats.maxNanoseconds;
}

void PublishTelemetrySnapshot() noexcept {
    using namespace StormBreaker;
    if (!g_telemetryStarted.load(std::memory_order_acquire)) return;

    Telemetry::UpdateRuntime({g_hooksInstalled.load(std::memory_order_acquire), GetTelemetryBackend()});

    const StormHook::RuntimeStats hs = StormHook::GetRuntimeStats();
    Telemetry::UpdateHook({hs.allocCalls, hs.freeCalls, hs.reallocCalls, hs.getSizeCalls,
                           hs.cleanupCalls, hs.resetCalls, hs.bypassCalls, hs.failures});
    Telemetry::UpdateBackend({hs.managedAllocations, hs.managedFrees, hs.nativeAllocations, hs.nativeFrees,
                              StormHook::GetTotalManagedSize(), hs.nativeAllocatedBytes, hs.fallbackAllocations, hs.failures});

    const MemoryPool::ExtendedPoolStats ps = MemoryPool::GetExtendedStats();
    Telemetry::UpdatePool({ps.requestedLiveBytes, ps.usableLiveBytes, ps.reservedBytes, ps.committedBytes,
                           ps.peakRequestedLiveBytes, ps.peakUsableLiveBytes, ps.peakReservedBytes, ps.peakCommittedBytes,
                           ps.requestedLiveBudgetBytes, ps.allocCount, ps.freeCount, ps.reallocCount,
                           ps.failureCount, ps.extendCount, ps.trimCount,
                           ps.lockWaitCount, ps.lockWaitNanoseconds, ps.maxLockWaitNanoseconds});
    Telemetry::UpdateLatency({ps.operationLatency.sampleCount, ps.operationLatency.totalNanoseconds, ps.operationLatency.maxNanoseconds,
                              HistogramPercentile(ps.operationLatency, 50), HistogramPercentile(ps.operationLatency, 95),
                              HistogramPercentile(ps.operationLatency, 99), HistogramPercentile(ps.allocateLatency, 99),
                              HistogramPercentile(ps.freeLatency, 99), HistogramPercentile(ps.reallocateLatency, 99),
                              HistogramPercentile(ps.copyLatency, 99), HistogramPercentile(ps.growthLatency, 99),
                              HistogramPercentile(ps.lockWaitLatency, 99)});

    const auto h = LeakProfiler::GetHealthSnapshot();
    Telemetry::UpdateProfilerHealth({h.eventsEnqueued, h.eventsWritten, h.dropped, h.recursionSkips, h.writeErrors,
                                     h.managedEvents, h.nativeEvents, h.fallbackEvents, h.degradedEvents,
                                     h.queueCapacity, h.queueDepth, static_cast<uint8_t>(h.mode), h.incomplete, h.writerRunning});
    LeakProfiler::TakeoverSnapshot tk{};
    LeakProfiler::UpdateTakeoverSnapshot(tk);
    Telemetry::UpdateTakeover(tk);
}

DWORD ControlPanelIntervalMilliseconds() noexcept {
    constexpr DWORD kDefaultMs = 60000;
    char val[16]{};
    DWORD len = GetEnvironmentVariableA("STORMBREAKER_CONTROL_PANEL_INTERVAL_SECONDS", val, static_cast<DWORD>(sizeof(val)));
    if (len == 0) len = GetEnvironmentVariableA("STORMBREAKER_STATUS_INTERVAL_SEC", val, static_cast<DWORD>(sizeof(val)));
    if (len == 0 || len >= sizeof(val)) return kDefaultMs;
    char* end = nullptr;
    const unsigned long sec = std::strtoul(val, &end, 10);
    return (end != val && *end == '\0' && sec >= 5 && sec <= 3600) ? static_cast<DWORD>(sec * 1000) : kDefaultMs;
}

void EmitControlPanelStatus() noexcept {
    constexpr uint64_t MB = 1024u * 1024u;
    const bool ready = g_systemInitialized.load(std::memory_order_acquire);
    const bool hooks = g_hooksInstalled.load(std::memory_order_acquire);
    const auto pool = MemoryPool::GetExtendedStats();
    const auto hook = StormHook::GetRuntimeStats();
    const auto nr = StormNativeSmallRepair::GetRuntimeStats();
    const char* backend = MemoryPool::GetBackendName();
    const char* buildId = MemoryPool::GetBuildBackendIdentity();
    const auto liveBlocks = static_cast<unsigned long long>(StormHook::GetManagedBlockCount());
    const auto liveMiB = static_cast<unsigned long long>(StormHook::GetTotalManagedSize() / MB);
    const auto reqMiB = static_cast<unsigned long long>(pool.requestedLiveBytes / MB);
    const auto resMiB = static_cast<unsigned long long>(pool.reservedBytes / MB);
    const auto comMiB = static_cast<unsigned long long>(pool.committedBytes / MB);

    Logger::GetInstance().LogInfo(
        "[ControlPanel] version=%s ready=%s hooks=%s backend=%s build=%s mode=large-four-hook threshold=0x%zX "
        "liveBlocks=%llu live=%llu MiB requested=%llu MiB reserved=%llu MiB committed=%llu MiB "
        "managedAlloc=%llu managedFree=%llu fallback=%llu failures=%llu "
        "nativeSmallRepair=%s repairCalls=%u promotions=%u rebuilds=%u invalidSkips=%u bypasses=%u",
        StormBreakerVersion::kVersion, ready ? "yes" : "no", hooks ? "yes" : "no", backend, buildId,
        StormHook::GetLargeBlockThreshold(), liveBlocks, liveMiB, reqMiB, resMiB, comMiB,
        static_cast<unsigned long long>(hook.managedAllocations), static_cast<unsigned long long>(hook.managedFrees),
        static_cast<unsigned long long>(hook.fallbackAllocations), static_cast<unsigned long long>(hook.failures),
        StormNativeSmallRepair::GetModeName(), nr.calls, nr.promotions, nr.rebuilds, nr.invalidArenaSkips, nr.bypasses);
    Logger::GetInstance().FlushLogs();

    if (GetConsoleWindow() != nullptr) {
        char title[128]{};
        std::snprintf(title, sizeof(title), "StormBreaker v%s Large Block - %s - %s",
                      StormBreakerVersion::kVersion, backend, hooks ? "HOOKED" : "NOT HOOKED");
        SetConsoleTitleA(title);
        std::printf(
            "\n[StormBreaker v%s Large Block Control Panel] READY=%s HOOKS=%s BACKEND=%s\n"
            "  build identity=%s, takeover=large-four-hook, threshold=0x%zX\n"
            "  live blocks=%llu, live=%llu MiB, requested=%llu MiB, reserved=%llu MiB, committed=%llu MiB\n"
            "  managed alloc=%llu, managed free=%llu, fallback=%llu, failures=%llu\n"
            "  native small repair=%s, calls=%u, promotions=%u, rebuilds=%u, invalid skips=%u, bypasses=%u\n"
            "  next refresh in %lu seconds\n",
            StormBreakerVersion::kVersion, ready ? "YES" : "NO", hooks ? "YES" : "NO", backend, buildId,
            StormHook::GetLargeBlockThreshold(), liveBlocks, liveMiB, reqMiB, resMiB, comMiB,
            static_cast<unsigned long long>(hook.managedAllocations), static_cast<unsigned long long>(hook.managedFrees),
            static_cast<unsigned long long>(hook.fallbackAllocations), static_cast<unsigned long long>(hook.failures),
            StormNativeSmallRepair::GetModeName(), nr.calls, nr.promotions, nr.rebuilds, nr.invalidArenaSkips, nr.bypasses,
            ControlPanelIntervalMilliseconds() / 1000);
        std::fflush(stdout);
    }
}

DWORD WINAPI ControlPanelThreadMain(LPVOID) {
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
    const HANDLE events[]{g_controlPanelStopEvent, g_runtimeSettingsEvent};
    for (;;) {
        if (!ReadEnvFlag("STORMBREAKER_DISABLE_CONTROL_PANEL")) EmitControlPanelStatus();
        const auto ev = WaitForMultipleObjects(2, events, FALSE, ControlPanelIntervalMilliseconds());
        if (ev == WAIT_OBJECT_0 || ev == WAIT_FAILED) break;
        if (ev == WAIT_OBJECT_0 + 1) {
            try { ApplyRuntimeSettings(); } catch (...) { g_runtimeSettingsState.store(4, std::memory_order_release); }
        }
    }
    return 0;
#else
    EmitControlPanelStatus();
    const DWORD interval = ControlPanelIntervalMilliseconds();
    while (WaitForSingleObject(g_controlPanelStopEvent, interval) == WAIT_TIMEOUT) EmitControlPanelStatus();
    return 0;
#endif
}

bool StartControlPanel() {
    if (
#ifndef STORMBREAKER_EMBEDDED_SETTINGS
        ReadEnvFlag("STORMBREAKER_DISABLE_CONTROL_PANEL") ||
#endif
        g_controlPanelThread != nullptr) return true;
    g_controlPanelStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_controlPanelStopEvent) return false;
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
    std::lock_guard<std::mutex> runtimeLock(g_runtimeSettingsMutex);
    g_runtimeStopping = false;
    g_runtimeSettingsEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_runtimeSettingsEvent) { CloseHandle(g_controlPanelStopEvent); g_controlPanelStopEvent = nullptr; return false; }
#endif
    g_controlPanelThread = CreateThread(nullptr, 0, ControlPanelThreadMain, nullptr, 0, nullptr);
    if (!g_controlPanelThread) {
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
        CloseHandle(g_runtimeSettingsEvent); g_runtimeSettingsEvent = nullptr;
#endif
        CloseHandle(g_controlPanelStopEvent); g_controlPanelStopEvent = nullptr;
        return false;
    }
    return true;
}

bool StopControlPanel() {
    if (!g_controlPanelThread) return true;
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
    { std::lock_guard<std::mutex> lock(g_runtimeSettingsMutex); g_runtimeStopping = true; }
#endif
    SetEvent(g_controlPanelStopEvent);
    if (WaitForSingleObject(g_controlPanelThread, 5000) != WAIT_OBJECT_0) return false;
    CloseHandle(g_controlPanelThread); g_controlPanelThread = nullptr;
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
    std::lock_guard<std::mutex> runtimeLock(g_runtimeSettingsMutex);
    CloseHandle(g_runtimeSettingsEvent); g_runtimeSettingsEvent = nullptr;
#endif
    CloseHandle(g_controlPanelStopEvent); g_controlPanelStopEvent = nullptr;
    return true;
}

} // namespace

static DWORD WINAPI StormBreakerWorkerThread(LPVOID) {
    std::lock_guard<std::mutex> lifecycleLock(g_lifecycleMutex);
    if (g_systemInitialized.load(std::memory_order_acquire)) return 0;
    Logger::GetInstance().LogInfo("开始异步初始化 StormBreaker v%s...", StormBreakerVersion::kVersion);

    if (!InitializeStormBreaker()) {
        Logger::GetInstance().LogError("StormBreaker基础系统初始化失败");
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
        g_runtimeSettingsState.store(0, std::memory_order_release);
#endif
        return 1;
    }
    if (!InstallStormHooks()) {
        Logger::GetInstance().LogError("Storm Hook安装失败");
        ShutdownStormBreakerLocked();
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
        g_runtimeSettingsState.store(0, std::memory_order_release);
#endif
        return 2;
    }
    if (ReadEnvFlag("STORMBREAKER_MEMORY_MONITOR")) {
        if (!StartMemoryMonitoring()) Logger::GetInstance().LogWarning("内存监控启动失败，但系统可继续运行");
    } else {
        Logger::GetInstance().LogInfo("内存监控线程默认关闭，可用 STORMBREAKER_MEMORY_MONITOR=1 启用");
    }
    if (!StartControlPanel()) {
#ifdef STORMBREAKER_EMBEDDED_SETTINGS
        { std::lock_guard<std::mutex> lock(g_runtimeSettingsMutex); g_runtimeSettingsState.store(0, std::memory_order_release); }
#endif
        Logger::GetInstance().LogWarning("控制面板线程启动失败；文件日志仍可用于确认加载状态");
    }
    g_systemInitialized.store(true, std::memory_order_release);
    Logger::GetInstance().LogInfo("StormBreaker v%s 系统异步初始化完成", StormBreakerVersion::kVersion);
    return 0;
}

bool InitializeStormBreaker() {
    if (HANDLE dxvk = OpenEventA(EVENT_ALL_ACCESS, FALSE, "DXVK_War3_StormBreaker_Active")) {
        CloseHandle(dxvk);
        OutputDebugStringA("StormBreaker: DXVK integrated StormBreaker is already active; standalone hook will stay disabled.\n");
        Logger::GetInstance().LogInfo("检测到 DXVK 版 StormBreaker 正在运行，主动放弃挂钩。");
        return false;
    }

    const bool verbose = ReadEnvFlag("STORMBREAKER_VERBOSE_LOG");
    const bool enableSafety = verbose || ReadEnvFlag("STORMBREAKER_MEMORY_SAFETY");
    const bool enableTelemetry = ReadEnvFlag("STORMBREAKER_TELEMETRY");

    bool loggerStartedHere = false;
    if (!Logger::GetInstance().IsInitialized()) {
        const bool enableConsole = !ReadEnvFlag("STORMBREAKER_DISABLE_DEBUG_CONSOLE");
        if (enableConsole) CreateConsole();
        LoggerConfig cfg = verbose ? Logger::GetDebugConfig() : Logger::GetReleaseConfig();
        cfg.enableConsole = enableConsole;
        cfg.flushImmediate = verbose;
        const DWORD len = GetEnvironmentVariableA("STORMBREAKER_ARTIFACT_DIR", g_artifactLogDirectory, static_cast<DWORD>(sizeof(g_artifactLogDirectory)));
        if (len > 0 && len < sizeof(g_artifactLogDirectory)) cfg.logDirectory = g_artifactLogDirectory;
        if (!Logger::GetInstance().Initialize(cfg)) { ReleaseOwnedConsoleIfAny(); return false; }
        loggerStartedHere = true;
    }

    struct InitFailureCleanup {
        bool active = true, shutdownLogger = false;
        ~InitFailureCleanup() noexcept {
            if (!active) return;
            if (shutdownLogger) Logger::GetInstance().Shutdown();
            ReleaseOwnedConsoleIfAny();
        }
    } initCleanup{true, loggerStartedHere};

    Logger::GetInstance().LogInfo("初始化StormBreaker基础系统...");
    const bool stormOk = InitializeStormOffsets();
    Logger::GetInstance().LogInfo("Storm偏移初始化: %s", stormOk ? "成功" : "失败");
    if (!stormOk) { Logger::GetInstance().LogError("当前 Storm.dll 不是已验证的 Warcraft III 1.27a，拒绝初始化内存接管"); return false; }

    MemoryPool::SetLatencyTrackingEnabled(enableTelemetry);
    if (!MemoryPool::Initialize()) { Logger::GetInstance().LogError("内存池初始化失败"); return false; }

    MemorySafetyConfig safetyCfg = MemorySafety::GetDefaultConfig();
    if (!enableSafety) {
        safetyCfg.enableTracking = safetyCfg.enableValidation = safetyCfg.enableDeferredFree =
            safetyCfg.enableLeakDetection = safetyCfg.enableCorruptionDetection = false;
    }
    if (!MemorySafety::GetInstance().Initialize(safetyCfg)) {
        Logger::GetInstance().LogError("内存安全系统初始化失败");
        MemoryPool::Shutdown();
        return false;
    }
    StormHook::SetRuntimeStatsEnabled(enableTelemetry);
    if (!StormHook::Initialize()) {
        Logger::GetInstance().LogError("StormHook系统初始化失败");
        MemorySafety::GetInstance().Shutdown();
        MemoryPool::Shutdown();
        return false;
    }
    if (!StormBreaker::LeakProfiler::StartFromEnvironment()) {
        Logger::GetInstance().LogError("LeakProfiler初始化失败");
        StormHook::Shutdown();
        MemorySafety::GetInstance().Shutdown();
        MemoryPool::Shutdown();
        return false;
    }
    if (enableTelemetry) {
        StormBreaker::Telemetry::SetSnapshotProvider(&PublishTelemetrySnapshot);
        if (!StormBreaker::Telemetry::Start()) {
            Logger::GetInstance().LogError("遥测输出初始化失败");
            StormBreaker::Telemetry::SetSnapshotProvider(nullptr);
            StormBreaker::LeakProfiler::Stop();
            StormHook::Shutdown();
            MemorySafety::GetInstance().Shutdown();
            MemoryPool::Shutdown();
            return false;
        }
        g_telemetryStarted.store(true, std::memory_order_release);
        PublishTelemetrySnapshot();
    } else {
        Logger::GetInstance().LogInfo("metrics 与详细延迟统计默认关闭，可用 STORMBREAKER_TELEMETRY=1 启用");
    }
    Logger::GetInstance().LogInfo("LeakProfiler模式: %s", StormBreaker::LeakProfiler::ModeName(StormBreaker::LeakProfiler::GetMode()));
    Logger::GetInstance().LogInfo("StormBreaker基础系统初始化完成");
    initCleanup.active = false;
    return true;
}

namespace {
void ShutdownStormBreakerLocked() {
    Logger::GetInstance().LogInfo("关闭StormBreaker系统...");
    const size_t liveBlocks = StormHook::GetManagedBlockCount();
    const uint64_t livePoolBytes = MemoryPool::GetExtendedStats().requestedLiveBytes;
    if (g_hooksInstalled.load(std::memory_order_acquire) && (liveBlocks != 0 || livePoolBytes != 0)) {
        Logger::GetInstance().LogWarning("拒绝关闭：仍有 %zu 个托管块、%llu 字节池内存，必须保持 Hook 与后端存活",
                                         liveBlocks, static_cast<unsigned long long>(livePoolBytes));
        return;
    }
    if (g_hooksInstalled.load(std::memory_order_acquire) && !UninstallStormHooks()) {
        Logger::GetInstance().LogError("拒绝关闭：Detours 未完整卸载，保留 Hook 与内存池");
        return;
    }
    if (!StopControlPanel()) { Logger::GetInstance().LogError("拒绝继续关闭：控制面板线程仍可能读取 Hook 与内存池"); return; }
    if (!StopMemoryMonitoring()) { Logger::GetInstance().LogError("拒绝继续关闭：内存监控线程仍可能访问后端"); return; }
    if (g_telemetryStarted.load(std::memory_order_acquire)) {
        PublishTelemetrySnapshot();
        if (!StormBreaker::Telemetry::Stop()) { Logger::GetInstance().LogError("拒绝继续关闭：遥测线程仍可能访问后端"); return; }
        g_telemetryStarted.store(false, std::memory_order_release);
        StormBreaker::Telemetry::SetSnapshotProvider(nullptr);
    }
    StormBreaker::LeakProfiler::Stop();
    StormHook::Shutdown();
    MemorySafety::GetInstance().Shutdown();
    MemoryPool::Shutdown();
    g_systemInitialized.store(false, std::memory_order_release);
    g_processAttachStarted.store(false, std::memory_order_release);
    Logger::GetInstance().LogInfo("StormBreaker系统已关闭");
    Logger::GetInstance().Shutdown();
    ReleaseOwnedConsoleIfAny();
}

bool RunLargeHookTransaction(bool attach) noexcept {
    struct HookSpec { PVOID* target; PVOID hook; const char* name; };
    const HookSpec hooks[] = {
        {&reinterpret_cast<PVOID&>(g_origStormAlloc), reinterpret_cast<PVOID>(Hooked_Storm_MemAlloc), "401 SMemAlloc"},
        {&reinterpret_cast<PVOID&>(g_origStormFree), reinterpret_cast<PVOID>(Hooked_Storm_MemFree), "403 SMemFree"},
        {&reinterpret_cast<PVOID&>(g_origStormGetSize), reinterpret_cast<PVOID>(Hooked_Storm_MemGetSize), "404 SMemGetSize"},
        {&reinterpret_cast<PVOID&>(g_origStormReAlloc), reinterpret_cast<PVOID>(Hooked_Storm_MemReAlloc), "405 SMemReAlloc"},
    };
    const char* op = attach ? "DetourAttach" : "DetourDetach";
    StormBreaker::DetourThreadScope threads;
    LONG res = threads.Ready();
    if (res != NO_ERROR) { Logger::GetInstance().LogError("大块Hook无法保护进程线程: %ld", res); return false; }
    if ((res = DetourTransactionBegin()) != NO_ERROR) { Logger::GetInstance().LogError("大块Hook DetourTransactionBegin失败: %ld", res); return false; }
    if ((res = DetourUpdateThread(GetCurrentThread())) != NO_ERROR) {
        Logger::GetInstance().LogError("大块Hook DetourUpdateThread失败: %ld", res);
        DetourTransactionAbort();
        return false;
    }
    bool ok = true;
    for (const auto& e : hooks) {
        const LONG hr = attach ? DetourAttach(e.target, e.hook) : DetourDetach(e.target, e.hook);
        if (hr != NO_ERROR) { Logger::GetInstance().LogError("%s(%s)失败: %ld", op, e.name, hr); ok = false; break; }
    }
    if (ok) {
        const LONG rr = attach ? StormNativeSmallRepair::Attach() : StormNativeSmallRepair::Detach();
        if (rr != NO_ERROR) { Logger::GetInstance().LogError("%s(StormHeap_AllocPage native repair)失败: %ld", op, rr); ok = false; }
    }
    if (!ok) { DetourTransactionAbort(); return false; }
    if ((res = threads.Commit()) != NO_ERROR) { Logger::GetInstance().LogError("大块Hook Detours事务提交失败: %ld", res); return false; }
    return true;
}
} // namespace

void ShutdownStormBreaker() { std::lock_guard<std::mutex> lock(g_lifecycleMutex); ShutdownStormBreakerLocked(); }

bool InstallStormHooks() {
    Logger::GetInstance().LogInfo("安装Storm Hook...");
    if (g_hooksInstalled.load(std::memory_order_acquire)) return true;
    HMODULE storm = GetModuleHandleA("Storm.dll");
    StormApi::ResolvedApi verified{};
    wchar_t failure[256]{};
    if (!storm || !StormVersionProfile::ResolveVerified127a(storm, &verified, failure, ARRAYSIZE(failure))) {
        Logger::GetInstance().LogError("大块Hook版本校验失败；保持原生Storm不变: %ls", failure);
        return false;
    }
    if (!StormNativeSmallRepair::Configure(verified)) {
        Logger::GetInstance().LogError("STORMBREAKER_NATIVE_SMALL_REPAIR 配置无效或 Storm 内部函数校验失败");
        return false;
    }
    StormHook::ConfigureNativeMemoryFlags(verified.debugMemoryEnabled, verified.protectMemoryEnabled);
    g_origStormAlloc = reinterpret_cast<Storm_MemAlloc_t>(verified.alloc);
    g_origStormFree = reinterpret_cast<Storm_MemFree_t>(verified.free);
    g_origStormGetSize = reinterpret_cast<Storm_MemGetSize_t>(verified.getSize);
    g_origStormReAlloc = reinterpret_cast<Storm_MemReAlloc_t>(verified.reAlloc);
    if (!RunLargeHookTransaction(true)) {
        g_origStormAlloc = nullptr; g_origStormFree = nullptr; g_origStormGetSize = nullptr; g_origStormReAlloc = nullptr;
        StormHook::ConfigureNativeMemoryFlags(nullptr, nullptr);
        StormNativeSmallRepair::Reset();
        return false;
    }
    g_hooksInstalled.store(true, std::memory_order_release);
    Logger::GetInstance().LogInfo("Storm大块Hook安装成功: ordinals 401/403/404/405, threshold=0x%zX, native-small-repair=%s",
                                  StormHook::GetLargeBlockThreshold(), StormNativeSmallRepair::GetModeName());
    PublishTelemetrySnapshot();
    return true;
}

bool UninstallStormHooks() {
    if (!g_hooksInstalled.load(std::memory_order_acquire)) return true;
#if STORMBREAKER_PINNED_RUNTIME
    Logger::GetInstance().LogWarning("Pinned runtime refuses large-hook detachment; hooks remain installed");
    return false;
#else
    if (!RunLargeHookTransaction(false)) {
        Logger::GetInstance().LogError("大块Hook未完整卸载；保留trampoline、Hook和内存池");
        return false;
    }
    g_hooksInstalled.store(false, std::memory_order_release);
    StormNativeSmallRepair::SetMode(StormNativeSmallRepair::Mode::Off);
    PublishTelemetrySnapshot();
    return true;
#endif
}

namespace {
static std::mutex g_memoryMonitorMutex;
static MemoryMonitor* g_memoryMonitor = nullptr;
} // namespace

bool StartMemoryMonitoring() {
    std::lock_guard<std::mutex> lock(g_memoryMonitorMutex);
    Logger::GetInstance().LogInfo("启动内存监控...");
    bool createdHere = false;
    auto cleanup = [&]() {
        if (createdHere && g_memoryMonitor && !g_memoryMonitor->IsMonitoring()) {
            delete g_memoryMonitor; g_memoryMonitor = nullptr;
        }
    };
    try {
        if (!g_memoryMonitor) { g_memoryMonitor = new (std::nothrow) MemoryMonitor(); createdHere = g_memoryMonitor != nullptr; }
        if (!g_memoryMonitor) { Logger::GetInstance().LogWarning("内存监控器分配失败"); return false; }
        g_memoryMonitor->StartMonitoring(5000);
        if (!g_memoryMonitor->IsMonitoring()) { cleanup(); return false; }
        Logger::GetInstance().LogInfo("内存监控启动成功");
        return true;
    } catch (const std::exception& e) {
        cleanup();
        Logger::GetInstance().LogWarning("内存监控启动失败: %s", e.what());
        return false;
    } catch (...) {
        cleanup();
        Logger::GetInstance().LogWarning("内存监控启动失败: 未知异常");
        return false;
    }
}

bool StopMemoryMonitoring() {
    std::lock_guard<std::mutex> lock(g_memoryMonitorMutex);
    Logger::GetInstance().LogInfo("停止内存监控...");
    try {
        if (g_memoryMonitor) {
            if (!g_memoryMonitor->StopMonitoring()) return false;
            delete g_memoryMonitor; g_memoryMonitor = nullptr;
        }
        Logger::GetInstance().LogInfo("内存监控已停止");
        return true;
    } catch (...) {
        Logger::GetInstance().LogWarning("停止内存监控时发生异常");
        return false;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, LPVOID lpReserved) {
    if (dwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        if (!PinModuleUntilProcessExit()) return FALSE;
        if (!g_processAttachStarted.exchange(true, std::memory_order_acq_rel)) {
            HANDLE initThread = CreateThread(nullptr, 0, StormBreakerWorkerThread, nullptr, 0, nullptr);
            if (!initThread) {
                g_processAttachStarted.store(false, std::memory_order_release);
                OutputDebugStringA("StormBreaker: 无法创建初始化线程\n");
                return FALSE;
            }
            CloseHandle(initThread);
        }
    } else if (dwReason == DLL_PROCESS_DETACH) {
        OutputDebugStringA(lpReserved != nullptr
            ? "StormBreaker: process exit; hooks and pools left for OS reclaim\n"
            : "StormBreaker: unexpected explicit detach; no teardown under loader lock\n");
    }
    return TRUE;
}

namespace StormBreaker {
bool AreHooksInstalled() { return g_hooksInstalled.load(std::memory_order_acquire); }
} // namespace StormBreaker

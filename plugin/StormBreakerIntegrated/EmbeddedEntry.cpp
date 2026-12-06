// Keep upstream initialization, version guards and pinned lifetime intact.
// Its entry point is called explicitly only when memory optimization is enabled.
#define DllMain StormBreakerEmbeddedEntry
#define STORMBREAKER_EMBEDDED_SETTINGS 1
#include "../StormBreaker/StormMemPoolFix/dllmain.cpp"

namespace {
using namespace StormBreaker;
struct RuntimeSnapshot {
    std::vector<std::pair<std::string,std::optional<std::string>>> environment;
    StormNativeSmallRepair::Mode repair=StormNativeSmallRepair::GetMode();
    LeakProfiler::Mode profiler=LeakProfiler::GetMode();
    bool profilerWriter=LeakProfiler::GetHealthSnapshot().writerRunning;
    bool telemetry=Telemetry::IsRunning(),latency=MemoryPool::IsLatencyTrackingEnabled(),stats=StormHook::IsRuntimeStatsEnabled();
    LoggerConfig logger=Logger::GetInstance().GetConfig();
    bool monitor=g_memoryMonitor&&g_memoryMonitor->IsMonitoring(),console=logger.enableConsole;
    HWND consoleWindow=GetConsoleWindow();
    bool consoleVisible=consoleWindow&&IsWindowVisible(consoleWindow);
    MemorySafetyConfig safety=MemorySafety::GetInstance().GetConfig();
    explicit RuntimeSnapshot(const StormBreakerSettings& settings){
        for(const auto& value:settings.Environment()){
            SetLastError(ERROR_SUCCESS);DWORD size=GetEnvironmentVariableA(value.first.c_str(),nullptr,0);
            if(!size){if(GetLastError()!=ERROR_ENVVAR_NOT_FOUND&&GetLastError()!=ERROR_SUCCESS)throw std::runtime_error("Cannot snapshot runtime environment");
                environment.emplace_back(value.first,GetLastError()==ERROR_ENVVAR_NOT_FOUND?std::nullopt:std::optional<std::string>(""));continue;}
            std::vector<char> buffer(size);if(GetEnvironmentVariableA(value.first.c_str(),buffer.data(),size)>=size)throw std::runtime_error("Runtime environment changed while snapshotting");
            environment.emplace_back(value.first,std::string(buffer.data()));
        }
    }
};
#ifdef STORMBREAKER_RUNTIME_TESTING
bool g_forceRuntimeRollbackFailure=false;
#endif
bool ApplyRuntimeSettings(){
    StormBreakerSettings requested;unsigned version=0;
    {std::lock_guard<std::mutex> lock(g_runtimeSettingsMutex);if(!g_runtimeSettings)return true;requested=std::move(*g_runtimeSettings);g_runtimeSettings.reset();version=g_runtimeSettingsVersion;}
    bool ok=false,restored=true,irreversible=false;
    std::optional<RuntimeSnapshot> before;
    bool telemetryTouched=false,telemetryStopFailed=false,profilerTouched=false,monitorTouched=false,monitorStopFailed=false;
    try {
        before.emplace(requested);
        // All fallible workers are prepared before publishing instrumentation or
        // changing tracking (which can discard records and cannot be undone).
        const auto apply=[&]()->bool{
            for(const auto& value:requested.Environment())if(!SetEnvironmentVariableA(value.first.c_str(),value.second.c_str()))return false;
            const auto repair=requested.nativeSmallRepair=="off"?StormNativeSmallRepair::Mode::Off:requested.nativeSmallRepair=="coalesce"?StormNativeSmallRepair::Mode::Coalesce:StormNativeSmallRepair::Mode::Search;
            if(repair!=before->repair&&!StormNativeSmallRepair::SetMode(repair))return false;
            if(requested.telemetry!=before->telemetry){
                telemetryTouched=true;
                if(requested.telemetry){
                    Telemetry::SetSnapshotProvider(&PublishTelemetrySnapshot);
                    if(!Telemetry::Start())return false;
                    g_telemetryStarted.store(true,std::memory_order_release);PublishTelemetrySnapshot();
                }else{
                    if(!Telemetry::Stop()){telemetryStopFailed=true;return false;}
                    g_telemetryStarted.store(false,std::memory_order_release);Telemetry::SetSnapshotProvider(nullptr);
                }
            }
            const auto profiler=requested.profiler=="full"?LeakProfiler::Mode::Full:requested.profiler=="sampled"?LeakProfiler::Mode::Sampled:LeakProfiler::Mode::Off;
            if(profiler!=before->profiler){profilerTouched=true;if(!LeakProfiler::Reconfigure(profiler))return false;}
            if(requested.memoryMonitor!=before->monitor){monitorTouched=true;
                if(requested.memoryMonitor){if(!StartMemoryMonitoring())return false;}
                else if(!StopMemoryMonitoring()){monitorStopFailed=true;return false;}}
            const bool verbose=requested.verboseLogs;
            Logger::GetInstance().SetMinLevel(verbose?LogLevel::Debug:(before->logger.minLevel==LogLevel::Debug?LogLevel::Info:before->logger.minLevel));
            Logger::GetInstance().EnableDebugOutput(verbose);
            Logger::GetInstance().SetFlushImmediate(verbose);
            if(!requested.disableDebugConsole){CreateConsole();if(g_runtimeOwnConsole&&GetConsoleWindow())ShowWindow(GetConsoleWindow(),SW_SHOWNA);}
            Logger::GetInstance().EnableConsoleOutput(!requested.disableDebugConsole);
            if(requested.disableDebugConsole&&g_runtimeOwnConsole&&GetConsoleWindow())ShowWindow(GetConsoleWindow(),SW_HIDE);
            MemoryPool::SetLatencyTrackingEnabled(requested.telemetry);StormHook::SetRuntimeStatsEnabled(requested.telemetry);
            auto safety=MemorySafety::GetDefaultConfig();
            if(!(requested.memorySafety||verbose))safety.enableTracking=safety.enableValidation=safety.enableDeferredFree=safety.enableLeakDetection=safety.enableCorruptionDetection=false;
            // No fallible operations follow this final publication. An exception
            // here cannot promise restoration of discarded tracking records.
            irreversible=true;MemorySafety::GetInstance().SetConfig(safety);
            return true;
        };
        ok=apply();
    }catch(...){ok=false;}
    if(!ok&&before){
        const auto attempt=[&](auto action){try{if(!action())restored=false;}catch(...){restored=false;}};
        if(monitorTouched)attempt([&]{if(monitorStopFailed)return false;return before->monitor?StartMemoryMonitoring():StopMemoryMonitoring();});
        if(profilerTouched)attempt([&]{
            if(!before->profilerWriter){LeakProfiler::Stop();return !LeakProfiler::GetHealthSnapshot().writerRunning&&LeakProfiler::GetMode()==before->profiler;}
            return LeakProfiler::Reconfigure(before->profiler);
        });
        if(telemetryTouched)attempt([&]{
            // A timed-out stop has an uncertain worker lifetime; keep ownership
            // and demand restart rather than racing a writer that may exit later.
            if(telemetryStopFailed)return false;
            if(before->telemetry)return false; // restarting a stopped writer would truncate its previous output
            if(!Telemetry::Stop())return false;
            Telemetry::SetSnapshotProvider(nullptr);g_telemetryStarted.store(false,std::memory_order_release);return true;
        });
        attempt([&]{return StormNativeSmallRepair::GetMode()==before->repair||StormNativeSmallRepair::SetMode(before->repair);});
        for(const auto& value:before->environment)attempt([&]{return SetEnvironmentVariableA(value.first.c_str(),value.second?value.second->c_str():nullptr)!=FALSE;});
        attempt([&]{
            MemoryPool::SetLatencyTrackingEnabled(before->latency);
            StormHook::SetRuntimeStatsEnabled(before->stats);
            Logger::GetInstance().SetMinLevel(before->logger.minLevel);
            Logger::GetInstance().EnableDebugOutput(before->logger.enableDebugOutput);
            Logger::GetInstance().SetFlushImmediate(before->logger.flushImmediate);
            Logger::GetInstance().EnableConsoleOutput(before->console);
            return true;
        });
        attempt([&]{
            const auto console=GetConsoleWindow();if(console!=before->consoleWindow)return false;
            if(g_runtimeOwnConsole&&console)ShowWindow(console,before->consoleVisible?SW_SHOWNA:SW_HIDE);return true;
        });
        if(irreversible){attempt([&]{MemorySafety::GetInstance().SetConfig(before->safety);return true;});restored=false;}
#ifdef STORMBREAKER_RUNTIME_TESTING
        if(g_forceRuntimeRollbackFailure)restored=false;
#endif
    }
    const unsigned state=ok?1u:restored?3u:4u;
    {std::lock_guard<std::mutex> lock(g_runtimeSettingsMutex);if(state==4||version==g_runtimeSettingsVersion)g_runtimeSettingsState.store(state,std::memory_order_release);}
    Logger::GetInstance().LogInfo(ok?"Runtime settings applied":restored?"Runtime settings rejected; previous settings restored":"Runtime settings could not be fully restored; restart required");
    return ok;
}
}
namespace StormBreakerRuntime {
bool Reload(const StormBreakerSettings& settings){
    auto candidate=settings;
    std::lock_guard<std::mutex> lock(g_runtimeSettingsMutex);
    const auto state=g_runtimeSettingsState.load(std::memory_order_acquire);
    if(!g_systemInitialized.load(std::memory_order_acquire)||!g_runtimeSettingsEvent||g_runtimeStopping||state==0||state==2||state==4)return false;
    g_runtimeSettings=std::move(candidate);++g_runtimeSettingsVersion;
    g_runtimeSettingsState.store(2,std::memory_order_release);
    if(!SetEvent(g_runtimeSettingsEvent)){g_runtimeSettings.reset();g_runtimeSettingsState.store(3,std::memory_order_release);return false;}
    return true;
}
unsigned Status(){return g_runtimeSettingsState.load(std::memory_order_acquire);}
}

// Exercise the real background settings path without running DllMain or game hooks.
#define STORMBREAKER_RUNTIME_TESTING
#include <new>
#include <cstdlib>
static thread_local bool g_failNextAllocation=false;
void* operator new(std::size_t n){if(g_failNextAllocation){g_failNextAllocation=false;throw std::bad_alloc();}if(auto p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete(void* p) noexcept{std::free(p);}
void operator delete[](void* p) noexcept{std::free(p);}
void operator delete(void* p,std::size_t) noexcept{std::free(p);}
void operator delete[](void* p,std::size_t) noexcept{std::free(p);}
#include "../../plugin/StormBreakerIntegrated/EmbeddedEntry.cpp"
#include <iostream>
#include <filesystem>
#include <string>
#include <thread>
static DWORD WINAPI ClearTrackingWorker(void*){MemorySafety::GetInstance().ClearAllTracking();return 0;}
int main(){
    int failures=0;auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    auto logging=Logger::GetDefaultConfig();logging.enableConsole= logging.enableFile=logging.enableDebugOutput=false;
    if(!Logger::GetInstance().Initialize(logging))return 2;
    auto safety=MemorySafety::GetDefaultConfig();safety.enableTracking=safety.enableValidation=safety.enableDeferredFree=safety.enableLeakDetection=safety.enableCorruptionDetection=false;
    if(!MemorySafety::GetInstance().Initialize(safety))return 2;
    const auto directory=std::filesystem::current_path()/L"artifacts/tests/stormbreaker-runtime/telemetry";
    SetEnvironmentVariableW(L"STORMBREAKER_ARTIFACT_DIR",directory.c_str());
    g_systemInitialized=true;g_runtimeSettingsEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    StormBreakerSettings requested;requested.nativeSmallRepair="off";requested.disableDebugConsole=true;
    for(int i=0;i<3;++i){
        requested.telemetry=true;
        check(StormBreakerRuntime::Reload(requested)&&ApplyRuntimeSettings()&&StormBreakerRuntime::Status()==1&&StormBreaker::Telemetry::IsRunning()&&g_telemetryStarted,
            "telemetry hot enable starts the actual writer and snapshot provider");
        // Provide a live writer even on the buggy baseline so the disable test is independent.
        if(!StormBreaker::Telemetry::IsRunning())g_telemetryStarted=StormBreaker::Telemetry::Start(directory.c_str());
        const std::filesystem::path output=StormBreaker::Telemetry::GetOutputPath();
        requested.telemetry=false;
        check(StormBreakerRuntime::Reload(requested)&&ApplyRuntimeSettings()&&StormBreakerRuntime::Status()==1&&!StormBreaker::Telemetry::IsRunning()&&!g_telemetryStarted,
            "telemetry hot disable joins the writer and clears snapshot ownership");
        StormBreaker::Telemetry::Stop();g_telemetryStarted=false;
        check(std::filesystem::exists(output)&&std::filesystem::file_size(output)>0,"telemetry writer emitted a metrics record before shutdown");
    }
    const auto blocked=directory/L"blocked";{auto file=CreateFileW(blocked.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
    const auto oldSafety=MemorySafety::GetInstance().GetConfig();
    char oldInterval[64]{};GetEnvironmentVariableA("STORMBREAKER_CONTROL_PANEL_INTERVAL_SECONDS",oldInterval,64);
    SetEnvironmentVariableW(L"STORMBREAKER_ARTIFACT_DIR",blocked.c_str());requested.telemetry=true;requested.memorySafety=true;requested.controlPanelIntervalSeconds=123;
    check(StormBreakerRuntime::Reload(requested)&&!ApplyRuntimeSettings()&&StormBreakerRuntime::Status()==3&&!StormBreaker::Telemetry::IsRunning()&&!g_telemetryStarted,
        "telemetry writer startup failure reports failure instead of successful hot reload");
    char interval[64]{};GetEnvironmentVariableA("STORMBREAKER_CONTROL_PANEL_INTERVAL_SECONDS",interval,64);
    check(MemorySafety::GetInstance().GetConfig().enableTracking==oldSafety.enableTracking&&strcmp(interval,oldInterval)==0&&
        !MemoryPool::IsLatencyTrackingEnabled(),"failed background update rolls back memory tracking, interval and latency instrumentation");
    requested.telemetry=false;requested.memorySafety=false;requested.controlPanelIntervalSeconds=61;
    check(StormBreakerRuntime::Reload(requested)&&ApplyRuntimeSettings()&&StormBreakerRuntime::Status()==1,"a fully restored failure accepts a corrected retry");
    requested.memoryMonitor=true;
    check(StormBreakerRuntime::Reload(requested)&&ApplyRuntimeSettings()&&g_memoryMonitor&&g_memoryMonitor->IsMonitoring(),"memory monitor enable confirms the actual worker started");
    requested.memoryMonitor=false;
    check(StormBreakerRuntime::Reload(requested)&&ApplyRuntimeSettings()&&!g_memoryMonitor,"memory monitor disable joins and releases its owned worker");
    SetEnvironmentVariableA("STORMBREAKER_CONTROL_PANEL_INTERVAL_SECONDS",nullptr);
    requested.telemetry=true;requested.controlPanelIntervalSeconds=124;
    check(StormBreakerRuntime::Reload(requested)&&!ApplyRuntimeSettings()&&StormBreakerRuntime::Status()==3&&
        GetEnvironmentVariableA("STORMBREAKER_CONTROL_PANEL_INTERVAL_SECONDS",interval,64)==0&&GetLastError()==ERROR_ENVVAR_NOT_FOUND,
        "rollback restores an absent environment variable rather than fabricating a default");
    g_forceRuntimeRollbackFailure=true;
    check(StormBreakerRuntime::Reload(requested)&&!ApplyRuntimeSettings()&&StormBreakerRuntime::Status()==4,"incomplete rollback reports restart required");
    check(!StormBreakerRuntime::Reload(requested)&&StormBreakerRuntime::Status()==4,"restart-required state cannot be overwritten by another request");
    auto trackingConfig=MemorySafety::GetDefaultConfig();
    trackingConfig.enableTracking=true;trackingConfig.enableValidation=true;
    trackingConfig.enableDeferredFree=trackingConfig.enableLeakDetection=trackingConfig.enableCorruptionDetection=false;
    MemorySafety::GetInstance().SetConfig(trackingConfig);
    char sampleBlock[64]{};
    bool registerThrew=false,registerResult=true;
    g_failNextAllocation=true;
    try{registerResult=MemorySafety::GetInstance().RegisterMemoryBlock(sampleBlock,sampleBlock+16,16,"oom-register",1);}
    catch(const std::bad_alloc&){registerThrew=true;}
    g_failNextAllocation=false;
    HANDLE writer1=CreateThread(nullptr,0,ClearTrackingWorker,nullptr,0,nullptr);
    const DWORD wait1=writer1?WaitForSingleObject(writer1,500):WAIT_FAILED;
    if(writer1)CloseHandle(writer1);
    check(!registerThrew&&!registerResult&&wait1==WAIT_OBJECT_0,"block registration allocation failure returns cleanly and releases the exclusive tracking lock");
    if(wait1!=WAIT_OBJECT_0){std::cout.flush();ExitProcess(1);}
    check(MemorySafety::GetInstance().RegisterMemoryBlock(sampleBlock,sampleBlock+16,16,"oom-validate",1),"tracking recovers immediately after a failed registration allocation");
    bool validateThrew=false,validateResult=true;
    g_failNextAllocation=true;
    try{validateResult=MemorySafety::GetInstance().ValidateAllBlocks();}
    catch(const std::bad_alloc&){validateThrew=true;}
    g_failNextAllocation=false;
    HANDLE writer2=CreateThread(nullptr,0,ClearTrackingWorker,nullptr,0,nullptr);
    const DWORD wait2=writer2?WaitForSingleObject(writer2,500):WAIT_FAILED;
    if(writer2)CloseHandle(writer2);
    check(!validateThrew&&!validateResult&&wait2==WAIT_OBJECT_0,"block validation snapshot allocation failure returns cleanly and releases the shared tracking lock");
    if(wait2!=WAIT_OBJECT_0){std::cout.flush();ExitProcess(1);}
    trackingConfig.enableDeferredFree=true;trackingConfig.maxDeferredItems=0;
    MemorySafety::GetInstance().SetConfig(trackingConfig);
    MemorySafety::GetInstance().EnqueueDeferredFree(sampleBlock+16,16);
    check(MemorySafety::GetInstance().GetDeferredFreeQueueSize()==0,"zero maxDeferredItems processes deferred frees immediately without empty-vector front dereference");
    {
        const auto extBase=std::filesystem::absolute(directory)/L"r18_ext_tree"/L"nested";
        std::error_code extEc;
        std::filesystem::remove_all(std::filesystem::absolute(directory)/L"r18_ext_tree",extEc);
        const std::wstring extPrefixed=L"\\\\?\\"+extBase.wstring();
        const bool extStarted=StormBreaker::Telemetry::Start(extPrefixed.c_str());
        const std::filesystem::path extOut=StormBreaker::Telemetry::GetOutputPath();
        StormBreaker::Telemetry::Stop();
        check(extStarted&&std::filesystem::exists(extBase,extEc)&&!extOut.empty(),
            "Round 18 EnsureDirectoryTree creates nested directories under \\\\?\\ extended-length paths");
        std::filesystem::remove_all(std::filesystem::absolute(directory)/L"r18_ext_tree",extEc);
    }
    // NP-32: MemorySafety::SetConfig survives OOM while trimming deferred queue and maintains tracking/deferred publication order
    {
        auto cfg=MemorySafety::GetDefaultConfig();
        cfg.enableTracking=true;cfg.enableValidation=true;cfg.enableDeferredFree=true;
        cfg.enableLeakDetection=cfg.enableCorruptionDetection=false;
        cfg.maxDeferredItems=8;cfg.deferredTimeout=60000;
        MemorySafety::GetInstance().SetConfig(cfg);
        char deferredBuf[128]{};
        for(size_t i=0;i<4;++i){
            MemorySafety::GetInstance().RegisterMemoryBlock(deferredBuf+i*16,deferredBuf+i*16,8,"np32-trim",1);
            MemorySafety::GetInstance().EnqueueDeferredFree(deferredBuf+i*16,8);
        }
        const size_t queuedBefore=MemorySafety::GetInstance().GetDeferredFreeQueueSize();
        cfg.maxDeferredItems=1;
        bool setConfigThrew=false;
        g_failNextAllocation=true;
        try{MemorySafety::GetInstance().SetConfig(cfg);}
        catch(...){setConfigThrew=true;}
        g_failNextAllocation=false;
        const size_t queuedAfter=MemorySafety::GetInstance().GetDeferredFreeQueueSize();
        const auto appliedCfg=MemorySafety::GetInstance().GetConfig();

        std::atomic<bool> stopToggle{false};
        std::thread toggleWorker([&]{
            char buf[32]{};
            while(!stopToggle.load(std::memory_order_acquire)){
                MemorySafety::GetInstance().RegisterMemoryBlock(buf,buf,8,"np32-race",1);
                MemorySafety::GetInstance().EnqueueDeferredFree(buf,8);
                MemorySafety::GetInstance().TryUnregisterBlock(buf);
            }
        });
        for(int i=0;i<64;++i){
            const bool on=(i%2)==0;
            cfg.enableTracking=on;cfg.enableDeferredFree=on;cfg.maxDeferredItems=4;
            MemorySafety::GetInstance().SetConfig(cfg);
        }
        stopToggle.store(true,std::memory_order_release);
        toggleWorker.join();
        cfg.enableTracking=false;cfg.enableDeferredFree=false;
        MemorySafety::GetInstance().SetConfig(cfg);
        check(queuedBefore==4&&!setConfigThrew&&queuedAfter<=1&&appliedCfg.maxDeferredItems==1&&
              MemorySafety::GetInstance().GetDeferredFreeQueueSize()==0&&
              MemorySafety::GetInstance().GetStats().currentBlocks==0,
            "NP-32 MemorySafety::SetConfig handles trim OOM without throwing or leaking and orders tracking before deferred-free");
    }
    // NP-33: Logger::GetLogFilePath returns a thread-safe std::string copy under concurrent SetConfig
    {
        std::atomic<bool> stopLog{false};
        bool pathReadOk=true;
        std::thread reader([&]{
            while(!stopLog.load(std::memory_order_acquire)){
                const std::string p=Logger::GetInstance().GetLogFilePath();
                if(p.size()>32768){pathReadOk=false;}
            }
        });
        for(int i=0;i<64;++i){
            auto lc=Logger::GetDefaultConfig();
            lc.enableConsole=lc.enableFile=lc.enableDebugOutput=false;
            lc.logDirectory=(i%2==0)?"StormBreaker":"StormBreakerAlt";
            lc.logFileName=(i%2==0)?"StormMemory.log":"StormMemoryAlt.log";
            Logger::GetInstance().SetConfig(lc);
        }
        stopLog.store(true,std::memory_order_release);
        reader.join();
        const std::string finalPath=Logger::GetInstance().GetLogFilePath();
        check(pathReadOk&&finalPath.size()<=32768,
            "NP-33 Logger::GetLogFilePath returns a synchronized std::string copy safely under concurrent reconfiguration");
    }
    // NP-05: StartMemoryMonitoring preserves existing monitor on repeated start and StopMemoryMonitoring releases it cleanly
    {
        const bool stopIdle=StopMemoryMonitoring()&&g_memoryMonitor==nullptr;
        const bool firstStart=StartMemoryMonitoring();
        MemoryMonitor* const firstMonitor=g_memoryMonitor;
        const bool secondStart=StartMemoryMonitoring();
        const bool sameMonitor=firstStart&&secondStart&&firstMonitor!=nullptr&&
            g_memoryMonitor==firstMonitor&&g_memoryMonitor->IsMonitoring();
        const bool stopped=StopMemoryMonitoring()&&g_memoryMonitor==nullptr;
        check(stopIdle&&sameMonitor&&stopped,
            "NP-05 StartMemoryMonitoring preserves existing monitor on re-entry and StopMemoryMonitoring releases it cleanly");
    }
    // NP-07: Telemetry and LeakProfiler serialize concurrent Stop/Start/Reconfigure calls cleanly
    {
        SetEnvironmentVariableW(L"STORMBREAKER_ARTIFACT_DIR",directory.c_str());
        bool telemetryRaceOk=true;
        for(int iter=0;iter<4&&telemetryRaceOk;++iter){
            if(!StormBreaker::Telemetry::Start(directory.c_str())){telemetryRaceOk=false;break;}
            std::atomic<int> ready{0};std::atomic<bool> go{false};
            std::thread s1([&]{ready.fetch_add(1,std::memory_order_acq_rel);while(!go.load(std::memory_order_acquire)){}StormBreaker::Telemetry::Stop();});
            std::thread s2([&]{ready.fetch_add(1,std::memory_order_acq_rel);while(!go.load(std::memory_order_acquire)){}StormBreaker::Telemetry::Stop();});
            std::thread r1([&]{ready.fetch_add(1,std::memory_order_acq_rel);while(!go.load(std::memory_order_acquire)){}StormBreaker::Telemetry::Start(directory.c_str());});
            while(ready.load(std::memory_order_acquire)<3){}
            go.store(true,std::memory_order_release);
            s1.join();s2.join();r1.join();
            if(!StormBreaker::Telemetry::Stop()||StormBreaker::Telemetry::IsRunning()){telemetryRaceOk=false;}
        }
        bool profilerRaceOk=true;
        for(int iter=0;iter<4&&profilerRaceOk;++iter){
            if(!StormBreaker::LeakProfiler::Start(StormBreaker::LeakProfiler::Mode::Sampled,directory.c_str())){profilerRaceOk=false;break;}
            std::atomic<int> ready{0};std::atomic<bool> go{false};
            std::thread s1([&]{ready.fetch_add(1,std::memory_order_acq_rel);while(!go.load(std::memory_order_acquire)){}StormBreaker::LeakProfiler::Stop();});
            std::thread s2([&]{ready.fetch_add(1,std::memory_order_acq_rel);while(!go.load(std::memory_order_acquire)){}StormBreaker::LeakProfiler::Stop();});
            std::thread r1([&]{ready.fetch_add(1,std::memory_order_acq_rel);while(!go.load(std::memory_order_acquire)){}StormBreaker::LeakProfiler::Reconfigure(StormBreaker::LeakProfiler::Mode::Full);});
            while(ready.load(std::memory_order_acquire)<3){}
            go.store(true,std::memory_order_release);
            s1.join();s2.join();r1.join();
            StormBreaker::LeakProfiler::Stop();
            const auto health=StormBreaker::LeakProfiler::GetHealthSnapshot();
            if(health.writerRunning||health.mode!=StormBreaker::LeakProfiler::Mode::Off){profilerRaceOk=false;}
        }
        check(telemetryRaceOk&&profilerRaceOk,
            "NP-07 Telemetry and LeakProfiler serialize concurrent Stop/Start/Reconfigure without double-close or ring UAF");
    }
    // NP-08: Reload rejects state==0 and succeeds immediately once StartControlPanel completes prior to g_systemInitialized publication
    {
        g_runtimeSettingsState.store(0,std::memory_order_release);
        const bool rejectedStateZero=!StormBreakerRuntime::Reload(requested);
        CloseHandle(g_runtimeSettingsEvent);g_runtimeSettingsEvent=nullptr;
        SetEnvironmentVariableA("STORMBREAKER_DISABLE_CONTROL_PANEL","1");
        g_forceRuntimeRollbackFailure=false;
        g_runtimeSettingsState.store(1,std::memory_order_release);
        g_systemInitialized.store(false,std::memory_order_release);
        const bool panelStarted=StartControlPanel();
        const bool rejectedBeforeReady=!StormBreakerRuntime::Reload(requested);
        g_systemInitialized.store(true,std::memory_order_release);
        StormBreakerSettings cleanReq;cleanReq.nativeSmallRepair="off";cleanReq.disableControlPanel=true;cleanReq.disableDebugConsole=true;cleanReq.telemetry=false;cleanReq.memoryMonitor=false;
        const bool acceptedAfterReady=StormBreakerRuntime::Reload(cleanReq);
        for(int wait=0;wait<100&&StormBreakerRuntime::Status()==2;++wait){Sleep(10);}
        const bool appliedOk=StormBreakerRuntime::Status()==1;
        const bool panelStopped=StopControlPanel()&&g_runtimeSettingsEvent==nullptr&&g_controlPanelThread==nullptr;
        check(rejectedStateZero&&panelStarted&&rejectedBeforeReady&&acceptedAfterReady&&appliedOk&&panelStopped,
            "NP-08 StartControlPanel precedes g_systemInitialized publication and Reload enforces readiness and state==0 guards");
    }
    // PP-04/PP-05: Fast-path control flags (IsRuntimeStatsEnabledFast / LeakProfiler::IsEnabledFast) and relaxed NativeSmallRepair stats stay coherent across live toggles
    {
        StormHook::SetRuntimeStatsEnabled(false);
        const bool statsOffSync=!StormHook::IsRuntimeStatsEnabled()&&!StormHook::IsRuntimeStatsEnabledFast();
        StormHook::SetRuntimeStatsEnabled(true);
        const bool statsOnSync=StormHook::IsRuntimeStatsEnabled()&&StormHook::IsRuntimeStatsEnabledFast();
        StormHook::SetRuntimeStatsEnabled(false);
        const bool statsRestored=!StormHook::IsRuntimeStatsEnabled()&&!StormHook::IsRuntimeStatsEnabledFast();

        const bool profOff0=!StormBreaker::LeakProfiler::IsEnabled()&&!StormBreaker::LeakProfiler::IsEnabledFast();
        const bool profStart=StormBreaker::LeakProfiler::Start(StormBreaker::LeakProfiler::Mode::Sampled,directory.c_str());
        const bool profOn1=profStart&&StormBreaker::LeakProfiler::IsEnabled()&&StormBreaker::LeakProfiler::IsEnabledFast();
        const bool profFull=profStart&&StormBreaker::LeakProfiler::Reconfigure(StormBreaker::LeakProfiler::Mode::Full);
        const bool profOn2=profFull&&StormBreaker::LeakProfiler::IsEnabled()&&StormBreaker::LeakProfiler::IsEnabledFast();
        StormBreaker::LeakProfiler::Stop();
        const bool profOff1=!StormBreaker::LeakProfiler::IsEnabled()&&!StormBreaker::LeakProfiler::IsEnabledFast();

        const auto repairStats=StormNativeSmallRepair::GetRuntimeStats();
        const bool repairStatsClean=repairStats.calls==0&&repairStats.bypasses==0&&
            repairStats.promotions==0&&repairStats.rebuilds==0&&repairStats.invalidArenaSkips==0;
        volatile uint32_t mockDebugFlag=0,mockProtectFlag=0;
        StormHook::ConfigureNativeMemoryFlags(&mockDebugFlag,&mockProtectFlag);
        mockDebugFlag=1u;
        StormHook::ConfigureNativeMemoryFlags(&mockDebugFlag,&mockProtectFlag);
        mockDebugFlag=0u;
        StormHook::ConfigureNativeMemoryFlags(&mockDebugFlag,nullptr);
        StormHook::ConfigureNativeMemoryFlags(nullptr,nullptr);
        check(statsOffSync&&statsOnSync&&statsRestored&&profOff0&&profOn1&&profOn2&&profOff1&&repairStatsClean,
            "PP-04/PP-05/R-10 fast-path telemetry/profiler/native-memory flags stay coherent across live toggles and relaxed NativeSmallRepair stats read cleanly");
    }
    MemorySafety::GetInstance().Shutdown();
    return failures?1:0;
}

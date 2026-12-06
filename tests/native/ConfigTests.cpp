#include "../../dllloader/dllloader/dllmain.cpp"
#include "../../dllloader/dllloader/SmartCastSyntheticInput.h"
#include "../../dllloader/dllloader/WarcraftTextInput.h"
#include <iostream>
namespace MapFileCapture { const char* Initialize() { return nullptr; } void RequestStop() {} }
static LanBroadcastSettings lanBroadcastSeen;
namespace LanBroadcastBridge { const char* Initialize(const LanBroadcastSettings& s) { lanBroadcastSeen = s; return nullptr; } void UpdateConfig(const LanBroadcastSettings& s) { lanBroadcastSeen = s; } void RequestStop() noexcept {} }
static int wfeStarts = 0;
static WfeSettings wfeSeen;
static bool wfeEligible = false, wfeFails = false;
namespace WfeSourceRuntime {const char* ReloadSettings(const WfeSettings& c){wfeSeen=c;return nullptr;}bool Active(){return wfeStarts>0&&!wfeFails;}uint32_t Status(){return 0;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){return false;}}
namespace WfeSourceCamera {bool AdjustDistance(float){return false;}}
namespace WfeIntegration {
    bool CanInitialize() { return wfeEligible; }
    const char* Initialize(const WfeSettings& settings) { ++wfeStarts; wfeSeen = settings; return wfeFails ? "fixture failure" : nullptr; }
}
static int mapRevealStarts = 0;
static MapRevealSettings mapRevealSeen;
namespace MapReveal {
    const char* Reload(const MapRevealSettings& c){mapRevealSeen=c;return nullptr;}
    const char* Initialize(const MapRevealSettings& value, CameraAdjustment) { ++mapRevealStarts; mapRevealSeen = value; return nullptr; }
    void RequestStop() {}
}
static int platformNameStarts = 0;
static bool platformNameSeen = true, platformLocalValuesSeen = false;
static PlatformSimulationSettings platformSettingsSeen;
namespace PlatformPlayerName {
    void PollNow() {}
    const char* Reload(const PlatformSimulationSettings& c){platformSettingsSeen=c;return nullptr;}
    const char* Schedule(bool name, bool localValues, const PlatformSimulationSettings& settings) {
        ++platformNameStarts; platformNameSeen = name; platformLocalValuesSeen = localValues; platformSettingsSeen = settings; return nullptr;
    }
    void RequestStop() {}
}

static int stormStarts = 0;
BOOL WINAPI StormBreakerEmbeddedEntry(HMODULE, DWORD, LPVOID) { ++stormStarts; return TRUE; }
static int tradeStarts = 0;
static TradeDisplaySettings tradeSettingsSeen;
namespace TradeDisplay {const char* Reload(const TradeDisplaySettings& c){tradeSettingsSeen=c;return nullptr;}const char* Initialize(const TradeDisplaySettings& settings) { ++tradeStarts; tradeSettingsSeen = settings; return nullptr; } }
static int fullscreenStarts = 0;
static FullScreenSettings fullscreenSettingsSeen;
namespace FullScreenSwitcher {
    bool Reload(const FullScreenSettings& c){fullscreenSettingsSeen=c;return true;}
    bool ToggleWindow(HWND){return true;}
    bool EnsureFullscreen(HWND){return true;}
    bool ReconcileDisplayChange(HWND){return true;}
    bool Configure(const FullScreenSettings& settings){fullscreenSettingsSeen=settings;return true;}
    bool ApplyStartup(HWND,const GameWindowLayout&){return true;}
    const char* Initialize(const FullScreenSettings& settings) { ++fullscreenStarts; fullscreenSettingsSeen = settings; return nullptr; }
    void RequestStop() { }
}

static int jassDebugInstalls = 0;
namespace JassDebug { const char* Install() { ++jassDebugInstalls; return nullptr; } }

static int unitInfoStarts = 0;
static UnitInfoSettings unitInfoSeen;
namespace UnitInfo {const char* Reload(const UnitInfoSettings& c){unitInfoSeen=c;return nullptr;} const char* Initialize(const UnitInfoSettings& value, PauseOwner) { ++unitInfoStarts; unitInfoSeen = value; return nullptr; } }
static GameWindowControls::Settings windowSettingsSeen;
static GameWindowControls::Callbacks windowCallbacksSeen;
static bool windowFails=false;
static unsigned windowFallbacks=0;
namespace GameWindowControls {bool Update(const Settings& c){windowSettingsSeen=c;return true;}void Announce(){}void RequestStop(){}const char* Initialize(const Settings& settings,const Callbacks& callbacks){windowSettingsSeen=settings;windowCallbacksSeen=callbacks;return windowFails?"fixture window failure":nullptr;}}

static int smartCastStarts = 0;
static SmartCastSettings smartCastSeen;
namespace SmartCast {const char* Reload(const SmartCastSettings& c){smartCastSeen=c;return nullptr;} bool ReserveDisabled(){return true;}const char* Initialize(const SmartCastSettings& v) { ++smartCastStarts; smartCastSeen = v; return nullptr; } }
static int probeStarts = 0;
namespace SmartCastProbe { const char* Initialize(const std::string&) { ++probeStarts; return nullptr; } }

static int helperStarts = 0;
static WarcraftHelperSettings helperSettings;
static int helperRestores = 0;
static WarcraftHelperSettings restoredSettings;
namespace WarcraftHelperIntegration {
    const char* Reload(const WarcraftHelperSettings& c){helperSettings=c;return nullptr;}
    void RestoreWindowControls(){++windowFallbacks;}
    void CompleteDeferredInit(bool) {}
    const char* Initialize(const WarcraftHelperSettings& value) { ++helperStarts; helperSettings = value; return nullptr; }
    void RequestStop() { }
    const char* RestoreDeferredFeatures(const WarcraftHelperSettings& value) { ++helperRestores; restoredSettings = value; return nullptr; }
}

namespace WfeSharedCore {bool Busy(){return false;}bool Active(){return false;}const char* Reload(const WfeSettings&){return nullptr;}const char* Initialize(const WfeSettings&){return "fixture shared-core failure";}}
namespace StormBreakerRuntime {bool Reload(const StormBreakerSettings&){return true;}unsigned Status(){return 1;}}
#include "../../dllloader/dllloader/HotSettingsRuntime.cpp"


struct DllLoaderTests {
    #include "ConfigArchiveTests.inl"
    static int Run() {
        PlayerNameBridge::Detail::g_writeRegistryEnabled = false;
        int failures = 0;
        auto check = [&](bool passed, const char* name) {
            std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
            if (!passed) ++failures;
        };
        auto parse = [](DllLoader& loader, const std::string& json) {
            const char* path = "config-test-input.json";
            { std::ofstream file(path); file << json; }
            const bool result = loader.ParseJsonConfig(path);
            DeleteFileA(path);
            return result;
        };
        {
            DllLoader live;
            const std::string folder="hot-settings-fixture-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount());
            check(CreateDirectoryA(folder.c_str(),nullptr)!=FALSE,"live parser fixture gets its own disposable settings directory");
            live.m_basePath=folder;
            check(parse(live,R"({"Cheat":true,"Inv":true,"PlatformPlayerName":false,"Wfe":{"HeroHotkeys":false}})"),"load cold settings before exercising the real runtime coordinator");
            const auto path=folder+"\\config.json";const auto write=[&](const char* json){std::ofstream file(path);file<<json;};
            const int oldStarts=wfeStarts;const bool oldFailure=wfeFails;wfeStarts=1;wfeFails=false;
            write(R"({"Cheat":false,"Inv":false,"Skill":true,"PlatformPlayerName":true,"Wfe":{"HeroHotkeys":false,"AutoCast":false,"DamageTextSize":18}})");
            check(live.ReloadSettings()==static_cast<uint32_t>(GameWindowControls::ReloadResult::Applied)&&live.m_config.cheatEnabled&&!live.m_config.smartCast.inventory&&live.m_config.smartCast.smartCast&&smartCastSeen.smartCast&&!smartCastSeen.inventory&&!live.m_config.platformPlayerNameEnabled&&!live.m_config.wfe.AutoCast&&live.m_config.wfe.DamageTextSize==18&&wfeSeen.DamageTextSize==18,
                "real parser and coordinator update both input masters while retaining other startup feature switches");
            write(R"({"Inv":true,"Wfe":{"HeroHotkeys":false,"UtilityMouseLockKey":"1"}})");
            check(live.ReloadSettings()==static_cast<uint32_t>(GameWindowControls::ReloadResult::Invalid)&&!live.m_config.smartCast.inventory&&live.m_config.smartCast.smartCast&&live.m_config.wfe.DamageTextSize==18&&live.m_config.wfe.UtilityMouseLockKey.empty(),"a newly enabled inventory shortcut conflict rejects the real reload without replacing active switches or settings");
            write(R"({"Wfe":{"DamageTextSize":-1}})");
            check(live.ReloadSettings()==static_cast<uint32_t>(GameWindowControls::ReloadResult::Invalid)&&live.m_config.cheatEnabled&&!live.m_config.smartCast.inventory&&live.m_config.smartCast.smartCast&&!live.m_config.wfe.AutoCast&&live.m_config.wfe.DamageTextSize==18,"invalid live JSON cannot activate cold defaults or reset previously applied input switches and inner values");
            write(R"({"Inv":true,"Skill":false,"Wfe":{"HeroHotkeys":false}})");
            check(live.ReloadSettings()==static_cast<uint32_t>(GameWindowControls::ReloadResult::Applied)&&live.m_config.smartCast.inventory&&!live.m_config.smartCast.smartCast&&smartCastSeen.inventory&&!smartCastSeen.smartCast,"the real save path can independently reenable inventory and disable smart cast");
            wfeStarts=oldStarts;wfeFails=oldFailure;DeleteFileA(path.c_str());RemoveDirectoryA(folder.c_str());
        }
        {
            DllLoader loader;
            check(!parse(loader,std::string(1024*1024,' ')+"{}"),"shared configuration loading rejects input beyond its bounded snapshot budget");
            const std::string nested="{\"unused\":"+std::string(65,'[')+"0"+std::string(65,']')+"}";
            check(!parse(loader,nested),"shared configuration loading rejects excessive nesting before game settings are committed");
        }
        {
            DllLoader loader;
            std::wstring chinese = L"C:\\" + std::wstring(100, L'測') + L"\\plugin.dll";
            check(loader.IsPathSafe(Narrow(chinese)), "N4 valid Chinese paths use UTF-16 length rather than UTF-8 bytes");
            check(loader.IsPathSafe(std::string(MAX_PATH - 1, 'a')) && !loader.IsPathSafe(std::string(MAX_PATH, 'a')),
                "N4 MAX_PATH length includes its terminating NUL");
            check(!loader.IsPathSafe(std::string("C:\\bad\xff.dll")) && !loader.IsPathSafe(std::string("C:\\x\0hidden.dll", 15)),
                "N4 malformed UTF-8 and embedded NUL paths are refused");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"Cheat":true,"Wfe":{"CooldownRefreshMs":250,"DamageNumbers":true,"ManaBarColor":"FF55AAFF","FastMenu":false}})") &&
                loader.m_config.wfe.CooldownRefreshMs == 250 && loader.m_config.wfe.DamageNumbers && !loader.m_config.wfe.FastMenu,
                "WFE options parse together with the existing game-assistance master switch");
            const int before = wfeStarts;
            loader.LoadConfiguredModules();
            check(wfeStarts == before + 1 && wfeSeen.CooldownRefreshMs == 250 && wfeSeen.ManaBarColor == "FF55AAFF" && !wfeSeen.FastMenu,
                "enabled game assistance initializes the embedded engine with editable settings");
            loader.m_underLoaderLock = true;
            loader.LoadConfiguredModules();
            check(wfeStarts == before + 1, "WFE never starts inside the legacy loader-lock path");
            for (const char* value : {"null", "true", R"({"CooldownRefreshMs":10})", R"({"CooldownRefreshMs":100.5})", R"({"CooldownRefreshMs":4294967396})",
                R"({"ManaBarColor":"bad"})", R"({"DamageDurationSeconds":20})", R"({"MouseLock":1})"})
                check(!parse(loader, std::string("{\"Cheat\":true,\"Wfe\":") + value + "}"),
                    "invalid WFE settings reject the complete config before any hooks start");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({})") && loader.m_config.platformPlayerNameEnabled,
                "older configs keep platform player-name compatibility enabled by default");
            const int before = platformNameStarts;
            check(parse(loader, R"({"PlatformPlayerName":false})"), "disabled player-name compatibility parses");
            loader.LoadConfiguredModules();
            check(platformNameStarts == before && loader.m_loadedModules.empty(),
                "disabled player-name compatibility does not schedule hooks or load a DLL");
            check(parse(loader, R"({"PlatformPlayerName":true})"), "enabled player-name compatibility parses");
            loader.LoadConfiguredModules();
            check(platformNameStarts == before + 1 && loader.m_loadedModules.empty(),
                "enabled player-name compatibility schedules built-in code without external DLL");
            check(!parse(loader, R"({"PlatformPlayerName":"false"})"), "reject string-valued player-name switch");
            check(parse(loader, R"({})") && !loader.m_config.platformLocalValuesEnabled,
                "local platform simulation is off by default in older configs");
            check(parse(loader, R"({"PlatformPlayerName":false,"PlatformLocalValues":true})"),
                "local platform simulation can be enabled independently of player-name compatibility");
            loader.LoadConfiguredModules();
            check(platformNameStarts == before + 2 && !platformNameSeen && platformLocalValuesSeen && loader.m_loadedModules.empty(),
                "simulation-only schedules the shared built-in hook with the correct independent flags");
            check(parse(loader, R"({"PlatformPlayerName":true,"PlatformLocalValues":true})"), "both platform options parse");
            loader.LoadConfiguredModules();
            check(platformNameStarts == before + 3 && platformNameSeen && platformLocalValuesSeen,
                "both platform options use one scheduled module");
            check(!parse(loader, R"({"PlatformLocalValues":"true"})"), "reject string-valued simulation switch");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"Cheat":false,"ShowTrade":true})") &&
                !loader.m_config.cheatEnabled && loader.m_config.showTradeEnabled,
                "compact JSON keeps independent boolean values");
        }
        {
            DllLoader loader;
            check(parse(loader, "{\n\"ShowTrade\" :\n true\n}") && loader.m_config.showTradeEnabled,
                "whitespace and multiline values are valid JSON");
        }
        {
            DllLoader loader;
            check(!parse(loader, R"({"Cheat":true,"MaxRetries":-1})") &&
                !loader.m_config.cheatEnabled, "invalid ranges do not apply partial settings");
        }
        {
            DllLoader loader;
            check(!parse(loader, R"({"Cheat":"true"})") && !loader.m_config.cheatEnabled,
                "wrong value types are rejected");
        }
        {
            DllLoader loader;
            check(!parse(loader, R"({"Cheat":true)") && !loader.m_config.cheatEnabled,
                "truncated JSON is rejected");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"Name":"true","MemoryOptimizationMode":"\u0031","unknown":true})") &&
                !loader.m_config.cheatEnabled && loader.m_config.stormBreaker.nativeSmallRepair == "search",
                "legacy pathfinding selection is ignored and memory settings use defaults");
        }
        {
            DllLoader loader;
            const std::string directory = "extension-tests-" + std::to_string(GetCurrentProcessId());
            if (!CreateDirectoryA(directory.c_str(), nullptr)) return 1;
            char executable[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, executable, MAX_PATH);
            const std::vector<std::string> names = { "z.DLL", "z.mix", "z.ASI", "a.dll", "a.mix", "a.asi", "ignored.txt" };
            for (const auto& name : names) {
                if (!CopyFileA(executable, (directory + "\\" + name).c_str(), TRUE)) return 1;
            }
            { std::ofstream invalid(directory + "\\invalid.dll"); invalid << "not a module"; }
            {
                // Valid MZ/PE headers but an x64 machine type must be rejected before LoadLibrary (error 193).
                std::string image(512, '\0');
                image[0] = 'M'; image[1] = 'Z';
                *reinterpret_cast<LONG*>(&image[0x3C]) = 0x80;
                *reinterpret_cast<DWORD*>(&image[0x80]) = IMAGE_NT_SIGNATURE;
                *reinterpret_cast<WORD*>(&image[0x84]) = IMAGE_FILE_MACHINE_AMD64;
                std::ofstream x64(directory + "\\x64.dll", std::ios::binary);
                x64.write(image.data(), static_cast<std::streamsize>(image.size()));
            }
            CreateDirectoryA((directory + "\\folder.dll").c_str(), nullptr);
            const auto found = loader.FindExtensionModules(directory);
            const std::vector<std::string> expected = {
                directory + "\\a.asi", directory + "\\z.ASI", directory + "\\a.mix",
                directory + "\\z.mix", directory + "\\a.dll", directory + "\\z.DLL"
            };
            check(found == expected, "single scan preserves extension priority and lexical order");
            check(loader.m_loadedModules.empty(), "extension discovery does not load modules");
            check(loader.FindExtensionModules(directory + "\\missing").empty(), "missing extension directory is empty");
            check(!loader.IsFileSignatureValid(directory + "\\x64.dll"), "x64 modules are rejected by the PE machine check");
            for (const auto& name : names) DeleteFileA((directory + "\\" + name).c_str());
            DeleteFileA((directory + "\\invalid.dll").c_str());
            DeleteFileA((directory + "\\x64.dll").c_str());
            RemoveDirectoryA((directory + "\\folder.dll").c_str());
            RemoveDirectoryA(directory.c_str());
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"MemoryOptimization":true,"StormBreaker":{"NativeSmallRepair":"coalesce","ControlPanelIntervalSeconds":125,"DisableControlPanel":true,"DisableDebugConsole":true,"MemoryMonitor":true,"Telemetry":true,"Profiler":"full","MemorySafety":true}})"),
                "all eight memory options parse");
            loader.LoadConfiguredModules();
            check(stormStarts == 1 && loader.m_loadedModules.empty(), "enabled optimizer uses internal entry without external DLL");
            bool matches = true;
            for (const auto& entry : loader.m_config.stormBreaker.Environment()) {
                char value[128]{};
                GetEnvironmentVariableA(entry.first.c_str(), value, sizeof(value));
                matches = matches && value == entry.second;
            }
            check(matches, "all options applied to game-process environment before initialization");
            check(parse(loader, R"({"MemoryOptimization":false})"), "disabled optimizer parses");
            loader.LoadConfiguredModules();
            char value[32]{};
            GetEnvironmentVariableA("STORMBREAKER_NATIVE_SMALL_REPAIR", value, sizeof(value));
            check(stormStarts == 1 && std::string(value) == "coalesce", "disabled optimizer neither starts nor changes environment");
            check(parse(loader, R"({"MemoryOptimization":true,"MemoryOptimizationMode":"1"})"), "old config upgrades to new defaults");
            loader.LoadConfiguredModules();
            GetEnvironmentVariableA("STORMBREAKER_NATIVE_SMALL_REPAIR", value, sizeof(value));
            check(stormStarts == 2 && std::string(value) == "search", "legacy pathfinding mode never selects an external optimizer");
        }
        {
            // Real valid x86 DLLs, copied into a private fixture: verify the actual loader
            // never loads an old replacement, even when its new feature is disabled.
            const std::string directory = "builtin-upgrade-test-" + std::to_string(GetCurrentProcessId());
            const std::string extensions = directory + "\\Extensions";
            CreateDirectoryA(directory.c_str(), nullptr); CreateDirectoryA(extensions.c_str(), nullptr);
            char system[MAX_PATH]{};
            GetSystemDirectoryA(system, MAX_PATH);
            const std::string source = std::string(system) + "\\version.dll";
            const std::vector<std::string> names = { "jassdebug.DLL", "ShowUnitInfo.dll", "sOdAfAtPlAtFoRmNaMe.DlL", "fontOptimization.DLL" };
            bool copied = true;
            for (const auto& name : names) copied = CopyFileA(source.c_str(), (extensions + "\\" + name).c_str(), TRUE) && copied;
            {
                DllLoader loader;
                loader.m_basePath = directory;
                loader.m_config.crashTrackingEnabled = false;
                loader.m_config.showUnitInfoEnabled = false;
                loader.m_config.platformPlayerNameEnabled = false;
                if (copied) loader.LoadExtensions();
                check(copied && loader.m_loadedModules.empty() && !GetModuleHandleW(L"jassdebug.DLL") &&
                    !GetModuleHandleW(L"ShowUnitInfo.dll") && !GetModuleHandleW(L"SodaFatPlatformName.dll") && !GetModuleHandleW(L"FontOptimization.dll"),
                    "Extensions skips replaced modules and removed font optimization regardless of case or old config");
            }
            for (const auto& name : names) DeleteFileA((extensions + "\\" + name).c_str());
            RemoveDirectoryA(extensions.c_str()); RemoveDirectoryA(directory.c_str());
        }
        for (const auto* settings : { R"({"NativeSmallRepair":"bad"})", R"({"Profiler":"bad"})",
                R"({"ControlPanelIntervalSeconds":4})", R"({"ControlPanelIntervalSeconds":3601})",
                R"({"ControlPanelIntervalSeconds":4294967356})", R"({"ControlPanelIntervalSeconds":60.5})",
                R"({"MemorySafety":"true"})", R"([])" }) {
            DllLoader loader;
            check(!parse(loader, std::string("{\"MemoryOptimization\":true,\"StormBreaker\":") + settings + "}") &&
                !loader.m_config.memoryOptimizationEnabled, "invalid memory option rejects partial configuration");
        }
        for (int interval : { 5, 3600 }) {
            DllLoader loader;
            check(parse(loader, "{\"StormBreaker\":{\"ControlPanelIntervalSeconds\":" + std::to_string(interval) + "}}") &&
                loader.m_config.stormBreaker.controlPanelIntervalSeconds == interval, "memory interval boundary accepted");
        }
        {
            DllLoader loader;
            parse(loader, R"({"ShowTrade":false})");
            loader.LoadConfiguredModules();
            check(tradeStarts == 0, "trade display stays inactive when disabled");
            parse(loader, R"({"ShowTrade":true})");
            loader.LoadConfiguredModules();
            check(tradeStarts == 1 && loader.m_loadedModules.empty(), "trade setting invokes built-in code without loading ShowTrade DLL");
        }
        {
            DllLoader loader;
            parse(loader, R"({"FullScreenSwitcher":false})");
            loader.LoadConfiguredModules();
            check(fullscreenStarts == 0, "fullscreen switcher remains inactive when disabled");
            parse(loader, R"({"FullScreenSwitcher":true})");
            loader.LoadConfiguredModules();
            check(fullscreenStarts == 1 && loader.m_loadedModules.empty(), "fullscreen setting starts built-in code without an external DLL");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"WarcraftHelper":{"UnlockFPS":false,"ShowFPS":false,"WideScreen":false,"AutoFullScreen":true,"UnlockMapSize":false,"ShowHPBar":true,"AutoSaveReplay":false,"FpsLimit":false,"TargetFps":144}})"), "all nine helper options parse");
            loader.m_basePath = "nonexistent-helper-test-directory";
            loader.LoadAllModules();
            check(helperStarts == 1 && !helperSettings.unlockFPS && !helperSettings.showFPS && !helperSettings.wideScreen &&
                helperSettings.autoFullScreen && !helperSettings.unlockMapSize && helperSettings.showHPBar &&
                !helperSettings.autoSaveReplay && !helperSettings.fpsLimit && helperSettings.targetFps == 144 && loader.m_loadedModules.empty(),
                "mandatory helper starts internally with all settings even when optional modules are disabled");
            check(helperSettings.runtimeSharedWindowControls&&windowSettingsSeen.autoFullscreen&&!windowSettingsSeen.mouseLock&&!windowSettingsSeen.disablePause&&windowCallbacksSeen.fullscreen&&windowCallbacksSeen.ensureFullscreen,
                "loader hands automatic fullscreen to the shared controller while preserving saved mouse and pause opt-outs");
            windowFails=true;const auto beforeWindowFallbacks=windowFallbacks;loader.LoadExternalModules();
            check(windowFallbacks==beforeWindowFallbacks+1,"loader restores the original helper window fallback if shared control initialization fails");windowFails=false;
        }
        {
            DllLoader loader;
            parse(loader, R"({"Cheat":true})");
            DllLoader shared;
            check(parse(shared,R"({"Cheat":false,"ShowUnitInfo":true,"UnitInfo":{"DisableSinglePlayerPause":true},"SharedFeatures":{"UnlockFPS":false,"ShowFPS":false,"FpsLimit":0,"UnlockMapSize":false,"MouseLock":true,"DisablePause":false}})"),"formal loader accepts independent shared controls without enabling WFE");
            shared.m_basePath="nonexistent-shared-control-directory";shared.LoadAllModules();
            check(!windowSettingsSeen.disablePause&&windowSettingsSeen.mouseLock&&!unitInfoSeen.disableSinglePlayerPause&&!helperSettings.unlockFPS&&!helperSettings.showFPS&&!helperSettings.fpsLimit&&!helperSettings.unlockMapSize&&!shared.m_config.cheatEnabled,
                "formal startup uses shared opt-outs and mouse locking instead of competing saved legacy flags");
            check(!parse(shared,R"({"SharedFeatures":{"FpsLimit":1}})")&&!shared.m_config.sharedFeatures.mouseLock.has_value()&&!shared.m_config.cheatEnabled,"invalid shared cold-start JSON falls back as a whole instead of applying partial controls");
            wfeEligible = true;
            loader.LoadAllModules();
            check(!helperSettings.unlockFPS && !helperSettings.showFPS && !helperSettings.fpsLimit && !helperSettings.unlockMapSize &&
                helperSettings.wideScreen && helperSettings.autoSaveReplay && loader.m_config.warcraftHelper.unlockFPS && wfeSeen.Graphics,
                "WFE takes FPS and map limits exclusively, preserving saved helper preferences and unrelated fixes");
            const int beforeRestore = helperRestores;
            DllLoader failed;
            parse(failed, R"({"Cheat":true,"WarcraftHelper":{"ShowFPS":false,"UnlockMapSize":false,"TargetFps":144}})");
            wfeFails = true;
            failed.LoadAllModules();
            check(helperRestores == beforeRestore + 1 && restoredSettings.unlockFPS && !restoredSettings.showFPS &&
                !restoredSettings.unlockMapSize && restoredSettings.targetFps == 144,
                "WFE startup failure restores only requested helper features, preserving explicit off states");
            wfeFails = false;
            DllLoader off;
            parse(off, R"({"Cheat":true,"Wfe":{"Graphics":false,"RemoveMapSizeLimit":false}})");
            off.LoadAllModules();
            check(!helperSettings.unlockFPS&&!helperSettings.showFPS&&!helperSettings.fpsLimit&&!helperSettings.unlockMapSize&&wfeSeen.runtimeCoreFallback&&wfeSeen.Graphics&&wfeSeen.FpsDisplay&&wfeSeen.GraphicsFpsLimit==300&&wfeSeen.RemoveMapSizeLimit,
                "disabled WFE graphics uses shared source provider with effective helper preferences");
            wfeEligible = false;
            DllLoader unsupported;
            parse(unsupported, R"({"Cheat":true})");
            unsupported.LoadAllModules();
            check(helperSettings.unlockFPS && helperSettings.showFPS && helperSettings.unlockMapSize,
                "unsupported or duplicate WFE retains the configured helper features");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"PlatformPlayerName":false,"PlatformLocalValues":true,"ShowTrade":true,"FullScreenSwitcher":true,"FontOptimization":true,"PlatformSimulation":{"RedVip":false,"MapLevel":7,"RankMode":"fixed","FixedRank":22},"TradeDisplay":{"DurationSeconds":17,"Prefix":"trade","PlayerColors":false,"ShowWood":false,"HideZeroAmounts":true},"Fullscreen":{"Shortcut":"F11","UseWorkArea":true,"WindowedPercent":60}})"),
                "all three editable feature objects parse alongside a discarded legacy font switch");
            loader.LoadConfiguredModules();
            check(!platformNameSeen && platformLocalValuesSeen && !platformSettingsSeen.redVip && platformSettingsSeen.mapLevel == 7 && platformSettingsSeen.fixedRank == 22,
                "loader forwards editable platform settings to the scheduled native module");
            check(tradeSettingsSeen.durationSeconds == 17 && tradeSettingsSeen.prefix == "trade" && !tradeSettingsSeen.showWood && tradeSettingsSeen.hideZeroAmounts,
                "loader forwards editable trade settings to its internal hook");
            check(fullscreenSettingsSeen.shortcut == "F11" && fullscreenSettingsSeen.useWorkArea && fullscreenSettingsSeen.windowedPercent == 60 && loader.m_loadedModules.empty(),
                "loader forwards editable fullscreen settings without loading removed font optimization");
            check(parse(loader, R"({})") && loader.m_config.platformSimulation.mapLevel == 99 && loader.m_config.tradeDisplay.durationSeconds == 8 && loader.m_config.fullscreen.windowedPercent == 75,
                "old native config keeps all original detailed feature defaults");
        }
        {
            DllLoader loader;
            const int before = mapRevealStarts;
            check(parse(loader, R"({"MapHack":false})"), "map reveal defaults parse for older configurations");
            loader.LoadConfiguredModules();
            check(mapRevealStarts == before, "disabled map reveal never starts built-in code");
            check(parse(loader, R"({"MapHack":true,"MapReveal":{"ClickableUnits":false,"EnemyPings":false,"CameraStep":250,"StartEnabled":false,"FogMode":1,"ToggleKey":"F7"}})"),
                "editable built-in map reveal settings parse");
            loader.LoadConfiguredModules();
            check(mapRevealStarts == before + 1 && !mapRevealSeen.clickableUnits && !mapRevealSeen.enemyPings &&
                mapRevealSeen.cameraStep == 250 && !mapRevealSeen.startEnabled && mapRevealSeen.fogMode == 1 &&
                mapRevealSeen.toggleKey == "F7" && loader.m_loadedModules.empty(),
                "map reveal starts internally with edited options and never loads SodaFat.dll");
            for (const auto* bad : { R"({"MapReveal":null})", R"({"MapReveal":{"CameraStep":0}})",
                R"({"MapReveal":{"FogKey":"F5"}})", R"({"MapHack":true,"Inv":true,"Hotkeys":{"Slot1":"F5"}})",
                R"({"MapHack":true,"FullScreenSwitcher":true,"Fullscreen":{"Shortcut":"F11"},"MapReveal":{"ToggleKey":"F11"}})" })
                check(!parse(loader, bad), "invalid map reveal details and competing active shortcuts reject the native transaction");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"PlatformLocalValues":true,"PlatformSimulation":{"LegacyBilling":true,"LegacyItemCount":3,"LegacyItemKeys":"10055580\nSP英雄"}})"),
                "legacy commodity settings parse with Unicode item IDs");
            loader.LoadConfiguredModules();
            check(platformSettingsSeen.legacyBilling && platformSettingsSeen.legacyItemCount == 3 && platformSettingsSeen.ItemKeys().size() == 2,
                "native loader passes legacy commodity options into the built-in platform compatibility");
        }
        for (const char* bad : {
            R"({"PlatformSimulation":{"MapLevel":-1}})", R"({"PlatformSimulation":{"MapLevel":10000}})",
            R"({"PlatformSimulation":{"RankMinimum":4,"RankMaximum":3}})", R"({"PlatformSimulation":{"RankMode":"invalid"}})",
            R"({"PlatformSimulation":{"FixedRank":0}})", R"({"PlatformSimulation":{"RankMaximum":4294967297}})",
            R"({"PlatformSimulation":{"LegacyBilling":"true"}})", R"({"PlatformSimulation":{"LegacyItemCount":0}})",
            R"({"PlatformSimulation":{"LegacyItemCount":10000}})", R"({"PlatformSimulation":{"LegacyItemKeys":null}})",
            R"({"PlatformSimulation":{"LegacyItemKeys":"id\u0000"}})",
            R"({"PlatformSimulation":{"RedVip":"false"}})", R"({"PlatformSimulation":null})",
            R"({"TradeDisplay":{"DurationSeconds":0}})", R"({"TradeDisplay":{"DurationSeconds":1.5}})",
            R"({"TradeDisplay":{"ShowGold":false,"ShowWood":false}})", R"({"TradeDisplay":{"Prefix":"bad\ntext"}})",
            R"({"TradeDisplay":{"Prefix":"|cffFF0000"}})", R"({"TradeDisplay":{"Prefix":"123456789012345678901234567890123"}})",
            R"({"TradeDisplay":null})", R"({"Fullscreen":{"Shortcut":"invalid"}})", R"({"Fullscreen":{"Shortcut":"CtrlEnter"}})",
            R"({"Fullscreen":{"WindowedPercent":39}})", R"({"Fullscreen":{"WindowedPercent":101}})",
            R"({"Fullscreen":{"WindowedPercent":60.5}})", R"({"Fullscreen":{"UseWorkArea":"true"}})", R"({"Fullscreen":null})"
        }) {
            DllLoader loader;
            check(!parse(loader, bad) && loader.m_config.platformSimulation.mapLevel == 99 && loader.m_config.tradeDisplay.durationSeconds == 8 && loader.m_config.fullscreen.windowedPercent == 75,
                "invalid detailed settings reject the entire native configuration and retain safe defaults");
        }
        for (const auto* shortcut : { "F11", "F12" }) {
            auto json = nlohmann::json::parse(R"({"FullScreenSwitcher":true,"Inv":true,"Fullscreen":{},"Hotkeys":{}})");
            json["Fullscreen"]["Shortcut"] = shortcut;
            json["Hotkeys"]["Slot1"] = std::string(" ") + shortcut + " ";
            DllLoader loader;
            check(!parse(loader, json.dump()), "native settings reject competing fullscreen and inventory function keys");
            json["FullScreenSwitcher"] = false;
            check(parse(loader, json.dump()), "disabled fullscreen leaves the inventory function key available");
            json["FullScreenSwitcher"] = true; json["Inv"] = false;
            check(parse(loader, json.dump()), "disabled inventory leaves the fullscreen function key available");
        }
        for (const auto* value : { R"({"TargetFps":19})", R"({"TargetFps":1001})", R"({"TargetFps":60.5})", R"({"TargetFps":4294967356})", R"({"ShowFPS":"true"})", R"(null)" }) {
            DllLoader loader;
            check(!parse(loader, std::string("{\"Cheat\":true,\"WarcraftHelper\":") + value + "}") && !loader.m_config.cheatEnabled,
                "invalid helper settings reject the whole transaction");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"LegacyExtensionLoading":true})") && loader.m_config.legacyExtensionLoading,
                "LegacyExtensionLoading rollback switch is parsed");
            check(!parse(loader, R"({"LegacyExtensionLoading":"yes"})") && !loader.m_config.legacyExtensionLoading,
                "LegacyExtensionLoading rejects non-boolean values");
        }
        {
            DllLoader loader;
            check(parse(loader, R"({"ShowUnitInfo":false,"UnitInfo":{"PresentationVersion":2,"Style":2}})") && loader.m_config.unitInfo.style == 2, "UnitInfo style parses");
            const auto beforeUnitInfo=unitInfoStarts;
            loader.LoadConfiguredModules();
            check(unitInfoStarts == beforeUnitInfo, "unit info stays inactive when ShowUnitInfo is off");
            check(parse(loader, R"({"ShowUnitInfo":true,"UnitInfo":{"PresentationVersion":2,"Style":1,"Debug":true,"AllUnits":false,"GoldColor":"FF112233","ChatText":"hi {name}","DisableSinglePlayerPause":true}})"), "full UnitInfo object parses");
            loader.LoadConfiguredModules();
            check(unitInfoStarts == beforeUnitInfo+1 && loader.m_loadedModules.empty() && unitInfoSeen.style == 1 && unitInfoSeen.debug &&
                !unitInfoSeen.allUnits && unitInfoSeen.gold == 0xFF112233u && unitInfoSeen.chatText == "hi {name}" &&
                unitInfoSeen.disableSinglePlayerPause, "ShowUnitInfo starts built-in unit info with settings and loads no external DLL");
            check(parse(loader, R"({"ShowUnitInfo":true})") && loader.m_config.unitInfo.style == 0 && loader.m_config.unitInfo.allUnits &&
                !loader.m_config.unitInfo.disableSinglePlayerPause && loader.m_config.unitInfo.food == 0xFFFF7F50u, "UnitInfo defaults apply when object is absent");
        }
        for (const auto* value : { R"({"Style":3})", R"({"Style":"1"})", R"({"GoldColor":"FFFF00"})", R"({"LifeColor":"GGFFFFFF"})", R"({"ChatText":5})", R"({"Debug":1})", R"([])" }) {
            DllLoader loader;
            check(!parse(loader, std::string("{\"Cheat\":true,\"UnitInfo\":") + value + "}") && !loader.m_config.cheatEnabled,
                "invalid UnitInfo settings reject the whole transaction");
        }
        {
            DllLoader loader;
            parse(loader, R"({})"); loader.LoadConfiguredModules();
            check(probeStarts == 0, "smart cast probe is off by default");
            check(parse(loader, R"({"SmartCastProbe":true})"), "SmartCastProbe parses");
            loader.LoadConfiguredModules();
            check(probeStarts == 1, "smart cast probe arms only when requested");
        }
        {
            DllLoader loader;
            parse(loader, R"({"Inv":false,"Skill":false})"); loader.LoadConfiguredModules();
            check(smartCastStarts == 0, "in-game smart cast stays off when both features are off");
            check(parse(loader, R"({"Inv":true,"Skill":true,"Hotkeys":{"Slot1":"q","Slot6":"F2","SmartCastKeys":"qwer","InventorySmartCast":false,"SmartCastDelayMs":8}})"), "Hotkeys object parses");
            loader.LoadConfiguredModules();
            check(smartCastStarts == 1 && smartCastSeen.inventory && smartCastSeen.smartCast && smartCastSeen.slots[0] == 'Q' &&
                smartCastSeen.slots[5] == 0x71 && smartCastSeen.keys == "QWER" && !smartCastSeen.inventorySmartCast,
                "Inv/Skill start in-game smart cast with launcher hotkey settings");
        }
        for (const auto* value : { R"({"Slot1":"Ctrl"})", R"({"Slot2":"1"})", R"({"SmartCastKeys":"Q1"})", R"({"Slot3":5})", R"([])" }) {
            DllLoader loader;
            check(!parse(loader, std::string("{\"Cheat\":true,\"Hotkeys\":") + value + "}") && !loader.m_config.cheatEnabled,
                "invalid Hotkeys reject the whole transaction");
        }
        {
            static int fired = 0;
            static DWORD firedThread = 0;
            MSG msg{};
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE); // ensure this thread has a message queue
            check(DeferredLoad::Arm([] { ++fired; firedThread = GetCurrentThreadId(); }) && DeferredLoad::OwnerThread() == GetCurrentThreadId(),
                "deferred load arms a message hook on the calling thread");
            check(!DeferredLoad::Arm([] {}), "deferred load can be armed only once per process");
            check(fired == 0 && !DeferredLoad::Fired(), "deferred load does not run inside Arm (DllMain)");
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
            check(fired == 1 && firedThread == GetCurrentThreadId() && DeferredLoad::Fired(),
                "deferred load fires once on the owner thread when it pumps messages (self-posted WM_NULL)");
            PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
            check(fired == 1, "deferred load hook is removed after firing");
            const auto actualGame = LoadLibraryExW(L"../../../plugin/Game.dll", nullptr, DONT_RESOLVE_DLL_REFERENCES);
            check(actualGame && PlayerNameBridge::Detail::SignaturesMatch(WarcraftTextInput::Detail::InspectLoadedGame()) &&
                WarcraftTextInput::Detail::ResolveQueueFn() != nullptr,
                "PlayerNameBridge and WarcraftTextInput signatures match real Game.dll 1.27.0.52240 without execution");
            if (actualGame) FreeLibrary(actualGame);
            WarcraftTextInput::Detail::s_cachedBase = 0;
            WarcraftTextInput::Detail::s_cachedQueue = nullptr;
            check(PlayerNameBridge::Detail::IsDefaultPlaceholder(u8"請輸入玩家名稱") &&
                PlayerNameBridge::Detail::IsDefaultPlaceholder(u8"本地玩家") &&
                PlayerNameBridge::Detail::IsDefaultPlaceholder("Local Player") &&
                PlayerNameBridge::Detail::IsDefaultPlaceholder("WorldEdit") &&
                PlayerNameBridge::Detail::IsDefaultPlaceholder("????") &&
                !PlayerNameBridge::Detail::IsDefaultPlaceholder(u8"測試玩家"),
                "PlayerNameBridge identifies default placeholders and corrupted question-mark strings while keeping valid UTF-8 Chinese names");
            const std::string longChinese = std::string(u8"一二三四五六七八九十甲乙");
            const std::string clamped = PlayerNameBridge::Detail::ClampUtf8(longChinese, 15);
            check(clamped.size() == 15 && PlayerNameBridge::Detail::IsValidUtf8(clamped) && clamped == u8"一二三四五",
                "PlayerNameBridge clamps UTF-8 player names on valid codepoint boundaries");
            DllLoader nameLoader;
            check(parse(nameLoader, R"({"Name":null,"Cheat":true})") && nameLoader.m_config.playerName.empty() && nameLoader.m_config.cheatEnabled,
                "config parser accepts null Name from managed default config without rejecting other settings");
            check(parse(nameLoader, R"({"Name":"測試玩家","Cheat":false})"), "config parser reads UTF-8 Name field");
            check(nameLoader.m_config.playerName == u8"測試玩家", "ModuleConfig stores parsed UTF-8 player name");
            PlayerNameBridge::Sync("", nameLoader.m_config.playerName);
            check(PlayerNameBridge::ActiveName() == u8"測試玩家", "PlayerNameBridge::Sync publishes UTF-8 Chinese player name");
            char lanSlotBuf[64]{};
            PlayerNameBridge::Detail::g_getConfigString = [](uintptr_t, uintptr_t, uint32_t, char* out, uint32_t maxLen) -> uint32_t {
                if (out && maxLen > 0) out[0] = '\0';
                return 0;
            };
            check(PlayerNameBridge::Detail::GetConfigStringHook(0, 0, PlayerNameBridge::kSlotUserLocal, lanSlotBuf, sizeof(lanSlotBuf)) == 1 &&
                std::string(lanSlotBuf) == u8"測試玩家",
                "GetConfigStringHook supplies UTF-8 Chinese player name when Storm SRegLoadString rejects REG_BINARY userlocal");
            std::strcpy(lanSlotBuf, "????");
            PlayerNameBridge::Detail::g_getConfigString = [](uintptr_t, uintptr_t, uint32_t, char* out, uint32_t) -> uint32_t {
                std::strcpy(out, "????");
                return 1;
            };
            check(PlayerNameBridge::Detail::GetConfigStringHook(0, 0, PlayerNameBridge::kSlotUserLocal, lanSlotBuf, sizeof(lanSlotBuf)) == 1 &&
                std::string(lanSlotBuf) == u8"測試玩家",
                "GetConfigStringHook replaces CP_ACP question-mark corruption with the UTF-8 Chinese player name");
            PlayerNameBridge::Detail::g_getConfigString = nullptr;
            static std::string observedStartName;
            static uint32_t observedStackSum = 0;
            observedStartName.clear();
            observedStackSum = 0;
            PlayerNameBridge::Detail::g_startGame = [](const char*, uintptr_t, const char*,
                uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6,
                char* playerName, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) -> uint32_t {
                observedStartName = playerName ? playerName : "";
                observedStackSum = a2 + a3 + a4 + a5 + a6 + a8 + a9 + a10 + a11;
                return 0xCAFEBABE;
            };
            char spNameBuf[64] = u8"本地玩家";
            check(PlayerNameBridge::Detail::StartGameHook("Game", 0, "Maps\\Test.w3x", 1, 2, 3, 4, 5, spNameBuf, 6, 7, 8, 9) == 0xCAFEBABE &&
                observedStartName == u8"測試玩家" && std::string(spNameBuf) == u8"本地玩家" && observedStackSum == 45,
                "StartGameHook replaces Single Player / -loadfile LOCAL_PLAYER placeholder via local buffer without overwriting caller memory and preserves all 11 stack arguments");
            observedStartName.clear();
            observedStackSum = 0;
            check(PlayerNameBridge::Detail::StartGameHook("Game", 0, "Maps\\Test.w3x", 1, 2, 3, 4, 5, const_cast<char*>("LOCAL_PLAYER"), 6, 7, 8, 9) == 0xCAFEBABE &&
                observedStartName == u8"測試玩家" && observedStackSum == 45,
                "Round 26 P1-01 StartGameHook safely replaces read-only literal LOCAL_PLAYER without AV");
            PlayerNameBridge::Detail::g_startGame = nullptr;
        }
        {
            struct MockNativeInterface {
                virtual ~MockNativeInterface() = default;
                virtual void Log(int level, const char* msg) { lastLogLevel = level; lastLogMsg = msg ? msg : ""; }
                virtual const char* MsGetPlayerName(int) { return "TestHero"; }
                virtual int MsGetPlayerMapLevel(int) { return 99; }
                virtual int MsGetPlayerMapExp(int) { return 1000; }
                virtual int MsGetPlayerItem(int, const char*) { return 5; }
                virtual int MsGetPlayedTime(int) { return 60; }
                virtual int MsGetPlayedCount(int) { return 3; }
                virtual int MsGetTestPlayTime(int) { return 10; }
                virtual int MsGetRoomStartTs() { return 1700000000; }
                virtual int MsGetRoomLoadedTs() { return 1700000010; }
                virtual int MsGetRoomGameTime() { return 120; }
                virtual int MsGetRoomPlayerCount() { return 4; }
                virtual int MsGetRoomModeId() { return 1; }
                virtual const char* MsGetScriptArchive(int, int* outLen) { *outLen = 4; return "arch"; }
                virtual int MsSaveScriptArchive(int, const char* data, int len) { savedArchive.assign(data, len); return 1; }
                virtual const char* MsGetCommonArchive(int, const char*, int* outLen) { *outLen = 0; return ""; }
                virtual const char* MsGetReadArchive(int, const char*, int* outLen) { *outLen = 0; return ""; }
                virtual int MsSendMlEvent(int p, const char* ev, const char* d) { lastMlPlayer = p; lastMlEvent = ev ? ev : ""; lastMlData = d ? d : ""; return 1; }
                virtual int MsSetCommonArchive(int, const char*, const char*) { return 1; }
                virtual int MsSetReadArchive(int, const char*, const char*) { return 1; }
                virtual int MsConsumeItem(int p, const char* d) { consumedPlayer = p; consumedJson = d ? d : ""; return 1; }
                virtual const char* MsGetCfgArchive(int, const char*, int* outLen) { *outLen = 0; return ""; }
                virtual int MsEnd(int, const char*) { return 1; }
                virtual int64_t MsGetPlayerGuid(int) { return 0x123456789ABCDEF0LL; }
                virtual int MsGetPlayerPlatLevel(int) { return 10; }
                virtual int MsGetPlayerVipLevel(int) { return 2; }
                virtual int MsGetPlayerMapVipLevel(int) { return 3; }
                virtual int MsGetPlatVipType(int, int) { return 1; }
                virtual int MsGetPlayerIsAuthor(int) { return 1; }
                virtual int MsGetPlayerIsCollected(int) { return 1; }
                virtual int MsGetPlayerIsBackflow(int) { return 0; }
                virtual const char* MsGetMapVersion() { return "1.0.0"; }
                virtual int MsGetEnvType() { return 2; }
                virtual int MsGetPrebookCount() { return 100; }
                virtual int MsGetPlayerDayRounds(int) { return 5; }
                virtual int MsGetPlayerSinceLastGame(int) { return 3600; }
                virtual int MsGetPlayerLotteryCount(int, int) { return 1; }
                virtual int MsGetPlayerAchievePoint(int) { return 50; }
                virtual int MsGetPlayerAchieveDone(int, const char*) { return 1; }
                virtual int MsGetPlayerTaskTotalProgress(int, int) { return 10; }
                virtual int MsGetPlayerTaskCurProgress(int, int) { return 5; }
                virtual int MsGetPlayerTaskDone(int, int) { return 0; }
                virtual int MsGetPlayerSignInTotal(int) { return 7; }
                virtual int MsGetPlayerSignInContMax(int) { return 7; }
                virtual int MsGetPlayerSignInContCur(int) { return 3; }
                virtual int MsGetPlayerHasTopic(int) { return 1; }
                virtual int MsGetPlayerIsManager(int) { return 0; }
                virtual int MsGetPlayerTopicCount(int) { return 2; }
                virtual int MsGetPlayerCommentCount(int) { return 4; }
                virtual int MsGetPlayerHappyCount(int) { return 6; }
                virtual int MsGetPlayerBestCount(int) { return 1; }
                virtual int MsGetPlayerAppraiseCount(int) { return 8; }
                virtual int MsGetPlayerIsPinned(int) { return 0; }
                virtual int64_t MsGetPlayerPetAdvTime(int) { return 9876543210LL; }
                virtual int MsGetPlayerGuildLevel(int) { return 4; }
                virtual int MsGetPlayerRanking(int, int) { return 1; }
                virtual const char* MsGetRankPlayerName(int, int) { return "RankOne"; }
                virtual int MsGetPlayerRankValue(int, int) { return 9999; }
                virtual int MsGetRankValue(int, int) { return 9999; }

                int lastLogLevel = -1;
                std::string lastLogMsg;
                std::string savedArchive;
                int consumedPlayer = -1;
                std::string consumedJson;
                int lastMlPlayer = -1;
                std::string lastMlEvent;
                std::string lastMlData;
            };

            struct IScriptRunner {
                virtual ~IScriptRunner() = default;
                virtual bool Start(const char* rootDir) = 0;
                virtual void Tick() = 0;
                virtual void OnEvent(const char* eventName, const char* data, int playerIndex) = 0;
                virtual uint64_t GetMemoryUsage() = 0;
            };

            HMODULE srMod = LoadLibraryW(L"../../../runtime/japi-2.0.9/bin/scriptrunner.dll");
            check(srMod != nullptr, "rewritten scriptrunner.dll loads cleanly");
            if (srMod) {
                using CreateFn = IScriptRunner*(__cdecl*)(void*);
                using DestroyFn = void(__cdecl*)(IScriptRunner*);
                auto createFn = reinterpret_cast<CreateFn>(GetProcAddress(srMod, "?CreateScriptRunner@@YAPAVScriptRunner@CloudScript@@PAVNativeInterface@2@@Z"));
                auto destroyFn = reinterpret_cast<DestroyFn>(GetProcAddress(srMod, "?DestroyScriptRunner@@YAXPAVScriptRunner@CloudScript@@@Z"));
                auto cjsonFn = GetProcAddress(srMod, "luaopen_cjson");
                auto cjsonSafeFn = GetProcAddress(srMod, "luaopen_cjson_safe");
                check(createFn && destroyFn && cjsonFn && cjsonSafeFn, "scriptrunner.dll exports all 4 CloudScript and cjson symbols");

                MockNativeInterface mockNative;
                IScriptRunner* runner = createFn ? createFn(&mockNative) : nullptr;
                check(runner != nullptr && runner->GetMemoryUsage() > 0, "CreateScriptRunner initializes sandboxed Lua VM with _std, _protoc, pb, json, and md5");

                wchar_t tempPath[MAX_PATH]{};
                GetTempPathW(MAX_PATH, tempPath);
                std::wstring scriptDirW = std::wstring(tempPath) + L"wc3_sr_test_" + std::to_wstring(GetCurrentProcessId());
                CreateDirectoryW(scriptDirW.c_str(), nullptr);
                std::wstring mainLuaW = scriptDirW + L"\\main.lua";
                {
                    std::ofstream ofs(mainLuaW, std::ios::binary);
                    ofs << "local json = require('json')\n"
                        << "local pb = require('pb')\n"
                        << "local protoc = require('_protoc')\n"
                        << "assert(md5('hello') == '5d41402abc4b2a76b9719d911017c592')\n"
                        << "assert(#require('md5').sum('hello') == 16)\n"
                        << "assert(MsGetPlayerName(1) == 'TestHero')\n"
                        << "assert(MsGetPlayerGuid(1) == 0x123456789ABCDEF0)\n"
                        << "local obj = json.decode(json.encode({ a = 42, b = 'ok' }))\n"
                        << "assert(obj.a == 42 and obj.b == 'ok')\n"
                        << "protoc:load('syntax = \"proto3\"; package srtest; message HeroMsg { string name = 1; int32 level = 2; repeated int32 items = 3; }')\n"
                        << "local encoded = pb.encode('.srtest.HeroMsg', { name = 'Jaina', level = 15, items = { 11, 22, 33 } })\n"
                        << "local decoded = pb.decode('.srtest.HeroMsg', encoded)\n"
                        << "assert(decoded.name == 'Jaina' and decoded.level == 15 and decoded.items[2] == 22)\n"
                        << "MsConsumeItem(2, { gold = 150 })\n"
                        << "MsSaveScriptArchive(1, decoded.name)\n"
                        << "RegisterEvent('TestEvt', function(id, evName, payload, playerIdx) MsSendMlEvent(playerIdx, evName, payload) end)\n"
                        << "Timer.After(0, function() Log.Warning('timer-%s', 'fired') end)\n";
                }

                std::string scriptDirUtf8;
                int ulen = WideCharToMultiByte(CP_UTF8, 0, scriptDirW.c_str(), -1, nullptr, 0, nullptr, nullptr);
                if (ulen > 1) {
                    scriptDirUtf8.resize(ulen - 1);
                    WideCharToMultiByte(CP_UTF8, 0, scriptDirW.c_str(), -1, &scriptDirUtf8[0], ulen, nullptr, nullptr);
                }

                bool started = runner && runner->Start(scriptDirUtf8.c_str());
                check(started && mockNative.savedArchive == "Jaina" && mockNative.consumedPlayer == 2 && mockNative.consumedJson == "{\"gold\":150}",
                    "ScriptRunner::Start executes main.lua with working protoc/pb, cjson, md5, _plat MsConsumeItem, and NativeInterface bindings");

                if (runner) {
                    runner->OnEvent("TestEvt", "hello-event", 3);
                    runner->Tick();
                    check(mockNative.lastMlPlayer == 3 && mockNative.lastMlEvent == "TestEvt" && mockNative.lastMlData == "hello-event" &&
                        mockNative.lastLogLevel == 2 && mockNative.lastLogMsg.find("timer-fired") != std::string::npos,
                        "ScriptRunner::OnEvent and Tick dispatch queued events and fire Timer.After callbacks");
                    destroyFn(runner);
                }

                // Round 26 P0-5 + P2-15: verify watchdog terminates coroutine + pcall spin loop and LuaPb rejects ERANGE int64
                if (createFn && destroyFn) {
                    MockNativeInterface mockWatchdog;
                    IScriptRunner* wdRunner = createFn(&mockWatchdog);
                    {
                        std::ofstream ofs(mainLuaW, std::ios::binary | std::ios::trunc);
                        ofs << "local pb = require('pb')\n"
                            << "local protoc = require('_protoc')\n"
                            << "protoc:load('syntax = \"proto3\"; package sr26; message BigMsg { int64 val = 1; }')\n"
                            << "local okOverflow = pcall(function() return pb.encode('.sr26.BigMsg', { val = '99999999999999999999999999999' }) end)\n"
                            << "assert(not okOverflow, 'int64 ERANGE must fail')\n"
                            << "MsSaveScriptArchive(1, 'pb-erange-ok')\n"
                            << "local co = coroutine.create(function()\n"
                            << "  while true do\n"
                            << "    pcall(function() local s = 0; for i = 1, 200000 do s = s + i end end)\n"
                            << "  end\n"
                            << "end)\n"
                            << "coroutine.resume(co)\n";
                    }
                    bool wdStarted = wdRunner && wdRunner->Start(scriptDirUtf8.c_str());
                    check(!wdStarted && mockWatchdog.savedArchive == "pb-erange-ok",
                        "Round 26 P0-5/P2-15 ScriptRunner watchdog terminates coroutine+pcall spin loop and LuaPb rejects int64 ERANGE overflow");
                    if (wdRunner) destroyFn(wdRunner);
                }

                DeleteFileW(mainLuaW.c_str());
                RemoveDirectoryW(scriptDirW.c_str());

                HMODULE ydbaseMod = LoadLibraryW(L"../../../runtime/japi-2.0.9/bin/ydbase.dll");
                HMODULE kkapiMod = LoadLibraryW(L"../../../runtime/japi-2.0.9/plugin/warcraft3/kkapi.dll");
                HMODULE kkLocalMod = LoadLibraryW(L"../../../runtime/japi-2.0.9/plugin/warcraft3/kkapi_local_plugin.dll");
                check(ydbaseMod != nullptr && kkapiMod != nullptr && kkLocalMod != nullptr,
                    "rewritten ydbase.dll, kkapi.dll, and kkapi_local_plugin.dll load cleanly with static /MT CRT");
                if (ydbaseMod && kkapiMod && kkLocalMod) {
                    using PluginNameFn = const char*(__cdecl*)();
                    using InitFn = void(__cdecl*)();
                    using JapiFuncFn = uintptr_t(__cdecl*)(const char*);
                    auto kkNameFn = reinterpret_cast<PluginNameFn>(GetProcAddress(kkapiMod, "PluginName"));
                    auto kkInitFn = reinterpret_cast<InitFn>(GetProcAddress(kkapiMod, "Initialize"));
                    auto kkLockAssign = GetProcAddress(kkapiMod, "??4_Init_locks@std@@QAEAAV01@ABV01@@Z");
                    auto kkLocalNameFn = reinterpret_cast<PluginNameFn>(GetProcAddress(kkLocalMod, "PluginName"));
                    auto kkLocalInitFn = reinterpret_cast<InitFn>(GetProcAddress(kkLocalMod, "Initialize"));
                    auto japiFunc = reinterpret_cast<JapiFuncFn>(GetProcAddress(ydbaseMod, "?japi_func@jass@warcraft3@base@@YAPBVfunc_value@123@PBD@Z"));
                    check(kkNameFn && std::string(kkNameFn()) == "kkapi" &&
                        kkLocalNameFn && std::string(kkLocalNameFn()) == "kkapi_local_plugin" &&
                        kkInitFn && kkLocalInitFn && kkLockAssign && japiFunc,
                        "kkapi.dll and kkapi_local_plugin.dll export PluginName, Initialize, and required C++ symbols");
                    auto countRwxRegions = [](HMODULE mod) -> size_t {
                        if (!mod) return 999;
                        const auto* base = reinterpret_cast<const uint8_t*>(mod);
                        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
                        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
                        const uint8_t* end = base + nt->OptionalHeader.SizeOfImage;
                        size_t rwx = 0;
                        const uint8_t* cur = base;
                        while (cur < end) {
                            MEMORY_BASIC_INFORMATION mbi{};
                            if (VirtualQuery(cur, &mbi, sizeof(mbi)) == 0 || mbi.RegionSize == 0) break;
                            if (mbi.State == MEM_COMMIT) {
                                const DWORD p = mbi.Protect & 0xFFu;
                                if (p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) ++rwx;
                            }
                            cur = static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
                        }
                        return rwx;
                    };
                    check(GetProcAddress(ydbaseMod, "ydbase_get_active_map_path") != nullptr &&
                          countRwxRegions(kkapiMod) == 0 && countRwxRegions(kkLocalMod) == 0,
                        "Round 22 ydbase exports ydbase_get_active_map_path and kkapi/kkapi_local_plugin have zero RWX pages before Initialize");
                    if (kkInitFn) kkInitFn();
                    if (kkLocalInitFn) kkLocalInitFn();
                    check(countRwxRegions(kkapiMod) == 0 && countRwxRegions(kkLocalMod) == 0,
                        "Round 22 kkapi.dll and kkapi_local_plugin.dll enforce strict W^X (zero RWX pages) after OpenDzAPI Initialize");
                    uintptr_t dzBitXor = japiFunc ? japiFunc("DzBitXor") : 0;
                    uintptr_t dzStrContains = japiFunc ? japiFunc("DzStringContains") : 0;
                    uintptr_t dzXlsxOpen = japiFunc ? japiFunc("DzXlsxOpen") : 0;
                    uintptr_t dzFrameShow = japiFunc ? japiFunc("DzFrameShow") : 0;
                    uintptr_t dzReqExtra = japiFunc ? japiFunc("RequestExtraStringData") : 0;
                    check(dzBitXor != 0 && dzStrContains != 0 && dzXlsxOpen != 0 && dzFrameShow != 0 && dzReqExtra != 0,
                        "OpenDzAPI kkapi & kkapi_local_plugin register full BlizzardAPI/DzAPI/KKAPI/KKPRE natives into ydbase::japi_function");
                    if (dzBitXor) {
                        using JassCallFn = uintptr_t(__cdecl*)(const char*, ...);
                        auto jassCall = reinterpret_cast<JassCallFn>(GetProcAddress(ydbaseMod, "?call@jass@warcraft3@base@@YAIPBDZZ"));
                        uintptr_t res = jassCall ? jassCall("DzBitXor", 0x55AAu, 0x0F0Fu) : 0u;
                        check(res == (0x55AAu ^ 0x0F0Fu), "Executing OpenDzAPI DzBitXor native via ydbase::jass::call returns exact expected result");
                    }
                }
                if (kkLocalMod) FreeLibrary(kkLocalMod);
                if (kkapiMod) FreeLibrary(kkapiMod);
                if (ydbaseMod) FreeLibrary(ydbaseMod);
                FreeLibrary(srMod);
            }
        }
        {
            check(BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\dfst-m3u.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\frizqt__.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\nimrodmt.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\tt5500m_.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\arialn.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\arheiuhk_bd.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\dffn_b31.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\DFHeiMd.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\NIM_____.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\edosz.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("Fonts/CustomMapFont.otf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("dfst-m3u.ttf") &&
                BuiltInFontRuntime::IsBuiltInFontTarget("FRIZQT__.TTF") &&
                !BuiltInFontRuntime::IsBuiltInFontTarget("UI\\FrameDef\\UI\\ConsoleUI.fdf") &&
                !BuiltInFontRuntime::IsBuiltInFontTarget("Fonts\\readme.txt") &&
                !BuiltInFontRuntime::IsBuiltInFontTarget(nullptr) &&
                !BuiltInFontRuntime::IsBuiltInFontTarget("") &&
                BuiltInFontRuntime::IsKnownDefaultWc3Font("Fonts\\dfst-m3u.ttf") &&
                BuiltInFontRuntime::IsKnownDefaultWc3Font("FRIZQT__.TTF") &&
                !BuiltInFontRuntime::IsKnownDefaultWc3Font("Fonts\\CustomMapIcon.ttf") &&
                !BuiltInFontRuntime::IsKnownDefaultWc3Font("Fonts/CustomMapFont.otf"),
                "BuiltInFontRuntime distinguishes default Warcraft III fonts from map-embedded custom fonts");
            check(BuiltInFontRuntime::HasFontExtensionFast("a.ttf") &&
                BuiltInFontRuntime::HasFontExtensionFast("Fonts\\FRIZQT__.TTF") &&
                BuiltInFontRuntime::HasFontExtensionFast("Fonts/Custom.OtF") &&
                !BuiltInFontRuntime::HasFontExtensionFast(nullptr) &&
                !BuiltInFontRuntime::HasFontExtensionFast("") &&
                !BuiltInFontRuntime::HasFontExtensionFast("ttf") &&
                !BuiltInFontRuntime::HasFontExtensionFast("units\\human\\Footman\\Footman.mdx") &&
                !BuiltInFontRuntime::HasFontExtensionFast("ReplaceableTextures\\CommandButtons\\BTNMove.blp") &&
                !BuiltInFontRuntime::HasFontExtensionFast("Sound\\Interface\\MouseClick1.wav") &&
                !BuiltInFontRuntime::HasFontExtensionFast("Fonts\\readme.txt"),
                "PC-07 BuiltInFontRuntime::HasFontExtensionFast zero-alloc prefilter accepts .ttf/.otf and rejects non-font assets");
            BuiltInFontRuntime::ClearLocalFontNegativeCache();
            check(!BuiltInFontRuntime::HasLocalDiskFont("Fonts\\definitely-nonexistent-pc07-font.ttf") &&
                !BuiltInFontRuntime::HasLocalDiskFont("Fonts\\definitely-nonexistent-pc07-font.ttf"),
                "PC-07 BuiltInFontRuntime caches missing local disk font probes cleanly");
        }
        {
            auto readText = [](const char* rel) {
                std::ifstream in(rel);
                if (!in.is_open()) in.open((std::string("../../../") + rel).c_str());
                return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            };
            std::string ltableSrc = readText("tests/native/third_party/lua53/ltable.c");
            std::string lstateSrc = readText("tests/native/third_party/lua53/lstate.c");
            std::string d3dSrc = readText("dllloader/yd_loader/d3d8to9.cpp");
            check(ltableSrc.find("while (gnext(othern) != 0 && othern + gnext(othern) != mp)") != std::string::npos &&
                ltableSrc.find("dead_match = (i + 1) + t->sizearray;") != std::string::npos &&
                lstateSrc.find("L1->gchash_used = 0;") != std::string::npos &&
                d3dSrc.find("CalcTextureSize(rectW, 1, 1, SourceDesc.Format)") != std::string::npos,
                "Lua 5.3 ltable/lstate guard dirty gchash collision chains, tombstone scans, and coroutine thread fields; d3d8to9 CopyRects clamps row copy width to rectW");
        }
        {
            check(PlayerNameBridge::Detail::HasCorruptedQuestionMarks("") &&
                PlayerNameBridge::Detail::HasCorruptedQuestionMarks("?") &&
                PlayerNameBridge::Detail::HasCorruptedQuestionMarks("   ???\t") &&
                !PlayerNameBridge::Detail::HasCorruptedQuestionMarks("Why??") &&
                !PlayerNameBridge::Detail::HasCorruptedQuestionMarks("Ace??King") &&
                !PlayerNameBridge::Detail::IsDefaultPlaceholder("Why??"),
                "PlayerNameBridge rejects pure question-mark corruption while preserving valid names containing ??");

            HWND fakeHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x13579BDFu));
            {
                SmartCastSyntheticInput::ScopedSend scoped(fakeHwnd, WM_KEYUP, VK_NUMPAD7, 0xC0470001);
                check(SmartCastSyntheticInput::ConsumeIfSynthetic(fakeHwnd, WM_KEYUP, VK_NUMPAD7, 0xC0470001) &&
                    !SmartCastSyntheticInput::ConsumeIfSynthetic(fakeHwnd, WM_KEYUP, VK_NUMPAD7, 0xC0470001),
                    "SmartCastSyntheticInput ScopedSend marks one synchronous release synthetic without blocking subsequent physical numpad input");
            }
            SmartCastSyntheticInput::MarkQueuedRewrite(fakeHwnd, WM_KEYDOWN, VK_NUMPAD8, 0x00480001);
            check(SmartCastSyntheticInput::ConsumeIfSynthetic(fakeHwnd, WM_KEYDOWN, VK_NUMPAD8, 0x00480001) &&
                !SmartCastSyntheticInput::ConsumeIfSynthetic(fakeHwnd, WM_KEYDOWN, VK_NUMPAD8, 0x00480001),
                "SmartCastSyntheticInput MarkQueuedRewrite consumes rewritten queued numpad keydowns exactly once");

            ModuleConfig probeCfg;
            probeCfg.smartCastProbe = true;
            probeCfg.reloadSettingsKey = "Ctrl+F9";
            check(!HotSettingsKeys::Valid(probeCfg) && !HotSettingsKeys::WindowsAvailable(probeCfg, { VK_F9, 1 }),
                "HotSettingsKeys reserves Ctrl+F9 when SmartCastProbe is enabled");

            ModuleConfig selfCastCfg;
            selfCastCfg.cheatEnabled = true;
            selfCastCfg.wfe.SelfCastKey = "Alt";
            selfCastCfg.wfe.AutocastToggleKey = "Space";
            selfCastCfg.smartCast.inventory = true;
            selfCastCfg.smartCast.slots[0] = VK_SPACE;
            check(!HotSettingsKeys::Valid(selfCastCfg),
                "HotSettingsKeys detects cross-feature conflict on non-modifier SelfCastKey/AutocastToggleKey");
            selfCastCfg.smartCast.slots[0] = 'Z';
            check(HotSettingsKeys::Valid(selfCastCfg) && !HotSettingsKeys::WindowsAvailable(selfCastCfg, { VK_SPACE, 0 }),
                "HotSettingsKeys allows pure modifier SelfCastKey while reserving non-modifier AutocastToggleKey against Windows chat hotkeys");

            // Round 8: WindowsChatKey rejects unknown/duplicate modifiers and LWIN+/RWIN+ while parsing valid chords
            check(!static_cast<bool>(HotSettingsKeys::WindowsChatKey("Foo+Enter")) &&
                !static_cast<bool>(HotSettingsKeys::WindowsChatKey("Ctrl+Ctrl+Enter")) &&
                !static_cast<bool>(HotSettingsKeys::WindowsChatKey("LWin+F1")) &&
                !static_cast<bool>(HotSettingsKeys::WindowsChatKey("RWin+Enter")) &&
                HotSettingsKeys::WindowsChatKey("Ctrl+Alt+Enter").code == VK_RETURN &&
                HotSettingsKeys::WindowsChatKey("Ctrl+Alt+Enter").modifiers == 3u,
                "HotSettingsKeys::WindowsChatKey rejects unknown/duplicate modifiers and LWIN+/RWIN+ while accepting valid chords");

            // Round 8: SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite inspects without consuming so downstream ConsumeIfSynthetic still works
            {
                SmartCastSyntheticInput::ScopedSend scopedPeek(fakeHwnd, WM_KEYDOWN, VK_F5, 0x003F0001);
                check(SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(fakeHwnd, WM_KEYDOWN, VK_F5, 0x003F0001) &&
                    SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(fakeHwnd, WM_KEYDOWN, VK_F5, 0x003F0001) &&
                    SmartCastSyntheticInput::ConsumeIfSynthetic(fakeHwnd, WM_KEYDOWN, VK_F5, 0x003F0001) &&
                    !SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(fakeHwnd, WM_KEYDOWN, VK_F5, 0x003F0001),
                    "SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite peeks active/queued rewrites non-destructively until ConsumeIfSynthetic consumes them");
            }

            // Round 22: LanBroadcastEnhance + LanPeerIps cold parse, validation, and live SCW1 hot reload
            {
                DllLoader lanLoader;
                check(parse(lanLoader, R"({})") && !lanLoader.m_config.lanBroadcast.enhance && lanLoader.m_config.lanBroadcast.peerIps.empty(),
                    "Round 22 LanBroadcastEnhance defaults to false with empty peerIps");
                check(parse(lanLoader, R"({"LanBroadcastEnhance":true,"LanPeerIps":[" 26.11.22.33 ","100.64.0.10:6112",""]})") &&
                      lanLoader.m_config.lanBroadcast.enhance &&
                      lanLoader.m_config.lanBroadcast.peerIps.size() == 2 &&
                      lanLoader.m_config.lanBroadcast.peerIps[0] == "26.11.22.33" &&
                      lanLoader.m_config.lanBroadcast.peerIps[1] == "100.64.0.10:6112",
                    "Round 22 parser accepts LanBroadcastEnhance and trims/filters LanPeerIps");
                check(!parse(lanLoader, R"({"LanBroadcastEnhance":"yes"})") &&
                      !parse(lanLoader, R"({"LanPeerIps":"26.1.2.3"})") &&
                      !parse(lanLoader, R"({"LanPeerIps":[123]})"),
                    "Round 22 parser rejects malformed LanBroadcastEnhance or non-string LanPeerIps");

                const std::string folder = "lan-hot-reload-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount());
                CreateDirectoryA(folder.c_str(), nullptr);
                lanLoader.m_basePath = folder;
                parse(lanLoader, R"({"LanBroadcastEnhance":false})");
                const std::string cfgPath = folder + "\\config.json";
                { std::ofstream out(cfgPath); out << R"({"LanBroadcastEnhance":true,"LanPeerIps":["26.88.77.66"]})"; }
                check(lanLoader.ReloadSettings() == static_cast<uint32_t>(GameWindowControls::ReloadResult::Applied) &&
                      lanBroadcastSeen.enhance && lanBroadcastSeen.peerIps.size() == 1 && lanBroadcastSeen.peerIps[0] == "26.88.77.66",
                    "Round 22 live ReloadSettings updates LanBroadcastBridge configuration on the fly");
                DeleteFileA(cfgPath.c_str());
                RemoveDirectoryA(folder.c_str());
            }

            // Round 27: VR-01 placeholder "填入ID", VR-04 null ReloadSettingsKey, NC-19 GetConfigStringHook result==0, VR-03 elevated ProgramData path
            {
                check(PlayerNameBridge::Detail::IsDefaultPlaceholder(u8"填入ID"),
                    "Round 27 VR-01 PlayerNameBridge recognizes launcher default placeholder 填入ID");
                {
                    const std::string vr01Dir = "vr01-name-fallback-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount());
                    std::error_code ec;
                    const std::filesystem::path everDir = std::filesystem::path(vr01Dir) / "war3launch" / "bin";
                    std::filesystem::create_directories(everDir, ec);
                    {
                        std::ofstream out(everDir / "EverConfig.cfg", std::ios::binary);
                        out << u8"[MapTest]\r\nUserName = 自訂名稱\r\n";
                    }
                    check(PlayerNameBridge::ResolveConfiguredName(vr01Dir, u8"填入ID") == u8"自訂名稱",
                        "Round 27 VR-01 ResolveConfiguredName falls back to EverConfig instead of using 填入ID placeholder");
                    std::filesystem::remove_all(vr01Dir, ec);
                }
                PlayerNameBridge::Sync("", u8"自訂名稱");

                DllLoader nullReloadLoader;
                check(parse(nullReloadLoader, R"({"ReloadSettingsKey":null,"Cheat":true})") &&
                      nullReloadLoader.m_config.reloadSettingsKey.empty() &&
                      nullReloadLoader.m_config.cheatEnabled,
                    "Round 27 VR-04 config parser accepts explicit null ReloadSettingsKey without rejecting config");

                char uninitBuf[64]{};
                std::strcpy(uninitBuf, "ResidualStackName");
                PlayerNameBridge::Detail::g_getConfigString = [](uintptr_t, uintptr_t, uint32_t, char*, uint32_t) -> uint32_t {
                    return 0; // Failure without touching caller output buffer
                };
                check(PlayerNameBridge::Detail::GetConfigStringHook(0, 0, PlayerNameBridge::kSlotUserLocal, uninitBuf, sizeof(uninitBuf)) == 1 &&
                      std::string(uninitBuf) == u8"自訂名稱",
                    "Round 27 NC-19 GetConfigStringHook ignores uninitialized outBuf when original returns 0");
                std::strcpy(uninitBuf, "ResidualCampaign");
                check(PlayerNameBridge::Detail::GetConfigStringHook(0, 0, PlayerNameBridge::kSlotCampaignProfile, uninitBuf, sizeof(uninitBuf)) == 1 &&
                      std::string(uninitBuf) == u8"自訂名稱",
                    "Round 27 NC-19 GetConfigStringHook substitutes campaign profile when original returns 0");
                PlayerNameBridge::Detail::g_getConfigString = nullptr;

                wchar_t savedProgramData[4096]{};
                const DWORD savedPdLen = GetEnvironmentVariableW(L"ProgramData", savedProgramData, _countof(savedProgramData));
                const auto elevatedDir = JapiEmbeddedRuntime::GetProtectedElevatedRuntimeDirectory(L"D:\\War3", false);
                check(!elevatedDir.empty() &&
                      elevatedDir.wstring().find(L"\\WC3\\SodaFat\\Runtime\\" + JapiEmbeddedRuntime::ComputeFolderHash(L"D:\\War3")) != std::wstring::npos,
                    "Round 27 VR-03 elevated runtime directory resolves under ProgramData");
                SetEnvironmentVariableW(L"ProgramData", nullptr);
                const auto missingPdDir = JapiEmbeddedRuntime::GetProtectedElevatedRuntimeDirectory(L"D:\\War3", false);
                if (savedPdLen > 0 && savedPdLen < _countof(savedProgramData)) {
                    SetEnvironmentVariableW(L"ProgramData", savedProgramData);
                }
                check(missingPdDir.empty(),
                    "Round 27 VR-03 elevated runtime directory fails closed when ProgramData is unavailable without falling back to TEMP");
            }
        }
        return failures == 0 ? 0 : 1;
    }
};

int main(int argc, char** argv) {
    if(argc>2&&std::string(argv[1])=="--shared-chat-parity")return DllLoaderTests::SharedChatParity(argv[2]);
    if(argc>2&&std::string(argv[1])=="--shared-parity")return DllLoaderTests::SharedParity(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--hotkey-parity") return DllLoaderTests::HotkeyParity(argv[2]);
    if (argc > 2 && std::string(argv[1]) == "--archive-original") return DllLoaderTests::OriginalArchive(argv[2]);
    return argc > 1 && std::string(argv[1]) == "--archive-lifetime" ? DllLoaderTests::ArchiveLifetime() : DllLoaderTests::Run();
}

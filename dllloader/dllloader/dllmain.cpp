#include "pch.h"
#include <Windows.h>
#include <fstream>
#include <string>
#include <vector>
#include <algorithm>
#include <Shlwapi.h>
#include <map>
#include <memory>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <sstream>
#include "third_party/nlohmann/json.hpp"
#include "MemoryGuardSettings.h"
#include "TradeDisplay.h"
#include "MapReveal.h"
#include "AssistIntegration.h"
#include "AssistSourceConfig.h"
#include "AssistFeatureOwnership.h"
#include "AssistSourceRuntime.h"
#include "AssistSourceCamera.h"
#include "GameWindowControls.h"
#include "GameShortcutReservation.h"
#include "GameWindowControlsBridge.h"
#include "SharedFeatureSettings.h"
#include "SharedChatSettings.h"
#include "FullScreenSwitcher.h"
#include "GameOptSettings.h"
#include "DeferredLoad.h"
#include "JassDebug.h"
#include "UnitInfoSettings.h"
#include "SmartCastProbe.h"
#include "SmartCastSettings.h"
#include "MapFileCapture.h"
#include "LanBroadcastBridge.h"
#include "ResourceArchive.h"
#include "PlayerNameBridge.h"
#include "PlatformPlayerName.h"
#include "JapiEmbeddedRuntime.h"
#include "BuiltInFontRuntime.h"
#include "LoaderWinUtils.h"

BOOL WINAPI StormBreakerEmbeddedEntry(HMODULE, DWORD, LPVOID);

#pragma comment(lib, "Shlwapi.lib")

// 日誌級別枚舉
enum class LoaderLogLevel {
    DEBUG_LEVEL = 0,
    INFO_LEVEL = 1,
    WARNING_LEVEL = 2,
    ERROR_LEVEL = 3
};

#include "ModuleConfig.h"
#include "HotSettingsRuntime.h"
#include "HotSettingsKeys.h"
#include "CodePatchThreads.h"
#include "MemoryGuardRuntime.h"
#include "AssistSharedCore.h"

// DLL 載入器類
class DllLoader {
    friend struct DllLoaderTests;
private:
    std::vector<HMODULE> m_loadedModules;
    // Storm owns these read-only resources until process exit; worker detach is irrelevant.
    std::vector<std::pair<std::wstring, HANDLE>> m_resourceArchives;
    // True while external modules load inside DllMain (legacy timing). No waiting is allowed then.
    bool m_underLoaderLock = false;
    bool m_builtInsStarted = false;
    bool m_wfeFeaturesDeferred = false;
    bool m_wfeInitialized = false;
    bool m_reloadingSettings=false;
    std::unique_ptr<std::ofstream> m_logFile;
    std::mutex m_logMutex;
    std::string m_basePath;
    ModuleConfig m_config;
    LoaderLogLevel m_logLevel = LoaderLogLevel::INFO_LEVEL;

public:
    DllLoader() = default;
    ~DllLoader();

    bool Initialize();
    void LoadAllModules();
    void PrepareLoaderLockSafeEarlyHooks();
    void StartBuiltInModules(bool underLoaderLock = false);
    void LoadExternalModules(bool underLoaderLock = false);
    // Called from DllMain: arms the deferred load on the main thread's next message, or falls back to legacy timing.
    void ScheduleExternalModules();
    void LogDeferredStart();
    void LogBuiltInFailure(const char* detail);
    void Cleanup();

private:
    // 日誌相關
    void InitializeLogging();
    void WriteLog(LoaderLogLevel level, const std::string& message);
    void WriteLog(LoaderLogLevel level, const std::string& message, const std::string& category);
    std::string GetLoaderLogLevelString(LoaderLogLevel level);
    std::string GetCurrentTimeString();
    void SetLoaderLogLevel(LoaderLogLevel level) { m_logLevel = level; }
    void FlushLog();

    // 配置相關
    bool LoadConfiguration();
    bool ParseJsonConfig(const std::string& configPath,ModuleConfig* live=nullptr);
    uint32_t ReloadSettings();
    uint32_t SettingsStatus();
    uint32_t InputKeyAvailable(uint32_t);
    void ApplyLoaderLogLevelFromConfig();

    // 模組載入相關
    std::string GetWar3InstallPath();
    bool SafeLoadLibrary(const std::string& path, const std::string& description);
    bool IsDllReady(HMODULE hModule, const std::string& description);
    void LoadExtensions();
    void LoadConfiguredModules();
    void StartConfiguredBuiltIns();
    void LoadConfiguredExternal();
    void EnsureBuiltInFontReady(bool logReady);
    template <typename InitFn>
    bool StartDeferredBuiltIn(const char* category, const char* lockMsg, const char* okMsg, InitFn&& initFn, bool* flag = nullptr);
    void CleanupOldLogs(const std::string& directory, size_t keep);
    bool CheckDependencies(const std::string& modulePath);
    void UnloadAllModules();

    // 工具函數
    bool CreateDirectoryIfNotExists(const std::string& path);
    std::vector<std::string> FindExtensionModules(const std::string& directory);
    bool IsPathSafe(const std::string& path);
    bool IsFileSignatureValid(const std::string& filePath);
};

// 全域實例
static std::unique_ptr<DllLoader> g_dllLoader;

#include "LoaderLogger.h"

// SEH isolation for third-party code. These functions must not own C++ objects with destructors.
// Returns false when the call raised a structured exception (access violation etc.).
static bool GuardedLoadLibrary(const wchar_t* path, HMODULE* result) {
    __try { *result = LoadLibraryW(path); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { *result = nullptr; return false; }
}

static bool GuardedCallVoid(FARPROC function) {
    __try { reinterpret_cast<void(*)()>(function)(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool GuardedCallBool(FARPROC function, bool* result) {
    __try { *result = reinterpret_cast<bool(*)()>(function)(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { *result = false; return false; }
}

// DllLoader 實現
DllLoader::~DllLoader() {
    Cleanup();
}

bool DllLoader::Initialize() {
    try {
        // Resolve the base path first so logs always go to <game>\Logs, not the current directory.
        m_basePath = GetWar3InstallPath();
        const bool fallback = m_basePath.empty();
        if (fallback) m_basePath = ".";
        InitializeLogging();
        WriteLog(LoaderLogLevel::INFO_LEVEL, "=== DLL Loader Initializing ===", "INIT");
        if (fallback)
            WriteLog(LoaderLogLevel::WARNING_LEVEL, "Using fallback path: " + m_basePath, "INIT");
        else
            WriteLog(LoaderLogLevel::INFO_LEVEL, "War3 Install Path: " + m_basePath, "INIT");

        if (!LoadConfiguration()) {
            WriteLog(LoaderLogLevel::WARNING_LEVEL, "Failed to load configuration, using defaults", "CONFIG");
        }

        WriteLog(LoaderLogLevel::INFO_LEVEL, "DLL Loader initialized successfully", "INIT");
        return true;
    }
    catch (const std::exception& e) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Failed to initialize DLL Loader: " + std::string(e.what()));
        return false;
    }
}

#include "LoaderConfigParser.h"
#include "LoaderModuleValidator.h"

static int ExtensionPriority(const std::string& path) {
    const char* extension = PathFindExtensionA(path.c_str());
    if (_stricmp(extension, ".asi") == 0) return 0;
    if (_stricmp(extension, ".mix") == 0) return 1;
    if (_stricmp(extension, ".dll") == 0) return 2;
    return 3;
}

std::vector<std::string> DllLoader::FindExtensionModules(const std::string& directory) {
    std::vector<std::string> files;

    // 安全檢查
    if (!IsPathSafe(directory)) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Unsafe directory path: " + directory, "SECURITY");
        return files;
    }

    const std::wstring searchPath = Widen(directory + "\\*");
    WIN32_FIND_DATAW findData;
    HANDLE hFind = FindFirstFileW(searchPath.c_str(), &findData);

    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::string fullPath = directory + "\\" + Narrow(findData.cFileName);
                if (ExtensionPriority(fullPath) == 3) continue;

                // 安全檢查每個文件
                if (IsPathSafe(fullPath) && IsFileSignatureValid(fullPath)) {
                    files.push_back(fullPath);
                } else {
                    WriteLog(LoaderLogLevel::WARNING_LEVEL, "Skipping unsafe or invalid file: " + fullPath, "SECURITY");
                }
            }
        } while (FindNextFileW(hFind, &findData));
        FindClose(hFind);
    }

    std::sort(files.begin(), files.end(), [](const auto& left, const auto& right) {
        const auto leftPriority = ExtensionPriority(left);
        const auto rightPriority = ExtensionPriority(right);
        return leftPriority == rightPriority ? left < right : leftPriority < rightPriority;
    });

    return files;
}

void DllLoader::LoadExtensions() {
    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== Starting LoadExtensions ===");

    std::string extensionsPath = m_basePath + "\\Extensions";

    // One scan, preserving ASI -> MIX -> DLL and lexical order within each group.
    const auto modules = FindExtensionModules(extensionsPath);
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Found " + std::to_string(modules.size()) + " extension modules");
    static constexpr const char* descriptions[] = { "ASI Extension", "MIX Extension", "DLL Extension" };
    struct SkipRule { const char* name; const char* category; const char* message; bool appendPath; };
    static constexpr SkipRule kSkipRules[] = {
        { "JassDebug.dll", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "ShowUnitInfo.dll", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "SodaFatPlatformName.dll", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "FontOptimization.dll", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "SodaFat.dll", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "WFEDll.dll", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "WFE.mix", "BUILTIN", "Skipping replaced standalone module; use built-in setting: ", true },
        { "WarcraftHelper.dll", "HELPER", "Skipping standalone game optimization module; built-in core is always initialized", false },
        { "FullScreenSwitcher.dll", "FULLSCREEN", "Skipping standalone fullscreen switcher; use built-in setting: ", true },
        { "ShowTrade.dll", "TRADE", "Skipping standalone trade display; use built-in ShowTrade setting: ", true },
        { "StormBreaker.dll", "MEMORY", "Skipping standalone memory guard module; use built-in memory settings: ", true },
        { "StormBreaker.asi", "MEMORY", "Skipping standalone memory guard module; use built-in memory settings: ", true },
        { "StormBreaker.PathCapUnlock.dll", "MEMORY", "Skipping standalone memory guard module; use built-in memory settings: ", true },
    };
    for (const auto& path : modules) {
        const auto name = PathFindFileNameA(path.c_str());
        bool skipped = false;
        for (const auto& rule : kSkipRules) {
            if (_stricmp(name, rule.name) == 0) {
                WriteLog(LoaderLogLevel::WARNING_LEVEL, rule.appendPath ? (std::string(rule.message) + path) : std::string(rule.message), rule.category);
                skipped = true;
                break;
            }
        }
        if (!skipped) SafeLoadLibrary(path, descriptions[ExtensionPriority(path)]);
    }

    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== LoadExtensions completed ===");
}

// Synchronous built-in + external pass. The production DllMain path uses StartBuiltInModules +
// ScheduleExternalModules instead; native ConfigTests drive this entry point directly.
void DllLoader::LoadConfiguredModules() {
    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== Starting LoadConfiguredModules ===");
    StartConfiguredBuiltIns();
    LoadConfiguredExternal();
    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== LoadConfiguredModules completed ===");
}

// Code compiled into this DLL. It does not call LoadLibrary, so it may run during DLL_PROCESS_ATTACH
// and keeps its hooks installed as early as before.
template <typename InitFn>
bool DllLoader::StartDeferredBuiltIn(const char* category, const char* lockMsg, const char* okMsg, InitFn&& initFn, bool* flag) {
    if (m_underLoaderLock) {
        if (flag) *flag = false;
        WriteLog(LoaderLogLevel::WARNING_LEVEL, lockMsg, category);
        return false;
    }
    if (const auto error = initFn()) {
        if (flag) *flag = false;
        WriteLog(LoaderLogLevel::WARNING_LEVEL, error, category);
        return false;
    }
    if (okMsg) WriteLog(LoaderLogLevel::INFO_LEVEL, okMsg, category);
    return true;
}

void DllLoader::EnsureBuiltInFontReady(bool logReady) {
    const uint8_t* fontBytes = nullptr;
    uint32_t fontSize = 0;
    if (BuiltInFontRuntime::GetBuiltInFontBytes(&fontBytes, &fontSize)) {
        BuiltInFontRuntime::EnsureHooksInstalled();
        if (logReady) WriteLog(LoaderLogLevel::INFO_LEVEL, "Built-in Pan-CJK font ready (" + std::to_string(fontSize) + " bytes)", "FONT");
    }
}

void DllLoader::StartConfiguredBuiltIns() {
    if (!m_underLoaderLock) PlayerNameBridge::Sync(m_basePath, m_config.playerName);
    if (m_config.platformPlayerNameEnabled || m_config.platformLocalValuesEnabled) {
        if (StartDeferredBuiltIn("PLATFORM_NAME",
                "Platform compatibility requires deferred loading outside DllMain; skipped under loader lock",
                "Built-in platform compatibility scheduled; see Logs\\platform-player-name.log",
                [&] { return PlatformPlayerName::Schedule(m_config.platformPlayerNameEnabled, m_config.platformLocalValuesEnabled, m_config.platformSimulation); })) {
            PlatformPlayerName::PollNow();
        } else {
            m_config.platformPlayerNameEnabled = false;
            m_config.platformLocalValuesEnabled = false;
        }
    }
    if (m_config.memoryOptimizationEnabled) {
        if (m_underLoaderLock) {
            m_config.memoryOptimizationEnabled = false;
            WriteLog(LoaderLogLevel::WARNING_LEVEL, "Built-in memory guard requires deferred loading outside DllMain; skipped under loader lock", "MEMORY");
        } else {
            const bool externalLoaded = GetModuleHandleW(L"StormBreaker.dll") ||
                GetModuleHandleW(L"StormBreaker.asi") || GetModuleHandleW(L"StormBreaker.PathCapUnlock.dll");
            const bool configured = StormBreakerRuntime::ApplyEnvironment(m_config.stormBreaker);
            HMODULE self = nullptr;
            if (externalLoaded) {
                m_config.memoryOptimizationEnabled = false;
                WriteLog(LoaderLogLevel::WARNING_LEVEL, "Standalone memory guard already loaded; built-in worker skipped to avoid duplicate hooks. Reinstall the new package to migrate old files.", "MEMORY");
            } else if (configured && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(&StormBreakerEmbeddedEntry), &self) &&
                    StormBreakerEmbeddedEntry(self, DLL_PROCESS_ATTACH, nullptr)) {
                WriteLog(LoaderLogLevel::INFO_LEVEL, "Built-in memory guard 1.3.0 worker scheduled; see StormBreaker/StormMemory.log for hook status", "MEMORY");
            } else {
                m_config.memoryOptimizationEnabled = false;
                WriteLog(LoaderLogLevel::ERROR_LEVEL, "Cannot start built-in memory guard", "MEMORY");
            }
        }
    }

    if (m_config.showTradeEnabled) {
        StartDeferredBuiltIn("TRADE",
            "Built-in trade display requires deferred loading outside DllMain; skipped under loader lock",
            "Built-in trade display enabled",
            [&] { return TradeDisplay::Initialize(m_config.tradeDisplay); },
            &m_config.showTradeEnabled);
    }

    if (!m_config.fullScreenSwitcherEnabled && !FullScreenSwitcher::Configure(m_config.fullscreen))
        WriteLog(LoaderLogLevel::WARNING_LEVEL, "Cannot prepare shared fullscreen settings", "FULLSCREEN");
    if (m_config.fullScreenSwitcherEnabled) {
        if (StartDeferredBuiltIn("FULLSCREEN",
                "Built-in fullscreen switcher requires deferred loading outside DllMain; skipped under loader lock",
                nullptr,
                [&] { return FullScreenSwitcher::Initialize(m_config.fullscreen); },
                &m_config.fullScreenSwitcherEnabled)) {
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Built-in fullscreen switcher started; shortcut=" + m_config.fullscreen.shortcut, "FULLSCREEN");
        }
    }
}

// External DLLs. Loaded on the game's main thread (deferred, or legacy DllMain timing): third-party
// Extensions such as BGM .mix files call Storm from their own DllMain and crash if they run
// concurrently with the game's main thread, so a background worker thread must never be used.
void DllLoader::LoadConfiguredExternal() {
    if (!m_underLoaderLock) {
        PlayerNameBridge::Sync(m_basePath, m_config.playerName);
        if (m_config.platformPlayerNameEnabled || m_config.platformLocalValuesEnabled) {
            PlatformPlayerName::PollNow();
        }
    }
    GameShortcutReservation::callback.store(WfeSourceRuntime::ReservesMessage,std::memory_order_release);
    if (!m_underLoaderLock) {
        WarcraftHelperIntegration::CompleteDeferredInit(true);
    }
    if(m_underLoaderLock)WarcraftHelperIntegration::RestoreWindowControls();
    else {
        const auto window=HotSettingsRuntime::WindowSettings(m_config);
        if(const auto error=GameWindowControls::Initialize(window,{WfeSourceRuntime::Active,WfeSourceRuntime::ReservesMessage,FullScreenSwitcher::ToggleWindow,FullScreenSwitcher::EnsureFullscreen,FullScreenSwitcher::ApplyStartup,WfeSourceRuntime::Status,[](){return g_dllLoader?g_dllLoader->ReloadSettings():0u;},[](){return g_dllLoader?g_dllLoader->SettingsStatus():0u;},[](uint32_t key){return g_dllLoader?g_dllLoader->InputKeyAvailable(key):0u;},FullScreenSwitcher::ReconcileDisplayChange})){
            WriteLog(LoaderLogLevel::WARNING_LEVEL,error,"WINDOW");WarcraftHelperIntegration::RestoreWindowControls();
        }
    }
    // Built-in crash tracking; installed here so its unhandled-exception filter
    // chains cleanly to the game's own handler.
    if (m_config.crashTrackingEnabled) {
        if (const auto error = JassDebug::Install())
            WriteLog(LoaderLogLevel::WARNING_LEVEL, error, "CRASH");
        else
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Built-in JASS crash tracking installed", "CRASH");
    }

    if (m_config.mapHackEnabled) {
        StartDeferredBuiltIn("MAPREVEAL",
            "Built-in map reveal requires deferred loading outside DllMain; skipped under loader lock",
            "Built-in map reveal initialized; see Logs/map-reveal.log",
            [&] { return MapReveal::Initialize(m_config.mapReveal, WfeSourceCamera::AdjustDistance); },
            &m_config.mapHackEnabled);
    }

    if (m_config.smartCast.inventory || m_config.smartCast.smartCast) {
        StartDeferredBuiltIn("SMARTCAST",
            "Smart cast requires deferred loading outside DllMain; skipped under loader lock",
            "In-game inventory remap / smart cast installed",
            [&] { return SmartCast::Initialize(m_config.smartCast); });
    } else SmartCast::ReserveDisabled();
    if (m_config.smartCastProbe && !m_underLoaderLock) {
        if (const auto error = SmartCastProbe::Initialize(m_basePath))
            WriteLog(LoaderLogLevel::WARNING_LEVEL, error, "PROBE");
        else
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Smart cast probe armed (Ctrl+F9 -> Logs\\smartcast-probe.txt)", "PROBE");
    }
    if (m_config.showUnitInfoEnabled) {
        StartDeferredBuiltIn("UNITINFO",
            "Built-in unit info requires deferred loading outside DllMain; skipped under loader lock",
            "Built-in unit info installed",
            [&] { return UnitInfo::Initialize(m_config.unitInfo, [](){ return GameWindowControlsBridge::Active() || WfeSourceRuntime::Active(); }); },
            &m_config.showUnitInfoEnabled);
    }
    if (m_config.cheatEnabled) {
        m_wfeInitialized = StartDeferredBuiltIn("WFE",
            "Game assistance requires deferred loading outside DllMain; skipped in legacy loading mode",
            "Built-in game assistance initialized with launcher settings",
            [&] { return WfeIntegration::Initialize(ResolveRuntimeWfe(m_config.wfe, m_config.warcraftHelper, m_config.showUnitInfoEnabled, m_config.unitInfo, m_config.sharedFeatures.refreshRate)); },
            &m_config.cheatEnabled);
    }
}

void DllLoader::PrepareLoaderLockSafeEarlyHooks() {
    if (!m_config.legacyExtensionLoading) {
        if (HMODULE hGame = GetModuleHandleW(L"Game.dll")) JapiEmbeddedRuntime::RepairRelocatedLanguageFixPatch(hGame);
    }
    EnsureBuiltInFontReady(true);
}

void DllLoader::StartBuiltInModules(bool underLoaderLock) {
    if (m_builtInsStarted) return;
    m_builtInsStarted = true;
    m_underLoaderLock = underLoaderLock;
    if (m_config.legacyExtensionLoading && !underLoaderLock) {
        if (JapiEmbeddedRuntime::InitializeIfNeeded(m_basePath, false)) {
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Embedded JAPI runtime ready inside SodaFat.mix", "JAPI");
        }
    } else if (HMODULE hGame = GetModuleHandleW(L"Game.dll")) {
        JapiEmbeddedRuntime::RepairRelocatedLanguageFixPatch(hGame);
    }
    EnsureBuiltInFontReady(true);
    if (!underLoaderLock) {
        const bool wfeWillStart = !m_config.legacyExtensionLoading && WfeIntegration::CanInitialize();
        m_wfeFeaturesDeferred = wfeWillStart;
        const auto helper = ResolveHelperFeatures(m_config.warcraftHelper, m_config.wfe, wfeWillStart);
        if (const auto error = WarcraftHelperIntegration::Initialize(helper))
            WriteLog(LoaderLogLevel::WARNING_LEVEL, error, "HELPER");
        else
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Built-in game optimization initialization completed", "HELPER");
    } else {
        WriteLog(LoaderLogLevel::WARNING_LEVEL, "Built-in game optimization requires deferred loading outside DllMain; skipped under loader lock", "HELPER");
    }
    StartConfiguredBuiltIns();
}

void DllLoader::LoadExternalModules(bool underLoaderLock) {
    m_underLoaderLock = underLoaderLock;
    try {
        const bool hadJapiBefore = (GetModuleHandleW(L"ydbase.dll") != nullptr || GetModuleHandleW(L"yd_loader.dll") != nullptr);
        if (!underLoaderLock && JapiEmbeddedRuntime::InitializeIfNeeded(m_basePath, false) && !hadJapiBefore) {
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Embedded JAPI runtime ready inside SodaFat.mix", "JAPI");
        }
        EnsureBuiltInFontReady(false);
        if (!underLoaderLock) {
            if (const auto error = MapFileCapture::Initialize()) WriteLog(LoaderLogLevel::WARNING_LEVEL, error, "MAP");
            if (const auto error = LanBroadcastBridge::Initialize(m_config.lanBroadcast)) WriteLog(LoaderLogLevel::WARNING_LEVEL, error, "LAN");
        }
        if (!underLoaderLock || m_config.legacyExtensionLoading) {
            LoadExtensions();
        } else {
            WriteLog(LoaderLogLevel::WARNING_LEVEL, "Skipped external extension loading under DllMain loader lock", "LOADER");
        }
        LoadConfiguredExternal();
        WriteLog(LoaderLogLevel::INFO_LEVEL, "Total loaded modules: " + std::to_string(m_loadedModules.size()), "LOADER");
    }
    catch (const std::exception& e) {
        try { WriteLog(LoaderLogLevel::ERROR_LEVEL, "Exception in LoadExternalModules: " + std::string(e.what()), "LOADER"); } catch (...) {}
    }
    catch (...) {
        try { WriteLog(LoaderLogLevel::ERROR_LEVEL, "Unknown exception in LoadExternalModules", "LOADER"); } catch (...) {}
    }
    try {
        if(m_wfeFeaturesDeferred&&!m_wfeInitialized&&!underLoaderLock){
            if(const auto error=WfeSharedCore::Initialize(ResolveSharedCore(m_config.warcraftHelper,m_config.wfe,m_config.sharedFeatures.refreshRate)))WriteLog(LoaderLogLevel::WARNING_LEVEL,error,"SHARED_CORE");
            else WriteLog(LoaderLogLevel::INFO_LEVEL,"Shared FPS/map-limit settings ready (game assistance remains off)","SHARED_CORE");
        }
        if (m_wfeFeaturesDeferred && !m_wfeInitialized&&!WfeSharedCore::Active()) {
            if (const auto error = WarcraftHelperIntegration::RestoreDeferredFeatures(m_config.warcraftHelper))
                WriteLog(LoaderLogLevel::WARNING_LEVEL, error, "HELPER");
            else
                WriteLog(LoaderLogLevel::INFO_LEVEL, "Game assistance did not start; original FPS/map-limit settings restored", "HELPER");
            m_wfeFeaturesDeferred = false;
        }
    }
    catch (const std::exception& e) {
        try { WriteLog(LoaderLogLevel::ERROR_LEVEL, "Exception in shared-core fallback: " + std::string(e.what()), "LOADER"); } catch (...) {}
    }
    catch (...) {
        try { WriteLog(LoaderLogLevel::ERROR_LEVEL, "Unknown exception in shared-core fallback", "LOADER"); } catch (...) {}
    }
    m_underLoaderLock = false;
    try { FlushLog(); } catch (...) {}
}

static void DeferredExternalLoad() {
    if (!g_dllLoader) return;
    try { g_dllLoader->LogDeferredStart(); } catch (...) {}
    try {
        g_dllLoader->StartBuiltInModules();
    }
    catch (const std::exception& e) {
        try { g_dllLoader->LogBuiltInFailure(e.what()); } catch (...) {}
    }
    catch (...) {
        try { g_dllLoader->LogBuiltInFailure("Unknown exception"); } catch (...) {}
    }
    try {
        g_dllLoader->LoadExternalModules(false);
    }
    catch (...) {
        OutputDebugStringA("Unhandled exception in DeferredExternalLoad\n");
    }
}

void DllLoader::LogDeferredStart() {
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Deferred load triggered on thread " + std::to_string(GetCurrentThreadId()), "LOADER");
}

void DllLoader::LogBuiltInFailure(const char* detail) {
    WriteLog(LoaderLogLevel::ERROR_LEVEL, std::string("Exception in StartBuiltInModules: ") + (detail ? detail : ""), "LOADER");
}

void DllLoader::ScheduleExternalModules() {
    if (m_config.legacyExtensionLoading) {
        WriteLog(LoaderLogLevel::INFO_LEVEL, "LegacyExtensionLoading enabled; loading external modules inside DllMain", "LOADER");
    } else if (DeferredLoad::Arm(&DeferredExternalLoad)) {
        GameWindowControls::Announce();
        WriteLog(LoaderLogLevel::INFO_LEVEL, "Built-in and external modules deferred until thread " + std::to_string(DeferredLoad::OwnerThread()) +
            " retrieves its next message (main thread, outside loader lock)", "LOADER");
        FlushLog();
        return;
    } else {
        WriteLog(LoaderLogLevel::WARNING_LEVEL, "Cannot install deferred message hook (error " + std::to_string(GetLastError()) + "); falling back to loading modules inside DllMain", "LOADER");
    }
    try {
        StartBuiltInModules(true);
    }
    catch (const std::exception& e) {
        LogBuiltInFailure(e.what());
    }
    catch (...) {
        LogBuiltInFailure("Unknown exception");
    }
    LoadExternalModules(true);
}

// Synchronous variant (tests and tools). DllMain uses PrepareLoaderLockSafeEarlyHooks + ScheduleExternalModules.
void DllLoader::LoadAllModules() {
    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== Starting LoadAllModules ===", "LOADER");
    try {
        StartBuiltInModules(false);
    }
    catch (const std::exception& e) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Exception in StartBuiltInModules: " + std::string(e.what()), "LOADER");
    }
    LoadExternalModules();
    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== LoadAllModules completed ===", "LOADER");
}

void DllLoader::Cleanup() {
    WriteLog(LoaderLogLevel::INFO_LEVEL, "=== DLL_PROCESS_DETACH ===", "CLEANUP");

    try {
        // 使用新的卸載方法
        UnloadAllModules();

        // 最後關閉日誌文件
        FlushLog();
        if (m_logFile && m_logFile->is_open()) {
            WriteLog(LoaderLogLevel::INFO_LEVEL, "Closing log file...", "CLEANUP");
            m_logFile->close();
        }
    }
    catch (...) {
        // 在清理過程中不應該拋出異常
        // 使用 OutputDebugString 作為最後的日誌手段
        OutputDebugStringA("Exception during DLL cleanup");
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        try {
            // Pin this module: hooks reference it for the life of the process,
            // so a stray FreeLibrary must never unmap it.
            HMODULE pinned = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                reinterpret_cast<LPCWSTR>(hModule), &pinned);
            g_dllLoader = std::make_unique<DllLoader>();
            if (g_dllLoader->Initialize()) {
                // Only loader-lock-safe memory/IAT hooks run inside DllMain; thread creation and
                // Detour transactions run on the main thread's first message outside the loader lock.
                g_dllLoader->PrepareLoaderLockSafeEarlyHooks();
                g_dllLoader->ScheduleExternalModules();
            }
        }
        catch (const std::exception& e) {
            OutputDebugStringA("DLL Loader initialization failed: ");
            OutputDebugStringA(e.what());
            OutputDebugStringA("\n");
            return FALSE;
        }
        catch (...) {
            OutputDebugStringA("DLL Loader initialization failed: unknown exception\n");
            return FALSE;
        }
        break;

    case DLL_PROCESS_DETACH:
        GameWindowControls::RequestStop();
        MapFileCapture::RequestStop();
        LanBroadcastBridge::RequestStop();
        FullScreenSwitcher::RequestStop();
        WarcraftHelperIntegration::RequestStop();
        // On process termination (lpReserved != nullptr) a worker may have been killed while holding
        // m_logMutex or the CRT heap lock; avoid heap allocations/deallocations and Detours unhooking,
        // and release ownership so CRT atexit never runs ~DllLoader() during teardown.
        if (lpReserved != nullptr) {
            (void)g_dllLoader.release();
        } else {
            PlatformPlayerName::RequestStop();
            MapReveal::RequestStop();
            if (g_dllLoader) {
                g_dllLoader.reset();
            }
        }
        break;
    }
    return TRUE;
}


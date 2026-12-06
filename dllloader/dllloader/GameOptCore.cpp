#include <Windows.h>
#include <atomic>
#include <exception>
#include "GameOptCore.h"
#include "GameOptWideScreen.h"

namespace {
WarcraftHelperSettings g_settings;
bool g_started = false;
DWORD g_owner = 0;
bool g_replayInstalled = false;
bool g_hpBarInstalled = false;
Helper* g_helper = nullptr;
ShowHPBar* g_reloadHpBar = nullptr;

template<class Plugin>
bool RestoreFeature(bool requested, bool& started, std::atomic<bool>& enabled, Plugin& plugin, const char* name) {
    if (!requested || started) return true;
    const bool previous = enabled.load();
    enabled = true;
    try {
        plugin.Start();
        started = true;
        return true;
    } catch (const std::exception& error) {
        enabled = previous;
        OutputDebugStringA("WarcraftHelper fallback: ");
        OutputDebugStringA(name);
        OutputDebugStringA(": ");
        OutputDebugStringA(error.what());
        OutputDebugStringA("\n");
        return false;
    }
}

template<class Plugin>
bool EnsureReloadPlugin(
    bool requested,
    bool& installed,
    bool savedFlag,
    std::atomic<bool>& configFlag,
    Plugin* helperPlugin,
    Plugin** trackOut = nullptr) {
    if (!requested || installed) return true;
    configFlag = true;
    try {
        static Plugin s_fallback;
        Plugin* plugin = helperPlugin ? helperPlugin : &s_fallback;
        if (trackOut) *trackOut = plugin;
        plugin->Start();
        const bool ok = !plugin->StartFailed();
        if (ok) installed = true;
        configFlag = savedFlag;
        return ok;
    } catch (...) {
        configFlag = savedFlag;
        return false;
    }
}
} // namespace

Config::Config() {
    m_unlockFps = g_settings.unlockFPS;
    m_showFps = g_settings.showFPS;
    m_wideScreen = g_settings.wideScreen;
    m_fullScreen = g_settings.autoFullScreen;
    m_runtimeWideScreenToggle = g_settings.runtimeWideScreenToggle;
    m_sharedWindowControls = g_settings.runtimeSharedWindowControls;
    m_unlockMapSize = g_settings.unlockMapSize;
    m_showHpBar = g_settings.showHPBar;
    m_autoRep = g_settings.autoSaveReplay;
    m_fpsLimit = g_settings.fpsLimit;
    m_targetFps = g_settings.targetFps;
}
Config::~Config() = default;

Config* GetConfig() {
    static Config* value = new Config();
    return value;
}

namespace WarcraftHelperIntegration {
const char* Initialize(const WarcraftHelperSettings& settings) {
    if (g_started) return nullptr;
    if (GetModuleHandleW(L"WarcraftHelper.dll")) return "Standalone WarcraftHelper already loaded; internal helper skipped";
    auto* game = GetGameInstance();
    if (!game->IsWarcraft() || !game->GetGameDllBase()) return "WarcraftHelper requires a Warcraft III process with Game.dll";
    if (game->GetGameVersion() == Version::unknown) {
        return "WarcraftHelper: unsupported Game.dll version; no patches installed";
    }
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&Initialize), &module)) return "Cannot pin built-in WarcraftHelper";
    g_settings = settings;
    auto* helper = new Helper();
    g_helper = helper;
    g_started = true;
    g_owner = GetCurrentThreadId();
    const bool allLoaded = helper->LoadPlugins();
    g_replayInstalled = settings.autoSaveReplay && (!helper->GetAutoRep() || !helper->GetAutoRep()->StartFailed());
    g_hpBarInstalled = settings.showHPBar && (!helper->GetShowHPBar() || !helper->GetShowHPBar()->StartFailed());
    return allLoaded ? nullptr : "WarcraftHelper: some fixes failed; see debugger output for plugin details";
}

void RequestStop() {
    StopHelperWindowWorker();
    if (g_helper && g_helper->GetShowHPBar()) g_helper->GetShowHPBar()->RequestStop();
    if (g_reloadHpBar) g_reloadHpBar->RequestStop();
}

const char* Reload(const WarcraftHelperSettings& settings) {
    if (!g_started || g_owner != GetCurrentThreadId()) return "Game optimization is not active on this thread";
    if (settings.targetFps < 20 || settings.targetFps > 1000) return "Invalid game optimization frame limit";
    auto* config = GetConfig();
    if (!EnsureReloadPlugin(settings.autoSaveReplay, g_replayInstalled, g_settings.autoSaveReplay,
            config->m_autoRep, g_helper ? g_helper->GetAutoRep() : nullptr)) {
        return "Cannot install replay archive hook";
    }
    if (!EnsureReloadPlugin(settings.showHPBar, g_hpBarInstalled, g_settings.showHPBar,
            config->m_showHpBar, g_helper ? g_helper->GetShowHPBar() : nullptr, &g_reloadHpBar)) {
        return "Cannot install HP bar hook";
    }
    if (settings.wideScreen != g_settings.wideScreen) {
        if (!WarcraftHelperWideScreen::Available()) return "Widescreen hook was not available at startup";
        uint32_t previous = 0, written = 0;
        if (settings.wideScreen != WarcraftHelperWideScreen::Enabled() && !WarcraftHelperWideScreen::Toggle(previous, written)) {
            return "Cannot update widescreen";
        }
    }
    config->m_autoRep = settings.autoSaveReplay;
    config->m_fullScreen = settings.autoFullScreen;
    config->m_targetFps = settings.targetFps;
    config->m_wideScreen = settings.wideScreen;
    config->m_showHpBar = settings.showHPBar;
    g_settings = settings;
    return nullptr;
}

void RestoreWindowControls() {
    if (!g_started) return;
    GetConfig()->m_sharedWindowControls = false;
    static WindowFixer s_windowFixer;
    s_windowFixer.Start();
}

void CompleteDeferredInit(bool allowLoadLibrary) {
    if (!g_started) return;
    try {
        MultiInstance::EnsureWinsockHooks(allowLoadLibrary);
    } catch (const std::exception& e) {
        OutputDebugStringA("[WarcraftHelper] CompleteDeferredInit error: ");
        OutputDebugStringA(e.what());
        OutputDebugStringA("\n");
    }
}

const char* RestoreDeferredFeatures(const WarcraftHelperSettings& requested) {
    if (!g_started) return nullptr;
    auto* config = GetConfig();
    static SizeBypass s_sizeBypass;
    static UnlockFPS s_unlockFps;
    static ShowFPS s_showFps;
    static FpsLimiter s_fpsLimiter;
    bool ok = true;
    ok &= RestoreFeature(requested.unlockMapSize, g_settings.unlockMapSize, config->m_unlockMapSize, s_sizeBypass, "SizeBypass");
    ok &= RestoreFeature(requested.unlockFPS, g_settings.unlockFPS, config->m_unlockFps, s_unlockFps, "UnlockFPS");
    ok &= RestoreFeature(requested.showFPS, g_settings.showFPS, config->m_showFps, s_showFps, "ShowFPS");
    ok &= RestoreFeature(requested.fpsLimit, g_settings.fpsLimit, config->m_fpsLimit, s_fpsLimiter, "FpsLimiter");
    return ok ? nullptr : "WarcraftHelper could not restore some deferred FPS/map-size features; other requested features were attempted";
}
} // namespace WarcraftHelperIntegration

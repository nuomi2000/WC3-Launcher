#include <Windows.h>
#include <stdexcept>
#include <iostream>
#include "../../dllloader/dllloader/GameOptCore.cpp"

// Exercise the actual fallback coordinator with inert plugin starts. No game,
// memory patches or engine hooks are installed by this executable.
Game::Game() {}
Game::~Game() {}
Game* GetGameInstance() { static Game value; return &value; }
Version Game::GetGameVersion() { return Version::v127a; }
DWORD Game::GetGameDllBase() { return 1; }
bool Game::IsWarcraft() { return true; }
Helper::Helper() {}
Helper::~Helper() {}
bool Helper::LoadPlugins() { return true; }
void StopHelperWindowWorker() {}
static bool replayFail=false,wideEnabled=true;static unsigned replayStarts=0;
void AutoRep::Start(){++replayStarts;if(replayFail)throw std::runtime_error("replay preparation failed");}void AutoRep::Stop(){}
namespace WarcraftHelperWideScreen {bool Available(){return true;}bool Enabled(){return wideEnabled;}bool Toggle(uint32_t&,uint32_t&){wideEnabled=!wideEnabled;return true;}}
static unsigned failMask = 0;
static int calls[4]{}, failures = 0;
static unsigned windowStarts=0;
void WindowFixer::Start(){if(GetConfig()->m_sharedWindowControls)throw std::logic_error("shared controller was not released before legacy fallback");++windowStarts;}
void WindowFixer::Stop(){}
static void Check(bool ok, const char* name) {
    std::cout << (ok ? "PASS " : "FAIL ") << "S2 " << name << '\n'; if (!ok) ++failures;
}
static void Start(unsigned index, bool enabled) {
    ++calls[index];
    if (!enabled) throw std::logic_error("requested plugin flag was not enabled during startup");
    if (failMask & (1u << index)) throw std::runtime_error("owned fixture initialization failure");
}
void SizeBypass::Start() { ::Start(0, GetConfig()->m_unlockMapSize); }
void SizeBypass::Stop() {}
void UnlockFPS::Start() { ::Start(1, GetConfig()->m_unlockFps); }
void UnlockFPS::Stop() {}
void UnlockFPS::ResetD3D() {}
void UnlockFPS::ResetOpenGL() {}
void UnlockFPS::WriteFPSLimit() {}
void ShowFPS::Start() { ::Start(2, GetConfig()->m_showFps); }
void ShowFPS::Stop() {}
void FpsLimiter::Start() { ::Start(3, GetConfig()->m_fpsLimit); }
void FpsLimiter::Stop() {}
static unsigned hpBarStarts = 0;
void ShowHPBar::Start() { ++hpBarStarts; }
void ShowHPBar::Stop() {}
void MultiInstance::EnsureWinsockHooks(bool) {}
static void Reset() {
    g_settings.unlockMapSize = g_settings.unlockFPS = g_settings.showFPS = g_settings.fpsLimit = false;
    auto* config = GetConfig();
    config->m_unlockMapSize = config->m_unlockFps = config->m_showFps = config->m_fpsLimit = false;
    for (int& call : calls) call = 0;
}
int main() {
    WarcraftHelperSettings requested;
    requested.unlockMapSize = requested.unlockFPS = requested.showFPS = requested.fpsLimit = true;
    Check(!WarcraftHelperIntegration::RestoreDeferredFeatures(requested), "uninitialized helper performs no fallback work");
    WarcraftHelperIntegration::RestoreWindowControls();Check(windowStarts==0,"uninitialized helper cannot start a competing window worker");
    WarcraftHelperSettings deferred = requested;
    deferred.unlockMapSize = deferred.unlockFPS = deferred.showFPS = deferred.fpsLimit = false;
    deferred.runtimeSharedWindowControls=true;
    Check(!WarcraftHelperIntegration::Initialize(deferred), "initializes only the inert verified-host fixture");
    Check(GetConfig()->m_sharedWindowControls,"successful shared startup leaves the legacy window worker suppressed");
    WarcraftHelperIntegration::RestoreWindowControls();Check(windowStarts==1&&!GetConfig()->m_sharedWindowControls,"failed shared startup explicitly releases ownership before restoring the legacy window worker");
    for (unsigned mask : { 0u, 1u, 2u, 4u, 8u, 15u }) {
        Reset(); failMask = mask;
        const char* error = WarcraftHelperIntegration::RestoreDeferredFeatures(requested);
        Check((error != nullptr) == (mask != 0), "reports aggregate initialization failure accurately");
        Check(calls[0] == 1 && calls[1] == 1 && calls[2] == 1 && calls[3] == 1,
            "each requested independent feature starts despite earlier failures");
        auto* config = GetConfig();
        const bool active[] = { config->m_unlockMapSize, config->m_unlockFps, config->m_showFps, config->m_fpsLimit };
        const bool started[] = { g_settings.unlockMapSize, g_settings.unlockFPS, g_settings.showFPS, g_settings.fpsLimit };
        bool accurate = true;
        for (unsigned i = 0; i < 4; ++i) accurate &= active[i] == !(mask & (1u << i)) && started[i] == active[i];
        Check(accurate, "failed features stay unstarted while successful features retain enabled runtime flags");
        if (!mask) {
            Check(!WarcraftHelperIntegration::RestoreDeferredFeatures(requested) && calls[0] == 1 && calls[1] == 1 && calls[2] == 1 && calls[3] == 1,
                "already restored features are not started twice");
        }
    }
    Reset(); failMask = 0;
    requested.unlockMapSize = requested.unlockFPS = requested.fpsLimit = false;
    Check(!WarcraftHelperIntegration::RestoreDeferredFeatures(requested) && calls[0] == 0 && calls[1] == 0 && calls[2] == 1 && calls[3] == 0,
        "only requested options are enabled and started");
    g_settings.wideScreen=true;g_settings.autoSaveReplay=false;g_replayInstalled=false;wideEnabled=true;GetConfig()->m_autoRep=false;
    auto live=g_settings;live.wideScreen=false;live.autoSaveReplay=true;replayFail=true;
    Check(WarcraftHelperIntegration::Reload(live)&&wideEnabled&&!GetConfig()->m_autoRep&&g_settings.wideScreen,"a failed replay-hook preparation cannot publish an unrelated widescreen checkbox change");
    replayFail=false;
    Check(!WarcraftHelperIntegration::Reload(live)&&!wideEnabled&&GetConfig()->m_autoRep&&!g_settings.wideScreen&&replayStarts==2,"prepared replay and widescreen inner switches publish together without starting duplicate archive hooks");
    live.showHPBar = true;
    Check(!WarcraftHelperIntegration::Reload(live) && GetConfig()->m_showHpBar && hpBarStarts == 1, "hot-reload enabling ShowHPBar lazily starts ShowHPBar once");
    live.showHPBar = false;
    Check(!WarcraftHelperIntegration::Reload(live) && !GetConfig()->m_showHpBar && hpBarStarts == 1, "hot-reload disabling ShowHPBar clears runtime flag without restarting hooks");
    return failures ? 1 : 0;
}

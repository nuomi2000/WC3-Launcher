#include "HotSettingsRuntime.h"
#include "HotSettingsKeys.h"
#include "CodePatchThreads.h"
#include "AssistFeatureOwnership.h"
#include "AssistSourceRuntime.h"
#include "AssistSharedCore.h"
#include "TradeDisplay.h"
#include "MapReveal.h"
#include "FullScreenSwitcher.h"
#include "LanBroadcastBridge.h"
#include "MemoryGuardRuntime.h"
#include "PlatformPlayerName.h"
#include <array>
namespace HotSettingsRuntime {
void PreserveSwitches(ModuleConfig& next,const ModuleConfig& old){
    next.cheatEnabled=old.cheatEnabled;next.mapHackEnabled=old.mapHackEnabled;
    next.showUnitInfoEnabled=old.showUnitInfoEnabled;next.platformPlayerNameEnabled=old.platformPlayerNameEnabled;
    next.platformLocalValuesEnabled=old.platformLocalValuesEnabled;next.showTradeEnabled=old.showTradeEnabled;
    next.fullScreenSwitcherEnabled=old.fullScreenSwitcherEnabled;next.crashTrackingEnabled=old.crashTrackingEnabled;
    next.memoryOptimizationEnabled=old.memoryOptimizationEnabled;next.legacyExtensionLoading=old.legacyExtensionLoading;
    // Inventory and smart-cast masters are the two live input-switch exceptions.
    next.smartCastProbe=old.smartCastProbe;
}
GameWindowControls::Settings WindowSettings(const ModuleConfig& config){
    const auto reloadKey=WfeCommandKeys::Parse(config.reloadSettingsKey);
    const uint32_t packedReload=reloadKey&&reloadKey.code<=255&&!WfeCommandKeys::MouseButton(reloadKey.code)?(reloadKey.code|((reloadKey.modifiers&7u)<<8)):0u;
    return {config.sharedFeatures.mouseLock.value_or(config.cheatEnabled&&config.wfe.MouseLock),
        config.sharedFeatures.disablePause.value_or((config.cheatEnabled&&config.wfe.DisablePause)||
            (config.showUnitInfoEnabled&&config.unitInfo.disableSinglePlayerPause)),
        config.warcraftHelper.autoFullScreen,true,config.sharedFeatures.startupWindow.value_or(GameWindowLayout{}),packedReload};
}
Result Apply(const ModuleConfig& next,const ModuleConfig& old){
    if(CodePatchThreads::fault.load(std::memory_order_acquire))return {"An instruction update requires a game restart",true};
    if(next.memoryOptimizationEnabled&&StormBreakerRuntime::Status()==4)return {"Memory settings require a game restart",true};
    if(next.memoryOptimizationEnabled&&StormBreakerRuntime::Status()==2)return {"Memory settings are still being applied",false,true};
    CodePatchThreads::busy=false;
    if((next.cheatEnabled&&!WfeSourceRuntime::Active())||(!WfeSourceRuntime::Active()&&!WfeSharedCore::Active()))
        return {"Live settings require the source runtime initialized at startup",true};
    if(!next.IsValid()||!HotSettingsKeys::Valid(next))return {"Live shortcut conflicts with a feature that is still running",false};
    using Step=const char*(*)(const ModuleConfig&);
    const std::array<Step,10> steps{{
        [](const ModuleConfig& c)->const char*{return c.mapHackEnabled?MapReveal::Reload(c.mapReveal):nullptr;},
        [](const ModuleConfig& c)->const char*{return c.showUnitInfoEnabled?UnitInfo::Reload(c.unitInfo):nullptr;},
        [](const ModuleConfig& c)->const char*{return SmartCast::Reload(c.smartCast);},
        [](const ModuleConfig& c)->const char*{return c.showTradeEnabled?TradeDisplay::Reload(c.tradeDisplay):nullptr;},
        [](const ModuleConfig& c)->const char*{return c.platformPlayerNameEnabled||c.platformLocalValuesEnabled?PlatformPlayerName::Reload(c.platformSimulation):nullptr;},
        [](const ModuleConfig& c)->const char*{if(!FullScreenSwitcher::Reload(c.fullscreen)){CodePatchThreads::busy=true;return "Fullscreen settings are busy";}return nullptr;},
        [](const ModuleConfig& c)->const char*{return WarcraftHelperIntegration::Reload(ResolveHelperFeatures(c.warcraftHelper,c.wfe,WfeSourceRuntime::Active()||WfeSharedCore::Active()));},
        [](const ModuleConfig& c)->const char*{
            if(WfeSourceRuntime::Active())return WfeSourceRuntime::ReloadSettings(ResolveRuntimeWfe(c.wfe,c.warcraftHelper,c.showUnitInfoEnabled,c.unitInfo,c.sharedFeatures.refreshRate));
            if(WfeSharedCore::Active())return WfeSharedCore::Reload(ResolveSharedCore(c.warcraftHelper,c.wfe,c.sharedFeatures.refreshRate));
            return "Source settings were unavailable at startup";},
        [](const ModuleConfig& c)->const char*{if(!GameWindowControls::Update(WindowSettings(c))){CodePatchThreads::busy=true;return "Shared window settings are busy";}return nullptr;},
        [](const ModuleConfig& c)->const char*{LanBroadcastBridge::UpdateConfig(c.lanBroadcast);return nullptr;}
    }};
    size_t applied=0;const char* error=nullptr;bool stepThrew=false;
    try{
        for(;applied<steps.size();++applied)if((error=steps[applied](next)))break;
        if(!error&&next.memoryOptimizationEnabled&&StormBreakerRuntime::Status()!=0&&(StormBreakerRuntime::Status()==3||next.stormBreaker.Environment()!=old.stormBreaker.Environment())&&!StormBreakerRuntime::Reload(next.stormBreaker))error="Memory optimization settings are not ready";
        if(!error)return {};
    }catch(...){error="Live settings update failed";stepThrew=true;}
    bool restored=true;
    // A cleanly rejected provider retains its own old settings; however if step k
    // threw mid-publication it may have partially mutated state, so roll it back too.
    size_t count=(stepThrew&&applied<steps.size())?(applied+1):applied;
    while(count)try{if(steps[--count](old))restored=false;}catch(...){restored=false;}
    const bool stormRestart=next.memoryOptimizationEnabled&&StormBreakerRuntime::Status()==4;
    const bool restart=!restored||stormRestart||CodePatchThreads::fault.load(std::memory_order_acquire);
    return {error,restart,!restart&&CodePatchThreads::busy};
}
}

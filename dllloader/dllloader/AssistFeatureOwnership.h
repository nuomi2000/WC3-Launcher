#pragma once
#include <optional>
#include "AssistSettings.h"
#include "GameOptSettings.h"
#include "UnitInfoSettings.h"

inline WfeSettings ResolveWfeFeatures(const WfeSettings& requested, bool unitInfoEnabled,
    const UnitInfoSettings& unitInfo) {
    auto resolved = requested;
    if (unitInfoEnabled) {
        resolved.DisablePause = requested.DisablePause || unitInfo.disableSinglePlayerPause;
        if (unitInfo.position == 2) resolved.InterfaceHeroOverheadTip = true;
    }
    return resolved;
}

inline WarcraftHelperSettings ResolveHelperFeatures(const WarcraftHelperSettings& requested,
    const WfeSettings& wfe, bool wfeWillStart) {
    auto resolved = requested;
    resolved.runtimeWideScreenToggle=wfeWillStart;
    resolved.runtimeSharedWindowControls=true;
    if (wfeWillStart) {
        resolved.unlockFPS = false;
        resolved.showFPS = false;
        resolved.fpsLimit = false;
    }
    if (wfeWillStart) resolved.unlockMapSize = false;
    return resolved;
}
inline WfeSettings ResolveRuntimeWfe(const WfeSettings& requested,const WarcraftHelperSettings& helper,
    bool infoEnabled,const UnitInfoSettings& info,std::optional<int> sharedRefreshRate=std::nullopt){
    auto result=ResolveWfeFeatures(requested,infoEnabled,info);
    result.RemoveMapSizeLimit=requested.RemoveMapSizeLimit||helper.unlockMapSize;
    if(!requested.Graphics){
        result.runtimeCoreFallback=true;result.Graphics=true;result.RemoveBlpLimit=false;result.runtimeUnlockFPS=helper.unlockFPS;
        result.FpsDisplay=helper.showFPS;result.GraphicsFpsLimit=helper.fpsLimit?helper.targetFps:0;
        result.FpsInLobby=false;result.AdvancedFps=false;result.VSync=false;result.FrameBufferUnlocked=false;
        result.GraphicsRefreshRate=sharedRefreshRate.value_or(0);
        result.GraphicsAutoUpdate=helper.unlockFPS||result.GraphicsRefreshRate>0;
    }
    return result;
}
inline WfeSettings ResolveSharedCore(const WarcraftHelperSettings& helper,const WfeSettings& wfe,
    std::optional<int> sharedRefreshRate=std::nullopt){
    (void)wfe;
    WfeSettings result;
    result.Graphics=false;result.RemoveBlpLimit=false;result.DelayReduction=false;result.FastMenu=false;
    result.MouseLock=false;result.DisablePause=false;
    result.RemoveMapSizeLimit=false;
    result.LoadingNotification=false;result.AutoCast=false;result.CustomBars=false;result.Buffs=false;
    result.DamageNumbers=false;result.QuickChat=false;result.Cooldowns=false;result.ManaBar=false;
    result.InterfaceHeroOverheadTip=false;
    result.GraphicsRefreshRate=sharedRefreshRate.value_or(0);
    result=ResolveRuntimeWfe(result,helper,false,{},sharedRefreshRate);
    return result;
}

#pragma once
#include <optional>
#include "AssistSettings.h"
#include "GameOptSettings.h"
#include "UnitInfoSettings.h"
#include "GameWindowLayout.h"

struct SharedFeatureSettings {
    std::optional<bool> unlockFPS,showFPS,unlockMapSize,mouseLock,disablePause,autoFullScreen;
    std::optional<int> fpsLimit,refreshRate;
    std::optional<GameWindowLayout> startupWindow;
    static SharedFeatureSettings Parse(const nlohmann::json& value){
        SharedFeatureSettings result;if(value.is_null())return result;
        if(!value.is_object())throw std::runtime_error("SharedFeatures must be an object");
        if(value.contains("MigrationVersion")){
            const auto& version=value.at("MigrationVersion");
            if(!version.is_number_integer()||version<0||version>(std::numeric_limits<int>::max)())throw std::runtime_error("Invalid shared migration version");
        }
        const auto flag=[&](const char* key,std::optional<bool>& target){if(value.contains(key)&&!value[key].is_null())target=value.at(key).get<bool>();};
        flag("UnlockFPS",result.unlockFPS);flag("ShowFPS",result.showFPS);flag("UnlockMapSize",result.unlockMapSize);
        flag("MouseLock",result.mouseLock);flag("DisablePause",result.disablePause);flag("AutoFullScreen",result.autoFullScreen);
        const auto number=[&](const char* key,std::optional<int>& target,bool fps){
            if(!value.contains(key)||value[key].is_null())return;const auto& entry=value.at(key);
            if(!entry.is_number_integer()||entry<0||entry>1000||(fps&&entry!=0&&entry<20))throw std::runtime_error(std::string("Invalid SharedFeatures.")+key);
            target=entry.get<int>();
        };
        number("FpsLimit",result.fpsLimit,true);number("RefreshRate",result.refreshRate,false);
        if(value.contains("StartupWindow")&&!value["StartupWindow"].is_null()){
            const auto& entry=value.at("StartupWindow");if(!entry.is_object())throw std::runtime_error("Invalid startup window");GameWindowLayout layout;
            const auto integer=[&](const char* key,int& target){if(entry.contains(key)){const auto& item=entry.at(key);if(!item.is_number_integer()||item<-32768||item>32767)throw std::runtime_error("Invalid window integer");target=item.get<int>();}};
            integer("Mode",layout.mode);integer("Width",layout.width);integer("Height",layout.height);integer("X",layout.x);integer("Y",layout.y);
            if(entry.contains("CustomPosition"))layout.customPosition=entry.at("CustomPosition").get<bool>();
            if(!layout.Valid())throw std::runtime_error("Invalid startup window range");result.startupWindow=layout;
        }
        return result;
    }
    void Apply(WfeSettings& wfe,WarcraftHelperSettings& helper,UnitInfoSettings& info) const {
        if(unlockFPS.has_value()){wfe.runtimeUnlockFPS=*unlockFPS;helper.unlockFPS=*unlockFPS;}
        if(showFPS.has_value()){wfe.FpsDisplay=*showFPS;helper.showFPS=*showFPS;}
        if(fpsLimit.has_value()){wfe.GraphicsFpsLimit=*fpsLimit;helper.fpsLimit=*fpsLimit!=0;if(*fpsLimit)helper.targetFps=*fpsLimit;}
        if(refreshRate.has_value())wfe.GraphicsRefreshRate=*refreshRate;
        if(unlockMapSize.has_value()){wfe.RemoveMapSizeLimit=*unlockMapSize;helper.unlockMapSize=*unlockMapSize;}
        if(mouseLock.has_value())wfe.MouseLock=*mouseLock;
        if(disablePause.has_value()){wfe.DisablePause=*disablePause;info.disableSinglePlayerPause=*disablePause;}
        if(autoFullScreen.has_value())helper.autoFullScreen=*autoFullScreen;
        if(startupWindow)helper.autoFullScreen=startupWindow->mode==1;
    }
};

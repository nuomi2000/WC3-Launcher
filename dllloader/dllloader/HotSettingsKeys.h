#pragma once
#include "ModuleConfig.h"
namespace HotSettingsKeys {
inline WfeCommandKeys::Key WindowsChatKey(std::string text){
    text.erase(std::remove_if(text.begin(),text.end(),[](char c){return c==' '||c=='\t';}),text.end());
    for(auto& c:text)if(c>='a'&&c<='z')c-=32;
    // Native feature chords have no Windows modifier, hence cannot overlap.
    if(text.find("WIN+")!=std::string::npos||text.find("WINDOWS+")!=std::string::npos||
       text.find("LWIN+")!=std::string::npos||text.find("RWIN+")!=std::string::npos)return {};
    if(auto key=WfeCommandKeys::Parse(text))return key;
    unsigned modifiers=0;
    while(text.find('+')!=std::string::npos){
        const auto pos=text.find('+');
        const auto token=text.substr(0,pos);
        const unsigned bit=token=="CTRL"||token=="CONTROL"?1u:token=="ALT"?2u:token=="SHIFT"?4u:0u;
        if(!bit||(modifiers&bit))return {};
        modifiers|=bit;
        text.erase(0,pos+1);
    }
    const unsigned code=text=="ENTER"?VK_RETURN:text=="PLUS"||text=="OEMPLUS"?VK_OEM_PLUS:text=="MINUS"||text=="OEMMINUS"?VK_OEM_MINUS:text=="NUMPLUS"?VK_ADD:text=="NUMMINUS"?VK_SUBTRACT:text=="ESC"||text=="ESCAPE"?VK_ESCAPE:0;
    return code?WfeCommandKeys::Key{code,modifiers}:WfeCommandKeys::Key{};
}
template<class Add> inline void NativeKeys(const ModuleConfig& config,Add add){
    const auto text=[&](const std::string& value,int owner){add(WfeCommandKeys::Parse(value),owner);};
    if(config.cheatEnabled){const auto& w=config.wfe;
        for(const auto& key:w.CommandBindings)text(key.Key,0);
        if(w.HeroHotkeys){for(unsigned n=0;n<7;++n)add({VK_F1+n,0},2);for(const auto& key:w.HeroBindings)text(key.Key,2);}
        for(const auto key:w.UnitKeys())text(*key,3);
        for(const auto key:w.UtilityKeys())text(*key,key==&w.UtilityWindowModeKey?4:(key==&w.UtilityWideScreenKey?14:3));
        text(w.CameraOverrideKey,5);text(w.CameraRestoreKey,5);
        if(w.CameraModifiable)for(size_t i=2;i<w.CameraKeys().size();++i)text(*w.CameraKeys()[i],6);
        for(const auto key:w.RangeKeys())text(*key,7);
        text(w.SelfCastKey,11);
        text(w.AutocastToggleKey,12);
        if(w.QuickChat){
            int owner=20;
            if(w.QuickChatBindings){for(const auto& key:*w.QuickChatBindings)if(!key.Key.empty()&&!key.Message.empty())text(key.Key,owner++);}
            else if(!w.QuickChatKey.empty()&&!w.QuickChatMessage.empty())text(w.QuickChatKey,owner);
        }
    }
    if(config.smartCast.inventory)for(const auto key:config.smartCast.slots)add({static_cast<unsigned>(key),0},1);
    if(config.smartCastProbe)add({VK_F9,1},13);
    if(config.fullScreenSwitcherEnabled)add({static_cast<unsigned>(config.fullscreen.shortcut=="F11"?VK_F11:config.fullscreen.shortcut=="F12"?VK_F12:VK_RETURN),config.fullscreen.shortcut=="AltEnter"?2u:0u},4);
    if(config.mapHackEnabled){
        const auto addMapKey=[&](int key,int owner){
            if(!key)return;
            add({static_cast<unsigned>(key),0},owner);
            if(key==VK_OEM_PLUS)add({VK_OEM_PLUS,4},owner); // Handle accepts Shift to type physical '+'.
        };
        addMapKey(MapRevealSettings::Key(config.mapReveal.toggleKey),8);
        addMapKey(MapRevealSettings::Key(config.mapReveal.fogKey),15);
        if(config.mapReveal.cameraEnabled){
            addMapKey(MapRevealSettings::Key(config.mapReveal.increaseKey),16);
            addMapKey(MapRevealSettings::Key(config.mapReveal.decreaseKey),16);
        }
    }
    if(config.showUnitInfoEnabled&&!config.unitInfo.chatText.empty())add({static_cast<unsigned>(config.unitInfo.runtimeChatKey),config.unitInfo.runtimeChatModifiers},9);
    if(!config.reloadSettingsKey.empty())text(config.reloadSettingsKey,10);
}
inline bool WindowsAvailable(const ModuleConfig& config,WfeCommandKeys::Key candidate){
    bool available=true;
    NativeKeys(config,[&](WfeCommandKeys::Key key,int){
        if(key&&key.code!=VK_CONTROL&&key.code!=VK_MENU&&key.code!=VK_SHIFT&&
            key.code==candidate.code&&key.modifiers==candidate.modifiers)available=false;
    });
    return available;
}
inline bool Valid(const ModuleConfig& config){
    struct Entry{WfeCommandKeys::Key key;int owner;};
    std::vector<Entry> keys;
    const auto add=[&](WfeCommandKeys::Key key,int owner){if(key&&key.code!=VK_CONTROL&&key.code!=VK_MENU&&key.code!=VK_SHIFT)keys.push_back({key,owner});};
    NativeKeys(config,add);
    int owner=1000;for(const auto key:config.windowsChatKeys)add(key,owner++);
    for(size_t i=0;i<keys.size();++i)for(size_t j=0;j<i;++j){const auto& a=keys[i];const auto& b=keys[j];
        if(a.key.code!=b.key.code||a.key.modifiers!=b.key.modifiers||a.owner==b.owner)continue;
        if((a.owner==0&&b.owner==1)||(a.owner==1&&b.owner==0))continue;
        return false;
    }
    return true;
}
}

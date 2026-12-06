#pragma once
#include <Windows.h>
#include "AssistCommandKeys.h"
#include <string>
#include <sstream>
#include <locale>
#include <cmath>
#include <tuple>
#include <vector>
#include <optional>
#include <limits>
#include "third_party/nlohmann/json.hpp"

struct WfeChatBinding {std::string Key,Message;};
struct WfeHeroBinding { std::string Key; bool MoveCamera=true; };
struct WfeSettings {
    bool runtimeCoreFallback=false; // derived; never deserialized
    std::string RangeAttackKey,RangeAttackHoverKey,RangeSightKey,RangeSpellKey,RangeSpellHoverKey;
    bool RangeCustomColors=false;
    std::string RangeAttackColor="FF00FFFF",RangeSightColor="FF00FFFF",RangeSpellColor="FF00FFFF";
    std::array<const std::string*,5> RangeKeys() const {return {&RangeAttackKey,&RangeAttackHoverKey,&RangeSightKey,&RangeSpellKey,&RangeSpellHoverKey};}
    bool RangesConfigured() const {for(const auto key:RangeKeys())if(!key->empty())return true;return false;}
    bool RangeKeysValid() const {
        for(const auto text:RangeKeys()){
            const auto key=WfeCommandKeys::Parse(*text);
            if(text->size()>40||(!text->empty()&&(!key||key.code>255)))return false;
            if(!key||key.code==VK_CONTROL||key.code==VK_MENU||key.code==VK_SHIFT)continue;
            const auto same=[&](const std::string& name){const auto other=WfeCommandKeys::Parse(name);return key.code==other.code&&key.modifiers==other.modifiers;};
            for(const auto& command:CommandBindings)if(same(command.Key))return false;
            for(const auto other:UnitKeys())if(same(*other))return false;
            for(const auto other:UtilityKeys())if(same(*other))return false;
            for(const auto other:CameraKeys())if(same(*other))return false;
            if(same(SelfCastKey)||same(AutocastToggleKey))return false;
            if(HeroHotkeys){if(!key.modifiers&&key.code>=VK_F1&&key.code<=VK_F7)return false;for(const auto& hero:HeroBindings)if(same(hero.Key))return false;}
            if(QuickChat)for(const auto& chat:ChatBindings())if(same(chat.Key))return false;
        }
        return Color(RangeAttackColor)&&Color(RangeSightColor)&&Color(RangeSpellColor);
    }
    bool InterfaceHeroOverheadTip=true;
    bool InterfaceModification=false,InterfaceUpgraded=false,InterfaceUpperMenuBar=true,InterfaceResourceBar=true;
    bool InterfaceMinimap=true,InterfacePeonBar=true,InterfaceTimeOfDay=true;
    bool InterfaceHeroBar=true;
    bool InterfaceMinimapButtons=true,InterfacePortrait=true,InterfaceTooltip=true,InterfaceMouseTooltip=true;
    bool InterfaceConsole=true,InterfaceInventoryCover=true,InterfaceBlackBars=true,InterfaceInfoBar=true;
    bool InterfaceAbilityBar=true,InterfaceItemBar=true;
    bool InterfaceLeaderboard=true,InterfaceMultiboard=true,InterfaceReplayPanel=true;
    bool InterfaceAllyAbilityBar=false;
    bool InterfaceSlimCursor=false,InterfaceAutoAspectRatio=false;
    int InterfaceAspectRatio=0;
    bool CameraModifiable=false;
    double CameraDefaultDistance=1650;
    double CameraDefaultHeight=0;
    double CameraDefaultIncline=304;
    double CameraDefaultRotation=90;
    double CameraDistanceStep=50;
    double CameraHeightStep=50;
    double CameraInclineStep=10;
    double CameraRotationStep=10;
    double CameraFarZ=5000;
    double CameraFogZ=20000;
    double CameraDistanceMin=250;
    double CameraDistanceMax=8000;
    double CameraHeightMin=-150;
    double CameraHeightMax=2000;
    std::string CameraOverrideKey,CameraRestoreKey,CameraDistanceKey,CameraHeightKey,CameraInclineKey,CameraRotationKey;
    std::array<const std::string*,6> CameraKeys() const {return {&CameraOverrideKey,&CameraRestoreKey,&CameraDistanceKey,&CameraHeightKey,&CameraInclineKey,&CameraRotationKey};}
    bool CameraValid() const {
        const auto keys=CameraKeys();
        for(size_t i=0;i<keys.size();++i){
            const auto key=WfeCommandKeys::Parse(*keys[i]);if(keys[i]->size()>40||(!keys[i]->empty()&&!key))return false;
            if(!key)continue;
            if((i<2&&(key.code==VK_CONTROL||key.code==VK_MENU||key.code==VK_SHIFT))||(i>=2&&key.code>255))return false;
            const auto same=[&](const std::string& text){const auto other=WfeCommandKeys::Parse(text);return key.code==other.code&&key.modifiers==other.modifiers;};
            for(size_t j=0;j<i;++j)if(same(*keys[j]))return false;
            if(i>=2)continue;
            for(const auto& binding:CommandBindings)if(same(binding.Key))return false;
            for(const auto text:UnitKeys())if(same(*text))return false;
            for(const auto text:UtilityKeys())if(same(*text))return false;
            if(HeroHotkeys){if(!key.modifiers&&key.code>=VK_F1&&key.code<=VK_F7)return false;for(const auto& hero:HeroBindings)if(same(hero.Key))return false;}
            if(QuickChat)for(const auto& chat:ChatBindings())if(same(chat.Key))return false;
            if(same(SelfCastKey)||same(AutocastToggleKey))return false;
        }
        for(const auto value:{CameraDefaultDistance,CameraDefaultHeight,CameraDefaultIncline,CameraDefaultRotation})
            if(!std::isfinite(value)||std::abs(value)>(std::numeric_limits<float>::max)())return false;
        return std::isfinite(CameraDistanceStep)&&CameraDistanceStep>=0.01&&CameraDistanceStep<=10000 &&
            std::isfinite(CameraHeightStep)&&CameraHeightStep>=0.01&&CameraHeightStep<=10000 &&
            std::isfinite(CameraInclineStep)&&CameraInclineStep>=0.01&&CameraInclineStep<=360 &&
            std::isfinite(CameraRotationStep)&&CameraRotationStep>=0.01&&CameraRotationStep<=360 &&
            std::isfinite(CameraFarZ)&&CameraFarZ>=100&&CameraFarZ<=1000000 &&
            std::isfinite(CameraFogZ)&&CameraFogZ>=100&&CameraFogZ<=1000000 &&
            std::isfinite(CameraDistanceMin)&&CameraDistanceMin>=1&&CameraDistanceMin<=100000 &&
            std::isfinite(CameraDistanceMax)&&CameraDistanceMax>=1&&CameraDistanceMax<=100000 &&
            std::isfinite(CameraHeightMin)&&CameraHeightMin>=-100000&&CameraHeightMin<=100000 &&
            std::isfinite(CameraHeightMax)&&CameraHeightMax>=-100000&&CameraHeightMax<=100000 &&
            CameraDistanceMin<=CameraDistanceMax&&CameraHeightMin<=CameraHeightMax;
    }
    bool FastMenu = true;
    bool EnforceHotkeys = false;
    bool LegacyConfig = false;
    bool MouseLock = false;
    bool DisablePause = false;
    bool RemoveBlpLimit = true;
    bool LoadingNotification = true;
    bool RepeatRightClick = false;
    int RightClickDelayMs = 5;
    bool DetailedAttack = true;
    bool ExtendedAttack = true;
    bool DetailedDefense = true;
    bool ExtendedDefense = true;
    bool MagicResistance = true;
    bool HealthManaText = true;
    bool HealthRegen = true;
    bool ManaRegen = true;
    bool CompactNumbers = false;
    bool PercentNumbers = false;
    bool ManaBar = true;
    bool ManaHeroesOnly = false;
    std::string ManaBarColor = "FF0000FF";
    bool Cooldowns = true;
    bool CooldownIndicator = true;
    bool CooldownOverrideIndicator = false;
    bool CooldownMinutes = false;
    int CooldownRefreshMs = 100;
    double CooldownTextSize = 2.0;
    std::string CooldownTextColor = "FFFFFFFF";
    bool BuffDuration = true;
    bool AuraDuration = true;
    int BuffRefreshMs = 100;
    bool BuffIndicator = true;
    bool BuffFade = true;
    bool BuffUpgradedBar = false;
    double BuffTextSize = 1.3;
    bool DamageNumbers = true;
    bool DamageHeroesOnly = false;
    bool DamageOwn = true;
    bool DamageAllies = true;
    bool DamageEnemies = true;
    double DamageTextSize = 11.0;
    double DamageDurationSeconds = 2.0;
    std::string PhysicalDamageColor = "FFFF0000";
    std::string MagicalDamageColor = "FF0000FF";
    bool AutoCast = true;
    int AutoCastMouseDelayMs = 20;
    bool RemoveMapSizeLimit = true;
    bool Graphics = true;
    // Derived from the shared launcher preference, never a legacy INI key.
    bool runtimeUnlockFPS = true;
    bool FpsDisplay = true;
    bool FpsInLobby = true;
    bool FrameBufferUnlocked = true;
    bool AdvancedFps = true;
    bool DirectX9 = true;
    bool VSync = false;
    bool GraphicsAutoUpdate = true;
    int GraphicsFpsLimit = 0;
    int GraphicsRefreshRate = 0;
    bool CustomBars = true;
    bool ExtendedBars = true;
    bool HealthBar = true;
    bool HealthBarColors = true;
    bool HealthBarPlayerColors = true;
    bool ManaBarColors = false;
    bool Buffs = true;
    bool DelayReduction = true;
    bool QuickChat = true;
    std::string QuickChatKey = "NumPad6";
    std::string QuickChatMessage = "汽水好胖";
    bool QuickChatSendToAll=true;
    std::optional<std::vector<WfeChatBinding>> QuickChatBindings;
    std::vector<WfeChatBinding> ChatBindings() const {return QuickChatBindings?*QuickChatBindings:std::vector<WfeChatBinding>{{QuickChatKey,QuickChatMessage}};}
    bool ChatBindingsValid() const {
        const auto bindings=ChatBindings();if(bindings.size()>256)return false;
        for(size_t i=0;i<bindings.size();++i){
            const auto& row=bindings[i];if(row.Key.empty()&&row.Message.empty())continue;
            if(!ChatKey(row.Key)||!ChatMessage(row.Message)||(QuickChat&&row.Message.empty()))return false;
            const auto key=WfeCommandKeys::Parse(row.Key);
            for(size_t j=0;j<i;++j){const auto other=WfeCommandKeys::Parse(bindings[j].Key);if(key.code==other.code&&key.modifiers==other.modifiers)return false;}
            if(QuickChat){
                auto same=[&](const std::string& name){const auto other=WfeCommandKeys::Parse(name);return key.code==other.code&&key.modifiers==other.modifiers;};
                for(const auto& command:CommandBindings)if(same(command.Key))return false;
                for(const auto unit:UnitKeys())if(same(*unit))return false;
                for(const auto utility:UtilityKeys())if(same(*utility))return false;
                if(same(SelfCastKey)||same(AutocastToggleKey))return false;
                if(HeroHotkeys){if(!key.modifiers&&key.code>=VK_F1&&key.code<=VK_F7)return false;for(const auto& hero:HeroBindings)if(same(hero.Key))return false;}
            }
        }
        return true;
    }
    double PhysicalDamageOffset = -100.0;
    double MagicalDamageOffset = 50.0;
    double DamageHeight = 25.0;
    double DamageAngle = 90.0;
    double DamageSpeed = 100.0;
    int LanDelayMs = 30;
    int BattleNetDelayMs = 30;
    int GameStartDelaySeconds = 6;
    bool CooldownDisplayTime = true;
    std::string CooldownShadowColor = "FF000000";
    bool TruncateDigits = false;
    std::string HealthTextColor = "00000000";
    std::string ManaTextColor = "FF0000FF";
    double HealthBarHeight = 0.004;
    double ManaBarHeight = 0.004;
    std::string OwnHealthBarColor = "FF00FF00";
    std::string AllyHealthBarColor = "FF00FF00";
    std::string EnemyHealthBarColor = "FF00FF00";
    std::string AggressiveHealthBarColor = "FF00FF00";
    std::string PassiveHealthBarColor = "FF00FF00";
    std::array<WfeCommandKeys::Binding,42> CommandBindings{};
    std::string UnitSaveKey,UnitSelectKey,UnitAutoSelectKey,UnitClearSelectionKey;
    int UnitCameraMode=0;
    std::array<const std::string*,4> UnitKeys() const {return {&UnitSaveKey,&UnitSelectKey,&UnitAutoSelectKey,&UnitClearSelectionKey};}
    std::string UtilityMouseLockKey,UtilityPauseKey,UtilityClearMessagesKey,UtilityClearChatKey,UtilityToggleMultiboardKey,UtilityShowHideMultiboardKey,UtilityWindowModeKey,UtilityWideScreenKey,UtilityInterfaceKey;
    std::array<const std::string*,9> UtilityKeys() const {return {&UtilityMouseLockKey,&UtilityPauseKey,&UtilityClearMessagesKey,&UtilityClearChatKey,&UtilityToggleMultiboardKey,&UtilityShowHideMultiboardKey,&UtilityWindowModeKey,&UtilityWideScreenKey,&UtilityInterfaceKey};}
    bool UtilityKeysValid() const {
        const auto keys=UtilityKeys();
        for(size_t i=0;i<keys.size();++i){
            const auto key=WfeCommandKeys::Parse(*keys[i]);if(keys[i]->size()>40||(!keys[i]->empty()&&!key))return false;
            if(!key)continue;
            const auto same=[&](const std::string& text){const auto other=WfeCommandKeys::Parse(text);return key.code==other.code&&key.modifiers==other.modifiers;};
            for(size_t j=0;j<i;++j)if(same(*keys[j]))return false;
            for(const auto& binding:CommandBindings)if(same(binding.Key))return false;
            for(const auto unit:UnitKeys())if(same(*unit))return false;
            if(HeroHotkeys){
                if(!key.modifiers&&key.code>=VK_F1&&key.code<=VK_F7)return false;
                for(const auto& hero:HeroBindings)if(same(hero.Key))return false;
            }
            if(QuickChat)for(const auto& chat:ChatBindings())if(same(chat.Key))return false;
            if(same(SelfCastKey)||same(AutocastToggleKey))return false;
        }
        return true;
    }
    bool UnitKeysValid() const {
        const auto keys=UnitKeys();
        for(size_t i=0;i<keys.size();++i){
            const auto key=WfeCommandKeys::Parse(*keys[i]);if(keys[i]->size()>40||(!keys[i]->empty()&&!key))return false;
            for(size_t j=0;j<i&&key;++j){const auto other=WfeCommandKeys::Parse(*keys[j]);if(key.code==other.code&&key.modifiers==other.modifiers)return false;}
        }
        return true;
    }
    bool HeroHotkeys=false;
    int HeroCameraTimeoutMs=1000,HeroCameraMode=0;
    std::array<WfeHeroBinding,7> HeroBindings=[] {std::array<WfeHeroBinding,7> values{};for(size_t i=0;i<7;++i)values[i].Key="F"+std::to_string(i+1);return values;}();
    bool HeroBindingsValid() const {
        for(size_t i=0;i<HeroBindings.size();++i){
            const auto& text=HeroBindings[i].Key;const auto key=WfeCommandKeys::Parse(text);
            if(text.size()>40||(!text.empty()&&!key))return false;
            for(size_t j=0;j<i&&key;++j){const auto other=WfeCommandKeys::Parse(HeroBindings[j].Key);if(key.code==other.code&&key.modifiers==other.modifiers)return false;}
        }
        return true;
    }
    bool HotkeysHeroesOnly=false;
    std::string SelfCastKey,AutocastToggleKey;
    static bool Color(const std::string& value) {
        return value.size() == 8 && value.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
    }
    static bool ChatKey(const std::string& key) {
        const auto parsed=WfeCommandKeys::Parse(key);
        return key.size()<=40&&parsed&&parsed.code!=VK_CONTROL&&parsed.code!=VK_MENU&&parsed.code!=VK_SHIFT;
    }
    static bool ChatMessage(const std::string& message) {
        if (message.size() > 360 || message.find_first_of(std::string("\r\n\0", 3)) != std::string::npos) return false;
        if (message.empty()) return true;
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, message.data(), static_cast<int>(message.size()), nullptr, 0);
        return length > 0 && length <= 120;
    }
    bool Valid() const {
        const auto self=WfeCommandKeys::Parse(SelfCastKey),toggle=WfeCommandKeys::Parse(AutocastToggleKey);
        return RangeKeysValid()&&InterfaceAspectRatio>=0&&InterfaceAspectRatio<=4&&CameraValid()&&UtilityKeysValid()&&UnitKeysValid()&&UnitCameraMode>=0&&UnitCameraMode<=2&&HeroBindingsValid()&&HeroCameraTimeoutMs>=0&&HeroCameraTimeoutMs<=60000&&HeroCameraMode>=0&&HeroCameraMode<=2&&
            WfeCommandKeys::Valid(CommandBindings)&&
            (SelfCastKey.empty()||(self&&self.code<256&&!self.modifiers&&SelfCastKey.size()<=40))&&
            (AutocastToggleKey.empty()||(toggle&&toggle.code<256&&!toggle.modifiers&&AutocastToggleKey.size()<=40))&&
            (SelfCastKey.empty()||AutocastToggleKey.empty()||self.code!=toggle.code)&&
            std::isfinite(HealthBarHeight) && HealthBarHeight >= 0.001 && HealthBarHeight <= 0.05 &&
            std::isfinite(ManaBarHeight) && ManaBarHeight >= 0.001 && ManaBarHeight <= 0.05 &&
            Color(OwnHealthBarColor) &&
            Color(AllyHealthBarColor) &&
            Color(EnemyHealthBarColor) &&
            Color(AggressiveHealthBarColor) &&
            Color(PassiveHealthBarColor) &&
            Color(HealthTextColor) && Color(ManaTextColor) &&
            std::isfinite(PhysicalDamageOffset) && PhysicalDamageOffset >= -2000 && PhysicalDamageOffset <= 2000 &&
            std::isfinite(MagicalDamageOffset) && MagicalDamageOffset >= -2000 && MagicalDamageOffset <= 2000 &&
            std::isfinite(DamageHeight) && DamageHeight >= -1000 && DamageHeight <= 5000 &&
            std::isfinite(DamageAngle) && DamageAngle >= 0 && DamageAngle <= 360 &&
            std::isfinite(DamageSpeed) && DamageSpeed >= 0 && DamageSpeed <= 2000 &&
            LanDelayMs >= 0 && LanDelayMs <= 1000 &&
            BattleNetDelayMs >= 0 && BattleNetDelayMs <= 1000 &&
            GameStartDelaySeconds >= 0 && GameStartDelaySeconds <= 300 &&
            Color(CooldownShadowColor) &&
            AutoCastMouseDelayMs >= 1 && AutoCastMouseDelayMs <= 1000 &&
            GraphicsFpsLimit >= 0 && GraphicsFpsLimit <= 1000 &&
            GraphicsRefreshRate >= 0 && GraphicsRefreshRate <= 1000 && ChatBindingsValid() && RightClickDelayMs >= 1 && RightClickDelayMs <= 1000 &&
            Color(ManaBarColor) &&
            CooldownRefreshMs >= 50 && CooldownRefreshMs <= 1000 &&
            std::isfinite(CooldownTextSize) && CooldownTextSize >= 0.5 && CooldownTextSize <= 4 &&
            Color(CooldownTextColor) &&
            BuffRefreshMs >= 5 && BuffRefreshMs <= 1000 &&
            std::isfinite(BuffTextSize) && BuffTextSize >= 0.5 && BuffTextSize <= 4 &&
            std::isfinite(DamageTextSize) && DamageTextSize >= 6 && DamageTextSize <= 30 &&
            std::isfinite(DamageDurationSeconds) && DamageDurationSeconds >= 0.5 && DamageDurationSeconds <= 10 &&
            Color(PhysicalDamageColor) &&
            Color(MagicalDamageColor);
    }
    static WfeSettings Parse(const nlohmann::json& json);
    std::string Profile() const;
};

#include "AssistSettingsProfile.h"

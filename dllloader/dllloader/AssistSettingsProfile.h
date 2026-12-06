#pragma once
#include "AssistSettings.h"

inline WfeSettings WfeSettings::Parse(const nlohmann::json& json) {
    if (!json.is_object()) throw std::runtime_error("WFE settings must be an object");
    WfeSettings value;
    using S = WfeSettings;
    constexpr std::pair<const char*, bool S::*> kBools[] = {
        {"RangeCustomColors", &S::RangeCustomColors}, {"InterfaceSlimCursor", &S::InterfaceSlimCursor},
        {"InterfaceModification", &S::InterfaceModification}, {"InterfaceUpgraded", &S::InterfaceUpgraded},
        {"InterfaceUpperMenuBar", &S::InterfaceUpperMenuBar}, {"InterfaceResourceBar", &S::InterfaceResourceBar},
        {"InterfaceMinimap", &S::InterfaceMinimap}, {"InterfacePeonBar", &S::InterfacePeonBar},
        {"InterfaceTimeOfDay", &S::InterfaceTimeOfDay}, {"InterfaceHeroBar", &S::InterfaceHeroBar},
        {"InterfaceMinimapButtons", &S::InterfaceMinimapButtons}, {"InterfacePortrait", &S::InterfacePortrait},
        {"InterfaceTooltip", &S::InterfaceTooltip}, {"InterfaceMouseTooltip", &S::InterfaceMouseTooltip},
        {"InterfaceConsole", &S::InterfaceConsole}, {"InterfaceBlackBars", &S::InterfaceBlackBars},
        {"InterfaceInfoBar", &S::InterfaceInfoBar}, {"InterfaceAbilityBar", &S::InterfaceAbilityBar},
        {"InterfaceItemBar", &S::InterfaceItemBar}, {"InterfaceLeaderboard", &S::InterfaceLeaderboard},
        {"InterfaceMultiboard", &S::InterfaceMultiboard}, {"InterfaceAllyAbilityBar", &S::InterfaceAllyAbilityBar},
        {"InterfaceReplayPanel", &S::InterfaceReplayPanel}, {"InterfaceInventoryCover", &S::InterfaceInventoryCover},
        {"InterfaceAutoAspectRatio", &S::InterfaceAutoAspectRatio}, {"InterfaceHeroOverheadTip", &S::InterfaceHeroOverheadTip},
        {"FastMenu", &S::FastMenu}, {"EnforceHotkeys", &S::EnforceHotkeys}, {"LegacyConfig", &S::LegacyConfig},
        {"MouseLock", &S::MouseLock}, {"DisablePause", &S::DisablePause}, {"RemoveBlpLimit", &S::RemoveBlpLimit},
        {"LoadingNotification", &S::LoadingNotification}, {"RepeatRightClick", &S::RepeatRightClick},
        {"DetailedAttack", &S::DetailedAttack}, {"ExtendedAttack", &S::ExtendedAttack},
        {"DetailedDefense", &S::DetailedDefense}, {"ExtendedDefense", &S::ExtendedDefense},
        {"MagicResistance", &S::MagicResistance}, {"HealthManaText", &S::HealthManaText},
        {"CameraModifiable", &S::CameraModifiable}, {"HealthRegen", &S::HealthRegen}, {"ManaRegen", &S::ManaRegen},
        {"CompactNumbers", &S::CompactNumbers}, {"PercentNumbers", &S::PercentNumbers}, {"ManaBar", &S::ManaBar},
        {"ManaHeroesOnly", &S::ManaHeroesOnly}, {"Cooldowns", &S::Cooldowns}, {"CooldownIndicator", &S::CooldownIndicator},
        {"CooldownOverrideIndicator", &S::CooldownOverrideIndicator}, {"CooldownMinutes", &S::CooldownMinutes},
        {"BuffIndicator", &S::BuffIndicator}, {"BuffFade", &S::BuffFade}, {"BuffUpgradedBar", &S::BuffUpgradedBar},
        {"BuffDuration", &S::BuffDuration}, {"AuraDuration", &S::AuraDuration}, {"DamageNumbers", &S::DamageNumbers},
        {"DamageHeroesOnly", &S::DamageHeroesOnly}, {"DamageOwn", &S::DamageOwn}, {"DamageAllies", &S::DamageAllies},
        {"DamageEnemies", &S::DamageEnemies}, {"AutoCast", &S::AutoCast}, {"RemoveMapSizeLimit", &S::RemoveMapSizeLimit},
        {"Graphics", &S::Graphics}, {"FpsDisplay", &S::FpsDisplay}, {"FpsInLobby", &S::FpsInLobby},
        {"FrameBufferUnlocked", &S::FrameBufferUnlocked}, {"AdvancedFps", &S::AdvancedFps},
        {"DirectX9", &S::DirectX9}, {"VSync", &S::VSync}, {"GraphicsAutoUpdate", &S::GraphicsAutoUpdate},
        {"CustomBars", &S::CustomBars}, {"ExtendedBars", &S::ExtendedBars}, {"HealthBar", &S::HealthBar},
        {"HealthBarColors", &S::HealthBarColors}, {"HealthBarPlayerColors", &S::HealthBarPlayerColors},
        {"ManaBarColors", &S::ManaBarColors}, {"Buffs", &S::Buffs}, {"DelayReduction", &S::DelayReduction},
        {"QuickChat", &S::QuickChat}, {"QuickChatSendToAll", &S::QuickChatSendToAll},
        {"CooldownDisplayTime", &S::CooldownDisplayTime}, {"TruncateDigits", &S::TruncateDigits},
        {"HeroHotkeys", &S::HeroHotkeys}, {"HotkeysHeroesOnly", &S::HotkeysHeroesOnly},
    };
    constexpr std::pair<const char*, double S::*> kDoubles[] = {
        {"CameraDefaultDistance", &S::CameraDefaultDistance}, {"CameraDefaultHeight", &S::CameraDefaultHeight},
        {"CameraDefaultIncline", &S::CameraDefaultIncline}, {"CameraDefaultRotation", &S::CameraDefaultRotation},
        {"CameraDistanceStep", &S::CameraDistanceStep}, {"CameraHeightStep", &S::CameraHeightStep},
        {"CameraInclineStep", &S::CameraInclineStep}, {"CameraRotationStep", &S::CameraRotationStep},
        {"CameraFarZ", &S::CameraFarZ}, {"CameraFogZ", &S::CameraFogZ},
        {"CameraDistanceMin", &S::CameraDistanceMin}, {"CameraDistanceMax", &S::CameraDistanceMax},
        {"CameraHeightMin", &S::CameraHeightMin}, {"CameraHeightMax", &S::CameraHeightMax},
        {"CooldownTextSize", &S::CooldownTextSize}, {"BuffTextSize", &S::BuffTextSize},
        {"DamageTextSize", &S::DamageTextSize}, {"DamageDurationSeconds", &S::DamageDurationSeconds},
        {"PhysicalDamageOffset", &S::PhysicalDamageOffset}, {"MagicalDamageOffset", &S::MagicalDamageOffset},
        {"DamageHeight", &S::DamageHeight}, {"DamageAngle", &S::DamageAngle}, {"DamageSpeed", &S::DamageSpeed},
        {"HealthBarHeight", &S::HealthBarHeight}, {"ManaBarHeight", &S::ManaBarHeight},
    };
    constexpr std::pair<const char*, std::string S::*> kStrings[] = {
        {"RangeAttackKey", &S::RangeAttackKey}, {"RangeAttackHoverKey", &S::RangeAttackHoverKey},
        {"RangeSightKey", &S::RangeSightKey}, {"RangeSpellKey", &S::RangeSpellKey},
        {"RangeSpellHoverKey", &S::RangeSpellHoverKey}, {"RangeAttackColor", &S::RangeAttackColor},
        {"RangeSightColor", &S::RangeSightColor}, {"RangeSpellColor", &S::RangeSpellColor},
        {"CameraOverrideKey", &S::CameraOverrideKey}, {"CameraRestoreKey", &S::CameraRestoreKey},
        {"CameraDistanceKey", &S::CameraDistanceKey}, {"CameraHeightKey", &S::CameraHeightKey},
        {"CameraInclineKey", &S::CameraInclineKey}, {"CameraRotationKey", &S::CameraRotationKey},
        {"ManaBarColor", &S::ManaBarColor}, {"CooldownTextColor", &S::CooldownTextColor},
        {"PhysicalDamageColor", &S::PhysicalDamageColor}, {"MagicalDamageColor", &S::MagicalDamageColor},
        {"QuickChatKey", &S::QuickChatKey}, {"QuickChatMessage", &S::QuickChatMessage},
        {"CooldownShadowColor", &S::CooldownShadowColor}, {"HealthTextColor", &S::HealthTextColor},
        {"ManaTextColor", &S::ManaTextColor}, {"UnitSaveKey", &S::UnitSaveKey},
        {"UtilityInterfaceKey", &S::UtilityInterfaceKey}, {"UtilityWideScreenKey", &S::UtilityWideScreenKey},
        {"UtilityWindowModeKey", &S::UtilityWindowModeKey}, {"UtilityMouseLockKey", &S::UtilityMouseLockKey},
        {"UtilityPauseKey", &S::UtilityPauseKey}, {"UtilityClearMessagesKey", &S::UtilityClearMessagesKey},
        {"UtilityClearChatKey", &S::UtilityClearChatKey}, {"UtilityToggleMultiboardKey", &S::UtilityToggleMultiboardKey},
        {"UtilityShowHideMultiboardKey", &S::UtilityShowHideMultiboardKey}, {"UnitSelectKey", &S::UnitSelectKey},
        {"UnitAutoSelectKey", &S::UnitAutoSelectKey}, {"UnitClearSelectionKey", &S::UnitClearSelectionKey},
        {"SelfCastKey", &S::SelfCastKey}, {"AutocastToggleKey", &S::AutocastToggleKey},
        {"OwnHealthBarColor", &S::OwnHealthBarColor}, {"AllyHealthBarColor", &S::AllyHealthBarColor},
        {"EnemyHealthBarColor", &S::EnemyHealthBarColor}, {"AggressiveHealthBarColor", &S::AggressiveHealthBarColor},
        {"PassiveHealthBarColor", &S::PassiveHealthBarColor},
    };
    struct IntRule { const char* key; int S::*member; int minVal; int maxVal; const char* err; bool invalidArg; };
    constexpr IntRule kInts[] = {
        {"InterfaceAspectRatio", &S::InterfaceAspectRatio, 0, 4, "Invalid interface aspect ratio", true},
        {"RightClickDelayMs", &S::RightClickDelayMs, 1, 1000, "WFE integer setting required", false},
        {"CooldownRefreshMs", &S::CooldownRefreshMs, 50, 1000, "WFE integer setting required", false},
        {"BuffRefreshMs", &S::BuffRefreshMs, 5, 1000, "WFE integer setting required", false},
        {"AutoCastMouseDelayMs", &S::AutoCastMouseDelayMs, 1, 1000, "WFE integer setting required", false},
        {"GraphicsFpsLimit", &S::GraphicsFpsLimit, 0, 1000, "WFE integer setting required", false},
        {"GraphicsRefreshRate", &S::GraphicsRefreshRate, 0, 1000, "WFE integer setting required", false},
        {"LanDelayMs", &S::LanDelayMs, 0, 1000, "WFE integer setting required", false},
        {"BattleNetDelayMs", &S::BattleNetDelayMs, 0, 1000, "WFE integer setting required", false},
        {"GameStartDelaySeconds", &S::GameStartDelaySeconds, 0, 300, "WFE integer setting required", false},
        {"UnitCameraMode", &S::UnitCameraMode, 0, 2, "Invalid unit camera mode", false},
        {"HeroCameraTimeoutMs", &S::HeroCameraTimeoutMs, 0, 60000, "Invalid hero camera timeout", false},
        {"HeroCameraMode", &S::HeroCameraMode, 0, 2, "Invalid hero camera mode", false},
    };
    for (const auto& [k, m] : kBools) if (const auto it = json.find(k); it != json.end()) value.*m = it->get<bool>();
    for (const auto& [k, m] : kDoubles) if (const auto it = json.find(k); it != json.end()) value.*m = it->get<double>();
    for (const auto& [k, m] : kStrings) if (const auto it = json.find(k); it != json.end()) value.*m = it->get<std::string>();
    for (const auto& r : kInts) {
        const auto it = json.find(r.key);
        if (it == json.end()) continue;
        const bool outOfRange = !it->is_number_integer() ||
            (it->is_number_unsigned()
                ? it->get<uint64_t>() > static_cast<uint64_t>(r.maxVal)
                : (it->get<int64_t>() < r.minVal || it->get<int64_t>() > r.maxVal));
        if (outOfRange) {
            if (r.invalidArg) throw std::invalid_argument(r.err);
            throw std::runtime_error(r.err);
        }
        value.*(r.member) = it->get<int>();
    }
    // QuickChatBindings must run after kStrings so it overrides QuickChatKey/QuickChatMessage.
    if (const auto it = json.find("QuickChatBindings"); it != json.end()) {
        if (!it->is_array() || it->size() > 256) throw std::invalid_argument("Invalid quick-chat bindings");
        value.QuickChatBindings = std::vector<WfeChatBinding>{};
        for (const auto& row : *it) {
            if (!row.is_object()) throw std::invalid_argument("Invalid quick-chat row");
            value.QuickChatBindings->push_back({row.value("Key", std::string{}), row.value("Message", std::string{})});
        }
        value.QuickChatKey = value.QuickChatBindings->empty() ? "" : value.QuickChatBindings->front().Key;
        value.QuickChatMessage = value.QuickChatBindings->empty() ? "" : value.QuickChatBindings->front().Message;
    }
    if (const auto it = json.find("CommandBindings"); it != json.end()) {
        if (!it->is_array() || it->size() != 42) throw std::runtime_error("WFE command bindings require exactly 42 cells");
        for (size_t i = 0; i < 42; ++i) {
            value.CommandBindings[i].Key = it->at(i).at("Key").get<std::string>();
            value.CommandBindings[i].SmartCast = it->at(i).at("SmartCast").get<bool>();
        }
    }
    if (const auto it = json.find("HeroBindings"); it != json.end()) {
        if (!it->is_array() || it->size() != 7) throw std::runtime_error("Seven hero bindings required");
        for (size_t i = 0; i < 7; ++i) {
            if (!(*it)[i].is_object()) throw std::runtime_error("Invalid hero binding");
            value.HeroBindings[i].Key = (*it)[i].at("Key").get<std::string>();
            if ((*it)[i].contains("MoveCamera")) value.HeroBindings[i].MoveCamera = (*it)[i].at("MoveCamera").get<bool>();
        }
    }
    if (!value.Valid()) throw std::runtime_error("Invalid WFE setting");
    return value;
}

inline std::string WfeSettings::Profile() const {
    if (!Valid()) throw std::runtime_error("Invalid WFE setting");
    std::ostringstream text; text.imbue(std::locale::classic());
    auto flag = [](bool value) { return value ? "yes" : "no"; };
    text << "[FUNCTIONS]\r\nWIDESCREEN = no\r\nENFORCEHOTKEYS = " << flag(EnforceHotkeys) << "\r\nLEGACYCONFIG = " << flag(LegacyConfig) << "\r\n";
    text << "AUTOCAST = " << flag(AutoCast) << "\r\nREMOVEMAPSIZELIMIT = " << flag(RemoveMapSizeLimit) << "\r\nAUTOCASTMOUSEDELAY = " << AutoCastMouseDelayMs << "\r\n";
    text << "FASTMENU = " << flag(FastMenu) << "\r\n";
    text << "MOUSELOCK = " << flag(MouseLock) << "\r\n";
    text << "SINGLEPLAYERPAUSE = " << flag(DisablePause) << "\r\n";
    text << "BLPLIMITREMOVAL = " << flag(RemoveBlpLimit) << "\r\n";
    text << "LOADINGNOTIFICATION = " << flag(LoadingNotification) << "\r\n";
    text << "INSTANTRMC = " << flag(RepeatRightClick) << "\r\n";
    text << "CUSTOMATTACKTIP = " << flag(DetailedAttack) << "\r\n";
    text << "EXTENDEDATTACKTIP = " << flag(ExtendedAttack) << "\r\n";
    text << "CUSTOMDEFENSETIP = " << flag(DetailedDefense) << "\r\n";
    text << "EXTENDEDDEFENSETIP = " << flag(ExtendedDefense) << "\r\n";
    text << "WRITEMAGICRESIST = " << flag(MagicResistance) << "\r\n";
    text << "\r\n";
    text << "[GRAPHICS]\r\nISENABLED = " << flag(Graphics) << "\r\nFPSTYPE = " << flag(FpsDisplay) << "\r\nISFPSACTIVEINLOBBY = " << flag(FpsInLobby) << "\r\nFPSLIMIT = " << GraphicsFpsLimit << "\r\nFPSREFRESHRATE = " << GraphicsRefreshRate << "\r\nUNLOCKFRAMEBUFFER = " << flag(FrameBufferUnlocked) << "\r\nFPSADVANCEDINFO = " << flag(AdvancedFps) << "\r\nISDIRECTX9 = " << flag(DirectX9) << "\r\nISVSYNC = " << flag(VSync) << "\r\nISAUTOUPDATE = " << flag(GraphicsAutoUpdate) << "\r\n";
    text << "\r\n";
    text << "[CUSTOM_HEALTH_MANA]\r\nISDIGITTRUNCATE = " << flag(TruncateDigits) << "\r\n";
    text << "ISENABLED = " << flag(HealthManaText) << "\r\n";
    text << "ISSHORT = " << flag(CompactNumbers) << "\r\n";
    text << "ISPERCENT = " << flag(PercentNumbers) << "\r\n";
    text << "\r\n";
    text << "[CUSTOM_HEALTH]\r\nCOLOUR = 0x" << HealthTextColor << "\r\n";
    text << "SHOWREGEN = " << flag(HealthRegen) << "\r\n";
    text << "\r\n";
    text << "[CUSTOM_MANA]\r\nCOLOUR = 0x" << ManaTextColor << "\r\n";
    text << "SHOWREGEN = " << flag(ManaRegen) << "\r\n";
    text << "\r\n";
    text << "[CUSTOMBARS]\r\nISENABLED = " << flag(CustomBars) << "\r\nISEXTENDED = " << flag(ExtendedBars) << "\r\n";
    text << "\r\n";
    text << "[HEALTHBAR]\r\nISENABLED = " << flag(HealthBar) << "\r\nISCOLOURENABLED = " << flag(HealthBarColors) << "\r\nISPLAYERCOLOUR = " << flag(HealthBarPlayerColors) << "\r\nYOURCOLOUR = 0x" << OwnHealthBarColor << "\r\nALLYCOLOUR = 0x" << AllyHealthBarColor << "\r\nENEMYCOLOUR = 0x" << EnemyHealthBarColor << "\r\nNEUTRALAGGRESSIVECOLOUR = 0x" << AggressiveHealthBarColor << "\r\nNEUTRALPASSIVECOLOUR = 0x" << PassiveHealthBarColor << "\r\nHEIGHT = " << HealthBarHeight << "\r\n";
    text << "\r\n";
    text << "[MANABAR]\r\nHEIGHT = " << ManaBarHeight << "\r\nISCOLOURENABLED = " << flag(ManaBarColors) << "\r\n";
    text << "ISENABLED = " << flag(ManaBar) << "\r\n";
    text << "ISHEROONLY = " << flag(ManaHeroesOnly) << "\r\n";
    text << "COLOUR = " << "0x" + ManaBarColor << "\r\n";
    text << "\r\n";
    text << "[COOLDOWNUI]\r\nDISPLAYTIME = " << flag(CooldownDisplayTime) << "\r\nOVERRIDEINDICATOR = " << flag(CooldownOverrideIndicator) << "\r\nENABLEFADE = no\r\nSHADOWCOLOUR = 0x" << CooldownShadowColor << "\r\n";
    text << "ISENABLED = " << flag(Cooldowns) << "\r\n";
    text << "SHOWINDICATOR = " << flag(CooldownIndicator) << "\r\n";
    text << "DISPLAYMINUTES = " << flag(CooldownMinutes) << "\r\n";
    text << "REFRESHTIME = " << CooldownRefreshMs << "\r\n";
    text << "TEXTSIZE = " << CooldownTextSize << "\r\n";
    text << "TEXTCOLOUR = " << "0x" + CooldownTextColor << "\r\n";
    text << "\r\n";
    text << "[BUFFUI]\r\nISUPGRADEDBUFFBAR = " << flag(BuffUpgradedBar) << "\r\nSHOWINDICATOR = " << flag(BuffIndicator) << "\r\nENABLEFADE = " << flag(BuffFade) << "\r\nTEXTSIZE = " << BuffTextSize << "\r\n";
    text << "ISDRAWBUFFDURATION = " << flag(BuffDuration) << "\r\n";
    text << "ISDRAWAURADURATION = " << flag(AuraDuration) << "\r\n";
    text << "REFRESHTIME = " << BuffRefreshMs << "\r\n";
    text << "ISENABLED = " << flag(Buffs) << "\r\n";
    text << "\r\n";
    text << "[CAMERA]\r\nCAMERAMODIFIABLE = " << flag(CameraModifiable) << "\r\n";
    const auto cameraPrecision=text.precision(std::numeric_limits<double>::max_digits10);
    text << "DISTANCE = " << CameraDefaultDistance << "\r\nHEIGHT = " << CameraDefaultHeight << "\r\nYAW = " << CameraDefaultRotation << "\r\nPITCH = " << CameraDefaultIncline << "\r\n";
    text.precision(cameraPrecision);
    text << "DISTANCESTEP = " << CameraDistanceStep << "\r\n";
    text << "HEIGHTSTEP = " << CameraHeightStep << "\r\n";
    text << "PITCHSTEP = " << CameraInclineStep << "\r\n";
    text << "YAWSTEP = " << CameraRotationStep << "\r\n";
    text << "FARZ = " << CameraFarZ << "\r\n";
    text << "FOGZ = " << CameraFogZ << "\r\n";
    text << "DISTANCE_MIN = " << CameraDistanceMin << "\r\n";
    text << "DISTANCE_MAX = " << CameraDistanceMax << "\r\n";
    text << "HEIGHT_MIN = " << CameraHeightMin << "\r\n";
    text << "HEIGHT_MAX = " << CameraHeightMax << "\r\n";
    text << "[DAMAGEDRAW]\r\nPHYSICALOFFSET = " << PhysicalDamageOffset << "\r\nMAGICALOFFSET = " << MagicalDamageOffset << "\r\nHEIGHT = " << DamageHeight << "\r\nANGLE = " << DamageAngle << "\r\nSPEED = " << DamageSpeed << "\r\n";
    text << "ISENABLED = " << flag(DamageNumbers) << "\r\n";
    text << "ISHEROONLY = " << flag(DamageHeroesOnly) << "\r\n";
    text << "ISMY = " << flag(DamageOwn) << "\r\n";
    text << "ISALLY = " << flag(DamageAllies) << "\r\n";
    text << "ISENEMY = " << flag(DamageEnemies) << "\r\n";
    text << "SIZE = " << DamageTextSize << "\r\n";
    text << "DURATION = " << DamageDurationSeconds << "\r\n";
    text << "PHYSICALCOLOUR = " << "0x" + PhysicalDamageColor << "\r\n";
    text << "MAGICALCOLOUR = " << "0x" + MagicalDamageColor << "\r\n";
    text << "\r\n";
    text << "[INDICATORS]\r\nISCOLOURENABLED = " << flag(RangeCustomColors) << "\r\nATTACKCOLOUR = 0x" << RangeAttackColor << "\r\nSPELLAOECOLOUR = 0x" << RangeSpellColor << "\r\nSIGHTRADIUSCOLOUR = 0x" << RangeSightColor << "\r\n";
    text << "\r\n";
    text << "[HEROBINDS]\r\nENABLE = " << flag(HeroHotkeys) << "\r\nCAMERAMOVETIMEOUT = " << HeroCameraTimeoutMs << "\r\nCAMERAMOVECONTROL = " << HeroCameraMode << "\r\n";
    for (size_t i = 0; i < 7; ++i) text << "KEY_" << i+1 << " = " << HeroBindings[i].Key << "\r\nMOVECAMERA_" << i+1 << " = " << flag(HeroBindings[i].MoveCamera) << "\r\n";
    text << "\r\n";
    text << "[UPGRADEDUI]\r\nISENABLED = " << flag(InterfaceModification&&InterfaceUpgraded) << "\r\nISAUTOASPECTRATIO = " << flag(InterfaceAutoAspectRatio) << "\r\nASPECTRATIOID = " << InterfaceAspectRatio << "\r\n";
    text << "\r\n";
    // Visibility switch for native CUnitTip frame; UnitInfo renders resources
    // inside that same native frame when enabled.
    text << "[INTERFACE]\r\nISCUSTOMUIDRAW = " << flag(InterfaceModification) << "\r\nISUPPERMENUBAR = " << flag(InterfaceUpperMenuBar) << "\r\nISRESOURCEBAR = " << flag(InterfaceResourceBar) << "\r\nISSLIMCURSOR = " << flag(InterfaceSlimCursor) << "\r\nISHEROOVERHEADTIP = " << flag(InterfaceHeroOverheadTip) << "\r\nISALLYABILITYBAR = " << flag(InterfaceAllyAbilityBar) << "\r\n";
    text << "ISMINIMAP = " << flag(InterfaceMinimap) << "\r\nISPEONBAR = " << flag(InterfacePeonBar) << "\r\nISTIMEOFDAYINDICATOR = " << flag(InterfaceTimeOfDay) << "\r\n";
    text << "ISHEROBAR = " << flag(InterfaceHeroBar) << "\r\n";
    text << "ISMINIMAPBUTTONS = " << flag(InterfaceMinimapButtons) << "\r\nISPORTRAIT = " << flag(InterfacePortrait)
         << "\r\nISTOOLTIP = " << flag(InterfaceTooltip) << "\r\nISATTACHTOOLTIP = " << flag(InterfaceMouseTooltip) << "\r\n";
    text << "ISCONSOLE = " << flag(InterfaceConsole) << "\r\nISINVENTORYCOVER = " << flag(InterfaceInventoryCover) << "\r\n";
    text << "ISBLACKBARS = " << flag(InterfaceBlackBars) << "\r\n";
    text << "ISINFOBAR = " << flag(InterfaceInfoBar) << "\r\n";
    text << "ISITEMBAR = " << flag(InterfaceItemBar) << "\r\nISABILITYBAR = " << flag(InterfaceAbilityBar) << "\r\n";
    text << "ISLEADERBOARD = " << flag(InterfaceLeaderboard) << "\r\nISMULTIBOARD = " << flag(InterfaceMultiboard) << "\r\nISREPLAYPANEL = " << flag(InterfaceReplayPanel) << "\r\n";
    text << "\r\n";
    text << "[DELAY]\r\nISENABLED = " << flag(DelayReduction) << "\r\nGAMESTART = " << GameStartDelaySeconds << "\r\nLAN = " << LanDelayMs << "\r\nBATTLE.NET = " << BattleNetDelayMs << "\r\n";
    text << "RMCCLICK = " << RightClickDelayMs << "\r\n";
    text << "\r\n";
    text << "[LAUNCHER]\r\nBORDERLESS = no\r\nAUTOINJECTOR = no\r\nAUTOINJECT_WFE = no\r\nLOAD_ADD_LIBRARIES = no\r\n";
    text << "\r\n";
    text << "[QUICKCHAT]\r\nSENDTOALL = " << flag(QuickChatSendToAll) << "\r\n";
    if(QuickChat){size_t index=0;for(const auto& row:ChatBindings())if(!row.Key.empty()){
        text<<"Key"<<index<<" = "<<row.Key<<"\r\nMsg"<<index<<" = "<<row.Message<<"\r\n";++index;}}
    text << "\r\n";
    text << "[HOTKEYS]\r\nSELFCAST = " << SelfCastKey << "\r\nAUTOCAST = " << AutocastToggleKey << "\r\nUTILWINDOWMODE = " << UtilityWindowModeKey << "\r\nUTILMOUSELOCK = " << UtilityMouseLockKey << "\r\nUTILWIDESCREEN = " << UtilityWideScreenKey << "\r\nUTILPAUSE = " << UtilityPauseKey << "\r\nUTILUI = " << UtilityInterfaceKey << "\r\nUTILTOGGLEMULTIBOARD = " << UtilityToggleMultiboardKey << "\r\nUTILSHOWHIDEMULTIBOARD = " << UtilityShowHideMultiboardKey << "\r\nUTILUPDATE = \r\nCAMERAOVERRRIDE = " << CameraOverrideKey << "\r\nCAMERARESTORE = " << CameraRestoreKey << "\r\nCAMERATILT = " << CameraInclineKey << "\r\nCAMERADISTANCE = " << CameraDistanceKey << "\r\nCAMERAHEIGHT = " << CameraHeightKey << "\r\nCAMERAROTATION = " << CameraRotationKey << "\r\nUNITSAVE = " << UnitSaveKey << "\r\nUNITSELECT = " << UnitSelectKey << "\r\nUNITAUTOSELECTION = " << UnitAutoSelectKey << "\r\nUNITCLEARSELECTION = " << UnitClearSelectionKey << "\r\nUNITMOVECAMERA = " << std::array<const char*,3>{"Off","On Key","Always"}[UnitCameraMode] << "\r\nUTILCLEARMESSAGES = " << UtilityClearMessagesKey << "\r\nUTILCLEARCHAT = " << UtilityClearChatKey << "\r\nDRAWATTACKONHOVER = " << RangeAttackHoverKey << "\r\nDRAWATTACK = " << RangeAttackKey << "\r\nDRAWSPELLAOEONHOVER = " << RangeSpellHoverKey << "\r\nDRAWSPELLAOE = " << RangeSpellKey << "\r\nDRAWSIGHTRADIUS = " << RangeSightKey << "\r\nISHEROONLY = " << flag(HotkeysHeroesOnly) << "\r\n";
    text << "\r\n";
    text << "[KEYBINDS]\r\n";
    for(size_t i=0;i<42;++i)text << WfeCommandKeys::Name(i) << " = " << CommandBindings[i].Key << "\r\n";
    text << "SMARTCAST = no\r\nAUTOCAST = no\r\nISENABLED = no\r\n";
    text << "\r\n";
    text << "[SMARTCAST]\r\n";
    for(size_t i=0;i<42;++i)text << WfeCommandKeys::Name(i) << " = " << flag(CommandBindings[i].SmartCast) << "\r\n";
    text << "\r\n";
    return text.str();
}

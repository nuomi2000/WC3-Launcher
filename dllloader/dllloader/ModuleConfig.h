#pragma once
#include "MemoryGuardSettings.h"
#include "SmartCastSettings.h"
#include "GameOptSettings.h"
#include "UnitInfoSettings.h"
#include "FeatureSettings.h"
#include "MapRevealSettings.h"
#include "AssistSettings.h"
#include "SharedFeatureSettings.h"
#include "LanBroadcastSettings.h"
// 配置結構
struct ModuleConfig {
    std::vector<WfeCommandKeys::Key> windowsChatKeys;
    bool cheatEnabled = false;
    bool mapHackEnabled = false;
    bool showUnitInfoEnabled = false;
    bool platformPlayerNameEnabled = true;
    bool platformLocalValuesEnabled = false;
    bool showTradeEnabled = false;
    bool fullScreenSwitcherEnabled = false;
    bool crashTrackingEnabled = false;
    bool memoryOptimizationEnabled = false;
    // Compatibility switch: load Extensions/Mods inside DllMain instead of deferring.
    bool legacyExtensionLoading = false;
    SmartCastSettings smartCast;
    bool smartCastProbe = false; // optional diagnostics for in-process smart cast
    StormBreakerSettings stormBreaker;
    WarcraftHelperSettings warcraftHelper;
    UnitInfoSettings unitInfo;
    PlatformSimulationSettings platformSimulation;
    TradeDisplaySettings tradeDisplay;
    MapRevealSettings mapReveal;
    WfeSettings wfe;
    SharedFeatureSettings sharedFeatures;
    FullScreenSettings fullscreen;
    LanBroadcastSettings lanBroadcast;

    // 重試配置
    int maxRetries = 10;
    int retryDelayMs = 50;

    // 日誌配置
    std::string playerName;
    std::string logLevel = "INFO";
    bool enableDebugLog = false;
    std::string reloadSettingsKey;

    // 驗證配置
    bool IsValid() const {
        if (!reloadSettingsKey.empty()) {
            const auto parsed = WfeCommandKeys::Parse(reloadSettingsKey);
            if (reloadSettingsKey.size() > 40 || !parsed || parsed.code > 255 ||
                parsed.code == VK_CONTROL || parsed.code == VK_MENU || parsed.code == VK_SHIFT ||
                WfeCommandKeys::MouseButton(parsed.code))
                return false;
        }
        if (mapHackEnabled) for (int key : mapReveal.Keys()) {
            if (smartCast.inventory && smartCast.SlotOf(key) >= 0) return false;
            if (fullScreenSwitcherEnabled && ((fullscreen.shortcut == "F11" && key == VK_F11) ||
                (fullscreen.shortcut == "F12" && key == VK_F12))) return false;
        }
        const int fullscreenKey = fullscreen.shortcut == "F11" ? VK_F11 : fullscreen.shortcut == "F12" ? VK_F12 : 0;
        if (fullScreenSwitcherEnabled && smartCast.inventory && fullscreenKey && smartCast.SlotOf(fullscreenKey) >= 0)
            return false;
        return maxRetries > 0 && maxRetries <= 100 &&
               retryDelayMs > 0 && retryDelayMs <= 5000;
    }
};

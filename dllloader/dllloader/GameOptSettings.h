#pragma once
#include "third_party/nlohmann/json.hpp"

struct WarcraftHelperSettings {
    // Derived from an enabled WFE hotkey; never read from user JSON.
    bool runtimeWideScreenToggle = false;
    bool runtimeSharedWindowControls = false;
    bool unlockFPS = true, showFPS = true, wideScreen = true, autoFullScreen = false;
    bool unlockMapSize = true, showHPBar = false, autoSaveReplay = true, fpsLimit = true;
    int targetFps = 300;
    static WarcraftHelperSettings Parse(const nlohmann::json& value) {
        WarcraftHelperSettings settings;
        if (!value.is_object()) throw std::runtime_error("WarcraftHelper must be an object");
        auto read = [&](const char* key, bool& target) { if (value.contains(key)) value[key].get_to(target); };
        read("UnlockFPS", settings.unlockFPS); read("ShowFPS", settings.showFPS);
        read("WideScreen", settings.wideScreen); read("AutoFullScreen", settings.autoFullScreen);
        read("UnlockMapSize", settings.unlockMapSize); read("ShowHPBar", settings.showHPBar);
        read("AutoSaveReplay", settings.autoSaveReplay); read("FpsLimit", settings.fpsLimit);
        if (value.contains("TargetFps")) {
            const auto& fps = value["TargetFps"];
            if (!fps.is_number_integer() || fps < 20 || fps > 1000) throw std::runtime_error("TargetFps must be 20-1000");
            settings.targetFps = fps.get<int>();
        }
        return settings;
    }
};
namespace WarcraftHelperIntegration {
const char* Reload(const WarcraftHelperSettings& settings);
const char* Initialize(const WarcraftHelperSettings& settings);
// Enable only previously deferred FPS/map-limit plugins if WFE could not start.
const char* RestoreDeferredFeatures(const WarcraftHelperSettings& requested);
void RequestStop();
void RestoreWindowControls();
void CompleteDeferredInit(bool allowLoadLibrary = true);
}

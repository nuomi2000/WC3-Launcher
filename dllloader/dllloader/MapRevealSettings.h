#pragma once
#include "FeatureSettings.h"
#include <array>
#include <vector>

struct MapRevealSettings {
    bool startEnabled = true, revealUnits = true, clickableUnits = true, enemyPings = true;
    bool enableTrade = true, dotaAHBypass = true, cameraEnabled = true, showMessages = true;
    int fogMode = 0, cameraStep = 100;
    std::string toggleKey = "F5", fogKey = "F6", increaseKey = "Plus", decreaseKey = "Minus";
    bool operator==(const MapRevealSettings& other) const noexcept {
        return startEnabled == other.startEnabled && revealUnits == other.revealUnits &&
            clickableUnits == other.clickableUnits && enemyPings == other.enemyPings &&
            enableTrade == other.enableTrade && dotaAHBypass == other.dotaAHBypass &&
            cameraEnabled == other.cameraEnabled && showMessages == other.showMessages &&
            fogMode == other.fogMode && cameraStep == other.cameraStep &&
            toggleKey == other.toggleKey && fogKey == other.fogKey &&
            increaseKey == other.increaseKey && decreaseKey == other.decreaseKey;
    }
    static int Key(std::string_view value) {
        if (value == "Plus") return VK_OEM_PLUS;
        if (value == "Minus") return VK_OEM_MINUS;
        if (value == "NumPlus") return VK_ADD;
        if (value == "NumMinus") return VK_SUBTRACT;
        if (value.size() == 2 && value[0] == 'F' && value[1] >= '1' && value[1] <= '9') return VK_F1 + (value[1] - '1');
        if (value.size() == 3 && value[0] == 'F' && value[1] == '1' && value[2] >= '0' && value[2] <= '2') return VK_F10 + (value[2] - '0');
        return 0;
    }
    std::vector<int> Keys() const {
        std::vector<int> keys{ Key(toggleKey), Key(fogKey) };
        if (cameraEnabled) { keys.push_back(Key(increaseKey)); keys.push_back(Key(decreaseKey)); }
        return keys;
    }
    bool Valid() const {
        if (fogMode < 0 || fogMode > 1 || cameraStep < 50 || cameraStep > 1000 ||
            !Key(toggleKey) || !Key(fogKey) || !Key(increaseKey) || !Key(decreaseKey)) return false;
        const auto keys = Keys();
        for (size_t i = 0; i < keys.size(); ++i) for (size_t j = i + 1; j < keys.size(); ++j)
            if (keys[i] == keys[j]) return false;
        return true;
    }
    static MapRevealSettings Parse(const nlohmann::json& value) {
        FeatureSettingsDetail::Object(value);
        MapRevealSettings s;
        s.startEnabled = value.value("StartEnabled", s.startEnabled);
        s.revealUnits = value.value("RevealUnits", s.revealUnits);
        s.clickableUnits = value.value("ClickableUnits", s.clickableUnits);
        s.enemyPings = value.value("EnemyPings", s.enemyPings);
        s.enableTrade = value.value("EnableTrade", s.enableTrade);
        s.dotaAHBypass = value.value("DotaAHBypass", s.dotaAHBypass);
        s.cameraEnabled = value.value("CameraEnabled", s.cameraEnabled);
        s.showMessages = value.value("ShowMessages", s.showMessages);
        s.fogMode = FeatureSettingsDetail::Integer(value, "FogMode", s.fogMode, 0, 1);
        s.cameraStep = FeatureSettingsDetail::Integer(value, "CameraStep", s.cameraStep, 50, 1000);
        s.toggleKey = value.value("ToggleKey", s.toggleKey);
        s.fogKey = value.value("FogKey", s.fogKey);
        s.increaseKey = value.value("IncreaseKey", s.increaseKey);
        s.decreaseKey = value.value("DecreaseKey", s.decreaseKey);
        if (!s.Valid()) throw std::runtime_error("Invalid map reveal settings");
        return s;
    }
};

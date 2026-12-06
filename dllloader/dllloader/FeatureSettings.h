#pragma once
#include <Windows.h>
#include <string>
#include <tuple>
#include <vector>
#include "third_party/nlohmann/json.hpp"

namespace FeatureSettingsDetail {
inline void Object(const nlohmann::json& value) {
    if (!value.is_object()) throw std::runtime_error("Feature settings must be an object");
}
inline int Integer(const nlohmann::json& value, const char* key, int fallback, int low, int high) {
    if (!value.contains(key)) return fallback;
    const auto& entry = value[key];
    if (!entry.is_number_integer() || entry < low || entry > high)
        throw std::runtime_error(std::string("Invalid feature setting: ") + key);
    return entry.get<int>();
}
}

struct PlatformSimulationSettings {
    bool redVip = true, blueVip = true, mallItems = true, mapLevelEnabled = true;
    bool legacyBilling = false;
    int legacyItemCount = 1;
    std::string legacyItemKeys;
    int mapLevel = 99, rankMinimum = 1, rankMaximum = 3, fixedRank = 1;
    std::string rankMode = "random";
    bool Valid() const {
        return mapLevel >= 0 && mapLevel <= 9999 &&
            (rankMode == "off" || rankMode == "random" || rankMode == "fixed") &&
            rankMinimum >= 1 && rankMaximum <= 1000000 && rankMinimum <= rankMaximum &&
            fixedRank >= 1 && fixedRank <= 1000000 && legacyItemCount >= 1 && legacyItemCount <= 9999 &&
            legacyItemKeys.size() <= 4096 && legacyItemKeys.find('\0') == std::string::npos && ValidKeys();
    }
    std::vector<std::string> ItemKeys() const {
        std::vector<std::string> result;
        size_t start = 0;
        while (start <= legacyItemKeys.size()) {
            const auto end = legacyItemKeys.find('\n', start);
            auto key = legacyItemKeys.substr(start, end == std::string::npos ? end : end - start);
            const auto first = key.find_first_not_of(" \t\r");
            if (first != std::string::npos) result.push_back(key.substr(first, key.find_last_not_of(" \t\r") - first + 1));
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return result;
    }
    bool ValidKeys() const {
        const auto keys = ItemKeys();
        if (keys.size() > 128) return false;
        for (const auto& key : keys) {
            if (key.size() > 256) return false;
            wchar_t text[257]{};
            const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, key.data(), static_cast<int>(key.size()), text, 257);
            if (!length || length > 64) return false;
            for (int i = 0; i < length; ++i) if (text[i] < 32 || (text[i] >= 127 && text[i] <= 159)) return false;
        }
        return true;
    }
    bool operator==(const PlatformSimulationSettings& other) const {
        return std::tie(redVip, blueVip, mallItems, mapLevelEnabled, mapLevel, rankMinimum, rankMaximum, fixedRank, rankMode, legacyBilling, legacyItemCount, legacyItemKeys) ==
            std::tie(other.redVip, other.blueVip, other.mallItems, other.mapLevelEnabled, other.mapLevel,
                other.rankMinimum, other.rankMaximum, other.fixedRank, other.rankMode, other.legacyBilling, other.legacyItemCount, other.legacyItemKeys);
    }
    static PlatformSimulationSettings Parse(const nlohmann::json& value) {
        PlatformSimulationSettings result;
        FeatureSettingsDetail::Object(value);
        result.redVip = value.value("RedVip", true);
        result.blueVip = value.value("BlueVip", true);
        result.mallItems = value.value("MallItems", true);
        result.mapLevelEnabled = value.value("MapLevelEnabled", true);
        result.legacyBilling = value.value("LegacyBilling", false);
        result.legacyItemCount = FeatureSettingsDetail::Integer(value, "LegacyItemCount", 1, 1, 9999);
        result.legacyItemKeys = value.value("LegacyItemKeys", std::string{});
        result.mapLevel = FeatureSettingsDetail::Integer(value, "MapLevel", 99, 0, 9999);
        result.rankMinimum = FeatureSettingsDetail::Integer(value, "RankMinimum", 1, 1, 1000000);
        result.rankMaximum = FeatureSettingsDetail::Integer(value, "RankMaximum", 3, 1, 1000000);
        result.fixedRank = FeatureSettingsDetail::Integer(value, "FixedRank", 1, 1, 1000000);
        result.rankMode = value.value("RankMode", result.rankMode);
        if (!result.Valid()) throw std::runtime_error("Invalid platform simulation settings");
        return result;
    }
};

struct TradeDisplaySettings {
    int durationSeconds = 8;
    bool playerColors = true, showGold = true, showWood = true, hideZeroAmounts = false;
    std::string prefix = "[汽水好胖]";
    bool Valid() const {
        if (durationSeconds < 1 || durationSeconds > 60 || (!showGold && !showWood) || prefix.size() > 128) return false;
        if (prefix.empty()) return true;
        wchar_t text[129]{};
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, prefix.data(),
            static_cast<int>(prefix.size()), text, 129);
        if (!length || length > 32) return false;
        for (int i = 0; i < length; ++i)
            if (text[i] < 32 || (text[i] >= 127 && text[i] <= 159) || text[i] == L'|') return false;
        return true;
    }
    static TradeDisplaySettings Parse(const nlohmann::json& value) {
        TradeDisplaySettings result;
        FeatureSettingsDetail::Object(value);
        result.durationSeconds = FeatureSettingsDetail::Integer(value, "DurationSeconds", 8, 1, 60);
        result.playerColors = value.value("PlayerColors", true);
        result.showGold = value.value("ShowGold", true);
        result.showWood = value.value("ShowWood", true);
        result.hideZeroAmounts = value.value("HideZeroAmounts", false);
        result.prefix = value.value("Prefix", result.prefix);
        if (!result.Valid()) throw std::runtime_error("Invalid trade display settings");
        return result;
    }
};

struct FullScreenSettings {
    std::string shortcut = "AltEnter";
    bool useWorkArea = false;
    int windowedPercent = 75;
    bool Valid() const {
        return (shortcut == "AltEnter" || shortcut == "F11" || shortcut == "F12") &&
            windowedPercent >= 40 && windowedPercent <= 100;
    }
    static FullScreenSettings Parse(const nlohmann::json& value) {
        FullScreenSettings result;
        FeatureSettingsDetail::Object(value);
        result.shortcut = value.value("Shortcut", result.shortcut);
        result.useWorkArea = value.value("UseWorkArea", false);
        result.windowedPercent = FeatureSettingsDetail::Integer(value, "WindowedPercent", 75, 40, 100);
        if (!result.Valid()) throw std::runtime_error("Invalid fullscreen settings");
        return result;
    }
};

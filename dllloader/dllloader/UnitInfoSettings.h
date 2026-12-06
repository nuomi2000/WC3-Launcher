#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include "third_party/nlohmann/json.hpp"

// Built-in replacement for Mods\ShowUnitInfo.dll (restricted scope, see README).
struct UnitInfoSettings {
    int style = 0;                 // 0 standard, 1 abbreviated, 2 detailed
    int position = 2;              // 0 cursor overlay, 1 top-left overlay, 2 native world unit name frame
    int fontSize = 16, backgroundOpacity = 88;
    bool showBars = true;
    bool debug = false;            // detailed fields in any style; style 2 always includes them
    bool allUnits = true;          // false: heroes only
    uint32_t food = 0xFFFF7F50, gold = 0xFFFFFF00, lumber = 0xFF00FF00, level = 0xFFFF0000;
    uint32_t life = 0xFF00FF00, mana = 0xFF2DFFFF, debugColor = 0xFF80DEEA;
    std::string chatText = u8"{owner} 的 {name} Lv{level} 生命 {life}/{maxlife} 魔法 {mana}/{maxmana}";
    bool disableSinglePlayerPause = false;
    unsigned runtimeChatKey='E',runtimeChatModifiers=2; // derived shared shortcut

    static uint32_t ParseColor(const nlohmann::json& value, const char* key) {
        if (!value.is_string()) throw std::runtime_error(std::string("UnitInfo.") + key + " must be an AARRGGBB string");
        const auto text = value.get<std::string>();
        if (text.size() != 8 || text.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            throw std::runtime_error(std::string("UnitInfo.") + key + " must be 8 hex digits (AARRGGBB)");
        return static_cast<uint32_t>(std::stoul(text, nullptr, 16));
    }

    static UnitInfoSettings Parse(const nlohmann::json& value) {
        UnitInfoSettings s;
        if (!value.is_object()) throw std::runtime_error("UnitInfo must be an object");
        auto flag = [&](const char* key, bool& target) { if (value.contains(key)) value[key].get_to(target); };
        auto color = [&](const char* key, uint32_t& target) { if (value.contains(key)) target = ParseColor(value[key], key); };
        auto integer = [&](const char* key, int& target, int min, int max) {
            if (!value.contains(key)) return;
            const auto& v = value[key];
            if (!v.is_number_integer() || v < min || v > max)
                throw std::runtime_error(std::string("UnitInfo.") + key + " is out of range");
            target = v.get<int>();
        };
        int version = 1;
        integer("PresentationVersion", version, 1, 3);
        integer("Style", s.style, 0, 2);
        integer("Position", s.position, 0, 2);
        integer("FontSize", s.fontSize, 12, 24);
        integer("BackgroundOpacity", s.backgroundOpacity, 25, 100);
        flag("ShowBars", s.showBars);
        // v1 used Style for both location and formatting.
        if (version == 1) {
            s.style = s.style == 2 ? 1 : 0;
        }
        // Move existing panels into Warcraft's own unit name frame once. v3
        // preserves any subsequent explicit choice of a legacy overlay location.
        if (version < 3) s.position = 2;
        flag("Debug", s.debug); flag("AllUnits", s.allUnits);
        flag("DisableSinglePlayerPause", s.disableSinglePlayerPause);
        color("FoodColor", s.food); color("GoldColor", s.gold); color("LumberColor", s.lumber);
        color("LevelColor", s.level); color("LifeColor", s.life); color("ManaColor", s.mana);
        color("DebugColor", s.debugColor);
        if (value.contains("ChatText")) {
            if (!value["ChatText"].is_string()) throw std::runtime_error("UnitInfo.ChatText must be a string");
            s.chatText = value["ChatText"].get<std::string>();
            if (s.chatText.size() > 200) throw std::runtime_error("UnitInfo.ChatText must be at most 200 bytes");
        }
        return s;
    }
};

namespace UnitInfo {
// Returns nullptr on success, otherwise a stable diagnostic for the loader log.
using PauseOwner = bool(*)();
const char* Initialize(const UnitInfoSettings& settings, PauseOwner pauseOwner = nullptr);
const char* Reload(const UnitInfoSettings& settings);
}

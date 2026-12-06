#pragma once
#include <array>
#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include "third_party/nlohmann/json.hpp"

// Mirrors the launcher's HotkeySettings ("Hotkeys") plus the Inv/Skill switches.
struct SmartCastSettings {
    bool inventory = false, smartCast = false;
    std::array<int, 6> slots{ '1', '2', '3', '4', '5', '6' }; // virtual keys
    bool inventorySmartCast = true;
    std::string keys = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

    static int ToVirtualKey(std::string name) {
        // Same normalisation as the launcher (Trim + upper case) so both sides accept the same input.
        const auto first = name.find_first_not_of(" \t\r\n"), last = name.find_last_not_of(" \t\r\n");
        name = first == std::string::npos ? std::string() : name.substr(first, last - first + 1);
        for (auto& c : name) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
        if (name.size() == 1 && ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= '0' && name[0] <= '9'))) return name[0];
        if ((name.size() == 2 || name.size() == 3) && name[0] == 'F') {
            const int f = std::atoi(name.c_str() + 1);
            if (f >= 1 && f <= 12 && std::to_string(f) == name.substr(1)) return 0x6F + f;
        }
        return 0;
    }
    bool IsCastKey(int vk) const {
        return vk >= 'A' && vk <= 'Z' && keys.find(static_cast<char>(vk)) != std::string::npos;
    }
    int SlotOf(int vk) const {
        for (int i = 0; i < 6; ++i) if (slots[i] == vk) return i;
        return -1;
    }
    static SmartCastSettings Parse(const nlohmann::json& value) {
        SmartCastSettings s;
        if (!value.is_object()) throw std::runtime_error("Hotkeys must be an object");
        for (int i = 0; i < 6; ++i) {
            const std::string key = "Slot" + std::to_string(i + 1);
            if (!value.contains(key)) continue;
            if (!value[key].is_string() || !(s.slots[i] = ToVirtualKey(value[key].get<std::string>())))
                throw std::runtime_error("Hotkeys." + key + " must be A-Z, 0-9 or F1-F12");
        }
        for (int i = 0; i < 6; ++i) for (int j = i + 1; j < 6; ++j)
            if (s.slots[i] == s.slots[j]) throw std::runtime_error("Hotkeys slot keys must be unique");
        if (value.contains("InventorySmartCast")) value["InventorySmartCast"].get_to(s.inventorySmartCast);
        if (value.contains("SmartCastKeys")) {
            if (!value["SmartCastKeys"].is_string()) throw std::runtime_error("Hotkeys.SmartCastKeys must be a string");
            s.keys.clear();
            for (char c : value["SmartCastKeys"].get<std::string>()) {
                c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
                if (c < 'A' || c > 'Z') throw std::runtime_error("Hotkeys.SmartCastKeys must contain only letters");
                s.keys.push_back(c);
            }
        }
        return s;
    }
};

namespace SmartCast {
// Reserve the supported in-game input owner while both switches are off.
// Saving a live enable installs its input hooks on the game UI thread.
bool ReserveDisabled();
// In-process smart cast for Game.dll 1.27a. Returns nullptr on success.
const char* Initialize(const SmartCastSettings& settings);
const char* Reload(const SmartCastSettings& settings);
}


#pragma once
// ============================================================================
// OpenDzGameObjects.h — Clean-Room Open-Source C++17 Object Extension State
// Covers Doodads, Effects, Items, TextTags, Unit Order Queues & Unit/Ability State
// ============================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace opendz_objects {

struct DoodadRecord {
    int32_t handle = 0;
    int32_t typeId = 0;
    int32_t variation = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float face = 0.0f;
    float scale = 1.0f;
    float scaleX = 1.0f, scaleY = 1.0f, scaleZ = 1.0f;
    float timeScale = 1.0f;
    int32_t teamColor = 0;
    int32_t color = static_cast<int32_t>(0xFFFFFFFFu);
    bool visible = true;
    int32_t currentAnim = 0;
    std::string model;
};

struct EffectRecord {
    int32_t color = static_cast<int32_t>(0xFFFFFFFFu);
    int32_t alpha = 255;
    int32_t teamColor = 0;
    float scale = 1.0f;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool visible = true;
    std::string model;
};

struct ItemRecord {
    int32_t color = static_cast<int32_t>(0xFFFFFFFFu);
    int32_t alpha = 255;
    float size = 1.0f;
    float scaleX = 1.0f, scaleY = 1.0f, scaleZ = 1.0f;
    float rotX = 0.0f, rotY = 0.0f, rotZ = 0.0f;
    std::string model;
    std::string portrait;
};

struct TextTagRecord {
    int32_t startAlpha = 255;
    int32_t shadowColor = static_cast<int32_t>(0xFF000000u);
};

struct QueuedOrder {
    enum Kind : uint8_t { IMMEDIATE = 0, POINT = 1, TARGET = 2, BUILD = 3 };
    Kind kind = IMMEDIATE;
    int32_t orderId = 0;
    float x = 0.0f;
    float y = 0.0f;
    uint32_t targetWidget = 0u;
};

struct AbilityOverride {
    float range = 0.0f;
    float area = 0.0f;
    float cool = 0.0f;
    float maxCool = 0.0f;
    float dataA = 0.0f, dataB = 0.0f, dataC = 0.0f, dataD = 0.0f, dataE = 0.0f;
    int32_t targs = 0;
    int32_t cost = 0;
    int32_t reqLevel = 1;
    int32_t unitId = 0;
    int32_t buildOrderId = 0;
    std::string hotkey;
};

struct UnitExtRecord {
    float collisionSize = 32.0f;
    float selectScale = 1.0f;
    bool hitIgnore = false;
    bool preselectVisible = true;
    std::string name;
    std::string properName;
    std::string description;
    std::string portrait;
    std::string moveType;
    std::string missileModel;
    float missileArc = 0.0f;
    float missileSpeed = 900.0f;
    bool missileHoming = false;
    std::deque<QueuedOrder> orders;
    std::unordered_map<int32_t, AbilityOverride> abilities;
};

class GameObjectStore {
public:
    void Reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_doodads.clear();
        m_effects.clear();
        m_items.clear();
        m_textTags.clear();
        m_units.clear();
        m_nextDoodad = 1;
        m_textTagFont = "Fonts\\FRIZQT__.TTF";
        m_lastSelectedItem = 0u;
        m_playerLastSelectedItem.clear();
    }

    // ---- Doodads ----
    int32_t CreateDoodad(int32_t typeId, int32_t variation, float x, float y, float z, float face, float scale) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const int32_t id = m_nextDoodad++;
        DoodadRecord r{};
        r.handle = id;
        r.typeId = typeId;
        r.variation = variation;
        r.x = x; r.y = y; r.z = z;
        r.face = face;
        r.scale = (std::isfinite(scale) && scale > 0.0f) ? scale : 1.0f;
        m_doodads[id] = std::move(r);
        return id;
    }

    bool RemoveDoodad(int32_t handle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_doodads.erase(handle) > 0u;
    }

    template <typename Fn>
    bool MutateDoodad(int32_t handle, Fn&& fn) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_doodads.find(handle);
        if (it == m_doodads.end()) return false;
        fn(it->second);
        return true;
    }

    template <typename R, typename Fn>
    R ReadDoodad(int32_t handle, R fallback, Fn&& fn) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_doodads.find(handle);
        return (it != m_doodads.end()) ? fn(it->second) : fallback;
    }

    // ---- Effects ----
    template <typename Fn>
    void MutateEffect(uint32_t handle, Fn&& fn) {
        if (!handle) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        fn(m_effects[handle]);
    }

    template <typename R, typename Fn>
    R ReadEffect(uint32_t handle, R fallback, Fn&& fn) const {
        if (!handle) return fallback;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_effects.find(handle);
        return (it != m_effects.end()) ? fn(it->second) : fallback;
    }

    // ---- Items ----
    template <typename Fn>
    void MutateItem(uint32_t handle, Fn&& fn) {
        if (!handle) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        fn(m_items[handle]);
    }

    template <typename R, typename Fn>
    R ReadItem(uint32_t handle, R fallback, Fn&& fn) const {
        if (!handle) return fallback;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_items.find(handle);
        return (it != m_items.end()) ? fn(it->second) : fallback;
    }

    // ---- TextTags ----
    void SetTextTagFont(const char* font) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_textTagFont = font ? font : "";
    }
    std::string GetTextTagFont() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_textTagFont;
    }

    template <typename Fn>
    void MutateTextTag(uint32_t handle, Fn&& fn) {
        if (!handle) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        fn(m_textTags[handle]);
    }

    template <typename R, typename Fn>
    R ReadTextTag(uint32_t handle, R fallback, Fn&& fn) const {
        if (!handle) return fallback;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_textTags.find(handle);
        return (it != m_textTags.end()) ? fn(it->second) : fallback;
    }

    // ---- Units & Order Queues & Ability Overrides ----
    template <typename Fn>
    void MutateUnit(uint32_t handle, Fn&& fn) {
        if (!handle) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        fn(m_units[handle]);
    }

    template <typename R, typename Fn>
    R ReadUnit(uint32_t handle, R fallback, Fn&& fn) const {
        if (!handle) return fallback;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_units.find(handle);
        return (it != m_units.end()) ? fn(it->second) : fallback;
    }

    void PushUnitOrder(uint32_t unit, const QueuedOrder& ord) {
        if (!unit) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto& q = m_units[unit].orders;
        if (q.size() < 256u) q.push_back(ord);
    }

    int32_t GetUnitOrderCount(uint32_t unit) const {
        if (!unit) return 0;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_units.find(unit);
        return (it != m_units.end()) ? static_cast<int32_t>(it->second.orders.size()) : 0;
    }

    void ClearUnitOrders(uint32_t unit) {
        if (!unit) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_units.find(unit);
        if (it != m_units.end()) it->second.orders.clear();
    }

    void ReverseUnitOrders(uint32_t unit) {
        if (!unit) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_units.find(unit);
        if (it != m_units.end()) std::reverse(it->second.orders.begin(), it->second.orders.end());
    }

    bool PopUnitOrder(uint32_t unit, QueuedOrder& out) {
        if (!unit) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_units.find(unit);
        if (it == m_units.end() || it->second.orders.empty()) return false;
        out = it->second.orders.front();
        it->second.orders.pop_front();
        return true;
    }

    uint32_t GetLastSelectedItem() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_lastSelectedItem;
    }

    uint32_t GetPlayerLastSelectedItem(uint32_t player) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_playerLastSelectedItem.find(player);
        return (it != m_playerLastSelectedItem.end()) ? it->second : m_lastSelectedItem;
    }

private:
    mutable std::mutex m_mutex;
    int32_t m_nextDoodad = 1;
    std::string m_textTagFont = "Fonts\\FRIZQT__.TTF";
    uint32_t m_lastSelectedItem = 0u;
    std::unordered_map<uint32_t, uint32_t> m_playerLastSelectedItem;
    std::unordered_map<int32_t, DoodadRecord> m_doodads;
    std::unordered_map<uint32_t, EffectRecord> m_effects;
    std::unordered_map<uint32_t, ItemRecord> m_items;
    std::unordered_map<uint32_t, TextTagRecord> m_textTags;
    std::unordered_map<uint32_t, UnitExtRecord> m_units;
};

} // namespace opendz_objects

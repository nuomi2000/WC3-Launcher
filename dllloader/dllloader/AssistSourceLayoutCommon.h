#pragma once
#include "AssistGameMemory.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace WfeSource::LayoutCommon {
template <class T, size_t N>
struct SmallVec {
    std::array<T, N> items{}; size_t len = 0;
    bool empty() const noexcept { return len == 0; }
    size_t size() const noexcept { return len; }
    void clear() noexcept { len = 0; }
    const T& front() const noexcept { return items[0]; }
    T* begin() noexcept { return items.data(); } T* end() noexcept { return items.data() + len; }
    const T* begin() const noexcept { return items.data(); } const T* end() const noexcept { return items.data() + len; }
    const T& operator[](size_t i) const noexcept { return items[i]; } T& operator[](size_t i) noexcept { return items[i]; }
    void push_back(const T& value) noexcept { if (len < N) items[len++] = value; }
    bool contains(const T& value) const noexcept { for (size_t i = 0; i < len; ++i) if (items[i] == value) return true; return false; }
    size_t count(const T& value) const noexcept { return contains(value) ? 1u : 0u; }
    bool insert(const T& value) noexcept { if (contains(value) || len >= N) return false; items[len++] = value; return true; }
};
struct Anchor {
    bool present = false, absolute = false;
    uintptr_t relative = 0, vtable = 0;
    uint32_t point = 0;
    float x = 0, y = 0;
    bool operator==(const Anchor& o) const noexcept {
        return present == o.present && absolute == o.absolute && relative == o.relative &&
            vtable == o.vtable && point == o.point && x == o.x && y == o.y;
    }
};
using Anchors = std::array<Anchor, 9>;

inline bool ReadPoints(const GameImage& image, uintptr_t body, Anchors& out) noexcept {
    namespace M = Memory; uint32_t probe = 0; out = {};
    if (!M::FastRead(M::Add(body, 0x5C), probe) || M::FastValue<uint32_t>(body + 4) != 9) return false;
    for (size_t i = 0; i < out.size(); ++i) {
        const auto addr = M::FastValue<uintptr_t>(body + 8 + i * 4); if (!addr) continue;
        auto& a = out[i]; a.present = true; const auto type = M::FastValue<uintptr_t>(addr);
        if (type == image.Address(0x95D45C)) {
            a.absolute = true;
            if (!M::FastRead(addr + 4, a.x) || !M::FastRead(addr + 8, a.y)) return false;
        } else if (type == image.Address(0x95D470)) {
            if (!M::FastRead(addr + 4, a.relative) || !M::FastRead(addr + 8, a.point) || a.point > 8 ||
                !M::FastRead(addr + 0xC, a.x) || !M::FastRead(addr + 0x10, a.y) ||
                !M::FastRead(M::Add(a.relative, 0x5C), probe) || !(a.vtable = M::FastValue<uintptr_t>(a.relative))) return false;
        } else return false;
        if (!std::isfinite(a.x) || !std::isfinite(a.y)) return false;
    }
    return true;
}
inline bool ReferencesValid(const Anchors& values) noexcept {
    uint32_t probe = 0;
    for (const auto& a : values)
        if (a.present && !a.absolute && (!Memory::FastRead(Memory::Add(a.relative, 0x5C), probe) || Memory::FastValue<uintptr_t>(a.relative) != a.vtable)) return false;
    return true;
}
inline bool ReferencesContain(const Anchors& values, uintptr_t body) noexcept {
    for (const auto& a : values) if (a.present && !a.absolute && a.relative == body) return true; return false;
}
inline bool ValidListNode(uintptr_t node, uintptr_t sentinel) noexcept { return node >= 0x10000u && (node & 3u) == 0u && node != sentinel; }
template <class C, class T> inline bool Contains(const C& c, const T& v) { return std::find(c.begin(), c.end(), v) != c.end(); }
template <class Map, class Pred>
inline bool EraseMatching(Map& map, Pred&& pred) {
    bool erased = false;
    for (auto it = map.begin(); it != map.end();) if (pred(*it)) { it = map.erase(it); erased = true; } else ++it;
    return erased;
}
template <class List, void (*Reader)(uintptr_t, List&)>
struct UiListCache {
    uintptr_t cachedUi = 0; uint64_t cachedSerial = uint64_t(-1); List cached{};
    const List& Get(uintptr_t ui, bool canCache, uint64_t serial) {
        if (canCache && cachedUi == ui && cachedSerial == serial) return cached;
        Reader(ui, cached); cachedUi = ui; cachedSerial = canCache ? serial : uint64_t(-1); return cached;
    }
};
}

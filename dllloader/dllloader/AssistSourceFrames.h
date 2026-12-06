#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace WfeSourceFrames {
// A generation distinguishes an owned frame from a later allocation at the
// same address. Handles become invalid as soon as the game destroys the frame.
struct Text { uintptr_t address = 0; uint64_t generation = 0; };
struct Style {
    float size = 0.012f; uint32_t color = 0xFFFFFFFF, shadow = 0xFF000000;
    float shadowX = 0.0003f, shadowY = -0.0003f;
};
const char* Initialize();
Text Create(uintptr_t parent, const Style& style, uint32_t layer = 4, uint32_t priority = 5000);
bool Alive(Text text), SetText(Text text, std::string_view value), SetStyle(Text text, const Style& style);
bool Show(Text text, bool visible), ClearPoints(Text text);
bool Point(Text text, uint32_t point, uintptr_t relative, uint32_t relativePoint, float x, float y);
bool AbsolutePoint(Text text, uint32_t point, float x, float y);
void Destroy(Text& text), Clear();
template <class CurrentFn>
inline bool EnsureAnchored(Text& text, uintptr_t parent, const Style& style, uint32_t layer, uint32_t priority,
    uint32_t pt, uintptr_t relative, uint32_t relPt, float x, float y, CurrentFn&& current) {
    if (Alive(text)) return true;
    auto created = Create(parent, style, layer, priority);
    if (!current()) { Destroy(created); return false; }
    text = created;
    const bool anchored = Point(text, pt, relative, relPt, x, y);
    if (!current()) return false;
    if (!anchored) Destroy(text);
    return anchored;
}
}

#pragma once
#include "AssistGameMemory.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace WfeSource::Objects {
inline uintptr_t Method(const GameImage& image, uintptr_t object, DWORD slot) {
    if (object < 0x10000u || !image.base || !image.size) return 0;
    const uintptr_t base = image.base;
    const size_t imgSize = image.size;
    const size_t need = static_cast<size_t>(slot) + sizeof(uintptr_t);
    __try {
        const auto vt = *reinterpret_cast<const uintptr_t*>(object);
        if (vt < base || vt - base >= imgSize || imgSize - (vt - base) < need) return 0;
        const auto m = *reinterpret_cast<const uintptr_t*>(vt + slot);
        if (m < base || m - base >= imgSize) return 0;
        (void)*reinterpret_cast<const volatile BYTE*>(m);
        return m;
    } __except (Memory::Exception(GetExceptionCode())) {
        return 0;
    }
}
inline uint32_t ClassId(const GameImage& image, uintptr_t object) {
    const auto m = Method(image, object, 0x1C);
    return m ? reinterpret_cast<uint32_t(__thiscall*)(uintptr_t)>(m)(object) : 0;
}
inline int OwnerSlot(const GameImage& image, uintptr_t unit) {
    const auto m = Method(image, unit, 0xEC);
    return m ? reinterpret_cast<int(__thiscall*)(uintptr_t)>(m)(unit) : -1;
}
inline float Timer(const GameImage& image, uintptr_t timer, DWORD slot = 0x18) {
    uint32_t probe = 0;
    if (!timer || !Memory::FastRead(Memory::Add(timer, 0x18), probe)) return 0;
    const auto m = Method(image, timer, slot);
    if (!m) return 0;
    float value = 0; reinterpret_cast<void(__thiscall*)(uintptr_t, float*)>(m)(timer, &value);
    return std::isfinite(value) && value > 0 && value <= 2147483000.0f ? value : 0;
}
inline std::string_view FormatDurationText(char (&value)[64], float seconds, bool minutes = false) noexcept {
    value[0] = '\0';
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 2147483000.0f) return {};
    int len = 0;
    if (seconds < 1.0f) len = std::snprintf(value, sizeof(value), "%.1f", seconds);
    else if (minutes && seconds >= 60) { const auto t = static_cast<uint32_t>(seconds); len = std::snprintf(value, sizeof(value), "%u:%02u", t / 60, t % 60); }
    else len = std::snprintf(value, sizeof(value), "%.0f", seconds);
    return len > 0 ? std::string_view(value, static_cast<size_t>((std::min)(len, static_cast<int>(sizeof(value) - 1)))) : std::string_view{};
}
inline std::string DurationText(float seconds, bool minutes = false) { char v[64]{}; return std::string(FormatDurationText(v, seconds, minutes)); }
}

#pragma once
#include "AssistSettings.h"
#include <array>

namespace WfeSourceBars {
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
void PublishSettings(WfeSettings&) noexcept;
using Palette=std::array<uint32_t,16>;
Palette DefaultPalette();
const char* Initialize(const WfeSettings& settings,const Palette& palette=DefaultPalette());
void Pulse();
void Leaving();
}

#pragma once
#include "AssistSettings.h"

namespace WfeSourceBuffs {
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
void PublishSettings(WfeSettings&) noexcept;
const char* Initialize(const WfeSettings& settings);
void Pulse();
void Leaving();
}

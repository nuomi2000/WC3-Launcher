#pragma once
#include "AssistSettings.h"
#include <cstdint>
namespace WfeSourceInterface {
// Read-only ownership check for the multiboard API shared with utilities.
bool OwnsMultiboardUpdate(uintptr_t imageBase);
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
const char* PrepareReload(const WfeSettings&);
void PublishSettings(WfeSettings&) noexcept;
const char* Initialize(const WfeSettings& settings);
bool Hidden();
bool Toggle();
void Entered();
void Leaving();
void Pulse();
}

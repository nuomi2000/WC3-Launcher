#pragma once
#include "AssistSettings.h"
#include "AssistGameMemory.h"

namespace WfeSourceGraphics {
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
const char* PrepareReload(const WfeSettings&,WfeSource::PatchReload&);
void PublishSettings(WfeSettings&) noexcept;
constexpr uint32_t RefreshProtocol=0x31474657; // WFG1 request and acknowledgment
const char* Initialize(const WfeSettings& settings);
void Pulse();
void Entered();
void Leaving();
// Accept a bounded, versioned WM_COPYDATA request; apply only during rendering.
bool Message(uint32_t message, intptr_t payload);
}

#pragma once
#include "AssistSettings.h"
namespace WfeSourceRanges {
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
const char* PrepareReload(const WfeSettings&);
void PublishSettings(WfeSettings&) noexcept;
const char* Initialize(const WfeSettings& settings);
void Entered();
void Leaving();
void Pulse();
// Observation never consumes native keys. Only a configured source command
// binding calls CaptureCommand, before dispatch, while preview is held.
void ObserveMessage(UINT message,WPARAM key,LPARAM flags);
unsigned CommandModifiers();
bool CaptureCommand(uintptr_t unit,uintptr_t button);
const char* LastError();
}

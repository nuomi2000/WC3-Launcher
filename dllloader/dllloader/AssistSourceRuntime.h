#pragma once
#include "AssistSourceTooltips.h"
#include "AssistSourceBars.h"

namespace WfeSourceRuntime {
// Whole backend startup is one Detours commit on the deferred game UI thread.
// No legacy engine, keyboard binding, worker thread or foreign window is started.
const char* Initialize(const WfeSettings& settings,
    const WfeSourceTooltips::Labels& labels=WfeSourceTooltips::DefaultLabels(),
    const WfeSourceBars::Palette& palette=WfeSourceBars::DefaultPalette());
bool Active();
// Owning-thread snapshot: active=4, in-map=8, HUD toggle=16, busy=32.
uint32_t Status();
bool BeginSettingsReload();
void EndSettingsReload();
const char* ReloadSettings(const WfeSettings&);
// Queue-stage matching only; execution belongs to the window callback.
bool ReservesMessage(HWND window,UINT message,WPARAM key,LPARAM flags);
}

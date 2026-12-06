#pragma once
#include <Windows.h>
#include <cstdint>
#include "FeatureSettings.h"
#include "GameWindowLayout.h"
namespace FullScreenSwitcher {
const char* Initialize(const FullScreenSettings& settings = {});
// Shared by the worker shortcut and source utilities. Never blocks a UI callback.
bool ToggleWindow(HWND window);
bool EnsureFullscreen(HWND window);
bool ReconcileDisplayChange(HWND window);
bool ApplyStartup(HWND window,const GameWindowLayout& layout);
// Call during startup even when the standalone shortcut is disabled.
bool Configure(const FullScreenSettings& settings);
bool Reload(const FullScreenSettings& settings);
// Encodes virtual key in low 16 bits and Ctrl/Alt/Shift mask in high 16 bits.
// The previous token allows a failed whole-source startup to restore ownership.
uint32_t ExchangeUtilityShortcut(uint32_t shortcut);
uint32_t UtilityShortcut();
// Signal only: never wait for a worker under the loader lock.
void RequestStop();
}

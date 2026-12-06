#pragma once
#include "AssistSettings.h"
#include "AssistSourceTooltips.h"

namespace WfeIntegration {
// Version/duplicate checks only; does not install hooks.
bool CanInitialize();
// Must run on the deferred game thread, outside DllMain / the loader lock.
const char* Initialize(const WfeSettings& settings);
// Read-only language import. No DLL/archive/profile is extracted or executed.
// Prefer the user's Mods/Localisation.ini, then the game-root fallback.
const char* LoadLabels(HMODULE resources, const std::wstring& gameDirectory,
    WfeSourceTooltips::Labels& labels);
}

#pragma once
#include "AssistSettings.h"
#include "AssistGameMemory.h"

namespace WfeSourcePatches {
// Built-in graphics and renderer patch controller.
// All methods run on the deferred game/UI thread, outside DllMain.
const char* Initialize(const WfeSettings& settings);
const char* PrepareReload(const WfeSettings&,WfeSource::PatchReload&);
void PublishSettings(WfeSettings&) noexcept;
void RefreshRenderer();
void ReleaseRenderer();
}

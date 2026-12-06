#pragma once
#include "AssistSettings.h"
#include "AssistGameMemory.h"
namespace WfeSourceCursor {
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
const char* PrepareReload(const WfeSettings&);
void PublishSettings(WfeSettings&) noexcept;
const char* Initialize(const WfeSettings& settings,const WfeSource::GameImage& image);
// Runs on the render owner before native drawing, in menus and maps alike.
void Pulse();
void Leaving();
void Retire(uintptr_t layout);
}

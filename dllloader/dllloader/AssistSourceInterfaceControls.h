#pragma once
#include "AssistSettings.h"
#include "AssistGameMemory.h"
namespace WfeSourceInterfaceControls {
inline bool enabled=true;
const char* Initialize(const WfeSettings& settings,const WfeSource::GameImage& image);
void Entered();
void Leaving();
}

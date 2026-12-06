#pragma once
#include "AssistSettings.h"
namespace WfeSharedCore {
bool Active();
bool Busy();
const char* Initialize(const WfeSettings&);
const char* Reload(const WfeSettings&);
}

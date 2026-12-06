#pragma once
#include "MapRevealSettings.h"
namespace MapReveal {
using CameraAdjustment = bool(*)(float delta);
const char* Initialize(const MapRevealSettings& settings, CameraAdjustment cameraAdjustment = nullptr);
const char* Reload(const MapRevealSettings& settings);
void RequestStop();
}

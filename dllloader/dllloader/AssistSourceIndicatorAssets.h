#pragma once
#include <Windows.h>
#include <string>
namespace WfeSourceIndicatorAssets {
inline constexpr const char* CircleTexture="WFETextures\\Indicators\\AoE_512.blp";
// Mount before allocating local range images. Retain the archive until process
// exit, including after a map leaves, because native texture release is deferred.
const char* Prepare(HMODULE resources,const std::wstring& gameDirectory);
bool Ready();
bool Clear();
}

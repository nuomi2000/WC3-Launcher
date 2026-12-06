#pragma once
#include <Windows.h>
#include <string>

namespace WfeSourceSpriteAssets {
inline constexpr const char* DurationModel="WFEModels\\DurationUI\\Model.mdx";
inline constexpr const char* CooldownModel="WFEModels\\CooldownUI\\Model.mdx";
// Prepare only before creating native sprites. The archive stays mounted while
// any native model can still refer to it. No destructor calls game APIs.
const char* Prepare(HMODULE resources,const std::wstring& gameDirectory);
bool Ready();
bool Clear();
}

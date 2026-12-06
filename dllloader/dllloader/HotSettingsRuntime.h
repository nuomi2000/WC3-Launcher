#pragma once
#include "ModuleConfig.h"
#include "GameWindowControls.h"
namespace HotSettingsRuntime {
void PreserveSwitches(ModuleConfig& candidate,const ModuleConfig& running);
struct Result {const char* error=nullptr;bool restartRequired=false;bool busy=false;};
Result Apply(const ModuleConfig& candidate,const ModuleConfig& running);
GameWindowControls::Settings WindowSettings(const ModuleConfig&);
}

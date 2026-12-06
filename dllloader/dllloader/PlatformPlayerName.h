#pragma once
#include "FeatureSettings.h"

namespace PlatformPlayerName {
// All registration and Lua table work runs on the game/message thread.
// nullptr means the JASS hook is installed. Lua may become available later.
const char* Initialize();
const char* RefreshLua();
bool Ready();
bool LuaReady();
// Configuration is fixed before hooks are installed; changing it requires restarting the game.
const char* Configure(bool playerName, bool localValues, const PlatformSimulationSettings& settings = {});
// Existing VM/Lua function wrappers consult this snapshot on each later call.
const char* Reload(const PlatformSimulationSettings& settings);
// Arms initialization on the owning game's next message. Safe from DllMain;
// no native/Lua hooks are installed until the callback runs outside loader lock.
const char* Schedule(bool playerName = true, bool localValues = false, const PlatformSimulationSettings& settings = {});
// Immediately runs one non-throttled initialization/Lua-refresh pass when already on the game thread outside loader lock.
void PollNow();
void RequestStop();
bool HasMessageHook();
}

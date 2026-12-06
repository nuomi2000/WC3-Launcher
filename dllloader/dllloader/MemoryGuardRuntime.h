#pragma once
#include <Windows.h>
#include "MemoryGuardSettings.h"

namespace StormBreakerRuntime {
inline bool ApplyEnvironment(const StormBreakerSettings& settings) {
    bool ok = true;
    for (const auto& entry : settings.Environment()) {
        if (!SetEnvironmentVariableA(entry.first.c_str(), entry.second.c_str())) ok = false;
    }
    return ok;
}
bool Reload(const StormBreakerSettings&);
// 1 applied/idle, 2 pending, 3 rejected/restored, 4 restart required.
unsigned Status();
}

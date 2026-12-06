#pragma once
#include <cstdint>
// One native CLayoutFrame destructor hook dispatches on the owning UI thread.
// Sharing its notification avoids attaching competing detours in one transaction.
namespace WfeSourceLayoutLifetime {
inline bool ready=false;
inline void(*destroyed)(uintptr_t)=nullptr;
inline void Notify(uintptr_t frame){if(destroyed)destroyed(frame);}
}

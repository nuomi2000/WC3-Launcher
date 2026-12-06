#pragma once
#include <Windows.h>
#include <atomic>

// Publish once before input helpers start. Invoke only from the game's input
// thread: the reservation callback inspects live game state without actions.
namespace GameShortcutReservation {
using Callback=bool(*)(HWND,UINT,WPARAM,LPARAM);
inline std::atomic<Callback> callback{nullptr};
inline bool Reserved(HWND window,UINT message,WPARAM key,LPARAM flags){
    const auto inspect=callback.load(std::memory_order_acquire);
    return inspect&&inspect(window,message,key,flags);
}
}

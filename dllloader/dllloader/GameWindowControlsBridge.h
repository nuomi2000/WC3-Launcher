#pragma once
#include <Windows.h>
#include <atomic>
#include <cstdint>

// The game thread owns this port. Foreign callers reject before reading the
// callback table; the atomic owner publishes its fully initialized contents.
namespace GameWindowControlsBridge {
struct Port {
    bool(*active)()=nullptr;
    bool(*mouseToggle)()=nullptr;
    bool(*pauseToggle)()=nullptr;
    bool(*pauseDisabled)()=nullptr;
    void(*reset)()=nullptr;
    void(*flushMouseMove)()=nullptr;
    void(*frameMouseMove)(uint8_t source)=nullptr;
    bool(*hasRecentFrame)()=nullptr;
};
struct UnitInfoHook {
    bool(*onKeyDown)(HWND window,UINT message,WPARAM key,LPARAM flags)=nullptr;
    void(*onFocusLoss)(HWND window,UINT message,WPARAM w)=nullptr;
};
struct SmartCastHook {
    bool(*onMessage)(HWND window,UINT& message,WPARAM& key,LPARAM& flags)=nullptr;
    void(*onPostMessage)(HWND window,UINT message)=nullptr;
    void(*onFocusLoss)(UINT message,WPARAM w)=nullptr;
    void(*onFrame)()=nullptr;
    void(*onTick)()=nullptr;
    void(*onBridgeAttached)()=nullptr;
    void(*onBridgeDetached)()=nullptr;
};
struct MapRevealHook {
    bool(*onKey)(HWND window,UINT message,WPARAM key,LPARAM flags)=nullptr;
    void(*onBridgeAttached)()=nullptr;
    void(*onBridgeDetached)()=nullptr;
};
struct PlatformPlayerNameHook {
    void(*onTick)()=nullptr;
    void(*onBridgeAttached)()=nullptr;
};
inline Port port{};
inline UnitInfoHook unitInfo{};
inline SmartCastHook smartCast{};
inline MapRevealHook mapReveal{};
inline PlatformPlayerNameHook platformPlayerName{};
inline std::atomic<DWORD> owner{0};
inline bool OwnedByCurrentThread(){return owner.load(std::memory_order_acquire)==GetCurrentThreadId();}
inline bool Active(){return OwnedByCurrentThread()&&port.active&&port.active();}
inline bool HasRecentFrame(){return Active()&&port.hasRecentFrame&&port.hasRecentFrame();}
inline bool ToggleMouse(){return Active()&&port.mouseToggle&&port.mouseToggle();}
inline bool TogglePause(){return Active()&&port.pauseToggle&&port.pauseToggle();}
inline bool PauseDisabled(){return Active()&&port.pauseDisabled&&port.pauseDisabled();}
inline void Reset(){if(Active()&&port.reset)port.reset();}
inline void FlushPendingMouseMove(){if(Active()&&port.flushMouseMove)port.flushMouseMove();}
inline void OnFrameBoundary(uint8_t source=1u){
    if(!OwnedByCurrentThread())return;
    if(port.active&&port.active()&&port.frameMouseMove)port.frameMouseMove(source);
    if(smartCast.onFrame)smartCast.onFrame();
}
}

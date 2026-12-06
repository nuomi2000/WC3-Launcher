#pragma once
#include "AssistSettings.h"
#include "AssistSourceWindow.h"
#include <functional>

// One game-thread monitor sample shared by cursor and interface consumers.
// Native table IDs are not display labels: manual values clamp to 0..3,
// monitor detection can return 1..5, and unsupported tables use their fallback.
namespace WfeSourceAspectRatio {
struct Host {
    HWND(*window)()=WfeSourceWindow::GameWindow;
    decltype(&MonitorFromWindow) monitor=MonitorFromWindow;
    decltype(&GetMonitorInfoW) info=GetMonitorInfoW;
    decltype(&GetTickCount) tick=GetTickCount;
};
using Gate=std::function<bool()>;
const char* Initialize();
uint32_t MonitorId(const RECT& monitor);
// No calls during initialization or for manual mode. Automatic samples use
// the whole monitor and coalesce the same HWND/API set for one second; a
// changed association is sampled immediately. Invalidated,
// reentrant or foreign-thread requests leave output and the cache unchanged.
bool Read(const WfeSettings& settings,int& output,Gate current,const Host& host=Host{});
}

#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"
#include <cstdint>

namespace WfeSourceCamera {
const char* Initialize(const WfeSettings& settings);
void Entered();
void Leaving();
void Pulse();
bool AdjustDistance(float delta);
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags);
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags);
bool OwnsMouse(unsigned code);
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM flags);
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings); const char* Stage();
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}

#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"
#include <cstdint>

namespace WfeSourceAutoCast {
const char* Initialize(const WfeSettings& settings);
void Entered();
void Leaving();
void Pulse();
void GameTick();
bool OwnsMouse(unsigned code);
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags);
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags);
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM flags);
void ObserveMessage(HWND window, UINT message, WPARAM key, LPARAM flags);
bool Cast(uintptr_t command, bool toggle, bool quick, unsigned allowedModifiers = 0, bool self = false);
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings);
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}

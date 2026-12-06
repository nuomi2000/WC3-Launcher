#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"

namespace WfeSourceUtilities {
const char* Initialize(const WfeSettings& settings);
void Entered();
void Leaving();
void Pulse();
bool OwnsMouse(unsigned code);
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM flags);
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags);
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags);
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings);
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}

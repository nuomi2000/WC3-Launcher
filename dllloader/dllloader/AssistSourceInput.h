#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"
#include <cstdint>

namespace WfeSourceInput {
const char* Initialize(const WfeSettings& settings);
void Entered();
void Leaving();
void Pulse();
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags);
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags);
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM flags);
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings);
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}

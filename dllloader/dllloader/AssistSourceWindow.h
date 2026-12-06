#pragma once
#include <cstdint>
#include "AssistSettings.h"

namespace WfeSourceWindow {
// Owning-thread settings transaction. Publication only swaps prepared data.
bool CanReload();
void PublishSettings(WfeSettings&) noexcept;
// Called on the game's UI thread after loader-lock initialization has finished.
struct Callbacks {
    void (*entered)() = nullptr, (*leaving)() = nullptr, (*pulse)() = nullptr;
    bool (*message)(HWND, UINT, WPARAM, LPARAM) = nullptr; void (*gameTick)() = nullptr;
};
const char* Initialize(const WfeSettings& settings, const Callbacks& callbacks = {});
bool InGame(), Chatting(), CanInteract(), CanManageWindow();
uintptr_t GameUi(); HWND GameWindow();
// Session-only utility toggles. Map exit restores the saved options.
bool ToggleMouseLock(), ToggleAutoPause();
// Synchronous owner-window dispatch through the validated native trampoline.
// Synthetic input bypasses source hotkeys/chat observation and never uses SendInput.
LRESULT ForwardMessage(HWND window, UINT message, WPARAM w, LPARAM l);
}

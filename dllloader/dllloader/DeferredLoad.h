#pragma once
// Defers external module loading to a safe point on the game's main thread: the first message the
// thread retrieves with GetMessage/PeekMessage after DllMain returns (thread-local WH_GETMESSAGE
// hook). There the loader lock is not held (LoadLibrary and waiting are allowed) and third-party
// DllMain code runs on the same thread that uses Storm/Game, so it cannot race the game.
// Header-only so native tests can include it directly.
#include <Windows.h>

namespace DeferredLoad {
using Callback = void (*)();

namespace detail {
inline Callback g_callback = nullptr;
inline HHOOK g_hook = nullptr;
inline DWORD g_owner = 0;
inline volatile LONG g_armed = 0;
inline volatile LONG g_fired = 0;

inline LRESULT CALLBACK GetMessageHook(int code, WPARAM wParam, LPARAM lParam) {
    const LRESULT next = CallNextHookEx(nullptr, code, wParam, lParam);
    if (code >= 0 && GetCurrentThreadId() == g_owner && InterlockedCompareExchange(&g_fired, 1, 0) == 0) {
        // Unhook first: modules loaded by the callback may pump messages themselves.
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
        if (g_callback) g_callback();
    }
    return next;
}
} // namespace detail

// Arms a one-shot callback on the calling thread's next retrieved message and posts a WM_NULL so it
// fires promptly. Does not load libraries, so it is safe inside DllMain. Returns false on failure;
// the caller must then fall back to another timing.
inline bool Arm(Callback callback) {
    if (InterlockedCompareExchange(&detail::g_armed, 1, 0) != 0) return false; // single use per process
    detail::g_callback = callback;
    detail::g_owner = GetCurrentThreadId();
    detail::g_hook = SetWindowsHookExW(WH_GETMESSAGE, &detail::GetMessageHook, nullptr, detail::g_owner);
    if (!detail::g_hook) return false;
    PostThreadMessageW(detail::g_owner, WM_NULL, 0, 0);
    return true;
}

inline bool Fired() { return detail::g_fired != 0; }
inline DWORD OwnerThread() { return detail::g_owner; }
} // namespace DeferredLoad


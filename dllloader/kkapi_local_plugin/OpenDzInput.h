#pragma once
// ============================================================================
// OpenDzInput.h — Pure Open-Source C++17 Hardware Mouse / Key / Wheel / Window
// Event Dispatcher with KkapiMouseThrottle 8ms QPC Coalescing
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include "KkapiMouseThrottle.h"

namespace opendz_input {

// DzAPI mouse button codes (BlizzardAPI.j: 1=Left, 2=Right, 3=Middle)
enum MouseButton : int32_t {
    MOUSE_LEFT   = 1,
    MOUSE_RIGHT  = 2,
    MOUSE_MIDDLE = 3,
};

// DzAPI status codes (BlizzardAPI.j: 0=Up/Release, 1=Down/Press)
enum InputStatus : int32_t {
    STATUS_UP   = 0,
    STATUS_DOWN = 1,
};

struct CallbackTarget {
    uint32_t triggerHandle = 0u;
    std::string funcName;
    uint32_t codeHandle = 0u;
    bool sync = false;
};

struct MouseListener {
    int32_t btn = 0;
    int32_t status = 0;
    CallbackTarget target;
};

struct KeyListener {
    int32_t key = 0;
    int32_t status = 0;
    CallbackTarget target;
};

struct EventContext {
    int32_t triggerKey = 0;
    int32_t wheelDelta = 0;
    uint32_t triggerPlayer = 0u;
};

class InputEngine {
public:
    using TargetExecutor = std::function<void(const CallbackTarget&)>;

    static constexpr uint32_t kCatMouse  = 1u << 0;
    static constexpr uint32_t kCatKey    = 1u << 1;
    static constexpr uint32_t kCatWheel  = 1u << 2;
    static constexpr uint32_t kCatMove   = 1u << 3;
    static constexpr uint32_t kCatResize = 1u << 4;

    void RegisterMouseEvent(uint32_t trig, int32_t btn, int32_t status, bool sync, const char* funcName, uint32_t code) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mouseListeners.push_back({ btn, status, { trig, funcName ? funcName : "", code, sync } });
        m_listenerCount.fetch_add(1u, std::memory_order_release);
        m_categoryMask.fetch_or(kCatMouse, std::memory_order_release);
    }

    void RegisterKeyEvent(uint32_t trig, int32_t key, int32_t status, bool sync, const char* funcName, uint32_t code) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_keyListeners.push_back({ key, status, { trig, funcName ? funcName : "", code, sync } });
        m_listenerCount.fetch_add(1u, std::memory_order_release);
        m_categoryMask.fetch_or(kCatKey, std::memory_order_release);
    }

    void RegisterWheelEvent(uint32_t trig, bool sync, const char* funcName, uint32_t code) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_wheelListeners.push_back({ trig, funcName ? funcName : "", code, sync });
        m_listenerCount.fetch_add(1u, std::memory_order_release);
        m_categoryMask.fetch_or(kCatWheel, std::memory_order_release);
    }

    void RegisterMouseMoveEvent(uint32_t trig, bool sync, const char* funcName, uint32_t code) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_moveListeners.push_back({ trig, funcName ? funcName : "", code, sync });
        m_listenerCount.fetch_add(1u, std::memory_order_release);
        m_categoryMask.fetch_or(kCatMove, std::memory_order_release);
    }

    void RegisterResizeEvent(uint32_t trig, bool sync, const char* funcName, uint32_t code) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_resizeListeners.push_back({ trig, funcName ? funcName : "", code, sync });
        m_listenerCount.fetch_add(1u, std::memory_order_release);
        m_categoryMask.fetch_or(kCatResize, std::memory_order_release);
    }

    bool HasAnyListeners() const noexcept {
        return m_listenerCount.load(std::memory_order_acquire) != 0u;
    }

    bool HasListenerForMessage(UINT msg) const noexcept {
        const uint32_t mask = m_categoryMask.load(std::memory_order_acquire);
        if (mask == 0u) return false;
        switch (msg) {
        case WM_MOUSEMOVE:
            return (mask & kCatMove) != 0u;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP:
            return (mask & kCatMouse) != 0u;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
        case WM_KEYUP: case WM_SYSKEYUP:
            return (mask & kCatKey) != 0u;
        case WM_MOUSEWHEEL:
            return (mask & kCatWheel) != 0u;
        case WM_SIZE:
            return (mask & kCatResize) != 0u;
        default:
            return false;
        }
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mouseListeners.clear();
        m_keyListeners.clear();
        m_wheelListeners.clear();
        m_moveListeners.clear();
        m_resizeListeners.clear();
        m_listenerCount.store(0u, std::memory_order_release);
        m_categoryMask.store(0u, std::memory_order_release);
        m_eventStack.clear();
        m_mouseTerrainX = 0.0f;
        m_mouseTerrainY = 0.0f;
        m_mouseTerrainZ = 0.0f;
    }

    void SetWindow(HWND hwnd) noexcept {
        m_hwnd.store(hwnd, std::memory_order_release);
    }

    HWND GetWindow() const noexcept {
        return m_hwnd.load(std::memory_order_acquire);
    }

    void UpdateMousePosition(int32_t clientX, int32_t clientY, int32_t screenX, int32_t screenY) noexcept {
        m_mouseRelX.store(clientX, std::memory_order_relaxed);
        m_mouseRelY.store(clientY, std::memory_order_relaxed);
        m_mouseAbsX.store(screenX, std::memory_order_relaxed);
        m_mouseAbsY.store(screenY, std::memory_order_relaxed);
    }

    int32_t GetMouseX() const noexcept {
        POINT pt{};
        if (GetCursorPos(&pt)) return pt.x;
        return m_mouseAbsX.load(std::memory_order_relaxed);
    }

    int32_t GetMouseY() const noexcept {
        POINT pt{};
        if (GetCursorPos(&pt)) return pt.y;
        return m_mouseAbsY.load(std::memory_order_relaxed);
    }

    int32_t GetMouseXRelative() const noexcept {
        HWND hwnd = GetWindow();
        POINT pt{};
        if (hwnd && IsWindow(hwnd) && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
            return pt.x;
        }
        return m_mouseRelX.load(std::memory_order_relaxed);
    }

    int32_t GetMouseYRelative() const noexcept {
        HWND hwnd = GetWindow();
        POINT pt{};
        if (hwnd && IsWindow(hwnd) && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
            return pt.y;
        }
        return m_mouseRelY.load(std::memory_order_relaxed);
    }

    bool SetMousePos(int32_t x, int32_t y) noexcept {
        return SetCursorPos(x, y) != FALSE;
    }

    bool IsKeyDown(int32_t vk) const noexcept {
        if (vk <= 0 || vk > 255) return false;
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    bool IsWindowActive() const noexcept {
        HWND hwnd = GetWindow();
        if (!hwnd || !IsWindow(hwnd)) return false;
        HWND fg = GetForegroundWindow();
        return fg == hwnd || GetAncestor(hwnd, GA_ROOT) == fg;
    }

    int32_t GetWindowWidth() const noexcept {
        HWND hwnd = GetWindow();
        RECT rc{};
        return (hwnd && IsWindow(hwnd) && GetWindowRect(hwnd, &rc)) ? (rc.right - rc.left) : 0;
    }

    int32_t GetWindowHeight() const noexcept {
        HWND hwnd = GetWindow();
        RECT rc{};
        return (hwnd && IsWindow(hwnd) && GetWindowRect(hwnd, &rc)) ? (rc.bottom - rc.top) : 0;
    }

    int32_t GetWindowX() const noexcept {
        HWND hwnd = GetWindow();
        RECT rc{};
        return (hwnd && IsWindow(hwnd) && GetWindowRect(hwnd, &rc)) ? rc.left : 0;
    }

    int32_t GetWindowY() const noexcept {
        HWND hwnd = GetWindow();
        RECT rc{};
        return (hwnd && IsWindow(hwnd) && GetWindowRect(hwnd, &rc)) ? rc.top : 0;
    }

    int32_t GetClientWidth() const noexcept {
        HWND hwnd = GetWindow();
        RECT rc{};
        return (hwnd && IsWindow(hwnd) && GetClientRect(hwnd, &rc)) ? (rc.right - rc.left) : 0;
    }

    int32_t GetClientHeight() const noexcept {
        HWND hwnd = GetWindow();
        RECT rc{};
        return (hwnd && IsWindow(hwnd) && GetClientRect(hwnd, &rc)) ? (rc.bottom - rc.top) : 0;
    }

    bool ChangeWindowSize(int32_t width, int32_t height) noexcept {
        HWND hwnd = GetWindow();
        if (!hwnd || !IsWindow(hwnd) || width < 320 || height < 240 || width > 7680 || height > 4320) {
            return false;
        }
        RECT rc{ 0, 0, width, height };
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
        AdjustWindowRectEx(&rc, style, FALSE, exStyle);
        return SetWindowPos(
            hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    }

    void SetMouseTerrain(float x, float y, float z) noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mouseTerrainX = x;
        m_mouseTerrainY = y;
        m_mouseTerrainZ = z;
    }

    float GetMouseTerrainX() const noexcept { std::lock_guard<std::mutex> lock(m_mutex); return m_mouseTerrainX; }
    float GetMouseTerrainY() const noexcept { std::lock_guard<std::mutex> lock(m_mutex); return m_mouseTerrainY; }
    float GetMouseTerrainZ() const noexcept { std::lock_guard<std::mutex> lock(m_mutex); return m_mouseTerrainZ; }

    int32_t GetTriggerKey() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_eventStack.empty() ? 0 : m_eventStack.back().triggerKey;
    }

    int32_t GetWheelDelta() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_eventStack.empty() ? 0 : m_eventStack.back().wheelDelta;
    }

    uint32_t GetTriggerKeyPlayer() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_eventStack.empty() ? 0u : m_eventStack.back().triggerPlayer;
    }

    // Dispatches a Win32 window message to registered OpenDzAPI callbacks.
    void DispatchWindowMessage(
        HWND hwnd,
        UINT msg,
        WPARAM wParam,
        LPARAM lParam,
        uint32_t localPlayerHandle,
        const TargetExecutor& exec) {
        if (!exec) return;

        auto fireList = [&](const std::vector<CallbackTarget>& targets, const EventContext& ctx) {
            if (targets.empty()) return;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_eventStack.push_back(ctx);
            }
            struct PopGuard {
                InputEngine* self;
                ~PopGuard() noexcept {
                    std::lock_guard<std::mutex> lock(self->m_mutex);
                    if (!self->m_eventStack.empty()) self->m_eventStack.pop_back();
                }
            } guard{ this };
            for (const auto& t : targets) exec(t);
        };

        switch (msg) {
        case WM_MOUSEMOVE: {
            const int32_t cx = static_cast<int16_t>(LOWORD(lParam));
            const int32_t cy = static_cast<int16_t>(HIWORD(lParam));
            POINT sp{ cx, cy };
            if (hwnd && IsWindow(hwnd)) ClientToScreen(hwnd, &sp);
            UpdateMousePosition(cx, cy, sp.x, sp.y);
            std::vector<CallbackTarget> targets;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                targets = m_moveListeners;
            }
            fireList(targets, { 0, 0, localPlayerHandle });
            break;
        }
        case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: {
            int32_t btn = MOUSE_LEFT;
            int32_t st = STATUS_DOWN;
            if (msg == WM_LBUTTONUP) { btn = MOUSE_LEFT; st = STATUS_UP; }
            else if (msg == WM_RBUTTONDOWN) { btn = MOUSE_RIGHT; st = STATUS_DOWN; }
            else if (msg == WM_RBUTTONUP) { btn = MOUSE_RIGHT; st = STATUS_UP; }
            else if (msg == WM_MBUTTONDOWN) { btn = MOUSE_MIDDLE; st = STATUS_DOWN; }
            else if (msg == WM_MBUTTONUP) { btn = MOUSE_MIDDLE; st = STATUS_UP; }
            std::vector<CallbackTarget> targets;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                for (const auto& l : m_mouseListeners) {
                    if ((l.btn == 0 || l.btn == btn) && l.status == st) {
                        targets.push_back(l.target);
                    }
                }
            }
            fireList(targets, { btn, 0, localPlayerHandle });
            break;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
        case WM_KEYUP: case WM_SYSKEYUP: {
            const int32_t vk = static_cast<int32_t>(wParam & 0xFFu);
            const int32_t st = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) ? STATUS_DOWN : STATUS_UP;
            // Ignore auto-repeat keydown events to match DzAPI behavior
            if (st == STATUS_DOWN && (lParam & (1 << 30)) != 0) break;
            std::vector<CallbackTarget> targets;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                for (const auto& l : m_keyListeners) {
                    if ((l.key == 0 || l.key == vk) && l.status == st) {
                        targets.push_back(l.target);
                    }
                }
            }
            fireList(targets, { vk, 0, localPlayerHandle });
            break;
        }
        case WM_MOUSEWHEEL: {
            const int32_t delta = static_cast<int16_t>(HIWORD(wParam));
            std::vector<CallbackTarget> targets;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                targets = m_wheelListeners;
            }
            fireList(targets, { 0, delta, localPlayerHandle });
            break;
        }
        case WM_SIZE: {
            if (wParam == SIZE_MINIMIZED) break;
            std::vector<CallbackTarget> targets;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                targets = m_resizeListeners;
            }
            fireList(targets, { 0, 0, localPlayerHandle });
            break;
        }
        default:
            break;
        }
    }

private:
    mutable std::mutex m_mutex;
    std::atomic<HWND> m_hwnd{ nullptr };
    std::atomic<int32_t> m_mouseAbsX{ 0 };
    std::atomic<int32_t> m_mouseAbsY{ 0 };
    std::atomic<int32_t> m_mouseRelX{ 0 };
    std::atomic<int32_t> m_mouseRelY{ 0 };
    std::atomic<uint32_t> m_listenerCount{ 0u };
    std::atomic<uint32_t> m_categoryMask{ 0u };
    float m_mouseTerrainX = 0.0f;
    float m_mouseTerrainY = 0.0f;
    float m_mouseTerrainZ = 0.0f;
    std::vector<MouseListener> m_mouseListeners;
    std::vector<KeyListener> m_keyListeners;
    std::vector<CallbackTarget> m_wheelListeners;
    std::vector<CallbackTarget> m_moveListeners;
    std::vector<CallbackTarget> m_resizeListeners;
    std::vector<EventContext> m_eventStack;
};

} // namespace opendz_input

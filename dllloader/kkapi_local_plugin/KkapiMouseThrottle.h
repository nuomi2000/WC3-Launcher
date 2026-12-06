#pragma once

#include <windows.h>
#include <atomic>
#include <stdint.h>

namespace kkapi_mouse_throttle {

// Cap WM_MOUSEMOVE forwarding into the inner OpenDzAPI WndProc at 125 Hz (8 ms)
// using a QPC microsecond clock while forwarding skipped moves directly to the
// previous WndProc so Game.dll and outer subclasses receive each move once.
// Within the 8 ms window, buffer the latest pending move with a one-shot trailing-edge
// flush timer (~10 ms) and flush before mouse button / keyboard / focus / leave messages
// by invoking the inner input dispatcher directly without duplicating to Game.dll.
static constexpr ULONGLONG kMouseMoveThrottleIntervalMs = 8ull;
static constexpr uint64_t kMouseMoveThrottleIntervalUs = kMouseMoveThrottleIntervalMs * 1000ull;
static constexpr UINT_PTR kMouseMoveFlushTimerId = 0x5A4B4D31u;
static constexpr UINT kMouseMoveFlushTimerDelayMs = 10u;

using GetWndProcFn = WNDPROC (*)(HWND) noexcept;
using SetWndProcFn = WNDPROC (*)(HWND, WNDPROC) noexcept;
using CallWndProcFn = LRESULT (*)(WNDPROC, HWND, UINT, WPARAM, LPARAM) noexcept;
using DefWndProcFn = LRESULT (*)(HWND, UINT, WPARAM, LPARAM) noexcept;
using IsWindowFn = BOOL (*)(HWND) noexcept;
using GetWindowTidFn = DWORD (*)(HWND, LPDWORD) noexcept;
using SetTimerFn = UINT_PTR (*)(HWND, UINT_PTR, UINT, TIMERPROC) noexcept;
using KillTimerFn = BOOL (*)(HWND, UINT_PTR) noexcept;
using DispatchEmbeddedOnlyFn = void (*)(UINT, WPARAM, LPARAM) noexcept;

inline uint64_t QueryMonotonicUs() noexcept {
    static std::atomic<int64_t> s_freq{ 0 };
    int64_t freqVal = s_freq.load(std::memory_order_acquire);
    if (freqVal == 0) {
        LARGE_INTEGER f{};
        if (::QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
            freqVal = f.QuadPart;
        } else {
            freqVal = -1;
        }
        s_freq.store(freqVal, std::memory_order_release);
    }
    if (freqVal <= 0) {
        return static_cast<uint64_t>(::GetTickCount64()) * 1000ull;
    }
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    const uint64_t ticks = static_cast<uint64_t>(now.QuadPart);
    const uint64_t freq = static_cast<uint64_t>(freqVal);
    const uint64_t sec = ticks / freq;
    const uint64_t rem = ticks % freq;
    return sec * 1000000ull + (rem * 1000000ull) / freq;
}

inline WNDPROC DefaultGetWndProcW(HWND hwnd) noexcept { return reinterpret_cast<WNDPROC>(::GetWindowLongPtrW(hwnd, GWLP_WNDPROC)); }
inline WNDPROC DefaultSetWndProcW(HWND hwnd, WNDPROC proc) noexcept { return reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc))); }
inline LRESULT DefaultCallWndProcW(WNDPROC prev, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) noexcept { return ::CallWindowProcW(prev, hwnd, msg, wp, lp); }
inline LRESULT DefaultDefWndProcW(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) noexcept { return ::DefWindowProcW(hwnd, msg, wp, lp); }
inline BOOL DefaultIsWindow(HWND hwnd) noexcept { return ::IsWindow(hwnd); }
inline DWORD DefaultGetWindowTid(HWND hwnd, LPDWORD pid) noexcept { return ::GetWindowThreadProcessId(hwnd, pid); }
inline UINT_PTR DefaultSetTimer(HWND hwnd, UINT_PTR id, UINT delayMs, TIMERPROC proc) noexcept { return ::SetTimer(hwnd, id, delayMs, proc); }
inline BOOL DefaultKillTimer(HWND hwnd, UINT_PTR id) noexcept { return ::KillTimer(hwnd, id); }

enum class MouseMoveDecision : uint8_t {
    ForwardNow = 0,
    BufferPending = 1,
    DropDuplicate = 2,
};

struct MouseThrottleState {
    std::atomic<HWND> hwnd{ nullptr };
    std::atomic<WNDPROC> embeddedProc{ nullptr };
    std::atomic<WNDPROC> prevProc{ nullptr };

    // Accessed on the window's UI thread only.
    bool hasLastMouseMove = false;
    WPARAM lastMouseWParam = 0;
    LPARAM lastMouseLParam = 0;
    uint64_t lastEmbeddedDispatchUs = 0;

    bool hasPendingMove = false;
    WPARAM pendingWParam = 0;
    LPARAM pendingLParam = 0;
    bool flushTimerArmed = false;
    bool flushingPending = false;

    bool HasPendingMove() const noexcept { return hasPendingMove; }

    void ClearPendingMove() noexcept {
        hasPendingMove = false;
        pendingWParam = 0;
        pendingLParam = 0;
    }

    void RecordDispatchedMove(WPARAM wParam, LPARAM lParam, uint64_t nowUs) noexcept {
        hasLastMouseMove = true;
        lastMouseWParam = wParam;
        lastMouseLParam = lParam;
        if (nowUs != 0ull) lastEmbeddedDispatchUs = nowUs;
    }

    void ResetMouseTracking() noexcept {
        hasLastMouseMove = false;
        lastMouseWParam = 0;
        lastMouseLParam = 0;
        lastEmbeddedDispatchUs = 0;
        ClearPendingMove();
    }

    void CancelFlushTimer(HWND targetHwnd, KillTimerFn killTimerFn = &DefaultKillTimer) noexcept {
        if (!flushTimerArmed) return;
        flushTimerArmed = false;
        if (targetHwnd && killTimerFn) killTimerFn(targetHwnd, kMouseMoveFlushTimerId);
    }

    bool ArmFlushTimer(HWND targetHwnd, SetTimerFn setTimerFn = &DefaultSetTimer) noexcept {
        if (flushTimerArmed) return true;
        if (!targetHwnd || !setTimerFn) return false;
        if (setTimerFn(targetHwnd, kMouseMoveFlushTimerId, kMouseMoveFlushTimerDelayMs, nullptr) == 0) return false;
        flushTimerArmed = true;
        return true;
    }

    void Reset() noexcept {
        hwnd.store(nullptr, std::memory_order_release);
        embeddedProc.store(nullptr, std::memory_order_release);
        prevProc.store(nullptr, std::memory_order_release);
        flushTimerArmed = false;
        flushingPending = false;
        ResetMouseTracking();
    }

    bool Attach(HWND targetHwnd, WNDPROC embedded, WNDPROC prev, WNDPROC selfProc) noexcept {
        if (!targetHwnd || !embedded || !prev || !selfProc) return false;
        if (embedded == prev || embedded == selfProc || prev == selfProc) return false;
        hwnd.store(targetHwnd, std::memory_order_release);
        embeddedProc.store(embedded, std::memory_order_release);
        prevProc.store(prev, std::memory_order_release);
        flushTimerArmed = false;
        flushingPending = false;
        ResetMouseTracking();
        return true;
    }

    bool IsAttachedTo(HWND targetHwnd) const noexcept {
        return targetHwnd != nullptr &&
               hwnd.load(std::memory_order_acquire) == targetHwnd &&
               embeddedProc.load(std::memory_order_acquire) != nullptr &&
               prevProc.load(std::memory_order_acquire) != nullptr;
    }

    static bool ShouldResetMouseTrackingOnMessage(UINT msg) noexcept {
        static constexpr UINT kResetMsgs[] = {
            WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK,
            WM_RBUTTONDOWN, WM_RBUTTONUP, WM_RBUTTONDBLCLK,
            WM_MBUTTONDOWN, WM_MBUTTONUP, WM_MBUTTONDBLCLK,
            WM_XBUTTONDOWN, WM_XBUTTONUP, WM_XBUTTONDBLCLK,
            WM_MOUSEWHEEL,
#ifdef WM_MOUSEHWHEEL
            WM_MOUSEHWHEEL,
#else
            0x020Eu,
#endif
            WM_KILLFOCUS, WM_ACTIVATE, WM_ACTIVATEAPP,
            WM_CAPTURECHANGED, WM_CANCELMODE, WM_MOUSELEAVE,
        };
        for (UINT m : kResetMsgs) if (msg == m) return true;
        return false;
    }

    static bool ShouldFlushPendingMoveOnMessage(UINT msg) noexcept {
        if (ShouldResetMouseTrackingOnMessage(msg)) return true;
        static constexpr UINT kFlushMsgs[] = {
            WM_KEYDOWN, WM_KEYUP, WM_SYSKEYDOWN, WM_SYSKEYUP, WM_CHAR, WM_SYSCHAR, WM_SIZE,
        };
        for (UINT m : kFlushMsgs) if (msg == m) return true;
        return false;
    }

    MouseMoveDecision EvaluateMouseMove(WPARAM wParam, LPARAM lParam, uint64_t nowUs) noexcept {
        if (!hasLastMouseMove || wParam != lastMouseWParam) {
            RecordDispatchedMove(wParam, lParam, nowUs);
            lastEmbeddedDispatchUs = nowUs;
            ClearPendingMove();
            return MouseMoveDecision::ForwardNow;
        }
        if (lParam == lastMouseLParam && !hasPendingMove) return MouseMoveDecision::DropDuplicate;
        if (nowUs >= lastEmbeddedDispatchUs && (nowUs - lastEmbeddedDispatchUs) < kMouseMoveThrottleIntervalUs) {
            hasPendingMove = true;
            pendingWParam = wParam;
            pendingLParam = lParam;
            return MouseMoveDecision::BufferPending;
        }
        RecordDispatchedMove(wParam, lParam, nowUs);
        lastEmbeddedDispatchUs = nowUs;
        ClearPendingMove();
        return MouseMoveDecision::ForwardNow;
    }

    bool FlushPendingMove(
        HWND targetHwnd,
        uint64_t nowUs,
        DispatchEmbeddedOnlyFn dispatchEmbeddedOnlyFn,
        KillTimerFn killTimerFn = &DefaultKillTimer) noexcept {
        CancelFlushTimer(targetHwnd, killTimerFn);
        if (!hasPendingMove || flushingPending) return false;
        const WPARAM wp = pendingWParam;
        const LPARAM lp = pendingLParam;
        ClearPendingMove();
        if (!dispatchEmbeddedOnlyFn) return false;
        RecordDispatchedMove(wp, lp, nowUs);
        flushingPending = true;
        dispatchEmbeddedOnlyFn(WM_MOUSEMOVE, wp, lp);
        flushingPending = false;
        return true;
    }

    static LRESULT CallOrDef(
        WNDPROC proc, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
        CallWndProcFn callFn, DefWndProcFn defFn) noexcept {
        if (proc && callFn) return callFn(proc, hwnd, msg, wp, lp);
        return defFn ? defFn(hwnd, msg, wp, lp) : 0;
    }

    bool AttachAndSubclass(HWND targetHwnd, WNDPROC embedded, WNDPROC prev, WNDPROC selfProc, SetWndProcFn setFn) noexcept {
        if (!Attach(targetHwnd, embedded, prev, selfProc)) return false;
        if (setFn(targetHwnd, selfProc) == nullptr) {
            Reset();
            return false;
        }
        return true;
    }

    LRESULT Dispatch(
        HWND targetHwnd, UINT msg, WPARAM wParam, LPARAM lParam,
        WNDPROC selfProc, uintptr_t* embeddedOrigWndProcSlot, uint64_t nowUs,
        DispatchEmbeddedOnlyFn dispatchEmbeddedOnlyFn = nullptr,
        GetWndProcFn getWndProcFn = &DefaultGetWndProcW,
        SetWndProcFn setWndProcFn = &DefaultSetWndProcW,
        CallWndProcFn callWndProcFn = &DefaultCallWndProcW,
        DefWndProcFn defWndProcFn = &DefaultDefWndProcW,
        SetTimerFn setTimerFn = &DefaultSetTimer,
        KillTimerFn killTimerFn = &DefaultKillTimer) noexcept {
        const HWND trackedHwnd = hwnd.load(std::memory_order_acquire);
        const WNDPROC embedded = embeddedProc.load(std::memory_order_acquire);
        const WNDPROC prev = prevProc.load(std::memory_order_acquire);
        const WNDPROC safePrev = (prev != selfProc) ? prev : nullptr;

        if (targetHwnd != trackedHwnd || !embedded || embedded == selfProc) {
            return CallOrDef(safePrev, targetHwnd, msg, wParam, lParam, callWndProcFn, defWndProcFn);
        }

        if (msg == WM_NCDESTROY) {
            CancelFlushTimer(targetHwnd, killTimerFn);
            ClearPendingMove();
            if (getWndProcFn && setWndProcFn && safePrev && getWndProcFn(targetHwnd) == selfProc) {
                setWndProcFn(targetHwnd, safePrev);
            }
            const LRESULT res = CallOrDef(embedded, targetHwnd, msg, wParam, lParam, callWndProcFn, defWndProcFn);
            Reset();
            if (embeddedOrigWndProcSlot && *embeddedOrigWndProcSlot == reinterpret_cast<uintptr_t>(prev)) {
                *embeddedOrigWndProcSlot = 0u;
            }
            return res;
        }

        if (msg == WM_TIMER && wParam == kMouseMoveFlushTimerId) {
            FlushPendingMove(targetHwnd, nowUs, dispatchEmbeddedOnlyFn, killTimerFn);
            return 0;
        }

        if (msg == WM_MOUSEMOVE) {
            if (!dispatchEmbeddedOnlyFn) {
                CancelFlushTimer(targetHwnd, killTimerFn);
                ClearPendingMove();
                return callWndProcFn ? callWndProcFn(embedded, targetHwnd, msg, wParam, lParam) : 0;
            }
            const MouseMoveDecision decision = EvaluateMouseMove(wParam, lParam, nowUs);
            if (decision == MouseMoveDecision::ForwardNow) {
                CancelFlushTimer(targetHwnd, killTimerFn);
                return callWndProcFn ? callWndProcFn(embedded, targetHwnd, msg, wParam, lParam) : 0;
            }
            if (decision == MouseMoveDecision::BufferPending && !ArmFlushTimer(targetHwnd, setTimerFn)) {
                ClearPendingMove();
                RecordDispatchedMove(wParam, lParam, nowUs);
                lastEmbeddedDispatchUs = nowUs;
                return callWndProcFn ? callWndProcFn(embedded, targetHwnd, msg, wParam, lParam) : 0;
            }
            return CallOrDef(safePrev, targetHwnd, msg, wParam, lParam, callWndProcFn, defWndProcFn);
        }

        if (ShouldFlushPendingMoveOnMessage(msg)) FlushPendingMove(targetHwnd, nowUs, dispatchEmbeddedOnlyFn, killTimerFn);
        if (ShouldResetMouseTrackingOnMessage(msg)) ResetMouseTracking();
        return CallOrDef(embedded, targetHwnd, msg, wParam, lParam, callWndProcFn, defWndProcFn);
    }

    bool TryInstallOverEmbedded(
        HWND targetHwnd, WNDPROC expectedEmbedded, WNDPROC selfProc,
        uintptr_t* embeddedOrigWndProcSlot, void (*invokeEmbeddedInstall)() noexcept,
        GetWndProcFn getWndProcFn = &DefaultGetWndProcW,
        SetWndProcFn setWndProcFn = &DefaultSetWndProcW) noexcept {
        if (!targetHwnd || !expectedEmbedded || !selfProc || !embeddedOrigWndProcSlot ||
            !getWndProcFn || !setWndProcFn || expectedEmbedded == selfProc) {
            return false;
        }

        if (*embeddedOrigWndProcSlot == 0u) {
            const WNDPROC prevBefore = getWndProcFn(targetHwnd);
            if (!prevBefore || prevBefore == selfProc || prevBefore == expectedEmbedded || !invokeEmbeddedInstall) {
                return false;
            }
            invokeEmbeddedInstall();
            const WNDPROC afterInstall = getWndProcFn(targetHwnd);
            const WNDPROC slotPrev = reinterpret_cast<WNDPROC>(*embeddedOrigWndProcSlot);
            if (!afterInstall || afterInstall != expectedEmbedded || afterInstall == prevBefore ||
                afterInstall == selfProc || slotPrev != prevBefore) {
                return false;
            }
            return AttachAndSubclass(targetHwnd, afterInstall, prevBefore, selfProc, setWndProcFn);
        }

        if (IsAttachedTo(targetHwnd)) return true;
        const WNDPROC curProc = getWndProcFn(targetHwnd);
        const WNDPROC slotPrev = reinterpret_cast<WNDPROC>(*embeddedOrigWndProcSlot);
        if (curProc == expectedEmbedded && slotPrev && slotPrev != expectedEmbedded && slotPrev != selfProc) {
            return AttachAndSubclass(targetHwnd, expectedEmbedded, slotPrev, selfProc, setWndProcFn);
        }
        return false;
    }

    bool TryRestoreOnDetach(
        WNDPROC selfProc,
        uintptr_t* embeddedOrigWndProcSlot,
        GetWndProcFn getWndProcFn = &DefaultGetWndProcW,
        SetWndProcFn setWndProcFn = &DefaultSetWndProcW,
        IsWindowFn isWindowFn = &DefaultIsWindow,
        GetWindowTidFn getTidFn = &DefaultGetWindowTid,
        KillTimerFn killTimerFn = &DefaultKillTimer) noexcept {
        const HWND trackedHwnd = hwnd.load(std::memory_order_acquire);
        const WNDPROC prev = prevProc.load(std::memory_order_acquire);
        if (!trackedHwnd || !prev || prev == selfProc ||
            !getWndProcFn || !setWndProcFn || !isWindowFn || !getTidFn) {
            return false;
        }
        if (!isWindowFn(trackedHwnd)) {
            Reset();
            return false;
        }
        if (getTidFn(trackedHwnd, nullptr) != ::GetCurrentThreadId()) {
            return false;
        }
        CancelFlushTimer(trackedHwnd, killTimerFn);
        ClearPendingMove();
        if (getWndProcFn(trackedHwnd) != selfProc) {
            return false;
        }
        setWndProcFn(trackedHwnd, prev);
        Reset();
        if (embeddedOrigWndProcSlot &&
            *embeddedOrigWndProcSlot == reinterpret_cast<uintptr_t>(prev)) {
            *embeddedOrigWndProcSlot = 0u;
        }
        return true;
    }
};

} // namespace kkapi_mouse_throttle

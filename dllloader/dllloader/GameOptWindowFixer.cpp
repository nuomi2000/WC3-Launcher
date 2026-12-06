#include <Windows.h>
#include <atomic>
#include <cwchar>
#include "GameShortcutReservation.h"
#include "GameWindowRepair.h"
#include "GameOptCore.h"
#include "LoaderWinUtils.h"

namespace {
HANDLE stopEvent = nullptr;
std::atomic<HWND> repairWindow{nullptr};
std::atomic<DWORD> repairThread{0};
std::atomic<bool> pendingAutoFullscreen{false};
std::atomic_flag repairing = ATOMIC_FLAG_INIT;
GameWindowRepair::AsyncRepair pendingRepair{};

bool OwnWindow(HWND window) {
    return window && window == repairWindow.load(std::memory_order_acquire) &&
        LoaderWinUtils::IsCurrentProcessWindow(window, nullptr, true);
}

HWND ResolveInnerGameWindow(HWND window) {
    HWND inner = GetGameInstance() ? GetGameInstance()->GetGameWindow() : nullptr;
    return LoaderWinUtils::IsCurrentProcessWindow(inner, nullptr, true) ? inner : window;
}

void SyncInnerGameChild(HWND window) {
    HWND inner = ResolveInnerGameWindow(window);
    if (!inner || inner == window) return;
    RECT client{};
    if (!GetClientRect(window, &client)) return;
    const int cw = client.right - client.left, ch = client.bottom - client.top;
    if (cw > 0 && cw < INT_MAX && ch > 0) {
        SetWindowPos(inner, nullptr, 0, 0, cw + 1, ch, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(inner, nullptr, 0, 0, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

void CALLBACK AsyncRepairTimer(HWND, UINT, UINT_PTR timer, DWORD) {
    if (repairThread.load(std::memory_order_acquire) != GetCurrentThreadId()) {
        KillTimer(nullptr, timer);
        return;
    }
    if (repairing.test_and_set(std::memory_order_acquire)) return;
    struct Guard { ~Guard() { repairing.clear(std::memory_order_release); } } guard;
    GameWindowRepair::CompleteAsync(pendingRepair, timer);
}

bool Repair(HWND window) {
    if (!OwnWindow(window) || pendingRepair.active || repairing.test_and_set(std::memory_order_acquire)) return false;
    struct Guard { ~Guard() { repairing.clear(std::memory_order_release); } } guard;
    const HWND gameWindow = ResolveInnerGameWindow(window);
    if (GameWindowRepair::TryApplyZeroFlicker(gameWindow, nullptr)) return true;
    return GameWindowRepair::BeginAsync(pendingRepair, window, gameWindow, OwnWindow, AsyncRepairTimer, nullptr, nullptr);
}

void ApplyPendingFullscreenOnUiThread(HWND window, HWND host) {
    if (!pendingAutoFullscreen.exchange(false, std::memory_order_acq_rel)) return;
    if (!OwnWindow(window) || !host || !IsWindowVisible(host) || IsIconic(host)) return;
    GameWindowRepair::CancelAsync(pendingRepair);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (GetMonitorInfoW(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const auto style = GetWindowLongPtrW(window, GWL_STYLE);
        SetWindowLongPtrW(window, GWL_STYLE, style & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZE | WS_MAXIMIZE | WS_POPUP));
        SetWindowPos(window, nullptr, monitor.rcMonitor.left, monitor.rcMonitor.top,
            monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        SyncInnerGameChild(window);
    }
}

LRESULT CALLBACK RepairHook(int code, WPARAM removed, LPARAM value) {
    if (code == HC_ACTION && removed == PM_REMOVE && value && repairThread.load(std::memory_order_acquire) == GetCurrentThreadId()) {
        auto& message = *reinterpret_cast<MSG*>(value);
        const auto window = repairWindow.load(std::memory_order_acquire);
        const HWND root = window ? GetAncestor(window, GA_ROOT) : nullptr;
        const HWND host = root ? root : window;
        if (pendingAutoFullscreen.load(std::memory_order_acquire)) {
            ApplyPendingFullscreenOnUiThread(window, host);
        }
        if (window && message.message == WM_KEYDOWN && message.wParam == VK_F7 && !(message.lParam & (LPARAM{1} << 30))) {
            const HWND msgRoot = message.hwnd ? GetAncestor(message.hwnd, GA_ROOT) : nullptr;
            const HWND fg = GetForegroundWindow();
            const HWND fgRoot = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
            const bool sameTarget = message.hwnd == window || message.hwnd == host || (msgRoot && msgRoot == host);
            const bool isForeground = fg && (fg == window || fg == host || (fgRoot && fgRoot == host));
            if (sameTarget && OwnWindow(window) && IsWindowVisible(host) && isForeground && !IsIconic(host) &&
                !((GetKeyState(VK_CONTROL) | GetKeyState(VK_MENU) | GetKeyState(VK_SHIFT) | GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) &&
                !GameShortcutReservation::Reserved(window, message.message, message.wParam, message.lParam) && Repair(window)) {
                message.message = WM_NULL;
                message.wParam = 0;
                message.lParam = 0;
            }
        }
    }
    return CallNextHookEx(nullptr, code, removed, value);
}

DWORD WINAPI MonitorWindow(void*) {
    bool autoApplied = false;
    HHOOK hook = nullptr;
    HWND attached = nullptr;
    DWORD attachedThread = 0;
    while (WaitForSingleObject(stopEvent, 50) == WAIT_TIMEOUT) {
        HWND window = GetGameInstance()->GetGameWindow();
        DWORD thread = 0;
        if (window && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD) &&
            LoaderWinUtils::IsCurrentProcessWindow(window, &thread)) {
            DWORD rootTid = 0;
            wchar_t cls[64]{};
            if (HWND root = GetAncestor(window, GA_ROOT);
                LoaderWinUtils::IsCurrentProcessWindow(root, &rootTid) && rootTid == thread &&
                GetClassNameW(root, cls, _countof(cls)) > 0 && _wcsicmp(cls, L"Black Warcraft III") == 0) {
                window = root;
            }
        }
        if (!LoaderWinUtils::IsCurrentProcessWindow(window, &thread)) window = nullptr;
        if (window != attached || thread != attachedThread || !hook) {
            repairWindow.store(nullptr, std::memory_order_release);
            if (hook) { UnhookWindowsHookEx(hook); hook = nullptr; }
            attached = window;
            attachedThread = thread;
            if (window) {
                repairThread.store(thread, std::memory_order_release);
                repairWindow.store(window, std::memory_order_release);
                hook = SetWindowsHookExW(WH_GETMESSAGE, RepairHook, nullptr, thread);
                if (!hook) repairWindow.store(nullptr, std::memory_order_release);
            }
        }
        const HWND host = window ? GetAncestor(window, GA_ROOT) : nullptr;
        const HWND targetHost = host ? host : window;
        if (window && targetHost && IsWindowVisible(targetHost) && !autoApplied) {
            if (!GetConfig()->m_fullScreen) {
                autoApplied = true;
            } else if (hook && !IsIconic(targetHost)) {
                autoApplied = true;
                pendingAutoFullscreen.store(true, std::memory_order_release);
                PostMessageW(window, WM_NULL, 0, 0);
            }
        }
    }
    pendingAutoFullscreen.store(false, std::memory_order_release);
    repairWindow.store(nullptr, std::memory_order_release);
    if (hook) UnhookWindowsHookEx(hook);
    return 0;
}
} // namespace

void WindowFixer::Start() {
    if (GetConfig()->m_sharedWindowControls || stopEvent) return;
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent) return;
    HANDLE worker = CreateThread(nullptr, 0, MonitorWindow, nullptr, 0, nullptr);
    if (worker) CloseHandle(worker);
    else { CloseHandle(stopEvent); stopEvent = nullptr; }
}

void StopHelperWindowWorker() { if (stopEvent) SetEvent(stopEvent); }
void WindowFixer::Stop() { StopHelperWindowWorker(); }

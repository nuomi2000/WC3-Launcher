// Built-in borderless fullscreen and window layout switcher.
#define NOMINMAX
#include <Windows.h>
#include <atomic>
#include "FullScreenSwitcher.h"
#include "LoaderWinUtils.h"
#pragma comment(lib, "User32.lib")

namespace FullScreenSwitcher {
namespace {
HANDLE g_stop = nullptr;
LONG g_started = 0;
SRWLOCK g_settingsLock = SRWLOCK_INIT;
FullScreenSettings g_settings;
std::atomic<uint32_t> g_utilityShortcut{0};
std::atomic<uint32_t> g_settingsVersion{0};

bool OwnWindow(HWND window) { return LoaderWinUtils::IsCurrentProcessWindow(window); }

bool SameThreadOwnWindow(HWND a, HWND b) {
    DWORD tidA = 0, tidB = 0;
    return LoaderWinUtils::IsCurrentProcessWindow(a, &tidA) &&
        LoaderWinUtils::IsCurrentProcessWindow(b, &tidB) && tidA == tidB;
}

bool TopLevelWrapper(HWND window) {
    if (!OwnWindow(window) || (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD)) return false;
    wchar_t name[128]{};
    return GetClassNameW(window, name, _countof(name)) && wcscmp(name, L"Black Warcraft III") == 0;
}

struct WrappedChildQuery {
    HWND parent = nullptr;
    HWND child = nullptr;
};

BOOL CALLBACK FindWrappedChildProc(HWND candidate, LPARAM param) {
    auto* query = reinterpret_cast<WrappedChildQuery*>(param);
    if (!SameThreadOwnWindow(query->parent, candidate) || !(GetWindowLongPtrW(candidate, GWL_STYLE) & WS_CHILD)) return TRUE;
    if (GetParent(candidate) != query->parent || GetAncestor(candidate, GA_ROOT) != query->parent) return TRUE;
    wchar_t name[128]{};
    if (GetClassNameW(candidate, name, _countof(name)) && wcscmp(name, L"Warcraft III") == 0) {
        query->child = candidate;
        return FALSE;
    }
    return TRUE;
}

std::atomic<HWND> g_cachedWrapper{nullptr};
std::atomic<HWND> g_cachedWrappedChild{nullptr};

HWND FindWrappedChild(HWND wrapper) {
    if (!TopLevelWrapper(wrapper)) return nullptr;
    if (g_cachedWrapper.load(std::memory_order_acquire) == wrapper) {
        const HWND cachedChild = g_cachedWrappedChild.load(std::memory_order_acquire);
        if (cachedChild && SameThreadOwnWindow(wrapper, cachedChild) &&
            (GetWindowLongPtrW(cachedChild, GWL_STYLE) & WS_CHILD) &&
            GetParent(cachedChild) == wrapper && GetAncestor(cachedChild, GA_ROOT) == wrapper) {
            return cachedChild;
        }
    }
    WrappedChildQuery query{ wrapper, nullptr };
    EnumChildWindows(wrapper, FindWrappedChildProc, reinterpret_cast<LPARAM>(&query));
    if (query.child) {
        g_cachedWrappedChild.store(query.child, std::memory_order_release);
        g_cachedWrapper.store(wrapper, std::memory_order_release);
    } else if (g_cachedWrapper.load(std::memory_order_acquire) == wrapper) {
        g_cachedWrapper.store(nullptr, std::memory_order_release);
        g_cachedWrappedChild.store(nullptr, std::memory_order_release);
    }
    return query.child;
}

HWND ResolveTargetWindow(HWND window) {
    if (!OwnWindow(window)) return nullptr;
    if (!(GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD)) return window;
    const HWND parent = GetParent(window), root = GetAncestor(window, GA_ROOT);
    if (!parent || parent != root || !SameThreadOwnWindow(window, root) || !TopLevelWrapper(root)) return nullptr;
    return root;
}

bool CaptureChildRect(HWND parent, HWND child, RECT& out) {
    if (!SameThreadOwnWindow(parent, child) || GetParent(child) != parent) return false;
    RECT screen{};
    if (!GetWindowRect(child, &screen)) return false;
    POINT tl{ screen.left, screen.top }, br{ screen.right, screen.bottom };
    if (!ScreenToClient(parent, &tl) || !ScreenToClient(parent, &br)) return false;
    out = { tl.x, tl.y, br.x, br.y };
    return true;
}

bool SyncWrappedChildToClient(HWND wrapper, HWND child = nullptr) {
    const HWND targetChild = (child && SameThreadOwnWindow(wrapper, child) && GetParent(child) == wrapper) ? child : FindWrappedChild(wrapper);
    if (!targetChild) return true;
    RECT client{};
    if (!GetClientRect(wrapper, &client)) return false;
    return SetWindowPos(targetChild, nullptr, 0, 0, client.right - client.left, client.bottom - client.top,
        SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

bool MonitorBounds(HWND window, MONITORINFO& info) {
    info.cbSize = sizeof(info);
    return GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info) != FALSE;
}

bool SetStyle(HWND window, int index, LONG_PTR value) {
    SetLastError(ERROR_SUCCESS);
    return SetWindowLongPtrW(window, index, value) != 0 || GetLastError() == ERROR_SUCCESS;
}

RECT DefaultWindowRect(const RECT& work, int percent = 75) {
    const LONG width = (work.right - work.left) * percent / 100;
    const LONG height = (work.bottom - work.top) * percent / 100;
    const LONG x = work.left + ((work.right - work.left) - width) / 2;
    const LONG y = work.top + ((work.bottom - work.top) - height) / 2;
    return { x, y, x + width, y + height };
}
RECT FullscreenRect(const MONITORINFO& monitor, bool useWorkArea) {
    return useWorkArea ? monitor.rcWork : monitor.rcMonitor;
}
RECT FullscreenRect(const MONITORINFO& monitor) {
    LoaderWinUtils::ScopedSrwShared guard(g_settingsLock);
    return FullscreenRect(monitor, g_settings.useWorkArea);
}
bool BorderlessRect(const RECT& rect, const MONITORINFO& monitor) {
    return EqualRect(&rect, &monitor.rcMonitor) || EqualRect(&rect, &monitor.rcWork);
}
struct ShortcutKeys { int modifier; int key; };
ShortcutKeys KeysFor(const std::string& shortcut) {
    if (shortcut == "F11") return {0, VK_F11};
    if (shortcut == "F12") return {0, VK_F12};
    return {VK_MENU, VK_RETURN};
}

struct WindowState {
    HWND window = nullptr;
    HWND wrappedChild = nullptr;
    RECT wrappedChildRect{};
    bool hasWrappedChildRect = false;
    LONG_PTR style = 0, exStyle = 0;
    WINDOWPLACEMENT placement{ sizeof(WINDOWPLACEMENT) };
    bool fullscreen = false;

    bool Attach(HWND candidate) {
        candidate = ResolveTargetWindow(candidate);
        if (!candidate) return false;
        MONITORINFO monitor{};
        RECT rect{};
        WINDOWPLACEMENT saved{ sizeof(WINDOWPLACEMENT) };
        if (!MonitorBounds(candidate, monitor) || !GetWindowRect(candidate, &rect) || !GetWindowPlacement(candidate, &saved)) return false;
        if (!IsWindowVisible(candidate)) saved.showCmd = SW_HIDE;
        window = candidate;
        style = GetWindowLongPtrW(window, GWL_STYLE);
        exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
        placement = saved;
        fullscreen = !(style & (WS_CAPTION | WS_THICKFRAME)) && BorderlessRect(rect, monitor);
        wrappedChild = FindWrappedChild(window);
        hasWrappedChildRect = !fullscreen && wrappedChild && CaptureChildRect(window, wrappedChild, wrappedChildRect);
        if (fullscreen) {
            style = (style & ~(WS_POPUP | WS_MAXIMIZE | WS_MINIMIZE)) | WS_OVERLAPPEDWINDOW;
            // WINDOWPLACEMENT uses workspace coordinates for ordinary top-level windows.
            int windowedPct = 75;
            {
                LoaderWinUtils::ScopedSrwShared guard(g_settingsLock);
                windowedPct = g_settings.windowedPercent;
            }
            RECT normal = DefaultWindowRect(monitor.rcWork, windowedPct);
            if (!(exStyle & WS_EX_TOOLWINDOW))
                OffsetRect(&normal, monitor.rcMonitor.left - monitor.rcWork.left, monitor.rcMonitor.top - monitor.rcWork.top);
            placement.rcNormalPosition = normal;
            placement.showCmd = IsWindowVisible(window) ? SW_SHOWNORMAL : SW_HIDE;
            placement.flags = 0;
        }
        return true;
    }

    bool Restore() {
        if (!OwnWindow(window)) return false;
        WINDOWPLACEMENT target = placement;
        const bool visible = IsWindowVisible(window) != FALSE;
        if (visible && target.showCmd == SW_HIDE) target.showCmd = SW_SHOWNOACTIVATE;
        if (!visible) target.showCmd = SW_HIDE;
        const bool maximized = (style & WS_MAXIMIZE) != 0 || target.showCmd == SW_SHOWMAXIMIZED;
        const LONG_PTR initialStyle = (visible && maximized) ? (style & ~WS_MAXIMIZE) : style;
        const bool styles = SetStyle(window, GWL_STYLE, initialStyle) && SetStyle(window, GWL_EXSTYLE, exStyle);
        const bool placed = SetWindowPlacement(window, &target) != FALSE;
        const bool framed = SetWindowPos(window, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) != FALSE;
        if (!styles || !placed || !framed) return false;
        if (wrappedChild && SameThreadOwnWindow(window, wrappedChild) && GetParent(wrappedChild) == window) {
            if (hasWrappedChildRect && !maximized) {
                return SetWindowPos(wrappedChild, nullptr, wrappedChildRect.left, wrappedChildRect.top,
                    wrappedChildRect.right - wrappedChildRect.left, wrappedChildRect.bottom - wrappedChildRect.top,
                    SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
            }
            return SyncWrappedChildToClient(window, wrappedChild);
        }
        return true;
    }

    bool Toggle() {
        if (!OwnWindow(window) || IsIconic(window)) return false;
        // Reconcile either direction after another component changes window mode,
        // without clobbering saved windowed styles if a display/DPI change shifted
        // the monitor rect while borderless fullscreen is still active.
        MONITORINFO current{}; RECT rect{};
        if (!MonitorBounds(window,current) || !GetWindowRect(window,&rect)) return false;
        const LONG_PTR currentStyle = GetWindowLongPtrW(window, GWL_STYLE);
        const bool borderlessStyle = !(currentStyle & (WS_CAPTION | WS_THICKFRAME));
        const bool actual = borderlessStyle && BorderlessRect(rect, current);
        if (actual != fullscreen && !(fullscreen && borderlessStyle) && !Attach(window)) return false;
        if (fullscreen) {
            if (!Restore()) return false;
            fullscreen = false;
            return true;
        }
        MONITORINFO monitor{};
        WINDOWPLACEMENT saved{ sizeof(WINDOWPLACEMENT) };
        if (!MonitorBounds(window, monitor) || !GetWindowPlacement(window, &saved)) return false;
        if (!IsWindowVisible(window)) saved.showCmd = SW_HIDE;
        style = GetWindowLongPtrW(window, GWL_STYLE);
        exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
        placement = saved;
        wrappedChild = FindWrappedChild(window);
        hasWrappedChildRect = wrappedChild && CaptureChildRect(window, wrappedChild, wrappedChildRect);
        const LONG_PTR borderless = style & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZE | WS_MAXIMIZE | WS_POPUP);
        const LONG_PTR borderlessEx = exStyle & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE);
        const RECT bounds = FullscreenRect(monitor);
        if (!SetStyle(window, GWL_STYLE, borderless) || !SetStyle(window, GWL_EXSTYLE, borderlessEx) ||
            !SetWindowPos(window, nullptr, bounds.left, bounds.top,
                bounds.right - bounds.left, bounds.bottom - bounds.top,
                SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) ||
            !SyncWrappedChildToClient(window, wrappedChild)) {
            Restore();
            return false;
        }
        fullscreen = true;
        return true;
    }
};

SRWLOCK g_toggleLock=SRWLOCK_INIT;
WindowState g_windowState;
constexpr wchar_t kStateProperty[]=L"SodaFat.FullScreenSwitcher.State";

FullScreenSettings ReadSettingsSnapshot() {
    LoaderWinUtils::ScopedSrwShared guard(g_settingsLock);
    return g_settings;
}

struct TryToggleLock {
    bool held = TryAcquireSRWLockExclusive(&g_toggleLock) != FALSE;
    ~TryToggleLock() { if (held) ReleaseSRWLockExclusive(&g_toggleLock); }
    explicit operator bool() const noexcept { return held; }
};

bool EnsureStateTracked(HWND window) {
    if (g_windowState.window == window && GetPropW(window, kStateProperty) == reinterpret_cast<HANDLE>(&g_windowState)) {
        return true;
    }
    return g_windowState.Attach(window) && SetPropW(window, kStateProperty, reinterpret_cast<HANDLE>(&g_windowState));
}
bool ShortcutEligible(const ShortcutKeys& keys, unsigned modifiers) {
    const unsigned wanted=keys.modifier==VK_MENU?2u:0u;
    return modifiers==wanted && g_utilityShortcut.load(std::memory_order_acquire)!=(static_cast<uint32_t>(keys.key)|(wanted<<16));
}

struct ShortcutLatch {
    bool held = false;
    bool Update(bool alt, bool enter, bool eligible) {
        const bool chord = alt && enter;
        const bool fire = chord && !held && eligible;
        held = chord;
        return fire;
    }
};

bool GameWindow(HWND window) {
    if (!OwnWindow(window) || !IsWindowVisible(window) || GetWindow(window, GW_OWNER) ||
        (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD) ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return false;
    if (TopLevelWrapper(window) && FindWrappedChild(window)) return true;
    wchar_t name[128]{};
    GetClassNameW(window, name, _countof(name));
    if (_wcsicmp(name, L"Warcraft III") == 0) return true;
    if (GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId()) {
        GetWindowTextW(window, name, _countof(name));
    } else {
        DWORD_PTR copied = 0;
        if (!SendMessageTimeoutW(window, WM_GETTEXT, _countof(name), reinterpret_cast<LPARAM>(name),
                SMTO_ABORTIFHUNG, 50, &copied)) {
            return false;
        }
        name[_countof(name) - 1] = L'\0';
    }
    return _wcsicmp(name, L"Warcraft III") == 0 || _wcsicmp(name, L"War3") == 0 ||
        _wcsicmp(name, L"Warcraft III: Reforged") == 0;
}

BOOL CALLBACK FindWindowCallback(HWND window, LPARAM result) {
    if (!GameWindow(window)) return TRUE;
    *reinterpret_cast<HWND*>(result) = window;
    return FALSE;
}

DWORD WINAPI Worker(void*) {
    HWND window=nullptr;
    ShortcutLatch shortcut;
    unsigned displayCheckTick=0;
    unsigned validateWindowTick=0;
    AcquireSRWLockShared(&g_settingsLock);
    ShortcutKeys keys=KeysFor(g_settings.shortcut);
    uint32_t version=g_settingsVersion.load(std::memory_order_relaxed);
    ReleaseSRWLockShared(&g_settingsLock);
    // Pinning keeps this code alive. The one stop-event handle lives until process exit.
    while (WaitForSingleObject(g_stop, 50) == WAIT_TIMEOUT) {
        const auto currentVersion=g_settingsVersion.load(std::memory_order_acquire);
        if (currentVersion != version) {
            AcquireSRWLockShared(&g_settingsLock);
            keys=KeysFor(g_settings.shortcut);
            ReleaseSRWLockShared(&g_settingsLock);
        }
        const bool fastAlive = window && OwnWindow(window) && IsWindowVisible(window);
        if (!fastAlive || (++validateWindowTick >= 10u)) {
            validateWindowTick = 0;
            if (!GameWindow(window)) {
                window = ResolveTargetWindow(window);
                if (!GameWindow(window)) {
                    HWND candidate = nullptr;
                    EnumWindows(FindWindowCallback, reinterpret_cast<LPARAM>(&candidate));
                    window=candidate;
                    if (candidate)
                        OutputDebugStringA("SodaFat fullscreen switcher: game window ready\n");
                }
            }
        }
        const bool key = (GetAsyncKeyState(keys.key) & 0x8000) != 0;
        const bool modifier = key && (!keys.modifier || (GetAsyncKeyState(keys.modifier) & 0x8000) != 0);
        if(currentVersion!=version){shortcut.Update(modifier,key,false);version=currentVersion;continue;}
        const bool isForeground = modifier && window && window == GetForegroundWindow() && IsWindowVisible(window) && !IsIconic(window);
        const unsigned modifiers = isForeground ? ((GetAsyncKeyState(VK_CONTROL)&0x8000?1u:0u)|(GetAsyncKeyState(VK_MENU)&0x8000?2u:0u)|(GetAsyncKeyState(VK_SHIFT)&0x8000?4u:0u)) : 0u;
        const bool eligible = isForeground && ShortcutEligible(keys,modifiers) &&
            !((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000);
        if (shortcut.Update(modifier, key, eligible) && !ToggleWindow(window))
            OutputDebugStringA("SodaFat fullscreen switcher: window toggle failed\n");
        if (window && (++displayCheckTick >= 10u)) {
            displayCheckTick = 0;
            ReconcileDisplayChange(window);
        }
    }
    return 0;
}
} // namespace

bool ReconcileDisplayChange(HWND window) {
    window = ResolveTargetWindow(window);
    if (!window || !IsWindowVisible(window) || IsIconic(window))
        return false;
    const bool useWorkArea = ReadSettingsSnapshot().useWorkArea;
    TryToggleLock lock;
    if (!lock) return false;

    MONITORINFO monitor{};
    RECT rect{};
    if (!MonitorBounds(window, monitor) || !GetWindowRect(window, &rect))
        return false;

    const LONG_PTR currentStyle = GetWindowLongPtrW(window, GWL_STYLE);
    const bool borderlessStyle = !(currentStyle & (WS_CAPTION | WS_THICKFRAME));
    const bool stateOwned = g_windowState.window == window &&
        GetPropW(window, kStateProperty) == reinterpret_cast<HANDLE>(&g_windowState);

    // Passively track an already-borderless fullscreen window (e.g. YDWE LaunchFullWindowed=1)
    // so subsequent display/DPI changes can automatically re-snap it to the new monitor bounds.
    if (!stateOwned && borderlessStyle && BorderlessRect(rect, monitor)) {
        if (g_windowState.Attach(window))
            SetPropW(window, kStateProperty, reinterpret_cast<HANDLE>(&g_windowState));
    }

    const bool trackedFullscreen = g_windowState.window == window &&
        GetPropW(window, kStateProperty) == reinterpret_cast<HANDLE>(&g_windowState) &&
        g_windowState.fullscreen;

    if (trackedFullscreen && borderlessStyle) {
        const RECT bounds = FullscreenRect(monitor, useWorkArea);
        if (!EqualRect(&rect, &bounds)) {
            if (!SetWindowPos(window, nullptr, bounds.left, bounds.top,
                    bounds.right - bounds.left, bounds.bottom - bounds.top,
                    SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)) {
                return false;
            }
            SyncWrappedChildToClient(window, g_windowState.wrappedChild);
            return true;
        }
        return false;
    }

    // If a windowed or fixed-ratio (e.g. 4:3 borderless mode 3) game was stranded completely
    // off all active monitors after unplugging a display, pull it back inside the nearest
    // active monitor's work area without altering its size or style.
    if (!trackedFullscreen && MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) == nullptr) {
        const int w = rect.right - rect.left;
        const int h = rect.bottom - rect.top;
        const auto& work = monitor.rcWork;
        const int workW = work.right - work.left;
        const int workH = work.bottom - work.top;
        if (w > 0 && h > 0 && workW > 0 && workH > 0) {
            const int nx = work.left + (std::max)(0, (workW - w) / 2);
            const int ny = work.top + (std::max)(0, (workH - h) / 2);
            if (SetWindowPos(window, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)) {
                SyncWrappedChildToClient(window);
                return true;
            }
        }
    }
    return false;
}

bool ToggleWindow(HWND window) {
    window = ResolveTargetWindow(window);
    if (!window) return false;
    TryToggleLock lock;
    return lock && EnsureStateTracked(window) && g_windowState.Toggle();
}
uint32_t ExchangeUtilityShortcut(uint32_t shortcut) {return g_utilityShortcut.exchange(shortcut,std::memory_order_acq_rel);}
bool EnsureFullscreen(HWND window) {
    window = ResolveTargetWindow(window);
    if (!window || IsIconic(window)) return false;
    TryToggleLock lock;
    if (!lock || !EnsureStateTracked(window)) return false;
    MONITORINFO monitor{};RECT rect{};
    if(!MonitorBounds(window,monitor)||!GetWindowRect(window,&rect))return false;
    const LONG_PTR currentStyle = GetWindowLongPtrW(window, GWL_STYLE);
    const bool borderlessStyle = !(currentStyle&(WS_CAPTION|WS_THICKFRAME));
    if(borderlessStyle&&(g_windowState.fullscreen||BorderlessRect(rect,monitor))){
        const bool hadUnwantedBits = (currentStyle&(WS_POPUP|WS_MINIMIZE|WS_MAXIMIZE)) != 0;
        if(hadUnwantedBits){
            SetStyle(window,GWL_STYLE,currentStyle&~(WS_POPUP|WS_MINIMIZE|WS_MAXIMIZE));
        }
        const RECT bounds = FullscreenRect(monitor);
        if(!EqualRect(&rect,&bounds)){
            if(!SetWindowPos(window,nullptr,bounds.left,bounds.top,
                bounds.right-bounds.left,bounds.bottom-bounds.top,
                SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED))return false;
        }else if(hadUnwantedBits){
            SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        }
        g_windowState.fullscreen = true;
        return SyncWrappedChildToClient(window, g_windowState.wrappedChild);
    }
    return g_windowState.Toggle();
}
uint32_t UtilityShortcut() {return g_utilityShortcut.load(std::memory_order_acquire);}

bool Configure(const FullScreenSettings& settings) {
    if(!settings.Valid()||g_started||!TryAcquireSRWLockExclusive(&g_settingsLock))return false;
    g_settings=settings;ReleaseSRWLockExclusive(&g_settingsLock);return true;
}
bool Reload(const FullScreenSettings& settings){
    if(!settings.Valid())return false;
    auto next=settings;
    if(!TryAcquireSRWLockExclusive(&g_settingsLock))return false;
    if(g_settings.shortcut!=next.shortcut||g_settings.useWorkArea!=next.useWorkArea||g_settings.windowedPercent!=next.windowedPercent){
        using std::swap;swap(g_settings,next);g_settingsVersion.fetch_add(1,std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_settingsLock);return true;
}

bool ApplyStartup(HWND window,const GameWindowLayout& layout) {
    window = ResolveTargetWindow(window);
    if(!layout.Valid())return false;
    if(layout.mode==0||layout.mode>=5)return window != nullptr; // native launch flags already selected the mode
    if(layout.mode==1)return EnsureFullscreen(window);
    if(!window||!IsWindowVisible(window)||IsIconic(window))return false;
    TryToggleLock lock;
    if(!lock)return false;
    WindowState original;if(!original.Attach(window))return false;
    // Attach synthesizes a windowed return rectangle for an already fullscreen
    // window. Preserve the actual state for a failed startup-mode operation.
    original.style=GetWindowLongPtrW(window,GWL_STYLE);original.exStyle=GetWindowLongPtrW(window,GWL_EXSTYLE);
    if(!GetWindowPlacement(window,&original.placement))return false;
    MONITORINFO monitor{};if(!MonitorBounds(window,monitor))return false;
    const auto style = layout.mode == 3
        ? (original.style & ~(WS_CAPTION | WS_THICKFRAME | WS_POPUP | WS_MAXIMIZE | WS_MINIMIZE))
        : ((original.style & ~(WS_POPUP | WS_OVERLAPPEDWINDOW | WS_MAXIMIZE | WS_MINIMIZE)) | WS_OVERLAPPEDWINDOW);
    const auto extended=original.exStyle&~(WS_EX_WINDOWEDGE|WS_EX_CLIENTEDGE|WS_EX_DLGMODALFRAME|WS_EX_STATICEDGE);
    if(!SetStyle(window,GWL_STYLE,style)||!SetStyle(window,GWL_EXSTYLE,extended)){original.Restore();return false;}
    WINDOWPLACEMENT placement=original.placement;placement.showCmd=SW_SHOWNOACTIVATE;placement.flags=0;
    bool applied=SetWindowPlacement(window,&placement)!=FALSE;
    if(applied&&layout.mode==2){placement.showCmd=SW_SHOWMAXIMIZED;applied=SetWindowPlacement(window,&placement)!=FALSE;}
    else if(applied){
        const auto& work=monitor.rcWork;int width=layout.width,height=layout.height;
        if(layout.mode==3){width=(std::min)(int(work.right-work.left),int(work.bottom-work.top)*4/3);height=(std::min)(int(work.bottom-work.top),width*3/4);}
        const int x=layout.mode==4&&layout.customPosition?layout.x:work.left+(work.right-work.left-width)/2;
        const int y=layout.mode==4&&layout.customPosition?layout.y:work.top+(work.bottom-work.top-height)/2;
        applied=SetWindowPos(window,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED)!=FALSE;
    }
    if(applied)applied=SyncWrappedChildToClient(window);
    if(!applied){original.Restore();return false;}
    if(!g_windowState.Attach(window)||!SetPropW(window,kStateProperty,reinterpret_cast<HANDLE>(&g_windowState))){original.Restore();return false;}
    return true;
}

const char* Initialize(const FullScreenSettings& settings) {
    if (!settings.Valid()) return "Invalid fullscreen settings";
    if (GetModuleHandleW(L"FullScreenSwitcher.dll")) return "Standalone FullScreenSwitcher.dll already loaded; built-in switcher skipped";
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return nullptr;
    AcquireSRWLockExclusive(&g_settingsLock);
    g_settings = settings;
    ReleaseSRWLockExclusive(&g_settingsLock);
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&Initialize), &self)) {
        InterlockedExchange(&g_started, 0);
        return "Cannot pin built-in fullscreen switcher";
    }
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stop) {
        InterlockedExchange(&g_started, 0);
        return "Cannot create fullscreen stop event";
    }
    HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (!thread) {
        CloseHandle(g_stop); g_stop = nullptr;
        InterlockedExchange(&g_started, 0);
        return "Cannot start fullscreen worker";
    }
    CloseHandle(thread);
    return nullptr;
}

void RequestStop() { if (g_stop) SetEvent(g_stop); }
} // namespace FullScreenSwitcher

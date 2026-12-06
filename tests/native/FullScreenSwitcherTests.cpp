#include "../../dllloader/dllloader/FullScreenSwitcher.cpp"
#include <iostream>
#include <thread>
namespace {
bool reenter=false,nestedResult=true;
LRESULT CALLBACK FixtureWindowProc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(reenter&&message==WM_WINDOWPOSCHANGING){reenter=false;nestedResult=FullScreenSwitcher::ToggleWindow(window);}
    return DefWindowProcW(window,message,w,l);
}
}

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
        if (!ok) ++failures;
    };
    FullScreenSwitcher::ShortcutLatch latch;
    check(!latch.Update(true, false, true) && latch.Update(true, true, true) && !latch.Update(true, true, true),
        "Alt Enter fires once per key press");
    latch.Update(false, false, false);
    check(!latch.Update(true, true, false) && !latch.Update(true, true, true),
        "background shortcut cannot toggle after focus changes while keys remain held");
    latch.Update(true, false, true);
    check(latch.Update(true, true, true), "repeated Enter presses while holding Alt can each toggle once");
    const RECT leftScreenWork = { -1920, 40, 0, 1080 };
    const RECT centered = FullScreenSwitcher::DefaultWindowRect(leftScreenWork);
    check(centered.left == -1680 && centered.top == 170 && centered.right == -240 && centered.bottom == 950,
        "initial fullscreen fallback respects negative monitor coordinates and work area");
    const RECT halfSize = FullScreenSwitcher::DefaultWindowRect(leftScreenWork, 50);
    check(halfSize.left == -1440 && halfSize.top == 300 && halfSize.right == -480 && halfSize.bottom == 820,
        "edited windowed percent applies to both dimensions and centers on monitors with negative coordinates");
    check(FullScreenSwitcher::KeysFor("AltEnter").modifier == VK_MENU && FullScreenSwitcher::KeysFor("AltEnter").key == VK_RETURN &&
        FullScreenSwitcher::KeysFor("F11").modifier == 0 && FullScreenSwitcher::KeysFor("F11").key == VK_F11 && FullScreenSwitcher::KeysFor("F12").key == VK_F12,
        "editable shortcuts resolve to their actual modifier and trigger virtual keys");
    check(!FullScreenSwitcher::OwnWindow(GetDesktopWindow()), "switcher rejects windows owned by another process");

    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr); wc.lpfnWndProc = FixtureWindowProc;
    wc.lpszClassName = L"SodaFatFullscreenHiddenFixture";
    if (!RegisterClassW(&wc)) return 1;
    HWND window = CreateWindowExW(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE, wc.lpszClassName, L"Warcraft III",
        WS_OVERLAPPEDWINDOW, 140, 130, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 1;
    check(!FullScreenSwitcher::GameWindow(window), "window discovery excludes hidden windows even with a game title");
    RECT original{}; GetWindowRect(window, &original);
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE), exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    FullScreenSwitcher::WindowState state;
    check(state.Attach(window) && !state.fullscreen, "window state captures a normal window");
    MONITORINFO monitor{}; FullScreenSwitcher::MonitorBounds(window, monitor);
    for (int iteration = 0; iteration < 3; ++iteration) {
        bool entered = state.Toggle();
        RECT rect{}; GetWindowRect(window, &rect);
        check(entered && state.fullscreen && EqualRect(&rect, &monitor.rcMonitor) &&
            !(GetWindowLongPtrW(window, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME | WS_POPUP)),
            "fullscreen removes borders and fills the window's current monitor");
        bool exited = state.Toggle();
        GetWindowRect(window, &rect);
        check(exited && !state.fullscreen && EqualRect(&rect, &original) &&
            GetWindowLongPtrW(window, GWL_STYLE) == style && GetWindowLongPtrW(window, GWL_EXSTYLE) == exStyle,
            "leaving fullscreen restores original position size style and extended style");
    }
    SetWindowLongPtrW(window, GWL_STYLE, (style & ~(WS_CAPTION | WS_THICKFRAME)) | WS_POPUP);
    SetWindowPos(window, nullptr, monitor.rcMonitor.left, monitor.rcMonitor.top,
        monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    check(state.Toggle() && !state.fullscreen && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION),
        "helper automatic fullscreen after attachment still exits on the next manual toggle");
    FullScreenSwitcher::g_settings.useWorkArea = true;
    check(state.Toggle() && state.fullscreen, "work-area fullscreen option enters borderless mode");
    RECT workRect{}; GetWindowRect(window, &workRect);
    check(EqualRect(&workRect, &monitor.rcWork), "work-area fullscreen leaves the taskbar area outside the game window");
    check(state.Toggle() && !state.fullscreen, "work-area fullscreen can restore the prior window");
    FullScreenSwitcher::g_settings = FullScreenSettings{};
    check(FullScreenSwitcher::ExchangeUtilityShortcut(VK_F11)==0 &&
        !FullScreenSwitcher::ShortcutEligible(FullScreenSwitcher::KeysFor("F11"),0) &&
        FullScreenSwitcher::ShortcutEligible(FullScreenSwitcher::KeysFor("F12"),0) &&
        FullScreenSwitcher::ShortcutEligible(FullScreenSwitcher::KeysFor("AltEnter"),2),
        "a source utility owns only its matching worker shortcut and prevents double toggling");
    check(!FullScreenSwitcher::ShortcutEligible(FullScreenSwitcher::KeysFor("F11"),1) &&
        !FullScreenSwitcher::ShortcutEligible(FullScreenSwitcher::KeysFor("AltEnter"),3),
        "worker shortcuts require exact modifiers and cannot steal a different utility chord");
    FullScreenSwitcher::ExchangeUtilityShortcut(0);
    RECT sharedOriginal{};GetWindowRect(window,&sharedOriginal);
    check(FullScreenSwitcher::EnsureFullscreen(window)&&FullScreenSwitcher::EnsureFullscreen(window),"automatic fullscreen is idempotent and cannot toggle an already-fullscreen game back");
    AcquireSRWLockExclusive(&FullScreenSwitcher::g_toggleLock);
    check(!FullScreenSwitcher::EnsureFullscreen(window),"automatic fullscreen cannot report a partial competing mode transition as completed");
    ReleaseSRWLockExclusive(&FullScreenSwitcher::g_toggleLock);
    check(FullScreenSwitcher::ToggleWindow(window),"manual switch restores the original window after automatic fullscreen");
    const auto sharedStyle=GetWindowLongPtrW(window,GWL_STYLE),sharedExStyle=GetWindowLongPtrW(window,GWL_EXSTYLE);
    bool sharedCycles=true;
    for(unsigned i=0;i<128;++i){
        sharedCycles=FullScreenSwitcher::ToggleWindow(window)&&sharedCycles;
        RECT full{};GetWindowRect(window,&full);
        sharedCycles=EqualRect(&full,&monitor.rcMonitor)&&sharedCycles;
        sharedCycles=FullScreenSwitcher::ToggleWindow(window)&&sharedCycles;
        RECT restored{};GetWindowRect(window,&restored);
        sharedCycles=EqualRect(&restored,&sharedOriginal)&&GetWindowLongPtrW(window,GWL_STYLE)==sharedStyle&&GetWindowLongPtrW(window,GWL_EXSTYLE)==sharedExStyle&&sharedCycles;
    }
    check(sharedCycles,"worker and source entry share exact window placement and styles across 128 fullscreen cycles");
    AcquireSRWLockExclusive(&FullScreenSwitcher::g_toggleLock);
    check(!FullScreenSwitcher::ToggleWindow(window),"contended window switching returns without blocking or deadlocking the UI thread");
    ReleaseSRWLockExclusive(&FullScreenSwitcher::g_toggleLock);
    reenter=true;nestedResult=true;
    check(FullScreenSwitcher::ToggleWindow(window)&&!reenter&&!nestedResult,"synchronous window callbacks cannot reenter a partially applied mode change");
    check(FullScreenSwitcher::ToggleWindow(window),"shared mode switching remains usable after a reentrant callback");
    check(!FullScreenSwitcher::ToggleWindow(GetDesktopWindow()),"shared window switching rejects foreign process windows");
    check(!IsWindowVisible(window), "mode changes do not show hidden test windows or steal focus");
    DestroyWindow(window);
    check(!state.Toggle(), "destroyed window handles are ignored");

    window = CreateWindowExW(0, wc.lpszClassName, L"Warcraft III", WS_POPUP,
        monitor.rcMonitor.left, monitor.rcMonitor.top,
        monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
        nullptr, nullptr, wc.hInstance, nullptr);
    check(!GetPropW(window,FullScreenSwitcher::kStateProperty)&&FullScreenSwitcher::ToggleWindow(window)&&
        (GetWindowLongPtrW(window,GWL_STYLE)&WS_CAPTION),"new window generations never inherit a destroyed window's placement snapshot");
    check(FullScreenSwitcher::ToggleWindow(window),"shared switcher restores fullscreen after a recreated window fallback");
    check(state.Attach(window) && state.fullscreen, "startup detects an already borderless fullscreen game");
    check(state.Toggle() && !state.fullscreen && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
        "first toggle from initial fullscreen creates a usable windowed frame");
    RECT rect{}; GetWindowRect(window, &rect);
    check(rect.left >= monitor.rcWork.left && rect.right <= monitor.rcWork.right &&
        rect.top >= monitor.rcWork.top && rect.bottom <= monitor.rcWork.bottom,
        "initial windowed fallback fits inside monitor work area");
    GameWindowLayout layout;layout.mode=4;layout.width=800;layout.height=600;layout.customPosition=true;layout.x=160;layout.y=140;
    check(!FullScreenSwitcher::ApplyStartup(window,layout)&&!IsWindowVisible(window),"shared startup modes cannot make hidden game windows visible");
    ShowWindow(window,SW_SHOWNOACTIVATE);
    check(FullScreenSwitcher::ApplyStartup(window,layout),"shared startup controller accepts saved custom geometry");
    RECT custom{};GetWindowRect(window,&custom);
    check(custom.left==160&&custom.top==140&&custom.right-custom.left==800&&custom.bottom-custom.top==600,"custom startup preserves exact saved position and dimensions");
    check(FullScreenSwitcher::EnsureFullscreen(window)&&FullScreenSwitcher::ToggleWindow(window),"custom startup and manual fullscreen use the same return-mode state");
    RECT returned{};GetWindowRect(window,&returned);check(EqualRect(&custom,&returned),"fullscreen returns to the custom startup rectangle");
    layout.mode=3;check(FullScreenSwitcher::ApplyStartup(window,layout),"shared controller applies borderless four-by-three startup");
    RECT ratio{};GetWindowRect(window,&ratio);check(!(GetWindowLongPtrW(window,GWL_STYLE)&(WS_CAPTION|WS_THICKFRAME|WS_POPUP))&&abs((ratio.right-ratio.left)*3-(ratio.bottom-ratio.top)*4)<=3,"four-by-three mode retains its aspect ratio inside the monitor work area without WS_POPUP");
    layout.mode=2;check(FullScreenSwitcher::ApplyStartup(window,layout)&&IsZoomed(window),"maximized startup uses the same shared mode controller");
    layout.mode=7;check(!FullScreenSwitcher::ApplyStartup(window,layout)&&IsZoomed(window),"invalid startup mode cannot alter the current mode");
    ShowWindow(window,SW_HIDE);DestroyWindow(window);

    WNDCLASSW wrapperWc=wc;wrapperWc.lpszClassName=L"Black Warcraft III";
    WNDCLASSW childWc=wc;childWc.lpszClassName=L"Warcraft III";
    if(!RegisterClassW(&wrapperWc)||!RegisterClassW(&childWc))return 1;
    HWND wrapper=CreateWindowExW(WS_EX_WINDOWEDGE,wrapperWc.lpszClassName,L"Warcraft III",WS_OVERLAPPEDWINDOW,120,110,640,480,nullptr,nullptr,wc.hInstance,nullptr);
    RECT wrapperClient{};GetClientRect(wrapper,&wrapperClient);
    HWND wrappedChild=CreateWindowExW(0,childWc.lpszClassName,L"Warcraft III",WS_CHILD,0,0,wrapperClient.right,wrapperClient.bottom,wrapper,nullptr,wc.hInstance,nullptr);
    RECT wrapperOriginal{};GetWindowRect(wrapper,&wrapperOriginal);
    LONG_PTR wrapperStyle=GetWindowLongPtrW(wrapper,GWL_STYLE),childStyle=GetWindowLongPtrW(wrappedChild,GWL_STYLE);
    check(FullScreenSwitcher::EnsureFullscreen(wrappedChild),"automatic fullscreen accepts a wrapped child and targets its verified top-level wrapper");
    RECT wrapperFull{},childFull{};GetWindowRect(wrapper,&wrapperFull);GetClientRect(wrappedChild,&childFull);
    check(EqualRect(&wrapperFull,&monitor.rcMonitor)&&!(GetWindowLongPtrW(wrapper,GWL_STYLE)&(WS_CAPTION|WS_THICKFRAME))&&
        (GetWindowLongPtrW(wrappedChild,GWL_STYLE)&WS_CHILD)&&
        childFull.right==monitor.rcMonitor.right-monitor.rcMonitor.left&&childFull.bottom==monitor.rcMonitor.bottom-monitor.rcMonitor.top,
        "wrapped fullscreen transitions the top-level wrapper to borderless monitor bounds and expands the child client area");
    check(FullScreenSwitcher::ToggleWindow(wrappedChild),"manual toggle on a wrapped child exits fullscreen on the top-level wrapper");
    RECT wrapperRestored{},childRestored{};GetWindowRect(wrapper,&wrapperRestored);GetClientRect(wrappedChild,&childRestored);
    check(EqualRect(&wrapperRestored,&wrapperOriginal)&&GetWindowLongPtrW(wrapper,GWL_STYLE)==wrapperStyle&&
        GetWindowLongPtrW(wrappedChild,GWL_STYLE)==childStyle&&EqualRect(&childRestored,&wrapperClient),
        "wrapped fullscreen exit restores both the top-level wrapper placement and the child client bounds");
    DestroyWindow(wrapper);
    HWND fullWrapper=CreateWindowExW(0,wrapperWc.lpszClassName,L"Warcraft III",WS_POPUP,
        monitor.rcMonitor.left,monitor.rcMonitor.top,
        monitor.rcMonitor.right-monitor.rcMonitor.left,monitor.rcMonitor.bottom-monitor.rcMonitor.top,
        nullptr,nullptr,wc.hInstance,nullptr);
    HWND fullChild=CreateWindowExW(0,childWc.lpszClassName,L"Warcraft III",WS_CHILD,0,0,100,100,fullWrapper,nullptr,wc.hInstance,nullptr);
    check(FullScreenSwitcher::EnsureFullscreen(fullChild)&&FullScreenSwitcher::ToggleWindow(fullChild)&&
        (GetWindowLongPtrW(fullWrapper,GWL_STYLE)&WS_CAPTION)==WS_CAPTION,
        "already-borderless startup attaches state before returning so the first manual toggle exits fullscreen");

    // Round 25 (O3): ReconcileDisplayChange self-heals borderless fullscreen bounds & rescues stranded off-screen windows
    ShowWindow(fullWrapper, SW_SHOWNOACTIVATE);
    ShowWindow(fullChild, SW_SHOWNOACTIVATE);
    check(FullScreenSwitcher::EnsureFullscreen(fullChild),
        "Round 25 setup transitions visible wrapped window to borderless fullscreen");
    SetWindowPos(fullWrapper, nullptr, monitor.rcMonitor.left + 32, monitor.rcMonitor.top + 24, 640, 480, SWP_NOZORDER | SWP_NOACTIVATE);
    RECT expectedFull = FullScreenSwitcher::FullscreenRect(monitor);
    check(FullScreenSwitcher::ReconcileDisplayChange(fullChild),
        "Round 25 ReconcileDisplayChange detects stale borderless geometry after simulated display/DPI change");
    RECT healedFull{}, healedChild{};
    GetWindowRect(fullWrapper, &healedFull);
    GetClientRect(fullChild, &healedChild);
    check(EqualRect(&healedFull, &expectedFull) &&
        healedChild.right == (expectedFull.right - expectedFull.left) &&
        healedChild.bottom == (expectedFull.bottom - expectedFull.top),
        "Round 25 ReconcileDisplayChange snaps borderless wrapper and child client area back to active monitor bounds");
    check(!FullScreenSwitcher::ReconcileDisplayChange(fullChild),
        "Round 25 ReconcileDisplayChange is a no-op when borderless bounds already match active monitor");

    check(FullScreenSwitcher::ToggleWindow(fullChild),
        "Round 25 exit fullscreen back to windowed mode before stranded-monitor test");
    SetWindowPos(fullWrapper, nullptr, -45000, -45000, 640, 480, SWP_NOZORDER | SWP_NOACTIVATE);
    check(FullScreenSwitcher::ReconcileDisplayChange(fullWrapper),
        "Round 25 ReconcileDisplayChange rescues a windowed game stranded off all monitors after monitor unplug");
    RECT rescuedRect{};
    GetWindowRect(fullWrapper, &rescuedRect);
    check(MonitorFromRect(&rescuedRect, MONITOR_DEFAULTTONULL) != nullptr &&
        (rescuedRect.right - rescuedRect.left) == 640 &&
        (rescuedRect.bottom - rescuedRect.top) == 480 &&
        (GetWindowLongPtrW(fullWrapper, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
        "Round 25 ReconcileDisplayChange preserves windowed style and dimensions when pulling window back on-screen");

    // Review fix: Toggle after display rect shift before reconcile must still restore original WS_OVERLAPPEDWINDOW style
    check(FullScreenSwitcher::EnsureFullscreen(fullChild),
        "Review setup enters borderless fullscreen before simulating pre-reconcile display shift");
    SetWindowPos(fullWrapper, nullptr, monitor.rcMonitor.left + 40, monitor.rcMonitor.top + 30, 800, 600, SWP_NOZORDER | SWP_NOACTIVATE);
    check(FullScreenSwitcher::ToggleWindow(fullChild) && (GetWindowLongPtrW(fullWrapper, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
        "Review fix: ToggleWindow after display shift before reconcile restores original WS_CAPTION windowed style instead of overwriting it");

    // Round 27 (NC-07): EnsureFullscreen after display/DPI rect shift or useWorkArea change re-snaps instead of exiting fullscreen
    check(FullScreenSwitcher::EnsureFullscreen(fullChild),
        "Round 27 NC-07 setup enters borderless fullscreen");
    SetWindowPos(fullWrapper, nullptr, monitor.rcMonitor.left + 40, monitor.rcMonitor.top + 30, 800, 600, SWP_NOZORDER | SWP_NOACTIVATE);
    check(FullScreenSwitcher::EnsureFullscreen(fullChild),
        "Round 27 NC-07 EnsureFullscreen succeeds after simulated display/DPI rect shift");
    RECT resnappedFull{}, resnappedChild{};
    GetWindowRect(fullWrapper, &resnappedFull);
    GetClientRect(fullChild, &resnappedChild);
    check(FullScreenSwitcher::g_windowState.fullscreen &&
        !(GetWindowLongPtrW(fullWrapper, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) &&
        EqualRect(&resnappedFull, &expectedFull) &&
        resnappedChild.right == (expectedFull.right - expectedFull.left) &&
        resnappedChild.bottom == (expectedFull.bottom - expectedFull.top),
        "Round 27 NC-07 EnsureFullscreen re-snaps fullscreen wrapper and child instead of toggling back to windowed mode");
    FullScreenSwitcher::g_settings.useWorkArea = true;
    check(FullScreenSwitcher::EnsureFullscreen(fullChild),
        "Round 27 NC-07 EnsureFullscreen succeeds after switching useWorkArea while already fullscreen");
    RECT resnappedWork{}; GetWindowRect(fullWrapper, &resnappedWork);
    check(FullScreenSwitcher::g_windowState.fullscreen &&
        !(GetWindowLongPtrW(fullWrapper, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) &&
        EqualRect(&resnappedWork, &monitor.rcWork),
        "Round 27 NC-07 EnsureFullscreen aligns to monitor work area without exiting fullscreen");
    FullScreenSwitcher::g_settings.useWorkArea = false;
    check(FullScreenSwitcher::ToggleWindow(fullChild) && (GetWindowLongPtrW(fullWrapper, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
        "Round 27 NC-07 manual ToggleWindow after EnsureFullscreen re-snap still restores original windowed style");

    // Review fix: Mode 3 (4:3 borderless) stranded off-monitor is rescued back on-screen
    GameWindowLayout ratioLayout{}; ratioLayout.mode = 3;
    check(FullScreenSwitcher::ApplyStartup(fullWrapper, ratioLayout),
        "Review setup applies 4:3 borderless startup mode");
    SetWindowPos(fullWrapper, nullptr, -45000, -45000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    check(FullScreenSwitcher::ReconcileDisplayChange(fullWrapper),
        "Review fix: ReconcileDisplayChange rescues stranded 4:3 borderless (mode 3) window back onto active monitor");
    RECT rescuedMode3{}; GetWindowRect(fullWrapper, &rescuedMode3);
    check(MonitorFromRect(&rescuedMode3, MONITOR_DEFAULTTONULL) != nullptr,
        "Review fix: rescued mode 3 window intersects an active monitor");

    // Review fix: Reload() uses separate g_settingsLock so it never fails when g_toggleLock is contended by window moves
    AcquireSRWLockExclusive(&FullScreenSwitcher::g_toggleLock);
    auto contendedSettings = FullScreenSwitcher::ReadSettingsSnapshot();
    const bool reloadUnblocked = FullScreenSwitcher::Reload(contendedSettings);
    ReleaseSRWLockExclusive(&FullScreenSwitcher::g_toggleLock);
    check(reloadUnblocked, "Review fix: FullScreenSwitcher::Reload succeeds without contention even while g_toggleLock is held");

    check(FullScreenSwitcher::FindWrappedChild(fullWrapper) == fullChild &&
        FullScreenSwitcher::FindWrappedChild(fullWrapper) == fullChild &&
        FullScreenSwitcher::GameWindow(fullWrapper),
        "PC-12 FindWrappedChild caches verified wrapper child and recognizes visible wrapper");
    DestroyWindow(fullChild);
    check(FullScreenSwitcher::FindWrappedChild(fullWrapper) == nullptr &&
        FullScreenSwitcher::g_cachedWrappedChild.load(std::memory_order_acquire) == nullptr,
        "PC-12 destroying wrapped child invalidates cached wrapper child lookup");

    DestroyWindow(fullWrapper);
    UnregisterClassW(childWc.lpszClassName,wc.hInstance);
    UnregisterClassW(wrapperWc.lpszClassName,wc.hInstance);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    const auto revision=FullScreenSwitcher::g_settingsVersion.load();
    auto live=FullScreenSwitcher::g_settings;live.shortcut="F12";live.useWorkArea=!live.useWorkArea;live.windowedPercent=60;
    check(FullScreenSwitcher::Reload(live)&&FullScreenSwitcher::g_settings.shortcut=="F12"&&FullScreenSwitcher::g_settings.windowedPercent==60&&FullScreenSwitcher::g_settingsVersion.load()==revision+1,"fullscreen hotkey work-area checkbox and return size update through the existing shared owner");
    check(FullScreenSwitcher::Reload(live)&&FullScreenSwitcher::g_settingsVersion.load()==revision+1,"unchanged fullscreen settings do not cancel a held shortcut on an unrelated save");
    FullScreenSwitcher::g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE worker = CreateThread(nullptr, 0, FullScreenSwitcher::Worker, nullptr, 0, nullptr);
    FullScreenSwitcher::RequestStop();
    check(worker && WaitForSingleObject(worker, 2000) == WAIT_OBJECT_0,
        "stop event shuts down worker without forced termination or loader-lock waits");
    if (worker) CloseHandle(worker);
    CloseHandle(FullScreenSwitcher::g_stop); FullScreenSwitcher::g_stop = nullptr;
    return failures ? 1 : 0;
}

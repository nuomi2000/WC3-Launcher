#include "GameOptCore.h"
#include "LoaderWinUtils.h"
#include <atomic>
#include <iostream>

#pragma comment(lib, "User32.lib")

namespace {
std::atomic<DWORD> gameStatus{0};
std::atomic<DWORD> gameThreadId{0};
std::atomic<bool> pendingLeftBar{false};
std::atomic<bool> pendingRightBar{false};
std::atomic<HWND> gameWindowCache{nullptr};
} // namespace

int (__fastcall* orgSetGameStatus)(DWORD* ecx, DWORD edx, DWORD status) = nullptr;
int (__fastcall* orgSetCmdToQueue)(DWORD ecx, DWORD edx, DWORD a3, DWORD a4, DWORD a5) = nullptr;

namespace {
void DrainPendingHpBarOnMainThread() {
    if (!ShowHPBar::s_active.load(std::memory_order_acquire) ||
        gameStatus.load(std::memory_order_acquire) != 4 ||
        !orgSetCmdToQueue) {
        return;
    }
    if (!GetConfig()->m_showHpBar) {
        pendingLeftBar.store(false, std::memory_order_release);
        pendingRightBar.store(false, std::memory_order_release);
        return;
    }
    const DWORD ownerTid = gameThreadId.load(std::memory_order_acquire);
    if (!ownerTid || GetCurrentThreadId() != ownerTid) return;

    static thread_local bool s_draining = false;
    if (s_draining) return;
    s_draining = true;
    const bool wantLeft = pendingLeftBar.exchange(false, std::memory_order_acq_rel);
    const bool wantRight = pendingRightBar.exchange(false, std::memory_order_acq_rel);
    if (wantLeft && !System::IsKeyDown(VK_OEM_4)) orgSetCmdToQueue(7, 274, 0, 0, 0);
    if (wantRight && !System::IsKeyDown(VK_OEM_6)) orgSetCmdToQueue(7, 275, 0, 0, 0);
    s_draining = false;
}

LRESULT CALLBACK HpBarMessageHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) DrainPendingHpBarOnMainThread();
    return CallNextHookEx(nullptr, code, wParam, lParam);
}
} // namespace

int __fastcall SetGameStatus(DWORD* ecx, DWORD edx, DWORD status) {
    const int ret = orgSetGameStatus(ecx, edx, status);
    if (ecx) {
        gameThreadId.store(GetCurrentThreadId(), std::memory_order_release);
        gameStatus.store(ecx[156], std::memory_order_release);
    }
    return ret;
}

int __fastcall SetCmdToQueue(DWORD ecx, DWORD edx, DWORD a3, DWORD a4, DWORD a5) {
    if (!gameThreadId.load(std::memory_order_relaxed)) {
        gameThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    }
    DrainPendingHpBarOnMainThread();
    if (ShowHPBar::s_active.load(std::memory_order_acquire) &&
        gameStatus.load(std::memory_order_acquire) == 4 &&
        GetConfig()->m_showHpBar && (edx == 274 || edx == 275)) {
        if (ecx == 7 || ecx == 28) return orgSetCmdToQueue(8, edx, a3, a4, a5);
        if (ecx == 8 || ecx == 27) return orgSetCmdToQueue(7, edx, a3, a4, a5);
    }
    return orgSetCmdToQueue(ecx, edx, a3, a4, a5);
}

DWORD __stdcall ShowBar(LPVOID lpThreadParameter) {
    HANDLE stop = static_cast<HANDLE>(lpThreadParameter);
    HHOOK msgHook = nullptr;
    DWORD hookedTid = 0;
    while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
        if (ShowHPBar::s_active.load(std::memory_order_acquire) &&
            GetConfig()->m_showHpBar &&
            gameStatus.load(std::memory_order_acquire) == 4) {
            HWND hwnd = gameWindowCache.load(std::memory_order_relaxed);
            DWORD winTid = 0;
            if (!LoaderWinUtils::IsCurrentProcessWindow(hwnd, &winTid)) {
                hwnd = LoaderWinUtils::FindWarcraftProcessWindow(GetCurrentProcessId(), false, &winTid);
                gameWindowCache.store(hwnd, std::memory_order_relaxed);
            }

            DWORD targetTid = gameThreadId.load(std::memory_order_acquire);
            if (!targetTid && winTid) {
                targetTid = winTid;
                gameThreadId.store(targetTid, std::memory_order_release);
            }
            if (targetTid && (targetTid != hookedTid || !msgHook)) {
                if (msgHook) { UnhookWindowsHookEx(msgHook); msgHook = nullptr; }
                msgHook = SetWindowsHookExW(WH_GETMESSAGE, HpBarMessageHook, nullptr, targetTid);
                hookedTid = msgHook ? targetTid : 0;
            }

            const bool queueLeft = !System::IsKeyDown(VK_OEM_4);
            const bool queueRight = !System::IsKeyDown(VK_OEM_6);
            if (queueLeft) pendingLeftBar.store(true, std::memory_order_release);
            if (queueRight) pendingRightBar.store(true, std::memory_order_release);
            if ((queueLeft || queueRight) && targetTid) {
                if (hwnd) PostMessageW(hwnd, WM_NULL, 0, 0);
                else PostThreadMessageW(targetTid, WM_NULL, 0, 0);
            }
        }
        if (WaitForSingleObject(stop, 1000) != WAIT_TIMEOUT) break;
    }
    pendingLeftBar.store(false, std::memory_order_release);
    pendingRightBar.store(false, std::memory_order_release);
    if (msgHook) UnhookWindowsHookEx(msgHook);
    return 0;
}

void ShowHPBar::Start() {
    if (thread && statusHook && commandHook) {
        m_startFailed = false;
        return;
    }
    m_startFailed = false;
    if (!GetConfig()->m_showHpBar || GetGameInstance()->GetGameVersion() != Version::v120e) return;

    m_startFailed = true;
    const DWORD gameDllBase = GetGameInstance()->GetGameDllBase();
    const DWORD war3Base = reinterpret_cast<DWORD>(GetModuleHandleW(nullptr));
    if (!gameDllBase || !war3Base) return;
    const DWORD setGameStatusAddr = gameDllBase + 0x283B60;
    BYTE pattern[] = {0x55, 0x8B, 0xEC, 0xA1, 0x80, 0xCB, 0x45, 0x00, 0x83, 0xF8, 0x0F, 0x56, 0x57, 0x75, 0x04};
    const DWORD setCmdToQueueAddr = GetGameInstance()->SearchPatterns(pattern, 15, war3Base + 0x10000, war3Base + 0x50000);
    if (!setGameStatusAddr || !setCmdToQueueAddr) return;

    if (!stopEvent) {
        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent) return;
    } else {
        ResetEvent(stopEvent);
    }
    gameStatus.store(0, std::memory_order_relaxed);
    gameThreadId.store(0, std::memory_order_relaxed);
    pendingLeftBar.store(false, std::memory_order_relaxed);
    pendingRightBar.store(false, std::memory_order_relaxed);
    gameWindowCache.store(nullptr, std::memory_order_relaxed);
    ShowHPBar::s_active.store(true, std::memory_order_release);
    try {
        if (!statusHook) {
            Game::InlineHook(reinterpret_cast<void*>(setGameStatusAddr), SetGameStatus, reinterpret_cast<void*&>(orgSetGameStatus));
            statusHook = true;
        }
        if (!commandHook) {
            Game::InlineHook(reinterpret_cast<void*>(setCmdToQueueAddr), SetCmdToQueue, reinterpret_cast<void*&>(orgSetCmdToQueue));
            commandHook = true;
        }
        if (!thread) {
            thread = CreateThread(nullptr, 0, ShowBar, stopEvent, 0, nullptr);
            if (!thread) { Stop(); return; }
        }
        m_startFailed = false;
    } catch (const std::exception& error) {
        Stop();
        std::cerr << "ShowHPBar disabled after hook installation failure: " << error.what() << '\n';
    }
}

void ShowHPBar::Stop() {
    ShowHPBar::s_active.store(false, std::memory_order_release);
    pendingLeftBar.store(false, std::memory_order_release);
    pendingRightBar.store(false, std::memory_order_release);
    if (thread) {
        SetEvent(stopEvent);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
        thread = nullptr;
    }
    if (commandHook && Game::TryDetachHook(reinterpret_cast<void*&>(orgSetCmdToQueue), SetCmdToQueue)) commandHook = false;
    if (statusHook && Game::TryDetachHook(reinterpret_cast<void*&>(orgSetGameStatus), SetGameStatus)) statusHook = false;
    if (stopEvent) { CloseHandle(stopEvent); stopEvent = nullptr; }
    gameStatus.store(0, std::memory_order_relaxed);
    gameThreadId.store(0, std::memory_order_relaxed);
    gameWindowCache.store(nullptr, std::memory_order_relaxed);
}

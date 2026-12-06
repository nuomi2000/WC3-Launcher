#include <Windows.h>
#include <iostream>
#include <stdexcept>
#include "../../dllloader/dllloader/GameOptCore.h"

static int workers = 0, attached = 0, detached = 0;
static DWORD signature = 0;
static bool failCommand = false, failWorker = false;
static HANDLE WINAPI FakeCreateThread(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD) {
    ++workers;
    return failWorker ? nullptr : reinterpret_cast<HANDLE>(1);
}
static DWORD WINAPI FakeWait(HANDLE handle, DWORD timeout) {
    return handle == reinterpret_cast<HANDLE>(1) ? WAIT_OBJECT_0 : WaitForSingleObject(handle, timeout);
}
static BOOL WINAPI FakeClose(HANDLE handle) {
    return handle == reinterpret_cast<HANDLE>(1) ? TRUE : CloseHandle(handle);
}
// Capture scheduling without running a game callback or any production worker.
#define CreateThread FakeCreateThread
#define WaitForSingleObject FakeWait
#define CloseHandle FakeClose
#include "../../dllloader/dllloader/GameOptShowHpBar.cpp"
#undef CreateThread
#undef WaitForSingleObject
#undef CloseHandle

Game::Game() {}
Game::~Game() {}
Game* GetGameInstance() { static Game value; return &value; }
Version Game::GetGameVersion() { return Version::v120e; }
DWORD Game::GetGameDllBase() { return 0x6F000000; }
DWORD Game::SearchPatterns(void*, DWORD, DWORD, DWORD) { return signature; }
static int __fastcall FakeStatus(DWORD*, DWORD, DWORD) { return 0; }
static int __fastcall FakeCommand(DWORD, DWORD, DWORD, DWORD, DWORD) { return 0; }
void Game::InlineHook(void* target, void* hook, void*& callback) {
    if (!target) return;
    callback = hook == reinterpret_cast<void*>(SetGameStatus) ? reinterpret_cast<void*>(FakeStatus) : reinterpret_cast<void*>(FakeCommand);
    if (hook == reinterpret_cast<void*>(SetCmdToQueue) && failCommand) throw std::runtime_error("fixture attach failure");
    ++attached;
}
void Game::DetachHook(void*, void*) { ++detached; }
bool Game::TryDetachHook(void*&, void*) { ++detached; return true; }
Config::Config() { m_showHpBar = true; }
Config::~Config() {}
Config* GetConfig() { static Config value; return &value; }

int main() {
    int failures = 0;
    auto check = [&](bool passed, const char* name) { std::cout << (passed ? "PASS " : "FAIL ") << name << '\n'; if (!passed) ++failures; };
    ShowHPBar missing;
    missing.Start();
    check(workers == 0 && attached == 0, "N2 missing 1.20e command signature starts no worker and installs no partial status hook");
    if (workers || attached) return 1;
    signature = 0x12345678;
    failCommand = true;
    ShowHPBar failed;
    bool threw = false;
    try { failed.Start(); } catch (std::exception&) { threw = true; }
    check(!threw && workers == 0 && detached == 1, "N2 second-hook failure rolls back the first hook and starts no worker");
    failCommand = false;
    attached = detached = 0; failWorker = true;
    ShowHPBar noThread; noThread.Start();
    check(attached == 2 && detached == 2, "N2 failed worker creation rolls back both installed hooks");
    attached = detached = workers = 0; failWorker = false;
    ShowHPBar working; working.Start(); working.Start();
    check(attached == 2 && workers == 1 && ShowHPBar::s_active.load(), "N2 successful startup installs both callbacks before one worker and ignores duplicate startup");
    working.RequestStop();
    check(!ShowHPBar::s_active.load() && detached == 0, "Round 9 RequestStop clears active flag and signals stopEvent without blocking or detaching hooks under loader lock");
    working.Stop(); working.Stop();
    check(detached == 2, "N2 stop joins the worker and detaches both hooks once");
    return failures ? 1 : 0;
}

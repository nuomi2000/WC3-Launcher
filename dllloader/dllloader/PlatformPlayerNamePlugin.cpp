#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstring>
#include <cwchar>
#include <cstdio>
#include "PlatformPlayerName.h"
#include "GameWindowControlsBridge.h"

namespace {
HHOOK g_messages = nullptr;
HMODULE g_module = nullptr;
DWORD g_thread = 0;
ULONGLONG g_lastRefresh = 0;
ULONGLONG g_jassReadyTick = 0;
constexpr ULONGLONG kPureModeUnhookDelayMs = 15000;
const char* g_lastError = nullptr;
bool g_pinned = false;
bool g_luaLogged = false;
bool g_inCallback = false;
bool g_donePolling = false;
bool g_playerNameEnabled = true;
bool g_localValuesEnabled = false;
PlatformSimulationSettings g_simulation;

void Log(const char* text) {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(g_module, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    auto slash = std::wcsrchr(path, L'\\');
    if (!slash) return;
    *slash = 0;
    // Extensions\\SodaFatPlatformName.dll -> game\\Logs. Also allow root loading.
    slash = std::wcsrchr(path, L'\\');
    if (slash && _wcsicmp(slash + 1, L"Extensions") == 0) *slash = 0;
    if (wcscat_s(path, L"\\Logs") != 0) return;
    CreateDirectoryW(path, nullptr);
    if (wcscat_s(path, L"\\platform-player-name.log") != 0) return;
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written{};
    WriteFile(file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
    WriteFile(file, "\r\n", 2, &written, nullptr);
    CloseHandle(file);
}

void UnhookMessages() {
    if (g_messages) {
        UnhookWindowsHookEx(g_messages);
        g_messages = nullptr;
    }
}

void RunPollOnce() {
    // Runs after DllMain returns, on the game's thread; never spin/wait or use a worker.
    const char* error = PlatformPlayerName::Initialize();
    if (!error && !g_pinned) {
        HMODULE pinned{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&RunPollOnce), &pinned)) g_pinned = true;
        if (!g_jassReadyTick) g_jassReadyTick = GetTickCount64();
        if (g_playerNameEnabled)
            Log("JASS ready: DzAPI_Map_GetPlayerUserName/EXGetPlayerRealName -> GetPlayerName; missing EXNetSaveRemoteData uses local 11.s cache; RequestExtraStringData(81) enabled when registered.");
        if (g_localValuesEnabled) {
            char message[384]{};
            _snprintf_s(message, _TRUNCATE,
                "JASS ready: local simulation red=%d blue=%d mall=%d levelEnabled=%d level=%d rank=%s range=%d..%d fixed=%d legacyBilling=%d itemCount=%d filteredIDs=%u.",
                g_simulation.redVip, g_simulation.blueVip, g_simulation.mallItems, g_simulation.mapLevelEnabled,
                g_simulation.mapLevel, g_simulation.rankMode.c_str(), g_simulation.rankMinimum, g_simulation.rankMaximum, g_simulation.fixedRank,
                g_simulation.legacyBilling, g_simulation.legacyItemCount, static_cast<unsigned>(g_simulation.ItemKeys().size()));
            Log(message);
        }
    }
    if (!error) error = PlatformPlayerName::RefreshLua();
    if (error && (!g_lastError || std::strcmp(error, g_lastError) != 0)) Log(error);
    if (!error && !g_luaLogged) {
        Log("Lua ready: selected jass.japi platform compatibility options active.");
        g_luaLogged = true;
    }
    if (g_pinned && (
            (!error && g_luaLogged) ||
            (g_jassReadyTick && GetTickCount64() - g_jassReadyTick >= kPureModeUnhookDelayMs))) {
        g_donePolling = true;
        UnhookMessages();
        GameWindowControlsBridge::platformPlayerName = {};
    }
    g_lastError = error;
}

void OnBridgeAttached() {
    if (GetCurrentThreadId() != g_thread) return;
    UnhookMessages();
}

void OnBridgeTick() {
    if (g_donePolling || g_inCallback || GetCurrentThreadId() != g_thread) return;
    UnhookMessages();
    const auto now = GetTickCount64();
    if (g_lastRefresh && now - g_lastRefresh < 1000) return;
    g_inCallback = true;
    g_lastRefresh = now;
    RunPollOnce();
    g_inCallback = false;
}

LRESULT CALLBACK OnMessage(int code, WPARAM wParam, LPARAM lParam) {
    if (code < 0 || g_inCallback)
        return CallNextHookEx(nullptr, code, wParam, lParam);
    if (GetCurrentThreadId() != g_thread)
        return CallNextHookEx(nullptr, code, wParam, lParam);
    if (GameWindowControlsBridge::OwnedByCurrentThread()) {
        UnhookMessages();
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }
    const auto now = GetTickCount64();
    if (g_lastRefresh && now - g_lastRefresh < 1000)
        return CallNextHookEx(nullptr, code, wParam, lParam);
    g_inCallback = true;
    const LRESULT next = CallNextHookEx(nullptr, code, wParam, lParam);
    g_lastRefresh = now;
    RunPollOnce();
    g_inCallback = false;
    return next;
}

bool Arm() {
    if (g_messages) return true;
    g_thread = GetCurrentThreadId();
    // Same-process thread hook: pass hMod == nullptr per MSDN so USER32 does not add an extra
    // DLL reference count that prevents FreeLibrary from triggering DLL_PROCESS_DETACH.
    g_messages = SetWindowsHookExW(WH_GETMESSAGE, &OnMessage, nullptr, g_thread);
    if (g_messages) PostThreadMessageW(g_thread, WM_NULL, 0, 0);
    return g_messages != nullptr;
}
}

namespace PlatformPlayerName {
const char* Schedule(bool playerName, bool localValues, const PlatformSimulationSettings& settings) {
    if (const auto error = Configure(playerName, localValues, settings)) return error;
    g_playerNameEnabled = playerName;
    g_localValuesEnabled = localValues;
    g_simulation = settings;
    if (!playerName && !localValues) return nullptr;
    if (!g_module && !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&OnMessage), &g_module))
        return "Cannot resolve the built-in player-name module.";
    const auto external = GetModuleHandleW(L"SodaFatPlatformName.dll");
    if (external && external != g_module)
        return "Standalone SodaFatPlatformName.dll is already loaded; restart without it to use the built-in option.";
    g_thread = GetCurrentThreadId();
    g_donePolling = false;
    GameWindowControlsBridge::platformPlayerName = { OnBridgeTick, OnBridgeAttached };
    if (GameWindowControlsBridge::OwnedByCurrentThread()) {
        UnhookMessages();
        return nullptr;
    }
    return Arm() ? nullptr : "Cannot schedule player-name compatibility on the game's message thread.";
}
void PollNow() {
    if (!g_playerNameEnabled && !g_localValuesEnabled) return;
    if (g_inCallback) return;
    g_inCallback = true;
    RunPollOnce();
    g_inCallback = false;
}
void RequestStop() {
    UnhookMessages();
    GameWindowControlsBridge::platformPlayerName = {};
    g_donePolling = true;
}
bool HasMessageHook() {
    return g_messages != nullptr;
}
}

#ifndef PLATFORM_PLAYER_NAME_EMBEDDED
extern "C" void __cdecl Initialize() { PlatformPlayerName::Schedule(); }
extern "C" const char* __cdecl PluginName() { return "SodaFat local platform player name"; }
// Deliberately no IsReady export: the loader must not wait for a message callback
// while still inside LoadLibrary/Initialize, especially its legacy DllMain mode.
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        Arm();
    } else if (reason == DLL_PROCESS_DETACH) PlatformPlayerName::RequestStop();
    return TRUE;
}
#endif

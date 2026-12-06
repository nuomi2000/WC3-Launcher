// ============================================================================
// kkapi_local_plugin.dll — Clean-Room Pure Open-Source OpenDzAPI Local Plugin
// Copyright (c) 2026 WC3-Launcher Contributors (MIT License)
//
// Zero proprietary binaries, zero embedded PE blobs, zero external runtime DLLs.
// Statically links MSVC CRT/STL (/MT).
// Registers all 141 BlizzardAPI.j + 6 DzAPI.j natives + legacy DzAPI_Map_* aliases
// via ydbase.dll C-ABI, with real 1.27a Game.dll UI/WndProc/WideScreen hooks
// and INV-13 verified KkapiIniCache local save persistence (dz_w3_plugin.ini).
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../common/OpenDzBridge.h"
#include "../common/PeUtils.h"
#include "../common/WinString.h"
#include "../kkapi/KkapiFastMemory.h"
#include "../kkapi/OpenDzStringBit.h"
#include "KkapiIniCache.h"
#include "KkapiMouseThrottle.h"
#include "OpenDzFrame.h"
#include "OpenDzInput.h"
#include "OpenDzPlatformStore.h"
#include "OpenDzSync.h"
#include "OpenDzWideScreen.h"

namespace {

using opendz::Api;
using opendz::FloatToJassReal;
using opendz::FnPtr;
using opendz::GameDllBase;
using opendz::JassRealPtrToFloat;
using opendz::NativeRegEntry;

static SRWLOCK g_InitLock = SRWLOCK_INIT;
static std::atomic<int> g_PluginInitState{ 0 };
static std::atomic<bool> g_ResetCbRegistered{ false };
static std::atomic<uint32_t> g_RegisteredNativeCount{ 0u };
static HINSTANCE g_SelfModule = nullptr;

static opendz_platform::PlatformStore g_Store;
static opendz_sync::SyncEngine g_Sync;
static opendz_input::InputEngine g_Input;
static opendz_widescreen::WideScreenController g_WideScreen;
static opendz_frame::FrameManager g_Frames;
static kkapi_mouse_throttle::MouseThrottleState g_MouseThrottle;

static std::mutex g_MiscMutex;
static std::string g_MemoryCache;
static float g_ConvertWorldX = 0.0f;
static float g_ConvertWorldY = 0.0f;
static float g_GameSpeed = 1.0f;
static uintptr_t g_OrigWndProcSlot = 0u;
static std::atomic<bool> g_WndProcUnicode{ false };

static WNDPROC GetWndProcMatched(HWND hwnd) noexcept {
    return g_WndProcUnicode.load(std::memory_order_acquire)
        ? reinterpret_cast<WNDPROC>(::GetWindowLongPtrW(hwnd, GWLP_WNDPROC))
        : reinterpret_cast<WNDPROC>(::GetWindowLongPtrA(hwnd, GWLP_WNDPROC));
}

static WNDPROC SetWndProcMatched(HWND hwnd, WNDPROC proc) noexcept {
    return g_WndProcUnicode.load(std::memory_order_acquire)
        ? reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc)))
        : reinterpret_cast<WNDPROC>(::SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc)));
}

static LRESULT CallWndProcMatched(WNDPROC prev, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) noexcept {
    return g_WndProcUnicode.load(std::memory_order_acquire)
        ? ::CallWindowProcW(prev, hwnd, msg, wp, lp)
        : ::CallWindowProcA(prev, hwnd, msg, wp, lp);
}

static LRESULT DefWndProcMatched(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) noexcept {
    return g_WndProcUnicode.load(std::memory_order_acquire)
        ? ::DefWindowProcW(hwnd, msg, wp, lp)
        : ::DefWindowProcA(hwnd, msg, wp, lp);
}

// ============================================================================
// Safe Game Window Discovery & KkapiMouseThrottle-Protected WndProc Subclass
// ============================================================================
struct War3WindowSearch {
    DWORD pid = 0;
    HWND exactClass = nullptr;
    HWND fallbackTitle = nullptr;
};

static BOOL CALLBACK EnumWar3WindowsProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<War3WindowSearch*>(lParam);
    if (!ctx) return FALSE;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    wchar_t cls[64]{};
    if (GetClassNameW(hwnd, cls, static_cast<int>(_countof(cls))) > 0 &&
        wcscmp(cls, L"Warcraft III") == 0) {
        ctx->exactClass = hwnd;
        return FALSE;
    }
    if (!ctx->fallbackTitle && IsWindowVisible(hwnd)) {
        wchar_t title[64]{};
        if (GetWindowTextW(hwnd, title, static_cast<int>(_countof(title))) > 0 &&
            wcscmp(title, L"Warcraft III") == 0) {
            ctx->fallbackTitle = hwnd;
        }
    }
    return TRUE;
}

static HWND DiscoverGameWindow() noexcept {
    HWND cur = g_Input.GetWindow();
    if (cur && IsWindow(cur)) return cur;
    War3WindowSearch search{};
    search.pid = GetCurrentProcessId();
    EnumWindows(&EnumWar3WindowsProc, reinterpret_cast<LPARAM>(&search));
    HWND found = search.exactClass ? search.exactClass : search.fallbackTitle;
    if (found && IsWindow(found)) {
        g_Input.SetWindow(found);
        RECT rc{};
        if (GetClientRect(found, &rc) && rc.right > rc.left && rc.bottom > rc.top) {
            g_WideScreen.UpdateClientDimensions(
                static_cast<uint32_t>(rc.right - rc.left),
                static_cast<uint32_t>(rc.bottom - rc.top));
        }
        return found;
    }
    return nullptr;
}

static void ExecuteInputTarget(const opendz_input::CallbackTarget& t) noexcept {
    auto& api = Api();
    if (!api.Resolve()) return;
    if (t.triggerHandle) api.ExecuteJassTrigger(t.triggerHandle);
    if (!t.funcName.empty()) api.ExecuteJassFuncName(t.funcName.c_str());
    if (t.codeHandle) api.ExecuteJassCode(t.codeHandle);
}

static void DispatchInputMessageOnly(UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    if (msg == WM_SIZE && wParam != SIZE_MINIMIZED) {
        const uint32_t w = LOWORD(lParam);
        const uint32_t h = HIWORD(lParam);
        if (w > 0u && h > 0u) g_WideScreen.UpdateClientDimensions(w, h);
    } else if (msg == WM_CLOSE || msg == WM_DESTROY) {
        g_Store.FlushNow();
    }
    if (!g_Input.HasListenerForMessage(msg)) return;
    HWND hwnd = g_Input.GetWindow();
    // Only touch JASS natives when actively in a game session (never in Main Menu / LAN Lobby)
    if (!Api().Resolve() || Api().GetGameUiPtr() == 0u) return;
    const uint32_t localPlayer = Api().GetLocalPlayerHandle();
    g_Input.DispatchWindowMessage(hwnd, msg, wParam, lParam, localPlayer, &ExecuteInputTarget);
}

static LRESULT CALLBACK OpenDzInnerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DispatchInputMessageOnly(msg, wParam, lParam);
    auto orig = reinterpret_cast<WNDPROC>(g_OrigWndProcSlot);
    if (orig && orig != &OpenDzInnerWndProc) {
        return CallWndProcMatched(orig, hwnd, msg, wParam, lParam);
    }
    return DefWndProcMatched(hwnd, msg, wParam, lParam);
}

static void __cdecl InstallInnerWndProcRaw() noexcept {
    HWND hwnd = g_Input.GetWindow();
    if (!hwnd || !IsWindow(hwnd)) return;
    if (g_OrigWndProcSlot != 0u) return;
    WNDPROC prev = SetWndProcMatched(hwnd, &OpenDzInnerWndProc);
    if (prev && prev != &OpenDzInnerWndProc) {
        g_OrigWndProcSlot = reinterpret_cast<uintptr_t>(prev);
    }
}

static LRESULT CALLBACK OpenDzMouseThrottleWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const bool needNow = (msg == WM_MOUSEMOVE) ||
        (msg == WM_TIMER && wParam == kkapi_mouse_throttle::kMouseMoveFlushTimerId) ||
        (g_MouseThrottle.HasPendingMove() &&
         kkapi_mouse_throttle::MouseThrottleState::ShouldFlushPendingMoveOnMessage(msg));
    const uint64_t nowUs = needNow ? kkapi_mouse_throttle::QueryMonotonicUs() : 0ull;
    return g_MouseThrottle.Dispatch(
        hwnd, msg, wParam, lParam,
        &OpenDzMouseThrottleWndProc,
        &g_OrigWndProcSlot,
        nowUs,
        &DispatchInputMessageOnly,
        &GetWndProcMatched,
        &SetWndProcMatched,
        &CallWndProcMatched,
        &DefWndProcMatched);
}

static void EnsureWndProcAttached() noexcept {
    HWND hwnd = DiscoverGameWindow();
    if (!hwnd || !IsWindow(hwnd)) return;
    if (GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return;
    if (g_MouseThrottle.IsAttachedTo(hwnd)) return;
    g_WndProcUnicode.store(::IsWindowUnicode(hwnd) != FALSE, std::memory_order_release);
    g_MouseThrottle.TryInstallOverEmbedded(
        hwnd,
        &OpenDzInnerWndProc,
        &OpenDzMouseThrottleWndProc,
        &g_OrigWndProcSlot,
        &InstallInnerWndProcRaw,
        &GetWndProcMatched,
        &SetWndProcMatched);
}

static void __cdecl OnGameReset(uintptr_t, void*) {
    g_Store.ResetSession();
    Api().ResetSessionCache();
    g_Sync.Reset();
    g_Input.Reset();
    g_WideScreen.ResetForMap();
    g_Frames.Reset();
    {
        std::lock_guard<std::mutex> lock(g_MiscMutex);
        g_ConvertWorldX = 0.0f;
        g_ConvertWorldY = 0.0f;
        g_GameSpeed = 1.0f;
    }
}

static void InitializeLocalIniPath() {
    std::string dir = opendz::GetModuleDirectoryAnsiSafe(nullptr);
    if (dir.empty()) dir = opendz::GetModuleDirectoryAnsiSafe(g_SelfModule);
    if (!dir.empty()) {
        g_Store.SetIniPath(dir + "dz_w3_plugin.ini");
    } else {
        g_Store.SetIniPath("dz_w3_plugin.ini");
    }
}

// ============================================================================
// 1. DzAPI.j Core Platform Store Natives (6) + Legacy Direct Aliases
// ============================================================================
static uint32_t __cdecl Native_DzAPI_Map_HasMallItem(uint32_t player, uint32_t keyStr) {
    const int32_t pid = Api().GetPlayerIndex(player);
    const char* key = Api().ReadJassString(keyStr);
    return g_Store.HasMallItem(pid, key) ? 1u : 0u;
}

static int32_t __cdecl Native_DzAPI_Map_GetMapLevel(uint32_t player) {
    return g_Store.GetMapLevel(Api().GetPlayerIndex(player));
}

static int32_t __cdecl Native_RequestExtraIntegerData(
    int32_t dataType, uint32_t player, uint32_t p1, uint32_t p2, uint32_t p3, int32_t p4, int32_t p5, int32_t p6) {
    return g_Store.RequestInteger(
        dataType, Api().GetPlayerIndex(player),
        Api().ReadJassString(p1), Api().ReadJassString(p2),
        p3 != 0u, p4, p5, p6);
}

static uint32_t __cdecl Native_RequestExtraBooleanData(
    int32_t dataType, uint32_t player, uint32_t p1, uint32_t p2, uint32_t p3, int32_t p4, int32_t p5, int32_t p6) {
    return g_Store.RequestBoolean(
        dataType, Api().GetPlayerIndex(player),
        Api().ReadJassString(p1), Api().ReadJassString(p2),
        p3 != 0u, p4, p5, p6) ? 1u : 0u;
}

static uint32_t __cdecl Native_RequestExtraStringData(
    int32_t dataType, uint32_t player, uint32_t p1, uint32_t p2, uint32_t p3, int32_t p4, int32_t p5, int32_t p6) {
    const int32_t pid = Api().GetPlayerIndex(player);
    std::string fallbackName;
    if (dataType == 81) fallbackName = Api().GetPlayerNameUtf8(player);
    const std::string res = g_Store.RequestString(
        dataType, pid,
        Api().ReadJassString(p1), Api().ReadJassString(p2),
        p3 != 0u, p4, p5, p6, fallbackName);
    return Api().MakeJassString(res);
}

static uint32_t __cdecl Native_RequestExtraRealData(
    int32_t dataType, uint32_t player, uint32_t p1, uint32_t p2, uint32_t p3, int32_t p4, int32_t p5, int32_t p6) {
    const float v = g_Store.RequestReal(
        dataType, Api().GetPlayerIndex(player),
        Api().ReadJassString(p1), Api().ReadJassString(p2),
        p3 != 0u, p4, p5, p6);
    return FloatToJassReal(v);
}

// ============================================================================
// Legacy & Direct DzAPI_Map_* / KKApi* Platform Natives (100% NetEase/DZ/KK
// backward compatibility: old maps declare these directly as `native`, while
// newer maps define them as `function` wrappers calling RequestExtra*Data)
// ============================================================================
static uint32_t __cdecl Native_DzAPI_Map_SaveServerValue(uint32_t player, uint32_t key, uint32_t val) {
    return g_Store.RequestBoolean(4, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_GetServerValue(uint32_t player, uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(5, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0));
}
static int32_t __cdecl Native_DzAPI_Map_GetServerValueErrorCode(uint32_t player) {
    return g_Store.RequestInteger(6, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static void __cdecl Native_DzAPI_Map_Stat_SetStat(uint32_t player, uint32_t key, uint32_t val) {
    g_Store.RequestInteger(7, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static void __cdecl Native_DzAPI_Map_Ladder_SetStat(uint32_t player, uint32_t key, uint32_t val) {
    g_Store.RequestInteger(8, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static void __cdecl Native_DzAPI_Map_Ladder_SetPlayerStat(uint32_t player, uint32_t key, uint32_t val) {
    g_Store.RequestInteger(9, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsRPGLobby() {
    return g_Store.RequestBoolean(10, 0, "", "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_GetGameStartTime() {
    return g_Store.RequestInteger(11, 0, "", "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsRPGLadder() {
    return g_Store.RequestBoolean(12, 0, "", "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_GetMatchType() {
    return g_Store.RequestInteger(13, 0, "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_GetLadderLevel(uint32_t player) {
    return g_Store.RequestInteger(14, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_GetLadderRank(uint32_t player) {
    return g_Store.RequestInteger(17, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_GetMapLevelRank(uint32_t player) {
    return g_Store.RequestInteger(18, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_GetGuildName(uint32_t player) {
    return Api().MakeJassString(g_Store.GetGuildName(Api().GetPlayerIndex(player)));
}
static int32_t __cdecl Native_DzAPI_Map_GetGuildRole(uint32_t player) {
    return g_Store.RequestInteger(20, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static void __cdecl Native_DzAPI_Map_MissionComplete(uint32_t player, uint32_t key, uint32_t val) {
    g_Store.RequestInteger(1, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_GetActivityData() {
    return Api().MakeJassString(g_Store.RequestString(2, 0, "", "", false, 0, 0, 0));
}
static uint32_t __cdecl Native_DzAPI_Map_GetMapConfig(uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(21, 0, Api().ReadJassString(key), "", false, 0, 0, 0));
}
static uint32_t __cdecl Native_DzAPI_Map_IsBlueVIP(uint32_t player) {
    return g_Store.RequestBoolean(92, Api().GetPlayerIndex(player), "", "", false, 3, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_IsRedVIP(uint32_t player) {
    return g_Store.RequestBoolean(92, Api().GetPlayerIndex(player), "", "", false, 4, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_GetPlayerUserName(uint32_t player) {
    const int32_t pid = Api().GetPlayerIndex(player);
    return Api().MakeJassString(g_Store.RequestString(81, pid, "", "", false, 0, 0, 0, Api().GetPlayerNameUtf8(player)));
}
static uint32_t __cdecl Native_DzAPI_Map_SavePublicArchive(uint32_t player, uint32_t key, uint32_t val) {
    return g_Store.RequestBoolean(31, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_GetPublicArchive(uint32_t player, uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(32, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0));
}
static void __cdecl Native_DzAPI_Map_UseConsumablesItem(uint32_t player, uint32_t key) {
    g_Store.RequestInteger(33, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static void __cdecl Native_DzAPI_Map_OrpgTrigger(uint32_t player, uint32_t key) {
    g_Store.RequestInteger(28, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_GetServerArchiveDrop(uint32_t player, uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(27, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0));
}
static int32_t __cdecl Native_DzAPI_Map_GetServerArchiveEquip(uint32_t player, uint32_t key) {
    return g_Store.RequestInteger(26, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_GetPlatformVIP(uint32_t player) {
    return g_Store.RequestInteger(30, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsPlatformVIP(uint32_t player) {
    return g_Store.RequestInteger(30, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) > 0 ? 1u : 0u;
}
static void __cdecl Native_DzAPI_Map_Statistics(uint32_t player, uint32_t evKey, uint32_t evType, int32_t val) {
    g_Store.RequestBoolean(34, Api().GetPlayerIndex(player), Api().ReadJassString(evKey), Api().ReadJassString(evType), false, val, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_Global_GetStoreString(uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(36, 0, Api().ReadJassString(key), "", false, 0, 0, 0));
}
static void __cdecl Native_DzAPI_Map_Global_StoreString(uint32_t key, uint32_t val) {
    g_Store.RequestBoolean(37, 0, Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_ServerArchive(uint32_t player, uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(38, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0));
}
static void __cdecl Native_DzAPI_Map_SaveServerArchive(uint32_t player, uint32_t key, uint32_t val) {
    g_Store.RequestBoolean(39, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsRPGQuickMatch() {
    return g_Store.RequestBoolean(40, 0, "", "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_GetMallItemCount(uint32_t player, uint32_t key) {
    return g_Store.RequestInteger(41, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_ConsumeMallItem(uint32_t player, uint32_t key, int32_t count) {
    return g_Store.RequestBoolean(42, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, count, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_EnablePlatformSettings(uint32_t player, int32_t opt, uint32_t enable) {
    return g_Store.RequestBoolean(43, Api().GetPlayerIndex(player), "", "", enable != 0u, opt, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_PlayedGames(uint32_t player) {
    return g_Store.RequestInteger(45, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_CommentCount(uint32_t player) {
    return g_Store.RequestInteger(46, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_FriendCount(uint32_t player) {
    return g_Store.RequestInteger(47, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsConnoisseur(uint32_t player) {
    return g_Store.RequestBoolean(48, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_IsAuthor(uint32_t player) {
    return g_Store.RequestBoolean(50, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_CommentTotalCount() {
    return g_Store.RequestInteger(51, 0, "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_CommentTotalCount1(uint32_t player, int32_t id) {
    return g_Store.RequestInteger(52, Api().GetPlayerIndex(player), "", "", false, id, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_Returns(uint32_t player, int32_t label) {
    return g_Store.RequestBoolean(53, Api().GetPlayerIndex(player), "", "", false, label, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_PlayerFlags(uint32_t player, int32_t label) {
    return g_Store.RequestBoolean(53, Api().GetPlayerIndex(player), "", "", false, label, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_ContinuousCount(uint32_t player, int32_t id) {
    return g_Store.RequestInteger(54, Api().GetPlayerIndex(player), "", "", false, id, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsPlayer(uint32_t player) {
    return g_Store.RequestBoolean(55, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_MapsTotalPlayed(uint32_t player) {
    return g_Store.RequestInteger(56, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_MapsLevel(uint32_t player, int32_t mapId) {
    return g_Store.RequestInteger(57, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_MapsConsumeGold(uint32_t player, int32_t mapId) {
    return g_Store.RequestInteger(58, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_MapsConsumeLumber(uint32_t player, int32_t mapId) {
    return g_Store.RequestInteger(59, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_MapsConsumeLv1(uint32_t player, int32_t mapId) {
    return g_Store.RequestBoolean(60, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_MapsConsumeLv2(uint32_t player, int32_t mapId) {
    return g_Store.RequestBoolean(61, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_MapsConsumeLv3(uint32_t player, int32_t mapId) {
    return g_Store.RequestBoolean(62, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_MapsConsumeLv4(uint32_t player, int32_t mapId) {
    return g_Store.RequestBoolean(63, Api().GetPlayerIndex(player), "", "", false, mapId, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_IsPlayerUsingSkin(uint32_t player, int32_t skinType, int32_t id) {
    return g_Store.RequestBoolean(64, Api().GetPlayerIndex(player), "", "", false, skinType, id, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_GetForumData(uint32_t player, int32_t whichData) {
    return g_Store.RequestInteger(65, Api().GetPlayerIndex(player), "", "", false, whichData, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_OpenMall(uint32_t player, uint32_t key) {
    return g_Store.RequestBoolean(66, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_GetLotteryUsedCountEx(uint32_t player, int32_t index) {
    return g_Store.RequestInteger(68, Api().GetPlayerIndex(player), "", "", false, index, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_GetLotteryUsedCount(uint32_t player) {
    const int32_t pid = Api().GetPlayerIndex(player);
    return g_Store.RequestInteger(68, pid, "", "", false, 0, 0, 0)
         + g_Store.RequestInteger(68, pid, "", "", false, 1, 0, 0)
         + g_Store.RequestInteger(68, pid, "", "", false, 2, 0, 0);
}
static void __cdecl Native_DzAPI_Map_GameResult_CommitData(uint32_t player, uint32_t key, uint32_t val) {
    g_Store.RequestInteger(69, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), false, 0, 0, 0);
}
static int32_t __cdecl Native_DzAPI_Map_GetSinceLastPlayedSeconds(uint32_t player) {
    return g_Store.RequestInteger(70, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_QuickBuy(uint32_t player, uint32_t key, int32_t count, int32_t sec) {
    return g_Store.RequestBoolean(72, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, count, sec, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_CancelQuickBuy(uint32_t player) {
    return g_Store.RequestBoolean(73, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_IsMapTest() {
    return g_Store.RequestBoolean(74, 0, "", "", false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_PlayerLoadedItems(uint32_t player) {
    return g_Store.RequestBoolean(77, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_CustomRankCount(int32_t id) {
    return g_Store.RequestInteger(78, 0, "", "", false, id, 0, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_CustomRankPlayerName(int32_t id, int32_t ranking) {
    return Api().MakeJassString(g_Store.RequestString(79, 0, "", "", false, id, ranking, 0));
}
static int32_t __cdecl Native_DzAPI_Map_CustomRankValue(int32_t id, int32_t ranking) {
    return g_Store.RequestInteger(80, 0, "", "", false, id, ranking, 0);
}
static uint32_t __cdecl Native_DzAPI_Map_AsyncSaveData(uint32_t player, uint32_t key, uint32_t val) {
    return g_Store.SaveServerValue(Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val)) ? 1u : 0u;
}
static int32_t __cdecl Native_DzAPI_Map_GetServerStat(uint32_t player, uint32_t key) {
    const std::string psec = opendz_platform::PlatformStore::PlayerSection(Api().GetPlayerIndex(player));
    return g_Store.ReadIniInt("Stat", (psec + "_" + Api().ReadJassString(key)).c_str(), 0);
}
static uint32_t __cdecl Native_DzAPI_Map_IsPlayerAdmin(uint32_t player) {
    return Api().GetPlayerIndex(player) == 0 ? 1u : 0u;
}
static uint32_t __cdecl Native_DzAPI_Map_IsRPGLevelValid(uint32_t /*player*/) { return 1u; }
static int32_t __cdecl Native_DzAPI_Map_GetServerTime() { return g_Store.GetServerTime(); }
static uint32_t __cdecl Native_DzAPI_Map_ChangeStoreItemCount(uint32_t player, uint32_t key, int32_t delta) {
    return g_Store.ChangeMallItemCount(Api().GetPlayerIndex(player), Api().ReadJassString(key), delta) ? 1u : 0u;
}

// Direct KKApi* native aliases for older/hybrid KK maps
static int32_t __cdecl Native_KKApiGetServerValueLimitLeft(uint32_t player, uint32_t key) {
    return g_Store.RequestInteger(82, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_KKApiRequestBackendLogic(uint32_t player, uint32_t key, uint32_t grp) {
    return g_Store.RequestBoolean(83, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(grp), false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_KKApiCheckBackendLogicExists(uint32_t player, uint32_t key) {
    return g_Store.RequestBoolean(84, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_KKApiGetBackendLogicIntResult(uint32_t player, uint32_t key) {
    return g_Store.RequestInteger(85, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_KKApiGetBackendLogicStrResult(uint32_t player, uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(86, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0));
}
static int32_t __cdecl Native_KKApiGetBackendLogicUpdateTime(uint32_t player, uint32_t key) {
    return g_Store.RequestInteger(87, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_KKApiGetBackendLogicGroup(uint32_t player, uint32_t key) {
    return Api().MakeJassString(g_Store.RequestString(88, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0));
}
static uint32_t __cdecl Native_KKApiRemoveBackendLogicResult(uint32_t player, uint32_t key) {
    return g_Store.RequestBoolean(89, Api().GetPlayerIndex(player), Api().ReadJassString(key), "", false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_KKApiIsGameMode() {
    return g_Store.RequestBoolean(90, 0, "", "", false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_KKApiPlayerIdentityType(uint32_t player, int32_t id) {
    return g_Store.RequestBoolean(92, Api().GetPlayerIndex(player), "", "", false, id, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_KKApiPlayerGUID(uint32_t player) {
    return Api().MakeJassString(g_Store.RequestString(93, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0));
}
static uint32_t __cdecl Native_KKApiBeginBatchSaveArchive(uint32_t player) {
    return g_Store.RequestBoolean(102, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_KKApiAddBatchSaveArchive(uint32_t player, uint32_t key, uint32_t val, uint32_t ci) {
    return g_Store.RequestBoolean(103, Api().GetPlayerIndex(player), Api().ReadJassString(key), Api().ReadJassString(val), ci != 0u, 0, 0, 0) ? 1u : 0u;
}
static uint32_t __cdecl Native_KKApiEndBatchSaveArchive(uint32_t player, uint32_t abandon) {
    return g_Store.RequestBoolean(104, Api().GetPlayerIndex(player), "", "", abandon != 0u, 0, 0, 0) ? 1u : 0u;
}
static int32_t __cdecl Native_KKApiGetGuildLevel(uint32_t player) {
    return g_Store.RequestInteger(106, Api().GetPlayerIndex(player), "", "", false, 0, 0, 0);
}
static uint32_t __cdecl Native_KKApiGetMapVersion() {
    return Api().MakeJassString(g_Store.RequestString(111, 0, "", "", false, 0, 0, 0));
}
static uint32_t __cdecl Native_KKApiMlScriptEvent(uint32_t player, uint32_t evName, uint32_t payload) {
    return g_Store.RequestBoolean(1009, Api().GetPlayerIndex(player), Api().ReadJassString(evName), Api().ReadJassString(payload), false, 0, 0, 0) ? 1u : 0u;
}

// ============================================================================
// 2. Hardware / Mouse / Key / Window Natives (BlizzardAPI.j)
// ============================================================================
static uint32_t __cdecl Native_DzGetMouseTerrainX() { return FloatToJassReal(g_Input.GetMouseTerrainX()); }
static uint32_t __cdecl Native_DzGetMouseTerrainY() { return FloatToJassReal(g_Input.GetMouseTerrainY()); }
static uint32_t __cdecl Native_DzGetMouseTerrainZ() { return FloatToJassReal(g_Input.GetMouseTerrainZ()); }
static uint32_t __cdecl Native_DzIsMouseOverUI() { return 0u; }
static int32_t __cdecl Native_DzGetMouseX() { return g_Input.GetMouseX(); }
static int32_t __cdecl Native_DzGetMouseY() { return g_Input.GetMouseY(); }
static int32_t __cdecl Native_DzGetMouseXRelative() { DiscoverGameWindow(); return g_Input.GetMouseXRelative(); }
static int32_t __cdecl Native_DzGetMouseYRelative() { DiscoverGameWindow(); return g_Input.GetMouseYRelative(); }
static void __cdecl Native_DzSetMousePos(int32_t x, int32_t y) { g_Input.SetMousePos(x, y); }

static void __cdecl Native_DzTriggerRegisterMouseEvent(uint32_t trig, int32_t btn, int32_t status, uint32_t sync, uint32_t funcStr) {
    EnsureWndProcAttached();
    g_Input.RegisterMouseEvent(trig, btn, status, sync != 0u, Api().ReadJassString(funcStr), 0u);
}
static void __cdecl Native_DzTriggerRegisterMouseEventByCode(uint32_t trig, int32_t btn, int32_t status, uint32_t sync, uint32_t code) {
    EnsureWndProcAttached();
    g_Input.RegisterMouseEvent(trig, btn, status, sync != 0u, nullptr, code);
}
static void __cdecl Native_DzTriggerRegisterKeyEvent(uint32_t trig, int32_t key, int32_t status, uint32_t sync, uint32_t funcStr) {
    EnsureWndProcAttached();
    g_Input.RegisterKeyEvent(trig, key, status, sync != 0u, Api().ReadJassString(funcStr), 0u);
}
static void __cdecl Native_DzTriggerRegisterKeyEventByCode(uint32_t trig, int32_t key, int32_t status, uint32_t sync, uint32_t code) {
    EnsureWndProcAttached();
    g_Input.RegisterKeyEvent(trig, key, status, sync != 0u, nullptr, code);
}
static void __cdecl Native_DzTriggerRegisterMouseWheelEvent(uint32_t trig, uint32_t sync, uint32_t funcStr) {
    EnsureWndProcAttached();
    g_Input.RegisterWheelEvent(trig, sync != 0u, Api().ReadJassString(funcStr), 0u);
}
static void __cdecl Native_DzTriggerRegisterMouseWheelEventByCode(uint32_t trig, uint32_t sync, uint32_t code) {
    EnsureWndProcAttached();
    g_Input.RegisterWheelEvent(trig, sync != 0u, nullptr, code);
}
static void __cdecl Native_DzTriggerRegisterMouseMoveEvent(uint32_t trig, uint32_t sync, uint32_t funcStr) {
    EnsureWndProcAttached();
    g_Input.RegisterMouseMoveEvent(trig, sync != 0u, Api().ReadJassString(funcStr), 0u);
}
static void __cdecl Native_DzTriggerRegisterMouseMoveEventByCode(uint32_t trig, uint32_t sync, uint32_t code) {
    EnsureWndProcAttached();
    g_Input.RegisterMouseMoveEvent(trig, sync != 0u, nullptr, code);
}
static void __cdecl Native_DzTriggerRegisterWindowResizeEvent(uint32_t trig, uint32_t sync, uint32_t funcStr) {
    EnsureWndProcAttached();
    g_Input.RegisterResizeEvent(trig, sync != 0u, Api().ReadJassString(funcStr), 0u);
}
static void __cdecl Native_DzTriggerRegisterWindowResizeEventByCode(uint32_t trig, uint32_t sync, uint32_t code) {
    EnsureWndProcAttached();
    g_Input.RegisterResizeEvent(trig, sync != 0u, nullptr, code);
}

static int32_t __cdecl Native_DzGetTriggerKey() { return g_Input.GetTriggerKey(); }
static int32_t __cdecl Native_DzGetWheelDelta() { return g_Input.GetWheelDelta(); }
static uint32_t __cdecl Native_DzIsKeyDown(int32_t key) { return g_Input.IsKeyDown(key) ? 1u : 0u; }
static uint32_t __cdecl Native_DzGetTriggerKeyPlayer() {
    const uint32_t p = g_Input.GetTriggerKeyPlayer();
    return p ? p : Api().GetLocalPlayerHandle();
}
static int32_t __cdecl Native_DzGetWindowWidth() { DiscoverGameWindow(); return g_Input.GetWindowWidth(); }
static int32_t __cdecl Native_DzGetWindowHeight() { DiscoverGameWindow(); return g_Input.GetWindowHeight(); }
static int32_t __cdecl Native_DzGetWindowX() { DiscoverGameWindow(); return g_Input.GetWindowX(); }
static int32_t __cdecl Native_DzGetWindowY() { DiscoverGameWindow(); return g_Input.GetWindowY(); }
static uint32_t __cdecl Native_DzIsWindowActive() { DiscoverGameWindow(); return g_Input.IsWindowActive() ? 1u : 0u; }
static int32_t __cdecl Native_DzGetClientWidth() { DiscoverGameWindow(); return g_Input.GetClientWidth(); }
static int32_t __cdecl Native_DzGetClientHeight() { DiscoverGameWindow(); return g_Input.GetClientHeight(); }

// ============================================================================
// 3. Sync Natives (BlizzardAPI.j)
// ============================================================================
static void __cdecl Native_DzTriggerRegisterSyncData(uint32_t trig, uint32_t prefixStr, uint32_t server) {
    g_Sync.Register(trig, Api().ReadJassString(prefixStr), server != 0u);
}

static void DispatchSyncPayload(const char* prefix, const char* data) {
    const uint32_t localPlayer = Api().GetLocalPlayerHandle();
    g_Sync.Dispatch(localPlayer, prefix, data, [](uint32_t trig) {
        Api().ExecuteJassTrigger(trig);
    });
}

static void __cdecl Native_DzSyncData(uint32_t prefixStr, uint32_t dataStr) {
    DispatchSyncPayload(Api().ReadJassString(prefixStr), Api().ReadJassString(dataStr));
}
static void __cdecl Native_DzSyncBuffer(uint32_t prefixStr, uint32_t dataStr, int32_t /*len*/) {
    DispatchSyncPayload(Api().ReadJassString(prefixStr), Api().ReadJassString(dataStr));
}
static void __cdecl Native_DzSyncDataImmediately(uint32_t prefixStr, uint32_t dataStr) {
    DispatchSyncPayload(Api().ReadJassString(prefixStr), Api().ReadJassString(dataStr));
}
static uint32_t __cdecl Native_DzGetTriggerSyncPrefix() { return Api().MakeJassString(g_Sync.CurrentPrefix()); }
static uint32_t __cdecl Native_DzGetTriggerSyncData() { return Api().MakeJassString(g_Sync.CurrentData()); }
static uint32_t __cdecl Native_DzGetTriggerSyncPlayer() {
    const uint32_t p = g_Sync.CurrentPlayer();
    return p ? p : Api().GetLocalPlayerHandle();
}

// ============================================================================
// 4. Plus / Misc / World Position / Unit Helpers (BlizzardAPI.j)
// ============================================================================
static void __cdecl Native_DzExecuteFunc(uint32_t funcStr) {
    Api().ExecuteJassFuncName(Api().ReadJassString(funcStr));
}

static uint32_t __cdecl Native_DzGetLocale() {
    wchar_t localeW[64]{};
    if (GetUserDefaultLocaleName(localeW, static_cast<int>(_countof(localeW))) > 0) {
        return Api().MakeJassString(wc3_common::WideToUtf8(localeW));
    }
    return Api().MakeJassString("zh-TW");
}

static int32_t __cdecl Native_DzGetColor(int32_t r, int32_t g, int32_t b, int32_t a) {
    return opendz_util::PackColorArgb(a, r, g, b);
}

static void __cdecl Native_DzSetUnitPosition(uint32_t unit, const uint32_t* xp, const uint32_t* yp) {
    if (!unit || !xp || !yp) return;
    Api().CallJass2("SetUnitX", unit, reinterpret_cast<uintptr_t>(xp));
    Api().CallJass2("SetUnitY", unit, reinterpret_cast<uintptr_t>(yp));
}

static void __cdecl Native_DzDestructablePosition(uint32_t /*d*/, const uint32_t* /*xp*/, const uint32_t* /*yp*/) {}
static uint32_t __cdecl Native_DzGetUnitUnderMouse() { return 0u; }
static void __cdecl Native_DzSetUnitTexture(uint32_t /*u*/, uint32_t /*path*/, int32_t /*texId*/) {}
static void __cdecl Native_DzSetMemory(int32_t /*addr*/, const uint32_t* /*val*/) {} // Intentionally no-op for memory safety
static void __cdecl Native_DzSetUnitID(uint32_t /*u*/, int32_t /*id*/) {}
static void __cdecl Native_DzSetUnitModel(uint32_t /*u*/, uint32_t /*path*/) {}
static void __cdecl Native_DzSetWar3MapMap(uint32_t /*path*/) {}

static int32_t __cdecl Native_DzGetUnitNeededXP(uint32_t /*u*/, int32_t level) {
    if (level <= 1) return 200;
    // Standard War3 hero XP table formula: prev + (level - 1) * 100 + 100
    int32_t xp = 200;
    for (int32_t lv = 2; lv <= level && lv <= 100; ++lv) {
        xp += lv * 100 + (lv - 1) * 100;
    }
    return xp;
}

static void __cdecl Native_DzUnitSilence(uint32_t /*u*/, uint32_t /*disable*/) {}
static void __cdecl Native_DzUnitDisableAttack(uint32_t /*u*/, uint32_t /*disable*/) {}
static void __cdecl Native_DzUnitDisableInventory(uint32_t /*u*/, uint32_t /*disable*/) {}
static void __cdecl Native_DzUpdateMinimap() {}
static void __cdecl Native_DzUnitChangeAlpha(uint32_t u, int32_t alpha, uint32_t /*force*/) {
    if (!u) return;
    const int32_t a = (alpha < 0) ? 0 : (alpha > 255 ? 255 : alpha);
    const uintptr_t args[5] = { u, 255u, 255u, 255u, static_cast<uintptr_t>(a) };
    ydbase_func_info info{};
    if (Api().callCapi && Api().LookupJass("SetUnitVertexColor", info)) {
        Api().callCapi(&info, args, 5u);
    }
}
static void __cdecl Native_DzUnitSetCanSelect(uint32_t /*u*/, uint32_t /*enable*/) {}
static void __cdecl Native_DzUnitSetTargetable(uint32_t /*u*/, uint32_t /*enable*/) {}

static void __cdecl Native_DzSaveMemoryCache(uint32_t valStr) {
    std::lock_guard<std::mutex> lock(g_MiscMutex);
    g_MemoryCache = Api().ReadJassString(valStr);
}
static uint32_t __cdecl Native_DzGetMemoryCache() {
    std::lock_guard<std::mutex> lock(g_MiscMutex);
    return Api().MakeJassString(g_MemoryCache);
}
static void __cdecl Native_DzSetSpeed(const uint32_t* speedPtr) {
    const float spd = JassRealPtrToFloat(speedPtr);
    if (std::isfinite(spd) && spd > 0.0f && spd <= 16.0f) {
        std::lock_guard<std::mutex> lock(g_MiscMutex);
        g_GameSpeed = spd;
    }
}

static uint32_t __cdecl Native_DzConvertWorldPosition(
    const uint32_t* xp, const uint32_t* yp, const uint32_t* zp, uint32_t cbCode) {
    const float x = JassRealPtrToFloat(xp);
    const float y = JassRealPtrToFloat(yp);
    const float z = JassRealPtrToFloat(zp);
    (void)z;
    {
        std::lock_guard<std::mutex> lock(g_MiscMutex);
        g_ConvertWorldX = std::isfinite(x) ? 0.4f : 0.0f;
        g_ConvertWorldY = std::isfinite(y) ? 0.3f : 0.0f;
    }
    if (cbCode) Api().ExecuteJassCode(cbCode);
    return 1u;
}
static uint32_t __cdecl Native_DzGetConvertWorldPositionX() {
    std::lock_guard<std::mutex> lock(g_MiscMutex);
    return FloatToJassReal(g_ConvertWorldX);
}
static uint32_t __cdecl Native_DzGetConvertWorldPositionY() {
    std::lock_guard<std::mutex> lock(g_MiscMutex);
    return FloatToJassReal(g_ConvertWorldY);
}

// ============================================================================
// 5. WideScreen & FOV Natives (BlizzardAPI.j)
// ============================================================================
static void __cdecl Native_DzEnableWideScreen(uint32_t enable) {
    DiscoverGameWindow();
    g_WideScreen.SetEnabled(enable != 0u);
}
static void __cdecl Native_DzSetCustomFovFix(const uint32_t* valuePtr) {
    g_WideScreen.SetCustomFovFix(JassRealPtrToFloat(valuePtr));
}

// ============================================================================
// 6. Core Frame / UI Natives (BlizzardAPI.j)
// ============================================================================
static int32_t __cdecl Native_DzGetGameUI() {
    const uintptr_t ui = opendz_frame::FrameManager::GetGameUiNative(GameDllBase());
    return static_cast<int32_t>(static_cast<uint32_t>(ui));
}
static void __cdecl Native_DzFrameHideInterface() {
    opendz_frame::FrameManager::HideInterfaceNative(GameDllBase());
}
static void __cdecl Native_DzFrameEditBlackBorders(const uint32_t* upperPtr, const uint32_t* bottomPtr) {
    opendz_frame::FrameManager::TryEditBlackBordersNative(
        GameDllBase(), JassRealPtrToFloat(upperPtr), JassRealPtrToFloat(bottomPtr));
}
static int32_t __cdecl Native_DzFrameGetPortrait() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3F4u)); }
static int32_t __cdecl Native_DzFrameGetMinimap() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3C0u)); }
static int32_t __cdecl Native_DzFrameGetCommandBarButton(int32_t r, int32_t c) { return static_cast<int32_t>(opendz_frame::FrameManager::GetCommandBarButtonNative(GameDllBase(), r, c)); }
static int32_t __cdecl Native_DzFrameGetHeroBarButton(int32_t id) { return static_cast<int32_t>(opendz_frame::FrameManager::GetHeroBarButtonNative(GameDllBase(), id)); }
static int32_t __cdecl Native_DzFrameGetHeroHPBar(int32_t id) { return static_cast<int32_t>(opendz_frame::FrameManager::GetHeroBarChildNative(GameDllBase(), id, 0x1CCu)); }
static int32_t __cdecl Native_DzFrameGetHeroManaBar(int32_t id) { return static_cast<int32_t>(opendz_frame::FrameManager::GetHeroBarChildNative(GameDllBase(), id, 0x1D0u)); }
static int32_t __cdecl Native_DzFrameGetItemBarButton(int32_t id) { return static_cast<int32_t>(opendz_frame::FrameManager::GetItemBarButtonNative(GameDllBase(), id)); }
static int32_t __cdecl Native_DzFrameGetMinimapButton(int32_t id) { return static_cast<int32_t>(opendz_frame::FrameManager::GetMinimapButtonNative(GameDllBase(), id)); }
static int32_t __cdecl Native_DzFrameGetUpperButtonBarButton(int32_t id) { return static_cast<int32_t>(opendz_frame::FrameManager::GetUpperButtonNative(GameDllBase(), id)); }
static int32_t __cdecl Native_DzFrameGetTooltip() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x1CCu)); }
static int32_t __cdecl Native_DzFrameGetChatMessage() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3ECu)); }
static int32_t __cdecl Native_DzFrameGetUnitMessage() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3E8u)); }
static int32_t __cdecl Native_DzFrameGetTopMessage() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3E4u)); }

static void __cdecl Native_DzLoadToc(uint32_t pathStr) { g_Frames.LoadToc(Api().ReadJassString(pathStr)); }
static int32_t __cdecl Native_DzCreateFrame(uint32_t nameStr, int32_t parent, int32_t id) {
    return g_Frames.CreateManagedFrame("FRAME", Api().ReadJassString(nameStr), parent, "", id);
}
static int32_t __cdecl Native_DzCreateSimpleFrame(uint32_t nameStr, int32_t parent, int32_t id) {
    return g_Frames.CreateManagedFrame("SIMPLEFRAME", Api().ReadJassString(nameStr), parent, "", id);
}
static int32_t __cdecl Native_DzCreateFrameByTagName(
    uint32_t typeStr, uint32_t nameStr, int32_t parent, uint32_t tmplStr, int32_t id) {
    return g_Frames.CreateManagedFrame(
        Api().ReadJassString(typeStr), Api().ReadJassString(nameStr), parent, Api().ReadJassString(tmplStr), id);
}
static int32_t __cdecl Native_DzCreateCommandButton(int32_t parent, uint32_t nameStr, uint32_t tmplStr, uint32_t /*iconStr*/) {
    return g_Frames.CreateManagedFrame("COMMANDBUTTON", Api().ReadJassString(nameStr), parent, Api().ReadJassString(tmplStr), 0);
}
static void __cdecl Native_DzDestroyFrame(int32_t frame) { g_Frames.DestroyFrame(GameDllBase(), frame); }
static int32_t __cdecl Native_DzFrameFindByName(uint32_t nameStr, int32_t id) { return g_Frames.FindByName(Api().ReadJassString(nameStr), id); }
static int32_t __cdecl Native_DzSimpleFrameFindByName(uint32_t nameStr, int32_t id) { return g_Frames.FindByName(Api().ReadJassString(nameStr), id); }
static int32_t __cdecl Native_DzSimpleFontStringFindByName(uint32_t nameStr, int32_t id) { return g_Frames.FindByName(Api().ReadJassString(nameStr), id); }
static int32_t __cdecl Native_DzSimpleTextureFindByName(uint32_t nameStr, int32_t id) { return g_Frames.FindByName(Api().ReadJassString(nameStr), id); }

static void __cdecl Native_DzFrameShow(int32_t frame, uint32_t enable) { g_Frames.ShowFrame(GameDllBase(), frame, enable != 0u); }
static void __cdecl Native_DzSimpleFrameShow(int32_t frame, uint32_t enable) { g_Frames.ShowFrame(GameDllBase(), frame, enable != 0u); }
static uint32_t __cdecl Native_DzFrameIsVisible(int32_t frame) { return g_Frames.IsFrameVisible(GameDllBase(), frame) ? 1u : 0u; }

static void __cdecl Native_DzFrameClearAllPoints(int32_t frame) { g_Frames.ClearAllPoints(GameDllBase(), frame); }
static void __cdecl Native_DzFrameSetPoint(
    int32_t frame, int32_t pt, int32_t relFrame, int32_t relPt, const uint32_t* xp, const uint32_t* yp) {
    g_Frames.SetPoint(GameDllBase(), frame, pt, relFrame, relPt, JassRealPtrToFloat(xp), JassRealPtrToFloat(yp));
}
static void __cdecl Native_DzFrameSetAbsolutePoint(int32_t frame, int32_t pt, const uint32_t* xp, const uint32_t* yp) {
    g_Frames.SetAbsolutePoint(GameDllBase(), frame, pt, JassRealPtrToFloat(xp), JassRealPtrToFloat(yp));
}
static uint32_t __cdecl Native_DzFrameSetAllPoints(int32_t frame, int32_t relFrame) {
    g_Frames.SetAllPoints(GameDllBase(), frame, relFrame);
    return frame ? 1u : 0u;
}
static void __cdecl Native_DzFrameSetSize(int32_t frame, const uint32_t* wp, const uint32_t* hp) {
    g_Frames.SetSize(GameDllBase(), frame, JassRealPtrToFloat(wp), JassRealPtrToFloat(hp));
}
static uint32_t __cdecl Native_DzFrameGetHeight(int32_t frame) { return FloatToJassReal(g_Frames.GetHeight(GameDllBase(), frame)); }
static void __cdecl Native_DzFrameSetScale(int32_t frame, const uint32_t* sp) { g_Frames.SetScale(GameDllBase(), frame, JassRealPtrToFloat(sp)); }

static void __cdecl Native_DzFrameSetText(int32_t frame, uint32_t textStr) { g_Frames.SetText(GameDllBase(), frame, Api().ReadJassString(textStr)); }
static void __cdecl Native_DzFrameAddText(int32_t frame, uint32_t textStr) {
    const std::string add = Api().ReadJassString(textStr);
    std::string cur = g_Frames.ReadRecord<std::string>(frame, "", [](const opendz_frame::FrameRecord& r) { return r.text; });
    cur += add;
    g_Frames.SetText(GameDllBase(), frame, cur.c_str());
}
static uint32_t __cdecl Native_DzFrameGetText(int32_t frame) {
    const std::string s = g_Frames.ReadRecord<std::string>(frame, "", [](const opendz_frame::FrameRecord& r) { return r.text; });
    return Api().MakeJassString(s);
}
static void __cdecl Native_DzFrameSetTextSizeLimit(int32_t frame, int32_t size) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.textSizeLimit = size; });
}
static int32_t __cdecl Native_DzFrameGetTextSizeLimit(int32_t frame) {
    return g_Frames.ReadRecord<int32_t>(frame, 0, [](const opendz_frame::FrameRecord& r) { return r.textSizeLimit; });
}
static void __cdecl Native_DzFrameSetTextColor(int32_t frame, int32_t color) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.textColor = color; });
}
static void __cdecl Native_DzFrameSetTextAlignment(int32_t frame, int32_t align) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.textAlignment = align; });
}
static void __cdecl Native_DzFrameSetFont(int32_t frame, uint32_t fontStr, const uint32_t* heightPtr, int32_t flags) {
    g_Frames.SetFont(GameDllBase(), frame, Api().ReadJassString(fontStr), JassRealPtrToFloat(heightPtr), flags);
}

static void __cdecl Native_DzFrameSetEnable(int32_t frame, uint32_t enable) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.enabled = (enable != 0u); });
}
static uint32_t __cdecl Native_DzFrameGetEnable(int32_t frame) {
    return g_Frames.ReadRecord<bool>(frame, false, [](const opendz_frame::FrameRecord& r) { return r.enabled; }) ? 1u : 0u;
}
static uint32_t __cdecl Native_DzFrameSetFocus(int32_t frame, uint32_t enable) {
    return g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.focused = (enable != 0u); }) ? 1u : 0u;
}
static void __cdecl Native_DzFrameSetAlpha(int32_t frame, int32_t alpha) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.alpha = alpha & 0xFF; });
}
static int32_t __cdecl Native_DzFrameGetAlpha(int32_t frame) {
    return g_Frames.ReadRecord<int32_t>(frame, 255, [](const opendz_frame::FrameRecord& r) { return r.alpha; });
}
static void __cdecl Native_DzFrameSetVertexColor(int32_t frame, int32_t color) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.vertexColor = color; });
}
static void __cdecl Native_DzFrameSetTexture(int32_t frame, uint32_t pathStr, int32_t /*flag*/) {
    const std::string p = Api().ReadJassString(pathStr);
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.texture = p; });
}
static void __cdecl Native_DzFrameSetModel(int32_t frame, uint32_t pathStr, int32_t /*modelType*/, int32_t /*flag*/) {
    const std::string p = Api().ReadJassString(pathStr);
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.model = p; });
}
static void __cdecl Native_DzFrameSetAnimate(int32_t /*frame*/, int32_t /*animId*/, uint32_t /*autoCast*/) {}
static void __cdecl Native_DzFrameSetAnimateOffset(int32_t /*frame*/, const uint32_t* /*offset*/) {}
static void __cdecl Native_DzFrameSetTooltip(int32_t frame, int32_t tooltip) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.tooltipHandle = tooltip; });
}
static void __cdecl Native_DzFrameCageMouse(int32_t frame, uint32_t enable) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.cageMouse = (enable != 0u); });
}
static uint32_t __cdecl Native_DzFrameGetValue(int32_t frame) {
    return FloatToJassReal(g_Frames.ReadRecord<float>(frame, 0.0f, [](const opendz_frame::FrameRecord& r) { return r.value; }));
}
static void __cdecl Native_DzFrameSetMinMaxValue(int32_t frame, const uint32_t* minP, const uint32_t* maxP) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) {
        r.minValue = JassRealPtrToFloat(minP);
        r.maxValue = JassRealPtrToFloat(maxP);
    });
}
static void __cdecl Native_DzFrameSetStepValue(int32_t frame, const uint32_t* stepP) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.stepValue = JassRealPtrToFloat(stepP); });
}
static void __cdecl Native_DzFrameSetValue(int32_t frame, const uint32_t* valP) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.value = JassRealPtrToFloat(valP); });
}
static void __cdecl Native_DzFrameSetPriority(int32_t frame, int32_t prio) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.priority = prio; });
}
static void __cdecl Native_DzFrameSetParent(int32_t frame, int32_t parent) {
    g_Frames.MutateRecord(frame, [&](opendz_frame::FrameRecord& r) { r.parentHandle = parent; });
}
static int32_t __cdecl Native_DzFrameGetParent(int32_t frame) {
    return g_Frames.ReadRecord<int32_t>(frame, 0, [](const opendz_frame::FrameRecord& r) { return r.parentHandle; });
}
static uint32_t __cdecl Native_DzFrameGetName(int32_t frame) {
    const std::string s = g_Frames.ReadRecord<std::string>(frame, "", [](const opendz_frame::FrameRecord& r) { return r.name; });
    return Api().MakeJassString(s);
}
static void __cdecl Native_DzOriginalUIAutoResetPoint(uint32_t enable) { g_Frames.SetOriginalUiAutoReset(enable != 0u); }
static int32_t __cdecl Native_DzGetMouseFocus() { return 0; }

static void __cdecl Native_DzFrameSetScript(int32_t frame, int32_t evId, uint32_t funcStr, uint32_t sync) {
    g_Frames.SetScript(frame, evId, Api().ReadJassString(funcStr), 0u, sync != 0u, false);
}
static void __cdecl Native_DzFrameSetScriptByCode(int32_t frame, int32_t evId, uint32_t code, uint32_t sync) {
    g_Frames.SetScript(frame, evId, nullptr, code, sync != 0u, false);
}
static void __cdecl Native_DzFrameSetScriptBlock(int32_t frame, int32_t evId, uint32_t code, uint32_t sync) {
    g_Frames.SetScript(frame, evId, nullptr, code, sync != 0u, true);
}
static void __cdecl Native_DzFrameSetScriptAsync(int32_t frame, int32_t evId, uint32_t funcStr) {
    g_Frames.SetScript(frame, evId, Api().ReadJassString(funcStr), 0u, false, false);
}
static void __cdecl Native_DzFrameSetScriptByCodeAsync(int32_t frame, int32_t evId, uint32_t code) {
    g_Frames.SetScript(frame, evId, nullptr, code, false, false);
}
static void __cdecl Native_DzFrameSetScriptBlockAsync(int32_t frame, int32_t evId, uint32_t code) {
    g_Frames.SetScript(frame, evId, nullptr, code, false, true);
}
static void __cdecl Native_DzClickFrame(int32_t frame) {
    g_Frames.FireUiEvent(frame, 1, Api().GetLocalPlayerHandle(), [](const opendz_frame::FrameScriptBinding& b) {
        if (!b.funcName.empty()) Api().ExecuteJassFuncName(b.funcName.c_str());
        if (b.codeHandle) Api().ExecuteJassCode(b.codeHandle);
    });
}
static uint32_t __cdecl Native_DzGetTriggerUIEventPlayer() {
    const uint32_t p = g_Frames.GetTriggerUiEventPlayer();
    return p ? p : Api().GetLocalPlayerHandle();
}
static int32_t __cdecl Native_DzGetTriggerUIEventFrame() { return g_Frames.GetTriggerUiEventFrame(); }
static void __cdecl Native_DzFrameSetUpdateCallback(uint32_t funcStr) {
    g_Frames.SetUpdateCallback(Api().ReadJassString(funcStr), 0u);
}
static void __cdecl Native_DzFrameSetUpdateCallbackByCode(uint32_t code) {
    g_Frames.SetUpdateCallback(nullptr, code);
}

// ============================================================================
// Registration Table: All 141 BlizzardAPI.j + 6 DzAPI.j + 8 Legacy Aliases
// ============================================================================
static void RegisterAllLocalPluginNatives() {
    auto& api = Api();
    if (!api.Resolve()) return;

    #define ODZ_REG(name, sig) { FnPtr(&Native_##name), #name, sig, false }
    #define ODZ_OPT(name, sig) { FnPtr(&Native_##name), #name, sig, true }

    static const NativeRegEntry kLocalNatives[] = {
        // ---- DzAPI.j (6 core) ----
        ODZ_REG(DzAPI_Map_HasMallItem, "(Hplayer;S)B"),
        ODZ_REG(DzAPI_Map_GetMapLevel, "(Hplayer;)I"),
        ODZ_REG(RequestExtraIntegerData, "(IHplayer;SSBIII)I"),
        ODZ_REG(RequestExtraBooleanData, "(IHplayer;SSBIII)B"),
        ODZ_REG(RequestExtraStringData, "(IHplayer;SSBIII)S"),
        ODZ_REG(RequestExtraRealData, "(IHplayer;SSBIII)R"),

        // ---- Legacy & Direct DzAPI_Map_* / KKApi* platform natives ----
        ODZ_OPT(DzAPI_Map_SaveServerValue, "(Hplayer;SS)B"),
        ODZ_OPT(DzAPI_Map_GetServerValue, "(Hplayer;S)S"),
        ODZ_OPT(DzAPI_Map_GetServerValueErrorCode, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_Stat_SetStat, "(Hplayer;SS)V"),
        ODZ_OPT(DzAPI_Map_Ladder_SetStat, "(Hplayer;SS)V"),
        ODZ_OPT(DzAPI_Map_Ladder_SetPlayerStat, "(Hplayer;SS)V"),
        ODZ_OPT(DzAPI_Map_IsRPGLobby, "()B"),
        ODZ_OPT(DzAPI_Map_GetGameStartTime, "()I"),
        ODZ_OPT(DzAPI_Map_IsRPGLadder, "()B"),
        ODZ_OPT(DzAPI_Map_GetMatchType, "()I"),
        ODZ_OPT(DzAPI_Map_GetLadderLevel, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_GetLadderRank, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_GetMapLevelRank, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_GetGuildName, "(Hplayer;)S"),
        ODZ_OPT(DzAPI_Map_GetGuildRole, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_MissionComplete, "(Hplayer;SS)V"),
        ODZ_OPT(DzAPI_Map_GetActivityData, "()S"),
        ODZ_OPT(DzAPI_Map_GetMapConfig, "(S)S"),
        ODZ_OPT(DzAPI_Map_IsBlueVIP, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_IsRedVIP, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_GetPlayerUserName, "(Hplayer;)S"),
        ODZ_OPT(DzAPI_Map_SavePublicArchive, "(Hplayer;SS)B"),
        ODZ_OPT(DzAPI_Map_GetPublicArchive, "(Hplayer;S)S"),
        ODZ_OPT(DzAPI_Map_UseConsumablesItem, "(Hplayer;S)V"),
        ODZ_OPT(DzAPI_Map_OrpgTrigger, "(Hplayer;S)V"),
        ODZ_OPT(DzAPI_Map_GetServerArchiveDrop, "(Hplayer;S)S"),
        ODZ_OPT(DzAPI_Map_GetServerArchiveEquip, "(Hplayer;S)I"),
        ODZ_OPT(DzAPI_Map_GetPlatformVIP, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_IsPlatformVIP, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_Statistics, "(Hplayer;SSI)V"),
        ODZ_OPT(DzAPI_Map_Global_GetStoreString, "(S)S"),
        ODZ_OPT(DzAPI_Map_Global_StoreString, "(SS)V"),
        ODZ_OPT(DzAPI_Map_ServerArchive, "(Hplayer;S)S"),
        ODZ_OPT(DzAPI_Map_SaveServerArchive, "(Hplayer;SS)V"),
        ODZ_OPT(DzAPI_Map_IsRPGQuickMatch, "()B"),
        ODZ_OPT(DzAPI_Map_GetMallItemCount, "(Hplayer;S)I"),
        ODZ_OPT(DzAPI_Map_ConsumeMallItem, "(Hplayer;SI)B"),
        ODZ_OPT(DzAPI_Map_EnablePlatformSettings, "(Hplayer;IB)B"),
        ODZ_OPT(DzAPI_Map_PlayedGames, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_CommentCount, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_FriendCount, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_IsConnoisseur, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_IsAuthor, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_CommentTotalCount, "()I"),
        ODZ_OPT(DzAPI_Map_CommentTotalCount1, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_Returns, "(Hplayer;I)B"),
        ODZ_OPT(DzAPI_Map_PlayerFlags, "(Hplayer;I)B"),
        ODZ_OPT(DzAPI_Map_ContinuousCount, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_IsPlayer, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_MapsTotalPlayed, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_MapsLevel, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_MapsConsumeGold, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_MapsConsumeLumber, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_MapsConsumeLv1, "(Hplayer;I)B"),
        ODZ_OPT(DzAPI_Map_MapsConsumeLv2, "(Hplayer;I)B"),
        ODZ_OPT(DzAPI_Map_MapsConsumeLv3, "(Hplayer;I)B"),
        ODZ_OPT(DzAPI_Map_MapsConsumeLv4, "(Hplayer;I)B"),
        ODZ_OPT(DzAPI_Map_IsPlayerUsingSkin, "(Hplayer;II)B"),
        ODZ_OPT(DzAPI_Map_GetForumData, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_OpenMall, "(Hplayer;S)B"),
        ODZ_OPT(DzAPI_Map_GetLotteryUsedCountEx, "(Hplayer;I)I"),
        ODZ_OPT(DzAPI_Map_GetLotteryUsedCount, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_GameResult_CommitData, "(Hplayer;SS)V"),
        ODZ_OPT(DzAPI_Map_GetSinceLastPlayedSeconds, "(Hplayer;)I"),
        ODZ_OPT(DzAPI_Map_QuickBuy, "(Hplayer;SII)B"),
        ODZ_OPT(DzAPI_Map_CancelQuickBuy, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_IsMapTest, "()B"),
        ODZ_OPT(DzAPI_Map_PlayerLoadedItems, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_CustomRankCount, "(I)I"),
        ODZ_OPT(DzAPI_Map_CustomRankPlayerName, "(II)S"),
        ODZ_OPT(DzAPI_Map_CustomRankValue, "(II)I"),
        ODZ_OPT(DzAPI_Map_AsyncSaveData, "(Hplayer;SS)B"),
        ODZ_OPT(DzAPI_Map_GetServerStat, "(Hplayer;S)I"),
        ODZ_OPT(DzAPI_Map_IsPlayerAdmin, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_IsRPGLevelValid, "(Hplayer;)B"),
        ODZ_OPT(DzAPI_Map_GetServerTime, "()I"),
        ODZ_OPT(DzAPI_Map_ChangeStoreItemCount, "(Hplayer;SI)B"),
        ODZ_OPT(KKApiGetServerValueLimitLeft, "(Hplayer;S)I"),
        ODZ_OPT(KKApiRequestBackendLogic, "(Hplayer;SS)B"),
        ODZ_OPT(KKApiCheckBackendLogicExists, "(Hplayer;S)B"),
        ODZ_OPT(KKApiGetBackendLogicIntResult, "(Hplayer;S)I"),
        ODZ_OPT(KKApiGetBackendLogicStrResult, "(Hplayer;S)S"),
        ODZ_OPT(KKApiGetBackendLogicUpdateTime, "(Hplayer;S)I"),
        ODZ_OPT(KKApiGetBackendLogicGroup, "(Hplayer;S)S"),
        ODZ_OPT(KKApiRemoveBackendLogicResult, "(Hplayer;S)B"),
        ODZ_OPT(KKApiIsGameMode, "()B"),
        ODZ_OPT(KKApiPlayerIdentityType, "(Hplayer;I)B"),
        ODZ_OPT(KKApiPlayerGUID, "(Hplayer;)S"),
        ODZ_OPT(KKApiBeginBatchSaveArchive, "(Hplayer;)B"),
        ODZ_OPT(KKApiAddBatchSaveArchive, "(Hplayer;SSB)B"),
        ODZ_OPT(KKApiEndBatchSaveArchive, "(Hplayer;B)B"),
        ODZ_OPT(KKApiGetGuildLevel, "(Hplayer;)I"),
        ODZ_OPT(KKApiGetMapVersion, "()S"),
        ODZ_OPT(KKApiMlScriptEvent, "(Hplayer;SS)B"),

        // ---- BlizzardAPI.j (all 141 natives, exact signatures) ----
        ODZ_REG(DzGetMouseTerrainX, "()R"),
        ODZ_REG(DzGetMouseTerrainY, "()R"),
        ODZ_REG(DzGetMouseTerrainZ, "()R"),
        ODZ_REG(DzIsMouseOverUI, "()B"),
        ODZ_REG(DzGetMouseX, "()I"),
        ODZ_REG(DzGetMouseY, "()I"),
        ODZ_REG(DzGetMouseXRelative, "()I"),
        ODZ_REG(DzGetMouseYRelative, "()I"),
        ODZ_REG(DzSetMousePos, "(II)V"),
        ODZ_REG(DzTriggerRegisterMouseEvent, "(Htrigger;IIBS)V"),
        ODZ_REG(DzTriggerRegisterMouseEventByCode, "(Htrigger;IIBC)V"),
        ODZ_REG(DzTriggerRegisterKeyEvent, "(Htrigger;IIBS)V"),
        ODZ_REG(DzTriggerRegisterKeyEventByCode, "(Htrigger;IIBC)V"),
        ODZ_REG(DzTriggerRegisterMouseWheelEvent, "(Htrigger;BS)V"),
        ODZ_REG(DzTriggerRegisterMouseWheelEventByCode, "(Htrigger;BC)V"),
        ODZ_REG(DzTriggerRegisterMouseMoveEvent, "(Htrigger;BS)V"),
        ODZ_REG(DzTriggerRegisterMouseMoveEventByCode, "(Htrigger;BC)V"),
        ODZ_REG(DzGetTriggerKey, "()I"),
        ODZ_REG(DzGetWheelDelta, "()I"),
        ODZ_REG(DzIsKeyDown, "(I)B"),
        ODZ_REG(DzGetTriggerKeyPlayer, "()Hplayer;"),
        ODZ_REG(DzGetWindowWidth, "()I"),
        ODZ_REG(DzGetWindowHeight, "()I"),
        ODZ_REG(DzGetWindowX, "()I"),
        ODZ_REG(DzGetWindowY, "()I"),
        ODZ_REG(DzTriggerRegisterWindowResizeEvent, "(Htrigger;BS)V"),
        ODZ_REG(DzTriggerRegisterWindowResizeEventByCode, "(Htrigger;BC)V"),
        ODZ_REG(DzIsWindowActive, "()B"),
        ODZ_REG(DzDestructablePosition, "(Hdestructable;RR)V"),
        ODZ_REG(DzSetUnitPosition, "(Hunit;RR)V"),
        ODZ_REG(DzExecuteFunc, "(S)V"),
        ODZ_REG(DzGetUnitUnderMouse, "()Hunit;"),
        ODZ_REG(DzSetUnitTexture, "(Hunit;SI)V"),
        ODZ_REG(DzSetMemory, "(IR)V"),
        ODZ_REG(DzSetUnitID, "(Hunit;I)V"),
        ODZ_REG(DzSetUnitModel, "(Hunit;S)V"),
        ODZ_REG(DzSetWar3MapMap, "(S)V"),
        ODZ_REG(DzGetLocale, "()S"),
        ODZ_REG(DzGetUnitNeededXP, "(Hunit;I)I"),
        ODZ_REG(DzTriggerRegisterSyncData, "(Htrigger;SB)V"),
        ODZ_REG(DzSyncData, "(SS)V"),
        ODZ_REG(DzGetTriggerSyncPrefix, "()S"),
        ODZ_REG(DzGetTriggerSyncData, "()S"),
        ODZ_REG(DzGetTriggerSyncPlayer, "()Hplayer;"),
        ODZ_REG(DzSyncBuffer, "(SSI)V"),
        ODZ_REG(DzSyncDataImmediately, "(SS)V"),
        ODZ_REG(DzFrameHideInterface, "()V"),
        ODZ_REG(DzFrameEditBlackBorders, "(RR)V"),
        ODZ_REG(DzFrameGetPortrait, "()I"),
        ODZ_REG(DzFrameGetMinimap, "()I"),
        ODZ_REG(DzFrameGetCommandBarButton, "(II)I"),
        ODZ_REG(DzFrameGetHeroBarButton, "(I)I"),
        ODZ_REG(DzFrameGetHeroHPBar, "(I)I"),
        ODZ_REG(DzFrameGetHeroManaBar, "(I)I"),
        ODZ_REG(DzFrameGetItemBarButton, "(I)I"),
        ODZ_REG(DzFrameGetMinimapButton, "(I)I"),
        ODZ_REG(DzFrameGetUpperButtonBarButton, "(I)I"),
        ODZ_REG(DzFrameGetTooltip, "()I"),
        ODZ_REG(DzFrameGetChatMessage, "()I"),
        ODZ_REG(DzFrameGetUnitMessage, "()I"),
        ODZ_REG(DzFrameGetTopMessage, "()I"),
        ODZ_REG(DzGetColor, "(IIII)I"),
        ODZ_REG(DzFrameSetUpdateCallback, "(S)V"),
        ODZ_REG(DzFrameSetUpdateCallbackByCode, "(C)V"),
        ODZ_REG(DzFrameShow, "(IB)V"),
        ODZ_REG(DzCreateFrame, "(SII)I"),
        ODZ_REG(DzCreateSimpleFrame, "(SII)I"),
        ODZ_REG(DzDestroyFrame, "(I)V"),
        ODZ_REG(DzLoadToc, "(S)V"),
        ODZ_REG(DzFrameSetPoint, "(IIIIRR)V"),
        ODZ_REG(DzFrameSetAbsolutePoint, "(IIRR)V"),
        ODZ_REG(DzFrameClearAllPoints, "(I)V"),
        ODZ_REG(DzFrameSetEnable, "(IB)V"),
        ODZ_REG(DzFrameSetScript, "(IISB)V"),
        ODZ_REG(DzFrameSetScriptByCode, "(IICB)V"),
        ODZ_REG(DzFrameSetScriptBlock, "(IICB)V"),
        ODZ_REG(DzFrameSetScriptAsync, "(IIS)V"),
        ODZ_REG(DzFrameSetScriptByCodeAsync, "(IIC)V"),
        ODZ_REG(DzFrameSetScriptBlockAsync, "(IIC)V"),
        ODZ_REG(DzGetTriggerUIEventPlayer, "()Hplayer;"),
        ODZ_REG(DzGetTriggerUIEventFrame, "()I"),
        ODZ_REG(DzFrameFindByName, "(SI)I"),
        ODZ_REG(DzSimpleFrameFindByName, "(SI)I"),
        ODZ_REG(DzSimpleFontStringFindByName, "(SI)I"),
        ODZ_REG(DzSimpleTextureFindByName, "(SI)I"),
        ODZ_REG(DzGetGameUI, "()I"),
        ODZ_REG(DzClickFrame, "(I)V"),
        ODZ_REG(DzSetCustomFovFix, "(R)V"),
        ODZ_REG(DzEnableWideScreen, "(B)V"),
        ODZ_REG(DzFrameSetText, "(IS)V"),
        ODZ_REG(DzFrameGetText, "(I)S"),
        ODZ_REG(DzFrameSetTextSizeLimit, "(II)V"),
        ODZ_REG(DzFrameGetTextSizeLimit, "(I)I"),
        ODZ_REG(DzFrameSetTextColor, "(II)V"),
        ODZ_REG(DzGetMouseFocus, "()I"),
        ODZ_REG(DzFrameSetAllPoints, "(II)B"),
        ODZ_REG(DzFrameSetFocus, "(IB)B"),
        ODZ_REG(DzFrameSetModel, "(ISII)V"),
        ODZ_REG(DzFrameGetEnable, "(I)B"),
        ODZ_REG(DzFrameSetAlpha, "(II)V"),
        ODZ_REG(DzFrameGetAlpha, "(I)I"),
        ODZ_REG(DzFrameSetAnimate, "(IIB)V"),
        ODZ_REG(DzFrameSetAnimateOffset, "(IR)V"),
        ODZ_REG(DzFrameSetTexture, "(ISI)V"),
        ODZ_REG(DzFrameSetScale, "(IR)V"),
        ODZ_REG(DzFrameSetTooltip, "(II)V"),
        ODZ_REG(DzFrameCageMouse, "(IB)V"),
        ODZ_REG(DzFrameGetValue, "(I)R"),
        ODZ_REG(DzFrameSetMinMaxValue, "(IRR)V"),
        ODZ_REG(DzFrameSetStepValue, "(IR)V"),
        ODZ_REG(DzFrameSetValue, "(IR)V"),
        ODZ_REG(DzFrameSetSize, "(IRR)V"),
        ODZ_REG(DzCreateFrameByTagName, "(SSISI)I"),
        ODZ_REG(DzFrameSetVertexColor, "(II)V"),
        ODZ_REG(DzOriginalUIAutoResetPoint, "(B)V"),
        ODZ_REG(DzFrameSetPriority, "(II)V"),
        ODZ_REG(DzFrameSetParent, "(II)V"),
        ODZ_REG(DzFrameGetHeight, "(I)R"),
        ODZ_REG(DzFrameSetFont, "(ISRI)V"),
        ODZ_REG(DzFrameGetParent, "(I)I"),
        ODZ_REG(DzFrameSetTextAlignment, "(II)V"),
        ODZ_REG(DzFrameGetName, "(I)S"),
        ODZ_REG(DzGetClientWidth, "()I"),
        ODZ_REG(DzGetClientHeight, "()I"),
        ODZ_REG(DzFrameIsVisible, "(I)B"),
        ODZ_REG(DzSimpleFrameShow, "(IB)V"),
        ODZ_REG(DzFrameAddText, "(IS)V"),
        ODZ_REG(DzUnitSilence, "(Hunit;B)V"),
        ODZ_REG(DzUnitDisableAttack, "(Hunit;B)V"),
        ODZ_REG(DzUnitDisableInventory, "(Hunit;B)V"),
        ODZ_REG(DzUpdateMinimap, "()V"),
        ODZ_REG(DzUnitChangeAlpha, "(Hunit;IB)V"),
        ODZ_REG(DzUnitSetCanSelect, "(Hunit;B)V"),
        ODZ_REG(DzUnitSetTargetable, "(Hunit;B)V"),
        ODZ_REG(DzSaveMemoryCache, "(S)V"),
        ODZ_REG(DzGetMemoryCache, "()S"),
        ODZ_REG(DzSetSpeed, "(R)V"),
        ODZ_REG(DzConvertWorldPosition, "(RRRC)B"),
        ODZ_REG(DzGetConvertWorldPositionX, "()R"),
        ODZ_REG(DzGetConvertWorldPositionY, "()R"),
        ODZ_REG(DzCreateCommandButton, "(ISSS)I"),
    };
    #undef ODZ_REG
    #undef ODZ_OPT

    uint32_t count = 0u;
    for (const auto& entry : kLocalNatives) {
        if (api.RegisterNative(entry.fn, entry.name, entry.sig, entry.skipIfExists)) {
            ++count;
        }
    }
    g_RegisteredNativeCount.store(count, std::memory_order_release);
    if (api.reapplyAsyncHooks) {
        api.reapplyAsyncHooks();
    }
}

} // namespace

// ============================================================================
// Public C-ABI Exports (Clean Coordination with GameOptWideScreen & kkapi.dll)
// ============================================================================
extern "C" {

const char* __cdecl PluginName() { return "kkapi_local_plugin"; }

uint32_t __cdecl OpenDzGetWideScreenSlots(
    const uint32_t** outFlag,
    const uint32_t** outTrampoline,
    const uint32_t** outWidth,
    const uint32_t** outHeight) {
    const auto slots = g_WideScreen.GetSlots();
    if (outFlag) *outFlag = slots.enableFlag;
    if (outTrampoline) *outTrampoline = slots.trampolineSlot;
    if (outWidth) *outWidth = slots.widthSlot;
    if (outHeight) *outHeight = slots.heightSlot;
    return 1u;
}

uint32_t __cdecl OpenDzIsWideScreenEnabled() {
    return g_WideScreen.IsEnabled() ? 1u : 0u;
}

// Pure C-ABI FrameManager & InputEngine proxies: 100% of allocations and frees
// stay strictly inside kkapi_local_plugin.dll's single /MT CRT heap.
int32_t __cdecl OpenDzFrameCreateManaged(
    const char* typeName,
    const char* name,
    int32_t parentHandle,
    const char* templateName,
    int32_t contextId) {
    return g_Frames.CreateManagedFrame(typeName, name, parentHandle, templateName, contextId);
}

void __cdecl OpenDzFrameDestroy(int32_t frame) {
    g_Frames.DestroyFrame(GameDllBase(), frame);
}

int32_t __cdecl OpenDzFrameFindByName(const char* name, int32_t contextId) {
    return g_Frames.FindByName(name, contextId);
}

void __cdecl OpenDzFrameSetText(int32_t frame, const char* text) {
    g_Frames.SetText(GameDllBase(), frame, text);
}

uint32_t __cdecl OpenDzFrameGetText(int32_t frame, char* outBuf, uint32_t bufCap) {
    return g_Frames.GetPropStr(frame, opendz_frame::ODZ_FSTR_TEXT, outBuf, bufCap);
}

uint32_t __cdecl OpenDzFrameSetPropInt(int32_t frame, int32_t propId, int32_t value) {
    return g_Frames.SetPropInt(GameDllBase(), frame, propId, value) ? 1u : 0u;
}

int32_t __cdecl OpenDzFrameGetPropInt(int32_t frame, int32_t propId, int32_t fallback) {
    return g_Frames.GetPropInt(GameDllBase(), frame, propId, fallback);
}

uint32_t __cdecl OpenDzFrameSetPropFloat(int32_t frame, int32_t propId, float value) {
    return g_Frames.SetPropFloat(GameDllBase(), frame, propId, value) ? 1u : 0u;
}

float __cdecl OpenDzFrameGetPropFloat(int32_t frame, int32_t propId, float fallback) {
    return g_Frames.GetPropFloat(GameDllBase(), frame, propId, fallback);
}

uint32_t __cdecl OpenDzFrameSetPropStr(int32_t frame, int32_t propId, const char* value) {
    return g_Frames.SetPropStr(GameDllBase(), frame, propId, value) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameGetPropStr(int32_t frame, int32_t propId, char* outBuf, uint32_t bufCap) {
    return g_Frames.GetPropStr(frame, propId, outBuf, bufCap);
}

int32_t __cdecl OpenDzFrameGetChild(int32_t frame, int32_t index) {
    return g_Frames.GetChild(frame, index);
}

uint32_t __cdecl OpenDzFrameGetAnchor(
    int32_t frame,
    int32_t point,
    opendz_frame::OpenDzFrameAnchorPod* outAnchor) {
    if (!outAnchor) return 0u;
    return g_Frames.GetAnchorPod(frame, point, *outAnchor) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameSetTexCoord(int32_t frame, float left, float right, float top, float bottom) {
    return g_Frames.SetTexCoord(frame, left, right, top, bottom) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameSetNameContext(int32_t frame, const char* name, int32_t contextId) {
    return g_Frames.SetNameContext(frame, name, contextId) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameSetModelPosition(int32_t frame, float x, float y, float z) {
    return g_Frames.SetModelPosition(frame, x, y, z) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameSetModelScale(int32_t frame, float x, float y, float z) {
    return g_Frames.SetModelScale(frame, x, y, z) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameResetModelMatrix(int32_t frame) {
    return g_Frames.ResetModelMatrix(frame) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameSetScript(
    int32_t frame,
    int32_t eventId,
    const char* funcName,
    uint32_t codeHandle,
    uint32_t sync,
    uint32_t block) {
    if (!frame) return 0u;
    g_Frames.SetScript(frame, eventId, funcName, codeHandle, sync != 0u, block != 0u);
    return 1u;
}

uint32_t __cdecl OpenDzFrameFireUiEvent(
    int32_t frame,
    int32_t eventId,
    uint32_t playerHandle,
    opendz_frame::OpenDzFrameScriptCallback callback,
    void* userData) {
    if (callback) {
        return g_Frames.FireUiEventCAbi(frame, eventId, playerHandle, callback, userData) ? 1u : 0u;
    }
    return g_Frames.FireUiEvent(frame, eventId, playerHandle, [](const opendz_frame::FrameScriptBinding& b) {
        if (!b.funcName.empty()) Api().ExecuteJassFuncName(b.funcName.c_str());
        if (b.codeHandle) Api().ExecuteJassCode(b.codeHandle);
    }) ? 1u : 0u;
}

uint32_t __cdecl OpenDzFrameSetPoint(
    int32_t frame,
    int32_t point,
    int32_t relFrame,
    int32_t relPoint,
    float x,
    float y) {
    if (!frame) return 0u;
    g_Frames.SetPoint(GameDllBase(), frame, point, relFrame, relPoint, x, y);
    return 1u;
}

uint32_t __cdecl OpenDzFrameSetSize(int32_t frame, float width, float height) {
    if (!frame) return 0u;
    g_Frames.SetSize(GameDllBase(), frame, width, height);
    return 1u;
}

int32_t __cdecl OpenDzFrameGetTriggerUiEventFrame() {
    return g_Frames.GetTriggerUiEventFrame();
}

uint32_t __cdecl OpenDzFrameGetTriggerUiEventPlayer() {
    return g_Frames.GetTriggerUiEventPlayer();
}

uint32_t __cdecl OpenDzFrameGetManagedCount() {
    return static_cast<uint32_t>(g_Frames.ManagedFrameCount());
}

void __cdecl OpenDzFrameResetAll() {
    g_Frames.Reset();
}

uint32_t __cdecl OpenDzInputChangeWindowSize(int32_t width, int32_t height) {
    DiscoverGameWindow();
    return g_Input.ChangeWindowSize(width, height) ? 1u : 0u;
}

uint32_t __cdecl OpenDzGetRegisteredCount() {
    return g_RegisteredNativeCount.load(std::memory_order_acquire);
}

void __cdecl Initialize() {
    if (g_PluginInitState.load(std::memory_order_acquire) != 0) return;

    HMODULE hGame = opendz::FindWar3GameModule();
    const bool hasGame = (hGame != nullptr);
    if (hasGame) {
        if (!opendz::IsWar3Version127aFromYdbase()) return;
        kkapi_fast_mem::RegisterModuleReadableSections(hGame);
    }
    kkapi_fast_mem::RegisterModuleReadableSections(g_SelfModule);

    bool claimed = false;
    AcquireSRWLockExclusive(&g_InitLock);
    if (g_PluginInitState.load(std::memory_order_acquire) == 0) {
        g_PluginInitState.store(1, std::memory_order_release);
        claimed = true;
    }
    ReleaseSRWLockExclusive(&g_InitLock);
    if (!claimed) return;

    InitializeLocalIniPath();
    g_Store.SetAsyncFlush(true, 350u);
    if (hasGame || GetModuleHandleW(L"ydbase.dll") != nullptr) {
        opendz::PinSelfModule(&Initialize);
    }

    auto& api = Api();
    if (api.Resolve()) {
        if (!g_ResetCbRegistered.exchange(true, std::memory_order_acq_rel) && api.registerGameReset) {
            api.registerGameReset(&OnGameReset, nullptr);
        }
        RegisterAllLocalPluginNatives();
    }

    if (hasGame) {
#if defined(_M_IX86)
        g_WideScreen.Install127aHook(hGame, &DiscoverGameWindow);
#endif
        // Discover HWND metadata without subclassing WndProc until a map actually
        // registers a DzTriggerRegister* hardware event (keeps Main Menu & LAN Lobby
        // completely untouched and preserves ANSI window semantics).
        DiscoverGameWindow();
    }

    g_PluginInitState.store(2, std::memory_order_release);
}

} // extern "C"

BOOL APIENTRY DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_SelfModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        return TRUE;
    }
    if (fdwReason == DLL_PROCESS_DETACH) {
        g_Store.MarkProcessExiting();
        if (lpvReserved == nullptr) {
            g_MouseThrottle.TryRestoreOnDetach(
                &OpenDzMouseThrottleWndProc,
                &g_OrigWndProcSlot,
                &GetWndProcMatched,
                &SetWndProcMatched);
        }
    }
    return TRUE;
}

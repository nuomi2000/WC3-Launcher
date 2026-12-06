#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "d3d8to9.hpp"
#include "PlatformCacheLogic.h"
#include "../common/PeUtils.h"
#include "../common/WinString.h"
#define YDBASE_CAPI_DYNAMIC
#include "../ydbase/ydbase_capi.h"

namespace fs = std::filesystem;

namespace {
HMODULE g_hSelfModule = nullptr;
HMODULE g_hGameDll = nullptr;
std::atomic<HWND> g_hWar3Wnd{ nullptr };
std::atomic<bool> g_stopMouseLock{ false };
volatile uint8_t g_isConfigParsed = 0;
std::atomic<bool> g_gameDllInitialized{ false };

fs::path g_ydweRoot;
fs::path g_war3ExeDir;
fs::path g_patchDir;

bool g_cmdWindowed = false;
bool g_cmdAuto = false;
std::wstring g_cmdVirtualPath;

bool g_enableDirect3D9 = false;
bool g_launchWindowed = false;
bool g_launchFullWindowed = false;
bool g_launchWideScreenSupport = false;
bool g_launchLockingMouse = false;
bool g_launchFixedRatioWindowed = false;
bool g_launchDisableSecurityAccess = false;
bool g_enableMapSlk = false;
std::wstring g_virtualMpq = L"map";
std::wstring g_virtualPath;

struct LoadedPlugin {
    HMODULE hModule = nullptr;
    void(__cdecl* fnInitialize)() = nullptr;
    void(__cdecl* fnSetWindow)(HWND) = nullptr;
};
std::vector<LoadedPlugin> g_loadedPlugins;

using LoadLibraryA_t = HMODULE(WINAPI*)(LPCSTR);
using CreateWindowExA_t = HWND(WINAPI*)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);

LoadLibraryA_t g_origLoadLibraryA_War3 = nullptr;
LoadLibraryA_t g_origLoadLibraryA_GameDll = nullptr;
CreateWindowExA_t g_origCreateWindowExA_GameDll = nullptr;

bool HasOuterDllLoader() noexcept {
    return GetModuleHandleW(L"SodaFat.mix") != nullptr || GetModuleHandleW(L"dllloader.dll") != nullptr;
}

// ============================================================================
// Widescreen FOV Hook for Game.dll
// ============================================================================
using CreateProjectionMatrix_t = void(__fastcall*)(float*, int, float, float, float, float);
std::atomic<CreateProjectionMatrix_t> g_origCreateProjectionMatrix{ nullptr };
uint8_t* g_projectionTrampoline = nullptr;

void __fastcall HookCreateProjectionMatrix(float* outMatrix, int edxUnused, float fovY, float aspect, float nearZ, float farZ) {
    CreateProjectionMatrix_t orig = g_origCreateProjectionMatrix.load(std::memory_order_acquire);
    if (!orig) return;
    orig(outMatrix, edxUnused, fovY, aspect, nearZ, farZ);
    HWND hWnd = g_hWar3Wnd.load(std::memory_order_acquire);
    RECT rc{};
    if (hWnd && outMatrix && GetClientRect(hWnd, &rc)) {
        const int width = rc.right - rc.left;
        const int height = rc.bottom - rc.top;
        if (width > 0 && height > 0) {
            outMatrix[0] *= (4.0f / 3.0f) * (static_cast<float>(height) / static_cast<float>(width));
        }
    }
}

bool InstallProjectionTrampoline(uint8_t* p, size_t stealLen) {
    if (!p || stealLen < 5 || stealLen > 16) return false;
    auto* trampoline = static_cast<uint8_t*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!trampoline) return false;

    std::memcpy(trampoline, p, stealLen);
    trampoline[stealLen] = 0xE9;
    const intptr_t relBack = (p + stealLen) - (trampoline + stealLen + 5);
    std::memcpy(trampoline + stealLen + 1, &relBack, 4);

    DWORD trampOldProtect = 0;
    if (!VirtualProtect(trampoline, 32, PAGE_EXECUTE_READ, &trampOldProtect)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), trampoline, stealLen + 5);
    g_origCreateProjectionMatrix.store(reinterpret_cast<CreateProjectionMatrix_t>(trampoline), std::memory_order_release);

    {
        wc3_common::ScopedVirtualProtect vp(p, stealLen, PAGE_EXECUTE_READWRITE);
        if (vp.ok()) {
            p[0] = 0xE9;
            const intptr_t relToHook = reinterpret_cast<uint8_t*>(&HookCreateProjectionMatrix) - (p + 5);
            std::memcpy(p + 1, &relToHook, 4);
            std::memset(p + 5, 0x90, stealLen - 5);
            FlushInstructionCache(GetCurrentProcess(), p, stealLen);
            g_projectionTrampoline = trampoline;
            return true;
        }
    }
    g_origCreateProjectionMatrix.store(nullptr, std::memory_order_release);
    VirtualFree(trampoline, 0, MEM_RELEASE);
    return false;
}

uintptr_t FindWideScreen127aTargetViaCWorldFrame(HMODULE hYdBase) {
    if (!hYdBase) return 0;
    auto fnGetVfn = reinterpret_cast<uintptr_t(__cdecl*)(const char*)>(
        GetProcAddress(hYdBase, "?get_vfn_ptr@warcraft3@base@@YAIPBD@Z"));
    auto fnNextOp = reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, uint8_t, size_t)>(
        GetProcAddress(hYdBase, "?next_opcode@warcraft3@base@@YAIIEI@Z"));
    auto fnConv = reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t)>(
        GetProcAddress(hYdBase, "?convert_function@warcraft3@base@@YAII@Z"));
    if (!fnGetVfn || !fnNextOp || !fnConv) return 0;

    uintptr_t vtbl = fnGetVfn(".?AVCWorldFrameWar3@@");
    if (!vtbl) return 0;
    uintptr_t esi = *reinterpret_cast<const uintptr_t*>(vtbl + 0x2Cu);
    if (!esi) return 0;

    for (int guard = 0; guard < 128; ++guard) {
        uintptr_t a = fnNextOp(esi, 0x57, 1);
        if (!a) return 0;
        esi = a + 1;
        if (*reinterpret_cast<const uint8_t*>(esi) == 0x51) break;
        if (guard == 127) return 0;
    }
    auto followCall = [&](uintptr_t cur, int nth) -> uintptr_t {
        for (int i = 0; i < nth; ++i) {
            cur = fnNextOp(i == 0 ? cur : cur + 5, 0xE8, 5);
            if (!cur) return 0;
        }
        return fnConv(cur);
    };
    uintptr_t f1 = followCall(esi, 1);
    uintptr_t f2 = f1 ? followCall(f1, 2) : 0;
    uintptr_t f3 = f2 ? followCall(f2, 1) : 0;
    return f3 ? followCall(f3, 2) : 0; // 1.27a -> 0x0D31D0
}

void InstallWideScreenHook(HMODULE hGameDll) {
    if (!hGameDll || g_projectionTrampoline != nullptr) return;
    auto* base = reinterpret_cast<uint8_t*>(hGameDll);
    IMAGE_NT_HEADERS* nt = nullptr;
    size_t imageSize = 0;
    if (!wc3_common::ValidatePeModule(base, &nt, &imageSize)) return;

    static constexpr uint8_t kSig127a[16] = {
        0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x51,
        0xF3, 0x0F, 0x10, 0x45, 0x0C, 0xF3, 0x0F, 0x59, 0xC0
    };
    auto tryInstall127a = [&](uint8_t* cand) -> bool {
        return cand && cand >= base &&
               static_cast<size_t>(cand - base) + sizeof(kSig127a) <= imageSize &&
               std::memcmp(cand, kSig127a, sizeof(kSig127a)) == 0 &&
               InstallProjectionTrampoline(cand, 6);
    };

    if (HMODULE hYdBase = GetModuleHandleW(L"ydbase.dll")) {
        const uintptr_t resolved = FindWideScreen127aTargetViaCWorldFrame(hYdBase);
        if (resolved && tryInstall127a(reinterpret_cast<uint8_t*>(resolved))) return;
    }
    if (0x0D31D0u + sizeof(kSig127a) <= imageSize && tryInstall127a(base + 0x0D31D0u)) return;

    auto* sec = IMAGE_FIRST_SECTION(nt);
    const size_t secOffset = static_cast<size_t>(reinterpret_cast<uint8_t*>(sec) - base);
    const size_t secBytes = static_cast<size_t>(nt->FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER);
    if (secOffset > imageSize || secBytes > (imageSize - secOffset)) return;

    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if ((sec->Characteristics & IMAGE_SCN_CNT_CODE) == 0 || !sec->VirtualAddress || sec->VirtualAddress >= imageSize) continue;
        uint8_t* start = base + sec->VirtualAddress;
        const size_t maxSz = imageSize - sec->VirtualAddress;
        const size_t size = (sec->Misc.VirtualSize < maxSz) ? sec->Misc.VirtualSize : maxSz;
        for (size_t off = 0; off + 0x100 <= size; ++off) {
            uint8_t* p = start + off;
            if (p[0] == 0x83 && p[1] == 0xEC &&
                p[3] == 0x89 && p[4] == 0x4C && p[5] == 0x24 &&
                p[7] == 0x8D && p[8] == 0x44 && p[9] == 0x24 &&
                p[11] == 0x89 && p[12] == 0x54 && p[13] == 0x24 &&
                p[15] == 0x8B && p[16] == 0x09 && p[17] == 0x50 &&
                p[18] == 0x8B && p[19] == 0x44 && p[20] == 0x24 && p[22] == 0x50) {
                for (size_t k = 23; k + 3 < 0x100; ++k) {
                    if (p[k] == 0xD9 && p[k + 1] == 0xC9 && p[k + 2] == 0xDE && p[k + 3] == 0xF1) {
                        InstallProjectionTrampoline(p, 7);
                        return;
                    }
                }
            }
        }
    }
}

// ============================================================================
// 11-Platform "??.x" GameCache Simulation Hooks
// ============================================================================
std::mutex g_platformCacheMutex;
yd_loader_platform_cache::PlatformGameCacheState g_platformCacheState;
std::atomic<uint32_t> g_platformCacheHandle{ 0 };
uintptr_t g_realInitGameCache = 0;
uintptr_t g_realStoreInteger = 0;
uintptr_t g_realGetStoredInteger = 0;
const char* (__cdecl* g_fnJassFromString)(uint32_t) = nullptr;
bool g_platformCacheHooked = false;

void __cdecl OnGameResetPlatformCache(uintptr_t, void*) {
    std::lock_guard<std::mutex> lock(g_platformCacheMutex);
    g_platformCacheState.Reset();
    g_platformCacheHandle.store(0u, std::memory_order_release);
}

uint32_t __cdecl HookInitGameCache(uint32_t file_jstr) {
    const char* s = g_fnJassFromString ? g_fnJassFromString(file_jstr) : nullptr;
    auto orig = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(g_realInitGameCache);
    const uint32_t handle = orig ? orig(file_jstr) : 0;
    if (yd_loader_platform_cache::PlatformGameCacheState::IsValidPlatformCacheName(s)) {
        std::lock_guard<std::mutex> lock(g_platformCacheMutex);
        g_platformCacheState.RegisterHandle(s, handle);
        g_platformCacheHandle.store(g_platformCacheState.handle, std::memory_order_release);
    }
    return handle;
}

void __cdecl HookStoreInteger(uint32_t cache, uint32_t mission_jstr, uint32_t key_jstr, int32_t value) {
    const uint32_t platHandle = g_platformCacheHandle.load(std::memory_order_acquire);
    if (platHandle != 0u && cache == platHandle && g_fnJassFromString) {
        const char* mission = g_fnJassFromString(mission_jstr);
        const char* key = g_fnJassFromString(key_jstr);
        std::lock_guard<std::mutex> lock(g_platformCacheMutex);
        if (g_platformCacheState.handle != 0 && cache == g_platformCacheState.handle) {
            g_platformCacheState.StoreInteger(mission, key, value);
        }
    }
    auto orig = reinterpret_cast<void(__cdecl*)(uint32_t, uint32_t, uint32_t, int32_t)>(g_realStoreInteger);
    if (orig) orig(cache, mission_jstr, key_jstr, value);
}

int32_t __cdecl HookGetStoredInteger(uint32_t cache, uint32_t mission_jstr, uint32_t key_jstr) {
    const uint32_t platHandle = g_platformCacheHandle.load(std::memory_order_acquire);
    if (platHandle != 0u && cache == platHandle && g_fnJassFromString) {
        const char* mission = g_fnJassFromString(mission_jstr);
        const char* key = g_fnJassFromString(key_jstr);
        std::lock_guard<std::mutex> lock(g_platformCacheMutex);
        if (g_platformCacheState.handle != 0 && cache == g_platformCacheState.handle) {
            return g_platformCacheState.GetStoredInteger(mission, key);
        }
    }
    auto orig = reinterpret_cast<int32_t(__cdecl*)(uint32_t, uint32_t, uint32_t)>(g_realGetStoredInteger);
    return orig ? orig(cache, mission_jstr, key_jstr) : 0;
}

void InitializePlatformGameCacheHooks(HMODULE hYdBase) {
    if (!hYdBase || g_platformCacheHooked) return;
    auto fnAsyncHook = reinterpret_cast<bool(__cdecl*)(const char*, uintptr_t*, uintptr_t)>(
        GetProcAddress(hYdBase, "?async_hook@jass@warcraft3@base@@YA_NPBDPAII@Z"));
    auto fnFromString = reinterpret_cast<const char* (__cdecl*)(uint32_t)>(
        GetProcAddress(hYdBase, "?from_string@jass@warcraft3@base@@YAPBDI@Z"));
    auto fnRegisterResetCb = reinterpret_cast<bool(__cdecl*)(ydbase_game_reset_fn, void*)>(
        GetProcAddress(hYdBase, "ydbase_register_game_reset_cb"));
    if (!fnAsyncHook || !fnFromString) return;

    g_fnJassFromString = fnFromString;
    fnAsyncHook("InitGameCache", &g_realInitGameCache, reinterpret_cast<uintptr_t>(&HookInitGameCache));
    fnAsyncHook("StoreInteger", &g_realStoreInteger, reinterpret_cast<uintptr_t>(&HookStoreInteger));
    fnAsyncHook("GetStoredInteger", &g_realGetStoredInteger, reinterpret_cast<uintptr_t>(&HookGetStoredInteger));
    if (fnRegisterResetCb) fnRegisterResetCb(&OnGameResetPlatformCache, nullptr);
    g_platformCacheHooked = true;
}

// ============================================================================
// Built-in yd_virtual_mpq Initialization (via ydbase.dll C-ABI)
// ============================================================================
void __cdecl OnGameResetVirtualMpq(uintptr_t, void*) {
    if (g_virtualPath.empty()) return;
    HMODULE hYdBase = GetModuleHandleW(L"ydbase.dll");
    if (!hYdBase) return;
    auto fnOpenPathW = reinterpret_cast<bool(__cdecl*)(const wchar_t*, uint32_t)>(
        GetProcAddress(hYdBase, "ydbase_virtual_mpq_open_path_w"));
    if (fnOpenPathW) fnOpenPathW(g_virtualPath.c_str(), 15);
}

void InitializeBuiltInVirtualMpq(HMODULE hGameDll) {
    HMODULE hYdBase = GetModuleHandleW(L"ydbase.dll");
    if (!hYdBase && !g_ydweRoot.empty()) hYdBase = LoadLibraryW((g_ydweRoot / L"bin" / L"ydbase.dll").c_str());
    if (!hYdBase) return;

    auto fnInitialize = reinterpret_cast<bool(__cdecl*)(HMODULE, bool)>(
        GetProcAddress(hYdBase, "?initialize@virtual_mpq@warcraft3@base@@YA_NPAUHINSTANCE__@@_N@Z"));
    auto fnOpenPathW = reinterpret_cast<bool(__cdecl*)(const wchar_t*, uint32_t)>(
        GetProcAddress(hYdBase, "ydbase_virtual_mpq_open_path_w"));
    auto fnRegisterResetCb = reinterpret_cast<bool(__cdecl*)(ydbase_game_reset_fn, void*)>(
        GetProcAddress(hYdBase, "ydbase_register_game_reset_cb"));

    if (fnInitialize) fnInitialize(hGameDll, g_enableMapSlk);
    auto openIfExists = [&](const fs::path& p) {
        std::error_code ec;
        if (fnOpenPathW && !p.empty() && fs::exists(p, ec)) fnOpenPathW(p.c_str(), 15);
    };
    if (!g_virtualMpq.empty() && !g_ydweRoot.empty()) openIfExists(g_ydweRoot / L"share" / g_virtualMpq);
    if (!g_virtualPath.empty()) openIfExists(fs::path(g_virtualPath));
    if (fnRegisterResetCb) fnRegisterResetCb(&OnGameResetVirtualMpq, nullptr);
    InitializePlatformGameCacheHooks(hYdBase);
}

// ============================================================================
// Plugin Loader (<ydweRoot>\plugin\warcraft3\*.dll)
// ============================================================================
void LoadWarcraft3Plugins() {
    if (g_ydweRoot.empty()) return;
    const fs::path pluginDir = g_ydweRoot / L"plugin" / L"warcraft3";
    std::error_code ec;
    if (!fs::exists(pluginDir, ec)) return;

    std::map<std::string, bool> enabledMap;
    wc3_common::ParseSimpleIniFile((pluginDir / L"config.cfg").wstring(),
        [&](const std::string& sec, const std::string& key, const std::string& val) {
            if (_stricmp(sec.c_str(), "Enable") == 0) enabledMap[wc3_common::ToLowerAscii(key)] = (val != "0");
        });

    struct PluginCandidate { fs::path path; std::string stemLower; int priority = 100; };
    auto pluginLoadPriority = [](const std::string& stemLower) -> int {
        if (stemLower == "yd_jass_api") return 0;
        if (stemLower == "kkapi_local_plugin") return 1;
        if (stemLower == "kkapi") return 2;
        if (stemLower == "yd_lua_engine") return 3;
        return 100;
    };

    std::vector<PluginCandidate> candidates;
    for (const auto& entry : fs::directory_iterator(pluginDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const fs::path path = entry.path();
        if (_wcsicmp(path.extension().c_str(), L".dll") != 0) continue;

        const std::string stemLower = wc3_common::ToLowerAscii(wc3_common::WideToUtf8(path.stem().wstring()));
        if (stemLower == "yd_loader" || stemLower == "yd_virtual_mpq") continue;

        auto it = enabledMap.find(stemLower);
        if (it == enabledMap.end()) it = enabledMap.find(stemLower + ".dll");
        if (it != enabledMap.end() && !it->second) continue;

        candidates.push_back({ path, stemLower, pluginLoadPriority(stemLower) });
    }

    std::sort(candidates.begin(), candidates.end(), [](const PluginCandidate& a, const PluginCandidate& b) {
        return a.priority != b.priority ? (a.priority < b.priority) : (a.stemLower < b.stemLower);
    });

    for (const auto& cand : candidates) {
        HMODULE hPlugin = LoadLibraryW(cand.path.c_str());
        if (!hPlugin) continue;
        auto fnPluginName = reinterpret_cast<const char* (__cdecl*)()>(GetProcAddress(hPlugin, "PluginName"));
        const char* reportedName = fnPluginName ? fnPluginName() : nullptr;
        if (!reportedName || _stricmp(reportedName, cand.stemLower.c_str()) != 0) {
            FreeLibrary(hPlugin);
            continue;
        }
        g_loadedPlugins.push_back({
            hPlugin,
            reinterpret_cast<void(__cdecl*)()>(GetProcAddress(hPlugin, "Initialize")),
            reinterpret_cast<void(__cdecl*)(HWND)>(GetProcAddress(hPlugin, "SetWindow")),
        });
    }
    for (const auto& lp : g_loadedPlugins) {
        if (lp.fnInitialize) lp.fnInitialize();
    }
}

// ============================================================================
// Window / Mouse-Lock Helpers
// ============================================================================
DWORD WINAPI MouseLockThreadProc(LPVOID) {
    bool wasClipped = false;
    while (!g_stopMouseLock.load(std::memory_order_acquire)) {
        HWND hWnd = g_hWar3Wnd.load(std::memory_order_acquire);
        if (!hWnd || !IsWindow(hWnd)) break;
        if (GetForegroundWindow() == hWnd && !IsIconic(hWnd)) {
            RECT rc{};
            if (GetClientRect(hWnd, &rc)) {
                POINT tl{ rc.left, rc.top }, br{ rc.right, rc.bottom };
                ClientToScreen(hWnd, &tl);
                ClientToScreen(hWnd, &br);
                RECT clip{ tl.x, tl.y, br.x, br.y };
                ClipCursor(&clip);
                wasClipped = true;
            }
        } else if (wasClipped) {
            ClipCursor(nullptr);
            wasClipped = false;
        }
        Sleep(50);
    }
    if (wasClipped) ClipCursor(nullptr);
    return 0;
}

void ApplyWindowAdjustments(HWND hWnd) {
    if (!g_launchWindowed || !hWnd || HasOuterDllLoader()) return;

    if (g_launchFullWindowed) {
        LONG style = GetWindowLongW(hWnd, GWL_STYLE);
        style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
        SetWindowLongW(hWnd, GWL_STYLE, style);
        int mx = 0, my = 0, cx = GetSystemMetrics(SM_CXSCREEN), cy = GetSystemMetrics(SM_CYSCREEN);
        HMONITOR hMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        if (hMon && GetMonitorInfoW(hMon, &mi)) {
            mx = mi.rcMonitor.left;
            my = mi.rcMonitor.top;
            cx = mi.rcMonitor.right - mi.rcMonitor.left;
            cy = mi.rcMonitor.bottom - mi.rcMonitor.top;
        }
        SetWindowPos(hWnd, HWND_TOP, mx, my, cx, cy, SWP_FRAMECHANGED | SWP_NOZORDER);
    } else if (g_launchFixedRatioWindowed) {
        RECT workArea{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0)) {
            const int workW = workArea.right - workArea.left;
            const int workH = workArea.bottom - workArea.top;
            int targetH = (workH * 85) / 100;
            int targetW = (targetH * 4) / 3;
            if (targetW > workW) {
                targetW = (workW * 85) / 100;
                targetH = (targetW * 3) / 4;
            }
            SetWindowPos(hWnd, nullptr,
                workArea.left + (workW - targetW) / 2,
                workArea.top + (workH - targetH) / 2,
                targetW, targetH, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    if (g_launchLockingMouse) {
        if (HANDLE hThread = CreateThread(nullptr, 0, &MouseLockThreadProc, nullptr, 0, nullptr)) CloseHandle(hThread);
    }
}

void NotifyWar3WindowReady(HWND hWnd) {
    g_hWar3Wnd.store(hWnd, std::memory_order_release);
    for (const auto& lp : g_loadedPlugins) {
        if (lp.fnSetWindow) lp.fnSetWindow(hWnd);
    }
    if (!HasOuterDllLoader()) ApplyWindowAdjustments(hWnd);
}

// ============================================================================
// Game.dll & War3.exe IAT Hooks
// ============================================================================
HMODULE WINAPI HookLoadLibraryA_GameDll(LPCSTR lpLibFileName) {
    if (lpLibFileName && _stricmp(lpLibFileName, "advapi32.dll") == 0) return nullptr;
    return g_origLoadLibraryA_GameDll ? g_origLoadLibraryA_GameDll(lpLibFileName) : LoadLibraryA(lpLibFileName);
}

HWND WINAPI HookCreateWindowExA_GameDll(
    DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam) {
    HWND hWnd = g_origCreateWindowExA_GameDll
        ? g_origCreateWindowExA_GameDll(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam)
        : CreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);

    if (hWnd && !g_hWar3Wnd.load(std::memory_order_acquire) &&
        reinterpret_cast<uintptr_t>(lpClassName) > 0xFFFF && lpWindowName &&
        std::strcmp(lpClassName, "Warcraft III") == 0 && std::strcmp(lpWindowName, "Warcraft III") == 0) {
        NotifyWar3WindowReady(hWnd);
    }
    return hWnd;
}

void RepairRelocatedLanguageFixPatch(HMODULE hGameDll) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(hGameDll);
    if (base == 0 || base == 0x6F000000u) return;
    auto* patchSite = reinterpret_cast<uint8_t*>(base + 0x000E8EEAu);
    if (!wc3_common::IsCommittedReadableInModule(patchSite, hGameDll, 6u)) return;
    const uint32_t expectedCorrupted = 0x90000003u + static_cast<uint32_t>(base - 0x6F000000u);
    if (patchSite[0] == 0xB8 && patchSite[1] == 0xA8 && *reinterpret_cast<const uint32_t*>(patchSite + 2) == expectedCorrupted) {
        wc3_common::ScopedVirtualProtect vp(patchSite + 2, 4, PAGE_EXECUTE_READWRITE);
        if (vp.ok()) {
            *reinterpret_cast<uint32_t*>(patchSite + 2) = 0x90000003u;
            FlushInstructionCache(GetCurrentProcess(), patchSite, 6);
        }
    }
}

void OnGameDllLoaded(HMODULE hGameDll) {
    if (!hGameDll) return;
    HMODULE pinnedSelf = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&OnGameDllLoaded), &pinnedSelf);
    g_hGameDll = hGameDll;
    RepairRelocatedLanguageFixPatch(hGameDll);

    if (g_launchWideScreenSupport && !HasOuterDllLoader() && GetModuleHandleW(L"WarcraftHelper.dll") == nullptr) {
        InstallWideScreenHook(hGameDll);
    }

    wc3_common::PatchModuleIatByName(hGameDll, "user32.dll", "CreateWindowExA",
        reinterpret_cast<void*>(&HookCreateWindowExA_GameDll), reinterpret_cast<void**>(&g_origCreateWindowExA_GameDll));
    if (g_launchDisableSecurityAccess) {
        wc3_common::PatchModuleIatByName(hGameDll, "kernel32.dll", "LoadLibraryA",
            reinterpret_cast<void*>(&HookLoadLibraryA_GameDll), reinterpret_cast<void**>(&g_origLoadLibraryA_GameDll));
    }

    if (!g_patchDir.empty()) {
        std::error_code ec;
        const fs::path patchMpq = g_patchDir / L"Patch.mpq";
        if (fs::exists(patchMpq, ec)) {
            if (HMODULE hStorm = GetModuleHandleW(L"Storm.dll")) {
                auto fnOpenArchive = reinterpret_cast<BOOL(WINAPI*)(const char*, DWORD, DWORD, HANDLE*)>(
                    GetProcAddress(hStorm, MAKEINTRESOURCEA(266)));
                if (fnOpenArchive) {
                    const std::wstring& wPatch = patchMpq.native();
                    wchar_t shortPatch[MAX_PATH] = {};
                    const DWORD shortLen = GetShortPathNameW(wPatch.c_str(), shortPatch, MAX_PATH);
                    const std::wstring_view src = (shortLen > 0 && shortLen < MAX_PATH)
                        ? std::wstring_view(shortPatch, shortLen) : std::wstring_view(wPatch);
                    const std::string narrowPatch = wc3_common::WideToAnsi(src);
                    HANDLE hArchive = nullptr;
                    if (!narrowPatch.empty()) fnOpenArchive(narrowPatch.c_str(), 9, 0, &hArchive);
                }
            }
        }
    }

    InitializeBuiltInVirtualMpq(hGameDll);
    LoadWarcraft3Plugins();

    if (!g_hWar3Wnd.load(std::memory_order_acquire)) {
        struct FindCtx { DWORD pid; HWND found; } ctx{ GetCurrentProcessId(), nullptr };
        EnumWindows([](HWND hWnd, LPARAM lParam) -> BOOL {
            auto* c = reinterpret_cast<FindCtx*>(lParam);
            DWORD wndPid = 0;
            GetWindowThreadProcessId(hWnd, &wndPid);
            if (wndPid != c->pid) return TRUE;
            char cls[64] = {}, title[64] = {};
            GetClassNameA(hWnd, cls, sizeof(cls));
            GetWindowTextA(hWnd, title, sizeof(title));
            if (std::strcmp(cls, "Warcraft III") == 0 && std::strcmp(title, "Warcraft III") == 0) {
                c->found = hWnd;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.found) NotifyWar3WindowReady(ctx.found);
    }

    if (g_enableDirect3D9) {
        wc3_common::PatchModuleIatByName(hGameDll, "d3d8.dll", "Direct3DCreate8",
            reinterpret_cast<void*>(&Direct3DCreate8), nullptr);
    }
}

const char* FindFileNameA(const char* path) noexcept {
    if (!path) return "";
    const char* last = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '\\' || *p == '/' || *p == ':') last = p + 1;
    }
    return last;
}

HMODULE WINAPI HookLoadLibraryA_War3(LPCSTR lpLibFileName) {
    if (lpLibFileName && _stricmp(FindFileNameA(lpLibFileName), "Game.dll") == 0 &&
        !g_gameDllInitialized.load(std::memory_order_acquire)) {
        HMODULE hGame = nullptr;
        std::error_code ec;
        if (!g_patchDir.empty() && fs::exists(g_patchDir / L"Game.dll", ec)) {
            hGame = LoadLibraryW((g_patchDir / L"Game.dll").c_str());
        }
        if (!hGame) {
            hGame = g_origLoadLibraryA_War3 ? g_origLoadLibraryA_War3(lpLibFileName) : LoadLibraryA(lpLibFileName);
        }
        if (hGame && !g_gameDllInitialized.exchange(true, std::memory_order_acq_rel)) {
            OnGameDllLoaded(hGame);
        }
        return hGame;
    }
    return g_origLoadLibraryA_War3 ? g_origLoadLibraryA_War3(lpLibFileName) : LoadLibraryA(lpLibFileName);
}

// ============================================================================
// Config & Command-Line Initialization
// ============================================================================
void ParseCommandLineAndPaths() {
    wchar_t exeBuf[4096] = {};
    const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, _countof(exeBuf));
    if (exeLen > 0 && exeLen < _countof(exeBuf)) {
        g_war3ExeDir = fs::path(std::wstring(exeBuf, exeLen)).parent_path();
    }

    const auto argv = wc3_common::TokenizeWideCommandLine(GetCommandLineW());
    for (size_t i = 1; i < argv.size(); ++i) {
        if (_wcsicmp(argv[i].c_str(), L"-kkwe") == 0 && i + 1 < argv.size()) g_ydweRoot = fs::path(argv[++i]);
        else if (_wcsicmp(argv[i].c_str(), L"-window") == 0) g_cmdWindowed = true;
        else if (_wcsicmp(argv[i].c_str(), L"-auto") == 0) g_cmdAuto = true;
        else if (_wcsicmp(argv[i].c_str(), L"-vpath") == 0 && i + 1 < argv.size()) g_cmdVirtualPath = argv[++i];
    }

    if (g_ydweRoot.empty() && g_hSelfModule) {
        wchar_t selfBuf[4096] = {};
        const DWORD selfLen = GetModuleFileNameW(g_hSelfModule, selfBuf, _countof(selfBuf));
        if (selfLen > 0 && selfLen < _countof(selfBuf)) {
            g_ydweRoot = fs::path(std::wstring(selfBuf, selfLen)).parent_path().parent_path().parent_path();
        }
    }
    if (!g_ydweRoot.empty()) wc3_common::PrependToPathEnv((g_ydweRoot / L"bin").wstring());
}

void ParseEverConfig() {
    if (!g_ydweRoot.empty()) {
        std::string patchOption, patchDirName;
        static const struct { const char* key; bool* dst; } kBoolOpts[] = {
            { "LaunchWindowed",              &g_launchWindowed },
            { "LaunchFullWindowed",          &g_launchFullWindowed },
            { "LaunchWideScreenSupport",     &g_launchWideScreenSupport },
            { "LaunchLockingMouse",          &g_launchLockingMouse },
            { "LaunchFixedRatioWindowed",    &g_launchFixedRatioWindowed },
            { "LaunchDisableSecurityAccess", &g_launchDisableSecurityAccess },
            { "EnableMapSlk",                &g_enableMapSlk },
        };
        wc3_common::ParseSimpleIniFile((g_ydweRoot / L"bin" / L"EverConfig.cfg").wstring(),
            [&](const std::string& sec, const std::string& key, const std::string& val) {
                if (sec == "MapTest") {
                    if (key == "LaunchRenderingEngine") { g_enableDirect3D9 = (val == "Direct3D 9"); return; }
                    if (key == "VirtualMpq") { g_virtualMpq = wc3_common::Utf8OrAcpToWide(val); return; }
                    if (key == "VirtualPath") { g_virtualPath = wc3_common::Utf8OrAcpToWide(val); return; }
                    for (const auto& opt : kBoolOpts) {
                        if (key == opt.key) { *opt.dst = (val != "0"); return; }
                    }
                } else if (sec == "War3Patch") {
                    if (key == "Option") patchOption = val;
                    else if (key == "DirName") patchDirName = val;
                }
            });

        if (patchOption == "2" && !patchDirName.empty()) {
            std::error_code ec;
            const std::wstring wideDirName = wc3_common::Utf8OrAcpToWide(patchDirName);
            fs::path candidate = g_ydweRoot / L"share" / L"patch" / wideDirName;
            if (!fs::exists(candidate, ec) && !g_war3ExeDir.empty()) {
                const fs::path fallback = g_war3ExeDir / L"war3launch" / L"share" / L"patch" / wideDirName;
                if (fs::exists(fallback, ec)) candidate = fallback;
            }
            g_patchDir = std::move(candidate);
        }
    }

    if (g_cmdWindowed) g_launchWindowed = true;
    if (!g_cmdVirtualPath.empty()) g_virtualPath = g_cmdVirtualPath;
    g_isConfigParsed = 1;
}

void InitializeLoader() {
    ParseCommandLineAndPaths();
    ParseEverConfig();
    if (HMODULE hExe = GetModuleHandleW(nullptr)) {
        wc3_common::PatchModuleIatByName(hExe, "kernel32.dll", "LoadLibraryA",
            reinterpret_cast<void*>(&HookLoadLibraryA_War3), reinterpret_cast<void**>(&g_origLoadLibraryA_War3));
    }
}
} // namespace

extern "C" const char* __cdecl PluginName() { return "yd_loader"; }
extern "C" uint8_t __cdecl IsConfigParsed() { return g_isConfigParsed; }

extern "C" void __cdecl Initialize() {
    HMODULE hExistingGame = GetModuleHandleW(L"Game.dll");
    if (hExistingGame && GetProcAddress(hExistingGame, "GameMain") != nullptr) {
        if (!g_gameDllInitialized.exchange(true, std::memory_order_acq_rel)) {
            OnGameDllLoaded(hExistingGame);
        }
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_hSelfModule = hModule;
        InitializeLoader();
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        g_stopMouseLock.store(true, std::memory_order_release);
        if (lpReserved == nullptr && !g_gameDllInitialized.load(std::memory_order_acquire) && g_origLoadLibraryA_War3) {
            if (HMODULE hExe = GetModuleHandleW(nullptr)) {
                wc3_common::RestoreModuleIatIfCurrent(
                    hExe, "kernel32.dll", "LoadLibraryA",
                    reinterpret_cast<void*>(&HookLoadLibraryA_War3),
                    reinterpret_cast<void*>(g_origLoadLibraryA_War3));
            }
            g_origLoadLibraryA_War3 = nullptr;
        }
    }
    return TRUE;
}

#include <Windows.h>
namespace Fixture {
unsigned modifiers=0;
SHORT WINAPI Key(int key){return ((key==VK_CONTROL&&(modifiers&1))||(key==VK_MENU&&(modifiers&2))||(key==VK_SHIFT&&(modifiers&4))||(key==VK_LWIN&&(modifiers&8)))?static_cast<SHORT>(0x8000):0;}
HWND WINAPI Foreground(){return reinterpret_cast<HWND>(1);}
HWND WINAPI Ancestor(HWND window,UINT){return window;}
BOOL WINAPI Iconic(HWND){return FALSE;}
BYTE* recoveryMemory=nullptr;bool failWrite=false,failRollback=false;
bool failProtectionRestore=false;unsigned firstProtectCalls=0;
bool pauseUnavailable=false,writeRefused=false;BYTE* rejectedWrite=nullptr;BYTE* rejectedRollback=nullptr;
FARPROC WINAPI Procedure(HMODULE module,LPCSTR name){if(pauseUnavailable&&reinterpret_cast<uintptr_t>(name)>65535&&lstrcmpA(name,"NtGetNextThread")==0)return nullptr;return GetProcAddress(module,name);}
BOOL WINAPI Protect(LPVOID address,SIZE_T bytes,DWORD protection,PDWORD previous){
    if(protection==PAGE_EXECUTE_READWRITE&&address==rejectedWrite){writeRefused=true;SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    if(protection==PAGE_EXECUTE_READWRITE&&writeRefused&&address==rejectedRollback){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    if(recoveryMemory&&protection==PAGE_EXECUTE_READWRITE){
        if(address==recoveryMemory+0x100&&failProtectionRestore&&++firstProtectCalls==2){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
        if(address==recoveryMemory+0x200&&failWrite){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
        if(address==recoveryMemory+0x100&&failRollback&&recoveryMemory[0x100]==0xCC){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    }
    return VirtualProtect(address,bytes,protection,previous);
}
}
#define GetKeyState Fixture::Key
#define GetForegroundWindow Fixture::Foreground
#define GetAncestor Fixture::Ancestor
#define IsIconic Fixture::Iconic
#define VirtualProtect Fixture::Protect
#define GetProcAddress Fixture::Procedure
#include "../../dllloader/dllloader/MapReveal.cpp"
#undef GetKeyState
#undef GetForegroundWindow
#undef GetAncestor
#undef IsIconic
#undef VirtualProtect
#undef GetProcAddress
#include "../../dllloader/dllloader/GameShortcutReservation.h"
#include <iostream>
#include <limits>
#include "MapRevealRecoveryCases.h"
#include "MapRevealReloadCases.h"

int main() {
    int failures = 0;
    auto check = [&](bool condition, const char* message) {
        std::cout << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        failures += !condition;
    };
    using namespace MapReveal;
    static float sharedDelta=0;
    g_cameraAdjustment=[](float delta){sharedDelta=delta;return true;};
    g_settings.cameraStep=125;Camera(true);
    check(sharedDelta==125,"Map reveal forwards zoom to the shared camera without invoking a game native");
    Camera(false);check(sharedDelta==-125,"Both zoom directions use the shared distance controller");
    g_cameraAdjustment=nullptr;g_settings=MapRevealSettings{};
    MapRevealSettings defaults;
    check(defaults.Valid() && defaults.cameraStep == 100 && defaults.Key(defaults.toggleKey) == VK_F5 &&
        defaults.Key(defaults.fogKey) == VK_F6, "Built-in map reveal preserves legacy keys and camera step");
    for (auto json : { R"({"CameraStep":49})", R"({"CameraStep":1001})", R"({"CameraStep":1.5})",
        R"({"FogMode":2})", R"({"ToggleKey":"A"})", R"({"FogKey":"F5"})", R"({"EnemyPings":"false"})", R"(null)" }) {
        bool rejected = false;
        try { MapRevealSettings::Parse(nlohmann::json::parse(json)); } catch (...) { rejected = true; }
        check(rejected, "Invalid detailed map reveal settings are rejected");
    }
    g_settings = defaults;
    g_patches = BuildPatches(defaults);
    check(g_patches.size() == 23, "All legacy patches are retained with duplicate writes coalesced");
    auto disabled = defaults;
    disabled.clickableUnits = false; disabled.enemyPings = false; disabled.enableTrade = false; disabled.dotaAHBypass = false;
    check(BuildPatches(disabled).size() == 14, "Each optional legacy patch group can be disabled independently");
    disabled.revealUnits = false;
    check(BuildPatches(disabled).empty(), "Disabling all display groups leaves native instructions untouched");
    g_patches.push_back({ 0x740420, { 0x74, 0x04 }, { 0x90, 0x90 } });
    g_patches.push_back({ 0x3B9479, { 0x66, 0x23, 0xC3 }, { 0x66, 0x09, 0xD8 } });
    // Map the real supplied game for instruction/version verification without running its entry point.
    HMODULE actual = LoadLibraryExW(L"../../../plugin/Game.dll", nullptr, DONT_RESOLVE_DLL_REFERENCES);
    DWORD ms = 0, ls = 0;
    check(actual && ReadVersion(actual, ms, ls) && SupportedImage(actual, ms, ls),
        "Every selected patch and camera signature matches the actual supplied Game.dll 1.27a");
    check(actual && !SupportedImage(actual, MAKELONG(26, 1), ls) && !SupportedImage(actual, ms, 52241),
        "A different game version cannot receive the fixed-offset patches");
    if (actual) FreeLibrary(actual);

    BYTE* memory = static_cast<BYTE*>(VirtualAlloc(nullptr, 0xC00000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!memory) return 1;
    g_game = reinterpret_cast<uintptr_t>(memory);
    for (const auto& p : g_patches) {
        std::memcpy(memory + p.rva, p.original.data(), p.original.size());
        g_current.push_back(p.original);
    }
    check(Apply(true, 0), "Enabling map reveal applies a verified complete transition");
    check(std::all_of(g_patches.begin(), g_patches.end() - 2, [&](const Patch& p) { return Matches(g_game + p.rva, p.enabled); }) &&
        Matches(g_game + 0x740420, {0x74, 0x04}), "Normal fog mode leaves both fog instructions original");
    check(memory[0x1BFF01] == 0x71, "Overlapping legacy writes retain the DLL's final byte rather than the first one");
    check(Apply(true, 1) && memory[0x740420] == 0x90 && memory[0x3B947A] == 0x09,
        "Fog removal uses both verified legacy fog patches");
    check(Apply(false, 0) && std::all_of(g_patches.begin(), g_patches.end(), [&](const Patch& p) { return Matches(g_game + p.rva, p.original); }),
        "Turning off restores all selected features and fog byte for byte");
    memory[g_patches.back().rva] = 0xCC;
    check(!Apply(true, 1) && memory[g_patches.front().rva] == g_patches.front().original.front(),
        "A mismatch at the last patch rejects the transition before any early patch is changed");
    memory[g_patches.back().rva] = g_patches.back().original.front();
    Apply(true, 1);
    memory[g_patches.front().rva] = 0xCC;
    check(!Change(false, 0) && g_faulted && memory[g_patches.front().rva] == 0xCC &&
        Matches(g_game + g_patches.back().rva, g_patches.back().original),
        "A competing patch is preserved while remaining owned changes are restored and the feature stops");
    g_faulted = false;
    memory[g_patches.front().rva] = g_patches.front().original.front();
    g_current.front() = g_patches.front().original;
    DWORD old = 0;
    VirtualProtect(memory + g_patches.back().rva, 4096, PAGE_NOACCESS, &old);
    check(!Apply(true, 1), "Unreadable patch pages fail safely without accessing guarded memory");
    DWORD ignored = 0; VirtualProtect(memory + g_patches.back().rva, 4096, old, &ignored);
    check(NextCamera(9950, true) == 10000 && NextCamera(275, false) == 250 && NextCamera(1650, true) == 1750 &&
        NextCamera(std::numeric_limits<float>::infinity(), true) == 0,
        "Camera changes preserve the configured step, clamp to usable limits and reject non-finite values");

    // Recreate the exact context chain used by the original DLL and exercise match lifecycle transitions.
    *reinterpret_cast<DWORD*>(memory + kContext) = static_cast<DWORD>(g_game + 0x1000);
    *reinterpret_cast<DWORD*>(memory + 0x1034) = static_cast<DWORD>(g_game + 0x2000);
    *reinterpret_cast<DWORD*>(memory + 0x2010) = static_cast<DWORD>(g_game + 0x3000);
    *reinterpret_cast<DWORD*>(memory + 0x3008) = static_cast<DWORD>(g_game + 0x4000);
    *reinterpret_cast<DWORD*>(memory + 0x4278) = 4;
    *reinterpret_cast<DWORD*>(memory + kWar3) = 1; *reinterpret_cast<DWORD*>(memory + kUi) = static_cast<DWORD>(g_game+0x6000);
    *reinterpret_cast<DWORD*>(memory+0x6000+0x3FC)=static_cast<DWORD>(g_game+0x7000);
    *reinterpret_cast<DWORD*>(memory+0x7000+0x1DC)=0;
    g_settings.startEnabled = false; Tick();
    check(g_inMatch && !g_enabled, "Entering a match can wait for the user's toggle instead of automatically revealing");
    *reinterpret_cast<DWORD*>(memory + 0x4278) = 0; Tick();
    g_settings.startEnabled = true; g_settings.fogMode = 1;
    *reinterpret_cast<DWORD*>(memory + 0x4278) = 4; Tick();
    check(g_inMatch && g_enabled && g_fog == 1, "A new match reapplies the saved startup and fog settings");
    *reinterpret_cast<DWORD*>(memory + kContext) = 0; Tick();
    check(!g_inMatch && !g_enabled && Matches(g_game + g_patches.front().rva, g_patches.front().original),
        "Leaving a match restores owned patches without dereferencing destroyed game objects");
    *reinterpret_cast<DWORD*>(memory + kChat) = 2;
    check(ChatState() == -1, "Unknown chat state cannot activate shortcuts");
    *reinterpret_cast<DWORD*>(memory+kContext)=static_cast<DWORD>(g_game+0x1000);
    *reinterpret_cast<DWORD*>(memory+0x4278)=4;*reinterpret_cast<DWORD*>(memory+kChat)=0;
    g_settings=defaults;g_settings.showMessages=false;g_settings.startEnabled=false;g_inMatch=true;g_enabled=false;g_fog=0;g_chatEntered=false;
    g_cameraAdjustment=[](float delta){sharedDelta=delta;return true;};
    const auto press=[](WPARAM key,unsigned modifiers,LPARAM flags=0){Fixture::modifiers=modifiers;MSG message{};message.hwnd=Fixture::Foreground();message.message=WM_KEYDOWN;message.wParam=key;message.lParam=flags;Handle(message);return message.message;};
    press(VK_F5,4);check(!g_enabled,"Shift F5 cannot also trigger the unmodified map toggle");
    Change(false,0);
    press(VK_F5,0);check(g_enabled,"the original unmodified map toggle remains available");
    press(VK_F6,4);check(g_fog==0,"Shift F6 cannot also trigger the unmodified fog toggle");
    Change(true,0);
    press(VK_F6,0);check(g_fog==1,"the original unmodified fog toggle remains available");
    g_settings.increaseKey="F8";g_settings.decreaseKey="F9";sharedDelta=0;
    press(VK_F8,4);press(VK_F9,4);check(sharedDelta==0,"Shift camera function keys cannot also invoke plain distance shortcuts");
    press(VK_F8,0);check(sharedDelta==100,"unmodified camera increase retains its saved step");
    press(VK_F9,0);check(sharedDelta==-100,"unmodified camera decrease retains its saved step");
    g_settings.increaseKey="Plus";g_settings.decreaseKey="Minus";sharedDelta=0;
    press(VK_OEM_PLUS,4);check(sharedDelta==100,"Shift plus retains the physical keyboard plus shortcut");
    sharedDelta=0;press(VK_OEM_MINUS,4);check(sharedDelta==0,"Shift minus does not trigger the unmodified minus binding");
    press(VK_OEM_MINUS,0);check(sharedDelta==-100,"unmodified minus retains the distance shortcut");
    g_settings.increaseKey="NumPlus";sharedDelta=0;press(VK_ADD,4);check(sharedDelta==0,"numpad plus does not inherit the physical Shift plus exception");
    press(VK_ADD,0);check(sharedDelta==100,"unmodified numpad plus retains the distance shortcut");
    g_enabled=false;press(VK_F5,1);press(VK_F5,2);press(VK_F5,8);check(!g_enabled,"Ctrl Alt and Win function keys still cannot trigger unmodified map shortcuts");
    GameShortcutReservation::callback=[](HWND,UINT,WPARAM,LPARAM){return true;};
    check(press(VK_F5,0)==WM_KEYDOWN&&!g_enabled,"map shortcuts yield a reserved physical key without consuming its original event");
    GameShortcutReservation::callback=nullptr;
    g_settings.toggleKey="F7";
    check(press(VK_F7,0)==WM_NULL,"a handled custom F7 map shortcut cannot fall through to another F7 window repair");
    sharedDelta=0;check(press(VK_ADD,0)==WM_NULL&&sharedDelta==100,"a handled camera shortcut consumes only its owned physical event");
    check(press(VK_F10,0)==WM_KEYDOWN,"unrelated physical events remain available to the game and other helpers");
    press(VK_RETURN,4);check(g_chatEntered,"Shift Enter still enters the fallback chat state when native chat detection is delayed");
    press(VK_ESCAPE,0);check(!g_chatEntered,"Escape still closes the fallback chat state");
    g_transitionBusy=true;g_pendingEnabled=false;g_pendingFog=0;Tick();
    check(!g_transitionBusy&&!g_enabled&&g_fog==0,"a temporarily busy raw-code transition retries its exact desired state instead of losing a startup or shortcut request");
    g_hook=reinterpret_cast<HHOOK>(1);g_owner=GetCurrentThreadId();
    auto live=g_settings;live.revealUnits=!live.revealUnits;live.clickableUnits=!live.clickableUnits;
    live.cameraStep=250;live.showMessages=false;
    const auto manualEnabled=g_enabled;const auto manualFog=g_fog;
    check(!Reload(live)&&g_settings.cameraStep==250&&g_settings.clickableUnits==live.clickableUnits&&g_enabled==manualEnabled&&g_fog==manualFog,"map reveal inner patch camera and message settings update live while retaining unchanged session toggles");
    const auto originalByte=memory[g_patches.front().rva];memory[g_patches.front().rva]=0xCC;
    live.cameraStep=300;check(Reload(live)&&g_settings.cameraStep==250&&memory[g_patches.front().rva]==0xCC,"foreign map-reveal instruction edits reject a live update and retain the previous settings");memory[g_patches.front().rva]=originalByte;
    g_hook=nullptr;
    Fixture::modifiers=0;g_cameraAdjustment=nullptr;
    // First-party native chat frame: no original game instruction is invoked.
    g_cameraAdjustment=[](float delta){sharedDelta=delta;return true;};
    *reinterpret_cast<DWORD*>(memory+kContext)=static_cast<DWORD>(g_game+0x1000);
    *reinterpret_cast<DWORD*>(memory+0x4278)=4;*reinterpret_cast<DWORD*>(memory+kWar3)=1;
    *reinterpret_cast<DWORD*>(memory+kUi)=static_cast<DWORD>(g_game+0x6000);
    *reinterpret_cast<DWORD*>(memory+0x6000+0x3FC)=static_cast<DWORD>(g_game+0x7000);
    *reinterpret_cast<DWORD*>(memory+kChat)=0;*reinterpret_cast<DWORD*>(memory+0x7000+0x1DC)=1;
    g_inMatch=true;g_faulted=false;g_chatEntered=false;g_settings=defaults;g_settings.startEnabled=false;g_settings.showMessages=false;
    sharedDelta=0;press(VK_OEM_PLUS,0);
    check(sharedDelta==0,"map camera never changes or consumes input while native chat is open with global zero");
    *reinterpret_cast<DWORD*>(memory+0x7000+0x1DC)=0;press(VK_OEM_PLUS,0);
    check(sharedDelta==100,"map camera resumes after an externally opened native chat frame closes");
    sharedDelta=0;*reinterpret_cast<DWORD*>(memory+0x6000+0x3FC)=1;press(VK_OEM_PLUS,0);
    check(sharedDelta==0,"an unreadable native chat frame blocks map shortcuts");
    MapRevealRecoveryCases(check);
    MapRevealReloadCases(check);
    // M-03: MapReveal bridge mode handles keys and Reload with zero WH_GETMESSAGE hooks, and auto-unhooks fallback hook when bridge activates.
    {
        g_game = reinterpret_cast<uintptr_t>(memory);
        g_patches = BuildPatches(defaults);
        g_patches.push_back({ 0x740420, { 0x74, 0x04 }, { 0x90, 0x90 } });
        g_patches.push_back({ 0x3B9479, { 0x66, 0x23, 0xC3 }, { 0x66, 0x09, 0xD8 } });
        g_current.clear();
        for (const auto& p : g_patches) { std::memcpy(memory + p.rva, p.original.data(), p.original.size()); g_current.push_back(p.original); }
        *reinterpret_cast<DWORD*>(memory + kContext) = static_cast<DWORD>(g_game + 0x1000);
        *reinterpret_cast<DWORD*>(memory + 0x1034) = static_cast<DWORD>(g_game + 0x2000);
        *reinterpret_cast<DWORD*>(memory + 0x2010) = static_cast<DWORD>(g_game + 0x3000);
        *reinterpret_cast<DWORD*>(memory + 0x3008) = static_cast<DWORD>(g_game + 0x4000);
        *reinterpret_cast<DWORD*>(memory + 0x4278) = 4;
        *reinterpret_cast<DWORD*>(memory + kWar3) = 1;
        *reinterpret_cast<DWORD*>(memory + kUi) = static_cast<DWORD>(g_game + 0x6000);
        *reinterpret_cast<DWORD*>(memory + 0x6000 + 0x3FC) = static_cast<DWORD>(g_game + 0x7000);
        *reinterpret_cast<DWORD*>(memory + 0x7000 + 0x1DC) = 0;
        *reinterpret_cast<DWORD*>(memory + kChat) = 0;
        g_settings = defaults; g_settings.showMessages = false; g_settings.startEnabled = false;
        g_inMatch = true; g_enabled = false; g_fog = 0; g_faulted = false; g_chatEntered = false;
        g_owner = GetCurrentThreadId(); g_hook = nullptr; g_useBridgeHooks = true;
        Fixture::modifiers = 0;
        GameWindowControlsBridge::owner.store(g_owner, std::memory_order_release);
        GameWindowControlsBridge::port.active = []() { return true; };
        GameWindowControlsBridge::mapReveal = { BridgeKey, UpgradeToBridge, DowngradeFromBridge };
        const bool toggleConsumed = GameWindowControlsBridge::mapReveal.onKey(Fixture::Foreground(), WM_KEYDOWN, VK_F5, 0);
        const bool fogConsumed = GameWindowControlsBridge::mapReveal.onKey(Fixture::Foreground(), WM_KEYDOWN, VK_F6, 0);
        const bool enabledAndFogged = g_enabled && g_fog == 1;
        const bool unrelatedNotConsumed = !GameWindowControlsBridge::mapReveal.onKey(Fixture::Foreground(), WM_KEYDOWN, VK_F10, 0);
        auto bridgeLive = g_settings; bridgeLive.cameraStep = 225;
        const bool reloadInBridge = (Reload(bridgeLive) == nullptr) && g_settings.cameraStep == 225 && g_hook == nullptr;
        Change(false, 0);
        // #202-5: Bridge and fallback hooks are strictly mutually exclusive; onBridgeAttached immediately upgrades and unhooks fallback WH_GETMESSAGE.
        MSG fbMsg{}; fbMsg.hwnd = Fixture::Foreground(); fbMsg.message = WM_KEYDOWN; fbMsg.wParam = VK_F5;
        Hook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&fbMsg));
        const bool fallbackIgnoredInBridge = !g_enabled && fbMsg.message == WM_KEYDOWN;
        g_useBridgeHooks = false;
        g_hook = SetWindowsHookExW(WH_GETMESSAGE, Hook, nullptr, g_owner);
        const bool hadFallbackHook = (g_hook != nullptr);
        const bool bridgeIgnoredInFallback = !GameWindowControlsBridge::mapReveal.onKey(Fixture::Foreground(), WM_KEYDOWN, VK_F5, 0) && !g_enabled;
        GameWindowControlsBridge::mapReveal.onBridgeAttached();
        const bool upgradedOnAttach = g_useBridgeHooks && (g_hook == nullptr);
        // onBridgeDetached immediately downgrades back to WH_GETMESSAGE so hotkeys never go dead after window detach.
        GameWindowControlsBridge::port.active = []() { return false; };
        GameWindowControlsBridge::mapReveal.onBridgeDetached();
        const bool downgradedOnDetach = !g_useBridgeHooks && (g_hook != nullptr);
        // Fallback auto-upgrade via Tick() when bridge becomes active again, and auto-downgrade via Tick() if bridge drops.
        GameWindowControlsBridge::port.active = []() { return true; };
        Tick();
        const bool upgradedAndUnhooked = g_useBridgeHooks && (g_hook == nullptr);
        GameWindowControlsBridge::port.active = []() { return false; };
        Tick();
        const bool downgradedOnTick = !g_useBridgeHooks && (g_hook != nullptr);
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
        Change(false, 0);
        GameWindowControlsBridge::mapReveal = {};
        GameWindowControlsBridge::port = {};
        GameWindowControlsBridge::owner.store(0, std::memory_order_release);
        g_useBridgeHooks = false; g_owner = 0;
        check(toggleConsumed && fogConsumed && enabledAndFogged && !g_enabled && unrelatedNotConsumed && reloadInBridge &&
              fallbackIgnoredInBridge && hadFallbackHook && bridgeIgnoredInFallback && upgradedOnAttach &&
              downgradedOnDetach && upgradedAndUnhooked && downgradedOnTick,
            "M-03 MapReveal operates with zero WH_GETMESSAGE hooks via GameWindowControlsBridge, enforces mutual exclusion, upgrades on attach/tick, and re-installs fallback hook on detach/inactive tick");
    }
    VirtualFree(memory, 0, MEM_RELEASE);
    std::cout << "Map reveal failures: " << failures << '\n';
    return failures ? 1 : 0;
}

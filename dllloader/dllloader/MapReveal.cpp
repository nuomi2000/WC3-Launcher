// Built-in map reveal module for Game.dll 1.27a.
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>
#include "MapReveal.h"
#include "CodePatchThreads.h"
#include "GameShortcutReservation.h"
#include "GameChatState.h"
#include "SmartCastSyntheticInput.h"
#include "GameWindowControlsBridge.h"
#include "LoaderWinUtils.h"
#pragma comment(lib, "User32.lib")

namespace MapReveal {
namespace {
struct Patch { DWORD rva; std::vector<BYTE> original, enabled; };
#include "MapRevealPatches.h"
constexpr DWORD kContext = 0xBE3740, kWar3 = 0xBE4238, kUi = 0xBE6350, kChat = 0xBDAA14;
constexpr DWORD kCameraGet = 0x1E19F0, kCameraSet = 0x1F4170, kPrint = 0x3577B0;
const BYTE kCameraGetBytes[] = { 0x55, 0x8B, 0xEC, 0x51, 0x33, 0xD2, 0x8D, 0x4A, 0x01 };
const BYTE kCameraSetBytes[] = { 0x55, 0x8B, 0xEC, 0x33, 0xD2, 0x8D, 0x4A, 0x01 };
uintptr_t g_game = 0;
std::vector<Patch> g_patches;
std::vector<std::vector<BYTE>> g_current;
MapRevealSettings g_settings;
CameraAdjustment g_cameraAdjustment = nullptr;
HHOOK g_hook = nullptr;
bool g_useBridgeHooks = false;
UINT_PTR g_timer = 0;
bool g_inMatch = false, g_enabled = false, g_faulted = false, g_chatEntered = false, g_enterHeld = false;
bool g_nativeChatObserved=false;
bool g_transitionBusy=false;
bool g_restorePending=false;
bool g_pendingEnabled=false;
int g_pendingFog=0;
int g_fog = 0;
DWORD g_owner = 0;

void Log(const char* text) {
    OutputDebugStringA(text);
    try {
        wchar_t path[32768]{};
        const DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
        if (!length || length >= _countof(path)) return;
        const auto logs = std::filesystem::path(path).parent_path() / L"Logs";
        std::error_code error;
        std::filesystem::create_directories(logs, error);
        if (!error) std::ofstream(logs / L"map-reveal.log", std::ios::app) << text << '\n';
    } catch (...) { }
}
DWORD Read(uintptr_t address) {
    __try { return *reinterpret_cast<const DWORD*>(address); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool InMatch() {
    uintptr_t node = Read(g_game + kContext);
    if (!node) return false;
    node = Read(node + 0x34); if (!node) return false;
    node = Read(node + 0x10); if (!node) return false;
    node = Read(node + 8); if (!node) return false;
    return Read(node + 0x278) == 4 && Read(g_game + kWar3) && Read(g_game + kUi);
}
int ChatState() {
    return GameChatState::Global(g_game);
}
GameChatState::Snapshot SyncChat() {
    const auto state=GameChatState::Query(g_game);
    if(state.frame==1)g_nativeChatObserved=true;
    else if(state.frame==0&&g_nativeChatObserved){g_nativeChatObserved=false;g_chatEntered=false;}
    return state;
}
bool Readable(uintptr_t address, size_t size, bool executable = false) {
    return LoaderWinUtils::IsMemoryAccessible(reinterpret_cast<const void*>(address), size, executable);
}
bool Matches(uintptr_t address, const std::vector<BYTE>& bytes) {
    return Readable(address, bytes.size(), true) && std::memcmp(reinterpret_cast<void*>(address), bytes.data(), bytes.size()) == 0;
}
bool Write(uintptr_t address, const std::vector<BYTE>& bytes) {
    DWORD old = 0, ignored = 0;
    auto target = reinterpret_cast<void*>(address);
    if (!VirtualProtect(target, bytes.size(), PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(target, bytes.data(), bytes.size());
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), target, bytes.size()) != FALSE;
    const bool protectedAgain = VirtualProtect(target, bytes.size(), old, &ignored) != FALSE;
    if(!protectedAgain)CodePatchThreads::fault.store(true,std::memory_order_release);
    return flushed && protectedAgain;
}
// All state is allocated by the caller before other threads are paused.
bool Rollback(const std::vector<Patch>& patches,const std::vector<std::vector<BYTE>>& previous,
    const std::vector<std::vector<BYTE>>& wanted,size_t through,std::vector<std::vector<BYTE>>& state){
    bool restored=true;
    for(size_t j=0;j<=through;++j){
        if(wanted[j]==previous[j])continue;
        const auto address=g_game+patches[j].rva;
        if(Matches(address,wanted[j])){
            const bool written=Write(address,previous[j]);restored=written&&restored;
            if(!Matches(address,previous[j]))std::copy(wanted[j].begin(),wanted[j].end(),state[j].begin());
        }else if(!Matches(address,previous[j]))restored=false;
    }
    return restored;
}
// Validate the entire transition before writing. Only restore bytes still owned by this module.
bool Apply(bool enabled, int fog) {
    g_transitionBusy=false;
    std::vector<std::vector<BYTE>> next;
    for (size_t i = 0; i < g_patches.size(); ++i) {
        const auto& patch = g_patches[i];
        if (!Matches(g_game + patch.rva, g_current[i])) return false;
        next.push_back(enabled && (i < g_patches.size() - 2 || fog == 1) ? patch.enabled : patch.original);
    }
    std::vector<CodePatchThreads::Range> ranges;
    auto rollbackState=g_current;
    for(size_t i=0;i<next.size();++i)if(next[i]!=g_current[i])ranges.push_back({g_game+g_patches[i].rva,next[i].size()});
    CodePatchThreads::Pause threads(!ranges.empty());
    if(!ranges.empty()&&!threads.Stop(ranges.data(),ranges.size())){g_transitionBusy=true;return false;}
    for(size_t i=0;i<g_patches.size();++i)if(!Matches(g_game+g_patches[i].rva,g_current[i]))return false;
    for (size_t i = 0; i < g_patches.size(); ++i) {
        if (next[i] == g_current[i]) continue;
        if (!Write(g_game + g_patches[i].rva, next[i])) {
            const bool restored=Rollback(g_patches,g_current,next,i,rollbackState);
            threads.Resume();g_current.swap(rollbackState);
            if(!restored)CodePatchThreads::fault.store(true,std::memory_order_release);
            return false;
        }
    }
    threads.Resume();

    g_current = std::move(next);
    return true;
}
bool RestoreOwned() {
    g_transitionBusy=false;
    std::vector<CodePatchThreads::Range> ranges;
    std::vector<size_t> owned;
    auto restoredState=g_current;
    for(size_t i=0;i<g_patches.size();++i){
        const auto& patch=g_patches[i];
        if(g_current[i]!=patch.original&&Matches(g_game+patch.rva,g_current[i])){
            ranges.push_back({g_game+patch.rva,patch.original.size()});owned.push_back(i);
        }
    }
    CodePatchThreads::Pause threads(!ranges.empty());
    if(!ranges.empty()&&!threads.Stop(ranges.data(),ranges.size())){g_transitionBusy=true;return false;}
    bool restored=true;
    for(const auto i:owned){
        const auto& patch=g_patches[i];const auto address=g_game+patch.rva;
        if(!Matches(address,g_current[i]))continue; // Preserve a newer external owner.
        const bool written=Write(address,patch.original);restored=written&&restored;
        if(Matches(address,patch.original))std::copy(patch.original.begin(),patch.original.end(),restoredState[i].begin());
    }
    threads.Resume();g_current.swap(restoredState);
    if(!restored)CodePatchThreads::fault.store(true,std::memory_order_release);
    return restored;
}
bool Change(bool enabled, int fog) {
    if (!Apply(enabled, fog)) {
        if(g_transitionBusy){g_pendingEnabled=enabled;g_pendingFog=fog;return false;}
        g_faulted=true;g_enabled=false;g_restorePending=!RestoreOwned();
        Log(CodePatchThreads::fault.load(std::memory_order_acquire)?"Map reveal stopped; an instruction update did not fully recover, restart the game.":g_restorePending?(g_transitionBusy?"Map reveal stopped; owned restoration deferred until instruction ranges are idle.":
            "Map reveal stopped; owned restoration incomplete, restart the game."):
            "Map reveal stopped: an instruction changed or a patch write failed; owned bytes restored.");
        return false;
    }
    g_enabled = enabled; g_fog = fog;
    return true;
}
void Print(const char* message) {
    if (!g_settings.showMessages || !InMatch()) return;
    __try {
        const uintptr_t ui = Read(g_game + kUi), print = g_game + kPrint;
        const float duration = 5.0f;
        __asm {
            push 0FFFFFFFFh
            push duration
            push message
            mov ecx, ui
            call print
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { }
}
float NextCamera(float current, bool increase) {
    if (!std::isfinite(current)) return 0;
    return std::clamp(current + (increase ? g_settings.cameraStep : -g_settings.cameraStep), 250.0f, 10000.0f);
}
void Camera(bool increase) {
    if(g_cameraAdjustment&&g_cameraAdjustment(static_cast<float>(increase?g_settings.cameraStep:-g_settings.cameraStep)))return;
    __try {
        DWORD raw = reinterpret_cast<DWORD(__cdecl*)(int)>(g_game + kCameraGet)(0);
        float current = 0; std::memcpy(&current, &raw, sizeof(current));
        float target = NextCamera(current, increase), transition = 0.5f;
        if (target) reinterpret_cast<void(__cdecl*)(int, float*, float*)>(g_game + kCameraSet)(0, &target, &transition);
    } __except (EXCEPTION_EXECUTE_HANDLER) { Log("Map reveal: camera operation skipped because the game state changed."); }
}
void Handle(MSG& message);
LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l);
void UpgradeToBridge();
void DowngradeFromBridge();
bool BridgeKey(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_useBridgeHooks || (message != WM_KEYDOWN && message != WM_KEYUP)) return false;
    MSG msg{};
    msg.hwnd = window;
    msg.message = message;
    msg.wParam = wParam;
    msg.lParam = lParam;
    Handle(msg);
    return msg.message == WM_NULL;
}
void UpgradeToBridge() {
    if (!g_useBridgeHooks && (!g_owner || g_owner == GetCurrentThreadId()) && GameWindowControlsBridge::Active()) {
        GameWindowControlsBridge::mapReveal = { BridgeKey, UpgradeToBridge, DowngradeFromBridge };
        g_useBridgeHooks = true;
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    }
}
void DowngradeFromBridge() {
    if (!g_useBridgeHooks || (g_owner && g_owner != GetCurrentThreadId())) return;
    g_useBridgeHooks = false;
    const DWORD tid = g_owner ? g_owner : GetCurrentThreadId();
    if (!g_hook) g_hook = SetWindowsHookExW(WH_GETMESSAGE, Hook, nullptr, tid);
}
void Tick() {
    if (g_useBridgeHooks && !GameWindowControlsBridge::Active()) {
        DowngradeFromBridge();
    } else {
        UpgradeToBridge();
    }
    if (g_faulted) {
        if(g_restorePending&&RestoreOwned()){g_restorePending=false;Log("Map reveal: deferred owned restoration completed; feature remains stopped.");}
        return;
    }
    const bool match = InMatch();
    if(match)SyncChat();
    if (match == g_inMatch) {
        if(g_transitionBusy)Change(match&&g_pendingEnabled,match?g_pendingFog:0);
        return;
    }
    if (!match) {
        const bool restored=Change(false,0);g_chatEntered=false;g_enterHeld=false;g_nativeChatObserved=false;
        if(restored)Log("Map reveal: match ended; original instructions restored.");
        else if(!g_faulted&&g_transitionBusy)Log("Map reveal: match ended; instruction restoration is pending.");
    } else if (Change(g_settings.startEnabled, g_settings.fogMode)) {
        Log(g_enabled ? "Map reveal: match started; selected features enabled." : "Map reveal: match started; waiting for toggle key.");
    }
    g_inMatch = match;
}
void CALLBACK Timer(HWND, UINT, UINT_PTR, DWORD) { Tick(); }
bool Foreground(HWND window) {
    return window && GetAncestor(window, GA_ROOT) == GetForegroundWindow() && !IsIconic(GetForegroundWindow());
}
void Handle(MSG& message) {
    const bool down = message.message == WM_KEYDOWN;
    const bool up = message.message == WM_KEYUP;
    if (!down && !up) return;
    if (SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(message.hwnd, message.message, message.wParam, message.lParam)) return;
    Tick();
    if (message.wParam == VK_RETURN && up) { g_enterHeld = false; return; }
    if (!down || (message.lParam & (1L << 30))) return;
    if (!g_inMatch || g_faulted || !Foreground(message.hwnd)) return;
    const auto chat=SyncChat();
    if ((GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000) ||
        (GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) return;
    if (message.wParam == VK_RETURN) {
        if (!g_enterHeld) g_chatEntered = !(g_chatEntered || chat.global == 1 || chat.frame == 1);
        g_enterHeld = true; return;
    }
    if (message.wParam == VK_ESCAPE) { g_chatEntered = false; return; }
    if (g_chatEntered || !chat.Closed()) return;
    // OEM plus often needs Shift to type '+'. Other physical shortcuts are
    // unmodified, matching their registration in SharedHotkeyOwnership.
    if ((GetKeyState(VK_SHIFT)&0x8000)&&message.wParam!=VK_OEM_PLUS) return;
    if (GameShortcutReservation::Reserved(message.hwnd,message.message,message.wParam,message.lParam)) return;
    if (message.wParam == MapRevealSettings::Key(g_settings.toggleKey)) {
        if (Change(!g_enabled, g_enabled ? 0 : g_settings.fogMode)) Print(g_enabled ? "開圖已啟用" : "開圖已關閉");
    } else if (message.wParam == MapRevealSettings::Key(g_settings.fogKey) && g_enabled) {
        if (Change(true, 1 - g_fog)) Print(g_fog ? "迷霧已移除" : "迷霧已恢復");
    } else if (g_settings.cameraEnabled && message.wParam == MapRevealSettings::Key(g_settings.increaseKey)) Camera(true);
    else if (g_settings.cameraEnabled && message.wParam == MapRevealSettings::Key(g_settings.decreaseKey)) Camera(false);
    else return;
    // Only an action owned and handled here is consumed. In particular a
    // custom F7 binding must not reach either window-repair implementation.
    message.message=WM_NULL;message.wParam=0;message.lParam=0;
}
LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l) {
    if (!g_useBridgeHooks && code == HC_ACTION && w == PM_REMOVE) {
        auto* m = reinterpret_cast<MSG*>(l);
        if (m->message == WM_KEYDOWN || m->message == WM_KEYUP) Handle(*m);
    }
    return CallNextHookEx(g_hook, code, w, l);
}
bool SupportedImage(HMODULE module, DWORD ms, DWORD ls) {
    if (ms != MAKELONG(27, 1) || ls != MAKELONG(52240, 0) ||
        !LoaderWinUtils::ValidatePe32Image(module, kUi + 4)) return false;
    const auto base = reinterpret_cast<uintptr_t>(module);
    for (const auto& p : g_patches) if (!Matches(base + p.rva, p.original)) return false;
    for (auto rva : { kContext, kWar3, kUi, kChat }) if (!Readable(base + rva, 4)) return false;
    if (g_settings.showMessages && !Readable(base + kPrint, 12, true)) return false;
    return !g_settings.cameraEnabled ||
        (Matches(base + kCameraGet, { std::begin(kCameraGetBytes), std::end(kCameraGetBytes) }) &&
         Matches(base + kCameraSet, { std::begin(kCameraSetBytes), std::end(kCameraSetBytes) }));
}
bool ReadVersion(HMODULE module, DWORD& ms, DWORD& ls) {
    return LoaderWinUtils::ReadModuleVersionDword(module, ms, ls);
}
} // namespace
const char* Initialize(const MapRevealSettings& settings, CameraAdjustment cameraAdjustment) {
    if (!settings.Valid()) return "Invalid map reveal settings";
    if (g_hook || g_useBridgeHooks) return nullptr;
    if (GetModuleHandleW(L"SodaFat.dll")) return "Standalone SodaFat.dll already loaded; built-in map reveal skipped";
    g_settings = settings;
    g_patches = BuildPatches(settings);
    g_patches.push_back({ 0x740420, { 0x74, 0x04 }, { 0x90, 0x90 } });
    g_patches.push_back({ 0x3B9479, { 0x66, 0x23, 0xC3 }, { 0x66, 0x09, 0xD8 } });
    HMODULE game = GetModuleHandleW(L"Game.dll"); DWORD ms = 0, ls = 0;
    if (!game || !ReadVersion(game, ms, ls) || !SupportedImage(game, ms, ls))
        return "Map reveal requires Game.dll 1.27.0.52240 and matching original instructions; see Logs/map-reveal.log";
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&Initialize), &self)) return "Cannot pin built-in map reveal";
    g_game = reinterpret_cast<uintptr_t>(game); g_current.clear();
    for (const auto& p : g_patches) g_current.push_back(p.original);
    g_cameraAdjustment = cameraAdjustment;
    g_owner = GetCurrentThreadId();
    GameWindowControlsBridge::mapReveal = { BridgeKey, UpgradeToBridge, DowngradeFromBridge };
    const bool useBridge = GameWindowControlsBridge::Active();
    if (!useBridge) {
        g_hook = SetWindowsHookExW(WH_GETMESSAGE, Hook, nullptr, g_owner);
        if (!g_hook) { GameWindowControlsBridge::mapReveal = {}; return "Map reveal message hook failed"; }
    }
    g_timer = SetTimer(nullptr, 0, 100, Timer);
    if (!g_timer) {
        GameWindowControlsBridge::mapReveal = {};
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
        return "Map reveal match timer failed";
    }
    g_useBridgeHooks = useBridge;
    Log("Built-in map reveal initialized; no external SodaFat.dll loaded.");
    return nullptr;
}
const char* Reload(const MapRevealSettings& settings){
    if(g_faulted){
        if(settings==g_settings)return nullptr;
        return "Map reveal is not ready on this thread";
    }
    if((!g_hook&&!g_useBridgeHooks)||g_owner!=GetCurrentThreadId())return "Map reveal is not ready on this thread";
    if(!settings.Valid())return "Invalid map reveal settings";
    if(g_transitionBusy){CodePatchThreads::busy=true;return "Map reveal transition is still pending";}
    if(InMatch()!=g_inMatch){CodePatchThreads::busy=true;return "Map reveal match transition is busy";}
    if((settings.cameraEnabled&&!g_cameraAdjustment&&(!Matches(g_game+kCameraGet,{std::begin(kCameraGetBytes),std::end(kCameraGetBytes)})||!Matches(g_game+kCameraSet,{std::begin(kCameraSetBytes),std::end(kCameraSetBytes)})))||
        (settings.showMessages&&!Readable(g_game+kPrint,12,true)))return "Map reveal optional bindings changed";
    auto nextSettings=settings;
    auto next=BuildPatches(settings);
    next.push_back({0x740420,{0x74,0x04},{0x90,0x90}});
    next.push_back({0x3B9479,{0x66,0x23,0xC3},{0x66,0x09,0xD8}});
    const bool enabled=g_inMatch&&(settings.startEnabled!=g_settings.startEnabled?settings.startEnabled:g_enabled);
    const int fog=settings.fogMode!=g_settings.fogMode?settings.fogMode:g_fog;
    std::vector<Patch> transitions=g_patches;
    std::vector<std::vector<BYTE>> previous=g_current,wanted;
    for(size_t i=0;i<g_patches.size();++i)if(!Matches(g_game+g_patches[i].rva,g_current[i]))return "Map reveal instructions are no longer owned";
    for(const auto& patch:next)if(std::none_of(g_patches.begin(),g_patches.end(),[&](const auto& old){return old.rva==patch.rva;})){
        if(!Matches(g_game+patch.rva,patch.original))return "New map reveal instructions do not match";
        transitions.push_back(patch);previous.push_back(patch.original);
    }
    for(const auto& patch:transitions){
        const auto found=std::find_if(next.begin(),next.end(),[&](const auto& item){return item.rva==patch.rva;});
        const bool fogPatch=patch.rva==0x740420||patch.rva==0x3B9479;
        wanted.push_back(found!=next.end()&&enabled&&(!fogPatch||fog==1)?found->enabled:patch.original);
    }
    std::vector<std::vector<BYTE>> nextCurrent;
    for(const auto& patch:next){const auto found=std::find_if(transitions.begin(),transitions.end(),[&](const auto& item){return item.rva==patch.rva;});nextCurrent.push_back(wanted[static_cast<size_t>(found-transitions.begin())]);}
    auto rollbackState=previous;
    std::vector<CodePatchThreads::Range> ranges;
    for(size_t i=0;i<transitions.size();++i)if(wanted[i]!=previous[i])ranges.push_back({g_game+transitions[i].rva,wanted[i].size()});
    CodePatchThreads::Pause threads(!ranges.empty());
    if(!ranges.empty()&&!threads.Stop(ranges.data(),ranges.size()))return "Instruction update is busy on another thread";
    for(size_t i=0;i<transitions.size();++i)if(!Matches(g_game+transitions[i].rva,previous[i]))return "Map reveal instructions changed before publication";
    for(size_t i=0;i<transitions.size();++i)if(wanted[i]!=previous[i]&&!Write(g_game+transitions[i].rva,wanted[i])){
        const bool restored=Rollback(transitions,previous,wanted,i,rollbackState);
        threads.Resume();
        if(!restored||CodePatchThreads::fault.load(std::memory_order_acquire)){
            // Keep even newly introduced patches until every owned byte can be restored.
            g_patches.swap(transitions);g_current.swap(rollbackState);
            CodePatchThreads::fault.store(true,std::memory_order_release);g_faulted=true;g_enabled=false;g_restorePending=true;
            Log("Map reveal: live update recovery is incomplete; owned restoration pending, restart the game.");
        }
        return "Map reveal transition failed; restart if rollback could not finish";
    }
    threads.Resume();
    using std::swap;swap(g_settings,nextSettings);swap(g_patches,next);swap(g_current,nextCurrent);
    g_enabled=enabled;g_fog=fog;g_transitionBusy=false;return nullptr;
}
void RequestStop() {
    if (g_timer && GetCurrentThreadId() == g_owner) { KillTimer(nullptr, g_timer); g_timer = 0; }
    if (g_useBridgeHooks || GameWindowControlsBridge::mapReveal.onKey == BridgeKey) {
        GameWindowControlsBridge::mapReveal = {};
        g_useBridgeHooks = false;
    }
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    if (g_game && GetCurrentThreadId() == g_owner) {
        g_restorePending=!RestoreOwned();
        if(g_restorePending)CodePatchThreads::fault.store(true,std::memory_order_release);
    }
}
} // namespace MapReveal

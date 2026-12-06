#define NOMINMAX
#include "AssistSourceWindow.h"
#include "AssistSourceGraphics.h"
#include "AssistSourceCommon.h"
#include "GameOptWideScreen.h"
#include "GameWindowControlsBridge.h"
#include "SmartCastSyntheticInput.h"
#include "WarcraftTextInput.h"
#include <cstdio>

#ifndef WM_NCMOUSEHOVER
#define WM_NCMOUSEHOVER 0x02A0
#endif
#ifndef WM_NCMOUSELEAVE
#define WM_NCMOUSELEAVE 0x02A2
#endif

namespace WfeSourceWindow {
namespace {
using namespace WfeSource;
constexpr DWORD kWndProc = 0x153710, kPause = 0x354240, kDispatch = 0x562E0, kTlsIndex = 0xBB8628, kGameUi = 0xBE6350, kChat = 0xBDAA14;
constexpr uint32_t kLoadingFinished = 0x4009007E, kLeaveGame = 0x40090081, kEnterGame = 0x40090092;
using WndProc = LRESULT(__fastcall*)(HWND, UINT, WPARAM, LPARAM);
using Pause = void(__thiscall*)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using Dispatch = uint32_t(__thiscall*)(uintptr_t, uintptr_t);
WndProc g_wndProc = nullptr; Pause g_pause = nullptr; Dispatch g_dispatch = nullptr;
GameImage g_image; WfeSettings g_settings; Callbacks g_callbacks;
HWND g_window = nullptr;
thread_local HWND g_ownVerifiedWindow = nullptr; thread_local DWORD g_ownVerifiedTick = 0;
bool g_installed = false, g_inGame = false, g_notified = false, g_chatByEnter = false, g_enterHeld = false, g_chatTransition = false;
bool g_nativeChatObserved = false, g_clipOwned = false, g_clipYielded = false, g_hasDispatchClipTick = false, g_mouseLockToggled = false, g_pauseToggled = false;
DWORD g_reloadThread = 0, g_chatChangedAt = 0, g_lastDispatchClipTick = 0;
RECT g_previousClip{}, g_writtenClip{};

struct Platform {
    decltype(&GetForegroundWindow) foreground = GetForegroundWindow; decltype(&GetActiveWindow) active = GetActiveWindow;
    decltype(&GetWindowThreadProcessId) owner = GetWindowThreadProcessId; decltype(&GetCurrentProcessId) process = GetCurrentProcessId;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId; decltype(&GetWindowInfo) info = GetWindowInfo;
    decltype(&IsIconic) iconic = IsIconic; decltype(&GetClipCursor) getClip = GetClipCursor;
    decltype(&ClipCursor) clip = ClipCursor; decltype(&ShowWindow) show = ShowWindow;
    decltype(&SetWindowPos) position = SetWindowPos; decltype(&FlashWindowEx) flash = FlashWindowEx;
    decltype(&SetForegroundWindow) activate = SetForegroundWindow; decltype(&GetTickCount) tick = GetTickCount;
    decltype(&GetKeyState) key = GetKeyState; decltype(&TlsGetValue) tls = TlsGetValue;
    decltype(&DefWindowProcA) defaultWindow = DefWindowProcA;
} g_platform;

bool Equal(const RECT& a, const RECT& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }
bool OwnWindow(HWND window) {
    if (!window) return false;
    const bool native = g_platform.owner == GetWindowThreadProcessId && g_platform.process == GetCurrentProcessId &&
        g_platform.thread == GetCurrentThreadId && g_platform.tick == GetTickCount;
    if (native && window == g_ownVerifiedWindow && static_cast<DWORD>(GetTickCount() - g_ownVerifiedTick) < 250u) return true;
    DWORD process = 0;
    const bool owned = g_platform.owner(window, &process) == g_platform.thread() && process == g_platform.process();
    if (native) { if (owned) { g_ownVerifiedWindow = window; g_ownVerifiedTick = GetTickCount(); } else if (window == g_ownVerifiedWindow) g_ownVerifiedWindow = nullptr; }
    return owned;
}
HWND TopWindow(HWND window) {
    if (!window || !IsWindow(window) || !(GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD)) return window;
    const HWND root = GetAncestor(window, GA_ROOT);
    return root && OwnWindow(root) ? root : window;
}
bool Foreground(HWND window) {
    const HWND top = TopWindow(window);
    return OwnWindow(window) && !g_platform.iconic(top) && g_platform.foreground() == top && g_platform.active() == top;
}
uintptr_t War3() {
    DWORD index = 0;
    if (!Memory::FastRead(g_image.Address(kTlsIndex, sizeof(index)), index)) return 0;
    return Game::Ptr(Game::Ptr(Game::Ptr(reinterpret_cast<uintptr_t>(g_platform.tls(index)), 0x34), 0x10), 8);
}
bool SinglePlayer() {
    const auto war3 = War3(); uint32_t mode = 0, replay = 0;
    return g_inGame && war3 && Game::Read(war3, 0x2288, mode) && mode == 0x4C4F4F50 && Game::Read(war3, 0x610, replay) && replay != 1;
}
int ChatState() { uint32_t state = 0; return Memory::FastRead(g_image.Address(kChat, sizeof(state)), state) && state <= 1 ? int(state) : -1; }
int ChatFrameState() { const auto chat = Game::Ptr(GameUi(), 0x3FC); uint32_t open = 0; return chat && Game::Read(chat, 0x1DC, open) ? (open ? 1 : 0) : -1; }
int SyncChatFrame() {
    const auto state = ChatFrameState();
    if (state == 1) g_nativeChatObserved = true;
    else if (state == 0 && g_nativeChatObserved) { g_chatByEnter = g_nativeChatObserved = false; }
    return state;
}
void ReleaseClip() {
    if (g_clipOwned) {
        RECT cur{}; if (g_platform.getClip(&cur) && Equal(cur, g_writtenClip) && !g_platform.clip(&g_previousClip)) return;
        g_clipOwned = false;
    }
    g_clipYielded = false;
}
void RefreshClip() {
    if (GameWindowControlsBridge::Active() || (g_settings.MouseLock == g_mouseLockToggled) || !g_inGame || !Foreground(g_window)) { ReleaseClip(); return; }
    if (g_clipYielded) return;
    WINDOWINFO info{ sizeof(WINDOWINFO) }; if (!g_platform.info(g_window, &info)) { ReleaseClip(); return; }
    RECT rect = info.rcClient; const int64_t width = int64_t(rect.right) - rect.left, height = int64_t(rect.bottom) - rect.top;
    if (width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX) { ReleaseClip(); return; }
    if (info.dwStyle & 0xCF0000) {
        const LONG x = static_cast<LONG>(std::clamp<int64_t>(width / 200, 2, 5)), y = static_cast<LONG>(std::clamp<int64_t>(height / 200, 2, 5));
        if (width <= 2 * x || height <= 2 * y) { ReleaseClip(); return; }
        rect.left += x; rect.right -= x; rect.top += y; rect.bottom -= y;
    }
    RECT cur{}; if (!g_platform.getClip(&cur)) return;
    if (g_clipOwned && !Equal(cur, g_writtenClip)) { g_clipOwned = false; g_clipYielded = true; return; }
    if (!g_clipOwned) g_previousClip = cur;
    if (g_clipOwned && Equal(rect, g_writtenClip)) return;
    if (g_platform.clip(&rect)) { g_writtenClip = rect; g_clipOwned = true; }
}
void ResetMap() {
    if (g_inGame && g_callbacks.leaving) g_callbacks.leaving();
    if (g_inGame) GameWindowControlsBridge::Reset();
    g_inGame = g_notified = g_chatByEnter = g_enterHeld = g_chatTransition = g_nativeChatObserved = false;
    g_mouseLockToggled = g_pauseToggled = g_hasDispatchClipTick = false; ReleaseClip();
}
void ObserveChat(UINT message, WPARAM key, LPARAM flags) {
    if (message == WM_KEYUP || message == WM_SYSKEYUP) { if (key == VK_RETURN) g_enterHeld = false; return; }
    if ((message != WM_KEYDOWN && message != WM_SYSKEYDOWN) || !Foreground(g_window) || !g_inGame) return;
    const bool repeat = (flags & (1u << 30)) != 0;
    if (key == VK_RETURN) {
        if (g_enterHeld || repeat) return;
        g_enterHeld = true;
        if ((flags & (1u << 29)) || (g_platform.key(VK_MENU) & 0x8000)) return;
        g_chatByEnter = !(g_chatByEnter || ChatState() == 1 || ChatFrameState() == 1);
    } else if (key == VK_ESCAPE && !repeat) g_chatByEnter = false; else return;
    g_chatChangedAt = g_platform.tick(); g_chatTransition = true;
}
void NotifyLoaded() {
    if (!g_settings.LoadingNotification || g_notified || !OwnWindow(g_window) || Foreground(g_window)) return;
    g_notified = true; const HWND top = TopWindow(g_window);
    g_platform.show(top, SW_RESTORE); g_platform.position(top, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    g_platform.activate(top); FLASHWINFO flash{ sizeof(FLASHWINFO), top, FLASHW_TRAY, 3, 0 }; g_platform.flash(&flash);
}
bool PauseDisabled() { return GameWindowControlsBridge::Active() ? GameWindowControlsBridge::PauseDisabled() : (g_settings.DisablePause != g_pauseToggled); }
bool HotkeyActivation(UINT message) {
    return message == WM_MOUSEWHEEL || (!WfeCommandKeys::ReleaseMessage(message) &&
        (message == WM_KEYDOWN || message == WM_SYSKEYDOWN || WfeCommandKeys::HeldKey(message, MAKEWPARAM(0, XBUTTON1)) != 0));
}
bool IsPassiveMessage(UINT message, WPARAM w) noexcept {
    switch (message) {
    case WM_MOUSEMOVE: case WM_NCHITTEST: case WM_SETCURSOR: case WM_NCMOUSEMOVE:
    case WM_PAINT: case WM_ERASEBKGND: case WM_INPUT: case WM_MOUSEHOVER: case WM_MOUSELEAVE:
    case WM_NCMOUSEHOVER: case WM_NCMOUSELEAVE: case WM_MOUSEACTIVATE: return true;
    case WM_TIMER: return w != WarcraftTextInput::Detail::kOverflowTimerId;
    default: return false;
    }
}
LRESULT __fastcall WindowHook(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (!g_wndProc) return 0;
    if (!OwnWindow(window)) return g_wndProc(window, message, w, l);
    g_window = window;
    if (IsPassiveMessage(message, w)) return g_wndProc(window, message, w, l);
    if (message == WM_SIZE && w != SIZE_MINIMIZED) WarcraftHelperWideScreen::NotifyClientSize(window, int(LOWORD(l)), int(HIWORD(l)));
    if (message == WM_DESTROY || message == WM_NCDESTROY) {
        g_ownVerifiedWindow = nullptr; WarcraftHelperWideScreen::InvalidateClientSize(window); WarcraftTextInput::ResetState(); ResetMap();
        const auto result = g_wndProc(window, message, w, l); g_window = nullptr; return result;
    }
    const bool lostFocus = Input::IsFocusLoss(message, w);
    if (lostFocus) { ReleaseClip(); g_enterHeld = false; }
    SyncChatFrame(); ObserveChat(message, w, l);
    const bool activation = HotkeyActivation(message), input = activation || WfeCommandKeys::ReleaseMessage(message);
    const bool enforce = g_settings.EnforceHotkeys && activation && Foreground(window) && (!g_inGame || !Chatting());
    const bool consumed = !SmartCastSyntheticInput::ConsumeIfSynthetic(window, message, w, l) && g_callbacks.message && g_callbacks.message(window, message, w, l);
    if (!g_wndProc || (consumed && input && (g_window != window || !OwnWindow(window)))) return 0;
    if (!consumed) { LRESULT textResult = 0; if (WarcraftTextInput::FilterMessage(window, message, w, l, textResult)) return textResult; }
    const WPARAM forwarded = message == WM_ACTIVATEAPP && PauseDisabled() && SinglePlayer() ? 1 : w;
    const auto result = consumed && !input ? (message == WM_COPYDATA ? static_cast<LRESULT>(WfeSourceGraphics::RefreshProtocol) : 0) :
        consumed && enforce && g_settings.EnforceHotkeys ? g_platform.defaultWindow(window, message, w, l) : g_wndProc(window, message, forwarded, l);
    SyncChatFrame();
    if (!lostFocus && (!GameWindowControlsBridge::Active() || g_clipOwned)) RefreshClip();
    if (g_callbacks.pulse) g_callbacks.pulse();
    return result;
}
void __fastcall PauseHook(uintptr_t self, uintptr_t, uint32_t pause, uint32_t player, uint32_t a3, uint32_t a4, uint32_t a5) {
    if (self && g_pause) g_pause(self, PauseDisabled() && SinglePlayer() ? 0 : pause, player, a3, a4, a5);
}
uint32_t __fastcall DispatchHook(uintptr_t listener, uintptr_t, uintptr_t event) {
    if (g_reloadThread && g_platform.thread() != g_reloadThread) return g_dispatch ? g_dispatch(listener, event) : 0;
    uint32_t code = 0; const bool valid = listener && Game::Read(event, 8, code);
    if (valid && code == kLeaveGame) ResetMap();
    const auto result = g_dispatch ? g_dispatch(listener, event) : 0;
    if (!valid) return result;
    if (code == kEnterGame && !g_inGame) { g_inGame = true; if (g_callbacks.entered) g_callbacks.entered(); }
    else if (code == kLoadingFinished) NotifyLoaded();
    if (code == kEnterGame && g_inGame && g_callbacks.gameTick) g_callbacks.gameTick();
    if (WarcraftTextInput::HasPending() && OwnWindow(g_window)) WarcraftTextInput::PumpPending(g_window);
    const DWORD now = g_platform.tick();
    const bool clipDue = (!g_hasDispatchClipTick || static_cast<DWORD>(now - g_lastDispatchClipTick) >= 100u);
    if (code == kEnterGame || code == kLeaveGame ||
        (clipDue && (!GameWindowControlsBridge::Active() || g_clipOwned))) {
        g_lastDispatchClipTick = now; g_hasDispatchClipTick = true; RefreshClip();
    }
    return result;
}
const std::vector<BYTE> kPausePrologue{ 0x55,0x8B,0xEC,0x81,0xEC,0x6C,1,0,0 };
bool PlatformPauseSignature(const GameImage& image) {
    auto checkWrapper = [](uintptr_t target, const GameImage& platform) {
        return Memory::Matches(target, {0x80,0x3D}) && Memory::Value<BYTE>(target + 6) == 0 &&
            Memory::Matches(target + 7, {0x74,7,0xA1}) && Memory::Matches(target + 14, {0xFF,0xE0,0x33,0xC0,0xC2,0x14,0}) &&
            Sig::InModule(platform, Memory::Value<uintptr_t>(target + 2), 1);
    };
    return Sig::VerifyPlatformDetour(image, GetModuleHandleW(L"kkapi_local_plugin.dll"), kPause, 9, 9, kPausePrologue, 21, 10, checkWrapper) &&
        Sig::CodePtr(image, kPause + 9, {0xA1}, 0xB6A774) && Sig::CodePtr(image, kPause + 14, {0x33,0xC5,0x89,0x45,0xFC,0xA1}, 0xBE4238) &&
        image.Code(kPause + 24, {0x53,0x8B,0x5D,0x0C});
}
bool PauseSignature(const GameImage& image) { return image.Code(kPause, kPausePrologue) || PlatformPauseSignature(image); }
const char* SignatureError(const GameImage& image) {
    if (!image.base) return "Source window hooks require Game.dll 1.27.0.52240";
    const char* name = "window procedure"; DWORD rva = kWndProc;
    if (image.Code(kWndProc, {0x55,0x8B,0xEC,0x83,0xEC,8,0x53,0x56,0x8B,0x75,8})) {
        if (!PauseSignature(image)) { name = "pause"; rva = kPause; } else { name = "event dispatch"; rva = kDispatch; }
    }
    static thread_local char error[256]; char bytes[40]{}; size_t at = 0;
    for (unsigned i = 0; i < 12; ++i) {
        BYTE value = 0; const bool read = Memory::Read(image.Address(rva + i), value);
        at += static_cast<size_t>(std::snprintf(bytes + at, sizeof(bytes) - at, read ? "%02X " : "?? ", value));
    }
    std::snprintf(error, sizeof(error), "Source window hooks rejected incompatible %s at Game.dll+0x%X: %s", name, rva, bytes);
    return error;
}
bool Signatures(const GameImage& image) {
    return image.Code(kWndProc, {0x55,0x8B,0xEC,0x83,0xEC,8,0x53,0x56,0x8B,0x75,8}) && PauseSignature(image) &&
        image.Code(kDispatch, {0x55,0x8B,0xEC,0x8B,0x45,8,0x8B,0x11,0x50,0xFF,0x70,8,0xFF,0x52,0x14});
}
bool Attach(uintptr_t window, uintptr_t pause, uintptr_t dispatch) {
    g_wndProc = reinterpret_cast<WndProc>(window); g_pause = reinterpret_cast<Pause>(pause); g_dispatch = reinterpret_cast<Dispatch>(dispatch);
    if (Hooks::AttachBatch({ Hooks::MakeEntry(g_wndProc, WindowHook), Hooks::MakeEntry(g_pause, PauseHook), Hooks::MakeEntry(g_dispatch, DispatchHook) })) return true;
    g_wndProc = nullptr; g_pause = nullptr; g_dispatch = nullptr; return false;
}
}
bool InGame() { return g_inGame && GameUi() != 0; }
bool Chatting() {
    const auto frameState = SyncChatFrame();
    return !InGame() || g_chatByEnter || ChatState() != 0 || frameState != 0 || (g_chatTransition && g_platform.tick() - g_chatChangedAt < 120);
}
uintptr_t GameUi() { return Memory::FastValue<uintptr_t>(g_image.Address(kGameUi, sizeof(uintptr_t))); }
HWND GameWindow() { return OwnWindow(g_window) ? g_window : nullptr; }
bool CanInteract() { return InGame() && Foreground(g_window) && !Chatting(); }
bool CanManageWindow() { return g_installed && Foreground(g_window) && (!InGame() || !Chatting()); }
bool ToggleMouseLock() {
    if (!g_installed || !CanInteract()) return false;
    if (GameWindowControlsBridge::Active()) return GameWindowControlsBridge::ToggleMouse();
    g_mouseLockToggled = !g_mouseLockToggled; g_clipYielded = false; RefreshClip(); return true;
}
bool ToggleAutoPause() {
    if (!g_installed || !CanInteract()) return false;
    return GameWindowControlsBridge::Active() ? GameWindowControlsBridge::TogglePause() : ((g_pauseToggled = !g_pauseToggled), true);
}
LRESULT ForwardMessage(HWND window, UINT message, WPARAM w, LPARAM l) { return g_wndProc && OwnWindow(window) ? g_wndProc(window, message, w, l) : 0; }
bool CanReload() { return g_installed && g_reloadThread == GetCurrentThreadId(); }
void PublishSettings(WfeSettings& settings) noexcept { using std::swap; swap(g_settings, settings); }
const char* Initialize(const WfeSettings& settings, const Callbacks& callbacks) {
    if (!settings.Valid()) return "Invalid source window settings";
    if (g_installed) return nullptr;
    if (GetModuleHandleW(L"WFEDll.dll") || GetModuleHandleW(L"WFE.mix")) return "Source window hooks require exclusive ownership; legacy WFE is loaded";
    const auto image = LoadedGame();
    if (!image.base || !Signatures(image)) return SignatureError(image);
    if (!Hooks::PinModule(&Initialize)) return "Cannot pin source window hooks";
    if (!Attach(image.Address(kWndProc), image.Address(kPause), image.Address(kDispatch))) return "Cannot install source window hooks";
    g_image = image; g_settings = settings; g_callbacks = callbacks; g_installed = true; g_reloadThread = g_platform.thread();
    Hooks::OnRollback([] {
        g_installed = false; g_reloadThread = 0; g_wndProc = nullptr; g_pause = nullptr; g_dispatch = nullptr;
        g_callbacks = {}; g_image = {}; g_mouseLockToggled = g_pauseToggled = false;
    });
    return nullptr;
}
}

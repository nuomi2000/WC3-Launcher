#define NOMINMAX
#include "AssistSourceCommon.h"
#include "AssistSourceInput.h"
#include "AssistSourceAutoCast.h"
#include "AssistSourceWindow.h"
#include "AssistSourceUtilities.h"
#include "AssistSourceCamera.h"

namespace WfeSourceInput {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
constexpr DWORD kChatOpen = 0x392060, kChatChannel = 0x3B2DE0, kCursorContext = 0xBBA0D0, kCommandVtable = 0x98F6A8;
using ChatCall = Flags;
ChatCall g_chatOpen = nullptr, g_chatChannel = nullptr;
GameImage g_image; WfeSettings g_settings;
bool g_initialized = false, g_active = false, g_dispatching = false, g_repeatArmed = false, g_sentChat = false, g_repeatRequireRelease = false;
std::array<bool, 256> g_claimed{};
DWORD g_lastRepeat = 0, g_lastChat = 0; std::atomic<DWORD> g_thread{0};
UINT_PTR g_timer = 0; HWND g_timerWindow = nullptr; uint64_t g_epoch = 0;

namespace Win = WfeSourceWindow;
struct Host {
    bool(*ready)() = Win::CanInteract; uintptr_t(*ui)() = Win::GameUi;
    HWND(*window)() = Win::GameWindow; LRESULT(*dispatch)(HWND, UINT, WPARAM, LPARAM) = Win::ForwardMessage;
    decltype(&GetKeyState) key = GetKeyState; decltype(&GetTickCount) tick = GetTickCount;
    decltype(&GetCursorPos) cursor = GetCursorPos; decltype(&ScreenToClient) clientPoint = ScreenToClient;
    decltype(&GetClientRect) clientRect = GetClientRect; decltype(&SetTimer) timer = SetTimer; decltype(&KillTimer) killTimer = KillTimer;
} g_host;

bool Modifiers() { return (Input::Modifiers(g_host.key) & 3u) != 0 || Input::WinKeyDown(g_host.key); }
int Key(const std::string& name) { return WfeSettings::ChatKey(name) ? int(WfeCommandKeys::Parse(name).code) : 0; }
std::array<char, 128> ChatBytes(const std::string& text) {
    std::array<char, 128> bytes{}; size_t len = (std::min)(text.size(), bytes.size() - 1);
    if (len < text.size()) while (len && (static_cast<unsigned char>(text[len]) & 0xC0) == 0x80) --len;
    std::memcpy(bytes.data(), text.data(), len); return bytes;
}
uintptr_t ChatFrame() { return Game::Ptr(g_host.ui(), 0x3FC); }
uintptr_t ChatBuffer(uintptr_t chat) { return Game::Ptr(Game::Ptr(chat, 0x1E0), 0x1E4); }
bool SendChat(const std::string& text, bool inspect = false) {
    if (!g_active || !g_settings.QuickChat || g_dispatching || !g_host.ready() || !g_chatOpen || !g_chatChannel) return false;
    const auto window = g_host.window(); const auto chat = ChatFrame(), buffer = ChatBuffer(chat); const auto epoch = g_epoch; uint32_t open = 1;
    if (!window || !chat || !buffer || !Memory::Read(Memory::Add(chat, 0x1DC), open) || open || !Game::Writable(buffer, 128)) return false;
    const DWORD now = g_host.tick(); if (g_sentChat && now - g_lastChat < 250) return false;
    const auto bytes = ChatBytes(text); if (!bytes[0]) return false;
    if (inspect) return true;
    Hooks::ScopedFlag guard(g_dispatching);
    auto current = [&] { return g_active && g_epoch == epoch && ChatFrame() == chat && g_host.window() == window; };
    g_chatOpen(chat, 0); if (!current()) return false;
    g_chatOpen(chat, 1); if (!current()) return false;
    g_chatChannel(chat, g_settings.QuickChatSendToAll ? 0 : 1);
    bool sent = false;
    if (current()) {
        const auto curBuf = ChatBuffer(chat);
        if (curBuf && Game::Writable(curBuf, 128) && Memory::Write(curBuf, bytes)) {
            g_host.dispatch(window, WM_KEYDOWN, VK_RETURN, 0); sent = true;
            if (current()) g_host.dispatch(window, WM_KEYUP, VK_RETURN, 0);
            if (current()) { g_sentChat = true; g_lastChat = now; }
        }
    }
    if (!sent && current()) g_chatOpen(chat, 0);
    return sent;
}
bool SendChat() { return SendChat(g_settings.QuickChatMessage); }
bool ActivateChat(unsigned code, bool repeat, bool inspect = false) {
    if (code < g_claimed.size() && g_claimed[code]) return true;
    if (repeat || !g_active || !g_settings.QuickChat || !g_host.ready() || Input::WinKeyDown(g_host.key)) return false;
    const unsigned mods = Input::Modifiers(g_host.key); const std::string* text = nullptr;
    auto match = [&](const std::string& key, const std::string& msg) {
        if (const auto b = WfeCommandKeys::Parse(key); b && b.code == code && b.modifiers == mods) text = &msg;
    };
    if (g_settings.QuickChatBindings) { for (const auto& row : *g_settings.QuickChatBindings) { match(row.Key, row.Message); if (text) break; } }
    else match(g_settings.QuickChatKey, g_settings.QuickChatMessage);
    if (!text) return false;
    const auto epoch = g_epoch; if (!SendChat(*text, inspect)) return false;
    if (!inspect && g_active && g_epoch == epoch && code < g_claimed.size()) g_claimed[code] = true;
    return true;
}
bool ProtectedFrame(uintptr_t object, uintptr_t ui) {
    if (!object || !ui || Game::IsVt(g_image, object, kCommandVtable)) return true;
    for (unsigned i = 0; i < 5; ++i) if (Game::Ptr(ui, 0x408 + i * 4) == object) return true;
    const auto panel = Game::Ptr(ui, 0x3D0);
    for (const size_t slot : { 0x4Cu, 0x4Du, 0x4Eu, 0x58u }) if (panel && Game::Ptr(panel, slot * 4) == object) return true;
    return false;
}
void Repeat() {
    if (!g_active || !g_settings.RepeatRightClick || g_dispatching || !(g_host.key(VK_RBUTTON) & 0x8000) || g_repeatRequireRelease ||
        g_claimed[VK_RBUTTON] || !g_host.ready() || Modifiers() || WfeSourceAutoCast::OwnsMouse(VK_RBUTTON) ||
        WfeSourceUtilities::OwnsMouse(VK_RBUTTON) || WfeSourceCamera::OwnsMouse(VK_RBUTTON)) { g_repeatArmed = false; return; }
    const auto ui = g_host.ui(); const auto window = g_host.window();
    const auto obj = Game::Ptr(Game::Global(g_image, kCursorContext), 0x16C); LPARAM pos = 0;
    if (!window || ProtectedFrame(obj, ui) || !Input::ClientCursorPos(window, g_host.cursor, g_host.clientPoint, g_host.clientRect, pos)) { g_repeatArmed = false; return; }
    const DWORD now = g_host.tick();
    if (!g_repeatArmed) { g_repeatArmed = true; g_lastRepeat = now; return; }
    if (now - g_lastRepeat < static_cast<DWORD>(g_settings.RightClickDelayMs)) return;
    g_lastRepeat = now; Hooks::ScopedFlag guard(g_dispatching);
    g_host.dispatch(window, WM_RBUTTONUP, 0, pos);
    if (g_host.ready() && g_host.window() == window) g_host.dispatch(window, WM_RBUTTONDOWN, MK_RBUTTON, pos);
}
void CALLBACK Timer(HWND window, UINT message, UINT_PTR timer, DWORD) { if (!window && message == WM_TIMER && g_timer && timer == g_timer) Pulse(); }
void EnsureTimer() {
    Input::EnsureRepeatTimer(g_host.window(), g_active, g_settings.RepeatRightClick, static_cast<UINT>(g_settings.RightClickDelayMs),
        Timer, g_host.timer, g_host.killTimer, g_timer, g_timerWindow, [] {});
}
bool Signatures(const GameImage& image) {
    return Sig::CheckCodes(image, { { kChatOpen, {0x55,0x8B,0xEC,0x56,0x8B,0x75,8,0x57,0x8B,0xF9} }, { kChatChannel, {0x55,0x8B,0xEC,0x81,0xEC,0x84,0,0,0} } });
}
void ResetSession(bool active) { g_active = active; ++g_epoch; g_claimed.fill(false); g_repeatArmed = g_repeatRequireRelease = g_sentChat = false; }
bool HandleMessage(HWND window, UINT message, WPARAM key, LPARAM flags, bool inspect) {
    if (!g_initialized || g_dispatching || window != g_host.window()) return false;
    if (Input::IsFocusLoss(message, key)) { if (!inspect) { g_repeatArmed = false; g_claimed.fill(false); } return false; }
    if (message == WM_SYSKEYDOWN && !(g_host.key(VK_MENU) & 0x8000)) return false;
    Input::Event input; if (!Input::DecodeMessage(message, key, flags, input)) return false;
    if (input.up) { const bool claimed = g_claimed[input.code]; if (!inspect) g_claimed[input.code] = false; return claimed; }
    return ActivateChat(input.code, input.repeat, inspect);
}
}
void Entered() { if (g_initialized) { ResetSession(true); EnsureTimer(); } }
void Leaving() { ResetSession(false); if (g_timer && g_timerWindow) g_host.killTimer(nullptr, g_timer); g_timer = 0; g_timerWindow = nullptr; }
void Pulse() {
    if (!g_initialized || g_dispatching) return;
    if (g_repeatRequireRelease && !(g_host.key(VK_RBUTTON) & 0x8000)) g_repeatRequireRelease = false;
    EnsureTimer(); Repeat();
}
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags) { return HandleMessage(window, message, key, flags, false); }
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags) { return HandleMessage(window, message, key, flags, true); }
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM) {
    if (!Game::IsOwnerThread(g_thread) || !g_initialized) return false;
    const auto code = WfeCommandKeys::HeldKey(message, key);
    return code && Input::CheckPressOwner(window, g_host.window, g_epoch, [&] { return g_initialized && g_thread == GetCurrentThreadId() && g_claimed[code]; });
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_initialized, true, true,
        [&](const GameImage& img) { return !settings.QuickChat || Signatures(img); }, nullptr, image, "Source input initialization rejected")) return err;
    if (g_initialized) return nullptr;
    const Game::ImageBinder at{ image };
    g_settings = settings; g_image = image; g_thread = GetCurrentThreadId();
    g_chatOpen = at[kChatOpen]; g_chatChannel = at[kChatChannel]; g_initialized = true;
    Hooks::OnRollback([] { g_initialized = false; g_chatOpen = nullptr; g_chatChannel = nullptr; g_image = {}; g_thread = 0; });
    return nullptr;
}
struct ReloadState {
    std::optional<WfeSettings> settings; ReloadOps::TimerBase base;
    bool Stable(DWORD creator) const {
        return GetCurrentThreadId() == creator && g_thread == creator && settings && g_initialized && base.thread == creator && !g_dispatching &&
            base.SameBase(g_epoch, g_active, g_timer, g_image, g_host.window, g_host.ui, g_host.timer, g_host.killTimer) &&
            (!settings->QuickChat || Signatures(g_image));
    }
    bool Matches(DWORD creator) const { return Stable(creator) && base.windowCall() == base.window && Stable(creator) && base.uiCall() == base.ui && Stable(creator); }
};
Reload::Reload() = default;
Reload::~Reload() { Cancel(); }
bool Reload::Current() const { return CurrentTimer(); }
bool Reload::Cancel() { return CancelTimerState(); }
const char* Reload::Prepare(const WfeSettings& settings) {
    return PrepareTimer(g_thread, g_initialized && g_thread && !g_dispatching, settings, [&](ReloadState& s) -> const char* {
        if (settings.QuickChat && !Signatures(g_image)) return "Input reload rejected native chat instructions";
        auto& b = s.base; s.settings.emplace(settings);
        b.Capture(g_thread, g_epoch, g_active, g_timer, g_image, g_host.window, g_host.ui, g_host.timer, g_host.killTimer);
        if (!b.windowCall || !b.uiCall || !b.create || !b.kill) return "Input reload host is incomplete";
        b.window = b.windowCall(); if (!s.Stable(creator_)) return "Input reload lifecycle changed while reading the window";
        b.ui = b.uiCall(); if (!s.Matches(creator_)) return "Input reload lifecycle changed during preparation";
        return b.StageTimer(s.settings->RepeatRightClick, g_timerWindow,
            g_settings.RepeatRightClick && g_settings.RightClickDelayMs == s.settings->RightClickDelayMs,
            static_cast<UINT>(s.settings->RightClickDelayMs), Timer, [&] { return s.Matches(creator_); });
    }, "Input reload preparation rejected");
}
bool Reload::PublishPrepared() {
    return PublishTimer(g_settings, g_timer, g_timerWindow, [] { g_repeatArmed = false; g_repeatRequireRelease = true; g_lastRepeat = 0; ++g_epoch; });
}
}

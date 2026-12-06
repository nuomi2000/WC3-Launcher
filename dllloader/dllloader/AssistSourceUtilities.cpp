#include "AssistSourceUtilities.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include "FullScreenSwitcher.h"
#include "GameOptWideScreen.h"
#include "AssistSourceInterface.h"

namespace WfeSourceUtilities {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
namespace Win = WfeSourceWindow;
namespace Wide = WarcraftHelperWideScreen;
constexpr DWORD kBoardVtable = 0x99532C, kBoardBodyVtable = 0x995414, kMessageVtable = 0x95CF38;
using Visibility = void(__thiscall*)(uintptr_t, uintptr_t);
struct Bindings { Unary clear = nullptr, stateZero = nullptr, stateOne = nullptr; Visibility visibility = nullptr; };
const char* NativeRequirements(const GameImage&, const WfeSettings&);
struct Host {
    bool(*ready)() = Win::CanInteract; uintptr_t(*ui)() = Win::GameUi;
    HWND(*window)() = Win::GameWindow; bool(*mouseLock)() = Win::ToggleMouseLock;
    bool(*autoPause)() = Win::ToggleAutoPause; decltype(&GetKeyState) key = GetKeyState;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId; bool(*windowReady)() = Win::CanManageWindow;
    bool(*windowMode)(HWND) = FullScreenSwitcher::ToggleWindow; bool(*interfaceToggle)() = WfeSourceInterface::Toggle;
    bool(*wideScreenAvailable)() = Wide::Available;
    bool(*wideScreenToggle)(uint32_t&, uint32_t&) = Wide::Toggle;
    bool(*wideScreenRestore)(uint32_t, uint32_t, uint32_t*) = Wide::Restore;
    const char*(*validate)(const GameImage&, const WfeSettings&) = NativeRequirements;
};
struct BoardRecord {
    uintptr_t ui = 0, board = 0; uint64_t generation = 0;
    uint32_t originalState = 0, lastState = 0, originalVisibility = 0, lastVisibility = 0;
    bool stateOwned = false, visibilityOwned = false;
};
GameImage g_image; WfeSettings g_settings; Bindings g_api; Host g_host; Delete g_destructor = nullptr;
uint32_t g_previousWindowShortcut = 0, g_wideOriginal = 0, g_wideWritten = 0;
bool g_wideOwned = false, g_initialized = false, g_active = false, g_dispatching = false, g_restoring = false;
DWORD g_thread = 0; std::atomic<DWORD> g_reloadOwner{0}; uint64_t g_generation = 0, g_epoch = 0;
BoardRecord g_board; std::array<bool, 256> g_claimed{};

bool Owner() { return Game::IsOwnerThread(g_reloadOwner) && g_initialized && g_thread && g_host.thread() == g_thread; }
void RestoreWideScreen() {
    if (!g_wideOwned) return;
    const auto orig = g_wideOriginal, written = g_wideWritten;
    g_wideOwned = false; g_wideOriginal = g_wideWritten = 0; g_host.wideScreenRestore(orig, written, nullptr);
}
bool UiIdentity(uintptr_t ui) { return Sig::VtableIn(g_image, Game::Ptr(ui, 0), { 0x98C3EC, 0x95C768 }) && Game::ProbeU32(ui, 0x3FC); }
bool BoardIdentity(uintptr_t board) {
    return Game::ProbeU32(board, 0x1B8) && Game::IsVt(g_image, board, kBoardVtable) && Game::Ptr(board, 0xB4) == g_image.Address(kBoardBodyVtable);
}
bool Current(const BoardRecord& rec) {
    return rec.generation && g_board.generation == rec.generation && g_host.ui() == rec.ui && UiIdentity(rec.ui) &&
        Game::Ptr(rec.ui, 0x3AC) == rec.board && BoardIdentity(rec.board);
}
void Restore() {
    if (g_restoring) return;
    Hooks::ScopedFlag guard(g_restoring); const auto rec = g_board;
    if (Current(rec)) {
        if (rec.stateOwned && Game::U32(rec.board, 0x1B8, 2) == rec.lastState) (rec.originalState ? g_api.stateOne : g_api.stateZero)(rec.board);
        if (Current(rec) && rec.visibilityOwned && Game::U32(rec.ui, 0x3B0, 2) == rec.lastVisibility &&
            Game::Write(rec.ui, 0x3B0, rec.originalVisibility)) g_api.visibility(rec.ui, rec.board);
    }
    if (g_board.generation == rec.generation) g_board = {};
}
uintptr_t __fastcall DestructorHook(uintptr_t board, uintptr_t, uint32_t flags) {
    if (Owner() && g_board.board == board) g_board = {};
    return g_destructor ? g_destructor(board, flags) : board;
}
bool Install(uintptr_t target) { return Hooks::AttachTarget(g_destructor, target, DestructorHook); }
bool VerifyBindings(const GameImage& image, bool installed) {
    if (!Sig::Entry(image, 0x3BFDC0, {0x55,0x8B,0xEC,0x6A,0xFF,0x68}, installed, g_destructor, DestructorHook, 5)) return false;
    if (installed && !Sig::CheckAddrs(image, {
        { g_api.clear, 0xC2340 }, { g_api.stateZero, 0x3C0FB0 }, { g_api.stateOne, 0x3C10B0 }, { g_api.visibility, 0x356BF0 },
    })) return false;
    const bool visOk = Sig::Code(image, 0x356BF0, {0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0x57,0x8B,0x7D,8,0x8B,0x8E,0xAC,3,0,0}) ||
        (installed && WfeSourceInterface::OwnsMultiboardUpdate(image.base));
    return visOk && Sig::CheckCodes(image, {
        { 0xC2340, {0x56,0x8B,0xF1,0x57,0x33,0xFF,0x39,0xBE,0x24,1,0,0} },
        { 0x3C0FB0, {0x56,0x57,0x8B,0xF9,0x6A,1,0x57,0x68,0x87,3,0x1A,0} },
        { 0x3C10B0, {0x56,0x57,0x8B,0xF9,0x6A,1,0x57,0x68,0x88,3,0x1A,0} },
        { 0x3BFE59, {0xC2,4,0} }, { 0x3BFD23, {0x81,0xE9,0xB4,0,0,0,0xE9} },
    }) && Sig::CheckPtrs(image, { { kBoardVtable + 4, 0x3BFDC0 }, { kBoardBodyVtable + 8, 0x3BFD23 } });
}
bool Signatures(const GameImage& image) { return VerifyBindings(image, false); }
const char* NativeRequirements(const GameImage& image, const WfeSettings&) {
    return VerifyBindings(image, true) ? nullptr : "Unsupported source utility reload bindings";
}
bool ToggleBoard(bool vis) {
    const auto ui = g_host.ui(), board = Game::Ptr(ui, 0x3AC);
    if (!UiIdentity(ui) || !BoardIdentity(board)) return false;
    const auto state = Game::U32(board, 0x1B8, 2), hidden = Game::U32(ui, 0x3B0, 2);
    if (state > 1 || hidden > 1) return false;
    if (g_board.ui != ui || g_board.board != board) g_board = { ui, board, ++g_generation, state, state, hidden, hidden };
    auto rec = g_board; const uint32_t cur = vis ? hidden : state, next = cur ^ 1u;
    const uint32_t origVal = (!(vis ? rec.visibilityOwned : rec.stateOwned) || cur != (vis ? rec.lastVisibility : rec.lastState))
        ? cur : (vis ? rec.originalVisibility : rec.originalState);
    if (vis) { if (!Memory::Write(ui + 0x3B0, next)) return false; g_api.visibility(ui, board); }
    else (state ? g_api.stateZero : g_api.stateOne)(board);
    if (Current(rec) && Game::U32(vis ? ui : board, vis ? 0x3B0 : 0x1B8, 2) == next) {
        auto& b = g_board;
        (vis ? b.originalVisibility : b.originalState) = origVal;
        (vis ? b.lastVisibility : b.lastState) = next; (vis ? b.visibilityOwned : b.stateOwned) = true;
    }
    return true;
}
bool Action(size_t action) {
    switch (action) {
    case 0: return g_host.mouseLock();
    case 1: return g_host.autoPause();
    case 4: case 5: return ToggleBoard(action == 5);
    case 6: return g_host.windowMode(g_host.window());
    case 7: {
        const auto epoch = g_epoch; uint32_t prev = 0, written = 0;
        if (!g_host.wideScreenToggle(prev, written)) return false;
        if (g_epoch != epoch) {
            uint32_t restored = 0;
            if (g_host.wideScreenRestore(prev, written, &restored) && g_wideOwned && g_wideWritten == prev) g_wideWritten = restored;
            return true;
        }
        if (!g_wideOwned || prev != g_wideWritten) g_wideOriginal = prev;
        g_wideWritten = written; g_wideOwned = true; return true;
    }
    case 8: return g_host.interfaceToggle();
    default: break;
    }
    const auto ui = g_host.ui(); if (!UiIdentity(ui)) return false;
    const auto frame = Game::Ptr(ui, action == 2 ? 0x3E8 : 0x3EC);
    if (!Game::IsVt(g_image, frame, kMessageVtable) || !Game::Writable(frame, 0x190)) return false;
    g_api.clear(frame); return true;
}
bool Activate(unsigned code, bool repeat, bool inspect = false) {
    if (code < g_claimed.size() && g_claimed[code]) return true;
    if (repeat || !Owner() || Input::WinKeyDown(g_host.key)) return false;
    const unsigned mods = Input::Modifiers(g_host.key); const auto keys = g_settings.UtilityKeys();
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto b = WfeCommandKeys::Parse(*keys[i]);
        if (!b || b.code != code || b.modifiers != mods) continue;
        if ((i == 6 || i == 7) ? !g_host.windowReady() : (!g_active || !g_host.ready())) return false;
        if (inspect) return true;
        const auto epoch = g_epoch; Hooks::ScopedFlag guard(g_dispatching);
        if (!Action(i)) return false;
        if ((g_active || i == 6 || i == 7) && g_epoch == epoch && code < g_claimed.size()) g_claimed[code] = true;
        return true;
    }
    return false;
}
auto HostTuple(const Host& h) {
    return std::tie(h.ready, h.ui, h.window, h.mouseLock, h.autoPause, h.key, h.thread, h.windowReady,
        h.windowMode, h.interfaceToggle, h.wideScreenAvailable, h.wideScreenToggle, h.wideScreenRestore, h.validate);
}
auto BoardTuple(const BoardRecord& b) {
    return std::tie(b.ui, b.board, b.generation, b.originalState, b.lastState, b.originalVisibility, b.lastVisibility, b.stateOwned, b.visibilityOwned);
}
uint32_t ShortcutToken(const std::string& key) { const auto sc = WfeCommandKeys::Parse(key); return sc ? (sc.code | (sc.modifiers << 16)) : 0; }
bool HandleMessage(HWND window, UINT message, WPARAM key, LPARAM flags, bool inspect) {
    if (!Owner() || window != g_host.window()) return false;
    if (Input::IsFocusLoss(message, key)) { if (!inspect) { ++g_epoch; g_claimed.fill(false); } return false; }
    if (g_dispatching) return false;
    Input::Event input; if (!Input::DecodeMessage(message, key, flags, input)) return false;
    if (input.up) { const bool claimed = g_claimed[input.code]; if (!inspect) g_claimed[input.code] = false; return claimed; }
    return input.down && Activate(input.code, input.repeat, inspect);
}
}
void Entered() { if (Owner()) { RestoreWideScreen(); g_active = true; ++g_epoch; g_claimed.fill(false); } }
void Leaving() { if (!Owner()) return; g_active = false; ++g_epoch; g_claimed.fill(false); RestoreWideScreen(); Restore(); }
void Pulse() { if (Owner() && g_board.generation && !Current(g_board)) g_board = {}; }
bool OwnsMouse(unsigned code) { return Owner() && g_active && WfeCommandKeys::MouseButton(code) && g_claimed[code]; }
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM) {
    if (g_thread != GetCurrentThreadId() || !Owner()) return false;
    const auto code = WfeCommandKeys::HeldKey(message, key);
    return code && Input::CheckPressOwner(window, g_host.window, g_epoch, [&] { return Owner() && g_claimed[code]; });
}
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags) { return HandleMessage(window, message, key, flags, false); }
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags) { return HandleMessage(window, message, key, flags, true); }
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_initialized, Owner(), true, Signatures, nullptr, image,
        "Source utility instructions do not match 1.27a")) return err;
    if (g_initialized) return nullptr;
    if (!settings.UtilityWideScreenKey.empty() && !g_host.wideScreenAvailable())
        return "Source widescreen hotkey requires the initialized built-in projection controller";
    g_thread = g_host.thread();
    if (!Install(image.Address(0x3BFDC0))) { g_thread = 0; return "Source multiboard lifecycle hook failed"; }
    const Game::ImageBinder at{ image };
    g_image = image; g_settings = settings;
    g_api = { at[0xC2340], at[0x3C0FB0], at[0x3C10B0], at[0x356BF0] };
    g_initialized = true; Game::Store(g_reloadOwner, GetCurrentThreadId());
    g_previousWindowShortcut = FullScreenSwitcher::ExchangeUtilityShortcut(ShortcutToken(settings.UtilityWindowModeKey));
    Hooks::OnRollback([] {
        Game::Store(g_reloadOwner, DWORD{0}); FullScreenSwitcher::ExchangeUtilityShortcut(g_previousWindowShortcut);
        g_previousWindowShortcut = 0; g_initialized = false; g_thread = 0; g_destructor = nullptr; g_api = {}; g_image = {};
    });
    return nullptr;
}
struct ReloadState {
    WfeSettings settings; Host host = g_host; Bindings api = g_api; GameImage image = g_image; Delete destructor = g_destructor;
    DWORD thread = g_thread; uint64_t epoch = g_epoch, generation = g_generation; bool active = g_active;
    BoardRecord board = g_board; bool wideOwned = g_wideOwned; uint32_t wideOriginal = g_wideOriginal, wideWritten = g_wideWritten;
    HWND window = nullptr; uintptr_t ui = 0; uint32_t previousShortcut = 0, wantedShortcut = 0;
    explicit ReloadState(const WfeSettings& v) : settings(v) {}
    bool Stable() const {
        return g_initialized && Game::IsOwnerThread(g_reloadOwner) && !g_dispatching && !g_restoring &&
            g_thread == thread && g_epoch == epoch && g_generation == generation && g_active == active &&
            g_image.base == image.base && g_image.size == image.size && g_destructor == destructor &&
            std::tie(g_api.clear, g_api.stateZero, g_api.stateOne, g_api.visibility) == std::tie(api.clear, api.stateZero, api.stateOne, api.visibility) &&
            HostTuple(g_host) == HostTuple(host) && BoardTuple(g_board) == BoardTuple(board) &&
            g_wideOwned == wideOwned && g_wideOriginal == wideOriginal && g_wideWritten == wideWritten &&
            FullScreenSwitcher::UtilityShortcut() == previousShortcut;
    }
    bool Matches() const {
        if (!Stable() || host.validate(image, settings) || !Stable() || host.thread() != thread || !Stable() ||
            host.window() != window || !Stable() || host.ui() != ui || !Stable()) return false;
        if (active && (!ui || !UiIdentity(ui))) return false;
        if (board.generation && (board.ui != ui || !BoardIdentity(board.board) || Game::Ptr(ui, 0x3AC) != board.board)) return false;
        if (!settings.UtilityWideScreenKey.empty() && (!host.wideScreenAvailable() || !Stable())) return false;
        return host.ui() == ui && Stable() && !host.validate(image, settings) && Stable() && host.window() == window && Stable() && host.thread() == thread && Stable();
    }
};
Reload::Reload() = default;
Reload::~Reload() { Cancel(); }
const char* Reload::Prepare(const WfeSettings& settings) {
    return PrepareWith(g_reloadOwner, g_initialized && !g_dispatching && !g_restoring, settings,
        [&](auto& s) -> const char* {
            s = std::make_unique<ReloadState>(settings); auto& c = *s;
            if (!std::apply([](auto... p) { return (... && static_cast<bool>(p)); }, HostTuple(c.host))) return "Utility reload host is incomplete";
            c.previousShortcut = FullScreenSwitcher::UtilityShortcut(); c.wantedShortcut = ShortcutToken(settings.UtilityWindowModeKey);
            c.window = c.host.window(); if (!c.Stable()) return "Utility reload window changed";
            c.ui = c.host.ui(); return nullptr;
        }, "Utility reload preparation rejected");
}
bool Reload::Current() const { return CurrentWith(g_reloadOwner); }
bool Reload::PublishPrepared() {
    return PublishWith([](ReloadState& s) {
        SwapNoThrow(g_settings, s.settings); FullScreenSwitcher::ExchangeUtilityShortcut(s.wantedShortcut); ++g_epoch;
    });
}
bool Reload::Cancel() { return CancelState(); }
}

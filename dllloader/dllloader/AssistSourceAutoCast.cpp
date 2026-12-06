#define NOMINMAX
#include "AssistSourceCommon.h"
#include "AssistSourceAutoCast.h"
#include "AssistSourceWindow.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceRanges.h"
#include <optional>

namespace WfeSourceAutoCast {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
GameImage g_image; WfeSettings g_settings;
bool g_initialized = false, g_active = false, g_dispatching = false, g_pulsing = false, g_armed = false, g_pending = false;
DWORD g_thread = 0, g_lastRepeat = 0, g_pendingAt = 0;
unsigned g_button = 0, g_pendingAllowed = 0, g_sideRelease = 0;
bool g_pendingSelf = false, g_unitAutoSelect = false;
uintptr_t g_pendingUnit = 0, g_pendingUi = 0;
std::array<bool, 256> g_claimed{}, g_heroClaimed{}, g_retiredClaims{};
uint64_t g_epoch = 0;
std::atomic<DWORD> g_reloadOwner{ 0 };
std::array<ULONGLONG, 7> g_heroTap{};
std::array<uint8_t, 256> g_unitClaimed{};
struct SavedUnit { uintptr_t unit = 0, player = 0, ui = 0; uint32_t low = 0xFFFFFFFF, high = 0xFFFFFFFF; } g_savedUnit;
HWND g_pendingWindow = nullptr, g_timerWindow = nullptr;
UINT_PTR g_timer = 0;
const char* NativeRequirements(const GameImage& image, const WfeSettings& settings);
struct Host {
    bool (*ready)() = WfeSourceWindow::CanInteract; uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    HWND (*window)() = WfeSourceWindow::GameWindow; LRESULT (*dispatch)(HWND, UINT, WPARAM, LPARAM) = WfeSourceWindow::ForwardMessage;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId; decltype(&GetKeyState) key = GetKeyState;
    decltype(&GetTickCount) tick = GetTickCount; decltype(&GetCursorPos) cursor = GetCursorPos;
    decltype(&ScreenToClient) client = ScreenToClient; decltype(&GetClientRect) rect = GetClientRect;
    decltype(&SetTimer) timer = SetTimer; decltype(&KillTimer) kill = KillTimer;
    decltype(&GetTickCount64) tick64 = GetTickCount64; const char* (*validate)(const GameImage&, const WfeSettings&) = NativeRequirements;
} g_host;
std::array<Input::CachedKey, 42> g_cachedCommandKeys{};
std::array<Input::CachedKey, 7> g_cachedHeroKeys{};
std::array<Input::CachedKey, 4> g_cachedUnitKeys{};
Input::CachedKey g_cachedSelfKey{}, g_cachedToggleKey{};

bool Owner() { return g_thread && g_host.thread() == g_thread; }
bool Ready() { return g_initialized && g_active && Owner() && g_host.ready(); }
bool SameUi(uintptr_t ui, HWND window) { return Ready() && g_host.ui() == ui && g_host.window() == window; }
unsigned ModifierMask() { return Input::Modifiers(g_host.key); }
bool Modifiers(unsigned allowed = 0) { return (ModifierMask() & 3u & ~allowed) || Input::WinKeyDown(g_host.key); }
bool Commands(const WfeSettings& s) { for (const auto& b : s.CommandBindings) if (!b.Key.empty()) return true; return false; }
bool UnitBindings(const WfeSettings& s) { for (const auto k : s.UnitKeys()) if (!k->empty()) return true; return false; }
bool Bindings(const WfeSettings& s) { return s.HeroHotkeys || Commands(s) || UnitBindings(s); }
bool Blocked(uintptr_t ui) { return Game::UiBlocked(ui); }
uintptr_t Selected() { const auto u = Game::Ptr(Game::Ptr(g_host.ui(), 0x3C4), 0x1F8); return Objects::ClassId(g_image, u) == 0x2B773375 ? u : 0; }
bool CanHandle(HWND window) { return g_initialized && Owner() && !g_dispatching && window == g_host.window(); }
void ClearClaim(unsigned code) { if (code < g_claimed.size()) { g_claimed[code] = g_heroClaimed[code] = false; g_unitClaimed[code] = 0; } }
bool Shop(uintptr_t unit) {
    const auto find = Game::Addr<Ability>(g_image, 0x46F440);
    return find && (find(unit, 0x416D6169, 0, 1, 1, 1) || find(unit, 0x41736569, 0, 1, 1, 1) || find(unit, 0x4173656C, 0, 1, 1, 1));
}
uintptr_t Command(size_t index) {
    const auto ui = g_host.ui();
    if (index >= 12 && index < 18) {
        const auto inv = Game::Ptr(Game::Ptr(ui, 0x3C4), 0x148); const auto count = Game::U32(inv, 0x12C);
        return count <= 32 && index - 12 < count ? Game::Ptr(Game::Ptr(inv, 0x130), (index - 12) * 8 + 4) : 0;
    }
    index = index < 12 ? index : index < 30 ? index - 18 : index - 30;
    const auto grid = Game::Ptr(ui, 0x3C8); const auto rows = Game::U32(grid, 0x124), cols = Game::U32(grid, 0x128);
    if (!rows || rows > 8 || (rows != 1 && (!cols || cols > 12 || index >= rows * cols))) return 0;
    const auto column = rows == 1 ? index : index % cols, row = Memory::Add(Game::Ptr(grid, 0x154), rows == 1 ? 0 : index / cols * 0x10);
    const auto count = Game::U32(row, 4);
    return count <= 32 && column < count ? Game::Ptr(Game::Ptr(row, 8), column * 4) : 0;
}
DWORD Interval() { return static_cast<DWORD>((std::max)(20, g_settings.AutoCastMouseDelayMs)); }
bool Position(HWND window, LPARAM& pos) { return Input::ClientCursorPos(window, g_host.cursor, g_host.client, g_host.rect, pos); }
void Cancel() { g_armed = g_pending = g_pendingSelf = false; g_button = g_pendingAllowed = 0; g_pendingUnit = g_pendingUi = 0; g_pendingWindow = nullptr; }
void ResetSession(bool active) {
    ++g_epoch; g_active = active; Cancel(); g_claimed = {}; g_retiredClaims = {}; g_heroClaimed = {};
    g_heroTap = {}; g_unitClaimed = {}; g_sideRelease = 0; g_savedUnit = {};
}
void CALLBACK Timer(HWND window, UINT message, UINT_PTR id, DWORD) { if (!window && message == WM_TIMER && g_timer && id == g_timer) Pulse(); }
void EnsureTimer() {
    Input::EnsureRepeatTimer(g_host.window(), g_active, g_settings.AutoCast || Bindings(g_settings),
        Interval(), Timer, g_host.timer, g_host.kill, g_timer, g_timerWindow, Cancel);
}
uintptr_t HeroUnit(size_t slot) {
    const auto rows = Game::Ptr(Game::Ptr(g_host.ui(), 0x3DC), 0x154), row = rows ? Memory::Add(rows, slot * 0x10) : 0;
    const auto count = Game::U32(row, 4);
    return Game::Ptr(count && count <= 32 ? Game::Ptr(Game::Ptr(row, 8), 0) : 0, 0x1C4);
}
bool UnitLive(uintptr_t unit, uint32_t low, uint32_t high) {
    if (!unit || Objects::ClassId(g_image, unit) != 0x2B773375 || Game::U32(unit, 0xC, 0xFFFFFFFF) != low ||
        Game::U32(unit, 0x10, 0xFFFFFFFF) != high || low == 0xFFFFFFFF || high == 0xFFFFFFFF || (Game::U32(unit, 0x5C, 0x100) & 0x100)) return false;
    return Game::ValidTagNode(Game::Addr<NodeLookup>(g_image, 0x37350)(low, high));
}
uintptr_t LocalPlayer() { return Game::LocalPlayer(Game::War3(g_image), false); }
bool UnitPosition(uintptr_t unit, float& x, float& y) {
    auto object = Game::Ptr(unit, 0x28);
    for (unsigned depth = 0; object && depth < 16; ++depth) {
        const auto table = Game::Ptr(object, 0);
        const auto tier = Game::ModelTier(g_image, table);
        if (!tier) return false;
        const auto next = Game::Ptr(object, 0x24);
        uintptr_t point = !next ? Memory::Add(object, tier == 2 ? 0xC0 : 0x88) : Game::Ptr(object, 0x20) ? Memory::Add(Game::Ptr(object, 0x20), 0x88) : 0;
        if (point) return Game::ReadReal(point, x) && Game::ReadReal(Memory::Add(point, 4), y);
        object = next;
    }
    return false;
}
template <class Check> bool SelectNative(uintptr_t unit, uintptr_t player, uintptr_t manager, const Check& same) {
    if (!same()) return false;
    Game::Addr<void(__cdecl*)()>(g_image, 0x1DB310)();
    const auto id = Game::U8(player, 0x30, 0xFF);
    if (!same() || id >= 16) return false;
    Game::Addr<void(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, unsigned, int, int, int)>(g_image, 0x26FF80)(manager, 0, unit, id, 0, 1, 1);
    if (!same()) return false;
    Game::Addr<void(__fastcall*)(uintptr_t, uintptr_t, int)>(g_image, 0x2735E0)(manager, 0, 0);
    if (!same()) return false;
    Game::Addr<void(__fastcall*)(uintptr_t, uintptr_t)>(g_image, 0x3599F0)(0, 0);
    return same();
}
template <class Check> void MoveUnitCamera(uintptr_t unit, uintptr_t ui, const Check& same) {
    float x = 0, y = 0; const auto camera = Game::Ptr(ui, 0x254);
    if (camera && Game::ProbeU32(camera, 0x44) && UnitPosition(unit, x, y) && same() && Game::Ptr(ui, 0x254) == camera)
        Game::Addr<void(__fastcall*)(uintptr_t, uintptr_t, float, float, int, int, int)>(g_image, 0x344750)(camera, 0, x, y, 0, 0, 0);
}
uint32_t SelectionCount(uintptr_t manager) { return (std::max)(Game::U32(manager, 0x10, 13), Game::U32(manager, 0x1D4, 13)); }
bool SaveUnit() {
    const auto ui = g_host.ui(); const auto window = g_host.window();
    const auto player = LocalPlayer(), manager = Game::Ptr(player, 0x34);
    if (!player || !manager || !Game::ProbeU32(manager, 0x1D8) || !SelectionCount(manager) || SelectionCount(manager) > 12) return false;
    const auto unit = Game::Ptr(manager, 0x1D8); uint32_t low = 0, high = 0;
    if (!Game::ReadTag(unit, low, high) || !UnitLive(unit, low, high) || !SameUi(ui, window)) return false;
    if (Game::PlayerAt(Game::War3(g_image), Objects::OwnerSlot(g_image, unit)) != player) return false;
    if (!SameUi(ui, window) || Blocked(ui) || LocalPlayer() != player || Game::Ptr(player, 0x34) != manager ||
        !SelectionCount(manager) || SelectionCount(manager) > 12 || Game::Ptr(manager, 0x1D8) != unit || !UnitLive(unit, low, high)) return false;
    g_savedUnit = { unit, player, ui, low, high }; return true;
}
void SelectSaved(bool manual) {
    const auto saved = g_savedUnit; const auto window = g_host.window();
    if (!Ready() || Blocked(g_host.ui()) || !saved.unit || saved.ui != g_host.ui() || saved.player != LocalPlayer() || !UnitLive(saved.unit, saved.low, saved.high)) return;
    const auto manager = Game::Ptr(saved.player, 0x34);
    if (!manager || !Game::ProbeU32(manager, 0x1D8) || SelectionCount(manager) > 12) return;
    const auto same = [&] {
        return SameUi(saved.ui, window) && !Blocked(saved.ui) && g_savedUnit.unit == saved.unit && g_savedUnit.low == saved.low &&
            g_savedUnit.high == saved.high && LocalPlayer() == saved.player && Game::Ptr(saved.player, 0x34) == manager &&
            Game::ProbeU32(manager, 0x1D8) && SelectionCount(manager) <= 12 && UnitLive(saved.unit, saved.low, saved.high);
    };
    Hooks::ScopedFlag guard(g_dispatching);
    if ((!SelectionCount(manager) || Game::Ptr(manager, 0x1D8) != saved.unit) && !SelectNative(saved.unit, saved.player, manager, same)) return;
    if (g_settings.UnitCameraMode && (manual || g_settings.UnitCameraMode == 2)) MoveUnitCamera(saved.unit, saved.ui, same);
}
bool ActivateUnit(unsigned key, bool repeat, bool inspect = false) {
    const auto modifiers = ModifierMask() & ~Input::ModifierBit(key); const auto keys = g_settings.UnitKeys();
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto b = g_cachedUnitKeys[i].Parse(*keys[i]);
        if (!b || b.code != key || b.modifiers != modifiers) continue;
        if (repeat && (key >= g_unitClaimed.size() || g_unitClaimed[key] != i + 1)) return false;
        if (inspect) return true;
        if (key < g_claimed.size()) { g_claimed[key] = true; g_unitClaimed[key] = static_cast<uint8_t>(i + 1); }
        g_pending = false;
        if (repeat && i != 1) return true;
        if (i == 1) SelectSaved(true);
        else {
            Hooks::ScopedFlag guard(g_dispatching);
            if (i == 0) SaveUnit(); else if (i == 2) g_unitAutoSelect = !g_unitAutoSelect;
            else if (Ready() && !Blocked(g_host.ui())) Game::Addr<void(__cdecl*)()>(g_image, 0x1DB310)();
        }
        return true;
    }
    return false;
}
bool ActivateHero(unsigned key, bool repeat, bool inspect = false) {
    if (!g_settings.HeroHotkeys) return false;
    const unsigned modifiers = ModifierMask() & ~Input::ModifierBit(key);
    for (unsigned exact = 0; exact < 2; ++exact) for (size_t i = 0; i < 7; ++i) {
        const auto b = g_cachedHeroKeys[i].Parse(g_settings.HeroBindings[i].Key); if (!b) continue;
        const bool alias = key >= VK_F1 && key < VK_F1 + 7 && !modifiers;
        if (alias ? i != key - VK_F1 : b.code != key) continue;
        if (!alias && (exact ? ((b.modifiers & 4u) || b.modifiers != (modifiers & ~4u)) : b.modifiers != modifiers)) continue;
        if (inspect) return true;
        if (key < g_claimed.size()) { g_claimed[key] = true; g_heroClaimed[key] = true; }
        g_pending = false;
        const auto ui = g_host.ui(), unit = HeroUnit(i); const auto window = g_host.window();
        const auto player = LocalPlayer(), manager = Game::Ptr(player, 0x34); uint32_t low = 0, high = 0;
        if (!manager || Game::U8(player, 0x30, 0xFF) >= 16 || !Game::ReadTag(unit, low, high) || !UnitLive(unit, low, high)) return true;
        const auto now = g_host.tick64();
        const auto same = [&] {
            return SameUi(ui, window) && !Blocked(ui) && HeroUnit(i) == unit &&
                LocalPlayer() == player && Game::Ptr(player, 0x34) == manager && UnitLive(unit, low, high);
        };
        Hooks::ScopedFlag guard(g_dispatching);
        if (!SelectNative(unit, player, manager, same)) return true;
        const bool move = g_settings.HeroBindings[i].MoveCamera && (g_settings.HeroCameraMode == 2 || (g_settings.HeroCameraMode == 1 && !repeat) ||
            (g_settings.HeroCameraMode == 0 && g_heroTap[i] && now >= g_heroTap[i] && now - g_heroTap[i] <= static_cast<ULONGLONG>(g_settings.HeroCameraTimeoutMs)));
        g_heroTap[i] = move ? 0 : now;
        if (move) MoveUnitCamera(unit, ui, same);
        return true;
    }
    return false;
}
bool ActivateCommand(unsigned key, bool inspect = false) {
    if (!Commands(g_settings)) return false;
    const auto unit = Selected(); if (!unit || (g_settings.HotkeysHeroesOnly && !Game::IsHeroUnit(unit))) return false;
    const size_t group = Shop(unit) ? 30 : Game::Ptr(Game::Ptr(Game::Ptr(g_host.ui(), 0x3C8), 0x1BC), 8) ? 18 : 0;
    const auto selfKey = g_cachedSelfKey.Parse(g_settings.SelfCastKey), toggleKey = g_cachedToggleKey.Parse(g_settings.AutocastToggleKey);
    const bool self = selfKey && (g_host.key(selfKey.code) & 0x8000), toggle = toggleKey && (g_host.key(toggleKey.code) & 0x8000);
    const auto helperMask = (self ? Input::ModifierBit(selfKey.code) : 0u) | (toggle ? Input::ModifierBit(toggleKey.code) : 0u);
    const auto pressedMask = Input::ModifierBit(key), modifiers = ModifierMask() & ~helperMask & ~pressedMask;
    const auto previewModifiers = WfeSourceRanges::CommandModifiers();
    for (unsigned pass = 0; pass < 4; ++pass) for (size_t i = 0; i < 42; ++i) {
        if ((i < 12 || i >= 18) && (i < group || i >= group + 12)) continue;
        const auto b = g_cachedCommandKeys[i].Parse(g_settings.CommandBindings[i].Key);
        if (!b || b.code != key || ((pass & 1u) && !previewModifiers)) continue;
        const auto compared = (pass & 1u) ? modifiers & ~previewModifiers : modifiers;
        if (!(pass >= 2 ? !(b.modifiers & 4u) && b.modifiers == (compared & ~4u) : b.modifiers == compared)) continue;
        if (inspect) return true;
        if (key < g_claimed.size()) g_claimed[key] = true; g_pending = false;
        const auto command = Command(i);
        if (WfeSourceRanges::CaptureCommand(unit, command)) return true;
        if (Cast(command, toggle, g_settings.CommandBindings[i].SmartCast, b.modifiers | helperMask | pressedMask, self) && g_pending) g_pendingUnit = unit;
        return true;
    }
    return false;
}
bool Activate(unsigned key, bool repeat, bool inspect = false) {
    const bool claimed = (!inspect || repeat) && key < g_claimed.size() && g_claimed[key];
    if (repeat && !claimed) return false;
    if (claimed && !Ready()) return true;
    if (!Ready() || !Bindings(g_settings) || Input::WinKeyDown(g_host.key) || Blocked(g_host.ui())) return claimed;
    if (repeat && key < g_unitClaimed.size() && g_unitClaimed[key]) { ActivateUnit(key, true, inspect); return true; }
    if ((!repeat || (key < g_heroClaimed.size() && g_heroClaimed[key])) && ActivateHero(key, repeat, inspect)) return true;
    if (claimed && (!g_settings.AutoCast || g_heroClaimed[key])) return true;
    return ActivateCommand(key, inspect) || claimed || ActivateUnit(key, repeat, inspect);
}
bool SideButtonConfigured(unsigned code) {
    for (size_t i = 0; i < 42; ++i) if (g_cachedCommandKeys[i].Parse(g_settings.CommandBindings[i].Key).code == code) return true;
    if (g_settings.HeroHotkeys) for (size_t i = 0; i < 7; ++i) if (g_cachedHeroKeys[i].Parse(g_settings.HeroBindings[i].Key).code == code) return true;
    const auto unitKeys = g_settings.UnitKeys();
    for (size_t i = 0; i < unitKeys.size(); ++i) if (g_cachedUnitKeys[i].Parse(*unitKeys[i]).code == code) return true;
    return false;
}
void RepeatSideButton() {
    if (!g_settings.AutoCast) { g_armed = false; return; }
    const bool x1Down = (g_host.key(VK_XBUTTON1) & 0x8000) != 0, x2Down = (g_host.key(VK_XBUTTON2) & 0x8000) != 0;
    if (!x1Down) g_sideRelease &= ~1u; if (!x2Down) g_sideRelease &= ~2u;
    if ((!x1Down && !x2Down) || !Ready()) { g_armed = false; return; }
    const unsigned button = x1Down ? XBUTTON1 : XBUTTON2, code = button == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
    const bool claimed = g_claimed[code]; const auto window = g_host.window(); LPARAM pos = 0;
    if ((g_sideRelease & (button == XBUTTON1 ? 1u : 2u)) || g_retiredClaims[code] ||
        (!claimed && (SideButtonConfigured(code) || Modifiers())) || !Position(window, pos)) { g_armed = false; return; }
    const DWORD now = g_host.tick();
    if (!g_armed || g_button != button) { g_armed = true; g_button = button; g_lastRepeat = now; return; }
    if (now - g_lastRepeat < Interval()) return;
    g_lastRepeat = now;
    if (claimed) { Activate(code, true); return; }
    Hooks::ScopedFlag guard(g_dispatching);
    const auto high = static_cast<WPARAM>(button) << 16;
    g_host.dispatch(window, WM_XBUTTONUP, high, pos);
    if (Ready() && g_host.window() == window && (g_host.key(code) & 0x8000))
        g_host.dispatch(window, WM_XBUTTONDOWN, high | (button == XBUTTON1 ? MK_XBUTTON1 : MK_XBUTTON2), pos);
}
void FinishCast() {
    if (!g_pending) return;
    if (!SameUi(g_pendingUi, g_pendingWindow) || Modifiers(g_pendingAllowed) ||
        (g_pendingUnit && Selected() != g_pendingUnit) || g_host.tick() - g_pendingAt > 250) { g_pending = false; return; }
    if (!Game::Ptr(g_pendingUi, 0x1BC)) return;
    g_pending = false;
    if (g_pendingSelf) {
        const auto portrait = Game::Ptr(g_pendingUi, 0x3F4);
        if (Objects::Method(g_image, portrait, 0x10)) Game::Addr<void(__thiscall*)(uintptr_t, unsigned)>(g_image, 0xBE3A0)(portrait, 1);
        return;
    }
    const auto window = g_pendingWindow; LPARAM pos = 0;
    if (!Position(window, pos)) return;
    g_host.dispatch(window, WM_LBUTTONDOWN, MK_LBUTTON, pos);
    if (g_host.window() == window) g_host.dispatch(window, WM_LBUTTONUP, 0, pos);
}
bool IsCancelKey(UINT message, WPARAM key) {
    return Input::IsFocusLoss(message, key) || ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && (key == VK_RETURN || key == VK_ESCAPE));
}
const char* NativeRequirements(const GameImage& image, const WfeSettings& settings) {
    if (!image.base) return "Source auto-cast requires Game.dll 1.27.0.52240";
    if (Commands(settings) && !Sig::CheckCodes(image, { {0x46F440,{0x55,0x8B,0xEC,0x56,0x8B,0x75,8}}, {0xBE3A0,{0x55,0x8B,0xEC,0x56,0x68,0x64,0,9,0x40}} }))
        return "Source command keys rejected native ability/self-cast functions";
    if ((settings.HeroHotkeys || UnitBindings(settings)) && (!Sig::CheckCodes(image, {
        {0x1DB310,{0x8B,0x0D}}, {0x26FF80,{0x55,0x8B,0xEC,0x83,0xEC,8,0x53,0x57}}, {0x2735E0,{0x55,0x8B,0xEC,0x6A,0xFF,0x68}},
        {0x3599F0,{0x56,0x8B,0xF1,0x33,0xD2,0x33,0xC9}}, {0x344750,{0x55,0x8B,0xEC,0x83,0xE4,0xF8}}, {0x37350,{0x53,0x56,0x8B,0x35}} }) ||
        Game::Global(image, 0x1DB312) != image.Address(0xBE4238)))
        return "Source unit/hero keys rejected native selection/camera functions";
    return nullptr;
}
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_initialized, true, true,
        [&](const GameImage& img) { return !NativeRequirements(img, settings); }, nullptr, image, "Source auto-cast initialization rejected")) return err;
    if (g_initialized) return nullptr;
    g_image = image; g_settings = settings; g_thread = g_host.thread(); g_initialized = true; ++g_epoch; g_reloadOwner = GetCurrentThreadId();
    Hooks::OnRollback([] { g_reloadOwner = 0; ++g_epoch; g_initialized = false; g_image = {}; g_thread = 0; g_retiredClaims = {}; g_sideRelease = 0; });
    return nullptr;
}
void Entered() { if (g_initialized && Owner()) { ResetSession(true); EnsureTimer(); } }
void Leaving() { if (!Owner()) return; ResetSession(false); if (g_timer) g_host.kill(nullptr, g_timer); g_timer = 0; g_timerWindow = nullptr; }
void Pulse() {
    if (!g_initialized || !Owner() || g_dispatching) return;
    EnsureTimer(); if (g_pulsing) return;
    Hooks::ScopedFlag pulseGuard(g_pulsing);
    { Hooks::ScopedFlag guard(g_dispatching); FinishCast(); }
    RepeatSideButton();
}
void GameTick() { if (g_initialized && Owner() && !g_dispatching && g_unitAutoSelect) SelectSaved(false); }
bool OwnsMouse(unsigned code) { return g_initialized && g_active && Owner() && WfeCommandKeys::MouseButton(code) && g_claimed[code]; }
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags) {
    if (!CanHandle(window) || ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && (key == VK_RETURN || key == VK_ESCAPE))) return false;
    Input::Event input; if (!Input::DecodeMessage(message, key, flags, input)) return false;
    if (input.code < g_retiredClaims.size() && g_retiredClaims[input.code] && (input.up || !input.keyboard || input.repeat)) return true;
    if (input.up || input.repeat) return input.code < g_claimed.size() && g_claimed[input.code];
    if (!Ready()) return false;
    const auto ui = g_host.ui(); Hooks::ScopedFlag guard(g_dispatching);
    return Activate(input.code, false, true) && SameUi(ui, window);
}
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM flags) {
    if (!Game::IsOwnerThread(g_reloadOwner) || !g_initialized || !Owner()) return false;
    Input::Event input; if (!Input::DecodeMessage(message, key, flags, input) || input.wheel) return false;
    if (!Input::CheckPressOwner(window, g_host.window, g_epoch, [] { return g_initialized && Owner(); })) return false;
    return (input.up || input.repeat) ? (g_claimed[input.code] || g_retiredClaims[input.code]) : (!input.keyboard && g_retiredClaims[input.code]);
}
void ObserveMessage(HWND window, UINT message, WPARAM key, LPARAM flags) {
    if (!CanHandle(window)) return;
    if (IsCancelKey(message, key)) { Cancel(); return; }
    Input::Event input; if (Input::DecodeMessage(message, key, flags, input) && input.down && !input.keyboard) g_pending = false;
}
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags) {
    if (!CanHandle(window)) return false;
    if (IsCancelKey(message, key)) { Cancel(); return false; }
    Input::Event input; if (!Input::DecodeMessage(message, key, flags, input)) return false;
    const auto code = input.code;
    if (input.up) { const bool c = g_claimed[code] || g_retiredClaims[code]; ClearClaim(code); g_retiredClaims[code] = false; return c; }
    if (!input.down) return false;
    if (code < g_retiredClaims.size() && g_retiredClaims[code]) { if (!input.keyboard || input.repeat) return true; g_retiredClaims[code] = false; }
    if (!input.keyboard) g_pending = false;
    if (!input.repeat) ClearClaim(code);
    return Activate(code, input.repeat);
}
bool Cast(uintptr_t command, bool toggle, bool quick, unsigned allowedModifiers, bool self) {
    if (!Ready() || g_dispatching || Modifiers(allowedModifiers) || Game::Ptr(command, 0) != g_image.Address(0x98F6A8) || !Game::Ptr(command, 0x190)) return false;
    const auto context = Game::Ptr(command, 0x190), method = Objects::Method(g_image, command, 0x6C); uint32_t flags = 0;
    if (!method || !Game::Read(command, 0x138, flags)) return false;
    const auto written = flags | 2u; if (!Game::Write(command, 0x138, written)) return false;
    Hooks::ScopedFlag guard(g_dispatching); const auto ui = g_host.ui(); const auto window = g_host.window();
    const bool result = reinterpret_cast<int(__thiscall*)(uintptr_t, unsigned)>(method)(command, toggle ? 4 : 1) != 0;
    const bool same = Game::Ptr(command, 0) == g_image.Address(0x98F6A8) && Game::Ptr(command, 0x190) == context;
    if (same && Game::U32(command, 0x138) == written) Game::Write(command, 0x138, flags);
    if (result && same && (quick || self) && !toggle && SameUi(ui, window)) {
        g_pending = true; g_pendingUi = ui; g_pendingWindow = window; g_pendingAt = g_host.tick(); g_pendingAllowed = allowedModifiers; g_pendingSelf = self; g_pendingUnit = 0;
    }
    return result;
}
struct ReloadState {
    DWORD creator = 0; std::optional<WfeSettings> settings; ReloadOps::TimerBase base;
    decltype(&GetCurrentThreadId) threadCall = nullptr; const char* (*validate)(const GameImage&, const WfeSettings&) = nullptr;
    bool Stable() const {
        return GetCurrentThreadId() == creator && g_reloadOwner == creator && settings && g_initialized && !g_dispatching && !g_pulsing &&
            g_thread == base.thread && g_host.thread == threadCall && g_host.validate == validate &&
            base.SameBase(g_epoch, g_active, g_timer, g_image, g_host.window, g_host.ui, g_host.timer, g_host.kill);
    }
    bool Matches() const {
        return Stable() && threadCall() == base.thread && Stable() && !validate(g_image, *settings) && Stable() &&
            base.windowCall() == base.window && Stable() && base.uiCall() == base.ui && Stable() && !validate(g_image, *settings) && Stable();
    }
};
Reload::Reload() = default;
Reload::~Reload() { Cancel(); }
bool Reload::Current() const { return CurrentWith(g_reloadOwner); }
bool Reload::Cancel() { return CancelTimerState(); }
const char* Reload::Prepare(const WfeSettings& settings) {
    return PrepareTimer(g_reloadOwner, g_initialized && !g_dispatching && !g_pulsing, settings, [&](ReloadState& s) -> const char* {
        auto& b = s.base; s.creator = creator_; s.settings.emplace(settings); s.threadCall = g_host.thread; s.validate = g_host.validate;
        b.Capture(g_thread, g_epoch, g_active, g_timer, g_image, g_host.window, g_host.ui, g_host.timer, g_host.kill);
        if (!b.windowCall || !b.uiCall || !s.threadCall || !b.create || !b.kill || !s.validate) return "Auto-cast reload host is incomplete";
        if (s.threadCall() != b.thread || !s.Stable()) return "Auto-cast reload thread changed during preparation";
        const auto err = s.validate(g_image, *s.settings);
        if (!s.Stable()) return "Auto-cast reload lifecycle changed during validation";
        if (err) return err;
        b.window = b.windowCall(); if (!s.Stable()) return "Auto-cast reload lifecycle changed while reading the window";
        b.ui = b.uiCall(); if (!s.Matches()) return "Auto-cast reload lifecycle changed during preparation";
        const auto period = static_cast<UINT>((std::max)(20, s.settings->AutoCastMouseDelayMs));
        return b.StageTimer(s.settings->AutoCast || Bindings(*s.settings), g_timerWindow, period == Interval(), period, Timer, [&] { return s.Matches(); });
    }, "Auto-cast reload preparation rejected");
}
bool Reload::PublishPrepared() {
    return PublishTimer(g_settings, g_timer, g_timerWindow, [] {
        for (size_t i = 0; i < g_retiredClaims.size(); ++i) g_retiredClaims[i] = g_retiredClaims[i] || g_claimed[i];
        WfeSourceAutoCast::Cancel(); g_heroClaimed = {}; g_unitClaimed = {}; g_heroTap = {}; g_sideRelease = 3;
        if (g_settings.UnitAutoSelectKey.empty()) g_unitAutoSelect = false;
        if (!UnitBindings(g_settings)) g_savedUnit = {};
        ++g_epoch;
    });
}
}

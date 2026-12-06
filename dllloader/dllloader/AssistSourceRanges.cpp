#include "AssistSourceRanges.h"
#include "AssistSourceRangeQueries.h"
#include "AssistSourceIndicatorAssets.h"
#include "AssistSourceWindow.h"
#include "AssistSourceInterface.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceCommon.h"

namespace WfeSourceRanges {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using Geometry = WfeSourceDecals::Geometry;
using Kind = WfeSourceDecals::Kind;
using Focus = uintptr_t(__thiscall*)(uintptr_t, uintptr_t);
GameImage g_image; WfeSettings g_settings;
NodeLookup g_lookup = nullptr; Focus g_focus = nullptr; HMODULE g_resources = nullptr;
bool g_reloadPending = false, g_initialized = false, g_active = false, g_busy = false, g_assetsFailed = false, g_needsHide = false;
DWORD g_thread = 0; uint64_t g_epoch = 0; const char* g_error = nullptr;
std::array<bool, 5> g_inhibited{};
struct SpellState { uint32_t id = 0, low = 0, high = 0; uintptr_t unit = 0; uint64_t epoch = 0; } g_captured, g_lastSpell;
std::array<Input::CachedKey, 5> g_cachedRangeKeys{};
struct CachedRangeColor { std::string raw; uint32_t color = 0; bool valid = false; };
std::array<CachedRangeColor, 3> g_cachedRangeColors{};

const char* Prepare() {
    if (WfeSourceIndicatorAssets::Ready()) return nullptr;
    std::wstring dir;
    return Game::ExecutableDir(dir) ? WfeSourceIndicatorAssets::Prepare(g_resources, dir) : "Cannot identify the source range game directory";
}
struct Host {
    bool (*ready)() = WfeSourceWindow::CanInteract; uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    bool (*hidden)() = WfeSourceInterface::Hidden; decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
    decltype(&GetKeyState) key = GetKeyState; const char* (*prepare)() = Prepare;
    bool (*attack)(uintptr_t, Geometry&) = WfeSourceRangeQueries::Attack;
    bool (*sight)(uintptr_t, Geometry&) = WfeSourceRangeQueries::Sight;
    bool (*spell)(uintptr_t, uint32_t, Geometry&) = WfeSourceRangeQueries::Spell;
    bool (*draw)(Kind, const Geometry&, uint32_t, bool, bool) = WfeSourceDecals::Draw;
} g_host;

bool Owner() { return g_initialized && g_thread && g_host.thread() == g_thread; }
bool Ready() {
    if (!Owner() || !g_active || !g_host.ready() || g_host.hidden()) return false;
    const auto ui = g_host.ui(); return Game::IsGameUiRoot(g_image, ui) && !Game::UiBlocked(ui);
}
bool Down(size_t n) {
    if (g_inhibited[n]) return false;
    const auto key = g_cachedRangeKeys[n].Parse(*g_settings.RangeKeys()[n]);
    if (!key || !(g_host.key(key.code) & 0x8000) || Input::WinKeyDown(g_host.key)) return false;
    const auto mods = Input::Modifiers(g_host.key) & ~Input::ModifierBit(key.code);
    return n == 3 ? (mods & key.modifiers) == key.modifiers : mods == key.modifiers;
}
void UpdateInhibits(bool setAll) {
    const auto keys = g_settings.RangeKeys();
    for (size_t n = 0; n < keys.size(); ++n) {
        if (!setAll && !g_inhibited[n]) continue;
        const auto key = g_cachedRangeKeys[n].Parse(*keys[n]);
        const bool held = key && (g_host.key(key.code) & 0x8000);
        if (setAll || !held) g_inhibited[n] = held;
    }
}
void Cancel() { g_captured = {}; g_lastSpell = {}; }
void Hide(uint64_t epoch) {
    for (unsigned n = 0; n < 3 && Owner() && g_active && g_epoch == epoch; ++n) g_host.draw(static_cast<Kind>(n), {}, 0, false, false);
    if (Owner() && g_active && g_epoch == epoch) g_needsHide = false;
}
struct Context {
    uintptr_t ui = 0, world = 0, player = 0, selection = 0, unit = 0, node = 0;
    uint32_t low = 0, high = 0; uint16_t slot = 0xFFFF; uint64_t epoch = 0;
    bool Current() const {
        return Ready() && epoch == g_epoch && ui == g_host.ui() && world == Game::War3(g_image) &&
            Game::ProbeByte(world, 0xFF) && Game::SelectionMatches(g_image, world, slot, player, selection, unit, low, high, node);
    }
    bool Matches(const SpellState& s) const { return s.id && s.epoch == epoch && s.unit == unit && s.low == low && s.high == high; }
    SpellState Spell(uint32_t id) const { return { id, low, high, unit, epoch }; }
};
bool Capture(Context& c) {
    if (!Ready() || !g_lookup) return false;
    c.ui = g_host.ui(); c.world = Game::War3(g_image); c.epoch = g_epoch;
    if ((c.slot = Game::U16(c.world, 0x28, 0xFFFF)) >= 16) return false;
    c.player = Game::PlayerAt(c.world, c.slot); c.selection = Game::Ptr(c.player, 0x34); c.unit = Game::Ptr(c.selection, 0x1D8);
    if (!Game::ReadTag(c.unit, c.low, c.high) || !c.Current()) return false;
    c.node = g_lookup(c.low, c.high); return c.node && c.Current();
}
uintptr_t Hover(const Context& c) {
    if (!c.Current()) return 0;
    uintptr_t hover = Game::Ptr(Game::Global(g_image, 0xBBA0D0), 0x16C);
    if (!hover) {
        const auto mgr = Game::Global(g_image, 0xBB9D84);
        if (mgr && g_focus && Game::ProbeByte(mgr, 0xB3) && Objects::Method(g_image, mgr, 0x28)) {
            const auto backdrop = Game::Ptr(c.ui, 0x3BC);
            hover = g_focus(mgr, g_image.Address(0xB66308));
            if (!c.Current() || Game::Global(g_image, 0xBB9D84) != mgr || Game::Ptr(c.ui, 0x3BC) != backdrop) return 0;
            if (hover == backdrop) hover = 0;
        }
    }
    if (Game::IsVt(g_image, hover, 0x9911EC)) hover = Game::Ptr(hover, 0x6C);
    return c.Current() && Game::ProbeSpan(hover, 0x193) ? hover : 0;
}
bool CommandInUi(const Context& c, uintptr_t button) {
    if (!c.Current() || !Game::IsVt(g_image, button, 0x98F6A8)) return false;
    bool found = false;
    Game::WalkUiCommandButtons(c.ui, 12, 32, false, true, [&](uintptr_t b) { return !(found = (b == button)); });
    return found && c.Current();
}
uint32_t AbilityId(const Context& c, uintptr_t button) {
    if (!CommandInUi(c, button)) return 0;
    const auto ctx = Game::Ptr(button, 0x190); uint32_t order = 0, id = 0;
    if (!ctx || !Game::Read(ctx, 8, order) || !Game::Read(ctx, 4, id)) return 0;
    if (order >= 0xD0007 && order <= 0xD000B) return c.Matches(g_lastSpell) ? g_lastSpell.id : 0;
    return id && !Game::ExcludedAbility(id) && c.Current() ? id : 0;
}
uint32_t Color(size_t n, const std::string& text) {
    auto& slot = g_cachedRangeColors[n];
    if (!slot.valid || slot.raw != text) slot = { text, Game::ParseHex32(text), true };
    return slot.color;
}
void Reset() {
    g_initialized = g_active = g_busy = g_assetsFailed = g_needsHide = false;
    g_thread = 0; g_epoch = 0; g_image = {}; g_lookup = nullptr; g_focus = nullptr; g_resources = nullptr; g_error = nullptr;
    g_inhibited = {}; Cancel();
}
bool Signatures(const GameImage& i) {
    return Sig::CheckCodes(i, { { 0x996E0, {0x55,0x8B,0xEC,0x6A,0xFF,0x68} }, { 0x99710, {0xF6,0x87,0xB0,0,0,0,3} },
        { 0x99877, {0xC2,4,0} }, { 0x37350, {0x53,0x56,0x8B,0x35} } }) &&
        Sig::CodePtr(i, 0x9D030, {0x89,0x0D}, 0xBB9D84) && Memory::Range(i.Address(0xBBA0D0), 4) && Memory::Range(i.Address(0xB66308), 8);
}
}
const char* LastError() { return g_error; }
void Entered() {
    if (!Owner()) return;
    if (g_active) { const auto epoch = g_epoch; Leaving(); if (g_epoch != epoch + 1) return; }
    ++g_epoch; g_active = g_needsHide = true; g_assetsFailed = false; g_error = nullptr;
    Cancel(); UpdateInhibits(true); WfeSourceRangeQueries::Entered(); WfeSourceDecals::Entered();
}
void Leaving() {
    if (!Owner()) return;
    ++g_epoch; g_active = g_needsHide = false; Cancel(); g_inhibited = {};
    WfeSourceRangeQueries::Leaving(); WfeSourceDecals::Leaving();
}
void ObserveMessage(UINT message, WPARAM key, LPARAM) {
    if (!Owner()) return;
    const bool focusLoss = Input::IsFocusLoss(message, key), keyDown = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    if (focusLoss || (keyDown && (key == VK_RETURN || key == VK_ESCAPE))) { Cancel(); UpdateInhibits(true); Hide(g_epoch); }
    const bool relevant = focusLoss || keyDown || message == WM_KEYUP || message == WM_SYSKEYUP || message == WM_ACTIVATEAPP || message == WM_ACTIVATE;
    if (!relevant && !g_captured.id) return;
    UpdateInhibits(false);
    if (g_captured.id && !Down(3)) g_captured = {};
}
unsigned CommandModifiers() {
    if (!Ready() || !Down(3)) return 0;
    const auto key = g_cachedRangeKeys[3].Parse(g_settings.RangeSpellKey);
    return key.modifiers | Input::ModifierBit(key.code);
}
bool CaptureCommand(uintptr_t unit, uintptr_t button) {
    if (!Ready() || !Down(3)) return false;
    if (g_busy) return true;
    Hooks::ScopedFlag busy(g_busy); g_captured = {};
    Context c;
    if (!Capture(c) || c.unit != unit) return true;
    if (const auto id = AbilityId(c, button); id && c.Current()) g_captured = g_lastSpell = c.Spell(id);
    return true;
}
void Pulse() {
    if (g_reloadPending && Owner() && !g_busy) { g_reloadPending = false; Leaving(); if (WfeSourceWindow::InGame()) Entered(); }
    if (!Owner() || !g_active || g_busy) return;
    Hooks::ScopedFlag busy(g_busy);
    const auto epoch = g_epoch; UpdateInhibits(false);
    const std::array<bool, 5> held{ Down(0), Down(1), Down(2), Down(3), Down(4) };
    const bool anyKey = held[0] || held[1] || held[2] || held[3] || held[4];
    if (!anyKey && !g_needsHide && !g_captured.id && !g_lastSpell.id) return;
    if (!Ready()) { Cancel(); UpdateInhibits(true); if (g_needsHide) Hide(epoch); return; }
    if (!held[3]) g_captured = {};
    if (!held[3] && !held[4]) g_lastSpell = {};
    Context c;
    if (!anyKey || !Capture(c)) { Cancel(); if (g_needsHide) Hide(epoch); return; }
    if (!c.Matches(g_captured)) g_captured = {};
    if (!c.Matches(g_lastSpell)) g_lastSpell = {};
    const auto alive = [&] {
        if (!c.Current()) { Hide(epoch); return false; }
        for (size_t n = 0; n < held.size(); ++n) if (held[n] != Down(n)) { Hide(epoch); return false; }
        return true;
    };
    const auto hover = held[1] || ((held[3] || held[4]) && !g_captured.id) ? Hover(c) : 0;
    if (!alive()) return;
    const bool attack = held[0] || (held[1] && Game::IsVt(g_image, hover, 0x9912CC));
    const uint32_t spell = held[3] && c.Matches(g_captured) ? g_captured.id : (held[3] || held[4]) ? AbilityId(c, hover) : 0;
    if (spell) g_lastSpell = c.Spell(spell);
    if ((attack || held[2] || spell) && !g_assetsFailed) {
        const auto error = g_host.prepare();
        if (!alive()) return;
        if (error) { g_assetsFailed = true; g_error = error; }
    }
    const std::array<bool, 3> requested{ attack, held[2], spell != 0 };
    const std::array<const std::string*, 3> colors{ &g_settings.RangeAttackColor, &g_settings.RangeSightColor, &g_settings.RangeSpellColor };
    g_needsHide = true;
    for (unsigned n = 0; n < 3 && alive(); ++n) {
        Geometry geometry;
        const bool show = requested[n] && !g_assetsFailed &&
            (n == 0 ? g_host.attack(c.unit, geometry) : n == 1 ? g_host.sight(c.unit, geometry) : g_host.spell(c.unit, spell, geometry));
        if (!alive()) return;
        g_host.draw(static_cast<Kind>(n), geometry, Color(n, *colors[n]), g_settings.RangeCustomColors, show);
    }
}
bool CanReload() { return !g_initialized || (Owner() && !g_busy); }
const char* PrepareReload(const WfeSettings& settings) {
    if (!CanReload()) return "Range settings are busy";
    if (g_initialized) return nullptr;
    auto old = g_settings; const auto error = Initialize(settings);
    using std::swap; swap(g_settings, old); return error;
}
void PublishSettings(WfeSettings& settings) noexcept {
    const auto display = [](const WfeSettings& s) {
        return std::tie(s.RangeAttackKey, s.RangeAttackHoverKey, s.RangeSightKey, s.RangeSpellKey,
            s.RangeSpellHoverKey, s.RangeCustomColors, s.RangeAttackColor, s.RangeSightColor, s.RangeSpellColor);
    };
    const bool changed = display(g_settings) != display(settings);
    using std::swap; swap(g_settings, settings);
    if (changed || (g_initialized && !g_active)) g_reloadPending = true;
}
const char* Initialize(const WfeSettings& settings) {
    if (!settings.Valid()) return "Invalid source range settings";
    if (!settings.RangesConfigured()) return nullptr;
    if (g_initialized) return Owner() ? nullptr : "Source ranges require the owning UI thread";
    const auto image = LoadedGame();
    if (!image.base || !Signatures(image)) return "Source range focus instructions do not match 1.27a";
    return Hooks::RunInBatch("Source range transaction could not start", "Source range transaction could not commit", [&]() -> const char* {
        HMODULE resources = nullptr;
        if (!Hooks::PinModule(&Initialize, &resources)) return "Cannot pin source range resources";
        const Game::ImageBinder at{ image };
        g_image = image; g_thread = g_host.thread(); g_settings = settings; g_resources = resources;
        g_lookup = at[0x37350]; g_focus = at[0x996E0]; Hooks::OnRollback(Reset);
        if (const auto err = WfeSourceRangeQueries::Initialize(image, true)) return err;
        if (const auto err = WfeSourceDecals::Initialize(image, true)) return err;
        g_initialized = true; return nullptr;
    });
}
}

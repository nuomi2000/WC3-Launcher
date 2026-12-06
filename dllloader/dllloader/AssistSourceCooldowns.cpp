#include "AssistSourceCooldowns.h"
#include "AssistSourceCommon.h"
#include "AssistSourceLayoutCommon.h"
#include "AssistSourceFrames.h"
#include "AssistSourceWindow.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceSprites.h"
#include <unordered_map>

namespace WfeSourceCooldowns {
namespace {
using namespace WfeSource;
namespace Frames = WfeSourceFrames;
namespace Sprites = WfeSourceSprites;
using Frames::Text;
using UnitClass = bool(__fastcall*)(uintptr_t, uint32_t);
struct Indicator { uintptr_t sprite = 0, vtable = 0, matrix = 0; std::array<float, 9> saved{}; bool owned = false; };
struct Button { Text text; Indicator indicator; uintptr_t artFrame = 0; DWORD artLast = 0; bool artFailed = false, artApplied = false; };
struct Host {
    bool (*inGame)() = WfeSourceWindow::InGame;
    uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    decltype(&GetTickCount) tick = GetTickCount;
} g_host;
GameImage g_image; WfeSettings g_settings; UnitClass g_unitClass = nullptr;
bool g_initialized = false, g_clock = false, g_pulsing = false, g_leaving = false, g_pendingLeave = false, g_reloadPending = false;
DWORD g_reloadThread = 0, g_last = 0; uint64_t g_epoch = 0; uintptr_t g_ui = 0;
std::unordered_map<uintptr_t, Button> g_buttons;

bool Current(uint64_t epoch) { return epoch == g_epoch && !g_leaving && !g_pendingLeave; }
float Remaining(uintptr_t context) {
    const auto epoch = g_epoch;
    if (!Current(epoch)) return 0;
    const auto timer = [&](uintptr_t addr) { const auto v = Objects::Timer(g_image, addr); return Current(epoch) ? v : 0.f; };
    const auto ability = Game::Ptr(context, 0x6D4); const auto type = Game::U32(ability, 0x34);
    if (type == 0x41486572 || type == 0x41706974 || type == 0x41736964 || type == 0x41737564) return 0;
    if (type == 0x41736569 || type == 0x416D6169 || type == 0x4173656C) {
        const auto count = Game::U32(ability, 0xC8), item = Game::U32(context, 8, 0xFFFFFFFF);
        if (count > 12) return 0;
        for (uint32_t i = 0; i < count; ++i) {
            if (Game::U32(ability, 0xCC + i * 4, 0xFFFFFFFE) != item) continue;
            return timer(Memory::Add(ability, (Game::U32(ability, 0x1D0 + i * 0x1C) ? 0x1C4 : 0x318) + i * 0x1C));
        }
        return 0;
    }
    const auto classId = Objects::ClassId(g_image, ability);
    if (!Current(epoch) || !classId || !g_unitClass || !g_unitClass(classId, 0x41417370) || !Current(epoch)) return 0;
    const auto flags = Game::U32(ability, 0x20);
    return (flags & 0x200) && !(flags & 0x400) ? timer(Memory::Add(ability, 0xD0)) : 0;
}
std::string Format(float seconds, bool minutes) { return Objects::DurationText(seconds, minutes); }
void Restore(Indicator& indicator) {
    std::array<float, 9> cur{};
    if (indicator.owned && Game::Ptr(indicator.sprite, 0) == indicator.vtable &&
        Memory::FastRead(indicator.matrix, cur) && cur == std::array<float, 9>{}) Memory::FastWrite(indicator.matrix, indicator.saved);
    indicator = {};
}
void Suppress(uintptr_t button, Indicator& indicator) {
    const auto frame = Game::Ptr(button, 0x19C); const auto count = Game::U32(frame, 0x174);
    const auto sprite = count && count <= 64 ? Game::Ptr(Game::Ptr(frame, 0x178), 0) : 0;
    const auto vt = Game::Ptr(sprite, 0);
    const int tier = Game::ModelTier(g_image, vt);
    const DWORD off = tier == 1 ? 0x64 : tier == 2 ? 0x108 : 0;
    if (!off || !sprite) { Restore(indicator); return; }
    const auto matrix = Memory::Add(sprite, off);
    if (indicator.sprite != sprite || indicator.vtable != vt || indicator.matrix != matrix) Restore(indicator);
    std::array<float, 9> cur{};
    if (!Memory::FastRead(matrix, cur) || (indicator.owned && cur == std::array<float, 9>{})) return;
    for (float v : cur) if (!std::isfinite(v)) return;
    indicator = { sprite, vt, matrix, cur, false };
    indicator.owned = Memory::FastWrite(matrix, std::array<float, 9>{});
}
using ButtonSet = LayoutCommon::SmallVec<uintptr_t, 48>;
ButtonSet Collect(uintptr_t ui) {
    ButtonSet result; const auto expected = g_image.Address(0x98F6A8);
    Game::WalkUiCommandButtons(ui, 8, 8, true, false, [&](uintptr_t b) { if (Game::Ptr(b, 0) == expected) result.insert(b); return true; });
    return result;
}
void Release(Button& button) {
    Restore(button.indicator);
    if (button.artFrame) Sprites::SetCooldownArt(button.artFrame, false);
    button.artFrame = 0; button.artFailed = button.artApplied = false; Frames::Destroy(button.text);
}
bool Artwork(Button& button, uintptr_t frame, DWORD now, uint64_t epoch) {
    if (button.artFrame != frame) {
        Restore(button.indicator);
        if (button.artFrame) Sprites::SetCooldownArt(button.artFrame, false);
        if (!Current(epoch)) return false;
        button.artFrame = frame; button.artFailed = button.artApplied = false;
    }
    if (!frame) return true;
    const bool enabled = g_settings.CooldownOverrideIndicator;
    if (enabled && button.artFailed && now - button.artLast < 1000) return true;
    if (g_settings.CooldownIndicator || button.artApplied != enabled) Restore(button.indicator);
    button.artFailed = !Sprites::SetCooldownArt(frame, enabled);
    button.artLast = now; button.artApplied = enabled && !button.artFailed;
    return Current(epoch);
}
auto DisplaySettings(const WfeSettings& s) {
    return std::tie(s.CooldownDisplayTime, s.CooldownIndicator, s.CooldownMinutes, s.CooldownOverrideIndicator,
        s.CooldownRefreshMs, s.CooldownShadowColor, s.CooldownTextColor, s.CooldownTextSize, s.Cooldowns);
}
}
void Leaving() {
    if (g_leaving) return;
    ++g_epoch; g_ui = 0; g_clock = false;
    if (g_pulsing) { g_pendingLeave = true; return; }
    Hooks::ScopedFlag guard(g_leaving);
    for (auto& pair : g_buttons) Release(pair.second);
    Sprites::ClearCooldownArt();
    g_buttons.clear(); g_ui = 0; g_clock = false;
}
void Pulse() {
    if (g_reloadPending && g_reloadThread == GetCurrentThreadId() && !g_pulsing && !g_leaving) { g_reloadPending = false; Leaving(); }
    if (!g_initialized || g_pulsing || g_leaving) return;
    const auto ui = g_host.inGame() ? g_host.ui() : 0;
    if (ui != g_ui) { Leaving(); g_ui = ui; }
    if (!ui || !g_settings.Cooldowns) { if (!g_buttons.empty()) Leaving(); return; }
    const auto now = g_host.tick();
    if (g_clock && now - g_last < static_cast<DWORD>(g_settings.CooldownRefreshMs)) return;
    g_clock = true; g_last = now;
    Hooks::PulseLeaveGuard guard(g_pulsing, g_pendingLeave, Leaving); const auto epoch = g_epoch;
    const auto buttons = Collect(ui);
    for (auto it = g_buttons.begin(); it != g_buttons.end();) {
        if (!buttons.count(it->first)) { Release(it->second); if (!Current(epoch)) return; it = g_buttons.erase(it); } else ++it;
    }
    for (const auto address : buttons) {
        auto& button = g_buttons[address];
        const auto model = Game::Ptr(address, 0x19C);
        const auto remaining = model ? Remaining(Game::Ptr(address, 0x190)) : 0;
        if (!Current(epoch) || !Artwork(button, model, now, epoch)) return;
        if (!g_settings.CooldownIndicator) Suppress(address, button.indicator); else Restore(button.indicator);
        if (remaining <= 0 || !g_settings.CooldownDisplayTime) { Frames::Show(button.text, false); if (!Current(epoch)) return; continue; }
        const Frames::Style style{ static_cast<float>(g_settings.CooldownTextSize) * 0.01f,
            Game::ParseHex32(g_settings.CooldownTextColor), Game::ParseHex32(g_settings.CooldownShadowColor) };
        if (!Frames::EnsureAnchored(button.text, ui, style, 4, 5000, 4, address, 4, 0, 0, [&] { return Current(epoch); })) {
            if (!Current(epoch)) return; continue;
        }
        char buf[64]{}; Frames::SetText(button.text, Objects::FormatDurationText(buf, remaining, g_settings.CooldownMinutes));
        if (!Current(epoch)) return;
        Frames::Show(button.text, true);
        if (!Current(epoch)) return;
    }
}
bool CanReload() { return g_initialized && g_reloadThread == GetCurrentThreadId() && !g_pulsing && !g_leaving && !g_pendingLeave; }
void PublishSettings(WfeSettings& settings) noexcept {
    const bool changed = DisplaySettings(g_settings) != DisplaySettings(settings);
    using std::swap; swap(g_settings, settings); g_reloadPending = g_reloadPending || changed;
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_initialized, true, true,
        [](const GameImage& i) { return i.Code(0x2FBF0, {0x81,0xFA,0x61,0x67,0x61,0x2B,0x74,0x13}); },
        nullptr, image, "Source cooldowns initialization rejected")) return err;
    if (g_initialized) return nullptr;
    if (const auto error = Sprites::Initialize(image)) return error;
    g_image = image; Game::Bind(g_unitClass, image, 0x2FBF0); g_settings = settings; g_initialized = true; g_reloadThread = GetCurrentThreadId();
    Hooks::OnRollback([] { g_initialized = false; g_unitClass = nullptr; g_image = {}; });
    return nullptr;
}
}

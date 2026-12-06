#include "AssistSourcePatches.h"
#include "AssistSourceCommon.h"

namespace WfeSourcePatches {
namespace {
using namespace WfeSource;
constexpr DWORD kRenderer = 0xBC5420, kCountdown = 0x2D3950, kCanStart = 0x30E890, kTimerStart = 0x7C0480;
using Countdown = void(__thiscall*)(uintptr_t, uintptr_t);
using CanStart = int(__thiscall*)(uintptr_t);
using TimerStart = void(__thiscall*)(uintptr_t, float, uint32_t, uintptr_t, uint32_t);
Countdown g_countdown = nullptr; CanStart g_canStart = nullptr; TimerStart g_timerStart = nullptr;
GameImage g_image; WfeSettings g_settings; OwnedPatches g_patches;
bool g_installed = false;
uintptr_t g_renderer = 0, g_rendererVtable = 0;
uint32_t g_originalLimit = 0, g_writtenLimit = 0;

std::vector<OwnedPatches::Entry> BuildPatches(const WfeSettings& settings) {
    std::vector<OwnedPatches::Entry> result;
    if (settings.RemoveMapSizeLimit) {
        const std::vector<BYTE> nops(11, 0x90);
        for (const auto& s : std::array<std::tuple<DWORD, BYTE, BYTE>, 3>{{ {0x84F530,0x95,0}, {0x85F9B6,0x6E,1}, {0x872666,0x8A,1} }})
            result.push_back({ std::get<0>(s), {0x3D,0,0,0x80,0,0x0F,0x87,std::get<1>(s),std::get<2>(s),0,0}, nops });
    }
    if (settings.DelayReduction) {
        const auto getter = [](int ms) {
            const auto v = static_cast<uint32_t>(ms);
            return std::vector<BYTE>{ 0xB8, BYTE(v), BYTE(v >> 8), BYTE(v >> 16), BYTE(v >> 24), 0xC3 };
        };
        const auto lan = getter(settings.LanDelayMs);
        result.push_back({ 0x845EE0, {0xB8,100,0,0,0,0xC3}, lan });
        result.push_back({ 0x84AE20, {0xB8,100,0,0,0,0xC3}, lan });
        result.push_back({ 0x8476B0, {0xB8,250,0,0,0,0xC3}, getter(settings.BattleNetDelayMs) });
    }
    return result;
}
bool CountdownSignatures(const GameImage& image) {
    return Sig::CheckCodes(image, {
        { kCountdown, {0x56,0x8B,0xF1,0x6A,0,0x8B,0x8E,0xF8,1,0,0} },
        { kCanStart, {0x56,0x57,0x8B,0xF9,0xB9,0x0D,0,0,0} },
        { kTimerStart, {0x55,0x8B,0xEC,0x56,0x8B,0xF1,0x83,0x7E,0x14,0} } });
}
void __fastcall CountdownHook(uintptr_t panel, uintptr_t, uintptr_t context) {
    if (!g_countdown || !panel) return;
    g_countdown(panel, context);
    uint32_t session = 0; const auto timer = Memory::Add(panel, 0x1DC);
    if (g_settings.DelayReduction && Game::Read(panel, 0x168, session) &&
        g_canStart && g_timerStart && Game::Writable(timer, 0x1C) && g_canStart(session))
        g_timerStart(timer, static_cast<float>(g_settings.GameStartDelaySeconds) + 0.1f, 3, panel, 0);
}
bool InstallCountdown(uintptr_t target, CanStart canStart, TimerStart timerStart) {
    if (!target || !canStart || !timerStart) return false;
    g_canStart = canStart; g_timerStart = timerStart;
    if (Hooks::AttachTarget(g_countdown, target, CountdownHook)) return true;
    g_canStart = nullptr; g_timerStart = nullptr; return false;
}
bool InstallCountdownFrom(const GameImage& image) {
    return InstallCountdown(image.Address(kCountdown), Game::Addr<CanStart>(image, kCanStart), Game::Addr<TimerStart>(image, kTimerStart));
}
}
void ReleaseRenderer() {
    if (g_renderer && g_rendererVtable && Game::Ptr(g_renderer, 0) == g_rendererVtable && Game::U32(g_renderer, 0xB8) == g_writtenLimit)
        Memory::Write(Memory::Add(g_renderer, 0xB8), g_originalLimit);
    g_renderer = g_rendererVtable = 0; g_originalLimit = g_writtenLimit = 0;
}
void RefreshRenderer() {
    if (!g_settings.Graphics || g_settings.runtimeCoreFallback || !g_settings.RemoveBlpLimit) { ReleaseRenderer(); return; }
    const auto renderer = Game::Global(g_image, kRenderer);
    if (renderer != g_renderer) ReleaseRenderer();
    if (!renderer) return;
    const auto cap = Memory::Add(renderer, 0xB8); uint32_t current = 0;
    if (!Memory::FastRead(cap, current)) return;
    if (!g_renderer) {
        g_rendererVtable = Game::Ptr(renderer, 0);
        if (!g_rendererVtable) return;
        g_renderer = renderer; g_originalLimit = g_writtenLimit = current;
    } else if (current != g_writtenLimit) return;
    constexpr uint32_t limit = 8192;
    if (current == limit || Memory::Write(cap, limit)) g_writtenLimit = limit;
}
const char* PrepareReload(const WfeSettings& settings, PatchReload& candidate) {
    if (!g_installed) return "Source patches are not initialized";
    if (settings.DelayReduction && !g_countdown) {
        if (!CountdownSignatures(g_image)) return "Source countdown instructions changed";
        if (!InstallCountdownFrom(g_image)) return "Cannot prepare source countdown hook";
        Hooks::OnRollback([] { g_countdown = nullptr; g_canStart = nullptr; g_timerStart = nullptr; });
    }
    return candidate.Prepare(g_patches, g_image, OwnedPatches(BuildPatches(settings))) ? nullptr : "Source patch reload rejected changed instructions";
}
void PublishSettings(WfeSettings& settings) noexcept { using std::swap; swap(g_settings, settings); }
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_installed, true, true,
        [&](const GameImage& img) { return !settings.DelayReduction || CountdownSignatures(img); },
        &Initialize, image, "Source patches initialization rejected")) return err;
    if (g_installed) return nullptr;
    OwnedPatches patches(BuildPatches(settings));
    if (!patches.Install(image)) return "Source map-size/delay patch validation or installation failed";
    g_image = image; g_settings = settings;
    if (settings.DelayReduction && !InstallCountdownFrom(image)) { patches.Restore(image); return "Source countdown hook installation failed"; }
    g_patches = std::move(patches); g_installed = true;
    Hooks::OnRollback([] {
        ReleaseRenderer(); g_patches.Restore(g_image); g_installed = false;
        g_countdown = nullptr; g_canStart = nullptr; g_timerStart = nullptr; g_image = {};
    });
    RefreshRenderer();
    return nullptr;
}
}

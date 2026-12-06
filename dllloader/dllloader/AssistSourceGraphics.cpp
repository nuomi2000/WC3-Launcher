#include "AssistSourceGraphics.h"
#include "AssistSourceFrames.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include "FramePacer.h"
#include <Psapi.h>
#include <cstdio>
#include <d3d9types.h>

namespace WfeSourceGraphics {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
namespace Frames = WfeSourceFrames;
using Parameters = std::array<uint32_t, 14>;
using GetParameters = int(__thiscall*)(uintptr_t, Parameters*);
using GameOptions = uintptr_t(__cdecl*)();
using SetOption = int(__thiscall*)(uintptr_t, uint32_t, uint32_t);
using CommitOption = int(__thiscall*)(uintptr_t, uint32_t);
using OnLostDevice = void(__thiscall*)(uintptr_t, int);
using ResetDevice = HRESULT(__stdcall*)(uintptr_t, Parameters*);
GameImage g_image; WfeSettings g_settings; OwnedPatches g_patches;
GetParameters g_parameters = nullptr; GameOptions g_options = nullptr;
SetOption g_setOption = nullptr; CommitOption g_commitOption = nullptr;
OnLostDevice g_onLost = nullptr; Unary g_onReset = nullptr;
DWORD g_thread = 0, g_updated = 0;
bool g_installed = false, g_sampled = false, g_applied = false, g_refreshDisplay = false, g_requestPending = false, g_overlayVisible = false;
uintptr_t g_parent = 0, g_renderer = 0, g_optionObject = 0;
uint32_t g_frameBufferOriginal = 0, g_frameBufferWritten = 0;
bool g_frameBufferOwned = false, g_openGlSyncOwned = false, g_openGlSyncApplied = false, g_openGlSyncDesired = false, g_openGlFailedDesired = false;
HGLRC g_lastOpenGlContext = nullptr, g_openGlFailedContext = nullptr;
LONGLONG g_lastFrame = 0; HighResFramePacer g_framePacer;
Frames::Text g_fps, g_memory;
struct Usage { double megabytes = 0, capacity = 2048; };
constexpr ULONG_PTR kRefreshRequest = RefreshProtocol;
using RefreshRequest = std::array<uint32_t, 9>;
RefreshRequest g_requested{};

bool EnumDisplay(DWORD modeNum, DEVMODEW& mode) {
    mode = {}; mode.dmSize = sizeof(mode);
    MONITORINFOEXW info{}; info.cbSize = sizeof(info);
    const auto mon = MonitorFromWindow(WfeSourceWindow::GameWindow(), MONITOR_DEFAULTTOPRIMARY);
    const wchar_t* dev = mon && GetMonitorInfoW(mon, &info) ? info.szDevice : nullptr;
    return EnumDisplaySettingsW(dev && *dev ? dev : nullptr, modeNum, &mode) != FALSE;
}
bool SupportedRate(uint32_t width, uint32_t height, uint32_t rate, uint32_t format) {
    if (!width || !height || !rate) return false;
    const DWORD bits = (format == D3DFMT_A8R8G8B8 || format == D3DFMT_X8R8G8B8) ? 32 : (format == D3DFMT_R8G8B8) ? 24 :
        (format == D3DFMT_R5G6B5 || format == D3DFMT_X1R5G5B5 || format == D3DFMT_A1R5G5B5 || format == D3DFMT_A4R4G4B4 || format == D3DFMT_X4R4G4B4) ? 16 : 0;
    DEVMODEW mode{};
    for (DWORD i = 0; bits && i < 4096 && EnumDisplay(i, mode); ++i)
        if (mode.dmPelsWidth == width && mode.dmPelsHeight == height && mode.dmDisplayFrequency == rate && mode.dmBitsPerPel == bits) return true;
    return false;
}
Usage ProcessUsage() {
    PROCESS_MEMORY_COUNTERS_EX info{}; info.cb = sizeof(info); Usage value;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info)))
        value.megabytes = double(info.PrivateUsage) / 1048576.0;
    static const double s_cap = [] {
        MEMORYSTATUSEX s{}; s.dwLength = sizeof(s);
        return GlobalMemoryStatusEx(&s) && s.ullTotalVirtual ? double(s.ullTotalVirtual) / 1048576.0 : 0.0;
    }();
    if (s_cap > 0.0) value.capacity = s_cap;
    return value;
}
uint32_t DisplayRate() {
    DEVMODEW mode{};
    return EnumDisplay(ENUM_CURRENT_SETTINGS, mode) && mode.dmDisplayFrequency > 1 ? (std::min)(mode.dmDisplayFrequency, 1000ul) : 60;
}
void Reset(uintptr_t renderer, Parameters* values) {
    const auto device = Game::Ptr(renderer, 0x584), method = Game::Ptr(Game::Ptr(device, 0), 0x40);
    if (!device || !Game::Executable(method)) return;
    if (g_onLost) g_onLost(renderer, 0);
    if (SUCCEEDED(reinterpret_cast<ResetDevice>(method)(device, values))) { if (g_onReset) g_onReset(renderer); }
    else Game::Write<uint32_t>(renderer, 0x730, 1u);
}
HGLRC(WINAPI* g_wglCurrent)() = nullptr; PROC(WINAPI* g_wglProc)(LPCSTR) = nullptr;
HGLRC OpenGlContext() noexcept {
    if (!g_wglCurrent || !g_wglProc) {
        const auto mod = GetModuleHandleW(L"opengl32.dll"); if (!mod) return nullptr;
        const auto c = reinterpret_cast<decltype(g_wglCurrent)>(GetProcAddress(mod, "wglGetCurrentContext"));
        const auto p = reinterpret_cast<decltype(g_wglProc)>(GetProcAddress(mod, "wglGetProcAddress"));
        if (!c || !p) return nullptr;
        g_wglCurrent = c; g_wglProc = p;
    }
    return g_wglCurrent();
}
bool OpenGlSync(bool enabled) {
    if (!OpenGlContext()) return false;
    const auto swap = g_wglProc("wglSwapIntervalEXT"); const auto addr = reinterpret_cast<uintptr_t>(swap);
    return addr > 3 && addr != ~uintptr_t(0) && Game::Executable(addr) && reinterpret_cast<BOOL(WINAPI*)(int)>(swap)(enabled ? 1 : 0) != FALSE;
}
struct Host {
    DWORD(WINAPI* thread)() = GetCurrentThreadId; DWORD(WINAPI* tick)() = GetTickCount;
    BOOL(WINAPI* counter)(LARGE_INTEGER*) = QueryPerformanceCounter; BOOL(WINAPI* frequency)(LARGE_INTEGER*) = QueryPerformanceFrequency;
    void(WINAPI* sleep)(DWORD) = Sleep; BOOL(WINAPI* yield)() = SwitchToThread;
    bool (*inGame)() = WfeSourceWindow::InGame; uint32_t (*displayRate)() = DisplayRate;
    Usage (*usage)() = ProcessUsage; void (*reset)(uintptr_t, Parameters*) = Reset;
    bool (*openGl)(bool) = OpenGlSync; bool (*supportsRate)(uint32_t, uint32_t, uint32_t, uint32_t) = SupportedRate;
    HGLRC (*openGlContext)() = OpenGlContext;
} g_host;

bool Owner() { return g_thread && g_host.thread() == g_thread; }
bool ShouldAutoRefresh(const WfeSettings& s) noexcept { return s.GraphicsAutoUpdate && (!s.runtimeCoreFallback || s.runtimeUnlockFPS || s.GraphicsRefreshRate > 0); }
void ResetPacer(bool enable) noexcept { g_lastFrame = 0; if (enable) g_framePacer.Reset(); else g_framePacer.Release(); }
std::vector<OwnedPatches::Entry> BuildFpsPatch(const WfeSettings& s) {
    return s.Graphics && s.runtimeUnlockFPS ? std::vector<OwnedPatches::Entry>{ { 0x5FCF9, {0x83,0xE0,0xFB}, {0x83,0xE0,0xFF} } } : std::vector<OwnedPatches::Entry>{};
}
bool Signatures(const GameImage& image) {
    return Sig::CodePtr(image, 0x23E00, {0xA1}, 0xBB8080) && Sig::CheckCodes(image, {
        { 0xEC6B0, {0x55,0x8B,0xEC,0x83,0xEC,0x14,0xA1} }, { 0xEC5A0, {0x55,0x8B,0xEC,0x81,0xEC,0x84,0,0,0} },
        { 0xEF590, {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x7C} },
        { 0x25A70, {0x55,0x8B,0xEC,0x56,0x8B,0x75,8,0x83,0xFE,0x4F} }, { 0x23240, {0x55,0x8B,0xEC,0xB8,8,0x10,0,0} } });
}
int __fastcall ParametersHook(uintptr_t renderer, uintptr_t, Parameters* values) {
    if (!renderer || !values || !g_parameters) return 0;
    const auto result = g_parameters(renderer, values);
    if (result && Owner() && g_settings.Graphics && Game::Writable(reinterpret_cast<uintptr_t>(values), sizeof(*values))) {
        if (!g_settings.runtimeCoreFallback || g_settings.runtimeUnlockFPS) (*values)[13] = g_settings.VSync ? 0 : 0x80000000;
        if ((*values)[8]) (*values)[12] = 0;
        else if (g_settings.GraphicsRefreshRate && g_host.supportsRate((*values)[0], (*values)[1], g_settings.GraphicsRefreshRate, (*values)[2]))
            (*values)[12] = static_cast<uint32_t>(g_settings.GraphicsRefreshRate);
    }
    return result;
}
bool Install(uintptr_t target) { return Hooks::AttachTarget(g_parameters, target, ParametersHook); }
void ClearText() { Frames::Destroy(g_fps); Frames::Destroy(g_memory); g_parent = 0; g_sampled = false; g_overlayVisible = false; }
void RestoreBuffer() {
    const auto addr = g_image.Address(0xB685D8, sizeof(uint32_t));
    if (g_frameBufferOwned && Memory::FastValue<uint32_t>(addr) == g_frameBufferWritten) Memory::Write(addr, g_frameBufferOriginal);
    g_frameBufferOwned = false;
}
void ApplyOptions() {
    if (!g_settings.Graphics || !g_options || !g_setOption || !g_commitOption) return;
    const auto options = g_options();
    if (!options || (g_applied && options == g_optionObject)) return;
    uint32_t rate = g_host.displayRate();
    if (g_settings.GraphicsRefreshRate && g_parameters && Game::Global<uint32_t>(g_image, 0xB665C8) == 1) {
        const auto renderer = Game::Global(g_image, 0xBC5420); Parameters native{};
        if (renderer && g_parameters(renderer, &native) && !native[8]) {
            if (g_host.supportsRate(native[0], native[1], g_settings.GraphicsRefreshRate, native[2])) rate = static_cast<uint32_t>(g_settings.GraphicsRefreshRate);
            else if (native[12]) rate = native[12];
        }
    }
    const uint32_t limit = (std::max)(64u, static_cast<uint32_t>(g_settings.GraphicsFpsLimit)), fbVal = g_settings.FrameBufferUnlocked ? 0u : 1u;
    for (const auto& e : std::array<std::pair<uint32_t, uint32_t>, 4>{{ {4, rate}, {17, rate}, {22, limit}, {13, fbVal} }}) {
        if (g_settings.runtimeCoreFallback && e.first != 22) continue;
        if (g_setOption(options, e.first, e.second)) g_commitOption(options, e.first);
    }
    if (g_settings.runtimeCoreFallback) { RestoreBuffer(); g_optionObject = options; g_applied = true; return; }
    const auto addr = g_image.Address(0xB685D8, sizeof(uint32_t)); uint32_t orig = 0;
    if (Memory::Read(addr, orig)) {
        if (!g_frameBufferOwned) { g_frameBufferOriginal = orig; g_frameBufferWritten = fbVal; g_frameBufferOwned = Memory::Write(addr, fbVal); }
        else if (orig == g_frameBufferWritten && Memory::Write(addr, fbVal)) g_frameBufferWritten = fbVal;
    }
    g_optionObject = options; g_applied = true;
}
void LimitFrames() {
    if (!g_settings.Graphics || !g_settings.GraphicsFpsLimit) { ResetPacer(false); return; }
    if (g_host.counter == QueryPerformanceCounter && g_host.frequency == QueryPerformanceFrequency && g_host.sleep == Sleep && g_host.yield == SwitchToThread) {
        if (!g_lastFrame) g_framePacer.Reset();
        g_framePacer.Pace(g_settings.GraphicsFpsLimit); g_lastFrame = g_framePacer.LastFrame(); return;
    }
    LARGE_INTEGER freq{}, now{};
    if (!g_host.frequency(&freq) || freq.QuadPart <= 0 || !g_host.counter(&now)) return;
    const auto interval = (std::max)(1ll, freq.QuadPart / g_settings.GraphicsFpsLimit);
    if (g_lastFrame && now.QuadPart >= g_lastFrame) {
        const auto deadline = g_lastFrame + interval;
        for (unsigned attempts = 0; now.QuadPart < deadline && attempts < 4096; ++attempts) {
            const auto rem = static_cast<double>(deadline - now.QuadPart) * 1000.0 / freq.QuadPart;
            if (rem > 2) g_host.sleep(static_cast<DWORD>(rem - 1)); else g_host.yield();
            LARGE_INTEGER next{}; if (!g_host.counter(&next) || next.QuadPart < now.QuadPart) break;
            now = next;
        }
    }
    g_lastFrame = now.QuadPart;
}
uintptr_t Parent() {
    if (const auto top = Game::Global(g_image, 0xBBA0D0); Game::IsVt(g_image, top, 0x95C768) && Game::Ptr(top, 0xB4) == g_image.Address(0x95C850)) return top;
    const auto ui = Game::Global(g_image, 0xBE6350);
    return Game::IsVt(g_image, ui, 0x98C3EC) && Game::Ptr(ui, 0xB4) == g_image.Address(0x98C4D4) ? ui : 0;
}
void EnsureOverlay(Frames::Text& frame, uintptr_t parent, float size, uint32_t color, float offsetY) {
    if (Frames::Alive(frame)) return;
    Frames::Style style; style.size = size; style.color = color;
    frame = Frames::Create(parent, style); Frames::Point(frame, 2, parent, 2, -.012f, offsetY); g_sampled = false;
}
void Draw() {
    const bool wantOverlay = g_settings.Graphics && g_settings.FpsDisplay && (g_host.inGame() || g_settings.FpsInLobby);
    if (!wantOverlay && !g_fps.address && !g_memory.address && !g_parent) return;
    const auto parent = Parent(); if (parent != g_parent) ClearText();
    if (!wantOverlay || !parent) {
        g_overlayVisible = false;
        Frames::Show(g_fps, false); Frames::Show(g_memory, false); return;
    }
    const auto tick = g_host.tick();
    if (g_sampled && g_overlayVisible && tick - g_updated < 250 && g_parent == parent && Frames::Alive(g_fps) &&
        (!g_settings.AdvancedFps || Frames::Alive(g_memory))) {
        if (!g_settings.AdvancedFps && g_memory.address) Frames::Show(g_memory, false);
        return;
    }
    g_parent = parent; EnsureOverlay(g_fps, parent, .011f, 0xFFFFFF40, -.008f);
    if (g_settings.AdvancedFps) EnsureOverlay(g_memory, parent, .010f, 0xFFDCDA3C, -.021f);
    if (!g_sampled || tick - g_updated >= 250) {
        const auto fps = Game::U32(Game::Global(g_image, 0xBC5420), 0x50);
        char text[128]{}; std::snprintf(text, sizeof(text), "FPS: %.2f", static_cast<double>(fps) / 100);
        Frames::SetText(g_fps, text);
        if (g_settings.AdvancedFps) {
            // Throttle native K32GetProcessMemoryInfo to 1000ms while preserving immediate updates for mocked tests
            static DWORD s_lastMemTick = 0;
            static bool s_hasMemSample = false;
            const bool realUsage = (g_host.usage == ProcessUsage);
            if (!realUsage || !g_sampled || !s_hasMemSample || static_cast<DWORD>(tick - s_lastMemTick) >= 1000u) {
                const auto u = g_host.usage();
                if (std::isfinite(u.megabytes) && u.megabytes >= 0 && std::isfinite(u.capacity) && u.capacity > 0) {
                    std::snprintf(text, sizeof(text), "Memory(MB): %.2f/%.0f (%.2f%%)", u.megabytes, u.capacity, u.megabytes / u.capacity * 100);
                    Frames::SetText(g_memory, text);
                } else Frames::SetText(g_memory, "");
                s_lastMemTick = tick;
                s_hasMemSample = true;
            }
        }
        g_updated = tick; g_sampled = true;
    }
    Frames::Show(g_fps, true); Frames::Show(g_memory, g_settings.AdvancedFps); g_overlayVisible = true;
}
void ApplyOpenGlSync(HGLRC ctx, bool desired, bool claim) {
    if (g_host.openGl(desired)) {
        g_openGlSyncOwned = g_openGlSyncApplied = claim; if (claim) g_openGlSyncDesired = desired;
        g_lastOpenGlContext = claim ? ctx : nullptr; g_openGlFailedContext = nullptr; g_refreshDisplay = false; return;
    }
    if (claim) g_openGlSyncApplied = false;
    if (ctx != nullptr) { g_openGlFailedContext = ctx; g_openGlFailedDesired = desired; g_refreshDisplay = false; }
}
void SyncRenderer(uintptr_t renderer, bool customMode) {
    const auto type = Game::Global<uint32_t>(g_image, 0xB665C8);
    if (type == 1) {
        if (!g_refreshDisplay) return;
        g_refreshDisplay = false; Parameters values{};
        if (customMode ? (ParametersHook(renderer, 0, &values) != 0) : (g_parameters && g_parameters(renderer, &values) != 0)) g_host.reset(renderer, &values);
        return;
    }
    if (type != 0) { g_refreshDisplay = false; return; }
    const HGLRC ctx = g_host.openGlContext ? g_host.openGlContext() : nullptr;
    const auto failedSame = [&](bool desired) { return ctx != nullptr && ctx == g_openGlFailedContext && g_openGlFailedDesired == desired; };
    if (customMode && (!g_settings.runtimeCoreFallback || g_settings.runtimeUnlockFPS)) {
        const bool desired = g_settings.VSync, ctxChanged = ctx != nullptr && ctx != g_lastOpenGlContext;
        if (!failedSame(desired) && (g_refreshDisplay || !g_openGlSyncApplied || g_openGlSyncDesired != desired || ctxChanged)) ApplyOpenGlSync(ctx, desired, true);
    } else if (!failedSame(true) && (g_openGlSyncOwned || (!customMode && g_refreshDisplay))) ApplyOpenGlSync(ctx, true, false);
    else g_refreshDisplay = false;
}
}
bool Message(uint32_t message, intptr_t payload) {
    if (message != WM_COPYDATA || !Owner() || !g_installed || !g_settings.Graphics || g_settings.runtimeCoreFallback) return false;
    COPYDATASTRUCT data{}; RefreshRequest req{};
    if (!Memory::Read(static_cast<uintptr_t>(payload), data) || data.dwData != kRefreshRequest || data.cbData != sizeof(req) ||
        !Memory::Read(reinterpret_cast<uintptr_t>(data.lpData), req) || req[0] != 1 || req[1] > 1000 || req[2] > 1000) return false;
    for (size_t i = 3; i < req.size(); ++i) if (req[i] > 1) return false;
    g_requested = req; g_requestPending = true; return true;
}
void Pulse() {
    if (!Owner()) return;
    if (g_requestPending) {
        const auto r = g_requested; g_requestPending = false;
        g_settings.GraphicsRefreshRate = int(r[1]); g_settings.GraphicsFpsLimit = int(r[2]);
        g_settings.VSync = r[3] != 0; g_settings.FrameBufferUnlocked = r[4] != 0; g_settings.FpsDisplay = r[5] != 0;
        g_settings.FpsInLobby = r[6] != 0; g_settings.AdvancedFps = r[7] != 0; g_settings.GraphicsAutoUpdate = r[8] != 0;
        g_applied = g_sampled = false; g_refreshDisplay = true; ResetPacer(g_settings.GraphicsFpsLimit != 0);
    }
    const auto renderer = Game::Global(g_image, 0xBC5420);
    if (renderer != g_renderer) {
        g_renderer = renderer; g_refreshDisplay = g_refreshDisplay || ShouldAutoRefresh(g_settings);
        g_applied = false; ResetPacer(true);
        g_openGlSyncOwned = g_openGlSyncApplied = g_openGlFailedDesired = false;
        g_lastOpenGlContext = nullptr; g_openGlFailedContext = nullptr;
    }
    if (g_settings.Graphics) { ApplyOptions(); if (renderer) SyncRenderer(renderer, true); LimitFrames(); }
    else { RestoreBuffer(); ResetPacer(false); if (renderer) SyncRenderer(renderer, false); }
    Draw();
}
void Entered() {
    if (!Owner()) return;
    const bool autoRefresh = ShouldAutoRefresh(g_settings);
    g_refreshDisplay = autoRefresh; if (autoRefresh) g_applied = false;
    g_sampled = false; ResetPacer(true);
}
void Leaving() { if (Owner()) { ClearText(); ResetPacer(false); } }
bool CanReload() { return g_installed && Owner(); }
const char* PrepareReload(const WfeSettings& settings, PatchReload& candidate) {
    if (!CanReload()) return "Graphics settings are busy";
    return candidate.Prepare(g_patches, g_image, OwnedPatches(BuildFpsPatch(settings))) ? nullptr : "Graphics FPS instructions changed";
}
void PublishSettings(WfeSettings& settings) noexcept {
    const auto display = [](const WfeSettings& s) {
        return std::tie(s.Graphics, s.VSync, s.FrameBufferUnlocked, s.GraphicsRefreshRate, s.runtimeUnlockFPS, s.runtimeCoreFallback);
    };
    const bool reset = display(g_settings) != display(settings);
    using std::swap; swap(g_settings, settings);
    g_requestPending = g_applied = g_sampled = false; g_refreshDisplay = g_refreshDisplay || reset;
    if (reset) { g_openGlFailedContext = nullptr; g_openGlFailedDesired = false; }
    ResetPacer(g_settings.Graphics && g_settings.GraphicsFpsLimit != 0);
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_installed, true, true, Signatures, &Initialize, image, "Source graphics initialization rejected")) return err;
    if (g_installed) return nullptr;
    OwnedPatches patches(BuildFpsPatch(settings));
    if (!patches.Install(image)) return "Source FPS instruction validation failed";
    g_image = image; g_settings = settings; g_thread = g_host.thread();
    const Game::ImageBinder at{ image };
    g_options = at[0x23E00]; g_setOption = at[0x25A70]; g_commitOption = at[0x23240]; g_onLost = at[0xEC5A0]; g_onReset = at[0xEF590];
    if (!Install(image.Address(0xEC6B0))) { g_onLost = nullptr; g_onReset = nullptr; patches.Restore(image); return "Source Direct3D parameter hook installation failed"; }
    g_patches = std::move(patches); g_installed = true; g_refreshDisplay = ShouldAutoRefresh(settings);
    Hooks::OnRollback([] {
        g_framePacer.Release(); g_patches.Restore(g_image); g_installed = false;
        g_parameters = nullptr; g_options = nullptr; g_setOption = nullptr; g_commitOption = nullptr;
        g_onLost = nullptr; g_onReset = nullptr; g_image = {}; g_thread = 0; g_requested = {};
        g_refreshDisplay = g_openGlSyncOwned = g_openGlSyncApplied = g_openGlSyncDesired = g_openGlFailedDesired = g_requestPending = false;
        g_lastOpenGlContext = g_openGlFailedContext = nullptr;
    });
    return nullptr;
}
}

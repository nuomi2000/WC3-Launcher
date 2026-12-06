#include "AssistSourceCamera.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include <optional>

namespace WfeSourceCamera {
namespace {
using namespace WfeSource;
using Reset = void(__thiscall*)(uintptr_t, float, int);
using Set = void(__thiscall*)(uintptr_t, unsigned, float, float, int);
GameImage g_image; WfeSettings g_settings; Reset g_reset = nullptr; Set g_set = nullptr;
std::array<PVOID, 14> g_natives{};
bool g_initialized = false, g_installed = false, g_active = false, g_override = false, g_applying = false, g_dispatching = false;
bool g_nativeInstalled = false, g_inMap = false, g_refreshPending = false;
std::atomic<DWORD> g_reloadOwner{ 0 };
DWORD g_thread = 0; uint64_t g_epoch = 0, g_hookSerial = 0;
uintptr_t g_ui = 0, g_camera = 0, g_cameraVtable = 0;
std::array<unsigned char, 256> g_claimed{};
std::array<float, 4> g_values{ 1650, 0, 304, 90 };
const char* NativeRequirements(const GameImage&, const WfeSettings&);
struct Host {
    bool (*ready)() = WfeSourceWindow::CanInteract;
    uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    HWND (*window)() = WfeSourceWindow::GameWindow;
    decltype(&GetAsyncKeyState) key = GetAsyncKeyState;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
    const char* (*validate)(const GameImage&, const WfeSettings&) = NativeRequirements;
} g_host;
struct Fog { uintptr_t node = 0, vtable = 0; float original = 0, written = 0; BYTE originalBit = 0; bool owned = false, blocked = false; } g_fog;

bool Owner() { return g_reloadOwner.load(std::memory_order_acquire) == GetCurrentThreadId() && g_initialized && g_host.thread() == g_thread; }
bool Current() {
    return g_active && g_ui && g_host.ui() == g_ui && g_camera && Game::Ptr(g_ui, 0x254) == g_camera &&
        g_cameraVtable && Game::Ptr(g_camera, 0) == g_cameraVtable && Game::ProbeU32(g_camera, 0x4D8);
}
uintptr_t FogNode() {
    if (!g_inMap || !g_ui || g_host.ui() != g_ui) return 0;
    const auto node = Game::Ptr(Game::Ptr(g_ui, 0x3BC), 0x334);
    return node && Game::ProbeU32(node, 0xBC) ? node : 0;
}
bool FogCurrent() { return g_fog.node && FogNode() == g_fog.node && Game::Ptr(g_fog.node, 0) == g_fog.vtable; }
void RestoreFog() {
    if (g_fog.owned && FogCurrent() && Game::F32(g_fog.node, 0xBC) == g_fog.written && Game::Write(g_fog.node, 0xBC, g_fog.original))
        Game::Write(g_fog.node, 0xAD, static_cast<BYTE>((Game::U8(g_fog.node, 0xAD) & ~8u) | g_fog.originalBit));
    g_fog = {};
}
void ApplyFog() {
    const auto node = FogNode(); if (!node) return;
    const auto vtable = Game::Ptr(node, 0);
    if (g_fog.node != node || g_fog.vtable != vtable) g_fog = { node, vtable };
    const auto current = Game::F32(node, 0xBC);
    if (!std::isfinite(current) || g_fog.blocked) return;
    if (g_fog.owned && current != g_fog.written) { g_fog.owned = false; g_fog.blocked = true; return; }
    const auto wanted = static_cast<float>(g_settings.CameraFogZ); if (current == wanted) return;
    const auto original = g_fog.owned ? g_fog.original : current;
    const auto flags = Game::U8(node, 0xAD), origBit = g_fog.owned ? g_fog.originalBit : static_cast<BYTE>(flags & 8u);
    if (Game::Write(node, 0xBC, wanted) && Game::Write(node, 0xAD, static_cast<BYTE>(flags | 8u)))
        g_fog = { node, vtable, original, wanted, origBit, true, false };
}
void Apply(bool reset, bool full = true) {
    if (!Owner() || !Current() || g_applying || !g_set || (full && !g_reset)) return;
    Hooks::ScopedFlag guard(g_applying);
    const auto epoch = g_epoch; const auto camera = g_camera;
    const auto valid = [&] { return g_epoch == epoch && Current() && g_camera == camera; };
    if (full) {
        if (reset) { g_reset(camera, 0, 0); if (!valid()) return; }
        const std::array<unsigned, 5> fields{ 5, 0, 2, 1, 6 };
        const std::array<float, 5> values{ g_values[3], g_values[0], g_values[2], static_cast<float>(g_settings.CameraFarZ), g_values[1] };
        for (size_t i = 0; i < fields.size(); ++i) { g_set(camera, fields[i], values[i], 0, fields[i] != 1); if (!valid()) return; }
    } else { g_set(camera, 1, static_cast<float>(g_settings.CameraFarZ), 0, 0); if (!valid()) return; }
    ApplyFog();
}
void __fastcall ResetHook(uintptr_t camera, uintptr_t, float duration, int flag) {
    if (!g_reset) return;
    const auto epoch = g_epoch; const bool own = Owner() && Current() && camera == g_camera;
    g_reset(camera, duration, flag);
    if (own && g_epoch == epoch && Current() && camera == g_camera && (g_settings.CameraModifiable || g_override)) Apply(false);
}
bool Block() { return Owner() && g_override && !g_applying && Current(); }
template <size_t Index, typename... Args> void __cdecl NativeHook(Args... args) {
    if (!Block() && g_natives[Index]) reinterpret_cast<void(__cdecl*)(Args...)>(g_natives[Index])(args...);
}
template <size_t I, typename... A> PVOID HookFn() noexcept { return reinterpret_cast<PVOID>(NativeHook<I, A...>); }
using U = uint32_t;
const std::array<PVOID, 14> kHooks{
    HookFn<0,U,U>(), HookFn<1,U,U>(), HookFn<2,U,U>(), HookFn<3,U,U,U>(), HookFn<4,U,U,U>(),
    HookFn<5,U,U,U,U>(), HookFn<6,U,U,U>(), HookFn<7,U,U,U>(), HookFn<8,U,U,U>(), HookFn<9,U,U>(),
    HookFn<10,U,U,U>(), HookFn<11,U,U,U>(), HookFn<12,U>(), HookFn<13,U,U,U,U>() };
constexpr std::array<DWORD, 14> kNativeRvas{
    0x1F4200,0x1F4250,0x1F1950,0x1F19A0,0x1F1A60,0x1F1A00,0x1F4170,
    0x1DA6C0,0x1DAD30,0x1DADC0,0x1DAD60,0x1DAD90,0x1F3110,0x1F42F0 };
bool CameraSignatures(const GameImage& image, bool natives, bool owned) {
    if (!Sig::Code(image, 0x345760, {0x55,0x8B,0xEC,0xF3,0x0F,0x10,0x45,0x10}) ||
        !Sig::Entry(image, 0x341350, {0x55,0x8B,0xEC,0x83,0xEC,0x6C}, owned && g_installed, g_reset, ResetHook, 6)) return false;
    for (size_t i = 0; natives && i < kNativeRvas.size(); ++i) {
        const bool inst = owned && g_nativeInstalled;
        const bool ok = (i >= 8 && i <= 11) ? Sig::Entry(image, kNativeRvas[i], {0x55,0x8B,0xEC,0x8B,0x4D,0x08}, inst, g_natives[i], kHooks[i], 6) :
            i == 13 ? Sig::Entry(image, kNativeRvas[i], {0x55,0x8B,0xEC,0x33,0xD2,0x56,0x8D,0x4A,1}, inst, g_natives[i], kHooks[i], 5) :
            Sig::Entry(image, kNativeRvas[i], {0x55,0x8B,0xEC,0x33,0xD2,0x8D,0x4A,1}, inst, g_natives[i], kHooks[i], 5);
        if (!ok) return false;
    }
    return true;
}
bool Signatures(const GameImage& image, bool natives = true) { return CameraSignatures(image, natives, false); }
bool NeedsCamera(const WfeSettings& s) { return s.CameraModifiable || !s.CameraOverrideKey.empty() || !s.CameraRestoreKey.empty(); }
const char* NativeRequirements(const GameImage& image, const WfeSettings& s) {
    const bool ok = (!NeedsCamera(s) && !g_installed && !g_nativeInstalled) ||
        CameraSignatures(image, !s.CameraOverrideKey.empty() || g_nativeInstalled, true);
    return ok ? nullptr : "Unsupported source camera reload bindings";
}
struct PendingHooks {
    uint64_t token = 0; Reset reset = nullptr; Set set = nullptr; std::array<PVOID, 14> natives{};
    bool installed = false, nativeInstalled = false, addReset = false, addNatives = false, committed = false, abandoned = false;
    Reset liveReset = nullptr; Set liveSet = nullptr; std::array<PVOID, 14> liveNatives{};
} g_pendingHooks;
void RollbackPending() noexcept {
    if (!g_pendingHooks.token) return;
    g_reset = g_pendingHooks.reset; g_set = g_pendingHooks.set; g_natives = g_pendingHooks.natives;
    g_installed = g_pendingHooks.installed; g_nativeInstalled = g_pendingHooks.nativeInstalled; g_pendingHooks = {}; ++g_hookSerial;
}
void CommitPending() noexcept {
    if (!g_pendingHooks.token) return;
    g_installed = g_pendingHooks.installed || g_pendingHooks.addReset; g_nativeInstalled = g_pendingHooks.nativeInstalled || g_pendingHooks.addNatives;
    g_pendingHooks.liveReset = g_reset; g_pendingHooks.liveSet = g_set; g_pendingHooks.liveNatives = g_natives; g_pendingHooks.committed = true;
}
bool ApplyCameraDetours(bool attach, bool withReset, bool withNatives) {
    auto op = attach ? DetourAttach : DetourDetach;
    bool ok = DetourUpdateThread(GetCurrentThread()) == NO_ERROR;
    if (ok && withReset) ok = op(reinterpret_cast<PVOID*>(&g_reset), reinterpret_cast<PVOID>(ResetHook)) == NO_ERROR;
    for (size_t i = 0; ok && withNatives && i < kHooks.size(); ++i) ok = op(&g_natives[i], kHooks[i]) == NO_ERROR;
    return ok;
}
bool CancelPending() {
    if (!g_pendingHooks.token) return true;
    if (!g_pendingHooks.committed) { if (!Hooks::state.active) return false; Hooks::state.failed = true; return true; }
    if (Hooks::state.active) return false;
    if (g_pendingHooks.addReset || g_pendingHooks.addNatives) {
        if (!CameraSignatures(g_image, g_pendingHooks.addNatives, true) || DetourTransactionBegin() != NO_ERROR) return false;
        if (!ApplyCameraDetours(false, g_pendingHooks.addReset, g_pendingHooks.addNatives)) { DetourTransactionAbort(); return false; }
        StormBreaker::DetourThreadScope threads;
        if (threads.Commit() != NO_ERROR) return false;
    }
    RollbackPending(); return true;
}
void Clear() {
    g_reloadOwner.store(0, std::memory_order_release); g_image = {}; g_reset = nullptr; g_set = nullptr; g_natives.fill(nullptr);
    g_initialized = g_installed = g_nativeInstalled = g_active = g_inMap = g_refreshPending = g_override = false;
    g_ui = g_camera = g_cameraVtable = 0; g_fog = {}; g_claimed.fill(0); g_thread = 0; g_pendingHooks = {}; ++g_hookSerial; ++g_epoch;
}
bool AttachCameraHooks(bool attachReset, bool attachNatives) {
    if (Hooks::Begin() != NO_ERROR) return false;
    if (ApplyCameraDetours(true, attachReset, attachNatives) && Hooks::Commit() == NO_ERROR) return true;
    Hooks::Abort(); return false;
}
bool Install(bool natives = true) { return AttachCameraHooks(true, natives); }
void Values() {
    g_values = { static_cast<float>(std::clamp(g_settings.CameraDefaultDistance, g_settings.CameraDistanceMin, g_settings.CameraDistanceMax)),
        static_cast<float>(std::clamp(g_settings.CameraDefaultHeight, g_settings.CameraHeightMin, g_settings.CameraHeightMax)),
        static_cast<float>(g_settings.CameraDefaultIncline), static_cast<float>(g_settings.CameraDefaultRotation) };
}
void Capture() {
    const auto ui = g_host.ui(), camera = Game::Ptr(ui, 0x254);
    if (g_ui == ui && g_camera == camera && Current()) return;
    RestoreFog(); g_ui = ui; g_camera = camera; g_cameraVtable = Game::Ptr(camera, 0); g_override = false; g_claimed.fill(0); ++g_epoch; Values();
    if (g_settings.CameraModifiable) Apply(true);
}
unsigned Modifiers() { return Input::Modifiers(g_host.key); }
bool Held(const std::string& text) {
    const auto key = WfeCommandKeys::Parse(text);
    return key && key.code <= 255 && (g_host.key(key.code) & 0x8000) && Modifiers() == (key.modifiers | Input::ModifierBit(key.code));
}
bool Action(unsigned code, bool inspect = false) {
    const auto keys = g_settings.CameraKeys();
    for (size_t i = 0; i < 2; ++i) {
        const auto key = WfeCommandKeys::Parse(*keys[i]); if (!key || key.code != code || key.modifiers != Modifiers()) continue;
        if (inspect) return true;
        if (i == 0) { g_override = !g_override; if (g_override) Apply(true); else if (!g_settings.CameraModifiable) RestoreFog(); }
        else { g_override = false; Values(); RestoreFog(); if (g_settings.CameraModifiable) Apply(true); else g_reset(g_camera, 0, 0); }
        return true;
    }
    return false;
}
bool Step(unsigned code, bool inspect = false) {
    if (!g_settings.CameraModifiable) return false;
    const bool positive = code == VK_ADD || code == VK_OEM_PLUS || code == WfeCommandKeys::WheelUp;
    if (!positive && code != VK_SUBTRACT && code != VK_OEM_MINUS && code != WfeCommandKeys::WheelDown) return false;
    const size_t field = Held(g_settings.CameraDistanceKey) ? 0 : Held(g_settings.CameraHeightKey) ? 1 : Held(g_settings.CameraRotationKey) ? 3 :
        ((g_settings.CameraInclineKey.empty() && (!Modifiers() || (code == VK_OEM_PLUS && Modifiers() == 4))) || Held(g_settings.CameraInclineKey)) ? 2 : 4;
    if (field == 4) return false;
    if (inspect) return true;
    const std::array<double, 4> steps{ g_settings.CameraDistanceStep, g_settings.CameraHeightStep, g_settings.CameraInclineStep, g_settings.CameraRotationStep };
    double next = g_values[field] + (positive ? steps[field] : -steps[field]);
    if (field == 0) next = std::clamp(next, g_settings.CameraDistanceMin, g_settings.CameraDistanceMax);
    else if (field == 1) next = std::clamp(next, g_settings.CameraHeightMin, g_settings.CameraHeightMax);
    else { next = std::fmod(next, 360.0); if (next < 0) next += 360.0; }
    g_values[field] = static_cast<float>(next); Apply(true); return true;
}
void ResetSession(bool inMap) {
    if (!inMap) RestoreFog();
    g_inMap = inMap; g_refreshPending = false; g_active = inMap && NeedsCamera(g_settings);
    g_ui = g_camera = g_cameraVtable = 0; ++g_epoch; g_claimed.fill(0); g_override = false; Values();
    if (g_active) Capture();
}
bool HandleMessage(HWND window, UINT message, WPARAM key, LPARAM flags, bool inspect) {
    if (!Owner() || g_dispatching || g_applying || window != g_host.window()) return false;
    if (Input::IsFocusLoss(message, key)) { if (!inspect) g_claimed.fill(0); return false; }
    Input::Event input; if (!Input::DecodeMessage(message, key, flags, input)) return false;
    if (input.up) { const auto owned = g_claimed[input.code]; if (!inspect) g_claimed[input.code] = 0; return owned != 0; }
    if (input.code < 256 && g_claimed[input.code] == 1) return true;
    if (!g_active || !Current() || !g_host.ready() || Input::WinKeyDown(g_host.key)) return input.code < 256 && g_claimed[input.code] != 0;
    const auto epoch = g_epoch; Hooks::ScopedFlag guard(g_dispatching);
    const unsigned char claim = !input.repeat && Action(input.code, inspect) ? 1 : Step(input.code, inspect) ? 2 : 0;
    if (!inspect && claim && input.code < 256 && Current() && g_epoch == epoch) g_claimed[input.code] = claim;
    return claim != 0;
}
}
void Entered() { if (Owner()) ResetSession(true); }
void Leaving() { if (Owner()) ResetSession(false); }
void Pulse() {
    if (!Owner() || g_applying || g_dispatching || (!g_active && !g_refreshPending)) return;
    const bool refresh = g_refreshPending; g_refreshPending = false; const auto epoch = g_epoch;
    if (g_active) Capture();
    if (refresh && g_epoch == epoch) {
        if (g_active && (g_settings.CameraModifiable || g_override)) Apply(false, false);
        else { RestoreFog(); if (!g_active) g_ui = g_camera = g_cameraVtable = 0; }
    }
}
bool OwnsMouse(unsigned code) { return Owner() && WfeCommandKeys::MouseButton(code) && g_claimed[code] != 0; }
bool OwnsPress(HWND window, UINT message, WPARAM key, LPARAM) {
    if (!Owner()) return false;
    const auto code = WfeCommandKeys::HeldKey(message, key);
    return code && Input::CheckPressOwner(window, g_host.window, g_epoch, [&] { return Owner() && g_claimed[code] != 0; });
}
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags) { return HandleMessage(window, message, key, flags, false); }
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags) { return HandleMessage(window, message, key, flags, true); }
bool AdjustDistance(float delta) {
    if (!std::isfinite(delta) || !delta || !Owner() || !g_active || (!g_settings.CameraModifiable && !g_override)) return false;
    if (g_applying || g_dispatching || !g_set) return true;
    const auto epoch = g_epoch; const auto camera = g_camera;
    if (!g_host.ready() || g_epoch != epoch || !Owner() || !Current() || g_camera != camera) return true;
    const auto distance = std::clamp(static_cast<double>(g_values[0]) + delta, g_settings.CameraDistanceMin, g_settings.CameraDistanceMax);
    if (!std::isfinite(distance)) return true;
    Hooks::ScopedFlag guard(g_applying); g_values[0] = static_cast<float>(distance); ++g_epoch;
    g_set(camera, 0, g_values[0], .5f, 1); return true;
}
const char* Initialize(const WfeSettings& settings) {
    if (!settings.Valid()) return "Invalid source camera settings";
    if (g_initialized) return Owner() ? nullptr : "Source camera belongs to another UI thread";
    g_image = LoadedGame(); if (!g_image.base) { Clear(); return "Unsupported source camera bindings"; }
    g_settings = settings; const bool natives = !settings.CameraOverrideKey.empty();
    if (NeedsCamera(settings)) {
        if (!Signatures(g_image, natives)) { Clear(); return "Unsupported source camera bindings"; }
        Game::Bind(g_reset, g_image, 0x341350); Game::Bind(g_set, g_image, 0x345760);
        if (natives) for (size_t i = 0; i < g_natives.size(); ++i) g_natives[i] = Game::Addr<PVOID>(g_image, kNativeRvas[i]);
        if (settings.CameraModifiable || natives) {
            if (!Install(natives)) { Clear(); return "Cannot install source camera hooks"; }
            g_installed = true; g_nativeInstalled = natives;
        }
    }
    g_thread = g_host.thread(); g_initialized = true; g_reloadOwner.store(GetCurrentThreadId(), std::memory_order_release);
    Hooks::OnRollback(Clear); return nullptr;
}
struct ReloadState {
    DWORD creator = 0; std::optional<WfeSettings> settings; Host host = g_host; GameImage image = g_image;
    uintptr_t ui = 0, camera = 0, cameraVtable = 0, fog = 0, reset = reinterpret_cast<uintptr_t>(g_reset), set = reinterpret_cast<uintptr_t>(g_set);
    DWORD thread = g_thread; uint64_t epoch = g_epoch, hookSerial = g_hookSerial, token = 0;
    bool active = g_active, inMap = g_inMap, installed = g_installed, nativeInstalled = g_nativeInstalled;
    std::array<PVOID, 14> natives = g_natives; HWND window = nullptr;
    bool Stable() const {
        if (GetCurrentThreadId() != creator || g_reloadOwner.load(std::memory_order_acquire) != creator || !settings || !g_initialized ||
            g_thread != thread || g_epoch != epoch || g_active != active || g_inMap != inMap || g_applying || g_dispatching ||
            g_image.base != image.base || g_image.size != image.size || g_hookSerial != hookSerial ||
            std::tie(g_host.ui, g_host.window, g_host.thread, g_host.key, g_host.ready, g_host.validate) !=
            std::tie(host.ui, host.window, host.thread, host.key, host.ready, host.validate)) return false;
        if (token) return g_pendingHooks.token == token && !g_pendingHooks.abandoned && (!Hooks::state.active || !Hooks::state.failed) &&
            g_reset == g_pendingHooks.liveReset && g_set == g_pendingHooks.liveSet && g_natives == g_pendingHooks.liveNatives;
        return !g_pendingHooks.token && g_installed == installed && g_nativeInstalled == nativeInstalled &&
            reinterpret_cast<uintptr_t>(g_reset) == reset && reinterpret_cast<uintptr_t>(g_set) == set && g_natives == natives;
    }
    bool Matches() const {
        if (!Stable() || host.validate(g_image, *settings) || !Stable() ||
            host.thread() != thread || !Stable() || host.window() != window || !Stable() ||
            host.ui() != ui || !Stable()) return false;
        const auto curCam = Game::Ptr(ui, 0x254);
        if (curCam != camera || (curCam && (Game::Ptr(curCam, 0) != cameraVtable || !Memory::Range(curCam, 0x4DC)))) return false;
        return Game::Ptr(Game::Ptr(ui, 0x3BC), 0x334) == fog && !host.validate(g_image, *settings) &&
            Stable() && host.window() == window && Stable() && host.thread() == thread && Stable();
    }
};
Reload::Reload() = default;
Reload::~Reload() {
    if (!Cancel() && GetCurrentThreadId() == creator_ && state_ && state_->token && g_pendingHooks.token == state_->token)
        g_pendingHooks.abandoned = true;
}
bool Reload::Current() const { return CurrentWith(g_reloadOwner); }
bool Reload::Cancel() {
    if (!ReadyBase()) return false;
    FlagGuard guard(busy_);
    if (state_ && state_->token && g_pendingHooks.token == state_->token && !CancelPending()) return false;
    state_.reset(); return true;
}
const char* Reload::Prepare(const WfeSettings& settings) {
    if (!ReadyBase(&g_reloadOwner) || state_) return "Camera reload candidate is unavailable";
    if (g_pendingHooks.token && (!g_pendingHooks.abandoned || !CancelPending())) return "Camera reload has an unfinished native transaction";
    if (!g_initialized || g_applying || g_dispatching) return "Camera reload requires the idle game thread";
    FlagGuard guard(busy_);
    auto reject = [&](const char* e) { state_.reset(); return e; };
    try {
        if (!settings.Valid()) return "Invalid source camera reload settings";
        state_ = std::make_unique<ReloadState>(); auto& s = *state_; s.creator = creator_; s.settings.emplace(settings);
        if (!s.host.ui || !s.host.window || !s.host.thread || !s.host.key || !s.host.ready || !s.host.validate) return reject("Camera reload host is incomplete");
        if (s.host.validate(g_image, *s.settings) || !s.Stable()) return reject("Camera reload rejected native bindings");
        s.window = s.host.window(); if (!s.Stable()) return reject("Camera reload window changed");
        s.ui = s.host.ui(); if (!s.Stable()) return reject("Camera reload UI changed");
        s.camera = Game::Ptr(s.ui, 0x254); s.cameraVtable = Game::Ptr(s.camera, 0); s.fog = Game::Ptr(Game::Ptr(s.ui, 0x3BC), 0x334);
        if (g_fog.owned && s.fog != g_fog.node) return reject("Camera reload world changed while fog was owned");
        if (s.inMap && NeedsCamera(*s.settings) &&
            (!s.window || !s.ui || !s.camera || !s.cameraVtable || !Memory::Range(s.camera, 0x4DC))) return reject("Camera reload requires a live camera");
        return s.Matches() ? nullptr : reject("Camera reload lifecycle changed during preparation");
    } catch (...) { return reject("Camera reload preparation failed; current settings were retained"); }
}
const char* Reload::Stage() {
    if (!Current()) return "Camera reload candidate is stale";
    if (state_->token || !Hooks::state.active || Hooks::state.failed || Hooks::state.depth ||
        Hooks::state.count >= Hooks::state.undo.size() || Hooks::state.committedCount >= Hooks::state.committed.size())
        return "Camera reload requires an available whole-runtime transaction";
    Hooks::ScopedFlag guard(busy_); auto& s = *state_;
    g_pendingHooks = { ++g_hookSerial, g_reset, g_set, g_natives, g_installed, g_nativeInstalled,
        (s.settings->CameraModifiable || !s.settings->CameraOverrideKey.empty()) && !g_installed, !s.settings->CameraOverrideKey.empty() && !g_nativeInstalled };
    s.token = g_pendingHooks.token; s.hookSerial = g_hookSerial;
    Hooks::OnRollback(RollbackPending); Hooks::OnCommit(CommitPending);
    if (NeedsCamera(*s.settings)) { if (!g_reset) Game::Bind(g_reset, g_image, 0x341350); if (!g_set) Game::Bind(g_set, g_image, 0x345760); }
    if (g_pendingHooks.addNatives) for (size_t i = 0; i < g_natives.size(); ++i) g_natives[i] = Game::Addr<PVOID>(g_image, kNativeRvas[i]);
    const bool ok = AttachCameraHooks(g_pendingHooks.addReset, g_pendingHooks.addNatives);
    g_pendingHooks.liveReset = g_reset; g_pendingHooks.liveSet = g_set; g_pendingHooks.liveNatives = g_natives;
    return ok ? nullptr : "Camera reload native hook preparation failed";
}
bool Reload::PublishPrepared() {
    if (busy_ || checking_ || GetCurrentThreadId() != creator_ || !state_ || !state_->settings || Hooks::state.active ||
        !state_->token || g_pendingHooks.token != state_->token || !g_pendingHooks.committed) return false;
    Hooks::ScopedFlag guard(busy_); auto& s = *state_;
    const bool wasControlling = g_inMap && (g_settings.CameraModifiable || g_override);
    static_assert(std::is_nothrow_swappable_v<WfeSettings>);
    using std::swap; swap(g_settings, *s.settings);
    g_override = g_override && !g_settings.CameraOverrideKey.empty(); g_active = g_inMap && NeedsCamera(g_settings);
    if (g_inMap) {
        if (!wasControlling && g_settings.CameraModifiable) { g_ui = g_camera = g_cameraVtable = 0; }
        else { g_ui = s.ui; g_camera = s.camera; g_cameraVtable = s.cameraVtable; }
    }
    for (auto& claim : g_claimed) if (claim) claim = 1;
    g_refreshPending = true; ++g_epoch; g_pendingHooks = {}; ++g_hookSerial; state_.reset(); return true;
}
}

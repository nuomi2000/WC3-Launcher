#include "AssistSourceRuntime.h"
#include "AssistSourceHooks.h"
#include "AssistSourceFastMenu.h"
#include "AssistSourceWindow.h"
#include "AssistSourceInput.h"
#include "AssistSourceAutoCast.h"
#include "AssistSourceFrames.h"
#include "AssistSourceCooldowns.h"
#include "AssistSourceBuffs.h"
#include "AssistSourceHealthText.h"
#include "AssistSourcePatches.h"
#include "AssistSourceGraphics.h"
#include "AssistSourceDamage.h"
#include "AssistSourceRender.h"
#include "AssistSourceUtilities.h"
#include "AssistSourceCamera.h"
#include "AssistSourceInterface.h"
#include "AssistSourceCursor.h"
#include "AssistSourceRanges.h"

namespace WfeSourceRuntime {
namespace {
using namespace WfeSource;
bool g_active = false, g_leaving = false, g_pulsing = false, g_reserving = false, g_reloading = false;
DWORD g_thread = 0;
bool Owner() { return g_active && !g_reloading && GetCurrentThreadId() == g_thread; }
struct InputRoute { bool (*owns)(HWND, UINT, WPARAM, LPARAM), (*message)(HWND, UINT, WPARAM, LPARAM), (*reserves)(HWND, UINT, WPARAM, LPARAM); };
constexpr std::array<InputRoute, 4> kInputRoutes{{
    { WfeSourceUtilities::OwnsPress, WfeSourceUtilities::Message, WfeSourceUtilities::ReservesMessage },
    { WfeSourceAutoCast::OwnsPress, WfeSourceAutoCast::Message, WfeSourceAutoCast::ReservesMessage },
    { WfeSourceInput::OwnsPress, WfeSourceInput::Message, WfeSourceInput::ReservesMessage },
    { WfeSourceCamera::OwnsPress, WfeSourceCamera::Message, WfeSourceCamera::ReservesMessage } }};
const InputRoute* PressOwner(HWND w, UINT m, WPARAM k, LPARAM f) { for (const auto& r : kInputRoutes) if (r.owns(w, m, k, f)) return &r; return nullptr; }
void Entered() {
    if (!Owner()) return;
    for (auto fn : { WfeSourceInterface::Entered, WfeSourceInput::Entered, WfeSourceAutoCast::Entered,
        WfeSourceGraphics::Entered, WfeSourceUtilities::Entered, WfeSourceCamera::Entered, WfeSourceRanges::Entered }) fn();
}
void Leaving() {
    if (!Owner() || g_leaving) return;
    Hooks::ScopedFlag guard(g_leaving);
    for (auto fn : { WfeSourceRanges::Leaving, WfeSourceCamera::Leaving, WfeSourceUtilities::Leaving,
        WfeSourceInput::Leaving, WfeSourceAutoCast::Leaving, WfeSourceInterface::Leaving,
        WfeSourceDamage::Leaving, WfeSourceBars::Leaving, WfeSourceCooldowns::Leaving,
        WfeSourceBuffs::Leaving, WfeSourceGraphics::Leaving, WfeSourceFrames::Clear }) fn();
}
void InputPulse() {
    if (!Owner() || g_leaving) return;
    for (auto fn : { WfeSourceUtilities::Pulse, WfeSourceInput::Pulse, WfeSourceAutoCast::Pulse, WfeSourceCamera::Pulse }) fn();
}
void GameTick() { if (Owner() && !g_leaving) WfeSourceAutoCast::GameTick(); }
void BeforeRender() { if (Owner() && !g_leaving) WfeSourceCursor::Pulse(); }
void RenderPulse() {
    if (!Owner() || g_leaving || g_pulsing) return;
    Hooks::ScopedFlag guard(g_pulsing);
    WfeSourcePatches::RefreshRenderer();
    if (WfeSourceWindow::InGame()) {
        WfeSourceBars::Pulse();
        if (!WfeSourceInterface::Hidden()) { WfeSourceCooldowns::Pulse(); WfeSourceBuffs::Pulse(); }
        WfeSourceInterface::Pulse(); WfeSourceRanges::Pulse();
    }
    WfeSourceGraphics::Pulse();
}
bool Message(HWND window, UINT message, WPARAM key, LPARAM flags) {
    if (!Owner() || g_leaving) return false;
    if (message == WM_COPYDATA) return WfeSourceGraphics::Message(message, flags);
    WfeSourceRanges::ObserveMessage(message, key, flags);
    WfeSourceAutoCast::ObserveMessage(window, message, key, flags);
    if (WfeCommandKeys::ReleaseMessage(message)) {
        bool handled = false;
        for (const auto& r : kInputRoutes) handled = r.message(window, message, key, flags) || handled;
        return handled;
    }
    if (const auto owner = PressOwner(window, message, key, flags)) return owner->message(window, message, key, flags);
    for (const auto& r : kInputRoutes) if (r.message(window, message, key, flags)) return true;
    return false;
}
}
bool Active() { return g_active; }
bool BeginSettingsReload() {
    if (!Owner() || g_leaving || g_pulsing || g_reserving || Hooks::state.active) return false;
    g_reloading = true; return true;
}
void EndSettingsReload() { if (GetCurrentThreadId() == g_thread) g_reloading = false; }
uint32_t Status() {
    if (!g_active) return 0;
    if (!Owner() || g_leaving || g_pulsing) return 32;
    return 4u | (WfeSourceWindow::InGame() ? 8u | (WfeSourceInterface::Hidden() ? 16u : 0u) : 0u);
}
bool ReservesMessage(HWND window, UINT message, WPARAM key, LPARAM flags) {
    if ((message != WM_MOUSEWHEEL && !WfeCommandKeys::HeldKey(message, key)) || !Owner() || g_leaving || g_reserving) return false;
    Hooks::ScopedFlag guard(g_reserving);
    if (PressOwner(window, message, key, flags)) return true;
    for (const auto& r : kInputRoutes) if (r.reserves(window, message, key, flags)) return true;
    return false;
}
const char* Initialize(const WfeSettings& settings, const WfeSourceTooltips::Labels& labels, const WfeSourceBars::Palette& palette) {
    if (!settings.Valid()) return "Invalid source game-assistance settings";
    if (g_active) return GetCurrentThreadId() == g_thread ? nullptr : "Source game assistance belongs to another UI thread";
    if (Hooks::HasLegacyWfe()) return "Source game assistance cannot share hooks with legacy WFE";
    const auto err = Hooks::RunInBatch("Cannot begin source game-assistance transaction", "Source game-assistance transaction was rolled back", [&]() -> const char* {
        const char* e = nullptr;
        if ((e = WfeSourceFrames::Initialize()) || (e = WfeSourcePatches::Initialize(settings)) || (e = WfeSourceInput::Initialize(settings)) ||
            (e = WfeSourceAutoCast::Initialize(settings)) || (e = WfeSourceCooldowns::Initialize(settings)) || (e = WfeSourceBuffs::Initialize(settings)) ||
            (e = WfeSourceHealthText::Initialize(settings)) || (e = WfeSourceBars::Initialize(settings, palette)) || (e = WfeSourceDamage::Initialize(settings)) ||
            (e = WfeSourceTooltips::Initialize(settings, labels)) || (e = WfeSourceGraphics::Initialize(settings)) || (e = WfeSourceUtilities::Initialize(settings)) ||
            (e = WfeSourceCamera::Initialize(settings)) || (settings.FastMenu && (e = WfeSourceFastMenu::Initialize())) ||
            (e = WfeSourceWindow::Initialize(settings, { Entered, Leaving, InputPulse, Message, GameTick })) ||
            (e = WfeSourceRender::Initialize(RenderPulse, BeforeRender)) || (e = WfeSourceInterface::Initialize(settings)) ||
            (e = WfeSourceRanges::Initialize(settings))) return e;
        return nullptr;
    });
    if (!err) { g_thread = GetCurrentThreadId(); g_active = true; }
    return err;
}
}

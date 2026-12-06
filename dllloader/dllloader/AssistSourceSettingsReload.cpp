#include "AssistSourceRuntime.h"
#include "AssistSourceHooks.h"
#include "AssistSourceInput.h"
#include "AssistSourceAutoCast.h"
#include "AssistSourceCamera.h"
#include "AssistSourceUtilities.h"
#include "AssistSourceHealthText.h"
#include "AssistSourceDamage.h"
#include "AssistSourceBars.h"
#include "AssistSourceBuffs.h"
#include "AssistSourceCooldowns.h"
#include "AssistSourceGraphics.h"
#include "AssistSourceInterface.h"
#include "AssistSourceRanges.h"
#include "AssistSourceCursor.h"
#include "AssistSourceWindow.h"
#include "AssistSourcePatches.h"
#include "AssistSourceFastMenu.h"

namespace WfeSourceRuntime {
const char* ReloadSettings(const WfeSettings& settings) {
    if (!settings.Valid()) return "Invalid live game-assistance settings";
    if (!BeginSettingsReload()) return "Game assistance is busy";
    struct Guard { ~Guard() { EndSettingsReload(); } } guard;
    try {
        static constexpr bool(*kCanReload[])() = {
            WfeSourceBars::CanReload, WfeSourceBuffs::CanReload, WfeSourceCooldowns::CanReload, WfeSourceGraphics::CanReload,
            WfeSourceInterface::CanReload, WfeSourceRanges::CanReload, WfeSourceCursor::CanReload, WfeSourceWindow::CanReload };
        const auto displayReady = [] { for (auto fn : kCanReload) if (!fn()) return false; return true; };
        if (!displayReady()) return "A display callback is still active";
        static constexpr void(*kPublish[])(WfeSettings&) noexcept = {
            WfeSourceBars::PublishSettings, WfeSourceBuffs::PublishSettings, WfeSourceCooldowns::PublishSettings,
            WfeSourceGraphics::PublishSettings, WfeSourceInterface::PublishSettings, WfeSourceRanges::PublishSettings,
            WfeSourceCursor::PublishSettings, WfeSourceWindow::PublishSettings, WfeSourcePatches::PublishSettings };
        std::array<WfeSettings, _countof(kPublish)> values;
        for (auto& value : values) value = settings;
        WfeSourceInput::Reload input; WfeSourceAutoCast::Reload cast; WfeSourceCamera::Reload camera; WfeSourceUtilities::Reload utility;
        WfeSourceHealthText::Reload health; WfeSourceTooltips::Reload tips; WfeSourceDamage::Reload damage;
        const auto labels = WfeSourceTooltips::ReloadLabels(); const char* error = nullptr;
        if ((error = input.Prepare(settings)) || (error = cast.Prepare(settings)) || (error = camera.Prepare(settings)) ||
            (error = utility.Prepare(settings)) || (error = health.Prepare(settings)) ||
            (error = tips.Prepare(settings, labels)) || (error = damage.Prepare(settings))) return error;
        WfeSource::PatchReload corePatches, graphicsPatches;
        if (const auto err = WfeSource::Hooks::RunInBatch("Cannot begin settings hook transaction", "Settings hook transaction failed", [&]() -> const char* {
            if ((error = camera.Stage()) || (error = WfeSourceCursor::PrepareReload(settings)) ||
                (error = WfeSourceInterface::PrepareReload(settings)) || (error = WfeSourceRanges::PrepareReload(settings)) ||
                (error = WfeSourceFastMenu::PrepareReload(settings.FastMenu)) || (error = WfeSourcePatches::PrepareReload(settings, corePatches)) ||
                (error = WfeSourceGraphics::PrepareReload(settings, graphicsPatches))) return error;
            if (!input.Current() || !cast.Current() || !camera.Current() || !utility.Current() ||
                !health.Current() || !tips.Current() || !damage.Current() || !displayReady()) return "Settings candidate became stale";
            return nullptr;
        })) return err;
        input.PublishPrepared(); cast.PublishPrepared(); utility.PublishPrepared();
        health.PublishPrepared(); tips.PublishPrepared(); damage.PublishPrepared(); camera.PublishPrepared();
        for (size_t i = 0; i < values.size(); ++i) kPublish[i](values[i]);
        WfeSourceFastMenu::PublishSettings(settings.FastMenu); corePatches.Commit(); graphicsPatches.Commit();
        return nullptr;
    } catch (...) { return "Live settings preparation failed; existing settings retained"; }
}
}

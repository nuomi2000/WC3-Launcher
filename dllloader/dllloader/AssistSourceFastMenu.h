#pragma once

namespace WfeSourceFastMenu {
// Call only on the deferred game/UI thread, outside DllMain, when Cheat and
// Wfe.FastMenu are enabled. Its inner switch can later change through the
// coordinated settings transaction, without removing a live trampoline.
// Returns nullptr on success; a failure leaves the original instructions unchanged.
const char* Initialize();
const char* PrepareReload(bool enabled);
void PublishSettings(bool enabled) noexcept;
}

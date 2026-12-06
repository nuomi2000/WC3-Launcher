#include "AssistSourceAspectRatio.h"
#include "AssistSourceHooks.h"
#include <algorithm>

namespace WfeSourceAspectRatio {
namespace {
struct Sample { HWND window = nullptr; Host host{}; DWORD tick = 0; uint32_t ratio = 0; bool valid = false; };
Sample g_sample; DWORD g_thread = 0; uint64_t g_generation = 0; bool g_reading = false;
bool Owner() { return g_thread && GetCurrentThreadId() == g_thread; }
void Reset() { g_thread = 0; ++g_generation; g_sample = {}; }
bool SameApi(const Host& a, const Host& b) { return a.window == b.window && a.monitor == b.monitor && a.info == b.info && a.tick == b.tick; }
}
const char* Initialize() {
    if (g_thread) return Owner() ? nullptr : "Source aspect ratio requires the owning game thread";
    g_thread = GetCurrentThreadId(); ++g_generation; g_sample = {};
    WfeSource::Hooks::OnRollback(Reset); return nullptr;
}
uint32_t MonitorId(const RECT& r) {
    const float w = static_cast<float>(int64_t(r.right) - r.left), h = static_cast<float>(int64_t(r.bottom) - r.top);
    if (w <= 0 || h <= 0) return 0;
    static constexpr struct { float w, h; uint32_t id; } kRatios[] = { {4,3,1}, {16,9,2}, {16,10,3}, {21,9,4}, {32,9,5} };
    for (const auto& entry : kRatios) if (h * entry.w == w * entry.h) return entry.id;
    return 0;
}
bool Read(const WfeSettings& settings, int& output, Gate gate, const Host& host) {
    if (!Owner() || g_reading || !gate || settings.InterfaceAspectRatio < 0 || settings.InterfaceAspectRatio > 4) return false;
    WfeSource::Hooks::ScopedFlag guard(g_reading);
    const auto generation = g_generation; const int manual = settings.InterfaceAspectRatio; const bool automatic = settings.InterfaceAutoAspectRatio;
    const auto current = [&] {
        return Owner() && generation == g_generation && gate() && Owner() && generation == g_generation &&
            settings.InterfaceAspectRatio == manual && settings.InterfaceAutoAspectRatio == automatic;
    };
    if (!current()) return false;
    if (!automatic) { output = (std::min)(manual, 3); return true; }
    if (!host.window || !host.monitor || !host.info || !host.tick) return false;
    const auto now = host.tick(); if (!current()) return false;
    const auto window = host.window(); if (!current()) return false;
    if (g_sample.valid && g_sample.window == window && SameApi(g_sample.host, host) && static_cast<DWORD>(now - g_sample.tick) < 1000) {
        output = static_cast<int>(g_sample.ratio); return true;
    }
    const auto monitor = host.monitor(window, MONITOR_DEFAULTTONEAREST); if (!current()) return false;
    MONITORINFO info{ sizeof(MONITORINFO) };
    const bool found = monitor && host.info(monitor, &info); if (!current()) return false;
    const auto ratio = found ? MonitorId(info.rcMonitor) : 0; if (!current()) return false;
    g_sample = { window, host, now, ratio, true }; output = static_cast<int>(ratio); return true;
}
}

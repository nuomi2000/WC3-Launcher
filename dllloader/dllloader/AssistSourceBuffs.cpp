#include "AssistSourceBuffs.h"
#include "AssistSourceCommon.h"
#include "AssistSourceLayoutCommon.h"
#include "AssistSourceFrames.h"
#include "AssistSourceSprites.h"
#include "AssistSourceWindow.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceLayoutLifetime.h"
#include <unordered_map>

namespace WfeSourceBuffs {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
namespace Frames = WfeSourceFrames;
namespace Sprites = WfeSourceSprites;
using Frames::Text;
struct Fade { uintptr_t model = 0, object = 0; uint32_t original = 0, written = 0; bool owned = false, blocked = false; };
struct Buff {
    Text text; Sprites::Sprite indicator;
    uintptr_t object = 0; float maximum = 0, remaining = 0, textSize = 0; Fade fade;
    bool indicatorAttempted = false; DWORD indicatorAttempt = 0;
};
struct Snapshot { uintptr_t object = 0; bool aura = false; float remaining = 0, duration = 0; };
struct Host {
    bool (*inGame)() = WfeSourceWindow::InGame;
    uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    decltype(&GetTickCount) tick = GetTickCount;
} g_host;
GameImage g_image; WfeSettings g_settings; NodeLookup g_nodeLookup = nullptr;
bool g_initialized = false, g_clock = false, g_pulsing = false, g_leaving = false, g_pendingLeave = false, g_reloadPending = false;
uint64_t g_epoch = 0; DWORD g_last = 0; uintptr_t g_ui = 0;
using IconSet = LayoutCommon::SmallVec<uintptr_t, 128>;
std::unordered_map<uintptr_t, Buff> g_buffs;
const IconSet* g_discovered = nullptr;
struct DiscoveryGuard { explicit DiscoveryGuard(const IconSet& icons) { g_discovered = &icons; } ~DiscoveryGuard() { g_discovered = nullptr; } };
bool Current(uint64_t epoch) { return epoch == g_epoch && !g_leaving && !g_pendingLeave; }

namespace Layout {
using Abi::Flags; using Abi::Point; using Abi::Absolute; using Abi::Unary;
using LayoutCommon::Anchor; using LayoutCommon::Anchors;
using LayoutCommon::ReferencesValid; using LayoutCommon::ReferencesContain; using LayoutCommon::EraseMatching;
struct Bindings { Flags clear = nullptr; Point point = nullptr; Absolute absolute = nullptr; Flags refresh = nullptr; } g_api;
DWORD g_thread = 0; Unary g_destructor = nullptr;
struct Record {
    uintptr_t frame = 0, vtable = 0; Anchors original{}, written{};
    std::array<float, 2> originalSize{}, writtenSize{};
    bool pointsOwned = false, sizeOwned = false, blocked = false, originalReferencesRetired = false, retired = false;
};
uintptr_t g_ui = 0, g_grid = 0, g_label = 0; Record g_bar, g_caption;
std::unordered_map<uintptr_t, Record> g_icons;
unsigned g_depth = 0; uint64_t g_epoch = 0; bool g_clearing = false, g_pendingClear = false;
void Clear();
void Prune() {
    EraseMatching(g_icons, [](const auto& p) { return p.second.retired; });
    if (g_bar.retired) g_bar = {};
    if (g_caption.retired) g_caption = {};
}
struct Operation { Operation() { ++g_depth; } ~Operation() { if (!--g_depth) { Prune(); if (g_pendingClear) { g_pendingClear = false; Clear(); } } } };
bool Owner() { return g_thread && g_thread == GetCurrentThreadId() && g_api.clear && g_api.point && g_api.absolute && g_api.refresh; }
void __fastcall DtorHook(uintptr_t frame, uintptr_t) {
    if (g_thread != GetCurrentThreadId()) { if (g_destructor) g_destructor(frame); return; }
    {
        Operation op; ++g_epoch;
        const bool rootRetired = frame == g_grid || frame == Memory::Add(g_ui, 0xB4);
        const bool iconRetired = WfeSourceBuffs::g_buffs.count(frame) || (g_discovered && g_discovered->count(frame));
        if (rootRetired) {
            for (auto& pair : g_icons) pair.second.retired = true;
            g_bar.retired = g_caption.retired = true; g_ui = g_grid = g_label = 0;
        } else {
            if (const auto found = g_icons.find(frame); found != g_icons.end()) found->second.retired = true;
            if (frame == g_label) { g_label = 0; g_caption.retired = true; }
            for (auto rec : { &g_bar, &g_caption }) if (ReferencesContain(rec->original, frame)) rec->originalReferencesRetired = true;
        }
        if (rootRetired || iconRetired) WfeSourceBuffs::Leaving();
        WfeSourceLayoutLifetime::Notify(frame);
    }
    if (g_destructor) g_destructor(frame);
}
bool Install(uintptr_t destructor) { return Hooks::AttachTarget(g_destructor, destructor, DtorHook); }
uintptr_t Grid(uintptr_t ui) { return Game::Ptr(Game::Ptr(Game::Ptr(ui, 0x3C4), 0x130), 0x16C); }
bool Root(uintptr_t ui, uintptr_t grid) {
    const auto type = Game::Ptr(ui, 0), body = Game::Ptr(ui, 0xB4);
    return ((type == g_image.Address(0x98C3EC) && body == g_image.Address(0x98C4D4)) ||
        (type == g_image.Address(0x95C768) && body == g_image.Address(0x95C850))) &&
        grid && Grid(ui) == grid && Game::IsVt(g_image, grid, 0x98F1E8) && Game::ProbeU32(grid, 0x15C);
}
bool Identity(const Record& r) { return !r.retired && r.frame && Game::Ptr(r.frame, 0) == r.vtable && Game::U32(r.frame, 4) == 9 && Game::ProbeU32(r.frame, 0x5C); }
bool ReadPoints(uintptr_t frame, Anchors& v) { return LayoutCommon::ReadPoints(g_image, frame, v); }
bool WritePoints(Record& record, const Anchors& values, bool restoring = false) {
    const auto frame = record.frame; Anchors written{};
    const auto retain = [&] {
        Anchors actual{};
        if (!Identity(record) || !ReadPoints(frame, actual)) return false;
        if (!(actual == written)) { record.blocked = true; return false; }
        record.written = written; record.pointsOwned = true;
        return !g_pendingClear && (!restoring || !record.originalReferencesRetired) && ReferencesValid(values);
    };
    g_api.clear(frame, 0); if (!retain()) return false;
    for (uint32_t i = 0; i < values.size(); ++i) {
        const auto& v = values[i]; if (!v.present) continue;
        if (v.absolute) g_api.absolute(frame, i, v.x, v.y, 0); else g_api.point(frame, i, v.relative, v.point, v.x, v.y, 0);
        written[i] = v; if (!retain()) return false;
    }
    return true;
}
void Restore(Record& record) {
    Operation op;
    if (Identity(record)) {
        bool changed = false; Anchors current{};
        if (record.pointsOwned && !record.originalReferencesRetired && ReadPoints(record.frame, current) &&
            current == record.written && ReferencesValid(record.original)) {
            const auto original = record.original; changed = WritePoints(record, original, true);
        }
        if (!Identity(record)) return;
        for (size_t i = 0; i < 2 && record.sizeOwned; ++i)
            if (Game::F32(record.frame, 0x58 + i * 4) == record.writtenSize[i])
                changed = Game::Write(record.frame, 0x58 + i * 4, record.originalSize[i]) || changed;
        if (changed) g_api.refresh(record.frame, 0);
    }
    if (!record.retired) record = {};
}
void Clear() {
    if (!Owner() || g_clearing) return;
    if (g_depth) { ++g_epoch; g_pendingClear = true; return; }
    Operation op; Hooks::ScopedFlag guard(g_clearing); ++g_epoch;
    if (Root(g_ui, g_grid)) {
        for (auto& pair : g_icons) Restore(pair.second);
        if (Game::Ptr(g_grid, 0x15C) == g_label) Restore(g_caption);
        Restore(g_bar);
    }
    g_icons.clear(); g_bar = {}; g_caption = {}; g_ui = g_grid = g_label = 0;
}
bool Capture(Record& record, uintptr_t frame, bool points) {
    if (record.frame) return Identity(record) && !record.blocked;
    Record v; v.frame = frame; v.vtable = Game::Ptr(frame, 0);
    if (!Identity(v) || (points && !ReadPoints(frame, v.original)) || !Game::Read(frame, 0x58, v.originalSize)) return false;
    for (const auto s : v.originalSize) if (!std::isfinite(s) || s < 0 || s > 2) return false;
    record = v; return true;
}
void Apply(Record& record, const Anchors* points, const std::array<float, 2>* size) {
    Operation op;
    if (!Identity(record) || record.blocked) return;
    Anchors current{};
    const bool pointConflict = record.pointsOwned && (!ReadPoints(record.frame, current) || !(current == record.written));
    const bool sizeConflict = record.sizeOwned && Memory::FastValue<std::array<float, 2>>(record.frame + 0x58) != record.writtenSize;
    if (pointConflict || sizeConflict) {
        const auto frame = record.frame, vtable = record.vtable; Restore(record);
        if (record.retired || g_pendingClear) return;
        record.frame = frame; record.vtable = vtable; record.blocked = true; return;
    }
    bool changed = false;
    if (points && (!record.pointsOwned || !(*points == record.written)) && ReferencesValid(*points)) {
        if (!WritePoints(record, *points)) return;
        changed = true;
    }
    if (size && (!record.sizeOwned || *size != record.writtenSize) && Game::Write(record.frame, 0x58, *size)) {
        record.writtenSize = *size; record.sizeOwned = true; changed = true;
    }
    if (changed) g_api.refresh(record.frame, 0);
}
void Pulse(uintptr_t ui, const IconSet& icons) {
    if (!Owner() || g_depth || g_clearing) return;
    const auto grid = Grid(ui);
    if (!g_settings.BuffUpgradedBar || !Root(ui, grid)) { Clear(); return; }
    const auto rows = Game::U32(grid, 0x124), cols = Game::U32(grid, 0x128);
    if (!rows || !cols || rows > 8 || cols > 32 || static_cast<uint64_t>(rows) * cols > 128) { Clear(); return; }
    if (g_ui != ui || g_grid != grid) { Clear(); g_ui = ui; g_grid = grid; }
    Operation op; const auto epoch = g_epoch;
    const auto stale = [&] { return epoch != g_epoch || g_pendingClear; };
    const float height = rows * .0165f, width = cols * .0182725f;
    if (!Capture(g_bar, grid, true)) return;
    {
        Anchors anchors{};
        anchors[8] = { true, false, ui + 0xB4, Game::Ptr(ui, 0xB4), 8, width - .435f, (g_settings.BuffDuration ? .008f : 0.f) + height + .13f };
        const std::array<float, 2> size{ width * (g_settings.BuffDuration ? 1.1f : 1.05f), height * (g_settings.BuffDuration ? 1.25f : 1.f) };
        Apply(g_bar, &anchors, &size);
    }
    if (stale()) return;
    if (g_bar.blocked) {
        for (auto& pair : g_icons) { Restore(pair.second); if (stale()) return; }
        g_icons.clear(); Restore(g_caption); return;
    }
    const auto label = Game::Ptr(grid, 0x15C);
    if (g_label != label) { if (g_label) Restore(g_caption); if (stale()) return; g_label = label; }
    if (Game::Ptr(label, 0) == g_image.Address(0x95CE00) && Capture(g_caption, label, true)) {
        auto anchors = g_caption.original; anchors[5] = { true, false, grid, g_image.Address(0x98F1E8), 3, -1, 0 };
        Apply(g_caption, &anchors, nullptr);
    }
    if (stale()) return;
    for (auto it = g_icons.begin(); it != g_icons.end();) {
        if (!icons.count(it->first)) { Restore(it->second); if (stale()) return; it = g_icons.erase(it); } else ++it;
    }
    const std::array<float, 2> size{ .0182725f, .0165f };
    for (const auto icon : icons) { if (Capture(g_icons[icon], icon, false)) Apply(g_icons[icon], nullptr, &size); if (stale()) return; }
}
bool Signatures(const GameImage& image) {
    return Sig::CheckFrameLayout(image) && Sig::CheckCodes(image, {
        { 0xBCB50, {0x55,0x8B,0xEC,0x56,0x8B,0xF1,0xE8} }, { 0xBCC40, {0x56,0x57,0x8B,0xF9,0x83,0x7F,0x64,0} },
        { 0xBC42C, {0xC7,0x46,4,9,0,0,0} } }) &&
        Sig::CodePtr(image, 0x37E8AC, {0xC7,3}, 0x98F1E8) && Sig::CodePtr(image, 0xBFB24, {0xC7,6}, 0x95CE00) &&
        Sig::CodePtr(image, 0xCA695, {0xC7,0}, 0x95D470) && Sig::CodePtr(image, 0xCA659, {0xC7,0}, 0x95D45C);
}
bool Bind(const GameImage& image) {
    if (!Install(image.Address(0xBCC40))) return false;
    const Game::ImageBinder at{ image };
    WfeSourceLayoutLifetime::ready = true;
    g_api = { at[0xBCB50], at[0xBD8A0], at[0xBD830], at[0xBD630] };
    g_thread = GetCurrentThreadId(); return true;
}
} // namespace Layout

uintptr_t Resolve(uintptr_t buff) {
    const auto epoch = g_epoch; if (!Current(epoch)) return 0;
    const auto type = Objects::ClassId(g_image, buff); if (!Current(epoch)) return 0;
    if (type != 0x42707364 && type != 0x42497064 && type != 0x42637364 && type != 0x42737364) return buff;
    const auto node = Game::LookupNode(g_nodeLookup, Memory::Add(buff, 0x114)); if (!Current(epoch)) return 0;
    const auto resolved = Game::Ptr(node, 0x54), resolvedType = Objects::ClassId(g_image, resolved);
    return Current(epoch) && (resolvedType & 0xFF000000) == 0x42000000 ? resolved : 0;
}
Snapshot ReadBuff(uintptr_t icon) {
    const auto epoch = g_epoch;
    if (!Current(epoch) || Game::Ptr(icon, 0) != g_image.Address(0x98F148) || !Game::U32(icon, 0x90) || !Game::U32(icon, 0x94)) return {};
    const auto object = Game::Ptr(icon, 0x978), auraMethod = Objects::Method(g_image, object, 0x1E8);
    if (!object || !auraMethod) return {};
    const bool aura = reinterpret_cast<int(__thiscall*)(uintptr_t)>(auraMethod)(object) != 0;
    if (!Current(epoch)) return {};
    const auto buff = Resolve(object); if (!Current(epoch) || !buff) return {};
    float remaining = 0, duration = 0;
    if (Memory::FastValue<int32_t>(Memory::Add(object, 0x48)) < 1) {
        remaining = Objects::Timer(g_image, Memory::Add(buff, 0x84)); if (!Current(epoch)) return {};
        duration = Objects::Timer(g_image, Memory::Add(buff, 0x84), 0x10);
    } else remaining = Game::F32(object, 0xAC);
    if (!Current(epoch) || !std::isfinite(remaining) || remaining <= 0 || remaining > 2147483000.0f) return {};
    return { object, aura, remaining, duration };
}
IconSet Collect(uintptr_t ui) {
    IconSet result;
    const auto grid = Layout::Grid(ui), rowArray = Game::Ptr(grid, 0x154);
    const auto rows = Game::U32(grid, 0x124), cols = Game::U32(grid, 0x128);
    if (rows > 8 || cols > 32 || static_cast<uint64_t>(rows) * cols > 128) return result;
    const auto expected = g_image.Address(0x98F148);
    for (uint32_t y = 0; y < rows; ++y) {
        const auto row = Memory::Add(rowArray, y * 0x10), items = Game::Ptr(row, 8); const auto count = Game::U32(row, 4);
        if (count > 32) continue;
        for (uint32_t x = 0; x < (std::min)(count, cols); ++x) if (const auto icon = Game::Ptr(items, x * 4); Game::Ptr(icon, 0) == expected) result.insert(icon);
    }
    return result;
}
bool IconIdentity(uintptr_t icon, const Fade& fade) {
    return Game::Ptr(icon, 0) == g_image.Address(0x98F148) && Game::Ptr(icon, 0x99C) == fade.model && Game::Ptr(icon, 0x978) == fade.object;
}
void RestoreFade(uintptr_t icon, Fade& fade) {
    uint32_t cur = 0;
    if (fade.owned && IconIdentity(icon, fade) && Game::Read(fade.model, 0x13C, cur) && cur == fade.written) Game::Write(fade.model, 0x13C, fade.original);
    fade = {};
}
void ApplyFade(uintptr_t icon, Buff& buff) {
    if (!Game::U32(icon, 0x90) || !Game::U32(icon, 0x94)) return;
    const auto model = Game::Ptr(icon, 0x99C), object = Game::Ptr(icon, 0x978); auto& fade = buff.fade;
    if (fade.model != model || fade.object != object) { RestoreFade(icon, fade); fade.model = model; fade.object = object; }
    uint32_t cur = 0;
    if (!model || !object || fade.blocked || !IconIdentity(icon, fade) || !Game::Read(model, 0x13C, cur) || cur > 1) return;
    if (fade.owned && cur != fade.written) { fade.owned = false; fade.blocked = true; return; }
    const uint32_t wanted = g_settings.BuffFade ? 1u : 0u;
    if (cur == wanted) return;
    const auto original = fade.owned ? fade.original : cur;
    if (Game::Write(model, 0x13C, wanted)) { fade.original = original; fade.written = wanted; fade.owned = true; }
}
void Destroy(uintptr_t icon, Buff& buff) { RestoreFade(icon, buff.fade); Frames::Destroy(buff.text); Sprites::Destroy(buff.indicator); buff = {}; }
auto DisplaySettings(const WfeSettings& s) {
    return std::tie(s.AuraDuration, s.BuffDuration, s.BuffFade, s.BuffIndicator, s.BuffRefreshMs, s.BuffTextSize, s.BuffUpgradedBar, s.Buffs);
}
bool UpdateBuffOverlays(uintptr_t ui, uintptr_t icon, Buff& buff, const Snapshot& value, DWORD now, uint64_t epoch) {
    const bool active = value.object && value.remaining > 0 && (!value.aura || g_settings.AuraDuration);
    if (!active) {
        Frames::Show(buff.text, false); if (!Current(epoch)) return false;
        if (g_settings.BuffIndicator) Sprites::Show(buff.indicator, false); else Sprites::Destroy(buff.indicator);
        if (!Current(epoch)) return false;
        buff.object = 0; buff.maximum = buff.remaining = 0; buff.indicatorAttempted = false; return true;
    }
    if (buff.object != value.object) { buff.object = value.object; buff.maximum = buff.remaining = 0; buff.indicatorAttempted = false; }
    if (std::isfinite(value.duration) && value.duration > 0) buff.maximum = (std::max)(value.remaining, value.duration);
    else if (buff.maximum <= 0 || value.remaining > buff.remaining) buff.maximum = value.remaining;
    buff.remaining = value.remaining;
    const bool showText = value.aura ? g_settings.AuraDuration : g_settings.BuffDuration, showIndicator = g_settings.BuffIndicator;
    const auto size = g_settings.BuffUpgradedBar ? static_cast<float>(g_settings.BuffTextSize * .01) : .0105f;
    if (showText) {
        Frames::Style style; style.size = size;
        if (!Frames::Alive(buff.text)) {
            if (Frames::EnsureAnchored(buff.text, ui, style, 0, 5001, 7, icon, 7, 0, -.0115f, [&] { return Current(epoch); }))
                buff.textSize = size;
            if (!Current(epoch)) return false;
        } else if (buff.textSize != size) {
            if (Frames::SetStyle(buff.text, style)) buff.textSize = size;
            if (!Current(epoch)) return false;
        }
        char buf[64]{}; Frames::SetText(buff.text, Objects::FormatDurationText(buf, value.remaining));
        if (!Current(epoch)) return false;
    }
    if (showIndicator) {
        if (!Sprites::Alive(buff.indicator) && (!buff.indicatorAttempted || now - buff.indicatorAttempt >= 1000)) {
            Sprites::Destroy(buff.indicator); if (!Current(epoch)) return false;
            buff.indicatorAttempted = true; buff.indicatorAttempt = now;
            auto created = Sprites::CreateDuration(ui, icon);
            if (!Current(epoch)) { Sprites::Destroy(created); return false; }
            buff.indicator = created;
        }
        Sprites::Progress(buff.indicator, value.remaining / buff.maximum); if (!Current(epoch)) return false;
        Sprites::Show(buff.indicator, true);
    } else { Sprites::Destroy(buff.indicator); buff.indicatorAttempted = false; }
    if (!Current(epoch)) return false;
    Frames::Show(buff.text, showText);
    return Current(epoch);
}
}
void Leaving() {
    if (g_leaving) return;
    ++g_epoch; g_ui = 0; g_clock = false;
    if (g_pulsing) { g_pendingLeave = true; return; }
    Hooks::ScopedFlag guard(g_leaving); Layout::Clear();
    for (auto& pair : g_buffs) Destroy(pair.first, pair.second);
    Sprites::Clear(); g_buffs.clear(); g_ui = 0; g_clock = false;
}
void Pulse() {
    if (g_reloadPending && Layout::g_thread == GetCurrentThreadId() && !g_pulsing && !g_leaving) { g_reloadPending = false; Leaving(); }
    if (!g_initialized || g_pulsing || g_leaving) return;
    const auto ui = g_host.inGame() ? g_host.ui() : 0;
    if (ui != g_ui) { Leaving(); g_ui = ui; }
    if (!ui || !g_settings.Buffs) { if (!g_buffs.empty() || Layout::g_grid) Leaving(); return; }
    const auto now = g_host.tick();
    if (g_clock && now - g_last < static_cast<DWORD>(g_settings.BuffRefreshMs)) return;
    g_clock = true; g_last = now;
    Hooks::PulseLeaveGuard guard(g_pulsing, g_pendingLeave, Leaving); const auto epoch = g_epoch;
    const auto icons = Collect(ui); DiscoveryGuard discovery(icons);
    Layout::Pulse(ui, icons); if (!Current(epoch)) return;
    for (auto it = g_buffs.begin(); it != g_buffs.end();) {
        if (!icons.count(it->first)) { Destroy(it->first, it->second); if (!Current(epoch)) return; it = g_buffs.erase(it); } else ++it;
    }
    for (const auto icon : icons) {
        const auto value = ReadBuff(icon); if (!Current(epoch)) return;
        auto& buff = g_buffs[icon]; ApplyFade(icon, buff);
        if (!UpdateBuffOverlays(ui, icon, buff, value, now, epoch)) return;
    }
}
bool CanReload() { return g_initialized && Layout::g_thread == GetCurrentThreadId() && !g_pulsing && !g_leaving && !g_pendingLeave; }
void PublishSettings(WfeSettings& settings) noexcept {
    const bool changed = DisplaySettings(g_settings) != DisplaySettings(settings);
    using std::swap; swap(g_settings, settings); g_reloadPending = g_reloadPending || changed;
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_initialized, true, true,
        [](const GameImage& i) { return i.Code(0x37350, {0x53,0x56,0x8B,0x35}) && Layout::Signatures(i); },
        nullptr, image, "Source buff-agent instructions do not match 1.27a")) return err;
    if (g_initialized) return nullptr;
    if (const auto error = Sprites::Initialize(image)) return error;
    if (!Layout::Bind(image)) return "Source buff layout lifecycle hook failed";
    g_image = image; Game::Bind(g_nodeLookup, image, 0x37350); g_settings = settings; g_initialized = true;
    Hooks::OnRollback([] {
        WfeSourceLayoutLifetime::ready = false; g_initialized = false; g_nodeLookup = nullptr; g_image = {};
        Layout::g_api = {}; Layout::g_thread = 0; Layout::g_destructor = nullptr;
    });
    return nullptr;
}
}

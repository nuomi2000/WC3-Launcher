#include "AssistSourceInterface.h"
#include "AssistSourceInterfaceSignatures.h"
#include "AssistSourceInterfaceControls.h"
#include "AssistSourceCursor.h"
#include "AssistSourceAllyAbilities.h"
#include "AssistSourceWindow.h"
#include "AssistSourceLayoutLifetime.h"
#include "AssistSourceUpgradedLayoutPlan.h"
#include "AssistSourceInfoBindings.h"
#include "AssistSourceFont.h"
#include "AssistSourceAspectRatio.h"
#include "AssistSourceModel.h"
#include "AssistSourceCommon.h"
#include "AssistSourceLayoutCommon.h"
#include <unordered_map>

namespace WfeSourceInterface {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using LayoutCommon::Anchor;
using LayoutCommon::Anchors;
using LayoutCommon::Contains;
using LayoutCommon::ValidListNode;
bool g_reloadPending = false;
using HeroState = Flags; using BoardUpdate = void(__thiscall*)(uintptr_t, uintptr_t);
struct Bindings { Flags clear = nullptr, refresh = nullptr; Point point = nullptr; Absolute absolute = nullptr; };
struct Host {
    bool (*inGame)() = WfeSourceWindow::InGame;
    uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
    void (*visibility)(uintptr_t, uintptr_t) = [](uintptr_t method, uintptr_t object) { reinterpret_cast<Unary>(method)(object); };
};
struct Record {
    uintptr_t object = 0, body = 0, vtable = 0, bodyVtable = 0, hide = 0, show = 0;
    uint64_t generation = 0;
    uintptr_t regionParent = 0, regionParentVtable = 0;
    Anchors original{}, written{};
    bool frame = false, region = false, world = false, pointsOwned = false, visibleOwned = false,
         originalVisible = false, referencesRetired = false, writingPoints = false;
};
GameImage g_image; Bindings g_api; Host g_host; WfeSettings g_settings;
bool g_initialized = false, g_active = false, g_hidden = false, g_busy = false, g_pulsing = false;
bool g_upgradedActive = false, g_upgradeRequireEnabled = false, g_restoringPolicy = false;
bool g_restoringLayout = false, g_upgradeWriting = false, g_upgradeControlling = false;
DWORD g_thread = 0; uint64_t g_generation = 0, g_layoutEpoch = 0, g_upgradeEpoch = 0;
uintptr_t g_ui = 0, g_policyUi = 0, g_layoutUi = 0;
std::unordered_map<uintptr_t, Record> g_records;
struct PolicyRecord {
    Record frame; unsigned slot = 0; uint64_t generation = 0;
    bool original = false, written = false, owned = false, blocked = false;
    uintptr_t container = 0, node = 0, parentVtable = 0;
};
WfeSourceAspectRatio::Host g_aspectHost;
struct PolicyTarget { unsigned slot, vtable; bool WfeSettings::* setting; bool frame; };
constexpr PolicyTarget kPolicyTargets[] = {
    {0x3D0,0x98EF64,&WfeSettings::InterfaceUpperMenuBar,false}, {0x3CC,0x993E54,&WfeSettings::InterfaceResourceBar,false},
    {0x3C0,0x99244C,&WfeSettings::InterfaceMinimap,true}, {0x3E0,0x992C60,&WfeSettings::InterfacePeonBar,false},
    {0x3F8,0x994620,&WfeSettings::InterfaceTimeOfDay,true}, {0x3DC,0x990ED8,&WfeSettings::InterfaceHeroBar,false},
    {0x3A8,0x99293C,&WfeSettings::InterfaceLeaderboard,true}, {0x3AC,0x99532C,&WfeSettings::InterfaceMultiboard,true},
    {0x1101,0x993ABC,&WfeSettings::InterfaceReplayPanel,false}, {0x1102,0x993ABC,&WfeSettings::InterfaceReplayPanel,false},
    {0x1103,0x993ABC,&WfeSettings::InterfaceReplayPanel,false}, {0x1104,0x993ABC,&WfeSettings::InterfaceReplayPanel,false},
    {0x1105,0x95CABC,&WfeSettings::InterfaceReplayPanel,false}, {0x1106,0x95CA30,&WfeSettings::InterfaceReplayPanel,false},
    {0x1107,0x95CA30,&WfeSettings::InterfaceReplayPanel,false}, {0x1108,0x95C358,&WfeSettings::InterfaceReplayPanel,true} };
std::unordered_map<unsigned, PolicyRecord> g_policy;
struct LayoutRecord {
    Record frame; unsigned slot = 0; bool blocked = false;
    uintptr_t parent = 0, parentBody = 0, ancestor = 0, parentVtable = 0;
    float originalWidth = 0, writtenWidth = 0; bool widthCaptured = false, widthOwned = false, widthBlocked = false;
    float originalHeight = 0, writtenHeight = 0; bool heightCaptured = false, heightOwned = false, heightBlocked = false;
    struct ModelState { WfeSourceModel::Target target; WfeSourceModel::Matrix original{}, written{}; bool owned = false; } model;
    struct CoverState { Record frame; float original = 0, written = 0; bool owned = false, blocked = false; } cover;
    struct InfoState {
        uintptr_t ui = 0, console = 0, info = 0, panelObject = 0;
        WfeSourceInfoBindings::Panel panel = WfeSourceInfoBindings::Panel::Count;
        WfeSourceInfoBindings::Target target;
        using AncestorList = LayoutCommon::SmallVec<uintptr_t, 10>;
        AncestorList ancestors;
    } information;
};
constexpr unsigned kReplayRoot = 0x1100, kReplayStatus = 0x1105, kReplayVision = 0x1108,
    kReplayBackground = 0x1110, kReplayFirstText = 0x1115, kReplaySecondText = 0x1116;
constexpr unsigned kReplaySlots[] = {
    0x1100,0x1101,0x1102,0x1103,0x1104,0x1105,0x1106,0x1107,0x1108,0x1110,0x1111,0x1112,0x1113,0x1115,0x1116 };
bool ReplaySlot(unsigned slot) { return std::find(std::begin(kReplaySlots), std::end(kReplaySlots), slot) != std::end(kReplaySlots); }
unsigned ReplayType(unsigned slot) {
    return slot == kReplayRoot ? 0x993B34 : slot <= 0x1104 ? 0x993ABC : slot == kReplayStatus ? 0x95CABC :
        slot <= 0x1107 ? 0x95CA30 : slot == kReplayVision ? 0x95C358 : slot == kReplayBackground ? 0x95CDC4 : 0x95CE00;
}
constexpr unsigned kInventoryCover = 0x1000, kInventoryTexture = 0x1001;
std::unordered_map<unsigned, LayoutRecord> g_layout;
uint64_t g_infoNativeSerial = 0, g_uiListSerial = 0, g_mutationSerial = 0, g_tooltipMutationDelta = 0, g_tooltipGenDelta = 0;
inline bool DynamicTooltipMode() noexcept { return g_settings.InterfaceModification && g_settings.InterfaceTooltip && g_settings.InterfaceMouseTooltip; }
template <class F, class... Args> void LayoutCall(F fn, Args... args) {
    ++g_mutationSerial;
    struct Guard { Guard() { ++g_infoNativeSerial; ++g_uiListSerial; } ~Guard() { ++g_infoNativeSerial; ++g_uiListSerial; } } g;
    fn(args...);
}
unsigned g_infoFontCalls = 0; bool g_infoDeferredRestore = false, g_infoDeferredSuspend = false;
bool InfoLayoutCurrent(const LayoutRecord&, bool allowPass = true);
void DiscardInfoFonts(); void RestoreInfoFont(const LayoutRecord&); bool RetireInfoFonts(uintptr_t); void DrainInfoRestore();
void ClearLayoutRecords() { DiscardInfoFonts(); g_layout.clear(); }
struct UpgradeBinding {
    unsigned slot = 0, index = 0, count = 0;
    WfeSourceUpgradedLayoutPlan::Element element = WfeSourceUpgradedLayoutPlan::Element::Count;
    int resourceFont = -1;
} g_upgradeBinding;
struct ResourceList; const ResourceList* g_upgradeResources = nullptr;
struct PointerApi {
    HWND (*window)() = WfeSourceWindow::GameWindow;
    decltype(&GetCursorPos) cursor = GetCursorPos; decltype(&ScreenToClient) client = ScreenToClient;
    decltype(&GetClientRect) rect = GetClientRect; decltype(&GetForegroundWindow) foreground = GetForegroundWindow;
    decltype(&IsIconic) iconic = IsIconic;
} g_pointer;
Flags g_heroState = nullptr; bool g_heroUpdating = false;
struct HeroCall { uintptr_t ui = 0, grid = 0, button = 0, sprite = 0; bool retired = false; } g_heroCall;
std::array<BoardUpdate, 2> g_boardUpdates{}; bool g_boardUpdating = false;
struct BoardCall { uintptr_t ui = 0, object = 0, body = 0; bool retired = false; } g_boardCall;

uintptr_t Img(DWORD rva) noexcept { return g_image.Address(rva); }
bool IsVt(uintptr_t obj, DWORD rva) noexcept { return Game::IsVt(g_image, obj, rva); }
bool IsVtPair(uintptr_t obj, DWORD vt, DWORD bodyVt) noexcept { return IsVt(obj, vt) && Game::Ptr(obj, 0xB4) == Img(bodyVt); }
bool IsFrameType(const Record& r, DWORD vt, DWORD bodyVt) noexcept { return r.frame && r.vtable == Img(vt) && r.bodyVtable == Img(bodyVt); }
LayoutRecord& Slot(unsigned slot) { return g_layout.find(slot)->second; }
bool Owner() { return g_initialized && g_thread && g_host.thread() == g_thread; }
bool Root(uintptr_t ui) { return Game::IsGameUiRoot(g_image, ui, 0x42B); }
bool ValidPtr(uintptr_t p) noexcept { return p >= 0x10000u && (p & 3u) == 0u; }
bool LiveUi(uintptr_t ui = 0) { return Owner() && g_active && !g_hidden && g_host.inGame() && (!ui || (g_host.ui() == ui && Root(ui))); }
bool LayoutBusy(bool checkPulse = true, bool checkBoard = true, bool checkHero = false) noexcept {
    return g_busy || (checkPulse && g_pulsing) || g_restoringPolicy || g_restoringLayout ||
        g_upgradeWriting || g_upgradeControlling || (checkBoard && g_boardUpdating) || (checkHero && g_heroUpdating);
}
bool InImage(uintptr_t v, size_t len = 1) { return v >= g_image.base && v - g_image.base <= g_image.size && len <= g_image.size - (v - g_image.base); }
struct CodeCache { uintptr_t base = 0; size_t size = 0; std::array<uintptr_t, 16> entries{}; size_t count = 0; } g_codeCache;
bool Code(uintptr_t value) {
    if (!InImage(value)) return false;
    if (g_codeCache.base != g_image.base || g_codeCache.size != g_image.size) g_codeCache = { g_image.base, g_image.size };
    for (size_t i = 0; i < g_codeCache.count; ++i) if (g_codeCache.entries[i] == value) return true;
    if (!Memory::Range(value, 1, Memory::Executable)) return false;
    if (g_codeCache.count < g_codeCache.entries.size()) g_codeCache.entries[g_codeCache.count++] = value;
    return true;
}
bool Identity(const Record& r) {
    if (r.region && (!r.regionParent || Game::Ptr(r.object, 0x74) != r.regionParent ||
        !Game::ProbeU32(r.regionParent, 0x94) || Game::Ptr(r.regionParent, 0) != r.regionParentVtable || Game::U32(r.regionParent, 4) != 9)) return false;
    return r.body && Game::ProbeU32(r.body, 0x5C) && Game::Ptr(r.body, 0) == r.bodyVtable &&
        Game::U32(r.body, 4) == 9 && Game::Ptr(r.object, 0) == r.vtable;
}
bool Current(const Record& r) {
    const auto found = g_records.find(r.body);
    return found != g_records.end() && found->second.generation == r.generation && g_ui == g_host.ui() && Root(g_ui) && Identity(r);
}
bool ReadPoints(uintptr_t body, Anchors& result) { return LayoutCommon::ReadPoints(g_image, body, result); }
bool References(const Anchors& values) { return LayoutCommon::ReferencesValid(values); }
template <class Safe> bool WriteLayout(const Record& r, const Anchors& points, Safe safe) {
    if (!safe()) return false;
    ++g_mutationSerial; ++g_uiListSerial; g_api.clear(r.body, 0); ++g_uiListSerial;
    for (uint32_t i = 0; i < points.size(); ++i) {
        if (!safe()) return false;
        const auto& a = points[i]; if (!a.present) continue;
        ++g_uiListSerial;
        if (a.absolute) g_api.absolute(r.body, i, a.x, a.y, 0);
        else g_api.point(r.body, i, a.relative, a.point, a.x, a.y, 0);
        ++g_uiListSerial;
    }
    if (!safe()) return false;
    ++g_uiListSerial; g_api.refresh(r.body, 0); ++g_uiListSerial;
    return safe();
}
bool WritePoints(const Record& r, const Anchors& points, bool restoring = false) {
    const auto epoch = g_layoutEpoch;
    return WriteLayout(r, points, [&] {
        return epoch == g_layoutEpoch && Current(r) && References(points) && (!restoring || !g_records.find(r.body)->second.referencesRetired);
    });
}
bool Visible(const Record& r, bool& visible) {
    uint32_t value = 0;
    if (r.region) { if (!Game::Read(r.object, 0x7C, value)) return false; visible = (value & 1u) != 0; return true; }
    if (r.frame) { if (!Game::Read(r.object, 0xB0, value)) return false; visible = !(value & 1u); return true; }
    if (!Game::Read(r.body, 0x94, value) || value > 1) return false; visible = value != 0; return true;
}
#include "AssistSourceInterfaceLayout.h"
#include "AssistSourceUpgradedLayoutAdapter.inl"
#include "AssistSourceUpgradedVisualAdapter.inl"
#include "AssistSourceInfoAdapter.inl"

std::atomic<bool> g_steadyValid{ false }; std::atomic<uint64_t> g_foreignRetireEpoch{ 0 };
uint64_t g_seenForeignRetireEpoch = 0, g_steadyFingerprint = 0, g_steadyHits = 0, g_fullPasses = 0;
DWORD g_steadyTick = 0; constexpr DWORD kSteadyPulseTtlMs = 1000u;
inline void InvalidateSteadyPulse() noexcept { g_steadyValid.store(false, std::memory_order_release); }

bool CommitLayoutPoints(LayoutRecord& r, unsigned slot, const Anchors& wanted) {
    r.frame.written = wanted; r.frame.pointsOwned = r.frame.writingPoints = true; g_layout[slot] = r;
    if (!WritePolicyLayout(r, wanted) || !LayoutCurrent(r)) return false;
    Anchors current{};
    if (!ReadPoints(r.frame.body, current)) return true;
    auto& updated = Slot(slot); updated.frame.writingPoints = false;
    if (!(current == wanted)) { updated.blocked = true; updated.frame.pointsOwned = false; }
    return true;
}
void LayoutSlotSpec(unsigned slot, DWORD& vt, DWORD& bodyVt) {
    if (ReplaySlot(slot)) { vt = ReplayType(slot); bodyVt = slot == kReplayVision ? 0x95C46C : 0; return; }
    if (slot >= 0x10000) { vt = 0x98F6A8; bodyVt = 0; return; }
    static constexpr struct { unsigned slot; DWORD vt, body; } kTable[] = {
        {0x3A8,0x99293C,0x992A24}, {0x3AC,0x99532C,0x995414}, {kInventoryTexture,0x95CDC4,0},
        {0x3C8,0x990030,0}, {0x3BC,0x98DCD0,0x98DDB8}, {0x3F4,0x9922FC,0x992424}, {0x1CC,0x98F364,0}, {0x3C4,0x99197C,0} };
    for (const auto& e : kTable) if (e.slot == slot) { vt = e.vt; bodyVt = e.body; return; }
    vt = 0x95C9A4; bodyVt = 0;
}
void ApplySingleLayoutSlot(unsigned slot, bool steadyTooltip, uint64_t epoch, uint64_t upgradeEpoch) {
    const auto object = LayoutObject(g_layoutUi, slot);
    DWORD expVt = 0, expBody = 0; LayoutSlotSpec(slot, expVt, expBody);
    auto frame = Describe(object, slot == 0x3BC);
    if (!frame.body || (slot != kInventoryCover && (frame.vtable != Img(expVt) ||
        frame.frame != (expBody != 0) || (frame.frame && frame.bodyVtable != Img(expBody))))) { g_layout.erase(slot); return; }
    auto found = g_layout.find(slot); LayoutRecord r;
    if (found == g_layout.end() || found->second.frame.object != object || !Identity(found->second.frame)) {
        frame.generation = ++g_generation; r = { frame, slot, false };
        if (ReplaySlot(slot)) {
            if (!(r.parent = ReplayParent(g_layoutUi, slot))) return;
            r.parentBody = Describe(r.parent).body; r.parentVtable = Game::Ptr(r.parent, 0); r.ancestor = ReplayRoot(g_layoutUi);
        } else if (slot == kInventoryCover || slot == kInventoryTexture) {
            r.parent = CoverParent(g_layoutUi); r.parentBody = slot == kInventoryCover ? Describe(r.parent).body : r.parent;
        } else if (slot >= 0x10000) {
            r.parent = r.parentBody = InventoryParent(g_layoutUi); r.ancestor = CoverParent(g_layoutUi);
            if (!r.parent || !r.ancestor) return;
        } else if (slot == 0x3C4 && !(r.parent = InfoConsole(g_layoutUi))) return;
        g_layout[slot] = r;
    } else r = found->second;
    if ((!steadyTooltip && !ApplyWidth(r)) || r.blocked || !LayoutCurrent(r) || r.frame.referencesRetired) return;
    Anchors current{}, wanted{};
    if (!ReadPoints(r.frame.body, current)) return;
    if (r.frame.pointsOwned && !(current == r.frame.written)) { r.blocked = true; r.frame.pointsOwned = false; g_layout[slot] = r; return; }
    const bool desiredOk = DesiredLayout(r, wanted);
    const auto steadyLive = [&] { return LiveUi(g_layoutUi) && epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch; };
    if (steadyTooltip && !steadyLive()) { InvalidateSteadyPulse(); return; }
    if (!desiredOk || !LayoutCurrent(r) || !g_active || g_hidden || current == wanted) return;
    if (!CommitLayoutPoints(r, slot, wanted)) {
        if (steadyTooltip && !steadyLive()) InvalidateSteadyPulse();
        else if (slot >= 0x10000 && !LayoutCurrent(r))
            if (const auto stale = g_layout.find(slot); stale != g_layout.end() && stale->second.frame.generation == r.frame.generation) g_layout.erase(stale);
    }
}
void RebindReplayLayout() {
    static std::vector<LayoutRecord> records; records.clear();
    LayoutCommon::EraseMatching(g_layout, [&](const auto& p) { if (!ReplaySlot(p.first)) return false; records.push_back(p.second); return true; });
    for (const auto slot : kReplaySlots) {
        const auto obj = ReplayObject(g_layoutUi, slot), parent = ReplayParent(g_layoutUi, slot), pvt = Game::Ptr(parent, 0), root = ReplayRoot(g_layoutUi);
        for (auto r : records) if (r.frame.object == obj && Identity(r.frame) && r.parent == parent && r.parentVtable == pvt && r.ancestor == root) {
            r.slot = slot; g_layout[slot] = r; break;
        }
    }
}
void ApplyLayout(bool boardsOnly = false, bool compressed = false) {
    ++g_uiListSerial;
    if (!g_settings.InterfaceModification) { RestoreLayout(); return; }
    if (!g_active || g_hidden || !g_host.inGame()) return;
    const auto ui = g_host.ui();
    if (ui != g_layoutUi || !Root(ui)) { ClearLayoutRecords(); g_layoutUi = Root(ui) ? ui : 0; }
    if (!g_layoutUi) return;
    const auto epoch = g_layoutEpoch; const bool dynamicTooltip = !boardsOnly && DynamicTooltipMode();
    static std::vector<unsigned> slots; slots.clear();
    if (compressed) slots.assign({ 0x3BCu, 0x1CCu, kInventoryCover });
    else if (!boardsOnly) slots.assign({ 0x3BCu,0x408u,0x40Cu,0x410u,0x414u,0x418u,0x3F4u,0x1CCu,0x3C4u,kInventoryCover,0x3C8u,kInventoryTexture });
    slots.push_back(0x3AC); slots.push_back(0x3A8);
    if (!boardsOnly && (Game::U32(ReplayRoot(ui), 0x94) == 1 || std::any_of(g_layout.begin(), g_layout.end(), [](const auto& r) { return ReplaySlot(r.first); }))) {
        RebindReplayLayout(); slots.insert(slots.end(), std::begin(kReplaySlots), std::end(kReplaySlots));
    }
    const auto& items = InventoryItems(g_layoutUi);
    if (items.valid && !boardsOnly && !compressed) {
        for (const auto button : items.buttons) slots.push_back(static_cast<unsigned>(button));
        LayoutCommon::EraseMatching(g_layout, [&](const auto& p) {
            return p.first >= 0x10000 && p.second.parent == items.parent && p.second.ancestor == CoverParent(ui) &&
                p.second.frame.vtable == Img(0x98F6A8) && !p.second.information.ui && !Contains(items.buttons, uintptr_t(p.first));
        });
    }
    for (const auto slot : slots) {
        if (epoch != g_layoutEpoch || !LiveUi(g_layoutUi)) return;
        struct TooltipDeltaGuard {
            bool active; uint64_t mutBefore, genBefore;
            TooltipDeltaGuard(bool a) noexcept : active(a), mutBefore(g_mutationSerial), genBefore(g_generation) {}
            ~TooltipDeltaGuard() noexcept { if (active) { g_tooltipMutationDelta += g_mutationSerial - mutBefore; g_tooltipGenDelta += g_generation - genBefore; } }
        } tooltipDelta(slot == 0x1CCu && dynamicTooltip);
        ApplySingleLayoutSlot(slot, false, epoch, g_upgradeEpoch);
    }
}
#include "AssistSourceUpgradedController.inl"

bool DispatchLayouts() {
    const bool compressed = g_settings.InterfaceModification && g_settings.InterfaceUpgraded;
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch; const auto ui = g_host.ui();
    const auto current = [&] { return LiveUi(ui) && epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch; };
    if (g_upgradedActive != compressed) { ++g_mutationSerial; RestoreLayout(); if (!current()) return false; g_upgradedActive = compressed; }
    ApplyLayout(false, compressed);
    if (!compressed || !current()) return !compressed && current();
    const auto enabled = [&] { return current() && g_settings.InterfaceModification && g_settings.InterfaceUpgraded; };
    int aspect = 0;
    if (!WfeSourceAspectRatio::Read(g_settings, aspect, enabled, g_aspectHost) || !enabled() ||
        ApplyNativeUpgradedInterface(aspect, true, true).stopped || !enabled()) return false;
    const auto applyInfo = [&](InfoBindings::Panel p) {
        const auto res = ApplyNativeUpgradedInfo(p, aspect, true, true);
        return !res.stopped && res.applied == res.discovered;
    };
    if (!applyInfo(InfoBindings::Panel::Count) || !enabled()) return false;
    const uint32_t visibleMask = InfoBindings::VisiblePanelsMask(g_image, ui);
    for (unsigned i = 0; i < unsigned(InfoBindings::Panel::Count); ++i)
        if (!enabled() || ((visibleMask & (1u << i)) && !applyInfo(InfoBindings::Panel(i)))) return false;
    return enabled();
}
bool HeroMember(uintptr_t ui, uintptr_t grid, uintptr_t button) {
    if (!Root(ui) || Game::Ptr(ui, 0x3DC) != grid || !IsVt(grid, 0x990ED8) || !IsVt(button, 0x990E44) ||
        !Game::ProbeU32(button, 0x1D8) || Game::U32(button, 4) != 9 || Game::Ptr(button, 0x6C) != grid) return false;
    const auto rows = Game::U32(grid, 0x124), cols = Game::U32(grid, 0x128); const auto vecs = Game::Ptr(grid, 0x154);
    if (!rows || rows > 32 || !cols || cols > 32 || rows * cols > 256 || !vecs || !Game::ProbeU32(vecs, (rows - 1) * 0x10 + 0xC)) return false;
    for (unsigned i = 0; i < rows; ++i) {
        const auto row = vecs + i * 0x10, entries = Game::Ptr(row, 8); const auto count = Game::U32(row, 4);
        if (!count || count > 32 || !entries || !Game::ProbeU32(entries, (count - 1) * sizeof(uintptr_t))) continue;
        for (unsigned j = 0; j < cols && j < count; ++j) if (Game::Ptr(entries, j * sizeof(uintptr_t)) == button) return true;
    }
    return false;
}
bool HeroPolicyHidden(uintptr_t ui) {
    if (!Owner() || !g_active || !g_host.inGame() || ui != g_host.ui()) return false;
    if (g_hidden) return ui == g_ui && Root(ui);
    if (!g_settings.InterfaceModification || g_settings.InterfaceHeroBar) return false;
    const auto found = g_policy.find(0x3DC); bool visible = true;
    return found != g_policy.end() && !found->second.blocked && PolicyCurrent(found->second) && Visible(found->second.frame, visible) && !visible;
}
void __fastcall HeroStateHook(uintptr_t button, uintptr_t, uint32_t state) {
    if (!g_heroState) return;
    if (!Owner() || g_heroUpdating) { g_heroState(button, state); return; }
    struct Guard { Guard() { g_heroUpdating = true; g_heroCall = {}; } ~Guard() { g_heroCall = {}; g_heroUpdating = false; } } guard;
    const auto ui = g_host.ui(), grid = Game::Ptr(ui, 0x3DC);
    if (HeroMember(ui, grid, button)) g_heroCall = { ui, grid, button, Game::Ptr(button, 0x1D8), false };
    g_heroState(button, state);
    const auto call = g_heroCall;
    if (call.retired || !call.sprite || !HeroPolicyHidden(call.ui) || !HeroMember(call.ui, call.grid, call.button) || Game::Ptr(call.button, 0x1D8) != call.sprite) return;
    const auto frame = Describe(call.sprite); bool visible = false;
    if (IsFrameType(frame, 0x95A8A4, 0x95A994) && Visible(frame, visible) && visible) g_host.visibility(frame.hide, frame.object);
}
bool InstallHeroHook() { return Hooks::AttachOne(g_heroState, HeroStateHook); }
void UpdateMouseTooltipSlot(uintptr_t ui, uint64_t epoch, uint64_t upgradeEpoch) {
    if (!LiveUi(ui) || !DynamicTooltipMode() || epoch != g_layoutEpoch || upgradeEpoch != g_upgradeEpoch) return;
    if (g_layoutUi != ui) { InvalidateSteadyPulse(); return; }
    ApplySingleLayoutSlot(0x1CCu, true, epoch, upgradeEpoch);
}
void MixU32s(Game::FnvHasher& h, uintptr_t base, std::initializer_list<unsigned> offs) { for (unsigned o : offs) h.Mix(Game::U32(base, o)); }
void MixList(Game::FnvHasher& h, uintptr_t owner, unsigned maxNodes) {
    if (!owner) return;
    const auto sentinel = ~Memory::Add(owner, 0xD4); auto node = Game::Ptr(owner, 0xD8);
    for (unsigned i = 0; i < maxNodes && ValidListNode(node, sentinel); ++i) { h.MixAll(node, Game::Ptr(node, 8)); node = Game::Ptr(node, 4); }
}
void MixGridCells(Game::FnvHasher& h, uintptr_t grid, bool heroDetails) {
    const auto rows = Game::U32(grid, 0x124), cols = Game::U32(grid, 0x128); const auto headers = Game::Ptr(grid, 0x154);
    h.MixAll(rows, cols); if (heroDetails) h.Mix(headers);
    if (!ValidPtr(headers) || (heroDetails && (rows > 32u || cols > 32u))) return;
    for (unsigned r = 0; r < rows && r < 16u; ++r) {
        const auto cnt = Game::U32(headers, r * 0x10u + 4u); const auto data = Game::Ptr(headers, r * 0x10u + 8u); h.Mix(cnt);
        if (!ValidPtr(data)) continue;
        for (unsigned c = 0; c < cnt && c < cols && c < 32u; ++c) {
            const auto btn = Game::Ptr(data, c * 4u); h.Mix(btn);
            if (heroDetails && ValidPtr(btn)) MixU32s(h, btn, { 0x1CCu, 0x1D0u });
        }
    }
}
uint64_t ComputePulseFingerprint(uintptr_t ui, int aspect, bool compressed) {
    Game::FnvHasher h; const auto& s = g_settings; const bool dynTip = DynamicTooltipMode();
    static constexpr bool WfeSettings::* kFlags[] = {
        &WfeSettings::InterfaceModification, &WfeSettings::InterfaceUpgraded, &WfeSettings::InterfaceUpperMenuBar, &WfeSettings::InterfaceResourceBar,
        &WfeSettings::InterfaceMinimap, &WfeSettings::InterfacePeonBar, &WfeSettings::InterfaceTimeOfDay, &WfeSettings::InterfaceHeroBar,
        &WfeSettings::InterfaceMinimapButtons, &WfeSettings::InterfacePortrait, &WfeSettings::InterfaceTooltip, &WfeSettings::InterfaceMouseTooltip,
        &WfeSettings::InterfaceConsole, &WfeSettings::InterfaceInventoryCover, &WfeSettings::InterfaceBlackBars, &WfeSettings::InterfaceInfoBar,
        &WfeSettings::InterfaceAbilityBar, &WfeSettings::InterfaceItemBar, &WfeSettings::InterfaceLeaderboard, &WfeSettings::InterfaceMultiboard,
        &WfeSettings::InterfaceReplayPanel, &WfeSettings::InterfaceAllyAbilityBar, &WfeSettings::InterfaceAutoAspectRatio };
    uint32_t flags = (g_upgradedActive ? 1u << 23 : 0u) | (compressed ? 1u << 24 : 0u);
    for (unsigned i = 0; i < std::size(kFlags); ++i) if (s.*kFlags[i]) flags |= 1u << i;
    h.MixAll(flags, uint32_t(s.InterfaceAspectRatio), uint32_t(aspect), ui, g_layoutUi, g_layoutEpoch, g_upgradeEpoch,
        g_policy.size(), g_layout.size() - (dynTip && g_layout.count(0x1CCu) ? 1u : 0u), g_infoFonts.size());
    MixU32s(h, ui, { 0x16Cu,0x1ACu,0x1CCu,0x39Cu,0x3A0u,0x3A8u,0x3ACu,0x3B0u,0x3BCu,0x3C0u,0x3C4u,0x3C8u,0x3CCu,0x3D0u,
        0x3DCu,0x3E0u,0x3E4u,0x3E8u,0x3F4u,0x3F8u,0x3FCu,0x408u,0x40Cu,0x410u,0x414u,0x418u,0x428u });
    if (const auto multi = Game::Ptr(ui, 0x3AC)) MixU32s(h, multi, { 0x1B8u, 0x198u, 0x1A4u });
    uint64_t px = 0, ps = 0, lx = 0, ls = 0;
    for (const auto& [slot, r] : g_policy) {
        Game::FnvHasher eh; bool vis = false;
        eh.MixAll(slot, r.frame.object, Game::Ptr(r.frame.object, 0), Visible(r.frame, vis) ? (vis ? 2u : 1u) : 0u);
        if (!r.frame.region && !r.frame.frame) eh.MixAll(Game::U32(r.frame.body, 0x90), Game::Ptr(r.frame.object, 0x6C));
        else if (r.frame.region) eh.Mix(Game::Ptr(r.frame.object, 0x74));
        px ^= eh.hash; ps += eh.hash;
    }
    h.MixAll(px, ps);
    for (const auto& [slot, r] : g_layout) {
        if (dynTip && slot == 0x1CCu) continue;
        Game::FnvHasher eh; const auto objVt = Game::Ptr(r.frame.object, 0);
        eh.MixAll(slot, r.frame.object, r.frame.body, objVt, Game::Ptr(r.frame.body, 0));
        MixU32s(eh, r.frame.body, { 4u, 0x58u, 0x5Cu, 0x60u });
        for (unsigned a = 0; a < 9; ++a) {
            const auto pt = Game::Ptr(r.frame.body, 8 + a * 4);
            if (!pt) { eh.Mix(0u); continue; }
            const auto pvt = Game::Ptr(pt, 0); eh.MixAll(1u, pvt);
            if (pvt == Img(0x95D45C)) MixU32s(eh, pt, { 4u, 8u });
            else if (pvt == Img(0x95D470)) MixU32s(eh, pt, { 4u, 8u, 0xCu, 0x10u }); else eh.Mix(pt);
        }
        if (objVt == Img(0x994620)) eh.Mix(Game::U32(r.frame.object, 0x174));
        else if (Sig::VtableIn(g_image, objVt, { 0x98F6A8, 0x990E44 })) {
            const auto sp = Game::Ptr(r.frame.object, objVt == Img(0x990E44) ? 0x1D8u : 0x1A8u), cv = Game::Ptr(r.frame.object, 0x194);
            eh.Mix(sp); if (ValidPtr(sp)) eh.Mix(Game::U32(sp, 0x174));
            eh.Mix(cv); if (ValidPtr(cv)) eh.Mix(Game::U32(cv, 0x58));
        }
        if (r.model.owned && r.model.target.matrix) eh.Mix(Game::U32(r.model.target.matrix, 0));
        if (r.cover.owned && r.cover.frame.body) eh.Mix(Game::U32(r.cover.frame.body, 0x58));
        lx ^= eh.hash; ls += eh.hash;
    }
    h.MixAll(lx, ls); MixList(h, Game::Ptr(ui, 0x428), 12);
    if (const auto replay = ReplayRoot(ui); (h.Mix(replay), replay)) {
        h.Mix(Game::U32(replay, 0x94)); MixList(h, replay, 8);
        const auto status = Game::Ptr(replay, 0x130), innerChild = status ? Game::Ptr(status, 0x120) : 0u;
        MixList(h, status && ValidListNode(innerChild, ~Memory::Add(status, 0x11C)) ? Game::Ptr(innerChild, 8) : 0u, 8);
    }
    if (compressed) {
        const auto heroGrid = Game::Ptr(ui, 0x3DC), info = Game::Ptr(ui, 0x3C4);
        h.Mix(heroGrid); if (ValidPtr(heroGrid) && IsVt(heroGrid, 0x990ED8)) MixGridCells(h, heroGrid, true);
        h.Mix(info);
        for (unsigned i = 0; i < 6; ++i) {
            const auto panel = Game::Ptr(info, 0x130 + i * 4), shown = panel ? Game::U32(panel, 0x94) : 0u;
            h.MixAll(panel, shown); if (!panel || shown != 1u) continue;
            if (i == unsigned(InfoBindings::Panel::Group) || i == unsigned(InfoBindings::Panel::Building)) {
                const auto grid = Game::Ptr(panel, i == unsigned(InfoBindings::Panel::Group) ? 0x130 : 0x140);
                h.Mix(grid); MixGridCells(h, grid, false);
            } else if (i == unsigned(InfoBindings::Panel::Cargo)) {
                const auto grid = Game::Ptr(panel, 0x130), btns = Game::Ptr(grid, 0x13C); const auto cnt = Game::U32(grid, 0x138);
                h.MixAll(grid, cnt); MixU32s(h, grid, { 0x148u, 0x154u, 0x158u });
                for (unsigned c = 0; c < cnt && c < 32 && btns; ++c) {
                    const auto btn = Game::Ptr(btns, c * 4); h.Mix(btn); if (!btn) break;
                    const auto pt = Game::Ptr(btn, 8); h.Mix(pt ? Game::U32(pt, 0x10) : 0u);
                }
            } else if (i == unsigned(InfoBindings::Panel::Item) || i == unsigned(InfoBindings::Panel::Destructable)) {
                h.Mix(Game::Ptr(panel, 0x128)); if (i == unsigned(InfoBindings::Panel::Item)) h.Mix(Game::Ptr(panel, 0x12C));
            }
        }
        for (const auto& entry : g_infoFonts) if (const auto f = g_layout.find(entry.first); f != g_layout.end()) {
            const auto obj = f->second.frame.object, hFont = Game::Ptr(obj, 0x8C);
            h.MixAll(obj, hFont, Game::Ptr(hFont, 0), Game::U32(obj, 0x90));
        }
    }
    return h.hash;
}
void Retire(uintptr_t body) {
    // Foreign threads must never touch owner-thread containers or non-atomic globals.
    if (!Owner()) { g_foreignRetireEpoch.fetch_add(1u, std::memory_order_release); InvalidateSteadyPulse(); return; }
    WfeSourceAllyAbilities::Retire(body);
    const bool inActivePass = LayoutBusy(true, true, true) || g_infoPass != nullptr || g_upgradeResources != nullptr;
    if (!inActivePass && !g_layoutUi && !g_policyUi && !g_ui && g_layout.empty() && g_policy.empty() && g_records.empty() && g_infoFonts.empty()) {
        WfeSourceCursor::Retire(body); DrainInfoRestore(); return;
    }
    bool touched = inActivePass;
    const auto layoutBody = Memory::Add(g_layoutUi, 0xB4), policyBody = Memory::Add(g_policyUi, 0xB4), uiBody = Memory::Add(g_ui, 0xB4);
    if (body == layoutBody || body == policyBody || body == uiBody ||
        (g_layoutUi && (body == CoverParent(g_layoutUi) || body == InventoryParent(g_layoutUi) || body == InfoConsole(g_layoutUi))) ||
        (g_policyUi && body == InfoConsole(g_policyUi))) { ++g_layoutEpoch; touched = true; }
    const bool replayRetired = (g_layoutUi && (body == ReplayRoot(g_layoutUi) || body == Game::Ptr(g_layoutUi, 0x3C8))) ||
        (g_policyUi && (body == ReplayRoot(g_policyUi) || body == Game::Ptr(g_policyUi, 0x3C8))) ||
        std::any_of(g_layout.begin(), g_layout.end(), [&](const auto& p) {
            return ReplaySlot(p.first) && (p.second.frame.body == body || p.second.parentBody == body || p.second.ancestor == body); }) ||
        std::any_of(g_policy.begin(), g_policy.end(), [&](const auto& p) {
            return ReplaySlot(p.first) && (p.second.frame.body == body || p.second.node == body || p.second.container == body); });
    if (replayRetired) { ++g_layoutEpoch; touched = true; }
    if (g_boardUpdating) { g_boardCall.retired = true; touched = true; }
    if (g_heroUpdating) {
        const auto& h = g_heroCall;
        if (body == h.button || body == h.grid || body == Memory::Add(h.sprite, 0xB4) || body == Memory::Add(h.ui, 0xB4))
            { g_heroCall.retired = true; touched = true; }
    }
    WfeSourceCursor::Retire(body);
    touched |= RetireInfoFonts(body);
    if (body == layoutBody) { ClearLayoutRecords(); g_layoutUi = 0; touched = true; }
    else touched |= LayoutCommon::EraseMatching(g_layout, [&](const auto& p) {
        return p.second.frame.body == body || p.second.parentBody == body || p.second.ancestor == body ||
            p.second.frame.regionParent == body || p.second.information.ancestors.contains(body);
    });
    for (auto& [_, l] : g_layout) {
        if (l.model.target.sprite == body || Memory::Add(l.model.target.sprite, 0xB4) == body) { l.model = {}; touched = true; }
        if (l.cover.frame.body == body) { l.cover = {}; touched = true; }
        if (LayoutCommon::ReferencesContain(l.frame.original, body) || LayoutCommon::ReferencesContain(l.frame.written, body))
            { l.frame.referencesRetired = true; touched = true; }
    }
    if (body == policyBody) { g_policy.clear(); g_policyUi = 0; touched = true; }
    else touched |= LayoutCommon::EraseMatching(g_policy, [&](const auto& p) {
        return p.second.frame.body == body || p.second.container == body || p.second.frame.regionParent == body || (ReplaySlot(p.first) && p.second.node == body);
    });
    if (body == uiBody) {
        g_records.clear(); g_ui = 0; g_hidden = false; InvalidateSteadyPulse(); ++g_uiListSerial; ++g_upgradeEpoch; DrainInfoRestore(); return;
    }
    touched |= (g_records.erase(body) > 0u) | LayoutCommon::EraseMatching(g_records, [&](const auto& p) { return p.second.regionParent == body; });
    for (auto& [_, r] : g_records) if (LayoutCommon::ReferencesContain(r.original, body)) { r.referencesRetired = true; touched = true; }
    if (touched) { InvalidateSteadyPulse(); ++g_uiListSerial; ++g_upgradeEpoch; }
    DrainInfoRestore();
}
void RestoreAll() {
    if (g_busy) return;
    Hooks::ScopedFlag guard(g_busy); const auto epoch = g_layoutEpoch; g_hidden = false;
    for (const auto& r : CopyValues(g_records)) {
        if (epoch != g_layoutEpoch) break;
        if (!Current(r)) continue;
        Anchors current{};
        if (r.pointsOwned && !r.referencesRetired && ReadPoints(r.body, current) &&
            (r.writingPoints || current == r.written) && References(r.original)) WritePoints(r, r.original, true);
        bool visible = false;
        if (Current(r) && r.visibleOwned && r.originalVisible && Visible(r, visible) && !visible) g_host.visibility(r.show, r.object);
    }
    g_records.clear(); g_ui = 0;
}
void Apply(Record r) {
    if (const auto found = g_records.find(r.body); found == g_records.end()) { r.generation = ++g_generation; g_records.emplace(r.body, r); }
    else r = found->second;
    Anchors current{}; if (!Current(r) || !ReadPoints(r.body, current)) return;
    if (r.pointsOwned && !(current == r.written)) { r.original = current; r.referencesRetired = false; }
    Anchors wanted{}; const auto root = g_ui + 0xB4, vt = Game::Ptr(root, 0);
    if (r.world) { wanted[2] = { true,false,root,vt,2,0,0 }; wanted[6] = { true,false,root,vt,6,0,0 }; }
    else wanted[0] = { true,false,root,vt,0,2,2 };
    if (!(current == wanted)) {
        r.written = wanted; r.pointsOwned = r.writingPoints = true; g_records[r.body] = r;
        if (!WritePoints(r, wanted) || !ReadPoints(r.body, current) || !(current == wanted)) return;
    }
    if (!Current(r)) return;
    r.written = wanted; r.pointsOwned = true; r.writingPoints = false; g_records[r.body] = r;
    bool visible = false;
    if (!r.world && Visible(r, visible) && visible) {
        r.originalVisible = r.visibleOwned = true; g_records[r.body] = r;
        g_host.visibility(r.hide, r.object);
        if (Current(r) && Visible(r, visible) && !visible) { r.visibleOwned = true; g_records[r.body] = r; }
    }
}
void BoardHook(size_t index, uintptr_t ui, uintptr_t object) {
    const auto original = g_boardUpdates[index]; if (!original) return;
    if (!Owner() || g_boardUpdating) { original(ui, object); return; }
    const auto frame = Describe(object);
    if (!g_active || ui != g_host.ui() || !Root(ui) || !g_host.inGame() ||
        (object && !IsFrameType(frame, index ? 0x99532C : 0x99293C, index ? 0x995414 : 0x992A24))) {
        InvalidateSteadyPulse(); original(ui, object); return;
    }
    struct Guard {
        Guard(uintptr_t u, uintptr_t o, uintptr_t b) { g_boardUpdating = true; g_boardCall = { u, o, b, false }; }
        ~Guard() { g_boardCall = {}; g_boardUpdating = false; }
    } guard(ui, object, frame.body);
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch;
    original(ui, object);
    if (g_boardCall.retired || epoch != g_layoutEpoch || !g_active || ui != g_host.ui() || !Root(ui) || !g_host.inGame() ||
        Game::Ptr(ui, index ? 0x3AC : 0x3A8) != object) { InvalidateSteadyPulse(); return; }
    const bool mutating = g_busy || g_pulsing || g_restoringPolicy || g_restoringLayout;
    for (const auto slot : { 0x3ACu, 0x3A8u }) {
        if (!index && slot == 0x3AC) continue;
        const auto board = BoardObject(ui, slot); const auto current = Describe(board); bool visible = false;
        if (!board || !Visible(current, visible)) { g_layout.erase(slot); g_policy.erase(slot); continue; }
        if (slot == 0x3A8 || !Game::U32(ui, 0x3B0, 2)) g_layout.erase(slot);
        if (const auto p = g_policy.find(slot); p != g_policy.end() && p->second.frame.object == board && Identity(p->second.frame)) {
            p->second.generation = ++g_generation; p->second.original = p->second.written = visible; p->second.owned = false;
        }
        if (const auto h = g_records.find(current.body); h != g_records.end() && h->second.object == board && Identity(h->second)) {
            h->second.originalVisible = visible; h->second.visibleOwned = false; Anchors pts{};
            if (mutating && ReadPoints(current.body, pts)) {
                h->second.generation = ++g_generation; h->second.original = pts;
                h->second.pointsOwned = h->second.writingPoints = h->second.referencesRetired = false;
            }
        }
    }
    if (mutating) { InvalidateSteadyPulse(); return; }
    if (g_hidden) {
        InvalidateSteadyPulse();
        for (const auto slot : { 0x3ACu, 0x3A8u }) {
            if (epoch != g_layoutEpoch || !g_active || !g_hidden || ui != g_host.ui() || !Root(ui)) return;
            if (const auto board = BoardObject(ui, slot)) Apply(Describe(board));
        }
    } else if (g_settings.InterfaceModification) {
        ApplyPolicy(true); if (epoch == g_layoutEpoch && g_active && !g_hidden) ApplyLayout(true);
        if (g_boardCall.retired || epoch != g_layoutEpoch || upgradeEpoch != g_upgradeEpoch || !LiveUi(ui)) InvalidateSteadyPulse();
    } else InvalidateSteadyPulse();
}
void __fastcall LeaderboardHook(uintptr_t ui, uintptr_t, uintptr_t board) { BoardHook(0, ui, board); }
void __fastcall MultiboardHook(uintptr_t ui, uintptr_t, uintptr_t board) { BoardHook(1, ui, board); }
bool InstallBoardHooks() { return Hooks::AttachBatch({ Hooks::MakeEntry(g_boardUpdates[0], LeaderboardHook), Hooks::MakeEntry(g_boardUpdates[1], MultiboardHook) }); }
void ResetSession(bool entering) {
    if (!Owner()) return;
    InvalidateSteadyPulse();
    if (entering) WfeSourceAllyAbilities::Entered(); else WfeSourceAllyAbilities::Leaving();
    ++g_layoutEpoch; ++g_upgradeEpoch;
    if (g_boardUpdating) g_boardCall.retired = true;
    if (g_heroUpdating) g_heroCall.retired = true;
    if (!entering) { g_active = false; WfeSourceCursor::Leaving(); WfeSourceInterfaceControls::Leaving(); }
    RestoreAll(); RestorePolicy(); RestoreLayout(); g_upgradedActive = false;
    if (entering) { g_active = true; WfeSourceInterfaceControls::Entered(); }
}
const char* CheckFeatureSignatures(const GameImage& img, const WfeSettings& s, bool boards, bool hero, bool reload) {
    const char* const rErr = "Interface reload instructions changed";
    if (s.InterfaceModification) {
        if (!LayoutSignatures(img)) return reload ? rErr : "Source interface layout instructions do not match 1.27a";
        if (!BlackBarsSignatures(img)) return reload ? rErr : "Source black-bar viewport instructions do not match 1.27a";
        if (!InfoBarSignatures(img)) return reload ? rErr : "Source info-bar and console layout instructions do not match 1.27a";
        if (!CommandSignatures(img)) return reload ? rErr : "Source command and inventory layout instructions do not match 1.27a";
    }
    if ((boards || (reload && s.InterfaceModification)) && !PanelSignatures(img))
        return reload ? "Interface panel instructions changed" : "Source console and inventory-cover instructions do not match 1.27a";
    if (!reload && boards && !BoardSignatures(img)) return "Source leaderboard and multiboard instructions do not match 1.27a";
    if (!reload && boards && !ReplaySignatures(img)) return "Source replay-panel instructions do not match 1.27a";
    if (!reload && hero && !HeroHookSignatures(img)) return "Source hero-bar instructions do not match 1.27a";
    return nullptr;
}
const char* InstallOptionalHooks(const GameImage& img, bool boards, bool hero, bool reload) {
    const Game::ImageBinder at{ img };
    if (boards && !g_boardUpdates[0]) {
        if (reload && (!BoardSignatures(img) || !ReplaySignatures(img))) return "Interface board instructions changed";
        g_boardUpdates = { at[0x356900], at[0x356BF0] };
        if (reload) Hooks::OnRollback([] { g_boardUpdates = {}; });
        if (!InstallBoardHooks()) { if (!reload) g_initialized = false; return "Source board hook installation failed"; }
    }
    if (hero && !g_heroState) {
        if (reload && !HeroHookSignatures(img)) return "Interface hero instructions changed";
        g_heroState = at[0x3B2C90];
        if (reload) Hooks::OnRollback([] { g_heroState = nullptr; });
        if (!InstallHeroHook()) { if (!reload) g_initialized = false; return "Source hero-bar hook installation failed"; }
    }
    return nullptr;
}
auto DisplaySettings(const WfeSettings& s) {
    return std::tie(s.InterfaceAbilityBar, s.InterfaceAllyAbilityBar, s.InterfaceAspectRatio, s.InterfaceAutoAspectRatio, s.InterfaceBlackBars,
        s.InterfaceConsole, s.InterfaceHeroBar, s.InterfaceHeroOverheadTip, s.InterfaceInfoBar, s.InterfaceInventoryCover, s.InterfaceItemBar,
        s.InterfaceLeaderboard, s.InterfaceMinimap, s.InterfaceMinimapButtons, s.InterfaceModification, s.InterfaceMouseTooltip, s.InterfaceMultiboard,
        s.InterfacePeonBar, s.InterfacePortrait, s.InterfaceReplayPanel, s.InterfaceResourceBar, s.InterfaceSlimCursor, s.InterfaceTimeOfDay,
        s.InterfaceTooltip, s.InterfaceUpgraded, s.InterfaceUpperMenuBar, s.UtilityInterfaceKey);
}
void RollbackAll() {
    InvalidateSteadyPulse(); g_codeCache = {};
    if (WfeSourceLayoutLifetime::destroyed == Retire) WfeSourceLayoutLifetime::destroyed = nullptr;
    g_initialized = g_restoringPolicy = g_restoringLayout = g_upgradeWriting = g_upgradeControlling = false;
    g_upgradeRequireEnabled = g_upgradedActive = g_infoRequireUpgraded = g_infoDeferredRestore = g_infoDeferredSuspend = false;
    g_heroUpdating = g_boardUpdating = false;
    g_thread = 0; g_image = {}; g_api = {}; g_settings = {};
    g_policy.clear(); g_policyUi = 0; ClearLayoutRecords(); g_layoutUi = 0;
    g_layoutEpoch = g_upgradeEpoch = 0; g_infoPass = nullptr; g_infoMembers.clear();
    g_upgradeBinding = {}; g_heroState = nullptr; g_heroCall = {}; g_boardUpdates = {}; g_boardCall = {};
}
}
bool Hidden() { return Owner() && g_active && g_hidden; }
bool OwnsMultiboardUpdate(uintptr_t imageBase) {
    return g_initialized && g_image.base == imageBase && g_boardUpdates[1] &&
        Sig::Detoured(g_image, 0x356BF0, {0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0x57,0x8B,0x7D,8,0x8B,0x8E,0xAC,3,0,0},
            g_boardUpdates[1], MultiboardHook, 5);
}
void Entered() { ResetSession(true); }
void Leaving() { ResetSession(false); }
void Pulse() {
    if (g_reloadPending && CanReload()) {
        InvalidateSteadyPulse(); g_reloadPending = false;
        const bool active = g_active, hidden = g_hidden; const auto epoch = g_layoutEpoch; const auto ui = g_host.ui();
        if (g_layoutEpoch != epoch || g_active != active) return;
        Leaving();
        if (active && g_host.inGame() && g_host.ui() == ui && Root(ui)) { Entered(); if (hidden) Toggle(); }
    }
    if (!Owner() || !g_active || LayoutBusy(true, true, false)) return;
    if (const uint64_t foreign = Game::Load(g_foreignRetireEpoch); foreign != g_seenForeignRetireEpoch) {
        g_seenForeignRetireEpoch = foreign; InvalidateSteadyPulse(); ++g_layoutEpoch; ++g_uiListSerial; ++g_upgradeEpoch;
    }
    Hooks::ScopedFlag guard(g_pulsing);
    if (!g_hidden) {
        if (!g_host.inGame()) return;
        if (!g_settings.InterfaceModification && g_layout.empty() && g_policy.empty() &&
            g_records.empty() && g_infoFonts.empty() && !g_upgradedActive) {
            return;
        }
        const auto ui = g_host.ui(); const bool compressed = g_settings.InterfaceModification && g_settings.InterfaceUpgraded;
        int aspect = 0; bool aspectReady = !compressed;
        if (compressed && Root(ui)) {
            const auto allow = [&] { return LiveUi(ui) && g_settings.InterfaceModification && g_settings.InterfaceUpgraded; };
            aspectReady = WfeSourceAspectRatio::Read(g_settings, aspect, allow, g_aspectHost);
        }
        const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch; const bool dynamicTooltip = DynamicTooltipMode();
        if (Game::Load(g_steadyValid) && g_settings.InterfaceModification && aspectReady && Root(ui) &&
            static_cast<DWORD>(GetTickCount() - g_steadyTick) < kSteadyPulseTtlMs) {
            const uint64_t fpNow = ComputePulseFingerprint(ui, aspect, compressed);
            if (!LiveUi(ui) || epoch != g_layoutEpoch || upgradeEpoch != g_upgradeEpoch) { InvalidateSteadyPulse(); return; }
            if (fpNow == g_steadyFingerprint) { ++g_steadyHits; if (dynamicTooltip) UpdateMouseTooltipSlot(ui, epoch, upgradeEpoch); return; }
        }
        InvalidateSteadyPulse(); ++g_fullPasses; g_tooltipMutationDelta = g_tooltipGenDelta = 0;
        const auto staticLayoutCount = [&]() noexcept { return g_layout.size() - (dynamicTooltip && g_layout.count(0x1CCu) ? 1u : 0u); };
        const uint64_t mutBefore = g_mutationSerial, genBefore = g_generation;
        const size_t polBefore = g_policy.size(), layBefore = staticLayoutCount(), fontBefore = g_infoFonts.size();
        ApplyPolicy();
        const bool healthy = epoch == g_layoutEpoch && DispatchLayouts();
        if (healthy && (g_mutationSerial - mutBefore) == g_tooltipMutationDelta && (g_generation - genBefore) == g_tooltipGenDelta &&
            g_policy.size() == polBefore && staticLayoutCount() == layBefore && g_infoFonts.size() == fontBefore &&
            g_settings.InterfaceModification && aspectReady && LiveUi(ui) && epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch) {
            g_steadyFingerprint = ComputePulseFingerprint(ui, aspect, compressed);
            g_steadyTick = GetTickCount(); Game::Store(g_steadyValid, true);
        }
        return;
    }
    InvalidateSteadyPulse();
    if (g_ui != g_host.ui() || !Root(g_ui)) { g_hidden = false; g_records.clear(); g_ui = 0; return; }
    auto world = Describe(Game::Ptr(g_ui, 0x3BC), true);
    if (!world.body) { RestoreAll(); return; }
    const auto targets = Discover(g_ui); Apply(world);
    for (const auto& r : targets) { if (!g_hidden || !g_active) break; Apply(r); }
}
bool Toggle() {
    if (!Owner() || !g_active || !g_host.inGame() || LayoutBusy(true, true, false)) return false;
    InvalidateSteadyPulse(); const auto epoch = g_layoutEpoch; const auto ui = g_host.ui();
    if (g_hidden) {
        RestoreAll();
        if (epoch != g_layoutEpoch || !Owner() || !g_active || ui != g_host.ui() || !Root(ui)) return false;
        Pulse(); return true;
    }
    if (!Root(ui) || Discover(ui).empty() || !Describe(Game::Ptr(ui, 0x3BC), true).body) return false;
    RestoreLayout(true); if (epoch != g_layoutEpoch) return false;
    RestorePolicy(true);
    if (epoch != g_layoutEpoch || !LiveUi(ui)) return false;
    g_ui = ui; g_hidden = true; Pulse(); return g_hidden;
}
bool CanReload() { return g_initialized && Owner() && !LayoutBusy(true, true, true); }
const char* PrepareReload(const WfeSettings& settings) {
    if (!CanReload()) return "Interface settings are busy";
    const bool boards = settings.InterfaceModification || !settings.UtilityInterfaceKey.empty();
    const bool hero = (settings.InterfaceModification && !settings.InterfaceHeroBar) || !settings.UtilityInterfaceKey.empty();
    if (const auto e = CheckFeatureSignatures(g_image, settings, boards, hero, true)) return e;
    if (const auto e = InstallOptionalHooks(g_image, boards, hero, true)) return e;
    if (const auto e = WfeSourceInterfaceControls::Initialize(settings, g_image)) return e;
    WfeSourceInterfaceControls::enabled = !g_settings.InterfaceHeroOverheadTip;
    if (const auto e = WfeSourceAllyAbilities::Initialize(settings, g_image, Hidden)) return e;
    WfeSourceAllyAbilities::enabled = g_settings.InterfaceAllyAbilityBar;
    return nullptr;
}
void PublishSettings(WfeSettings& settings) noexcept {
    InvalidateSteadyPulse();
    const bool changed = DisplaySettings(g_settings) != DisplaySettings(settings);
    using std::swap; swap(g_settings, settings); g_reloadPending = g_reloadPending || changed;
    WfeSourceInterfaceControls::enabled = !g_settings.InterfaceHeroOverheadTip;
    WfeSourceAllyAbilities::enabled = g_settings.InterfaceAllyAbilityBar;
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_initialized, g_host.thread() == g_thread, false, Signatures, nullptr, image,
        "Source interface instructions do not match 1.27a")) return err;
    if (g_initialized) return nullptr;
    const bool boards = settings.InterfaceModification || !settings.UtilityInterfaceKey.empty();
    const bool hero = (settings.InterfaceModification && !settings.InterfaceHeroBar) || !settings.UtilityInterfaceKey.empty();
    if (const auto e = CheckFeatureSignatures(image, settings, boards, hero, false)) return e;
    if (!WfeSourceLayoutLifetime::ready || WfeSourceLayoutLifetime::destroyed) return "Source interface requires the shared native layout lifecycle dispatcher";
    return Hooks::RunInBatch("Source interface transaction could not start", "Source interface transaction could not commit", [&]() -> const char* {
        if (const auto e = WfeSourceInterfaceControls::Initialize(settings, image)) return e;
        if (const auto e = WfeSourceCursor::Initialize(settings, image)) return e;
        if (const auto e = WfeSourceAspectRatio::Initialize()) return e;
        if (const auto e = WfeSourceAllyAbilities::Initialize(settings, image, Hidden)) return e;
        const Game::ImageBinder at{ image };
        g_image = image; g_settings = settings; g_thread = g_host.thread(); g_initialized = true;
        g_api = { at[0xBCB50], at[0xBD630], at[0xBD8A0], at[0xBD830] };
        Hooks::OnRollback(RollbackAll);
        if (const auto e = InstallOptionalHooks(image, boards, hero, false)) return e;
        WfeSourceLayoutLifetime::destroyed = Retire;
        return nullptr;
    });
}
}

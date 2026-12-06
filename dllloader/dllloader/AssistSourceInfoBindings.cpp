#include "AssistSourceInfoBindings.h"
#include "AssistSourceCommon.h"

namespace WfeSourceInfoBindings {
namespace {
using namespace WfeSource;
using E = WfeSourceInfoLayoutPlan::Element;
struct Class { unsigned vtable, size; };
constexpr std::array<Class, 6> kPanels{ { {0x9915F8,0x170}, {0x99116C,0x148}, {0x991678,0x134}, {0x991868,0x134}, {0x9916F8,0x130}, {0x991778,0x12C} } };
constexpr Class kFont{ 0x95CE00,0xC4 }, kTexture{ 0x95CDC4,0xC4 }, kStatus{ 0x95CABC,0x98 }, kGrid{ 0x95C928,0x15C };
constexpr Class kCargoGrid{ 0x98F790,0x164 }, kTrainable{ 0x98F628,0x6A4 }, kGroupButton{ 0x9917F8,0x140 }, kCargoButton{ 0x98F720,0x13C };
constexpr Class kStatBar{ 0x98F52C,0x158 }, kSimple{ 0x95C8A4,0x124 };
constexpr std::array<Class, 8> kIcons{ {
    {0x9912CC,0x13C}, {0x9912CC,0x13C}, {0x991340,0x13C}, {0x9913B4,0x138},
    {0x991428,0x138}, {0x99149C,0x138}, {0x991510,0x138}, {0x991584,0x148} } };
struct FixedSpec { Panel panel; E role; unsigned offset; Class type; bool region; };
constexpr std::array<FixedSpec, 13> kFixedSpecs{ {
    { Panel::Building, E::BuildingTitle, 0x128, kFont, true }, { Panel::Building, E::BuildingDetail130, 0x130, kFont, true },
    { Panel::Building, E::BuildingDetail138, 0x138, kTexture, true }, { Panel::Building, E::BuildingDetail134, 0x134, kStatus, false },
    { Panel::Building, E::BuildingDetail13C, 0x13C, kTrainable, false }, { Panel::Building, E::BuildingDetail144, 0x144, kTrainable, false },
    { Panel::Building, E::BuildingGrid, 0x140, kGrid, false }, { Panel::Cargo, E::CargoTitle, 0x128, kFont, true },
    { Panel::Cargo, E::CargoGrid, 0x130, kCargoGrid, false }, { Panel::Group, E::GroupGrid, 0x130, kGrid, false },
    { Panel::Item, E::ItemTitle, 0x128, kFont, true }, { Panel::Item, E::ItemDescription, 0x12C, kFont, true },
    { Panel::Destructable, E::DestructableTitle, 0x128, kFont, true } } };

bool Typed(const GameImage& image, uintptr_t object, Class type, uintptr_t parent = 0, bool region = false) {
    const auto table = image.Address(type.vtable, region ? 4 : 0x6C);
    if (!table || !Game::Writable(object, type.size) || Game::Ptr(object, 0) != table ||
        Game::U32(object, 4) != 9 || Game::Ptr(object, 0x44) == object) return false;
    if (parent && Game::Ptr(object, region ? 0x74 : 0x6C) != parent) return false;
    return region || (image.Address(0xB96B0) && image.Address(0xBA100) &&
        Game::Ptr(table, 0x64) == image.Address(0xB96B0) && Game::Ptr(table, 0x68) == image.Address(0xBA100));
}
bool Add(const GameImage& image, Snapshot& out, E role, unsigned index, uintptr_t object, Class type,
         uintptr_t parent, uintptr_t relative, bool region = false) {
    if (!Typed(image, object, type, parent, region) ||
        std::any_of(out.fixed.begin(), out.fixed.end(), [&](const Target& t) { return t.object == object; })) return false;
    out.fixed.push_back({ role, index, object, parent, relative });
    return true;
}
bool RootSnapshot(const GameImage& image, uintptr_t ui, Snapshot& value) {
    const auto hide = image.Address(0xB96B0), show = image.Address(0xBA100);
    if (!image.Address(0x98C3EC) || !image.Address(0x98C4D4) || !hide || !show ||
        !Game::Executable(hide) || !Game::Executable(show) || !Game::Writable(ui, 0x42C) ||
        !Game::IsVt(image, ui, 0x98C3EC) || Game::Ptr(ui, 0xB4) != image.Address(0x98C4D4) || Game::U32(ui, 0xB8) != 9) return false;
    value.ui = ui; value.console = Game::Ptr(ui, 0x428); value.info = Game::Ptr(ui, 0x3C4);
    return Typed(image, value.console, { 0x95C8A4, 0x98 }) && Typed(image, value.info, { 0x99197C, 0x154 }, value.console);
}
void ResetSnapshot(Snapshot& s) noexcept { s.ui = s.console = s.info = s.object = 0; s.panel = Panel::Count; s.fixed.clear(); }
void ResetComplete(CompleteSnapshot& s) noexcept {
    ResetSnapshot(s.base); s.rows = s.columns = s.layoutMode = 0;
    s.members.clear(); s.companions.clear(); s.cargoYBits.clear(); s.dynamic.clear();
}
bool DecodeFixedMember(const GameImage& image, uintptr_t ui, Panel panel, Snapshot& output, const Target* only = nullptr) {
    const auto index = static_cast<unsigned>(panel);
    static thread_local Snapshot value; ResetSnapshot(value); value.panel = panel;
    if (index >= kPanels.size() || !RootSnapshot(image, ui, value)) return false;
    value.object = Game::Ptr(value.info, 0x130 + index * 4);
    if (!Typed(image, value.object, kPanels[index], value.info)) return false;
    if (only && only->element == E::InfoRoot) { std::swap(output, value); return true; }
    auto wanted = [&](E role, unsigned i = 0) { return !only || (only->element == role && only->index == i); };
    auto child = [&](E role, unsigned offset, Class type, bool region = false) {
        if (!wanted(role)) return true;
        const auto rel = role == E::ItemDescription ? Game::Ptr(value.object, 0x128) : value.object;
        return Add(image, value, role, 0, Game::Ptr(value.object, offset), type, value.object, rel, region);
    };
    if (panel == Panel::Unit) {
        if (!child(E::UnitTitle, 0x128, kFont, true)) return false;
        for (unsigned i = 0; i < 2; ++i)
            if (wanted(E::UnitBar, i) && !Add(image, value, E::UnitBar, i, Game::Ptr(value.object, 0x144 + i * 4), kStatus, value.object, value.object)) return false;
        for (unsigned i = 0; i < kIcons.size(); ++i) {
            if (!wanted(E::UnitIconArt, i) && !wanted(E::UnitIconLabel, i)) continue;
            const auto icon = Game::Ptr(value.object, 0x14C + i * 4), art = Game::Ptr(icon, 0x124);
            if (!Typed(image, icon, kIcons[i], value.object)) return false;
            if (wanted(E::UnitIconArt, i) && !Add(image, value, E::UnitIconArt, i, art, kTexture, icon, icon, true)) return false;
            if (i < 4 && wanted(E::UnitIconLabel, i) && (!Typed(image, art, kTexture, icon, true) ||
                !Add(image, value, E::UnitIconLabel, i, Game::Ptr(icon, 0x134), kFont, icon, art, true))) return false;
        }
    } else {
        for (const auto& spec : kFixedSpecs)
            if (spec.panel == panel && !child(spec.role, spec.offset, spec.type, spec.region)) return false;
    }
    std::swap(output, value);
    return true;
}
bool Vector(uintptr_t header, unsigned used, unsigned limit, std::vector<uintptr_t>& output) {
    uint32_t capacity = 0, count = 0; uintptr_t array = 0;
    if (!Game::Read(header, 0, capacity) || !Game::Read(header, 4, count) || !Game::Read(header, 8, array) ||
        used > limit || count < used || capacity < count) return false;
    if (used && (!Game::ProbeU32(array, 0) || !Game::ProbeU32(array, (size_t(used) - 1) * sizeof(uintptr_t)))) return false;
    static thread_local std::vector<uintptr_t> values; values.clear(); values.reserve(used);
    for (unsigned i = 0; i < used; ++i) {
        uintptr_t obj = 0; if (!Game::Read(array, size_t(i) * sizeof(uintptr_t), obj)) return false;
        values.push_back(obj);
    }
    output.swap(values); return true;
}
bool Matrix(uintptr_t grid, unsigned limit, CompleteSnapshot& out) {
    if (!Game::Read(grid, 0x124, out.rows) || !Game::Read(grid, 0x128, out.columns) ||
        out.rows > limit || out.columns > limit || (out.columns && out.rows > limit / out.columns)) return false;
    if (!out.rows || !out.columns) return true;
    uint32_t capacity = 0, count = 0; uintptr_t array = 0;
    if (!Game::Read(grid, 0x14C, capacity) || !Game::Read(grid, 0x150, count) || count < out.rows || capacity < count ||
        !Game::Read(grid, 0x154, array) || !Game::ProbeU32(array, 0) || !Game::ProbeU32(array, size_t(out.rows) * 0x10 - 4)) return false;
    static thread_local std::vector<uintptr_t> row;
    for (unsigned i = 0; i < out.rows; ++i) {
        if (!Vector(array + i * 0x10, out.columns, limit, row)) return false;
        out.members.insert(out.members.end(), row.begin(), row.end());
    }
    return true;
}
bool CargoY(const GameImage& image, uintptr_t button, uint32_t& bits) {
    const auto point = Game::Ptr(button, 8), relative = Game::Ptr(point, 4);
    if (!Game::ProbeU32(point, 0x10) || !Game::IsVt(image, point, 0x95D470) || Game::U32(point, 8) > 8 ||
        !Game::ProbeU32(relative, 0x5C) || Game::U32(relative, 4) != 9 || !Game::Read(point, 0x10, bits)) return false;
    const float y = Game::FloatBits(bits);
    return std::isfinite(y) && y >= -2 && y <= 2;
}
bool ReadCargoLists(uintptr_t grid, CompleteSnapshot& out, bool readMode) {
    uint32_t count = 0, companionCount = 0;
    return Game::Read(grid, 0x138, count) && Game::Read(grid, 0x148, companionCount) && count == companionCount &&
        (!readMode || Game::Read(grid, 0x154, out.layoutMode)) && Game::Read(grid, 0x158, out.columns) &&
        out.columns <= 256 && (!count || out.columns) && Vector(grid + 0x134, count, 256, out.members) &&
        Vector(grid + 0x144, count, 256, out.companions);
}
struct ChildField { E role; unsigned offset; Class type; };
bool TraverseDynamic(const GameImage& image, Panel panel, uintptr_t owner, CompleteSnapshot& out, bool coordinates, const Target* needle) {
    bool found = false;
    auto emit = [&](E role, unsigned index, uintptr_t obj, Class type, uintptr_t parent, bool region = false) {
        if (needle) {
            if (role == needle->element && obj == needle->object && parent == needle->parent && parent == needle->relative &&
                Typed(image, obj, type, parent, region)) found = true;
            return true;
        }
        if (!obj) return true;
        if (!Typed(image, obj, type, parent, region)) return false;
        out.dynamic.push_back({ role, index, obj, parent, parent });
        return true;
    };
    auto emitFields = [&](unsigned idx, uintptr_t parent, std::initializer_list<ChildField> fields) {
        for (const auto& f : fields) if (!emit(f.role, idx, Game::Ptr(parent, f.offset), f.type, parent)) return false;
        return true;
    };
    if (panel == Panel::Group || panel == Panel::Building) {
        const auto grid = Game::Ptr(owner, panel == Panel::Group ? 0x130 : 0x140);
        if ((needle && !Typed(image, grid, kGrid, owner)) || !Matrix(grid, panel == Panel::Group ? 256 : 96, out)) return false;
        for (unsigned i = 0; i < out.members.size() && !found; ++i) {
            const auto cell = out.members[i];
            if (!cell) continue;
            if (panel == Panel::Building) { if (!emit(E::BuildingButton, i, cell, kTrainable, grid)) return false; continue; }
            if (!Typed(image, cell, kGroupButton, grid)) { if (needle) continue; return false; }
            const auto art = Game::Ptr(cell, 0x130), overlay = Game::Ptr(cell, 0x12C);
            if (art) {
                if (!Typed(image, overlay, kSimple, cell)) { if (!needle) return false; }
                else if (!emit(E::GroupPrimaryChild, i, art, kTexture, overlay, true)) return false;
            }
            if (!emitFields(i, cell, { {E::GroupDetailChild,0x134,kTrainable}, {E::GroupDetailChild,0x138,kStatBar}, {E::GroupDetailChild,0x13C,kStatBar} })) return false;
        }
    } else if (panel == Panel::Cargo) {
        const auto grid = Game::Ptr(owner, 0x130);
        if ((needle && !Typed(image, grid, kCargoGrid, owner)) || !ReadCargoLists(grid, out, !needle)) return false;
        for (unsigned i = 0; i < out.members.size() && !found; ++i) {
            const auto button = out.members[i];
            if (!button) break;
            if (needle && !Typed(image, button, kCargoButton, grid)) continue;
            if (!emit(E::CargoButton, i, button, kCargoButton, grid)) return false;
            if (!needle) { uint32_t y = 0; if (coordinates && !CargoY(image, button, y)) return false; out.cargoYBits.push_back(y); }
            if (!emit(E::CargoCompanion, i, out.companions[i], kTexture, grid, true) ||
                !emitFields(i, button, { {E::CargoPrimaryChild,0x12C,kTrainable}, {E::CargoDetailChild,0x130,kStatBar}, {E::CargoDetailChild,0x134,kStatBar} })) return false;
        }
    }
    return needle ? found : true;
}
bool DecodeMembers(const GameImage& image, uintptr_t ui, Panel panel, CompleteSnapshot& output, bool coordinates) {
    static thread_local CompleteSnapshot value; ResetComplete(value);
    if (panel == Panel::Count ? !RootSnapshot(image, ui, value.base)
        : (!DecodeFixed(image, ui, panel, value.base) || !TraverseDynamic(image, panel, value.base.object, value, coordinates, nullptr))) return false;
    std::swap(output, value); return true;
}
bool BuildTargetPlan(const CompleteSnapshot& native, const Target& target, int aspectId, bool upgraded, bool visible, PlannedTarget& out) {
    namespace P = WfeSourceInfoLayoutPlan;
    P::Request req{ target.element, aspectId, upgraded, target.index, unsigned(native.members.size()), native.columns, native.layoutMode, 0, visible };
    if (target.element == E::CargoButton) {
        if (target.index >= native.cargoYBits.size()) return false;
        req.currentY = Game::FloatBits(native.cargoYBits[target.index]);
    }
    PlannedTarget planned; planned.binding = target;
    if (!P::Build(req, planned.geometry)) return false;
    for (unsigned i = 0; i < planned.geometry.anchorCount; ++i) {
        const auto role = planned.geometry.anchors[i].relative;
        const auto rel = role == P::Relative::Console ? native.base.console : role == P::Relative::Parent ? target.parent : target.relative;
        if (!rel) return false;
        planned.relatives[i] = rel;
    }
    out = std::move(planned); return true;
}
bool BuildPlanImpl(const GameImage& image, uintptr_t ui, Panel panel, int aspectId, bool upgraded, bool visible, PlanSet& output) {
    static thread_local PlanSet value; ResetComplete(value.bindings); value.root = {}; value.targets.clear();
    if (!(panel == Panel::Count ? RootSnapshot(image, ui, value.bindings.base) : DecodeComplete(image, ui, panel, value.bindings))) return false;
    const auto& n = value.bindings;
    if (!BuildTargetPlan(n, { E::InfoRoot, 0, n.base.info, n.base.console, n.base.console }, aspectId, upgraded, visible, value.root)) return false;
    if (panel != Panel::Count) for (const auto* list : { &n.base.fixed, &n.dynamic }) for (const auto& t : *list) {
        PlannedTarget planned; if (!BuildTargetPlan(n, t, aspectId, upgraded, visible, planned)) return false;
        value.targets.push_back(std::move(planned));
    }
    std::swap(output.bindings, value.bindings); output.root = value.root; output.targets.swap(value.targets); return true;
}
}
bool DecodeFixed(const GameImage& image, uintptr_t ui, Panel panel, Snapshot& output) { return DecodeFixedMember(image, ui, panel, output); }
bool MatchesFixed(const GameImage& image, const Snapshot& s) { static thread_local Snapshot c; return DecodeFixed(image, s.ui, s.panel, c) && c == s; }
bool DecodeComplete(const GameImage& image, uintptr_t ui, Panel panel, CompleteSnapshot& output) { return DecodeMembers(image, ui, panel, output, true); }
bool MatchesComplete(const GameImage& image, const CompleteSnapshot& s) {
    static thread_local CompleteSnapshot c; return DecodeComplete(image, s.base.ui, s.base.panel, c) && c == s;
}
bool MatchesStructure(const GameImage& image, const CompleteSnapshot& s) {
    static thread_local CompleteSnapshot c;
    return DecodeMembers(image, s.base.ui, s.base.panel, c, false) && c.base == s.base && c.rows == s.rows && c.columns == s.columns &&
        c.layoutMode == s.layoutMode && c.members == s.members && c.companions == s.companions && c.dynamic == s.dynamic;
}
bool ContainsTarget(const GameImage& image, uintptr_t ui, Panel panel, const Target& target) {
    if (!target.object || !target.parent || !target.relative) return false;
    Snapshot header;
    if (target.element == E::InfoRoot)
        return panel <= Panel::Count && RootSnapshot(image, ui, header) && target.index == 0 &&
            target.object == header.info && target.parent == header.console && target.relative == header.console;
    if (!DecodeFixedMember(image, ui, panel, header, &target)) return false;
    for (const auto& member : header.fixed) if (member == target) return true;
    static thread_local CompleteSnapshot scratch; ResetComplete(scratch);
    return TraverseDynamic(image, panel, header.object, scratch, false, &target);
}
bool BuildPlans(const GameImage& image, uintptr_t ui, Panel panel, int aspectId, bool upgraded, bool visible, PlanSet& output) {
    return panel < Panel::Count && BuildPlanImpl(image, ui, panel, aspectId, upgraded, visible, output);
}
bool BuildRootPlan(const GameImage& image, uintptr_t ui, int aspectId, bool upgraded, bool visible, PlanSet& output) {
    return BuildPlanImpl(image, ui, Panel::Count, aspectId, upgraded, visible, output);
}
bool PanelVisible(const GameImage& image, uintptr_t ui, Panel panel) {
    const auto index = unsigned(panel); return index < kPanels.size() && ((VisiblePanelsMask(image, ui) & (1u << index)) != 0u);
}
uint32_t VisiblePanelsMask(const GameImage& image, uintptr_t ui) {
    Snapshot root; if (!RootSnapshot(image, ui, root)) return 0;
    uint32_t mask = 0;
    for (unsigned i = 0; i < kPanels.size(); ++i) {
        const auto obj = Game::Ptr(root.info, 0x130 + i * 4); uint32_t shown = 0;
        if (obj && Game::Read(obj, 0x94, shown) && shown == 1 && Typed(image, obj, kPanels[i], root.info)) mask |= (1u << i);
    }
    return mask;
}
}

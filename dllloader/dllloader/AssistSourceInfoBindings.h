#pragma once
#include "AssistGameMemory.h"
#include "AssistSourceInfoLayoutPlan.h"

namespace WfeSourceInfoBindings {
using WfeSource::GameImage;
enum class Panel : uint8_t { Unit, Building, Cargo, Group, Item, Destructable, Count };
struct Target {
    WfeSourceInfoLayoutPlan::Element element = WfeSourceInfoLayoutPlan::Element::Count;
    unsigned index = 0; uintptr_t object = 0, parent = 0, relative = 0;
};
inline bool operator==(const Target& a, const Target& b) {
    return a.element == b.element && a.index == b.index && a.object == b.object && a.parent == b.parent && a.relative == b.relative;
}
struct Snapshot {
    Panel panel = Panel::Count; uintptr_t ui = 0, console = 0, info = 0, object = 0;
    std::vector<Target> fixed;
};
inline bool operator==(const Snapshot& a, const Snapshot& b) {
    return a.panel == b.panel && a.ui == b.ui && a.console == b.console && a.info == b.info && a.object == b.object && a.fixed == b.fixed;
}
struct CompleteSnapshot {
    Snapshot base; unsigned rows = 0, columns = 0, layoutMode = 0;
    std::vector<uintptr_t> members, companions; std::vector<Target> dynamic; std::vector<uint32_t> cargoYBits;
};
inline bool operator==(const CompleteSnapshot& a, const CompleteSnapshot& b) {
    return a.base == b.base && a.rows == b.rows && a.columns == b.columns && a.layoutMode == b.layoutMode &&
        a.members == b.members && a.companions == b.companions && a.dynamic == b.dynamic && a.cargoYBits == b.cargoYBits;
}
struct PlannedTarget { Target binding; WfeSourceInfoLayoutPlan::Plan geometry; std::array<uintptr_t, 2> relatives{}; };
struct PlanSet { CompleteSnapshot bindings; PlannedTarget root; std::vector<PlannedTarget> targets; };

bool DecodeFixed(const GameImage& image, uintptr_t ui, Panel panel, Snapshot& output);
bool MatchesFixed(const GameImage& image, const Snapshot& snapshot);
bool DecodeComplete(const GameImage& image, uintptr_t ui, Panel panel, CompleteSnapshot& output);
bool MatchesComplete(const GameImage& image, const CompleteSnapshot& snapshot);
bool MatchesStructure(const GameImage& image, const CompleteSnapshot& snapshot);
bool ContainsTarget(const GameImage& image, uintptr_t ui, Panel panel, const Target& target);
bool BuildPlans(const GameImage& image, uintptr_t ui, Panel panel, int aspectId, bool upgraded, bool visible, PlanSet& output);
bool BuildRootPlan(const GameImage& image, uintptr_t ui, int aspectId, bool upgraded, bool visible, PlanSet& output);
bool PanelVisible(const GameImage& image, uintptr_t ui, Panel panel);
uint32_t VisiblePanelsMask(const GameImage& image, uintptr_t ui);
}

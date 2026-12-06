#pragma once
#include "AssistSourceUpgradedLayoutPlan.h"

// Numeric rules for original InfoBar parts 1..4, unit details and the extra
// destructable title. Native binding, lifetime/selection updates and font
// restoration are still required before enabling the complete upgraded UI.
namespace WfeSourceInfoLayoutPlan {
using Dimension=WfeSourceUpgradedLayoutPlan::Dimension;
using Points=WfeSourceUpgradedLayoutPlan::Points;
enum class Element : uint8_t {
    ItemTitle, ItemDescription, DestructableTitle, GroupGrid, GroupPrimaryChild, GroupDetailChild,
    InfoRoot, UnitTitle, UnitBar, UnitIconArt, UnitIconLabel,
    BuildingTitle, BuildingDetail130, BuildingDetail138, BuildingDetail134,
    BuildingDetail13C, BuildingDetail144, BuildingGrid, BuildingButton,
    CargoTitle, CargoGrid, CargoButton, CargoCompanion, CargoPrimaryChild, CargoDetailChild, Count
};
enum class Relative : uint8_t { Parent, ItemTitle, Console, UnitIconArt };
struct Anchor {unsigned point=0;Relative relative=Relative::Parent;unsigned relativePoint=0;float x=0,y=0;};
struct Plan {
    Points points=Points::Keep; std::array<Anchor,2> anchors{}; unsigned anchorCount=0;
    Dimension width{},height{},fontHeight{};
    // Original Part1 passes the game's default font and style argument 1.
    // Native restoration must keep a separate original WfeSourceFont::Value.
    bool defaultFont=false; uint32_t fontArgument=0;
};
struct Request {
    Element element=Element::ItemTitle; int aspectId=0; bool upgraded=false; unsigned index=0,count=0;
    // Cargo buttons keep their original point-0 Y and, for native mode 2,
    // subtract one row's column count from indices in the second row.
    unsigned columns=0,layoutMode=0; float currentY=0;
    // Original children still receive geometry while the parent is hidden.
    bool visible=true;
};
// Aspect IDs are already-resolved native IDs, not the launcher's ratio index.
// BuildingButton's original vector has THREE entries; ID 4 and invalid IDs
// use its independent fallback. Group/cargo bounds are <=256, building <=96.
// UnitBar index selects 144/148; UnitIconArt index selects 14C..168 step 4.
// UnitIconLabel index selects 14C..158, targeting child 134 relative to 124.
// Child class semantics remain neutral until native binding is verified.
bool Build(const Request& request,Plan& output);
}

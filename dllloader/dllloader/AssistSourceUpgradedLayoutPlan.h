#pragma once
#include <array>
#include <cstdint>

// Numeric layout rules only. This module deliberately has no Game.dll calls,
// retained native pointers or settings/UI entry. The native lifetime adapter
// and the remaining info layouts must be completed before the
// complete upgraded interface can be enabled.
namespace WfeSourceUpgradedLayoutPlan {
enum class Element : uint8_t {
    Minimap, PeonBar, Portrait, TimeOfDay, AbilityBar, AbilityButton,
    ItemTexture, ItemButton, MinimapButton, UpperMenuButton,
    BlackBar, ConsoleLeft, ConsoleRight, HeroButton, HeroStatusBar,
    ResourceRegion, ResourceExtraFont, Count
};
// Layout bodies: GameUI+B4, UI[428] (simple console), UI[424]+B4,
// UI[41C]+B4 and UI[3E4] respectively; these are roles, never native addresses.
enum class Relative : uint8_t { GameUi, Console, PortraitParent, Dialog, ConsoleLeft, ResourceBar };
enum class Points : uint8_t { Keep, Restore, RestoreMerge, Merge, Replace };
enum class Scalar : uint8_t { Keep, Restore, Set };
enum class Visibility : uint8_t { Keep, Hide, Show };
struct Dimension { Scalar action=Scalar::Keep; float value=0; };
struct Anchor {
    unsigned point=0; Relative relative=Relative::GameUi; unsigned relativePoint=0;
    float x=0,y=0; bool absolute=false;
};
struct Plan {
    Points points=Points::Keep; std::array<Anchor,2> anchors{}; unsigned anchorCount=0;
    Dimension width{},height{},modelXScale{},coverWidth{}; Visibility visibility=Visibility::Keep;
};
struct Request {
    Element element=Element::Minimap;
    // Already-resolved original native ratio ID: 1..4 select table entries;
    // zero, negative and out-of-table IDs use each table's original fallback.
    int aspectId=0; bool upgraded=false,visible=true; unsigned index=0,count=0;
};
// No partial output on invalid element/list bounds. count is required only for
// command, item, hero and resource-list children. Actual membership is the adapter's job.
bool Build(const Request& request,Plan& output);
}

#include "AssistSourceInfoLayoutPlan.h"
#include "AssistSourceCommon.h"

namespace WfeSourceInfoLayoutPlan {
namespace {
using Scalar = WfeSourceUpgradedLayoutPlan::Scalar;
using WfeSource::Game::FloatBits;
Dimension Set(uint32_t bits) { return { Scalar::Set, FloatBits(bits) }; }
Dimension OptSet(bool on, uint32_t bits) { return on ? Set(bits) : Dimension{ Scalar::Restore, 0 }; }
bool ValidRequest(const Request& r) {
    if (r.element >= Element::Count) return false;
    static constexpr struct { Element e; uint16_t max; bool list; } kLimits[] = {
        { Element::GroupPrimaryChild, 256, true }, { Element::GroupDetailChild, 256, true }, { Element::CargoButton, 256, true },
        { Element::CargoCompanion, 256, true }, { Element::CargoPrimaryChild, 256, true }, { Element::CargoDetailChild, 256, true },
        { Element::BuildingButton, 96, true }, { Element::UnitBar, 2, false }, { Element::UnitIconArt, 8, false }, { Element::UnitIconLabel, 4, false } };
    for (const auto& lim : kLimits)
        if (lim.e == r.element && !(lim.list ? (r.count && r.count <= lim.max && r.index < r.count) : (r.index < lim.max))) return false;
    return r.element != Element::CargoButton ||
        (r.columns && r.columns <= 256 && std::isfinite(r.currentY) && r.currentY >= -2 && r.currentY <= 2);
}
}
bool Build(const Request& request, Plan& output) {
    const auto e = request.element;
    if (!ValidRequest(request)) return false;
    const auto ratio = [&](uint32_t normal, uint32_t wide) { return request.aspectId == 3 || request.aspectId == 4 ? wide : normal; };
    const bool u = request.upgraded;
    Plan p;
    auto pt = [&](Points mode, unsigned point, Relative rel, unsigned rpt, uint32_t x, uint32_t y) {
        p.points = mode; p.anchors[p.anchorCount++] = { point, rel, rpt, FloatBits(x), FloatBits(y) };
    };
    auto merge = [&](unsigned point, unsigned rpt, uint32_t x, uint32_t y, Relative rel = Relative::Parent) { pt(Points::Merge, point, rel, rpt, x, y); };
    switch (e) {
    case Element::ItemTitle:
        if (u) pt(Points::Replace, 1, Relative::Parent, 1, 0xBD23D70A, 0); else p.points = Points::Restore;
        p.fontHeight = Set(u ? 0x3C449BA6 : 0x3C54FDF4); p.defaultFont = true; p.fontArgument = 1; break;
    case Element::ItemDescription:
        if (u) pt(Points::Replace, 1, Relative::ItemTitle, 1, 0, 0xBC75C28F); else p.points = Points::Restore;
        p.fontHeight = Set(u ? ratio(0x3C343958, 0x3C23D70A) : 0x3C343958); p.defaultFont = true; p.fontArgument = 1;
        p.width = Set(u ? ratio(0x3E178D50, 0x3DCCCCCD) : 0x3E408312); break;
    case Element::DestructableTitle:
        if (u) pt(Points::Replace, 1, Relative::Parent, 1, 0xBD23D70A, 0); else p.points = Points::Restore; break;
    case Element::GroupGrid:
        p.width = Set(u ? ratio(0x3E07AE14, 0x3DCCCCCD) : 0x3E3E6666);
        merge(7, 7, u ? ratio(0xBCE147AE, 0xBD428F5C) : 0xBACCCCCD, 0); break;
    case Element::GroupPrimaryChild: p.width = Set(u ? ratio(0x3CD0E560, 0x3C8F5C29) : 0x3D19999A); break;
    case Element::GroupDetailChild: p.width = Set(u ? ratio(0x3CA3D70A, 0x3C4CCCCD) : 0x3CB33333); break;
    case Element::InfoRoot:
        if (request.visible && !u) p.points = Points::Restore;
        else pt(Points::Replace, 6, Relative::Console, 6, request.visible ? ratio(0x3EA8F5C3, 0x3EB33333) : 0xBF800000, 0); break;
    case Element::UnitTitle:
        if (u) merge(1, 1, ratio(0xBCB851EC, 0xBD23D70A), 0); else p.points = Points::Restore; break;
    case Element::UnitBar: p.width = OptSet(u, ratio(0x3E0A3D71, 0x3DCCCCCD)); break;
    case Element::UnitIconArt: {
        p.width = OptSet(u, ratio(0x3CA3D70A, 0x3C8F5C29));
        const auto i = request.index, x = ratio(0xBC23D70A, 0xBCF5C28F);
        if (i == 1 || i == 3 || i == 4 || i == 6 || i == 7) { if (u) merge(i <= 4 ? 0 : 3, i <= 4 ? 0 : 3, x, 0); else p.points = Points::Restore; }
        if (i == 6) p.height = OptSet(u, 0x3D0B4396); break;
    }
    case Element::UnitIconLabel: merge(4, 8, u ? 0xBB83126F : 0xBBF9DB23, 0x3BE1437C, Relative::UnitIconArt); break;
    case Element::BuildingTitle: merge(1, 1, u ? ratio(0xBCB851EC, 0xBD23D70A) : 0, 0); break;
    case Element::BuildingDetail130: merge(1, 7, u ? 0xBCCCCCCD : 0, 0xBBE56042); break;
    case Element::BuildingDetail138: merge(6, 6, 0, 0); merge(8, 8, u ? ratio(0xBD428F5C, 0xBDA3D70A) : 0, 0); break;
    case Element::BuildingDetail134:
        p.width = Set(u ? ratio(0x3DAE147B, 0x3D75C28F) : 0x3DF0A3D7);
        merge(0, 0, u ? 0x3D19999A : 0x3D7AE148, 0xBD1C28F6); break;
    case Element::BuildingDetail13C: case Element::BuildingDetail144:
        p.width = Set(u ? ratio(0x3CB851EC, 0x3C8F5C29) : 0x3CEC95C0);
        merge(0, 6, u ? 0x3BB43958 : (e == Element::BuildingDetail144 ? 0x3C1BA5E3 : 0x3C2C0831),
            e == Element::BuildingDetail144 ? 0x3D25A1CB : 0x3DA6978D); break;
    case Element::BuildingGrid:
        p.width = Set(u ? ratio(0x3E041893, 0x3DCF0D84) : 0x3E3573EB);
        merge(0, 6, u ? 0x3BB43958 : 0x3C1BA5E3, 0x3D25A1CB); break;
    case Element::BuildingButton:
        p.width = Set(u ? (request.aspectId >= 1 && request.aspectId <= 3 ? 0x3C4CCCCD : 0x3C8B4396) : 0x3CAB367A); break;
    case Element::CargoTitle: merge(1, 1, u ? ratio(0xBC9BA5E3, 0xBD23D70A) : 0, 0); break;
    case Element::CargoGrid: merge(4, 4, u ? 0xBC810625 : 0, 0xBBE56042); break;
    case Element::CargoButton: {
        const auto index = request.layoutMode == 2 && request.index >= request.columns ? request.index - request.columns : request.index;
        const bool five = request.columns == 5;
        const auto start = u ? (five ? ratio(0x3C79DB23, 0x3CA3D70A) : 0x3BA3D70A) : 0x3AA3D70A;
        const auto step = u ? (five ? ratio(0x3CEE6320, 0x3CA3D70A) : ratio(0x3D051EB8, 0x3CCCCCCD)) : 0x3D1C28F6;
        // Keep the original MULSS then ADDSS single-precision operations.
        float x = static_cast<float>(index) * FloatBits(step); x += FloatBits(start);
        merge(0, 0, 0, 0); p.anchors[0].x = x; p.anchors[0].y = request.currentY;
        p.width = Set(u ? ratio(0x3D000000, 0x3CA3D70A) : 0x3D170A3D); break;
    }
    case Element::CargoCompanion: p.width = Set(u ? ratio(0x3D000000, 0x3CA3D70A) : 0x3D170A3D); break;
    case Element::CargoPrimaryChild: p.width = Set(u ? ratio(0x3CB43958, 0x3C75C28F) : 0x3CEB851F); break;
    case Element::CargoDetailChild: p.width = Set(u ? ratio(0x3CB43958, 0x3C75C28F) : 0x3CE147AE); break;
    default: return false;
    }
    output = p; return true;
}
}

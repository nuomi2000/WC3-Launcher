#include "AssistSourceUpgradedLayoutPlan.h"
#include "AssistSourceCommon.h"

namespace WfeSourceUpgradedLayoutPlan {
namespace {
using WfeSource::Game::FloatBits;
Dimension Set(float value) { return { Scalar::Set, value }; }
Dimension Restore() { return { Scalar::Restore, 0 }; }
bool ValidIndex(const Request& r) {
    if (r.element >= Element::Count) return false;
    static constexpr struct { Element e; uint16_t max; bool list; } kLimits[] = {
        { Element::MinimapButton, 5, false }, { Element::UpperMenuButton, 4, false }, { Element::ResourceExtraFont, 2, false },
        { Element::AbilityButton, 96, true }, { Element::ItemButton, 32, true }, { Element::HeroButton, 256, true },
        { Element::HeroStatusBar, 512, true }, { Element::ResourceRegion, 7, true } };
    for (const auto& lim : kLimits)
        if (lim.e == r.element) return lim.list ? (r.count > 0 && r.count <= lim.max && r.index < r.count) : (r.index < lim.max);
    return true;
}
}
bool Build(const Request& request, Plan& output) {
    if (!ValidIndex(request)) return false;
    const auto r = [&](uint32_t a, uint32_t b) { return FloatBits(request.aspectId == 3 || request.aspectId == 4 ? b : a); };
    const float consoleOffset = request.aspectId >= 1 && request.aspectId <= 4 ? r(0xBCCCCCCD, 0x3CCCCCCD) : 0.f;
    const bool u = request.upgraded, v = request.visible;
    Plan p;
    auto pt = [&](Points mode, unsigned point, Relative rel, unsigned rpt, float x, float y, bool abs = false) {
        p.points = mode; p.anchors[p.anchorCount++] = { point, rel, rpt, x, y, abs };
    };
    auto merge = [&](unsigned point, Relative rel, unsigned rpt, float x, float y) { pt(Points::Merge, point, rel, rpt, x, y); };
    auto setOrRestoreW = [&](uint32_t a, uint32_t b) { p.width = u ? Set(r(a, b)) : Restore(); };
    switch (request.element) {
    case Element::Minimap:
    case Element::PeonBar:
    case Element::TimeOfDay:
        p.visibility = v ? Visibility::Show : Visibility::Hide;
        if (!v) break;
        if (request.element == Element::PeonBar) p.width = Set(u ? r(0x3CE147AE, 0x3CA3D70A) : FloatBits(0x3D1BA5E3));
        if (request.element == Element::TimeOfDay) p.modelXScale = Set(u ? r(0x3F400000, 0x3F0CCCCD) : 1.f);
        if (!u) { p.points = Points::Restore; break; }
        if (request.element == Element::Minimap) {
            merge(6, Relative::GameUi, 6, r(0x3DDC28F6, 0x3E47AE14), FloatBits(0x3BE147AE));
            merge(2, Relative::GameUi, 6, r(0x3E570A3D, 0x3E89374C), FloatBits(0x3E147AE1));
        } else if (request.element == Element::PeonBar) merge(6, Relative::GameUi, 6, r(0x3DCCCCCD, 0x3E47AE14), FloatBits(0x3E30A3D7));
        else pt(Points::Replace, 4, Relative::GameUi, 0, r(0x3E276C8B, 0x3E7D70A4), 0, true);
        break;
    case Element::Portrait:
        setOrRestoreW(0x3D75C28F, 0x3D3851EC);
        if (!u) p.points = Points::Restore;
        else merge(6, Relative::PortraitParent, 6, r(0x3E851EB8, 0x3E9A9FBE), FloatBits(0x3CFAE148));
        if (!v) { p.anchorCount = 0; pt(u ? Points::Merge : Points::RestoreMerge, 6, Relative::Console, 6, 1, 1); }
        break;
    case Element::AbilityBar:
        p.width = Set(u ? r(0x3E051EB8, 0x3DBB645A) : FloatBits(0x3E32B021));
        merge(8, Relative::GameUi, 8, !v ? 2.f : u ? r(0xBDDB22D1, 0xBE4793DE) : -.0075f, u ? .003f : .002f);
        break;
    case Element::AbilityButton:
    case Element::HeroButton:
        if (request.element == Element::HeroButton && !v) break;
        p.width = Set(u ? r(0x3CE147AE, 0x3CA3D70A) : FloatBits(0x3D1BA5E3));
        p.modelXScale = Set(u ? r(0x3F39999A, 0x3F07AE14) : 1.f);
        p.coverWidth = Set(u ? r(0x3C4CCCCD, 0x3C23D70A) : FloatBits(0x3C800000));
        break;
    case Element::ItemTexture:
    case Element::ItemButton:
        if (request.element == Element::ItemButton) {
            setOrRestoreW(0x3CAC0831, 0x3C83126F);
            p.coverWidth = Set(u ? r(0x3C4CCCCD, 0x3C23D70A) : FloatBits(0x3C800000));
        }
        if (!u && v) { p.points = Points::Restore; break; }
        pt(Points::Replace, 4, Relative::GameUi, 4,
            !v ? 2.f : request.element == Element::ItemTexture ? r(0x3DE147AE, 0x3DA0C49C) :
                float(request.index & 1u) * r(0x3CF5C28F, 0x3CAE147B) + r(0x3DC7AE14, 0x3D8B4396),
            request.element == Element::ItemTexture ? FloatBits(0xBE333333) :
                float(request.count >> 1) * .039f - .32f - float(request.index >> 1) * .039f);
        break;
    case Element::MinimapButton: {
        static constexpr uint32_t y[] = { 0xBEE978D5, 0xBEF4BC6A, 0xBEFF7CEE, 0xBF05A1CB, 0xBF0C8B44 };
        setOrRestoreW(0x3C83126F, 0x3C449BA6);
        if (!u && v) { p.points = Points::Restore; break; }
        merge(0, Relative::GameUi, 0, v ? r(0x3E5DB22D, 0x3E8B645A) : 2.f, FloatBits(y[request.index]));
        break;
    }
    case Element::UpperMenuButton:
        if (!v) break;
        setOrRestoreW(0x3D83126F, 0x3D3851EC);
        if (request.index == 0) { if (!u) p.points = Points::Restore; else merge(0, Relative::GameUi, 0, r(0x3DCCCCCD, 0x3E43D70A), 0); }
        break;
    case Element::BlackBar:
    case Element::ConsoleLeft:
    case Element::ConsoleRight:
        if (!u) { p.points = Points::Restore; break; }
        if (request.element == Element::BlackBar) {
            merge(3, Relative::Dialog, 6, r(0x3E800000, 0x3E970A3D), FloatBits(0x3E4CCCCD));
            merge(5, Relative::Dialog, 8, r(0xBE800000, 0xBE970A3D), FloatBits(0x3E4CCCCD));
        } else if (request.element == Element::ConsoleLeft) merge(7, Relative::Console, 7, consoleOffset, FloatBits(0x3E3851EC));
        else merge(7, Relative::ConsoleLeft, 1, -.098125f - consoleOffset, FloatBits(0x3A03126F));
        break;
    case Element::HeroStatusBar:
        if (v) p.width = Set(u ? r(0x3CE147AE, 0x3CA3D70A) : FloatBits(0x3D1BA5E3));
        break;
    case Element::ResourceRegion: {
        if (!v) break;
        if (request.index < 3) setOrRestoreW(0x3C4CCCCD, 0x3C23D70A);
        if (!u) { p.points = Points::Restore; break; }
        static constexpr uint32_t normal[] = { 0xBC75C28F, 0x3D4CCCCD, 0x3DEB851F, 0xBE9851EC, 0xBE6E147B, 0xBE2B851F, 0xBDBD70A4 };
        static constexpr uint32_t wide[] = { 0xBCCCCCCD, 0x3CB020C5, 0x3D851EB8, 0xBEA66666, 0xBE8F5C29, 0xBE7126E9, 0xBE30A3D7 };
        const auto a = request.index < 3 ? 0u : 2u;
        merge(a, Relative::ResourceBar, a, r(normal[request.index], wide[request.index]), FloatBits(0xBB4CCCCD));
        break;
    }
    case Element::ResourceExtraFont:
        if (v) merge(1, Relative::GameUi, 1, FloatBits(request.index ? 0x3D19999A : 0xBD3851EC), FloatBits(0xBDCCCCCD));
        break;
    default: return false;
    }
    output = p; return true;
}
}

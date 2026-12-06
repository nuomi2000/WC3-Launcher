struct UpgradeReference { UpgradePlan::Relative role; Record frame; };
Record UpgradeRelative(UpgradePlan::Relative role) {
    const auto ui = g_layoutUi;
    if (!Root(ui) || ui != g_host.ui()) return {};
    if (role == UpgradePlan::Relative::GameUi) {
        Record r; r.object = ui; r.body = ui + 0xB4; r.vtable = Game::Ptr(ui, 0); r.bodyVtable = Game::Ptr(r.body, 0);
        return Identity(r) ? r : Record{};
    }
    using R = UpgradePlan::Relative;
    const uintptr_t object = role == R::Console ? InfoConsole(ui) : role == R::PortraitParent ? Game::Ptr(ui, 0x424) :
        role == R::Dialog ? Game::Ptr(ui, 0x41C) : role == R::ConsoleLeft ? Game::Ptr(ui, 0x3E4) : role == R::ResourceBar ? ResourceBar(ui) : 0;
    const auto r = Describe(object);
    const bool frame = role == R::PortraitParent || role == R::Dialog;
    if (!r.body || r.frame != frame) return {};
    if (frame && !IsFrameType(r, 0x95A760, 0x95A848)) return {};
    if ((role == R::ConsoleLeft && r.vtable != Img(0x95CF38)) || (role == R::ResourceBar && r.vtable != Img(0x993E54))) return {};
    return r;
}
bool SameFrameRecord(const Record& a, const Record& b) {
    return a.object == b.object && a.body == b.body && a.vtable == b.vtable && a.bodyVtable == b.bodyVtable;
}
bool ValidUnitScalar(const UpgradePlan::Dimension& d) {
    return d.action <= UpgradePlan::Scalar::Set && (d.action != UpgradePlan::Scalar::Set || (std::isfinite(d.value) && d.value > 0 && d.value <= 2));
}
bool UpgradeLayoutOnly(const UpgradePlan::Plan& plan) {
    using namespace UpgradePlan;
    if (plan.points > Points::Replace || !ValidUnitScalar(plan.width) || !ValidUnitScalar(plan.height) || plan.anchorCount > plan.anchors.size() ||
        plan.modelXScale.action != Scalar::Keep || plan.coverWidth.action != Scalar::Keep || plan.visibility != Visibility::Keep ||
        ((plan.points == Points::Keep || plan.points == Points::Restore) && plan.anchorCount)) return false;
    unsigned occupied = 0;
    for (unsigned i = 0; i < plan.anchorCount; ++i) {
        const auto& a = plan.anchors[i];
        if (a.point > 8 || a.relativePoint > 8 || a.relative > Relative::ResourceBar || !std::isfinite(a.x) || !std::isfinite(a.y) || (occupied & (1u << a.point))) return false;
        occupied |= 1u << a.point;
    }
    return true;
}
bool UpgradeReferences(const std::array<UpgradeReference, 2>& refs, size_t count) {
    for (size_t i = 0; i < count; ++i) if (!SameFrameRecord(UpgradeRelative(refs[i].role), refs[i].frame) || !Identity(refs[i].frame)) return false;
    return true;
}
template <class ReferencesCurrent>
bool ApplyResolvedLayout(LayoutRecord& record, const UpgradePlan::Plan& plan, const std::array<Record, 2>& relatives, ReferencesCurrent&& referencesCurrent) {
    if (!UpgradeLayoutOnly(plan) || g_upgradeWriting || !LiveUi() || !LayoutCurrent(record)) return false;
    Hooks::ScopedFlag guard(g_upgradeWriting);
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch;
    for (unsigned i = 0; i < plan.anchorCount; ++i) if (!plan.anchors[i].absolute && !Identity(relatives[i])) return false;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto& dim = axis ? plan.height : plan.width; float value = 0;
        if (dim.action != UpgradePlan::Scalar::Keep && (!Game::Read(record.frame.body, 0x58 + axis * 4, value) || !std::isfinite(value))) return false;
    }
    auto safe = [&] {
        return epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch && LayoutCurrent(record) && g_active && !g_hidden && g_host.inGame() &&
            !Slot(record.slot).frame.referencesRetired && referencesCurrent() && epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch;
    };
    if (!safe() || !ApplyDimension(record, plan.width) || !safe() || !ApplyDimension(record, plan.height, false, DimensionAxis::Height) || !safe()) return false;
    if (plan.points == UpgradePlan::Points::Keep) return true;
    Anchors current{}; if (!ReadPoints(record.frame.body, current)) return false;
    record = Slot(record.slot);
    if (record.blocked) return true;
    if (record.frame.pointsOwned && !(current == record.frame.written)) {
        record.blocked = true; record.frame.pointsOwned = false; g_layout[record.slot] = record; return true;
    }
    if (plan.points == UpgradePlan::Points::Restore && !record.frame.pointsOwned) return true;
    if (!record.frame.pointsOwned) { record.frame.original = current; record.frame.referencesRetired = false; }
    Anchors wanted = plan.points == UpgradePlan::Points::Replace ? Anchors{} :
        (plan.points == UpgradePlan::Points::Restore || plan.points == UpgradePlan::Points::RestoreMerge) ? record.frame.original : current;
    for (unsigned i = 0; i < plan.anchorCount; ++i) {
        const auto& a = plan.anchors[i];
        wanted[a.point] = a.absolute ? Anchor{ true, true, 0, 0, 0, a.x, a.y } : Anchor{ true, false, relatives[i].body, relatives[i].bodyVtable, a.relativePoint, a.x, a.y };
    }
    if (!References(wanted) || !safe()) return false;
    if (current == wanted && plan.points == UpgradePlan::Points::Restore) record.frame.pointsOwned = false;
    g_layout[record.slot] = record;
    if (current == wanted) return true;
    Anchors partial{};
    auto publish = [&] {
        if (!safe()) return false;
        auto& r = Slot(record.slot); r.frame.written = partial; r.frame.pointsOwned = true; r.frame.writingPoints = false;
        return true;
    };
    auto after = [&] {
        if (!safe()) return false;
        Anchors actual{}; if (!ReadPoints(record.frame.body, actual)) return false;
        if (!(actual == partial)) { auto& r = Slot(record.slot); r.blocked = true; r.frame.pointsOwned = false; return false; }
        return true;
    };
    if (!publish()) return false; LayoutCall(g_api.clear, record.frame.body, 0u); if (!after()) return false;
    for (unsigned i = 0; i < wanted.size(); ++i) {
        const auto& a = wanted[i]; if (!a.present) continue;
        partial[i] = a; if (!publish()) return false;
        if (a.absolute) LayoutCall(g_api.absolute, record.frame.body, i, a.x, a.y, 0u);
        else LayoutCall(g_api.point, record.frame.body, i, a.relative, a.point, a.x, a.y, 0u);
        if (!after()) return false;
    }
    if (!safe()) return false; LayoutCall(g_api.refresh, record.frame.body, 0u); if (!after()) return false;
    auto& final = Slot(record.slot);
    if (plan.points == UpgradePlan::Points::Restore) final.frame.pointsOwned = false;
    record = final; return true;
}
bool ApplyNativeUpgradedLayout(LayoutRecord& record, const UpgradePlan::Plan& plan) {
    if (!UpgradeLayoutOnly(plan)) return false;
    std::array<Record, 2> relatives{}; std::array<UpgradeReference, 2> refs{}; size_t count = 0;
    for (unsigned i = 0; i < plan.anchorCount; ++i) if (!plan.anchors[i].absolute) {
        const auto role = plan.anchors[i].relative; relatives[i] = UpgradeRelative(role);
        if (!relatives[i].body) return false; refs[count++] = { role, relatives[i] };
    }
    return ApplyResolvedLayout(record, plan, relatives, [&] { return UpgradeReferences(refs, count); });
}

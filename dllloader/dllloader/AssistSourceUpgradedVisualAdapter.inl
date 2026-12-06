namespace Model = WfeSourceModel;
bool UpgradeModelTarget(const LayoutRecord& r, Model::Target& target) {
    target = {}; uintptr_t sprite = 0;
    if (r.frame.vtable == Img(0x994620)) sprite = r.frame.object;
    else if (Sig::VtableIn(g_image, r.frame.vtable, { 0x98F6A8, 0x990E44 })) {
        const unsigned off = r.frame.vtable == Img(0x990E44) ? 0x1D8 : 0x1A8;
        if (!Game::ProbeU32(r.frame.object, off)) return false;
        sprite = Game::Ptr(r.frame.object, off); if (!sprite) return true;
        if (!IsFrameType(Describe(sprite), 0x95A8A4, 0x95A994)) return false;
    } else return false;
    if (!Game::ProbeU32(sprite, 0x178)) return false;
    if (!Game::U32(sprite, 0x174)) return true;
    target = Model::Discover(g_image, sprite); return target.model != 0;
}
bool UpgradeCoverTarget(const LayoutRecord& r, Record& cover) {
    cover = {};
    if (!Sig::VtableIn(g_image, r.frame.vtable, { 0x98F6A8, 0x990E44 }) || !Game::ProbeU32(r.frame.object, 0x194)) return false;
    const auto object = Game::Ptr(r.frame.object, 0x194); if (!object) return true;
    cover = Describe(object);
    return cover.body && !cover.frame && !cover.region && cover.vtable == Img(0x95C8A4) && Game::Ptr(cover.object, 0x6C) == r.frame.object;
}
bool ApplyUpgradeModel(LayoutRecord& r, const UpgradePlan::Dimension& scale, bool restoring = false, const Model::Target* preflight = nullptr) {
    using UpgradePlan::Scalar;
    if (scale.action == Scalar::Keep) return true;
    if (!LayoutCurrent(r)) return false; r = Slot(r.slot);
    Model::Target target;
    if (preflight) target = *preflight;
    else if (!UpgradeModelTarget(r, target)) { if (!restoring) return false; r.model = {}; g_layout[r.slot] = r; return true; }
    if (!Model::Same(target, r.model.target)) {
        const auto& prev = r.model.target;
        if (!(target.model && target.sprite == prev.sprite && target.model == prev.model && target.vtable == prev.vtable && target.matrix == prev.matrix)) r.model = {};
        r.model.target = target;
    }
    if (!target.model) { g_layout[r.slot] = r; return true; }
    Model::Matrix current{}, wanted{}; if (!Memory::FastRead(target.matrix, current)) return false;
    if (r.model.owned && current != r.model.written) r.model.owned = false;
    if (scale.action == Scalar::Restore) {
        if (r.model.owned) { ++g_mutationSerial; if (!Memory::FastWrite(target.matrix, r.model.original)) return false; }
        r.model.owned = false; g_layout[r.slot] = r; return true;
    }
    if (!r.model.owned) r.model.original = current;
    if (!Model::ScaleX(r.model.original, scale.value, wanted)) return false;
    if (current == wanted) { g_layout[r.slot] = r; return true; }
    r.model.written = wanted; r.model.owned = true; g_layout[r.slot] = r; ++g_mutationSerial;
    return Memory::FastWrite(target.matrix, wanted);
}
bool ApplyUpgradeCover(LayoutRecord& r, const UpgradePlan::Dimension& width, bool restoring = false, const Record* preflight = nullptr) {
    if (width.action == UpgradePlan::Scalar::Keep) return true;
    if (!LayoutCurrent(r)) return false; r = Slot(r.slot);
    Record cover;
    if (preflight) cover = *preflight;
    else if (!UpgradeCoverTarget(r, cover)) { if (!restoring) return false; r.cover = {}; g_layout[r.slot] = r; return true; }
    if (!SameFrameRecord(cover, r.cover.frame)) { r.cover = {}; r.cover.frame = cover; }
    if (!cover.body) { g_layout[r.slot] = r; return true; }
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch;
    return ApplyOwnedFloat(r, cover.body + 0x58, width.action, width.value, r.cover.original, r.cover.written, nullptr, r.cover.owned, r.cover.blocked,
        [&] { ++g_mutationSerial; ++g_uiListSerial; g_api.refresh(cover.body, 0); ++g_uiListSerial; },
        [&] { Record now; return epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch && LayoutCurrent(r) &&
            (restoring || (g_active && !g_hidden && g_host.inGame())) && UpgradeCoverTarget(r, now) && SameFrameRecord(cover, now); });
}
bool ApplyUpgradeVisibility(LayoutRecord& r, UpgradePlan::Visibility visibility) {
    if (visibility == UpgradePlan::Visibility::Keep) return true;
    if (!LayoutCurrent(r) || (g_policyUi && g_policyUi != g_layoutUi)) return false;
    g_policyUi = g_layoutUi;
    auto found = g_policy.find(r.slot); PolicyRecord policy;
    if (found == g_policy.end() || !SameFrameRecord(found->second.frame, r.frame) || !Identity(found->second.frame)) {
        bool visible = false; if (!Visible(r.frame, visible)) return false;
        policy = { r.frame, r.slot, ++g_generation, visible, visible, false, false }; g_policy[r.slot] = policy;
    } else policy = found->second;
    bool current = false;
    if (!PolicyCurrent(policy) || !Visible(policy.frame, current)) return false;
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch;
    return CommitPolicyVisibility(policy, r.slot, current, visibility == UpgradePlan::Visibility::Show, true,
        [&] { return epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch && LayoutCurrent(r) && PolicyCurrent(policy) && g_active && !g_hidden && g_host.inGame(); }, false);
}
bool UpgradeVisualPreflight(const LayoutRecord& r, const UpgradePlan::Plan& plan, Model::Target* outModel = nullptr, Record* outCover = nullptr) {
    using namespace UpgradePlan;
    if (!ValidUnitScalar(plan.modelXScale) || !ValidUnitScalar(plan.coverWidth) || plan.visibility > Visibility::Show) return false;
    Model::Target model; Record cover;
    if (plan.modelXScale.action != Scalar::Keep) {
        if (!UpgradeModelTarget(r, model)) return false;
        if (model.model) for (const auto& [slot, other] : g_layout) {
            Model::Target live;
            if (slot != r.slot && other.model.owned && other.model.target.model == model.model && LayoutCurrent(other) &&
                UpgradeModelTarget(other, live) && live.model == model.model && live.vtable == model.vtable) return false;
        }
        if (model.model && plan.modelXScale.action == Scalar::Set) {
            Model::Matrix in{}, out{};
            if (!Memory::FastRead(model.matrix, in) || !Model::ScaleX(in, plan.modelXScale.value, out)) return false;
        }
    }
    if (plan.coverWidth.action != Scalar::Keep && (!UpgradeCoverTarget(r, cover) || (cover.body && !std::isfinite(Game::F32(cover.body, 0x58))))) return false;
    bool visible = false;
    const bool ok = plan.visibility == Visibility::Keep ||
        ((!g_policyUi || g_policyUi == g_layoutUi) && PolicyObject(g_layoutUi, r.slot) == r.frame.object && Visible(r.frame, visible));
    if (ok) { if (outModel) *outModel = model; if (outCover) *outCover = cover; }
    return ok;
}
bool ApplyNativeUpgradedElement(LayoutRecord& r, const UpgradePlan::Plan& plan) {
    if (g_upgradeWriting || g_busy || g_restoringLayout || g_restoringPolicy || !g_settings.InterfaceModification || !LiveUi() || !LayoutCurrent(r)) return false;
    auto layout = plan; layout.modelXScale = {}; layout.coverWidth = {}; layout.visibility = UpgradePlan::Visibility::Keep;
    Model::Target preModel{}; Record preCover{};
    if (!UpgradeLayoutOnly(layout) || !UpgradeVisualPreflight(r, plan, &preModel, &preCover)) return false;
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch, serialBefore = g_uiListSerial;
    if (!ApplyNativeUpgradedLayout(r, layout) || epoch != g_layoutEpoch || upgradeEpoch != g_upgradeEpoch || !LayoutCurrent(r)) return false;
    Hooks::ScopedFlag guard(g_upgradeWriting);
    if (g_uiListSerial != serialBefore) { preModel = {}; preCover = {}; if (!UpgradeVisualPreflight(r, plan, &preModel, &preCover)) return false; }
    const auto serialBeforeModel = g_uiListSerial;
    return ApplyUpgradeModel(r, plan.modelXScale, false, &preModel) &&
        ApplyUpgradeCover(r, plan.coverWidth, false, g_uiListSerial == serialBeforeModel ? &preCover : nullptr) &&
        ApplyUpgradeVisibility(r, plan.visibility);
}
bool RestoreUpgradedComponents(LayoutRecord& r) {
    auto refresh = [&] { if (!LayoutCurrent(r)) return false; r = Slot(r.slot); return true; };
    return refresh() && (!r.model.owned || ApplyUpgradeModel(r, { UpgradePlan::Scalar::Restore, 0 }, true)) &&
        refresh() && (!r.cover.owned || ApplyUpgradeCover(r, { UpgradePlan::Scalar::Restore, 0 }, true)) && refresh();
}

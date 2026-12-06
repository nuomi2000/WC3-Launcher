struct UpgradeTarget {
    UpgradePlan::Element element;
    unsigned slot = 0, index = 0, count = 0, primary = 0, secondary = 0;
    uintptr_t object = 0, parent = 0, ancestor = 0;
    int resourceFont = -1;
};
struct UpgradeResult { unsigned discovered = 0, applied = 0, skipped = 0; bool stopped = false; };
bool UpgradeVisible(UpgradePlan::Element element) {
    using E = UpgradePlan::Element;
    static constexpr struct { E element; bool WfeSettings::* flag; } kMap[] = {
        {E::Minimap,&WfeSettings::InterfaceMinimap}, {E::PeonBar,&WfeSettings::InterfacePeonBar},
        {E::Portrait,&WfeSettings::InterfacePortrait}, {E::TimeOfDay,&WfeSettings::InterfaceTimeOfDay},
        {E::AbilityBar,&WfeSettings::InterfaceAbilityBar}, {E::AbilityButton,&WfeSettings::InterfaceAbilityBar},
        {E::ItemTexture,&WfeSettings::InterfaceItemBar}, {E::ItemButton,&WfeSettings::InterfaceItemBar},
        {E::MinimapButton,&WfeSettings::InterfaceMinimapButtons}, {E::UpperMenuButton,&WfeSettings::InterfaceUpperMenuBar},
        {E::HeroButton,&WfeSettings::InterfaceHeroBar}, {E::HeroStatusBar,&WfeSettings::InterfaceHeroBar},
        {E::ResourceRegion,&WfeSettings::InterfaceResourceBar}, {E::ResourceExtraFont,&WfeSettings::InterfaceResourceBar} };
    for (const auto& e : kMap) if (e.element == element) return g_settings.*e.flag;
    return true;
}
void DiscoverUpgradeTargets(uintptr_t ui, unsigned& skipped, std::vector<UpgradeTarget>& targets) {
    using E = UpgradePlan::Element;
    targets.clear(); if (!Root(ui)) return;
    static constexpr UpgradeTarget kFixed[] = {
        {E::Minimap,0x3C0,0,0,0x99244C,0x992538}, {E::PeonBar,0x3E0,0,0,0x992C60}, {E::Portrait,0x3F4,0,0,0x9922FC,0x992424},
        {E::TimeOfDay,0x3F8,0,0,0x994620,0x994710}, {E::AbilityBar,0x3C8,0,0,0x990030}, {E::ItemTexture,kInventoryTexture,0,0,0x95CDC4},
        {E::BlackBar,0x3FC,0,0,0x98FCBC,0x98FDB8}, {E::ConsoleLeft,0x3E4,0,0,0x95CF38}, {E::ConsoleRight,0x3E8,0,0,0x95CF38} };
    for (auto t : kFixed) { t.object = LayoutObject(ui, t.slot); if (t.element == E::ItemTexture) t.parent = CoverParent(ui); targets.push_back(t); }
    for (unsigned i = 0; i < 5; ++i) targets.push_back({ E::MinimapButton, 0x408u + i * 4, i, 5, 0x95C9A4, 0, LayoutObject(ui, 0x408u + i * 4) });
    auto push = [&](E e, uintptr_t obj, unsigned idx, unsigned cnt, unsigned pri, uintptr_t par, uintptr_t anc = 0, int rf = -1) {
        targets.push_back({ e, unsigned(obj), idx, cnt, pri, 0, obj, par, anc, rf });
    };
    auto append = [&](const InventoryList& list, E element, unsigned primary, uintptr_t ancestor) {
        if (!list.valid) { ++skipped; return; }
        const auto n = unsigned(list.buttons.size());
        for (unsigned i = 0; i < n; ++i) push(element, list.buttons[i], i, n, primary, list.parent, ancestor);
    };
    append(CommandItems(ui), E::AbilityButton, 0x98F6A8, 0);
    append(InventoryItems(ui), E::ItemButton, 0x98F6A8, CoverParent(ui));
    append(MenuItems(ui), E::UpperMenuButton, 0, 0);
    const auto& heroes = HeroItems(ui);
    if (!heroes.valid) ++skipped;
    else for (unsigned i = 0, n = unsigned(heroes.buttons.size()); i < n; ++i) {
        const auto btn = heroes.buttons[i];
        push(E::HeroButton, btn, i, n, 0x990E44, heroes.parent);
        for (unsigned bar = 0; bar < 2; ++bar) if (const auto obj = Game::Ptr(btn, 0x1CC + bar * 4))
            push(E::HeroStatusBar, obj, i * 2 + bar, n * 2, 0x98F52C, btn, heroes.parent);
    }
    const auto& res = ResourceItems(ui);
    if (!res.valid) ++skipped;
    else {
        const auto n = unsigned(res.regions.size());
        for (unsigned i = 0; i < n; ++i) push(E::ResourceRegion, res.regions[i], i, n, 0, res.parent, 0, ResourceFont(res, res.regions[i]));
        for (unsigned i = 0; i < res.fonts.size(); ++i)
            if (res.fonts[i] && !Contains(res.regions, res.fonts[i])) push(E::ResourceExtraFont, res.fonts[i], i, 2, 0x95CE00, res.parent);
    }
}
std::vector<UpgradeTarget> DiscoverUpgradeTargets(uintptr_t ui, unsigned& skipped) {
    std::vector<UpgradeTarget> targets; DiscoverUpgradeTargets(ui, skipped, targets); return targets;
}
bool BindUpgradeTarget(const UpgradeTarget& target, LayoutRecord& record) {
    using E = UpgradePlan::Element;
    if (LayoutObject(g_layoutUi, target.slot) != target.object) return false;
    auto frame = Describe(target.object);
    const bool expectRegion = target.element == E::ItemTexture || target.element == E::ResourceRegion || target.element == E::ResourceExtraFont;
    if (!frame.body || (target.primary && frame.vtable != Img(target.primary)) ||
        frame.frame != (target.secondary != 0) || (target.secondary && frame.bodyVtable != Img(target.secondary)) ||
        frame.region != expectRegion || (target.parent && Game::Ptr(target.object, frame.region ? 0x74 : 0x6C) != target.parent)) return false;
    const auto found = g_layout.find(target.slot);
    if (found != g_layout.end() && SameFrameRecord(found->second.frame, frame) && found->second.parent == target.parent &&
        found->second.ancestor == target.ancestor && LayoutCurrent(found->second)) record = found->second;
    else {
        frame.generation = ++g_generation; record = { frame, target.slot, false };
        record.parent = target.parent; record.parentBody = Describe(target.parent).body;
        record.parentVtable = Game::Ptr(target.parent, 0); record.ancestor = target.ancestor;
        g_layout[target.slot] = record;
    }
    return LayoutCurrent(record);
}
UpgradeResult ApplyNativeUpgradedInterface(int aspectId, bool upgraded, bool fromPulse = false) {
    ++g_uiListSerial; UpgradeResult result;
    if (!LiveUi() || LayoutBusy(!fromPulse, true, true)) return result;
    struct Guard {
        explicit Guard(bool require) { g_upgradeControlling = true; g_upgradeRequireEnabled = require; g_upgradeBinding = {}; g_upgradeResources = nullptr; }
        ~Guard() { g_upgradeBinding = {}; g_upgradeResources = nullptr; g_upgradeControlling = g_upgradeRequireEnabled = false; }
    } guard(fromPulse && upgraded);
    if (!g_settings.InterfaceModification) { RestorePolicy(); RestoreLayout(); return result; }
    const auto ui = g_host.ui();
    if (!Root(ui) || !IsVtPair(ui, 0x98C3EC, 0x98C4D4)) return result;
    if (g_layoutUi != ui) { ClearLayoutRecords(); g_layoutUi = ui; }
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch;
    auto current = [&] {
        return epoch == g_layoutEpoch && upgradeEpoch == g_upgradeEpoch && LiveUi(ui) && g_layoutUi == ui &&
            g_settings.InterfaceModification && (!fromPulse || !upgraded || g_settings.InterfaceUpgraded) &&
            IsVtPair(ui, 0x98C3EC, 0x98C4D4);
    };
    if (!fromPulse) ApplyPolicy(false);
    if (!current()) { result.stopped = true; return result; }
    static std::vector<UpgradeTarget> targets; DiscoverUpgradeTargets(ui, result.skipped, targets);
    result.discovered = unsigned(targets.size());
    static ResourceList resources; resources = ResourceItems(ui); g_upgradeResources = &resources;
    static std::vector<uintptr_t> visited; visited.clear();
    for (const auto& target : targets) {
        if (!current()) { result.stopped = true; break; }
        g_upgradeBinding = { target.slot, target.index, target.count, target.element, target.resourceFont };
        LayoutRecord record; UpgradePlan::Plan plan;
        if (Contains(visited, target.object) || !BindUpgradeTarget(target, record) ||
            !UpgradePlan::Build({ target.element, aspectId, upgraded, UpgradeVisible(target.element), target.index, target.count }, plan)) { ++result.skipped; continue; }
        visited.push_back(target.object);
        if (upgraded && UpgradeVisible(target.element) && target.resourceFont >= 0) {
            UpgradePlan::Plan font;
            if (!UpgradePlan::Build({ UpgradePlan::Element::ResourceExtraFont, aspectId, true, true, unsigned(target.resourceFont), 2 }, font) ||
                plan.anchorCount + font.anchorCount > plan.anchors.size()) { ++result.skipped; continue; }
            const auto region = plan.anchors[0]; plan.anchors[0] = font.anchors[0]; plan.anchors[1] = region; plan.anchorCount = 2;
        }
        if (ApplyNativeUpgradedElement(record, plan)) ++result.applied; else ++result.skipped;
        if (!current() || !LayoutCurrent(record)) { result.stopped = true; break; }
    }
    return result;
}

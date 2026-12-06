namespace InfoBindings = WfeSourceInfoBindings;
namespace InfoPlan = WfeSourceInfoLayoutPlan;
namespace Font = WfeSourceFont;
struct InfoFontLease { uint64_t generation = 0; std::shared_ptr<Font::Owner> owner; };
std::unordered_map<unsigned, InfoFontLease> g_infoFonts;
const InfoBindings::CompleteSnapshot* g_infoPass = nullptr;
uint64_t g_infoPassEpoch = 0, g_infoPassLayoutEpoch = 0;
bool g_infoRequireUpgraded = false;
std::array<uint64_t, 2> g_infoCheckedSerial{{ uint64_t(-1), uint64_t(-1) }};
std::vector<InfoBindings::Target> g_infoMembers;
std::unique_ptr<Font::DefaultFontResolver> g_infoDefaultFont;
uintptr_t g_infoDefaultImage = 0;
struct InfoFontCall {
    bool bump;
    explicit InfoFontCall(bool b = true) noexcept : bump(b) { ++g_infoFontCalls; if (bump) ++g_infoNativeSerial; }
    ~InfoFontCall() { --g_infoFontCalls; if (bump) ++g_infoNativeSerial; }
};
bool InfoPassCurrent();
bool InfoMemberCurrent(const InfoBindings::Target& target) {
    if (!InfoPassCurrent()) return false;
    for (const auto& m : g_infoMembers)
        if (m.object == target.object && m.element == target.element && m.parent == target.parent && m.relative == target.relative) return true;
    return false;
}
void RetireFontOwner(const std::shared_ptr<Font::Owner>& owner) { ++g_mutationSerial; InfoFontCall call; owner->Retire(); }
void DrainInfoRestore() {
    if (!g_infoDeferredRestore || g_infoFontCalls || g_restoringLayout || g_upgradeWriting || g_upgradeControlling) return;
    const bool suspend = g_infoDeferredSuspend; g_infoDeferredRestore = g_infoDeferredSuspend = false; RestoreLayout(suspend);
}
bool InfoLayoutCurrent(const LayoutRecord& r, bool allowPass) {
    const auto& b = r.information;
    if (!b.ui || b.ui != g_layoutUi || Game::Ptr(b.ui, 0x428) != b.console || Game::Ptr(b.ui, 0x3C4) != b.info || Game::Ptr(b.info, 0x6C) != b.console) return false;
    if (b.target.element == InfoPlan::Element::InfoRoot)
        return r.frame.object == b.info && r.parent == b.console && IsVt(b.info, 0x99197C) &&
            Game::Writable(b.info, 0x154) && IsVt(b.console, 0x95C8A4) && Game::Writable(b.console, 0x98) && Game::U32(b.console, 4) == 9;
    if (allowPass && g_infoPass && !g_restoringLayout && g_infoPass->base.ui == b.ui && g_infoPass->base.panel == b.panel && g_infoPass->base.object == b.panelObject)
        return InfoMemberCurrent(b.target);
    return b.panel < InfoBindings::Panel::Count && Game::Ptr(b.info, 0x130 + unsigned(b.panel) * 4) == b.panelObject &&
        InfoBindings::ContainsTarget(g_image, b.ui, b.panel, b.target);
}
bool InfoPassFastValid() {
    const auto snapshot = g_infoPass;
    return snapshot && LiveUi() && g_settings.InterfaceModification && (!g_infoRequireUpgraded || g_settings.InterfaceUpgraded) &&
        g_infoPassEpoch == g_upgradeEpoch && g_infoPassLayoutEpoch == g_layoutEpoch && g_host.ui() == snapshot->base.ui && g_layoutUi == snapshot->base.ui;
}
bool VerifyInfoSnapshot(const InfoBindings::CompleteSnapshot& snapshot) {
    return g_upgradeWriting ? InfoBindings::MatchesStructure(g_image, snapshot) : InfoBindings::MatchesComplete(g_image, snapshot);
}
bool InfoPassCurrent() {
    const auto snapshot = g_infoPass;
    if (!InfoPassFastValid()) return false;
    auto& checked = g_infoCheckedSerial[g_upgradeWriting ? 1 : 0];
    if (!g_infoFontCalls && checked == g_infoNativeSerial) return true;
    const bool matches = VerifyInfoSnapshot(*snapshot);
    if (matches && !g_infoFontCalls) checked = g_infoNativeSerial;
    return matches;
}
struct InfoFontApi {
    bool (*initialize)(Font::Owner&, uintptr_t, Font::Owner::Gate) =
        [](Font::Owner& owner, uintptr_t object, Font::Owner::Gate gate) { return owner.Initialize(g_image, object, std::move(gate)); };
    bool (*read)(std::string&, Font::DefaultFontResolver::Gate) =
        [](std::string& value, Font::DefaultFontResolver::Gate gate) {
            if (!g_infoDefaultFont || g_infoDefaultImage != g_image.base) {
                auto resolver = std::make_unique<Font::DefaultFontResolver>();
                if (!resolver->Initialize(g_image)) return false;
                g_infoDefaultFont = std::move(resolver); g_infoDefaultImage = g_image.base;
            }
            return g_infoDefaultFont->Read(value, std::move(gate));
        };
} g_infoFontApi;
void DiscardInfoFonts() {
    auto leases = std::move(g_infoFonts); g_infoFonts.clear();
    for (const auto& [_, l] : leases) RetireFontOwner(l.owner);
}
void RestoreInfoFont(const LayoutRecord& r) {
    const auto found = g_infoFonts.find(r.slot);
    if (found == g_infoFonts.end() || found->second.generation != r.frame.generation) return;
    const auto owner = found->second.owner; ++g_mutationSerial; InfoFontCall call; owner->Restore();
}
bool RetireInfoFonts(uintptr_t body) {
    std::vector<std::shared_ptr<Font::Owner>> leases;
    const bool retired = LayoutCommon::EraseMatching(g_layout, [&](const auto& pair) {
        const auto& r = pair.second;
        if (!r.information.ui || (r.frame.body != body && !r.information.ancestors.contains(body))) return false;
        if (const auto font = g_infoFonts.find(pair.first); font != g_infoFonts.end()) { leases.push_back(font->second.owner); g_infoFonts.erase(font); }
        return true;
    });
    for (const auto& owner : leases) RetireFontOwner(owner);
    return retired;
}
bool BindInfoTarget(const InfoBindings::PlanSet& set, const InfoBindings::PlannedTarget& target, LayoutRecord& record) {
    const auto& b = set.bindings.base; const auto& t = target.binding;
    if (!InfoMemberCurrent(t)) return false;
    const auto frame = Describe(t.object); if (!frame.body) return false;
    LayoutRecord::InfoState::AncestorList ancestors; ancestors.push_back(b.ui + 0xB4); ancestors.push_back(b.console);
    for (auto parent = t.parent; parent != b.console; parent = Game::Ptr(parent, 0x6C)) {
        if (ancestors.size() >= 10 || !Game::Writable(parent, 0x98) || Game::U32(parent, 4) != 9 || ancestors.contains(parent)) return false;
        ancestors.push_back(parent);
    }
    const unsigned slot = t.element == InfoPlan::Element::InfoRoot ? 0x3C4u : unsigned(t.object);
    const auto found = g_layout.find(slot);
    if (found != g_layout.end() && SameFrameRecord(found->second.frame, frame) && LayoutCurrent(found->second)) record = found->second;
    else { record = {}; record.frame = frame; record.frame.generation = ++g_generation; record.slot = slot; }
    record.parent = t.parent; record.parentBody = Describe(t.parent).body; record.parentVtable = Game::Ptr(t.parent, 0); record.ancestor = 0;
    record.information = { b.ui, b.console, b.info, b.object, b.panel, t, ancestors };
    g_layout[slot] = record; return LayoutCurrent(record);
}
bool PrepareInfoFont(const LayoutRecord& r) {
    Font::Target input;
    if (!Font::PreflightRender(g_image, r.frame.object, input)) return false;
    if (const auto found = g_infoFonts.find(r.slot); found != g_infoFonts.end()) {
        if (found->second.generation == r.frame.generation) return true;
        const auto old = found->second.owner; g_infoFonts.erase(found); RetireFontOwner(old);
    }
    if (!LayoutCurrent(r)) return false;
    const auto slot = r.slot; const auto generation = r.frame.generation;
    auto owner = std::make_shared<Font::Owner>();
    if (!g_infoFontApi.initialize(*owner, r.frame.object, [slot, generation](bool restoring) {
        const auto cur = g_layout.find(slot);
        return Owner() && cur != g_layout.end() && cur->second.frame.generation == generation &&
            LayoutCurrent(cur->second, restoring) && (restoring || InfoPassCurrent());
    })) return false;
    g_infoFonts[slot] = { generation, owner }; return true;
}
bool InfoGeometry(const InfoBindings::PlannedTarget& target, UpgradePlan::Plan& plan, std::array<Record, 2>& relatives) {
    const auto& s = target.geometry;
    plan = {}; plan.points = s.points; plan.width = s.width; plan.height = s.height; plan.anchorCount = s.anchorCount;
    if (s.anchorCount > 2 || s.fontHeight.action > UpgradePlan::Scalar::Set ||
        (s.defaultFont ? (s.fontHeight.action != UpgradePlan::Scalar::Set || s.fontArgument > 3 || !ValidUnitScalar(s.fontHeight))
            : s.fontHeight.action != UpgradePlan::Scalar::Keep)) return false;
    for (unsigned i = 0; i < s.anchorCount; ++i) {
        const auto& a = s.anchors[i]; relatives[i] = Describe(target.relatives[i]);
        if (!relatives[i].body) return false;
        plan.anchors[i] = { a.point, UpgradePlan::Relative::GameUi, a.relativePoint, a.x, a.y, false };
    }
    return UpgradeLayoutOnly(plan);
}
struct InfoResult { unsigned discovered = 0, applied = 0; bool stopped = false; };
InfoResult ApplyNativeUpgradedInfo(InfoBindings::Panel panel, int aspectId, bool upgraded, bool fromPulse = false) {
    InfoResult result;
    if (!LiveUi() || LayoutBusy(!fromPulse, false, false)) return result;
    if (!g_settings.InterfaceModification) { RestoreLayout(); return result; }
    static InfoBindings::PlanSet set;
    if (!(panel == InfoBindings::Panel::Count ? InfoBindings::BuildRootPlan(g_image, g_host.ui(), aspectId, upgraded, g_settings.InterfaceInfoBar, set)
        : InfoBindings::BuildPlans(g_image, g_host.ui(), panel, aspectId, upgraded, g_settings.InterfaceInfoBar, set))) return result;
    if (g_layoutUi != set.bindings.base.ui) { ClearLayoutRecords(); g_layoutUi = set.bindings.base.ui; }
    struct Guard {
        explicit Guard(bool require) { g_upgradeControlling = true; g_infoRequireUpgraded = require; }
        ~Guard() { g_infoPass = nullptr; g_infoMembers.clear(); g_upgradeControlling = g_infoRequireUpgraded = false; DrainInfoRestore(); }
    } guard(fromPulse && upgraded);
    g_infoPass = &set.bindings; g_infoPassEpoch = g_upgradeEpoch; g_infoPassLayoutEpoch = g_layoutEpoch;
    static std::vector<InfoBindings::PlannedTarget> targets;
    targets.clear(); targets.push_back(set.root); targets.insert(targets.end(), set.targets.begin(), set.targets.end());
    g_infoCheckedSerial.fill(uint64_t(-1)); g_infoMembers.clear();
    for (const auto& t : targets) g_infoMembers.push_back(t.binding);
    result.discovered = unsigned(targets.size()); std::string defaultFont;
    struct PreparedInfoTarget { LayoutRecord record; UpgradePlan::Plan plan; std::array<Record, 2> relatives{}; };
    static std::vector<PreparedInfoTarget> prepared; prepared.clear(); prepared.reserve(targets.size());
    for (const auto& target : targets) {
        PreparedInfoTarget entry{};
        if (!InfoPassCurrent() || !BindInfoTarget(set, target, entry.record) || !InfoGeometry(target, entry.plan, entry.relatives)) return result;
        for (unsigned axis = 0; axis < 2; ++axis)
            if ((axis ? entry.plan.height : entry.plan.width).action != UpgradePlan::Scalar::Keep &&
                !std::isfinite(Game::F32(entry.record.frame.body, 0x58 + axis * 4))) return result;
        if (target.geometry.defaultFont && !PrepareInfoFont(entry.record)) return result;
        prepared.push_back(std::move(entry));
    }
    if (std::any_of(targets.begin(), targets.end(), [](const auto& t) { return t.geometry.defaultFont; })) {
        bool read = false, validatedAfterNative = false; unsigned gateCalls = 0;
        auto readGate = [&]() -> bool {
            const unsigned callIndex = gateCalls++;
            if (!InfoPassFastValid()) return false;
            auto& checked = g_infoCheckedSerial[g_upgradeWriting ? 1 : 0];
            if ((callIndex == 0 || validatedAfterNative) && checked == g_infoNativeSerial) return true;
            const bool matches = VerifyInfoSnapshot(*g_infoPass);
            if (matches) { checked = g_infoNativeSerial; if (callIndex >= 1) validatedAfterNative = true; }
            return matches;
        };
        { InfoFontCall call(false); read = g_infoFontApi.read(defaultFont, readGate); }
        if (!validatedAfterNative) ++g_infoNativeSerial;
        if (!read || !InfoPassCurrent()) return result;
    }
    const auto serialAfterPrep = g_infoNativeSerial, uiSerialAfterPrep = g_uiListSerial;
    for (size_t idx = 0; idx < targets.size(); ++idx) {
        const auto& target = targets[idx];
        LayoutRecord r; UpgradePlan::Plan plan; std::array<Record, 2> relatives{};
        if (g_infoNativeSerial == serialAfterPrep && g_uiListSerial == uiSerialAfterPrep) {
            if (!InfoPassCurrent()) { result.stopped = true; break; }
            r = prepared[idx].record; plan = prepared[idx].plan; relatives = prepared[idx].relatives;
        } else if (!InfoPassCurrent() || !BindInfoTarget(set, target, r) || !InfoGeometry(target, plan, relatives)) {
            result.stopped = true; break;
        }
        if (target.geometry.defaultFont) {
            const auto found = g_infoFonts.find(r.slot);
            if (found == g_infoFonts.end() || found->second.generation != r.frame.generation) { result.stopped = true; break; }
            const auto owner = found->second.owner;
            const Font::Value wanted{ defaultFont, target.geometry.fontHeight.value, target.geometry.fontArgument };
            if (!owner->MatchesApplied(wanted)) {
                ++g_mutationSerial; bool applied = false; { InfoFontCall call; applied = owner->Set(wanted); }
                if (!applied || !InfoPassCurrent()) { result.stopped = true; break; }
            }
        }
        if (!ApplyResolvedLayout(r, plan, relatives, [&] {
            if (!InfoPassCurrent()) return false;
            for (unsigned i = 0; i < target.geometry.anchorCount; ++i)
                if (!SameFrameRecord(Describe(target.relatives[i]), relatives[i])) return false;
            return true;
        })) { result.stopped = true; break; }
        ++result.applied;
    }
    return result;
}

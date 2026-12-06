namespace UpgradePlan = WfeSourceUpgradedLayoutPlan;
template <class Map> auto CopyValues(const Map& m) {
    std::vector<typename Map::mapped_type> v; v.reserve(m.size());
    for (const auto& p : m) v.push_back(p.second); return v;
}
Record Describe(uintptr_t object, bool world = false) {
    Record r; r.object = object; r.vtable = Game::Ptr(object, 0); r.world = world;
    if (!InImage(r.vtable, 0xD8)) return {};
    if (Sig::VtableIn(g_image, r.vtable, { 0x95CDC4, 0x95CE00 })) {
        if (!Game::ProbeU32(object, 0xC0)) return {};
        r.region = true; r.body = object; r.hide = Img(0xBF8D0); r.show = Img(0xBFA70);
        r.regionParent = Game::Ptr(object, 0x74); r.regionParentVtable = Game::Ptr(r.regionParent, 0);
        if (!InImage(r.regionParentVtable, 0x6C) || Game::Ptr(r.regionParentVtable, 0x64) != Img(0xB96B0) ||
            Game::Ptr(r.regionParentVtable, 0x68) != Img(0xBA100) || !Code(r.hide) || !Code(r.show)) return {};
    } else if (Game::Ptr(object, 0x44) == object) {
        if (!Game::ProbeU32(object, 0x164)) return {};
        r.frame = true; r.body = object + 0xB4; r.hide = Game::Ptr(r.vtable, 0xD0); r.show = Game::Ptr(r.vtable, 0xD4);
        if (!Code(r.hide) || !Code(r.show)) return {};
    } else {
        r.body = object; r.hide = Game::Ptr(r.vtable, 0x64); r.show = Game::Ptr(r.vtable, 0x68);
        if (r.hide != Img(0xB96B0) || r.show != Img(0xBA100) || !Game::ProbeU32(object, 0x94)) return {};
    }
    r.bodyVtable = Game::Ptr(r.body, 0);
    return Identity(r) && ReadPoints(r.body, r.original) && (world || Visible(r, r.originalVisible)) ? r : Record{};
}
template <size_t MaxNodes, class Fn>
int WalkRegionList(uintptr_t owner, unsigned limit, Fn&& fn) {
    if (!owner || !Game::ProbeU32(owner, 0xD8)) return -1;
    const auto sentinel = ~Memory::Add(owner, 0xD4); auto node = Game::Ptr(owner, 0xD8);
    LayoutCommon::SmallVec<uintptr_t, MaxNodes> visited{};
    for (unsigned i = 0; node && node != sentinel && i < limit; ++i) {
        if (node < 0x10000) return 0;
        if (!Game::ProbeU32(node, 8) || !visited.insert(node)) return -1;
        if (const int step = fn(i, node, Game::Ptr(node, 8)); step != 0) return step;
        node = Game::Ptr(node, 4);
    }
    return node && node != sentinel && node >= 0x10000 && Game::ProbeU32(node, 8) ? 2 : 0;
}
struct ConsoleTextureEntry { uintptr_t object = 0, node = 0; };
struct ConsoleTextureList : LayoutCommon::SmallVec<ConsoleTextureEntry, 9> {
    uintptr_t findNode(uintptr_t object) const noexcept {
        for (size_t i = 0; i < len; ++i) if (items[i].object == object) return items[i].node; return 0;
    }
};
ConsoleTextureList ConsoleTextures(uintptr_t ui) {
    ConsoleTextureList result{}; const auto console = Game::Ptr(ui, 0x428);
    if (!IsVt(console, 0x95C8A4) || Game::U32(console, 4) != 9) return {};
    const int rc = WalkRegionList<256>(console, 256, [&](unsigned, uintptr_t node, uintptr_t object) {
        if (!IsVt(object, 0x95CDC4)) return 0;
        if (!Game::ProbeU32(object, 0xC0) || Game::Ptr(object, 0x74) != console || result.findNode(object)) return -1;
        result.push_back({ object, node }); return result.size() == 9 ? 1 : 0;
    });
    return rc < 0 || rc == 2 ? ConsoleTextureList{} : result;
}
uintptr_t ReplayRoot(uintptr_t ui) {
    if (!Root(ui)) return 0;
    const auto command = Game::Ptr(ui, 0x3C8);
    if (!IsVt(command, 0x990030) || !Game::ProbeU32(command, 0x15C) || Game::U32(command, 4) != 9) return 0;
    const auto panel = Game::Ptr(command, 0x15C);
    if (!IsVt(panel, 0x993B34)) return 0;
    const auto r = Describe(panel);
    return r.body && !r.frame && r.vtable == Img(0x993B34) && Game::ProbeU32(panel, 0x158) && Game::Ptr(panel, 0x124) == Img(0x993BA4) ? panel : 0;
}
uintptr_t ReplayRegion(uintptr_t parent, unsigned index) {
    if (index >= 16) return 0;
    LayoutCommon::SmallVec<uintptr_t, 16> objects{}; uintptr_t found = 0;
    const int rc = WalkRegionList<16>(parent, index + 1, [&](unsigned i, uintptr_t, uintptr_t object) {
        const auto r = Describe(object);
        if (!r.body || !r.region || r.regionParent != parent || !objects.insert(object)) return -1;
        if (i == index) { found = object; return 1; } return 0;
    });
    return rc == 1 ? found : 0;
}
uintptr_t ReplayObject(uintptr_t ui, unsigned slot) {
    const auto panel = ReplayRoot(ui); if (!panel || !ReplaySlot(slot)) return 0;
    uintptr_t object = 0;
    if (slot == kReplayRoot) object = panel;
    else if (slot <= 0x1104) object = Game::Ptr(panel, 0x134 + (slot - 0x1101) * 4);
    else if (slot <= kReplayVision) object = Game::Ptr(panel, slot == kReplayStatus ? 0x130 : slot == 0x1106 ? 0x148 : slot == 0x1107 ? 0x14C : 0x158);
    else if (slot <= 0x1113) object = ReplayRegion(panel, slot - kReplayBackground);
    else {
        const auto status = Describe(Game::Ptr(panel, 0x130));
        if (!status.body || status.vtable != Img(0x95CABC) || !Game::ProbeU32(status.object, 0x120)) return 0;
        const auto node = Game::Ptr(status.object, 0x120); if (!Game::ProbeU32(node, 8)) return 0;
        const auto inner = Describe(Game::Ptr(node, 8));
        if (!inner.body || inner.frame || inner.vtable != Img(0x95C8A4)) return 0;
        object = ReplayRegion(inner.object, slot == kReplayFirstText ? 1 : 2);
    }
    const auto r = Describe(object);
    return r.body && r.vtable == Img(ReplayType(slot)) && r.frame == (slot == kReplayVision) && (!r.frame || r.bodyVtable == Img(0x95C46C)) ? object : 0;
}
uintptr_t ReplayParent(uintptr_t ui, unsigned slot) {
    const auto object = ReplayObject(ui, slot); if (!object) return 0;
    const auto r = Describe(object); if (r.frame) return ReplayRoot(ui);
    const auto parent = r.region ? r.regionParent : Game::Ptr(object, 0x6C);
    if (!parent) return ReplayRoot(ui);
    const auto p = Describe(parent); return p.body && !p.frame && !p.region ? parent : 0;
}
uintptr_t PolicyObject(uintptr_t ui, unsigned slot) {
    if (ReplaySlot(slot)) return ReplayObject(ui, slot);
    if (slot < 0x10000) return Game::Ptr(ui, slot);
    const auto console = Game::Ptr(ui, 0x428);
    return IsVt(console, 0x95C8A4) && Game::Ptr(uintptr_t(slot), 0x74) == console ? uintptr_t(slot) : 0;
}
bool BoardSlot(unsigned slot) { return slot == 0x3A8 || slot == 0x3AC; }
uintptr_t BoardObject(uintptr_t ui, unsigned slot) {
    const auto object = Game::Ptr(ui, slot); const auto frame = Describe(object);
    return BoardSlot(slot) && IsFrameType(frame, slot == 0x3A8 ? 0x99293C : 0x99532C, slot == 0x3A8 ? 0x992A24 : 0x995414) &&
        Game::ProbeU32(object, slot == 0x3A8 ? 0x17C : 0x1B8) ? object : 0;
}
uintptr_t TypedUiChild(uintptr_t base, unsigned offset, DWORD vtableRva, unsigned tailOffset, uintptr_t expectedParent = 0) {
    const auto object = Game::Ptr(base, offset);
    return base && Game::ProbeU32(object, tailOffset) && IsVt(object, vtableRva) &&
        Game::U32(object, 4) == 9 && (!expectedParent || Game::Ptr(object, 0x6C) == expectedParent) ? object : 0;
}
uintptr_t CoverParent(uintptr_t ui) { return TypedUiChild(ui, 0x3C4, 0x99197C, 0x14C); }
uintptr_t InfoConsole(uintptr_t ui) { return TypedUiChild(ui, 0x428, 0x95C8A4, 0x94); }
uintptr_t InventoryParent(uintptr_t ui) { const auto info = CoverParent(ui); return TypedUiChild(info, 0x148, 0x991900, 0x130, info); }
struct InventoryList { uintptr_t parent = 0; std::vector<uintptr_t> buttons; bool valid = false; };
struct ResourceList { uintptr_t parent = 0; std::vector<uintptr_t> regions; std::array<uintptr_t, 2> fonts{}; bool valid = false; };
bool CanCacheUiLists() { return (g_pulsing || g_upgradeControlling) && !g_infoFontCalls; }
bool AppendUniqueButton(InventoryList& result, uintptr_t button, DWORD vtableRva, unsigned tailOffset) {
    if (!Game::ProbeU32(button, tailOffset) || !IsVt(button, vtableRva) ||
        Game::U32(button, 4) != 9 || Game::Ptr(button, 0x6C) != result.parent || Contains(result.buttons, button)) {
        result.buttons.clear(); return false;
    }
    result.buttons.push_back(button); return true;
}
void ReadInventoryItems(uintptr_t ui, InventoryList& result) {
    result.parent = InventoryParent(ui); result.buttons.clear(); result.valid = false;
    if (!result.parent) return;
    const auto count = Game::U32(result.parent, 0x12C), array = Game::Ptr(result.parent, 0x130);
    if (count > 32 || (count && (!Game::ProbeU32(array, 0) || !Game::ProbeU32(array, size_t(count) * 8 - 4)))) return;
    for (uint32_t i = 0; i < count; ++i) if (!AppendUniqueButton(result, Game::Ptr(array, i * 8 + 4), 0x98F6A8, 0x1B4)) return;
    result.valid = true;
}
void ReadGridItems(uintptr_t ui, unsigned slotOff, DWORD gridVtable, DWORD btnVtable, unsigned btnTail,
                   unsigned maxDim, unsigned maxTotal, bool allowEmpty, bool rejectRegion, InventoryList& result) {
    result.parent = 0; result.buttons.clear(); result.valid = false;
    if (!Root(ui)) return;
    result.parent = Game::Ptr(ui, slotOff); const auto grid = Describe(result.parent);
    if (!grid.body || grid.frame || (rejectRegion && grid.region) || grid.vtable != Img(gridVtable) || !Game::ProbeU32(result.parent, 0x154)) return;
    const auto rows = Game::U32(result.parent, 0x124), columns = Game::U32(result.parent, 0x128);
    if (rows > maxDim || columns > maxDim || (columns && rows > maxTotal / columns)) return;
    if (!rows || !columns) { result.valid = allowEmpty; return; }
    const auto array = Game::Ptr(result.parent, 0x154);
    if (!Game::ProbeU32(array, 0) || !Game::ProbeU32(array, size_t(rows) * 0x10 - 4)) return;
    for (unsigned row = 0; row < rows; ++row) {
        const auto vec = array + row * 0x10, buttons = Game::Ptr(vec, 8);
        if (Game::U32(vec, 4) != columns || !Game::ProbeU32(buttons, 0) || !Game::ProbeU32(buttons, size_t(columns) * 4 - 4)) { result.buttons.clear(); return; }
        for (unsigned col = 0; col < columns; ++col) if (!AppendUniqueButton(result, Game::Ptr(buttons, col * 4), btnVtable, btnTail)) return;
    }
    result.valid = true;
}
void ReadCommandItems(uintptr_t ui, InventoryList& r) { ReadGridItems(ui, 0x3C8, 0x990030, 0x98F6A8, 0x1B4, 96, 96, false, false, r); }
void ReadHeroItems(uintptr_t ui, InventoryList& r) { ReadGridItems(ui, 0x3DC, 0x990ED8, 0x990E44, 0x1D8, 32, 256, true, true, r); }
void ReadMenuItems(uintptr_t ui, InventoryList& result) {
    result.parent = 0; result.buttons.clear(); result.valid = false;
    if (!Root(ui)) return;
    result.parent = Game::Ptr(ui, 0x3D0); const auto bar = Describe(result.parent);
    if (!bar.body || bar.frame || bar.region || bar.vtable != Img(0x98EF64) || !Game::ProbeU32(result.parent, 0x160)) return;
    for (const auto offset : { 0x138u, 0x130u, 0x134u, 0x160u }) {
        const auto button = Game::Ptr(result.parent, offset); const auto frame = Describe(button);
        if (!frame.body || frame.frame || frame.region || Game::Ptr(button, 0x6C) != result.parent || Contains(result.buttons, button)) { result.buttons.clear(); return; }
        result.buttons.push_back(button);
    }
    result.valid = true;
}
uintptr_t ResourceBar(uintptr_t ui) {
    if (!Root(ui)) return 0;
    const auto object = Game::Ptr(ui, 0x3CC), type = Img(0x993E54);
    return Game::ProbeU32(object, 0x160) && Game::Ptr(object, 0) == type && Game::U32(object, 4) == 9 && Game::Ptr(object, 0x44) != object &&
        Game::Ptr(type, 0x64) == Img(0xB96B0) && Game::Ptr(type, 0x68) == Img(0xBA100) && Code(Img(0xB96B0)) && Code(Img(0xBA100)) ? object : 0;
}
bool ResourceRegion(uintptr_t object, uintptr_t parent, bool fontOnly = false) {
    const auto type = Game::Ptr(object, 0);
    return (type == Img(0x95CE00) || (!fontOnly && type == Img(0x95CDC4))) && Game::ProbeU32(object, 0xC0) && Game::U32(object, 4) == 9 && Game::Ptr(object, 0x74) == parent;
}
void ReadResourceItems(uintptr_t ui, ResourceList& result) {
    result.parent = ResourceBar(ui); result.regions.clear(); result.fonts = {}; result.valid = false;
    if (!result.parent) return;
    const int rc = WalkRegionList<7>(result.parent, 7, [&](unsigned, uintptr_t, uintptr_t object) {
        if (!ResourceRegion(object, result.parent) || Contains(result.regions, object)) return -1;
        result.regions.push_back(object); return 0;
    });
    if (rc < 0) { result.regions.clear(); return; }
    for (unsigned i = 0; i < 2; ++i) {
        const auto object = Game::Ptr(result.parent, 0x148 + i * 4); if (!object) continue;
        if (!ResourceRegion(object, result.parent, true) || (i && object == result.fonts[0])) { result.regions.clear(); result.fonts = {}; return; }
        result.fonts[i] = object;
    }
    result.valid = true;
}
template <class List, void (*Reader)(uintptr_t, List&)>
const List& CachedUiList(uintptr_t ui) { static LayoutCommon::UiListCache<List, Reader> c; return c.Get(ui, CanCacheUiLists(), g_uiListSerial); }
const InventoryList& InventoryItems(uintptr_t ui) { return CachedUiList<InventoryList, ReadInventoryItems>(ui); }
const InventoryList& CommandItems(uintptr_t ui) { return CachedUiList<InventoryList, ReadCommandItems>(ui); }
const InventoryList& HeroItems(uintptr_t ui) { return CachedUiList<InventoryList, ReadHeroItems>(ui); }
const InventoryList& MenuItems(uintptr_t ui) { return CachedUiList<InventoryList, ReadMenuItems>(ui); }
const ResourceList& ResourceItems(uintptr_t ui) { return CachedUiList<ResourceList, ReadResourceItems>(ui); }
int ResourceFont(const ResourceList& list, uintptr_t object) {
    for (unsigned i = 0; i < list.fonts.size(); ++i) if (list.fonts[i] && list.fonts[i] == object) return int(i);
    return -1;
}
uintptr_t LayoutButtonParent(uintptr_t ui, uintptr_t button) {
    if (Sig::VtableIn(g_image, Game::Ptr(button, 0), { 0x95CDC4, 0x95CE00 })) {
        const auto& list = ResourceItems(ui);
        return list.valid && (Contains(list.regions, button) || ResourceFont(list, button) >= 0) ? list.parent : 0;
    }
    const auto parent = Game::Ptr(button, 0x6C);
    if (parent && IsVt(parent, 0x990E44)) {
        const auto& heroes = HeroItems(ui);
        return heroes.valid && Contains(heroes.buttons, parent) && IsVt(button, 0x98F52C) &&
            (Game::Ptr(parent, 0x1CC) == button || Game::Ptr(parent, 0x1D0) == button) ? parent : 0;
    }
    static const InventoryList kEmpty{};
    const auto& items = parent && parent == InventoryParent(ui) ? InventoryItems(ui) :
        parent && Root(ui) && parent == Game::Ptr(ui, 0x3C8) ? CommandItems(ui) :
        parent && Root(ui) && parent == Game::Ptr(ui, 0x3D0) ? MenuItems(ui) :
        parent && Root(ui) && parent == Game::Ptr(ui, 0x3DC) ? HeroItems(ui) : kEmpty;
    return items.valid && Contains(items.buttons, button) ? items.parent : 0;
}
uintptr_t LayoutObject(uintptr_t ui, unsigned slot) {
    if (ReplaySlot(slot)) return ReplayObject(ui, slot);
    if (slot >= 0x10000) return LayoutButtonParent(ui, uintptr_t(slot)) ? uintptr_t(slot) : 0;
    if (slot == kInventoryCover || slot == kInventoryTexture) return Game::Ptr(CoverParent(ui), slot == kInventoryCover ? 0x14C : 0x150);
    return Game::Ptr(ui, slot);
}
bool PolicyCurrent(const PolicyRecord& r) {
    const auto found = g_policy.find(r.slot);
    return Owner() && g_policyUi == g_host.ui() && Root(g_policyUi) && found != g_policy.end() &&
        found->second.generation == r.generation && PolicyObject(g_policyUi, r.slot) == r.frame.object && Identity(r.frame) &&
        (ReplaySlot(r.slot) ? ReplayRoot(g_policyUi) == r.container && ReplayParent(g_policyUi, r.slot) == r.node && Game::Ptr(r.node, 0) == r.parentVtable :
        !r.container || (Game::Ptr(g_policyUi, 0x428) == r.container && Game::ProbeU32(r.node, 8) && Game::Ptr(r.node, 8) == r.frame.object));
}
bool CanShow(const Record& r) {
    if (r.frame || r.region) return true;
    uint32_t allowed = 0; uintptr_t parent = 0;
    return Game::Read(r.object, 0x90, allowed) && allowed && Game::Read(r.object, 0x6C, parent) && (!parent || (Game::Read(parent, 0x94, allowed) && allowed));
}
bool UpgradeBindingCurrent(const LayoutRecord& r);
bool LayoutCurrent(const LayoutRecord& r, bool restoring = false) {
    const auto found = g_layout.find(r.slot);
    if (!Owner() || g_layoutUi != g_host.ui() || !Root(g_layoutUi) || found == g_layout.end() ||
        found->second.frame.generation != r.frame.generation || !Identity(r.frame)) return false;
    if (r.information.ui) return InfoLayoutCurrent(r, !restoring);
    return LayoutObject(g_layoutUi, r.slot) == r.frame.object &&
        (ReplaySlot(r.slot) ? ReplayRoot(g_layoutUi) == r.ancestor && ReplayParent(g_layoutUi, r.slot) == r.parent && Game::Ptr(r.parent, 0) == r.parentVtable :
        (!r.parent || (r.slot == 0x3C4 ? InfoConsole(g_layoutUi) : r.slot >= 0x10000 ? LayoutButtonParent(g_layoutUi, r.frame.object) : CoverParent(g_layoutUi)) == r.parent) &&
        (!r.ancestor || (IsVt(r.parent, 0x990E44) ? Game::Ptr(g_layoutUi, 0x3DC) : CoverParent(g_layoutUi)) == r.ancestor)) && UpgradeBindingCurrent(r);
}
bool UpgradeBindingCurrent(const LayoutRecord& r) {
    if (!g_upgradeControlling || g_restoringLayout) return true;
    if (!g_settings.InterfaceModification || (g_upgradeRequireEnabled && !g_settings.InterfaceUpgraded) ||
        !Root(g_layoutUi) || !IsVtPair(g_layoutUi, 0x98C3EC, 0x98C4D4)) return false;
    if (g_upgradeBinding.slot != r.slot) return true;
    using E = UpgradePlan::Element;
    const auto e = g_upgradeBinding.element; const auto i = g_upgradeBinding.index;
    if (e == E::ResourceRegion || e == E::ResourceExtraFont) {
        const auto& list = ResourceItems(g_layoutUi);
        if (!list.valid || list.parent != r.parent || !g_upgradeResources ||
            list.regions != g_upgradeResources->regions || list.fonts != g_upgradeResources->fonts) return false;
        if (e == E::ResourceExtraFont) return i < list.fonts.size() && list.fonts[i] == r.frame.object && !Contains(list.regions, r.frame.object);
        return list.regions.size() == g_upgradeBinding.count && i < list.regions.size() &&
            list.regions[i] == r.frame.object && ResourceFont(list, r.frame.object) == g_upgradeBinding.resourceFont;
    }
    if (e == E::HeroStatusBar) {
        const auto& list = HeroItems(g_layoutUi);
        return list.valid && list.buttons.size() * 2 == g_upgradeBinding.count && i / 2 < list.buttons.size() &&
            list.buttons[i / 2] == r.parent && Game::Ptr(r.parent, 0x1CC + (i % 2) * 4) == r.frame.object;
    }
    if (e != E::AbilityButton && e != E::ItemButton && e != E::UpperMenuButton && e != E::HeroButton) return true;
    const auto& list = e == E::AbilityButton ? CommandItems(g_layoutUi) : e == E::ItemButton ? InventoryItems(g_layoutUi)
        : e == E::HeroButton ? HeroItems(g_layoutUi) : MenuItems(g_layoutUi);
    return list.valid && list.parent == r.parent && list.buttons.size() == g_upgradeBinding.count && i < list.buttons.size() && list.buttons[i] == r.frame.object;
}
bool WritePolicyLayout(const LayoutRecord& r, const Anchors& points, bool restoring = false) {
    const auto epoch = g_layoutEpoch;
    return WriteLayout(r.frame, points, [&] {
        return epoch == g_layoutEpoch && LayoutCurrent(r) && References(points) &&
            !Slot(r.slot).frame.referencesRetired && (restoring || (g_active && !g_hidden && g_host.inGame()));
    });
}
enum class DimensionAxis { Width, Height };
bool ApplyDimension(LayoutRecord& r, const UpgradePlan::Dimension& dimension, bool restoring = false, DimensionAxis axis = DimensionAxis::Width);
bool RestoreUpgradedComponents(LayoutRecord& r);
void RestoreLayout(bool suspend = false) {
    ++g_uiListSerial;
    if (g_infoFontCalls) { g_infoDeferredSuspend = g_infoDeferredRestore ? (g_infoDeferredSuspend && suspend) : suspend; g_infoDeferredRestore = true; return; }
    if (g_restoringLayout) return;
    struct RestoreGuard { RestoreGuard() { g_restoringLayout = true; } ~RestoreGuard() { g_restoringLayout = false; DrainInfoRestore(); } } guard;
    const auto epoch = g_layoutEpoch;
    for (auto r : CopyValues(g_layout)) {
        if (epoch != g_layoutEpoch) break;
        RestoreInfoFont(r);
        if (epoch != g_layoutEpoch) break;
        if (!RestoreUpgradedComponents(r)) continue;
        ApplyDimension(r, { UpgradePlan::Scalar::Restore, 0 }, true);
        ApplyDimension(r, { UpgradePlan::Scalar::Restore, 0 }, true, DimensionAxis::Height);
        Anchors current{};
        if (r.frame.pointsOwned && LayoutCurrent(r) && ReadPoints(r.frame.body, current) &&
            (r.frame.writingPoints || current == r.frame.written)) WritePolicyLayout(r, r.frame.original, true);
        if (suspend && LayoutCurrent(r)) { auto& f = Slot(r.slot).frame; f.pointsOwned = f.writingPoints = false; }
    }
    if (!suspend || epoch != g_layoutEpoch || !g_active || g_layoutUi != g_host.ui() || !Root(g_layoutUi)) { ClearLayoutRecords(); g_layoutUi = 0; }
}
using Game::FloatBits;
bool CursorCoordinates(float& x, float& y) {
    const bool customPointer = g_pointer.cursor != GetCursorPos;
    if (customPointer) ++g_uiListSerial;
    const auto window = g_pointer.window(); POINT point{}; RECT rect{}; auto top = window;
    if (window && IsWindow(window) && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD)) {
        if (const HWND root = GetAncestor(window, GA_ROOT)) {
            DWORD wp = 0, rp = 0;
            const DWORD wt = GetWindowThreadProcessId(window, &wp), rt = GetWindowThreadProcessId(root, &rp);
            if (wt && rt == wt && rp == wp) top = root;
        }
    }
    const bool ok = window && g_pointer.foreground() == top && !g_pointer.iconic(top) &&
        g_pointer.cursor(&point) && g_pointer.client(window, &point) && g_pointer.rect(window, &rect);
    if (customPointer) ++g_uiListSerial;
    const auto width = int64_t(rect.right) - rect.left, height = int64_t(rect.bottom) - rect.top;
    if (!ok || width <= 0 || height <= 0) return false;
    x = (std::clamp)(float(int64_t(point.x) - rect.left) * .8f / float(width), 0.f, 1.f);
    y = (std::clamp)(float(int64_t(point.y) - rect.top) * .6f / float(height) - .0075f, 0.f, 1.f);
    return std::isfinite(x) && std::isfinite(y);
}
bool ScaledSize(const Record& r, float& width, float& height) {
    float scale = 0, w = 0, h = 0;
    if (!r.body || Game::Ptr(r.bodyVtable, 0x18) != Img(0xBCE40) || Game::Ptr(r.bodyVtable, 0x1C) != Img(0xBCDF0) ||
        !Game::Read(r.body, 0x58, w) || !Game::Read(r.body, 0x5C, h) || !Game::Read(r.body, 0x60, scale) ||
        !std::isfinite(w) || !std::isfinite(h) || !std::isfinite(scale) || w < 0 || h < 0 || scale <= 0 || w > 2 || h > 2 || scale > 8) return false;
    width = w * scale; height = h * scale;
    return std::isfinite(width) && std::isfinite(height);
}
bool SetSingleAnchor(Anchors& wanted, unsigned pt, uintptr_t rel, uintptr_t vt, unsigned rpt, float x, float y) {
    wanted = {}; wanted[pt] = { true, false, rel, vt, rpt, x, y }; return true;
}
bool DesiredLayout(const LayoutRecord& r, Anchors& wanted) {
    wanted = r.frame.original;
    const auto ui = g_layoutUi, body = ui + 0xB4, vt = Game::Ptr(body, 0);
    if (ReplaySlot(r.slot)) {
        unsigned pt = 0, rpt = 0; uintptr_t rel = 0; float x = 0, y = 0; bool ov = false;
        if (r.slot == kReplaySecondText) { rel = ReplayObject(ui, kReplayFirstText); pt = 3; rpt = 5; x = .04f; ov = true; }
        else if (!g_settings.InterfaceReplayPanel) {
            if (r.slot == kReplayRoot) { rel = body; pt = rpt = 8; x = 2; y = FloatBits(0x3B03126F); ov = true; }
            else if (r.slot >= 0x1111 && r.slot <= 0x1113) { rel = ReplayRoot(ui); pt = rpt = r.slot == 0x1111 ? 0 : 6; x = 2; y = r.slot == 0x1111 ? .001f : .045f; ov = true; }
        }
        if (ov) { if (!rel) return false; wanted[pt] = { true, false, rel, Game::Ptr(rel, 0), rpt, x, y }; }
        return ov || r.frame.pointsOwned;
    }
    if (r.slot == 0x3BC) {
        wanted = {}; wanted[2] = { true, false, body, vt, 2, 0, g_settings.InterfaceBlackBars ? -.02f : 0.f };
        wanted[6] = { true, false, body, vt, 6, 0, g_settings.InterfaceBlackBars ? .13f : 0.f }; return true;
    }
    if (BoardSlot(r.slot)) {
        Record rel; unsigned rpt = 2; float x = 0, y = 0;
        const auto hidden = Game::U32(ui, 0x3B0, 2); if (hidden > 1) return false;
        const auto multi = BoardObject(ui, 0x3AC);
        if (r.slot == 0x3AC && hidden) return true;
        if (r.slot == 0x3A8 && multi && !hidden && g_settings.InterfaceMultiboard) {
            const auto state = Game::U32(multi, 0x1B8, 2); if (state > 1) return false;
            rel = Describe(Game::Ptr(multi, state ? 0x1A4 : 0x198)); rpt = 8; y = FloatBits(0xBBA3D70A);
        } else if (Game::Ptr(ui, 0x39C)) { rel = Describe(Game::Ptr(Game::Ptr(ui, 0x3A0), 0)); rpt = 8; y = FloatBits(0xBA83126F); }
        else {
            rel = Describe(Game::Ptr(ui, 0x3BC), true); x = FloatBits(r.slot == 0x3A8 ? 0xBBA3D70A : 0x38D1B717);
            y = FloatBits(r.slot == 0x3A8 ? (g_settings.InterfaceBlackBars ? 0xBC75C28F : 0xBD0F5C29) : (g_settings.InterfaceBlackBars ? 0xBB51B717 : 0xBCC08312));
        }
        return rel.frame && Identity(rel) && SetSingleAnchor(wanted, 2, rel.body, rel.bodyVtable, rpt, x, y);
    }
    if (r.slot == kInventoryCover) { if (g_settings.InterfaceInventoryCover) return true; wanted = {}; wanted[8] = { true, true, 0, 0, 0, 2.f, 0.f }; return true; }
    if (r.slot == 0x3C8) return SetSingleAnchor(wanted, 8, body, vt, 8, g_settings.InterfaceAbilityBar ? -.0075f : 2.f, .002f);
    if (r.slot == kInventoryTexture || r.slot >= 0x10000) {
        if (g_settings.InterfaceItemBar) return true;
        float y = FloatBits(0xBE333333);
        if (r.slot >= 0x10000) {
            const auto& items = InventoryItems(ui); const auto found = std::find(items.buttons.begin(), items.buttons.end(), r.frame.object);
            if (!items.valid || found == items.buttons.end()) return false;
            y = float(items.buttons.size() >> 1) * .039f - .32f - float(size_t(found - items.buttons.begin()) >> 1) * .039f;
        }
        return SetSingleAnchor(wanted, 4, body, vt, 4, 2.f, y);
    }
    if (r.slot == 0x3C4 || r.slot == 0x3F4) {
        if (r.slot == 0x3C4 ? g_settings.InterfaceInfoBar : g_settings.InterfacePortrait) return true;
        const auto console = Describe(r.slot == 0x3C4 ? InfoConsole(ui) : Game::Ptr(ui, 0x428));
        return console.body && SetSingleAnchor(wanted, 6, console.body, console.bodyVtable, 6, r.slot == 0x3C4 ? -1.f : 1.f, r.slot == 0x3C4 ? 0.f : 1.f);
    }
    if (r.slot >= 0x408 && r.slot <= 0x418) {
        if (g_settings.InterfaceMinimapButtons) return true;
        static constexpr uint32_t y[] = { 0xBEE978D5u, 0xBEF4BC6Au, 0xBEFF7CEEu, 0xBF05A1CBu, 0xBF0C8B44u };
        return SetSingleAnchor(wanted, 0, body, vt, 0, 2.f, FloatBits(y[(r.slot - 0x408) / 4]));
    }
    float x = .8f, y = -.435f;
    if (!g_settings.InterfaceTooltip) { x = y = 2.f; }
    else if (g_settings.InterfaceMouseTooltip) {
        float w = 0, h = 0, ew = 0, eh = 0;
        if (!CursorCoordinates(x, y) || !ScaledSize(r.frame, w, h)) return false;
        const auto extra = Describe(Game::Ptr(ui, 0x16C));
        if (extra.body && !ScaledSize(extra, ew, eh)) ew = eh = 0;
        if (x < .4f) x += w + ew * .1f;
        if (y < .3f) y += h + eh * .5f;
        y = -y;
    }
    return SetSingleAnchor(wanted, 8, body, vt, 0, x, y);
}
bool ReplayWidth(unsigned slot, float& width) {
    const uint32_t bits = slot == kReplayBackground ? 0x3E83126F : slot >= 0x1101 && slot <= 0x1104 ? 0x3D03126F :
        slot == kReplayStatus ? 0x3E21CAC1 : slot == 0x1106 || slot == 0x1107 ? 0x3CA3D70A : slot == kReplayVision ? 0x3E27EF9E : 0;
    if (!bits) return false;
    width = FloatBits(bits); return true;
}
template <class PostCheck, class RefreshCall>
bool ApplyOwnedFloat(LayoutRecord& r, uintptr_t address, UpgradePlan::Scalar action, float value,
    float& original, float& written, bool* captured, bool& owned, bool& blocked, RefreshCall&& refresh, PostCheck&& postCheck) {
    using Scalar = UpgradePlan::Scalar;
    float current = 0;
    if (!Memory::FastRead(address, current) || !std::isfinite(current)) return false;
    if (owned && current != written) { owned = false; blocked = true; }
    g_layout[r.slot] = r;
    if (blocked || (action == Scalar::Restore && !owned)) return true;
    const float wanted = action == Scalar::Restore ? original : value;
    if (current == wanted) { if (action == Scalar::Restore) { owned = false; g_layout[r.slot] = r; } return true; }
    if (action == Scalar::Set && !owned) { original = current; if (captured) *captured = true; }
    owned = action == Scalar::Set; written = wanted; g_layout[r.slot] = r;
    if (!Memory::FastWrite(address, wanted)) return false;
    refresh();
    if (!postCheck()) return false;
    r = Slot(r.slot);
    if (Game::F32(address, 0) != wanted) { owned = false; blocked = true; g_layout[r.slot] = r; }
    return true;
}
bool ApplyDimension(LayoutRecord& r, const UpgradePlan::Dimension& dim, bool restoring, DimensionAxis axis) {
    using Scalar = UpgradePlan::Scalar;
    if (axis != DimensionAxis::Width && axis != DimensionAxis::Height) return false;
    if (dim.action == Scalar::Keep) return true;
    if ((dim.action != Scalar::Set && dim.action != Scalar::Restore) ||
        (dim.action == Scalar::Set && (!std::isfinite(dim.value) || dim.value <= 0 || dim.value > 2)) || !LayoutCurrent(r)) return false;
    r = Slot(r.slot);
    const bool height = axis == DimensionAxis::Height; const auto epoch = g_layoutEpoch;
    return ApplyOwnedFloat(r, r.frame.body + (height ? 0x5C : 0x58), dim.action, dim.value,
        height ? r.originalHeight : r.originalWidth, height ? r.writtenHeight : r.writtenWidth,
        &(height ? r.heightCaptured : r.widthCaptured), height ? r.heightOwned : r.widthOwned, height ? r.heightBlocked : r.widthBlocked,
        [&] { LayoutCall(g_api.refresh, r.frame.body, 0u); },
        [&] { return epoch == g_layoutEpoch && LayoutCurrent(r) && (restoring || (UpgradeBindingCurrent(r) && g_active && !g_hidden && g_host.inGame())); });
}
bool ApplyWidth(LayoutRecord& r) { float width = 0; return !ReplayWidth(r.slot, width) || ApplyDimension(r, { UpgradePlan::Scalar::Set, width }); }
void RestorePolicy(bool suspend = false) {
    ++g_uiListSerial;
    if (g_restoringPolicy) return;
    Hooks::ScopedFlag guard(g_restoringPolicy); const auto epoch = g_layoutEpoch;
    for (const auto& r : CopyValues(g_policy)) {
        if (epoch != g_layoutEpoch) break;
        bool visible = false;
        if (r.owned && PolicyCurrent(r) && Visible(r.frame, visible) && visible == r.written) {
            ++g_mutationSerial; ++g_uiListSerial; g_host.visibility(r.original ? r.frame.show : r.frame.hide, r.frame.object); ++g_uiListSerial;
        }
        if (suspend && PolicyCurrent(r)) g_policy.find(r.slot)->second.owned = false;
    }
    if (!suspend || epoch != g_layoutEpoch || !g_active || g_policyUi != g_host.ui() || !Root(g_policyUi)) { g_policy.clear(); g_policyUi = 0; }
}
template <class PostValid>
bool CommitPolicyVisibility(PolicyRecord& r, unsigned slot, bool visible, bool wanted, bool captureOriginal, PostValid&& postValid, bool checkCanShowOnFail) {
    if (r.owned && visible != r.written) { r.blocked = true; r.owned = false; g_policy[slot] = r; return true; }
    if (r.blocked || visible == wanted || (wanted && !CanShow(r.frame))) return true;
    if (captureOriginal && !r.owned) r.original = visible;
    r.owned = true; r.written = wanted; g_policy[slot] = r;
    ++g_mutationSerial; ++g_uiListSerial; g_host.visibility(wanted ? r.frame.show : r.frame.hide, r.frame.object); ++g_uiListSerial;
    if (!postValid()) return false;
    auto& cur = g_policy.find(slot)->second;
    if (!Visible(cur.frame, visible)) return checkCanShowOnFail;
    if (visible != wanted) { cur.owned = false; cur.written = visible; cur.blocked = !checkCanShowOnFail || !wanted || CanShow(cur.frame); }
    return true;
}
void ApplyPolicy(bool boardsOnly = false) {
    ++g_uiListSerial;
    if (!g_settings.InterfaceModification) { RestorePolicy(); return; }
    const auto ui = g_host.ui();
    if (ui != g_policyUi || !Root(ui)) { g_policy.clear(); g_policyUi = Root(ui) ? ui : 0; }
    if (!g_policyUi) return;
    const auto epoch = g_layoutEpoch, upgradeEpoch = g_upgradeEpoch;
    ConsoleTextureList consoleTextures{};
    const bool keepReplay = Game::U32(ReplayRoot(ui), 0x94) == 1 ||
        std::any_of(g_policy.begin(), g_policy.end(), [](const auto& r) { return ReplaySlot(r.first); });
    static std::vector<PolicyTarget> targets; targets.clear();
    for (const auto& t : kPolicyTargets)
        if ((!boardsOnly || BoardSlot(t.slot)) && (keepReplay || !ReplaySlot(t.slot))) targets.push_back(t);
    if (!boardsOnly) {
        consoleTextures = ConsoleTextures(ui);
        for (const auto& e : consoleTextures) targets.push_back({ unsigned(e.object), 0x95CDC4, &WfeSettings::InterfaceConsole, false });
    }
    for (const auto& target : targets) {
        const auto slot = target.slot;
        if (epoch != g_layoutEpoch || (g_upgradeControlling && upgradeEpoch != g_upgradeEpoch) || !LiveUi(g_policyUi)) return;
        const auto object = PolicyObject(g_policyUi, slot);
        if (!IsVt(object, target.vtable)) { g_policy.erase(slot); continue; }
        auto frame = Describe(object);
        const bool badBoard = BoardSlot(slot) && (!BoardObject(g_policyUi, slot) || Game::U32(ui, 0x3B0, 2) > 1);
        if (!frame.body || frame.frame != target.frame || badBoard) { g_policy.erase(slot); continue; }
        auto found = g_policy.find(slot); PolicyRecord r;
        const auto texNode = frame.region ? consoleTextures.findNode(object) : 0;
        if (found == g_policy.end() || found->second.frame.object != object || !Identity(found->second.frame)) {
            bool visible = false; if (!Visible(frame, visible)) continue;
            r = { frame, slot, ++g_generation, visible, visible, false, false };
            if (frame.region) { r.container = Game::Ptr(g_policyUi, 0x428); r.node = texNode; }
            if (ReplaySlot(slot)) { r.container = ReplayRoot(g_policyUi); r.node = ReplayParent(g_policyUi, slot); r.parentVtable = Game::Ptr(r.node, 0); if (!r.node) continue; }
            g_policy[slot] = r;
        } else r = found->second;
        if (r.frame.region && r.node != texNode) { r.node = texNode; g_policy[slot] = r; }
        if (r.blocked || !PolicyCurrent(r)) continue;
        bool visible = false; if (!Visible(r.frame, visible)) continue;
        const bool wanted = (g_settings.*target.setting) && (!ReplaySlot(slot) || Game::U32(ReplayRoot(ui), 0x94) == 1) &&
            (!BoardSlot(slot) || (r.original && Game::Ptr(ui, 0x1AC) && (slot != 0x3AC || !Game::U32(ui, 0x3B0, 2))));
        if (!CommitPolicyVisibility(r, slot, visible, wanted, false,
            [&] { return epoch == g_layoutEpoch && (!g_upgradeControlling || upgradeEpoch == g_upgradeEpoch) && PolicyCurrent(r) && g_active && !g_hidden; }, true)) return;
    }
}
using DiscoveredRecordList = LayoutCommon::SmallVec<Record, 48>;
DiscoveredRecordList Discover(uintptr_t ui) {
    DiscoveredRecordList result{};
    const auto add = [&](uintptr_t obj) { if (auto r = Describe(obj); r.body) result.push_back(r); };
    for (const auto off : { 0x3D0,0x3CC,0x3E4,0x3FC,0x428,0x3F4,0x408,0x40C,0x410,0x414,0x418,0x3E0,0x3DC,0x3F8,0x3C0,0x3C8,0x3C4,0x3A8,0x3AC,0x1CC })
        add(Game::Ptr(ui, off));
    const auto info = Game::Ptr(ui, 0x3C4), commands = Game::Ptr(ui, 0x3C8), panel = Game::Ptr(info, 0x130);
    for (auto obj : { Game::Ptr(info, 0x14C), Game::Ptr(info, 0x150), Game::Ptr(commands, 0x15C), panel, Game::Ptr(panel, 0x16C) }) add(obj);
    for (const auto& e : ConsoleTextures(ui)) add(e.object);
    for (const auto slot : kReplaySlots) {
        const auto r = Describe(ReplayObject(ui, slot));
        if (r.body && std::none_of(result.begin(), result.end(), [&](const Record& cur) { return cur.body == r.body; })) result.push_back(r);
    }
    return result;
}

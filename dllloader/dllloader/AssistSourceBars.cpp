#include "AssistSourceBars.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceFrames.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include <optional>
#include <unordered_map>

namespace WfeSourceBars {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
namespace Frames = WfeSourceFrames;
using Construct = uintptr_t(__thiscall*)(uintptr_t, uintptr_t, uintptr_t, uint32_t);
using Update = void(__thiscall*)(uintptr_t, uintptr_t);
using Color = void(__thiscall*)(uintptr_t, const uint32_t*);
using Destroy = Delete; using Current = RealOut; using Level = int(__thiscall*)(uintptr_t);
struct Bindings {
    Allocate allocate = nullptr; Free free = nullptr; Construct construct = nullptr; Delete destroy = nullptr;
    Update update = nullptr; Unary hide = nullptr, show = nullptr; Flags layout = nullptr, layer = nullptr;
    Color color = nullptr; Absolute point = nullptr; RealOut current = nullptr; NodeLookup node = nullptr; Level level = nullptr; Replay replay = nullptr;
} g_api;
struct Record {
    uintptr_t health = 0, unit = 0, mana = 0, sprite = 0;
    uint64_t epoch = 0, manaGeneration = 0, positionedGeneration = 0, levelGeneration = 0;
    int lastLevel = -1;
    uint32_t originalColor = 0, lastColor = 0;
    float originalHeight = 0, writtenHeight = 0, lastX = 0, lastY = 0;
    bool nativeVisible = false, hidden = false, colored = false, sized = false, retired = false, refreshing = false, creatingMana = false;
    Frames::Text level;
};
GameImage g_image; WfeSettings g_settings; Palette g_palette;
struct CachedBarColors { uint32_t aggressive = 0, passive = 0, own = 0, ally = 0, enemy = 0, mana = 0; } g_colors;
DWORD g_thread = 0, g_updated = 0;
bool g_installed = false, g_sampled = false, g_pulsing = false, g_leaving = false, g_reloadPending = false;
uint64_t g_epoch = 0, g_destroySerial = 0;
decltype(&GetCurrentThreadId) g_threadId = GetCurrentThreadId;
decltype(&GetTickCount) g_tick = GetTickCount;
bool (*g_inGame)() = WfeSourceWindow::InGame;
std::unordered_map<uintptr_t, std::shared_ptr<Record>> g_records;
std::unordered_map<uintptr_t, Record*> g_mana;
struct AllianceCache { uintptr_t war3 = 0, local = 0, context = 0, node = 0; uint32_t tag0 = 0, tag1 = 0; uint64_t epoch = 0; } g_allianceCache;
thread_local unsigned g_callbacks = 0;
struct CallbackGuard { CallbackGuard() { ++g_callbacks; } ~CallbackGuard() { --g_callbacks; } };

bool Owner() { return g_thread && g_threadId() == g_thread; }
bool IsBarVisible(uintptr_t bar) { return Game::U32(bar, 0x94) != 0; }
bool Identity(uintptr_t bar) {
    if (bar < 0x10000u) return false;
    const auto expectedVt = g_image.Address(0x98F52C);
    if (!expectedVt) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(bar) != expectedVt) return false;
        (void)*reinterpret_cast<const volatile uintptr_t*>(bar + (0x158u - sizeof(uintptr_t)));
        return true;
    } __except (Memory::Exception(GetExceptionCode())) {
        return false;
    }
}
std::shared_ptr<Record> Tracked(uintptr_t health) { const auto it = g_records.find(health); return it != g_records.end() ? it->second : nullptr; }
bool Registered(const std::shared_ptr<Record>& item) { return item && !g_leaving && !item->retired && item->epoch == g_epoch && Tracked(item->health) == item; }
uintptr_t Node(uintptr_t tag) { return Game::LookupNode(g_api.node, tag); }
bool Unit(uintptr_t unit) { return Objects::ClassId(g_image, unit) == 0x2B773375 && Game::ValidTagNode(Node(Memory::Add(unit, 0xC))); }
uintptr_t Health(uintptr_t unit) {
    if (unit < 0x10000u) return 0;
    __try {
        const auto holder = *reinterpret_cast<const uintptr_t*>(unit + 0x50u);
        return holder >= 0x10000u ? *reinterpret_cast<const uintptr_t*>(holder + 0xCu) : 0;
    } __except (Memory::Exception(GetExceptionCode())) {
        return 0;
    }
}
float MaximumMana(uintptr_t unit) { const auto v = Game::F32(Node(Memory::Add(unit, 0xC0)), 0x84); return std::isfinite(v) && v > 0 ? v : 0; }
uint32_t RawColor(uint32_t argb) { return ((argb & 0x00FFFFFF) << 8) | (argb >> 24); }
bool HealthStillBound(const std::shared_ptr<Record>& item, uint64_t epoch) { return epoch == g_epoch && Identity(item->health) && Health(item->unit) == item->health; }
bool Live(const std::shared_ptr<Record>& item) {
    return item && !g_leaving && !item->retired && item->epoch == g_epoch && Identity(item->health) &&
        Unit(item->unit) && Health(item->unit) == item->health && !item->retired && item->epoch == g_epoch;
}
bool LiveAfterCallback(const std::shared_ptr<Record>& item, uint64_t ds) {
    if (!item || g_leaving || item->retired || item->epoch != g_epoch || !Identity(item->health) || Health(item->unit) != item->health) return false;
    return ds == g_destroySerial || (Unit(item->unit) && !item->retired && item->epoch == g_epoch && Health(item->unit) == item->health);
}
template <class Fn> bool CheckedCall(const std::shared_ptr<Record>& item, Fn&& fn) {
    const auto ds = g_destroySerial; fn(); return LiveAfterCallback(item, ds);
}
bool CurrentMana(const std::shared_ptr<Record>& item, uintptr_t mana, uint64_t gen) {
    if (!item || g_leaving || item->retired || item->epoch != g_epoch || item->mana != mana || item->manaGeneration != gen) return false;
    const auto found = g_mana.find(mana);
    return found != g_mana.end() && found->second == item.get() && Identity(mana);
}
void DropMana(const std::shared_ptr<Record>& item) {
    const auto mana = item->mana; item->mana = 0; ++item->manaGeneration; item->positionedGeneration = 0; g_mana.erase(mana);
    if (Identity(mana) && g_api.destroy) g_api.destroy(mana, 1);
}
void Retire(std::shared_ptr<Record> item, bool restore) {
    if (!item || item->retired) return;
    item->retired = true; g_records.erase(item->health);
    const auto epoch = g_epoch; DropMana(item); Frames::Destroy(item->level);
    if (!restore || !HealthStillBound(item, epoch)) return;
    if (item->sized && Game::F32(item->health, 0x5C) == item->writtenHeight) {
        Game::Write(item->health, 0x5C, item->originalHeight);
        if (g_api.layout) g_api.layout(item->health, 0);
    }
    if (!HealthStillBound(item, epoch)) return;
    if (item->colored && Game::Ptr(item->health, 0x134) == item->sprite && Game::U32(item->sprite, 0x68) == RawColor(item->lastColor)) {
        const auto argb = (item->originalColor >> 8) | (item->originalColor << 24);
        if (g_api.color) g_api.color(item->sprite, &argb);
    }
    if (HealthStillBound(item, epoch) && item->hidden && item->nativeVisible && !IsBarVisible(item->health) && Game::U32(item->health, 0x90) && g_api.show)
        g_api.show(item->health);
}
uintptr_t Parent() {
    if (const auto ui = Game::Global(g_image, 0xBE6350); Game::IsVt(g_image, ui, 0x98C3EC)) return ui;
    const auto top = Game::Global(g_image, 0xBBA0D0);
    return Game::IsVt(g_image, top, 0x95C768) ? top : 0;
}
void UpdateCachedColors() noexcept {
    g_colors = { Game::ParseHex32(g_settings.AggressiveHealthBarColor), Game::ParseHex32(g_settings.PassiveHealthBarColor),
        Game::ParseHex32(g_settings.OwnHealthBarColor), Game::ParseHex32(g_settings.AllyHealthBarColor),
        Game::ParseHex32(g_settings.EnemyHealthBarColor), Game::ParseHex32(g_settings.ManaBarColor) };
}
std::optional<uint32_t> HealthColor(uintptr_t unit) {
    const auto slot = Objects::OwnerSlot(g_image, unit);
    const auto war3 = Game::War3(g_image), player = Game::PlayerAt(war3, slot);
    if (!war3 || !player) return {};
    if (g_settings.HealthBarPlayerColors) {
        const auto color = Game::U32(player, 0x264, 16);
        return color < g_palette.size() ? std::optional<uint32_t>(g_palette[color]) : std::nullopt;
    }
    if (slot == 12 || slot == 15) return slot == 12 ? g_colors.aggressive : g_colors.passive;
    const auto local = Game::LocalPlayer(war3, g_api.replay && g_api.replay());
    if (!local) return {};
    if (player == local) return g_colors.own;
    const auto context = Game::Ptr(local, 0x38); uintptr_t alliance = 0; uint32_t pair[2]{};
    if (context && Game::Read(context, 0x40, pair) && pair[0] != 0xFFFFFFFF && pair[1] != 0xFFFFFFFF) {
        auto& c = g_allianceCache;
        if (c.node && c.epoch == g_epoch && c.war3 == war3 && c.local == local && c.context == context && c.tag0 == pair[0] && c.tag1 == pair[1])
            alliance = c.node;
        else if (g_api.node && (alliance = g_api.node(pair[0], pair[1])) != 0)
            c = { war3, local, context, alliance, pair[0], pair[1], g_epoch };
    }
    const auto ownerId = Game::U8(player, 0x30, 0xFF);
    if (!alliance || ownerId >= 16) return {};
    return (Game::U32(alliance, 0x78) & (1u << ownerId)) ? g_colors.ally : g_colors.enemy;
}
bool CreateMana(std::shared_ptr<Record> item) {
    if (!item || item->creatingMana || !g_api.allocate || !g_api.construct || !g_api.free) return false;
    Hooks::ScopedFlag guard(item->creatingMana);
    if (!Live(item)) return false;
    if (CurrentMana(item, item->mana, item->manaGeneration)) return true;
    constexpr const char* kTag = "SodaFatSourceManaBar";
    const auto genBefore = item->manaGeneration; const auto raw = g_api.allocate(0x158, kTag, 0, 0);
    if (!raw) return false;
    const auto freeRaw = [&] { g_api.free(raw, kTag, 0, 0); return false; };
    if (!Live(item) || item->manaGeneration != genBefore) return freeRaw();
    const auto mana = g_api.construct(raw, 0, item->unit, 0);
    if (!mana) return freeRaw();
    if (!Identity(mana)) return false;
    if (!Live(item)) { g_api.destroy(mana, 1); return false; }
    if (item->mana) g_mana.erase(item->mana);
    item->mana = mana; const auto gen = ++item->manaGeneration; item->positionedGeneration = 0; g_mana[mana] = item.get();
    if (g_api.layer) g_api.layer(mana, Game::U32(item->health, 0x84));
    return Live(item) && CurrentMana(item, mana, gen);
}
void SyncManaPosition(const std::shared_ptr<Record>& item, uintptr_t mana, uint64_t gen) {
    const auto health = item->health, point = Game::Ptr(health, 0xC);
    const auto x = Game::F32(point, 4), y = Game::F32(point, 8), actualHeight = Game::F32(health, 0x5C);
    const auto spacing = std::isfinite(actualHeight) && actualHeight > 0 && actualHeight <= .05f ? actualHeight : static_cast<float>(g_settings.HealthBarHeight);
    const auto targetY = y - (g_settings.HealthBar ? spacing + .002f : 0);
    if (point && std::isfinite(x) && std::isfinite(y) && g_api.point && (item->positionedGeneration != gen || item->lastX != x || item->lastY != targetY)) {
        item->positionedGeneration = gen; item->lastX = x; item->lastY = targetY;
        g_api.point(mana, 1, x, targetY, 1);
    }
}
bool RefreshMana(const std::shared_ptr<Record>& item, bool manaVisible, bool visible) {
    if (manaVisible && (!Identity(item->mana) || !g_mana.count(item->mana)))
        if (!CheckedCall(item, [&] { DropMana(item); CreateMana(item); })) return false;
    if (!Identity(item->mana)) return true;
    const auto mana = item->mana; const auto gen = item->manaGeneration;
    if (manaVisible) {
        if (!CheckedCall(item, [&] { if (g_api.update) g_api.update(mana, item->unit); }) || !CurrentMana(item, mana, gen)) return false;
        const auto width = Game::F32(item->health, 0x58), manaHeight = static_cast<float>(g_settings.ManaBarHeight);
        if (std::isfinite(width) && width > 0 && width <= 1 && (Game::F32(mana, 0x58) != width || Game::F32(mana, 0x5C) != manaHeight)) {
            if (Game::Write(mana, 0x58, width) && Game::Write(mana, 0x5C, manaHeight) && g_api.layout) g_api.layout(mana, 0);
            if (!CurrentMana(item, mana, gen)) return false;
        }
        SyncManaPosition(item, mana, gen);
        if (!CurrentMana(item, mana, gen)) return false;
        if (g_settings.ManaBarColors && g_api.color) {
            const auto sprite = Game::Ptr(mana, 0x134); const auto color = g_colors.mana;
            if (sprite && Objects::Method(g_image, sprite, 0x24) && Game::U32(sprite, 0x68) != RawColor(color)) {
                g_api.color(sprite, &color); if (!CurrentMana(item, mana, gen)) return false;
            }
        }
    }
    const auto visFn = manaVisible ? (!IsBarVisible(mana) ? g_api.show : nullptr) : (IsBarVisible(mana) ? g_api.hide : nullptr);
    return !visFn || (CheckedCall(item, [&] { visFn(mana); }) && item->nativeVisible == visible);
}
void Refresh(std::shared_ptr<Record> item, bool prevalidated = false) {
    if (!item || item->refreshing) return;
    if (!g_installed) UpdateCachedColors();
    Hooks::ScopedFlag guard(item->refreshing);
    if (!prevalidated && !Live(item)) return;
    const auto health = item->health, unit = item->unit;
    const auto height = Game::F32(health, 0x5C);
    if (!item->sized || height == item->writtenHeight) {
        if (!item->sized) item->originalHeight = height;
        const auto req = static_cast<float>(g_settings.HealthBarHeight);
        if ((!item->sized || height != req) && Game::Write(health, 0x5C, req)) {
            item->sized = true; item->writtenHeight = req;
            if (g_api.layout && !CheckedCall(item, [&] { g_api.layout(health, 0); })) return;
        }
    }
    if (g_settings.HealthBarColors && g_api.color) {
        const auto sprite = Game::Ptr(health, 0x134); uint32_t curCol = 0;
        if (sprite && Game::Read(sprite, 0x68, curCol) && ((item->colored && item->sprite == sprite) || Objects::Method(g_image, sprite, 0x24))) {
            const auto dsCol = g_destroySerial;
            if (const auto color = HealthColor(unit)) {
                if (!item->colored || item->sprite != sprite) { item->sprite = sprite; item->originalColor = curCol; }
                item->lastColor = *color; item->colored = true;
                if (curCol != RawColor(*color)) {
                    if (!LiveAfterCallback(item, dsCol) || Game::Ptr(health, 0x134) != sprite) return;
                    if (!CheckedCall(item, [&] { g_api.color(sprite, &item->lastColor); })) return;
                }
            }
        }
    }
    if (!g_settings.HealthBar && item->nativeVisible && IsBarVisible(health) && g_api.hide) {
        item->hidden = true; if (!CheckedCall(item, [&] { g_api.hide(health); })) return;
    }
    const bool hero = Game::IsHeroUnit(unit), visible = item->nativeVisible;
    const bool manaVisible = visible && g_settings.ManaBar && (!g_settings.ManaHeroesOnly || hero) && MaximumMana(unit) > 0;
    if (!RefreshMana(item, manaVisible, visible)) return;
    bool extended = g_settings.ExtendedBars && hero && visible && (g_settings.HealthBar || manaVisible);
    bool verifiedLive = false; uint64_t dsFinal = g_destroySerial;
    if (extended) {
        if (!Frames::Alive(item->level)) {
            const auto dsCreate = g_destroySerial;
            if (const auto parent = Parent()) {
                Frames::Style style; style.size = .011f;
                item->level = Frames::Create(parent, style); item->levelGeneration = 0; item->lastLevel = -1;
                if (!LiveAfterCallback(item, dsCreate)) { Frames::Destroy(item->level); return; }
                Frames::Point(item->level, 5, health, 3, -.003f, -.002f);
            }
            if (!LiveAfterCallback(item, dsCreate)) return;
        }
        const auto dsLevel = g_destroySerial; const auto level = g_api.level ? g_api.level(unit) : 0;
        extended = level > 0 && level <= 1000000;
        if (!LiveAfterCallback(item, dsLevel)) return;
        verifiedLive = true;
        if (extended && (item->levelGeneration != item->level.generation || item->lastLevel != level)) {
            item->levelGeneration = item->level.generation; item->lastLevel = level;
            char buf[16]{}; const int len = std::snprintf(buf, sizeof(buf), "%d", level); dsFinal = g_destroySerial;
            Frames::SetText(item->level, len > 0 ? std::string_view(buf, static_cast<size_t>(len)) : std::string_view{});
            verifiedLive = false;
        }
    }
    if ((extended || item->level.address) && (verifiedLive || LiveAfterCallback(item, dsFinal))) Frames::Show(item->level, extended);
}
std::shared_ptr<Record> Track(uintptr_t health, uintptr_t unit) {
    if (g_leaving) return nullptr;
    const auto epoch = g_epoch, ds = g_destroySerial;
    if (const auto found = g_records.find(health); found != g_records.end()) {
        if (found->second->unit == unit && !found->second->retired && found->second->epoch == g_epoch) return found->second;
        Retire(found->second, false);
    }
    if (g_leaving || epoch != g_epoch || ds != g_destroySerial) return nullptr;
    if (const auto current = Tracked(health)) return current->unit == unit && Registered(current) ? current : nullptr;
    auto item = std::make_shared<Record>();
    item->health = health; item->unit = unit; item->epoch = g_epoch; item->nativeVisible = IsBarVisible(health);
    g_records[health] = item; return item;
}
void __fastcall UpdateHook(uintptr_t bar, uintptr_t, uintptr_t unit) {
    CallbackGuard callback;
    if (!bar || !g_api.update) return;
    const bool owner = Owner();
    if (!owner || !g_settings.CustomBars) { g_api.update(bar, unit); return; }
    const auto epoch = g_epoch, ds = g_destroySerial;
    const auto prev = Tracked(bar);
    g_api.update(bar, unit);
    if (Owner() && !g_leaving && epoch == g_epoch && ds == g_destroySerial && (!prev || Registered(prev)) &&
        g_settings.CustomBars && g_inGame() && Identity(bar) && Unit(unit) && Health(unit) == bar) {
        auto target = (prev && prev->unit == unit && !prev->retired && prev->epoch == g_epoch) ? prev : Track(bar, unit);
        Refresh(std::move(target), true);
    }
}
uintptr_t __fastcall DestroyHook(uintptr_t bar, uintptr_t, uint32_t flags) {
    CallbackGuard callback;
    if (Owner()) {
        ++g_destroySerial;
        if (const auto found = g_records.find(bar); found != g_records.end()) Retire(found->second, false);
        if (const auto mana = g_mana.find(bar); mana != g_mana.end()) {
            if (Record* const item = mana->second) { item->mana = 0; ++item->manaGeneration; item->positionedGeneration = 0; }
            g_mana.erase(mana);
        }
    }
    return g_api.destroy ? g_api.destroy(bar, flags) : 0;
}
void RunVisibilityHook(uintptr_t bar, Unary original, bool showing) {
    CallbackGuard callback;
    if (!bar || Game::Ptr(bar, 0) != g_image.Address(0x98F52C)) { if (original) original(bar); return; }
    const bool owner = Owner(); const auto epoch = owner ? g_epoch : 0, ds = owner ? g_destroySerial : 0;
    auto item = owner && !g_records.empty() ? Tracked(bar) : nullptr;
    const bool wasNative = item && item->nativeVisible, wasVis = wasNative && !item->hidden;
    if (original) original(bar);
    if (!owner || !Owner() || g_leaving || epoch != g_epoch) return;
    if (!item && ds == g_destroySerial && !g_records.empty()) item = Tracked(bar);
    if (!Registered(item) || !Identity(bar)) return;
    const bool visible = IsBarVisible(bar);
    if (!showing) {
        if (!visible && !item->nativeVisible) return;
        item->nativeVisible = visible;
        if (item->nativeVisible) { Refresh(item); return; }
        if (Identity(item->mana) && IsBarVisible(item->mana) && g_api.hide) g_api.hide(item->mana);
        if (Registered(item) && !item->nativeVisible && item->level.address) Frames::Show(item->level, false);
        return;
    }
    item->nativeVisible = visible;
    const auto syncLiveMana = [&] { if (Identity(item->mana) && IsBarVisible(item->mana)) SyncManaPosition(item, item->mana, item->manaGeneration); };
    if (wasVis && visible && g_settings.HealthBar) { syncLiveMana(); return; }
    if (wasNative && visible && !g_settings.HealthBar && item->hidden) {
        const bool manaReady = !g_settings.ManaBar || (Identity(item->mana) && IsBarVisible(item->mana)) ||
            (!item->mana && ((g_settings.ManaHeroesOnly && !Game::IsHeroUnit(item->unit)) || MaximumMana(item->unit) <= 0));
        if (manaReady) {
            if (g_api.hide) g_api.hide(bar);
            if (Registered(item) && Identity(bar) && item->nativeVisible) syncLiveMana();
            return;
        }
    }
    Refresh(item);
}
void __fastcall HideHook(uintptr_t bar, uintptr_t) { RunVisibilityHook(bar, g_api.hide, false); }
void __fastcall ShowHook(uintptr_t bar, uintptr_t) { RunVisibilityHook(bar, g_api.show, true); }
bool Signatures(const GameImage& image) {
    return Sig::CheckAllocFree(image) && Sig::CheckCodes(image, {
        { 0x383F60, {0x55,0x8B,0xEC,0x6A,0xFF,0x68} }, { 0x38B310, {0x55,0x8B,0xEC,0x6A,0xFF,0x68} },
        { 0x3BD490, {0x55,0x8B,0xEC,0x83,0xEC,0xC} }, { 0xB96B0, {0x57,0x8B,0xF9} }, { 0xBA100, {0x56,0x8B,0xF1} },
        { 0xBFA30, {0x55,0x8B,0xEC,0x8B,0x55,8,0x0F,0xB6,0x42,3} }, { 0x3ADF0, {0x55,0x8B,0xEC,0x8B,0x51,0xC} },
        { 0x356430, {0x55,0x8B,0xEC,0x56,0x8B,0xF1} }, { 0x667A20, {0x8B,0x81,0xF0,1,0,0,0x85,0xC0} },
        { 0xBD630, {0x55,0x8B,0xEC} }, { 0xBD830, {0x55,0x8B,0xEC,0x53,0x8B,0x5D,8} },
        { 0x37350, {0x53,0x56,0x8B,0x35} }, { 0x30E9A0, {0xB9,0x0D,0,0,0,0xE8} } }) &&
        Sig::CheckPtrs(image, { { 0x98F52C + 0x74, 0x3BD490 }, { 0x98F52C + 8, 0x38B310 } });
}
bool Install() {
    return Hooks::AttachBatch({ Hooks::MakeEntry(g_api.update, UpdateHook), Hooks::MakeEntry(g_api.destroy, DestroyHook),
        Hooks::MakeEntry(g_api.hide, HideHook), Hooks::MakeEntry(g_api.show, ShowHook) });
}
bool CopyUnits(uintptr_t address, uintptr_t* dst, uint32_t count) {
    if (!count) return true;
    if (count > 65536 || !dst || !Memory::Range(address, count * sizeof(uintptr_t))) return false;
    __try { std::memcpy(dst, reinterpret_cast<const void*>(address), count * sizeof(uintptr_t)); return true; }
    __except (Memory::Exception(GetExceptionCode())) { return false; }
}
auto DisplaySettings(const WfeSettings& s) {
    return std::tie(s.AggressiveHealthBarColor, s.AllyHealthBarColor, s.CustomBars, s.EnemyHealthBarColor, s.ExtendedBars,
        s.HealthBar, s.HealthBarColors, s.HealthBarHeight, s.HealthBarPlayerColors, s.ManaBar, s.ManaBarColor,
        s.ManaBarColors, s.ManaBarHeight, s.ManaHeroesOnly, s.OwnHealthBarColor, s.PassiveHealthBarColor);
}
}
Palette DefaultPalette() {
    return { 0xFFFF0000,0xFF0000FF,0xFF00FFFF,0xFF550088,0xFFFFFF00,0xFFFF8800,0xFF00FF00,0xFFEE55BB,
             0xFF999999,0xFF77BBFF,0xFF116644,0xFF552200,0xFFF7A58B,0,0,0xFF2E2D2E };
}
void Pulse() {
    if (g_reloadPending && Owner() && !g_pulsing && !g_leaving) { g_reloadPending = false; Leaving(); }
    if (!Owner() || g_pulsing || g_leaving || !g_settings.CustomBars || !g_inGame()) return;
    const auto now = g_tick();
    if (g_sampled && now - g_updated < 150) return;
    const bool initialScan = !g_sampled; g_updated = now; g_sampled = true;
    Hooks::ScopedFlag guard(g_pulsing); const auto epoch = g_epoch;
    const auto current = [&] { return Owner() && epoch == g_epoch && !g_leaving && g_settings.CustomBars; };
    const auto count = Game::Global<uint32_t>(g_image, 0xBE6554);
    const auto units = Game::Global<uintptr_t>(g_image, 0xBE6558);
    if (count > 65536 || (!units && count) || (!count && g_records.empty())) return;
    static std::vector<uintptr_t> snapshot;
    try { snapshot.resize(count); } catch (const std::bad_alloc&) { return; }
    if (!CopyUnits(units, snapshot.data(), count)) return;
    if (!g_records.empty()) {
        static std::vector<uintptr_t> keys; keys.clear(); keys.reserve(g_records.size());
        for (const auto& [k, _] : g_records) keys.push_back(k);
        for (const auto key : keys) {
            if (!current()) return;
            if (const auto found = g_records.find(key); found != g_records.end() && !Live(found->second)) Retire(found->second, false);
        }
    }
    for (const auto unit : snapshot) {
        if (!current()) return;
        const auto health = Health(unit);
        if (!Identity(health) || (!initialScan && g_records.find(health) != g_records.end()) || !Unit(unit) || !current()) continue;
        if (Identity(health) && Health(unit) == health) Refresh(Track(health, unit), true);
    }
}
void Leaving() {
    if (!Owner() || g_leaving) return;
    Hooks::ScopedFlag guard(g_leaving); ++g_epoch; g_allianceCache = {};
    while (!g_records.empty()) Retire(g_records.begin()->second, true);
    g_mana.clear(); g_sampled = false;
}
bool CanReload() {
    if (!g_installed || !Owner() || g_pulsing || g_leaving || g_callbacks) return false;
    for (const auto& item : g_records) if (item.second->refreshing || item.second->creatingMana) return false;
    return true;
}
void PublishSettings(WfeSettings& settings) noexcept {
    const bool changed = DisplaySettings(g_settings) != DisplaySettings(settings);
    using std::swap; swap(g_settings, settings); UpdateCachedColors(); g_reloadPending = g_reloadPending || changed;
}
const char* Initialize(const WfeSettings& settings, const Palette& palette) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_installed, true, true, Signatures, &Initialize, image, "Source bars initialization rejected")) return err;
    if (g_installed) return nullptr;
    const Game::ImageBinder at{ image };
    g_image = image; g_settings = settings; UpdateCachedColors(); g_palette = palette; g_thread = g_threadId();
    g_api = { at[0x120628], at[0x1205CE], at[0x383F60], at[0x38B310], at[0x3BD490], at[0xB96B0], at[0xBA100],
        at[0xBD630], at[0x356430], at[0xBFA30], at[0xBD830], at[0x3ADF0], at[0x37350], at[0x667A20], at[0x30E9A0] };
    if (!Install()) return "Source stat-bar hook installation failed";
    g_installed = true;
    Hooks::OnRollback([] { g_installed = false; g_api = {}; g_image = {}; g_thread = 0; g_allianceCache = {}; });
    return nullptr;
}
}

#include "AssistSourceDamage.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include <cstdio>
#include <limits>

namespace WfeSourceDamage {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
struct Vector { float x = 0, y = 0, z = 0; };
using Damage = int(__thiscall*)(uintptr_t, float*, uintptr_t, uint32_t, uint32_t);
using Create = int(__thiscall*)(uintptr_t, const uint32_t*, const char*, const Vector*, float, const Vector*, float, float, int*, uint32_t, uint32_t, int);
using Lookup = uintptr_t(__thiscall*)(uintptr_t, uint32_t);
using Visible = int(__thiscall*)(uintptr_t, uint32_t, uint32_t, uint32_t);
using Ground = float(__fastcall*)(int, uint32_t, float, float, uint32_t);
using Remove = Flags;
struct Bindings {
    Damage damage = nullptr; Create create = nullptr; Lookup lookup = nullptr; Flags remove = nullptr;
    Visible visible = nullptr; Ground ground = nullptr; Replay replay = nullptr; NodeLookup node = nullptr;
} g_api;
struct Tag { uintptr_t manager = 0, address = 0, font = 0; uint64_t revision = 0; };
GameImage g_image; WfeSettings g_settings;
DWORD g_thread = 0; bool g_installed = false, g_drawing = false, g_leaving = false;
uint64_t g_drawEpoch = 0, g_epoch = 0; uint32_t g_physical = 0, g_magical = 0;
decltype(&GetCurrentThreadId) g_threadId = GetCurrentThreadId;
bool(*g_inGame)() = WfeSourceWindow::InGame;
struct TagTable {
    using value_type = std::pair<uint32_t, Tag>;
    std::array<value_type, 100> items{}; size_t len = 0;
    value_type* begin() noexcept { return items.data(); }
    value_type* end() noexcept { return items.data() + len; }
    const value_type* begin() const noexcept { return items.data(); }
    const value_type* end() const noexcept { return items.data() + len; }
    size_t size() const noexcept { return len; }
    bool empty() const noexcept { return len == 0; }
    value_type* find(uint32_t id) noexcept { for (size_t i = 0; i < len; ++i) if (items[i].first == id) return &items[i]; return end(); }
    const Tag& at(uint32_t id) const { for (size_t i = 0; i < len; ++i) if (items[i].first == id) return items[i].second; throw std::out_of_range("TagTable::at"); }
    Tag& operator[](uint32_t id) noexcept { if (auto* it = find(id); it != end()) return it->second; items[len] = { id, {} }; return items[len++].second; }
    void erase(value_type* it) noexcept { if (it >= begin() && it < end()) *it = items[--len]; }
    void erase(uint32_t id) noexcept { erase(find(id)); }
} g_tags;
std::atomic<uintptr_t> g_tagManager{0}; std::atomic<uint64_t> g_tagRevision{0};
std::array<std::atomic<uint64_t>, 100> g_tagRetired{};
void NativeTagRetired(uintptr_t manager, uint32_t id) {
    if (manager != g_tagManager.load(std::memory_order_acquire) || id >= g_tagRetired.size()) return;
    const auto revision = g_tagRevision.fetch_add(1, std::memory_order_acq_rel) + 1;
    auto prev = g_tagRetired[id].load(std::memory_order_relaxed);
    while (prev < revision && !g_tagRetired[id].compare_exchange_weak(prev, revision, std::memory_order_release, std::memory_order_relaxed)) {}
}
std::atomic<DWORD> g_reloadOwner{0}; unsigned g_callbacks = 0;
const char* NativeRequirements(const GameImage&, const WfeSettings&);
const char* (*g_validate)(const GameImage&, const WfeSettings&) = NativeRequirements;
double g_cachedAngle = std::numeric_limits<double>::quiet_NaN(), g_cachedSpeed = std::numeric_limits<double>::quiet_NaN();
Vector g_cachedVelocity{};
bool Owner() {
    const DWORD cur = GetCurrentThreadId();
    return g_reloadOwner.load(std::memory_order_acquire) == cur && g_installed && g_thread && g_threadId &&
        (g_threadId == &GetCurrentThreadId ? cur == g_thread : g_threadId() == g_thread);
}
struct CallbackGuard { CallbackGuard() { ++g_callbacks; ++g_epoch; } ~CallbackGuard() { --g_callbacks; } };
int __fastcall DamageHook(uintptr_t, uintptr_t, float*, uintptr_t, uint32_t, uint32_t);
void __fastcall RemoveHook(uintptr_t, uintptr_t, uint32_t);
uintptr_t War3() { return Game::War3(g_image); }
uintptr_t Manager() { const auto inst = Game::Ptr(War3(), 0x1C), base = Memory::Add(inst, 0x2C8); return inst && Game::ProbeSpan(base, 0x87) ? base : 0; }
using UnitIdentity = Game::UnitStamp;
inline bool CheckUnitSeh(const UnitIdentity& u) noexcept {
    const auto* p = reinterpret_cast<const uint32_t*>(u.address);
    if (p[0] != u.fields[0] || p[3] != u.fields[3] || p[4] != u.fields[4]) return false;
    if (u.node) { const auto* n = reinterpret_cast<const uint32_t*>(u.node); if (n[3] != 0x2B61676Cu || n[8] != 0u) return false; }
    return true;
}
inline bool ValidateContextMemorySeh(uintptr_t war3Addr, uintptr_t world, uintptr_t inst, const UnitIdentity& u0, const UnitIdentity& u1) noexcept {
    if (war3Addr < 0x10000u || world < 0x10000u || inst < 0x10000u || u0.address < 0x10000u || u1.address < 0x10000u) return false;
    if ((u0.node && u0.node < 0x10000u) || (u1.node && u1.node < 0x10000u)) return false;
    __try {
        return *reinterpret_cast<const uintptr_t*>(war3Addr) == world &&
            *reinterpret_cast<const uintptr_t*>(world + 0x1Cu) == inst && CheckUnitSeh(u0) && CheckUnitSeh(u1);
    }
    __except (Memory::Exception(GetExceptionCode())) { return false; }
}
struct DrawContext {
    uint64_t epoch = 0; uintptr_t world = 0, instance = 0, manager = 0; std::array<UnitIdentity, 2> units{};
    bool Current() const {
        return Owner() && !g_leaving && epoch == g_drawEpoch && world && instance && g_inGame() && epoch == g_drawEpoch &&
            ValidateContextMemorySeh(g_image.Address(0xBE4238), world, instance, units[0], units[1]) && epoch == g_drawEpoch;
    }
};
uintptr_t Node(uintptr_t tag) { return Game::LookupNode(g_api.node, tag); }
bool Unit(DrawContext& ctx, size_t index) {
    auto& unit = ctx.units[index];
    if (!ctx.Current() || Objects::ClassId(g_image, unit.address) != 0x2B773375) return false;
    unit.node = Node(Memory::Add(unit.address, 0xC)); return unit.node && ctx.Current();
}
uintptr_t Local(const DrawContext& ctx) {
    if (!g_api.replay) return 0;
    const auto r = g_api.replay();
    return ctx.Current() ? Game::LocalPlayer(ctx.world, r != 0) : 0;
}
uintptr_t OwnerOf(uintptr_t unit, const DrawContext& ctx) {
    const auto slot = Objects::OwnerSlot(g_image, unit); return ctx.Current() ? Game::PlayerAt(War3(), slot) : 0;
}
struct DamageAllianceCache {
    uintptr_t war3 = 0, local = 0, context = 0, node = 0;
    uint32_t tag0 = 0, tag1 = 0;
    uint64_t epoch = 0;
} g_allianceCache;
bool CachedAllianceBit(uintptr_t war3, uintptr_t local, uintptr_t owner, bool& allied) {
    const auto context = Game::Ptr(local, 0x38);
    uint32_t pair[2]{};
    if (!context || !Game::Read(context, 0x40, pair) || pair[0] == 0xFFFFFFFFu || pair[1] == 0xFFFFFFFFu) return false;
    uintptr_t alliance = 0;
    auto& c = g_allianceCache;
    if (c.node && c.epoch == g_drawEpoch && c.war3 == war3 && c.local == local &&
        c.context == context && c.tag0 == pair[0] && c.tag1 == pair[1]) {
        alliance = c.node;
    } else if (g_api.node && (alliance = g_api.node(pair[0], pair[1])) != 0) {
        c = { war3, local, context, alliance, pair[0], pair[1], g_drawEpoch };
    }
    const auto ownerId = Game::U8(owner, 0x30, 0xFF);
    if (!alliance || ownerId >= 16) return false;
    allied = (Game::U32(alliance, 0x78) & (1u << ownerId)) != 0;
    return true;
}
bool ShouldDisplay(DrawContext& ctx) {
    if (g_settings.DamageHeroesOnly && !Game::IsHeroUnit(ctx.units[0].address)) return false;
    if (!Unit(ctx, 0) || !Unit(ctx, 1)) return false;
    const auto attacker = ctx.units[0].address, target = ctx.units[1].address;
    const auto local = Local(ctx), owner = local ? OwnerOf(attacker, ctx) : 0;
    const auto localId = Game::U8(local, 0x30, 0xFF);
    if (!owner || localId >= 16 || !g_api.visible || !g_api.visible(target, localId, 0, 4) || !ctx.Current()) return false;
    if (owner == local) return g_settings.DamageOwn;
    if (!g_settings.DamageAllies && !g_settings.DamageEnemies) return false;
    bool allied = false;
    if (!CachedAllianceBit(ctx.world, local, owner, allied) || !ctx.Current()) return false;
    return allied ? g_settings.DamageAllies : g_settings.DamageEnemies;
}
bool Live(uint32_t id, const Tag& tag) {
    if (id >= g_tagRetired.size()) return false;
    const auto epoch = g_drawEpoch;
    if (tag.revision != Game::Load(g_tagRetired[id]) || tag.manager != Manager() || !g_api.lookup) return false;
    const auto addr = g_api.lookup(tag.manager, id);
    if (epoch != g_drawEpoch || tag.revision != Game::Load(g_tagRetired[id]) || tag.manager != Manager() || addr != tag.address) return false;
    uint32_t head = 0, flags = 0;
    return tag.font && Memory::FastRead(tag.address, head) && Game::Ptr(tag.address, 0x2C) == tag.font && Game::Read(tag.address, 0x30, flags) && !(flags & 0x10);
}
void Draw(uintptr_t target, uintptr_t attacker, float amount, bool physical, uint64_t epoch) {
    if (!std::isfinite(amount) || amount < 1 || !g_api.create || !g_api.lookup || !g_api.ground) return;
    DrawContext ctx; ctx.epoch = epoch; ctx.world = War3(); ctx.instance = Game::Ptr(ctx.world, 0x1C); ctx.manager = Manager();
    if (!ctx.manager || !ctx.units[0].Capture(attacker) || !ctx.units[1].Capture(target) || !ctx.Current() || !ShouldDisplay(ctx)) return;
    const auto manager = ctx.manager; Game::Store(g_tagManager, manager);
    Vector pos{ Game::F32(target, 0x284) + float(physical ? g_settings.PhysicalDamageOffset : g_settings.MagicalDamageOffset), Game::F32(target, 0x288), 0 };
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || std::fabs(pos.x) > 1e9f || std::fabs(pos.y) > 1e9f) return;
    pos.z = g_api.ground(-2, 0, pos.x, pos.y, 0) + float(g_settings.DamageHeight);
    if (!ctx.Current() || !std::isfinite(pos.z)) return;
    if (g_cachedAngle != g_settings.DamageAngle || g_cachedSpeed != g_settings.DamageSpeed) {
        const auto rad = g_settings.DamageAngle * 3.14159265358979323846 / 180.0, spd = g_settings.DamageSpeed * .0005546875;
        g_cachedVelocity = { float(std::cos(rad) * spd), float(std::sin(rad) * spd), 0 };
        g_cachedAngle = g_settings.DamageAngle; g_cachedSpeed = g_settings.DamageSpeed;
    }
    const uint32_t color = physical ? g_physical : g_magical; char text[64]{};
    if (amount < 2147483648.0f) {
        uint32_t w = uint32_t(amount); char digits[16]; size_t n = 0;
        do { digits[n++] = char('0' + (w % 10u)); w /= 10u; } while (w != 0u);
        for (size_t i = 0; i < n; ++i) text[i] = digits[n - 1 - i]; text[n] = '\0';
    } else std::snprintf(text, sizeof(text), "%.0f", std::trunc(double(amount)));
    int id = -1; const auto dur = float(g_settings.DamageDurationSeconds); const auto createRev = Game::Load(g_tagRevision);
    if (!g_api.create(manager, &color, text, &pos, float(g_settings.DamageTextSize * .0023), &g_cachedVelocity, dur, dur, &id, 1, 0, -1) || id < 0 || id >= 100) return;
    if (!ctx.Current() || Game::Load(g_tagRetired[id]) > createRev) return;
    const auto rev = Game::Load(g_tagRetired[id]), tag = uint64_t(g_api.lookup(manager, id));
    if (!ctx.Current() || rev != Game::Load(g_tagRetired[id])) return;
    if (const auto font = Game::Ptr(uintptr_t(tag), 0x2C); tag && font && manager == Manager()) g_tags[uint32_t(id)] = { manager, uintptr_t(tag), font, rev };
}
int __fastcall DamageHook(uintptr_t target, uintptr_t, float* amount, uintptr_t event, uint32_t physical, uint32_t flags) {
    if (!Owner()) return g_api.damage ? g_api.damage(target, amount, event, physical, flags) : 0;
    CallbackGuard cb; const auto epoch = g_drawEpoch;
    const auto res = g_api.damage ? g_api.damage(target, amount, event, physical, flags) : 0;
    if (!res || !Owner() || !g_settings.DamageNumbers || !g_inGame() || g_drawing || g_leaving || epoch != g_drawEpoch) return res;
    Hooks::ScopedFlag guard(g_drawing); float val = 0;
    if (Memory::FastRead(reinterpret_cast<uintptr_t>(amount), val)) Draw(target, Game::Ptr(event, 0), val, physical != 0, epoch);
    return res;
}
void __fastcall RemoveHook(uintptr_t manager, uintptr_t, uint32_t id) {
    NativeTagRetired(manager, id);
    if (!Owner()) { if (g_api.remove) g_api.remove(manager, id); return; }
    CallbackGuard cb;
    if (const auto f = g_tags.find(id); f != g_tags.end() && f->second.manager == manager) g_tags.erase(f);
    if (g_api.remove) g_api.remove(manager, id);
}
bool VerifyBindings(const GameImage& image, bool installed) {
    if (!Sig::Entry(image, 0x67DC40, {0x55,0x8B,0xEC,0x83,0xEC,0x2C,0x56,0x57}, installed, g_api.damage, DamageHook, 6) ||
        !Sig::Entry(image, 0x877060, {0x55,0x8B,0xEC,0x56,0x57,0xFF,0x75,8}, installed, g_api.remove, RemoveHook, 5)) return false;
    if (installed && !Sig::CheckAddrs(image, {
        { g_api.create, 0x876C70 }, { g_api.lookup, 0x8770E0 }, { g_api.visible, 0x6516E0 },
        { g_api.ground, 0x76FAB0 }, { g_api.replay, 0x30E9A0 }, { g_api.node, 0x37350 },
    })) return false;
    return Sig::CheckCodes(image, {
        { 0x876C70, {0x55,0x8B,0xEC,0x8B,0x45,0x24,0x83,0xEC,0xC} }, { 0x8770E0, {0x55,0x8B,0xEC,0x8B,0x45,8,0x83,0xF8,0x64} },
        { 0x6516E0, {0x55,0x8B,0xEC,0x56,0x8B,0x35} }, { 0x76FAB0, {0x55,0x8B,0xEC,0x83,0xEC,0xC,0xF3,0xF,0x10,0x45,8} },
        { 0x30E9A0, {0xB9,0xD,0,0,0,0xE8} }, { 0x37350, {0x53,0x56,0x8B,0x35} },
    });
}
bool Signatures(const GameImage& image) { return VerifyBindings(image, false); }
const char* NativeRequirements(const GameImage& image, const WfeSettings&) { return VerifyBindings(image, true) ? nullptr : "Unsupported source damage reload bindings"; }
bool Install() { return Hooks::AttachBatch({ Hooks::MakeEntry(g_api.damage, DamageHook), Hooks::MakeEntry(g_api.remove, RemoveHook) }); }
auto ApiTuple(const Bindings& b) { return std::tie(b.damage, b.create, b.lookup, b.remove, b.visible, b.ground, b.replay, b.node); }
}
void Leaving() {
    if (!Owner() || g_leaving) return;
    Hooks::ScopedFlag guard(g_leaving); ++g_drawEpoch; g_allianceCache = {}; CallbackGuard cb;
    while (!g_tags.empty()) {
        const auto id = g_tags.begin()->first; const auto tag = g_tags.begin()->second; g_tags.erase(id);
        if (Live(id, tag) && g_api.remove) g_api.remove(tag.manager, id);
    }
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_installed, Owner(), true, Signatures, &Initialize, image, "Source damage initialization rejected")) return err;
    if (g_installed) return nullptr;
    const Game::ImageBinder at{ image };
    g_image = image; g_settings = settings; g_thread = g_threadId();
    g_physical = Game::ParseHex32(settings.PhysicalDamageColor); g_magical = Game::ParseHex32(settings.MagicalDamageColor);
    g_api = { at[0x67DC40], at[0x876C70], at[0x8770E0], at[0x877060], at[0x6516E0], at[0x76FAB0], at[0x30E9A0], at[0x37350] };
    if (!Install()) return "Source damage hook installation failed";
    g_installed = true; Game::Store(g_reloadOwner, GetCurrentThreadId()); ++g_epoch;
    Hooks::OnRollback([] { Game::Store(g_reloadOwner, DWORD{0}); g_installed = false; g_api = {}; g_image = {}; g_thread = 0; ++g_epoch; });
    return nullptr;
}
struct ReloadState {
    WfeSettings settings; uint32_t wantedPhysical = 0, wantedMagical = 0, physical = g_physical, magical = g_magical;
    GameImage image = g_image; Bindings api = g_api; DWORD thread = g_thread; uint64_t epoch = g_epoch;
    decltype(g_threadId) threadId = g_threadId; decltype(g_inGame) inGame = g_inGame; decltype(g_validate) validate = g_validate; bool active = false;
    explicit ReloadState(const WfeSettings& v) : settings(v),
        wantedPhysical(Game::ParseHex32(v.PhysicalDamageColor)), wantedMagical(Game::ParseHex32(v.MagicalDamageColor)) {}
    bool Stable() const {
        return Game::IsOwnerThread(g_reloadOwner) && g_installed && !g_callbacks && !g_drawing &&
            g_epoch == epoch && g_thread == thread && g_threadId == threadId && g_inGame == inGame &&
            g_validate == validate && g_image.base == image.base && g_image.size == image.size &&
            ApiTuple(g_api) == ApiTuple(api) && g_physical == physical && g_magical == magical;
    }
    bool Matches() const {
        auto ok = [&] { return Stable() && inGame() == active && Stable(); };
        return inGame && ReloadOps::VerifyTwice(ok, threadId, thread, validate, image, settings);
    }
};
Reload::Reload() = default;
Reload::~Reload() { Cancel(); }
const char* Reload::Prepare(const WfeSettings& settings) {
    return PrepareWith(g_reloadOwner, g_installed && !g_callbacks && !g_drawing, settings,
        [&](auto& s) -> const char* {
            s = std::make_unique<ReloadState>(settings);
            if (!s->inGame) return "Damage reload host is incomplete";
            s->active = s->inGame(); return nullptr;
        }, "Damage reload preparation rejected");
}
bool Reload::Current() const { return CurrentWith(g_reloadOwner); }
bool Reload::PublishPrepared() {
    return PublishWith([](ReloadState& s) {
        SwapNoThrow(g_settings, s.settings); g_physical = s.wantedPhysical; g_magical = s.wantedMagical; ++g_epoch;
    });
}
bool Reload::Cancel() { return CancelState(); }
}

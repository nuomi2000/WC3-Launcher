#include "AssistSourceHealthText.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceCommon.h"

namespace WfeSourceHealthText {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using Update = Unary; using Observer = Replay; using SetText = void(__thiscall*)(uintptr_t, const char*);
GameImage g_image; WfeSettings g_settings;
Unary g_update = nullptr; SetText g_setText = nullptr; NodeLookup g_nodeLookup = nullptr; Replay g_observer = nullptr;
DWORD g_thread = 0; decltype(&GetCurrentThreadId) g_threadId = GetCurrentThreadId;
bool g_installed = false, g_updating = false;
std::atomic<DWORD> g_reloadOwner{0}; uint64_t g_epoch = 0;
struct LabelKey {
    bool compact = false, percent = false, truncate = false, showRegen = false, shared = false;
    uint32_t current = 0, maximum = 0, regenBits = 0, customColor = 0;
    bool operator==(const LabelKey& o) const noexcept {
        return std::tie(compact, percent, truncate, showRegen, shared, current, maximum, regenBits, customColor) ==
            std::tie(o.compact, o.percent, o.truncate, o.showRegen, o.shared, o.current, o.maximum, o.regenBits, o.customColor);
    }
};
struct LabelCache { bool valid = false; LabelKey key{}; size_t length = 0; char text[256]{}; };
std::array<LabelCache, 2> g_labelCache{};
const char* NativeRequirements(const GameImage&, const WfeSettings&);
const char* (*g_validate)(const GameImage&, const WfeSettings&) = NativeRequirements;
bool Owner() { return Game::IsOwnerThread(g_reloadOwner) && g_installed && g_thread && g_threadId && g_threadId() == g_thread; }
void __fastcall UpdateHook(uintptr_t, uintptr_t);

struct PaintContext {
    uintptr_t portrait = 0, portraitType = 0, world = 0; uint64_t epoch = 0;
    std::array<uint32_t, 8> fields{}; Game::UnitStamp unit; std::array<uintptr_t, 2> fontTypes{};
    bool Current() const {
        if (!Owner() || epoch != g_epoch || !world || Game::War3(g_image) != world || Game::Ptr(portrait, 0) != portraitType) return false;
        std::array<uint32_t, 8> now{};
        if (!Game::Read(portrait, 0x238, now) || now[0] != fields[0] || !unit.Current()) return false;
        for (size_t i = 2; i < fields.size(); ++i) if (now[i] != fields[i]) return false;
        for (size_t i = 0; i < fontTypes.size(); ++i) if (Game::Ptr(fields[2 + i], 0) != fontTypes[i]) return false;
        return epoch == g_epoch;
    }
};
bool VerifyBindings(const GameImage& image, bool installed) {
    if (!Sig::Entry(image, 0x3BB8C0, {0x55,0x8B,0xEC,0x6A,0xFF,0x68}, installed, g_update, UpdateHook, 5)) return false;
    if (installed && !Sig::CheckAddrs(image, { { g_setText, 0xC1020 }, { g_nodeLookup, 0x37350 }, { g_observer, 0x30E9A0 } })) return false;
    return Sig::CheckCodes(image, {
        { 0xC1020, {0x55,0x8B,0xEC,0x56,0x8B,0xF1,0x8B,0x86,0x9C,0,0,0} }, { 0x3BBA18, {0x89,0x87,0x40,2,0,0} },
        { 0x3BBF5A, {0x8B,0x8F,0x44,2,0,0,0x8D,0x45,0xC8,0x83,0xC4,0x14,0x50} },
        { 0x37350, {0x53,0x56,0x8B,0x35} }, { 0x30E9A0, {0xB9,0x0D,0,0,0,0xE8} },
    }) && Sig::PtrEq(image, 0x95CE00, 0xC06B0);
}
bool Signatures(const GameImage& image) { return VerifyBindings(image, false); }
const char* NativeRequirements(const GameImage& image, const WfeSettings&) {
    return VerifyBindings(image, true) ? nullptr : "Unsupported source health/mana reload bindings";
}
uintptr_t Node(uintptr_t tag) { return Game::LookupNode(g_nodeLookup, tag); }
bool SharedVision(uintptr_t unit, const PaintContext* ctx = nullptr) {
    auto current = [&] { return !ctx || ctx->Current(); };
    const auto war3 = Game::War3(g_image);
    if (!current() || !war3 || !g_observer) return false;
    const auto replay = g_observer(); if (!current()) return false;
    const auto local = Game::LocalPlayer(war3, replay != 0); if (!local) return false;
    const auto obs = Node(Memory::Add(local, 0xF8)); if (!current()) return false;
    if (obs && Game::U32(obs, 0x78)) return true;
    const auto ownerSlot = Objects::OwnerSlot(g_image, unit); if (!current()) return false;
    const auto owner = Game::PlayerAt(war3, ownerSlot); if (!owner) return false;
    if (owner == local) return true;
    bool allied = false;
    return Game::AllianceBit(local, owner, g_nodeLookup, allied) && current() && allied;
}
float Regeneration(uintptr_t unit, bool mana, const PaintContext* ctx = nullptr) {
    if (ctx && !ctx->Current()) return 0;
    const auto node = Node(Memory::Add(unit, mana ? 0xC0 : 0xA0));
    if (ctx && !ctx->Current()) return 0;
    const auto value = Game::F32(node, 0x7C);
    return std::isfinite(value) ? value : 0;
}
uint32_t HealthColor(uint32_t cur, uint32_t maxVal) {
    const auto r = maxVal ? (std::clamp)(double(cur) / maxVal, 0.0, 1.0) : 0;
    return 0xFF000000 | (uint32_t((r <= .5 ? 1.0 : (1.0 - r) * 2) * 255) << 16) | (uint32_t((r >= .5 ? 1.0 : r * 2) * 255) << 8);
}
void NumberTo(char(&out)[64], uint32_t value) {
    if (!g_settings.TruncateDigits || value < 1000) { std::snprintf(out, sizeof(out), "%u", value); return; }
    const auto div = value < 1000000 ? 1000.0 : value < 100000000 ? 1000000.0 : 1000000000.0;
    std::snprintf(out, sizeof(out), "%.2f%c", value / div, value < 1000000 ? 'k' : value < 100000000 ? 'm' : 'b');
}
std::string Number(uint32_t value) { char text[64]{}; NumberTo(text, value); return text; }
void FormatTo(char(&out)[256], uint32_t cur, uint32_t maxVal, float regen, bool mana, bool shared) {
    out[0] = '\0'; if (!maxVal) return;
    const auto custom = Game::ParseHex32(mana ? g_settings.ManaTextColor : g_settings.HealthTextColor);
    const auto color = custom ? custom : (mana ? 0xFF0000FF : HealthColor(cur, maxVal));
    char cTxt[64]{}, mTxt[64]{}; NumberTo(cTxt, cur); NumberTo(mTxt, maxVal);
    int n = g_settings.CompactNumbers ? std::snprintf(out, sizeof(out), "|c%08X%s|r", color, cTxt)
        : std::snprintf(out, sizeof(out), "|c%08X%s|r / |c%08X%s|r", color, cTxt, color, mTxt);
    n = n < 0 ? 0 : int((std::min)(sizeof(out) - 1, size_t(n)));
    if (g_settings.PercentNumbers && size_t(n) < sizeof(out) - 1)
        if (const int p = std::snprintf(out + n, sizeof(out) - n, " |c%08X%.2f%%|r", color, 100.0 * cur / maxVal); p > 0)
            n = int((std::min)(sizeof(out) - 1, size_t(n + p)));
    if (shared && (mana ? g_settings.ManaRegen : g_settings.HealthRegen) && std::isfinite(regen) && regen != 0 && size_t(n) < sizeof(out) - 1)
        std::snprintf(out + n, sizeof(out) - n, " |c%08X%+.2f|r", color, double(regen));
}
std::string Format(uint32_t cur, uint32_t maxVal, float regen, bool mana, bool shared) { char t[256]{}; FormatTo(t, cur, maxVal, regen, mana, shared); return t; }
void Paint(uintptr_t portrait, uint64_t epoch) {
    if (!Owner() || !g_settings.HealthManaText || !g_setText) return;
    PaintContext ctx; ctx.portrait = portrait; ctx.portraitType = Game::Ptr(portrait, 0); ctx.world = Game::War3(g_image); ctx.epoch = epoch;
    if (!Game::Read(portrait, 0x238, ctx.fields)) return;
    for (size_t i = 0; i < 2; ++i) ctx.fontTypes[i] = Game::Ptr(ctx.fields[2 + i], 0);
    if (!ctx.unit.Capture(ctx.fields[0]) || !ctx.Current() || Objects::ClassId(g_image, ctx.unit.address) != 0x2B773375 || !ctx.Current()) return;
    ctx.unit.node = Node(Memory::Add(ctx.unit.address, 0xC));
    if (!ctx.unit.node || !ctx.Current()) return;
    const bool shared = (g_settings.HealthRegen || g_settings.ManaRegen) && SharedVision(ctx.unit.address, &ctx);
    if (!ctx.Current()) return;
    for (unsigned i = 0; i < 2; ++i) {
        if (!ctx.Current()) return;
        const auto font = ctx.fields[2 + i];
        if (!Game::IsVt(g_image, font, 0x95CE00)) continue;
        const bool showRegen = shared && (i ? g_settings.ManaRegen : g_settings.HealthRegen);
        const auto regen = showRegen ? Regeneration(ctx.unit.address, i != 0, &ctx) : 0;
        if (!ctx.Current() || !Game::IsVt(g_image, font, 0x95CE00)) return;
        const uint32_t cur = ctx.fields[4 + i * 2], maxVal = ctx.fields[5 + i * 2];
        const float eff = showRegen ? regen : 0.0f; uint32_t regenBits = 0; std::memcpy(&regenBits, &eff, 4);
        const LabelKey key{ g_settings.CompactNumbers, g_settings.PercentNumbers, g_settings.TruncateDigits,
            showRegen, shared, cur, maxVal, regenBits, Game::ParseHex32(i ? g_settings.ManaTextColor : g_settings.HealthTextColor) };
        auto& c = g_labelCache[i];
        if (!c.valid || !(c.key == key)) { FormatTo(c.text, cur, maxVal, regen, i != 0, shared); c.length = std::strlen(c.text); c.key = key; c.valid = true; }
        if (const auto livePtr = Game::Ptr(font, 0x9C)) {
            char live[256]{}; size_t len = 0;
            if (Memory::FastReadCString(livePtr, live, sizeof(live), len) && len == c.length && std::memcmp(live, c.text, len) == 0) continue;
        }
        g_setText(font, c.text);
        if (!ctx.Current()) return;
    }
}
void __fastcall UpdateHook(uintptr_t portrait, uintptr_t) {
    if (!portrait || !g_update) return;
    if (!Owner()) { g_update(portrait); return; }
    const auto epoch = ++g_epoch;
    if (g_updating) { g_update(portrait); return; }
    Hooks::ScopedFlag guard(g_updating); const auto pt = Game::Ptr(portrait, 0);
    g_update(portrait);
    if (epoch == g_epoch && Game::Ptr(portrait, 0) == pt) Paint(portrait, epoch);
}
bool Install(uintptr_t target) { return Hooks::AttachTarget(g_update, target, UpdateHook); }
}
const char* Initialize(const WfeSettings& settings) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_installed, Owner(), true, Signatures, &Initialize, image,
        "Source health/mana text initialization rejected")) return err;
    if (g_installed) return nullptr;
    const Game::ImageBinder at{ image };
    g_image = image; g_settings = settings; g_thread = g_threadId();
    g_setText = at[0xC1020]; g_nodeLookup = at[0x37350]; g_observer = at[0x30E9A0];
    if (!Install(image.Address(0x3BB8C0))) return "Source portrait hook installation failed";
    g_installed = true; Game::Store(g_reloadOwner, GetCurrentThreadId()); ++g_epoch;
    Hooks::OnRollback([] {
        Game::Store(g_reloadOwner, DWORD{0}); g_installed = false;
        g_update = nullptr; g_setText = nullptr; g_nodeLookup = nullptr; g_observer = nullptr; g_image = {}; g_thread = 0; g_labelCache = {}; ++g_epoch;
    });
    return nullptr;
}
struct ReloadState {
    WfeSettings settings; GameImage image = g_image; Unary update = g_update; SetText text = g_setText; NodeLookup node = g_nodeLookup; Replay observer = g_observer;
    DWORD thread = g_thread; uint64_t epoch = g_epoch; decltype(g_threadId) threadId = g_threadId; decltype(g_validate) validate = g_validate;
    explicit ReloadState(const WfeSettings& v) : settings(v) {}
    bool Stable() const {
        return Game::IsOwnerThread(g_reloadOwner) && g_installed && !g_updating && g_epoch == epoch &&
            g_thread == thread && g_threadId == threadId && g_validate == validate && g_image.base == image.base && g_image.size == image.size &&
            g_update == update && g_setText == text && g_nodeLookup == node && g_observer == observer;
    }
    bool Matches() const { return ReloadOps::VerifyTwice([&] { return Stable(); }, threadId, thread, validate, image, settings); }
};
Reload::Reload() = default;
Reload::~Reload() { Cancel(); }
const char* Reload::Prepare(const WfeSettings& settings) {
    return PrepareWith(g_reloadOwner, g_installed && !g_updating, settings,
        [&](auto& s) { s = std::make_unique<ReloadState>(settings); return nullptr; }, "Health/mana reload preparation rejected");
}
bool Reload::Current() const { return CurrentWith(g_reloadOwner); }
bool Reload::PublishPrepared() {
    return PublishWith([](ReloadState& s) { SwapNoThrow(g_settings, s.settings); g_labelCache = {}; ++g_epoch; });
}
bool Reload::Cancel() { return CancelState(); }
}

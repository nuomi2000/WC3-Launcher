#include "AssistSourceTooltips.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceCommon.h"
#include "AssistSourceLayoutCommon.h"

namespace WfeSourceTooltips {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using Attack = void(__thiscall*)(uintptr_t, uintptr_t, const int*, uintptr_t, unsigned);
using Defense = void(__thiscall*)(uintptr_t, uintptr_t, const float*, const float*);
using SetText = void(__thiscall*)(uintptr_t, const char*, const char*, const char*);
using GlobalString = int(__fastcall*)(const char*, char*, unsigned);
using ArmorReduction = float*(__fastcall*)(float*, const float*);
using AbilityData = uintptr_t(__thiscall*)(uint32_t);
using MiscReal = float*(__fastcall*)(float*, const char*, const char*, unsigned);
struct Bindings {
    Attack attack = nullptr; Defense defense = nullptr; SetText set = nullptr; GlobalString string = nullptr;
    NodeLookup node = nullptr; RealOut movement = nullptr, sight = nullptr;
    ArmorReduction reduction = nullptr; AbilityData ability = nullptr; MiscReal misc = nullptr;
} g_api;
GameImage g_image; WfeSettings g_settings; Labels g_labels;
DWORD g_thread = 0; bool g_installed = false, g_painting = false;
decltype(&GetCurrentThreadId) g_threadId = GetCurrentThreadId;
std::atomic<DWORD> g_reloadOwner{0}; uint64_t g_epoch = 0; unsigned g_callbacks = 0;
const char* NativeRequirements(const GameImage&, const WfeSettings&);
const char* (*g_validate)(const GameImage&, const WfeSettings&) = NativeRequirements;
bool Owner() { return Game::IsOwnerThread(g_reloadOwner) && g_installed && g_thread && g_threadId && g_threadId() == g_thread; }
struct CallbackGuard { CallbackGuard() { ++g_callbacks; ++g_epoch; } ~CallbackGuard() { --g_callbacks; } };
void __fastcall AttackHook(uintptr_t, uintptr_t, uintptr_t, const int*, uintptr_t, unsigned);
void __fastcall DefenseHook(uintptr_t, uintptr_t, uintptr_t, const float*, const float*);

bool VerifyBindings(const GameImage& image, bool installed) {
    if (!Sig::Entry(image, 0x3B71A0, {0x55,0x8B,0xEC,0x81,0xEC,0xF4,7,0,0}, installed, g_api.attack, AttackHook) ||
        !Sig::Entry(image, 0x3B6B70, {0x55,0x8B,0xEC,0x81,0xEC,0xAC,7,0,0}, installed, g_api.defense, DefenseHook)) return false;
    if (installed && !Sig::CheckAddrs(image, {
        { g_api.set, 0x3B10A0 }, { g_api.string, 0x90B00 }, { g_api.node, 0x37350 },
        { g_api.movement, 0x5DF1E0 }, { g_api.sight, 0x3ADF0 }, { g_api.reduction, 0x64FBF0 },
        { g_api.ability, 0x68EDF0 }, { g_api.misc, 0x2A4B0 },
    })) return false;
    return Sig::CheckCodes(image, {
        { 0x3B10A0, {0x55,0x8B,0xEC,0x56,0x8B,0x75,8,0x57,0x8B,0xF9} }, { 0x90B00, {0x55,0x8B,0xEC,0x56,0x8B,0xF1,0x57,0x8B,0xFA} },
        { 0x37350, {0x53,0x56,0x8B,0x35} }, { 0x5DF1E0, {0x55,0x8B,0xEC,0x83,0xEC,0x24,0x53,0x56,0x57,0x8B,0xF9} },
        { 0x3ADF0, {0x55,0x8B,0xEC,0x8B,0x51,0xC,0x83,0xEC,0xC} }, { 0x64FBF0, {0x55,0x8B,0xEC,0x83,0xEC,8,0x56,0x8B,0xF2,0x57,0x8B,0xF9} },
        { 0x68EDF0, {0x55,0x8B,0xEC,0x51,0x56,0x8D,0x45,0xFC,0x8B,0xF1} }, { 0x2A4B0, {0x55,0x8B,0xEC,0x83,0xEC,8,0x53,0x56,0x57,0x8B,0xF9} },
    });
}
bool Signatures(const GameImage& image) { return VerifyBindings(image, false); }
const char* NativeRequirements(const GameImage& image, const WfeSettings&) {
    return VerifyBindings(image, true) ? nullptr : "Unsupported source tooltip reload bindings";
}
uintptr_t Node(uintptr_t tag) { return Game::LookupNode(g_api.node, tag); }
bool ReadString(uintptr_t address, size_t capacity, std::string& text) {
    text.clear(); char buffer[2048]{}; size_t length = 0;
    if (!address || !capacity || capacity > sizeof(buffer) || !Memory::FastReadCString(address, buffer, capacity, length)) return false;
    text.assign(buffer, length); return true;
}
struct Text { uintptr_t address = 0; std::string title, body, extra; };
bool Snapshot(uintptr_t icon, Text& text) {
    text.address = Game::Ptr(icon, 0x128);
    return text.address && ReadString(Memory::Add(text.address, 0x124), 0x100, text.title) && !text.title.empty() &&
        ReadString(Memory::Add(text.address, 0x224), 0x401, text.body) && ReadString(Memory::Add(text.address, 0x625), 0x400, text.extra);
}
struct PaintContext {
    uintptr_t icon = 0, iconType = 0, world = 0; uint64_t epoch = 0; Game::UnitStamp unit; Text original; mutable bool cancelled = false;
    void Cancel() const { cancelled = true; }
    bool Current() const {
        return !cancelled && Owner() && epoch == g_epoch && Game::War3(g_image) == world &&
            Game::Ptr(icon, 0) == iconType && Game::Ptr(icon, 0x128) == original.address && unit.Current() && epoch == g_epoch;
    }
    bool Capture(uintptr_t target, uintptr_t selected);
};
uintptr_t CheckedNode(const PaintContext& ctx, uintptr_t tag) {
    std::array<uint32_t, 2> before{}, after{};
    if (!ctx.Current() || !Memory::FastRead(tag, before) || before[0] == 0xFFFFFFFF || before[1] == 0xFFFFFFFF) return 0;
    const auto node = Node(tag);
    if (!ctx.Current() || !Memory::FastRead(tag, after) || before != after) { ctx.Cancel(); return 0; }
    return node;
}
bool PaintContext::Capture(uintptr_t target, uintptr_t selected) {
    icon = target; epoch = g_epoch; iconType = Game::Ptr(icon, 0); world = Game::War3(g_image);
    if (!unit.Capture(selected) || !Snapshot(icon, original) || !Current()) return false;
    unit.node = CheckedNode(*this, Memory::Add(selected, 0xC));
    return unit.node && Current() && Objects::ClassId(g_image, selected) == 0x2B773375 && Current();
}
std::string_view TrimLabel(std::string_view s) noexcept {
    const auto end = s.find_last_not_of(" \t:"); return end == std::string_view::npos ? std::string_view{} : s.substr(0, end + 1);
}
std::string Label(const char* key) {
    const auto found = g_labels.find(key); return std::string(TrimLabel(found == g_labels.end() ? std::string_view(key) : std::string_view(found->second)));
}
std::string Global(const PaintContext& ctx, const char* key, const char* fallback) {
    if (!ctx.Current()) return {};
    std::array<char, 512> text{};
    if (g_api.string) { g_api.string(key, text.data(), unsigned(text.size())); text.back() = 0; }
    return ctx.Current() ? (text[0] ? text.data() : fallback) : std::string{};
}
std::string Number(double value, unsigned precision = 3) {
    if (!std::isfinite(value)) return {};
    char text[128]{}; std::snprintf(text, sizeof(text), "%.*f", int(precision), value); return text;
}
std::string Delta(double base, double total, unsigned precision = 3) {
    const auto change = total - base;
    if (!std::isfinite(base) || !std::isfinite(total) || !std::isfinite(change)) return {};
    const auto plain = Number(base, precision);
    return std::fabs(change) < .0000001 ? plain : plain + (change > 0 ? " |cFF00FF00+" : " |cFFFF0000-") + Number(std::fabs(change), precision) + "|r";
}
void Line(std::string& text, std::string_view label, std::string_view value) {
    if (!value.empty()) { if (!text.empty()) text += "|n"; text.append(TrimLabel(label)); text += ": "; text.append(value); }
}
void Apply(const PaintContext& ctx, const std::string& title, const std::string& additions) {
    if (!ctx.Current()) return;
    const auto& orig = ctx.original; std::string body = orig.body;
    for (size_t start = 0; start < additions.size();) {
        const auto end = additions.find("|n", start);
        const auto line = additions.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const auto sep = body.empty() ? "" : "|n";
        if (body.size() + std::strlen(sep) + line.size() <= 0x400) body += sep + line;
        if (end == std::string::npos) break; start = end + 2;
    }
    Text cur;
    if (!g_api.set || title.empty() || title.size() >= 0x100 || !ctx.Current() || !Snapshot(ctx.icon, cur) ||
        cur.address != orig.address || cur.title != orig.title || cur.body != orig.body || cur.extra != orig.extra || !ctx.Current()) return;
    g_api.set(orig.address, title.c_str(), body.c_str(), orig.extra.c_str());
}
template<typename T, size_t Stride>
bool AttackField(uintptr_t attack, size_t offset, unsigned weapon, T& value) {
    uint32_t count = 0;
    if (weapon >= 2 || !Game::Read(attack, offset, count) || count <= weapon || count > 2) return false;
    const auto pos = offset + Stride + weapon * Stride;
    if constexpr (std::is_same_v<T, float>) return Game::ReadReal(attack, pos, value);
    return Game::Read(attack, pos, value);
}
void PaintAttack(uintptr_t icon, uintptr_t unit, const int* bonus, unsigned weapon) {
    if (!g_settings.DetailedAttack || !Owner() || !Game::IsVt(g_image, icon, 0x9912CC)) return;
    PaintContext ctx; if (weapon >= 2 || !ctx.Capture(icon, unit)) return;
    const auto attack = Game::Ptr(unit, 0x1E8); if (!attack) return;
    auto current = [&] { return ctx.Current() && Game::Ptr(unit, 0x1E8) == attack; };
    int dice = 0, sides = 0, base = 0, combined = 0, extra = 0; auto title = ctx.original.title;
    if (AttackField<int, 4>(attack, 0x84, weapon, dice) && dice > 0 && AttackField<int, 4>(attack, 0x90, weapon, sides) && sides > 0 &&
        AttackField<int, 4>(attack, 0xA8, weapon, base) && AttackField<int, 4>(attack, 0x9C, weapon, combined) &&
        Memory::FastRead(reinterpret_cast<uintptr_t>(bonus), extra)) {
        const int64_t lo = int64_t(base) + combined + dice, hi = int64_t(base) + combined + int64_t(dice) * sides;
        const int64_t sub = g_settings.ExtendedAttack ? extra : 0;
        title = Label("DAMAGE") + ": " + std::to_string(lo - sub) + " - " + std::to_string(hi - sub);
        if (g_settings.ExtendedAttack && extra)
            title += (extra > 0 ? " |cFF00FF00+" : " |cFFFF0000-") + std::to_string(std::abs(int64_t(extra))) + "|r";
    }
    std::string details; float range = 0, bat = 0, mult = 0, lo = 0, hi = 0;
    if (AttackField<float, 8>(attack, 0x250, weapon, range) && range >= 0) Line(details, Global(ctx, "COLON_RANGE", "射程"), Number(range));
    if (!current()) return;
    if (AttackField<float, 8>(attack, 0x150, weapon, bat) && bat > 0 && Game::ReadReal(attack, 0x1B0, mult) &&
        Game::ReadReal(g_image.Address(0xBE7A08), lo) && Game::ReadReal(g_image.Address(0xBE7A04), hi) && lo > 0 && hi >= lo) {
        mult = (std::clamp)(mult, lo, hi); const double iv = double(bat) / mult;
        Line(details, Global(ctx, "COLON_SPEED", "攻擊速度"), g_settings.ExtendedAttack ? Delta(1.0 / bat, 1.0 / iv) : Number(1.0 / iv));
        if (!current()) return;
        Line(details, Label("ATTACK_RELOAD"), g_settings.ExtendedAttack ? Delta(bat, iv) : Number(iv));
        Line(details, Label("SPEED_BONUS"), Number((double(mult) - 1) * 100, 2) + "%");
    }
    if (current()) Apply(ctx, title, details);
}
float Resistance(const PaintContext& ctx) {
    if (!ctx.Current() || !g_api.ability) return 0;
    auto node = CheckedNode(ctx, Memory::Add(ctx.unit.address, 0x1DC));
    if (!ctx.Current()) return 0;
    auto ability = Game::Ptr(node, 0x54);
    LayoutCommon::SmallVec<uintptr_t, 256> visited{}; double factor = 1, res = 0;
    for (unsigned i = 0; ability && i < 256 && visited.insert(ability); ++i) {
        if (!ctx.Current()) return 0;
        const auto def = Game::Ptr(ability, 0x54), type = Game::U32(def, 0x30);
        if (type == 0x41496464 || type == 0x41497372) {
            const auto level = Game::U32(ability, 0x50, 0xFFFFFFFF), rawId = Game::U32(ability, 0x34);
            Game::UnitStamp ab; if (!ab.Capture(ability)) return 0;
            const auto data = rawId ? g_api.ability(rawId) : 0;
            if (!ctx.Current() || !ab.SameFields() || Game::Ptr(ability, 0x54) != def ||
                Game::U32(ability, 0x34) != rawId || Game::U32(ability, 0x50, 0xFFFFFFFF) != level) { ctx.Cancel(); return 0; }
            const auto count = Game::U32(data, 0x3C), levels = Game::Ptr(data, 0x54); float val = 0;
            if (count && count <= 4096 && level < count && Game::ReadReal(levels, level * 0x68 + (type == 0x41496464 ? 0x30 : 0x24), val)) {
                if (type == 0x41496464) factor *= val; else res = (std::max)(res, double(val));
            }
        }
        node = CheckedNode(ctx, Memory::Add(ability, 0x24)); if (!ctx.Current()) return 0;
        ability = Game::Ptr(node, 0x54);
    }
    const auto val = factor >= 0 ? 1 - (1 - res) * factor : (std::max)(0.0, res);
    return std::isfinite(val) && std::fabs(val) < 1e9 ? static_cast<float>(val) : 0;
}
void PaintDefense(uintptr_t icon, uintptr_t unit, const float* bonus, const float* upgrade) {
    if (!g_settings.DetailedDefense || !Owner() || !Game::IsVt(g_image, icon, 0x991340)) return;
    PaintContext ctx; if (!ctx.Capture(icon, unit)) return;
    auto title = ctx.original.title; std::string details; float armor = 0, extra = 0, inc = 0;
    if (!(Game::U32(unit, 0x20) & 8) && Game::ReadReal(unit, 0xE0, armor) &&
        Game::ReadReal(reinterpret_cast<uintptr_t>(bonus), extra) && Game::ReadReal(reinterpret_cast<uintptr_t>(upgrade), inc)) {
        const double total = double(armor) + inc;
        title = Label("ARMOUR") + ": " + (g_settings.ExtendedDefense ? Delta(double(armor) - extra, total) : Number(total));
        if (g_api.reduction && std::fabs(total) < 1e9) {
            const float cur = float(total), base = armor - extra; float red = 0, baseRed = 0;
            g_api.reduction(&red, &cur); if (!ctx.Current()) return;
            if (g_settings.ExtendedDefense) { g_api.reduction(&baseRed, &base); if (!ctx.Current()) return; }
            if (std::isfinite(red) && std::isfinite(baseRed)) {
                const auto text = g_settings.ExtendedDefense ? Delta(100.0 * baseRed, 100.0 * red, 2) : Number(100.0 * red, 2);
                Line(details, Global(ctx, "COLON_DAMAGE_REDUCTION", "傷害減免"), text + "%");
            }
            if (!ctx.Current()) return;
        }
    }
    if (g_settings.MagicResistance) { Line(details, Label("MAGIC_RESIST"), Number(100.0 * Resistance(ctx), 2) + "%"); if (!ctx.Current()) return; }
    if (const auto mv = Game::Ptr(unit, 0x1EC); mv && g_api.movement) {
        float speed = 0, base = 0; if (!Game::U32(mv, 0x7C)) g_api.movement(mv, &speed);
        if (!ctx.Current() || Game::Ptr(unit, 0x1EC) != mv) return;
        if (Game::ReadReal(mv, 0x70, base) && std::isfinite(speed))
            Line(details, Global(ctx, "COLON_MOVE_SPEED", "移動速度"), g_settings.ExtendedDefense ? Delta(base, speed) : Number(speed));
        if (!ctx.Current()) return;
    }
    std::array<uint32_t, 2> sightTag{}; Game::Read(unit, 0x104, sightTag);
    const auto sightNode = g_api.sight ? CheckedNode(ctx, Memory::Add(unit, 0x104)) : 0;
    if (!ctx.Current()) return;
    if (sightNode) {
        auto current = [&] { std::array<uint32_t, 2> now{}; return ctx.Current() && Game::Read(unit, 0x104, now) && now == sightTag; };
        float sight = 0; g_api.sight(Memory::Add(unit, 0xFC), &sight); if (!current()) return;
        const auto slot = Objects::OwnerSlot(g_image, unit); if (!current()) return;
        if (!Game::ClampUnitSight(unit, Game::PlayerAt(Game::War3(g_image), slot), sight, g_api.misc, current, false)) return;
        if (std::isfinite(sight) && sight >= 0) Line(details, Label("VISION"), Number(sight));
    }
    Apply(ctx, title, details);
}
template<class OriginalCall, class PaintCall>
void RunPaintHook(uintptr_t unit, OriginalCall&& orig, PaintCall&& paint) {
    if (!Owner()) { orig(); return; }
    CallbackGuard cb; const auto epoch = g_epoch; const auto world = Game::War3(g_image);
    Game::UnitStamp id; const bool ok = id.Capture(unit);
    orig();
    if (!Owner() || g_painting || epoch != g_epoch || Game::War3(g_image) != world || !ok || !id.SameFields()) return;
    Hooks::ScopedFlag guard(g_painting); paint();
}
void __fastcall AttackHook(uintptr_t icon, uintptr_t, uintptr_t unit, const int* bonus, uintptr_t ctx, unsigned weapon) {
    RunPaintHook(unit, [&] { if (g_api.attack) g_api.attack(icon, unit, bonus, ctx, weapon); }, [&] { PaintAttack(icon, unit, bonus, weapon); });
}
void __fastcall DefenseHook(uintptr_t icon, uintptr_t, uintptr_t unit, const float* bonus, const float* upgrade) {
    RunPaintHook(unit, [&] { if (g_api.defense) g_api.defense(icon, unit, bonus, upgrade); }, [&] { PaintDefense(icon, unit, bonus, upgrade); });
}
bool Install() { return Hooks::AttachBatch({ Hooks::MakeEntry(g_api.attack, AttackHook), Hooks::MakeEntry(g_api.defense, DefenseHook) }); }
auto ApiTuple(const Bindings& b) {
    return std::tie(b.attack, b.defense, b.set, b.string, b.node, b.movement, b.sight, b.reduction, b.ability, b.misc);
}
Labels ResolveLabels(const Labels& proposed) {
    auto labels = DefaultLabels();
    for (auto& [k, v] : labels)
        if (const auto f = proposed.find(k); f != proposed.end() && !f->second.empty() && f->second.size() <= 128 &&
            f->second.find_first_of("\r\n\0", 0, 3) == std::string::npos) v = f->second;
    return labels;
}
}
Labels DefaultLabels() { return { {"DAMAGE","傷害"},{"ARMOUR","防禦"},{"ATTACK_RELOAD","攻擊間隔"},{"SPEED_BONUS","攻速加成"},{"MAGIC_RESIST","魔法抗性"},{"VISION","視野"} }; }
const char* Initialize(const WfeSettings& settings, const Labels& labels) {
    GameImage image;
    if (const auto err = Game::InitGate(settings.Valid(), g_installed, Owner(), true, Signatures, &Initialize, image, "Source tooltips initialization rejected")) return err;
    if (g_installed) return nullptr;
    const Game::ImageBinder at{ image };
    g_image = image; g_settings = settings; g_thread = g_threadId(); g_labels = ResolveLabels(labels);
    g_api = { at[0x3B71A0], at[0x3B6B70], at[0x3B10A0], at[0x90B00], at[0x37350], at[0x5DF1E0], at[0x3ADF0], at[0x64FBF0], at[0x68EDF0], at[0x2A4B0] };
    if (!Install()) return "Source tooltip hooks could not be installed";
    g_installed = true; Game::Store(g_reloadOwner, GetCurrentThreadId()); ++g_epoch;
    Hooks::OnRollback([] {
        Game::Store(g_reloadOwner, DWORD{0}); g_installed = false; g_api = {};
        g_image = {}; g_thread = 0; SetLabelProvider(nullptr); ++g_epoch;
    });
    return nullptr;
}
Labels CurrentLabels() { return g_labels; }
struct ReloadState {
    WfeSettings settings; Labels labels, previousLabels = g_labels; GameImage image = g_image; Bindings api = g_api;
    DWORD thread = g_thread; uint64_t epoch = g_epoch; decltype(g_threadId) threadId = g_threadId; decltype(g_validate) validate = g_validate;
    ReloadState(const WfeSettings& v, const Labels& l) : settings(v), labels(ResolveLabels(l)) {}
    bool Stable() const {
        return Game::IsOwnerThread(g_reloadOwner) && g_installed && !g_callbacks && !g_painting &&
            g_epoch == epoch && g_thread == thread && g_threadId == threadId && g_validate == validate &&
            g_image.base == image.base && g_image.size == image.size && ApiTuple(g_api) == ApiTuple(api) && g_labels == previousLabels;
    }
    bool Matches() const { return ReloadOps::VerifyTwice([&] { return Stable(); }, threadId, thread, validate, image, settings); }
};
Reload::Reload() = default;
Reload::~Reload() { Cancel(); }
const char* Reload::Prepare(const WfeSettings& settings, const Labels& labels) {
    return PrepareWith(g_reloadOwner, g_installed && !g_callbacks && !g_painting, settings,
        [&](auto& s) { s = std::make_unique<ReloadState>(settings, labels); return nullptr; }, "Tooltip reload preparation rejected");
}
bool Reload::Current() const { return CurrentWith(g_reloadOwner); }
bool Reload::PublishPrepared() {
    return PublishWith([](ReloadState& s) { SwapNoThrow(g_settings, s.settings); SwapNoThrow(g_labels, s.labels); ++g_epoch; });
}
bool Reload::Cancel() { return CancelState(); }
}

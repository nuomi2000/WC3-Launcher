#include "AssistSourceRangeQueries.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include "AssistSourceGameObjects.h"

namespace WfeSourceRangeQueries {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using Geometry = WfeSourceDecals::Geometry;
using Visible = uint32_t(__thiscall*)(uintptr_t, uint32_t, uint32_t, uint32_t);
using Definition = uintptr_t(__thiscall*)(uint32_t);
using Misc = float*(__fastcall*)(float*, const char*, const char*, unsigned);
struct Bindings {
    NodeLookup lookup = nullptr; Visible visible = nullptr; RealOut sight = nullptr;
    Ability ability = nullptr; Definition definition = nullptr; Misc misc = nullptr;
} g_api;
struct Host {
    bool (*inGame)() = WfeSourceWindow::InGame;
    uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
    uint32_t (*classId)(const GameImage&, uintptr_t) = Objects::ClassId;
} g_host;
GameImage g_image;
bool g_initialized = false, g_active = false, g_busy = false;
DWORD g_thread = 0; uint64_t g_epoch = 0;

bool Ready() { return g_initialized && g_active && g_host.thread() == g_thread && g_host.inGame(); }
struct Context {
    uintptr_t ui = 0, world = 0, player = 0, selection = 0, unit = 0, node = 0;
    uint32_t low = 0, high = 0, owner = 0xFFFFFFFF;
    uint8_t playerId = 0xFF; uint16_t slot = 0xFFFF; uint64_t epoch = 0;
    bool Current() const {
        return Ready() && epoch == g_epoch && ui == g_host.ui() && Game::IsGameUiRoot(g_image, ui) &&
            world == Game::War3(g_image) && Game::ProbeByte(world, 0x3E3) && Game::ProbeByte(player, 0x37) &&
            playerId < 16 && Game::U8(player, 0x30, 0xFF) == playerId &&
            owner < 16 && Game::U32(unit, 0x58, 0xFFFFFFFF) == owner &&
            Game::SelectionMatches(g_image, world, slot, player, selection, unit, low, high, node);
    }
};
bool Capture(uintptr_t unit, Context& c) {
    if (!Ready() || !g_api.lookup || !g_api.visible) return false;
    c.ui = g_host.ui(); c.epoch = g_epoch; c.world = Game::War3(g_image); c.unit = unit;
    c.slot = Game::U16(c.world, 0x28, 0xFFFF);
    if (c.slot >= 16) return false;
    c.player = Game::PlayerAt(c.world, c.slot);
    c.playerId = Game::U8(c.player, 0x30, 0xFF);
    c.owner = Game::U32(unit, 0x58, 0xFFFFFFFF); c.selection = Game::Ptr(c.player, 0x34);
    if (!Game::ReadTag(unit, c.low, c.high) || !c.Current()) return false;
    c.node = g_api.lookup(c.low, c.high);
    if (!c.node || !c.Current()) return false;
    const auto pid = Game::U8(c.player, 0x30, 0xFF);
    return (g_api.visible(c.unit, pid, 0, 4) & 0xFF) != 0 && c.Current() && Game::U8(c.player, 0x30, 0xFF) == pid;
}
uintptr_t Node(const Context& c, uintptr_t tag) { return Game::LookupCheckedNode(g_api.lookup, tag, 0x83, [&] { return c.Current(); }); }
bool Position(const Context& c, float size, Geometry& result) {
    Geometry next; next.size = size;
    if (!std::isfinite(size) || size <= 0 || size > 1000000 || !c.Current() ||
        !Game::ReadReal(c.unit, 0x284, next.x) || !Game::ReadReal(c.unit, 0x288, next.y) || !Game::ReadReal(c.unit, 0x28C, next.z) ||
        std::fabs(next.x) > 100000000 || std::fabs(next.y) > 100000000 || std::fabs(next.z) > 100000000 || !c.Current()) return false;
    result = next; return true;
}
bool Radius(uintptr_t attack, float& range) {
    uint32_t count = 0;
    return Game::Read(attack, 0x250, count) && count > 0 && count <= 2 && Game::ReadReal(attack, 0x258, range);
}
bool Signatures(const GameImage& i) {
    return Sig::PtrEq(i, 0xA4A704 + 0xFC, 0x6516E0) &&
        Sig::CodePtr(i, 0x6516E0, {0x55,0x8B,0xEC,0x56,0x8B,0x35}, 0xBE4238) &&
        Sig::Call(i, 0x3ADFD, 0x37350) &&
        Sig::CheckCodes(i, {
            { 0x37350, {0x53,0x56,0x8B,0x35} }, { 0x651754, {0xC2,0xC,0} }, { 0x65175C, {0xC2,0xC,0} },
            { 0x3ADF0, {0x55,0x8B,0xEC,0x8B,0x51,0xC,0x83,0xEC,0xC} }, { 0x3AE57, {0xC2,4,0} },
            { 0x46F440, {0x55,0x8B,0xEC,0x56,0x8B,0x75,8} }, { 0x46F485, {0xC2,0x14,0} },
            { 0x68EDF0, {0x55,0x8B,0xEC,0x51,0x56,0x8D,0x45,0xFC,0x8B,0xF1} },
            { 0x68EE1B, {0x5E,0x8B,0xE5,0x5D,0xC3} },
            { 0x2A4B0, {0x55,0x8B,0xEC,0x83,0xEC,8,0x53,0x56,0x57,0x8B,0xF9} } });
}
void Reset() { g_api = {}; g_image = {}; g_initialized = g_active = g_busy = false; g_thread = 0; g_epoch = 0; }
template <class Fn>
bool RunQuery(uintptr_t unit, Geometry& geometry, Fn&& body) {
    geometry = {};
    if (!Ready() || g_busy) return false;
    Hooks::ScopedFlag busy(g_busy);
    Context c;
    return Capture(unit, c) && body(c);
}
}
void Entered() { if (g_initialized && g_host.thread() == g_thread) { ++g_epoch; g_active = true; } }
void Leaving() { if (g_initialized && g_host.thread() == g_thread) { ++g_epoch; g_active = false; } }
bool Attack(uintptr_t unit, Geometry& geometry) {
    return RunQuery(unit, geometry, [&](const Context& c) {
        const auto attack = Game::Ptr(unit, 0x1E8); float radius = 0;
        if (!attack || !Radius(attack, radius) || Game::Ptr(unit, 0x1E8) != attack || !c.Current()) return false;
        radius = (std::clamp)(radius, 0.f, 8192.f);
        return Position(c, radius * (radius > 150.f ? 2.5f : 3.f) + 64.f, geometry);
    });
}
bool Sight(uintptr_t unit, Geometry& geometry) {
    return RunQuery(unit, geometry, [&](const Context& c) {
        if (!g_api.sight) return false;
        const auto fieldLow = Game::U32(unit, 0x104, 0xFFFFFFFF), fieldHigh = Game::U32(unit, 0x108, 0xFFFFFFFF);
        const auto field = Node(c, unit + 0x104);
        if (!field || !c.Current()) return false;
        float radius = 0; g_api.sight(unit + 0xFC, &radius);
        const auto fieldCurrent = [&] {
            return c.Current() && Game::U32(unit, 0x104, 0xFFFFFFFF) == fieldLow &&
                Game::U32(unit, 0x108, 0xFFFFFFFF) == fieldHigh && Game::ProbeByte(field, 0x83);
        };
        if (!fieldCurrent() || !std::isfinite(radius) || radius < 0) return false;
        const auto owner = Game::U32(unit, 0x58, 0xFFFFFFFF);
        if (owner >= 16 || !Game::ClampUnitSight(unit, Game::PlayerAt(c.world, owner), radius, g_api.misc, fieldCurrent, true)) return false;
        return fieldCurrent() && Position(c, radius * 2.5f, geometry);
    });
}
bool Spell(uintptr_t unit, uint32_t id, Geometry& geometry) {
    if (!id || Game::ExcludedAbility(id)) { geometry = {}; return false; }
    return RunQuery(unit, geometry, [&](const Context& c) {
        if (!g_api.ability || !g_api.definition) return false;
        const auto ability = g_api.ability(unit, id, 0, 1, 1, 1);
        if (!c.Current() || !Game::ProbeByte(ability, 0x53) || Game::U32(ability, 0x34) != id) return false;
        const auto vt = Game::Ptr(ability, 0); uint32_t low = 0, high = 0;
        const auto level = Game::U32(ability, 0x50, 0xFFFFFFFF);
        if (!Game::ReadTag(ability, low, high)) return false;
        uintptr_t node = 0;
        const auto current = [&] {
            return c.Current() && Game::ProbeByte(ability, 0x53) && Game::Ptr(ability, 0) == vt &&
                Game::U32(ability, 0xC, 0xFFFFFFFF) == low && Game::U32(ability, 0x10, 0xFFFFFFFF) == high &&
                Game::U32(ability, 0x34) == id && Game::U32(ability, 0x50, 0xFFFFFFFF) == level && (!node || Game::ValidTagNode(node));
        };
        node = g_api.lookup(low, high);
        if (!current() || !Game::ValidTagNode(node)) return false;
        const auto data = g_api.definition(id);
        if (!current() || !Game::ProbeByte(data, 0x57)) return false;
        const auto count = Game::U32(data, 0x3C), levels = Game::Ptr(data, 0x54);
        if (!count || count > 4096 || level >= count || !levels) return false;
        const auto row = Memory::Add(levels, level * 0x68); float area = 0, cast = 0;
        if (!Game::ProbeByte(row, 0x67)) return false;
        const auto kind = g_host.classId(g_image, ability);
        if (!current() || Game::U32(data, 0x3C) != count || Game::Ptr(data, 0x54) != levels || !kind) return false;
        if (!Game::ReadReal(row + (kind == 0x4145626C ? 0x20 : 0x1C), area) || !Game::ReadReal(row + 0x18, cast)) return false;
        return current() && Position(c, (area != 0 ? area : cast) * 2.5f, geometry);
    });
}
const char* Initialize(const GameImage& image, bool enabled) {
    if (!enabled) return nullptr;
    if (g_initialized) return g_host.thread() == g_thread ? nullptr : "Source range queries require the owning UI thread";
    if (!image.base || !Signatures(image)) return "Source range-query instructions do not match 1.27a";
    Hooks::OnRollback(Reset);
    const Game::ImageBinder at{ image };
    g_image = image; g_thread = g_host.thread();
    g_api = { at[0x37350], at[0x6516E0], at[0x3ADF0], at[0x46F440], at[0x68EDF0], at[0x2A4B0] };
    g_initialized = true;
    return nullptr;
}
}

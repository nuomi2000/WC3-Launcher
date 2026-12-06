#include "AssistSourceDecals.h"
#include "AssistSourceCommon.h"
#include "AssistSourceWindow.h"

namespace WfeSourceDecals {
namespace {
using namespace WfeSource;
using Create = int32_t(__fastcall*)(const char*, const float*, const float*, const float*, uint32_t);
using Destroy = void(__thiscall*)(uintptr_t, int32_t);
constexpr char Texture[] = "WFETextures\\Indicators\\AoE_512.blp";
constexpr uint32_t OwnedFlags = 1u | 2u | 0x40u | 0x200u;
struct Host { bool (*inGame)() = WfeSourceWindow::InGame; decltype(&GetCurrentThreadId) thread = GetCurrentThreadId; } g_host;
struct Shape { float x, y, z, originX, originY, width, height; };
struct Slot {
    uintptr_t manager = 0, world = 0, texture = 0; int32_t id = -1;
    Shape shape{}; uint32_t colour = 0, baseColour = 0, flags = 0; bool blocked = false;
};
struct Binding { std::atomic<uintptr_t> manager{ 0 }; std::atomic<int32_t> id{ -1 }; std::atomic<bool> retired{ false }; };
std::array<Slot, 3> g_slots{};
std::array<Binding, 3> g_bindings{};
std::atomic<uint32_t> g_nativeDeletes{ 0 };
GameImage g_image; Create g_create = nullptr; Destroy g_destroy = nullptr;
bool g_initialized = false, g_active = false, g_busy = false, g_leaving = false;
DWORD g_thread = 0; uint64_t g_epoch = 0;

void Unbind(size_t n) { Game::Store(g_bindings[n].id, int32_t(-1)); g_bindings[n].manager.store(0, std::memory_order_relaxed); }
void ClearSlots() { for (size_t n = 0; n < g_slots.size(); ++n) { Unbind(n); g_bindings[n].retired = false; g_slots[n] = {}; } }
void Reset() {
    ClearSlots(); g_initialized = g_active = g_busy = g_leaving = false;
    g_image = {}; g_create = nullptr; g_destroy = nullptr; g_thread = 0; g_epoch = 0; g_nativeDeletes = 0;
}
struct Context {
    uintptr_t manager = 0, world = 0; uint64_t epoch = 0;
    bool Current(bool active = true) const {
        return g_initialized && (!active || g_active) && g_thread == g_host.thread() && epoch == g_epoch &&
            g_host.inGame() && world && manager && Game::War3(g_image) == world &&
            Game::Global(g_image, 0xBEE158) == manager && Game::ProbeSpan(manager, 0x2CF);
    }
};
Context Capture() { return { Game::Global(g_image, 0xBEE158), Game::War3(g_image), g_epoch }; }
uintptr_t Record(const Context& c, int32_t id, bool active = true) {
    if (id < 0 || !c.Current(active)) return 0;
    const auto count = Game::U32(c.manager, 0x2C8), capacity = Game::U32(c.manager, 0x2C4);
    if (count > capacity || count > 0x100000u || static_cast<uint32_t>(id) >= count) return 0;
    const auto record = Memory::Add(Game::Ptr(c.manager, 0x2CC), static_cast<size_t>(id) * 0xA0);
    return Game::ProbeSpan(record, 0x4F) ? record : 0;
}
bool Owned(size_t n, const Context& c, uintptr_t record) {
    const auto& slot = g_slots[n]; Shape shape{};
    return record && slot.id >= 0 && slot.manager == c.manager && slot.world == c.world &&
        !Game::Load(g_bindings[n].retired) && Game::U32(record, 0) == 1 &&
        Game::Ptr(record, 0x4C) == slot.texture && slot.texture && (Game::U32(record, 4) & OwnedFlags) == slot.flags &&
        Game::U32(record, 0x48) == slot.colour && Game::Read(record, 0xC, shape) && std::memcmp(&shape, &slot.shape, sizeof(shape)) == 0;
}
void Abandon(size_t n) { Unbind(n); g_slots[n] = {}; g_slots[n].blocked = true; }
void __fastcall DestroyHook(uintptr_t manager, uintptr_t, int32_t id) {
    g_nativeDeletes.fetch_add(1, std::memory_order_acq_rel);
    for (auto& b : g_bindings)
        if (Game::Load(b.id) == id && b.manager.load(std::memory_order_relaxed) == manager) Game::Store(b.retired, true);
    if (g_destroy) g_destroy(manager, id);
}
bool Signatures(const GameImage& i) {
    return Sig::CodePtr(i, 0x771083, {0xA1}, 0xBEE158) &&
        Sig::CheckCalls(i, { {0x76D43E,0x771060}, {0x76D445,0x713250}, {0x73676E,0x4F1A0} }) &&
        Sig::CheckCodes(i, {
            { 0x76D400, {0x55,0x8B,0xEC,0x83,0xEC,0x10} }, { 0x76D44D, {0xC2,0xC,0} },
            { 0x71325E, {0x8B,0x93,0xC8,2,0,0} }, { 0x713268, {0x8B,0x8B,0xCC,2,0,0} },
            { 0x71333F, {0xC7,0x47,0x4C,0,0,0,0} }, { 0x71337A, {0x83,0x4F,4,1} }, { 0x713386, {0xC2,0x14,0} },
            { 0x736750, {0x55,0x8B,0xEC,0x8B,0x45,8,0x56,0x57,0x8B,0xF9} },
            { 0x736760, {0x8B,0x87,0xCC,2,0,0} }, { 0x736788, {0x83,0x64,6,4,0xFE} }, { 0x73678F, {0xC2,4,0} } }) &&
        Memory::Range(i.Address(0xBE4238), 4) && Memory::Range(i.Address(0xBEE158), 4);
}
}
void Entered() { if (g_initialized && g_host.thread() == g_thread) { ++g_epoch; ClearSlots(); g_active = true; } }
void Leaving() {
    if (!g_initialized || g_host.thread() != g_thread || g_leaving) return;
    Hooks::ScopedFlag leaving(g_leaving);
    ++g_epoch; g_active = false;
    const auto c = Capture();
    for (size_t n = 0; n < g_slots.size(); ++n) {
        const auto id = g_slots[n].id;
        const bool owned = Owned(n, c, Record(c, id, false));
        Unbind(n); g_slots[n] = {};
        if (owned && c.Current(false) && g_destroy) g_destroy(c.manager, id);
        if (c.epoch != g_epoch) break;
    }
    if (c.epoch == g_epoch) ClearSlots();
}
bool Draw(Kind kind, const Geometry& geometry, uint32_t colour, bool customColour, bool visible) {
    const auto n = static_cast<size_t>(kind);
    if (n >= g_slots.size() || !g_initialized || !g_active || g_busy || g_leaving || g_host.thread() != g_thread || !g_host.inGame()) return false;
    if (!std::isfinite(geometry.x) || !std::isfinite(geometry.y) || !std::isfinite(geometry.z) ||
        !std::isfinite(geometry.size) || geometry.size <= 0 || geometry.size > 1000000) visible = false;
    auto& slot = g_slots[n];
    if (!visible && slot.id < 0) return false;
    Hooks::ScopedFlag busy(g_busy);
    const auto c = Capture(); if (!c.Current()) return false;
    auto record = Record(c, slot.id); const bool created = slot.id < 0;
    if (slot.id >= 0 && !Owned(n, c, record)) { Abandon(n); return false; }
    if (slot.blocked) return false;
    if (slot.id < 0) {
        if (!visible || !g_create) return false;
        const float sz = geometry.size, size[2] = { sz, sz }, pos[3] = { geometry.x, geometry.y, geometry.z }, orig[2] = { sz * .5f, sz * .5f };
        const auto deletes = Game::Load(g_nativeDeletes); const auto id = g_create(Texture, size, pos, orig, 1);
        if (!c.Current()) return false;
        if (deletes != Game::Load(g_nativeDeletes)) { Abandon(n); return false; }
        record = Record(c, id); Shape initial{};
        if (!record || Game::U32(record, 0) != 1 || !(Game::U32(record, 4) & 1) || !Game::Ptr(record, 0x4C) || !Game::Read(record, 0xC, initial)) return false;
        const auto baseCol = Game::U32(record, 0x48);
        slot = { c.manager, c.world, Game::Ptr(record, 0x4C), id, initial, baseCol, baseCol, Game::U32(record, 4) & OwnedFlags, false };
        g_bindings[n].retired = false; g_bindings[n].manager.store(c.manager, std::memory_order_relaxed); Game::Store(g_bindings[n].id, id);
    }
    if (!c.Current() || !Owned(n, c, record)) { Abandon(n); return false; }
    const auto tint = customColour ? colour : slot.baseColour;
    if (!visible && (slot.flags & 2u) == 0 && slot.colour == tint) return false;
    auto flags = Game::U32(record, 4); Shape shape = slot.shape;
    if (visible) {
        shape = { geometry.x, geometry.y, geometry.z, geometry.size * .5f, geometry.size * .5f, geometry.size, geometry.size };
        flags = created ? (flags | 0x24A) & ~0x400u : flags | 0xAu;
    } else flags &= ~2u;
    if (!Game::Write(record, 0xC, shape) || !Game::Write(record, 0x48, tint) || !Game::Write(record, 4, flags)) {
        Abandon(n); return false;
    }
    slot.shape = shape; slot.colour = tint; slot.flags = flags & OwnedFlags;
    return visible;
}
const char* Initialize(const GameImage& image, bool enabled) {
    if (!enabled) return nullptr;
    if (g_initialized) return g_host.thread() == g_thread ? nullptr : "Source decals require the owning UI thread";
    if (!image.base || !Signatures(image)) return "Source decal instructions do not match 1.27a";
    return Hooks::RunInBatch("Source decal transaction could not start", "Source decal transaction could not commit", [&]() -> const char* {
        const Game::ImageBinder at{ image }; g_image = image; g_thread = g_host.thread();
        g_create = at[0x76D400]; g_destroy = at[0x736750]; Hooks::OnRollback(Reset);
        if (!Hooks::AttachOne(g_destroy, DestroyHook)) return "Source decal hook installation failed";
        g_initialized = true; return nullptr;
    });
}
}

#include "AssistSourceAllyAbilities.h"
#include "AssistSourceCommon.h"
#include "AssistSourceWindow.h"

namespace WfeSourceAllyAbilities {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using Predicate = uint32_t(__thiscall*)(uintptr_t);
using Entry = uint32_t(__fastcall*)(uintptr_t, uintptr_t);
using Dispatch = Flags; using Owner = int(__thiscall*)(uintptr_t);
struct Host {
    bool (*inGame)() = WfeSourceWindow::InGame;
    uintptr_t (*ui)() = WfeSourceWindow::GameUi;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
} g_host;
GameImage g_image;
Predicate g_gate = nullptr, g_visible = nullptr;
std::array<Entry, 2> g_entries{};
std::array<Flags, 2> g_dispatch{};
NodeLookup g_lookup = nullptr; Ability g_ability = nullptr; Replay g_replay = nullptr; Owner g_owner = nullptr;
bool (*g_hidden)() = nullptr;
bool g_initialized = false, g_active = false, g_busy = false;
DWORD g_thread = 0; uint64_t g_epoch = 0; uintptr_t g_retiredUi = 0;

bool Enabled() { return enabled && g_initialized && g_active && g_host.thread() == g_thread && g_host.inGame() && (!g_hidden || !g_hidden()) && !g_busy; }
struct Context {
    uintptr_t ui = 0, unit = 0, node = 0, war3 = 0; uint32_t low = 0, high = 0; uint64_t epoch = 0;
    bool Current() const {
        return enabled && g_initialized && g_active && g_host.thread() == g_thread && epoch == g_epoch &&
            g_host.inGame() && (!g_hidden || !g_hidden()) && ui == g_host.ui() && ui != g_retiredUi && Game::IsGameUiRoot(g_image, ui) &&
            war3 == Game::War3(g_image) && Game::ProbeByte(unit, 0x1E3) && Game::IsVt(g_image, unit, 0xA4A704) &&
            Game::U32(unit, 0xC, 0xFFFFFFFF) == low && Game::U32(unit, 0x10, 0xFFFFFFFF) == high && (!node || Game::ValidTagNode(node));
    }
};
bool Capture(uintptr_t unit, Context& c) {
    c.ui = g_host.ui(); c.unit = unit; c.epoch = g_epoch; c.war3 = Game::War3(g_image);
    if (!c.war3 || !g_lookup || !Game::ReadTag(unit, c.low, c.high) || !c.Current()) return false;
    c.node = g_lookup(c.low, c.high); return c.node && c.Current();
}
uintptr_t Node(const Context& c, uintptr_t tag) { return Game::LookupCheckedNode(g_lookup, tag, 0x7B, [&] { return c.Current(); }); }
struct Players { uintptr_t local = 0, owner = 0; uint8_t ownerId = 0xFF; };
bool PlayersFor(const Context& c, Players& p) {
    if (!c.Current() || !g_replay || !g_owner) return false;
    const auto offset = g_replay() ? 0x2A : 0x28;
    if (!c.Current()) return false;
    const auto slot = Game::U16(c.war3, offset, 0xFFFF);
    if (slot >= 16 || !Game::ProbeSpan(p.local = Game::PlayerAt(c.war3, slot), 0xFF)) return false;
    const int owner = g_owner(c.unit);
    if (!c.Current() || Game::U16(c.war3, offset, 0xFFFF) != slot || Game::PlayerAt(c.war3, slot) != p.local || owner < 0 || owner >= 16) return false;
    p.owner = Game::PlayerAt(c.war3, owner);
    return Game::ProbeSpan(p.owner, 0x33) && (p.ownerId = Game::U8(p.owner, 0x30, 0xFF)) < 16;
}
bool ObserverFor(const Context& c, const Players& p) { const auto node = Node(c, p.local + 0xF8); return node && Game::U32(node, 0x78) != 0; }
bool Shared(const Context& c, const Players& p) {
    const auto ctx = Game::Ptr(p.local, 0x38), node = ctx ? Node(c, Memory::Add(ctx, 0x40)) : 0;
    return node && Game::Ptr(p.local, 0x38) == ctx && Game::U8(p.owner, 0x30, 0xFF) == p.ownerId && (Game::U32(node, 0x78) & (1u << p.ownerId));
}
bool Visible(const Context& c) {
    if (!c.Current() || !Game::Ptr(c.unit, 0x28)) return false;
    const auto flags = Game::U32(c.unit, 0x20);
    Players p;
    if ((flags & 1) || !(flags & 2) || (Game::U32(c.unit, 0x5C) & 0x100) || !PlayersFor(c, p)) return false;
    return ObserverFor(c, p) ? c.Current() : c.Current() && (p.owner == p.local || Shared(c, p)) && c.Current();
}
bool Special(const Context& c) {
    for (const uint32_t id : { 0x416D6169u, 0x41736569u, 0x4173656Cu }) {
        if (!c.Current() || !g_ability) return false;
        const auto ability = g_ability(c.unit, id, 0, 1, 1, 1);
        if (!c.Current()) return false;
        if (ability) return true;
    }
    return false;
}
uint32_t __fastcall GateHook(uintptr_t unit, uintptr_t) {
    if (!g_gate) return 0;
    if (!Enabled() || !unit || !Game::IsVt(g_image, unit, 0xA4A704)) return g_gate(unit);
    Hooks::ScopedFlag busy(g_busy); Context c; Players p;
    if (!Capture(unit, c) || !PlayersFor(c, p)) return 0;
    if (ObserverFor(c, p)) return c.Current() ? 1 : 0;
    if (!c.Current()) return 0;
    if (Shared(c, p) && Game::Ptr(unit, 0x28)) return c.Current() ? 1 : 0;
    return c.Current() && Special(c) ? 1 : 0;
}
uintptr_t MaxUserAddress() {
    static const uintptr_t limit = [] {
        SYSTEM_INFO si{}; GetSystemInfo(&si);
        const auto raw = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
        return raw >= 0x10000u ? raw : uintptr_t{ 0x7FFEFFFFu };
    }();
    return limit;
}
uint32_t Handle(size_t index, uintptr_t unit, uintptr_t ability) {
    if (!g_entries[index]) return 0;
    if (!Enabled() || (unit && ability && !Game::IsVt(g_image, unit, 0xA4A704))) return g_entries[index](unit, ability);
    if (!unit || !ability) return 0;
    Hooks::ScopedFlag busy(g_busy); Context c;
    if (!Capture(unit, c) || !Game::ProbeByte(ability, 0x1BF)) return 1;
    const auto vt = Game::Ptr(ability, 0), order = Game::Ptr(ability, 0x1BC);
    const auto low = Game::U32(ability, 0xC), high = Game::U32(ability, 0x10);
    const bool hasOrderPtr = order >= 0x10000u && order <= MaxUserAddress() - 12u;
    uint32_t id = 0xD0142;
    if (hasOrderPtr && !Game::Read(order, 8, id)) return 1;
    const auto current = [&] {
        return c.Current() && Game::ProbeByte(ability, 0x1BF) && Game::Ptr(ability, 0) == vt &&
            Game::U32(ability, 0xC) == low && Game::U32(ability, 0x10) == high && Game::Ptr(ability, 0x1BC) == order &&
            (!hasOrderPtr || Game::U32(order, 8, id ^ 1u) == id);
    };
    if (!current() || !g_visible) return 1;
    const bool native = (g_visible(unit) & 0xFF) != 0;
    if (!current() || (!native && !Visible(c))) return 1;
    if (current() && g_dispatch[index]) g_dispatch[index](unit, id);
    return 1;
}
uint32_t __fastcall FirstHook(uintptr_t unit, uintptr_t ability) { return Handle(0, unit, ability); }
uint32_t __fastcall SecondHook(uintptr_t unit, uintptr_t ability) { return Handle(1, unit, ability); }
bool Signatures(const GameImage& i) {
    return Sig::CodePtr(i, 0x66E710, {0x56,0x8B,0x35}, 0xBE4238) && Sig::CodePtr(i, 0x651530, {0xA1}, 0xBE4238) &&
        Sig::CheckCodes(i, {
            { 0x392830, {0x57,0x8B,0xF9,0x85,0xD2,0x75,4,0x33,0xC0,0x5F,0xC3,0x8B,0x82,0xBC,1,0,0} },
            { 0x3927F0, {0x57,0x8B,0xF9,0x85,0xD2,0x75,4,0x33,0xC0,0x5F,0xC3,0x8B,0x82,0xBC,1,0,0} },
            { 0x392869, {0xC3} }, { 0x392829, {0xC3} },
            { 0x660E40, {0x55,0x8B,0xEC,0x8B,0x81,0xE0,1,0,0} }, { 0x660EAA, {0xC2,4,0} },
            { 0x660D90, {0x55,0x8B,0xEC,0x56,0x8B,0xF1} }, { 0x660E0A, {0xC2,4,0} },
            { 0x651535, {0x0F,0xB7,0x40,0x28,0x50} }, { 0x65153F, {0xC3} },
            { 0x37350, {0x53,0x56,0x8B,0x35} }, { 0x30E9A0, {0xB9,0x0D,0,0,0,0xE8} },
            { 0x46F440, {0x55,0x8B,0xEC,0x56,0x8B,0x75,8} }, { 0x46F485, {0xC2,0x14,0} },
            { 0x668670, {0x8B,0x41,0x58,0xC3} }, { 0x66ADB0, {0xB8,0x75,0x33,0x77,0x2B,0xC3} } }) &&
        Sig::CheckCalls(i, { {0x392851,0x651530}, {0x392811,0x651530}, {0x39285D,0x660E40}, {0x39281D,0x660D90}, {0x65153A,0x651540} }) &&
        Sig::CheckPtrs(i, { {0xA4A704 + 0xEC, 0x668670}, {0xA4A704 + 0x1C, 0x66ADB0} });
}
void Reset() {
    g_initialized = g_active = g_busy = false; g_thread = 0; g_epoch = 0; g_retiredUi = 0; g_image = {};
    g_gate = g_visible = nullptr; g_entries = {}; g_dispatch = {};
    g_lookup = nullptr; g_ability = nullptr; g_replay = nullptr; g_owner = nullptr; g_hidden = nullptr;
}
}
void Entered() { if (g_initialized && g_host.thread() == g_thread) { ++g_epoch; g_retiredUi = 0; g_active = true; } }
void Leaving() { if (g_initialized && g_host.thread() == g_thread) { ++g_epoch; g_active = false; g_retiredUi = 0; } }
void Retire(uintptr_t layout) {
    if (!g_initialized || g_host.thread() != g_thread) return;
    if (const auto ui = g_host.ui(); ui && layout == Memory::Add(ui, 0xB4)) { ++g_epoch; g_retiredUi = ui; }
}
const char* Initialize(const WfeSettings& settings, const GameImage& image, bool (*hidden)()) {
    if (!settings.Valid()) return "Invalid source ally-ability settings";
    if (!settings.InterfaceAllyAbilityBar) return nullptr;
    if (g_initialized) return g_host.thread() == g_thread ? nullptr : "Source ally abilities require the owning UI thread";
    if (!image.base || !Signatures(image)) return "Source ally-ability instructions do not match 1.27a";
    return Hooks::RunInBatch("Source ally-ability transaction could not start", "Source ally-ability transaction could not commit", [&]() -> const char* {
        const Game::ImageBinder at{ image };
        g_image = image; g_thread = g_host.thread(); g_hidden = hidden;
        g_gate = at[0x66E710]; g_visible = at[0x651530]; g_entries = { at[0x392830], at[0x3927F0] };
        g_dispatch = { at[0x660E40], at[0x660D90] }; g_lookup = at[0x37350]; g_ability = at[0x46F440];
        g_replay = at[0x30E9A0]; g_owner = at[0x668670]; Hooks::OnRollback(Reset);
        if (!Hooks::AttachBatch({ Hooks::MakeEntry(g_gate, GateHook),
            Hooks::MakeEntry(g_entries[0], FirstHook), Hooks::MakeEntry(g_entries[1], SecondHook) }))
            return "Source ally-ability hook installation failed";
        enabled = g_initialized = true; return nullptr;
    });
}
}

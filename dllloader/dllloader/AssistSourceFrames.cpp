#include "AssistSourceFrames.h"
#include "AssistSourceCommon.h"
#include <unordered_map>

namespace WfeSourceFrames {
namespace {
using namespace WfeSource;
constexpr DWORD kCtor = 0xA9000, kDtor = 0xA92B0, kRemove = 0xA1870, kTextVtable = 0x95B050, kTextBodyVtable = 0x95B164;
using Allocate = Abi::Allocate; using Free = Abi::Free; using Unary = Abi::Unary;
using Flags = Abi::Flags; using PointValue = Abi::Point; using Absolute = Abi::Absolute;
using Construct = uintptr_t(__thiscall*)(uintptr_t, uintptr_t, uint32_t, uint32_t);
using Font = void(__thiscall*)(uintptr_t, const char*, float, uint32_t);
using TextValue = void(__thiscall*)(uintptr_t, const char*);
struct Bindings {
    Allocate allocate = nullptr; Free free = nullptr; Construct construct = nullptr; Flags destroy = nullptr;
    Unary hide = nullptr, show = nullptr; Font font = nullptr; TextValue text = nullptr;
    Flags dirty = nullptr, clear = nullptr, layout = nullptr; PointValue point = nullptr; Absolute absolute = nullptr;
};
struct Record { uint64_t generation; std::string text; bool visible = false; };
GameImage g_image; Bindings g_api; Unary g_destructor = nullptr;
decltype(&GetCurrentThreadId) g_threadId = GetCurrentThreadId;
DWORD g_thread = 0; uint64_t g_generation = 0, g_clearEpoch = 0;
bool g_clearing = false, g_installed = false;
std::unordered_map<uintptr_t, Record> g_frames;

bool Owner() { return g_installed && g_thread && g_threadId() == g_thread; }
bool Identity(uintptr_t frame) {
    return frame >= 0x10000 && frame + 0x240 >= frame &&
        Game::Ptr(frame, 0) == g_image.Address(kTextVtable) && Game::Ptr(frame, 0xB4) == g_image.Address(kTextBodyVtable);
}
uintptr_t Body(uintptr_t frame) {
    const auto vt = Game::Ptr(frame, 0);
    if (!vt) return 0;
    if (Sig::VtableIn(g_image, vt, { kTextBodyVtable, 0x98C4D4, 0x95C850, 0x98F6A8, 0x98F148, 0x98F52C })) return frame;
    return Sig::VtableIn(g_image, vt, { kTextVtable, 0x98C3EC, 0x95C768 }) ? Memory::Add(frame, 0xB4) : 0;
}
Bindings NativeBindings(const GameImage& image) {
    const Game::ImageBinder at{ image };
    return { at[0x120628], at[0x1205CE], at[kCtor], at[kRemove], at[0xA3430], at[0xA3BA0],
        at[0x9CE60], at[0xAA130], at[0xA9E70], at[0xBCB50], at[0xBD630], at[0xBD8A0], at[0xBD830] };
}
bool Signatures(const GameImage& image) {
    return Sig::CheckAllocFree(image) && Sig::CheckCodes(image, {
        { kCtor, {0x55,0x8B,0xEC,0x6A,0xFF,0x68} }, { kDtor, {0x55,0x8B,0xEC,0x6A,0xFF,0x68} },
        { kRemove, {0x55,0x8B,0xEC,0x56,0xFF,0x75,8,0x8B,0xF1,0xE8,0xD2,0x76,0xFF,0xFF} }, { kRemove + 0x47, {0xC2,4,0} },
        { 0x98F50, {0x55,0x8B,0xEC,0x56,0x57,0x8B,0xF1,0xE8} }, { 0x9CE60, {0x55,0x8B,0xEC,0x56,0x8B,0xF1,0x8B,0x4E,0x30} },
        { 0x9CE88, {0x8B,0x16,0x8B,0xCE,0x50,0x89,0x46,0x30,0xFF,0x52,0x7C} }, { 0xA9D10, {0x55,0x8B,0xEC,0x56,0xFF,0x75,8,0x8B,0xF1,0xE8} },
        { 0xAA130, {0x55,0x8B,0xEC,0x53,0x56,0x57,0x8B,0x7D,8} }, { 0xA9E70, {0x55,0x8B,0xEC,0xF7,0x45,8,0,1,0,0} },
        { 0xBCB50, {0x55,0x8B,0xEC,0x56,0x8B,0xF1} }, { 0xBD630, {0x55,0x8B,0xEC} },
        { 0xBD8A0, {0x55,0x8B,0xEC,0x53,0x8B,0x5D,8} }, { 0xBD830, {0x55,0x8B,0xEC,0x53,0x8B,0x5D,8} },
        { 0xA3430, {0x53,0x8B,0xD9,0x56,0x57,0x8B,0xB3,0x74,1,0,0} }, { 0xA3BA0, {0x53,0x8B,0xD9,0x56,0x57,0x8B,0xB3,0x74,1,0,0} } }) && Sig::CheckPtrs(image, {
        { kTextVtable, 0x31FB0 }, { kTextVtable + 0x7C, 0xA9D10 }, { kTextVtable + 0xD0, 0xA3430 },
        { kTextVtable + 0xD4, 0xA3BA0 }, { kTextVtable + 0xD8, kRemove } });
}
void __fastcall DestructorHook(uintptr_t frame, uintptr_t) {
    if (g_threadId() == g_thread) g_frames.erase(frame);
    if (g_destructor) g_destructor(frame);
}
bool InstallDestructor(uintptr_t target) { return Hooks::AttachTarget(g_destructor, target, DestructorHook); }
template <class Pred, class Call, class Update>
bool MutateFrame(Text text, Pred&& changed, Call&& call, Update&& update) {
    if (!Alive(text)) return false;
    auto it = g_frames.find(text.address);
    if (changed(it->second)) {
        call();
        it = g_frames.find(text.address);
        if (it == g_frames.end() || it->second.generation != text.generation) return false;
        update(it->second);
    }
    return true;
}
}
bool Alive(Text text) {
    if (!Owner() || !text.address || !text.generation) return false;
    const auto it = g_frames.find(text.address);
    if (it == g_frames.end() || it->second.generation != text.generation) return false;
    if (Identity(text.address)) return true;
    g_frames.erase(it); return false;
}
bool SetStyle(Text text, const Style& style) {
    if (!Alive(text) || !std::isfinite(style.size) || style.size <= 0 || style.size > 0.1f ||
        !std::isfinite(style.shadowX) || !std::isfinite(style.shadowY) || std::fabs(style.shadowX) > 0.1f || std::fabs(style.shadowY) > 0.1f) return false;
    const auto frame = text.address;
    g_api.font(frame, "Fonts\\FRIZQT__.TTF", style.size, 0);
    if (!Alive(text) || !Memory::Range(Game::Ptr(frame, 0x30), sizeof(uintptr_t))) return false;
    const auto flags = Game::Ptr(frame, 0x1F0); uint32_t old = 0, defaults = 0;
    if (Memory::Read(flags, old) && Memory::Read(Memory::Add(flags, 4), defaults)) {
        const uint32_t next = old | defaults | 0x8C;
        if (next != old && Memory::Write(flags, next)) { g_api.dirty(frame, next ^ old); if (!Alive(text)) return false; }
    }
    if (!Game::Writable(frame, 0x240)) return false;
    for (const auto off : { 0x21C, 0x220, 0x224, 0x22C, 0x230, 0x23C }) Game::Write(frame, off, uint32_t{ 1 });
    for (const auto off : { 0x1F4, 0x1F8, 0x1FC }) Game::Write(frame, off, style.color);
    Game::Write(frame, 0x200, style.shadow);
    Game::Write(frame, 0x208, 0.0f); Game::Write(frame, 0x20C, 0.0f);
    Game::Write(frame, 0x210, style.shadowX); Game::Write(frame, 0x214, style.shadowY);
    Game::Write(frame, 0xC, Game::U32(frame, 0xC) | Game::U32(frame, 0x10) | 2u);
    g_api.layout(Memory::Add(frame, 0xB4), 1);
    return Alive(text);
}
Text Create(uintptr_t parent, const Style& style, uint32_t layer, uint32_t priority) {
    const auto parentBody = Body(parent);
    if (!Owner() || g_clearing || !parentBody || layer > 15 || priority > 100000) return {};
    const auto epoch = g_clearEpoch;
    const auto raw = g_api.allocate(0x240, "WC3SourceText", 0, 0);
    const auto freeRaw = [&] { if (raw) g_api.free(raw, "WC3SourceText", 0, 0); return Text{}; };
    if (!Game::Writable(raw, 0x240) || !Owner() || g_clearing || epoch != g_clearEpoch || Body(parent) != parentBody) return freeRaw();
    const auto frame = g_api.construct(raw, parent, layer, priority);
    if (!frame) return freeRaw();
    if (frame != raw || !Identity(frame)) return {};
    Text text{ frame, ++g_generation };
    if (!g_frames.emplace(frame, Record{ text.generation, {}, false }).second) return {};
    if (epoch != g_clearEpoch || g_clearing || Body(parent) != parentBody || !SetStyle(text, style)) { Destroy(text); return {}; }
    g_api.hide(frame);
    return Alive(text) ? text : Text{};
}
bool SetText(Text text, std::string_view value) {
    if (value.size() > 16384 || value.find('\0') != std::string::npos) return false;
    return MutateFrame(text, [&](const Record& r) { return r.text != value; },
        [&] { static thread_local std::string s; s.assign(value.data(), value.size()); g_api.text(text.address, s.c_str()); },
        [&](Record& r) { r.text.assign(value.data(), value.size()); });
}
bool Show(Text text, bool visible) {
    return MutateFrame(text, [&](const Record& r) { return r.visible != visible; },
        [&] { (visible ? g_api.show : g_api.hide)(text.address); },
        [&](Record& r) { r.visible = visible; });
}
bool ClearPoints(Text text) {
    if (!Alive(text)) return false;
    g_api.clear(Memory::Add(text.address, 0xB4), 1); return true;
}
bool Point(Text text, uint32_t point, uintptr_t relative, uint32_t relativePoint, float x, float y) {
    const auto body = Body(relative);
    if (!Alive(text) || !body || point > 8 || relativePoint > 8 || !std::isfinite(x) || !std::isfinite(y)) return false;
    g_api.point(Memory::Add(text.address, 0xB4), point, body, relativePoint, x, y, 1); return true;
}
bool AbsolutePoint(Text text, uint32_t point, float x, float y) {
    if (!Alive(text) || point > 8 || !std::isfinite(x) || !std::isfinite(y)) return false;
    g_api.absolute(Memory::Add(text.address, 0xB4), point, x, y, 1); return true;
}
void Destroy(Text& text) {
    const bool owned = Alive(text); const auto address = text.address; text = {};
    if (owned) { g_frames.erase(address); g_api.destroy(address, 1); }
}
void Clear() {
    if (!Owner()) return;
    ++g_clearEpoch;
    if (g_clearing) return;
    Hooks::ScopedFlag guard(g_clearing);
    while (!g_frames.empty()) { auto text = Text{ g_frames.begin()->first, g_frames.begin()->second.generation }; Destroy(text); }
}
const char* Initialize() {
    GameImage image;
    if (const auto err = Game::InitGate(true, g_installed, g_threadId() == g_thread, true, Signatures, &Initialize, image,
        "Source frames initialization rejected")) return err;
    if (g_installed) return nullptr;
    const auto api = NativeBindings(image); g_thread = g_threadId();
    if (!InstallDestructor(image.Address(kDtor))) { g_thread = 0; return "Source text-frame lifecycle hook failed"; }
    g_image = image; g_api = api; g_installed = true;
    Hooks::OnRollback([] { g_installed = false; g_destructor = nullptr; g_api = {}; g_image = {}; g_thread = 0; });
    return nullptr;
}
}

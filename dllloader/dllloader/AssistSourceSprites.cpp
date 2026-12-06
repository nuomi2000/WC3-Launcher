#include "AssistSourceSprites.h"
#include "AssistSourceSpriteAssets.h"
#include "AssistSourceCommon.h"
#include <unordered_map>

namespace WfeSourceSprites {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
constexpr DWORD kFrameVtable = 0x95A8A4, kBodyVtable = 0x95A994, kGlueVtable = 0x95CE64, kModelVtable = 0x96485C;
using FrameCtor = uintptr_t(__thiscall*)(uintptr_t, uintptr_t, uint32_t, uint32_t);
using GlueCtor = uintptr_t(__thiscall*)(uintptr_t, uintptr_t, uintptr_t);
using Factory = uintptr_t(__fastcall*)(uint32_t, uintptr_t);
using Load = void(__fastcall*)(uintptr_t, const char*, uint32_t, uint32_t, uint32_t, uint32_t);
using Attach = void(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, uint32_t, uintptr_t);
using Tag = uint32_t(__fastcall*)(const char*, uint32_t);
using Animation = float(__fastcall*)(uintptr_t, const uint32_t*, uint32_t, uint32_t);
using Seek = void(__thiscall*)(uintptr_t, float);
using Remove = Flags; using Retain = uintptr_t(__thiscall*)(uintptr_t);
struct Bindings {
    Allocate allocate = nullptr; Free free = nullptr; FrameCtor frame = nullptr; GlueCtor glue = nullptr;
    Factory factory = nullptr, flags = nullptr; Load load = nullptr; Attach attach = nullptr; Unary release = nullptr;
    Flags remove = nullptr; Delete deleteGlue = nullptr; Unary glueBase = nullptr, hide = nullptr, show = nullptr;
    Tag tag = nullptr; Animation animation = nullptr; Seek seek = nullptr; Retain retain = nullptr;
};
struct Record { uint64_t generation = 0; uintptr_t model = 0, glue = 0; float progress = -1; bool visible = false; };
struct GlueRecord { uintptr_t frame = 0; uint64_t generation = 0; bool orphaned = false; };
struct CooldownRecord { uintptr_t model = 0, resource = 0; uint64_t generation = 0; std::string original; bool yielded = false; };
GameImage g_image; Bindings g_api;
Unary g_frameDtor = nullptr, g_glueDtor = nullptr; Delete g_frameDelete = nullptr;
HMODULE g_resources = nullptr; DWORD g_thread = 0;
uint64_t g_generation = 0, g_clearEpoch = 0;
bool g_clearing = false, g_installed = false; const char* g_error = nullptr;
std::unordered_map<uintptr_t, Record> g_frames;
std::unordered_map<uintptr_t, GlueRecord> g_glues;
std::unordered_map<uintptr_t, CooldownRecord> g_cooldowns;
struct PendingRemoval; PendingRemoval* g_removing = nullptr;
struct PendingRemoval {
    uintptr_t frame; bool retired = false; PendingRemoval* previous;
    explicit PendingRemoval(uintptr_t address) : frame(address), previous(g_removing) { g_removing = this; }
    ~PendingRemoval() { g_removing = previous; }
};
void NativeRetired(uintptr_t frame) { for (auto item = g_removing; item; item = item->previous) if (item->frame == frame) item->retired = true; }
const char* PrepareAssets() {
    if (WfeSourceSpriteAssets::Ready()) return nullptr;
    std::wstring dir;
    return Game::ExecutableDir(dir) ? WfeSourceSpriteAssets::Prepare(g_resources, dir) : "Invalid source sprite game directory";
}
struct Host { const char* (*prepare)() = PrepareAssets; decltype(&GetCurrentThreadId) thread = GetCurrentThreadId; } g_host;

bool Owner() { return g_installed && g_thread && g_host.thread() == g_thread; }
bool FrameIdentity(uintptr_t frame) {
    return Game::IsVt(g_image, frame, kFrameVtable) && Game::Ptr(frame, 0xB4) == g_image.Address(kBodyVtable) && Game::ProbeU32(frame, 0x1AC);
}
bool GlueIdentity(uintptr_t glue, uintptr_t frame) { return Game::IsVt(g_image, glue, kGlueVtable) && Game::Ptr(glue, 0x124) == frame; }
bool ModelIdentity(uintptr_t model) { return Game::IsVt(g_image, model, kModelVtable) && Game::ProbeU32(model, 0x1A0); }
uintptr_t Model(uintptr_t frame) { return FrameIdentity(frame) && Game::U32(frame, 0x174) == 1 ? Game::Ptr(Game::Ptr(frame, 0x178), 0) : 0; }
void DetachModel(uintptr_t frame) { if (FrameIdentity(frame) && ModelIdentity(Model(frame))) g_api.attach(frame, 0, 0, 0xFFFFFFFF, 0); }
void Retire(uintptr_t frame) {
    g_cooldowns.erase(frame);
    const auto found = g_frames.find(frame); if (found == g_frames.end()) return;
    const auto record = found->second; g_frames.erase(found);
    if (const auto glue = g_glues.find(record.glue); glue != g_glues.end() && glue->second.generation == record.generation) glue->second.orphaned = true;
    DetachModel(frame);
}
template <class Call> void RunFrameRetire(uintptr_t frame, Call&& call) {
    if (g_host.thread() != g_thread) { call(); return; }
    NativeRetired(frame); PendingRemoval removal(frame); Retire(frame);
    if (!removal.retired && !g_frames.count(frame)) call();
}
void __fastcall FrameDtorHook(uintptr_t frame, uintptr_t) { RunFrameRetire(frame, [&] { if (g_frameDtor) g_frameDtor(frame); }); }
uintptr_t __fastcall FrameDeleteHook(uintptr_t frame, uintptr_t, uint32_t flags) {
    uintptr_t res = frame; RunFrameRetire(frame, [&] { if (g_frameDelete) res = g_frameDelete(frame, flags); }); return res;
}
void __fastcall GlueDtorHook(uintptr_t glue, uintptr_t) {
    if (g_host.thread() != g_thread) { if (g_glueDtor) g_glueDtor(glue); return; }
    NativeRetired(glue); PendingRemoval body(glue); bool orphaned = false;
    if (const auto found = g_glues.find(glue); found != g_glues.end()) {
        const auto record = found->second; orphaned = record.orphaned; g_glues.erase(found);
        if (const auto frame = g_frames.find(record.frame); frame != g_frames.end() && frame->second.generation == record.generation) {
            g_frames.erase(frame); PendingRemoval child(record.frame); DetachModel(record.frame);
            orphaned = orphaned || child.retired || g_frames.count(record.frame) != 0;
        }
    }
    if (body.retired || g_glues.count(glue)) return;
    if (orphaned) g_api.glueBase(glue); else if (g_glueDtor) g_glueDtor(glue);
}
bool Install(uintptr_t frameDtor, uintptr_t frameDelete, uintptr_t glueDtor) {
    g_frameDtor = reinterpret_cast<Unary>(frameDtor); g_frameDelete = reinterpret_cast<Delete>(frameDelete); g_glueDtor = reinterpret_cast<Unary>(glueDtor);
    if (Hooks::AttachBatch({ Hooks::MakeEntry(g_frameDtor, FrameDtorHook),
        Hooks::MakeEntry(g_frameDelete, FrameDeleteHook), Hooks::MakeEntry(g_glueDtor, GlueDtorHook) })) return true;
    g_frameDtor = nullptr; g_frameDelete = nullptr; g_glueDtor = nullptr; return false;
}
Bindings NativeBindings(const GameImage& image) {
    const Game::ImageBinder at{ image };
    return { at[0x120628], at[0x1205CE], at[0xA2C20], at[0xC1730], at[0x1850D0], at[0x35A2F0], at[0x186A90], at[0xA3A10],
        at[0x4F1A0], at[0xA1870], at[0xC1840], at[0xB8F30], at[0xA3430], at[0xA3BA0], at[0x6A6EF0], at[0x186590], at[0x186530], at[0x4F200] };
}
bool Signatures(const GameImage& image) {
    for (const auto rva : { 0xA2C20,0xA2E70,0xA2F90,0xC1730,0xC17D0,0xB8F30,0x1850D0,0x186A90 })
        if (!Sig::Code(image, rva, {0x55,0x8B,0xEC,0x6A,0xFF,0x68})) return false;
    return Sig::CheckAllocFree(image) && Sig::CheckCodes(image, {
        { 0x4F200, {0x85,0xC9,0x75,3,0x33,0xC0,0xC3} },
        { 0xA1870, {0x55,0x8B,0xEC,0x56,0xFF,0x75,8} }, { 0xC1840, {0x55,0x8B,0xEC,0x56,0x8B,0xF1,0xE8} },
        { 0x4F1A0, {0xE8,0x3B,0,0,0,0xFF,0x48,4} }, { 0x6A6EF0, {0x56,0x57,0x8B,0xFA,0x8B,0xF1} },
        { 0x186590, {0x55,0x8B,0xEC,0x83,0xEC,0x10,0x53,0x8B,0xD9} }, { 0x186530, {0x55,0x8B,0xEC,0x56,0x8B,0xF1} },
        { 0x35A2F0, {0x55,0x8B,0xEC,0x51,0x56,0x8D,0x45,0xFC} }, { 0xA3A10, {0x55,0x8B,0xEC,0x53,0x56,0x57,0x8B,0xF9} },
        { 0xA3430, {0x53,0x8B,0xD9,0x56,0x57} }, { 0xA3BA0, {0x53,0x8B,0xD9,0x56,0x57} } }) &&
        Sig::CheckPtrs(image, { { kFrameVtable + 4, 0xA2F90 }, { kFrameVtable + 0xD8, 0xA1870 }, { kGlueVtable + 8, 0xC1840 }, { kModelVtable + 4, 0x1836D0 } });
}
bool StyleModel(uintptr_t model) {
    std::array<float, 9> matrix{};
    if (!ModelIdentity(model) || !Game::Writable(model, 0x1A4) || !Game::Read(model, 0x108, matrix)) return false;
    constexpr float scales[]{ .4f, .6f, 1.0f };
    for (size_t row = 0; row < 3; ++row) {
        double norm = 0;
        for (size_t col = 0; col < 3; ++col) { const auto v = matrix[row * 3 + col]; if (!std::isfinite(v)) return false; norm += double(v) * v; }
        if (!std::isfinite(norm) || norm < 1e-12) return false;
        const auto factor = static_cast<float>(scales[row] / std::sqrt(norm));
        for (size_t col = 0; col < 3; ++col) matrix[row * 3 + col] *= factor;
    }
    const auto setDirty = [&](size_t off) { return Game::Write(model, off, BYTE(Game::U8(model, off) | 8)); };
    return Game::Write(model, 0x108, matrix) && setDirty(0x139) &&
        Game::Write(model, 0xE8, 1.0f) && setDirty(0xD9) && Game::Write(model, 0x190, 0.0f) && setDirty(0x181);
}
uintptr_t CooldownNativeModel(uintptr_t frame) {
    if (!FrameIdentity(frame) || Game::U32(frame, 0x174) != 1) return 0;
    const auto model = Game::Ptr(Game::Ptr(frame, 0x178), 0);
    const int tier = Game::ModelTier(g_image, Game::Ptr(model, 0));
    return tier && Game::ProbeU32(model, tier == 2 ? 0x1A0 : 0xA0) ? model : 0;
}
bool CooldownReloadable(uintptr_t model) {
    if (!model || Game::Ptr(model, 0x24)) return false;
    if (Game::ModelTier(g_image, Game::Ptr(model, 0)) == 2)
        if (const auto children = Game::Ptr(model, 0x7C); children && children != model + 0x7C) return false;
    return Game::U32(model, 4) > 0;
}
bool ReadCooldownPath(uintptr_t model, char(&buf)[1024], size_t& len) noexcept {
    return Memory::FastReadCString(Game::Ptr(Game::Ptr(model, 0x60), 0x1C), buf, sizeof(buf), len);
}
bool CooldownPathEquals(uintptr_t model, std::string_view expected) noexcept {
    char buf[1024]{}; size_t len = 0; return ReadCooldownPath(model, buf, len) && std::string_view(buf, len) == expected;
}
std::string CooldownPath(uintptr_t model) {
    char buf[1024]{}; size_t len = 0; return ReadCooldownPath(model, buf, len) ? std::string(buf, len) : std::string{};
}
void LoadModel(uintptr_t model, const char* path, uint32_t flags) {
    g_api.load(model, path, Game::Global<uint32_t>(g_image, 0xBED148),
        Game::Global<uint32_t>(g_image, 0xBED144), Game::Global<uint32_t>(g_image, 0xBED140), flags);
}
bool ReloadCooldown(uintptr_t frame, uint64_t generation, const std::string& path) {
    const auto found = g_cooldowns.find(frame);
    if (found == g_cooldowns.end() || found->second.generation != generation) return false;
    const auto model = found->second.model;
    const auto valid = [&] {
        const auto c = g_cooldowns.find(frame);
        return c != g_cooldowns.end() && c->second.generation == generation && CooldownNativeModel(frame) == model;
    };
    if (!CooldownReloadable(model) || !g_api.retain) return false;
    const auto flags = static_cast<uint32_t>(g_api.flags(1, 0));
    if (!valid()) return false;
    LoadModel(model, path.c_str(), flags);
    if (!valid() || CooldownPath(model) != path || !Memory::Range(Game::Ptr(model, 0x20), 4)) return false;
    if (Game::ModelTier(g_image, Game::Ptr(model, 0)) == 2) {
        const auto tag = g_api.tag("stand", 4); if (!valid()) return false;
        g_api.animation(model, &tag, 1, 0); if (!valid()) return false;
    }
    const auto retained = g_api.retain(model);
    if (retained != model || !valid()) { if (retained) g_api.release(retained); return false; }
    g_api.attach(frame, 0, model, 0xFFFFFFFF, 0); g_api.release(retained);
    if (!valid() || CooldownPath(model) != path) return false;
    g_cooldowns.at(frame).resource = Game::Ptr(model, 0x60); return true;
}
template <class LiveFn, class CtorFn, class VerifyFn>
uintptr_t AllocConstruct(size_t size, const char* tag, LiveFn&& live, CtorFn&& ctor, VerifyFn&& verify, const char*& outErr) {
    const auto raw = g_api.allocate(size, tag, 0, 0);
    const auto freeAnd = [&](const char* e) { if (raw) g_api.free(raw, tag, 0, 0); outErr = e; return uintptr_t{ 0 }; };
    if (!Game::Writable(raw, size)) return freeAnd("Duration alloc failed");
    if (!live()) return freeAnd("Duration canceled");
    const auto obj = ctor(raw);
    if (!obj) return freeAnd("Duration ctor failed");
    if (obj != raw || !verify(obj)) { outErr = "Duration identity mismatch"; return 0; }
    return obj;
}
Record* FindFrame(Sprite sprite) {
    const auto f = g_frames.find(sprite.address);
    return f != g_frames.end() && f->second.generation == sprite.generation ? &f->second : nullptr;
}
}
const char* LastError() { return g_error; }
bool SetCooldownArt(uintptr_t frame, bool enabled) {
    if (!Owner()) return false;
    if (auto found = g_cooldowns.find(frame); found != g_cooldowns.end()) {
        const auto& rec = found->second;
        const bool owns = !rec.yielded && CooldownNativeModel(frame) == rec.model &&
            Game::Ptr(rec.model, 0x60) == rec.resource && CooldownPathEquals(rec.model, WfeSourceSpriteAssets::CooldownModel);
        if (enabled) { if (!owns) found->second.yielded = true; return owns; }
        if (!owns) { g_cooldowns.erase(found); return true; }
        if (!ReloadCooldown(frame, rec.generation, rec.original)) { g_error = "Cannot restore native cooldown artwork"; return false; }
        g_cooldowns.erase(frame); g_error = nullptr; return true;
    }
    if (!enabled) return true;
    const auto model = CooldownNativeModel(frame);
    if (!CooldownReloadable(model)) return false;
    const auto original = CooldownPath(model);
    if (original.empty() || original == WfeSourceSpriteAssets::CooldownModel) return false;
    if (const auto error = g_host.prepare()) { g_error = error; return false; }
    if (CooldownNativeModel(frame) != model || CooldownPath(model) != original) return false;
    const auto generation = ++g_generation;
    if (!g_cooldowns.emplace(frame, CooldownRecord{ model, Game::Ptr(model, 0x60), generation, original, false }).second) return false;
    if (!ReloadCooldown(frame, generation, WfeSourceSpriteAssets::CooldownModel)) {
        ReloadCooldown(frame, generation, original);
        if (const auto cur = g_cooldowns.find(frame); cur != g_cooldowns.end() && cur->second.generation == generation) g_cooldowns.erase(cur);
        g_error = "Cannot replace native cooldown artwork"; return false;
    }
    g_error = nullptr; return true;
}
void ClearCooldownArt() {
    if (!Owner()) return;
    std::vector<uintptr_t> frames; for (const auto& pair : g_cooldowns) frames.push_back(pair.first);
    for (const auto frame : frames) SetCooldownArt(frame, false);
}
bool Alive(Sprite sprite) {
    if (!Owner() || !sprite.address || !sprite.generation) return false;
    const auto found = g_frames.find(sprite.address);
    return found != g_frames.end() && found->second.generation == sprite.generation && FrameIdentity(sprite.address) &&
        GlueIdentity(found->second.glue, sprite.address) && Model(sprite.address) == found->second.model && ModelIdentity(found->second.model);
}
Sprite CreateDuration(uintptr_t ui, uintptr_t icon) {
    const auto uiType = Game::Ptr(ui, 0);
    if (!Owner() || g_clearing || !Sig::VtableIn(g_image, uiType, { 0x98C3EC, 0x95C768 }) ||
        !Game::Writable(icon, 0x128) || !Game::IsVt(g_image, icon, 0x98F148)) return {};
    const auto epoch = g_clearEpoch;
    const auto host = [&] {
        return Owner() && !g_clearing && epoch == g_clearEpoch && Game::Ptr(ui, 0) == uiType && Game::IsVt(g_image, icon, 0x98F148);
    };
    if ((g_error = g_host.prepare()) != nullptr) return {};
    if (!host()) { g_error = "Duration canceled"; return {}; }
    const char* err = nullptr;
    const auto frame = AllocConstruct(0x1B0, "WC3SourceDuration", host, [&](uintptr_t raw) { return g_api.frame(raw, ui, 0, 5000); }, FrameIdentity, err);
    if (!frame) { g_error = err; return {}; }
    auto sprite = Sprite{ frame, ++g_generation };
    if (!g_frames.emplace(frame, Record{ sprite.generation }).second) { g_error = "Duration frame owned"; return {}; }
    auto fail = [&](const char* e) { g_error = e; Destroy(sprite); return Sprite{}; };
    const auto liveRec = [&]() -> Record* { return host() && FrameIdentity(frame) ? FindFrame(sprite) : nullptr; };
    if (!liveRec()) return fail("Duration canceled");
    g_api.hide(frame); if (!liveRec()) return fail("Duration removed");
    const auto model = g_api.factory(1, 0); if (!ModelIdentity(model)) return fail("Duration model failed");
    auto failModel = [&](const char* e) { g_api.release(model); return fail(e); };
    if (!liveRec()) return failModel("Duration canceled");
    const auto flags = uint32_t(g_api.flags(1, 0));
    if (!liveRec()) return failModel("Duration canceled");
    LoadModel(model, WfeSourceSpriteAssets::DurationModel, flags);
    if (!liveRec() || !Memory::Range(Game::Ptr(model, 0x20), 4)) return failModel("Duration load failed");
    g_api.attach(frame, 0, model, 0xFFFFFFFF, 0); g_api.release(model);
    auto* rec = liveRec(); if (!rec || Model(frame) != model) return fail("Duration attach failed");
    rec->model = model;
    const auto glue = AllocConstruct(0x128, "WC3SourceDurationGlue", [&] { return liveRec() != nullptr; },
        [&](uintptr_t raw) { return g_api.glue(raw, icon, frame); }, [&](uintptr_t g) { return GlueIdentity(g, frame); }, err);
    if (!glue) return fail(err);
    if (!(rec = liveRec())) {
        if (g_glues.emplace(glue, GlueRecord{ frame, sprite.generation, true }).second) g_api.deleteGlue(glue, 1);
        return fail("Duration removed");
    }
    rec->glue = glue; g_glues.emplace(glue, GlueRecord{ frame, sprite.generation });
    Game::Write(frame, 0xC, Game::U32(frame, 0xC) | Game::U32(frame, 0x10) | 2u);
    const auto tag = g_api.tag("stand", 4); if (!liveRec() || !Alive(sprite)) return fail("Duration removed");
    g_api.animation(model, &tag, 1, 2);
    if (!Alive(sprite) || Memory::FastValue<int16_t>(model + 0x2C, -1) != 0 || !StyleModel(model)) return fail("Duration animation failed");
    g_api.show(frame); if (!Alive(sprite)) return fail("Duration removed");
    g_frames.at(frame).visible = true; g_error = nullptr; return sprite;
}
bool Show(Sprite sprite, bool visible) {
    if (!Alive(sprite)) return false;
    auto* rec = FindFrame(sprite); uint32_t flags = 0;
    const bool liveVisible = Game::Read(sprite.address, 0xB0, flags) ? ((flags & 1u) == 0u) : rec->visible;
    if (liveVisible != visible) {
        (visible ? g_api.show : g_api.hide)(sprite.address);
        if (!(rec = FindFrame(sprite))) return false;
    }
    rec->visible = visible; return Alive(sprite);
}
bool Progress(Sprite sprite, float remainingFraction) {
    if (!Alive(sprite) || !std::isfinite(remainingFraction)) return false;
    const auto position = 1.0f - (std::clamp)(remainingFraction, 0.0f, 1.0f);
    auto* rec = FindFrame(sprite);
    if (rec->progress != position) {
        if (Memory::FastValue<int16_t>(rec->model + 0x2C, -1) != 0) return false;
        g_api.seek(rec->model, position);
        if (!(rec = FindFrame(sprite))) return false;
        rec->progress = position;
    }
    return Alive(sprite);
}
void Destroy(Sprite& sprite) {
    if (!Owner()) return;
    const auto value = sprite; sprite = {};
    const auto found = g_frames.find(value.address);
    if (found == g_frames.end() || found->second.generation != value.generation) return;
    const auto record = found->second;
    if (GlueIdentity(record.glue, value.address)) g_api.deleteGlue(record.glue, 1);
    else {
        PendingRemoval removal(value.address); Retire(value.address);
        if (!removal.retired && !g_frames.count(value.address) && FrameIdentity(value.address)) g_api.remove(value.address, 1);
    }
}
void Clear() {
    if (!Owner()) return;
    ++g_clearEpoch; if (g_clearing) return;
    Hooks::ScopedFlag guard(g_clearing);
    while (!g_frames.empty()) { auto s = Sprite{ g_frames.begin()->first, g_frames.begin()->second.generation }; Destroy(s); }
    while (!g_glues.empty()) {
        const auto it = g_glues.begin();
        if (GlueIdentity(it->first, it->second.frame)) g_api.deleteGlue(it->first, 1); else g_glues.erase(it);
    }
}
const char* Initialize(const GameImage& image) {
    if (g_installed) return g_host.thread() == g_thread ? nullptr : "Source sprites require the owning UI thread";
    if (Hooks::HasLegacyWfe()) return "Source sprites require exclusive legacy-WFE ownership";
    if (!image.base || !Signatures(image)) return "Source sprite instructions do not match 1.27a";
    HMODULE resources = nullptr;
    if (!Hooks::PinModule(&Initialize, &resources)) return "Cannot pin source sprites";
    g_thread = g_host.thread();
    if (!Install(image.Address(0xA2E70), image.Address(0xA2F90), image.Address(0xC17D0))) { g_thread = 0; return "Source sprite lifecycle hooks failed"; }
    g_image = image; g_api = NativeBindings(image); g_resources = resources; g_installed = true; g_error = nullptr;
    Hooks::OnRollback([] {
        g_installed = false; g_thread = 0; g_frameDtor = nullptr; g_frameDelete = nullptr; g_glueDtor = nullptr;
        g_api = {}; g_image = {}; g_resources = nullptr; g_error = nullptr;
    });
    return nullptr;
}
}

#include "AssistSourceFont.h"
#include "AssistSourceCommon.h"
#include <limits>

namespace WfeSourceFont {
using namespace WfeSource;
namespace {
template <class R = void, class... Args>
R CallThis(uintptr_t fn, uintptr_t self, Args... args) { return reinterpret_cast<R(__thiscall*)(uintptr_t, Args...)>(fn)(self, args...); }
int ScanReadableCString(uintptr_t address, size_t maxCount, unsigned char minChar, char* dst, size_t& outLen) noexcept {
    outLen = 0;
    __try {
        for (size_t i = 0; i < maxCount; ++i) {
            const char c = *reinterpret_cast<const volatile char*>(address + i);
            if (!c) return 1;
            if (static_cast<unsigned char>(c) < minChar) return -1;
            if (dst) dst[i] = c;
            ++outLen;
        }
        return 0;
    } __except (Memory::Exception(GetExceptionCode())) { return -1; }
}
bool ResourceMethods(const GameImage& image, DWORD type, DWORD first, DWORD destroy, bool verifyExec = true) {
    return image.Address(type, 8) && Sig::VtablePair(image, type, 0, first, destroy) &&
        (!verifyExec || (Game::Executable(image.Address(first)) && Game::Executable(image.Address(destroy))));
}
bool Resource(const GameImage& image, uintptr_t object, DWORD type, size_t extent, DWORD first, DWORD destroy) {
    return Memory::Range(object, extent) && Game::Ptr(object, 0) == image.Address(type, 8) &&
        Memory::FastValue<int32_t>(object + 4) > 0 && ResourceMethods(image, type, first, destroy, false);
}
bool ScanCStringPages(uintptr_t address, size_t limit, unsigned char minChar, std::string* output) {
    if (output) output->clear();
    std::string value;
    for (size_t offset = 0; offset < limit;) {
        const auto cur = Memory::Add(address, offset); MEMORY_BASIC_INFORMATION info{};
        if (!cur || !VirtualQuery(reinterpret_cast<const void*>(cur), &info, sizeof(info)) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(info.Protect & Memory::Readable)) return false;
        const auto start = reinterpret_cast<uintptr_t>(info.BaseAddress);
        if (cur < start || cur - start >= info.RegionSize) return false;
        char scratch[256];
        size_t step = (std::min)(limit - offset, static_cast<size_t>(info.RegionSize - (cur - start))), chunkLen = 0;
        if (output) step = (std::min)(step, sizeof(scratch));
        const int rc = ScanReadableCString(cur, step, minChar, output ? scratch : nullptr, chunkLen);
        if (rc < 0) return false;
        if (output) value.append(scratch, chunkLen);
        if (rc > 0) { if (!output) return true; if (value.empty()) return false; *output = std::move(value); return true; }
        offset += chunkLen;
    }
    return false;
}
bool Path(uintptr_t address, std::string& output) { return address && ScanCStringPages(address, kMaxPathBytes, 32, &output); }
bool Frame(const GameImage& image, uintptr_t object, Target& target) {
    const auto type = image.Address(0x95CE00, 0x6C), hide = image.Address(0xB96B0), show = image.Address(0xBA100);
    if (!type || !hide || !show || !Game::Writable(object, 0xC4) || Game::Ptr(object, 0) != type || Game::U32(object, 4) != 9) return false;
    target.object = object; target.parent = Game::Ptr(object, 0x74);
    if (!Game::Writable(target.parent, 0x98) || Game::U32(target.parent, 4) != 9) return false;
    target.parentVtable = Game::Ptr(target.parent, 0);
    if (!image.base || target.parentVtable < image.base || target.parentVtable - image.base > image.size ||
        0x6C > image.size - (target.parentVtable - image.base) || Game::Ptr(target.parentVtable, 0x64) != hide ||
        Game::Ptr(target.parentVtable, 0x68) != show || Game::Ptr(target.parent, 0x44) == target.parent) return false;
    target.value.height = Game::F32(object, 0x90); target.scale = Game::F32(object, 0x60);
    const auto phys = target.scale * target.value.height;
    return std::isfinite(target.value.height) && target.value.height > 0 && target.value.height <= 2 &&
        std::isfinite(target.scale) && target.scale > 0 && std::isfinite(phys) && phys > 0;
}
bool RenderFields(const GameImage& image, const Target& target) {
    std::array<float, 4> rect{}; const auto textPtr = Game::Ptr(target.object, 0x9C);
    if (!Game::Read(target.object, 0x44, rect) || (textPtr && !ScanCStringPages(textPtr, 1024 * 1024, 1, nullptr))) return false;
    for (float v : rect) if (!std::isfinite(v)) return false;
    if (!std::isfinite(rect[2] - rect[0]) || !std::isfinite(rect[3] - rect[1])) return false;
    for (unsigned offset : { 0xB0u, 0xB4u, 0xB8u, 0xBCu })
        if (const auto v = Game::F32(target.object, offset); !std::isfinite(v) || !std::isfinite(v * target.scale)) return false;
    if (Game::U32(target.object, 0x7C) & 1u) {
        if (const auto root = Game::Ptr(target.parent, 0x68); root && Game::U32(target.parent, 0x94)) {
            const uint64_t idx = uint64_t{ Game::U32(target.parent, 0x84) } * 5 + Game::U32(target.object, 0x78);
            if (idx >= 50 || !Game::Writable(root, 0x2CC) || !Game::IsVt(image, root, 0x95C768) ||
                Game::Ptr(root, 0xB4) != image.Address(0x95C850)) return false;
        }
    }
    return true;
}
bool SameBinding(const Target& a, const Target& b) { return a.object == b.object && a.parent == b.parent && a.parentVtable == b.parentVtable; }
bool SameFont(const Target& a, const Target& b) {
    return SameBinding(a, b) && a.scale == b.scale && a.handle == b.handle && a.font == b.font && a.file == b.file && a.value == b.value;
}
ReferencedFont Reference(const Target& t) { return { t.handle, t.font, t.file, t.value.path, t.value.flags }; }
bool SameReference(const ReferencedFont& a, const ReferencedFont& b) { return a.handle == b.handle && a.font == b.font && a.file == b.file; }
bool SamePath(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    auto fold = [](unsigned char c) { return c == '/' ? static_cast<unsigned char>('\\') : (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + 32) : c; };
    for (size_t i = 0; i < a.size(); ++i) if (fold(a[i]) != fold(b[i])) return false;
    return true;
}
bool Valid(const Value& v, float scale) {
    if (v.path.empty() || v.path.size() >= kMaxPathBytes || v.flags > 3 || !std::isfinite(v.height) || v.height <= 0 || v.height > 2 ||
        !std::isfinite(v.height * scale) || v.height * scale <= 0) return false;
    for (unsigned char c : v.path) if (c < 32) return false;
    return true;
}
bool RefCountSaturated(uintptr_t handle) { return Memory::FastValue<int32_t>(handle + 4) == (std::numeric_limits<int32_t>::max)(); }
bool PreflightCommon(const GameImage& image, uintptr_t object, Target& output, bool checkRender, bool checkRefCap) {
    Target target;
    if (!DecodeSimple(image, object, target) || (checkRender && !RenderFields(image, target)) ||
        !Game::Writable(target.handle, 0x24) || (checkRefCap && RefCountSaturated(target.handle)) ||
        (target.cache && !Game::Writable(target.cache, 0xC))) return false;
    output = std::move(target); return true;
}
}

bool DecodeReferenced(const GameImage& image, uintptr_t handle, ReferencedFont& output) {
    ReferencedFont target; target.handle = handle;
    if (!Resource(image, handle, 0x9645BC, 0x24, 0x17E690, 0xE2170)) return false;
    target.font = Game::Ptr(handle, 0x20);
    if (!Memory::Range(target.font, 0x1BC)) return false;
    target.flags = Game::U32(target.font, 0x1B8) & 3u; target.file = Game::Ptr(target.font, 0xA0);
    if (!Memory::Range(target.file, 0x20) || !Path(Game::Ptr(target.file, 0x1C), target.path)) return false;
    output = std::move(target); return true;
}
bool DecodeSimple(const GameImage& image, uintptr_t object, Target& output) {
    Target target; ReferencedFont ref;
    if (!Frame(image, object, target)) return false;
    target.handle = Game::Ptr(object, 0x8C); target.cache = Game::Ptr(object, 0xA0);
    if (!DecodeReferenced(image, target.handle, ref) ||
        (target.cache && !Resource(image, target.cache, 0x9645DC, 0xC, 0x17E710, 0x17EDB0))) return false;
    target.font = ref.font; target.file = ref.file; target.value.path = std::move(ref.path); target.value.flags = ref.flags;
    output = std::move(target); return true;
}
bool InspectNativeFunctions(const GameImage& image, NativeFunctions& output) {
    if (!ResourceMethods(image, 0x9645BC, 0x17E690, 0xE2170) || !ResourceMethods(image, 0x9645DC, 0x17E710, 0x17EDB0) ||
        !Sig::CheckCodes(image, {
            { 0x4F1E0, {0x8B,0xC1,0xC3} }, { 0x4F200, {0x85,0xC9,0x75,3,0x33,0xC0,0xC3} }, { 0x4F20C, {0xFF,0x40,4,0xC3} },
            { 0x4F1A5, {0xFF,0x48,4,0x75,7,0x8B,0x10,0x8B,0xC8,0xFF,0x62,4,0xC3} },
            { 0x17F870, {0x55,0x8B,0xEC,0x81,0xEC,0x20,1,0,0} },
            { 0x17F986, {0xF6,0xC3,1,0x0F,0x45,0xC1,0xF6,0xC3,2,0x74,3,0x83,0xC8,2} },
            { 0x17F91D, {0xC2,4,0} }, { 0x17F9DF, {0xC2,4,0} }, { 0x17F9FE, {0xC2,4,0} },
            { 0xC0B40, {0x55,0x8B,0xEC,0xF3,0x0F,0x10,0x45,0x0C} }, { 0xC0B57, {0xF3,0x0F,0x11,0x86,0x90,0,0,0} },
            { 0xC0BA6, {0x8B,0x4D,8,0x85,0xC9,0x74,0x40} }, { 0xC0BCF, {0x39,0x55,0x10,0x51,0x0F,0x45,0xD0} },
            { 0xC0C13, {0xC2,0x0C,0} }, { 0xC1500, {0x55,0x8B,0xEC,0x83,0xEC,0x14,0x53,0x56,0x57} },
            { 0xC161D, {0x89,0x86,0xA0,0,0,0} }, { 0xC16A1, {0xC2,4,0} },
            { 0xBF960, {0xF6,0x41,0x7C,1,0x74,0x0B,0xFF,0x71,0x78,0x8B,0x49,0x74} }, { 0xBF971, {0xC3} },
            { 0xB9900, {0x55,0x8B,0xEC,0x8B,0x51,0x68,0x85,0xD2,0x74,0x22} },
            { 0xB9913, {0x8B,0x89,0x84,0,0,0,0x8B,0x45,8,0x8D,4,0x88,3,0xC1} },
            { 0xB9921, {0xC7,0x84,0x82,4,2,0,0,1,0,0,0} }, { 0xB992D, {0xC2,4,0} } }) ||
        !Sig::CheckCalls(image, {
            { 0x4F207, 0x4F1E0 }, { 0x4F1A0, 0x4F1E0 }, { 0x17F9AC, 0xCEBD0 }, { 0x17F9E9, 0x4F1C0 },
            { 0xC0B63, 0x4F1A0 }, { 0xC0B7C, 0x4F1A0 }, { 0xC0BA1, 0xBF960 }, { 0xC0BDB, 0x17F870 },
            { 0xC0C09, 0xC1500 }, { 0xC1528, 0x4F1A0 }, { 0xC160E, 0x17F6E0 }, { 0xC1696, 0xBF960 }, { 0xBF96C, 0xB9900 } }, true)) return false;
    output = { image.Address(0x17F870), image.Address(0x4F200), image.Address(0x4F1A0),
        image.Address(0xC0B40), image.Address(0xC1500), image.Address(0xBF960) };
    return true;
}
bool PreflightReferences(const GameImage& image, uintptr_t object, Target& output) { return PreflightCommon(image, object, output, false, true); }
bool PreflightRender(const GameImage& image, uintptr_t object, Target& output) { return PreflightCommon(image, object, output, true, false); }
bool InspectDefaultFontGetter(const GameImage& image, uintptr_t& output) {
    BYTE bytes[] = {
        0x53,0x56,0x57,0x8B,0xF9,0x33,0xF6,0x8B,0x0D,0,0,0,0,0x8B,0xDA,0x85,0xC9,0x74,0x25,0x57,0x68,0,0,0,0,
        0xE8,0x62,0xD7,0xCF,0xFF,0x85,0xC0,0x74,0x16,0x8B,0x0D,0,0,0,0,0x56,0x57,0x68,0,0,0,0,
        0xE8,0x5C,0xD6,0xCF,0xFF,0x5F,0x5E,0x5B,0xC3,0x85,0xDB,0x74,9,0x8B,0xCB,0xE8,0x1D,0x17,0,0,
        0xEB,5,0xE8,0x56,0xF0,0xFF,0xFF,0x85,0xC0,0x74,0x18,0x57,0x8D,0x48,0x1C,0xE8,0x59,0xDF,0,0,
        0x85,0xC0,0x75,4,0x33,0xF6,0xEB,7,0x8B,0x70,0x1C,0x85,0xF6,0x75,0x26,0xB9,0,0,0,0,
        0xE8,0xF0,0x16,0,0,0x85,0xC0,0x74,0x18,0x57,0x8D,0x48,0x1C,0xE8,0x33,0xDF,0,0,0x85,0xC0,
        0x75,8,0x33,0xF6,0x5F,0x8B,0xC6,0x5E,0x5B,0xC3,0x8B,0x70,0x1C,0x5F,0x8B,0xC6,0x5E,0x5B,0xC3 };
    static_assert(sizeof(uintptr_t) == 4 && sizeof(bytes) == 146, "1.27a DefaultFontResolver layout mismatch");
    for (const auto& rel : std::array<std::pair<DWORD, DWORD>, 5>{{ {0x324AD9,0xBE5C6C},{0x324AE5,0x989708},{0x324AF4,0xBE5C6C},{0x324AFB,0x989708},{0x324B37,0x951C84} }}) {
        const auto target = image.Address(rel.second, 4);
        if (!target || !Memory::Range(target, 4)) return false;
        std::memcpy(bytes + rel.first - 0x324AD0, &target, 4);
    }
    if (!image.Code(0x324AD0, bytes, sizeof(bytes)) ||
        !Memory::Matches(image.Address(0x989708, 11), "CustomSkin", 11) ||
        !Memory::Matches(image.Address(0x951C84, 8), "Default", 8)) return false;
    for (DWORD callee : { 0x22250u, 0x22160u, 0x326230u, 0x323B70u, 0x332A80u }) if (!Game::Executable(image.Address(callee))) return false;
    output = image.Address(0x324AD0);
    return true;
}
bool DefaultFontResolver::Initialize(const GameImage& image) {
    uintptr_t getter = 0;
    return InspectDefaultFontGetter(image, getter) && InitializeWith(image, getter, true) && (hasExpectedCode_ = Memory::FastRead(getter_, expectedCode_));
}
bool DefaultFontResolver::InitializeWith(const GameImage& image, uintptr_t getter, bool inspect) {
    if (getter_ || !Game::Executable(getter)) return false;
    image_ = image; getter_ = getter; inspect_ = inspect; thread_ = GetCurrentThreadId(); return true;
}
#ifdef WFE_SOURCE_FONT_TESTING
bool DefaultFontResolver::InitializeForTest(uintptr_t getter) { return InitializeWith({}, getter, false); }
#endif
bool DefaultFontResolver::Read(std::string& output, Gate current) {
    if (!getter_ || GetCurrentThreadId() != thread_ || busy_ || !current) return false;
    Hooks::ScopedFlag reset(busy_);
    if (!current()) return false;
    if (inspect_) {
        std::array<BYTE, 146> live{};
        if (!hasExpectedCode_ || !Memory::FastRead(getter_, live) || live != expectedCode_) return false;
    }
    const auto path = reinterpret_cast<uintptr_t(__fastcall*)(const char*, uintptr_t)>(getter_)("MasterFont", 0);
    std::string value;
    if (!current() || !Path(path, value) || !current()) return false;
    output = std::move(value); return true;
}
bool Owner::Initialize(const GameImage& image, uintptr_t object, Gate gate) {
    NativeFunctions fns; return InspectNativeFunctions(image, fns) && InitializeWith(image, object, std::move(gate), fns);
}
bool Owner::InitializeWith(const GameImage& image, uintptr_t object, Gate gate, const NativeFunctions& fns) {
    if (initialized_ || !gate) return false;
    for (auto entry : { fns.acquire, fns.retain, fns.release, fns.clear, fns.refresh, fns.invalidate }) if (!Game::Executable(entry)) return false;
    Target target;
    if (!gate(false) || !PreflightRender(image, object, target)) return false;
    image_ = image; functions_ = fns; current_ = std::move(gate); binding_ = target; thread_ = GetCurrentThreadId(); initialized_ = true; return true;
}
#ifdef WFE_SOURCE_FONT_TESTING
bool Owner::InitializeForTest(const GameImage& image, uintptr_t object, Gate gate, const NativeFunctions& fns) {
    return InitializeWith(image, object, std::move(gate), fns);
}
#endif
bool Owner::ReleaseFont(const ReferencedFont& ref) {
    if (!ref.handle) return true;
    ReferencedFont now;
    if (!DecodeReferenced(image_, ref.handle, now) || !SameReference(ref, now) || !Game::Writable(ref.handle, 0x24)) return false;
    CallThis(functions_.release, ref.handle); return true;
}
bool Owner::ReleaseCache(uintptr_t cache) {
    if (!cache) return true;
    if (!Resource(image_, cache, 0x9645DC, 0xC, 0x17E710, 0x17EDB0) || !Game::Writable(cache, 0xC)) return false;
    CallThis(functions_.release, cache); return true;
}
bool Owner::ReleaseHeld() { const auto lease = std::move(held_); held_ = {}; return ReleaseFont(lease); }
bool Owner::GiveUp() { owned_ = false; blocked_ = true; return ReleaseHeld(); }
bool Owner::Ready(bool restoring, Target& output) {
    if (retired_ || !current_(restoring) || !PreflightRender(image_, binding_.object, output) || !SameBinding(binding_, output)) return false;
    if (owned_ && !SameFont(written_, output)) { GiveUp(); return false; }
    return true;
}
bool Owner::Finish(bool result) {
    busy_ = false;
    if (retired_) { Hooks::ScopedFlag guard(busy_); owned_ = pendingRestore_ = false; return ReleaseHeld() && result; }
    if (pendingRestore_) { pendingRestore_ = false; Restore(); return false; }
    return result;
}
void Owner::Retire() {
    if (!OnThread()) return;
    retired_ = true; pendingRestore_ = false;
    if (!busy_) { Hooks::ScopedFlag guard(busy_); owned_ = false; ReleaseHeld(); }
}
bool Owner::MatchesApplied(const Value& value) const {
    if (!OnThread() || !owned_ || retired_ || blocked_ || busy_) return false;
    if (value.height != written_.value.height || value.flags != written_.value.flags || !SamePath(value.path, written_.value.path)) return false;
    const auto obj = binding_.object;
    return obj && Game::IsVt(image_, obj, 0x95CE00) && Game::U32(obj, 4) == 9 &&
        Game::Ptr(obj, 0x74) == written_.parent && Game::Ptr(obj, 0x8C) == written_.handle &&
        Game::F32(obj, 0x90) == written_.value.height && Game::F32(obj, 0x60) == written_.scale &&
        Game::IsVt(image_, written_.handle, 0x9645BC) && Memory::FastValue<int32_t>(written_.handle + 4) > 0 &&
        Game::Ptr(written_.handle, 0x20) == written_.font && Game::Ptr(written_.font, 0xA0) == written_.file;
}
bool Owner::Set(const Value& value) { if (!OnThread() || retired_ || blocked_ || busy_) return false; busy_ = true; return Finish(SetImpl(value)); }
bool Owner::SetImpl(const Value& value) {
    Target before, now; ReferencedFont desired;
    if (!Ready(false, before) || !Valid(value, before.scale)) return false;
    if (SamePath(value.path, before.value.path) && value.height == before.value.height && value.flags == before.value.flags) return true;
    if (RefCountSaturated(before.handle)) return false;
    const auto handle = reinterpret_cast<uintptr_t(__fastcall*)(const char*, uint32_t, float)>(functions_.acquire)(
        value.path.c_str(), value.flags, value.height * before.scale);
    if (!DecodeReferenced(image_, handle, desired)) return false;
    auto cancel = [&] { ReleaseFont(desired); return false; };
    if (desired.flags != value.flags || !SamePath(desired.path, value.path) || !Game::Writable(handle, 0x24) ||
        retired_ || pendingRestore_ || !Ready(false, now) || !SameFont(before, now)) return cancel();
    if (!owned_) {
        if (RefCountSaturated(now.handle) || CallThis<uintptr_t>(functions_.retain, now.handle) != now.handle) return cancel();
        held_ = Reference(now); original_ = now;
        if (retired_ || pendingRestore_ || !Ready(false, now) || !SameFont(before, now)) { ReleaseHeld(); return cancel(); }
    }
    return Publish(now, desired, value.height, false);
}
bool Owner::Restore() {
    if (!OnThread()) return false;
    if (busy_) { if (!retired_) pendingRestore_ = true; return false; }
    if (retired_) return false;
    busy_ = true; return Finish(RestoreImpl());
}
bool Owner::RestoreImpl() {
    if (!owned_) return ReleaseHeld();
    Target now; ReferencedFont orig;
    if (!Ready(true, now) || !DecodeReferenced(image_, held_.handle, orig) || !SameReference(held_, orig) ||
        orig.path != original_.value.path || orig.flags != original_.value.flags) { GiveUp(); return false; }
    return Publish(now, orig, original_.value.height, true);
}
bool Owner::Publish(const Target& before, const ReferencedFont& desired, float height, bool restoring) {
    static_assert(sizeof(uintptr_t) == 4, "The supported native font layout is Win32");
    auto abortWrite = [&] { if (!restoring) { ReleaseFont(desired); if (!owned_) ReleaseHeld(); } return false; };
    std::array<uint32_t, 8> fields{};
    if (!Game::Read(before.object, 0x8C, fields)) return abortWrite();
    fields[0] = static_cast<uint32_t>(desired.handle); std::memcpy(&fields[1], &height, 4); fields[5] = fields[6] = fields[7] = 0;
    if (!Game::Write(before.object, 0x8C, fields)) return abortWrite();
    written_ = before; written_.handle = desired.handle; written_.font = desired.font; written_.file = desired.file; written_.cache = 0;
    written_.value = { desired.path, height, desired.flags };
    const auto expected = written_;
    if (restoring) { held_ = {}; owned_ = false; } else owned_ = true;
    const bool cacheOk = ReleaseCache(before.cache);
    const bool result = ReleaseFont(Reference(before)) && cacheOk;
    auto keepGoing = [&] {
        Target now;
        if (!retired_ && (restoring || !pendingRestore_) && Ready(restoring, now) && SameFont(expected, now)) return true;
        if (!retired_ && !restoring) pendingRestore_ = true;
        return false;
    };
    if (!keepGoing()) return false;
    CallThis(functions_.invalidate, before.object);
    if (!keepGoing()) return false;
    if (const auto text = Game::Ptr(before.object, 0x9C); text && Game::U8(text, 0)) CallThis(functions_.refresh, before.object, uintptr_t{0});
    return keepGoing() && result;
}
}

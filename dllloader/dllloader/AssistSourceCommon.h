#pragma once
#include "AssistGameMemory.h"
#include "AssistSourceHooks.h"
#include "AssistCommandKeys.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace WfeSource {
namespace Abi {
using Unary = void(__thiscall*)(uintptr_t);
using Flags = void(__thiscall*)(uintptr_t, uint32_t);
using Delete = uintptr_t(__thiscall*)(uintptr_t, uint32_t);
using NodeLookup = uintptr_t(__fastcall*)(uint32_t, uint32_t);
using Replay = int(__cdecl*)();
using Allocate = uintptr_t(__stdcall*)(size_t, const char*, uint32_t, uint32_t);
using Free = void(__stdcall*)(uintptr_t, const char*, uint32_t, uint32_t);
using RealOut = void(__thiscall*)(uintptr_t, float*);
using Point = void(__thiscall*)(uintptr_t, uint32_t, uintptr_t, uint32_t, float, float, uint32_t);
using Absolute = void(__thiscall*)(uintptr_t, uint32_t, float, float, uint32_t);
using Ability = uintptr_t(__thiscall*)(uintptr_t, uint32_t, int, int, int, int);
} // namespace Abi
namespace Sig {
template <class T> inline uintptr_t ToAddr(T value) noexcept {
    if constexpr (std::is_integral_v<T>) return static_cast<uintptr_t>(value);
    else return reinterpret_cast<uintptr_t>(value);
}
struct CodeSig { DWORD rva; std::initializer_list<BYTE> bytes; };
struct CallSig { DWORD site, target; };
struct PtrSig { DWORD rva, target; };
struct AddrSig {
    uintptr_t ptr; DWORD rva;
    template <class T> AddrSig(T p, DWORD r) noexcept : ptr(ToAddr(p)), rva(r) {}
};
inline bool Exec(uintptr_t a, size_t n = 1) noexcept { return Memory::Range(a, n, Memory::Executable); }
inline bool Bytes(uintptr_t address, const BYTE* data, size_t size) noexcept {
    if (!data || !size || !Exec(address, size)) return false;
    __try { return std::memcmp(reinterpret_cast<const void*>(address), data, size) == 0; }
    __except (Memory::Exception(GetExceptionCode())) { return false; }
}
inline bool Code(const GameImage& image, DWORD rva, std::initializer_list<BYTE> expected) noexcept {
    return Bytes(image.Address(rva, expected.size()), expected.begin(), expected.size());
}
inline bool CheckCodes(const GameImage& image, std::initializer_list<CodeSig> list) noexcept {
    for (const auto& s : list) if (!Code(image, s.rva, s.bytes)) return false; return true;
}
inline bool CheckAllocFree(const GameImage& image) noexcept {
    return CheckCodes(image, { { 0x120628, {0xFF,0x25} }, { 0x1205CE, {0xFF,0x25} } });
}
inline bool CheckFrameLayout(const GameImage& image) noexcept {
    return CheckCodes(image, {
        { 0xBCB50, {0x55,0x8B,0xEC,0x56,0x8B,0xF1} }, { 0xBD8A0, {0x55,0x8B,0xEC,0x53,0x8B,0x5D,8} },
        { 0xBD830, {0x55,0x8B,0xEC,0x53,0x8B,0x5D,8} }, { 0xBD630, {0x55,0x8B,0xEC,0x83,0x7D,8,0} } });
}
inline bool Call(const GameImage& image, DWORD site, DWORD target, bool verifyCallee = false) noexcept {
    const auto address = image.Address(site, 5); int32_t disp = 0;
    if (!address || !Bytes(address, reinterpret_cast<const BYTE*>("\xE8"), 1)) return false;
    if (verifyCallee && !Exec(image.Address(target))) return false;
    return Memory::Read(address + 1, disp) && static_cast<int64_t>(site) + 5 + disp == target;
}
inline bool CheckCalls(const GameImage& image, std::initializer_list<CallSig> list, bool verifyCallee = false) noexcept {
    for (const auto& c : list) if (!Call(image, c.site, c.target, verifyCallee)) return false; return true;
}
inline bool PtrEq(const GameImage& image, DWORD rva, DWORD targetRva, size_t targetLen = 1) noexcept {
    return Memory::Value<uintptr_t>(image.Address(rva)) == image.Address(targetRva, targetLen);
}
inline bool CheckPtrs(const GameImage& image, std::initializer_list<PtrSig> list) noexcept {
    for (const auto& p : list) if (!PtrEq(image, p.rva, p.target)) return false; return true;
}
inline bool CheckAddrs(const GameImage& image, std::initializer_list<AddrSig> list) noexcept {
    for (const auto& a : list) if (a.ptr != image.Address(a.rva)) return false; return true;
}
inline bool CodePtr(const GameImage& image, DWORD rva, std::initializer_list<BYTE> opcodes, DWORD ptrRva) noexcept {
    return Code(image, rva, opcodes) && PtrEq(image, rva + static_cast<DWORD>(opcodes.size()), ptrRva);
}
inline bool VtablePair(const GameImage& image, DWORD vtable, DWORD offset, DWORD first, DWORD second) noexcept {
    return PtrEq(image, vtable + offset, first) && PtrEq(image, vtable + offset + 4, second);
}
inline bool VtableIn(const GameImage& image, uintptr_t vt, std::initializer_list<DWORD> rvas) noexcept {
    for (DWORD rva : rvas) if (vt == image.Address(rva)) return true; return false;
}
inline bool JumpsTo(uintptr_t from, uintptr_t to) noexcept {
    int32_t offset = 0;
    return Exec(from, 5) && Memory::FastValue<BYTE>(from) == 0xE9 &&
        Memory::FastRead(Memory::Add(from, 1), offset) && from + 5 + static_cast<intptr_t>(offset) == to;
}
template <class T1, class T2>
inline bool Detoured(const GameImage& image, DWORD rva, std::initializer_list<BYTE> expected, T1 trVal, T2 hkVal, size_t stolen = 0) noexcept {
    const auto tr = ToAddr(trVal), hk = ToAddr(hkVal);
    const size_t n = expected.size(), cut = stolen ? stolen : n;
    const auto raw = image.Address(rva, n);
    return raw && tr && tr != raw && cut >= 5 && cut <= n && JumpsTo(raw, hk) &&
        Bytes(tr, expected.begin(), cut) && JumpsTo(tr + cut, raw + cut) &&
        (cut == n || Bytes(raw + cut, expected.begin() + cut, n - cut));
}
template <class T1, class T2>
inline bool Entry(const GameImage& image, DWORD rva, std::initializer_list<BYTE> expected, bool owned, T1 tr, T2 hk, size_t stolen = 0) noexcept {
    return owned ? Detoured(image, rva, expected, tr, hk, stolen) : Code(image, rva, expected);
}
inline GameImage PlatformImage(HMODULE module) noexcept {
    const auto base = reinterpret_cast<uintptr_t>(module);
    IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS32 nt{};
    if (!base || !Memory::Read(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0x100000 ||
        !Memory::Read(Memory::Add(base, static_cast<size_t>(dos.e_lfanew)), nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return {};
    return { base, nt.OptionalHeader.SizeOfImage };
}
inline bool InModule(const GameImage& mod, uintptr_t addr, size_t len, DWORD access = Memory::Readable) noexcept {
    return mod.base && addr >= mod.base && addr - mod.base <= mod.size &&
        mod.Address(static_cast<DWORD>(addr - mod.base), len) != 0 && Memory::Range(addr, len, access);
}
template <class CheckWrapper>
inline bool VerifyPlatformDetour(const GameImage& image, HMODULE platformMod, DWORD rva, size_t entryLen,
    size_t stolen, const std::vector<BYTE>& prologue, size_t wrapperLen, size_t slotOffset, CheckWrapper&& checkWrapper) noexcept {
    const auto entry = image.Address(rva, entryLen); int32_t relative = 0;
    if (!entry || !Exec(entry, entryLen) || Memory::Value<BYTE>(entry) != 0xE9 || !Memory::Read(entry + 1, relative)) return false;
    for (size_t i = 5; i < stolen; ++i) if (Memory::Value<BYTE>(entry + i) != 0xCC) return false;
    const auto target = static_cast<uintptr_t>(static_cast<uint32_t>(entry + 5) + static_cast<uint32_t>(relative));
    const auto platform = PlatformImage(platformMod);
    if (!InModule(platform, target, wrapperLen, Memory::Executable) || !checkWrapper(target, platform)) return false;
    const auto slot = Memory::Value<uintptr_t>(target + slotOffset);
    if (!InModule(platform, slot, sizeof(uintptr_t))) return false;
    const auto trampoline = Memory::Value<uintptr_t>(slot);
    return Exec(trampoline, stolen + 5) && Memory::Matches(trampoline, prologue) && JumpsTo(trampoline + stolen, entry + stolen);
}
} // namespace Sig

namespace Game {
inline uintptr_t Ptr(uintptr_t base, size_t offset) noexcept { return Memory::FastValue<uintptr_t>(Memory::Add(base, offset)); }
inline uint32_t U32(uintptr_t base, size_t offset, uint32_t fb = 0) noexcept { return Memory::FastValue<uint32_t>(Memory::Add(base, offset), fb); }
inline uint16_t U16(uintptr_t base, size_t offset, uint16_t fb = 0) noexcept { return Memory::FastValue<uint16_t>(Memory::Add(base, offset), fb); }
inline uint8_t U8(uintptr_t base, size_t offset, uint8_t fb = 0) noexcept { return Memory::FastValue<uint8_t>(Memory::Add(base, offset), fb); }
inline float F32(uintptr_t base, size_t offset, float fb = 0) noexcept { return Memory::FastValue<float>(Memory::Add(base, offset), fb); }
template <class T = uintptr_t> inline T Global(const GameImage& image, DWORD rva, T fb = {}) noexcept { return Memory::FastValue<T>(image.Address(rva), fb); }
inline uintptr_t War3(const GameImage& image) noexcept { return Global(image, 0xBE4238); }
inline bool IsVt(const GameImage& image, uintptr_t object, DWORD rva) noexcept { return Ptr(object, 0) == image.Address(rva); }
template <class T> inline bool Read(uintptr_t base, size_t offset, T& out) noexcept { return Memory::FastRead(Memory::Add(base, offset), out); }
template <class T> inline bool Write(uintptr_t base, size_t offset, const T& val) noexcept { return Memory::FastWrite(Memory::Add(base, offset), val); }
template <class Fn> inline Fn Addr(const GameImage& image, DWORD rva) noexcept { return reinterpret_cast<Fn>(image.Address(rva)); }
template <class Fn> inline void Bind(Fn& out, const GameImage& image, DWORD rva) noexcept { out = Addr<Fn>(image, rva); }
struct ImageBinder {
    const GameImage& img;
    struct Ref {
        uintptr_t a;
        template <class Fn, std::enable_if_t<std::is_pointer_v<Fn>, int> = 0>
        operator Fn() const noexcept { return reinterpret_cast<Fn>(a); }
    };
    Ref operator[](DWORD rva) const noexcept { return { img.Address(rva) }; }
};
inline bool Writable(uintptr_t a, size_t n) noexcept { return Memory::Range(a, n, Memory::Writable); }
inline bool Executable(uintptr_t a, size_t n = 1) noexcept { return Sig::Exec(a, n); }
template <class T> inline T Load(const std::atomic<T>& a) noexcept { return a.load(std::memory_order_acquire); }
template <class T> inline void Store(std::atomic<T>& a, T v) noexcept { a.store(v, std::memory_order_release); }
inline float FloatBits(uint32_t bits) noexcept { float v = 0; std::memcpy(&v, &bits, sizeof(v)); return v; }
inline bool ReadReal(uintptr_t address, float& value) noexcept { return Memory::FastRead(address, value) && std::isfinite(value); }
inline bool ReadReal(uintptr_t base, size_t offset, float& value) noexcept { return ReadReal(Memory::Add(base, offset), value); }
inline bool IsOwnerThread(const std::atomic<DWORD>& owner) noexcept { return Load(owner) == GetCurrentThreadId(); }
template <class SigFn>
inline const char* InitGate(bool valid, bool installed, bool owned, bool checkLegacy,
    SigFn&& sigOk, const void* pinAddr, GameImage& outImage, const char* err) {
    if (!valid) return err;
    if (installed) return owned ? nullptr : err;
    if (checkLegacy && Hooks::HasLegacyWfe()) return err;
    outImage = LoadedGame();
    if (!outImage.base || !sigOk(outImage)) return err;
    if (pinAddr && !Hooks::PinModule(pinAddr)) return err;
    return nullptr;
}
inline bool ProbeByte(uintptr_t address, size_t offset) noexcept { uint8_t b = 0; return Read(address, offset, b); }
inline bool ProbeU32(uintptr_t address, size_t offset) noexcept { uint32_t v = 0; return Read(address, offset, v); }
inline bool ProbeSpan(uintptr_t address, size_t tailOffset) noexcept { uint8_t b = 0; return Memory::FastRead(address, b) && Read(address, tailOffset, b); }
inline bool ReadTag(uintptr_t obj, uint32_t& low, uint32_t& high) noexcept {
    return Read(obj, 0xC, low) && Read(obj, 0x10, high) && low != 0xFFFFFFFFu && high != 0xFFFFFFFFu;
}
inline bool UiBlocked(uintptr_t ui) noexcept {
    const auto dialog = Ptr(ui, 0x3FC), menu = Ptr(ui, 0x3D0);
    return !ui || (dialog && U32(dialog, 0x1DC)) || (menu && !U32(menu, 0x164)) || U32(ui, 0x258);
}
inline uint32_t ParseHex32(std::string_view text) noexcept {
    uint32_t value = 0;
    for (char c : text) {
        if (c == ' ' || c == '\t') continue;
        uint32_t d = (c >= '0' && c <= '9') ? uint32_t(c - '0') : (c >= 'a' && c <= 'f') ? uint32_t(c - 'a' + 10) : (c >= 'A' && c <= 'F') ? uint32_t(c - 'A' + 10) : 16u;
        if (d >= 16u) break;
        value = (value << 4) | d;
    }
    return value;
}
inline bool IsGameUiRoot(const GameImage& image, uintptr_t ui, size_t tailOffset = 0x42B) noexcept {
    const auto vt = Ptr(ui, 0);
    return ProbeByte(ui, tailOffset) && U32(ui, 0xB8) == 9 && (vt == image.Address(0x98C3EC) || vt == image.Address(0x95C768));
}
inline bool IsHeroUnit(uintptr_t unit) noexcept {
    const auto initial = U32(unit, 0x30) >> 24;
    return (initial >= 'A' && initial <= 'Z') || Ptr(unit, 0x1F0) != 0;
}
inline bool ValidTagNode(uintptr_t node) noexcept {
    std::array<uint32_t, 9> state{};
    return node && Memory::FastRead(node, state) && state[3] == 0x2B61676Cu && state[8] == 0;
}
template <class LookupFn> inline uintptr_t LookupNode(LookupFn fn, uintptr_t tag) {
    uint32_t pair[2]{};
    return fn && Memory::FastRead(tag, pair) && pair[0] != 0xFFFFFFFFu && pair[1] != 0xFFFFFFFFu ? fn(pair[0], pair[1]) : 0;
}
template <class LookupFn, class CheckFn>
inline uintptr_t LookupCheckedNode(LookupFn fn, uintptr_t tag, size_t tailOffset, CheckFn&& current) {
    uint32_t pair[2]{};
    if (!current() || !Memory::FastRead(tag, pair) || pair[0] == 0xFFFFFFFFu || pair[1] == 0xFFFFFFFFu) return 0;
    const auto node = fn(pair[0], pair[1]);
    return current() && U32(tag, 0, 0xFFFFFFFFu) == pair[0] && U32(tag, 4, 0xFFFFFFFFu) == pair[1] && ProbeSpan(node, tailOffset) ? node : 0;
}
inline bool SelectionMatches(const GameImage& image, uintptr_t world, uint16_t slot, uintptr_t player,
    uintptr_t selection, uintptr_t unit, uint32_t low, uint32_t high, uintptr_t node) noexcept {
    return U16(world, 0x28, 0xFFFF) == slot && slot < 16 && Ptr(world, 0x58 + slot * 4) == player &&
        Ptr(player, 0x34) == selection && ProbeByte(selection, 0x1DB) && Ptr(selection, 0x1D8) == unit &&
        U32(selection, 0x10) <= 12 && U32(selection, 0x1D4) <= 12 && (U32(selection, 0x10) || U32(selection, 0x1D4)) &&
        ProbeByte(unit, 0x28F) && Ptr(unit, 0) == image.Address(0xA4A704) &&
        U32(unit, 0xC, 0xFFFFFFFFu) == low && U32(unit, 0x10, 0xFFFFFFFFu) == high && (!node || ValidTagNode(node));
}
template <class Fn>
inline void WalkUiCommandButtons(uintptr_t ui, uint32_t maxCols, uint32_t maxRowCount, bool clampCols, bool strictGrid, Fn&& fn) {
    const auto grid = Ptr(ui, 0x3C8), list = Ptr(grid, 0x154);
    const auto rows = U32(grid, 0x124), cols = U32(grid, 0x128);
    const bool gridOk = strictGrid ? (rows && rows <= 8 && (rows == 1 || (cols && cols <= maxCols))) : (rows <= 8 && cols <= maxCols);
    if (gridOk) for (uint32_t y = 0; y < rows; ++y) {
        const auto row = Memory::Add(list, y * 0x10), items = Ptr(row, 8);
        const auto count = U32(row, 4);
        if (count > maxRowCount) { if (strictGrid) return; continue; }
        const auto limit = clampCols ? (cols < count ? cols : count) : count;
        for (uint32_t x = 0; x < limit; ++x) if (!fn(Ptr(items, x * 4))) return;
    }
    const auto inv = Ptr(Ptr(ui, 0x3C4), 0x148), items = Ptr(inv, 0x130);
    const auto count = U32(inv, 0x12C);
    if (count <= 32) for (uint32_t i = 0; i < count; ++i) if (!fn(Ptr(items, i * 8 + 4))) return;
}
inline uintptr_t PlayerAt(uintptr_t war3, int slot) noexcept {
    return slot >= 0 && slot < 16 ? Ptr(war3, 0x58 + static_cast<size_t>(slot) * 4) : 0;
}
inline uintptr_t LocalPlayer(uintptr_t war3, bool replay) noexcept {
    const auto slot = U16(war3, replay ? 0x2A : 0x28, 0xFFFF);
    return PlayerAt(war3, slot < 16 ? static_cast<int>(slot) : -1);
}
template <class LookupFn>
inline bool AllianceBit(uintptr_t local, uintptr_t owner, LookupFn nodeFn, bool& allied) {
    const auto ctx = Ptr(local, 0x38), node = ctx ? LookupNode(nodeFn, Memory::Add(ctx, 0x40)) : 0;
    const auto ownerId = U8(owner, 0x30, 0xFF);
    if (!node || ownerId >= 16) return false;
    allied = (U32(node, 0x78) & (1u << ownerId)) != 0; return true;
}
inline int ModelTier(const GameImage& image, uintptr_t vt) noexcept {
    return Sig::VtableIn(image, vt, { 0x9646F4, 0x9648D4 }) ? 1 : Sig::VtableIn(image, vt, { 0x9647BC, 0x96485C }) ? 2 : 0;
}
template <class MiscFn, class CheckFn>
inline bool ClampUnitSight(uintptr_t unit, uintptr_t player, float& radius, MiscFn misc, CheckFn&& current, bool strict) {
    if ((U8(player, 0x20) & 2) && (U32(unit, 0x20) & 0x400)) {
        float range = 0;
        if (ReadReal(Ptr(unit, 0x1E8), 0x244, range)) radius = (std::min)(radius, range != 0 ? range + 50.f : 250.f);
        else if (strict) return false;
    }
    if (U32(unit, 0x5C) & 0x20) {
        if (!misc) return !strict;
        float dying = 0; misc(&dying, "Misc", "DyingRevealRadius", 0);
        if (!current()) return false;
        if (std::isfinite(dying) && dying >= 0) radius = (std::min)(radius, dying);
        else if (strict) return false;
    }
    return true;
}
inline bool ExcludedAbility(uint32_t id) noexcept {
    return id == 0x41736569 || id == 0x41486572 || id == 0x416D6169 || id == 0x41706974 || id == 0x4173656C || id == 0x41736964 || id == 0x41737564;
}
struct UnitStamp {
    uintptr_t address = 0, node = 0;
    std::array<uint32_t, 5> fields{};
    bool Capture(uintptr_t unit) noexcept { address = unit; return unit && Memory::FastRead(unit, fields); }
    bool SameFields() const noexcept {
        std::array<uint32_t, 5> now{};
        return address && Memory::FastRead(address, now) && now[0] == fields[0] && now[3] == fields[3] && now[4] == fields[4];
    }
    bool Current() const noexcept { return SameFields() && (!node || ValidTagNode(node)); }
};
inline bool ExecutableDir(std::wstring& out) {
    wchar_t path[32768]{};
    const auto count = GetModuleFileNameW(nullptr, path, _countof(path));
    if (!count || count >= _countof(path)) return false;
    out.assign(path, count);
    const auto sep = out.find_last_of(L"\\/");
    if (sep == std::wstring::npos) return false;
    const bool keepRoot = (sep == 2 && out[1] == L':') ||
        (sep == 6 && (out.rfind(L"\\\\?\\", 0) == 0 || out.rfind(L"\\\\.\\", 0) == 0) && out[5] == L':');
    out.resize(keepRoot ? sep + 1 : sep); return true;
}
struct FnvHasher {
    uint64_t hash = 1469598103934665603ull;
    void Mix(uint64_t value) noexcept { hash = (hash ^ value) * 1099511628211ull; }
    template <class... Ts> void MixAll(Ts... values) noexcept { (Mix(static_cast<uint64_t>(values)), ...); }
};
} // namespace Game

namespace Input {
inline bool IsFocusLoss(UINT message, WPARAM wParam) noexcept {
    return message == WM_KILLFOCUS || message == WM_CANCELMODE ||
        (message == WM_ACTIVATEAPP && !wParam) || (message == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE);
}
inline unsigned ModifierBit(unsigned code) noexcept { return code == VK_CONTROL ? 1u : code == VK_MENU ? 2u : code == VK_SHIFT ? 4u : 0u; }
template <class KeyFn> inline unsigned Modifiers(KeyFn keyFn) {
    return ((keyFn(VK_CONTROL) & 0x8000) ? 1u : 0u) | ((keyFn(VK_MENU) & 0x8000) ? 2u : 0u) | ((keyFn(VK_SHIFT) & 0x8000) ? 4u : 0u);
}
template <class KeyFn> inline bool WinKeyDown(KeyFn keyFn) { return ((keyFn(VK_LWIN) & 0x8000) != 0) || ((keyFn(VK_RWIN) & 0x8000) != 0); }
struct Event { unsigned code = 0; bool keyboard = false, down = false, up = false, wheel = false, repeat = false; };
inline bool DecodeMessage(UINT msg, WPARAM key, LPARAM flags, Event& in) noexcept {
    in = {};
    switch (msg) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP:
        if (key >= 256) return false;
        in.code = unsigned(key); in.keyboard = true; in.up = msg == WM_KEYUP || msg == WM_SYSKEYUP; break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP: in.code = VK_LBUTTON; in.up = msg == WM_LBUTTONUP; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_RBUTTONUP: in.code = VK_RBUTTON; in.up = msg == WM_RBUTTONUP; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP: in.code = VK_MBUTTON; in.up = msg == WM_MBUTTONUP; break;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP:
        if (HIWORD(key) != XBUTTON1 && HIWORD(key) != XBUTTON2) return false;
        in.code = HIWORD(key) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2; in.up = msg == WM_XBUTTONUP; break;
    case WM_MOUSEWHEEL: {
        const auto delta = static_cast<SHORT>(HIWORD(key)); if (!delta) return false;
        in.code = delta > 0 ? WfeCommandKeys::WheelDown : WfeCommandKeys::WheelUp; in.wheel = true; break;
    }
    default: return false;
    }
    in.down = !in.up; in.repeat = in.keyboard && (flags & (LPARAM{1} << 30)) != 0; return true;
}
struct CachedKey {
    std::string raw; WfeCommandKeys::Key key{}; bool valid = false;
    WfeCommandKeys::Key Parse(const std::string& text) {
        if (!valid || raw != text) { raw = text; key = WfeCommandKeys::Parse(text); valid = true; }
        return key;
    }
};
template <class CursorFn, class ClientFn, class RectFn>
inline bool ClientCursorPos(HWND window, CursorFn cursor, ClientFn client, RectFn rectFn, LPARAM& position) {
    POINT pt{}; RECT rc{};
    if (!window || !cursor(&pt) || !client(window, &pt) || !rectFn(window, &rc) ||
        pt.x < rc.left || pt.x >= rc.right || pt.y < rc.top || pt.y >= rc.bottom ||
        pt.x < SHRT_MIN || pt.x > SHRT_MAX || pt.y < SHRT_MIN || pt.y > SHRT_MAX) return false;
    position = MAKELPARAM(static_cast<SHORT>(pt.x), static_cast<SHORT>(pt.y)); return true;
}
template <class WinFn, class OwnerCheck>
inline bool CheckPressOwner(HWND window, WinFn& hostWin, uint64_t& hostEpoch, OwnerCheck&& ownerOk) {
    const auto epoch = hostEpoch; const auto readWin = hostWin;
    return readWin && readWin() == window && hostEpoch == epoch && hostWin == readWin && ownerOk();
}
template <class TimerFn, class KillFn, class OnReset>
inline void EnsureRepeatTimer(HWND window, bool active, bool needed, UINT period, TIMERPROC proc,
    TimerFn timerFn, KillFn killFn, UINT_PTR& timer, HWND& timerWindow, OnReset&& onReset) {
    if (timerWindow && timerWindow != window) { killFn(nullptr, timer); timer = 0; timerWindow = nullptr; onReset(); }
    if (active && needed && !timer && window) { if (const auto id = timerFn(nullptr, 0, period, proc)) { timer = id; timerWindow = window; } }
}
} // namespace Input

namespace ReloadOps {
struct TimerBase {
    UINT_PTR timer = 0, retired = 0, expectedTimer = 0;
    HWND window = nullptr; uintptr_t ui = 0, image = 0;
    DWORD imageSize = 0, thread = 0; uint64_t epoch = 0;
    bool active = false, reuse = false;
    HWND (*windowCall)() = nullptr; uintptr_t (*uiCall)() = nullptr;
    decltype(&SetTimer) create = nullptr; decltype(&KillTimer) kill = nullptr;
    void Capture(DWORD th, uint64_t ep, bool act, UINT_PTR liveTimer, const GameImage& img,
        HWND (*w)(), uintptr_t (*u)(), decltype(&SetTimer) c, decltype(&KillTimer) k) noexcept {
        thread = th; epoch = ep; active = act; expectedTimer = liveTimer; image = img.base; imageSize = img.size;
        windowCall = w; uiCall = u; create = c; kill = k;
    }
    bool SameBase(uint64_t ep, bool act, UINT_PTR liveTimer, const GameImage& img,
        HWND (*w)(), uintptr_t (*u)(), decltype(&SetTimer) c, decltype(&KillTimer) k) const noexcept {
        return ep == epoch && act == active && liveTimer == expectedTimer && img.base == image && img.size == imageSize &&
            w == windowCall && u == uiCall && c == create && k == kill;
    }
    void ClearTimers() noexcept {
        const auto p = timer, r = retired; const auto k = kill; timer = retired = expectedTimer = 0;
        if (k) { if (p) k(nullptr, p); if (r) k(nullptr, r); }
    }
    template <class MatchFn>
    const char* StageTimer(bool needed, HWND liveWin, bool canReuse, UINT period, TIMERPROC proc, MatchFn&& matches) {
        if (!active || !needed) return nullptr;
        if (!window) return "Reload requires a live game window";
        reuse = expectedTimer && liveWin == window && canReuse;
        if (reuse) return nullptr;
        const auto id = create(nullptr, 0, period, proc);
        if (id && id == expectedTimer) return "Reload timer aliases the live timer";
        timer = id; if (!timer) return "Reload could not prepare its timer";
        return matches() ? nullptr : "Reload lifecycle changed while preparing timer";
    }
    void SwapTimer(UINT_PTR& liveTimer, HWND& liveWin) noexcept {
        if (!reuse) { retired = liveTimer; liveTimer = timer; timer = 0; liveWin = liveTimer ? window : nullptr; }
    }
};
template <class StableFn, class ThreadFn, class ValidateFn, class SettingsT>
inline bool VerifyTwice(StableFn&& stable, ThreadFn threadId, DWORD thread, ValidateFn validate, const GameImage& image, const SettingsT& settings) {
    return threadId && validate && stable() && threadId() == thread && stable() && !validate(image, settings) && stable() &&
        threadId() == thread && stable() && !validate(image, settings) && stable();
}
} // namespace ReloadOps
} // namespace WfeSource

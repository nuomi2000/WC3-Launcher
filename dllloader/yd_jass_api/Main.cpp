#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <string.h>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <deque>
#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>

#include "DisabledBorder.h"
#include "EventDamageHookLogic.h"
#include "JassApiFixLogic.h"
#include "../common/PeUtils.h"
#include "../common/YdbaseClient.h"
#include "../ydbase/ydbase_capi.h"

using namespace base;
using namespace base::warcraft3;
namespace jfix = yd_jass_api_fix;
namespace jdmg = yd_jass_api_damage;
using MutexLock = std::lock_guard<std::mutex>;

// ============================================================================
// Low-Level Memory, Call & Storm Helpers
// ============================================================================
template <typename T> static T& MemAt(uintptr_t a) noexcept { return *reinterpret_cast<T*>(a); }
template <typename R, typename... A> static R CallThis(uintptr_t fn, uintptr_t t, A... a) {
    return reinterpret_cast<R(__thiscall*)(uintptr_t, A...)>(fn)(t, a...);
}
template <typename R, typename... A> static R CallFast(uintptr_t fn, A... a) {
    return reinterpret_cast<R(__fastcall*)(A...)>(fn)(a...);
}
template <typename R, typename... A> static R CallStd(uintptr_t fn, A... a) {
    return reinterpret_cast<R(__stdcall*)(A...)>(fn)(a...);
}
template <typename R, typename... A> static R CallCdecl(uintptr_t fn, A... a) {
    return reinterpret_cast<R(__cdecl*)(A...)>(fn)(a...);
}
template <typename T> static T LoadAcq(const std::atomic<T>& a) noexcept { return a.load(std::memory_order_acquire); }
template <typename T> static void StoreRel(std::atomic<T>& a, T v) noexcept { a.store(v, std::memory_order_release); }
template <typename Fn> static uintptr_t FnAddr(Fn fn) noexcept { return reinterpret_cast<uintptr_t>(fn); }
static const uint8_t* AsU8(const std::string& s) noexcept { return reinterpret_cast<const uint8_t*>(s.data()); }
static uint8_t* AsU8(std::string& s) noexcept { return reinterpret_cast<uint8_t*>(&s[0]); }

struct AtomicOnce {
    std::atomic<uintptr_t> val{ 0 };
    std::atomic<bool> done{ false };
    template <typename InitFn> uintptr_t get(InitFn&& init) {
        if (LoadAcq(done)) return LoadAcq(val);
        if (const uintptr_t found = init()) StoreRel(val, found);
        StoreRel(done, true);
        return LoadAcq(val);
    }
};

static uintptr_t ResolveStormOrdinalCached(std::atomic<uintptr_t>& slot, const char* ordRes) noexcept {
    uintptr_t fn = LoadAcq(slot);
    if (!fn) {
        if (HMODULE hStorm = GetModuleHandleW(L"Storm.dll")) {
            fn = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, ordRes));
            if (fn) StoreRel(slot, fn);
        }
    }
    return fn;
}

static void* StormMemAlloc(uint32_t sz) {
    static std::atomic<uintptr_t> s_alloc{ 0 };
    const uintptr_t fn = ResolveStormOrdinalCached(s_alloc, MAKEINTRESOURCEA(401));
    return fn ? CallStd<void*>(fn, sz, "", 0u, 0u) : nullptr;
}

static void StormMemFree(void* ptr) {
    static std::atomic<uintptr_t> s_free{ 0 };
    const uintptr_t fn = ResolveStormOrdinalCached(s_free, MAKEINTRESOURCEA(403));
    if (fn && ptr) CallStd<BOOL>(fn, ptr, "", 0, 0u);
}

static std::mutex g_japi_storm_mutex;
static std::unordered_set<void*> g_japi_storm_ptrs, g_japi_unmanaged_storm_ptrs, g_japi_retired_storm_ptrs;

static void FlushTrackedStormMemory(bool free_unmanaged_too) noexcept {
    std::unordered_set<void*> retired, unmanaged;
    {
        MutexLock lock(g_japi_storm_mutex);
        retired.swap(g_japi_retired_storm_ptrs);
        if (free_unmanaged_too) unmanaged.swap(g_japi_unmanaged_storm_ptrs);
        else g_japi_retired_storm_ptrs = std::move(g_japi_unmanaged_storm_ptrs);
        g_japi_unmanaged_storm_ptrs.clear();
        g_japi_storm_ptrs.clear();
    }
    for (void* p : retired) StormMemFree(p);
    for (void* p : unmanaged) StormMemFree(p);
}

static char* DupStormString(const char* src, size_t len) noexcept {
    if (len > 0x1FFFFFFFu) return nullptr;
    char* copy = static_cast<char*>(StormMemAlloc(static_cast<uint32_t>(len + 1u)));
    if (copy) memcpy(copy, src, len + 1u);
    return copy;
}

static const char* TryReadJassStr(uint32_t h) { return jass::from_trigstring(jass::from_string(h)); }
static const char* ReadJassTrigStr(uint32_t h) { const char* s = TryReadJassStr(h); return s ? s : ""; }

template <typename CommitFn>
static bool TrackAndCommitStormPtrs(
    void* primary, bool track_unmanaged, const std::vector<char*>* strings,
    bool freed_by_engine, CommitFn&& commit) {
    auto updateSets = [&](void* p, bool unm, bool add) {
        if (add) {
            g_japi_storm_ptrs.insert(p);
            if (unm) g_japi_unmanaged_storm_ptrs.insert(p);
        } else {
            g_japi_storm_ptrs.erase(p);
            g_japi_unmanaged_storm_ptrs.erase(p);
        }
    };
    void* old_to_free = nullptr;
    try {
        MutexLock lock(g_japi_storm_mutex);
        updateSets(primary, track_unmanaged, true);
        if (strings) for (char* p : *strings) updateSets(p, !freed_by_engine, true);
        if (void* old = commit()) {
            if (g_japi_storm_ptrs.count(old)) { updateSets(old, true, false); old_to_free = old; }
        }
    } catch (...) {
        {
            MutexLock lock(g_japi_storm_mutex);
            updateSets(primary, true, false);
            if (strings) for (char* p : *strings) updateSets(p, true, false);
        }
        if (strings) for (char* p : *strings) StormMemFree(p);
        StormMemFree(primary);
        return false;
    }
    if (old_to_free) StormMemFree(old_to_free);
    return true;
}

template <typename T>
struct War3Array { uint32_t cap; uint32_t count; T* data; };

template <typename T>
static T* AllocGrownWar3Array(
    const War3Array<T>& a, uint32_t level, bool reuse_cap,
    uint32_t& out_cap, uint32_t& out_copy) {
    const bool valid = (a.data != nullptr && reinterpret_cast<uintptr_t>(a.data) >= 0x10000u);
    out_cap = (reuse_cap && a.cap > level && a.cap <= 1000u) ? a.cap : level;
    out_copy = (valid && a.count > 0) ? (std::min)(a.count, level) : 0u;
    T* arr = static_cast<T*>(StormMemAlloc(out_cap * sizeof(T)));
    if (!arr) return nullptr;
    memset(arr, 0, out_cap * sizeof(T));
    if (out_copy > 0) memcpy(arr, a.data, out_copy * sizeof(T));
    return arr;
}

template <typename T>
static bool CommitTrackedStormArray(
    War3Array<T>& a, T* new_arr, uint32_t new_count, uint32_t new_cap,
    const std::vector<char*>* new_strings, bool freed_by_engine) {
    return TrackAndCommitStormPtrs(new_arr, false, new_strings, freed_by_engine, [&]() -> void* {
        void* old = a.data;
        a = { new_cap, new_count, new_arr };
        return old;
    });
}

static bool ReplaceStormStringSlot(char** slot, const char* str, bool freed_by_engine = false) {
    if (!slot) return false;
    const char* src = str ? str : "";
    char* copy = DupStormString(src, strlen(src));
    if (!copy) return false;
    return TrackAndCommitStormPtrs(copy, !freed_by_engine, nullptr, freed_by_engine, [&]() -> void* {
        void* old = *slot;
        *slot = copy;
        return old;
    });
}

template <typename T> static bool SafeWritePod(uintptr_t addr, T val) noexcept {
    if (addr < 0x10000u) return false;
    __try { MemAt<T>(addr) = val; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static uint32_t ReadSafeJassStringSlot(uintptr_t slot_addr) {
    const char* s = nullptr;
    const bool ok = slot_addr && jfix::SafeReadValidCStringSlot(slot_addr, s);
    return (uint32_t)jass::create_string(ok ? s : "");
}

static bool IsExecutableInGameDll(uintptr_t fn_addr) noexcept {
    if (fn_addr < 0x10000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    constexpr DWORD kExecMask =
        PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if (!VirtualQuery(reinterpret_cast<const void*>(fn_addr), &mbi, sizeof(mbi)) ||
        mbi.State != MEM_COMMIT || (mbi.Protect & kExecMask) == 0) {
        return false;
    }
    HMODULE hGame = GetModuleHandleW(L"Game.dll");
    return !hGame || reinterpret_cast<uintptr_t>(mbi.AllocationBase) == reinterpret_cast<uintptr_t>(hGame);
}

static std::atomic<uintptr_t> g_cached_text_beg{ 0u }, g_cached_text_end{ 0u };
static std::atomic<uintptr_t> g_cached_rdata_beg{ 0u }, g_cached_rdata_end{ 0u };

static inline void EnsureCachedGameRanges() noexcept {
    if (LoadAcq(g_cached_text_end) != 0u && LoadAcq(g_cached_rdata_end) != 0u) return;
    war3_searcher& s = get_war3_searcher();
    if (s.m_text_beg != 0u && s.m_text_end > s.m_text_beg) {
        StoreRel(g_cached_text_beg, s.m_text_beg);
        StoreRel(g_cached_text_end, s.m_text_end);
    }
    if (s.m_rdata_beg != 0u && s.m_rdata_end > s.m_rdata_beg) {
        StoreRel(g_cached_rdata_beg, s.m_rdata_beg);
        StoreRel(g_cached_rdata_end, s.m_rdata_end);
    }
}

static inline uint32_t FastToReal(float v) noexcept {
    uint32_t bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

static inline float FastFromReal(uint32_t bits) noexcept {
    float v = 0.0f;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

static bool IsValidGameCodePtr(uintptr_t fn_addr) noexcept {
    if (fn_addr < 0x10000u) return false;
    EnsureCachedGameRanges();
    const uintptr_t tb = LoadAcq(g_cached_text_beg);
    const uintptr_t te = LoadAcq(g_cached_text_end);
    if (tb != 0u && te > tb) {
        return fn_addr >= tb && fn_addr < te;
    }
    return IsExecutableInGameDll(fn_addr);
}

static uintptr_t ResolveSafeVtableFn(uintptr_t obj, uintptr_t vtbl_off) noexcept {
    if (obj < 0x10000u) return 0u;
    uintptr_t fn = 0u;
    __try {
        const uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(obj);
        if (vtbl < 0x10000u) return 0u;
        fn = *reinterpret_cast<const uintptr_t*>(vtbl + vtbl_off);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
    return IsValidGameCodePtr(fn) ? fn : 0u;
}

static jfix::PositiveVtableCache<4u> g_rtti_poscl_cache;
static jfix::PositiveVtableCache<16u> g_rtti_ability_spell_cache;
static jfix::PositiveVtableCache<16u> g_rtti_ability_morph_cache;
static jfix::PositiveVtableCache<4u> g_rtti_effect_image_cache;
static jfix::PositiveVtableCache<4u> g_rtti_effect_image_pos_cache;

template <size_t N>
static bool IsObjectDerivedFromCached(
    uintptr_t obj, const char* name, jfix::PositiveVtableCache<N>& cache) noexcept {
    if (obj < 0x10000u || !name || !*name) return false;
    EnsureCachedGameRanges();
    return jfix::HasMsvcRttiBaseClassCached(obj, name, LoadAcq(g_cached_rdata_beg), LoadAcq(g_cached_rdata_end), cache);
}

static uintptr_t AdvanceNthCall(uintptr_t p, int n) noexcept {
    for (int i = 0; i < n && p; ++i) if ((p = next_opcode(p, 0xE8, 5)) != 0) p += 5;
    return p;
}
static uintptr_t FollowNthCall(uintptr_t p, int n) noexcept {
    const uintptr_t q = AdvanceNthCall(p, n);
    return q ? convert_function(q - 5) : 0;
}

// ============================================================================
// 1. UnitState & UnitUIDef
// ============================================================================
static uintptr_t RealGetUnitState = 0, RealSetUnitState = 0;

static uintptr_t GetUnitUIDef(uint32_t unit_id) {
    static AtomicOnce s_fn;
    const uintptr_t fn = s_fn.get([]() -> uintptr_t {
        uintptr_t ptr = get_war3_searcher().search_string("RegisterModel");
        if (ptr) ptr = next_opcode(ptr + 4, 0xE8, 5);
        return ptr ? convert_function(ptr) : 0;
    });
    return fn ? CallFast<uintptr_t>(fn, unit_id) : 0;
}

static uintptr_t GetUnitWeaponObject(uint32_t h) {
    static std::atomic<uintptr_t> s_weapon_off{ 0u };
    uintptr_t off = LoadAcq(s_weapon_off);
    if (off == 0u) {
        off = (get_war3_searcher().get_version() > 0x18EAu) ? 0x1E8u : 0x1E4u;
        StoreRel(s_weapon_off, off);
    }
    const uintptr_t u = handle_to_object(h);
    return u ? MemAt<uintptr_t>(u + off) : 0;
}

struct UnitStateFieldDesc { uint8_t state, flags; uint16_t offset; };
static constexpr uint8_t kUsfWeapon = 1u, kUsfInt = 2u, kUsfValid = 4u;
static constexpr uint8_t kUsfWInt = kUsfWeapon | kUsfInt;

struct UnitStateLutEntry { uint16_t offset; uint8_t flags; };
struct UnitStateLutTable {
    UnitStateLutEntry entries[0x62]{};
    constexpr UnitStateLutTable() noexcept {
        constexpr UnitStateFieldDesc kDescs[] = {
            { 0x10, kUsfWInt, 0x088 }, { 0x11, kUsfWInt, 0x094 }, { 0x12, kUsfWInt, 0x0A0 }, { 0x13, kUsfWInt, 0x0AC },
            { 0x16, kUsfWeapon, 0x258 }, { 0x20, 0u, 0x0E0 }, { 0x21, kUsfWeapon, 0x0BC }, { 0x22, kUsfWInt, 0x0E8 },
            { 0x23, kUsfWInt, 0x0F4 }, { 0x24, kUsfWInt, 0x100 }, { 0x25, kUsfWeapon, 0x158 }, { 0x26, kUsfWeapon, 0x16C },
            { 0x27, kUsfWeapon, 0x26C }, { 0x28, kUsfWeapon, 0x190 }, { 0x29, kUsfWInt, 0x218 }, { 0x30, kUsfWInt, 0x08C },
            { 0x31, kUsfWInt, 0x098 }, { 0x32, kUsfWInt, 0x0A4 }, { 0x33, kUsfWInt, 0x0B0 }, { 0x34, kUsfWeapon, 0x0CC },
            { 0x35, kUsfWInt, 0x0EC }, { 0x36, kUsfWInt, 0x0F8 }, { 0x37, kUsfWInt, 0x104 }, { 0x38, kUsfWeapon, 0x160 },
            { 0x39, kUsfWeapon, 0x17C }, { 0x40, kUsfWeapon, 0x260 }, { 0x41, kUsfWeapon, 0x274 }, { 0x44, kUsfWeapon, 0x1A0 },
            { 0x45, kUsfWInt, 0x21C }, { 0x46, kUsfWeapon, 0x120 }, { 0x47, kUsfWeapon, 0x144 }, { 0x50, kUsfInt, 0x0E4 },
            { 0x51, kUsfWeapon, 0x1B0 }, { 0x52, kUsfWeapon, 0x244 }, { 0x53, 0u, 0x0B0 }, { 0x54, 0u, 0x0D4 },
            { 0x55, kUsfWeapon, 0x24C }, { 0x56, kUsfWeapon, 0x110 }, { 0x57, kUsfWeapon, 0x134 }, { 0x58, kUsfWInt, 0x0DC },
            { 0x59, kUsfWInt, 0x0E0 }, { 0x60, kUsfInt, 0x248 }, { 0x61, kUsfInt, 0x24C },
        };
        for (const auto& d : kDescs) {
            entries[d.state] = { d.offset, static_cast<uint8_t>(d.flags | kUsfValid) };
        }
    }
};
static constexpr UnitStateLutTable kUnitStateLut{};

static inline bool ResolveUnitStateSlot(uint32_t u, uint32_t st, uintptr_t& out_addr, bool& out_is_int) {
    if (st < 0x10u || st > 0x61u) return false;
    const UnitStateLutEntry& e = kUnitStateLut.entries[st];
    if ((e.flags & kUsfValid) == 0u) return false;
    const uintptr_t obj = (e.flags & kUsfWeapon) ? GetUnitWeaponObject(u) : handle_to_object(u);
    out_addr = obj ? (obj + e.offset) : 0;
    out_is_int = (e.flags & kUsfInt) != 0;
    return true;
}

static uint32_t CalcWeaponDamage(uint32_t unit_handle, bool w2, bool is_max) {
    const uintptr_t w = GetUnitWeaponObject(unit_handle);
    if (!w) return 0;
    const size_t d = w2 ? 4u : 0u;
    const int32_t dice = MemAt<int32_t>(w + 0x88u + d);
    const int32_t sides = MemAt<int32_t>(w + 0x94u + d);
    const int32_t bonus = MemAt<int32_t>(w + 0xA0u + d);
    const int32_t base = MemAt<int32_t>(w + 0xACu + d);
    return FastToReal(static_cast<float>((is_max ? sides * dice : dice) + base + bonus));
}

static uint32_t __cdecl FakeGetUnitState(uint32_t u, uint32_t st) {
    // Fast-path hottest native unit states (LIFE=0, MAX_LIFE=1, MANA=2, MAX_MANA=3) directly to Game.dll
    if (st < 0x10u) return RealGetUnitState ? CallCdecl<uint32_t>(RealGetUnitState, u, st) : 0;
    uintptr_t addr = 0;
    bool is_int = false;
    if (ResolveUnitStateSlot(u, st, addr, is_int)) {
        if (!addr) return 0;
        return is_int ? FastToReal(static_cast<float>(MemAt<int32_t>(addr))) : MemAt<uint32_t>(addr);
    }
    if (st == 0x14u || st == 0x15u) return CalcWeaponDamage(u, false, st == 0x15u);
    if (st == 0x42u || st == 0x43u) return CalcWeaponDamage(u, true, st == 0x43u);
    return RealGetUnitState ? CallCdecl<uint32_t>(RealGetUnitState, u, st) : 0;
}

static void __cdecl FakeSetUnitState(uint32_t u, uint32_t st, uint32_t* val_ptr) {
    if (st == 0x00u || st == 0x02u) {
        if (RealSetUnitState) CallCdecl<void>(RealSetUnitState, u, st, val_ptr);
        return;
    }
    uintptr_t addr = 0;
    bool is_int = false;
    if (ResolveUnitStateSlot(u, st, addr, is_int)) {
        if (addr && val_ptr) {
            if (is_int) MemAt<int32_t>(addr) = static_cast<int32_t>(FastFromReal(*val_ptr));
            else MemAt<uint32_t>(addr) = *val_ptr;
        }
        return;
    }
    if (st == 0x01u || st == 0x03u) {
        if (const uintptr_t uo = val_ptr ? handle_to_object(u) : 0) {
            const size_t off = (st == 1u) ? 0xA0u : 0xC0u;
            if (const uintptr_t obj = find_objectid_64(MemAt<objectid_64>(uo + off))) {
                MemAt<uint32_t>(obj + 0x84u) = *val_ptr;
            }
        }
        return;
    }
    if (st == 0x14u || st == 0x15u || st == 0x42u || st == 0x43u) return;
    if (RealSetUnitState) CallCdecl<void>(RealSetUnitState, u, st, val_ptr);
}

static uintptr_t GetUnitUIDefSlotAddr(uint32_t unit_id, uint32_t index) {
    const uintptr_t def = (index < jfix::kUnitUIDefMaxIndex) ? GetUnitUIDef(unit_id) : 0;
    return def ? (def + static_cast<size_t>(index) * 4u) : 0;
}

static uint32_t __cdecl EXGetUnitString(uint32_t id, uint32_t idx) { return ReadSafeJassStringSlot(GetUnitUIDefSlotAddr(id, idx)); }

static uint32_t __cdecl EXSetUnitString(uint32_t unit_id, uint32_t index, uint32_t str) {
    const uintptr_t slot = GetUnitUIDefSlotAddr(unit_id, index);
    uint32_t rawPtr = 0;
    if (!slot || !jfix::SafeReadU32(slot, rawPtr)) return 0;
    const bool valid = (rawPtr == 0u) ? jfix::IsKnownUnitUIDefStringSlot(index)
                                      : jfix::SafeProbeReadableByte(static_cast<uintptr_t>(rawPtr));
    if (!valid) return 0;
    const bool freed = (index == 13u || index == 14u || index == 18u || index == 19u || index == 20u);
    return ReplaceStormStringSlot(reinterpret_cast<char**>(slot), ReadJassTrigStr(str), freed) ? 1 : 0;
}

template <typename T>
static uint32_t __cdecl EXGetUnitPod(uint32_t unit_id, uint32_t index) {
    const uintptr_t slot = GetUnitUIDefSlotAddr(unit_id, index);
    T v{};
    if (!slot || !jfix::SafeReadPod<T>(slot, v)) return 0;
    if constexpr (std::is_same_v<T, float>) return jass::to_real(v);
    else return v;
}

template <typename Arg>
static uint32_t __cdecl EXSetUnitPod(uint32_t unit_id, uint32_t index, Arg val) {
    if constexpr (std::is_pointer_v<Arg>) {
        const uintptr_t slot = val ? GetUnitUIDefSlotAddr(unit_id, index) : 0;
        return (slot && SafeWritePod<float>(slot, jass::from_real(*val))) ? 1 : 0;
    } else {
        const uintptr_t slot = GetUnitUIDefSlotAddr(unit_id, index);
        return (slot && SafeWritePod<uint32_t>(slot, val)) ? 1 : 0;
    }
}

static uintptr_t ResolveUnitArrayStringSlot(uint32_t unit_id, uint32_t index, int32_t sub_idx) {
    const uintptr_t def = (index < jfix::kUnitUIDefArrayMaxIndex) ? GetUnitUIDef(unit_id) : 0;
    uint32_t rawCount = 0, rawArr = 0;
    const uintptr_t base = def + static_cast<size_t>(index) * 4u;
    if (!def || !jfix::SafeReadU32(base, rawCount) || !jfix::SafeReadU32(base + 4u, rawArr)) return 0;
    const int32_t count = static_cast<int32_t>(rawCount);
    if (count <= 0 || count > 1024 || rawArr < 0x10000u) return 0;
    const int32_t real_idx = static_cast<int32_t>(((static_cast<int64_t>(sub_idx) % count) + count) % count);
    return static_cast<uintptr_t>(rawArr) + static_cast<size_t>(real_idx) * sizeof(char*);
}

static uint32_t __cdecl EXGetUnitArrayString(uint32_t id, uint32_t idx, int32_t sub) { return ReadSafeJassStringSlot(ResolveUnitArrayStringSlot(id, idx, sub)); }

static uint32_t __cdecl EXSetUnitArrayString(uint32_t id, uint32_t idx, int32_t sub, uint32_t str) {
    const uintptr_t elem = ResolveUnitArrayStringSlot(id, idx, sub);
    const char* existing = nullptr;
    if (!elem || !jfix::SafeReadValidCStringSlot(elem, existing)) return 0;
    return ReplaceStormStringSlot(reinterpret_cast<char**>(elem), ReadJassTrigStr(str), idx == 0x9Au) ? 1 : 0;
}

static void __cdecl EXPauseUnit(uint32_t unit_handle, uint32_t flag) {
    static uintptr_t s_fn1 = 0, s_fn2 = 0;
    static bool s_init = false;
    if (!s_init) {
        if (uintptr_t ptr = get_war3_searcher().search_string("PauseUnit")) {
            if (uintptr_t p = AdvanceNthCall(MemAt<uintptr_t>(ptr + 5), 3)) {
                s_fn1 = FollowNthCall(convert_function(p - 5), 2);
                if (uintptr_t c4 = next_opcode(p, 0xE8, 5)) s_fn2 = FollowNthCall(convert_function(c4), 2);
            }
        }
        s_init = true;
    }
    const uintptr_t u = handle_to_object(unit_handle);
    if (!u) return;
    if (flag != 0) { if (s_fn1) CallFast<void>(s_fn1, u, uintptr_t(0), 0u); return; }
    uint32_t cnt = 0;
    if (s_fn2 && jfix::SafeReadU32(u + 0x54u, cnt) && jfix::CanDecrementUnitPauseCount(static_cast<int32_t>(cnt))) {
        CallFast<void>(s_fn2, u, uintptr_t(0));
    }
}

static void ModifyUnitPosSubField(
    uint32_t unit_handle, size_t sub_off, size_t field_off,
    uint32_t clear_mask, uint32_t set_bits) {
    const uintptr_t u = handle_to_object(unit_handle);
    const uintptr_t obj2 = u ? find_objectid_64(MemAt<objectid_64>(u + 0x16Cu)) : 0;
    const uintptr_t sub = obj2 ? MemAt<uintptr_t>(obj2 + sub_off) : 0;
    if (!sub) return;
    uint32_t& slot = MemAt<uint32_t>(sub + field_off);
    const uint32_t next = (slot & ~clear_mask) | set_bits;
    if (slot != next) slot = next;
}

static void __cdecl EXSetUnitCollisionType(uint32_t enable, uint32_t unit_handle, uint32_t type) {
    if (static_cast<int32_t>(type) >= 0 && static_cast<int32_t>(type) < 24) {
        if (const uint32_t mask = (1u << type) & 0xFFFFFFu) {
            ModifyUnitPosSubField(unit_handle, 0x98u, 0x34u, mask, enable ? mask : 0u);
        }
    }
}

static void __cdecl EXSetUnitMoveType(uint32_t unit_handle, uint32_t type) {
    ModifyUnitPosSubField(unit_handle, 0xA8u, 0x9Cu, 0xFF000000u, (type & 0xFFu) << 24);
}

static void __cdecl EXSetUnitFacing(uint32_t unit_handle, uint32_t* angle_ptr) {
    float rad = 0.0f;
    const uintptr_t u = angle_ptr ? handle_to_object(unit_handle) : 0;
    if (!u || !jfix::TryDegreesToNormalizedRadians(jass::from_real(*angle_ptr), rad)) return;
    const uintptr_t pos_obj = find_objectid_64(MemAt<objectid_64>(u + jfix::kUnitSmartPosIdOffset));
    if (pos_obj < 0x10000u) return;

    if (IsObjectDerivedFromCached(pos_obj, ".?AVCPoPosCl@NIpse@@", g_rtti_poscl_cache)) {
        const uintptr_t set_fn = ResolveSafeVtableFn(pos_obj, jfix::kPosClSetTargetFacingVtblOffset);
        const uintptr_t apply_fn = ResolveSafeVtableFn(pos_obj, jfix::kPosClApplyInstantVtblOffset);
        if (set_fn && apply_fn) { CallThis<void>(set_fn, pos_obj, &rad); CallThis<void>(apply_fn, pos_obj); return; }
    }
    static AtomicOnce s_smart_fn;
    const uintptr_t smart_fn = s_smart_fn.get([]() -> uintptr_t {
        uintptr_t ptr = get_war3_searcher().search_string("SetUnitFacing"), p = 0;
        if (!ptr || !jfix::SafeReadPtr(ptr + 5u, p) || !IsValidGameCodePtr(p)) return 0;
        const uintptr_t fn = FollowNthCall(p, 3);
        return IsValidGameCodePtr(fn) ? fn : 0;
    });
    if (smart_fn) CallThis<void>(smart_fn, u + jfix::kUnitSmartPosOffset, &rad, 1u);
}

// ============================================================================
// 2. AbilityState, BuffState & 3. ItemState
// ============================================================================
static constexpr uint32_t kAbilityHandleBase = 0x100u, kAbilityHandleLimit = 0x100000u;
static SRWLOCK g_ability_srw = SRWLOCK_INIT;
static std::vector<objectid_64> g_ability_table;
static std::unordered_map<uint64_t, uint32_t> g_ability_id_to_handle;

static uint32_t AllocAbilityHandle(const objectid_64& id) {
    if ((id.a & id.b) == 0xFFFFFFFFu) return 0;
    const uint64_t key = (static_cast<uint64_t>(id.b) << 32) | id.a;
    AcquireSRWLockShared(&g_ability_srw);
    if (auto it = g_ability_id_to_handle.find(key); it != g_ability_id_to_handle.end()) {
        const uint32_t found = it->second;
        ReleaseSRWLockShared(&g_ability_srw);
        return found;
    }
    ReleaseSRWLockShared(&g_ability_srw);
    AcquireSRWLockExclusive(&g_ability_srw);
    if (auto it = g_ability_id_to_handle.find(key); it != g_ability_id_to_handle.end()) {
        const uint32_t found = it->second;
        ReleaseSRWLockExclusive(&g_ability_srw);
        return found;
    }
    if (g_ability_table.size() >= kAbilityHandleLimit - kAbilityHandleBase) {
        ReleaseSRWLockExclusive(&g_ability_srw);
        return 0;
    }
    const uint32_t handle = kAbilityHandleBase + static_cast<uint32_t>(g_ability_table.size());
    g_ability_table.push_back(id);
    try { g_ability_id_to_handle.emplace(key, handle); }
    catch (...) {
        g_ability_table.pop_back();
        ReleaseSRWLockExclusive(&g_ability_srw);
        return 0;
    }
    ReleaseSRWLockExclusive(&g_ability_srw);
    return handle;
}

static uintptr_t HandleToAbility(uint32_t abil_handle) {
    if (abil_handle < kAbilityHandleBase || abil_handle >= kAbilityHandleLimit) return 0;
    objectid_64 id{ 0xFFFFFFFFu, 0xFFFFFFFFu };
    {
        AcquireSRWLockShared(&g_ability_srw);
        const size_t idx = static_cast<size_t>(abil_handle - kAbilityHandleBase);
        if (idx >= g_ability_table.size()) {
            ReleaseSRWLockShared(&g_ability_srw);
            return 0;
        }
        id = g_ability_table[idx];
        ReleaseSRWLockShared(&g_ability_srw);
    }
    if ((id.a & id.b) == 0xFFFFFFFFu) return 0;
    const uintptr_t w = find_objectid_64(id);
    return (w && MemAt<uint32_t>(w + 0x20u) == 0) ? MemAt<uintptr_t>(w + 0x54u) : 0;
}

static uintptr_t GetAbilityUIDefById(uint32_t abil_id) {
    static AtomicOnce s_fn;
    const uintptr_t fn = s_fn.get([]() -> uintptr_t {
        const uintptr_t ptr = get_war3_searcher().search_string("GetAbilityEffectById");
        uintptr_t p = ptr ? MemAt<uintptr_t>(ptr + 5) : 0;
        for (int i = 0; i < 3 && p; ++i) {
            if ((p = next_opcode(p, 0xE8, 5)) != 0) p = convert_function(p);
        }
        return p;
    });
    return fn ? CallFast<uintptr_t>(fn, abil_id, 0u) : 0;
}

static uintptr_t GetBuffUIDefById(uint32_t buff_id) {
    static AtomicOnce s_table;
    const uintptr_t tbl = s_table.get([]() -> uintptr_t {
        war3_searcher& s = get_war3_searcher();
        const uintptr_t str = (s.get_version() >= 0x1B58u) ? s.search_string_ptr("RegisterBuffOnce", 0x11) : 0;
        if (!str) return 0;
        uintptr_t last_xref = 0;
        for (uintptr_t p = s.search_int_in_text(str); p; p = s.search_int_in_text(str, p + 1)) last_xref = p;
        const uintptr_t fn = last_xref ? FollowNthCall(last_xref, 2) : 0;
        const uintptr_t b9 = fn ? next_opcode(fn, 0xB9, 5) : 0;
        return b9 ? MemAt<uintptr_t>(b9 + 1) : 0;
    });
    if (!tbl) return 0;
    const uint32_t mask = MemAt<uint32_t>(tbl + 0x24u);
    const uintptr_t buckets = MemAt<uintptr_t>(tbl + 0x1Cu);
    if (mask == 0xFFFFFFFFu || buckets <= 0x10000u) return 0;
    const uintptr_t bucket = buckets + static_cast<size_t>(buff_id & mask) * 12u;
    uintptr_t node = MemAt<uintptr_t>(bucket + 8u);
    for (uint32_t hops = 0u; wc3_common::IsValidTsHashNode(node, bucket) && hops < 4096u; ++hops) {
        if (MemAt<uint32_t>(node) == buff_id) return node;
        node = MemAt<uintptr_t>(node + 0x08u);
    }
    return 0;
}

static bool IsAgentTimerObject(uintptr_t timer_obj) {
    uintptr_t vtbl = 0;
    if (!jfix::SafeReadPtr(timer_obj, vtbl) || vtbl < 0x10000u) return false;
    static std::atomic<uintptr_t> s_vtbl{ 0 };
    if (const uintptr_t cached = LoadAcq(s_vtbl)) return vtbl == cached;
    const char* cls = get_class_name(timer_obj);
    if (cls && strcmp(cls, ".?AVCAgentTimer@@") == 0) { StoreRel(s_vtbl, vtbl); return true; }
    return false;
}

static uintptr_t GetAbilityDataDef(uint32_t abil_handle) {
    const uintptr_t obj = HandleToAbility(abil_handle);
    if (!obj) return 0;
    uintptr_t def = MemAt<uintptr_t>(obj + 0x54u);
    if (!def) {
        static AtomicOnce s_loader;
        const uintptr_t loader = s_loader.get([]() -> uintptr_t {
            war3_searcher& s = get_war3_searcher();
            if (s.m_text_beg < 0x10000u || s.m_text_end <= s.m_text_beg) return 0;
            const uintptr_t found = jfix::ScanGetAbilDataCacheNodeFromText(
                reinterpret_cast<const uint8_t*>(s.m_text_beg), static_cast<size_t>(s.m_text_end - s.m_text_beg), s.m_text_beg);
            return IsValidGameCodePtr(found) ? found : 0;
        });
        uint32_t abil_id = 0;
        if (loader && jfix::SafeReadU32(obj + 0x34u, abil_id) && abil_id != 0u) {
            if ((def = CallFast<uintptr_t>(loader, abil_id, 0u)) != 0) MemAt<uintptr_t>(obj + 0x54u) = def;
        }
    }
    return def;
}

static uintptr_t GetAbilityUIDefFromHandle(uint32_t h) { const uintptr_t d = GetAbilityDataDef(h); return d ? MemAt<uintptr_t>(d + 0x28u) : 0; }

template <typename Pred>
static uint32_t FindUnitAbility(uint32_t unit_handle, Pred&& pred) {
    const uintptr_t u = handle_to_object(unit_handle);
    if (!u) return 0;
    const size_t list_off = (get_war3_searcher().get_version() > 0x18EAu) ? 0x1DCu : 0x1D8u;
    const objectid_64* cur = reinterpret_cast<const objectid_64*>(u + list_off);
    while ((cur->a & cur->b) != 0xFFFFFFFFu) {
        const uintptr_t w = find_objectid_64(*cur);
        if (!w || MemAt<uint32_t>(w + 0x20u) != 0) break;
        const uintptr_t obj = MemAt<uintptr_t>(w + 0x54u);
        if (!obj) break;
        if (pred(obj)) return AllocAbilityHandle(*cur);
        cur = reinterpret_cast<const objectid_64*>(obj + 0x24u);
    }
    return 0;
}

static uint32_t __cdecl EXGetUnitAbility(uint32_t u, uint32_t id) {
    return FindUnitAbility(u, [id](uintptr_t o) { return MemAt<uint32_t>(o + 0x34u) == id; });
}
static uint32_t __cdecl EXGetUnitAbilityByIndex(uint32_t u, uint32_t i) {
    return FindUnitAbility(u, [&i](uintptr_t) { return i-- == 0; });
}
static uint32_t __cdecl EXGetAbilityId(uint32_t h) {
    const uintptr_t o = HandleToAbility(h);
    return o ? MemAt<uint32_t>(o + 0x34u) : 0;
}

static uint32_t __cdecl EXGetAbilityState(uint32_t abil_handle, uint32_t state_type) {
    const uintptr_t obj = (state_type == 1u) ? HandleToAbility(abil_handle) : 0;
    if (!obj || !IsAgentTimerObject(obj + 0xD0u)) return jass::to_real(0.0f);
    const uintptr_t tn = MemAt<uintptr_t>(obj + 0xDCu);
    const uintptr_t sub = tn ? MemAt<uintptr_t>(tn + 0x0Cu) : 0;
    if (!sub) return jass::to_real(0.0f);
    return jass::to_real(jass::from_real(MemAt<uint32_t>(tn + 0x04u)) -
                         jass::from_real(MemAt<uint32_t>(sub + 0x40u)));
}

static uint32_t __cdecl EXSetAbilityState(uint32_t abil_handle, uint32_t state_type, uint32_t* val_ptr) {
    const uintptr_t obj = (state_type == 1u && val_ptr) ? HandleToAbility(abil_handle) : 0;
    if (!obj || !IsObjectDerivedFromCached(obj, ".?AVCAbilitySpell@@", g_rtti_ability_spell_cache)) return 0;
    const uintptr_t timer_obj = obj + 0xD0u;
    const float raw_cd = jass::from_real(*val_ptr);
    if (!IsAgentTimerObject(timer_obj) || !std::isfinite(raw_cd)) return 0;
    const float new_cd = (std::max)(0.0f, raw_cd);
    uint32_t cd_bits = jass::to_real(new_cd);

    if (MemAt<uintptr_t>(timer_obj + 0x0Cu) == 0) {
        if (new_cd <= 0.0f) return 1;
        const uintptr_t start_fn = ResolveSafeVtableFn(obj, 0x2ECu) ? ResolveSafeVtableFn(obj, 0x3A4u) : 0;
        if (!start_fn) return 0;
        CallThis<void>(start_fn, obj, &cd_bits);
        return MemAt<uintptr_t>(timer_obj + 0x0Cu) != 0 ? 1 : 0;
    }
    const uintptr_t set_fn = ResolveSafeVtableFn(timer_obj, 0x08u);
    if (!set_fn) return 0;
    CallThis<void>(set_fn, timer_obj, MemAt<uint32_t>(timer_obj + 0x08u), &cd_bits, 0xD01BEu, 0u, 0u);
    if (const uintptr_t bar_fn = ResolveSafeVtableFn(obj + 0xB0u, 0u)) {
        CallThis<void>(bar_fn, obj + 0xB0u, &cd_bits, 1u);
    }
    return 1;
}

static uintptr_t GetAbilityLevelDataAddr(uintptr_t def, uint32_t level, uint32_t data_type) noexcept {
    if (!def || level == 0u || MemAt<uint32_t>(def + 0x2Cu) == 0u) return 0;
    const uintptr_t arr = MemAt<uintptr_t>(def + 0x54u);
    if (!arr || level > MemAt<uint32_t>(def + 0x50u)) return 0;
    return arr + static_cast<size_t>(level - 1u) * 0x68u + static_cast<size_t>(data_type) * 4u - 0x190u;
}

static bool SetWar3StringArraySlot(
    War3Array<char*>& a, uint32_t level, const char* s, bool freed, bool reuse_cap) {
    const bool valid = (a.data != nullptr && reinterpret_cast<uintptr_t>(a.data) >= 0x10000u);
    if (level <= a.count && valid) return ReplaceStormStringSlot(&a.data[level - 1u], s, freed);
    const size_t target_len = strlen(s);
    if (target_len > 0x1FFFFFFFu) return false;
    uint32_t new_cap = 0, copy_count = 0;
    char** new_arr = AllocGrownWar3Array(a, level, reuse_cap, new_cap, copy_count);
    if (!new_arr) return false;

    std::vector<char*> new_strings;
    bool ok = true;
    try {
        for (uint32_t i = copy_count; i < level; ++i) {
            const bool is_target = (i == level - 1u);
            char* copy = DupStormString(is_target ? s : "", is_target ? target_len : 0u);
            if (!copy) { ok = false; break; }
            new_arr[i] = copy;
            new_strings.push_back(copy);
        }
    } catch (...) { ok = false; }
    if (!ok) {
        for (char* p : new_strings) StormMemFree(p);
        StormMemFree(new_arr);
        return false;
    }
    return CommitTrackedStormArray(a, new_arr, level, new_cap, &new_strings, freed);
}

static uintptr_t GetAbilityRealDataAddr(uint32_t h, uint32_t lv, uint32_t dt) {
    if (dt < 0x65u || dt > 0x74u || dt == 0x68u) return 0;
    return GetAbilityLevelDataAddr(GetAbilityDataDef(h), lv, dt);
}

static uint32_t __cdecl EXGetAbilityDataReal(uint32_t h, uint32_t lv, uint32_t dt) {
    const uintptr_t addr = GetAbilityRealDataAddr(h, lv, dt);
    return addr ? MemAt<uint32_t>(addr) : jass::to_real(0.0f);
}

static uint32_t __cdecl EXSetAbilityDataReal(uint32_t h, uint32_t lv, uint32_t dt, uint32_t* val) {
    const uintptr_t addr = val ? GetAbilityRealDataAddr(h, lv, dt) : 0;
    if (!addr) return 0;
    MemAt<float>(addr) = jass::from_real(*val);
    return 1;
}

template <typename T> static War3Array<T>& AbilUiArr(uintptr_t ui, uint32_t dt) noexcept {
    return MemAt<War3Array<T>>(ui + static_cast<size_t>(dt) * 12u - 0x8E4u);
}

static uintptr_t ResolveAbilIntAddr(uint32_t h, uint32_t lv, uint32_t dt, bool grow) {
    const uintptr_t def = lv ? GetAbilityDataDef(h) : 0;
    if (!def) return 0;
    if (dt == 0x64u || dt == 0x68u || dt == 0x75u) return GetAbilityLevelDataAddr(def, lv, dt);
    if (dt < 0xC8u || dt > 0xCAu || (grow && lv > 1000u)) return 0;
    const uintptr_t ui = MemAt<uintptr_t>(def + 0x28u);
    if (!ui) return 0;
    auto& a = AbilUiArr<uint32_t>(ui, dt);
    if (grow && (lv > a.count || !a.data)) {
        uint32_t cap = 0, cp = 0;
        uint32_t* arr = AllocGrownWar3Array(a, lv, true, cap, cp);
        if (!arr || !CommitTrackedStormArray(a, arr, lv, cap, nullptr, false)) return 0;
    }
    return (a.data && lv <= a.count) ? reinterpret_cast<uintptr_t>(&a.data[lv - 1u]) : 0;
}

static uint32_t __cdecl EXGetAbilityDataInteger(uint32_t h, uint32_t lv, uint32_t dt) {
    const uintptr_t addr = ResolveAbilIntAddr(h, lv, dt, false);
    return addr ? MemAt<uint32_t>(addr) : 0;
}

static uint32_t __cdecl EXSetAbilityDataInteger(uint32_t h, uint32_t lv, uint32_t dt, uint32_t val) {
    const uintptr_t addr = ResolveAbilIntAddr(h, lv, dt, true);
    if (!addr) return 0;
    MemAt<uint32_t>(addr) = val;
    return 1;
}

template <uintptr_t (*ResolveUi)(uint32_t)>
static uint32_t __cdecl EXGetAbilStrImpl(uint32_t x, uint32_t lv, uint32_t dt) {
    const uintptr_t ui = ResolveUi(x);
    const char* s = nullptr;
    if (ui && dt >= 0xCBu && dt <= 0xDCu) {
        if (dt == 0xDCu) s = MemAt<const char*>(ui + 0x38u);
        else if (lv != 0u) {
            const auto& a = AbilUiArr<const char*>(ui, dt);
            if (a.data && lv <= a.count) s = a.data[lv - 1u];
        }
    }
    return (uint32_t)jass::create_string(s ? s : "");
}

template <uintptr_t (*ResolveUi)(uint32_t)>
static uint32_t __cdecl EXSetAbilStrImpl(uint32_t x, uint32_t lv, uint32_t dt, uint32_t str_h) {
    const uintptr_t ui = ResolveUi(x);
    if (!ui || dt < 0xCBu || dt > 0xDCu) return 0;
    const char* s = ReadJassTrigStr(str_h);
    const bool freed = (dt >= 0xD9u && dt <= 0xDBu);
    if (dt == 0xDCu) return ReplaceStormStringSlot(reinterpret_cast<char**>(ui + 0x38u), s, freed) ? 1 : 0;
    if (lv == 0u || lv > 1000u) return 0;
    return SetWar3StringArraySlot(AbilUiArr<char*>(ui, dt), lv, s, freed, true) ? 1 : 0;
}

static uint32_t __cdecl EXSetAbilityAEmeDataA(uint32_t h, uint32_t unit_id) {
    const uintptr_t obj = HandleToAbility(h);
    if (!obj || !IsObjectDerivedFromCached(obj, ".?AVCAbilityMorph@@", g_rtti_ability_morph_cache)) return 0;
    MemAt<uint32_t>(obj + 0x18Cu) = unit_id;
    return 1;
}

struct BuffFieldSpec { size_t offset, max_len; };
static constexpr BuffFieldSpec kBuffFields[3] = {
    { 0x18u, 0xFFu }, { 0x11Cu, 0x3Fu }, { 0x15Cu, jfix::kBuffUbertipMaxLen }
};

static uint32_t __cdecl EXGetBuffDataString(uint32_t id, uint32_t dt) {
    const uintptr_t node = (dt >= 1u && dt <= 3u) ? GetBuffUIDefById(id) : 0;
    const char* s = node ? reinterpret_cast<const char*>(node + kBuffFields[dt - 1u].offset) : "";
    return (uint32_t)jass::create_string(s);
}

static uint32_t __cdecl EXSetBuffDataString(uint32_t id, uint32_t dt, uint32_t str_h) {
    const uintptr_t node = (dt >= 1u && dt <= 3u) ? GetBuffUIDefById(id) : 0;
    if (!node) return 0;
    const auto& sp = kBuffFields[dt - 1u];
    const char* s = ReadJassTrigStr(str_h);
    char* dst = reinterpret_cast<char*>(node + sp.offset);
    const size_t n = (std::min)(strlen(s), sp.max_len);
    if (n > 0) memcpy(dst, s, n);
    dst[n] = '\0';
    return 1;
}

static uintptr_t GetItemDataNode(uint32_t item_id) {
    if (uintptr_t node = GetUnitUIDef(item_id)) return node;
    static AtomicOnce s_table;
    const uintptr_t tbl = s_table.get([]() -> uintptr_t {
        war3_searcher& s = get_war3_searcher();
        const uintptr_t ptr = s.search_string("GetItemName");
        if (!ptr) return 0;
        const bool is_new = s.get_version() > 0x189Cu;
        uintptr_t p = MemAt<uintptr_t>(ptr + 5);
        p = is_new ? FollowNthCall(p, 2) : ((p = next_opcode(p, 0xC3, 1)) ? FollowNthCall(p + 1, 1) : 0);
        if (p) p = FollowNthCall(p, 1);
        p = p ? next_opcode(p, is_new ? 0xB9 : 0x8B, is_new ? 5 : 6) : 0;
        return p ? (is_new ? MemAt<uintptr_t>(p + 1) : (MemAt<uintptr_t>(p + 2) - 0x24u)) : 0;
    });
    return tbl ? jfix::TSHashTableLookupObjectId127a(tbl, item_id) : 0;
}

static size_t GetItemDataArrayBaseOffset(uint32_t type) noexcept {
    static constexpr size_t kOffsets[5] = { 0u, 0x244u, 0x264u, 0x24u, 0x258u };
    return (type >= 1u && type <= 4u) ? kOffsets[type] : 0u;
}

static uint32_t __cdecl EXGetItemDataString(uint32_t item_id, uint32_t type) {
    const uintptr_t node = GetItemDataNode(item_id);
    uintptr_t slot = 0;
    if (node) {
        if (type == 5u) slot = node + 0x30u;
        else if (const size_t base = GetItemDataArrayBaseOffset(type)) {
            uint32_t count = 0, rawArr = 0;
            if (jfix::SafeReadU32(node + base + 4u, count) && jfix::SafeReadU32(node + base + 8u, rawArr) &&
                count != 0u && rawArr >= 0x10000u) slot = static_cast<uintptr_t>(rawArr);
        }
    }
    return ReadSafeJassStringSlot(slot);
}

static uint32_t __cdecl EXSetItemDataString(uint32_t item_id, uint32_t type, uint32_t str_h) {
    const char* s = ReadJassTrigStr(str_h);
    const uintptr_t node = GetItemDataNode(item_id);
    if (!node) return 0;
    if (type == 5u) return ReplaceStormStringSlot(reinterpret_cast<char**>(node + 0x30u), s, false) ? 1 : 0;
    const size_t base = GetItemDataArrayBaseOffset(type);
    if (!base) return 0;
    return SetWar3StringArraySlot(MemAt<War3Array<char*>>(node + base), 1u, s, type == 2u, false) ? 1 : 0;
}

// ============================================================================
// 4. EventDamageData
// ============================================================================
static jdmg::FastDamageStack g_damage_stack;
static uintptr_t RealGetEventDamage = 0;
static std::atomic<uintptr_t> RealUnitDamageFunc{ 0 }, g_unit_damage_vtbl_entry{ 0 };
static std::atomic<uintptr_t> g_game_text_beg{ 0 }, g_game_text_end{ 0 };
static std::atomic<uintptr_t> g_trigger_exec_vtable_offset{ jdmg::kModifyLifeVtableOffset127a };
static std::atomic<uintptr_t> LastRealTriggerExecute{ 0 };
static std::atomic<size_t> g_unit_damage_func_span{ 0x900u };
static std::mutex g_trigger_exec_mutex;
static std::unordered_map<uintptr_t, uintptr_t> g_real_trigger_executes;
static jdmg::LockFreeVtableTriggerCache g_trigger_vtbl_cache;

static uint32_t __fastcall FakeUnitDamageFunc(uintptr_t, uintptr_t, uint32_t, uintptr_t, uint32_t, uint32_t);
static uint32_t __cdecl EXGetEventDamageData(uint32_t t) { return jdmg::ReadEventDamageData(g_damage_stack, t); }
static uint32_t __cdecl EXSetEventDamage(uint32_t* p) { return jdmg::SetEventDamageData(g_damage_stack, p); }

static uint32_t __cdecl FakeGetEventDamage() {
    if (!g_damage_stack.empty() && g_damage_stack.back().amount_modified) {
        return g_damage_stack.back().new_amount;
    }
    return RealGetEventDamage ? CallCdecl<uint32_t>(RealGetEventDamage) : 0;
}

static uint32_t __fastcall FakeTriggerExecute(uintptr_t ths, uintptr_t edx, uint32_t* p1, uint32_t* p2) {
    const uintptr_t real_dmg = LoadAcq(RealUnitDamageFunc);
    const uintptr_t real_fn = jdmg::ResolveRealTriggerTargetCached(
        ths, FnAddr(&FakeUnitDamageFunc), FnAddr(&FakeTriggerExecute), real_dmg,
        g_trigger_vtbl_cache, g_trigger_exec_mutex, g_real_trigger_executes, LastRealTriggerExecute);
    if (!real_fn) return 0;

    // Fast path (~99% of calls = passive HP regen / healing outside UnitDamage): skip caller-range work
    if (g_damage_stack.empty()) {
        return CallFast<uint32_t>(real_fn, ths, edx, p1, p2);
    }

    const uintptr_t caller_ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const size_t span = LoadAcq(g_unit_damage_func_span);
    uint32_t scratch = 0;
    uint32_t* call_p2 = jdmg::PrepareModifyLifeDeltaFromCaller(
        g_damage_stack, ths, p2, scratch, caller_ret, real_dmg, span);
    const uint32_t ret = CallFast<uint32_t>(real_fn, ths, edx, p1, call_p2);
    jdmg::SyncDamageInfoAfterModifyLifeFromCaller(g_damage_stack, ths, caller_ret, real_dmg, span);
    return ret;
}

static uint32_t __fastcall FakeUnitDamageFunc(
    uintptr_t ths, uintptr_t edx, uint32_t a1, uintptr_t damage_info, uint32_t is_physical, uint32_t a4) {
    const uintptr_t real_dmg = LoadAcq(RealUnitDamageFunc);
    uintptr_t vtbl = 0;
    if (ths >= 0x10000u && jdmg::SafeReadUintptr(ths, vtbl) && vtbl >= 0x10000u &&
        g_trigger_vtbl_cache.Lookup(vtbl) == 0u) {
        const jdmg::TriggerHookPolicy policy{
            LoadAcq(g_unit_damage_vtbl_entry), FnAddr(&FakeUnitDamageFunc), FnAddr(&FakeTriggerExecute),
            real_dmg, LoadAcq(g_trigger_exec_vtable_offset),
            LoadAcq(g_game_text_beg), LoadAcq(g_game_text_end), &IsExecutableInGameDll
        };
        auto writer = [](uintptr_t slot, uintptr_t target) { return hook::replace_pointer(slot, target); };
        if (jdmg::EnsureTriggerHookForVtable(
                vtbl, policy, g_trigger_exec_mutex, g_real_trigger_executes, LastRealTriggerExecute, writer)) {
            const uintptr_t h = jdmg::LookupTriggerMap(vtbl, g_trigger_exec_mutex, g_real_trigger_executes);
            if (h >= 0x10000u) g_trigger_vtbl_cache.Insert(vtbl, h);
        }
    }
    g_damage_stack.push_back({ ths, is_physical != 0, false, false, damage_info, 0, 0 });
    struct PopGuard {
        ~PopGuard() noexcept { if (!g_damage_stack.empty()) g_damage_stack.pop_back(); }
    } pop_guard;
    return real_dmg ? CallFast<uint32_t>(real_dmg, ths, edx, a1, damage_info, is_physical, a4) : 0;
}

static void InitializeEventDamageData() {
    static AtomicOnce s_dmg_fn;
    war3_searcher& s = get_war3_searcher();
    const uintptr_t dmg_fn = s_dmg_fn.get([&s]() -> uintptr_t {
        const uintptr_t str = s.search_string_ptr("EtherealDamageBonusAlly", 0x18);
        if (!str) return 0;
        for (uintptr_t ptr = s.search_int_in_text(str); ptr; ptr = s.search_int_in_text(str, ptr + 1)) {
            const uintptr_t fn = s.current_function(ptr);
            if (fn != 0 && ptr >= fn && ptr - fn > 1000) return fn;
        }
        return 0;
    });
    if (dmg_fn) {
        StoreRel(g_game_text_beg, s.m_text_beg);
        StoreRel(g_game_text_end, s.m_text_end);
        StoreRel(g_trigger_exec_vtable_offset,
            jdmg::ResolveModifyLifeVtableOffset(dmg_fn, s.m_text_end, s.get_version()));
        StoreRel(g_unit_damage_func_span, jdmg::ResolveDamageFunctionSpan(dmg_fn, s.m_text_end));
        if (const uintptr_t vtbl_entry = s.search_int_in_rdata(dmg_fn)) {
            StoreRel(g_unit_damage_vtbl_entry, vtbl_entry);
            const uintptr_t fake_fn = FnAddr(&FakeUnitDamageFunc);
            const uintptr_t fake_exec = FnAddr(&FakeTriggerExecute);
            auto store_real = [&](uintptr_t fn) {
                if (fn && fn != fake_fn && fn != fake_exec) StoreRel(RealUnitDamageFunc, fn);
            };
            uintptr_t cur_fn = 0;
            if (jdmg::SafeReadUintptr(vtbl_entry, cur_fn)) store_real(cur_fn);
            store_real(hook::replace_pointer(vtbl_entry, fake_fn));
        }
    }
    jass::japi_hook("GetEventDamage", &RealGetEventDamage, FnAddr(&FakeGetEventDamage));
}

// ============================================================================
// 5. DisplayChat
// ============================================================================
static void __cdecl EXDisplayChat(uint32_t player_h, uint32_t recipient, uint32_t msg_h) {
    static AtomicOnce s_fn;
    const uintptr_t fn = s_fn.get([]() -> uintptr_t {
        const uintptr_t ptr = get_war3_searcher().search_string("InGameChatWhat");
        return ptr ? FollowNthCall(ptr + 4, 2) : 0;
    });
    const uintptr_t gameui = get_war3_searcher().get_gameui(0, 0);
    if (!gameui || !fn || !player_h || !handle_to_object(player_h)) return;
    const uint32_t pid = (uint32_t)jass::call("GetPlayerId", player_h);
    if (jfix::IsValidChatPlayerId(pid)) CallThis<void>(fn, gameui, pid, ReadJassTrigStr(msg_h), recipient, 10.0f);
}

// ============================================================================
// 6. ButtonIcon (BLP1 + Baseline 3/4-Channel JPEG + Storm SFileLoadFile Hook)
// ============================================================================
namespace blp_jpeg {

static const uint8_t kUnZigZag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
static const uint8_t kStdQuantTbl[64] = {
    16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
    14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
    18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99
};
static const uint8_t kStdDcBits[16] = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0 };
static const uint8_t kStdDcVal[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const uint8_t kStdAcBits[16] = { 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7D };
static const uint8_t kStdAcVal[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xA1,0x08,0x23,0x42,0xB1,0xC1,0x15,0x52,0xD1,0xF0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0A,0x16,0x17,0x18,0x19,0x1A,0x25,0x26,0x27,0x28,
    0x29,0x2A,0x34,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,
    0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,0xC4,0xC5,
    0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE1,0xE2,
    0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,
    0xF9,0xFA
};

struct HuffTable {
    int32_t maxcode[18], valoffset[17];
    uint8_t huffval[256], valid;
    void build(const uint8_t bits[16], const uint8_t* vals, int total_vals) {
        memset(huffval, 0, sizeof(huffval));
        if (total_vals > 0) memcpy(huffval, vals, total_vals);
        for (int l = 1, p = 0, code = 0; l <= 16; ++l, code <<= 1) {
            if (bits[l - 1] == 0) { maxcode[l] = -1; continue; }
            valoffset[l] = p - code;
            p += bits[l - 1];
            code += bits[l - 1];
            maxcode[l] = code - 1;
        }
        maxcode[17] = 0xFFFFF;
        valid = 1;
    }
};

struct CompInfo { uint8_t id, h_samp, v_samp, quant_idx, dc_idx, ac_idx; int16_t dc_pred; };

static uint8_t clamp_u8(int v) noexcept { return static_cast<uint8_t>(jfix::ClampInt(v, 0, 255)); }
static uint16_t read_be16(const uint8_t* p) noexcept { return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]); }

static const std::array<std::array<float, 8>, 8>& GetDctCosTable() {
    static const std::array<std::array<float, 8>, 8> kCosTbl = []() {
        std::array<std::array<float, 8>, 8> tbl{};
        for (int u = 0; u < 8; ++u) {
            const float sc = (u == 0) ? 0.35355339f : 0.5f;
            for (int x = 0; x < 8; ++x) tbl[u][x] = sc * cosf((2.0f * x + 1.0f) * u * 3.14159265358979323846f / 16.0f);
        }
        return tbl;
    }();
    return kCosTbl;
}

template <bool Inverse>
static void Dct2D(const float in[64], float out[64]) {
    float tmp[64];
    const auto& C = GetDctCosTable();
    auto pass = [&](const float* src, float* dst, bool col) {
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                float s = 0.0f;
                for (int k = 0; k < 8; ++k) {
                    s += src[col ? (k * 8 + c) : (r * 8 + k)] * (Inverse ? C[k][col ? r : c] : C[col ? r : c][k]);
                }
                dst[r * 8 + c] = s;
            }
        }
    };
    pass(in, tmp, false);
    pass(tmp, out, true);
}

struct JpegBitStream {
    const uint8_t* data;
    size_t size, pos;
    uint64_t buf = 0;
    int cnt = 0;
    bool hit_marker = false;
    uint8_t pending_marker = 0;

    int getBits(int n) {
        if (n <= 0 || n > 16) return 0;
        while (cnt < n) {
            uint8_t b = 0;
            if (!hit_marker && pos < size) {
                b = data[pos++];
                if (b == 0xFF) {
                    while (pos < size && data[pos] == 0xFF) ++pos;
                    if (pos < size) {
                        const uint8_t m = data[pos++];
                        if (m != 0x00) { hit_marker = true; pending_marker = m; b = 0; }
                    } else b = 0;
                }
            }
            buf = (buf << 8) | b;
            cnt += 8;
        }
        cnt -= n;
        return static_cast<int>((buf >> cnt) & ((1ull << n) - 1ull));
    }

    int decodeHuff(const HuffTable& ht) {
        for (int l = 1, code = 0; l <= 16; ++l) {
            code = (code << 1) | getBits(1);
            if (code <= ht.maxcode[l]) {
                const int idx = code + ht.valoffset[l];
                return (idx >= 0 && idx < 256) ? ht.huffval[idx] : 0;
            }
        }
        return 0;
    }

    int recvExt(int s) {
        if (s <= 0 || s > 15) return 0;
        const int v = getBits(s);
        return (v < (1 << (s - 1))) ? (v - ((1 << s) - 1)) : v;
    }

    void syncRestart() {
        buf = 0;
        cnt = 0;
        if (hit_marker && pending_marker >= 0xD0 && pending_marker <= 0xD7) {
            hit_marker = false;
            pending_marker = 0;
        } else if (!hit_marker) {
            while (pos + 1 < size &&
                   !(data[pos] == 0xFF && data[pos + 1] >= 0xD0 && data[pos + 1] <= 0xD7)) {
                ++pos;
            }
            if (pos + 1 < size) pos += 2;
        }
    }
};

static bool jpeg_read(const std::string& input, std::string& output, uint32_t* out_w, uint32_t* out_h) {
    const uint8_t* data = AsU8(input);
    const size_t size = input.size();
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;

    uint16_t quant[4][64]{};
    HuffTable dc_huff[4]{}, ac_huff[4]{};
    CompInfo comps[4]{};
    int num_comps = 0;
    uint32_t width = 0, height = 0;
    uint16_t restart_interval = 0;
    size_t pos = 2;
    bool found_sos = false;

    while (size - pos >= 2 && !found_sos) {
        if (data[pos] != 0xFF) { ++pos; continue; }
        while (pos < size && data[pos] == 0xFF) ++pos;
        if (pos >= size) break;
        const uint8_t m = data[pos++];
        if (m == 0xD8 || m == 0x00 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (m == 0xD9) break;
        if (size - pos < 2) return false;
        const uint16_t seg_len = read_be16(data + pos);
        if (seg_len < 2 || seg_len > size - pos) return false;
        const uint8_t* seg = data + pos + 2;
        const size_t body_len = seg_len - 2;
        pos += seg_len;

        switch (m) {
        case 0xDB:
            for (size_t i = 0; i < body_len;) {
                const uint8_t pq_tq = seg[i++];
                const int pq = (pq_tq >> 4) & 0xF, tq = pq_tq & 3;
                if (body_len - i < (pq == 0 ? 64u : 128u)) return false;
                for (int k = 0; k < 64; ++k) quant[tq][kUnZigZag[k]] = (pq == 0) ? seg[i++] : (i += 2, read_be16(seg + i - 2));
            }
            break;
        case 0xC0:
        case 0xC1:
            if (body_len < 6) return false;
            height = read_be16(seg + 1);
            width = read_be16(seg + 3);
            num_comps = seg[5];
            if ((num_comps != 3 && num_comps != 4) || body_len < static_cast<size_t>(6 + num_comps * 3)) return false;
            for (int c = 0; c < num_comps; ++c) {
                const uint8_t* p = seg + 6 + c * 3;
                const uint8_t hs = static_cast<uint8_t>((p[1] >> 4) & 0xF), vs = static_cast<uint8_t>(p[1] & 0xF);
                comps[c] = { p[0], hs, vs, static_cast<uint8_t>(p[2] & 3), 0, 0, 0 };
                if (hs < 1 || vs < 1 || hs * vs > 4) return false;
            }
            break;
        case 0xC2: return false;
        case 0xC4:
            for (size_t i = 0; body_len - i >= 17;) {
                const uint8_t tc_th = seg[i++];
                const uint8_t* bits = seg + i;
                i += 16;
                int count = 0;
                for (int l = 0; l < 16; ++l) count += bits[l];
                if (count > 256 || static_cast<size_t>(count) > body_len - i) return false;
                (((tc_th >> 4) & 0xF) == 0 ? dc_huff : ac_huff)[tc_th & 3].build(bits, seg + i, count);
                i += count;
            }
            break;
        case 0xDD:
            if (body_len >= 2) restart_interval = read_be16(seg);
            break;
        case 0xDA: {
            if (found_sos || num_comps == 0 || body_len < 1 || seg[0] != num_comps) return false;
            const size_t spec = static_cast<size_t>(1 + num_comps * 2);
            if (body_len < spec + 3 || seg[spec] != 0 || seg[spec + 1] != 63 || seg[spec + 2] != 0) return false;
            bool assigned[4]{};
            for (int s = 0; s < num_comps; ++s) {
                const uint8_t cid = seg[1 + s * 2], td_ta = seg[2 + s * 2];
                int idx = s;
                for (int c = 0; c < num_comps; ++c) if (comps[c].id == cid) { idx = c; break; }
                if (assigned[idx]) return false;
                assigned[idx] = true;
                comps[idx].dc_idx = (td_ta >> 4) & 3;
                comps[idx].ac_idx = td_ta & 3;
            }
            found_sos = true;
            break;
        }
        default: break;
        }
    }

    if (!found_sos || width == 0 || height == 0 || width > 4096 || height > 4096) return false;
    int max_h = 1, max_v = 1;
    for (int c = 0; c < num_comps; ++c) {
        if (!dc_huff[comps[c].dc_idx].valid || !ac_huff[comps[c].ac_idx].valid) return false;
        max_h = (std::max<int>)(max_h, comps[c].h_samp);
        max_v = (std::max<int>)(max_v, comps[c].v_samp);
    }

    const int mcu_w = max_h * 8, mcu_h = max_v * 8;
    const int mcus_x = (static_cast<int>(width) + mcu_w - 1) / mcu_w;
    const int mcus_y = (static_cast<int>(height) + mcu_h - 1) / mcu_h;
    output.resize(static_cast<size_t>(width) * height * 4, '\0');
    uint8_t* dst = AsU8(output);

    JpegBitStream bs{ data, size, pos };
    int mcu_count = 0;
    uint8_t comp_blocks[4][4][64]{};
    for (int my = 0; my < mcus_y; ++my) {
        for (int mx = 0; mx < mcus_x; ++mx) {
            if (restart_interval > 0 && mcu_count > 0 && (mcu_count % restart_interval) == 0) {
                bs.syncRestart();
                for (int c = 0; c < num_comps; ++c) comps[c].dc_pred = 0;
            }
            ++mcu_count;

            for (int c = 0; c < num_comps; ++c) {
                CompInfo& ci = comps[c];
                for (int b = 0, nb = ci.h_samp * ci.v_samp; b < nb; ++b) {
                    int32_t coef[64]{};
                    ci.dc_pred = static_cast<int16_t>(ci.dc_pred + bs.recvExt(bs.decodeHuff(dc_huff[ci.dc_idx])));
                    coef[0] = ci.dc_pred;
                    for (int k = 1; k < 64;) {
                        const int rs = bs.decodeHuff(ac_huff[ci.ac_idx]);
                        const int r = (rs >> 4) & 0xF, s_ac = rs & 0xF;
                        if (s_ac == 0) { if (r == 15) { k += 16; continue; } break; }
                        if ((k += r) >= 64) break;
                        coef[kUnZigZag[k++]] = bs.recvExt(s_ac);
                    }
                    float deq[64], res[64];
                    for (int i = 0; i < 64; ++i) deq[i] = static_cast<float>(coef[i] * static_cast<int32_t>(quant[ci.quant_idx][i]));
                    Dct2D<true>(deq, res);
                    uint8_t* blk = comp_blocks[c][b < 4 ? b : 0];
                    for (int i = 0; i < 64; ++i) blk[i] = clamp_u8(static_cast<int>(floorf(res[i] + 128.5f)));
                }
            }
            for (int py = 0; py < mcu_h; ++py) {
                const uint32_t iy = static_cast<uint32_t>(my * mcu_h + py);
                if (iy >= height) continue;
                for (int px = 0; px < mcu_w; ++px) {
                    const uint32_t ix = static_cast<uint32_t>(mx * mcu_w + px);
                    if (ix >= width) continue;
                    uint8_t* p = dst + (iy * width + ix) * 4;
                    for (int c = 0; c < num_comps; ++c) {
                        const CompInfo& ci = comps[c];
                        const int cx = (px * ci.h_samp) / max_h, cy = (py * ci.v_samp) / max_v;
                        const int bidx = (cy / 8) * ci.h_samp + (cx / 8);
                        p[c] = comp_blocks[c][bidx < 4 ? bidx : 0][(cy & 7) * 8 + (cx & 7)];
                    }
                    if (num_comps == 3) p[3] = 0xFF;
                }
            }
        }
    }
    if (bs.hit_marker && bs.pending_marker == 0xDA) return false;
    if (out_w) *out_w = width;
    if (out_h) *out_h = height;
    return true;
}

static bool jpeg_write(const std::string& input, std::string& output, uint32_t width, uint32_t height, int quality) {
    if (width == 0 || height == 0 || input.size() < static_cast<size_t>(width) * height * 4) return false;
    quality = jfix::ClampInt(quality, 1, 100);
    const int scale = (quality < 50) ? (5000 / quality) : (200 - quality * 2);

    uint16_t quant[64];
    uint8_t quant_zig[64];
    for (int i = 0; i < 64; ++i) {
        const int q = (static_cast<int>(kStdQuantTbl[i]) * scale + 50) / 100;
        quant[i] = static_cast<uint16_t>(jfix::ClampInt(q, 1, 255));
    }
    for (int i = 0; i < 64; ++i) quant_zig[i] = static_cast<uint8_t>(quant[kUnZigZag[i]]);

    uint16_t dc_code[12]{}, ac_code[256]{};
    uint8_t dc_len[12]{}, ac_len[256]{};
    auto build_enc = [](const uint8_t bits[16], const uint8_t* vals, uint16_t* codes, uint8_t* lens) {
        for (int l = 1, p = 0, code = 0; l <= 16; ++l, code <<= 1) {
            for (int i = 0; i < bits[l - 1]; ++i) {
                const uint8_t sym = vals[p++];
                codes[sym] = static_cast<uint16_t>(code++);
                lens[sym] = static_cast<uint8_t>(l);
            }
        }
    };
    build_enc(kStdDcBits, kStdDcVal, dc_code, dc_len);
    build_enc(kStdAcBits, kStdAcVal, ac_code, ac_len);

    output.clear();
    output.reserve(static_cast<size_t>(width) * height * 2 + 1024);
    auto put_u8 = [&](uint8_t b) { output.push_back(static_cast<char>(b)); };
    const uint8_t hdr_dqt[] = { 0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x00 };
    const uint8_t hdr_sof[] = {
        0xFF, 0xC0, 0x00, 0x14, 0x08, static_cast<uint8_t>(height >> 8), static_cast<uint8_t>(height),
        static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(width),
        4, 0, 0x11, 0, 1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0, 0xFF, 0xC4, 0x00, 0xD2, 0x00
    };
    const uint8_t ac_tag = 0x10;
    const uint8_t hdr_sos[] = { 0xFF, 0xDA, 0x00, 0x0E, 4, 0, 0, 1, 0, 2, 0, 3, 0, 0, 63, 0 };
    struct Span { const uint8_t* p; size_t n; };
    const Span hdrs[] = {
        { hdr_dqt, sizeof(hdr_dqt) }, { quant_zig, 64 }, { hdr_sof, sizeof(hdr_sof) },
        { kStdDcBits, 16 }, { kStdDcVal, 12 }, { &ac_tag, 1 },
        { kStdAcBits, 16 }, { kStdAcVal, 162 }, { hdr_sos, sizeof(hdr_sos) }
    };
    for (const auto& s : hdrs) output.append(reinterpret_cast<const char*>(s.p), s.n);

    uint32_t bit_buf = 0;
    int bit_cnt = 0;
    auto emit_bits = [&](uint16_t bits, int len) {
        bit_buf = (bit_buf << len) | (bits & ((1u << len) - 1));
        bit_cnt += len;
        while (bit_cnt >= 8) {
            bit_cnt -= 8;
            const uint8_t b = static_cast<uint8_t>((bit_buf >> bit_cnt) & 0xFF);
            put_u8(b);
            if (b == 0xFF) put_u8(0x00);
        }
    };
    auto emit_coef = [&](int val, int max_bits, int run, const uint16_t* codes, const uint8_t* lens) {
        int mag = val < 0 ? -val : val, s = 0;
        while (mag) { ++s; mag >>= 1; }
        if (s > max_bits) s = max_bits;
        const uint8_t sym = static_cast<uint8_t>((run << 4) | s);
        emit_bits(codes[sym], lens[sym]);
        if (s > 0) emit_bits(static_cast<uint16_t>(val < 0 ? (val - 1) : val), s);
    };

    const uint8_t* src = AsU8(input);
    int16_t dc_pred[4]{};
    const uint32_t mcus_x = (width + 7) / 8, mcus_y = (height + 7) / 8;
    for (uint32_t my = 0; my < mcus_y; ++my) {
        for (uint32_t mx = 0; mx < mcus_x; ++mx) {
            for (int c = 0; c < 4; ++c) {
                float shifted[64], dct[64];
                for (int by = 0; by < 8; ++by) {
                    const uint32_t iy = (std::min)(my * 8 + by, height - 1);
                    for (int bx = 0; bx < 8; ++bx) {
                        const uint32_t ix = (std::min)(mx * 8 + bx, width - 1);
                        shifted[by * 8 + bx] = static_cast<float>(src[(iy * width + ix) * 4 + c]) - 128.0f;
                    }
                }
                Dct2D<false>(shifted, dct);
                int16_t zz[64];
                for (int k = 0; k < 64; ++k) {
                    const int idx = kUnZigZag[k];
                    const float sum = dct[idx], q = static_cast<float>(quant[idx]);
                    zz[k] = static_cast<int16_t>(
                        (sum >= 0.0f) ? static_cast<int>((sum + 0.5f * q) / q) : -static_cast<int>((-sum + 0.5f * q) / q));
                }
                const int diff = jfix::ClampJpegDcDiff(zz[0] - dc_pred[c]);
                dc_pred[c] = static_cast<int16_t>(dc_pred[c] + diff);
                emit_coef(diff, 11, 0, dc_code, dc_len);
                int r = 0;
                for (int k = 1; k < 64; ++k) {
                    const int ac = jfix::ClampJpegAcCoef(zz[k]);
                    if (ac == 0) { ++r; continue; }
                    while (r >= 16) { emit_bits(ac_code[0xF0], ac_len[0xF0]); r -= 16; }
                    emit_coef(ac, 10, r, ac_code, ac_len);
                    r = 0;
                }
                if (r > 0) emit_bits(ac_code[0x00], ac_len[0x00]);
            }
        }
    }
    if (bit_cnt > 0) emit_bits(static_cast<uint16_t>((1u << (8 - bit_cnt)) - 1), 8 - bit_cnt);
    put_u8(0xFF);
    put_u8(0xD9);
    return true;
}

#pragma pack(push, 1)
struct BlpHeader {
    uint32_t magic, compression, alpha_bits, width, height, picture_type, has_mipmaps;
    uint32_t mipmap_offset[16], mipmap_size[16];
};
#pragma pack(pop)

static bool blp_read(const std::string& input, std::string& output, uint32_t* out_w, uint32_t* out_h) {
    auto in_bounds = [&](size_t off, size_t len) { return off <= input.size() && len <= input.size() - off; };
    if (input.size() < sizeof(BlpHeader)) return false;
    BlpHeader hdr;
    memcpy(&hdr, input.data(), sizeof(BlpHeader));
    if (hdr.magic != 0x31504C42u || hdr.width == 0 || hdr.height == 0 ||
        hdr.width > 4096 || hdr.height > 4096) return false;

    if (hdr.compression == 0u) {
        const size_t jhdr_off = sizeof(BlpHeader) + 4;
        if (jhdr_off > input.size()) return false;
        const uint32_t jhdr_sz = *reinterpret_cast<const uint32_t*>(input.data() + sizeof(BlpHeader));
        if (!in_bounds(jhdr_off, jhdr_sz) || !in_bounds(hdr.mipmap_offset[0], hdr.mipmap_size[0]) ||
            hdr.mipmap_size[0] > SIZE_MAX - jhdr_sz) return false;
        std::string jbuf(static_cast<size_t>(jhdr_sz) + hdr.mipmap_size[0], '\0');
        if (!jbuf.empty()) {
            memcpy(&jbuf[0], input.data() + jhdr_off, jhdr_sz);
            memcpy(&jbuf[jhdr_sz], input.data() + hdr.mipmap_offset[0], hdr.mipmap_size[0]);
        }
        uint32_t jw = 0, jh = 0;
        if (!jpeg_read(jbuf, output, &jw, &jh) || jw != hdr.width || jh != hdr.height) return false;
    } else if (hdr.compression == 1u) {
        const size_t n = static_cast<size_t>(hdr.width) * hdr.height;
        if (!in_bounds(sizeof(BlpHeader), 1024u) || !in_bounds(hdr.mipmap_offset[0], n)) return false;
        const uint32_t* pal = reinterpret_cast<const uint32_t*>(input.data() + sizeof(BlpHeader));
        const uint8_t* idx = AsU8(input) + hdr.mipmap_offset[0];
        output.resize(n * 4);
        uint32_t* dst = reinterpret_cast<uint32_t*>(&output[0]);

        if (hdr.picture_type == 3u || hdr.picture_type == 4u) {
            const size_t ab = (hdr.alpha_bits == 1u) ? ((n + 7u) / 8u)
                            : (hdr.alpha_bits == 4u) ? ((n + 1u) / 2u)
                            : (hdr.alpha_bits == 8u) ? n : 0u;
            if ((hdr.alpha_bits != 0u && ab == 0u) || !in_bounds(hdr.mipmap_offset[0], n + ab)) return false;
            const uint8_t* alp = idx + n;
            uint8_t* dst_b = reinterpret_cast<uint8_t*>(dst);
            for (size_t i = 0; i < n; ++i) {
                dst[i] = pal[idx[i]];
                dst_b[i * 4 + 3] = (hdr.alpha_bits == 1u) ? (((alp[i >> 3] >> (i & 7u)) & 1u) ? 0xFFu : 0x00u)
                    : (hdr.alpha_bits == 4u) ? static_cast<uint8_t>(((i & 1u) ? (alp[i >> 1] >> 4) : (alp[i >> 1] & 0x0Fu)) * 0x11u)
                    : (hdr.alpha_bits == 8u) ? alp[i] : 0xFFu;
            }
        } else if (hdr.picture_type == 5u) {
            for (size_t i = 0; i < n; ++i) {
                const uint32_t c = pal[idx[i]];
                dst[i] = (c & 0x00FFFFFFu) | (static_cast<uint32_t>(static_cast<uint8_t>(~(c >> 24))) << 24);
            }
        } else return false;
    } else return false;
    if (out_w) *out_w = hdr.width;
    if (out_h) *out_h = hdr.height;
    return true;
}

static bool blp_write(const std::string& input, std::string& output, uint32_t width, uint32_t height, int quality) {
    if (width == 0 || height == 0 || width > 4096 || height > 4096) return false;
    const size_t base_bytes = static_cast<size_t>(width) * height * 4;
    if (input.size() < base_bytes) return false;
    BlpHeader hdr{ 0x31504C42u, 0, 8, width, height, 4, 1, {}, {} };
    int num_mips = 0;
    for (uint32_t d = (std::max)(width, height); d >= 1 && num_mips < 16; d >>= 1) ++num_mips;
    if (num_mips < 1) return false;

    std::vector<std::string> mip_jpegs(num_mips);
    uint32_t pw = width, ph = height, cw = width, ch = height, cur_offset = sizeof(BlpHeader) + 8;
    std::string cur_img(input.data(), base_bytes);
    for (int i = 0; i < num_mips; ++i) {
        if (i >= 1) {
            std::string next_img(static_cast<size_t>(cw) * ch * 4, '\0');
            const uint8_t* src = AsU8(cur_img);
            uint8_t* dst = AsU8(next_img);
            auto px = [&](uint32_t y, uint32_t x) { return src + (static_cast<size_t>(y) * pw + x) * 4; };
            for (uint32_t y = 0; y < ch; ++y) {
                const uint32_t sy0 = (std::min)(y * 2, ph - 1), sy1 = (std::min)(sy0 + 1, ph - 1);
                for (uint32_t x = 0; x < cw; ++x) {
                    const uint32_t sx0 = (std::min)(x * 2, pw - 1), sx1 = (std::min)(sx0 + 1, pw - 1);
                    const uint8_t *p0 = px(sy0, sx0), *p1 = px(sy0, sx1), *p2 = px(sy1, sx0), *p3 = px(sy1, sx1);
                    uint8_t* o = dst + (static_cast<size_t>(y) * cw + x) * 4;
                    for (int c = 0; c < 4; ++c) o[c] = static_cast<uint8_t>((static_cast<uint32_t>(p0[c]) + p1[c] + p2[c] + p3[c] + 2u) >> 2);
                }
            }
            cur_img = std::move(next_img);
            pw = cw; ph = ch;
        }
        if (!jpeg_write(cur_img, mip_jpegs[i], cw, ch, quality) || mip_jpegs[i].size() <= 4) return false;
        hdr.mipmap_offset[i] = cur_offset;
        hdr.mipmap_size[i] = static_cast<uint32_t>(mip_jpegs[i].size() - 4);
        cur_offset += hdr.mipmap_size[i];
        cw = (std::max)(cw / 2, 1u); ch = (std::max)(ch / 2, 1u);
    }

    output.clear();
    output.reserve(cur_offset);
    output.append(reinterpret_cast<const char*>(&hdr), sizeof(BlpHeader));
    const uint32_t jhdr_sz = 4;
    output.append(reinterpret_cast<const char*>(&jhdr_sz), 4);
    output.append(mip_jpegs[0].data(), 4);
    for (int i = 0; i < num_mips; ++i) output.append(mip_jpegs[i].data() + 4, hdr.mipmap_size[i]);
    return true;
}

} // namespace blp_jpeg

struct PathLess {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept {
        const size_t n = (std::min)(a.size(), b.size());
        for (size_t i = 0; i < n; ++i) {
            const unsigned char ca = static_cast<unsigned char>(jfix::NormIconChar(a[i]));
            const unsigned char cb = static_cast<unsigned char>(jfix::NormIconChar(b[i]));
            if (ca != cb) return ca < cb;
        }
        return a.size() < b.size();
    }
};

struct ButtonIconEntry { int type; std::string path1, path2; };

static std::mutex g_icon_mutex;
static std::map<std::string, ButtonIconEntry, PathLess> g_icon_map;
static jfix::BoundedButtonIconCache g_icon_blp_cache(jfix::kMaxCachedSynthIcons);
static uint64_t g_icon_map_epoch = 1u;
static std::atomic<uint32_t> g_icon_count{ 0 };
static std::atomic<bool> g_icon_has_non_blp{ false };
static std::atomic<uintptr_t> RealStormSFileLoadFile{ 0 }, RealStormSFileLoadFileEx{ 0 };
static std::atomic<uintptr_t> RealStormSFileHasFile{ 0 }, RealStormSFileHasFileEx{ 0 };

static bool IsBlpExtension(const char* filename) noexcept {
    if (!filename) return false;
    const size_t len = strlen(filename);
    if (len < 4u) return false;
    const char* ext = filename + len - 4u;
    return ext[0] == '.' && ((ext[1] | 0x20) == 'b') &&
           ((ext[2] | 0x20) == 'l') && ((ext[3] | 0x20) == 'p');
}

static bool MayHaveRegisteredIcon(const char* filename) noexcept {
    if (!filename || !*filename) return false;
    if (g_icon_count.load(std::memory_order_acquire) == 0u) return false;
    return LoadAcq(g_icon_has_non_blp) || IsBlpExtension(filename);
}

static void HookStormOrdinalIat(
    HMODULE hGame, WORD ordinal, std::atomic<uintptr_t>& real_slot, uintptr_t fake_fn) {
    if (!hGame || !fake_fn) return;
    uintptr_t cur = wc3_common::PeekModuleOrdinalIat(hGame, "Storm.dll", ordinal);
    if (!cur) {
        if (HMODULE hStorm = GetModuleHandleW(L"Storm.dll")) {
            cur = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(ordinal)));
        }
    }
    if (cur && cur != fake_fn) StoreRel(real_slot, cur);
    const uintptr_t prev = hook::iat(hGame, "Storm.dll", MAKEINTRESOURCEA(ordinal), fake_fn);
    if (prev && prev != fake_fn) StoreRel(real_slot, prev);
}

static void StormFreeBuf(const void* ptr) {
    static std::atomic<uintptr_t> s_free{ 0 };
    if (const uintptr_t fn = ResolveStormOrdinalCached(s_free, MAKEINTRESOURCEA(280)); fn && ptr) CallStd<BOOL>(fn, ptr);
}

static bool ReadBlp64x64(const std::string& blp, std::string& out_img) {
    uint32_t w = 0, h = 0;
    return blp_jpeg::blp_read(blp, out_img, &w, &h) && w == 64u && h == 64u;
}

template <typename ProcessFn>
static bool TransformBlp64x64(const std::string& src_blp, std::string& out_blp, ProcessFn&& fn) {
    std::string img, out(0x4000, '\0');
    if (!ReadBlp64x64(src_blp, img)) return false;
    if (!fn(AsU8(img), AsU8(out))) return false;
    return blp_jpeg::blp_write(out, out_blp, 64, 64, 0x5F);
}

static uint8_t BlendAlpha(int a, int b) noexcept { return blp_jpeg::clamp_u8(255 - ((255 - a) * (255 - b)) / 255); }

static bool BlendImages64x64(const std::string& base_blp, const std::string& overlay_blp, std::string& out_blp) {
    std::string img2;
    if (!ReadBlp64x64(overlay_blp, img2)) return false;
    const uint8_t* p2 = AsU8(img2);
    return TransformBlp64x64(base_blp, out_blp, [p2](const uint8_t* p1, uint8_t* dst) {
        for (size_t i = 0; i < 0x4000; i += 4) {
            const int a1 = p1[i + 3];
            for (int c = 0; c < 3; ++c) dst[i + c] = blp_jpeg::clamp_u8(((255 - a1) * p2[i + c] + a1 * p1[i + c]) / 255);
            dst[i + 3] = BlendAlpha(p2[i + 3], a1);
        }
        return true;
    });
}

static bool DarkenImage64x64(const std::string& src_blp, std::string& out_blp) {
    const uint8_t* border = GetDisabledBorderPixels();
    if (!border) return false;
    return TransformBlp64x64(src_blp, out_blp, [border](const uint8_t* p, uint8_t* dst) {
        bool bright = false;
        for (size_t i = 0; i < 0x4000; i += 4) {
            const int ba = border[i + 3];
            for (int c = 0; c < 3; ++c) {
                const uint8_t cv = blp_jpeg::clamp_u8(((255 - ba) * p[i + c] + border[i + c]) / 510);
                dst[i + c] = cv;
                if (cv > 0x3F) bright = true;
            }
            dst[i + 3] = BlendAlpha(p[i + 3], ba);
        }
        if (!bright) {
            for (size_t i = 0; i < 0x4000; i += 4)
                for (int c = 0; c < 3; ++c) dst[i + c] = static_cast<uint8_t>(dst[i + c] * 2);
        }
        return true;
    });
}

static bool TryLookupIconEntryAndCache(
    const char* filename, ButtonIconEntry& out_entry,
    uint64_t* out_epoch = nullptr, std::string* out_key = nullptr,
    std::string* out_blp = nullptr, bool* out_hit = nullptr,
    bool skip_type0 = false, bool* out_was_type0 = nullptr) {
    if (out_hit) *out_hit = false;
    if (!MayHaveRegisteredIcon(filename)) return false;
    MutexLock lock(g_icon_mutex);
    const auto it = g_icon_map.find(std::string_view(filename));
    if (it == g_icon_map.end()) return false;
    out_entry = it->second;
    if (out_was_type0) *out_was_type0 = (out_entry.type == 0);
    if (out_entry.type == 0 && skip_type0) return false;
    if (out_epoch && out_key && out_blp && out_hit) {
        *out_epoch = g_icon_map_epoch;
        *out_key = jfix::MakeIconSynthCacheKey(out_entry.type, filename, out_entry.path1, out_entry.path2);
        *out_hit = g_icon_blp_cache.TryGet(*out_key, *out_blp);
    }
    return true;
}

static void StoreSynthesizedButtonIcon(
    uint64_t epoch, const std::string& key, const char* filename,
    const ButtonIconEntry& e, const std::string& blp) {
    if (!filename || key.empty() || blp.empty()) return;
    MutexLock lock(g_icon_mutex);
    if (g_icon_map_epoch == epoch) g_icon_blp_cache.Put(key, filename, e.path1, e.path2, blp);
}

static void ClearButtonIconSynthCache() {
    MutexLock lock(g_icon_mutex);
    g_icon_blp_cache.Clear();
    ++g_icon_map_epoch;
}

static bool ReadMpqFileToStringRaw(const char* filename, std::string& out_buf) {
    const uintptr_t fn = LoadAcq(RealStormSFileLoadFile);
    const void* ptr = nullptr;
    uint32_t sz = 0;
    if (!fn || !CallStd<BOOL>(fn, filename, &ptr, &sz, 0u, static_cast<OVERLAPPED*>(nullptr)) || !ptr) {
        return false;
    }
    out_buf.assign(static_cast<const char*>(ptr), sz);
    StormFreeBuf(ptr);
    return true;
}

static bool ReadMpqFileToString(const char* filename, std::string& out_buf, int depth = 0);

static bool ResolveOrSynthesizeEntry(
    const char* filename, int next_depth, bool skip_type0, bool* out_was_type0, std::string& out_blp) {
    ButtonIconEntry entry;
    uint64_t epoch = 0u;
    std::string key, cached;
    bool hit = false;
    if (!TryLookupIconEntryAndCache(filename, entry, &epoch, &key, &cached, &hit, skip_type0, out_was_type0)) return false;
    if (hit) { out_blp = std::move(cached); return true; }
    bool ok = false;
    if (entry.type == 0) {
        std::string src;
        ok = ReadMpqFileToString(entry.path1.c_str(), src, next_depth) && DarkenImage64x64(src, out_blp);
    } else if (entry.type == 1) {
        std::string b1, b2;
        ok = ReadMpqFileToString(entry.path1.c_str(), b1, next_depth) &&
             ReadMpqFileToString(entry.path2.c_str(), b2, next_depth) &&
             BlendImages64x64(b1, b2, out_blp);
    }
    if (ok) StoreSynthesizedButtonIcon(epoch, key, filename, entry, out_blp);
    return ok;
}

static bool ReadMpqFileToString(const char* filename, std::string& out_buf, int depth) {
    if (!filename || !*filename) return false;
    if (depth < jfix::kMaxIconResolveDepth) {
        ButtonIconEntry probe;
        if (TryLookupIconEntryAndCache(filename, probe)) {
            if (probe.type == 0 && ReadMpqFileToStringRaw(filename, out_buf)) return true;
            if (ResolveOrSynthesizeEntry(filename, depth + 1, false, nullptr, out_buf)) return true;
            if (probe.type == 0) return false;
        }
    }
    return ReadMpqFileToStringRaw(filename, out_buf);
}

static BOOL CopyBlpToStormBuffer(
    const std::string& blp, BOOL free_existing, const void** buf,
    uint32_t* sz, uint32_t rsv, OVERLAPPED* ov) {
    const uint64_t total_sz = static_cast<uint64_t>(blp.size()) + rsv;
    if (total_sz > 0x7FFFFFFFull) return FALSE;
    void* mem = StormMemAlloc(static_cast<uint32_t>(total_sz));
    if (!mem) return FALSE;
    if (free_existing && *buf) StormFreeBuf(*buf);
    memcpy(mem, blp.data(), blp.size());
    if (rsv > 0) memset(static_cast<uint8_t*>(mem) + blp.size(), 0, rsv);
    *buf = mem;
    if (sz) *sz = static_cast<uint32_t>(blp.size());
    if (ov && ov->hEvent) SetEvent(ov->hEvent);
    return TRUE;
}

static BOOL SynthesizeButtonIconIfRegistered(
    BOOL base_ok, const char* filename, const void** buf, uint32_t* sz, uint32_t rsv, OVERLAPPED* ov) {
    if (!buf || !MayHaveRegisteredIcon(filename)) return base_ok;
    try {
        std::string out_blp;
        bool was_type0 = false;
        if (ResolveOrSynthesizeEntry(filename, 1, base_ok != FALSE, &was_type0, out_blp) &&
            CopyBlpToStormBuffer(out_blp, was_type0 ? FALSE : base_ok, buf, sz, rsv, ov)) return TRUE;
    } catch (...) {}
    return base_ok;
}

static BOOL __stdcall FakeSFileLoadFile(
    const char* f, const void** b, uint32_t* sz, uint32_t r, OVERLAPPED* ov) {
    const uintptr_t fn = LoadAcq(RealStormSFileLoadFile);
    const BOOL ok = fn ? CallStd<BOOL>(fn, f, b, sz, r, ov) : FALSE;
    return SynthesizeButtonIconIfRegistered(ok, f, b, sz, r, ov);
}

static BOOL __stdcall FakeSFileLoadFileEx(
    HANDLE mpq, const char* f, const void** b, uint32_t* sz, uint32_t r, uint32_t sc, OVERLAPPED* ov) {
    const uintptr_t fn = LoadAcq(RealStormSFileLoadFileEx);
    const BOOL ok = fn ? CallStd<BOOL>(fn, mpq, f, b, sz, r, sc, ov) : FALSE;
    return mpq ? ok : SynthesizeButtonIconIfRegistered(ok, f, b, sz, r, ov);
}

static bool HasRegisteredButtonIcon(const char* filename, int depth = 0) noexcept {
    if (depth > jfix::kMaxIconResolveDepth || !MayHaveRegisteredIcon(filename)) return false;
    try {
        ButtonIconEntry entry;
        const uintptr_t real_has = LoadAcq(RealStormSFileHasFile);
        if (!real_has || !TryLookupIconEntryAndCache(filename, entry)) return false;
        auto has_src = [&](const std::string& p) -> bool {
            return CallStd<BOOL>(real_has, p.c_str()) != FALSE ||
                   (depth < jfix::kMaxIconResolveDepth && HasRegisteredButtonIcon(p.c_str(), depth + 1));
        };
        if (entry.type == 0) return has_src(entry.path1);
        return entry.type == 1 && has_src(entry.path1) && has_src(entry.path2);
    } catch (...) { return false; }
}

static BOOL __stdcall FakeSFileHasFile(const char* f) {
    const uintptr_t fn = LoadAcq(RealStormSFileHasFile);
    return ((fn && CallStd<BOOL>(fn, f)) || HasRegisteredButtonIcon(f)) ? TRUE : FALSE;
}

static BOOL __stdcall FakeSFileHasFileEx(HANDLE mpq, const char* f, uint32_t flags) {
    const uintptr_t fn = LoadAcq(RealStormSFileHasFileEx);
    return ((fn && CallStd<BOOL>(fn, mpq, f, flags)) || (!mpq && HasRegisteredButtonIcon(f))) ? TRUE : FALSE;
}

static void RegisterButtonIconEntry(const std::string& target, ButtonIconEntry entry) {
    MutexLock lock(g_icon_mutex);
    if (!IsBlpExtension(target.c_str())) StoreRel(g_icon_has_non_blp, true);
    g_icon_map[target] = std::move(entry);
    g_icon_blp_cache.InvalidatePath(target);
    ++g_icon_map_epoch;
    StoreRel(g_icon_count, static_cast<uint32_t>(g_icon_map.size()));
}

static void __cdecl EXDclareButtonIcon(uint32_t path_h) {
    const char* s = TryReadJassStr(path_h);
    if (!s) return;
    std::string icon_path(s);
    const size_t pos = icon_path.find_last_of("\\/");
    std::string fname = (pos == std::string::npos) ? icon_path : icon_path.substr(pos + 1);
    const bool is_pas = (fname.size() >= 3 && _strnicmp(fname.c_str(), "PAS", 3) == 0);
    fname = is_pas ? ("DISPAS" + fname.substr(3)) : ("DIS" + fname);
    RegisterButtonIconEntry("ReplaceableTextures\\CommandButtonsDisabled\\" + fname, { 0, std::move(icon_path), {} });
}

static uint32_t __cdecl EXBlendButtonIcon(uint32_t b_h, uint32_t o_h, uint32_t t_h) {
    const char *s1 = TryReadJassStr(b_h), *s2 = TryReadJassStr(o_h), *s3 = TryReadJassStr(t_h);
    if (!s1 || !s2 || !s3) return 0;
    RegisterButtonIconEntry(s3, { 1, s2, s1 });
    return 1;
}

static void __cdecl OnButtonIconGameReset(uintptr_t, void*) {
    MutexLock lock(g_icon_mutex);
    g_icon_map.clear();
    g_icon_blp_cache.Clear();
    ++g_icon_map_epoch;
    StoreRel(g_icon_count, 0u);
    StoreRel(g_icon_has_non_blp, false);
}

static void InitializeButtonIcon() {
    HMODULE hGame = GetModuleHandleW(L"Game.dll");
    virtual_mpq::initialize(hGame, false);
    HookStormOrdinalIat(hGame, 279, RealStormSFileLoadFile, FnAddr(&FakeSFileLoadFile));
    HookStormOrdinalIat(hGame, 281, RealStormSFileLoadFileEx, FnAddr(&FakeSFileLoadFileEx));
    HookStormOrdinalIat(hGame, 288, RealStormSFileHasFile, FnAddr(&FakeSFileHasFile));
    HookStormOrdinalIat(hGame, 289, RealStormSFileHasFileEx, FnAddr(&FakeSFileHasFileEx));
    ydbase_register_game_reset_cb(&OnButtonIconGameReset, nullptr);
}

// ============================================================================
// 7. Effect
// ============================================================================
static std::atomic<uintptr_t> g_sprite_uber_vtbl{ 0 }, g_sprite_mini_vtbl{ 0 };

static jfix::EffectSpriteKind ClassifyEffectSpriteNode(uintptr_t node) noexcept {
    using Kind = jfix::EffectSpriteKind;
    uintptr_t vtbl = 0;
    if (node < 0x10000u || !jfix::SafeReadPtr(node, vtbl) || vtbl < 0x10000u) return Kind::Unknown;
    struct Slot { Kind kind; std::atomic<uintptr_t>* cache; const char* rtti; };
    const Slot slots[2] = {
        { Kind::Uber, &g_sprite_uber_vtbl, ".?AVCSpriteUber_@@" },
        { Kind::Mini, &g_sprite_mini_vtbl, ".?AVCSpriteMini_@@" }
    };
    for (const auto& sl : slots) {
        if (const uintptr_t c = LoadAcq(*sl.cache); c != 0u && vtbl == c) return sl.kind;
    }
    war3_searcher& s = get_war3_searcher();
    char type_name[128]{};
    const bool has_name = jfix::GetMsvcRttiTypeName(node, type_name, sizeof(type_name), s.m_rdata_beg, s.m_rdata_end);
    const Kind direct = has_name ? jfix::ClassifySpriteTypeName(type_name) : Kind::Unknown;
    for (const auto& sl : slots) {
        if (sl.kind == direct || jfix::HasMsvcRttiBaseClass(node, sl.rtti, s.m_rdata_beg, s.m_rdata_end)) {
            StoreRel(*sl.cache, vtbl);
            return sl.kind;
        }
    }
    return Kind::Unknown;
}

static uintptr_t ResolveEffectSprite(uint32_t effect_handle, jfix::EffectSpriteLayout& out_layout) {
    const uintptr_t obj = handle_to_object(effect_handle);
    if (obj < 0x10000u) return 0;
    uintptr_t vtbl = 0u;
    if (!jfix::SafeReadPtr(obj, vtbl) || vtbl < 0x10000u) return 0;
    // Fast O(1) positive cache check across BOTH CEffectImage & CEffectImagePos before walking RTTI
    // (eliminates 15-25 SEH frames + full base-class RTTI walk on every EXSetEffect* for CEffectImagePos!).
    if (!g_rtti_effect_image_cache.Contains(vtbl) && !g_rtti_effect_image_pos_cache.Contains(vtbl)) {
        if (!IsObjectDerivedFromCached(obj, ".?AVCEffectImage@@", g_rtti_effect_image_cache) &&
            !IsObjectDerivedFromCached(obj, ".?AVCEffectImagePos@@", g_rtti_effect_image_pos_cache)) return 0;
    }
    uintptr_t node = 0;
    if (!jfix::SafeReadPtr(obj + 0x28u, node) || node < 0x10000u) return 0;
    return jfix::GetEffectSpriteLayout(ClassifyEffectSpriteNode(node), out_layout) ? node : 0;
}

template <typename Arg>
static void InvokeSpriteSetter(uintptr_t node, uintptr_t vtbl_off, Arg arg) noexcept {
    if (const uintptr_t fn = ResolveSafeVtableFn(node, vtbl_off)) CallThis<void>(fn, node, arg);
}

static void ApplyEffectMatrix(uint32_t effect_handle, const float rhs[9], bool multiply) {
    jfix::EffectSpriteLayout layout{};
    const uintptr_t node = ResolveEffectSprite(effect_handle, layout);
    if (!node) return;
    if (!multiply) { InvokeSpriteSetter<const float*>(node, jfix::kSpriteSetMatrixVtblOffset, rhs); return; }
    float cur[9], mat[9];
    memcpy(cur, reinterpret_cast<const float*>(node + layout.matrix_offset), sizeof(cur));
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            mat[r * 3 + c] = cur[r * 3] * rhs[c] + cur[r * 3 + 1] * rhs[3 + c] + cur[r * 3 + 2] * rhs[6 + c];
    InvokeSpriteSetter<const float*>(node, jfix::kSpriteSetMatrixVtblOffset, mat);
}

template <int Axis>
static void __cdecl EXEffectMatRotateAxis(uint32_t effect_handle, uint32_t* angle_ptr) {
    if (!angle_ptr) return;
    const float deg = jass::from_real(*angle_ptr);
    if (!std::isfinite(deg)) return;
    const float rad = static_cast<float>(static_cast<double>(deg) * jfix::kPi / 180.0);
    const float c = cosf(rad), s = sinf(rad);
    float rot[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if constexpr (Axis == 0) { rot[4] = c; rot[5] = s; rot[7] = -s; rot[8] = c; }
    else if constexpr (Axis == 1) { rot[0] = c; rot[2] = -s; rot[6] = s; rot[8] = c; }
    else { rot[0] = c; rot[1] = s; rot[3] = -s; rot[4] = c; }
    ApplyEffectMatrix(effect_handle, rot, true);
}

static void __cdecl EXEffectMatReset(uint32_t effect_handle) {
    static constexpr float kId[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    ApplyEffectMatrix(effect_handle, kId, false);
}

static void __cdecl EXEffectMatScale(uint32_t h, uint32_t* xp, uint32_t* yp, uint32_t* zp) {
    if (!xp || !yp || !zp) return;
    const float sx = jass::from_real(*xp), sy = jass::from_real(*yp), sz = jass::from_real(*zp);
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz)) return;
    const float sc[9] = { sx, 0, 0, 0, sy, 0, 0, 0, sz };
    ApplyEffectMatrix(h, sc, true);
}

template <int Field>
static uint32_t __cdecl EXGetEffectProp(uint32_t h) {
    jfix::EffectSpriteLayout layout{};
    const uintptr_t node = ResolveEffectSprite(h, layout);
    if (!node) return 0;
    const size_t off = (Field < 0) ? layout.scale_offset : (layout.pos_offset + static_cast<size_t>(Field) * 4u);
    return jass::to_real(MemAt<float>(node + off));
}

template <uintptr_t VtblOff>
static void __cdecl EXSetEffectProp(uint32_t h, uint32_t* vp) {
    if (!vp) return;
    jfix::EffectSpriteLayout layout{};
    const uintptr_t node = ResolveEffectSprite(h, layout);
    const float v = jass::from_real(*vp);
    if (node && std::isfinite(v)) InvokeSpriteSetter<float>(node, VtblOff, v);
}

static void UpdateEffectPos(uint32_t h, uint32_t* xp, uint32_t* yp, uint32_t* zp) {
    jfix::EffectSpriteLayout layout{};
    const uintptr_t node = ResolveEffectSprite(h, layout);
    if (!node) return;
    float pos[3];
    memcpy(pos, reinterpret_cast<const float*>(node + layout.pos_offset), sizeof(pos));
    uint32_t* ptrs[3] = { xp, yp, zp };
    for (int i = 0; i < 3; ++i) {
        if (!ptrs[i]) continue;
        const float v = jass::from_real(*ptrs[i]);
        if (!std::isfinite(v)) return;
        pos[i] = v;
    }
    InvokeSpriteSetter<const float*>(node, jfix::kSpriteSetPosVtblOffset, pos);
}

static void __cdecl EXSetEffectXY(uint32_t h, uint32_t* x, uint32_t* y) { if (x && y) UpdateEffectPos(h, x, y, nullptr); }
static void __cdecl EXSetEffectZ(uint32_t h, uint32_t* z) { if (z) UpdateEffectPos(h, nullptr, nullptr, z); }

// ============================================================================
// 8. HookCode & Exports
// ============================================================================
static uint32_t __cdecl DontUse() {
    printf("Do not use it directly. Use the jass.code package via Lua.\n");
    return 0;
}

static void RegisterAllJapiFunctions() {
    struct JapiReg { uintptr_t fn; const char* name; const char* sig; };
    #define JREG(fn, sig) { FnAddr(fn), #fn, sig }
    static const JapiReg kRegs[] = {
        JREG(EXGetUnitString, "(II)S"), JREG(EXSetUnitString, "(IIS)B"),
        { FnAddr(EXGetUnitPod<float>), "EXGetUnitReal", "(II)R" },
        { FnAddr(EXSetUnitPod<uint32_t*>), "EXSetUnitReal", "(IIR)B" },
        { FnAddr(EXGetUnitPod<uint32_t>), "EXGetUnitInteger", "(II)I" },
        { FnAddr(EXSetUnitPod<uint32_t>), "EXSetUnitInteger", "(III)B" },
        JREG(EXGetUnitArrayString, "(III)S"), JREG(EXSetUnitArrayString, "(IIIS)B"),
        JREG(EXPauseUnit, "(Hunit;B)V"), JREG(EXSetUnitCollisionType, "(BHunit;I)V"),
        JREG(EXSetUnitMoveType, "(Hunit;I)V"), JREG(EXSetUnitFacing, "(Hunit;R)V"),
        JREG(EXGetUnitAbility, "(Hunit;I)Hability;"),
        JREG(EXGetUnitAbilityByIndex, "(Hunit;I)Hability;"),
        JREG(EXGetAbilityId, "(Hability;)I"),
        JREG(EXGetAbilityState, "(Hability;I)R"), JREG(EXSetAbilityState, "(Hability;IR)B"),
        JREG(EXGetAbilityDataReal, "(Hability;II)R"), JREG(EXSetAbilityDataReal, "(Hability;IIR)B"),
        JREG(EXGetAbilityDataInteger, "(Hability;II)I"), JREG(EXSetAbilityDataInteger, "(Hability;III)B"),
        { FnAddr(EXGetAbilStrImpl<GetAbilityUIDefFromHandle>), "EXGetAbilityDataString", "(Hability;II)S" },
        { FnAddr(EXSetAbilStrImpl<GetAbilityUIDefFromHandle>), "EXSetAbilityDataString", "(Hability;IIS)B" },
        JREG(EXSetAbilityAEmeDataA, "(Hability;I)B"),
        { FnAddr(EXGetAbilStrImpl<GetAbilityUIDefById>), "EXGetAbilityString", "(III)S" },
        { FnAddr(EXSetAbilStrImpl<GetAbilityUIDefById>), "EXSetAbilityString", "(IIIS)B" },
        JREG(EXGetBuffDataString, "(II)S"), JREG(EXSetBuffDataString, "(IIS)B"),
        JREG(EXGetItemDataString, "(II)S"), JREG(EXSetItemDataString, "(IIS)B"),
        JREG(EXGetEventDamageData, "(I)I"), JREG(EXSetEventDamage, "(R)B"),
        JREG(EXDisplayChat, "(Hplayer;IS)V"),
        JREG(EXDclareButtonIcon, "(S)V"), JREG(EXBlendButtonIcon, "(SSS)B"),
        JREG(EXSetEffectXY, "(Heffect;RR)V"), JREG(EXSetEffectZ, "(Heffect;R)V"),
        { FnAddr(EXGetEffectProp<0>), "EXGetEffectX", "(Heffect;)R" },
        { FnAddr(EXGetEffectProp<1>), "EXGetEffectY", "(Heffect;)R" },
        { FnAddr(EXGetEffectProp<2>), "EXGetEffectZ", "(Heffect;)R" },
        { FnAddr(EXSetEffectProp<jfix::kSpriteSetScaleVtblOffset>), "EXSetEffectSize", "(Heffect;R)V" },
        { FnAddr(EXGetEffectProp<-1>), "EXGetEffectSize", "(Heffect;)R" },
        { FnAddr(EXEffectMatRotateAxis<0>), "EXEffectMatRotateX", "(Heffect;R)V" },
        { FnAddr(EXEffectMatRotateAxis<1>), "EXEffectMatRotateY", "(Heffect;R)V" },
        { FnAddr(EXEffectMatRotateAxis<2>), "EXEffectMatRotateZ", "(Heffect;R)V" },
        JREG(EXEffectMatScale, "(Heffect;RRR)V"), JREG(EXEffectMatReset, "(Heffect;)V"),
        { FnAddr(EXSetEffectProp<jfix::kSpriteSetSpeedVtblOffset>), "EXSetEffectSpeed", "(Heffect;R)V" },
        { FnAddr(DontUse), "KKHookCodeInteger", "(IRRRRR)I" },
        { FnAddr(DontUse), "KKHookCodeReal", "(IRRRRR)R" },
        { FnAddr(DontUse), "KKHookCodeBoolean", "(IRRRRR)B" },
        { FnAddr(DontUse), "KKHookCodeString", "(IRRRRR)S" },
        { FnAddr(DontUse), "KKHookCodeHandle", "(IRRRRR)Hhandle;" },
        { FnAddr(DontUse), "KKHookCodeCode", "(IRRRRR)C" },
        { FnAddr(DontUse), "KKHookCodeVoid", "(IRRRRR)V" },
    };
    #undef JREG
    for (const auto& r : kRegs) jass::japi_add(r.fn, r.name, r.sig);
}

static void __cdecl OnCoreGameReset(uintptr_t, void*) {
    FlushTrackedStormMemory(false);
    {
        AcquireSRWLockExclusive(&g_ability_srw);
        g_ability_table.clear();
        g_ability_id_to_handle.clear();
        ReleaseSRWLockExclusive(&g_ability_srw);
    }
    g_damage_stack.clear();
    g_trigger_vtbl_cache.Clear();
    g_rtti_poscl_cache.Clear();
    g_rtti_ability_spell_cache.Clear();
    g_rtti_ability_morph_cache.Clear();
    g_rtti_effect_image_cache.Clear();
    g_rtti_effect_image_pos_cache.Clear();
    ClearButtonIconSynthCache();
}

extern "C" {

bool __cdecl AddJApi(const char* name, uintptr_t func, const char* def) {
    if (!name || !def) return false;
    ydbase_func_info existing{};
    if (ydbase_jass_lookup_function(YDBASE_FUNC_TABLE_JAPI, name, &existing) && existing.valid) return false;
    return jass::japi_add(func, name, def);
}

void __cdecl Initialize() {
    static std::once_flag s_init_flag;
    std::call_once(s_init_flag, []() {
        HMODULE pinned = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&Initialize), &pinned);
        ydbase_register_game_reset_cb(&OnCoreGameReset, nullptr);
        jass::japi_hook("GetUnitState", &RealGetUnitState, FnAddr(&FakeGetUnitState));
        jass::japi_hook("SetUnitState", &RealSetUnitState, FnAddr(&FakeSetUnitState));
        InitializeEventDamageData();
        InitializeButtonIcon();
        RegisterAllJapiFunctions();
    });
}

const char* __cdecl PluginName() { return "yd_jass_api"; }

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hModule);
    else if (ul_reason_for_call == DLL_PROCESS_DETACH && lpReserved == nullptr) FlushTrackedStormMemory(true);
    return TRUE;
}

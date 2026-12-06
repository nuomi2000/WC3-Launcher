#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

extern "C" {
#include "../../tests/native/third_party/lua53/lua.h"
#include "../../tests/native/third_party/lua53/lualib.h"
#include "../../tests/native/third_party/lua53/lauxlib.h"
}

#include "../common/PeUtils.h"
#include "../common/WinString.h"
#include "../common/YdbaseClient.h"
#include "SlkEngine.h"

namespace base {
namespace storm_s {
class storm {
public:
    static storm& instance() { static storm s; return s; }

    uintptr_t get_proc(uint32_t ord) {
        static constexpr uint32_t kOrds[5] = { 252, 266, 280, 281, 288 };
        int slot = -1;
        for (int i = 0; i < 5; ++i) {
            if (kOrds[i] == ord) { slot = i; if (m_procs[i]) return m_procs[i]; break; }
        }
        if (!m_storm && !(m_storm = GetModuleHandleW(L"Storm.dll")) && !(m_storm = LoadLibraryW(L"Storm.dll"))) return 0;
        const uintptr_t fn = reinterpret_cast<uintptr_t>(GetProcAddress(m_storm, MAKEINTRESOURCEA(ord)));
        if (fn && slot >= 0) m_procs[slot] = fn;
        return fn;
    }

    bool load_file(const char* filename, const void** buffer_ptr, size_t* size_ptr) {
        return load_file(nullptr, filename, buffer_ptr, size_ptr, 0, 0, nullptr);
    }

    bool load_file(HANDLE archive, const char* filename, const void** buffer_ptr, size_t* size_ptr,
                   size_t reserve_size, uint32_t search_scope, OVERLAPPED* overlapped) {
        const uintptr_t fn = get_proc(281); // SFileLoadFileEx
        if (!fn) return false;
        uint32_t sz32 = 0;
        const BOOL ok = reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, const void**, uint32_t*, uint32_t, uint32_t, OVERLAPPED*)>(fn)(
            archive, filename, buffer_ptr, &sz32, static_cast<uint32_t>(reserve_size), search_scope, overlapped);
        if (size_ptr) *size_ptr = sz32;
        return ok != FALSE;
    }

    bool unload_file(const void* buffer) {
        const uintptr_t fn = buffer ? get_proc(280) : 0; // SFileUnloadFile
        return fn && reinterpret_cast<BOOL(__stdcall*)(const void*)>(fn)(buffer) != FALSE;
    }

    bool has_file(const char* filename) {
        const uintptr_t fn = get_proc(288); // SFileHasFile
        return fn && reinterpret_cast<BOOL(__stdcall*)(const char*)>(fn)(filename) != FALSE;
    }

    void close_archive(HANDLE h) {
        if (!h) return;
        if (const uintptr_t fn = get_proc(252)) reinterpret_cast<BOOL(__stdcall*)(HANDLE)>(fn)(h);
    }

private:
    HMODULE m_storm = nullptr;
    uintptr_t m_procs[5] = {};
};
} // namespace storm_s
} // namespace base

namespace {

using namespace base::warcraft3;

// ============================================================================
// Global State, Shared Lua & SEH Micro-Helpers
// ============================================================================

static bool g_allow_dll = false;
static HWND g_hwnd = nullptr;
static lua_State* g_main_L = nullptr;
static std::atomic<DWORD> g_lua_owner_tid{0};
static uintptr_t g_lua_state_epoch = 1;
static uintptr_t g_real_cheat = 0;
static bool g_clearing_lua_state = false;
static std::vector<HANDLE> g_lua_opened_mpqs;

struct RuntimeConfig {
    int version = 2, handle_level = 2, error_handler_ref = LUA_NOREF;
    bool console = false, sleep = false, catch_crash = true;
};
static RuntimeConfig g_runtime;
static std::unique_ptr<slk::ObjectManager> g_slk_manager;

static void console_enable(bool enable);
static void console_printf(const char* fmt, ...);

struct ScopedDepth {
    int& depth;
    explicit ScopedDepth(int& d) noexcept : depth(d) { ++depth; }
    ~ScopedDepth() noexcept { --depth; }
};
struct ScopedFlag {
    bool& flag;
    explicit ScopedFlag(bool& f) noexcept : flag(f) { flag = true; }
    ~ScopedFlag() noexcept { flag = false; }
};

constexpr bool is_valid_ptr(uintptr_t p) noexcept { return p > 0x10000u; }
template <typename T> inline T rd(uintptr_t addr, ptrdiff_t off = 0) noexcept { return *reinterpret_cast<const T*>(addr + off); }
inline uintptr_t rd_chain(uintptr_t p, std::initializer_list<ptrdiff_t> offs) noexcept {
    for (ptrdiff_t off : offs) { if (!is_valid_ptr(p)) return 0u; p = rd<uintptr_t>(p, off); }
    return is_valid_ptr(p) ? p : 0u;
}

static bool jass_vm_ready() noexcept { return !g_clearing_lua_state && get_jass_vm() != nullptr; }
static int noop_cfunc(lua_State*) { return 0; }
static int empty_table_cfunc(lua_State* L) { lua_newtable(L); return 1; }
static int ret_nil(lua_State* L) { lua_pushnil(L); return 1; }
static int ret_bool(lua_State* L, bool b) { lua_pushboolean(L, b ? 1 : 0); return 1; }
static int ret_int(lua_State* L, lua_Integer v) { lua_pushinteger(L, v); return 1; }
static void* l_alloc(void*, void* ptr, size_t, size_t nsize) {
    if (nsize == 0) { std::free(ptr); return nullptr; }
    return std::realloc(ptr, nsize);
}

template <typename T>
static void set_field(lua_State* L, int idx, const char* k, T v) {
    idx = lua_absindex(L, idx);
    if constexpr (std::is_same_v<T, bool>)                    lua_pushboolean(L, v ? 1 : 0);
    else if constexpr (std::is_integral_v<T>)                 lua_pushinteger(L, static_cast<lua_Integer>(v));
    else if constexpr (std::is_floating_point_v<T>)           lua_pushnumber(L, static_cast<lua_Number>(v));
    else if constexpr (std::is_convertible_v<T, const char*>) lua_pushstring(L, v);
    else {
        static_assert(std::is_same_v<T, lua_CFunction>);
        lua_pushcfunction(L, v);
    }
    lua_setfield(L, idx, k);
}

static const char* push_joined_args_line(lua_State* L, int n, size_t* out_len) {
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        size_t slen = 0;
        const char* s = luaL_tolstring(L, i, &slen);
        if (i > 1) luaL_addchar(&b, '\t');
        if (s && slen > 0) luaL_addlstring(&b, s, slen);
        lua_pop(L, 1);
    }
    luaL_addchar(&b, '\n');
    luaL_pushresult(&b);
    return lua_tolstring(L, -1, out_len);
}

static void clear_fields(lua_State* L, int idx, std::initializer_list<const char*> names) {
    idx = lua_absindex(L, idx);
    for (const char* n : names) { lua_pushnil(L); lua_setfield(L, idx, n); }
}

static void replace_upval_int(lua_State* L, int upval_idx, lua_Integer v) {
    lua_pushinteger(L, v);
    lua_replace(L, upval_idx);
}

static bool cache_get(lua_State* L, int tbl_idx, int key_idx, int expect_type = -1) {
    lua_pushvalue(L, key_idx);
    const int t = lua_rawget(L, tbl_idx);
    if (expect_type >= 0 ? (t == expect_type) : (t != LUA_TNIL)) return true;
    lua_pop(L, 1);
    return false;
}

static void cache_put(lua_State* L, int tbl_idx, int key_idx, int val_idx) {
    tbl_idx = lua_absindex(L, tbl_idx);
    key_idx = lua_absindex(L, key_idx);
    val_idx = lua_absindex(L, val_idx);
    lua_pushvalue(L, key_idx);
    lua_pushvalue(L, val_idx);
    lua_rawset(L, tbl_idx);
}

static bool init_locked_metatable(lua_State* L, const char* name, const luaL_Reg* regs = nullptr) {
    const bool created = luaL_newmetatable(L, name) != 0;
    if (created) {
        set_field(L, -1, "__metatable", false);
        if (regs) luaL_setfuncs(L, regs, 0);
    }
    return created;
}

static void begin_proxy_table(lua_State* L) {
    lua_newtable(L);
    lua_newtable(L);
    set_field(L, -1, "__metatable", false);
}

static int push_proxy_table(lua_State* L, lua_CFunction index_fn, lua_CFunction newindex_fn, lua_CFunction pairs_fn = nullptr) {
    begin_proxy_table(L);
    if (index_fn)    set_field(L, -1, "__index", index_fn);
    if (newindex_fn) set_field(L, -1, "__newindex", newindex_fn);
    if (pairs_fn)    set_field(L, -1, "__pairs", pairs_fn);
    lua_setmetatable(L, -2);
    return 1;
}

template <lua_CFunction IndexFn, lua_CFunction NewIndexFn>
static int open_proxy_t(lua_State* L) { return push_proxy_table(L, IndexFn, NewIndexFn); }

template <lua_CFunction IndexFn, bool WithHookSeq, lua_CFunction NewIndexFn, lua_CFunction PairsFn = nullptr>
static int open_vm_proxy_t(lua_State* L) {
    begin_proxy_table(L);
    lua_newtable(L);
    lua_pushlightuserdata(L, nullptr);
    lua_pushinteger(L, 0);
    if constexpr (WithHookSeq) lua_pushinteger(L, 0);
    lua_pushcclosure(L, IndexFn, WithHookSeq ? 4 : 3);
    lua_setfield(L, -2, "__index");
    if constexpr (NewIndexFn != nullptr) set_field(L, -1, "__newindex", NewIndexFn);
    if constexpr (PairsFn != nullptr)    set_field(L, -1, "__pairs", PairsFn);
    lua_setmetatable(L, -2);
    return 1;
}

class StormAdapter final : public slk::InterfaceStorm {
public:
    bool has(const char* filename) override { return base::storm_s::storm::instance().has_file(filename); }
    std::string load(const char* filename, int* err) override {
        const void* buf = nullptr;
        size_t sz = 0;
        if (!base::storm_s::storm::instance().load_file(filename, &buf, &sz) || !buf) {
            if (err) *err = 1;
            return {};
        }
        std::string res(static_cast<const char*>(buf), sz);
        base::storm_s::storm::instance().unload_file(buf);
        if (err) *err = 0;
        return res;
    }
};
static StormAdapter g_storm_adapter;

// ============================================================================
// JASS Real, Handle Userdata & Owned Pairs Helpers
// ============================================================================

static const char* const kRealMetaName   = "jass.real";
static const char* const kHandleMetaName = "jass.handle";
static int handle_RegistryKey = 0;

static bool lua_isreal(lua_State* L, int idx) {
    return lua_type(L, idx) == LUA_TNUMBER || luaL_testudata(L, idx, kRealMetaName) != nullptr;
}
static float lua_toreal(lua_State* L, int idx) {
    if (lua_type(L, idx) != LUA_TNUMBER) {
        if (void* p = luaL_testudata(L, idx, kRealMetaName)) return *static_cast<float*>(p);
    }
    return static_cast<float>(lua_tonumber(L, idx));
}
static void lua_pushreal(lua_State* L, float v) { lua_pushnumber(L, static_cast<lua_Number>(v)); }

static uint32_t lua_tohandle(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx)) return 0;
    if (lua_isinteger(L, idx)) return static_cast<uint32_t>(lua_tointeger(L, idx));
    if (lua_type(L, idx) == LUA_TLIGHTUSERDATA) return reinterpret_cast<uintptr_t>(lua_touserdata(L, idx));
    if (void* p = luaL_testudata(L, idx, kHandleMetaName); p && lua_rawlen(L, idx) == sizeof(uint32_t)) {
        return *static_cast<uint32_t*>(p);
    }
    return 0;
}

static void safe_handle_ref(uint32_t h)   { if (jass_vm_ready() && h >= 0x100000u) jass::handle_ref(h); }
static void safe_handle_unref(uint32_t h) { if (jass_vm_ready() && h >= 0x100000u) jass::handle_unref(h); }

static uint32_t fnv1a_32(uint32_t seed, const char* s) noexcept {
    uint32_t h = seed ? seed : 2166136261u;
    if (s) while (*s) h = (h ^ static_cast<uint8_t>(*s++)) * 16777619u;
    return h ? h : 1u;
}
static void set_closure_deterministic_hash(lua_State* L, int obj_idx, uint32_t seed, const char* name) {
    const int abs_idx = lua_absindex(L, obj_idx);
    lua_pushinteger(L, static_cast<lua_Integer>(fnv1a_32(seed, name)));
    lua_setgchash(L, abs_idx);
}

static void lua_pushhandle(lua_State* L, uint32_t h) {
    if (h == 0) { lua_pushnil(L); return; }
    if (g_runtime.handle_level == 0) { lua_pushinteger(L, static_cast<lua_Integer>(h)); return; }
    if (g_runtime.handle_level == 1) { lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<uintptr_t>(h))); return; }
    lua_rawgetp(L, LUA_REGISTRYINDEX, &handle_RegistryKey);
    lua_rawgeti(L, -1, static_cast<lua_Integer>(h));
    if (!lua_isnil(L, -1)) { lua_remove(L, -2); return; }
    lua_pop(L, 1);

    *static_cast<uint32_t*>(lua_newuserdata(L, sizeof(uint32_t))) = h;
    safe_handle_ref(h);
    lua_pushinteger(L, static_cast<lua_Integer>(h));
    lua_setgchash(L, -2);
    luaL_setmetatable(L, kHandleMetaName);
    lua_pushvalue(L, -1);
    lua_rawseti(L, -3, static_cast<lua_Integer>(h));
    lua_remove(L, -2);
}

static int handle_gc(lua_State* L) {
    if (auto* ud = static_cast<uint32_t*>(luaL_testudata(L, 1, kHandleMetaName));
        ud && lua_rawlen(L, 1) == sizeof(uint32_t) && *ud != 0) {
        safe_handle_unref(*ud);
        *ud = 0;
    }
    return 0;
}
static int handle_eq(lua_State* L) { return ret_bool(L, lua_tohandle(L, 1) == lua_tohandle(L, 2)); }
static int handle_tostring(lua_State* L) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "handle: 0x%08X", lua_tohandle(L, 1));
    lua_pushstring(L, buf);
    return 1;
}

template <typename T, const char* const* Meta>
static int owned_vec_gc_t(lua_State* L) {
    if (auto** p = static_cast<std::vector<T>**>(luaL_testudata(L, 1, *Meta));
        p && lua_rawlen(L, 1) == sizeof(std::vector<T>*)) { delete *p; *p = nullptr; }
    return 0;
}

template <typename T>
static const std::vector<T>* get_owned_vec_upvalue(lua_State* L, const char* meta) {
    auto** pp = static_cast<std::vector<T>**>(luaL_testudata(L, lua_upvalueindex(1), meta));
    return (pp && lua_rawlen(L, lua_upvalueindex(1)) == sizeof(std::vector<T>*)) ? *pp : nullptr;
}

static int push_empty_pairs(lua_State* L) {
    lua_pushcfunction(L, noop_cfunc);
    lua_pushvalue(L, 1);
    lua_pushnil(L);
    return 3;
}

template <typename T, const char* const* Meta, typename FillFn>
static int make_sorted_pairs(lua_State* L, lua_CFunction iter_fn, FillFn&& fill) {
    auto** ud = static_cast<std::vector<T>**>(lua_newuserdata(L, sizeof(std::vector<T>*)));
    *ud = nullptr;
    if (init_locked_metatable(L, *Meta)) set_field(L, -1, "__gc", owned_vec_gc_t<T, Meta>);
    lua_setmetatable(L, -2);
    try {
        auto* vec = new std::vector<T>();
        *ud = vec;
        fill(*vec);
        std::sort(vec->begin(), vec->end());
    } catch (...) {
        return luaL_error(L, "out of memory");
    }
    lua_pushinteger(L, 0);
    lua_pushcclosure(L, iter_fn, 2);
    lua_pushvalue(L, 1);
    lua_pushnil(L);
    return 3;
}

// ============================================================================
// Callback Registry & Safe Call
// ============================================================================

static int callback_RegistryKey = 0;
static std::unordered_map<uint32_t, size_t> g_callback_refcounts;

static uint32_t callback_push(lua_State* L, int idx) {
    lua_pushvalue(L, idx);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &callback_RegistryKey);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &callback_RegistryKey);
    }
    if (cache_get(L, -1, -2)) {
        const uint32_t existing = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 3);
        ++g_callback_refcounts[existing];
        return existing;
    }
    lua_pushvalue(L, -2);
    const int ref = luaL_ref(L, -2);
    lua_pushinteger(L, ref);
    cache_put(L, -2, -3, -1);
    lua_pop(L, 3);
    const uint32_t uref = static_cast<uint32_t>(ref);
    g_callback_refcounts[uref] = 1;
    return uref;
}

static void callback_read(lua_State* L, uint32_t ref) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &callback_RegistryKey);
    if (lua_isnil(L, -1)) return;
    lua_rawgeti(L, -1, static_cast<lua_Integer>(ref));
    lua_remove(L, -2);
}

static void callback_remove(lua_State* L, uint32_t ref) {
    if (!L || !ref) return;
    if (auto it = g_callback_refcounts.find(ref); it != g_callback_refcounts.end()) {
        if (it->second > 1) { --it->second; return; }
        g_callback_refcounts.erase(it);
    }
    lua_rawgetp(L, LUA_REGISTRYINDEX, &callback_RegistryKey);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return; }
    lua_rawgeti(L, -1, static_cast<lua_Integer>(ref));
    if (!lua_isnil(L, -1)) { lua_pushnil(L); lua_rawset(L, -3); }
    else lua_pop(L, 1);
    luaL_unref(L, -1, static_cast<int>(ref));
    lua_pop(L, 1);
}

static bool try_call_error_handler(lua_State* L, int err_idx, int nres) {
    if (g_runtime.error_handler_ref == LUA_NOREF) return false;
    err_idx = lua_absindex(L, err_idx);
    lua_rawgeti(L, LUA_REGISTRYINDEX, g_runtime.error_handler_ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return false; }
    lua_pushvalue(L, err_idx);
    if (lua_pcall(L, 1, nres, 0) == LUA_OK) return true;
    lua_pop(L, 1);
    return false;
}

static void report_lua_error(lua_State* L, bool call_handler) {
    if (call_handler && try_call_error_handler(L, -1, 0)) { lua_pop(L, 1); return; }
    const char* msg = luaL_tolstring(L, -1, nullptr);
    console_printf("Error: %s\n", msg ? msg : "(unknown error)");
    lua_pop(L, 2);
}

static int error_traceback_fn(lua_State* L) {
    if (try_call_error_handler(L, 1, 1)) return 1;
    luaL_traceback(L, L, luaL_tolstring(L, 1, nullptr), 1);
    lua_remove(L, -2);
    return 1;
}

static int safe_call(lua_State* L, int nargs, int nresults, bool err_func) {
    const int base = lua_gettop(L) - nargs;
    int msgh = 0;
    if (err_func) { lua_pushcfunction(L, error_traceback_fn); lua_insert(L, base); msgh = base; }
    const int status = lua_pcall(L, nargs, nresults, msgh);
    if (err_func) lua_remove(L, base);
    if (status != LUA_OK) {
        if (const char* msg = lua_tostring(L, -1)) console_printf("Error: %s\n", msg);
        lua_pop(L, 1);
    }
    return status;
}

// ============================================================================
// JASS Value <-> Lua Stack Helpers
// ============================================================================

static uint32_t __fastcall do_callback_1(uintptr_t state_epoch, uint32_t ref);
static uint32_t __fastcall do_callback_2(uintptr_t state_epoch, uint32_t ref, uint32_t ret_type, uintptr_t stack_frame);

static const char* safe_from_stringid(uint32_t strid) noexcept {
    const char* s = strid ? ydbase_jass_from_stringid_safe(strid) : nullptr;
    return s ? s : "";
}

static int32_t lua_to_jass_int32(lua_State* L, int idx) noexcept {
    if (lua_isinteger(L, idx)) return static_cast<int32_t>(lua_tointeger(L, idx));
    int isnum = 0;
    const lua_Number d = lua_tonumberx(L, idx, &isnum);
    if (!isnum || !std::isfinite(d)) return 0;
    if (d >= 2147483647.0) return INT32_MAX;
    if (d <= -2147483648.0) return INT32_MIN;
    return static_cast<int32_t>(d);
}

static uint32_t lua_to_jass_value(lua_State* L, uint32_t type, int idx, bool = false) {
    switch (type) {
    case jass::TYPE_BOOLEAN: case jass::OPCODE_VARIABLE_BOOLEAN: return lua_toboolean(L, idx) ? 1u : 0u;
    case jass::TYPE_INTEGER: case jass::OPCODE_VARIABLE_INTEGER: return static_cast<uint32_t>(lua_to_jass_int32(L, idx));
    case jass::TYPE_REAL:    case jass::OPCODE_VARIABLE_REAL:    return static_cast<uint32_t>(jass::to_real(lua_toreal(L, idx)));
    case jass::TYPE_HANDLE:  case jass::OPCODE_VARIABLE_HANDLE:  return lua_tohandle(L, idx);
    case jass::TYPE_CODE:    case jass::OPCODE_VARIABLE_CODE:
        if (!lua_isfunction(L, idx)) return static_cast<uint32_t>(lua_to_jass_int32(L, idx));
        return jass_vm_ready()
            ? static_cast<uint32_t>(jass::trampoline_create(reinterpret_cast<uintptr_t>(&do_callback_1), g_lua_state_epoch, callback_push(L, idx)))
            : 0u;
    case jass::TYPE_STRING:  case jass::OPCODE_VARIABLE_STRING: {
        if (!jass_vm_ready() || lua_isnoneornil(L, idx)) return 0;
        const char* s = lua_tostring(L, idx);
        return static_cast<uint32_t>(jass::create_string(s ? s : ""));
    }
    default: return 0;
    }
}

static void jass_to_lua_value(lua_State* L, uint32_t type, uint32_t val) {
    switch (type) {
    case jass::TYPE_BOOLEAN: case jass::OPCODE_VARIABLE_BOOLEAN: lua_pushboolean(L, val != 0); break;
    case jass::TYPE_INTEGER: case jass::OPCODE_VARIABLE_INTEGER: lua_pushinteger(L, static_cast<int32_t>(val)); break;
    case jass::TYPE_REAL:    case jass::OPCODE_VARIABLE_REAL:    lua_pushreal(L, jass::from_real(val)); break;
    case jass::TYPE_CODE:    case jass::OPCODE_VARIABLE_CODE:    lua_pushinteger(L, static_cast<lua_Integer>(val)); break;
    case jass::TYPE_HANDLE:  case jass::OPCODE_VARIABLE_HANDLE:
        if (g_clearing_lua_state) lua_pushnil(L); else lua_pushhandle(L, val);
        break;
    case jass::TYPE_STRING:  case jass::OPCODE_VARIABLE_STRING: {
        if (!jass_vm_ready()) { lua_pushliteral(L, ""); break; }
        const char* s = (type == jass::TYPE_STRING) ? jass::from_string(val) : safe_from_stringid(val);
        lua_pushstring(L, s ? s : "");
        break;
    }
    default: lua_pushnil(L); break;
    }
}

static uint32_t invoke_lua_callback_ret(lua_State* L, int nargs, uint32_t ret_type) {
    const int nres = (ret_type > 2u && ret_type != jass::TYPE_NOTHING) ? 1 : 0;
    if (safe_call(L, nargs, nres, true) != LUA_OK || nres == 0) return 0;
    const uint32_t res = lua_to_jass_value(L, ret_type, -1, true);
    lua_pop(L, 1);
    return res;
}

static uint32_t __fastcall do_callback_1(uintptr_t state_epoch, uint32_t ref) {
    lua_State* L = g_main_L;
    if (state_epoch != g_lua_state_epoch || !L || g_clearing_lua_state || !lua_checkstack(L, 8)) return 0;
    callback_read(L, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return 0; }
    return invoke_lua_callback_ret(L, 0, jass::TYPE_BOOLEAN);
}

static uint32_t __fastcall do_callback_2(uintptr_t state_epoch, uint32_t ref, uint32_t ret_type, uintptr_t stack_frame) {
    lua_State* L = g_main_L;
    if (state_epoch != g_lua_state_epoch || !L || g_clearing_lua_state) return 0;
    const uint32_t len = stack_frame ? rd<uint32_t>(stack_frame, 8) : 0u;
    if (len / 2u > 256u || !lua_checkstack(L, static_cast<int>(len / 2u) + 8)) return 0;
    callback_read(L, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return 0; }
    int nargs = 0;
    if (const uint32_t* arr = stack_frame ? rd<const uint32_t*>(stack_frame, 0x0C) : nullptr) {
        for (uint32_t i = 0; i + 1 < len; i += 2) { jass_to_lua_value(L, arr[i], arr[i + 1]); ++nargs; }
    }
    return invoke_lua_callback_ret(L, nargs, ret_type);
}

// ============================================================================
// Generic JASS Native Function Caller for jass.common, jass.japi, jass.ai
// ============================================================================

static const char* const kHookOrigFuncMeta = "jass.hook.orig_fv";
struct HookOrigFuncBox { ydbase_func_info info; bool valid; };

struct LocalStringFake {
    uint32_t m_pad0[2];
    void* m_self;
    uint32_t m_pad1[4];
    const char* m_str;
};
static_assert(sizeof(LocalStringFake) == sizeof(jass::string_fake), "LocalStringFake size mismatch");
static_assert(offsetof(LocalStringFake, m_self) == offsetof(jass::string_fake, m_self), "LocalStringFake m_self offset mismatch");
static_assert(offsetof(LocalStringFake, m_str) == offsetof(jass::string_fake, m_str), "LocalStringFake m_str offset mismatch");
static_assert(std::is_trivially_constructible_v<LocalStringFake>, "LocalStringFake must be trivially constructible");
static_assert(std::is_trivially_destructible_v<LocalStringFake>, "LocalStringFake must be trivially destructible");

static int invoke_jass_func_info(lua_State* L, const ydbase_func_info& info) {
    if (!info.valid || !info.address) return 0;
    const uint32_t ret_type = info.return_type, param_sz = info.param_count;
    if (param_sz > YDBASE_MAX_FUNC_PARAMS) return luaL_error(L, "too many JASS parameters");

    uint32_t ret = 0;
    if (param_sz == 0) {
        ret = ydbase_jass_call_capi(&info, nullptr, 0);
    } else {
        uintptr_t raw_params[YDBASE_MAX_FUNC_PARAMS];
        uint32_t real_slots[YDBASE_MAX_FUNC_PARAMS];
        LocalStringFake str_slots[YDBASE_MAX_FUNC_PARAMS];
        for (uint32_t i = 0; i < param_sz; ++i) {
            const int arg_idx = static_cast<int>(i + 1);
            const uint32_t pt = info.params[i];
            if (pt == jass::TYPE_REAL) {
                real_slots[i] = jass::to_real(lua_toreal(L, arg_idx));
                raw_params[i] = reinterpret_cast<uintptr_t>(&real_slots[i]);
            } else if (pt == jass::TYPE_STRING) {
                if (lua_isnoneornil(L, arg_idx)) {
                    raw_params[i] = 0;
                } else {
                    const char* s = lua_tostring(L, arg_idx);
                    str_slots[i] = {};
                    str_slots[i].m_self = &str_slots[i];
                    str_slots[i].m_str = s ? s : "";
                    raw_params[i] = reinterpret_cast<uintptr_t>(&str_slots[i]);
                }
            } else {
                raw_params[i] = lua_to_jass_value(L, pt, arg_idx, false);
            }
        }
        ret = ydbase_jass_call_capi(&info, raw_params, param_sz);
    }

    if (ret_type == jass::TYPE_NOTHING || ret_type == jass::TYPE_NONE) return 0;
    if (ret_type == jass::TYPE_STRING) {
        const char* s = ret ? jass::from_trigstring(safe_from_stringid(ret)) : nullptr;
        lua_pushstring(L, s ? s : "");
        if (ret != 0u) ydbase_jass_string_unref(ret);
        return 1;
    }
    jass_to_lua_value(L, ret_type, ret);
    return 1;
}

static int jass_call_closure(lua_State* L) {
    if (!jass_vm_ready()) return 0;
    const auto* box = static_cast<const HookOrigFuncBox*>(luaL_testudata(L, lua_upvalueindex(1), kHookOrigFuncMeta));
    return (box && box->valid) ? invoke_jass_func_info(L, box->info) : 0;
}

static uint32_t g_jass_hooks_generation = 1u;
static void bump_jass_hooks_generation() noexcept { if (++g_jass_hooks_generation == 0u) g_jass_hooks_generation = 1u; }
static uintptr_t lookup_active_jass_hook_thunk(const char* name) noexcept;

static uintptr_t resolve_effective_addr(const ydbase_func_info& info, const volatile uintptr_t* slot, uintptr_t thunk) noexcept {
    return thunk ? thunk : (slot ? *slot : info.address);
}
template <typename CallFn>
static auto with_effective_info(const ydbase_func_info& info, uintptr_t addr, CallFn&& fn) {
    if (addr == info.address) return fn(info);
    ydbase_func_info patched = info;
    patched.address = addr;
    return fn(patched);
}
static uint32_t call_jass_with_addr(const ydbase_func_info& info, uintptr_t addr, const uintptr_t* raw_args, uint32_t arg_count) noexcept {
    if (!addr) return 0;
    return with_effective_info(info, addr, [&](const ydbase_func_info& fi) { return ydbase_jass_call_capi(&fi, raw_args, arg_count); });
}

struct JassCallSiteCache {
    uint64_t table_gen = 0;
    uint32_t hook_gen = 0;
    ydbase_func_info info{};
    const volatile uintptr_t* live_addr_slot = nullptr;
    uintptr_t active_hook_thunk = 0;
    uint8_t valid = 0;
};

static bool fill_jass_call_site_cache(
    JassCallSiteCache& cache, int table_kind, const char* name,
    const ydbase_func_info& info, const volatile uintptr_t* slot, uint32_t cur_hgen) noexcept {
    cache.info = info;
    // Never retain an unvalidated raw node pointer for external kkapi.dll JAPI entries.
    cache.live_addr_slot = (table_kind != YDBASE_FUNC_TABLE_JAPI) ? slot : nullptr;
    cache.active_hook_thunk = (table_kind == YDBASE_FUNC_TABLE_JASS || table_kind == YDBASE_FUNC_TABLE_JAPI)
        ? lookup_active_jass_hook_thunk(name) : 0;
    cache.table_gen = ydbase_jass_get_table_generation();
    cache.hook_gen = cur_hgen;
    cache.valid = info.address ? 1 : 0;
    return cache.valid != 0;
}

static bool refresh_jass_call_site_cache(
    JassCallSiteCache& cache, int table_kind, const char* name, uint64_t cur_tgen, uint32_t cur_hgen) noexcept {
    ydbase_func_info info{};
    const volatile uintptr_t* slot = nullptr;
    if (!ydbase_jass_lookup_function_slot(table_kind, name, &info, &slot) || !info.valid || !info.address) {
        cache = {};
        cache.table_gen = cur_tgen;
        cache.hook_gen = cur_hgen;
        return false;
    }
    return fill_jass_call_site_cache(cache, table_kind, name, info, slot, cur_hgen);
}

static int jass_dynamic_call_closure(lua_State* L) {
    if (!jass_vm_ready()) return 0;
    const int table_kind = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
    const char* name = lua_tostring(L, lua_upvalueindex(2));
    if (!name) return 0;

    const uint64_t cur_tgen = ydbase_jass_get_table_generation();
    const uint32_t cur_hgen = g_jass_hooks_generation;
    auto* cache = static_cast<JassCallSiteCache*>(lua_touserdata(L, lua_upvalueindex(3)));
    JassCallSiteCache stack_cache{};
    if (!cache) cache = &stack_cache;
    if (!cache->valid || cache->table_gen != cur_tgen || cache->hook_gen != cur_hgen) {
        if (!refresh_jass_call_site_cache(*cache, table_kind, name, cur_tgen, cur_hgen)) return 0;
    }
    const uintptr_t addr = resolve_effective_addr(cache->info, cache->live_addr_slot, cache->active_hook_thunk);
    if (!addr) return 0;
    return with_effective_info(cache->info, addr, [&](const ydbase_func_info& fi) { return invoke_jass_func_info(L, fi); });
}

// ============================================================================
// 1. jass.common, 2. jass.japi, 3. jass.ai
// ============================================================================

static void reset_neg_cache(lua_State* L, int neg_idx, int gen_idx, int cnt_idx, uint64_t gen, lua_Integer cnt) {
    lua_newtable(L);
    lua_replace(L, neg_idx);
    replace_upval_int(L, gen_idx, static_cast<lua_Integer>(gen));
    replace_upval_int(L, cnt_idx, cnt);
}

static int jass_table_index_impl(lua_State* L, int table_kind, uint32_t hash_seed) {
    if (!jass_vm_ready()) return 0;
    const char* name = lua_tostring(L, 2);
    if (!name) return 0;
    const uint64_t cur_tgen = ydbase_jass_get_table_generation();
    const int neg_idx = lua_upvalueindex(1), gen_idx = lua_upvalueindex(2), cnt_idx = lua_upvalueindex(3);
    // Disable pure table_gen negative cache for JAPI table.
    const bool has_neg = (table_kind != YDBASE_FUNC_TABLE_JAPI) && (lua_type(L, neg_idx) == LUA_TTABLE);
    if (has_neg) {
        if (static_cast<uint64_t>(lua_tointeger(L, gen_idx)) != cur_tgen) {
            reset_neg_cache(L, neg_idx, gen_idx, cnt_idx, cur_tgen, 0);
        } else if (cache_get(L, neg_idx, 2)) {
            lua_pop(L, 1);
            return 0;
        }
    }

    const uint32_t cur_hgen = g_jass_hooks_generation;
    ydbase_func_info info{};
    const volatile uintptr_t* addr_slot = nullptr;
    if (!ydbase_jass_lookup_function_slot(table_kind, name, &info, &addr_slot) || !info.valid) {
        if (has_neg) {
            const uint64_t after_tgen = ydbase_jass_get_table_generation();
            const lua_Integer cnt = lua_tointeger(L, cnt_idx);
            if (after_tgen != cur_tgen || cnt < 512) {
                if (after_tgen != cur_tgen) reset_neg_cache(L, neg_idx, gen_idx, cnt_idx, after_tgen, 1);
                else replace_upval_int(L, cnt_idx, cnt + 1);
                lua_pushboolean(L, 1);
                cache_put(L, neg_idx, 2, -1);
                lua_pop(L, 1);
            }
        }
        return 0;
    }

    lua_pushinteger(L, table_kind);
    lua_pushvalue(L, 2);
    auto* cache = static_cast<JassCallSiteCache*>(lua_newuserdata(L, sizeof(JassCallSiteCache)));
    *cache = {};
    fill_jass_call_site_cache(*cache, table_kind, name, info, addr_slot, cur_hgen);
    lua_pushcclosure(L, jass_dynamic_call_closure, 3);
    set_closure_deterministic_hash(L, -1, hash_seed, name);
    if (lua_istable(L, 1)) cache_put(L, 1, 2, -1);
    return 1;
}

template <int TableKind, uint32_t HashSeed>
static int open_jass_func_table_t(lua_State* L) {
    begin_proxy_table(L);
    lua_newtable(L);
    lua_pushinteger(L, static_cast<lua_Integer>(ydbase_jass_get_table_generation()));
    lua_pushinteger(L, 0);
    lua_pushcclosure(L, [](lua_State* S) { return jass_table_index_impl(S, TableKind, HashSeed); }, 3);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    return 1;
}

// Shared upvalue VM/generation cache checker for jass.globals and jass.code.
static bool check_or_reset_vm_cache(
    lua_State* L, int cache_idx, int vm_idx, int tgen_idx, int hseq_idx,
    void* cur_vm, uint64_t cur_tgen, uint32_t cur_hseq, int expected_type, bool& out_has_cache) {
    out_has_cache = (lua_type(L, cache_idx) == LUA_TTABLE);
    if (!out_has_cache) return false;
    const bool stale = lua_touserdata(L, vm_idx) != cur_vm ||
        static_cast<uint64_t>(lua_tointeger(L, tgen_idx)) != cur_tgen ||
        (hseq_idx != 0 && static_cast<uint32_t>(lua_tointeger(L, hseq_idx)) != cur_hseq);
    if (!stale) return cache_get(L, cache_idx, 2, expected_type);
    lua_newtable(L);
    lua_replace(L, cache_idx);
    lua_pushlightuserdata(L, cur_vm);
    lua_replace(L, vm_idx);
    replace_upval_int(L, tgen_idx, static_cast<lua_Integer>(cur_tgen));
    if (hseq_idx != 0) replace_upval_int(L, hseq_idx, static_cast<lua_Integer>(cur_hseq));
    return false;
}

// ============================================================================
// 4. jass.globals
// ============================================================================

static const char* const kGlobalArrayMeta = "jass.globals.array";
struct GlobalArrayProxy { hashtable::variable_node* node; size_t name_len; char name[1]; };

static const GlobalArrayProxy* check_global_array_proxy(lua_State* L, int idx) {
    const auto* proxy = jass_vm_ready() ? static_cast<const GlobalArrayProxy*>(luaL_checkudata(L, idx, kGlobalArrayMeta)) : nullptr;
    const size_t raw_sz = proxy ? lua_rawlen(L, idx) : 0;
    if (!proxy || raw_sz < sizeof(GlobalArrayProxy) || !proxy->node ||
        proxy->name_len >= raw_sz - offsetof(GlobalArrayProxy, name) || proxy->name[proxy->name_len] != '\0') return nullptr;
    return proxy;
}

template <typename WriteFn>
static void write_jass_global_with_ref(uint32_t elem_type, uint32_t old_val, uint32_t new_val, WriteFn&& write_fn) {
    if (elem_type == jass::OPCODE_VARIABLE_HANDLE) {
        if (new_val) safe_handle_ref(new_val);
        if (write_fn(new_val)) { if (old_val) safe_handle_unref(old_val); }
        else if (new_val) safe_handle_unref(new_val);
    } else if (!write_fn(new_val) && elem_type == jass::OPCODE_VARIABLE_STRING && new_val) {
        ydbase_jass_string_unref(new_val);
    }
}

static const GlobalArrayProxy* read_global_array_elem(lua_State* L, int32_t& out_idx, uint32_t& out_et, uint32_t& out_val, bool check_bounds) {
    const GlobalArrayProxy* p = check_global_array_proxy(L, 1);
    out_idx = lua_to_jass_int32(L, 2);
    uint32_t arr_type = 0;
    if (!p || (check_bounds && (out_idx < 0 || out_idx >= 8192)) ||
        !ydbase_jass_global_read_array(p->name, out_idx, &arr_type, &out_val) || arr_type < 9u || arr_type > 13u) return nullptr;
    out_et = arr_type - 5u;
    return p;
}

static int global_array_index(lua_State* L) {
    int32_t idx = 0;
    uint32_t et = 0, val = 0;
    if (!read_global_array_elem(L, idx, et, val, false)) return 0;
    jass_to_lua_value(L, et, val);
    return 1;
}

static int global_array_newindex(lua_State* L) {
    int32_t idx = 0;
    uint32_t et = 0, old_val = 0;
    const GlobalArrayProxy* p = read_global_array_elem(L, idx, et, old_val, true);
    if (!p) return 0;
    write_jass_global_with_ref(et, old_val, lua_to_jass_value(L, et, 3), [&](uint32_t v) { return ydbase_jass_global_write_array(p->name, idx, v); });
    return 0;
}

static int global_array_len(lua_State* L) {
    const GlobalArrayProxy* p = check_global_array_proxy(L, 1);
    return ret_int(L, p ? static_cast<lua_Integer>(jass::global_variable(p->node).array_size()) : 0);
}

static int jass_globals_index(lua_State* L) {
    void* cur_vm = get_jass_vm();
    size_t name_len = 0;
    const char* name = (!g_clearing_lua_state && cur_vm) ? lua_tolstring(L, 2, &name_len) : nullptr;
    if (!name || name_len == 0 || name_len > 1024) return 0;

    bool has_cache = false;
    if (check_or_reset_vm_cache(L, lua_upvalueindex(1), lua_upvalueindex(2), lua_upvalueindex(3), 0,
                                cur_vm, ydbase_jass_get_table_generation(), 0, LUA_TUSERDATA, has_cache)) return 1;

    uint32_t vt = 0, vv = 0, vi = 0;
    if (ydbase_jass_global_read_scalar(name, &vt, &vv, &vi)) { jass_to_lua_value(L, vt, vv); return 1; }
    jass::global_variable gv(name);
    if (!gv.is_vaild() || !gv.is_array()) return 0;
    auto* proxy = static_cast<GlobalArrayProxy*>(lua_newuserdata(L, offsetof(GlobalArrayProxy, name) + name_len + 1u));
    proxy->node = gv.ptr();
    proxy->name_len = name_len;
    std::memcpy(proxy->name, name, name_len);
    proxy->name[name_len] = '\0';
    set_closure_deterministic_hash(L, -1, 0x47415252u, name);
    luaL_setmetatable(L, kGlobalArrayMeta);
    if (has_cache) cache_put(L, lua_upvalueindex(1), 2, -1);
    return 1;
}

static int jass_globals_newindex(lua_State* L) {
    const char* name = jass_vm_ready() ? lua_tostring(L, 2) : nullptr;
    uint32_t vt = 0, old_val = 0, vi = 0;
    if (!name || !*name || !ydbase_jass_global_read_scalar(name, &vt, &old_val, &vi)) return 0;
    write_jass_global_with_ref(vt, old_val, lua_to_jass_value(L, vt, 3), [&](uint32_t v) { return ydbase_jass_global_write_scalar(name, v); });
    return 0;
}

static int open_jass_globals(lua_State* L) {
    static const luaL_Reg kArrMeta[] = {
        { "__index", global_array_index }, { "__newindex", global_array_newindex },
        { "__len", global_array_len }, { nullptr, nullptr }
    };
    init_locked_metatable(L, kGlobalArrayMeta, kArrMeta);
    lua_pop(L, 1);
    return open_vm_proxy_t<jass_globals_index, false, jass_globals_newindex>(L);
}

// ============================================================================
// 5. jass.hook & 6. jass.runtime
// ============================================================================

struct HookDescriptor {
    std::string name;
    ydbase_func_info orig_info{}, real_info{};
    uintptr_t real_proc = 0;
    uint32_t lua_ref = 0;
    int orig_closure_ref = LUA_NOREF, active_depth = 0;
    bool registered = false, is_japi_only = false, used_japi_hook = false;
    uint8_t* thunk = nullptr;

    ~HookDescriptor() { if (thunk) { VirtualFree(thunk, 0, MEM_RELEASE); thunk = nullptr; } }

    HookDescriptor(const char* fn_name, const ydbase_func_info& info, bool japi_only)
        : name(fn_name ? fn_name : ""), orig_info(info), is_japi_only(japi_only) {
        thunk = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!thunk) return;
        static constexpr uint8_t kStub[19] = {
            0x56, 0x89, 0xE6, 0x83, 0xC6, 0x08, 0x56, 0xB9, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x5E, 0xC3
        };
        std::memcpy(thunk, kStub, sizeof(kStub));
        const uintptr_t self_addr = reinterpret_cast<uintptr_t>(this);
        const int32_t rel32 = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&HookDescriptor::dispatch_entry) - reinterpret_cast<uintptr_t>(&thunk[17]));
        std::memcpy(&thunk[8], &self_addr, 4);
        std::memcpy(&thunk[13], &rel32, 4);
        DWORD old_prot = 0;
        VirtualProtect(thunk, 64, PAGE_EXECUTE_READ, &old_prot);
        FlushInstructionCache(GetCurrentProcess(), thunk, 32);
    }

    static uint32_t __fastcall dispatch_entry(HookDescriptor* self, void*, const uintptr_t* stack_args) {
        return self ? self->dispatch(stack_args) : 0;
    }

    uint32_t call_real(const uintptr_t* stack_args) const {
        return (real_info.valid && real_info.address) ? ydbase_jass_call_capi(&real_info, stack_args, real_info.param_count) : 0;
    }

    void push_orig_closure(lua_State* L) const {
        init_locked_metatable(L, kHookOrigFuncMeta);
        auto* box = static_cast<HookOrigFuncBox*>(lua_newuserdata(L, sizeof(HookOrigFuncBox)));
        *box = { real_info, real_info.valid != 0 && real_info.address != 0 };
        lua_pushvalue(L, -2);
        lua_setmetatable(L, -2);
        lua_remove(L, -2);
        lua_pushcclosure(L, jass_call_closure, 1);
        set_closure_deterministic_hash(L, -1, 0x484F4F4Bu, name.c_str());
    }

    uint32_t dispatch(const uintptr_t* stack_args) {
        ScopedDepth depth_guard(active_depth);
        lua_State* L = g_main_L;
        const uint32_t param_sz = orig_info.param_count;
        if (!L || g_clearing_lua_state || !orig_info.valid || !lua_ref ||
            param_sz > YDBASE_MAX_FUNC_PARAMS || !lua_checkstack(L, static_cast<int>(param_sz) + 8)) return call_real(stack_args);
        callback_read(L, lua_ref);
        if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return call_real(stack_args); }
        for (uint32_t i = 0; i < param_sz; ++i) {
            const uint32_t vt = orig_info.params[i];
            if (vt == jass::TYPE_REAL) {
                lua_pushreal(L, jass::from_real((stack_args && stack_args[i]) ? rd<uint32_t>(stack_args[i]) : 0u));
            } else {
                jass_to_lua_value(L, vt, stack_args ? static_cast<uint32_t>(stack_args[i]) : 0u);
            }
        }
        if (orig_closure_ref != LUA_NOREF) lua_rawgeti(L, LUA_REGISTRYINDEX, orig_closure_ref);
        else push_orig_closure(L);
        return invoke_lua_callback_ret(L, static_cast<int>(param_sz + 1), orig_info.return_type);
    }

    void install(lua_State* L, int fn_idx) {
        if (!thunk) return;
        if (registered || real_proc != 0) uninstall(L);
        lua_ref = callback_push(L, fn_idx);
        const uintptr_t thunk_addr = reinterpret_cast<uintptr_t>(thunk);
        used_japi_hook = false;

        bool ok = false;
        if (!is_japi_only) {
            ok = jass::hook(name.c_str(), &real_proc, thunk_addr, 0x08u) != 0 && real_proc != 0;
            if (!ok) { jass::unhook(name.c_str(), &real_proc, thunk_addr, 0x08u); real_proc = 0; }
        }
        if (!ok) {
            const uint32_t hooked = jass::hook(name.c_str(), &real_proc, thunk_addr, 0x08u | 0x100u);
            if (!real_proc && (hooked & 0x100u) && orig_info.address && orig_info.address != thunk_addr) real_proc = orig_info.address;
            if (hooked != 0 && real_proc != 0) { used_japi_hook = ok = true; }
            else { jass::unhook(name.c_str(), &real_proc, thunk_addr, 0x08u | 0x100u); real_proc = 0; }
        }
        if (!ok) {
            callback_remove(L, lua_ref);
            lua_ref = 0;
            real_proc = 0;
            registered = used_japi_hook = false;
            return;
        }

        registered = true;
        real_info = orig_info;
        real_info.address = real_proc;
        real_info.valid = 1;
        push_orig_closure(L);
        orig_closure_ref = luaL_ref(L, LUA_REGISTRYINDEX);
        bump_jass_hooks_generation();
    }

    void uninstall(lua_State* L) {
        if (!registered && real_proc == 0) return;
        const uintptr_t thunk_addr = reinterpret_cast<uintptr_t>(thunk);
        if (used_japi_hook) {
            jass::unhook(name.c_str(), &real_proc, thunk_addr, 0x02u | 0x08u | 0x100u);
            if (real_proc != 0) ydbase_jass_set_japi_entry(name.c_str(), nullptr, real_proc);
        } else {
            jass::unhook(name.c_str(), &real_proc, thunk_addr, 0x08u);
        }
        if (L && lua_ref) callback_remove(L, lua_ref);
        if (L && orig_closure_ref != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, orig_closure_ref);
        orig_closure_ref = LUA_NOREF;
        registered = used_japi_hook = false;
        real_proc = 0;
        lua_ref = 0;
        real_info = {};
        bump_jass_hooks_generation();
    }
};

static std::unordered_map<std::string, std::unique_ptr<HookDescriptor>> g_jass_hooks;
static std::vector<std::unique_ptr<HookDescriptor>> g_retired_jass_hooks;

static uintptr_t lookup_active_jass_hook_thunk(const char* name) noexcept {
    if (!name || g_jass_hooks.empty()) return 0;
    try {
        if (auto it = g_jass_hooks.find(name); it != g_jass_hooks.end() && it->second && it->second->registered && it->second->thunk) {
            return reinterpret_cast<uintptr_t>(it->second->thunk);
        }
    } catch (...) {}
    return 0;
}

static void uninstall_jass_hooks(lua_State* L) { for (auto& kv : g_jass_hooks) if (kv.second) kv.second->uninstall(L); }

static void finalize_jass_hooks() {
    g_retired_jass_hooks.erase(
        std::remove_if(g_retired_jass_hooks.begin(), g_retired_jass_hooks.end(),
            [](const auto& p) { return !p || p->active_depth <= 0; }),
        g_retired_jass_hooks.end());
    for (auto& kv : g_jass_hooks) if (kv.second && kv.second->active_depth > 0) g_retired_jass_hooks.push_back(std::move(kv.second));
    g_jass_hooks.clear();
    bump_jass_hooks_generation();
}

static int jass_hook_index(lua_State* L) {
    const char* name = !g_clearing_lua_state ? lua_tostring(L, 2) : nullptr;
    if (!name) return ret_nil(L);
    const auto it = g_jass_hooks.find(name);
    if (it == g_jass_hooks.end() || !it->second || !it->second->registered || !it->second->real_proc || !it->second->lua_ref) {
        return ret_nil(L);
    }
    callback_read(L, it->second->lua_ref);
    return 1;
}

static int jass_hook_newindex(lua_State* L) {
    const char* name = jass_vm_ready() ? lua_tostring(L, 2) : nullptr;
    if (!name) return 0;
    ydbase_func_info info{};
    bool japi_only = false;
    if (!ydbase_jass_lookup_function(YDBASE_FUNC_TABLE_JASS, name, &info) || !info.valid) {
        if (!ydbase_jass_lookup_function(YDBASE_FUNC_TABLE_JAPI, name, &info) || !info.valid) return 0;
        japi_only = true;
    }
    auto& desc = g_jass_hooks[name];
    if (!desc) desc = std::make_unique<HookDescriptor>(name, info, japi_only);
    if (lua_isfunction(L, 3)) desc->install(L, 3);
    else if (lua_isnil(L, 3)) desc->uninstall(L);
    return 0;
}

static constexpr struct { const char* k; bool RuntimeConfig::*ptr; bool sync_console; } kRuntimeBools[] = {
    { "console", &RuntimeConfig::console, true }, { "sleep", &RuntimeConfig::sleep, false }, { "catch_crash", &RuntimeConfig::catch_crash, false }
};

static int runtime_index(lua_State* L) {
    const char* k = lua_tostring(L, 2);
    if (!k) return 0;
    if (std::strcmp(k, "version") == 0)      return ret_int(L, g_runtime.version);
    if (std::strcmp(k, "handle_level") == 0) return ret_int(L, g_runtime.handle_level);
    for (const auto& p : kRuntimeBools) if (std::strcmp(k, p.k) == 0) return ret_bool(L, g_runtime.*(p.ptr));
    if (std::strcmp(k, "error_handle") == 0) {
        if (g_runtime.error_handler_ref != LUA_NOREF) { lua_rawgeti(L, LUA_REGISTRYINDEX, g_runtime.error_handler_ref); return 1; }
        return ret_nil(L);
    }
    return 0;
}

static int runtime_newindex(lua_State* L) {
    const char* k = !g_clearing_lua_state ? lua_tostring(L, 2) : nullptr;
    if (!k) return 0;
    if (std::strcmp(k, "handle_level") == 0) {
        if (const int v = static_cast<int>(luaL_checkinteger(L, 3)); v >= 0 && v <= 2) g_runtime.handle_level = v;
        return 0;
    }
    for (const auto& p : kRuntimeBools) {
        if (std::strcmp(k, p.k) == 0) {
            const bool val = lua_toboolean(L, 3) != 0;
            g_runtime.*(p.ptr) = val;
            if (p.sync_console) console_enable(val);
            return 0;
        }
    }
    if (std::strcmp(k, "error_handle") == 0) {
        if (g_runtime.error_handler_ref != LUA_NOREF) {
            luaL_unref(L, LUA_REGISTRYINDEX, g_runtime.error_handler_ref);
            g_runtime.error_handler_ref = LUA_NOREF;
        }
        if (lua_isfunction(L, 3)) {
            lua_pushvalue(L, 3);
            g_runtime.error_handler_ref = luaL_ref(L, LUA_REGISTRYINDEX);
        }
    }
    return 0;
}

// ============================================================================
// 7. jass.slk (Backed by SlkEngine)
// ============================================================================

static slk::ObjectManager& get_slk_manager() {
    if (!g_slk_manager) g_slk_manager = std::make_unique<slk::ObjectManager>(g_storm_adapter);
    return *g_slk_manager;
}

static int slk_single_index(lua_State* L) {
    if (g_clearing_lua_state) return 0;
    const int cache_idx = lua_upvalueindex(2);
    const bool has_cache = lua_istable(L, cache_idx) && !lua_isnoneornil(L, 2);
    if (has_cache && cache_get(L, cache_idx, 2)) return 1;
    const auto* single = static_cast<const slk::SlkSingle*>(lua_touserdata(L, lua_upvalueindex(1)));
    const char* key = lua_tostring(L, 2);
    if (!single || !key) return 0;

    const std::string* conv = nullptr;
    bool is_str = true;
    try {
        std::string_view raw_sv;
        if (!single->find_view(key, raw_sv, is_str)) return 0;
        conv = &get_slk_manager().convert_string(std::string(raw_sv));
    } catch (...) { return 0; }

    bool pushed = false;
    if (!is_str) {
        char* end_ptr = nullptr;
        if (const long long iv = std::strtoll(conv->c_str(), &end_ptr, 10); end_ptr && !*end_ptr && end_ptr != conv->c_str()) {
            lua_pushinteger(L, static_cast<lua_Integer>(iv));
            pushed = true;
        } else if (const double dv = std::strtod(conv->c_str(), &end_ptr); end_ptr && !*end_ptr && end_ptr != conv->c_str()) {
            lua_pushnumber(L, static_cast<lua_Number>(dv));
            pushed = true;
        }
    }
    if (!pushed) lua_pushlstring(L, conv->data(), conv->size());
    if (has_cache) cache_put(L, cache_idx, 2, -1);
    return 1;
}

static const char* const kSlkSinglePairsMeta = "jass.slk.single.pairs";
static const char* const kSlkTablePairsMeta  = "jass.slk.table.pairs";

template <typename T, typename PushKeyFn>
static int owned_vec_table_iter(lua_State* L, const char* meta, PushKeyFn&& push_key) {
    const auto* vec = get_owned_vec_upvalue<T>(L, meta);
    const int idx = static_cast<int>(lua_tointeger(L, lua_upvalueindex(2)));
    if (!vec || idx < 0 || static_cast<size_t>(idx) >= vec->size()) return 0;
    replace_upval_int(L, lua_upvalueindex(2), idx + 1);
    push_key(L, (*vec)[idx]);
    lua_pushvalue(L, -1);
    lua_gettable(L, 1);
    return 2;
}

static int slk_single_pairs_iter(lua_State* L) {
    return owned_vec_table_iter<std::string>(L, kSlkSinglePairsMeta, [](lua_State* S, const std::string& k) {
        lua_pushlstring(S, k.data(), k.size());
    });
}

static int slk_single_pairs(lua_State* L) {
    if (g_clearing_lua_state) return push_empty_pairs(L);
    const auto* single = static_cast<const slk::SlkSingle*>(lua_touserdata(L, lua_upvalueindex(1)));
    return make_sorted_pairs<std::string, &kSlkSinglePairsMeta>(L, slk_single_pairs_iter,
        [&](std::vector<std::string>& keys) { if (single) single->collect_keys(keys); });
}

static void push_slk_single_proxy(lua_State* L, const slk::SlkSingle& single) {
    begin_proxy_table(L);
    lua_pushlightuserdata(L, const_cast<slk::SlkSingle*>(&single));
    lua_newtable(L);
    lua_pushcclosure(L, slk_single_index, 2);
    lua_setfield(L, -2, "__index");
    set_field(L, -1, "__newindex", noop_cfunc);
    lua_pushlightuserdata(L, const_cast<slk::SlkSingle*>(&single));
    lua_pushcclosure(L, slk_single_pairs, 1);
    lua_setfield(L, -2, "__pairs");
    lua_setmetatable(L, -2);
}

static uint32_t bswap_slk_id(uint32_t v) noexcept {
    return ((v >> 24) & 0xFFu) | (((v >> 16) & 0xFFu) << 8) | (((v >> 8) & 0xFFu) << 16) | ((v & 0xFFu) << 24);
}

static uint32_t lua_key_to_slk_id(lua_State* L, int idx) {
    if (const int t = lua_type(L, idx); t == LUA_TSTRING) {
        size_t len = 0;
        const char* s = lua_tolstring(L, idx, &len);
        if (s && len == 4) return slk::ObjectManager::str_to_id({ s, 4 });
        char* end_ptr = nullptr;
        if (s) {
            const unsigned long v = std::strtoul(s, &end_ptr, 10);
            if (end_ptr && !*end_ptr) return bswap_slk_id(static_cast<uint32_t>(v));
        }
    } else if (t == LUA_TNUMBER) {
        return bswap_slk_id(static_cast<uint32_t>(lua_tointeger(L, idx)));
    }
    return 0;
}

static int slk_table_index(lua_State* L) {
    if (g_clearing_lua_state) return 0;
    const int cache_idx = lua_upvalueindex(2);
    const bool has_cache = lua_istable(L, cache_idx) && !lua_isnoneornil(L, 2);
    if (has_cache && cache_get(L, cache_idx, 2)) return 1;

    const auto type = static_cast<slk::CATALOG_TYPE>(lua_tointeger(L, lua_upvalueindex(1)));
    const slk::SlkSingle* found = nullptr;
    const int kt = lua_type(L, 2);
    size_t s_len = 0;
    const char* s_ptr = (kt == LUA_TSTRING) ? lua_tolstring(L, 2, &s_len) : nullptr;
    const uint32_t id = (type != slk::CATALOG_TYPE::MISC || kt == LUA_TNUMBER) ? lua_key_to_slk_id(L, 2) : 0u;
    try {
        if (type == slk::CATALOG_TYPE::MISC) {
            if ((kt != LUA_TSTRING || !s_ptr || !s_len) && (kt != LUA_TNUMBER || !id)) return 0;
            const auto& misc_tbl = get_slk_manager().load_misc();
            const std::string key = (kt == LUA_TSTRING) ? std::string(s_ptr, s_len) : slk::ObjectManager::id_to_str(id);
            if (auto it = misc_tbl.find(key); it != misc_tbl.end()) found = &it->second;
        } else if (id != 0u) {
            const auto& tbl = get_slk_manager().load(type);
            if (auto it = tbl.find(id); it != tbl.end()) found = &it->second;
        }
    } catch (...) { return 0; }
    if (!found) return 0;

    if (has_cache) {
        if (lua_rawgetp(L, cache_idx, found) == LUA_TNIL) {
            lua_pop(L, 1);
            push_slk_single_proxy(L, *found);
            lua_pushvalue(L, -1);
            lua_rawsetp(L, cache_idx, found);
        }
        cache_put(L, cache_idx, 2, -1);
        return 1;
    }
    push_slk_single_proxy(L, *found);
    return 1;
}

static int slk_table_pairs_iter(lua_State* L) {
    return owned_vec_table_iter<uint32_t>(L, kSlkTablePairsMeta, [](lua_State* S, uint32_t raw_id) {
        char buf[4];
        std::memcpy(buf, &raw_id, 4);
        lua_pushlstring(S, buf, 4);
    });
}

template <typename KeyT, typename MapT>
static void collect_map_keys(std::vector<KeyT>& out, const MapT& tbl) {
    out.reserve(tbl.size());
    for (const auto& kv : tbl) out.push_back(kv.first);
}

static int slk_table_pairs(lua_State* L) {
    if (g_clearing_lua_state) return push_empty_pairs(L);
    const auto type = static_cast<slk::CATALOG_TYPE>(lua_tointeger(L, lua_upvalueindex(1)));
    if (type == slk::CATALOG_TYPE::MISC) {
        return make_sorted_pairs<std::string, &kSlkSinglePairsMeta>(L, slk_single_pairs_iter,
            [](auto& keys) { collect_map_keys(keys, get_slk_manager().load_misc()); });
    }
    return make_sorted_pairs<uint32_t, &kSlkTablePairsMeta>(L, slk_table_pairs_iter,
        [&](auto& ids) { collect_map_keys(ids, get_slk_manager().load(type)); });
}

static int open_jass_slk(lua_State* L) {
    lua_newtable(L);
    static constexpr const char* kNames[8] = {
        "ability", "buff", "unit", "item", "upgrade", "doodad", "destructable", "misc"
    };
    for (int i = 0; i < 8; ++i) {
        begin_proxy_table(L);
        lua_pushinteger(L, i);
        lua_newtable(L);
        lua_pushcclosure(L, slk_table_index, 2);
        lua_setfield(L, -2, "__index");
        set_field(L, -1, "__newindex", noop_cfunc);
        lua_pushinteger(L, i);
        lua_pushcclosure(L, slk_table_pairs, 1);
        lua_setfield(L, -2, "__pairs");
        lua_setmetatable(L, -2);
        lua_setfield(L, -2, kNames[i]);
    }
    return 1;
}

// ============================================================================
// 8. jass.console & 9. jass.debug
// ============================================================================

static bool g_console_opened = false, g_console_allocated_by_us = false;

static void console_enable(bool enable) {
    if (!enable) {
        if (g_console_allocated_by_us && GetConsoleWindow()) FreeConsole();
        g_console_allocated_by_us = g_console_opened = g_runtime.console = false;
        return;
    }
    HWND existing = GetConsoleWindow();
    if (!existing && AllocConsole()) { g_console_allocated_by_us = true; existing = GetConsoleWindow(); }
    if (existing && !g_console_opened) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONIN$", "r", stdin);
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
        SetConsoleOutputCP(CP_UTF8);
    }
    g_runtime.console = g_console_opened = (existing != nullptr);
}

static void console_printf(const char* fmt, ...) {
    if (!g_console_opened && !g_runtime.console) return;
    if (!g_console_opened || !GetConsoleWindow()) console_enable(true);
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::fflush(stdout);
}

static int console_write(lua_State* L) {
    size_t len = 0;
    if (const char* s = push_joined_args_line(L, lua_gettop(L), &len); s && len > 0) {
        std::fwrite(s, 1, len, stdout);
        std::fflush(stdout);
    }
    lua_pop(L, 1);
    return 0;
}

static int console_index(lua_State* L) {
    const char* k = lua_tostring(L, 2);
    if (!k) return 0;
    if (std::strcmp(k, "enable") == 0) {
        g_runtime.console = g_console_opened = g_console_opened && (GetConsoleWindow() != nullptr);
        return ret_bool(L, g_console_opened);
    }
    if (std::strcmp(k, "write") == 0) { lua_pushcfunction(L, console_write); return 1; }
    if (std::strcmp(k, "read") == 0)  { lua_pushcfunction(L, noop_cfunc); return 1; }
    return 0;
}

static int console_newindex(lua_State* L) {
    if (const char* k = !g_clearing_lua_state ? lua_tostring(L, 2) : nullptr; k && std::strcmp(k, "enable") == 0) {
        console_enable(lua_toboolean(L, 3) != 0);
    }
    return 0;
}

static int debug_h2i(lua_State* L) { return ret_int(L, static_cast<lua_Integer>(lua_tohandle(L, 1))); }
static int debug_i2h(lua_State* L) { lua_pushhandle(L, static_cast<uint32_t>(luaL_checkinteger(L, 1))); return 1; }

static int debug_gchash(lua_State* L) {
    luaL_checkany(L, 1);
    const lua_Integer h = luaL_checkinteger(L, 2);
    if (const int t = lua_type(L, 1); t == LUA_TTABLE || t == LUA_TFUNCTION || t == LUA_TUSERDATA || t == LUA_TTHREAD) {
        lua_pushinteger(L, h);
        lua_setgchash(L, 1);
    }
    return 0;
}

static int32_t query_jass_handle_stat_raw(bool count_live) noexcept {
    __try {
        const uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
        if (!is_valid_ptr(vm)) return 0;
        const uintptr_t p = *reinterpret_cast<const uintptr_t*>(vm + 0x28A4);
        const uintptr_t htbl = is_valid_ptr(p) ? rd<uintptr_t>(p) : 0u;
        if (!is_valid_ptr(htbl)) return 0;
        const uint32_t max_cnt = rd<uint32_t>(htbl, 0x198);
        if (!count_live) return static_cast<int32_t>(max_cnt);
        const uintptr_t arr = rd<uintptr_t>(htbl, 0x19C);
        int32_t count = 0;
        if (is_valid_ptr(arr) && max_cnt <= 0x1000000u) {
            for (uint32_t i = 0; i < max_cnt; ++i) if (rd<uintptr_t>(arr, static_cast<ptrdiff_t>(i * 12u + 4u)) != 0) ++count;
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static int debug_handlemax(lua_State* L)   { return ret_int(L, g_clearing_lua_state ? 0 : query_jass_handle_stat_raw(false)); }
static int debug_handlecount(lua_State* L) { return ret_int(L, g_clearing_lua_state ? 0 : query_jass_handle_stat_raw(true)); }
static int debug_currentpos(lua_State* L)  { return ret_int(L, jass_vm_ready() ? static_cast<lua_Integer>(get_current_jass_pos()) : 0); }

template <void (*Fn)(uint32_t)>
static int debug_handle_rc(lua_State* L) {
    if (!g_clearing_lua_state) if (const uint32_t h = lua_tohandle(L, 1)) Fn(h);
    return 0;
}

static int open_jass_debug(lua_State* L) {
    static const luaL_Reg kFuncs[] = {
        { "functiondef", empty_table_cfunc }, { "globaldef", empty_table_cfunc }, { "handledef", empty_table_cfunc },
        { "currentpos", debug_currentpos }, { "handlemax", debug_handlemax }, { "handlecount", debug_handlecount },
        { "h2i", debug_h2i }, { "i2h", debug_i2h },
        { "handle_ref", debug_handle_rc<safe_handle_ref> }, { "handle_unref", debug_handle_rc<safe_handle_unref> },
        { "gchash", debug_gchash }, { nullptr, nullptr }
    };
    luaL_newlib(L, kFuncs);
    return 1;
}

// ============================================================================
// 10. jass.message (1.27a verified offsets & C-ABI message_dispatch filter)
// ============================================================================

static uintptr_t get_war3_127a_game_base() noexcept;

static const char* const kJassMessageHandleKey = "_JASS_MESSAGE_HANDLE";
static bool g_msg_hook_installed = false, g_order_debug_enabled = false;
static int g_msg_dispatch_depth = 0;

static uintptr_t get_gameui_127a_safe(uintptr_t game_base) noexcept {
    if (!is_valid_ptr(game_base)) return 0;
    __try {
        const uintptr_t ui = rd<uintptr_t>(game_base, 0xBE6350);
        return is_valid_ptr(ui) ? ui : get_war3_searcher().get_gameui(0, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static uintptr_t get_selected_unit_obj_safe() noexcept {
    __try {
        const uintptr_t lp = player::local();
        const uintptr_t sel = is_valid_ptr(lp) ? ydbase_player_selection(lp) : 0u;
        return rd_chain(sel, { 0x1E0 });
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static bool commit_vec3(uint32_t ok, float x, float y, float z, float* ox, float* oy, float* oz) noexcept {
    if (!ok || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    *ox = x; *oy = y; *oz = z;
    return true;
}

static bool screen_to_world_127a_raw(float ui_x, float ui_y, float* out_x, float* out_y, float* out_z) noexcept {
    if (!out_x || !out_y || !out_z) return false;
    *out_x = *out_y = *out_z = 0.0f;
    const uintptr_t game_base = get_war3_127a_game_base();
    if (!game_base) return false;
    __try {
        const uintptr_t world_frame = rd_chain(get_gameui_127a_safe(game_base), { 0x3BC });
        if (!world_frame) return false;
        uint32_t hit_buf[16] = {};
        hit_buf[0] = 2u; // 1.27a terrain raycast mask (matches Game+0x364C9A)
        auto fn = reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uintptr_t, float, float, uint32_t*, uint32_t, uint32_t)>(game_base + 0x366950u);
        const uint32_t ok = fn(world_frame, 0u, ui_x, ui_y, hit_buf, 1u, 0u);
        float w[3] = {};
        std::memcpy(w, &hit_buf[4], sizeof(w));
        return commit_vec3(ok, w[0], w[1], w[2], out_x, out_y, out_z);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool world_to_screen_127a_raw(float wx, float wy, float wz, float* out_x, float* out_y, float* out_z) noexcept {
    const uintptr_t game_base = (out_x && out_y && out_z) ? get_war3_127a_game_base() : 0u;
    if (!game_base) return false;
    __try {
        if (!is_valid_ptr(get_gameui_127a_safe(game_base))) return false;
        float xy[2] = {}, depth = 0.0f;
        const uint32_t ok = reinterpret_cast<uint32_t(__fastcall*)(float*, float*, float, float, float)>(game_base + 0x358F90u)(xy, &depth, wx, wy, wz);
        return commit_vec3(ok, xy[0], xy[1], depth, out_x, out_y, out_z);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool unit_overhead_127a_raw(uint32_t unit_handle, float* out_x, float* out_y, float* out_z) noexcept {
    const uintptr_t game_base = (unit_handle && out_x && out_y && out_z) ? get_war3_127a_game_base() : 0u;
    if (!game_base) return false;
    __try {
        const uintptr_t unit_obj = is_valid_ptr(get_gameui_127a_safe(game_base)) ? handle_to_object(unit_handle) : 0u;
        if (!is_valid_ptr(unit_obj)) return false;
        float xy[2] = {}, depth = 0.0f;
        const uint32_t ok = reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, float*, float*)>(game_base + 0x358CF0u)(unit_obj, xy, &depth);
        return commit_vec3(ok, xy[0], xy[1], depth, out_x, out_y, out_z);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool read_button_info_127a_raw(int x, int y, uint32_t* out_ability, uint32_t* out_order, uint32_t* out_flags) noexcept {
    const uintptr_t game_base = (x >= 0 && x <= 3 && y >= 0 && y <= 2) ? get_war3_127a_game_base() : 0u;
    if (!game_base) return false;
    __try {
        const uintptr_t info = rd_chain(get_gameui_127a_safe(game_base),
            { 0x3C8, 0x154, static_cast<ptrdiff_t>(y * 16 + 8), static_cast<ptrdiff_t>(x * 4), 0x190 });
        if (!info) return false;
        if (out_ability) *out_ability = rd<uint32_t>(info, 4);
        if (out_order)   *out_order   = rd<uint32_t>(info, 8);
        if (out_flags)   *out_flags   = rd<uint32_t>(info, 0x10) & 0x3FFu;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

enum class OrderKind { Immediate, Point, Target };

static bool call_order_127a_raw(OrderKind kind, uint32_t order, float x, float y, uint32_t target_h, uint32_t flags) noexcept {
    const uintptr_t game_base = get_war3_127a_game_base();
    if (!game_base || !get_selected_unit_obj_safe()) return false;
    __try {
        if (kind == OrderKind::Immediate) {
            reinterpret_cast<void(__fastcall*)(uint32_t, uintptr_t, uint32_t)>(game_base + 0x69FFA0u)(order, 0u, flags);
        } else if (kind == OrderKind::Point) {
            reinterpret_cast<void(__fastcall*)(uint32_t, uintptr_t, float*, float*, uint32_t)>(game_base + 0x69FCD0u)(order, 0u, &x, &y, flags);
        } else {
            reinterpret_cast<void(__fastcall*)(uint32_t, uintptr_t, float*, float*, uintptr_t, uint32_t)>(
                game_base + 0x69FEB0u)(order, 0u, &x, &y, target_h ? handle_to_object(target_h) : 0u, flags);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct CapturedMsgFields {
    uint32_t msg_id = 0, code = 0, state = 0, repeats = 0, time = 0, ability = 0, order = 0;
    float x = 0.0f, y = 0.0f;
    bool has_ability_info = false, valid = false;
};

static bool capture_game_msg_raw(uintptr_t msg, CapturedMsgFields& out) noexcept {
    if (!is_valid_ptr(msg)) return false;
    __try {
        out = {};
        out.msg_id = rd<uint32_t>(msg, 0x08);
        switch (out.msg_id) {
        case 0x40060064u: case 0x40060066u:
            out.code = rd<uint32_t>(msg, 0x10);
            out.state = rd<uint32_t>(msg, 0x14);
            out.repeats = rd<uint32_t>(msg, 0x18);
            out.time = rd<uint32_t>(msg, 0x1C);
            break;
        case 0x001A0068u:
            out.code = rd<uint32_t>(msg, 0x28);
            out.x = rd<float>(msg, 0x1C);
            out.y = rd<float>(msg, 0x20);
            break;
        case 0x400500C9u:
            break;
        case 0x00030064u:
            out.code = rd<uint32_t>(msg, 0x10);
            if (const uintptr_t info = rd_chain(msg, { 0x0C, 0x190 })) {
                out.ability = rd<uint32_t>(info, 4);
                out.order = rd<uint32_t>(info, 8);
                out.has_ability_info = true;
            }
            break;
        default: return false;
        }
        return out.valid = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { out.valid = false; return false; }
}

static void writeback_key_msg_raw(uintptr_t msg, uint32_t code, uint32_t state) noexcept {
    if (!is_valid_ptr(msg)) return;
    __try {
        *reinterpret_cast<uint32_t*>(msg + 0x10u) = code;
        *reinterpret_cast<uint32_t*>(msg + 0x14u) = state;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static bool dispatch_game_msg_to_lua(uintptr_t msg, const CapturedMsgFields& f) {
    lua_State* L = g_main_L;
    if (!L || g_clearing_lua_state || g_msg_dispatch_depth > 4) return true;
    const DWORD owner_tid = g_lua_owner_tid.load(std::memory_order_acquire);
    if ((owner_tid != 0 && owner_tid != GetCurrentThreadId()) || !lua_checkstack(L, 10)) return true;

    ScopedDepth depth_guard(g_msg_dispatch_depth);
    const int saved_top = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, kJassMessageHandleKey);
    if (!lua_isfunction(L, -1)) { lua_settop(L, saved_top); return true; }

    lua_newtable(L);
    const int tbl = lua_gettop(L);
    const bool is_key = (f.msg_id == 0x40060064u || f.msg_id == 0x40060066u);
    if (f.msg_id != 0x400500C9u) set_field(L, tbl, "code", f.code);
    switch (f.msg_id) {
    case 0x40060064u: case 0x40060066u:
        set_field(L, tbl, "type", f.msg_id == 0x40060064u ? "key_down" : "key_up");
        set_field(L, tbl, "state", f.state);
        set_field(L, tbl, "repeats", f.repeats);
        set_field(L, tbl, "time", f.time);
        break;
    case 0x001A0068u:
        set_field(L, tbl, "type", "mouse_down");
        set_field(L, tbl, "x", f.x);
        set_field(L, tbl, "y", f.y);
        break;
    case 0x400500C9u: set_field(L, tbl, "type", "mouse_up"); break;
    case 0x00030064u:
        set_field(L, tbl, "type", "mouse_ability");
        if (f.has_ability_info) {
            set_field(L, tbl, "ability", f.ability);
            set_field(L, tbl, "order", f.order);
        }
        break;
    }

    lua_pushvalue(L, tbl);
    lua_insert(L, tbl - 1);
    if (safe_call(L, 1, 1, true) != LUA_OK) { lua_settop(L, saved_top); return true; }

    const bool allow = (lua_toboolean(L, -1) != 0);
    lua_pop(L, 1);
    if (allow && is_key) {
        auto read_u32 = [&](const char* k) {
            lua_getfield(L, -1, k);
            const auto v = static_cast<uint32_t>(lua_to_jass_int32(L, -1));
            lua_pop(L, 1);
            return v;
        };
        writeback_key_msg_raw(msg, read_u32("code"), read_u32("state"));
    }
    lua_settop(L, saved_top);
    return allow;
}

static bool __fastcall jass_message_filter(uintptr_t, uintptr_t, uintptr_t msg) {
    if (g_clearing_lua_state || !g_main_L || !g_msg_hook_installed) return true;
    CapturedMsgFields f;
    return !capture_game_msg_raw(msg, f) || dispatch_game_msg_to_lua(msg, f);
}

static void set_msg_hook_installed(bool enable) noexcept {
    if (enable == g_msg_hook_installed) return;
    if (enable) ydbase_message_add_filter(&jass_message_filter);
    else ydbase_message_remove_filter(&jass_message_filter);
    g_msg_hook_installed = enable;
}

template <typename Fn>
static int call_push_vec3(lua_State* L, Fn&& fn) {
    float x = 0, y = 0, z = 0;
    if (g_clearing_lua_state || !fn(&x, &y, &z)) return 0;
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    return 3;
}

static int msg_mouse(lua_State* L) {
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    if (!g_clearing_lua_state) {
        HWND hwnd = (g_hwnd && IsWindow(g_hwnd)) ? g_hwnd : GetActiveWindow();
        if (!hwnd || !IsWindow(hwnd)) hwnd = FindWindowW(L"Warcraft III", nullptr);
        POINT pt{};
        RECT rc{};
        if (hwnd && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt) && GetClientRect(hwnd, &rc)) {
            const float w = static_cast<float>(rc.right - rc.left), h = static_cast<float>(rc.bottom - rc.top);
            if (w > 0.0f && h > 0.0f) {
                screen_to_world_127a_raw((static_cast<float>(pt.x - rc.left) / w) * 0.8f,
                                         (1.0f - (static_cast<float>(pt.y - rc.top) / h)) * 0.6f, &wx, &wy, &wz);
            }
        }
    }
    lua_pushnumber(L, wx);
    lua_pushnumber(L, wy);
    return 2;
}

static int msg_screen_to_world(lua_State* L) {
    return call_push_vec3(L, [&](float* x, float* y, float* z) { return screen_to_world_127a_raw(lua_toreal(L, 1), lua_toreal(L, 2), x, y, z); });
}
static int msg_world_to_screen(lua_State* L) {
    const float wz = lua_isnoneornil(L, 3) ? 0.0f : lua_toreal(L, 3);
    return call_push_vec3(L, [&](float* x, float* y, float* z) { return world_to_screen_127a_raw(lua_toreal(L, 1), lua_toreal(L, 2), wz, x, y, z); });
}
static int msg_unit_overhead(lua_State* L) {
    return call_push_vec3(L, [&](float* x, float* y, float* z) { return unit_overhead_127a_raw(lua_tohandle(L, 1), x, y, z); });
}
static int msg_button(lua_State* L) {
    uint32_t ab = 0, ord = 0, fl = 0;
    if (g_clearing_lua_state || !read_button_info_127a_raw(lua_to_jass_int32(L, 1), lua_to_jass_int32(L, 2), &ab, &ord, &fl)) return 0;
    lua_pushinteger(L, ab);
    lua_pushinteger(L, ord);
    lua_pushinteger(L, fl);
    return 3;
}
static int msg_selection(lua_State* L) {
    const uintptr_t obj = jass_vm_ready() ? get_selected_unit_obj_safe() : 0;
    if (!obj) return ret_nil(L);
    lua_pushhandle(L, object_to_handle(obj));
    return 1;
}

template <OrderKind Kind>
static int msg_order_fn(lua_State* L) {
    if (g_clearing_lua_state) return ret_bool(L, false);
    const uint32_t order = static_cast<uint32_t>(lua_to_jass_int32(L, 1));
    const float x = (Kind != OrderKind::Immediate) ? lua_toreal(L, 2) : 0.0f;
    const float y = (Kind != OrderKind::Immediate) ? lua_toreal(L, 3) : 0.0f;
    const uint32_t target_h = (Kind == OrderKind::Target) ? lua_tohandle(L, 4) : 0u;
    const uint32_t flags = static_cast<uint32_t>(lua_to_jass_int32(L, Kind == OrderKind::Immediate ? 2 : (Kind == OrderKind::Point ? 4 : 5)));
    if (g_order_debug_enabled) {
        if constexpr (Kind == OrderKind::Immediate) console_printf("[jass.message] order_immediate(%u, %u)\n", order, flags);
        else if constexpr (Kind == OrderKind::Point) console_printf("[jass.message] order_point(%u, %.2f, %.2f, %u)\n", order, x, y, flags);
        else console_printf("[jass.message] order_target(%u, %.2f, %.2f, 0x%X, %u)\n", order, x, y, target_h, flags);
    }
    return ret_bool(L, call_order_127a_raw(Kind, order, x, y, target_h, flags));
}

static int msg_order_enable_debug(lua_State* L) {
    g_order_debug_enabled = lua_isnone(L, 1) || lua_toboolean(L, 1) != 0;
    return 0;
}

static int msg_index(lua_State* L) {
    const char* key = lua_tostring(L, 2);
    if (!key || std::strcmp(key, "hook") != 0) return 0;
    lua_getfield(L, LUA_REGISTRYINDEX, kJassMessageHandleKey);
    return 1;
}

static int msg_newindex(lua_State* L) {
    const char* key = !g_clearing_lua_state ? lua_tostring(L, 2) : nullptr;
    if (!key || std::strcmp(key, "hook") != 0) return 0;
    const bool is_fn = lua_isfunction(L, 3) != 0;
    if (!is_fn && !lua_isnil(L, 3)) return 0;
    if (!is_fn) set_msg_hook_installed(false);
    lua_pushvalue(L, 3);
    lua_setfield(L, LUA_REGISTRYINDEX, kJassMessageHandleKey);
    if (is_fn) set_msg_hook_installed(true);
    return 0;
}

static int open_jass_message(lua_State* L) {
    push_proxy_table(L, msg_index, msg_newindex);
    lua_createtable(L, 0, 96);
    auto add_seq = [&](const char* fmt, int start, int count, int base_code) {
        char buf[16]{};
        for (int i = 0; i < count; ++i) {
            std::snprintf(buf, sizeof(buf), fmt, start + i);
            set_field(L, -1, buf, base_code + i);
        }
    };
    add_seq("%c", '0', 10, 0x30);
    add_seq("NUMPAD%d", 0, 10, 0x101);
    add_seq("%c", 'A', 26, 0x41);
    add_seq("F%d", 1, 12, 0x300);

    static constexpr struct { const char* name; int code; } kSpecialKeys[] = {
        { "SHIFT", 0x0 }, { "CTRL", 0x1 }, { "ALT", 0x2 }, { "SPACE", 0x20 }, { "TILDE", 0x100 },
        { "ADD", 0x10B }, { "SUBTRACT", 0x10C }, { "MULTIPLY", 0x10D }, { "DIVIDE", 0x10E }, { "DECIMAL", 0x10F },
        { "OEM_PLUS", 0x110 }, { "OEM_MINUS", 0x111 }, { "OEM_OBRACKE", 0x112 }, { "OEM_CBRACKE", 0x113 },
        { "OEM_BACKSLASH", 0x114 }, { "OEM_SEMICOLON", 0x115 }, { "OEM_SQUOTMARKS", 0x116 },
        { "OEM_COMMA", 0x117 }, { "OEM_PERIOD", 0x118 }, { "OEM_SLASH", 0x119 },
        { "ESC", 0x200 }, { "ENTER", 0x201 }, { "BACKSPACE", 0x202 }, { "TAB", 0x203 },
        { "RIGHT", 0x204 }, { "UP", 0x205 }, { "LEFT", 0x206 }, { "DOWN", 0x207 },
        { "INSERT", 0x208 }, { "DELETE", 0x209 }, { "HOME", 0x20A }, { "END", 0x20B },
        { "PAGEUP", 0x20C }, { "PAGEDOWN", 0x20D }, { "CAPSLOCK", 0x20E }, { "NUMLOCK", 0x20F },
        { "SCROLLLOCK", 0x210 }, { "PAUSE", 0x211 }, { "PRINTSCREEN", 0x212 },
    };
    for (const auto& k : kSpecialKeys) set_field(L, -1, k.name, k.code);
    lua_setfield(L, -2, "keyboard");
    static const luaL_Reg kFuncs[] = {
        { "button", msg_button }, { "mouse", msg_mouse },
        { "order_immediate", msg_order_fn<OrderKind::Immediate> },
        { "order_point", msg_order_fn<OrderKind::Point> },
        { "order_target", msg_order_fn<OrderKind::Target> },
        { "order_enable_debug", msg_order_enable_debug }, { "selection", msg_selection },
        { "world_to_screen", msg_world_to_screen }, { "screen_to_world", msg_screen_to_world },
        { "unit_overhead", msg_unit_overhead }, { nullptr, nullptr }
    };
    luaL_setfuncs(L, kFuncs, 0);
    return 1;
}

// ============================================================================
// 11. jass.bignum
// ============================================================================

static const char* const kBigNumMeta = "jass.bignum";

static int64_t parse_bignum_arg(lua_State* L, int idx, bool optional) {
    if (auto* p = static_cast<int64_t*>(luaL_testudata(L, idx, kBigNumMeta))) {
        if (lua_rawlen(L, idx) == sizeof(int64_t)) return *p;
        return luaL_argerror(L, idx, "invalid bignum userdata");
    }
    const int t = lua_type(L, idx);
    if (t == LUA_TNONE || t == LUA_TNIL) return optional ? 0 : luaL_argerror(L, idx, "number or string expected");
    if (t == LUA_TSTRING) {
        const char* p = lua_tostring(L, idx);
        if (!p) return 0;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        const char* sign_pos = p;
        if (*p == '+' || *p == '-') ++p;
        return std::strtoll(sign_pos, nullptr, (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) ? 16 : 10);
    }
    if (t == LUA_TNUMBER) {
        if (lua_isinteger(L, idx)) return static_cast<int64_t>(lua_tointeger(L, idx));
        const double d = lua_tonumber(L, idx);
        if (!std::isfinite(d)) return 0;
        return d < -9223372036854775808.0 ? INT64_MIN : (d >= 9223372036854775808.0 ? INT64_MAX : static_cast<int64_t>(d));
    }
    return static_cast<int64_t>(luaL_checkinteger(L, idx));
}

static int push_bignum_val(lua_State* L, int64_t v) {
    *static_cast<int64_t*>(lua_newuserdata(L, sizeof(int64_t))) = v;
    luaL_setmetatable(L, kBigNumMeta);
    return 1;
}

static int bignum_new(lua_State* L) { return push_bignum_val(L, parse_bignum_arg(L, 1, true)); }

enum class BnOp { Add, Sub, Mul, Div, Mod, Pow, Unm, Eq, Lt, Le };

template <BnOp Op>
static int bignum_op(lua_State* L) {
    const int64_t a = parse_bignum_arg(L, 1, false);
    if constexpr (Op == BnOp::Unm) return push_bignum_val(L, static_cast<int64_t>(0ULL - static_cast<uint64_t>(a)));
    const int64_t b = parse_bignum_arg(L, 2, false);
    if constexpr (Op == BnOp::Add) return push_bignum_val(L, static_cast<int64_t>(static_cast<uint64_t>(a) + static_cast<uint64_t>(b)));
    if constexpr (Op == BnOp::Sub) return push_bignum_val(L, static_cast<int64_t>(static_cast<uint64_t>(a) - static_cast<uint64_t>(b)));
    if constexpr (Op == BnOp::Mul) return push_bignum_val(L, static_cast<int64_t>(static_cast<uint64_t>(a) * static_cast<uint64_t>(b)));
    if constexpr (Op == BnOp::Div) return push_bignum_val(L, b == 0 ? 0 : (a == INT64_MIN && b == -1 ? INT64_MIN : a / b));
    if constexpr (Op == BnOp::Mod) return push_bignum_val(L, (b == 0 || (a == INT64_MIN && b == -1)) ? 0 : (a % b));
    if constexpr (Op == BnOp::Eq)  return ret_bool(L, a == b);
    if constexpr (Op == BnOp::Lt)  return ret_bool(L, a < b);
    if constexpr (Op == BnOp::Le)  return ret_bool(L, a <= b);
    if constexpr (Op == BnOp::Pow) {
        if (b < 0) return push_bignum_val(L, a == 1 ? 1 : (a == -1 ? ((b & 1) ? -1 : 1) : 0));
        uint64_t res = 1ULL, base = static_cast<uint64_t>(a), exp = static_cast<uint64_t>(b);
        while (exp > 0) { if (exp & 1ULL) res *= base; if ((exp >>= 1) > 0) base *= base; }
        return push_bignum_val(L, static_cast<int64_t>(res));
    }
}

static int bignum_tostring(lua_State* L) {
    char buf[32];
    const int n = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(parse_bignum_arg(L, 1, false)));
    lua_pushlstring(L, buf, n > 0 ? static_cast<size_t>(n) : 0);
    return 1;
}
static int bignum_tonumber(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(parse_bignum_arg(L, 1, false)));
    return 1;
}

static int open_jass_bignum(lua_State* L) {
    static const luaL_Reg kMeta[] = {
        { "__add", bignum_op<BnOp::Add> }, { "__sub", bignum_op<BnOp::Sub> },
        { "__mul", bignum_op<BnOp::Mul> }, { "__div", bignum_op<BnOp::Div> },
        { "__idiv", bignum_op<BnOp::Div> }, { "__mod", bignum_op<BnOp::Mod> },
        { "__pow", bignum_op<BnOp::Pow> }, { "__unm", bignum_op<BnOp::Unm> },
        { "__eq", bignum_op<BnOp::Eq> }, { "__lt", bignum_op<BnOp::Lt> },
        { "__le", bignum_op<BnOp::Le> }, { "__tostring", bignum_tostring }, { nullptr, nullptr }
    };
    init_locked_metatable(L, kBigNumMeta, kMeta);
    lua_pop(L, 1);
    static const luaL_Reg kFuncs[] = {
        { "new", bignum_new }, { "tonumber", bignum_tonumber }, { "tostring", bignum_tostring }, { nullptr, nullptr }
    };
    luaL_newlib(L, kFuncs);
    return 1;
}

// ============================================================================
// 12. jass.log & Safe Relative Write Path Validation
// ============================================================================

template <size_t N>
static bool str_in_list(std::string_view s, const char* const (&list)[N]) noexcept {
    for (const char* item : list) if (s == item) return true;
    return false;
}

static std::filesystem::path narrow_to_path(const std::string& s) noexcept {
    if (s.empty()) return {};
    try {
        std::wstring w = wc3_common::Utf8OrAcpToWide(s);
        if (w.empty()) { w.reserve(s.size()); for (unsigned char c : s) w.push_back(static_cast<wchar_t>(c)); }
        return std::filesystem::path(std::move(w));
    } catch (...) { return {}; }
}

static bool is_safe_lua_relative_segments(
    const std::string& raw_path, std::string* out_first_clean, std::string* out_last_clean, bool allow_tilde = false) noexcept {
    try {
        if (raw_path.empty() || raw_path.size() > 512) return false;
        if (raw_path.front() == '/' || raw_path.front() == '\\' || raw_path.back() == '/' || raw_path.back() == '\\') return false;
        for (unsigned char c : raw_path) {
            if (c < 0x20 || c == ':' || c == '*' || c == '?' || c == '"' ||
                c == '<' || c == '>' || c == '|' || (!allow_tilde && c == '~')) return false;
        }
        static constexpr const char* kDevices[] = { "con", "prn", "aux", "nul" };
        std::string first_clean, last_clean;
        int seg_count = 0;
        for (size_t start = 0; start <= raw_path.size(); ) {
            const size_t sep = raw_path.find_first_of("/\\", start);
            const size_t end = (sep == std::string::npos) ? raw_path.size() : sep;
            std::string seg = raw_path.substr(start, end - start);
            start = end + 1;
            if (seg.empty()) continue;
            if (seg == "." || seg == "..") return false;
            while (!seg.empty() && (seg.back() == ' ' || seg.back() == '.')) seg.pop_back();
            if (seg.empty() || seg == "." || seg == "..") return false;
            wc3_common::ToLowerAsciiInPlace(seg);
            const std::string_view stem(seg.data(), (std::min)(seg.size(), seg.find('.')));
            if (str_in_list(stem, kDevices) ||
                (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) &&
                 stem[3] >= '1' && stem[3] <= '9')) return false;
            if (seg_count++ == 0) first_clean = seg;
            last_clean = std::move(seg);
        }
        if (last_clean.empty()) return false;
        const std::filesystem::path fp = narrow_to_path(raw_path);
        if (fp.empty() || fp.is_absolute() || fp.has_root_name() || fp.has_root_directory()) return false;
        if (out_first_clean) *out_first_clean = (seg_count > 1) ? std::move(first_clean) : std::string{};
        if (out_last_clean) *out_last_clean = std::move(last_clean);
        return true;
    } catch (...) { return false; }
}

static bool is_safe_lua_write_path(const std::string& raw_path) noexcept {
    try {
        std::string first_clean, last_clean;
        if (!is_safe_lua_relative_segments(raw_path, &first_clean, &last_clean)) return false;
        static constexpr const char* kBlockedRoots[] = {
            "war3launch", "extensions", "mods", "plugin", "plugins",
            "fonts", "stormbreaker", "backups", "japi", "ydwe", "bin", "share"
        };
        static constexpr const char* kBlockedNames[] = {
            "dz_w3_plugin.ini", "assist.ini", "warcrafthelper.ini",
            "config.json", "everconfig.cfg", "customkeys.txt", "wfe.ini", "stormbreaker.ini"
        };
        static constexpr const char* kBlockedExts[] = {
            ".exe", ".dll", ".mix", ".asi", ".bat", ".cmd", ".ps1", ".vbs", ".vbe", ".js", ".jse",
            ".wsf", ".wsh", ".msc", ".msi", ".msp", ".com", ".scr", ".hta", ".pif", ".cpl", ".jar",
            ".reg", ".lnk", ".scf", ".url", ".sys", ".drv", ".ocx", ".m3d", ".flt", ".rib", ".cfg",
            ".mpq", ".w3x", ".w3m", ".w3n", ".ttf", ".otf", ".ttc", ".fon"
        };
        if ((!first_clean.empty() && str_in_list(first_clean, kBlockedRoots)) || str_in_list(last_clean, kBlockedNames)) return false;
        if (const size_t dot = last_clean.rfind('.'); dot != std::string::npos &&
            str_in_list(std::string_view(last_clean).substr(dot), kBlockedExts)) return false;
        return true;
    } catch (...) { return false; }
}

template <typename QueryFn>
static bool query_win32_wide_str(QueryFn&& fn, std::wstring& out) {
    const DWORD needed = fn(nullptr, 0);
    if (!needed) return false;
    std::wstring buf(static_cast<size_t>(needed), L'\0');
    const DWORD written = fn(buf.data(), needed);
    if (!written || written >= needed) return false;
    buf.resize(static_cast<size_t>(written));
    out = std::move(buf);
    return true;
}

static bool resolve_existing_long_path(const std::wstring& in, std::wstring& out) {
    return !in.empty() && query_win32_wide_str([&](wchar_t* b, DWORD n) { return GetLongPathNameW(in.c_str(), b, n); }, out);
}

static bool resolve_handle_final_path(HANDLE h, std::wstring& out) {
    return h && h != INVALID_HANDLE_VALUE && query_win32_wide_str([&](wchar_t* b, DWORD n) {
        return GetFinalPathNameByHandleW(h, b, n, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    }, out);
}

static bool resolve_long_path_with_missing_tail(const std::filesystem::path& full, std::wstring& out) {
    if (full.empty()) return false;
    std::vector<std::wstring> tail;
    for (std::filesystem::path probe = full.lexically_normal(); !probe.empty(); ) {
        if (GetFileAttributesW(probe.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::wstring prefix;
            if (!resolve_existing_long_path(probe.wstring(), prefix)) return false;
            std::filesystem::path rebuilt(std::move(prefix));
            for (auto it = tail.rbegin(); it != tail.rend(); ++it) rebuilt /= *it;
            out = rebuilt.wstring();
            return true;
        }
        std::filesystem::path parent = probe.parent_path();
        if (parent == probe) return false;
        if (std::wstring fn = probe.filename().wstring(); !fn.empty()) tail.push_back(std::move(fn));
        probe = std::move(parent);
    }
    return false;
}

static bool verify_safe_target_under_root(const std::wstring& rootPath, const std::wstring& targetPath) {
    if (rootPath.empty() || targetPath.empty()) return false;
    size_t rlen = rootPath.size();
    while (rlen > 1 && (rootPath[rlen - 1] == L'\\' || rootPath[rlen - 1] == L'/') && !(rlen >= 2 && rootPath[rlen - 2] == L':')) --rlen;
    const bool root_sep = rootPath[rlen - 1] == L'\\' || rootPath[rlen - 1] == L'/';
    if (targetPath.size() <= rlen ||
        CompareStringOrdinal(targetPath.c_str(), static_cast<int>(rlen), rootPath.c_str(), static_cast<int>(rlen), TRUE) != CSTR_EQUAL) return false;
    size_t rel = rlen + (root_sep ? 0u : 1u);
    if ((!root_sep && targetPath[rlen] != L'\\' && targetPath[rlen] != L'/') || rel >= targetPath.size()) return false;
    const std::string relUtf8 = wc3_common::WideToUtf8(targetPath.substr(rel));
    return !relUtf8.empty() && is_safe_lua_write_path(relUtf8);
}

struct ScopedHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit ScopedHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept : h(handle) {}
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    void reset() noexcept { if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); h = INVALID_HANDLE_VALUE; } }
    ~ScopedHandle() noexcept { reset(); }
    HANDLE release() noexcept { HANDLE out = h; h = INVALID_HANDLE_VALUE; return out; }
    explicit operator bool() const noexcept { return h != INVALID_HANDLE_VALUE; }
};

static bool is_real_dir_attrs(DWORD a) noexcept {
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0 && (a & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

static HANDLE open_attr_handle(const wchar_t* path, DWORD extra_flags) noexcept {
    return CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       nullptr, OPEN_EXISTING, extra_flags | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
}

static bool open_verified_lua_sandbox_file(const std::filesystem::path& relPath, bool append, bool shareAll, HANDLE& outHandle) noexcept {
    outHandle = INVALID_HANDLE_VALUE;
    try {
        if (relPath.empty() || relPath.is_absolute()) return false;
        const std::filesystem::path cur = std::filesystem::current_path();
        std::wstring longCur, finalRoot, preLong;
        if (cur.empty() || !is_real_dir_attrs(GetFileAttributesW(cur.c_str())) || !resolve_existing_long_path(cur.wstring(), longCur)) return false;

        {
            ScopedHandle hRoot(open_attr_handle(cur.c_str(), FILE_FLAG_BACKUP_SEMANTICS));
            BY_HANDLE_FILE_INFORMATION ri{};
            if (!hRoot || !GetFileInformationByHandle(hRoot.h, &ri) ||
                !is_real_dir_attrs(ri.dwFileAttributes) || !resolve_handle_final_path(hRoot.h, finalRoot)) return false;
        }
        if (!resolve_long_path_with_missing_tail(cur / relPath, preLong) || !verify_safe_target_under_root(longCur, preLong)) return false;

        std::filesystem::path walk = cur;
        for (const auto& part : relPath.parent_path()) {
            if (part.empty() || part == L"." || part == L"..") return false;
            walk /= part;
            DWORD attrs = GetFileAttributesW(walk.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES) {
                if (!CreateDirectoryW(walk.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
                attrs = GetFileAttributesW(walk.c_str());
            }
            if (!is_real_dir_attrs(attrs)) return false;
        }

        const std::filesystem::path fullTarget = walk / relPath.filename();
        if (const DWORD ea = GetFileAttributesW(fullTarget.c_str()); ea != INVALID_FILE_ATTRIBUTES) {
            std::wstring existingLong;
            if ((ea & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
                !resolve_existing_long_path(fullTarget.wstring(), existingLong) ||
                !verify_safe_target_under_root(longCur, existingLong)) return false;
        }

        SetLastError(ERROR_SUCCESS);
        ScopedHandle hFile(CreateFileW(
            fullTarget.c_str(), (append ? FILE_APPEND_DATA : GENERIC_WRITE) | FILE_READ_ATTRIBUTES,
            shareAll ? (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE) : FILE_SHARE_READ,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!hFile) return false;
        const bool existed = (GetLastError() == ERROR_ALREADY_EXISTS);

        BY_HANDLE_FILE_INFORMATION bhfi{};
        std::wstring finalTarget;
        if (!GetFileInformationByHandle(hFile.h, &bhfi) ||
            (bhfi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
            !resolve_handle_final_path(hFile.h, finalTarget) || !verify_safe_target_under_root(finalRoot, finalTarget)) {
            hFile.reset();
            if (!existed) DeleteFileW(fullTarget.c_str());
            return false;
        }
        if (!append) {
            LARGE_INTEGER zero{};
            if (!SetFilePointerEx(hFile.h, zero, nullptr, FILE_BEGIN) || !SetEndOfFile(hFile.h)) return false;
        }
        outHandle = hFile.release();
        return true;
    } catch (...) { return false; }
}

static bool write_all_to_handle(HANDLE hFile, const char* data, size_t size) noexcept {
    if (hFile == INVALID_HANDLE_VALUE || (size > 0 && !data)) return false;
    for (size_t off = 0; off < size; ) {
        const DWORD chunk = static_cast<DWORD>((std::min<size_t>)(size - off, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(hFile, data + off, chunk, &written, nullptr) || written != chunk) return false;
        off += written;
    }
    return true;
}

static std::wstring normalize_sandbox_full_path(const std::filesystem::path& baseDir, const std::filesystem::path& relPath) {
    std::wstring p = (baseDir / relPath).lexically_normal().wstring();
    for (wchar_t& ch : p) if (ch == L'/') ch = L'\\';
    return p;
}

struct CachedLogFile {
    std::string target_path;
    std::wstring cwd, normalized_full_path;
    HANDLE hFile = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION file_id{};
    bool has_file_id = false;

    void close() noexcept {
        if (hFile != INVALID_HANDLE_VALUE) {
            CloseHandle(hFile);
            hFile = INVALID_HANDLE_VALUE;
        }
        target_path.clear();
        cwd.clear();
        normalized_full_path.clear();
        file_id = {};
        has_file_id = false;
    }
    void bind(HANDLE h, const std::string& path, const wchar_t* cwdBuf, DWORD cwdLen, const std::filesystem::path& fp) {
        hFile = h;
        target_path = path;
        cwd.assign(cwdBuf, cwdLen);
        normalized_full_path = normalize_sandbox_full_path(std::filesystem::path(cwd), fp);
        has_file_id = GetFileInformationByHandle(h, &file_id) != FALSE;
    }
    bool same_id(const BY_HANDLE_FILE_INFORMATION& i) const noexcept {
        return has_file_id && i.dwVolumeSerialNumber == file_id.dwVolumeSerialNumber &&
               i.nFileIndexHigh == file_id.nFileIndexHigh && i.nFileIndexLow == file_id.nFileIndexLow;
    }
    ~CachedLogFile() { close(); }
};
static CachedLogFile g_cached_log_file;

static void close_cached_log_if_same_file(const std::filesystem::path& relPath) noexcept {
    if (g_cached_log_file.hFile == INVALID_HANDLE_VALUE) return;
    try {
        std::error_code ec;
        const std::filesystem::path cur = std::filesystem::current_path(ec);
        if (ec || cur.empty()) { g_cached_log_file.close(); return; }
        const std::wstring cand = normalize_sandbox_full_path(cur, relPath);
        if (!g_cached_log_file.normalized_full_path.empty() &&
            CompareStringOrdinal(g_cached_log_file.normalized_full_path.c_str(), -1, cand.c_str(), -1, TRUE) == CSTR_EQUAL) {
            g_cached_log_file.close();
            return;
        }
        if (g_cached_log_file.has_file_id) {
            ScopedHandle hProbe(open_attr_handle((cur / relPath).c_str(), FILE_ATTRIBUTE_NORMAL));
            BY_HANDLE_FILE_INFORMATION pi{};
            if (hProbe && GetFileInformationByHandle(hProbe.h, &pi) && g_cached_log_file.same_id(pi)) g_cached_log_file.close();
        }
    } catch (...) { g_cached_log_file.close(); }
}

static bool write_lua_sandbox_file(const std::filesystem::path& relPath, const char* data, size_t size, bool append) noexcept {
    close_cached_log_if_same_file(relPath);
    HANDLE raw = INVALID_HANDLE_VALUE;
    if (!open_verified_lua_sandbox_file(relPath, append, false, raw)) return false;
    ScopedHandle hFile(raw);
    return write_all_to_handle(hFile.h, data, size);
}

static bool write_lua_log_line(const std::string& target_path, const char* data, size_t size) noexcept {
    if (target_path.empty() || !data || !size) return false;
    try {
        wchar_t cwdBuf[MAX_PATH * 2]{};
        const DWORD cwdLen = GetCurrentDirectoryW(static_cast<DWORD>(_countof(cwdBuf)), cwdBuf);
        const bool cwdReady = (cwdLen > 0 && cwdLen < _countof(cwdBuf));
        if (cwdReady && g_cached_log_file.hFile != INVALID_HANDLE_VALUE &&
            g_cached_log_file.target_path == target_path && g_cached_log_file.cwd.size() == cwdLen &&
            std::memcmp(g_cached_log_file.cwd.data(), cwdBuf, cwdLen * sizeof(wchar_t)) == 0) {
            BY_HANDLE_FILE_INFORMATION bhfi{};
            if (GetFileInformationByHandle(g_cached_log_file.hFile, &bhfi) &&
                bhfi.nNumberOfLinks > 0 && write_all_to_handle(g_cached_log_file.hFile, data, size)) return true;
        }
        g_cached_log_file.close();

        if (!is_safe_lua_write_path(target_path)) return false;
        const std::filesystem::path fp = narrow_to_path(target_path);
        HANDLE hFile = INVALID_HANDLE_VALUE;
        if (fp.empty() || !open_verified_lua_sandbox_file(fp, true, true, hFile)) return false;
        const bool ok = write_all_to_handle(hFile, data, size);
        if (ok && cwdReady) g_cached_log_file.bind(hFile, target_path, cwdBuf, cwdLen, fp);
        else CloseHandle(hFile);
        return ok;
    } catch (...) { g_cached_log_file.close(); return false; }
}

static bool is_safe_lua_mpq_path(const std::string& raw_path) noexcept {
    return is_safe_lua_relative_segments(raw_path, nullptr, nullptr, true);
}

static constexpr struct { const char* name; int rank; } kLogLevelMap[] = {
    { "trace", 0 }, { "debug", 1 }, { "info", 2 }, { "warn", 3 },
    { "error", 4 }, { "fatal", 5 }, { "warning", 3 }, { "off", 6 }, { "none", 6 },
};

static int parse_log_level_rank(const char* level_str) noexcept {
    if (!level_str || !*level_str) return 0;
    for (const auto& e : kLogLevelMap) if (_stricmp(level_str, e.name) == 0) return e.rank;
    return 0;
}

static std::string g_log_path = "Logs\\lua.log";
static std::string g_log_level = "trace";
static int log_RegistryKey = 0;

static int log_write_fn(lua_State* L) {
    const int n = lua_gettop(L);
    const int msg_rank = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
    int min_rank = parse_log_level_rank(g_log_level.c_str());
    char custom_path[MAX_PATH * 2]{};
    size_t custom_len = 0;

    lua_rawgetp(L, LUA_REGISTRYINDEX, &log_RegistryKey);
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "path");
        size_t plen = 0;
        if (const char* p = lua_tolstring(L, -1, &plen)) {
            if (plen >= sizeof(custom_path)) { lua_pop(L, 2); return 0; }
            if (plen > 0) { std::memcpy(custom_path, p, plen); custom_len = plen; }
        }
        lua_pop(L, 1);
        lua_getfield(L, -1, "level");
        if (const char* lv = lua_tostring(L, -1); lv && *lv) min_rank = parse_log_level_rank(lv);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (msg_rank < min_rank) return 0;

    size_t line_len = 0;
    if (const char* line_ptr = push_joined_args_line(L, n, &line_len); line_ptr && line_len > 0) {
        try { write_lua_log_line(custom_len ? std::string(custom_path, custom_len) : g_log_path, line_ptr, line_len); } catch (...) {}
    }
    lua_pop(L, 1);
    return 0;
}

static int open_jass_log(lua_State* L) {
    lua_newtable(L);
    set_field(L, -1, "path", g_log_path.c_str());
    set_field(L, -1, "level", g_log_level.c_str());
    for (int i = 0; i < 6; ++i) {
        lua_pushinteger(L, i);
        lua_pushcclosure(L, log_write_fn, 1);
        lua_setfield(L, -2, kLogLevelMap[i].name);
    }
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &log_RegistryKey);
    return 1;
}

// ============================================================================
// 13. jass.debugger, 14. jass.selector, 15. jass.code, 16. jass.storm
// ============================================================================

struct PrevCodeHook { uintptr_t tramp_addr = 0; uint32_t lua_ref = 0, hook_gen = 0; };
struct CodeHookState {
    uintptr_t orig_code_addr = 0, tramp_addr = 0;
    uint32_t lua_ref = 0, hook_gen = 0;
    bool tramp_captured = false;
    std::vector<PrevCodeHook> prev_hooks;
};

static std::unordered_map<std::string, CodeHookState> g_jass_code_hooks;
static uint32_t g_jass_code_hook_seq = 0;
static const char* const kJassCodePairsMeta = "jass.code.pairs";

static uintptr_t probe_war3_127a_game_base_raw() noexcept {
    __try {
        war3_searcher& s = get_war3_searcher();
        const uintptr_t base = (s.get_version() == 0x1B58u) ? s.base() : 0u;
        if (!is_valid_ptr(base)) return 0;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000) return 0;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + static_cast<uintptr_t>(dos->e_lfanew));
        return (nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.SizeOfImage >= 0x800000u) ? base : 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static uintptr_t get_war3_127a_game_base() noexcept {
    if (g_clearing_lua_state) return 0;
    static std::atomic<uintptr_t> s_cached_base{ 0 };
    if (const uintptr_t cached = s_cached_base.load(std::memory_order_acquire)) return cached;
    const uintptr_t resolved = probe_war3_127a_game_base_raw();
    if (resolved) s_cached_base.store(resolved, std::memory_order_release);
    return resolved;
}

static size_t scan_jass_code_params_raw(uintptr_t code_addr, uint32_t* out_buf, size_t max_count) noexcept {
    if (!is_valid_ptr(code_addr) || !out_buf || !max_count) return 0;
    size_t count = 0;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(code_addr);
        for (size_t step = 0; step < 256; ++step, p += 8) {
            if (step == 0 && p[3] == 0x03) continue;
            if (p[3] != 0x08 || count >= max_count) break;
            out_buf[count++] = p[2];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { count = 0; }
    return count;
}

struct JassCodeCallCache {
    uintptr_t vm_ptr;
    uint64_t table_gen;
    uint32_t hook_seq;
    uintptr_t exec_addr;
    uint32_t result_type, formal_count, formal_types[127];
    uint8_t valid;
};

static uint32_t infer_jass_arg_type(lua_State* L, int arg_idx) {
    switch (lua_type(L, arg_idx)) {
    case LUA_TBOOLEAN:  return jass::OPCODE_VARIABLE_BOOLEAN;
    case LUA_TNUMBER:   return lua_isinteger(L, arg_idx) ? jass::OPCODE_VARIABLE_INTEGER : jass::OPCODE_VARIABLE_REAL;
    case LUA_TSTRING:   return jass::OPCODE_VARIABLE_STRING;
    case LUA_TFUNCTION: return jass::OPCODE_VARIABLE_CODE;
    case LUA_TUSERDATA: case LUA_TLIGHTUSERDATA:
        return lua_isreal(L, arg_idx) ? jass::OPCODE_VARIABLE_REAL : jass::OPCODE_VARIABLE_HANDLE;
    default: return jass::OPCODE_VARIABLE_NULL;
    }
}

static hashtable::code_node* find_valid_code_node(const char* name, uint32_t* out_rtype = nullptr) {
    jass::code_func cf(name);
    if (!cf.is_vaild() || !cf.ptr() || !is_valid_ptr(cf.ptr()->unk6)) return nullptr;
    if (out_rtype) *out_rtype = static_cast<uint32_t>(cf.result_type());
    return cf.ptr();
}

static bool resolve_jass_code_target(
    const char* name, uintptr_t bound_addr, uintptr_t cur_vm, JassCodeCallCache* cache,
    uint32_t fallback_formal[127], const uint32_t*& formal_types, size_t& formal_count,
    uintptr_t& exec_addr, uint32_t& rtype) {
    const uint64_t cur_tgen = ydbase_jass_get_table_generation();
    const uint32_t cur_hseq = g_jass_code_hook_seq;
    if (cache && cache->valid && cache->vm_ptr == cur_vm && cache->table_gen == cur_tgen &&
        cache->hook_seq == cur_hseq && is_valid_ptr(cache->exec_addr)) {
        formal_types = cache->formal_types;
        formal_count = cache->formal_count;
        exec_addr = cache->exec_addr;
        rtype = cache->result_type;
        return true;
    }
    hashtable::code_node* node = find_valid_code_node(name, &rtype);
    if (!node) return false;
    uintptr_t sig_addr = exec_addr = node->unk6;
    if (auto hit = g_jass_code_hooks.find(name); hit != g_jass_code_hooks.end()) {
        if (is_valid_ptr(hit->second.orig_code_addr)) sig_addr = hit->second.orig_code_addr;
        if (is_valid_ptr(bound_addr)) {
            bool allow = bound_addr == exec_addr || bound_addr == hit->second.orig_code_addr || bound_addr == hit->second.tramp_addr;
            for (const auto& ph : hit->second.prev_hooks) if (ph.tramp_addr == bound_addr) { allow = true; break; }
            if (allow) exec_addr = bound_addr;
        }
    }
    uint32_t* dst = cache ? cache->formal_types : fallback_formal;
    formal_count = scan_jass_code_params_raw(sig_addr, dst, 127);
    formal_types = dst;
    if (cache && is_valid_ptr(exec_addr)) {
        cache->vm_ptr = cur_vm;
        cache->table_gen = cur_tgen;
        cache->hook_seq = cur_hseq;
        cache->exec_addr = exec_addr;
        cache->result_type = rtype;
        cache->formal_count = static_cast<uint32_t>(formal_count);
        cache->valid = 1u;
    }
    return is_valid_ptr(exec_addr);
}

static int jass_code_call_closure(lua_State* L) {
    if (g_clearing_lua_state) return 0;
    const uintptr_t cur_vm = reinterpret_cast<uintptr_t>(get_jass_vm());
    const char* name = cur_vm ? lua_tostring(L, lua_upvalueindex(1)) : nullptr;
    const uintptr_t game_base = name ? get_war3_127a_game_base() : 0u;
    if (!game_base) return 0;

    auto* cache = (lua_type(L, lua_upvalueindex(3)) == LUA_TUSERDATA && lua_rawlen(L, lua_upvalueindex(3)) == sizeof(JassCodeCallCache))
        ? static_cast<JassCodeCallCache*>(lua_touserdata(L, lua_upvalueindex(3))) : nullptr;

    uint32_t fallback_formal[127], rtype = 0;
    const uint32_t* formal_types = nullptr;
    size_t formal_count = 0;
    uintptr_t exec_addr = 0;
    if (!resolve_jass_code_target(name, static_cast<uintptr_t>(lua_tointeger(L, lua_upvalueindex(2))),
                                  cur_vm, cache, fallback_formal, formal_types, formal_count, exec_addr, rtype)) return 0;

    const int nargs = (std::max)(0, lua_gettop(L));
    if (nargs > 127) return luaL_error(L, "too many JASS code parameters");

    struct JassVmArg { uint32_t type, pad4, val, padC; };
    JassVmArg args[128];
    struct TempStringGuard {
        uint32_t ids[128];
        size_t count = 0;
        void push(uint32_t sid) noexcept { if (sid && count < 128u) ids[count++] = sid; }
        void release_all() noexcept { for (size_t k = 0; k < count; ++k) if (ids[k]) ydbase_jass_string_unref(ids[k]); count = 0; }
        ~TempStringGuard() noexcept { release_all(); }
    } temp_str_guard;

    const size_t total_args = (std::min<size_t>)(127u, (std::max<size_t>)(static_cast<size_t>(nargs), formal_count));
    for (size_t i = 0; i < total_args; ++i) {
        uint32_t ft = (i < formal_count) ? formal_types[i] : 0u;
        args[i] = { jass::OPCODE_VARIABLE_NULL, 0u, 0u, 0u };
        if (i >= static_cast<size_t>(nargs)) {
            if (ft >= 3u && ft <= 8u && ft != jass::OPCODE_VARIABLE_STRING) args[i].type = ft;
            continue;
        }
        const int arg_idx = static_cast<int>(i) + 1;
        if (ft < 3u || ft > 8u) ft = infer_jass_arg_type(L, arg_idx);
        if (ft == jass::OPCODE_VARIABLE_STRING) {
            if (!lua_isnil(L, arg_idx)) {
                const char* s = lua_tostring(L, arg_idx);
                const uint32_t sid = static_cast<uint32_t>(jass::create_string(s ? s : ""));
                args[i] = { jass::OPCODE_VARIABLE_STRING, 0u, sid, 0u };
                temp_str_guard.push(sid);
            }
        } else if (ft >= 3u && ft <= 8u) {
            args[i] = { ft, 0u, lua_to_jass_value(L, ft, arg_idx), 0u };
        }
    }

    const uintptr_t vm = reinterpret_cast<uintptr_t(__fastcall*)(uint32_t, uint32_t)>(game_base + 0x7E0400u)(1u, 0u);
    if (!vm) return 0;

    uint32_t ret_val = 0;
    const uint32_t ok = reinterpret_cast<uint32_t(__fastcall*)(
        uintptr_t, uintptr_t, uintptr_t, const void*, uint32_t*, uint32_t, uint32_t, uint32_t)>(
        game_base + 0x7F2B40u)(vm, 0u, exec_addr, total_args ? args : nullptr, &ret_val, 0x493E0u, 0u, 1u);
    if (ok != 1u || rtype < 3u || rtype > 8u) return 0;
    jass_to_lua_value(L, rtype, ret_val);
    temp_str_guard.release_all();
    return 1;
}

static void push_jass_code_closure(lua_State* L, const char* name, uintptr_t code_addr) {
    uint32_t gen = 0;
    if (auto hit = g_jass_code_hooks.find(name); hit != g_jass_code_hooks.end()) {
        if (code_addr == hit->second.tramp_addr) { gen = hit->second.hook_gen; hit->second.tramp_captured = true; }
        else for (const auto& ph : hit->second.prev_hooks) if (ph.tramp_addr == code_addr) { gen = ph.hook_gen; break; }
    }
    lua_pushstring(L, name);
    lua_pushinteger(L, static_cast<lua_Integer>(code_addr));
    std::memset(lua_newuserdata(L, sizeof(JassCodeCallCache)), 0, sizeof(JassCodeCallCache));
    lua_pushcclosure(L, jass_code_call_closure, 3);
    set_closure_deterministic_hash(L, -1, 0x434F4445u ^ gen, name);
}

static int jass_code_index(lua_State* L) {
    void* cur_vm = get_jass_vm();
    const char* name = (!g_clearing_lua_state && cur_vm) ? lua_tostring(L, 2) : nullptr;
    if (!name) return 0;
    bool has_cache = false;
    if (check_or_reset_vm_cache(L, lua_upvalueindex(1), lua_upvalueindex(2), lua_upvalueindex(3), lua_upvalueindex(4),
                                cur_vm, ydbase_jass_get_table_generation(), g_jass_code_hook_seq, LUA_TFUNCTION, has_cache)) return 1;
    hashtable::code_node* node = find_valid_code_node(name);
    if (!node) return 0;
    push_jass_code_closure(L, name, node->unk6);
    if (has_cache) cache_put(L, lua_upvalueindex(1), 2, -1);
    return 1;
}

static int jass_code_newindex(lua_State* L) {
    const char* name = jass_vm_ready() ? lua_tostring(L, 2) : nullptr;
    uint32_t rtype = 0;
    hashtable::code_node* node = name ? find_valid_code_node(name, &rtype) : nullptr;
    if (!node) return 0;

    auto it = g_jass_code_hooks.find(name);
    if (lua_isfunction(L, 3)) {
        const uintptr_t orig_addr = (it != g_jass_code_hooks.end() && is_valid_ptr(it->second.orig_code_addr))
            ? it->second.orig_code_addr : node->unk6;
        uint32_t param_buf[127] = {};
        const size_t param_cnt = scan_jass_code_params_raw(orig_addr, param_buf, 127);
        const uint32_t new_ref = callback_push(L, 3);
        const uintptr_t tramp = ydbase_jass_trampoline_create_code(
            reinterpret_cast<uintptr_t>(&do_callback_2), g_lua_state_epoch, new_ref,
            rtype, param_buf, static_cast<uint32_t>(param_cnt));
        if (!is_valid_ptr(tramp)) { callback_remove(L, new_ref); return 0; }
        if (it != g_jass_code_hooks.end() && it->second.lua_ref) {
            if (it->second.tramp_captured && is_valid_ptr(it->second.tramp_addr)) {
                it->second.prev_hooks.push_back({ it->second.tramp_addr, it->second.lua_ref, it->second.hook_gen });
            } else {
                callback_remove(L, it->second.lua_ref);
            }
        }
        if (++g_jass_code_hook_seq == 0) g_jass_code_hook_seq = 1;
        CodeHookState& st = g_jass_code_hooks[name];
        st.orig_code_addr = orig_addr;
        st.tramp_addr = tramp;
        st.lua_ref = new_ref;
        st.hook_gen = g_jass_code_hook_seq;
        st.tramp_captured = false;
        node->unk6 = tramp;
    } else if (lua_isnil(L, 3) && it != g_jass_code_hooks.end()) {
        if (is_valid_ptr(it->second.orig_code_addr)) node->unk6 = it->second.orig_code_addr;
        for (const auto& ph : it->second.prev_hooks) if (ph.lua_ref) callback_remove(L, ph.lua_ref);
        if (it->second.lua_ref) callback_remove(L, it->second.lua_ref);
        g_jass_code_hooks.erase(it);
        ++g_jass_code_hook_seq;
        if (g_jass_code_hook_seq == 0) g_jass_code_hook_seq = 1;
    }
    return 0;
}

struct RawCodeNameList { const char** data; size_t count, cap; };

static bool collect_jass_code_ptrs_raw(RawCodeNameList* out) noexcept {
    if (!out) return false;
    *out = {};
    __try {
        const uintptr_t tbl = rd_chain(reinterpret_cast<uintptr_t>(get_jass_vm()), { 0x2884 });
        if (!tbl) return true;
        const uint32_t mask = rd<uint32_t>(tbl, 0x24);
        const uintptr_t buckets = rd<uintptr_t>(tbl, 0x1C);
        if (mask == 0xFFFFFFFFu || mask > 0x100000u || !is_valid_ptr(buckets)) return true;
        for (uint32_t b = 0; b <= mask; ++b) {
            const uintptr_t bucketAddr = buckets + 12u * static_cast<uintptr_t>(b);
            const auto* node = rd<const hashtable::code_node*>(bucketAddr, 8);
            // Guard against inverted bucket sentinels (~bucketAddr / ~(bucketAddr+4)) and unaligned pointers.
            for (uint32_t steps = 0; wc3_common::IsValidTsHashNodePtr(node, bucketAddr) && steps < 65536u; ++steps, node = node->next) {
                const char* nm = node->name;
                if (!is_valid_ptr(reinterpret_cast<uintptr_t>(nm)) || !nm[0] || !is_valid_ptr(node->unk6)) continue;
                if (out->count == out->cap) {
                    const size_t ncap = out->cap ? (out->cap * 2u) : 256u;
                    if (ncap > 0x100000u) break;
                    auto* ndata = static_cast<const char**>(std::realloc(out->data, ncap * sizeof(const char*)));
                    if (!ndata) return false;
                    out->data = ndata;
                    out->cap = ncap;
                }
                out->data[out->count++] = nm;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}

static int jass_code_pairs_iter(lua_State* L) {
    const auto* names = jass_vm_ready() ? get_owned_vec_upvalue<std::string>(L, kJassCodePairsMeta) : nullptr;
    int idx = static_cast<int>(lua_tointeger(L, lua_upvalueindex(2)));
    if (!names || idx < 0) return 0;
    while (static_cast<size_t>(idx) < names->size()) {
        const std::string& nm = (*names)[idx++];
        if (hashtable::code_node* node = find_valid_code_node(nm.c_str())) {
            replace_upval_int(L, lua_upvalueindex(2), idx);
            lua_pushlstring(L, nm.data(), nm.size());
            push_jass_code_closure(L, nm.c_str(), node->unk6);
            return 2;
        }
    }
    replace_upval_int(L, lua_upvalueindex(2), idx);
    return 0;
}

static int jass_code_pairs(lua_State* L) {
    if (!jass_vm_ready()) return push_empty_pairs(L);
    RawCodeNameList raw{};
    if (!collect_jass_code_ptrs_raw(&raw)) { std::free(raw.data); return luaL_error(L, "out of memory"); }
    struct FreeGuard { const char** p; ~FreeGuard() { std::free(p); } } fg{ raw.data };
    return make_sorted_pairs<std::string, &kJassCodePairsMeta>(L, jass_code_pairs_iter, [&](std::vector<std::string>& names) {
        names.reserve(raw.count);
        for (size_t i = 0; i < raw.count; ++i) names.emplace_back(raw.data[i]);
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
    });
}

struct StormStringCtx { uint64_t magic; const char* ptr; size_t sz; bool consumed; };
static constexpr uint64_t kStormStringCtxMagic = 0x53544F524D535452ULL;

static int storm_push_lstring_protected(lua_State* L) {
    auto* ctx = (lua_gettop(L) == 1 && lua_type(L, 1) == LUA_TLIGHTUSERDATA)
        ? static_cast<StormStringCtx*>(lua_touserdata(L, 1)) : nullptr;
    if (!ctx || ctx->magic != kStormStringCtxMagic || ctx->consumed || (ctx->sz > 0 && !ctx->ptr)) {
        return luaL_error(L, "invalid internal call");
    }
    ctx->consumed = true;
    ctx->magic = 0;
    lua_pushlstring(L, ctx->sz ? ctx->ptr : "", ctx->sz);
    return 1;
}

template <typename ReleaseFn>
static int push_lstring_guarded(lua_State* L, const char* ptr, size_t sz, ReleaseFn&& release_fn) {
    if (!ptr) {
        release_fn();
        lua_pushliteral(L, "");
        return LUA_OK;
    }
    StormStringCtx ctx{ kStormStringCtxMagic, ptr, sz, false };
    lua_pushcfunction(L, storm_push_lstring_protected);
    lua_pushlightuserdata(L, &ctx);
    const int rc = lua_pcall(L, 1, 1, 0);
    ctx.consumed = true;
    ctx.magic = 0;
    release_fn();
    return rc;
}

template <typename BuildFn>
static char* build_storm_heap_string(lua_State* L, const char* oom_msg, size_t& out_len, BuildFn&& build) {
    char* p = nullptr;
    bool oom = false;
    try {
        std::string out_str;
        build(out_str);
        out_len = out_str.size();
        if (out_len) {
            p = static_cast<char*>(std::malloc(out_len));
            if (p) std::memcpy(p, out_str.data(), out_len);
        }
    } catch (...) {
        std::free(p);
        p = nullptr;
        oom = true;
    }
    if (oom) luaL_error(L, "%s", oom_msg);
    return p;
}

static void push_heap_lstring_or_error(lua_State* L, char* p, size_t len) {
    if (push_lstring_guarded(L, p, len, [&]() { std::free(p); }) != LUA_OK) lua_error(L);
}

static int storm_load_fn(lua_State* L) {
    if (g_clearing_lua_state) return ret_nil(L);
    size_t fn_len = 0;
    const char* filename = luaL_checklstring(L, 1, &fn_len);
    if (!filename || !fn_len ||
        (!g_allow_dll && (std::strlen(filename) != fn_len || !is_safe_lua_mpq_path(std::string(filename, fn_len))))) return ret_nil(L);
    const void* buf = nullptr;
    size_t sz = 0;
    if (!base::storm_s::storm::instance().load_file(filename, &buf, &sz) || !buf) return ret_nil(L);
    const int rc = push_lstring_guarded(L, static_cast<const char*>(buf), sz, [&]() { base::storm_s::storm::instance().unload_file(buf); });
    return (rc == LUA_OK) ? 1 : lua_error(L);
}

static int storm_save_fn(lua_State* L) {
    if (g_clearing_lua_state) return ret_bool(L, false);
    size_t fn_len = 0, sz = 0;
    const char* filename = luaL_checklstring(L, 1, &fn_len);
    const char* content = luaL_checklstring(L, 2, &sz);
    bool saved = false;
    try {
        const std::string ps(filename ? filename : "", fn_len);
        if (std::strlen(ps.c_str()) == fn_len && is_safe_lua_write_path(ps)) {
            if (const auto p = narrow_to_path(ps); !p.empty()) saved = write_lua_sandbox_file(p, content, sz, false);
        }
    } catch (...) {}
    return ret_bool(L, saved);
}

static int storm_open_fn(lua_State* L) {
    if (g_clearing_lua_state) return ret_nil(L);
    size_t mpq_len = 0;
    const char* mpq_path = luaL_checklstring(L, 1, &mpq_len);
    const uint32_t priority = static_cast<uint32_t>(luaL_optinteger(L, 2, 0));
    HANDLE hMpq = nullptr;
    try {
        const std::string ps(mpq_path ? mpq_path : "", mpq_len);
        const uintptr_t proc = (std::strlen(ps.c_str()) == mpq_len && is_safe_lua_mpq_path(ps))
            ? base::storm_s::storm::instance().get_proc(266) : 0u;
        if (!proc) return ret_nil(L);
        std::string ansi_path = ps;
        if (const auto wp = narrow_to_path(ps); !wp.empty()) {
            const std::wstring w = wp.wstring();
            wchar_t sb[MAX_PATH * 2]{};
            const DWORD sl = GetShortPathNameW(w.c_str(), sb, static_cast<DWORD>(_countof(sb)));
            if (auto conv = wc3_common::WideToAnsi((sl > 0 && sl < _countof(sb)) ? sb : w.c_str()); !conv.empty()) ansi_path = std::move(conv);
        }
        if (!reinterpret_cast<BOOL(__stdcall*)(const char*, uint32_t, uint32_t, HANDLE*)>(proc)(ansi_path.c_str(), priority, 0, &hMpq) || !hMpq) {
            return ret_nil(L);
        }
        g_lua_opened_mpqs.push_back(hMpq);
    } catch (...) {
        base::storm_s::storm::instance().close_archive(hMpq);
        return ret_nil(L);
    }
    lua_pushlightuserdata(L, hMpq);
    return 1;
}

static int open_jass_storm(lua_State* L) {
    static const luaL_Reg kFuncs[] = { { "load", storm_load_fn }, { "save", storm_save_fn }, { "open", storm_open_fn }, { nullptr, nullptr } };
    luaL_newlib(L, kFuncs);
    return 1;
}

// ============================================================================
// Deterministic Math & OS Overrides + MPQ Package Searchers
// ============================================================================

struct CachedNativeSlot {
    const char* name = nullptr;
    JassCallSiteCache slot{};

    uint32_t invoke(const uintptr_t* raw_args, uint32_t arg_count) noexcept {
        const uint64_t tgen = ydbase_jass_get_table_generation();
        const uint32_t hgen = g_jass_hooks_generation;
        if (!slot.valid || slot.table_gen != tgen || slot.hook_gen != hgen) {
            if (!refresh_jass_call_site_cache(slot, YDBASE_FUNC_TABLE_JAPI, name, tgen, hgen)) {
                refresh_jass_call_site_cache(slot, YDBASE_FUNC_TABLE_JASS, name, tgen, hgen);
            }
        }
        return slot.valid ? call_jass_with_addr(slot.info, resolve_effective_addr(slot.info, slot.live_addr_slot, slot.active_hook_thunk), raw_args, arg_count) : 0;
    }
};

static CachedNativeSlot g_cached_get_random_real{ "GetRandomReal" };
static CachedNativeSlot g_cached_get_random_int{ "GetRandomInt" };
static CachedNativeSlot g_cached_set_random_seed{ "SetRandomSeed" };

static int jass_math_random(lua_State* L) {
    const int n = lua_gettop(L);
    if (n == 0) {
        if (!jass_vm_ready()) { lua_pushnumber(L, 0.0); return 1; }
        float z = 0.0f, o = 1.0f;
        const uintptr_t args[2] = { reinterpret_cast<uintptr_t>(&z), reinterpret_cast<uintptr_t>(&o) };
        lua_pushnumber(L, static_cast<lua_Number>(jass::from_real(g_cached_get_random_real.invoke(args, 2u))));
        return 1;
    }
    luaL_checknumber(L, 1);
    if (n >= 2) luaL_checknumber(L, 2);
    const int lo = (n == 1) ? 1 : lua_to_jass_int32(L, 1), hi = lua_to_jass_int32(L, n == 1 ? 1 : 2);
    luaL_argcheck(L, lo <= hi, n == 1 ? 1 : 2, "interval is empty");
    if (!jass_vm_ready()) return ret_int(L, 0);
    const uintptr_t args[2] = { static_cast<uintptr_t>(static_cast<uint32_t>(lo)), static_cast<uintptr_t>(static_cast<uint32_t>(hi)) };
    return ret_int(L, static_cast<int32_t>(g_cached_get_random_int.invoke(args, 2u)));
}

static int jass_math_randomseed(lua_State* L) {
    luaL_checknumber(L, 1);
    const uintptr_t arg = static_cast<uintptr_t>(static_cast<uint32_t>(lua_to_jass_int32(L, 1)));
    if (jass_vm_ready()) g_cached_set_random_seed.invoke(&arg, 1u);
    return 0;
}

static int os_clock_custom(lua_State* L) {
    static const double s_inv_freq = []() noexcept -> double {
        LARGE_INTEGER f{};
        return (QueryPerformanceFrequency(&f) && f.QuadPart) ? (1.0 / static_cast<double>(f.QuadPart)) : 0.0;
    }();
    LARGE_INTEGER c{};
    lua_pushnumber(L, (s_inv_freq != 0.0 && QueryPerformanceCounter(&c))
        ? static_cast<lua_Number>(static_cast<double>(c.QuadPart) * s_inv_freq) : 0.0);
    return 1;
}

static int searcher_preload(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, "_PRELOAD");
    if (lua_getfield(L, -1, name) == LUA_TNIL) lua_pushfstring(L, "\n\tno field package.preload['%s']", name);
    return 1;
}

template <typename Fn>
static void for_each_storm_candidate(std::string_view paths, std::string_view mod_path, Fn&& on_candidate) {
    for (size_t start = 0; start <= paths.size(); ) {
        const size_t semi = paths.find(';', start);
        const size_t end = (semi == std::string_view::npos) ? paths.size() : semi;
        const std::string_view tmpl = paths.substr(start, end - start);
        start = end + 1;
        if (tmpl.empty()) continue;
        std::string cand;
        cand.reserve(tmpl.size() + mod_path.size());
        for (char ch : tmpl) {
            if (ch == '?') cand.append(mod_path.data(), mod_path.size());
            else cand.push_back(ch == '/' ? '\\' : ch);
        }
        size_t lead = 0;
        while (lead < cand.size() && (cand[lead] == '\\' || cand[lead] == '/')) ++lead;
        if (lead) cand.erase(0, lead);
        if (!on_candidate(cand)) break;
    }
}

static int storm_package_searchpath(lua_State* L) {
    if (g_clearing_lua_state) { lua_pushnil(L); lua_pushliteral(L, "\n\tstorm unavailable during state teardown"); return 2; }
    size_t name_len = 0, path_len = 0;
    const char* name = luaL_checklstring(L, 1, &name_len);
    const char* path = luaL_checklstring(L, 2, &path_len);
    const char* sep = luaL_optstring(L, 3, ".");
    const char* rep = luaL_optstring(L, 4, "\\");

    bool found = false;
    size_t heap_len = 0;
    char* heap_str = build_storm_heap_string(L, "out of memory in storm package.searchpath", heap_len, [&](std::string& out_str) {
        const char sep_ch = (sep && *sep) ? *sep : '.';
        const std::string_view rep_sv = (rep && *rep) ? std::string_view(rep) : std::string_view("\\");
        std::string replaced;
        replaced.reserve(name_len);
        for (size_t i = 0; i < name_len; ++i) {
            if (name[i] == sep_ch || name[i] == '/') replaced.append(rep_sv.data(), rep_sv.size());
            else replaced.push_back(name[i]);
        }
        for_each_storm_candidate({ path, path_len }, replaced, [&](const std::string& cand) {
            if (!cand.empty() && is_safe_lua_mpq_path(cand) && base::storm_s::storm::instance().has_file(cand.c_str())) {
                out_str = cand;
                found = true;
                return false;
            }
            out_str += "\n\tno file '" + cand + "'";
            return true;
        });
    });

    if (!found) lua_pushnil(L);
    push_heap_lstring_or_error(L, heap_str, heap_len);
    return found ? 1 : 2;
}

static int searcher_storm(lua_State* L) {
    if (g_clearing_lua_state) { lua_pushliteral(L, "\n\tstorm unavailable during state teardown"); return 1; }
    size_t name_len = 0, path_len = 0;
    const char* name = luaL_checklstring(L, 1, &name_len);
    lua_getglobal(L, "package");
    if (lua_istable(L, -1)) lua_getfield(L, -1, "path"); else lua_pushnil(L);
    const char* path_str = lua_tolstring(L, -1, &path_len);

    int result = 1;
    size_t heap_len = 0;
    char* heap_str = build_storm_heap_string(L, "out of memory in storm module searcher", heap_len, [&](std::string& out_str) {
        std::string mod_path(name, name_len);
        for (char& c : mod_path) if (c == '.' || c == '/') c = '\\';
        const std::string_view paths = path_str ? std::string_view(path_str, path_len)
                                                : std::string_view("?.lua;?\\init.lua;scripts\\?.lua;scripts\\?\\init.lua");
        for_each_storm_candidate(paths, mod_path, [&](const std::string& candidate) {
            const bool allowed = g_allow_dll ||
                (!candidate.empty() && std::strlen(candidate.c_str()) == candidate.size() && is_safe_lua_mpq_path(candidate));
            if (allowed && !candidate.empty() && base::storm_s::storm::instance().has_file(candidate.c_str())) {
                const void* buf = nullptr;
                size_t sz = 0;
                if (base::storm_s::storm::instance().load_file(candidate.c_str(), &buf, &sz) && buf) {
                    const char* src = static_cast<const char*>(buf);
                    size_t src_sz = sz;
                    if (src_sz >= 3 && static_cast<uint8_t>(src[0]) == 0xEF &&
                        static_cast<uint8_t>(src[1]) == 0xBB && static_cast<uint8_t>(src[2]) == 0xBF) { src += 3; src_sz -= 3; }
                    const int st = luaL_loadbufferx(L, src, src_sz, ("@" + candidate).c_str(), "t");
                    base::storm_s::storm::instance().unload_file(buf);
                    if (st == LUA_OK) { out_str = candidate; result = 2; }
                    else {
                        const char* err = lua_tostring(L, -1);
                        out_str = "error loading module '" + std::string(name, name_len) + "' from file '" +
                                  candidate + "':\n\t" + (err ? err : "unknown error");
                        result = -1;
                    }
                    return false;
                }
            }
            out_str += "\n\tno file '" + candidate + "'";
            return true;
        });
    });

    if (result == 2 || result == -1) { lua_remove(L, -2); lua_remove(L, -2); }
    else lua_pop(L, 2);
    push_heap_lstring_or_error(L, heap_str, heap_len);
    if (result < 0) { lua_remove(L, -2); return lua_error(L); }
    return result;
}

// ============================================================================
// Lua VM Initialization, Sandbox & Safe Debug
// ============================================================================

static void clear_lua_state() {
    ScopedFlag clearing_guard(g_clearing_lua_state);
    g_lua_owner_tid.store(0, std::memory_order_release);
    if (++g_lua_state_epoch == 0) g_lua_state_epoch = 1;

    if (get_jass_vm() != nullptr) {
        for (const auto& kv : g_jass_code_hooks) {
            if (is_valid_ptr(kv.second.orig_code_addr)) {
                if (jass::code_func cf(kv.first.c_str()); cf.is_vaild() && cf.ptr()) cf.ptr()->unk6 = kv.second.orig_code_addr;
            }
        }
    }
    g_jass_code_hooks.clear();
    g_jass_code_hook_seq = 0;

    set_msg_hook_installed(false);
    g_order_debug_enabled = false;
    uninstall_jass_hooks(g_main_L);
    g_cached_log_file.close();
    if (g_main_L) { lua_close(g_main_L); g_main_L = nullptr; }
    finalize_jass_hooks();
    g_callback_refcounts.clear();
    for (auto it = g_lua_opened_mpqs.rbegin(); it != g_lua_opened_mpqs.rend(); ++it) {
        base::storm_s::storm::instance().close_archive(*it);
    }
    g_lua_opened_mpqs.clear();
    g_slk_manager.reset();
    g_runtime = {};
    g_runtime.console = g_console_opened = g_console_opened && (GetConsoleWindow() != nullptr);
}

static constexpr int kSandboxedLoadReservedSlot = 5;

static const char* sandboxed_generic_reader(lua_State* L, void*, size_t* size) {
    luaL_checkstack(L, 2, "too many nested functions");
    lua_pushvalue(L, 1);
    lua_call(L, 0, 1);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); *size = 0; return nullptr; }
    if (!lua_isstring(L, -1)) luaL_error(L, "reader function must return a string");
    lua_replace(L, kSandboxedLoadReservedSlot);
    return lua_tolstring(L, kSandboxedLoadReservedSlot, size);
}

static int sandboxed_load_aux(lua_State* L, int status, int envidx) {
    if (status == LUA_OK) {
        if (envidx) { lua_pushvalue(L, envidx); if (!lua_setupvalue(L, -2, 1)) lua_pop(L, 1); }
        return 1;
    }
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
}

static int reject_binary_chunk(lua_State* L) {
    lua_pushnil(L);
    lua_pushliteral(L, "attempt to load a binary chunk (mode 't' required in sandbox)");
    return 2;
}

static int sandboxed_load_buf(lua_State* L, const char* s, size_t l, int env) {
    if (l > 0 && static_cast<unsigned char>(s[0]) == 0x1Bu) return reject_binary_chunk(L);
    return sandboxed_load_aux(L, luaL_loadbufferx(L, s, l, luaL_optstring(L, 2, s), "t"), env);
}

static int sandboxed_load(lua_State* L) {
    if (!lua_isnoneornil(L, 3)) {
        const char* mode = luaL_checkstring(L, 3);
        bool has_t = false, valid = (*mode != '\0');
        for (const char* p = mode; *p; ++p) {
            if (*p == 't') has_t = true;
            else if (*p != 'b') { valid = false; break; }
        }
        if (!valid || !has_t) return reject_binary_chunk(L);
    }
    size_t l = 0;
    const char* s = lua_tolstring(L, 1, &l);
    const int env = !lua_isnone(L, 4) ? 4 : 0;
    if (s) return sandboxed_load_buf(L, s, l, env);
    const char* chunkname = luaL_optstring(L, 2, "=(load)");
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_settop(L, kSandboxedLoadReservedSlot);
    return sandboxed_load_aux(L, lua_load(L, sandboxed_generic_reader, nullptr, chunkname, "t"), env);
}

static int sandboxed_loadstring(lua_State* L) {
    size_t l = 0;
    const char* s = luaL_checklstring(L, 1, &l);
    return sandboxed_load_buf(L, s, l, 0);
}

static lua_State* get_debug_thread(lua_State* L, int& arg) {
    arg = lua_isthread(L, 1) ? 1 : 0;
    lua_State* L1 = arg ? lua_tothread(L, 1) : L;
    if (!L1) luaL_argerror(L, 1, "thread expected");
    return L1;
}

static void check_debug_stack(lua_State* L, lua_State* L1, int n) {
    if (L != L1 && !lua_checkstack(L1, n)) luaL_error(L, "stack overflow");
}

template <int Mode>
static int safe_debug_upvalue_op(lua_State* L) {
    if constexpr (Mode == 0) luaL_checkany(L, 3);
    const int n = static_cast<int>(luaL_checkinteger(L, 2));
    luaL_checktype(L, 1, LUA_TFUNCTION);
    if (lua_iscfunction(L, 1)) {
        if constexpr (Mode == 0) return luaL_argerror(L, 1, "Lua function expected");
        return ret_nil(L);
    }
    if constexpr (Mode == 0) {
        lua_settop(L, 3);
        const char* name = lua_setupvalue(L, 1, n);
        if (!name) return 0;
        lua_pushstring(L, name);
        return 1;
    } else if constexpr (Mode == 1) {
        const char* name = lua_getupvalue(L, 1, n);
        if (!name) return 0;
        lua_pushstring(L, name);
        lua_insert(L, -2);
        return 2;
    } else {
        luaL_argcheck(L, lua_getupvalue(L, 1, n) != nullptr, 2, "invalid upvalue index");
        lua_pop(L, 1);
        lua_pushlightuserdata(L, lua_upvalueid(L, 1, n));
        return 1;
    }
}

template <bool IsSet>
static int safe_debug_metatable_op(lua_State* L) {
    luaL_checkany(L, 1);
    const int t1 = lua_type(L, 1);
    const bool is_ud = (t1 == LUA_TUSERDATA || t1 == LUA_TLIGHTUSERDATA);
    if constexpr (IsSet) {
        if (is_ud) return luaL_argerror(L, 1, "cannot change userdata metatable");
        const int t2 = lua_type(L, 2);
        luaL_argcheck(L, t2 == LUA_TNIL || t2 == LUA_TTABLE, 2, "nil or table expected");
        lua_settop(L, 2);
        lua_setmetatable(L, 1);
    } else if (is_ud || !lua_getmetatable(L, 1)) {
        lua_pushnil(L);
    }
    return 1;
}

template <bool IsSet>
static int safe_debug_local_op(lua_State* L) {
    int arg = 0;
    lua_State* L1 = get_debug_thread(L, arg);
    const int nvar = static_cast<int>(luaL_checkinteger(L, arg + 2));
    if constexpr (!IsSet) {
        if (lua_isfunction(L, arg + 1)) {
            if (lua_iscfunction(L, arg + 1)) return ret_nil(L);
            lua_pushvalue(L, arg + 1);
            lua_pushstring(L, lua_getlocal(L, nullptr, nvar));
            return 1;
        }
    }
    lua_Debug ar{};
    if (!lua_getstack(L1, static_cast<int>(luaL_checkinteger(L, arg + 1)), &ar)) luaL_argerror(L, arg + 1, "level out of range");
    check_debug_stack(L, L1, 2);
    const bool got = lua_getinfo(L1, "f", &ar) != 0;
    const bool is_c = !got || lua_iscfunction(L1, -1) != 0;
    if (got) lua_pop(L1, 1);
    if (is_c) {
        if constexpr (IsSet) return luaL_argerror(L, arg + 1, "Lua function expected");
        return ret_nil(L);
    }
    if constexpr (IsSet) {
        luaL_checkany(L, arg + 3);
        lua_settop(L, arg + 3);
        check_debug_stack(L, L1, 1);
        lua_xmove(L, L1, 1);
        const char* name = lua_setlocal(L1, &ar, nvar);
        if (!name) lua_pop(L1, 1);
        lua_pushstring(L, name);
        return 1;
    } else if (const char* name = lua_getlocal(L1, &ar, nvar)) {
        lua_xmove(L1, L, 1);
        lua_pushstring(L, name);
        lua_rotate(L, -2, 1);
        return 2;
    } else {
        return ret_nil(L);
    }
}

static int safe_debug_getinfo(lua_State* L) {
    int arg = 0;
    lua_State* L1 = get_debug_thread(L, arg);
    const char* opt = luaL_optstring(L, arg + 2, "flnStu");
    luaL_argcheck(L, opt[0] != '>', arg + 2, "invalid option");
    check_debug_stack(L, L1, 3);

    lua_Debug ar{};
    const int saved_top1 = (L != L1) ? lua_gettop(L1) : 0;
    const bool is_fn = lua_isfunction(L, arg + 1) != 0;
    if (is_fn) { opt = lua_pushfstring(L, ">%s", opt); lua_pushvalue(L, arg + 1); lua_xmove(L, L1, 1); }
    else if (!lua_getstack(L1, static_cast<int>(luaL_checkinteger(L, arg + 1)), &ar)) return ret_nil(L);
    if (!lua_getinfo(L1, opt, &ar)) { if (L != L1) lua_settop(L1, saved_top1); return luaL_argerror(L, arg + 2, "invalid option"); }

    lua_newtable(L);
    if (std::strchr(opt, 'S')) {
        set_field(L, -1, "source", ar.source);
        set_field(L, -1, "short_src", ar.short_src);
        set_field(L, -1, "linedefined", ar.linedefined);
        set_field(L, -1, "lastlinedefined", ar.lastlinedefined);
        set_field(L, -1, "what", ar.what);
    }
    if (std::strchr(opt, 'l')) set_field(L, -1, "currentline", ar.currentline);
    if (std::strchr(opt, 'u')) {
        set_field(L, -1, "nups", ar.nups);
        set_field(L, -1, "nparams", ar.nparams);
        set_field(L, -1, "isvararg", ar.isvararg != 0);
    }
    if (std::strchr(opt, 'n')) {
        set_field(L, -1, "name", ar.name);
        set_field(L, -1, "namewhat", ar.namewhat);
    }
    if (std::strchr(opt, 't')) set_field(L, -1, "istailcall", ar.istailcall != 0);
    auto move_top = [&]() { if (L == L1) lua_rotate(L, -2, 1); else lua_xmove(L1, L, 1); };
    if (std::strchr(opt, 'L')) { move_top(); lua_setfield(L, -2, "activelines"); }
    if (std::strchr(opt, 'f')) {
        move_top();
        if (!is_fn && lua_iscfunction(L, -1)) { lua_pop(L, 1); lua_pushnil(L); }
        lua_setfield(L, -2, "func");
    }
    return 1;
}

static lua_State* get_or_create_lua_state() {
    if (g_main_L) return g_main_L;
    lua_State* L = lua_newstate2(l_alloc, nullptr, static_cast<uint32_t>(jass::call("GetRandomInt", 0, 0x7FFFFFFF)));
    if (!L) return nullptr;
    g_main_L = L;
    g_lua_owner_tid.store(GetCurrentThreadId(), std::memory_order_release);

    luaL_requiref(L, "_G", luaopen_base, 1);
    if (!g_allow_dll) {
        clear_fields(L, -1, { "dofile", "loadfile" });
        set_field(L, -1, "load", sandboxed_load);
        set_field(L, -1, "loadstring", sandboxed_loadstring);
    }
    lua_pop(L, 1);

    luaL_requiref(L, LUA_LOADLIBNAME, luaopen_package, 1);
    if (!g_allow_dll) {
        clear_fields(L, -1, { "loadlib" });
        set_field(L, -1, "searchpath", storm_package_searchpath);
        set_field(L, -1, "cpath", "");
    }
    set_field(L, -1, "path", "?.lua;?\\init.lua;scripts\\?.lua;scripts\\?\\init.lua");
    lua_newtable(L);
    lua_pushcfunction(L, searcher_preload);
    lua_rawseti(L, -2, 1);
    lua_pushcfunction(L, searcher_storm);
    lua_rawseti(L, -2, 2);
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, "loaders");
    lua_setfield(L, -2, "searchers");
    lua_pop(L, 1);

    static const luaL_Reg kPlainLibs[] = {
        { LUA_COLIBNAME, luaopen_coroutine }, { LUA_TABLIBNAME, luaopen_table },
        { LUA_STRLIBNAME, luaopen_string }, { LUA_UTF8LIBNAME, luaopen_utf8 },
        { LUA_BITLIBNAME, luaopen_bit32 }, { nullptr, nullptr }
    };
    for (const luaL_Reg* r = kPlainLibs; r->name; ++r) { luaL_requiref(L, r->name, r->func, 1); lua_pop(L, 1); }

    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    set_field(L, -1, "random", jass_math_random);
    set_field(L, -1, "randomseed", jass_math_randomseed);
    lua_pop(L, 1);

    luaL_requiref(L, LUA_DBLIBNAME, luaopen_debug, 1);
    clear_fields(L, -1, { "debug" });
    static const luaL_Reg kSafeDebugAll[] = {
        { "getinfo", safe_debug_getinfo }, { "setupvalue", safe_debug_upvalue_op<0> },
        { "setmetatable", safe_debug_metatable_op<true> }, { "setlocal", safe_debug_local_op<true> }, { nullptr, nullptr }
    };
    luaL_setfuncs(L, kSafeDebugAll, 0);
    if (!g_allow_dll) {
        clear_fields(L, -1, { "getregistry" });
        static const luaL_Reg kSafeDebugSandbox[] = {
            { "getupvalue", safe_debug_upvalue_op<1> }, { "upvalueid", safe_debug_upvalue_op<2> },
            { "getmetatable", safe_debug_metatable_op<false> }, { "getlocal", safe_debug_local_op<false> }, { nullptr, nullptr }
        };
        luaL_setfuncs(L, kSafeDebugSandbox, 0);
    }
    lua_pop(L, 1);

    luaL_requiref(L, LUA_OSLIBNAME, luaopen_os, 1);
    clear_fields(L, -1, { "execute", "exit", "getenv", "remove", "rename", "setlocale", "tmpname" });
    set_field(L, -1, "clock", os_clock_custom);
    lua_pop(L, 1);

    lua_getfield(L, LUA_REGISTRYINDEX, "_PRELOAD");
    static const luaL_Reg kPreloads[] = {
        { "jass.common", open_jass_func_table_t<YDBASE_FUNC_TABLE_JASS, 0x434F4D4Du> },
        { "jass.japi", open_jass_func_table_t<YDBASE_FUNC_TABLE_JAPI, 0x4A415049u> },
        { "jass.ai", open_jass_func_table_t<YDBASE_FUNC_TABLE_AI, 0x4149464Eu> },
        { "jass.globals", open_jass_globals },
        { "jass.hook", open_proxy_t<jass_hook_index, jass_hook_newindex> },
        { "jass.runtime", open_proxy_t<runtime_index, runtime_newindex> },
        { "jass.slk", open_jass_slk },
        { "jass.console", open_proxy_t<console_index, console_newindex> },
        { "jass.debug", open_jass_debug }, { "jass.message", open_jass_message },
        { "jass.bignum", open_jass_bignum }, { "jass.log", open_jass_log },
        { "jass.debugger", [](lua_State* S) {
            static const luaL_Reg k[] = { { "listen", noop_cfunc }, { "write", noop_cfunc }, { nullptr, nullptr } };
            luaL_newlib(S, k);
            return 1;
        } },
        { "jass.selector", empty_table_cfunc },
        { "jass.code", open_vm_proxy_t<jass_code_index, true, jass_code_newindex, jass_code_pairs> },
        { "jass.storm", open_jass_storm }, { nullptr, nullptr }
    };
    luaL_setfuncs(L, kPreloads, 0);
    lua_pop(L, 1);

    static const luaL_Reg kHandleMeta[] = {
        { "__gc", handle_gc }, { "__eq", handle_eq }, { "__tostring", handle_tostring }, { nullptr, nullptr }
    };
    init_locked_metatable(L, kHandleMetaName, kHandleMeta);
    lua_pop(L, 1);
    lua_newtable(L);
    lua_newtable(L);
    set_field(L, -1, "__mode", "v");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &handle_RegistryKey);
    return L;
}

// ============================================================================
// JASS Entry Points & Exported Plugin Entry Points
// ============================================================================

static uintptr_t __cdecl EXExecuteScript(uintptr_t script_str) {
    const char* s = jass::from_string(script_str);
    lua_State* L = s ? get_or_create_lua_state() : nullptr;
    if (!L || !lua_checkstack(L, 8)) return 0;
    if (luaL_loadbufferx(L, s, std::strlen(s), s, "t") != LUA_OK) { report_lua_error(L, true); return 0; }
    if (safe_call(L, 0, 1, true) != LUA_OK) return 0;
    uintptr_t res = 0;
    if (lua_isstring(L, -1) || lua_isnumber(L, -1)) {
        const char* ret_s = lua_tostring(L, -1);
        res = static_cast<uint32_t>(jass::create_string(ret_s ? ret_s : ""));
    }
    lua_pop(L, 1);
    return res;
}

static void __cdecl FakeCheat(uintptr_t cheat_str) {
    const char* raw = jass::from_trigstring(jass::from_string(cheat_str));
    if (raw && std::strncmp(raw, "exec-lua:", 9) == 0) {
        const char* p = raw + 9;
        while (*p == ' ') ++p;
        if (*p) {
            if (lua_State* L = get_or_create_lua_state(); L && lua_checkstack(L, 8)) {
                lua_getglobal(L, "require");
                lua_pushstring(L, p);
                safe_call(L, 1, 0, true);
            }
        }
    }
    if (g_real_cheat) reinterpret_cast<void(__cdecl*)(uintptr_t)>(g_real_cheat)(cheat_str);
}

static void __cdecl on_game_reset_cb(uintptr_t, void*) { clear_lua_state(); }

} // namespace

extern "C" void __cdecl Initialize() {
    static bool s_initialized = false;
    if (s_initialized) return;
    s_initialized = true;
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&Initialize), &pinned);
    ydbase_register_game_reset_cb(&on_game_reset_cb, nullptr);
    jass::japi_add(reinterpret_cast<uintptr_t>(&EXExecuteScript), "EXExecuteScript", "(S)S");
    jass::japi_hook("Cheat", &g_real_cheat, reinterpret_cast<uintptr_t>(&FakeCheat));
}

extern "C" const char* __cdecl PluginName() { return "yd_lua_engine"; }
extern "C" void __cdecl SetAllowDll(int allow) { g_allow_dll = (allow != 0); }
extern "C" void __cdecl SetWindow(HWND hwnd) { g_hwnd = hwnd; }

extern "C" uint32_t __cdecl yd_lua_capture_crash_traceback_for_thread(DWORD targetTid, char* outBuf, uint32_t outCap) noexcept {
    if (!outBuf || outCap < 16 || targetTid == 0) return 0;
    outBuf[0] = '\0';
    __try {
        const DWORD ownerTid = g_lua_owner_tid.load(std::memory_order_acquire);
        lua_State* L = g_main_L;
        if (g_clearing_lua_state || !ownerTid || targetTid != ownerTid || !L) return 0;
        uint32_t pos = 0;
        for (int level = 0; level < 16; ++level) {
            lua_Debug ar{};
            if (!lua_getstack(L, level, &ar)) break;
            if (!lua_getinfo(L, "Sln", &ar)) continue;
            const char* src = ar.short_src[0] ? ar.short_src : (ar.source ? ar.source : "?");
            const char* fn = (ar.name && ar.name[0]) ? ar.name : ((ar.what && ar.what[0] == 'm') ? "<main>" : "?");
            char lineBuf[384]{}, lnTag[16]{};
            if (ar.currentline > 0) std::snprintf(lnTag, sizeof(lnTag), ":%d", ar.currentline);
            const int written = std::snprintf(lineBuf, sizeof(lineBuf), "%s  #%d %s%s (%s)", pos ? "\n" : "", level, src, lnTag, fn);
            if (written <= 0) continue;
            const size_t len = (std::min)(static_cast<size_t>(written), sizeof(lineBuf) - 1);
            if (pos + len >= outCap) break;
            std::memcpy(outBuf + pos, lineBuf, len);
            pos += static_cast<uint32_t>(len);
            outBuf[pos] = '\0';
        }
        return pos;
    } __except (EXCEPTION_EXECUTE_HANDLER) { outBuf[0] = '\0'; return 0; }
}

extern "C" uint32_t __cdecl yd_lua_capture_crash_traceback(char* outBuf, uint32_t outCap) noexcept {
    return yd_lua_capture_crash_traceback_for_thread(GetCurrentThreadId(), outBuf, outCap);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hModule);
    else if (ul_reason_for_call == DLL_PROCESS_DETACH && lpReserved == nullptr) clear_lua_state();
    return TRUE;
}

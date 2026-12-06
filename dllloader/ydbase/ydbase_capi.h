#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#if defined(YDBASE_CAPI_EXPORTS)
#define YDBASE_CAPI __declspec(dllexport)
#elif defined(YDBASE_CAPI_DYNAMIC)
#define YDBASE_CAPI
#else
#define YDBASE_CAPI __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// Pure C-ABI interface for cross-module calls under /MT (zero cross-heap STL)
// ============================================================================

enum ydbase_func_table_kind {
    YDBASE_FUNC_TABLE_JASS = 0, // common.j native table
    YDBASE_FUNC_TABLE_JAPI = 1, // japi_function table (EX* / Dz* / KK*)
    YDBASE_FUNC_TABLE_AI   = 2  // common.ai native table (124 entries on 1.27a)
};

enum ydbase_conv_mode {
    YDBASE_CONV_REPLACE = 0,
    YDBASE_CONV_STOP    = 1
};

#define YDBASE_MAX_FUNC_PARAMS 32u

struct ydbase_func_info {
    uintptr_t address;
    uint32_t  return_type;
    uint32_t  param_count;
    uint32_t  params[YDBASE_MAX_FUNC_PARAMS];
    uint32_t  valid;
};

typedef void(__cdecl* ydbase_game_reset_fn)(uintptr_t arg, void* ctx);
typedef bool(__cdecl* ydbase_vmpq_watch_fn)(
    const char* filename,
    const void** pbuf,
    uint32_t* psize,
    uint32_t reserve_size,
    void* ctx);
typedef bool(__cdecl* ydbase_vmpq_map_has_fn)(const char* filename, void* ctx);
typedef void(__cdecl* ydbase_vmpq_event_fn)(const char* event_name, const char* info, void* ctx);
typedef bool(__cdecl* ydbase_func_enum_cb)(
    const char* name,
    const struct ydbase_func_info* info,
    void* ctx);
typedef bool(__fastcall* ydbase_wndproc_filter_fn)(
    uintptr_t this_ptr,
    uintptr_t edx_zero,
    uintptr_t msg_arg);

// 1. Game reset event callbacks (no std::function across CRT heaps)
YDBASE_CAPI bool __cdecl ydbase_register_game_reset_cb(ydbase_game_reset_fn cb, void* ctx);
YDBASE_CAPI bool __cdecl ydbase_unregister_game_reset_cb(ydbase_game_reset_fn cb, void* ctx);

// 2. Virtual MPQ C-ABI callbacks and path mounts
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_open_path_w(const wchar_t* path, uint32_t priority);
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_close_path_w(const wchar_t* path, uint32_t priority);
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_watch_cb(const char* filename, ydbase_vmpq_watch_fn cb, void* ctx);
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_force_watch_cb(const char* filename, ydbase_vmpq_watch_fn cb, void* ctx);
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_map_load_cb(ydbase_vmpq_watch_fn cb, void* ctx);
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_map_has_cb(ydbase_vmpq_map_has_fn cb, void* ctx);
YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_event_cb(ydbase_vmpq_event_fn cb, void* ctx);

// 3. Encoding and path helpers (caller-owned buffers; return required char count excluding NUL)
YDBASE_CAPI size_t __cdecl ydbase_u2w_copy(
    const char* src,
    size_t src_len,
    wchar_t* dst,
    size_t dst_cap,
    uint32_t conv_mode);
YDBASE_CAPI size_t __cdecl ydbase_w2u_copy(
    const wchar_t* src,
    size_t src_len,
    char* dst,
    size_t dst_cap,
    uint32_t conv_mode);
YDBASE_CAPI size_t __cdecl ydbase_path_get_copy(
    uint32_t path_type,
    wchar_t* dst,
    size_t dst_cap);

// 4. JASS / JAPI / AI function table queries, enumeration, updates, and invocation
YDBASE_CAPI bool __cdecl ydbase_jass_lookup_function(
    int table_kind,
    const char* name,
    struct ydbase_func_info* out_info);
YDBASE_CAPI bool __cdecl ydbase_jass_lookup_function_slot(
    int table_kind,
    const char* name,
    struct ydbase_func_info* out_info,
    const volatile uintptr_t** out_addr_slot);
YDBASE_CAPI uint64_t __cdecl ydbase_jass_get_table_generation(void);
YDBASE_CAPI size_t __cdecl ydbase_jass_enum_functions(
    int table_kind,
    ydbase_func_enum_cb cb,
    void* ctx);
YDBASE_CAPI bool __cdecl ydbase_jass_set_japi_entry(
    const char* name,
    const char* def,
    uintptr_t func_addr);
YDBASE_CAPI uint32_t __cdecl ydbase_jass_call_capi(
    const struct ydbase_func_info* info,
    const uintptr_t* raw_args,
    uint32_t arg_count);
// Idempotently re-applies all queued async hooks to the active JASS native table
// (safe to call after outer RegisterNativeFunctions hooks such as kkapi_local_plugin register Dz* natives).
YDBASE_CAPI void __cdecl ydbase_jass_reapply_async_hooks(void);

// 5. JASS globals (sets [node+0x18]=[node+0x1C], auto-grows arrays <8192) and safe string helpers.
//    Ownership contract for STRING (type 6) / STRING_ARRAY (type 11) writes:
//    ydbase_jass_global_write_scalar and ydbase_jass_global_write_array take ownership of 1 refcount
//    of 'value' from the caller and unconditionally unref any previously stored non-zero string_id
//    (including when old_val == value, because interned string creation increments refcount).
YDBASE_CAPI bool __cdecl ydbase_jass_global_read_scalar(
    const char* name,
    uint32_t* out_type,
    uint32_t* out_value,
    uint32_t* out_initialized);
YDBASE_CAPI bool __cdecl ydbase_jass_global_write_scalar(const char* name, uint32_t value);
YDBASE_CAPI bool __cdecl ydbase_jass_global_read_array(
    const char* name,
    int32_t index,
    uint32_t* out_type,
    uint32_t* out_value);
YDBASE_CAPI bool __cdecl ydbase_jass_global_write_array(
    const char* name,
    int32_t index,
    uint32_t value);
YDBASE_CAPI void __cdecl ydbase_jass_string_unref(uint32_t string_id);
YDBASE_CAPI const char* __cdecl ydbase_jass_from_stringid_safe(uint32_t runtime_string_id);
YDBASE_CAPI const char* __cdecl ydbase_jass_from_symbolid_safe(uint32_t sym_id);

// 6. JASS code trampoline without std::vector across DLL boundaries
YDBASE_CAPI uintptr_t __cdecl ydbase_jass_trampoline_create_code(
    uintptr_t callback,
    uintptr_t param1,
    uintptr_t param2,
    uint32_t return_type,
    const uint32_t* params,
    uint32_t param_count);

// 7. Message dispatch (strict __fastcall filter) & player selection (CPlayerWar3* or pid < 0x10)
YDBASE_CAPI void __cdecl ydbase_message_add_filter(ydbase_wndproc_filter_fn filter);
YDBASE_CAPI void __cdecl ydbase_message_remove_filter(ydbase_wndproc_filter_fn filter);
YDBASE_CAPI uintptr_t __cdecl ydbase_player_selection(uintptr_t player_obj_or_pid);

#ifdef __cplusplus
} // extern "C"
#endif

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../ydbase/ydbase_capi.h"
#include <cstddef>
#include <cstdint>

namespace base {

namespace win {
class pe_reader {
public:
    HMODULE m_module;
};
} // namespace win

namespace hook {
__declspec(dllimport) uintptr_t __cdecl replace_pointer(uintptr_t address, uintptr_t new_value);
__declspec(dllimport) uintptr_t __cdecl iat(HMODULE hModule, const char* dll_name, const char* api_name, uintptr_t new_function);
} // namespace hook

namespace warcraft3 {

struct jass_vm_t;
struct objectid_64 {
    uint32_t a;
    uint32_t b;
};

namespace hashtable {
struct variable_node {
    uint32_t hash;
    uintptr_t unk1;
    variable_node* next;
    uintptr_t unk3;
    uintptr_t unk4;
    const char* name;
    uintptr_t unk6;
    uint32_t type;
    uint32_t value;
};
struct code_node {
    uint32_t hash;
    uintptr_t unk1;
    code_node* next;
    uintptr_t unk3;
    uintptr_t unk4;
    const char* name;
    uintptr_t unk6;
    uint32_t result_type;
};
static_assert(offsetof(variable_node, type) == 0x1C, "variable_node::type must be at +0x1C");
static_assert(offsetof(variable_node, value) == 0x20, "variable_node::value must be at +0x20");
static_assert(offsetof(code_node, unk6) == 0x18, "code_node::unk6 must be at +0x18");
static_assert(offsetof(code_node, result_type) == 0x1C, "code_node::result_type must be at +0x1C");
struct native_func_node {
    uint32_t unk0;
    uint32_t hash;
    uintptr_t unk2;
    native_func_node* next;
    uintptr_t unk4;
    uintptr_t unk5;
    const char* name;
    uintptr_t func_address;
    uint32_t param_count;
    const char* param_list;
};
} // namespace hashtable

__declspec(dllimport) jass_vm_t* __cdecl get_jass_vm();
__declspec(dllimport) hashtable::native_func_node* __cdecl get_native_function_hashtable();
__declspec(dllimport) uintptr_t __cdecl get_current_jass_pos();
__declspec(dllimport) uintptr_t __cdecl next_opcode(uintptr_t address, uint8_t opcode, size_t length);
__declspec(dllimport) uintptr_t __cdecl convert_function(uintptr_t address);
__declspec(dllimport) const char* __cdecl get_class_name(uintptr_t obj);
__declspec(dllimport) uintptr_t __cdecl find_objectid_64(const objectid_64& id);
__declspec(dllimport) uintptr_t __cdecl handle_to_object(uint32_t handle);
__declspec(dllimport) uint32_t __cdecl object_to_handle(uintptr_t obj);

namespace player {
__declspec(dllimport) uintptr_t __cdecl local();
} // namespace player

class basic_searcher {
public:
    win::pe_reader m_pe;
    uintptr_t m_rdata_beg = 0;
    uintptr_t m_rdata_end = 0;
    uintptr_t m_data_beg = 0;
    uintptr_t m_data_end = 0;
    uintptr_t m_text_beg = 0;
    uintptr_t m_text_end = 0;

    __declspec(dllimport) uintptr_t base() const noexcept;
    __declspec(dllimport) uintptr_t search_int_in_rdata(uint32_t value) const noexcept;
    __declspec(dllimport) uintptr_t search_int_in_text(uint32_t value) const noexcept;
    __declspec(dllimport) uintptr_t search_int_in_text(uint32_t value, uintptr_t beg) const noexcept;
    __declspec(dllimport) uintptr_t search_string_ptr(const char* str, size_t length) const noexcept;
    __declspec(dllimport) uintptr_t search_string(const char* str) const noexcept;
    __declspec(dllimport) uintptr_t search_string(const char* str, size_t length) const noexcept;
};

class war3_searcher : public basic_searcher {
public:
    uint32_t m_version = 0;
    uintptr_t m_get_instance = 0;
    uintptr_t m_get_gameui = 0;

    __declspec(dllimport) uint32_t get_version() const noexcept;
    __declspec(dllimport) uintptr_t current_function(uintptr_t address) noexcept;
    __declspec(dllimport) uintptr_t get_gameui(uint32_t unk0, uint32_t unk1) noexcept;
};

__declspec(dllimport) war3_searcher& __cdecl get_war3_searcher();

namespace virtual_mpq {
__declspec(dllimport) bool __cdecl initialize(HMODULE hMod, bool in_war3);
} // namespace virtual_mpq

namespace jass {

enum variable_type : int {
    TYPE_NONE    = 0,
    TYPE_BOOLEAN = 'B',
    TYPE_CODE    = 'C',
    TYPE_HANDLE  = 'H',
    TYPE_INTEGER = 'I',
    TYPE_REAL    = 'R',
    TYPE_STRING  = 'S',
    TYPE_NOTHING = 'V',
};

enum OPCODE_VARIABLE_TYPE : int {
    OPCODE_VARIABLE_NOTHING       = 0,
    OPCODE_VARIABLE_UNKNOWN       = 1,
    OPCODE_VARIABLE_NULL          = 2,
    OPCODE_VARIABLE_CODE          = 3,
    OPCODE_VARIABLE_INTEGER       = 4,
    OPCODE_VARIABLE_REAL          = 5,
    OPCODE_VARIABLE_STRING        = 6,
    OPCODE_VARIABLE_HANDLE        = 7,
    OPCODE_VARIABLE_BOOLEAN       = 8,
    OPCODE_VARIABLE_INTEGER_ARRAY = 9,
    OPCODE_VARIABLE_REAL_ARRAY    = 10,
    OPCODE_VARIABLE_STRING_ARRAY  = 11,
    OPCODE_VARIABLE_HANDLE_ARRAY  = 12,
    OPCODE_VARIABLE_BOOLEAN_ARRAY = 13,
};

enum jass_args_type : int {};

class string_fake {
public:
    uint32_t m_pad0[2];
    void* m_self;
    uint32_t m_pad1[4];
    const char* m_str;

    __declspec(dllimport) string_fake() noexcept;
    __declspec(dllimport) string_fake(const char* s) noexcept;
    __declspec(dllimport) string_fake(const string_fake& rhs) noexcept;
    __declspec(dllimport) ~string_fake() noexcept;
    __declspec(dllimport) string_fake& operator=(const string_fake& rhs) noexcept;
    __declspec(dllimport) string_fake& operator=(const char* s) noexcept;
    __declspec(dllimport) operator uint32_t() const noexcept;
};

class code_func {
public:
    hashtable::code_node* m_ptr;
    __declspec(dllimport) code_func(const char* name) noexcept;
    __declspec(dllimport) const char* name() const noexcept;
    __declspec(dllimport) jass_args_type result_type() const noexcept;
    __declspec(dllimport) bool is_vaild() const noexcept;
    __declspec(dllimport) hashtable::code_node* ptr() const noexcept;
};

class global_variable {
public:
    hashtable::variable_node* m_ptr;

    __declspec(dllimport) global_variable(const char* name) noexcept;
    __declspec(dllimport) global_variable(hashtable::variable_node* ptr) noexcept;
    __declspec(dllimport) hashtable::variable_node* ptr() const noexcept;
    __declspec(dllimport) OPCODE_VARIABLE_TYPE type() const noexcept;
    __declspec(dllimport) const char* name() const noexcept;
    __declspec(dllimport) bool is_vaild() const noexcept;
    __declspec(dllimport) bool is_array() const noexcept;
    __declspec(dllimport) uint32_t array_size() const noexcept;
};

__declspec(dllimport) float __cdecl from_real(uint32_t v);
__declspec(dllimport) uint32_t __cdecl to_real(float v);
__declspec(dllimport) const char* __cdecl from_string(uint32_t v);
__declspec(dllimport) uintptr_t __cdecl create_string(const char* v);
__declspec(dllimport) const char* __cdecl from_trigstring(const char* v);

__declspec(dllimport) void __cdecl handle_ref(uint32_t h);
__declspec(dllimport) void __cdecl handle_unref(uint32_t h);

__declspec(dllimport) uintptr_t __cdecl call(const char* name, ...);
__declspec(dllimport) bool __cdecl japi_add(uintptr_t f, const char* name, const char* def);
__declspec(dllimport) bool __cdecl japi_hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc);
__declspec(dllimport) uint32_t __cdecl hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc, uint32_t flags);
__declspec(dllimport) uint32_t __cdecl unhook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc, uint32_t flags);
__declspec(dllimport) uintptr_t __cdecl trampoline_create(uintptr_t callback, uintptr_t param1, uintptr_t param2);

} // namespace jass
} // namespace warcraft3
} // namespace base

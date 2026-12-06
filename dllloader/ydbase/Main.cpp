#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <commdlg.h>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <cctype>
#include <cmath>
#include <atomic>
#include <string>
#include <string_view>
#include <vector>
#include <list>
#include <map>
#include <unordered_map>
#include <functional>
#include <filesystem>
#include <fstream>
#include <exception>
#include <system_error>
#include <mutex>
#include <memory>
#include <algorithm>
#include <tuple>

#include "hde32.h"
#include "detours.h"
#include "JassHookReapplyLogic.h"
#include "ObjectHandleCache.h"
#include "VirtualMpqPollThrottle.h"
#include "../common/PeUtils.h"
#include "../common/WinString.h"
#include "../dllloader/BuiltInFontRuntime.h"
#define YDBASE_CAPI_EXPORTS
#include "ydbase_capi.h"

#define YDBASE_EXPORT __declspec(dllexport)

namespace base {

// ============================================================================
// 1. Exceptions: base::exception, base::system_exception, base::windows_exception
// ============================================================================

static char* format_local_va(const char* fmt, va_list ap) noexcept {
    if (!fmt) return nullptr;
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int len = _vscprintf(fmt, ap_copy);
    va_end(ap_copy);
    if (len < 0) return nullptr;
    size_t buf_size = static_cast<size_t>(len) + 1;
    char* tmp = static_cast<char*>(LocalAlloc(0, buf_size));
    if (!tmp) return nullptr;
    int written = vsprintf_s(tmp, buf_size, fmt, ap);
    if (written <= 0) {
        LocalFree(tmp);
        return nullptr;
    }
    return tmp;
}

static char* format_local_fmt(const char* fmt, ...) noexcept {
    va_list ap;
    va_start(ap, fmt);
    char* res = format_local_va(fmt, ap);
    va_end(ap);
    return res;
}

static char* clone_local_str(char* src) noexcept {
    if (!src) return nullptr;
    SIZE_T sz = LocalSize(src);
    if (!sz) return nullptr;
    char* dst = static_cast<char*>(LocalAlloc(0, sz));
    if (!dst) return nullptr;
    std::memcpy(dst, src, sz);
    return dst;
}

class exception : public std::exception {
public:
    exception() noexcept : std::exception(), m_what(nullptr) {}

    YDBASE_EXPORT exception(const char* fmt, ...) noexcept : std::exception(), m_what(nullptr) {
#pragma comment(linker, "/EXPORT:??0exception@base@@QAA@PBDZZ=" __FUNCDNAME__)
        va_list ap;
        va_start(ap, fmt);
        m_what = format_local_va(fmt, ap);
        va_end(ap);
    }

    YDBASE_EXPORT exception(const exception& rhs) noexcept : std::exception(rhs), m_what(clone_local_str(rhs.m_what)) {
#pragma comment(linker, "/EXPORT:??0exception@base@@QAE@ABV01@@Z=" __FUNCDNAME__)
    }

    YDBASE_EXPORT virtual ~exception() noexcept override {
#pragma comment(linker, "/EXPORT:??1exception@base@@UAE@XZ=" __FUNCDNAME__)
        if (m_what) {
            LocalFree(m_what);
            m_what = nullptr;
        }
    }

    YDBASE_EXPORT virtual const char* what() const noexcept override {
#pragma comment(linker, "/EXPORT:?what@exception@base@@UBEPBDXZ=" __FUNCDNAME__)
        return m_what ? m_what : "";
    }

protected:
    char* m_what;
};

class system_exception : public exception {
public:
    system_exception(const std::error_code& ec, const char* msg) noexcept : exception(), m_code(ec) {
        std::string err_msg = ec.message();
        m_what = format_local_fmt("%s : %s", msg ? msg : ec.category().name(), err_msg.c_str());
    }

    YDBASE_EXPORT system_exception(const system_exception& rhs) noexcept : exception(rhs), m_code(rhs.m_code) {
#pragma comment(linker, "/EXPORT:??0system_exception@base@@QAE@ABV01@@Z=" __FUNCDNAME__)
    }

    virtual ~system_exception() noexcept override = default;

protected:
    std::error_code m_code;
};

class windows_exception : public system_exception {
public:
    YDBASE_EXPORT windows_exception(const char* msg, int err_code) noexcept
        : system_exception(std::error_code(err_code, std::system_category()), msg) {
#pragma comment(linker, "/EXPORT:??0windows_exception@base@@QAE@PBDH@Z=" __FUNCDNAME__)
    }

    YDBASE_EXPORT windows_exception(const windows_exception& rhs) noexcept : system_exception(rhs) {
#pragma comment(linker, "/EXPORT:??0windows_exception@base@@QAE@ABV01@@Z=" __FUNCDNAME__)
    }

    YDBASE_EXPORT virtual ~windows_exception() noexcept override {
#pragma comment(linker, "/EXPORT:??1windows_exception@base@@UAE@XZ=" __FUNCDNAME__)
    }
};

// ============================================================================
// 2. Streams: base::file::read_stream, base::file::write_stream
// ============================================================================

namespace file {

class read_stream {
public:
    std::fstream m_stream;

    YDBASE_EXPORT read_stream(const std::wstring& filename)
        : m_stream(filename.c_str(), std::ios::in | std::ios::binary) {
#pragma comment(linker, "/EXPORT:??0read_stream@file@base@@QAE@ABV?$basic_string@_WU?$char_traits@_W@std@@V?$allocator@_W@2@@std@@@Z=" __FUNCDNAME__)
        if (m_stream.fail()) {
            const std::string u8 = wc3_common::WideToUtf8(filename);
            throw base::exception("Can not open file %s.", u8.c_str());
        }
    }

    YDBASE_EXPORT ~read_stream() noexcept {
#pragma comment(linker, "/EXPORT:??1read_stream@file@base@@QAE@XZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??1write_stream@file@base@@QAE@XZ=" __FUNCDNAME__)
        m_stream.close();
    }
};

class write_stream {
public:
    std::fstream m_stream;

    YDBASE_EXPORT write_stream(const char* filename)
        : m_stream(filename, std::ios::out | std::ios::binary) {
#pragma comment(linker, "/EXPORT:??0write_stream@file@base@@QAE@PBD@Z=" __FUNCDNAME__)
        if (m_stream.fail()) {
            throw base::exception("Can not open file %s.", filename ? filename : "");
        }
    }

    ~write_stream() noexcept {
        m_stream.close();
    }
};

} // namespace file

// ============================================================================
// 3. String Conversion: base::u2w, base::w2u
// ============================================================================

class conv_method {
public:
    uint32_t value;
    conv_method(uint32_t v = 0) : value(v) {}
};

template <typename DstStr, typename SrcView, typename ConvFn>
static DstStr convert_utf8_with_fallback(SrcView src, conv_method how, DWORD strict_flag, ConvFn&& conv_fn) {
    using CharT = typename DstStr::value_type;
    auto fallback = [&]() -> DstStr {
        return (how.value & 0xFFFFu) != 0u ? DstStr(1, static_cast<CharT>(how.value & 0xFFFFu)) : DstStr();
    };
    if (src.empty()) return DstStr();
    if (src.size() > static_cast<size_t>(INT_MAX)) return fallback();
    const int src_len = static_cast<int>(src.size());
    const DWORD flags = ((how.value >> 16) == 1u) ? strict_flag : 0u;
    const int len = conv_fn(flags, src.data(), src_len, nullptr, 0);
    if (len <= 0) return fallback();
    DstStr res(static_cast<size_t>(len), CharT(0));
    const int written = conv_fn(flags, src.data(), src_len, res.data(), len);
    if (written <= 0) return fallback();
    if (written < len) res.resize(static_cast<size_t>(written));
    return res;
}

std::wstring __cdecl u2w(const std::string_view& str, conv_method how) {
#pragma comment(linker, "/EXPORT:?u2w@base@@YA?AV?$basic_string@_WU?$char_traits@_W@std@@V?$allocator@_W@2@@std@@ABV?$basic_string_view@DU?$char_traits@D@std@@@3@Vconv_method@1@@Z=" __FUNCDNAME__)
    return convert_utf8_with_fallback<std::wstring>(str, how, MB_ERR_INVALID_CHARS,
        [](DWORD flags, const char* s, int slen, wchar_t* dst, int dlen) noexcept {
            return MultiByteToWideChar(CP_UTF8, flags, s, slen, dst, dlen);
        });
}

std::string __cdecl w2u(const std::wstring_view& wstr, conv_method how) {
#pragma comment(linker, "/EXPORT:?w2u@base@@YA?AV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@ABV?$basic_string_view@_WU?$char_traits@_W@std@@@3@Vconv_method@1@@Z=" __FUNCDNAME__)
    return convert_utf8_with_fallback<std::string>(wstr, how, WC_ERR_INVALID_CHARS,
        [](DWORD flags, const wchar_t* s, int slen, char* dst, int dlen) noexcept {
            return WideCharToMultiByte(CP_UTF8, flags, s, slen, dst, dlen, nullptr, nullptr);
        });
}

// ============================================================================
// 4. Path Utilities: base::path::equal, normalize, get
// ============================================================================

namespace path {

enum PATH_TYPE : int {
    DIR_EXE = 0,
    DIR_MODULE = 1,
    DIR_TEMP = 2,
    DIR_WINDOWS = 3,
    DIR_SYSTEM = 4,
    DIR_PROGRAM_FILES = 5,
    DIR_IE_INTERNET_CACHE = 6,
    DIR_COMMON_START_MENU = 7,
    DIR_START_MENU = 8,
    DIR_APP_DATA = 9,
    DIR_COMMON_APP_DATA = 10,
    DIR_PROFILE = 11,
    DIR_LOCAL_APP_DATA = 12,
    DIR_SOURCE = 13,
    DIR_USER_DESKTOP = 14,
    DIR_COMMON_DESKTOP = 15,
    DIR_USER_QUICK_LAUNCH = 16,
    DIR_DEFAULT_USER_QUICK_LAUNCH = 17,
    DIR_TASKBAR_PINS = 18,
    DIR_PERSONAL = 19,
    DIR_MYPICTURES = 20,
};

std::filesystem::path __cdecl normalize(const std::filesystem::path& p) {
#pragma comment(linker, "/EXPORT:?normalize@path@base@@YA?AV1filesystem@std@@ABV134@@Z=" __FUNCDNAME__)
    std::wstring w = p.wstring();
    for (wchar_t& ch : w) {
        if (ch == L'/') ch = L'\\';
    }
    wchar_t buf[MAX_PATH * 2] = {};
    if (!w.empty() && w.size() < MAX_PATH && PathCanonicalizeW(buf, w.c_str())) {
        return std::filesystem::path(buf);
    }
    return p.lexically_normal();
}

bool __cdecl equal(const std::filesystem::path& lhs, const std::filesystem::path& rhs) {
#pragma comment(linker, "/EXPORT:?equal@path@base@@YA_NABV1filesystem@std@@0@Z=" __FUNCDNAME__)
    std::wstring l = normalize(lhs).wstring();
    std::wstring r = normalize(rhs).wstring();
    while (l.size() > 3 && (l.back() == L'\\' || l.back() == L'/')) l.pop_back();
    while (r.size() > 3 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
    return _wcsicmp(l.c_str(), r.c_str()) == 0;
}

static std::filesystem::path get_module_path(HMODULE hMod) {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(hMod, buf, _countof(buf));
    if (len == 0) return std::filesystem::path();
    return std::filesystem::path(std::wstring(buf, len));
}

static std::filesystem::path get_shfolder(int csidl) {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, buf))) {
        return std::filesystem::path(buf);
    }
    return std::filesystem::path();
}

std::filesystem::path __cdecl get(PATH_TYPE type) {
#pragma comment(linker, "/EXPORT:?get@path@base@@YA?AV1filesystem@std@@W4PATH_TYPE@12@@Z=" __FUNCDNAME__)
    struct CsidlEntry { PATH_TYPE pt; int csidl; };
    static constexpr CsidlEntry kCsidlMap[] = {
        { DIR_PROGRAM_FILES, CSIDL_PROGRAM_FILES },
        { DIR_IE_INTERNET_CACHE, CSIDL_INTERNET_CACHE },
        { DIR_COMMON_START_MENU, CSIDL_COMMON_PROGRAMS },
        { DIR_START_MENU, CSIDL_PROGRAMS },
        { DIR_APP_DATA, CSIDL_APPDATA },
        { DIR_COMMON_APP_DATA, CSIDL_COMMON_APPDATA },
        { DIR_PROFILE, CSIDL_PROFILE },
        { DIR_LOCAL_APP_DATA, CSIDL_LOCAL_APPDATA },
        { DIR_USER_DESKTOP, CSIDL_DESKTOPDIRECTORY },
        { DIR_COMMON_DESKTOP, CSIDL_COMMON_DESKTOPDIRECTORY },
        { DIR_PERSONAL, CSIDL_PERSONAL },
        { DIR_MYPICTURES, CSIDL_MYPICTURES },
    };
    for (const auto& entry : kCsidlMap) {
        if (entry.pt == type) return get_shfolder(entry.csidl);
    }
    wchar_t buf[MAX_PATH * 2] = {};
    switch (type) {
    case DIR_EXE: return get_module_path(nullptr);
    case DIR_MODULE: {
        HMODULE hSelf = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&get),
            &hSelf);
        return get_module_path(hSelf);
    }
    case DIR_TEMP: GetTempPathW(_countof(buf), buf); return std::filesystem::path(buf);
    case DIR_WINDOWS: GetWindowsDirectoryW(buf, _countof(buf)); return std::filesystem::path(buf);
    case DIR_SYSTEM: GetSystemDirectoryW(buf, _countof(buf)); return std::filesystem::path(buf);
    case DIR_USER_QUICK_LAUNCH:
        return get(DIR_APP_DATA) / L"Microsoft" / L"Internet Explorer" / L"Quick Launch";
    case DIR_DEFAULT_USER_QUICK_LAUNCH:
        return get(DIR_PROFILE).parent_path() / L"Default User" / L"Application Data" / L"Microsoft" / L"Internet Explorer" / L"Quick Launch";
    case DIR_TASKBAR_PINS:
        return get(DIR_USER_QUICK_LAUNCH) / L"User Pinned" / L"TaskBar";
    default:
        return std::filesystem::path();
    }
}

} // namespace path

// ============================================================================
// 5. Console Utilities: base::console
// ============================================================================

namespace console {

struct read_req_t {
    OVERLAPPED overlapped;
    HANDLE handle;
    wchar_t buffer[1];
};

void __cdecl enable() {
#pragma comment(linker, "/EXPORT:?enable@console@base@@YAXXZ=" __FUNCDNAME__)
    if (!GetConsoleWindow()) {
        if (!AllocConsole()) return;
    }
    FILE* fp = nullptr;
    freopen_s(&fp, "CONIN$", "r", stdin);
    freopen_s(&fp, "CONOUT$", "w", stdout);
    freopen_s(&fp, "CONOUT$", "w", stderr);
}

void __cdecl disable() {
#pragma comment(linker, "/EXPORT:?disable@console@base@@YAXXZ=" __FUNCDNAME__)
    if (GetConsoleWindow()) {
        FreeConsole();
    }
}

bool __cdecl disable_close_button() {
#pragma comment(linker, "/EXPORT:?disable_close_button@console@base@@YA_NXZ=" __FUNCDNAME__)
    HWND hwnd = GetConsoleWindow();
    if (!hwnd) return false;
    HMENU hMenu = GetSystemMenu(hwnd, FALSE);
    if (!hMenu) return false;
    return RemoveMenu(hMenu, SC_CLOSE, MF_BYCOMMAND) != FALSE;
}

bool __cdecl read_post() {
#pragma comment(linker, "/EXPORT:?read_post@console@base@@YA_NXZ=" __FUNCDNAME__)
    return false;
}

void __cdecl read_release(read_req_t* req) {
#pragma comment(linker, "/EXPORT:?read_release@console@base@@YAXPAUread_req_t@12@@Z=" __FUNCDNAME__)
    if (req) {
        delete[] reinterpret_cast<uint8_t*>(req);
    }
}

bool __cdecl read_try(read_req_t*& req) {
#pragma comment(linker, "/EXPORT:?read_try@console@base@@YA_NAAPAUread_req_t@12@@Z=" __FUNCDNAME__)
    req = nullptr;
    return false;
}

} // namespace console

// ============================================================================
// 6. Hooking & Memory Protection: base::hook, base::win::pe_reader
// ============================================================================

namespace win {

template <bool Exclusive>
struct srw_guard {
    SRWLOCK& lock;
    explicit srw_guard(SRWLOCK& l) noexcept : lock(l) {
        if constexpr (Exclusive) AcquireSRWLockExclusive(&lock);
        else AcquireSRWLockShared(&lock);
    }
    ~srw_guard() noexcept {
        if constexpr (Exclusive) ReleaseSRWLockExclusive(&lock);
        else ReleaseSRWLockShared(&lock);
    }
    srw_guard(const srw_guard&) = delete;
    srw_guard& operator=(const srw_guard&) = delete;
};
using srw_shared_guard = srw_guard<false>;
using srw_exclusive_guard = srw_guard<true>;

static bool is_readable_protect(DWORD protect) noexcept {
    if (protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    const DWORD b = protect & 0xFFu;
    return b == PAGE_READONLY || b == PAGE_READWRITE || b == PAGE_WRITECOPY ||
           b == PAGE_EXECUTE_READ || b == PAGE_EXECUTE_READWRITE || b == PAGE_EXECUTE_WRITECOPY;
}

template <typename Fn>
static bool walk_committed_regions(uintptr_t addr, size_t len, bool require_readable, Fn&& on_region) noexcept {
    if (!addr || !len || addr > UINTPTR_MAX - len) return false;
    const uintptr_t end = addr + len;
    for (uintptr_t cur = addr; cur < end; ) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) ||
            mbi.State != MEM_COMMIT ||
            (require_readable && !is_readable_protect(mbi.Protect))) {
            return false;
        }
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (region_end <= cur) return false;
        const uintptr_t clamped_end = (region_end > end) ? end : region_end;
        if (!on_region(cur, clamped_end, mbi.Protect)) return false;
        cur = region_end;
    }
    return true;
}

static bool is_readable_range(uintptr_t addr, size_t len) noexcept {
    return walk_committed_regions(addr, len, true, [](uintptr_t, uintptr_t, DWORD) noexcept { return true; });
}

static bool is_valid_cstr_in_image(uintptr_t base, uint32_t image_size, uint32_t rva) noexcept {
    if (!base || rva >= image_size || base > UINTPTR_MAX - image_size) return false;
    bool found_nul = false;
    walk_committed_regions(base + rva, static_cast<size_t>(image_size - rva), true,
        [&](uintptr_t cur, uintptr_t seg_end, DWORD) noexcept {
            if (std::memchr(reinterpret_cast<const void*>(cur), '\0', static_cast<size_t>(seg_end - cur)) != nullptr) {
                found_nul = true;
                return false;
            }
            return true;
        });
    return found_nul;
}

class pe_reader {
public:
    HMODULE m_module;

    YDBASE_EXPORT pe_reader(HMODULE hMod) noexcept : m_module(hMod) {
#pragma comment(linker, "/EXPORT:??0pe_reader@win@base@@QAE@PAUHINSTANCE__@@@Z=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??0code_func@jass@warcraft3@base@@QAE@PAUcode_node@hashtable@23@@Z=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??0global_variable@jass@warcraft3@base@@QAE@PAUvariable_node@hashtable@23@@Z=" __FUNCDNAME__)
    }

    uintptr_t module() const noexcept {
        return reinterpret_cast<uintptr_t>(m_module);
    }

    PIMAGE_DOS_HEADER get_dos_header() const noexcept {
        const uintptr_t base = module();
        if (!is_readable_range(base, sizeof(IMAGE_DOS_HEADER))) return nullptr;
        auto* dos = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
        return (dos->e_magic == IMAGE_DOS_SIGNATURE) ? dos : nullptr;
    }

    PIMAGE_NT_HEADERS get_nt_headers() const noexcept {
        auto* dos = get_dos_header();
        if (!dos) return nullptr;
        if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return nullptr;
        const uintptr_t base = module();
        const uintptr_t lfanew = static_cast<uintptr_t>(dos->e_lfanew);
        if (base > UINTPTR_MAX - lfanew) return nullptr;
        const uintptr_t nt_addr = base + lfanew;
        if (!is_readable_range(nt_addr, sizeof(IMAGE_NT_HEADERS32))) return nullptr;
        auto* nt = reinterpret_cast<PIMAGE_NT_HEADERS32>(nt_addr);
        if (nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
            nt->FileHeader.SizeOfOptionalHeader < offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory)) {
            return nullptr;
        }
        const uint64_t opt_end = static_cast<uint64_t>(lfanew) +
            offsetof(IMAGE_NT_HEADERS32, OptionalHeader) +
            static_cast<uint64_t>(nt->FileHeader.SizeOfOptionalHeader);
        const uint64_t sec_table_end = opt_end +
            static_cast<uint64_t>(nt->FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER);
        if (nt->OptionalHeader.SizeOfImage == 0 ||
            static_cast<uint64_t>(lfanew) + sizeof(IMAGE_NT_HEADERS32) > nt->OptionalHeader.SizeOfImage ||
            sec_table_end > nt->OptionalHeader.SizeOfImage ||
            base > UINTPTR_MAX - nt->OptionalHeader.SizeOfImage) {
            return nullptr;
        }
        return nt;
    }

    bool has_directory_slot(PIMAGE_NT_HEADERS nt, uint32_t directory) const noexcept {
        if (!nt || directory >= IMAGE_NUMBEROF_DIRECTORY_ENTRIES) return false;
        if (directory >= nt->OptionalHeader.NumberOfRvaAndSizes) return false;
        const size_t needed_opt = offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory) +
            static_cast<size_t>(directory + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
        return nt->FileHeader.SizeOfOptionalHeader >= needed_opt;
    }

    bool get_directory_info(uint32_t directory, uintptr_t& out_addr, uint32_t& out_size) const noexcept {
        out_addr = 0; out_size = 0;
        auto* nt = get_nt_headers();
        if (!has_directory_slot(nt, directory)) return false;
        const auto& dir = nt->OptionalHeader.DataDirectory[directory];
        if (!dir.VirtualAddress || !dir.Size) return false;
        if (directory != IMAGE_DIRECTORY_ENTRY_SECURITY) {
            const uint32_t img_sz = nt->OptionalHeader.SizeOfImage;
            if (dir.VirtualAddress >= img_sz) return false;
            const uint32_t avail = img_sz - dir.VirtualAddress;
            out_size = (dir.Size <= avail) ? dir.Size : avail;
        } else {
            out_size = dir.Size;
        }
        if (module() > UINTPTR_MAX - dir.VirtualAddress) return false;
        out_addr = module() + dir.VirtualAddress;
        return true;
    }

    PIMAGE_SECTION_HEADER get_section_by_name(const char* name) const noexcept {
        auto* nt = get_nt_headers();
        if (!nt || !name) return nullptr;
        PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
        const size_t total_bytes = static_cast<size_t>(nt->FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER);
        if (total_bytes == 0 || !is_readable_range(reinterpret_cast<uintptr_t>(sec), total_bytes)) {
            return nullptr;
        }
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
            if (std::strncmp(reinterpret_cast<const char*>(sec->Name), name, 8) == 0) {
                return sec;
            }
        }
        return nullptr;
    }

    YDBASE_EXPORT bool is_signer_valid() const noexcept {
#pragma comment(linker, "/EXPORT:?is_signer_valid@pe_reader@win@base@@QBE_NXZ=" __FUNCDNAME__)
        auto* nt = get_nt_headers();
        if (!has_directory_slot(nt, IMAGE_DIRECTORY_ENTRY_SECURITY)) return false;
        const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
        return dir.VirtualAddress != 0 && dir.Size != 0;
    }
};

} // namespace win

namespace hook {

static void pin_self_module() noexcept {
    static std::atomic<bool> s_pinned{ false };
    if (s_pinned.load(std::memory_order_acquire)) return;
    HMODULE hSelf = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&pin_self_module),
            &hSelf)) {
        s_pinned.store(true, std::memory_order_release);
    }
}

namespace detail {

static std::recursive_mutex g_mem_protect_mutex;

static bool is_exec_protect(DWORD protect) noexcept {
    const DWORD base_prot = protect & 0xFFu;
    return base_prot == PAGE_EXECUTE ||
           base_prot == PAGE_EXECUTE_READ ||
           base_prot == PAGE_EXECUTE_READWRITE ||
           base_prot == PAGE_EXECUTE_WRITECOPY;
}

static bool query_range_exec_protect(uintptr_t address, size_t size, bool& out_has_exec) noexcept {
    out_has_exec = false;
    return win::walk_committed_regions(address, size, false, [&](uintptr_t, uintptr_t, DWORD prot) noexcept {
        if (is_exec_protect(prot)) out_has_exec = true;
        return true;
    });
}

class memory_protect {
public:
    bool m_success;
    DWORD m_old_protect;
    uintptr_t m_address;
    size_t m_size;

    YDBASE_EXPORT memory_protect(uintptr_t address, size_t size) noexcept
        : m_success(false), m_old_protect(0), m_address(address), m_size(size) {
#pragma comment(linker, "/EXPORT:??0memory_protect@detail@hook@base@@QAE@II@Z=" __FUNCDNAME__)
        if (!address || !size) return;
        g_mem_protect_mutex.lock();
        bool has_exec = false;
        if (!query_range_exec_protect(address, size, has_exec)) {
            g_mem_protect_mutex.unlock();
            return;
        }
        const DWORD new_protect = has_exec ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
        if (VirtualProtect(reinterpret_cast<LPVOID>(address), size, new_protect, &m_old_protect)) {
            m_success = true;
        } else {
            g_mem_protect_mutex.unlock();
        }
    }

    YDBASE_EXPORT ~memory_protect() noexcept {
#pragma comment(linker, "/EXPORT:??1memory_protect@detail@hook@base@@QAE@XZ=" __FUNCDNAME__)
        if (m_success) {
            bool was_exec = is_exec_protect(m_old_protect);
            if (!was_exec) {
                MEMORY_BASIC_INFORMATION mbi{};
                if (VirtualQuery(reinterpret_cast<LPCVOID>(m_address), &mbi, sizeof(mbi)) &&
                    is_exec_protect(mbi.Protect)) {
                    was_exec = true;
                }
            }
            DWORD dummy = 0;
            VirtualProtect(reinterpret_cast<LPVOID>(m_address), m_size, m_old_protect, &dummy);
            if (was_exec) {
                FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(m_address), m_size);
            }
            g_mem_protect_mutex.unlock();
        }
    }
};

} // namespace detail

uintptr_t __cdecl replace_pointer(uintptr_t address, uintptr_t new_value) {
#pragma comment(linker, "/EXPORT:?replace_pointer@hook@base@@YAIII@Z=" __FUNCDNAME__)
    detail::memory_protect guard(address, sizeof(uintptr_t));
    if (!guard.m_success) return 0;
    static_assert(sizeof(uintptr_t) == sizeof(LONG), "x86 32-bit pointer expected");
    return static_cast<uintptr_t>(
        InterlockedExchange(reinterpret_cast<volatile LONG*>(address), static_cast<LONG>(new_value)));
}

static uintptr_t find_iat_slot(HMODULE hModule, const char* dll_name, const char* api_name) noexcept {
    if (!hModule || !dll_name || !api_name) return 0;
    win::pe_reader pe(hModule);
    PIMAGE_NT_HEADERS nt = pe.get_nt_headers();
    uintptr_t imp_addr = 0;
    uint32_t imp_size = 0;
    if (!nt || !pe.get_directory_info(IMAGE_DIRECTORY_ENTRY_IMPORT, imp_addr, imp_size) ||
        imp_size < sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        return 0;
    }
    const uintptr_t base = pe.module();
    const uint32_t image_size = nt->OptionalHeader.SizeOfImage;
    const uintptr_t image_end = base + image_size;
    const uintptr_t imp_dir_end = imp_addr + imp_size;
    auto can_read = [](const void* p, size_t sz, uintptr_t end_lim) noexcept {
        const uintptr_t a = reinterpret_cast<uintptr_t>(p);
        return a + sz <= end_lim && win::is_readable_range(a, sz);
    };

    for (auto* imp = reinterpret_cast<PIMAGE_IMPORT_DESCRIPTOR>(imp_addr);
         can_read(imp, sizeof(IMAGE_IMPORT_DESCRIPTOR), imp_dir_end) && imp->Name != 0;
         ++imp) {
        if (imp->Name >= image_size || !imp->FirstThunk || imp->FirstThunk > image_size - sizeof(IMAGE_THUNK_DATA)) continue;
        if (!win::is_valid_cstr_in_image(base, image_size, imp->Name)) continue;
        const char* mod_name = reinterpret_cast<const char*>(base + imp->Name);
        if (_stricmp(mod_name, dll_name) != 0) continue;

        auto* iat_thunk = reinterpret_cast<PIMAGE_THUNK_DATA>(base + imp->FirstThunk);
        if (!imp->OriginalFirstThunk) {
            HMODULE targetMod = GetModuleHandleA(mod_name);
            uintptr_t targetAddr = targetMod ? reinterpret_cast<uintptr_t>(GetProcAddress(targetMod, api_name)) : 0;
            if (!targetAddr) continue;
            for (; can_read(iat_thunk, sizeof(IMAGE_THUNK_DATA), image_end) && iat_thunk->u1.Function != 0; ++iat_thunk) {
                if (static_cast<uintptr_t>(iat_thunk->u1.Function) == targetAddr) {
                    return reinterpret_cast<uintptr_t>(&iat_thunk->u1.Function);
                }
            }
            continue;
        }
        if (imp->OriginalFirstThunk > image_size - sizeof(IMAGE_THUNK_DATA)) continue;
        auto* orig_thunk = reinterpret_cast<PIMAGE_THUNK_DATA>(base + imp->OriginalFirstThunk);
        const bool by_ordinal = reinterpret_cast<uintptr_t>(api_name) <= 0xFFFFu;
        for (; can_read(orig_thunk, sizeof(IMAGE_THUNK_DATA), image_end) &&
               can_read(iat_thunk, sizeof(IMAGE_THUNK_DATA), image_end) &&
               orig_thunk->u1.AddressOfData != 0;
             ++orig_thunk, ++iat_thunk) {
            if (IMAGE_SNAP_BY_ORDINAL(orig_thunk->u1.Ordinal)) {
                if (by_ordinal && IMAGE_ORDINAL(orig_thunk->u1.Ordinal) == reinterpret_cast<uintptr_t>(api_name)) {
                    return reinterpret_cast<uintptr_t>(&iat_thunk->u1.Function);
                }
            } else if (!by_ordinal) {
                const uint32_t entry_rva = orig_thunk->u1.AddressOfData;
                const uint32_t name_off = static_cast<uint32_t>(offsetof(IMAGE_IMPORT_BY_NAME, Name));
                if (entry_rva >= image_size || image_size - entry_rva <= name_off) continue;
                const uint32_t name_rva = entry_rva + name_off;
                if (win::is_valid_cstr_in_image(base, image_size, name_rva) &&
                    std::strcmp(reinterpret_cast<const char*>(base + name_rva), api_name) == 0) {
                    return reinterpret_cast<uintptr_t>(&iat_thunk->u1.Function);
                }
            }
        }
    }
    return 0;
}

static uintptr_t peek_iat(HMODULE hModule, const char* dll_name, const char* api_name) noexcept {
    const uintptr_t slot = find_iat_slot(hModule, dll_name, api_name);
    if (!slot) return 0;
    return *reinterpret_cast<const uintptr_t*>(slot);
}

uintptr_t __cdecl iat(HMODULE hModule, const char* dll_name, const char* api_name, uintptr_t new_function) {
#pragma comment(linker, "/EXPORT:?iat@hook@base@@YAIPAUHINSTANCE__@@PBD1I@Z=" __FUNCDNAME__)
    const uintptr_t slot = find_iat_slot(hModule, dll_name, api_name);
    if (!slot) return 0;
    return replace_pointer(slot, new_function);
}

struct detour_alloc_node {
    void* real_ptr;
    void* target_ptr;
    uintptr_t orig_target;
};

static std::mutex g_detour_mutex;

static bool is_in_loader_lock_or_shutdown() noexcept {
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (hNtdll) {
        using RtlDllShutdownInProgressFn = BOOLEAN(NTAPI*)();
        auto pShutdown = reinterpret_cast<RtlDllShutdownInProgressFn>(
            GetProcAddress(hNtdll, "RtlDllShutdownInProgress"));
        if (pShutdown && pShutdown()) {
            return true;
        }
    }
    __try {
        uintptr_t peb = __readfsdword(0x30);
        if (peb > 0x10000u) {
            auto* loaderLock = *reinterpret_cast<RTL_CRITICAL_SECTION* const*>(peb + 0xA0u);
            if (loaderLock &&
                loaderLock->OwningThread == reinterpret_cast<HANDLE>(static_cast<uintptr_t>(GetCurrentThreadId())) &&
                loaderLock->RecursionCount > 0) {
                return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

class detour_thread_scope {
public:
    using NextThreadFn = LONG(NTAPI*)(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);

    detour_thread_scope() noexcept {
        HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
        if (hNtdll) {
            m_next = reinterpret_cast<NextThreadFn>(GetProcAddress(hNtdll, "NtGetNextThread"));
        }
        if (m_next) {
            m_entries = static_cast<Entry*>(VirtualAlloc(nullptr, sizeof(Entry) * kCapacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
    }

    ~detour_thread_scope() noexcept {
        for (DWORD i = 0; i < m_count; ++i) {
            CloseHandle(m_entries[i].handle);
        }
        if (m_entries) {
            VirtualFree(m_entries, 0, MEM_RELEASE);
        }
    }

    detour_thread_scope(const detour_thread_scope&) = delete;
    detour_thread_scope& operator=(const detour_thread_scope&) = delete;

    LONG ready() const noexcept {
        if (!m_next) return ERROR_NOT_SUPPORTED;
        if (!m_entries) return ERROR_NOT_ENOUGH_MEMORY;
        return NO_ERROR;
    }

    LONG enlist() noexcept {
        LONG st = ready();
        if (st != NO_ERROR) return st;
        const DWORD current = GetCurrentThreadId();
        constexpr ACCESS_MASK kAccess = THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION | SYNCHRONIZE;
        for (DWORD pass = 0; pass < kCapacity; ++pass) {
            DWORD added = 0;
            HANDLE cursor = nullptr;
            bool temporary = false;
            for (;;) {
                HANDLE next = nullptr;
                LONG status = m_next(GetCurrentProcess(), cursor, kAccess, 0, 0, &next);
                if (temporary) CloseHandle(cursor);
                temporary = false;
                cursor = next;
                if (static_cast<ULONG>(status) == 0x8000001AUL) break; // STATUS_NO_MORE_ENTRIES
                if (status < 0) {
                    if (next) CloseHandle(next);
                    return ERROR_ACCESS_DENIED;
                }
                if (!next) return ERROR_INVALID_HANDLE;
                DWORD id = GetThreadId(next);
                if (!id) {
                    LONG err = static_cast<LONG>(GetLastError());
                    CloseHandle(next);
                    return err ? err : ERROR_INVALID_HANDLE;
                }
                bool already = (id == current);
                for (DWORD i = 0; !already && i < m_count; ++i) {
                    already = (m_entries[i].id == id && WaitForSingleObject(m_entries[i].handle, 0) == WAIT_TIMEOUT);
                }
                if (already || WaitForSingleObject(next, 0) == WAIT_OBJECT_0) {
                    temporary = true;
                    continue;
                }
                if (m_count == kCapacity) {
                    CloseHandle(next);
                    return ERROR_TOO_MANY_TCBS;
                }
                m_entries[m_count++] = { next, id };
                LONG err = DetourUpdateThread(next);
                if (err != NO_ERROR) return err;
                ++added;
            }
            if (!added) return NO_ERROR;
        }
        return ERROR_BUSY;
    }

    LONG commit() noexcept {
        LONG err = enlist();
        if (err != NO_ERROR) {
            DetourTransactionAbort();
            return err;
        }
        return DetourTransactionCommit();
    }

private:
    struct Entry {
        HANDLE handle;
        DWORD id;
    };
    static constexpr DWORD kCapacity = 4096;
    NextThreadFn m_next = nullptr;
    Entry* m_entries = nullptr;
    DWORD m_count = 0;
};

template <typename Fn>
static bool run_detour_transaction(Fn&& apply_op) noexcept {
    const bool skip_other_threads = is_in_loader_lock_or_shutdown();
    detour_thread_scope threads;
    const LONG ready = skip_other_threads ? ERROR_NOT_SUPPORTED : threads.ready();
    if (!skip_other_threads && ready != NO_ERROR && ready != ERROR_NOT_SUPPORTED) return false;
    if (DetourTransactionBegin() != NO_ERROR) return false;
    if (DetourUpdateThread(GetCurrentThread()) != NO_ERROR || apply_op() != NO_ERROR) {
        DetourTransactionAbort();
        return false;
    }
    if (!skip_other_threads && ready == NO_ERROR) return threads.commit() == NO_ERROR;
    if (DetourTransactionCommit() != NO_ERROR) {
        DetourTransactionAbort();
        return false;
    }
    return true;
}

static bool detour_uninstall_single(void* hook_handle, uintptr_t* old_proc_ptr = nullptr) {
    if (!hook_handle) return false;
    auto* node = static_cast<detour_alloc_node*>(hook_handle);
    {
        std::lock_guard<std::mutex> lock(g_detour_mutex);
        const bool detach_caller_slot =
            (old_proc_ptr != nullptr && *old_proc_ptr == reinterpret_cast<uintptr_t>(node->real_ptr));
        bool ok = run_detour_transaction([&]() -> LONG {
            if (detach_caller_slot) {
                return DetourDetach(reinterpret_cast<PVOID*>(old_proc_ptr), node->target_ptr);
            }
            return DetourDetach(&node->real_ptr, node->target_ptr);
        });
        if (!ok) {
            return false;
        }
        if (old_proc_ptr && !detach_caller_slot) {
            *old_proc_ptr = reinterpret_cast<uintptr_t>(node->real_ptr);
        }
    }
    delete node;
    return true;
}

static bool detour_op_locked(LONG(WINAPI* op)(PVOID*, PVOID), uintptr_t* pointer_ptr, uintptr_t detour) noexcept {
    std::lock_guard<std::mutex> lock(g_detour_mutex);
    return *pointer_ptr && run_detour_transaction([&]() -> LONG {
        return op(reinterpret_cast<PVOID*>(pointer_ptr), reinterpret_cast<PVOID>(detour));
    });
}

bool __cdecl inline_install(uintptr_t* pointer_ptr, uintptr_t detour, void** phook) {
#pragma comment(linker, "/EXPORT:?inline_install@hook@base@@YA_NPAIIPAPAX@Z=" __FUNCDNAME__)
    if (!pointer_ptr || !*pointer_ptr || !detour) return false;
    if (!phook) return detour_op_locked(&DetourAttach, pointer_ptr, detour);

    auto* node = new (std::nothrow) detour_alloc_node{ nullptr, reinterpret_cast<void*>(detour), 0 };
    if (!node) return false;

    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(g_detour_mutex);
        if (*pointer_ptr) {
            node->orig_target = *pointer_ptr;
            ok = run_detour_transaction([&]() -> LONG {
                return DetourAttach(reinterpret_cast<PVOID*>(pointer_ptr), node->target_ptr);
            });
            if (ok) node->real_ptr = reinterpret_cast<void*>(*pointer_ptr);
        }
    }
    if (!ok) { delete node; return false; }
    *phook = node;
    return true;
}

bool __cdecl inline_uninstall(uintptr_t* pointer_ptr, uintptr_t detour, void** phook) {
#pragma comment(linker, "/EXPORT:?inline_uninstall@hook@base@@YA_NPAIIPAPAX@Z=" __FUNCDNAME__)
    if (phook) {
        if (!*phook || !detour_uninstall_single(*phook, pointer_ptr)) return false;
        *phook = nullptr;
        return true;
    }
    if (!pointer_ptr || !*pointer_ptr || !detour) return false;
    return detour_op_locked(&DetourDetach, pointer_ptr, detour);
}

} // namespace hook

// ============================================================================
// 7. Warcraft 3 Searcher & Engine Helpers: base::warcraft3
// ============================================================================

namespace warcraft3 {

uintptr_t __cdecl next_opcode(uintptr_t address, uint8_t opcode, size_t length) {
#pragma comment(linker, "/EXPORT:?next_opcode@warcraft3@base@@YAIIEI@Z=" __FUNCDNAME__)
    if (!address) return 0;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi)) ||
        mbi.State != MEM_COMMIT ||
        !win::is_readable_protect(mbi.Protect)) {
        return 0;
    }
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    if (regionEnd <= address) return 0;
    constexpr size_t kMaxScanBytes = 4096u;
    const uintptr_t scanLimit = (regionEnd - address > kMaxScanBytes) ? (address + kMaxScanBytes) : regionEnd;
    while (address < scanLimit) {
        hde32s hs = {};
        const uintptr_t remaining = regionEnd - address;
        unsigned int len = 0;
        if (remaining < 15u) {
            uint8_t local_buf[16] = {};
            std::memcpy(local_buf, reinterpret_cast<const void*>(address), static_cast<size_t>(remaining));
            len = hde32_disasm(local_buf, &hs);
        } else {
            len = hde32_disasm(reinterpret_cast<const void*>(address), &hs);
        }
        if ((hs.flags & F_ERROR) || len == 0 || len > scanLimit - address) return 0;
        if (len == length && hs.opcode == opcode) return address;
        address += len;
    }
    return 0;
}

uintptr_t __cdecl convert_function(uintptr_t address) {
#pragma comment(linker, "/EXPORT:?convert_function@warcraft3@base@@YAII@Z=" __FUNCDNAME__)
    if (!address) return 0;
    return address + *reinterpret_cast<int32_t*>(address + 1) + 5;
}

namespace detail {

uint32_t __cdecl string_hash(const char* str) {
#pragma comment(linker, "/EXPORT:?string_hash@detail@warcraft3@base@@YAIPBD@Z=" __FUNCDNAME__)
    return wc3_common::JenkinsHashWar3(str);
}

} // namespace detail

static uintptr_t search_int_in_range(uintptr_t beg, uintptr_t end, uint32_t val) noexcept {
    if (end < 4 || beg > end - 4) return 0;
    uintptr_t limit = end - 4;
    for (uintptr_t p = beg; p <= limit; ++p) {
        if (*reinterpret_cast<const uint32_t*>(p) == val) {
            return p;
        }
        if (p == limit) break;
    }
    return 0;
}

static uintptr_t search_str_no_zero(uintptr_t beg, uintptr_t end, const char* str, uintptr_t len) noexcept {
    if (!str || len == 0 || end < len || beg > end - len) return 0;
    uintptr_t limit = end - len;
    for (uintptr_t p = beg; p <= limit; ++p) {
        if (*reinterpret_cast<const uint8_t*>(p) == 0) {
            do {
                if (p == limit) return 0;
                ++p;
            } while (p < limit && *reinterpret_cast<const uint8_t*>(p) == 0);
            if (p <= limit && *reinterpret_cast<const uint8_t*>(p) != 0 &&
                std::memcmp(reinterpret_cast<const void*>(p), str, len) == 0) {
                return p;
            }
        }
        if (p == limit) break;
    }
    return 0;
}

static uintptr_t search_str_raw(uintptr_t beg, uintptr_t end, const char* str, uintptr_t len) noexcept {
    if (!str || len == 0 || end < len || beg > end - len) return 0;
    uintptr_t limit = end - len;
    for (uintptr_t p = beg; p <= limit; ++p) {
        if (std::memcmp(reinterpret_cast<const void*>(p), str, len) == 0) {
            return p;
        }
        if (p == limit) break;
    }
    return 0;
}

class basic_searcher {
public:
    win::pe_reader m_pe;
    uintptr_t m_rdata_beg = 0;
    uintptr_t m_rdata_end = 0;
    uintptr_t m_data_beg = 0;
    uintptr_t m_data_end = 0;
    uintptr_t m_text_beg = 0;
    uintptr_t m_text_end = 0;

    basic_searcher(HMODULE hMod) noexcept : m_pe(hMod) {
        const uint32_t img_sz = size();
        auto clamp_section_size = [&](PIMAGE_SECTION_HEADER s) noexcept -> uint32_t {
            uint32_t raw_sz = s->SizeOfRawData;
            uint32_t virt_sz = s->Misc.VirtualSize;
            uint32_t sz = (virt_sz != 0 && (raw_sz == 0 || virt_sz < raw_sz)) ? virt_sz : raw_sz;
            if (img_sz != 0) {
                if (s->VirtualAddress >= img_sz) return 0;
                if (sz > img_sz - s->VirtualAddress) sz = img_sz - s->VirtualAddress;
            }
            return sz;
        };
        auto init_sec = [&](const char* name, uintptr_t& beg, uintptr_t& end) noexcept {
            if (auto* sec = m_pe.get_section_by_name(name)) {
                beg = m_pe.module() + sec->VirtualAddress;
                end = beg + clamp_section_size(sec);
            }
        };
        init_sec(".rdata", m_rdata_beg, m_rdata_end);
        init_sec(".data",  m_data_beg,  m_data_end);
        init_sec(".text",  m_text_beg,  m_text_end);
    }

    YDBASE_EXPORT uintptr_t base() const noexcept {
#pragma comment(linker, "/EXPORT:?base@basic_searcher@warcraft3@0@QBEIXZ=" __FUNCDNAME__)
        return m_pe.module();
    }

    uint32_t size() const noexcept {
        const uintptr_t mod = m_pe.module();
        if (!mod) return 0;
        static std::atomic<uintptr_t> s_cached_mod{ 0 };
        static std::atomic<uint32_t> s_cached_image_size{ 0 };
        if (s_cached_mod.load(std::memory_order_acquire) == mod) {
            return s_cached_image_size.load(std::memory_order_relaxed);
        }
        auto* nt = m_pe.get_nt_headers();
        const uint32_t sz = nt ? nt->OptionalHeader.SizeOfImage : 0;
        if (sz != 0) {
            s_cached_image_size.store(sz, std::memory_order_relaxed);
            s_cached_mod.store(mod, std::memory_order_release);
        }
        return sz;
    }

    YDBASE_EXPORT uintptr_t search_int_in_rdata(uint32_t value) const noexcept {
#pragma comment(linker, "/EXPORT:?search_int_in_rdata@basic_searcher@warcraft3@base@@QBEII@Z=" __FUNCDNAME__)
        return search_int_in_range(m_rdata_beg, m_rdata_end, value);
    }

    YDBASE_EXPORT uintptr_t search_int_in_text(uint32_t value) const noexcept {
#pragma comment(linker, "/EXPORT:?search_int_in_text@basic_searcher@warcraft3@base@@QBEII@Z=" __FUNCDNAME__)
        return search_int_in_range(m_text_beg, m_text_end, value);
    }

    YDBASE_EXPORT uintptr_t search_int_in_text(uint32_t value, uintptr_t beg) const noexcept {
#pragma comment(linker, "/EXPORT:?search_int_in_text@basic_searcher@warcraft3@base@@QBEIII@Z=" __FUNCDNAME__)
        if (m_text_beg == 0 || m_text_end <= m_text_beg || beg < m_text_beg || beg >= m_text_end) return 0;
        return search_int_in_range(beg, m_text_end, value);
    }

    uintptr_t find_string_in_sections(const char* str, size_t length, uintptr_t& out_sec_beg) const noexcept {
        struct Probe { uintptr_t beg; uintptr_t end; bool no_zero; };
        const Probe probes[4] = {
            { m_rdata_beg, m_rdata_end, true }, { m_data_beg, m_data_end, true },
            { m_rdata_beg, m_rdata_end, false }, { m_data_beg, m_data_end, false },
        };
        for (const auto& pr : probes) {
            const uintptr_t p = pr.no_zero ? search_str_no_zero(pr.beg, pr.end, str, length)
                                           : search_str_raw(pr.beg, pr.end, str, length);
            if (p) { out_sec_beg = pr.beg; return p; }
        }
        return 0;
    }

    YDBASE_EXPORT uintptr_t search_string_ptr(const char* str, size_t length) const noexcept {
#pragma comment(linker, "/EXPORT:?search_string_ptr@basic_searcher@warcraft3@base@@QBEIPBDI@Z=" __FUNCDNAME__)
        uintptr_t sec_beg = 0;
        return find_string_in_sections(str, length, sec_beg);
    }

    uintptr_t search_string_ptr_part(const char* str, size_t length) const noexcept {
        uintptr_t sec_beg = 0;
        uintptr_t p = find_string_in_sections(str, length, sec_beg);
        if (!p) return 0;
        while (p > sec_beg && *reinterpret_cast<const uint8_t*>(p) != 0) --p;
        return (*reinterpret_cast<const uint8_t*>(p) == 0) ? (p + 1) : p;
    }

    YDBASE_EXPORT uintptr_t search_string(const char* str) const noexcept {
#pragma comment(linker, "/EXPORT:?search_string@basic_searcher@warcraft3@base@@QBEIPBD@Z=" __FUNCDNAME__)
        return str ? search_string(str, std::strlen(str) + 1) : 0;
    }

    uintptr_t search_string(const char* str, size_t length) const noexcept {
        if (!str) return 0;
        const uintptr_t ptr = search_string_ptr(str, length);
        return ptr ? search_int_in_text(ptr) : 0;
    }

    uintptr_t search_string_part(const char* str) const noexcept {
        if (!str) return 0;
        uintptr_t sec_beg = 0;
        uintptr_t p = find_string_in_sections(str, std::strlen(str) + 1, sec_beg);
        if (!p) return 0;
        while (p > sec_beg && *reinterpret_cast<const uint8_t*>(p) != ':') --p;
        return (*reinterpret_cast<const uint8_t*>(p) == ':' && p > sec_beg) ? search_int_in_text(p - 1) : 0;
    }
};

static uintptr_t follow_nth_call(uintptr_t addr, int skip_calls = 0) noexcept {
    for (int i = 0; i <= skip_calls; ++i) {
        addr = next_opcode(addr + (i > 0 ? 5u : 0u), 0xE8, 5);
        if (!addr) return 0;
    }
    return convert_function(addr);
}

class war3_searcher : public basic_searcher {
public:
    uint32_t m_version = 0;
    uintptr_t m_get_instance = 0;
    uintptr_t m_get_gameui = 0;

    war3_searcher() noexcept : basic_searcher(GetModuleHandleW(L"Game.dll")) {
        initialize();
    }

    war3_searcher(HMODULE hGame) noexcept : basic_searcher(hGame) {
        initialize();
    }

    YDBASE_EXPORT uint32_t get_version() const noexcept {
#pragma comment(linker, "/EXPORT:?get_version@war3_searcher@warcraft3@base@@QBEIXZ=" __FUNCDNAME__)
        return m_version;
    }

    YDBASE_EXPORT uintptr_t current_function(uintptr_t address) noexcept {
#pragma comment(linker, "/EXPORT:?current_function@war3_searcher@warcraft3@base@@QAEII@Z=" __FUNCDNAME__)
        if (!address || m_text_end < 4 || address < m_text_beg || address > m_text_end - 4) return 0;
        uint32_t marker = (m_version > 0x189C) ? 0xCCCCCCCCu : 0x90909090u;
        while (address >= m_text_beg && *reinterpret_cast<const uint32_t*>(address) != marker) {
            if (address == m_text_beg) return 0;
            --address;
        }
        return (address >= m_text_beg) ? (address + 4) : 0;
    }

    uintptr_t get_instance(uint32_t index) noexcept {
        return m_get_instance ? reinterpret_cast<uintptr_t(__fastcall*)(uint32_t)>(m_get_instance)(index) : 0;
    }

    YDBASE_EXPORT uintptr_t get_gameui(uint32_t unk0, uint32_t unk1) noexcept {
#pragma comment(linker, "/EXPORT:?get_gameui@war3_searcher@warcraft3@base@@QAEIII@Z=" __FUNCDNAME__)
        return m_get_gameui ? reinterpret_cast<uintptr_t(__fastcall*)(uint32_t, uint32_t)>(m_get_gameui)(unk0, unk1) : 0;
    }

private:
    uint32_t search_version() const noexcept {
        static const char kWar3Build[] = "Warcraft III (build ";
        uintptr_t p = search_string_ptr(kWar3Build, sizeof(kWar3Build) - 1);
        if (!p) return 0;
        uint32_t ver = 0;
        for (const char* s = reinterpret_cast<const char*>(p + (sizeof(kWar3Build) - 1));
             std::isdigit(static_cast<unsigned char>(*s));
             ++s) {
            ver = ver * 10 + static_cast<uint32_t>(*s - '0');
        }
        return (ver == 52240) ? 7000 : ver;
    }

    uintptr_t search_get_instance() const noexcept {
        uintptr_t eax = search_string("config");
        if (!eax) return 0;
        eax = follow_nth_call(eax + 4);
        eax = eax ? convert_function(follow_nth_call(eax)) : 0;
        return eax ? follow_nth_call(eax) : 0;
    }

    uintptr_t search_get_gameui() const noexcept {
        uintptr_t eax = search_string("EnableSelect");
        if (!eax) return 0;
        eax = *reinterpret_cast<const uintptr_t*>(eax + 5);
        return eax ? follow_nth_call(eax) : 0;
    }

    void initialize() noexcept {
        if (!m_pe.module()) return;
        m_version = search_version();
        m_get_instance = search_get_instance();
        m_get_gameui = search_get_gameui();
    }
};

war3_searcher& __cdecl get_war3_searcher() {
#pragma comment(linker, "/EXPORT:?get_war3_searcher@warcraft3@base@@YAAAVwar3_searcher@12@XZ=" __FUNCDNAME__)
    static war3_searcher s_searcher;
    return s_searcher;
}

struct objectid_64 {
    uint32_t a;
    uint32_t b;
};

uintptr_t __cdecl get_vfn_ptr(const char* class_name) {
#pragma comment(linker, "/EXPORT:?get_vfn_ptr@warcraft3@base@@YAIPBD@Z=" __FUNCDNAME__)
    if (!class_name || !*class_name) return 0;
    war3_searcher& s = get_war3_searcher();
    uintptr_t str_ptr = s.search_string_ptr(class_name, std::strlen(class_name));
    if (str_ptr < 8u) return 0;
    uintptr_t rtti_td = s.search_int_in_rdata(str_ptr - 8u);
    if (rtti_td < 0x0Cu) return 0;
    uintptr_t col = s.search_int_in_rdata(rtti_td - 0x0Cu);
    if (!col) return 0;
    return col + 4;
}

uint32_t __cdecl get_object_type(uintptr_t obj) {
#pragma comment(linker, "/EXPORT:?get_object_type@warcraft3@base@@YAII@Z=" __FUNCDNAME__)
    if (!obj) return 0;
    uintptr_t vtbl = *reinterpret_cast<uintptr_t*>(obj);
    uintptr_t fn = *reinterpret_cast<uintptr_t*>(vtbl + 0x1C);
    return reinterpret_cast<uint32_t(__thiscall*)(uintptr_t)>(fn)(obj);
}

static const char* get_class_name_seh(uintptr_t obj, uintptr_t game_base, uint32_t game_size) noexcept {
    if (obj <= 0x10000u || game_base == 0 || game_size < sizeof(uintptr_t)) return nullptr;
    const uintptr_t game_end = game_base + game_size;
    __try {
        const uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(obj);
        if (vtbl < game_base + sizeof(uintptr_t) || vtbl > game_end) return nullptr;
        const uintptr_t col = *reinterpret_cast<const uintptr_t*>(vtbl - sizeof(uintptr_t));
        if (col < game_base || col > game_end - 0x10u) return nullptr;
        const uintptr_t td = *reinterpret_cast<const uintptr_t*>(col + 0x0Cu);
        if (td < game_base || td > game_end - 9u) return nullptr;
        size_t maxRem = static_cast<size_t>(game_end - (td + 8u));
        if (maxRem > 256u) maxRem = 256u;
        const char* name = reinterpret_cast<const char*>(td + 8u);
        if (std::memchr(name, '\0', maxRem) == nullptr) return nullptr;
        return name;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

const char* __cdecl get_class_name(uintptr_t obj) {
#pragma comment(linker, "/EXPORT:?get_class_name@warcraft3@base@@YAPBDI@Z=" __FUNCDNAME__)
    if (!obj) return nullptr;
    war3_searcher& s = get_war3_searcher();
    return get_class_name_seh(obj, s.base(), s.size());
}

struct jass_vm_t;
jass_vm_t* __cdecl get_jass_vm();

uintptr_t __cdecl find_objectid_64(const objectid_64& id) {
#pragma comment(linker, "/EXPORT:?find_objectid_64@warcraft3@base@@YAIABUobjectid_64@12@@Z=" __FUNCDNAME__)
    static uintptr_t s_table = []() -> uintptr_t {
        war3_searcher& s = get_war3_searcher();
        uintptr_t eax = (s.get_version() > 0x189C)
            ? s.search_string_part("Engine\\Source\\Tempest/tempest_thread.h")
            : s.search_string("..\\Tempest/tempest_thread.h");
        if (!eax) return 0;
        eax = follow_nth_call(eax + 4, 1);
        if (!eax) return 0;
        eax = next_opcode(eax, 0x89, 6);
        return eax ? *reinterpret_cast<uintptr_t*>(eax + 2) : 0;
    }();
    if (!s_table) return 0;
    uintptr_t ecx = *reinterpret_cast<uintptr_t*>(s_table);
    if (!ecx) return 0;
    const bool high = static_cast<int32_t>(id.a) < 0;
    const uint32_t idx = high ? (id.a & 0x7FFFFFFFu) : id.a;
    if (idx >= *reinterpret_cast<uint32_t*>(ecx + (high ? 0x3Cu : 0x1Cu))) return 0;
    const uintptr_t arr = *reinterpret_cast<uintptr_t*>(ecx + (high ? 0x2Cu : 0x0Cu));
    if (!arr || *reinterpret_cast<uint32_t*>(arr + idx * 8u) != 0xFFFFFFFEu) return 0;
    const uintptr_t eax = *reinterpret_cast<uintptr_t*>(arr + idx * 8u + 4u);
    return (eax && *reinterpret_cast<uint32_t*>(eax + 0x18u) == id.b) ? eax : 0;
}

static uintptr_t get_jass_handle_table(uintptr_t& out_arr, uint32_t& out_count) noexcept {
    const uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
    if (!vm) return 0;
    const uintptr_t p = *reinterpret_cast<uintptr_t*>(vm + 0x28A4);
    if (!p) return 0;
    const uintptr_t htbl = *reinterpret_cast<uintptr_t*>(p);
    if (!htbl) return 0;
    out_count = *reinterpret_cast<uint32_t*>(htbl + 0x198);
    out_arr = *reinterpret_cast<uintptr_t*>(htbl + 0x19C);
    return out_arr ? htbl : 0;
}

uintptr_t __cdecl handle_to_object(uint32_t handle) {
#pragma comment(linker, "/EXPORT:?handle_to_object@warcraft3@base@@YAII@Z=" __FUNCDNAME__)
    if (handle < 0x100000) return 0;
    uintptr_t arr = 0;
    uint32_t count = 0;
    if (!get_jass_handle_table(arr, count)) return 0;
    const uint32_t idx = handle - 0x100000u;
    if (idx >= count) return 0;
    const uintptr_t esi = *reinterpret_cast<uintptr_t*>(arr + 12u * idx + 4u);
    if (!esi) return 0;
    const uintptr_t found = find_objectid_64(*reinterpret_cast<const objectid_64*>(esi + 0x0C));
    if (!found || *reinterpret_cast<uint32_t*>(found + 0x0C) != 0x2B61676Cu || *reinterpret_cast<uint32_t*>(found + 0x20) != 0) return 0;
    return esi;
}

static ydbase_perf::ObjectHandleCache g_object_handle_cache;

uint32_t __cdecl object_to_handle(uintptr_t obj) {
#pragma comment(linker, "/EXPORT:?object_to_handle@warcraft3@base@@YAII@Z=" __FUNCDNAME__)
    if (!obj) return 0;
    uintptr_t arr = 0;
    uint32_t count = 0;
    const uintptr_t esi = get_jass_handle_table(arr, count);
    return esi ? g_object_handle_cache.LookupOrScan(esi, arr, count, obj) : 0;
}

// ============================================================================
// 8. JASS VM, Thread & Hashtable Lookups
// ============================================================================

namespace hashtable {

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

struct native_func_table {
    uint8_t pad[0x1C];
    uintptr_t buckets;
    uint32_t unk20;
    uint32_t mask;
};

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
static_assert(offsetof(code_node, result_type) == 0x1C, "code_node::result_type must align with variable_node::type at +0x1C");

} // namespace hashtable

namespace jass {
bool ensure_jass_registration_hook();
} // namespace jass

struct game_reset_c_entry {
    ydbase_game_reset_fn cb;
    void* ctx;
};

static std::mutex g_game_reset_events_mutex;
static std::vector<std::function<void(uintptr_t)>> g_game_reset_events;
static std::vector<game_reset_c_entry> g_game_reset_c_events;

static void dispatch_game_reset_events(uintptr_t arg) {
    g_object_handle_cache.Reset();
    std::vector<std::function<void(uintptr_t)>> events;
    std::vector<game_reset_c_entry> c_events;
    {
        std::lock_guard<std::mutex> lock(g_game_reset_events_mutex);
        events = g_game_reset_events;
        c_events = g_game_reset_c_events;
    }
    for (auto& fn : events) {
        if (fn) fn(arg);
    }
    for (const auto& entry : c_events) {
        if (entry.cb) entry.cb(arg, entry.ctx);
    }
}

void __cdecl register_game_reset_event(std::function<void(uintptr_t)> func) {
#pragma comment(linker, "/EXPORT:?register_game_reset_event@warcraft3@base@@YAXV?$function@$$A6AXI@Z@std@@@Z=" __FUNCDNAME__)
    jass::ensure_jass_registration_hook();
    std::lock_guard<std::mutex> lock(g_game_reset_events_mutex);
    g_game_reset_events.push_back(std::move(func));
}

static bool register_game_reset_c_event(ydbase_game_reset_fn cb, void* ctx) {
    if (!cb) return false;
    jass::ensure_jass_registration_hook();
    std::lock_guard<std::mutex> lock(g_game_reset_events_mutex);
    for (const auto& entry : g_game_reset_c_events) {
        if (entry.cb == cb && entry.ctx == ctx) {
            return true;
        }
    }
    g_game_reset_c_events.push_back({ cb, ctx });
    return true;
}

static bool unregister_game_reset_c_event(ydbase_game_reset_fn cb, void* ctx) {
    if (!cb) return false;
    std::lock_guard<std::mutex> lock(g_game_reset_events_mutex);
    const size_t before = g_game_reset_c_events.size();
    g_game_reset_c_events.erase(
        std::remove_if(g_game_reset_c_events.begin(), g_game_reset_c_events.end(),
            [&](const game_reset_c_entry& e) { return e.cb == cb && e.ctx == ctx; }),
        g_game_reset_c_events.end());
    return g_game_reset_c_events.size() != before;
}

uintptr_t __cdecl get_jass_thread() {
#pragma comment(linker, "/EXPORT:?get_jass_thread@warcraft3@base@@YAIXZ=" __FUNCDNAME__)
    uintptr_t inst = get_war3_searcher().get_instance(5);
    if (!inst) return 0;
    uint32_t count = *reinterpret_cast<uint32_t*>(inst + 0x14);
    if (!count) return 0;
    uintptr_t arr = *reinterpret_cast<uintptr_t*>(inst + 0x0C);
    if (!arr) return 0;
    return *reinterpret_cast<uintptr_t*>(arr + count * 4 - 4);
}

static std::atomic<bool> g_game_session_active{ false };
static std::atomic<bool> g_pending_teardown_reset{ false };

static uintptr_t get_game_war3_ptr_raw() noexcept {
    const uintptr_t inst = get_war3_searcher().get_instance(0x0D);
    if (!inst) return 0;
    const uintptr_t p1 = *reinterpret_cast<const uintptr_t*>(inst + 0x10u);
    return p1 ? *reinterpret_cast<const uintptr_t*>(p1 + 0x18u) : 0;
}

static void install_vfn_hook_once(
    uintptr_t vfn_addr,
    uintptr_t fake_fn,
    std::atomic<uintptr_t>& real_slot,
    std::atomic<bool>& hooked_flag,
    bool pin_module) noexcept {
    if (!vfn_addr || !win::is_readable_range(vfn_addr, sizeof(uintptr_t))) return;
    if (pin_module) hook::pin_self_module();
    const uintptr_t cur_fn = *reinterpret_cast<const uintptr_t*>(vfn_addr);
    if (cur_fn && cur_fn != fake_fn) real_slot.store(cur_fn, std::memory_order_release);
    const uintptr_t prev_fn = hook::replace_pointer(vfn_addr, fake_fn);
    if (prev_fn && prev_fn != fake_fn) real_slot.store(prev_fn, std::memory_order_release);
    hooked_flag.store(true, std::memory_order_release);
}

static uintptr_t get_game_war3_ptr_safe() noexcept {
    uintptr_t inst = get_war3_searcher().get_instance(0x0D);
    if (inst <= 0x10000u || !win::is_readable_range(inst + 0x10u, sizeof(uintptr_t))) return 0;
    uintptr_t p1 = *reinterpret_cast<const uintptr_t*>(inst + 0x10u);
    if (p1 <= 0x10000u || !win::is_readable_range(p1 + 0x18u, sizeof(uintptr_t))) return 0;
    return *reinterpret_cast<const uintptr_t*>(p1 + 0x18u);
}

jass_vm_t* __cdecl get_jass_vm() {
#pragma comment(linker, "/EXPORT:?get_jass_vm@warcraft3@base@@YAPAUjass_vm_t@12@XZ=" __FUNCDNAME__)
    war3_searcher& s = get_war3_searcher();
    uintptr_t inst = s.get_instance(5);
    if (!inst) return nullptr;
    uintptr_t p90 = *reinterpret_cast<uintptr_t*>(inst + 0x90);
    if (!p90) return nullptr;
    uintptr_t vm = *reinterpret_cast<uintptr_t*>(p90 + 4);
    if (!vm) return nullptr;
    if (!g_game_session_active.load(std::memory_order_relaxed) &&
        !g_pending_teardown_reset.load(std::memory_order_acquire) &&
        get_game_war3_ptr_safe() != 0) {
        g_game_session_active.store(true, std::memory_order_release);
    }
    return reinterpret_cast<jass_vm_t*>(vm - ((s.get_version() > 0x17BA) ? 0 : 4));
}

uintptr_t __cdecl get_current_jass_pos() {
#pragma comment(linker, "/EXPORT:?get_current_jass_pos@warcraft3@base@@YAIXZ=" __FUNCDNAME__)
    uintptr_t thread = get_jass_thread();
    if (!thread) return 0;
    return *reinterpret_cast<uintptr_t*>(thread + 0x20) - 8;
}

hashtable::native_func_table* __cdecl get_native_function_hashtable() {
#pragma comment(linker, "/EXPORT:?get_native_function_hashtable@warcraft3@base@@YAPAUnative_func_table@hashtable@12@XZ=" __FUNCDNAME__)
    uintptr_t inst = get_war3_searcher().get_instance(5);
    if (!inst) return nullptr;
    return reinterpret_cast<hashtable::native_func_table*>(inst + 0x18);
}

template <typename NodeT>
static NodeT* find_ts_named_node(uintptr_t tbl, const char* name) noexcept {
    if (!tbl || !name) return nullptr;
    const uint32_t mask = *reinterpret_cast<const uint32_t*>(tbl + 0x24u);
    const uintptr_t buckets = *reinterpret_cast<const uintptr_t*>(tbl + 0x1Cu);
    if (mask == 0xFFFFFFFFu || !buckets) return nullptr;
    const uint32_t hash = detail::string_hash(name);
    const uintptr_t bucketAddr = buckets + 12u * static_cast<uintptr_t>(hash & mask);
    auto* node = *reinterpret_cast<NodeT**>(bucketAddr + 8u);
    uint32_t steps = 0u;
    while (wc3_common::IsValidTsHashNodePtr(node, bucketAddr) && steps++ < 4096u) {
        if (node->hash == hash && node->name && std::strcmp(node->name, name) == 0) return node;
        node = node->next;
    }
    return nullptr;
}

static hashtable::native_func_node* find_native_func_node(hashtable::native_func_table* tbl, const char* name) {
    return find_ts_named_node<hashtable::native_func_node>(reinterpret_cast<uintptr_t>(tbl), name);
}

// ============================================================================
// 9. Message Dispatch & Player Helpers
// ============================================================================

namespace message_dispatch {

static constexpr size_t kFastFilterCap = 16;
static std::mutex g_filters_mutex;
static std::vector<uintptr_t> g_filters;
static std::atomic<uint32_t> g_filter_seq{ 0 };
static std::atomic<uint32_t> g_filter_count{ 0 };
static std::atomic<uintptr_t> g_fast_filters[kFastFilterCap] = {};
static std::mutex g_wndproc_hook_mutex;
static std::atomic<uintptr_t> g_real_wndproc{ 0 };
static std::atomic<bool> g_wndproc_hooked{ false };

static void publish_fast_filters_locked() noexcept {
    g_filter_seq.fetch_add(1u, std::memory_order_acq_rel);
    const size_t n = g_filters.size();
    const size_t copy_n = (n <= kFastFilterCap) ? n : kFastFilterCap;
    for (size_t i = 0; i < copy_n; ++i) {
        g_fast_filters[i].store(g_filters[i], std::memory_order_relaxed);
    }
    g_filter_count.store(static_cast<uint32_t>(n), std::memory_order_relaxed);
    g_filter_seq.fetch_add(1u, std::memory_order_release);
}

static BOOL __fastcall fake_wndproc(uintptr_t this_ptr, uintptr_t edx_val, uintptr_t msg_arg) {
    if (!this_ptr) return FALSE;
    const uint32_t fast_count = g_filter_count.load(std::memory_order_acquire);
    if (fast_count != 0u) {
        uintptr_t local_filters[kFastFilterCap];
        uint32_t snapshot_count = 0;
        bool used_fast_snapshot = false;
        if (fast_count <= kFastFilterCap) {
            for (int attempt = 0; attempt < 4; ++attempt) {
                const uint32_t s1 = g_filter_seq.load(std::memory_order_acquire);
                if ((s1 & 1u) != 0u) continue;
                const uint32_t n = g_filter_count.load(std::memory_order_relaxed);
                if (n > kFastFilterCap) break;
                for (uint32_t i = 0; i < n; ++i) {
                    local_filters[i] = g_fast_filters[i].load(std::memory_order_relaxed);
                }
                std::atomic_thread_fence(std::memory_order_acquire);
                if (g_filter_seq.load(std::memory_order_relaxed) == s1) {
                    snapshot_count = n;
                    used_fast_snapshot = true;
                    break;
                }
            }
        }
        auto run_filters = [&](const uintptr_t* list, uint32_t n) -> bool {
            for (uint32_t i = 0; i < n; ++i) {
                if (list[i] && !reinterpret_cast<bool(__fastcall*)(uintptr_t, uintptr_t, uintptr_t)>(list[i])(this_ptr, 0, msg_arg)) {
                    return false;
                }
            }
            return true;
        };
        if (used_fast_snapshot) {
            if (!run_filters(local_filters, snapshot_count)) return FALSE;
        } else {
            std::vector<uintptr_t> filters;
            {
                std::lock_guard<std::mutex> lock(g_filters_mutex);
                filters = g_filters;
            }
            if (!run_filters(filters.data(), static_cast<uint32_t>(filters.size()))) return FALSE;
        }
    }
    uintptr_t saved_fn = g_real_wndproc.load(std::memory_order_acquire);
    if (!saved_fn) return FALSE;
    return reinterpret_cast<BOOL(__fastcall*)(uintptr_t, uintptr_t, uintptr_t)>(saved_fn)(this_ptr, edx_val, msg_arg);
}

static void ensure_hook() {
    if (g_wndproc_hooked.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_wndproc_hook_mutex);
    if (g_wndproc_hooked.load(std::memory_order_relaxed)) return;
    war3_searcher& s = get_war3_searcher();
    uintptr_t vfn_addr = 0;
    uint32_t ver = s.get_version();
    if (ver == 0x17BA) {
        vfn_addr = s.base() + 0x70CD34;
    } else if (ver < 0x1B58) {
        uintptr_t p = s.search_string_ptr("QuickSave", 10);
        if (p) vfn_addr = p + 0x44;
    } else {
        uintptr_t vtbl = get_vfn_ptr(".?AVCGameUI@@");
        if (vtbl) {
            vfn_addr = vtbl + 0x0C;
        } else {
            uintptr_t p = s.search_string_ptr_part("war3\\source\\ui\\CMultiboard.h", 29);
            if (p) vfn_addr = p + 0x80;
        }
    }
    install_vfn_hook_once(vfn_addr, reinterpret_cast<uintptr_t>(&fake_wndproc), g_real_wndproc, g_wndproc_hooked, true);
}

void __cdecl add_filter(uintptr_t filter) {
#pragma comment(linker, "/EXPORT:?add_filter@message_dispatch@warcraft3@base@@YAXI@Z=" __FUNCDNAME__)
    if (!filter) return;
    ensure_hook();
    std::lock_guard<std::mutex> lock(g_filters_mutex);
    g_filters.push_back(filter);
    publish_fast_filters_locked();
}

void __cdecl remove_filter(uintptr_t filter) {
#pragma comment(linker, "/EXPORT:?remove_filter@message_dispatch@warcraft3@base@@YAXI@Z=" __FUNCDNAME__)
    if (!filter) return;
    ensure_hook();
    std::lock_guard<std::mutex> lock(g_filters_mutex);
    for (auto it = g_filters.begin(); it != g_filters.end(); ++it) {
        if (*it == filter) {
            g_filters.erase(it);
            publish_fast_filters_locked();
            break;
        }
    }
}

} // namespace message_dispatch

namespace player {

struct selection_t {};

static selection_t* read_selection_ptr_seh(uintptr_t plr) noexcept {
    if (plr <= 0x10000u || plr > UINTPTR_MAX - 0x38u) return nullptr;
    __try {
        return *reinterpret_cast<selection_t* const*>(plr + 0x34u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static uintptr_t get_player_manager() {
    return get_game_war3_ptr_raw();
}

uint32_t __cdecl local_pid() {
#pragma comment(linker, "/EXPORT:?local_pid@player@warcraft3@base@@YAIXZ=" __FUNCDNAME__)
    uintptr_t mgr = get_player_manager();
    if (!mgr) return 0;
    return *reinterpret_cast<uint16_t*>(mgr + 0x28);
}

uintptr_t __cdecl local() {
#pragma comment(linker, "/EXPORT:?local@player@warcraft3@base@@YAIXZ=" __FUNCDNAME__)
    uintptr_t mgr = get_player_manager();
    if (!mgr) return 0;
    uint16_t pid = *reinterpret_cast<uint16_t*>(mgr + 0x28);
    if (pid >= 0x10) return 0;
    return *reinterpret_cast<uintptr_t*>(mgr + 0x58 + pid * 4);
}

selection_t* __cdecl selection(uint32_t player_or_pid) {
#pragma comment(linker, "/EXPORT:?selection@player@warcraft3@base@@YAPAUselection_t@123@I@Z=" __FUNCDNAME__)
    uintptr_t plr = static_cast<uintptr_t>(player_or_pid);
    if (plr < 0x10u) {
        uintptr_t mgr = get_player_manager();
        if (!mgr) return nullptr;
        plr = *reinterpret_cast<uintptr_t*>(mgr + 0x58 + plr * 4);
    }
    return read_selection_ptr_seh(plr);
}

} // namespace player

// ============================================================================
// 10. JASS Types, Strings, Globals, Functions, Hooks & Trampoline
// ============================================================================

namespace jass {

enum variable_type : int {
    TYPE_NONE = 0,
    TYPE_BOOLEAN = 'B',
    TYPE_CODE = 'C',
    TYPE_HANDLE = 'H',
    TYPE_INTEGER = 'I',
    TYPE_REAL = 'R',
    TYPE_STRING = 'S',
    TYPE_NOTHING = 'V',
};

enum jass_args_type : int {};
enum OPCODE_VARIABLE_TYPE : int {};

float __cdecl from_real(uint32_t val) {
#pragma comment(linker, "/EXPORT:?from_real@jass@warcraft3@base@@YAMI@Z=" __FUNCDNAME__)
    float f = 0.0f;
    std::memcpy(&f, &val, sizeof(float));
    return f;
}

uint32_t __cdecl to_real(float val) {
#pragma comment(linker, "/EXPORT:?to_real@jass@warcraft3@base@@YAIM@Z=" __FUNCDNAME__)
    uint32_t u = 0;
    std::memcpy(&u, &val, sizeof(uint32_t));
    return u;
}

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) const char* __cdecl from_string(uint32_t /*str*/) {
#pragma comment(linker, "/EXPORT:?from_string@jass@warcraft3@base@@YAPBDI@Z=" __FUNCDNAME__)
    __asm {
        _emit 0x8b
        _emit 0x44
        _emit 0x24
        _emit 0x04
        _emit 0x85
        _emit 0xc0
        _emit 0x74
        _emit 0x0b
        _emit 0x8b
        _emit 0x40
        _emit 0x08
        _emit 0x85
        _emit 0xc0
        _emit 0x74
        _emit 0x04
        _emit 0x8b
        _emit 0x40
        _emit 0x1c
        _emit 0xc3
        _emit 0x33
        _emit 0xc0
        _emit 0xc3
    }
}

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) const char* __cdecl from_stringid(uint32_t /*strid*/) {
#pragma comment(linker, "/EXPORT:?from_stringid@jass@warcraft3@base@@YAPBDI@Z=" __FUNCDNAME__)
    __asm {
        call get_jass_vm
        _emit 0x8b
        _emit 0x80
        _emit 0x58
        _emit 0x28
        _emit 0x00
        _emit 0x00
        _emit 0x8b
        _emit 0x40
        _emit 0x08
        _emit 0x8b
        _emit 0x48
        _emit 0x08
        _emit 0x8b
        _emit 0x44
        _emit 0x24
        _emit 0x04
        _emit 0x8b
        _emit 0x04
        _emit 0x81
        _emit 0x8b
        _emit 0x40
        _emit 0x14
        _emit 0xc3
    }
}

const char* __cdecl from_trigstring(const char* str) {
#pragma comment(linker, "/EXPORT:?from_trigstring@jass@warcraft3@base@@YAPBDPBD@Z=" __FUNCDNAME__)
    if (!str || std::strncmp(str, "TRIGSTR_", 8) != 0) return str;
    const char* p = str + 8;
    if (!std::isdigit(static_cast<unsigned char>(*p))) return str;
    uint32_t idx = 0;
    for (; *p != '\0'; ++p) {
        if (!std::isdigit(static_cast<unsigned char>(*p))) break;
        idx = idx * 10 + static_cast<uint32_t>(*p - '0');
    }
    uintptr_t p2 = get_game_war3_ptr_raw();
    if (!p2) return str;
    uintptr_t tbl = *reinterpret_cast<uintptr_t*>(p2 + 0x3EC);
    if (!tbl) return str;
    uint32_t count = *reinterpret_cast<uint32_t*>(tbl + 4);
    uintptr_t arr = *reinterpret_cast<uintptr_t*>(tbl + 8);
    if (!arr || count == 0) return str;
    // O(1) direct index probe (war3map.wts entries are typically dense/sorted by ID)
    if (idx < count) {
        const uintptr_t entry = arr + static_cast<size_t>(idx) * 0x144u;
        if (*reinterpret_cast<const uint32_t*>(entry) == idx) {
            const char* resolved = *reinterpret_cast<const char* const*>(entry + 0x10u);
            return resolved ? resolved : str;
        }
    }
    // O(log N) binary search if endpoints appear ordered
    const uint32_t first_id = *reinterpret_cast<const uint32_t*>(arr);
    const uint32_t last_id = *reinterpret_cast<const uint32_t*>(arr + static_cast<size_t>(count - 1u) * 0x144u);
    if (first_id <= last_id && idx >= first_id && idx <= last_id) {
        uint32_t lo = 0u, hi = count;
        while (lo < hi) {
            const uint32_t mid = lo + ((hi - lo) >> 1u);
            const uintptr_t entry = arr + static_cast<size_t>(mid) * 0x144u;
            const uint32_t cur_id = *reinterpret_cast<const uint32_t*>(entry);
            if (cur_id == idx) {
                const char* resolved = *reinterpret_cast<const char* const*>(entry + 0x10u);
                return resolved ? resolved : str;
            }
            if (cur_id < idx) lo = mid + 1u;
            else hi = mid;
        }
    }
    // Exact linear fallback for unsorted/sparse WTS tables
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t entry = arr + static_cast<size_t>(i) * 0x144u;
        if (*reinterpret_cast<const uint32_t*>(entry) == idx) {
            const char* resolved = *reinterpret_cast<const char* const*>(entry + 0x10u);
            return resolved ? resolved : str;
        }
    }
    return str;
}

uintptr_t __cdecl create_string(const char* str) {
#pragma comment(linker, "/EXPORT:?create_string@jass@warcraft3@base@@YAIPBD@Z=" __FUNCDNAME__)
    static uintptr_t s_fn = []() -> uintptr_t {
        const uintptr_t p = get_war3_searcher().search_string("I2S");
        return p ? follow_nth_call(*reinterpret_cast<uintptr_t*>(p + 5), 1) : 0;
    }();
    return s_fn ? reinterpret_cast<uintptr_t(__fastcall*)(const char*)>(s_fn)(str) : 0;
}

static void handle_ref_op(uint32_t h, uint32_t op) {
    const uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
    if (!vm) return;
    const uintptr_t fn = *reinterpret_cast<uintptr_t*>(vm + 0x28A0);
    if (fn) reinterpret_cast<void(__fastcall*)(uint32_t, uint32_t, uintptr_t)>(fn)(h, op, *reinterpret_cast<uintptr_t*>(vm + 0x28A4));
}

void __cdecl handle_ref(uint32_t h) {
#pragma comment(linker, "/EXPORT:?handle_ref@jass@warcraft3@base@@YAXI@Z=" __FUNCDNAME__)
    handle_ref_op(h, 0);
}

void __cdecl handle_unref(uint32_t h) {
#pragma comment(linker, "/EXPORT:?handle_unref@jass@warcraft3@base@@YAXI@Z=" __FUNCDNAME__)
    handle_ref_op(h, 1);
}

class string_fake {
public:
    uint32_t m_pad0[2];
    void* m_self;
    uint32_t m_pad1[4];
    const char* m_str;

    YDBASE_EXPORT string_fake() noexcept {
#pragma comment(linker, "/EXPORT:??0string_fake@jass@warcraft3@base@@QAE@XZ=" __FUNCDNAME__)
        m_self = this;
        m_str = nullptr;
    }

    string_fake(const char* s) noexcept {
        m_self = this;
        m_str = s;
    }

    YDBASE_EXPORT string_fake(const string_fake& rhs) noexcept {
#pragma comment(linker, "/EXPORT:??0string_fake@jass@warcraft3@base@@QAE@ABV0123@@Z=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??0string_fake@jass@warcraft3@base@@QAE@$$QAV0123@@Z=" __FUNCDNAME__)
        m_self = this;
        m_str = rhs.m_str;
    }

    YDBASE_EXPORT ~string_fake() noexcept {
#pragma comment(linker, "/EXPORT:??1string_fake@jass@warcraft3@base@@QAE@XZ=" __FUNCDNAME__)
        m_str = nullptr;
    }

    YDBASE_EXPORT string_fake& operator=(const string_fake& rhs) noexcept {
#pragma comment(linker, "/EXPORT:??4string_fake@jass@warcraft3@base@@QAEAAV0123@ABV0123@@Z=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??4string_fake@jass@warcraft3@base@@QAEAAV0123@$$QAV0123@@Z=" __FUNCDNAME__)
        if (this != &rhs) {
            m_str = rhs.m_str;
        }
        return *this;
    }

    YDBASE_EXPORT string_fake& operator=(const char* s) noexcept {
#pragma comment(linker, "/EXPORT:??4string_fake@jass@warcraft3@base@@QAEAAV0123@PBD@Z=" __FUNCDNAME__)
        m_str = s;
        return *this;
    }

    operator uint32_t() const noexcept {
        return reinterpret_cast<uint32_t>(this);
    }
};

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) void __cdecl exported_string_fake_ctor_cstr() {
#pragma comment(linker, "/EXPORT:??0string_fake@jass@warcraft3@base@@QAE@PBD@Z=" __FUNCDNAME__)
    __asm {
        _emit 0x8b
        _emit 0x44
        _emit 0x24
        _emit 0x04
        _emit 0x89
        _emit 0x41
        _emit 0x1c
        _emit 0x8b
        _emit 0xc1
        _emit 0x89
        _emit 0x49
        _emit 0x08
        _emit 0xc2
        _emit 0x04
        _emit 0x00
    }
}

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) void __cdecl exported_string_fake_op_u32_and_get_return() {
#pragma comment(linker, "/EXPORT:??Bstring_fake@jass@warcraft3@base@@QBEIXZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?get_return@func_value@jass@warcraft3@base@@QBEABW4variable_type@234@XZ=" __FUNCDNAME__)
    __asm {
        _emit 0x8b
        _emit 0xc1
        _emit 0xc3
    }
}

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) void __cdecl exported_func_value_get_param() {
#pragma comment(linker, "/EXPORT:?get_param@func_value@jass@warcraft3@base@@QBEABV?$vector@W4variable_type@jass@warcraft3@base@@V?$allocator@W4variable_type@jass@warcraft3@base@@@std@@@std@@XZ=" __FUNCDNAME__)
    __asm {
        _emit 0x8d
        _emit 0x41
        _emit 0x04
        _emit 0xc3
    }
}

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) void __cdecl exported_func_value_get_address() {
#pragma comment(linker, "/EXPORT:?get_address@func_value@jass@warcraft3@base@@QBEIXZ=" __FUNCDNAME__)
    __asm {
        _emit 0x8b
        _emit 0x41
        _emit 0x10
        _emit 0xc3
    }
}

string_fake __cdecl to_string(const char* str) {
#pragma comment(linker, "/EXPORT:?to_string@jass@warcraft3@base@@YA?AVstring_fake@123@PBD@Z=" __FUNCDNAME__)
    return string_fake(str);
}

class call_param {
public:
    std::vector<uintptr_t> m_param_buffer;
    std::vector<uintptr_t> m_real_buffer;
    std::vector<string_fake> m_str_buffer;
    size_t m_size;

    YDBASE_EXPORT call_param() : m_param_buffer(), m_real_buffer(), m_str_buffer(), m_size(0) {
#pragma comment(linker, "/EXPORT:??0call_param@jass@warcraft3@base@@QAE@XZ=" __FUNCDNAME__)
    }

    void rebind_pointers(const uintptr_t* oldReal, size_t oldRealCount,
                         const string_fake* oldStr, size_t oldStrCount) noexcept {
        auto try_rebind = [](uintptr_t& slot, const auto* oldBase, size_t oldCount, auto& vec) noexcept -> bool {
            if (oldCount == 0) return false;
            using T = std::remove_const_t<std::remove_pointer_t<decltype(oldBase)>>;
            const uintptr_t beg = reinterpret_cast<uintptr_t>(oldBase);
            const uintptr_t end = reinterpret_cast<uintptr_t>(oldBase + oldCount);
            if (slot < beg || slot >= end || ((slot - beg) % sizeof(T)) != 0) return false;
            const size_t idx = (slot - beg) / sizeof(T);
            if (idx < vec.size()) slot = reinterpret_cast<uintptr_t>(&vec[idx]);
            return true;
        };
        for (uintptr_t& p : m_param_buffer) {
            if (!try_rebind(p, oldReal, oldRealCount, m_real_buffer)) {
                try_rebind(p, oldStr, oldStrCount, m_str_buffer);
            }
        }
    }

    YDBASE_EXPORT call_param(const call_param& rhs)
        : m_param_buffer(rhs.m_param_buffer)
        , m_real_buffer(rhs.m_real_buffer)
        , m_str_buffer(rhs.m_str_buffer)
        , m_size(rhs.m_size) {
#pragma comment(linker, "/EXPORT:??0call_param@jass@warcraft3@base@@QAE@ABV0123@@Z=" __FUNCDNAME__)
        rebind_pointers(rhs.m_real_buffer.data(), rhs.m_real_buffer.size(),
                        rhs.m_str_buffer.data(), rhs.m_str_buffer.size());
    }

    call_param& operator=(const call_param& rhs) {
        if (this != &rhs) {
            m_param_buffer = rhs.m_param_buffer;
            m_real_buffer = rhs.m_real_buffer;
            m_str_buffer = rhs.m_str_buffer;
            m_size = rhs.m_size;
            rebind_pointers(rhs.m_real_buffer.data(), rhs.m_real_buffer.size(),
                            rhs.m_str_buffer.data(), rhs.m_str_buffer.size());
        }
        return *this;
    }

    YDBASE_EXPORT ~call_param() noexcept {
#pragma comment(linker, "/EXPORT:??1call_param@jass@warcraft3@base@@QAE@XZ=" __FUNCDNAME__)
    }

    YDBASE_EXPORT const uintptr_t* data() const noexcept {
#pragma comment(linker, "/EXPORT:?data@call_param@jass@warcraft3@base@@QBEPBIXZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?ptr@code_func@jass@warcraft3@base@@QBEPAUcode_node@hashtable@34@XZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?ptr@global_variable@jass@warcraft3@base@@QBEPAUvariable_node@hashtable@34@XZ=" __FUNCDNAME__)
        return m_param_buffer.data();
    }

    YDBASE_EXPORT void resize(size_t n) {
#pragma comment(linker, "/EXPORT:?resize@call_param@jass@warcraft3@base@@QAEXI@Z=" __FUNCDNAME__)
        if (n > m_param_buffer.size()) {
            const uintptr_t* oldReal = m_real_buffer.data();
            const size_t oldRealCount = m_real_buffer.size();
            const string_fake* oldStr = m_str_buffer.data();
            const size_t oldStrCount = m_str_buffer.size();
            m_param_buffer.resize(n);
            m_real_buffer.resize(n);
            m_str_buffer.resize(n);
            rebind_pointers(oldReal, oldRealCount, oldStr, oldStrCount);
        }
        m_size = n;
    }

    YDBASE_EXPORT void push_int(size_t i, int val) noexcept {
#pragma comment(linker, "/EXPORT:??$push@H@call_param@jass@warcraft3@base@@QAEXIH@Z=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??$push@I@call_param@jass@warcraft3@base@@QAEXII@Z=" __FUNCDNAME__)
        if (i >= m_param_buffer.size()) return;
        m_param_buffer.data()[i] = static_cast<uintptr_t>(val);
    }

    YDBASE_EXPORT void push_str(size_t i, const char* val) noexcept {
#pragma comment(linker, "/EXPORT:??$push@PBD@call_param@jass@warcraft3@base@@QAEXIPBD@Z=" __FUNCDNAME__)
        if (i >= m_param_buffer.size() || i >= m_str_buffer.size()) return;
        m_str_buffer.data()[i] = val;
        m_param_buffer.data()[i] = reinterpret_cast<uintptr_t>(&m_str_buffer.data()[i]);
    }

    YDBASE_EXPORT void push_real(size_t i, uint32_t val) noexcept {
#pragma comment(linker, "/EXPORT:?push_real@call_param@jass@warcraft3@base@@QAEXII@Z=" __FUNCDNAME__)
        if (i >= m_param_buffer.size() || i >= m_real_buffer.size()) return;
        m_real_buffer.data()[i] = val;
        m_param_buffer.data()[i] = reinterpret_cast<uintptr_t>(&m_real_buffer.data()[i]);
    }
};

uintptr_t __cdecl call(uintptr_t func_address, const uintptr_t* param_list, size_t param_count) {
#pragma comment(linker, "/EXPORT:?call@jass@warcraft3@base@@YAIIPBII@Z=" __FUNCDNAME__)
    if (!func_address || (param_count > 0 && !param_list)) return 0;
    // Fast direct cdecl dispatch for 0..6 args (avoids microcoded rep movsd startup penalty on hot natives)
    switch (param_count) {
    case 0: return reinterpret_cast<uintptr_t(__cdecl*)()>(func_address)();
    case 1: return reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t)>(func_address)(param_list[0]);
    case 2: return reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, uintptr_t)>(func_address)(param_list[0], param_list[1]);
    case 3: return reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, uintptr_t, uintptr_t)>(func_address)(param_list[0], param_list[1], param_list[2]);
    case 4: return reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t)>(func_address)(param_list[0], param_list[1], param_list[2], param_list[3]);
    case 5: return reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t)>(func_address)(param_list[0], param_list[1], param_list[2], param_list[3], param_list[4]);
    case 6: return reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t)>(func_address)(param_list[0], param_list[1], param_list[2], param_list[3], param_list[4], param_list[5]);
    default: break;
    }
    size_t bytes = param_count * sizeof(uintptr_t);
    uintptr_t result = 0;
    __asm {
        mov ecx, bytes
        sub esp, ecx
        mov edi, esp
        mov esi, param_list
        mov ecx, param_count
        rep movsd
        call func_address
        mov result, eax
        add esp, bytes
    }
    return result;
}

class func_value {
public:
    variable_type m_return;
    std::vector<variable_type> m_param;
    uintptr_t m_address;
    bool m_has_sleep;

    YDBASE_EXPORT func_value() noexcept : m_return(TYPE_NONE), m_param(), m_address(0), m_has_sleep(false) {
#pragma comment(linker, "/EXPORT:??0func_value@jass@warcraft3@base@@QAE@XZ=" __FUNCDNAME__)
    }

    YDBASE_EXPORT func_value(const char* def, uintptr_t address) : m_return(TYPE_NONE), m_param(), m_address(address), m_has_sleep(false) {
#pragma comment(linker, "/EXPORT:??0func_value@jass@warcraft3@base@@QAE@PBDI@Z=" __FUNCDNAME__)
        if (def && def[0] == '(') {
            bool is_ret = false;
            for (const char* p = def + 1; *p != '\0'; ++p) {
                if (*p == ')') {
                    is_ret = true;
                } else if (std::isupper(static_cast<unsigned char>(*p))) {
                    if (is_ret) {
                        m_return = static_cast<variable_type>(*p);
                        break;
                    }
                    m_param.push_back(static_cast<variable_type>(*p));
                }
            }
        }
    }

    YDBASE_EXPORT func_value(const func_value& rhs, uintptr_t address)
        : m_return(rhs.m_return), m_param(rhs.m_param), m_address(address), m_has_sleep(false) {
#pragma comment(linker, "/EXPORT:??0func_value@jass@warcraft3@base@@QAE@ABV0123@I@Z=" __FUNCDNAME__)
    }

    YDBASE_EXPORT func_value(const func_value& rhs)
        : m_return(rhs.m_return), m_param(rhs.m_param), m_address(rhs.m_address), m_has_sleep(rhs.m_has_sleep) {
#pragma comment(linker, "/EXPORT:??0func_value@jass@warcraft3@base@@QAE@ABV0123@@Z=" __FUNCDNAME__)
    }

    YDBASE_EXPORT func_value(func_value&& rhs) noexcept
        : m_return(rhs.m_return), m_param(std::move(rhs.m_param)), m_address(rhs.m_address), m_has_sleep(rhs.m_has_sleep) {
#pragma comment(linker, "/EXPORT:??0func_value@jass@warcraft3@base@@QAE@$$QAV0123@@Z=" __FUNCDNAME__)
    }

    YDBASE_EXPORT ~func_value() noexcept {
#pragma comment(linker, "/EXPORT:??1func_value@jass@warcraft3@base@@QAE@XZ=" __FUNCDNAME__)
    }

    YDBASE_EXPORT func_value& operator=(const func_value& rhs) {
#pragma comment(linker, "/EXPORT:??4func_value@jass@warcraft3@base@@QAEAAV0123@ABV0123@@Z=" __FUNCDNAME__)
        if (this != &rhs) {
            m_return = rhs.m_return;
            m_param = rhs.m_param;
            m_address = rhs.m_address;
            m_has_sleep = rhs.m_has_sleep;
        }
        return *this;
    }

    YDBASE_EXPORT func_value& operator=(func_value&& rhs) noexcept {
#pragma comment(linker, "/EXPORT:??4func_value@jass@warcraft3@base@@QAEAAV0123@$$QAV0123@@Z=" __FUNCDNAME__)
        if (this != &rhs) {
            m_return = rhs.m_return;
            m_param = std::move(rhs.m_param);
            m_address = rhs.m_address;
            m_has_sleep = rhs.m_has_sleep;
        }
        return *this;
    }

    YDBASE_EXPORT bool is_valid() const noexcept {
#pragma comment(linker, "/EXPORT:?is_valid@func_value@jass@warcraft3@base@@QBE_NXZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?is_vaild@code_func@jass@warcraft3@base@@QBE_NXZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?is_vaild@global_variable@jass@warcraft3@base@@QBE_NXZ=" __FUNCDNAME__)
        return m_return != TYPE_NONE;
    }

    YDBASE_EXPORT bool has_sleep() const noexcept {
#pragma comment(linker, "/EXPORT:?has_sleep@func_value@jass@warcraft3@base@@QBE_NXZ=" __FUNCDNAME__)
        return m_has_sleep;
    }

    YDBASE_EXPORT void set_sleep(bool v) noexcept {
#pragma comment(linker, "/EXPORT:?set_sleep@func_value@jass@warcraft3@base@@QAEX_N@Z=" __FUNCDNAME__)
        m_has_sleep = v;
    }

    YDBASE_EXPORT uintptr_t call_with_param(const call_param& param) const {
#pragma comment(linker, "/EXPORT:?call@func_value@jass@warcraft3@base@@QBEIABVcall_param@234@@Z=" __FUNCDNAME__)
        if (param.m_param_buffer.size() < m_param.size()) return 0;
        return jass::call(m_address, param.data(), m_param.size());
    }

    YDBASE_EXPORT uintptr_t call_with_ptr(const uintptr_t* param) const {
#pragma comment(linker, "/EXPORT:?call@func_value@jass@warcraft3@base@@QBEIPBI@Z=" __FUNCDNAME__)
        return jass::call(m_address, param, m_param.size());
    }
};

class code_func {
public:
    hashtable::code_node* m_ptr;

    YDBASE_EXPORT code_func(const char* name) noexcept : m_ptr(nullptr) {
#pragma comment(linker, "/EXPORT:??0code_func@jass@warcraft3@base@@QAE@PBD@Z=" __FUNCDNAME__)
        const uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
        if (vm && name) m_ptr = find_ts_named_node<hashtable::code_node>(*reinterpret_cast<uintptr_t*>(vm + 0x2884), name);
    }

    YDBASE_EXPORT const char* name() const noexcept {
#pragma comment(linker, "/EXPORT:?name@code_func@jass@warcraft3@base@@QBEPBDXZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?name@global_variable@jass@warcraft3@base@@QBEPBDXZ=" __FUNCDNAME__)
        return m_ptr ? m_ptr->name : nullptr;
    }

    YDBASE_EXPORT jass_args_type result_type() const noexcept {
#pragma comment(linker, "/EXPORT:?result_type@code_func@jass@warcraft3@base@@QBE?AW4jass_args_type@234@XZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:?type@global_variable@jass@warcraft3@base@@QBE?AW4OPCODE_VARIABLE_TYPE@234@XZ=" __FUNCDNAME__)
        return static_cast<jass_args_type>(m_ptr ? m_ptr->result_type : 0);
    }
};

static bool is_valid_127a_game_base(uintptr_t& out_base) noexcept {
    war3_searcher& s = get_war3_searcher();
    if (s.get_version() != 0x1B58u || s.base() <= 0x10000u) return false;
    if (s.size() < 0x800000u) return false;
    out_base = s.base();
    return true;
}

static uintptr_t lookup_rcstr_slot(jass_vm_t* vm, uint32_t string_id) noexcept {
    const uintptr_t vm_addr = reinterpret_cast<uintptr_t>(vm);
    const uintptr_t ht = *reinterpret_cast<const uintptr_t*>(vm_addr + 0x2874u);
    if (ht <= 0x10000u) return 0;
    const uint32_t count = *reinterpret_cast<const uint32_t*>(ht + 4u);
    const uintptr_t arr = *reinterpret_cast<const uintptr_t*>(ht + 8u);
    if (arr <= 0x10000u || string_id >= count) return 0;
    return arr + static_cast<size_t>(string_id) * 16u;
}

static void jass_string_unref_127a(uint32_t string_id) noexcept {
    uintptr_t base = 0;
    jass_vm_t* vm = (string_id != 0 && is_valid_127a_game_base(base)) ? get_jass_vm() : nullptr;
    if (!vm) return;
    __try {
        const uintptr_t rcstr = lookup_rcstr_slot(vm, string_id);
        if (!rcstr || *reinterpret_cast<const uint32_t*>(rcstr + 0x0Cu) == 0u) return;
        reinterpret_cast<void(__fastcall*)(jass_vm_t*, uintptr_t, uint32_t)>(base + 0x7EC9B0u)(vm, 0u, string_id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool jass_array_grow_127a(hashtable::variable_node* node, uint32_t new_size) noexcept {
    uintptr_t base = 0;
    if (!node || new_size == 0 || new_size > 8192u || !is_valid_127a_game_base(base)) return false;
    __try {
        reinterpret_cast<void(__fastcall*)(hashtable::variable_node*, uintptr_t, uint32_t, uint32_t)>(
            base + 0x7F1470u)(node, 0u, new_size, 1u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static const char* jass_from_stringid_safe_impl(uint32_t runtime_string_id) noexcept {
    jass_vm_t* vm = get_jass_vm();
    if (!vm) return nullptr;
    __try {
        const uintptr_t rcstr = lookup_rcstr_slot(vm, runtime_string_id);
        const uintptr_t rep = rcstr ? *reinterpret_cast<const uintptr_t*>(rcstr + 8u) : 0;
        if (rep <= 0x10000u) return nullptr;
        const char* s = *reinterpret_cast<const char* const*>(rep + 0x1Cu);
        return (reinterpret_cast<uintptr_t>(s) > 0x10000u) ? s : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static const char* jass_from_symbolid_safe_impl(uint32_t sym_id) noexcept {
    jass_vm_t* vm = get_jass_vm();
    if (!vm) return nullptr;
    __try {
        const uintptr_t vm_addr = reinterpret_cast<uintptr_t>(vm);
        const uintptr_t st = *reinterpret_cast<const uintptr_t*>(vm_addr + 0x2858u);
        if (st <= 0x10000u) return nullptr;
        const uintptr_t sym_tbl = *reinterpret_cast<const uintptr_t*>(st + 8u);
        if (sym_tbl <= 0x10000u) return nullptr;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(sym_tbl + 4u);
        const uintptr_t arr = *reinterpret_cast<const uintptr_t*>(sym_tbl + 8u);
        if (arr <= 0x10000u || count == 0u || sym_id >= count) return nullptr;
        const uintptr_t node = *reinterpret_cast<const uintptr_t*>(arr + static_cast<size_t>(sym_id) * 4u);
        if (node <= 0x10000u) return nullptr;
        const char* s = *reinterpret_cast<const char* const*>(node + 0x14u);
        return (reinterpret_cast<uintptr_t>(s) > 0x10000u) ? s : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

class global_variable {
public:
    hashtable::variable_node* m_ptr;

    YDBASE_EXPORT global_variable(const char* name) noexcept : m_ptr(nullptr) {
#pragma comment(linker, "/EXPORT:??0global_variable@jass@warcraft3@base@@QAE@PBD@Z=" __FUNCDNAME__)
        const uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
        if (vm && name) m_ptr = find_ts_named_node<hashtable::variable_node>(*reinterpret_cast<uintptr_t*>(vm + 0x285C), name);
    }

    YDBASE_EXPORT bool is_array() const noexcept {
#pragma comment(linker, "/EXPORT:?is_array@global_variable@jass@warcraft3@base@@QBE_NXZ=" __FUNCDNAME__)
        if (!m_ptr) return false;
        uint32_t t = m_ptr->type;
        return t >= 9 && t <= 13;
    }

    YDBASE_EXPORT uint32_t array_size() const noexcept {
#pragma comment(linker, "/EXPORT:?array_size@global_variable@jass@warcraft3@base@@QBEIXZ=" __FUNCDNAME__)
        if (!is_array() || !m_ptr->value) return 0;
        return *reinterpret_cast<uint32_t*>(m_ptr->value + 8);
    }

    YDBASE_EXPORT bool array_vaild(int32_t index) const noexcept {
#pragma comment(linker, "/EXPORT:?array_vaild@global_variable@jass@warcraft3@base@@QBE_NH@Z=" __FUNCDNAME__)
        return index >= 0 && static_cast<uint32_t>(index) < array_size();
    }

    YDBASE_EXPORT uint32_t& operator[](int32_t index) noexcept {
#pragma comment(linker, "/EXPORT:??Aglobal_variable@jass@warcraft3@base@@QAEAAIH@Z=" __FUNCDNAME__)
        static uint32_t s_dummy_zero = 0;
        if (!array_vaild(index)) {
            s_dummy_zero = 0;
            return s_dummy_zero;
        }
        uintptr_t arr = *reinterpret_cast<uintptr_t*>(m_ptr->value + 0x0C);
        if (!arr) {
            s_dummy_zero = 0;
            return s_dummy_zero;
        }
        return *reinterpret_cast<uint32_t*>(arr + static_cast<uint32_t>(index) * 4);
    }

    YDBASE_EXPORT global_variable& operator=(uint32_t v) noexcept {
#pragma comment(linker, "/EXPORT:??4global_variable@jass@warcraft3@base@@QAEAAV0123@I@Z=" __FUNCDNAME__)
        if (m_ptr && !is_array()) {
            if (m_ptr->type == 6u && m_ptr->unk6 == 6u && m_ptr->value != 0u && m_ptr->value != v) {
                jass_string_unref_127a(m_ptr->value);
            }
            m_ptr->unk6 = m_ptr->type;
            m_ptr->value = v;
        }
        return *this;
    }

    YDBASE_EXPORT operator uint32_t&() noexcept {
#pragma comment(linker, "/EXPORT:??Bglobal_variable@jass@warcraft3@base@@QAEAAIXZ=" __FUNCDNAME__)
#pragma comment(linker, "/EXPORT:??Bglobal_variable@jass@warcraft3@base@@QBEABIXZ=" __FUNCDNAME__)
        static uint32_t s_dummy_zero = 0;
        if (!m_ptr) {
            s_dummy_zero = 0;
            return s_dummy_zero;
        }
        return m_ptr->value;
    }
};

std::unordered_map<std::string, func_value> japi_function;
std::unordered_map<std::string, func_value> jass_function;

static bool is_reg_native_entry(uintptr_t p, uintptr_t text_beg, uintptr_t text_end) noexcept {
    if (p < text_beg || text_end < 20u || p > text_end - 20u) return false;
    return *reinterpret_cast<const uint8_t*>(p) == 0x68 &&
           *reinterpret_cast<const uint8_t*>(p + 5) == 0xBA &&
           *reinterpret_cast<const uint8_t*>(p + 10) == 0xB9 &&
           *reinterpret_cast<const uint8_t*>(p + 15) == 0xE8;
}

static std::unordered_map<std::string, func_value> scan_native_table_at(uintptr_t anchor_xref, uintptr_t text_beg, uintptr_t text_end, bool bidirectional, bool reject_uniform_stub) {
    std::unordered_map<std::string, func_value> result;
    if (!anchor_xref || anchor_xref < 6u) return result;
    uintptr_t first = anchor_xref - 6u;
    if (!is_reg_native_entry(first, text_beg, text_end)) return result;
    if (bidirectional) {
        while (first >= text_beg + 0x14u && is_reg_native_entry(first - 0x14u, text_beg, text_end)) {
            first -= 0x14u;
        }
    }

    uintptr_t first_addr = 0;
    bool has_distinct_addr = false;
    for (uintptr_t p = first; is_reg_native_entry(p, text_beg, text_end); p += 0x14u) {
        const char* def = *reinterpret_cast<const char* const*>(p + 1);
        const char* name = *reinterpret_cast<const char* const*>(p + 6);
        uintptr_t addr = *reinterpret_cast<const uintptr_t*>(p + 11);
        if (name && def) {
            if (first_addr == 0) {
                first_addr = addr;
            } else if (addr != first_addr) {
                has_distinct_addr = true;
            }
            result.insert_or_assign(name, func_value(def, addr));
        }
    }
    if (reject_uniform_stub && result.size() > 1 && !has_distinct_addr) {
        result.clear();
    }
    return result;
}

template <typename Fn>
static void for_each_text_xref(const char* name, Fn&& on_hit) {
    if (!name || !*name) return;
    war3_searcher& s = get_war3_searcher();
    const uintptr_t str_ptr = s.search_string_ptr(name, std::strlen(name) + 1);
    if (!str_ptr) return;
    for (uintptr_t cursor = s.m_text_beg; cursor != 0 && cursor < s.m_text_end; ) {
        const uintptr_t hit = s.search_int_in_text(static_cast<uint32_t>(str_ptr), cursor);
        if (!hit || on_hit(s, hit)) break;
        cursor = hit + 4u;
    }
}

std::unordered_map<std::string, func_value> __cdecl initialize_mapping(const char* flag_func_name) {
#pragma comment(linker, "/EXPORT:?initialize_mapping@jass@warcraft3@base@@YA?AV?$unordered_map@V?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@Vfunc_value@jass@warcraft3@base@@U?$hash@V?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@@2@U?$equal_to@V?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@@2@V?$allocator@U?$pair@$$CBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@Vfunc_value@jass@warcraft3@base@@@std@@@2@@std@@PBD@Z=" __FUNCDNAME__)
    std::unordered_map<std::string, func_value> result;
    const char* anchor = flag_func_name ? flag_func_name : "Deg2Rad";
    for_each_text_xref(anchor, [&](war3_searcher& s, uintptr_t hit) -> bool {
        auto candidate = scan_native_table_at(hit, s.m_text_beg, s.m_text_end, false, true);
        if (candidate.empty()) return false;
        result = std::move(candidate);
        return true;
    });
    if (result.empty()) {
        war3_searcher& s = get_war3_searcher();
        uintptr_t str = s.search_string(anchor);
        if (str >= 6u) result = scan_native_table_at(str, s.m_text_beg, s.m_text_end, false, false);
    }

    static const char* const s_sleep_funcs[] = {
        "TriggerSleepAction", "TriggerSyncReady", "TriggerWaitForSound", "SyncSelections",
    };
    for (const char* sf : s_sleep_funcs) {
        if (auto it = result.find(sf); it != result.end()) it->second.set_sleep(true);
    }
    return result;
}

using jass_srw_shared_guard = win::srw_shared_guard;
using jass_srw_exclusive_guard = win::srw_exclusive_guard;

// SRWLOCK + C++17 zero-allocation transparent open-addressed indexes over japi/jass/ai maps
// (preserving exported std::unordered_map<std::string, func_value> ABI for kkapi.dll).
static SRWLOCK g_japi_func_srw = SRWLOCK_INIT;
static SRWLOCK g_jass_func_srw = SRWLOCK_INIT;
static ydbase_perf::TransparentFuncIndex<func_value> g_japi_func_index;
static ydbase_perf::TransparentFuncIndex<func_value> g_jass_func_index;
static ydbase_perf::TransparentFuncIndex<func_value> g_ai_func_index;
static std::atomic<uint64_t> g_jass_table_generation{ 1u };

static void bump_jass_table_generation() noexcept {
    g_jass_table_generation.fetch_add(1u, std::memory_order_release);
}

static bool sync_japi_func_index_exclusive() {
    if (!g_japi_func_index.MatchesFullFingerprint(japi_function)) {
        g_japi_func_index.Rebuild(japi_function);
        bump_jass_table_generation();
        return true;
    }
    return false;
}

static bool sync_jass_func_index_exclusive() {
    if (!g_jass_func_index.MatchesFullFingerprint(jass_function)) {
        g_jass_func_index.Rebuild(jass_function);
        bump_jass_table_generation();
        return true;
    }
    return false;
}

static const func_value* find_japi_func_ptr(const char* name) {
    if (!name) return nullptr;
    {
        jass_srw_shared_guard lock(g_japi_func_srw);
        const func_value* fv = nullptr;
        const auto status = g_japi_func_index.LookupVerified(japi_function, name, fv, true);
        if (status == ydbase_perf::TransparentFuncIndex<func_value>::LookupStatus::Hit) {
            return (fv && fv->is_valid()) ? fv : nullptr;
        }
        if (status == ydbase_perf::TransparentFuncIndex<func_value>::LookupStatus::NotFound) {
            return nullptr;
        }
    }
    // Sync path when an external plugin (e.g. kkapi.dll) inserted or replaced entries in exported japi_function.
    jass_srw_exclusive_guard lock(g_japi_func_srw);
    sync_japi_func_index_exclusive();
    const func_value* fv = g_japi_func_index.Find(name);
    return (fv && fv->is_valid()) ? fv : nullptr;
}

static void ensure_jass_mappings() {
    static std::once_flag s_init_flag;
    std::call_once(s_init_flag, []() {
        jass_function = initialize_mapping("Deg2Rad");
        {
            jass_srw_exclusive_guard lock(g_jass_func_srw);
            g_jass_func_index.Rebuild(jass_function);
        }
        bump_jass_table_generation();
    });
}

static const std::unordered_map<std::string, func_value>& get_ai_function_map() {
    static std::unordered_map<std::string, func_value> s_ai_function;
    static std::once_flag s_ai_init_flag;
    std::call_once(s_ai_init_flag, []() {
        // On 1.27a Game.dll, the first "DebugS" xref (0x6F6FB839) is inside a uniform-stub table;
        // initialize_mapping skips uniform-stub tables and lands directly on the real 124-entry
        // common.ai registration table (0x6F892DC0: DebugS..DebugBreak).
        s_ai_function = initialize_mapping("DebugS");
        if (s_ai_function.empty()) {
            s_ai_function = initialize_mapping("StartCampaignAI");
        }
        g_ai_func_index.Rebuild(s_ai_function);
    });
    return s_ai_function;
}

const func_value* __cdecl japi_func(const char* name) {
#pragma comment(linker, "/EXPORT:?japi_func@jass@warcraft3@base@@YAPBVfunc_value@123@PBD@Z=" __FUNCDNAME__)
    ensure_jass_mappings();
    return find_japi_func_ptr(name);
}

const func_value* __cdecl jass_func(const char* name) {
#pragma comment(linker, "/EXPORT:?jass_func@jass@warcraft3@base@@YAPBVfunc_value@123@PBD@Z=" __FUNCDNAME__)
    ensure_jass_mappings();
    if (!name) return nullptr;
    {
        jass_srw_shared_guard lock(g_jass_func_srw);
        const func_value* fv = nullptr;
        const auto status = g_jass_func_index.LookupVerified(jass_function, name, fv, true);
        if (status == ydbase_perf::TransparentFuncIndex<func_value>::LookupStatus::Hit) {
            return (fv && fv->is_valid()) ? fv : nullptr;
        }
        if (status == ydbase_perf::TransparentFuncIndex<func_value>::LookupStatus::NotFound) {
            return nullptr;
        }
    }
    jass_srw_exclusive_guard lock(g_jass_func_srw);
    sync_jass_func_index_exclusive();
    const func_value* fv = g_jass_func_index.Find(name);
    return (fv && fv->is_valid()) ? fv : nullptr;
}

const func_value* __cdecl ai_func(const char* name) {
#pragma comment(linker, "/EXPORT:?ai_func@jass@warcraft3@base@@YAPBVfunc_value@123@PBD@Z=" __FUNCDNAME__)
    if (!name) return nullptr;
    (void)get_ai_function_map();
    const func_value* fv = g_ai_func_index.Find(name);
    return (fv && fv->is_valid()) ? fv : nullptr;
}

uintptr_t __cdecl call_by_name(const char* name, ...) {
#pragma comment(linker, "/EXPORT:?call@jass@warcraft3@base@@YAIPBDZZ=" __FUNCDNAME__)
    const func_value* fv = japi_func(name);
    if (!fv) fv = jass_func(name);
    if (!fv) return 0;
    va_list ap;
    va_start(ap, name);
    uintptr_t res = fv->call_with_ptr(reinterpret_cast<const uintptr_t*>(ap));
    va_end(ap);
    return res;
}

struct japi_native_entry {
    uintptr_t func;
    std::unique_ptr<char[]> name;
    std::unique_ptr<char[]> def;
};

static std::unique_ptr<char[]> make_pinned_jass_cstr(const char* s) {
    const size_t len = s ? std::strlen(s) : 0;
    auto buf = std::make_unique<char[]>(len + 1);
    if (len > 0) {
        std::memcpy(buf.get(), s, len);
    }
    buf[len] = '\0';
    return buf;
}

using queued_table_hook = ydbase_hook_reapply::QueuedHookEntry;

static std::mutex g_japi_native_mutex;
static std::vector<japi_native_entry> g_japi_native_list;
// Lock hierarchy (strictly acyclic):
//   g_trampoline_mutex -> g_hook_reapply_mutex -> g_hook_lists_mutex
static std::recursive_mutex g_hook_reapply_mutex;
static std::mutex g_hook_lists_mutex;
static std::vector<queued_table_hook> g_async_hook_list;
static std::vector<queued_table_hook> g_sync_hook_list;
static std::map<void*, void*> g_inline_hooks;

static uintptr_t lookup_inline_orig_target(const uintptr_t* old_proc_ptr) noexcept {
    if (!old_proc_ptr) return 0;
    std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
    auto it = g_inline_hooks.find(const_cast<uintptr_t*>(old_proc_ptr));
    if (it == g_inline_hooks.end() || !it->second) return 0;
    return static_cast<hook::detour_alloc_node*>(it->second)->orig_target;
}

static uintptr_t resolve_restore_addr(const uintptr_t* old_proc_ptr) noexcept {
    uintptr_t orig = lookup_inline_orig_target(old_proc_ptr);
    if (orig != 0) return orig;
    return old_proc_ptr ? *old_proc_ptr : 0;
}

static std::mutex g_trampoline_mutex;
static std::atomic<bool> g_trampoline_inited{ false };
static std::atomic<uintptr_t> g_real_is_unit_in_range_xy{ 0 };
static uint32_t __cdecl fake_is_unit_in_range_xy(uint32_t magic, uintptr_t* p1, uintptr_t* p2, uintptr_t* p3);

static hashtable::native_func_node* lookup_native_node(const char* proc_name) noexcept {
    if (!proc_name) return nullptr;
    auto* tbl = get_native_function_hashtable();
    return tbl ? find_native_func_node(tbl, proc_name) : nullptr;
}

static bool is_iuir_trampoline_node(const char* proc_name, const hashtable::native_func_node* node) noexcept {
    const uintptr_t fake_iuir = reinterpret_cast<uintptr_t>(&fake_is_unit_in_range_xy);
    return g_trampoline_inited.load(std::memory_order_acquire) &&
           node->func_address == fake_iuir &&
           std::strcmp(proc_name, "IsUnitInRangeXY") == 0;
}

static bool read_effective_native_handler(const char* proc_name, uintptr_t& out_handler) noexcept {
    out_handler = 0;
    auto* node = lookup_native_node(proc_name);
    if (!node) return false;
    out_handler = is_iuir_trampoline_node(proc_name, node)
        ? g_real_is_unit_in_range_xy.load(std::memory_order_acquire)
        : node->func_address;
    return out_handler != 0;
}

bool __cdecl table_hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc) {
#pragma comment(linker, "/EXPORT:?table_hook@jass@warcraft3@base@@YA_NPBDPAII@Z=" __FUNCDNAME__)
    if (!new_proc || !proc_name) return false;
    std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
    auto* node = lookup_native_node(proc_name);
    if (!node) return false;
    if (node->func_address == new_proc) return true;
    const uintptr_t fake_iuir = reinterpret_cast<uintptr_t>(&fake_is_unit_in_range_xy);
    if (new_proc != fake_iuir && is_iuir_trampoline_node(proc_name, node)) {
        uintptr_t cur_real = g_real_is_unit_in_range_xy.load(std::memory_order_acquire);
        if (cur_real == new_proc) return true;
        if (old_proc_ptr && lookup_inline_orig_target(old_proc_ptr) == 0) *old_proc_ptr = cur_real;
        g_real_is_unit_in_range_xy.store(new_proc, std::memory_order_release);
        bump_jass_table_generation();
        return true;
    }
    if (old_proc_ptr && lookup_inline_orig_target(old_proc_ptr) == 0) *old_proc_ptr = node->func_address;
    node->func_address = new_proc;
    bump_jass_table_generation();
    return true;
}

static bool restore_table_hook(const char* proc_name, uintptr_t old_proc, uintptr_t expected_new_proc) {
    if (!proc_name || old_proc == 0) return false;
    std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
    auto* node = lookup_native_node(proc_name);
    if (!node) return false;
    if (is_iuir_trampoline_node(proc_name, node)) {
        if (expected_new_proc != 0 && g_real_is_unit_in_range_xy.load(std::memory_order_acquire) != expected_new_proc) return false;
        g_real_is_unit_in_range_xy.store(old_proc, std::memory_order_release);
    } else {
        if (expected_new_proc != 0 && node->func_address != expected_new_proc) return false;
        node->func_address = old_proc;
    }
    bump_jass_table_generation();
    return true;
}

static bool restore_table_hook_entry(
    const char* proc_name,
    uintptr_t old_proc,
    uintptr_t installed_proc,
    uintptr_t raw_new_proc) {
    if (!proc_name || old_proc == 0) return false;
    // Prefer the actually installed handler (which may be a wrapper installed by
    // PlatformPlayerName::TableHook), falling back to the raw new_proc if needed.
    if (installed_proc != 0 && restore_table_hook(proc_name, old_proc, installed_proc)) {
        return true;
    }
    if (raw_new_proc != 0 && raw_new_proc != installed_proc &&
        restore_table_hook(proc_name, old_proc, raw_new_proc)) {
        return true;
    }
    if (installed_proc == 0 && raw_new_proc == 0) {
        return restore_table_hook(proc_name, old_proc, 0);
    }
    return false;
}

struct jass_op {
    uint8_t r3;
    uint8_t r2;
    uint8_t r1;
    uint8_t op;
    uint32_t arg;
};

struct trampoline_key {
    uintptr_t callback;
    uintptr_t param1;
    uintptr_t param2;
    bool operator<(const trampoline_key& r) const noexcept {
        return std::tie(callback, param1, param2) < std::tie(r.callback, r.param1, r.param2);
    }
};

struct trampoline_code_key {
    uintptr_t callback;
    uintptr_t param1;
    uintptr_t param2;
    uint32_t return_type;
    std::vector<uint32_t> params;
    bool operator<(const trampoline_code_key& r) const noexcept {
        return std::tie(callback, param1, param2, return_type, params) <
               std::tie(r.callback, r.param1, r.param2, r.return_type, r.params);
    }
};

static uint32_t g_is_unit_in_range_sym = 0;
static std::map<trampoline_key, std::vector<jass_op>> g_trampoline_map;
static uint32_t g_kk_sym_ids[7] = {};
static uint32_t g_kk_arg_sym = 0;
static uint32_t g_kk_arr_sym = 0;
static std::map<trampoline_code_key, std::vector<jass_op>> g_trampoline_code_map;

static void reset_trampoline_state() {
    bool was_inited = false;
    uintptr_t saved_real_iuir = 0;
    {
        std::lock_guard<std::mutex> lock(g_trampoline_mutex);
        was_inited = g_trampoline_inited.exchange(false, std::memory_order_acq_rel);
        saved_real_iuir = g_real_is_unit_in_range_xy.exchange(0, std::memory_order_acq_rel);
        g_is_unit_in_range_sym = 0;
        std::memset(g_kk_sym_ids, 0, sizeof(g_kk_sym_ids));
        g_kk_arg_sym = 0;
        g_kk_arr_sym = 0;
        g_trampoline_map.clear();
        g_trampoline_code_map.clear();
    }
    if (was_inited && saved_real_iuir != 0) {
        restore_table_hook("IsUnitInRangeXY", saved_real_iuir, reinterpret_cast<uintptr_t>(&fake_is_unit_in_range_xy));
    }
}

static uintptr_t get_reg_native_fn() {
    static uintptr_t s_reg_native = []() -> uintptr_t {
        war3_searcher& s = get_war3_searcher();
        uintptr_t str = s.search_string("StringCase");
        return str ? convert_function(str + 9) : 0;
    }();
    return s_reg_native;
}

static void register_all_japi_natives() {
    uintptr_t reg_native = get_reg_native_fn();
    if (!reg_native) return;
    struct native_snapshot {
        uintptr_t func;
        const char* name;
        const char* def;
    };
    std::vector<native_snapshot> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_japi_native_mutex);
        snapshot.reserve(g_japi_native_list.size());
        for (const auto& e : g_japi_native_list) {
            snapshot.push_back({ e.func, e.name.get(), e.def.get() });
        }
    }
    for (const auto& e : snapshot) {
        reinterpret_cast<void(__fastcall*)(uintptr_t, const char*, const char*)>(reg_native)(
            e.func, e.name, e.def);
    }
}

static std::atomic<uintptr_t> g_real_smem_alloc{ 0 };
static std::atomic<uintptr_t> g_real_tls_get_value{ 0 };
static std::atomic<uint32_t> g_jass_init_state{ 0 };
static std::atomic<DWORD> g_jass_init_tid{ 0 };
static std::atomic<uintptr_t> g_real_agile_dtor{ 0 };
static std::mutex g_agile_hook_mutex;
static std::atomic<bool> g_agile_hooked{ false };
static std::atomic<uintptr_t> g_real_register_natives{ 0 };
static std::atomic<bool> g_register_natives_hooked{ false };
static void* g_register_natives_detour_handle = nullptr;
static std::mutex g_jass_reg_hook_mutex;
static std::atomic<bool> g_jass_reg_hooked{ false };

static void ensure_agile_dtor_hooked();

static void sync_installed_procs_locked(
    std::vector<queued_table_hook>& target_list,
    const std::vector<queued_table_hook>& updated_snapshot) {
    for (const auto& u : updated_snapshot) {
        if (u.installed_proc == 0) continue;
        for (auto& dst : target_list) {
            if (dst.name == u.name && dst.new_proc == u.new_proc) {
                dst.installed_proc = u.installed_proc;
                break;
            }
        }
    }
}

static void restore_hook_list_lifo(const std::vector<queued_table_hook>& hooks) {
    for (auto it = hooks.rbegin(); it != hooks.rend(); ++it) {
        if (const uintptr_t restore_addr = resolve_restore_addr(it->old_proc_ptr)) {
            restore_table_hook_entry(it->name.c_str(), restore_addr, it->installed_proc, it->new_proc);
        }
    }
}

static size_t reapply_groups_helper(std::vector<queued_table_hook>& async_hooks, std::vector<queued_table_hook>& sync_hooks) {
    return ydbase_hook_reapply::ReapplyHookGroupsIdempotent(
        async_hooks, sync_hooks,
        [](const char* name, uintptr_t& out_handler) noexcept { return read_effective_native_handler(name, out_handler); },
        [](const char* name, uintptr_t* old_proc_ptr, uintptr_t new_proc) { return table_hook(name, old_proc_ptr, new_proc); });
}

static void reapply_hooks(bool clear_sync) {
    std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
    std::vector<queued_table_hook> async_hooks, sync_hooks, stale_sync;
    {
        std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
        async_hooks = g_async_hook_list;
        if (clear_sync) stale_sync.swap(g_sync_hook_list);
        else sync_hooks = g_sync_hook_list;
    }
    if (clear_sync) restore_hook_list_lifo(stale_sync);
    if (reapply_groups_helper(async_hooks, sync_hooks) > 0) {
        std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
        sync_installed_procs_locked(g_async_hook_list, async_hooks);
        if (!clear_sync) sync_installed_procs_locked(g_sync_hook_list, sync_hooks);
    }
}

static void reapply_async_hooks_only() { reapply_hooks(false); }
static void reapply_async_hooks_and_clear_sync() { reapply_hooks(true); }

static uintptr_t find_register_natives_entry_fn() noexcept {
    uintptr_t found = 0;
    for_each_text_xref("Deg2Rad", [&](war3_searcher& s, uintptr_t hit) noexcept -> bool {
        if (hit < 6u || !is_reg_native_entry(hit - 6u, s.m_text_beg, s.m_text_end)) return false;
        uintptr_t first = hit - 6u;
        while (first >= s.m_text_beg + 0x14u && is_reg_native_entry(first - 0x14u, s.m_text_beg, s.m_text_end)) first -= 0x14u;
        uintptr_t addr0 = *reinterpret_cast<const uintptr_t*>(first + 11u);
        uintptr_t addr1 = is_reg_native_entry(first + 0x14u, s.m_text_beg, s.m_text_end)
            ? *reinterpret_cast<const uintptr_t*>(first + 0x14u + 11u)
            : addr0;
        if (addr0 == addr1 || first < s.m_text_beg + 5u) return false;
        const uint8_t entry_op = *reinterpret_cast<const uint8_t*>(first - 5u);
        if (entry_op == 0xE8u) { found = first - 5u; return true; }
        if (entry_op == 0xE9u && first >= s.m_text_beg + 6u) {
            const uint8_t prev = *reinterpret_cast<const uint8_t*>(first - 6u);
            if (prev == 0xCCu || prev == 0x90u || prev == 0xC3u) { found = first - 5u; return true; }
        }
        return false;
    });
    return found;
}

static bool consume_pending_or_active_session() noexcept {
    const bool was_pending = g_pending_teardown_reset.exchange(false, std::memory_order_acq_rel);
    const bool was_active = g_game_session_active.exchange(false, std::memory_order_acq_rel);
    return was_pending || was_active;
}

static int __fastcall fake_agile_dtor(uintptr_t this_ptr, uintptr_t edx_val, uint32_t flags) {
    {
        std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
        std::vector<queued_table_hook> sync_hooks;
        {
            std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
            sync_hooks.swap(g_sync_hook_list);
        }
        restore_hook_list_lifo(sync_hooks);
    }
    uintptr_t real_dtor = g_real_agile_dtor.load(std::memory_order_acquire);
    int ret = real_dtor
        ? reinterpret_cast<int(__fastcall*)(uintptr_t, uintptr_t, uint32_t)>(real_dtor)(this_ptr, edx_val, flags)
        : 0;
    reset_trampoline_state();
    if (consume_pending_or_active_session()) dispatch_game_reset_events(this_ptr);
    return ret;
}

static void __cdecl fake_register_natives_hook() {
    uintptr_t real_fn = g_real_register_natives.load(std::memory_order_acquire);
    if (real_fn) reinterpret_cast<void(__cdecl*)()>(real_fn)();
    g_jass_init_state.store(0u, std::memory_order_release);
    ensure_agile_dtor_hooked();
    register_all_japi_natives();
    reset_trampoline_state();

    if (get_game_war3_ptr_safe() != 0) {
        g_pending_teardown_reset.store(true, std::memory_order_release);
        g_game_session_active.store(false, std::memory_order_release);
    } else if (consume_pending_or_active_session()) {
        dispatch_game_reset_events(0);
    }
    reapply_async_hooks_and_clear_sync();
}

static void ensure_agile_dtor_hooked() {
    if (g_agile_hooked.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_agile_hook_mutex);
    if (g_agile_hooked.load(std::memory_order_relaxed)) return;
    uintptr_t vfn = get_vfn_ptr(".?AUAGILE_DATA@@");
    if (!vfn) vfn = get_vfn_ptr(".?AVCTriggerExecutionThread@@");
    if (!vfn) vfn = get_vfn_ptr(".?AVJass2Instance@@");
    install_vfn_hook_once(vfn, reinterpret_cast<uintptr_t>(&fake_agile_dtor), g_real_agile_dtor, g_agile_hooked, false);
}

static void* __stdcall fake_smem_alloc_hook(uint32_t amount, const char* logfilename, uint32_t logline, uint32_t defaultValue) {
    uintptr_t real_alloc = g_real_smem_alloc.load(std::memory_order_relaxed);
    if (!real_alloc) {
        HMODULE hStorm = GetModuleHandleW(L"Storm.dll");
        if (hStorm) {
            real_alloc = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(401)));
            if (real_alloc) {
                g_real_smem_alloc.store(real_alloc, std::memory_order_release);
            }
        }
    }
    if (!real_alloc) return nullptr;
    void* res = reinterpret_cast<void*(__stdcall*)(uint32_t, const char*, uint32_t, uint32_t)>(real_alloc)(
        amount, logfilename, logline, defaultValue);
    const bool maybe_jass = (amount == 0xB0 && (logline == 0x29C || logline == 0x29B || logline == 0x297));
    const bool maybe_agile = (amount == 0x8C && logline == 0x5A && defaultValue == 0);
    if ((maybe_jass || maybe_agile) && logfilename) {
        size_t len = std::strlen(logfilename);
        if (maybe_jass && len >= 8 && std::memcmp(logfilename + len - 8, "Jass.cpp", 8) == 0) {
            // Legacy fallback when RegisterNativeFunctions detour is NOT installed:
            // mirror fake_register_natives_hook's CGameWar3-gated teardown logic.
            // On 1.27a (g_register_natives_hooked == true), fake_register_natives_hook handles
            // this strictly after RegisterNativeFunctions completes and set_instance(5) is ready.
            if (!g_register_natives_hooked.load(std::memory_order_acquire)) {
                if (get_game_war3_ptr_safe() != 0) {
                    g_pending_teardown_reset.store(true, std::memory_order_release);
                    g_game_session_active.store(false, std::memory_order_release);
                } else if (consume_pending_or_active_session()) {
                    reset_trampoline_state();
                    {
                        std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
                        std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
                        g_sync_hook_list.clear();
                    }
                    dispatch_game_reset_events(reinterpret_cast<uintptr_t>(res));
                }
            }
            // Store tid BEFORE publishing state with release semantics.
            g_jass_init_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
            g_jass_init_state.store(1u, std::memory_order_release);
        } else if (maybe_agile && len >= 9 && std::memcmp(logfilename + len - 9, "Agile.cpp", 9) == 0) {
            const bool had_pending_init =
                (g_jass_init_state.load(std::memory_order_acquire) == 3u &&
                 g_jass_init_tid.load(std::memory_order_relaxed) == GetCurrentThreadId());
            if (had_pending_init) {
                g_jass_init_state.store(0u, std::memory_order_release);
                ensure_agile_dtor_hooked();
                reset_trampoline_state();
                const bool game_alive = (get_game_war3_ptr_safe() != 0);
                if (!game_alive) {
                    if (consume_pending_or_active_session()) dispatch_game_reset_events(reinterpret_cast<uintptr_t>(res));
                } else {
                    g_game_session_active.store(true, std::memory_order_release);
                }
                reapply_async_hooks_and_clear_sync();
            } else {
                ensure_agile_dtor_hooked();
                reapply_async_hooks_only();
            }
        }
    }
    return res;
}

static std::atomic<DWORD> g_tls_hook_active_tid{ 0 };

static LPVOID __stdcall fake_tls_get_value_hook(DWORD dwTlsIndex) {
    const uint32_t state = g_jass_init_state.load(std::memory_order_relaxed);
    if (state != 0u &&
        (state != 3u || !g_register_natives_hooked.load(std::memory_order_relaxed))) {
        std::atomic_thread_fence(std::memory_order_acquire);
        const DWORD cur_tid = GetCurrentThreadId();
        if (g_jass_init_tid.load(std::memory_order_relaxed) == cur_tid &&
            g_tls_hook_active_tid.load(std::memory_order_relaxed) != cur_tid) {
            struct TlsHookRecursionGuard {
                TlsHookRecursionGuard(DWORD tid) noexcept {
                    g_tls_hook_active_tid.store(tid, std::memory_order_release);
                }
                ~TlsHookRecursionGuard() noexcept {
                    g_tls_hook_active_tid.store(0u, std::memory_order_release);
                }
            } recursion_guard(cur_tid);

            if (state == 1u) {
                g_jass_init_state.store(2u, std::memory_order_release);
            } else if (state == 2u) {
                g_jass_init_state.store(3u, std::memory_order_release);
                register_all_japi_natives();
                ensure_agile_dtor_hooked();
            } else if (state == 3u &&
                       !g_register_natives_hooked.load(std::memory_order_acquire) &&
                       !g_game_session_active.load(std::memory_order_relaxed) &&
                       get_game_war3_ptr_safe() == 0) {
                // Fallback path (e.g. LoadGame skipping Agile.cpp:0x5A when RegisterNativeFunctions
                // detour is absent): once common.j tail native "Preloader" is registered in instance(5),
                // clear state (3 -> 0) and idempotently re-apply async hooks.
                auto* tbl = get_native_function_hashtable();
                if (tbl && find_native_func_node(tbl, "Preloader") != nullptr) {
                    g_jass_init_state.store(0u, std::memory_order_release);
                    reapply_async_hooks_and_clear_sync();
                }
            }
        }
    }
    uintptr_t real_tls = g_real_tls_get_value.load(std::memory_order_relaxed);
    if (!real_tls) {
        return TlsGetValue(dwTlsIndex);
    }
    return reinterpret_cast<LPVOID(__stdcall*)(DWORD)>(real_tls)(dwTlsIndex);
}

static void hook_iat_and_capture(HMODULE hMod, const char* dll, const char* api, uintptr_t fake_fn, std::atomic<uintptr_t>& real_slot) {
    const uintptr_t cur = hook::peek_iat(hMod, dll, api);
    if (cur && cur != fake_fn) real_slot.store(cur, std::memory_order_release);
    const uintptr_t prev = hook::iat(hMod, dll, api, fake_fn);
    if (prev && prev != fake_fn) real_slot.store(prev, std::memory_order_release);
}

bool ensure_jass_registration_hook() {
    if (g_jass_reg_hooked.load(std::memory_order_acquire)) return false;
    std::lock_guard<std::mutex> lock(g_jass_reg_hook_mutex);
    if (g_jass_reg_hooked.load(std::memory_order_relaxed)) return false;
    HMODULE hGame = GetModuleHandleW(L"Game.dll");
    if (!hGame) return false;
    hook::pin_self_module();

    if (!g_register_natives_hooked.load(std::memory_order_acquire)) {
        uintptr_t reg_entry = find_register_natives_entry_fn();
        if (reg_entry != 0) {
            uintptr_t target = reg_entry;
            void* handle = nullptr;
            if (hook::inline_install(&target, reinterpret_cast<uintptr_t>(&fake_register_natives_hook), &handle)) {
                g_real_register_natives.store(target, std::memory_order_release);
                g_register_natives_detour_handle = handle;
                g_register_natives_hooked.store(true, std::memory_order_release);
            }
        }
    }

    hook_iat_and_capture(hGame, "Storm.dll", reinterpret_cast<const char*>(401), reinterpret_cast<uintptr_t>(&fake_smem_alloc_hook), g_real_smem_alloc);
    // On 1.27a where RegisterNativeFunctions inline hook succeeded, avoid hooking Game.dll's
    // ultra-hot Kernel32!TlsGetValue IAT slot (hundreds of thousands of calls/sec).
    if (!g_register_natives_hooked.load(std::memory_order_acquire)) {
        hook_iat_and_capture(hGame, "Kernel32.dll", "TlsGetValue", reinterpret_cast<uintptr_t>(&fake_tls_get_value_hook), g_real_tls_get_value);
    }
    ensure_agile_dtor_hooked();

    g_jass_reg_hooked.store(true, std::memory_order_release);
    return true;
}

static bool queue_japi_native(uintptr_t f, const char* name, const char* def) {
    if (!f || !name || !*name || !def || !*def) return false;
    ensure_jass_registration_hook();
    japi_native_entry entry{ f, make_pinned_jass_cstr(name), make_pinned_jass_cstr(def) };
    const char* pinned_name = entry.name.get();
    const char* pinned_def = entry.def.get();
    {
        std::lock_guard<std::mutex> lock(g_japi_native_mutex);
        g_japi_native_list.push_back(std::move(entry));
    }

    // Game.dll's reg_native (0x7E3710 -> 0x7DEBE0) stores the raw `def` pointer directly
    // in native_func_node::param_list without copying it, and recomputes param_count /
    // return-type metadata from `def`. Always pass heap-pinned `pinned_def` so neither
    // caller stack temporaries nor g_japi_native_list reallocations ever leave dangling
    // signature pointers before the first LAN room creation compiles war3map.j.
    hashtable::native_func_table* tbl = get_native_function_hashtable();
    uintptr_t reg_native = get_reg_native_fn();
    if (g_trampoline_inited.load(std::memory_order_acquire) && std::strcmp(pinned_name, "IsUnitInRangeXY") == 0) {
        table_hook(pinned_name, nullptr, f);
    } else if (tbl && tbl->mask != 0xFFFFFFFFu && tbl->buckets != 0 && reg_native != 0) {
        reinterpret_cast<void(__fastcall*)(uintptr_t, const char*, const char*)>(reg_native)(
            f, pinned_name, pinned_def);
    } else {
        table_hook(pinned_name, nullptr, f);
    }
    return true;
}

static bool __cdecl japi_func_add_impl(const char* name, uintptr_t f, const char* def) {
    ensure_jass_mappings();
    if (!f || !name || !*name || !def || !*def) return false;
    func_value candidate(def, f);
    if (!candidate.is_valid()) return false;
    {
        jass_srw_exclusive_guard lock(g_japi_func_srw);
        auto it = japi_function.find(name);
        if (it != japi_function.end()) {
            if (it->second.is_valid()) return false;
            it->second = std::move(candidate);
        } else {
            japi_function.emplace(name, std::move(candidate));
        }
        g_japi_func_index.Invalidate();
        bump_jass_table_generation();
    }
    queue_japi_native(f, name, def);
    return true;
}

// Byte-pattern validated by PlatformPlayerName.cpp:
__declspec(naked) static bool __cdecl japi_func_add(const char* /*name*/, uintptr_t /*f*/, const char* /*def*/) {
    __asm {
        _emit 0x55
        _emit 0x8b
        _emit 0xec
        _emit 0x6a
        _emit 0xff
        _emit 0x58
        _emit 0x5d
        jmp japi_func_add_impl
    }
}

static bool queue_and_apply_table_hook(
    std::vector<queued_table_hook>& target_list,
    const char* proc_name,
    uintptr_t* old_proc_ptr,
    uintptr_t new_proc) {
    if (!proc_name || !new_proc) return false;
    ensure_jass_registration_hook();
    std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
    {
        std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
        auto it = std::find_if(target_list.begin(), target_list.end(), [&](const queued_table_hook& e) {
            return e.name == proc_name && e.new_proc == new_proc;
        });
        if (it != target_list.end()) it->old_proc_ptr = old_proc_ptr;
        else target_list.push_back({ old_proc_ptr, new_proc, proc_name, 0u });
    }
    if (table_hook(proc_name, old_proc_ptr, new_proc)) {
        uintptr_t after_handler = 0;
        if (read_effective_native_handler(proc_name, after_handler) && after_handler != 0) {
            std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
            for (auto& e : target_list) {
                if (e.name == proc_name && e.new_proc == new_proc) { e.installed_proc = after_handler; break; }
            }
        }
    }
    return true;
}

bool __cdecl async_hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc) {
#pragma comment(linker, "/EXPORT:?async_hook@jass@warcraft3@base@@YA_NPBDPAII@Z=" __FUNCDNAME__)
    return queue_and_apply_table_hook(g_async_hook_list, proc_name, old_proc_ptr, new_proc);
}

bool __cdecl sync_hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc) {
    return queue_and_apply_table_hook(g_sync_hook_list, proc_name, old_proc_ptr, new_proc);
}

static std::unordered_map<std::string, uintptr_t> g_reg_code_patches;

static bool is_uniform_stub_native_entry(uintptr_t entry, uintptr_t text_beg, uintptr_t text_end) noexcept {
    if (!is_reg_native_entry(entry, text_beg, text_end)) return false;
    const uintptr_t base_addr = *reinterpret_cast<const uintptr_t*>(entry + 11u);
    size_t neighbor_count = 0;
    for (int step = -2; step <= 2; ++step) {
        if (step == 0) continue;
        const intptr_t delta = static_cast<intptr_t>(step) * 0x14;
        if (delta < 0 && entry < text_beg + static_cast<uintptr_t>(-delta)) continue;
        const uintptr_t neighbor = static_cast<uintptr_t>(static_cast<intptr_t>(entry) + delta);
        if (!is_reg_native_entry(neighbor, text_beg, text_end)) continue;
        ++neighbor_count;
        if (*reinterpret_cast<const uintptr_t*>(neighbor + 11u) != base_addr) {
            return false;
        }
    }
    return neighbor_count > 0;
}

static bool find_native_reg_patch_slot(const char* proc_name, uintptr_t& out_slot_addr) noexcept {
    bool found = false;
    for_each_text_xref(proc_name, [&](war3_searcher& s, uintptr_t hit) noexcept -> bool {
        if (hit >= 6u && is_reg_native_entry(hit - 6u, s.m_text_beg, s.m_text_end) &&
            !is_uniform_stub_native_entry(hit - 6u, s.m_text_beg, s.m_text_end)) {
            out_slot_addr = hit + 5u;
            found = true;
            return true;
        }
        return false;
    });
    return found;
}

static bool set_japi_entry_impl(const char* name, const char* def, uintptr_t func_addr, bool sync_now) {
    if (!name || !*name) return false;
    ensure_jass_mappings();
    jass_srw_exclusive_guard lock(g_japi_func_srw);
    bool updated = false;
    if (func_addr == 0) {
        if (auto it = japi_function.find(name); it != japi_function.end()) {
            it->second = func_value();
            updated = true;
        }
    } else if (def && *def) {
        func_value candidate(def, func_addr);
        if (candidate.is_valid()) {
            japi_function.insert_or_assign(name, std::move(candidate));
            updated = true;
        }
    } else if (auto it = japi_function.find(name); it != japi_function.end() && it->second.is_valid()) {
        it->second = func_value(it->second, func_addr);
        updated = true;
    } else if (auto jit = jass_function.find(name); jit != jass_function.end() && jit->second.is_valid()) {
        japi_function.insert_or_assign(name, func_value(jit->second, func_addr));
        updated = true;
    }
    if (updated) {
        if (sync_now) sync_japi_func_index_exclusive();
        else g_japi_func_index.Invalidate();
        bump_jass_table_generation();
    }
    return updated;
}

static bool update_japi_function_entry(const char* proc_name, uintptr_t new_proc) {
    return set_japi_entry_impl(proc_name, nullptr, new_proc, true);
}

bool __cdecl japi_hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc) {
#pragma comment(linker, "/EXPORT:?japi_hook@jass@warcraft3@base@@YA_NPBDPAII@Z=" __FUNCDNAME__)
    if (!proc_name || !*proc_name || !new_proc) return false;
    // Unconditionally queue async_hook first so JAPI-only natives (e.g. Dz*)
    // are hooked across resets even when not in common.j, then update japi_function (japi first, fallback jass).
    if (!async_hook(proc_name, old_proc_ptr, new_proc)) return false;
    update_japi_function_entry(proc_name, new_proc);
    return true;
}

static void __cdecl japi_add_table_hook(uintptr_t f, const char* name) {
    if (!f || !name || !*name) return;
    ensure_jass_mappings();
    if (find_japi_func_ptr(name) != nullptr) {
        return;
    }
    table_hook(name, nullptr, f);
}

// Byte-pattern validated by PlatformPlayerName.cpp at offset +0x18:
__declspec(naked) bool __cdecl japi_add(uintptr_t /*f*/, const char* /*name*/, const char* /*def*/) {
#pragma comment(linker, "/EXPORT:?japi_add@jass@warcraft3@base@@YA_NIPBD0@Z=" __FUNCDNAME__)
    __asm {
        // 24 bytes (0x18) before offset +0x18:
        _emit 0xff
        _emit 0x74
        _emit 0x24
        _emit 0x08
        _emit 0xff
        _emit 0x74
        _emit 0x24
        _emit 0x08
        call japi_add_table_hook
        _emit 0x83
        _emit 0xc4
        _emit 0x08
        _emit 0x90
        _emit 0x90
        _emit 0x90
        _emit 0x90
        _emit 0x90
        _emit 0x90
        _emit 0x90
        _emit 0x90
        // Exact offset +0x18:
        _emit 0xff
        _emit 0x74
        _emit 0x24
        _emit 0x0c
        _emit 0xff
        _emit 0x74
        _emit 0x24
        _emit 0x08
        _emit 0xff
        _emit 0x74
        _emit 0x24
        _emit 0x10
        call japi_func_add
        _emit 0x83
        _emit 0xc4
        _emit 0x0c
        ret
    }
}

uint32_t __cdecl hook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc, uint32_t flags) {
#pragma comment(linker, "/EXPORT:?hook@jass@warcraft3@base@@YAIPBDPAIII@Z=" __FUNCDNAME__)
    // Standard YDWE JHOOK_* flags:
    //   0x01 = immediate table_hook
    //   0x02 = async_hook (persistent table hook across game resets)
    //   0x04 = patch Game.dll native registration site (mov ecx, func_addr)
    //   0x08 = sync_hook (single-match table hook, cleared on reset)
    //   0x100 = JHOOK_JAPI (update japi_function mapping)
    if (!proc_name || !*proc_name || !new_proc) return 0;
    uint32_t result = 0;
    if ((flags & 0x01u) && table_hook(proc_name, old_proc_ptr, new_proc)) result |= 0x01u;
    if ((flags & 0x02u) && async_hook(proc_name, old_proc_ptr, new_proc)) result |= 0x02u;
    if (flags & 0x04u) {
        uintptr_t slot_addr = 0;
        if (find_native_reg_patch_slot(proc_name, slot_addr)) {
            if (uintptr_t prev = hook::replace_pointer(slot_addr, new_proc)) {
                {
                    std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
                    g_reg_code_patches.try_emplace(proc_name, prev);
                }
                if (old_proc_ptr && *old_proc_ptr == 0) *old_proc_ptr = prev;
                result |= 0x04u;
            }
        }
    }
    if ((flags & 0x08u) && sync_hook(proc_name, old_proc_ptr, new_proc)) result |= 0x08u;
    if ((flags & 0x100u) && update_japi_function_entry(proc_name, new_proc)) result |= 0x100u;
    return result;
}

static bool remove_queued_table_hooks(
    std::vector<queued_table_hook>& list,
    const char* proc_name,
    uintptr_t new_proc,
    uintptr_t restore_addr,
    bool allow_restore) {
    std::lock_guard<std::recursive_mutex> reapply_lock(g_hook_reapply_mutex);
    bool removed = false;
    std::vector<uintptr_t> removed_installed;
    {
        std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
        const size_t before = list.size();
        for (const auto& e : list) {
            if (e.name == proc_name && (new_proc == 0 || e.new_proc == new_proc) && e.installed_proc != 0) {
                removed_installed.push_back(e.installed_proc);
            }
        }
        list.erase(
            std::remove_if(list.begin(), list.end(), [&](const queued_table_hook& e) {
                return e.name == proc_name && (new_proc == 0 || e.new_proc == new_proc);
            }),
            list.end());
        removed = (list.size() != before);
    }
    if (restore_addr != 0 && allow_restore) {
        bool restored = false;
        for (auto it = removed_installed.rbegin(); it != removed_installed.rend(); ++it) {
            if (restore_table_hook(proc_name, restore_addr, *it)) { restored = true; break; }
        }
        if (!restored && restore_table_hook(proc_name, restore_addr, new_proc)) restored = true;
        if (restored) removed = true;
    }
    return removed;
}

uint32_t __cdecl unhook(const char* proc_name, uintptr_t* old_proc_ptr, uintptr_t new_proc, uint32_t flags) {
#pragma comment(linker, "/EXPORT:?unhook@jass@warcraft3@base@@YAIPBDPAIII@Z=" __FUNCDNAME__)
    if (!proc_name || !*proc_name) return 0;
    uint32_t result = 0;
    const uintptr_t restore_addr = resolve_restore_addr(old_proc_ptr);

    if ((flags & 0x01u) && restore_addr != 0 && restore_table_hook(proc_name, restore_addr, new_proc)) result |= 0x01u;
    if ((flags & 0x02u) && remove_queued_table_hooks(g_async_hook_list, proc_name, new_proc, restore_addr, !(result & 0x01u))) result |= 0x02u;
    if (flags & 0x04u) {
        uintptr_t slot_addr = 0, saved_orig = restore_addr;
        {
            std::lock_guard<std::mutex> lock(g_hook_lists_mutex);
            auto it = g_reg_code_patches.find(proc_name);
            if (it != g_reg_code_patches.end()) {
                if (saved_orig == 0) saved_orig = it->second;
                g_reg_code_patches.erase(it);
            }
        }
        if (saved_orig != 0 && find_native_reg_patch_slot(proc_name, slot_addr) &&
            hook::replace_pointer(slot_addr, saved_orig) != 0) {
            result |= 0x04u;
        }
    }
    if ((flags & 0x08u) && remove_queued_table_hooks(g_sync_hook_list, proc_name, new_proc, restore_addr, !(result & (0x01u | 0x02u)))) result |= 0x08u;
    if (flags & 0x100u) {
        jass_srw_exclusive_guard lock(g_japi_func_srw);
        auto it = japi_function.find(proc_name);
        if (it != japi_function.end()) {
            it->second = (restore_addr != 0 && it->second.is_valid()) ? func_value(it->second, restore_addr) : func_value();
            sync_japi_func_index_exclusive();
            bump_jass_table_generation();
            result |= 0x100u;
        }
    }
    return result;
}

// ============================================================================
// 11. JASS Opcode Trampoline: trampoline_create, trampoline_create_code
// ============================================================================

static uintptr_t register_jass_code(uintptr_t op_buf) {
    static uintptr_t s_reg_code = []() -> uintptr_t {
        uintptr_t p = get_war3_searcher().search_string("config");
        if (!p) return 0;
        p = follow_nth_call(p + 4);
        p = p ? follow_nth_call(p, 1) : 0;
        p = p ? follow_nth_call(p) : 0;
        if (!p) return 0;
        uintptr_t v = *reinterpret_cast<uintptr_t*>(p + 0x8A);
        if (!v) return 0;
        p = convert_function(*reinterpret_cast<uintptr_t*>(v + 0x48) + 0x22);
        return p ? follow_nth_call(p, 1) : 0;
    }();
    jass_vm_t* vm = s_reg_code ? get_jass_vm() : nullptr;
    return vm ? reinterpret_cast<uintptr_t(__fastcall*)(jass_vm_t*, uintptr_t, uintptr_t)>(s_reg_code)(vm, 0, op_buf) : 0;
}

static uint32_t find_symbol_id(const char* name) {
    uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
    if (!vm || !name) return 0;
    uintptr_t st = *reinterpret_cast<uintptr_t*>(vm + 0x2858);
    if (!st) return 0;
    uintptr_t sym_tbl = *reinterpret_cast<uintptr_t*>(st + 8);
    if (!sym_tbl) return 0;
    uint32_t mask = *reinterpret_cast<uint32_t*>(sym_tbl + 0x34);
    if (mask == 0xFFFFFFFFu) return 0;
    uint32_t hash = detail::string_hash(name);
    uintptr_t buckets = *reinterpret_cast<uintptr_t*>(sym_tbl + 0x2C);
    if (!buckets) return 0;
    const uintptr_t bucketAddr = buckets + 12u * static_cast<uintptr_t>(hash & mask);
    uintptr_t node = *reinterpret_cast<uintptr_t*>(bucketAddr + 8u);
    uint32_t steps = 0u;
    while (wc3_common::IsValidTsHashNode(node, bucketAddr) && steps++ < 4096u) {
        if (*reinterpret_cast<uint32_t*>(node) == hash) {
            const char* s = *reinterpret_cast<const char**>(node + 0x14);
            if (s && std::strcmp(s, name) == 0) {
                return *reinterpret_cast<uint32_t*>(node + 0x18);
            }
        }
        node = *reinterpret_cast<uintptr_t*>(node + 8);
    }
    return 0;
}

static uint32_t intern_jass_symbol_127a(uintptr_t vm, const char* name) noexcept {
    if (!vm || !name || !*name) return 0;
    __try {
        uintptr_t st = *reinterpret_cast<uintptr_t*>(vm + 0x2858);
        if (!st || !*reinterpret_cast<uintptr_t*>(st + 8)) return 0;
        uintptr_t base = 0;
        if (!is_valid_127a_game_base(base)) return 0;
        return reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uint32_t, const char*)>(base + 0x7F1540u)(vm, 0u, name);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static uint32_t intern_or_find_jass_symbol(const char* name) {
    uint32_t sym = find_symbol_id(name);
    if (sym != 0) return sym;
    uintptr_t vm = reinterpret_cast<uintptr_t>(get_jass_vm());
    if (!vm) return 0;
    // Game.dll+0x7F1540 interns `name` into vm+0x2858->+8 (symbol table) via 0x7DEAF0,
    // then returns a runtime string handle ID (vm+0x2874), NOT the symbol table index!
    // Always discard its return value and re-query find_symbol_id(name).
    (void)intern_jass_symbol_127a(vm, name);
    return find_symbol_id(name);
}

static uint32_t __cdecl fake_is_unit_in_range_xy(uint32_t magic, uintptr_t* p1, uintptr_t* p2, uintptr_t* p3) {
    if (magic == 0x59445745u && p1 && p2 && p3) {
        return reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uintptr_t)>(*p1)(*p2, *p3);
    }
    uintptr_t real_iuir = g_real_is_unit_in_range_xy.load(std::memory_order_acquire);
    if (!real_iuir) return 0;
    return reinterpret_cast<uint32_t(__cdecl*)(uint32_t, uintptr_t*, uintptr_t*, uintptr_t*)>(real_iuir)(magic, p1, p2, p3);
}

static uint32_t __cdecl fake_kk_hook_code(uint32_t magic, uintptr_t* p1, uintptr_t* p2, uintptr_t* p3, uintptr_t* p4, uintptr_t* p5) {
    if (magic == 0x4B4B5745u && p1 && p2 && p3 && p4 && p5) {
        return reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t)>(*p1)(*p2, *p3, *p4, *p5);
    }
    return 0;
}

static void push_trampoline_imm_arg(std::vector<jass_op>& ops, uint32_t val) {
    ops.push_back({ 0, 4, 0xD0, 0x0C, val });
    ops.push_back({ 0, 0, 0xD0, 0x13, 0 });
}

static void push_trampoline_call_ret(std::vector<jass_op>& ops, uint32_t sym) {
    ops.push_back({ 0, 0, 0, 0x15, sym });
    ops.push_back({ 0, 0, 0, 0x0D, 0 });
    ops.push_back({ 0, 0, 0, 0x27, 0 });
}

uintptr_t __cdecl trampoline_create(uintptr_t callback, uintptr_t param1, uintptr_t param2) {
#pragma comment(linker, "/EXPORT:?trampoline_create@jass@warcraft3@base@@YAIIII@Z=" __FUNCDNAME__)
    if (!get_jass_vm()) return 0;
    uintptr_t ops_ptr = 0;
    {
        std::lock_guard<std::mutex> lock(g_trampoline_mutex);
        if (!g_trampoline_inited.load(std::memory_order_relaxed)) {
            uint32_t sym = intern_or_find_jass_symbol("IsUnitInRangeXY");
            if (sym == 0) return 0;
            const uintptr_t fake_iuir = reinterpret_cast<uintptr_t>(&fake_is_unit_in_range_xy);
            if (auto* tbl = get_native_function_hashtable()) {
                if (auto* node = find_native_func_node(tbl, "IsUnitInRangeXY")) {
                    if (node->func_address && node->func_address != fake_iuir) {
                        g_real_is_unit_in_range_xy.store(node->func_address, std::memory_order_release);
                    }
                }
            }
            uintptr_t real_iuir = 0;
            table_hook("IsUnitInRangeXY", &real_iuir, fake_iuir);
            if (real_iuir && real_iuir != fake_iuir) {
                g_real_is_unit_in_range_xy.store(real_iuir, std::memory_order_release);
            }
            g_is_unit_in_range_sym = sym;
            g_trampoline_inited.store(true, std::memory_order_release);
        }

        trampoline_key key{ callback, param1, param2 };
        auto& ops = g_trampoline_map[key];
        if (ops.empty()) {
            push_trampoline_imm_arg(ops, 0x59445745u);
            push_trampoline_imm_arg(ops, static_cast<uint32_t>(callback));
            push_trampoline_imm_arg(ops, static_cast<uint32_t>(param1));
            push_trampoline_imm_arg(ops, static_cast<uint32_t>(param2));
            push_trampoline_call_ret(ops, g_is_unit_in_range_sym);
        }
        ops_ptr = reinterpret_cast<uintptr_t>(ops.data());
    }
    return register_jass_code(ops_ptr);
}

static void ensure_trampoline_code_init_locked() {
    if ((g_kk_sym_ids[0] != 0 && g_kk_arg_sym != 0 && g_kk_arr_sym != 0) || !get_jass_vm()) return;
    struct KkSpec { const char* name; const char* def; };
    static constexpr KkSpec kSpecs[7] = {
        { "KKHookCodeInteger", "(IRRRRR)I" },
        { "KKHookCodeReal",    "(IRRRRR)R" },
        { "KKHookCodeBoolean", "(IRRRRR)B" },
        { "KKHookCodeString",  "(IRRRRR)S" },
        { "KKHookCodeHandle",  "(IRRRRR)Hhandle;" },
        { "KKHookCodeCode",    "(IRRRRR)C" },
        { "KKHookCodeVoid",    "(IRRRRR)V" },
    };
    hashtable::native_func_table* tbl = get_native_function_hashtable();
    const uintptr_t fake_kk = reinterpret_cast<uintptr_t>(&fake_kk_hook_code);
    for (const auto& sp : kSpecs) {
        if (!tbl || !find_native_func_node(tbl, sp.name)) queue_japi_native(fake_kk, sp.name, sp.def);
        create_string(sp.name);
    }
    for (int i = 0; i < 7; ++i) {
        g_kk_sym_ids[i] = intern_or_find_jass_symbol(kSpecs[i].name);
        uintptr_t dummy = 0;
        table_hook(kSpecs[i].name, &dummy, fake_kk);
    }
    if (g_kk_arg_sym == 0) g_kk_arg_sym = intern_or_find_jass_symbol("__yd_code_arg");
    if (g_kk_arr_sym == 0) g_kk_arr_sym = intern_or_find_jass_symbol("__yd_code_arr");
}

static uintptr_t trampoline_create_code_impl(
    uintptr_t callback,
    uintptr_t param1,
    uintptr_t param2,
    uint32_t return_type,
    const uint32_t* params_ptr,
    size_t param_count) {
    if (!get_jass_vm()) return 0;
    std::lock_guard<std::mutex> lock(g_trampoline_mutex);
    ensure_trampoline_code_init_locked();

    uint32_t sym = g_kk_sym_ids[6];
    switch (return_type) {
    case 4: case 'I': sym = g_kk_sym_ids[0]; break;
    case 5: case 'R': sym = g_kk_sym_ids[1]; break;
    case 8: case 'B': sym = g_kk_sym_ids[2]; break;
    case 6: case 'S': sym = g_kk_sym_ids[3]; break;
    case 7: case 'H': sym = g_kk_sym_ids[4]; break;
    case 3: case 'C': sym = g_kk_sym_ids[5]; break;
    default: break;
    }
    if (sym == 0) return 0;

    std::vector<uint32_t> params;
    if (params_ptr && param_count > 0) {
        const size_t clamped = (std::min)(param_count, static_cast<size_t>(127));
        params.assign(params_ptr, params_ptr + clamped);
    }
    if (!params.empty() && (g_kk_arg_sym == 0 || g_kk_arr_sym == 0)) return 0;

    trampoline_code_key key{ callback, param1, param2, return_type, params };
    auto& ops = g_trampoline_code_map[key];
    if (!ops.empty()) return reinterpret_cast<uintptr_t>(ops.data());

    const uint32_t imm_args[5] = {
        0x4B4B5745u,
        static_cast<uint32_t>(callback),
        static_cast<uint32_t>(param1),
        static_cast<uint32_t>(param2),
        return_type
    };
    for (uint32_t v : imm_args) push_trampoline_imm_arg(ops, v);
    if (!params.empty()) {
        const size_t count = params.size();
        const uint32_t arg_sym = g_kk_arg_sym;
        const uint32_t arr_sym = g_kk_arr_sym;
        ops.push_back({ 0, 0, 0x09, 0x05, arr_sym });
        for (size_t i = 0; i < count; ++i) {
            const uint32_t slot = static_cast<uint32_t>(i * 2);
            const uint8_t cur_rem = static_cast<uint8_t>(count - i);
            ops.insert(ops.end(), {
                { 0, 4, 0xD0, 0x0C, params[i] },
                { 0, 4, 0xD2, 0x0C, slot },
                { 0, 0xD0, 0xD2, 0x12, arr_sym },
                { 0, cur_rem, 0x04, 0x08, arg_sym },
                { 0, 4, 0xD0, 0x0E, arg_sym },
                { 0, 4, 0xD2, 0x0C, slot + 1u },
                { 0, 0xD0, 0xD2, 0x12, arr_sym },
            });
        }
        ops.insert(ops.end(), { { 0, 9, 0xD0, 0x0E, arr_sym }, { 0, 0, 0xD0, 0x13, 0 } });
    } else {
        push_trampoline_imm_arg(ops, 0);
    }
    push_trampoline_call_ret(ops, sym);
    return reinterpret_cast<uintptr_t>(ops.data());
}

uintptr_t __cdecl trampoline_create_code(
    uintptr_t callback,
    uintptr_t param1,
    uintptr_t param2,
    uint32_t return_type,
    const std::vector<uint32_t>& params) {
#pragma comment(linker, "/EXPORT:?trampoline_create_code@jass@warcraft3@base@@YAIIIIIABV?$vector@IV?$allocator@I@std@@@std@@@Z=" __FUNCDNAME__)
    return trampoline_create_code_impl(callback, param1, param2, return_type, params.data(), params.size());
}

} // namespace jass

// ============================================================================
// 12. Virtual MPQ Subsystem: base::warcraft3::virtual_mpq
// ============================================================================

namespace virtual_mpq {

using watch_cb = std::function<bool(const std::string&, const void**, uint32_t*, uint32_t)>;
using map_load_cb = std::function<bool(const std::string&, const void**, uint32_t*, uint32_t)>;
using map_has_cb = std::function<bool(const std::string&)>;
using event_cb = std::function<void(const std::string&, const std::string&)>;

struct transparent_string_less {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept {
        return a < b;
    }
};

struct mounted_dir_entry {
    std::filesystem::path dir;
    bool dir_valid = false;
    bool index_complete = false;
    bool watched = false;
    std::vector<std::string> sorted_lower_rel_files;

    mounted_dir_entry() = default;
    mounted_dir_entry(const mounted_dir_entry&) = delete;
    mounted_dir_entry& operator=(const mounted_dir_entry&) = delete;
    mounted_dir_entry(mounted_dir_entry&&) noexcept = default;
    mounted_dir_entry& operator=(mounted_dir_entry&&) noexcept = default;
};

static std::recursive_mutex g_vmpq_mutex;
static SRWLOCK g_map_mpq_srw = SRWLOCK_INIT;
static SRWLOCK g_mpq_index_srw = SRWLOCK_INIT;
static SRWLOCK g_vmpq_rcu_srw = SRWLOCK_INIT;
static std::vector<std::filesystem::path> g_mpq_paths[16];
static std::vector<mounted_dir_entry> g_mounted_dirs;
using watch_map_t = std::map<std::string, watch_cb, transparent_string_less>;
static watch_map_t g_watch_map;
static watch_map_t g_force_watch_map;
static std::vector<map_load_cb> g_map_load_list;
static std::vector<map_has_cb> g_map_has_list;
static std::vector<event_cb> g_event_list;
// Immutable copy-on-write snapshots eliminating g_vmpq_mutex & vector/std::function deep-copies on SFile* hot paths.
static std::shared_ptr<const watch_map_t> g_watch_snapshot;
static std::shared_ptr<const watch_map_t> g_force_watch_snapshot;
static std::shared_ptr<const std::vector<map_load_cb>> g_map_load_snapshot;
static std::shared_ptr<const std::vector<map_has_cb>> g_map_has_snapshot;

static std::atomic<uint32_t> g_mpq_paths_count{ 0 };
// Background FindFirstChangeNotificationW watcher (0 hot-path syscalls, 0 ms dynamic-asset delay).
// autoJoinOnDestroy=false prevents DllMain loader-lock deadlock; close_path stops & joins cleanly when empty.
static ydbase_vmpq_throttle::VirtualMpqDirWatcher g_mpq_watcher{ false };
static std::atomic<uint64_t> g_mpq_indexed_epoch{ 0 };

static void request_watcher_stop_on_detach() noexcept {
    g_mpq_watcher.RequestStopNoWait();
}
static std::atomic<uint32_t> g_watch_count{ 0 };
static std::atomic<uint32_t> g_force_watch_count{ 0 };
static std::atomic<uint32_t> g_map_load_count{ 0 };
static std::atomic<uint32_t> g_map_has_count{ 0 };
static std::atomic<bool> g_has_active_map_mpq{ false };

static std::atomic<uintptr_t> g_storm_alloc{ 0 };
static std::atomic<uintptr_t> g_storm_free{ 0 };
static std::atomic<uintptr_t> g_storm_close_archive{ 0 };
static std::atomic<uintptr_t> g_storm_open_archive{ 0 };
static std::atomic<uintptr_t> g_storm_open_file{ 0 };
static std::atomic<uintptr_t> g_storm_load_file{ 0 };
static std::atomic<uintptr_t> g_storm_unload_file{ 0 };
static std::atomic<uintptr_t> g_storm_load_file_ex{ 0 };
static std::atomic<uintptr_t> g_storm_has_file{ 0 };
static std::atomic<uintptr_t> g_storm_has_file_ex{ 0 };
static std::atomic<uintptr_t> g_storm_open_path_as_archive{ 0 };

static HANDLE g_map_mpq_handle = nullptr;
static HANDLE g_map_mpq_name_owner = nullptr;
static HANDLE g_patch_mpq_handle = nullptr;
static std::string g_map_mpq_name;
static std::map<HANDLE, std::string> g_path_archive_map;
static bool g_virtual_mpq_inited = false;

using srw_shared_guard = win::srw_shared_guard;
using srw_exclusive_guard = win::srw_exclusive_guard;

static std::string to_lower_copy(const std::string& s) {
    return wc3_common::ToLowerAscii(s);
}

static bool is_possible_font_filename(const char* filename) noexcept {
    if (!filename) return false;
    const size_t len = std::strlen(filename);
    if (len < 5) return false;
    const char* ext = filename + len - 4;
    if (ext[0] != '.') return false;
    const unsigned char c1 = static_cast<unsigned char>(ext[1] | 0x20);
    const unsigned char c2 = static_cast<unsigned char>(ext[2] | 0x20);
    const unsigned char c3 = static_cast<unsigned char>(ext[3] | 0x20);
    return (c1 == 't' && c2 == 't' && (c3 == 'f' || c3 == 'c')) ||
           (c1 == 'o' && c2 == 't' && c3 == 'f') ||
           (c1 == 'f' && c2 == 'o' && c3 == 'n');
}

static bool normalize_ascii_lower_rel_key(const char* filename, char* out_buf, size_t out_cap, size_t& out_len) noexcept {
    out_len = 0;
    if (!filename || !out_buf || out_cap == 0) return false;
    const char* p = filename;
    while (*p == '\\' || *p == '/') ++p;
    if (*p == '\0') return false;
    size_t len = 0;
    bool prev_sep = false;
    for (; *p; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c >= 0x80u || c == ':') return false;
        char ch = static_cast<char>(c);
        if (ch == '/') ch = '\\';
        if (ch == '\\') {
            if (prev_sep) return false;
            prev_sep = true;
        } else {
            if (ch == '.' && (prev_sep || len == 0)) {
                const char next = p[1];
                if (next == '.' || next == '\\' || next == '/' || next == '\0') return false;
            }
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            prev_sep = false;
        }
        if (len + 1 >= out_cap) return false;
        out_buf[len++] = ch;
    }
    if (len == 0 || prev_sep) return false;
    out_buf[len] = '\0';
    out_len = len;
    return true;
}

static bool to_lower_stack_key(const char* filename, char* out_buf, size_t out_cap, size_t& out_len) noexcept {
    out_len = 0;
    if (!filename || !out_buf || out_cap == 0) return false;
    size_t len = 0;
    for (const char* p = filename; *p; ++p) {
        if (len + 1 >= out_cap) return false;
        out_buf[len++] = static_cast<char>(wc3_common::FoldLowerAscii(static_cast<unsigned char>(*p)));
    }
    out_buf[len] = '\0';
    out_len = len;
    return true;
}

static bool is_clean_dir_attr(DWORD attr) noexcept {
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

static bool is_clean_file_attr(DWORD attr) noexcept {
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
}

static void ensure_trailing_backslash(std::wstring& path) {
    if (!path.empty() && path.back() != L'\\' && path.back() != L'/') path.push_back(L'\\');
}

struct scoped_win_handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~scoped_win_handle() noexcept { if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h); }
    scoped_win_handle(const scoped_win_handle&) = delete;
    scoped_win_handle& operator=(const scoped_win_handle&) = delete;
};

static void rebuild_mounted_dir_entry_locked(mounted_dir_entry& entry) noexcept {
    static constexpr size_t kMaxIndexedFiles = 131072u;
    static constexpr size_t kMaxIndexDepth = 16u;

    entry.sorted_lower_rel_files.clear();
    entry.dir_valid = false;
    entry.index_complete = false;

    const std::wstring& root_w = entry.dir.native();
    if (root_w.empty() || !is_clean_dir_attr(GetFileAttributesW(root_w.c_str()))) return;

    entry.dir_valid = true;
    if (!entry.watched) return;

    try {
        struct scan_frame { std::wstring abs_dir; std::string rel_prefix; size_t depth; };
        std::vector<scan_frame> stack;
        stack.push_back({ root_w, {}, 0u });
        bool overflowed = false;

        while (!stack.empty() && !overflowed) {
            scan_frame cur = std::move(stack.back());
            stack.pop_back();

            std::wstring pattern = cur.abs_dir;
            ensure_trailing_backslash(pattern);
            pattern.push_back(L'*');

            WIN32_FIND_DATAW ffd{};
            HANDLE hFind = FindFirstFileW(pattern.c_str(), &ffd);
            if (hFind == INVALID_HANDLE_VALUE) continue;
            do {
                const wchar_t* name = ffd.cFileName;
                if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) continue;
                if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
                const size_t wlen = std::wcslen(name);
                std::string narrow_name = wc3_common::WideToUtf8(std::wstring_view(name, wlen));
                if (narrow_name.empty() && wlen > 0) { overflowed = true; break; }
                wc3_common::ToLowerAsciiInPlace(narrow_name);
                std::string rel_item = cur.rel_prefix.empty() ? std::move(narrow_name) : (cur.rel_prefix + "\\" + narrow_name);

                if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    if (cur.depth + 1u >= kMaxIndexDepth) { overflowed = true; break; }
                    std::wstring child_abs = cur.abs_dir;
                    ensure_trailing_backslash(child_abs);
                    child_abs.append(name, wlen);
                    stack.push_back({ std::move(child_abs), std::move(rel_item), cur.depth + 1u });
                } else {
                    if (entry.sorted_lower_rel_files.size() >= kMaxIndexedFiles) { overflowed = true; break; }
                    entry.sorted_lower_rel_files.push_back(std::move(rel_item));
                }
            } while (FindNextFileW(hFind, &ffd));
            FindClose(hFind);
        }

        if (overflowed) {
            entry.sorted_lower_rel_files.clear();
            entry.index_complete = false;
        } else {
            auto& files = entry.sorted_lower_rel_files;
            std::sort(files.begin(), files.end());
            files.erase(std::unique(files.begin(), files.end()), files.end());
            entry.index_complete = true;
        }
    } catch (...) {
        entry.sorted_lower_rel_files.clear();
        entry.index_complete = false;
    }
}

static void sync_mounted_dir_index_locked() {
    std::vector<std::filesystem::path> desired_paths;
    std::vector<std::wstring> desired_wide;
    for (int pri = 15; pri >= 0; --pri) {
        for (const auto& dir : g_mpq_paths[pri]) {
            desired_paths.push_back(dir);
            desired_wide.push_back(dir.native());
        }
    }
    const uint32_t total = static_cast<uint32_t>(desired_paths.size());

    std::vector<bool> watched_flags;
    g_mpq_watcher.SetDirectories(desired_wide, &watched_flags);

    std::vector<mounted_dir_entry> rebuilt;
    rebuilt.reserve(total);
    {
        srw_exclusive_guard guard(g_mpq_index_srw);
        const uint64_t epoch_before_scan = g_mpq_watcher.DirtyEpoch();
        const bool was_epoch_dirty = (g_mpq_indexed_epoch.load(std::memory_order_acquire) != epoch_before_scan);
        const uint64_t dirty_mask = g_mpq_watcher.ConsumeDirtyMask();
        const bool rescan_all = was_epoch_dirty || ((dirty_mask & ydbase_vmpq_throttle::VirtualMpqDirWatcher::kDirtyAllMask) != 0ull);

        for (size_t i = 0; i < desired_paths.size(); ++i) {
            const auto& dir = desired_paths[i];
            const bool is_watched = (i < watched_flags.size()) ? watched_flags[i] : false;
            const bool bit_dirty = (i < 63u) && ((dirty_mask & (1ull << i)) != 0ull);
            mounted_dir_entry next_entry;
            bool need_rebuild = true;
            for (auto& existing : g_mounted_dirs) {
                if (!existing.dir.empty() && (existing.dir == dir || path::equal(existing.dir, dir))) {
                    next_entry = std::move(existing);
                    existing.dir.clear();
                    need_rebuild = rescan_all || bit_dirty || (next_entry.watched != is_watched) || !next_entry.dir_valid;
                    break;
                }
            }
            if (next_entry.dir.empty()) next_entry.dir = dir;
            next_entry.watched = is_watched;
            if (need_rebuild) rebuild_mounted_dir_entry_locked(next_entry);
            rebuilt.push_back(std::move(next_entry));
        }
        g_mounted_dirs = std::move(rebuilt);
        g_mpq_indexed_epoch.store(total == 0u ? 0ull : epoch_before_scan, std::memory_order_release);
    }
    g_mpq_paths_count.store(total, std::memory_order_release);
}

static bool collect_candidate_mpq_dirs(const char* filename, std::vector<std::filesystem::path>& out_dirs) {
    out_dirs.clear();
    if (!filename || g_mpq_paths_count.load(std::memory_order_acquire) == 0u) return false;

    char norm_buf[512];
    size_t norm_len = 0;
    const bool can_use_index = normalize_ascii_lower_rel_key(filename, norm_buf, sizeof(norm_buf), norm_len);
    const std::string_view norm_key(norm_buf, norm_len);

    auto filter_entries = [&](const std::vector<mounted_dir_entry>& entries) {
        out_dirs.clear();
        for (const auto& entry : entries) {
            if (!entry.dir_valid) continue;
            if (entry.index_complete && entry.watched) {
                if (entry.sorted_lower_rel_files.empty()) continue;
                if (can_use_index) {
                    const auto& files = entry.sorted_lower_rel_files;
                    auto it = std::lower_bound(files.begin(), files.end(), norm_key,
                        [](const std::string& elem, std::string_view key) noexcept { return std::string_view(elem) < key; });
                    if (it != files.end() && std::string_view(*it) == norm_key) out_dirs.push_back(entry.dir);
                    continue;
                }
            }
            out_dirs.push_back(entry.dir);
        }
    };

    bool need_refresh = (g_mpq_watcher.DirtyEpoch() != g_mpq_indexed_epoch.load(std::memory_order_acquire));
    if (!need_refresh) {
        srw_shared_guard guard(g_mpq_index_srw);
        if (g_mpq_watcher.DirtyEpoch() != g_mpq_indexed_epoch.load(std::memory_order_acquire)) need_refresh = true;
        else filter_entries(g_mounted_dirs);
    }

    if (need_refresh) {
        srw_exclusive_guard guard(g_mpq_index_srw);
        for (int pass = 0; pass < 2; ++pass) {
            const uint64_t target_epoch = g_mpq_watcher.DirtyEpoch();
            if (g_mpq_indexed_epoch.load(std::memory_order_acquire) == target_epoch) break;
            const uint64_t dirty_mask = g_mpq_watcher.ConsumeDirtyMask();
            const bool rescan_all = (dirty_mask == 0ull) ||
                ((dirty_mask & ydbase_vmpq_throttle::VirtualMpqDirWatcher::kDirtyAllMask) != 0ull);
            for (size_t i = 0; i < g_mounted_dirs.size(); ++i) {
                auto& entry = g_mounted_dirs[i];
                const bool is_watched = g_mpq_watcher.IsDirWatched(i);
                const bool bit_dirty = (i < 63u) && ((dirty_mask & (1ull << i)) != 0ull);
                if (rescan_all || bit_dirty || !entry.dir_valid || entry.watched != is_watched) {
                    entry.watched = is_watched;
                    rebuild_mounted_dir_entry_locked(entry);
                }
            }
            g_mpq_indexed_epoch.store(target_epoch, std::memory_order_release);
        }
        filter_entries(g_mounted_dirs);
    }
    return !out_dirs.empty();
}

static std::filesystem::path narrow_to_path(const std::string& s) noexcept {
    if (s.empty()) return {};
    try {
        std::wstring w = wc3_common::Utf8OrAcpToWide(s);
        if (!w.empty()) return std::filesystem::path(std::move(w));
        std::wstring fallback(s.size(), L'\0');
        for (size_t i = 0; i < s.size(); ++i) fallback[i] = static_cast<wchar_t>(static_cast<unsigned char>(s[i]));
        return std::filesystem::path(std::move(fallback));
    } catch (...) {
        return {};
    }
}

static uintptr_t resolve_storm_fn(std::atomic<uintptr_t>& slot, WORD ord) noexcept {
    uintptr_t fn = slot.load(std::memory_order_acquire);
    if (!fn) {
        if (HMODULE hStorm = GetModuleHandleW(L"Storm.dll")) {
            fn = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(ord)));
            if (fn) slot.store(fn, std::memory_order_release);
        }
    }
    return fn;
}

void* __cdecl storm_alloc(uint32_t n) {
#pragma comment(linker, "/EXPORT:?storm_alloc@virtual_mpq@warcraft3@base@@YAPAXI@Z=" __FUNCDNAME__)
    const uintptr_t alloc_fn = resolve_storm_fn(g_storm_alloc, 401);
    return alloc_fn ? reinterpret_cast<void*(__stdcall*)(uint32_t, const char*, uint32_t, uint32_t)>(alloc_fn)(n, "", 0xFE8, 0) : nullptr;
}

static void storm_free(void* ptr) {
    if (!ptr) return;
    if (const uintptr_t free_fn = resolve_storm_fn(g_storm_free, 403)) {
        reinterpret_cast<BOOL(__stdcall*)(void*, const char*, int, uint32_t)>(free_fn)(ptr, "", 0, 0);
    }
}

static void fire_event(const std::string& name, const std::string& info) {
    std::vector<event_cb> cbs;
    {
        std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
        cbs = g_event_list;
    }
    for (auto& cb : cbs) {
        if (cb) cb(name, info);
    }
}

static bool normalize_local_rel_path(const std::string& filename, std::filesystem::path& out_rel) {
    if (filename.empty() || filename.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start < filename.size() && (filename[start] == '\\' || filename[start] == '/')) {
        ++start;
    }
    if (start >= filename.size()) return false;
    std::filesystem::path rel = narrow_to_path(filename.substr(start)).lexically_normal();
    if (rel.empty() || rel.has_root_name() || rel.has_root_directory()) return false;
    for (const auto& comp : rel) {
        const std::wstring& s = comp.native();
        if (s == L".." || s.find(L':') != std::wstring::npos) {
            return false;
        }
    }
    out_rel = std::move(rel);
    return true;
}

static bool verify_no_reparse_segments(const std::filesystem::path& dir, const std::filesystem::path& rel) noexcept {
    if (!is_clean_dir_attr(GetFileAttributesW(dir.c_str()))) return false;
    try {
        std::filesystem::path cur = dir;
        for (const auto& comp : rel.parent_path()) {
            const std::wstring& s = comp.native();
            if (s.empty() || s == L".") continue;
            cur /= comp;
            if (!is_clean_dir_attr(GetFileAttributesW(cur.c_str()))) return false;
        }
    } catch (...) {
        return false;
    }
    return true;
}

static std::wstring get_final_path_by_handle(HANDLE h) {
    wchar_t stackBuf[512]{};
    DWORD written = GetFinalPathNameByHandleW(h, stackBuf, static_cast<DWORD>(_countof(stackBuf)), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (written > 0u && written < _countof(stackBuf)) {
        return std::wstring(stackBuf, written);
    }
    if (written == 0u || written > 32768u) return {};
    std::wstring out(written, L'\0');
    DWORD written2 = GetFinalPathNameByHandleW(h, out.data(), written, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (written2 == 0u || written2 >= written) return {};
    out.resize(written2);
    return out;
}

static bool verify_handle_within_dir(HANDLE hFile, const std::filesystem::path& dir) noexcept {
    scoped_win_handle hDir{ CreateFileW(
        dir.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr) };
    if (hDir.h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION dir_info{};
    if (!GetFileInformationByHandle(hDir.h, &dir_info) || !is_clean_dir_attr(dir_info.dwFileAttributes)) {
        return false;
    }
    try {
        std::wstring dir_final = get_final_path_by_handle(hDir.h);
        std::wstring file_final = get_final_path_by_handle(hFile);
        if (!dir_final.empty() && !file_final.empty()) {
            ensure_trailing_backslash(dir_final);
            if (file_final.size() <= dir_final.size() ||
                _wcsnicmp(file_final.c_str(), dir_final.c_str(), dir_final.size()) != 0) {
                return false;
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

static std::filesystem::path find_local_file_in_dirs(const std::string& filename, const std::vector<std::filesystem::path>& dirs) {
    std::filesystem::path rel;
    if (dirs.empty() || !normalize_local_rel_path(filename, rel)) return {};
    for (const auto& dir : dirs) {
        if (!verify_no_reparse_segments(dir, rel)) continue;
        std::filesystem::path full = dir / rel;
        if (is_clean_file_attr(GetFileAttributesW(full.c_str()))) return full;
    }
    return {};
}

static std::string safe_path_to_narrow(const std::filesystem::path& p, UINT codePage = CP_ACP) noexcept {
    const std::wstring& w = p.native();
    if (w.empty()) return {};
    if (codePage == CP_ACP) {
        wchar_t shortBuf[MAX_PATH] = {};
        DWORD shortLen = GetShortPathNameW(w.c_str(), shortBuf, MAX_PATH);
        if (shortLen > 0 && shortLen < MAX_PATH) {
            BOOL usedDefault = FALSE;
            int alen = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, shortBuf, static_cast<int>(shortLen), nullptr, 0, nullptr, &usedDefault);
            if (alen > 0 && !usedDefault) {
                std::string res(static_cast<size_t>(alen), '\0');
                WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, shortBuf, static_cast<int>(shortLen), res.data(), alen, nullptr, nullptr);
                return res;
            }
        }
    }
    return wc3_common::WideToMultiByte(codePage, w);
}

static bool try_local_load_in_dirs(
    const char* filename,
    const std::vector<std::filesystem::path>& dirs,
    const void** pbuf,
    uint32_t* psize,
    uint32_t reserve_size) {
    std::filesystem::path rel;
    if (!filename || dirs.empty() || !normalize_local_rel_path(std::string(filename), rel)) return false;
    for (const auto& dir : dirs) {
        if (!verify_no_reparse_segments(dir, rel)) continue;
        std::filesystem::path full = dir / rel;
        scoped_win_handle hFile{ CreateFileW(
            full.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr) };
        if (hFile.h == INVALID_HANDLE_VALUE) continue;

        BY_HANDLE_FILE_INFORMATION info{};
        const bool handle_valid =
            GetFileType(hFile.h) == FILE_TYPE_DISK &&
            GetFileInformationByHandle(hFile.h, &info) &&
            is_clean_file_attr(info.dwFileAttributes) &&
            verify_handle_within_dir(hFile.h, dir);
        if (!handle_valid) continue;

        const uint64_t file_size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | static_cast<uint64_t>(info.nFileSizeLow);
        const uint64_t total_alloc = file_size + static_cast<uint64_t>(reserve_size);
        if (file_size > 0x7FFFFFFFull || total_alloc > 0x7FFFFFFFull) return false;
        const uint32_t sz = static_cast<uint32_t>(file_size);

        void* mem = storm_alloc(static_cast<uint32_t>(total_alloc));
        if (!mem) return false;

        uint32_t total_read = 0;
        while (total_read < sz) {
            DWORD chunk = 0;
            if (!ReadFile(hFile.h, static_cast<uint8_t*>(mem) + total_read, sz - total_read, &chunk, nullptr) || chunk == 0) {
                storm_free(mem);
                return false;
            }
            total_read += chunk;
        }
        if (reserve_size > 0) std::memset(static_cast<uint8_t*>(mem) + sz, 0, reserve_size);
        if (pbuf) *pbuf = mem;
        if (psize) *psize = sz;
        return true;
    }
    return false;
}

static bool has_file_in_active_map_mpq(const char* filename) noexcept {
    if (!filename || !g_has_active_map_mpq.load(std::memory_order_acquire)) return false;
    if (is_possible_font_filename(filename) && BuiltInFontRuntime::IsKnownDefaultWc3Font(filename)) return false;
    const uintptr_t has_ex_fn = g_storm_has_file_ex.load(std::memory_order_acquire);
    if (!has_ex_fn) return false;
    srw_shared_guard guard(g_map_mpq_srw);
    if (!g_map_mpq_handle) return false;
    return reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, uint32_t)>(has_ex_fn)(g_map_mpq_handle, filename, 0) != FALSE;
}

static bool dispatch_load_file(const char* filename, const void** pbuf, uint32_t* psize, uint32_t reserve_size, OVERLAPPED* lpOverlapped) {
    if (!filename || !pbuf) return false;

    const bool has_map_load = (g_map_load_count.load(std::memory_order_acquire) != 0u);
    const bool has_force = (g_force_watch_count.load(std::memory_order_acquire) != 0u);
    const bool has_watch = (g_watch_count.load(std::memory_order_acquire) != 0u);
    const bool has_paths = (g_mpq_paths_count.load(std::memory_order_acquire) != 0u);
    const bool maybe_font = is_possible_font_filename(filename);

    if (!has_map_load && !has_force && !has_watch && !has_paths && !maybe_font) {
        return false;
    }

    bool loaded = false;
    std::shared_ptr<const std::vector<map_load_cb>> map_load_snap;
    std::shared_ptr<const watch_map_t> force_snap;
    std::shared_ptr<const watch_map_t> watch_snap;
    const watch_cb* force_cb = nullptr;
    const watch_cb* normal_cb = nullptr;
    std::string fname;
    bool fname_ready = false;
    auto ensure_fname = [&]() -> const std::string& {
        if (!fname_ready) {
            fname = to_lower_copy(std::string(filename));
            fname_ready = true;
        }
        return fname;
    };

    if (has_map_load || has_force || has_watch) {
        {
            srw_shared_guard rcu_guard(g_vmpq_rcu_srw);
            if (has_map_load) map_load_snap = g_map_load_snapshot;
            if (has_force) force_snap = g_force_watch_snapshot;
            if (has_watch) watch_snap = g_watch_snapshot;
        }
        if ((force_snap && !force_snap->empty()) || (watch_snap && !watch_snap->empty())) {
            char lower_buf[512];
            size_t lower_len = 0;
            const bool stack_ok = to_lower_stack_key(filename, lower_buf, sizeof(lower_buf), lower_len);
            std::string_view lower_sv = stack_ok ? std::string_view(lower_buf, lower_len) : std::string_view(ensure_fname());
            auto lookup_watch = [](const std::shared_ptr<const watch_map_t>& snap, std::string_view key) noexcept -> const watch_cb* {
                if (!snap || snap->empty()) return nullptr;
                auto it = snap->find(key);
                return (it != snap->end()) ? &it->second : nullptr;
            };
            force_cb = lookup_watch(force_snap, lower_sv);
            normal_cb = lookup_watch(watch_snap, lower_sv);
        }
    }

    if (map_load_snap && !map_load_snap->empty()) {
        const std::string& lower_name = ensure_fname();
        for (const auto& cb : *map_load_snap) {
            if (cb && cb(lower_name, pbuf, psize, reserve_size)) { loaded = true; break; }
        }
    }
    if (!loaded && force_cb && *force_cb) {
        loaded = (*force_cb)(ensure_fname(), pbuf, psize, reserve_size);
    }

    if (!loaded) {
        std::vector<std::filesystem::path> cand_dirs;
        const bool has_local_cand = has_paths && collect_candidate_mpq_dirs(filename, cand_dirs);
        const bool is_font_target = maybe_font && BuiltInFontRuntime::IsBuiltInFontTarget(filename);
        const bool has_normal_cb = (normal_cb && *normal_cb);
        if (has_normal_cb || has_local_cand || is_font_target) {
            if (has_file_in_active_map_mpq(filename)) return false;
            if (has_normal_cb) loaded = (*normal_cb)(ensure_fname(), pbuf, psize, reserve_size);
            if (!loaded && has_local_cand) loaded = try_local_load_in_dirs(filename, cand_dirs, pbuf, psize, reserve_size);
            if (!loaded && is_font_target) {
                loaded = BuiltInFontRuntime::TryLoadLocalDiskFont(filename, pbuf, psize, reserve_size, &storm_alloc, &storm_free) ||
                         (BuiltInFontRuntime::IsKnownDefaultWc3Font(filename) &&
                          BuiltInFontRuntime::TryLoadFont(filename, pbuf, psize, reserve_size, &storm_alloc));
            }
        }
    }

    if (loaded) {
        if (lpOverlapped && lpOverlapped->hEvent) SetEvent(lpOverlapped->hEvent);
        return true;
    }
    return false;
}

static bool dispatch_has_file(const char* filename) {
    if (!filename) return false;
    const bool has_map_has = (g_map_has_count.load(std::memory_order_acquire) != 0u);
    const bool has_paths = (g_mpq_paths_count.load(std::memory_order_acquire) != 0u);
    const bool maybe_font = is_possible_font_filename(filename);

    if (!has_map_has && !has_paths && !maybe_font) {
        return false;
    }

    if (has_map_has) {
        std::shared_ptr<const std::vector<map_has_cb>> map_has_snap;
        {
            srw_shared_guard rcu_guard(g_vmpq_rcu_srw);
            map_has_snap = g_map_has_snapshot;
        }
        if (map_has_snap && !map_has_snap->empty()) {
            std::string orig_name(filename);
            for (const auto& cb : *map_has_snap) {
                if (cb && cb(orig_name)) return true;
            }
        }
    }
    if (has_paths) {
        std::vector<std::filesystem::path> cand_dirs;
        if (collect_candidate_mpq_dirs(filename, cand_dirs)) {
            if (!find_local_file_in_dirs(std::string(filename), cand_dirs).empty()) {
                return true;
            }
        }
    }
    if (maybe_font) {
        if (BuiltInFontRuntime::IsBuiltInFontTarget(filename) && BuiltInFontRuntime::HasLocalDiskFont(filename)) return true;
        return BuiltInFontRuntime::HasFont(filename);
    }
    return false;
}

static std::atomic<uint32_t> g_crash_map_seq{0};
static char g_crash_active_map_path[1024] = {};

static void publish_crash_active_map_path(const char* utf8Path) noexcept {
    g_crash_map_seq.fetch_add(1u, std::memory_order_acq_rel);
    std::atomic_thread_fence(std::memory_order_release);
    if (utf8Path && *utf8Path) {
        size_t len = std::strlen(utf8Path);
        if (len >= sizeof(g_crash_active_map_path)) len = sizeof(g_crash_active_map_path) - 1;
        std::memcpy(g_crash_active_map_path, utf8Path, len);
        g_crash_active_map_path[len] = '\0';
    } else {
        g_crash_active_map_path[0] = '\0';
    }
    g_crash_map_seq.fetch_add(1u, std::memory_order_release);
}

static std::string resolve_canonical_map_info(const std::string& raw_name) {
    std::error_code ec;
    auto p = narrow_to_path(raw_name);
    auto canon = p.empty() ? std::filesystem::path{} : std::filesystem::canonical(p, ec);
    return (p.empty() || ec) ? raw_name : safe_path_to_narrow(canon, CP_UTF8);
}

static BOOL __stdcall fake_SFileCloseArchive(HANDLE hMpq) {
    std::string event_name, event_info, raw_map_name;
    try {
        {
            std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
            if (hMpq && hMpq == g_map_mpq_name_owner) {
                raw_map_name = std::move(g_map_mpq_name);
                g_map_mpq_name.clear();
                g_map_mpq_name_owner = nullptr;
                publish_crash_active_map_path(nullptr);
            } else if (hMpq && hMpq == g_patch_mpq_handle) {
                g_patch_mpq_handle = nullptr;
            } else if (hMpq) {
                if (auto it = g_path_archive_map.find(hMpq); it != g_path_archive_map.end()) {
                    event_name = "close path";
                    event_info = it->second;
                    g_path_archive_map.erase(it);
                }
            }
        }
        if (!raw_map_name.empty()) {
            event_name = "close map";
            event_info = resolve_canonical_map_info(raw_map_name);
        }
    } catch (...) {}

    BOOL close_ret = FALSE;
    const uintptr_t close_fn = g_storm_close_archive.load(std::memory_order_acquire);
    bool closed_under_srw = false;
    {
        srw_exclusive_guard guard(g_map_mpq_srw);
        if (hMpq && hMpq == g_map_mpq_handle) {
            g_map_mpq_handle = nullptr;
            g_has_active_map_mpq.store(false, std::memory_order_release);
            closed_under_srw = true;
            if (close_fn) close_ret = reinterpret_cast<BOOL(__stdcall*)(HANDLE)>(close_fn)(hMpq);
        }
    }
    if (!closed_under_srw && close_fn) close_ret = reinterpret_cast<BOOL(__stdcall*)(HANDLE)>(close_fn)(hMpq);
    try { if (!event_name.empty()) fire_event(event_name, event_info); } catch (...) {}
    return close_ret;
}

static BOOL __stdcall fake_SFileOpenArchive(const char* szMpqName, DWORD dwPriority, DWORD dwFlags, HANDLE* phMpq) {
    const uintptr_t open_fn = g_storm_open_archive.load(std::memory_order_acquire);
    if (!open_fn) return FALSE;
    BOOL ok = reinterpret_cast<BOOL(__stdcall*)(const char*, DWORD, DWORD, HANDLE*)>(open_fn)(
        szMpqName, dwPriority, dwFlags, phMpq);
    if (ok && phMpq && szMpqName) {
        try {
            if (dwPriority == 0x10) {
                std::string raw_name(szMpqName);
                std::string open_map_info = resolve_canonical_map_info(raw_name);
                {
                    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
                    g_map_mpq_name = std::move(raw_name);
                    g_map_mpq_name_owner = *phMpq;
                    publish_crash_active_map_path(open_map_info.c_str());
                }
                {
                    srw_exclusive_guard guard(g_map_mpq_srw);
                    g_map_mpq_handle = *phMpq;
                    g_has_active_map_mpq.store(*phMpq != nullptr, std::memory_order_release);
                }
                fire_event("open map", open_map_info);
            } else if (_stricmp("War3Patch.mpq", szMpqName) == 0) {
                std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
                g_patch_mpq_handle = *phMpq;
            }
        } catch (...) {}
    }
    return ok;
}

static BOOL __stdcall fake_SFileOpenFile(const char* filename, HANDLE* phFile) {
    const uintptr_t open_file_fn = g_storm_open_file.load(std::memory_order_acquire);
    if (!open_file_fn) return FALSE;
    auto orig_open = reinterpret_cast<BOOL(__stdcall*)(const char*, HANDLE*)>(open_file_fn);
    if (filename && g_mpq_paths_count.load(std::memory_order_acquire) != 0u) {
        try {
            std::vector<std::filesystem::path> cand_dirs;
            if (collect_candidate_mpq_dirs(filename, cand_dirs) && !has_file_in_active_map_mpq(filename)) {
                std::filesystem::path full = find_local_file_in_dirs(std::string(filename), cand_dirs);
                std::string full_str = full.empty() ? std::string() : safe_path_to_narrow(full, CP_ACP);
                if (!full_str.empty() && orig_open(full_str.c_str(), phFile)) return TRUE;
            }
        } catch (...) {}
    }
    return orig_open(filename, phFile);
}

static BOOL try_fallback_builtin_font(const char* filename, const void** pbuf, uint32_t* psize, uint32_t reserve_size, OVERLAPPED* lpOverlapped) {
    try {
        if (is_possible_font_filename(filename) && BuiltInFontRuntime::IsBuiltInFontTarget(filename) &&
            BuiltInFontRuntime::TryLoadFont(filename, pbuf, psize, reserve_size, &storm_alloc)) {
            if (lpOverlapped && lpOverlapped->hEvent) SetEvent(lpOverlapped->hEvent);
            return TRUE;
        }
    } catch (...) {}
    return FALSE;
}

static BOOL __stdcall fake_SFileLoadFile(const char* filename, const void** pbuf, uint32_t* psize, uint32_t reserve_size, OVERLAPPED* lpOverlapped) {
    try { if (dispatch_load_file(filename, pbuf, psize, reserve_size, lpOverlapped)) return TRUE; } catch (...) {}
    const uintptr_t load_fn = g_storm_load_file.load(std::memory_order_acquire);
    BOOL ok = load_fn ? reinterpret_cast<BOOL(__stdcall*)(const char*, const void**, uint32_t*, uint32_t, OVERLAPPED*)>(load_fn)(
                            filename, pbuf, psize, reserve_size, lpOverlapped) : FALSE;
    return (!ok && try_fallback_builtin_font(filename, pbuf, psize, reserve_size, lpOverlapped)) ? TRUE : ok;
}

static BOOL __stdcall fake_SFileUnloadFile(void* buf) {
    const uintptr_t unload_fn = g_storm_unload_file.load(std::memory_order_acquire);
    return unload_fn ? reinterpret_cast<BOOL(__stdcall*)(void*)>(unload_fn)(buf) : FALSE;
}

static BOOL __stdcall fake_SFileLoadFileEx(HANDLE hMpq, const char* filename, const void** pbuf, uint32_t* psize, uint32_t reserve_size, uint32_t searchScope, OVERLAPPED* lpOverlapped) {
    try { if (!hMpq && dispatch_load_file(filename, pbuf, psize, reserve_size, lpOverlapped)) return TRUE; } catch (...) {}
    const uintptr_t load_ex_fn = g_storm_load_file_ex.load(std::memory_order_acquire);
    BOOL ok = load_ex_fn ? reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, const void**, uint32_t*, uint32_t, uint32_t, OVERLAPPED*)>(load_ex_fn)(
                               hMpq, filename, pbuf, psize, reserve_size, searchScope, lpOverlapped) : FALSE;
    return (!ok && !hMpq && try_fallback_builtin_font(filename, pbuf, psize, reserve_size, lpOverlapped)) ? TRUE : ok;
}

static BOOL __stdcall fake_SFileHasFile(const char* filename) {
    try { if (dispatch_has_file(filename)) return TRUE; } catch (...) {}
    const uintptr_t has_fn = g_storm_has_file.load(std::memory_order_acquire);
    if (has_fn && reinterpret_cast<BOOL(__stdcall*)(const char*)>(has_fn)(filename)) return TRUE;
    try { return (is_possible_font_filename(filename) && BuiltInFontRuntime::HasFont(filename)) ? TRUE : FALSE; } catch (...) { return FALSE; }
}

static BOOL __stdcall fake_SFileHasFileEx(HANDLE hMpq, const char* filename, uint32_t flags) {
    try { if (!hMpq && dispatch_has_file(filename)) return TRUE; } catch (...) {}
    const uintptr_t has_ex_fn = g_storm_has_file_ex.load(std::memory_order_acquire);
    if (has_ex_fn && reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, uint32_t)>(has_ex_fn)(hMpq, filename, flags)) return TRUE;
    try { return (!hMpq && is_possible_font_filename(filename) && BuiltInFontRuntime::HasFont(filename)) ? TRUE : FALSE; } catch (...) { return FALSE; }
}

static BOOL __stdcall fake_SFileOpenPathAsArchive(HANDLE hMpq, const char* szPath, DWORD dwPriority, DWORD dwFlags, HANDLE* phMpq) {
    const uintptr_t open_path_fn = g_storm_open_path_as_archive.load(std::memory_order_acquire);
    if (!open_path_fn) return FALSE;
    BOOL ok = reinterpret_cast<BOOL(__stdcall*)(HANDLE, const char*, DWORD, DWORD, HANDLE*)>(open_path_fn)(
        hMpq, szPath, dwPriority, dwFlags, phMpq);
    if (ok && phMpq && szPath) {
        try {
            bool should_fire = false;
            {
                std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
                if (g_patch_mpq_handle && hMpq == g_patch_mpq_handle) {
                    g_path_archive_map[*phMpq] = szPath;
                    should_fire = true;
                }
            }
            if (should_fire) {
                fire_event("open path", szPath);
            }
        } catch (...) {
        }
    }
    return ok;
}

bool __cdecl initialize(HMODULE hMod, bool /*in_war3*/) {
#pragma comment(linker, "/EXPORT:?initialize@virtual_mpq@warcraft3@base@@YA_NPAUHINSTANCE__@@_N@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    if (!hMod) return false;
    HMODULE hStorm = GetModuleHandleW(L"Storm.dll");
    if (!hStorm) return false;

    static uintptr_t s_orig[9] = {};
    if (!g_virtual_mpq_inited) {
        struct StormInit { WORD ord; std::atomic<uintptr_t>* slot; uintptr_t* orig; };
        StormInit items[11] = {
            { 401, &g_storm_alloc, nullptr },       { 403, &g_storm_free, nullptr },
            { 252, &g_storm_close_archive, &s_orig[0] }, { 266, &g_storm_open_archive, &s_orig[1] },
            { 267, &g_storm_open_file, &s_orig[2] },     { 279, &g_storm_load_file, &s_orig[3] },
            { 280, &g_storm_unload_file, &s_orig[4] },   { 281, &g_storm_load_file_ex, &s_orig[5] },
            { 288, &g_storm_has_file, &s_orig[6] },      { 289, &g_storm_has_file_ex, &s_orig[7] },
            { 300, &g_storm_open_path_as_archive, &s_orig[8] },
        };
        uintptr_t resolved[11] = {};
        for (int i = 0; i < 11; ++i) {
            resolved[i] = reinterpret_cast<uintptr_t>(GetProcAddress(hStorm, MAKEINTRESOURCEA(items[i].ord)));
            if (!resolved[i]) return false;
        }
        for (int i = 0; i < 11; ++i) {
            if (items[i].orig) *items[i].orig = resolved[i];
            items[i].slot->store(resolved[i], std::memory_order_release);
        }
        g_virtual_mpq_inited = true;
    }

    static std::vector<HMODULE> s_hooked_modules;
    if (std::find(s_hooked_modules.begin(), s_hooked_modules.end(), hMod) == s_hooked_modules.end()) {
        hook::pin_self_module();
        auto store_prev = [](std::atomic<uintptr_t>& slot, uintptr_t orig_export, uintptr_t prev, uintptr_t self_fn) {
            if (prev != 0 && prev != self_fn && prev != orig_export &&
                slot.load(std::memory_order_acquire) == orig_export) {
                slot.store(prev, std::memory_order_release);
            }
        };
        store_prev(g_storm_close_archive, s_orig[0], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(252), reinterpret_cast<uintptr_t>(&fake_SFileCloseArchive)), reinterpret_cast<uintptr_t>(&fake_SFileCloseArchive));
        store_prev(g_storm_open_archive, s_orig[1], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(266), reinterpret_cast<uintptr_t>(&fake_SFileOpenArchive)), reinterpret_cast<uintptr_t>(&fake_SFileOpenArchive));
        store_prev(g_storm_open_file, s_orig[2], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(267), reinterpret_cast<uintptr_t>(&fake_SFileOpenFile)), reinterpret_cast<uintptr_t>(&fake_SFileOpenFile));
        store_prev(g_storm_load_file, s_orig[3], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(279), reinterpret_cast<uintptr_t>(&fake_SFileLoadFile)), reinterpret_cast<uintptr_t>(&fake_SFileLoadFile));
        store_prev(g_storm_unload_file, s_orig[4], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(280), reinterpret_cast<uintptr_t>(&fake_SFileUnloadFile)), reinterpret_cast<uintptr_t>(&fake_SFileUnloadFile));
        store_prev(g_storm_load_file_ex, s_orig[5], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(281), reinterpret_cast<uintptr_t>(&fake_SFileLoadFileEx)), reinterpret_cast<uintptr_t>(&fake_SFileLoadFileEx));
        store_prev(g_storm_has_file, s_orig[6], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(288), reinterpret_cast<uintptr_t>(&fake_SFileHasFile)), reinterpret_cast<uintptr_t>(&fake_SFileHasFile));
        store_prev(g_storm_has_file_ex, s_orig[7], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(289), reinterpret_cast<uintptr_t>(&fake_SFileHasFileEx)), reinterpret_cast<uintptr_t>(&fake_SFileHasFileEx));
        store_prev(g_storm_open_path_as_archive, s_orig[8], hook::iat(hMod, "Storm.dll", MAKEINTRESOURCEA(300), reinterpret_cast<uintptr_t>(&fake_SFileOpenPathAsArchive)), reinterpret_cast<uintptr_t>(&fake_SFileOpenPathAsArchive));
        s_hooked_modules.push_back(hMod);
    }
    return true;
}

bool __cdecl open_path(const std::filesystem::path& p, uint32_t priority) {
#pragma comment(linker, "/EXPORT:?open_path@virtual_mpq@warcraft3@base@@YA_NABVpath@filesystem@std@@I@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    if (priority > 15) priority = 15;
    auto& vec = g_mpq_paths[priority];
    for (const auto& existing : vec) {
        if (existing == p || path::equal(existing, p)) {
            return true;
        }
    }
    vec.push_back(p);
    sync_mounted_dir_index_locked();
    return true;
}

bool __cdecl close_path(const std::filesystem::path& p, uint32_t priority) {
#pragma comment(linker, "/EXPORT:?close_path@virtual_mpq@warcraft3@base@@YA_NABVpath@filesystem@std@@I@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    if (priority > 15) priority = 15;
    auto& vec = g_mpq_paths[priority];
    vec.erase(
        std::remove_if(vec.begin(), vec.end(), [&](const std::filesystem::path& existing) {
            return existing == p || path::equal(existing, p);
        }),
        vec.end());
    sync_mounted_dir_index_locked();
    return true;
}

template <typename Container>
static void publish_vmpq_rcu_locked(const Container& src, std::shared_ptr<const Container>& snap, std::atomic<uint32_t>& counter) {
    auto next_snap = std::make_shared<const Container>(src);
    {
        srw_exclusive_guard rcu_guard(g_vmpq_rcu_srw);
        snap = std::move(next_snap);
    }
    counter.store(static_cast<uint32_t>(src.size()), std::memory_order_release);
}

void __cdecl watch(const std::string& filename, watch_cb cb) {
#pragma comment(linker, "/EXPORT:?watch@virtual_mpq@warcraft3@base@@YAXABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@V?$function@$$A6A_NABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@PAPBXPAII@Z@5@@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    g_watch_map[to_lower_copy(filename)] = std::move(cb);
    publish_vmpq_rcu_locked(g_watch_map, g_watch_snapshot, g_watch_count);
}

void __cdecl force_watch(const std::string& filename, watch_cb cb) {
#pragma comment(linker, "/EXPORT:?force_watch@virtual_mpq@warcraft3@base@@YAXABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@V?$function@$$A6A_NABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@PAPBXPAII@Z@5@@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    g_force_watch_map[to_lower_copy(filename)] = std::move(cb);
    publish_vmpq_rcu_locked(g_force_watch_map, g_force_watch_snapshot, g_force_watch_count);
}

void __cdecl map_load(map_load_cb cb) {
#pragma comment(linker, "/EXPORT:?map_load@virtual_mpq@warcraft3@base@@YAXV?$function@$$A6A_NABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@PAPBXPAII@Z@std@@@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    g_map_load_list.push_back(std::move(cb));
    publish_vmpq_rcu_locked(g_map_load_list, g_map_load_snapshot, g_map_load_count);
}

void __cdecl map_has(map_has_cb cb) {
#pragma comment(linker, "/EXPORT:?map_has@virtual_mpq@warcraft3@base@@YAXV?$function@$$A6A_NABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@@Z@std@@@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    g_map_has_list.push_back(std::move(cb));
    publish_vmpq_rcu_locked(g_map_has_list, g_map_has_snapshot, g_map_has_count);
}

void __cdecl event(event_cb cb) {
#pragma comment(linker, "/EXPORT:?event@virtual_mpq@warcraft3@base@@YAXV?$function@$$A6AXABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@0@Z@std@@@Z=" __FUNCDNAME__)
    std::lock_guard<std::recursive_mutex> lock(g_vmpq_mutex);
    g_event_list.push_back(std::move(cb));
}

} // namespace virtual_mpq

} // namespace warcraft3
} // namespace base

extern "C" uint32_t __cdecl ydbase_get_active_map_path(char* outBuf, uint32_t outCap) noexcept {
    if (!outBuf || outCap == 0) return 0;
    outBuf[0] = '\0';
    for (int attempt = 0; attempt < 4; ++attempt) {
        const uint32_t s1 = base::warcraft3::virtual_mpq::g_crash_map_seq.load(std::memory_order_acquire);
        if ((s1 & 1u) != 0u) continue;
        char local[sizeof(base::warcraft3::virtual_mpq::g_crash_active_map_path)];
        std::memcpy(local, base::warcraft3::virtual_mpq::g_crash_active_map_path, sizeof(local));
        local[sizeof(local) - 1] = '\0';
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = base::warcraft3::virtual_mpq::g_crash_map_seq.load(std::memory_order_acquire);
        if (s1 == s2) {
            size_t len = std::strlen(local);
            if (len == 0) return 0;
            if (len >= outCap) len = outCap - 1;
            std::memcpy(outBuf, local, len);
            outBuf[len] = '\0';
            return static_cast<uint32_t>(len);
        }
    }
    return 0;
}

// ============================================================================
// Pure C-ABI Exports (ydbase_capi.h)
// ============================================================================

namespace {

void fill_func_info(const base::warcraft3::jass::func_value& fv, ydbase_func_info* out) noexcept {
    if (!out) return;
    std::memset(out, 0, sizeof(*out));
    out->address = fv.m_address;
    out->return_type = static_cast<uint32_t>(fv.m_return);
    const size_t n = (std::min)(fv.m_param.size(), static_cast<size_t>(YDBASE_MAX_FUNC_PARAMS));
    out->param_count = static_cast<uint32_t>(n);
    for (size_t i = 0; i < n; ++i) {
        out->params[i] = static_cast<uint32_t>(fv.m_param[i]);
    }
    out->valid = fv.is_valid() ? 1u : 0u;
}

template <typename CharT>
size_t copy_str_to_capi_buf(const std::basic_string<CharT>& src, CharT* dst, size_t dst_cap) noexcept {
    if (dst && dst_cap > 0) {
        const size_t copy_len = (std::min)(src.size(), dst_cap - 1u);
        if (copy_len > 0) std::memcpy(dst, src.data(), copy_len * sizeof(CharT));
        dst[copy_len] = CharT(0);
    }
    return src.size();
}

static constexpr uint32_t kConvStop = (1u << 16);

template <typename SrcChar, typename DstChar, typename ConvFn, typename LenFn>
size_t copy_conv_to_capi(const SrcChar* src, size_t src_len, DstChar* dst, size_t dst_cap, uint32_t conv_mode, LenFn&& len_fn, ConvFn&& conv_fn) {
    if (!src) { if (dst && dst_cap > 0) dst[0] = DstChar(0); return 0; }
    if (src_len == static_cast<size_t>(-1)) src_len = len_fn(src);
    const uint32_t how_val = (conv_mode == YDBASE_CONV_STOP) ? kConvStop : 0u;
    return copy_str_to_capi_buf(conv_fn(std::basic_string_view<SrcChar>(src, src_len), base::conv_method(how_val)), dst, dst_cap);
}

base::warcraft3::virtual_mpq::watch_cb wrap_vmpq_watch_cb(ydbase_vmpq_watch_fn cb, void* ctx) {
    return [cb, ctx](const std::string& f, const void** pbuf, uint32_t* psize, uint32_t reserve_size) -> bool {
        return cb(f.c_str(), pbuf, psize, reserve_size, ctx);
    };
}

} // namespace

extern "C" {

YDBASE_CAPI bool __cdecl ydbase_register_game_reset_cb(ydbase_game_reset_fn cb, void* ctx) {
    return base::warcraft3::register_game_reset_c_event(cb, ctx);
}

YDBASE_CAPI bool __cdecl ydbase_unregister_game_reset_cb(ydbase_game_reset_fn cb, void* ctx) {
    return base::warcraft3::unregister_game_reset_c_event(cb, ctx);
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_open_path_w(const wchar_t* path, uint32_t priority) {
    return (path && *path) ? base::warcraft3::virtual_mpq::open_path(std::filesystem::path(path), priority) : false;
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_close_path_w(const wchar_t* path, uint32_t priority) {
    return (path && *path) ? base::warcraft3::virtual_mpq::close_path(std::filesystem::path(path), priority) : false;
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_watch_cb(const char* filename, ydbase_vmpq_watch_fn cb, void* ctx) {
    if (!filename || !*filename || !cb) return false;
    base::warcraft3::virtual_mpq::watch(std::string(filename), wrap_vmpq_watch_cb(cb, ctx));
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_force_watch_cb(const char* filename, ydbase_vmpq_watch_fn cb, void* ctx) {
    if (!filename || !*filename || !cb) return false;
    base::warcraft3::virtual_mpq::force_watch(std::string(filename), wrap_vmpq_watch_cb(cb, ctx));
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_map_load_cb(ydbase_vmpq_watch_fn cb, void* ctx) {
    if (!cb) return false;
    base::warcraft3::virtual_mpq::map_load(wrap_vmpq_watch_cb(cb, ctx));
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_map_has_cb(ydbase_vmpq_map_has_fn cb, void* ctx) {
    if (!cb) return false;
    base::warcraft3::virtual_mpq::map_has([cb, ctx](const std::string& f) { return cb(f.c_str(), ctx); });
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_virtual_mpq_event_cb(ydbase_vmpq_event_fn cb, void* ctx) {
    if (!cb) return false;
    base::warcraft3::virtual_mpq::event([cb, ctx](const std::string& n, const std::string& info) { cb(n.c_str(), info.c_str(), ctx); });
    return true;
}

YDBASE_CAPI size_t __cdecl ydbase_u2w_copy(const char* src, size_t src_len, wchar_t* dst, size_t dst_cap, uint32_t conv_mode) {
    return copy_conv_to_capi(src, src_len, dst, dst_cap, conv_mode, std::strlen, base::u2w);
}

YDBASE_CAPI size_t __cdecl ydbase_w2u_copy(const wchar_t* src, size_t src_len, char* dst, size_t dst_cap, uint32_t conv_mode) {
    return copy_conv_to_capi(src, src_len, dst, dst_cap, conv_mode, std::wcslen, base::w2u);
}

YDBASE_CAPI size_t __cdecl ydbase_path_get_copy(uint32_t path_type, wchar_t* dst, size_t dst_cap) {
    return copy_str_to_capi_buf(base::path::get(static_cast<base::path::PATH_TYPE>(path_type)).wstring(), dst, dst_cap);
}

YDBASE_CAPI uint64_t __cdecl ydbase_jass_get_table_generation(void) {
    using namespace base::warcraft3::jass;
    bool japiStale = false;
    {
        jass_srw_shared_guard lock(g_japi_func_srw);
        japiStale = !g_japi_func_index.MatchesQuickHeader(japi_function);
    }
    if (japiStale) {
        jass_srw_exclusive_guard lock(g_japi_func_srw);
        sync_japi_func_index_exclusive();
    }
    return g_jass_table_generation.load(std::memory_order_acquire);
}

YDBASE_CAPI bool __cdecl ydbase_jass_lookup_function_slot(
    int table_kind,
    const char* name,
    struct ydbase_func_info* out_info,
    const volatile uintptr_t** out_addr_slot) {
    if (out_info) std::memset(out_info, 0, sizeof(*out_info));
    if (out_addr_slot) *out_addr_slot = nullptr;
    if (!name || !*name) return false;
    using namespace base::warcraft3::jass;
    const func_value* fv = nullptr;
    if (table_kind == YDBASE_FUNC_TABLE_JASS) fv = jass_func(name);
    else if (table_kind == YDBASE_FUNC_TABLE_JAPI) fv = japi_func(name);
    else if (table_kind == YDBASE_FUNC_TABLE_AI) fv = ai_func(name);
    if (!fv || !fv->is_valid()) return false;
    fill_func_info(*fv, out_info);
    if (out_addr_slot) *out_addr_slot = &fv->m_address;
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_jass_lookup_function(int table_kind, const char* name, struct ydbase_func_info* out_info) {
    return ydbase_jass_lookup_function_slot(table_kind, name, out_info, nullptr);
}

YDBASE_CAPI size_t __cdecl ydbase_jass_enum_functions(int table_kind, ydbase_func_enum_cb cb, void* ctx) {
    using namespace base::warcraft3::jass;
    std::vector<std::pair<std::string, ydbase_func_info>> snapshot;
    auto collect = [&](const std::unordered_map<std::string, func_value>& src) {
        snapshot.reserve(src.size());
        for (const auto& kv : src) {
            if (!kv.second.is_valid()) continue;
            ydbase_func_info info{};
            fill_func_info(kv.second, &info);
            snapshot.emplace_back(kv.first, info);
        }
    };
    if (table_kind == YDBASE_FUNC_TABLE_JASS) {
        ensure_jass_mappings();
        collect(jass_function);
    } else if (table_kind == YDBASE_FUNC_TABLE_JAPI) {
        ensure_jass_mappings();
        jass_srw_shared_guard lock(g_japi_func_srw);
        collect(japi_function);
    } else if (table_kind == YDBASE_FUNC_TABLE_AI) {
        collect(get_ai_function_map());
    } else {
        return 0;
    }
    size_t visited = 0;
    for (const auto& entry : snapshot) {
        ++visited;
        if (cb && !cb(entry.first.c_str(), &entry.second, ctx)) break;
    }
    return visited;
}

YDBASE_CAPI bool __cdecl ydbase_jass_set_japi_entry(const char* name, const char* def, uintptr_t func_addr) {
    return base::warcraft3::jass::set_japi_entry_impl(name, def, func_addr, false);
}

YDBASE_CAPI uint32_t __cdecl ydbase_jass_call_capi(
    const struct ydbase_func_info* info,
    const uintptr_t* raw_args,
    uint32_t arg_count) {
    if (!info || !info->valid || !info->address) return 0;
    if (arg_count > 0 && !raw_args) return 0;
    return static_cast<uint32_t>(base::warcraft3::jass::call(info->address, raw_args, arg_count));
}

YDBASE_CAPI void __cdecl ydbase_jass_reapply_async_hooks(void) {
    base::warcraft3::jass::reapply_async_hooks_only();
}

YDBASE_CAPI bool __cdecl ydbase_jass_global_read_scalar(
    const char* name,
    uint32_t* out_type,
    uint32_t* out_value,
    uint32_t* out_initialized) {
    if (out_type) *out_type = 0;
    if (out_value) *out_value = 0;
    if (out_initialized) *out_initialized = 0;
    if (!name || !*name) return false;
    base::warcraft3::jass::global_variable gv(name);
    if (!gv.m_ptr || gv.is_array()) return false;
    if (out_type) *out_type = gv.m_ptr->type;
    if (out_value) *out_value = gv.m_ptr->value;
    if (out_initialized) *out_initialized = (gv.m_ptr->unk6 == gv.m_ptr->type) ? 1u : 0u;
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_jass_global_write_scalar(const char* name, uint32_t value) {
    if (!name || !*name) return false;
    base::warcraft3::jass::global_variable gv(name);
    if (!gv.m_ptr || gv.is_array()) return false;
    const bool was_init_string = (gv.m_ptr->type == 6u && gv.m_ptr->unk6 == 6u);
    const uint32_t old_val = gv.m_ptr->value;
    gv.m_ptr->unk6 = gv.m_ptr->type;
    gv.m_ptr->value = value;
    // Unconditionally release the overwritten string ref (even when old_val == value),
    // because this C-ABI call takes ownership of 1 refcount of 'value' from the caller.
    if (was_init_string && old_val != 0u) {
        base::warcraft3::jass::jass_string_unref_127a(old_val);
    }
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_jass_global_read_array(
    const char* name,
    int32_t index,
    uint32_t* out_type,
    uint32_t* out_value) {
    if (out_type) *out_type = 0;
    if (out_value) *out_value = 0;
    if (!name || !*name || index < 0 || index >= 8192) return false;
    base::warcraft3::jass::global_variable gv(name);
    if (!gv.m_ptr || !gv.is_array()) return false;
    if (out_type) *out_type = gv.m_ptr->type;
    if (!gv.array_vaild(index)) {
        if (out_value) *out_value = 0;
        return true;
    }
    if (out_value) *out_value = gv[index];
    return true;
}

YDBASE_CAPI bool __cdecl ydbase_jass_global_write_array(const char* name, int32_t index, uint32_t value) {
    if (!name || !*name || index < 0 || index >= 8192) return false;
    base::warcraft3::jass::global_variable gv(name);
    if (!gv.m_ptr || !gv.is_array()) return false;
    if (!gv.array_vaild(index)) {
        if (!base::warcraft3::jass::jass_array_grow_127a(gv.m_ptr, static_cast<uint32_t>(index) + 1u)) {
            return false;
        }
        if (!gv.array_vaild(index)) {
            return false;
        }
    }
    uint32_t& slot = gv[index];
    const uint32_t old_val = slot;
    slot = value;
    // OPCODE_VARIABLE_STRING_ARRAY == 11 (OPCODE_VARIABLE_STRING 6 + 5): unconditionally release
    // overwritten string_id reference (even when old_val == value), matching owning-ref transfer.
    if (gv.m_ptr->type == 11u && old_val != 0u) {
        base::warcraft3::jass::jass_string_unref_127a(old_val);
    }
    return true;
}

YDBASE_CAPI void __cdecl ydbase_jass_string_unref(uint32_t string_id) {
    base::warcraft3::jass::jass_string_unref_127a(string_id);
}

YDBASE_CAPI const char* __cdecl ydbase_jass_from_stringid_safe(uint32_t runtime_string_id) {
    return base::warcraft3::jass::jass_from_stringid_safe_impl(runtime_string_id);
}

YDBASE_CAPI const char* __cdecl ydbase_jass_from_symbolid_safe(uint32_t sym_id) {
    return base::warcraft3::jass::jass_from_symbolid_safe_impl(sym_id);
}

YDBASE_CAPI uintptr_t __cdecl ydbase_jass_trampoline_create_code(
    uintptr_t callback,
    uintptr_t param1,
    uintptr_t param2,
    uint32_t return_type,
    const uint32_t* params,
    uint32_t param_count) {
    return base::warcraft3::jass::trampoline_create_code_impl(
        callback, param1, param2, return_type, params, static_cast<size_t>(param_count));
}

YDBASE_CAPI void __cdecl ydbase_message_add_filter(ydbase_wndproc_filter_fn filter) {
    base::warcraft3::message_dispatch::add_filter(reinterpret_cast<uintptr_t>(filter));
}

YDBASE_CAPI void __cdecl ydbase_message_remove_filter(ydbase_wndproc_filter_fn filter) {
    base::warcraft3::message_dispatch::remove_filter(reinterpret_cast<uintptr_t>(filter));
}

YDBASE_CAPI uintptr_t __cdecl ydbase_player_selection(uintptr_t player_obj_or_pid) {
    return reinterpret_cast<uintptr_t>(
        base::warcraft3::player::selection(static_cast<uint32_t>(player_obj_or_pid)));
}

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH && lpReserved == nullptr) {
        base::warcraft3::virtual_mpq::request_watcher_stop_on_detach();
    }
    return TRUE;
}

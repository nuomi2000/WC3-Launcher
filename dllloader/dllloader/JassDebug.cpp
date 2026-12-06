#include <Windows.h>
#include <atomic>
#include <climits>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "JassDebug.h"
#include "LoaderWinUtils.h"
#include "hde32.h"

namespace JassDebug {
namespace {

std::atomic<LPTOP_LEVEL_EXCEPTION_FILTER> g_previous{nullptr};
volatile LONG g_installed = 0;
volatile LONG g_resolveState = 0; // 0 = pending, 1 = ok, 2 = failed, 3 = resolving
int g_build = 0;
typedef uintptr_t(__fastcall* GetGameStateFn)(int);
std::atomic<GetGameStateFn> g_getter{nullptr};
wchar_t g_testCrashLogDir[MAX_PATH * 2] = {};

const char* NormalizeUtf8Symbol(const char* p, char* scratch, size_t scratchCap) {
    if (!p) return "(null)";
    bool allAscii = true;
    size_t len = 0;
    for (; p[len] && len < 256; ++len) {
        if (static_cast<unsigned char>(p[len]) >= 0x80) allAscii = false;
    }
    if (allAscii || !scratch || scratchCap < 4) return p;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, static_cast<int>(len), nullptr, 0) > 0) {
        return p;
    }
    wchar_t wideBuf[256]{};
    const int wlen = MultiByteToWideChar(CP_ACP, 0, p, static_cast<int>(len), wideBuf, _countof(wideBuf) - 1);
    if (wlen <= 0) return p;
    wideBuf[wlen] = L'\0';
    const int ulen = WideCharToMultiByte(CP_UTF8, 0, wideBuf, wlen, scratch, static_cast<int>(scratchCap - 1), nullptr, nullptr);
    if (ulen <= 0) return p;
    scratch[ulen] = '\0';
    return scratch;
}

bool SectionOf(HMODULE module, const char* name, Range& out) {
    auto base = reinterpret_cast<const uint8_t*>(module);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x100000) return false;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (strncmp(reinterpret_cast<const char*>(sec->Name), name, 8) == 0) {
            const DWORD sectionSize = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
            out.begin = base + sec->VirtualAddress;
            out.end = out.begin + sectionSize;
            return true;
        }
    }
    return false;
}

const uint8_t* MemFind(const Range& r, const void* needle, size_t len) {
    if (!r.begin || len == 0 || static_cast<size_t>(r.end - r.begin) < len) return nullptr;
    for (const uint8_t* p = r.begin; p + len <= r.end; ++p)
        if (*p == *static_cast<const uint8_t*>(needle) && memcmp(p, needle, len) == 0) return p;
    return nullptr;
}

// Follows an E8 rel32 call/E9 jmp at p.
const uint8_t* RelTarget(const uint8_t* p) { return p + 5 + *reinterpret_cast<const int32_t*>(p + 1); }

// Walks instructions from p until the first 5-byte E8 call; returns the call target.
const uint8_t* NextCallTarget(const uint8_t* p) {
    for (int i = 0; p && i < 256; ++i) {
        hde32s hs;
        unsigned len = hde32_disasm(p, &hs);
        if (!len || (hs.flags & F_ERROR)) return nullptr;
        if (len == 5 && hs.opcode == 0xE8) return RelTarget(p);
        p += len;
    }
    return nullptr;
}

bool ResolveCore() {
    HMODULE game = GetModuleHandleW(L"Game.dll");
    if (!game) return false;
    Sections s;
    if (!SectionOf(game, ".text", s.text) || !SectionOf(game, ".rdata", s.rdata)) return false;
    SectionOf(game, ".data", s.data);
    g_build = FindBuild(s);
    const uint8_t* str = FindString(s, "config", sizeof("config"));
    if (!str) return false;
    const uint8_t* ref = FindDwordRef(s.text, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(str)));
    if (!ref) return false;
    const uint8_t* t1 = NextCallTarget(ref + 4);
    const uint8_t* c = t1 ? NextCallTarget(t1) : nullptr;
    if (!c || *c != 0xE9) return false;
    const uint8_t* getter = NextCallTarget(RelTarget(c));
    if (!getter) return false;
    g_getter.store(reinterpret_cast<GetGameStateFn>(const_cast<uint8_t*>(getter)), std::memory_order_release);
    return true;
}

bool Resolve() {
    LONG state = InterlockedCompareExchange(&g_resolveState, 3, 0);
    if (state == 0) {
        bool ok = false;
        __try { ok = ResolveCore(); } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
        InterlockedExchange(&g_resolveState, ok ? 1 : 2);
        return ok;
    }
    while (state == 3) {
        SwitchToThread();
        state = InterlockedCompareExchange(&g_resolveState, 3, 3);
    }
    return state == 1;
}

uintptr_t Adjust(uintptr_t inst) { return inst ? inst - (g_build <= 6074 ? 4 : 0) : 0; }

uintptr_t InstanceA(uintptr_t gs) {
    uintptr_t list = *reinterpret_cast<uintptr_t*>(gs + 0xc);
    int32_t count = *reinterpret_cast<int32_t*>(gs + 0x14);
    if (!list || count <= 0 || count > 0x100000) return 0;
    return Adjust(*reinterpret_cast<uintptr_t*>(list + static_cast<size_t>(count) * 4u - 4u));
}

uintptr_t InstanceB(uintptr_t gs) {
    uintptr_t p = *reinterpret_cast<uintptr_t*>(gs + 0x90);
    return p ? Adjust(*reinterpret_cast<uintptr_t*>(p + 4)) : 0;
}

bool IsJassVm(uintptr_t inst) { return inst && *reinterpret_cast<int32_t*>(inst + 0x44) == 300000; }

const char* NameIn(uint32_t index, void* ctx) {
    uintptr_t inst = reinterpret_cast<uintptr_t>(ctx);
    uintptr_t table = *reinterpret_cast<uintptr_t*>(*reinterpret_cast<uintptr_t*>(*reinterpret_cast<uintptr_t*>(inst + 0x2858) + 8) + 8);
    uintptr_t entry = *reinterpret_cast<uintptr_t*>(table + index * 4);
    return entry ? *reinterpret_cast<const char**>(entry + 0x14) : nullptr;
}

// Walks back to the enclosing "define function" op (opcode 3). Bounded: a corrupt
// instruction stream must not loop forever or scan far below the code block.
const uint8_t* FunctionHeader(const uint8_t* op) {
    for (int i = 0; op && i < 0x100000; ++i, op -= 8)
        if (op[3] == 3) return op;
    return nullptr;
}

void Append(char* out, size_t size, const char* text) {
    if (out && size > 0 && text && *text) {
        strncat_s(out, size, text, _TRUNCATE);
    }
}

const char* DescribeExceptionCode(DWORD code) noexcept {
    struct Entry { DWORD code; const char* text; };
    static constexpr Entry kTable[] = {
        { EXCEPTION_ACCESS_VIOLATION,      "存取違規 (Access Violation)" },
        { EXCEPTION_STACK_OVERFLOW,        "堆疊溢位 (Stack Overflow)" },
        { EXCEPTION_INT_DIVIDE_BY_ZERO,    "整數除以零 (Divide by Zero)" },
        { EXCEPTION_FLT_DIVIDE_BY_ZERO,    "浮點數除以零 (Float Divide by Zero)" },
        { EXCEPTION_ILLEGAL_INSTRUCTION,   "非法指令 (Illegal Instruction)" },
        { EXCEPTION_PRIV_INSTRUCTION,      "特權指令違規 (Privileged Instruction)" },
        { EXCEPTION_IN_PAGE_ERROR,         "分頁載入錯誤 (In-Page Error)" },
        { EXCEPTION_ARRAY_BOUNDS_EXCEEDED, "陣列越界 (Array Bounds Exceeded)" },
        { EXCEPTION_DATATYPE_MISALIGNMENT, "資料對齊錯誤 (Misalignment)" },
        { EXCEPTION_BREAKPOINT,            "中斷點 (Breakpoint)" },
        { 0xE06D7363u,                     "未捕獲的 C++ 例外 (C++ Exception)" },
        { 0xC0000374u,                     "堆積損毀 (Heap Corruption)" },
        { 0xC0000409u,                     "堆疊緩衝區溢位保護觸發 (Stack Buffer Overrun)" },
    };
    for (const auto& entry : kTable) if (entry.code == code) return entry.text;
    return "未處理的原生例外";
}

void FormatAddressWithModule(uintptr_t addr, char* out, size_t outCap) noexcept {
    if (!out || outCap == 0) return;
    if (addr == 0) {
        _snprintf_s(out, outCap, _TRUNCATE, "0x00000000");
        return;
    }
    HMODULE hMod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(addr),
            &hMod) && hMod) {
        wchar_t modPath[MAX_PATH]{};
        DWORD wlen = GetModuleFileNameW(hMod, modPath, _countof(modPath) - 1);
        if (wlen > 0) {
            const wchar_t* leaf = modPath;
            for (DWORD i = 0; i < wlen; ++i) {
                if (modPath[i] == L'\\' || modPath[i] == L'/') leaf = &modPath[i + 1];
            }
            char utf8Leaf[160]{};
            int ulen = WideCharToMultiByte(CP_UTF8, 0, leaf, -1, utf8Leaf, static_cast<int>(sizeof(utf8Leaf) - 1), nullptr, nullptr);
            if (ulen > 0) {
                const uintptr_t rva = addr - reinterpret_cast<uintptr_t>(hMod);
                _snprintf_s(out, outCap, _TRUNCATE, "0x%08X (%s+0x%X)",
                    static_cast<unsigned>(addr), utf8Leaf, static_cast<unsigned>(rva));
                return;
            }
        }
    }
    _snprintf_s(out, outCap, _TRUNCATE, "0x%08X", static_cast<unsigned>(addr));
}

void AppendEbpBacktrace(uintptr_t initialEip, uintptr_t initialEbp, char* out, size_t outCap) noexcept {
    Append(out, outCap, "\n[原生呼叫堆疊]");
    char addrBuf[224]{};
    char lineBuf[280]{};
    if (initialEip != 0) {
        FormatAddressWithModule(initialEip, addrBuf, sizeof(addrBuf));
        _snprintf_s(lineBuf, sizeof(lineBuf), _TRUNCATE, "\n  #0 %s", addrBuf);
        Append(out, outCap, lineBuf);
    }
    uintptr_t frame = initialEbp;
    int printed = (initialEip != 0) ? 1 : 0;
    __try {
        for (int depth = 0; depth < 16 && frame >= 0x10000u && (frame & 3u) == 0u; ++depth) {
            const uintptr_t nextFrame = *reinterpret_cast<const uintptr_t*>(frame);
            const uintptr_t retAddr = *reinterpret_cast<const uintptr_t*>(frame + sizeof(uintptr_t));
            if (retAddr < 0x10000u) break;
            FormatAddressWithModule(retAddr, addrBuf, sizeof(addrBuf));
            _snprintf_s(lineBuf, sizeof(lineBuf), _TRUNCATE, "\n  #%d %s", printed++, addrBuf);
            Append(out, outCap, lineBuf);
            if (nextFrame <= frame || (nextFrame - frame) > 0x100000u) break;
            frame = nextFrame;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (printed == 0) {
        Append(out, outCap, "\n  （無法解析堆疊框架）");
    }
}

void AppendActiveMapInfo(char* out, size_t outCap) noexcept {
    HMODULE hYdbase = GetModuleHandleW(L"ydbase.dll");
    if (!hYdbase) return;
    using GetActiveMapFn = uint32_t(__cdecl*)(char*, uint32_t);
    auto fn = reinterpret_cast<GetActiveMapFn>(GetProcAddress(hYdbase, "ydbase_get_active_map_path"));
    if (!fn) return;
    char mapPath[768]{};
    uint32_t len = 0;
    __try { len = fn(mapPath, sizeof(mapPath)); } __except (EXCEPTION_EXECUTE_HANDLER) { len = 0; }
    if (len > 0 && mapPath[0] != '\0') {
        Append(out, outCap, "\n當前載入地圖：");
        Append(out, outCap, mapPath);
    }
}

void AppendLuaTraceback(char* out, size_t outCap, DWORD crashingTid) noexcept {
    HMODULE hLua = GetModuleHandleW(L"yd_lua_engine.dll");
    if (!hLua) return;
    char luaBuf[2048]{};
    uint32_t len = 0;
    using CaptureLuaForThreadFn = uint32_t(__cdecl*)(DWORD, char*, uint32_t);
    if (auto fnForThread = reinterpret_cast<CaptureLuaForThreadFn>(GetProcAddress(hLua, "yd_lua_capture_crash_traceback_for_thread"))) {
        __try { len = fnForThread(crashingTid, luaBuf, sizeof(luaBuf)); } __except (EXCEPTION_EXECUTE_HANDLER) { len = 0; }
    } else {
        using CaptureLuaFn = uint32_t(__cdecl*)(char*, uint32_t);
        if (auto fn = reinterpret_cast<CaptureLuaFn>(GetProcAddress(hLua, "yd_lua_capture_crash_traceback"))) {
            __try { len = fn(luaBuf, sizeof(luaBuf)); } __except (EXCEPTION_EXECUTE_HANDLER) { len = 0; }
        }
    }
    if (len > 0 && luaBuf[0] != '\0') {
        Append(out, outCap, "\n[Lua 呼叫堆疊]\n");
        Append(out, outCap, luaBuf);
    }
}

void AppendJassCallerFrames(char* out, size_t size, uintptr_t inst, uintptr_t nameVm, uintptr_t base) noexcept {
    __try {
        uintptr_t frame = *reinterpret_cast<uintptr_t*>(inst + 0x2868);
        for (int depth = 0; frame && depth < 64 && *reinterpret_cast<int32_t*>(frame + 0xb8) == 0; ++depth) {
            frame = *reinterpret_cast<uintptr_t*>(frame + 4);
            if (!frame) break;
            uintptr_t f = *reinterpret_cast<uintptr_t*>(frame + static_cast<intptr_t>(*reinterpret_cast<int32_t*>(frame + 0x8c)) * 4 + 8);
            const uint8_t* p = reinterpret_cast<const uint8_t*>(base + static_cast<intptr_t>(*reinterpret_cast<int32_t*>(f + 0x20)) * 4);
            const uint8_t* h = FunctionHeader(p);
            const char* caller = h ? NameIn(*reinterpret_cast<const uint32_t*>(h + 4), reinterpret_cast<void*>(nameVm)) : nullptr;
            char callerUtf8[768];
            char line[1024];
            _snprintf_s(line, sizeof(line), _TRUNCATE, "\n上層函式為：%s", NormalizeUtf8Symbol(caller, callerUtf8, sizeof(callerUtf8)));
            Append(out, size, line);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Returns false when no JASS VM is active. Everything here may fault; the caller guards it.
bool BuildJassReport(char* out, size_t size, uintptr_t preCapturedGs) {
    out[0] = 0;
    uintptr_t gs = preCapturedGs;
    if (!gs) {
        if (!Resolve()) return false;
        const auto getter = g_getter.load(std::memory_order_acquire);
        if (!getter) return false;
        gs = getter(5);
    }
    if (!gs) return false;
    bool primary = true;
    uintptr_t inst = InstanceA(gs);
    if (!IsJassVm(inst)) { primary = false; inst = InstanceB(gs); }
    if (!IsJassVm(inst)) return false;
    uintptr_t nameVm = InstanceB(gs);
    if (!nameVm) nameVm = inst;

    const uint8_t* op = *reinterpret_cast<const uint8_t**>(inst + 0x20) - 8;
    char text[1024];
    FormatOp(op, &NameIn, reinterpret_cast<void*>(inst), text, sizeof(text));
    const uint8_t* header = FunctionHeader(op);
    const char* fn = header ? NameIn(*reinterpret_cast<const uint32_t*>(header + 4), reinterpret_cast<void*>(nameVm)) : nullptr;
    char fnUtf8[768];
    _snprintf_s(out, size, _TRUNCATE, "當前JASS語句位址為：%X，內容為「%s」\n當前語句所屬函式為：%s",
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(op)), text, NormalizeUtf8Symbol(fn, fnUtf8, sizeof(fnUtf8)));

    uintptr_t base = *reinterpret_cast<uintptr_t*>(*reinterpret_cast<uintptr_t*>(inst + 0x2858));
    if (primary) {
        AppendJassCallerFrames(out, size, inst, nameVm, base);
    }
    char tail[160];
    _snprintf_s(tail, sizeof(tail), _TRUNCATE, "\nJASS代碼起始位址為：%X，JASS代碼偏移為：%X",
        static_cast<unsigned>(base), static_cast<unsigned>((reinterpret_cast<uintptr_t>(op) - base) >> 3));
    Append(out, size, tail);
    return true;
}

bool ShouldPersistCrashLog() noexcept {
    if (g_testCrashLogDir[0] != L'\0') return true;
    if (GetModuleHandleW(L"Game.dll") != nullptr || GetModuleHandleW(L"game.dll") != nullptr) return true;
    wchar_t exeBuf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exeBuf, _countof(exeBuf) - 1);
    if (n == 0) return false;
    const wchar_t* leaf = exeBuf;
    for (DWORD i = 0; i < n; ++i) {
        if (exeBuf[i] == L'\\' || exeBuf[i] == L'/') leaf = &exeBuf[i + 1];
    }
    return _wcsicmp(leaf, L"War3.exe") == 0;
}

bool WriteCrashLogToDisk(const SYSTEMTIME& now, const char* utf8Report, char* outSavedDisplayPath, size_t outSavedCap) noexcept {
    if (outSavedDisplayPath && outSavedCap > 0) outSavedDisplayPath[0] = '\0';
    if (!utf8Report || !*utf8Report || !ShouldPersistCrashLog()) return false;

    wchar_t logsDir[MAX_PATH * 2 + 16]{};
    if (g_testCrashLogDir[0] != L'\0') {
        if (wcsncpy_s(logsDir, _countof(logsDir), g_testCrashLogDir, _TRUNCATE) == STRUNCATE) return false;
    } else {
        wchar_t exePath[MAX_PATH * 2]{};
        DWORD len = GetModuleFileNameW(nullptr, exePath, _countof(exePath) - 1);
        if (len == 0 || len >= _countof(exePath) - 1) return false;
        wchar_t* lastSep = nullptr;
        for (DWORD i = 0; i < len; ++i) {
            if (exePath[i] == L'\\' || exePath[i] == L'/') lastSep = &exePath[i];
        }
        if (!lastSep) return false;
        *lastSep = L'\0';
        if (_snwprintf_s(logsDir, _countof(logsDir), _TRUNCATE, L"%s\\Logs", exePath) < 0) return false;
    }

    if (!LoaderWinUtils::EnsureNonReparseDirW(logsDir)) return false;

    const DWORD pid = GetCurrentProcessId();
    for (unsigned suffix = 0; suffix < 100; ++suffix) {
        wchar_t fileName[128]{};
        const int nameLen = (suffix == 0)
            ? _snwprintf_s(fileName, _countof(fileName), _TRUNCATE, L"Crash-%04u%02u%02u_%02u%02u%02u_%lu.log",
                now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, pid)
            : _snwprintf_s(fileName, _countof(fileName), _TRUNCATE, L"Crash-%04u%02u%02u_%02u%02u%02u_%lu-%u.log",
                now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, pid, suffix);
        if (nameLen < 0) return false;
        wchar_t fullPath[MAX_PATH * 2 + 160]{};
        if (_snwprintf_s(fullPath, _countof(fullPath), _TRUNCATE, L"%s\\%s", logsDir, fileName) < 0) return false;

        HANDLE hFile = CreateFileW(
            fullPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) continue;
            return false;
        }

        static constexpr uint8_t kUtf8Bom[3] = { 0xEF, 0xBB, 0xBF };
        DWORD written = 0;
        WriteFile(hFile, kUtf8Bom, sizeof(kUtf8Bom), &written, nullptr);
        const DWORD reportLen = static_cast<DWORD>(std::strlen(utf8Report));
        const BOOL ok = WriteFile(hFile, utf8Report, reportLen, &written, nullptr);
        CloseHandle(hFile);
        if (!ok || written != reportLen) {
            DeleteFileW(fullPath);
            return false;
        }
        if (outSavedDisplayPath && outSavedCap > 0) {
            char utf8Name[160]{};
            WideCharToMultiByte(CP_UTF8, 0, fileName, -1, utf8Name, static_cast<int>(sizeof(utf8Name) - 1), nullptr, nullptr);
            _snprintf_s(outSavedDisplayPath, outSavedCap, _TRUNCATE, "Logs\\%s", utf8Name);
        }
        return true;
    }
    return false;
}

char g_report[0x4000];
char g_jassSection[0x2000];
wchar_t g_wideReport[0x4000];
volatile LONG g_reporting = 0;

struct CrashWorkerContext {
    const EXCEPTION_POINTERS* ep = nullptr;
    DWORD crashingTid = 0;
    uintptr_t capturedGs = 0;
};

uintptr_t TryCaptureJassGsLightweight() noexcept {
    const auto getter = g_getter.load(std::memory_order_acquire);
    if (!getter) return 0;
    uintptr_t gs = 0;
    __try {
        gs = getter(5);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        gs = 0;
    }
    return gs;
}

void BuildFullCrashReport(const EXCEPTION_POINTERS* ep, const SYSTEMTIME& now, DWORD crashingTid, uintptr_t capturedGs, char* out, size_t size) {
    out[0] = '\0';
    char header[512]{};
    _snprintf_s(header, sizeof(header), _TRUNCATE,
        "=== 魔獸爭霸 III 崩潰診斷報告 ===\n時間：%04u-%02u-%02u %02u:%02u:%02u\n行程 PID：%lu  執行緒 TID：%lu",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
        GetCurrentProcessId(), crashingTid);
    Append(out, size, header);

    bool jassOk = false;
    g_jassSection[0] = '\0';
    __try { jassOk = BuildJassReport(g_jassSection, sizeof(g_jassSection), capturedGs); } __except (EXCEPTION_EXECUTE_HANDLER) { jassOk = false; }
    if (g_build > 0) {
        char buildLine[64]{};
        _snprintf_s(buildLine, sizeof(buildLine), _TRUNCATE, "  遊戲組建：%d", g_build);
        Append(out, size, buildLine);
    }
    AppendActiveMapInfo(out, size);

    if (ep && ep->ExceptionRecord) {
        const auto* er = ep->ExceptionRecord;
        char addrStr[224]{};
        FormatAddressWithModule(reinterpret_cast<uintptr_t>(er->ExceptionAddress), addrStr, sizeof(addrStr));
        char exLine[512]{};
        _snprintf_s(exLine, sizeof(exLine), _TRUNCATE,
            "\n\n[原生例外資訊]\n例外代碼：0x%08lX — %s\n例外位址：%s",
            er->ExceptionCode, DescribeExceptionCode(er->ExceptionCode), addrStr);
        Append(out, size, exLine);

        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            const ULONG_PTR opKind = er->ExceptionInformation[0];
            const ULONG_PTR targetAddr = er->ExceptionInformation[1];
            const char* opDesc = (opKind == 0) ? "讀取" : (opKind == 1) ? "寫入" : (opKind == 8) ? "DEP 執行" : "存取";
            char avLine[128]{};
            _snprintf_s(avLine, sizeof(avLine), _TRUNCATE, "\n違規細節：嘗試%s位址 0x%08X 時發生錯誤",
                opDesc, static_cast<unsigned>(targetAddr));
            Append(out, size, avLine);
        }
    }

#ifdef _M_IX86
    if (ep && ep->ContextRecord) {
        const auto* ctx = ep->ContextRecord;
        char regLine[320]{};
        _snprintf_s(regLine, sizeof(regLine), _TRUNCATE,
            "\n暫存器：EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX\n        ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX EIP=%08lX",
            ctx->Eax, ctx->Ebx, ctx->Ecx, ctx->Edx,
            ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp, ctx->Eip);
        Append(out, size, regLine);
        const uintptr_t faultIp = (ep->ExceptionRecord && ep->ExceptionRecord->ExceptionAddress)
            ? reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress)
            : static_cast<uintptr_t>(ctx->Eip);
        AppendEbpBacktrace(faultIp, static_cast<uintptr_t>(ctx->Ebp), out, size);
    }
#endif

    Append(out, size, "\n\n[JASS 虛擬機狀態]\n");
    if (jassOk && g_jassSection[0] != '\0') {
        Append(out, size, g_jassSection);
    } else {
        Append(out, size, "非 JASS 語句錯誤（或 JASS 虛擬機未處於執行中）");
    }

    AppendLuaTraceback(out, size, crashingTid);
}

void EmitCurrentReportAndDialog(const CrashWorkerContext& ctx) {
    SYSTEMTIME now{};
    GetLocalTime(&now);

    bool built = false;
    __try {
        BuildFullCrashReport(ctx.ep, now, ctx.crashingTid, ctx.capturedGs, g_report, sizeof(g_report));
        built = (g_report[0] != '\0');
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        built = false;
    }
    if (!built) {
        strcpy_s(g_report, "非 JASS 語句錯誤（未知原生錯誤）");
    }

    char savedLogRelPath[192]{};
    if (WriteCrashLogToDisk(now, g_report, savedLogRelPath, sizeof(savedLogRelPath)) && savedLogRelPath[0] != '\0') {
        Append(g_report, sizeof(g_report), "\n\n[已自動寫入崩潰日誌] ");
        Append(g_report, sizeof(g_report), savedLogRelPath);
    }

    // Text is UTF-8 (/utf-8 build); show it through the wide API so it renders on any code page.
    g_wideReport[0] = L'\0';
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, g_report, -1, g_wideReport, _countof(g_wideReport)) &&
        !MultiByteToWideChar(CP_UTF8, 0, g_report, -1, g_wideReport, _countof(g_wideReport))) {
        MultiByteToWideChar(CP_ACP, 0, g_report, -1, g_wideReport, _countof(g_wideReport));
    }
    MessageBoxW(nullptr, g_wideReport, L"崩潰追蹤診斷", MB_OK | MB_TOPMOST);
}

DWORD WINAPI StackOverflowReportWorker(LPVOID param) {
    if (const auto* ctx = static_cast<const CrashWorkerContext*>(param)) {
        EmitCurrentReportAndDialog(*ctx);
    }
    return 0;
}

LONG WINAPI Filter(EXCEPTION_POINTERS* ep) {
    if (InterlockedCompareExchange(&g_reporting, 1, 0) == 0) {
        CrashWorkerContext ctx{};
        ctx.ep = ep;
        ctx.crashingTid = GetCurrentThreadId();
        const bool isStackOverflow = ep && ep->ExceptionRecord &&
            ep->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW;
        if (isStackOverflow) {
            ctx.capturedGs = TryCaptureJassGsLightweight();
            HANDLE worker = CreateThread(nullptr, 0, &StackOverflowReportWorker, &ctx, 0, nullptr);
            if (worker) {
                WaitForSingleObject(worker, INFINITE);
                CloseHandle(worker);
            }
        } else {
            EmitCurrentReportAndDialog(ctx);
        }
        InterlockedExchange(&g_reporting, 0);
    }
    const auto previous = g_previous.load(std::memory_order_acquire);
    if (previous) return previous(ep);
    return EXCEPTION_EXECUTE_HANDLER;
}

} // namespace

void SetCrashLogDirectoryForTests(const wchar_t* directory) noexcept {
    if (directory && *directory) {
        wcsncpy_s(g_testCrashLogDir, directory, _TRUNCATE);
    } else {
        g_testCrashLogDir[0] = L'\0';
    }
}

const uint8_t* FindString(const Sections& s, const char* str, size_t len) {
    char buf[256];
    if (len + 1 <= sizeof(buf)) {
        buf[0] = 0;
        memcpy(buf + 1, str, len);
        if (auto p = MemFind(s.rdata, buf, len + 1)) return p + 1;
        if (auto p = MemFind(s.data, buf, len + 1)) return p + 1;
    }
    if (auto p = MemFind(s.rdata, str, len)) return p;
    return MemFind(s.data, str, len);
}

const uint8_t* FindDwordRef(const Range& text, uint32_t value) { return MemFind(text, &value, sizeof(value)); }

int FindBuild(const Sections& s) {
    static const char tag[] = "Warcraft III (build ";
    const size_t n = sizeof(tag) - 1;
    const uint8_t* p = MemFind(s.rdata, tag, n);
    const Range* r = &s.rdata;
    if (!p) { p = MemFind(s.data, tag, n); r = &s.data; }
    if (!p) return 0;
    uint64_t value = 0;
    for (p += n; p < r->end && *p >= '0' && *p <= '9'; ++p) {
        value = value * 10u + static_cast<uint64_t>(*p - '0');
        if (value > static_cast<uint64_t>(INT_MAX)) {
            value = static_cast<uint64_t>(INT_MAX);
            break;
        }
    }
    return static_cast<int>(value);
}

void FormatOp(const uint8_t op[8], NameResolver nameOf, void* ctx, char* out, size_t size) {
    const uint32_t arg = *reinterpret_cast<const uint32_t*>(op + 4);
    const unsigned b1 = op[1], b2 = op[2];
    char nameScratch[768];
    auto name = [&]() { return NormalizeUtf8Symbol(nameOf(arg, ctx), nameScratch, sizeof(nameScratch)); };
    static const char* const plain[] = {
        "整數轉實數", "邏輯與判斷", "邏輯或判斷", "等於判斷", "不等於判斷", "小於等於判斷", "大於等於判斷", "小於判斷", "大於判斷",
        "加法運算", "減法運算", "乘法運算", "除法運算", "取餘運算", "負數運算", "邏輯取反運算", "回傳",
        "跳轉至目標語句", "若為真跳轉", "若為假跳轉", "跳轉" }; // opcodes 0x17..0x2b
    switch (op[3]) {
    case 0x01: _snprintf_s(out, size, _TRUNCATE, "程式結束"); break;
    case 0x03: _snprintf_s(out, size, _TRUNCATE, "定義函式：%s", name()); break;
    case 0x04: _snprintf_s(out, size, _TRUNCATE, "函式結束"); break;
    case 0x05: _snprintf_s(out, size, _TRUNCATE, "宣告區域變數：%s", name()); break;
    case 0x06: _snprintf_s(out, size, _TRUNCATE, "宣告全域變數：%s", name()); break;
    case 0x07: _snprintf_s(out, size, _TRUNCATE, "宣告全域常數：%s", name()); break;
    case 0x08: _snprintf_s(out, size, _TRUNCATE, "將函式%d號參數賦值給變數%s", b1, name()); break;
    case 0x0b: _snprintf_s(out, size, _TRUNCATE, "清除堆疊內容"); break;
    case 0x0c: _snprintf_s(out, size, _TRUNCATE, "為%d號暫存器賦值%X", b2, arg); break;
    case 0x0d: _snprintf_s(out, size, _TRUNCATE, "設定函式回傳值為%d號暫存器內容", b1); break;
    case 0x0e: _snprintf_s(out, size, _TRUNCATE, "將變數%s的值存入%d號暫存器", name(), b2); break;
    case 0x0f: _snprintf_s(out, size, _TRUNCATE, "將函式%s轉為CODE", name()); break;
    case 0x10: _snprintf_s(out, size, _TRUNCATE, "取得陣列變數%s的值", name()); break;
    case 0x11: _snprintf_s(out, size, _TRUNCATE, "將%d號暫存器賦值給變數%s", b2, name()); break;
    case 0x12: _snprintf_s(out, size, _TRUNCATE, "設定陣列變數%s的值", name()); break;
    case 0x13: _snprintf_s(out, size, _TRUNCATE, "將%d號暫存器的值壓入堆疊", b2); break;
    case 0x14: _snprintf_s(out, size, _TRUNCATE, "彈出堆疊"); break;
    case 0x15: _snprintf_s(out, size, _TRUNCATE, "呼叫原生函式：%s", name()); break;
    case 0x16: _snprintf_s(out, size, _TRUNCATE, "呼叫JASS函式：%s", name()); break;
    default:
        if (op[3] >= 0x17 && op[3] <= 0x2b) _snprintf_s(out, size, _TRUNCATE, "%s", plain[op[3] - 0x17]);
        else _snprintf_s(out, size, _TRUNCATE, "未定義語句");
    }
}

const char* Install() {
    if (InterlockedExchange(&g_installed, 1)) return nullptr;
    if (GetModuleHandleW(L"Game.dll") != nullptr) {
        Resolve();
    }
    g_previous.store(SetUnhandledExceptionFilter(&Filter), std::memory_order_release);
    return nullptr;
}

} // namespace JassDebug

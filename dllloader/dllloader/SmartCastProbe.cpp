#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include "GameChatState.h"
#include "SmartCastProbe.h"

namespace SmartCastProbe {
namespace {
constexpr DWORD kGameUi = 0xBE6350, kIsChatting = 0xBDAA14;
uintptr_t g_game = 0;
HHOOK g_hook = nullptr;
std::wstring g_path;
int g_index = 0;

std::wstring Utf8ToWidePath(const std::string& utf8) {
    if (utf8.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (len <= 0) {
        cp = CP_ACP;
        flags = 0;
        len = MultiByteToWideChar(CP_ACP, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    }
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(cp, flags, utf8.data(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

bool CopyBlock(uintptr_t address, DWORD* out, size_t count) {
    __try {
        for (size_t i = 0; i < count; ++i) out[i] = reinterpret_cast<const DWORD*>(address)[i];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void DumpBlock(FILE* f, const char* name, uintptr_t address, size_t bytes) {
    static DWORD buf[0x800 / 4];
    const size_t count = bytes / 4;
    fprintf(f, "[%s] @%08X\n", name, static_cast<unsigned>(address));
    if (!address || !CopyBlock(address, buf, count)) { fprintf(f, "  <unreadable>\n"); return; }
    for (size_t i = 0; i < count; i += 8) {
        fprintf(f, "  +%03X:", static_cast<unsigned>(i * 4));
        for (size_t j = i; j < i + 8 && j < count; ++j) fprintf(f, " %08X", static_cast<unsigned>(buf[j]));
        fputc('\n', f);
    }
}

uintptr_t ReadPtr(uintptr_t address) {
    DWORD v = 0;
    return address && CopyBlock(address, &v, 1) ? v : 0;
}

void Snapshot() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_path.c_str(), L"a") || !f) return;
    POINT cursor{}; GetCursorPos(&cursor);
    fprintf(f, "===== SNAPSHOT %d tick=%lu cursor=%ld,%ld chatting=%08X =====\n", ++g_index, GetTickCount(),
        cursor.x, cursor.y, static_cast<unsigned>(ReadPtr(g_game + kIsChatting)));
    const uintptr_t ui = ReadPtr(g_game + kGameUi);
    DumpBlock(f, "CGameUI", ui, 0x800);
    const struct { const char* name; DWORD offset; } children[] = {
        { "ui+23C", 0x23C }, { "ui+3BC(world)", 0x3BC }, { "ui+3E8", 0x3E8 }, { "ui+3FC", 0x3FC }, { "ui+420", 0x420 },
    };
    for (const auto& c : children) DumpBlock(f, c.name, ReadPtr(ui + c.offset), 0x400);
    fclose(f);
    MessageBeep(MB_OK);
}

bool IsProbeForeground(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    const HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD fgPid = 0, msgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    GetWindowThreadProcessId(hwnd, &msgPid);
    if (fgPid != GetCurrentProcessId() || msgPid != GetCurrentProcessId()) return false;
    const HWND fgRoot = GetAncestor(fg, GA_ROOT);
    const HWND msgRoot = GetAncestor(hwnd, GA_ROOT);
    return fg == hwnd || (fgRoot && msgRoot && fgRoot == msgRoot);
}

LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && w == PM_REMOVE && l) {
        auto* msg = reinterpret_cast<MSG*>(l);
        if (msg->message == WM_KEYDOWN && msg->wParam == VK_F9 &&
            (GetKeyState(VK_CONTROL) & 0x8000) &&
            !((GetKeyState(VK_MENU) | GetKeyState(VK_SHIFT) | GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) &&
            !(msg->lParam & (1 << 30)) &&
            IsProbeForeground(msg->hwnd) &&
            GameChatState::Query(g_game).Closed()) {
            Snapshot();
            msg->message = WM_NULL;
        }
    }
    return CallNextHookEx(g_hook, code, w, l);
}
} // namespace

const char* Initialize(const std::string& basePath) {
    if (g_hook) return nullptr;
    const HMODULE game = GetModuleHandleW(L"Game.dll");
    if (!game) return "Smart cast probe: Game.dll not loaded";
    const std::wstring wideBase = Utf8ToWidePath(basePath.empty() ? std::string(".") : basePath);
    if (wideBase.empty()) return "Smart cast probe: invalid base path";
    g_game = reinterpret_cast<uintptr_t>(game);
    const std::wstring logsDir = wideBase + L"\\Logs";
    CreateDirectoryW(logsDir.c_str(), nullptr);
    g_path = logsDir + L"\\smartcast-probe.txt";
    g_hook = SetWindowsHookExW(WH_GETMESSAGE, Hook, nullptr, GetCurrentThreadId());
    return g_hook ? nullptr : "Smart cast probe: message hook failed";
}
} // namespace SmartCastProbe


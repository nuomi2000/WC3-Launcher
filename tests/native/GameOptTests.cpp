#include "../../dllloader/dllloader/GameOptCore.cpp"

#include <cstring>
#include <iostream>

extern int (__fastcall* orgGetPathName)(char*, DWORD, DWORD, float, char*, int);
int __fastcall GetPathName(char*, DWORD, DWORD, float, char*, int);
static int __fastcall FakePath(char*, DWORD, DWORD, float, char*, int) { return 42; }

extern HANDLE (WINAPI* g_orgCreateEventA)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCSTR);
extern int (WINAPI* g_orgBind)(uintptr_t s, const void* name, int namelen);
extern int (WINAPI* g_orgSendTo)(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen);
extern int (WINAPI* g_fnGetSockOpt)(uintptr_t s, int level, int optname, char* optval, int* optlen);
extern int (WINAPI* g_fnSetSockOpt)(uintptr_t s, int level, int optname, const char* optval, int optlen);
extern uint16_t g_boundTcpPort;
extern std::atomic<bool> g_multiInstanceActive;
extern std::atomic<bool> g_ws2Hooked;
extern bool g_bindHooked;
extern bool g_sendToHooked;
HANDLE WINAPI CreateEventAHook(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCSTR);
int WINAPI BindHook(uintptr_t s, const void* name, int namelen);
int WINAPI SendToHook(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen);
extern std::atomic<bool> g_unlockOpenGlPending;
extern HGLRC g_unlockOpenGlAppliedCtx;
extern HGLRC g_unlockOpenGlFailedCtx;
extern HGLRC (*g_unlockGlContextFn)();
extern bool (*g_unlockGlSwapZeroFn)();
extern DWORD (__fastcall* g_orgDrawCall)(DWORD ecx, DWORD edx, DWORD unk);
DWORD __fastcall DrawCallHook(DWORD ecx, DWORD edx, DWORD unk);
bool TryApplyUnlockOpenGl() noexcept;

namespace {
int g_fakeSockType = 1;
int g_lastReuseVal = -1;
int g_bindFailCount = 0;
int g_bindCallCount = 0;
DWORD g_bindFailError = 0;
uint16_t g_lastSentPort = 0;
uint32_t g_lastSentAddr = 0;

HANDLE WINAPI FakeCreateEventA(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCSTR) {
    SetLastError(ERROR_ALREADY_EXISTS);
    return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x1234));
}

int WINAPI FakeGetSockOpt(uintptr_t, int, int, char* optval, int* optlen) {
    if (!optval || !optlen || *optlen < 4) return -1;
    *reinterpret_cast<int*>(optval) = g_fakeSockType;
    *optlen = 4;
    return 0;
}

int WINAPI FakeSetSockOpt(uintptr_t, int, int, const char* optval, int optlen) {
    if (optval && optlen >= 4) g_lastReuseVal = *reinterpret_cast<const int*>(optval);
    return 0;
}

int WINAPI FakeBind(uintptr_t, const void*, int) {
    ++g_bindCallCount;
    if (g_bindFailCount > 0) {
        --g_bindFailCount;
        SetLastError(g_bindFailError);
        return -1;
    }
    SetLastError(0);
    return 0;
}

int WINAPI FakeSendTo(uintptr_t, const char* buf, int len, int, const void* to, int tolen) {
    if (buf && len >= 6) {
        std::memcpy(&g_lastSentPort, buf + len - 2, sizeof(uint16_t));
    }
    if (to && tolen >= 16) {
        std::memcpy(&g_lastSentAddr, static_cast<const char*>(to) + 4, sizeof(uint32_t));
    }
    return len;
}

HGLRC g_fakeGlCtx = nullptr;
unsigned g_fakeGlSwaps = 0;
bool g_fakeGlSwapResult = true;
unsigned g_fakeDrawCalls = 0;
HGLRC FakeGlCtx() { return g_fakeGlCtx; }
bool FakeGlSwapZero() { ++g_fakeGlSwaps; return g_fakeGlSwapResult; }
DWORD __fastcall FakeOrigDraw(DWORD, DWORD, DWORD) { ++g_fakeDrawCalls; return 77u; }
}

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* name) { std::cout << (ok ? "PASS " : "FAIL ") << name << '\n'; if (!ok) ++failures; };
    g_settings = WarcraftHelperSettings::Parse(nlohmann::json::parse(R"({"UnlockFPS":false,"ShowFPS":false,"WideScreen":false,"AutoFullScreen":true,"UnlockMapSize":false,"ShowHPBar":true,"AutoSaveReplay":false,"FpsLimit":false,"TargetFps":144})"));
    auto* config = GetConfig();
    check(!config->m_runtimeWideScreenToggle,"unconfigured helper projection hotkeys remain disabled by default");
    g_settings.runtimeWideScreenToggle=true;Config prepared;
    check(prepared.m_runtimeWideScreenToggle&&!prepared.m_wideScreen,"derived hotkey preparation reaches upstream Config while preserving the disabled widescreen setting");
    g_settings.runtimeWideScreenToggle=false;
    check(!config->m_unlockFps && !config->m_showFps && !config->m_wideScreen && config->m_fullScreen &&
        !config->m_unlockMapSize && config->m_showHpBar && !config->m_autoRep && !config->m_fpsLimit && config->m_targetFps == 144,
        "launcher options reach actual upstream Config without reading INI");
    const char* error = WarcraftHelperIntegration::Initialize(g_settings);
    check(error && !g_started && !GetGameInstance()->GetGameDllBase(), "integrated helper refuses a non-game process before installing patches");
    check(!WarcraftHelperIntegration::RestoreDeferredFeatures(WarcraftHelperSettings{}) && !g_started && !GetGameInstance()->GetGameDllBase(),
        "deferred feature fallback performs no work when the helper was not initialized in a verified game");
    FpsLimiter limiter; limiter.Start();
    check(!g_started, "disabled FPS limiter performs no game memory reads in a non-game host");
    orgGetPathName = FakePath;
    char name[] = "map.w3x", destination[32]{};
    check(GetPathName(name, 0, 0, 0, nullptr, 0) == 42, "path fix forwards null output safely");
    destination[0] = 'X';
    check(GetPathName(name, 0, 0, 0, destination, 0) == 42 && destination[0] == 'X', "zero-sized path output is never written");
    check(GetPathName(name, 0, 0, 0, destination, sizeof(destination)) == 42 && std::string(destination) == name,
        "path fix substitutes converted map path and preserves original return value");
    BYTE* memory = static_cast<BYTE*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!memory) return 1;
    DWORD previous; VirtualProtect(memory, 4096, PAGE_EXECUTE_READ, &previous);
    BYTE replacement[] = { 0xCC, 0xC3 };
    Game::PatchMemory(reinterpret_cast<uintptr_t>(memory), replacement, 2);
    MEMORY_BASIC_INFORMATION info{}; VirtualQuery(memory, &info, sizeof(info));
    check(memory[0] == 0xCC && memory[1] == 0xC3 && info.Protect == PAGE_EXECUTE_READ, "patch helper writes bytes and restores executable protection");
    Game::WriteNOP(memory, 2); Game::WriteBytes(memory + 1, 0xC3);
    check(memory[0] == 0x90 && memory[1] == 0xC3, "NOP and single-byte patch helpers update the intended bytes");
    VirtualFree(memory, 0, MEM_RELEASE);

    // MultiInstance: verify existing handle release, CreateEventA hook, and LAN socket hooks
    HANDLE hExisting = CreateEventA(nullptr, FALSE, FALSE, "Warcraft III Game Application");
    check(hExisting != nullptr, "creates Warcraft III Game Application event for multi-instance test");
    MultiInstance::ReleaseExistingGameApplicationEvent();
    HANDLE hSecond = OpenEventA(SYNCHRONIZE, FALSE, "Warcraft III Game Application");
    check(hSecond == nullptr, "ReleaseExistingGameApplicationEvent closes existing singleton event handle");
    if (hSecond) CloseHandle(hSecond);

    g_orgCreateEventA = FakeCreateEventA;
    CreateEventAHook(nullptr, FALSE, FALSE, "Warcraft III Game Application");
    check(GetLastError() == 0, "CreateEventAHook clears ERROR_ALREADY_EXISTS for Warcraft III Game Application");
    CreateEventAHook(nullptr, FALSE, FALSE, "Other Event");
    check(GetLastError() == ERROR_ALREADY_EXISTS, "CreateEventAHook preserves last error for unrelated events");

    g_fnGetSockOpt = FakeGetSockOpt;
    g_fnSetSockOpt = FakeSetSockOpt;
    g_orgBind = FakeBind;
    g_orgSendTo = FakeSendTo;
    uint8_t sockAddr[16]{};
    sockAddr[0] = 2; // AF_INET
    sockAddr[2] = 0x17; sockAddr[3] = 0xE0; // htons(6112)
    g_fakeSockType = 2; // SOCK_DGRAM
    g_lastReuseVal = -1;
    check(BindHook(1, sockAddr, 16) == 0 && g_lastReuseVal == 1, "BindHook enables SO_REUSEADDR on UDP port 6112");

    g_fakeSockType = 1; // SOCK_STREAM
    g_bindFailCount = 2; // 6112 and 6113 busy -> binds to 6114
    g_bindFailError = 10048; // WSAEADDRINUSE
    g_bindCallCount = 0;
    check(BindHook(1, sockAddr, 16) == 0 && g_boundTcpPort == 6114 && g_lastReuseVal == 0 && g_bindCallCount == 3,
        "BindHook increments busy TCP host port and records bound port");

    // Round 26 P1-04: non-WC3 port must not alter g_boundTcpPort or trigger multi-port probing
    uint8_t otherPortAddr[16]{};
    otherPortAddr[0] = 2; // AF_INET
    otherPortAddr[2] = 0x30; otherPortAddr[3] = 0x39; // htons(12345)
    g_bindFailCount = 1;
    g_bindFailError = 10048;
    g_bindCallCount = 0;
    check(BindHook(1, otherPortAddr, 16) == -1 && g_boundTcpPort == 6114 && g_bindCallCount == 1,
        "Round 26 P1-04 BindHook leaves non-WC3 TCP port untouched and skips port-probing");

    // Round 26 P1-04: non-WSAEADDRINUSE/WSAEACCES bind error on WC3 port must stop immediately
    g_bindFailCount = 5;
    g_bindFailError = 10022; // WSAEINVAL
    g_bindCallCount = 0;
    check(BindHook(1, sockAddr, 16) == -1 && g_bindCallCount == 1 && g_boundTcpPort == 6114,
        "Round 26 P1-04 BindHook stops immediately on non-address-conflict Winsock error");
    g_bindFailCount = 0;
    g_bindFailError = 0;

    uint8_t lanPacket[8] = { 0xF7, 0x30, 0x08, 0x00, 0x11, 0x22, 0xE0, 0x17 };
    check(SendToHook(1, reinterpret_cast<const char*>(lanPacket), 8, 0, sockAddr, 16) == 8 &&
        g_lastSentPort == 6114 && g_lastSentAddr == 0xFFFFFFFFu,
        "SendToHook rewrites W3GS_GAMEINFO LAN broadcast packet port to bound TCP port");

    uint8_t unicastSockAddr[16]{};
    unicastSockAddr[0] = 2; // AF_INET
    unicastSockAddr[4] = 10; unicastSockAddr[5] = 0; unicastSockAddr[6] = 1; unicastSockAddr[7] = 255; // 10.0.1.255
    uint8_t otherPacket[8] = { 0xF7, 0x2F, 0x08, 0x00, 0, 0, 0, 0 };
    SendToHook(1, reinterpret_cast<const char*>(otherPacket), 8, 0, unicastSockAddr, 16);
    check(g_lastSentAddr == 0xFF01000Au,
        "SendToHook preserves .255 unicast destination address on non-W3GS_GAMEINFO UDP packets");

    // Round 11: Game::InlineHook strong exception safety & MultiInstance::EnsureWinsockHooks RAII lock + retry resilience
    {
        BYTE* tinyStub = static_cast<BYTE*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (tinyStub) {
            tinyStub[0] = 0xC3; // 1-byte ret followed by 0x00 (unhookable 5-byte JMP -> ERROR_INVALID_BLOCK)
            void* preservedCb = reinterpret_cast<void*>(static_cast<uintptr_t>(0x12345678u));
            bool threw = false;
            try {
                Game::InlineHook(tinyStub, reinterpret_cast<void*>(&FakeBind), preservedCb);
            } catch (const std::exception&) {
                threw = true;
            }
            check(threw && preservedCb == reinterpret_cast<void*>(static_cast<uintptr_t>(0x12345678u)),
                "Round 11 Game::InlineHook throws cleanly on unhookable target without mutating callBackFuncAddr");
            VirtualFree(tinyStub, 0, MEM_RELEASE);
        }

        HMODULE hWs2 = LoadLibraryW(L"ws2_32.dll");
        auto* pBindBytes = hWs2 ? reinterpret_cast<BYTE*>(GetProcAddress(hWs2, "bind")) : nullptr;
        auto* pSendToBytes = hWs2 ? reinterpret_cast<BYTE*>(GetProcAddress(hWs2, "sendto")) : nullptr;
        if (pBindBytes && pSendToBytes) {
            DWORD oldProt = 0;
            BYTE savedBind[8]{};
            std::memcpy(savedBind, pBindBytes, sizeof(savedBind));
            if (VirtualProtect(pBindBytes, sizeof(savedBind), PAGE_EXECUTE_READWRITE, &oldProt)) {
                pBindBytes[0] = 0xC3;
                pBindBytes[1] = 0x00;
                pBindBytes[2] = 0x00;
                pBindBytes[3] = 0x00;
                pBindBytes[4] = 0x00;
                FlushInstructionCache(GetCurrentProcess(), pBindBytes, sizeof(savedBind));

                g_orgBind = nullptr;
                g_orgSendTo = nullptr;
                g_multiInstanceActive.store(true, std::memory_order_release);
                // First call fails on bind, succeeds on sendto, must release g_ws2HookLock and swallow exception
                MultiInstance::EnsureWinsockHooks(true);
                void* firstSendToTramp = reinterpret_cast<void*>(g_orgSendTo);
                // Second call on same thread would self-deadlock without ScopedSrwExclusive or double-hook sendto without g_sendToHooked!
                MultiInstance::EnsureWinsockHooks(true);
                bool partialSafe = (g_orgBind == nullptr) &&
                                   (firstSendToTramp != nullptr) &&
                                   (reinterpret_cast<void*>(g_orgSendTo) == firstSendToTramp) &&
                                   !g_ws2Hooked.load(std::memory_order_acquire);

                // Restore bind prologue and verify third call completes bind hook without touching sendto trampoline
                std::memcpy(pBindBytes, savedBind, sizeof(savedBind));
                FlushInstructionCache(GetCurrentProcess(), pBindBytes, sizeof(savedBind));
                VirtualProtect(pBindBytes, sizeof(savedBind), oldProt, &oldProt);

                MultiInstance::EnsureWinsockHooks(true);
                bool recovered = g_ws2Hooked.load(std::memory_order_acquire) &&
                                 (g_orgBind != nullptr) &&
                                 (reinterpret_cast<void*>(g_orgSendTo) == firstSendToTramp);

                void* bindCb = reinterpret_cast<void*>(g_orgBind);
                void* sendToCb = reinterpret_cast<void*>(g_orgSendTo);
                if (bindCb) Game::TryDetachHook(bindCb, reinterpret_cast<void*>(&BindHook));
                if (sendToCb) Game::TryDetachHook(sendToCb, reinterpret_cast<void*>(&SendToHook));
                g_multiInstanceActive.store(false, std::memory_order_release);

                check(partialSafe && recovered,
                    "Round 11 MultiInstance::EnsureWinsockHooks releases SRWLOCK on partial Detours failure without self-deadlock or sendto double-hook");
            }
        }
    }

    WarcraftHelperIntegration::RequestStop();
    // R-02: UnlockFPS OpenGL deferred retry & HGLRC recreation via DrawCallHook
    {
        const auto savedCtxFn = g_unlockGlContextFn;
        const auto savedSwapFn = g_unlockGlSwapZeroFn;
        const auto savedOrgDraw = g_orgDrawCall;
        g_unlockGlContextFn = &FakeGlCtx;
        g_unlockGlSwapZeroFn = &FakeGlSwapZero;
        g_orgDrawCall = &FakeOrigDraw;
        g_unlockOpenGlAppliedCtx = nullptr;
        g_unlockOpenGlPending.store(false, std::memory_order_release);
        g_fakeGlCtx = nullptr;
        g_fakeGlSwaps = 0;
        g_fakeGlSwapResult = true;
        g_fakeDrawCalls = 0;
        GetConfig()->m_fpsLimit.store(false, std::memory_order_release);

        UnlockFPS unlockPlugin;
        unlockPlugin.ResetOpenGL();
        const bool pendingNoCtx = g_unlockOpenGlPending.load(std::memory_order_acquire) &&
                                  g_unlockOpenGlAppliedCtx == nullptr && g_fakeGlSwaps == 0;

        g_fakeGlCtx = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0xA001));
        const DWORD r1 = DrawCallHook(0, 0, 0);
        const bool appliedOnFirstDraw = (r1 == 77u && g_fakeGlSwaps == 1 && g_unlockOpenGlAppliedCtx == g_fakeGlCtx);

        for (int i = 0; i < 8; ++i) DrawCallHook(0, 0, 0);
        const bool steadyZeroExtra = (g_fakeGlSwaps == 1 && g_fakeDrawCalls == 9);

        g_fakeGlCtx = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0xA002));
        DrawCallHook(0, 0, 0);
        const bool reappliedOnNewCtx = (g_fakeGlSwaps == 2 && g_unlockOpenGlAppliedCtx == g_fakeGlCtx);

        // L-2: Failed wglSwapIntervalEXT(0) is latched per HGLRC without retrying every frame.
        g_fakeGlCtx = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0xB001));
        g_fakeGlSwapResult = false;
        const unsigned swapsBeforeFail = g_fakeGlSwaps;
        for (int i = 0; i < 20; ++i) DrawCallHook(0, 0, 0);
        const bool failLatched = (g_fakeGlSwaps == swapsBeforeFail + 1);
        g_fakeGlCtx = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0xB002));
        g_fakeGlSwapResult = true;
        DrawCallHook(0, 0, 0);
        const bool recoveredNewCtx = (g_fakeGlSwaps == swapsBeforeFail + 2 && g_unlockOpenGlAppliedCtx == g_fakeGlCtx);

        g_unlockOpenGlPending.store(false, std::memory_order_release);
        g_unlockOpenGlAppliedCtx = nullptr;
        g_unlockOpenGlFailedCtx = nullptr;
        g_unlockGlContextFn = savedCtxFn;
        g_unlockGlSwapZeroFn = savedSwapFn;
        g_orgDrawCall = savedOrgDraw;

        check(pendingNoCtx && appliedOnFirstDraw && steadyZeroExtra && reappliedOnNewCtx && failLatched && recoveredNewCtx,
            "R-02 / L-2 UnlockFPS OpenGL defers until ready HGLRC, latches failed context once per HGLRC, and reapplies on new context");
    }
    return failures ? 1 : 0;
}

#include "GameOptCore.h"
#include "CodePatchThreads.h"
#include "FramePacer.h"
#include "GameWindowControlsBridge.h"
#include "LoaderDetourUtils.h"
#include "LoaderWinUtils.h"
#include <cmath>
#include <cstring>
#include <d3d9.h>
#include <exception>
#include <immintrin.h>
#include <intrin.h>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#pragma comment(lib, "opengl32.lib")

namespace {
template <typename Entry, size_t N>
const Entry* FindByVersion(const Entry (&table)[N], Version ver) noexcept {
    for (const auto& entry : table) {
        if (entry.ver == ver) return &entry;
    }
    return nullptr;
}

template <typename WriteFn>
bool PatchCodeBytes(void* address, size_t size, WriteFn&& writeFn, const char* pauseErr = nullptr, const char* protErr = nullptr) {
    if (!address || !size) return true;
    const CodePatchThreads::Range range{ reinterpret_cast<uintptr_t>(address), size };
    CodePatchThreads::Pause paused;
    if (!paused.Stop(&range, 1)) {
        if (pauseErr) throw std::runtime_error(pauseErr);
        return false;
    }
    DWORD oldProtection = 0;
    if (!VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &oldProtection)) {
        paused.Resume();
        if (protErr) throw std::runtime_error(protErr);
        return false;
    }
    writeFn();
    VirtualProtect(address, size, oldProtection, &oldProtection);
    FlushInstructionCache(GetCurrentProcess(), address, size);
    return true;
}
} // namespace

Game* GetGameInstance() {
    static auto* game = new Game();
    return game;
}

Game::Game() {
    m_gamedllHandle = GetModuleHandleA("Game.dll");
    m_gamedllBase = reinterpret_cast<DWORD>(m_gamedllHandle);
    uint16_t major = 0, minor = 0, revision = 0;
    if (!LoaderWinUtils::ReadModuleFixedVersion(static_cast<HMODULE>(m_gamedllHandle), &major, &minor, nullptr, &revision)) return;
    if (major != 1) return;
    if ((minor == 20 && revision == 6074) || (minor == 24 && revision == 6387) ||
        (minor == 26 && revision == 6401) || (minor == 27 && (revision == 52240 || revision == 7085))) {
        m_war3Version = static_cast<Version>(revision);
    }
}
Game::~Game() = default;

DWORD Game::GetGameDllBase() { return m_gamedllBase; }

void Game::Hook(void* oldFuncAddr, void* newFuncAddr) {
    if (oldFuncAddr) LoaderDetourUtils::AttachOne(oldFuncAddr, newFuncAddr);
}

void Game::InlineHook(void* oldFuncAddr, void* newFuncAddr, void*& callBackFuncAddr) {
    if (!oldFuncAddr) return;
    void* const previous = callBackFuncAddr;
    callBackFuncAddr = oldFuncAddr;
    if (LoaderDetourUtils::AttachOne(callBackFuncAddr, newFuncAddr) != NO_ERROR) {
        callBackFuncAddr = previous;
        throw std::runtime_error("WarcraftHelper hook failed");
    }
}

void Game::DetachHook(void* oldFuncAddr, void* newFuncAddr) {
    if (oldFuncAddr) LoaderDetourUtils::DetachOne(oldFuncAddr, newFuncAddr);
}

bool Game::TryDetachHook(void*& callback, void* replacement) {
    return !callback || LoaderDetourUtils::DetachOne(callback, replacement) == NO_ERROR;
}

void Game::PatchMemory(uintptr_t address, unsigned char* bytes, uint32_t size) {
    if (!address || !bytes || !size) return;
    PatchCodeBytes(reinterpret_cast<void*>(address), size,
        [&]() { std::memcpy(reinterpret_cast<void*>(address), bytes, size); },
        "WarcraftHelper patch thread pause failed", "WarcraftHelper patch protection failed");
}

void Game::WriteNOP(void* address, DWORD count) {
    PatchCodeBytes(address, count, [&]() { std::memset(address, 0x90, count); });
}

void Game::WriteBytes(void* address, BYTE data) {
    PatchCodeBytes(address, 1, [&]() { *static_cast<BYTE*>(address) = data; });
}

namespace {
bool HasAvx2Runtime() noexcept {
    static const bool supported = []() noexcept {
        int info[4]{};
        __cpuid(info, 0);
        if (info[0] < 7) return false;
        __cpuid(info, 1);
        const bool osxsave = (info[2] & (1 << 27)) != 0;
        const bool avx = (info[2] & (1 << 28)) != 0;
        if (!osxsave || !avx) return false;
        if ((_xgetbv(0) & 0x6ULL) != 0x6ULL) return false;
        __cpuidex(info, 7, 0);
        return (info[1] & (1 << 5)) != 0;
    }();
    return supported;
}

__declspec(noinline) const unsigned char* SearchPatternAvx2(
    const unsigned char* data,
    size_t len,
    const unsigned char* pat,
    size_t patLen) noexcept {
    const __m256i vFirst = _mm256_set1_epi8(static_cast<char>(pat[0]));
    const __m256i vLast = _mm256_set1_epi8(static_cast<char>(pat[patLen - 1]));
    const size_t limit = len - patLen + 1;
    size_t i = 0;
    for (; i + 32 <= limit; i += 32) {
        const __m256i bFirst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + i));
        const __m256i bLast = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + i + patLen - 1));
        uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8(
            _mm256_and_si256(_mm256_cmpeq_epi8(bFirst, vFirst), _mm256_cmpeq_epi8(bLast, vLast))));
        while (mask != 0u) {
            unsigned long bit = 0;
            _BitScanForward(&bit, mask);
            if (patLen <= 2 || std::memcmp(data + i + bit + 1, pat + 1, patLen - 2) == 0) {
                return data + i + bit;
            }
            mask &= (mask - 1u);
        }
    }
    while (i < limit) {
        const auto* hit = static_cast<const unsigned char*>(std::memchr(data + i, pat[0], limit - i));
        if (!hit) return nullptr;
        if (patLen == 1 || std::memcmp(hit + 1, pat + 1, patLen - 1) == 0) return hit;
        i = static_cast<size_t>(hit - data) + 1;
    }
    return nullptr;
}

const unsigned char* SearchPatternRegion(
    const unsigned char* data,
    size_t len,
    const unsigned char* pat,
    size_t patLen) noexcept {
    if (patLen == 0 || len < patLen) return nullptr;
    if (patLen >= 2 && len >= patLen + 31 && HasAvx2Runtime()) {
        return SearchPatternAvx2(data, len, pat, patLen);
    }
    const size_t limit = len - patLen + 1;
    size_t i = 0;
    while (i < limit) {
        const auto* hit = static_cast<const unsigned char*>(std::memchr(data + i, pat[0], limit - i));
        if (!hit) return nullptr;
        if (patLen == 1 || std::memcmp(hit + 1, pat + 1, patLen - 1) == 0) return hit;
        i = static_cast<size_t>(hit - data) + 1;
    }
    return nullptr;
}
} // namespace

DWORD Game::SearchPatterns(void* pattern, DWORD patternLen, DWORD searchStart, DWORD searchEnd) {
    if (!pattern || !patternLen || searchEnd < searchStart || searchEnd - searchStart < patternLen) return 0;
    const auto* pat = static_cast<const unsigned char*>(pattern);
    const auto isReadableProtect = [](DWORD protect) noexcept {
        if (protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
        const DWORD b = protect & 0xFF;
        return b == PAGE_READONLY || b == PAGE_READWRITE || b == PAGE_WRITECOPY ||
               b == PAGE_EXECUTE_READ || b == PAGE_EXECUTE_READWRITE || b == PAGE_EXECUTE_WRITECOPY;
    };

    uintptr_t cursor = searchStart;
    const uintptr_t end = searchEnd;
    while (cursor <= end - patternLen) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi))) break;
        const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cursor) break;

        if (mbi.State == MEM_COMMIT && isReadableProtect(mbi.Protect)) {
            const uintptr_t validStart = cursor;
            uintptr_t validEnd = (regionEnd < end) ? regionEnd : end;
            uintptr_t probe = regionEnd;
            while (probe < end) {
                MEMORY_BASIC_INFORMATION nextMbi{};
                if (!VirtualQuery(reinterpret_cast<const void*>(probe), &nextMbi, sizeof(nextMbi))) break;
                const uintptr_t nextEnd = reinterpret_cast<uintptr_t>(nextMbi.BaseAddress) + nextMbi.RegionSize;
                if (nextEnd <= probe || nextMbi.State != MEM_COMMIT || !isReadableProtect(nextMbi.Protect)) break;
                validEnd = (nextEnd < end) ? nextEnd : end;
                probe = nextEnd;
            }
            if (validEnd >= validStart && validEnd - validStart >= patternLen) {
                if (const unsigned char* found = SearchPatternRegion(
                        reinterpret_cast<const unsigned char*>(validStart),
                        static_cast<size_t>(validEnd - validStart),
                        pat,
                        static_cast<size_t>(patternLen))) {
                    return static_cast<DWORD>(reinterpret_cast<uintptr_t>(found));
                }
            }
            if (probe <= cursor) break;
            cursor = probe;
        } else {
            cursor = regionEnd;
        }
    }
    return 0;
}

HWND Game::GetGameWindow() {
    static std::atomic<DWORD> s_lastVerifyTick{0};
    static std::atomic<bool> s_verifiedOnce{false};
    HWND cached = m_hWnd.load(std::memory_order_acquire);
    if (cached) {
        const DWORD now = GetTickCount();
        if (s_verifiedOnce.load(std::memory_order_acquire) &&
            static_cast<DWORD>(now - s_lastVerifyTick.load(std::memory_order_relaxed)) < 250u) {
            return cached;
        }
        if (LoaderWinUtils::IsCurrentProcessWindow(cached)) {
            s_lastVerifyTick.store(now, std::memory_order_relaxed);
            s_verifiedOnce.store(true, std::memory_order_release);
            return cached;
        }
    }
    static SRWLOCK s_searchLock = SRWLOCK_INIT;
    static DWORD s_lastSearchTick = 0;
    static bool s_searched = false;
    LoaderWinUtils::ScopedSrwExclusive guard(s_searchLock);
    cached = m_hWnd.load(std::memory_order_acquire);
    if (LoaderWinUtils::IsCurrentProcessWindow(cached)) {
        s_lastVerifyTick.store(GetTickCount(), std::memory_order_relaxed);
        s_verifiedOnce.store(true, std::memory_order_release);
        return cached;
    }
    cached = nullptr;
    m_hWnd.store(nullptr, std::memory_order_release);
    s_verifiedOnce.store(false, std::memory_order_release);
    const DWORD now = GetTickCount();
    if (!s_searched || now - s_lastSearchTick >= 250) {
        s_searched = true;
        s_lastSearchTick = now;
        cached = LoaderWinUtils::FindWarcraftProcessWindow(GetCurrentProcessId(), true);
        m_hWnd.store(cached, std::memory_order_release);
        if (cached) {
            s_lastVerifyTick.store(now, std::memory_order_relaxed);
            s_verifiedOnce.store(true, std::memory_order_release);
        }
    }
    return cached;
}

Version Game::GetGameVersion() { return m_war3Version; }

bool Game::IsWarcraft() {
    wchar_t path[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
    if (!length || length >= _countof(path)) return false;
    const wchar_t* back = wcsrchr(path, L'\\');
    const wchar_t* fwd = wcsrchr(path, L'/');
    const wchar_t* sep = (back && fwd) ? ((back > fwd) ? back : fwd) : (back ? back : fwd);
    const wchar_t* base = sep ? sep + 1 : path;
    return _wcsicmp(base, L"war3.exe") == 0 || _wcsicmp(base, L"Warcraft III.exe") == 0;
}

Helper::Helper() {
    m_autoRep = new AutoRep();
    m_showHpBar = new ShowHPBar();
    m_plugins = {
        new SizeBypass(), new WideScreen(), new UnlockFPS(), new WindowFixer(),
        m_autoRep, new ShowFPS(), new PathFix(), m_showHpBar,
        new CampaignFix(), new U9Helper(), new ReplayView(), new FpsLimiter(),
        new MultiInstance()
    };
}
Helper::~Helper() = default;

bool Helper::LoadPlugins() {
    auto* game = GetGameInstance();
    if (!game || !game->IsWarcraft() || !game->GetGameDllBase()) return false;
    bool success = true;
    for (size_t i = 0; i < m_plugins.size(); ++i) {
        try {
            m_plugins[i]->Start();
        } catch (const std::exception& error) {
            success = false;
            OutputDebugStringA((std::string("WarcraftHelper plugin ") + std::to_string(i) + ": " + error.what() + "\n").c_str());
        }
    }
    return success;
}

// ---------------- SizeBypass (8 MB map size limit unlock) ----------------
void SizeBypass::Start() {
    if (!GetConfig()->m_unlockMapSize) return;
    struct Row { Version ver; DWORD rva1; DWORD len1; DWORD rva2; DWORD rva3; };
    static constexpr Row kRows[] = {
        {Version::v120e, 0x6DD56D,  7, 0x6EDC9E, 0x6F89B1},
        {Version::v124e, 0x657F83, 11, 0x66F51E, 0x67F400},
        {Version::v126a, 0x6577E3, 11, 0x66ED7E, 0x67EC60},
        {Version::v127a, 0x84F530, 11, 0x85F9B6, 0x872666},
        {Version::v127b, 0x978E20, 11, 0x9892A6, 0x99BF66},
    };
    const auto* row = FindByVersion(kRows, GetGameInstance()->GetGameVersion());
    if (!row) return;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    unsigned char nops[11] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    Game::PatchMemory(base + row->rva1, nops, row->len1);
    Game::PatchMemory(base + row->rva2, nops, 11);
    Game::PatchMemory(base + row->rva3, nops, 11);
}

// ---------------- ShowFPS ----------------
void ShowFPS::Start() {
    if (!GetConfig()->m_showFps) return;
    struct Row { Version ver; DWORD rva; };
    static constexpr Row kRows[] = {
        {Version::v124e, 0x34B248},
        {Version::v126a, 0x34A708},
        {Version::v127a, 0x397E5A},
        {Version::v127b, 0x3B55FA},
    };
    const auto* row = FindByVersion(kRows, GetGameInstance()->GetGameVersion());
    if (!row) return;
    unsigned char enabled[] = {0x01};
    Game::PatchMemory(GetGameInstance()->GetGameDllBase() + row->rva, enabled, 1);
}

// ---------------- UnlockFPS ----------------
namespace {
DWORD (*g_getGameOpt)() = nullptr;
DWORD (__fastcall* g_setGameOptValue)(DWORD pthis, DWORD unused, DWORD idx, DWORD value) = nullptr;
DWORD (__fastcall* g_orgGetD3d9Parameters)(DWORD pthis, DWORD unused, D3DPRESENT_PARAMETERS* params) = nullptr;

DWORD __fastcall GetD3d9ParametersHook(DWORD pthis, DWORD unused, D3DPRESENT_PARAMETERS* params) {
    DWORD result = g_orgGetD3d9Parameters(pthis, unused, params);
    if (params) params->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    return result;
}
} // namespace

void UnlockFPS::Start() {
    if (!GetConfig()->m_unlockFps) return;
    struct Row { Version ver; DWORD getOpt; DWORD setOpt; DWORD patch; DWORD d3d9; DWORD gxType; };
    static constexpr Row kRows[] = {
        {Version::v120e, 0x02A50, 0x02CC0, 0x000000, 0x000000, 0x7FA744},
        {Version::v124e, 0x05720, 0x057F0, 0x62DF9B, 0x000000, 0xA9E764},
        {Version::v126a, 0x05720, 0x057F0, 0x62D7FB, 0x000000, 0xA88724},
        {Version::v127a, 0x23E00, 0x25A70, 0x05FCFB, 0x0EC6B0, 0xB665C8},
        {Version::v127b, 0x40ED0, 0x40FA0, 0x07B7AB, 0x13FED0, 0xCE3D50},
    };
    const Version ver = GetGameInstance()->GetGameVersion();
    const auto* row = FindByVersion(kRows, ver);
    if (!row) return;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    DWORD addr = 0;
    if (ver == Version::v120e) {
        BYTE pattern[] = {0x83, 0xE0, 0xFB, 0x53, 0xBA, 0x11, 0x00, 0x00, 0x00, 0x8B, 0xCE, 0x00};
        HMODULE war3Mod = GetModuleHandleW(nullptr);
        if (!war3Mod) return;
        const uintptr_t war3 = reinterpret_cast<uintptr_t>(war3Mod);
        uintptr_t searchEnd = war3 + 0x100000u;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(war3);
        if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 && dos->e_lfanew < 0x10000) {
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(war3 + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.SizeOfImage > 0) {
                const uintptr_t imageEnd = war3 + nt->OptionalHeader.SizeOfImage;
                if (imageEnd < searchEnd) searchEnd = imageEnd;
            }
        }
        const uintptr_t searchStart = war3 + 0x3DA00u;
        if (searchEnd <= searchStart) return;
        addr = GetGameInstance()->SearchPatterns(pattern, 11, static_cast<DWORD>(searchStart), static_cast<DWORD>(searchEnd));
        if (!addr) return;
        addr += 2;
    } else {
        addr = base + row->patch;
    }
    g_getGameOpt = reinterpret_cast<DWORD(*)()>(base + row->getOpt);
    g_setGameOptValue = reinterpret_cast<DWORD(__fastcall*)(DWORD, DWORD, DWORD, DWORD)>(base + row->setOpt);
    const DWORD d3d9Addr = row->d3d9 ? (base + row->d3d9) : 0;
    DWORD* const gxTypeAddr = reinterpret_cast<DWORD*>(base + row->gxType);

    WriteFPSLimit();
    unsigned char patchByte[] = {0xFF};
    Game::PatchMemory(addr, patchByte, 1);
    Game::InlineHook(reinterpret_cast<void*>(d3d9Addr), GetD3d9ParametersHook, reinterpret_cast<void*&>(g_orgGetD3d9Parameters));
    if (!gxTypeAddr) return;
    if (ver == Version::v127a || ver == Version::v127b) {
        if (d3d9Addr && *gxTypeAddr == 1u) ResetD3D();
        else if (*gxTypeAddr == 0u) ResetOpenGL();
    } else {
        if (d3d9Addr && *gxTypeAddr == GxType_Direct3D) ResetD3D();
        else if (*gxTypeAddr == GxType_OpenGL) ResetOpenGL();
    }
}

void UnlockFPS::ResetD3D() {
    HWND window = GetGameInstance()->GetGameWindow();
    if (!window || !IsWindow(window)) return;
    HWND target = GetAncestor(window, GA_ROOT);
    if (!target) target = window;
    ShowWindow(target, SW_MINIMIZE);
    ShowWindow(target, SW_SHOWNORMAL);
}

std::atomic<bool> g_unlockOpenGlPending{false};
HGLRC g_unlockOpenGlAppliedCtx = nullptr;
HGLRC g_unlockOpenGlFailedCtx = nullptr;
HGLRC (*g_unlockGlContextFn)() = nullptr;
bool (*g_unlockGlSwapZeroFn)() = nullptr;
std::atomic<bool> g_drawCallHookInstalled{false};
DWORD (__fastcall* g_orgDrawCall)(DWORD ecx, DWORD edx, DWORD unk) = nullptr;
DWORD __fastcall DrawCallHook(DWORD ecx, DWORD edx, DWORD unk);

namespace {
WfeSource::HighResFramePacer g_helperFramePacer;

FARPROC ResolveOpenGlProc(const char* name) noexcept {
    HMODULE mod = GetModuleHandleW(L"opengl32.dll");
    return mod ? GetProcAddress(mod, name) : nullptr;
}

HGLRC DefaultUnlockGlContext() noexcept {
    static HGLRC(WINAPI* s_getCtx)() = nullptr;
    if (!s_getCtx) s_getCtx = reinterpret_cast<HGLRC(WINAPI*)()>(ResolveOpenGlProc("wglGetCurrentContext"));
    return s_getCtx ? s_getCtx() : nullptr;
}

bool DefaultUnlockGlSwapZero() noexcept {
    static PROC(WINAPI* s_getProc)(LPCSTR) = nullptr;
    if (!s_getProc) s_getProc = reinterpret_cast<PROC(WINAPI*)(LPCSTR)>(ResolveOpenGlProc("wglGetProcAddress"));
    if (!s_getProc) return false;
    const auto fn = s_getProc("wglSwapIntervalEXT");
    const auto addr = reinterpret_cast<uintptr_t>(fn);
    if (addr <= 3u || addr == static_cast<uintptr_t>(-1)) return false;
    return reinterpret_cast<BOOL(WINAPI*)(int)>(fn)(0) != FALSE;
}

void EnsureDrawCallHookInstalled() {
    if (g_drawCallHookInstalled.load(std::memory_order_acquire)) return;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    if (!base) return;
    struct Row { Version ver; DWORD gxType; DWORD d3dDraw; DWORD glDraw; };
    static constexpr Row kRows[] = {
        {Version::v127a, 0xB665C8, 0x0ED080, 0x0F0CC0},
        {Version::v127b, 0xCE3D50, 0x140950, 0x144580},
    };
    const auto* row = FindByVersion(kRows, GetGameInstance()->GetGameVersion());
    if (!row) return;
    const DWORD rawGxType = *reinterpret_cast<DWORD*>(base + row->gxType);
    const DWORD gxDrawAddr = (rawGxType == 1u) ? (base + row->d3dDraw)
                           : (rawGxType == 0u) ? (base + row->glDraw) : 0;
    if (!gxDrawAddr) return;
    bool expected = false;
    if (!g_drawCallHookInstalled.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return;
    try {
        Game::InlineHook(reinterpret_cast<void*>(gxDrawAddr), DrawCallHook, reinterpret_cast<void*&>(g_orgDrawCall));
    } catch (...) {
        g_drawCallHookInstalled.store(false, std::memory_order_release);
        throw;
    }
}
} // namespace

bool TryApplyUnlockOpenGl() noexcept {
    const auto ctxFn = g_unlockGlContextFn ? g_unlockGlContextFn : DefaultUnlockGlContext;
    const HGLRC ctx = ctxFn();
    if (!ctx) return false;
    if (ctx == g_unlockOpenGlAppliedCtx) return true;
    if (ctx == g_unlockOpenGlFailedCtx) return false;
    const auto swapFn = g_unlockGlSwapZeroFn ? g_unlockGlSwapZeroFn : DefaultUnlockGlSwapZero;
    if (!swapFn()) {
        g_unlockOpenGlFailedCtx = ctx;
        return false;
    }
    g_unlockOpenGlFailedCtx = nullptr;
    g_unlockOpenGlAppliedCtx = ctx;
    return true;
}

void UnlockFPS::ResetOpenGL() {
    g_unlockOpenGlFailedCtx = nullptr;
    g_unlockOpenGlPending.store(true, std::memory_order_release);
    TryApplyUnlockOpenGl();
    EnsureDrawCallHookInstalled();
}

void UnlockFPS::WriteFPSLimit() {
    DEVMODEA dm{};
    dm.dmSize = sizeof(DEVMODEA);
    EnumDisplaySettingsA(nullptr, ENUM_REGISTRY_SETTINGS, &dm);
    if (dm.dmDisplayFrequency > 60 && g_getGameOpt && g_setGameOptValue) {
        const DWORD opt = g_getGameOpt();
        if (!opt) return;
        const DWORD val = (GetGameInstance()->GetGameVersion() == Version::v127b)
            ? reinterpret_cast<DWORD>(&dm.dmDisplayFrequency)
            : dm.dmDisplayFrequency;
        g_setGameOptValue(opt, 0, 4, val);
    }
}

// ---------------- FpsLimiter ----------------
DWORD __fastcall DrawCallHook(DWORD ecx, DWORD edx, DWORD unk) {
    if (g_unlockOpenGlPending.load(std::memory_order_relaxed)) TryApplyUnlockOpenGl();
    const double target = GetConfig()->m_fpsLimit.load(std::memory_order_relaxed)
        ? GetConfig()->m_targetFps.load(std::memory_order_relaxed) : 0.0;
    if (target > 1.0) g_helperFramePacer.Pace(static_cast<int>(std::lround(target)));
    else g_helperFramePacer.Release();
    const DWORD result = g_orgDrawCall ? g_orgDrawCall(ecx, edx, unk) : 0;
    GameWindowControlsBridge::OnFrameBoundary(2u);
    return result;
}

void FpsLimiter::Start() {
    if (GetConfig()->m_fpsLimit) EnsureDrawCallHookInstalled();
}
void FpsLimiter::Stop() { g_helperFramePacer.Release(); }

// ---------------- PathFix (CJK Map Path Conversion) ----------------
int (__fastcall* orgGetPathName)(char*, DWORD, DWORD, float, char*, int) = nullptr;

int __fastcall GetPathName(char* nameAnsi, DWORD edx, DWORD unk0, float unk1, char* dst, int dstLen) {
    if (!dst || dstLen <= 0 || !nameAnsi) return orgGetPathName(nameAnsi, edx, unk0, unk1, dst, dstLen);
    dst[0] = 0;
    const int result = orgGetPathName(nameAnsi, edx, unk0, unk1, dst, dstLen);
    if (std::strncmp(dst, "...", 3) == 0 || dst[0] == 0) {
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, nameAnsi, -1, nullptr, 0) > 0) {
            size_t srcLen = std::strlen(nameAnsi);
            const size_t maxCopy = static_cast<size_t>(dstLen - 1);
            if (srcLen > maxCopy) {
                srcLen = maxCopy;
                while (srcLen > 0 && (static_cast<unsigned char>(nameAnsi[srcLen]) & 0xC0) == 0x80) --srcLen;
            }
            if (srcLen > 0) std::memcpy(dst, nameAnsi, srcLen);
            dst[srcLen] = '\0';
            return result;
        }
        const std::wstring wide = LoaderWinUtils::MultiByteToWideStr(CP_ACP, 0, nameAnsi, -1);
        if (!wide.empty()) {
            const std::string utf8 = LoaderWinUtils::WideToUtf8(wide);
            if (!utf8.empty() && utf8.size() + 1 <= static_cast<size_t>(dstLen)) {
                std::memcpy(dst, utf8.data(), utf8.size() + 1);
            }
        }
    }
    return result;
}

void PathFix::Start() {
    struct Row { Version ver; DWORD hook; DWORD nop; DWORD nopSize; };
    static constexpr Row kRows[] = {
        {Version::v120e, 0x2603E0, 0x260489, 0x31},
        {Version::v124e, 0x5BD690, 0x5BD754, 0x3B},
        {Version::v126a, 0x5BCEF0, 0x5BCFB4, 0x3B},
        {Version::v127a, 0x2A2540, 0x2A2619, 0x35},
        {Version::v127b, 0x2C0160, 0x2C0239, 0x35},
    };
    const auto* row = FindByVersion(kRows, GetGameInstance()->GetGameVersion());
    if (!row) return;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    Game::InlineHook(reinterpret_cast<void*>(base + row->hook), GetPathName, reinterpret_cast<void*&>(orgGetPathName));
    Game::WriteNOP(reinterpret_cast<void*>(base + row->nop), row->nopSize);
}

// ---------------- CampaignFix ----------------
namespace {
int (__fastcall* g_orgOnNetDisconnected120E)(DWORD, DWORD) = nullptr;
int (__fastcall* g_orgOnNetDisconnected)(DWORD*, int, int, const char*, int, int, int, int, int) = nullptr;

int __fastcall OnNetDisconnected120E(DWORD a1, DWORD a2) {
    Sleep(1000);
    return g_orgOnNetDisconnected120E(a1, a2);
}

int __fastcall OnNetDisconnected(DWORD* a1, int a2, int a3, const char* argList, int a5, int a6, int a7, int a8, int a9) {
    Sleep(1000);
    return g_orgOnNetDisconnected(a1, a2, a3, argList, a5, a6, a7, a8, a9);
}
} // namespace

void CampaignFix::Start() {
    const DWORD base = GetGameInstance()->GetGameDllBase();
    const Version ver = GetGameInstance()->GetGameVersion();
    if (ver == Version::v120e) {
        Game::InlineHook(reinterpret_cast<void*>(base + 0x6D6E00), OnNetDisconnected120E, reinterpret_cast<void*&>(g_orgOnNetDisconnected120E));
        return;
    }
    struct Row { Version ver; DWORD rva; };
    static constexpr Row kRows[] = {
        {Version::v124e, 0x539620},
        {Version::v126a, 0x538B20},
        {Version::v127a, 0x2F6950},
        {Version::v127b, 0x3140C0},
    };
    const auto* row = FindByVersion(kRows, ver);
    if (row) Game::InlineHook(reinterpret_cast<void*>(base + row->rva), OnNetDisconnected, reinterpret_cast<void*&>(g_orgOnNetDisconnected));
}

// ---------------- ReplayView ----------------
void ReplayView::Start() {
    struct Row { Version ver; DWORD rva1; DWORD rva2; DWORD rva3; };
    static constexpr Row kRows[] = {
        {Version::v120e, 0x0F1837, 0x28FE88, 0x28FE8C},
        {Version::v124e, 0x2F7BC9, 0x53F2E8, 0x53F2EC},
        {Version::v126a, 0x2F7089, 0x53E7E8, 0x53E7EC},
        {Version::v127a, 0x3535E7, 0x30F931, 0},
        {Version::v127b, 0x370D67, 0x32D0A1, 0},
    };
    const auto* row = FindByVersion(kRows, GetGameInstance()->GetGameVersion());
    if (!row) return;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    Game::WriteBytes(reinterpret_cast<void*>(base + row->rva1), 0x10);
    Game::WriteBytes(reinterpret_cast<void*>(base + row->rva2), 0x10);
    if (row->rva3) Game::WriteBytes(reinterpret_cast<void*>(base + row->rva3), 0x10);
}

// ---------------- U9Helper ----------------
namespace {
DWORD g_u9MapSigAddr = 0;
std::atomic<bool> g_u9Patched{false};
SRWLOCK g_u9Lock = SRWLOCK_INIT;
bool (__fastcall* g_orgGetMapSignature)(DWORD*, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) = nullptr;

bool __fastcall GetMapSignatureHook(DWORD* ecx, DWORD edx, DWORD u0, DWORD u1, DWORD u2, DWORD u3, DWORD u4, DWORD u5) {
    if (!g_u9Patched.load(std::memory_order_acquire)) {
        LoaderWinUtils::ScopedSrwExclusive guard(g_u9Lock);
        if (!g_u9Patched.load(std::memory_order_relaxed) &&
            g_u9MapSigAddr && !CodePatchThreads::busy && !CodePatchThreads::fault.load(std::memory_order_acquire)) {
            struct BusyReset {
                BusyReset() noexcept { CodePatchThreads::busy = true; }
                ~BusyReset() noexcept { CodePatchThreads::busy = false; }
            } busyGuard;
            static constexpr unsigned char kPatch[3] = {0x83, 0xF8, 0x04};
            auto* dst = reinterpret_cast<unsigned char*>(g_u9MapSigAddr);
            if (PatchCodeBytes(dst, sizeof(kPatch), [&]() { std::memcpy(dst, kPatch, sizeof(kPatch)); })) {
                g_u9Patched.store(true, std::memory_order_release);
            }
        }
    }
    return g_orgGetMapSignature(ecx, edx, u0, u1, u2, u3, u4, u5);
}
} // namespace

void U9Helper::Start() {
    if (GetGameInstance()->GetGameVersion() != Version::v126a) return;
    const DWORD base = GetGameInstance()->GetGameDllBase();
    g_u9MapSigAddr = base + 0x7E2FDF;
    Game::InlineHook(reinterpret_cast<void*>(base + 0x7E2EF0), GetMapSignatureHook, reinterpret_cast<void*&>(g_orgGetMapSignature));
}

// ---------------- MultiInstance (Multi-window & Local LAN Port Sharing) ----------------
struct W3SockAddrIn {
    int16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t sin_zero[8];
};

constexpr int kW3SolSocket = 0xFFFF;
constexpr int kW3SoReuseAddr = 0x0004;
constexpr int kW3SoType = 0x1008;
constexpr int kW3SockStream = 1;
constexpr int kW3SockDgram = 2;
constexpr int kW3SocketError = -1;

constexpr uint16_t Swap16(uint16_t v) noexcept {
    return static_cast<uint16_t>((v << 8) | (v >> 8));
}

HANDLE (WINAPI* g_orgCreateEventA)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCSTR) = nullptr;
int (WINAPI* g_orgBind)(uintptr_t s, const void* name, int namelen) = nullptr;
int (WINAPI* g_orgSendTo)(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen) = nullptr;
int (WINAPI* g_fnGetSockOpt)(uintptr_t s, int level, int optname, char* optval, int* optlen) = nullptr;
int (WINAPI* g_fnSetSockOpt)(uintptr_t s, int level, int optname, const char* optval, int optlen) = nullptr;
std::atomic<uint16_t> g_boundTcpPort{0};
#if defined(_MSC_VER)
#pragma comment(linker, "/alternatename:?g_boundTcpPort@@3GA=?g_boundTcpPort@@3U?$atomic@G@std@@A")
#endif

HANDLE WINAPI CreateEventAHook(LPSECURITY_ATTRIBUTES lpEventAttributes, BOOL bManualReset, BOOL bInitialState, LPCSTR lpName) {
    HANDLE h = g_orgCreateEventA ? g_orgCreateEventA(lpEventAttributes, bManualReset, bInitialState, lpName) : nullptr;
    if (lpName && std::strcmp(lpName, "Warcraft III Game Application") == 0) SetLastError(0);
    return h;
}

namespace {
uint16_t ReadConfiguredWc3NetGamePort() noexcept {
    DWORD port = 0, size = sizeof(port), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Blizzard Entertainment\\Warcraft III\\Gameplay",
            L"netgameport", RRF_RT_REG_DWORD, &type, &port, &size) == ERROR_SUCCESS &&
        port > 0 && port <= 65535u) {
        return static_cast<uint16_t>(port);
    }
    return 6112u;
}
} // namespace

int WINAPI BindHook(uintptr_t s, const void* name, int namelen) {
    if (!g_orgBind) return kW3SocketError;
    if (name && namelen >= static_cast<int>(sizeof(W3SockAddrIn)) && g_fnGetSockOpt && g_fnSetSockOpt) {
        const auto* addr = static_cast<const W3SockAddrIn*>(name);
        int sockType = 0, optLen = sizeof(sockType);
        if (addr->sin_family == 2 &&
            g_fnGetSockOpt(s, kW3SolSocket, kW3SoType, reinterpret_cast<char*>(&sockType), &optLen) != kW3SocketError) {
            if (sockType == kW3SockDgram) {
                if (addr->sin_port == Swap16(6112)) {
                    BOOL reuse = TRUE;
                    g_fnSetSockOpt(s, kW3SolSocket, kW3SoReuseAddr, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
                }
                return g_orgBind(s, name, namelen);
            }
            if (sockType == kW3SockStream) {
                uint16_t port = Swap16(addr->sin_port);
                const bool isLoopback = ((addr->sin_addr & 0xFFu) == 127u);
                const uint16_t configuredPort = ReadConfiguredWc3NetGamePort();
                if (!isLoopback && ((port >= 6112u && port <= 6119u) || (port != 0 && port == configuredPort))) {
                    BOOL reuse = FALSE;
                    g_fnSetSockOpt(s, kW3SolSocket, kW3SoReuseAddr, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
                    W3SockAddrIn mutableAddr = *addr;
                    for (int tries = 0; tries < 256; ++tries) {
                        SetLastError(0);
                        const int rc = g_orgBind(s, &mutableAddr, sizeof(mutableAddr));
                        if (rc != kW3SocketError) {
                            g_boundTcpPort.store(port, std::memory_order_release);
                            return rc;
                        }
                        const DWORD err = GetLastError();
                        if (err != 0u && err != 10048u && err != 10013u) return kW3SocketError;
                        if (++port == 0) break;
                        mutableAddr.sin_port = Swap16(port);
                    }
                    return kW3SocketError;
                }
            }
        }
    }
    return g_orgBind(s, name, namelen);
}

int WINAPI SendToHook(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen) {
    if (!g_orgSendTo) return kW3SocketError;
    const uint16_t boundPort = g_boundTcpPort.load(std::memory_order_acquire);
    if (buf && len >= 8 && static_cast<uint8_t>(buf[0]) == 0xF7 && static_cast<uint8_t>(buf[1]) == 0x30 &&
        boundPort != 0 && to && tolen >= static_cast<int>(sizeof(W3SockAddrIn))) {
        const auto* destIn = static_cast<const W3SockAddrIn*>(to);
        uint16_t pktLen = 0;
        std::memcpy(&pktLen, buf + 2, sizeof(uint16_t));
        if (destIn->sin_family == 2 && static_cast<int>(pktLen) >= 8 && static_cast<int>(pktLen) <= len) {
            W3SockAddrIn dest = *destIn;
            if (dest.sin_addr == 0u || (dest.sin_addr & 0xFFu) == 127u) dest.sin_addr = 0xFFFFFFFFu;
            char stackBuf[1536];
            if (len <= static_cast<int>(sizeof(stackBuf))) {
                std::memcpy(stackBuf, buf, static_cast<size_t>(len));
                std::memcpy(stackBuf + pktLen - 2, &boundPort, sizeof(uint16_t));
                return g_orgSendTo(s, stackBuf, len, flags, &dest, sizeof(dest));
            }
            try {
                std::vector<char> modified(buf, buf + len);
                std::memcpy(modified.data() + pktLen - 2, &boundPort, sizeof(uint16_t));
                return g_orgSendTo(s, modified.data(), len, flags, &dest, sizeof(dest));
            } catch (...) {
                return g_orgSendTo(s, buf, len, flags, &dest, sizeof(dest));
            }
        }
    }
    return g_orgSendTo(s, buf, len, flags, to, tolen);
}

namespace {
struct W3ProcessHandleTableEntryInfo {
    HANDLE HandleValue;
    ULONG_PTR HandleCount;
    ULONG_PTR PointerCount;
    ULONG GrantedAccess;
    ULONG ObjectTypeIndex;
    ULONG HandleAttributes;
    ULONG Reserved;
};

struct W3ProcessHandleSnapshotInfo {
    ULONG_PTR NumberOfHandles;
    ULONG_PTR Reserved;
    W3ProcessHandleTableEntryInfo Handles[1];
};

bool TryCloseMatchingHandle(BOOL(WINAPI* fnCompare)(HANDLE, HANDLE), HANDLE hCandidate, HANDLE hProbe) noexcept {
    if (!hCandidate || hCandidate == INVALID_HANDLE_VALUE || hCandidate == hProbe) return false;
    DWORD flags = 0;
    if (!GetHandleInformation(hCandidate, &flags) || (flags & HANDLE_FLAG_PROTECT_FROM_CLOSE) != 0) return false;
    __try {
        if (fnCompare(hCandidate, hProbe)) {
            CloseHandle(hCandidate);
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}
} // namespace

void MultiInstance::ReleaseExistingGameApplicationEvent() {
    LoaderWinUtils::ScopedHandle probe(OpenEventA(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, "Warcraft III Game Application"));
    if (!probe.Valid()) return;
    using FnCompareObjectHandles = BOOL(WINAPI*)(HANDLE, HANDLE);
    HMODULE hKernelBase = GetModuleHandleW(L"kernelbase.dll");
    auto fnCompare = hKernelBase ? reinterpret_cast<FnCompareObjectHandles>(GetProcAddress(hKernelBase, "CompareObjectHandles")) : nullptr;
    if (!fnCompare) return;

    using FnNtQueryInformationProcess = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    auto fnNtQuery = hNtdll ? reinterpret_cast<FnNtQueryInformationProcess>(GetProcAddress(hNtdll, "NtQueryInformationProcess")) : nullptr;
    bool enumerated = false;
    if (fnNtQuery) {
        ULONG bufSize = 64u * 1024u;
        for (int attempt = 0; attempt < 6 && bufSize <= 16u * 1024u * 1024u; ++attempt) {
            std::vector<uint8_t> buffer;
            try { buffer.resize(bufSize); } catch (...) { break; }
            ULONG returnLen = 0;
            const LONG status = fnNtQuery(GetCurrentProcess(), 51u, buffer.data(), bufSize, &returnLen);
            if (status >= 0) {
                if (buffer.size() >= sizeof(W3ProcessHandleSnapshotInfo)) {
                    const auto* snap = reinterpret_cast<const W3ProcessHandleSnapshotInfo*>(buffer.data());
                    const size_t maxEntries = (buffer.size() - offsetof(W3ProcessHandleSnapshotInfo, Handles)) / sizeof(W3ProcessHandleTableEntryInfo);
                    const size_t count = (snap->NumberOfHandles < maxEntries) ? static_cast<size_t>(snap->NumberOfHandles) : maxEntries;
                    for (size_t i = 0; i < count; ++i) TryCloseMatchingHandle(fnCompare, snap->Handles[i].HandleValue, probe.handle);
                    enumerated = true;
                }
                break;
            }
            if (status != static_cast<LONG>(0xC0000004L)) break;
            bufSize = (returnLen > bufSize) ? (returnLen + 16384u) : (bufSize * 2u);
        }
    }
    if (!enumerated) {
        for (uintptr_t hv = 4; hv <= 0x4000; hv += 4) TryCloseMatchingHandle(fnCompare, reinterpret_cast<HANDLE>(hv), probe.handle);
    }
}

std::atomic<bool> g_multiInstanceActive{false};
std::atomic<bool> g_ws2Hooked{false};
bool g_bindHooked = false;
bool g_sendToHooked = false;

namespace {
SRWLOCK g_ws2HookLock = SRWLOCK_INIT;
}

void MultiInstance::EnsureWinsockHooks(bool allowLoadLibrary) {
    if (!g_multiInstanceActive.load(std::memory_order_acquire) ||
        g_ws2Hooked.load(std::memory_order_acquire)) return;

    LoaderWinUtils::ScopedSrwExclusive guard(g_ws2HookLock);
    if (g_ws2Hooked.load(std::memory_order_relaxed)) return;
    HMODULE hWs2 = GetModuleHandleW(L"ws2_32.dll");
    if (!hWs2 && allowLoadLibrary) hWs2 = LoadLibraryW(L"ws2_32.dll");
    if (!hWs2) return;

    g_fnGetSockOpt = reinterpret_cast<decltype(g_fnGetSockOpt)>(GetProcAddress(hWs2, "getsockopt"));
    g_fnSetSockOpt = reinterpret_cast<decltype(g_fnSetSockOpt)>(GetProcAddress(hWs2, "setsockopt"));
    auto tryHook = [&](const char* name, void* detour, void*& orig, bool& flag) -> bool {
        void* proc = reinterpret_cast<void*>(GetProcAddress(hWs2, name));
        if (!proc || flag) return true;
        try {
            Game::InlineHook(proc, detour, orig);
            flag = true;
            return true;
        } catch (const std::exception& e) {
            orig = nullptr;
            OutputDebugStringA((std::string("[MultiInstance] ") + name + " hook failed: " + e.what() + "\n").c_str());
            return false;
        }
    };
    const bool bindOk = tryHook("bind", BindHook, reinterpret_cast<void*&>(g_orgBind), g_bindHooked);
    const bool sendOk = tryHook("sendto", SendToHook, reinterpret_cast<void*&>(g_orgSendTo), g_sendToHooked);
    if (bindOk && sendOk) g_ws2Hooked.store(true, std::memory_order_release);
}

void MultiInstance::Start() {
    g_multiInstanceActive.store(true, std::memory_order_release);
    ReleaseExistingGameApplicationEvent();
    if (HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll")) {
        if (void* pCreateEventA = reinterpret_cast<void*>(GetProcAddress(hKernel32, "CreateEventA"))) {
            Game::InlineHook(pCreateEventA, CreateEventAHook, reinterpret_cast<void*&>(g_orgCreateEventA));
        }
    }
    EnsureWinsockHooks(false);
}
void SizeBypass::Stop() {}
void ShowFPS::Stop() {}
void UnlockFPS::Stop() {}
void PathFix::Stop() {}
void CampaignFix::Stop() {}
void ReplayView::Stop() {}
void U9Helper::Stop() {}
void MultiInstance::Stop() {}

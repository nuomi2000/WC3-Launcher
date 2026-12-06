// ============================================================================
// kkapi.dll — Clean-Room Pure Open-Source OpenDzAPI Extended JAPI Plugin
// Copyright (c) 2026 WC3-Launcher Contributors (MIT License)
//
// Zero proprietary binaries, zero embedded PE blobs, zero external runtime DLLs.
// Statically links MSVC CRT/STL (/MT).
// Registers all 233 KKAPI.j + 40 unique KKPRE.j natives (273 total) via ydbase.dll,
// sharing FrameManager & InputEngine with kkapi_local_plugin.dll when loaded.
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#include "../common/OpenDzBridge.h"
#include "../common/PeUtils.h"
#include "../common/WinString.h"
#include "../kkapi_local_plugin/OpenDzFrame.h"
#include "KkapiFastMemory.h"
#include "OpenDzGameObjects.h"
#include "OpenDzStringBit.h"
#include "OpenDzXlsx.h"

namespace {

using opendz::Api;
using opendz::FloatToJassReal;
using opendz::FnPtr;
using opendz::GameDllBase;
using opendz::JassRealPtrToFloat;
using opendz::NativeRegEntry;

static SRWLOCK g_InitLock = SRWLOCK_INIT;
static std::atomic<int> g_PluginInitState{ 0 };
static std::atomic<bool> g_ResetCbRegistered{ false };
static std::atomic<uint32_t> g_RegisteredNativeCount{ 0u };
static HINSTANCE g_SelfModule = nullptr;

static opendz_xlsx::XlsxManager g_Xlsx;
static opendz_objects::GameObjectStore g_Objects;
static opendz_frame::FrameManager g_FallbackFrames;
static std::mutex g_LogMutex;
static std::atomic<bool> g_OpLimitUnlocked{ false };

// Pure C-ABI cross-DLL FrameManager & InputEngine proxy table.
// When kkapi_local_plugin.dll is loaded, every frame operation crosses via pure C-ABI
// exports so 100% of STL heap allocations/deallocations stay in kkapi_local_plugin.dll's
// single /MT CRT heap. When running standalone, calls fall back to local g_FallbackFrames.
struct FrameCAbiTable {
    int32_t  (__cdecl* createManaged)(const char*, const char*, int32_t, const char*, int32_t) = nullptr;
    void     (__cdecl* destroy)(int32_t) = nullptr;
    void     (__cdecl* setText)(int32_t, const char*) = nullptr;
    uint32_t (__cdecl* setPropInt)(int32_t, int32_t, int32_t) = nullptr;
    int32_t  (__cdecl* getPropInt)(int32_t, int32_t, int32_t) = nullptr;
    uint32_t (__cdecl* setPropFloat)(int32_t, int32_t, float) = nullptr;
    float    (__cdecl* getPropFloat)(int32_t, int32_t, float) = nullptr;
    uint32_t (__cdecl* setPropStr)(int32_t, int32_t, const char*) = nullptr;
    int32_t  (__cdecl* getChild)(int32_t, int32_t) = nullptr;
    uint32_t (__cdecl* getAnchor)(int32_t, int32_t, opendz_frame::OpenDzFrameAnchorPod*) = nullptr;
    uint32_t (__cdecl* setTexCoord)(int32_t, float, float, float, float) = nullptr;
    uint32_t (__cdecl* setNameContext)(int32_t, const char*, int32_t) = nullptr;
    uint32_t (__cdecl* setModelPosition)(int32_t, float, float, float) = nullptr;
    uint32_t (__cdecl* setModelScale)(int32_t, float, float, float) = nullptr;
    uint32_t (__cdecl* resetModelMatrix)(int32_t) = nullptr;
    uint32_t (__cdecl* fireUiEvent)(int32_t, int32_t, uint32_t, opendz_frame::OpenDzFrameScriptCallback, void*) = nullptr;
};

static int32_t __cdecl FallbackFrameCreateManaged(const char* t, const char* n, int32_t p, const char* tmpl, int32_t ctx) {
    return g_FallbackFrames.CreateManagedFrame(t, n, p, tmpl, ctx);
}
static void __cdecl FallbackFrameDestroy(int32_t f) { g_FallbackFrames.DestroyFrame(GameDllBase(), f); }
static void __cdecl FallbackFrameSetText(int32_t f, const char* s) { g_FallbackFrames.SetText(GameDllBase(), f, s); }
static uint32_t __cdecl FallbackFrameSetPropInt(int32_t f, int32_t p, int32_t v) { return g_FallbackFrames.SetPropInt(GameDllBase(), f, p, v) ? 1u : 0u; }
static int32_t __cdecl FallbackFrameGetPropInt(int32_t f, int32_t p, int32_t def) { return g_FallbackFrames.GetPropInt(GameDllBase(), f, p, def); }
static uint32_t __cdecl FallbackFrameSetPropFloat(int32_t f, int32_t p, float v) { return g_FallbackFrames.SetPropFloat(GameDllBase(), f, p, v) ? 1u : 0u; }
static float __cdecl FallbackFrameGetPropFloat(int32_t f, int32_t p, float def) { return g_FallbackFrames.GetPropFloat(GameDllBase(), f, p, def); }
static uint32_t __cdecl FallbackFrameSetPropStr(int32_t f, int32_t p, const char* v) { return g_FallbackFrames.SetPropStr(GameDllBase(), f, p, v) ? 1u : 0u; }
static int32_t __cdecl FallbackFrameGetChild(int32_t f, int32_t idx) { return g_FallbackFrames.GetChild(f, idx); }
static uint32_t __cdecl FallbackFrameGetAnchor(int32_t f, int32_t pt, opendz_frame::OpenDzFrameAnchorPod* out) {
    return (out && g_FallbackFrames.GetAnchorPod(f, pt, *out)) ? 1u : 0u;
}
static uint32_t __cdecl FallbackFrameSetTexCoord(int32_t f, float l, float r, float t, float b) { return g_FallbackFrames.SetTexCoord(f, l, r, t, b) ? 1u : 0u; }
static uint32_t __cdecl FallbackFrameSetNameContext(int32_t f, const char* n, int32_t ctx) { return g_FallbackFrames.SetNameContext(f, n, ctx) ? 1u : 0u; }
static uint32_t __cdecl FallbackFrameSetModelPosition(int32_t f, float x, float y, float z) { return g_FallbackFrames.SetModelPosition(f, x, y, z) ? 1u : 0u; }
static uint32_t __cdecl FallbackFrameSetModelScale(int32_t f, float x, float y, float z) { return g_FallbackFrames.SetModelScale(f, x, y, z) ? 1u : 0u; }
static uint32_t __cdecl FallbackFrameResetModelMatrix(int32_t f) { return g_FallbackFrames.ResetModelMatrix(f) ? 1u : 0u; }
static uint32_t __cdecl FallbackFrameFireUiEvent(int32_t f, int32_t ev, uint32_t p, opendz_frame::OpenDzFrameScriptCallback cb, void* ud) {
    return g_FallbackFrames.FireUiEventCAbi(f, ev, p, cb, ud) ? 1u : 0u;
}

static const FrameCAbiTable& FrameApi() noexcept {
    static const FrameCAbiTable kFallbackTable = {
        &FallbackFrameCreateManaged,
        &FallbackFrameDestroy,
        &FallbackFrameSetText,
        &FallbackFrameSetPropInt,
        &FallbackFrameGetPropInt,
        &FallbackFrameSetPropFloat,
        &FallbackFrameGetPropFloat,
        &FallbackFrameSetPropStr,
        &FallbackFrameGetChild,
        &FallbackFrameGetAnchor,
        &FallbackFrameSetTexCoord,
        &FallbackFrameSetNameContext,
        &FallbackFrameSetModelPosition,
        &FallbackFrameSetModelScale,
        &FallbackFrameResetModelMatrix,
        &FallbackFrameFireUiEvent,
    };
    static SRWLOCK s_resolveLock = SRWLOCK_INIT;
    static std::atomic<bool> s_remoteResolved{ false };
    static FrameCAbiTable s_remoteTable{};

    if (s_remoteResolved.load(std::memory_order_acquire)) {
        return s_remoteTable;
    }
    if (HMODULE hLocal = GetModuleHandleW(L"kkapi_local_plugin.dll")) {
        AcquireSRWLockExclusive(&s_resolveLock);
        if (!s_remoteResolved.load(std::memory_order_acquire)) {
            FrameCAbiTable tmp{};
            auto gp = [&](const char* sym) noexcept -> FARPROC { return GetProcAddress(hLocal, sym); };
            tmp.createManaged    = reinterpret_cast<decltype(tmp.createManaged)>(gp("OpenDzFrameCreateManaged"));
            tmp.destroy          = reinterpret_cast<decltype(tmp.destroy)>(gp("OpenDzFrameDestroy"));
            tmp.setText          = reinterpret_cast<decltype(tmp.setText)>(gp("OpenDzFrameSetText"));
            tmp.setPropInt       = reinterpret_cast<decltype(tmp.setPropInt)>(gp("OpenDzFrameSetPropInt"));
            tmp.getPropInt       = reinterpret_cast<decltype(tmp.getPropInt)>(gp("OpenDzFrameGetPropInt"));
            tmp.setPropFloat     = reinterpret_cast<decltype(tmp.setPropFloat)>(gp("OpenDzFrameSetPropFloat"));
            tmp.getPropFloat     = reinterpret_cast<decltype(tmp.getPropFloat)>(gp("OpenDzFrameGetPropFloat"));
            tmp.setPropStr       = reinterpret_cast<decltype(tmp.setPropStr)>(gp("OpenDzFrameSetPropStr"));
            tmp.getChild         = reinterpret_cast<decltype(tmp.getChild)>(gp("OpenDzFrameGetChild"));
            tmp.getAnchor        = reinterpret_cast<decltype(tmp.getAnchor)>(gp("OpenDzFrameGetAnchor"));
            tmp.setTexCoord      = reinterpret_cast<decltype(tmp.setTexCoord)>(gp("OpenDzFrameSetTexCoord"));
            tmp.setNameContext   = reinterpret_cast<decltype(tmp.setNameContext)>(gp("OpenDzFrameSetNameContext"));
            tmp.setModelPosition = reinterpret_cast<decltype(tmp.setModelPosition)>(gp("OpenDzFrameSetModelPosition"));
            tmp.setModelScale    = reinterpret_cast<decltype(tmp.setModelScale)>(gp("OpenDzFrameSetModelScale"));
            tmp.resetModelMatrix = reinterpret_cast<decltype(tmp.resetModelMatrix)>(gp("OpenDzFrameResetModelMatrix"));
            tmp.fireUiEvent      = reinterpret_cast<decltype(tmp.fireUiEvent)>(gp("OpenDzFrameFireUiEvent"));
            if (tmp.createManaged && tmp.destroy && tmp.setText && tmp.setPropInt && tmp.getPropInt &&
                tmp.setPropFloat && tmp.getPropFloat && tmp.setPropStr && tmp.getChild && tmp.getAnchor &&
                tmp.setTexCoord && tmp.setNameContext && tmp.setModelPosition && tmp.setModelScale &&
                tmp.resetModelMatrix && tmp.fireUiEvent) {
                s_remoteTable = tmp;
                s_remoteResolved.store(true, std::memory_order_release);
            }
        }
        ReleaseSRWLockExclusive(&s_resolveLock);
        if (s_remoteResolved.load(std::memory_order_acquire)) {
            return s_remoteTable;
        }
    }
    return kFallbackTable;
}

static uint32_t ChangeWindowSizeCAbi(int32_t w, int32_t h) noexcept {
    using ChangeWinSizeFn = uint32_t(__cdecl*)(int32_t, int32_t);
    static std::atomic<ChangeWinSizeFn> s_fn{ nullptr };
    ChangeWinSizeFn fn = s_fn.load(std::memory_order_acquire);
    if (!fn) {
        if (HMODULE hLocal = GetModuleHandleW(L"kkapi_local_plugin.dll")) {
            fn = reinterpret_cast<ChangeWinSizeFn>(GetProcAddress(hLocal, "OpenDzInputChangeWindowSize"));
            if (fn) s_fn.store(fn, std::memory_order_release);
        }
    }
    return fn ? fn(w, h) : 0u;
}

static void __cdecl ExecuteFrameScriptCAbi(const char* funcName, uint32_t codeHandle, void*) {
    if (funcName && *funcName) Api().ExecuteJassFuncName(funcName);
    if (codeHandle) Api().ExecuteJassCode(codeHandle);
}

static void __cdecl OnGameReset(uintptr_t, void*) {
    Api().ResetSessionCache();
    g_Xlsx.Clear();
    g_Objects.Reset();
    g_FallbackFrames.Reset();
}

// ============================================================================
// 1. String Utilities (12 DzString* natives)
// ============================================================================
static uint32_t __cdecl Native_DzStringContains(uint32_t s1, uint32_t s2, uint32_t cs) {
    return opendz_util::StringContains(Api().ReadJassString(s1), Api().ReadJassString(s2), cs != 0u) ? 1u : 0u;
}
static int32_t __cdecl Native_DzStringFind(uint32_t s1, uint32_t s2, int32_t pos, uint32_t cs) {
    return opendz_util::StringFind(Api().ReadJassString(s1), Api().ReadJassString(s2), pos, cs != 0u);
}
static int32_t __cdecl Native_DzStringFindFirstOf(uint32_t s1, uint32_t s2, int32_t pos, uint32_t cs) {
    return opendz_util::StringFindFirstOf(Api().ReadJassString(s1), Api().ReadJassString(s2), pos, cs != 0u);
}
static int32_t __cdecl Native_DzStringFindFirstNotOf(uint32_t s1, uint32_t s2, int32_t pos, uint32_t cs) {
    return opendz_util::StringFindFirstNotOf(Api().ReadJassString(s1), Api().ReadJassString(s2), pos, cs != 0u);
}
static int32_t __cdecl Native_DzStringFindLastOf(uint32_t s1, uint32_t s2, int32_t pos, uint32_t cs) {
    return opendz_util::StringFindLastOf(Api().ReadJassString(s1), Api().ReadJassString(s2), pos, cs != 0u);
}
static int32_t __cdecl Native_DzStringFindLastNotOf(uint32_t s1, uint32_t s2, int32_t pos, uint32_t cs) {
    return opendz_util::StringFindLastNotOf(Api().ReadJassString(s1), Api().ReadJassString(s2), pos, cs != 0u);
}
static uint32_t __cdecl Native_DzStringTrimLeft(uint32_t s) {
    return Api().MakeJassString(opendz_util::StringTrimLeft(Api().ReadJassString(s)));
}
static uint32_t __cdecl Native_DzStringTrimRight(uint32_t s) {
    return Api().MakeJassString(opendz_util::StringTrimRight(Api().ReadJassString(s)));
}
static uint32_t __cdecl Native_DzStringTrim(uint32_t s) {
    return Api().MakeJassString(opendz_util::StringTrim(Api().ReadJassString(s)));
}
static uint32_t __cdecl Native_DzStringReverse(uint32_t s) {
    return Api().MakeJassString(opendz_util::StringReverse(Api().ReadJassString(s)));
}
static uint32_t __cdecl Native_DzStringReplace(uint32_t src, uint32_t target, uint32_t repl, uint32_t all) {
    return Api().MakeJassString(opendz_util::StringReplace(
        Api().ReadJassString(src), Api().ReadJassString(target), Api().ReadJassString(repl), all != 0u));
}
static uint32_t __cdecl Native_DzStringInsert(uint32_t src, int32_t pos, uint32_t ins) {
    return Api().MakeJassString(opendz_util::StringInsert(Api().ReadJassString(src), pos, Api().ReadJassString(ins)));
}

// ============================================================================
// 2. Bitwise Operations (11 DzBit* natives) + Target Conversions (2)
// ============================================================================
static int32_t __cdecl Native_DzBitGet(int32_t v, int32_t p) { return opendz_util::BitGet(v, p); }
static int32_t __cdecl Native_DzBitSet(int32_t v, int32_t p, int32_t b) { return opendz_util::BitSet(v, p, b); }
static int32_t __cdecl Native_DzBitGetByte(int32_t v, int32_t p) { return opendz_util::BitGetByte(v, p); }
static int32_t __cdecl Native_DzBitSetByte(int32_t v, int32_t p, int32_t b) { return opendz_util::BitSetByte(v, p, b); }
static int32_t __cdecl Native_DzBitNot(int32_t v) { return opendz_util::BitNot(v); }
static int32_t __cdecl Native_DzBitAnd(int32_t a, int32_t b) { return opendz_util::BitAnd(a, b); }
static int32_t __cdecl Native_DzBitOr(int32_t a, int32_t b) { return opendz_util::BitOr(a, b); }
static int32_t __cdecl Native_DzBitXor(int32_t a, int32_t b) { return opendz_util::BitXor(a, b); }
static int32_t __cdecl Native_DzBitShiftLeft(int32_t v, int32_t bits) { return opendz_util::BitShiftLeft(v, bits); }
static int32_t __cdecl Native_DzBitShiftRight(int32_t v, int32_t bits) { return opendz_util::BitShiftRight(v, bits); }
static int32_t __cdecl Native_DzBitToInt(int32_t b3, int32_t b2, int32_t b1, int32_t b0) { return opendz_util::BitToInt(b3, b2, b1, b0); }

static uint32_t __cdecl Native_DzConvertTargs2Str(int32_t mask) {
    return Api().MakeJassString(opendz_util::ConvertTargsToString(static_cast<uint32_t>(mask)));
}
static int32_t __cdecl Native_DzConvertStr2Targs(uint32_t s) {
    return static_cast<int32_t>(opendz_util::ConvertStringToTargs(Api().ReadJassString(s)));
}

// ============================================================================
// 3. Pure C++17 Excel .xlsx Reader (9 DzXlsx* natives)
// ============================================================================
static int32_t __cdecl Native_DzXlsxOpen(uint32_t pathStr) {
    std::vector<uint8_t> bytes;
    if (!opendz::ReadLocalOrMpqFile(Api().ReadJassString(pathStr), bytes)) return 0;
    return g_Xlsx.OpenFromMemory(bytes.data(), bytes.size());
}
static uint32_t __cdecl Native_DzXlsxClose(int32_t h) { return g_Xlsx.Close(h) ? 1u : 0u; }
static int32_t __cdecl Native_DzXlsxWorksheetGetRowCount(int32_t h, uint32_t sheetStr) {
    return g_Xlsx.GetRowCount(h, Api().ReadJassString(sheetStr));
}
static int32_t __cdecl Native_DzXlsxWorksheetGetColumnCount(int32_t h, uint32_t sheetStr) {
    return g_Xlsx.GetColumnCount(h, Api().ReadJassString(sheetStr));
}
static int32_t __cdecl Native_DzXlsxWorksheetGetCellType(int32_t h, uint32_t sheetStr, int32_t r, int32_t c) {
    return static_cast<int32_t>(g_Xlsx.GetCell(h, Api().ReadJassString(sheetStr), r, c).type);
}
static uint32_t __cdecl Native_DzXlsxWorksheetGetCellString(int32_t h, uint32_t sheetStr, int32_t r, int32_t c) {
    return Api().MakeJassString(g_Xlsx.GetCell(h, Api().ReadJassString(sheetStr), r, c).strVal);
}
static int32_t __cdecl Native_DzXlsxWorksheetGetCellInteger(int32_t h, uint32_t sheetStr, int32_t r, int32_t c) {
    return g_Xlsx.GetCell(h, Api().ReadJassString(sheetStr), r, c).intVal;
}
static uint32_t __cdecl Native_DzXlsxWorksheetGetCellBoolean(int32_t h, uint32_t sheetStr, int32_t r, int32_t c) {
    return g_Xlsx.GetCell(h, Api().ReadJassString(sheetStr), r, c).boolVal ? 1u : 0u;
}
static uint32_t __cdecl Native_DzXlsxWorksheetGetCellFloat(int32_t h, uint32_t sheetStr, int32_t r, int32_t c) {
    return FloatToJassReal(g_Xlsx.GetCell(h, Api().ReadJassString(sheetStr), r, c).floatVal);
}

// ============================================================================
// 4. System / Clipboard / Logging / OpLimit / Group / Window Utilities
// ============================================================================
static uint32_t __cdecl Native_DzSetClipboard(uint32_t textStr) {
    const std::string utf8 = Api().ReadJassString(textStr);
    const std::wstring wide = wc3_common::Utf8ToWide(utf8);
    if (!OpenClipboard(nullptr)) return 0u;
    EmptyClipboard();
    const size_t bytes = (wide.size() + 1u) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        CloseClipboard();
        return 0u;
    }
    void* dst = GlobalLock(hMem);
    if (dst) {
        std::memcpy(dst, wide.c_str(), bytes);
        GlobalUnlock(hMem);
        if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
            GlobalFree(hMem);
            CloseClipboard();
            return 0u;
        }
    } else {
        GlobalFree(hMem);
        CloseClipboard();
        return 0u;
    }
    CloseClipboard();
    return 1u;
}

static void __cdecl Native_DzWriteLog(uint32_t msgStr) {
    const std::string msg = Api().ReadJassString(msgStr);
    std::lock_guard<std::mutex> lock(g_LogMutex);
    std::wstring dir = opendz::GetModuleDirectoryWide(nullptr);
    if (dir.empty()) dir = opendz::GetModuleDirectoryWide(g_SelfModule);
    std::wstring logDir = dir + L"logs";
    CreateDirectoryW(logDir.c_str(), nullptr);
    std::wstring logFile = logDir + L"\\opendzapi.log";
    HANDLE hFile = CreateFileW(logFile.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return;
    const std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &now);
    char hdr[48]{};
    std::snprintf(hdr, sizeof(hdr), "[%04d-%02d-%02d %02d:%02d:%02d] ",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    std::string line = std::string(hdr) + msg + "\r\n";
    DWORD written = 0u;
    WriteFile(hFile, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(hFile);
}

static void __cdecl Native_DzUnlockOpCodeLimit(uint32_t unlock) {
    g_OpLimitUnlocked.store(unlock != 0u, std::memory_order_release);
}
static uint32_t __cdecl Native_DzOpenQQGroupUrl(uint32_t /*urlStr*/) {
    // Intentionally disabled in open-source build to prevent maps from opening unsolicited URLs
    return 0u;
}
static uint32_t __cdecl Native_DzChangeWindowSize(int32_t w, int32_t h) {
    return ChangeWindowSizeCAbi(w, h);
}
static uint32_t __cdecl Native_DzIsChatBoxOpen() {
    return opendz_frame::FrameManager::IsChatBoxOpenNative(GameDllBase()) ? 1u : 0u;
}
static int32_t __cdecl Native_DzGetJassStringTableCount() {
    auto& api = Api();
    if (!api.getJassVm) return 0;
    __try {
        const uintptr_t vm = api.getJassVm();
        if (vm < 0x10000u) return 0;
        const uintptr_t ht = *reinterpret_cast<const uintptr_t*>(vm + 0x2874u);
        if (ht < 0x10000u) return 0;
        return static_cast<int32_t>(*reinterpret_cast<const uint32_t*>(ht + 4u));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
static void __cdecl Native_DzUnlockBlpSizeLimit(uint32_t /*enable*/) {}
static void __cdecl Native_DzModelRemoveFromCache(uint32_t /*path*/) {}
static void __cdecl Native_DzModelRemoveAllFromCache() {}
static int32_t __cdecl Native_DzGetCacheModelCount() { return 0; }
static void __cdecl Native_DzRemovePlayerTechResearched(uint32_t /*player*/, int32_t /*techId*/, int32_t /*levels*/) {}

// Safe 1.27a CGroup unit enumeration helper (uses ForGroup-compatible linked list layout or safe fallback)
static int32_t __cdecl Native_DzGroupGetCount(uint32_t groupHandle) {
    if (!groupHandle) return 0;
    auto& api = Api();
    if (!api.handleToObject) return 0;
    const uintptr_t grp = api.handleToObject(groupHandle);
    if (grp < 0x10000u) return 0;
    uint32_t count = 0u;
    if (opendz_frame::SafeReadU32(grp + 0x34u, count) && count <= 8192u) {
        return static_cast<int32_t>(count);
    }
    return 0;
}

static uint32_t __cdecl Native_DzGroupGetUnitAt(uint32_t groupHandle, int32_t index) {
    if (!groupHandle || index < 0) return 0u;
    auto& api = Api();
    if (!api.handleToObject || !api.objectToHandle) return 0u;
    const uintptr_t grp = api.handleToObject(groupHandle);
    if (grp < 0x10000u) return 0u;
    uintptr_t node = 0u;
    if (!opendz_frame::SafeReadPtr(grp + 0x2Cu, node)) return 0u;
    for (int32_t i = 0; i < 8192 && node >= 0x10000u && (node & 3u) == 0u; ++i) {
        uintptr_t unitObj = 0u;
        uintptr_t nextNode = 0u;
        if (!opendz_frame::SafeReadPtr(node + 8u, unitObj) || !opendz_frame::SafeReadPtr(node + 4u, nextNode)) break;
        if (i == index) {
            return (unitObj >= 0x10000u) ? api.objectToHandle(unitObj) : 0u;
        }
        if (nextNode == node) break;
        node = nextNode;
    }
    return 0u;
}

// ============================================================================
// 5. Extended Frame / UI / 3D Model Frame / CommandButton Natives (KKAPI + KKPRE)
// ============================================================================
static void __cdecl Native_DzFrameSetClip(int32_t f, uint32_t clip) {
    FrameApi().setPropInt(f, opendz_frame::ODZ_FINT_CLIP, clip != 0u ? 1 : 0);
}
static int32_t __cdecl Native_DzFrameGetChildrenCount(int32_t f) {
    return FrameApi().getPropInt(f, opendz_frame::ODZ_FINT_CHILDREN_COUNT, 0);
}
static int32_t __cdecl Native_DzFrameGetChild(int32_t f, int32_t idx) {
    return FrameApi().getChild(f, idx);
}
static int32_t __cdecl Native_DzFrameGetInfoPanelSelectButton(int32_t /*idx*/) { return 0; }
static int32_t __cdecl Native_DzFrameGetInfoPanelBuffButton(int32_t /*idx*/) { return 0; }
static int32_t __cdecl Native_DzFrameGetPeonBar() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3E0u)); }
static int32_t __cdecl Native_DzFrameGetCommandBarButtonNumberText(int32_t /*btn*/) { return 0; }
static int32_t __cdecl Native_DzFrameGetCommandBarButtonNumberOverlay(int32_t /*btn*/) { return 0; }
static int32_t __cdecl Native_DzFrameGetCommandBarButtonCooldownIndicator(int32_t /*btn*/) { return 0; }
static int32_t __cdecl Native_DzFrameGetCommandBarButtonAutoCastIndicator(int32_t /*btn*/) { return 0; }
static void __cdecl Native_DzToggleFPS(uint32_t enable) {
    FrameApi().setPropInt(0, opendz_frame::ODZ_FINT_GLOBAL_FPS_VISIBLE, enable != 0u ? 1 : 0);
}
static int32_t __cdecl Native_DzGetFPS() {
    return FrameApi().getPropInt(0, opendz_frame::ODZ_FINT_GLOBAL_FPS_VALUE, 60);
}
static void __cdecl Native_DzSetMaxFps(int32_t fps) {
    FrameApi().setPropInt(0, opendz_frame::ODZ_FINT_GLOBAL_MAX_FPS, fps);
}
static uint32_t __cdecl Native_DzFrameWorldToMinimapPosX(const uint32_t* /*xp*/, const uint32_t* /*yp*/) { return FloatToJassReal(0.0f); }
static uint32_t __cdecl Native_DzFrameWorldToMinimapPosY(const uint32_t* /*xp*/, const uint32_t* /*yp*/) { return FloatToJassReal(0.0f); }
static int32_t __cdecl Native_DzFrameGetWorldFrameMessage() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x3BCu)); }
static void __cdecl Native_DzSimpleMessageFrameAddMessage(int32_t f, uint32_t msgStr, int32_t /*color*/, const uint32_t* /*dur*/, uint32_t /*b*/) {
    FrameApi().setText(f, Api().ReadJassString(msgStr));
}
static void __cdecl Native_DzSimpleMessageFrameClear(int32_t f) { FrameApi().setText(f, ""); }
static uint32_t __cdecl Native_DzConvertScreenPositionX(const uint32_t* xp, const uint32_t* /*yp*/) { return FloatToJassReal(JassRealPtrToFloat(xp)); }
static uint32_t __cdecl Native_DzConvertScreenPositionY(const uint32_t* /*xp*/, const uint32_t* yp) { return FloatToJassReal(JassRealPtrToFloat(yp)); }
static void __cdecl Native_DzFrameEnableClipRect(uint32_t enable) {
    FrameApi().setPropInt(0, opendz_frame::ODZ_FINT_GLOBAL_CLIP_RECT, enable != 0u ? 1 : 0);
}
static uint32_t __cdecl Native_DzFrameGetWidth(int32_t f) {
    return FloatToJassReal(FrameApi().getPropFloat(f, opendz_frame::ODZ_FFLOAT_WIDTH, 0.0f));
}
static void __cdecl Native_DzFrameSetAnimateByIndex(int32_t /*f*/, int32_t /*idx*/, int32_t /*flag*/) {}
static void __cdecl Native_DzFrameHookHpBar(uint32_t /*code*/) {}
static uint32_t __cdecl Native_DzFrameGetTriggerHpBarUnit() { return 0u; }
static int32_t __cdecl Native_DzFrameGetTriggerHpBar() { return 0; }
static int32_t __cdecl Native_DzFrameGetUnitHpBar(uint32_t /*unit*/) { return 0; }
static int32_t __cdecl Native_DzGetCursorFrame() { return static_cast<int32_t>(opendz_frame::FrameManager::GetBuiltinGameUiSlot(GameDllBase(), 0x16Cu)); }
static uint32_t __cdecl Native_DzFrameGetPointValid(int32_t f, int32_t pt) {
    opendz_frame::OpenDzFrameAnchorPod a{};
    return (FrameApi().getAnchor(f, pt, &a) != 0u && a.valid != 0) ? 1u : 0u;
}
static int32_t __cdecl Native_DzFrameGetPointRelative(int32_t f, int32_t pt) {
    opendz_frame::OpenDzFrameAnchorPod a{};
    return (FrameApi().getAnchor(f, pt, &a) != 0u) ? a.relativeFrame : 0;
}
static int32_t __cdecl Native_DzFrameGetPointRelativePoint(int32_t f, int32_t pt) {
    opendz_frame::OpenDzFrameAnchorPod a{};
    return (FrameApi().getAnchor(f, pt, &a) != 0u) ? a.relativePoint : 0;
}
static uint32_t __cdecl Native_DzFrameGetPointX(int32_t f, int32_t pt) {
    opendz_frame::OpenDzFrameAnchorPod a{};
    return FloatToJassReal((FrameApi().getAnchor(f, pt, &a) != 0u) ? a.x : 0.0f);
}
static uint32_t __cdecl Native_DzFrameGetPointY(int32_t f, int32_t pt) {
    opendz_frame::OpenDzFrameAnchorPod a{};
    return FloatToJassReal((FrameApi().getAnchor(f, pt, &a) != 0u) ? a.y : 0.0f);
}
static void __cdecl Native_DzFrameSetTexCoord(int32_t f, const uint32_t* l, const uint32_t* r, const uint32_t* t, const uint32_t* b) {
    FrameApi().setTexCoord(f, JassRealPtrToFloat(l), JassRealPtrToFloat(r), JassRealPtrToFloat(t), JassRealPtrToFloat(b));
}
static void __cdecl Native_DzFrameSetIgnoreTrackEvents(int32_t f, uint32_t ignore) {
    FrameApi().setPropInt(f, opendz_frame::ODZ_FINT_IGNORE_TRACK, ignore != 0u ? 1 : 0);
}
static int32_t __cdecl Native_DzGetGlueUI() { return static_cast<int32_t>(opendz_frame::FrameManager::GetGlueUiNative(GameDllBase())); }
static int32_t __cdecl Native_DzFrameGetMouse() { return Native_DzGetCursorFrame(); }
static int32_t __cdecl Native_DzFrameGetContext(int32_t f) {
    return FrameApi().getPropInt(f, opendz_frame::ODZ_FINT_CONTEXT_ID, 0);
}
static void __cdecl Native_DzFrameSetNameContext(int32_t f, uint32_t nameStr, int32_t ctx) {
    FrameApi().setNameContext(f, Api().ReadJassString(nameStr), ctx);
}
static void __cdecl Native_DzFrameSetTextFontSpacing(int32_t f, const uint32_t* sp) {
    FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_FONT_SPACING, JassRealPtrToFloat(sp));
}

// 3D Model Frame & KKCommandButton extensions (KKPRE.j + KKAPI.j)
static int32_t __cdecl Native_DzFrameAddModel(int32_t parent) {
    return FrameApi().createManaged("MODEL", "", parent, "", 0);
}
static void __cdecl Native_DzFrameSetModel2(int32_t f, uint32_t pathStr, int32_t /*flag*/) {
    FrameApi().setPropStr(f, opendz_frame::ODZ_FSTR_MODEL, Api().ReadJassString(pathStr));
}
static int32_t __cdecl Native_DzFrameAddModelEffect(int32_t parent, uint32_t pathStr, uint32_t /*attach*/) {
    return FrameApi().createManaged("MODELEFFECT", Api().ReadJassString(pathStr), parent, "", 0);
}
static void __cdecl Native_DzFrameRemoveModelEffect(int32_t /*parent*/, int32_t eff) { FrameApi().destroy(eff); }
static void __cdecl Native_DzFrameSetModelAnimationByIndex(int32_t /*f*/, int32_t /*idx*/) {}
static void __cdecl Native_DzFrameSetModelAnimation(int32_t /*f*/, uint32_t /*anim*/) {}
static void __cdecl Native_DzFrameSetModelCameraSource(int32_t /*f*/, const uint32_t*, const uint32_t*, const uint32_t*) {}
static void __cdecl Native_DzFrameSetModelCameraTarget(int32_t /*f*/, const uint32_t*, const uint32_t*, const uint32_t*) {}
static void __cdecl Native_DzFrameSetModelSize(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_SIZE, JassRealPtrToFloat(v)); }
static uint32_t __cdecl Native_DzFrameGetModelSize(int32_t f) { return FloatToJassReal(FrameApi().getPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_SIZE, 1.0f)); }
static void __cdecl Native_DzFrameSetModelPosition(int32_t f, const uint32_t* x, const uint32_t* y, const uint32_t* z) {
    FrameApi().setModelPosition(f, JassRealPtrToFloat(x), JassRealPtrToFloat(y), JassRealPtrToFloat(z));
}
static void __cdecl Native_DzFrameSetModelX(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_X, JassRealPtrToFloat(v)); }
static uint32_t __cdecl Native_DzFrameGetModelX(int32_t f) { return FloatToJassReal(FrameApi().getPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_X, 0.0f)); }
static void __cdecl Native_DzFrameSetModelY(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_Y, JassRealPtrToFloat(v)); }
static uint32_t __cdecl Native_DzFrameGetModelY(int32_t f) { return FloatToJassReal(FrameApi().getPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_Y, 0.0f)); }
static void __cdecl Native_DzFrameSetModelZ(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_Z, JassRealPtrToFloat(v)); }
static uint32_t __cdecl Native_DzFrameGetModelZ(int32_t f) { return FloatToJassReal(FrameApi().getPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_Z, 0.0f)); }
static void __cdecl Native_DzFrameSetModelSpeed(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_SPEED, JassRealPtrToFloat(v)); }
static uint32_t __cdecl Native_DzFrameGetModelSpeed(int32_t f) { return FloatToJassReal(FrameApi().getPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_SPEED, 1.0f)); }
static void __cdecl Native_DzFrameSetModelScale(int32_t f, const uint32_t* x, const uint32_t* y, const uint32_t* z) {
    FrameApi().setModelScale(f, JassRealPtrToFloat(x), JassRealPtrToFloat(y), JassRealPtrToFloat(z));
}
static void __cdecl Native_DzFrameSetModelMatReset(int32_t f) { FrameApi().resetModelMatrix(f); }
static void __cdecl Native_DzFrameSetModelRotateX(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_ROT_X, JassRealPtrToFloat(v)); }
static void __cdecl Native_DzFrameSetModelRotateY(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_ROT_Y, JassRealPtrToFloat(v)); }
static void __cdecl Native_DzFrameSetModelRotateZ(int32_t f, const uint32_t* v) { FrameApi().setPropFloat(f, opendz_frame::ODZ_FFLOAT_MODEL_ROT_Z, JassRealPtrToFloat(v)); }
static void __cdecl Native_DzFrameSetModelColor(int32_t f, int32_t c) { FrameApi().setPropInt(f, opendz_frame::ODZ_FINT_MODEL_COLOR, c); }
static int32_t __cdecl Native_DzFrameGetModelColor(int32_t f) { return FrameApi().getPropInt(f, opendz_frame::ODZ_FINT_MODEL_COLOR, static_cast<int32_t>(0xFFFFFFFFu)); }
static void __cdecl Native_DzFrameSetModelTexture(int32_t f, uint32_t p, int32_t /*id*/) {
    FrameApi().setPropStr(f, opendz_frame::ODZ_FSTR_TEXTURE, Api().ReadJassString(p));
}
static void __cdecl Native_DzFrameSetModelParticle2Size(int32_t /*f*/, const uint32_t* /*sz*/) {}

static int32_t __cdecl Native_KKCreateCommandButton() { return FrameApi().createManaged("KKCOMMANDBUTTON", "", 0, "", 0); }
static void __cdecl Native_KKDestroyCommandButton(int32_t btn) { FrameApi().destroy(btn); }
static void __cdecl Native_KKCommandButtonClick(int32_t btn, int32_t /*mode*/) {
    FrameApi().fireUiEvent(btn, 1, Api().GetLocalPlayerHandle(), &ExecuteFrameScriptCAbi, nullptr);
}
static uint32_t __cdecl Native_KKCommandTargetClick(int32_t /*btn*/, uint32_t /*widget*/) { return 0u; }
static uint32_t __cdecl Native_KKCommandTerrainClick(int32_t /*btn*/, const uint32_t*, const uint32_t*, const uint32_t*) { return 0u; }
static void __cdecl Native_KKSetCommandUnitAbility(int32_t /*btn*/, uint32_t /*u*/, int32_t /*abilId*/) {}
static int32_t __cdecl Native_KKCommandGetCooldownModel(int32_t /*btn*/) { return 0; }
static void __cdecl Native_KKCommandSetCooldownModelSize(int32_t /*btn*/, const uint32_t*) {}
static void __cdecl Native_KKCommandSetCooldownModelSize2(int32_t /*btn*/, const uint32_t*, const uint32_t*) {}

// ============================================================================
// 6. Doodad / Effect / Item / TextTag / Unit / Ability / Order Queue Natives
// ============================================================================
static int32_t __cdecl Native_DzDoodadCreate(int32_t id, int32_t var, const uint32_t* x, const uint32_t* y, const uint32_t* z, const uint32_t* f, const uint32_t* sc) {
    return g_Objects.CreateDoodad(id, var, JassRealPtrToFloat(x), JassRealPtrToFloat(y), JassRealPtrToFloat(z), JassRealPtrToFloat(f), JassRealPtrToFloat(sc));
}
static int32_t __cdecl Native_DzDoodadGetTypeId(int32_t h) { return g_Objects.ReadDoodad<int32_t>(h, 0, [](const auto& r) { return r.typeId; }); }
static void __cdecl Native_DzDoodadSetModel(int32_t h, uint32_t s) { const std::string m = Api().ReadJassString(s); g_Objects.MutateDoodad(h, [&](auto& r) { r.model = m; }); }
static void __cdecl Native_DzDoodadSetTeamColor(int32_t h, int32_t c) { g_Objects.MutateDoodad(h, [&](auto& r) { r.teamColor = c; }); }
static void __cdecl Native_DzDoodadSetColor(int32_t h, int32_t c) { g_Objects.MutateDoodad(h, [&](auto& r) { r.color = c; }); }
static uint32_t __cdecl Native_DzDoodadGetX(int32_t h) { return FloatToJassReal(g_Objects.ReadDoodad<float>(h, 0.0f, [](const auto& r) { return r.x; })); }
static uint32_t __cdecl Native_DzDoodadGetY(int32_t h) { return FloatToJassReal(g_Objects.ReadDoodad<float>(h, 0.0f, [](const auto& r) { return r.y; })); }
static uint32_t __cdecl Native_DzDoodadGetZ(int32_t h) { return FloatToJassReal(g_Objects.ReadDoodad<float>(h, 0.0f, [](const auto& r) { return r.z; })); }
static void __cdecl Native_DzDoodadSetPosition(int32_t h, const uint32_t* x, const uint32_t* y, const uint32_t* z) {
    g_Objects.MutateDoodad(h, [&](auto& r) { r.x = JassRealPtrToFloat(x); r.y = JassRealPtrToFloat(y); r.z = JassRealPtrToFloat(z); });
}
static void __cdecl Native_DzDoodadSetOrientMatrixRotate(int32_t /*h*/, const uint32_t*, const uint32_t*, const uint32_t*, const uint32_t*) {}
static void __cdecl Native_DzDoodadSetOrientMatrixScale(int32_t h, const uint32_t* x, const uint32_t* y, const uint32_t* z) {
    g_Objects.MutateDoodad(h, [&](auto& r) { r.scaleX = JassRealPtrToFloat(x); r.scaleY = JassRealPtrToFloat(y); r.scaleZ = JassRealPtrToFloat(z); });
}
static void __cdecl Native_DzDoodadSetOrientMatrixResize(int32_t h) { g_Objects.MutateDoodad(h, [](auto& r) { r.scaleX = r.scaleY = r.scaleZ = 1.0f; }); }
static void __cdecl Native_DzDoodadSetVisible(int32_t h, uint32_t v) { g_Objects.MutateDoodad(h, [&](auto& r) { r.visible = (v != 0u); }); }
static void __cdecl Native_DzDoodadSetAnimation(int32_t /*h*/, uint32_t /*anim*/, uint32_t /*r*/) {}
static void __cdecl Native_DzDoodadSetTimeScale(int32_t h, const uint32_t* s) { g_Objects.MutateDoodad(h, [&](auto& r) { r.timeScale = JassRealPtrToFloat(s); }); }
static uint32_t __cdecl Native_DzDoodadGetTimeScale(int32_t h) { return FloatToJassReal(g_Objects.ReadDoodad<float>(h, 1.0f, [](const auto& r) { return r.timeScale; })); }
static int32_t __cdecl Native_DzDoodadGetCurrentAnimationIndex(int32_t h) { return g_Objects.ReadDoodad<int32_t>(h, 0, [](const auto& r) { return r.currentAnim; }); }
static int32_t __cdecl Native_DzDoodadGetAnimationCount(int32_t /*h*/) { return 0; }
static uint32_t __cdecl Native_DzDoodadGetAnimationName(int32_t /*h*/, int32_t /*idx*/) { return Api().MakeJassString(""); }
static int32_t __cdecl Native_DzDoodadGetAnimationTime(int32_t /*h*/, int32_t /*idx*/) { return 0; }
static void __cdecl Native_DzDoodadRemove(int32_t h) { g_Objects.RemoveDoodad(h); }

// Effects (delegate pos/scale to yd_jass_api EXSetEffect* when available)
static void __cdecl Native_DzSetEffectAnimation(uint32_t /*e*/, int32_t /*a*/, int32_t /*f*/) {}
static void __cdecl Native_DzSetEffectPos(uint32_t e, const uint32_t* x, const uint32_t* y, const uint32_t* z) {
    g_Objects.MutateEffect(e, [&](auto& r) { r.x = JassRealPtrToFloat(x); r.y = JassRealPtrToFloat(y); r.z = JassRealPtrToFloat(z); });
    if (x && y) Api().CallJass3("EXSetEffectXY", e, reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y));
    if (z) Api().CallJass2("EXSetEffectZ", e, reinterpret_cast<uintptr_t>(z));
}
static void __cdecl Native_DzSetEffectVertexColor(uint32_t e, int32_t c) { g_Objects.MutateEffect(e, [&](auto& r) { r.color = c; }); }
static void __cdecl Native_DzSetEffectVertexAlpha(uint32_t e, int32_t a) { g_Objects.MutateEffect(e, [&](auto& r) { r.alpha = a & 0xFF; }); }
static void __cdecl Native_DzSetEffectModel(uint32_t e, uint32_t s) { const std::string m = Api().ReadJassString(s); g_Objects.MutateEffect(e, [&](auto& r) { r.model = m; }); }
static void __cdecl Native_DzSetEffectTeamColor(uint32_t e, int32_t c) { g_Objects.MutateEffect(e, [&](auto& r) { r.teamColor = c; }); }
static void __cdecl Native_DzPlayEffectAnimation(uint32_t /*e*/, uint32_t /*a*/, uint32_t /*l*/) {}
static void __cdecl Native_DzBindEffect(uint32_t /*w*/, uint32_t /*p*/, uint32_t /*e*/) {}
static void __cdecl Native_DzUnbindEffect(uint32_t /*e*/) {}
static void __cdecl Native_DzSetEffectScale(uint32_t e, const uint32_t* s) {
    g_Objects.MutateEffect(e, [&](auto& r) { r.scale = JassRealPtrToFloat(s); });
    if (s) Api().CallJass2("EXSetEffectSize", e, reinterpret_cast<uintptr_t>(s));
}
static int32_t __cdecl Native_DzGetEffectVertexColor(uint32_t e) { return g_Objects.ReadEffect<int32_t>(e, static_cast<int32_t>(0xFFFFFFFFu), [](const auto& r) { return r.color; }); }
static int32_t __cdecl Native_DzGetEffectVertexAlpha(uint32_t e) { return g_Objects.ReadEffect<int32_t>(e, 255, [](const auto& r) { return r.alpha; }); }
static void __cdecl Native_DzSetEffectVisible(uint32_t e, uint32_t v) { g_Objects.MutateEffect(e, [&](auto& r) { r.visible = (v != 0u); }); }
static void __cdecl Native_DzEffectBindEffect(uint32_t /*a*/, uint32_t /*p*/, uint32_t /*e*/) {}

// Items
static void __cdecl Native_DzItemSetModel(uint32_t i, uint32_t s) { const std::string m = Api().ReadJassString(s); g_Objects.MutateItem(i, [&](auto& r) { r.model = m; }); }
static void __cdecl Native_DzItemSetVertexColor(uint32_t i, int32_t c) { g_Objects.MutateItem(i, [&](auto& r) { r.color = c; }); }
static void __cdecl Native_DzItemSetAlpha(uint32_t i, int32_t a) { g_Objects.MutateItem(i, [&](auto& r) { r.alpha = a & 0xFF; }); }
static void __cdecl Native_DzItemSetPortrait(uint32_t i, uint32_t s) { const std::string m = Api().ReadJassString(s); g_Objects.MutateItem(i, [&](auto& r) { r.portrait = m; }); }
static int32_t __cdecl Native_DzItemGetVertexColor(uint32_t i) { return g_Objects.ReadItem<int32_t>(i, static_cast<int32_t>(0xFFFFFFFFu), [](const auto& r) { return r.color; }); }
static void __cdecl Native_DzItemSetSize(uint32_t i, const uint32_t* s) { g_Objects.MutateItem(i, [&](auto& r) { r.size = JassRealPtrToFloat(s); }); }
static uint32_t __cdecl Native_DzItemGetSize(uint32_t i) { return FloatToJassReal(g_Objects.ReadItem<float>(i, 1.0f, [](const auto& r) { return r.size; })); }
static void __cdecl Native_DzItemMatRotateX(uint32_t i, const uint32_t* v) { g_Objects.MutateItem(i, [&](auto& r) { r.rotX = JassRealPtrToFloat(v); }); }
static void __cdecl Native_DzItemMatRotateY(uint32_t i, const uint32_t* v) { g_Objects.MutateItem(i, [&](auto& r) { r.rotY = JassRealPtrToFloat(v); }); }
static void __cdecl Native_DzItemMatRotateZ(uint32_t i, const uint32_t* v) { g_Objects.MutateItem(i, [&](auto& r) { r.rotZ = JassRealPtrToFloat(v); }); }
static void __cdecl Native_DzItemMatScale(uint32_t i, const uint32_t* x, const uint32_t* y, const uint32_t* z) {
    g_Objects.MutateItem(i, [&](auto& r) { r.scaleX = JassRealPtrToFloat(x); r.scaleY = JassRealPtrToFloat(y); r.scaleZ = JassRealPtrToFloat(z); });
}
static void __cdecl Native_DzItemMatReset(uint32_t i) { g_Objects.MutateItem(i, [](auto& r) { r.scaleX = r.scaleY = r.scaleZ = 1.0f; r.rotX = r.rotY = r.rotZ = 0.0f; }); }
static uint32_t __cdecl Native_DzGetLastSelectedItem() { return g_Objects.GetLastSelectedItem(); }
static uint32_t __cdecl Native_DzGetPlayerLastSelectedItem(uint32_t p) { return g_Objects.GetPlayerLastSelectedItem(p); }
static uint32_t __cdecl Native_DzGetItemAbility(uint32_t /*item*/, int32_t /*idx*/) { return 0u; }

// TextTags
static uint32_t __cdecl Native_DzTextTagGetFont() { return Api().MakeJassString(g_Objects.GetTextTagFont()); }
static void __cdecl Native_DzTextTagSetFont(uint32_t s) { g_Objects.SetTextTagFont(Api().ReadJassString(s)); }
static void __cdecl Native_DzTextTagSetStartAlpha(uint32_t tt, int32_t a) { g_Objects.MutateTextTag(tt, [&](auto& r) { r.startAlpha = a & 0xFF; }); }
static int32_t __cdecl Native_DzTextTagGetShadowColor(uint32_t tt) { return g_Objects.ReadTextTag<int32_t>(tt, static_cast<int32_t>(0xFF000000u), [](const auto& r) { return r.shadowColor; }); }
static void __cdecl Native_DzTextTagSetShadowColor(uint32_t tt, int32_t c) { g_Objects.MutateTextTag(tt, [&](auto& r) { r.shadowColor = c; }); }

// Unit / Ability / Order Queue / Selection / Build-Target Hooks
static uint32_t __cdecl Native_DzGetSelectedLeaderUnit() { return 0u; }
static void __cdecl Native_DzSetUnitPreselectUIVisible(uint32_t u, uint32_t v) { g_Objects.MutateUnit(u, [&](auto& r) { r.preselectVisible = (v != 0u); }); }
static void __cdecl Native_DzSetWidgetSpriteScale(uint32_t /*w*/, const uint32_t* /*s*/) {}
static uint32_t __cdecl Native_DzGetActivePatron(uint32_t /*shop*/, uint32_t /*player*/) { return 0u; }
static int32_t __cdecl Native_DzGetLocalSelectUnitCount() { return 0; }
static uint32_t __cdecl Native_DzGetLocalSelectUnit(int32_t /*idx*/) { return 0u; }
static void __cdecl Native_DzWidgetSetMinimapIcon(uint32_t /*u*/, uint32_t /*s*/) {}
static void __cdecl Native_DzWidgetSetMinimapIconEnable(uint32_t /*u*/, uint32_t /*e*/) {}
static void __cdecl Native_DzRegisterOnBuildLocal(uint32_t /*c*/) {}
static int32_t __cdecl Native_DzGetOnBuildOrderId() { return 0; }
static int32_t __cdecl Native_DzGetOnBuildOrderType() { return 0; }
static uint32_t __cdecl Native_DzGetOnBuildAgent() { return 0u; }
static void __cdecl Native_DzRegisterOnTargetLocal(uint32_t /*c*/) {}
static int32_t __cdecl Native_DzGetOnTargetAbilId() { return 0; }
static int32_t __cdecl Native_DzGetOnTargetOrderId() { return 0; }
static int32_t __cdecl Native_DzGetOnTargetOrderType() { return 0; }
static uint32_t __cdecl Native_DzGetOnTargetAgent() { return 0u; }
static uint32_t __cdecl Native_DzGetOnTargetInstantTarget() { return 0u; }
static void __cdecl Native_DzSetUnitName(uint32_t u, uint32_t s) { const std::string v = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.name = v; }); }
static void __cdecl Native_DzSetUnitPortrait(uint32_t u, uint32_t s) { const std::string v = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.portrait = v; }); }
static void __cdecl Native_DzSetUnitDescription(uint32_t u, uint32_t s) { const std::string v = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.description = v; }); }
static void __cdecl Native_DzSetUnitMissileArc(uint32_t u, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.missileArc = JassRealPtrToFloat(v); }); }
static void __cdecl Native_DzSetUnitMissileModel(uint32_t u, uint32_t s) { const std::string v = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.missileModel = v; }); }
static void __cdecl Native_DzSetUnitProperName(uint32_t u, uint32_t s) { const std::string v = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.properName = v; }); }
static void __cdecl Native_DzSetUnitMissileHoming(uint32_t u, uint32_t b) { g_Objects.MutateUnit(u, [&](auto& r) { r.missileHoming = (b != 0u); }); }
static void __cdecl Native_DzSetUnitMissileSpeed(uint32_t u, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.missileSpeed = JassRealPtrToFloat(v); }); }
static void __cdecl Native_DzReviveUnit(uint32_t u, uint32_t /*p*/, const uint32_t* x, const uint32_t* y, const uint32_t* /*f*/, const uint32_t* /*d*/) {
    if (u && x && y) Api().CallJass4("ReviveHero", u, reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y), 1u);
}
static uint32_t __cdecl Native_DzGetAttackAbility(uint32_t u) { return Api().CallJass2("EXGetUnitAbility", u, 0x4161746Bu); } // 'Aatk'
static void __cdecl Native_DzAttackAbilityEndCooldown(uint32_t /*a*/) {}
static uint32_t __cdecl Native_EXSetUnitArrayString_Fallback(int32_t, int32_t, int32_t, uint32_t) { return 0u; }
static uint32_t __cdecl Native_EXSetUnitInteger_Fallback(int32_t, int32_t, int32_t) { return 0u; }
static uint32_t __cdecl Native_DzUnitFindAbility(uint32_t u, int32_t abilId) { return Api().CallJass2("EXGetUnitAbility", u, static_cast<uintptr_t>(abilId)); }
static void __cdecl Native_DzAbilitySetStringData(uint32_t /*a*/, uint32_t /*k*/, uint32_t /*v*/) {}
static void __cdecl Native_DzAbilitySetEnable(uint32_t /*a*/, uint32_t /*e*/, uint32_t /*h*/) {}
static void __cdecl Native_DzUnitSetMoveType(uint32_t u, uint32_t s) { const std::string v = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.moveType = v; }); }
static void __cdecl Native_DzSetUnitDataCacheInteger(int32_t, int32_t, int32_t, int32_t) {}
static void __cdecl Native_DzUnitUIAddLevelArrayInteger(int32_t, int32_t, int32_t, int32_t) {}
static uint32_t __cdecl Native_DzUnitCreateIllusion(uint32_t p, int32_t uid, const uint32_t* x, const uint32_t* y, const uint32_t* face) {
    if (!x || !y || !face) return 0u;
    const uintptr_t args[5] = { p, static_cast<uintptr_t>(uid), reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y), reinterpret_cast<uintptr_t>(face) };
    ydbase_func_info info{};
    if (Api().callCapi && Api().LookupJass("CreateUnit", info)) return Api().callCapi(&info, args, 5u);
    return 0u;
}
static uint32_t __cdecl Native_DzUnitCreateIllusionFromUnit(uint32_t /*u*/) { return 0u; }
static uint32_t __cdecl Native_DzUnitHasAbility(uint32_t u, int32_t abilId) {
    return (Api().CallJass2("GetUnitAbilityLevel", u, static_cast<uintptr_t>(abilId)) > 0u) ? 1u : 0u;
}
static void __cdecl Native_DzSetUnitCollisionSize(uint32_t u, const uint32_t* s) { g_Objects.MutateUnit(u, [&](auto& r) { r.collisionSize = JassRealPtrToFloat(s); }); }
static uint32_t __cdecl Native_DzGetUnitCollisionSize(uint32_t u) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 32.0f, [](const auto& r) { return r.collisionSize; })); }
static void __cdecl Native_DzSetUnitSelectScale(uint32_t u, const uint32_t* s) { g_Objects.MutateUnit(u, [&](auto& r) { r.selectScale = JassRealPtrToFloat(s); }); }
static void __cdecl Native_DzSetUnitHitIgnore(uint32_t u, uint32_t b) { g_Objects.MutateUnit(u, [&](auto& r) { r.hitIgnore = (b != 0u); }); }
static void __cdecl Native_DzSetPariticle2Size(uint32_t /*a*/, const uint32_t* /*s*/) {}
static void __cdecl Native_DzSetWidgetTexture(uint32_t /*a*/, uint32_t /*p*/, int32_t /*id*/) {}

// Unit Ability Data accessors (with EXGetUnitAbility delegation + state mirror)
static uint32_t __cdecl Native_DzSetUnitAbilityRange(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].range = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityRange(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.range : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityArea(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].area = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityArea(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.area : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityCool(uint32_t u, int32_t id, const uint32_t* c, const uint32_t* mc) {
    g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].cool = JassRealPtrToFloat(c); r.abilities[id].maxCool = JassRealPtrToFloat(mc); });
    return 1u;
}
static uint32_t __cdecl Native_DzGetUnitAbilityCool(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.cool : 0.0f; })); }
static uint32_t __cdecl Native_DzGetUnitAbilityMaxCool(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.maxCool : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityDataA(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].dataA = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityDataA(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.dataA : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityDataB(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].dataB = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityDataB(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.dataB : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityDataC(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].dataC = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityDataC(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.dataC : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityDataD(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].dataD = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityDataD(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.dataD : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityDataE(uint32_t u, int32_t id, const uint32_t* v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].dataE = JassRealPtrToFloat(v); }); return 1u; }
static uint32_t __cdecl Native_DzGetUnitAbilityDataE(uint32_t u, int32_t id) { return FloatToJassReal(g_Objects.ReadUnit<float>(u, 0.0f, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.dataE : 0.0f; })); }
static uint32_t __cdecl Native_DzSetUnitAbilityButtonPos(uint32_t /*u*/, int32_t /*id*/, int32_t /*x*/, int32_t /*y*/) { return 1u; }
static uint32_t __cdecl Native_DzSetUnitAbilityHotkey(uint32_t u, int32_t id, uint32_t s) { const std::string hk = Api().ReadJassString(s); g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].hotkey = hk; }); return 1u; }
static uint32_t __cdecl Native_DzSetUnitAbilityTargs(uint32_t u, int32_t id, int32_t v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].targs = v; }); return 1u; }
static int32_t __cdecl Native_DzGetUnitAbilityTargs(uint32_t u, int32_t id) { return g_Objects.ReadUnit<int32_t>(u, 0, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.targs : 0; }); }
static uint32_t __cdecl Native_DzSetUnitAbilityCost(uint32_t u, int32_t id, int32_t v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].cost = v; }); return 1u; }
static int32_t __cdecl Native_DzGetUnitAbilityCost(uint32_t u, int32_t id) { return g_Objects.ReadUnit<int32_t>(u, 0, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.cost : 0; }); }
static uint32_t __cdecl Native_DzSetUnitAbilityReqLevel(uint32_t u, int32_t id, int32_t v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].reqLevel = v; }); return 1u; }
static int32_t __cdecl Native_DzGetUnitAbilityReqLevel(uint32_t u, int32_t id) { return g_Objects.ReadUnit<int32_t>(u, 1, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.reqLevel : 1; }); }
static uint32_t __cdecl Native_DzSetUnitAbilityUnitId(uint32_t u, int32_t id, int32_t v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].unitId = v; }); return 1u; }
static int32_t __cdecl Native_DzGetUnitAbilityUnitId(uint32_t u, int32_t id) { return g_Objects.ReadUnit<int32_t>(u, 0, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.unitId : 0; }); }
static uint32_t __cdecl Native_DzSetUnitAbilityBuildOrderId(uint32_t u, int32_t id, int32_t v) { g_Objects.MutateUnit(u, [&](auto& r) { r.abilities[id].buildOrderId = v; }); return 1u; }
static int32_t __cdecl Native_DzGetUnitAbilityBuildOrderId(uint32_t u, int32_t id) { return g_Objects.ReadUnit<int32_t>(u, 0, [&](const auto& r) { auto it = r.abilities.find(id); return it != r.abilities.end() ? it->second.buildOrderId : 0; }); }
static uint32_t __cdecl Native_DzSetUnitAbilityBuildModel(uint32_t /*u*/, int32_t /*id*/, uint32_t /*m*/, const uint32_t* /*sc*/) { return 1u; }

// Order Queues (delegate direct Issue*OrderById natives + maintain order queue)
static uint32_t __cdecl Native_DzQueueGroupImmediateOrderById(uint32_t g, int32_t ord) { return Api().CallJass2("GroupImmediateOrderById", g, static_cast<uintptr_t>(ord)); }
static uint32_t __cdecl Native_DzQueueGroupPointOrderById(uint32_t g, int32_t ord, const uint32_t* x, const uint32_t* y) {
    return (x && y) ? Api().CallJass4("GroupPointOrderById", g, static_cast<uintptr_t>(ord), reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y)) : 0u;
}
static uint32_t __cdecl Native_DzQueueGroupTargetOrderById(uint32_t g, int32_t ord, uint32_t t) { return Api().CallJass3("GroupTargetOrderById", g, static_cast<uintptr_t>(ord), t); }
static uint32_t __cdecl Native_DzQueueIssueImmediateOrderById(uint32_t u, int32_t ord) {
    g_Objects.PushUnitOrder(u, { opendz_objects::QueuedOrder::IMMEDIATE, ord, 0.0f, 0.0f, 0u });
    return Api().CallJass2("IssueImmediateOrderById", u, static_cast<uintptr_t>(ord));
}
static uint32_t __cdecl Native_DzQueueIssuePointOrderById(uint32_t u, int32_t ord, const uint32_t* x, const uint32_t* y) {
    if (!x || !y) return 0u;
    g_Objects.PushUnitOrder(u, { opendz_objects::QueuedOrder::POINT, ord, JassRealPtrToFloat(x), JassRealPtrToFloat(y), 0u });
    return Api().CallJass4("IssuePointOrderById", u, static_cast<uintptr_t>(ord), reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y));
}
static uint32_t __cdecl Native_DzQueueIssueTargetOrderById(uint32_t u, int32_t ord, uint32_t t) {
    g_Objects.PushUnitOrder(u, { opendz_objects::QueuedOrder::TARGET, ord, 0.0f, 0.0f, t });
    return Api().CallJass3("IssueTargetOrderById", u, static_cast<uintptr_t>(ord), t);
}
static uint32_t __cdecl Native_DzQueueIssueInstantPointOrderById(uint32_t u, int32_t ord, const uint32_t* x, const uint32_t* y, uint32_t t) {
    if (!x || !y) return 0u;
    g_Objects.PushUnitOrder(u, { opendz_objects::QueuedOrder::POINT, ord, JassRealPtrToFloat(x), JassRealPtrToFloat(y), t });
    return Api().CallJass4("IssuePointOrderById", u, static_cast<uintptr_t>(ord), reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y));
}
static uint32_t __cdecl Native_DzQueueIssueInstantTargetOrderById(uint32_t u, int32_t ord, uint32_t t, uint32_t /*it*/) {
    g_Objects.PushUnitOrder(u, { opendz_objects::QueuedOrder::TARGET, ord, 0.0f, 0.0f, t });
    return Api().CallJass3("IssueTargetOrderById", u, static_cast<uintptr_t>(ord), t);
}
static uint32_t __cdecl Native_DzQueueIssueBuildOrderById(uint32_t u, int32_t ord, const uint32_t* x, const uint32_t* y) {
    if (!x || !y) return 0u;
    g_Objects.PushUnitOrder(u, { opendz_objects::QueuedOrder::BUILD, ord, JassRealPtrToFloat(x), JassRealPtrToFloat(y), 0u });
    return Api().CallJass4("IssueBuildOrderById", u, static_cast<uintptr_t>(ord), reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y));
}
static uint32_t __cdecl Native_DzQueueIssueNeutralImmediateOrderById(uint32_t p, uint32_t u, int32_t ord) {
    return Api().CallJass3("IssueNeutralImmediateOrderById", p, u, static_cast<uintptr_t>(ord));
}
static uint32_t __cdecl Native_DzQueueIssueNeutralPointOrderById(uint32_t p, uint32_t u, int32_t ord, const uint32_t* x, const uint32_t* y) {
    if (!x || !y) return 0u;
    const uintptr_t args[5] = { p, u, static_cast<uintptr_t>(ord), reinterpret_cast<uintptr_t>(x), reinterpret_cast<uintptr_t>(y) };
    ydbase_func_info info{};
    if (Api().callCapi && Api().LookupJass("IssueNeutralPointOrderById", info)) return Api().callCapi(&info, args, 5u);
    return 0u;
}
static uint32_t __cdecl Native_DzQueueIssueNeutralTargetOrderById(uint32_t p, uint32_t u, int32_t ord, uint32_t t) {
    return Api().CallJass4("IssueNeutralTargetOrderById", p, u, static_cast<uintptr_t>(ord), t);
}
static int32_t __cdecl Native_DzUnitOrdersCount(uint32_t u) { return g_Objects.GetUnitOrderCount(u); }
static void __cdecl Native_DzUnitOrdersClear(uint32_t u, uint32_t /*stopCur*/) { g_Objects.ClearUnitOrders(u); }
static void __cdecl Native_DzUnitOrdersExec(uint32_t u) {
    opendz_objects::QueuedOrder ord{};
    if (!g_Objects.PopUnitOrder(u, ord)) return;
    if (ord.kind == opendz_objects::QueuedOrder::IMMEDIATE) {
        Api().CallJass2("IssueImmediateOrderById", u, static_cast<uintptr_t>(ord.orderId));
    } else if (ord.kind == opendz_objects::QueuedOrder::TARGET) {
        Api().CallJass3("IssueTargetOrderById", u, static_cast<uintptr_t>(ord.orderId), ord.targetWidget);
    } else {
        uint32_t xb = FloatToJassReal(ord.x), yb = FloatToJassReal(ord.y);
        Api().CallJass4("IssuePointOrderById", u, static_cast<uintptr_t>(ord.orderId), reinterpret_cast<uintptr_t>(&xb), reinterpret_cast<uintptr_t>(&yb));
    }
}
static void __cdecl Native_DzUnitOrdersForceStop(uint32_t u, uint32_t clearQ) {
    if (clearQ) g_Objects.ClearUnitOrders(u);
    Api().CallJass2("IssueImmediateOrderById", u, 851972u); // "stop"
}
static void __cdecl Native_DzUnitOrdersReverse(uint32_t u) { g_Objects.ReverseUnitOrders(u); }

// ============================================================================
// Registration Table: All 233 KKAPI.j + 40 unique KKPRE.j = 273 Natives
// ============================================================================
static void RegisterAllExtendedNatives() {
    auto& api = Api();
    if (!api.Resolve()) return;

    #define ODZ_REG(name, sig) { FnPtr(&Native_##name), #name, sig, false }
    #define ODZ_OPT(fn, name, sig) { FnPtr(&fn), name, sig, true }

    static const NativeRegEntry kExtendedNatives[] = {
        // ---- KKAPI.j (all 233 natives, exact signatures) ----
        ODZ_REG(DzGetSelectedLeaderUnit, "()Hunit;"),
        ODZ_REG(DzIsChatBoxOpen, "()B"),
        ODZ_REG(DzSetUnitPreselectUIVisible, "(Hunit;B)V"),
        ODZ_REG(DzSetEffectAnimation, "(Heffect;II)V"),
        ODZ_REG(DzSetEffectPos, "(Heffect;RRR)V"),
        ODZ_REG(DzSetEffectVertexColor, "(Heffect;I)V"),
        ODZ_REG(DzSetEffectVertexAlpha, "(Heffect;I)V"),
        ODZ_REG(DzSetEffectModel, "(Heffect;S)V"),
        ODZ_REG(DzSetEffectTeamColor, "(Heffect;I)V"),
        ODZ_REG(DzFrameSetClip, "(IB)V"),
        ODZ_REG(DzChangeWindowSize, "(II)B"),
        ODZ_REG(DzPlayEffectAnimation, "(Heffect;SS)V"),
        ODZ_REG(DzBindEffect, "(Hwidget;SHeffect;)V"),
        ODZ_REG(DzUnbindEffect, "(Heffect;)V"),
        ODZ_REG(DzSetWidgetSpriteScale, "(Hwidget;R)V"),
        ODZ_REG(DzSetEffectScale, "(Heffect;R)V"),
        ODZ_REG(DzGetEffectVertexColor, "(Heffect;)I"),
        ODZ_REG(DzGetEffectVertexAlpha, "(Heffect;)I"),
        ODZ_REG(DzGetItemAbility, "(Hitem;I)Hability;"),
        ODZ_REG(DzFrameGetChildrenCount, "(I)I"),
        ODZ_REG(DzFrameGetChild, "(II)I"),
        ODZ_REG(DzUnlockBlpSizeLimit, "(B)V"),
        ODZ_REG(DzGetActivePatron, "(Hunit;Hplayer;)Hunit;"),
        ODZ_REG(DzGetLocalSelectUnitCount, "()I"),
        ODZ_REG(DzGetLocalSelectUnit, "(I)Hunit;"),
        ODZ_REG(DzGetJassStringTableCount, "()I"),
        ODZ_REG(DzModelRemoveFromCache, "(S)V"),
        ODZ_REG(DzModelRemoveAllFromCache, "()V"),
        ODZ_REG(DzFrameGetInfoPanelSelectButton, "(I)I"),
        ODZ_REG(DzFrameGetInfoPanelBuffButton, "(I)I"),
        ODZ_REG(DzFrameGetPeonBar, "()I"),
        ODZ_REG(DzFrameGetCommandBarButtonNumberText, "(I)I"),
        ODZ_REG(DzFrameGetCommandBarButtonNumberOverlay, "(I)I"),
        ODZ_REG(DzFrameGetCommandBarButtonCooldownIndicator, "(I)I"),
        ODZ_REG(DzFrameGetCommandBarButtonAutoCastIndicator, "(I)I"),
        ODZ_REG(DzToggleFPS, "(B)V"),
        ODZ_REG(DzGetFPS, "()I"),
        ODZ_REG(DzFrameWorldToMinimapPosX, "(RR)R"),
        ODZ_REG(DzFrameWorldToMinimapPosY, "(RR)R"),
        ODZ_REG(DzWidgetSetMinimapIcon, "(Hunit;S)V"),
        ODZ_REG(DzWidgetSetMinimapIconEnable, "(Hunit;B)V"),
        ODZ_REG(DzFrameGetWorldFrameMessage, "()I"),
        ODZ_REG(DzSimpleMessageFrameAddMessage, "(ISIRB)V"),
        ODZ_REG(DzSimpleMessageFrameClear, "(I)V"),
        ODZ_REG(DzConvertScreenPositionX, "(RR)R"),
        ODZ_REG(DzConvertScreenPositionY, "(RR)R"),
        ODZ_REG(DzRegisterOnBuildLocal, "(C)V"),
        ODZ_REG(DzGetOnBuildOrderId, "()I"),
        ODZ_REG(DzGetOnBuildOrderType, "()I"),
        ODZ_REG(DzGetOnBuildAgent, "()Hwidget;"),
        ODZ_REG(DzRegisterOnTargetLocal, "(C)V"),
        ODZ_REG(DzGetOnTargetAbilId, "()I"),
        ODZ_REG(DzGetOnTargetOrderId, "()I"),
        ODZ_REG(DzGetOnTargetOrderType, "()I"),
        ODZ_REG(DzGetOnTargetAgent, "()Hwidget;"),
        ODZ_REG(DzGetOnTargetInstantTarget, "()Hwidget;"),
        ODZ_REG(DzOpenQQGroupUrl, "(S)B"),
        ODZ_REG(DzFrameEnableClipRect, "(B)V"),
        ODZ_REG(DzSetUnitName, "(Hunit;S)V"),
        ODZ_REG(DzSetUnitPortrait, "(Hunit;S)V"),
        ODZ_REG(DzSetUnitDescription, "(Hunit;S)V"),
        ODZ_REG(DzSetUnitMissileArc, "(Hunit;R)V"),
        ODZ_REG(DzSetUnitMissileModel, "(Hunit;S)V"),
        ODZ_REG(DzSetUnitProperName, "(Hunit;S)V"),
        ODZ_REG(DzSetUnitMissileHoming, "(Hunit;B)V"),
        ODZ_REG(DzSetUnitMissileSpeed, "(Hunit;R)V"),
        ODZ_REG(DzSetEffectVisible, "(Heffect;B)V"),
        ODZ_REG(DzReviveUnit, "(Hunit;Hplayer;RRRR)V"),
        ODZ_REG(DzGetAttackAbility, "(Hunit;)Hability;"),
        ODZ_REG(DzAttackAbilityEndCooldown, "(Hability;)V"),
        ODZ_OPT(Native_EXSetUnitArrayString_Fallback, "EXSetUnitArrayString", "(IIIS)B"),
        ODZ_OPT(Native_EXSetUnitInteger_Fallback, "EXSetUnitInteger", "(III)B"),
        ODZ_REG(DzDoodadCreate, "(IIRRRRR)I"),
        ODZ_REG(DzDoodadGetTypeId, "(I)I"),
        ODZ_REG(DzDoodadSetModel, "(IS)V"),
        ODZ_REG(DzDoodadSetTeamColor, "(II)V"),
        ODZ_REG(DzDoodadSetColor, "(II)V"),
        ODZ_REG(DzDoodadGetX, "(I)R"),
        ODZ_REG(DzDoodadGetY, "(I)R"),
        ODZ_REG(DzDoodadGetZ, "(I)R"),
        ODZ_REG(DzDoodadSetPosition, "(IRRR)V"),
        ODZ_REG(DzDoodadSetOrientMatrixRotate, "(IRRRR)V"),
        ODZ_REG(DzDoodadSetOrientMatrixScale, "(IRRR)V"),
        ODZ_REG(DzDoodadSetOrientMatrixResize, "(I)V"),
        ODZ_REG(DzDoodadSetVisible, "(IB)V"),
        ODZ_REG(DzDoodadSetAnimation, "(ISB)V"),
        ODZ_REG(DzDoodadSetTimeScale, "(IR)V"),
        ODZ_REG(DzDoodadGetTimeScale, "(I)R"),
        ODZ_REG(DzDoodadGetCurrentAnimationIndex, "(I)I"),
        ODZ_REG(DzDoodadGetAnimationCount, "(I)I"),
        ODZ_REG(DzDoodadGetAnimationName, "(II)S"),
        ODZ_REG(DzDoodadGetAnimationTime, "(II)I"),
        ODZ_REG(DzUnlockOpCodeLimit, "(B)V"),
        ODZ_REG(DzSetClipboard, "(S)B"),
        ODZ_REG(DzDoodadRemove, "(I)V"),
        ODZ_REG(DzRemovePlayerTechResearched, "(Hplayer;II)V"),
        ODZ_REG(DzUnitFindAbility, "(Hunit;I)Hability;"),
        ODZ_REG(DzAbilitySetStringData, "(Hability;SS)V"),
        ODZ_REG(DzAbilitySetEnable, "(Hability;BB)V"),
        ODZ_REG(DzUnitSetMoveType, "(Hunit;S)V"),
        ODZ_REG(DzFrameGetWidth, "(I)R"),
        ODZ_REG(DzFrameSetAnimateByIndex, "(III)V"),
        ODZ_REG(DzSetUnitDataCacheInteger, "(IIII)V"),
        ODZ_REG(DzUnitUIAddLevelArrayInteger, "(IIII)V"),
        ODZ_REG(DzItemSetModel, "(Hitem;S)V"),
        ODZ_REG(DzItemSetVertexColor, "(Hitem;I)V"),
        ODZ_REG(DzItemSetAlpha, "(Hitem;I)V"),
        ODZ_REG(DzItemSetPortrait, "(Hitem;S)V"),
        ODZ_REG(DzFrameHookHpBar, "(C)V"),
        ODZ_REG(DzFrameGetTriggerHpBarUnit, "()Hunit;"),
        ODZ_REG(DzFrameGetTriggerHpBar, "()I"),
        ODZ_REG(DzFrameGetUnitHpBar, "(Hunit;)I"),
        ODZ_REG(DzGetCursorFrame, "()I"),
        ODZ_REG(DzFrameGetPointValid, "(II)B"),
        ODZ_REG(DzFrameGetPointRelative, "(II)I"),
        ODZ_REG(DzFrameGetPointRelativePoint, "(II)I"),
        ODZ_REG(DzFrameGetPointX, "(II)R"),
        ODZ_REG(DzFrameGetPointY, "(II)R"),
        ODZ_REG(DzWriteLog, "(S)V"),
        ODZ_REG(DzTextTagGetFont, "()S"),
        ODZ_REG(DzTextTagSetFont, "(S)V"),
        ODZ_REG(DzTextTagSetStartAlpha, "(Htexttag;I)V"),
        ODZ_REG(DzTextTagGetShadowColor, "(Htexttag;)I"),
        ODZ_REG(DzTextTagSetShadowColor, "(Htexttag;I)V"),
        ODZ_REG(DzGroupGetCount, "(Hgroup;)I"),
        ODZ_REG(DzGroupGetUnitAt, "(Hgroup;I)Hunit;"),
        ODZ_REG(DzUnitCreateIllusion, "(Hplayer;IRRR)Hunit;"),
        ODZ_REG(DzUnitCreateIllusionFromUnit, "(Hunit;)Hunit;"),
        ODZ_REG(DzStringContains, "(SSB)B"),
        ODZ_REG(DzStringFind, "(SSIB)I"),
        ODZ_REG(DzStringFindFirstOf, "(SSIB)I"),
        ODZ_REG(DzStringFindFirstNotOf, "(SSIB)I"),
        ODZ_REG(DzStringFindLastOf, "(SSIB)I"),
        ODZ_REG(DzStringFindLastNotOf, "(SSIB)I"),
        ODZ_REG(DzStringTrimLeft, "(S)S"),
        ODZ_REG(DzStringTrimRight, "(S)S"),
        ODZ_REG(DzStringTrim, "(S)S"),
        ODZ_REG(DzStringReverse, "(S)S"),
        ODZ_REG(DzStringReplace, "(SSSB)S"),
        ODZ_REG(DzStringInsert, "(SIS)S"),
        ODZ_REG(DzBitGet, "(II)I"),
        ODZ_REG(DzBitSet, "(III)I"),
        ODZ_REG(DzBitGetByte, "(II)I"),
        ODZ_REG(DzBitSetByte, "(III)I"),
        ODZ_REG(DzBitNot, "(I)I"),
        ODZ_REG(DzBitAnd, "(II)I"),
        ODZ_REG(DzBitOr, "(II)I"),
        ODZ_REG(DzBitXor, "(II)I"),
        ODZ_REG(DzBitShiftLeft, "(II)I"),
        ODZ_REG(DzBitShiftRight, "(II)I"),
        ODZ_REG(DzBitToInt, "(IIII)I"),
        ODZ_REG(DzQueueGroupImmediateOrderById, "(Hgroup;I)B"),
        ODZ_REG(DzQueueGroupPointOrderById, "(Hgroup;IRR)B"),
        ODZ_REG(DzQueueGroupTargetOrderById, "(Hgroup;IHwidget;)B"),
        ODZ_REG(DzQueueIssueImmediateOrderById, "(Hunit;I)B"),
        ODZ_REG(DzQueueIssuePointOrderById, "(Hunit;IRR)B"),
        ODZ_REG(DzQueueIssueTargetOrderById, "(Hunit;IHwidget;)B"),
        ODZ_REG(DzQueueIssueInstantPointOrderById, "(Hunit;IRRHwidget;)B"),
        ODZ_REG(DzQueueIssueInstantTargetOrderById, "(Hunit;IHwidget;Hwidget;)B"),
        ODZ_REG(DzQueueIssueBuildOrderById, "(Hunit;IRR)B"),
        ODZ_REG(DzQueueIssueNeutralImmediateOrderById, "(Hplayer;Hunit;I)B"),
        ODZ_REG(DzQueueIssueNeutralPointOrderById, "(Hplayer;Hunit;IRR)B"),
        ODZ_REG(DzQueueIssueNeutralTargetOrderById, "(Hplayer;Hunit;IHwidget;)B"),
        ODZ_REG(DzUnitOrdersCount, "(Hunit;)I"),
        ODZ_REG(DzUnitOrdersClear, "(Hunit;B)V"),
        ODZ_REG(DzUnitOrdersExec, "(Hunit;)V"),
        ODZ_REG(DzUnitOrdersForceStop, "(Hunit;B)V"),
        ODZ_REG(DzUnitOrdersReverse, "(Hunit;)V"),
        ODZ_REG(DzXlsxOpen, "(S)I"),
        ODZ_REG(DzXlsxClose, "(I)B"),
        ODZ_REG(DzXlsxWorksheetGetRowCount, "(IS)I"),
        ODZ_REG(DzXlsxWorksheetGetColumnCount, "(IS)I"),
        ODZ_REG(DzXlsxWorksheetGetCellType, "(ISII)I"),
        ODZ_REG(DzXlsxWorksheetGetCellString, "(ISII)S"),
        ODZ_REG(DzXlsxWorksheetGetCellInteger, "(ISII)I"),
        ODZ_REG(DzXlsxWorksheetGetCellBoolean, "(ISII)B"),
        ODZ_REG(DzXlsxWorksheetGetCellFloat, "(ISII)R"),
        ODZ_REG(DzFrameSetTexCoord, "(IRRRR)V"),
        ODZ_REG(DzSetUnitAbilityRange, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityRange, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityArea, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityArea, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityCool, "(Hunit;IRR)B"),
        ODZ_REG(DzGetUnitAbilityCool, "(Hunit;I)R"),
        ODZ_REG(DzGetUnitAbilityMaxCool, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityDataA, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityDataA, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityDataB, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityDataB, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityDataC, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityDataC, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityDataD, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityDataD, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityDataE, "(Hunit;IR)B"),
        ODZ_REG(DzGetUnitAbilityDataE, "(Hunit;I)R"),
        ODZ_REG(DzSetUnitAbilityButtonPos, "(Hunit;III)B"),
        ODZ_REG(DzSetUnitAbilityHotkey, "(Hunit;IS)B"),
        ODZ_REG(DzConvertTargs2Str, "(I)S"),
        ODZ_REG(DzConvertStr2Targs, "(S)I"),
        ODZ_REG(DzSetUnitAbilityTargs, "(Hunit;II)B"),
        ODZ_REG(DzGetUnitAbilityTargs, "(Hunit;I)I"),
        ODZ_REG(DzSetUnitAbilityCost, "(Hunit;II)B"),
        ODZ_REG(DzGetUnitAbilityCost, "(Hunit;I)I"),
        ODZ_REG(DzSetUnitAbilityReqLevel, "(Hunit;II)B"),
        ODZ_REG(DzGetUnitAbilityReqLevel, "(Hunit;I)I"),
        ODZ_REG(DzSetUnitAbilityUnitId, "(Hunit;II)B"),
        ODZ_REG(DzGetUnitAbilityUnitId, "(Hunit;I)I"),
        ODZ_REG(DzSetUnitAbilityBuildOrderId, "(Hunit;II)B"),
        ODZ_REG(DzGetUnitAbilityBuildOrderId, "(Hunit;I)I"),
        ODZ_REG(DzSetUnitAbilityBuildModel, "(Hunit;ISR)B"),
        ODZ_REG(DzUnitHasAbility, "(Hunit;I)B"),
        ODZ_REG(KKCreateCommandButton, "()I"),
        ODZ_REG(KKDestroyCommandButton, "(I)V"),
        ODZ_REG(KKCommandButtonClick, "(II)V"),
        ODZ_REG(KKCommandTargetClick, "(IHwidget;)B"),
        ODZ_REG(KKCommandTerrainClick, "(IRRR)B"),
        ODZ_REG(KKSetCommandUnitAbility, "(IHunit;I)V"),
        ODZ_REG(DzItemGetVertexColor, "(Hitem;)I"),
        ODZ_REG(DzItemSetSize, "(Hitem;R)V"),
        ODZ_REG(DzItemGetSize, "(Hitem;)R"),
        ODZ_REG(DzItemMatRotateX, "(Hitem;R)V"),
        ODZ_REG(DzItemMatRotateY, "(Hitem;R)V"),
        ODZ_REG(DzItemMatRotateZ, "(Hitem;R)V"),
        ODZ_REG(DzItemMatScale, "(Hitem;RRR)V"),
        ODZ_REG(DzItemMatReset, "(Hitem;)V"),
        ODZ_REG(DzGetLastSelectedItem, "()Hitem;"),
        ODZ_REG(DzSetPariticle2Size, "(Hagent;R)V"),
        ODZ_REG(DzSetUnitCollisionSize, "(Hunit;R)V"),
        ODZ_REG(DzGetUnitCollisionSize, "(Hunit;)R"),
        ODZ_REG(DzSetWidgetTexture, "(Hagent;SI)V"),
        ODZ_REG(DzSetUnitSelectScale, "(Hunit;R)V"),
        ODZ_REG(DzSetUnitHitIgnore, "(Hunit;B)V"),
        ODZ_REG(DzEffectBindEffect, "(Hagent;SHeffect;)V"),

        // ---- KKPRE.j (all 40 unique natives) ----
        ODZ_REG(DzFrameSetIgnoreTrackEvents, "(IB)V"),
        ODZ_REG(DzFrameAddModel, "(I)I"),
        ODZ_REG(DzFrameSetModel2, "(ISI)V"),
        ODZ_REG(DzFrameAddModelEffect, "(ISS)I"),
        ODZ_REG(DzFrameRemoveModelEffect, "(II)V"),
        ODZ_REG(DzFrameSetModelAnimationByIndex, "(II)V"),
        ODZ_REG(DzFrameSetModelAnimation, "(IS)V"),
        ODZ_REG(DzFrameSetModelCameraSource, "(IRRR)V"),
        ODZ_REG(DzFrameSetModelCameraTarget, "(IRRR)V"),
        ODZ_REG(DzFrameSetModelSize, "(IR)V"),
        ODZ_REG(DzFrameGetModelSize, "(I)R"),
        ODZ_REG(DzFrameSetModelPosition, "(IRRR)V"),
        ODZ_REG(DzFrameSetModelX, "(IR)V"),
        ODZ_REG(DzFrameGetModelX, "(I)R"),
        ODZ_REG(DzFrameSetModelY, "(IR)V"),
        ODZ_REG(DzFrameGetModelY, "(I)R"),
        ODZ_REG(DzFrameSetModelZ, "(IR)V"),
        ODZ_REG(DzFrameGetModelZ, "(I)R"),
        ODZ_REG(DzFrameSetModelSpeed, "(IR)V"),
        ODZ_REG(DzFrameGetModelSpeed, "(I)R"),
        ODZ_REG(DzFrameSetModelScale, "(IRRR)V"),
        ODZ_REG(DzFrameSetModelMatReset, "(I)V"),
        ODZ_REG(DzFrameSetModelRotateX, "(IR)V"),
        ODZ_REG(DzFrameSetModelRotateY, "(IR)V"),
        ODZ_REG(DzFrameSetModelRotateZ, "(IR)V"),
        ODZ_REG(DzFrameSetModelColor, "(II)V"),
        ODZ_REG(DzFrameGetModelColor, "(I)I"),
        ODZ_REG(DzFrameSetModelTexture, "(ISI)V"),
        ODZ_REG(DzFrameSetModelParticle2Size, "(IR)V"),
        ODZ_REG(DzGetGlueUI, "()I"),
        ODZ_REG(DzFrameGetMouse, "()I"),
        ODZ_REG(DzFrameGetContext, "(I)I"),
        ODZ_REG(DzFrameSetNameContext, "(ISI)V"),
        ODZ_REG(DzFrameSetTextFontSpacing, "(IR)V"),
        ODZ_REG(KKCommandGetCooldownModel, "(I)I"),
        ODZ_REG(KKCommandSetCooldownModelSize, "(IR)V"),
        ODZ_REG(KKCommandSetCooldownModelSize2, "(IRR)V"),
        ODZ_REG(DzGetPlayerLastSelectedItem, "(Hplayer;)Hitem;"),
        ODZ_REG(DzGetCacheModelCount, "()I"),
        ODZ_REG(DzSetMaxFps, "(I)V"),
    };
    #undef ODZ_REG
    #undef ODZ_OPT

    uint32_t count = 0u;
    for (const auto& entry : kExtendedNatives) {
        if (api.RegisterNative(entry.fn, entry.name, entry.sig, entry.skipIfExists)) {
            ++count;
        }
    }
    g_RegisteredNativeCount.store(count, std::memory_order_release);
    if (api.reapplyAsyncHooks) {
        api.reapplyAsyncHooks();
    }
}

} // namespace

// ============================================================================
// Public C-ABI Exports
// ============================================================================
extern "C" {

void* __fastcall InitLocksAssign(void* self, void*, const void*) { return self; }
const char* __cdecl PluginName() { return "kkapi"; }

uint32_t __cdecl OpenDzGetExtendedRegisteredCount() {
    return g_RegisteredNativeCount.load(std::memory_order_acquire);
}

void __cdecl Initialize() {
    if (g_PluginInitState.load(std::memory_order_acquire) != 0) return;

    HMODULE hGame = opendz::FindWar3GameModule();
    const bool hasGame = (hGame != nullptr);
    if (hasGame) {
        if (!opendz::IsWar3Version127aFromYdbase()) return;
        kkapi_fast_mem::RegisterModuleReadableSections(hGame);
    }
    kkapi_fast_mem::RegisterModuleReadableSections(g_SelfModule);

    bool claimed = false;
    AcquireSRWLockExclusive(&g_InitLock);
    if (g_PluginInitState.load(std::memory_order_acquire) == 0) {
        g_PluginInitState.store(1, std::memory_order_release);
        claimed = true;
    }
    ReleaseSRWLockExclusive(&g_InitLock);
    if (!claimed) return;

    if (hasGame || GetModuleHandleW(L"ydbase.dll") != nullptr) {
        opendz::PinSelfModule(&Initialize);
    }

    auto& api = Api();
    if (api.Resolve()) {
        if (!g_ResetCbRegistered.exchange(true, std::memory_order_acq_rel) && api.registerGameReset) {
            api.registerGameReset(&OnGameReset, nullptr);
        }
        RegisterAllExtendedNatives();
    }

    g_PluginInitState.store(2, std::memory_order_release);
}

} // extern "C"

BOOL APIENTRY DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_SelfModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        return TRUE;
    }
    if (fdwReason == DLL_PROCESS_DETACH && lpvReserved == nullptr) {
        g_Xlsx.Clear();
        g_Objects.Reset();
    }
    return TRUE;
}

#pragma once
// ============================================================================
// OpenDzBridge.h — Clean-Room Open-Source OpenDzAPI <-> ydbase / Game.dll Bridge
// Copyright (c) 2026 WC3-Launcher Contributors (MIT License)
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
#include <cstring>
#include <string>
#include <vector>
#include "PeUtils.h"
#include "WinString.h"
#define YDBASE_CAPI_DYNAMIC
#include "../ydbase/ydbase_capi.h"

namespace opendz {

inline float JassRealToFloat(uint32_t bits) noexcept {
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

inline float JassRealPtrToFloat(const uint32_t* ptr) noexcept {
    if (!ptr) return 0.0f;
    return JassRealToFloat(*ptr);
}

inline uint32_t FloatToJassReal(float v) noexcept {
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return bits;
}

// Clean-room JASS string fake struct matching War3 1.27a input string object layout
// (same layout already verified in ydbase/Main.cpp and PlatformPlayerName.cpp).
struct JassStringFake {
    uint32_t pad0[2]{};
    void* self = nullptr;
    uint32_t pad1[4]{};
    const char* str = nullptr;

    explicit JassStringFake(const char* s) noexcept : self(this), str(s ? s : "") {}
    uint32_t Handle() const noexcept { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this)); }
};

inline HMODULE FindWar3GameModule() noexcept {
    HMODULE h = GetModuleHandleW(L"Game.dll");
    if (!h) h = GetModuleHandleW(L"game.dll");
    return h;
}

inline void PinSelfModule(const void* addrInModule) noexcept {
    if (!addrInModule) return;
    HMODULE pinned = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(addrInModule),
        &pinned);
}

inline bool IsWar3Version127aFromYdbase() noexcept {
    HMODULE hYd = GetModuleHandleW(L"ydbase.dll");
    if (!hYd) return true;
    using GetSearcherFn = void*(__cdecl*)();
    using GetVerFn = uint32_t(__thiscall*)(const void*);
    auto getSearcher = reinterpret_cast<GetSearcherFn>(GetProcAddress(hYd, "?get_war3_searcher@warcraft3@base@@YAAAVwar3_searcher@12@XZ"));
    auto getVer = reinterpret_cast<GetVerFn>(GetProcAddress(hYd, "?get_version@war3_searcher@warcraft3@base@@QBEIXZ"));
    if (!getSearcher || !getVer) return true;
    void* s = getSearcher();
    if (!s) return true;
    const uint32_t ver = getVer(s);
    return ver == 0u || ver == 7000u || ver == 52240u;
}

struct YdbaseApi {
    using JapiAddFn = bool(__cdecl*)(uintptr_t, const char*, const char*);
    using FromStringFn = const char*(__cdecl*)(uint32_t);
    using FromTrigStringFn = const char*(__cdecl*)(const char*);
    using CreateStringFn = uintptr_t(__cdecl*)(const char*);
    using HandleToObjFn = uintptr_t(__cdecl*)(uint32_t);
    using ObjToHandleFn = uint32_t(__cdecl*)(uintptr_t);
    using LocalPlayerFn = uintptr_t(__cdecl*)();
    using GetJassVmFn = uintptr_t(__cdecl*)();
    using GetNativeTblFn = uintptr_t(__cdecl*)();
    using RegisterResetFn = bool(__cdecl*)(ydbase_game_reset_fn, void*);
    using LookupFuncFn = bool(__cdecl*)(int, const char*, ydbase_func_info*);
    using CallCapiFn = uint32_t(__cdecl*)(const ydbase_func_info*, const uintptr_t*, uint32_t);
    using GetTableGenFn = uint32_t(__cdecl*)();
    using ReapplyHooksFn = void(__cdecl*)();
    using FromStringIdSafeFn = const char*(__cdecl*)(uint32_t);
    using GetWar3SearcherFn = void*(__cdecl*)();
    using GetGameUiFn = uintptr_t(__thiscall*)(void*, uint32_t, uint32_t);
    using GetVersionFn = uint32_t(__thiscall*)(const void*);
    using SearchStringFn = uintptr_t(__thiscall*)(const void*, const char*);
    using NextOpcodeFn = uintptr_t(__cdecl*)(uintptr_t, uint8_t, size_t);
    using ConvertFuncFn = uintptr_t(__cdecl*)(uintptr_t);

    HMODULE hYdbase = nullptr;
    JapiAddFn japiAdd = nullptr;
    FromStringFn fromString = nullptr;
    FromTrigStringFn fromTrigString = nullptr;
    CreateStringFn createString = nullptr;
    HandleToObjFn handleToObject = nullptr;
    ObjToHandleFn objectToHandle = nullptr;
    LocalPlayerFn localPlayer = nullptr;
    GetJassVmFn getJassVm = nullptr;
    GetNativeTblFn getNativeTable = nullptr;
    RegisterResetFn registerGameReset = nullptr;
    LookupFuncFn lookupFunc = nullptr;
    CallCapiFn callCapi = nullptr;
    GetTableGenFn getTableGen = nullptr;
    ReapplyHooksFn reapplyAsyncHooks = nullptr;
    FromStringIdSafeFn fromStringIdSafe = nullptr;
    GetWar3SearcherFn getWar3Searcher = nullptr;
    GetGameUiFn getGameUi = nullptr;
    GetVersionFn getVersion = nullptr;
    SearchStringFn searchString = nullptr;
    NextOpcodeFn nextOpcode = nullptr;
    ConvertFuncFn convertFunction = nullptr;

    enum HotNativeSlot : size_t {
        kHotGetLocalPlayer = 0,
        kHotGetPlayerId,
        kHotGetPlayerName,
        kHotIsTriggerEnabled,
        kHotTriggerEvaluate,
        kHotTriggerExecute,
        kHotCreateTrigger,
        kHotTriggerAddAction,
        kHotTriggerClearActions,
        kHotDestroyTrigger,
        kHotExecuteFunc,
        kHotCount
    };

    struct CachedHotNative {
        uint32_t gen = 0u;
        ydbase_func_info info{};
    };
    mutable SRWLOCK hotCacheLock = SRWLOCK_INIT;
    mutable CachedHotNative hotCache[kHotCount]{};

    struct PlayerIdEntry {
        uint32_t handle = 0u;
        int32_t pid = -1;
    };
    mutable SRWLOCK pidCacheLock = SRWLOCK_INIT;
    mutable PlayerIdEntry pidCache[32]{};

    void ResetSessionCache() const noexcept {
        AcquireSRWLockExclusive(&pidCacheLock);
        for (auto& e : pidCache) { e.handle = 0u; e.pid = -1; }
        ReleaseSRWLockExclusive(&pidCacheLock);
        AcquireSRWLockExclusive(&hotCacheLock);
        for (auto& c : hotCache) { c.gen = 0u; c.info = {}; }
        ReleaseSRWLockExclusive(&hotCacheLock);
    }

    mutable SRWLOCK resolveLock = SRWLOCK_INIT;
    std::atomic<bool> resolved{ false };

    bool Resolve() noexcept {
        if (resolved.load(std::memory_order_acquire)) return true;
        HMODULE mod = GetModuleHandleW(L"ydbase.dll");
        if (!mod) return false;
        AcquireSRWLockExclusive(&resolveLock);
        if (resolved.load(std::memory_order_acquire)) {
            ReleaseSRWLockExclusive(&resolveLock);
            return true;
        }
        hYdbase = mod;
        auto gp = [&](const char* sym) noexcept -> FARPROC { return GetProcAddress(mod, sym); };
        japiAdd = reinterpret_cast<JapiAddFn>(gp("?japi_add@jass@warcraft3@base@@YA_NIPBD0@Z"));
        fromString = reinterpret_cast<FromStringFn>(gp("?from_string@jass@warcraft3@base@@YAPBDI@Z"));
        fromTrigString = reinterpret_cast<FromTrigStringFn>(gp("?from_trigstring@jass@warcraft3@base@@YAPBDPBD@Z"));
        createString = reinterpret_cast<CreateStringFn>(gp("?create_string@jass@warcraft3@base@@YAIPBD@Z"));
        handleToObject = reinterpret_cast<HandleToObjFn>(gp("?handle_to_object@warcraft3@base@@YAII@Z"));
        objectToHandle = reinterpret_cast<ObjToHandleFn>(gp("?object_to_handle@warcraft3@base@@YAII@Z"));
        localPlayer = reinterpret_cast<LocalPlayerFn>(gp("?local@player@warcraft3@base@@YAIXZ"));
        getJassVm = reinterpret_cast<GetJassVmFn>(gp("?get_jass_vm@warcraft3@base@@YAPAUjass_vm_t@12@XZ"));
        getNativeTable = reinterpret_cast<GetNativeTblFn>(gp("?get_native_function_hashtable@warcraft3@base@@YAPAUnative_func_table@hashtable@12@XZ"));
        registerGameReset = reinterpret_cast<RegisterResetFn>(gp("ydbase_register_game_reset_cb"));
        lookupFunc = reinterpret_cast<LookupFuncFn>(gp("ydbase_jass_lookup_function"));
        callCapi = reinterpret_cast<CallCapiFn>(gp("ydbase_jass_call_capi"));
        getTableGen = reinterpret_cast<GetTableGenFn>(gp("ydbase_jass_get_table_generation"));
        reapplyAsyncHooks = reinterpret_cast<ReapplyHooksFn>(gp("ydbase_jass_reapply_async_hooks"));
        fromStringIdSafe = reinterpret_cast<FromStringIdSafeFn>(gp("ydbase_jass_from_stringid_safe"));
        getWar3Searcher = reinterpret_cast<GetWar3SearcherFn>(gp("?get_war3_searcher@warcraft3@base@@YAAAVwar3_searcher@12@XZ"));
        getGameUi = reinterpret_cast<GetGameUiFn>(gp("?get_gameui@war3_searcher@warcraft3@base@@QAEIII@Z"));
        getVersion = reinterpret_cast<GetVersionFn>(gp("?get_version@war3_searcher@warcraft3@base@@QBEIXZ"));
        searchString = reinterpret_cast<SearchStringFn>(gp("?search_string@basic_searcher@warcraft3@base@@QBEIPBD@Z"));
        nextOpcode = reinterpret_cast<NextOpcodeFn>(gp("?next_opcode@warcraft3@base@@YAIIEI@Z"));
        convertFunction = reinterpret_cast<ConvertFuncFn>(gp("?convert_function@warcraft3@base@@YAII@Z"));
        const bool ok = (japiAdd != nullptr);
        if (ok) {
            resolved.store(true, std::memory_order_release);
        }
        ReleaseSRWLockExclusive(&resolveLock);
        return ok;
    }

    const char* ReadJassString(uint32_t handle) const noexcept {
        if (!handle) return "";
        const char* raw = nullptr;
        if (fromString) {
            __try {
                raw = fromString(handle);
                if (raw && fromTrigString) raw = fromTrigString(raw);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                raw = nullptr;
            }
        }
        return raw ? raw : "";
    }

    uint32_t MakeJassString(const char* s) const noexcept {
        if (!createString) return 0u;
        const char* safe = s ? s : "";
        __try {
            return static_cast<uint32_t>(createString(safe));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0u;
        }
    }

    uint32_t MakeJassString(const std::string& s) const noexcept {
        return MakeJassString(s.c_str());
    }

    bool LookupJass(const char* name, ydbase_func_info& outInfo) const noexcept {
        outInfo = {};
        if (!lookupFunc || !name || !*name) return false;
        if (lookupFunc(YDBASE_FUNC_TABLE_JASS, name, &outInfo) && outInfo.valid) return true;
        if (lookupFunc(YDBASE_FUNC_TABLE_JAPI, name, &outInfo) && outInfo.valid) return true;
        return false;
    }

    bool HasJapiNative(const char* name) const noexcept {
        ydbase_func_info info{};
        return lookupFunc && name && *name &&
               lookupFunc(YDBASE_FUNC_TABLE_JAPI, name, &info) && info.valid;
    }

    bool RegisterNative(uintptr_t fn, const char* name, const char* sig, bool skipIfExists = false) const noexcept {
        if (!japiAdd || !fn || !name || !*name || !sig || !*sig) return false;
        if (skipIfExists && HasJapiNative(name)) return true;
        return japiAdd(fn, name, sig);
    }

    uint32_t CallJass0(const char* name) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupJass(name, info)) return 0u;
        __try { return callCapi(&info, nullptr, 0u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t CallJass1(const char* name, uintptr_t a0) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupJass(name, info)) return 0u;
        const uintptr_t args[1] = { a0 };
        __try { return callCapi(&info, args, 1u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t CallJass2(const char* name, uintptr_t a0, uintptr_t a1) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupJass(name, info)) return 0u;
        const uintptr_t args[2] = { a0, a1 };
        __try { return callCapi(&info, args, 2u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t CallJass3(const char* name, uintptr_t a0, uintptr_t a1, uintptr_t a2) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupJass(name, info)) return 0u;
        const uintptr_t args[3] = { a0, a1, a2 };
        __try { return callCapi(&info, args, 3u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t CallJass4(const char* name, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupJass(name, info)) return 0u;
        const uintptr_t args[4] = { a0, a1, a2, a3 };
        __try { return callCapi(&info, args, 4u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    bool LookupHotJass(HotNativeSlot slot, const char* name, ydbase_func_info& outInfo) const noexcept {
        if (!getTableGen) return LookupJass(name, outInfo);
        const uint32_t gen = getTableGen();
        if (gen != 0u) {
            AcquireSRWLockShared(&hotCacheLock);
            const bool hit = (hotCache[slot].gen == gen && hotCache[slot].info.valid);
            if (hit) outInfo = hotCache[slot].info;
            ReleaseSRWLockShared(&hotCacheLock);
            if (hit) return true;
        }
        if (!LookupJass(name, outInfo)) return false;
        if (gen != 0u && outInfo.valid) {
            AcquireSRWLockExclusive(&hotCacheLock);
            hotCache[slot].gen = gen;
            hotCache[slot].info = outInfo;
            ReleaseSRWLockExclusive(&hotCacheLock);
        }
        return true;
    }

    uint32_t CallHot0(HotNativeSlot slot, const char* name) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupHotJass(slot, name, info)) return 0u;
        __try { return callCapi(&info, nullptr, 0u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t CallHot1(HotNativeSlot slot, const char* name, uintptr_t a0) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupHotJass(slot, name, info)) return 0u;
        const uintptr_t args[1] = { a0 };
        __try { return callCapi(&info, args, 1u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t CallHot2(HotNativeSlot slot, const char* name, uintptr_t a0, uintptr_t a1) const noexcept {
        ydbase_func_info info{};
        if (!callCapi || !LookupHotJass(slot, name, info)) return 0u;
        const uintptr_t args[2] = { a0, a1 };
        __try { return callCapi(&info, args, 2u); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
    }

    uint32_t GetLocalPlayerHandle() const noexcept {
        return CallHot0(kHotGetLocalPlayer, "GetLocalPlayer");
    }

    int32_t GetPlayerIndex(uint32_t playerHandle) const noexcept {
        if (!playerHandle) return -1;
        const size_t idx = (playerHandle ^ (playerHandle >> 5)) & 31u;
        AcquireSRWLockShared(&pidCacheLock);
        const bool hit = (pidCache[idx].handle == playerHandle && pidCache[idx].pid >= 0);
        const int32_t cached = pidCache[idx].pid;
        ReleaseSRWLockShared(&pidCacheLock);
        if (hit) return cached;
        const int32_t pid = static_cast<int32_t>(CallHot1(kHotGetPlayerId, "GetPlayerId", playerHandle));
        if (pid >= 0 && pid < 24) {
            AcquireSRWLockExclusive(&pidCacheLock);
            pidCache[idx].handle = playerHandle;
            pidCache[idx].pid = pid;
            ReleaseSRWLockExclusive(&pidCacheLock);
        }
        return pid;
    }

    std::string GetPlayerNameUtf8(uint32_t playerHandle) const {
        if (!playerHandle) return {};
        const uint32_t strId = CallHot1(kHotGetPlayerName, "GetPlayerName", playerHandle);
        if (!strId || !fromStringIdSafe) return {};
        const char* s = fromStringIdSafe(strId);
        return s ? std::string(s) : std::string{};
    }

    void ExecuteJassFuncName(const char* funcName) const noexcept {
        if (!funcName || !*funcName) return;
        JassStringFake fake(funcName);
        CallHot1(kHotExecuteFunc, "ExecuteFunc", fake.Handle());
    }

    void ExecuteJassTrigger(uint32_t triggerHandle) const noexcept {
        if (!triggerHandle) return;
        if (CallHot1(kHotIsTriggerEnabled, "IsTriggerEnabled", triggerHandle) == 0u) return;
        if (CallHot1(kHotTriggerEvaluate, "TriggerEvaluate", triggerHandle) != 0u) {
            CallHot1(kHotTriggerExecute, "TriggerExecute", triggerHandle);
        }
    }

    void ExecuteJassCode(uint32_t codeHandle) const noexcept {
        if (!codeHandle) return;
        const uint32_t trig = CallHot0(kHotCreateTrigger, "CreateTrigger");
        if (!trig) return;
        CallHot2(kHotTriggerAddAction, "TriggerAddAction", trig, codeHandle);
        CallHot1(kHotTriggerExecute, "TriggerExecute", trig);
        CallHot1(kHotTriggerClearActions, "TriggerClearActions", trig);
        CallHot1(kHotDestroyTrigger, "DestroyTrigger", trig);
    }

    uintptr_t GetGameUiPtr() const noexcept {
        if (getWar3Searcher && getGameUi) {
            __try {
                void* searcher = getWar3Searcher();
                if (searcher) {
                    const uintptr_t ui = getGameUi(searcher, 0u, 0u);
                    if (ui >= 0x10000u) return ui;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        HMODULE hGame = FindWar3GameModule();
        if (!hGame) return 0u;
        const uintptr_t slot = reinterpret_cast<uintptr_t>(hGame) + 0xBE6350u;
        __try {
            const uintptr_t ui = *reinterpret_cast<const uintptr_t*>(slot);
            return (ui >= 0x10000u) ? ui : 0u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0u;
        }
    }
};

inline YdbaseApi& Api() noexcept {
    static YdbaseApi s_api;
    return s_api;
}

inline uintptr_t GameDllBase() noexcept {
    static std::atomic<uintptr_t> s_cached{ 0u };
    uintptr_t base = s_cached.load(std::memory_order_acquire);
    if (base != 0u) return base;
    HMODULE hGame = FindWar3GameModule();
    if (!hGame) return 0u;
    base = reinterpret_cast<uintptr_t>(hGame);
    s_cached.store(base, std::memory_order_release);
    return base;
}

struct NativeRegEntry {
    uintptr_t fn;
    const char* name;
    const char* sig;
    bool skipIfExists;
};

template <typename Fn>
inline uintptr_t FnPtr(Fn fn) noexcept {
    return reinterpret_cast<uintptr_t>(fn);
}

// ANSI-safe module path helper with 8.3 short-path fallback (preserves KK-09 & PP-17)
inline DWORD ConvertWidePathToAnsiSafe(const wchar_t* wideBuf, LPSTR lpFilename, DWORD nSize) noexcept {
    if (!wideBuf || !lpFilename || nSize == 0u) return 0u;
    char ansiBuf[2048]{};
    BOOL usedDefault = FALSE;
    int needed = WideCharToMultiByte(
        CP_ACP, WC_NO_BEST_FIT_CHARS, wideBuf, -1,
        ansiBuf, static_cast<int>(_countof(ansiBuf)), nullptr, &usedDefault);
    if (needed <= 0 || usedDefault) {
        wchar_t shortBuf[2048]{};
        const DWORD slen = ::GetShortPathNameW(wideBuf, shortBuf, static_cast<DWORD>(_countof(shortBuf)));
        if (slen > 0u && slen < _countof(shortBuf)) {
            BOOL shortDefault = FALSE;
            const int shortNeeded = WideCharToMultiByte(
                CP_ACP, WC_NO_BEST_FIT_CHARS, shortBuf, -1,
                ansiBuf, static_cast<int>(_countof(ansiBuf)), nullptr, &shortDefault);
            if (shortNeeded > 0 && !shortDefault) {
                needed = shortNeeded;
            }
        }
    }
    if (needed <= 0) return 0u;
    const DWORD charLen = static_cast<DWORD>(needed - 1);
    if (charLen < nSize) {
        std::memcpy(lpFilename, ansiBuf, charLen + 1u);
        SetLastError(ERROR_SUCCESS);
        return charLen;
    }
    std::memcpy(lpFilename, ansiBuf, nSize - 1u);
    lpFilename[nSize - 1u] = '\0';
    SetLastError(ERROR_INSUFFICIENT_BUFFER);
    return nSize;
}

inline std::string GetModuleDirectoryAnsiSafe(HMODULE hMod) {
    wchar_t wideBuf[2048]{};
    const DWORD wlen = ::GetModuleFileNameW(hMod, wideBuf, static_cast<DWORD>(_countof(wideBuf)));
    if (wlen == 0u || wlen >= _countof(wideBuf)) return {};
    wchar_t* slash = wcsrchr(wideBuf, L'\\');
    if (slash) *(slash + 1) = L'\0';
    char ansiBuf[2048]{};
    const DWORD alen = ConvertWidePathToAnsiSafe(wideBuf, ansiBuf, static_cast<DWORD>(_countof(ansiBuf)));
    if (alen == 0u || alen >= _countof(ansiBuf)) return {};
    return std::string(ansiBuf, alen);
}

inline std::wstring GetModuleDirectoryWide(HMODULE hMod) {
    wchar_t wideBuf[2048]{};
    const DWORD wlen = ::GetModuleFileNameW(hMod, wideBuf, static_cast<DWORD>(_countof(wideBuf)));
    if (wlen == 0u || wlen >= _countof(wideBuf)) return {};
    wchar_t* slash = wcsrchr(wideBuf, L'\\');
    if (slash) *(slash + 1) = L'\0';
    return std::wstring(wideBuf);
}

// Read file either from local filesystem or from Storm.dll MPQ archive if in War3.
inline bool ReadLocalOrMpqFile(const char* pathUtf8, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    if (!pathUtf8 || !*pathUtf8) return false;

    // 1. Try Storm.dll SFileOpenFileEx / SFileGetFileSize / SFileReadFile / SFileCloseFile
    if (HMODULE hStorm = GetModuleHandleW(L"Storm.dll")) {
        using SFileOpenFileExFn = BOOL(WINAPI*)(HANDLE, const char*, DWORD, HANDLE*);
        using SFileGetFileSizeFn = DWORD(WINAPI*)(HANDLE, DWORD*);
        using SFileReadFileFn = BOOL(WINAPI*)(HANDLE, void*, DWORD, DWORD*, LPOVERLAPPED);
        using SFileCloseFileFn = BOOL(WINAPI*)(HANDLE);
        auto fnOpen = reinterpret_cast<SFileOpenFileExFn>(GetProcAddress(hStorm, MAKEINTRESOURCEA(268)));
        auto fnSize = reinterpret_cast<SFileGetFileSizeFn>(GetProcAddress(hStorm, MAKEINTRESOURCEA(265)));
        auto fnRead = reinterpret_cast<SFileReadFileFn>(GetProcAddress(hStorm, MAKEINTRESOURCEA(269)));
        auto fnClose = reinterpret_cast<SFileCloseFileFn>(GetProcAddress(hStorm, MAKEINTRESOURCEA(253)));
        if (fnOpen && fnSize && fnRead && fnClose) {
            HANDLE hFile = nullptr;
            if (fnOpen(nullptr, pathUtf8, 0u, &hFile) && hFile) {
                DWORD highSize = 0u;
                const DWORD lowSize = fnSize(hFile, &highSize);
                if (lowSize != INVALID_FILE_SIZE && highSize == 0u && lowSize <= 64u * 1024u * 1024u) {
                    outBytes.resize(lowSize);
                    DWORD readBytes = 0u;
                    const BOOL ok = (lowSize == 0u) ? TRUE : fnRead(hFile, outBytes.data(), lowSize, &readBytes, nullptr);
                    fnClose(hFile);
                    if (ok) {
                        outBytes.resize(readBytes);
                        return true;
                    }
                    outBytes.clear();
                } else {
                    fnClose(hFile);
                }
            }
        }
    }

    // 2. Fallback to Win32 filesystem (UTF-8 path, relative to War3 exe dir or absolute)
    std::wstring wpath = wc3_common::Utf8ToWide(std::string_view(pathUtf8));
    if (wpath.empty()) return false;
    HANDLE hFile = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        std::wstring baseDir = GetModuleDirectoryWide(nullptr);
        if (!baseDir.empty()) {
            std::wstring combined = baseDir + wpath;
            hFile = CreateFileW(combined.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        }
    }
    if (hFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart < 0 || sz.QuadPart > 64LL * 1024LL * 1024LL) {
        CloseHandle(hFile);
        return false;
    }
    outBytes.resize(static_cast<size_t>(sz.QuadPart));
    DWORD totalRead = 0u;
    bool readOk = true;
    while (totalRead < outBytes.size()) {
        DWORD chunk = 0u;
        if (!ReadFile(hFile, outBytes.data() + totalRead,
                      static_cast<DWORD>(outBytes.size() - totalRead), &chunk, nullptr)) {
            readOk = false;
            break;
        }
        if (chunk == 0u) {
            break;
        }
        totalRead += chunk;
    }
    CloseHandle(hFile);
    if (!readOk) {
        outBytes.clear();
        return false;
    }
    outBytes.resize(totalRead);
    return true;
}

} // namespace opendz

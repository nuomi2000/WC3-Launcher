#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <new>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>

#include "../common/WinString.h"

extern "C" {
#include "../../tests/native/third_party/lua53/lua.h"
#include "../../tests/native/third_party/lua53/lualib.h"
#include "../../tests/native/third_party/lua53/lauxlib.h"
#include "../../tests/native/third_party/lua53/lstate.h"

int luaopen_cjson(lua_State* L);
int luaopen_cjson_safe(lua_State* L);
int luaopen_pb(lua_State* L);
int luaopen_md5(lua_State* L);
}

#include "EmbeddedScripts.h"

namespace CloudScript {

namespace fs = std::filesystem;

static fs::path NarrowToPath(const std::string& s) noexcept {
    if (s.empty()) return {};
    try {
        std::wstring wide = wc3_common::Utf8OrAcpToWide(s);
        if (!wide.empty()) return fs::path(std::move(wide));
        wide.assign(s.begin(), s.end());
        return fs::path(std::move(wide));
    } catch (...) { return {}; }
}

static bool ReadTextFile(const fs::path& path, std::string& out, bool stripBom, size_t maxBytes = 0u) noexcept {
    try {
        if (maxBytes > 0u) {
            std::error_code ec;
            if (const auto sz = fs::file_size(path, ec); ec || sz > maxBytes) return false;
        }
        std::ifstream ifs(path, std::ios::in | std::ios::binary);
        if (!ifs.is_open()) return false;
        out.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        if (stripBom && out.size() >= 3u && static_cast<unsigned char>(out[0]) == 0xEFu &&
            static_cast<unsigned char>(out[1]) == 0xBBu && static_cast<unsigned char>(out[2]) == 0xBFu) {
            out.erase(0, 3);
        }
        return true;
    } catch (...) { return false; }
}

static bool ResolveSandboxPath(const std::string& rootDir, const std::string& rel, fs::path& outFull, bool& outBadRoot) noexcept {
    std::error_code ec;
    const fs::path base = fs::weakly_canonical(NarrowToPath(rootDir), ec);
    if (ec || base.empty()) { outBadRoot = true; return false; }
    outBadRoot = false;
    outFull = fs::weakly_canonical(base / NarrowToPath(rel), ec);
    if (ec) return false;
    const auto mm = std::mismatch(base.begin(), base.end(), outFull.begin(), outFull.end());
    return mm.first == base.end() && fs::is_regular_file(outFull, ec) && !ec;
}

static bool CheckRelPath(const std::string& rel, bool moduleMode, bool& outBadSep) noexcept {
    outBadSep = false;
    if (rel.empty()) return false;
    const char f = rel.front(), b = rel.back();
    if (f == '/' || b == '/' || f == '\\' || b == '\\' || rel.find("..") != std::string::npos) return false;
    if (moduleMode && (f == '.' || b == '.' || rel.find("//") != std::string::npos ||
        rel.find("/.") != std::string::npos || rel.find("./") != std::string::npos)) return false;
    for (char ch : rel) {
        if (ch == '\\') { outBadSep = true; return false; }
        if (static_cast<unsigned char>(ch) < 0x20u || std::strchr("<>:\"|?*", ch) != nullptr) return false;
    }
    return true;
}

static void SetFieldFn(lua_State* L, int tblIdx, const char* key, lua_CFunction fn) {
    lua_pushcfunction(L, fn);
    lua_setfield(L, tblIdx < 0 ? (tblIdx - 1) : tblIdx, key);
}

class NativeInterface {
public:
    virtual ~NativeInterface() = default;
    virtual void Log(int level, const char* msg) = 0;
    virtual const char* MsGetPlayerName(int playerIndex) = 0;
    virtual int MsGetPlayerMapLevel(int playerIndex) = 0;
    virtual int MsGetPlayerMapExp(int playerIndex) = 0;
    virtual int MsGetPlayerItem(int playerIndex, const char* key) = 0;
    virtual int MsGetPlayedTime(int playerIndex) = 0;
    virtual int MsGetPlayedCount(int playerIndex) = 0;
    virtual int MsGetTestPlayTime(int playerIndex) = 0;
    virtual int MsGetRoomStartTs() = 0;
    virtual int MsGetRoomLoadedTs() = 0;
    virtual int MsGetRoomGameTime() = 0;
    virtual int MsGetRoomPlayerCount() = 0;
    virtual int MsGetRoomModeId() = 0;
    virtual const char* MsGetScriptArchive(int playerIndex, int* outLen) = 0;
    virtual int MsSaveScriptArchive(int playerIndex, const char* data, int len) = 0;
    virtual const char* MsGetCommonArchive(int playerIndex, const char* key, int* outLen) = 0;
    virtual const char* MsGetReadArchive(int playerIndex, const char* key, int* outLen) = 0;
    virtual int MsSendMlEvent(int playerIndex, const char* eventName, const char* data) = 0;
    virtual int MsSetCommonArchive(int playerIndex, const char* key, const char* data) = 0;
    virtual int MsSetReadArchive(int playerIndex, const char* key, const char* data) = 0;
    virtual int MsConsumeItem(int playerIndex, const char* data) = 0;
    virtual const char* MsGetCfgArchive(int playerIndex, const char* key, int* outLen) = 0;
    virtual int MsEnd(int playerIndex, const char* data) = 0;
    virtual int64_t MsGetPlayerGuid(int playerIndex) = 0;
    virtual int MsGetPlayerPlatLevel(int playerIndex) = 0;
    virtual int MsGetPlayerVipLevel(int playerIndex) = 0;
    virtual int MsGetPlayerMapVipLevel(int playerIndex) = 0;
    virtual int MsGetPlatVipType(int playerIndex, int type) = 0;
    virtual int MsGetPlayerIsAuthor(int playerIndex) = 0;
    virtual int MsGetPlayerIsCollected(int playerIndex) = 0;
    virtual int MsGetPlayerIsBackflow(int playerIndex) = 0;
    virtual const char* MsGetMapVersion() = 0;
    virtual int MsGetEnvType() = 0;
    virtual int MsGetPrebookCount() = 0;
    virtual int MsGetPlayerDayRounds(int playerIndex) = 0;
    virtual int MsGetPlayerSinceLastGame(int playerIndex) = 0;
    virtual int MsGetPlayerLotteryCount(int playerIndex, int lotteryId) = 0;
    virtual int MsGetPlayerAchievePoint(int playerIndex) = 0;
    virtual int MsGetPlayerAchieveDone(int playerIndex, const char* achieveKey) = 0;
    virtual int MsGetPlayerTaskTotalProgress(int playerIndex, int taskId) = 0;
    virtual int MsGetPlayerTaskCurProgress(int playerIndex, int taskId) = 0;
    virtual int MsGetPlayerTaskDone(int playerIndex, int taskId) = 0;
    virtual int MsGetPlayerSignInTotal(int playerIndex) = 0;
    virtual int MsGetPlayerSignInContMax(int playerIndex) = 0;
    virtual int MsGetPlayerSignInContCur(int playerIndex) = 0;
    virtual int MsGetPlayerHasTopic(int playerIndex) = 0;
    virtual int MsGetPlayerIsManager(int playerIndex) = 0;
    virtual int MsGetPlayerTopicCount(int playerIndex) = 0;
    virtual int MsGetPlayerCommentCount(int playerIndex) = 0;
    virtual int MsGetPlayerHappyCount(int playerIndex) = 0;
    virtual int MsGetPlayerBestCount(int playerIndex) = 0;
    virtual int MsGetPlayerAppraiseCount(int playerIndex) = 0;
    virtual int MsGetPlayerIsPinned(int playerIndex) = 0;
    virtual int64_t MsGetPlayerPetAdvTime(int playerIndex) = 0;
    virtual int MsGetPlayerGuildLevel(int playerIndex) = 0;
    virtual int MsGetPlayerRanking(int playerIndex, int rankId) = 0;
    virtual const char* MsGetRankPlayerName(int rankId, int rankIndex) = 0;
    virtual int MsGetPlayerRankValue(int playerIndex, int rankId) = 0;
    virtual int MsGetRankValue(int rankId, int rankIndex) = 0;
};

class ScriptRunner {
public:
    virtual ~ScriptRunner() = default;
    virtual bool Start(const char* rootDir) = 0;
    virtual void Tick() = 0;
    virtual void OnEvent(const char* eventName, const char* data, int playerIndex) = 0;
    virtual uint64_t GetMemoryUsage() = 0;
};

struct QueuedEvent { std::string eventName, data; int playerIndex = 0; };

class ScriptRunnerImpl final : public ScriptRunner {
public:
    explicit ScriptRunnerImpl(NativeInterface* native)
        : m_native(native), m_lastTickTime(std::chrono::steady_clock::now()) {
        if ((m_L = luaL_newstate()) == nullptr) return;
        *reinterpret_cast<ScriptRunnerImpl**>(lua_getextraspace(m_L)) = this;
        InitSandboxedLibraries();
        RegisterNativeFunctions();
        InitEmbeddedScripts();
        SetHook(m_L, kInstructionHookStep);
    }

    ~ScriptRunnerImpl() override {
        m_destroying.store(true, std::memory_order_release);
        m_started.store(false, std::memory_order_release);
        std::lock_guard<std::recursive_mutex> luaLock(m_luaMutex);
        if (m_L) { lua_close(m_L); m_L = nullptr; }
    }

    bool Start(const char* rootDir) override {
        if (IsDestroying() || !rootDir) return false;
        std::lock_guard<std::recursive_mutex> luaLock(m_luaMutex);
        if (IsDestroying() || !m_L) return false;
        m_started.store(false, std::memory_order_release);

        m_rootDir = rootDir;
        const std::string pkgPath = m_rootDir + "/?.lua;" + m_rootDir + "/?/init.lua";
        lua_rawgeti(m_L, LUA_REGISTRYINDEX, m_packageRef);
        lua_pushlstring(m_L, pkgPath.data(), pkgPath.size());
        lua_setfield(m_L, -2, "path");
        lua_pop(m_L, 1);

        std::string code;
        if (!ReadTextFile(NarrowToPath(m_rootDir) / L"main.lua", code, true)) {
            LogError("cannot open main.lua");
            return false;
        }
        ResetBudget();
        if (luaL_loadbufferx(m_L, code.data(), code.size(), "@main.lua", "t") != LUA_OK) {
            LogAndPopError();
            return false;
        }
        if (!RunProtectedCall(0, true)) return false;
        m_lastTickTime = std::chrono::steady_clock::now();
        m_started.store(true, std::memory_order_release);
        return true;
    }

    void Tick() override {
        if (!IsActive()) return;
        std::lock_guard<std::recursive_mutex> luaLock(m_luaMutex);
        if (!m_L || !IsActive()) return;

        for (;;) {
            QueuedEvent ev;
            int handlerRef = LUA_NOREF;
            {
                std::lock_guard<std::mutex> lock(m_queueMutex);
                if (m_eventQueue.empty()) break;
                ev = std::move(m_eventQueue.front());
                m_eventQueue.pop_front();
                if (auto it = m_eventHandlers.find(ev.eventName); it != m_eventHandlers.end()) handlerRef = it->second;
            }
            if (handlerRef != LUA_NOREF) {
                ResetBudget();
                lua_rawgeti(m_L, LUA_REGISTRYINDEX, handlerRef);
                lua_pushlstring(m_L, ev.eventName.data(), ev.eventName.size());
                lua_pushlstring(m_L, ev.data.data(), ev.data.size());
                lua_pushinteger(m_L, ev.playerIndex);
                RunProtectedCall(3, true);
            }
        }
        const auto now = std::chrono::steady_clock::now();
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastTickTime).count();
        m_lastTickTime = now;
        if (m_tickRef != LUA_NOREF) {
            ResetBudget();
            lua_rawgeti(m_L, LUA_REGISTRYINDEX, m_tickRef);
            lua_pushinteger(m_L, static_cast<lua_Integer>(elapsedMs));
            RunProtectedCall(1, true);
        }
    }

    void OnEvent(const char* eventName, const char* data, int playerIndex) override {
        if (!eventName || IsDestroying()) return;
        std::lock_guard<std::mutex> lock(m_queueMutex);
        if (m_eventHandlers.find(eventName) != m_eventHandlers.end()) {
            m_eventQueue.push_back({ eventName, data ? data : "", playerIndex });
        }
    }

    uint64_t GetMemoryUsage() override {
        if (IsDestroying()) return 0;
        std::lock_guard<std::recursive_mutex> luaLock(m_luaMutex);
        if (!m_L || IsDestroying()) return 0;
        const int kb = lua_gc(m_L, LUA_GCCOUNT, 0), rem = lua_gc(m_L, LUA_GCCOUNTB, 0);
        return static_cast<uint64_t>((static_cast<double>(rem) * 0.0009765625 + static_cast<double>(kb)) * 1024.0);
    }

    static ScriptRunnerImpl* FromState(lua_State* L) {
        return *reinterpret_cast<ScriptRunnerImpl**>(lua_getextraspace(L));
    }

    NativeInterface* m_native = nullptr;
    lua_State* m_L = nullptr;
    int m_packageRef = LUA_NOREF, m_tickRef = LUA_NOREF;
    uint32_t m_instructionCount = 0, m_wallClockCheckTicks = 0;
    bool m_timedOut = false, m_hasCallDeadline = false;
    std::chrono::steady_clock::time_point m_callDeadline, m_lastTickTime;
    std::unordered_map<std::string, int> m_eventHandlers;
    std::recursive_mutex m_luaMutex;
    std::mutex m_queueMutex;
    std::deque<QueuedEvent> m_eventQueue;
    std::atomic<bool> m_started{ false }, m_destroying{ false };
    std::string m_rootDir;

private:
    static constexpr int kInstructionHookStep = 16384;
    static constexpr uint32_t kWallClockCheckInterval = 4u;
    static constexpr uint32_t kMaxInstructionsPerCall = 30000000u;
    static constexpr uint32_t kCoroutineOpCost = 128u;
    static constexpr std::chrono::milliseconds kMaxWallTimePerCall{ 5000 };

    bool IsDestroying() const noexcept { return m_destroying.load(std::memory_order_acquire); }
    bool IsActive() const noexcept { return m_started.load(std::memory_order_acquire) && !IsDestroying(); }
    void LogError(const char* msg) { if (m_native && msg) m_native->Log(4, msg); }
    void LogAndPopError() { LogError(lua_tolstring(m_L, -1, nullptr)); lua_pop(m_L, 1); }

    static void SetHook(lua_State* target, int step) noexcept {
        if (target) lua_sethook(target, &ScriptRunnerImpl::CountHook, LUA_MASKCOUNT, step);
    }

    bool RunProtectedCall(int nargs, bool checkTimeout) {
        if (lua_pcall(m_L, nargs, 0, 0) != LUA_OK) { LogAndPopError(); return false; }
        if (checkTimeout && m_timedOut) { LogError("Script run too long"); return false; }
        return true;
    }

    void AddInstructions(uint32_t delta) noexcept {
        if (delta == 0u) return;
        m_instructionCount = (m_instructionCount > kMaxInstructionsPerCall ||
            kMaxInstructionsPerCall - m_instructionCount < delta)
            ? (kMaxInstructionsPerCall + 1u) : (m_instructionCount + delta);
    }

    int DesiredStep() const noexcept {
        if (m_timedOut || m_instructionCount >= kMaxInstructionsPerCall) return 1;
        return static_cast<int>((std::min<uint32_t>)(
            kMaxInstructionsPerCall - m_instructionCount, static_cast<uint32_t>(kInstructionHookStep)));
    }

    bool IsExpired() const noexcept {
        return m_timedOut || m_instructionCount > kMaxInstructionsPerCall ||
               (m_hasCallDeadline && std::chrono::steady_clock::now() >= m_callDeadline);
    }

    void FlushProgress(lua_State* L) noexcept {
        if (L && L->basehookcount > 0 && L->hookcount > 0 && L->hookcount < L->basehookcount) {
            AddInstructions(static_cast<uint32_t>(L->basehookcount - L->hookcount));
            L->hookcount = L->basehookcount;
        }
    }

    void SyncHook(lua_State* target, bool force) noexcept {
        if (!target) return;
        const int desired = DesiredStep();
        if (force || m_timedOut || target->hook != &ScriptRunnerImpl::CountHook ||
            (target->hookmask & LUA_MASKCOUNT) == 0 || target->basehookcount <= 0 ||
            target->basehookcount > desired || target->hookcount <= 0 || target->hookcount > desired) {
            SetHook(target, desired);
        }
    }

    void TriggerTimeout(lua_State* L, lua_State* other) {
        m_timedOut = true;
        for (lua_State* t : { L, other, m_L }) SetHook(t, 1);
        if (L) { L->errfunc = 0; luaL_error(L, "Script run too long"); }
    }

    void ResetBudget() {
        m_instructionCount = m_wallClockCheckTicks = 0;
        m_timedOut = false;
        m_callDeadline = std::chrono::steady_clock::now() + kMaxWallTimePerCall;
        m_hasCallDeadline = true;
        SetHook(m_L, kInstructionHookStep);
    }

    bool ChargeCoroutineOp(lua_State* L, lua_State* other) {
        FlushProgress(L);
        AddInstructions(kCoroutineOpCost);
        if (IsExpired()) { TriggerTimeout(L, other); return false; }
        return true;
    }

    static void CountHook(lua_State* L, lua_Debug*) {
        ScriptRunnerImpl* self = FromState(L);
        if (!self) return;
        int cur = lua_gethookcount(L);
        if (cur <= 0) cur = kInstructionHookStep;
        self->AddInstructions(static_cast<uint32_t>(cur));
        bool expired = self->m_timedOut || self->m_instructionCount > kMaxInstructionsPerCall;
        if (!expired && self->m_hasCallDeadline &&
            (++self->m_wallClockCheckTicks >= kWallClockCheckInterval || cur < kInstructionHookStep)) {
            self->m_wallClockCheckTicks = 0;
            expired = (std::chrono::steady_clock::now() >= self->m_callDeadline);
        }
        if (expired) { self->TriggerTimeout(L, nullptr); return; }
        if (const int nextStep = self->DesiredStep(); cur != nextStep) SetHook(L, nextStep);
    }

    static int AuxSandboxedResume(lua_State* L, lua_State* co, int narg) {
        ScriptRunnerImpl* self = FromState(L);
        auto fail = [&](const char* msg) { lua_pushstring(L, msg); return -1; };
        if (self && !self->ChargeCoroutineOp(L, co)) return -1;
        if (!lua_checkstack(co, narg)) return fail("too many arguments to resume");
        if (lua_status(co) == LUA_OK && lua_gettop(co) == 0) return fail("cannot resume dead coroutine");
        if (self && co != L) self->SyncHook(co, true);
        lua_xmove(L, co, narg);
        const int status = lua_resume(co, L, narg);
        if (self) {
            if (co != L) self->FlushProgress(co);
            if (self->IsExpired()) { self->TriggerTimeout(L, co); return -1; }
            self->SyncHook(L, false);
        }
        if (status == LUA_OK || status == LUA_YIELD) {
            const int nres = lua_gettop(co);
            if (!lua_checkstack(L, nres + 1)) { lua_pop(co, nres); return fail("too many results to resume"); }
            lua_xmove(co, L, nres);
            return nres;
        }
        lua_xmove(co, L, 1);
        return -1;
    }

    static int SandboxedCoroutineResume(lua_State* L) {
        lua_State* co = lua_tothread(L, 1);
        luaL_argcheck(L, co, 1, "thread expected");
        const int r = AuxSandboxedResume(L, co, lua_gettop(L) - 1);
        lua_pushboolean(L, r >= 0);
        lua_insert(L, r < 0 ? -2 : -(r + 1));
        return r < 0 ? 2 : r + 1;
    }

    static int SandboxedCoroutineWrapAux(lua_State* L) {
        lua_State* co = lua_tothread(L, lua_upvalueindex(1));
        luaL_argcheck(L, co, 1, "thread expected");
        const int r = AuxSandboxedResume(L, co, lua_gettop(L));
        if (r < 0) {
            if (lua_type(L, -1) == LUA_TSTRING) { luaL_where(L, 1); lua_insert(L, -2); lua_concat(L, 2); }
            return lua_error(L);
        }
        return r;
    }

    static int SandboxedCoroutineCreate(lua_State* L) {
        ScriptRunnerImpl* self = FromState(L);
        if (self && !self->ChargeCoroutineOp(L, nullptr)) return 0;
        luaL_checktype(L, 1, LUA_TFUNCTION);
        lua_State* nl = lua_newthread(L);
        if (self) { self->SyncHook(nl, true); self->SyncHook(L, false); }
        lua_pushvalue(L, 1);
        lua_xmove(L, nl, 1);
        return 1;
    }

    static int SandboxedCoroutineWrap(lua_State* L) {
        SandboxedCoroutineCreate(L);
        lua_pushcclosure(L, &ScriptRunnerImpl::SandboxedCoroutineWrapAux, 1);
        return 1;
    }

    static int SandboxedLuaSearcher(lua_State* L) {
        ScriptRunnerImpl* self = FromState(L);
        size_t modLen = 0;
        const char* modName = luaL_checklstring(L, 1, &modLen);
        if (!self || self->m_rootDir.empty() || !modName || modLen == 0) {
            lua_pushliteral(L, "\n\tno sandbox root configured");
            return 1;
        }
        if (modLen > 512) { lua_pushliteral(L, "\n\tmodule name too long"); return 1; }

        int result = 0; // 1=loaded, 2=load_err, 0=errBuf
        char candBuf[530]{}, errBuf[640]{};
        size_t candLen = 0;
        auto copyBuf = [](char* dst, size_t cap, const std::string& s, size_t* outLen = nullptr) {
            const size_t n = (std::min)(s.size(), cap - 1);
            std::memcpy(dst, s.data(), n);
            dst[n] = '\0';
            if (outLen) *outLen = n;
        };
        try {
            std::string rel(modName, modLen);
            bool badSep = false, badRoot = false;
            if (!CheckRelPath(rel, true, badSep)) {
                std::snprintf(errBuf, sizeof(errBuf),
                    badSep ? "\n\tdisallowed path separator in module '%s'" : "\n\tdisallowed module name '%s'", modName);
            } else {
                std::replace(rel.begin(), rel.end(), '.', '/');
                copyBuf(candBuf, sizeof(candBuf), rel, &candLen);
                std::snprintf(errBuf, sizeof(errBuf), "\n\tno sandboxed file '%s.lua'", candBuf);
                for (const std::string& cand : { rel + ".lua", rel + "/init.lua" }) {
                    fs::path full;
                    std::string code;
                    if (!ResolveSandboxPath(self->m_rootDir, cand, full, badRoot)) {
                        if (badRoot) { std::snprintf(errBuf, sizeof(errBuf), "\n\tinvalid sandbox root"); break; }
                        continue;
                    }
                    if (!ReadTextFile(full, code, true)) continue;
                    copyBuf(candBuf, sizeof(candBuf), cand, &candLen);
                    const std::string chunk = "@" + cand;
                    result = (luaL_loadbufferx(L, code.data(), code.size(), chunk.c_str(), "t") == LUA_OK) ? 1 : 2;
                    break;
                }
            }
        } catch (...) { std::snprintf(errBuf, sizeof(errBuf), "\n\tsandbox searcher internal error"); }

        if (result == 1) { lua_pushlstring(L, candBuf, candLen); return 2; }
        if (result == 2) {
            const char* err = lua_tostring(L, -1);
            lua_pushfstring(L, "error loading module '%s' from file '%s':\n\t%s",
                modName, candBuf, err ? err : "unknown error");
            lua_remove(L, -2);
            return lua_error(L);
        }
        lua_pushstring(L, errBuf);
        return 1;
    }

    void InitSandboxedLibraries() {
        luaopen_package(m_L);
        lua_getfield(m_L, -1, "searchers");
        if (lua_istable(m_L, -1)) {
            lua_pushcfunction(m_L, &ScriptRunnerImpl::SandboxedLuaSearcher);
            lua_rawseti(m_L, -2, 2);
            for (int i : { 3, 4 }) { lua_pushnil(m_L); lua_rawseti(m_L, -2, i); }
        }
        lua_pop(m_L, 1);
        m_packageRef = luaL_ref(m_L, LUA_REGISTRYINDEX);

        static const luaL_Reg kLibs[] = {
            { "_G", luaopen_base }, { LUA_COLIBNAME, luaopen_coroutine }, { LUA_TABLIBNAME, luaopen_table },
            { LUA_OSLIBNAME, luaopen_os }, { LUA_STRLIBNAME, luaopen_string }, { LUA_MATHLIBNAME, luaopen_math },
            { LUA_UTF8LIBNAME, luaopen_utf8 }, { LUA_BITLIBNAME, luaopen_bit32 },
            { "json", luaopen_cjson }, { "cjson", luaopen_cjson }, { "pb", luaopen_pb }, { nullptr, nullptr }
        };
        for (const luaL_Reg* lib = kLibs; lib->func; ++lib) { luaL_requiref(m_L, lib->name, lib->func, 1); lua_pop(m_L, 1); }
        luaL_requiref(m_L, "cjson.safe", luaopen_cjson_safe, 0);
        lua_pop(m_L, 1);

        lua_getglobal(m_L, LUA_COLIBNAME);
        if (lua_istable(m_L, -1)) {
            static const luaL_Reg kCoFuncs[] = {
                { "create", &ScriptRunnerImpl::SandboxedCoroutineCreate },
                { "wrap", &ScriptRunnerImpl::SandboxedCoroutineWrap },
                { "resume", &ScriptRunnerImpl::SandboxedCoroutineResume },
                { nullptr, nullptr }
            };
            luaL_setfuncs(m_L, kCoFuncs, 0);
        }
        lua_pop(m_L, 1);

        auto stripFields = [&](const char* tbl, std::initializer_list<const char*> fields) {
            lua_getglobal(m_L, tbl);
            if (lua_istable(m_L, -1)) for (const char* f : fields) { lua_pushnil(m_L); lua_setfield(m_L, -2, f); }
            lua_pop(m_L, 1);
        };
        stripFields("pb", { "loadfile", "state" });
        stripFields("os", { "execute", "exit", "getenv", "remove", "rename", "setlocale", "tmpname" });
        for (const char* g : { "dofile", "loadfile" }) { lua_pushnil(m_L); lua_setglobal(m_L, g); }

        auto wrapGlobal = [&](const char* src, const char* dst, lua_CFunction fn, bool nilIfMissing) {
            lua_getglobal(m_L, src);
            if (lua_isfunction(m_L, -1)) { lua_pushcclosure(m_L, fn, 1); lua_setglobal(m_L, dst); }
            else { lua_pop(m_L, 1); if (nilIfMissing) { lua_pushnil(m_L); lua_setglobal(m_L, dst); } }
        };
        wrapGlobal("load", "loadstring", &ScriptRunnerImpl::SandboxedLoadstring, true);
        wrapGlobal("load", "load", &ScriptRunnerImpl::SandboxedLoad, false);
        wrapGlobal("setmetatable", "setmetatable", &ScriptRunnerImpl::SandboxedSetMetatable, false);
    }

    static int SandboxedSetMetatable(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        const int t2 = lua_type(L, 2);
        luaL_argcheck(L, t2 == LUA_TNIL || t2 == LUA_TTABLE, 2, "nil or table expected");
        if (t2 == LUA_TTABLE) {
            lua_pushliteral(L, "__gc");
            const int gcType = lua_rawget(L, 2);
            lua_pop(L, 1);
            if (gcType != LUA_TNIL) return luaL_argerror(L, 2, "cannot set __gc metamethod in sandbox");
        }
        lua_settop(L, 2);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, 2, 1);
        return 1;
    }

    static int RejectBinaryChunk(lua_State* L) {
        lua_pushnil(L);
        lua_pushliteral(L, "attempt to load a binary chunk (mode 't' required in sandbox)");
        return 2;
    }

    static int InvokeTextOnlyLoad(lua_State* L, bool hasEnv, bool requireStr) {
        size_t len = 0;
        const char* src = requireStr ? luaL_checklstring(L, 1, &len)
                                     : (lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &len) : nullptr);
        if (src && len > 0 && static_cast<unsigned char>(src[0]) == 0x1Bu) return RejectBinaryChunk(L);
        if (hasEnv) { lua_settop(L, 4); lua_pushliteral(L, "t"); lua_replace(L, 3); }
        else        { lua_settop(L, 2); lua_pushliteral(L, "t"); }
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
        return lua_gettop(L);
    }

    static int SandboxedLoad(lua_State* L) {
        if (!lua_isnoneornil(L, 3)) {
            const char* mode = luaL_checkstring(L, 3);
            bool hasT = false, valid = (mode[0] != '\0');
            for (const char* p = mode; *p && valid; ++p) {
                if (*p == 't') hasT = true;
                else if (*p != 'b') valid = false;
            }
            if (!valid || !hasT) return RejectBinaryChunk(L);
        }
        return InvokeTextOnlyLoad(L, !lua_isnone(L, 4), false);
    }

    static int SandboxedLoadstring(lua_State* L) { return InvokeTextOnlyLoad(L, false, true); }
    static int SandboxedProtocFileRead(lua_State* L) { lua_pushvalue(L, lua_upvalueindex(1)); return 1; }
    static int SandboxedProtocFileClose(lua_State* L) { lua_pushboolean(L, 1); return 1; }

    static int SandboxedProtocOpen(lua_State* L) {
        ScriptRunnerImpl* self = FromState(L);
        size_t pathLen = 0;
        const char* rawPath = luaL_checklstring(L, 1, &pathLen);
        auto fail = [&](const char* msg) { lua_pushnil(L); lua_pushstring(L, msg); return 2; };
        if (!self || self->m_rootDir.empty()) return fail("sandbox root not configured");
        if (!rawPath || pathLen == 0 || pathLen > 512) return fail("disallowed proto path");

        std::string content;
        const char* errText = nullptr;
        try {
            std::string rel(rawPath, pathLen);
            while (rel.size() >= 2 && rel[0] == '.' && rel[1] == '/') rel.erase(0, 2);
            bool badSep = false, badRoot = false;
            fs::path full;
            constexpr size_t kMaxProto = 4u * 1024u * 1024u;
            if (!CheckRelPath(rel, false, badSep)) errText = "disallowed proto path";
            else if (!ResolveSandboxPath(self->m_rootDir, rel, full, badRoot))
                errText = badRoot ? "invalid sandbox root" : "proto file not found in sandbox";
            else if (!ReadTextFile(full, content, false, kMaxProto)) {
                std::error_code ec;
                const auto fsize = fs::file_size(full, ec);
                errText = (!ec && fsize > kMaxProto) ? "proto file too large" : "cannot open proto file";
            }
        } catch (...) { errText = "proto sandbox internal error"; }
        if (errText) return fail(errText);

        lua_newtable(L);
        lua_pushlstring(L, content.data(), content.size());
        lua_pushcclosure(L, &ScriptRunnerImpl::SandboxedProtocFileRead, 1);
        lua_setfield(L, -2, "read");
        SetFieldFn(L, -1, "close", &ScriptRunnerImpl::SandboxedProtocFileClose);
        return 1;
    }

    static int EmbeddedModuleLoader(lua_State* L) {
        const char* modName = lua_tolstring(L, 1, nullptr);
        if (!modName) return 0;
        const char* lookup = (std::strcmp(modName, "protoc") == 0) ? "_protoc" : modName;
        for (const EmbeddedLuaScript* s = kEmbeddedLuaScripts; s->name; ++s) {
            if (std::strcmp(lookup, s->name) != 0) continue;
            if (luaL_loadbufferx(L, s->content, s->length, s->chunkName, "t") != LUA_OK) return lua_error(L);
            if (std::strcmp(s->name, "_protoc") == 0) {
                lua_newtable(L);
                lua_newtable(L);
                SetFieldFn(L, -1, "open", &ScriptRunnerImpl::SandboxedProtocOpen);
                lua_setfield(L, -2, "io");
                lua_newtable(L);
                for (const char* mm : { "__index", "__newindex" }) {
                    lua_pushglobaltable(L);
                    lua_setfield(L, -2, mm);
                }
                lua_setmetatable(L, -2);
                lua_setupvalue(L, -2, 1);
            }
            lua_call(L, 0, 1);
            return 1;
        }
        return 0;
    }

    void InitEmbeddedScripts() {
        luaL_getsubtable(m_L, LUA_REGISTRYINDEX, "_PRELOAD");
        for (const EmbeddedLuaScript* s = kEmbeddedLuaScripts; s->name; ++s) {
            SetFieldFn(m_L, -1, s->name, &ScriptRunnerImpl::EmbeddedModuleLoader);
        }
        SetFieldFn(m_L, -1, "protoc", &ScriptRunnerImpl::EmbeddedModuleLoader);
        lua_pop(m_L, 1);

        lua_getglobal(m_L, "require");
        lua_pushliteral(m_L, "_std");
        RunProtectedCall(1, false);

        luaL_getsubtable(m_L, LUA_REGISTRYINDEX, "_LOADED");
        lua_getfield(m_L, -1, "_protoc");
        if (!lua_isnil(m_L, -1)) lua_setfield(m_L, -2, "protoc");
        else lua_pop(m_L, 1);
        lua_pop(m_L, 1);

        luaL_requiref(m_L, "md5", luaopen_md5, 1);
        lua_getfield(m_L, -1, "tohex");
        lua_setglobal(m_L, "md5");
        lua_pop(m_L, 1);
    }

    static int l_Log(lua_State* L) {
        NativeInterface* nat = FromState(L)->m_native;
        const int level = static_cast<int>(luaL_checkinteger(L, 1));
        const char* msg = luaL_checkstring(L, 2);
        const int depth = static_cast<int>(luaL_optinteger(L, 3, 1));
        if (!nat) return 0;
        lua_Debug ar{};
        if (depth >= 0 && lua_getstack(L, depth, &ar) && lua_getinfo(L, "Slnt", &ar)) {
            const char* src = ar.short_src;
            for (const char* p = src; *p; ++p) if (*p == '/' || *p == '\\') src = p + 1;
            try {
                nat->Log(level, ("[" + std::string(src) + ":" + std::to_string(ar.currentline) + "] " + (msg ? msg : "")).c_str());
                return 0;
            } catch (...) {}
        }
        nat->Log(level, msg ? msg : "");
        return 0;
    }

    template <bool Register>
    static int l_EventOp(lua_State* L) {
        ScriptRunnerImpl* self = FromState(L);
        const char* eventName = luaL_checkstring(L, 1);
        int newRef = LUA_NOREF, oldRef = LUA_NOREF;
        if constexpr (Register) {
            luaL_checktype(L, 2, LUA_TFUNCTION);
            lua_pushvalue(L, 2);
            newRef = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        try {
            std::lock_guard<std::mutex> lock(self->m_queueMutex);
            if constexpr (Register) {
                auto [it, inserted] = self->m_eventHandlers.emplace(eventName, newRef);
                if (!inserted) { oldRef = it->second; it->second = newRef; }
            } else if (auto it = self->m_eventHandlers.find(eventName); it != self->m_eventHandlers.end()) {
                oldRef = it->second;
                self->m_eventHandlers.erase(it);
            }
        } catch (...) {
            if constexpr (Register) { luaL_unref(L, LUA_REGISTRYINDEX, newRef); return luaL_error(L, "out of memory"); }
        }
        if (oldRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, oldRef);
        return 0;
    }

    static int l_RegisterTick(lua_State* L) {
        ScriptRunnerImpl* self = FromState(L);
        luaL_checktype(L, 1, LUA_TFUNCTION);
        lua_pushvalue(L, 1);
        const int newRef = luaL_ref(L, LUA_REGISTRYINDEX);
        if (self->m_tickRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, self->m_tickRef);
        self->m_tickRef = newRef;
        return 0;
    }

    template <typename T>
    static T CheckLuaArg(lua_State* L, int idx, int& outLen) {
        if constexpr (std::is_same_v<T, int*>) return &outLen;
        else if constexpr (std::is_same_v<T, int>) return static_cast<int>(luaL_checkinteger(L, idx));
        else return luaL_checkstring(L, idx);
    }

    template <typename Sig, Sig Method>
    struct MsInvokerImpl;

    template <typename Ret, typename... Args, Ret (NativeInterface::*Method)(Args...)>
    struct MsInvokerImpl<Ret (NativeInterface::*)(Args...), Method> {
        static int Call(lua_State* L) { return CallImpl(L, std::index_sequence_for<Args...>{}); }
        template <size_t... I>
        static int CallImpl(lua_State* L, std::index_sequence<I...>) {
            NativeInterface* nat = FromState(L)->m_native;
            int outLen = 0;
            auto args = std::tuple<Args...>{ CheckLuaArg<Args>(L, static_cast<int>(I) + 1, outLen)... };
            Ret val = nat ? std::apply([nat](Args... a) { return (nat->*Method)(a...); }, args) : Ret{};
            if constexpr ((std::is_same_v<Args, int*> || ...)) {
                if (outLen < 0 || !val) return 0;
                lua_pushlstring(L, val, static_cast<size_t>(outLen));
            } else if constexpr (std::is_same_v<Ret, const char*>) {
                lua_pushstring(L, val);
            } else {
                lua_pushinteger(L, static_cast<lua_Integer>(val));
            }
            return 1;
        }
    };

    template <auto Method>
    using MsInvoker = MsInvokerImpl<decltype(Method), Method>;

    static int l_MsSaveScriptArchive(lua_State* L) {
        ScriptRunnerImpl* self = FromState(L);
        const int a1 = static_cast<int>(luaL_checkinteger(L, 1));
        size_t rawLen = 0;
        const char* data = luaL_checklstring(L, 2, &rawLen);
        if (rawLen > static_cast<size_t>(INT_MAX)) return luaL_error(L, "archive data too large");
        lua_pushinteger(L, self->m_native ? self->m_native->MsSaveScriptArchive(a1, data, static_cast<int>(rawLen)) : 0);
        return 1;
    }

    void RegisterNativeFunctions() {
        #define MS_BIND(Name) { #Name, &MsInvoker<&NativeInterface::Name>::Call }
        static const luaL_Reg kNativeFuncs[] = {
            { "Log", l_Log }, { "RegisterEvent", l_EventOp<true> },
            { "UnregisterEvent", l_EventOp<false> }, { "RegisterTick", l_RegisterTick },
            { "MsSaveScriptArchive", l_MsSaveScriptArchive },
            MS_BIND(MsGetPlayerName), MS_BIND(MsGetPlayerMapLevel), MS_BIND(MsGetPlayerMapExp),
            MS_BIND(MsGetPlayerItem), MS_BIND(MsGetPlayedTime), MS_BIND(MsGetPlayedCount),
            MS_BIND(MsGetTestPlayTime), MS_BIND(MsGetRoomStartTs), MS_BIND(MsGetRoomLoadedTs),
            MS_BIND(MsGetRoomGameTime), MS_BIND(MsGetRoomPlayerCount), MS_BIND(MsGetRoomModeId),
            MS_BIND(MsGetScriptArchive), MS_BIND(MsGetCommonArchive), MS_BIND(MsGetReadArchive),
            MS_BIND(MsSendMlEvent), MS_BIND(MsSetCommonArchive), MS_BIND(MsSetReadArchive),
            MS_BIND(MsConsumeItem), MS_BIND(MsGetCfgArchive), MS_BIND(MsEnd),
            MS_BIND(MsGetPlayerGuid), MS_BIND(MsGetPlayerPlatLevel), MS_BIND(MsGetPlayerVipLevel),
            MS_BIND(MsGetPlayerMapVipLevel), MS_BIND(MsGetPlatVipType), MS_BIND(MsGetPlayerIsAuthor),
            MS_BIND(MsGetPlayerIsCollected), MS_BIND(MsGetPlayerIsBackflow), MS_BIND(MsGetMapVersion),
            MS_BIND(MsGetEnvType), MS_BIND(MsGetPrebookCount), MS_BIND(MsGetPlayerDayRounds),
            MS_BIND(MsGetPlayerSinceLastGame), MS_BIND(MsGetPlayerLotteryCount), MS_BIND(MsGetPlayerAchievePoint),
            MS_BIND(MsGetPlayerAchieveDone), MS_BIND(MsGetPlayerTaskTotalProgress), MS_BIND(MsGetPlayerTaskCurProgress),
            MS_BIND(MsGetPlayerTaskDone), MS_BIND(MsGetPlayerSignInTotal), MS_BIND(MsGetPlayerSignInContMax),
            MS_BIND(MsGetPlayerSignInContCur), MS_BIND(MsGetPlayerHasTopic), MS_BIND(MsGetPlayerIsManager),
            MS_BIND(MsGetPlayerTopicCount), MS_BIND(MsGetPlayerCommentCount), MS_BIND(MsGetPlayerHappyCount),
            MS_BIND(MsGetPlayerBestCount), MS_BIND(MsGetPlayerAppraiseCount), MS_BIND(MsGetPlayerIsPinned),
            MS_BIND(MsGetPlayerPetAdvTime), MS_BIND(MsGetPlayerGuildLevel), MS_BIND(MsGetPlayerRanking),
            MS_BIND(MsGetRankPlayerName), MS_BIND(MsGetPlayerRankValue), MS_BIND(MsGetRankValue),
            { nullptr, nullptr }
        };
        #undef MS_BIND
        lua_pushglobaltable(m_L);
        luaL_setfuncs(m_L, kNativeFuncs, 0);
        lua_pop(m_L, 1);
    }
};

} // namespace CloudScript

__declspec(dllexport) CloudScript::ScriptRunner* __cdecl CreateScriptRunner(CloudScript::NativeInterface* nativeInterface) {
    if (!nativeInterface) return nullptr;
    auto* runner = new (std::nothrow) CloudScript::ScriptRunnerImpl(nativeInterface);
    if (runner && !runner->m_L) { delete runner; return nullptr; }
    return runner;
}

__declspec(dllexport) void __cdecl DestroyScriptRunner(CloudScript::ScriptRunner* runner) { delete runner; }

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hModule);
    return TRUE;
}

#pragma once
// ============================================================================
// OpenDzPlatformStore.h — Clean-Room Local Platform Save / VIP / Mall / Stat Store
// Implements DzAPI.j RequestExtra{Integer,Boolean,String,Real}Data (exact dataType
// 1..115 & 1009 mapping per public DzAPI.j), DzAPI_Map_HasMallItem, DzAPI_Map_GetMapLevel,
// and all legacy/direct DzAPI_Map_* & KKApi* native aliases.
// Backed by KkapiIniCache.h (INV-13 verified) -> dz_w3_plugin.ini!
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "KkapiIniCache.h"

namespace opendz_platform {

class PlatformStore {
public:
    PlatformStore() = default;

    ~PlatformStore() {
        Shutdown(!m_processExiting.load(std::memory_order_acquire));
    }

    PlatformStore(const PlatformStore&) = delete;
    PlatformStore& operator=(const PlatformStore&) = delete;

    void MarkProcessExiting() noexcept {
        m_processExiting.store(true, std::memory_order_release);
    }

    void SetAsyncFlush(bool enabled, DWORD coalesceMs = 350u) noexcept {
        AcquireSRWLockExclusive(&m_lock);
        m_asyncFlush = enabled;
        m_coalesceMs = (coalesceMs < 20u) ? 20u : coalesceMs;
        ReleaseSRWLockExclusive(&m_lock);
        if (!enabled) {
            FlushNow();
        }
    }

    void SetIniPath(const std::string& path) {
        FlushNow();
        AcquireSRWLockExclusive(&m_lock);
        m_iniPath = path;
        m_sections.clear();
        m_sectionOrder.clear();
        m_loaded = false;
        m_dirty = false;
        m_fileMeta = {};
        m_lastStatTick = 0ull;
        m_gameStartEpoch.store(static_cast<int32_t>(std::time(nullptr)), std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&m_lock);
    }

    std::string GetIniPath() {
        AcquireSRWLockShared(&m_lock);
        std::string p = m_iniPath;
        ReleaseSRWLockShared(&m_lock);
        return p;
    }

    void ResetSession() {
        FlushNow();
        AcquireSRWLockExclusive(&m_lock);
        m_batchActive.clear();
        m_batchBuffer.clear();
        m_playerStats.clear();
        m_globalStats.clear();
        m_missionComplete.clear();
        m_gameStartEpoch.store(static_cast<int32_t>(std::time(nullptr)), std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&m_lock);
    }

    void Shutdown(bool joinWorker) noexcept {
        if (joinWorker) {
            try {
                HANDLE threadToJoin = nullptr;
                {
                    std::lock_guard<std::mutex> wlock(m_workerMutex);
                    m_stopWorker.store(true, std::memory_order_release);
                    m_wakeEventFast.store(nullptr, std::memory_order_release);
                    if (m_wakeEvent) ::SetEvent(m_wakeEvent);
                    threadToJoin = m_workerThread;
                    m_workerThread = nullptr;
                }
                bool workerExited = true;
                if (threadToJoin) {
                    const DWORD waitRes = ::WaitForSingleObject(threadToJoin, 3000u);
                    workerExited = (waitRes == WAIT_OBJECT_0);
                    ::CloseHandle(threadToJoin);
                }
                FlushNow();
                if (workerExited) {
                    // Wait for any in-flight ScheduleAsyncFlush() fast-path signaler to finish SetEvent().
                    AcquireSRWLockExclusive(&m_wakeLock);
                    ReleaseSRWLockExclusive(&m_wakeLock);
                    HANDLE wakeToClose = nullptr;
                    {
                        std::lock_guard<std::mutex> wlock(m_workerMutex);
                        wakeToClose = m_wakeEvent;
                        m_wakeEvent = nullptr;
                    }
                    if (wakeToClose) ::CloseHandle(wakeToClose);
                }
            } catch (...) {}
        } else {
            m_stopWorker.store(true, std::memory_order_release);
            m_wakeEventFast.store(nullptr, std::memory_order_release);
            // Do NOT acquire locks or wait on threads during DllMain / process teardown;
            // pending writes are flushed on 350ms background ticks, OnGameReset, and WM_CLOSE.
        }
    }

    // Flush any coalesced in-memory INI mutations to disk atomically (1 file write instead of N).
    bool FlushNow() noexcept {
        try {
            struct SrwSharedGuard {
                SRWLOCK* lock;
                explicit SrwSharedGuard(SRWLOCK* l) noexcept : lock(l) { AcquireSRWLockShared(lock); }
                ~SrwSharedGuard() noexcept { ReleaseSRWLockShared(lock); }
            };
            struct SrwExclusiveGuard {
                SRWLOCK* lock;
                explicit SrwExclusiveGuard(SRWLOCK* l) noexcept : lock(l) { AcquireSRWLockExclusive(lock); }
                ~SrwExclusiveGuard() noexcept { ReleaseSRWLockExclusive(lock); }
            };

            std::lock_guard<std::mutex> diskGuard(m_diskWriteMutex);
            std::string snapPath;
            std::string iniText;
            uint64_t snapGen = 0ull;
            {
                SrwSharedGuard readGuard(&m_lock);
                if (!m_dirty || m_iniPath.empty() || m_dirtyGen <= m_flushedGen) {
                    return true;
                }
                snapPath = m_iniPath;
                snapGen = m_dirtyGen;
                iniText = SerializeIniLocked();
            }

            const bool ok = WriteFileAtomicA(snapPath, iniText);
            if (!ok) return false;

            FileMeta meta{};
            const bool hasMeta = QueryMetaA(snapPath.c_str(), meta);
            const uint64_t now = ::GetTickCount64();

            {
                SrwExclusiveGuard writeGuard(&m_lock);
                if (m_iniPath == snapPath && snapGen > m_flushedGen) {
                    m_flushedGen = snapGen;
                    if (hasMeta) {
                        m_fileMeta = meta;
                        m_lastStatTick = now;
                    }
                    if (m_dirtyGen == snapGen) {
                        m_dirty = false;
                    }
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    uint64_t GetDiskFlushCountForTesting() const noexcept {
        return m_diskFlushCount.load(std::memory_order_relaxed);
    }

    // Core INI helpers backed by single-pass in-memory mirror + coalesced atomic disk write
    std::string ReadIniStr(const char* section, const char* key, const char* defVal = "") {
        if (!section || !key) return defVal ? defVal : "";
        const uint64_t now = ::GetTickCount64();
        std::string lsec;
        std::string lkey;
        ToLowerAsciiInto(section, lsec);
        ToLowerAsciiInto(key, lkey);

        // Fast shared-lock RAM path (0 disk I/O, 0 Win32 INI calls)
        AcquireSRWLockShared(&m_lock);
        if (m_iniPath.empty()) {
            ReleaseSRWLockShared(&m_lock);
            return defVal ? defVal : "";
        }
        if (m_loaded && (m_dirty || (now - m_lastStatTick) < kStatRefreshMs)) {
            std::string out;
            const bool found = LookupInMemoryLocked(lsec, lkey, out);
            ReleaseSRWLockShared(&m_lock);
            return found ? out : (defVal ? std::string(defVal) : std::string{});
        }
        ReleaseSRWLockShared(&m_lock);

        EnsureLoadedFromDisk(now);

        AcquireSRWLockShared(&m_lock);
        std::string out;
        const bool found = LookupInMemoryLocked(lsec, lkey, out);
        ReleaseSRWLockShared(&m_lock);
        return found ? out : (defVal ? std::string(defVal) : std::string{});
    }

    int32_t ReadIniInt(const char* section, const char* key, int32_t defVal = 0) {
        if (!section || !key) return defVal;
        const uint64_t now = ::GetTickCount64();
        std::string lsec;
        std::string lkey;
        ToLowerAsciiInto(section, lsec);
        ToLowerAsciiInto(key, lkey);

        AcquireSRWLockShared(&m_lock);
        if (m_iniPath.empty()) {
            ReleaseSRWLockShared(&m_lock);
            return defVal;
        }
        if (m_loaded && (m_dirty || (now - m_lastStatTick) < kStatRefreshMs)) {
            const std::string* valPtr = LookupPtrInMemoryLocked(lsec, lkey);
            const int32_t res = valPtr ? static_cast<int32_t>(kkapi_ini_cache::ParseWin32ProfileIntA(valPtr->c_str(), defVal)) : defVal;
            ReleaseSRWLockShared(&m_lock);
            return res;
        }
        ReleaseSRWLockShared(&m_lock);

        EnsureLoadedFromDisk(now);

        AcquireSRWLockShared(&m_lock);
        const std::string* valPtr = LookupPtrInMemoryLocked(lsec, lkey);
        const int32_t res = valPtr ? static_cast<int32_t>(kkapi_ini_cache::ParseWin32ProfileIntA(valPtr->c_str(), defVal)) : defVal;
        ReleaseSRWLockShared(&m_lock);
        return res;
    }

    bool WriteIniStr(const char* section, const char* key, const char* value) {
        if (!section || !key) return false;
        const char* safeVal = value ? value : "";
        const uint64_t now = ::GetTickCount64();
        EnsureLoadedFromDisk(now);

        std::string lsec;
        std::string lkey;
        ToLowerAsciiInto(section, lsec);
        ToLowerAsciiInto(key, lkey);

        bool changed = false;
        bool asyncMode = false;
        {
            AcquireSRWLockExclusive(&m_lock);
            if (m_iniPath.empty()) {
                ReleaseSRWLockExclusive(&m_lock);
                return false;
            }
            changed = UpsertInMemoryLocked(lsec, section, lkey, key, safeVal);
            if (changed) {
                ++m_dirtyGen;
                m_dirty = true;
            }
            asyncMode = m_asyncFlush;
            ReleaseSRWLockExclusive(&m_lock);
        }

        if (!changed) return true;
        if (asyncMode) {
            ScheduleAsyncFlush();
            return true;
        }
        return FlushNow();
    }

    static const char* PlayerSectionCStr(int32_t playerIndex) noexcept {
        static constexpr const char* kPlayerSections[24] = {
            "Player_0",  "Player_1",  "Player_2",  "Player_3",
            "Player_4",  "Player_5",  "Player_6",  "Player_7",
            "Player_8",  "Player_9",  "Player_10", "Player_11",
            "Player_12", "Player_13", "Player_14", "Player_15",
            "Player_16", "Player_17", "Player_18", "Player_19",
            "Player_20", "Player_21", "Player_22", "Player_23"
        };
        if (playerIndex < 0 || playerIndex > 23) playerIndex = 0;
        return kPlayerSections[playerIndex];
    }

    static std::string PlayerSection(int32_t playerIndex) {
        return std::string(PlayerSectionCStr(playerIndex));
    }

    static std::string MallKey(int32_t playerIndex, const char* key) {
        char buf[256]{};
        const int n = std::snprintf(buf, sizeof(buf), "Mall_%d_%s", playerIndex, key ? key : "");
        if (n > 0 && static_cast<size_t>(n) < sizeof(buf)) return std::string(buf, static_cast<size_t>(n));
        return "Mall_" + std::to_string(playerIndex) + "_" + (key ? key : "");
    }

    // ---- Server Save / Load (Single, Public, Global & Batch Transactions) ----
    bool SaveServerValue(int32_t playerIndex, const char* key, const char* value) {
        if (!key || !*key) return false;
        return WriteIniStr(PlayerSectionCStr(playerIndex), key, value ? value : "");
    }

    std::string LoadServerValue(int32_t playerIndex, const char* key) {
        if (!key || !*key) return {};
        std::string val = ReadIniStr(PlayerSectionCStr(playerIndex), key, "");
        if (val.empty()) {
            // Legacy dz_w3_plugin.ini compatibility fallback section [Save]
            val = ReadIniStr("Save", key, "");
        }
        return val;
    }

    bool SavePublicArchive(int32_t playerIndex, const char* key, const char* value) {
        if (!key || !*key) return false;
        const char* psec = PlayerSectionCStr(playerIndex);
        char pkeyBuf[256]{};
        const int n = std::snprintf(pkeyBuf, sizeof(pkeyBuf), "%s_%s", psec, key);
        const std::string pkeyStr = (n > 0 && static_cast<size_t>(n) < sizeof(pkeyBuf))
            ? std::string(pkeyBuf, static_cast<size_t>(n))
            : (std::string(psec) + "_" + key);
        const bool ok1 = WriteIniStr("PublicArchive", pkeyStr.c_str(), value ? value : "");
        const bool ok2 = WriteIniStr("PublicArchive", key, value ? value : "");
        return ok1 || ok2;
    }

    std::string LoadPublicArchive(int32_t playerIndex, const char* key) {
        if (!key || !*key) return {};
        const char* psec = PlayerSectionCStr(playerIndex);
        char pkeyBuf[256]{};
        const int n = std::snprintf(pkeyBuf, sizeof(pkeyBuf), "%s_%s", psec, key);
        std::string val = (n > 0 && static_cast<size_t>(n) < sizeof(pkeyBuf))
            ? ReadIniStr("PublicArchive", pkeyBuf, "")
            : ReadIniStr("PublicArchive", (std::string(psec) + "_" + key).c_str(), "");
        if (val.empty()) val = ReadIniStr("PublicArchive", key, "");
        return val;
    }

    bool FlushServerValue(int32_t playerIndex, const char* key) {
        if (!key || !*key) return false;
        return WriteIniStr(PlayerSectionCStr(playerIndex), key, "");
    }

    bool BatchSaveBegin(int32_t playerIndex) {
        AcquireSRWLockExclusive(&m_lock);
        m_batchActive[playerIndex] = true;
        m_batchBuffer[playerIndex].clear();
        ReleaseSRWLockExclusive(&m_lock);
        return true;
    }

    bool BatchSaveAdd(int32_t playerIndex, const char* key, const char* value) {
        if (!key || !*key) return false;
        AcquireSRWLockExclusive(&m_lock);
        m_batchActive[playerIndex] = true;
        m_batchBuffer[playerIndex][key] = value ? value : "";
        ReleaseSRWLockExclusive(&m_lock);
        return true;
    }

    bool BatchSaveAbandon(int32_t playerIndex) {
        AcquireSRWLockExclusive(&m_lock);
        m_batchBuffer.erase(playerIndex);
        m_batchActive[playerIndex] = false;
        ReleaseSRWLockExclusive(&m_lock);
        return true;
    }

    bool BatchSaveCommit(int32_t playerIndex) {
        std::unordered_map<std::string, std::string> pending;
        {
            AcquireSRWLockExclusive(&m_lock);
            auto it = m_batchBuffer.find(playerIndex);
            if (it != m_batchBuffer.end()) {
                pending = std::move(it->second);
                m_batchBuffer.erase(it);
            }
            m_batchActive[playerIndex] = false;
            ReleaseSRWLockExclusive(&m_lock);
        }
        if (pending.empty()) return true;
        const uint64_t now = ::GetTickCount64();
        EnsureLoadedFromDisk(now);

        const char* sec = PlayerSectionCStr(playerIndex);
        std::string lsec;
        ToLowerAsciiInto(sec, lsec);
        bool anyChanged = false;
        bool asyncMode = false;
        {
            AcquireSRWLockExclusive(&m_lock);
            if (m_iniPath.empty()) {
                ReleaseSRWLockExclusive(&m_lock);
                return false;
            }
            std::string lkey;
            for (const auto& kv : pending) {
                ToLowerAsciiInto(kv.first.c_str(), lkey);
                if (UpsertInMemoryLocked(lsec, sec, lkey, kv.first.c_str(), kv.second.c_str())) {
                    anyChanged = true;
                }
            }
            if (anyChanged) {
                ++m_dirtyGen;
                m_dirty = true;
            }
            asyncMode = m_asyncFlush;
            ReleaseSRWLockExclusive(&m_lock);
        }
        if (!anyChanged) return true;
        if (asyncMode) {
            ScheduleAsyncFlush();
            return true;
        }
        return FlushNow();
    }

    // ---- Platform Queries: Mall / Level / Rank / VIP / Guild / Stats ----
    bool HasMallItem(int32_t playerIndex, const char* key) {
        if (!key || !*key) return false;
        if (ReadIniInt("Config", "UnlockAllMall", 0) != 0) return true;
        const char* psec = PlayerSectionCStr(playerIndex);
        char buf[256]{};
        int n = std::snprintf(buf, sizeof(buf), "Mall:%s", key);
        if (n > 0 && static_cast<size_t>(n) < sizeof(buf)) {
            if (ReadIniInt(psec, buf, -1) > 0) return true;
        } else if (ReadIniInt(psec, (std::string("Mall:") + key).c_str(), -1) > 0) {
            return true;
        }
        if (ReadIniInt("Mall", key, -1) > 0) return true;
        n = std::snprintf(buf, sizeof(buf), "Mall_%d_%s", playerIndex, key);
        if (n > 0 && static_cast<size_t>(n) < sizeof(buf)) {
            return ReadIniInt("Mall", buf, -1) > 0;
        }
        return ReadIniInt("Mall", MallKey(playerIndex, key).c_str(), -1) > 0;
    }

    int32_t GetMallItemCount(int32_t playerIndex, const char* key) {
        if (!key || !*key) return 0;
        const char* psec = PlayerSectionCStr(playerIndex);
        char buf[256]{};
        const int n = std::snprintf(buf, sizeof(buf), "MallCount:%s", key);
        int32_t v = (n > 0 && static_cast<size_t>(n) < sizeof(buf))
            ? ReadIniInt(psec, buf, -1)
            : ReadIniInt(psec, (std::string("MallCount:") + key).c_str(), -1);
        if (v >= 0) return v;
        v = ReadIniInt("MallCount", key, -1);
        if (v >= 0) return v;
        return HasMallItem(playerIndex, key) ? 99 : 0;
    }

    bool ConsumeMallItem(int32_t playerIndex, const char* key, int32_t count) {
        if (!key || !*key || count <= 0) return false;
        const int32_t cur = GetMallItemCount(playerIndex, key);
        if (cur < count) return false;
        const char* psec = PlayerSectionCStr(playerIndex);
        char keyBuf[256]{};
        char valBuf[32]{};
        std::snprintf(valBuf, sizeof(valBuf), "%d", cur - count);
        const int n = std::snprintf(keyBuf, sizeof(keyBuf), "MallCount:%s", key);
        return WriteIniStr(
            psec,
            (n > 0 && static_cast<size_t>(n) < sizeof(keyBuf)) ? keyBuf : (std::string("MallCount:") + key).c_str(),
            valBuf);
    }

    bool ChangeMallItemCount(int32_t playerIndex, const char* key, int32_t delta) {
        if (!key || !*key) return false;
        const int32_t cur = GetMallItemCount(playerIndex, key);
        const int32_t next = (cur + delta < 0) ? 0 : (cur + delta);
        const char* psec = PlayerSectionCStr(playerIndex);
        char keyBuf[256]{};
        char valBuf[32]{};
        std::snprintf(valBuf, sizeof(valBuf), "%d", next);
        const int n = std::snprintf(keyBuf, sizeof(keyBuf), "MallCount:%s", key);
        return WriteIniStr(
            psec,
            (n > 0 && static_cast<size_t>(n) < sizeof(keyBuf)) ? keyBuf : (std::string("MallCount:") + key).c_str(),
            valBuf);
    }

    int32_t GetMapLevel(int32_t playerIndex) {
        int32_t v = ReadIniInt(PlayerSectionCStr(playerIndex), "MapLevel", -1);
        if (v >= 0) return v;
        return ReadIniInt("Config", "MapLevel", 1);
    }

    int32_t GetMapLevelRank(int32_t playerIndex) {
        int32_t v = ReadIniInt(PlayerSectionCStr(playerIndex), "MapLevelRank", -1);
        if (v >= 0) return v;
        return ReadIniInt("Config", "MapLevelRank", 1);
    }

    std::string GetGuildName(int32_t playerIndex) {
        std::string g = ReadIniStr(PlayerSectionCStr(playerIndex), "GuildName", "");
        if (!g.empty()) return g;
        return ReadIniStr("Config", "GuildName", "");
    }

    int32_t GetServerTime() const noexcept {
        return static_cast<int32_t>(std::time(nullptr));
    }

    // ---- Unified RequestExtra*Data Dispatcher (exact DzAPI.j dataType 1..115 & 1009) ----
    int32_t RequestInteger(
        int32_t dataType,
        int32_t playerIndex,
        const char* p1,
        const char* p2,
        bool p3,
        int32_t p4,
        int32_t p5,
        int32_t p6) {
        (void)p3; (void)p6;
        const char* psec = PlayerSectionCStr(playerIndex);
        switch (dataType) {
        case 1: {                                                              // DzAPI_Map_MissionComplete
            if (p1 && *p1) {
                AcquireSRWLockExclusive(&m_lock);
                m_missionComplete[std::string(psec) + ":" + p1] = true;
                ReleaseSRWLockExclusive(&m_lock);
                WriteIniStr("Mission", (std::string(psec) + "_" + p1).c_str(), p2 ? p2 : "1");
            }
            return 1;
        }
        case 6:  return ReadIniInt(psec, "ServerValueErrorCode", 0);           // DzAPI_Map_GetServerValueErrorCode (0 = OK!)
        case 7: {                                                              // DzAPI_Map_Stat_SetStat
            if (p1 && *p1) {
                AcquireSRWLockExclusive(&m_lock);
                m_playerStats[std::string(psec) + ":" + p1] = p2 ? p2 : "";
                ReleaseSRWLockExclusive(&m_lock);
                WriteIniStr("Stat", (std::string(psec) + "_" + p1).c_str(), p2 ? p2 : "");
            }
            return 1;
        }
        case 8: {                                                              // DzAPI_Map_Ladder_SetStat
            if (p1 && *p1) {
                AcquireSRWLockExclusive(&m_lock);
                m_playerStats[std::string(psec) + ":Ladder:" + p1] = p2 ? p2 : "";
                ReleaseSRWLockExclusive(&m_lock);
                WriteIniStr("LadderStat", (std::string(psec) + "_" + p1).c_str(), p2 ? p2 : "");
            }
            return 1;
        }
        case 9: {                                                              // DzAPI_Map_Ladder_SetPlayerStat
            if (p1 && *p1) {
                AcquireSRWLockExclusive(&m_lock);
                m_playerStats[std::string(psec) + ":LadderPlayer:" + p1] = p2 ? p2 : "";
                ReleaseSRWLockExclusive(&m_lock);
                WriteIniStr("LadderPlayerStat", (std::string(psec) + "_" + p1).c_str(), p2 ? p2 : "");
            }
            return 1;
        }
        case 11: return m_gameStartEpoch.load(std::memory_order_relaxed);      // DzAPI_Map_GetGameStartTime
        case 13: return ReadIniInt("Config", "MatchType", 1);                  // DzAPI_Map_GetMatchType
        case 14: return ReadIniInt(psec, "LadderLevel", 1);                    // DzAPI_Map_GetLadderLevel
        case 17: return ReadIniInt(psec, "LadderRank", 1);                     // DzAPI_Map_GetLadderRank
        case 18: return GetMapLevelRank(playerIndex);                          // DzAPI_Map_GetMapLevelRank
        case 20: return ReadIniInt(psec, "GuildRole", 10);                     // DzAPI_Map_GetGuildRole
        case 26: {                                                             // DzAPI_Map_GetServerArchiveEquip
            const std::string key = std::string("Equip_") + (p1 ? p1 : "");
            return ReadIniInt(psec, key.c_str(), 0);
        }
        case 28: {                                                             // DzAPI_Map_OrpgTrigger
            if (p1 && *p1) WriteIniStr("OrpgTrigger", (std::string(psec) + "_" + p1).c_str(), "1");
            return 1;
        }
        case 30: return ReadIniInt(psec, "PlatformVip", 0);                    // DzAPI_Map_GetPlatformVIP
        case 33: return ConsumeMallItem(playerIndex, p1, 1) ? 1 : 0;           // DzAPI_Map_UseConsumablesItem
        case 41: return GetMallItemCount(playerIndex, p1);                     // DzAPI_Map_GetMallItemCount
        case 45: return ReadIniInt(psec, "PlayedGames", 10);                   // DzAPI_Map_PlayedGames
        case 46: return ReadIniInt(psec, "CommentCount", 1);                   // DzAPI_Map_CommentCount
        case 47: return ReadIniInt(psec, "FriendCount", 0);                    // DzAPI_Map_FriendCount
        case 51: return ReadIniInt("Config", "CommentTotalCount", 100);        // DzAPI_Map_CommentTotalCount
        case 52: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "CommentTotalCount1_%d", p4);
            return ReadIniInt(psec, keyBuf, 1);
        }
        case 54: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "ContinuousCount_%d", p4);
            return ReadIniInt(psec, keyBuf, 7);
        }
        case 56: return ReadIniInt(psec, "MapsTotalPlayed", 10);
        case 57: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "MapsLevel_%d", p4);
            int32_t v = ReadIniInt(psec, keyBuf, -1);
            return (v >= 0) ? v : GetMapLevel(playerIndex);
        }
        case 58: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "MapsConsumeGold_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 59: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "MapsConsumeLumber_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 65: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "ForumData_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 68: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "LotteryUsed_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 69: {
            if (p1 && *p1) WriteIniStr("GameResult", (std::string(psec) + "_" + p1).c_str(), p2 ? p2 : "");
            return 1;
        }
        case 70: return ReadIniInt(psec, "SinceLastPlayedSeconds", 0);
        case 78: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "Count_%d", p4);
            return ReadIniInt("CustomRank", keyBuf, 0);
        }
        case 80: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "Value_%d_%d", p4, p5);
            return ReadIniInt("CustomRank", keyBuf, 0);
        }
        case 82: return ReadIniInt(psec, "ServerValueLimitLeft", 64);
        case 85: return (p1 && *p1) ? ReadIniInt("BackendLogic", p1, 0) : 0;
        case 87: {
            if (!p1 || !*p1) return 0;
            const std::string key = std::string("Time_") + p1;
            return ReadIniInt("BackendLogic", key.c_str(), m_gameStartEpoch.load(std::memory_order_relaxed));
        }
        case 94: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "TaskState_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 95: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "TaskCur_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 96: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "TaskTotal_%d", p4);
            return ReadIniInt(psec, keyBuf, 1);
        }
        case 99: return ReadIniInt(psec, "AchievementPoints", 0);
        case 101: {
            const std::string key = std::string("RandomSaveCount_") + (p1 ? p1 : "");
            return ReadIniInt(psec, key.c_str(), 0);
        }
        case 106: return ReadIniInt(psec, "GuildLevel", 1);
        case 107: return ReadIniInt(psec, "MapExplorationNum", 0);
        case 108: return ReadIniInt(psec, "MapExplorationTime", 3600);
        case 109: return ReadIniInt("Config", "MapOrderNum", 1);
        case 110: return GetMallItemCount(playerIndex, p1);
        case 113: return ReadIniInt(psec, "DayRounds", 1);
        case 115: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "ConsumeLevel_%d", p4);
            return ReadIniInt(psec, keyBuf, 0);
        }
        case 1009: {
            if (p1 && *p1) return ReadIniInt("BackendLogic", p1, 0);
            return 0;
        }
        default: {
            if (p1 && *p1) {
                const std::string key = "ExtraInt_" + std::to_string(dataType) + "_" + p1;
                return ReadIniInt(psec, key.c_str(), 0);
            }
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "ExtraInt_%d", dataType);
            return ReadIniInt(psec, keyBuf, 0);
        }
        }
    }

    bool RequestBoolean(
        int32_t dataType,
        int32_t playerIndex,
        const char* p1,
        const char* p2,
        bool p3,
        int32_t p4,
        int32_t p5,
        int32_t p6) {
        (void)p6;
        const char* psec = PlayerSectionCStr(playerIndex);
        switch (dataType) {
        case 4:  return SaveServerValue(playerIndex, p1, p2);
        case 10: return ReadIniInt("Config", "IsRPGLobby", 1) != 0;
        case 12: return ReadIniInt("Config", "IsRPGLadder", 0) != 0;
        case 31: return SavePublicArchive(playerIndex, p1, p2);
        case 34: {
            if (p1 && *p1) {
                char valBuf[32]{}; std::snprintf(valBuf, sizeof(valBuf), "%d", p4);
                WriteIniStr("Statistics", (std::string(psec) + "_" + p1).c_str(), valBuf);
            }
            return true;
        }
        case 37: return (p1 && *p1) ? WriteIniStr("Global", p1, p2 ? p2 : "") : false;
        case 39: return SaveServerValue(playerIndex, p1, p2);
        case 40: return ReadIniInt("Config", "IsRPGQuickMatch", 0) != 0;
        case 42: return ConsumeMallItem(playerIndex, p1, p4 > 0 ? p4 : 1);
        case 43: return true;
        case 48: return ReadIniInt(psec, "IsConnoisseur", 0) != 0;
        case 50: return ReadIniInt(psec, "IsAuthor", 0) != 0;
        case 53: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "PlayerFlag_%d", p4);
            return ReadIniInt(psec, keyBuf, 0) != 0;
        }
        case 55: return ReadIniInt(psec, "IsPlayer", 1) != 0;
        case 60: case 61: case 62: case 63: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "MapsConsumeLv%d_%d", dataType - 59, p4);
            return ReadIniInt(psec, keyBuf, 0) != 0;
        }
        case 64: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "UsingSkin_%d_%d", p4, p5);
            return ReadIniInt(psec, keyBuf, 0) != 0;
        }
        case 66: return false;
        case 72: return false;
        case 73: return true;
        case 74: return ReadIniInt("Config", "IsMapTest", 0) != 0;
        case 77: return ReadIniInt(psec, "PlayerLoadedItems", 1) != 0;
        case 83: return true;
        case 84: return (p1 && *p1) ? !ReadIniStr("BackendLogic", p1, "").empty() : false;
        case 89: return (p1 && *p1) ? WriteIniStr("BackendLogic", p1, "") : false;
        case 90: return ReadIniInt("Config", "IsGameMode", 1) != 0;
        case 91: return true;
        case 92: {
            if (p4 == 4) return ReadIniInt(psec, "IsRedVIP", 0) != 0;
            if (p4 == 3) return ReadIniInt(psec, "IsBlueVIP", 0) != 0;
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "Identity_%d", p4);
            return ReadIniInt(psec, keyBuf, 0) != 0;
        }
        case 98: {
            const std::string key = std::string("Achievement_") + (p1 ? p1 : "");
            return ReadIniInt(psec, key.c_str(), 0) != 0;
        }
        case 100: {
            const int32_t hrs = ReadIniInt(psec, "PlayedHours", 10);
            return hrs >= p4 && (p5 <= 0 || hrs <= p5);
        }
        case 102: return BatchSaveBegin(playerIndex);
        case 103: return BatchSaveAdd(playerIndex, p1, p2);
        case 104: return p3 ? BatchSaveAbandon(playerIndex) : BatchSaveCommit(playerIndex);
        case 1009: return true;
        default: {
            if (p1 && *p1) {
                const std::string key = "ExtraBool_" + std::to_string(dataType) + "_" + p1;
                return ReadIniInt(psec, key.c_str(), 0) != 0;
            }
            return false;
        }
        }
    }

    std::string RequestString(
        int32_t dataType,
        int32_t playerIndex,
        const char* p1,
        const char* p2,
        bool p3,
        int32_t p4,
        int32_t p5,
        int32_t p6,
        const std::string& fallbackPlayerName = {}) {
        (void)p2; (void)p3; (void)p6;
        const char* psec = PlayerSectionCStr(playerIndex);
        switch (dataType) {
        case 2:  return ReadIniStr("Config", "ActivityData", "");
        case 5:  return LoadServerValue(playerIndex, p1);
        case 21: return ReadIniStr("MapConfig", p1 ? p1 : "", "");
        case 27: {
            const std::string key = std::string("Drop_") + (p1 ? p1 : "");
            return ReadIniStr(psec, key.c_str(), "");
        }
        case 32: return LoadPublicArchive(playerIndex, p1);
        case 36: return ReadIniStr("Global", p1 ? p1 : "", "");
        case 38: return LoadServerValue(playerIndex, p1);
        case 79: {
            char keyBuf[64]{}; std::snprintf(keyBuf, sizeof(keyBuf), "Name_%d_%d", p4, p5);
            return ReadIniStr("CustomRank", keyBuf, "");
        }
        case 81: {
            std::string configured = ReadIniStr(psec, "UserName", "");
            if (!configured.empty()) return configured;
            return fallbackPlayerName.empty() ? ("Player" + std::to_string(playerIndex + 1)) : fallbackPlayerName;
        }
        case 86: return (p1 && *p1) ? ReadIniStr("BackendLogic", p1, "") : std::string{};
        case 88: {
            if (!p1 || !*p1) return {};
            const std::string key = std::string("Group_") + p1;
            return ReadIniStr("BackendLogic", key.c_str(), "");
        }
        case 93: {
            std::string guid = ReadIniStr(psec, "PlayerGUID", "");
            if (!guid.empty()) return guid;
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "00000000-0000-0000-0000-%012d", playerIndex + 1);
            return std::string(buf);
        }
        case 111: return ReadIniStr("Config", "MapVersion", "1.0.0");
        case 112: return ReadIniStr("Config", "CompetitionGameMode", "");
        case 1009: {
            if (p1 && *p1) return ReadIniStr("BackendLogic", p1, "");
            return {};
        }
        default: {
            if (p1 && *p1) {
                std::string v = LoadServerValue(playerIndex, p1);
                if (!v.empty()) return v;
                const std::string key = "ExtraStr_" + std::to_string(dataType) + "_" + p1;
                return ReadIniStr(psec, key.c_str(), "");
            }
            return {};
        }
        }
    }

    float RequestReal(
        int32_t dataType,
        int32_t playerIndex,
        const char* p1,
        const char* p2,
        bool p3,
        int32_t p4,
        int32_t p5,
        int32_t p6) {
        (void)p2; (void)p3; (void)p4; (void)p5; (void)p6;
        const char* psec = PlayerSectionCStr(playerIndex);
        if (dataType == 1009 && p1 && *p1) {
            const std::string s = ReadIniStr("BackendLogic", p1, "0");
            return static_cast<float>(std::strtod(s.c_str(), nullptr));
        }
        if (p1 && *p1) {
            std::string s = LoadServerValue(playerIndex, p1);
            if (!s.empty()) return static_cast<float>(std::strtod(s.c_str(), nullptr));
            const std::string key = "ExtraReal_" + std::to_string(dataType) + "_" + p1;
            s = ReadIniStr(psec, key.c_str(), "0");
            return static_cast<float>(std::strtod(s.c_str(), nullptr));
        }
        return 0.0f;
    }

private:
    static constexpr uint64_t kStatRefreshMs = 2000ull;

    struct FileMeta {
        bool exists = false;
        DWORD mtimeLow = 0u;
        DWORD mtimeHigh = 0u;
        DWORD sizeLow = 0u;
        DWORD sizeHigh = 0u;
        bool operator==(const FileMeta& o) const noexcept {
            return exists == o.exists && mtimeLow == o.mtimeLow && mtimeHigh == o.mtimeHigh &&
                   sizeLow == o.sizeLow && sizeHigh == o.sizeHigh;
        }
    };

    struct IniEntry {
        std::string origKey;
        std::string value;
    };

    struct IniSection {
        std::string origName;
        std::unordered_map<std::string, IniEntry> entries;
        std::vector<std::string> keyOrder;
    };

    static void ToLowerAsciiInto(const char* s, std::string& out) {
        out.clear();
        if (!s) return;
        const size_t n = std::strlen(s);
        out.resize(n);
        for (size_t i = 0u; i < n; ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            out[i] = static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c);
        }
    }

    static bool QueryMetaA(const char* path, FileMeta& out) noexcept {
        out = {};
        if (!path || !*path) return false;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!::GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) {
            const DWORD err = ::GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
                out.exists = false;
                return true;
            }
            return false;
        }
        out.exists = true;
        out.mtimeLow = fad.ftLastWriteTime.dwLowDateTime;
        out.mtimeHigh = fad.ftLastWriteTime.dwHighDateTime;
        out.sizeLow = fad.nFileSizeLow;
        out.sizeHigh = fad.nFileSizeHigh;
        return true;
    }

    static std::string_view TrimAscii(std::string_view sv) noexcept {
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) sv.remove_prefix(1);
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) sv.remove_suffix(1);
        return sv;
    }

    static std::string_view StripIniQuotes(std::string_view sv) noexcept {
        if (sv.size() >= 2u &&
            ((sv.front() == '"' && sv.back() == '"') || (sv.front() == '\'' && sv.back() == '\''))) {
            sv.remove_prefix(1);
            sv.remove_suffix(1);
        }
        return sv;
    }

    bool LookupInMemoryLocked(const std::string& lsec, const std::string& lkey, std::string& out) const {
        auto sit = m_sections.find(lsec);
        if (sit == m_sections.end()) return false;
        auto kit = sit->second.entries.find(lkey);
        if (kit == sit->second.entries.end()) return false;
        out = kit->second.value;
        return true;
    }

    const std::string* LookupPtrInMemoryLocked(const std::string& lsec, const std::string& lkey) const noexcept {
        auto sit = m_sections.find(lsec);
        if (sit == m_sections.end()) return nullptr;
        auto kit = sit->second.entries.find(lkey);
        if (kit == sit->second.entries.end()) return nullptr;
        return &kit->second.value;
    }

    bool UpsertInMemoryLocked(
        const std::string& lsec, const char* origSec,
        const std::string& lkey, const char* origKey,
        const char* val) {
        auto sit = m_sections.find(lsec);
        if (sit == m_sections.end()) {
            IniSection sec;
            sec.origName = origSec;
            sit = m_sections.emplace(lsec, std::move(sec)).first;
            m_sectionOrder.push_back(lsec);
        }
        auto kit = sit->second.entries.find(lkey);
        if (kit == sit->second.entries.end()) {
            sit->second.entries.emplace(lkey, IniEntry{ origKey, val });
            sit->second.keyOrder.push_back(lkey);
            return true;
        }
        if (kit->second.value == val) return false;
        kit->second.value = val;
        return true;
    }

    void ParseIniTextLocked(const std::string& text) {
        m_sections.clear();
        m_sectionOrder.clear();
        size_t pos = 0u;
        const size_t n = text.size();
        // Strip UTF-8 BOM if present
        if (n >= 3u && static_cast<unsigned char>(text[0]) == 0xEFu &&
            static_cast<unsigned char>(text[1]) == 0xBBu && static_cast<unsigned char>(text[2]) == 0xBFu) {
            pos = 3u;
        }
        std::string curLsec;
        std::string curOrigSec;
        std::string lkey;
        while (pos < n) {
            size_t eol = text.find('\n', pos);
            if (eol == std::string::npos) eol = n;
            std::string_view line = TrimAscii(std::string_view(text.data() + pos, eol - pos));
            pos = (eol < n) ? (eol + 1u) : n;
            if (line.empty() || line.front() == ';' || line.front() == '#') continue;
            if (line.front() == '[') {
                const size_t close = line.find(']');
                if (close != std::string_view::npos && close > 1u) {
                    const std::string_view secSv = TrimAscii(line.substr(1u, close - 1u));
                    curOrigSec.assign(secSv.data(), secSv.size());
                    ToLowerAsciiInto(curOrigSec.c_str(), curLsec);
                }
                continue;
            }
            if (curLsec.empty()) continue;
            const size_t eq = line.find('=');
            if (eq == std::string_view::npos || eq == 0u) continue;
            const std::string_view keySv = TrimAscii(line.substr(0u, eq));
            if (keySv.empty()) continue;
            const std::string_view valSv = StripIniQuotes(TrimAscii(line.substr(eq + 1u)));
            std::string origKey(keySv.data(), keySv.size());
            ToLowerAsciiInto(origKey.c_str(), lkey);
            std::string valStr(valSv.data(), valSv.size());
            UpsertInMemoryLocked(curLsec, curOrigSec.c_str(), lkey, origKey.c_str(), valStr.c_str());
        }
    }

    void EnsureLoadedFromDisk(uint64_t now) {
        std::string pathCopy;
        FileMeta prevMeta{};
        bool wasLoaded = false;
        {
            AcquireSRWLockShared(&m_lock);
            if (m_iniPath.empty() || m_dirty || (m_loaded && (now - m_lastStatTick) < kStatRefreshMs)) {
                ReleaseSRWLockShared(&m_lock);
                return;
            }
            pathCopy = m_iniPath;
            prevMeta = m_fileMeta;
            wasLoaded = m_loaded;
            ReleaseSRWLockShared(&m_lock);
        }

        FileMeta curMeta{};
        if (!QueryMetaA(pathCopy.c_str(), curMeta)) return;

        if (wasLoaded && curMeta == prevMeta) {
            AcquireSRWLockExclusive(&m_lock);
            if (m_iniPath == pathCopy && !m_dirty) m_lastStatTick = now;
            ReleaseSRWLockExclusive(&m_lock);
            return;
        }

        std::string fileText;
        bool readOk = true;
        if (curMeta.exists) {
            HANDLE hFile = ::CreateFileA(
                pathCopy.c_str(), GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER fsz{};
                if (::GetFileSizeEx(hFile, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart <= 16ll * 1024ll * 1024ll) {
                    fileText.resize(static_cast<size_t>(fsz.QuadPart));
                    DWORD totalRead = 0u;
                    while (totalRead < fileText.size()) {
                        DWORD chunk = 0u;
                        if (!::ReadFile(hFile, fileText.data() + totalRead,
                                static_cast<DWORD>(fileText.size() - totalRead), &chunk, nullptr)) {
                            readOk = false;
                            break;
                        }
                        if (chunk == 0u) {
                            break;
                        }
                        totalRead += chunk;
                    }
                    fileText.resize(totalRead);
                }
                ::CloseHandle(hFile);
            } else {
                readOk = false;
            }
        }
        if (!readOk) return;

        AcquireSRWLockExclusive(&m_lock);
        if (m_iniPath == pathCopy && !m_dirty) {
            ParseIniTextLocked(fileText);
            m_fileMeta = curMeta;
            m_lastStatTick = now;
            m_loaded = true;
        }
        ReleaseSRWLockExclusive(&m_lock);
    }

    static void AppendSanitizedIniToken(std::string& out, const std::string& src, bool isSection, bool isKey) {
        for (char c : src) {
            if (c == '\r' || c == '\n' || c == '\0') continue;
            if (isSection && (c == '[' || c == ']')) continue;
            if (isKey && c == '=') continue;
            out.push_back(c);
        }
    }

    std::string SerializeIniLocked() const {
        std::string out;
        out.reserve(4096u);
        for (const std::string& lsec : m_sectionOrder) {
            auto sit = m_sections.find(lsec);
            if (sit == m_sections.end() || sit->second.entries.empty()) continue;
            out.push_back('[');
            AppendSanitizedIniToken(out, sit->second.origName, true, false);
            out.append("]\r\n");
            for (const std::string& lkey : sit->second.keyOrder) {
                auto kit = sit->second.entries.find(lkey);
                if (kit == sit->second.entries.end()) continue;
                AppendSanitizedIniToken(out, kit->second.origKey, false, true);
                out.push_back('=');
                AppendSanitizedIniToken(out, kit->second.value, false, false);
                out.append("\r\n");
            }
            out.append("\r\n");
        }
        return out;
    }

    bool WriteFileAtomicA(const std::string& path, const std::string& text) noexcept {
        if (path.empty()) return false;
        try {
            char tmpSuffix[64]{};
            std::snprintf(tmpSuffix, sizeof(tmpSuffix), ".tmp.%lu.%lu",
                static_cast<unsigned long>(::GetCurrentProcessId()),
                static_cast<unsigned long>(::GetCurrentThreadId()));
            const std::string tmpPath = path + tmpSuffix;

            HANDLE hTmp = ::CreateFileA(
                tmpPath.c_str(), GENERIC_WRITE, 0u, nullptr,
                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hTmp == INVALID_HANDLE_VALUE) {
                return false;
            }
            bool writeOk = true;
            size_t written = 0u;
            while (written < text.size()) {
                DWORD chunk = 0u;
                const DWORD toWrite = static_cast<DWORD>(text.size() - written);
                if (!::WriteFile(hTmp, text.data() + written, toWrite, &chunk, nullptr) || chunk == 0u) {
                    writeOk = false;
                    break;
                }
                written += chunk;
            }
            ::CloseHandle(hTmp);
            if (!writeOk) {
                ::DeleteFileA(tmpPath.c_str());
                return false;
            }
            if (!::MoveFileExA(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                if (!::MoveFileExA(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    ::DeleteFileA(tmpPath.c_str());
                    return false;
                }
            }
            m_diskFlushCount.fetch_add(1u, std::memory_order_relaxed);
            return true;
        } catch (...) {
            return false;
        }
    }

    void ScheduleAsyncFlush() noexcept {
        if (m_processExiting.load(std::memory_order_acquire) || m_stopWorker.load(std::memory_order_acquire)) {
            FlushNow();
            return;
        }
        AcquireSRWLockShared(&m_wakeLock);
        HANDLE ev = m_wakeEventFast.load(std::memory_order_acquire);
        if (ev && !m_stopWorker.load(std::memory_order_acquire)) {
            ::SetEvent(ev);
            ReleaseSRWLockShared(&m_wakeLock);
            return;
        }
        ReleaseSRWLockShared(&m_wakeLock);

        bool needSyncFlush = false;
        try {
            std::lock_guard<std::mutex> wlock(m_workerMutex);
            if (m_stopWorker.load(std::memory_order_acquire) || m_processExiting.load(std::memory_order_acquire)) {
                needSyncFlush = true;
            } else {
                if (!m_wakeEvent) {
                    m_wakeEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
                    if (!m_wakeEvent) {
                        needSyncFlush = true;
                    } else {
                        m_wakeEventFast.store(m_wakeEvent, std::memory_order_release);
                    }
                }
                if (!needSyncFlush && !m_workerThread) {
                    m_workerThread = ::CreateThread(nullptr, 0u, &FlushWorkerProc, this, 0u, nullptr);
                    if (!m_workerThread) {
                        needSyncFlush = true;
                    }
                }
                if (!needSyncFlush) {
                    ::SetEvent(m_wakeEvent);
                }
            }
        } catch (...) {
            needSyncFlush = true;
        }
        if (needSyncFlush) {
            FlushNow();
        }
    }

    static DWORD WINAPI FlushWorkerProc(LPVOID param) noexcept {
        auto* self = static_cast<PlatformStore*>(param);
        while (!self->m_stopWorker.load(std::memory_order_acquire)) {
            HANDLE ev = self->m_wakeEventFast.load(std::memory_order_acquire);
            if (!ev) break;
            const DWORD w = ::WaitForSingleObject(ev, 5000u);
            if (self->m_stopWorker.load(std::memory_order_acquire)) break;
            if (w == WAIT_OBJECT_0) {
                // Coalesce rapid multi-key trigger bursts (e.g. 67 consecutive DzAPI_Map_StoreInteger)
                DWORD coalesce = 350u;
                AcquireSRWLockShared(&self->m_lock);
                coalesce = self->m_coalesceMs;
                ReleaseSRWLockShared(&self->m_lock);
                const uint64_t deadline = ::GetTickCount64() + coalesce;
                while (!self->m_stopWorker.load(std::memory_order_acquire)) {
                    const uint64_t now = ::GetTickCount64();
                    if (now >= deadline) break;
                    ::Sleep(static_cast<DWORD>((deadline - now > 50ull) ? 50ull : (deadline - now)));
                }
                self->FlushNow();
            } else {
                // Periodic safety sweep if still dirty
                self->FlushNow();
            }
        }
        return 0u;
    }

    mutable SRWLOCK m_lock = SRWLOCK_INIT;
    mutable SRWLOCK m_wakeLock = SRWLOCK_INIT;
    std::mutex m_diskWriteMutex;
    std::mutex m_workerMutex;
    std::string m_iniPath;
    std::unordered_map<std::string, IniSection> m_sections;
    std::vector<std::string> m_sectionOrder;
    FileMeta m_fileMeta{};
    uint64_t m_lastStatTick = 0ull;
    uint64_t m_dirtyGen = 0ull;
    uint64_t m_flushedGen = 0ull;
    bool m_loaded = false;
    bool m_dirty = false;
    bool m_asyncFlush = false;
    DWORD m_coalesceMs = 350u;
    std::atomic<int32_t> m_gameStartEpoch{ static_cast<int32_t>(std::time(nullptr)) };
    std::atomic<bool> m_stopWorker{ false };
    std::atomic<bool> m_processExiting{ false };
    std::atomic<HANDLE> m_wakeEventFast{ nullptr };
    std::atomic<uint64_t> m_diskFlushCount{ 0ull };
    HANDLE m_wakeEvent = nullptr;
    HANDLE m_workerThread = nullptr;
    std::unordered_map<int32_t, bool> m_batchActive;
    std::unordered_map<int32_t, std::unordered_map<std::string, std::string>> m_batchBuffer;
    std::unordered_map<std::string, std::string> m_playerStats;
    std::unordered_map<std::string, std::string> m_globalStats;
    std::unordered_map<std::string, bool> m_missionComplete;
};

} // namespace opendz_platform

#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include "../common/WinString.h"

namespace kkapi_ini_cache {

using wc3_common::FoldLowerAscii;
using wc3_common::ToLowerAscii;

inline constexpr size_t kMaxCachedEntries = 8192u;
inline constexpr size_t kTableCapacity = 16384u; // >= 2x kMaxCachedEntries for <=50% load factor
inline constexpr size_t kTableMask = kTableCapacity - 1u;
inline constexpr size_t kMaxCachedFiles = 64u;
inline constexpr DWORD kDefaultStatRefreshMs = 2000u;
inline constexpr char kMissSentinel[] = "\x01__KK_INI_MISS__\x01";

inline std::atomic<uint64_t>& DiskReadCountForTesting() noexcept { static std::atomic<uint64_t> s{ 0u }; return s; }
inline std::atomic<uint64_t>& DiskWriteCountForTesting() noexcept { static std::atomic<uint64_t> s{ 0u }; return s; }
inline std::atomic<uint64_t>& CacheHitCountForTesting() noexcept { static std::atomic<uint64_t> s{ 0u }; return s; }
inline std::atomic<uint64_t>& StatCallCountForTesting() noexcept { static std::atomic<uint64_t> s{ 0u }; return s; }
inline std::atomic<DWORD>& StatRefreshMsForTesting() noexcept { static std::atomic<DWORD> s{ kDefaultStatRefreshMs }; return s; }

// 32-bit FNV-1a (native single-cycle imul on x86 Win32; avoids __allmul overhead).
inline uint32_t HashSpanLower32(uint32_t seed, std::string_view sv) noexcept {
    uint32_t h = seed;
    for (unsigned char c : sv) {
        h ^= FoldLowerAscii(c);
        h *= 16777619u;
    }
    h ^= 0x1Fu;
    h *= 16777619u;
    return h;
}

inline uint32_t HashEntryKey32(uint16_t fileId, std::string_view sec, std::string_view key) noexcept {
    uint32_t h = (2166136261u ^ static_cast<uint32_t>(fileId)) * 16777619u;
    h = HashSpanLower32(HashSpanLower32(h, sec), key);
    return (h == 0u) ? 1u : h;
}

inline bool EqualsLowerAscii(std::string_view storedLower, std::string_view raw) noexcept {
    const size_t n = storedLower.size();
    if (n != raw.size()) return false;
    for (size_t i = 0u; i < n; ++i) {
        if (static_cast<unsigned char>(storedLower[i]) != FoldLowerAscii(static_cast<unsigned char>(raw[i]))) return false;
    }
    return true;
}

inline bool PathHasSeparator(const char* path) noexcept {
    if (!path) return false;
    for (const char* p = path; *p != '\0'; ++p) if (*p == '\\' || *p == '/') return true;
    return false;
}

// INV-13: canonicalize Win32 INI path (windows-dir fallback, full path, '/' -> '\\', lowercase).
inline size_t NormalizeIniPath(const char* rawFileName, char* outLower, size_t cap, char* outTarget, size_t targetCap) noexcept {
    if (!rawFileName || !*rawFileName || cap < 2u || targetCap < 2u) return 0u;
    char resolved[MAX_PATH * 2]{};
    const char* src = rawFileName;
    if (!PathHasSeparator(rawFileName)) {
        const UINT winLen = ::GetWindowsDirectoryA(resolved, static_cast<UINT>(sizeof(resolved)));
        const size_t rawLen = std::strlen(rawFileName);
        if (winLen == 0u || static_cast<size_t>(winLen) + 2u + rawLen >= sizeof(resolved)) return 0u;
        size_t pos = winLen;
        if (resolved[pos - 1u] != '\\' && resolved[pos - 1u] != '/') resolved[pos++] = '\\';
        std::memcpy(resolved + pos, rawFileName, rawLen + 1u);
        src = resolved;
    }
    char fullBuf[MAX_PATH * 2]{};
    const DWORD fullLen = ::GetFullPathNameA(src, static_cast<DWORD>(sizeof(fullBuf)), fullBuf, nullptr);
    const char* canon = (fullLen > 0u && fullLen < sizeof(fullBuf)) ? fullBuf : src;
    size_t len = std::strlen(canon);
    if (len == 0u || len >= cap || len >= targetCap) return 0u;
    for (size_t i = 0u; i < len; ++i) {
        char c = (canon[i] == '/') ? '\\' : canon[i];
        outTarget[i] = c;
        outLower[i] = static_cast<char>(FoldLowerAscii(static_cast<unsigned char>(c)));
    }
    outTarget[len] = '\0';
    outLower[len] = '\0';
    return len;
}

struct IniFileMeta {
    bool hasStat = false;
    bool existsOnDisk = false;
    DWORD fileAttrs = 0u;
    DWORD fileSizeLow = 0u;
    DWORD fileSizeHigh = 0u;
    DWORD lastWriteLow = 0u;
    DWORD lastWriteHigh = 0u;
    DWORD creationLow = 0u;
    DWORD creationHigh = 0u;
    uint32_t smallContentHash = 0u;
    bool hasContentHash = false;

    bool Equals(const IniFileMeta& o) const noexcept {
        return std::tie(existsOnDisk, fileAttrs, fileSizeLow, fileSizeHigh,
                        lastWriteLow, lastWriteHigh, creationLow, creationHigh) ==
               std::tie(o.existsOnDisk, o.fileAttrs, o.fileSizeLow, o.fileSizeHigh,
                        o.lastWriteLow, o.lastWriteHigh, o.creationLow, o.creationHigh) &&
               (!hasContentHash || !o.hasContentHash || smallContentHash == o.smallContentHash);
    }
};

struct IniFileSlot {
    bool active = false;
    std::string normPathLower;
    std::string targetPath;
    uint32_t pathHash = 0u;
    IniFileMeta meta{};
    uint64_t lastStatTick = 0u;
    uint64_t writeGeneration = 1u;
};

struct IniEntrySlot {
    uint32_t hash = 0u; // 0 = empty, non-zero = occupied
    uint16_t fileId = 0u;
    bool hasString = false;
    bool stringExists = false;
    bool hasInt = false;
    bool intExists = false;
    bool hasWritten = false;
    UINT intValue = 0u;
    std::string secLower;
    std::string keyLower;
    std::string stringValue;
    std::string lastWrittenValue;
};

struct IniCacheStorage {
    SRWLOCK lock = SRWLOCK_INIT;
    std::atomic<uint64_t> resetEpoch{ 1u };
    uint16_t fileCount = 0u;
    IniFileSlot files[kMaxCachedFiles]{};
    size_t entryCount = 0u;
    std::vector<IniEntrySlot> slots;

    IniCacheStorage() : slots(kTableCapacity) {}
};

inline IniCacheStorage& Storage() noexcept {
    static IniCacheStorage s_storage;
    return s_storage;
}

inline void ResetEntrySlot(IniEntrySlot& s, bool clearStrings) noexcept {
    s.hash = 0u;
    s.fileId = 0u;
    s.hasString = false;
    s.stringExists = false;
    s.hasInt = false;
    s.intExists = false;
    s.hasWritten = false;
    s.intValue = 0u;
    if (clearStrings) {
        s.secLower.clear();
        s.keyLower.clear();
        s.stringValue.clear();
        s.lastWrittenValue.clear();
    }
}

inline void ResetForTesting() noexcept {
    IniCacheStorage& st = Storage();
    AcquireSRWLockExclusive(&st.lock);
    st.resetEpoch.fetch_add(1u, std::memory_order_acq_rel);
    for (uint16_t i = 0u; i < kMaxCachedFiles; ++i) st.files[i] = IniFileSlot{};
    st.fileCount = 0u;
    for (auto& s : st.slots) ResetEntrySlot(s, true);
    st.entryCount = 0u;
    ReleaseSRWLockExclusive(&st.lock);
    DiskReadCountForTesting().store(0u, std::memory_order_relaxed);
    DiskWriteCountForTesting().store(0u, std::memory_order_relaxed);
    CacheHitCountForTesting().store(0u, std::memory_order_relaxed);
    StatCallCountForTesting().store(0u, std::memory_order_relaxed);
    StatRefreshMsForTesting().store(kDefaultStatRefreshMs, std::memory_order_relaxed);
}

inline void ClearEntriesLocked(IniCacheStorage& st) noexcept {
    for (auto& s : st.slots) {
        if (s.hash != 0u) ResetEntrySlot(s, false);
    }
    st.entryCount = 0u;
}

inline void InvalidateFileEntriesLocked(IniCacheStorage& st, uint16_t fileId) noexcept {
    // Zero-allocation in-place backward-shift deletion (Knuth Algorithm R), strictly noexcept.
    for (size_t i = 0u; i < kTableCapacity; ) {
        if (st.slots[i].hash != 0u && st.slots[i].fileId == fileId) {
            size_t hole = i;
            ResetEntrySlot(st.slots[hole], false);
            if (st.entryCount > 0u) --st.entryCount;
            size_t cur = (hole + 1u) & kTableMask;
            while (st.slots[cur].hash != 0u) {
                const size_t ideal = static_cast<size_t>(st.slots[cur].hash) & kTableMask;
                const size_t distToHole = (hole - ideal) & kTableMask;
                const size_t distToCur = (cur - ideal) & kTableMask;
                if (distToHole < distToCur) {
                    st.slots[hole] = std::move(st.slots[cur]);
                    ResetEntrySlot(st.slots[cur], false);
                    hole = cur;
                }
                cur = (cur + 1u) & kTableMask;
            }
            continue;
        }
        ++i;
    }
}

inline void InvalidateFileAndMetaLocked(IniCacheStorage& st, uint16_t fileId, bool bumpGen) noexcept {
    InvalidateFileEntriesLocked(st, fileId);
    st.files[fileId].meta = IniFileMeta{};
    st.files[fileId].lastStatTick = 0u;
    if (bumpGen) ++st.files[fileId].writeGeneration;
}

inline bool QueryFileMeta(const char* targetPath, IniFileMeta& out, bool computeSmallHash) noexcept {
    if (!targetPath || !*targetPath) return false;
    StatCallCountForTesting().fetch_add(1u, std::memory_order_relaxed);
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    out = IniFileMeta{};
    out.hasStat = true;
    if (!::GetFileAttributesExA(targetPath, GetFileExInfoStandard, &fad)) {
        out.existsOnDisk = false;
        return true;
    }
    out.existsOnDisk = true;
    out.fileAttrs = fad.dwFileAttributes;
    out.fileSizeLow = fad.nFileSizeLow;
    out.fileSizeHigh = fad.nFileSizeHigh;
    out.lastWriteLow = fad.ftLastWriteTime.dwLowDateTime;
    out.lastWriteHigh = fad.ftLastWriteTime.dwHighDateTime;
    out.creationLow = fad.ftCreationTime.dwLowDateTime;
    out.creationHigh = fad.ftCreationTime.dwHighDateTime;

    // INV-13(b): when strict stat checking is requested (StatRefreshMs == 0) on small INI files,
    // hash the file bytes so same-size + same-mtime external overwrites are detected immediately.
    if (computeSmallHash && fad.nFileSizeHigh == 0u && fad.nFileSizeLow <= 65536u) {
        HANDLE hFile = ::CreateFileA(
            targetPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            uint8_t buf[4096];
            uint32_t h = 2166136261u;
            DWORD nRead = 0u;
            while (::ReadFile(hFile, buf, sizeof(buf), &nRead, nullptr) && nRead > 0u) {
                for (DWORD i = 0u; i < nRead; ++i) {
                    h ^= buf[i];
                    h *= 16777619u;
                }
            }
            ::CloseHandle(hFile);
            out.smallContentHash = h;
            out.hasContentHash = true;
        }
    }
    return true;
}

// Fast thread-local path-to-fileId resolver: avoids GetFullPathNameA and linear file scan on warm loops.
struct ThreadPathSlot {
    uint64_t epoch = 0u;
    uint16_t fileId = 0xFFFFu;
    size_t rawLen = 0u;
    char rawPath[MAX_PATH * 2]{};
};

inline ThreadPathSlot& TlsPathSlot() noexcept {
    static thread_local ThreadPathSlot s_slot;
    return s_slot;
}

inline uint16_t FindFileIdLocked(const IniCacheStorage& st, std::string_view normLower, uint32_t pathHash) noexcept {
    for (uint16_t i = 0u; i < st.fileCount; ++i) {
        if (st.files[i].active && st.files[i].pathHash == pathHash && st.files[i].normPathLower == normLower) {
            return i;
        }
    }
    return 0xFFFFu;
}

inline uint16_t GetOrCreateFileIdLocked(
    IniCacheStorage& st,
    std::string_view normLower,
    std::string_view targetPath,
    uint32_t pathHash) {
    uint16_t id = FindFileIdLocked(st, normLower, pathHash);
    if (id != 0xFFFFu) return id;
    if (st.fileCount >= kMaxCachedFiles) {
        // Evict all files & entries cleanly on overflow.
        st.resetEpoch.fetch_add(1u, std::memory_order_acq_rel);
        for (uint16_t i = 0u; i < kMaxCachedFiles; ++i) st.files[i] = IniFileSlot{};
        st.fileCount = 0u;
        ClearEntriesLocked(st);
    }
    id = st.fileCount++;
    IniFileSlot& fs = st.files[id];
    fs.active = true;
    fs.normPathLower.assign(normLower.data(), normLower.size());
    fs.targetPath.assign(targetPath.data(), targetPath.size());
    fs.pathHash = pathHash;
    fs.meta = IniFileMeta{};
    fs.lastStatTick = 0u;
    fs.writeGeneration = 1u;
    return id;
}

inline void EnsureFileFreshLocked(IniCacheStorage& st, uint16_t fileId, uint64_t now, bool forceStat) noexcept {
    IniFileSlot& fs = st.files[fileId];
    const uint64_t interval = static_cast<uint64_t>(StatRefreshMsForTesting().load(std::memory_order_relaxed));
    if (!forceStat && fs.meta.hasStat && interval > 0u && now >= fs.lastStatTick && (now - fs.lastStatTick) < interval) {
        return;
    }
    IniFileMeta latest{};
    const bool strictHash = (interval == 0u);
    if (!QueryFileMeta(fs.targetPath.c_str(), latest, strictHash)) {
        InvalidateFileAndMetaLocked(st, fileId, true);
        return;
    }
    if (fs.meta.hasStat && !fs.meta.Equals(latest)) {
        InvalidateFileEntriesLocked(st, fileId);
        ++fs.writeGeneration;
    }
    fs.meta = latest;
    fs.lastStatTick = now;
}

inline const IniEntrySlot* FindEntryConst(
    const IniCacheStorage& st,
    uint16_t fileId,
    uint32_t h,
    std::string_view sec,
    std::string_view key) noexcept {
    size_t pos = static_cast<size_t>(h) & kTableMask;
    for (size_t probe = 0u; probe < kTableCapacity; ++probe) {
        const IniEntrySlot& s = st.slots[pos];
        if (s.hash == 0u) return nullptr;
        if (s.hash == h && s.fileId == fileId &&
            EqualsLowerAscii(s.keyLower, key) && EqualsLowerAscii(s.secLower, sec)) {
            return &s;
        }
        pos = (pos + 1u) & kTableMask;
    }
    return nullptr;
}

inline IniEntrySlot& GetOrCreateEntryLocked(
    IniCacheStorage& st,
    uint16_t fileId,
    uint32_t h,
    std::string_view sec,
    std::string_view key) {
    if (st.entryCount >= kMaxCachedEntries) {
        ClearEntriesLocked(st);
    }
    size_t pos = static_cast<size_t>(h) & kTableMask;
    for (;;) {
        IniEntrySlot& s = st.slots[pos];
        if (s.hash == 0u) {
            ResetEntrySlot(s, true);
            s.hash = h;
            s.fileId = fileId;
            s.secLower = ToLowerAscii(sec);
            s.keyLower = ToLowerAscii(key);
            ++st.entryCount;
            return s;
        }
        if (s.hash == h && s.fileId == fileId &&
            EqualsLowerAscii(s.keyLower, key) && EqualsLowerAscii(s.secLower, sec)) {
            return s;
        }
        pos = (pos + 1u) & kTableMask;
    }
}

inline DWORD FormatStringResult(
    const char* src,
    size_t srcLen,
    bool trimTrailingSpaces,
    LPSTR lpReturnedString,
    DWORD nSize) noexcept {
    if (!lpReturnedString || nSize == 0u) return 0u;
    if (trimTrailingSpaces) {
        while (srcLen > 0u && src[srcLen - 1u] == ' ') --srcLen;
    }
    if (nSize == 1u) {
        lpReturnedString[0] = '\0';
        return 0u;
    }
    const DWORD maxCopy = nSize - 1u;
    const DWORD copied = (srcLen > static_cast<size_t>(maxCopy)) ? maxCopy : static_cast<DWORD>(srcLen);
    if (copied > 0u) std::memcpy(lpReturnedString, src, copied);
    lpReturnedString[copied] = '\0';
    return copied;
}

inline bool IsPlainUnquotedValue(const char* s, size_t len) noexcept {
    if (!s) return false;
    if (len == 0u) return true;
    if (s[0] == ' ' || s[0] == '\t' || s[0] == '"' || s[0] == '\'') return false;
    const char last = s[len - 1u];
    if (last == ' ' || last == '\t' || last == '"' || last == '\'') return false;
    for (size_t i = 0u; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20u && c != '\t') return false;
    }
    return true;
}

inline bool IsBlankProfileValueA(const char* s) noexcept {
    if (!s) return true;
    while (*s == ' ' || *s == '\t') ++s;
    return *s == '\0';
}

// Mirrors Win32 GetPrivateProfileIntA parsing on an existing value string (halves disk reads on int miss).
// Per Win32 GetPrivateProfileIntA semantics, empty / whitespace-only values return nDefault.
inline UINT ParseWin32ProfileIntA(const char* s, INT nDefault = 0) noexcept {
    if (!s) return static_cast<UINT>(nDefault);
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '\0') return static_cast<UINT>(nDefault);
    bool neg = false;
    if (*s == '-') { neg = true; ++s; }
    else if (*s == '+') { ++s; }
    uint32_t val = 0u;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        while (*s) {
            unsigned char c = static_cast<unsigned char>(*s);
            uint32_t d = 0u;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10u;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10u;
            else break;
            val = (val << 4) | d;
            ++s;
        }
    } else {
        while (*s >= '0' && *s <= '9') {
            val = val * 10u + static_cast<uint32_t>(*s - '0');
            ++s;
        }
    }
    return neg ? static_cast<UINT>(0u - val) : static_cast<UINT>(val);
}

inline bool TryFastResolveFileId(
    IniCacheStorage& st,
    const char* rawFileName,
    size_t rawLen,
    uint16_t& outId,
    uint64_t& outEpoch) noexcept {
    const uint64_t epoch = st.resetEpoch.load(std::memory_order_acquire);
    ThreadPathSlot& tls = TlsPathSlot();
    if (tls.epoch == epoch && tls.fileId != 0xFFFFu && tls.rawLen == rawLen &&
        std::memcmp(tls.rawPath, rawFileName, rawLen) == 0) {
        outId = tls.fileId;
        outEpoch = epoch;
        return true;
    }
    return false;
}

inline void RememberTlsFileId(IniCacheStorage& st, const char* rawFileName, size_t rawLen, uint16_t fileId) noexcept {
    if (rawLen < sizeof(ThreadPathSlot::rawPath)) {
        ThreadPathSlot& tls = TlsPathSlot();
        tls.epoch = st.resetEpoch.load(std::memory_order_acquire);
        tls.fileId = fileId;
        tls.rawLen = rawLen;
        std::memcpy(tls.rawPath, rawFileName, rawLen);
        tls.rawPath[rawLen] = '\0';
    }
}

inline bool IsFileActiveAtEpochLocked(const IniCacheStorage& st, uint16_t fileId, uint64_t expectedEpoch) noexcept {
    return st.resetEpoch.load(std::memory_order_relaxed) == expectedEpoch &&
           fileId < st.fileCount && st.files[fileId].active;
}

struct NormalizedIniPath {
    char lower[MAX_PATH * 2]{};
    char target[MAX_PATH * 2]{};
    std::string_view lowerSv;
    std::string_view targetSv;
    uint32_t hash = 0u;

    bool Init(const char* rawFileName) noexcept {
        const size_t len = NormalizeIniPath(rawFileName, lower, sizeof(lower), target, sizeof(target));
        if (len == 0u) return false;
        lowerSv = { lower, len };
        targetSv = { target, len };
        hash = HashSpanLower32(2166136261u, lowerSv);
        return true;
    }
};

inline void SetEntryStringValue(IniEntrySlot& entry, bool exists, const char* buf, size_t len) {
    entry.hasString = true;
    entry.stringExists = exists;
    if (exists) entry.stringValue.assign(buf, len);
    else entry.stringValue.clear();
}

template <typename RetT, typename TrySharedHitFn, typename TryExclHitFn, typename FallbackFn, typename PublishMissFn>
inline RetT CachedProfileReadCore(
    LPCSTR lpAppName,
    LPCSTR lpKeyName,
    LPCSTR lpFileName,
    TrySharedHitFn&& trySharedHit,
    TryExclHitFn&& tryExclHit,
    FallbackFn&& fallbackRead,
    PublishMissFn&& publishMiss) {
    const std::string_view secSv(lpAppName), keySv(lpKeyName);
    const size_t rawLen = std::strlen(lpFileName);
    const uint64_t now = ::GetTickCount64();
    const uint64_t interval = static_cast<uint64_t>(StatRefreshMsForTesting().load(std::memory_order_relaxed));
    IniCacheStorage& st = Storage();

    uint16_t fileId = 0xFFFFu;
    uint64_t tlsEpoch = 0u;
    if (interval > 0u && TryFastResolveFileId(st, lpFileName, rawLen, fileId, tlsEpoch)) {
        const uint32_t h = HashEntryKey32(fileId, secSv, keySv);
        AcquireSRWLockShared(&st.lock);
        RetT hitOut{};
        if (IsFileActiveAtEpochLocked(st, fileId, tlsEpoch) &&
            st.files[fileId].meta.hasStat && now >= st.files[fileId].lastStatTick &&
            (now - st.files[fileId].lastStatTick) < interval) {
            const IniEntrySlot* e = FindEntryConst(st, fileId, h, secSv, keySv);
            if (e && trySharedHit(*e, hitOut)) {
                CacheHitCountForTesting().fetch_add(1u, std::memory_order_relaxed);
                ReleaseSRWLockShared(&st.lock);
                return hitOut;
            }
        }
        ReleaseSRWLockShared(&st.lock);
    }

    NormalizedIniPath norm;
    if (!norm.Init(lpFileName)) {
        DiskReadCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        return fallbackRead();
    }

    AcquireSRWLockExclusive(&st.lock);
    fileId = GetOrCreateFileIdLocked(st, norm.lowerSv, norm.targetSv, norm.hash);
    EnsureFileFreshLocked(st, fileId, now, false);
    const uint32_t h = HashEntryKey32(fileId, secSv, keySv);
    const IniEntrySlot* existing = FindEntryConst(st, fileId, h, secSv, keySv);
    RetT hitOut{};
    if (existing && tryExclHit(const_cast<IniEntrySlot&>(*existing), hitOut)) {
        CacheHitCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        RememberTlsFileId(st, lpFileName, rawLen, fileId);
        ReleaseSRWLockExclusive(&st.lock);
        return hitOut;
    }
    const uint64_t genBefore = st.files[fileId].writeGeneration;
    const uint64_t epochBefore = st.resetEpoch.load(std::memory_order_relaxed);
    RememberTlsFileId(st, lpFileName, rawLen, fileId);
    ReleaseSRWLockExclusive(&st.lock);

    char probeBuf[4096]{};
    DiskReadCountForTesting().fetch_add(1u, std::memory_order_relaxed);
    const DWORD probeLen = ::GetPrivateProfileStringA(
        lpAppName, lpKeyName, kMissSentinel, probeBuf, static_cast<DWORD>(sizeof(probeBuf)), lpFileName);
    const size_t sentinelLen = sizeof(kMissSentinel) - 1u;
    const bool foundOnDisk = !(probeLen == sentinelLen && std::memcmp(probeBuf, kMissSentinel, sentinelLen) == 0);
    return publishMiss(st, fileId, h, secSv, keySv, epochBefore, genBefore, probeBuf, probeLen, sizeof(probeBuf), foundOnDisk);
}

inline DWORD WINAPI CachedGetPrivateProfileStringA(
    LPCSTR lpAppName, LPCSTR lpKeyName, LPCSTR lpDefault,
    LPSTR lpReturnedString, DWORD nSize, LPCSTR lpFileName) {
    auto fallback = [&]() { return ::GetPrivateProfileStringA(lpAppName, lpKeyName, lpDefault, lpReturnedString, nSize, lpFileName); };
    if (!lpAppName || !lpKeyName || !lpFileName || !*lpFileName || !lpReturnedString || nSize == 0u) {
        DiskReadCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        return fallback();
    }
    auto formatResult = [&](bool exists, const char* data, size_t len) noexcept {
        if (exists) return FormatStringResult(data, len, false, lpReturnedString, nSize);
        const char* def = lpDefault ? lpDefault : "";
        return FormatStringResult(def, std::strlen(def), true, lpReturnedString, nSize);
    };
    auto formatFromEntry = [&](const IniEntrySlot& e, DWORD& out) -> bool {
        if (!e.hasString) return false;
        out = formatResult(e.stringExists, e.stringValue.data(), e.stringValue.size());
        return true;
    };
    return CachedProfileReadCore<DWORD>(
        lpAppName, lpKeyName, lpFileName,
        formatFromEntry,
        [&](IniEntrySlot& e, DWORD& out) { return formatFromEntry(e, out); },
        fallback,
        [&](IniCacheStorage& st, uint16_t fileId, uint32_t h, std::string_view secSv, std::string_view keySv,
            uint64_t epochBefore, uint64_t genBefore, const char* probeBuf, DWORD probeLen, size_t probeCap, bool foundOnDisk) -> DWORD {
            if (probeLen >= static_cast<DWORD>(probeCap - 2u)) {
                DiskReadCountForTesting().fetch_add(1u, std::memory_order_relaxed);
                return fallback();
            }
            AcquireSRWLockExclusive(&st.lock);
            if (IsFileActiveAtEpochLocked(st, fileId, epochBefore) && st.files[fileId].writeGeneration == genBefore) {
                SetEntryStringValue(GetOrCreateEntryLocked(st, fileId, h, secSv, keySv), foundOnDisk, probeBuf, probeLen);
            }
            ReleaseSRWLockExclusive(&st.lock);
            return formatResult(foundOnDisk, probeBuf, probeLen);
        });
}

inline UINT WINAPI CachedGetPrivateProfileIntA(
    LPCSTR lpAppName, LPCSTR lpKeyName, INT nDefault, LPCSTR lpFileName) {
    auto fallback = [&]() { return ::GetPrivateProfileIntA(lpAppName, lpKeyName, nDefault, lpFileName); };
    if (!lpAppName || !lpKeyName || !lpFileName || !*lpFileName) {
        DiskReadCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        return fallback();
    }
    return CachedProfileReadCore<UINT>(
        lpAppName, lpKeyName, lpFileName,
        [&](const IniEntrySlot& e, UINT& out) -> bool {
            if (!e.hasInt) return false;
            out = e.intExists ? e.intValue : static_cast<UINT>(nDefault);
            return true;
        },
        [&](IniEntrySlot& e, UINT& out) -> bool {
            if (!e.hasInt) {
                if (!e.hasString) return false;
                e.hasInt = true;
                e.intExists = e.stringExists && !IsBlankProfileValueA(e.stringValue.c_str());
                e.intValue = e.intExists ? ParseWin32ProfileIntA(e.stringValue.c_str(), 0) : 0u;
            }
            out = e.intExists ? e.intValue : static_cast<UINT>(nDefault);
            return true;
        },
        fallback,
        [&](IniCacheStorage& st, uint16_t fileId, uint32_t h, std::string_view secSv, std::string_view keySv,
            uint64_t epochBefore, uint64_t genBefore, const char* probeBuf, DWORD probeLen, size_t probeCap, bool foundOnDisk) -> UINT {
            const bool hasNonBlankInt = foundOnDisk && !IsBlankProfileValueA(probeBuf);
            const UINT parsed = hasNonBlankInt ? ParseWin32ProfileIntA(probeBuf, nDefault) : static_cast<UINT>(nDefault);
            AcquireSRWLockExclusive(&st.lock);
            if (IsFileActiveAtEpochLocked(st, fileId, epochBefore) && st.files[fileId].writeGeneration == genBefore) {
                IniEntrySlot& entry = GetOrCreateEntryLocked(st, fileId, h, secSv, keySv);
                entry.hasInt = true;
                entry.intExists = hasNonBlankInt;
                entry.intValue = hasNonBlankInt ? parsed : 0u;
                if (!foundOnDisk || probeLen < static_cast<DWORD>(probeCap - 2u)) {
                    SetEntryStringValue(entry, foundOnDisk, probeBuf, probeLen);
                }
            }
            ReleaseSRWLockExclusive(&st.lock);
            return parsed;
        });
}

inline BOOL WINAPI CachedWritePrivateProfileStringA(
    LPCSTR lpAppName, LPCSTR lpKeyName, LPCSTR lpString, LPCSTR lpFileName) {
    NormalizedIniPath norm;
    if (!lpFileName || !*lpFileName || !norm.Init(lpFileName)) {
        DiskWriteCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        return ::WritePrivateProfileStringA(lpAppName, lpKeyName, lpString, lpFileName);
    }
    const uint64_t now = ::GetTickCount64();
    IniCacheStorage& st = Storage();

    if (!lpAppName || !lpKeyName || !lpString) {
        AcquireSRWLockExclusive(&st.lock);
        const uint16_t fid = FindFileIdLocked(st, norm.lowerSv, norm.hash);
        if (fid != 0xFFFFu) InvalidateFileAndMetaLocked(st, fid, true);
        ReleaseSRWLockExclusive(&st.lock);
        DiskWriteCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        return ::WritePrivateProfileStringA(lpAppName, lpKeyName, lpString, lpFileName);
    }

    const std::string_view secSv(lpAppName), keySv(lpKeyName);
    const size_t valLen = std::strlen(lpString);

    AcquireSRWLockExclusive(&st.lock);
    const uint16_t fileId = GetOrCreateFileIdLocked(st, norm.lowerSv, norm.targetSv, norm.hash);
    EnsureFileFreshLocked(st, fileId, now, false);
    const uint32_t h = HashEntryKey32(fileId, secSv, keySv);
    const IniFileSlot& fs = st.files[fileId];
    const IniEntrySlot* existing = FindEntryConst(st, fileId, h, secSv, keySv);
    if (fs.meta.hasStat && fs.meta.existsOnDisk && existing != nullptr) {
        auto matchesVal = [&](const std::string& s) noexcept {
            return s.size() == valLen && std::memcmp(s.data(), lpString, valLen) == 0;
        };
        if ((existing->hasWritten && matchesVal(existing->lastWrittenValue)) ||
            (IsPlainUnquotedValue(lpString, valLen) && existing->hasString && existing->stringExists && matchesVal(existing->stringValue))) {
            CacheHitCountForTesting().fetch_add(1u, std::memory_order_relaxed);
            ReleaseSRWLockExclusive(&st.lock);
            return TRUE;
        }
    }
    const uint64_t myGen = ++st.files[fileId].writeGeneration;
    const uint64_t myEpoch = st.resetEpoch.load(std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&st.lock);

    DiskWriteCountForTesting().fetch_add(1u, std::memory_order_relaxed);
    const BOOL ok = ::WritePrivateProfileStringA(lpAppName, lpKeyName, lpString, lpFileName);

    AcquireSRWLockExclusive(&st.lock);
    if (IsFileActiveAtEpochLocked(st, fileId, myEpoch)) {
        const bool noConcurrentWrite = (st.files[fileId].writeGeneration == myGen);
        ++st.files[fileId].writeGeneration;
        if (ok && noConcurrentWrite) {
            IniFileMeta updatedMeta{};
            const bool strictHash = (StatRefreshMsForTesting().load(std::memory_order_relaxed) == 0u);
            if (QueryFileMeta(st.files[fileId].targetPath.c_str(), updatedMeta, strictHash)) {
                st.files[fileId].meta = updatedMeta;
                st.files[fileId].lastStatTick = ::GetTickCount64();
            } else {
                st.files[fileId].meta = IniFileMeta{};
                st.files[fileId].lastStatTick = 0u;
            }
            IniEntrySlot& entry = GetOrCreateEntryLocked(st, fileId, h, secSv, keySv);
            entry.hasWritten = true;
            entry.lastWrittenValue.assign(lpString, valLen);
            entry.hasInt = false;
            if (valLen < 4094u && IsPlainUnquotedValue(lpString, valLen)) {
                SetEntryStringValue(entry, true, lpString, valLen);
            } else {
                entry.hasString = false;
            }
        } else {
            InvalidateFileAndMetaLocked(st, fileId, false);
        }
    }
    ReleaseSRWLockExclusive(&st.lock);
    return ok;
}

} // namespace kkapi_ini_cache

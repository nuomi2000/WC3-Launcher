// Small stable C ABI around the pinned StormLib source. Paths on disk are UTF-16;
// names inside MPQs are UTF-8 bytes. No caller can access StormLib internal pointers.
#include <Windows.h>
#define __STORMLIB_SELF__
#include <StormLib.h>
#include <StormCommon.h>
#include <vector>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <string>
// Signature verified in the pinned StormLib src/StormCommon.h. This only assigns
// recovered names to in-memory entries; it never rewrites hash/block tables.
extern void AllocateFileName(TMPQArchive*, TFileEntry*, const char*);
extern DWORD InvalidateInternalFile(TMPQArchive*, const char*, DWORD, DWORD, DWORD = 0);
extern DWORD MapEditorReplaceEntry(TMPQArchive*, TFileEntry*, const wchar_t*, DWORD);
static DWORD Error(bool ok);

namespace {
std::mutex g_localeMutex;

class ScopedLocaleGuard {
public:
    ScopedLocaleGuard() : m_lock(g_localeMutex), m_previousLocale(SFileGetLocale()) {}
    explicit ScopedLocaleGuard(DWORD locale) : m_lock(g_localeMutex), m_previousLocale(SFileGetLocale()) {
        SFileSetLocale(static_cast<LCID>(locale));
    }
    ~ScopedLocaleGuard() {
        SFileSetLocale(m_previousLocale);
    }
    ScopedLocaleGuard(const ScopedLocaleGuard&) = delete;
    ScopedLocaleGuard& operator=(const ScopedLocaleGuard&) = delete;
private:
    std::unique_lock<std::mutex> m_lock;
    LCID m_previousLocale;
};
} // namespace

// For unknown encrypted multi-sector files, StormLib can recover the key from
// sector offsets while reading. Single-unit files without a detectable key fail.
DWORD MapEditorRecoverKey(TMPQArchive* mpq, TFileEntry* entry, DWORD index, DWORD* key) {
    *key = 0;
    if (!(entry->dwFlags & MPQ_FILE_ENCRYPTED)) return 0;
    char name[40]; sprintf_s(name, "File%08u.xxx", index);
    HANDLE file = nullptr;
    if (!SFileOpenFileEx(mpq, name, SFILE_OPEN_FROM_MPQ, &file)) return Error(false);
    auto* hf = static_cast<TMPQFile*>(file);
    if (hf->pFileEntry != entry) {
        SFileCloseFile(file);
        return ERROR_UNKNOWN_FILE_KEY;
    }
    BYTE byte = 0; DWORD read = 0;
    DWORD result = entry->dwFileSize && !SFileReadFile(file, &byte, 1, &read, nullptr) ? Error(false) : 0;
    *key = hf->dwFileKey;
    SFileCloseFile(file);
    return result ? result : (*key ? 0 : ERROR_UNKNOWN_FILE_KEY);
}
static bool IsInternalMpqEntry(TMPQArchive* mpq, const TFileEntry* entry) {
    if (!mpq || !entry) return false;
    if (entry->szFileName && IsInternalMpqFileName(entry->szFileName)) return true;
    return entry == GetFileEntryLocale(mpq, LISTFILE_NAME, LANG_NEUTRAL) ||
           entry == GetFileEntryLocale(mpq, ATTRIBUTES_NAME, LANG_NEUTRAL) ||
           entry == GetFileEntryLocale(mpq, SIGNATURE_NAME, LANG_NEUTRAL);
}
// Caller must hold ScopedLocaleGuard.
static DWORD ReplaceEntry(HANDLE archive, const char* name, DWORD locale, const wchar_t* path) {
    auto* ha = IsValidMpqHandle(archive);
    if (!ha) return ERROR_INVALID_HANDLE;
    if (!name || !*name || !path || !*path) return ERROR_INVALID_PARAMETER;
    if (ha->dwFlags & MPQ_FLAG_READ_ONLY) return ERROR_ACCESS_DENIED;
    if (IsInternalMpqFileName(name)) return ERROR_INTERNAL_FILE;
    SFileSetLocale(locale);
    HANDLE file = nullptr;
    if (!SFileOpenFileEx(archive, name, SFILE_OPEN_FROM_MPQ, &file)) return Error(false);
    auto* source = static_cast<TMPQFile*>(file);
    if (IsInternalMpqEntry(ha, source->pFileEntry)) {
        SFileCloseFile(file);
        return ERROR_INTERNAL_FILE;
    }
    BYTE byte = 0; DWORD read = 0;
    DWORD error = source->pFileEntry->dwFileSize && !SFileReadFile(file, &byte, 1, &read, nullptr) ? Error(false) : 0;
    auto* entry = source->pFileEntry; DWORD key = source->dwFileKey;
    SFileCloseFile(file);
    return error ? error : MapEditorReplaceEntry(ha, entry, path, key);
}

#define API extern "C" __declspec(dllexport) DWORD __cdecl
static DWORD Error(bool ok) { return ok ? ERROR_SUCCESS : (GetLastError() ? GetLastError() : ERROR_INVALID_DATA); }
static DWORD CheckHetAliases(TMPQArchive* mpq) {
    if (!mpq || !mpq->pHetTable || mpq->pHetTable->dwTotalCount == 0) return ERROR_SUCCESS;
    auto* het = mpq->pHetTable;
    if (!het->pNameHashes || !het->pBetIndexes) return ERROR_FILE_CORRUPT;
    if (het->dwEntryCount == 0) {
        for (DWORD i = 0; i < het->dwTotalCount; ++i) {
            if (het->pNameHashes[i] != HET_ENTRY_FREE) return ERROR_FILE_CORRUPT;
        }
        return ERROR_SUCCESS;
    }
    if (het->dwIndexSize == 0 || het->dwIndexSize > 32 ||
        het->dwIndexSize > het->dwIndexSizeTotal ||
        static_cast<uint64_t>(het->dwIndexSizeTotal) * het->dwTotalCount > 0xFFFFFFFFull) return ERROR_FILE_CORRUPT;
    try {
        std::unordered_set<DWORD> seen;
        for (DWORD i = 0; i < het->dwTotalCount; ++i) {
            if (het->pNameHashes[i] == HET_ENTRY_FREE) continue;
            DWORD block = 0;
            GetMPQBits(het->pBetIndexes, het->dwIndexSizeTotal * i, het->dwIndexSize, &block, sizeof(DWORD));
            if (block >= mpq->dwFileTableSize || !(mpq->pFileTable[block].dwFlags & MPQ_FILE_EXISTS)) continue;
            if (!seen.insert(block).second) return ERROR_NOT_SUPPORTED;
        }
    } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
    return ERROR_SUCCESS;
}
// Invalidating StormLib's internal files deletes their block entry. If a
// protected hash table shares that block with another name/locale, even an
// unrelated edit would silently make the other resource unreadable.
static DWORD CheckInternalAliases(HANDLE archive) {
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwFlags & MPQ_FLAG_HASH_TABLE_CUT) return ERROR_NOT_SUPPORTED;
    DWORD hetSafety = CheckHetAliases(mpq);
    if (hetSafety) return hetSafety;
    if (!mpq->pHashTable) return ERROR_SUCCESS;
    const char* names[] = { LISTFILE_NAME, ATTRIBUTES_NAME, SIGNATURE_NAME };
    DWORD hashesA[3], hashesB[3];
    for (size_t i = 0; i < 3; ++i) {
        hashesA[i] = mpq->pfnHashString(names[i], MPQ_HASH_NAME_A);
        hashesB[i] = mpq->pfnHashString(names[i], MPQ_HASH_NAME_B);
    }
    try {
        std::unordered_set<DWORD> internalBlocks, seen;
        for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
            const auto& hash = mpq->pHashTable[i]; DWORD block = MPQ_BLOCK_INDEX(&hash);
            if (block >= mpq->dwFileTableSize) continue;
            for (size_t n = 0; n < 3; ++n)
                if (hash.dwHashCheck1 == hashesA[n] && hash.dwHashCheck2 == hashesB[n]) internalBlocks.insert(block);
        }
        if (internalBlocks.empty()) return ERROR_SUCCESS;
        for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
            DWORD block = MPQ_BLOCK_INDEX(mpq->pHashTable + i);
            if (internalBlocks.count(block) && !seen.insert(block).second) return ERROR_NOT_SUPPORTED;
        }
    } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
    return ERROR_SUCCESS;
}
// Replacing or re-keying a shared block changes every hash that references it.
// Match each mutator's lookup: named writes use an exact locale (new locales are
// independent additions); rename/delete/pseudo writes use base-file resolution.
static DWORD CheckTargetAliases(HANDLE archive, const char* name, DWORD locale, bool exactWrite = false) {
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    DWORD hetSafety = CheckHetAliases(mpq);
    if (hetSafety) return hetSafety;
    TFileEntry* entry = nullptr;
    if (exactWrite && !IsPseudoFileName(name, nullptr)) {
        LCID effectiveLocale = mpq->pHeader->wFormatVersion >= MPQ_FORMAT_VERSION_3 ? 0 : locale;
        entry = GetFileEntryExact(mpq, name, effectiveLocale);
        if (!entry) return ERROR_SUCCESS; // No existing block will be replaced.
    } else {
        SFileSetLocale(locale);
        HANDLE file = nullptr;
        if (!SFileOpenFileEx(archive, name, SFILE_OPEN_BASE_FILE, &file)) return Error(false);
        entry = static_cast<TMPQFile*>(file)->pFileEntry;
        SFileCloseFile(file);
    }
    if (mpq->pHashTable) {
        const DWORD block = static_cast<DWORD>(entry - mpq->pFileTable);
        DWORD references = 0;
        for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i)
            if (MPQ_BLOCK_INDEX(mpq->pHashTable + i) == block && ++references > 1) return ERROR_NOT_SUPPORTED;
    }
    return ERROR_SUCCESS;
}
bool IsBlockAliased(TMPQArchive* mpq, DWORD block) {
    if (!mpq || !mpq->pHashTable || !mpq->pHeader) return false;
    DWORD count = mpq->pHeader->dwHashTableSize;
    if (mpq->dwFlags & MPQ_FLAG_HASH_TABLE_CUT)
        count = (std::min)(count, mpq->dwRealHashTableSize / static_cast<DWORD>(sizeof(TMPQHash)));
    DWORD refs = 0;
    for (DWORD i = 0; i < count; ++i) {
        if (MPQ_BLOCK_INDEX(mpq->pHashTable + i) == block && ++refs > 1)
            return true;
    }
    return false;
}
using EntryCallback = void(__cdecl*)(const char*, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
API MpqOpen(const wchar_t* path, DWORD flags, HANDLE* archive) {
    ScopedLocaleGuard localeGuard(0);
    DWORD err = Error(SFileOpenArchive(path, 0, flags | ((flags & MPQ_OPEN_READ_ONLY) ? MPQ_OPEN_NO_ATTRIBUTES : 0), archive));
    if (err == ERROR_SUCCESS && archive) {
        if (auto* mpq = IsValidMpqHandle(*archive)) {
            for (const char* internalName : { LISTFILE_NAME, ATTRIBUTES_NAME, SIGNATURE_NAME }) {
                TFileEntry* fe = GetFileEntryLocale(mpq, internalName, LANG_NEUTRAL);
                if (!fe || !(fe->dwFlags & MPQ_FILE_EXISTS)) continue;
                const DWORD block = static_cast<DWORD>(fe - mpq->pFileTable);
                if (IsBlockAliased(mpq, block)) {
                    if (fe->szFileName != nullptr && IsInternalMpqFileName(fe->szFileName)) {
                        STORM_FREE(fe->szFileName);
                        fe->szFileName = nullptr;
                    }
                } else if ((flags & MPQ_OPEN_NO_LISTFILE) == 0 && fe->szFileName == nullptr) {
                    AllocateFileName(mpq, fe, internalName);
                }
            }
        }
    }
    return err;
}
API MpqClose(HANDLE archive) { ScopedLocaleGuard localeGuard(0); return Error(SFileCloseArchive(archive)); }
API MpqFlush(HANDLE archive) {
    ScopedLocaleGuard localeGuard(0);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if ((mpq->dwFlags & MPQ_FLAG_CHANGED) && mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    return Error(SFileFlushArchive(archive));
}
API MpqCreate(const wchar_t* path, DWORD version, DWORD count, DWORD sectorSize, HANDLE* archive) {
    if (!path || !*path || !archive ||
        version > MPQ_FORMAT_VERSION_4 ||
        count < HASH_TABLE_SIZE_MIN || count > 0x00100000u ||
        sectorSize < 0x400u || sectorSize > 0x00400000u ||
        (sectorSize & (sectorSize - 1u)) != 0) {
        return ERROR_INVALID_PARAMETER;
    }
    ScopedLocaleGuard localeGuard(0);
    SFILE_CREATE_MPQ info{};
    info.cbSize = sizeof(info); info.dwMpqVersion = version;
    info.dwFileFlags1 = MPQ_FILE_DEFAULT_INTERNAL;
    info.dwSectorSize = sectorSize; info.dwMaxFileCount = count;
    return Error(SFileCreateArchive2(path, &info, archive));
}
API MpqList(HANDLE archive, EntryCallback callback) {
    if (!callback) return ERROR_INVALID_PARAMETER;
    ScopedLocaleGuard localeGuard(0);
    SFILE_FIND_DATA data{};
    HANDLE search = SFileFindFirstFile(archive, "*", &data, nullptr);
    if (!search || search == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_NO_MORE_FILES ? 0 : Error(false);
    do { callback(data.cFileName, data.dwFileSize, data.dwCompSize, data.dwFileFlags,
                  data.dwBlockIndex, data.dwHashIndex, data.lcLocale); }
    while (SFileFindNextFile(search, &data));
    DWORD iterErr = GetLastError();
    SFileFindClose(search);
    return iterErr == ERROR_NO_MORE_FILES ? 0 : (iterErr ? iterErr : ERROR_INVALID_DATA);
}
API MpqListFile(HANDLE archive, const wchar_t* path) {
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (!path) return ERROR_INVALID_PARAMETER;
    ScopedLocaleGuard localeGuard(0);
    if (mpq->pHetTable || !mpq->pHashTable) return SFileAddListFile(archive, path);
    try {
        std::ifstream input(path, std::ios::binary);
        if (!input) return ERROR_FILE_NOT_FOUND;
        // Upstream's list importer scans the complete hash table for every name.
        // Reverse-index once instead, preserving all locales and protected aliases.
        std::unordered_multimap<ULONGLONG, DWORD> index;
        DWORD count = mpq->pHeader->dwHashTableSize;
        if (mpq->dwFlags & MPQ_FLAG_HASH_TABLE_CUT) count = (std::min)(count, mpq->dwRealHashTableSize / static_cast<DWORD>(sizeof(TMPQHash)));
        for (DWORD i = 0; i < count; i++) {
            auto& hash = mpq->pHashTable[i]; DWORD block = MPQ_BLOCK_INDEX(&hash);
            if (block < mpq->dwFileTableSize && (mpq->pFileTable[block].dwFlags & MPQ_FILE_EXISTS))
                index.emplace((static_cast<ULONGLONG>(hash.dwHashCheck1) << 32) | hash.dwHashCheck2, block);
        }
        std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
            if (line.empty() || line.size() >= MAX_PATH || line.find('\0') != std::string::npos) continue;
            const bool isInternal = IsInternalMpqFileName(line.c_str());
            ULONGLONG key = (static_cast<ULONGLONG>(mpq->pfnHashString(line.c_str(), 0x100)) << 32) | mpq->pfnHashString(line.c_str(), 0x200);
            auto range = index.equal_range(key);
            for (auto item = range.first; item != range.second; ++item) {
                TFileEntry* fe = mpq->pFileTable + item->second;
                if (isInternal) {
                    if (IsBlockAliased(mpq, item->second)) continue;
                } else if (fe->szFileName != nullptr && IsInternalMpqFileName(fe->szFileName)) {
                    STORM_FREE(fe->szFileName);
                    fe->szFileName = nullptr;
                }
                AllocateFileName(mpq, fe, line.c_str());
            }
        }
        for (const char* internalName : { LISTFILE_NAME, SIGNATURE_NAME, ATTRIBUTES_NAME }) {
            ULONGLONG key = (static_cast<ULONGLONG>(mpq->pfnHashString(internalName, 0x100)) << 32) | mpq->pfnHashString(internalName, 0x200);
            auto range = index.equal_range(key);
            for (auto item = range.first; item != range.second; ++item) {
                if (IsBlockAliased(mpq, item->second)) continue;
                TFileEntry* fe = mpq->pFileTable + item->second;
                if (fe->szFileName == nullptr) {
                    AllocateFileName(mpq, fe, internalName);
                }
            }
        }
        return 0;
    } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
}
API MpqRead(HANDLE archive, const char* name, DWORD locale, BYTE* buffer, DWORD capacity, DWORD* length) {
    if (!length || !name || (!buffer && capacity > 0)) return ERROR_INVALID_PARAMETER;
    ScopedLocaleGuard localeGuard(locale);
    HANDLE file = nullptr;
    if (!SFileOpenFileEx(archive, name, SFILE_OPEN_FROM_MPQ, &file)) return Error(false);
    auto* opened = static_cast<TMPQFile*>(file);
    // Upstream's single-unit reader decrypts with key zero when a pseudo name
    // cannot resolve the key. Refuse that ciphertext instead of reporting it as
    // a successful plaintext read and permanently skipping it during analysis.
    if ((opened->pFileEntry->dwFlags & (MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED)) == (MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED) &&
        opened->pFileEntry->dwFileSize && !opened->dwFileKey && IsPseudoFileName(name, nullptr)) {
        SFileCloseFile(file); return ERROR_UNKNOWN_FILE_KEY;
    }
    DWORD high = 0; DWORD size = SFileGetFileSize(file, &high);
    if (size == SFILE_INVALID_SIZE) {
        DWORD err = Error(false);
        SFileCloseFile(file);
        return err;
    }
    if (high != 0) {
        SFileCloseFile(file);
        return ERROR_FILE_TOO_LARGE;
    }
    *length = size;
    DWORD error = size > capacity ? ERROR_INSUFFICIENT_BUFFER : 0;
    if (!error && buffer) {
        DWORD read = 0;
        const bool readOk = SFileReadFile(file, buffer, size, &read, nullptr) != FALSE;
        if (!readOk || read != size) error = readOk ? ERROR_FILE_CORRUPT : Error(false);
    }
    SFileCloseFile(file);
    return error;
}
API MpqExtract(HANDLE archive, const char* name, DWORD locale, const wchar_t* path) {
    if (!name || !*name || !path || !*path) return ERROR_INVALID_PARAMETER;
    ScopedLocaleGuard localeGuard(locale);
    HANDLE file = nullptr;
    if (!SFileOpenFileEx(archive, name, SFILE_OPEN_FROM_MPQ, &file)) return Error(false);
    auto* opened = static_cast<TMPQFile*>(file);
    if ((opened->pFileEntry->dwFlags & (MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED)) == (MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED) &&
        opened->pFileEntry->dwFileSize && !opened->dwFileKey && IsPseudoFileName(name, nullptr)) {
        SFileCloseFile(file);
        return ERROR_UNKNOWN_FILE_KEY;
    }
    DWORD high = 0;
    DWORD remaining = SFileGetFileSize(file, &high);
    if (remaining == SFILE_INVALID_SIZE) {
        DWORD err = Error(false);
        SFileCloseFile(file);
        return err;
    }
    if (high != 0) {
        SFileCloseFile(file);
        return ERROR_FILE_TOO_LARGE;
    }
    HANDLE out = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) {
        DWORD err = Error(false);
        SFileCloseFile(file);
        return err;
    }
    BYTE chunk[65536];
    DWORD error = ERROR_SUCCESS;
    while (remaining > 0) {
        const DWORD toRead = remaining < sizeof(chunk) ? remaining : static_cast<DWORD>(sizeof(chunk));
        DWORD got = 0;
        const bool readOk = SFileReadFile(file, chunk, toRead, &got, nullptr);
        if (!readOk || got != toRead) {
            error = readOk ? ERROR_FILE_CORRUPT : Error(false);
            break;
        }
        DWORD written = 0;
        if (!WriteFile(out, chunk, got, &written, nullptr) || written != got) {
            error = Error(false);
            break;
        }
        remaining -= got;
    }
    CloseHandle(out);
    SFileCloseFile(file);
    if (error != ERROR_SUCCESS) {
        DeleteFileW(path);
    }
    return error;
}
API MpqWrite(HANDLE archive, const char* name, DWORD locale, const wchar_t* path, DWORD force) {
    if (!name || !*name || !path || !*path) return ERROR_INVALID_PARAMETER;
    if (IsInternalMpqFileName(name)) return ERROR_INTERNAL_FILE;
    ScopedLocaleGuard localeGuard(locale);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    DWORD fileIndex = 0;
    if (IsPseudoFileName(name, &fileIndex) && fileIndex < mpq->dwFileTableSize &&
        IsInternalMpqEntry(mpq, mpq->pFileTable + fileIndex)) {
        return ERROR_INTERNAL_FILE;
    }
    DWORD safety = CheckInternalAliases(archive);
    if (!safety) safety = CheckTargetAliases(archive, name, locale, true);
    if (safety) return safety;
    SFileSetLocale(locale);
    // Forced edits are only used on a transaction copy. StormLib marks malformed
    // archives read-only; bypass that policy explicitly, keeping all table bounds.
    DWORD flags = mpq->dwFlags;
    if (force) mpq->dwFlags &= ~MPQ_FLAG_READ_ONLY;
    DWORD result = IsPseudoFileName(name, nullptr) ? ReplaceEntry(archive, name, locale, path)
        : Error(SFileAddFileEx(archive, path, name, MPQ_FILE_COMPRESS | MPQ_FILE_REPLACEEXISTING, MPQ_COMPRESSION_ZLIB, MPQ_COMPRESSION_ZLIB));
    if (force && result) mpq->dwFlags |= flags & MPQ_FLAG_READ_ONLY;
    return result;
}
API MpqRecompress(HANDLE archive, const char* name, DWORD locale, const wchar_t* path) {
    if (!name || !*name || !path || !*path) return ERROR_INVALID_PARAMETER;
    if (IsInternalMpqFileName(name)) return ERROR_INTERNAL_FILE;
    ScopedLocaleGuard localeGuard(locale);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    DWORD fileIndex = 0;
    if (IsPseudoFileName(name, &fileIndex) && fileIndex < mpq->dwFileTableSize &&
        IsInternalMpqEntry(mpq, mpq->pFileTable + fileIndex)) {
        return ERROR_INTERNAL_FILE;
    }
    DWORD safety = CheckInternalAliases(archive);
    if (!safety) safety = CheckTargetAliases(archive, name, locale);
    return safety ? safety : ReplaceEntry(archive, name, locale, path);
}
API MpqWritable(HANDLE archive) {
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    mpq->dwFlags &= ~MPQ_FLAG_READ_ONLY; return 0;
}
API MpqRemove(HANDLE archive, const char* name, DWORD locale) {
    if (!name || !*name) return ERROR_INVALID_PARAMETER;
    if (IsInternalMpqFileName(name)) return ERROR_INTERNAL_FILE;
    ScopedLocaleGuard localeGuard(locale);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    DWORD fileIndex = 0;
    if (IsPseudoFileName(name, &fileIndex) && fileIndex < mpq->dwFileTableSize &&
        IsInternalMpqEntry(mpq, mpq->pFileTable + fileIndex)) {
        return ERROR_INTERNAL_FILE;
    }
    DWORD safety = CheckInternalAliases(archive);
    if (!safety) safety = CheckTargetAliases(archive, name, locale);
    if (safety) return safety;
    SFileSetLocale(locale);
    return Error(SFileRemoveFile(archive, name, SFILE_OPEN_FROM_MPQ));
}
API MpqRename(HANDLE archive, const char* oldName, const char* newName, DWORD locale) {
    if (!oldName || !*oldName || !newName || !*newName) return ERROR_INVALID_PARAMETER;
    if (IsPseudoFileName(oldName, nullptr) || IsPseudoFileName(newName, nullptr)) return ERROR_INVALID_PARAMETER;
    ScopedLocaleGuard localeGuard(locale);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    DWORD safety = CheckInternalAliases(archive);
    if (!safety) safety = CheckTargetAliases(archive, oldName, locale);
    if (safety) return safety;
    SFileSetLocale(locale); return Error(SFileRenameFile(archive, oldName, newName));
}
API MpqCompact(HANDLE archive) {
    // The upstream compactor uses a MAX_PATH buffer for its sibling .tmp file.
    // Reject paths that it would truncate rather than opening an unintended file.
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq || !mpq->pStream) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    if (mpq->dwFlags & MPQ_FLAG_READ_ONLY) return ERROR_ACCESS_DENIED;
    if (mpq->dwFileCount != 0) return ERROR_ACCESS_DENIED;
    const auto* fileName = FileStream_GetFileName(mpq->pStream);
    if (!fileName || wcslen(fileName) > MAX_PATH - 5) return ERROR_FILENAME_EXCED_RANGE;
    DWORD hetSafety = CheckHetAliases(mpq);
    if (hetSafety) return hetSafety;
    if (mpq->pHashTable) {
        if (mpq->dwFlags & MPQ_FLAG_HASH_TABLE_CUT) return ERROR_NOT_SUPPORTED;
        try {
            std::unordered_map<DWORD, ULONGLONG> encryptedNameHashes;
            for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
                const auto& hash = mpq->pHashTable[i];
                DWORD block = MPQ_BLOCK_INDEX(&hash);
                if (block >= mpq->dwFileTableSize) continue;
                const auto& entry = mpq->pFileTable[block];
                if (!(entry.dwFlags & MPQ_FILE_EXISTS) || !(entry.dwFlags & MPQ_FILE_ENCRYPTED)) continue;
                ULONGLONG namePair = (static_cast<ULONGLONG>(hash.dwHashCheck1) << 32) | hash.dwHashCheck2;
                auto [it, inserted] = encryptedNameHashes.emplace(block, namePair);
                if (!inserted && it->second != namePair) return ERROR_NOT_SUPPORTED;
            }
        } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
    }
    ScopedLocaleGuard localeGuard(0);
    if (mpq->dwFileFlags2 != 0 &&
        (mpq->dwFlags & (MPQ_FLAG_ATTRIBUTES_NONE | MPQ_FLAG_ATTRIBUTES_NEW)) == 0 &&
        GetFileEntryLocale(mpq, ATTRIBUTES_NAME, LANG_NEUTRAL) != nullptr) {
        DWORD attrSafety = CheckTargetAliases(archive, ATTRIBUTES_NAME, LANG_NEUTRAL);
        if (attrSafety != ERROR_SUCCESS) return attrSafety;
    }
    if (mpq->dwFileFlags3 != 0 &&
        (mpq->dwFlags & (MPQ_FLAG_SIGNATURE_NONE | MPQ_FLAG_SIGNATURE_NEW)) == 0 &&
        GetFileEntryLocale(mpq, SIGNATURE_NAME, LANG_NEUTRAL) != nullptr) {
        DWORD sigSafety = CheckTargetAliases(archive, SIGNATURE_NAME, LANG_NEUTRAL);
        if (sigSafety != ERROR_SUCCESS) return sigSafety;
    }
    DWORD err = Error(SFileCompactArchive(archive, nullptr, false));
    if (err != ERROR_SUCCESS) return err;
    DWORD liveCount = 0;
    DWORD lastLivePlusOne = 0;
    for (DWORD i = 0; i < mpq->dwFileTableSize; ++i) {
        if (mpq->pFileTable[i].dwFlags & MPQ_FILE_EXISTS) {
            ++liveCount;
            lastLivePlusOne = i + 1;
        }
    }
    const bool tableWillCompact = (liveCount != lastLivePlusOne) ||
                                  (mpq->pHeader != nullptr && mpq->pHeader->dwBlockTableSize != liveCount);
    if (tableWillCompact && mpq->dwFileFlags2 != 0 &&
        (mpq->dwFlags & (MPQ_FLAG_ATTRIBUTES_NONE | MPQ_FLAG_ATTRIBUTES_NEW)) == 0) {
        mpq->dwFileFlags2 = InvalidateInternalFile(mpq, ATTRIBUTES_NAME, MPQ_FLAG_ATTRIBUTES_NONE, MPQ_FLAG_ATTRIBUTES_NEW);
    }
    if (mpq->dwFileFlags3 != 0 &&
        (mpq->dwFlags & (MPQ_FLAG_SIGNATURE_NONE | MPQ_FLAG_SIGNATURE_NEW)) == 0) {
        TFileEntry* sigFe = GetFileEntryLocale(mpq, SIGNATURE_NAME, LANG_NEUTRAL);
        if (!sigFe || !(sigFe->dwFlags & MPQ_FILE_EXISTS) ||
            sigFe->dwFlags != MPQ_FILE_EXISTS ||
            sigFe->dwFileSize != MPQ_SIGNATURE_FILE_SIZE ||
            sigFe->dwCmpSize != MPQ_SIGNATURE_FILE_SIZE) {
            mpq->dwFileFlags3 = InvalidateInternalFile(mpq, SIGNATURE_NAME, MPQ_FLAG_SIGNATURE_NONE, MPQ_FLAG_SIGNATURE_NEW) ? MPQ_FILE_EXISTS : 0;
        }
    }
    return ERROR_SUCCESS;
}
API MpqMaxFiles(HANDLE archive, DWORD count) {
    ScopedLocaleGuard localeGuard(0);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    if (mpq->dwFlags & MPQ_FLAG_READ_ONLY) return ERROR_ACCESS_DENIED;
    if (count < HASH_TABLE_SIZE_MIN || count > 0x00100000u) return ERROR_INVALID_PARAMETER;
    if (!mpq->pHashTable) return ERROR_NOT_SUPPORTED;
    DWORD targetSize = count - 1u;
    targetSize |= targetSize >> 1;
    targetSize |= targetSize >> 2;
    targetSize |= targetSize >> 4;
    targetSize |= targetSize >> 8;
    targetSize |= targetSize >> 16;
    targetSize += 1u;
    // Upstream also rebuilds for an unchanged capacity. That must be a no-op,
    // otherwise merely confirming the current value can collapse aliases.
    if (targetSize == mpq->dwMaxFileCount && targetSize == mpq->pHeader->dwHashTableSize) return ERROR_SUCCESS;
    if (targetSize < mpq->dwFileTableSize || targetSize < mpq->pHeader->dwHashTableSize || targetSize < mpq->dwMaxFileCount) {
        return ERROR_DISK_FULL;
    }
    DWORD hetSafety = CheckHetAliases(mpq);
    if (hetSafety) return hetSafety;
    {
        // RebuildFileTable remembers only one name per block. Rehashing aliases
        // (including locale aliases) would silently collapse valid mappings.
        if (mpq->dwFlags & MPQ_FLAG_HASH_TABLE_CUT) return ERROR_NOT_SUPPORTED;
        std::unordered_set<DWORD> seen;
        try {
            for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
                DWORD block = MPQ_BLOCK_INDEX(mpq->pHashTable + i);
                if (block >= mpq->dwFileTableSize || !(mpq->pFileTable[block].dwFlags & MPQ_FILE_EXISTS)) continue;
                if (!seen.insert(block).second) return ERROR_NOT_SUPPORTED;
            }
        } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
    }
    return Error(SFileSetMaxFileCount(archive, count));
}
API MpqAttributes(HANDLE archive) {
    ScopedLocaleGuard localeGuard(0);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    if (mpq->dwFlags & MPQ_FLAG_READ_ONLY) return ERROR_ACCESS_DENIED;
    DWORD safety = CheckInternalAliases(archive);
    if (safety) return safety;
    if (!mpq->dwFileFlags2) {
        DWORD listHashIdx = HASH_ENTRY_FREE, attrHashIdx = HASH_ENTRY_FREE, sigHashIdx = HASH_ENTRY_FREE;
        const TFileEntry* listEntry = mpq->dwFileFlags1 ? GetFileEntryLocale(mpq, LISTFILE_NAME, LANG_NEUTRAL, &listHashIdx) : nullptr;
        if (listEntry && !(listEntry->dwFlags & MPQ_FILE_EXISTS)) {
            listEntry = GetFileEntryExact(mpq, LISTFILE_NAME, LANG_NEUTRAL, &listHashIdx);
        }
        const TFileEntry* attrEntry = GetFileEntryExact(mpq, ATTRIBUTES_NAME, LANG_NEUTRAL, &attrHashIdx);
        const TFileEntry* sigEntry = mpq->dwFileFlags3 ? GetFileEntryLocale(mpq, SIGNATURE_NAME, LANG_NEUTRAL, &sigHashIdx) : nullptr;
        if (sigEntry && !(sigEntry->dwFlags & MPQ_FILE_EXISTS)) {
            sigEntry = GetFileEntryExact(mpq, SIGNATURE_NAME, LANG_NEUTRAL, &sigHashIdx);
        }
        auto isReusableInternalEntry = [&](const TFileEntry& entry) noexcept -> bool {
            return &entry == listEntry || &entry == attrEntry || &entry == sigEntry;
        };
        std::vector<BYTE> hashReferenced;
        if (mpq->pHashTable && mpq->dwFileTableSize != 0) {
            try {
                hashReferenced.assign(mpq->dwFileTableSize, 0);
            } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
            for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
                const DWORD block = MPQ_BLOCK_INDEX(mpq->pHashTable + i);
                if (block < mpq->dwFileTableSize) hashReferenced[block] = 1;
            }
        }
        DWORD occupiedOtherSlots = 0;
        for (DWORD i = 0; i < mpq->dwFileTableSize; ++i) {
            const auto& entry = mpq->pFileTable[i];
            const bool referenced = !hashReferenced.empty() && hashReferenced[i] != 0;
            if (!(entry.dwFlags & MPQ_FILE_EXISTS) && !referenced) continue;
            if (isReusableInternalEntry(entry)) continue;
            ++occupiedOtherSlots;
        }
        const DWORD internalCount = (mpq->dwFileFlags1 ? 1u : 0u) + 1u + (mpq->dwFileFlags3 ? 1u : 0u);
        const ULONGLONG requiredSlots = static_cast<ULONGLONG>(occupiedOtherSlots) + internalCount;
        if (requiredSlots > mpq->dwFileTableSize) {
            return ERROR_DISK_FULL;
        }
        if (mpq->pHashTable) {
            DWORD nonReusableHash = 0;
            for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
                const TMPQHash& h = mpq->pHashTable[i];
                if (h.dwBlockIndex == HASH_ENTRY_FREE || h.dwBlockIndex == HASH_ENTRY_DELETED) continue;
                if (i == listHashIdx || i == attrHashIdx || i == sigHashIdx) continue;
                ++nonReusableHash;
            }
            if (static_cast<ULONGLONG>(nonReusableHash) + internalCount > mpq->pHeader->dwHashTableSize) {
                return ERROR_DISK_FULL;
            }
        }
    }
    // Phase 1 (read-only): validate all non-internal entries and compute CRC32/MD5
    // in memory before calling SFileSetAttributes / InvalidateInternalFiles, so any
    // failure leaves existing (listfile)/(attributes)/(signature) entries and flags intact.
    struct ComputedAttr {
        DWORD blockIndex;
        DWORD crc32Value;
        BYTE md5[MD5_DIGEST_SIZE];
    };
    std::vector<ComputedAttr> computed;
    SFILE_FIND_DATA data{};
    HANDLE search = SFileFindFirstFile(archive, "*", &data, nullptr);
    if (!search || search == INVALID_HANDLE_VALUE) {
        DWORD firstErr = GetLastError();
        if (firstErr != ERROR_NO_MORE_FILES) {
            return firstErr ? firstErr : ERROR_INVALID_DATA;
        }
    } else {
        BYTE buffer[0x1000];
        do {
            if (!IsInternalMpqFileName(data.cFileName)) {
                SFileSetLocale(data.lcLocale);
                if ((data.dwFileFlags & (MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED)) == (MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED) &&
                    data.dwFileSize && IsPseudoFileName(data.cFileName, nullptr)) {
                    HANDLE probe = nullptr;
                    if (!SFileOpenFileEx(archive, data.cFileName, SFILE_OPEN_FROM_MPQ, &probe)) {
                        DWORD error = Error(false); SFileFindClose(search); return error;
                    }
                    bool unresolved = !static_cast<TMPQFile*>(probe)->dwFileKey;
                    SFileCloseFile(probe);
                    if (unresolved) {
                        SFileFindClose(search);
                        return ERROR_UNKNOWN_FILE_KEY;
                    }
                }
                HANDLE hFile = nullptr;
                if (!SFileOpenFileEx(archive, data.cFileName, SFILE_OPEN_BASE_FILE, &hFile)) {
                    DWORD error = Error(false); SFileFindClose(search); return error;
                }
                auto* hf = static_cast<TMPQFile*>(hFile);
                if (!hf->pFileEntry || hf->pFileEntry < mpq->pFileTable ||
                    hf->pFileEntry >= mpq->pFileTable + mpq->dwFileTableSize) {
                    SFileCloseFile(hFile);
                    SFileFindClose(search);
                    return ERROR_FILE_CORRUPT;
                }
                DWORD remaining = hf->pFileEntry->dwFileSize;
                hash_state md5Ctx;
                md5_init(&md5Ctx);
                DWORD fileCrc = crc32(0, Z_NULL, 0);
                while (remaining != 0) {
                    DWORD expected = (remaining < sizeof(buffer)) ? remaining : static_cast<DWORD>(sizeof(buffer));
                    DWORD bytesRead = 0;
                    bool readOk = SFileReadFile(hFile, buffer, expected, &bytesRead, nullptr);
                    if (!readOk || bytesRead != expected) {
                        DWORD error = readOk ? ERROR_FILE_CORRUPT : Error(false);
                        SFileCloseFile(hFile);
                        SFileFindClose(search);
                        return error;
                    }
                    fileCrc = crc32(fileCrc, buffer, bytesRead);
                    md5_process(&md5Ctx, buffer, bytesRead);
                    remaining -= bytesRead;
                }
                ComputedAttr attr{};
                attr.blockIndex = static_cast<DWORD>(hf->pFileEntry - mpq->pFileTable);
                attr.crc32Value = fileCrc;
                md5_done(&md5Ctx, attr.md5);
                SFileCloseFile(hFile);
                try {
                    computed.push_back(attr);
                } catch (...) {
                    SFileFindClose(search);
                    return ERROR_NOT_ENOUGH_MEMORY;
                }
            }
        } while (SFileFindNextFile(search, &data));
        DWORD iterErr = GetLastError();
        SFileFindClose(search);
        if (iterErr != ERROR_NO_MORE_FILES) {
            return iterErr ? iterErr : ERROR_INVALID_DATA;
        }
    }

    // Phase 2 (no-fail commit): now invalidate internal files and apply computed attributes.
    if (!SFileSetAttributes(archive, MPQ_ATTRIBUTE_CRC32 | MPQ_ATTRIBUTE_FILETIME | MPQ_ATTRIBUTE_MD5)) return Error(false);
    if (!mpq->dwFileFlags2) {
        // SFileSetAttributes updates existing metadata; reserve its internal
        // entry explicitly when adding attributes to an archive that lacks it.
        mpq->dwFileFlags2 = MPQ_FILE_DEFAULT_INTERNAL;
        mpq->dwFlags &= ~MPQ_FLAG_ATTRIBUTES_NONE;
        mpq->dwFlags |= MPQ_FLAG_ATTRIBUTES_NEW | MPQ_FLAG_CHANGED;
        mpq->dwReservedFiles++;
    }
    for (const auto& attr : computed) {
        if (attr.blockIndex < mpq->dwFileTableSize) {
            TFileEntry& entry = mpq->pFileTable[attr.blockIndex];
            entry.dwCrc32 = attr.crc32Value;
            memcpy(entry.md5, attr.md5, MD5_DIGEST_SIZE);
        }
    }
    return 0;
}
API MpqSign(HANDLE archive) {
    ScopedLocaleGuard localeGuard(0);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    if (mpq->dwSubType != MPQ_SUBTYPE_MPQ) return ERROR_NOT_SUPPORTED;
    if (mpq->dwFlags & (MPQ_FLAG_READ_ONLY | MPQ_FLAG_MALFORMED)) return ERROR_ACCESS_DENIED;
    if (mpq->pHeader->dwRawChunkSize != 0) return ERROR_NOT_SUPPORTED;
    DWORD hetSafety = CheckHetAliases(mpq);
    if (hetSafety) return hetSafety;
    if (mpq->dwFileFlags3 && (mpq->dwFlags & MPQ_FLAG_SIGNATURE_NEW)) {
        mpq->dwFileFlags3 = MPQ_FILE_EXISTS;
        return ERROR_SUCCESS;
    }

    TMPQFile* hfSig = nullptr;
    DWORD danglingSigHash = HASH_ENTRY_FREE;
    TFileEntry* danglingSigEntry = nullptr;
    if (mpq->dwFileFlags3) {
        DWORD sigSafety = CheckTargetAliases(archive, SIGNATURE_NAME, 0);
        if (sigSafety) return sigSafety;
        SFileOpenFileEx(archive, SIGNATURE_NAME, SFILE_OPEN_BASE_FILE, reinterpret_cast<HANDLE*>(&hfSig));
    }
    if (!hfSig) {
        DWORD exactHash = HASH_ENTRY_FREE;
        TFileEntry* exactEntry = GetFileEntryExact(mpq, SIGNATURE_NAME, LANG_NEUTRAL, &exactHash);
        if (exactEntry && !(exactEntry->dwFlags & MPQ_FILE_EXISTS)) {
            if (mpq->pHashTable) {
                const DWORD sigBlock = static_cast<DWORD>(exactEntry - mpq->pFileTable);
                DWORD refs = 0;
                for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
                    if (MPQ_BLOCK_INDEX(mpq->pHashTable + i) == sigBlock && ++refs > 1) {
                        return ERROR_NOT_SUPPORTED;
                    }
                }
            }
            danglingSigEntry = exactEntry;
            danglingSigHash = exactHash;
        }
    }

    TMPQFile* hfAttr = nullptr;
    if (mpq->dwFileFlags2 && (mpq->dwFlags & (MPQ_FLAG_ATTRIBUTES_NONE | MPQ_FLAG_ATTRIBUTES_NEW)) == 0) {
        DWORD attrSafety = CheckTargetAliases(archive, ATTRIBUTES_NAME, 0);
        if (attrSafety != ERROR_SUCCESS) {
            if (hfSig) FreeFileHandle(hfSig);
            return attrSafety;
        }
        SFileOpenFileEx(archive, ATTRIBUTES_NAME, SFILE_OPEN_BASE_FILE, reinterpret_cast<HANDLE*>(&hfAttr));
        if (hfAttr && hfSig && hfAttr->pFileEntry == hfSig->pFileEntry) {
            FreeFileHandle(hfAttr);
            FreeFileHandle(hfSig);
            return ERROR_NOT_SUPPORTED;
        }
    }

    const TFileEntry* sigEntry = hfSig ? hfSig->pFileEntry : nullptr;
    const TFileEntry* attrEntry = hfAttr ? hfAttr->pFileEntry : nullptr;
    const ULONGLONG reservedAfter = static_cast<ULONGLONG>(mpq->dwReservedFiles) + (attrEntry ? 1u : 0u) + 1u;

    DWORD pendingListHash = HASH_ENTRY_FREE, pendingAttrHash = HASH_ENTRY_FREE;
    if (mpq->pHashTable) {
        if (mpq->dwFlags & MPQ_FLAG_LISTFILE_NEW) {
            DWORD hIdx = HASH_ENTRY_FREE;
            TFileEntry* e = GetFileEntryExact(mpq, LISTFILE_NAME, LANG_NEUTRAL, &hIdx);
            if (e && !(e->dwFlags & MPQ_FILE_EXISTS)) {
                const DWORD blk = static_cast<DWORD>(e - mpq->pFileTable);
                DWORD refs = 0;
                for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i)
                    if (MPQ_BLOCK_INDEX(mpq->pHashTable + i) == blk) ++refs;
                if (refs == 1) pendingListHash = hIdx;
            }
        }
        if (mpq->dwFlags & MPQ_FLAG_ATTRIBUTES_NEW) {
            DWORD hIdx = HASH_ENTRY_FREE;
            TFileEntry* e = GetFileEntryExact(mpq, ATTRIBUTES_NAME, LANG_NEUTRAL, &hIdx);
            if (e && !(e->dwFlags & MPQ_FILE_EXISTS)) {
                const DWORD blk = static_cast<DWORD>(e - mpq->pFileTable);
                DWORD refs = 0;
                for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i)
                    if (MPQ_BLOCK_INDEX(mpq->pHashTable + i) == blk) ++refs;
                if (refs == 1) pendingAttrHash = hIdx;
            }
        }
    }

    std::vector<DWORD> remainingHashRefs;
    if (mpq->pHashTable && mpq->dwFileTableSize != 0) {
        try {
            remainingHashRefs.assign(mpq->dwFileTableSize, 0);
        } catch (...) {
            if (hfAttr) FreeFileHandle(hfAttr);
            if (hfSig) FreeFileHandle(hfSig);
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
            if ((hfSig && i == hfSig->dwHashIndex) ||
                (danglingSigEntry && i == danglingSigHash) ||
                (hfAttr && i == hfAttr->dwHashIndex) ||
                i == pendingListHash || i == pendingAttrHash) {
                continue;
            }
            const DWORD block = MPQ_BLOCK_INDEX(mpq->pHashTable + i);
            if (block < mpq->dwFileTableSize) ++remainingHashRefs[block];
        }
    }

    DWORD occupiedAfterDelete = 0;
    for (DWORD i = 0; i < mpq->dwFileTableSize; ++i) {
        const TFileEntry* e = &mpq->pFileTable[i];
        const bool live = (e->dwFlags & MPQ_FILE_EXISTS) && e != sigEntry && e != attrEntry;
        const bool referenced = !remainingHashRefs.empty() && remainingHashRefs[i] > 0;
        if (live || referenced) {
            ++occupiedAfterDelete;
        }
    }
    if (static_cast<ULONGLONG>(occupiedAfterDelete) + reservedAfter > mpq->dwFileTableSize) {
        if (hfAttr) FreeFileHandle(hfAttr);
        if (hfSig) FreeFileHandle(hfSig);
        return ERROR_DISK_FULL;
    }

    if (mpq->pHashTable) {
        DWORD freeHashAfterDelete = 0;
        for (DWORD i = 0; i < mpq->pHeader->dwHashTableSize; ++i) {
            const TMPQHash& h = mpq->pHashTable[i];
            if (h.dwBlockIndex == HASH_ENTRY_FREE || h.dwBlockIndex == HASH_ENTRY_DELETED ||
                (hfSig && i == hfSig->dwHashIndex) ||
                (danglingSigEntry && i == danglingSigHash) ||
                (hfAttr && i == hfAttr->dwHashIndex) ||
                i == pendingListHash || i == pendingAttrHash) {
                ++freeHashAfterDelete;
            }
        }
        if (freeHashAfterDelete < reservedAfter) {
            if (hfAttr) FreeFileHandle(hfAttr);
            if (hfSig) FreeFileHandle(hfSig);
            return ERROR_DISK_FULL;
        }
    }

    if (hfSig) {
        DWORD delErr = DeleteFileEntry(mpq, hfSig);
        FreeFileHandle(hfSig);
        hfSig = nullptr;
        if (delErr != ERROR_SUCCESS) {
            if (hfAttr) FreeFileHandle(hfAttr);
            return delErr;
        }
    }
    if (danglingSigEntry && mpq->pHashTable && danglingSigHash < mpq->pHeader->dwHashTableSize) {
        TMPQHash& dh = mpq->pHashTable[danglingSigHash];
        dh.dwHashCheck1 = 0xFFFFFFFF;
        dh.dwHashCheck2 = 0xFFFFFFFF;
        dh.Locale = 0xFFFF;
        dh.Platform = 0xFF;
        dh.Flags = 0xFF;
        dh.dwBlockIndex = HASH_ENTRY_DELETED;
        if (danglingSigEntry->szFileName != nullptr) {
            STORM_FREE(danglingSigEntry->szFileName);
            danglingSigEntry->szFileName = nullptr;
        }
    }
    if (mpq->dwFileFlags3) {
        mpq->dwFileFlags3 = 0;
        mpq->dwFlags &= ~MPQ_FLAG_SIGNATURE_NONE;
    }
    if (hfAttr) {
        if (DeleteFileEntry(mpq, hfAttr) == ERROR_SUCCESS) {
            mpq->dwFlags |= MPQ_FLAG_ATTRIBUTES_NEW;
            mpq->dwReservedFiles++;
        }
        FreeFileHandle(hfAttr);
        hfAttr = nullptr;
    }

    return Error(SFileSignArchive(archive, SIGNATURE_TYPE_WEAK));
}
API MpqVerify(HANDLE archive) { ScopedLocaleGuard localeGuard(0); return SFileVerifyArchive(archive); }
API MpqInfo(HANDLE archive, DWORD kind, BYTE* buffer, DWORD size, DWORD* needed) {
    ScopedLocaleGuard localeGuard(0);
    auto* mpq = IsValidMpqHandle(archive);
    if (!mpq) return ERROR_INVALID_HANDLE;
    const auto infoClass = static_cast<SFileInfoClass>(kind);
    if (infoClass == SFileMpqHetTable || infoClass == SFileMpqBetTable || infoClass >= SFileInfoPatchChain) {
        return ERROR_INVALID_PARAMETER;
    }
    if (infoClass == SFileMpqUserData && mpq->pUserData != nullptr &&
        mpq->pUserData->dwHeaderOffs < sizeof(TMPQUserData)) {
        return ERROR_FILE_CORRUPT;
    }
    if (mpq->pHeader != nullptr) {
        if (infoClass == SFileMpqHetHeader && mpq->pHeader->HetTableSize64 > 0x04000000ULL) return ERROR_FILE_CORRUPT;
        if (infoClass == SFileMpqBetHeader && mpq->pHeader->BetTableSize64 > 0x04000000ULL) return ERROR_FILE_CORRUPT;
        if (infoClass == SFileMpqHashTable && mpq->pHeader->dwHashTableSize > 0x01000000U) return ERROR_FILE_CORRUPT;
        if (infoClass == SFileMpqBlockTable && mpq->pHeader->dwBlockTableSize > 0x01000000U) return ERROR_FILE_CORRUPT;
    }
    return Error(SFileGetFileInfo(archive, infoClass, buffer, size, needed));
}

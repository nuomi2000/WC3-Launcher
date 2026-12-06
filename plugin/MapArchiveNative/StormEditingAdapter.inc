// Included by plugin/StormLib/src/SFileAddFile.cpp. Keeps the original block
// and hash entries (including aliases) when replacing an archive entry, avoiding
// replacement by a hash of "File########.ext".
DWORD MapEditorReplaceEntry(TMPQArchive* ha, TFileEntry* entry, const wchar_t* path, DWORD oldKey)
{
    if (!IsValidMpqHandle(ha)) return ERROR_INVALID_HANDLE;
    if (!entry || !path || !*path) return ERROR_INVALID_PARAMETER;
    if (ha->dwFlags & MPQ_FLAG_READ_ONLY) return ERROR_ACCESS_DENIED;
    if ((entry->szFileName && IsInternalMpqFileName(entry->szFileName)) ||
        entry == GetFileEntryLocale(ha, LISTFILE_NAME, LANG_NEUTRAL) ||
        entry == GetFileEntryLocale(ha, ATTRIBUTES_NAME, LANG_NEUTRAL) ||
        entry == GetFileEntryLocale(ha, SIGNATURE_NAME, LANG_NEUTRAL)) {
        return ERROR_INTERNAL_FILE;
    }
    if (entry->dwFlags & MPQ_FILE_PATCH_FILE) return ERROR_NOT_SUPPORTED;

    HANDLE input = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input == INVALID_HANDLE_VALUE) return GetLastError();
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(input, &size) || size.QuadPart < 0 || size.QuadPart > 0xFFFFFFFFLL) {
        CloseHandle(input);
        return ERROR_FILE_TOO_LARGE;
    }

    const DWORD origEntryFlags = entry->dwFlags;
    DWORD flags = (origEntryFlags & (MPQ_FILE_ENCRYPTED | MPQ_FILE_KEY_V2 | MPQ_FILE_SINGLE_UNIT | MPQ_FILE_SECTOR_CRC)) | MPQ_FILE_COMPRESS;
    if (flags & MPQ_FILE_SINGLE_UNIT) flags &= ~MPQ_FILE_SECTOR_CRC;
    if (!(flags & MPQ_FILE_ENCRYPTED)) flags &= ~MPQ_FILE_KEY_V2;
    flags &= ha->dwValidFileFlags;
    if (!(flags & MPQ_FILE_COMPRESS_MASK)) flags &= ~MPQ_FILE_SECTOR_CRC;

    ULONGLONG time = entry->FileTime;
    DWORD baseKey = oldKey;
    if ((origEntryFlags & (MPQ_FILE_ENCRYPTED | MPQ_FILE_KEY_V2)) == (MPQ_FILE_ENCRYPTED | MPQ_FILE_KEY_V2)) {
        baseKey = (oldKey ^ entry->dwFileSize) - static_cast<DWORD>(entry->ByteOffset);
    }
    if ((flags & MPQ_FILE_ENCRYPTED) && !oldKey) {
        CloseHandle(input);
        return ERROR_UNKNOWN_FILE_KEY;
    }

    TMPQFile* target = CreateWritableHandle(ha, static_cast<DWORD>(size.QuadPart));
    if (!target) {
        DWORD createErr = SErrGetLastError();
        CloseHandle(input);
        return createErr != ERROR_SUCCESS ? createErr : ERROR_NOT_ENOUGH_MEMORY;
    }

    const ULONGLONG prevArchiveSize = ha->FileSize;
    const DWORD prevArchiveFlags = ha->dwFlags;
    const TFileEntry savedEntry = *entry;
    target->pFileEntry = entry;
    target->dwFileKey = (flags & MPQ_FILE_KEY_V2)
        ? ((baseKey + static_cast<DWORD>(target->MpqFilePos)) ^ static_cast<DWORD>(size.QuadPart))
        : oldKey;

    struct SuppressPatchGuard {
        bool prev;
        SuppressPatchGuard() noexcept : prev(g_mapEditorSuppressPatchDetection) { g_mapEditorSuppressPatchDetection = true; }
        ~SuppressPatchGuard() noexcept { g_mapEditorSuppressPatchDetection = prev; }
    } suppressPatchGuard;

    DWORD error = FillWritableHandle(ha, target, time, static_cast<DWORD>(size.QuadPart), flags);
    BYTE buffer[65536];
    ULONGLONG remaining = static_cast<ULONGLONG>(size.QuadPart);
    while (!error && remaining) {
        DWORD wanted = static_cast<DWORD>((std::min)(remaining, static_cast<ULONGLONG>(sizeof(buffer))));
        DWORD read = 0;
        if (!ReadFile(input, buffer, wanted, &read, nullptr) || read != wanted) {
            error = ERROR_READ_FAULT;
            break;
        }
        error = SFileAddFile_Write(target, buffer, read, MPQ_COMPRESSION_ZLIB);
        remaining -= read;
    }

    // SFileAddFile_Write returns early on dwSize == 0 without finalizing MD5.
    if (!error && size.QuadPart == 0) {
        if (target->hctx != nullptr) {
            md5_done(static_cast<hash_state*>(target->hctx), entry->md5);
        } else {
            memset(entry->md5, 0, sizeof(entry->md5));
        }
    }

    if (!error && target->dwFilePos != entry->dwFileSize) {
        error = ERROR_CAN_NOT_COMPLETE;
    }
    if (!error && ha->pHetTable != nullptr) {
        error = RebuildHetTable(ha);
    }

    if (!error) {
        InvalidateInternalFiles(ha);
        if (ha->pfnAddFileCB != nullptr) {
            ha->pfnAddFileCB(ha->pvAddFileUserData, target->dwDataSize, target->dwDataSize, true);
        }
    } else {
        // Restore *entry directly without calling DeleteFileEntry (which fails when
        // target->pHashEntry == NULL or frees entry->szFileName on HET-only archives).
        char* ownedFileName = entry->szFileName;
        *entry = savedEntry;
        entry->szFileName = ownedFileName;
        ha->FileSize = prevArchiveSize;
        ha->dwFlags = prevArchiveFlags;
        if (ha->pHetTable != nullptr) {
            RebuildHetTable(ha);
        }
    }

    FreeFileHandle(target);
    CloseHandle(input);
    return error;
}

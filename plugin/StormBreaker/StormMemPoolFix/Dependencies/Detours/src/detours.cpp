#include <windows.h>
#include <cstdint>
#include <cstring>
#include "detours.h"

namespace {

constexpr ULONG kJmpSize = 5;
constexpr size_t kMaxRegions = 64;
constexpr size_t kRegionBytes = 65536;
constexpr size_t kMaxPendingOps = 512;
constexpr size_t kMaxPendingThreads = 512;

struct TrampolineSlot {
    BYTE rbCode[32];
    BYTE rbRestore[24];
    BYTE targetToTramp[24];
    BYTE trampToTarget[32];
    PBYTE pbTarget;
    PBYTE pbRemain;
    PBYTE pbDetour;
    BYTE cbCode;
    BYTE cbRestore;
    BYTE inUse;
    BYTE reserved;
};

struct PendingOperation {
    BOOL isRemove;
    PBYTE* ppbPointer;
    PBYTE pbTarget;
    TrampolineSlot* pTrampoline;
    DWORD dwPerm;
};

static volatile LONG g_pendingThreadId = 0;
static LONG g_pendingError = NO_ERROR;
static PendingOperation g_pendingOps[kMaxPendingOps];
static size_t g_pendingOpCount = 0;
static HANDLE g_pendingThreads[kMaxPendingThreads];
static size_t g_pendingThreadCount = 0;

static PBYTE g_regions[kMaxRegions];
static size_t g_regionCount = 0;

static LONG MakeRegionsWritable() {
    for (size_t i = 0; i < g_regionCount; ++i) {
        DWORD oldProtect = 0;
        if (!VirtualProtect(g_regions[i], kRegionBytes, PAGE_EXECUTE_READWRITE, &oldProtect)) {
            LONG err = static_cast<LONG>(GetLastError());
            return err ? err : ERROR_INVALID_DATA;
        }
    }
    return NO_ERROR;
}

static void MakeRegionsExecutable() {
    HANDLE process = GetCurrentProcess();
    for (size_t i = 0; i < g_regionCount; ++i) {
        DWORD oldProtect = 0;
        VirtualProtect(g_regions[i], kRegionBytes, PAGE_EXECUTE_READ, &oldProtect);
        FlushInstructionCache(process, g_regions[i], kRegionBytes);
    }
}

static TrampolineSlot* AllocateTrampoline() {
    const size_t slotsPerRegion = kRegionBytes / sizeof(TrampolineSlot);
    for (size_t r = 0; r < g_regionCount; ++r) {
        auto* slots = reinterpret_cast<TrampolineSlot*>(g_regions[r]);
        for (size_t s = 0; s < slotsPerRegion; ++s) {
            if (!slots[s].inUse) {
                std::memset(&slots[s], 0, sizeof(TrampolineSlot));
                slots[s].inUse = 1;
                return &slots[s];
            }
        }
    }
    if (g_regionCount >= kMaxRegions) {
        return nullptr;
    }
    auto* region = static_cast<PBYTE>(VirtualAlloc(nullptr, kRegionBytes, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!region) {
        return nullptr;
    }
    g_regions[g_regionCount++] = region;
    auto* slots = reinterpret_cast<TrampolineSlot*>(region);
    std::memset(&slots[0], 0, sizeof(TrampolineSlot));
    slots[0].inUse = 1;
    return &slots[0];
}

static TrampolineSlot* FindTrampoline(PBYTE code) {
    if (!code) return nullptr;
    const size_t slotsPerRegion = kRegionBytes / sizeof(TrampolineSlot);
    for (size_t r = 0; r < g_regionCount; ++r) {
        PBYTE base = g_regions[r];
        if (code >= base && code < base + kRegionBytes) {
            size_t offset = static_cast<size_t>(code - base);
            if (offset % sizeof(TrampolineSlot) != 0) return nullptr;
            size_t index = offset / sizeof(TrampolineSlot);
            if (index >= slotsPerRegion) return nullptr;
            auto* slot = reinterpret_cast<TrampolineSlot*>(base) + index;
            return slot->inUse == 1 ? slot : nullptr;
        }
    }
    return nullptr;
}

static bool IsImportedAddress(PBYTE pbCode, PBYTE pbAddress) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(pbCode, &mbi, sizeof(mbi)) || !mbi.AllocationBase) {
        return false;
    }
    __try {
        auto* dos = static_cast<PIMAGE_DOS_HEADER>(mbi.AllocationBase);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt = reinterpret_cast<PIMAGE_NT_HEADERS>(static_cast<PBYTE>(mbi.AllocationBase) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        if (nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IAT) return false;
        DWORD iatRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT].VirtualAddress;
        DWORD iatSize = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT].Size;
        if (!iatRva || !iatSize) return false;
        PBYTE iatStart = static_cast<PBYTE>(mbi.AllocationBase) + iatRva;
        return pbAddress >= iatStart && pbAddress < iatStart + iatSize;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

static PBYTE SkipJmpChain(PBYTE pbCode) {
    if (!pbCode) return nullptr;
    if (pbCode[0] == 0xFF && pbCode[1] == 0x25) {
        PBYTE iatSlot = *reinterpret_cast<PBYTE const*>(&pbCode[2]);
        if (IsImportedAddress(pbCode, iatSlot)) {
            pbCode = *reinterpret_cast<PBYTE*>(iatSlot);
            if (!pbCode) return nullptr;
        }
    }
    if (pbCode[0] == 0xEB) {
        PBYTE next = pbCode + 2 + *reinterpret_cast<const INT8*>(&pbCode[1]);
        if (next[0] == 0xFF && next[1] == 0x25) {
            PBYTE iatSlot = *reinterpret_cast<PBYTE const*>(&next[2]);
            if (IsImportedAddress(next, iatSlot)) {
                pbCode = *reinterpret_cast<PBYTE*>(iatSlot);
                if (!pbCode) return nullptr;
            }
        } else if (next[0] == 0xE9) {
            pbCode = next + 5 + *reinterpret_cast<const INT32*>(&next[1]);
        }
    }
    return pbCode;
}

static ULONG FillerBytes(const BYTE* pbCode) {
    if (pbCode[0] == 0xCC || pbCode[0] == 0x90) return 1;
    if (pbCode[0] == 0x66 && pbCode[1] == 0x90) return 2;
    if (pbCode[0] == 0x0F && pbCode[1] == 0x1F && pbCode[2] == 0x00) return 3;
    if (pbCode[0] == 0x0F && pbCode[1] == 0x1F && pbCode[2] == 0x40 && pbCode[3] == 0x00) return 4;
    if (pbCode[0] == 0x0F && pbCode[1] == 0x1F && pbCode[2] == 0x44 && pbCode[3] == 0x00 && pbCode[4] == 0x00) return 5;
    if (pbCode[0] == 0x66 && pbCode[1] == 0x0F && pbCode[2] == 0x1F && pbCode[3] == 0x44 && pbCode[4] == 0x00 && pbCode[5] == 0x00) return 6;
    if (pbCode[0] == 0x0F && pbCode[1] == 0x1F && pbCode[2] == 0x80 &&
        pbCode[3] == 0x00 && pbCode[4] == 0x00 && pbCode[5] == 0x00 && pbCode[6] == 0x00) return 7;
    if (pbCode[0] == 0x0F && pbCode[1] == 0x1F && pbCode[2] == 0x84 &&
        pbCode[3] == 0x00 && pbCode[4] == 0x00 && pbCode[5] == 0x00 && pbCode[6] == 0x00 && pbCode[7] == 0x00) return 8;
    return 0;
}

static bool IsPrefixByte(BYTE b) {
    switch (b) {
    case 0xF0: case 0xF2: case 0xF3:
    case 0x2E: case 0x36: case 0x3E: case 0x26: case 0x64: case 0x65:
    case 0x66: case 0x67:
        return true;
    default:
        return false;
    }
}

static bool OneByteUsesModRM(BYTE op) {
    if (op <= 0x3F) return (op & 0x07) <= 0x03;
    if (op >= 0x40 && op <= 0x5F) return false;
    if (op >= 0x70 && op <= 0x7F) return false;
    if (op >= 0x80 && op <= 0x8F) return true;
    if (op >= 0x90 && op <= 0xBF) return false;
    if (op >= 0xC0 && op <= 0xC7) return op == 0xC0 || op == 0xC1 || op >= 0xC4;
    if (op >= 0xD0 && op <= 0xDF) return op != 0xD4 && op != 0xD5 && op != 0xD6 && op != 0xD7;
    if (op >= 0xE0 && op <= 0xF5) return false;
    if (op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF) return true;
    return op == 0x62 || op == 0x63 || op == 0x69 || op == 0x6B;
}

static bool TwoByteUsesModRM(BYTE op) {
    switch (op) {
    case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0B:
    case 0x0E: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34:
    case 0x35: case 0x37: case 0x77: case 0xA0: case 0xA1: case 0xA2:
    case 0xA8: case 0xA9: case 0xAA:
        return false;
    default:
        if (op >= 0x80 && op <= 0x8F) return false;
        if (op >= 0xC8 && op <= 0xCF) return false;
        return true;
    }
}

static bool CopyAndRelocateInstruction(
    PBYTE dst,
    ULONG maxDstBytes,
    const BYTE* src,
    ULONG* outSrcLen,
    ULONG* outDstLen,
    bool* outEndsFunction,
    const BYTE** outBranchTarget) {
    *outSrcLen = 0;
    *outDstLen = 0;
    *outEndsFunction = false;
    *outBranchTarget = nullptr;

    const BYTE* p = src;
    bool operand16 = false;
    bool addr16 = false;
    bool repPrefix = false;
    ULONG prefixLen = 0;

    while (prefixLen < 14 && IsPrefixByte(*p)) {
        if (*p == 0x66) operand16 = true;
        else if (*p == 0x67) addr16 = true;
        else if (*p == 0xF2 || *p == 0xF3) repPrefix = true;
        ++p;
        ++prefixLen;
    }

    const ULONG immWord = operand16 ? 2u : 4u;
    BYTE op = *p++;

    // Handle 1-byte EIP-relative branches regardless of prefix count.
    if (op >= 0xE0 && op <= 0xE3) {
        return false;
    }
    if (op == 0xE8 || op == 0xE9) {
        if (operand16 || addr16) return false;
        const ULONG srcTotal = prefixLen + 5;
        const ULONG dstTotal = prefixLen + 5;
        if (srcTotal > 15 || dstTotal > maxDstBytes) return false;
        INT32 rel = *reinterpret_cast<const INT32*>(p);
        const BYTE* target = src + srcTotal + rel;
        if (prefixLen > 0) std::memcpy(dst, src, prefixLen);
        dst[prefixLen] = op;
        *reinterpret_cast<INT32*>(dst + prefixLen + 1) = static_cast<INT32>(target - (dst + dstTotal));
        *outSrcLen = srcTotal;
        *outDstLen = dstTotal;
        *outEndsFunction = (op == 0xE9);
        *outBranchTarget = target;
        return true;
    }
    if (op == 0xEB) {
        if (operand16 || addr16) return false;
        const ULONG srcTotal = prefixLen + 2;
        const ULONG dstTotal = prefixLen + 5;
        if (srcTotal > 15 || dstTotal > maxDstBytes) return false;
        INT8 rel = *reinterpret_cast<const INT8*>(p);
        const BYTE* target = src + srcTotal + rel;
        if (prefixLen > 0) std::memcpy(dst, src, prefixLen);
        dst[prefixLen] = 0xE9;
        *reinterpret_cast<INT32*>(dst + prefixLen + 1) = static_cast<INT32>(target - (dst + dstTotal));
        *outSrcLen = srcTotal;
        *outDstLen = dstTotal;
        *outEndsFunction = true;
        *outBranchTarget = target;
        return true;
    }
    if (op >= 0x70 && op <= 0x7F) {
        if (operand16 || addr16) return false;
        const ULONG srcTotal = prefixLen + 2;
        const ULONG dstTotal = prefixLen + 6;
        if (srcTotal > 15 || dstTotal > maxDstBytes) return false;
        INT8 rel = *reinterpret_cast<const INT8*>(p);
        const BYTE* target = src + srcTotal + rel;
        if (prefixLen > 0) std::memcpy(dst, src, prefixLen);
        dst[prefixLen] = 0x0F;
        dst[prefixLen + 1] = static_cast<BYTE>(0x80 | (op & 0x0F));
        *reinterpret_cast<INT32*>(dst + prefixLen + 2) = static_cast<INT32>(target - (dst + dstTotal));
        *outSrcLen = srcTotal;
        *outDstLen = dstTotal;
        *outBranchTarget = target;
        return true;
    }

    bool twoByte = false;
    BYTE op3 = 0;
    bool hasOp3 = false;

    if (op == 0x0F) {
        twoByte = true;
        op = *p++;
        if (op >= 0x80 && op <= 0x8F) {
            if (operand16 || addr16) return false;
            const ULONG srcTotal = prefixLen + 6;
            const ULONG dstTotal = prefixLen + 6;
            if (srcTotal > 15 || dstTotal > maxDstBytes) return false;
            INT32 rel = *reinterpret_cast<const INT32*>(p);
            const BYTE* target = src + srcTotal + rel;
            if (prefixLen > 0) std::memcpy(dst, src, prefixLen);
            dst[prefixLen] = 0x0F;
            dst[prefixLen + 1] = op;
            *reinterpret_cast<INT32*>(dst + prefixLen + 2) = static_cast<INT32>(target - (dst + dstTotal));
            *outSrcLen = srcTotal;
            *outDstLen = dstTotal;
            *outBranchTarget = target;
            return true;
        }
        if (op == 0x38 || op == 0x3A) {
            hasOp3 = true;
            op3 = *p++;
        }
    }

    const bool hasModRM = twoByte ? TwoByteUsesModRM(op) : OneByteUsesModRM(op);
    BYTE modrm = 0;
    if (hasModRM) {
        modrm = *p++;
        const BYTE mod = (modrm >> 6) & 0x03;
        const BYTE rm = modrm & 0x07;
        if (addr16) {
            if ((mod == 0 && rm == 6) || mod == 2) p += 2;
            else if (mod == 1) p += 1;
        } else {
            BYTE base = rm;
            if (mod != 3 && rm == 4) {
                BYTE sib = *p++;
                base = sib & 0x07;
            }
            if (mod == 0) {
                if (rm == 5 || (rm == 4 && base == 5)) p += 4;
            } else if (mod == 1) {
                p += 1;
            } else if (mod == 2) {
                p += 4;
            }
        }
    }

    if (!twoByte) {
        if ((op & 0xC7) == 0x04 ||
            op == 0x80 || op == 0x82 || op == 0x83 ||
            op == 0x6A || op == 0x6B || op == 0xA8 ||
            (op >= 0xB0 && op <= 0xB7) ||
            op == 0xC0 || op == 0xC1 || op == 0xC6 ||
            op == 0xD4 || op == 0xD5 ||
            (op >= 0xE4 && op <= 0xE7) || op == 0xCD) {
            p += 1;
        } else if (op == 0xC2 || op == 0xCA) {
            p += 2;
        } else if (op == 0xC8) {
            p += 3;
        } else if ((op & 0xC7) == 0x05 || op == 0x81 || op == 0x68 || op == 0x69 ||
                   op == 0xA9 || (op >= 0xB8 && op <= 0xBF) || op == 0xC7) {
            p += immWord;
        } else if (op >= 0xA0 && op <= 0xA3) {
            p += addr16 ? 2 : 4;
        } else if (op == 0x9A || op == 0xEA) {
            p += immWord + 2;
        } else if (op == 0xF6) {
            if (((modrm >> 3) & 0x07) <= 1) p += 1;
        } else if (op == 0xF7) {
            if (((modrm >> 3) & 0x07) <= 1) p += immWord;
        }
    } else if (hasOp3) {
        if (op == 0x3A) p += 1;
        (void)op3;
    } else {
        if (op == 0x70 || op == 0x71 || op == 0x72 || op == 0x73 ||
            op == 0xA4 || op == 0xAC || op == 0xBA || op == 0xC2 ||
            op == 0xC4 || op == 0xC5 || op == 0xC6) {
            p += 1;
        } else if (op == 0x78 && repPrefix) {
            p += 2;
        }
    }

    ULONG len = static_cast<ULONG>(p - src);
    if (len == 0 || len > 15 || len > maxDstBytes) {
        return false;
    }

    std::memcpy(dst, src, len);
    *outSrcLen = len;
    *outDstLen = len;

    if (!twoByte) {
        if (op == 0xC2 || op == 0xC3 || op == 0xCA || op == 0xCB || op == 0xCC || op == 0xCF || op == 0xE9 || op == 0xEA || op == 0xEB) {
            *outEndsFunction = true;
        } else if (op == 0xFF) {
            const BYTE reg = (modrm >> 3) & 0x07;
            if (reg == 4 || reg == 5) {
                *outEndsFunction = true;
            }
        }
    } else if (!hasOp3 && op == 0x0B) {
        *outEndsFunction = true;
    }
    return true;
}

static void WriteJmpRel32(PBYTE code, PBYTE target) {
    code[0] = 0xE9;
    *reinterpret_cast<INT32*>(code + 1) = static_cast<INT32>(target - (code + 5));
}

static void WriteBrkRange(PBYTE start, PBYTE end) {
    while (start < end) {
        *start++ = 0xCC;
    }
}

} // namespace

extern "C" {

LONG WINAPI DetourTransactionBegin(VOID) {
    if (g_pendingThreadId != 0) {
        return ERROR_INVALID_OPERATION;
    }
    if (InterlockedCompareExchange(&g_pendingThreadId, static_cast<LONG>(GetCurrentThreadId()), 0) != 0) {
        return ERROR_INVALID_OPERATION;
    }
    g_pendingOpCount = 0;
    g_pendingThreadCount = 0;
    g_pendingError = MakeRegionsWritable();
    if (g_pendingError != NO_ERROR) {
        LONG err = g_pendingError;
        MakeRegionsExecutable();
        g_pendingError = NO_ERROR;
        InterlockedExchange(&g_pendingThreadId, 0);
        return err;
    }
    return NO_ERROR;
}

LONG WINAPI DetourTransactionAbort(VOID) {
    if (g_pendingThreadId != static_cast<LONG>(GetCurrentThreadId())) {
        return ERROR_INVALID_OPERATION;
    }
    for (size_t i = g_pendingOpCount; i > 0; --i) {
        PendingOperation& op = g_pendingOps[i - 1];
        DWORD oldProtect = 0;
        if (op.pbTarget && op.pTrampoline) {
            VirtualProtect(op.pbTarget, op.pTrampoline->cbRestore, op.dwPerm, &oldProtect);
        }
        if (!op.isRemove && op.pTrampoline) {
            op.pTrampoline->inUse = 0;
            op.pTrampoline = nullptr;
        }
    }
    g_pendingOpCount = 0;

    MakeRegionsExecutable();

    for (size_t i = g_pendingThreadCount; i > 0; --i) {
        ResumeThread(g_pendingThreads[i - 1]);
    }
    g_pendingThreadCount = 0;
    g_pendingError = NO_ERROR;
    InterlockedExchange(&g_pendingThreadId, 0);
    return NO_ERROR;
}

LONG WINAPI DetourUpdateThread(HANDLE hThread) {
    if (g_pendingThreadId != static_cast<LONG>(GetCurrentThreadId())) {
        return ERROR_INVALID_OPERATION;
    }
    if (g_pendingError != NO_ERROR) {
        return g_pendingError;
    }
    if (hThread == GetCurrentThread()) {
        return NO_ERROR;
    }
    const DWORD targetTid = GetThreadId(hThread);
    if (targetTid == GetCurrentThreadId()) {
        return NO_ERROR;
    }
    for (size_t i = 0; i < g_pendingThreadCount; ++i) {
        if (g_pendingThreads[i] == hThread || (targetTid != 0 && GetThreadId(g_pendingThreads[i]) == targetTid)) {
            return NO_ERROR;
        }
    }
    if (g_pendingThreadCount >= kMaxPendingThreads) {
        g_pendingError = ERROR_NOT_ENOUGH_MEMORY;
        return g_pendingError;
    }
    if (SuspendThread(hThread) == static_cast<DWORD>(-1)) {
        const DWORD lastErr = GetLastError();
        if (WaitForSingleObject(hThread, 5) == WAIT_OBJECT_0) {
            return NO_ERROR;
        }
        g_pendingError = static_cast<LONG>(lastErr);
        if (g_pendingError == NO_ERROR) g_pendingError = ERROR_INVALID_HANDLE;
        return g_pendingError;
    }
    g_pendingThreads[g_pendingThreadCount++] = hThread;
    return NO_ERROR;
}

LONG WINAPI DetourAttach(PVOID* ppPointer, PVOID pDetour) {
    if (g_pendingThreadId != static_cast<LONG>(GetCurrentThreadId())) {
        return ERROR_INVALID_OPERATION;
    }
    if (g_pendingError != NO_ERROR) {
        return g_pendingError;
    }
    if (pDetour == nullptr) {
        g_pendingError = ERROR_INVALID_PARAMETER;
        return g_pendingError;
    }
    if (ppPointer == nullptr || *ppPointer == nullptr) {
        g_pendingError = ERROR_INVALID_HANDLE;
        return g_pendingError;
    }
    if (g_pendingOpCount >= kMaxPendingOps) {
        g_pendingError = ERROR_NOT_ENOUGH_MEMORY;
        return g_pendingError;
    }

    PBYTE pbTarget = SkipJmpChain(static_cast<PBYTE>(*ppPointer));
    PBYTE pbDetour = SkipJmpChain(static_cast<PBYTE>(pDetour));
    if (!pbTarget || !pbDetour || pbTarget == pbDetour) {
        g_pendingError = ERROR_INVALID_BLOCK;
        return g_pendingError;
    }
    for (size_t i = 0; i < g_pendingOpCount; ++i) {
        if (g_pendingOps[i].pbTarget == pbTarget || g_pendingOps[i].ppbPointer == reinterpret_cast<PBYTE*>(ppPointer)) {
            g_pendingError = ERROR_INVALID_OPERATION;
            return g_pendingError;
        }
    }

    TrampolineSlot* tramp = AllocateTrampoline();
    if (!tramp) {
        g_pendingError = ERROR_NOT_ENOUGH_MEMORY;
        return g_pendingError;
    }

    ULONG cbTarget = 0;
    ULONG cbTramp = 0;
    const BYTE* branchTargets[16]{};
    size_t branchTargetCount = 0;

    while (cbTarget < kJmpSize) {
        if (cbTarget >= sizeof(tramp->rbRestore) || cbTramp + kJmpSize >= sizeof(tramp->rbCode)) {
            tramp->inUse = 0;
            g_pendingError = ERROR_INVALID_BLOCK;
            return g_pendingError;
        }
        ULONG maxDstBytes = static_cast<ULONG>(sizeof(tramp->rbCode) - kJmpSize - cbTramp);
        ULONG srcLen = 0;
        ULONG dstLen = 0;
        bool endsFunc = false;
        const BYTE* branchTarget = nullptr;
        if (!CopyAndRelocateInstruction(
                tramp->rbCode + cbTramp,
                maxDstBytes,
                pbTarget + cbTarget,
                &srcLen,
                &dstLen,
                &endsFunc,
                &branchTarget)) {
            tramp->inUse = 0;
            g_pendingError = ERROR_INVALID_BLOCK;
            return g_pendingError;
        }
        if (branchTarget && branchTargetCount < 16) {
            branchTargets[branchTargetCount++] = branchTarget;
        }
        for (ULONG i = 0; i < srcLen && cbTarget + i < sizeof(tramp->targetToTramp); ++i) {
            tramp->targetToTramp[cbTarget + i] = static_cast<BYTE>(cbTramp);
        }
        for (ULONG i = 0; i < dstLen && cbTramp + i < sizeof(tramp->trampToTarget); ++i) {
            tramp->trampToTarget[cbTramp + i] = static_cast<BYTE>(cbTarget);
        }
        cbTarget += srcLen;
        cbTramp += dstLen;
        if (endsFunc) {
            break;
        }
    }

    while (cbTarget < kJmpSize) {
        ULONG filler = FillerBytes(pbTarget + cbTarget);
        if (filler == 0) break;
        for (ULONG i = 0; i < filler && cbTarget + i < sizeof(tramp->targetToTramp); ++i) {
            tramp->targetToTramp[cbTarget + i] = static_cast<BYTE>(cbTramp);
        }
        cbTarget += filler;
    }

    if (cbTarget < kJmpSize || cbTarget > sizeof(tramp->rbRestore) || cbTramp + kJmpSize > sizeof(tramp->rbCode)) {
        tramp->inUse = 0;
        g_pendingError = ERROR_INVALID_BLOCK;
        return g_pendingError;
    }

    for (size_t i = 0; i < branchTargetCount; ++i) {
        if (branchTargets[i] >= pbTarget && branchTargets[i] < pbTarget + cbTarget) {
            tramp->inUse = 0;
            g_pendingError = ERROR_INVALID_BLOCK;
            return g_pendingError;
        }
    }

    tramp->cbCode = static_cast<BYTE>(cbTramp);
    tramp->cbRestore = static_cast<BYTE>(cbTarget);
    tramp->pbTarget = pbTarget;
    tramp->pbRemain = pbTarget + cbTarget;
    tramp->pbDetour = pbDetour;
    std::memcpy(tramp->rbRestore, pbTarget, cbTarget);

    for (ULONG i = 0; i < kJmpSize && cbTramp + i < sizeof(tramp->trampToTarget); ++i) {
        tramp->trampToTarget[cbTramp + i] = static_cast<BYTE>(cbTarget);
    }
    WriteJmpRel32(tramp->rbCode + cbTramp, tramp->pbRemain);
    WriteBrkRange(tramp->rbCode + cbTramp + kJmpSize, tramp->rbCode + sizeof(tramp->rbCode));

    DWORD dwOld = 0;
    if (!VirtualProtect(pbTarget, cbTarget, PAGE_EXECUTE_READWRITE, &dwOld)) {
        LONG err = static_cast<LONG>(GetLastError());
        tramp->inUse = 0;
        g_pendingError = err ? err : ERROR_INVALID_DATA;
        return g_pendingError;
    }

    PendingOperation& op = g_pendingOps[g_pendingOpCount++];
    op.isRemove = FALSE;
    op.ppbPointer = reinterpret_cast<PBYTE*>(ppPointer);
    op.pbTarget = pbTarget;
    op.pTrampoline = tramp;
    op.dwPerm = dwOld;
    return NO_ERROR;
}

LONG WINAPI DetourDetach(PVOID* ppPointer, PVOID pDetour) {
    if (g_pendingThreadId != static_cast<LONG>(GetCurrentThreadId())) {
        return ERROR_INVALID_OPERATION;
    }
    if (g_pendingError != NO_ERROR) {
        return g_pendingError;
    }
    if (pDetour == nullptr) {
        g_pendingError = ERROR_INVALID_PARAMETER;
        return g_pendingError;
    }
    if (ppPointer == nullptr || *ppPointer == nullptr) {
        g_pendingError = ERROR_INVALID_HANDLE;
        return g_pendingError;
    }
    if (g_pendingOpCount >= kMaxPendingOps) {
        g_pendingError = ERROR_NOT_ENOUGH_MEMORY;
        return g_pendingError;
    }

    PBYTE pbTrampCode = SkipJmpChain(static_cast<PBYTE>(*ppPointer));
    PBYTE pbDetour = SkipJmpChain(static_cast<PBYTE>(pDetour));
    TrampolineSlot* tramp = FindTrampoline(pbTrampCode);
    if (!tramp || tramp->cbRestore == 0 || tramp->pbDetour != pbDetour) {
        g_pendingError = ERROR_INVALID_BLOCK;
        return g_pendingError;
    }
    for (size_t i = 0; i < g_pendingOpCount; ++i) {
        if (g_pendingOps[i].pTrampoline == tramp) {
            g_pendingError = ERROR_INVALID_OPERATION;
            return g_pendingError;
        }
    }

    DWORD dwOld = 0;
    if (!VirtualProtect(tramp->pbTarget, tramp->cbRestore, PAGE_EXECUTE_READWRITE, &dwOld)) {
        LONG err = static_cast<LONG>(GetLastError());
        g_pendingError = err ? err : ERROR_INVALID_DATA;
        return g_pendingError;
    }

    PendingOperation& op = g_pendingOps[g_pendingOpCount++];
    op.isRemove = TRUE;
    op.ppbPointer = reinterpret_cast<PBYTE*>(ppPointer);
    op.pbTarget = tramp->pbTarget;
    op.pTrampoline = tramp;
    op.dwPerm = dwOld;
    return NO_ERROR;
}

LONG WINAPI DetourTransactionCommit(VOID) {
    if (g_pendingThreadId != static_cast<LONG>(GetCurrentThreadId())) {
        return ERROR_INVALID_OPERATION;
    }
    if (g_pendingError != NO_ERROR) {
        LONG err = g_pendingError;
        DetourTransactionAbort();
        return err;
    }

    for (size_t i = 0; i < g_pendingOpCount; ++i) {
        PendingOperation& op = g_pendingOps[i];
        TrampolineSlot* tramp = op.pTrampoline;
        if (op.isRemove) {
            std::memcpy(op.pbTarget, tramp->rbRestore, tramp->cbRestore);
            *op.ppbPointer = op.pbTarget;
        } else {
            FlushInstructionCache(GetCurrentProcess(), tramp->rbCode, sizeof(tramp->rbCode));
            *op.ppbPointer = tramp->rbCode;
            MemoryBarrier();
            WriteJmpRel32(op.pbTarget, tramp->pbDetour);
            WriteBrkRange(op.pbTarget + kJmpSize, tramp->pbRemain);
        }
    }

#if defined(_M_IX86)
    for (size_t t = 0; t < g_pendingThreadCount; ++t) {
        CONTEXT cxt{};
        cxt.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(g_pendingThreads[t], &cxt)) {
            bool changed = false;
            for (size_t i = 0; i < g_pendingOpCount; ++i) {
                PendingOperation& op = g_pendingOps[i];
                TrampolineSlot* tramp = op.pTrampoline;
                if (op.isRemove) {
                    auto trampBase = reinterpret_cast<ULONG_PTR>(tramp->rbCode);
                    ULONG_PTR trampLimit = trampBase + tramp->cbCode + kJmpSize;
                    if (cxt.Eip >= trampBase && cxt.Eip < trampLimit) {
                        cxt.Eip = reinterpret_cast<ULONG_PTR>(op.pbTarget) +
                                  tramp->trampToTarget[cxt.Eip - trampBase];
                        changed = true;
                    }
                } else {
                    auto targetBase = reinterpret_cast<ULONG_PTR>(op.pbTarget);
                    ULONG_PTR targetLimit = targetBase + tramp->cbRestore;
                    if (cxt.Eip >= targetBase && cxt.Eip < targetLimit) {
                        cxt.Eip = reinterpret_cast<ULONG_PTR>(tramp->rbCode) +
                                  tramp->targetToTramp[cxt.Eip - targetBase];
                        changed = true;
                    }
                }
            }
            if (changed) {
                SetThreadContext(g_pendingThreads[t], &cxt);
            }
        }
    }
#endif

    HANDLE process = GetCurrentProcess();
    for (size_t i = g_pendingOpCount; i > 0; --i) {
        PendingOperation& op = g_pendingOps[i - 1];
        TrampolineSlot* tramp = op.pTrampoline;
        DWORD oldProtect = 0;
        VirtualProtect(op.pbTarget, tramp->cbRestore, op.dwPerm, &oldProtect);
        FlushInstructionCache(process, op.pbTarget, tramp->cbRestore);
        if (op.isRemove) {
            // Retire instead of recycling/zeroing so any thread that already loaded the
            // old trampoline pointer before suspend never jumps into overwritten bytes.
            tramp->inUse = 2;
        }
    }
    g_pendingOpCount = 0;

    MakeRegionsExecutable();

    for (size_t i = g_pendingThreadCount; i > 0; --i) {
        ResumeThread(g_pendingThreads[i - 1]);
    }
    g_pendingThreadCount = 0;
    g_pendingError = NO_ERROR;
    InterlockedExchange(&g_pendingThreadId, 0);
    return NO_ERROR;
}

} // extern "C"

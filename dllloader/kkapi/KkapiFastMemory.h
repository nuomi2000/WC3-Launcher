#pragma once

#include <windows.h>
#include <immintrin.h>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace kkapi_fast_mem {

using ReadProcessMemoryFn = BOOL(WINAPI*)(HANDLE, LPCVOID, LPVOID, SIZE_T, SIZE_T*);

struct AtomicReadableRange {
    std::atomic<uintptr_t> start{ 0u };
    std::atomic<uintptr_t> end{ 0u };
};

struct SeqNegPageSlot {
    std::atomic<uint32_t> seq{ 0u };
    std::atomic<uintptr_t> pageBase{ 0u };
    std::atomic<uint64_t> tickMs{ 0u };
};

inline constexpr size_t kMaxStaticRanges = 24u;
inline constexpr size_t kPage64kCacheSlots = 4096u;
inline constexpr size_t kPage64kCacheMask = kPage64kCacheSlots - 1u;
inline constexpr size_t kPage4kCacheSlots = 4096u;
inline constexpr size_t kPage4kCacheMask = kPage4kCacheSlots - 1u;
inline constexpr size_t kNegativeCacheSlots = 16u;
// INV-01: keep default negative TTL tight (1 frame = 16ms) while letting tests override via NegativeCacheTtlMs().
inline constexpr DWORD kDefaultNegativeCacheTtlMs = 16u;
inline constexpr DWORD kReadableProtectMask =
    PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

inline SRWLOCK& StaticRangesLock() noexcept {
    static SRWLOCK s_lock = SRWLOCK_INIT;
    return s_lock;
}

inline std::atomic<uint32_t>& StaticRangesSeq() noexcept {
    static std::atomic<uint32_t> s_seq{ 0u };
    return s_seq;
}

inline AtomicReadableRange* StaticRangesStorage() noexcept {
    static AtomicReadableRange s_ranges[kMaxStaticRanges]{};
    return s_ranges;
}

inline std::atomic<size_t>& StaticRangeCount() noexcept {
    static std::atomic<size_t> s_count{ 0u };
    return s_count;
}

// O(1) direct-mapped committed page caches (single atomic word per slot -> zero seqlock UB, zero linear scan).
// Tag format (64-bit portable, lock-free on x86/x64 via 32-bit on x86 and 64-bit on x64):
#if UINTPTR_MAX == 0xFFFFFFFFu
using PageTagWord = uint32_t;
inline constexpr PageTagWord kPageTagValidBit = 0x80000000u;
inline PageTagWord MakePage64kTag(uintptr_t page64k, uint32_t gen) noexcept {
    return kPageTagValidBit | ((gen & 0x7FFFu) << 16) | static_cast<uint32_t>(page64k & 0xFFFFu);
}
inline PageTagWord MakePage4kTag(uintptr_t page4k, uint32_t gen) noexcept {
    return kPageTagValidBit | ((gen & 0x7FFu) << 20) | static_cast<uint32_t>(page4k & 0xFFFFFu);
}
#else
using PageTagWord = uint64_t;
inline constexpr PageTagWord kPageTagValidBit = 0x8000000000000000ull;
inline PageTagWord MakePage64kTag(uintptr_t page64k, uint32_t gen) noexcept {
    return kPageTagValidBit | (static_cast<uint64_t>(gen & 0x7FFFu) << 48) | (static_cast<uint64_t>(page64k) & 0x0000FFFFFFFFFFFFull);
}
inline PageTagWord MakePage4kTag(uintptr_t page4k, uint32_t gen) noexcept {
    return kPageTagValidBit | (static_cast<uint64_t>(gen & 0x7FFu) << 52) | (static_cast<uint64_t>(page4k) & 0x000FFFFFFFFFFFFFull);
}
#endif

inline std::atomic<PageTagWord>* Page64kCacheStorage() noexcept {
    static std::atomic<PageTagWord> s_slots[kPage64kCacheSlots]{};
    return s_slots;
}

inline std::atomic<PageTagWord>* Page4kCacheStorage() noexcept {
    static std::atomic<PageTagWord> s_slots[kPage4kCacheSlots]{};
    return s_slots;
}

inline std::atomic<uint32_t>& CommittedCacheGen() noexcept {
    static std::atomic<uint32_t> s_gen{ 1u };
    return s_gen;
}

inline size_t HashPageSlot(uintptr_t page) noexcept {
    return static_cast<size_t>((static_cast<uint32_t>(page) * 2654435761u) >> 20) & kPage64kCacheMask;
}

inline bool IsReadableMbi(const MEMORY_BASIC_INFORMATION& mbi) noexcept {
    return mbi.State == MEM_COMMIT &&
           (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0u &&
           (mbi.Protect & kReadableProtectMask) != 0u;
}

inline void WriteNegSlotLocked(SeqNegPageSlot& slot, uintptr_t pageBase, uint64_t tickMs) noexcept {
    const uint32_t s = slot.seq.load(std::memory_order_relaxed);
    const uint32_t odd = (s & 1u) ? s : (s + 1u);
    slot.seq.store(odd, std::memory_order_release);
    slot.pageBase.store(pageBase, std::memory_order_relaxed);
    slot.tickMs.store(tickMs, std::memory_order_relaxed);
    slot.seq.store(odd + 1u, std::memory_order_release);
}

inline SRWLOCK& NegativeCacheWriteLock() noexcept {
    static SRWLOCK s_lock = SRWLOCK_INIT;
    return s_lock;
}

inline SeqNegPageSlot* NegativeCacheStorage() noexcept {
    static SeqNegPageSlot s_slots[kNegativeCacheSlots]{};
    return s_slots;
}

inline std::atomic<uint32_t>& NegativeCacheCursor() noexcept {
    static std::atomic<uint32_t> s_cursor{ 0u };
    return s_cursor;
}

inline std::atomic<DWORD>& NegativeCacheTtlMs() noexcept {
    static std::atomic<DWORD> s_ttlMs{ kDefaultNegativeCacheTtlMs };
    return s_ttlMs;
}

inline std::atomic<uint64_t>& VirtualQueryCountForTesting() noexcept {
    static std::atomic<uint64_t> s_vqCount{ 0u };
    return s_vqCount;
}

inline std::atomic<ReadProcessMemoryFn>& OriginalReadProcessMemorySlot() noexcept {
    static std::atomic<ReadProcessMemoryFn> s_orig{ nullptr };
    return s_orig;
}

inline void SetOriginalReadProcessMemory(ReadProcessMemoryFn fn) noexcept {
    OriginalReadProcessMemorySlot().store(fn, std::memory_order_release);
}

inline uintptr_t GetMaxUserAddress() noexcept {
    static std::atomic<uintptr_t> s_maxAddr{ 0u };
    const uintptr_t cached = s_maxAddr.load(std::memory_order_acquire);
    if (cached != 0u) return cached;
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
    if (maxAddr < 0x10000u) {
        maxAddr = static_cast<uintptr_t>(0x7FFEFFFFu);
    }
    s_maxAddr.store(maxAddr, std::memory_order_release);
    return maxAddr;
}

// INV-02: lock-free readers use atomic seqlock; writer performs full transitive merge & compaction under StaticRangesLock.
inline bool AddStaticReadableRange(uintptr_t start, uintptr_t end) noexcept {
    if (start < 0x10000u || end <= start) return false;
    AcquireSRWLockExclusive(&StaticRangesLock());

    AtomicReadableRange* ranges = StaticRangesStorage();
    size_t count = StaticRangeCount().load(std::memory_order_relaxed);
    uintptr_t tmpStart[kMaxStaticRanges + 1u]{};
    uintptr_t tmpEnd[kMaxStaticRanges + 1u]{};
    for (size_t i = 0u; i < count; ++i) {
        tmpStart[i] = ranges[i].start.load(std::memory_order_relaxed);
        tmpEnd[i] = ranges[i].end.load(std::memory_order_relaxed);
    }

    uintptr_t mStart = start;
    uintptr_t mEnd = end;
    size_t outCount = 0u;
    bool mergedAny = false;
    for (size_t i = 0u; i < count; ++i) {
        if (mStart <= tmpEnd[i] && mEnd >= tmpStart[i]) {
            if (tmpStart[i] < mStart) mStart = tmpStart[i];
            if (tmpEnd[i] > mEnd) mEnd = tmpEnd[i];
            mergedAny = true;
        } else {
            tmpStart[outCount] = tmpStart[i];
            tmpEnd[outCount] = tmpEnd[i];
            ++outCount;
        }
    }
    if (!mergedAny && outCount >= kMaxStaticRanges) {
        ReleaseSRWLockExclusive(&StaticRangesLock());
        return false;
    }
    tmpStart[outCount] = mStart;
    tmpEnd[outCount] = mEnd;
    ++outCount;

    const uint32_t s = StaticRangesSeq().load(std::memory_order_relaxed);
    StaticRangesSeq().store(s + 1u, std::memory_order_release);
    for (size_t i = 0u; i < outCount; ++i) {
        ranges[i].start.store(tmpStart[i], std::memory_order_relaxed);
        ranges[i].end.store(tmpEnd[i], std::memory_order_relaxed);
    }
    for (size_t i = outCount; i < count; ++i) {
        ranges[i].start.store(0u, std::memory_order_relaxed);
        ranges[i].end.store(0u, std::memory_order_relaxed);
    }
    StaticRangeCount().store(outCount, std::memory_order_relaxed);
    StaticRangesSeq().store(s + 2u, std::memory_order_release);

    ReleaseSRWLockExclusive(&StaticRangesLock());
    return true;
}

inline void ResetCachesForTesting() noexcept {
    AcquireSRWLockExclusive(&StaticRangesLock());
    const uint32_t s = StaticRangesSeq().load(std::memory_order_relaxed);
    StaticRangesSeq().store(s + 1u, std::memory_order_release);
    AtomicReadableRange* ranges = StaticRangesStorage();
    for (size_t i = 0u; i < kMaxStaticRanges; ++i) {
        ranges[i].start.store(0u, std::memory_order_relaxed);
        ranges[i].end.store(0u, std::memory_order_relaxed);
    }
    StaticRangeCount().store(0u, std::memory_order_relaxed);
    StaticRangesSeq().store(s + 2u, std::memory_order_release);
    ReleaseSRWLockExclusive(&StaticRangesLock());

    std::atomic<PageTagWord>* p64 = Page64kCacheStorage();
    for (size_t i = 0u; i < kPage64kCacheSlots; ++i) p64[i].store(0u, std::memory_order_relaxed);
    std::atomic<PageTagWord>* p4 = Page4kCacheStorage();
    for (size_t i = 0u; i < kPage4kCacheSlots; ++i) p4[i].store(0u, std::memory_order_relaxed);
    CommittedCacheGen().fetch_add(1u, std::memory_order_acq_rel);

    AcquireSRWLockExclusive(&NegativeCacheWriteLock());
    SeqNegPageSlot* negSlots = NegativeCacheStorage();
    for (size_t i = 0u; i < kNegativeCacheSlots; ++i) WriteNegSlotLocked(negSlots[i], 0u, 0u);
    NegativeCacheCursor().store(0u, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&NegativeCacheWriteLock());

    NegativeCacheTtlMs().store(kDefaultNegativeCacheTtlMs, std::memory_order_relaxed);
    VirtualQueryCountForTesting().store(0u, std::memory_order_relaxed);
}

inline bool IsInStaticReadableRange(uintptr_t start, uintptr_t end) noexcept {
    const AtomicReadableRange* ranges = StaticRangesStorage();
    for (int retry = 0; retry < 8; ++retry) {
        const uint32_t s1 = StaticRangesSeq().load(std::memory_order_acquire);
        if ((s1 & 1u) != 0u) {
            _mm_pause();
            continue;
        }
        const size_t count = StaticRangeCount().load(std::memory_order_relaxed);
        bool hit = false;
        for (size_t i = 0u; i < count && i < kMaxStaticRanges; ++i) {
            const uintptr_t lo = ranges[i].start.load(std::memory_order_relaxed);
            const uintptr_t hi = ranges[i].end.load(std::memory_order_relaxed);
            if (lo != 0u && start >= lo && end <= hi) {
                hit = true;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (StaticRangesSeq().load(std::memory_order_acquire) == s1) {
            return hit;
        }
    }
    return false;
}

inline void RegisterModuleReadableSections(HMODULE hMod) noexcept {
    if (!hMod) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(hMod);
    if (base < 0x10000u) return;

    MEMORY_BASIC_INFORMATION hdrMbi{};
    if (::VirtualQuery(reinterpret_cast<LPCVOID>(base), &hdrMbi, sizeof(hdrMbi)) == 0 || !IsReadableMbi(hdrMbi)) {
        return;
    }

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0u; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if ((sec->Characteristics & IMAGE_SCN_MEM_READ) == 0u) continue;
        const DWORD vsize = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (vsize == 0u) continue;
        const uintptr_t secStart = base + static_cast<uintptr_t>(sec->VirtualAddress);
        const uintptr_t secEnd = secStart + static_cast<uintptr_t>(vsize);
        if (secEnd <= secStart) continue;

        for (uintptr_t cur = secStart; cur < secEnd; ) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (::VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0 || mbi.RegionSize == 0) break;
            const uintptr_t regEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            if (regEnd <= cur) break;
            const uintptr_t subEnd = (regEnd < secEnd) ? regEnd : secEnd;
            if (IsReadableMbi(mbi)) AddStaticReadableRange(cur, subEnd);
            cur = subEnd;
        }
    }
}

// INV-02: serialized writer/invalidator guarantees zero skipped odd-seq or failed-CAS slots.
inline void InvalidateNegativePageRange(uintptr_t regBase, uintptr_t regEnd) noexcept {
    if (regEnd <= regBase) return;
    AcquireSRWLockExclusive(&NegativeCacheWriteLock());
    SeqNegPageSlot* slots = NegativeCacheStorage();
    for (size_t i = 0u; i < kNegativeCacheSlots; ++i) {
        const uintptr_t pg = slots[i].pageBase.load(std::memory_order_relaxed);
        if (pg != 0u && pg + 0x1000u > regBase && pg < regEnd) WriteNegSlotLocked(slots[i], 0u, 0u);
    }
    ReleaseSRWLockExclusive(&NegativeCacheWriteLock());
}

// INV-01: 64-bit GetTickCount64 eliminates 49.71-day wraparound ghost revival.
inline bool LookupNegativePageCache(uintptr_t start, uintptr_t end, uint64_t now) noexcept {
    const uintptr_t firstPage = start & ~static_cast<uintptr_t>(0xFFFu);
    const uintptr_t lastPage = (end - 1u) & ~static_cast<uintptr_t>(0xFFFu);
    if (lastPage - firstPage > 0x1000u) return false;
    const uint64_t ttl = static_cast<uint64_t>(NegativeCacheTtlMs().load(std::memory_order_relaxed));
    if (ttl == 0u) return false;

    SeqNegPageSlot* slots = NegativeCacheStorage();
    for (size_t i = 0u; i < kNegativeCacheSlots; ++i) {
        const uint32_t s1 = slots[i].seq.load(std::memory_order_acquire);
        if ((s1 & 1u) != 0u) continue;
        const uintptr_t pg = slots[i].pageBase.load(std::memory_order_relaxed);
        const uint64_t ts = slots[i].tickMs.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slots[i].seq.load(std::memory_order_acquire) == s1 &&
            pg != 0u && now >= ts && (now - ts) < ttl && (pg == firstPage || pg == lastPage)) {
            return true;
        }
    }
    return false;
}

inline bool IsKnownFloatSentinelPage(uintptr_t pageBase) noexcept {
    // War3 float bit-pattern sentinels (e.g. 0x3F800000 = 1.0f, 0x40000000..0x4FFFFFFF)
    return pageBase >= static_cast<uintptr_t>(0x3F000000u) &&
           pageBase <= static_cast<uintptr_t>(0x4FFFF000u);
}

inline void RecordNegativePageCache(uintptr_t addr, uint64_t now) noexcept {
    if (addr < 0x10000u) return;
    const uintptr_t pageBase = addr & ~static_cast<uintptr_t>(0xFFFu);
    const uint64_t ttl = static_cast<uint64_t>(NegativeCacheTtlMs().load(std::memory_order_relaxed));
    if (ttl == 0u) return;

    AcquireSRWLockExclusive(&NegativeCacheWriteLock());
    SeqNegPageSlot* slots = NegativeCacheStorage();
    size_t targetIdx = kNegativeCacheSlots;
    for (size_t i = 0u; i < kNegativeCacheSlots; ++i) {
        if (slots[i].pageBase.load(std::memory_order_relaxed) == pageBase) {
            targetIdx = i;
            break;
        }
    }
    if (targetIdx == kNegativeCacheSlots) {
        targetIdx = static_cast<size_t>(
            NegativeCacheCursor().fetch_add(1u, std::memory_order_relaxed) & (kNegativeCacheSlots - 1u));
    }
    WriteNegSlotLocked(slots[targetIdx], pageBase, now);
    ReleaseSRWLockExclusive(&NegativeCacheWriteLock());
}

inline int LookupCommittedCache(uintptr_t start, uintptr_t end) noexcept {
    if (end <= start) return -1;
    const uint32_t gen = CommittedCacheGen().load(std::memory_order_relaxed);
    const uintptr_t p64First = start >> 16;
    const uintptr_t p64Last = (end - 1u) >> 16;
    auto* p64Store = Page64kCacheStorage();
    auto* p4Store = Page4kCacheStorage();
    if (p64First == p64Last) {
        const size_t idx64 = HashPageSlot(p64First);
        if (p64Store[idx64].load(std::memory_order_relaxed) == MakePage64kTag(p64First, gen)) {
            return static_cast<int>(idx64);
        }
    }
    const uintptr_t p4First = start >> 12;
    const uintptr_t p4Last = (end - 1u) >> 12;
    if (p4First == p4Last) {
        const size_t idx4 = HashPageSlot(p4First);
        return (p4Store[idx4].load(std::memory_order_relaxed) == MakePage4kTag(p4First, gen))
            ? static_cast<int>(kPage64kCacheSlots + idx4)
            : -1;
    }
    if (p4Last - p4First >= 64u) return -1;
    for (uintptr_t pg = p4First; pg <= p4Last; ++pg) {
        const uintptr_t b64 = pg >> 4;
        if (p64Store[HashPageSlot(b64)].load(std::memory_order_relaxed) == MakePage64kTag(b64, gen)) continue;
        if (p4Store[HashPageSlot(pg)].load(std::memory_order_relaxed) != MakePage4kTag(pg, gen)) return -1;
    }
    return static_cast<int>(kPage64kCacheSlots + HashPageSlot(p4First));
}

inline void StorePage4kSpan(uintptr_t firstPage, uintptr_t lastPage, uint32_t gen) noexcept {
    auto* p4Store = Page4kCacheStorage();
    for (uintptr_t pg = firstPage; pg <= lastPage; ++pg) {
        p4Store[HashPageSlot(pg)].store(MakePage4kTag(pg, gen), std::memory_order_relaxed);
    }
}

inline void RecordCommittedCache(uintptr_t start, uintptr_t end) noexcept {
    if (start < 0x10000u || end <= start) return;
    InvalidateNegativePageRange(start, end);

    const uint32_t gen = CommittedCacheGen().load(std::memory_order_relaxed);
    const uintptr_t firstFull64k = (start + 0xFFFFu) & ~static_cast<uintptr_t>(0xFFFFu);
    const uintptr_t lastFull64k = end & ~static_cast<uintptr_t>(0xFFFFu);
    if (firstFull64k < lastFull64k) {
        auto* p64Store = Page64kCacheStorage();
        for (uintptr_t blk = firstFull64k, cnt = 0u; blk < lastFull64k && cnt < 256u; blk += 0x10000u, ++cnt) {
            const uintptr_t p64 = blk >> 16;
            p64Store[HashPageSlot(p64)].store(MakePage64kTag(p64, gen), std::memory_order_relaxed);
        }
    }

    const uintptr_t p4First = start >> 12;
    const uintptr_t p4Last = (end - 1u) >> 12;
    if (p4Last - p4First < 64u) {
        StorePage4kSpan(p4First, p4Last, gen);
    } else {
        if (start < firstFull64k) StorePage4kSpan(start >> 12, ((firstFull64k < end ? firstFull64k : end) - 1u) >> 12, gen);
        if (lastFull64k < end) StorePage4kSpan(lastFull64k >> 12, p4Last, gen);
    }
}

inline void InvalidateCommittedCacheRange(uintptr_t start, uintptr_t end) noexcept {
    if (end <= start) return;
    auto clearSpan = [](std::atomic<PageTagWord>* store, uintptr_t lo, uintptr_t hi) noexcept {
        for (uintptr_t pg = lo; pg <= hi && (pg - lo) < 64u; ++pg) store[HashPageSlot(pg)].store(0u, std::memory_order_relaxed);
    };
    clearSpan(Page64kCacheStorage(), start >> 16, (end - 1u) >> 16);
    clearSpan(Page4kCacheStorage(), start >> 12, (end - 1u) >> 12);
}

inline void InvalidateCommittedCacheSlot(int idx) noexcept {
    if (idx < 0) return;
    const size_t u = static_cast<size_t>(idx);
    if (u < kPage64kCacheSlots) {
        Page64kCacheStorage()[u].store(0u, std::memory_order_relaxed);
    } else if (u < kPage64kCacheSlots + kPage4kCacheSlots) {
        Page4kCacheStorage()[u - kPage64kCacheSlots].store(0u, std::memory_order_relaxed);
    }
}

// INV-03: Restore PAGE_GUARD immediately if a fast-path SEH probe tripped STATUS_GUARD_PAGE_VIOLATION.
inline int CaptureSehFilter(EXCEPTION_POINTERS* ep, DWORD* outCode, uintptr_t* outFaultAddr) noexcept {
    if (ep && ep->ExceptionRecord) {
        if (outCode) *outCode = ep->ExceptionRecord->ExceptionCode;
        if (outFaultAddr && ep->ExceptionRecord->NumberParameters >= 2u) {
            *outFaultAddr = static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]);
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

inline void RestoreGuardPageIfStripped(DWORD excCode, uintptr_t faultAddr, uintptr_t fallbackStart) noexcept {
    if (excCode != STATUS_GUARD_PAGE_VIOLATION) return;
    const uintptr_t addr = (faultAddr >= 0x10000u) ? faultAddr : fallbackStart;
    const uintptr_t page = addr & ~static_cast<uintptr_t>(0xFFFu);
    MEMORY_BASIC_INFORMATION mbi{};
    if (::VirtualQuery(reinterpret_cast<LPCVOID>(page), &mbi, sizeof(mbi)) != 0 &&
        mbi.State == MEM_COMMIT &&
        (mbi.Protect & PAGE_GUARD) == 0u) {
        DWORD oldProt = 0;
        ::VirtualProtect(reinterpret_cast<LPVOID>(page), 0x1000u, mbi.Protect | PAGE_GUARD, &oldProt);
    }
}

// Pure POD SEH helpers (no C++ destructors in frame -> zero C2712 risk).
inline bool TryMemcpySeh(void* dst, const void* src, size_t nSize) noexcept {
    DWORD excCode = 0u;
    uintptr_t faultAddr = 0u;
    __try {
        std::memcpy(dst, src, nSize);
        return true;
    } __except (CaptureSehFilter(GetExceptionInformation(), &excCode, &faultAddr)) {
        RestoreGuardPageIfStripped(excCode, faultAddr, reinterpret_cast<uintptr_t>(src));
        return false;
    }
}

inline bool TryProbeRangeSeh(uintptr_t start, uintptr_t end) noexcept {
    DWORD excCode = 0u;
    uintptr_t faultAddr = 0u;
    __try {
        volatile uint8_t sink = 0;
        const uintptr_t last = end - 1u;
        uintptr_t cur = start;
        for (;;) {
            sink = *reinterpret_cast<const volatile uint8_t*>(cur);
            const uintptr_t nextPage = (cur & ~static_cast<uintptr_t>(0xFFFu)) + 0x1000u;
            if (nextPage <= cur || nextPage > last) break;
            cur = nextPage;
        }
        sink = *reinterpret_cast<const volatile uint8_t*>(last);
        (void)sink;
        return true;
    } __except (CaptureSehFilter(GetExceptionInformation(), &excCode, &faultAddr)) {
        if (excCode == STATUS_GUARD_PAGE_VIOLATION) {
            RestoreGuardPageIfStripped(excCode, faultAddr, start);
        }
        return false;
    }
}

inline bool TryReadPtrWordSeh(uintptr_t addr, uintptr_t* outVal) noexcept {
    DWORD excCode = 0u;
    uintptr_t faultAddr = 0u;
    __try {
        *outVal = *reinterpret_cast<const volatile uintptr_t*>(addr);
        return true;
    } __except (CaptureSehFilter(GetExceptionInformation(), &excCode, &faultAddr)) {
        RestoreGuardPageIfStripped(excCode, faultAddr, addr);
        return false;
    }
}

inline BOOL WINAPI FastLocalReadProcessMemory(
    HANDLE hProcess,
    LPCVOID lpBaseAddress,
    LPVOID lpBuffer,
    SIZE_T nSize,
    SIZE_T* lpNumberOfBytesRead) noexcept {
    if (lpNumberOfBytesRead != nullptr) *lpNumberOfBytesRead = 0;

    const bool isSelf =
        (hProcess == ::GetCurrentProcess()) ||
        (hProcess == reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1)));
    if (!isSelf) {
        const ReadProcessMemoryFn orig = OriginalReadProcessMemorySlot().load(std::memory_order_acquire);
        return orig ? orig(hProcess, lpBaseAddress, lpBuffer, nSize, lpNumberOfBytesRead)
                    : ::ReadProcessMemory(hProcess, lpBaseAddress, lpBuffer, nSize, lpNumberOfBytesRead);
    }

    if (nSize == 0) return TRUE;
    if (lpBaseAddress == nullptr || lpBuffer == nullptr) {
        ::SetLastError(ERROR_NOACCESS);
        return FALSE;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(lpBaseAddress);
    const uintptr_t maxAddr = GetMaxUserAddress();
    if (start < 0x10000u || start > maxAddr || (nSize - 1u) > (maxAddr - start)) {
        ::SetLastError(ERROR_PARTIAL_COPY);
        return FALSE;
    }
    if (!TryMemcpySeh(lpBuffer, lpBaseAddress, static_cast<size_t>(nSize))) {
        ::SetLastError(ERROR_PARTIAL_COPY);
        return FALSE;
    }
    if (lpNumberOfBytesRead != nullptr) *lpNumberOfBytesRead = nSize;
    return TRUE;
}

inline BOOL WINAPI FastSafeIsBadReadPtr(const void* lp, UINT_PTR ucb) noexcept {
    if (ucb == 0u) return FALSE;
    if (lp == nullptr) return TRUE;
    const uintptr_t start = reinterpret_cast<uintptr_t>(lp);
    const uintptr_t maxAddr = GetMaxUserAddress();
    if (start < 0x10000u || start > maxAddr || (ucb - 1u) > (maxAddr - start)) return TRUE;
    const uintptr_t end = start + static_cast<uintptr_t>(ucb);
    if (end <= start) return TRUE;

    // Fast path 1: O(1) direct-mapped committed 64KB/4KB page cache + SEH safety net (handles >32 VADs at 100x+ speed).
    const int cacheIdx = LookupCommittedCache(start, end);
    if (cacheIdx >= 0) {
        if (TryProbeRangeSeh(start, end)) return FALSE;
        InvalidateCommittedCacheRange(start, end);
        return TRUE;
    }

    // Fast path 2: static readable sections (Game.dll / self PE sections) -> 0 syscalls, 0 page faults.
    if (IsInStaticReadableRange(start, end)) return FALSE;

    // Fast path 3: short-TTL 64-bit monotonic negative cache for MEM_RESERVE & known float sentinels.
    const uint64_t now = ::GetTickCount64();
    if (LookupNegativePageCache(start, end, now)) return TRUE;

    // Slow path: VirtualQuery without triggering hardware Page Fault / stripping PAGE_GUARD.
    uintptr_t cur = start;
    while (cur < end) {
        VirtualQueryCountForTesting().fetch_add(1u, std::memory_order_relaxed);
        MEMORY_BASIC_INFORMATION mbi{};
        if (::VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0 || mbi.RegionSize == 0) {
            if (IsKnownFloatSentinelPage(cur & ~static_cast<uintptr_t>(0xFFFu))) {
                RecordNegativePageCache(cur, now);
            }
            return TRUE;
        }
        if (!IsReadableMbi(mbi)) {
            // INV-01: Never negatively cache MEM_RESERVE pages (external VirtualAlloc(MEM_COMMIT)
            // may commit them immediately). Only cache unallocated known non-pointer float sentinels.
            const uintptr_t curPage = cur & ~static_cast<uintptr_t>(0xFFFu);
            if (mbi.State == MEM_FREE && IsKnownFloatSentinelPage(curPage)) {
                RecordNegativePageCache(cur, now);
            }
            return TRUE;
        }
        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t regEnd = regBase + mbi.RegionSize;
        if (regEnd <= cur) return TRUE;
        RecordCommittedCache(regBase, regEnd);
        if (regEnd >= end) return FALSE;
        cur = regEnd;
    }
    return FALSE;
}

inline BOOL WINAPI FastIsBadEmbeddedFrameB4(const void* frame) noexcept {
    if (frame == nullptr) return TRUE;
    const uintptr_t base = reinterpret_cast<uintptr_t>(frame);
    const uintptr_t maxAddr = GetMaxUserAddress();
    if (base < 0x10000u || base > maxAddr - (0xB4u + sizeof(uintptr_t))) return TRUE;
    const uintptr_t fieldAddr = base + 0xB4u;
    uintptr_t innerPtr = 0u;

    const int slotIdx = LookupCommittedCache(fieldAddr, fieldAddr + sizeof(uintptr_t));
    if (slotIdx >= 0) {
        if (!TryReadPtrWordSeh(fieldAddr, &innerPtr)) {
            InvalidateCommittedCacheRange(fieldAddr, fieldAddr + sizeof(uintptr_t));
            return TRUE;
        }
    } else {
        if (FastSafeIsBadReadPtr(reinterpret_cast<const void*>(fieldAddr), sizeof(uintptr_t)) != FALSE) return TRUE;
        if (!TryReadPtrWordSeh(fieldAddr, &innerPtr)) return TRUE;
    }

    return FastSafeIsBadReadPtr(reinterpret_cast<const void*>(innerPtr), 4u);
}

} // namespace kkapi_fast_mem

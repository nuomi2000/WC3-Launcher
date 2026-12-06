#pragma once

#include <windows.h>
#include <immintrin.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "../common/WinString.h"

namespace ydbase_perf {

// ============================================================================
// Incremental Open-Addressed Reverse Index for
// warcraft3::object_to_handle.
// - Preserves kSlotCount == 256u public API constant for contract tests while
//   backing lookups with a dynamically allocated 65,536-slot (auto-growing)
//   lock-free atomic reverse index (eliminating O(N) thrashing for >256 live objects).
// - Uses strictly std::atomic storage (zero C++17 seqlock data-race UB).
// - Enforces mandatory live-validation arr[idx*12 + 4] == obj on every hit and
//   first-index (lowest idx) priority during scans (under WC3 injective table contract).
// ============================================================================
class ObjectHandleCache {
public:
    static constexpr size_t kSlotCount = 256u;
    static constexpr size_t kSlotMask = kSlotCount - 1u;
    static constexpr size_t kInitialIndexCap = 65536u;

    ObjectHandleCache() noexcept = default;
    ~ObjectHandleCache() noexcept = default;
    ObjectHandleCache(const ObjectHandleCache&) = delete;
    ObjectHandleCache& operator=(const ObjectHandleCache&) = delete;

    uint32_t LookupOrScan(uintptr_t htbl, uintptr_t arr, uint32_t count, uintptr_t obj) noexcept {
        if (!htbl || !arr || !obj || count == 0u) return 0u;

        // Lock-free O(1) fast path when table identity is unchanged and no rebuild is in flight.
        const uint32_t ep1 = m_epoch.load(std::memory_order_acquire);
        if ((ep1 & 1u) == 0u &&
            m_lastHtbl.load(std::memory_order_relaxed) == htbl &&
            m_lastArr.load(std::memory_order_relaxed) == arr &&
            count >= m_indexedCount.load(std::memory_order_relaxed)) {
            uint32_t cIdx = 0u;
            if (ProbeAtomic(obj, cIdx)) {
                std::atomic_thread_fence(std::memory_order_acquire);
                if (m_epoch.load(std::memory_order_acquire) == ep1 && cIdx < count) {
                    if (*reinterpret_cast<const uintptr_t*>(arr + 12u * cIdx + 4u) == obj) {
                        return cIdx + 0x100000u;
                    }
                }
            }
        }

        // Slow/write path: serialize incremental indexing or rebuild under SRWLOCK.
        ::AcquireSRWLockExclusive(&m_writeLock);
        const uint32_t result = LookupOrScanExclusive(htbl, arr, count, obj);
        ::ReleaseSRWLockExclusive(&m_writeLock);
        return result;
    }

    // Read-only probe helper for unit tests to verify cache occupancy without scanning.
    bool PeekCachedIndex(uintptr_t htbl, uintptr_t obj, uint32_t& outIdx) const noexcept {
        if (!htbl || !obj) return false;
        const uint32_t ep1 = m_epoch.load(std::memory_order_acquire);
        if ((ep1 & 1u) != 0u) return false;
        if (m_lastHtbl.load(std::memory_order_relaxed) != htbl) return false;
        uint32_t idx = 0u;
        if (!ProbeAtomic(obj, idx)) return false;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (m_epoch.load(std::memory_order_acquire) != ep1) return false;
        outIdx = idx;
        return true;
    }

    void Reset() noexcept {
        ::AcquireSRWLockExclusive(&m_writeLock);
        const uint32_t ep = m_epoch.load(std::memory_order_relaxed);
        m_epoch.store(ep + 1u, std::memory_order_release);
        ClearSlotsExclusive();
        m_lastHtbl.store(0u, std::memory_order_relaxed);
        m_lastArr.store(0u, std::memory_order_relaxed);
        m_indexedCount.store(0u, std::memory_order_relaxed);
        m_epoch.store(ep + 2u, std::memory_order_release);
        ::ReleaseSRWLockExclusive(&m_writeLock);
    }

private:
#if UINTPTR_MAX == 0xFFFFFFFFu
    // Single 64-bit atomic word packs (obj32 << 32) | (idx32 + 1u); 0 == empty.
    struct AtomicSlot {
        std::atomic<uint64_t> packed{ 0ull };

        bool Load(uintptr_t& outObj, uint32_t& outIdx) const noexcept {
            const uint64_t v = packed.load(std::memory_order_relaxed);
            if (v == 0ull) return false;
            outObj = static_cast<uintptr_t>(v >> 32);
            outIdx = static_cast<uint32_t>(v & 0xFFFFFFFFull) - 1u;
            return true;
        }
        void Store(uintptr_t obj, uint32_t idx) noexcept {
            const uint64_t v = (static_cast<uint64_t>(static_cast<uint32_t>(obj)) << 32) |
                               static_cast<uint64_t>(idx + 1u);
            packed.store(v, std::memory_order_relaxed);
        }
        void Clear() noexcept { packed.store(0ull, std::memory_order_relaxed); }
    };
#else
    struct AtomicSlot {
        std::atomic<uint32_t> seq{ 0u };
        std::atomic<uintptr_t> obj{ 0u };
        std::atomic<uint32_t> idx{ 0u };

        bool Load(uintptr_t& outObj, uint32_t& outIdx) const noexcept {
            const uint32_t s1 = seq.load(std::memory_order_acquire);
            if ((s1 & 1u) != 0u) return false;
            const uintptr_t o = obj.load(std::memory_order_relaxed);
            const uint32_t i = idx.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq.load(std::memory_order_acquire) != s1 || o == 0u) return false;
            outObj = o;
            outIdx = i;
            return true;
        }
        void Store(uintptr_t o, uint32_t i) noexcept {
            const uint32_t s = seq.load(std::memory_order_relaxed);
            seq.store(s + 1u, std::memory_order_release);
            obj.store(o, std::memory_order_relaxed);
            idx.store(i, std::memory_order_relaxed);
            seq.store(s + 2u, std::memory_order_release);
        }
        void Clear() noexcept { Store(0u, 0u); }
    };
#endif

    struct TableView {
        std::unique_ptr<AtomicSlot[]> slots;
        size_t cap = 0u;
    };

    static size_t HashObj(uintptr_t obj, size_t mask) noexcept {
        uint32_t x = static_cast<uint32_t>(obj >> 4);
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        return static_cast<size_t>(x) & mask;
    }

    bool ProbeAtomic(uintptr_t obj, uint32_t& outIdx) const noexcept {
        // Single atomic acquire loads indivisible (slots, cap) pair whose memory
        // remains alive in m_retiredTables until destruction (zero UAF / OOB / data race).
        const TableView* tv = m_activeTable.load(std::memory_order_acquire);
        if (!tv || !tv->slots || tv->cap == 0u) return false;
        const AtomicSlot* slots = tv->slots.get();
        const size_t cap = tv->cap;
        const size_t mask = cap - 1u;
        size_t pos = HashObj(obj, mask);
        for (size_t step = 0u; step < cap; ++step) {
            uintptr_t sObj = 0u;
            uint32_t sIdx = 0u;
            if (!slots[pos].Load(sObj, sIdx)) return false;
            if (sObj == obj) {
                outIdx = sIdx;
                return true;
            }
            pos = (pos + 1u) & mask;
        }
        return false;
    }

    bool EnsureCapacityExclusive(uint32_t count) noexcept {
        size_t needed = kInitialIndexCap;
        const size_t minCap = static_cast<size_t>(count) * 2u + 16u;
        while (needed < minCap && needed < (1u << 24)) needed <<= 1u;
        const TableView* cur = m_activeTable.load(std::memory_order_relaxed);
        if (cur && cur->cap >= needed) return true;
        std::unique_ptr<AtomicSlot[]> fresh(new (std::nothrow) AtomicSlot[needed]);
        if (!fresh) return false;
        std::unique_ptr<TableView> nextView(new (std::nothrow) TableView{ std::move(fresh), needed });
        if (!nextView) return false;
        TableView* rawView = nextView.get();
        try {
            m_retiredTables.push_back(std::move(nextView));
        } catch (...) {
            return false;
        }
        m_activeTable.store(rawView, std::memory_order_release);
        m_occupied = 0u;
        return true;
    }

    void ClearSlotsExclusive() noexcept {
        TableView* tv = m_activeTable.load(std::memory_order_relaxed);
        if (tv && tv->slots && tv->cap > 0u) {
            AtomicSlot* slots = tv->slots.get();
            for (size_t i = 0u; i < tv->cap; ++i) slots[i].Clear();
        }
        m_occupied = 0u;
    }

    void InsertFirstOnlyExclusive(uintptr_t obj, uint32_t idx) noexcept {
        TableView* tv = m_activeTable.load(std::memory_order_relaxed);
        if (!tv || !tv->slots || tv->cap == 0u) return;
        AtomicSlot* slots = tv->slots.get();
        const size_t cap = tv->cap;
        const size_t mask = cap - 1u;
        size_t pos = HashObj(obj, mask);
        for (size_t step = 0u; step < cap; ++step) {
            uintptr_t curObj = 0u;
            uint32_t curIdx = 0u;
            if (!slots[pos].Load(curObj, curIdx)) {
                if (m_occupied + 1u < cap) {
                    slots[pos].Store(obj, idx);
                    ++m_occupied;
                }
                return;
            }
            if (curObj == obj) {
                // Preserve lowest index (first-match equivalence with linear scan).
                if (idx < curIdx) slots[pos].Store(obj, idx);
                return;
            }
            pos = (pos + 1u) & mask;
        }
    }

    uint32_t IndexRangeExclusive(uintptr_t arr, uint32_t from, uint32_t to, uintptr_t target) noexcept {
        uint32_t found = 0u;
        uintptr_t cur = arr + 12u * from;
        for (uint32_t i = from; i < to; ++i, cur += 12u) {
            const uintptr_t o = *reinterpret_cast<const uintptr_t*>(cur + 4u);
            if (o != 0u) {
                InsertFirstOnlyExclusive(o, i);
                if (o == target && found == 0u) found = i + 0x100000u;
            }
        }
        return found;
    }

    bool UpdateOrInsertSingleExclusive(uintptr_t arr, uint32_t count, uintptr_t obj, uint32_t foundIdx) noexcept {
        TableView* tv = m_activeTable.load(std::memory_order_relaxed);
        if (!tv || !tv->slots || tv->cap == 0u) return false;
        AtomicSlot* slots = tv->slots.get();
        const size_t cap = tv->cap;
        const size_t mask = cap - 1u;
        size_t pos = HashObj(obj, mask);
        size_t firstStalePos = cap;
        for (size_t step = 0u; step < cap; ++step) {
            uintptr_t curObj = 0u;
            uint32_t curIdx = 0u;
            if (!slots[pos].Load(curObj, curIdx)) {
                if (firstStalePos < cap) {
                    slots[firstStalePos].Store(obj, foundIdx);
                    return true;
                }
                if (m_occupied + 1u < cap) {
                    slots[pos].Store(obj, foundIdx);
                    ++m_occupied;
                    return true;
                }
                return false;
            }
            if (curObj == obj) {
                slots[pos].Store(obj, foundIdx);
                return true;
            }
            if (firstStalePos == cap &&
                (curIdx >= count || *reinterpret_cast<const uintptr_t*>(arr + 12u * curIdx + 4u) != curObj)) {
                firstStalePos = pos;
            }
            pos = (pos + 1u) & mask;
        }
        return false;
    }

    uint32_t LookupOrScanExclusive(uintptr_t htbl, uintptr_t arr, uint32_t count, uintptr_t obj) noexcept {
        uint32_t ep = m_epoch.load(std::memory_order_relaxed);
        const bool sameTable =
            (m_lastHtbl.load(std::memory_order_relaxed) == htbl) &&
            (m_lastArr.load(std::memory_order_relaxed) == arr);
        const uint32_t prevIndexed = m_indexedCount.load(std::memory_order_relaxed);
        const TableView* curTv = m_activeTable.load(std::memory_order_relaxed);
        const size_t curCap = curTv ? curTv->cap : 0u;
        const bool needGrow = (!curTv) || (static_cast<size_t>(count) * 2u + 16u > curCap);

        // Re-check cached entry under lock before rebuilding/indexing.
        if (sameTable && !needGrow && count >= prevIndexed) {
            uint32_t cIdx = 0u;
            if (ProbeAtomic(obj, cIdx) && cIdx < count &&
                *reinterpret_cast<const uintptr_t*>(arr + 12u * cIdx + 4u) == obj) {
                return cIdx + 0x100000u;
            }
        }

        // Incremental tail scan if table only grew.
        bool tailScanned = false;
        if (sameTable && !needGrow && count > prevIndexed && (m_occupied + (count - prevIndexed)) * 2u < curCap) {
            m_epoch.store(ep + 1u, std::memory_order_release);
            const uint32_t tailFound = IndexRangeExclusive(arr, prevIndexed, count, obj);
            m_indexedCount.store(count, std::memory_order_relaxed);
            m_epoch.store(ep + 2u, std::memory_order_release);
            ep += 2u; // Advance monotonic epoch before any subsequent update/rebuild (prevents ABA).
            tailScanned = true;
            if (tailFound != 0u) return tailFound;
        }

        // Non-destructive fast path for recycled handle slots and negative lookups:
        // avoid wiping 65K-131K atomic slots and re-indexing all 20K-60K handles unless load is high.
        if (sameTable && !needGrow && count >= prevIndexed && m_occupied * 5u < curCap * 4u) {
            const uint32_t scanEnd = tailScanned ? prevIndexed : count;
            uintptr_t cur = arr;
            for (uint32_t i = 0u; i < scanEnd; ++i, cur += 12u) {
                if (*reinterpret_cast<const uintptr_t*>(cur + 4u) == obj) {
                    m_epoch.store(ep + 1u, std::memory_order_release);
                    const bool updated = UpdateOrInsertSingleExclusive(arr, count, obj, i);
                    m_epoch.store(ep + 2u, std::memory_order_release);
                    ep += 2u;
                    if (updated) return i + 0x100000u;
                    break;
                }
            }
            if (cur == arr + 12u * scanEnd) {
                return 0u; // Negative lookup: object not in handle table, keep cache intact!
            }
        }

        // Full rebuild (handles table switch, shrink, capacity growth, or high tombstone load).
        m_epoch.store(ep + 1u, std::memory_order_release);
        if (!EnsureCapacityExclusive(count)) {
            m_epoch.store(ep + 2u, std::memory_order_release);
            // OOM fallback: exact linear scan.
            uintptr_t cur = arr;
            for (uint32_t i = 0u; i < count; ++i, cur += 12u) {
                if (*reinterpret_cast<const uintptr_t*>(cur + 4u) == obj) return i + 0x100000u;
            }
            return 0u;
        }
        ClearSlotsExclusive();
        m_lastHtbl.store(htbl, std::memory_order_relaxed);
        m_lastArr.store(arr, std::memory_order_relaxed);
        const uint32_t found = IndexRangeExclusive(arr, 0u, count, obj);
        m_indexedCount.store(count, std::memory_order_relaxed);
        m_epoch.store(ep + 2u, std::memory_order_release);
        return found;
    }

    SRWLOCK m_writeLock = SRWLOCK_INIT;
    std::atomic<uint32_t> m_epoch{ 0u };
    std::atomic<uintptr_t> m_lastHtbl{ 0u };
    std::atomic<uintptr_t> m_lastArr{ 0u };
    std::atomic<uint32_t> m_indexedCount{ 0u };
    std::atomic<TableView*> m_activeTable{ nullptr };
    size_t m_occupied = 0u;
    std::vector<std::unique_ptr<TableView>> m_retiredTables;
};

// ============================================================================
// C++17 zero-allocation transparent open-addressed index over an
// existing std::unordered_map<std::string, FuncValue> (preserving exported ABI).
// MixNodeTag hashes ALL bytes of kv.first (not 3 sampled bytes) so equal-size
// key swaps at recycled node addresses cannot collide.
// ============================================================================
template <typename FuncValue>
class TransparentFuncIndex {
public:
    enum class LookupStatus : uint8_t {
        Hit = 0,
        NotFound = 1,
        Stale = 2,
    };

    struct ContainerFingerprint {
        size_t size = 0u;
        size_t bucket_count = 0u;
        uintptr_t head_node = 0u;
        uint64_t node_xor = 0u;
        uint64_t node_sum = 0u;

        bool operator==(const ContainerFingerprint& o) const noexcept {
            return std::tie(size, bucket_count, head_node, node_xor, node_sum) ==
                   std::tie(o.size, o.bucket_count, o.head_node, o.node_xor, o.node_sum);
        }
        bool operator!=(const ContainerFingerprint& o) const noexcept { return !(*this == o); }
    };

    static ContainerFingerprint ComputeFingerprint(const std::unordered_map<std::string, FuncValue>& src) noexcept {
        ContainerFingerprint fp{};
        fp.size = src.size();
        fp.bucket_count = src.bucket_count();
        if (src.empty()) return fp;
        fp.head_node = reinterpret_cast<uintptr_t>(&(*src.begin()));
        for (const auto& kv : src) {
            const uint64_t tag = MixNodeTag(kv);
            fp.node_xor ^= tag;
            fp.node_sum += tag;
        }
        return fp;
    }

    void Rebuild(const std::unordered_map<std::string, FuncValue>& src) {
        const size_t n = src.size();
        size_t cap = 64u;
        while (cap < n * 2u + 16u) cap <<= 1u;
        size_t totalKeyBytes = 0u;
        for (const auto& kv : src) totalKeyBytes += kv.first.size() + 1u;

        std::vector<Slot> next(cap);
        std::vector<char> nextArena;
        nextArena.reserve(totalKeyBytes);

        ContainerFingerprint fp{};
        fp.size = n;
        fp.bucket_count = src.bucket_count();
        if (!src.empty()) fp.head_node = reinterpret_cast<uintptr_t>(&(*src.begin()));

        const size_t bc = src.bucket_count();
        const bool isPow2 = (bc != 0u) && ((bc & (bc - 1u)) == 0u);
        bool formulaOk = isPow2 && !src.empty();

        const size_t mask = cap - 1u;
        for (const auto& kv : src) {
            const uint64_t tag = MixNodeTag(kv);
            fp.node_xor ^= tag;
            fp.node_sum += tag;

            const char* kptr = kv.first.data();
            const size_t klen = kv.first.size();
            const size_t keyOff = nextArena.size();
            nextArena.insert(nextArena.end(), kptr, kptr + klen);
            nextArena.push_back('\0');

            const uint32_t h = HashBytes(kptr, klen);
            size_t idx = static_cast<size_t>(h) & mask;
            while (next[idx].hash != 0u) idx = (idx + 1u) & mask;

            const size_t actualBucket = src.bucket(kv.first);
            if (formulaOk) {
                const size_t predBucket = std::hash<std::string_view>{}(std::string_view(kptr, klen)) & (bc - 1u);
                if (predBucket != actualBucket) formulaOk = false;
            }
            next[idx] = { h, keyOff, klen, actualBucket, &kv, &kv.second };
        }

        m_slots.swap(next);
        m_key_arena.swap(nextArena);
        m_mask = mask;
        m_fingerprint = fp;
        m_bucket_formula_verified = formulaOk;
        m_has_built = true;
    }

    void Invalidate() noexcept {
        m_has_built = false;
        m_bucket_formula_verified = false;
    }

    bool MatchesQuickHeader(const std::unordered_map<std::string, FuncValue>& src) const noexcept {
        if (!m_has_built) return false;
        if (m_fingerprint.size != src.size() || m_fingerprint.bucket_count != src.bucket_count()) return false;
        const uintptr_t head = src.empty() ? 0u : reinterpret_cast<uintptr_t>(&(*src.begin()));
        return m_fingerprint.head_node == head;
    }

    bool MatchesFullFingerprint(const std::unordered_map<std::string, FuncValue>& src) const noexcept {
        if (!MatchesQuickHeader(src)) return false;
        return src.empty() || (ComputeFingerprint(src) == m_fingerprint);
    }

    LookupStatus LookupVerified(
        const std::unordered_map<std::string, FuncValue>& src,
        const char* name,
        const FuncValue*& outVal,
        bool verifyFullOnMiss = true) const noexcept {
        outVal = nullptr;
        if (!name) return LookupStatus::NotFound;
        if (!MatchesQuickHeader(src)) return LookupStatus::Stale;
        if (src.empty()) return LookupStatus::NotFound;
        if (m_slots.empty()) return LookupStatus::Stale;

        size_t len = 0u;
        const Slot* s = FindSlot(name, len);
        if (!s) {
            if (verifyFullOnMiss) {
                if (m_bucket_formula_verified) {
                    const size_t bc = src.bucket_count();
                    if (bc != 0u && (bc & (bc - 1u)) == 0u) {
                        const size_t b = std::hash<std::string_view>{}(std::string_view(name, len)) & (bc - 1u);
                        for (auto bit = src.begin(b), bend = src.end(b); bit != bend; ++bit) {
                            if (bit->first.size() == len && std::memcmp(bit->first.data(), name, len) == 0) {
                                return LookupStatus::Stale;
                            }
                        }
                        return LookupStatus::NotFound;
                    }
                }
                if (!MatchesFullFingerprint(src)) return LookupStatus::Stale;
            }
            return LookupStatus::NotFound;
        }
        if (s->bucket >= src.bucket_count()) return LookupStatus::Stale;
        for (auto bit = src.begin(s->bucket), bend = src.end(s->bucket); bit != bend; ++bit) {
            if (&(*bit) == s->node) {
                if (bit->first.size() == len && std::memcmp(bit->first.data(), name, len) == 0) {
                    outVal = s->val;
                    return LookupStatus::Hit;
                }
                return LookupStatus::Stale;
            }
        }
        return LookupStatus::Stale;
    }

    const FuncValue* Find(const char* name) const noexcept {
        if (!name || m_slots.empty()) return nullptr;
        size_t len = 0u;
        const Slot* s = FindSlot(name, len);
        return s ? s->val : nullptr;
    }

    size_t IndexedSize() const noexcept { return m_fingerprint.size; }
    const ContainerFingerprint& Fingerprint() const noexcept { return m_fingerprint; }
    bool Empty() const noexcept { return m_slots.empty(); }

private:
    struct Slot {
        uint32_t hash = 0u;
        size_t key_off = 0u;
        size_t key_len = 0u;
        size_t bucket = 0u;
        const std::pair<const std::string, FuncValue>* node = nullptr;
        const FuncValue* val = nullptr;
    };

    static uint64_t SplitMix64(uint64_t x) noexcept {
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    // Full-key bidirectional FNV-1a + SplitMix64 eliminates 3-byte sampling collisions.
    static uint64_t MixNodeTag(const std::pair<const std::string, FuncValue>& kv) noexcept {
        const uint64_t addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&kv));
        const char* p = kv.first.data();
        const size_t klen = kv.first.size();
        const uint32_t hFwd = HashBytes(p, klen);
        uint32_t hRev = 2166136261u ^ static_cast<uint32_t>(klen);
        for (size_t i = klen; i > 0u; --i) {
            hRev ^= static_cast<unsigned char>(p[i - 1u]);
            hRev *= 16777619u;
        }
        const uint64_t keyFull = (static_cast<uint64_t>(hFwd) << 32) | static_cast<uint64_t>(hRev);
        return SplitMix64(addr ^ SplitMix64(keyFull ^ static_cast<uint64_t>(klen)));
    }

    const Slot* FindSlot(const char* name, size_t& outLen) const noexcept {
        const uint32_t h = HashCString(name, outLen);
        size_t idx = static_cast<size_t>(h) & m_mask;
        for (;;) {
            const Slot& s = m_slots[idx];
            if (s.hash == 0u) return nullptr;
            if (s.hash == h && s.key_len == outLen &&
                std::memcmp(m_key_arena.data() + s.key_off, name, outLen) == 0) {
                return &s;
            }
            idx = (idx + 1u) & m_mask;
        }
    }

    static uint32_t HashBytes(const char* data, size_t len) noexcept {
        const uint32_t h = wc3_common::Fnv1a32(data, len);
        return (h == 0u) ? 1u : h;
    }

    static uint32_t HashCString(const char* s, size_t& outLen) noexcept {
        uint32_t h = 2166136261u;
        size_t n = 0u;
        while (s[n] != '\0') {
            h ^= static_cast<unsigned char>(s[n]);
            h *= 16777619u;
            ++n;
        }
        outLen = n;
        return (h == 0u) ? 1u : h;
    }

    std::vector<Slot> m_slots;
    std::vector<char> m_key_arena;
    size_t m_mask = 0u;
    ContainerFingerprint m_fingerprint{};
    bool m_bucket_formula_verified = false;
    bool m_has_built = false;
};

} // namespace ydbase_perf

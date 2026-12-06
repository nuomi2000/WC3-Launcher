#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace yd_jass_api_damage {

static constexpr uint32_t kWar3Version127a = 0x1B58u;
static constexpr uintptr_t kModifyLifeVtableOffsetLegacy = 0x120u;
static constexpr uintptr_t kModifyLifeVtableOffset127a = 0x128u;

struct DamageDataRecord {
    uintptr_t target_unit = 0;
    bool is_physical = false, amount_modified = false, amount_applied = false;
    uintptr_t damage_info = 0;
    uint32_t old_amount = 0, new_amount = 0;
};
using TriggerMap = std::unordered_map<uintptr_t, uintptr_t>;
using DamageStack = std::deque<DamageDataRecord>;

// Zero-allocation contiguous inline stack for damage re-entrancy (avoids MSVC 1-element/block std::deque).
class FastDamageStack {
public:
    static constexpr size_t kInlineCap = 64u;
    bool empty() const noexcept { return count_ == 0u; }
    size_t size() const noexcept { return count_; }
    DamageDataRecord& back() noexcept {
        return (count_ <= kInlineCap) ? inline_[count_ - 1u] : overflow_[count_ - kInlineCap - 1u];
    }
    const DamageDataRecord& back() const noexcept {
        return (count_ <= kInlineCap) ? inline_[count_ - 1u] : overflow_[count_ - kInlineCap - 1u];
    }
    void push_back(const DamageDataRecord& rec) {
        if (count_ < kInlineCap) {
            inline_[count_++] = rec;
        } else {
            overflow_.push_back(rec);
            ++count_;
        }
    }
    void pop_back() noexcept {
        if (count_ == 0u) return;
        if (count_ > kInlineCap && !overflow_.empty()) overflow_.pop_back();
        --count_;
    }
    void clear() noexcept {
        count_ = 0u;
        overflow_.clear();
    }
private:
    DamageDataRecord inline_[kInlineCap]{};
    std::vector<DamageDataRecord> overflow_;
    size_t count_ = 0u;
};
static constexpr long kSehExec = 1;

inline uint32_t ReadUnalignedU32(const uint8_t* p) noexcept {
    uint32_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

inline size_t ScanDamageFunctionSpanFromBytes(const uint8_t* code, size_t max_bytes) noexcept {
    if (!code || max_bytes == 0u) return 0u;
    const size_t scan_end = max_bytes > 0x900u ? 0x900u : max_bytes;
    for (size_t i = 0x40u; i + 4u <= scan_end; ++i) {
        const uint32_t w = ReadUnalignedU32(code + i);
        if (w == 0xCCCCCCCCu || w == 0x90909090u) return i;
    }
    return scan_end;
}

inline uintptr_t ScanModifyLifeVtableOffsetFromBytes(const uint8_t* code, size_t max_bytes) noexcept {
    if (!code || max_bytes < 11u) return 0;
    const size_t scan_end = ScanDamageFunctionSpanFromBytes(code, max_bytes);
    uintptr_t found_disp = 0;
    for (size_t i = 0; i + 11u <= scan_end; ++i) {
        size_t xor_len = 0;
        if (code[i] == 0x35u && ReadUnalignedU32(code + i + 1u) == 0x80000000u) xor_len = 5u;
        else if (i + 6u <= scan_end && code[i] == 0x81u && (code[i + 1] & 0xF8u) == 0xF0u &&
                 ReadUnalignedU32(code + i + 2u) == 0x80000000u) xor_len = 6u;
        if (xor_len == 0u) continue;
        const size_t look_end = (i + xor_len + 36u < scan_end) ? (i + xor_len + 36u) : scan_end;
        for (size_t j = i + xor_len; j + 6u <= look_end; ++j) {
            if (code[j] == 0xFFu && (code[j + 1] & 0xF8u) == 0x90u) {
                const uint32_t disp = ReadUnalignedU32(code + j + 2u);
                if (disp >= 0x100u && disp <= 0x200u && (disp & 3u) == 0u) {
                    if (found_disp != 0 && found_disp != static_cast<uintptr_t>(disp)) return 0;
                    found_disp = static_cast<uintptr_t>(disp);
                    break;
                }
            }
        }
    }
    return found_disp;
}

inline uintptr_t FallbackModifyLifeVtableOffset(uint32_t war3_version) noexcept {
    return (war3_version >= kWar3Version127a) ? kModifyLifeVtableOffset127a : kModifyLifeVtableOffsetLegacy;
}

inline size_t ClampAvailCodeBytes(uintptr_t fn_addr, uintptr_t text_end, size_t cap) noexcept {
    if (text_end <= fn_addr) return cap;
    const size_t avail = static_cast<size_t>(text_end - fn_addr);
    return avail < cap ? avail : cap;
}

inline size_t SafeCopyCodeBytes(uintptr_t fn_addr, uintptr_t text_end, uint8_t* out_buf, size_t cap) noexcept {
    if (fn_addr < 0x10000u || !out_buf || cap == 0u) return 0;
    const size_t to_copy = ClampAvailCodeBytes(fn_addr, text_end, cap);
    if (to_copy < 11u) return 0;
    __try { memcpy(out_buf, reinterpret_cast<const void*>(fn_addr), to_copy); return to_copy; }
    __except (kSehExec) { return 0; }
}

inline uintptr_t ResolveModifyLifeVtableOffset(uintptr_t damage_fn_addr, uintptr_t text_end, uint32_t war3_version) noexcept {
    uint8_t buf[0x900]{};
    const size_t copied = SafeCopyCodeBytes(damage_fn_addr, text_end, buf, sizeof(buf));
    const uintptr_t scanned = (copied >= 11u) ? ScanModifyLifeVtableOffsetFromBytes(buf, copied) : 0u;
    return scanned ? scanned : FallbackModifyLifeVtableOffset(war3_version);
}

inline size_t ResolveDamageFunctionSpan(uintptr_t damage_fn_addr, uintptr_t text_end) noexcept {
    constexpr size_t kDefaultSpan = 0x900u;
    if (damage_fn_addr < 0x10000u) return kDefaultSpan;
    uint8_t buf[kDefaultSpan]{};
    const size_t copied = SafeCopyCodeBytes(damage_fn_addr, text_end, buf, sizeof(buf));
    if (copied < 0x44u) return ClampAvailCodeBytes(damage_fn_addr, text_end, kDefaultSpan);
    const size_t span = ScanDamageFunctionSpanFromBytes(buf, copied);
    return span > 0u ? span : kDefaultSpan;
}

inline bool IsReturnAddressInDamageRange(uintptr_t ret_addr, uintptr_t real_damage_fn, size_t span = 0x900u) noexcept {
    return ret_addr >= 0x10000u && real_damage_fn >= 0x10000u && span > 0u &&
           ret_addr >= real_damage_fn && static_cast<size_t>(ret_addr - real_damage_fn) < span;
}

inline bool SafeReadUintptr(uintptr_t addr, uintptr_t& out) noexcept {
    if (addr < 0x10000u) return false;
    __try { out = *reinterpret_cast<const volatile uintptr_t*>(addr); return true; }
    __except (kSehExec) { return false; }
}

using CodeRangeValidatorFn = bool (*)(uintptr_t fn_addr) noexcept;

struct TriggerHookPolicy {
    uintptr_t damage_vtbl_entry = 0, fake_damage_fn = 0, fake_trigger_fn = 0, real_damage_fn = 0;
    uintptr_t trigger_vtable_offset = kModifyLifeVtableOffset127a;
    uintptr_t valid_code_beg = 0, valid_code_end = 0;
    CodeRangeValidatorFn fallback_code_validator = nullptr;
};

inline bool IsValidResolvedTriggerFn(uintptr_t fn, uintptr_t fake_dmg, uintptr_t fake_trg, uintptr_t real_dmg) noexcept {
    return fn >= 0x10000u && fn != fake_dmg && fn != fake_trg && fn != real_dmg;
}

inline bool IsAllowedRealTriggerTarget(uintptr_t fn, const TriggerHookPolicy& policy) noexcept {
    if (!IsValidResolvedTriggerFn(fn, policy.fake_damage_fn, policy.fake_trigger_fn, policy.real_damage_fn)) return false;
    if (policy.valid_code_beg != 0 && policy.valid_code_end > policy.valid_code_beg) {
        return fn >= policy.valid_code_beg && fn < policy.valid_code_end;
    }
    return policy.fallback_code_validator ? policy.fallback_code_validator(fn) : true;
}

template <typename ReplaceFn>
inline bool EnsureTriggerHookForVtable(
    uintptr_t vtbl, const TriggerHookPolicy& policy, std::mutex& map_mutex,
    TriggerMap& real_map, std::atomic<uintptr_t>& last_real, ReplaceFn&& replace_fn) {
    if (vtbl < 0x10000u || policy.trigger_vtable_offset == 0u || policy.fake_trigger_fn < 0x10000u ||
        vtbl > UINTPTR_MAX - policy.trigger_vtable_offset) return false;
    const uintptr_t vtable_slot = vtbl + policy.trigger_vtable_offset;
    if (policy.damage_vtbl_entry != 0 && vtable_slot == policy.damage_vtbl_entry) return false;

    auto inspect = [&](uintptr_t& cur) -> int {
        if (!SafeReadUintptr(vtable_slot, cur)) return 0;
        if (cur == policy.fake_trigger_fn) return 1;
        return IsAllowedRealTriggerTarget(cur, policy) ? 2 : 0;
    };
    uintptr_t cur_slot = 0;
    int st = inspect(cur_slot);
    if (st != 2) return st == 1;

    std::lock_guard<std::mutex> lock(map_mutex);
    if ((st = inspect(cur_slot)) != 2) return st == 1;

    const auto existing_it = real_map.find(vtbl);
    const bool had_existing = (existing_it != real_map.end());
    const uintptr_t existing_val = had_existing ? existing_it->second : 0;
    const uintptr_t prev_last = last_real.load(std::memory_order_relaxed);
    auto record = [&](uintptr_t fn) { real_map[vtbl] = fn; last_real.store(fn, std::memory_order_release); };

    record(cur_slot);
    const uintptr_t prev = replace_fn(vtable_slot, policy.fake_trigger_fn);
    if (prev == 0) {
        uintptr_t after_slot = 0;
        if (!SafeReadUintptr(vtable_slot, after_slot) || after_slot != policy.fake_trigger_fn) {
            if (had_existing) real_map[vtbl] = existing_val;
            else real_map.erase(vtbl);
            last_real.store(prev_last, std::memory_order_release);
        }
        return false;
    }
    if (prev != cur_slot && IsAllowedRealTriggerTarget(prev, policy)) record(prev);
    return true;
}

inline uintptr_t LookupTriggerMap(uintptr_t vtbl, std::mutex& map_mutex, const TriggerMap& real_map) {
    std::lock_guard<std::mutex> lock(map_mutex);
    const auto it = real_map.find(vtbl);
    return (it != real_map.end()) ? it->second : 0u;
}

inline uintptr_t ResolveRealTriggerTarget(
    uintptr_t ths, uintptr_t fake_dmg, uintptr_t fake_trg, uintptr_t real_dmg,
    std::mutex& map_mutex, const TriggerMap& real_map, const std::atomic<uintptr_t>& last_real) {
    uintptr_t vtbl = 0;
    uintptr_t real_fn = (ths >= 0x10000u && SafeReadUintptr(ths, vtbl) && vtbl >= 0x10000u)
        ? LookupTriggerMap(vtbl, map_mutex, real_map) : 0u;
    if (!real_fn) real_fn = last_real.load(std::memory_order_acquire);
    return IsValidResolvedTriggerFn(real_fn, fake_dmg, fake_trg, real_dmg) ? real_fn : 0u;
}

// 64-bit packed atomic slot on x86 (SRWLOCK on x64).
class LockFreeVtableTriggerCache {
public:
    static constexpr size_t kSlots = 8u;

    uintptr_t Lookup(uintptr_t vtbl) const noexcept {
        if (vtbl < 0x10000u) return 0;
#if defined(_M_IX86) || defined(__i386__)
        const uint32_t key = static_cast<uint32_t>(vtbl);
        for (const auto& s : slots_) {
            const uint64_t packed = s.load(std::memory_order_acquire);
            if (packed == 0ull) break;
            if (static_cast<uint32_t>(packed >> 32) == key) return static_cast<uintptr_t>(static_cast<uint32_t>(packed));
        }
        return 0;
#else
        ::AcquireSRWLockShared(&lock_);
        uintptr_t result = 0;
        for (const auto& e : entries_) if (e.vtbl == vtbl) { result = e.real_fn; break; }
        ::ReleaseSRWLockShared(&lock_);
        return result;
#endif
    }

    void Insert(uintptr_t vtbl, uintptr_t real_fn) noexcept {
        if (vtbl < 0x10000u || real_fn < 0x10000u) return;
#if defined(_M_IX86) || defined(__i386__)
        const uint32_t key = static_cast<uint32_t>(vtbl);
        const uint64_t desired = (static_cast<uint64_t>(key) << 32) | static_cast<uint32_t>(real_fn);
        for (auto& s : slots_) {
            uint64_t cur = s.load(std::memory_order_acquire);
            while (static_cast<uint32_t>(cur >> 32) == key || cur == 0ull) {
                if (s.compare_exchange_weak(cur, desired, std::memory_order_acq_rel, std::memory_order_acquire)) return;
            }
        }
#else
        ::AcquireSRWLockExclusive(&lock_);
        for (auto& e : entries_) if (e.vtbl == vtbl || e.vtbl == 0u) { e = { vtbl, real_fn }; break; }
        ::ReleaseSRWLockExclusive(&lock_);
#endif
    }

    void Clear() noexcept {
#if defined(_M_IX86) || defined(__i386__)
        for (auto& s : slots_) s.store(0ull, std::memory_order_release);
#else
        ::AcquireSRWLockExclusive(&lock_);
        for (auto& e : entries_) e = { 0u, 0u };
        ::ReleaseSRWLockExclusive(&lock_);
#endif
    }

private:
#if defined(_M_IX86) || defined(__i386__)
    std::atomic<uint64_t> slots_[kSlots]{};
#else
    struct Entry { uintptr_t vtbl = 0, real_fn = 0; };
    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    Entry entries_[kSlots]{};
#endif
};

inline uintptr_t ResolveRealTriggerTargetCached(
    uintptr_t ths, uintptr_t fake_dmg, uintptr_t fake_trg, uintptr_t real_dmg,
    LockFreeVtableTriggerCache& cache, std::mutex& map_mutex,
    const TriggerMap& real_map, const std::atomic<uintptr_t>& last_real) {
    auto valid = [&](uintptr_t fn) noexcept { return IsValidResolvedTriggerFn(fn, fake_dmg, fake_trg, real_dmg); };
    uintptr_t vtbl = 0;
    if (ths >= 0x10000u && SafeReadUintptr(ths, vtbl) && vtbl >= 0x10000u) {
        if (const uintptr_t cached = cache.Lookup(vtbl); valid(cached)) return cached;
        if (const uintptr_t from_map = LookupTriggerMap(vtbl, map_mutex, real_map); valid(from_map)) {
            cache.Insert(vtbl, from_map);
            return from_map;
        }
    }
    const uintptr_t fallback = last_real.load(std::memory_order_acquire);
    return valid(fallback) ? fallback : 0u;
}

template <typename StackT>
inline uint32_t ReadEventDamageData(const StackT& stack, uint32_t type) noexcept {
    if (stack.empty() || stack.back().damage_info < 0x10000u) return 0;
    const DamageDataRecord& rec = stack.back();
    auto rd = [info = rec.damage_info](size_t off) noexcept { return *reinterpret_cast<const uint32_t*>(info + off); };
    switch (type) {
    case 1: return rec.is_physical ? 1u : 0u;
    case 2: return (rd(0x0Cu) >> 8) & 1u;
    case 3: return rd(0x0Cu) & 1u;
    case 4: { uint32_t f = rd(0x14u), idx = 0; while (f) { ++idx; f >>= 1; } return idx ? (idx - 1u) : 0u; }
    case 5: return rd(0x04u);
    case 6: return rd(0x20u);
    default: return 0;
    }
}

template <typename StackT>
inline uint32_t SetEventDamageData(StackT& stack, const uint32_t* amount_ptr) noexcept {
    if (stack.empty() || !amount_ptr || stack.back().damage_info < 0x10000u) return 0;
    DamageDataRecord& rec = stack.back();
    auto* slot = reinterpret_cast<uint32_t*>(rec.damage_info + 0x10u);
    if (!rec.amount_modified) rec.old_amount = *slot;
    rec.amount_modified = true;
    rec.amount_applied = false;
    rec.new_amount = *amount_ptr;
    *slot = rec.new_amount;
    return 1;
}

template <typename StackT>
inline uint32_t* PrepareModifyLifeDelta(
    StackT& stack, uintptr_t ths, uint32_t* p2, uint32_t& scratch_neg_delta) noexcept {
    if (stack.empty() || !p2) return p2;
    DamageDataRecord& rec = stack.back();
    if (rec.target_unit != ths || !rec.amount_modified || rec.amount_applied) return p2;
    rec.amount_applied = true;
    scratch_neg_delta = rec.new_amount ^ 0x80000000u;
    if (rec.damage_info >= 0x10000u) *reinterpret_cast<uint32_t*>(rec.damage_info + 0x10u) = rec.new_amount;
    return &scratch_neg_delta;
}

template <typename StackT>
inline void SyncDamageInfoAfterModifyLife(const StackT& stack, uintptr_t ths) noexcept {
    if (!stack.empty() && stack.back().target_unit == ths &&
        stack.back().amount_modified && stack.back().damage_info >= 0x10000u) {
        *reinterpret_cast<uint32_t*>(stack.back().damage_info + 0x10u) = stack.back().new_amount;
    }
}

template <typename StackT>
inline uint32_t* PrepareModifyLifeDeltaFromCaller(
    StackT& stack, uintptr_t ths, uint32_t* p2, uint32_t& scratch_neg_delta,
    uintptr_t caller_ret_addr, uintptr_t real_damage_fn, size_t damage_func_span = 0x900u) noexcept {
    return IsReturnAddressInDamageRange(caller_ret_addr, real_damage_fn, damage_func_span)
        ? PrepareModifyLifeDelta(stack, ths, p2, scratch_neg_delta) : p2;
}

template <typename StackT>
inline void SyncDamageInfoAfterModifyLifeFromCaller(
    const StackT& stack, uintptr_t ths,
    uintptr_t caller_ret_addr, uintptr_t real_damage_fn, size_t damage_func_span = 0x900u) noexcept {
    if (IsReturnAddressInDamageRange(caller_ret_addr, real_damage_fn, damage_func_span)) {
        SyncDamageInfoAfterModifyLife(stack, ths);
    }
}

} // namespace yd_jass_api_damage

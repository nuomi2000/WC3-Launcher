#pragma once

#include <atomic>
#include <cmath>
#include <list>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace yd_jass_api_fix {

// SmartPosition / CPoPosCl facing normalization (degrees -> [0, 2*pi))
static constexpr double kPi = 3.14159265358979323846;
static constexpr double kTwoPi = 6.28318530717958647692;
static constexpr uintptr_t kUnitSmartPosOffset = 0x164u;
static constexpr uintptr_t kUnitSmartPosIdOffset = 0x16Cu;
static constexpr uintptr_t kPosClSetTargetFacingVtblOffset = 0x4Cu;
static constexpr uintptr_t kPosClApplyInstantVtblOffset = 0x58u;

inline bool TryDegreesToNormalizedRadians(float deg, float& out_rad) noexcept {
    if (!std::isfinite(deg)) return false;
    double rad = std::fmod(static_cast<double>(deg) * (kPi / 180.0), kTwoPi);
    if (rad < 0.0) rad += kTwoPi;
    if (rad >= kTwoPi) rad = 0.0;
    out_rad = static_cast<float>(rad);
    return std::isfinite(out_rad);
}

// Safe SEH memory probes & 32-bit MSVC RTTI inspection
template <typename T>
inline bool SafeReadPod(uintptr_t addr, T& out) noexcept {
    if (addr < 0x10000u) return false;
    __try { out = *reinterpret_cast<const volatile T*>(addr); return true; }
    __except (1 /* EXCEPTION_EXECUTE_HANDLER */) { return false; }
}

inline bool SafeReadPtr(uintptr_t addr, uintptr_t& out) noexcept { return SafeReadPod(addr, out); }
inline bool SafeReadU32(uintptr_t addr, uint32_t& out) noexcept { return SafeReadPod(addr, out); }
inline bool SafeProbeReadableByte(uintptr_t addr) noexcept { uint8_t b = 0; return SafeReadPod(addr, b); }

inline bool SafeReadCString(uintptr_t addr, char* out_buf, size_t cap) noexcept {
    if (addr < 0x10000u || !out_buf || cap == 0u) return false;
    __try {
        const char* p = reinterpret_cast<const char*>(addr);
        for (size_t i = 0; i + 1u < cap; ++i) if ((out_buf[i] = p[i]) == '\0') return true;
        out_buf[cap - 1u] = '\0';
        return true;
    } __except (1 /* EXCEPTION_EXECUTE_HANDLER */) { out_buf[0] = '\0'; return false; }
}

inline bool SafeReadValidCStringSlot(uintptr_t slot_addr, const char*& out_str) noexcept {
    out_str = nullptr;
    uintptr_t raw = 0;
    if (!SafeReadPtr(slot_addr, raw) || !SafeProbeReadableByte(raw)) return false;
    out_str = reinterpret_cast<const char*>(raw);
    return true;
}

inline bool IsAddressInRange(uintptr_t addr, uintptr_t beg, uintptr_t end) noexcept {
    if (addr < 0x10000u) return false;
    return (beg != 0u && end > beg) ? (addr >= beg && addr < end) : true;
}

inline bool ResolveMsvcRttiCol(uintptr_t obj, uintptr_t rdata_beg, uintptr_t rdata_end, uintptr_t& out_col) noexcept {
    uintptr_t vtbl = 0;
    uint32_t col_sig = 0;
    return obj >= 0x10000u && SafeReadPtr(obj, vtbl) && vtbl >= 0x10004u &&
           IsAddressInRange(vtbl, rdata_beg, rdata_end) &&
           SafeReadPtr(vtbl - sizeof(uintptr_t), out_col) &&
           IsAddressInRange(out_col, rdata_beg, rdata_end) &&
           SafeReadU32(out_col, col_sig) && col_sig == 0u;
}

inline bool ReadTypeDescriptorName(uintptr_t td, char* buf, size_t cap) noexcept {
    return td >= 0x10000u && SafeReadCString(td + 0x08u, buf, cap) && buf[0] != '\0';
}

inline bool HasMsvcRttiBaseClass(
    uintptr_t obj, const char* target_type_name, uintptr_t rdata_beg = 0u, uintptr_t rdata_end = 0u) noexcept {
    if (!target_type_name || !*target_type_name) return false;
    uintptr_t col = 0, self_td = 0, chd = 0, bca = 0;
    uint32_t num_bases = 0;
    if (!ResolveMsvcRttiCol(obj, rdata_beg, rdata_end, col)) return false;

    char buf[128]{};
    auto match_td = [&](uintptr_t td) noexcept {
        return ReadTypeDescriptorName(td, buf, sizeof(buf)) && strcmp(buf, target_type_name) == 0;
    };
    if (SafeReadPtr(col + 0x0Cu, self_td) && match_td(self_td)) return true;
    if (!SafeReadPtr(col + 0x10u, chd) || !IsAddressInRange(chd, rdata_beg, rdata_end) ||
        !SafeReadU32(chd + 0x08u, num_bases) || num_bases == 0u || num_bases > 64u ||
        !SafeReadPtr(chd + 0x0Cu, bca) || !IsAddressInRange(bca, rdata_beg, rdata_end)) {
        return false;
    }
    for (uint32_t i = 0; i < num_bases; ++i) {
        uintptr_t bcd = 0, td = 0;
        if (SafeReadPtr(bca + static_cast<size_t>(i) * sizeof(uintptr_t), bcd) &&
            SafeReadPtr(bcd, td) && match_td(td)) return true;
    }
    return false;
}

inline bool GetMsvcRttiTypeName(
    uintptr_t obj, char* out_buf, size_t cap, uintptr_t rdata_beg = 0u, uintptr_t rdata_end = 0u) noexcept {
    if (!out_buf || cap == 0u) return false;
    out_buf[0] = '\0';
    uintptr_t col = 0, td = 0;
    return ResolveMsvcRttiCol(obj, rdata_beg, rdata_end, col) &&
           SafeReadPtr(col + 0x0Cu, td) && ReadTypeDescriptorName(td, out_buf, cap);
}

// CSpriteUber_ vs CSpriteMini_ layout & virtual setter offsets
enum class EffectSpriteKind : uint32_t { Unknown = 0, Uber = 1, Mini = 2 };
struct EffectSpriteLayout { size_t pos_offset = 0, scale_offset = 0, matrix_offset = 0; };

static constexpr uintptr_t kSpriteSetMatrixVtblOffset = 0x18u;
static constexpr uintptr_t kSpriteSetPosVtblOffset    = 0x1Cu;
static constexpr uintptr_t kSpriteSetScaleVtblOffset  = 0x24u;
static constexpr uintptr_t kSpriteSetSpeedVtblOffset  = 0x28u;

inline EffectSpriteKind ClassifySpriteTypeName(const char* type_name) noexcept {
    if (!type_name || !*type_name) return EffectSpriteKind::Unknown;
    if (strstr(type_name, "CSpriteUber_") != nullptr) return EffectSpriteKind::Uber;
    if (strstr(type_name, "CSpriteMini_") != nullptr) return EffectSpriteKind::Mini;
    return EffectSpriteKind::Unknown;
}

inline bool GetEffectSpriteLayout(EffectSpriteKind kind, EffectSpriteLayout& out) noexcept {
    if (kind == EffectSpriteKind::Uber) { out = { 0xC0u, 0xE8u, 0x108u }; return true; }
    if (kind == EffectSpriteKind::Mini) { out = { 0x88u, 0x94u, 0x64u }; return true; }
    return false;
}

// 1.27a ObjectCodeHash & LAA-safe TSHashTable lookup
static constexpr uint32_t kGameHashCryptTable127a[16] = {
    0x98AA3D0Cu, 0xF67BCA9Eu, 0xC46CA84Cu, 0x2AC9D845u,
    0x9A1CF1DDu, 0x6450148Eu, 0x8516213Du, 0xC0882BBFu,
    0xF10C2A9Cu, 0x9D7CF013u, 0xCD845F5Eu, 0x1D4BD837u,
    0x1055F69Au, 0xA6A87DCDu, 0x312D8D9Eu, 0x645A1CECu
};

inline uint32_t ObjectCodeHash127a(uint32_t raw_id) noexcept {
    uint32_t seed1 = 0x7FED7FEDu, seed2 = 0xEEEEEEEEu, v = raw_id;
    for (int i = 0; i < 4; ++i, v >>= 8) {
        const uint8_t ch = static_cast<uint8_t>(v & 0xFFu);
        const uint32_t t = kGameHashCryptTable127a[(ch >> 4) & 0xFu] - kGameHashCryptTable127a[ch & 0xFu];
        seed1 = t ^ (seed1 + seed2);
        seed2 = static_cast<uint32_t>(ch) + seed1 + seed2 + (seed2 << 5) + 3u;
    }
    return seed1;
}

inline uintptr_t TSHashTableLookupObjectId127a(uintptr_t table_addr, uint32_t raw_id) noexcept {
    uint32_t mask = 0;
    uintptr_t buckets = 0, node = 0;
    if (table_addr < 0x10000u || !SafeReadU32(table_addr + 0x24u, mask) || mask == 0xFFFFFFFFu ||
        !SafeReadPtr(table_addr + 0x1Cu, buckets) || buckets <= 0x10000u) return 0;
    const uint32_t hash = ObjectCodeHash127a(raw_id);
    const uintptr_t bucket = buckets + static_cast<size_t>(hash & mask) * 12u;
    if (!SafeReadPtr(bucket + 8u, node)) return 0;

    // Unsigned LAA-safe traversal rejecting unaligned pointers and inverted sentinels.
    for (size_t hops = 0;
         node >= 0x10000u && (node & 3u) == 0u && node != ~bucket && node != ~(bucket + 4u) && hops < 4096u;
         ++hops) {
        uint32_t node_hash = 0, node_id = 0;
        if (SafeReadU32(node + 4u, node_hash) && node_hash == hash &&
            SafeReadU32(node + 0x18u, node_id) && node_id == raw_id) return node;
        uintptr_t next = 0;
        if (!SafeReadPtr(node + 0x0Cu, next) || next == node) break;
        node = next;
    }
    return 0;
}

// Bounds, AbilDataCacheNode scanner, and JPEG clamps
static constexpr size_t kUnitUIDefSizeBytes = 0x300u;
static constexpr uint32_t kUnitUIDefMaxIndex = static_cast<uint32_t>(kUnitUIDefSizeBytes / sizeof(uint32_t));
static constexpr uint32_t kUnitUIDefArrayMaxIndex = kUnitUIDefMaxIndex - 1u;
static constexpr size_t kBuffUbertipMaxLen = 0x3FFu;
static constexpr uint32_t kMaxWar3PlayerId = 16u;
static constexpr int kMaxIconResolveDepth = 4;

inline bool IsKnownUnitUIDefStringSlot(uint32_t index) noexcept {
    static constexpr uint8_t kSlots[] = { 12, 13, 14, 18, 19, 20, 75, 76, 77, 80 };
    for (uint8_t s : kSlots) if (index == s) return true;
    return false;
}

inline bool IsValidChatPlayerId(uint32_t pid) noexcept { return pid < kMaxWar3PlayerId; }

inline uintptr_t ScanGetAbilDataCacheNodeFromText(const uint8_t* text, size_t text_size, uintptr_t text_va) noexcept {
    if (!text || text_size < 13u) return 0;
    static constexpr uint8_t kPre[6] = { 0x8Bu, 0x4Eu, 0x34u, 0x33u, 0xD2u, 0xE8u };
    static constexpr uint8_t kPost[3] = { 0x89u, 0x46u, 0x54u };
    uintptr_t found = 0;
    for (size_t i = 0; i + 13u <= text_size; ++i) {
        if (memcmp(text + i, kPre, 6) == 0 && memcmp(text + i + 10u, kPost, 3) == 0) {
            int32_t rel = 0;
            memcpy(&rel, text + i + 6u, sizeof(rel));
            const uintptr_t target = static_cast<uintptr_t>(static_cast<intptr_t>(text_va + i + 10u) + rel);
            if (target >= text_va && target < text_va + static_cast<uintptr_t>(text_size)) {
                if (found != 0 && found != target) return 0;
                found = target;
            }
        }
    }
    return found;
}

inline int ClampInt(int v, int lo, int hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
inline int ClampJpegDcDiff(int diff) noexcept { return ClampInt(diff, -2047, 2047); }
inline int ClampJpegAcCoef(int ac) noexcept { return ClampInt(ac, -1023, 1023); }
inline bool CanDecrementUnitPauseCount(int32_t pause_count) noexcept { return pause_count > 0; }

// Lock-free positive-only RTTI vtable cache
template <size_t N = 4u>
class PositiveVtableCache {
public:
    bool Contains(uintptr_t vtbl) const noexcept {
        if (vtbl < 0x10000u) return false;
        for (const auto& s : slots_) if (s.load(std::memory_order_acquire) == vtbl) return true;
        return false;
    }

    void Remember(uintptr_t vtbl) noexcept {
        if (vtbl < 0x10000u) return;
        for (auto& s : slots_) {
            uintptr_t cur = s.load(std::memory_order_acquire);
            if (cur == vtbl) return;
            if (cur == 0 && (s.compare_exchange_strong(cur, vtbl, std::memory_order_release, std::memory_order_relaxed) || cur == vtbl)) {
                return;
            }
        }
    }

    void Clear() noexcept { for (auto& s : slots_) s.store(0, std::memory_order_release); }

private:
    std::atomic<uintptr_t> slots_[N]{};
};

template <size_t N>
inline bool HasMsvcRttiBaseClassCached(
    uintptr_t obj, const char* target, uintptr_t rdata_beg, uintptr_t rdata_end, PositiveVtableCache<N>& cache) noexcept {
    uintptr_t vtbl = 0;
    if (obj < 0x10000u || !target || !*target || !SafeReadPtr(obj, vtbl) || vtbl < 0x10000u) return false;
    if (cache.Contains(vtbl)) return true;
    if (!HasMsvcRttiBaseClass(obj, target, rdata_beg, rdata_end)) return false;
    cache.Remember(vtbl);
    return true;
}

// Bounded LRU cache for synthesized ButtonIcon BLP payloads
static constexpr size_t kMaxCachedSynthIcons = 256u;

inline char NormIconChar(char ch) noexcept {
    const unsigned char u = static_cast<unsigned char>(ch);
    return (u == '/') ? '\\' : ((u >= 'A' && u <= 'Z') ? static_cast<char>(u - 'A' + 'a') : static_cast<char>(u));
}

inline std::string CanonicalizeIconPath(std::string_view path) {
    std::string out;
    out.reserve(path.size());
    for (char ch : path) out.push_back(NormIconChar(ch));
    return out;
}

inline std::string MakeIconSynthCacheKey(int type, std::string_view target, std::string_view p1, std::string_view p2) {
    std::string key;
    key.reserve(4u + target.size() + p1.size() + p2.size());
    key.push_back(static_cast<char>('0' + (type & 0x7)));
    for (std::string_view part : { target, p1, p2 }) {
        key.push_back('\0');
        for (char ch : part) key.push_back(NormIconChar(ch));
    }
    return key;
}

class BoundedButtonIconCache {
public:
    explicit BoundedButtonIconCache(size_t max_entries = kMaxCachedSynthIcons) noexcept
        : max_entries_(max_entries > 0u ? max_entries : 1u) {}

    bool TryGet(const std::string& key, std::string& out_blp) {
        const auto it = index_.find(key);
        if (it == index_.end()) return false;
        lru_.splice(lru_.begin(), lru_, it->second);
        out_blp = it->second->blp_bytes;
        return true;
    }

    void Put(const std::string& key, std::string_view target, std::string_view p1, std::string_view p2, std::string blp) {
        if (const auto it = index_.find(key); it != index_.end()) {
            it->second->blp_bytes = std::move(blp);
            lru_.splice(lru_.begin(), lru_, it->second);
            return;
        }
        while (lru_.size() >= max_entries_) { index_.erase(lru_.back().key); lru_.pop_back(); }
        lru_.push_front({ key, CanonicalizeIconPath(target), CanonicalizeIconPath(p1), CanonicalizeIconPath(p2), std::move(blp) });
        index_[lru_.front().key] = lru_.begin();
    }

    void InvalidatePath(std::string_view changed_path) {
        if (lru_.empty()) return;
        const std::string canon = CanonicalizeIconPath(changed_path);
        for (const auto& e : lru_) if (e.canon_path1 == canon || e.canon_path2 == canon) { Clear(); return; }
        for (auto it = lru_.begin(); it != lru_.end(); ) {
            if (it->canon_target == canon) { index_.erase(it->key); it = lru_.erase(it); }
            else ++it;
        }
    }

    void Clear() noexcept { index_.clear(); lru_.clear(); }
    size_t Size() const noexcept { return lru_.size(); }
    size_t Capacity() const noexcept { return max_entries_; }

private:
    struct Entry { std::string key, canon_target, canon_path1, canon_path2, blp_bytes; };
    size_t max_entries_;
    std::list<Entry> lru_;
    std::unordered_map<std::string, std::list<Entry>::iterator> index_;
};

} // namespace yd_jass_api_fix

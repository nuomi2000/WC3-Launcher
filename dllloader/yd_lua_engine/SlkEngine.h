#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace slk {

inline uint8_t ascii_lower_byte(unsigned char c) noexcept {
    return (static_cast<unsigned>(c - 'A') <= 25u) ? static_cast<uint8_t>(c | 0x20u) : static_cast<uint8_t>(c);
}

inline uint32_t fnv1a_lower32(std::string_view s) noexcept {
    uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ ascii_lower_byte(c)) * 16777619u;
    return h ? h : 1u;
}

inline bool iequals_ascii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower_byte(static_cast<unsigned char>(a[i])) !=
            ascii_lower_byte(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

struct CaseInsensitiveHash {
    size_t operator()(std::string_view s) const noexcept { return fnv1a_lower32(s); }
};
struct CaseInsensitiveEqual {
    bool operator()(std::string_view a, std::string_view b) const noexcept { return iequals_ascii(a, b); }
};

struct SlkValue {
    std::string val;
    bool is_str = true;
    bool was_single_quoted = false;

    SlkValue() = default;
    SlkValue(std::string v, bool s, bool sq = false) : val(std::move(v)), is_str(s), was_single_quoted(sq) {}
    const std::string& to_string() const noexcept { return val; }
    bool is_string() const noexcept { return is_str; }
};

// Bump-allocated contiguous string arena (pointer-stable for catalog lifetime).
class SlkStringArena {
public:
    static constexpr size_t kChunkBytes = 64u * 1024u;

    const char* alloc_copy(const char* src, size_t len) {
        char* dst = alloc_raw(len + 1u);
        if (len > 0u && src) std::memcpy(dst, src, len);
        dst[len] = '\0';
        return dst;
    }
    const char* alloc_copy(std::string_view sv) { return alloc_copy(sv.data(), sv.size()); }

    char* alloc_raw(size_t bytes) {
        if (bytes == 0u) bytes = 1u;
        if (bytes > kChunkBytes) return chunks_.emplace_back(std::make_unique<char[]>(bytes)).get();
        if (!cur_ || cur_used_ + bytes > kChunkBytes) {
            cur_ = chunks_.emplace_back(std::make_unique<char[]>(kChunkBytes)).get();
            cur_used_ = 0u;
        }
        char* p = cur_ + cur_used_;
        cur_used_ += bytes;
        return p;
    }

private:
    std::vector<std::unique_ptr<char[]>> chunks_;
    char* cur_ = nullptr;
    size_t cur_used_ = 0u;
};

// Case-insensitive field name interner assigning dense uint16_t IDs.
class SlkFieldInterner {
public:
    static constexpr uint16_t kInvalidId = 0xFFFFu;

    SlkFieldInterner() : buckets_(256u, 0u) {}

    uint16_t find(std::string_view name) const noexcept {
        if (name.empty() || names_.empty()) return kInvalidId;
        const uint32_t slot = buckets_[probe(name, fnv1a_lower32(name))];
        return slot ? static_cast<uint16_t>(slot - 1u) : kInvalidId;
    }

    uint16_t intern(std::string_view name) {
        if (name.empty()) return kInvalidId;
        const uint32_t h = fnv1a_lower32(name);
        if ((names_.size() + 1u) * 2u >= buckets_.size()) rehash(buckets_.size() * 2u);
        const size_t pos = probe(name, h);
        if (buckets_[pos] != 0u) return static_cast<uint16_t>(buckets_[pos] - 1u);
        if (names_.size() >= kInvalidId) return kInvalidId;
        const uint16_t id = static_cast<uint16_t>(names_.size());
        names_.emplace_back(name);
        hashes_.push_back(h);
        buckets_[pos] = static_cast<uint32_t>(id) + 1u;
        return id;
    }

    const std::string& name_of(uint16_t id) const noexcept { return names_[id]; }

private:
    size_t probe(std::string_view name, uint32_t h) const noexcept {
        const size_t mask = buckets_.size() - 1u;
        size_t pos = static_cast<size_t>(h) & mask;
        while (buckets_[pos] != 0u) {
            const uint16_t id = static_cast<uint16_t>(buckets_[pos] - 1u);
            if (hashes_[id] == h && iequals_ascii(names_[id], name)) break;
            pos = (pos + 1u) & mask;
        }
        return pos;
    }

    void rehash(size_t new_cap) {
        buckets_.assign(new_cap, 0u);
        const size_t mask = new_cap - 1u;
        for (size_t id = 0; id < names_.size(); ++id) {
            size_t pos = static_cast<size_t>(hashes_[id]) & mask;
            while (buckets_[pos] != 0u) pos = (pos + 1u) & mask;
            buckets_[pos] = static_cast<uint32_t>(id) + 1u;
        }
    }

    std::vector<std::string> names_;
    std::vector<uint32_t> hashes_;
    std::vector<uint32_t> buckets_;
};

struct SlkCellPayload {
    const char* data = nullptr;
    uint32_t len = 0u;
    uint8_t flags = 0u; // bit0: is_str, bit1: was_single_quoted

    bool is_str() const noexcept { return (flags & 1u) != 0u; }
    bool was_single_quoted() const noexcept { return (flags & 2u) != 0u; }
    std::string_view view() const noexcept { return data ? std::string_view(data, len) : std::string_view{}; }
    SlkValue to_value() const { return SlkValue(std::string(data ? data : "", len), is_str(), was_single_quoted()); }
};

struct SlkCatalogStore {
    SlkStringArena arena;
    SlkFieldInterner interner;
};

// Compact CoW object field container: zero per-field heap allocations, O(1) parent inheritance.
class SlkSingle {
public:
    SlkSingle() = default;
    explicit SlkSingle(SlkCatalogStore* store) noexcept : store_(store) {}

    void set_parent(const SlkSingle* parent) noexcept { parent_ = parent; }
    void reserve_fields(size_t n) { fields_.reserve(n); }

    const SlkCellPayload* find_own_by_id(uint16_t fid) const noexcept {
        return const_cast<SlkSingle*>(this)->find_own_mut(fid);
    }

    void set_raw(uint16_t fid, const char* arena_ptr, uint32_t len, bool is_str, bool sq = false) {
        if (fid == SlkFieldInterner::kInvalidId) return;
        const uint8_t flags = static_cast<uint8_t>((is_str ? 1u : 0u) | (sq ? 2u : 0u));
        if (SlkCellPayload* cur = find_own_mut(fid)) { *cur = { arena_ptr, len, flags }; return; }
        fid_bloom_ |= (1ull << (fid & 63u));
        fields_.push_back({ { arena_ptr, len, flags }, fid });
    }

    const SlkCellPayload* find_by_id(uint16_t fid) const noexcept {
        const SlkCellPayload* own = find_own_by_id(fid);
        return own ? own : (parent_ ? parent_->find_by_id(fid) : nullptr);
    }

    bool find_view(std::string_view key, std::string_view& out_val, bool& out_is_str) const noexcept {
        const SlkCellPayload* cell = find_cell(key);
        if (!cell) return false;
        out_val = cell->view();
        out_is_str = cell->is_str();
        return true;
    }

    SlkValue at(std::string_view key) const {
        if (const SlkCellPayload* cell = find_cell(key)) return cell->to_value();
        throw std::out_of_range("SlkSingle::at: field not found");
    }
    SlkValue at(const char* key) const { return at(key ? std::string_view(key) : std::string_view{}); }

    bool empty() const noexcept { return fields_.empty() && (!parent_ || parent_->empty()); }

    void collect_keys(std::vector<std::string>& out) const {
        if (!store_) return;
        out.reserve(out.size() + fields_.size() + (parent_ ? parent_->fields_.size() : 0u));
        for (const auto& e : fields_) out.push_back(store_->interner.name_of(e.fid));
        if (!parent_) return;
        for (const auto& pe : parent_->fields_) {
            if (!find_own_by_id(pe.fid)) out.push_back(store_->interner.name_of(pe.fid));
        }
    }

private:
    struct FieldEntry { SlkCellPayload payload; uint16_t fid = SlkFieldInterner::kInvalidId; };

    SlkCellPayload* find_own_mut(uint16_t fid) noexcept {
        if ((fid_bloom_ & (1ull << (fid & 63u))) == 0u) return nullptr;
        for (auto& e : fields_) if (e.fid == fid) return &e.payload;
        return nullptr;
    }

    const SlkCellPayload* find_cell(std::string_view key) const noexcept {
        if (!store_) return nullptr;
        const uint16_t fid = store_->interner.find(key);
        return (fid != SlkFieldInterner::kInvalidId) ? find_by_id(fid) : nullptr;
    }

    SlkCatalogStore* store_ = nullptr;
    const SlkSingle* parent_ = nullptr;
    uint64_t fid_bloom_ = 0u;
    std::vector<FieldEntry> fields_;
};

template <typename MapT>
class SlkMapTableBase {
public:
    using const_iterator = typename MapT::const_iterator;

    SlkMapTableBase() : store_(std::make_unique<SlkCatalogStore>()) {}
    SlkCatalogStore& store() noexcept { return *store_; }
    void reserve(size_t n) { map_.reserve(n); }
    const_iterator begin() const noexcept { return map_.begin(); }
    const_iterator end() const noexcept { return map_.end(); }
    size_t size() const noexcept { return map_.size(); }
    bool empty() const noexcept { return map_.empty(); }

protected:
    std::unique_ptr<SlkCatalogStore> store_;
    MapT map_;
};

class SlkTable : public SlkMapTableBase<std::unordered_map<uint32_t, SlkSingle>> {
public:
    SlkSingle& get_or_create(uint32_t id) { return map_.try_emplace(id, store_.get()).first->second; }
    SlkSingle* find_ptr(uint32_t id) noexcept { auto it = map_.find(id); return it != map_.end() ? &it->second : nullptr; }
    SlkSingle* push_orig_snapshot(SlkSingle&& s) { return &orig_snapshots_.emplace_back(std::move(s)); }
    const_iterator find(uint32_t id) const { return map_.find(id); }

private:
    std::deque<SlkSingle> orig_snapshots_;
};

class SlkMiscTable : public SlkMapTableBase<std::unordered_map<std::string, SlkSingle, CaseInsensitiveHash, CaseInsensitiveEqual>> {
public:
    SlkSingle& get_or_create(std::string_view section) {
        return map_.try_emplace(std::string(section), store_.get()).first->second;
    }
    const_iterator find(std::string_view key) const { return map_.find(std::string(key)); }
    const_iterator find(const char* key) const { return key ? find(std::string_view(key)) : end(); }
};

enum class CATALOG_TYPE : int {
    ABILITY = 0, BUFF = 1, UNIT = 2, ITEM = 3,
    UPGRADE = 4, DOODAD = 5, DESTRUCTABLE = 6, MISC = 7
};

class InterfaceStorm {
public:
    virtual ~InterfaceStorm() = default;
    virtual bool has(const char* filename) = 0;
    virtual std::string load(const char* filename, int* err = nullptr) = 0;
};

struct ParsedMetaEntry {
    uint32_t id = 0u, type = 3u, data = 0u; // type: 0=int, 1=real, 2=unreal, 3=string
    int32_t index = -1;
    bool stringExt = false, is_profile = false, is_unit_abilities = false;
    std::string field;
};

struct ParsedMetaCache {
    std::unordered_map<uint32_t, ParsedMetaEntry> by_id;
    std::unordered_map<uint64_t, ParsedMetaEntry> by_id_data;
};

struct ParsedTxtEntry {
    uint32_t obj_id = 0u;
    std::string_view key, val;
    bool was_single_quoted = false;
};

struct ParsedTxtCache {
    SlkStringArena arena;
    std::vector<ParsedTxtEntry> entries;
};

class ObjectManager {
public:
    explicit ObjectManager(InterfaceStorm& storm);

    const SlkTable& load(CATALOG_TYPE type);
    const SlkMiscTable& load_misc();
    std::string const& convert_string(std::string const& str);

    static uint32_t str_to_id(std::string_view s) noexcept;
    static std::string id_to_str(uint32_t id);

private:
    InterfaceStorm& storm_;
    std::unique_ptr<SlkTable> tables_[8];
    std::unique_ptr<SlkMiscTable> misc_table_;
    bool wts_loaded_ = false, wes_loaded_ = false;
    std::unordered_map<int, std::string> wts_map_;
    std::unique_ptr<SlkCatalogStore> wes_store_;
    SlkSingle wes_map_;
    std::unordered_map<std::string, std::string> converted_cache_;
    std::unordered_map<std::string, ParsedMetaCache> meta_cache_;
    std::unordered_map<std::string, ParsedTxtCache> txt_cache_;

    void ensure_wts();
    void ensure_wes();
    std::string resolve_wts(std::string_view s);
    const ParsedMetaCache* get_or_parse_meta(const char* meta_filename);
    const ParsedTxtCache* get_or_parse_txt(const char* filename);
    void load_txt(const char* filename, SlkTable& table, bool only_existing);
    void load_obj(const char* meta_filename, const char* obj_filename, bool has_level, SlkTable& table);
};

} // namespace slk

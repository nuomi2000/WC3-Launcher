#include "SlkEngine.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace slk {
namespace {

constexpr const char* kMiscTxtFiles[] = {
    "UI\\MiscData.txt", "Units\\MiscData.txt", "Units\\MiscGame.txt", "war3mapmisc.txt"
};

struct BinReader {
    const char* data;
    size_t size;
    size_t pos = 0u;

    template <typename T>
    bool read_le(T& out) noexcept {
        if (pos + sizeof(T) > size) return false;
        std::memcpy(&out, data + pos, sizeof(T));
        pos += sizeof(T);
        return true;
    }

    bool read_cstr(std::string_view& out) noexcept {
        const auto* nul = static_cast<const char*>(std::memchr(data + pos, '\0', size - pos));
        if (!nul) return false;
        out = std::string_view(data + pos, static_cast<size_t>(nul - (data + pos)));
        pos = static_cast<size_t>(nul - data) + 1u;
        return true;
    }
};

inline bool is_ws(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

inline std::string_view trim_view(std::string_view sv) noexcept {
    while (!sv.empty() && is_ws(sv.front())) sv.remove_prefix(1u);
    while (!sv.empty() && is_ws(sv.back())) sv.remove_suffix(1u);
    return sv;
}

inline std::string_view strip_outer_quotes(std::string_view sv) noexcept {
    return (sv.size() >= 2u && sv.front() == '"' && sv.back() == '"') ? sv.substr(1u, sv.size() - 2u) : sv;
}

inline size_t skip_utf8_bom(std::string_view sv) noexcept {
    return (sv.size() >= 3u && static_cast<unsigned char>(sv[0]) == 0xEFu &&
            static_cast<unsigned char>(sv[1]) == 0xBBu && static_cast<unsigned char>(sv[2]) == 0xBFu) ? 3u : 0u;
}

inline size_t parse_uint_fast(const char* p, const char* end) noexcept {
    size_t v = 0u;
    while (p < end && static_cast<unsigned>(*p - '0') <= 9u) v = v * 10u + static_cast<size_t>(*p++ - '0');
    return v;
}

inline void set_arena_val(SlkSingle& s, SlkCatalogStore& st, uint16_t fid, std::string_view v, bool is_str, bool sq) {
    s.set_raw(fid, st.arena.alloc_copy(v), static_cast<uint32_t>(v.size()), is_str, sq);
}

inline void set_arena_field(SlkSingle& s, SlkCatalogStore& st, std::string_view k, std::string_view v, bool is_str, bool sq) {
    set_arena_val(s, st, st.interner.intern(k), v, is_str, sq);
}

template <typename Fn>
inline void for_each_line(std::string_view content, size_t pos, Fn&& fn) {
    const char* const base = content.data();
    const size_t total = content.size();
    while (pos < total) {
        const auto* nl = static_cast<const char*>(std::memchr(base + pos, '\n', total - pos));
        const size_t eol = nl ? static_cast<size_t>(nl - base) : total;
        size_t len = eol - pos;
        if (len > 0u && base[pos + len - 1u] == '\r') --len;
        if (!fn(std::string_view(base + pos, len))) break;
        pos = eol + 1u;
    }
}

inline bool is_sylk_esc(const char* p, size_t i, size_t n) noexcept {
    return i + 1u < n && ((p[i] == '"' && p[i + 1u] == '"') || (p[i] == ';' && p[i + 1u] == ';'));
}

inline bool has_sylk_esc(std::string_view s) noexcept {
    for (size_t i = 0u; i + 1u < s.size(); ++i) if (is_sylk_esc(s.data(), i, s.size())) return true;
    return false;
}

inline size_t unescape_sylk_into(std::string_view s, char* dst) noexcept {
    size_t w = 0u;
    for (size_t i = 0u; i < s.size(); ++i) {
        dst[w++] = s[i];
        if (is_sylk_esc(s.data(), i, s.size())) ++i;
    }
    return w;
}

static std::string_view decode_sylk_atom(std::string_view kval, std::string& scratch, bool* out_quoted = nullptr) {
    const bool is_q = (kval.size() >= 2u && kval.front() == '"' && kval.back() == '"');
    if (out_quoted) *out_quoted = is_q;
    const std::string_view inner = is_q ? kval.substr(1u, kval.size() - 2u) : kval;
    if (!has_sylk_esc(inner)) return inner;
    scratch.resize(inner.size());
    scratch.resize(unescape_sylk_into(inner, scratch.data()));
    return scratch;
}

inline std::string_view strip_txt_comment_view(std::string_view line) noexcept {
    bool in_q = false;
    const char* p = line.data();
    for (size_t i = 0u; i + 1u < line.size(); ++i) {
        if (p[i] == '"') in_q = !in_q;
        else if (!in_q && p[i] == '/' && p[i + 1u] == '/' && (i == 0u || p[i - 1u] != ':')) return line.substr(0u, i);
    }
    return line;
}

static std::string_view unwrap_txt_val(std::string_view val, bool& was_single_quoted) noexcept {
    was_single_quoted = false;
    if (val.size() < 2u || val.front() != '"' || val.back() != '"') return val;
    size_t quotes = 0u;
    for (char c : val) if (c == '"' && ++quotes > 2u) return val;
    was_single_quoted = true;
    return val.substr(1u, val.size() - 2u);
}

template <typename OnSection, typename OnKeyVal>
static void for_each_txt_line(std::string_view content, OnSection&& on_section, OnKeyVal&& on_kv) {
    if (content.empty()) return;
    for_each_line(content, skip_utf8_bom(content), [&](std::string_view raw) {
        const std::string_view line = trim_view(strip_txt_comment_view(raw));
        if (line.empty()) return true;
        if (line.front() == '[') {
            const size_t rb = line.find(']');
            on_section(rb != std::string_view::npos ? trim_view(line.substr(1u, rb - 1u)) : std::string_view{});
            return true;
        }
        if (const size_t eq = line.find('='); eq != std::string_view::npos) {
            if (const std::string_view k = trim_view(line.substr(0u, eq)); !k.empty()) {
                on_kv(k, trim_view(line.substr(eq + 1u)));
            }
        }
        return true;
    });
}

template <typename MapT, typename ParseFn>
static const typename MapT::mapped_type* get_or_load_cached(
    InterfaceStorm& storm, MapT& cache, const char* filename, ParseFn&& parse) {
    if (!filename) return nullptr;
    std::string key(filename);
    if (auto it = cache.find(key); it != cache.end()) return &it->second;
    if (!storm.has(filename)) return nullptr;
    typename MapT::mapped_type parsed;
    parse(storm.load(filename), parsed);
    return &cache.emplace(std::move(key), std::move(parsed)).first->second;
}

// Quote-aware CSV split for WC3 Profile TXT fields (e.g. Tip="Lv1, a","Lv2, b"), supporting "" escapes.
static std::vector<std::string> split_csv_quoted(std::string_view s) {
    std::vector<std::string> res;
    if (s.empty()) return res;
    for (size_t i = 0u, n = s.size(); i <= n; ) {
        std::string item;
        if (i < n && s[i] == '"') {
            for (++i; i < n; ) {
                if (s[i] != '"') { item.push_back(s[i++]); continue; }
                if (i + 1u < n && s[i + 1u] == '"') { item.push_back('"'); i += 2u; }
                else { ++i; break; }
            }
        }
        while (i < n && s[i] != ',') item.push_back(s[i++]);
        res.push_back(std::move(item));
        if (i >= n || s[i] != ',') break;
        if (++i == n) { res.emplace_back(); break; }
    }
    return res;
}

static std::string join_csv_quoted(const std::vector<std::string>& parts, bool quote_if_multi_str) {
    if (parts.empty()) return {};
    if (parts.size() == 1u) return parts[0];
    bool need_q = false;
    if (quote_if_multi_str) {
        for (const auto& p : parts) if (p.find_first_of(",\"") != std::string::npos) { need_q = true; break; }
    }
    size_t total = parts.size();
    for (const auto& p : parts) total += p.size() + (need_q ? 4u : 0u);
    std::string out;
    out.reserve(total);
    for (size_t k = 0u; k < parts.size(); ++k) {
        if (k > 0u) out.push_back(',');
        if (!need_q) { out += parts[k]; continue; }
        out.push_back('"');
        for (char c : parts[k]) {
            if (c == '"') out.push_back('"');
            out.push_back(c);
        }
        out.push_back('"');
    }
    return out;
}

static uint32_t parse_meta_type(std::string_view t) noexcept {
    if (t == "real") return 1u;
    if (t == "unreal") return 2u;
    static constexpr std::string_view kIntTypes[] = {
        "int", "bool", "spellDetail", "morphFlags", "silenceFlags", "stackFlags",
        "pickFlags", "defenseTypeInt", "attackBits", "interactionFlags",
        "detectionType", "versionFlags", "channelFlags", "channelType",
        "deathType", "fullFlags", "teamColor"
    };
    for (std::string_view k : kIntTypes) if (t == k) return 0u;
    return 3u;
}

static void parse_slk_buffer(std::string_view content, SlkTable& table) {
    if (content.empty()) return;
    constexpr size_t kMaxSlkCols = 4096u, kMaxSlkRows = 65536u;

    auto scan_xy = [](const char* p, size_t cur, size_t end, size_t& x, size_t& y) noexcept {
        const auto* semi = static_cast<const char*>(std::memchr(p + cur, ';', end - cur));
        const size_t seg_end = semi ? static_cast<size_t>(semi - p) : end;
        if (seg_end > cur + 1u) {
            if (p[cur] == 'X') x = parse_uint_fast(p + cur + 1u, p + seg_end);
            else if (p[cur] == 'Y') y = parse_uint_fast(p + cur + 1u, p + seg_end);
        }
        return seg_end + 1u;
    };

    SlkCatalogStore& store = table.store();
    size_t reserve_cols = 64u, cur_x = 0u, cur_y = 0u;
    std::vector<uint16_t> col_fids(129u, SlkFieldInterner::kInvalidId);
    std::vector<SlkSingle*> row_singles(4097u, nullptr);
    struct DeferredCell { uint32_t x, y; const char* data; uint32_t len; bool is_str; };
    std::vector<DeferredCell> deferred;
    std::string scratch;

    auto try_store = [&](size_t x, size_t y, const char* ptr, uint32_t len, bool is_q) -> bool {
        if (y >= row_singles.size() || x >= col_fids.size()) return false;
        SlkSingle* row_s = row_singles[y];
        const uint16_t fid = col_fids[x];
        if (!row_s || fid == SlkFieldInterner::kInvalidId) return false;
        row_s->set_raw(fid, ptr, len, is_q, false);
        return true;
    };

    for_each_line(content, 0u, [&](std::string_view line) {
        if (line.size() < 2u || line[1] != ';') return true;
        const char* const p = line.data();
        const size_t line_end = line.size();
        if (p[0] == 'B') {
            size_t mx = 0u, my = 0u;
            for (size_t cur = 2u; cur < line_end; ) cur = scan_xy(p, cur, line_end, mx, my);
            if (mx >= 2u && my >= 2u) {
                mx = (std::min)(mx, kMaxSlkCols);
                my = (std::min)(my, kMaxSlkRows);
                reserve_cols = (std::min)(mx, static_cast<size_t>(64u));
                if (table.empty() && my > 16u) table.reserve(my);
                if (mx + 1u > col_fids.size()) col_fids.resize(mx + 1u, SlkFieldInterner::kInvalidId);
                if (my + 1u > row_singles.size()) row_singles.resize(my + 1u, nullptr);
            }
            return true;
        }
        if (p[0] != 'C') return true;
        for (size_t cur = 2u; cur < line_end; ) {
            if (p[cur] != 'K') { cur = scan_xy(p, cur, line_end, cur_x, cur_y); continue; }
            size_t val_end = cur + 1u;
            for (bool in_q = false; val_end < line_end; ++val_end) {
                if (p[val_end] == '"') in_q = !in_q;
                else if (p[val_end] == ';' && !in_q) break;
            }
            const std::string_view kval(p + cur + 1u, val_end - (cur + 1u));
            if (cur_x <= kMaxSlkCols && cur_y <= kMaxSlkRows) {
                if (cur_y == 1u && cur_x >= 2u) {
                    if (cur_x >= col_fids.size()) col_fids.resize(cur_x + 1u, SlkFieldInterner::kInvalidId);
                    if (const std::string_view hdr = decode_sylk_atom(kval, scratch); !hdr.empty()) {
                        col_fids[cur_x] = store.interner.intern(hdr);
                    }
                } else if (cur_x == 1u && cur_y >= 2u) {
                    if (cur_y >= row_singles.size()) row_singles.resize(cur_y + 1u, nullptr);
                    const uint32_t obj_id = ObjectManager::str_to_id(decode_sylk_atom(kval, scratch));
                    if (obj_id >= 0x303030u) {
                        SlkSingle& single = table.get_or_create(obj_id);
                        if (single.empty()) single.reserve_fields(reserve_cols);
                        row_singles[cur_y] = &single;
                    } else {
                        row_singles[cur_y] = nullptr;
                    }
                } else if (cur_x >= 2u && cur_y >= 2u && !kval.empty()) {
                    bool is_q = false;
                    const std::string_view decoded = decode_sylk_atom(kval, scratch, &is_q);
                    const char* ptr = store.arena.alloc_copy(decoded);
                    const uint32_t out_len = static_cast<uint32_t>(decoded.size());
                    if (!try_store(cur_x, cur_y, ptr, out_len, is_q)) {
                        deferred.push_back({ static_cast<uint32_t>(cur_x), static_cast<uint32_t>(cur_y), ptr, out_len, is_q });
                    }
                }
            }
            cur = val_end + 1u;
        }
        return true;
    });

    for (const auto& c : deferred) try_store(c.x, c.y, c.data, c.len, c.is_str);
}

struct ObjCsvAccum {
    struct Entry {
        uint16_t fid = SlkFieldInterner::kInvalidId;
        std::vector<std::string> parts;
        bool is_str = true;
    };
    std::vector<Entry> items;

    Entry* find(uint16_t fid) noexcept {
        for (auto& e : items) if (e.fid == fid) return &e;
        return nullptr;
    }

    void set_part(const SlkSingle& single, uint16_t fid, size_t idx, std::string_view val_sv, bool is_str_val) {
        Entry* target = find(fid);
        if (target) {
            if (is_str_val) target->is_str = true;
        } else {
            target = &items.emplace_back(Entry{ fid, {}, is_str_val });
            if (const SlkCellPayload* existing = single.find_by_id(fid)) {
                const std::string_view orig = existing->view();
                if (existing->was_single_quoted()) target->parts.emplace_back(orig);
                else if (!orig.empty()) target->parts = split_csv_quoted(orig);
            }
        }
        if (target->parts.size() <= idx) target->parts.resize(idx + 1u, is_str_val ? std::string() : std::string("0"));
        target->parts[idx].assign(val_sv.data(), val_sv.size());
    }

    void erase(uint16_t fid) {
        if (Entry* e = find(fid)) { *e = std::move(items.back()); items.pop_back(); }
    }

    void flush(SlkSingle& single, SlkCatalogStore& store) const {
        for (const auto& acc : items) {
            const std::string joined = join_csv_quoted(acc.parts, acc.is_str);
            set_arena_val(single, store, acc.fid, joined, acc.is_str, acc.parts.size() == 1u && acc.is_str);
        }
    }
};

static bool read_obj_mod_value(BinReader& r, uint32_t var_type, char num_buf[64], std::string_view& out) noexcept {
    if (var_type == 3u) return r.read_cstr(out);
    if (var_type > 2u) return false;
    int n = 0;
    if (var_type == 0u) {
        int32_t iv = 0;
        if (!r.read_le(iv)) return false;
        n = std::snprintf(num_buf, 64, "%d", iv);
    } else {
        float fv = 0.0f;
        if (!r.read_le(fv)) return false;
        n = std::snprintf(num_buf, 64, "%f", fv);
    }
    out = std::string_view(num_buf, n > 0 ? static_cast<size_t>(n) : 0u);
    return true;
}

} // namespace

ObjectManager::ObjectManager(InterfaceStorm& storm)
    : storm_(storm), wes_store_(std::make_unique<SlkCatalogStore>()), wes_map_(wes_store_.get()) {}

uint32_t ObjectManager::str_to_id(std::string_view s) noexcept {
    if (s.size() < 4u) return 0u;
    uint32_t id = 0u;
    std::memcpy(&id, s.data(), 4u);
    return id;
}

std::string ObjectManager::id_to_str(uint32_t id) {
    char buf[4];
    std::memcpy(buf, &id, 4u);
    return std::string(buf, 4u);
}

void ObjectManager::ensure_wts() {
    if (wts_loaded_) return;
    wts_loaded_ = true;
    if (!storm_.has("war3map.wts")) return;
    const std::string content = storm_.load("war3map.wts");
    const size_t start_pos = skip_utf8_bom(content);
    auto at_bol = [&](size_t p, size_t base) noexcept {
        return p == base || content[p - 1u] == '\n' || content[p - 1u] == '\r';
    };
    for (size_t pos = start_pos; pos < content.size(); ) {
        const size_t sp = content.find("STRING ", pos);
        if (sp == std::string::npos) break;
        pos = sp + 7u;
        if (!at_bol(sp, start_pos)) continue;
        char* end_ptr = nullptr;
        const long idx = std::strtol(content.c_str() + pos, &end_ptr, 10);
        if (end_ptr == content.c_str() + pos) continue;
        const size_t open_b = content.find('{', static_cast<size_t>(end_ptr - content.c_str()));
        const size_t body_s = (open_b != std::string::npos) ? content.find('\n', open_b) : std::string::npos;
        if (body_s == std::string::npos) break;
        const size_t b_start = body_s + 1u;
        size_t close_b = b_start;
        while (close_b < content.size() && !(content[close_b] == '}' && at_bol(close_b, b_start))) ++close_b;
        if (close_b >= content.size()) break;
        size_t b_end = close_b;
        if (b_end > b_start && content[b_end - 1u] == '\n') --b_end;
        if (b_end > b_start && content[b_end - 1u] == '\r') --b_end;
        wts_map_[static_cast<int>(idx)] = content.substr(b_start, b_end - b_start);
        pos = close_b + 1u;
    }
}

std::string ObjectManager::resolve_wts(std::string_view s) {
    if (s.size() < 9u || s.compare(0u, 8u, "TRIGSTR_") != 0) return std::string(s);
    char buf[32];
    const size_t n = (std::min)(s.size() - 8u, sizeof(buf) - 1u);
    std::memcpy(buf, s.data() + 8u, n);
    buf[n] = '\0';
    char* end_ptr = nullptr;
    errno = 0;
    const long idx = std::strtol(buf, &end_ptr, 10);
    if (!end_ptr || end_ptr == buf || errno == ERANGE) return std::string(s);
    ensure_wts();
    const auto it = wts_map_.find(static_cast<int>(idx));
    return (it != wts_map_.end()) ? it->second : std::string(s);
}

void ObjectManager::ensure_wes() {
    if (wes_loaded_) return;
    wes_loaded_ = true;
    constexpr const char* kWesPath = "UI\\WorldEditStrings.txt";
    if (!storm_.has(kWesPath)) return;
    bool in_target = false;
    for_each_txt_line(storm_.load(kWesPath),
        [&](std::string_view sec) { in_target = iequals_ascii(sec, "WorldEditStrings"); },
        [&](std::string_view key, std::string_view raw_val) {
            if (in_target) set_arena_field(wes_map_, *wes_store_, key, strip_outer_quotes(raw_val), true, false);
        });
}

std::string const& ObjectManager::convert_string(std::string const& str) {
    if (auto it = converted_cache_.find(str); it != converted_cache_.end()) return it->second;
    std::string res = str;
    if (res.compare(0u, 8u, "TRIGSTR_") == 0) {
        res = resolve_wts(res);
    } else if (res.compare(0u, 9u, "WESTRING_") == 0) {
        ensure_wes();
        std::string_view wes_val;
        bool is_s = true;
        if (wes_map_.find_view(res, wes_val, is_s)) res = resolve_wts(wes_val);
    }
    const std::string_view trimmed = trim_view(res);
    if (trimmed == "-") res.clear();
    else if (trimmed == "_") res = "_";
    return converted_cache_.emplace(str, std::move(res)).first->second;
}

const ParsedMetaCache* ObjectManager::get_or_parse_meta(const char* meta_filename) {
    return get_or_load_cached(storm_, meta_cache_, meta_filename, [](const std::string& content, ParsedMetaCache& cache) {
        SlkTable raw_meta;
        parse_slk_buffer(content, raw_meta);
        const SlkFieldInterner& intern = raw_meta.store().interner;
        const uint16_t f_type = intern.find("type"), f_idx = intern.find("index"), f_data = intern.find("data");
        const uint16_t f_ext = intern.find("stringExt"), f_fld = intern.find("field"), f_slk = intern.find("slk");

        cache.by_id.reserve(raw_meta.size());
        for (const auto& [id, row] : std::as_const(raw_meta)) {
            ParsedMetaEntry m;
            m.id = id;
            auto cell = [&](uint16_t fid) -> const SlkCellPayload* {
                return fid != SlkFieldInterner::kInvalidId ? row.find_by_id(fid) : nullptr;
            };
            auto cell_l = [&](uint16_t fid, long def) -> long {
                const auto* c = cell(fid);
                return c ? std::strtol(c->data, nullptr, 10) : def;
            };
            if (auto* c = cell(f_type)) m.type = parse_meta_type(c->view());
            m.index = static_cast<int32_t>(cell_l(f_idx, -1));
            if (auto* c = cell(f_data)) m.data = static_cast<uint32_t>(std::strtoul(c->data, nullptr, 10));
            m.stringExt = (cell_l(f_ext, 0) != 0);
            if (auto* c = cell(f_fld))  m.field.assign(c->data, c->len);
            if (auto* c = cell(f_slk)) {
                m.is_profile = iequals_ascii(c->view(), "Profile");
                m.is_unit_abilities = (c->view() == "UnitAbilities");
            }
            if (m.field == "Data" && m.data > 0u && m.data <= 26u) {
                m.field.push_back(static_cast<char>('A' + m.data - 1u));
                cache.by_id_data[(static_cast<uint64_t>(m.id) << 32) | m.data] = m;
            }
            cache.by_id[m.id] = std::move(m);
        }
    });
}

const ParsedTxtCache* ObjectManager::get_or_parse_txt(const char* filename) {
    return get_or_load_cached(storm_, txt_cache_, filename, [](const std::string& content, ParsedTxtCache& cache) {
        uint32_t cur_id = 0u;
        bool valid_sec = false;
        for_each_txt_line(content,
            [&](std::string_view sec) { valid_sec = (sec.size() == 4u); if (valid_sec) cur_id = str_to_id(sec); },
            [&](std::string_view k, std::string_view raw_v) {
                if (!valid_sec) return;
                bool sq = false;
                const std::string_view v = unwrap_txt_val(raw_v, sq);
                cache.entries.push_back({ cur_id, { cache.arena.alloc_copy(k), k.size() }, { cache.arena.alloc_copy(v), v.size() }, sq });
            });
    });
}

void ObjectManager::load_txt(const char* filename, SlkTable& table, bool only_existing) {
    const ParsedTxtCache* parsed = get_or_parse_txt(filename);
    if (!parsed || parsed->entries.empty()) return;
    SlkCatalogStore& store = table.store();
    uint32_t last_id = ~0u;
    SlkSingle* cur = nullptr;
    for (const auto& e : parsed->entries) {
        if (e.obj_id != last_id) {
            last_id = e.obj_id;
            cur = only_existing ? table.find_ptr(e.obj_id) : &table.get_or_create(e.obj_id);
        }
        if (cur) set_arena_field(*cur, store, e.key, e.val, true, e.was_single_quoted);
    }
}

void ObjectManager::load_obj(const char* meta_filename, const char* obj_filename, bool has_level, SlkTable& table) {
    if (!storm_.has(obj_filename)) return;
    const ParsedMetaCache* meta_cache = get_or_parse_meta(meta_filename);
    if (!meta_cache) return;
    const std::string obj_buf = storm_.load(obj_filename);
    if (obj_buf.size() < 12u) return;

    BinReader r{ obj_buf.data(), obj_buf.size() };
    uint32_t version = 0u;
    if (!r.read_le(version) || (version != 1u && version != 2u)) return;

    SlkCatalogStore& store = table.store();
    const uint16_t fid_code = store.interner.intern("code");
    std::unordered_map<uint32_t, const SlkSingle*> orig_snaps;
    ObjCsvAccum csv_accum;
    csv_accum.items.reserve(16u);
    char lvl_buf[96];

    auto level_field = [&](const std::string& base_name, uint32_t lv) -> std::string_view {
        const int n = std::snprintf(lvl_buf, sizeof(lvl_buf), "%s%u", base_name.c_str(), lv);
        return { lvl_buf, (n > 0 && static_cast<size_t>(n) < sizeof(lvl_buf)) ? static_cast<size_t>(n) : 0u };
    };

    for (int tbl_idx = 0; tbl_idx < 2; ++tbl_idx) {
        uint32_t obj_count = 0u;
        if (!r.read_le(obj_count)) return;
        if (tbl_idx == 1 && obj_count > 16u) table.reserve(table.size() + obj_count);

        for (uint32_t i = 0u; i < obj_count; ++i) {
            uint32_t base_id = 0u, new_id = 0u, mod_count = 0u;
            if (!r.read_le(base_id) || !r.read_le(new_id) || !r.read_le(mod_count)) return;
            const uint32_t actual_id = new_id ? new_id : base_id;

            SlkSingle* sp = table.find_ptr(actual_id);
            if (tbl_idx == 0 && sp && orig_snaps.find(actual_id) == orig_snaps.end()) {
                const SlkSingle* snap = table.push_orig_snapshot(std::move(*sp));
                orig_snaps.emplace(actual_id, snap);
                *sp = SlkSingle(&store);
                sp->set_parent(snap);
            } else if (!sp) {
                const auto snap_it = (tbl_idx == 1) ? orig_snaps.find(base_id) : orig_snaps.end();
                const SlkSingle* tpl = (snap_it != orig_snaps.end()) ? snap_it->second : table.find_ptr(base_id);
                sp = &table.get_or_create(actual_id);
                if (tpl) {
                    sp->set_parent(tpl);
                    sp->reserve_fields((std::min)(static_cast<size_t>(mod_count) + 2u, static_cast<size_t>(32u)));
                    char code_buf[4];
                    std::memcpy(code_buf, &base_id, 4u);
                    set_arena_val(*sp, store, fid_code, { code_buf, 4u }, true, false);
                }
            }

            csv_accum.items.clear();
            for (uint32_t j = 0u; j < mod_count; ++j) {
                uint32_t meta_id = 0u, var_type = 0u, level = 0u, data_ind = 0u, end_marker = 0u;
                if (!r.read_le(meta_id) || !r.read_le(var_type)) return;
                if (has_level && (!r.read_le(level) || !r.read_le(data_ind))) return;

                char num_buf[64];
                std::string_view val_sv;
                if (!read_obj_mod_value(r, var_type, num_buf, val_sv) || !r.read_le(end_marker)) return;

                const ParsedMetaEntry* meta = nullptr;
                if (has_level && data_ind > 0u) {
                    if (auto it = meta_cache->by_id_data.find((static_cast<uint64_t>(meta_id) << 32) | data_ind);
                        it != meta_cache->by_id_data.end()) meta = &it->second;
                }
                if (!meta) {
                    if (auto it = meta_cache->by_id.find(meta_id); it != meta_cache->by_id.end()) meta = &it->second;
                }
                if (!meta || meta->field.empty()) continue;

                std::string val_owned;
                if (meta->stringExt && val_sv.size() >= 9u && val_sv.compare(0u, 8u, "TRIGSTR_") == 0) {
                    val_owned = resolve_wts(val_sv);
                    val_sv = val_owned;
                }

                const bool is_str_val = (meta->type == 3u);
                if (meta->is_profile && has_level && level > 0u && meta->index < 0) {
                    if (level - 1u < 128u) {
                        csv_accum.set_part(*sp, store.interner.intern(meta->field), level - 1u, val_sv, is_str_val);
                    }
                    set_arena_field(*sp, store, level_field(meta->field, level), val_sv, is_str_val, is_str_val);
                    continue;
                }

                const std::string_view fname = (has_level && level > 0u && !meta->is_profile)
                    ? level_field(meta->field, level)
                    : std::string_view(meta->field);
                const uint16_t fid = store.interner.intern(fname);
                if (meta->index < 0) {
                    if (meta->is_unit_abilities && fname == "auto" && val_sv.empty()) val_sv = "_";
                    csv_accum.erase(fid);
                    set_arena_val(*sp, store, fid, val_sv, is_str_val, is_str_val);
                } else if (meta->index < 16) {
                    csv_accum.set_part(*sp, fid, static_cast<size_t>(meta->index), val_sv, is_str_val);
                }
            }
            csv_accum.flush(*sp, store);
        }
    }
}

const SlkTable& ObjectManager::load(CATALOG_TYPE type) {
    int idx = static_cast<int>(type);
    if (idx < 0 || idx >= 8) idx = 0;
    if (tables_[idx]) return *tables_[idx];

    auto tbl = std::make_unique<SlkTable>();
    struct CatalogSpec {
        const char* slks[5];
        const char* race_stem;
        bool race_8, txt_only_existing;
        const char* extra_txts[4];
        const char* meta;
        const char* obj;
        bool has_level, load_skin;
    };
    static constexpr CatalogSpec kSpecs[8] = {
        { { "Units\\AbilityData.slk" }, "Ability", true, true, {}, "Units\\AbilityMetaData.slk", "war3map.w3a", true, true },
        { { "Units\\AbilityBuffData.slk" }, "Ability", true, true, {}, "Units\\AbilityBuffMetaData.slk", "war3map.w3h", false, true },
        { { "Units\\UnitUI.slk", "Units\\UnitData.slk", "Units\\UnitBalance.slk", "Units\\UnitAbilities.slk", "Units\\UnitWeapons.slk" },
          "Unit", false, false, {}, "Units\\UnitMetaData.slk", "war3map.w3u", false, true },
        { { "Units\\ItemData.slk" }, nullptr, false, false, { "Units\\ItemStrings.txt", "Units\\ItemFunc.txt" }, "Units\\UnitMetaData.slk", "war3map.w3t", false, true },
        { { "Units\\UpgradeData.slk" }, "Upgrade", false, false, {}, "Units\\UpgradeMetaData.slk", "war3map.w3q", true, true },
        { { "Doodads\\Doodads.slk" }, nullptr, false, false, {}, "Doodads\\DoodadMetaData.slk", "war3map.w3d", true, true },
        { { "Units\\DestructableData.slk" }, nullptr, false, false, {}, "Units\\DestructableMetaData.slk", "war3map.w3b", false, true },
        { {}, nullptr, false, false, { kMiscTxtFiles[0], kMiscTxtFiles[1], kMiscTxtFiles[2], kMiscTxtFiles[3] }, nullptr, nullptr, false, false },
    };

    const auto& s = kSpecs[idx];
    for (const char* f : s.slks) if (f && storm_.has(f)) parse_slk_buffer(storm_.load(f), *tbl);
    if (s.race_stem) {
        static constexpr const char* kRaces[] = {
            "Campaign", "Common", "Human", "Neutral", "NightElf", "Orc", "Undead", "Item"
        };
        std::string path;
        for (const char* suf : { "Strings.txt", "Func.txt" }) {
            for (size_t i = 0u; i < 8u; ++i) {
                if (!s.race_8 && (i == 1u || i == 7u)) continue;
                path.assign("Units\\").append(kRaces[i]).append(s.race_stem).append(suf);
                load_txt(path.c_str(), *tbl, s.txt_only_existing);
            }
        }
    }
    for (const char* f : s.extra_txts) if (f) load_txt(f, *tbl, s.txt_only_existing);
    if (s.meta && s.obj) load_obj(s.meta, s.obj, s.has_level, *tbl);
    if (s.load_skin) load_txt("war3mapSkin.txt", *tbl, true);

    tables_[idx] = std::move(tbl);
    return *tables_[idx];
}

const SlkMiscTable& ObjectManager::load_misc() {
    if (misc_table_) return *misc_table_;
    auto tbl = std::make_unique<SlkMiscTable>();
    SlkCatalogStore& store = tbl->store();
    for (const char* f : kMiscTxtFiles) {
        if (!storm_.has(f)) continue;
        SlkSingle* cur = nullptr;
        for_each_txt_line(storm_.load(f),
            [&](std::string_view sec) { cur = sec.empty() ? nullptr : &tbl->get_or_create(sec); },
            [&](std::string_view k, std::string_view raw_v) {
                if (!cur) return;
                bool sq = false;
                const std::string_view v = unwrap_txt_val(raw_v, sq);
                set_arena_field(*cur, store, k, v, true, sq);
            });
    }
    misc_table_ = std::move(tbl);
    return *misc_table_;
}

} // namespace slk

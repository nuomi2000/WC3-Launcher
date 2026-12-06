#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "../../tests/native/third_party/lua53/lua.h"
#include "../../tests/native/third_party/lua53/lauxlib.h"
}

namespace {

static constexpr int kMaxAllowedJsonDepth = 1000;
static constexpr size_t kMaxJsonBufSize = 64u * 1024u * 1024u;
static const char* const kJsonBufMetaName = "CloudScript.JsonBufMeta";

struct JsonConfig {
    int encodeSparseConvert = 0, encodeSparseRatio = 2, encodeSparseSafe = 10;
    int encodeMaxDepth = 1000, decodeMaxDepth = 1000, encodeNumberPrecision = 14;
    int encodeKeepBuffer = 1, encodeInvalidNumbers = 0, decodeInvalidNumbers = 1, encodeEmptyTableAsObject = 1;
};

static JsonConfig* GetConfigChecked(lua_State* L, int maxArgs, bool exactOne = false) {
    auto* cfg = static_cast<JsonConfig*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!cfg) luaL_error(L, "BUG: Unable to fetch CJSON configuration");
    if (exactOne && lua_gettop(L) != 1) luaL_error(L, "expected 1 argument");
    if (!exactOne && maxArgs >= 0 && lua_gettop(L) > maxArgs) luaL_error(L, "found too many arguments");
    return cfg;
}

static int ConfigBoolean(lua_State* L, int idx, int* val, bool allowNull = false) {
    if (!lua_isnoneornil(L, idx)) {
        if (lua_isboolean(L, idx)) *val = lua_toboolean(L, idx) ? 1 : 0;
        else {
            const char* s = luaL_checkstring(L, idx);
            if (std::strcmp(s, "on") == 0) *val = 1;
            else if (std::strcmp(s, "off") == 0) *val = 0;
            else if (allowNull && std::strcmp(s, "null") == 0) *val = 2;
            else luaL_argerror(L, idx, "invalid option");
        }
    }
    if (allowNull && *val == 2) lua_pushliteral(L, "null");
    else lua_pushboolean(L, *val);
    return 1;
}

static int ConfigInteger(lua_State* L, int idx, int* val, int minVal, int maxVal) {
    if (!lua_isnoneornil(L, idx)) {
        const lua_Integer v = luaL_checkinteger(L, idx);
        if (v < minVal || v > maxVal) luaL_error(L, "expected integer between %d and %d", minVal, maxVal);
        *val = static_cast<int>(v);
    }
    lua_pushinteger(L, *val);
    return 1;
}

template <int JsonConfig::*Field, bool AllowNull = false>
static int l_cfg_bool(lua_State* L) { return ConfigBoolean(L, 1, &(GetConfigChecked(L, 1)->*Field), AllowNull); }

template <int JsonConfig::*Field, int MinVal, int MaxVal>
static int l_cfg_int(lua_State* L) { return ConfigInteger(L, 1, &(GetConfigChecked(L, 1)->*Field), MinVal, MaxVal); }

static int l_encode_sparse_array(lua_State* L) {
    JsonConfig* cfg = GetConfigChecked(L, 3);
    ConfigBoolean(L, 1, &cfg->encodeSparseConvert);
    ConfigInteger(L, 2, &cfg->encodeSparseRatio, 0, INT_MAX);
    ConfigInteger(L, 3, &cfg->encodeSparseSafe, 0, INT_MAX);
    return 3;
}

struct JsonBuf {
    char* data = nullptr;
    size_t size = 0, cap = 0;

    bool append(const char* s, size_t n) {
        if (n == 0u) return true;
        if (n > kMaxJsonBufSize || size > kMaxJsonBufSize - n) return false;
        const size_t needed = size + n;
        if (needed > cap) {
            size_t next = cap ? cap : 256u;
            while (next < needed) next = (next > kMaxJsonBufSize / 2u) ? needed : (next * 2u);
            char* p = static_cast<char*>(std::realloc(data, next));
            if (!p) return false;
            data = p;
            cap = next;
        }
        std::memcpy(data + size, s, n);
        size += n;
        return true;
    }

    bool pushChar(char c) { return append(&c, 1u); }
    void release() { std::free(data); data = nullptr; size = cap = 0; }
};

static int JsonBufGc(lua_State* L) { if (auto* b = static_cast<JsonBuf*>(luaL_testudata(L, 1, kJsonBufMetaName))) b->release(); return 0; }

static JsonBuf* NewJsonBuf(lua_State* L) {
    auto* b = static_cast<JsonBuf*>(lua_newuserdata(L, sizeof(JsonBuf)));
    *b = {};
    if (luaL_newmetatable(L, kJsonBufMetaName)) {
        lua_pushcfunction(L, JsonBufGc);
        lua_setfield(L, -2, "__gc");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
    }
    lua_setmetatable(L, -2);
    return b;
}

static constexpr char kEscRaw[] = "\"\\/\b\f\n\r\t";
static constexpr char kEscTag[] = "\"\\/bfnrt";

struct JsonEncoder {
    lua_State* L;
    JsonConfig* cfg;
    JsonBuf* out;
    char errMsg[256] = {};

    bool fail(const char* fmt, ...) {
        va_list ap; va_start(ap, fmt);
        std::vsnprintf(errMsg, sizeof(errMsg), fmt, ap);
        va_end(ap);
        return false;
    }
    bool failOom() { return fail("Cannot serialise: output exceeds maximum buffer size or out of memory"); }
    bool put(char c) { return out->pushChar(c) || failOom(); }
    bool app(const char* s, size_t n) { return out->append(s, n) || failOom(); }
    bool appLit(const char* s) { return app(s, std::strlen(s)); }

    bool appendEscaped(const char* s, size_t len) {
        if (!put('"')) return false;
        for (size_t i = 0; i < len; ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (const char* m = c ? std::strchr(kEscRaw, static_cast<char>(c)) : nullptr) {
                const char seq[2] = { '\\', kEscTag[m - kEscRaw] };
                if (!app(seq, 2)) return false;
            } else if (c < 0x20 || c == 0x7F) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                if (!app(buf, 6)) return false;
            } else if (!put(static_cast<char>(c))) return false;
        }
        return put('"');
    }

    int checkArrayLength(int tblIdx) {
        int maxIdx = 0, items = 0;
        lua_pushnil(L);
        while (lua_next(L, tblIdx) != 0) {
            double ip = 0.0;
            const double k = (lua_type(L, -2) == LUA_TNUMBER) ? lua_tonumber(L, -2) : 0.0;
            if (lua_type(L, -2) == LUA_TNUMBER && std::modf(k, &ip) == 0.0 && k >= 1.0 && k <= static_cast<double>(INT_MAX)) {
                if (static_cast<int>(k) > maxIdx) maxIdx = static_cast<int>(k);
                ++items;
                lua_pop(L, 1);
                continue;
            }
            lua_pop(L, 2);
            return -1;
        }
        if (maxIdx == 0) return 0;
        if (cfg->encodeSparseRatio > 0 &&
            static_cast<int64_t>(maxIdx) > static_cast<int64_t>(items) * cfg->encodeSparseRatio &&
            maxIdx > cfg->encodeSparseSafe) {
            return cfg->encodeSparseConvert ? -1 : (fail("Cannot serialise table: excessively sparse array"), -2);
        }
        return maxIdx;
    }

    bool encodeTable(int idx, int depth) {
        if (depth > cfg->encodeMaxDepth || !lua_checkstack(L, 6)) return fail("Cannot serialise, excessive nesting (%d)", depth);
        const int absIdx = lua_absindex(L, idx), arrayLen = checkArrayLength(absIdx);
        if (arrayLen == -2) return false;
        if (arrayLen == 0 && !cfg->encodeEmptyTableAsObject) return app("[]", 2);
        if (arrayLen > 0) {
            if (!put('[')) return false;
            for (int i = 1; i <= arrayLen; ++i) {
                if (i > 1 && !put(',')) return false;
                lua_rawgeti(L, absIdx, i);
                const bool ok = encodeValue(-1, depth);
                lua_pop(L, 1);
                if (!ok) return false;
            }
            return put(']');
        }
        if (!put('{')) return false;
        bool first = true;
        for (lua_pushnil(L); lua_next(L, absIdx) != 0; lua_pop(L, 1)) {
            bool ok = first || put(',');
            first = false;
            const int kt = lua_type(L, -2);
            if (ok && (kt == LUA_TSTRING || kt == LUA_TNUMBER)) {
                size_t klen = 0;
                if (kt == LUA_TNUMBER) lua_pushvalue(L, -2);
                const char* kstr = lua_tolstring(L, kt == LUA_TNUMBER ? -1 : -2, &klen);
                ok = appendEscaped(kstr, klen) && put(':');
                if (kt == LUA_TNUMBER) lua_pop(L, 1);
            } else if (ok) ok = fail("Cannot serialise %s: table key must be a number or string", luaL_typename(L, -2));
            if (!ok || !encodeValue(-1, depth)) { lua_pop(L, 2); return false; }
        }
        return put('}');
    }

    bool encodeValue(int idx, int depth) {
        const int t = lua_type(L, idx);
        if (t == LUA_TNIL || (t == LUA_TLIGHTUSERDATA && lua_touserdata(L, idx) == nullptr)) return app("null", 4);
        if (t == LUA_TBOOLEAN) return lua_toboolean(L, idx) ? app("true", 4) : app("false", 5);
        if (t == LUA_TSTRING) {
            size_t len = 0;
            const char* s = lua_tolstring(L, idx, &len);
            return appendEscaped(s, len);
        }
        if (t == LUA_TTABLE) return encodeTable(idx, depth + 1);
        if (t != LUA_TNUMBER) return fail("Cannot serialise %s: type not supported", lua_typename(L, t));

        char buf[64];
        int n = -1;
        if (lua_isinteger(L, idx)) {
            n = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(lua_tointeger(L, idx)));
        } else {
            const double num = lua_tonumber(L, idx);
            if (std::isnan(num) || std::isinf(num)) {
                if (cfg->encodeInvalidNumbers == 0) return fail("Cannot serialise number: must not be NaN or Infinity");
                return appLit(cfg->encodeInvalidNumbers == 2 ? "null"
                    : (std::isnan(num) ? "NaN" : (num < 0 ? "-Infinity" : "Infinity")));
            }
            n = std::snprintf(buf, sizeof(buf), "%.*g", cfg->encodeNumberPrecision, num);
        }
        return (n >= 0 && app(buf, static_cast<size_t>(n))) || failOom();
    }
};

static int l_encode(lua_State* L) {
    JsonConfig* cfg = GetConfigChecked(L, -1, true);
    JsonEncoder enc{ L, cfg, NewJsonBuf(L) };
    const bool ok = enc.encodeValue(1, 0);
    if (ok) lua_pushlstring(L, enc.out->data ? enc.out->data : "", enc.out->size);
    enc.out->release();
    return ok ? 1 : luaL_error(L, "%s", enc.errMsg);
}

struct DecodeState {
    lua_State* L;
    JsonConfig* cfg;
    JsonBuf* scratch;
    const char* src;
    size_t len, pos;

    void skipWs() { while (pos < len && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) ++pos; }
    bool eat(char c) { if (pos < len && src[pos] == c) { ++pos; return true; } return false; }
    int charPos() const { return static_cast<int>(pos + 1); }
    [[noreturn]] void errAt(const char* fmt) const { luaL_error(L, fmt, charPos()); }
};

static bool AppendUtf8(JsonBuf& out, uint32_t cp) {
    if (cp > 0x10FFFFu) return true;
    char b[4];
    size_t n = 1;
    if (cp <= 0x7Fu) b[0] = static_cast<char>(cp);
    else {
        static constexpr uint8_t kLead[3] = { 0xC0u, 0xE0u, 0xF0u };
        const int idx = (cp <= 0x7FFu) ? 0 : (cp <= 0xFFFFu ? 1 : 2);
        n = static_cast<size_t>(idx + 2);
        for (size_t i = n - 1; i > 0; --i, cp >>= 6) b[i] = static_cast<char>(0x80u | (cp & 0x3Fu));
        b[0] = static_cast<char>(kLead[idx] | cp);
    }
    return out.append(b, n);
}

static bool ParseHex4(const char* p, uint32_t& outVal) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        const char c = p[i];
        const int d = (c >= '0' && c <= '9') ? (c - '0')
                    : (c >= 'a' && c <= 'f') ? (c - 'a' + 10)
                    : (c >= 'A' && c <= 'F') ? (c - 'A' + 10) : -1;
        if (d < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    outVal = v;
    return true;
}

static void DecodeString(DecodeState& ds) {
    ++ds.pos;
    JsonBuf& out = *ds.scratch;
    out.size = 0;
    while (ds.pos < ds.len) {
        const char c = ds.src[ds.pos++];
        if (c == '"') { lua_pushlstring(ds.L, out.data ? out.data : "", out.size); return; }
        if (static_cast<unsigned char>(c) < 0x20u) luaL_error(ds.L, "invalid token at character %d", static_cast<int>(ds.pos));
        if (c != '\\') { if (!out.pushChar(c)) luaL_error(ds.L, "out of memory"); continue; }
        if (ds.pos >= ds.len) luaL_error(ds.L, "unexpected end of string");
        const char esc = ds.src[ds.pos++];
        bool ok = true;
        if (esc == 'u') {
            uint32_t cp = 0, low = 0;
            if (ds.pos + 4 > ds.len || !ParseHex4(ds.src + ds.pos, cp)) luaL_error(ds.L, "invalid unicode escape code");
            ds.pos += 4;
            if (cp >= 0xDC00u && cp <= 0xDFFFu) luaL_error(ds.L, "invalid unicode escape code");
            if (cp >= 0xD800u && cp <= 0xDBFFu) {
                if (ds.pos + 6 > ds.len || ds.src[ds.pos] != '\\' || ds.src[ds.pos + 1] != 'u' ||
                    !ParseHex4(ds.src + ds.pos + 2, low) || low < 0xDC00u || low > 0xDFFFu) {
                    luaL_error(ds.L, "invalid unicode escape code");
                }
                ds.pos += 6;
                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
            }
            ok = AppendUtf8(out, cp);
        } else if (const char* m = esc ? std::strchr(kEscTag, esc) : nullptr) {
            ok = out.pushChar(kEscRaw[m - kEscTag]);
        } else {
            luaL_error(ds.L, "invalid escape code");
        }
        if (!ok) luaL_error(ds.L, "out of memory");
    }
    luaL_error(ds.L, "unexpected end of string");
}

static void DecodeValue(DecodeState& ds, int depth);

static void DecodeContainer(DecodeState& ds, int depth, bool isObj) {
    if (depth > ds.cfg->decodeMaxDepth || !lua_checkstack(ds.L, 6)) {
        luaL_error(ds.L, "Found too many nested data structures (%d) at character %d", depth, ds.charPos());
    }
    const char closeCh = isObj ? '}' : ']';
    ++ds.pos;
    lua_newtable(ds.L);
    ds.skipWs();
    if (ds.eat(closeCh)) return;
    for (int idx = 1;; ++idx) {
        ds.skipWs();
        if (isObj) {
            if (ds.pos >= ds.len || ds.src[ds.pos] != '"') ds.errAt("Expected object key string but found invalid token at character %d");
            DecodeString(ds);
            ds.skipWs();
            if (!ds.eat(':')) ds.errAt("Expected colon but found invalid token at character %d");
            ds.skipWs();
        }
        DecodeValue(ds, depth);
        if (isObj) lua_rawset(ds.L, -3);
        else lua_rawseti(ds.L, -2, idx);
        ds.skipWs();
        if (ds.eat(',')) continue;
        if (ds.eat(closeCh)) return;
        ds.errAt(isObj ? "Expected comma or object end but found invalid token at character %d"
                       : "Expected comma or array end but found invalid token at character %d");
    }
}

static void DecodeNumber(DecodeState& ds) {
    const char* start = ds.src + ds.pos, *limit = ds.src + ds.len;
    char* endPtr = nullptr;
    size_t pfx = ds.pos;
    if (pfx < ds.len && (ds.src[pfx] == '-' || ds.src[pfx] == '+')) ++pfx;
    if (pfx + 1 < ds.len && ds.src[pfx] == '0' && (ds.src[pfx + 1] == 'x' || ds.src[pfx + 1] == 'X')) ds.errAt("invalid number at character %d");
    size_t scan = pfx;
    while (scan < ds.len && ds.src[scan] >= '0' && ds.src[scan] <= '9') ++scan;
    const bool isFloat = (scan < ds.len && (ds.src[scan] == '.' || ds.src[scan] == 'e' || ds.src[scan] == 'E'));
    if (!isFloat && scan > pfx) {
        errno = 0;
        const long long iv = std::strtoll(start, &endPtr, 10);
        if (endPtr > start && endPtr <= limit && errno != ERANGE) {
            ds.pos = static_cast<size_t>(endPtr - ds.src);
            lua_pushinteger(ds.L, static_cast<lua_Integer>(iv));
            return;
        }
    }
    const double dv = std::strtod(start, &endPtr);
    if (endPtr == start || endPtr > limit || ((std::isnan(dv) || std::isinf(dv)) && !ds.cfg->decodeInvalidNumbers)) {
        ds.errAt("invalid number at character %d");
    }
    ds.pos = static_cast<size_t>(endPtr - ds.src);
    lua_pushnumber(ds.L, dv);
}

static void DecodeValue(DecodeState& ds, int depth) {
    ds.skipWs();
    if (ds.pos >= ds.len) ds.errAt("Expected value but found the end at character %d");
    const char c = ds.src[ds.pos];
    if (c == '"') { DecodeString(ds); return; }
    if (c == '{' || c == '[') { DecodeContainer(ds, depth + 1, c == '{'); return; }
    static constexpr struct { const char* s; size_t n; int kind; } kLits[3] = {
        { "true", 4, 1 }, { "false", 5, 0 }, { "null", 4, -1 }
    };
    for (const auto& lit : kLits) {
        if (c == lit.s[0] && ds.pos + lit.n <= ds.len && std::memcmp(ds.src + ds.pos, lit.s, lit.n) == 0) {
            ds.pos += lit.n;
            if (lit.kind < 0) lua_pushlightuserdata(ds.L, nullptr);
            else lua_pushboolean(ds.L, lit.kind);
            return;
        }
    }
    if (c == '-' || c == '+' || (c >= '0' && c <= '9') || c == '.' ||
        (ds.cfg->decodeInvalidNumbers && (c == 'N' || c == 'n' || c == 'I' || c == 'i'))) {
        DecodeNumber(ds);
        return;
    }
    ds.errAt("Expected value but found invalid token at character %d");
}

static int l_decode(lua_State* L) {
    JsonConfig* cfg = GetConfigChecked(L, -1, true);
    DecodeState ds{ L, cfg, nullptr, nullptr, 0, 0 };
    ds.src = luaL_checklstring(L, 1, &ds.len);
    if (ds.len >= 2 && ((ds.src[0] == 0) != (ds.src[1] == 0))) luaL_error(L, "JSON parser does not support UTF-16 or UTF-32");
    ds.scratch = NewJsonBuf(L);
    DecodeValue(ds, 0);
    ds.skipWs();
    const bool trailing = (ds.pos != ds.len);
    ds.scratch->release();
    if (trailing) ds.errAt("Expected the end but found invalid token at character %d");
    lua_remove(L, -2);
    return 1;
}

static int l_cjson_new(lua_State* L);

static const luaL_Reg kCjsonFuncs[] = {
    { "encode", l_encode }, { "decode", l_decode },
    { "encode_sparse_array", l_encode_sparse_array },
    { "encode_max_depth", l_cfg_int<&JsonConfig::encodeMaxDepth, 1, kMaxAllowedJsonDepth> },
    { "decode_max_depth", l_cfg_int<&JsonConfig::decodeMaxDepth, 1, kMaxAllowedJsonDepth> },
    { "encode_number_precision", l_cfg_int<&JsonConfig::encodeNumberPrecision, 1, 14> },
    { "encode_keep_buffer", l_cfg_bool<&JsonConfig::encodeKeepBuffer> },
    { "encode_invalid_numbers", l_cfg_bool<&JsonConfig::encodeInvalidNumbers, true> },
    { "decode_invalid_numbers", l_cfg_bool<&JsonConfig::decodeInvalidNumbers> },
    { "encode_empty_table_as_object", l_cfg_bool<&JsonConfig::encodeEmptyTableAsObject> },
    { "new", l_cjson_new }, { nullptr, nullptr }
};

static int l_cjson_new(lua_State* L) {
    lua_newtable(L);
    *static_cast<JsonConfig*>(lua_newuserdata(L, sizeof(JsonConfig))) = {};
    luaL_setfuncs(L, kCjsonFuncs, 1);
    lua_pushlightuserdata(L, nullptr);
    lua_setfield(L, -2, "null");
    static constexpr const char* kMeta[2][2] = { { "_NAME", "cjson" }, { "_VERSION", "2.1devel" } };
    for (const auto& kv : kMeta) {
        lua_pushstring(L, kv[1]);
        lua_setfield(L, -2, kv[0]);
    }
    return 1;
}

static int l_cjson_safe_protect(lua_State* L) {
    const int nargs = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    if (lua_pcall(L, nargs, 1, 0) != LUA_OK) { lua_pushnil(L); lua_insert(L, -2); return 2; }
    return 1;
}

static int l_cjson_safe_new(lua_State* L) {
    l_cjson_new(L);
    lua_pushcfunction(L, l_cjson_safe_new);
    lua_setfield(L, -2, "new");
    static constexpr const char* kWrapped[2] = { "decode", "encode" };
    for (const char* name : kWrapped) {
        lua_getfield(L, -1, name);
        lua_pushcclosure(L, l_cjson_safe_protect, 1);
        lua_setfield(L, -2, name);
    }
    return 1;
}

} // namespace

extern "C" __declspec(dllexport) int luaopen_cjson(lua_State* L) { return l_cjson_new(L); }
extern "C" __declspec(dllexport) int luaopen_cjson_safe(lua_State* L) { return l_cjson_safe_new(L); }

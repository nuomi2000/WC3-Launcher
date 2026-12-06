#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

extern "C" {
#include "../../tests/native/third_party/lua53/lua.h"
#include "../../tests/native/third_party/lua53/lauxlib.h"
}

namespace {

enum PbFieldType : int {
    PB_TYPE_DOUBLE = 1, PB_TYPE_FLOAT = 2, PB_TYPE_INT64 = 3, PB_TYPE_UINT64 = 4,
    PB_TYPE_INT32 = 5, PB_TYPE_FIXED64 = 6, PB_TYPE_FIXED32 = 7, PB_TYPE_BOOL = 8,
    PB_TYPE_STRING = 9, PB_TYPE_GROUP = 10, PB_TYPE_MESSAGE = 11, PB_TYPE_BYTES = 12,
    PB_TYPE_UINT32 = 13, PB_TYPE_ENUM = 14, PB_TYPE_SFIXED32 = 15, PB_TYPE_SFIXED64 = 16,
    PB_TYPE_SINT32 = 17, PB_TYPE_SINT64 = 18
};

enum PbFieldLabel : int { PB_LABEL_OPTIONAL = 1, PB_LABEL_REQUIRED = 2, PB_LABEL_REPEATED = 3 };

enum PbOptSlot : uint8_t {
    OPT_ENUM_AS_VAL = 0, OPT_INT64_MODE, OPT_DEF_MODE, OPT_ENC_DEF,
    OPT_DEC_ARR, OPT_DEC_MSG, OPT_HOOKS, OPT_ENC_HOOKS, OPT_COUNT
};

struct PbField {
    std::string name, typeName, defaultValue;
    int number = 0, label = PB_LABEL_OPTIONAL, type = 0, oneofIndex = -1;
    bool hasOneof = false, packed = false, hasPackedOption = false;
};

struct PbType {
    std::string fullName, baseName;
    bool isEnum = false, isMapEntry = false, isProto3 = false;
    std::vector<PbField> fields;
    std::unordered_map<std::string, size_t> fieldByName;
    std::unordered_map<int, size_t> fieldByNumber;
    std::vector<std::string> oneofNames;
    std::unordered_map<std::string, int> enumByName;
    std::unordered_map<int, std::string> enumByNumber;
    int decodeHookRef = LUA_NOREF, encodeHookRef = LUA_NOREF, defaultsTableRef = LUA_NOREF;
};

struct PbState {
    std::unordered_map<std::string, PbType> types;
    int opts[OPT_COUNT] = { 0, 0, 0, 0, 0, 0, 1, 1 };
    uint32_t activeOps = 0;
};

struct PbTypeTraits {
    const char* name;
    char fmtChar;
    uint8_t wireType;
    bool packable, isInt64, isUnsigned;
};

static constexpr PbTypeTraits kTraits[19] = {
    { "unknown", 0, 0, false, false, false },
    { "double", 'F', 1, true, false, false },   { "float", 'f', 5, true, false, false },
    { "int64", 'V', 0, true, true, false },     { "uint64", 'v', 0, true, true, true },
    { "int32", 'i', 0, true, false, false },    { "fixed64", 'q', 1, true, true, true },
    { "fixed32", 'd', 5, true, false, true },   { "bool", 'b', 0, true, false, false },
    { "string", 's', 2, false, false, false },  { "group", 'g', 3, false, false, false },
    { "message", 's', 2, false, false, false }, { "bytes", 's', 2, false, false, false },
    { "uint32", 'u', 0, true, false, true },    { "enum", 'v', 0, true, false, false },
    { "sfixed32", 'I', 5, true, false, false }, { "sfixed64", 'Q', 1, true, true, false },
    { "sint32", 'x', 0, true, false, false },   { "sint64", 'X', 0, true, true, false },
};

static const char* const kPbStateKey = "CloudScript.PbState";
static const char* const kPbStateMt  = "CloudScript.PbStateMeta";
static const char* const kPbBufMt    = "CloudScript.PbScratchMeta";
static const char kPbDefaultsMtSetTag = 0;
static constexpr size_t kMaxScratchBytes = 64u * 1024u * 1024u;
static constexpr lua_Unsigned kMaxRepeated = 1048576u;

static const PbTypeTraits& Traits(int t) noexcept { return (t >= 1 && t <= 18) ? kTraits[t] : kTraits[0]; }
static uint64_t MakeTag(uint32_t fn, int wt) noexcept { return (static_cast<uint64_t>(fn) << 3) | (wt & 7); }
static void PushStr(lua_State* L, const std::string& s) { lua_pushlstring(L, s.data(), s.size()); }

template <typename S, typename U>
static U ZigZag(S n) noexcept { return (static_cast<U>(n) << 1) ^ static_cast<U>(n >> (sizeof(S) * 8 - 1)); }
template <typename S, typename U>
static S UnZigZag(U n) noexcept { return static_cast<S>((n >> 1) ^ (~(n & U(1)) + U(1))); }

static int FormatCharToPbType(char ch) noexcept {
    if (ch == 0 || ch == 's' || ch == 'g') return 0;
    for (int t = 1; t <= 18; ++t) if (t != PB_TYPE_ENUM && kTraits[t].fmtChar == ch) return t;
    return 0;
}

static void SetLockedGcMeta(lua_State* L, const char* mt, lua_CFunction gc) {
    if (luaL_newmetatable(L, mt)) {
        lua_pushcfunction(L, gc);
        lua_setfield(L, -2, "__gc");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
    }
    lua_setmetatable(L, -2);
}

struct ScratchBuf {
    char* data = nullptr;
    size_t size = 0, cap = 0;

    bool ensure(size_t extra) {
        if (size > kMaxScratchBytes || extra > kMaxScratchBytes - size) return false;
        const size_t needed = size + extra;
        if (needed <= cap) return true;
        size_t next = cap ? cap : 256u;
        while (next < needed) next = (next > kMaxScratchBytes / 2u) ? needed : (next * 2u);
        char* p = static_cast<char*>(std::realloc(data, next));
        if (!p) return false;
        data = p; cap = next;
        return true;
    }

    void reset() noexcept { std::free(data); data = nullptr; size = cap = 0; }

    static size_t encodeVarint(uint64_t v, char tmp[10]) noexcept {
        size_t n = 0;
        while (v >= 0x80u) { tmp[n++] = static_cast<char>((v & 0x7Fu) | 0x80u); v >>= 7; }
        tmp[n++] = static_cast<char>(v & 0x7Fu);
        return n;
    }

    void append(lua_State* L, const void* s, size_t len) {
        if (len == 0) return;
        if (!ensure(len)) luaL_error(L, "protobuf buffer limit exceeded or out of memory");
        std::memcpy(data + size, s, len);
        size += len;
    }

    void varint(lua_State* L, uint64_t v) { char tmp[10]; append(L, tmp, encodeVarint(v, tmp)); }
    template <typename T> void fixed(lua_State* L, T v) { append(L, &v, sizeof(T)); }

    void prependLen(lua_State* L, size_t off) {
        const size_t payload = size - off;
        char tmp[10];
        const size_t n = encodeVarint(payload, tmp);
        if (!ensure(n)) luaL_error(L, "protobuf buffer limit exceeded or out of memory");
        if (payload > 0) std::memmove(data + off + n, data + off, payload);
        std::memcpy(data + off, tmp, n);
        size += n;
    }

    template <typename BodyFn> void delimited(lua_State* L, uint64_t tag, BodyFn&& body) {
        if (tag != 0) varint(L, tag);
        const size_t off = size;
        body();
        prependLen(L, off);
    }

    void pushAndReset(lua_State* L) { lua_pushlstring(L, data ? data : "", size); reset(); }
};

static int ScratchBufGc(lua_State* L) {
    if (auto* b = static_cast<ScratchBuf*>(luaL_testudata(L, 1, kPbBufMt))) b->reset();
    return 0;
}

static ScratchBuf* NewScratchBuf(lua_State* L) {
    auto* b = static_cast<ScratchBuf*>(lua_newuserdata(L, sizeof(ScratchBuf)));
    *b = {};
    SetLockedGcMeta(L, kPbBufMt, ScratchBufGc);
    return b;
}

static void ReleaseRef(lua_State* L, int& ref) {
    if (ref != LUA_NOREF) { luaL_unref(L, LUA_REGISTRYINDEX, ref); ref = LUA_NOREF; }
}

static void ReleasePbTypeRefs(lua_State* L, PbType& t) {
    ReleaseRef(L, t.decodeHookRef);
    ReleaseRef(L, t.encodeHookRef);
    ReleaseRef(L, t.defaultsTableRef);
}

static int PbStateGc(lua_State* L) {
    if (auto** pp = static_cast<PbState**>(luaL_testudata(L, 1, kPbStateMt)); pp && *pp) {
        for (auto& kv : (*pp)->types) ReleasePbTypeRefs(L, kv.second);
        delete *pp;
        *pp = nullptr;
    }
    return 0;
}

static PbState* GetPbState(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kPbStateKey);
    auto** existing = static_cast<PbState**>(luaL_testudata(L, -1, kPbStateMt));
    PbState* st = existing ? *existing : nullptr;
    lua_pop(L, 1);
    if (st) return st;

    auto** pp = static_cast<PbState**>(lua_newuserdata(L, sizeof(PbState*)));
    *pp = nullptr;
    SetLockedGcMeta(L, kPbStateMt, PbStateGc);
    try { *pp = new PbState(); } catch (...) { luaL_error(L, "out of memory"); return nullptr; }
    lua_setfield(L, LUA_REGISTRYINDEX, kPbStateKey);
    return *pp;
}

static PbType* FindType(PbState* st, std::string_view name) noexcept {
    if (!st || name.empty()) return nullptr;
    try {
        std::string key;
        if (name[0] != '.') key.push_back('.');
        key.append(name.data(), name.size());
        if (auto it = st->types.find(key); it != st->types.end()) return &it->second;
        if (name[0] != '.') {
            key.erase(0, 1);
            if (auto it2 = st->types.find(key); it2 != st->types.end()) return &it2->second;
        }
    } catch (...) {}
    return nullptr;
}

static PbType* FindTypeCStr(PbState* st, const char* name) noexcept { return (name && name[0]) ? FindType(st, name) : nullptr; }
static PbType* FindTypeL(lua_State* L, const char* name) noexcept { return FindTypeCStr(GetPbState(L), name); }

static const PbField* SafeField(lua_State* L, const char* typeName, size_t idx) noexcept {
    const PbType* t = FindTypeL(L, typeName);
    return (t && idx < t->fields.size()) ? &t->fields[idx] : nullptr;
}

static void PushFieldStrSafe(lua_State* L, const char* typeName, size_t idx, std::string PbField::*member) {
    if (const PbField* f = SafeField(L, typeName, idx)) PushStr(L, f->*member);
    else lua_pushliteral(L, "");
}

static bool FindEnumByName(const PbType* et, const char* s, int& outVal) noexcept {
    if (!et || !s) return false;
    try {
        if (auto it = et->enumByName.find(s); it != et->enumByName.end()) { outVal = it->second; return true; }
    } catch (...) {}
    return false;
}

static bool IsMapField(lua_State* L, int fieldType, const char* typeName, size_t& kIdx, size_t& vIdx) noexcept {
    const PbType* sub = (fieldType == PB_TYPE_MESSAGE) ? FindTypeL(L, typeName) : nullptr;
    if (!sub || !sub->isMapEntry) return false;
    kIdx = vIdx = ~size_t(0);
    for (size_t i = 0; i < sub->fields.size(); ++i) {
        if (sub->fields[i].number == 1) kIdx = i;
        else if (sub->fields[i].number == 2) vIdx = i;
    }
    return kIdx != ~size_t(0) && vIdx != ~size_t(0);
}

static void RebuildFieldIndexes(PbType& t) {
    t.fieldByName.clear();
    t.fieldByNumber.clear();
    for (size_t i = 0; i < t.fields.size(); ++i) {
        t.fieldByName[t.fields[i].name] = i;
        t.fieldByNumber[t.fields[i].number] = i;
    }
}

static void ApplyProto3Packed(PbField& f, bool isProto3) noexcept {
    if (isProto3 && f.label == PB_LABEL_REPEATED && !f.hasPackedOption && Traits(f.type).packable) f.packed = true;
}

struct ByteSlice { const uint8_t* ptr; size_t len; };

struct WireReader {
    const uint8_t* data;
    size_t size, pos;

    bool eof() const { return pos >= size; }

    bool readVarint(uint64_t& out) {
        out = 0;
        for (int shift = 0; pos < size && shift < 64; shift += 7) {
            const uint8_t b = data[pos++];
            out |= static_cast<uint64_t>(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) return true;
        }
        return false;
    }

    template <typename T>
    bool readFixed(T& out) {
        if (pos + sizeof(T) > size) return false;
        std::memcpy(&out, data + pos, sizeof(T));
        pos += sizeof(T);
        return true;
    }

    bool readSlice(ByteSlice& out) {
        uint64_t vlen = 0;
        if (!readVarint(vlen) || vlen > size - pos) return false;
        out = { data + pos, static_cast<size_t>(vlen) };
        pos += out.len;
        return true;
    }

    bool readSub(WireReader& sub) { ByteSlice s{}; if (!readSlice(s)) return false; sub = { s.ptr, s.len, 0 }; return true; }

    bool readTag(uint32_t& fn, int& wt) {
        uint64_t tag = 0;
        if (!readVarint(tag) || (tag >> 32) != 0) return false;
        fn = static_cast<uint32_t>(tag >> 3);
        wt = static_cast<int>(tag & 7);
        return fn != 0;
    }

    bool skipField(uint32_t fn, int wt, int depth = 0) {
        if (depth > 64) return false;
        uint64_t v64 = 0; uint32_t v32 = 0; ByteSlice s{};
        if (wt == 0) return readVarint(v64);
        if (wt == 1) return readFixed(v64);
        if (wt == 2) return readSlice(s);
        if (wt == 5) return readFixed(v32);
        if (wt != 3) return false;
        while (!eof()) {
            uint32_t cfn = 0; int cwt = 0;
            if (!readTag(cfn, cwt)) return false;
            if (cwt == 4) return cfn == fn;
            if (!skipField(cfn, cwt, depth + 1)) return false;
        }
        return false;
    }

    template <typename Fn> bool forEach(Fn&& onField) {
        while (!eof()) {
            uint32_t fn = 0; int wt = 0;
            if (!readTag(fn, wt)) return false;
            const int h = onField(fn, wt);
            if (h < 0 || (h == 0 && !skipField(fn, wt))) return false;
        }
        return true;
    }

    template <typename Fn> int readSubWith(int wt, Fn&& fn) { WireReader sub{}; return (wt == 2 && readSub(sub) && fn(sub)) ? 1 : -1; }
    int getStr(int wt, std::string& out) { ByteSlice s{}; if (wt != 2 || !readSlice(s)) return -1; out.assign(reinterpret_cast<const char*>(s.ptr), s.len); return 1; }
    int getInt(int wt, int& out, bool checkNum = false) {
        uint64_t v = 0;
        if (wt != 0 || !readVarint(v) || (checkNum && (v == 0 || v > 0x1FFFFFFFULL))) return -1;
        out = static_cast<int>(static_cast<int32_t>(v));
        return 1;
    }
    int getSlice(int wt, std::vector<ByteSlice>& out) { ByteSlice s{}; if (wt != 2 || !readSlice(s)) return -1; out.push_back(s); return 1; }
    int getSubOptBool(int wt, uint32_t optFn, bool& outVal, bool* outHas = nullptr) {
        return readSubWith(wt, [&](WireReader& sub) {
            return sub.forEach([&](uint32_t ofn, int owt) -> int {
                uint64_t v = 0;
                if (ofn != optFn || owt != 0) return 0;
                if (!sub.readVarint(v)) return -1;
                outVal = (v != 0);
                if (outHas) *outHas = true;
                return 1;
            });
        });
    }
};

static bool ParseFieldDescriptorProto(WireReader& r, PbField& f) {
    ByteSlice dummy{};
    const bool ok = r.forEach([&](uint32_t fn, int wt) -> int {
        switch (fn) {
            case 1: return r.getStr(wt, f.name);
            case 2: return (wt == 2 && r.readSlice(dummy)) ? 1 : -1;
            case 3: return r.getInt(wt, f.number, true);
            case 4: return r.getInt(wt, f.label);
            case 5: return r.getInt(wt, f.type);
            case 6: return r.getStr(wt, f.typeName);
            case 7: return r.getStr(wt, f.defaultValue);
            case 8: return r.getSubOptBool(wt, 2u, f.packed, &f.hasPackedOption);
            case 9: f.hasOneof = true; return r.getInt(wt, f.oneofIndex);
            default: return 0;
        }
    });
    return ok && f.number > 0 && !f.name.empty();
}

static void StorePbType(lua_State* L, PbState* st, PbType&& type) {
    if (auto prev = st->types.find(type.fullName); prev != st->types.end()) ReleasePbTypeRefs(L, prev->second);
    st->types[type.fullName] = std::move(type);
}

static bool ParseDescriptorProto(lua_State* L, WireReader& r, PbState* st, const std::string& prefix, bool isProto3, int depth);

static bool ParseChildTypes(
    lua_State* L, PbState* st, const std::vector<ByteSlice>& enums,
    const std::vector<ByteSlice>& msgs, const std::string& prefix, bool isProto3, int depth) {
    for (const auto& s : enums) {
        WireReader r{ s.ptr, s.len, 0 };
        PbType et; et.isEnum = true; et.isProto3 = isProto3;
        if (!r.forEach([&](uint32_t fn, int wt) -> int {
            if (fn == 1) return r.getStr(wt, et.baseName);
            if (fn != 2) return 0;
            return r.readSubWith(wt, [&](WireReader& sub) {
                std::string vn; int vnum = 0;
                if (!sub.forEach([&](uint32_t vfn, int vwt) -> int {
                    return vfn == 1 ? sub.getStr(vwt, vn) : (vfn == 2 ? sub.getInt(vwt, vnum) : 0);
                })) return false;
                et.enumByName[vn] = vnum;
                et.enumByNumber.try_emplace(vnum, vn);
                return true;
            });
        })) return false;
        et.fullName = prefix + "." + et.baseName;
        StorePbType(L, st, std::move(et));
    }
    for (const auto& s : msgs) {
        WireReader sub{ s.ptr, s.len, 0 };
        if (!ParseDescriptorProto(L, sub, st, prefix, isProto3, depth)) return false;
    }
    return true;
}

static bool ParseDescriptorProto(lua_State* L, WireReader& r, PbState* st, const std::string& prefix, bool isProto3, int depth) {
    if (depth > 100) return false;
    PbType msgType; msgType.isProto3 = isProto3;
    std::vector<ByteSlice> nestedMsgs, nestedEnums;
    if (!r.forEach([&](uint32_t fn, int wt) -> int {
        switch (fn) {
            case 1: return r.getStr(wt, msgType.baseName);
            case 2: case 6: return r.readSubWith(wt, [&](WireReader& sub) {
                PbField f;
                if (!ParseFieldDescriptorProto(sub, f)) return false;
                if (fn == 2) msgType.fields.push_back(std::move(f));
                return true;
            });
            case 3: return r.getSlice(wt, nestedMsgs);
            case 4: return r.getSlice(wt, nestedEnums);
            case 7: return r.getSubOptBool(wt, 7u, msgType.isMapEntry);
            case 8: return r.readSubWith(wt, [&](WireReader& sub) {
                std::string oneof;
                if (!sub.forEach([&](uint32_t ofn, int owt) -> int { return ofn == 1 ? sub.getStr(owt, oneof) : 0; })) return false;
                msgType.oneofNames.push_back(std::move(oneof));
                return true;
            });
            default: return 0;
        }
    })) return false;

    msgType.fullName = prefix + "." + msgType.baseName;
    if (!ParseChildTypes(L, st, nestedEnums, nestedMsgs, msgType.fullName, isProto3, depth + 1)) return false;
    for (auto& f : msgType.fields) {
        if (!f.typeName.empty() && f.typeName[0] != '.') f.typeName.insert(0, 1, '.');
        ApplyProto3Packed(f, isProto3);
    }
    RebuildFieldIndexes(msgType);
    StorePbType(L, st, std::move(msgType));
    return true;
}

static bool ParseFileDescriptorProto(lua_State* L, WireReader& r, PbState* st) {
    std::string pkg, syntax;
    std::vector<ByteSlice> msgs, enums;
    if (!r.forEach([&](uint32_t fn, int wt) -> int {
        if (fn == 2) return r.getStr(wt, pkg);
        if (fn == 4) return r.getSlice(wt, msgs);
        if (fn == 5) return r.getSlice(wt, enums);
        return (fn == 12) ? r.getStr(wt, syntax) : 0;
    })) return false;

    const std::string prefix = pkg.empty() ? "" : ("." + pkg);
    if (!ParseChildTypes(L, st, enums, msgs, prefix, syntax == "proto3", 0)) return false;
    for (auto& kv : st->types) {
        PbType& t = kv.second;
        for (auto& f : t.fields) {
            if (f.typeName.empty()) continue;
            const PbType* target = FindType(st, f.typeName);
            for (std::string scope = t.fullName; !target && !scope.empty();) {
                if ((target = FindType(st, scope + f.typeName)) != nullptr) { f.typeName = target->fullName; break; }
                const size_t dot = scope.rfind('.');
                if (dot == std::string::npos) break;
                scope.resize(dot);
            }
            if (target && target->isEnum && (f.type == 0 || f.type == PB_TYPE_MESSAGE)) f.type = PB_TYPE_ENUM;
            else if (target && !target->isEnum && f.type == 0) f.type = PB_TYPE_MESSAGE;
            ApplyProto3Packed(f, t.isProto3);
        }
    }
    return true;
}

static bool PushDefaultsMtSet(lua_State* L, bool create) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kPbDefaultsMtSetTag);
    if (lua_istable(L, -1)) return true;
    lua_pop(L, 1);
    if (!create) return false;
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "k");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kPbDefaultsMtSetTag);
    return true;
}

static void RegisterDefaultsMetatable(lua_State* L, int tblIdx) {
    const int absTbl = lua_absindex(L, tblIdx);
    PushDefaultsMtSet(L, true);
    lua_pushvalue(L, absTbl);
    lua_pushboolean(L, 1);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

static bool HasRegisteredDefaultsMetatable(lua_State* L, int absIdx) {
    if (!lua_getmetatable(L, absIdx)) return false;
    if (!PushDefaultsMtSet(L, false)) { lua_pop(L, 1); return false; }
    lua_pushvalue(L, -2);
    const bool registered = (lua_rawget(L, -2) != LUA_TNIL);
    lua_pop(L, 3);
    return registered;
}

static void InvalidateAllDefaultsTables(lua_State* L, PbState* st) noexcept {
    if (L && st) for (auto& kv : st->types) ReleaseRef(L, kv.second.defaultsTableRef);
}

static bool ParsePbInt64String(const char* s, size_t slen, uint64_t& out, bool allowUnsignedDecimal = true) {
    if (!s) return false;
    const char* const endAll = s + slen, *p = s;
    while (p < endAll && std::isspace(static_cast<unsigned char>(*p))) ++p;
    if (p < endAll && *p == '#') ++p;
    bool neg = false;
    if (p < endAll && (*p == '-' || *p == '+')) { neg = (*p == '-'); ++p; }
    int base = 10;
    if (endAll - p >= 2 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
    if (p >= endAll) return false;
    const unsigned char ch0 = static_cast<unsigned char>(*p);
    if (base == 16 ? !std::isxdigit(ch0) : !std::isdigit(ch0)) return false;
    char* endPtr = nullptr;
    errno = 0;
    const uint64_t mag = std::strtoull(p, &endPtr, base);
    if (errno == ERANGE || !endPtr || endPtr == p || endPtr > endAll) return false;
    while (endPtr < endAll && std::isspace(static_cast<unsigned char>(*endPtr))) ++endPtr;
    if (endPtr != endAll) return false;
    if (neg && mag > static_cast<uint64_t>(INT64_MAX) + 1ULL) return false;
    if (!neg && !allowUnsignedDecimal && base == 10 && mag > static_cast<uint64_t>(INT64_MAX)) return false;
    out = neg ? (0ULL - mag) : mag;
    return true;
}

static int64_t ToInt64Value(lua_State* L, int idx, const char* fieldName, bool allowUnsignedDecimal = true) {
    const int t = lua_type(L, idx);
    if (t == LUA_TNUMBER) {
        if (lua_isinteger(L, idx)) return static_cast<int64_t>(lua_tointeger(L, idx));
        const double d = lua_tonumber(L, idx);
        if (!std::isfinite(d)) return 0;
        if (d < -9223372036854775808.0) return INT64_MIN;
        if (d >= 18446744073709551616.0) return static_cast<int64_t>(UINT64_MAX);
        return (d >= 9223372036854775808.0) ? static_cast<int64_t>(static_cast<uint64_t>(d)) : static_cast<int64_t>(d);
    }
    if (t == LUA_TSTRING) {
        size_t slen = 0;
        const char* s = lua_tolstring(L, idx, &slen);
        uint64_t parsed = 0;
        if (!ParsePbInt64String(s, slen, parsed, allowUnsignedDecimal)) {
            luaL_error(L, "number/string expected at field '%s', got invalid integer string", fieldName);
        }
        return static_cast<int64_t>(parsed);
    }
    if (t == LUA_TBOOLEAN) return lua_toboolean(L, idx) ? 1 : 0;
    luaL_error(L, "number/string expected at field '%s', got %s", fieldName, luaL_typename(L, idx));
    return 0;
}

struct PbFieldSnap { int number, label, type; bool packed; const char* name; const char* typeName; };

static void PushDefaultFieldValue(lua_State* L, PbState* st, const PbField& f);
static void EncodeMessage(lua_State* L, int typeKeyIdx, int tblIdx, int depth, ScratchBuf* out);
static bool DecodeMessage(lua_State* L, int typeKeyIdx, WireReader& r, int depth, bool allowDefaultSubmsg = true);

static bool DecodeSubMessage(lua_State* L, const std::string& fullName, WireReader& sub, int depth, bool allowDef) {
    PushStr(L, fullName);
    const int keyIdx = lua_gettop(L);
    if (!DecodeMessage(L, keyIdx, sub, depth, allowDef)) return false;
    lua_remove(L, keyIdx);
    return true;
}

static PbFieldSnap PushFieldSnapByIndex(lua_State* L, const char* ownerType, size_t idx) {
    const PbField* f0 = SafeField(L, ownerType, idx);
    if (!f0) {
        lua_pushliteral(L, "");
        lua_pushliteral(L, "");
        return { 0, PB_LABEL_OPTIONAL, 0, false, lua_tostring(L, -2), lua_tostring(L, -1) };
    }
    const int number = f0->number, label = f0->label, type = f0->type;
    const bool packed = f0->packed;
    PushStr(L, f0->name);
    PushFieldStrSafe(L, ownerType, idx, &PbField::typeName);
    return { number, label, type, packed, lua_tostring(L, -2), lua_tostring(L, -1) };
}

static bool EncodePrimitiveScalar(lua_State* L, int pbType, const char* label, int absVal, ScratchBuf* out, bool numericBool) {
    if (pbType == PB_TYPE_DOUBLE) { out->fixed(L, static_cast<double>(luaL_checknumber(L, absVal))); return true; }
    if (pbType == PB_TYPE_FLOAT)  { out->fixed(L, static_cast<float>(luaL_checknumber(L, absVal))); return true; }
    if (pbType == PB_TYPE_BOOL) {
        const bool b = (numericBool && lua_type(L, absVal) == LUA_TNUMBER)
            ? (lua_tonumber(L, absVal) != 0.0) : (lua_toboolean(L, absVal) != 0);
        out->varint(L, b ? 1ULL : 0ULL);
        return true;
    }
    const PbTypeTraits& tr = Traits(pbType);
    if (!tr.packable || pbType == PB_TYPE_ENUM) return false;
    const int64_t iv = ToInt64Value(L, absVal, label, tr.isUnsigned);
    if (tr.wireType == 1) { out->fixed(L, static_cast<uint64_t>(iv)); return true; }
    if (tr.wireType == 5) { out->fixed(L, static_cast<uint32_t>(iv)); return true; }
    uint64_t wire = static_cast<uint64_t>(iv);
    if (pbType == PB_TYPE_INT32)       wire = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(iv)));
    else if (pbType == PB_TYPE_UINT32) wire = static_cast<uint32_t>(iv);
    else if (pbType == PB_TYPE_SINT32) wire = ZigZag<int32_t, uint32_t>(static_cast<int32_t>(iv));
    else if (pbType == PB_TYPE_SINT64) wire = ZigZag<int64_t, uint64_t>(iv);
    out->varint(L, wire);
    return true;
}

static void EncodeScalarValue(lua_State* L, const PbFieldSnap& f, int valIdx, int depth, ScratchBuf* out) {
    const int absVal = lua_absindex(L, valIdx);
    if (EncodePrimitiveScalar(L, f.type, f.name, absVal, out, false)) return;
    if (f.type == PB_TYPE_ENUM) {
        int ev = 0;
        if (lua_type(L, absVal) == LUA_TSTRING) {
            const char* s = lua_tostring(L, absVal);
            const PbType* et = FindTypeL(L, f.typeName);
            if (et && !FindEnumByName(et, s, ev)) {
                char* ep = nullptr;
                errno = 0;
                const long lv = std::strtol(s, &ep, 10);
                if (ep && ep != s && *ep == '\0' && errno != ERANGE) ev = static_cast<int>(lv);
                else luaL_error(L, "can not encode unknown enum '%s' at field '%s'", s, f.name);
            }
        } else ev = static_cast<int>(ToInt64Value(L, absVal, f.name, false));
        out->varint(L, static_cast<uint64_t>(static_cast<int64_t>(ev)));
    } else if (f.type == PB_TYPE_STRING || f.type == PB_TYPE_BYTES) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, absVal, &len);
        out->varint(L, len);
        out->append(L, s, len);
        lua_pop(L, 1);
    } else if (f.type == PB_TYPE_MESSAGE) {
        const PbType* sub = FindTypeL(L, f.typeName);
        if (!sub) luaL_error(L, "type '%s' does not exists", f.typeName ? f.typeName : "");
        PushStr(L, sub->fullName);
        const int subKeyIdx = lua_gettop(L);
        out->delimited(L, 0, [&]() { EncodeMessage(L, subKeyIdx, absVal, depth + 1, out); });
        lua_pop(L, 1);
    }
}

static void EncodeField(lua_State* L, const PbFieldSnap& f, int valIdx, int depth, ScratchBuf* out) {
    const int absVal = lua_absindex(L, valIdx);
    if (lua_isnoneornil(L, absVal)) return;
    const uint64_t scalarTag = MakeTag(static_cast<uint32_t>(f.number), Traits(f.type).wireType);
    if (f.label != PB_LABEL_REPEATED) { out->varint(L, scalarTag); EncodeScalarValue(L, f, absVal, depth, out); return; }
    if (lua_type(L, absVal) != LUA_TTABLE) luaL_error(L, "table expected at field '%s', got %s", f.name, luaL_typename(L, absVal));

    size_t kIdx = 0, vIdx = 0;
    if (IsMapField(L, f.type, f.typeName, kIdx, vIdx)) {
        if (!lua_checkstack(L, 8)) luaL_error(L, "not enough stack space for fields");
        const int snapBase = lua_gettop(L);
        PbFieldSnap keySnap = PushFieldSnapByIndex(L, f.typeName, kIdx);
        PbFieldSnap valSnap = PushFieldSnapByIndex(L, f.typeName, vIdx);
        lua_pushnil(L);
        for (size_t cnt = 0; lua_next(L, absVal) != 0; lua_pop(L, 1)) {
            if (++cnt > static_cast<size_t>(kMaxRepeated)) luaL_error(L, "map field '%s' exceeds maximum element count", f.name);
            const int vPos = lua_gettop(L), kPos = vPos - 1;
            out->delimited(L, MakeTag(static_cast<uint32_t>(f.number), 2), [&]() {
                out->varint(L, MakeTag(1u, Traits(keySnap.type).wireType));
                EncodeScalarValue(L, keySnap, kPos, depth + 1, out);
                out->varint(L, MakeTag(2u, Traits(valSnap.type).wireType));
                EncodeScalarValue(L, valSnap, vPos, depth + 1, out);
            });
        }
        lua_settop(L, snapBase);
        return;
    }
    const lua_Unsigned rawLen = lua_rawlen(L, absVal);
    if (rawLen > kMaxRepeated) luaL_error(L, "repeated field '%s' exceeds maximum element count", f.name);
    const size_t len = static_cast<size_t>(rawLen);
    auto emitElems = [&](bool withTag) {
        for (size_t i = 1; i <= len; ++i) {
            lua_rawgeti(L, absVal, static_cast<lua_Integer>(i));
            if (!withTag || !lua_isnil(L, -1)) {
                if (withTag) out->varint(L, scalarTag);
                EncodeScalarValue(L, f, -1, depth, out);
            }
            lua_pop(L, 1);
        }
    };
    if (f.packed && Traits(f.type).packable) {
        if (len > 0) out->delimited(L, MakeTag(static_cast<uint32_t>(f.number), 2), [&]() { emitElems(false); });
    } else emitElems(true);
}

static void InvokeHook(lua_State* L, int ref, int valIdx) {
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_pushvalue(L, valIdx);
    lua_call(L, 1, 1);
}

static void EncodeMessage(lua_State* L, int typeKeyIdx, int tblIdx, int depth, ScratchBuf* out) {
    if (depth > 100) luaL_error(L, "message too many levels");
    if (!lua_checkstack(L, 12)) luaL_error(L, "not enough stack space for fields");

    int absIdx = lua_absindex(L, tblIdx);
    const int baseTop = lua_gettop(L);
    const char* typeKey = lua_tostring(L, typeKeyIdx);
    PbState* st = GetPbState(L);
    const PbType* msgType = FindTypeCStr(st, typeKey);
    if (!msgType) luaL_error(L, "type '%s' does not exists", typeKey ? typeKey : "");

    if (st->opts[OPT_ENC_HOOKS] && msgType->encodeHookRef != LUA_NOREF) {
        InvokeHook(L, msgType->encodeHookRef, absIdx);
        absIdx = lua_gettop(L);
        if (!FindTypeL(L, typeKey)) luaL_error(L, "type '%s' does not exists", typeKey ? typeKey : "");
    }
    if (lua_type(L, absIdx) != LUA_TTABLE) luaL_error(L, "table expected, got %s", luaL_typename(L, absIdx));

    const int loopTop = lua_gettop(L);
    for (size_t fi = 0;; ++fi) {
        const PbField* fd = SafeField(L, typeKey, fi);
        if (!fd) break;
        const bool encodeDefs = GetPbState(L)->opts[OPT_ENC_DEF] != 0;
        const bool defaultable = !fd->hasOneof && fd->label != PB_LABEL_REPEATED && fd->type != PB_TYPE_MESSAGE;
        const bool useRawGet = !encodeDefs && HasRegisteredDefaultsMetatable(L, absIdx);
        PbFieldSnap snap = PushFieldSnapByIndex(L, typeKey, fi);
        if (useRawGet) { lua_pushstring(L, snap.name); lua_rawget(L, absIdx); }
        else lua_getfield(L, absIdx, snap.name);
        if (lua_isnil(L, -1) && encodeDefs && defaultable) {
            lua_pop(L, 1);
            if (const PbField* fd2 = SafeField(L, typeKey, fi)) PushDefaultFieldValue(L, GetPbState(L), *fd2);
            else lua_pushnil(L);
        }
        if (!lua_isnil(L, -1)) EncodeField(L, snap, -1, depth, out);
        lua_settop(L, loopTop);
    }
    lua_settop(L, baseTop);
}

static void PushInt64Formatted(lua_State* L, PbState* st, int64_t val, bool isUnsigned) {
    const int mode = st->opts[OPT_INT64_MODE];
    if (mode == 0) { lua_pushinteger(L, static_cast<lua_Integer>(val)); return; }
    char buf[32];
    const unsigned long long uv = static_cast<unsigned long long>(val);
    if (mode == 1) std::snprintf(buf, sizeof(buf), isUnsigned ? "#%llu" : "#%lld", uv);
    else std::snprintf(buf, sizeof(buf), "#0x%016llx", uv);
    lua_pushstring(L, buf);
}

static bool DecodePrimitiveScalar(lua_State* L, PbState* st, int pbType, WireReader& r) {
    if (pbType == PB_TYPE_DOUBLE) { double d = 0.0; if (!r.readFixed(d)) return false; lua_pushnumber(L, d); return true; }
    if (pbType == PB_TYPE_FLOAT)  { float fl = 0.0f; if (!r.readFixed(fl)) return false; lua_pushnumber(L, fl); return true; }
    const PbTypeTraits& tr = Traits(pbType);
    if (!tr.packable || pbType == PB_TYPE_ENUM) return false;

    uint64_t u64 = 0;
    if (tr.wireType == 0) { if (!r.readVarint(u64)) return false; }
    else if (tr.wireType == 1) { if (!r.readFixed(u64)) return false; }
    else if (tr.wireType == 5) { uint32_t u32 = 0; if (!r.readFixed(u32)) return false; u64 = u32; }
    else return false;

    if (pbType == PB_TYPE_BOOL) { lua_pushboolean(L, u64 != 0); return true; }
    if (tr.isInt64) {
        const int64_t iv = (pbType == PB_TYPE_SINT64) ? UnZigZag<int64_t, uint64_t>(u64) : static_cast<int64_t>(u64);
        PushInt64Formatted(L, st, iv, tr.isUnsigned);
        return true;
    }
    if (pbType == PB_TYPE_SINT32) lua_pushinteger(L, UnZigZag<int32_t, uint32_t>(static_cast<uint32_t>(u64)));
    else if (tr.isUnsigned) lua_pushinteger(L, static_cast<lua_Integer>(static_cast<uint32_t>(u64)));
    else lua_pushinteger(L, static_cast<int32_t>(u64));
    return true;
}

static bool DecodeSingleScalar(lua_State* L, const PbFieldSnap& f, int wireType, WireReader& r, int depth) {
    PbState* st = GetPbState(L);
    if (f.type == PB_TYPE_ENUM) {
        uint64_t u = 0;
        if (wireType != 0 || !r.readVarint(u)) return false;
        const int ev = static_cast<int>(static_cast<int32_t>(u));
        if (!st->opts[OPT_ENUM_AS_VAL]) {
            if (const PbType* et = FindTypeCStr(st, f.typeName)) {
                if (auto it = et->enumByNumber.find(ev); it != et->enumByNumber.end()) { PushStr(L, it->second); return true; }
            }
        }
        lua_pushinteger(L, ev);
        return true;
    }
    if (f.type == PB_TYPE_STRING || f.type == PB_TYPE_BYTES) {
        ByteSlice s{};
        if (wireType != 2 || !r.readSlice(s)) return false;
        lua_pushlstring(L, reinterpret_cast<const char*>(s.ptr), s.len);
        return true;
    }
    if (f.type == PB_TYPE_MESSAGE) {
        WireReader sub{};
        const PbType* subType = (wireType == 2 && r.readSub(sub)) ? FindTypeCStr(st, f.typeName) : nullptr;
        return subType && DecodeSubMessage(L, subType->fullName, sub, depth + 1, true);
    }
    return f.type != PB_TYPE_GROUP && wireType == Traits(f.type).wireType && DecodePrimitiveScalar(L, st, f.type, r);
}

static void PushDefaultFieldValue(lua_State* L, PbState* st, const PbField& f) {
    const bool hasDef = !f.defaultValue.empty();
    if (f.type == PB_TYPE_STRING || f.type == PB_TYPE_BYTES) { PushStr(L, f.defaultValue); return; }
    if (f.type == PB_TYPE_BOOL) { lua_pushboolean(L, hasDef && (f.defaultValue == "true" || f.defaultValue == "1")); return; }
    if (f.type == PB_TYPE_DOUBLE || f.type == PB_TYPE_FLOAT) { lua_pushnumber(L, hasDef ? std::strtod(f.defaultValue.c_str(), nullptr) : 0.0); return; }
    if (f.type == PB_TYPE_MESSAGE) { lua_pushnil(L); return; }
    if (f.type == PB_TYPE_ENUM) {
        const bool asVal = st->opts[OPT_ENUM_AS_VAL] != 0;
        if (hasDef && !asVal) { PushStr(L, f.defaultValue); return; }
        const PbType* et = FindTypeCStr(st, f.typeName.c_str());
        int ev = 0;
        if (hasDef) { lua_pushinteger(L, FindEnumByName(et, f.defaultValue.c_str(), ev) ? ev : 0); return; }
        if (!asVal && et) { if (auto it = et->enumByNumber.find(0); it != et->enumByNumber.end()) { PushStr(L, it->second); return; } }
        lua_pushinteger(L, 0);
        return;
    }
    const PbTypeTraits& tr = Traits(f.type);
    uint64_t u = 0;
    if (hasDef && !ParsePbInt64String(f.defaultValue.data(), f.defaultValue.size(), u, tr.isInt64 ? tr.isUnsigned : true)) {
        u = std::strtoull(f.defaultValue.c_str(), nullptr, 0);
    }
    if (tr.isInt64) PushInt64Formatted(L, st, static_cast<int64_t>(u), tr.isUnsigned);
    else lua_pushinteger(L, static_cast<lua_Integer>(static_cast<int64_t>(u)));
}

static bool PushTypeDefaultsTable(lua_State* L, const char* typeName) {
    PbType* t = FindTypeL(L, typeName);
    if (!t) return false;
    if (t->defaultsTableRef != LUA_NOREF) { lua_rawgeti(L, LUA_REGISTRYINDEX, t->defaultsTableRef); return true; }
    lua_newtable(L);
    const int tblIdx = lua_gettop(L);
    lua_pushvalue(L, tblIdx);
    lua_setfield(L, tblIdx, "__index");
    RegisterDefaultsMetatable(L, tblIdx);
    for (size_t fi = 0;; ++fi) {
        const PbField* f0 = SafeField(L, typeName, fi);
        if (!f0) break;
        if (f0->hasOneof || f0->label == PB_LABEL_REPEATED || f0->type == PB_TYPE_MESSAGE) continue;
        PushStr(L, f0->name);
        const PbField* f1 = SafeField(L, typeName, fi);
        if (!f1) { lua_pop(L, 1); break; }
        PushDefaultFieldValue(L, GetPbState(L), *f1);
        lua_rawset(L, tblIdx);
    }
    if (PbType* t2 = FindTypeL(L, typeName)) {
        if (t2->defaultsTableRef != LUA_NOREF) { lua_pop(L, 1); lua_rawgeti(L, LUA_REGISTRYINDEX, t2->defaultsTableRef); }
        else { lua_pushvalue(L, tblIdx); t2->defaultsTableRef = luaL_ref(L, LUA_REGISTRYINDEX); }
    }
    return true;
}

static bool DecodeMessage(lua_State* L, int typeKeyIdx, WireReader& r, int depth, bool allowDefaultSubmsg) {
    if (depth > 100 || !lua_checkstack(L, 14)) luaL_error(L, "too many levels");
    const char* typeKey = lua_tostring(L, typeKeyIdx);
    lua_newtable(L);
    const int tblIdx = lua_gettop(L);

    while (!r.eof()) {
        const PbType* msgType = FindTypeL(L, typeKey);
        if (!msgType) return false;
        uint32_t uFieldNum = 0;
        int wireType = 0;
        if (!r.readTag(uFieldNum, wireType)) luaL_error(L, "invalid varint value at offset %d", static_cast<int>(r.pos + 1));
        const auto it = msgType->fieldByNumber.find(static_cast<int>(uFieldNum));
        if (it == msgType->fieldByNumber.end()) {
            if (!r.skipField(uFieldNum, wireType)) luaL_error(L, "invalid field at offset %d", static_cast<int>(r.pos + 1));
            continue;
        }
        const int iterTop = lua_gettop(L);
        PbFieldSnap f = PushFieldSnapByIndex(L, typeKey, it->second);
        if (f.label != PB_LABEL_REPEATED) {
            if (!DecodeSingleScalar(L, f, wireType, r, depth)) return false;
            lua_setfield(L, tblIdx, f.name);
            lua_settop(L, iterTop);
            continue;
        }
        lua_getfield(L, tblIdx, f.name);
        if (!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, tblIdx, f.name); }
        const int arrIdx = lua_gettop(L);

        size_t kIdx = 0, vIdx = 0;
        if (wireType == 2 && IsMapField(L, f.type, f.typeName, kIdx, vIdx)) {
            WireReader sub{};
            if (!r.readSub(sub)) return false;
            if (!lua_checkstack(L, 8)) luaL_error(L, "too many levels");
            PbFieldSnap keySnap = PushFieldSnapByIndex(L, f.typeName, kIdx);
            PbFieldSnap valSnap = PushFieldSnapByIndex(L, f.typeName, vIdx);
            auto pushDef = [&](size_t idx) -> int {
                const PbField* mf = SafeField(L, f.typeName, idx);
                if (!mf) return 0;
                PushDefaultFieldValue(L, GetPbState(L), *mf);
                return lua_gettop(L);
            };
            const int kPos = pushDef(kIdx), vPos = pushDef(vIdx);
            if (!kPos || !vPos || !sub.forEach([&](uint32_t mfn, int mwt) -> int {
                if (mfn != 1 && mfn != 2) return 0;
                if (!DecodeSingleScalar(L, mfn == 1 ? keySnap : valSnap, mwt, sub, depth + 1)) return -1;
                lua_replace(L, mfn == 1 ? kPos : vPos);
                return 1;
            })) return false;
            if (!lua_isnil(L, kPos)) lua_rawset(L, arrIdx);
            else lua_pop(L, 2);
        } else {
            const bool packed = (wireType == 2 && Traits(f.type).packable);
            WireReader sub{};
            if (packed && !r.readSub(sub)) return false;
            lua_Unsigned curLen = lua_rawlen(L, arrIdx);
            do {
                if (packed && sub.eof()) break;
                if (curLen >= kMaxRepeated) luaL_error(L, "decoded repeated field '%s' exceeds maximum element count", f.name);
                if (!DecodeSingleScalar(L, f, packed ? Traits(f.type).wireType : wireType, packed ? sub : r, depth)) return false;
                lua_rawseti(L, arrIdx, static_cast<lua_Integer>(++curLen));
            } while (packed);
        }
        lua_settop(L, iterTop);
    }

    PbState* st = GetPbState(L);
    const PbType* msgType = FindTypeCStr(st, typeKey);
    if (!msgType) return false;

    const int defMode = st->opts[OPT_DEF_MODE];
    const bool fillDefs = (defMode == 2) || (defMode == 0 && msgType->isProto3);
    const bool fillMsg = (st->opts[OPT_DEC_MSG] != 0) && allowDefaultSubmsg;
    if (fillDefs || st->opts[OPT_DEC_ARR] || fillMsg) {
        const int defLoopTop = lua_gettop(L);
        for (size_t fi = 0;; ++fi) {
            const PbField* f0 = SafeField(L, typeKey, fi);
            if (!f0) break;
            if (f0->hasOneof) continue;
            PushStr(L, f0->name);
            const char* fname = lua_tostring(L, -1);
            lua_getfield(L, tblIdx, fname);
            const bool isNil = lua_isnil(L, -1);
            lua_pop(L, 1);
            const PbField* f = isNil ? SafeField(L, typeKey, fi) : nullptr;
            if (isNil && !f) { lua_settop(L, defLoopTop); break; }
            if (f) {
                st = GetPbState(L);
                if (f->label == PB_LABEL_REPEATED) {
                    if (st->opts[OPT_DEC_ARR] || fillDefs) { lua_newtable(L); lua_setfield(L, tblIdx, fname); }
                } else if (f->type == PB_TYPE_MESSAGE) {
                    const PbType* sub = fillMsg ? FindTypeCStr(st, f->typeName.c_str()) : nullptr;
                    if (sub && !sub->isMapEntry) {
                        WireReader emptySub{ nullptr, 0, 0 };
                        if (!DecodeSubMessage(L, sub->fullName, emptySub, depth + 1, false)) { lua_settop(L, defLoopTop); return false; }
                        lua_setfield(L, tblIdx, fname);
                    }
                } else if (fillDefs) {
                    PushDefaultFieldValue(L, st, *f);
                    if (!lua_isnil(L, -1)) lua_setfield(L, tblIdx, fname);
                    else lua_pop(L, 1);
                }
            }
            lua_settop(L, defLoopTop);
        }
        if ((msgType = FindTypeL(L, typeKey)) == nullptr) return false;
    }

    if (defMode == 3) {
        if (PushTypeDefaultsTable(L, typeKey)) lua_setmetatable(L, tblIdx);
        if ((msgType = FindTypeL(L, typeKey)) == nullptr) return false;
    }
    st = GetPbState(L);
    if (st->opts[OPT_HOOKS] && msgType->decodeHookRef != LUA_NOREF) {
        InvokeHook(L, msgType->decodeHookRef, tblIdx);
        if (!lua_isnil(L, -1)) lua_replace(L, tblIdx);
        else lua_pop(L, 1);
    }
    return true;
}

static int l_pb_clear(lua_State* L) {
    PbState* st = GetPbState(L);
    if (lua_isnoneornil(L, 1)) {
        for (auto& kv : st->types) ReleasePbTypeRefs(L, kv.second);
        st->types.clear();
        return 0;
    }
    PbType* t = FindTypeCStr(st, luaL_checkstring(L, 1));
    if (!t) return 0;
    if (lua_isnoneornil(L, 2)) {
        const bool wasEnum = t->isEnum;
        ReleasePbTypeRefs(L, *t);
        try { st->types.erase(std::string(t->fullName)); } catch (...) { return luaL_error(L, "out of memory"); }
        if (wasEnum) InvalidateAllDefaultsTables(L, st);
        return 0;
    }
    const char* fieldName = luaL_checkstring(L, 2);
    try {
        if (auto it = t->fieldByName.find(fieldName); it != t->fieldByName.end()) {
            if (it->second < t->fields.size()) t->fields.erase(t->fields.begin() + static_cast<std::ptrdiff_t>(it->second));
            RebuildFieldIndexes(*t);
            ReleaseRef(L, t->defaultsTableRef);
        }
    } catch (...) { return luaL_error(L, "out of memory"); }
    return 0;
}

static int LoadBytesAndReturn(lua_State* L, const char* data, size_t len) {
    PbState* st = GetPbState(L);
    WireReader r{ reinterpret_cast<const uint8_t*>(data), len, 0 };
    bool ok = false;
    try {
        ok = r.forEach([&](uint32_t fn, int wt) -> int {
            return (fn == 1 && wt == 2) ? r.readSubWith(wt, [&](WireReader& sub) { return ParseFileDescriptorProto(L, sub, st); }) : 0;
        });
        if (ok) InvalidateAllDefaultsTables(L, st);
    } catch (...) { ok = false; }
    lua_pushboolean(L, ok);
    if (!ok) { lua_pushinteger(L, static_cast<lua_Integer>(r.pos + 1)); return 2; }
    return 1;
}

static int l_pb_load(lua_State* L) {
    size_t len = 0;
    const char* data = luaL_checklstring(L, 1, &len);
    return LoadBytesAndReturn(L, data, len);
}

static int l_pb_loadfile(lua_State* L) {
    const char* filename = luaL_checkstring(L, 1);
    std::string content;
    try {
        std::ifstream ifs(filename, std::ios::binary);
        if (!ifs) { lua_pushnil(L); lua_pushfstring(L, "cannot open %s", filename); return 2; }
        content.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    } catch (...) { return LoadBytesAndReturn(L, "", 0); }
    return LoadBytesAndReturn(L, content.data(), content.size());
}

static int l_pb_encode_protected(lua_State* L) {
    ScratchBuf* out = NewScratchBuf(L);
    EncodeMessage(L, 1, 2, 0, out);
    out->pushAndReset(L);
    return 1;
}

static int l_pb_decode_protected(lua_State* L) {
    const char* typeName = lua_tostring(L, 1);
    size_t len = 0;
    const char* data = lua_isnoneornil(L, 3) ? nullptr : luaL_checklstring(L, 3, &len);
    WireReader r{ reinterpret_cast<const uint8_t*>(data), len, 0 };
    if (!DecodeMessage(L, 2, r, 0)) luaL_error(L, "decode '%s' failed at offset %d", typeName ? typeName : "", static_cast<int>(r.pos + 1));
    return 1;
}

template <lua_CFunction Fn, bool IsDecode>
static int l_pb_op(lua_State* L) {
    PbState* st = GetPbState(L);
    const char* typeName = luaL_checkstring(L, 1);
    const PbType* msgType = FindTypeCStr(st, typeName);
    if (!msgType) return luaL_error(L, "type '%s' does not exists", typeName);
    if constexpr (IsDecode) if (!lua_isnoneornil(L, 2)) luaL_checktype(L, 2, LUA_TSTRING);
    lua_settop(L, 2);
    lua_pushcfunction(L, Fn);
    if constexpr (IsDecode) lua_pushvalue(L, 1);
    PushStr(L, msgType->fullName);
    lua_pushvalue(L, 2);
    st->activeOps++;
    const int rc = lua_pcall(L, IsDecode ? 3 : 2, 1, 0);
    st->activeOps--;
    return (rc != LUA_OK) ? lua_error(L) : 1;
}

static int PushTypeInfo(lua_State* L, const char* typeName, bool pushFull) {
    const PbType* t = FindTypeL(L, typeName);
    if (!t) return 0;
    const char* kind = t->isEnum ? "enum" : (t->isMapEntry ? "map" : "message");
    if (pushFull) PushStr(L, t->fullName);
    if (const PbType* t2 = FindTypeL(L, typeName)) PushStr(L, t2->baseName);
    else lua_pushliteral(L, "");
    lua_pushstring(L, kind);
    return 3;
}

static int l_pb_type(lua_State* L) { return PushTypeInfo(L, luaL_checkstring(L, 1), true); }

static int PushFieldInfoByIndex(lua_State* L, const char* typeName, size_t idx) {
    const PbType* t = FindTypeL(L, typeName);
    if (!t || idx >= t->fields.size()) return 0;
    const PbField& f0 = t->fields[idx];
    const int number = f0.number, type = f0.type, label = f0.label, oneofIdx = f0.oneofIndex;
    const bool packed = f0.packed, hasTypeName = !f0.typeName.empty();
    const bool hasOneof = f0.hasOneof && oneofIdx >= 0 && static_cast<size_t>(oneofIdx) < t->oneofNames.size();

    PushStr(L, f0.name);
    lua_pushinteger(L, number);
    if (hasTypeName) PushFieldStrSafe(L, typeName, idx, &PbField::typeName);
    else lua_pushstring(L, Traits(type).name);
    PushFieldStrSafe(L, typeName, idx, &PbField::defaultValue);
    lua_pushstring(L, (label == PB_LABEL_REPEATED) ? (packed ? "packed" : "repeated") : "optional");
    if (!hasOneof) return 5;
    const PbType* t2 = FindTypeL(L, typeName);
    if (t2 && static_cast<size_t>(oneofIdx) < t2->oneofNames.size()) PushStr(L, t2->oneofNames[oneofIdx]);
    else lua_pushliteral(L, "");
    lua_pushinteger(L, oneofIdx);
    return 7;
}

static int l_pb_field(lua_State* L) {
    const char* typeName = luaL_checkstring(L, 1);
    const PbType* t = FindTypeL(L, typeName);
    if (!t) return 0;
    if (lua_type(L, 2) == LUA_TNUMBER) {
        const auto it = t->fieldByNumber.find(static_cast<int>(lua_tointeger(L, 2)));
        return (it != t->fieldByNumber.end()) ? PushFieldInfoByIndex(L, typeName, it->second) : 0;
    }
    const char* fname = luaL_checkstring(L, 2);
    if ((t = FindTypeL(L, typeName)) == nullptr) return 0;
    try {
        const auto it = t->fieldByName.find(fname);
        return (it != t->fieldByName.end()) ? PushFieldInfoByIndex(L, typeName, it->second) : 0;
    } catch (...) { return luaL_error(L, "out of memory"); }
}

static int NextIterIndex(lua_State* L, int upIdx, int postInc) {
    const int cur = static_cast<int>(lua_tointeger(L, lua_upvalueindex(upIdx)));
    lua_pushinteger(L, cur + 1);
    lua_replace(L, lua_upvalueindex(upIdx));
    return postInc ? cur : (cur + 1);
}

static int l_pb_types_iter(lua_State* L) {
    lua_rawgeti(L, lua_upvalueindex(1), NextIterIndex(L, 2, 0));
    return lua_isnil(L, -1) ? 1 : PushTypeInfo(L, lua_tostring(L, -1), false);
}

static int l_pb_types(lua_State* L) {
    ScratchBuf* snap = NewScratchBuf(L);
    for (const auto& kv : GetPbState(L)->types) snap->append(L, kv.first.c_str(), kv.first.size() + 1);
    lua_newtable(L);
    int i = 1;
    for (size_t off = 0; off < snap->size;) {
        const size_t n = std::strlen(snap->data + off);
        lua_pushlstring(L, snap->data + off, n);
        lua_rawseti(L, -2, i++);
        off += n + 1;
    }
    snap->reset();
    lua_remove(L, -2);
    lua_pushinteger(L, 0);
    lua_pushcclosure(L, l_pb_types_iter, 2);
    return 1;
}

static int l_pb_fields_iter(lua_State* L) {
    const char* typeName = lua_tostring(L, lua_upvalueindex(1));
    const int idx = static_cast<int>(lua_tointeger(L, lua_upvalueindex(2)));
    const PbType* t = FindTypeL(L, typeName);
    if (!t || idx < 0 || static_cast<size_t>(idx) >= t->fields.size()) return 0;
    NextIterIndex(L, 2, 1);
    return PushFieldInfoByIndex(L, typeName, static_cast<size_t>(idx));
}

static int l_pb_fields(lua_State* L) {
    lua_pushstring(L, luaL_checkstring(L, 1));
    lua_pushinteger(L, 0);
    lua_pushcclosure(L, l_pb_fields_iter, 2);
    return 1;
}

static int l_pb_typefmt(lua_State* L) {
    const char* s = luaL_checkstring(L, 1);
    if (!s || !s[0]) { lua_pushliteral(L, ""); return 1; }
    for (int t = 1; t <= 18; ++t) {
        if (std::strcmp(s, kTraits[t].name) == 0) { lua_pushlstring(L, &kTraits[t].fmtChar, 1); return 1; }
    }
    static constexpr struct { const char* k; const char* v; } kAliases[] = {
        { "varint", "v" }, { "64bit", "q" }, { "32bit", "d" }, { "gstart", "g" }, { "gend", "g" },
        { "v", "varint" }, { "s", "bytes" }, { "c", "bytes" }, { "g", "group" },
    };
    for (const auto& a : kAliases) if (std::strcmp(s, a.k) == 0) { lua_pushstring(L, a.v); return 1; }
    if (s[1] == '\0') if (const int t = FormatCharToPbType(s[0])) { lua_pushstring(L, kTraits[t].name); return 1; }
    lua_pushstring(L, s);
    return 1;
}

static int l_pb_enum(lua_State* L) {
    const char* typeName = luaL_checkstring(L, 1);
    const PbType* t = FindTypeL(L, typeName);
    if (!t || !t->isEnum) return 0;
    if (lua_type(L, 2) == LUA_TNUMBER) {
        const auto it = t->enumByNumber.find(static_cast<int>(lua_tointeger(L, 2)));
        if (it == t->enumByNumber.end()) return 0;
        PushStr(L, it->second);
        return 1;
    }
    const char* name = luaL_checkstring(L, 2);
    int val = 0;
    t = FindTypeL(L, typeName);
    if (!t || !t->isEnum || !FindEnumByName(t, name, val)) return 0;
    lua_pushinteger(L, val);
    return 1;
}

static int l_pb_defaults(lua_State* L) { return PushTypeDefaultsTable(L, luaL_checkstring(L, 1)) ? 1 : luaL_error(L, "type not found"); }
static int l_pb_result(lua_State* L)   { lua_settop(L, 1); return 1; }

template <int PbType::*Member>
static int l_pb_hook_impl(lua_State* L) {
    PbType* t = FindTypeL(L, luaL_checkstring(L, 1));
    if (!t) return 0;
    int& hookRef = t->*Member;
    auto pushRef = [&](int ref) { if (ref == LUA_NOREF) lua_pushnil(L); else lua_rawgeti(L, LUA_REGISTRYINDEX, ref); };
    if (lua_gettop(L) == 1) { pushRef(hookRef); return 1; }
    const int oldRef = hookRef;
    if (lua_isnil(L, 2)) hookRef = LUA_NOREF;
    else { luaL_checktype(L, 2, LUA_TFUNCTION); lua_pushvalue(L, 2); hookRef = luaL_ref(L, LUA_REGISTRYINDEX); }
    pushRef(oldRef);
    if (oldRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, oldRef);
    return 1;
}

static int l_pb_tohex(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    if (len > 16u * 1024u * 1024u) return luaL_error(L, "input string too large for tohex");
    static constexpr char kHex[] = "0123456789ABCDEF";
    ScratchBuf* out = NewScratchBuf(L);
    if (len > 0 && !out->ensure(len * 3u)) return luaL_error(L, "out of memory");
    for (size_t i = 0; i < len; ++i) {
        if (i > 0) out->data[out->size++] = ' ';
        const unsigned char c = static_cast<unsigned char>(s[i]);
        out->data[out->size++] = kHex[c >> 4];
        out->data[out->size++] = kHex[c & 0x0F];
    }
    out->pushAndReset(L);
    return 1;
}

static int l_pb_fromhex(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    if (len > 48u * 1024u * 1024u) return luaL_error(L, "input string too large for fromhex");
    ScratchBuf* out = NewScratchBuf(L);
    if (len >= 2 && !out->ensure(len / 2 + 1)) return luaL_error(L, "out of memory");
    for (size_t i = 0, hi = ~size_t(0); i < len; ++i) {
        const char c = s[i];
        const int v = (c >= '0' && c <= '9') ? (c - '0') : (c >= 'a' && c <= 'f') ? (c - 'a' + 10) : (c >= 'A' && c <= 'F') ? (c - 'A' + 10) : -1;
        if (v < 0) continue;
        if (hi == ~size_t(0)) { hi = static_cast<size_t>(v); continue; }
        if (!out->ensure(1)) return luaL_error(L, "out of memory");
        out->data[out->size++] = static_cast<char>((hi << 4) | static_cast<size_t>(v));
        hi = ~size_t(0);
    }
    out->pushAndReset(L);
    return 1;
}

static int l_pb_option(lua_State* L) {
    PbState* st = GetPbState(L);
    const char* opt = luaL_checkstring(L, 1);
    struct OptSpec { const char* name; uint8_t slot; int8_t val; bool invDef; };
    static constexpr OptSpec kOpts[] = {
        { "enum_as_name", OPT_ENUM_AS_VAL, 0, true }, { "enum_as_value", OPT_ENUM_AS_VAL, 1, true },
        { "int64_as_number", OPT_INT64_MODE, 0, true }, { "int64_as_string", OPT_INT64_MODE, 1, true },
        { "int64_as_hexstring", OPT_INT64_MODE, 2, true }, { "auto_default_values", OPT_DEF_MODE, 0, false },
        { "no_default_values", OPT_DEF_MODE, 1, false }, { "use_default_values", OPT_DEF_MODE, 2, false },
        { "use_default_metatable", OPT_DEF_MODE, 3, false }, { "encode_default_values", OPT_ENC_DEF, 1, false },
        { "no_encode_default_values", OPT_ENC_DEF, 0, false }, { "decode_default_array", OPT_DEC_ARR, 1, false },
        { "no_decode_default_array", OPT_DEC_ARR, 0, false }, { "decode_default_message", OPT_DEC_MSG, 1, false },
        { "no_decode_default_message", OPT_DEC_MSG, 0, false }, { "enable_hooks", OPT_HOOKS, 1, false },
        { "disable_hooks", OPT_HOOKS, 0, false }, { "enable_enchooks", OPT_ENC_HOOKS, 1, false },
        { "disable_enchooks", OPT_ENC_HOOKS, 0, false },
    };
    for (const auto& o : kOpts) {
        if (std::strcmp(opt, o.name) == 0) {
            if (o.invDef && st->opts[o.slot] != o.val) InvalidateAllDefaultsTables(L, st);
            st->opts[o.slot] = o.val;
            break;
        }
    }
    return 0;
}

static int l_pb_state(lua_State* L) {
    PbState* cur = GetPbState(L);
    lua_getfield(L, LUA_REGISTRYINDEX, kPbStateKey);
    if (luaL_testudata(L, 1, kPbStateMt) != nullptr) {
        if (cur->activeOps > 0) return luaL_error(L, "cannot mutate pb state during active encode/decode");
        lua_pushvalue(L, 1);
        lua_setfield(L, LUA_REGISTRYINDEX, kPbStateKey);
    }
    return 1;
}

static int ParseWireTypeArg(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TNUMBER) {
        const int wt = static_cast<int>(luaL_checkinteger(L, idx));
        if (wt < 0 || wt > 5) luaL_argerror(L, idx, "wire type must be between 0 and 5");
        return wt;
    }
    const char* s = luaL_checkstring(L, idx);
    static constexpr const char* kNames[6] = { "varint", "64bit", "bytes", "gstart", "gend", "32bit" };
    for (int i = 0; i < 6; ++i) if (std::strcmp(s, kNames[i]) == 0) return i;
    return luaL_argerror(L, idx, "invalid wire type name");
}

template <bool IsPack>
static int l_pb_pack_impl(lua_State* L) {
    static constexpr const char* kTag = IsPack ? "pb.pack" : "pb.unpack";
    size_t fmtLen = 0, dataLen = 0;
    const char* fmt = luaL_checklstring(L, 1, &fmtLen);
    const int top = lua_gettop(L);
    ScratchBuf* out = IsPack ? NewScratchBuf(L) : nullptr;
    WireReader r{ nullptr, 0, 0 };
    if constexpr (!IsPack) {
        const char* data = luaL_checklstring(L, 2, &dataLen);
        lua_Integer posArg = luaL_optinteger(L, 3, 1);
        if (posArg < 0) posArg = static_cast<lua_Integer>(dataLen) + posArg + 1;
        if (posArg < 1) posArg = 1;
        if (static_cast<size_t>(posArg - 1) > dataLen) return luaL_error(L, "%s: initial position out of range", kTag);
        r = { reinterpret_cast<const uint8_t*>(data), dataLen, static_cast<size_t>(posArg - 1) };
    }
    PbState* st = GetPbState(L);
    size_t marks[64]{};
    int depth = 0, argIdx = 2, nres = 0;
    auto nextArg = [&]() -> int {
        if (argIdx > top) luaL_error(L, "%s: missing argument #%d", kTag, argIdx - 1);
        return argIdx++;
    };
    for (size_t i = 0; i < fmtLen; ++i) {
        const char ch = fmt[i];
        if (std::isspace(static_cast<unsigned char>(ch))) continue;
        if constexpr (!IsPack) if (!lua_checkstack(L, 4)) return luaL_error(L, "%s: too many results", kTag);
        if (const int pbType = FormatCharToPbType(ch)) {
            const char* tname = (ch == 'v') ? "varint" : Traits(pbType).name;
            if constexpr (IsPack) EncodePrimitiveScalar(L, pbType, tname, nextArg(), out, true);
            else if (!DecodePrimitiveScalar(L, st, pbType, r)) return luaL_error(L, "%s: truncated %s", kTag, tname);
            else ++nres;
            continue;
        }
        if (ch == '(') {
            if (depth >= 64) return luaL_error(L, "%s: nesting depth exceeded", kTag);
            if constexpr (IsPack) marks[depth++] = out->size;
            else {
                uint64_t subLen = 0;
                if (!r.readVarint(subLen) || subLen > r.size - r.pos) return luaL_error(L, "%s: truncated length-delimited block", kTag);
                marks[depth++] = r.size;
                r.size = r.pos + static_cast<size_t>(subLen);
            }
        } else if (ch == ')') {
            if (depth <= 0) return luaL_error(L, "%s: unmatched ')'", kTag);
            if constexpr (IsPack) out->prependLen(L, marks[--depth]);
            else { r.pos = r.size; r.size = marks[--depth]; }
        } else if (ch == 's' || ch == 'c') {
            if constexpr (IsPack) {
                size_t slen = 0;
                const char* s = luaL_checklstring(L, nextArg(), &slen);
                if (ch == 's') out->varint(L, slen);
                out->append(L, s, slen);
            } else {
                ByteSlice sl{ r.data + r.pos, r.size - r.pos };
                if (ch == 's') { if (!r.readSlice(sl)) return luaL_error(L, "%s: truncated bytes", kTag); }
                else r.pos = r.size;
                lua_pushlstring(L, reinterpret_cast<const char*>(sl.ptr), sl.len);
                ++nres;
            }
        } else if (ch == 't' || ch == '#') {
            if constexpr (IsPack) {
                const lua_Integer fn = luaL_checkinteger(L, nextArg());
                if (fn <= 0 || fn > 0x1FFFFFFF) return luaL_error(L, "%s: invalid field number", kTag);
                out->varint(L, MakeTag(static_cast<uint32_t>(fn), ParseWireTypeArg(L, nextArg())));
            } else {
                uint32_t fn = 0; int wt = 0;
                if (!r.readTag(fn, wt)) return luaL_error(L, "%s: truncated or invalid tag", kTag);
                lua_pushinteger(L, static_cast<lua_Integer>(fn));
                lua_pushinteger(L, static_cast<lua_Integer>(wt));
                nres += 2;
            }
        } else return luaL_error(L, "%s: invalid format character '%c'", kTag, ch);
    }
    if (depth != 0) return luaL_error(L, "%s: unclosed '('", kTag);
    if constexpr (IsPack) { out->pushAndReset(L); lua_remove(L, -2); return 1; }
    else return nres;
}

static const luaL_Reg kPbFuncs[] = {
    { "clear", l_pb_clear }, { "load", l_pb_load }, { "loadfile", l_pb_loadfile },
    { "encode", l_pb_op<l_pb_encode_protected, false> },
    { "decode", l_pb_op<l_pb_decode_protected, true> },
    { "types", l_pb_types }, { "fields", l_pb_fields }, { "type", l_pb_type },
    { "field", l_pb_field }, { "typefmt", l_pb_typefmt }, { "enum", l_pb_enum },
    { "defaults", l_pb_defaults },
    { "hook", l_pb_hook_impl<&PbType::decodeHookRef> },
    { "encode_hook", l_pb_hook_impl<&PbType::encodeHookRef> },
    { "tohex", l_pb_tohex }, { "fromhex", l_pb_fromhex }, { "result", l_pb_result },
    { "option", l_pb_option }, { "state", l_pb_state },
    { "pack", l_pb_pack_impl<true> }, { "unpack", l_pb_pack_impl<false> },
    { nullptr, nullptr }
};

} // namespace

extern "C" int luaopen_pb(lua_State* L) {
    luaL_checkversion(L);
    GetPbState(L);
    luaL_newlib(L, kPbFuncs);
    return 1;
}

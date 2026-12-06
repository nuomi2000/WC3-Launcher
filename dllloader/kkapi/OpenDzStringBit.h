#pragma once
// ============================================================================
// OpenDzStringBit.h — Pure Open-Source C++17 String, Bitwise, Color & Target Helpers
// Implements DzString* (12), DzBit* (11), DzGetColor (1), DzConvertTargs* (2)
// ============================================================================
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace opendz_util {

// ============================================================================
// 1. Color Packing (ARGB)
// ============================================================================
inline int32_t PackColorArgb(int32_t a, int32_t r, int32_t g, int32_t b) noexcept {
    const uint32_t ua = static_cast<uint32_t>(a & 0xFF);
    const uint32_t ur = static_cast<uint32_t>(r & 0xFF);
    const uint32_t ug = static_cast<uint32_t>(g & 0xFF);
    const uint32_t ub = static_cast<uint32_t>(b & 0xFF);
    return static_cast<int32_t>((ua << 24) | (ur << 16) | (ug << 8) | ub);
}

// ============================================================================
// 2. Bitwise Operations (11 DzBit* natives)
// ============================================================================
inline int32_t BitGet(int32_t val, int32_t pos) noexcept {
    if (pos < 0 || pos >= 32) return 0;
    return static_cast<int32_t>((static_cast<uint32_t>(val) >> static_cast<uint32_t>(pos)) & 1u);
}

inline int32_t BitSet(int32_t val, int32_t pos, int32_t bit) noexcept {
    if (pos < 0 || pos >= 32) return val;
    uint32_t u = static_cast<uint32_t>(val);
    const uint32_t mask = 1u << static_cast<uint32_t>(pos);
    if (bit != 0) u |= mask;
    else u &= ~mask;
    return static_cast<int32_t>(u);
}

inline int32_t BitGetByte(int32_t val, int32_t bytePos) noexcept {
    if (bytePos < 0 || bytePos >= 4) return 0;
    return static_cast<int32_t>((static_cast<uint32_t>(val) >> static_cast<uint32_t>(bytePos * 8)) & 0xFFu);
}

inline int32_t BitSetByte(int32_t val, int32_t bytePos, int32_t byteVal) noexcept {
    if (bytePos < 0 || bytePos >= 4) return val;
    const uint32_t shift = static_cast<uint32_t>(bytePos * 8);
    uint32_t u = static_cast<uint32_t>(val) & ~(0xFFu << shift);
    u |= (static_cast<uint32_t>(byteVal) & 0xFFu) << shift;
    return static_cast<int32_t>(u);
}

inline int32_t BitNot(int32_t val) noexcept {
    return static_cast<int32_t>(~static_cast<uint32_t>(val));
}

inline int32_t BitAnd(int32_t a, int32_t b) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

inline int32_t BitOr(int32_t a, int32_t b) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline int32_t BitXor(int32_t a, int32_t b) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(a) ^ static_cast<uint32_t>(b));
}

inline int32_t BitShiftLeft(int32_t val, int32_t bits) noexcept {
    if (bits < 0 || bits >= 32) return 0;
    return static_cast<int32_t>(static_cast<uint32_t>(val) << static_cast<uint32_t>(bits));
}

inline int32_t BitShiftRight(int32_t val, int32_t bits) noexcept {
    if (bits < 0 || bits >= 32) return 0;
    return static_cast<int32_t>(static_cast<uint32_t>(val) >> static_cast<uint32_t>(bits));
}

inline int32_t BitToInt(int32_t b3, int32_t b2, int32_t b1, int32_t b0) noexcept {
    const uint32_t u =
        ((static_cast<uint32_t>(b3) & 0xFFu) << 24) |
        ((static_cast<uint32_t>(b2) & 0xFFu) << 16) |
        ((static_cast<uint32_t>(b1) & 0xFFu) << 8)  |
        (static_cast<uint32_t>(b0) & 0xFFu);
    return static_cast<int32_t>(u);
}

// ============================================================================
// 3. String Utilities (12 DzString* natives)
// ============================================================================
inline char FoldAscii(char c, bool caseSensitive) noexcept {
    if (caseSensitive) return c;
    const unsigned char uc = static_cast<unsigned char>(c);
    return (uc >= 'A' && uc <= 'Z') ? static_cast<char>(uc + 32) : c;
}

inline bool CharEquals(char a, char b, bool caseSensitive) noexcept {
    return FoldAscii(a, caseSensitive) == FoldAscii(b, caseSensitive);
}

inline bool StringContains(std::string_view src, std::string_view needle, bool caseSensitive) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > src.size()) return false;
    if (caseSensitive) return src.find(needle) != std::string_view::npos;
    for (size_t i = 0; i + needle.size() <= src.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (!CharEquals(src[i + j], needle[j], false)) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

inline int32_t StringFind(std::string_view src, std::string_view needle, int32_t startPos, bool caseSensitive) noexcept {
    if (startPos < 0) startPos = 0;
    const size_t start = static_cast<size_t>(startPos);
    if (start > src.size()) return -1;
    if (needle.empty()) return static_cast<int32_t>(start);
    if (needle.size() > src.size() - start) return -1;
    if (caseSensitive) {
        const size_t pos = src.find(needle, start);
        return (pos == std::string_view::npos) ? -1 : static_cast<int32_t>(pos);
    }
    for (size_t i = start; i + needle.size() <= src.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (!CharEquals(src[i + j], needle[j], false)) {
                match = false;
                break;
            }
        }
        if (match) return static_cast<int32_t>(i);
    }
    return -1;
}

inline bool CharInSet(char ch, std::string_view set, bool caseSensitive) noexcept {
    for (char s : set) {
        if (CharEquals(ch, s, caseSensitive)) return true;
    }
    return false;
}

inline int32_t StringFindFirstOf(std::string_view src, std::string_view chars, int32_t startPos, bool caseSensitive) noexcept {
    if (startPos < 0) startPos = 0;
    const size_t start = static_cast<size_t>(startPos);
    if (start >= src.size() || chars.empty()) return -1;
    for (size_t i = start; i < src.size(); ++i) {
        if (CharInSet(src[i], chars, caseSensitive)) return static_cast<int32_t>(i);
    }
    return -1;
}

inline int32_t StringFindFirstNotOf(std::string_view src, std::string_view chars, int32_t startPos, bool caseSensitive) noexcept {
    if (startPos < 0) startPos = 0;
    const size_t start = static_cast<size_t>(startPos);
    if (start >= src.size()) return -1;
    for (size_t i = start; i < src.size(); ++i) {
        if (!CharInSet(src[i], chars, caseSensitive)) return static_cast<int32_t>(i);
    }
    return -1;
}

inline int32_t StringFindLastOf(std::string_view src, std::string_view chars, int32_t endPos, bool caseSensitive) noexcept {
    if (src.empty() || chars.empty()) return -1;
    size_t i = (endPos < 0 || static_cast<size_t>(endPos) >= src.size())
        ? (src.size() - 1u)
        : static_cast<size_t>(endPos);
    for (;; --i) {
        if (CharInSet(src[i], chars, caseSensitive)) return static_cast<int32_t>(i);
        if (i == 0u) break;
    }
    return -1;
}

inline int32_t StringFindLastNotOf(std::string_view src, std::string_view chars, int32_t endPos, bool caseSensitive) noexcept {
    if (src.empty()) return -1;
    size_t i = (endPos < 0 || static_cast<size_t>(endPos) >= src.size())
        ? (src.size() - 1u)
        : static_cast<size_t>(endPos);
    for (;; --i) {
        if (!CharInSet(src[i], chars, caseSensitive)) return static_cast<int32_t>(i);
        if (i == 0u) break;
    }
    return -1;
}

inline bool IsTrimSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

inline std::string StringTrimLeft(std::string_view src) {
    size_t i = 0;
    while (i < src.size() && IsTrimSpace(src[i])) ++i;
    return std::string(src.substr(i));
}

inline std::string StringTrimRight(std::string_view src) {
    size_t n = src.size();
    while (n > 0 && IsTrimSpace(src[n - 1u])) --n;
    return std::string(src.substr(0, n));
}

inline std::string StringTrim(std::string_view src) {
    size_t i = 0;
    size_t n = src.size();
    while (i < n && IsTrimSpace(src[i])) ++i;
    while (n > i && IsTrimSpace(src[n - 1u])) --n;
    return std::string(src.substr(i, n - i));
}

// UTF-8 aware codepoint reversal (preserves multibyte UTF-8 characters cleanly)
inline std::string StringReverse(std::string_view src) {
    std::vector<std::string_view> chars;
    chars.reserve(src.size());
    size_t i = 0;
    while (i < src.size()) {
        const unsigned char b = static_cast<unsigned char>(src[i]);
        size_t len = 1;
        if ((b & 0xE0u) == 0xC0u && i + 1 < src.size()) len = 2;
        else if ((b & 0xF0u) == 0xE0u && i + 2 < src.size()) len = 3;
        else if ((b & 0xF8u) == 0xF0u && i + 3 < src.size()) len = 4;
        chars.push_back(src.substr(i, len));
        i += len;
    }
    std::string out;
    out.reserve(src.size());
    for (auto it = chars.rbegin(); it != chars.rend(); ++it) {
        out.append(it->data(), it->size());
    }
    return out;
}

inline std::string StringReplace(std::string_view src, std::string_view target, std::string_view replacement, bool replaceAll) {
    if (target.empty() || src.empty()) return std::string(src);
    std::string out;
    out.reserve(src.size());
    size_t pos = 0;
    while (pos < src.size()) {
        const size_t hit = src.find(target, pos);
        if (hit == std::string_view::npos) {
            out.append(src.data() + pos, src.size() - pos);
            break;
        }
        out.append(src.data() + pos, hit - pos);
        out.append(replacement.data(), replacement.size());
        pos = hit + target.size();
        if (!replaceAll) {
            out.append(src.data() + pos, src.size() - pos);
            break;
        }
    }
    return out;
}

inline std::string StringInsert(std::string_view src, int32_t pos, std::string_view ins) {
    std::string out(src);
    if (pos < 0) pos = 0;
    const size_t idx = (std::min)(static_cast<size_t>(pos), out.size());
    out.insert(idx, ins.data(), ins.size());
    return out;
}

// ============================================================================
// 4. Warcraft III Target Allowed Bitmask <-> String (DzConvertTargs2Str / DzConvertStr2Targs)
// ============================================================================
struct TargetFlagEntry {
    uint32_t bit;
    const char* name;
};

inline constexpr TargetFlagEntry kWar3TargetFlags[] = {
    { 0x00000001u, "none" },
    { 0x00000002u, "ground" },
    { 0x00000004u, "air" },
    { 0x00000008u, "structure" },
    { 0x00000010u, "ward" },
    { 0x00000020u, "item" },
    { 0x00000040u, "tree" },
    { 0x00000080u, "wall" },
    { 0x00000100u, "debris" },
    { 0x00000200u, "decoration" },
    { 0x00000400u, "bridge" },
    { 0x00001000u, "self" },
    { 0x00002000u, "player" },
    { 0x00004000u, "allies" },
    { 0x00008000u, "neutral" },
    { 0x00010000u, "enemies" },
    { 0x00040000u, "nonhero" },
    { 0x00080000u, "hero" },
    { 0x00100000u, "alive" },
    { 0x00200000u, "dead" },
    { 0x00400000u, "organic" },
    { 0x00800000u, "mechanical" },
    { 0x01000000u, "nonsapper" },
    { 0x02000000u, "sapper" },
    { 0x04000000u, "nonancient" },
    { 0x08000000u, "ancient" },
    { 0x10000000u, "friend" },
    { 0x20000000u, "notself" },
    { 0x40000000u, "vulnerable" },
    { 0x80000000u, "invulnerable" },
};

inline std::string ConvertTargsToString(uint32_t mask) {
    std::string out;
    for (const auto& entry : kWar3TargetFlags) {
        if ((mask & entry.bit) != 0u) {
            if (!out.empty()) out.push_back(',');
            out.append(entry.name);
        }
    }
    return out;
}

inline uint32_t ConvertStringToTargs(std::string_view text) noexcept {
    uint32_t mask = 0u;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t comma = text.find(',', pos);
        if (comma == std::string_view::npos) comma = text.size();
        std::string_view tok = text.substr(pos, comma - pos);
        while (!tok.empty() && IsTrimSpace(tok.front())) tok.remove_prefix(1);
        while (!tok.empty() && IsTrimSpace(tok.back())) tok.remove_suffix(1);
        if (!tok.empty()) {
            for (const auto& entry : kWar3TargetFlags) {
                const size_t elen = std::strlen(entry.name);
                if (tok.size() == elen) {
                    bool eq = true;
                    for (size_t i = 0; i < elen; ++i) {
                        if (FoldAscii(tok[i], false) != entry.name[i]) {
                            eq = false;
                            break;
                        }
                    }
                    if (eq) {
                        mask |= entry.bit;
                        break;
                    }
                }
            }
        }
        pos = (comma < text.size()) ? (comma + 1u) : text.size();
    }
    return mask;
}

} // namespace opendz_util

#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pbt {

inline constexpr uint64_t kDefaultSeed = 0x5743335042542026ULL; // ASCII "WC3PBT &"
#if defined(__SANITIZE_ADDRESS__)
inline constexpr size_t kDefaultCases = 40u;
#else
inline constexpr size_t kDefaultCases = 100u;
#endif
inline constexpr size_t kDefaultMaxShrinks = 400u;

// ============================================================================
// 1. Deterministic PRNG (Bit-identical to C# PropertyTestFramework.cs)
//    SplitMix64 seed expansion + Xoshiro256** main generator + FNV-1a 64-bit.
// ============================================================================

inline uint64_t SplitMix64Next(uint64_t& state) noexcept {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

inline uint64_t Fnv1a64(std::string_view text) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : text) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

inline uint64_t DerivePropertySeed(uint64_t globalSeed, std::string_view propId) noexcept {
    uint64_t state = globalSeed ^ Fnv1a64(propId);
    return SplitMix64Next(state);
}

class Rng {
public:
    explicit Rng(uint64_t seed = kDefaultSeed) noexcept {
        Seed(seed);
    }

    void Seed(uint64_t seed) noexcept {
        uint64_t sm = seed;
        s_[0] = SplitMix64Next(sm);
        s_[1] = SplitMix64Next(sm);
        s_[2] = SplitMix64Next(sm);
        s_[3] = SplitMix64Next(sm);
    }

    uint64_t NextU64() noexcept {
        const uint64_t result = Rotl64(s_[1] * 5ULL, 7) * 9ULL;
        const uint64_t t = s_[1] << 17;
        s_[2] ^= s_[0];
        s_[3] ^= s_[1];
        s_[1] ^= s_[2];
        s_[0] ^= s_[3];
        s_[2] ^= t;
        s_[3] = Rotl64(s_[3], 45);
        return result;
    }

    uint32_t NextU32() noexcept {
        return static_cast<uint32_t>(NextU64() >> 32);
    }

    uint64_t NextBounded(uint64_t bound) noexcept {
        if (bound <= 1ULL) return 0ULL;
        const uint64_t threshold = (0ULL - bound) % bound;
        for (;;) {
            const uint64_t r = NextU64();
            if (r >= threshold) {
                return r % bound;
            }
        }
    }

    bool NextBool(double trueProbability = 0.5) noexcept {
        if (trueProbability <= 0.0) return false;
        if (trueProbability >= 1.0) return true;
        return NextDouble01() < trueProbability;
    }

    double NextDouble01() noexcept {
        return static_cast<double>(NextU64() >> 11) * (1.0 / 9007199254740992.0);
    }

    uint64_t NextRangeU64(uint64_t lo, uint64_t hi) noexcept {
        if (lo >= hi) return lo;
        const uint64_t span = hi - lo;
        if (span == (std::numeric_limits<uint64_t>::max)()) {
            return NextU64();
        }
        return lo + NextBounded(span + 1ULL);
    }

    int64_t NextRangeI64(int64_t lo, int64_t hi) noexcept {
        if (lo >= hi) return lo;
        const uint64_t uLo = static_cast<uint64_t>(lo);
        const uint64_t uHi = static_cast<uint64_t>(hi);
        const uint64_t span = uHi - uLo;
        if (span == (std::numeric_limits<uint64_t>::max)()) {
            return static_cast<int64_t>(NextU64());
        }
        return static_cast<int64_t>(uLo + NextBounded(span + 1ULL));
    }

    int NextRangeInt(int lo, int hi) noexcept {
        return static_cast<int>(NextRangeI64(lo, hi));
    }

    size_t NextRangeSize(size_t lo, size_t hi) noexcept {
        return static_cast<size_t>(NextRangeU64(lo, hi));
    }

    uint32_t NextRangeU32(uint32_t lo, uint32_t hi) noexcept {
        return static_cast<uint32_t>(NextRangeU64(lo, hi));
    }

    template <typename T>
    const T& Pick(const std::vector<T>& items) noexcept {
        return items[NextRangeSize(0u, items.size() - 1u)];
    }

    template <typename T, size_t N>
    const T& Pick(const std::array<T, N>& items) noexcept {
        return items[NextRangeSize(0u, N - 1u)];
    }

private:
    static uint64_t Rotl64(uint64_t x, int k) noexcept {
        return (x << k) | (x >> (64 - k));
    }

    uint64_t s_[4]{};
};

// ============================================================================
// 2. Structured Edge-Case Biased Generators
// ============================================================================

namespace Gen {

inline int32_t BiasedI32(Rng& rng, size_t size = 50u) noexcept {
    static constexpr std::array<int32_t, 17> kEdges = {
        0, 1, -1, 2, -2, 16, -16, 255, 256, 4096, 65535, 65536,
        (std::numeric_limits<int32_t>::max)(),
        (std::numeric_limits<int32_t>::min)(),
        (std::numeric_limits<int32_t>::max)() - 1,
        (std::numeric_limits<int32_t>::min)() + 1,
        0x7FFF0000
    };
    if (rng.NextBool(0.30)) {
        return rng.Pick(kEdges);
    }
    const int64_t scale = static_cast<int64_t>(std::min<size_t>(size + 4u, 100000u)) * 100LL;
    if (rng.NextBool(0.5)) {
        return static_cast<int32_t>(rng.NextRangeI64(-scale, scale));
    }
    return static_cast<int32_t>(rng.NextU32());
}

inline uint32_t BiasedU32(Rng& rng, size_t size = 50u) noexcept {
    static constexpr std::array<uint32_t, 20> kEdges = {
        0u, 1u, 2u, 3u, 4u, 7u, 8u, 15u, 16u, 31u, 32u, 64u,
        0xFFFFu, 0x10000u, 0x7FFFFFFEu, 0x7FFFFFFFu,
        0x80000000u, // 2 GiB / 4 GiB LAA boundary
        0x80000010u,
        0xFFFF0010u, // & 0xFFFF == 0x10 Storm large-block boundary
        0xFFFFFFFFu
    };
    if (rng.NextBool(0.35)) {
        return rng.Pick(kEdges);
    }
    if (rng.NextBool(0.5)) {
        const uint32_t hi = static_cast<uint32_t>(std::min<size_t>((size + 1u) * 512u, 0x00FFFFFFu));
        return rng.NextRangeU32(0u, hi);
    }
    return rng.NextU32();
}

inline uint64_t BiasedU64(Rng& rng, size_t size = 50u) noexcept {
    static constexpr std::array<uint64_t, 14> kEdges = {
        0ULL, 1ULL, 2ULL, 0xFFFFULL, 0x10000ULL,
        0x7FFFFFFFULL, 0x80000000ULL, 0xFFFFFFFFULL, 0x100000000ULL,
        0x7FFFFFFFFFFFFFFFULL, 0x8000000000000000ULL,
        0xFFFFFFFFFFFFFFFEULL, 0xFFFFFFFFFFFFFFFFULL,
        4294967296ULL + 100ULL
    };
    if (rng.NextBool(0.30)) {
        return rng.Pick(kEdges);
    }
    if (rng.NextBool(0.5)) {
        return rng.NextRangeU64(0ULL, static_cast<uint64_t>(size + 1u) * 4096ULL);
    }
    return rng.NextU64();
}

inline double BiasedDouble(Rng& rng, bool allowNonFinite = true) noexcept {
    static constexpr std::array<double, 13> kFiniteEdges = {
        0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 90.0, 180.0, 360.0, -360.0, 720.0,
        120.6, 1e15
    };
    if (allowNonFinite && rng.NextBool(0.15)) {
        const int kind = rng.NextRangeInt(0, 3);
        if (kind == 0) return std::numeric_limits<double>::quiet_NaN();
        if (kind == 1) return std::numeric_limits<double>::infinity();
        if (kind == 2) return -std::numeric_limits<double>::infinity();
        return std::numeric_limits<double>::denorm_min();
    }
    if (rng.NextBool(0.35)) {
        return rng.Pick(kFiniteEdges);
    }
    return (rng.NextDouble01() * 2.0 - 1.0) * 10000.0;
}

inline float BiasedFloat(Rng& rng, bool allowNonFinite = true) noexcept {
    return static_cast<float>(BiasedDouble(rng, allowNonFinite));
}

inline std::string AsciiString(Rng& rng, size_t maxLen, bool printableOnly = true) {
    const size_t len = rng.NextRangeSize(0u, maxLen);
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        if (printableOnly) {
            out.push_back(static_cast<char>(rng.NextRangeInt(32, 126)));
        } else {
            out.push_back(static_cast<char>(rng.NextRangeInt(1, 126)));
        }
    }
    return out;
}

inline std::string IdentString(Rng& rng, size_t minLen = 1u, size_t maxLen = 24u) {
    static constexpr char kAlpha[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
    const size_t len = rng.NextRangeSize(minLen, std::max(minLen, maxLen));
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        const size_t hi = (i == 0) ? 51u : (sizeof(kAlpha) - 2u);
        out.push_back(kAlpha[rng.NextRangeSize(0u, hi)]);
    }
    return out;
}

inline std::vector<uint8_t> Bytes(Rng& rng, size_t minLen, size_t maxLen) {
    const size_t len = rng.NextRangeSize(minLen, std::max(minLen, maxLen));
    std::vector<uint8_t> out(len);
    if (len == 0) return out;
    const int mode = rng.NextRangeInt(0, 3);
    if (mode == 0) {
        // High compressibility (repeated runs)
        size_t pos = 0;
        while (pos < len) {
            const uint8_t b = static_cast<uint8_t>(rng.NextRangeInt(0, 255));
            const size_t run = std::min(len - pos, rng.NextRangeSize(1u, 32u));
            std::memset(out.data() + pos, b, run);
            pos += run;
        }
    } else if (mode == 1) {
        // Uniform random
        for (size_t i = 0; i < len; ++i) {
            out[i] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
        }
    } else if (mode == 2) {
        // ASCII text with occasional NUL
        for (size_t i = 0; i < len; ++i) {
            out[i] = rng.NextBool(0.05) ? 0u : static_cast<uint8_t>(rng.NextRangeInt(32, 126));
        }
    } else {
        // Boundary pattern: zeros with sparse mutations
        std::fill(out.begin(), out.end(), static_cast<uint8_t>(0u));
        const size_t edits = rng.NextRangeSize(0u, std::min<size_t>(len, 16u));
        for (size_t i = 0; i < edits; ++i) {
            out[rng.NextRangeSize(0u, len - 1u)] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
        }
    }
    return out;
}

inline std::vector<uint8_t> MutateBytes(Rng& rng, const std::vector<uint8_t>& seed) {
    std::vector<uint8_t> out = seed;
    const int op = rng.NextRangeInt(0, 5);
    if (op == 0 && !out.empty()) {
        // Flip 1..4 bits
        const size_t flips = rng.NextRangeSize(1u, 4u);
        for (size_t i = 0; i < flips; ++i) {
            const size_t idx = rng.NextRangeSize(0u, out.size() - 1u);
            out[idx] ^= static_cast<uint8_t>(1u << rng.NextRangeInt(0, 7));
        }
    } else if (op == 1 && !out.empty()) {
        // Truncate
        out.resize(rng.NextRangeSize(0u, out.size() - 1u));
    } else if (op == 2) {
        // Append trailing garbage
        const size_t extra = rng.NextRangeSize(1u, 32u);
        for (size_t i = 0; i < extra; ++i) {
            out.push_back(static_cast<uint8_t>(rng.NextU32() & 0xFFu));
        }
    } else if (op == 3 && out.size() >= 4u) {
        // Splice biased u32 at random offset
        const size_t off = rng.NextRangeSize(0u, out.size() - 4u);
        const uint32_t v = BiasedU32(rng, 100u);
        std::memcpy(out.data() + off, &v, sizeof(v));
    } else if (op == 4 && !out.empty()) {
        // Zero a slice
        const size_t pos = rng.NextRangeSize(0u, out.size() - 1u);
        const size_t cnt = std::min(out.size() - pos, rng.NextRangeSize(1u, 16u));
        std::memset(out.data() + pos, 0, cnt);
    } else {
        out = Bytes(rng, 0u, 64u);
    }
    return out;
}

inline std::wstring AdversarialPathW(Rng& rng) {
    static const std::vector<std::wstring> kPool = {
        L"",
        L"C:\\",
        L"C:",
        L"c:\\War3\\",
        L"C:\\War3\\\\\\",
        L"C:/War3/Maps/",
        L"\\\\?\\C:\\War3",
        L"\\\\?\\C:\\War3\\",
        L"\\\\?\\C:",
        L"\\\\?\\UNC\\server\\share\\War3",
        L"\\\\server\\share\\War3\\",
        L"\\\\.\\pipe\\war3_test",
        L"\\Maps\\foo.w3x",
        L"C:\\\x9B54\x7378\x722D\x9738III\\Frozen Throne",
        L"C:\\WAR3\\DZ_W3_~1.INI",
        L"C:\\War3\\Maps\\a..b.w3x",
        L"C:\\War3\\..\\Evil\\x.dll",
        L"C:\\War3\\foo.txt:evil",
        L"C:\\War3\\CON",
        L"C:\\War3\\NUL.ttf",
        L"C:\\War3\\COM1.ini",
        L"D:\\Game\\Sub\\Folder\\With Spaces\\TrailingSlash\\"
    };
    if (rng.NextBool(0.60)) {
        return rng.Pick(kPool);
    }
    const wchar_t drive = static_cast<wchar_t>((rng.NextBool() ? L'C' : L'd') + rng.NextRangeInt(0, 3));
    std::wstring path;
    if (rng.NextBool(0.30)) {
        path += L"\\\\?\\";
    }
    path.push_back(drive);
    path += L":";
    const size_t segs = rng.NextRangeSize(0u, 4u);
    for (size_t i = 0; i < segs; ++i) {
        path.push_back(rng.NextBool(0.25) ? L'/' : L'\\');
        const std::string seg = IdentString(rng, 1u, 10u);
        for (char c : seg) path.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
        if (rng.NextBool(0.20)) {
            path += L"\x9B54\x7378";
        }
    }
    const size_t trailing = rng.NextRangeSize(0u, 3u);
    for (size_t i = 0; i < trailing; ++i) {
        path.push_back(rng.NextBool(0.3) ? L'/' : L'\\');
    }
    return path;
}

inline std::string HotkeyExpr(Rng& rng) {
    static const std::vector<std::string> kValidPool = {
        "Q", "W", "E", "R", "A", "S", "D", "F", "1", "2", "0",
        "F1", "F5", "F6", "F7", "F9", "F10", "F11", "F12",
        "Ctrl+Q", "Alt+Q", "Shift+F1", "Ctrl+Shift+F9", "Ctrl+Alt+F12",
        "Numpad0", "Numpad7", "Space", "Tab", "Home", "End", "Delete",
        "Enter", "Plus", "Minus", "NumPlus", "NumMinus", "Esc",
        "Alt+Enter", "Shift+Plus", "Ctrl+Minus", "LButton", "XButton1"
    };
    static const std::vector<std::string> kInvalidPool = {
        "", "   ", "F0", "F00", "F01", "F09", "F13", "F+1", "F-1",
        "Ctrl+Ctrl+F1", "Alt+Alt+Q", "Shift+Shift+A",
        "F1+Ctrl", "Q+Alt", "Ctrl+", "+A", "Win+F7", "LWin+Q", "Windows+F1",
        "Ctrl+Ctrl", "Shift+Alt", "Numpad10", "InvalidKeyName",
        "\xE9\x8D\xB5", "Ctrl+Shift+Alt+Ctrl+Q"
    };
    if (rng.NextBool(0.55)) {
        return rng.Pick(kValidPool);
    }
    if (rng.NextBool(0.80)) {
        return rng.Pick(kInvalidPool);
    }
    // Synthesize random modifier + key combinations
    std::string expr;
    static const std::array<const char*, 5> kMods = { "Ctrl+", "Alt+", "Shift+", "Win+", "ctrl+" };
    const size_t mc = rng.NextRangeSize(0u, 3u);
    for (size_t i = 0; i < mc; ++i) {
        expr += rng.Pick(kMods);
    }
    expr += rng.NextBool(0.5) ? rng.Pick(kValidPool) : rng.Pick(kInvalidPool);
    return expr;
}

inline std::string PlayerNameUtf8(Rng& rng) {
    static const std::vector<std::string> kPool = {
        "",
        "   ",
        "\t\r\n",
        u8"填入ID",
        u8"  填入ID  ",
        u8"請輸入玩家名稱",
        u8"本地玩家",
        u8"局域网玩家",
        u8"本地玩家1",
        "Local Player",
        "local player",
        "LOCAL_PLAYER",
        "WorldEdit",
        "?",
        "???",
        "Why??",
        "Player_01",
        u8"暗夜精靈惡魔獵手伊利丹怒風超長測試名稱",
        u8"魔獸玩家123",
        std::string("\xFF\xFE\x80", 3), // Invalid UTF-8
        "|cFFFFCC00GoldHero|r"
    };
    if (rng.NextBool(0.65)) {
        return rng.Pick(kPool);
    }
    std::string s = IdentString(rng, 1u, 36u);
    if (rng.NextBool(0.35)) {
        s = u8"玩家_" + s + u8"_測試";
    }
    if (rng.NextBool(0.20)) {
        s = "  " + s + "  ";
    }
    return s;
}

inline uint32_t Rawcode32(Rng& rng) noexcept {
    static constexpr std::array<uint32_t, 10> kPool = {
        0u, 0xFFFFFFFFu, 0x68666F6Fu /*hfoo*/, 0x41303030u /*A000*/,
        0x4870616Cu /*Hpal*/, 0x456D6F6Fu /*Emoo*/, 0x61303031u /*a001*/,
        0x00000001u, 0x80000000u, 0x7F7F7F7Fu
    };
    if (rng.NextBool(0.35)) {
        return rng.Pick(kPool);
    }
    if (rng.NextBool(0.65)) {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const uint8_t ch = static_cast<uint8_t>(rng.NextRangeInt(33, 125));
            v = (v << 8) | ch;
        }
        return v;
    }
    return rng.NextU32();
}

} // namespace Gen

// ============================================================================
// 3. Automatic Counterexample Shrinkers (Integer / Double / ddmin / String / Bytes)
// ============================================================================

namespace Shrink {

struct ShrinkStats {
    size_t attempts = 0;
    size_t accepted = 0;
};

// Shrinks an integer value monotonically toward `target` (default 0) while `fails(candidate)` stays true.
template <typename FailsFn>
inline int64_t ShrinkI64(int64_t value, int64_t target, FailsFn&& fails, size_t maxSteps, ShrinkStats& stats) {
    int64_t best = value;
    if (best == target) return best;
    if (stats.attempts < maxSteps) {
        ++stats.attempts;
        if (fails(target)) {
            ++stats.accepted;
            return target;
        }
    }
    int64_t lo = target;
    int64_t hi = best;
    while (stats.attempts < maxSteps) {
        const int64_t diff = (hi >= lo) ? (hi - lo) : (lo - hi);
        if (diff <= 1) break;
        const int64_t mid = lo + (hi - lo) / 2;
        if (mid == hi || mid == lo) break;
        ++stats.attempts;
        if (fails(mid)) {
            ++stats.accepted;
            best = mid;
            hi = mid;
        } else {
            lo = mid;
        }
    }
    return best;
}

template <typename FailsFn>
inline uint64_t ShrinkU64(uint64_t value, FailsFn&& fails, size_t maxSteps, ShrinkStats& stats) {
    uint64_t best = value;
    if (best == 0ULL) return 0ULL;
    if (stats.attempts < maxSteps) {
        ++stats.attempts;
        if (fails(0ULL)) {
            ++stats.accepted;
            return 0ULL;
        }
    }
    uint64_t lo = 0ULL;
    uint64_t hi = best;
    while (stats.attempts < maxSteps && (hi - lo) > 1ULL) {
        const uint64_t mid = lo + (hi - lo) / 2ULL;
        ++stats.attempts;
        if (fails(mid)) {
            ++stats.accepted;
            best = mid;
            hi = mid;
        } else {
            lo = mid;
        }
    }
    return best;
}

// Delta Debugging (ddmin) for vectors (command lists, byte buffers, arrays).
template <typename T, typename FailsFn>
inline std::vector<T> ShrinkVectorDdmin(
    std::vector<T> best,
    FailsFn&& fails,
    size_t maxSteps,
    ShrinkStats& stats,
    size_t minLen = 0u) {
    if (best.size() <= minLen) return best;
    if (minLen == 0u && !best.empty() && stats.attempts < maxSteps) {
        std::vector<T> empty;
        ++stats.attempts;
        if (fails(empty)) {
            ++stats.accepted;
            return empty;
        }
    }
    size_t granularity = 2u;
    while (best.size() > std::max<size_t>(1u, minLen) && stats.attempts < maxSteps) {
        const size_t n = best.size();
        const size_t chunkSize = (n + granularity - 1u) / granularity;
        bool reduced = false;

        // 1. Try keeping a single chunk (rapid drop from large counterexamples)
        if (granularity > 1u) {
            for (size_t i = 0; i < n && stats.attempts < maxSteps; i += chunkSize) {
                const size_t end = std::min(n, i + chunkSize);
                if (end - i < minLen || end - i == n) continue;
                std::vector<T> cand(best.begin() + static_cast<ptrdiff_t>(i),
                                    best.begin() + static_cast<ptrdiff_t>(end));
                ++stats.attempts;
                if (fails(cand)) {
                    ++stats.accepted;
                    best = std::move(cand);
                    granularity = 2u;
                    reduced = true;
                    break;
                }
            }
        }
        if (reduced) continue;

        // 2. Try removing one chunk (complement)
        for (size_t i = 0; i < n && stats.attempts < maxSteps; i += chunkSize) {
            const size_t end = std::min(n, i + chunkSize);
            if (n - (end - i) < minLen) continue;
            std::vector<T> cand;
            cand.reserve(n - (end - i));
            cand.insert(cand.end(), best.begin(), best.begin() + static_cast<ptrdiff_t>(i));
            cand.insert(cand.end(), best.begin() + static_cast<ptrdiff_t>(end), best.end());
            ++stats.attempts;
            if (fails(cand)) {
                ++stats.accepted;
                best = std::move(cand);
                granularity = std::max<size_t>(2u, granularity - 1u);
                reduced = true;
                break;
            }
        }
        if (reduced) continue;

        if (granularity >= n) {
            break;
        }
        granularity = std::min(n, granularity * 2u);
    }
    return best;
}

template <typename FailsFn>
inline std::string ShrinkString(std::string best, FailsFn&& fails, size_t maxSteps, ShrinkStats& stats) {
    std::vector<char> chars(best.begin(), best.end());
    chars = ShrinkVectorDdmin(
        std::move(chars),
        [&](const std::vector<char>& v) {
            return fails(std::string(v.begin(), v.end()));
        },
        maxSteps / 2u + 1u,
        stats,
        0u);
    best.assign(chars.begin(), chars.end());

    // Character simplification pass toward canonical minimal glyphs
    static constexpr std::array<char, 4> kTargets = { 'a', '0', ' ', '/' };
    for (size_t i = 0; i < best.size() && stats.attempts < maxSteps; ++i) {
        const char orig = best[i];
        for (char t : kTargets) {
            if (t == orig || stats.attempts >= maxSteps) continue;
            best[i] = t;
            ++stats.attempts;
            if (fails(best)) {
                ++stats.accepted;
                break;
            }
            best[i] = orig;
        }
    }
    return best;
}

template <typename FailsFn>
inline std::vector<uint8_t> ShrinkBytes(std::vector<uint8_t> best, FailsFn&& fails, size_t maxSteps, ShrinkStats& stats) {
    best = ShrinkVectorDdmin(std::move(best), fails, (maxSteps * 3u) / 4u + 1u, stats, 0u);
    for (size_t i = 0; i < best.size() && stats.attempts < maxSteps; ++i) {
        if (best[i] == 0u) continue;
        const uint8_t orig = best[i];
        best[i] = 0u;
        ++stats.attempts;
        if (fails(best)) {
            ++stats.accepted;
        } else {
            best[i] = orig;
        }
    }
    return best;
}

} // namespace Shrink

// ============================================================================
// 4. Win32 / ASan-Safe System Helpers (Repo Discovery, Temp Dir, Pages, SFZ1)
// ============================================================================

namespace Sys {

inline std::filesystem::path FindRepoRoot() {
    std::error_code ec;
    auto probe = [&](std::filesystem::path p) -> std::filesystem::path {
        for (int depth = 0; depth < 8 && !p.empty(); ++depth) {
            if (std::filesystem::exists(p / L"build.ps1", ec) &&
                std::filesystem::exists(p / L"dllloader", ec)) {
                return p;
            }
            auto parent = p.parent_path();
            if (parent == p) break;
            p = std::move(parent);
        }
        return {};
    };
    if (auto found = probe(std::filesystem::current_path(ec)); !found.empty()) {
        return found;
    }
    wchar_t exeBuf[MAX_PATH * 4]{};
    const DWORD n = ::GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(_countof(exeBuf)));
    if (n > 0 && n < _countof(exeBuf)) {
        if (auto found = probe(std::filesystem::path(std::wstring(exeBuf, n)).parent_path()); !found.empty()) {
            return found;
        }
    }
    return {};
}

class ScopedTempDir {
public:
    explicit ScopedTempDir(const wchar_t* tag = L"pbt") {
        static std::atomic<uint32_t> s_seq{ 0u };
        wchar_t tempRoot[MAX_PATH * 2]{};
        const DWORD len = ::GetTempPathW(static_cast<DWORD>(_countof(tempRoot)), tempRoot);
        if (len == 0 || len >= _countof(tempRoot)) {
            return;
        }
        const uint32_t seq = s_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;
        wchar_t leaf[128]{};
        std::swprintf(leaf, _countof(leaf), L"wc3_%ls_%lu_%lu",
                      tag ? tag : L"pbt",
                      static_cast<unsigned long>(::GetCurrentProcessId()),
                      static_cast<unsigned long>(seq));
        path_ = std::filesystem::path(tempRoot) / leaf;
        std::error_code ec;
        std::filesystem::create_directories(path_, ec);
    }

    ~ScopedTempDir() {
        Cleanup();
    }

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;

    const std::filesystem::path& Path() const noexcept { return path_; }
    bool Valid() const noexcept { return !path_.empty(); }

    void Cleanup() noexcept {
        if (path_.empty()) return;
        std::error_code ec;
        if (std::filesystem::exists(path_, ec)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(
                     path_, std::filesystem::directory_options::skip_permission_denied, ec)) {
                const DWORD attrs = ::GetFileAttributesW(entry.path().c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
                    ::SetFileAttributesW(entry.path().c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
                }
            }
            std::filesystem::remove_all(path_, ec);
        }
    }

private:
    std::filesystem::path path_;
};

// ASan-safe virtual page RAII wrappers (never touch hardcoded 0x30000000..0x4FFFFFFF shadow region!).
class ScopedVirtualPage {
public:
    ScopedVirtualPage() noexcept = default;
    ScopedVirtualPage(size_t size, DWORD allocType, DWORD protect) noexcept
        : size_(size) {
        ptr_ = ::VirtualAlloc(nullptr, size, allocType, protect);
    }
    ~ScopedVirtualPage() noexcept {
        Release();
    }
    ScopedVirtualPage(const ScopedVirtualPage&) = delete;
    ScopedVirtualPage& operator=(const ScopedVirtualPage&) = delete;

    void Release() noexcept {
        if (ptr_) {
            ::VirtualFree(ptr_, 0, MEM_RELEASE);
            ptr_ = nullptr;
            size_ = 0;
        }
    }

    void* Ptr() const noexcept { return ptr_; }
    uintptr_t Addr() const noexcept { return reinterpret_cast<uintptr_t>(ptr_); }
    size_t Size() const noexcept { return size_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    void* ptr_ = nullptr;
    size_t size_ = 0;
};

// Isolated SEH helpers (no C++ unwindable objects inside __try!).
inline bool SehProbeByte(uintptr_t addr, uint8_t& out) noexcept {
    if (addr < 0x10000u) return false;
    __try {
        out = *reinterpret_cast<const volatile uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool SehReadU32(uintptr_t addr, uint32_t& out) noexcept {
    if (addr < 0x10000u) return false;
    __try {
        out = *reinterpret_cast<const volatile uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline uint32_t Crc32Iso3309(const uint8_t* data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
        }
    }
    return ~crc;
}

// Encodes arbitrary bytes into valid RFC 1951 raw DEFLATE using stored blocks (BTYPE=00).
inline std::vector<uint8_t> EncodeRawDeflateStored(const uint8_t* data, size_t len) {
    std::vector<uint8_t> out;
    size_t pos = 0;
    do {
        const size_t chunk = std::min<size_t>(65535u, len - pos);
        const bool isFinal = (pos + chunk == len);
        out.push_back(isFinal ? 0x01u : 0x00u);
        const uint16_t ulen = static_cast<uint16_t>(chunk);
        const uint16_t nlen = static_cast<uint16_t>(~ulen);
        out.push_back(static_cast<uint8_t>(ulen & 0xFFu));
        out.push_back(static_cast<uint8_t>((ulen >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>(nlen & 0xFFu));
        out.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFFu));
        if (chunk > 0) {
            out.insert(out.end(), data + pos, data + pos + chunk);
        }
        pos += chunk;
    } while (pos < len);
    return out;
}

// Wraps arbitrary payload in SFZ1 format: "SFZ1" + uint32 rawSize + uint32 crc32 + rawDeflate.
inline std::vector<uint8_t> BuildSfz1Payload(const std::vector<uint8_t>& raw) {
    const std::vector<uint8_t> deflated = EncodeRawDeflateStored(raw.data(), raw.size());
    std::vector<uint8_t> out;
    out.reserve(12u + deflated.size());
    out.push_back('S');
    out.push_back('F');
    out.push_back('Z');
    out.push_back('1');
    const uint32_t rawSize = static_cast<uint32_t>(raw.size());
    const uint32_t crc = Crc32Iso3309(raw.data(), raw.size());
    const uint8_t* pSize = reinterpret_cast<const uint8_t*>(&rawSize);
    const uint8_t* pCrc = reinterpret_cast<const uint8_t*>(&crc);
    out.insert(out.end(), pSize, pSize + 4);
    out.insert(out.end(), pCrc, pCrc + 4);
    out.insert(out.end(), deflated.begin(), deflated.end());
    return out;
}

inline std::string EscapeJsonString(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8u);
    for (unsigned char c : sv) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20u) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

inline std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

} // namespace Sys

// ============================================================================
// 5. State-Machine Model Testing Engine + Property Runner + CLI Options
// ============================================================================

struct Options {
    uint64_t seed = kDefaultSeed;
    size_t cases = kDefaultCases;
    size_t maxShrinks = kDefaultMaxShrinks;
    std::string filter;
    std::string reproProp;
    bool hasReproCase = false;
    size_t reproCaseIndex = 0u;
    std::string exportXbPath;
    std::string verifyXbPath;
    bool verbose = false;
};

inline bool TryParseU64(const char* text, uint64_t& out) noexcept {
    if (!text || !*text) return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long long val = std::strtoull(text, &end, 0);
    if (errno != 0 || end == text || (end && *end != '\0')) return false;
    out = static_cast<uint64_t>(val);
    return true;
}

inline Options ParseOptions(int argc, char** argv) {
    Options opt;
    char envBuf[128]{};
    if (::GetEnvironmentVariableA("WC3_PBT_SEED", envBuf, sizeof(envBuf)) > 0) {
        uint64_t envSeed = 0;
        if (TryParseU64(envBuf, envSeed)) opt.seed = envSeed;
    }
    if (::GetEnvironmentVariableA("WC3_PBT_ITERATIONS", envBuf, sizeof(envBuf)) > 0 ||
        ::GetEnvironmentVariableA("WC3_PBT_CASES", envBuf, sizeof(envBuf)) > 0) {
        uint64_t envCases = 0;
        if (TryParseU64(envBuf, envCases) && envCases > 0 && envCases <= 100000ULL) {
            opt.cases = static_cast<size_t>(envCases);
        }
    }
    if (::GetEnvironmentVariableA("WC3_PBT_MAX_SHRINKS", envBuf, sizeof(envBuf)) > 0) {
        uint64_t envShrinks = 0;
        if (TryParseU64(envBuf, envShrinks)) opt.maxShrinks = static_cast<size_t>(envShrinks);
    }
    char strEnvBuf[1024]{};
    if (::GetEnvironmentVariableA("WC3_PBT_FILTER", strEnvBuf, sizeof(strEnvBuf)) > 0) {
        opt.filter = strEnvBuf;
    }
    if (::GetEnvironmentVariableA("WC3_PBT_EXPORT_XB", strEnvBuf, sizeof(strEnvBuf)) > 0) {
        opt.exportXbPath = strEnvBuf;
    }
    if (::GetEnvironmentVariableA("WC3_PBT_VERIFY_XB", strEnvBuf, sizeof(strEnvBuf)) > 0) {
        opt.verifyXbPath = strEnvBuf;
    }

    auto readValue = [&](int& i, const char* prefix) -> const char* {
        const size_t plen = std::strlen(prefix);
        if (std::strncmp(argv[i], prefix, plen) == 0 && argv[i][plen] == '=') {
            return argv[i] + plen + 1u;
        }
        if (std::strcmp(argv[i], prefix) == 0 && i + 1 < argc) {
            return argv[++i];
        }
        return nullptr;
    };

    for (int i = 1; i < argc; ++i) {
        if (const char* v = readValue(i, "--seed")) {
            uint64_t s = 0;
            if (TryParseU64(v, s)) opt.seed = s;
        } else if (const char* v2 = readValue(i, "--cases")) {
            uint64_t n = 0;
            if (TryParseU64(v2, n) && n > 0) opt.cases = static_cast<size_t>(n);
        } else if (const char* v3 = readValue(i, "--iterations")) {
            uint64_t n = 0;
            if (TryParseU64(v3, n) && n > 0) opt.cases = static_cast<size_t>(n);
        } else if (const char* v4 = readValue(i, "--max-shrinks")) {
            uint64_t n = 0;
            if (TryParseU64(v4, n)) opt.maxShrinks = static_cast<size_t>(n);
        } else if (const char* v5 = readValue(i, "--filter")) {
            opt.filter = v5;
        } else if (const char* v6 = readValue(i, "--export-xb")) {
            opt.exportXbPath = v6;
        } else if (const char* v7 = readValue(i, "--pbt-xb")) {
            opt.verifyXbPath = v7;
        } else if (const char* v7b = readValue(i, "--verify-xb")) {
            opt.verifyXbPath = v7b;
        } else if (const char* v8 = readValue(i, "--cross-boundary")) {
            opt.verifyXbPath = v8;
        } else if (const char* v9 = readValue(i, "--repro")) {
            // Format: PROP-CPP-001:0x5743...:17
            const std::string spec(v9);
            const size_t c1 = spec.find(':');
            const size_t c2 = (c1 != std::string::npos) ? spec.find(':', c1 + 1u) : std::string::npos;
            if (c1 != std::string::npos && c2 != std::string::npos) {
                opt.reproProp = spec.substr(0u, c1);
                opt.filter = opt.reproProp;
                uint64_t s = 0, idx = 0;
                if (TryParseU64(spec.substr(c1 + 1u, c2 - c1 - 1u).c_str(), s)) opt.seed = s;
                if (TryParseU64(spec.substr(c2 + 1u).c_str(), idx)) {
                    opt.hasReproCase = true;
                    opt.reproCaseIndex = static_cast<size_t>(idx);
                }
            }
        } else if (std::strcmp(argv[i], "--verbose") == 0) {
            opt.verbose = true;
        }
    }
    return opt;
}

template <typename Model, typename Sut, typename Cmd>
struct StateMachineSpec {
    std::function<Model()> initModel;
    std::function<Sut()> initSut;
    std::function<Cmd(Rng&, const Model&, size_t)> genCmd;
    std::function<bool(const Model&, const Cmd&)> precondition;
    std::function<bool(Model&, Sut&, const Cmd&, std::string&)> applyAndCheck;
    std::function<bool(const Model&, const Sut&, std::string&)> invariant;
    std::function<std::string(const Cmd&)> formatCmd;
    size_t minSteps = 4u;
    size_t maxSteps = 40u;
};

class Runner {
public:
    explicit Runner(Options opts) : opts_(std::move(opts)) {}

    const Options& GetOptions() const noexcept { return opts_; }
    size_t Passed() const noexcept { return passed_; }
    size_t Failed() const noexcept { return failed_; }
    size_t Skipped() const noexcept { return skipped_; }

    bool MatchesFilter(std::string_view propId, std::string_view title) const {
        if (opts_.filter.empty()) return true;
        return propId.find(opts_.filter) != std::string_view::npos ||
               title.find(opts_.filter) != std::string_view::npos;
    }

    size_t EffectiveCases(size_t customMax = 0u) const noexcept {
        if (customMax == 0u) return opts_.cases;
        return std::min(opts_.cases, customMax);
    }

    // Generic ForAll<T> property with automatic shrinking on first counterexample.
    template <typename T, typename GenFn, typename ShrinkFn, typename FormatFn, typename CheckFn>
    bool ForAll(
        std::string_view propId,
        std::string_view title,
        GenFn&& genFn,
        ShrinkFn&& shrinkFn,
        FormatFn&& formatFn,
        CheckFn&& checkFn,
        size_t casesOverride = 0u) {
        if (!MatchesFilter(propId, title)) {
            ++skipped_;
            return true;
        }
        const size_t totalCases = EffectiveCases(casesOverride);
        const uint64_t propSeed = DerivePropertySeed(opts_.seed, propId);
        Rng rng(propSeed);

        for (size_t c = 0; c < totalCases; ++c) {
            T input = genFn(rng, c);
            if (opts_.hasReproCase && c != opts_.reproCaseIndex) {
                continue;
            }
            std::string reason;
            bool ok = false;
            try {
                ok = checkFn(input, reason);
            } catch (const std::exception& ex) {
                ok = false;
                reason = std::string("unexpected exception: ") + ex.what();
            } catch (...) {
                ok = false;
                reason = "unexpected non-std exception";
            }
            if (!ok) {
                Shrink::ShrinkStats stats{};
                std::string minReason = reason;
                T minimal = shrinkFn(
                    std::move(input),
                    [&](const T& cand) -> bool {
                        std::string r;
                        bool pass = false;
                        try {
                            pass = checkFn(cand, r);
                        } catch (const std::exception& ex) {
                            pass = false;
                            r = std::string("unexpected exception: ") + ex.what();
                        } catch (...) {
                            pass = false;
                            r = "unexpected non-std exception";
                        }
                        if (!pass) {
                            minReason = std::move(r);
                            return true; // still fails
                        }
                        return false;
                    },
                    opts_.maxShrinks,
                    stats);
                PrintFail(propId, title, c, stats.accepted, minReason, formatFn(minimal));
                ++failed_;
                return false;
            }
        }
        PrintPass(propId, title, totalCases);
        ++passed_;
        return true;
    }

    // State-machine property runner with automatic ddmin command-sequence shrinking.
    template <typename Model, typename Sut, typename Cmd>
    bool CheckStateMachine(
        std::string_view propId,
        std::string_view title,
        const StateMachineSpec<Model, Sut, Cmd>& spec,
        size_t casesOverride = 0u) {
        if (!MatchesFilter(propId, title)) {
            ++skipped_;
            return true;
        }
        const size_t totalCases = EffectiveCases(casesOverride);
        const uint64_t propSeed = DerivePropertySeed(opts_.seed, propId);
        Rng rng(propSeed);

        auto runSeq = [&](const std::vector<Cmd>& seq, std::string& outErr) -> bool {
            Model model = spec.initModel();
            Sut sut = spec.initSut();
            for (size_t step = 0; step < seq.size(); ++step) {
                const Cmd& cmd = seq[step];
                if (spec.precondition && !spec.precondition(model, cmd)) {
                    continue;
                }
                if (!spec.applyAndCheck(model, sut, cmd, outErr)) {
                    outErr = "step " + std::to_string(step) + " (" +
                             (spec.formatCmd ? spec.formatCmd(cmd) : std::string("cmd")) + "): " + outErr;
                    return false;
                }
                if (spec.invariant && !spec.invariant(model, sut, outErr)) {
                    outErr = "invariant after step " + std::to_string(step) + ": " + outErr;
                    return false;
                }
            }
            return true;
        };

        for (size_t c = 0; c < totalCases; ++c) {
            const size_t stepTarget = rng.NextRangeSize(
                spec.minSteps,
                std::min(spec.maxSteps, spec.minSteps + c / 2u + 8u));
            Model genModel = spec.initModel();
            Sut genSut = spec.initSut();
            std::vector<Cmd> trace;
            trace.reserve(stepTarget);
            std::string reason;
            bool failedNow = false;

            for (size_t s = 0; s < stepTarget; ++s) {
                Cmd cmd = spec.genCmd(rng, genModel, c);
                if (spec.precondition && !spec.precondition(genModel, cmd)) {
                    continue;
                }
                trace.push_back(cmd);
                if (opts_.hasReproCase && c != opts_.reproCaseIndex) {
                    std::string ignored;
                    spec.applyAndCheck(genModel, genSut, cmd, ignored);
                    continue;
                }
                if (!spec.applyAndCheck(genModel, genSut, cmd, reason)) {
                    reason = "step " + std::to_string(trace.size() - 1u) + ": " + reason;
                    failedNow = true;
                    break;
                }
                if (spec.invariant && !spec.invariant(genModel, genSut, reason)) {
                    reason = "invariant after step " + std::to_string(trace.size() - 1u) + ": " + reason;
                    failedNow = true;
                    break;
                }
            }

            if (failedNow) {
                Shrink::ShrinkStats stats{};
                std::string minReason = reason;
                std::vector<Cmd> shrunk = Shrink::ShrinkVectorDdmin(
                    std::move(trace),
                    [&](const std::vector<Cmd>& cand) -> bool {
                        std::string err;
                        if (!runSeq(cand, err)) {
                            minReason = std::move(err);
                            return true;
                        }
                        return false;
                    },
                    opts_.maxShrinks,
                    stats,
                    1u);

                std::ostringstream oss;
                oss << "[len=" << shrunk.size() << "] ";
                for (size_t i = 0; i < shrunk.size(); ++i) {
                    if (i > 0) oss << " -> ";
                    oss << (spec.formatCmd ? spec.formatCmd(shrunk[i]) : std::to_string(i));
                }
                PrintFail(propId, title, c, stats.accepted, minReason, oss.str());
                ++failed_;
                return false;
            }
        }
        PrintPass(propId, title, totalCases);
        ++passed_;
        return true;
    }

    // Convenience helper for custom multi-input randomized invariants.
    template <typename BodyFn>
    bool CheckRandomized(
        std::string_view propId,
        std::string_view title,
        BodyFn&& bodyFn,
        size_t casesOverride = 0u) {
        if (!MatchesFilter(propId, title)) {
            ++skipped_;
            return true;
        }
        const size_t totalCases = EffectiveCases(casesOverride);
        const uint64_t propSeed = DerivePropertySeed(opts_.seed, propId);
        Rng rng(propSeed);

        for (size_t c = 0; c < totalCases; ++c) {
            std::string reason;
            std::string inputDesc;
            bool ok = false;
            try {
                ok = bodyFn(rng, c, reason, inputDesc);
            } catch (const std::exception& ex) {
                ok = false;
                reason = std::string("unexpected exception: ") + ex.what();
            } catch (...) {
                ok = false;
                reason = "unexpected non-std exception";
            }
            if (!ok) {
                PrintFail(propId, title, c, 0u, reason, inputDesc);
                ++failed_;
                return false;
            }
        }
        PrintPass(propId, title, totalCases);
        ++passed_;
        return true;
    }

    // Framework meta-tests: deterministic PRNG golden test + Shrinker convergence self-test.
    void RunFrameworkSelfTests() {
        // PROP-META-001: SplitMix64 + Xoshiro256** determinism and independence across properties.
        if (MatchesFilter("PROP-META-001", "PRNG SplitMix64+Xoshiro256** determinism and seed derivation")) {
            Rng r1(kDefaultSeed);
            Rng r2(kDefaultSeed);
            bool eq = true;
            for (int i = 0; i < 64; ++i) {
                if (r1.NextU64() != r2.NextU64()) eq = false;
            }
            const uint64_t sA = DerivePropertySeed(kDefaultSeed, "PROP-CPP-001");
            const uint64_t sB = DerivePropertySeed(kDefaultSeed, "PROP-CPP-002");
            const uint64_t sA2 = DerivePropertySeed(kDefaultSeed, "PROP-CPP-001");
            // Verify standard SplitMix64 reference value for input 0:
            // state=0 -> +0x9E3779B97F4A7C15 -> 0xE220A8397B1DCDAF
            uint64_t sm0 = 0ULL;
            const uint64_t ref0 = SplitMix64Next(sm0);
            const bool ok = eq && (sA == sA2) && (sA != sB) && (ref0 == 0xE220A8397B1DCDAFULL);
            if (ok) {
                PrintPass("PROP-META-001", "PRNG SplitMix64+Xoshiro256** determinism and cross-language golden vector", 64u);
                ++passed_;
            } else {
                PrintFail("PROP-META-001", "PRNG determinism", 0u, 0u, "SplitMix64/Xoshiro256** mismatch", "");
                ++failed_;
            }
        }

        // PROP-META-002: Deliberately inject failing predicates to prove Shrinker converges to exact minimal counterexample.
        if (MatchesFilter("PROP-META-002", "Shrinker convergence self-verification (int, string, bytes, ddmin)")) {
            Shrink::ShrinkStats stInt{};
            const int64_t minInt = Shrink::ShrinkI64(
                987654LL, 0LL, [](int64_t v) { return v >= 42LL; }, 200u, stInt);

            Shrink::ShrinkStats stStr{};
            const std::string minStr = Shrink::ShrinkString(
                "prefix_noise_BUG_trigger_suffix_padding_1234567890",
                [](const std::string& s) { return s.find("BUG") != std::string::npos; },
                400u,
                stStr);

            Shrink::ShrinkStats stBytes{};
            std::vector<uint8_t> bigBuf(256u, 0x5Au);
            bigBuf[19] = 0xDEu;
            bigBuf[200] = 0xADu;
            const std::vector<uint8_t> minBytes = Shrink::ShrinkBytes(
                bigBuf,
                [](const std::vector<uint8_t>& b) {
                    bool hasDe = false, hasAd = false;
                    for (uint8_t x : b) {
                        if (x == 0xDEu) hasDe = true;
                        if (x == 0xADu) hasAd = true;
                    }
                    return hasDe && hasAd;
                },
                400u,
                stBytes);

            Shrink::ShrinkStats stSeq{};
            std::vector<int> cmdSeq;
            for (int i = 0; i < 60; ++i) cmdSeq.push_back(i);
            // Fails iff sequence contains 7 followed later by 41
            const std::vector<int> minSeq = Shrink::ShrinkVectorDdmin(
                cmdSeq,
                [](const std::vector<int>& seq) {
                    bool seen7 = false;
                    for (int x : seq) {
                        if (x == 7) seen7 = true;
                        else if (seen7 && x == 41) return true;
                    }
                    return false;
                },
                400u,
                stSeq,
                1u);

            const bool ok =
                (minInt == 42LL) &&
                (minStr == "BUG") &&
                (minBytes.size() == 2u) &&
                (minSeq.size() == 2u && minSeq[0] == 7 && minSeq[1] == 41);

            if (ok) {
                PrintPass("PROP-META-002", "Shrinker convergence self-verification (int->42, str->BUG, bytes->2B, ddmin->[7,41])", 4u);
                ++passed_;
            } else {
                std::ostringstream oss;
                oss << "minInt=" << minInt << " minStr=" << minStr
                    << " minBytes.size=" << minBytes.size() << " minSeq.size=" << minSeq.size();
                PrintFail("PROP-META-002", "Shrinker self-verification", 0u, 0u, "did not converge to theoretical minimum", oss.str());
                ++failed_;
            }
        }
    }

private:
    void PrintPass(std::string_view propId, std::string_view title, size_t cases) const {
        std::cout << "PASS " << propId << " " << title
                  << " (" << cases << " cases, seed=0x"
                  << std::hex << std::uppercase << opts_.seed << std::dec << ")\n";
        std::cout.flush();
    }

    void PrintFail(
        std::string_view propId,
        std::string_view title,
        size_t caseIdx,
        size_t shrinks,
        const std::string& reason,
        const std::string& minimalInput) const {
        std::cout << "FAIL " << propId << " " << title
                  << " (seed=0x" << std::hex << std::uppercase << opts_.seed << std::dec
                  << ", case=" << caseIdx << ", shrunk=" << shrinks << " steps):\n"
                  << "  reason: " << reason << "\n";
        if (!minimalInput.empty()) {
            std::cout << "  minimal_input: " << minimalInput << "\n";
        }
        std::cout << "  repro: PropertyTests.exe --repro=" << propId
                  << ":0x" << std::hex << std::uppercase << opts_.seed << std::dec
                  << ":" << caseIdx << "\n";
        std::cout.flush();
    }

    Options opts_;
    size_t passed_ = 0u;
    size_t failed_ = 0u;
    size_t skipped_ = 0u;
};

} // namespace pbt

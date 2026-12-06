#include <cstdint>
#include <cstring>

extern "C" {
#include "../../tests/native/third_party/lua53/lua.h"
#include "../../tests/native/third_party/lua53/lauxlib.h"
}

namespace {

struct MD5Context {
    uint32_t state[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u };
    uint32_t count[2] = { 0u, 0u };
    uint8_t buffer[64] = {};

    static void transform(uint32_t st[4], const uint8_t block[64]) {
        static constexpr uint32_t kSin[64] = {
            0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
            0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
            0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
            0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
            0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
            0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
            0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
            0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
        };
        static constexpr uint8_t kShift[4][4] = {
            { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 }
        };
        uint32_t x[16];
        std::memcpy(x, block, 64);
        uint32_t a = st[0], b = st[1], c = st[2], d = st[3];
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t f = 0, g = 0;
            if (i < 16)      { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) & 15; }
            else             { f = c ^ (b | ~d);       g = (7 * i) & 15; }
            const uint32_t s = kShift[i >> 4][i & 3];
            const uint32_t tmp = a + f + kSin[i] + x[g];
            a = d; d = c; c = b;
            b += (tmp << s) | (tmp >> (32 - s));
        }
        st[0] += a; st[1] += b; st[2] += c; st[3] += d;
    }

    void update(const uint8_t* input, size_t len) {
        uint32_t idx = (count[0] >> 3) & 0x3Fu;
        const uint32_t bitLen = static_cast<uint32_t>(len << 3);
        if ((count[0] += bitLen) < bitLen) count[1]++;
        count[1] += static_cast<uint32_t>(len >> 29);
        const size_t part = 64u - idx;
        size_t i = 0;
        if (len >= part) {
            std::memcpy(&buffer[idx], input, part);
            transform(state, buffer);
            for (i = part; i + 63u < len; i += 64u) transform(state, &input[i]);
            idx = 0;
        }
        std::memcpy(&buffer[idx], &input[i], len - i);
    }
};

template <bool ToHex>
static int l_md5(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    MD5Context ctx;
    ctx.update(reinterpret_cast<const uint8_t*>(s), len);
    uint8_t bits[8], digest[16];
    std::memcpy(bits, ctx.count, 8);
    static constexpr uint8_t kPad[64] = { 0x80 };
    const uint32_t idx = (ctx.count[0] >> 3) & 0x3Fu;
    ctx.update(kPad, idx < 56u ? (56u - idx) : (120u - idx));
    ctx.update(bits, 8);
    std::memcpy(digest, ctx.state, 16);
    if constexpr (!ToHex) {
        lua_pushlstring(L, reinterpret_cast<const char*>(digest), 16);
    } else {
        static constexpr char kHex[] = "0123456789abcdef";
        char hex[32];
        for (int i = 0; i < 16; ++i) {
            hex[i * 2]     = kHex[digest[i] >> 4];
            hex[i * 2 + 1] = kHex[digest[i] & 0x0F];
        }
        lua_pushlstring(L, hex, 32);
    }
    return 1;
}

static const luaL_Reg kMd5Funcs[] = {
    { "sum", l_md5<false> }, { "tohex", l_md5<true> }, { nullptr, nullptr }
};

} // namespace

extern "C" int luaopen_md5(lua_State* L) {
    luaL_checkversion(L);
    luaL_newlib(L, kMd5Funcs);
    return 1;
}

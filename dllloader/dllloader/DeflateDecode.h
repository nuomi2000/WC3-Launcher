#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace DeflateDecode {

namespace Detail {

struct Crc32Table {
    uint32_t t[8][256]{};
    constexpr Crc32Table() noexcept {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[0][i] = c;
        }
        for (int s = 1; s < 8; ++s) {
            for (uint32_t i = 0; i < 256; ++i) {
                const uint32_t prev = t[s - 1][i];
                t[s][i] = t[0][prev & 0xFFu] ^ (prev >> 8);
            }
        }
    }
};

inline constexpr Crc32Table kCrcTable{};

struct HuffTable {
    uint16_t counts[16]{};
    uint16_t symbols[288]{};
    uint16_t fast[1024]{}; // (len << 12) | sym for code lengths 1..10, 0 otherwise
};

inline uint16_t ReverseBits(uint16_t code, int len) noexcept {
    uint16_t rev = 0;
    for (int i = 0; i < len; ++i) {
        rev = static_cast<uint16_t>((rev << 1) | (code & 1u));
        code >>= 1;
    }
    return rev;
}

inline bool BuildHuffTable(HuffTable& out, const uint8_t* lengths, int numSyms) noexcept {
    std::memset(&out, 0, sizeof(out));
    if (numSyms <= 0 || numSyms > 288) return false;

    for (int i = 0; i < numSyms; ++i) {
        uint8_t l = lengths[i];
        if (l > 15) return false;
        ++out.counts[l];
    }
    if (out.counts[0] == static_cast<uint16_t>(numSyms)) {
        return true; // Empty tree (valid for unused distance alphabet)
    }

    int left = 1;
    for (int len = 1; len <= 15; ++len) {
        left <<= 1;
        left -= out.counts[len];
        if (left < 0) return false; // Oversubscribed
    }

    uint16_t offs[16]{};
    uint16_t nextCode[16]{};
    offs[1] = 0;
    uint16_t code = 0;
    for (int len = 1; len <= 15; ++len) {
        if (len < 15) {
            offs[len + 1] = static_cast<uint16_t>(offs[len] + out.counts[len]);
        }
        code = static_cast<uint16_t>((code + out.counts[len - 1]) << 1);
        nextCode[len] = code;
    }

    for (int sym = 0; sym < numSyms; ++sym) {
        uint8_t len = lengths[sym];
        if (len == 0) continue;
        out.symbols[offs[len]++] = static_cast<uint16_t>(sym);
        uint16_t c = nextCode[len]++;
        if (len <= 10) {
            uint16_t rev = ReverseBits(c, len);
            uint16_t entry = static_cast<uint16_t>((static_cast<uint16_t>(len) << 12) | static_cast<uint16_t>(sym));
            uint16_t step = static_cast<uint16_t>(1u << len);
            for (uint16_t idx = rev; idx < 1024u; idx = static_cast<uint16_t>(idx + step)) {
                out.fast[idx] = entry;
            }
        }
    }
    return true;
}

inline void BuildFixedTables(HuffTable& litLen, HuffTable& dist) noexcept {
    uint8_t llLengths[288]{};
    for (int i = 0; i <= 143; ++i) llLengths[i] = 8;
    for (int i = 144; i <= 255; ++i) llLengths[i] = 9;
    for (int i = 256; i <= 279; ++i) llLengths[i] = 7;
    for (int i = 280; i <= 287; ++i) llLengths[i] = 8;
    BuildHuffTable(litLen, llLengths, 288);

    uint8_t dLengths[32]{};
    for (int i = 0; i < 32; ++i) dLengths[i] = 5;
    BuildHuffTable(dist, dLengths, 32);
}

struct BitReader {
    const uint8_t* src = nullptr;
    size_t srcLen = 0;
    size_t srcPos = 0;
    uint64_t bitBuf = 0;
    int bitCount = 0;

    inline void Refill() noexcept {
        if (bitCount <= 32 && srcPos + 4 <= srcLen) {
            uint32_t chunk = 0;
            std::memcpy(&chunk, src + srcPos, 4);
            bitBuf |= static_cast<uint64_t>(chunk) << bitCount;
            srcPos += 4;
            bitCount += 32;
        }
        while (bitCount <= 56 && srcPos < srcLen) {
            bitBuf |= static_cast<uint64_t>(src[srcPos++]) << bitCount;
            bitCount += 8;
        }
    }

    inline bool Ensure(int n) noexcept {
        if (bitCount < n) Refill();
        return bitCount >= n;
    }

    inline uint32_t Read(int n) noexcept {
        if (n == 0) return 0;
        uint32_t val = static_cast<uint32_t>(bitBuf & ((1ULL << n) - 1ULL));
        bitBuf >>= n;
        bitCount -= n;
        return val;
    }

    inline void AlignToByte() noexcept {
        int rem = bitCount & 7;
        if (rem != 0) {
            bitBuf >>= rem;
            bitCount -= rem;
        }
        size_t bufferedBytes = static_cast<size_t>(bitCount >> 3);
        if (bufferedBytes <= srcPos) {
            srcPos -= bufferedBytes;
        }
        bitBuf = 0;
        bitCount = 0;
    }

    inline int Decode(const HuffTable& t) noexcept {
        if (bitCount < 15) Refill();
        uint16_t fastEntry = t.fast[bitBuf & 0x3FFu];
        if (fastEntry != 0) {
            int len = static_cast<int>(fastEntry >> 12);
            if (len <= bitCount) {
                bitBuf >>= len;
                bitCount -= len;
                return static_cast<int>(fastEntry & 0xFFFu);
            }
        }
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= 15; ++len) {
            if (len > bitCount) return -1;
            code |= static_cast<int>((bitBuf >> (len - 1)) & 1u);
            int count = t.counts[len];
            if (code - count < first) {
                bitBuf >>= len;
                bitCount -= len;
                return static_cast<int>(t.symbols[index + (code - first)]);
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

} // namespace Detail

inline uint32_t Crc32Update(uint32_t crc, const uint8_t* data, size_t len) noexcept {
    if (!data || len == 0) return crc;
    const auto& tbl = Detail::kCrcTable.t;
    size_t i = 0;
    while (i + 8 <= len) {
        uint32_t lo = 0, hi = 0;
        std::memcpy(&lo, data + i, 4);
        std::memcpy(&hi, data + i + 4, 4);
        lo ^= crc;
        crc = tbl[7][lo & 0xFFu] ^
              tbl[6][(lo >> 8) & 0xFFu] ^
              tbl[5][(lo >> 16) & 0xFFu] ^
              tbl[4][lo >> 24] ^
              tbl[3][hi & 0xFFu] ^
              tbl[2][(hi >> 8) & 0xFFu] ^
              tbl[1][(hi >> 16) & 0xFFu] ^
              tbl[0][hi >> 24];
        i += 8;
    }
    while (i < len) {
        crc = tbl[0][(crc ^ data[i++]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

inline uint32_t Crc32(const uint8_t* data, size_t len) noexcept {
    return Crc32Update(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}

inline bool InflateRaw(
    const uint8_t* src,
    size_t srcLen,
    uint8_t* dst,
    size_t dstCap,
    size_t* outSize = nullptr,
    bool allowSyncFlush = false) noexcept {
    if (!src && srcLen > 0) return false;
    if (!dst && dstCap > 0) return false;

    static constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    static constexpr uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    Detail::BitReader br{ src, srcLen, 0, 0, 0 };
    size_t outPos = 0;

    Detail::HuffTable litLenTable{};
    Detail::HuffTable distTable{};
    Detail::HuffTable codeLenTable{};

    for (;;) {
        if (allowSyncFlush && outPos == dstCap) {
            if (outSize) *outSize = outPos;
            return true;
        }
        if (!br.Ensure(3)) {
            if (allowSyncFlush) {
                if (outSize) *outSize = outPos;
                return true;
            }
            return false;
        }
        const uint32_t bfinal = br.Read(1);
        const uint32_t btype = br.Read(2);
        if (btype == 3u) return false;

        if (btype == 0u) {
            br.AlignToByte();
            if (srcLen - br.srcPos < 4u) {
                if (allowSyncFlush && srcLen == br.srcPos) {
                    if (outSize) *outSize = outPos;
                    return true;
                }
                return false;
            }
            const uint16_t len = static_cast<uint16_t>(src[br.srcPos] | (static_cast<uint16_t>(src[br.srcPos + 1]) << 8));
            const uint16_t nlen = static_cast<uint16_t>(src[br.srcPos + 2] | (static_cast<uint16_t>(src[br.srcPos + 3]) << 8));
            br.srcPos += 4;
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) return false;
            if (srcLen - br.srcPos < len) return false;
            if (dstCap - outPos < len) {
                if (allowSyncFlush) {
                    const size_t avail = dstCap - outPos;
                    if (avail > 0) std::memcpy(dst + outPos, src + br.srcPos, avail);
                    outPos += avail;
                    if (outSize) *outSize = outPos;
                    return true;
                }
                return false;
            }
            if (len > 0) {
                std::memcpy(dst + outPos, src + br.srcPos, len);
                br.srcPos += len;
                outPos += len;
            }
        } else {
            if (btype == 1u) {
                Detail::BuildFixedTables(litLenTable, distTable);
            } else {
                if (!br.Ensure(14)) return false;
                const int hlit = static_cast<int>(br.Read(5)) + 257;
                const int hdist = static_cast<int>(br.Read(5)) + 1;
                const int hclen = static_cast<int>(br.Read(4)) + 4;
                if (hlit > 286 || hdist > 30) return false;

                uint8_t clLengths[19]{};
                for (int i = 0; i < hclen; ++i) {
                    if (!br.Ensure(3)) return false;
                    clLengths[kCodeLenOrder[i]] = static_cast<uint8_t>(br.Read(3));
                }
                if (!Detail::BuildHuffTable(codeLenTable, clLengths, 19)) return false;

                uint8_t allLengths[320]{};
                const int totalCodes = hlit + hdist;
                int idx = 0;
                while (idx < totalCodes) {
                    int sym = br.Decode(codeLenTable);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        allLengths[idx++] = static_cast<uint8_t>(sym);
                    } else {
                        uint8_t repeatVal = 0;
                        int repeatCount = 0;
                        if (sym == 16) {
                            if (idx == 0 || !br.Ensure(2)) return false;
                            repeatVal = allLengths[idx - 1];
                            repeatCount = 3 + static_cast<int>(br.Read(2));
                        } else if (sym == 17) {
                            if (!br.Ensure(3)) return false;
                            repeatCount = 3 + static_cast<int>(br.Read(3));
                        } else if (sym == 18) {
                            if (!br.Ensure(7)) return false;
                            repeatCount = 11 + static_cast<int>(br.Read(7));
                        } else {
                            return false;
                        }
                        if (idx + repeatCount > totalCodes) return false;
                        for (int r = 0; r < repeatCount; ++r) {
                            allLengths[idx++] = repeatVal;
                        }
                    }
                }
                if (allLengths[256] == 0) return false; // Must have end-of-block symbol
                if (!Detail::BuildHuffTable(litLenTable, allLengths, hlit)) return false;
                if (!Detail::BuildHuffTable(distTable, allLengths + hlit, hdist)) return false;
            }

            for (;;) {
                int sym = br.Decode(litLenTable);
                if (sym < 0) {
                    if (allowSyncFlush && br.srcPos == srcLen) {
                        if (outSize) *outSize = outPos;
                        return true;
                    }
                    return false;
                }
                if (sym < 256) {
                    if (outPos >= dstCap) {
                        if (allowSyncFlush) {
                            if (outSize) *outSize = outPos;
                            return true;
                        }
                        return false;
                    }
                    dst[outPos++] = static_cast<uint8_t>(sym);
                } else if (sym == 256) {
                    break;
                } else {
                    const int lenIdx = sym - 257;
                    if (lenIdx >= 29) return false;
                    const int lext = kLenExtra[lenIdx];
                    if (lext > 0 && !br.Ensure(lext)) return false;
                    size_t matchLen = static_cast<size_t>(kLenBase[lenIdx]) + br.Read(lext);

                    const int dsym = br.Decode(distTable);
                    if (dsym < 0 || dsym >= 30) return false;
                    const int dext = kDistExtra[dsym];
                    if (dext > 0 && !br.Ensure(dext)) return false;
                    const size_t dist = static_cast<size_t>(kDistBase[dsym]) + br.Read(dext);
                    if (dist == 0 || dist > outPos) return false;

                    if (dstCap - outPos < matchLen) {
                        if (!allowSyncFlush) return false;
                        matchLen = dstCap - outPos;
                    }
                    if (dist >= matchLen) {
                        std::memcpy(dst + outPos, dst + outPos - dist, matchLen);
                        outPos += matchLen;
                    } else if (dist == 1) {
                        std::memset(dst + outPos, dst[outPos - 1], matchLen);
                        outPos += matchLen;
                    } else if (dist >= 8) {
                        size_t rem = matchLen;
                        while (rem >= dist) {
                            std::memcpy(dst + outPos, dst + outPos - dist, dist);
                            outPos += dist;
                            rem -= dist;
                        }
                        if (rem > 0) {
                            std::memcpy(dst + outPos, dst + outPos - dist, rem);
                            outPos += rem;
                        }
                    } else {
                        for (size_t m = 0; m < matchLen; ++m) {
                            dst[outPos] = dst[outPos - dist];
                            ++outPos;
                        }
                    }
                    if (allowSyncFlush && outPos == dstCap) {
                        if (outSize) *outSize = outPos;
                        return true;
                    }
                }
            }
        }

        if (bfinal != 0u) break;
    }

    if (outSize) *outSize = outPos;
    return true;
}

inline bool InflateZlib(
    const uint8_t* src,
    size_t srcLen,
    uint8_t* dst,
    size_t dstCap,
    size_t* outSize = nullptr,
    bool allowSyncFlush = true) noexcept {
    if (!src || srcLen < 2) return false;
    const uint8_t cmf = src[0];
    const uint8_t flg = src[1];
    if ((cmf & 0x0Fu) != 8u) return false;
    if ((cmf >> 4) > 7u) return false;
    if ((((static_cast<uint32_t>(cmf) << 8) | flg) % 31u) != 0u) return false;
    if ((flg & 0x20u) != 0u) return false; // FDICT not used
    return InflateRaw(src + 2, srcLen - 2, dst, dstCap, outSize, allowSyncFlush);
}

inline bool ParseSfz1Header(
    const uint8_t* src,
    size_t srcLen,
    uint32_t& outRawSize,
    uint32_t& outRawCrc32) noexcept {
    if (!src || srcLen < 12) return false;
    if (src[0] != 'S' || src[1] != 'F' || src[2] != 'Z' || src[3] != '1') return false;
    std::memcpy(&outRawSize, src + 4, sizeof(uint32_t));
    std::memcpy(&outRawCrc32, src + 8, sizeof(uint32_t));
    return true;
}

inline bool UnpackSfz1ToBuffer(
    const uint8_t* src,
    size_t srcLen,
    uint8_t* dst,
    size_t dstLen) noexcept {
    uint32_t rawSize = 0;
    uint32_t rawCrc = 0;
    if (!ParseSfz1Header(src, srcLen, rawSize, rawCrc)) return false;
    if (rawSize > 256u * 1024u * 1024u || dstLen != static_cast<size_t>(rawSize)) return false;
    size_t actualOut = 0;
    if (!InflateRaw(src + 12, srcLen - 12, dst, rawSize, &actualOut, false)) return false;
    if (actualOut != static_cast<size_t>(rawSize)) return false;
    return Crc32(dst, rawSize) == rawCrc;
}

} // namespace DeflateDecode

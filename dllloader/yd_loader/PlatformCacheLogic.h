#pragma once
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

namespace yd_loader_platform_cache {

// Pure logic for local platform "??.x" GameCache simulation
// (0x1000CBF0 StoreInteger & 0x1000C980 GetStoredInteger).
struct PlatformGameCacheState {
    uint32_t handle = 0;
    uint16_t prefix = 0;
    std::unordered_map<std::string, int32_t> slots[12];
    std::unordered_map<std::string, int32_t> limits[12];

    void Reset() {
        handle = 0;
        prefix = 0;
        for (int i = 0; i < 12; ++i) {
            slots[i].clear();
            limits[i].clear();
        }
    }

    static bool IsValidPlatformCacheName(const char* name) noexcept {
        return name != nullptr &&
               name[0] != '\0' &&
               name[1] != '\0' &&
               name[2] == '.' &&
               name[3] == 'x' &&
               name[4] == '\0';
    }

    void RegisterHandle(const char* name, uint32_t cacheHandle) noexcept {
        if (!IsValidPlatformCacheName(name)) return;
        handle = cacheHandle;
        prefix = static_cast<uint16_t>(
            (static_cast<uint16_t>(static_cast<uint8_t>(name[0])) << 8) |
            static_cast<uint16_t>(static_cast<uint8_t>(name[1])));
    }

    bool StoreInteger(const char* mission, const char* key, int32_t value) {
        if (!mission || !key || mission[0] < 'A' || mission[0] > 'L') {
            return false;
        }
        const int slotIdx = mission[0] - 'A';
        if (mission[1] == '=') {
            slots[slotIdx][key] = value;
            return true;
        }
        if (mission[1] == '+') {
            // Key must contain '+' followed by decimal per-match cap,
            // and both value table and per-match accumulator are keyed by the FULL raw key.
            const char* plus = std::strchr(key, '+');
            if (!plus || plus[1] == '\0') {
                return false;
            }
            errno = 0;
            char* endPtr = nullptr;
            const long parsed = std::strtol(plus + 1, &endPtr, 10);
            if (endPtr == plus + 1 || errno == ERANGE ||
                parsed < static_cast<long>(INT32_MIN) ||
                parsed > static_cast<long>(INT32_MAX)) {
                return false;
            }
            const int64_t cap = static_cast<int64_t>(parsed);
            auto limIt = limits[slotIdx].find(key);
            const int64_t curAccum = (limIt != limits[slotIdx].end()) ? static_cast<int64_t>(limIt->second) : 0;
            const int64_t nextAccum = curAccum + static_cast<int64_t>(value);
            if (nextAccum > cap ||
                nextAccum < static_cast<int64_t>(INT32_MIN) ||
                nextAccum > static_cast<int64_t>(INT32_MAX)) {
                return false;
            }
            auto valIt = slots[slotIdx].find(key);
            const int64_t curVal = (valIt != slots[slotIdx].end()) ? static_cast<int64_t>(valIt->second) : 0;
            const int64_t nextVal = curVal + static_cast<int64_t>(value);
            if (nextVal < static_cast<int64_t>(INT32_MIN) ||
                nextVal > static_cast<int64_t>(INT32_MAX)) {
                return false;
            }
            limits[slotIdx][key] = static_cast<int32_t>(nextAccum);
            slots[slotIdx][key] = static_cast<int32_t>(nextVal);
            return true;
        }
        return false;
    }

    int32_t GetStoredInteger(const char* mission, const char* key) const {
        if (!mission || !key || mission[0] < 'A' || mission[0] > 'L') {
            return 0;
        }
        const int slotIdx = mission[0] - 'A';
        auto it = slots[slotIdx].find(key);
        return (it != slots[slotIdx].end()) ? it->second : 0;
    }
};

} // namespace yd_loader_platform_cache

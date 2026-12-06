#pragma once

#include <windows.h>
#include <cstdint>
#include <cstring>
#include "../common/WinString.h"

namespace kkapi_local_fast_lookup {

// Fixed 1024-entry open-addressed RVA symbol cache.
// Zero dynamic allocation after startup; protected by SRWLOCK (shared reads, rare exclusive inserts).
class RvaLookupCache {
public:
    static constexpr size_t kCapacity = 1024u;
    static constexpr size_t kMask = kCapacity - 1u;
    static constexpr size_t kMaxKeyLen = 63u;

    uint32_t Find(const char* key, size_t len) noexcept {
        if (!key || len == 0u || len > kMaxKeyLen) return 0u;
        const uint32_t h = Hash(key, len);
        AcquireSRWLockShared(&m_lock);
        size_t idx = static_cast<size_t>(h) & kMask;
        uint32_t found = 0u;
        for (size_t probe = 0u; probe < kCapacity; ++probe) {
            const Slot& s = m_slots[idx];
            if (s.hash == 0u) break;
            if (s.hash == h && s.keyLen == len && std::memcmp(s.key, key, len) == 0) {
                found = s.rva;
                break;
            }
            idx = (idx + 1u) & kMask;
        }
        ReleaseSRWLockShared(&m_lock);
        return found;
    }

    void Insert(const char* key, size_t len, uint32_t rva) noexcept {
        if (!key || len == 0u || len > kMaxKeyLen || rva == 0u) return;
        const uint32_t h = Hash(key, len);
        AcquireSRWLockExclusive(&m_lock);
        size_t idx = static_cast<size_t>(h) & kMask;
        for (size_t probe = 0u; probe < kCapacity; ++probe) {
            Slot& s = m_slots[idx];
            if (s.hash == 0u) {
                // INV-14: enforce 75% cap only for new insertions so existing keys always update in-place.
                if (m_count < (kCapacity * 3u) / 4u) {
                    std::memcpy(s.key, key, len);
                    s.key[len] = '\0';
                    s.keyLen = static_cast<uint8_t>(len);
                    s.rva = rva;
                    s.hash = h;
                    ++m_count;
                }
                break;
            }
            if (s.hash == h && s.keyLen == len && std::memcmp(s.key, key, len) == 0) {
                s.rva = rva;
                break;
            }
            idx = (idx + 1u) & kMask;
        }
        ReleaseSRWLockExclusive(&m_lock);
    }

    void Reset() noexcept {
        AcquireSRWLockExclusive(&m_lock);
        std::memset(m_slots, 0, sizeof(m_slots));
        m_count = 0u;
        ReleaseSRWLockExclusive(&m_lock);
    }

    size_t Count() noexcept {
        AcquireSRWLockShared(&m_lock);
        const size_t n = m_count;
        ReleaseSRWLockShared(&m_lock);
        return n;
    }

private:
    struct Slot {
        uint32_t hash;
        uint32_t rva;
        uint8_t keyLen;
        char key[kMaxKeyLen + 1u];
    };

    static uint32_t Hash(const char* data, size_t len) noexcept {
        const uint32_t h = wc3_common::Fnv1a32(data, len);
        return (h == 0u) ? 1u : h;
    }

    SRWLOCK m_lock = SRWLOCK_INIT;
    size_t m_count = 0u;
    Slot m_slots[kCapacity]{};
};

} // namespace kkapi_local_fast_lookup

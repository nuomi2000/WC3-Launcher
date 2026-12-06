#include "pch.h"
#include "StormTakeover.h"
#include "StormInternalUtils.h"
#include "Base/Logger.h"
#include "MemoryPool.h"

#include <algorithm>
#include <atomic>
#include <bcrypt.h>
#include <cstring>
#include <limits>

#ifndef STORMBREAKER_PINNED_RUNTIME
#define STORMBREAKER_PINNED_RUNTIME 0
#endif
#ifndef STORMBREAKER_BENCHMARK_PINNED_HOTPATH
#define STORMBREAKER_BENCHMARK_PINNED_HOTPATH 0
#endif
#ifndef STORMBREAKER_LARGE_ONLY
#define STORMBREAKER_LARGE_ONLY 0
#endif

namespace {

namespace LeakProf = StormBreaker::LeakProfiler;
using StormInternalUtils::NativeLargeBlockInfo;
using StormInternalUtils::SaturatingSubtract;

#pragma pack(push, 1)
struct SmallManagedHeader { uint32_t encodedHeapId; uint16_t requestedSize; uint8_t meta; uint8_t checksum; };
struct LargeManagedHeader { uint32_t encodedHeapId; uint32_t requestedSize; uint32_t cookie; uint8_t meta; uint8_t checksum; uint16_t rejectTag; };
#pragma pack(pop)

static_assert(sizeof(SmallManagedHeader) == 8, "small Storm takeover header must match native overhead");
static_assert(sizeof(LargeManagedHeader) == 16, "large Storm takeover header ABI changed");

constexpr uint8_t kMetaMarkerMask = 0xF0u;
constexpr uint8_t kSmallMarker = 0xA0u;
constexpr uint8_t kLargeMarker = 0xB0u;
constexpr uint8_t kMetaMimalloc = 0x01u;
constexpr uint8_t kMetaPersistent = 0x02u;
constexpr uint8_t kMetaSuppressLeak = 0x04u;
constexpr uint8_t kMetaCanary = 0x08u;
constexpr uint16_t kRejectTag = 0x4253u;
constexpr uint16_t kTailCanary = 0x12B1u;
constexpr uint32_t kOptionDebug = 1u;
constexpr uint32_t kOptionProtect = 4u;
constexpr uint32_t kOptionFillPattern = 8u;

struct ManagedBlock {
    void* raw = nullptr;
    void* user = nullptr;
    uint32_t heapId = 0;
    uint32_t requestedSize = 0;
    size_t physicalUsableSize = 0;
    size_t payloadUsableSize = 0;
    size_t headerSize = 0;
    MemoryPool::BackendRoute route = MemoryPool::BackendRoute::Automatic;
    uint8_t meta = 0;
    bool isSmall = false;
    bool persistent = false;
    bool suppressLeakWarning = false;
    bool canary = false;
};

struct ManagedAllocation { void* pointer = nullptr; ManagedBlock block{}; };

struct ReallocResult {
    void* pointer = nullptr;
    ManagedBlock newBlock{};
    bool succeeded = false;
    bool oldFreed = false;
    bool newAllocated = false;
    bool inPlace = false;
    bool newManaged = false;
};

enum class FastFreeDisposition : uint8_t { NotCandidate, Freed, Rejected };
struct FastFreeResult { FastFreeDisposition disposition = FastFreeDisposition::NotCandidate; ManagedBlock block{}; };

struct ConditionalManagedFreeContext {
    const void* expectedUser = nullptr;
    MemoryPool::BackendRoute route = MemoryPool::BackendRoute::Automatic;
    bool enforceSnapshot = false;
    uint32_t expectedHeapId = 0;
    uint32_t expectedRequestedSize = 0;
    ManagedBlock block{};
};

struct ManagedBlockEnumerationCache {
    void** pointers = nullptr;
    uint32_t capacity = 0;
    uint32_t count = 0;
    uint32_t heapId = 0;
    const void* exhaustedCursor = nullptr;
    bool valid = false;
};

StormApi::ResolvedApi g_api{};
StormHeapRegistry::Registry g_registry;
StormInternalUtils::RecentFreedRing<65536, 3, 0x07u, 1> g_freedRing{};

std::atomic<bool> g_initialized{false};
std::atomic<uint32_t> g_processSecret{0};
std::atomic<StormTakeover::TakeoverMode> g_mode{StormTakeover::TakeoverMode::Large};
std::atomic<uint32_t> g_threshold{StormApi::kNativeLargeThreshold};
std::atomic<uint32_t> g_optionFlags{0};

std::atomic<uint64_t> g_apiCalls{0};
std::atomic<uint64_t> g_managedCalls{0};
std::atomic<uint64_t> g_nativeCalls{0};
std::atomic<uint64_t> g_fallbackCalls{0};
std::atomic<uint64_t> g_degradedCalls{0};
std::atomic<uint64_t> g_rejectedPointers{0};
std::atomic<uint64_t> g_failures{0};
std::atomic<uint32_t> g_liveBlocks{0};
std::atomic<uint64_t> g_blockEnumerationCalls{0};
std::atomic<uint64_t> g_blockEnumerationSnapshotBuilds{0};
std::atomic<uint32_t> g_lastHeapId{0};
std::atomic<uint32_t> g_lastStormFlags{0};
std::atomic<uint32_t> g_lastRequestedSize{0};
std::atomic<uint16_t> g_lastOrdinal{0};
std::atomic<uint8_t> g_lastRoute{0};
std::atomic<uint8_t> g_lastReason{0};

#if defined(STORMBREAKER_TESTING)
std::atomic<bool> g_testingFastFreeEnabled{true};
std::atomic<bool> g_testingRegistryAccountingEnabled{true};
std::atomic<bool> g_testingInPlaceReallocateEnabled{true};
#endif

thread_local uint32_t tls_hookDepth = 0;
thread_local ManagedBlockEnumerationCache tls_blockEnumeration{};

struct ScopedHookDepth final {
    bool outermost_;
    ScopedHookDepth() noexcept : outermost_(tls_hookDepth++ == 0) {}
    ~ScopedHookDepth() noexcept { --tls_hookDepth; }
    bool IsOutermost() const noexcept { return outermost_; }
};

uint32_t Mix32(uint32_t v) noexcept {
    v ^= v >> 16; v *= 0x7FEB352Du; v ^= v >> 15; v *= 0x846CA68Bu; v ^= v >> 16;
    return v;
}

uint32_t PointerKey(const void* raw) noexcept {
    return Mix32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(raw)) ^
                 g_processSecret.load(std::memory_order_relaxed) ^ 0x51ED270Bu);
}

uint8_t HeaderChecksumWithKey(uint32_t key, uint32_t encHeap, uint32_t reqSize, uint8_t meta) noexcept {
    return static_cast<uint8_t>(Mix32(key ^ encHeap ^ reqSize ^ (static_cast<uint32_t>(meta) << 24) ^ 0xA55A19C3u));
}

uint32_t LargeCookieWithKey(uint32_t key, uint32_t encHeap, uint32_t reqSize, uint8_t meta) noexcept {
    return Mix32(key ^ encHeap ^ reqSize ^ (static_cast<uint32_t>(meta) << 16) ^ 0xC001D00Du);
}

uint8_t MetaFor(MemoryPool::BackendRoute route, uint32_t flags, bool canary, bool isSmall) noexcept {
    uint8_t meta = isSmall ? kSmallMarker : kLargeMarker;
    if (route == MemoryPool::BackendRoute::Mimalloc) meta |= kMetaMimalloc;
    if ((flags & StormApi::kFlagPersistent) != 0) meta |= kMetaPersistent;
    if ((flags & StormApi::kFlagSuppressLeakWarning) != 0) meta |= kMetaSuppressLeak;
    if (canary) meta |= kMetaCanary;
    return meta;
}

MemoryPool::BackendRoute RouteFromMeta(uint8_t meta) noexcept {
    return (meta & kMetaMimalloc) != 0 ? MemoryPool::BackendRoute::Mimalloc : MemoryPool::BackendRoute::Tlsf;
}

LeakProf::BackendRoute ProfilerRoute(MemoryPool::BackendRoute route) noexcept {
    if (route == MemoryPool::BackendRoute::Tlsf) return LeakProf::BackendRoute::Tlsf;
    if (route == MemoryPool::BackendRoute::Mimalloc) return LeakProf::BackendRoute::Mimalloc;
    return LeakProf::BackendRoute::Unknown;
}

bool IsSmallRequest(uint32_t reqSize) noexcept { return reqSize < StormApi::kNativeLargeThreshold; }
bool HasOptionFlag(uint32_t bit) noexcept { return (g_optionFlags.load(std::memory_order_relaxed) & bit) != 0; }
bool IsProtectMemoryEnabled() noexcept { return HasOptionFlag(kOptionProtect); }
bool IsFillPatternEnabled() noexcept { return HasOptionFlag(kOptionFillPattern); }
bool IsDebugMemoryEnabled() noexcept { return HasOptionFlag(kOptionDebug); }

bool IsReallocShuffleEnabled() noexcept {
    if (!g_api.reallocShuffleEnabled) return false;
    __try { return *g_api.reallocShuffleEnabled != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool DetailedAccountingEnabled() noexcept {
    return MemoryPool::IsLatencyTrackingEnabled() || LeakProf::IsEnabled();
}

bool ShouldManage(uint32_t size) noexcept { return size >= g_threshold.load(std::memory_order_relaxed); }

bool CanPassDirectlyToNative(const void* ptr) noexcept {
    return g_mode.load(std::memory_order_relaxed) == StormTakeover::TakeoverMode::Large &&
           !DetailedAccountingEnabled() && !MemoryPool::MayOwnAddress(ptr, nullptr) && !g_freedRing.Contains(ptr);
}

bool ParseTakeoverMode(StormTakeover::TakeoverMode* mode, uint32_t* threshold) noexcept {
#if STORMBREAKER_LARGE_ONLY
    *mode = StormTakeover::TakeoverMode::Large;
    *threshold = StormApi::kNativeLargeThreshold;
    return true;
#else
    char value[32]{};
    const DWORD len = GetEnvironmentVariableA("STORMBREAKER_TAKEOVER_MODE", value, ARRAYSIZE(value));
    if (len == 0) { *mode = StormTakeover::TakeoverMode::Large; *threshold = StormApi::kNativeLargeThreshold; return true; }
    if (len >= ARRAYSIZE(value)) return false;
    struct ModeSpec { const char* name; StormTakeover::TakeoverMode mode; uint32_t threshold; };
    static constexpr ModeSpec kModes[] = {
        {"large", StormTakeover::TakeoverMode::Large, StormApi::kNativeLargeThreshold},
        {"32k", StormTakeover::TakeoverMode::Size32K, 32u * 1024u},
        {"8k", StormTakeover::TakeoverMode::Size8K, 8u * 1024u},
        {"2k", StormTakeover::TakeoverMode::Size2K, 2u * 1024u},
        {"256", StormTakeover::TakeoverMode::Size256, 256u},
        {"full", StormTakeover::TakeoverMode::Full, 0u},
    };
    for (const auto& e : kModes) {
        if (_stricmp(value, e.name) == 0) { *mode = e.mode; *threshold = e.threshold; return true; }
    }
    return false;
#endif
}

uint32_t GenerateSecret() noexcept {
    uint32_t secret = 0;
    if (BCRYPT_SUCCESS(BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&secret), sizeof(secret), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) && secret != 0) {
        return secret;
    }
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    secret = Mix32(c.LowPart ^ c.HighPart ^ GetCurrentThreadId() ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&GenerateSecret)));
    return secret ? secret : 0x6D2B79F5u;
}

void NoteCall(uint16_t ordinal, uint32_t heapId, uint32_t flags, LeakProf::BackendRoute route,
              LeakProf::DegradedReason reason, bool managed, bool fallback, bool degraded,
              uint32_t requestedSize = 0) noexcept {
    if (!fallback && !degraded && !DetailedAccountingEnabled()) return;
    g_apiCalls.fetch_add(1, std::memory_order_relaxed);
    (managed ? g_managedCalls : g_nativeCalls).fetch_add(1, std::memory_order_relaxed);
    if (fallback) g_fallbackCalls.fetch_add(1, std::memory_order_relaxed);
    if (degraded) { g_degradedCalls.fetch_add(1, std::memory_order_relaxed); g_registry.MarkDegraded(); }
    g_lastHeapId.store(heapId, std::memory_order_relaxed);
    g_lastStormFlags.store(flags, std::memory_order_relaxed);
    g_lastRequestedSize.store(requestedSize, std::memory_order_relaxed);
    g_lastOrdinal.store(ordinal, std::memory_order_relaxed);
    g_lastRoute.store(static_cast<uint8_t>(route), std::memory_order_relaxed);
    g_lastReason.store(static_cast<uint8_t>(reason), std::memory_order_relaxed);
}

LeakProf::EventMetadata MakeMetadata(uint32_t heapId, uint32_t flags, uint16_t ordinal, LeakProf::BackendRoute route,
                               LeakProf::DegradedReason reason = LeakProf::DegradedReason::None,
                               bool fallback = false, bool degraded = false) noexcept {
    LeakProf::EventMetadata m{};
    m.heapId = heapId; m.stormFlags = flags; m.exportedOrdinal = ordinal;
    m.route = route; m.reason = reason;
    m.disposition = static_cast<LeakProf::EventDisposition>((fallback ? 1u : 0u) | (degraded ? 2u : 0u));
    return m;
}

bool DecodeRawHeader(void* raw, MemoryPool::BackendRoute route, ManagedBlock* output) noexcept {
    if (!raw || !output) return false;
    ManagedBlock block{};
    block.raw = raw;
    block.route = route;
    const uint32_t key = PointerKey(raw);

    __try {
        auto* smallHdr = static_cast<SmallManagedHeader*>(raw);
        if ((smallHdr->meta & kMetaMarkerMask) == kSmallMarker &&
            RouteFromMeta(smallHdr->meta) == route &&
            smallHdr->requestedSize < StormApi::kNativeLargeThreshold &&
            smallHdr->checksum == HeaderChecksumWithKey(key, smallHdr->encodedHeapId, smallHdr->requestedSize, smallHdr->meta)) {
            block.user = smallHdr + 1;
            block.heapId = smallHdr->encodedHeapId ^ key;
            block.requestedSize = smallHdr->requestedSize;
            block.headerSize = sizeof(*smallHdr);
            block.meta = smallHdr->meta;
            block.isSmall = true;
        }
        if (!block.user) {
            auto* largeHdr = static_cast<LargeManagedHeader*>(raw);
            if ((largeHdr->meta & kMetaMarkerMask) != kLargeMarker ||
                RouteFromMeta(largeHdr->meta) != route ||
                largeHdr->requestedSize < StormApi::kNativeLargeThreshold ||
                largeHdr->rejectTag != kRejectTag ||
                largeHdr->cookie != LargeCookieWithKey(key, largeHdr->encodedHeapId, largeHdr->requestedSize, largeHdr->meta) ||
                largeHdr->checksum != HeaderChecksumWithKey(key, largeHdr->encodedHeapId, largeHdr->requestedSize, largeHdr->meta)) {
                return false;
            }
            block.user = largeHdr + 1;
            block.heapId = largeHdr->encodedHeapId ^ key;
            block.requestedSize = largeHdr->requestedSize;
            block.headerSize = sizeof(*largeHdr);
            block.meta = largeHdr->meta;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }

    if (!block.user || block.heapId == 0 || block.heapId == StormHeapRegistry::kInvalidHeapId) return false;
    block.persistent = (block.meta & kMetaPersistent) != 0;
    block.suppressLeakWarning = (block.meta & kMetaSuppressLeak) != 0;
    block.canary = (block.meta & kMetaCanary) != 0;
    *output = block;
    return true;
}

bool DecodeRawAllocation(void* raw, size_t usableSize, MemoryPool::BackendRoute route, ManagedBlock* output) noexcept {
    ManagedBlock block{};
    if (!DecodeRawHeader(raw, route, &block)) return false;
    const size_t tail = block.canary ? 2u : 0u;
    const size_t maxSz = (std::numeric_limits<size_t>::max)();
    if (block.headerSize > maxSz - tail || block.requestedSize > maxSz - block.headerSize - tail) return false;
    const size_t nonPayload = block.headerSize + tail;
    if (usableSize < nonPayload + block.requestedSize) return false;
    block.physicalUsableSize = usableSize;
    block.payloadUsableSize = usableSize > nonPayload ? usableSize - nonPayload : block.requestedSize;
    *output = block;
    return true;
}

bool TryProbeHeaderMarker(const void* pointer, size_t headerSize, void** outRaw, uint8_t* outMeta) noexcept {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(pointer);
    if (addr < headerSize) return false;
    void* raw = reinterpret_cast<void*>(addr - headerSize);
    uint8_t meta = 0;
    bool matches = false;
    __try {
        const bool isSmall = headerSize == sizeof(SmallManagedHeader);
        meta = isSmall ? static_cast<SmallManagedHeader*>(raw)->meta : static_cast<LargeManagedHeader*>(raw)->meta;
        matches = (meta & kMetaMarkerMask) == (isSmall ? kSmallMarker : kLargeMarker);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!matches) return false;
    *outRaw = raw;
    *outMeta = meta;
    return true;
}

template <typename Fn>
bool ForEachCandidateHeader(const void* pointer, Fn&& visit) noexcept {
    const bool largeOnly = g_mode.load(std::memory_order_relaxed) == StormTakeover::TakeoverMode::Large;
    const size_t sizes[2] = {largeOnly ? sizeof(LargeManagedHeader) : sizeof(SmallManagedHeader), sizeof(LargeManagedHeader)};
    const size_t count = largeOnly ? 1u : 2u;
    for (size_t i = 0; i < count; ++i) {
        void* raw = nullptr;
        uint8_t meta = 0;
        if (TryProbeHeaderMarker(pointer, sizes[i], &raw, &meta) && visit(raw, meta)) return true;
    }
    return false;
}

bool TryDecodePointerHeader(const void* pointer, ManagedBlock* output) noexcept {
    if (!pointer || !output || !MemoryPool::MayOwnAddress(pointer, nullptr) || g_freedRing.Contains(pointer)) return false;
    return ForEachCandidateHeader(pointer, [&](void* raw, uint8_t meta) noexcept {
        ManagedBlock c{};
        if (DecodeRawHeader(raw, RouteFromMeta(meta), &c) && c.user == pointer) { *output = c; return true; }
        return false;
    });
}

StormTakeover::BlockQueryResult QueryPointerImpl(const void* pointer, ManagedBlock* output) noexcept {
    if (output) *output = {};
    if (!pointer) return StormTakeover::BlockQueryResult::Native;
    if (!MemoryPool::MayOwnAddress(pointer, nullptr)) {
        return g_freedRing.Contains(pointer) ? StormTakeover::BlockQueryResult::Rejected : StormTakeover::BlockQueryResult::Native;
    }
    if (g_freedRing.Contains(pointer)) return StormTakeover::BlockQueryResult::Rejected;

    bool sawOwned = false;
    const bool matched = ForEachCandidateHeader(pointer, [&](void* raw, uint8_t meta) noexcept {
        MemoryPool::AllocationOwnership own{};
        if (!MemoryPool::QueryAllocation(raw, RouteFromMeta(meta), &own)) return false;
        sawOwned = true;
        ManagedBlock c{};
        if (DecodeRawAllocation(raw, own.usableSize, own.route, &c) && c.user == pointer) {
            if (output) *output = c;
            return true;
        }
        return false;
    });
    if (matched) return StormTakeover::BlockQueryResult::Managed;
    if (sawOwned || MemoryPool::OwnsAddress(pointer, nullptr) || g_freedRing.Contains(pointer)) {
        return StormTakeover::BlockQueryResult::Rejected;
    }
    return StormTakeover::BlockQueryResult::Native;
}

inline void WriteManagedHeaderUnchecked(ManagedBlock* block, bool isSmall, bool canary, uint32_t reqSize,
                                        uint32_t encoded, uint32_t key, uint8_t meta) noexcept {
    if (isSmall) {
        auto* h = static_cast<SmallManagedHeader*>(block->raw);
        h->encodedHeapId = encoded;
        h->requestedSize = static_cast<uint16_t>(reqSize);
        h->meta = meta;
        h->checksum = HeaderChecksumWithKey(key, encoded, reqSize, meta);
        block->headerSize = sizeof(*h);
        block->user = h + 1;
    } else {
        auto* h = static_cast<LargeManagedHeader*>(block->raw);
        h->encodedHeapId = encoded;
        h->requestedSize = reqSize;
        h->meta = meta;
        h->cookie = LargeCookieWithKey(key, encoded, reqSize, meta);
        h->checksum = HeaderChecksumWithKey(key, encoded, reqSize, meta);
        h->rejectTag = kRejectTag;
        block->headerSize = sizeof(*h);
        block->user = h + 1;
    }
    if (canary) *reinterpret_cast<uint16_t*>(static_cast<uint8_t*>(block->user) + reqSize) = kTailCanary;
}

bool WriteManagedHeader(ManagedBlock* block, uint32_t heapId, uint32_t reqSize, uint32_t flags, bool preserveMeta) noexcept {
    if (!block || !block->raw) return false;
    const bool isSmall = IsSmallRequest(reqSize);
    const bool canary = preserveMeta ? block->canary : IsDebugMemoryEnabled();
    const uint32_t storedFlags = preserveMeta
        ? ((block->persistent ? StormApi::kFlagPersistent : 0u) | (block->suppressLeakWarning ? StormApi::kFlagSuppressLeakWarning : 0u))
        : flags;
    const uint8_t meta = MetaFor(block->route, storedFlags, canary, isSmall);
    const uint32_t key = PointerKey(block->raw);
    const uint32_t encoded = heapId ^ key;

#if STORMBREAKER_PINNED_RUNTIME || STORMBREAKER_BENCHMARK_PINNED_HOTPATH
    WriteManagedHeaderUnchecked(block, isSmall, canary, reqSize, encoded, key, meta);
#else
    __try { WriteManagedHeaderUnchecked(block, isSmall, canary, reqSize, encoded, key, meta); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
    block->heapId = heapId; block->requestedSize = reqSize; block->meta = meta; block->isSmall = isSmall;
    block->persistent = (meta & kMetaPersistent) != 0;
    block->suppressLeakWarning = (meta & kMetaSuppressLeak) != 0;
    block->canary = canary;
    const size_t nonPayload = block->headerSize + (canary ? 2u : 0u);
    block->payloadUsableSize = block->physicalUsableSize > nonPayload ? block->physicalUsableSize - nonPayload : reqSize;
    return true;
}

ManagedAllocation AllocateManagedRaw(uint32_t heapId, uint32_t size, uint32_t flags) noexcept {
    ManagedAllocation result{};
    const bool isSmall = IsSmallRequest(size);
    const bool canary = IsDebugMemoryEnabled();
    const size_t hdrSize = isSmall ? sizeof(SmallManagedHeader) : sizeof(LargeManagedHeader);
    const size_t tailSize = canary ? 2u : 0u;
    if (size > (std::numeric_limits<size_t>::max)() - hdrSize - tailSize) return result;
    const auto alloc = MemoryPool::AllocateRouted(hdrSize + size + tailSize, size, isSmall ? 8u : 16u, MemoryPool::BackendRoute::Automatic);
    if (!alloc.pointer) return result;

    ManagedBlock block{};
    block.raw = alloc.pointer; block.physicalUsableSize = alloc.usableSize; block.route = alloc.route;
    if (!WriteManagedHeader(&block, heapId, size, flags, false)) {
        MemoryPool::FreeRouted(alloc.pointer, size, alloc.route, nullptr);
        return result;
    }
    g_freedRing.Forget(block.user);
#if STORMBREAKER_PINNED_RUNTIME || STORMBREAKER_BENCHMARK_PINNED_HOTPATH
    if ((flags & StormApi::kFlagZeroMemory) != 0) std::memset(block.user, 0, size);
    else if (IsFillPatternEnabled()) std::memset(block.user, 0xEE, size);
#else
    __try {
        if ((flags & StormApi::kFlagZeroMemory) != 0) std::memset(block.user, 0, size);
        else if (IsFillPatternEnabled()) std::memset(block.user, 0xEE, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        MemoryPool::FreeRouted(block.raw, size, block.route, nullptr);
        return result;
    }
#endif
    return {block.user, block};
}

bool ValidateCanary(const ManagedBlock& block) noexcept {
    if (!block.canary) return true;
    __try { return *reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(block.user) + block.requestedSize) == kTailCanary; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void PoisonAndFill(const ManagedBlock& block) noexcept {
    __try {
        if (IsFillPatternEnabled() && block.requestedSize != 0) std::memset(block.user, 0xDD, block.requestedSize);
        std::memset(block.raw, 0xD3, block.headerSize);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool ValidateAndPoisonManagedFree(void* raw, size_t usableSize, void* context) noexcept {
    auto* v = static_cast<ConditionalManagedFreeContext*>(context);
    ManagedBlock block{};
    if (!v || !DecodeRawAllocation(raw, usableSize, v->route, &block) || block.user != v->expectedUser) return false;
    if (v->enforceSnapshot && (block.heapId != v->expectedHeapId || block.requestedSize != v->expectedRequestedSize)) return false;
    if (!ValidateCanary(block)) g_failures.fetch_add(1, std::memory_order_relaxed);
    g_freedRing.Remember(block.user);
    PoisonAndFill(block);
    v->block = block;
    return true;
}

bool FreeManagedRaw(const ManagedBlock& block) noexcept {
    ConditionalManagedFreeContext v{block.user, block.route, true, block.heapId, block.requestedSize, {}};
    return MemoryPool::FreeRoutedConditional(block.raw, block.requestedSize, block.route, &ValidateAndPoisonManagedFree, &v, nullptr);
}

bool ShouldAccountRegistry(const StormHeapRegistry::Registry::OperationGuard& guard) noexcept {
#if defined(STORMBREAKER_TESTING)
    if (!g_testingRegistryAccountingEnabled.load(std::memory_order_relaxed)) return false;
#endif
    return guard.GetKind() == StormHeapRegistry::HeapKind::Explicit || DetailedAccountingEnabled();
}

void AccountAllocation(StormHeapRegistry::Registry::OperationGuard& guard, const ManagedBlock& b) noexcept {
    if (ShouldAccountRegistry(guard)) guard.RecordAllocation(b.requestedSize, b.payloadUsableSize);
    g_liveBlocks.fetch_add(1, std::memory_order_relaxed);
}

void AccountFree(StormHeapRegistry::Registry::OperationGuard& guard, const ManagedBlock& b) noexcept {
    if (ShouldAccountRegistry(guard)) guard.RecordFree(b.requestedSize, b.payloadUsableSize);
    SaturatingSubtract(g_liveBlocks, 1u);
}

void AccountReallocation(StormHeapRegistry::Registry::OperationGuard& guard, const ManagedBlock& oldB, const ManagedBlock& newB) noexcept {
    if (ShouldAccountRegistry(guard)) {
        guard.RecordReallocation(oldB.requestedSize, oldB.payloadUsableSize, newB.requestedSize, newB.payloadUsableSize);
    }
}

StormHeapRegistry::AccessResult AcquireHeap(uint32_t heapId, bool createMain, const char* name, uint32_t line,
                                            StormHeapRegistry::Registry::OperationGuard* guard) noexcept {
    for (uint32_t wait = 0;; ++wait) {
        const auto res = createMain ? g_registry.AcquireOrCreateMain(heapId, name, line, guard)
                                    : g_registry.Acquire(heapId, guard, true);
        if (res != StormHeapRegistry::AccessResult::Destroying) return res;
        if ((wait & 63u) == 63u) Sleep(0); else YieldProcessor();
    }
}

FastFreeResult TryFastManagedFree(void* pointer, uint32_t expectedHeapId, bool enforceHeapId) noexcept {
    FastFreeResult result{};
#if defined(STORMBREAKER_TESTING)
    if (!g_testingFastFreeEnabled.load(std::memory_order_relaxed)) return result;
#endif
    ManagedBlock c{};
    if (!TryDecodePointerHeader(pointer, &c)) return result;
    if (enforceHeapId && c.heapId != expectedHeapId) { result.disposition = FastFreeDisposition::Rejected; return result; }

    StormHeapRegistry::Registry::OperationGuard guard;
    if (AcquireHeap(c.heapId, false, nullptr, 0, &guard) != StormHeapRegistry::AccessResult::Managed) {
        if (MemoryPool::OwnsAddress(c.raw, nullptr)) result.disposition = FastFreeDisposition::Rejected;
        return result;
    }
    ConditionalManagedFreeContext v{pointer, c.route, true, c.heapId, c.requestedSize, {}};
    if (!MemoryPool::FreeRoutedConditional(c.raw, c.requestedSize, c.route, &ValidateAndPoisonManagedFree, &v, nullptr)) {
        result.disposition = FastFreeDisposition::Rejected;
        return result;
    }
    AccountFree(guard, v.block);
    return {FastFreeDisposition::Freed, v.block};
}

void FillReallocGrowth(void* pointer, uint32_t oldSize, uint32_t newSize, uint32_t flags) noexcept {
    if (!pointer || newSize <= oldSize) return;
    __try {
        uint8_t* tail = static_cast<uint8_t*>(pointer) + oldSize;
        if ((flags & StormApi::kFlagZeroMemory) != 0) std::memset(tail, 0, newSize - oldSize);
        else if (IsFillPatternEnabled()) std::memset(tail, 0xEE, newSize - oldSize);
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_failures.fetch_add(1, std::memory_order_relaxed); }
}

struct ConditionalManagedInPlaceContext {
    ManagedBlock oldBlock{};
    uint32_t newSize = 0;
    uint32_t flags = 0;
    ManagedBlock updatedBlock{};
    bool headerWritten = false;
    bool canaryCorrupted = false;
};

bool ValidateManagedTakeoverInPlace(void* raw, size_t usableSize, void* context) noexcept {
    auto* ctx = static_cast<ConditionalManagedInPlaceContext*>(context);
    ManagedBlock live{};
    if (!ctx || !DecodeRawAllocation(raw, usableSize, ctx->oldBlock.route, &live) ||
        live.user != ctx->oldBlock.user || live.heapId != ctx->oldBlock.heapId ||
        live.requestedSize != ctx->oldBlock.requestedSize) return false;
    if (!ValidateCanary(live)) { ctx->canaryCorrupted = true; return false; }
    return true;
}

void CommitManagedTakeoverInPlace(void* /*raw*/, size_t newPhysicalUsable, void* context) noexcept {
    auto* ctx = static_cast<ConditionalManagedInPlaceContext*>(context);
    ctx->updatedBlock = ctx->oldBlock;
    ctx->updatedBlock.physicalUsableSize = newPhysicalUsable;
    FillReallocGrowth(ctx->updatedBlock.user, ctx->oldBlock.requestedSize, ctx->newSize, ctx->flags);
    ctx->headerWritten = WriteManagedHeader(&ctx->updatedBlock, ctx->oldBlock.heapId, ctx->newSize, ctx->flags, true);
}

template <typename R, typename Fn, typename... Args>
R SehCall(Fn fn, R fallback, Args... args) noexcept {
    __try { return fn ? fn(args...) : fallback; }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_failures.fetch_add(1, std::memory_order_relaxed); return fallback; }
}

template <typename Fn, typename... Args>
void* SehCallAlloc(Fn fn, Args... args) noexcept {
    void* res = SehCall<void*>(fn, nullptr, args...);
    g_freedRing.ForgetIfInEnvelope(res);
    return res;
}

void* CallNativeAlloc(int ecx, int edx, uint32_t sz, const char* file, int32_t line, uint32_t flags) noexcept {
    return SehCallAlloc(g_api.alloc, ecx, edx, sz, file, line, flags);
}
int CallNativeFree(void* p, const char* file, int32_t line, uint32_t flags) noexcept {
    return SehCall<int>(g_api.free, 0, p, file, line, flags);
}
int CallNativeGetSize(const void* p, const char* file, int32_t line) noexcept {
    return SehCall<int>(g_api.getSize, -1, p, file, line);
}
uint32_t CallNativeGetHeapByCaller(const char* file, int32_t line) noexcept {
    return SehCall<uint32_t>(g_api.getHeapByCaller, 0u, file, line);
}
void* CallNativeHeapAlloc(uint32_t heapId, uint32_t flags, uint32_t sz) noexcept {
    return SehCallAlloc(g_api.heapAlloc, heapId, flags, sz);
}
int CallNativeHeapFree(uint32_t heapId, uint32_t flags, void* p) noexcept {
    return SehCall<int>(g_api.heapFree, 0, heapId, flags, p);
}
int CallNativeHeapSize(uint32_t heapId, uint32_t flags, const void* p) noexcept {
    return SehCall<int>(g_api.heapSize, -1, heapId, flags, p);
}
void* CallNativeHeapReAlloc(uint32_t heapId, uint32_t flags, void* p, uint32_t sz) noexcept {
    return SehCallAlloc(g_api.heapReAlloc, heapId, flags, p, sz);
}
int CallNativeFindNextBlock(uint32_t heapId, const void* prev, void** next, StormApi::BlockInfo481* info) noexcept {
    return SehCall<int>(g_api.findNextBlock, 0, heapId, prev, next, info);
}

NativeLargeBlockInfo QueryNativeLarge(const void* ptr) noexcept {
    return StormInternalUtils::QueryNativeLargeBlock(ptr, StormApi::kNativeLargeThreshold);
}

void ApplyNativeCounterCorrection(const NativeLargeBlockInfo& info) noexcept {
    if (!info.valid || info.counterCorrection == 0 || !g_api.nativeAllocatedBytes) return;
    auto* counter = reinterpret_cast<volatile LONG*>(const_cast<uint32_t*>(g_api.nativeAllocatedBytes));
    if (!StormInternalUtils::SubtractVolatileCounter32(counter, info.counterCorrection)) {
        g_failures.fetch_add(1, std::memory_order_relaxed);
    }
}

bool NativeReallocReleasedOldPointer(const void* oldPtr, const void* newPtr, uint32_t newSize, uint32_t flags) noexcept {
    return StormInternalUtils::NativeReallocReleasedOldPointer(oldPtr, newPtr, newSize, flags, StormApi::kFlagNoMove);
}

ReallocResult ReallocateManaged(const ManagedBlock& oldBlock, StormHeapRegistry::Registry::OperationGuard& guard,
                                uint32_t newSize, uint32_t flags, bool heapApi, int ecx, int edx,
                                const char* sourceFile, int32_t sourceLine) noexcept {
    ReallocResult result{};
    const bool sameKind = IsSmallRequest(newSize) == oldBlock.isSmall;
    const bool canTryInPlace = oldBlock.isSmall && sameKind &&
                               MemoryPool::SelectRoute(newSize) == oldBlock.route &&
                               !IsReallocShuffleEnabled()
#if defined(STORMBREAKER_TESTING)
                               && g_testingInPlaceReallocateEnabled.load(std::memory_order_relaxed)
#endif
        ;
    if (canTryInPlace) {
        const size_t newPhys = oldBlock.headerSize + newSize + (oldBlock.canary ? 2u : 0u);
        size_t newUsable = 0;
        ConditionalManagedInPlaceContext ctx{oldBlock, newSize, flags, {}, false, false};
        const auto st = MemoryPool::ReallocateInPlaceRouted(
            oldBlock.raw, oldBlock.requestedSize, newPhys, newSize, oldBlock.route, &newUsable,
            &ValidateManagedTakeoverInPlace, &CommitManagedTakeoverInPlace, &ctx);
        if (st == MemoryPool::InPlaceReallocateStatus::Succeeded) {
            if (!ctx.headerWritten) { g_failures.fetch_add(1, std::memory_order_relaxed); return result; }
            AccountReallocation(guard, oldBlock, ctx.updatedBlock);
            return {ctx.updatedBlock.user, ctx.updatedBlock, true, false, false, true, true};
        }
        if (ctx.canaryCorrupted) { g_failures.fetch_add(1, std::memory_order_relaxed); return result; }
        if (st == MemoryPool::InPlaceReallocateStatus::NotOwned || st == MemoryPool::InPlaceReallocateStatus::InvalidArgument) return result;
    }

    if ((flags & StormApi::kFlagNoMove) != 0) return result;

    if (ShouldManage(newSize) && !IsProtectMemoryEnabled()) {
        ManagedAllocation rep = AllocateManagedRaw(oldBlock.heapId, newSize, 0);
        if (rep.pointer) {
            if (!StormInternalUtils::SafeMemCopyBytes(rep.pointer, oldBlock.user, (std::min)(oldBlock.requestedSize, newSize))) {
                FreeManagedRaw(rep.block); return result;
            }
            FillReallocGrowth(rep.pointer, oldBlock.requestedSize, newSize, flags);
            if (!FreeManagedRaw(oldBlock)) { FreeManagedRaw(rep.block); return result; }
            AccountReallocation(guard, oldBlock, rep.block);
            return {rep.pointer, rep.block, true, true, true, false, true};
        }
    }

    void* nativeRep = heapApi ? CallNativeHeapAlloc(oldBlock.heapId, 0, newSize)
                              : CallNativeAlloc(ecx, edx, newSize, sourceFile, sourceLine, 0);
    if (!nativeRep) return result;
    auto freeNativeRep = [&]() noexcept {
        if (heapApi) CallNativeHeapFree(oldBlock.heapId, 0, nativeRep);
        else CallNativeFree(nativeRep, sourceFile, sourceLine, 0);
    };
    if (!StormInternalUtils::SafeMemCopyBytes(nativeRep, oldBlock.user, (std::min)(oldBlock.requestedSize, newSize))) {
        freeNativeRep(); return result;
    }
    FillReallocGrowth(nativeRep, oldBlock.requestedSize, newSize, flags);
    if (!FreeManagedRaw(oldBlock)) { freeNativeRep(); return result; }
    AccountFree(guard, oldBlock);
    return {nativeRep, {}, true, true, true, false, false};
}

bool TryMigrateNativeToManaged(void* oldPtr, uint32_t oldSize, uint32_t newSize, uint32_t flags,
                               uint32_t heapId, bool heapApi, const char* file, int32_t line,
                               StormHeapRegistry::Registry::OperationGuard& guard, ReallocResult* output) noexcept {
    if (!output || (flags & StormApi::kFlagNoMove) != 0 || IsProtectMemoryEnabled() || !ShouldManage(newSize)) return false;
    ManagedAllocation rep = AllocateManagedRaw(heapId, newSize, 0);
    if (!rep.pointer) return false;
    if (!StormInternalUtils::SafeMemCopyBytes(rep.pointer, oldPtr, (std::min)(oldSize, newSize))) {
        FreeManagedRaw(rep.block); return false;
    }
    FillReallocGrowth(rep.pointer, oldSize, newSize, flags);
    const auto largeInfo = QueryNativeLarge(oldPtr);
    const int freed = heapApi ? CallNativeHeapFree(heapId, 0, oldPtr) : CallNativeFree(oldPtr, file, line, 0);
    if (!freed) { FreeManagedRaw(rep.block); return false; }
    ApplyNativeCounterCorrection(largeInfo);
    AccountAllocation(guard, rep.block);
    *output = {rep.pointer, rep.block, true, true, true, false, true};
    return true;
}

struct ManagedSnapshotCollectContext { uint32_t heapId; void** pointers; uint32_t capacity; uint32_t count; bool overflow; };

bool CollectManagedSnapshotVisitor(void* raw, size_t usable, MemoryPool::BackendRoute route, void* context) noexcept {
    auto* c = static_cast<ManagedSnapshotCollectContext*>(context);
    ManagedBlock b{};
    if (!DecodeRawAllocation(raw, usable, route, &b) || b.heapId != c->heapId) return true;
    if (c->count == c->capacity) { c->overflow = true; return false; }
    c->pointers[c->count++] = b.user;
    return true;
}

void ReleaseManagedBlockEnumeration() noexcept {
    if (tls_blockEnumeration.pointers) VirtualFree(tls_blockEnumeration.pointers, 0, MEM_RELEASE);
    tls_blockEnumeration = {};
}

bool PtrLess(const void* l, const void* r) noexcept { return reinterpret_cast<uintptr_t>(l) < reinterpret_cast<uintptr_t>(r); }

bool BuildManagedBlockEnumeration(uint32_t heapId) noexcept {
    ReleaseManagedBlockEnumeration();
    constexpr uint32_t kHeadroom = 64u, kMaxAttempts = 4u;
    constexpr uint32_t kMaxU32 = (std::numeric_limits<uint32_t>::max)();
    constexpr size_t kMaxCap = (std::numeric_limits<size_t>::max)() / sizeof(void*);
    auto addHeadroom = [](uint32_t n) { return n <= kMaxU32 - kHeadroom ? n + kHeadroom : kMaxU32; };
    uint32_t cap = addHeadroom(g_liveBlocks.load(std::memory_order_acquire));
    if (cap == 0) cap = kHeadroom;

    for (uint32_t attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (cap == 0 || static_cast<size_t>(cap) > kMaxCap) return false;
        void** ptrs = static_cast<void**>(VirtualAlloc(nullptr, static_cast<size_t>(cap) * sizeof(void*), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!ptrs) return false;
        ManagedSnapshotCollectContext c{heapId, ptrs, cap, 0, false};
        if (MemoryPool::VisitAllocations(MemoryPool::BackendRoute::Automatic, &CollectManagedSnapshotVisitor, &c) && !c.overflow) {
            std::sort(ptrs, ptrs + c.count, PtrLess);
            tls_blockEnumeration = {ptrs, cap, c.count, heapId, nullptr, true};
            g_blockEnumerationSnapshotBuilds.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        VirtualFree(ptrs, 0, MEM_RELEASE);
        if (!c.overflow) return false;
        const uint32_t doubled = cap <= kMaxU32 / 2u ? cap * 2u : kMaxU32;
        const uint32_t nextCap = (std::max)(doubled, addHeadroom(g_liveBlocks.load(std::memory_order_acquire)));
        if (nextCap <= cap) return false;
        cap = nextCap;
    }
    return false;
}

bool CachedEnumerationContains(uint32_t heapId, const void* ptr) noexcept {
    if (!ptr || !tls_blockEnumeration.valid || tls_blockEnumeration.heapId != heapId) return false;
    return std::binary_search(tls_blockEnumeration.pointers, tls_blockEnumeration.pointers + tls_blockEnumeration.count,
                              const_cast<void*>(ptr), PtrLess);
}

bool FindCachedManagedNext(uint32_t heapId, const void* previous, ManagedBlock* output) noexcept {
    if (!output) return false;
    if ((!tls_blockEnumeration.valid || tls_blockEnumeration.heapId != heapId) && !BuildManagedBlockEnumeration(heapId)) return false;
    void** const begin = tls_blockEnumeration.pointers;
    void** const end = begin + tls_blockEnumeration.count;
    void** cur = previous ? std::upper_bound(begin, end, const_cast<void*>(previous), PtrLess) : begin;
    while (cur != end) {
        ManagedBlock b{};
        if (QueryPointerImpl(*cur, &b) == StormTakeover::BlockQueryResult::Managed && b.heapId == heapId) {
            *output = b;
            return true;
        }
        ++cur;
    }
    const uint32_t exhaustedHeap = tls_blockEnumeration.heapId;
    ReleaseManagedBlockEnumeration();
    tls_blockEnumeration.heapId = exhaustedHeap;
    tls_blockEnumeration.exhaustedCursor = previous;
    return false;
}

void RecordStormApiEvent(uint16_t ordinal, uint32_t heapId, uint32_t flags, uint64_t primary, uint64_t secondary, bool managed) noexcept {
    LeakProf::StormApiEvent ev{};
    ev.domain = managed ? LeakProf::AllocationDomain::Managed : LeakProf::AllocationDomain::Native;
    ev.metadata = MakeMetadata(heapId, flags, ordinal,
                               managed ? static_cast<LeakProf::BackendRoute>(g_lastRoute.load(std::memory_order_relaxed))
                                       : LeakProf::BackendRoute::NativeStorm);
    ev.primaryValue = primary;
    ev.secondaryValue = secondary;
    LeakProf::RecordStormApi(ev);
}

void RecordReallocEvent(void* oldPtr, void* newPtr, uint32_t oldSz, uint32_t newSz, bool oldM, bool newM,
                        bool oldFreed, bool newAlloc, bool inPlace,
                        const LeakProf::EventMetadata& oldMeta, const LeakProf::EventMetadata& newMeta) noexcept {
    LeakProf::ReallocOutcome ev{};
    ev.oldPointer = oldPtr; ev.newPointer = newPtr; ev.oldSize = oldSz; ev.newSize = newSz;
    ev.oldFreed = oldFreed; ev.newAllocated = newAlloc; ev.inPlace = inPlace;
    ev.domain = oldM ? LeakProf::AllocationDomain::Managed : LeakProf::AllocationDomain::Native;
    ev.newDomain = newM ? LeakProf::AllocationDomain::Managed : LeakProf::AllocationDomain::Native;
    ev.metadata = oldMeta; ev.newMetadata = newMeta;
    LeakProf::RecordReallocOutcome(ev);
}

bool IsManagedAccess(StormHeapRegistry::AccessResult r) noexcept { return r == StormHeapRegistry::AccessResult::Managed; }

LeakProf::DegradedReason FallbackAllocReason(bool protectFb, bool attempted) noexcept {
    if (protectFb) return LeakProf::DegradedReason::ProtectMemory;
    return attempted ? LeakProf::DegradedReason::BackendOutOfMemory : LeakProf::DegradedReason::BelowTakeoverThreshold;
}

void RecordManagedFree(uint16_t ordinal, uint32_t heapId, uint32_t flags, void* ptr, const ManagedBlock& b) noexcept {
    const auto route = ProfilerRoute(b.route);
    NoteCall(ordinal, heapId, flags, route, LeakProf::DegradedReason::None, true, false, false);
    LeakProf::RecordFree(ptr, b.requestedSize, LeakProf::AllocationDomain::Managed, MakeMetadata(heapId, flags, ordinal, route));
}

void RecordRejectedFree(uint16_t ordinal, uint32_t heapId, uint32_t flags) noexcept {
    g_rejectedPointers.fetch_add(1, std::memory_order_relaxed);
    NoteCall(ordinal, heapId, flags, LeakProf::BackendRoute::Unknown, LeakProf::DegradedReason::PointerRejected, true, false, true);
}

void RecordNativeAllocFallback(uint16_t ordinal, uint32_t heapId, uint32_t flags, uint32_t size, void* native,
                               bool protectFb, bool attempted) noexcept {
    const auto reason = FallbackAllocReason(protectFb, attempted);
    const bool degraded = attempted || protectFb;
    NoteCall(ordinal, heapId, flags, LeakProf::BackendRoute::NativeStorm, reason, false, degraded, degraded, size);
    if (native) {
        LeakProf::RecordAlloc(native, size, LeakProf::AllocationDomain::Native,
                        MakeMetadata(heapId, flags, ordinal, LeakProf::BackendRoute::NativeStorm, reason, degraded, degraded));
    }
}

void* TryManagedAllocWithRecord(uint16_t ordinal, uint32_t heapId, uint32_t flags, uint32_t size,
                                StormHeapRegistry::Registry::OperationGuard& guard) noexcept {
    ManagedAllocation alloc = AllocateManagedRaw(heapId, size, flags);
    if (!alloc.pointer) return nullptr;
    AccountAllocation(guard, alloc.block);
    const auto route = ProfilerRoute(alloc.block.route);
    NoteCall(ordinal, heapId, flags, route, LeakProf::DegradedReason::None, true, false, false);
    LeakProf::RecordAlloc(alloc.pointer, size, LeakProf::AllocationDomain::Managed, MakeMetadata(heapId, flags, ordinal, route));
    return alloc.pointer;
}

} // namespace

namespace StormTakeover {

bool Initialize() noexcept {
    if (g_initialized.load(std::memory_order_acquire)) return true;
    if (!MemoryPool::IsInitialized()) { Logger::GetInstance().LogError("StormTakeover requires an initialized MemoryPool"); return false; }
    TakeoverMode mode = TakeoverMode::Large;
    uint32_t threshold = StormApi::kNativeLargeThreshold;
    if (!ParseTakeoverMode(&mode, &threshold)) {
        Logger::GetInstance().LogError("invalid STORMBREAKER_TAKEOVER_MODE; expected large|32k|8k|2k|256|full");
        return false;
    }
    if (!g_registry.Initialize()) { Logger::GetInstance().LogError("Storm heap registry initialization failed"); return false; }

    g_processSecret.store(GenerateSecret(), std::memory_order_release);
    g_mode.store(mode, std::memory_order_release);
    g_threshold.store(threshold, std::memory_order_release);
    g_optionFlags.store(0, std::memory_order_relaxed);
    g_apiCalls.store(0, std::memory_order_relaxed);
    g_managedCalls.store(0, std::memory_order_relaxed);
    g_nativeCalls.store(0, std::memory_order_relaxed);
    g_fallbackCalls.store(0, std::memory_order_relaxed);
    g_degradedCalls.store(0, std::memory_order_relaxed);
    g_rejectedPointers.store(0, std::memory_order_relaxed);
    g_failures.store(0, std::memory_order_relaxed);
    g_liveBlocks.store(0, std::memory_order_relaxed);
    g_blockEnumerationCalls.store(0, std::memory_order_relaxed);
    g_blockEnumerationSnapshotBuilds.store(0, std::memory_order_relaxed);
    g_lastRequestedSize.store(0, std::memory_order_relaxed);
    ReleaseManagedBlockEnumeration();
    g_freedRing.Reset();
    g_initialized.store(true, std::memory_order_release);
    Logger::GetInstance().LogInfo("Storm takeover initialized: mode=%u threshold=%u backend=%s",
                                  static_cast<unsigned>(mode), threshold, MemoryPool::GetBackendName());
    return true;
}

bool Shutdown() noexcept {
    if (!g_initialized.load(std::memory_order_acquire)) return true;
    if (g_liveBlocks.load(std::memory_order_acquire) != 0 || MemoryPool::GetRequestedLiveBytes() != 0) return false;
    if (!g_registry.Shutdown()) return false;
    ReleaseManagedBlockEnumeration();
    g_api = {};
    g_initialized.store(false, std::memory_order_release);
    return true;
}

RuntimeStats GetRuntimeStats() noexcept {
    RuntimeStats s{};
    s.apiCalls = g_apiCalls.load(std::memory_order_relaxed);
    s.managedCalls = g_managedCalls.load(std::memory_order_relaxed);
    s.nativeCalls = g_nativeCalls.load(std::memory_order_relaxed);
    s.fallbackCalls = g_fallbackCalls.load(std::memory_order_relaxed);
    s.degradedCalls = g_degradedCalls.load(std::memory_order_relaxed);
    s.rejectedPointers = g_rejectedPointers.load(std::memory_order_relaxed);
    s.failures = g_failures.load(std::memory_order_relaxed);
    s.liveBlocks = g_liveBlocks.load(std::memory_order_relaxed);
    s.liveRequestedBytes = MemoryPool::GetRequestedLiveBytes();
    s.blockEnumerationCalls = g_blockEnumerationCalls.load(std::memory_order_relaxed);
    s.blockEnumerationSnapshotBuilds = g_blockEnumerationSnapshotBuilds.load(std::memory_order_relaxed);
    s.lastHeapId = g_lastHeapId.load(std::memory_order_relaxed);
    s.lastStormFlags = g_lastStormFlags.load(std::memory_order_relaxed);
    s.lastRequestedSize = g_lastRequestedSize.load(std::memory_order_relaxed);
    s.lastOrdinal = g_lastOrdinal.load(std::memory_order_relaxed);
    s.lastRoute = static_cast<LeakProf::BackendRoute>(g_lastRoute.load(std::memory_order_relaxed));
    s.lastDegradedReason = static_cast<LeakProf::DegradedReason>(g_lastReason.load(std::memory_order_relaxed));
    s.threshold = g_threshold.load(std::memory_order_acquire);
    s.optionFlags = g_optionFlags.load(std::memory_order_relaxed);
    s.mode = g_mode.load(std::memory_order_acquire);
    s.initialized = g_initialized.load(std::memory_order_acquire);
    return s;
}

BlockQueryResult QueryPointer(const void* pointer, uint32_t* requestedSize, uint32_t* heapId) noexcept {
    ManagedBlock b{};
    const auto res = QueryPointerImpl(pointer, &b);
    if (requestedSize) *requestedSize = res == BlockQueryResult::Managed ? b.requestedSize : 0;
    if (heapId) *heapId = res == BlockQueryResult::Managed ? b.heapId : 0;
    return res;
}

#if defined(STORMBREAKER_TESTING)
namespace Testing {
bool RegisterManagedHeap(uint32_t heapId, bool explicitHeap, const char* name, uint32_t sourceLine) noexcept {
    const auto r = g_registry.RegisterManaged(
        heapId, explicitHeap ? StormHeapRegistry::HeapKind::Explicit : StormHeapRegistry::HeapKind::Main, name, sourceLine);
    return r == StormHeapRegistry::CreateResult::CreatedManaged || r == StormHeapRegistry::CreateResult::AlreadyManaged;
}
void SetTakeoverMode(TakeoverMode mode, uint32_t threshold) noexcept {
    g_mode.store(mode, std::memory_order_release);
    g_threshold.store(threshold, std::memory_order_release);
}
void SetNativeApi(const StormApi::ResolvedApi* api) noexcept { g_api = api ? *api : StormApi::ResolvedApi{}; }
void SetFastFreeEnabled(bool e) noexcept { g_testingFastFreeEnabled.store(e, std::memory_order_release); }
void SetRegistryAccountingEnabled(bool e) noexcept { g_testingRegistryAccountingEnabled.store(e, std::memory_order_release); }
void SetInPlaceReallocateEnabled(bool e) noexcept { g_testingInPlaceReallocateEnabled.store(e, std::memory_order_release); }
} // namespace Testing
#endif

} // namespace StormTakeover

extern "C" void* __fastcall HookedFull_SMemAlloc(int ecx, int edx, uint32_t size, const char* file, int32_t line, uint32_t flags) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost() || (!ShouldManage(size) && !DetailedAccountingEnabled())) {
        return CallNativeAlloc(ecx, edx, size, file, line, flags);
    }
    const uint32_t heapId = CallNativeGetHeapByCaller(file, line);
    StormHeapRegistry::Registry::OperationGuard guard;
    const auto access = heapId != 0 ? AcquireHeap(heapId, true, file, line > 0 ? static_cast<uint32_t>(line) : 0, &guard)
                                    : StormHeapRegistry::AccessResult::InvalidArgument;
    const bool attempted = !IsProtectMemoryEnabled() && ShouldManage(size) && IsManagedAccess(access);
    if (attempted) {
        if (void* p = TryManagedAllocWithRecord(StormApi::kOrdinalAlloc, heapId, flags, size, guard)) return p;
    }
    void* native = CallNativeAlloc(ecx, edx, size, file, line, flags);
    RecordNativeAllocFallback(StormApi::kOrdinalAlloc, heapId, flags, size, native, IsProtectMemoryEnabled() && ShouldManage(size), attempted);
    return native;
}

extern "C" int __stdcall HookedFull_SMemFree(void* pointer, const char* file, int32_t line, uint32_t flags) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost()) return CallNativeFree(pointer, file, line, flags);
    if (CanPassDirectlyToNative(pointer)) {
        const auto largeInfo = QueryNativeLarge(pointer);
        const int res = CallNativeFree(pointer, file, line, flags);
        if (res) ApplyNativeCounterCorrection(largeInfo);
        return res;
    }
    const FastFreeResult fast = TryFastManagedFree(pointer, 0, false);
    if (fast.disposition == FastFreeDisposition::Freed) {
        RecordManagedFree(StormApi::kOrdinalFree, fast.block.heapId, flags, pointer, fast.block);
        return 1;
    }
    if (fast.disposition == FastFreeDisposition::Rejected) { RecordRejectedFree(StormApi::kOrdinalFree, 0, flags); return 0; }

    ManagedBlock block{};
    const auto q = QueryPointerImpl(pointer, &block);
    if (q == StormTakeover::BlockQueryResult::Rejected) { RecordRejectedFree(StormApi::kOrdinalFree, 0, flags); return 0; }
    if (q == StormTakeover::BlockQueryResult::Managed) {
        StormHeapRegistry::Registry::OperationGuard guard;
        if (!IsManagedAccess(AcquireHeap(block.heapId, false, nullptr, 0, &guard))) { g_rejectedPointers.fetch_add(1, std::memory_order_relaxed); return 0; }
        if (!FreeManagedRaw(block)) { g_failures.fetch_add(1, std::memory_order_relaxed); return 0; }
        AccountFree(guard, block);
        RecordManagedFree(StormApi::kOrdinalFree, block.heapId, flags, pointer, block);
        return 1;
    }

    const int nativeSize = LeakProf::IsEnabled() ? CallNativeGetSize(pointer, file, line) : -1;
    const auto largeInfo = QueryNativeLarge(pointer);
    const int res = CallNativeFree(pointer, file, line, flags);
    if (res) {
        ApplyNativeCounterCorrection(largeInfo);
        if (pointer && nativeSize >= 0) {
            LeakProf::RecordFree(pointer, static_cast<uint32_t>(nativeSize), LeakProf::AllocationDomain::Native,
                           MakeMetadata(0, flags, StormApi::kOrdinalFree, LeakProf::BackendRoute::NativeStorm));
        }
    }
    NoteCall(StormApi::kOrdinalFree, 0, flags, LeakProf::BackendRoute::NativeStorm, LeakProf::DegradedReason::None, false, false, false);
    return res;
}

extern "C" int __stdcall HookedFull_SMemGetSize(const void* pointer, const char* file, int32_t line) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost() || CanPassDirectlyToNative(pointer)) return CallNativeGetSize(pointer, file, line);
    ManagedBlock block{};
    const auto q = QueryPointerImpl(pointer, &block);
    if (q == StormTakeover::BlockQueryResult::Rejected) { g_rejectedPointers.fetch_add(1, std::memory_order_relaxed); return -1; }
    if (q == StormTakeover::BlockQueryResult::Managed) {
        StormHeapRegistry::Registry::OperationGuard guard;
        if (!IsManagedAccess(AcquireHeap(block.heapId, false, nullptr, 0, &guard))) return -1;
        NoteCall(StormApi::kOrdinalGetSize, block.heapId, 0, ProfilerRoute(block.route), LeakProf::DegradedReason::None, true, false, false);
        return static_cast<int>(block.requestedSize);
    }
    NoteCall(StormApi::kOrdinalGetSize, 0, 0, LeakProf::BackendRoute::NativeStorm, LeakProf::DegradedReason::None, false, false, false);
    return CallNativeGetSize(pointer, file, line);
}

extern "C" int __stdcall HookedFull_SMemFindNextBlock(uint32_t heapId, const void* prevBlock, void** nextBlock, StormApi::BlockInfo481* info) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost()) return CallNativeFindNextBlock(heapId, prevBlock, nextBlock, info);
    if (heapId == 0 || !nextBlock || !info || info->structSize != sizeof(*info)) return 0;
    g_blockEnumerationCalls.fetch_add(1, std::memory_order_relaxed);
    StormHeapRegistry::Registry::OperationGuard guard;
    if (AcquireHeap(heapId, false, nullptr, 0, &guard) == StormHeapRegistry::AccessResult::Tombstone) { *nextBlock = nullptr; return 0; }
    if (!prevBlock) ReleaseManagedBlockEnumeration();
    if (prevBlock && tls_blockEnumeration.heapId == heapId && tls_blockEnumeration.exhaustedCursor == prevBlock) { *nextBlock = nullptr; return 0; }

    bool prevManaged = CachedEnumerationContains(heapId, prevBlock);
    if (prevBlock && !prevManaged) {
        ManagedBlock dec{};
        if (TryDecodePointerHeader(prevBlock, &dec)) {
            if (dec.heapId != heapId) { *nextBlock = nullptr; return 0; }
            prevManaged = true;
        }
    }
    if (!prevManaged && CallNativeFindNextBlock(heapId, prevBlock, nextBlock, info) && *nextBlock) {
        NoteCall(StormApi::kOrdinalFindNextBlock, heapId, 0, LeakProf::BackendRoute::NativeStorm, LeakProf::DegradedReason::None, false, false, false);
        RecordStormApiEvent(StormApi::kOrdinalFindNextBlock, heapId, 0, reinterpret_cast<uintptr_t>(*nextBlock), info->requestedBytes, false);
        return 1;
    }

    ManagedBlock managed{};
    if (!FindCachedManagedNext(heapId, prevManaged ? prevBlock : nullptr, &managed)) {
        *nextBlock = nullptr;
        NoteCall(StormApi::kOrdinalFindNextBlock, heapId, 0, LeakProf::BackendRoute::Unknown, LeakProf::DegradedReason::None, true, false, false);
        return 0;
    }
    const uint32_t sz = info->structSize;
    std::memset(info, 0, sizeof(*info));
    info->structSize = sz;
    info->block = managed.user;
    info->allocated = TRUE;
    info->valid = ValidateCanary(managed) ? TRUE : FALSE;
    info->requestedBytes = managed.requestedSize;
    info->overheadBytes = static_cast<uint32_t>(managed.physicalUsableSize > managed.requestedSize ? managed.physicalUsableSize - managed.requestedSize : 0);
    *nextBlock = managed.user;
    NoteCall(StormApi::kOrdinalFindNextBlock, heapId, 0, ProfilerRoute(managed.route), LeakProf::DegradedReason::None, true, false, false);
    RecordStormApiEvent(StormApi::kOrdinalFindNextBlock, heapId, 0, reinterpret_cast<uintptr_t>(*nextBlock), info->requestedBytes, true);
    return 1;
}

extern "C" void* __stdcall HookedFull_SMemHeapAlloc(uint32_t heapId, uint32_t flags, uint32_t size) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost()) return CallNativeHeapAlloc(heapId, flags, size);
    StormHeapRegistry::Registry::OperationGuard guard;
    const auto access = AcquireHeap(heapId, false, nullptr, 0, &guard);
    if (access == StormHeapRegistry::AccessResult::Tombstone) return nullptr;
    const bool managed = ShouldManage(size) && IsManagedAccess(access);
    const bool protectFb = IsProtectMemoryEnabled() && managed;
    const bool attempted = !IsProtectMemoryEnabled() && managed;
    if (attempted) {
        if (void* p = TryManagedAllocWithRecord(StormApi::kOrdinalHeapAlloc, heapId, flags, size, guard)) return p;
    }
    void* native = CallNativeHeapAlloc(heapId, flags, size);
    RecordNativeAllocFallback(StormApi::kOrdinalHeapAlloc, heapId, flags, size, native, protectFb, attempted);
    return native;
}

extern "C" int __stdcall HookedFull_SMemHeapFree(uint32_t heapId, uint32_t flags, void* pointer) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost()) return CallNativeHeapFree(heapId, flags, pointer);
    const FastFreeResult fast = TryFastManagedFree(pointer, heapId, true);
    if (fast.disposition == FastFreeDisposition::Freed) {
        RecordManagedFree(StormApi::kOrdinalHeapFree, heapId, flags, pointer, fast.block);
        return 1;
    }
    if (fast.disposition == FastFreeDisposition::Rejected) { RecordRejectedFree(StormApi::kOrdinalHeapFree, heapId, flags); return 0; }

    StormHeapRegistry::Registry::OperationGuard guard;
    const auto access = AcquireHeap(heapId, false, nullptr, 0, &guard);
    if (access == StormHeapRegistry::AccessResult::Tombstone) return 0;
    ManagedBlock block{};
    const auto q = QueryPointerImpl(pointer, &block);
    if (q == StormTakeover::BlockQueryResult::Rejected) { g_rejectedPointers.fetch_add(1, std::memory_order_relaxed); return 0; }
    if (q == StormTakeover::BlockQueryResult::Managed) {
        if (block.heapId != heapId || !IsManagedAccess(access) || !FreeManagedRaw(block)) return 0;
        AccountFree(guard, block);
        RecordManagedFree(StormApi::kOrdinalHeapFree, heapId, flags, pointer, block);
        return 1;
    }
    const int nativeSize = LeakProf::IsEnabled() ? CallNativeHeapSize(heapId, flags, pointer) : -1;
    const auto largeInfo = QueryNativeLarge(pointer);
    const int res = CallNativeHeapFree(heapId, flags, pointer);
    if (res) {
        ApplyNativeCounterCorrection(largeInfo);
        if (nativeSize >= 0) {
            LeakProf::RecordFree(pointer, static_cast<uint32_t>(nativeSize), LeakProf::AllocationDomain::Native,
                           MakeMetadata(heapId, flags, StormApi::kOrdinalHeapFree, LeakProf::BackendRoute::NativeStorm));
        }
    }
    NoteCall(StormApi::kOrdinalHeapFree, heapId, flags, LeakProf::BackendRoute::NativeStorm, LeakProf::DegradedReason::None, false, false, false);
    return res;
}

extern "C" void* __stdcall HookedFull_SMemHeapReAlloc(uint32_t heapId, uint32_t flags, void* pointer, uint32_t newSize) {
    ScopedHookDepth depth;
    if (!depth.IsOutermost()) return CallNativeHeapReAlloc(heapId, flags, pointer, newSize);

    StormHeapRegistry::Registry::OperationGuard guard;
    const auto access = AcquireHeap(heapId, false, nullptr, 0, &guard);
    if (access == StormHeapRegistry::AccessResult::Tombstone) return nullptr;
    constexpr uint16_t kOrd = StormApi::kOrdinalHeapReAlloc;
    const auto nativeMeta = MakeMetadata(heapId, flags, kOrd, LeakProf::BackendRoute::NativeStorm);

    if (!pointer) {
        const bool managed = ShouldManage(newSize) && IsManagedAccess(access);
        const bool protectFb = IsProtectMemoryEnabled() && managed;
        const bool attempted = !IsProtectMemoryEnabled() && managed;
        if (attempted) {
            ManagedAllocation alloc = AllocateManagedRaw(heapId, newSize, flags);
            if (alloc.pointer) {
                AccountAllocation(guard, alloc.block);
                const auto route = ProfilerRoute(alloc.block.route);
                NoteCall(kOrd, heapId, flags, route, LeakProf::DegradedReason::None, true, false, false);
                RecordReallocEvent(nullptr, alloc.pointer, 0, newSize, false, true, false, true, false, nativeMeta, MakeMetadata(heapId, flags, kOrd, route));
                return alloc.pointer;
            }
        }
        void* native = CallNativeHeapAlloc(heapId, flags, newSize);
        const auto reason = FallbackAllocReason(protectFb, attempted);
        const bool degraded = attempted || protectFb;
        NoteCall(kOrd, heapId, flags, LeakProf::BackendRoute::NativeStorm, reason, false, degraded, degraded, newSize);
        RecordReallocEvent(nullptr, native, 0, newSize, false, false, false, native != nullptr, false,
                           nativeMeta, MakeMetadata(heapId, flags, kOrd, LeakProf::BackendRoute::NativeStorm, reason, degraded, degraded));
        return native;
    }

    ManagedBlock oldBlock{};
    const auto q = QueryPointerImpl(pointer, &oldBlock);
    if (q == StormTakeover::BlockQueryResult::Rejected) { g_rejectedPointers.fetch_add(1, std::memory_order_relaxed); return nullptr; }
    if (q == StormTakeover::BlockQueryResult::Managed) {
        if (oldBlock.heapId != heapId || !IsManagedAccess(access)) return nullptr;
        const ReallocResult out = ReallocateManaged(oldBlock, guard, newSize, flags, true, 0, 0, nullptr, 0);
        const auto oldRoute = ProfilerRoute(oldBlock.route);
        const auto newRoute = out.newManaged ? ProfilerRoute(out.newBlock.route) : LeakProf::BackendRoute::NativeStorm;
        NoteCall(kOrd, heapId, flags, out.succeeded ? newRoute : oldRoute,
                 out.succeeded ? LeakProf::DegradedReason::None : LeakProf::DegradedReason::BackendOutOfMemory,
                 true, false, !out.succeeded, newSize);
        RecordReallocEvent(pointer, out.pointer, oldBlock.requestedSize, newSize, true, out.newManaged,
                           out.oldFreed, out.newAllocated, out.inPlace,
                           MakeMetadata(heapId, flags, kOrd, oldRoute), MakeMetadata(heapId, flags, kOrd, newRoute));
        return out.pointer;
    }

    const int oldSize = CallNativeHeapSize(heapId, flags, pointer);
    ReallocResult migrated{};
    const bool keepSmallZero = newSize == 0 && oldSize >= 0 && static_cast<uint32_t>(oldSize) < StormApi::kNativeLargeThreshold && !IsReallocShuffleEnabled();
    if (!keepSmallZero && oldSize >= 0 && IsManagedAccess(access) &&
        TryMigrateNativeToManaged(pointer, static_cast<uint32_t>(oldSize), newSize, flags, heapId, true, nullptr, 0, guard, &migrated)) {
        const auto route = ProfilerRoute(migrated.newBlock.route);
        NoteCall(kOrd, heapId, flags, route, LeakProf::DegradedReason::None, true, false, false);
        RecordReallocEvent(pointer, migrated.pointer, static_cast<uint32_t>(oldSize), newSize, false, true, true, true, false,
                           nativeMeta, MakeMetadata(heapId, flags, kOrd, route));
        return migrated.pointer;
    }
    const auto largeInfo = QueryNativeLarge(pointer);
    void* native = CallNativeHeapReAlloc(heapId, flags, pointer, newSize);
    const bool oldFreed = NativeReallocReleasedOldPointer(pointer, native, newSize, flags);
    if (oldFreed) ApplyNativeCounterCorrection(largeInfo);
    NoteCall(kOrd, heapId, flags, LeakProf::BackendRoute::NativeStorm, LeakProf::DegradedReason::None, false, false, false);
    RecordReallocEvent(pointer, native, oldSize >= 0 ? static_cast<uint32_t>(oldSize) : 0, newSize, false, false,
                       oldFreed, native != nullptr, native != nullptr && native == pointer, nativeMeta, nativeMeta);
    return native;
}

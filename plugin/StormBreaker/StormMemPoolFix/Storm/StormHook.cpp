#include "pch.h"
#include "StormHook.h"
#include "StormInternalUtils.h"
#include "Base/LeakProfiler.h"
#include "Base/Logger.h"
#include "Base/MemorySafety.h"
#include "MemoryPool.h"
#include "StormOffsets.h"
#include "StormApi.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <detours.h>
#include <mutex>

#ifndef STORMBREAKER_LARGE_ONLY
#define STORMBREAKER_LARGE_ONLY 0
#endif
#ifndef STORMBREAKER_LOCK_MEMORY_BACKEND
#define STORMBREAKER_LOCK_MEMORY_BACKEND 0
#endif

Storm_MemAlloc_t g_origStormAlloc = nullptr;
Storm_MemFree_t g_origStormFree = nullptr;
Storm_MemReAlloc_t g_origStormReAlloc = nullptr;
Storm_MemGetSize_t g_origStormGetSize = nullptr;

namespace StormHook { namespace Detail { alignas(64) std::atomic<bool> g_runtimeStatsEnabledFast{false}; } }

namespace {

using AllocDom = StormBreaker::LeakProfiler::AllocationDomain;
using StormInternalUtils::NativeLargeBlockInfo;
using StormInternalUtils::SaturatingSubtract;

std::mutex g_lifecycleMutex;
std::atomic<bool> g_initialized{false};
std::atomic<uint32_t> g_unsafeDepth{0};

constexpr size_t kStormNativeLargeBlockThreshold = 0xFE7C;
constexpr uint32_t kFreedHeaderCookie = 0x46524545u;
constexpr uint16_t kFreedHeaderTag = 0x4652u;
#if STORMBREAKER_LOCK_MEMORY_BACKEND
constexpr MemoryPool::BackendRoute kManagedHookRoute = MemoryPool::BackendRoute::Tlsf;
#else
constexpr MemoryPool::BackendRoute kManagedHookRoute = MemoryPool::BackendRoute::Automatic;
#endif

struct alignas(64) FastPathControl {
    std::atomic<bool> shutdownMode{false};
    std::atomic<size_t> largeBlockThreshold{kStormNativeLargeBlockThreshold};
    std::atomic<DWORD> shutdownThreadId{0};
    std::atomic<uintptr_t> nativeDebugMemoryFlag{0};
    std::atomic<uintptr_t> nativeProtectMemoryFlag{0};
    std::atomic<bool> nativeLargeCounterBypassLatchedOff{false};
};
FastPathControl g_fastControl{};

StormInternalUtils::RecentFreedRing<4096, 4, 0x0Fu, sizeof(StormAllocHeader)> g_freedRing{};

alignas(64) std::atomic<size_t> g_totalAllocatedBlocks{0};
std::atomic<size_t> g_totalAllocatedBytes{0};
std::atomic<size_t> g_totalFreedBlocks{0};
std::atomic<size_t> g_totalFreedBytes{0};
std::atomic<size_t> g_liveManagedBlocks{0};
std::atomic<size_t> g_liveManagedBytes{0};
std::atomic<size_t> g_managedAllocationFailures{0};
std::atomic<uint64_t> g_hookAllocCalls{0};
std::atomic<uint64_t> g_hookFreeCalls{0};
std::atomic<uint64_t> g_hookReallocCalls{0};
std::atomic<uint64_t> g_hookGetSizeCalls{0};
std::atomic<uint64_t> g_hookBypassCalls{0};
std::atomic<uint64_t> g_hookFailures{0};
std::atomic<uint64_t> g_nativeAllocations{0};
std::atomic<uint64_t> g_nativeFrees{0};
std::atomic<uint64_t> g_nativeAllocatedBytes{0};
std::atomic<uint64_t> g_fallbackAllocations{0};
std::atomic<uint64_t> g_rejectedManagedPointers{0};

thread_local bool tls_inHook = false;
thread_local void* tls_rejectedManagedProbe = nullptr;

template <typename T>
void AddRuntimeStat(std::atomic<T>& counter, T value = static_cast<T>(1)) noexcept {
    if (StormHook::IsRuntimeStatsEnabledFast()) counter.fetch_add(value, std::memory_order_relaxed);
}

inline bool MinimalLargeHookPathEnabled() noexcept {
#if defined(STORMBREAKER_TESTING) || !STORMBREAKER_LARGE_ONLY
    return false;
#else
    return !StormHook::IsRuntimeStatsEnabledFast() &&
           !g_fastControl.shutdownMode.load(std::memory_order_acquire) &&
           !StormBreaker::LeakProfiler::IsEnabledFast();
#endif
}

struct ScopedHookFlag {
    bool prev;
    ScopedHookFlag() noexcept : prev(tls_inHook) { tls_inHook = true; }
    ~ScopedHookFlag() noexcept { tls_inHook = prev; }
    ScopedHookFlag(const ScopedHookFlag&) = delete;
    ScopedHookFlag& operator=(const ScopedHookFlag&) = delete;
};

size_t QueryNativeSizeForProfiler(void* ptr, const char* name, int argList) noexcept {
    if (!ptr || !g_origStormGetSize) return 0;
    __try {
        const int sz = g_origStormGetSize(ptr, name, argList);
        return sz > 0 ? static_cast<size_t>(sz) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

void RecordReallocProfile(bool enabled, void* oldPtr, void* newPtr, size_t oldSize, size_t newSize,
                          bool oldFreed, bool newAlloc, bool inPlace, AllocDom oldDomain, AllocDom newDomain) noexcept {
    if (!enabled) return;
    StormBreaker::LeakProfiler::ReallocOutcome o{};
    o.oldPointer = oldPtr; o.newPointer = newPtr; o.oldSize = oldSize; o.newSize = newSize;
    o.oldFreed = oldFreed; o.newAllocated = newAlloc; o.inPlace = inPlace;
    o.domain = oldDomain; o.newDomain = newDomain;
    StormBreaker::LeakProfiler::RecordReallocOutcome(o);
}

} // namespace

namespace SEH_Helpers {
thread_local DWORD g_lastExceptionCode = 0;

BOOL SafeMemCopy_SEH(void* dst, const void* src, size_t size) {
    if (!dst || !src || size == 0) return FALSE;
    DWORD code = 0;
    if (StormInternalUtils::SafeMemCopyBytes(dst, src, size, &code)) return TRUE;
    g_lastExceptionCode = code;
    return FALSE;
}

void* CallOrigStormAlloc_SEH(int ecx, int edx, size_t size, const char* name, DWORD srcLine, DWORD flags) {
    __try { return g_origStormAlloc ? g_origStormAlloc(ecx, edx, size, name, srcLine, flags) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_lastExceptionCode = GetExceptionCode(); return nullptr; }
}

int CallOrigStormFree_SEH(void* ptr, const char* name, int argList, DWORD flags) {
    __try { return g_origStormFree ? g_origStormFree(ptr, name, argList, flags) : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_lastExceptionCode = GetExceptionCode(); return 0; }
}

int CallOrigStormGetSize_SEH(void* ptr, const char* name, int argList) {
    __try { return g_origStormGetSize ? g_origStormGetSize(ptr, name, argList) : -1; }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_lastExceptionCode = GetExceptionCode(); return -1; }
}

void* CallOrigStormReAlloc_SEH(int ecx, int edx, void* oldPtr, size_t newSize, const char* name, DWORD srcLine, DWORD flags) {
    __try { return g_origStormReAlloc ? g_origStormReAlloc(ecx, edx, oldPtr, newSize, name, srcLine, flags) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_lastExceptionCode = GetExceptionCode(); return nullptr; }
}

DWORD GetLastExceptionCode() { return g_lastExceptionCode; }
void ClearLastExceptionCode() { g_lastExceptionCode = 0; }
} // namespace SEH_Helpers

namespace {
BOOL CopyManagedMemory(void* dst, const void* src, size_t size) {
    if (!MemoryPool::IsLatencyTrackingEnabled()) return SEH_Helpers::SafeMemCopy_SEH(dst, src, size);
    const auto start = std::chrono::steady_clock::now();
    const BOOL res = SEH_Helpers::SafeMemCopy_SEH(dst, src, size);
    const uint64_t ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    MemoryPool::RecordCopyLatency(ns);
    return res;
}
} // namespace

namespace StormHook_Internal {

static inline bool ShouldBypassHooks() noexcept {
    if (!g_fastControl.shutdownMode.load(std::memory_order_acquire)) return false;
    const DWORD owner = g_fastControl.shutdownThreadId.load(std::memory_order_acquire);
    return owner == 0 || owner != GetCurrentThreadId();
}

void ForgetFreedPointer(void* userPtr) noexcept {
    g_freedRing.Forget(userPtr);
    if (tls_rejectedManagedProbe == userPtr) tls_rejectedManagedProbe = nullptr;
}

void RememberFreedPointer(void* userPtr) noexcept { g_freedRing.Remember(userPtr); }
inline bool IsRecentlyFreedPointer(void* userPtr) noexcept { return g_freedRing.Contains(userPtr); }

inline void ForgetFreedPointerIfInEnvelope(void* userPtr) noexcept {
    g_freedRing.ForgetIfInEnvelope(userPtr);
    if (tls_rejectedManagedProbe == userPtr) tls_rejectedManagedProbe = nullptr;
}

bool HeaderHasManagedMarker(const StormAllocHeader& hdr) noexcept {
    const uint32_t magic = hdr.magic.load(std::memory_order_acquire);
    const uint32_t sizeCookie = UnpackStormHeaderSizeCookie(hdr.sizeAndCookie.load(std::memory_order_acquire));
    const bool hdrOk = hdr.headerSize == sizeof(StormAllocHeader);
    return magic == STORMBREAKER_MAGIC ||
           (hdrOk && hdr.rejectTag == kStormBreakerRejectTag) ||
           (hdrOk && sizeCookie == kFreedHeaderCookie && hdr.rejectTag == kFreedHeaderTag);
}

bool HasManagedHeaderMarker(void* userPtr) noexcept {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(userPtr);
    if (!userPtr || addr < sizeof(StormAllocHeader) || (addr & 0x0Fu) != 0) return false;
    if (!MemoryPool::FastFilter::MayOwnAddressFast(userPtr)) return false;
    __try {
        const auto* hdr = reinterpret_cast<const StormAllocHeader*>(static_cast<const uint8_t*>(userPtr) - sizeof(StormAllocHeader));
        return HeaderHasManagedMarker(*hdr);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool IsRejectedManagedPointer(void* userPtr) {
    return tls_rejectedManagedProbe == userPtr || HasManagedHeaderMarker(userPtr) || IsRecentlyFreedPointer(userPtr);
}

bool IsRejectedAfterManagedProbe(void* userPtr) noexcept {
    return tls_rejectedManagedProbe == userPtr || IsRecentlyFreedPointer(userPtr);
}

void NoteRejectedManagedPointer(void* userPtr, const char* op) {
    tls_rejectedManagedProbe = userPtr;
    AddRuntimeStat(g_hookFailures);
    const uint64_t count = g_rejectedManagedPointers.fetch_add(1, std::memory_order_relaxed) + 1;
    if (count <= 4 || (count & (count - 1)) == 0) {
        Logger::GetInstance().LogWarning("StormHook: 拒绝将已释放或损坏的托管指针交给 Storm: op=%s, ptr=%p, count=%llu",
                                         op ? op : "unknown", userPtr, static_cast<unsigned long long>(count));
    }
}

void SetupStormTlsfHeader(void* userPtr, size_t size) {
    if (!userPtr) return;
    auto* hdr = reinterpret_cast<StormAllocHeader*>(static_cast<uint8_t*>(userPtr) - sizeof(StormAllocHeader));
    ForgetFreedPointer(userPtr);
    const uint32_t sz32 = static_cast<uint32_t>(size);
    hdr->sizeAndCookie.store(PackStormHeaderSizeAndCookie(sz32, sz32 ^ kStormBreakerCookie), std::memory_order_release);
    hdr->headerSize = sizeof(StormAllocHeader);
    hdr->rejectTag = kStormBreakerRejectTag;
    hdr->magic.store(STORMBREAKER_MAGIC, std::memory_order_release);

    g_liveManagedBlocks.fetch_add(1, std::memory_order_relaxed);
    g_liveManagedBytes.fetch_add(size, std::memory_order_relaxed);
    AddRuntimeStat(g_totalAllocatedBlocks);
    AddRuntimeStat(g_totalAllocatedBytes, size);
}

bool QueryManagedBlock(void* userPtr, StormAllocHeader** outHdr, size_t* outSize) {
    tls_rejectedManagedProbe = nullptr;
    if (!userPtr) return false;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(userPtr);
    if (addr < sizeof(StormAllocHeader) || (addr & 0x0Fu) != 0) return false;
    if (!MemoryPool::FastFilter::MayOwnAddressFast(userPtr) || IsRecentlyFreedPointer(userPtr)) {
        if (IsRecentlyFreedPointer(userPtr)) tls_rejectedManagedProbe = userPtr;
        return false;
    }

    __try {
        auto* hdr = reinterpret_cast<StormAllocHeader*>(static_cast<uint8_t*>(userPtr) - sizeof(StormAllocHeader));
        if (hdr->magic.load(std::memory_order_acquire) != STORMBREAKER_MAGIC) {
            if (HeaderHasManagedMarker(*hdr)) tls_rejectedManagedProbe = userPtr;
            return false;
        }
        if (hdr->rejectTag != kStormBreakerRejectTag || hdr->headerSize != sizeof(StormAllocHeader)) {
            tls_rejectedManagedProbe = userPtr;
            return false;
        }
        const uint64_t packed = hdr->sizeAndCookie.load(std::memory_order_acquire);
        const uint32_t reqSize = UnpackStormHeaderRequestedSize(packed);
        if ((reqSize ^ kStormBreakerCookie) != UnpackStormHeaderSizeCookie(packed)) {
            tls_rejectedManagedProbe = userPtr;
            return false;
        }
        if (outHdr) *outHdr = hdr;
        if (outSize) *outSize = reqSize;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void PoisonManagedHeader(StormAllocHeader* hdr) {
    if (!hdr) return;
    if (hdr->magic.load(std::memory_order_acquire) == STORMBREAKER_MAGIC) {
        const uint32_t reqSize = UnpackStormHeaderRequestedSize(hdr->sizeAndCookie.load(std::memory_order_acquire));
        SaturatingSubtract(g_liveManagedBlocks, size_t{1});
        SaturatingSubtract(g_liveManagedBytes, static_cast<size_t>(reqSize));
        AddRuntimeStat(g_totalFreedBlocks);
        AddRuntimeStat(g_totalFreedBytes, static_cast<size_t>(reqSize));
    }
    hdr->magic.store(0xDEADDEADu, std::memory_order_release);
    hdr->sizeAndCookie.store(PackStormHeaderSizeAndCookie(0u, kFreedHeaderCookie), std::memory_order_release);
    hdr->headerSize = sizeof(StormAllocHeader);
    hdr->rejectTag = kFreedHeaderTag;
}

void* AllocateManagedBlock(size_t size, const char* name, DWORD srcLine, DWORD flags) {
    constexpr size_t hdrSize = sizeof(StormAllocHeader);
    if (size > SIZE_MAX - hdrSize) return nullptr;
    const size_t totalNeeded = size + hdrSize;
    void* poolBlock = MemoryPool::AllocateAlignedKnownSize(totalNeeded, 16);
    if (!poolBlock) {
        const size_t count = g_managedAllocationFailures.fetch_add(1, std::memory_order_relaxed) + 1;
        if (count <= 4 || (count & (count - 1)) == 0) {
            Logger::GetInstance().LogWarning("StormHook: 托管分配失败 size=%zu，回退 Storm (累计=%zu)", totalNeeded, count);
        }
        return nullptr;
    }
    uint8_t* userPtr = static_cast<uint8_t*>(poolBlock) + hdrSize;
    SetupStormTlsfHeader(userPtr, size);
    if (flags & StormApi::kFlagZeroMemory) std::memset(userPtr, 0, size);
    if (!StormHook::IsInUnsafePeriod()) {
        MemorySafety::GetInstance().RegisterMemoryBlock(poolBlock, userPtr, size, name, srcLine);
    }
    if (size >= 1024 * 1024) {
        Logger::GetInstance().LogDebug("分配大块: user=%p, size=%zu MB", userPtr, size / (1024 * 1024));
    }
    return userPtr;
}

bool ValidateLiveManagedHeader(void* rawPtr, size_t usableSize, void* expectedUser, size_t expectedSize) noexcept {
    if (!rawPtr || usableSize < sizeof(StormAllocHeader) || expectedSize > usableSize - sizeof(StormAllocHeader)) return false;
    if (static_cast<uint8_t*>(rawPtr) + sizeof(StormAllocHeader) != static_cast<uint8_t*>(expectedUser)) return false;
    auto* hdr = reinterpret_cast<StormAllocHeader*>(rawPtr);
    const uint64_t packed = hdr->sizeAndCookie.load(std::memory_order_acquire);
    const uint32_t reqSize = UnpackStormHeaderRequestedSize(packed);
    return hdr->magic.load(std::memory_order_acquire) == STORMBREAKER_MAGIC &&
           hdr->rejectTag == kStormBreakerRejectTag &&
           hdr->headerSize == sizeof(StormAllocHeader) &&
           (reqSize ^ kStormBreakerCookie) == UnpackStormHeaderSizeCookie(packed) &&
           reqSize == expectedSize;
}

struct ConditionalHookFreeContext { void* expectedUser; size_t expectedOrigSize; };
struct ConditionalHookInPlaceContext { void* expectedUser; size_t expectedOldSize; size_t newSize; DWORD flags; };

bool ValidateAndPoisonManagedHookFree(void* rawPtr, size_t usableSize, void* context) noexcept {
    auto* ctx = static_cast<ConditionalHookFreeContext*>(context);
    if (!ctx || !ValidateLiveManagedHeader(rawPtr, usableSize, ctx->expectedUser, ctx->expectedOrigSize)) return false;
    RememberFreedPointer(ctx->expectedUser);
    PoisonManagedHeader(reinterpret_cast<StormAllocHeader*>(rawPtr));
    MemorySafety::GetInstance().TryUnregisterBlock(ctx->expectedUser);
    return true;
}

bool ValidateManagedHookInPlace(void* rawPtr, size_t usableSize, void* context) noexcept {
    auto* ctx = static_cast<ConditionalHookInPlaceContext*>(context);
    return ctx && ValidateLiveManagedHeader(rawPtr, usableSize, ctx->expectedUser, ctx->expectedOldSize);
}

void CommitManagedHookInPlace(void* rawPtr, size_t /*newUsableSize*/, void* context) noexcept {
    auto* ctx = static_cast<ConditionalHookInPlaceContext*>(context);
    auto* hdr = reinterpret_cast<StormAllocHeader*>(rawPtr);
    if (ctx->newSize > ctx->expectedOldSize && (ctx->flags & StormApi::kFlagZeroMemory) != 0) {
        std::memset(static_cast<uint8_t*>(ctx->expectedUser) + ctx->expectedOldSize, 0, ctx->newSize - ctx->expectedOldSize);
    }
    const uint32_t sz32 = static_cast<uint32_t>(ctx->newSize);
    hdr->sizeAndCookie.store(PackStormHeaderSizeAndCookie(sz32, sz32 ^ kStormBreakerCookie), std::memory_order_release);
}

bool FreeManagedBlock(void* ptr, StormAllocHeader* hdr, size_t origSize) {
    if (!ptr || !hdr || origSize > SIZE_MAX - sizeof(StormAllocHeader)) return false;
    void* actualPtr = static_cast<uint8_t*>(ptr) - sizeof(StormAllocHeader);
    ConditionalHookFreeContext ctx{ptr, origSize};
    if (!MemoryPool::FreeRoutedConditional(actualPtr, origSize + sizeof(StormAllocHeader), kManagedHookRoute,
                                           &ValidateAndPoisonManagedHookFree, &ctx, nullptr)) {
        tls_rejectedManagedProbe = ptr;
        return false;
    }
    if (origSize >= 1024 * 1024) {
        Logger::GetInstance().LogDebug("释放大块: ptr=%p, size=%zu MB", ptr, origSize / (1024 * 1024));
    }
    return true;
}

void FreeNewlyAllocatedManaged(void* ptr) {
    StormAllocHeader* hdr = nullptr;
    size_t sz = 0;
    if (QueryManagedBlock(ptr, &hdr, &sz)) FreeManagedBlock(ptr, hdr, sz);
}

inline bool NativeReallocReleasedOldPointer(void* oldPtr, void* newPtr, size_t newSize, DWORD flags) noexcept {
    return StormInternalUtils::NativeReallocReleasedOldPointer(oldPtr, newPtr, newSize, flags, StormApi::kFlagNoMove);
}

__declspec(noinline) NativeLargeBlockInfo QueryNativeLargeBlockForCounterFix(void* userPtr) noexcept {
    return gStormDllBase ? StormInternalUtils::QueryNativeLargeBlock(userPtr, kStormNativeLargeBlockThreshold)
                         : NativeLargeBlockInfo{};
}

void ApplyNativeLargeFreeCounterCorrection(const NativeLargeBlockInfo& info) {
    if (!info.valid || info.counterCorrection == 0 || gStormDllBase == 0) return;
    DWORD code = 0;
    auto* counter = reinterpret_cast<volatile LONG*>(gStormDllBase + OFFSET_g_TotalAllocatedMemory);
    if (!StormInternalUtils::SubtractVolatileCounter32(counter, info.counterCorrection, &code)) {
        Logger::GetInstance().LogWarning("Storm native 大块计数修正失败: size=%u, correction=%u, code=0x%08X",
                                         info.actualSize, info.counterCorrection, code);
    }
}

inline void ObserveNativeMemoryFlagsForLatch() noexcept {
    if (g_fastControl.nativeLargeCounterBypassLatchedOff.load(std::memory_order_acquire)) return;
    const auto* dbg = reinterpret_cast<const volatile uint32_t*>(g_fastControl.nativeDebugMemoryFlag.load(std::memory_order_acquire));
    const auto* prot = reinterpret_cast<const volatile uint32_t*>(g_fastControl.nativeProtectMemoryFlag.load(std::memory_order_acquire));
    if (dbg && prot && (*dbg != 0u || *prot != 0u)) {
        g_fastControl.nativeLargeCounterBypassLatchedOff.store(true, std::memory_order_release);
    }
}

inline bool CanBypassNativeLargeCounterCheck(const void* ptr) noexcept {
    if ((reinterpret_cast<uintptr_t>(ptr) & 0xFFFFu) == 0x10u ||
        g_fastControl.nativeLargeCounterBypassLatchedOff.load(std::memory_order_acquire)) return false;
    const auto* dbg = reinterpret_cast<const volatile uint32_t*>(g_fastControl.nativeDebugMemoryFlag.load(std::memory_order_acquire));
    const auto* prot = reinterpret_cast<const volatile uint32_t*>(g_fastControl.nativeProtectMemoryFlag.load(std::memory_order_acquire));
    if (!dbg || !prot) return false;
    if (*dbg != 0u || *prot != 0u) {
        g_fastControl.nativeLargeCounterBypassLatchedOff.store(true, std::memory_order_release);
        return false;
    }
    return true;
}

#if defined(__SANITIZE_ADDRESS__)
__declspec(no_sanitize_address)
#endif
__declspec(noinline) int FastFreeNativeWithCounterCheck_SEH(void* ptr, const char* name, int argList, DWORD flags) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    const bool canProbe = addr >= 16u && (addr & 0x07u) == 0;
    NativeLargeBlockInfo info{};
    int result = 0;
    __try {
        if (canProbe && ((*(static_cast<const uint8_t*>(ptr) - 5) & 0x08u) != 0)) {
            info = QueryNativeLargeBlockForCounterFix(ptr);
        }
        result = g_origStormFree(ptr, name, argList, flags);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    if (result != 0 && info.valid) ApplyNativeLargeFreeCounterCorrection(info);
    return result;
}

#if defined(__SANITIZE_ADDRESS__)
__declspec(no_sanitize_address)
#endif
__declspec(noinline) void* FastReAllocNativeWithCounterCheck_SEH(int ecx, int edx, void* oldPtr, size_t newSize,
                                                                 const char* name, DWORD srcLine, DWORD flags) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(oldPtr);
    const bool canProbe = addr >= 16u && (addr & 0x07u) == 0;
    NativeLargeBlockInfo info{};
    void* result = nullptr;
    __try {
        if (canProbe && ((*(static_cast<const uint8_t*>(oldPtr) - 5) & 0x08u) != 0)) {
            info = QueryNativeLargeBlockForCounterFix(oldPtr);
        }
        result = g_origStormReAlloc(ecx, edx, oldPtr, newSize, name, srcLine, flags);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    if (info.valid && NativeReallocReleasedOldPointer(oldPtr, result, newSize, flags)) {
        ApplyNativeLargeFreeCounterCorrection(info);
    }
    ForgetFreedPointerIfInEnvelope(result);
    return result;
}

void RecordNativeAllocationSuccess(void* result, size_t size, bool recordProfiler) noexcept {
    ForgetFreedPointerIfInEnvelope(result);
    if (size >= kStormNativeLargeBlockThreshold) ObserveNativeMemoryFlagsForLatch();
    AddRuntimeStat(g_nativeAllocations);
    AddRuntimeStat(g_nativeAllocatedBytes, static_cast<uint64_t>(size));
    if (recordProfiler) StormBreaker::LeakProfiler::RecordAlloc(result, size, AllocDom::Native);
}

int InvokeOrigStormFreeLogged(void* ptr, const char* name, int argList, DWORD flags,
                              bool profilerEnabled, bool applyCounterFix, const char* tag) {
    const size_t nativeSize = profilerEnabled ? QueryNativeSizeForProfiler(ptr, name, argList) : 0;
    const auto largeInfo = (applyCounterFix && !CanBypassNativeLargeCounterCheck(ptr))
                               ? QueryNativeLargeBlockForCounterFix(ptr) : NativeLargeBlockInfo{};
    SEH_Helpers::ClearLastExceptionCode();
    const int result = SEH_Helpers::CallOrigStormFree_SEH(ptr, name, argList, flags);
    const DWORD code = SEH_Helpers::GetLastExceptionCode();
    if (code == 0 && result != 0 && ptr) {
        if (applyCounterFix) ApplyNativeLargeFreeCounterCorrection(largeInfo);
        AddRuntimeStat(g_nativeFrees);
        if (profilerEnabled) StormBreaker::LeakProfiler::RecordFree(ptr, nativeSize, AllocDom::Native);
    }
    if (code != 0) {
        AddRuntimeStat(g_hookFailures);
        Logger::GetInstance().LogError("Storm原始释放函数异常%s: ptr=%p, code=0x%08X", tag, ptr, code);
        SEH_Helpers::ClearLastExceptionCode();
    }
    return result;
}

void EnterUnsafePeriod() {
    if (g_unsafeDepth.fetch_add(1, std::memory_order_acq_rel) == 0) Logger::GetInstance().LogDebug("进入不安全期");
}

void ExitUnsafePeriod() {
    uint32_t cur = g_unsafeDepth.load(std::memory_order_acquire);
    while (cur != 0) {
        if (g_unsafeDepth.compare_exchange_weak(cur, cur - 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
            if (cur == 1) Logger::GetInstance().LogDebug("退出不安全期");
            return;
        }
    }
    Logger::GetInstance().LogWarning("忽略未配对的不安全期退出");
}

} // namespace StormHook_Internal

namespace StormHook {

bool Initialize() {
    std::lock_guard<std::mutex> lock(g_lifecycleMutex);
    if (g_initialized.load(std::memory_order_acquire)) return true;
    Logger::GetInstance().LogInfo("初始化StormHook系统...");
    if (!MemoryPool::Initialize()) { Logger::GetInstance().LogError("内存池初始化失败"); return false; }
    if (!MemorySafety::GetInstance().Initialize()) {
        Logger::GetInstance().LogError("内存安全系统初始化失败");
        MemoryPool::Shutdown();
        return false;
    }
    Logger::GetInstance().LogInfo("大块拦截阈值: %zu KiB", GetLargeBlockThreshold() / 1024);

    g_fastControl.shutdownMode.store(false, std::memory_order_release);
    g_fastControl.shutdownThreadId.store(0, std::memory_order_release);
    g_fastControl.nativeDebugMemoryFlag.store(0, std::memory_order_release);
    g_fastControl.nativeProtectMemoryFlag.store(0, std::memory_order_release);
    g_fastControl.nativeLargeCounterBypassLatchedOff.store(false, std::memory_order_release);
    g_totalAllocatedBlocks.store(0, std::memory_order_relaxed);
    g_totalAllocatedBytes.store(0, std::memory_order_relaxed);
    g_totalFreedBlocks.store(0, std::memory_order_relaxed);
    g_totalFreedBytes.store(0, std::memory_order_relaxed);
    g_liveManagedBlocks.store(0, std::memory_order_relaxed);
    g_liveManagedBytes.store(0, std::memory_order_relaxed);
    g_managedAllocationFailures.store(0, std::memory_order_relaxed);
    g_hookAllocCalls.store(0, std::memory_order_relaxed);
    g_hookFreeCalls.store(0, std::memory_order_relaxed);
    g_hookReallocCalls.store(0, std::memory_order_relaxed);
    g_hookGetSizeCalls.store(0, std::memory_order_relaxed);
    g_hookBypassCalls.store(0, std::memory_order_relaxed);
    g_hookFailures.store(0, std::memory_order_relaxed);
    g_nativeAllocations.store(0, std::memory_order_relaxed);
    g_nativeFrees.store(0, std::memory_order_relaxed);
    g_nativeAllocatedBytes.store(0, std::memory_order_relaxed);
    g_fallbackAllocations.store(0, std::memory_order_relaxed);
    g_rejectedManagedPointers.store(0, std::memory_order_relaxed);
    g_freedRing.Reset();
    g_initialized.store(true, std::memory_order_release);
    Logger::GetInstance().LogInfo("StormHook系统初始化完成");
    return true;
}

void Shutdown() {
    std::lock_guard<std::mutex> lock(g_lifecycleMutex);
    if (!g_initialized.exchange(false, std::memory_order_acq_rel) ||
        g_fastControl.shutdownMode.load(std::memory_order_acquire)) return;
    Logger::GetInstance().LogInfo("关闭StormHook系统...");
    g_fastControl.shutdownThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    g_fastControl.shutdownMode.store(true, std::memory_order_release);
    g_fastControl.nativeDebugMemoryFlag.store(0, std::memory_order_release);
    g_fastControl.nativeProtectMemoryFlag.store(0, std::memory_order_release);
    g_fastControl.nativeLargeCounterBypassLatchedOff.store(false, std::memory_order_release);
    Logger::GetInstance().LogInfo("StormHook系统已关闭");
}

bool IsOurBlock(void* userPtr) {
    return userPtr && g_initialized.load(std::memory_order_acquire) &&
           StormHook_Internal::QueryManagedBlock(userPtr, nullptr, nullptr);
}

bool IsInUnsafePeriod() { return g_unsafeDepth.load(std::memory_order_acquire) != 0; }
size_t GetLargeBlockThreshold() { return g_fastControl.largeBlockThreshold.load(std::memory_order_acquire); }

void ConfigureNativeMemoryFlags(const volatile uint32_t* dbg, const volatile uint32_t* prot) noexcept {
    if (!dbg || !prot) {
        g_fastControl.nativeDebugMemoryFlag.store(0, std::memory_order_release);
        g_fastControl.nativeProtectMemoryFlag.store(0, std::memory_order_release);
        return;
    }
    g_fastControl.nativeDebugMemoryFlag.store(reinterpret_cast<uintptr_t>(const_cast<uint32_t*>(dbg)), std::memory_order_release);
    g_fastControl.nativeProtectMemoryFlag.store(reinterpret_cast<uintptr_t>(const_cast<uint32_t*>(prot)), std::memory_order_release);
    if (*dbg != 0u || *prot != 0u) g_fastControl.nativeLargeCounterBypassLatchedOff.store(true, std::memory_order_release);
}

void* AllocateMemory(size_t size, const char* name, DWORD srcLine, DWORD flags) {
    if (!g_initialized.load(std::memory_order_acquire) || tls_inHook ||
        size < g_fastControl.largeBlockThreshold.load(std::memory_order_acquire) || IsInUnsafePeriod()) return nullptr;
    ScopedHookFlag guard;
    return StormHook_Internal::AllocateManagedBlock(size, name, srcLine, flags);
}

bool FreeMemory(void* ptr) {
    if (!ptr || !g_initialized.load(std::memory_order_acquire) || tls_inHook) return false;
    ScopedHookFlag guard;
    StormAllocHeader* hdr = nullptr;
    size_t origSize = 0;
    return StormHook_Internal::QueryManagedBlock(ptr, &hdr, &origSize) &&
           StormHook_Internal::FreeManagedBlock(ptr, hdr, origSize);
}

ManagedReallocResult TryReallocMemory(void* oldPtr, size_t newSize, const char* name, DWORD srcLine, DWORD flags) {
    ManagedReallocResult result{};
    if (!g_initialized.load(std::memory_order_acquire) || tls_inHook) return result;
    if (!oldPtr) {
        if (void* alloc = AllocateMemory(newSize, name, srcLine, flags)) {
            result.disposition = ManagedReallocDisposition::Succeeded;
            result.pointer = alloc;
        } else if (newSize >= GetLargeBlockThreshold() && !IsInUnsafePeriod()) {
            result.disposition = ManagedReallocDisposition::Failed;
        }
        return result;
    }

    ScopedHookFlag guard;
    StormAllocHeader* hdr = nullptr;
    size_t oldSize = 0;
    if (!StormHook_Internal::QueryManagedBlock(oldPtr, &hdr, &oldSize)) {
        if (StormHook_Internal::IsRejectedAfterManagedProbe(oldPtr)) {
            StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
            result.disposition = ManagedReallocDisposition::Failed;
        }
        return result;
    }

    if (newSize == 0) {
        if (flags & StormApi::kFlagNoMove) { result.disposition = ManagedReallocDisposition::Failed; return result; }
        if (StormHook_Internal::FreeManagedBlock(oldPtr, hdr, oldSize)) {
            result.disposition = ManagedReallocDisposition::Freed;
        } else {
            StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
            result.disposition = ManagedReallocDisposition::Failed;
        }
        return result;
    }

    const bool noMove = (flags & StormApi::kFlagNoMove) != 0;
    if (!noMove && newSize < GetLargeBlockThreshold()) return {ManagedReallocDisposition::Failed, nullptr};

    // Always try fast in-place shrink/expand before falling back to Allocate+Copy+Free
    // (eliminates multi-MB memcpy and temporary 2x 32-bit VA peak on war3map.j / MPQ / JASS buffers).
    constexpr size_t hdrSize = sizeof(StormAllocHeader);
    if (newSize <= SIZE_MAX - hdrSize) {
        StormHook_Internal::ConditionalHookInPlaceContext ctx{oldPtr, oldSize, newSize, flags};
        if (MemoryPool::ReallocateInPlaceRouted(
                static_cast<uint8_t*>(oldPtr) - hdrSize, oldSize + hdrSize, newSize + hdrSize, newSize + hdrSize,
                kManagedHookRoute, nullptr, &StormHook_Internal::ValidateManagedHookInPlace,
                &StormHook_Internal::CommitManagedHookInPlace, &ctx) == MemoryPool::InPlaceReallocateStatus::Succeeded) {
            if (newSize > oldSize) g_liveManagedBytes.fetch_add(newSize - oldSize, std::memory_order_relaxed);
            else SaturatingSubtract(g_liveManagedBytes, oldSize - newSize);
            auto& safety = MemorySafety::GetInstance();
            safety.TryUnregisterBlock(oldPtr);
            if (!IsInUnsafePeriod()) safety.RegisterMemoryBlock(static_cast<uint8_t*>(oldPtr) - hdrSize, oldPtr, newSize, name, srcLine);
            return {ManagedReallocDisposition::Succeeded, oldPtr};
        }
    }
    if (noMove) {
        result.disposition = ManagedReallocDisposition::Failed;
        return result;
    }

    void* newPtr = StormHook_Internal::AllocateManagedBlock(newSize, name, srcLine, flags);
    if (!newPtr) return {ManagedReallocDisposition::Failed, nullptr};

    if (!CopyManagedMemory(newPtr, oldPtr, (std::min)(oldSize, newSize))) {
        Logger::GetInstance().LogError("重分配数据复制失败");
        StormHook_Internal::FreeNewlyAllocatedManaged(newPtr);
        return {ManagedReallocDisposition::Failed, nullptr};
    }
    if (!StormHook_Internal::FreeManagedBlock(oldPtr, hdr, oldSize)) {
        StormHook_Internal::FreeNewlyAllocatedManaged(newPtr);
        StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
        return {ManagedReallocDisposition::Failed, nullptr};
    }
    return {ManagedReallocDisposition::Succeeded, newPtr};
}

size_t GetManagedBlockCount() { return g_liveManagedBlocks.load(std::memory_order_relaxed); }
size_t GetTotalManagedSize() { return g_liveManagedBytes.load(std::memory_order_relaxed); }
void SetRuntimeStatsEnabled(bool enabled) { Detail::g_runtimeStatsEnabledFast.store(enabled, std::memory_order_release); }
bool IsRuntimeStatsEnabled() { return Detail::g_runtimeStatsEnabledFast.load(std::memory_order_acquire); }

RuntimeStats GetRuntimeStats() {
    RuntimeStats s{};
    s.allocCalls = g_hookAllocCalls.load(std::memory_order_relaxed);
    s.freeCalls = g_hookFreeCalls.load(std::memory_order_relaxed);
    s.reallocCalls = g_hookReallocCalls.load(std::memory_order_relaxed);
    s.getSizeCalls = g_hookGetSizeCalls.load(std::memory_order_relaxed);
    s.bypassCalls = g_hookBypassCalls.load(std::memory_order_relaxed);
    s.failures = g_hookFailures.load(std::memory_order_relaxed);
    s.managedAllocations = g_totalAllocatedBlocks.load(std::memory_order_relaxed);
    s.managedFrees = g_totalFreedBlocks.load(std::memory_order_relaxed);
    s.nativeAllocations = g_nativeAllocations.load(std::memory_order_relaxed);
    s.nativeFrees = g_nativeFrees.load(std::memory_order_relaxed);
    s.nativeAllocatedBytes = g_nativeAllocatedBytes.load(std::memory_order_relaxed);
    s.fallbackAllocations = g_fallbackAllocations.load(std::memory_order_relaxed);
    s.managedAllocationFailures = g_managedAllocationFailures.load(std::memory_order_relaxed);
    return s;
}

} // namespace StormHook

void* __fastcall Hooked_Storm_MemAlloc(int ecx, int edx, size_t size, const char* name, DWORD srcLine, DWORD flags) {
#if STORMBREAKER_LARGE_ONLY || defined(STORMBREAKER_TESTING)
    if (MinimalLargeHookPathEnabled() && size < g_fastControl.largeBlockThreshold.load(std::memory_order_relaxed)) {
        void* res = g_origStormAlloc ? g_origStormAlloc(ecx, edx, size, name, srcLine, flags) : nullptr;
        StormHook_Internal::ForgetFreedPointerIfInEnvelope(res);
        return res;
    }
#endif
    AddRuntimeStat(g_hookAllocCalls);
    if (StormHook_Internal::ShouldBypassHooks()) {
        AddRuntimeStat(g_hookBypassCalls);
        void* res = SEH_Helpers::CallOrigStormAlloc_SEH(ecx, edx, size, name, srcLine, flags);
        if (res) StormHook_Internal::RecordNativeAllocationSuccess(res, size, true);
        return res;
    }
    if (void* ptr = StormHook::AllocateMemory(size, name, srcLine, flags)) {
        StormBreaker::LeakProfiler::RecordAlloc(ptr, size, AllocDom::Managed);
        return ptr;
    }
    if (size >= StormHook::GetLargeBlockThreshold() && !StormHook::IsInUnsafePeriod()) AddRuntimeStat(g_fallbackAllocations);

    SEH_Helpers::ClearLastExceptionCode();
    void* res = SEH_Helpers::CallOrigStormAlloc_SEH(ecx, edx, size, name, srcLine, flags);
    const DWORD code = SEH_Helpers::GetLastExceptionCode();
    if (code != 0) {
        AddRuntimeStat(g_hookFailures);
        Logger::GetInstance().LogError("Storm原始分配函数异常: size=%zu, code=0x%08X", size, code);
        SEH_Helpers::ClearLastExceptionCode();
    }
    if (res) StormHook_Internal::RecordNativeAllocationSuccess(res, size, true);
    else if (code == 0) AddRuntimeStat(g_hookFailures);
    return res;
}

int __stdcall Hooked_Storm_MemFree(void* ptr, const char* name, int argList, DWORD flags) {
#if STORMBREAKER_LARGE_ONLY || defined(STORMBREAKER_TESTING)
    if (!ptr) return 1;
    // Ordering invariant: MayOwnAddressFast MUST precede IsRecentlyFreedPointer.
    if (MinimalLargeHookPathEnabled() &&
        !MemoryPool::FastFilter::MayOwnAddressFast(ptr) &&
        !StormHook_Internal::IsRecentlyFreedPointer(ptr)) {
        if (!g_origStormFree) return 0;
        if (gStormDllBase != 0 && !StormHook_Internal::CanBypassNativeLargeCounterCheck(ptr)) {
            return StormHook_Internal::FastFreeNativeWithCounterCheck_SEH(ptr, name, argList, flags);
        }
        return g_origStormFree(ptr, name, argList, flags);
    }
#endif
    AddRuntimeStat(g_hookFreeCalls);
    const bool prof = StormBreaker::LeakProfiler::IsEnabled();
    if (StormHook_Internal::ShouldBypassHooks()) {
        AddRuntimeStat(g_hookBypassCalls);
        if (ptr && StormHook_Internal::IsRejectedManagedPointer(ptr)) {
            StormHook_Internal::NoteRejectedManagedPointer(ptr, "free");
            return 0;
        }
        return StormHook_Internal::InvokeOrigStormFreeLogged(ptr, name, argList, flags, prof, false, "(bypass)");
    }
    if (!ptr) return 1;

    size_t managedSize = 0;
    if (prof) StormHook_Internal::QueryManagedBlock(ptr, nullptr, &managedSize);
    if (StormHook::FreeMemory(ptr)) {
        if (prof) StormBreaker::LeakProfiler::RecordFree(ptr, managedSize, AllocDom::Managed);
        return 1;
    }
    if (StormHook_Internal::IsRejectedManagedPointer(ptr)) {
        StormHook_Internal::NoteRejectedManagedPointer(ptr, "free");
        return 0;
    }
    return StormHook_Internal::InvokeOrigStormFreeLogged(ptr, name, argList, flags, prof, true, "");
}

int __stdcall Hooked_Storm_MemGetSize(void* ptr, const char* name, int argList) {
#if STORMBREAKER_LARGE_ONLY || defined(STORMBREAKER_TESTING)
    // Ordering invariant: MayOwnAddressFast MUST precede IsRecentlyFreedPointer.
    if (MinimalLargeHookPathEnabled() && ptr &&
        !MemoryPool::FastFilter::MayOwnAddressFast(ptr) &&
        !StormHook_Internal::IsRecentlyFreedPointer(ptr)) {
        return g_origStormGetSize ? g_origStormGetSize(ptr, name, argList) : -1;
    }
#endif
    AddRuntimeStat(g_hookGetSizeCalls);
    const bool bypass = StormHook_Internal::ShouldBypassHooks();
    if (bypass) AddRuntimeStat(g_hookBypassCalls);

    constexpr size_t kStormSizeLimit = 0x7FFFFFFF;
    size_t blockSize = 0;
    if (ptr && StormHook_Internal::QueryManagedBlock(ptr, nullptr, &blockSize)) {
        return static_cast<int>(blockSize > kStormSizeLimit ? kStormSizeLimit : blockSize);
    }
    if (ptr && (bypass ? StormHook_Internal::IsRejectedManagedPointer(ptr)
                       : StormHook_Internal::IsRejectedAfterManagedProbe(ptr))) {
        StormHook_Internal::NoteRejectedManagedPointer(ptr, "get-size");
        return -1;
    }
    if (!bypass && !g_origStormGetSize) return -1;

    SEH_Helpers::ClearLastExceptionCode();
    const int nativeSize = SEH_Helpers::CallOrigStormGetSize_SEH(ptr, name, argList);
    if (SEH_Helpers::GetLastExceptionCode() != 0) {
        AddRuntimeStat(g_hookFailures);
        SEH_Helpers::ClearLastExceptionCode();
    }
    return nativeSize;
}

void* __fastcall Hooked_Storm_MemReAlloc(int ecx, int edx, void* oldPtr, size_t newSize,
                                         const char* name, DWORD srcLine, DWORD flags) {
#if STORMBREAKER_LARGE_ONLY || defined(STORMBREAKER_TESTING)
    if (MinimalLargeHookPathEnabled()) {
        if (!oldPtr) {
            if (newSize < g_fastControl.largeBlockThreshold.load(std::memory_order_relaxed)) {
                void* res = g_origStormReAlloc ? g_origStormReAlloc(ecx, edx, nullptr, newSize, name, srcLine, flags) : nullptr;
                StormHook_Internal::ForgetFreedPointerIfInEnvelope(res);
                return res;
            }
        } else if (!MemoryPool::FastFilter::MayOwnAddressFast(oldPtr) &&
                   !StormHook_Internal::IsRecentlyFreedPointer(oldPtr)) {
            if (!g_origStormReAlloc) return nullptr;
            void* res = nullptr;
            if ((flags & StormApi::kFlagNoMove) == 0 && gStormDllBase != 0 &&
                !StormHook_Internal::CanBypassNativeLargeCounterCheck(oldPtr)) {
                res = StormHook_Internal::FastReAllocNativeWithCounterCheck_SEH(ecx, edx, oldPtr, newSize, name, srcLine, flags);
            } else {
                res = g_origStormReAlloc(ecx, edx, oldPtr, newSize, name, srcLine, flags);
                StormHook_Internal::ForgetFreedPointerIfInEnvelope(res);
            }
            if (res && newSize >= kStormNativeLargeBlockThreshold) StormHook_Internal::ObserveNativeMemoryFlagsForLatch();
            return res;
        }
    }
#endif
    AddRuntimeStat(g_hookReallocCalls);
    const bool prof = StormBreaker::LeakProfiler::IsEnabled();
    size_t observedOldSize = 0;
    const bool observedOldManaged = prof && oldPtr && StormHook_Internal::QueryManagedBlock(oldPtr, nullptr, &observedOldSize);
    if (prof && oldPtr && !observedOldManaged && !StormHook_Internal::IsRejectedManagedPointer(oldPtr)) {
        observedOldSize = QueryNativeSizeForProfiler(oldPtr, name, 0);
    }

    if (StormHook_Internal::ShouldBypassHooks()) {
        AddRuntimeStat(g_hookBypassCalls);
        if (oldPtr && StormHook_Internal::IsRejectedManagedPointer(oldPtr)) {
            StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
            RecordReallocProfile(prof, oldPtr, nullptr, observedOldSize, newSize, false, false, false, AllocDom::Managed, AllocDom::Managed);
            return nullptr;
        }
        SEH_Helpers::ClearLastExceptionCode();
        void* res = SEH_Helpers::CallOrigStormReAlloc_SEH(ecx, edx, oldPtr, newSize, name, srcLine, flags);
        const bool ok = SEH_Helpers::GetLastExceptionCode() == 0;
        const bool oldFreed = ok && StormHook_Internal::NativeReallocReleasedOldPointer(oldPtr, res, newSize, flags);
        const bool newAlloc = ok && res != nullptr;
        if (newAlloc) {
            StormHook_Internal::ForgetFreedPointerIfInEnvelope(res);
            if (newSize >= kStormNativeLargeBlockThreshold) StormHook_Internal::ObserveNativeMemoryFlagsForLatch();
        }
        RecordReallocProfile(prof, oldPtr, res, observedOldSize, newSize, oldFreed, newAlloc, res && res == oldPtr, AllocDom::Native, AllocDom::Native);
        return res;
    }

    const auto managedRes = StormHook::TryReallocMemory(oldPtr, newSize, name, srcLine, flags);
    if (managedRes.disposition == StormHook::ManagedReallocDisposition::Succeeded) {
        RecordReallocProfile(prof, oldPtr, managedRes.pointer, observedOldSize, newSize,
                             oldPtr != nullptr && observedOldManaged, managedRes.pointer != nullptr,
                             managedRes.pointer != nullptr && managedRes.pointer == oldPtr,
                             observedOldManaged ? AllocDom::Managed : AllocDom::Native, AllocDom::Managed);
        return managedRes.pointer;
    }
    if (managedRes.disposition == StormHook::ManagedReallocDisposition::Freed) {
        RecordReallocProfile(prof, oldPtr, nullptr, observedOldSize, 0, true, false, false, AllocDom::Managed, AllocDom::Managed);
        return nullptr;
    }

    const bool managedFailure = managedRes.disposition == StormHook::ManagedReallocDisposition::Failed;
    if (managedFailure && (flags & StormApi::kFlagNoMove)) return nullptr;

    if (managedFailure && oldPtr && newSize > 0 && !StormHook_Internal::IsRejectedAfterManagedProbe(oldPtr)) {
        StormAllocHeader* managedHdr = nullptr;
        size_t managedOldSize = 0;
        if (!StormHook_Internal::QueryManagedBlock(oldPtr, &managedHdr, &managedOldSize)) {
            StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
            Logger::GetInstance().LogError("托管重分配失败后无法重新验证旧块，拒绝交给原生 Storm: ptr=%p", oldPtr);
            RecordReallocProfile(prof, oldPtr, nullptr, observedOldSize, newSize, false, false, false, AllocDom::Managed, AllocDom::Native);
            return nullptr;
        }
        SEH_Helpers::ClearLastExceptionCode();
        void* newPtr = SEH_Helpers::CallOrigStormAlloc_SEH(ecx, edx, newSize, name, srcLine, flags);
        if (newPtr) {
            StormHook_Internal::ForgetFreedPointerIfInEnvelope(newPtr);
            if (newSize >= kStormNativeLargeBlockThreshold) StormHook_Internal::ObserveNativeMemoryFlagsForLatch();
            if (CopyManagedMemory(newPtr, oldPtr, (std::min)(managedOldSize, newSize))) {
                if (!StormHook_Internal::FreeManagedBlock(oldPtr, managedHdr, managedOldSize)) {
                    SEH_Helpers::CallOrigStormFree_SEH(newPtr, name, 0, 0);
                    StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
                    RecordReallocProfile(prof, oldPtr, nullptr, managedOldSize, newSize, false, false, false, AllocDom::Managed, AllocDom::Native);
                    return nullptr;
                }
                AddRuntimeStat(g_nativeAllocations);
                AddRuntimeStat(g_nativeAllocatedBytes, static_cast<uint64_t>(newSize));
                AddRuntimeStat(g_fallbackAllocations);
                RecordReallocProfile(prof, oldPtr, newPtr, managedOldSize, newSize, true, true, false, AllocDom::Managed, AllocDom::Native);
                return newPtr;
            }
            SEH_Helpers::CallOrigStormFree_SEH(newPtr, name, 0, 0);
        }
        AddRuntimeStat(g_hookFailures);
        RecordReallocProfile(prof, oldPtr, nullptr, managedOldSize, newSize, false, false, false, AllocDom::Managed, AllocDom::Native);
        return nullptr;
    }

    if (oldPtr && ((managedFailure && newSize == 0) || StormHook_Internal::IsRejectedManagedPointer(oldPtr))) {
        if (!managedFailure) StormHook_Internal::NoteRejectedManagedPointer(oldPtr, "realloc");
        else if (!StormHook_Internal::IsRejectedAfterManagedProbe(oldPtr)) AddRuntimeStat(g_hookFailures);
        RecordReallocProfile(prof, oldPtr, nullptr, observedOldSize, newSize, false, false, false, AllocDom::Managed, AllocDom::Managed);
        return nullptr;
    }

    const auto largeInfo = StormHook_Internal::CanBypassNativeLargeCounterCheck(oldPtr)
                               ? NativeLargeBlockInfo{} : StormHook_Internal::QueryNativeLargeBlockForCounterFix(oldPtr);
    SEH_Helpers::ClearLastExceptionCode();
    void* res = SEH_Helpers::CallOrigStormReAlloc_SEH(ecx, edx, oldPtr, newSize, name, srcLine, flags);
    const DWORD code = SEH_Helpers::GetLastExceptionCode();
    const bool oldFreed = code == 0 && StormHook_Internal::NativeReallocReleasedOldPointer(oldPtr, res, newSize, flags);
    if (oldFreed && (flags & 0x10) == 0) StormHook_Internal::ApplyNativeLargeFreeCounterCorrection(largeInfo);
    if (code != 0) {
        AddRuntimeStat(g_hookFailures);
        Logger::GetInstance().LogError("Storm原始重分配函数异常: ptr=%p, size=%zu, code=0x%08X", oldPtr, newSize, code);
        SEH_Helpers::ClearLastExceptionCode();
    }
    const bool newAlloc = code == 0 && res != nullptr;
    if (newAlloc) StormHook_Internal::RecordNativeAllocationSuccess(res, newSize, false);
    if (oldFreed) AddRuntimeStat(g_nativeFrees);
    if (!newAlloc && newSize != 0 && code == 0) AddRuntimeStat(g_hookFailures);
    if (managedFailure) AddRuntimeStat(g_fallbackAllocations);
    RecordReallocProfile(prof, oldPtr, res, observedOldSize, newSize, oldFreed, newAlloc, res && res == oldPtr, AllocDom::Native, AllocDom::Native);
    return res;
}

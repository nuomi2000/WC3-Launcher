#pragma once
#include "pch.h"
#include <Windows.h>
#include <atomic>
#include <cstddef>
#include <stdint.h>
#include <type_traits>

class Logger;

struct alignas(8) StormAllocHeader {
  std::atomic<uint64_t> sizeAndCookie; // low32=requestedSize, high32=sizeCookie
  std::atomic<uint32_t> magic;
  uint16_t headerSize;
  uint16_t rejectTag; // non-0x6F6D so native Storm fast-rejects
};

static_assert(sizeof(StormAllocHeader) == 16, "StormAllocHeader must be exactly 16 bytes");
static_assert(alignof(StormAllocHeader) == 8, "StormAllocHeader must be 8-byte aligned");
static_assert(offsetof(StormAllocHeader, sizeAndCookie) == 0, "sizeAndCookie at offset 0");
static_assert(offsetof(StormAllocHeader, magic) == 8, "magic at offset 8");
static_assert(offsetof(StormAllocHeader, headerSize) == 12, "headerSize at offset 12");
static_assert(offsetof(StormAllocHeader, rejectTag) == 14, "rejectTag at offset 14");
static_assert(std::is_trivially_destructible_v<StormAllocHeader>, "trivially destructible for SEH");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "64-bit atomic must be lock-free");
static_assert(sizeof(void *) == 4 && sizeof(size_t) == 4, "32-bit Warcraft III ABI only");

inline constexpr uint64_t PackStormHeaderSizeAndCookie(
    uint32_t requestedSize, uint32_t sizeCookie) noexcept {
  return static_cast<uint64_t>(requestedSize) |
         (static_cast<uint64_t>(sizeCookie) << 32);
}

inline constexpr uint32_t UnpackStormHeaderRequestedSize(uint64_t packed) noexcept {
  return static_cast<uint32_t>(packed & 0xFFFFFFFFull);
}

inline constexpr uint32_t UnpackStormHeaderSizeCookie(uint64_t packed) noexcept {
  return static_cast<uint32_t>(packed >> 32);
}

constexpr uint32_t STORMBREAKER_MAGIC = 0x53425431u; // 'SBT1'
constexpr uint32_t kStormBreakerCookie = 0x9E3779B9u;
constexpr uint16_t kStormBreakerRejectTag = 0x4253u; // 'SB'
constexpr uint16_t STORM_FRONT_MAGIC = 0x6F6D;

namespace StormHook {
enum class ManagedReallocDisposition : uint8_t {
  NotManaged,
  Succeeded,
  Freed,
  Failed,
};

struct ManagedReallocResult {
  ManagedReallocDisposition disposition = ManagedReallocDisposition::NotManaged;
  void *pointer = nullptr;
};

struct RuntimeStats {
  uint64_t allocCalls = 0;
  uint64_t freeCalls = 0;
  uint64_t reallocCalls = 0;
  uint64_t getSizeCalls = 0;
  uint64_t cleanupCalls = 0;
  uint64_t resetCalls = 0;
  uint64_t bypassCalls = 0;
  uint64_t failures = 0;
  uint64_t managedAllocations = 0;
  uint64_t managedFrees = 0;
  uint64_t nativeAllocations = 0;
  uint64_t nativeFrees = 0;
  uint64_t nativeAllocatedBytes = 0;
  uint64_t fallbackAllocations = 0;
  uint64_t managedAllocationFailures = 0;
};

bool Initialize();
void Shutdown();

bool IsOurBlock(void *userPtr);
bool IsInUnsafePeriod();

void *AllocateMemory(size_t size, const char *name = nullptr,
                     DWORD srcLine = 0, DWORD flags = 0);
bool FreeMemory(void *ptr);
ManagedReallocResult TryReallocMemory(void *oldPtr, size_t newSize,
                                      const char *name = nullptr,
                                      DWORD srcLine = 0, DWORD flags = 0);

size_t GetManagedBlockCount();
size_t GetTotalManagedSize();
RuntimeStats GetRuntimeStats();
void SetRuntimeStatsEnabled(bool enabled);
namespace Detail {
extern std::atomic<bool> g_runtimeStatsEnabledFast;
}
bool IsRuntimeStatsEnabled();
inline bool IsRuntimeStatsEnabledFast() noexcept {
  return Detail::g_runtimeStatsEnabledFast.load(std::memory_order_relaxed);
}

size_t GetLargeBlockThreshold();

void ConfigureNativeMemoryFlags(
    const volatile uint32_t *debugMemoryEnabled,
    const volatile uint32_t *protectMemoryEnabled) noexcept;
} // namespace StormHook

extern "C" {
void *__fastcall Hooked_Storm_MemAlloc(int ecx, int edx, size_t size,
                                       const char *name, DWORD srcLine,
                                       DWORD flags);
int __stdcall Hooked_Storm_MemFree(void *ptr, const char *name, int argList,
                                   DWORD flags);
int __stdcall Hooked_Storm_MemGetSize(void *ptr, const char *name, int argList);
void *__fastcall Hooked_Storm_MemReAlloc(int ecx, int edx, void *oldPtr,
                                         size_t newSize, const char *name,
                                         DWORD srcLine, DWORD flags);
}

typedef void *(__fastcall *Storm_MemAlloc_t)(int ecx, int edx, size_t size,
                                             const char *name, DWORD srcLine,
                                             DWORD flags);
typedef int(__stdcall *Storm_MemFree_t)(void *ptr, const char *name,
                                        int argList, DWORD flags);
typedef void *(__fastcall *Storm_MemReAlloc_t)(int ecx, int edx, void *oldPtr,
                                               size_t newSize, const char *name,
                                               DWORD srcLine, DWORD flags);
typedef int(__stdcall *Storm_MemGetSize_t)(void *ptr, const char *name,
                                           int argList);

extern Storm_MemAlloc_t g_origStormAlloc;
extern Storm_MemFree_t g_origStormFree;
extern Storm_MemReAlloc_t g_origStormReAlloc;
extern Storm_MemGetSize_t g_origStormGetSize;

namespace StormHook_Internal {
void SetupStormTlsfHeader(void *userPtr, size_t size);
bool QueryManagedBlock(void *userPtr, StormAllocHeader **outOriginalHeader,
                       size_t *outOriginalSize);
bool IsRejectedManagedPointer(void *userPtr);
void PoisonManagedHeader(StormAllocHeader *hdr);
void EnterUnsafePeriod();
void ExitUnsafePeriod();
} // namespace StormHook_Internal

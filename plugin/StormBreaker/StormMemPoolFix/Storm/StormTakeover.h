#pragma once

#include "Base/LeakProfiler.h"
#include "StormApi.h"
#include "StormHeapRegistry.h"

#include <Windows.h>
#include <cstddef>
#include <cstdint>

namespace StormTakeover {

enum class TakeoverMode : uint32_t {
  Large = 0,
  Size32K = 1,
  Size8K = 2,
  Size2K = 3,
  Size256 = 4,
  Full = 5,
};

enum class BlockQueryResult : uint8_t {
  Native,
  Managed,
  Rejected,
};

struct RuntimeStats {
  uint64_t apiCalls = 0;
  uint64_t managedCalls = 0;
  uint64_t nativeCalls = 0;
  uint64_t fallbackCalls = 0;
  uint64_t degradedCalls = 0;
  uint64_t rejectedPointers = 0;
  uint64_t failures = 0;
  uint64_t liveBlocks = 0;
  uint64_t liveRequestedBytes = 0;
  uint64_t blockEnumerationCalls = 0;
  uint64_t blockEnumerationSnapshotBuilds = 0;
  uint32_t lastHeapId = 0;
  uint32_t lastStormFlags = 0;
  uint32_t lastRequestedSize = 0;
  uint16_t lastOrdinal = 0;
  StormBreaker::LeakProfiler::BackendRoute lastRoute =
      StormBreaker::LeakProfiler::BackendRoute::Unknown;
  StormBreaker::LeakProfiler::DegradedReason lastDegradedReason =
      StormBreaker::LeakProfiler::DegradedReason::None;
  uint32_t threshold = 0;
  uint32_t optionFlags = 0;
  TakeoverMode mode = TakeoverMode::Large;
  bool initialized = false;
};

bool Initialize() noexcept;
bool Shutdown() noexcept;
RuntimeStats GetRuntimeStats() noexcept;

// Test-facing ownership helper. Does not invoke a native Storm API.
BlockQueryResult QueryPointer(const void* pointer, uint32_t* requestedSize,
                              uint32_t* heapId) noexcept;

#if defined(STORMBREAKER_TESTING)
namespace Testing {
bool RegisterManagedHeap(uint32_t heapId, bool explicitHeap,
                         const char* name, uint32_t sourceLine) noexcept;
void SetTakeoverMode(TakeoverMode mode, uint32_t threshold) noexcept;
void SetNativeApi(const StormApi::ResolvedApi* api) noexcept;
void SetFastFreeEnabled(bool enabled) noexcept;
void SetRegistryAccountingEnabled(bool enabled) noexcept;
void SetInPlaceReallocateEnabled(bool enabled) noexcept;
} // namespace Testing
#endif

} // namespace StormTakeover

extern "C" {
void* __fastcall HookedFull_SMemAlloc(int ecx, int edx, uint32_t size,
                                      const char* sourceFile,
                                      int32_t sourceLine, uint32_t flags);
int __stdcall HookedFull_SMemFree(void* pointer, const char* sourceFile,
                                  int32_t sourceLine, uint32_t flags);
int __stdcall HookedFull_SMemGetSize(const void* pointer,
                                     const char* sourceFile,
                                     int32_t sourceLine);
int __stdcall HookedFull_SMemFindNextBlock(uint32_t heapId,
                                           const void* previousBlock,
                                           void** nextBlock,
                                           StormApi::BlockInfo481* info);
void* __stdcall HookedFull_SMemHeapAlloc(uint32_t heapId, uint32_t flags,
                                         uint32_t size);
int __stdcall HookedFull_SMemHeapFree(uint32_t heapId, uint32_t flags,
                                      void* pointer);
void* __stdcall HookedFull_SMemHeapReAlloc(uint32_t heapId, uint32_t flags,
                                           void* pointer, uint32_t newSize);
}

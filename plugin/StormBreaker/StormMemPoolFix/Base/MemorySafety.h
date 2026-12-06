#pragma once
#include "pch.h"
#include <Windows.h>
#include <stdint.h>
#include <atomic>
#include <vector>
#include <unordered_map>

// ======================== 内存块信息 ========================
struct MemoryBlockInfo {
    void* rawPtr;         // 原始分配指针
    void* userPtr;        // 用户指针
    size_t      size;           // 块大小
    const char* sourceName;     // 分配来源名称
    DWORD       sourceLine;     // 分配来源行号
    DWORD       timestamp;      // 分配时间戳
    DWORD       threadId;       // 分配线程ID
    uint64_t    generation;     // 单调分配代次（防释放重用竞态误判）
    bool        isValid;        // 是否有效
};

// ======================== 延迟释放项 ========================
struct DeferredFreeItem {
    void* ptr;                 // 待释放用户指针
    void* rawPtr;              // 原始分配指针（入队时原子摘除）
    size_t size;                // 用户请求块大小
    size_t physicalSize;        // 实际池释放大小（含头部偏移）
    DWORD  queueTime;           // 入队时间
    DWORD  threadId;            // 入队线程ID
};

// ======================== 内存安全配置 ========================
struct MemorySafetyConfig {
    bool   enableTracking;      // 启用内存跟踪
    bool   enableValidation;    // 启用内存验证
    bool   enableDeferredFree;  // 启用延迟释放
    size_t maxDeferredItems;    // 最大延迟释放项数
    DWORD  deferredTimeout;     // 延迟释放超时时间(ms)
    bool   enableLeakDetection; // 启用泄漏检测
    bool   enableCorruptionDetection; // 启用损坏检测
    size_t maxTrackedBlocks;    // 最大跟踪块数
};

// ======================== 内存安全系统 ========================
class MemorySafety {
public:
    // ======================== 单例访问 ========================
    static MemorySafety& GetInstance();

    // ======================== 初始化和清理 ========================
    bool Initialize(const MemorySafetyConfig& config = GetDefaultConfig());
    void Shutdown();
    bool IsInitialized() const;

    bool RegisterMemoryBlock(void* rawPtr, void* userPtr, size_t size,
        const char* sourceName = nullptr, DWORD sourceLine = 0);
    bool GetMemoryBlockInfo(void* userPtr, MemoryBlockInfo& info) const;

    bool ValidateAllBlocks() const;

    void EnqueueDeferredFree(void* ptr, size_t size);
    void ProcessDeferredFreeQueue();
    void FlushDeferredFreeQueue();
    size_t GetDeferredFreeQueueSize() const;

    void EnterUnsafePeriod();
    void ExitUnsafePeriod();
    bool IsInUnsafePeriod() const;

    struct LeakInfo {
        void* userPtr;
        size_t      size;
        const char* sourceName;
        DWORD       sourceLine;
        DWORD       age;
    };

    std::vector<LeakInfo> DetectLeaks(DWORD minAge = 60000) const;
    void ReportLeaks(const std::vector<LeakInfo>& leaks) const;

    struct MemorySafetyStats {
        size_t  totalRegistered;
        size_t  totalUnregistered;
        size_t  currentBlocks;
        size_t  currentSize;
        size_t  peakBlocks;
        size_t  peakSize;
        size_t  validationCount;
        size_t  validationFailures;
        size_t  deferredFreeCount;
        size_t  leakDetections;
        size_t  corruptionDetections;
        DWORD   lastValidationTime;
    };

    MemorySafetyStats GetStats() const;
    void ResetStats();
    void PrintStats() const;

    void SetConfig(const MemorySafetyConfig& config);
    MemorySafetyConfig GetConfig() const;
    static MemorySafetyConfig GetDefaultConfig();

    bool TryUnregisterBlock(void* userPtr);
    bool TryUnregisterBlock(void* userPtr, uint64_t expectedGeneration);
    void ClearAllTracking();

private:
    MemorySafety() = default;
    ~MemorySafety() = default;
    MemorySafety(const MemorySafety&) = delete;
    MemorySafety& operator=(const MemorySafety&) = delete;

    void ProcessDeferredFreeItem(const DeferredFreeItem& item);
    bool IsBlockCorrupted(const MemoryBlockInfo& info) const;

private:
    struct AtomicConfig {
        std::atomic<bool> enableTracking{false},enableValidation{false},enableDeferredFree{false};
        std::atomic<size_t> maxDeferredItems{1000};
        std::atomic<DWORD> deferredTimeout{30000};
        std::atomic<bool> enableLeakDetection{false},enableCorruptionDetection{false};
        std::atomic<size_t> maxTrackedBlocks{10000};
        AtomicConfig& operator=(const MemorySafetyConfig& value) noexcept {
            if (!value.enableDeferredFree) {
                enableDeferredFree.store(false, std::memory_order_release);
            }
            if (!value.enableTracking) {
                enableTracking.store(false, std::memory_order_release);
            }
            enableValidation = value.enableValidation;
            maxDeferredItems = value.maxDeferredItems;
            deferredTimeout = value.deferredTimeout;
            enableLeakDetection = value.enableLeakDetection;
            enableCorruptionDetection = value.enableCorruptionDetection;
            maxTrackedBlocks = value.maxTrackedBlocks;
            if (value.enableTracking) {
                enableTracking.store(true, std::memory_order_release);
            }
            if (value.enableDeferredFree) {
                enableDeferredFree.store(true, std::memory_order_release);
            }
            return *this;
        }
        operator MemorySafetyConfig() const noexcept {
            return {enableTracking.load(),enableValidation.load(),enableDeferredFree.load(),maxDeferredItems.load(),
                deferredTimeout.load(),enableLeakDetection.load(),enableCorruptionDetection.load(),maxTrackedBlocks.load()};
        }
    } m_config;
    mutable SRWLOCK    m_lifecycleLock = SRWLOCK_INIT;
    std::atomic<bool>  m_initialized{ false };
    std::atomic<bool>  m_shuttingDown{ false };
    std::atomic<uint32_t> m_unsafePeriodDepth{ 0 };
    std::atomic<size_t> m_trackedCount{ 0 };
    std::atomic<uint64_t> m_nextGeneration{ 1 };

    // 内存块跟踪
    mutable SRWLOCK m_blocksLock = SRWLOCK_INIT;
    std::unordered_map<void*, MemoryBlockInfo> m_trackedBlocks;

    // 延迟释放队列（O(1) 环形缓冲区，消除 vector::erase(begin) O(N^2) 退化）
    struct DeferredRingBuffer {
        std::vector<DeferredFreeItem> slots;
        size_t head = 0;
        size_t count = 0;

        bool empty() const noexcept { return count == 0; }
        size_t size() const noexcept { return count; }

        const DeferredFreeItem& at(size_t i) const noexcept {
            return slots[(head + i) & (slots.size() - 1u)];
        }
        DeferredFreeItem& at(size_t i) noexcept {
            return slots[(head + i) & (slots.size() - 1u)];
        }

        void push_back(const DeferredFreeItem& item) {
            if (count == slots.size()) {
                const size_t newCap = slots.empty() ? 64u : (slots.size() * 2u);
                std::vector<DeferredFreeItem> grown(newCap);
                for (size_t i = 0; i < count; ++i) {
                    grown[i] = slots[(head + i) & (slots.size() - 1u)];
                }
                slots.swap(grown);
                head = 0;
            }
            slots[(head + count) & (slots.size() - 1u)] = item;
            ++count;
        }

        DeferredFreeItem pop_front() noexcept {
            DeferredFreeItem item = slots[head];
            head = (head + 1u) & (slots.size() - 1u);
            --count;
            if (count == 0) head = 0;
            return item;
        }

        void swap(DeferredRingBuffer& other) noexcept {
            slots.swap(other.slots);
            std::swap(head, other.head);
            std::swap(count, other.count);
        }
    };

    mutable CRITICAL_SECTION m_deferredLock;
    DeferredRingBuffer m_deferredQueue;
    mutable MemorySafetyStats m_stats{};
};

class MemoryMonitor {
public:
    MemoryMonitor();
    ~MemoryMonitor();

    void StartMonitoring(DWORD intervalMs = 5000);
    bool StopMonitoring();
    bool IsMonitoring() const;
    void PrintProcessMemory();

private:
    static DWORD WINAPI MonitorThreadProc(LPVOID param);
    void MonitorLoop();
    void PrintMemoryStats();
    void PrintStormInternalStats();
    void PrintTLSFPoolStats();

    HANDLE m_thread;
    HANDLE m_stopEvent;
    DWORD  m_interval;
    std::atomic<bool> m_running{ false };
    DWORD m_lastStatsTime{ 0 };
    DWORD m_lastValidationTime{ 0 };
    DWORD m_lastLeakCheckTime{ 0 };
};

#include "pch.h"
#include "MemorySafety.h"
#include "Logger.h"
#include "Storm/MemoryPool.h"
#include "Storm/StormInternalUtils.h"
#include <Storm/StormOffsets.h>
#include <Storm/StormHook.h>
#include <Psapi.h>
#include <algorithm>
#include <cstring>
#include <new>

namespace {
    constexpr size_t DEFAULT_MAX_DEFERRED_ITEMS = 1000;
    constexpr DWORD DEFAULT_DEFERRED_TIMEOUT = 30000;
    constexpr size_t DEFAULT_MAX_TRACKED_BLOCKS = 10000;

    using ExclusiveBlocksLockGuard = StormInternalUtils::ScopedSrwExclusive;
    using SharedBlocksLockGuard = StormInternalUtils::ScopedSrwShared;
    using DeferredLockGuard = StormInternalUtils::ScopedCriticalSection;
}

MemorySafety& MemorySafety::GetInstance() {
    static MemorySafety* instance = new MemorySafety();
    return *instance;
}

MemorySafetyConfig MemorySafety::GetDefaultConfig() {
    MemorySafetyConfig c;
    c.enableTracking = true; c.enableValidation = true; c.enableDeferredFree = true;
    c.maxDeferredItems = DEFAULT_MAX_DEFERRED_ITEMS; c.deferredTimeout = DEFAULT_DEFERRED_TIMEOUT;
    c.enableLeakDetection = true; c.enableCorruptionDetection = true; c.maxTrackedBlocks = DEFAULT_MAX_TRACKED_BLOCKS;
    return c;
}

bool MemorySafety::Initialize(const MemorySafetyConfig& config) {
    if (m_initialized.load(std::memory_order_acquire)) return true;
    MemorySafetyConfig normalized = config;
    normalized.enableDeferredFree = config.enableDeferredFree && config.enableTracking && config.maxDeferredItems > 0;
    {
        ExclusiveBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (m_initialized.load(std::memory_order_relaxed)) return true;
        InitializeCriticalSection(&m_deferredLock);
        m_config = normalized;
        m_shuttingDown.store(false, std::memory_order_relaxed);
        m_unsafePeriodDepth.store(0, std::memory_order_relaxed);
        m_trackedCount.store(0, std::memory_order_relaxed);
        std::memset(&m_stats, 0, sizeof(m_stats));
        m_initialized.store(true, std::memory_order_release);
    }
    Logger::GetInstance().LogInfo("内存安全系统已初始化: 跟踪=%s, 验证=%s, 延迟释放=%s, 泄漏检测=%s",
        normalized.enableTracking ? "启用" : "禁用", normalized.enableValidation ? "启用" : "禁用",
        normalized.enableDeferredFree ? "启用" : "禁用", normalized.enableLeakDetection ? "启用" : "禁用");
    return true;
}

void MemorySafety::Shutdown() {
    if (!m_initialized.load(std::memory_order_acquire) || m_shuttingDown.exchange(true, std::memory_order_acq_rel)) return;
    Logger::GetInstance().LogInfo("内存安全系统正在关闭...");
    PrintStats();
    if (m_config.enableLeakDetection) {
        auto leaks = DetectLeaks(0);
        if (!leaks.empty()) {
            Logger::GetInstance().LogWarning("检测到%zu个潜在内存泄漏", leaks.size());
            ReportLeaks(leaks);
        }
    }
    FlushDeferredFreeQueue();
    ClearAllTracking();
    {
        ExclusiveBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        m_initialized.store(false, std::memory_order_release);
        DeleteCriticalSection(&m_deferredLock);
        m_shuttingDown.store(false, std::memory_order_release);
    }
    Logger::GetInstance().LogInfo("内存安全系统已关闭");
}

bool MemorySafety::IsInitialized() const { return m_initialized.load(std::memory_order_acquire); }

bool MemorySafety::RegisterMemoryBlock(void* rawPtr, void* userPtr, size_t size, const char* sourceName, DWORD sourceLine) {
    if (!IsInitialized() || !m_config.enableTracking || !userPtr) return false;
    MemoryBlockInfo info{};
    info.rawPtr = rawPtr; info.userPtr = userPtr; info.size = size;
    info.sourceName = sourceName; info.sourceLine = sourceLine;
    info.timestamp = GetTickCount(); info.threadId = GetCurrentThreadId();
    info.generation = m_nextGeneration.fetch_add(1, std::memory_order_relaxed);
    info.isValid = true;

    ExclusiveBlocksLockGuard guard(m_blocksLock);
    if (!m_config.enableTracking.load(std::memory_order_acquire)) return false;
    if (m_trackedBlocks.size() >= m_config.maxTrackedBlocks) {
        guard.Unlock();
        Logger::GetInstance().LogWarning("达到最大跟踪块数量限制: %zu", m_config.maxTrackedBlocks.load());
        return false;
    }
    if (m_trackedBlocks.find(userPtr) != m_trackedBlocks.end()) {
        guard.Unlock();
        Logger::GetInstance().LogWarning("尝试重复注册内存块: %p", userPtr);
        return false;
    }
    try { m_trackedBlocks[userPtr] = info; }
    catch (const std::bad_alloc&) {
        guard.Unlock();
        Logger::GetInstance().LogWarning("注册内存块跟踪节点分配失败: %p", userPtr);
        return false;
    }
    m_trackedCount.store(m_trackedBlocks.size(), std::memory_order_release);
    m_stats.totalRegistered++;
    m_stats.currentBlocks++;
    m_stats.currentSize += size;
    if (m_stats.currentBlocks > m_stats.peakBlocks) m_stats.peakBlocks = m_stats.currentBlocks;
    if (m_stats.currentSize > m_stats.peakSize) m_stats.peakSize = m_stats.currentSize;
    guard.Unlock();

    Logger::GetInstance().LogDebug("注册内存块: ptr=%p, size=%zu, source=%s:%lu",
                                   userPtr, size, sourceName ? sourceName : "unknown", sourceLine);
    return true;
}

bool MemorySafety::TryUnregisterBlock(void* userPtr) { return TryUnregisterBlock(userPtr, 0); }

bool MemorySafety::TryUnregisterBlock(void* userPtr, uint64_t expectedGeneration) {
    if (!IsInitialized() || !userPtr) return false;
    if (!m_config.enableTracking.load(std::memory_order_acquire) && m_trackedCount.load(std::memory_order_acquire) == 0) return false;

    ExclusiveBlocksLockGuard guard(m_blocksLock);
    auto it = m_trackedBlocks.find(userPtr);
    if (it == m_trackedBlocks.end() || (expectedGeneration != 0 && it->second.generation != expectedGeneration)) return false;
    const size_t blockSize = it->second.size;
    m_trackedBlocks.erase(it);
    m_trackedCount.store(m_trackedBlocks.size(), std::memory_order_release);
    m_stats.totalUnregistered++;
    if (m_stats.currentBlocks > 0) m_stats.currentBlocks--;
    m_stats.currentSize = m_stats.currentSize >= blockSize ? m_stats.currentSize - blockSize : 0;
    return true;
}

bool MemorySafety::GetMemoryBlockInfo(void* userPtr, MemoryBlockInfo& info) const {
    if (!IsInitialized() || !userPtr) return false;
    SharedBlocksLockGuard guard(m_blocksLock);
    auto it = m_trackedBlocks.find(userPtr);
    if (it == m_trackedBlocks.end()) return false;
    info = it->second;
    return true;
}

bool MemorySafety::ValidateAllBlocks() const {
    if (!IsInitialized() || !m_config.enableValidation) return true;
    Logger::GetInstance().LogInfo("开始验证所有内存块...");
    std::vector<MemoryBlockInfo> snapshot;
    try {
        SharedBlocksLockGuard guard(m_blocksLock);
        snapshot.reserve(m_trackedBlocks.size());
        for (const auto& kv : m_trackedBlocks) snapshot.push_back(kv.second);
    } catch (const std::bad_alloc&) {
        Logger::GetInstance().LogWarning("内存块验证快照分配失败");
        return false;
    }

    size_t validBlocks = 0, invalidBlocks = 0;
    for (const auto& info : snapshot) {
        if (info.isValid && !IsBlockCorrupted(info)) { validBlocks++; continue; }
        bool stillSameGen = false;
        {
            SharedBlocksLockGuard guard(m_blocksLock);
            auto it = m_trackedBlocks.find(info.userPtr);
            stillSameGen = it != m_trackedBlocks.end() && it->second.generation == info.generation;
        }
        if (!stillSameGen) continue;
        invalidBlocks++;
        Logger::GetInstance().LogError("内存验证失败: ptr=%p, 原因=块已释放、越界或不再属于当前后端", info.userPtr);
    }
    {
        ExclusiveBlocksLockGuard guard(m_blocksLock);
        auto* self = const_cast<MemorySafety*>(this);
        self->m_stats.validationCount += snapshot.size();
        self->m_stats.lastValidationTime = GetTickCount();
        self->m_stats.validationFailures += invalidBlocks;
    }
    Logger::GetInstance().LogInfo("内存块验证完成: 总计=%zu, 有效=%zu, 无效=%zu", snapshot.size(), validBlocks, invalidBlocks);
    return invalidBlocks == 0;
}

void MemorySafety::EnqueueDeferredFree(void* ptr, size_t size) {
    if (!IsInitialized() || !m_config.enableDeferredFree || !ptr) return;
    DeferredFreeItem item{};
    item.ptr = ptr; item.size = size; item.queueTime = GetTickCount(); item.threadId = GetCurrentThreadId();
    std::vector<DeferredFreeItem> evictedItems;
    bool processImmediately = false, claimedBlock = false;
    size_t queueSize = 0;
    {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire) || !m_config.enableDeferredFree.load(std::memory_order_acquire)) return;
        DeferredLockGuard guard(m_deferredLock);
        {
            ExclusiveBlocksLockGuard blocksGuard(m_blocksLock);
            auto it = m_trackedBlocks.find(ptr);
            if (it == m_trackedBlocks.end() || !it->second.rawPtr) {
                blocksGuard.Unlock();
                Logger::GetInstance().LogWarning("延迟释放目标未在跟踪表中找到或缺少rawPtr，已跳过: user=%p, size=%zu", ptr, size);
                return;
            }
            const MemoryBlockInfo info = it->second;
            const uintptr_t rawAddr = reinterpret_cast<uintptr_t>(info.rawPtr);
            const uintptr_t userAddr = reinterpret_cast<uintptr_t>(info.userPtr);
            const size_t hdrOff = userAddr >= rawAddr ? userAddr - rawAddr : 0;
            item.rawPtr = info.rawPtr;
            item.size = info.size;
            item.physicalSize = info.size <= SIZE_MAX - hdrOff ? info.size + hdrOff : info.size;
            m_trackedBlocks.erase(it);
            m_trackedCount.store(m_trackedBlocks.size(), std::memory_order_release);
            m_stats.totalUnregistered++;
            if (m_stats.currentBlocks > 0) m_stats.currentBlocks--;
            m_stats.currentSize = m_stats.currentSize >= info.size ? m_stats.currentSize - info.size : 0;
            claimedBlock = true;
        }
        const size_t maxItems = m_config.maxDeferredItems.load(std::memory_order_acquire);
        if (!m_config.enableDeferredFree.load(std::memory_order_acquire) ||
            !m_config.enableTracking.load(std::memory_order_acquire) || maxItems == 0) {
            processImmediately = true;
        } else {
            if (!m_deferredQueue.empty() && m_deferredQueue.size() >= maxItems) {
                const size_t evictCount = m_deferredQueue.size() - maxItems + 1;
                try {
                    evictedItems.reserve(evictCount);
                    for (size_t i = 0; i < evictCount; ++i) evictedItems.push_back(m_deferredQueue.pop_front());
                } catch (const std::bad_alloc&) { processImmediately = true; }
            }
            if (!processImmediately) {
                try {
                    m_deferredQueue.push_back(item);
                    queueSize = m_deferredQueue.size();
                    ExclusiveBlocksLockGuard statsGuard(m_blocksLock);
                    m_stats.deferredFreeCount++;
                } catch (const std::bad_alloc&) { processImmediately = true; }
            }
        }
    }
    for (const auto& ev : evictedItems) ProcessDeferredFreeItem(ev);
    if (processImmediately && claimedBlock) { ProcessDeferredFreeItem(item); return; }
    Logger::GetInstance().LogDebug("延迟释放入队: ptr=%p, raw=%p, size=%zu, 队列大小=%zu", ptr, item.rawPtr, item.size, queueSize);
}

void MemorySafety::ProcessDeferredFreeQueue() {
    if (!IsInitialized() || !m_config.enableDeferredFree) return;
    const DWORD currentTime = GetTickCount();
    std::vector<DeferredFreeItem> itemsToProcess;
    {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire) || !m_config.enableDeferredFree.load(std::memory_order_acquire)) return;
        DeferredLockGuard guard(m_deferredLock);
        const DWORD timeout = m_config.deferredTimeout.load(std::memory_order_acquire);
        while (!m_deferredQueue.empty() && (currentTime - m_deferredQueue.at(0).queueTime >= timeout)) {
            try { itemsToProcess.push_back(m_deferredQueue.at(0)); }
            catch (const std::bad_alloc&) { break; }
            m_deferredQueue.pop_front();
        }
        if (m_deferredQueue.size() > 1) {
            size_t kept = 1;
            const size_t total = m_deferredQueue.size();
            for (size_t i = 1; i < total; ++i) {
                const DeferredFreeItem& cur = m_deferredQueue.at(i);
                if (currentTime - cur.queueTime >= timeout) {
                    try { itemsToProcess.push_back(cur); continue; }
                    catch (const std::bad_alloc&) {
                        if (kept != i) {
                            for (size_t j = i; j < total; ++j) m_deferredQueue.at(kept++) = m_deferredQueue.at(j);
                            m_deferredQueue.count = kept;
                        }
                        kept = m_deferredQueue.count;
                        break;
                    }
                }
                if (kept != i) m_deferredQueue.at(kept) = cur;
                ++kept;
            }
            m_deferredQueue.count = kept;
            if (m_deferredQueue.count == 0) m_deferredQueue.head = 0;
        }
    }
    for (const auto& item : itemsToProcess) ProcessDeferredFreeItem(item);
    if (!itemsToProcess.empty()) Logger::GetInstance().LogDebug("处理了%zu个延迟释放项", itemsToProcess.size());
}

void MemorySafety::FlushDeferredFreeQueue() {
    if (!IsInitialized()) return;
    Logger::GetInstance().LogInfo("刷新延迟释放队列...");
    DeferredRingBuffer allItems;
    {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire)) return;
        DeferredLockGuard guard(m_deferredLock);
        allItems.swap(m_deferredQueue);
    }
    for (size_t i = 0; i < allItems.size(); ++i) ProcessDeferredFreeItem(allItems.at(i));
    Logger::GetInstance().LogInfo("刷新完成，处理了%zu个项目", allItems.size());
}

size_t MemorySafety::GetDeferredFreeQueueSize() const {
    SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
    if (!m_initialized.load(std::memory_order_acquire)) return 0;
    DeferredLockGuard guard(m_deferredLock);
    return m_deferredQueue.size();
}

void MemorySafety::EnterUnsafePeriod() {
    if (m_unsafePeriodDepth.fetch_add(1, std::memory_order_acq_rel) == 0) Logger::GetInstance().LogDebug("进入不安全期");
}

void MemorySafety::ExitUnsafePeriod() {
    uint32_t cur = m_unsafePeriodDepth.load(std::memory_order_acquire);
    while (cur != 0) {
        if (m_unsafePeriodDepth.compare_exchange_weak(cur, cur - 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
            if (cur == 1) Logger::GetInstance().LogDebug("退出不安全期");
            return;
        }
    }
    Logger::GetInstance().LogWarning("忽略未配对的不安全期退出");
}

bool MemorySafety::IsInUnsafePeriod() const { return m_unsafePeriodDepth.load(std::memory_order_acquire) != 0; }

std::vector<MemorySafety::LeakInfo> MemorySafety::DetectLeaks(DWORD minAge) const {
    std::vector<LeakInfo> leaks;
    if (!IsInitialized() || !m_config.enableLeakDetection) return leaks;
    const DWORD now = GetTickCount();
    try {
        SharedBlocksLockGuard guard(m_blocksLock);
        for (const auto& kv : m_trackedBlocks) {
            const auto& info = kv.second;
            const DWORD age = now - info.timestamp;
            if (age >= minAge) leaks.push_back({info.userPtr, info.size, info.sourceName, info.sourceLine, age});
        }
    } catch (const std::bad_alloc&) { Logger::GetInstance().LogWarning("内存泄漏快照分配失败"); }
    { ExclusiveBlocksLockGuard guard(m_blocksLock); const_cast<MemorySafety*>(this)->m_stats.leakDetections++; }
    return leaks;
}

void MemorySafety::ReportLeaks(const std::vector<LeakInfo>& leaks) const {
    if (leaks.empty()) return;
    auto& log = Logger::GetInstance();
    log.LogWarning("=== 内存泄漏报告: 检测到%zu个潜在泄漏 ===", leaks.size());
    size_t totalSize = 0;
    for (const auto& l : leaks) {
        totalSize += l.size;
        log.LogWarning("泄漏: ptr=%p, size=%zu, age=%lu ms, source=%s:%lu",
                       l.userPtr, l.size, l.age, l.sourceName ? l.sourceName : "unknown", l.sourceLine);
    }
    log.LogWarning("总泄漏大小: %zu 字节 (%.2f MB)", totalSize, totalSize / (1024.0 * 1024.0));
}

MemorySafety::MemorySafetyStats MemorySafety::GetStats() const { SharedBlocksLockGuard guard(m_blocksLock); return m_stats; }

void MemorySafety::ResetStats() {
    {
        ExclusiveBlocksLockGuard guard(m_blocksLock);
        size_t liveSize = 0;
        for (const auto& kv : m_trackedBlocks) liveSize += kv.second.size;
        const size_t liveBlocks = m_trackedBlocks.size();
        std::memset(&m_stats, 0, sizeof(m_stats));
        m_stats.currentBlocks = m_stats.peakBlocks = liveBlocks;
        m_stats.currentSize = m_stats.peakSize = liveSize;
    }
    Logger::GetInstance().LogInfo("内存安全统计已重置");
}

void MemorySafety::PrintStats() const {
    const MemorySafetyStats s = GetStats();
    auto& log = Logger::GetInstance();
    log.LogInfo("=== 内存安全系统统计 ===");
    log.LogInfo("注册块: %zu, 注销块: %zu, 当前块: %zu, 当前: %zu MB, 峰值块: %zu, 峰值: %zu MB",
                s.totalRegistered, s.totalUnregistered, s.currentBlocks, s.currentSize / (1024 * 1024),
                s.peakBlocks, s.peakSize / (1024 * 1024));
    log.LogInfo("验证: %zu 次(失败 %zu), 延迟释放: %zu, 泄漏检测: %zu, 损坏检测: %zu, 队列: %zu",
                s.validationCount, s.validationFailures, s.deferredFreeCount, s.leakDetections,
                s.corruptionDetections, GetDeferredFreeQueueSize());
}

void MemorySafety::SetConfig(const MemorySafetyConfig& config) {
    MemorySafetyConfig normalized = config;
    normalized.enableDeferredFree = config.enableDeferredFree && config.enableTracking && config.maxDeferredItems > 0;
    std::vector<DeferredFreeItem> drainedItems;
    DeferredRingBuffer overflowDrained;
    bool clearTrackedAfterDrain = false;
    {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire)) {
            lifecycleGuard.Unlock();
            ExclusiveBlocksLockGuard exGuard(m_lifecycleLock);
            if (!m_initialized.load(std::memory_order_acquire)) { m_config = normalized; return; }
        }
    }
    {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire)) return;
        DeferredLockGuard deferredGuard(m_deferredLock);
        const bool changed = m_config.enableTracking.load(std::memory_order_acquire) != normalized.enableTracking;
        const bool drain = changed || (m_config.enableDeferredFree.load(std::memory_order_acquire) && !normalized.enableDeferredFree) ||
                           normalized.maxDeferredItems == 0;
        if (!normalized.enableDeferredFree) m_config.enableDeferredFree.store(false, std::memory_order_release);
        if (drain) {
            overflowDrained.swap(m_deferredQueue);
        } else if (m_deferredQueue.size() > normalized.maxDeferredItems) {
            const size_t trimCount = m_deferredQueue.size() - normalized.maxDeferredItems;
            try {
                drainedItems.reserve(trimCount);
                for (size_t i = 0; i < trimCount; ++i) drainedItems.push_back(m_deferredQueue.pop_front());
            } catch (const std::bad_alloc&) { overflowDrained.swap(m_deferredQueue); }
        }
        if (!normalized.enableTracking) m_config.enableTracking.store(false, std::memory_order_release);
        clearTrackedAfterDrain = changed;
        if (!changed) { ExclusiveBlocksLockGuard blocksGuard(m_blocksLock); m_config = normalized; }
    }
    for (const auto& it : drainedItems) ProcessDeferredFreeItem(it);
    for (size_t i = 0; i < overflowDrained.size(); ++i) ProcessDeferredFreeItem(overflowDrained.at(i));
    if (clearTrackedAfterDrain) {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (m_initialized.load(std::memory_order_acquire)) {
            ExclusiveBlocksLockGuard blocksGuard(m_blocksLock);
            if (!normalized.enableTracking) {
                m_trackedBlocks.clear();
                m_trackedCount.store(0, std::memory_order_release);
                m_stats.currentBlocks = 0; m_stats.currentSize = 0;
            }
            m_config = normalized;
        }
    }
    Logger::GetInstance().LogInfo("Memory safety settings updated");
}

MemorySafetyConfig MemorySafety::GetConfig() const { return m_config; }

void MemorySafety::ClearAllTracking() {
    if (!IsInitialized()) return;
    Logger::GetInstance().LogInfo("清理所有跟踪数据...");
    DeferredRingBuffer drained;
    {
        SharedBlocksLockGuard lifecycleGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire)) return;
        DeferredLockGuard deferredGuard(m_deferredLock);
        drained.swap(m_deferredQueue);
    }
    for (size_t i = 0; i < drained.size(); ++i) ProcessDeferredFreeItem(drained.at(i));
    {
        ExclusiveBlocksLockGuard blocksGuard(m_blocksLock);
        m_trackedBlocks.clear();
        m_trackedCount.store(0, std::memory_order_release);
        m_stats.currentBlocks = 0; m_stats.currentSize = 0;
    }
    Logger::GetInstance().LogInfo("跟踪数据清理完成");
}

void MemorySafety::ProcessDeferredFreeItem(const DeferredFreeItem& item) {
    if (!item.rawPtr) {
        Logger::GetInstance().LogWarning("延迟释放缺rawPtr，已跳过以避免TLSF损坏: user=%p, size=%zu", item.ptr, item.size);
        return;
    }
    MemoryPool::FreeKnownSizeUntracked(item.rawPtr, item.physicalSize);
    Logger::GetInstance().LogDebug("处理延迟释放: user=%p, raw=%p, size=%zu, physical=%zu",
                                   item.ptr, item.rawPtr, item.size, item.physicalSize);
}

bool MemorySafety::IsBlockCorrupted(const MemoryBlockInfo& info) const {
    if (!MemoryPool::IsFromPool(info.rawPtr)) return true;
    const size_t actualSize = MemoryPool::GetBlockSize(info.rawPtr);
    return actualSize == 0 || actualSize < info.size;
}

MemoryMonitor::MemoryMonitor() : m_thread(nullptr), m_stopEvent(nullptr), m_interval(5000) {}
MemoryMonitor::~MemoryMonitor() { StopMonitoring(); }

void MemoryMonitor::StartMonitoring(DWORD intervalMs) {
    if (m_thread || m_running.exchange(true, std::memory_order_acq_rel)) return;
    m_interval = intervalMs;
    m_stopEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if (!m_stopEvent) { m_running.store(false, std::memory_order_release); return; }
    const DWORD now = GetTickCount();
    m_lastStatsTime = m_lastValidationTime = m_lastLeakCheckTime = now;
    m_thread = CreateThread(nullptr, 0, MonitorThreadProc, this, 0, nullptr);
    if (!m_thread) {
        CloseHandle(m_stopEvent); m_stopEvent = nullptr;
        m_running.store(false, std::memory_order_release);
        return;
    }
    Logger::GetInstance().LogInfo("增强版内存监控器已启动，间隔=%lu ms", intervalMs);
}

bool MemoryMonitor::StopMonitoring() {
    if (!m_running.exchange(false, std::memory_order_acq_rel) && !m_thread && !m_stopEvent) return true;
    if (m_stopEvent) SetEvent(m_stopEvent);
    if (m_thread) {
        if (WaitForSingleObject(m_thread, 5000) != WAIT_OBJECT_0) {
            Logger::GetInstance().LogWarning("内存监控线程未在超时内退出，保留线程与事件句柄以避免悬空访问");
            return false;
        }
        CloseHandle(m_thread); m_thread = nullptr;
    }
    if (m_stopEvent) { CloseHandle(m_stopEvent); m_stopEvent = nullptr; }
    Logger::GetInstance().LogInfo("增强版内存监控器已停止");
    return true;
}

bool MemoryMonitor::IsMonitoring() const { return m_running.load(std::memory_order_acquire); }

DWORD WINAPI MemoryMonitor::MonitorThreadProc(LPVOID param) {
    static_cast<MemoryMonitor*>(param)->MonitorLoop();
    return 0;
}

void MemoryMonitor::MonitorLoop() {
    Logger::GetInstance().LogInfo("增强版内存监控线程已启动");
    while (m_running.load(std::memory_order_acquire)) {
        if (WaitForSingleObject(m_stopEvent, m_interval) == WAIT_OBJECT_0) break;
        const DWORD now = GetTickCount();
        MemorySafety& safety = MemorySafety::GetInstance();
        if (!safety.IsInitialized()) continue;
        if (now - m_lastStatsTime > 600000) { PrintMemoryStats(); m_lastStatsTime = now; continue; }
        if (now - m_lastValidationTime > 30000) { safety.ValidateAllBlocks(); m_lastValidationTime = now; continue; }
        if (now - m_lastLeakCheckTime > 60000) { (void)safety.DetectLeaks(120000); m_lastLeakCheckTime = now; continue; }
        safety.ProcessDeferredFreeQueue();
    }
    Logger::GetInstance().LogInfo("增强版内存监控线程已退出");
}

void MemoryMonitor::PrintMemoryStats() {
    Logger::GetInstance().LogInfo("\n[内存状态] ---- 距上次报告%u秒 ----", (GetTickCount() - m_lastStatsTime) / 1000);
    PrintProcessMemory();
    MemoryPool::PrintStats();
    const auto poolStats = MemoryPool::GetStats();
    size_t stormTotal = 0;
    bool stormOk = false;
    if (gStormDllBase != 0) {
        __try { stormTotal = Storm_g_TotalAllocatedMemory; stormOk = true; }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            Logger::GetInstance().LogWarning("读取Storm总分配内存失败: 0x%08X", GetExceptionCode());
        }
    }
    if (stormOk) {
        constexpr size_t MB = 1024 * 1024;
        const long long diff = static_cast<long long>(stormTotal) - static_cast<long long>(poolStats.usedSize);
        Logger::GetInstance().LogInfo("[内存状态] Storm累计=%zu MB, TLSF占用=%zu MB, 差值=%lld MB",
                                      stormTotal / MB, poolStats.usedSize / MB, diff / static_cast<long long>(MB));
    }
    MemorySafety::GetInstance().PrintStats();
    Logger::GetInstance().LogInfo("[内存状态] StormHook管理块: %zu个, 总大小: %zu MB",
                                  StormHook::GetManagedBlockCount(), StormHook::GetTotalManagedSize() / (1024 * 1024));
    PrintTLSFPoolStats();
    PrintStormInternalStats();
}

void MemoryMonitor::PrintStormInternalStats() {
    if (gStormDllBase == 0) { Logger::GetInstance().LogWarning("Storm.dll基址未设置，跳过内部统计"); return; }
    __try {
        int activeHeaps = 0;
        for (int i = 0; i < 16; ++i) if (Storm_g_HeapActiveFlag(i) != 0) ++activeHeaps;
        Logger::GetInstance().LogInfo(
            "=== Storm内部统计: Init=%s, Err=%s, Total=%zu MB, ForceAlign=%u, ExtraPad=%u, ActiveHeaps(0..15)=%d ===",
            Storm_g_MemorySystemInitialized ? "是" : "否", Storm_g_ErrorHandlingEnabled ? "是" : "否",
            static_cast<size_t>(Storm_g_TotalAllocatedMemory) / (1024 * 1024),
            Storm_ForceAllocSizeToFour, Storm_ExtraAlignPadding, activeHeaps);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::GetInstance().LogWarning("访问Storm内部统计时发生异常: 0x%08X", GetExceptionCode());
    }
}

void MemoryMonitor::PrintTLSFPoolStats() {
    const auto s = MemoryPool::GetStats();
    constexpr size_t MB = 1024 * 1024;
    Logger::GetInstance().LogInfo(
        "=== TLSF池: 总=%zu MB, 用=%zu MB (%.1f%%), 闲=%zu MB, 峰=%zu MB, alloc=%zu, free=%zu, extend=%zu, pools=%zu ===",
        s.totalSize / MB, s.usedSize / MB, s.totalSize > 0 ? (s.usedSize * 100.0 / s.totalSize) : 0.0,
        s.freeSize / MB, s.peakUsed / MB, s.allocCount, s.freeCount, s.extendCount, MemoryPool::Internal::GetPoolCount());
}

void MemoryMonitor::PrintProcessMemory() {
    PROCESS_MEMORY_COUNTERS_EX pmc{}; pmc.cb = sizeof(pmc);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        Logger::GetInstance().LogWarning("GetProcessMemoryInfo失败: %lu", GetLastError());
        return;
    }
    constexpr size_t MB = 1024 * 1024;
    Logger::GetInstance().LogInfo("=== 进程内存: Private=%zu MB, WS=%zu MB (峰 %zu MB), Pagefile=%zu MB (峰 %zu MB) ===",
                                  pmc.PrivateUsage / MB, pmc.WorkingSetSize / MB, pmc.PeakWorkingSetSize / MB,
                                  pmc.PagefileUsage / MB, pmc.PeakPagefileUsage / MB);
}

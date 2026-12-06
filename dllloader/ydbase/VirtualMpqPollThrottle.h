#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace ydbase_vmpq_throttle {

// Event-driven directory change watcher for virtual_mpq mounted directories.
// Replaces the old 250 ms hot-path polling throttle (which could miss newly written
// dynamic assets within 250 ms, clobber pending notifications during open_path, and
// allow concurrent readers to observe a stale index during refresh) with a single
// background thread blocked on WaitForMultipleObjects(wakeEvent, changeHandles...).
// Hot-path SFile* lookups execute ZERO syscalls (only one atomic DirtyEpoch() load).
static constexpr uint64_t kDefaultPollIntervalMs = 250ull;

inline uint64_t NormalizePollTick(uint64_t tick) noexcept {
    return tick != 0ull ? tick : 1ull;
}

inline bool TryAcquirePollWindow(
    std::atomic<uint64_t>& last_poll_tick,
    uint64_t now_tick,
    uint64_t interval_ms = kDefaultPollIntervalMs) noexcept {
    const uint64_t norm_now = NormalizePollTick(now_tick);
    uint64_t prev = last_poll_tick.load(std::memory_order_acquire);
    if (prev != 0ull && norm_now >= prev && (norm_now - prev) < interval_ms) {
        return false;
    }
    return last_poll_tick.compare_exchange_strong(
        prev, norm_now, std::memory_order_acq_rel, std::memory_order_acquire);
}

inline void RecordPollTimestamp(std::atomic<uint64_t>& last_poll_tick, uint64_t now_tick) noexcept {
    last_poll_tick.store(NormalizePollTick(now_tick), std::memory_order_release);
}

inline void ResetPollWindow(std::atomic<uint64_t>& last_poll_tick) noexcept {
    last_poll_tick.store(0ull, std::memory_order_release);
}

class VirtualMpqDirWatcher {
public:
    static constexpr size_t kMaxWatchedDirs = MAXIMUM_WAIT_OBJECTS - 1u; // 63
    static constexpr uint64_t kDirtyAllMask = (1ull << 63);
    static constexpr DWORD kInvalidDirRetryMs = 250u;
    static constexpr DWORD kSyncWaitTimeoutMs = 5000u;

    explicit VirtualMpqDirWatcher(bool autoJoinOnDestroy = true) noexcept
        : m_auto_join_on_destroy(autoJoinOnDestroy) {}

    ~VirtualMpqDirWatcher() noexcept {
        if (m_auto_join_on_destroy) {
            Stop();
        } else {
            RequestStopNoWait();
        }
    }

    VirtualMpqDirWatcher(const VirtualMpqDirWatcher&) = delete;
    VirtualMpqDirWatcher& operator=(const VirtualMpqDirWatcher&) = delete;

    // Lock-free hot-path observation: 0 syscalls.
    uint64_t DirtyEpoch() const noexcept {
        return m_dirty_epoch.load(std::memory_order_acquire);
    }

    uint64_t ConsumeDirtyMask() noexcept {
        return m_dirty_mask.exchange(0ull, std::memory_order_acq_rel);
    }

    bool IsDirWatched(size_t index) const noexcept {
        if (index >= 63u) return false;
        return (m_watched_mask.load(std::memory_order_acquire) & (1ull << index)) != 0ull;
    }

    bool IsThreadRunning() const noexcept {
        return m_thread_running.load(std::memory_order_acquire);
    }

    // Reconciles watched directories synchronously with the watcher thread so newly added
    // directories have FindFirstChangeNotificationW armed BEFORE the caller scans disk,
    // while existing directories keep their live change handles without dropping pending
    // notifications. When dirs is empty, cleanly stops the thread and closes all handles.
    void SetDirectories(const std::vector<std::wstring>& dirs, std::vector<bool>* outWatched = nullptr) {
        if (outWatched) {
            outWatched->assign(dirs.size(), false);
        }
        SrwExclusive ctrlGuard(m_ctrl_lock);

        if (dirs.empty()) {
            StopLocked();
            m_watched_mask.store(0ull, std::memory_order_release);
            m_dirty_mask.store(0ull, std::memory_order_release);
            return;
        }

        if (!EnsureStartedLocked()) {
            // Failed to create thread/events: mark all unwatched so callers fall back safely.
            m_watched_mask.store(0ull, std::memory_order_release);
            m_dirty_mask.fetch_or(kDirtyAllMask, std::memory_order_acq_rel);
            m_dirty_epoch.fetch_add(1u, std::memory_order_release);
            return;
        }

        // If any existing directory already had a pending dirty bit before a directory list
        // reorder/insertion, promote to kDirtyAllMask so index shifts never drop that bit.
        if (m_dirty_mask.load(std::memory_order_acquire) != 0ull) {
            m_dirty_mask.fetch_or(kDirtyAllMask, std::memory_order_acq_rel);
        }

        HANDLE ackEv = nullptr;
        HANDLE threadHandle = nullptr;
        {
            SrwExclusive stateGuard(m_state_lock);
            m_desired_dirs = dirs;
            ++m_config_version;
            m_stop_requested = false;
            ackEv = m_sync_ack_event;
            threadHandle = m_thread;
            // Reset ackEv and signal wakeEv while holding m_state_lock (prevents
            // SetEvent racing StopLocked CloseHandle and preserves lock ordering).
            if (ackEv) {
                ::ResetEvent(ackEv);
            }
            if (m_wake_event) {
                ::SetEvent(m_wake_event);
            }
        }

        if (ackEv && threadHandle) {
            HANDLE waits[2] = { ackEv, threadHandle };
            ::WaitForMultipleObjects(2u, waits, FALSE, kSyncWaitTimeoutMs);
        }

        if (outWatched) {
            const uint64_t wmask = m_watched_mask.load(std::memory_order_acquire);
            for (size_t i = 0; i < dirs.size() && i < 63u; ++i) {
                (*outWatched)[i] = ((wmask & (1ull << i)) != 0ull);
            }
        }
    }

    // Cleanly cancels and joins the background watcher thread and closes all OS handles.
    // Must be called outside DllMain / OS Loader Lock.
    void Stop() noexcept {
        SrwExclusive ctrlGuard(m_ctrl_lock);
        StopLocked();
    }

    // Safe to call from DllMain(DLL_PROCESS_DETACH) without blocking under Loader Lock.
    // Keep SetEvent inside m_state_lock so StopLocked cannot CloseHandle concurrently.
    void RequestStopNoWait() noexcept {
        SrwExclusive stateGuard(m_state_lock);
        m_stop_requested = true;
        if (m_wake_event) {
            ::SetEvent(m_wake_event);
        }
    }

private:
    struct SrwExclusive {
        SRWLOCK& lock;
        explicit SrwExclusive(SRWLOCK& l) noexcept : lock(l) { ::AcquireSRWLockExclusive(&lock); }
        ~SrwExclusive() noexcept { ::ReleaseSRWLockExclusive(&lock); }
        SrwExclusive(const SrwExclusive&) = delete;
        SrwExclusive& operator=(const SrwExclusive&) = delete;
    };

    struct WatchSlot {
        std::wstring path;
        HANDLE handle = INVALID_HANDLE_VALUE;
        bool exists_dir = false;
    };

    static bool EqualDirPath(const std::wstring& a, const std::wstring& b) noexcept {
        return ::CompareStringOrdinal(
            a.c_str(), static_cast<int>(a.size()),
            b.c_str(), static_cast<int>(b.size()),
            TRUE) == CSTR_EQUAL;
    }

    static bool IsValidNonReparseDir(const std::wstring& dir) noexcept {
        if (dir.empty()) return false;
        const DWORD attr = ::GetFileAttributesW(dir.c_str());
        return attr != INVALID_FILE_ATTRIBUTES &&
               (attr & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
               (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
    }

    static HANDLE OpenDirChangeHandle(const std::wstring& dir) noexcept {
        if (!IsValidNonReparseDir(dir)) {
            return INVALID_HANDLE_VALUE;
        }
        return ::FindFirstChangeNotificationW(
            dir.c_str(),
            TRUE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_ATTRIBUTES);
    }

    static bool DrainAndRearmHandle(HANDLE& h) noexcept {
        if (h == INVALID_HANDLE_VALUE) return false;
        for (int i = 0; i < 32 && ::WaitForSingleObject(h, 0u) == WAIT_OBJECT_0; ++i) {
            if (!::FindNextChangeNotification(h)) {
                ::FindCloseChangeNotification(h);
                h = INVALID_HANDLE_VALUE;
                return false;
            }
        }
        return true;
    }

    static uint64_t SlotBit(size_t i) noexcept { return (i < 63u) ? (1ull << i) : kDirtyAllMask; }

    void PublishDirty(uint64_t mask) noexcept {
        m_dirty_mask.fetch_or(mask, std::memory_order_acq_rel);
        m_dirty_epoch.fetch_add(1u, std::memory_order_release);
    }

    static void CloseEventHandle(HANDLE& h) noexcept {
        if (h) { ::CloseHandle(h); h = nullptr; }
    }

    static void CloseChangeHandle(HANDLE& h) noexcept {
        if (h != INVALID_HANDLE_VALUE) { ::FindCloseChangeNotification(h); h = INVALID_HANDLE_VALUE; }
    }

    bool EnsureStartedLocked() noexcept {
        if (m_thread != nullptr) {
            if (::WaitForSingleObject(m_thread, 0u) == WAIT_TIMEOUT) return true;
            CloseEventHandle(m_thread);
            m_thread_running.store(false, std::memory_order_release);
        }
        if (!m_wake_event && !(m_wake_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr))) return false;
        if (!m_sync_ack_event && !(m_sync_ack_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr))) {
            CloseEventHandle(m_wake_event);
            return false;
        }
        { SrwExclusive stateGuard(m_state_lock); m_stop_requested = false; }
        m_thread = ::CreateThread(nullptr, 0u, &WatcherThreadProc, this, 0u, nullptr);
        if (!m_thread) {
            CloseEventHandle(m_sync_ack_event);
            CloseEventHandle(m_wake_event);
            return false;
        }
        m_thread_running.store(true, std::memory_order_release);
        return true;
    }

    void StopLocked() noexcept {
        HANDLE threadToJoin = m_thread;
        {
            SrwExclusive stateGuard(m_state_lock);
            m_stop_requested = true;
            m_desired_dirs.clear();
            ++m_config_version;
            if (m_wake_event) ::SetEvent(m_wake_event);
        }
        bool joinedCleanly = (threadToJoin == nullptr);
        if (threadToJoin) {
            joinedCleanly = (::WaitForSingleObject(threadToJoin, kSyncWaitTimeoutMs) == WAIT_OBJECT_0);
            CloseEventHandle(m_thread);
        }
        m_thread_running.store(false, std::memory_order_release);
        if (joinedCleanly) {
            SrwExclusive stateGuard(m_state_lock);
            CloseEventHandle(m_sync_ack_event);
            CloseEventHandle(m_wake_event);
        }
    }

    static DWORD WINAPI WatcherThreadProc(LPVOID param) noexcept {
        auto* self = reinterpret_cast<VirtualMpqDirWatcher*>(param);
        if (self) {
            self->ThreadLoop();
        }
        return 0u;
    }

    void PublishWatchedMask(const std::vector<WatchSlot>& slots) noexcept {
        uint64_t mask = 0ull;
        for (size_t i = 0; i < slots.size() && i < 63u; ++i) {
            if (slots[i].handle != INVALID_HANDLE_VALUE) {
                mask |= (1ull << i);
            }
        }
        m_watched_mask.store(mask, std::memory_order_release);
    }

    void ThreadLoop() noexcept {
        std::vector<WatchSlot> localSlots;
        uint64_t appliedVersion = 0ull;
        HANDLE lastAckEv = nullptr;

        try {
        for (;;) {
            bool shouldStop = false;
            bool versionChanged = false;
            std::vector<std::wstring> desiredCopy;
            HANDLE wakeEv = nullptr;
            HANDLE ackEv = nullptr;

            {
                SrwExclusive stateGuard(m_state_lock);
                shouldStop = m_stop_requested;
                wakeEv = m_wake_event;
                ackEv = m_sync_ack_event;
                lastAckEv = ackEv;
                if (!shouldStop && m_config_version != appliedVersion) {
                    desiredCopy = m_desired_dirs;
                    appliedVersion = m_config_version;
                    versionChanged = true;
                }
            }

            if (shouldStop || !wakeEv) {
                break;
            }

            if (versionChanged) {
                std::vector<WatchSlot> nextSlots;
                nextSlots.reserve(desiredCopy.size());
                uint64_t pendingMask = 0ull;
                bool anyIndexShifted = (desiredCopy.size() != localSlots.size());

                for (size_t i = 0; i < desiredCopy.size(); ++i) {
                    const std::wstring& dir = desiredCopy[i];
                    WatchSlot slot{ dir, INVALID_HANDLE_VALUE, false };
                    bool reused = false;

                    for (size_t oldIdx = 0; oldIdx < localSlots.size(); ++oldIdx) {
                        auto& old = localSlots[oldIdx];
                        if (!old.path.empty() && EqualDirPath(old.path, dir)) {
                            slot.handle = old.handle;
                            slot.exists_dir = old.exists_dir;
                            old.handle = INVALID_HANDLE_VALUE;
                            old.path.clear();
                            reused = true;
                            if (oldIdx != i) anyIndexShifted = true;
                            break;
                        }
                    }

                    if (reused && slot.handle != INVALID_HANDLE_VALUE) {
                        if (::WaitForSingleObject(slot.handle, 0u) == WAIT_OBJECT_0) {
                            DrainAndRearmHandle(slot.handle);
                            pendingMask |= SlotBit(i);
                        }
                        if (i >= kMaxWatchedDirs) CloseChangeHandle(slot.handle);
                    } else {
                        if (!reused) anyIndexShifted = true;
                        slot.exists_dir = IsValidNonReparseDir(dir);
                        if (slot.exists_dir && i < kMaxWatchedDirs) {
                            slot.handle = OpenDirChangeHandle(dir);
                            if (reused && slot.handle != INVALID_HANDLE_VALUE) pendingMask |= SlotBit(i);
                        }
                    }
                    nextSlots.push_back(std::move(slot));
                }

                // Promote dirty mask to kDirtyAllMask on slot shift/reorder.
                if (anyIndexShifted && !localSlots.empty()) pendingMask |= kDirtyAllMask;

                for (auto& old : localSlots) CloseChangeHandle(old.handle);
                localSlots.swap(nextSlots);
                PublishWatchedMask(localSlots);
                if (pendingMask != 0ull) PublishDirty(pendingMask);
                if (ackEv) ::SetEvent(ackEv);
            }

            HANDLE waitHandles[MAXIMUM_WAIT_OBJECTS]{};
            size_t slotForWait[MAXIMUM_WAIT_OBJECTS]{};
            DWORD waitCount = 0u;
            waitHandles[waitCount++] = wakeEv;

            bool hasRetryableInvalidDir = false;
            for (size_t i = 0; i < localSlots.size() && i < kMaxWatchedDirs; ++i) {
                if (localSlots[i].handle != INVALID_HANDLE_VALUE) {
                    slotForWait[waitCount] = i;
                    waitHandles[waitCount++] = localSlots[i].handle;
                } else {
                    hasRetryableInvalidDir = true;
                }
            }

            const DWORD res = ::WaitForMultipleObjects(waitCount, waitHandles, FALSE, hasRetryableInvalidDir ? kInvalidDirRetryMs : INFINITE);
            if (res == WAIT_OBJECT_0) continue;

            uint64_t dirtyMask = 0ull;
            bool watchedChanged = false;
            if (res > WAIT_OBJECT_0 && res < WAIT_OBJECT_0 + waitCount) {
                const DWORD firstIdx = res - WAIT_OBJECT_0;
                for (DWORD w = firstIdx; w < waitCount; ++w) {
                    const size_t slotIdx = slotForWait[w];
                    HANDLE& h = localSlots[slotIdx].handle;
                    if (h != INVALID_HANDLE_VALUE && (w == firstIdx || ::WaitForSingleObject(h, 0u) == WAIT_OBJECT_0)) {
                        if (!DrainAndRearmHandle(h)) {
                            localSlots[slotIdx].exists_dir = IsValidNonReparseDir(localSlots[slotIdx].path);
                            watchedChanged = true;
                        }
                        dirtyMask |= SlotBit(slotIdx);
                    }
                }
            } else if (res == WAIT_TIMEOUT) {
                for (size_t i = 0; i < localSlots.size() && i < kMaxWatchedDirs; ++i) {
                    if (localSlots[i].handle == INVALID_HANDLE_VALUE && IsValidNonReparseDir(localSlots[i].path)) {
                        localSlots[i].exists_dir = true;
                        localSlots[i].handle = OpenDirChangeHandle(localSlots[i].path);
                        if (localSlots[i].handle != INVALID_HANDLE_VALUE) watchedChanged = true;
                        dirtyMask |= SlotBit(i);
                    }
                }
            } else {
                ::Sleep(10u);
            }
            if (watchedChanged) PublishWatchedMask(localSlots);
            if (dirtyMask != 0ull) PublishDirty(dirtyMask);
        }
        } catch (...) {
            if (lastAckEv) ::SetEvent(lastAckEv);
        }

        for (auto& slot : localSlots) CloseChangeHandle(slot.handle);
        m_watched_mask.store(0ull, std::memory_order_release);
        m_thread_running.store(false, std::memory_order_release);
    }

    bool m_auto_join_on_destroy = true;
    SRWLOCK m_ctrl_lock = SRWLOCK_INIT;
    SRWLOCK m_state_lock = SRWLOCK_INIT;

    HANDLE m_thread = nullptr;
    HANDLE m_wake_event = nullptr;
    HANDLE m_sync_ack_event = nullptr;

    std::vector<std::wstring> m_desired_dirs;
    uint64_t m_config_version = 0ull;
    bool m_stop_requested = false;

    std::atomic<uint64_t> m_dirty_epoch{ 1ull };
    std::atomic<uint64_t> m_dirty_mask{ 0ull };
    std::atomic<uint64_t> m_watched_mask{ 0ull };
    std::atomic<bool> m_thread_running{ false };
};

} // namespace ydbase_vmpq_throttle

#pragma once
// ============================================================================
// OpenDzSync.h — Pure Open-Source C++17 DzSync* Data Synchronization Engine
// Implements:
//   DzTriggerRegisterSyncData, DzSyncData, DzSyncBuffer, DzSyncDataImmediately,
//   DzGetTriggerSyncData, DzGetTriggerSyncPlayer, DzGetTriggerSyncPrefix
// ============================================================================
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace opendz_sync {

struct SyncListener {
    uint32_t triggerHandle = 0u;
    std::string prefix;
    bool serverOnly = false;
};

struct SyncEventFrame {
    uint32_t playerHandle = 0u;
    std::string prefix;
    std::string data;
};

class SyncEngine {
public:
    using TriggerInvoker = std::function<void(uint32_t triggerHandle)>;

    void Register(uint32_t triggerHandle, const char* prefix, bool serverOnly) {
        if (!triggerHandle || !prefix) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& entry : m_listeners) {
            if (entry.triggerHandle == triggerHandle && entry.prefix == prefix) {
                entry.serverOnly = serverOnly;
                return;
            }
        }
        m_listeners.push_back({ triggerHandle, std::string(prefix), serverOnly });
    }

    // Dispatches sync data locally (and supports nested re-entrant sync calls via stack).
    size_t Dispatch(
        uint32_t senderPlayerHandle,
        const char* prefix,
        const char* data,
        const TriggerInvoker& invoker) {
        if (!prefix || !invoker) return 0u;
        const std::string pfx(prefix);
        const std::string payload(data ? data : "");

        std::vector<uint32_t> targets;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            targets.reserve(m_listeners.size());
            for (const auto& entry : m_listeners) {
                if (entry.prefix == pfx) {
                    targets.push_back(entry.triggerHandle);
                }
            }
        }
        if (targets.empty()) return 0u;

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_eventStack.push_back({ senderPlayerHandle, pfx, payload });
        }
        struct StackPopGuard {
            SyncEngine* self;
            ~StackPopGuard() noexcept {
                std::lock_guard<std::mutex> lock(self->m_mutex);
                if (!self->m_eventStack.empty()) self->m_eventStack.pop_back();
            }
        } popGuard{ this };

        size_t fired = 0u;
        for (uint32_t trig : targets) {
            invoker(trig);
            ++fired;
        }
        return fired;
    }

    std::string CurrentData() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_eventStack.empty() ? std::string{} : m_eventStack.back().data;
    }

    std::string CurrentPrefix() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_eventStack.empty() ? std::string{} : m_eventStack.back().prefix;
    }

    uint32_t CurrentPlayer() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_eventStack.empty() ? 0u : m_eventStack.back().playerHandle;
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_listeners.clear();
        m_eventStack.clear();
    }

    size_t ListenerCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_listeners.size();
    }

private:
    mutable std::mutex m_mutex;
    std::vector<SyncListener> m_listeners;
    std::vector<SyncEventFrame> m_eventStack;
};

} // namespace opendz_sync

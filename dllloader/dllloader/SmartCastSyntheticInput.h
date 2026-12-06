#pragma once
#include <Windows.h>
#include <array>

namespace SmartCastSyntheticInput {

struct ActiveSend {
    HWND hwnd = nullptr;
    UINT message = 0;
    WPARAM wParam = 0;
    LPARAM lParam = 0;
    bool consumed = false;
    ActiveSend* previous = nullptr;
};

struct QueuedRewrite {
    HWND hwnd = nullptr;
    UINT message = 0;
    WPARAM wParam = 0;
    LPARAM lParam = 0;
    DWORD tick = 0;
    bool active = false;
};

inline ActiveSend*& CurrentSendStack() noexcept {
    thread_local ActiveSend* top = nullptr;
    return top;
}

inline std::array<QueuedRewrite, 8>& CurrentRewriteRing() noexcept {
    thread_local std::array<QueuedRewrite, 8> ring{};
    return ring;
}

inline size_t& CurrentRewriteCursor() noexcept {
    thread_local size_t cursor = 0;
    return cursor;
}

class ScopedSend {
    ActiveSend node_;
public:
    ScopedSend(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept
        : node_{ hwnd, message, wParam, lParam, false, CurrentSendStack() } {
        CurrentSendStack() = &node_;
    }
    ScopedSend(const ScopedSend&) = delete;
    ScopedSend& operator=(const ScopedSend&) = delete;
    ~ScopedSend() noexcept {
        CurrentSendStack() = node_.previous;
    }
};

inline void MarkQueuedRewrite(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    auto& ring = CurrentRewriteRing();
    auto& cursor = CurrentRewriteCursor();
    ring[cursor % ring.size()] = { hwnd, message, wParam, lParam, GetTickCount(), true };
    ++cursor;
}

inline bool IsActiveSend(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    for (ActiveSend* cur = CurrentSendStack(); cur != nullptr; cur = cur->previous) {
        if (!cur->consumed && cur->hwnd == hwnd && cur->message == message &&
            cur->wParam == wParam && cur->lParam == lParam) {
            return true;
        }
    }
    return false;
}

inline bool IsSyntheticOrQueuedRewrite(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    for (ActiveSend* cur = CurrentSendStack(); cur != nullptr; cur = cur->previous) {
        if (!cur->consumed && cur->hwnd == hwnd && cur->message == message &&
            cur->wParam == wParam && cur->lParam == lParam) {
            return true;
        }
    }
    auto& ring = CurrentRewriteRing();
    const DWORD now = GetTickCount();
    for (auto& entry : ring) {
        if (!entry.active) continue;
        if (static_cast<DWORD>(now - entry.tick) > 250u) {
            entry.active = false;
            continue;
        }
        if (entry.hwnd == hwnd && entry.message == message &&
            entry.wParam == wParam && entry.lParam == lParam) {
            return true;
        }
    }
    return false;
}

inline bool ConsumeIfSynthetic(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    for (ActiveSend* cur = CurrentSendStack(); cur != nullptr; cur = cur->previous) {
        if (!cur->consumed && cur->hwnd == hwnd && cur->message == message &&
            cur->wParam == wParam && cur->lParam == lParam) {
            cur->consumed = true;
            return true;
        }
    }
    auto& ring = CurrentRewriteRing();
    const DWORD now = GetTickCount();
    for (auto& entry : ring) {
        if (!entry.active) continue;
        if (static_cast<DWORD>(now - entry.tick) > 250u) {
            entry.active = false;
            continue;
        }
        if (entry.hwnd == hwnd && entry.message == message &&
            entry.wParam == wParam && entry.lParam == lParam) {
            entry.active = false;
            return true;
        }
    }
    return false;
}

} // namespace SmartCastSyntheticInput

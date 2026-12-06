#pragma once
#include <Windows.h>
#include <atomic>
#include <memory>

namespace WfeSource {
template <class Derived, class StateT>
class ReloadHandle {
public:
    ReloadHandle() = default;
    ReloadHandle(const ReloadHandle&) = delete;
    ReloadHandle& operator=(const ReloadHandle&) = delete;
    bool Publish() { auto* d = static_cast<Derived*>(this); return d->Current() && d->PublishPrepared(); }
protected:
    struct FlagGuard {
        bool& flag;
        explicit FlagGuard(bool& value) noexcept : flag(value) { flag = true; }
        ~FlagGuard() { flag = false; }
    };
    const DWORD creator_ = GetCurrentThreadId();
    std::unique_ptr<StateT> state_;
    bool busy_ = false;
    mutable bool checking_ = false;

    template <class T> static void SwapNoThrow(T& a, T& b) noexcept {
        static_assert(std::is_nothrow_swappable_v<T>); using std::swap; swap(a, b);
    }
    bool ReadyBase(const std::atomic<DWORD>* owner = nullptr) const noexcept {
        return GetCurrentThreadId() == creator_ && !busy_ && !checking_ &&
            (!owner || owner->load(std::memory_order_acquire) == creator_);
    }
    template <class SettingsT, class BuildFn>
    const char* PrepareWith(const std::atomic<DWORD>& owner, bool ready, const SettingsT& settings, BuildFn&& build, const char* err) {
        if (!ReadyBase(&owner) || state_ || !ready) return err;
        FlagGuard guard(busy_);
        try {
            if (!settings.Valid()) return err;
            if (const char* msg = build(state_)) { state_.reset(); return msg; }
            if (!state_->Matches()) { state_.reset(); return err; }
            return nullptr;
        } catch (...) { state_.reset(); return err; }
    }
    bool CurrentWith(const std::atomic<DWORD>& owner) const {
        if (!ReadyBase(&owner) || !state_) return false;
        FlagGuard guard(checking_); return state_->Matches();
    }
    bool CurrentTimer() const {
        if (!ReadyBase() || !state_) return false;
        FlagGuard guard(checking_); return state_->Matches(creator_);
    }
    template <class OnPublish>
    bool PublishWith(OnPublish&& publish) {
        if (!ReadyBase() || !state_) return false;
        FlagGuard guard(busy_); publish(*state_); state_.reset(); return true;
    }
    bool CancelState() {
        if (!ReadyBase()) return false;
        FlagGuard guard(busy_); state_.reset(); return true;
    }
    bool CancelTimerState() {
        if (!ReadyBase()) return false;
        FlagGuard guard(busy_);
        if (state_) { state_->base.ClearTimers(); state_.reset(); }
        return true;
    }
    template <class SettingsT, class BuildFn>
    const char* PrepareTimer(const std::atomic<DWORD>& owner, bool ready, const SettingsT& settings, BuildFn&& build, const char* err) {
        if (!ReadyBase(&owner) || state_ || !ready) return err;
        FlagGuard guard(busy_);
        auto reject = [&](const char* msg) { if (state_) { state_->base.ClearTimers(); state_.reset(); } return msg; };
        try {
            if (!settings.Valid()) return err;
            state_ = std::make_unique<StateT>();
            if (const char* msg = build(*state_)) return reject(msg);
            return nullptr;
        } catch (...) { return reject(err); }
    }
    template <class SettingsT, class OnSwap>
    bool PublishTimer(SettingsT& liveSettings, UINT_PTR& liveTimer, HWND& liveWin, OnSwap&& onSwap) {
        if (!ReadyBase() || !state_ || !state_->settings) return false;
        SwapNoThrow(liveSettings, *state_->settings);
        state_->base.SwapTimer(liveTimer, liveWin);
        onSwap();
        if (state_->base.retired) state_->settings.reset(); else state_.reset();
        return true;
    }
};
}

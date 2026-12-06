#pragma once
#include <Windows.h>
#include "third_party/detours/detours.h"
#include <array>
#include "DetourThreads.h"

namespace WfeSource::Hooks {
struct State {
    bool active = false, failed = false;
    unsigned depth = 0, count = 0, committedCount = 0;
    std::array<void(*)(), 32> undo{};
    std::array<void(*)() noexcept, 32> committed{};
};
inline thread_local State state;
inline LONG Begin() {
    if (!state.active) return DetourTransactionBegin();
    if (state.depth) { state.failed = true; return ERROR_INVALID_OPERATION; }
    state.depth = 1; return NO_ERROR;
}
inline LONG Commit() {
    if (!state.active) return DetourTransactionCommit();
    if (state.depth != 1) { state.failed = true; return ERROR_INVALID_OPERATION; }
    state.depth = 0; return state.failed ? ERROR_INVALID_OPERATION : NO_ERROR;
}
inline LONG Abort() {
    if (!state.active) return DetourTransactionAbort();
    state.failed = true; state.depth = 0; return NO_ERROR;
}
inline void OnRollback(void(*undo)()) {
    if (!state.active) return;
    if (!undo || state.count >= state.undo.size()) { state.failed = true; return; }
    state.undo[state.count++] = undo;
}
inline void OnCommit(void(*callback)() noexcept) {
    if (!state.active || !callback || state.committedCount >= state.committed.size()) { state.failed = true; return; }
    state.committed[state.committedCount++] = callback;
}
inline void Rollback() {
    const auto undo = state.undo; const auto count = state.count; state = {};
    for (unsigned i = count; i > 0; --i) undo[i - 1]();
}
class Batch {
    const DWORD creator_ = GetCurrentThreadId();
    bool owned_ = false;
    bool IsCreator() const noexcept { return GetCurrentThreadId() == creator_; }
public:
    Batch() = default; Batch(const Batch&) = delete; Batch& operator=(const Batch&) = delete;
    ~Batch() { Cancel(); }
    LONG Start() {
        if (!IsCreator() || owned_ || state.active) return ERROR_INVALID_OPERATION;
        if (const auto r = DetourTransactionBegin(); r != NO_ERROR) return r;
        if (DetourUpdateThread(GetCurrentThread()) != NO_ERROR) { DetourTransactionAbort(); return ERROR_INVALID_OPERATION; }
        state = {}; state.active = owned_ = true; return NO_ERROR;
    }
    LONG Finish() {
        if (!IsCreator() || !owned_) return ERROR_INVALID_OPERATION;
        if (state.failed || state.depth) { Cancel(); return ERROR_INVALID_OPERATION; }
        StormBreaker::DetourThreadScope threads;
        const auto r = threads.Commit(); owned_ = false;
        if (r == NO_ERROR) {
            const auto cb = state.committed; const auto n = state.committedCount; state = {};
            for (unsigned i = 0; i < n; ++i) cb[i]();
        } else Rollback();
        return r;
    }
    void Cancel() { if (IsCreator() && owned_) { DetourTransactionAbort(); owned_ = false; Rollback(); } }
};
template <class Fn>
inline const char* RunInBatch(const char* startErr, const char* commitErr, Fn&& body) {
    Batch batch; const bool own = !state.active;
    if (own && batch.Start() != NO_ERROR) return startErr;
    if (const char* err = body()) return err;
    return own && batch.Finish() != NO_ERROR ? commitErr : nullptr;
}
struct ScopedFlag {
    bool& flag;
    explicit ScopedFlag(bool& value) noexcept : flag(value) { flag = true; }
    ~ScopedFlag() { flag = false; }
    ScopedFlag(const ScopedFlag&) = delete; ScopedFlag& operator=(const ScopedFlag&) = delete;
};
struct PulseLeaveGuard {
    bool& pulsing; bool& pending; void (*leave)();
    PulseLeaveGuard(bool& p, bool& pend, void (*fn)()) noexcept : pulsing(p), pending(pend), leave(fn) { pulsing = true; }
    ~PulseLeaveGuard() { pulsing = false; if (pending) { pending = false; leave(); } }
};
struct Entry { void** target; void* detour; };
template <class Fn, class Detour> inline Entry MakeEntry(Fn& target, Detour detour) noexcept {
    return { reinterpret_cast<void**>(&target), reinterpret_cast<void*>(detour) };
}
inline bool AttachBatch(std::initializer_list<Entry> entries) noexcept {
    for (const auto& e : entries) if (!e.target || !*e.target || !e.detour) return false;
    if (Begin() != NO_ERROR) return false;
    bool ok = DetourUpdateThread(GetCurrentThread()) == NO_ERROR;
    for (const auto& e : entries) if (ok) ok = DetourAttach(e.target, e.detour) == NO_ERROR;
    if (!ok) { Abort(); return false; }
    return Commit() == NO_ERROR;
}
template <class Fn> inline bool AttachOne(Fn& target, void* detour) noexcept {
    return AttachBatch({ { reinterpret_cast<void**>(&target), detour } });
}
template <class Fn> inline bool AttachTarget(Fn& target, uintptr_t address, void* detour) noexcept {
    if (!address) return false;
    target = reinterpret_cast<Fn>(address);
    if (AttachOne(target, detour)) return true;
    target = nullptr; return false;
}
inline bool PinModule(const void* address, HMODULE* out = nullptr) noexcept {
    HMODULE mod = nullptr;
    const bool ok = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(address), &mod) != FALSE;
    if (out) *out = ok ? mod : nullptr;
    return ok;
}
inline bool HasLegacyWfe() noexcept { return GetModuleHandleW(L"WFEDll.dll") != nullptr || GetModuleHandleW(L"WFE.mix") != nullptr; }
}

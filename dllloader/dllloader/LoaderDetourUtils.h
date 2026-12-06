#pragma once
#include <Windows.h>
#include <cstddef>
#include "third_party/detours/detours.h"
#include "DetourThreads.h"

namespace LoaderDetourUtils {

struct Entry {
    void** target;
    void* replacement;
};

template <bool Attach>
inline LONG RunDetourBatchImpl(const Entry* entries, size_t count) noexcept {
    if (!entries || count == 0) return NO_ERROR;
    StormBreaker::DetourThreadScope threads;
    LONG err = threads.Ready();
    if (err != NO_ERROR) return err;
    err = DetourTransactionBegin();
    if (err != NO_ERROR) return err;
    err = DetourUpdateThread(GetCurrentThread());
    for (size_t i = 0; err == NO_ERROR && i < count; ++i) {
        if (!entries[i].target || !*entries[i].target) continue;
        if constexpr (Attach) err = DetourAttach(entries[i].target, entries[i].replacement);
        else err = DetourDetach(entries[i].target, entries[i].replacement);
    }
    if (err != NO_ERROR) {
        DetourTransactionAbort();
        return err;
    }
    return threads.Commit();
}

inline LONG AttachBatch(const Entry* entries, size_t count) noexcept {
    return RunDetourBatchImpl<true>(entries, count);
}
inline LONG DetachBatch(const Entry* entries, size_t count) noexcept {
    return RunDetourBatchImpl<false>(entries, count);
}
inline LONG AttachOne(void*& target, void* replacement) noexcept {
    if (!target) return NO_ERROR;
    const Entry entry{ &target, replacement };
    return RunDetourBatchImpl<true>(&entry, 1);
}
inline LONG DetachOne(void*& target, void* replacement) noexcept {
    if (!target) return NO_ERROR;
    const Entry entry{ &target, replacement };
    return RunDetourBatchImpl<false>(&entry, 1);
}

} // namespace LoaderDetourUtils

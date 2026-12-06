#pragma once
#include <Windows.h>
#include "third_party/detours/detours.h"

namespace StormBreaker {
// Prepare this scope before starting a transaction. Enlist is allocation-free
// on the process/CRT heap: stopped threads may own either heap's lock.
// Commit/abort must precede destruction, since Detours borrows the thread handles.
class DetourThreadScope {
public:
    using NextThread = LONG (NTAPI*)(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);
    explicit DetourThreadScope(NextThread next = nullptr) noexcept {
        next_ = next ? next : reinterpret_cast<NextThread>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtGetNextThread"));
        entries_ = static_cast<Entry*>(VirtualAlloc(nullptr, sizeof(Entry) * capacity_, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    }
    ~DetourThreadScope() {
        for (DWORD i = 0; i < count_; ++i) CloseHandle(entries_[i].handle);
        if (entries_) VirtualFree(entries_, 0, MEM_RELEASE);
    }
    DetourThreadScope(const DetourThreadScope&) = delete;
    DetourThreadScope& operator=(const DetourThreadScope&) = delete;
    LONG Ready() const noexcept { return !next_ ? ERROR_NOT_SUPPORTED : !entries_ ? ERROR_NOT_ENOUGH_MEMORY : NO_ERROR; }
    LONG Enlist() noexcept {
        if (LONG error = Ready()) return error;
        const DWORD current = GetCurrentThreadId();
        constexpr ACCESS_MASK access = THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION | SYNCHRONIZE;
        // Repeat until no new live thread remains. Once all other threads are
        // suspended they cannot spawn another caller during the code rewrite.
        for (DWORD pass = 0; pass < capacity_; ++pass) {
            DWORD added = 0;
            HANDLE cursor = nullptr; bool temporary = false;
            for (;;) {
                HANDLE next = nullptr;
                LONG status = next_(GetCurrentProcess(), cursor, access, 0, 0, &next);
                if (temporary) CloseHandle(cursor);
                temporary = false; cursor = next;
                if (static_cast<ULONG>(status) == 0x8000001AUL) break; // STATUS_NO_MORE_ENTRIES
                if (status < 0) { if (next) CloseHandle(next); return ERROR_ACCESS_DENIED; }
                if (!next) return ERROR_INVALID_HANDLE;
                DWORD id = GetThreadId(next);
                if (!id) { LONG error = GetLastError(); CloseHandle(next); return error ? error : ERROR_INVALID_HANDLE; }
                bool already = id == current;
                for (DWORD i = 0; !already && i < count_; ++i)
                    already = entries_[i].id == id && WaitForSingleObject(entries_[i].handle, 0) == WAIT_TIMEOUT;
                if (already || WaitForSingleObject(next, 0) == WAIT_OBJECT_0) { temporary = true; continue; }
                if (count_ == capacity_) { CloseHandle(next); return ERROR_TOO_MANY_TCBS; }
                entries_[count_++] = { next, id };
                LONG error = DetourUpdateThread(next);
                if (error) return error;
                ++added;
            }
            if (!added) return NO_ERROR;
        }
        return ERROR_BUSY;
    }
    LONG Commit() noexcept {
        LONG error = Enlist();
        if (error) { DetourTransactionAbort(); return error; }
        return DetourTransactionCommit();
    }
private:
    struct Entry { HANDLE handle; DWORD id; };
    static constexpr DWORD capacity_ = 4096;
    NextThread next_ = nullptr;
    Entry* entries_ = nullptr;
    DWORD count_ = 0;
};
}

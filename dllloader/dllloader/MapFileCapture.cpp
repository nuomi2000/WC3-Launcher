#include <Windows.h>
#include <atomic>
#include <array>
#include <string>
#include <unordered_set>
#include <memory>
#include <cstring>
#include "LoaderDetourUtils.h"
#include "LoaderWinUtils.h"
#include "MapFileCapture.h"

namespace MapFileCapture {
namespace {
using OpenFileEx = BOOL(WINAPI*)(HANDLE, const char*, DWORD, HANDLE*);
using OpenFile = BOOL(WINAPI*)(const char*, HANDLE*);
OpenFileEx g_openEx = nullptr;
OpenFile g_open = nullptr;
auto g_write = &WriteFile;
auto g_flush = &FlushFileBuffers;
std::atomic<bool> g_enabled{false}, g_stop{false};
SRWLOCK g_lock = SRWLOCK_INIT;
constexpr unsigned kSlots = 4096, kNameBytes = 260;
struct Queue { char names[kSlots][kNameBytes]{}; unsigned read = 0, write = 0; };
Queue* g_queue = nullptr;
bool g_queueOwned = false;
std::wstring g_marker, g_log, g_ack;
bool g_initialized = false;

bool CopyName(const char* name, char* output) {
    if (!name) return false;
    __try {
        for (unsigned i = 0; i < kNameBytes; i++) {
            const char ch = name[i];
            if (ch == '\r' || ch == '\n') return false;
            output[i] = ch;
            if (!ch) return i != 0;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return false;
}
void Collect(const char* name) {
    if (!g_enabled.load(std::memory_order_relaxed) || g_stop.load(std::memory_order_relaxed)) return;
    char copy[kNameBytes]{};
    if (!CopyName(name, copy) || !TryAcquireSRWLockExclusive(&g_lock)) return;
    if (g_queue && g_enabled.load(std::memory_order_relaxed)) {
        unsigned next = (g_queue->write + 1) % kSlots;
        if (next != g_queue->read) {
            memcpy(g_queue->names[g_queue->write], copy, sizeof(copy)); g_queue->write = next;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}
BOOL WINAPI HookOpenEx(HANDLE archive, const char* name, DWORD scope, HANDLE* file) {
    BOOL result = g_openEx(archive, name, scope, file); DWORD error = GetLastError();
    if (result) Collect(name); SetLastError(error); return result;
}
BOOL WINAPI HookOpen(const char* name, HANDLE* file) {
    BOOL result = g_open(name, file); DWORD error = GetLastError();
    if (result) Collect(name); SetLastError(error); return result;
}
bool FreshHeartbeat() {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(g_marker.c_str(), GetFileExInfoStandard, &data)) return false;
    FILETIME now{}; GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER time{}, written{};
    time.LowPart = now.dwLowDateTime; time.HighPart = now.dwHighDateTime;
    written.LowPart = data.ftLastWriteTime.dwLowDateTime; written.HighPart = data.ftLastWriteTime.dwHighDateTime;
    return time.QuadPart >= written.QuadPart && time.QuadPart - written.QuadPart < 15ULL * 10000000;
}
std::string Utf8Name(const char* name) {
    return LoaderWinUtils::WideToUtf8(LoaderWinUtils::MultiByteToWideAuto(name, -1));
}
DWORD WINAPI Worker(void*) {
    try {
        std::unordered_set<std::string> seen;
        std::unique_ptr<Queue> batch;
        HANDLE output = INVALID_HANDLE_VALUE; ULONGLONG bytes = 0;
        // Initialize publishes collection readiness before this thread runs.
        // Retain that active session if stop arrives before the first poll.
        bool wasEnabled = g_enabled.load(), acknowledge = false;
        if (wasEnabled) DeleteFileW(g_ack.c_str());
        std::string pending;
        size_t offset = 0;
        constexpr ULONGLONG limit = 32ULL * 1024 * 1024;
        while (!g_stop.load()) {
            bool enabled = FreshHeartbeat();
            if (enabled && !wasEnabled) {
                if (pending.empty()) seen.clear();
                acknowledge = false; DeleteFileW(g_ack.c_str());
            }
            if (!enabled && wasEnabled) acknowledge = true;
            // Lazily allocate the capture queues only while capture is active or draining.
            if (enabled || acknowledge) {
                if (!batch) batch = std::make_unique<Queue>();
                AcquireSRWLockExclusive(&g_lock);
                if (!g_queue) {
                    g_queue = new Queue();
                    g_queueOwned = true;
                }
                ReleaseSRWLockExclusive(&g_lock);
            }
            // A failed initial open must still recover after the heartbeat is
            // removed, so queued names can be flushed and stop acknowledged.
            if ((enabled || acknowledge) && output == INVALID_HANDLE_VALUE) {
                const DWORD logAttrs = GetFileAttributesW(g_log.c_str());
                if (logAttrs == INVALID_FILE_ATTRIBUTES || (logAttrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0) {
                    output = CreateFileW(g_log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                    if (output != INVALID_HANDLE_VALUE) {
                        BY_HANDLE_FILE_INFORMATION bhfi{};
                        if (!GetFileInformationByHandle(output, &bhfi) || (bhfi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
                            CloseHandle(output);
                            output = INVALID_HANDLE_VALUE;
                        }
                    }
                }
                LARGE_INTEGER size{}; if (output != INVALID_HANDLE_VALUE && GetFileSizeEx(output, &size)) bytes = size.QuadPart;
            }
            g_enabled.store(enabled && output != INVALID_HANDLE_VALUE && bytes + pending.size() - offset < limit && seen.size() < 100000);
            unsigned count = 0;
            bool drained = true;
            Queue* toDelete = nullptr;
            AcquireSRWLockExclusive(&g_lock);
            if (g_queue) {
                while (output != INVALID_HANDLE_VALUE && g_queue->read != g_queue->write && count < kSlots) {
                    if (!batch) {
                        ReleaseSRWLockExclusive(&g_lock);
                        batch = std::make_unique<Queue>();
                        AcquireSRWLockExclusive(&g_lock);
                        if (!g_queue) break;
                        continue;
                    }
                    memcpy(batch->names[count++], g_queue->names[g_queue->read], kNameBytes);
                    g_queue->read = (g_queue->read + 1) % kSlots;
                }
                drained = (g_queue->read == g_queue->write);
                if (!enabled && !acknowledge && pending.empty() && drained && count == 0 &&
                    g_queueOwned && !g_enabled.load(std::memory_order_relaxed)) {
                    toDelete = g_queue;
                    g_queue = nullptr;
                    g_queueOwned = false;
                }
            }
            ReleaseSRWLockExclusive(&g_lock);
            delete toDelete;
            if (!enabled && !acknowledge && pending.empty() && drained && count == 0) {
                batch.reset();
                if (!seen.empty()) {
                    std::unordered_set<std::string>().swap(seen);
                }
            }
            if (output != INVALID_HANDLE_VALUE) {
                for (unsigned i = 0; i < count && seen.size() < 100000; i++) {
                    auto name = Utf8Name(batch->names[i]);
                    if (!name.empty() && bytes + pending.size() - offset + name.size() + 2 <= limit && seen.insert(name).second)
                        pending += name + "\r\n";
                }
                // Keep queued names and the exact unwritten suffix until both
                // the append and its flush succeed. Never rely on a second open
                // of the same resource to recover from an I/O failure.
                if (offset < pending.size()) {
                    DWORD written = 0;
                    const DWORD remaining = static_cast<DWORD>(pending.size() - offset);
                    if (g_write(output, pending.data() + offset, remaining, &written, nullptr) && written <= remaining) {
                        bytes += written; offset += written;
                    }
                }
                if (offset == pending.size() && (!pending.empty() || acknowledge) && g_flush(output)) {
                    pending.clear(); offset = 0;
                    if (acknowledge && drained) {
                        const DWORD ackAttrs = GetFileAttributesW(g_ack.c_str());
                        if (ackAttrs == INVALID_FILE_ATTRIBUTES || (ackAttrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0) {
                            HANDLE ack = CreateFileW(g_ack.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                            if (ack != INVALID_HANDLE_VALUE) { CloseHandle(ack); acknowledge = false; }
                        } else {
                            acknowledge = false;
                        }
                    }
                }
            }
            wasEnabled = enabled;
            Sleep(500);
        }
        if (output != INVALID_HANDLE_VALUE) CloseHandle(output);
    } catch (...) { g_enabled.store(false); }
    return 0;
}
}
const char* Initialize() {
    if (g_initialized) return nullptr;
    HMODULE storm = GetModuleHandleW(L"Storm.dll");
    if (!storm) return "Storm.dll is not available for map filename capture.";
    g_openEx = reinterpret_cast<OpenFileEx>(GetProcAddress(storm, MAKEINTRESOURCEA(268)));
    g_open = reinterpret_cast<OpenFile>(GetProcAddress(storm, MAKEINTRESOURCEA(267)));
    if (!g_openEx || !g_open) return "Storm file API is not supported for map filename capture.";
    wchar_t executable[32768]{};
    if (!GetModuleFileNameW(nullptr, executable, _countof(executable))) return "Cannot locate the game folder for map filename capture.";
    std::wstring root(executable); auto slash = root.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return "Invalid game path for map filename capture.";
    root.resize(slash); g_marker = root + L"\\.sodafat-map-capture";
    std::wstring logs = root + L"\\Logs";
    if (!LoaderWinUtils::EnsureNonReparseDirW(logs.c_str())) {
        return "Logs directory is unsafe for map filename capture.";
    }
    g_log = logs + L"\\MapFileCapture-" + std::to_wstring(GetCurrentProcessId()) + L".txt";
    g_ack = logs + L"\\MapFileCapture-" + std::to_wstring(GetCurrentProcessId()) + L".stopped";
    const bool preArmed = FreshHeartbeat();
    std::unique_ptr<Queue> queue;
    if (preArmed) {
        queue = std::make_unique<Queue>();
        g_queue = queue.get();
        g_queueOwned = true;
    } else {
        g_queue = nullptr;
        g_queueOwned = false;
    }
    g_enabled.store(preArmed);
    const LoaderDetourUtils::Entry hooks[] = {
        { reinterpret_cast<void**>(&g_openEx), reinterpret_cast<void*>(HookOpenEx) },
        { reinterpret_cast<void**>(&g_open), reinterpret_cast<void*>(HookOpen) },
    };
    if (LoaderDetourUtils::AttachBatch(hooks, _countof(hooks)) != NO_ERROR) {
        g_enabled.store(false);
        g_queue = nullptr;
        g_queueOwned = false;
        return "Cannot attach map capture hooks.";
    }
    queue.release(); g_initialized = true;
    HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (!thread) { g_enabled.store(false); return "Cannot start map capture writer; collection is disabled."; }
    CloseHandle(thread); return nullptr;
}
void RequestStop() { g_stop.store(true); g_enabled.store(false); }
}

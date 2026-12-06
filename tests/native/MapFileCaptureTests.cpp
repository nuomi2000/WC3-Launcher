#include "../../dllloader/dllloader/MapFileCapture.cpp"
#include <iostream>
#include <filesystem>
#include <fstream>

static int calls = 0;
static std::atomic<bool> failWrite{false}, failFlush{false};
static std::atomic<DWORD> writeLimit{MAXDWORD};
static std::atomic<int> writeCalls{0}, flushCalls{0};
BOOL WINAPI CaptureWrite(HANDLE file, LPCVOID bytes, DWORD count, LPDWORD written, LPOVERLAPPED overlap) {
    ++writeCalls;
    if (failWrite.load()) { *written = 0; SetLastError(ERROR_DISK_FULL); return FALSE; }
    return WriteFile(file, bytes, (std::min)(count, writeLimit.load()), written, overlap);
}
BOOL WINAPI CaptureFlush(HANDLE file) {
    ++flushCalls;
    if (failFlush.load()) { SetLastError(ERROR_WRITE_FAULT); return FALSE; }
    return FlushFileBuffers(file);
}
__declspec(noinline) BOOL WINAPI FakeEx(HANDLE archive, const char*, DWORD scope, HANDLE* result) {
    ++calls; if (result) *result = reinterpret_cast<HANDLE>(42); SetLastError(777); return scope == 99 ? FALSE : TRUE;
}
__declspec(noinline) BOOL WINAPI FakeOpen(const char*, HANDLE* result) {
    ++calls; if (result) *result = reinterpret_cast<HANDLE>(43); SetLastError(778); return TRUE;
}
int main() {
    using namespace MapFileCapture;
    int failures = 0;
    auto check = [&](bool ok, const char* name) { std::cout << (ok ? "PASS " : "FAIL ") << name << '\n'; if (!ok) ++failures; };
    g_queue = new Queue(); g_openEx = FakeEx; g_open = FakeOpen;
    HANDLE file = nullptr;
    g_enabled.store(false);
    check(HookOpenEx(nullptr, "war3map.j", 0, &file) && file == reinterpret_cast<HANDLE>(42) && GetLastError() == 777 && calls == 1 && g_queue->write == 0,
        "disabled capture preserves original Storm result, arguments and last error");
    g_enabled.store(true);
    check(HookOpen("war3map.w3i", &file) && file == reinterpret_cast<HANDLE>(43) && GetLastError() == 778 && g_queue->write == 1,
        "enabled capture records successful open and preserves last error");
    check(!HookOpenEx(nullptr, "missing.blp", 99, &file) && g_queue->write == 1 && GetLastError() == 777,
        "failed opens are never recorded");
    Collect(reinterpret_cast<const char*>(1)); Collect("bad\nname.blp");
    check(g_queue->write == 1, "invalid pointers and embedded newlines do not crash or enter queue");
    std::string longName(300, 'a'); Collect(longName.c_str());
    check(g_queue->write == 1, "oversized names are rejected without truncation");
    g_queue->read = g_queue->write = 0;
    for (unsigned i = 0; i < kSlots + 100; ++i) Collect("war3map.j");
    check(g_queue->write == kSlots - 1, "capture queue has fixed memory bound and drops excess calls");
    g_queue->read = g_queue->write = 0;
    wchar_t temporary[MAX_PATH]{}; GetTempPathW(_countof(temporary), temporary);
    auto folder = std::filesystem::path(temporary) / (L"WC3-map-capture-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    g_marker = (folder / L"heartbeat").wstring(); g_log = (folder / L"capture.txt").wstring(); g_ack = (folder / L"capture.stopped").wstring();
    { std::ofstream marker(g_marker); marker << "capture"; }
    check(FreshHeartbeat(), "fresh launcher heartbeat enables capture");
    HANDLE marker = CreateFileW(g_marker.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    FILETIME now{}; GetSystemTimeAsFileTime(&now); ULARGE_INTEGER time{}; time.LowPart = now.dwLowDateTime; time.HighPart = now.dwHighDateTime;
    time.QuadPart -= 16ULL * 10000000; FILETIME expired{time.LowPart, time.HighPart}; SetFileTime(marker, nullptr, nullptr, &expired); CloseHandle(marker);
    check(!FreshHeartbeat(), "stale heartbeat disables capture after launcher exit or crash");
    { std::ofstream fresh(g_marker); fresh << "capture"; }
    // Exercise actual Detours trampolines against disposable local function stubs.
    if (DetourTransactionBegin() != NO_ERROR || DetourUpdateThread(GetCurrentThread()) != NO_ERROR ||
        DetourAttach(reinterpret_cast<PVOID*>(&g_openEx), reinterpret_cast<PVOID>(HookOpenEx)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<PVOID*>(&g_open), reinterpret_cast<PVOID>(HookOpen)) != NO_ERROR ||
        DetourTransactionCommit() != NO_ERROR) return 1;
    HANDLE worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    Sleep(100);
    FakeEx(nullptr, "war3map.j", 0, &file); FakeEx(nullptr, "war3map.j", 0, &file); FakeOpen("中文\\圖片.blp", &file);
    DeleteFileW(g_marker.c_str());
    for (int i = 0; i < 60 && !std::filesystem::exists(g_ack); ++i) Sleep(25);
    check(std::filesystem::exists(g_ack), "stop acknowledgement waits for final buffered names to be flushed");
    std::ifstream capture(g_log); std::string log((std::istreambuf_iterator<char>(capture)), std::istreambuf_iterator<char>()); capture.close();
    check(log.find("war3map.j") != std::string::npos && log.find("中文\\圖片.blp") != std::string::npos &&
          log.find("war3map.j", log.find("war3map.j") + 1) == std::string::npos,
        "native hook captures UTF-8 names, deduplicates and flushes without external executable");
    RequestStop(); check(WaitForSingleObject(worker, 2000) == WAIT_OBJECT_0 && !g_enabled.load(), "collector stops without waiting in DllMain");
    CloseHandle(worker);
    // Once queued, names must survive write/flush failures even if the resource
    // is never opened again. Inspect only disposable files, without game code.
    g_write = CaptureWrite; g_flush = CaptureFlush;
    for (int failure = 0; failure < 3; ++failure) {
        g_stop.store(false); g_queue->read = g_queue->write = 0;
        DeleteFileW(g_log.c_str()); DeleteFileW(g_ack.c_str());
        failWrite.store(failure == 0); failFlush.store(failure == 2);
        writeLimit.store(failure == 1 ? 3 : MAXDWORD);
        writeCalls.store(0); flushCalls.store(0);
        { std::ofstream fresh(g_marker); fresh << "capture"; }
        worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        for (int i = 0; i < 60 && !g_enabled.load(); ++i) Sleep(25);
        Collect("one-time-resource.blp");
        for (int i = 0; i < 60 && writeCalls.load() == 0; ++i) Sleep(25);
        DeleteFileW(g_marker.c_str());
        if (failure != 1) {
            Sleep(650);
            check(!std::filesystem::exists(g_ack), failure == 0 ?
                "failed write cannot acknowledge a completed capture" : "failed flush cannot acknowledge a completed capture");
        }
        failWrite.store(false); failFlush.store(false); writeLimit.store(MAXDWORD);
        for (int i = 0; i < 100 && !std::filesystem::exists(g_ack); ++i) Sleep(25);
        std::ifstream retry(g_log, std::ios::binary); std::string recovered((std::istreambuf_iterator<char>(retry)), std::istreambuf_iterator<char>()); retry.close();
        check(std::filesystem::exists(g_ack) && recovered == "one-time-resource.blp\r\n",
            failure == 0 ? "one-time names survive a failed write and are retried before acknowledgement" :
            failure == 1 ? "partial writes resume at the correct offset without losing or duplicating bytes" :
            "flush retry retains the complete log without duplicate names");
        RequestStop(); WaitForSingleObject(worker, 2000); CloseHandle(worker);
    }
    // Exercise a real transient sharing violation across the stop transition.
    // Initialize can publish readiness and queue a one-time name before Worker
    // gets its first chance to open the output file.
    g_stop.store(false); g_queue->read = g_queue->write = 0;
    DeleteFileW(g_log.c_str()); DeleteFileW(g_ack.c_str());
    { std::ofstream fresh(g_marker); fresh << "capture"; }
    HANDLE blocker = CreateFileW(g_log.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(blocker != INVALID_HANDLE_VALUE, "exclusive capture log fixture is created");
    if (blocker != INVALID_HANDLE_VALUE) {
        g_enabled.store(true); Collect("queued-before-open.blp");
        worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        for (int i = 0; i < 60 && g_enabled.load(); ++i) Sleep(25);
        check(!g_enabled.load(), "sharing violation disables new collection without discarding queued names");
        DeleteFileW(g_marker.c_str());
        Sleep(1100); // At least two complete Worker polls while the file remains locked.
        check(!std::filesystem::exists(g_ack), "failed log open cannot acknowledge stop");
        CloseHandle(blocker);
        for (int i = 0; i < 100 && !std::filesystem::exists(g_ack); ++i) Sleep(25);
        std::ifstream retry(g_log, std::ios::binary);
        std::string recovered((std::istreambuf_iterator<char>(retry)), std::istreambuf_iterator<char>()); retry.close();
        check(std::filesystem::exists(g_ack) && recovered == "queued-before-open.blp\r\n",
            "stopped capture retries a failed log open and flushes one-time names before acknowledgement");
        RequestStop(); check(WaitForSingleObject(worker, 2000) == WAIT_OBJECT_0, "recovered log writer shuts down cleanly");
        CloseHandle(worker);
    }
    // Stop may occur after Initialize published readiness but before Worker's
    // first heartbeat poll. Queued names still need a completed stop handshake.
    g_stop.store(false); g_queue->read = g_queue->write = 0;
    DeleteFileW(g_log.c_str()); DeleteFileW(g_ack.c_str());
    g_enabled.store(true); Collect("stopped-before-first-poll.blp");
    DeleteFileW(g_marker.c_str());
    worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    for (int i = 0; i < 100 && !std::filesystem::exists(g_ack); ++i) Sleep(25);
    std::ifstream early(g_log, std::ios::binary);
    std::string earlyLog((std::istreambuf_iterator<char>(early)), std::istreambuf_iterator<char>()); early.close();
    check(std::filesystem::exists(g_ack) && earlyLog == "stopped-before-first-poll.blp\r\n",
        "stop before the first writer poll still flushes queued names and acknowledges completion");
    RequestStop(); check(WaitForSingleObject(worker, 2000) == WAIT_OBJECT_0, "early-stop log writer shuts down cleanly");
    CloseHandle(worker);
    DetourTransactionBegin(); DetourUpdateThread(GetCurrentThread());
    DetourDetach(reinterpret_cast<PVOID*>(&g_openEx), reinterpret_cast<PVOID>(HookOpenEx));
    DetourDetach(reinterpret_cast<PVOID*>(&g_open), reinterpret_cast<PVOID>(HookOpen)); DetourTransactionCommit();
    delete g_queue; g_queue = nullptr;
    // Lazy queue allocation: idle worker frees its 2.13 MB capture buffers and re-allocates only on heartbeat.
    g_enabled.store(false); g_stop.store(false); g_queue = nullptr; g_queueOwned = false;
    Collect("idle-no-queue.blp");
    check(g_queue == nullptr, "Collect safely ignores events without allocating queue while idle");
    DeleteFileW(g_log.c_str()); DeleteFileW(g_ack.c_str()); DeleteFileW(g_marker.c_str());
    worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    Sleep(200);
    check(g_queue == nullptr && !g_enabled.load(), "idle worker does not allocate 2MB capture buffers without active heartbeat");
    { std::ofstream fresh(g_marker); fresh << "capture"; }
    for (int i = 0; i < 60 && !g_enabled.load(); ++i) Sleep(25);
    check(g_queue != nullptr && g_queueOwned && g_enabled.load(), "worker lazily allocates capture queue when launcher heartbeat appears");
    Collect("lazy-captured.blp");
    for (int i = 0; i < 60 && !std::filesystem::exists(g_log); ++i) Sleep(25);
    DeleteFileW(g_marker.c_str());
    for (int i = 0; i < 100 && (!std::filesystem::exists(g_ack) || g_queue != nullptr); ++i) Sleep(25);
    check(std::filesystem::exists(g_ack) && g_queue == nullptr && !g_queueOwned, "worker flushes lazy capture and releases owned buffers back to zero when capture stops");
    RequestStop(); WaitForSingleObject(worker, 2000); CloseHandle(worker);
    std::filesystem::remove_all(folder);
    return failures ? 1 : 0;
}

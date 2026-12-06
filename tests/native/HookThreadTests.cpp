#include <Windows.h>
#include "../../plugin/StormBreaker/StormMemPoolFix/Dependencies/Detours/src/detours.h"
#include "../../plugin/StormBreaker/StormMemPoolFix/Base/DetourThreads.h"
#include <iostream>
#include <cstring>
#include <string>
#include "../../dllloader/dllloader/CodePatchThreads.h"
static volatile LONG patchRunning=1,patchCount=0;
#if defined(__SANITIZE_ADDRESS__)
__declspec(no_sanitize_address)
#endif
__declspec(noinline) static DWORD WINAPI PatchCaller(void*){while(InterlockedCompareExchange(&patchRunning,1,1)){InterlockedIncrement(&patchCount);YieldProcessor();}return 0;}
static volatile LONG calls = 0, running = 1;
__declspec(noinline) static LONG __cdecl Target() { return InterlockedIncrement(&calls); }
static LONG (__cdecl* original)() = Target;
static volatile LONG replacements = 0;
static LONG __cdecl Replacement() { InterlockedIncrement(&replacements); return original(); }
static DWORD WINAPI Caller(void*) { while (InterlockedCompareExchange(&running, 1, 1)) Target(); return 0; }
static StormBreaker::DetourThreadScope::NextThread realNext = nullptr;
static bool enlistedOne = false;
static LONG NTAPI FailAfterOne(HANDLE process, HANDLE cursor, ACCESS_MASK access, ULONG attributes, ULONG flags, PHANDLE next) {
    if (enlistedOne) { *next = nullptr; return static_cast<LONG>(0xC0000022UL); }
    LONG result = realNext(process, cursor, access, attributes, flags, next);
    if (!result && GetThreadId(*next) != GetCurrentThreadId()) enlistedOne = true;
    return result;
}
static HANDLE heapRequest, heapReady, heapRelease;
static DWORD WINAPI HeapOwner(void*) {
    WaitForSingleObject(heapRequest, INFINITE);
    if (!HeapLock(GetProcessHeap())) return 1;
    SetEvent(heapReady);
    WaitForSingleObject(heapRelease, INFINITE);
    HeapUnlock(GetProcessHeap()); return 0;
}
static int HeapProbe() {
    heapRequest = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    heapReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    heapRelease = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE owner = CreateThread(nullptr, 0, HeapOwner, nullptr, 0, nullptr);
    if (!owner || !heapRequest || !heapReady || !heapRelease) return 2;
    StormBreaker::DetourThreadScope threads;
    LONG result = threads.Ready();
    if (!result) result = DetourTransactionBegin();
    if (!result) result = DetourAttach(reinterpret_cast<void**>(&original), reinterpret_cast<void*>(Replacement));
    if (result) return 3;
    SetEvent(heapRequest); if (WaitForSingleObject(heapReady, 2000) != WAIT_OBJECT_0) return 4;
    result = threads.Enlist();
    DetourTransactionAbort(); // Must work while the enlisted owner holds the process heap lock.
    SetEvent(heapRelease); WaitForSingleObject(owner, 2000);
    CloseHandle(owner); CloseHandle(heapRequest); CloseHandle(heapReady); CloseHandle(heapRelease);
    return result ? 5 : 0;
}
static bool RunHeapChild() {
    wchar_t path[MAX_PATH]{}; GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(path) + L"\" --heap-child";
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return false;
    bool finished = WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0;
    DWORD code = 1;
    if (finished) GetExitCodeProcess(process.hProcess, &code);
    else { TerminateProcess(process.hProcess, 124); WaitForSingleObject(process.hProcess, 2000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    return finished && code == 0;
}
int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--heap-child") == 0) return HeapProbe();
    int failures = 0;
    auto check = [&](bool passed, const char* name) { std::cout << (passed ? "PASS " : "FAIL ") << name << '\n'; if (!passed) ++failures; };
    realNext = reinterpret_cast<StormBreaker::DetourThreadScope::NextThread>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtGetNextThread"));
    auto waitAdvance = [](volatile LONG& counter, LONG baseline) {
        for (int i = 0; i < 100 && InterlockedCompareExchange(&counter, 0, 0) <= baseline; ++i) Sleep(10);
        return InterlockedCompareExchange(&counter, 0, 0) > baseline;
    };
    HANDLE worker = CreateThread(nullptr, 0, Caller, nullptr, 0, nullptr);
    if (!worker) return 2;
    waitAdvance(calls, 0);
    {
        StormBreaker::DetourThreadScope threads;
        LONG result = threads.Ready();
        if (!result) result = DetourTransactionBegin();
        if (!result) result = DetourAttach(reinterpret_cast<void**>(&original), reinterpret_cast<void*>(Replacement));
        if (!result) result = threads.Enlist();
        LONG before = InterlockedCompareExchange(&calls, 0, 0); Sleep(20);
        bool protectedCaller = !result && InterlockedCompareExchange(&calls, 0, 0) == before;
        DetourTransactionAbort();
        check(protectedCaller, "N3 transaction protects an active caller on another thread before writing target instructions");
        check(waitAdvance(calls, before), "N3 aborted transaction resumes all enlisted callers");
    }
    {
        unsigned char before[16]{}; std::memcpy(before, reinterpret_cast<void*>(Target), sizeof(before));
        StormBreaker::DetourThreadScope threads(FailAfterOne);
        LONG result = DetourTransactionBegin();
        if (!result) result = DetourAttach(reinterpret_cast<void**>(&original), reinterpret_cast<void*>(Replacement));
        if (!result) result = threads.Commit(); else DetourTransactionAbort();
        LONG progress = InterlockedCompareExchange(&calls, 0, 0);
        check(result != NO_ERROR && enlistedOne && std::memcmp(before, reinterpret_cast<void*>(Target), sizeof(before)) == 0 && original == Target,
            "N3 enrollment failure aborts without publishing a partial detour or changing target bytes");
        check(waitAdvance(calls, progress), "N3 enrollment failure resumes threads already suspended earlier in the pass");
    }
    {
        StormBreaker::DetourThreadScope threads;
        LONG result = DetourTransactionBegin();
        if (!result) result = DetourAttach(reinterpret_cast<void**>(&original), reinterpret_cast<void*>(Replacement));
        if (!result) result = threads.Commit(); else DetourTransactionAbort();
        check(!result && waitAdvance(replacements, 0), "N3 protected commit publishes a working trampoline to the active caller");
    }
    InterlockedExchange(&running, 0); WaitForSingleObject(worker, 2000); CloseHandle(worker);
    {
        StormBreaker::DetourThreadScope threads;
        LONG result = DetourTransactionBegin();
        if (!result) result = DetourDetach(reinterpret_cast<void**>(&original), reinterpret_cast<void*>(Replacement));
        if (!result) result = threads.Commit(); else DetourTransactionAbort();
        check(!result && original == Target, "N3 protected detach restores the original after callers quiesce");
    }
    HANDLE patchThread=CreateThread(nullptr,0,PatchCaller,nullptr,0,nullptr);
    while(patchThread&&InterlockedCompareExchange(&patchCount,0,0)<1000)Sleep(1);
    const CodePatchThreads::Range changed{reinterpret_cast<uintptr_t>(PatchCaller),128};
    bool refused=false;
    {CodePatchThreads::Pause threads;refused=!threads.Stop(&changed,1);}
    const auto progress=InterlockedCompareExchange(&patchCount,0,0);
    check(patchThread&&refused&&waitAdvance(patchCount,progress),"live raw-code edits reject an active instruction pointer in the changed range and resume the caller");
    const CodePatchThreads::Range unrelated{1,1};bool paused=false;
    {CodePatchThreads::Pause threads;if(threads.Stop(&unrelated,1)){const auto before=InterlockedCompareExchange(&patchCount,0,0);Sleep(10);paused=before==InterlockedCompareExchange(&patchCount,0,0);threads.Resume();}}
    check(paused,"a validated raw-code update suspends other callers only around the allocation-free write phase");
    InterlockedExchange(&patchRunning,0);if(patchThread){WaitForSingleObject(patchThread,2000);CloseHandle(patchThread);}
    check(RunHeapChild(), "N3 enrollment and abort do not deadlock when a suspended thread owns the process heap lock");
    return failures ? 1 : 0;
}

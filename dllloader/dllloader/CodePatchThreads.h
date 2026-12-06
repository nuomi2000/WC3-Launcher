#pragma once
#include <Windows.h>
#include <cstdint>
#include <atomic>
// No CRT allocation, callbacks or logging while other threads are suspended.
// Unlike a Detours trampoline transaction, raw instruction replacements cannot
// relocate an instruction pointer. Reject a thread already inside a changed range.
// Callers must also never shorten or relocate an in-flight CALL return site.
namespace CodePatchThreads {
inline std::atomic<bool> fault{false};
inline thread_local bool busy=false;
inline SRWLOCK pauseLock=SRWLOCK_INIT;
struct Range {uintptr_t address;size_t length;};
class Pause {
    struct Entry{HANDLE handle;DWORD id;};
    using Next=LONG(NTAPI*)(HANDLE,HANDLE,ACCESS_MASK,ULONG,ULONG,PHANDLE);
    static constexpr DWORD capacity=4096;
    Entry* entries_=nullptr;DWORD count_=0;
    Next next_=nullptr;
    bool locked_=false;
public:
    explicit Pause(bool needed=true) noexcept{
        if(!needed)return;
        next_=reinterpret_cast<Next>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtGetNextThread"));
        entries_=static_cast<Entry*>(VirtualAlloc(nullptr,sizeof(Entry)*capacity,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    }
    Pause(const Pause&)=delete;Pause& operator=(const Pause&)=delete;
    void Resume() noexcept{
        // Resume every thread before closing handles/freeing bookkeeping.
        for(DWORD i=0;i<count_;++i)if(ResumeThread(entries_[i].handle)==static_cast<DWORD>(-1)&&
            WaitForSingleObject(entries_[i].handle,0)==WAIT_TIMEOUT)fault.store(true,std::memory_order_release);
        for(DWORD i=0;i<count_;++i)CloseHandle(entries_[i].handle);
        count_=0;
        if(locked_){locked_=false;ReleaseSRWLockExclusive(&pauseLock);}
    }
    ~Pause(){Resume();if(entries_)VirtualFree(entries_,0,MEM_RELEASE);}
    bool Stop(const Range* ranges,size_t count) noexcept{
        if(!count)return true;
        if(!entries_||!next_||count_||locked_)return false;
        AcquireSRWLockExclusive(&pauseLock);
        locked_=true;
        constexpr ACCESS_MASK access=THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION|SYNCHRONIZE;
        for(DWORD pass=0;pass<capacity;++pass){
            DWORD added=0;HANDLE cursor=nullptr;bool temporary=false;
            for(;;){
                HANDLE thread=nullptr;const auto status=next_(GetCurrentProcess(),cursor,access,0,0,&thread);
                if(temporary)CloseHandle(cursor);temporary=false;cursor=thread;
                if(static_cast<ULONG>(status)==0x8000001Au)break;
                if(status<0||!thread){if(thread)CloseHandle(thread);Resume();return false;}
                const auto id=GetThreadId(thread);
                if(!id){CloseHandle(thread);Resume();return false;}
                bool known=id==GetCurrentThreadId();
                for(DWORD i=0;!known&&i<count_;++i)known=entries_[i].id==id&&WaitForSingleObject(entries_[i].handle,0)==WAIT_TIMEOUT;
                if(known||WaitForSingleObject(thread,0)==WAIT_OBJECT_0){temporary=true;continue;}
                if(count_==capacity){CloseHandle(thread);Resume();return false;}
                if(SuspendThread(thread)==static_cast<DWORD>(-1)){
                    if(WaitForSingleObject(thread,5)==WAIT_OBJECT_0){temporary=true;continue;}
                    CloseHandle(thread);Resume();return false;
                }
                entries_[count_++]={thread,id};++added;
            }
            if(added)continue;
            for(DWORD i=0;i<count_;++i){
                if(WaitForSingleObject(entries_[i].handle,0)==WAIT_OBJECT_0)continue;
                CONTEXT context{};context.ContextFlags=CONTEXT_CONTROL;
                if(!GetThreadContext(entries_[i].handle,&context)){
                    if(WaitForSingleObject(entries_[i].handle,5)==WAIT_OBJECT_0)continue;
                    Resume();return false;
                }
#ifdef _M_IX86
                const uintptr_t pc=context.Eip;
#else
                const uintptr_t pc=context.Rip;
#endif
                for(size_t n=0;n<count;++n)if(pc>=ranges[n].address&&pc-ranges[n].address<ranges[n].length){busy=true;Resume();return false;}
            }
            return true;
        }
        Resume();
        return false;
    }
};
}

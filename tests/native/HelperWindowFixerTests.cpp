#include <Windows.h>
#include <atomic>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include "../../dllloader/dllloader/GameShortcutReservation.h"
namespace Fixture {
std::atomic<HWND> window{nullptr};
std::atomic<unsigned> rounds{0},modifiers{0};
std::atomic<bool> pressed{false},foreground{true};
HANDLE worker=nullptr;
unsigned sizes=0,reservationCalls=0,foregroundCalls=0;DWORD reservationThread=0;
DWORD WINAPI Wait(HANDLE event,DWORD timeout){const auto result=WaitForSingleObject(event,timeout);if(result==WAIT_TIMEOUT)++rounds;return result;}
SHORT WINAPI Key(int key){
    const auto mask=modifiers.load();
    return ((key==VK_F7&&pressed.load())||(key==VK_CONTROL&&(mask&1))||(key==VK_MENU&&(mask&2))||
        (key==VK_SHIFT&&(mask&4))||(key==VK_LWIN&&(mask&8)))?static_cast<SHORT>(0x8000):0;
}
HWND WINAPI Foreground(){++foregroundCalls;return foreground.load()?window.load():nullptr;}
BOOL WINAPI Visible(HWND value){return value==window.load();}
HANDLE WINAPI Thread(LPSECURITY_ATTRIBUTES security,SIZE_T stack,LPTHREAD_START_ROUTINE start,LPVOID data,DWORD flags,LPDWORD id){
    const auto thread=CreateThread(security,stack,start,data,flags,id);
    if(thread)DuplicateHandle(GetCurrentProcess(),thread,GetCurrentProcess(),&worker,SYNCHRONIZE,FALSE,0);
    return thread;
}
LRESULT CALLBACK Procedure(HWND value,UINT message,WPARAM key,LPARAM flags){if(message==WM_SIZE)++sizes;return DefWindowProcW(value,message,key,flags);}
bool Pump(unsigned target){
    const auto until=GetTickCount()+2000;
    do{MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
        if(rounds.load()>=target)return true;Sleep(1);
    }while(static_cast<LONG>(GetTickCount()-until)<0);
    return false;
}
}
#define WaitForSingleObject Fixture::Wait
#define GetAsyncKeyState Fixture::Key
#define GetKeyState Fixture::Key
#define GetForegroundWindow Fixture::Foreground
#define IsWindowVisible Fixture::Visible
#define CreateThread Fixture::Thread
#include "../../dllloader/dllloader/GameOptWindowFixer.cpp"
#undef WaitForSingleObject
#undef GetAsyncKeyState
#undef GetKeyState
#undef GetForegroundWindow
#undef IsWindowVisible
#undef CreateThread

Config::Config(){}Config::~Config(){}Config* GetConfig(){static Config config;return &config;}
Game::Game(){}Game::~Game(){}Game* GetGameInstance(){static Game game;return &game;}
HWND Game::GetGameWindow(){return Fixture::window.load();}

int main(){
    unsigned failures=0;const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    WNDCLASSW type{};type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=Fixture::Procedure;type.lpszClassName=L"HelperWindowFixture";
    if(!RegisterClassW(&type))return 2;
    const auto window=CreateWindowExW(0,type.lpszClassName,L"Helper fallback fixture",WS_OVERLAPPEDWINDOW,0,0,500,300,nullptr,nullptr,type.hInstance,nullptr);
    if(!window)return 2;Fixture::window=window;WindowFixer fixer;fixer.Start();
    check(Fixture::worker&&Fixture::Pump(Fixture::rounds.load()+3),"fallback worker discovers the inert window without executing game code");
    const auto press=[&](unsigned modifiers,bool reserved,LPARAM flags=0){
        Fixture::pressed=false;Fixture::modifiers=0;if(!Fixture::Pump(Fixture::rounds.load()+2))return unsigned(-1);
        GameShortcutReservation::callback=reserved?+[](HWND,UINT,WPARAM,LPARAM){++Fixture::reservationCalls;Fixture::reservationThread=GetCurrentThreadId();return true;}:nullptr;
        const auto before=Fixture::sizes;Fixture::modifiers=modifiers;Fixture::pressed=true;
        PostMessageW(window,WM_KEYDOWN,VK_F7,flags);
        if(!Fixture::Pump(Fixture::rounds.load()+3))return unsigned(-1);
        return Fixture::sizes-before;
    };
    check(press(0,true)==0,"fallback F7 yields to the active game-assistance binding");
    check(Fixture::reservationCalls>0&&Fixture::reservationThread==GetCurrentThreadId(),"fallback reservation inspection runs on the game input thread rather than its polling worker");
    for(const auto mask:{1u,2u,4u,8u})check(press(mask,false)==0,"modified F7 cannot also trigger the unmodified fallback repair");
    check(press(0,false)==2,"unclaimed plain F7 retains one two-step text repair");
    {
        auto* mockGame=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
        bool zfCleared=false,zfRectUnchanged=false;unsigned zfSizes=0;
        if(mockGame){
            const auto b=reinterpret_cast<uintptr_t>(mockGame);
            auto wr=[&](DWORD rva,const std::initializer_list<BYTE>& bytes){size_t i=0;for(BYTE v:bytes)mockGame[rva+i++]=v;};
            auto wr32=[&](DWORD rva,uint32_t v){std::memcpy(mockGame+rva,&v,sizeof(v));};
            const uint32_t initAddr=static_cast<uint32_t>(b+GameWindowRepair::Detail::kLastFontRectInitRva);
            const uint32_t rectAddr=static_cast<uint32_t>(b+GameWindowRepair::Detail::kLastFontRectRva);
            const uint32_t pendingAddr=static_cast<uint32_t>(b+GameWindowRepair::Detail::kPendingSizeRva);
            wr(0xCF660,{0x55,0x8B,0xEC,0xA1});wr32(0xCF664,initAddr);
            wr(0xCF668,{0x83,0xEC,0x20,0xA8,0x01,0x75,0x12,0x83,0xC8,0x01,0x0F,0x57,0xC0,0xA3});wr32(0xCF676,initAddr);
            wr(0xCF67A,{0x0F,0x11,0x05});wr32(0xCF67D,rectAddr);
            wr(0x9B4D9,{0xE8,0x82,0x41,0x03,0x00,0xE8,0x9D,0xE4,0xFF,0xFF,0x85,0xC0});
            wr(0x153716,{0x53,0x56,0x8B,0x75,0x08,0x8B,0xD9,0x57,0x8B,0xFA,0x83,0xFF,0x1C});
            wr(0x15390E,{0xFF});wr(0x15390F,{0x8B,0x45,0x0C,0xA3});wr32(0x153913,pendingAddr);wr(0x153917,{0xE9,0x5B,0xFE,0xFF,0xFF});
            const uint32_t initVal=1u;const float rectVal[4]={0.f,0.f,1280.f,720.f};
            std::memcpy(mockGame+GameWindowRepair::Detail::kLastFontRectInitRva,&initVal,sizeof(initVal));
            std::memcpy(mockGame+GameWindowRepair::Detail::kLastFontRectRva,rectVal,sizeof(rectVal));
            GameWindowRepair::g_gameBaseOverride=b;GameWindowRepair::g_gameSizeOverride=0xC00000u;
            RECT rBefore{},rAfter{};GetWindowRect(window,&rBefore);
            zfSizes=press(0,false);
            GetWindowRect(window,&rAfter);
            float outRect[4]={1.f,1.f,1.f,1.f};
            std::memcpy(outRect,mockGame+GameWindowRepair::Detail::kLastFontRectRva,sizeof(outRect));
            zfCleared=(outRect[0]==0.f&&outRect[1]==0.f&&outRect[2]==0.f&&outRect[3]==0.f);
            zfRectUnchanged=(rBefore.left==rAfter.left&&rBefore.top==rAfter.top&&rBefore.right==rAfter.right&&rBefore.bottom==rAfter.bottom);
            GameWindowRepair::g_gameBaseOverride=0;GameWindowRepair::g_gameSizeOverride=0;
            VirtualFree(mockGame,0,MEM_RELEASE);
        }
        check(zfSizes==1&&zfCleared&&zfRectUnchanged,"fallback F7 uses 1.27a zero-flicker font cache reset with single same-size WM_SIZE");
    }
    check(press(0,false,LPARAM{1}<<30)==0,"repeated F7 messages cannot start a new fallback repair");
    Fixture::foreground=false;check(press(0,false)==0,"fallback repair does not alter a background game window");Fixture::foreground=true;
    const auto fgBeforeMouse=Fixture::foregroundCalls;
    for(int i=0;i<50;++i)PostMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(i,i));
    Fixture::Pump(Fixture::rounds.load()+2);
    check(Fixture::foregroundCalls==fgBeforeMouse,"PC-10 non-F7 messages skip GetForegroundWindow/GetAncestor in RepairHook");
    StopHelperWindowWorker();
    const auto until=GetTickCount()+2000;
    while(Fixture::worker&&WaitForSingleObject(Fixture::worker,0)==WAIT_TIMEOUT&&static_cast<LONG>(GetTickCount()-until)<0){Fixture::Pump(Fixture::rounds.load());Sleep(1);}
    check(Fixture::worker&&WaitForSingleObject(Fixture::worker,0)==WAIT_OBJECT_0,"fallback stop completes without waiting for a blocked game-thread callback");
    const auto stoppedSizes=Fixture::sizes;PostMessageW(window,WM_KEYDOWN,VK_F7,0);Fixture::Pump(Fixture::rounds.load());
    check(Fixture::sizes==stoppedSizes,"stopped fallback leaves no F7 handler attached");
    if(Fixture::worker)CloseHandle(Fixture::worker);if(stopEvent)CloseHandle(stopEvent);stopEvent=nullptr;
    GameShortcutReservation::callback=nullptr;Fixture::window=nullptr;DestroyWindow(window);UnregisterClassW(type.lpszClassName,type.hInstance);
    return failures?1:0;
}

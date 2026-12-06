#include "../../dllloader/dllloader/AssistSourceWindow.cpp"
#include <array>
#include <iostream>
#include <thread>

namespace {
using namespace WfeSourceWindow;
const auto own = reinterpret_cast<HWND>(0x1234), foreign = reinterpret_cast<HWND>(0x5678);
HWND foreground = own, active = own;
RECT currentClip{-1920,-100,3840,2160};
WINDOWINFO windowInfo{sizeof(WINDOWINFO)};
bool validInfo = true, minimized = false, clipFails = false;
bool sharedMouse=false,sharedPause=false;
DWORD now = 1000;
LPVOID tls = nullptr;
SHORT alt = 0;
uintptr_t nativeChat=0;bool handleNativeChat=false;
unsigned clipCalls = 0, showCalls = 0, positionCalls = 0, activateCalls = 0, flashCalls = 0;
unsigned windowCalls = 0, pauseCalls = 0, dispatchCalls = 0, enterCalls = 0, leaveCalls = 0, pulses = 0, messages = 0;
unsigned defaultCalls=0;int messageAction=0;
constexpr LRESULT defaultResult=0x12349876;
WPARAM observedW = 0; LPARAM observedL = 0; HWND observedH = nullptr; UINT observedMessage = 0;
std::array<uint32_t,5> observedPause{};
uintptr_t observedSelf = 0, observedEvent = 0;
std::string order;
HWND WINAPI ForegroundFixture() { return foreground; }
HWND WINAPI ActiveFixture() { return active; }
DWORD WINAPI OwnerFixture(HWND window, LPDWORD pid) { if(pid)*pid=window==own?42:43; return window==own?17:18; }
DWORD WINAPI ProcessFixture() { return 42; }
DWORD WINAPI ThreadFixture() { return 17; }
BOOL WINAPI InfoFixture(HWND window, PWINDOWINFO info) { if(window!=own||!validInfo)return FALSE; *info=windowInfo;return TRUE; }
BOOL WINAPI IconicFixture(HWND) { return minimized; }
BOOL WINAPI GetClipFixture(LPRECT rect) { *rect=currentClip;return TRUE; }
BOOL WINAPI ClipFixture(const RECT* rect) { ++clipCalls; if(clipFails)return FALSE; currentClip=rect?*rect:RECT{-1920,-100,3840,2160};return TRUE; }
BOOL WINAPI ShowFixture(HWND window, int) { ++showCalls; return window==own; }
BOOL WINAPI PositionFixture(HWND window, HWND after, int,int,int,int,UINT) { ++positionCalls; return window==own&&after==HWND_TOP; }
BOOL WINAPI ActivateFixture(HWND window) { ++activateCalls; return window==own; }
BOOL WINAPI FlashFixture(PFLASHWINFO info) { ++flashCalls; return info->hwnd==own; }
DWORD WINAPI TickFixture() { return now; }
SHORT WINAPI KeyFixture(int key) { return key==VK_MENU?alt:0; }
LPVOID WINAPI TlsFixture(DWORD) { return tls; }
__declspec(noinline) LRESULT __fastcall WindowFixture(HWND window,UINT message,WPARAM w,LPARAM l) {
    if(handleNativeChat&&nativeChat&&message==WM_KEYDOWN&&w==VK_RETURN)
        WfeSource::Memory::Write(nativeChat+0x1DC,WfeSource::Memory::Value<uint32_t>(nativeChat+0x1DC)?0u:1u);
    ++windowCalls; observedH=window;observedMessage=message;observedW=w;observedL=l;return 0x7654321;
}
__declspec(noinline) void __fastcall PauseFixture(uintptr_t self,uintptr_t,uint32_t p1,uint32_t p2,uint32_t p3,uint32_t p4,uint32_t p5) {
    ++pauseCalls;observedSelf=self;observedPause={p1,p2,p3,p4,p5};
}
Pause previousPause=nullptr;unsigned previousPauseCalls=0;
__declspec(noinline) void __fastcall PreviousPauseFixture(uintptr_t self,uintptr_t,uint32_t p1,uint32_t p2,uint32_t p3,uint32_t p4,uint32_t p5) {
    ++previousPauseCalls;previousPause(self,p1,p2,p3,p4,p5);
}
__declspec(noinline) uint32_t __fastcall DispatchFixture(uintptr_t self,uintptr_t,uintptr_t event) {
    ++dispatchCalls;observedSelf=self;observedEvent=event;order+='D';return 0x87654321;
}
void Entered() { ++enterCalls;order+='E'; }
void Leaving() { ++leaveCalls;order+='L'; }
void Pulse() { ++pulses; }
unsigned gameTicks=0;void GameTick(){++gameTicks;order+='T';}
bool consumeMessage=false;
bool Message(HWND,UINT,WPARAM,LPARAM) { ++messages;if(messageAction==1)g_window=nullptr;if(messageAction==2)g_wndProc=nullptr;if(messageAction==3)g_settings.EnforceHotkeys=false;return consumeMessage; }
__declspec(noinline) LRESULT WINAPI DefaultFixture(HWND window,UINT message,WPARAM key,LPARAM flags){
    ++defaultCalls;observedH=window;observedMessage=message;observedW=key;observedL=flags;return defaultResult;
}
}
int main() {
    using namespace WfeSource; using namespace WfeSourceWindow;
    int failures=0;
    auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_installed,"source window backend rejects missing Game.dll");
    auto invalid=WfeSettings{}; invalid.RightClickDelayMs=0;
    check(Initialize(invalid)!=nullptr&&!g_installed,"invalid settings cannot install window hooks");
    const auto actual=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(actual&&Signatures(LoadedGame()),"all three window/pause/event signatures match real 1.27a without execution");
    if(actual)FreeLibrary(actual);
    // Every operating-system side effect is replaced before exercising hooks.
    g_platform={ForegroundFixture,ActiveFixture,OwnerFixture,ProcessFixture,ThreadFixture,InfoFixture,IconicFixture,
        GetClipFixture,ClipFixture,ShowFixture,PositionFixture,FlashFixture,ActivateFixture,TickFixture,KeyFixture,TlsFixture,DefaultFixture};
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};
    std::array<uintptr_t,32> tlsData{},node{},container{};
    std::array<uintptr_t,2300> war3{};
    std::array<uintptr_t,300> ui{},chat{};
    tls=tlsData.data(); tlsData[0x34/4]=reinterpret_cast<uintptr_t>(node.data());
    node[0x10/4]=reinterpret_cast<uintptr_t>(container.data());container[2]=reinterpret_cast<uintptr_t>(war3.data());
    war3[0x2288/4]=0x4C4F4F50;
    ui[0x3FC/4]=reinterpret_cast<uintptr_t>(chat.data());
    nativeChat=reinterpret_cast<uintptr_t>(chat.data());
    *reinterpret_cast<uintptr_t*>(image+kGameUi)=reinterpret_cast<uintptr_t>(ui.data());
    g_wndProc=WindowFixture;g_pause=reinterpret_cast<Pause>(PauseFixture);g_dispatch=reinterpret_cast<Dispatch>(DispatchFixture);
    g_settings=WfeSettings{};g_settings.MouseLock=true;g_settings.DisablePause=true;
    g_callbacks={Entered,Leaving,Pulse,Message};g_window=own;
    consumeMessage=true;const auto oldDefaultCalls=windowCalls;
    check(WindowHook(own,WM_KEYDOWN,'Q',0x12345678)==0x7654321&&windowCalls==oldDefaultCalls+1&&observedW=='Q'&&observedL==0x12345678,
        "default disabled enforcement forwards an already handled key to the native game with unchanged arguments");
    g_settings.EnforceHotkeys=true;
    consumeMessage=true;const auto beforeMouse=windowCalls;
    check(WindowHook(own,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0)==defaultResult&&
        WindowHook(own,WM_XBUTTONUP,MAKEWPARAM(0,XBUTTON1),0)==0x7654321&&
        WindowHook(own,WM_XBUTTONDBLCLK,MAKEWPARAM(MK_XBUTTON2,XBUTTON2),0)==defaultResult&&windowCalls==beforeMouse+1,
        "enforced native side-button activations use the Windows default result while releases still reach the game");
    check(WindowHook(own,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0)==defaultResult&&windowCalls==beforeMouse+1,
        "enforced wheel input uses original WFE default-window dispatch");
    check(WindowHook(own,WM_COPYDATA,0,1)==WfeSourceGraphics::RefreshProtocol&&windowCalls==beforeMouse+1,"accepted graphics WM_COPYDATA messages return the exact protocol acknowledgment without forwarding");consumeMessage=false;
    check(WindowHook(own,WM_COPYDATA,0,1)==0x7654321,"unclaimed WM_COPYDATA preserves the native window result");
    for(const UINT message:{WM_KEYDOWN,WM_SYSKEYDOWN,WM_LBUTTONDOWN,WM_LBUTTONDBLCLK,WM_RBUTTONDOWN,WM_RBUTTONDBLCLK,WM_MBUTTONDOWN,WM_MBUTTONDBLCLK,WM_XBUTTONDOWN,WM_XBUTTONDBLCLK,WM_MOUSEWHEEL})for(bool enabled:{false,true})for(bool handled:{false,true}){
        g_settings.EnforceHotkeys=enabled;consumeMessage=handled;const auto nativeBefore=windowCalls,defaultBefore=defaultCalls;
        const WPARAM key=message==WM_MOUSEWHEEL?MAKEWPARAM(MK_CONTROL,120):message==WM_XBUTTONDOWN||message==WM_XBUTTONDBLCLK?MAKEWPARAM(MK_XBUTTON1,XBUTTON1):'Q';
        const LPARAM flags=0x1234ABCD;const auto result=WindowHook(own,message,key,flags);
        check(result==(enabled&&handled?defaultResult:0x7654321)&&windowCalls==nativeBefore+(enabled&&handled?0:1)&&defaultCalls==defaultBefore+(enabled&&handled?1:0)&&observedW==key&&observedL==flags,
            "all native activation kinds preserve arguments and route only handled enabled hotkeys to the default window procedure");
    }
    for(const UINT message:{WM_KEYUP,WM_SYSKEYUP,WM_LBUTTONUP,WM_RBUTTONUP,WM_MBUTTONUP,WM_XBUTTONUP}){
        g_settings.EnforceHotkeys=true;consumeMessage=true;const auto before=windowCalls;
        check(WindowHook(own,message,'Q',0x72345678)==0x7654321&&windowCalls==before+1,"key and mouse releases retain native forwarding under enforcement");
    }
    for(int action:{1,2,3}){g_settings.EnforceHotkeys=true;consumeMessage=true;messageAction=action;const auto before=windowCalls,defaults=defaultCalls;
        const auto result=WindowHook(own,WM_KEYDOWN,'Q',0);messageAction=0;
        check(action==3?result==0x7654321&&windowCalls==before+1&&defaultCalls==defaults:result==0&&windowCalls==before&&defaultCalls==defaults,
            "native source callbacks can replace the window remove the trampoline or disable enforcement without a stale dispatch");
        g_window=own;g_wndProc=WindowFixture;
    }
    g_settings.EnforceHotkeys=false;consumeMessage=false;
    windowInfo.rcClient={100,50,1100,850};windowInfo.dwStyle=WS_OVERLAPPEDWINDOW;
    std::array<uintptr_t,4> event{};event[2]=kEnterGame;
    check(DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()))==0x87654321&&order=="DE"&&enterCalls==1&&InGame(),
        "enter callbacks run once after original event dispatch and preserve its return value");
    DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));
    check(enterCalls==1,"repeated enter events do not recreate per-map resources");
    check(Equal(currentClip,RECT{105,54,1095,846})&&g_clipOwned,"windowed cursor lock follows original proportional inset");
    const auto previousCalls=clipCalls;RefreshClip();
    check(clipCalls==previousCalls,"unchanged cursor constraint does not repeatedly call ClipCursor");
    check(SinglePlayer(),"TLS chain identifies single-player mode on the owning game thread");
    PauseHook(0x11112222,0,1,2,3,4,5);
    check(observedSelf==0x11112222&&observedPause==std::array<uint32_t,5>{0,2,3,4,5},
        "single-player pause rewrite preserves this pointer and all four other stack arguments");
    war3[0x2288/4]=0x5443504E;PauseHook(1,0,9,8,7,6,5);
    check(observedPause[0]==9,"network games keep their original pause behavior");
    war3[0x2288/4]=0x424E4554;check(!SinglePlayer(),"Battle.net mode is never treated as single player");
    war3[0x2288/4]=0x4C4F4F50;war3[0x610/4]=1;check(!SinglePlayer(),"replays retain original pause behavior");
    war3[0x610/4]=0;tls=nullptr;check(!SinglePlayer(),"unavailable TLS fails closed instead of reusing another thread's game context");tls=tlsData.data();
    currentClip={1,2,3,4};RefreshClip();const auto competingCalls=clipCalls;RefreshClip();RefreshClip();
    check(Equal(currentClip,RECT{1,2,3,4})&&clipCalls==competingCalls&&!g_clipOwned,
        "competing cursor changes are preserved on repeated refreshes");
    foreground=foreign;RefreshClip();foreground=own;currentClip={-1920,-100,3840,2160};RefreshClip();
    const auto windowResult=WindowHook(own,WM_ACTIVATEAPP,0,0x12345678);
    check(windowResult==0x7654321&&observedW==1&&observedL==0x12345678&&!g_clipOwned&&Equal(currentClip,RECT{-1920,-100,3840,2160}),
        "focus-loss pause opt-out preserves message result and releases the owned clip without reclipping");
    g_settings.DisablePause=false;WindowHook(own,WM_ACTIVATEAPP,0,0);
    check(observedW==0,"disabled pause opt-out forwards activation unchanged");g_settings.DisablePause=true;
    const auto beforeForeign=messages;WindowHook(foreign,WM_MOUSEMOVE,77,88);
    check(observedH==foreign&&observedW==77&&messages==beforeForeign&&g_window==own,
        "foreign windows are forwarded unchanged without assistance callbacks");
    {
        const auto mBefore=messages,pBefore=pulses,wBefore=windowCalls;
        const auto res=WindowHook(own,WM_MOUSEMOVE,0,MAKELPARAM(120,240));
        check(res==0x7654321&&windowCalls==wBefore+1&&messages==mBefore&&pulses==pBefore,
            "PC-05 high-frequency WM_MOUSEMOVE bypasses message callbacks and input pulses on owned window");
    }
    // M-04: Expanded passive fast-path bypasses callbacks while preserving WarcraftTextInput overflow timer.
    {
        const auto mBefore=messages,pBefore=pulses;
        bool passiveOk=true;
        for(const UINT msg:{WM_INPUT,WM_MOUSEHOVER,WM_MOUSELEAVE,WM_NCMOUSEHOVER,WM_NCMOUSELEAVE,WM_MOUSEACTIVATE,WM_TIMER}){
            const auto wBefore=windowCalls;
            const auto res=WindowHook(own,msg,0x1234,0);
            passiveOk=passiveOk&&res==0x7654321&&windowCalls==wBefore+1;
        }
        passiveOk=passiveOk&&messages==mBefore&&pulses==pBefore;
        WarcraftTextInput::ResetState();
        WarcraftTextInput::Detail::s_overflow.push_back(L'A');
        const auto wBeforeTimer=windowCalls;
        const auto overflowRes=WindowHook(own,WM_TIMER,WarcraftTextInput::Detail::kOverflowTimerId,0);
        const bool overflowNotBypassed=(overflowRes==0&&windowCalls==wBeforeTimer);
        WarcraftTextInput::ResetState();
        check(passiveOk&&overflowNotBypassed,
            "M-04 expanded passive fast-path skips callbacks on WM_INPUT/HOVER/LEAVE/ACTIVATE/TIMER while keeping WarcraftTextInput overflow timer active");
    }
    // M-04: Fallback DispatchHook throttles RefreshClip to >=100ms on non-lifecycle events while firing immediately on kEnterGame.
    {
        const RECT savedClient=windowInfo.rcClient;const DWORD savedStyle=windowInfo.dwStyle;
        const DWORD savedNow=now;const bool savedMouse=g_settings.MouseLock;const bool savedInGame=g_inGame;
        const RECT savedClip=currentClip;
        ReleaseClip();
        g_settings.MouseLock=true;g_inGame=true;foreground=active=own;
        windowInfo.dwStyle=WS_OVERLAPPEDWINDOW;windowInfo.rcClient={100,50,1100,850};
        currentClip={-1920,-100,3840,2160};g_hasDispatchClipTick=false;
        std::array<uintptr_t,4> ev{};ev[2]=0x12345678u;
        const auto clipsStart=clipCalls;
        now=5000;DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(ev.data()));
        const bool firstApplied=(clipCalls==clipsStart+1&&g_clipOwned);
        windowInfo.rcClient={120,50,1120,850};
        now=5050;DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(ev.data()));
        const bool throttledInside100ms=(clipCalls==clipsStart+1);
        now=5100;DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(ev.data()));
        const bool firedAt100ms=(clipCalls==clipsStart+2);
        windowInfo.rcClient={140,50,1140,850};
        ev[2]=kEnterGame;now=5105;DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(ev.data()));
        const bool immediateOnEnter=(clipCalls==clipsStart+3);
        ReleaseClip();
        windowInfo.rcClient=savedClient;windowInfo.dwStyle=savedStyle;now=savedNow;
        g_settings.MouseLock=savedMouse;g_inGame=savedInGame;currentClip=savedClip;g_hasDispatchClipTick=false;
        check(firstApplied&&throttledInside100ms&&firedAt100ms&&immediateOnEnter,
            "M-04 fallback DispatchHook throttles RefreshClip to 100ms on recurring events and runs immediately on kEnterGame");
    }
    g_settings.MouseLock=false;RefreshClip();
    check(!g_clipOwned,"disabled cursor lock performs no new constraint");g_settings.MouseLock=true;
    windowInfo.dwStyle=WS_POPUP;RefreshClip();
    check(Equal(currentClip,windowInfo.rcClient),"borderless cursor lock uses the complete client rectangle");
    foreground=foreign;RefreshClip();check(!g_clipOwned&&Equal(currentClip,RECT{-1920,-100,3840,2160}),"backgrounding restores the previous cursor constraint");foreground=own;
    windowInfo.dwStyle=WS_OVERLAPPEDWINDOW;windowInfo.rcClient={-100,-100,-97,-97};RefreshClip();
    check(!g_clipOwned,"tiny client rectangles cannot install an inverted constraint");
    windowInfo.rcClient={-1800,-50,-1600,150};RefreshClip();
    check(Equal(currentClip,RECT{-1798,-48,-1602,148}),"cursor locking supports negative multi-monitor coordinates");
    validInfo=false;RefreshClip();check(!g_clipOwned,"failed window geometry releases the owned constraint");validInfo=true;
    clipFails=true;RefreshClip();check(!g_clipOwned,"failed ClipCursor never claims ownership");clipFails=false;
    check(!Chatting(),"idle native chat state permits game assistance");
    WindowHook(own,WM_KEYDOWN,VK_RETURN,0);now+=200;
    check(Chatting(),"Enter-observed chat remains blocked when another helper leaves the native flag at zero");
    WindowHook(own,WM_KEYDOWN,VK_RETURN,1u<<30);WindowHook(own,WM_KEYUP,VK_RETURN,0);
    check(Chatting(),"key-repeat cannot falsely close an open chat");
    WindowHook(own,WM_KEYDOWN,VK_ESCAPE,0);
    check(Chatting(),"chat transitions suppress actions before the native edit state catches up");now+=121;
    check(!Chatting(),"Escape closes observed chat after the transition guard");
    chat[0x1DC/4]=1;check(Chatting(),"an open native chat frame blocks actions even when the global flag is stale");chat[0x1DC/4]=0;
    *reinterpret_cast<uint32_t*>(image+kChat)=2;check(Chatting(),"unknown native chat states fail closed");*reinterpret_cast<uint32_t*>(image+kChat)=0;
    alt=0x8000;WindowHook(own,WM_KEYDOWN,VK_RETURN,0);WindowHook(own,WM_KEYUP,VK_RETURN,0);alt=0;now+=200;
    check(!Chatting(),"Alt+Enter fullscreen shortcut does not create a false chat session");
    handleNativeChat=true;chat[0x1DC/4]=1;
    check(Chatting(),"a programmatically opened native chat frame blocks input with a stale zero global flag");
    WindowHook(own,WM_KEYDOWN,VK_RETURN,0);WindowHook(own,WM_KEYUP,VK_RETURN,0);now+=200;
    check(!chat[0x1DC/4]&&!Chatting()&&CanInteract(),
        "sending an already-open native chat releases assistance input after the transition guard");
    WindowHook(own,WM_KEYDOWN,VK_RETURN,0);WindowHook(own,WM_KEYUP,VK_RETURN,0);now+=200;
    check(chat[0x1DC/4]&&Chatting(),"native Enter opening remains blocked when the global chat flag stays zero");
    chat[0x1DC/4]=0;
    check(!Chatting()&&CanInteract(),"a helper closing an observed native chat frame clears the stale Enter latch");
    ui[0x3FC/4]=0;check(Chatting(),"a missing native chat frame still fails closed");ui[0x3FC/4]=nativeChat;
    handleNativeChat=false;
    event[2]=kLoadingFinished;foreground=foreign;
    DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));
    check(showCalls==1&&positionCalls==1&&activateCalls==1&&flashCalls==1,"background load notification is delivered once per map without a topmost toggle");
    event[2]=kLeaveGame;order.clear();DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));
    check(order=="LD"&&leaveCalls==1&&!InGame()&&Chatting()&&!g_clipOwned&&!g_notified,
        "map cleanup runs before original teardown and resets chat, notification and cursor ownership");
    DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));check(leaveCalls==1,"duplicate leave events do not double-dispose resources");
    g_settings.LoadingNotification=false;event[2]=kLoadingFinished;DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));
    check(showCalls==1&&!g_notified,"disabled loading notification cannot activate or flash a window");
    g_settings.LoadingNotification=true;g_window=foreign;DispatchHook(0x1111,0,reinterpret_cast<uintptr_t>(event.data()));
    check(showCalls==1&&!g_notified,"load notification cannot operate on another process's window");g_window=own;
    check(DispatchHook(0,0,0)==0x87654321,"invalid event inputs preserve original dispatch without source dereferences");
    // Exercise the actual Detours transaction and x86 ABI using only our own
    // executable fixtures. No instruction from Game.dll or WFE is executed.
    foreground=own;event[2]=kEnterGame;g_inGame=true;g_settings.MouseLock=false;
    std::array<BYTE,32> windowBytes{},pauseBytes{},dispatchBytes{};
    memcpy(windowBytes.data(),reinterpret_cast<void*>(WindowFixture),32);memcpy(pauseBytes.data(),reinterpret_cast<void*>(PauseFixture),32);memcpy(dispatchBytes.data(),reinterpret_cast<void*>(DispatchFixture),32);
    const bool attached=Attach(reinterpret_cast<uintptr_t>(WindowFixture),reinterpret_cast<uintptr_t>(PauseFixture),reinterpret_cast<uintptr_t>(DispatchFixture));
    check(attached,"all three source window hooks attach atomically to first-party fixtures");
    if(attached){
        for(unsigned i=0;i<1000;++i){WindowFixture(own,WM_NULL,i,i+1);PauseFixture(0x55,0,1,i,3,4,5);DispatchFixture(0x77,0,reinterpret_cast<uintptr_t>(event.data()));}
        check(observedPause==std::array<uint32_t,5>{0,999,3,4,5}&&observedEvent==reinterpret_cast<uintptr_t>(event.data())&&observedL==1000,
            "1000 detoured window/pause/event calls preserve registers, stack arguments and results");
        const bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
            DetourDetach(reinterpret_cast<PVOID*>(&g_wndProc),reinterpret_cast<PVOID>(WindowHook))==NO_ERROR&&
            DetourDetach(reinterpret_cast<PVOID*>(&g_pause),reinterpret_cast<PVOID>(PauseHook))==NO_ERROR&&
            DetourDetach(reinterpret_cast<PVOID*>(&g_dispatch),reinterpret_cast<PVOID>(DispatchHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR;
        check(detached&&!memcmp(windowBytes.data(),reinterpret_cast<void*>(WindowFixture),32)&&!memcmp(pauseBytes.data(),reinterpret_cast<void*>(PauseFixture),32)&&!memcmp(dispatchBytes.data(),reinterpret_cast<void*>(DispatchFixture),32),
            "window fixture teardown restores all three instruction sequences byte for byte");
    }
    previousPause=reinterpret_cast<Pause>(PauseFixture);
    const bool previousAttached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
        DetourAttach(reinterpret_cast<PVOID*>(&previousPause),reinterpret_cast<PVOID>(PreviousPauseFixture))==NO_ERROR&&
        DetourTransactionCommit()==NO_ERROR;
    check(previousAttached,"a preceding pause hook is installed on a first-party executable fixture");
    if(previousAttached){
        std::array<BYTE,32> previousBytes{};memcpy(previousBytes.data(),reinterpret_cast<void*>(PauseFixture),32);
        const bool chained=Attach(reinterpret_cast<uintptr_t>(WindowFixture),reinterpret_cast<uintptr_t>(PauseFixture),reinterpret_cast<uintptr_t>(DispatchFixture));
        check(chained,"source window hooks attach after an existing pause Detour without replacing its callback");
        if(chained){
            g_settings.DisablePause=true;
            for(unsigned i=0;i<1000;++i)PauseFixture(0x99,0,1,i,3,4,5);
            check(previousPauseCalls==1000&&observedSelf==0x99&&observedPause==std::array<uint32_t,5>{0,999,3,4,5},
                "1000 chained calls reach the preceding hook with the this pointer and all five pause arguments intact");
            g_settings.DisablePause=false;PauseFixture(0x88,0,1,2,3,4,5);
            check(previousPauseCalls==1001&&observedPause==std::array<uint32_t,5>{1,2,3,4,5},
                "disabling pause suppression forwards original values through the complete hook chain");
            const bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
                DetourDetach(reinterpret_cast<PVOID*>(&g_wndProc),reinterpret_cast<PVOID>(WindowHook))==NO_ERROR&&
                DetourDetach(reinterpret_cast<PVOID*>(&g_pause),reinterpret_cast<PVOID>(PauseHook))==NO_ERROR&&
                DetourDetach(reinterpret_cast<PVOID*>(&g_dispatch),reinterpret_cast<PVOID>(DispatchHook))==NO_ERROR&&
                DetourTransactionCommit()==NO_ERROR;
            check(detached&&!memcmp(previousBytes.data(),reinterpret_cast<void*>(PauseFixture),32),
                "detaching assistance restores the preceding pause hook byte for byte");
        }
        const bool previousDetached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
            DetourDetach(reinterpret_cast<PVOID*>(&previousPause),reinterpret_cast<PVOID>(PreviousPauseFixture))==NO_ERROR&&
            DetourTransactionCommit()==NO_ERROR;
        check(previousDetached&&!memcmp(pauseBytes.data(),reinterpret_cast<void*>(PauseFixture),32),
            "the preceding pause hook can detach independently and restore its original fixture");
    }
    g_dispatch=reinterpret_cast<Dispatch>(DispatchFixture);g_callbacks.gameTick=GameTick;g_inGame=true;event[2]=kEnterGame;order.clear();
    DispatchHook(1,0,reinterpret_cast<uintptr_t>(event.data()));
    check(gameTicks==1&&order=="DT","native recurring in-game events invoke automatic unit selection after original dispatch");
    event[2]=0xFFFFFFFF;DispatchHook(1,0,reinterpret_cast<uintptr_t>(event.data()));DispatchHook(0,0,reinterpret_cast<uintptr_t>(event.data()));
    check(gameTicks==1,"unrelated or malformed native events cannot trigger unit auto-selection");
    ResetMap();g_callbacks={};g_installed=true;g_inGame=true;g_window=own;foreground=active=own;
    g_wndProc=WindowFixture;g_pause=reinterpret_cast<Pause>(PauseFixture);tls=tlsData.data();war3[0x2288/4]=0x4C4F4F50;war3[0x610/4]=0;
    *reinterpret_cast<uint32_t*>(image+kChat)=0;chat[0x1DC/4]=0;ui[0x3FC/4]=nativeChat;
    g_settings.MouseLock=false;g_settings.DisablePause=false;currentClip={-1920,-100,3840,2160};
    g_inGame=false;check(CanManageWindow()&&!CanInteract(),"foreground menu window permits mode switching without enabling in-map input");
    foreground=foreign;check(!CanManageWindow(),"main-menu mode switching rejects background windows");foreground=own;g_inGame=true;
    chat[0x1DC/4]=1;check(!CanManageWindow(),"window mode switching respects the native chat frame");chat[0x1DC/4]=0;
    check(ToggleMouseLock()&&g_clipOwned&&!g_settings.MouseLock,"utility mouse lock toggles the native cursor constraint without changing the saved flag");
    check(ToggleMouseLock()&&!g_clipOwned&&!g_mouseLockToggled,"utility mouse unlock restores the previous cursor constraint");
    check(ToggleAutoPause()&&!g_settings.DisablePause,"utility pause toggle preserves the saved background-pause setting");
    PauseHook(1,0,9,8,7,6,5);check(observedPause[0]==0,"utility pause toggle reaches the actual single-player pause hook");
    war3[0x2288/4]=0x5443504E;PauseHook(1,0,9,8,7,6,5);check(observedPause[0]==9,"utility pause toggle preserves original multiplayer behavior");war3[0x2288/4]=0x4C4F4F50;
    WindowHook(own,WM_ACTIVATEAPP,0,0);check(observedW==1,"utility pause toggle reaches the focus-loss notification path");
    check(ToggleAutoPause(),"utility background-pause shortcut toggles back off");PauseHook(1,0,9,8,7,6,5);check(observedPause[0]==9,"toggling background-pause handling off restores original native values");
    chat[0x1DC/4]=1;check(!ToggleMouseLock()&&!ToggleAutoPause(),"utility window actions are blocked while native chat is open");chat[0x1DC/4]=0;
    foreground=foreign;check(!ToggleMouseLock()&&!ToggleAutoPause(),"utility window actions are blocked without game foreground ownership");foreground=own;
    ToggleMouseLock();ToggleAutoPause();ResetMap();check(!g_mouseLockToggled&&!g_pauseToggled&&!g_clipOwned&&!g_settings.MouseLock&&!g_settings.DisablePause,"map reset discards session toggles and preserves both saved opt outs");
    g_inGame=true;g_settings.MouseLock=true;g_settings.DisablePause=true;ToggleMouseLock();ToggleAutoPause();ResetMap();
    check(!g_mouseLockToggled&&!g_pauseToggled&&g_settings.MouseLock&&g_settings.DisablePause,"map reset preserves both saved enabled states after temporary opt outs");
    g_inGame=true;
    GameWindowControlsBridge::port={[](){return true;},[](){sharedMouse=!sharedMouse;return true;},[](){sharedPause=!sharedPause;return true;},[](){return sharedPause;},[](){sharedMouse=sharedPause=false;}};
    GameWindowControlsBridge::owner=GetCurrentThreadId();
    const auto clipsBeforeShared=clipCalls;
    check(ToggleMouseLock()&&sharedMouse&&!g_mouseLockToggled&&!g_clipOwned&&clipCalls==clipsBeforeShared,"WFE mouse shortcut delegates without acquiring a second ClipCursor owner");
    PauseHook(1,0,9,8,7,6,5);check(observedPause[0]==9,"shared disabled pause value overrides a saved enabled legacy WFE preference");
    check(ToggleAutoPause()&&sharedPause&&!g_pauseToggled,"WFE pause shortcut changes the shared controller without a second local toggle");
    PauseHook(1,0,9,8,7,6,5);check(observedPause[0]==0,"shared pause value reaches the original native pause call");
    WindowHook(own,WM_ACTIVATEAPP,0,0);check(observedW==1,"shared pause value also reaches the native window activation path");
    ResetMap();check(!sharedMouse&&!sharedPause&&g_settings.MouseLock&&g_settings.DisablePause,"WFE map exit resets shared session controls without changing saved legacy preferences");
    GameWindowControlsBridge::owner=0;GameWindowControlsBridge::port={};g_installed=false;
    g_inGame=true;g_window=own;foreground=active=own;g_callbacks.message=Message;consumeMessage=true;g_settings.EnforceHotkeys=true;
    g_chatByEnter=g_chatTransition=false;*reinterpret_cast<uint32_t*>(image+kChat)=0;chat[0x1DC/4]=1;
    const auto beforeChatNative=windowCalls,beforeChatDefault=defaultCalls;WindowHook(own,WM_KEYDOWN,'Q',LPARAM{1}<<30);
    check(windowCalls==beforeChatNative+1&&defaultCalls==beforeChatDefault,"enforcement cannot eat a held source key when the native chat frame opens with a stale zero global flag");
    chat[0x1DC/4]=0;SyncChatFrame();g_chatTransition=false;foreground=foreign;
    const auto beforeFocusNative=windowCalls,beforeFocusDefault=defaultCalls;WindowHook(own,WM_KEYDOWN,'Q',0);
    check(windowCalls==beforeFocusNative+1&&defaultCalls==beforeFocusDefault,"enforcement cannot swallow background source input");foreground=own;
    bool abi=true;for(unsigned i=0;i<10000;++i){g_settings.EnforceHotkeys=(i&1)!=0;uintptr_t beforeStack=0,afterStack=0;__asm mov beforeStack,esp
        const auto result=WindowHook(own,WM_KEYDOWN,'Q',i);__asm mov afterStack,esp
        abi=abi&&beforeStack==afterStack&&result==((i&1)?defaultResult:0x7654321)&&observedW=='Q'&&observedL==i;
    }
    check(abi,"10000 first-party native and default-window calls preserve fastcall stdcall arguments return values and stack cleanup");
    WNDCLASSW wrapCls{};wrapCls.lpfnWndProc=DefWindowProcW;wrapCls.hInstance=GetModuleHandleW(nullptr);wrapCls.lpszClassName=L"WfeSourceWrapParent";
    RegisterClassW(&wrapCls);
    HWND wrapParent=CreateWindowExW(0,wrapCls.lpszClassName,L"Parent",WS_OVERLAPPEDWINDOW,0,0,200,200,nullptr,nullptr,wrapCls.hInstance,nullptr);
    HWND wrapChild=CreateWindowExW(0,wrapCls.lpszClassName,L"Child",WS_CHILD,0,0,200,200,wrapParent,nullptr,wrapCls.hInstance,nullptr);
    g_platform.owner=GetWindowThreadProcessId;g_platform.process=GetCurrentProcessId;g_platform.thread=GetCurrentThreadId;g_platform.tick=GetTickCount;
    foreground=active=wrapParent;
    check(TopWindow(wrapChild)==wrapParent&&Foreground(wrapChild),"wrapped child window resolves foreground and top-level window checks through its owned root");
    {
        // Warm thread_local OwnWindow cache on the owning UI thread, then verify a foreign worker thread
        // immediately rejects the same HWND instead of hitting a cross-thread global cache.
        const bool ownerThreadOwned=OwnWindow(wrapParent);
        bool foreignThreadOwned=true;
        std::thread worker([&]{foreignThreadOwned=OwnWindow(wrapParent);});
        worker.join();
        check(ownerThreadOwned&&!foreignThreadOwned,
            "AssistSourceWindow::OwnWindow uses thread_local cache and rejects foreign threads immediately after UI-thread warmup");
    }
    DestroyWindow(wrapParent);UnregisterClassW(wrapCls.lpszClassName,wrapCls.hInstance);
    ResetMap();g_callbacks={};g_image={};g_window=nullptr;VirtualFree(image,0,MEM_RELEASE);
    return failures?1:0;
}

#define GAME_WINDOW_CONTROLS_TESTING
#include "../../dllloader/dllloader/GameWindowControls.cpp"
#include <iostream>
#include <initializer_list>
#include <thread>
#include <fstream>
#include <filesystem>
#include <vector>
#include <shellapi.h>
#pragma comment(lib,"Shell32.lib")
static bool ReadyFile(){int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)return false;bool ok=false;if(count==3){std::ofstream file{std::filesystem::path(args[2])};file<<"ready";ok=file.good();}LocalFree(args);return ok;}
namespace Fixture {
struct RecordedMsg { UINT message; WPARAM key; LPARAM flags; };
bool reenter=false,rejected=false,ownerFree=false,recordMsgs=false;
bool compete=false,reserved=false;unsigned sizes=0,clips=0,chars=0,sysChars=0;
LPARAM lastSizeLParam=0;
unsigned modifiers=0;
std::vector<RecordedMsg> recorded;
RECT cursor{-1000,-1000,1000,1000};
BOOL WINAPI GetClip(LPRECT value){*value=cursor;return TRUE;}
BOOL WINAPI Clip(const RECT* value){++clips;if(value)cursor=*value;return TRUE;}
SHORT WINAPI Key(int key){return ((key==VK_CONTROL&&(modifiers&1))||(key==VK_MENU&&(modifiers&2))||(key==VK_SHIFT&&(modifiers&4))||(key==VK_LWIN&&(modifiers&8)))?static_cast<SHORT>(0x8000):0;}
bool Reserved(HWND,UINT,WPARAM,LPARAM){return reserved;}
bool PumpPendingRepair(DWORD timeoutMs=1000){
    const DWORD deadline=GetTickCount()+timeoutMs;
    while(GameWindowControls::g_pendingRepair.active&&static_cast<LONG>(GetTickCount()-deadline)<0){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(!GameWindowControls::g_pendingRepair.active)return true;
        Sleep(1);
    }
    return !GameWindowControls::g_pendingRepair.active;
}
void WriteMock127aGameImage(BYTE* base){
    const auto b=reinterpret_cast<uintptr_t>(base);
    auto write=[&](DWORD rva,const std::initializer_list<BYTE>& bytes){
        size_t i=0;for(BYTE v:bytes)base[rva+i++]=v;
    };
    auto writeU32=[&](DWORD rva,uint32_t v){std::memcpy(base+rva,&v,sizeof(v));};
    const uint32_t initAddr=static_cast<uint32_t>(b+GameWindowRepair::Detail::kLastFontRectInitRva);
    const uint32_t rectAddr=static_cast<uint32_t>(b+GameWindowRepair::Detail::kLastFontRectRva);
    const uint32_t pendingAddr=static_cast<uint32_t>(b+GameWindowRepair::Detail::kPendingSizeRva);
    // GxuFontWindowSizeChanged (0xCF660)
    write(0xCF660,{0x55,0x8B,0xEC,0xA1});
    writeU32(0xCF664,initAddr);
    write(0xCF668,{0x83,0xEC,0x20,0xA8,0x01,0x75,0x12,0x83,0xC8,0x01,0x0F,0x57,0xC0,0xA3});
    writeU32(0xCF676,initAddr);
    write(0xCF67A,{0x0F,0x11,0x05});
    writeU32(0xCF67D,rectAddr);
    // Font rebuild call site (0x9B4D9)
    write(0x9B4D9,{0xE8,0x82,0x41,0x03,0x00,0xE8,0x9D,0xE4,0xFF,0xFF,0x85,0xC0});
    // WndProc (0x153710): simulate a Detours JMP at +0..+5 to verify hook tolerance!
    write(0x153710,{0xE9,0x11,0x22,0x33,0x44,0xCC});
    write(0x153716,{0x53,0x56,0x8B,0x75,0x08,0x8B,0xD9,0x57,0x8B,0xFA,0x83,0xFF,0x1C});
    // WM_SIZE -> g_pendingSize store (0x15390F; 0x15390E is trailing 0xFF of prior JE rel32)
    write(0x15390E,{0xFF});
    write(0x15390F,{0x8B,0x45,0x0C,0xA3});
    writeU32(0x153913,pendingAddr);
    write(0x153917,{0xE9,0x5B,0xFE,0xFF,0xFF});
}
LRESULT CALLBACK Procedure(HWND window,UINT message,WPARAM key,LPARAM flags){
    if(recordMsgs&&(message==WM_MOUSEMOVE||message==WM_NCMOUSEMOVE||message==WM_SETCURSOR||
        message==WM_NCHITTEST||message==WM_INPUT||message==WM_LBUTTONDOWN||message==WM_RBUTTONDOWN||
        message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL||message==WM_KEYDOWN||message==WM_KILLFOCUS||
        message==WM_CHAR||message==WM_SYSCHAR)){
        recorded.push_back({message,key,flags});
        if(message==WM_SETCURSOR)return TRUE;
        if(message==WM_NCHITTEST)return HTCLIENT;
        if(message==WM_INPUT)return 0x42;
    }
    if(message==WM_CHAR)++chars;
    if(message==WM_SYSCHAR)++sysChars;
    if(message==WM_APP+180){ownerFree=key!=0;GameWindowControls::BumpInputGen(window);return 1;}
    if(message==WM_SIZE){++sizes;lastSizeLParam=flags;if(compete){compete=false;SetWindowPos(window,nullptr,200,200,600,400,SWP_NOZORDER|SWP_NOACTIVATE);}}
    if(message==WM_SIZE&&reenter){reenter=false;rejected=!GameWindowControls::Repair(window);}
    return DefWindowProcW(window,message,key,flags);
}
}
int main(int argc,char** argv){
    using namespace GameWindowControls;unsigned failures=0;
    const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    WNDCLASSW type{};type.lpfnWndProc=Fixture::Procedure;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"Warcraft III";
    if(!RegisterClassW(&type))return 2;
    if(argc==3&&std::string(argv[1])=="--window-target-wrapped"){
        auto wrapperType=type;wrapperType.lpszClassName=L"Black Warcraft III";
        if(!RegisterClassW(&wrapperType))return 2;
        auto parent=CreateWindowExW(0,wrapperType.lpszClassName,L"Warcraft III",WS_OVERLAPPEDWINDOW,0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
        auto child=CreateWindowExW(0,type.lpszClassName,L"Wrapped first-party fixture",WS_CHILD,0,0,1,1,parent,nullptr,type.hInstance,nullptr);
        if(!parent||!child||!ReadyFile())return 5;
        MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        DestroyWindow(parent);return 0;
    }
    const auto window=CreateWindowExW(0,type.lpszClassName,L"Shared controls fixture",WS_OVERLAPPEDWINDOW,100,100,500,300,nullptr,nullptr,type.hInstance,nullptr);
    if(!window)return 2;
    if(argc==3&&std::string(argv[1])=="--input-owner-server"){
        if(Initialize({false,false,false,true}))return 3;
        Tick(nullptr,WM_TIMER,g_timer,0);
        g_callbacks.inputKey=[](uint32_t key){return !Fixture::ownerFree&&key==(VK_F12|(7u<<8))?InputKeyReserved:InputKeyFree;};
        if(!ReadyFile())return 5;
        MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        DestroyWindow(window);RequestStop();return 0;
    }
    if(argc==3&&std::string(argv[1])=="--status-server"){
        if(Initialize({false,false,false,true}))return 3;
        Tick(nullptr,WM_TIMER,g_timer,0);
        g_callbacks.status=[]()->uint32_t{PostQuitMessage(0);return 0x1C;};
        if(!ReadyFile())return 5;
        MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        DestroyWindow(window);RequestStop();return 0;
    }
    if(argc==3&&std::string(argv[1])=="--reload-server"){
        if(Initialize({false,false,false,true}))return 3;
        Tick(nullptr,WM_TIMER,g_timer,0);
        static unsigned requests=0,polls=0;
        g_callbacks.reload=[]()->uint32_t{return static_cast<uint32_t>(++requests==1?ReloadResult::Busy:ReloadResult::Queued);};
        g_callbacks.reloadStatus=[]()->uint32_t{if(++polls>=2){PostQuitMessage(0);return static_cast<uint32_t>(ReloadResult::Applied);}return static_cast<uint32_t>(ReloadResult::Queued);};
        if(!ReadyFile())return 5;
        MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        DestroyWindow(window);RequestStop();return requests==2&&polls==2?0:4;
    }
    Announce();check(g_marker&&!g_timer&&!g_window&&!Active(),"early ownership reservation cannot install timers or touch a game window under the loader lock");
    const auto markerName=std::wstring(L"Local\\SodaFat.SharedWindowControls_")+std::to_wstring(GetCurrentProcessId());
    HANDLE marker=OpenEventW(SYNCHRONIZE,FALSE,markerName.c_str());check(marker!=nullptr,"launcher can observe native ownership before the first window property exists");if(marker)CloseHandle(marker);
    check(!Initialize({false,false,false,true})&&!Active(),"unattached controller does not claim shared window ownership");
    Tick(nullptr,WM_TIMER,g_timer,0);
    g_foreground=[](HWND value){return OwnWindow(value);};
    g_getClip=Fixture::GetClip;g_clip=Fixture::Clip;g_key=Fixture::Key;g_callbacks.reserves=Fixture::Reserved;
    RECT before{},after{};GetWindowRect(window,&before);
    const auto style=GetWindowLongPtrW(window,GWL_STYLE),extended=GetWindowLongPtrW(window,GWL_EXSTYLE);
    check(g_window==window&&GetPropW(window,OwnerProperty)!=nullptr,"shared controls attach only to their own game-thread window");
    static unsigned automaticTries=0;
    g_settings.autoFullscreen=true;g_autoApplied=false;g_callbacks.ensureFullscreen=[](HWND){return ++automaticTries>=2;};
    ShowWindow(window,SW_SHOWNOACTIVATE);Tick(nullptr,WM_TIMER,g_timer,0);Tick(nullptr,WM_TIMER,g_timer,0);
    check(automaticTries==2&&g_autoApplied,"automatic fullscreen retries a temporarily unavailable controller instead of silently losing the saved option");
    ShowWindow(window,SW_HIDE);g_settings.autoFullscreen=false;g_callbacks.ensureFullscreen=nullptr;
    GameWindowRepair::g_asyncRestoreDelayMs=15u;
    check(Repair(window)&&g_pendingRepair.active,"shared text repair enters two-phase async fallback when Game.dll is absent");
    RECT midRepair{};GetWindowRect(window,&midRepair);
    check(midRepair.right==before.right+1&&!Repair(window),"two-phase repair holds +1px across a game frame and blocks duplicate reentry while pending");
    check(Fixture::PumpPendingRepair(),"two-phase async repair completes phase 2 via timer");
    GetWindowRect(window,&after);
    check(Equal(before,after)&&GetWindowLongPtrW(window,GWL_STYLE)==style&&GetWindowLongPtrW(window,GWL_EXSTYLE)==extended,"shared repair retains the current rectangle and both window styles");
    Fixture::reenter=true;Fixture::rejected=false;Repair(window);Fixture::PumpPendingRepair();
    check(Fixture::rejected,"synchronous native resize callbacks cannot start a competing repair");
    bool foreignRepair=true;std::thread foreign([&]{foreignRepair=Repair(window);});foreign.join();
    check(!foreignRepair,"foreign threads cannot repair or alter shared window state");
    const auto oldSizes=Fixture::sizes;Fixture::reserved=true;SendMessageW(window,WM_KEYDOWN,VK_F7,0);
    check(Fixture::sizes==oldSizes,"F7 text repair yields to the WFE hero or command that owns the key");
    Fixture::reserved=false;SendMessageW(window,WM_KEYDOWN,VK_F7,0);Fixture::PumpPendingRepair();
    check(Fixture::sizes==oldSizes+2,"unclaimed F7 uses the same shared repair implementation");
    const auto modifiedSizes=Fixture::sizes;
    for(const auto mask:{1u,2u,4u,8u}){Fixture::modifiers=mask;SendMessageW(window,WM_KEYDOWN,VK_F7,0);check(Fixture::sizes==modifiedSizes,"modified F7 cannot trigger the shared unmodified text repair");}
    Fixture::modifiers=0;
    static unsigned reloadKeyTriggered=0;reloadKeyTriggered=0;
    g_settings.reloadKey=VK_F5|(1u<<8);
    g_callbacks.reload=[]()->uint32_t{++reloadKeyTriggered;return static_cast<uint32_t>(ReloadResult::Applied);};
    SendMessageW(window,WM_KEYDOWN,VK_F5,0);
    check(reloadKeyTriggered==0,"unmodified key does not trigger Ctrl+F5 reload shortcut");
    Fixture::modifiers=1u;Fixture::reserved=true;
    SendMessageW(window,WM_KEYDOWN,VK_F5,0);
    check(reloadKeyTriggered==0,"reload shortcut yields when reserved by active WFE command");
    Fixture::reserved=false;
    SendMessageW(window,WM_KEYDOWN,VK_F5,0);
    check(reloadKeyTriggered==1,"matching Ctrl+F5 reload shortcut triggers live settings reload");
    SendMessageW(window,WM_KEYDOWN,VK_F5,LPARAM{1}<<30);
    check(reloadKeyTriggered==1,"auto-repeat keydown does not re-trigger live settings reload");
    Fixture::modifiers=0;g_settings.reloadKey=0;g_callbacks.reload=nullptr;
    Fixture::compete=true;check(!Repair(window),"competing synchronous window changes stop the old repair restoration");
    GetWindowRect(window,&after);check(after.left==200&&after.top==200&&after.right-after.left==600,"repair preserves a competing window rectangle instead of restoring stale dimensions");
    SetWindowPos(window,nullptr,before.left,before.top,before.right-before.left,before.bottom-before.top,SWP_NOZORDER|SWP_NOACTIVATE);
    const auto previousCursor=Fixture::cursor;
    check(GameWindowControlsBridge::ToggleMouse()&&g_clipOwned&&Fixture::clips>0,"shared mouse shortcut acquires one owned client-area constraint");
    check(GameWindowControlsBridge::ToggleMouse()&&!g_clipOwned&&Equal(Fixture::cursor,previousCursor),"disabling shared mouse locking restores its previous constraint");
    GameWindowControlsBridge::ToggleMouse();
    g_watchForeground=[](HWND){return false;};
    std::thread backgroundRelease([]{ObserveForeground();});backgroundRelease.join();
    check(!g_clipOwned&&Equal(Fixture::cursor,previousCursor),"background foreground observer releases owned mouse constraints even when the game thread stops pumping");
    GameWindowControlsBridge::ToggleMouse();
    GameWindowControlsBridge::ToggleMouse();Fixture::cursor={10,20,30,40};const auto competingCursor=Fixture::cursor;const auto previousClips=Fixture::clips;
    Clip();check(!g_clipOwned&&g_clipYielded&&Fixture::clips==previousClips&&Equal(Fixture::cursor,competingCursor),"shared mouse controller yields when another program owns a newer constraint");
    GameWindowControlsBridge::ToggleMouse();check(Equal(Fixture::cursor,competingCursor),"disabling after a competing lock never clears another program's cursor constraint");
    check(GameWindowControlsBridge::Active()&&GameWindowControlsBridge::TogglePause()&&GameWindowControlsBridge::PauseDisabled(),"shared pause shortcut controls the same effective value used by fallback and WFE");
    GameWindowControlsBridge::Reset();check(!GameWindowControlsBridge::PauseDisabled(),"map exit restores the saved disabled pause option");
    std::array<uint32_t,3> request{1,static_cast<uint32_t>(Command::Repair),0};COPYDATASTRUCT copy{Protocol,sizeof(request),request.data()};
    check(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy))==Protocol&&Fixture::PumpPendingRepair(),"launcher repair requests reach the same native controller");
    // RC-1/RC-2/RC-5/RC-6 regressions: 1.27a zero-flicker font cache reset, WS_MAXIMIZE two-phase WM_SIZE,
    // phase-gap competing resize abort, and non-foreground Command::Repair without false Clip().
    {
        auto* mockGame=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
        check(mockGame!=nullptr,"allocates private mock 1.27a Game.dll image for zero-flicker font repair verification");
        if(mockGame){
            Fixture::WriteMock127aGameImage(mockGame);
            const uint32_t initFlag=1u;
            const float cachedRect[4]={0.0f,0.0f,1920.0f,1080.0f};
            std::memcpy(mockGame+GameWindowRepair::Detail::kLastFontRectInitRva,&initFlag,sizeof(initFlag));
            std::memcpy(mockGame+GameWindowRepair::Detail::kLastFontRectRva,cachedRect,sizeof(cachedRect));
            GameWindowRepair::g_gameBaseOverride=reinterpret_cast<uintptr_t>(mockGame);
            GameWindowRepair::g_gameSizeOverride=0xC00000u;
            RECT rBefore{},cr{};GetWindowRect(window,&rBefore);GetClientRect(window,&cr);
            const unsigned sizesBefore=Fixture::sizes;
            const bool zfOk=Repair(window);
            RECT rAfter{};GetWindowRect(window,&rAfter);
            float afterRect[4]={1.f,1.f,1.f,1.f};
            std::memcpy(afterRect,mockGame+GameWindowRepair::Detail::kLastFontRectRva,sizeof(afterRect));
            const bool cleared=(afterRect[0]==0.f&&afterRect[1]==0.f&&afterRect[2]==0.f&&afterRect[3]==0.f);
            const LPARAM expectedClient=MAKELPARAM(cr.right-cr.left,cr.bottom-cr.top);
            check(zfOk&&!g_pendingRepair.active&&cleared&&Equal(rBefore,rAfter)&&
                  Fixture::sizes==sizesBefore+1&&Fixture::lastSizeLParam==expectedClient,
                "RC-1/RC-2 1.27a zero-flicker repair clears s_lastFontRect and dispatches single same-size WM_SIZE with zero window resize even when WndProc is detoured");
            GameWindowRepair::g_gameBaseOverride=0;GameWindowRepair::g_gameSizeOverride=0;
            VirtualFree(mockGame,0,MEM_RELEASE);
        }
        // Phase-gap competing resize must abort phase-2 restoration.
        RECT beforeGap{};GetWindowRect(window,&beforeGap);
        const bool startedGap=Repair(window)&&g_pendingRepair.active;
        SetWindowPos(window,nullptr,210,210,610,410,SWP_NOZORDER|SWP_NOACTIVATE);
        Fixture::PumpPendingRepair();
        RECT afterGap{};GetWindowRect(window,&afterGap);
        check(startedGap&&afterGap.left==210&&afterGap.right-afterGap.left==610&&afterGap.bottom-afterGap.top==410,
            "RC-1 async two-phase repair aborts phase 2 when window bounds change during the inter-frame window");
        SetWindowPos(window,nullptr,beforeGap.left,beforeGap.top,beforeGap.right-beforeGap.left,beforeGap.bottom-beforeGap.top,SWP_NOZORDER|SWP_NOACTIVATE);
        // RC-5: WS_MAXIMIZE fallback sends two-phase WM_SIZE (cw+1, ch) -> (cw, ch) without losing WS_MAXIMIZE.
        const LONG_PTR savedStyle=GetWindowLongPtrW(window,GWL_STYLE);
        SetWindowLongPtrW(window,GWL_STYLE,savedStyle|WS_MAXIMIZE);
        RECT maxClient{};GetClientRect(window,&maxClient);
        const int mcw=maxClient.right-maxClient.left,mch=maxClient.bottom-maxClient.top;
        const unsigned maxSizesBefore=Fixture::sizes;
        const bool maxStarted=Repair(window)&&g_pendingRepair.active&&g_pendingRepair.maximizedSizeOnly;
        const bool maxPhase1=(Fixture::sizes==maxSizesBefore+1&&Fixture::lastSizeLParam==MAKELPARAM(mcw+1,mch));
        Fixture::PumpPendingRepair();
        const bool maxPhase2=(Fixture::sizes==maxSizesBefore+2&&Fixture::lastSizeLParam==MAKELPARAM(mcw,mch)&&
            (GetWindowLongPtrW(window,GWL_STYLE)&WS_MAXIMIZE)!=0);
        SetWindowLongPtrW(window,GWL_STYLE,savedStyle);
        check(maxStarted&&maxPhase1&&maxPhase2,
            "RC-5 WS_MAXIMIZE fallback repairs via two-phase WM_SIZE without SetWindowPos clamping");
        // RC-6: Command::Repair succeeds on visible non-foreground window without stealing Clip(), and rejects minimized/hidden windows.
        const auto savedFg=g_foreground;
        const bool savedMouse=g_mouse;
        g_foreground=[](HWND)->bool{return false;};
        g_mouse=true;g_clipOwned=false;g_clipYielded=false;
        ShowWindow(window,SW_SHOWNOACTIVATE);
        const unsigned clipsBeforeBg=Fixture::clips;
        const bool directBgRejected=!Repair(window);
        std::array<uint32_t,3> bgReq{1,static_cast<uint32_t>(Command::Repair),0};
        COPYDATASTRUCT bgCopy{Protocol,sizeof(bgReq),bgReq.data()};
        const bool ipcBgAccepted=(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&bgCopy))==Protocol)&&Fixture::PumpPendingRepair();
        const bool noStolenClip=(Fixture::clips==clipsBeforeBg&&!g_clipOwned);
        ShowWindow(window,SW_MINIMIZE);
        const bool minimizedRejected=(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&bgCopy))==0);
        ShowWindow(window,SW_RESTORE);ShowWindow(window,SW_HIDE);
        const bool hiddenRejected=(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&bgCopy))==0);
        g_foreground=savedFg;g_mouse=savedMouse;
        check(directBgRejected&&ipcBgAccepted&&noStolenClip&&minimizedRejected&&hiddenRejected,
            "RC-6 Command::Repair succeeds on visible non-foreground game windows without stealing Clip() and rejects minimized or hidden windows");
    }
    request[0]=2;check(!SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy)),"unknown window-control protocol versions are rejected");
    g_callbacks.status=[]()->uint32_t{return 0x1C;};request={1,static_cast<uint32_t>(Command::Status),0};const auto statusSizes=Fixture::sizes,statusClips=Fixture::clips;
    check(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy))==(StatusSignature|0x1C)&&Fixture::sizes==statusSizes&&Fixture::clips==statusClips&&!g_mouse&&!g_pause,"runtime status reads actual HUD and window switches without resizing clipping or changing saved values");
    g_callbacks.status=[]()->uint32_t{return 32;};check(!SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy)),"busy runtime status cannot be mistaken for disabled game features");
    request[2]=1;check(!SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy)),"malformed status queries cannot be treated as window setting commands");
    request={1,static_cast<uint32_t>(Command::MouseLock),2};check(!SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy)),"invalid boolean requests cannot change shared mouse locking");
    request={1,8,VK_F12|(7u<<8)};
    check(!SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy)),"missing native input ownership cannot authorize a Windows hotkey");
    g_callbacks.status=nullptr;g_callbacks.inputKey=[](uint32_t key){return key==(VK_F12|(7u<<8))?InputKeyReserved:InputKeyFree;};
    check(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy))==InputKeyReserved,"native key ownership query preserves the actual running chord");
    request[2]=VK_F11;
    check(SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy))==InputKeyFree,"native key ownership query permits an unreserved chord without changing settings");
    request[2]=0x10000|VK_F12;
    check(!SendMessageW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy)),"native key ownership rejects malformed packed chords");

    // #194: SodaFat.WindowControls.InputGen monotonic non-zero 31-bit property tracking attach, reload, Update, WM_APP+180, and cleanup.
    {
        const auto readGen = [](HWND w) { return reinterpret_cast<uintptr_t>(GetPropW(w, InputGenProperty)); };
        const auto g0 = readGen(window);
        SendMessageW(window, WM_APP + 180, 1, 0);
        const auto g1 = readGen(window);
        Update(g_settings);
        const auto g2 = readGen(window);
        static uint32_t reloadReturn = static_cast<uint32_t>(ReloadResult::Applied);
        auto savedReload = g_callbacks.reload;
        g_callbacks.reload = []() -> uint32_t { return reloadReturn; };
        request = { 1, static_cast<uint32_t>(Command::ReloadSettings), 0 };
        reloadReturn = static_cast<uint32_t>(ReloadResult::Applied);
        SendMessageW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&copy));
        const auto g3 = readGen(window);
        reloadReturn = static_cast<uint32_t>(ReloadResult::Busy);
        SendMessageW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&copy));
        const auto g3Busy = readGen(window);
        reloadReturn = static_cast<uint32_t>(ReloadResult::Applied);
        g_settings.reloadKey = VK_F5;
        SendMessageW(window, WM_KEYDOWN, VK_F5, 0);
        const auto g4 = readGen(window);
        g_settings.reloadKey = 0;
        g_callbacks.reload = savedReload;
        Fixture::ownerFree = false;
        check(g0 > 0 && g0 <= 0x7FFFFFFFu && g1 > g0 && g2 > g1 && g3 > g2 && g3Busy == g3 && g4 > g3 && g4 <= 0x7FFFFFFFu,
            "#194 InputGenProperty is set non-zero 31-bit on attach and monotonically bumps on WM_APP+180, Update, and non-Busy reloads");
    }

    // M-02: WM_MOUSEMOVE coalescing, exact dedup, 4px edge-scroll bypass, wParam change bypass, frame flush, causal flush, and passive fast-path.
    {
        static int64_t fakeUs = 1000000;
        fakeUs = 1000000;
        g_nowUs = []() noexcept -> int64_t { return fakeUs; };
        ResetMouseCoalesce();
        SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(800, 600));
        Fixture::recorded.clear();
        Fixture::recordMsgs = true;
        // Without an active RenderHook/DrawCallHook frame boundary, WM_MOUSEMOVE must NEVER coalesce
        // and must notify SmartCast's onPostMessage fallback so pending casts do not stall for 100ms.
        static unsigned noFrameMovePosts = 0;
        noFrameMovePosts = 0;
        const auto savedScPost = GameWindowControlsBridge::smartCast.onPostMessage;
        GameWindowControlsBridge::smartCast.onPostMessage = [](HWND, UINT m) {
            if (m == WM_MOUSEMOVE) ++noFrameMovePosts;
        };
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(180, 180));
        fakeUs += 200;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(185, 180));
        fakeUs += 200;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(190, 180));
        const bool noFrameBypassed = (Fixture::recorded.size() == 3 && !g_pendingMove.active && noFrameMovePosts == 3);
        // Prime an active frame boundary, then verify stale (>250ms) frame also bypasses coalescing.
        GameWindowControlsBridge::OnFrameBoundary(1u);
        fakeUs += 300000; // 300ms > 250ms stale threshold
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(195, 180));
        fakeUs += 200;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(198, 180));
        const bool staleFrameBypassed = (Fixture::recorded.size() == 5 && !g_pendingMove.active && noFrameMovePosts == 5);
        GameWindowControlsBridge::smartCast.onPostMessage = savedScPost;
        check(noFrameBypassed && staleFrameBypassed,
            "M-02 disables WM_MOUSEMOVE coalescing when no recent frame boundary exists (<250ms) and notifies SmartCast post-message fallback");

        // Now establish a fresh active frame boundary for coalescing tests.
        ResetMouseCoalesce();
        SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(800, 600));
        Fixture::recorded.clear();
        fakeUs = 1000000;
        GameWindowControlsBridge::OnFrameBoundary(1u);

        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(200, 200));
        const bool firstDelivered = Fixture::recorded.size() == 1 && Fixture::recorded.back().flags == MAKELPARAM(200, 200);

        fakeUs += 200;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(200, 200));
        const bool dupDropped = Fixture::recorded.size() == 1 && !g_pendingMove.active;

        for (int i = 1; i <= 10; ++i) {
            fakeUs += 250;
            SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(200 + i * 5, 200));
        }
        const bool coalescedInterior = Fixture::recorded.size() == 1 && g_pendingMove.active && g_pendingMove.lParam == MAKELPARAM(250, 200);

        GameWindowControlsBridge::FlushPendingMouseMove();
        const bool frameFlushedFinal = Fixture::recorded.size() == 2 && !g_pendingMove.active &&
            Fixture::recorded.back().message == WM_MOUSEMOVE && Fixture::recorded.back().flags == MAKELPARAM(250, 200);

        fakeUs += 1000;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(260, 200));
        const bool pendingBeforeCeiling = Fixture::recorded.size() == 2 && g_pendingMove.active;
        fakeUs += 3000; // 4000us since last forward
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(270, 200));
        const bool deliveredAtCeiling = Fixture::recorded.size() == 3 && !g_pendingMove.active &&
            Fixture::recorded.back().flags == MAKELPARAM(270, 200);

        // 4px client edge-scroll band bypasses coalescing immediately.
        const size_t beforeEdges = Fixture::recorded.size();
        for (LPARAM edge : { MAKELPARAM(4, 300), MAKELPARAM(795, 300), MAKELPARAM(400, 4), MAKELPARAM(400, 595) }) {
            fakeUs += 100;
            SendMessageW(window, WM_MOUSEMOVE, 0, edge);
        }
        const bool edgesImmediate = (Fixture::recorded.size() == beforeEdges + 4) && !g_pendingMove.active;

        // wParam button mask change (drag start / end) bypasses coalescing immediately.
        const size_t beforeButtons = Fixture::recorded.size();
        fakeUs += 100;
        SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(300, 300));
        fakeUs += 100;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(310, 300));
        const bool buttonMaskImmediate = (Fixture::recorded.size() == beforeButtons + 2) && !g_pendingMove.active;

        // Causal flush before mouse click, wheel, keydown, NC move, and focus loss.
        bool causalOrdered = true;
        int causalStep = 0;
        for (const UINT trigger : { WM_LBUTTONDOWN, WM_MOUSEWHEEL, WM_KEYDOWN, WM_NCMOUSEMOVE, WM_KILLFOCUS }) {
            const LPARAM movePos = MAKELPARAM(320 + causalStep * 10, 320);
            ++causalStep;
            fakeUs += 100;
            SendMessageW(window, WM_MOUSEMOVE, 0, movePos);
            const size_t beforeTrigger = Fixture::recorded.size();
            SendMessageW(window, trigger, trigger == WM_KEYDOWN ? 'A' : 0, trigger == WM_LBUTTONDOWN ? movePos : 0);
            causalOrdered = causalOrdered && !g_pendingMove.active &&
                Fixture::recorded.size() == beforeTrigger + 2 &&
                Fixture::recorded[beforeTrigger].message == WM_MOUSEMOVE &&
                Fixture::recorded[beforeTrigger].flags == movePos &&
                Fixture::recorded[beforeTrigger + 1].message == trigger;
        }

        // High-frequency passive messages pass directly to previous proc without being swallowed.
        const LRESULT curRes = SendMessageW(window, WM_SETCURSOR, 0, 0);
        const LRESULT hitRes = SendMessageW(window, WM_NCHITTEST, 0, MAKELPARAM(200, 200));
        const LRESULT inpRes = SendMessageW(window, WM_INPUT, 0, 0);
        const bool passivePreserved = (curRes == TRUE) && (hitRes == HTCLIENT) && (inpRes == 0x42);

        Fixture::recordMsgs = false;
        Fixture::recorded.clear();
        g_nowUs = DefaultNowUs;
        ResetMouseCoalesce();
        check(firstDelivered && dupDropped && coalescedInterior && frameFlushedFinal &&
              pendingBeforeCeiling && deliveredAtCeiling && edgesImmediate && buttonMaskImmediate &&
              causalOrdered && passivePreserved,
            "M-02 WM_MOUSEMOVE coalescing dedups, caps at 4ms, flushes at frame/causal boundaries, bypasses 4px edges and drag mask changes, and preserves passive messages");

        // M-03: Residual WM_CHAR / WM_SYSCHAR suppression for consumed or rewritten keys without eating normal typing.
        {
            const auto savedSc = GameWindowControlsBridge::smartCast;
            const auto savedMr = GameWindowControlsBridge::mapReveal;
            const auto savedUi = GameWindowControlsBridge::unitInfo;
            const auto savedSink = WarcraftTextInput::g_sink;
            WarcraftTextInput::g_sink = nullptr;
            ResetSuppressChar();

            // 1) Alt+E consumed by unitInfo suppresses following WM_SYSCHAR with matching scanCode (0x12).
            GameWindowControlsBridge::unitInfo.onKeyDown = [](HWND, UINT m, WPARAM k, LPARAM) -> bool {
                return m == WM_SYSKEYDOWN && k == 'E';
            };
            const unsigned sysBefore = Fixture::sysChars;
            const LPARAM altELp = (LPARAM{0x12} << 16) | (LPARAM{1} << 29) | 1;
            SendMessageW(window, WM_SYSKEYDOWN, 'E', altELp);
            SendMessageW(window, WM_SYSCHAR, 'e', altELp);
            const bool altESuppressed = (Fixture::sysChars == sysBefore);

            // 2) SmartCast rewrite ('1' scan 0x02 -> VK_NUMPAD7 scan 0x47) suppresses residual WM_CHAR('1', scan 0x02).
            GameWindowControlsBridge::smartCast.onMessage = [](HWND, UINT& m, WPARAM& k, LPARAM& lp) -> bool {
                if (m == WM_KEYDOWN && k == '1') {
                    k = VK_NUMPAD7;
                    lp = (lp & 0xFF00FFFF) | (LPARAM{0x47} << 16);
                }
                return false;
            };
            const unsigned charsBeforeRewrite = Fixture::chars;
            const LPARAM key1Lp = (LPARAM{0x02} << 16) | 1;
            SendMessageW(window, WM_KEYDOWN, '1', key1Lp);
            SendMessageW(window, WM_CHAR, '1', key1Lp);
            const bool rewriteResidualSuppressed = (Fixture::chars == charsBeforeRewrite);

            // 3) Consumed non-character key (F5 via MapReveal) does NOT eat a subsequent normal key's WM_CHAR.
            GameWindowControlsBridge::mapReveal.onKey = [](HWND, UINT m, WPARAM k, LPARAM) -> bool {
                return m == WM_KEYDOWN && k == VK_F5;
            };
            const unsigned charsBeforeNormal = Fixture::chars;
            SendMessageW(window, WM_KEYDOWN, VK_F5, (LPARAM{0x3F} << 16) | 1);
            const LPARAM keyALp = (LPARAM{0x1E} << 16) | 1;
            SendMessageW(window, WM_KEYDOWN, 'A', keyALp);
            SendMessageW(window, WM_CHAR, 'a', keyALp);
            const bool normalTypingPreserved = (Fixture::chars == charsBeforeNormal + 1);

            ResetSuppressChar();
            GameWindowControlsBridge::smartCast = savedSc;
            GameWindowControlsBridge::mapReveal = savedMr;
            GameWindowControlsBridge::unitInfo = savedUi;
            WarcraftTextInput::g_sink = savedSink;
            check(altESuppressed && rewriteResidualSuppressed && normalTypingPreserved,
                "M-03 suppresses residual WM_CHAR/WM_SYSCHAR for consumed or rewritten hotkeys while preserving normal typing");
        }

        // M-02 (#202-3): 1200 FPS high-FPS OnFrameBoundary stays capped at <=250Hz even with dual hooks (1+2), while 60 FPS flushes every frame with zero frame latency.
        {
            g_nowUs = []() noexcept -> int64_t { return fakeUs; };
            auto runHighFpsStream = [&](int64_t moveIntervalUs, int64_t durationUs, bool primaryAndSecondary, size_t& outMoves, bool& outFinalDelivered) {
                ResetMouseCoalesce();
                SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(800, 600));
                Fixture::recorded.clear();
                Fixture::recordMsgs = true;
                fakeUs = 1000000;
                const int64_t frameIntervalUs = 833; // ~1200 FPS
                // Warm up two frames to establish high-FPS frame interval.
                for (int f = 0; f < 2; ++f) {
                    if (primaryAndSecondary) {
                        GameWindowControlsBridge::OnFrameBoundary(1u);
                        GameWindowControlsBridge::OnFrameBoundary(2u);
                    } else {
                        GameWindowControlsBridge::OnFrameBoundary(2u);
                    }
                    fakeUs += frameIntervalUs;
                }
                const int64_t startUs = fakeUs;
                const int64_t endUs = startUs + durationUs;
                int64_t nextFrameUs = startUs;
                int64_t nextMoveUs = startUs + 50;
                int moveIdx = 0;
                LPARAM lastSent = 0;
                while (nextFrameUs <= endUs || nextMoveUs <= endUs) {
                    if (nextFrameUs <= nextMoveUs && nextFrameUs <= endUs) {
                        fakeUs = nextFrameUs;
                        if (primaryAndSecondary) {
                            GameWindowControlsBridge::OnFrameBoundary(1u);
                            GameWindowControlsBridge::OnFrameBoundary(2u);
                        } else {
                            GameWindowControlsBridge::OnFrameBoundary(2u);
                        }
                        nextFrameUs += frameIntervalUs;
                    } else if (nextMoveUs <= endUs) {
                        fakeUs = nextMoveUs;
                        ++moveIdx;
                        lastSent = MAKELPARAM(100 + (moveIdx % 500), 200);
                        SendMessageW(window, WM_MOUSEMOVE, 0, lastSent);
                        nextMoveUs += moveIntervalUs;
                    } else {
                        break;
                    }
                }
                outMoves = Fixture::recorded.size();
                // Stop moving and advance 6 frames (~5ms > 4ms): final coordinate must arrive cleanly.
                for (int f = 0; f < 6; ++f) {
                    fakeUs = nextFrameUs;
                    if (primaryAndSecondary) {
                        GameWindowControlsBridge::OnFrameBoundary(1u);
                        GameWindowControlsBridge::OnFrameBoundary(2u);
                    } else {
                        GameWindowControlsBridge::OnFrameBoundary(2u);
                    }
                    nextFrameUs += frameIntervalUs;
                }
                outFinalDelivered = !g_pendingMove.active && !Fixture::recorded.empty() &&
                    Fixture::recorded.back().message == WM_MOUSEMOVE && Fixture::recorded.back().flags == lastSent;
                Fixture::recordMsgs = false;
                Fixture::recorded.clear();
            };

            size_t moves1k = 0, moves8k = 0, movesFallback = 0;
            bool final1k = false, final8k = false, finalFallback = false;
            runHighFpsStream(1000, 40000, true, moves1k, final1k);   // 40 moves @ 1000Hz, 1200 FPS dual hooks
            runHighFpsStream(125, 20000, true, moves8k, final8k);    // 160 moves @ 8000Hz, 1200 FPS dual hooks
            runHighFpsStream(1000, 20000, false, movesFallback, finalFallback); // 20 moves @ 1000Hz, DrawCallHook-only

            // 60 FPS (16667us/frame): pending move <4ms old still flushes immediately at next primary frame boundary,
            // while secondary DrawCallHook within the same frame is ignored.
            ResetMouseCoalesce();
            SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(800, 600));
            Fixture::recorded.clear();
            Fixture::recordMsgs = true;
            fakeUs = 2000000;
            GameWindowControlsBridge::OnFrameBoundary(1u);
            fakeUs = 2016667;
            GameWindowControlsBridge::OnFrameBoundary(1u);
            fakeUs = 2016867;
            GameWindowControlsBridge::OnFrameBoundary(2u);
            fakeUs = 2031834;
            SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(200, 200));
            fakeUs = 2032834;
            SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(220, 200));
            const bool pendingBefore60Frame = Fixture::recorded.size() == 1 && g_pendingMove.active;
            fakeUs = 2032934;
            GameWindowControlsBridge::OnFrameBoundary(2u);
            const bool secondaryIgnoredIn60Frame = Fixture::recorded.size() == 1 && g_pendingMove.active;
            fakeUs = 2033334;
            GameWindowControlsBridge::OnFrameBoundary(1u);
            const bool lowFpsZeroLatencyFlush = Fixture::recorded.size() == 2 && !g_pendingMove.active &&
                Fixture::recorded.back().message == WM_MOUSEMOVE && Fixture::recorded.back().flags == MAKELPARAM(220, 200);

            Fixture::recordMsgs = false;
            Fixture::recorded.clear();
            g_nowUs = DefaultNowUs;
            ResetMouseCoalesce();
            check(moves1k >= 9 && moves1k <= 12 && final1k &&
                  moves8k >= 4 && moves8k <= 7 && final8k &&
                  movesFallback >= 4 && movesFallback <= 7 && finalFallback &&
                  pendingBefore60Frame && secondaryIgnoredIn60Frame && lowFpsZeroLatencyFlush,
                "M-02 OnFrameBoundary enforces <=250Hz coalescing at 1200 FPS (with dual hooks or DrawCallHook-only) and flushes immediately at 60 FPS");
        }
    }

    // M-03: GameWindowControls bridge routes SmartCast, MapReveal (ahead of F7 repair), and PlatformPlayerName ticks.
    {
        static unsigned scPost = 0, scFocus = 0, scTicks = 0, ppnTicks = 0;
        scPost = scFocus = scTicks = ppnTicks = 0;
        GameWindowControlsBridge::smartCast = {
            [](HWND, UINT& m, WPARAM& w, LPARAM&) -> bool {
                if (m == WM_KEYDOWN && w == '1') { w = VK_NUMPAD7; return false; }
                return false;
            },
            [](HWND, UINT) { ++scPost; },
            [](UINT, WPARAM) { ++scFocus; },
            nullptr,
            []() { ++scTicks; }
        };
        GameWindowControlsBridge::mapReveal = {
            [](HWND, UINT m, WPARAM w, LPARAM) -> bool { return m == WM_KEYDOWN && w == VK_F7; }
        };
        GameWindowControlsBridge::platformPlayerName = { []() { ++ppnTicks; }, nullptr };

        Fixture::recorded.clear();
        Fixture::recordMsgs = true;
        SendMessageW(window, WM_KEYDOWN, '1', 1);
        const bool scRewroteAndPost = !Fixture::recorded.empty() && Fixture::recorded.back().key == VK_NUMPAD7 && scPost == 1;
        SendMessageW(window, WM_ACTIVATEAPP, FALSE, 0);
        const bool scSawFocus = scFocus == 1;
        const unsigned sizesBeforeF7 = Fixture::sizes;
        SendMessageW(window, WM_KEYDOWN, VK_F7, 0);
        const bool mrConsumedBeforeF7 = Fixture::sizes == sizesBeforeF7;
        Tick(nullptr, WM_TIMER, g_timer, 0);
        const bool ticksDispatched = scTicks == 1 && ppnTicks == 1;

        Fixture::recordMsgs = false;
        Fixture::recorded.clear();
        GameWindowControlsBridge::smartCast = {};
        GameWindowControlsBridge::mapReveal = {};
        GameWindowControlsBridge::platformPlayerName = {};
        check(scRewroteAndPost && scSawFocus && mrConsumedBeforeF7 && ticksDispatched,
            "M-03 GameWindowControls bridges SmartCast rewrite/post/focus/tick, MapReveal pre-F7 key consumption, and PlatformPlayerName ticks");
    }
    // M-02 (#202-4): WM_NCDESTROY discards pending WM_MOUSEMOVE instead of flushing stale coordinates into a dying window.
    {
        static int64_t destroyUs = 3000000;
        destroyUs = 3000000;
        g_nowUs = []() noexcept -> int64_t { return destroyUs; };
        ResetMouseCoalesce();
        SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(800, 600));
        GameWindowControlsBridge::OnFrameBoundary(1u);
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(200, 200));
        destroyUs += 200;
        SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(444, 333));
        const bool hadPendingBeforeDestroy = g_pendingMove.active;
        Fixture::recorded.clear();
        Fixture::recordMsgs = true;
        DestroyWindow(window);
        Fixture::recordMsgs = false;
        g_nowUs = DefaultNowUs;
        bool flushedMoveDuringDestroy = false;
        for (const auto& r : Fixture::recorded) {
            if (r.message == WM_MOUSEMOVE) { flushedMoveDuringDestroy = true; break; }
        }
        Fixture::recorded.clear();
        check(hadPendingBeforeDestroy && !flushedMoveDuringDestroy && !g_pendingMove.active,
            "M-02 WM_NCDESTROY discards pending WM_MOUSEMOVE without flushing stale coordinates");
    }
    check(!g_window&&!g_previous&&!g_clipOwned,"window destruction releases owned state before another window can reuse the handle");
    check(!Active(),"destroyed game window immediately releases bridge ownership");
    auto wrapperType=type;wrapperType.lpszClassName=L"Black Warcraft III";if(!RegisterClassW(&wrapperType))return 2;
    auto parent=CreateWindowExW(0,wrapperType.lpszClassName,L"Hidden wrapper",WS_OVERLAPPEDWINDOW,0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    auto child=CreateWindowExW(0,type.lpszClassName,L"Hidden child",WS_CHILD,0,0,1,1,parent,nullptr,type.hInstance,nullptr);
    static HWND wrappedStartup=nullptr,wrappedEnsure=nullptr,wrappedToggle=nullptr;
    wrappedStartup=wrappedEnsure=wrappedToggle=nullptr;
    g_settings.layout.mode=2;g_settings.autoFullscreen=true;g_autoApplied=false;
    g_callbacks.startup=[](HWND target,const GameWindowLayout&){wrappedStartup=target;return true;};
    g_callbacks.ensureFullscreen=[](HWND target){wrappedEnsure=target;return true;};
    g_callbacks.fullscreen=[](HWND target){wrappedToggle=target;return true;};
    Tick(nullptr,WM_TIMER,g_timer,0);request={1,static_cast<uint32_t>(Command::Query),0};
    check(Active()&&g_window==child&&GetPropW(child,OwnerProperty)&&SendMessageW(child,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy))==Protocol,
        "wrapped game child receives the same verified native IPC controller");
    ShowWindow(parent,SW_SHOWNOACTIVATE);ShowWindow(child,SW_SHOWNOACTIVATE);
    Tick(nullptr,WM_TIMER,g_timer,0);
    g_settings.layout.mode=0;g_autoApplied=false;
    Tick(nullptr,WM_TIMER,g_timer,0);
    check(wrappedStartup==parent&&wrappedEnsure==parent,
        "wrapped game child routes automatic startup and fullscreen callbacks to the verified top-level wrapper");
    request={1,static_cast<uint32_t>(Command::ToggleFullscreen),0};
    check(SendMessageW(child,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&copy))==Protocol&&wrappedToggle==parent,
        "wrapped game child routes manual ToggleFullscreen IPC to the verified top-level wrapper");
    g_settings.layout.mode=0;g_settings.autoFullscreen=false;g_callbacks.startup=nullptr;g_callbacks.ensureFullscreen=nullptr;g_callbacks.fullscreen=nullptr;
    SetWindowPos(parent,nullptr,120,110,640,480,SWP_NOZORDER|SWP_NOACTIVATE);
    RECT parentBefore{},parentClient{};GetWindowRect(parent,&parentBefore);GetClientRect(parent,&parentClient);
    check(Repair(child)&&Fixture::PumpPendingRepair(),"wrapped game child repair targets the verified top-level wrapper");
    RECT parentAfter{},childAfter{};GetWindowRect(parent,&parentAfter);GetClientRect(child,&childAfter);
    check(Equal(parentBefore,parentAfter)&&Equal(parentClient,childAfter),"wrapped game child repair preserves wrapper bounds and syncs child client area");
    check(MatchesForeground(child,parent)&&!MatchesForeground(child,child),"wrapped foreground checks use the visible top-level root without changing foreground focus");
    ShowWindow(parent,SW_HIDE);check(!MatchesForeground(child,parent),"hidden wrapper cannot own foreground mouse clipping");
    DestroyWindow(parent);check(!Active(),"wrapper destruction releases native ownership");
    HWND crossParent=nullptr;HANDLE crossReady=CreateEventW(nullptr,TRUE,FALSE,nullptr),crossDone=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::thread foreignParentThread([&]{crossParent=CreateWindowExW(0,wrapperType.lpszClassName,L"Foreign parent wrapper",WS_OVERLAPPEDWINDOW,0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
        SetEvent(crossReady);WaitForSingleObject(crossDone,5000);if(crossParent)DestroyWindow(crossParent);});
    WaitForSingleObject(crossReady,5000);
    auto crossChild=CreateWindowExW(0,type.lpszClassName,L"Same thread child under foreign parent",WS_CHILD,0,0,1,1,crossParent,nullptr,type.hInstance,nullptr);
    Tick(nullptr,WM_TIMER,g_timer,0);
    check(!g_window&&!Active(),"same-thread child under foreign-thread wrapper cannot attach");
    if(crossChild)DestroyWindow(crossChild);
    SetEvent(crossDone);foreignParentThread.join();CloseHandle(crossReady);CloseHandle(crossDone);
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr),done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::thread foreignWindow([&]{auto p=CreateWindowExW(0,wrapperType.lpszClassName,L"Foreign thread wrapper",WS_OVERLAPPEDWINDOW,0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
        auto c=CreateWindowExW(0,type.lpszClassName,L"Foreign thread child",WS_CHILD,0,0,1,1,p,nullptr,type.hInstance,nullptr);
        SetEvent(ready);WaitForSingleObject(done,5000);if(c)DestroyWindow(c);if(p)DestroyWindow(p);});
    WaitForSingleObject(ready,5000);Tick(nullptr,WM_TIMER,g_timer,0);
    check(!g_window&&!Active(),"wrapped child on another thread cannot be subclassed or claim ownership");
    SetEvent(done);foreignWindow.join();CloseHandle(ready);CloseHandle(done);
    auto recreated=CreateWindowExW(0,type.lpszClassName,L"Recreated fixture",WS_OVERLAPPEDWINDOW,0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    static unsigned attachScTicks=0,attachMrCb=0;
    attachScTicks=attachMrCb=0;
    GameWindowControlsBridge::smartCast={nullptr,nullptr,nullptr,nullptr,[](){++attachScTicks;}};
    GameWindowControlsBridge::mapReveal={nullptr,[](){++attachMrCb;}};
    Tick(nullptr,WM_TIMER,g_timer,0);
    GameWindowControlsBridge::smartCast={};
    GameWindowControlsBridge::mapReveal={};
    check(Active()&&g_window==recreated&&attachScTicks==1&&attachMrCb==1,"controller attaches a recreated ordinary game window after wrapper destruction and immediately notifies bridge attach callbacks");DestroyWindow(recreated);
    UnregisterClassW(wrapperType.lpszClassName,type.hInstance);
    UnregisterClassW(type.lpszClassName,type.hInstance);
    static WPARAM lastAnsiChar=0;lastAnsiChar=0;
    WNDCLASSA ansiType{};ansiType.lpfnWndProc=[](HWND w,UINT m,WPARAM k,LPARAM f)->LRESULT{if(m==WM_CHAR)lastAnsiChar=k;return DefWindowProcA(w,m,k,f);};
    ansiType.hInstance=GetModuleHandleA(nullptr);ansiType.lpszClassName="Warcraft III";
    if(!RegisterClassA(&ansiType))return 2;
    auto ansiWindow=CreateWindowExA(0,ansiType.lpszClassName,"ANSI Warcraft III",WS_OVERLAPPEDWINDOW,0,0,200,200,nullptr,nullptr,ansiType.hInstance,nullptr);
    check(ansiWindow&&!IsWindowUnicode(ansiWindow),"real Warcraft III creates an ANSI window via CreateWindowExA");
    Tick(nullptr,WM_TIMER,g_timer,0);
    check(Active()&&g_window==ansiWindow&&!g_windowUnicode&&!IsWindowUnicode(ansiWindow),
        "subclassing an ANSI Warcraft III window with SetWindowLongPtrA preserves IsWindowUnicode==FALSE");
    static std::wstring queuedText;queuedText.clear();
    WarcraftTextInput::g_sink=[](wchar_t wc){queuedText.push_back(wc);};
    WarcraftTextInput::g_codePageOverride=950;
    WarcraftTextInput::g_readComposition=[](HWND,wchar_t* buf,size_t maxChars)->LONG{
        const wchar_t sample[]=L"測試玩家";
        const size_t n=(std::min)(maxChars,size_t{4});
        std::memcpy(buf,sample,n*sizeof(wchar_t));
        return static_cast<LONG>(n);
    };
    SendMessageA(ansiWindow,WM_IME_COMPOSITION,0,GCS_RESULTSTR|GCS_COMPSTR);
    check(queuedText==L"測試玩家","WM_IME_COMPOSITION synchronously extracts UTF-16 Chinese characters before TSF clears the buffer");
    queuedText.clear();
    // 0xB4FA is '測' (U+6E2C) in Big5 (CP950).
    SendMessageA(ansiWindow,WM_IME_CHAR,0xB4FA,1);
    check(queuedText==L"測","WM_IME_CHAR decodes packed 2-byte DBCS character on an ANSI window into UTF-16");
    queuedText.clear();
    SendMessageA(ansiWindow,WM_CHAR,0xB4,1);
    check(queuedText.empty(),"DBCS WM_CHAR lead byte waits for its trail byte instead of emitting Latin-1 garbage");
    SendMessageA(ansiWindow,WM_CHAR,0xFA,1);
    check(queuedText==L"測","DBCS WM_CHAR lead+trail bytes combine into the UTF-16 Chinese character");
    queuedText.clear();
    SendMessageA(ansiWindow,WM_CHAR,'A',1);
    check(queuedText.empty()&&lastAnsiChar=='A',"plain ASCII WM_CHAR passes through untouched to the native ANSI window procedure");
    check(SendMessageA(ansiWindow,WM_UNICHAR,UNICODE_NOCHAR,0)==TRUE,"WM_UNICHAR UNICODE_NOCHAR probe returns TRUE");
    SendMessageA(ansiWindow,WM_UNICHAR,0x9F8D,1);
    check(queuedText==L"龍","WM_UNICHAR queues BMP Unicode Chinese character directly");

    // Round 8: Overflow software queue preserves long IME result strings (>12 chars) and interleaved ASCII WM_CHAR order without drops
    queuedText.clear();
    static size_t simulatedRingUsed = 0;
    simulatedRingUsed = 0;
    WarcraftTextInput::ResetState();
    WarcraftTextInput::g_sink=[](wchar_t wc){queuedText.push_back(wc);++simulatedRingUsed;};
    WarcraftTextInput::g_nativeUsedOverride=[]()->size_t{return simulatedRingUsed;};
    WarcraftTextInput::g_readComposition=[](HWND,wchar_t* buf,size_t maxChars)->LONG{
        const wchar_t longSample[]=L"這是一句超過十五個字的魔獸世界中文測試字串";
        const size_t len=wcslen(longSample);
        const size_t n=(std::min)(maxChars,len);
        std::memcpy(buf,longSample,n*sizeof(wchar_t));
        return static_cast<LONG>(n);
    };
    lastAnsiChar=0;
    SendMessageA(ansiWindow,WM_IME_COMPOSITION,0,GCS_RESULTSTR|GCS_COMPSTR);
    check(queuedText.size()==12&&WarcraftTextInput::HasPending(),
        "WarcraftTextInput caps immediate ring-buffer burst to 12 chars and buffers remaining IME characters in software overflow");
    SendMessageA(ansiWindow,WM_CHAR,'X',1);
    SendMessageA(ansiWindow,WM_CHAR,'9',1);
    check(lastAnsiChar==0,
        "ASCII WM_CHAR arriving while software overflow is non-empty queues behind pending IME text instead of bypassing order");
    while(WarcraftTextInput::HasPending()){
        simulatedRingUsed=0;
        WarcraftTextInput::PumpPending(ansiWindow);
    }
    check(queuedText==L"這是一句超過十五個字的魔獸世界中文測試字串X9"&&!WarcraftTextInput::HasPending(),
        "PumpPending drains overflowed Chinese + ASCII characters in exact order with zero dropped characters");
    WarcraftTextInput::g_nativeUsedOverride=nullptr;
    WarcraftTextInput::ResetState();

    // Round 12 (R12-08): Surrogate pair atomicity, lone surrogate rejection, and fallback batch pacing
    queuedText.clear();
    static uint64_t simulatedTickMs = 10000;
    simulatedTickMs = 10000;
    WarcraftTextInput::g_tickCountOverride = []() -> uint64_t { return simulatedTickMs; };
    WarcraftTextInput::g_sink = [](wchar_t wc) { queuedText.push_back(wc); };
    check(!WarcraftTextInput::QueueCodePoint(0xD800u, ansiWindow) &&
          !WarcraftTextInput::QueueCodePoint(0xDC00u, ansiWindow) &&
          !WarcraftTextInput::QueueCharacter(static_cast<wchar_t>(0xD83Du), ansiWindow) &&
          queuedText.empty(),
        "Round 12 WarcraftTextInput rejects lone UTF-16 high/low surrogates");
    check(WarcraftTextInput::QueueCodePoint(0x1F63Au, ansiWindow) && queuedText.size() == 2 &&
          queuedText[0] == static_cast<wchar_t>(0xD83Du) && queuedText[1] == static_cast<wchar_t>(0xDE3Au),
        "Round 12 WarcraftTextInput queues supplementary codepoint U+1F63A as atomic UTF-16 surrogate pair");
    queuedText.clear();
    WarcraftTextInput::ResetState();
    // Simulate fallback mode (!s_hasRingIndices && !g_nativeUsedOverride) by pre-filling overflow
    WarcraftTextInput::Detail::s_overflow.push_back(L'A');
    for (int i = 0; i < 19; ++i) WarcraftTextInput::QueueCharacter(static_cast<wchar_t>(L'B' + i), ansiWindow);
    WarcraftTextInput::PumpPending(ansiWindow);
    const size_t firstBatchLen = queuedText.size();
    // Same-frame (<16ms) message must NOT reset s_fallbackBatchCount and overflow the 16-slot native ring buffer
    simulatedTickMs += 2;
    SendMessageA(ansiWindow, WM_NULL, 0, 0);
    const size_t sameFrameLen = queuedText.size();
    // Next frame (>=16ms) drains the remainder cleanly
    simulatedTickMs += 20;
    WarcraftTextInput::PumpPending(ansiWindow);
    check(firstBatchLen == 12 && sameFrameLen == 12 && queuedText.size() == 20 && !WarcraftTextInput::HasPending(),
        "Round 12 WarcraftTextInput paces fallback batches across >=16ms frame intervals without WM_NULL PeekMessage livelock");
    WarcraftTextInput::g_tickCountOverride = nullptr;
    WarcraftTextInput::ResetState();

    // Round 12 (R12-06) & Round 13 (R13-03, R13-04): Outer subclass detach/re-attach safety and timer HWND handoff
    auto ansiWindow2 = CreateWindowExA(0, ansiType.lpszClassName, "ANSI Warcraft III #2", WS_OVERLAPPEDWINDOW, 0, 0, 120, 120, nullptr, nullptr, ansiType.hInstance, nullptr);
    WarcraftTextInput::Detail::s_overflow.push_back(L'T');
    WarcraftTextInput::Detail::s_lastWindow = ansiWindow;
    WarcraftTextInput::Detail::ScheduleWake();
    const bool armedFirst = WarcraftTextInput::Detail::s_timerArmed && WarcraftTextInput::Detail::s_timerWindow == ansiWindow;
    WarcraftTextInput::Detail::s_lastWindow = ansiWindow2;
    WarcraftTextInput::Detail::ScheduleWake();
    const bool switchedSecond = WarcraftTextInput::Detail::s_timerArmed && WarcraftTextInput::Detail::s_timerWindow == ansiWindow2;
    WarcraftTextInput::ResetState();
    if (ansiWindow2) DestroyWindow(ansiWindow2);
    check(armedFirst && switchedSecond && !WarcraftTextInput::Detail::s_timerArmed && WarcraftTextInput::Detail::s_timerWindow == nullptr,
        "Round 13 WarcraftTextInput tracks s_timerWindow independently and re-arms cleanly when switching game HWNDs");

    static bool outerProcSawNcDestroy = false;
    static WNDPROC outerPrevProc = nullptr;
    outerProcSawNcDestroy = false;
    outerPrevProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(ansiWindow, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(+[](HWND w, UINT m, WPARAM k, LPARAM f) -> LRESULT {
            if (m == WM_NCDESTROY) outerProcSawNcDestroy = true;
            return CallWindowProcA(outerPrevProc, w, m, k, f);
        })));
    lastAnsiChar = 0;
    RemovePropW(ansiWindow, OwnerProperty);
    Tick(nullptr, WM_TIMER, g_timer, 0);
    const bool detachedCleanly = (g_window == nullptr);
    SendMessageA(ansiWindow, WM_CHAR, 'Z', 1);
    const bool forwardedWhileDetached = detachedCleanly && (lastAnsiChar == 'Z');
    lastAnsiChar = 0;
    Tick(nullptr, WM_TIMER, g_timer, 0);
    SendMessageA(ansiWindow, WM_CHAR, 'Q', 1);
    const bool reattachedWithoutCycle = Active() && g_window == ansiWindow && (lastAnsiChar == 'Q');
    check(forwardedWhileDetached && reattachedWithoutCycle,
        "Round 13 GameWindowControls preserves PrevProc forwarding across outer-subclassed detach and re-adopts without WndProc recursion");

    // Round 15 (R15-07): Unicode window U+0080..U+00FF WM_CHAR, UTF-16 surrogate pair WM_CHAR, and ANSI GBK 0xD8A1 WM_IME_CHAR
    WarcraftTextInput::ResetState();
    queuedText.clear();
    WarcraftTextInput::g_sink = [](wchar_t wc) { queuedText.push_back(wc); };
    WNDCLASSW uniClass{};
    uniClass.lpfnWndProc = DefWindowProcW;
    uniClass.hInstance = ansiType.hInstance;
    uniClass.lpszClassName = L"WC3UnicodeInputTestClassR15";
    RegisterClassW(&uniClass);
    HWND uniWindow = CreateWindowExW(0, uniClass.lpszClassName, L"Unicode WC3", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, uniClass.hInstance, nullptr);
    WarcraftTextInput::g_codePageOverride = 950;
    {
        UINT msg1 = WM_CHAR, msg2 = WM_CHAR;
        WPARAM wp1 = 0x00B7, wp2 = L'a';
        LPARAM lp = 1;
        LRESULT res = 0;
        const bool handledMiddleDot = WarcraftTextInput::FilterMessage(uniWindow, msg1, wp1, lp, res);
        const bool passedPlainAscii = !WarcraftTextInput::FilterMessage(uniWindow, msg2, wp2, lp, res);
        check(IsWindowUnicode(uniWindow) && handledMiddleDot && passedPlainAscii &&
              WarcraftTextInput::Detail::s_pendingLeadByte == 0 && queuedText == L"\x00B7",
            "Round 15 WarcraftTextInput treats U+0080..U+00FF WM_CHAR on Unicode windows as UTF-16 without corrupting subsequent ASCII");
    }
    queuedText.clear();
    {
        UINT m1 = WM_CHAR, m2 = WM_CHAR;
        WPARAM hi = 0xD83D, lo = 0xDE00;
        LPARAM lp = 1;
        LRESULT res = 0;
        const bool c1 = WarcraftTextInput::FilterMessage(uniWindow, m1, hi, lp, res);
        const bool c2 = WarcraftTextInput::FilterMessage(uniWindow, m2, lo, lp, res);
        check(c1 && c2 && queuedText.size() == 2 &&
              queuedText[0] == static_cast<wchar_t>(0xD83D) && queuedText[1] == static_cast<wchar_t>(0xDE00),
            "Round 15 WarcraftTextInput assembles split UTF-16 surrogate pairs in WM_CHAR");
    }
    queuedText.clear();
    WarcraftTextInput::g_codePageOverride = 936;
    {
        UINT mIme = WM_IME_CHAR;
        WPARAM wpGbk = 0xD8A1; // GBK '亍' (U+4E8D), falls in 0xD800..0xDFFF numeric range on ANSI window
        LPARAM lp = 1;
        LRESULT res = 0;
        const bool handledGbk = WarcraftTextInput::FilterMessage(ansiWindow, mIme, wpGbk, lp, res);
        check(!IsWindowUnicode(ansiWindow) && handledGbk && queuedText.size() == 1 && queuedText[0] == 0x4E8D,
            "Round 15 WarcraftTextInput preserves packed DBCS 0xD8xx WM_IME_CHAR on ANSI windows while supporting Unicode surrogates");
    }
    if (uniWindow) DestroyWindow(uniWindow);
    UnregisterClassW(uniClass.lpszClassName, uniClass.hInstance);

    // Round 16 (R16-05): GameWindowControls ignores synthetic/queued-rewrite hotkeys on reloadKey & VK_F7, while firing real reloadKey
    {
        static unsigned r16ReloadCalls = 0;
        static bool r16WfeActive = true;
        r16ReloadCalls = 0;
        r16WfeActive = true;
        auto prevReload = g_callbacks.reload;
        auto prevWfeActive = g_callbacks.wfeActive;
        auto prevSettings = g_settings;
        g_callbacks.reload = []() -> uint32_t { ++r16ReloadCalls; return static_cast<uint32_t>(ReloadResult::Applied); };
        g_callbacks.wfeActive = []() { return r16WfeActive; };
        g_settings.reloadKey = VK_NUMPAD7;
        g_settings.repairF7 = true;
        Fixture::modifiers = 0;

        SmartCastSyntheticInput::MarkQueuedRewrite(ansiWindow, WM_KEYDOWN, VK_NUMPAD7, 1);
        SendMessageA(ansiWindow, WM_KEYDOWN, VK_NUMPAD7, 1);
        const bool ignoredQueuedRewrite = (r16ReloadCalls == 0);

        {
            SmartCastSyntheticInput::ScopedSend scopedF7(ansiWindow, WM_KEYDOWN, VK_F7, 1);
            Fixture::sizes = 0;
            SendMessageA(ansiWindow, WM_KEYDOWN, VK_F7, 1);
        }
        const bool ignoredSyntheticF7 = (Fixture::sizes == 0);

        // Clear ring buffer expiration or test real keydown on different lParam:
        SendMessageA(ansiWindow, WM_KEYDOWN, VK_NUMPAD7, 0x00470001);
        const bool firedRealReload = (r16ReloadCalls == 1);

        g_callbacks.reload = prevReload;
        g_callbacks.wfeActive = prevWfeActive;
        g_settings = prevSettings;
        check(ignoredQueuedRewrite && ignoredSyntheticF7 && firedRealReload,
            "Round 16 GameWindowControls ignores synthetic/queued-rewrite hotkeys on reloadKey and VK_F7 while honoring real reloadKey");
    }

    // Round 16 (R16-06): WarcraftTextInput resets s_fallbackBatchCount after >=16ms when s_overflow is empty so 13th single char is not deferred
    WarcraftTextInput::ResetState();
    queuedText.clear();
    simulatedTickMs = 5000;
    WarcraftTextInput::g_tickCountOverride = []() -> ULONGLONG { return simulatedTickMs; };
    WarcraftTextInput::g_sink = [](wchar_t wc) { queuedText.push_back(wc); };
    WarcraftTextInput::g_codePageOverride = 936;
    for (int i = 0; i < 12; ++i) {
        UINT mIme = WM_IME_CHAR;
        WPARAM wp = 0xD8A1;
        LPARAM lp = 1;
        LRESULT res = 0;
        WarcraftTextInput::FilterMessage(ansiWindow, mIme, wp, lp, res);
    }
    const bool twelveImmediate = (queuedText.size() == 12 && !WarcraftTextInput::HasPending());
    simulatedTickMs += 20;
    {
        UINT mIme = WM_IME_CHAR;
        WPARAM wp = 0xD8A1;
        LPARAM lp = 1;
        LRESULT res = 0;
        WarcraftTextInput::FilterMessage(ansiWindow, mIme, wp, lp, res);
    }
    const bool thirteenthImmediate = (queuedText.size() == 13 && !WarcraftTextInput::HasPending());
    WarcraftTextInput::g_tickCountOverride = nullptr;
    WarcraftTextInput::ResetState();
    check(twelveImmediate && thirteenthImmediate,
        "Round 16 WarcraftTextInput resets fallback batch counter across >=16ms intervals even when overflow queue stayed empty");

    // Round 25 (O3): WM_DISPLAYCHANGE / WM_DPICHANGED immediately releases stale cursor clip and debounces reconcileDisplay across 2 ticks
    {
        static unsigned r25ReconcileCalls = 0;
        r25ReconcileCalls = 0;
        auto prevReconcile = g_callbacks.reconcileDisplay;
        auto prevFg = g_foreground;
        bool prevMouse = g_mouse;

        ShowWindow(ansiWindow, SW_SHOWNOACTIVATE);
        g_callbacks.reconcileDisplay = [](HWND) -> bool { ++r25ReconcileCalls; return true; };
        g_foreground = [](HWND) -> bool { return true; };
        g_mouse = true;
        g_clipYielded = false;
        Clip();
        const bool hadClipBefore = g_clipOwned;

        SendMessageA(ansiWindow, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
        const bool releasedImmediately = !g_clipOwned && g_pendingDisplayReconcileTicks == 2;

        Tick(nullptr, WM_TIMER, g_timer, 0);
        const bool debouncedFirstTick = (r25ReconcileCalls == 0 && g_pendingDisplayReconcileTicks == 1 && !g_clipOwned);

        Tick(nullptr, WM_TIMER, g_timer, 0);
        const bool reconciledSecondTick = (r25ReconcileCalls == 1 && g_pendingDisplayReconcileTicks == 0 && g_clipOwned);

        SendMessageA(ansiWindow, WM_DPICHANGED, MAKELPARAM(120, 120), 0);
        const bool dpiReleasedAndArmed = !g_clipOwned && g_pendingDisplayReconcileTicks == 2;
        ShowWindow(ansiWindow, SW_MINIMIZE);
        Tick(nullptr, WM_TIMER, g_timer, 0);
        Tick(nullptr, WM_TIMER, g_timer, 0);
        const bool preservedWhileMinimized = (r25ReconcileCalls == 1 && g_pendingDisplayReconcileTicks == 2);
        ShowWindow(ansiWindow, SW_RESTORE);
        Tick(nullptr, WM_TIMER, g_timer, 0);
        Tick(nullptr, WM_TIMER, g_timer, 0);
        const bool dpiReconciled = (r25ReconcileCalls == 2 && g_clipOwned);

        ReleaseClip();
        g_callbacks.reconcileDisplay = prevReconcile;
        g_foreground = prevFg;
        g_mouse = prevMouse;
        check(hadClipBefore && releasedImmediately && debouncedFirstTick && reconciledSecondTick && dpiReleasedAndArmed && preservedWhileMinimized && dpiReconciled,
            "Round 25 GameWindowControls releases stale cursor clip on WM_DISPLAYCHANGE/WM_DPICHANGED, holds off re-clip during debounce, and preserves reconcile while minimized");
    }

    WarcraftTextInput::g_sink=nullptr;WarcraftTextInput::g_readComposition=nullptr;WarcraftTextInput::g_codePageOverride=0;
    {
        // Verify WarcraftTextInput::Detail::MatchesQueueRingIndices matches authentic 1.27a 0x153650 bytes (+0x1A=0xA1, +0x1B=kQueueReadIdx).
        auto* mockTextGame = static_cast<BYTE*>(VirtualAlloc(nullptr, 0xC00000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        bool ringSigMatched = false, ringSigRejectsOldOffByOne = false;
        if (mockTextGame) {
            const auto base = reinterpret_cast<uintptr_t>(mockTextGame);
            const uint32_t writeAddr = static_cast<uint32_t>(base + WarcraftTextInput::kQueueWriteIdx);
            const uint32_t readAddr = static_cast<uint32_t>(base + WarcraftTextInput::kQueueReadIdx);
            // Real 1.27a bytes at Game.dll+0x153650:
            // +00: 55 8B EC 53 56 8B 35 <writeIdx> (11 bytes)
            // +0B: 8B D9 57 (3 bytes)
            // +0E: 83 FE 0F (3 bytes)
            // +11: 75 04 33 FF EB 03 (6 bytes)
            // +17: 8D 7E 01 (3 bytes)
            // +1A: A1 <readIdx> (5 bytes)
            const BYTE fnBytes[] = {
                0x55,0x8B,0xEC,0x53,0x56,0x8B,0x35, 0,0,0,0,
                0x8B,0xD9,0x57, 0x83,0xFE,0x0F,
                0x75,0x04,0x33,0xFF,0xEB,0x03,
                0x8D,0x7E,0x01,
                0xA1, 0,0,0,0
            };
            std::memcpy(mockTextGame + WarcraftTextInput::kQueueInputEvent, fnBytes, sizeof(fnBytes));
            std::memcpy(mockTextGame + WarcraftTextInput::kQueueInputEvent + 7, &writeAddr, sizeof(writeAddr));
            std::memcpy(mockTextGame + WarcraftTextInput::kQueueInputEvent + 0x1B, &readAddr, sizeof(readAddr));
            const WfeSource::GameImage img{ base, 0xC00000u };
            ringSigMatched = WarcraftTextInput::Detail::MatchesQueueRingIndices(img);
            // Corrupt +0x1A and put A1 at old buggy +0x19 to verify the old off-by-one layout is rejected.
            mockTextGame[WarcraftTextInput::kQueueInputEvent + 0x19] = 0xA1;
            std::memcpy(mockTextGame + WarcraftTextInput::kQueueInputEvent + 0x1A, &readAddr, sizeof(readAddr));
            ringSigRejectsOldOffByOne = !WarcraftTextInput::Detail::MatchesQueueRingIndices(img);
            VirtualFree(mockTextGame, 0, MEM_RELEASE);
        }
        check(ringSigMatched && ringSigRejectsOldOffByOne,
            "WarcraftTextInput matches authentic 1.27a kQueueInputEvent (+0x1A=0xA1, +0x1B=kQueueReadIdx) so s_hasRingIndices enables");
    }
    static unsigned scDetachedCount = 0, mrDetachedCount = 0;
    scDetachedCount = 0; mrDetachedCount = 0;
    GameWindowControlsBridge::smartCast.onBridgeDetached = []() { ++scDetachedCount; };
    GameWindowControlsBridge::mapReveal.onBridgeDetached = []() { ++mrDetachedCount; };
    {
        // PC-05 & PC-03: verify Active() cached state tracks attach/WM_NCDESTROY and WM_SIZE feeds WideScreen ClientCache
        const bool activeBeforeDestroy = Active() && g_activeCached.load();
        SendMessageA(ansiWindow, WM_SIZE, SIZE_RESTORED, MAKELPARAM(1600, 900));
        const uint64_t packed = WarcraftHelperWideScreen::ClientCache::packedSize.load();
        const bool sizeCached = WarcraftHelperWideScreen::ClientCache::hwnd.load() == ansiWindow &&
            static_cast<uint32_t>(packed >> 32) == 1600u && static_cast<uint32_t>(packed & 0xFFFFFFFFu) == 900u;
        check(activeBeforeDestroy && sizeCached,
            "PC-05/PC-03 GameWindowControls::Active uses cached attachment state and WM_SIZE populates WideScreen ClientCache");
    }
    DestroyWindow(ansiWindow);UnregisterClassA(ansiType.lpszClassName,ansiType.hInstance);
    GameWindowControlsBridge::smartCast = {}; GameWindowControlsBridge::mapReveal = {};
    check(outerProcSawNcDestroy && !g_window && !g_previous && !g_activeCached.load() && !Active() &&
          scDetachedCount == 1 && mrDetachedCount == 1 &&
          WarcraftHelperWideScreen::ClientCache::hwnd.load() == nullptr,
        "Round 12/M-03 GameWindowControls WM_NCDESTROY preserves outer subclass chain, clears cached state, and notifies bridge detach callbacks");
    KillTimer(nullptr,g_timer);g_timer=0;GameWindowControlsBridge::owner=0;if(g_stop)CloseHandle(g_stop);if(g_marker)CloseHandle(g_marker);g_stop=g_marker=nullptr;
    return failures?1:0;
}

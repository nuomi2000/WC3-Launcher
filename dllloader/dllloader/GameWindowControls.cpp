#define NOMINMAX
#include "GameWindowControls.h"
#include "GameWindowControlsBridge.h"
#include "GameWindowRepair.h"
#include "GameOptWideScreen.h"
#include "AssistGameMemory.h"
#include "GameChatState.h"
#include "SmartCastSyntheticInput.h"
#include "WarcraftTextInput.h"
#include <cstring>
#include <array>
#include <string>
namespace GameWindowControls {
namespace {
Settings g_settings;Callbacks g_callbacks;DWORD g_thread=0;UINT_PTR g_timer=0;
HANDLE g_marker=nullptr;
HANDLE g_stop=nullptr;
std::atomic<HWND> g_watchWindow{nullptr};
std::atomic<bool> g_activeCached{false};
SRWLOCK g_clipLock=SRWLOCK_INIT;
HWND g_window=nullptr,g_modeWindow=nullptr;WNDPROC g_previous=nullptr;
bool g_mouse=false,g_pause=false,g_repairing=false,g_clipOwned=false,g_autoApplied=false,g_clipYielded=false,g_windowUnicode=false;
unsigned g_pendingDisplayReconcileTicks=0;
bool g_hasTrackedDisplay=false;
HMONITOR g_trackedMonitor=nullptr;
RECT g_trackedMonitorRect{},g_trackedWorkRect{};
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif
uint32_t g_inputGen=0;
HANDLE NextInputGen() noexcept {
    g_inputGen=(g_inputGen>=0x7FFFFFFFu)?1u:(g_inputGen+1u);
    return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(g_inputGen));
}
void BumpInputGen(HWND window) noexcept {
    if(window&&IsWindow(window))SetPropW(window,InputGenProperty,NextInputGen());
}
int64_t DefaultNowUs() noexcept {
    static const LARGE_INTEGER freq=[]{LARGE_INTEGER f{};QueryPerformanceFrequency(&f);return f;}();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if(freq.QuadPart<=0)return static_cast<int64_t>(GetTickCount64())*1000;
    return (now.QuadPart/freq.QuadPart)*1000000+((now.QuadPart%freq.QuadPart)*1000000)/freq.QuadPart;
}
int64_t(*g_nowUs)()=DefaultNowUs;
constexpr int64_t kMouseCoalesceUs=4000;
struct PendingMouseMove {bool active=false;HWND window=nullptr;WPARAM wParam=0;LPARAM lParam=0;};
PendingMouseMove g_pendingMove{};
bool g_hasForwardedMove=false,g_flushingMove=false;
bool g_hasPrimaryFrame=false,g_hasAnyFrame=false;
WPARAM g_lastMoveWParam=0;
LPARAM g_lastMoveLParam=0;
int64_t g_lastMoveUs=0;
int64_t g_lastPrimaryFrameUs=0,g_lastFrameUs=0,g_lastFrameIntervalUs=kMouseCoalesceUs;
int g_clientWidth=0,g_clientHeight=0;
GameWindowRepair::AsyncRepair g_pendingRepair{};
struct SuppressCharState {bool active=false;uint8_t scanCode=0;DWORD tick=0;};
SuppressCharState g_suppressChar{};
constexpr DWORD kSuppressCharWindowMs=50u;
void ResetSuppressChar() noexcept {g_suppressChar={};}
void ArmSuppressChar(LPARAM flags) noexcept {
    g_suppressChar.active=true;
    g_suppressChar.scanCode=static_cast<uint8_t>((static_cast<uintptr_t>(flags)>>16)&0xFFu);
    g_suppressChar.tick=GetTickCount();
}
bool HasRecentFrame() noexcept {
    if(!g_hasAnyFrame)return false;
    const int64_t now=g_nowUs();
    return now>=g_lastFrameUs&&(now-g_lastFrameUs)<250000;
}
void NotifyBridgeAttached(){
    if(GameWindowControlsBridge::smartCast.onBridgeAttached)GameWindowControlsBridge::smartCast.onBridgeAttached();
    if(GameWindowControlsBridge::mapReveal.onBridgeAttached)GameWindowControlsBridge::mapReveal.onBridgeAttached();
}
void NotifyBridgeDetached(){
    if(GameWindowControlsBridge::smartCast.onBridgeDetached)GameWindowControlsBridge::smartCast.onBridgeDetached();
    if(GameWindowControlsBridge::mapReveal.onBridgeDetached)GameWindowControlsBridge::mapReveal.onBridgeDetached();
}
bool RepairInternal(HWND window,bool requireForeground);
void ResetMouseCoalesce() noexcept {
    g_pendingMove={};g_hasForwardedMove=false;
    g_hasPrimaryFrame=false;g_hasAnyFrame=false;
    g_lastMoveWParam=0;g_lastMoveLParam=0;g_lastMoveUs=0;
    g_lastPrimaryFrameUs=0;g_lastFrameUs=0;g_lastFrameIntervalUs=kMouseCoalesceUs;
    g_clientWidth=0;g_clientHeight=0;
}
LONG_PTR GetWindowProc(HWND window,bool unicode){return unicode?GetWindowLongPtrW(window,GWLP_WNDPROC):GetWindowLongPtrA(window,GWLP_WNDPROC);}
LONG_PTR SetWindowProc(HWND window,bool unicode,LONG_PTR proc){return unicode?SetWindowLongPtrW(window,GWLP_WNDPROC,proc):SetWindowLongPtrA(window,GWLP_WNDPROC,proc);}
LRESULT CallPreviousProc(WNDPROC previous,HWND window,bool unicode,UINT message,WPARAM key,LPARAM flags){return unicode?CallWindowProcW(previous,window,message,key,flags):CallWindowProcA(previous,window,message,key,flags);}
LRESULT DefaultProc(HWND window,bool unicode,UINT message,WPARAM key,LPARAM flags){return unicode?DefWindowProcW(window,message,key,flags):DefWindowProcA(window,message,key,flags);}
void FlushPendingMouseMove(){
    if(g_flushingMove||!g_pendingMove.active||!g_thread||g_thread!=GetCurrentThreadId())return;
    if(g_pendingMove.window!=g_window||!g_previous){g_pendingMove.active=false;return;}
    const auto pending=g_pendingMove;
    g_pendingMove.active=false;
    g_hasForwardedMove=true;
    g_lastMoveWParam=pending.wParam;
    g_lastMoveLParam=pending.lParam;
    g_lastMoveUs=g_nowUs();
    struct Guard{Guard(){g_flushingMove=true;}~Guard(){g_flushingMove=false;}}guard;
    CallPreviousProc(g_previous,pending.window,g_windowUnicode,WM_MOUSEMOVE,pending.wParam,pending.lParam);
}
void FlushPendingMouseMoveOnFrame(uint8_t source){
    if(!g_thread||g_thread!=GetCurrentThreadId())return;
    const int64_t now=g_nowUs();
    if(source==1u){
        g_lastFrameIntervalUs=(g_hasPrimaryFrame&&now>=g_lastPrimaryFrameUs)?(now-g_lastPrimaryFrameUs):kMouseCoalesceUs;
        g_lastPrimaryFrameUs=now;
        g_lastFrameUs=now;
        g_hasPrimaryFrame=true;
        g_hasAnyFrame=true;
    }else{
        // Secondary hook (DrawCallHook): ignore when RenderHook (source 1) drove this frame recently
        // so dual hooks in one frame cannot distort the measured frame interval.
        if(g_hasPrimaryFrame&&(now-g_lastPrimaryFrameUs)<250000)return;
        g_lastFrameIntervalUs=(g_hasAnyFrame&&now>=g_lastFrameUs)?(now-g_lastFrameUs):kMouseCoalesceUs;
        g_lastFrameUs=now;
        g_hasAnyFrame=true;
    }
    if(!g_pendingMove.active)return;
    // Low/monitor FPS (60-240Hz, frame interval >= 4ms): flush immediately at every frame boundary (zero frame latency).
    // High FPS (>250Hz, e.g. 300-1200 FPS): keep coalescing capped at 250Hz (>= 4ms since last forward).
    if(g_lastFrameIntervalUs>=kMouseCoalesceUs||!g_hasForwardedMove||(now-g_lastMoveUs)>=kMouseCoalesceUs){
        FlushPendingMouseMove();
    }
}
RECT g_previousClip{},g_writtenClip{};
WfeSource::GameImage g_image;
void ObserveForeground();
bool Owner(){return g_thread&&g_thread==GetCurrentThreadId();}
bool OwnWindow(HWND window){DWORD pid=0;return window&&IsWindow(window)&&GetWindowThreadProcessId(window,&pid)==g_thread&&pid==GetCurrentProcessId();}
bool TopLevelWrapper(HWND window){
    if(!OwnWindow(window)||(GetWindowLongPtrW(window,GWL_STYLE)&WS_CHILD))return false;
    wchar_t name[64]{};
    return GetClassNameW(window,name,_countof(name))&&wcscmp(name,L"Black Warcraft III")==0;
}
HWND ModeWindow(HWND window){
    if(!OwnWindow(window))return nullptr;
    if(!(GetWindowLongPtrW(window,GWL_STYLE)&WS_CHILD))return window;
    const auto parent=GetParent(window),root=GetAncestor(window,GA_ROOT);
    return parent&&parent==root&&TopLevelWrapper(root)?root:nullptr;
}
bool MatchesForeground(HWND window,HWND foreground){const auto root=GetAncestor(window,GA_ROOT);return root&&IsWindowVisible(window)&&!IsIconic(root)&&foreground==root;}
bool VisibleForeground(HWND window){return MatchesForeground(window,GetForegroundWindow());}
bool Foreground(HWND window){return OwnWindow(window)&&VisibleForeground(window);}
bool(*g_foreground)(HWND)=Foreground;
bool(*g_watchForeground)(HWND)=VisibleForeground;
decltype(&GetClipCursor) g_getClip=GetClipCursor;
decltype(&ClipCursor) g_clip=ClipCursor;
decltype(&GetAsyncKeyState) g_key=GetAsyncKeyState;
bool Equal(const RECT& a,const RECT& b){return a.left==b.left&&a.top==b.top&&a.right==b.right&&a.bottom==b.bottom;}
struct ClipGuard{bool held=TryAcquireSRWLockExclusive(&g_clipLock)!=FALSE;~ClipGuard(){if(held)ReleaseSRWLockExclusive(&g_clipLock);}};
void ReleaseClipLocked(){
    if(!g_clipOwned)return;RECT current{};
    if(!g_getClip(&current))return;
    if(Equal(current,g_writtenClip)&&!g_clip(&g_previousClip))return;
    g_clipOwned=false;
}
void ReleaseClip(){ClipGuard guard;if(guard.held)ReleaseClipLocked();}
void ObserveForeground(){if(!g_watchForeground(g_watchWindow.load(std::memory_order_acquire)))ReleaseClip();}
DWORD WINAPI WatchForeground(void*){
    while(WaitForSingleObject(g_stop,50)==WAIT_TIMEOUT)ObserveForeground();
    ReleaseClip();return 0;
}
void Clip(){
    ClipGuard guard;if(!guard.held)return;
    if(!g_mouse||!g_foreground(g_window)){ReleaseClipLocked();g_clipYielded=false;return;}
    if(g_clipYielded)return;
    RECT current{},rect{};POINT start{},end{};
    if(!g_getClip(&current)||!GetClientRect(g_window,&rect))return;
    if(g_clipOwned&&!Equal(current,g_writtenClip)){g_clipOwned=false;g_clipYielded=true;return;}
    start={rect.left,rect.top};end={rect.right,rect.bottom};
    if(!ClientToScreen(g_window,&start)||!ClientToScreen(g_window,&end))return;
    rect={start.x,start.y,end.x,end.y};if(rect.right<=rect.left||rect.bottom<=rect.top)return;
    if(g_clipOwned&&Equal(current,rect))return;
    if(!g_clipOwned)g_previousClip=current;
    if(g_clip(&rect)){g_writtenClip=rect;g_clipOwned=true;}
}
bool SinglePlayer(){
    using namespace WfeSource;uint32_t mode=0,replay=0;
    if(!g_image.base)return false;
    uintptr_t tls=Memory::FastValue<uintptr_t>(g_image.Address(0xBE3740,sizeof(uintptr_t)));
    if(!tls){
        DWORD tlsIdx=0;
        if(Memory::FastRead(g_image.Address(0xBB8628,sizeof(DWORD)),tlsIdx)&&tlsIdx!=TLS_OUT_OF_INDEXES)
            tls=reinterpret_cast<uintptr_t>(TlsGetValue(tlsIdx));
    }
    const auto node=Memory::FastValue<uintptr_t>(Memory::Add(tls,0x34));
    const auto container=Memory::FastValue<uintptr_t>(Memory::Add(node,0x10));
    const auto netData=Memory::FastValue<uintptr_t>(Memory::Add(container,8));
    return netData&&Memory::FastRead(Memory::Add(netData,0x2288),mode)&&mode==0x4C4F4F50&&
        Memory::FastRead(Memory::Add(netData,0x610),replay)&&replay!=1;
}
bool ToggleMouse(){if(!Owner())return false;g_mouse=!g_mouse;g_clipYielded=false;Clip();return true;}
bool TogglePause(){if(!Owner())return false;g_pause=!g_pause;return true;}
bool PauseDisabled(){return Owner()&&g_pause;}
void Reset(){if(Owner()){g_mouse=g_settings.mouseLock;g_pause=g_settings.disablePause;g_clipYielded=false;Clip();}}
LRESULT Request(HWND window,LPARAM value){
    if(!Owner()||window!=g_window||!value)return 0;
    COPYDATASTRUCT copy{};std::array<uint32_t,3> request{};
    if(!WfeSource::Memory::Read(static_cast<uintptr_t>(value),copy)||copy.dwData!=Protocol||copy.cbData!=sizeof(request)||
        !WfeSource::Memory::Read(reinterpret_cast<uintptr_t>(copy.lpData),request)||request[0]!=1)return 0;
    switch(static_cast<Command>(request[1])){
    case Command::Query:return Protocol;
    case Command::Status:{if(request[2])return 0;const auto state=g_callbacks.status?g_callbacks.status():0;if(state&32u)return 0;return StatusSignature|(g_mouse?1u:0u)|(g_pause?2u:0u)|(state&0x1Cu);}
    case Command::Repair:return RepairInternal(window,false)?Protocol:0;
    case Command::MouseLock:if(request[2]>1)return 0;g_mouse=request[2]!=0;g_clipYielded=false;Clip();return Protocol;
    case Command::BackgroundPause:if(request[2]>1)return 0;g_pause=request[2]!=0;return Protocol;
    case Command::ToggleFullscreen:{const auto target=ModeWindow(window);return target&&g_callbacks.fullscreen&&g_callbacks.fullscreen(target)?Protocol:0;}
    case Command::ReloadSettings:{
        if(request[2]||!g_callbacks.reload)return 0;
        if(g_callbacks.status&&(g_callbacks.status()&32u))return static_cast<uint32_t>(ReloadResult::Busy);
        const auto res=g_callbacks.reload();
        if(res!=0&&res!=static_cast<uint32_t>(ReloadResult::Busy))BumpInputGen(window);
        return res;
    }
    case Command::SettingsStatus:return !request[2]&&g_callbacks.reloadStatus?g_callbacks.reloadStatus():0;
    case Command::InputKeyAvailable:
        if(!g_callbacks.inputKey||!(request[2]&255u)||(request[2]&~0xFFFu)||
            (g_callbacks.status&&(g_callbacks.status()&32u)))return 0;
        return g_callbacks.inputKey(request[2]);
    default:return 0;
    }
}
constexpr const wchar_t* PrevProcProperty=L"SodaFat.WindowControls.PrevProc";
constexpr const wchar_t* PrevUnicodeProperty=L"SodaFat.WindowControls.PrevUnicode";
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM key,LPARAM flags){
    if(window!=g_window||!Owner()||!g_previous){
        const auto savedPrev=reinterpret_cast<WNDPROC>(GetPropW(window,PrevProcProperty));
        if(savedPrev){
            const bool savedUnicode=GetPropW(window,PrevUnicodeProperty)==reinterpret_cast<HANDLE>(2);
            if(message==WM_NCDESTROY){
                if(GetWindowProc(window,savedUnicode)==reinterpret_cast<LONG_PTR>(WindowProc)){
                    SetWindowProc(window,savedUnicode,reinterpret_cast<LONG_PTR>(savedPrev));
                }
                RemovePropW(window,PrevProcProperty);
                RemovePropW(window,PrevUnicodeProperty);
                RemovePropW(window,OwnerProperty);
                RemovePropW(window,InputGenProperty);
            }
            return CallPreviousProc(savedPrev,window,savedUnicode,message,key,flags);
        }
        return DefaultProc(window,IsWindowUnicode(window)!=FALSE,message,key,flags);
    }
    // M-02: Zero-overhead fast path for high-frequency passive messages.
    if(message==WM_SETCURSOR||message==WM_NCHITTEST||message==WM_INPUT){
        return CallPreviousProc(g_previous,window,g_windowUnicode,message,key,flags);
    }
    if(message==WM_NCMOUSEMOVE){
        if(g_pendingMove.active){
            FlushPendingMouseMove();
            if(window!=g_window||!g_previous)return 0;
        }
        return CallPreviousProc(g_previous,window,g_windowUnicode,message,key,flags);
    }
    // M-02: Zero-visual-latency WM_MOUSEMOVE coalescing with edge-scroll, button-state,
    // and active-frame-boundary guards (never coalesce without a recent RenderHook/DrawCallHook frame).
    if(message==WM_MOUSEMOVE){
        const int64_t now=g_nowUs();
        const bool frameDriven=g_hasAnyFrame&&now>=g_lastFrameUs&&(now-g_lastFrameUs)<250000;
        if(frameDriven){
            const bool withinWindow=g_hasForwardedMove&&(now-g_lastMoveUs)<kMouseCoalesceUs;
            if(withinWindow&&key==g_lastMoveWParam&&flags==g_lastMoveLParam){
                g_pendingMove.active=false;
                return 0;
            }
            if(g_clientWidth<=0||g_clientHeight<=0){
                RECT cr{};
                if(GetClientRect(window,&cr)){
                    g_clientWidth=cr.right-cr.left;
                    g_clientHeight=cr.bottom-cr.top;
                }
            }
            const int mx=static_cast<int>(static_cast<short>(LOWORD(flags)));
            const int my=static_cast<int>(static_cast<short>(HIWORD(flags)));
            const bool inEdgeBand=(g_clientWidth<=0||g_clientHeight<=0)||
                mx<=4||mx>=g_clientWidth-5||my<=4||my>=g_clientHeight-5;
            const bool buttonsChanged=!g_hasForwardedMove||key!=g_lastMoveWParam;
            if(!inEdgeBand&&!buttonsChanged&&withinWindow){
                g_pendingMove={true,window,key,flags};
                return 0;
            }
        }
        g_pendingMove.active=false;
        g_hasForwardedMove=true;
        g_lastMoveWParam=key;
        g_lastMoveLParam=flags;
        g_lastMoveUs=now;
        const LRESULT moveResult=CallPreviousProc(g_previous,window,g_windowUnicode,message,key,flags);
        if(!frameDriven&&GameWindowControlsBridge::smartCast.onPostMessage){
            GameWindowControlsBridge::smartCast.onPostMessage(window,message);
        }
        return moveResult;
    }
    if(g_pendingMove.active){
        switch(message){
        case WM_LBUTTONDOWN:case WM_LBUTTONUP:case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:case WM_RBUTTONUP:case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:case WM_MBUTTONUP:case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN:case WM_XBUTTONUP:case WM_XBUTTONDBLCLK:
        case WM_MOUSEWHEEL:case WM_MOUSEHWHEEL:
        case WM_KEYDOWN:case WM_SYSKEYDOWN:
        case WM_KILLFOCUS:case WM_CANCELMODE:case WM_CAPTURECHANGED:
        case WM_ACTIVATE:case WM_ACTIVATEAPP:case WM_MOUSELEAVE:
            FlushPendingMouseMove();
            if(window!=g_window||!g_previous)return 0;
            break;
        default:
            break;
        }
    }
    if(message==WM_COPYDATA){COPYDATASTRUCT copy{};if(WfeSource::Memory::Read(static_cast<uintptr_t>(flags),copy)&&copy.dwData==Protocol)return Request(window,flags);}
    if(message==WM_NCDESTROY){
        const auto previous=g_previous;
        const bool unicode=g_windowUnicode;
        if(GetWindowProc(window,unicode)==reinterpret_cast<LONG_PTR>(WindowProc)){
            SetWindowProc(window,unicode,reinterpret_cast<LONG_PTR>(previous));
        }
        GameWindowRepair::CancelAsync(g_pendingRepair);
        ResetMouseCoalesce();
        ResetSuppressChar();
        WarcraftTextInput::ResetState();
        WarcraftHelperWideScreen::InvalidateClientSize(window);
        if(GameWindowControlsBridge::smartCast.onFocusLoss)GameWindowControlsBridge::smartCast.onFocusLoss(WM_CANCELMODE,0);
        if(GameWindowControlsBridge::unitInfo.onFocusLoss)GameWindowControlsBridge::unitInfo.onFocusLoss(window,message,key);
        g_activeCached.store(false,std::memory_order_release);
        g_watchWindow.store(nullptr,std::memory_order_release);
        ReleaseClip();
        RemovePropW(window,PrevProcProperty);
        RemovePropW(window,PrevUnicodeProperty);
        RemovePropW(window,OwnerProperty);
        RemovePropW(window,InputGenProperty);
        g_window=nullptr;g_modeWindow=nullptr;g_previous=nullptr;g_windowUnicode=false;g_autoApplied=false;g_pendingDisplayReconcileTicks=0;g_hasTrackedDisplay=false;g_trackedMonitor=nullptr;
        NotifyBridgeDetached();
        return CallPreviousProc(previous,window,unicode,message,key,flags);
    }
    if(message==WM_SIZE&&key!=SIZE_MINIMIZED){
        g_clientWidth=static_cast<int>(LOWORD(flags));
        g_clientHeight=static_cast<int>(HIWORD(flags));
        WarcraftHelperWideScreen::NotifyClientSize(window,g_clientWidth,g_clientHeight);
    }
    if(message==WM_CHAR||message==WM_DEADCHAR||message==WM_SYSCHAR||message==WM_SYSDEADCHAR){
        if(g_suppressChar.active){
            const DWORD age=static_cast<DWORD>(GetTickCount()-g_suppressChar.tick);
            const uint8_t scan=static_cast<uint8_t>((static_cast<uintptr_t>(flags)>>16)&0xFFu);
            if(age<=kSuppressCharWindowMs&&scan==g_suppressChar.scanCode){
                g_suppressChar.active=false;
                return 0;
            }
            if(age>kSuppressCharWindowMs)g_suppressChar.active=false;
        }
    }
    const bool lost=(message==WM_ACTIVATEAPP&&!key)||(message==WM_ACTIVATE&&LOWORD(key)==WA_INACTIVE)||message==WM_KILLFOCUS;
    if((lost||message==WM_CANCELMODE)&&GameWindowControlsBridge::smartCast.onFocusLoss){
        GameWindowControlsBridge::smartCast.onFocusLoss(message,key);
    }
    const UINT origMessage=message;
    const WPARAM origKey=key;
    const LPARAM origFlags=flags;
    const bool origKeyDown=(origMessage==WM_KEYDOWN||origMessage==WM_SYSKEYDOWN);
    bool keyRewritten=false;
    const bool smartCastRelevant=(message==WM_KEYDOWN||message==WM_KEYUP||message==WM_SYSKEYDOWN||message==WM_SYSKEYUP||
        message==WM_LBUTTONDOWN||message==WM_RBUTTONDOWN||message==WM_MBUTTONDOWN||message>=0xC000u);
    if(smartCastRelevant&&GameWindowControlsBridge::smartCast.onMessage){
        if(GameWindowControlsBridge::smartCast.onMessage(window,message,key,flags)){
            if(origKeyDown)ArmSuppressChar(origFlags);
            return 0;
        }
        if(window!=g_window||!g_previous)return 0;
        if(origKeyDown&&(key!=origKey||message!=origMessage)){
            keyRewritten=true;
            ArmSuppressChar(origFlags);
        }
    }
    if((message==WM_KEYDOWN||message==WM_KEYUP)&&GameWindowControlsBridge::mapReveal.onKey&&
        GameWindowControlsBridge::mapReveal.onKey(window,message,key,flags)){
        if(origKeyDown)ArmSuppressChar(origFlags);
        return 0;
    }
    const bool keyboardMsg = message==WM_KEYDOWN||message==WM_SYSKEYDOWN||message==WM_KEYUP||message==WM_SYSKEYUP;
    const bool syntheticKey = keyboardMsg &&
        ((g_callbacks.wfeActive&&g_callbacks.wfeActive())
            ? SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(window,message,key,flags)
            : SmartCastSyntheticInput::ConsumeIfSynthetic(window,message,key,flags));
    if(!syntheticKey&&message==WM_KEYDOWN&&key==VK_F7&&g_settings.repairF7&&!(flags&(LPARAM{1}<<30))&&
        !((g_key(VK_CONTROL)|g_key(VK_MENU)|g_key(VK_SHIFT)|g_key(VK_LWIN)|g_key(VK_RWIN))&0x8000)&&
        !(g_callbacks.reserves&&g_callbacks.reserves(window,message,key,flags))&&Repair(window)){
        ArmSuppressChar(origFlags);
        return 0;
    }
    if(!syntheticKey&&(message==WM_KEYDOWN||message==WM_SYSKEYDOWN)&&g_settings.reloadKey&&g_callbacks.reload&&!(flags&(LPARAM{1}<<30))&&
        key==(g_settings.reloadKey&0xFFu)&&!((g_key(VK_LWIN)|g_key(VK_RWIN))&0x8000)&&
        !(g_image.base!=0&&GameChatState::Query(g_image.base).Open())){
        const uint32_t mods=((g_key(VK_CONTROL)&0x8000)?1u:0u)|((g_key(VK_MENU)&0x8000)?2u:0u)|((g_key(VK_SHIFT)&0x8000)?4u:0u);
        if(mods==((g_settings.reloadKey>>8)&7u)&&!(g_callbacks.reserves&&g_callbacks.reserves(window,message,key,flags))){
            const auto res=g_callbacks.reload();
            if(res!=0&&res!=static_cast<uint32_t>(ReloadResult::Busy))BumpInputGen(window);
            ArmSuppressChar(origFlags);
            return 0;
        }
    }
    if(!syntheticKey&&(message==WM_KEYDOWN||message==WM_SYSKEYDOWN)&&
        GameWindowControlsBridge::unitInfo.onKeyDown&&
        GameWindowControlsBridge::unitInfo.onKeyDown(window,message,key,flags)){
        ArmSuppressChar(origFlags);
        return 0;
    }
    if(origKeyDown&&!keyRewritten){
        g_suppressChar.active=false;
    }
    if(message==WM_DISPLAYCHANGE||message==WM_DPICHANGED){
        ReleaseClip();
        g_clipYielded=false;
        g_pendingDisplayReconcileTicks=2;
    }
    if((lost||message==WM_CANCELMODE||message==WM_DESTROY)&&GameWindowControlsBridge::unitInfo.onFocusLoss){
        GameWindowControlsBridge::unitInfo.onFocusLoss(window,message,key);
    }
    if(lost)ReleaseClip();
    if(g_pause&&lost&&!(g_callbacks.wfeActive&&g_callbacks.wfeActive())&&SinglePlayer())return 0;
    LRESULT textResult=0;
    if(WarcraftTextInput::FilterMessage(window,message,key,flags,textResult))return textResult;
    const LRESULT result=CallPreviousProc(g_previous,window,g_windowUnicode,message,key,flags);
    if(smartCastRelevant&&GameWindowControlsBridge::smartCast.onPostMessage){
        GameWindowControlsBridge::smartCast.onPostMessage(window,message);
    }
    return result;
}
BOOL CALLBACK Find(HWND window,LPARAM output){
    if(!OwnWindow(window))return TRUE;wchar_t name[64]{};
    if(GetClassNameW(window,name,_countof(name))&&wcscmp(name,L"Warcraft III")==0&&ModeWindow(window)){*reinterpret_cast<HWND*>(output)=window;return FALSE;}return TRUE;
}
BOOL CALLBACK FindTop(HWND window,LPARAM output){
    if(!Find(window,output))return FALSE;
    if(TopLevelWrapper(window)){
        EnumChildWindows(window,Find,output);if(*reinterpret_cast<HWND*>(output))return FALSE;
    }
    return TRUE;
}
void CALLBACK Tick(HWND,UINT,UINT_PTR timer,DWORD){
    if(!Owner()||timer!=g_timer)return;
    if(GameWindowControlsBridge::platformPlayerName.onTick)GameWindowControlsBridge::platformPlayerName.onTick();
    bool smartCastTicked=false;
    struct EnsureSmartCastTick {
        bool& ticked;
        ~EnsureSmartCastTick(){
            if(!ticked&&GameWindowControlsBridge::smartCast.onTick){
                ticked=true;
                GameWindowControlsBridge::smartCast.onTick();
            }
        }
    } ensureSmartCastTick{smartCastTicked};
    const auto currentMode=OwnWindow(g_window)?ModeWindow(g_window):nullptr;
    if(g_window&&currentMode&&currentMode!=g_modeWindow&&GetPropW(g_window,OwnerProperty)==reinterpret_cast<HANDLE>(static_cast<uintptr_t>(Protocol))){
        g_modeWindow=currentMode;g_autoApplied=false;
    } else if(!OwnWindow(g_window)||currentMode!=g_modeWindow||GetPropW(g_window,OwnerProperty)!=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(Protocol))){
        const bool wasAttached=(g_window!=nullptr&&g_previous!=nullptr);
        HWND unhookedOld=nullptr;
        if(g_window&&g_previous&&OwnWindow(g_window)){
            if(GetWindowProc(g_window,g_windowUnicode)==reinterpret_cast<LONG_PTR>(WindowProc)){
                SetWindowProc(g_window,g_windowUnicode,reinterpret_cast<LONG_PTR>(g_previous));
                RemovePropW(g_window,PrevProcProperty);
                RemovePropW(g_window,PrevUnicodeProperty);
            } else {
                unhookedOld=g_window;
            }
            if(GetPropW(g_window,OwnerProperty)==reinterpret_cast<HANDLE>(static_cast<uintptr_t>(Protocol))){
                RemovePropW(g_window,OwnerProperty);
            }
            RemovePropW(g_window,InputGenProperty);
        }
        GameWindowRepair::CancelAsync(g_pendingRepair);
        ResetMouseCoalesce();
        ResetSuppressChar();
        WarcraftTextInput::ResetState();
        WarcraftHelperWideScreen::InvalidateClientSize(g_window);
        g_activeCached.store(false,std::memory_order_release);
        g_watchWindow.store(nullptr,std::memory_order_release);
        ReleaseClip();g_window=nullptr;g_modeWindow=nullptr;g_previous=nullptr;g_windowUnicode=false;g_autoApplied=false;g_pendingDisplayReconcileTicks=0;g_hasTrackedDisplay=false;g_trackedMonitor=nullptr;
        HWND window=nullptr;EnumWindows(FindTop,reinterpret_cast<LPARAM>(&window));
        const auto modeWindow=ModeWindow(window);
        if(!window||!modeWindow||window==unhookedOld){
            if(wasAttached)NotifyBridgeDetached();
            return;
        }
        const auto existingPrev=reinterpret_cast<WNDPROC>(GetPropW(window,PrevProcProperty));
        WNDPROC attachedPrev=existingPrev;
        bool unicode=false;
        if(existingPrev){
            unicode=GetPropW(window,PrevUnicodeProperty)==reinterpret_cast<HANDLE>(2);
            if(!SetPropW(window,OwnerProperty,reinterpret_cast<HANDLE>(static_cast<uintptr_t>(Protocol)))){
                if(wasAttached)NotifyBridgeDetached();
                return;
            }
        } else {
            unicode=IsWindowUnicode(window)!=FALSE;
            SetLastError(0);const auto previous=SetWindowProc(window,unicode,reinterpret_cast<LONG_PTR>(WindowProc));
            if(!previous&&GetLastError()){
                if(wasAttached)NotifyBridgeDetached();
                return;
            }
            if(!SetPropW(window,PrevProcProperty,reinterpret_cast<HANDLE>(previous))||
               !SetPropW(window,PrevUnicodeProperty,reinterpret_cast<HANDLE>(unicode?2:1))||
               !SetPropW(window,OwnerProperty,reinterpret_cast<HANDLE>(static_cast<uintptr_t>(Protocol)))){
                RemovePropW(window,PrevProcProperty);
                RemovePropW(window,PrevUnicodeProperty);
                RemovePropW(window,OwnerProperty);
                RemovePropW(window,InputGenProperty);
                SetWindowProc(window,unicode,previous);
                if(wasAttached)NotifyBridgeDetached();
                return;
            }
            attachedPrev=reinterpret_cast<WNDPROC>(previous);
        }
        SetPropW(window,InputGenProperty,NextInputGen());
        g_window=window;g_modeWindow=modeWindow;g_previous=attachedPrev;g_windowUnicode=unicode;
        g_watchWindow.store(window,std::memory_order_release);
        g_activeCached.store(true,std::memory_order_release);
        NotifyBridgeAttached();
        smartCastTicked=true;
        if(GameWindowControlsBridge::smartCast.onTick)GameWindowControlsBridge::smartCast.onTick();
    }
    g_activeCached.store(g_window!=nullptr&&g_modeWindow!=nullptr&&g_previous!=nullptr,std::memory_order_release);
    if(!smartCastTicked&&GameWindowControlsBridge::smartCast.onTick){
        smartCastTicked=true;
        GameWindowControlsBridge::smartCast.onTick();
    }
    if(g_window){
        RECT cr{};
        if(GetClientRect(g_window,&cr)){
            g_clientWidth=cr.right-cr.left;
            g_clientHeight=cr.bottom-cr.top;
            WarcraftHelperWideScreen::NotifyClientSize(g_window,g_clientWidth,g_clientHeight);
        }
        if(g_pendingMove.active)FlushPendingMouseMove();
    }
    if(WarcraftTextInput::HasPending())WarcraftTextInput::PumpPending(g_window);
    if(!g_autoApplied&&IsWindowVisible(g_window)&&IsWindowVisible(g_modeWindow)){
        if(g_settings.layout.mode!=0&&g_callbacks.startup)g_autoApplied=g_callbacks.startup(g_modeWindow,g_settings.layout);
        else if(!g_settings.autoFullscreen)g_autoApplied=true;
        else if(g_callbacks.ensureFullscreen)g_autoApplied=g_callbacks.ensureFullscreen(g_modeWindow);
        else if(g_settings.autoFullscreen&&g_callbacks.fullscreen){
            const auto style=GetWindowLongPtrW(g_modeWindow,GWL_STYLE);
            g_autoApplied=!(style&(WS_CAPTION|WS_THICKFRAME))||g_callbacks.fullscreen(g_modeWindow);
        }
    }
    if(g_modeWindow&&IsWindowVisible(g_modeWindow)&&!IsIconic(g_modeWindow)){
        const HMONITOR currentMon=MonitorFromWindow(g_modeWindow,MONITOR_DEFAULTTONEAREST);
        MONITORINFO monInfo{sizeof(MONITORINFO)};
        if(currentMon&&GetMonitorInfoW(currentMon,&monInfo)){
            if(g_hasTrackedDisplay&&(currentMon!=g_trackedMonitor||!Equal(monInfo.rcMonitor,g_trackedMonitorRect)||!Equal(monInfo.rcWork,g_trackedWorkRect))){
                ReleaseClip();
                g_clipYielded=false;
                if(g_pendingDisplayReconcileTicks==0)g_pendingDisplayReconcileTicks=2;
            }
            g_trackedMonitor=currentMon;
            g_trackedMonitorRect=monInfo.rcMonitor;
            g_trackedWorkRect=monInfo.rcWork;
            g_hasTrackedDisplay=true;
        }
    }
    if(g_pendingDisplayReconcileTicks>0){
        if(g_modeWindow&&IsWindowVisible(g_modeWindow)&&!IsIconic(g_modeWindow)){
            if(--g_pendingDisplayReconcileTicks==0){
                if(g_callbacks.reconcileDisplay)g_callbacks.reconcileDisplay(g_modeWindow);
                else if(g_settings.autoFullscreen&&g_callbacks.ensureFullscreen)g_callbacks.ensureFullscreen(g_modeWindow);
                g_clipYielded=false;
                Clip();
            }
        }
        return;
    }
    Clip();
}
void DispatchRepairSize(HWND window,int width,int height){
    if(Owner()&&window==g_window&&g_previous){
        CallPreviousProc(g_previous,window,g_windowUnicode,WM_SIZE,SIZE_RESTORED,MAKELPARAM(width,height));
    }
}
void OnAsyncRepairFinished(bool restored){
    if(restored&&Owner()&&g_window&&g_foreground(g_window))Clip();
}
void CALLBACK AsyncRepairTimer(HWND,UINT,UINT_PTR timer,DWORD){
    if(!Owner()){
        KillTimer(nullptr,timer);
        return;
    }
    if(g_repairing)return;
    struct Guard{Guard(){g_repairing=true;}~Guard(){g_repairing=false;}}guard;
    GameWindowRepair::CompleteAsync(g_pendingRepair,timer);
}
bool RepairEligible(HWND window,bool requireForeground){
    if(requireForeground)return g_foreground(window);
    const auto root=GetAncestor(window,GA_ROOT);
    return OwnWindow(window)&&root&&((IsWindowVisible(window)&&!IsIconic(root))||(g_foreground!=Foreground&&g_foreground(window)));
}
bool RepairInternal(HWND window,bool requireForeground){
    const auto target=ModeWindow(window);
    if(!Owner()||window!=g_window||!target||target!=g_modeWindow||g_repairing||g_pendingRepair.active||!RepairEligible(window,requireForeground))return false;
    struct Guard{Guard(){g_repairing=true;}~Guard(){g_repairing=false;}}guard;
    if(GameWindowRepair::TryApplyZeroFlicker(window,DispatchRepairSize)){
        if(g_foreground(window))Clip();
        return true;
    }
    return GameWindowRepair::BeginAsync(
        g_pendingRepair,target,window,
        [](HWND value){return OwnWindow(value)&&value==g_modeWindow;},
        AsyncRepairTimer,DispatchRepairSize,OnAsyncRepairFinished);
}
}
// Hot-path Active() uses cached attachment state refreshed on attach, detach,
// WM_NCDESTROY, and every 100ms Tick() instead of calling GetPropW + ModeWindow per message.
bool Active(){return Owner()&&g_timer!=0&&g_activeCached.load(std::memory_order_acquire)&&g_window!=nullptr&&g_modeWindow!=nullptr&&g_previous!=nullptr;}
bool Update(const Settings& settings){
    if(!Owner()||!g_timer||!settings.layout.Valid()||g_repairing)return false;
    // The foreground observer only shares clip state, never the settings object.
    if(g_settings.mouseLock!=settings.mouseLock){g_mouse=settings.mouseLock;g_clipYielded=false;}
    if(g_settings.disablePause!=settings.disablePause)g_pause=settings.disablePause;
    if(g_settings.autoFullscreen!=settings.autoFullscreen||g_settings.layout.mode!=settings.layout.mode||
        g_settings.layout.width!=settings.layout.width||g_settings.layout.height!=settings.layout.height||
        g_settings.layout.x!=settings.layout.x||g_settings.layout.y!=settings.layout.y||g_settings.layout.customPosition!=settings.layout.customPosition){
        GameWindowRepair::CancelAsync(g_pendingRepair);
        g_autoApplied=false;
    }
    g_settings=settings;if(g_window)BumpInputGen(g_window);Clip();return true;
}
void RequestStop(){
    if(Owner())GameWindowRepair::CancelAsync(g_pendingRepair);
    if(g_stop)SetEvent(g_stop);
}
void Announce(){
    if(g_marker)return;const auto name=std::wstring(L"Local\\SodaFat.SharedWindowControls_")+std::to_wstring(GetCurrentProcessId());
    g_marker=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
}
bool Repair(HWND window){
    return RepairInternal(window,true);
}
const char* Initialize(const Settings& settings,const Callbacks& callbacks){
    if(!settings.layout.Valid())return "Invalid shared startup window";
    if(g_timer)return Owner()?nullptr:"Shared window controls belong to another game thread";
    Announce();if(!g_marker)return "Cannot reserve shared game-window controls";
    g_thread=GetCurrentThreadId();g_settings=settings;g_callbacks=callbacks;g_mouse=settings.mouseLock;g_pause=settings.disablePause;
    g_image=WfeSource::LoadedGame();g_timer=SetTimer(nullptr,0,100,Tick);
    if(!g_timer){g_thread=0;CloseHandle(g_marker);g_marker=nullptr;return "Cannot create shared game-window timer";}
    g_stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!g_stop){KillTimer(nullptr,g_timer);g_timer=0;g_thread=0;CloseHandle(g_marker);g_marker=nullptr;return "Cannot create shared foreground stop event";}
#ifndef GAME_WINDOW_CONTROLS_TESTING
    HANDLE worker=CreateThread(nullptr,0,WatchForeground,nullptr,0,nullptr);
    if(!worker){CloseHandle(g_stop);g_stop=nullptr;KillTimer(nullptr,g_timer);g_timer=0;g_thread=0;CloseHandle(g_marker);g_marker=nullptr;return "Cannot create shared foreground observer";}
    CloseHandle(worker);
#endif
    GameWindowControlsBridge::port={Active,ToggleMouse,TogglePause,PauseDisabled,Reset,FlushPendingMouseMove,FlushPendingMouseMoveOnFrame,HasRecentFrame};
    GameWindowControlsBridge::owner.store(g_thread,std::memory_order_release);
    if(GameWindowControlsBridge::platformPlayerName.onBridgeAttached)GameWindowControlsBridge::platformPlayerName.onBridgeAttached();
    if(GameWindowControlsBridge::smartCast.onTick)GameWindowControlsBridge::smartCast.onTick();
    return nullptr;
}
}

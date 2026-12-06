// No original Game/WFE instruction executes. Native code, window callbacks and
// command methods are first-party fixtures; production routing is unmodified.
#define WFE_SOURCE_AUTOCAST_REAL_WINDOW
#define WFE_SOURCE_INPUT_ROUTING
#define main AutoFixtureMain
#include "AssistSourceAutoCastTests.cpp"
#undef main
#include "../../dllloader/dllloader/AssistSourceWindow.cpp"
#include "../../dllloader/dllloader/AssistSourceUtilities.cpp"
#include "../../dllloader/dllloader/AssistSourceCamera.cpp"
namespace RouteFixture {HWND foreground=nullptr;}
static HWND WINAPI RouteForeground(){return RouteFixture::foreground;}
#define GetForegroundWindow RouteForeground
#define GetKeyState Key
#define GetTickCount Tick
#include "../../dllloader/dllloader/SmartCast.cpp"
#undef GetForegroundWindow
#undef GetKeyState
#undef GetTickCount
#include "../../dllloader/dllloader/AssistSourceRuntime.cpp"

namespace RouteFixture {
unsigned nativeCalls=0,defaultCalls=0;UINT messageSeen=0;WPARAM keySeen=0;LPARAM flagsSeen=0;
bool destroyOnCommand=false;
unsigned utilityActions=0,cameraActions=0;
unsigned chatActions=0,chatOpens=0,chatChannels=0;
bool ToggleUtility(){++utilityActions;return true;}
void __fastcall ResetCamera(uintptr_t,uintptr_t,float,int){++cameraActions;}
void __fastcall SetCamera(uintptr_t,uintptr_t,unsigned,float,float,int){}
void __fastcall OpenChat(uintptr_t chat,uintptr_t,uint32_t open){++chatOpens;WfeSource::Memory::Write(chat+0x1DC,open);}
void __fastcall ChannelChat(uintptr_t,uintptr_t,uint32_t){++chatChannels;}
LRESULT ChatDispatch(HWND window,UINT message,WPARAM key,LPARAM flags){if(message==WM_KEYDOWN&&key==VK_RETURN){++chatActions;WfeSource::Memory::Write(WfeSourceInput::ChatFrame()+0x1DC,0u);}return WfeSourceWindow::ForwardMessage(window,message,key,flags);}
__declspec(noinline) LRESULT __fastcall NativeWindow(HWND,UINT message,WPARAM key,LPARAM flags){++nativeCalls;messageSeen=message;keySeen=key;flagsSeen=flags;return 0x13572468;}
__declspec(noinline) LRESULT WINAPI DefaultWindow(HWND,UINT message,WPARAM key,LPARAM flags){++defaultCalls;messageSeen=message;keySeen=key;flagsSeen=flags;return 0x24681357;}
__declspec(noinline) void __fastcall NativePause(uintptr_t,uintptr_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){}
__declspec(noinline) uint32_t __fastcall NativeEvent(uintptr_t,uintptr_t,uintptr_t){return 1;}
__declspec(noinline) int __fastcall Click(uintptr_t,uintptr_t,unsigned){++clicks;if(destroyOnCommand)WfeSourceWindow::g_window=nullptr;return 1;}
MSG Queue(UINT message,WPARAM key,LPARAM flags){MSG msg{};msg.hwnd=window;msg.message=message;msg.wParam=key;msg.lParam=flags;SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&msg));return msg;}
LRESULT Dispatch(const MSG& msg){return NativeWindow(msg.hwnd,msg.message,msg.wParam,msg.lParam);}
}
namespace WfeSourceFrames {const char* Initialize(){return nullptr;}void Clear(){}}
namespace WfeSourcePatches {const char* Initialize(const WfeSettings&){return nullptr;}void RefreshRenderer(){}}
namespace WfeSourceCooldowns {const char* Initialize(const WfeSettings&){return nullptr;}void Leaving(){}void Pulse(){}}
namespace WfeSourceBuffs {const char* Initialize(const WfeSettings&){return nullptr;}void Leaving(){}void Pulse(){}}
namespace WfeSourceHealthText {const char* Initialize(const WfeSettings&){return nullptr;}}
namespace WfeSourceBars {Palette DefaultPalette(){return {};}const char* Initialize(const WfeSettings&,const Palette&){return nullptr;}void Leaving(){}void Pulse(){}}
namespace WfeSourceDamage {const char* Initialize(const WfeSettings&){return nullptr;}void Leaving(){}}
namespace WfeSourceTooltips {Labels DefaultLabels(){return {};}const char* Initialize(const WfeSettings&,const Labels&){return nullptr;}}
namespace WfeSourceGraphics {const char* Initialize(const WfeSettings&){return nullptr;}bool Message(uint32_t,intptr_t){return false;}void Entered(){}void Leaving(){}void Pulse(){}}
namespace FullScreenSwitcher {uint32_t shortcutToken=0;bool ToggleWindow(HWND){return false;}uint32_t ExchangeUtilityShortcut(uint32_t value){const auto previous=shortcutToken;shortcutToken=value;return previous;}uint32_t UtilityShortcut(){return shortcutToken;}}
namespace WarcraftHelperWideScreen {bool Available(){return false;}bool Toggle(uint32_t&,uint32_t&){return false;}bool Restore(uint32_t,uint32_t,uint32_t*){return false;}}
namespace WfeSourceFastMenu {const char* Initialize(){return nullptr;}}
namespace WfeSourceInterface {bool OwnsMultiboardUpdate(uintptr_t){return false;}const char* Initialize(const WfeSettings&){return nullptr;}bool Toggle(){return false;}bool Hidden(){return false;}void Entered(){}void Leaving(){}void Pulse(){}}
namespace WfeSourceCursor {void Pulse(){}}
namespace WfeSourceRender {const char* Initialize(void(*)(),void(*)()){return nullptr;}}
namespace WfeSourceRanges {const char* Initialize(const WfeSettings&){return nullptr;}void Entered(){}void Leaving(){}void Pulse(){}void ObserveMessage(UINT,WPARAM,LPARAM){}}

int main(){
    using namespace WfeSource;namespace A=WfeSourceAutoCast;namespace W=WfeSourceWindow;namespace R=RouteFixture;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    window=CreateWindowExW(0,L"STATIC",L"WFE input route fixture",WS_POPUP,0,0,200,200,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);if(!window)return 1;
    R::foreground=window;A::g_image=W::g_image={reinterpret_cast<uintptr_t>(image),0xC00000};ui.fill(0);
    Memory::Write(reinterpret_cast<uintptr_t>(image)+W::kGameUi,Ui());Memory::Write(reinterpret_cast<uintptr_t>(image)+SmartCast::kGameWar3,1u);
    std::array<BYTE,0x220> portrait{},unit{},inventory{},command{},chat{},menu{};std::array<uintptr_t,12> items{};
    const auto p=reinterpret_cast<uintptr_t>(portrait.data()),u=reinterpret_cast<uintptr_t>(unit.data()),inv=reinterpret_cast<uintptr_t>(inventory.data()),cmd=reinterpret_cast<uintptr_t>(command.data()),c=reinterpret_cast<uintptr_t>(chat.data());
    Memory::Write(Ui()+0x3C4,p);Memory::Write(p+0x1F8,u);Memory::Write(p+0x148,inv);Memory::Write(inv+0x12C,6u);Memory::Write(inv+0x130,reinterpret_cast<uintptr_t>(items.data()));items[1]=cmd;
    Memory::Write(Ui()+0x3FC,c);Memory::Write(Ui()+0x3D0,reinterpret_cast<uintptr_t>(menu.data()));Memory::Write(reinterpret_cast<uintptr_t>(menu.data())+0x164,1u);
    Jump(A::g_image.Address(0x2100),reinterpret_cast<uintptr_t>(UnitClassFixture));Memory::Write(A::g_image.Address(0x501C),A::g_image.Address(0x2100));Memory::Write(u,A::g_image.Address(0x5000));Memory::Write(u+0x30,0x48303030u);
    Jump(A::g_image.Address(0x46F440),reinterpret_cast<uintptr_t>(AbilityFixture));Jump(A::g_image.Address(0x2000),reinterpret_cast<uintptr_t>(R::Click));
    Memory::Write(cmd,A::g_image.Address(0x98F6A8));Memory::Write(A::g_image.Address(0x98F6A8+0x6C),A::g_image.Address(0x2000));Memory::Write(cmd+0x190,uintptr_t{1});Memory::Write(cmd+0x138,0x10u);
    W::g_platform.foreground=W::g_platform.active=RouteForeground;W::g_platform.defaultWindow=R::DefaultWindow;W::g_platform.key=Key;W::g_platform.tick=Tick;
    W::g_settings={};W::g_window=window;W::g_installed=W::g_inGame=true;
    WfeSourceRuntime::g_active=true;WfeSourceRuntime::g_thread=GetCurrentThreadId();W::g_callbacks={nullptr,nullptr,nullptr,WfeSourceRuntime::Message};
    A::g_settings={};A::g_settings.AutoCast=false;A::g_settings.CommandBindings[12]={"1",false};A::g_initialized=true;A::g_reloadOwner=GetCurrentThreadId();A::g_thread=GetCurrentThreadId();
    A::g_host={W::CanInteract,W::GameUi,W::GameWindow,W::ForwardMessage,GetCurrentThreadId,Key,Tick,Cursor,Client,Rect,SetTimerFixture,KillTimerFixture};A::Entered();
    SmartCast::g_game=reinterpret_cast<uintptr_t>(image);SmartCast::g_settings.inventory=true;SmartCast::g_settings.smartCast=false;
    check(W::Attach(reinterpret_cast<uintptr_t>(R::NativeWindow),reinterpret_cast<uintptr_t>(R::NativePause),reinterpret_cast<uintptr_t>(R::NativeEvent)),"real production window Detours install on first-party input callbacks");
    for(bool enforce:{false,true})for(const UINT type:{WM_KEYDOWN,WM_SYSKEYDOWN}){
        W::g_settings.EnforceHotkeys=enforce;const auto beforeClicks=clicks,beforeNative=R::nativeCalls,beforeDefault=R::defaultCalls;
        const LPARAM flags=type==WM_SYSKEYDOWN?0x20000001:0x00010001;const auto queued=R::Queue(type,'1',flags);
        check(queued.message==type&&queued.wParam=='1'&&queued.lParam==flags&&clicks==beforeClicks&&!SmartCast::g_remapped['1']&&!A::g_claimed['1'],"real legacy queue hook preserves the source event without executing or claiming its command");
        const auto result=R::Dispatch(queued);
        check(result==(enforce?0x24681357:0x13572468)&&clicks==beforeClicks+1&&R::nativeCalls==beforeNative+(enforce?0:1)&&R::defaultCalls==beforeDefault+(enforce?1:0)&&R::keySeen=='1'&&R::flagsSeen==flags,
            "queue window runtime and native command chain executes once and applies only the saved enforcement switch");
        const auto repeat=R::Queue(type,'1',flags|(LPARAM{1}<<30));R::Dispatch(repeat);
        check(clicks==beforeClicks+1,"held source keys retain their original non-repeat setting through both input hooks");
        const auto release=R::Queue(type==WM_SYSKEYDOWN?WM_SYSKEYUP:WM_KEYUP,'1',flags|static_cast<LPARAM>(0xC0000000u));const auto nativeBeforeUp=R::nativeCalls;
        R::Dispatch(release);check(release.wParam=='1'&&R::nativeCalls==nativeBeforeUp+1&&!A::g_claimed['1']&&!SmartCast::g_remapped['1'],"physical key releases reach the native game once and release source ownership");
    }
    // Real utility/camera modules must receive physical keys before the older
    // inventory remapper can turn them into numpad shortcuts.
    A::g_settings.CommandBindings[12].Key.clear();
    namespace U=WfeSourceUtilities;namespace C=WfeSourceCamera;
    U::g_initialized=true;U::g_reloadOwner=GetCurrentThreadId();U::g_thread=GetCurrentThreadId();U::g_settings={};U::g_settings.UtilityMouseLockKey="1";
    U::g_host.ready=W::CanInteract;U::g_host.window=W::GameWindow;U::g_host.key=Key;U::g_host.mouseLock=R::ToggleUtility;U::Entered();
    const auto utilityQueued=R::Queue(WM_KEYDOWN,'1',0);
    check(utilityQueued.wParam=='1'&&R::utilityActions==0&&!U::g_claimed['1'],"utility reservation preserves the physical key without executing or claiming a toggle");
    R::Dispatch(utilityQueued);
    check(R::utilityActions==1&&U::g_claimed['1'],"configured utility keys survive the legacy inventory remapper and execute through the real runtime once");
    R::Dispatch(R::Queue(WM_KEYUP,'1',0));U::Leaving();U::g_initialized=false;
    std::array<BYTE,0x500> camera{};const auto cameraAddress=reinterpret_cast<uintptr_t>(camera.data());
    Memory::Write(Ui()+0x254,cameraAddress);Memory::Write(cameraAddress,uintptr_t{0x12345678});
    C::g_initialized=true;C::g_reloadOwner=GetCurrentThreadId();C::g_thread=GetCurrentThreadId();C::g_settings={};C::g_settings.CameraOverrideKey="1";
    C::g_host={W::CanInteract,W::GameUi,W::GameWindow,Key,GetCurrentThreadId};C::g_reset=reinterpret_cast<C::Reset>(R::ResetCamera);C::g_set=reinterpret_cast<C::Set>(R::SetCamera);C::Entered();
    const auto cameraQueued=R::Queue(WM_KEYDOWN,'1',0);
    check(cameraQueued.wParam=='1'&&!C::g_override&&R::cameraActions==0&&!C::g_claimed['1'],"camera reservation preserves physical input without toggling override or calling native setters");
    R::Dispatch(cameraQueued);
    check(C::g_override&&R::cameraActions==1&&C::g_claimed['1'],"configured camera keys survive the legacy inventory remapper and execute through the real runtime once");
    const bool previousEnforcement=W::g_settings.EnforceHotkeys;
    C::g_installed=C::g_nativeInstalled=true;C::g_host.validate=[](const WfeSource::GameImage&,const WfeSettings&)->const char*{return nullptr;};
    for(bool enforced:{false,true}){
        W::g_settings.EnforceHotkeys=enforced;R::Dispatch(R::Queue(WM_KEYUP,'1',0));C::g_override=false;R::Dispatch(R::Queue(WM_KEYDOWN,'1',0));
        const auto cameraBefore=R::cameraActions;auto disabled=C::g_settings;disabled.CameraOverrideKey="";
        {C::Reload candidate;Hooks::Batch transaction;check(!candidate.Prepare(disabled)&&transaction.Start()==NO_ERROR&&!candidate.Stage()&&transaction.Finish()==NO_ERROR&&candidate.Publish(),"camera reload disables its action through the same native transaction while its physical key remains held");}
        const auto oldCommandSettings=A::g_settings;A::g_settings.CommandBindings[12].Key="1";A::g_settings.AutoCast=true;const auto oldCommandClicks=clicks;
        const auto repeat=R::Queue(WM_KEYDOWN,'1',LPARAM{1}<<30);
        check(repeat.wParam=='1'&&!SmartCast::g_remapped['1']&&C::g_claimed['1'],"retired camera press stays physical through the legacy queue hook with enforcement enabled or disabled");
        R::Dispatch(repeat);check(R::cameraActions==cameraBefore,"retired camera repeat cannot toggle or apply the old action through the actual runtime");
        check(clicks==oldCommandClicks&&!A::g_claimed['1'],"a newly enabled command cannot steal an already-held retired camera key before its physical release");A::g_settings=oldCommandSettings;
        R::Dispatch(R::Queue(WM_KEYUP,'1',0));check(!C::g_claimed['1']&&!SmartCast::g_remapped['1'],"real camera release clears retired ownership after settings disabled the action");
        const auto ordinary=R::Queue(WM_KEYDOWN,'1',0);check(ordinary.wParam==VK_NUMPAD7&&SmartCast::g_remapped['1'],"released disabled camera key returns to the user's existing inventory remap");R::Dispatch(ordinary);R::Dispatch(R::Queue(WM_KEYUP,'1',0));
        auto enabled=C::g_settings;enabled.CameraOverrideKey="1";
        {C::Reload candidate;Hooks::Batch transaction;check(!candidate.Prepare(enabled)&&transaction.Start()==NO_ERROR&&!candidate.Stage()&&transaction.Finish()==NO_ERROR&&candidate.Publish(),"camera action can be re-enabled without losing the real runtime's map or input ownership");}
        const auto restored=R::Queue(WM_KEYDOWN,'1',0);R::Dispatch(restored);check(restored.wParam=='1'&&!SmartCast::g_remapped['1']&&R::cameraActions==cameraBefore+1&&C::g_claimed['1'],"fresh camera press after reload executes exactly once through the production Detours window and runtime");R::Dispatch(R::Queue(WM_KEYUP,'1',0));
    }
    for(bool enforced:{false,true}){
        W::g_settings.EnforceHotkeys=enforced;U::g_initialized=true;U::g_settings.UtilityMouseLockKey="";U::Entered();C::g_settings.CameraOverrideKey="RButton";C::Entered();
        R::Dispatch(R::Queue(WM_RBUTTONDOWN,MK_RBUTTON,0));check(C::OwnsMouse(VK_RBUTTON),"camera owns the physical right press before a cross-module rebind");
        {auto disabled=C::g_settings;disabled.CameraOverrideKey="";C::Reload candidate;Hooks::Batch transaction;check(!candidate.Prepare(disabled)&&transaction.Start()==NO_ERROR&&!candidate.Stage()&&transaction.Finish()==NO_ERROR&&candidate.Publish(),"cross-module mouse rebind retires the camera press through its actual reload candidate");}
        U::g_settings.UtilityMouseLockKey="RButton";const auto utilityBefore=R::utilityActions;R::Dispatch(R::Queue(WM_RBUTTONDOWN,MK_RBUTTON,0));
        check(R::utilityActions==utilityBefore&&!U::g_claimed[VK_RBUTTON]&&C::OwnsMouse(VK_RBUTTON),"new utility binding cannot steal the retired camera mouse press even though mouse repeat has no keyboard repeat bit");
        R::Dispatch(R::Queue(WM_RBUTTONUP,0,0));check(!U::g_claimed[VK_RBUTTON]&&!C::OwnsMouse(VK_RBUTTON),"physical mouse release clears every prior owner after cross-module settings changes");
        R::Dispatch(R::Queue(WM_RBUTTONDOWN,MK_RBUTTON,0));check(R::utilityActions==utilityBefore+1&&U::g_claimed[VK_RBUTTON],"a genuinely new mouse press activates its newly configured utility once");R::Dispatch(R::Queue(WM_RBUTTONUP,0,0));U::Leaving();U::g_initialized=false;U::g_settings.UtilityMouseLockKey="1";C::g_settings.CameraOverrideKey="1";
    }
    W::g_settings.EnforceHotkeys=previousEnforcement;
    R::Dispatch(R::Queue(WM_KEYUP,'1',0));C::Leaving();C::g_initialized=false;
    namespace Q=WfeSourceInput;std::array<BYTE,0x200> edit{};std::array<char,128> chatBuffer{};
    Memory::Write(c+0x1E0,reinterpret_cast<uintptr_t>(edit.data()));Memory::Write(reinterpret_cast<uintptr_t>(edit.data())+0x1E4,reinterpret_cast<uintptr_t>(chatBuffer.data()));
    Q::g_initialized=true;Q::g_thread=GetCurrentThreadId();Q::g_settings={};Q::g_settings.QuickChatKey="1";Q::g_settings.QuickChatMessage="routing message";
    Q::g_host={W::CanInteract,W::GameUi,W::GameWindow,R::ChatDispatch,Key,Tick,Cursor,Client,Rect,SetTimerFixture,KillTimerFixture};
    Q::g_chatOpen=reinterpret_cast<Q::ChatCall>(R::OpenChat);Q::g_chatChannel=reinterpret_cast<Q::ChatCall>(R::ChannelChat);Q::Entered();
    const auto chatQueued=R::Queue(WM_KEYDOWN,'1',0);
    check(chatQueued.wParam=='1'&&!Q::g_claimed['1']&&R::chatOpens==0&&R::chatChannels==0&&R::chatActions==0&&chatBuffer[0]==0,"quick-chat reservation preserves physical input without opening chat or changing its buffer");
    R::Dispatch(chatQueued);
    check(R::chatActions==1&&R::chatOpens==2&&R::chatChannels==1&&std::string(chatBuffer.data())=="routing message"&&Q::g_claimed['1'],"quick-chat keys survive the legacy inventory remapper and send once through the real runtime");
    R::Dispatch(R::Queue(WM_KEYUP,'1',0));Q::Leaving();Q::g_initialized=false;
    // Every old/new helper pair runs through the real legacy queue and native
    // window. QuickChat publication is simulated here; utilities, AutoCast
    // and Camera use their actual candidate interfaces.
    const auto beforeMatrixU=U::g_settings,beforeMatrixA=A::g_settings,beforeMatrixQ=Q::g_settings,beforeMatrixC=C::g_settings;
    const auto oldValidation=A::g_host.validate;A::g_host.validate=[](const GameImage&,const WfeSettings&)->const char*{return nullptr;};
    const auto oldUtilityValidation=U::g_host.validate;const auto oldUtilityImage=U::g_image;
    const auto oldUiVtable=Memory::Value<uintptr_t>(Ui());U::g_image=A::g_image;Memory::Write(Ui(),U::g_image.Address(0x98C3EC));
    U::g_host.validate=[](const GameImage&,const WfeSettings&)->const char*{return nullptr;};
    struct ButtonCase{const char* name;UINT down,up,doubled;WPARAM press,release;unsigned code;};
    const std::array<ButtonCase,5> buttons{{
        {"LButton",WM_LBUTTONDOWN,WM_LBUTTONUP,WM_LBUTTONDBLCLK,MK_LBUTTON,0,VK_LBUTTON},
        {"RButton",WM_RBUTTONDOWN,WM_RBUTTONUP,WM_RBUTTONDBLCLK,MK_RBUTTON,0,VK_RBUTTON},
        {"MButton",WM_MBUTTONDOWN,WM_MBUTTONUP,WM_MBUTTONDBLCLK,MK_MBUTTON,0,VK_MBUTTON},
        {"XButton1",WM_XBUTTONDOWN,WM_XBUTTONUP,WM_XBUTTONDBLCLK,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),MAKEWPARAM(0,XBUTTON1),VK_XBUTTON1},
        {"XButton2",WM_XBUTTONDOWN,WM_XBUTTONUP,WM_XBUTTONDBLCLK,MAKEWPARAM(MK_XBUTTON2,XBUTTON2),MAKEWPARAM(0,XBUTTON2),VK_XBUTTON2}}};
    const auto actions=[](){return std::array<unsigned,4>{R::utilityActions,clicks,R::chatActions,R::cameraActions};};
    const auto claims=[](unsigned key){return std::array<bool,4>{U::g_claimed[key],A::g_claimed[key],Q::g_claimed[key],C::g_claimed[key]!=0};};
    for(bool enforce:{false,true})for(const auto& button:buttons)for(unsigned oldOwner=0;oldOwner<4;++oldOwner)for(unsigned newOwner=0;newOwner<4;++newOwner){
        const auto config=[&](unsigned owner){WfeSettings value;value.AutoCast=false;value.QuickChat=false;value.EnforceHotkeys=enforce;
            if(owner==0)value.UtilityMouseLockKey=button.name;if(owner==1)value.CommandBindings[12].Key=button.name;
            if(owner==2){value.QuickChat=true;value.QuickChatKey=button.name;value.QuickChatMessage="ownership matrix";}
            if(owner==3)value.CameraOverrideKey=button.name;return value;};
        const auto oldConfig=config(oldOwner),next=config(newOwner);
        U::g_initialized=A::g_initialized=Q::g_initialized=C::g_initialized=true;W::g_settings.EnforceHotkeys=enforce;
        U::g_settings=A::g_settings=Q::g_settings=C::g_settings=oldConfig;U::Entered();A::Entered();Q::Entered();C::Entered();now+=1000;
        R::Dispatch(R::Queue(button.down,button.press,0));std::array<bool,4> expectedClaims{};expectedClaims[oldOwner]=true;
        const auto label=std::string(button.name)+" old="+std::to_string(oldOwner)+" new="+std::to_string(newOwner)+" enforce="+std::to_string(enforce);
        check(oldConfig.Valid()&&next.Valid()&&claims(button.code)==expectedClaims,("matrix initial press belongs only to its configured helper: "+label).c_str());
        const auto beforeActions=actions();Q::g_settings=next;U::Reload utilityUpdate;A::Reload autoUpdate;C::Reload cameraUpdate;Hooks::Batch transaction;
        check(!utilityUpdate.Prepare(next)&&!autoUpdate.Prepare(next)&&!cameraUpdate.Prepare(next)&&transaction.Start()==NO_ERROR&&!cameraUpdate.Stage()&&transaction.Finish()==NO_ERROR&&autoUpdate.Publish()&&cameraUpdate.Publish()&&utilityUpdate.Publish(),("matrix candidates replace settings while preserving the old physical press: "+label).c_str());
        const auto beforeClaims=claims(button.code);const auto queued=R::Queue(button.down,button.press,0);
        check(actions()==beforeActions&&claims(button.code)==beforeClaims,("matrix queue reservation performs no action or ownership mutation: "+label).c_str());
        R::Dispatch(queued);R::Dispatch(R::Queue(button.doubled,button.press,0));
        check(actions()==beforeActions&&claims(button.code)==expectedClaims,("matrix new binding cannot steal held down or double-click messages: "+label).c_str());
        R::Dispatch(R::Queue(button.up,button.release,0));
        check(claims(button.code)==std::array<bool,4>{}&&!A::g_retiredClaims[button.code],("matrix release clears every helper before any new action: "+label).c_str());
        A::Pulse();C::Pulse();now+=1000;const bool oldOverride=C::g_override;const auto freshActions=actions();auto expectedActions=freshActions;
        if(newOwner!=3||!oldOverride)++expectedActions[newOwner];expectedClaims={};expectedClaims[newOwner]=true;
        R::Dispatch(R::Queue(button.down,button.press,0));
        check(actions()==expectedActions&&claims(button.code)==expectedClaims&&(newOwner!=3||C::g_override!=oldOverride),("matrix fresh physical press activates only its new helper once: "+label).c_str());
        R::Dispatch(R::Queue(button.up,button.release,0));U::Leaving();A::Leaving();Q::Leaving();C::Leaving();
    }
    U::g_settings=beforeMatrixU;A::g_settings=beforeMatrixA;Q::g_settings=beforeMatrixQ;C::g_settings=beforeMatrixC;A::g_host.validate=oldValidation;
    U::g_host.validate=oldUtilityValidation;U::g_image=oldUtilityImage;Memory::Write(Ui(),oldUiVtable);
    U::Entered();A::Entered();Q::Entered();C::Entered();
    for(unsigned owner:{0u,2u,3u}){
        U::g_claimed[VK_RBUTTON]=Q::g_claimed[VK_RBUTTON]=false;C::g_claimed[VK_RBUTTON]=0;
        if(owner==0)U::g_claimed[VK_RBUTTON]=true;if(owner==2)Q::g_claimed[VK_RBUTTON]=true;if(owner==3)C::g_claimed[VK_RBUTTON]=1;
        A::g_pending=true;A::g_armed=true;const auto before=actions();const auto queued=R::Queue(WM_RBUTTONDOWN,MK_RBUTTON,0);
        check(A::g_pending&&actions()==before,"queue ownership lookup never performs auto-cast cancellation or activation");R::Dispatch(queued);
        check(!A::g_pending&&A::g_armed&&actions()==before,"input owned by another helper still cancels a pending cast without executing a new action");R::Dispatch(R::Queue(WM_RBUTTONUP,0,0));A::Cancel();
    }
    using Query=bool(*)(HWND,UINT,WPARAM,LPARAM);
    const std::array<Query,4> queries{U::OwnsPress,A::OwnsPress,Q::OwnsPress,C::OwnsPress};
    for(const auto& button:buttons){
        U::g_claimed[button.code]=A::g_claimed[button.code]=Q::g_claimed[button.code]=true;C::g_claimed[button.code]=1;A::g_retiredClaims[button.code]=true;
        const auto originalActions=actions();const auto originalClaims=claims(button.code);
        for(const auto query:queries){
            check(query(window,button.down,button.press,0)&&query(window,button.doubled,button.press,0)&&query(window,button.up,button.release,0),"owned press queries include down double-click and release without needing an enabled binding");
            check(!query(nullptr,button.down,button.press,0)&&!query(window,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0)&&!query(window,WM_CHAR,'1',0)&&!query(window,WM_KEYDOWN,256,0)&&!query(window,WM_XBUTTONDOWN,MAKEWPARAM(0,3),0),"ownership queries reject foreign windows wheel text excessive virtual keys and invalid side buttons");
        }
        check(actions()==originalActions&&claims(button.code)==originalClaims,"all four ownership inspectors leave actions input claims and retired status untouched");
        R::Dispatch(R::Queue(button.up,button.release,0));
        check(claims(button.code)==std::array<bool,4>{}&&!A::g_retiredClaims[button.code],"one real mouse release clears overlapping old claims in every module");
    }
    U::g_claimed['1']=A::g_claimed['1']=Q::g_claimed['1']=true;C::g_claimed['1']=1;A::g_retiredClaims['1']=true;
    check(U::OwnsPress(window,WM_KEYDOWN,'1',0)&&!A::OwnsPress(window,WM_KEYDOWN,'1',0)&&Q::OwnsPress(window,WM_KEYDOWN,'1',0)&&C::OwnsPress(window,WM_KEYDOWN,'1',0),"fresh keyboard events preserve each helper's existing retirement policy rather than inventing mouse repeat bits");
    for(UINT type:{WM_KEYDOWN,WM_SYSKEYDOWN})for(const auto query:queries)check(query(window,type,'1',LPARAM{1}<<30),"keyboard repeats preserve old ownership for regular and system key events");
    const auto beforeForeign=actions();std::atomic<bool> rejected{true};std::thread foreign([&]{for(unsigned i=0;i<20000;++i){for(const auto query:queries)if(query(window,WM_KEYDOWN,'1',LPARAM{1}<<30))rejected=false;if(WfeSourceRuntime::ReservesMessage(window,WM_KEYDOWN,'1',LPARAM{1}<<30))rejected=false;}});foreign.join();
    check(rejected&&actions()==beforeForeign,"20000 foreign-thread ownership inspections cannot query or activate game-thread actions");
    R::Dispatch(R::Queue(WM_SYSKEYUP,'1',0));check(!U::g_claimed['1']&&!A::g_claimed['1']&&!A::g_retiredClaims['1']&&!Q::g_claimed['1']&&!C::g_claimed['1'],"one system-key release clears every overlapping old keyboard owner");
    U::Leaving();A::Leaving();Q::Leaving();C::Leaving();
    U::g_initialized=C::g_initialized=Q::g_initialized=true;
    U::g_settings.UtilityMouseLockKey="1";C::g_settings.CameraOverrideKey="2";Q::g_settings.QuickChatKey="3";A::g_settings.CommandBindings[12].Key="4";
    bool sharedCycles=true;
    for(unsigned i=0;i<128;++i){
        U::Entered();C::Entered();Q::Entered();A::Entered();W::g_settings.EnforceHotkeys=(i&1)!=0;
        const auto utilityBefore=R::utilityActions,cameraBefore=R::cameraActions,chatBefore=R::chatActions,clickBefore=clicks,defaultBefore=R::defaultCalls;
        for(unsigned key='1';key<='4';++key){
            const auto queued=R::Queue(WM_KEYDOWN,key,0);
            sharedCycles=sharedCycles&&queued.wParam==key&&!SmartCast::g_remapped[key]&&!U::g_claimed[key]&&!C::g_claimed[key]&&!Q::g_claimed[key]&&!A::g_claimed[key];
            R::Dispatch(queued);R::Dispatch(R::Queue(WM_KEYDOWN,key,LPARAM{1}<<30));R::Dispatch(R::Queue(WM_KEYUP,key,0));
            sharedCycles=sharedCycles&&!U::g_claimed[key]&&!C::g_claimed[key]&&!Q::g_claimed[key]&&!A::g_claimed[key]&&!SmartCast::g_remapped[key];
        }
        sharedCycles=sharedCycles&&R::utilityActions==utilityBefore+1&&R::cameraActions==cameraBefore+1&&R::chatActions==chatBefore+1&&clicks==clickBefore+1&&R::defaultCalls==defaultBefore+((i&1)?8u:0u);
        U::Leaving();C::Leaving();Q::Leaving();A::Leaving();
    }
    check(sharedCycles,"128 combined utility camera quick-chat and command cycles preserve physical input execute once and enforce only the saved switch");
    U::g_initialized=C::g_initialized=Q::g_initialized=false;A::Entered();
    struct MouseCase {const char* key;UINT down,up;WPARAM param;};
    for(const auto& input:std::array<MouseCase,5>{{{"LButton",WM_LBUTTONDOWN,WM_LBUTTONUP,MK_LBUTTON},{"MButton",WM_MBUTTONDOWN,WM_MBUTTONUP,MK_MBUTTON},{"XButton1",WM_XBUTTONDOWN,WM_XBUTTONUP,MAKEWPARAM(MK_XBUTTON1,XBUTTON1)},{"XButton2",WM_XBUTTONDBLCLK,WM_XBUTTONUP,MAKEWPARAM(MK_XBUTTON2,XBUTTON2)},{"WheelDown",WM_MOUSEWHEEL,0,MAKEWPARAM(0,120)}}})for(bool enforced:{false,true}){
        A::g_settings.CommandBindings[12].Key=input.key;W::g_settings.EnforceHotkeys=enforced;const auto n=clicks,native=R::nativeCalls,defaults=R::defaultCalls;
        const auto flags=MAKELPARAM(-123,-456);const auto queued=R::Queue(input.down,input.param,flags);
        check(queued.message==input.down&&queued.wParam==input.param&&queued.lParam==flags&&clicks==n,"mouse double-click side-button and wheel reservation preserves the physical queued event without activation");
        R::Dispatch(queued);check(clicks==n+1&&R::nativeCalls==native+(enforced?0:1)&&R::defaultCalls==defaults+(enforced?1:0)&&R::keySeen==input.param&&R::flagsSeen==flags,"mouse and wheel command routing executes once and preserves coordinates modifiers and native enforcement policy");
        if(input.up){const auto release=R::Queue(input.up,input.param,flags);R::Dispatch(release);check(!A::OwnsMouse(WfeCommandKeys::Parse(input.key).code),"physical mouse release clears actual source ownership after queue inspection");}
    }
    A::g_settings.CommandBindings[12].Key="1";
    W::g_settings.EnforceHotkeys=true;const auto unbound=R::Queue(WM_KEYDOWN,'2',0x12345678);const auto nativeBefore=R::nativeCalls;
    check(unbound.wParam==VK_NUMPAD8,"unreserved events retain the existing legacy inventory remap");R::Dispatch(unbound);
    check(R::nativeCalls==nativeBefore+1&&R::keySeen==VK_NUMPAD8,"enforcement leaves unhandled legacy remaps on their native game route");R::Dispatch(R::Queue(WM_KEYUP,'2',0));
    Memory::Write(c+0x1DC,1u);const auto chatClicks=clicks,chatNative=R::nativeCalls;const auto chatKey=R::Queue(WM_KEYDOWN,'1',0);R::Dispatch(chatKey);
    check(chatKey.wParam=='1'&&clicks==chatClicks&&R::nativeCalls==chatNative+1,"native chat blocks reservation activation remapping and enforcement without eating typed keys");Memory::Write(c+0x1DC,0u);W::g_chatTransition=false;W::g_chatByEnter=false;W::SyncChatFrame();W::g_chatTransition=false;
    R::foreground=nullptr;const auto focusClicks=clicks,focusNative=R::nativeCalls;const auto focusKey=R::Queue(WM_KEYDOWN,'1',0);R::Dispatch(focusKey);
    check(focusKey.wParam=='1'&&clicks==focusClicks&&R::nativeCalls==focusNative+1,"background input cannot acquire source or legacy actions or be swallowed by enforcement");R::foreground=window;
    R::destroyOnCommand=true;const auto oldNative=R::nativeCalls,oldDefault=R::defaultCalls;R::Dispatch(R::Queue(WM_KEYDOWN,'1',0));R::destroyOnCommand=false;
    check(R::nativeCalls==oldNative&&R::defaultCalls==oldDefault&&!W::g_window,"native activation replacing the game window cancels both old window dispatch routes");W::g_window=window;
    bool cycles=true;for(unsigned i=0;i<128;++i){A::Entered();W::g_settings.EnforceHotkeys=(i&1)!=0;const auto n=clicks;R::Dispatch(R::Queue(WM_KEYDOWN,'1',0));R::Dispatch(R::Queue(WM_KEYUP,'1',0));A::Leaving();cycles=cycles&&clicks==n+1&&!A::g_claimed['1']&&!A::g_timer&&!SmartCast::g_remapped['1'];}
    check(cycles,"128 real queue and detoured window cycles balance physical key ownership and execute each configured command once");
    A::g_reloadOwner=GetCurrentThreadId();A::g_host.validate=ReloadValidation;
    for(bool enforce:{false,true}){
        A::g_settings.AutoCast=false;W::g_settings.EnforceHotkeys=enforce;A::Entered();
        const auto initial=clicks;R::Dispatch(R::Queue(WM_KEYDOWN,'1',0));
        auto requested=A::g_settings;requested.AutoCast=true;A::Reload update;
        check(clicks==initial+1&&!update.Prepare(requested)&&update.Publish()&&A::g_retiredClaims['1'],"the real native window can preserve a held command while an auto-cast reload retires its press");
        const auto before=clicks;const auto repeat=R::Queue(WM_KEYDOWN,'1',LPARAM{1}<<30);
        check(repeat.wParam=='1'&&!SmartCast::g_remapped['1']&&clicks==before,"retired presses stay physical through the real legacy inventory queue without executing a command");
        R::Dispatch(repeat);check(clicks==before&&A::g_retiredClaims['1'],"retired repeats traverse window runtime and auto-cast dispatch without activating the newly enabled repetition");
        const auto release=R::Queue(WM_KEYUP,'1',0);R::Dispatch(release);
        check(release.wParam=='1'&&!A::g_retiredClaims['1']&&!A::g_claimed['1']&&!SmartCast::g_remapped['1'],"actual queued release clears both reconfiguration and legacy remap ownership");
        R::Dispatch(R::Queue(WM_KEYDOWN,'1',0));R::Dispatch(R::Queue(WM_KEYDOWN,'1',LPARAM{1}<<30));R::Dispatch(R::Queue(WM_KEYUP,'1',0));
        check(clicks==before+2,"a fresh native press after reload uses the newly enabled repeat behavior exactly once per event");
        const auto ordinary=R::Queue(WM_KEYDOWN,'2',0);check(ordinary.wParam==VK_NUMPAD8,"reconfiguration preserves the legacy inventory mapping of unrelated physical keys");R::Dispatch(ordinary);R::Dispatch(R::Queue(WM_KEYUP,'2',0));
        update.Cancel();A::Leaving();
    }
    for(bool enforce:{false,true}){
        A::g_settings.AutoCast=false;for(auto& binding:A::g_settings.CommandBindings)binding.Key.clear();A::g_settings.CommandBindings[12].Key="1";A::Entered();W::g_settings.EnforceHotkeys=enforce;
        SmartCast::g_installed=true;SmartCast::g_reloadThread=GetCurrentThreadId();SmartCast::g_settings=SmartCastSettings{};
        std::memset(SmartCast::g_remapped,0,sizeof(SmartCast::g_remapped));std::memset(SmartCast::g_rebindBlocked,0,sizeof(SmartCast::g_rebindBlocked));
        SmartCast::g_reloadKey=[](int key)->SHORT{return key=='1'?SHORT(0x8000):0;};
        R::Dispatch(R::Queue(WM_KEYDOWN,'1',0));
        auto liveInput=SmartCast::g_settings;liveInput.inventory=true;
        check(!SmartCast::Reload(liveInput)&&SmartCast::g_rebindBlocked['1'],"live inventory enable blocks the key currently owned by a source command");
        auto movedSource=A::g_settings;movedSource.CommandBindings[12].Key.clear();A::Reload moveUpdate;
        check(!moveUpdate.Prepare(movedSource)&&moveUpdate.Publish()&&A::g_retiredClaims['1'],"source command reconfiguration retains its physical release during the inventory handover");
        const auto release=R::Queue(WM_KEYUP,'1',0);R::Dispatch(release);
        check(release.wParam=='1'&&!SmartCast::g_rebindBlocked['1']&&!A::g_retiredClaims['1']&&!A::g_claimed['1'],"real source-reserved keyup clears both source and inventory held-key state in either enforcement mode");
        const auto first=R::Queue(WM_KEYDOWN,'1',0);R::Dispatch(first);const auto firstUp=R::Queue(WM_KEYUP,'1',0);R::Dispatch(firstUp);
        check(first.wParam==VK_NUMPAD7&&firstUp.wParam==VK_NUMPAD7&&!SmartCast::g_remapped['1'],"the first new press after a live WFE-to-inventory transfer maps and releases the correct native slot");
        moveUpdate.Cancel();A::Leaving();SmartCast::g_installed=false;
    }
    A::g_reloadOwner=0;
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&W::g_wndProc),reinterpret_cast<PVOID>(W::WindowHook))==NO_ERROR&&
        DetourDetach(reinterpret_cast<PVOID*>(&W::g_pause),reinterpret_cast<PVOID>(W::PauseHook))==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&W::g_dispatch),reinterpret_cast<PVOID>(W::DispatchHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR,
        "production input-routing native fixtures detach cleanly");
    A::Leaving();W::g_installed=W::g_inGame=false;W::g_callbacks={};WfeSourceRuntime::g_active=false;A::g_initialized=false;W::g_image={};A::g_image={};SmartCast::g_game=0;
    DestroyWindow(window);window=nullptr;VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

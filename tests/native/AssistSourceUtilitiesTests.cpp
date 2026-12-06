// The original PE supplies ABI bytes only; every executed target is first-party.
#include "../../dllloader/dllloader/AssistSourceUtilities.cpp"
#include <iostream>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <new>
bool denyUtilityAllocation=false;
void* operator new(size_t size){if(denyUtilityAllocation)throw std::bad_alloc();if(auto p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](size_t size){return ::operator new(size);}void operator delete(void* p) noexcept{std::free(p);}void operator delete[](void* p) noexcept{std::free(p);}void operator delete(void* p,size_t) noexcept{std::free(p);}void operator delete[](void* p,size_t) noexcept{std::free(p);}
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceUtilities;
bool ready=true;DWORD thread=17;std::array<SHORT,256> keys{};
uint32_t shortcutToken=0;
unsigned queryPoint=0,queryAction=0,validations=0;bool nativeValid=true,nestedRejected=false;Reload* inspection=nullptr;
void Query(unsigned point);
const char* Validate(const WfeSource::GameImage&,const WfeSettings&){++validations;Query(4);return nativeValid?nullptr:"Fixture utility ABI changed";}
unsigned mouseToggles=0,pauseToggles=0,clears=0,states=0,visibilityCalls=0,windowToggles=0;
bool windowReady=true,windowResult=true;unsigned interfaceToggles=0;bool interfaceResult=true;
bool InterfaceToggle(){++interfaceToggles;return interfaceResult;}
uint32_t wideState=0;bool wideAvailable=true,wideResult=true;unsigned wideCalls=0;
uintptr_t cleared=0,deleted=0;uint32_t deletedFlags=0;int callback=0;bool nestedConsumed=false;
std::array<uintptr_t,0x400/4> ui{},otherUi{};
std::array<uintptr_t,0x1BC/4> board{},otherBoard{};
std::array<uintptr_t,0x190/4> messages{},chat{};
HWND window=reinterpret_cast<HWND>(0x1234);uintptr_t activeUi=0;
uintptr_t Ui(){Query(2);return activeUi;}HWND Window(){Query(1);return window;}bool Ready(){return ready;}
bool Mouse(){++mouseToggles;return true;}bool Pause(){++pauseToggles;return true;}
bool WindowReady(){return windowReady;}
bool WindowMode(HWND target){++windowToggles;if(callback==5){callback=0;Message(window,WM_KILLFOCUS,0,0);}return target==window&&windowResult;}
bool WideAvailable(){Query(5);return wideAvailable;}
bool WideRestore(uint32_t original,uint32_t written,uint32_t* restored){if(wideState!=written)return false;wideState=((written&~1u)+2)|(original&1u);if(restored)*restored=wideState;return true;}
bool WideToggle(uint32_t& previous,uint32_t& written){
    if(!wideAvailable||!wideResult)return false;
    previous=wideState;written=((wideState&~1u)+2)|(!(wideState&1u)?1u:0u);wideState=written;++wideCalls;
    if(callback==5){callback=0;Message(window,WM_KILLFOCUS,0,0);}else if(callback==1){callback=0;Leaving();}
    return true;
}
DWORD WINAPI Thread(){Query(3);return thread;}SHORT WINAPI Key(int code){return code>=0&&code<256?keys[code]:0;}
void Query(unsigned point){
 if(point!=queryPoint)return;const auto action=queryAction;queryPoint=queryAction=0;
 if(action==1)Leaving();if(action==2)++thread;if(action==3)window=reinterpret_cast<HWND>(0x5678);if(action==4)activeUi=reinterpret_cast<uintptr_t>(otherUi.data());
 if(action==5)DestructorHook(reinterpret_cast<uintptr_t>(board.data()),0,0);if(action==6)nativeValid=false;if(action==7)wideAvailable=false;if(action==8)++shortcutToken;
 if(action==9&&inspection)nestedRejected=!inspection->Current()&&inspection->Prepare(g_settings)!=nullptr&&!inspection->Publish()&&!inspection->Cancel();
}
void Callback(){const auto action=callback;callback=0;
    if(action==1)Leaving();if(action==2)DestructorHook(reinterpret_cast<uintptr_t>(board.data()),0,0);
    if(action==3)activeUi=reinterpret_cast<uintptr_t>(otherUi.data());
    if(action==4)nestedConsumed=Message(window,WM_KEYDOWN,VK_F8,0);
}
void __fastcall Clear(uintptr_t frame,uintptr_t){++clears;cleared=frame;Callback();}
void __fastcall StateZero(uintptr_t self,uintptr_t){++states;Memory::Write(self+0x1B8,0u);Callback();}
void __fastcall StateOne(uintptr_t self,uintptr_t){++states;Memory::Write(self+0x1B8,1u);Callback();}
void __fastcall Visibility(uintptr_t,uintptr_t,uintptr_t){++visibilityCalls;Callback();}
__declspec(noinline) uintptr_t __fastcall Delete(uintptr_t self,uintptr_t,uint32_t flags){deleted=self;deletedFlags=flags;return self+flags;}
void Reset(){
    g_reloadOwner=GetCurrentThreadId();g_host.validate=Validate;shortcutToken=0;queryPoint=queryAction=validations=0;nativeValid=true;nestedRejected=false;inspection=nullptr;window=reinterpret_cast<HWND>(0x1234);
    callback=0;ready=true;thread=17;keys.fill(0);g_claimed.fill(false);g_board={};g_active=false;g_dispatching=false;g_restoring=false;
    interfaceToggles=0;interfaceResult=true;wideState=0;wideAvailable=wideResult=true;wideCalls=0;g_wideOwned=false;g_wideOriginal=g_wideWritten=0;
    ui.fill(0);otherUi.fill(0);board.fill(0);otherBoard.fill(0);messages.fill(0);chat.fill(0);
    ui[0]=g_image.Address(0x98C3EC);otherUi[0]=g_image.Address(0x95C768);
    board[0]=otherBoard[0]=g_image.Address(kBoardVtable);board[0xB4/4]=otherBoard[0xB4/4]=g_image.Address(kBoardBodyVtable);
    messages[0]=chat[0]=g_image.Address(kMessageVtable);
    ui[0x3AC/4]=reinterpret_cast<uintptr_t>(board.data());otherUi[0x3AC/4]=reinterpret_cast<uintptr_t>(otherBoard.data());
    ui[0x3E8/4]=reinterpret_cast<uintptr_t>(messages.data());ui[0x3EC/4]=reinterpret_cast<uintptr_t>(chat.data());activeUi=reinterpret_cast<uintptr_t>(ui.data());
    g_settings={};g_settings.UtilityMouseLockKey="F8";g_settings.UtilityPauseKey="F9";g_settings.UtilityClearMessagesKey="F10";
    g_settings.UtilityClearChatKey="F11";g_settings.UtilityToggleMultiboardKey="F12";g_settings.UtilityShowHideMultiboardKey="Ctrl+F12";
    mouseToggles=pauseToggles=clears=states=visibilityCalls=windowToggles=0;windowReady=windowResult=true;Entered();
}
bool Down(unsigned code){return Message(window,WM_KEYDOWN,code,0);}bool Up(unsigned code){return Message(window,WM_KEYUP,code,0);}
}
namespace WfeSourceWindow {
bool CanInteract(){return Fixture::ready;}uintptr_t GameUi(){return Fixture::Ui();}HWND GameWindow(){return Fixture::window;}
bool CanManageWindow(){return Fixture::WindowReady();}
bool ToggleMouseLock(){return Fixture::Mouse();}bool ToggleAutoPause(){return Fixture::Pause();}
}
namespace FullScreenSwitcher {
bool ToggleWindow(HWND window){return Fixture::WindowMode(window);}
uint32_t ExchangeUtilityShortcut(uint32_t value){const auto previous=Fixture::shortcutToken;Fixture::shortcutToken=value;return previous;}
uint32_t UtilityShortcut(){return Fixture::shortcutToken;}
}
namespace WfeSourceInterface {bool OwnsMultiboardUpdate(uintptr_t){return false;}bool Toggle(){return Fixture::InterfaceToggle();}}
namespace WarcraftHelperWideScreen {
bool Available(){return Fixture::WideAvailable();}
bool Toggle(uint32_t& previous,uint32_t& written){return Fixture::WideToggle(previous,written);}
bool Restore(uint32_t original,uint32_t written,uint32_t* restored){return Fixture::WideRestore(original,written,restored);}
}
template<class Check>void ReloadChecks(Check check){
    using namespace Fixture;using namespace WfeSource;using namespace WfeSourceUtilities;
    Reset();Down(VK_F12);Up(VK_F12);g_settings.UtilityWideScreenKey="F7";Down(VK_F7);Up(VK_F7);Down(VK_F8);
    const auto oldBoard=g_board;const auto oldWide=wideState;const auto oldEpoch=g_epoch;const auto oldToggles=mouseToggles;
    auto next=g_settings;next.UtilityMouseLockKey="RButton";next.UtilityWindowModeKey="Alt+F6";
    {Reload candidate;check(!candidate.Prepare(next)&&candidate.Current()&&g_epoch==oldEpoch&&g_board.generation==oldBoard.generation&&wideState==oldWide&&shortcutToken==0,"utility candidate preparation leaves board projection held keys and shared shortcut unchanged");
     next.UtilityMouseLockKey="MButton";check(candidate.Publish()&&g_settings.UtilityMouseLockKey=="RButton"&&shortcutToken==(VK_F6|(2u<<16))&&g_claimed[VK_F8]&&g_board.generation==oldBoard.generation&&wideState==oldWide,"utility publication uses its own full snapshot and preserves current map toggles and old held presses");}
    check(Message(window,WM_KEYDOWN,VK_F8,LPARAM{1}<<30)&&mouseToggles==oldToggles&&Up(VK_F8)&&!Down(VK_F8),"old utility key repeats stay retired until release and cannot activate the replacement binding");
    check(Message(window,WM_RBUTTONDOWN,MK_RBUTTON,0)&&mouseToggles==oldToggles+1,"fresh replacement mouse shortcut executes the existing action exactly once");Message(window,WM_RBUTTONUP,0,0);Leaving();
    check(Memory::Value<uint32_t>(reinterpret_cast<uintptr_t>(board.data())+0x1B8)==0&&!(wideState&1)&&!g_board.generation&&!g_wideOwned,"normal map exit still restores projection and board ownership retained across reload");
    Reset();{auto target=g_settings;target.UtilityWindowModeKey="Ctrl+F7";Reload candidate;check(!candidate.Prepare(target)&&candidate.Cancel()&&g_settings.UtilityWindowModeKey.empty()&&shortcutToken==0&&!candidate.Current(),"candidate cancellation changes neither utility settings nor shared shortcut reservation");}
    Reset();{auto target=g_settings;target.UtilityWindowModeKey="Ctrl+F7";Reload candidate;check(!candidate.Prepare(target),"unpublished utility candidate prepares before destructor cleanup");}check(shortcutToken==0&&g_settings.UtilityWindowModeKey.empty(),"destruction of an unpublished candidate leaves the live shortcut unchanged");
    Reset();{Reload candidate;auto target=g_settings;target.UtilityMouseLockKey="Ctrl+Ctrl+F8";check(candidate.Prepare(target)!=nullptr&&g_settings.UtilityMouseLockKey=="F8"&&!candidate.Current(),"malformed utility shortcuts fail without replacing live settings");}
    Reset();{Reload candidate;const char* error=nullptr;denyUtilityAllocation=true;try{error=candidate.Prepare(g_settings);}catch(...){error=nullptr;}denyUtilityAllocation=false;check(error&&g_settings.UtilityMouseLockKey=="F8"&&!candidate.Current(),"allocation failure while preparing utilities preserves live settings and leaves no candidate");}
    for(unsigned point=1;point<=5;++point)for(unsigned action=1;action<=8;++action){
        Reset();Down(VK_F12);Up(VK_F12);auto target=g_settings;target.UtilityWideScreenKey="F7";Reload candidate;const bool prepared=!candidate.Prepare(target);queryPoint=point;queryAction=action;
        const auto name="utility final inspection rejects callback changes: point "+std::to_string(point)+" action "+std::to_string(action);
        check(prepared&&!candidate.Current()&&!candidate.Publish()&&g_settings.UtilityWideScreenKey.empty(),name.c_str());
    }
    for(unsigned point=1;point<=5;++point){Reset();auto target=g_settings;target.UtilityWideScreenKey="F7";Reload candidate;inspection=&candidate;queryPoint=point;queryAction=9;check(!candidate.Prepare(target)&&nestedRejected&&candidate.Current(),"utility query callbacks cannot recursively inspect prepare publish or cancel their candidate");}
    Reset();{Reload candidate;check(!candidate.Prepare(g_settings),"utility foreign-thread fixture prepares on the real owning thread");const auto before=validations;std::atomic<bool> rejected{true};std::thread other([&]{for(unsigned i=0;i<20000;++i)if(candidate.Current()||candidate.Prepare(g_settings)==nullptr||candidate.Publish()||candidate.Cancel())rejected=false;});other.join();check(rejected&&validations==before&&candidate.Current(),"20000 foreign-thread utility operations cannot touch host queries or candidate guards");}
    Reset();{auto target=g_settings;target.UtilityWindowModeKey="Alt+F6";Reload candidate;check(!candidate.Prepare(target),"shared window shortcut conflict fixture prepares");shortcutToken=VK_F5;check(!candidate.Current()&&!candidate.Publish()&&shortcutToken==VK_F5&&g_settings.UtilityWindowModeKey.empty(),"a competing window shortcut token is preserved instead of overwritten by a stale candidate");}
    Reset();Leaving();{auto target=g_settings;target.UtilityWindowModeKey="F7";Reload candidate;check(!candidate.Prepare(target)&&candidate.Publish()&&!g_active&&shortcutToken==VK_F7,"main-menu utility reload publishes its new window shortcut without entering a map");}check(Down(VK_F7)&&windowToggles==1,"new window shortcut remains usable in the main menu after reload");Up(VK_F7);
    Reset();bool cycles=true;for(unsigned i=0;i<128;++i){auto target=g_settings;target.UtilityWindowModeKey=i&1?"F7":"Alt+F6";Reload candidate;cycles=cycles&&!candidate.Prepare(target);bool published=false;try{denyUtilityAllocation=true;published=candidate.Current()&&candidate.Publish();}catch(...){published=false;}denyUtilityAllocation=false;cycles=cycles&&published&&shortcutToken==(i&1?VK_F7:(VK_F6|(2u<<16)));}check(cycles,"128 utility reloads validate and publish without allocation while updating shortcut coordination");Leaving();
    // Real ABI checking and owned Detours use a separate image. Never execute
    // a copied Game instruction, destructor or other original native API.
    const auto savedImage=g_image;const auto savedApi=g_api;const auto savedDestructor=g_destructor;const auto savedHost=g_host;
    auto game=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);const auto source=LoadedGame();
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,source.size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));check(game&&source.base&&image,"utility ABI reload fixture allocates a private non-executed Game image");
    if(game&&source.base&&image){
        std::memcpy(image,reinterpret_cast<void*>(source.base),source.size);g_image={reinterpret_cast<uintptr_t>(image),source.size};
        Memory::Write(g_image.Address(kBoardVtable+4),g_image.Address(0x3BFDC0));Memory::Write(g_image.Address(kBoardBodyVtable+8),g_image.Address(0x3BFD23));
        std::vector<BYTE> before(image,image+source.size);g_host=savedHost;g_host.validate=NativeRequirements;g_board={};g_active=false;activeUi=0;g_wideOwned=false;g_wideOriginal=g_wideWritten=0;shortcutToken=0;
        g_api={reinterpret_cast<Unary>(g_image.Address(0xC2340)),reinterpret_cast<Unary>(g_image.Address(0x3C0FB0)),reinterpret_cast<Unary>(g_image.Address(0x3C10B0)),reinterpret_cast<WfeSourceUtilities::Visibility>(g_image.Address(0x356BF0))};
        check(Install(g_image.Address(0x3BFDC0)),"utility lifecycle hook installs on the private image for ownership validation");
        {auto target=g_settings;target.UtilityMouseLockKey="F6";check(target.Valid(),"real utility ABI fixture uses a valid shortcut distinct from the preceding window binding");Reload candidate;check(!candidate.Prepare(target)&&candidate.Current(),"default utility validator recognizes its real destructor trampoline and four native APIs");bool published=false;try{denyUtilityAllocation=true;published=candidate.Publish();}catch(...){published=false;}denyUtilityAllocation=false;check(published,"real utility native validation and publication do not allocate memory");}
        for(DWORD rva:std::array<DWORD,9>{0xC2340u,0x3C0FB0u,0x3C10B0u,0x356BF0u,0x3BFDC0u,0x3BFE59u,0x3BFD23u,kBoardVtable+4,kBoardBodyVtable+8}){
            const BYTE byte=image[rva];image[rva]^=0xFF;Reload candidate;check(candidate.Prepare(g_settings)!=nullptr,"each damaged utility native entry return thunk or vtable reference fails before publication");image[rva]=byte;
        }
        {Reload candidate;check(!candidate.Prepare(g_settings),"owned destructor trampoline corruption fixture prepares");auto bytes=reinterpret_cast<BYTE*>(g_destructor);const BYTE byte=*bytes;DWORD protection=0,ignored=0;const bool writable=VirtualProtect(bytes,1,PAGE_EXECUTE_READWRITE,&protection)!=FALSE;if(writable)*bytes^=0xFF;check(writable&&!candidate.Current()&&!candidate.Publish(),"a changed owned destructor trampoline invalidates the prepared utility snapshot");if(writable){*bytes=byte;VirtualProtect(bytes,1,protection,&ignored);FlushInstructionCache(GetCurrentProcess(),bytes,1);}}
        bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_destructor),reinterpret_cast<PVOID>(DestructorHook))==NO_ERROR;
        if(detached)detached=DetourTransactionCommit()==NO_ERROR;else DetourTransactionAbort();check(detached&&std::memcmp(image,before.data(),source.size)==0,"utility reload fixture restores every private image byte without changing the original module");
        VirtualFree(image,0,MEM_RELEASE);
    }else if(image)VirtualFree(image,0,MEM_RELEASE);
    if(game)FreeLibrary(game);g_image=savedImage;g_api=savedApi;g_destructor=savedDestructor;g_host=savedHost;Reset();
}
int main(){
    using namespace Fixture;using namespace WfeSource;using namespace WfeSourceUtilities;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})&&!g_initialized,"utility initialization rejects missing Game.dll without installing hooks");
    auto invalid=WfeSettings{};invalid.UtilityMouseLockKey="invalid";check(Initialize(invalid)&&!g_initialized,"invalid utility settings cannot install native hooks");
    const auto actual=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(actual&&Signatures(LoadedGame()),"utility clear, board state, visibility and deleting-destructor ABIs match real 1.27a without execution");
    wideAvailable=false;WfeSettings wideRequested;wideRequested.UtilityWideScreenKey="Ctrl+F6";
    check(Initialize(wideRequested)&&!g_initialized&&!g_destructor,"requested widescreen input fails before native hook installation when the projection controller is unavailable");
    wideAvailable=true;if(actual)FreeLibrary(actual);
    auto image=VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_thread=17;g_initialized=true;
    g_host={Ready,Ui,Window,Mouse,Pause,Key,Thread,WindowReady,WindowMode,InterfaceToggle,WideAvailable,WideToggle,WideRestore};g_api={reinterpret_cast<Unary>(Clear),reinterpret_cast<Unary>(StateZero),reinterpret_cast<Unary>(StateOne),reinterpret_cast<WfeSourceUtilities::Visibility>(Fixture::Visibility)};
    Reset();g_settings.UtilityInterfaceKey="Ctrl+F5";keys[VK_CONTROL]=SHORT(0x8000);
    ReloadChecks(check);Reset();g_settings.UtilityInterfaceKey="Ctrl+F5";keys[VK_CONTROL]=SHORT(0x8000);
    {auto next=g_settings;next.UtilityMouseLockKey="Ctrl+F8";Reload candidate;
     check(!candidate.Prepare(next),"utility reload prepares complete settings without toggling any map state");
     check(candidate.Current()&&candidate.Publish()&&g_settings.UtilityMouseLockKey=="Ctrl+F8","utility reload publishes a new shortcut only after successful validation");
     keys[VK_CONTROL]=SHORT(0x8000);check(Down(VK_F8)&&mouseToggles==1,"new utility shortcut dispatches through the existing native action after publication");Up(VK_F8);}
    Reset();g_settings.UtilityInterfaceKey="Ctrl+F5";keys[VK_CONTROL]=SHORT(0x8000);
    check(Down(VK_F5)&&interfaceToggles==1&&g_claimed[VK_F5],"saved interface utility key dispatches to the built-in HUD controller");
    check(Down(VK_F5)&&Message(window,WM_KEYDOWN,VK_F5,LPARAM{1}<<30)&&interfaceToggles==1,"held interface utility shortcuts toggle the HUD exactly once");
    ready=false;check(Up(VK_F5)&&!Down(VK_F5)&&interfaceToggles==1,"interface shortcuts cannot modify the HUD during chat or inactive input");
    ready=true;interfaceResult=false;check(!Down(VK_F5)&&!g_claimed[VK_F5],"unhandled interface toggles preserve input for other handlers");
    interfaceResult=true;Leaving();check(!Down(VK_F5)&&interfaceToggles==2,"interface utility shortcuts cannot run outside a map");
    Reset();g_settings.UtilityWideScreenKey="Ctrl+F6";keys[VK_CONTROL]=SHORT(0x8000);Leaving();ready=false;
    check(Down(VK_F6)&&(wideState&1)&&g_wideOwned&&g_claimed[VK_F6],"widescreen hotkey reaches the shared projection controller in the main menu");
    check(Down(VK_F6)&&Message(window,WM_KEYDOWN,VK_F6,LPARAM{1}<<30)&&wideCalls==1,"held widescreen shortcuts do not repeatedly toggle projection");
    windowReady=false;check(Up(VK_F6)&&!Down(VK_F6)&&wideCalls==1,"widescreen utility blocks chat and background input while releasing owned keys");
    windowReady=true;Entered();check(!(wideState&1)&&!g_wideOwned&&!g_claimed[VK_F6],"entering a new map restores the state preceding a menu widescreen toggle");
    wideResult=false;check(!Down(VK_F6)&&!g_claimed[VK_F6]&&!g_wideOwned,"failed projection toggles leave the input available to other handlers");wideResult=true;
    wideAvailable=false;check(!Down(VK_F6)&&!g_claimed[VK_F6],"unavailable projection controllers never claim a configured utility key");wideAvailable=true;
    Down(VK_F6);Up(VK_F6);uint32_t externalBefore=0,externalWritten=0;WideToggle(externalBefore,externalWritten);WideToggle(externalBefore,externalWritten);
    const auto foreignRevision=wideState;Leaving();
    check(wideState==foreignRevision&&(wideState&1)&&!g_wideOwned,"same-bit foreign projection changes retain their newer revision on map exit");
    Reset();g_settings.UtilityWideScreenKey="Ctrl+F6";keys[VK_CONTROL]=SHORT(0x8000);Down(VK_F6);Up(VK_F6);
    WideToggle(externalBefore,externalWritten);WideToggle(externalBefore,externalWritten);Down(VK_F6);Up(VK_F6);Leaving();
    check((wideState&1)&&!g_wideOwned,"a new widescreen action captures another controller's latest baseline");
    for(int action:{1,5}){
        Reset();g_settings.UtilityWideScreenKey="Ctrl+F6";keys[VK_CONTROL]=SHORT(0x8000);callback=action;
        check(Down(VK_F6)&&!(wideState&1)&&!g_wideOwned&&!g_claimed[VK_F6],"native map-exit or focus callbacks undo an in-flight widescreen change without resurrecting input ownership");
    }
    bool wideCycles=true;
    Reset();g_settings.UtilityWideScreenKey="Ctrl+F6";keys[VK_CONTROL]=SHORT(0x8000);Down(VK_F6);Up(VK_F6);callback=5;Down(VK_F6);Leaving();
    check(!(wideState&1)&&!g_wideOwned,"focus loss during a later projection toggle retains the original map restore baseline");
    for(unsigned i=0;i<128;++i){
        Reset();g_settings.UtilityWideScreenKey="Ctrl+F6";keys[VK_CONTROL]=SHORT(0x8000);wideState=i&1;
        const auto saved=g_settings.Profile();for(unsigned j=0;j<1+i%7;++j){wideCycles=Down(VK_F6)&&Up(VK_F6)&&wideCycles;}
        Leaving();wideCycles=wideCycles&&(wideState&1)==(i&1)&&!g_wideOwned&&!g_wideOriginal&&!g_wideWritten&&g_settings.Profile()==saved;
    }
    check(wideCycles,"128 map cycles restore widescreen baselines without changing saved switches or retaining ownership");
    Reset();g_settings.UtilityWindowModeKey="Ctrl+F7";keys[VK_CONTROL]=SHORT(0x8000);Leaving();ready=false;
    check(Down(VK_F7)&&windowToggles==1&&g_claimed[VK_F7],"window utility shortcut works in the main menu without enabling in-map assistance");
    check(Down(VK_F7)&&Message(window,WM_KEYDOWN,VK_F7,LPARAM{1}<<30)&&windowToggles==1,"held window utility shortcuts switch exactly once");
    windowReady=false;check(Up(VK_F7)&&!Down(VK_F7)&&windowToggles==1,"window utility blocks chat and background input but consumes its owned release");
    windowReady=true;windowResult=false;check(!Down(VK_F7)&&!g_claimed[VK_F7],"failed shared window switching does not swallow unhandled input");
    windowResult=true;thread=18;check(!Down(VK_F7),"foreign UI threads cannot toggle the game window");thread=17;
    keys[VK_LWIN]=SHORT(0x8000);check(!Down(VK_F7),"Windows chords cannot activate a utility window shortcut");keys.fill(0);
    check(!Down(VK_F7),"window utility shortcuts require the configured modifier combination");
    keys[VK_CONTROL]=SHORT(0x8000);callback=5;
    check(Down(VK_F7)&&!g_claimed[VK_F7],"focus loss inside native window switching cannot resurrect input ownership");keys.fill(0);
    Reset();check(Down(VK_F8)&&mouseToggles==1,"saved utility hotkey toggles native mouse locking");
    check(Down(VK_F8)&&Message(window,WM_KEYDOWN,VK_F8,LPARAM{1}<<30)&&mouseToggles==1,"held utility keys and autorepeat cannot toggle repeatedly");
    ready=false;keys[VK_CONTROL]=SHORT(0x8000);check(Up(VK_F8)&&!Up(VK_F8),"claimed key release is consumed even after chat opens or modifiers change");
    check(!Down(VK_F9)&&pauseToggles==0,"chat or inactive readiness blocks utility actions");ready=true;keys.fill(0);
    check(Down(VK_F9)&&pauseToggles==1&&Up(VK_F9),"saved utility hotkey toggles background automatic-pause handling");
    check(Down(VK_F10)&&clears==1&&cleared==reinterpret_cast<uintptr_t>(messages.data())&&Up(VK_F10),"clear messages reaches the native game-message frame only");
    check(Down(VK_F11)&&clears==2&&cleared==reinterpret_cast<uintptr_t>(chat.data())&&Up(VK_F11),"clear chat reaches the separate native chat-history frame");
    check(Down(VK_F12)&&board[0x1B8/4]==1&&states==1&&Up(VK_F12),"multiboard state uses the native expansion call and ABI");
    keys[VK_CONTROL]=SHORT(0x8000);check(Down(VK_F12)&&ui[0x3B0/4]==1&&visibilityCalls==1&&Up(VK_F12),"multiboard visibility changes its native flag and refreshes native layout");keys.fill(0);
    Leaving();check(board[0x1B8/4]==0&&ui[0x3B0/4]==0&&!g_board.generation&&!g_active,"map exit restores owned multiboard state and visibility");
    check(!Down(VK_F8)&&!g_claimed[VK_F8],"utility actions cannot run outside a map");
    Reset();thread=18;check(!Down(VK_F8)&&mouseToggles==0,"foreign threads cannot dispatch utility hotkeys");thread=17;
    Reset();keys[VK_LWIN]=SHORT(0x8000);check(!Down(VK_F8),"Windows combinations remain available to the operating system");keys.fill(0);
    keys[VK_SHIFT]=SHORT(0x8000);check(!Down(VK_F8),"utility combinations require exact Ctrl Alt Shift modifiers");keys.fill(0);
    check(!Message(reinterpret_cast<HWND>(0x5678),WM_KEYDOWN,VK_F8,0)&&mouseToggles==0,"foreign windows cannot dispatch utility actions");
    Down(VK_F8);check(!Message(reinterpret_cast<HWND>(0x5678),WM_KILLFOCUS,0,0)&&Up(VK_F8),"foreign focus notifications cannot steal a claimed game release");
    Down(VK_F8);Message(window,WM_KILLFOCUS,0,0);check(!Up(VK_F8)&&!g_claimed[VK_F8],"game focus loss clears outstanding utility input ownership");
    Reset();g_settings.UtilityMouseLockKey="RButton";Message(window,WM_RBUTTONDOWN,0,0);check(OwnsMouse(VK_RBUTTON)&&!OwnsMouse(VK_F8),"utility input exposes only its claimed mouse buttons to competing input features");Leaving();check(!OwnsMouse(VK_RBUTTON),"utility map exit releases mouse ownership for repeat-right-click");
    const std::array<std::pair<const char*,UINT>,3> buttons{{{"LButton",WM_LBUTTONDOWN},{"RButton",WM_RBUTTONDOWN},{"MButton",WM_MBUTTONDOWN}}};
    for(const auto& button:buttons){Reset();g_settings.UtilityMouseLockKey=button.first;check(Message(window,button.second,0,0)&&mouseToggles==1,"native mouse-button utility bindings dispatch without synthetic input");}
    for(auto button:{XBUTTON1,XBUTTON2}){Reset();g_settings.UtilityMouseLockKey=button==XBUTTON1?"XButton1":"XButton2";check(Message(window,WM_XBUTTONDOWN,MAKEWPARAM(0,button),0)&&mouseToggles==1&&Message(window,WM_XBUTTONUP,MAKEWPARAM(0,button),0),"native side-button utility bindings consume their matching release");}
    for(int delta:{WHEEL_DELTA,-WHEEL_DELTA}){Reset();g_settings.UtilityMouseLockKey=delta>0?"WheelDown":"WheelUp";check(Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(delta)),0)&&Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(delta)),0)&&mouseToggles==2,"wheel utility bindings preserve original INI direction and allow consecutive notches");}
    Reset();g_settings.UtilityMouseLockKey="Ctrl+Alt+Shift+F8";keys[VK_CONTROL]=keys[VK_MENU]=keys[VK_SHIFT]=SHORT(0x8000);check(Down(VK_F8)&&mouseToggles==1,"three-modifier utility keys preserve their saved combination");
    Reset();ui[0]=0;check(!Down(VK_F10)&&!Down(VK_F12)&&clears==0&&states==0,"unknown game UI layouts fail closed before native APIs");
    Reset();messages[0]=0;check(!Down(VK_F10)&&clears==0,"foreign message-frame layouts remain untouched");
    Reset();board[0xB4/4]=0;check(!Down(VK_F12)&&states==0,"multiboard validation includes its secondary native body vtable");
    Reset();board[0x1B8/4]=2;check(!Down(VK_F12)&&states==0,"unknown native multiboard state values fail closed");
    Reset();ui[0x3B0/4]=2;check(!Down(VK_F12)&&states==0,"unknown native visibility values fail closed");
    Reset();ui[0x3AC/4]=0;check(!Down(VK_F12)&&!g_board.generation,"maps without multiboards retain input and UI unchanged");
    Reset();Down(VK_F12);Up(VK_F12);board[0x1B8/4]=0;const auto prior=states;Leaving();check(states==prior&&board[0x1B8/4]==0,"map exit preserves another owner's later state update");
    Reset();keys[VK_CONTROL]=SHORT(0x8000);Down(VK_F12);Up(VK_F12);ui[0x3B0/4]=0;const auto oldVisibility=visibilityCalls;Leaving();check(visibilityCalls==oldVisibility,"map exit preserves another owner's later visibility change");
    Reset();Down(VK_F12);Up(VK_F12);board[0x1B8/4]=0;Down(VK_F12);Up(VK_F12);Leaving();check(board[0x1B8/4]==0,"new utility actions capture current state after another owner changes it");
    Reset();Down(VK_F12);Up(VK_F12);activeUi=reinterpret_cast<uintptr_t>(otherUi.data());Pulse();Leaving();check(board[0x1B8/4]==1&&!g_board.generation,"UI replacement retires ownership without writing to detached frames");
    Reset();callback=1;Down(VK_F12);check(!g_board.generation&&!g_claimed[VK_F12]&&!g_active,"native map-exit callbacks cannot resurrect board or input ownership");
    Reset();Down(VK_F12);Up(VK_F12);callback=1;Leaving();check(!g_board.generation&&board[0x1B8/4]==0&&!g_restoring,"reentrant teardown cannot recursively restore the same multiboard");
    Reset();callback=4;Down(VK_F10);check(!nestedConsumed&&mouseToggles==0&&clears==1,"reentrant native callbacks cannot recursively dispatch utility shortcuts");
    check(Install(reinterpret_cast<uintptr_t>(Fixture::Delete)),"first-party destructor fixture attaches through the production installer");
    Reset();Down(VK_F12);Up(VK_F12);auto firstPartyDelete=reinterpret_cast<WfeSourceUtilities::Delete>(Fixture::Delete);
    const auto self=reinterpret_cast<uintptr_t>(board.data());check(firstPartyDelete(self,7)==self+7&&deleted==self&&deletedFlags==7&&!g_board.generation,"destructor hook retires ownership and preserves flags and return ABI");
    board[0x1B8/4]=0;Down(VK_F12);Up(VK_F12);Leaving();check(board[0x1B8/4]==0,"reused board addresses get a new baseline after destructor retirement");
    Reset();callback=2;Down(VK_F12);check(!g_board.generation,"destruction inside native callbacks cannot create stale board records");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_destructor),reinterpret_cast<PVOID>(DestructorHook));check(DetourTransactionCommit()==NO_ERROR,"first-party destructor fixture detaches cleanly");}
    bool cycles=true;for(unsigned i=0;i<128;++i){Reset();board[0x1B8/4]=i&1;ui[0x3B0/4]=(i>>1)&1;Down(VK_F12);Up(VK_F12);keys[VK_CONTROL]=SHORT(0x8000);Down(VK_F12);Up(VK_F12);Leaving();cycles=cycles&&board[0x1B8/4]==(i&1)&&ui[0x3B0/4]==((i>>1)&1)&&!g_board.generation;}
    check(cycles,"128 map cycles restore both native states without retaining frame ownership");
    const std::array<std::string WfeSettings::*,9> utilityKeys{&WfeSettings::UtilityMouseLockKey,&WfeSettings::UtilityPauseKey,&WfeSettings::UtilityClearMessagesKey,&WfeSettings::UtilityClearChatKey,&WfeSettings::UtilityToggleMultiboardKey,&WfeSettings::UtilityShowHideMultiboardKey,&WfeSettings::UtilityWindowModeKey,&WfeSettings::UtilityWideScreenKey,&WfeSettings::UtilityInterfaceKey};
    for(const auto member:utilityKeys){
        Reset();g_settings={};g_settings.*member="Ctrl+F8";keys[VK_CONTROL]=SHORT(0x8000);
        const auto originalUi=ui;const auto originalBoard=board;const auto epoch=g_epoch;
        check(ReservesMessage(window,WM_KEYDOWN,VK_F8,0)&&!g_claimed[VK_F8]&&g_epoch==epoch&&ui==originalUi&&board==originalBoard&&
            !mouseToggles&&!pauseToggles&&!clears&&!states&&!visibilityCalls&&!windowToggles&&!wideCalls&&!interfaceToggles&&!g_board.generation&&!g_wideOwned,
            "all nine utility reservations leave native actions frames ownership and generation unchanged");
        check(Down(VK_F8)&&g_claimed[VK_F8],"the reserved utility binding activates normally at actual message dispatch");
        check(ReservesMessage(window,WM_KEYUP,VK_F8,0)&&g_claimed[VK_F8]&&ReservesMessage(window,WM_KEYDOWN,VK_F8,LPARAM{1}<<30),"utility release and repeat inspection preserves the existing claim until dispatch");
        check(!ReservesMessage(window,WM_KILLFOCUS,0,0)&&g_claimed[VK_F8]&&Up(VK_F8)&&!g_claimed[VK_F8],"utility inspection does not clear claims on focus or release messages");
        keys[VK_CONTROL]=0;check(!ReservesMessage(window,WM_KEYDOWN,VK_F8,0),"utility reservation uses the same exact saved modifier combination as activation");
        Leaving();
    }
    Reset();ready=false;check(!ReservesMessage(window,WM_KEYDOWN,VK_F8,0),"chat readiness prevents reserving new in-map utility actions");
    ready=true;thread=18;check(!ReservesMessage(window,WM_KEYDOWN,VK_F8,0),"foreign threads cannot reserve utility actions");thread=17;
    check(!ReservesMessage(reinterpret_cast<HWND>(0x5678),WM_KEYDOWN,VK_F8,0),"foreign windows cannot reserve utility actions");Leaving();
    g_initialized=false;g_image={};g_destructor=nullptr;VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

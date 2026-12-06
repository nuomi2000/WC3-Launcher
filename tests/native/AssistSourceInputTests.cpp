#include "../../dllloader/dllloader/AssistSourceInput.cpp"
namespace WfeSourceCamera {bool OwnsMouse(unsigned){return false;}}
#include <iostream>
#include <tuple>
#include <map>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <new>
thread_local bool rejectInputAllocations=false;
thread_local unsigned rejectedInputAllocations=0;
void* operator new(size_t size){
    if(rejectInputAllocations){++rejectedInputAllocations;throw std::bad_alloc();}
    if(auto memory=std::malloc(size?size:1))return memory;throw std::bad_alloc();
}
void operator delete(void* memory) noexcept{std::free(memory);}
void operator delete(void* memory,size_t) noexcept{std::free(memory);}
namespace WfeSourceAutoCast {bool OwnsMouse(unsigned){return false;}}
bool utilityMouseOwned=false;
namespace WfeSourceUtilities {bool OwnsMouse(unsigned){return utilityMouseOwned;}}

namespace {
using namespace WfeSourceInput;
std::array<uintptr_t,300> ui{},chat{},edit{},context{},object{},panel{};
std::array<char,128> buffer{};
const auto own=reinterpret_cast<HWND>(0x1234),other=reinterpret_cast<HWND>(0x5678);
HWND window=own;
bool ready=true,dropAfterUp=false,dropBuffer=false,validCursor=true;
SHORT rightButton=0,ctrl=0,altKey=0,shiftKey=0,winKey=0;
int nativeCallback=0;bool exitAfterSend=false,nestedMessage=false;
std::array<char,128> replacementBuffer{};
DWORD now=1000;
POINT cursor{300,400};RECT bounds{0,0,1000,800};
unsigned timers=0,killed=0;
UINT timerInterval=0;
TIMERPROC callback=nullptr;
std::vector<std::tuple<UINT,WPARAM,LPARAM>> dispatched;
std::vector<uint32_t> chatStates,channels;
std::string sentText;
WfeSourceInput::Reload* reentrantReload=nullptr;
bool reloadReentered=false;
std::map<UINT_PTR,UINT> reloadTimers;
std::vector<UINT_PTR> retiredTimers;
UINT_PTR nextReloadTimer=0xB000;
bool failReloadTimer=false,aliasReloadTimer=false;
int reloadTimerEvent=0,reloadWindowEvent=0,reloadUiEvent=0,reloadKillEvent=0;
uintptr_t reloadUi=0;
unsigned reloadUiCalls=0;
unsigned reloadWindowCalls=0;
unsigned readyCalls=0,modifierKeyCalls=0;
WfeSettings* mutableReloadArgument=nullptr;
UINT_PTR WINAPI ReloadTimer(HWND target,UINT_PTR id,UINT interval,TIMERPROC proc){
    if(target||id||!proc||failReloadTimer)return 0;
    if(aliasReloadTimer)return g_timer;
    const auto timer=++nextReloadTimer;reloadTimers[timer]=interval;
    if(mutableReloadArgument){mutableReloadArgument->RightClickDelayMs=99;mutableReloadArgument->QuickChatMessage="mutated argument";mutableReloadArgument=nullptr;}
    if(reloadTimerEvent==1){reloadTimerEvent=0;Leaving();}
    return timer;
}
BOOL WINAPI ReloadKill(HWND target,UINT_PTR id){
    if(target)return FALSE;const bool existed=reloadTimers.erase(id)!=0;retiredTimers.push_back(id);
    if(reloadKillEvent==1){reloadKillEvent=0;Leaving();}
    return existed;
}
HWND ReloadWindow(){
    ++reloadWindowCalls;
    if(reloadWindowEvent==1){reloadWindowEvent=0;Leaving();}
    if(reloadWindowEvent==2){reloadWindowEvent=0;reloadReentered=reentrantReload->Publish();}
    return window;
}
uintptr_t ReloadUi(){++reloadUiCalls;if(reloadUiEvent==1){reloadUiEvent=0;Leaving();}return reloadUi;}
bool Ready(){++readyCalls;return ready;}
uintptr_t Ui(){return reinterpret_cast<uintptr_t>(ui.data());}
HWND Window(){return window;}
LRESULT Dispatch(HWND target,UINT msg,WPARAM key,LPARAM flags){
    if(target!=own)return 0;dispatched.emplace_back(msg,key,flags);
    if(msg==WM_KEYDOWN&&key==VK_RETURN){sentText=reinterpret_cast<const char*>(edit[0x1E4/4]);chat[0x1DC/4]=0;if(exitAfterSend)Leaving();}
    if(msg==WM_RBUTTONUP&&dropAfterUp)ready=false;
    return 1;
}
SHORT WINAPI KeyFixture(int key){if(key==VK_CONTROL||key==VK_MENU||key==VK_LWIN||key==VK_RWIN)++modifierKeyCalls;return key==VK_RBUTTON?rightButton:key==VK_CONTROL?ctrl:key==VK_MENU?altKey:key==VK_SHIFT?shiftKey:key==VK_LWIN?winKey:0;}
DWORD WINAPI Tick(){return now;}
BOOL WINAPI Cursor(LPPOINT point){*point=cursor;return validCursor;}
BOOL WINAPI Client(HWND,LPPOINT){return TRUE;}
BOOL WINAPI Rect(HWND,LPRECT rect){*rect=bounds;return TRUE;}
UINT_PTR WINAPI TimerFixture(HWND target,UINT_PTR id,UINT interval,TIMERPROC proc){
    if(target||id)return 0;++timers;timerInterval=interval;callback=proc;return 0x9876;
}
BOOL WINAPI KillTimerFixture(HWND target,UINT_PTR id){if(target||id!=0x9876)return FALSE;++killed;return TRUE;}
void __fastcall OpenFixture(uintptr_t self,uintptr_t,uint32_t open){
    if(self!=reinterpret_cast<uintptr_t>(chat.data()))return;
    chatStates.push_back(open);chat[0x1DC/4]=open;
    if(dropBuffer&&open)edit[0x1E4/4]=0;
    if(open&&nativeCallback==1){nativeCallback=0;Leaving();}
    if(open&&nativeCallback==4){nativeCallback=0;nestedMessage=Message(own,WM_KEYDOWN,VK_F10,0);}
    if(open&&nativeCallback==6){nativeCallback=0;reloadReentered=reentrantReload->Publish();}
}
void __fastcall ChannelFixture(uintptr_t,uintptr_t,uint32_t channel){channels.push_back(channel);
    if(nativeCallback==2){nativeCallback=0;edit[0x1E4/4]=reinterpret_cast<uintptr_t>(replacementBuffer.data());}
    if(nativeCallback==3){nativeCallback=0;ui[0x3FC/4]=0;}
    if(nativeCallback==5){nativeCallback=0;Leaving();}
}
}
int main(){
    using namespace WfeSource;using namespace WfeSourceInput;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_initialized,"source input backend rejects absent Game.dll");
    auto invalid=WfeSettings{};invalid.QuickChatMessage="\n";
    check(Initialize(invalid)!=nullptr&&!g_initialized,"invalid input settings cannot start assistance");
    const auto actual=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(actual&&Signatures(LoadedGame()),"native chat open/channel signatures match real 1.27a without execution");if(actual)FreeLibrary(actual);
    bool keys=true;for(int i=0;i<=9;++i)keys &= Key("NumPad"+std::to_string(i))==VK_NUMPAD0+i;
    for(int i=1;i<=12;++i)keys &= Key("F"+std::to_string(i))==VK_F1+i-1;
    check(keys&&!Key("F0")&&!Key("F13")&&!Key("F01")&&!Key("NumPad10"),"all saved quick-chat key choices have exact virtual-key mappings");
    check(std::string(ChatBytes(std::string(128,'a')).data()).size()==127,"native chat text is bounded to 127 bytes plus terminator");
    std::string chinese;for(int i=0;i<90;++i)chinese+=u8"中";
    const auto unicode=ChatBytes(chinese);
    check(strlen(unicode.data())==126&&MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,unicode.data(),-1,nullptr,0)==43,
        "long Chinese chat text truncates at a complete UTF-8 character");
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};
    g_host={Ready,Ui,Window,Dispatch,KeyFixture,Tick,Cursor,Client,Rect,TimerFixture,KillTimerFixture};
    ui[0x3FC/4]=reinterpret_cast<uintptr_t>(chat.data());chat[0x1E0/4]=reinterpret_cast<uintptr_t>(edit.data());edit[0x1E4/4]=reinterpret_cast<uintptr_t>(buffer.data());
    *reinterpret_cast<uintptr_t*>(image+kCursorContext)=reinterpret_cast<uintptr_t>(context.data());context[0x16C/4]=reinterpret_cast<uintptr_t>(object.data());object[0]=0x12345678;
    g_chatOpen=reinterpret_cast<ChatCall>(OpenFixture);g_chatChannel=reinterpret_cast<ChatCall>(ChannelFixture);
    g_initialized=true;g_settings=WfeSettings{};
    Entered();check(timers==0,"disabled repeat-right-click installs no timer");
    check(Message(own,WM_KEYDOWN,VK_NUMPAD6,0)&&sentText==u8"汽水好胖"&&chatStates==std::vector<uint32_t>{0,1}&&channels==std::vector<uint32_t>{0}&&dispatched.size()==2,
        "quick chat preserves native close/open/all-channel/send sequence using the game's UTF-8 buffer");
    check(std::get<0>(dispatched[0])==WM_KEYDOWN&&std::get<1>(dispatched[0])==VK_RETURN&&std::get<0>(dispatched[1])==WM_KEYUP,
        "quick-chat sends only native owner-window Enter down/up messages");
    const auto sentCount=dispatched.size();Message(own,WM_KEYDOWN,VK_NUMPAD6,1u<<30);
    check(dispatched.size()==sentCount&&Message(own,WM_KEYUP,VK_NUMPAD6,0),"claimed quick-chat repeats and key-up cannot leak into the game");
    check(!Message(own,WM_KEYDOWN,VK_NUMPAD6,0)&&dispatched.size()==sentCount,"rapid new quick-chat presses respect the send guard");
    now+=300;ready=false;check(!Message(own,WM_KEYDOWN,VK_NUMPAD6,0),"chat/focus readiness gate blocks quick chat");ready=true;
    ctrl=0x8000;check(!Message(own,WM_KEYDOWN,VK_NUMPAD6,0),"modifier shortcuts keep their original behavior");ctrl=0;
    chat[0x1DC/4]=1;check(!Message(own,WM_KEYDOWN,VK_NUMPAD6,0),"an already open chat draft cannot be overwritten");chat[0x1DC/4]=0;
    check(!Message(other,WM_KEYDOWN,VK_NUMPAD6,0)&&!Message(own,WM_SYSKEYDOWN,VK_NUMPAD6,0),"foreign windows and system key combinations cannot send quick chat");
    g_settings.QuickChat=false;check(!Message(own,WM_KEYDOWN,VK_NUMPAD6,0),"disabled quick chat leaves its key untouched");g_settings.QuickChat=true;
    dropBuffer=true;check(!SendChat()&&chat[0x1DC/4]==0,"a replaced/unavailable edit buffer safely closes the source-opened chat");
    dropBuffer=false;edit[0x1E4/4]=reinterpret_cast<uintptr_t>(buffer.data());
    g_settings.QuickChatMessage=chinese;now+=300;check(SendChat()&&sentText.size()==126,"native send delivers only complete bounded UTF-8 characters");
    g_settings.RepeatRightClick=true;Leaving();Entered();
    check(timers==1&&g_timer==0x9876&&timerInterval==5&&callback,"repeat uses a unique UI-thread timer and the saved interval");
    {
        rightButton=0;
        const auto beforeReady=readyCalls,beforeMods=modifierKeyCalls;
        for(unsigned i=0;i<10;++i)Pulse();
        callback(nullptr,WM_TIMER,g_timer,0);
        check(readyCalls==beforeReady&&modifierKeyCalls==beforeMods,
            "R-04 Repeat short-circuits on unpressed VK_RBUTTON before invoking CanInteract or modifier GetKeyState queries");
    }
    dispatched.clear();rightButton=0x8000;Pulse();now+=4;Pulse();
    check(dispatched.empty(),"repeat waits for the configured elapsed time");now+=1;Pulse();
    check(dispatched.size()==2&&std::get<0>(dispatched[0])==WM_RBUTTONUP&&std::get<0>(dispatched[1])==WM_RBUTTONDOWN&&
        std::get<1>(dispatched[1])==MK_RBUTTON&&std::get<2>(dispatched[1])==MAKELPARAM(300,400),
        "repeat dispatches native right-button up/down at the current client cursor position");
    rightButton=0;Pulse();now+=100;rightButton=0x8000;Pulse();check(dispatched.size()==2,"releasing and pressing again restarts the repeat delay");
    ready=false;now+=100;Pulse();ready=true;Pulse();check(dispatched.size()==2,"chat or focus loss clears an armed repeat");
    object[0]=g_image.Address(kCommandVtable);now+=100;Pulse();check(dispatched.size()==2,"repeat never clicks a command button");object[0]=0x12345678;
    ui[0x408/4]=reinterpret_cast<uintptr_t>(object.data());Pulse();check(dispatched.size()==2,"repeat excludes native top-level UI panels");ui[0x408/4]=0;
    ui[0x3D0/4]=reinterpret_cast<uintptr_t>(panel.data());panel[0x4C]=reinterpret_cast<uintptr_t>(object.data());Pulse();check(dispatched.size()==2,"repeat excludes native submenu buttons");panel[0x4C]=0;
    validCursor=false;Pulse();validCursor=true;cursor={1100,900};Pulse();cursor={300,400};Pulse();
    check(dispatched.size()==2,"failed/outside cursor positions never dispatch synthetic mouse messages");
    now+=10;dropAfterUp=true;Pulse();dropAfterUp=false;ready=true;
    check(dispatched.size()==3&&std::get<0>(dispatched.back())==WM_RBUTTONUP,"focus loss during a repeat pair suppresses the remaining button-down");
    const auto beforeTimer=dispatched.size();callback(nullptr,WM_TIMER,g_timer+1,0);check(dispatched.size()==beforeTimer,"foreign timer IDs cannot trigger source repeat");
    now+=10;callback(nullptr,WM_TIMER,g_timer,0);check(dispatched.size()==beforeTimer+2,"owned thread timer delivers repeat on the same UI thread");
    Leaving();check(killed==1&&!g_timer&&!g_active,"leaving a map cancels only the owned timer and pending input");
    now+=100;Pulse();check(dispatched.size()==beforeTimer+2,"inactive source input cannot click after map teardown");
    Leaving();g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"QuickChatSendToAll":false,"QuickChatBindings":[{"Key":"NumPad6","Message":"first"},{"Key":"F10","Message":"second"}]})"));
    Entered();now+=1000;channels.clear();
    check(Message(own,WM_KEYDOWN,VK_F10,0)&&sentText=="second","multiple saved quick-chat rows dispatch their matching native message");
    now+=300;check(SendChat()&&!channels.empty()&&channels.back()==1,"saved ally-only quick-chat choice reaches the native chat channel");
    auto resetChat=[&]{Leaving();g_settings={};g_settings.QuickChatKey="F10";g_settings.QuickChatMessage="fixture";ready=true;window=own;dropBuffer=false;dropAfterUp=false;nativeCallback=0;exitAfterSend=false;ctrl=altKey=shiftKey=winKey=rightButton=0;utilityMouseOwned=false;
        ui[0x3FC/4]=reinterpret_cast<uintptr_t>(chat.data());chat[0x1E0/4]=reinterpret_cast<uintptr_t>(edit.data());edit[0x1E4/4]=reinterpret_cast<uintptr_t>(buffer.data());chat[0x1DC/4]=0;buffer.fill(0);replacementBuffer.fill(0);dispatched.clear();channels.clear();chatStates.clear();Entered();now+=1000;};
    resetChat();g_settings.QuickChatKey="Ctrl+Alt+Shift+F10";ctrl=altKey=shiftKey=SHORT(0x8000);
    check(Message(own,WM_SYSKEYDOWN,VK_F10,0)&&sentText=="fixture","quick-chat exact Ctrl Alt Shift combinations reach native send");
    ctrl=altKey=shiftKey=0;ready=false;check(Message(own,WM_SYSKEYUP,VK_F10,0),"claimed quick-chat release survives modifier and chat-readiness changes");
    resetChat();shiftKey=SHORT(0x8000);check(!Message(own,WM_KEYDOWN,VK_F10,0)&&dispatched.empty(),"extra unconfigured modifiers cannot select another quick-chat row");
    resetChat();winKey=SHORT(0x8000);check(!Message(own,WM_KEYDOWN,VK_F10,0),"Windows shortcut combinations cannot send quick chat");
    const std::array<std::tuple<const char*,UINT,UINT>,3> mouse{{{"LButton",WM_LBUTTONDOWN,WM_LBUTTONUP},{"RButton",WM_RBUTTONDOWN,WM_RBUTTONUP},{"MButton",WM_MBUTTONDOWN,WM_MBUTTONUP}}};
    for(const auto& [key,down,up]:mouse){resetChat();g_settings.QuickChatKey=key;check(Message(own,down,0,0)&&sentText=="fixture"&&Message(own,up,0,0),"quick-chat mouse rows dispatch once and consume their owned release");}
    for(auto button:{XBUTTON1,XBUTTON2}){resetChat();g_settings.QuickChatKey=button==XBUTTON1?"XButton1":"XButton2";check(Message(own,WM_XBUTTONDOWN,MAKEWPARAM(0,button),0)&&Message(own,WM_XBUTTONUP,MAKEWPARAM(0,button),0),"quick-chat side-button rows preserve the native handled input pair");}
    for(int delta:{WHEEL_DELTA,-WHEEL_DELTA}){resetChat();g_settings.QuickChatKey=delta>0?"WheelDown":"WheelUp";check(Message(own,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(delta)),0)&&sentText=="fixture","quick-chat wheel rows preserve the original INI direction");}
    resetChat();Message(own,WM_KEYDOWN,VK_F10,0);const auto oneSend=dispatched.size();check(Message(own,WM_KEYDOWN,VK_F10,LPARAM{1}<<30)&&dispatched.size()==oneSend,"quick-chat keyboard autorepeat cannot send duplicate native messages");
    check(!Message(other,WM_KILLFOCUS,0,0)&&Message(own,WM_KEYUP,VK_F10,0),"foreign focus events cannot discard quick-chat release ownership");
    now+=300;Message(own,WM_KEYDOWN,VK_F10,0);Message(own,WM_ACTIVATE,WA_INACTIVE,0);check(!Message(own,WM_KEYUP,VK_F10,0),"native inactive-window events release pending quick-chat input ownership");
    resetChat();nativeCallback=2;check(Message(own,WM_KEYDOWN,VK_F10,0)&&sentText=="fixture"&&buffer[0]==0&&std::string(replacementBuffer.data())=="fixture","native channel callbacks replacing the edit buffer receive text only in the new allocation");
    resetChat();nativeCallback=1;check(!Message(own,WM_KEYDOWN,VK_F10,0)&&dispatched.empty()&&!g_active&&!g_claimed[VK_F10],"map exit during native chat opening prevents channel send and stale key ownership");
    resetChat();nativeCallback=3;check(!Message(own,WM_KEYDOWN,VK_F10,0)&&dispatched.empty()&&buffer[0]==0,"native channel callbacks replacing the chat frame cannot write to the old edit buffer");
    resetChat();nativeCallback=5;check(!Message(own,WM_KEYDOWN,VK_F10,0)&&dispatched.empty()&&!g_active,"map exit during native channel selection cannot dispatch Enter to a stale map");
    resetChat();nativeCallback=4;check(Message(own,WM_KEYDOWN,VK_F10,0)&&!nestedMessage&&dispatched.size()==2,"native chat callbacks cannot recursively dispatch another quick-chat message");
    resetChat();exitAfterSend=true;check(Message(own,WM_KEYDOWN,VK_F10,0)&&dispatched.size()==1&&!g_active&&!g_claimed[VK_F10]&&!g_sentChat,"map exit during Enter down prevents stale Enter up and preserves lifecycle resets");
    resetChat();g_settings.QuickChatKey="RButton";g_settings.RepeatRightClick=true;rightButton=SHORT(0x8000);Message(own,WM_RBUTTONDOWN,0,0);dispatched.clear();Pulse();now+=100;Pulse();check(dispatched.empty(),"a claimed quick-chat right-button cannot also run the repeat-right-click feature");
    resetChat();g_settings.RepeatRightClick=true;rightButton=SHORT(0x8000);utilityMouseOwned=true;Pulse();now+=100;Pulse();check(dispatched.empty(),"claimed utility mouse buttons cannot also run the repeat-right-click feature");
    bool cycles=true;for(unsigned i=0;i<128;++i){resetChat();g_settings.QuickChatSendToAll=(i&1)!=0;cycles=cycles&&Message(own,WM_KEYDOWN,VK_F10,0)&&channels.back()==((i&1)?0u:1u);Leaving();cycles=cycles&&!g_active&&!g_claimed[VK_F10]&&!g_sentChat;}
    check(cycles,"128 quick-chat map cycles preserve channel selection and clear all pending send state");
    resetChat();const auto originalChat=chat,originalEdit=edit,originalUi=ui;const auto originalBuffer=buffer;const auto epoch=g_epoch;
    check(ReservesMessage(own,WM_KEYDOWN,VK_F10,0)&&chat==originalChat&&edit==originalEdit&&ui==originalUi&&buffer==originalBuffer&&
        chatStates.empty()&&channels.empty()&&dispatched.empty()&&!g_claimed[VK_F10]&&!g_sentChat&&g_epoch==epoch,"quick-chat reservation leaves the native chat buffer callbacks claims and send timing untouched");
    check(Message(own,WM_KEYDOWN,VK_F10,0)&&dispatched.size()==2,"a reserved quick-chat key still sends exactly once during real dispatch");
    check(ReservesMessage(own,WM_KEYUP,VK_F10,0)&&g_claimed[VK_F10]&&ReservesMessage(own,WM_KEYDOWN,VK_F10,LPARAM{1}<<30)&&dispatched.size()==2,"quick-chat repeat and release inspection cannot send again or release its claim");
    check(!ReservesMessage(own,WM_KILLFOCUS,0,0)&&g_claimed[VK_F10]&&Message(own,WM_KEYUP,VK_F10,0)&&!g_claimed[VK_F10],"quick-chat inspection leaves focus and release ownership changes to actual dispatch");
    check(!ReservesMessage(own,WM_KEYDOWN,VK_F10,0),"quick-chat throttling is respected by queue reservation");
    now+=300;chat[0x1DC/4]=1;check(!ReservesMessage(own,WM_KEYDOWN,VK_F10,0),"queue reservation cannot acquire keys over an open native chat draft");chat[0x1DC/4]=0;
    edit[0x1E4/4]=0;check(!ReservesMessage(own,WM_KEYDOWN,VK_F10,0),"unavailable native chat buffers cannot reserve quick-chat keys");edit[0x1E4/4]=reinterpret_cast<uintptr_t>(buffer.data());
    g_settings.QuickChatMessage="";check(!ReservesMessage(own,WM_KEYDOWN,VK_F10,0),"empty quick-chat text cannot reserve input");g_settings.QuickChatMessage="fixture";
    ready=false;check(!ReservesMessage(own,WM_KEYDOWN,VK_F10,0),"chat and focus readiness gate also blocks queue reservation");ready=true;
    check(!ReservesMessage(other,WM_KEYDOWN,VK_F10,0),"foreign windows cannot reserve quick-chat input");Leaving();
    // Exercise the actual component candidate while using first-party chat and
    // timer callbacks. Signature bytes below are data; never execute Game.dll.
    DWORD oldProtection=0;VirtualProtect(image,0xC00000,PAGE_EXECUTE_READWRITE,&oldProtection);
    const BYTE openCode[]{0x55,0x8B,0xEC,0x56,0x8B,0x75,8,0x57,0x8B,0xF9};
    const BYTE channelCode[]{0x55,0x8B,0xEC,0x81,0xEC,0x84,0,0,0};
    std::memcpy(image+kChatOpen,openCode,sizeof(openCode));std::memcpy(image+kChatChannel,channelCode,sizeof(channelCode));
    auto resetReload=[&]{
        Leaving();g_host={Ready,ReloadUi,ReloadWindow,Dispatch,KeyFixture,Tick,Cursor,Client,Rect,ReloadTimer,ReloadKill};
        g_thread=GetCurrentThreadId();g_initialized=true;g_image={reinterpret_cast<uintptr_t>(image),0xC00000};
        g_settings={};g_settings.QuickChatKey="F10";g_settings.QuickChatMessage="before";
        ready=true;window=own;reloadUi=Ui();dropBuffer=dropAfterUp=exitAfterSend=false;
        nativeCallback=reloadTimerEvent=reloadWindowEvent=reloadUiEvent=reloadKillEvent=0;reloadReentered=false;
        failReloadTimer=aliasReloadTimer=false;mutableReloadArgument=nullptr;reentrantReload=nullptr;
        ctrl=altKey=shiftKey=winKey=rightButton=0;utilityMouseOwned=false;
        ui[0x3FC/4]=reinterpret_cast<uintptr_t>(chat.data());chat[0x1E0/4]=reinterpret_cast<uintptr_t>(edit.data());edit[0x1E4/4]=reinterpret_cast<uintptr_t>(buffer.data());chat[0x1DC/4]=0;
        buffer.fill(0);dispatched.clear();channels.clear();chatStates.clear();retiredTimers.clear();Entered();now+=1000;
    };
    resetReload();auto requested=g_settings;requested.QuickChatKey="F11";requested.QuickChatMessage="after";requested.QuickChatSendToAll=false;requested.RepeatRightClick=true;requested.RightClickDelayMs=23;
    {
        Reload update;const auto oldEpoch=g_epoch;const auto oldSettings=g_settings.Profile();const auto oldBuffer=buffer;
        check(!update.Prepare(requested)&&update.Current()&&g_epoch==oldEpoch&&g_settings.Profile()==oldSettings&&!g_timer&&buffer==oldBuffer&&reloadTimers.size()==1,
            "reload preparation allocates a distinct inactive timer without publishing settings or touching chat");
        const auto staged=reloadTimers.begin()->first;Timer(nullptr,WM_TIMER,staged,0);
        check(dispatched.empty()&&!g_repeatArmed,"a prepared timer cannot run input before the candidate is published");
        check(Message(own,WM_KEYDOWN,VK_F10,0)&&sentText=="before","current quick chat remains usable while a new input candidate is only prepared");
        rightButton=SHORT(0x8000);check(update.Publish()&&!update.Current()&&g_timer==staged&&g_settings.QuickChatMessage=="after"&&g_settings.RightClickDelayMs==23,
            "publishing replaces the complete input snapshot and adopts exactly the prepared timer");
        const auto count=dispatched.size();now+=1000;
        check(ReservesMessage(own,WM_KEYDOWN,VK_F10,LPARAM{1}<<30)&&Message(own,WM_KEYDOWN,VK_F10,LPARAM{1}<<30)&&Message(own,WM_KEYUP,VK_F10,0)&&dispatched.size()==count,
            "old held quick-chat presses retain repeat and release ownership across a changed binding");
        check(Message(own,WM_KEYDOWN,VK_F11,0)&&sentText=="after"&&channels.back()==1&&Message(own,WM_KEYUP,VK_F11,0),
            "the newly published key message and target channel reach the actual native chat route");
        dispatched.clear();Pulse();now+=100;Pulse();check(dispatched.empty(),"a right button held during publication cannot continue an old repeat sequence");
        rightButton=0;Pulse();rightButton=SHORT(0x8000);Pulse();now+=22;Pulse();check(dispatched.empty(),"a released and newly pressed repeat key waits for the new interval");
        now+=1;Pulse();check(dispatched.size()==2,"a fresh repeat press uses the published timer delay and native up down pair");
        check(update.Cancel()&&reloadTimers.count(staged)==1,"disposing a published candidate never destroys the timer now owned by the active module");
    }
    {
        requested=g_settings;requested.RightClickDelayMs=31;Reload update;const auto timer=g_timer;const auto oldSettings=g_settings.Profile();
        check(!update.Prepare(requested)&&reloadTimers.size()==2&&g_timer==timer&&g_settings.Profile()==oldSettings,"a changed interval prepares a second timer while preserving the active one");
        check(update.Cancel()&&reloadTimers.size()==1&&reloadTimers.count(timer)&&g_settings.Profile()==oldSettings,"cancelled preparation releases only its new timer and leaves all current settings intact");
    }
    {
        requested=g_settings;Reload unchanged;const auto timer=g_timer;
        check(!unchanged.Prepare(requested)&&reloadTimers.size()==1&&unchanged.Publish()&&unchanged.Cancel()&&g_timer==timer&&reloadTimers.count(timer),"an unchanged repeat interval reuses its current timer without taking a second lease");
        requested.RightClickDelayMs=41;const auto old=g_settings.Profile();
        {Reload abandoned;check(!abandoned.Prepare(requested)&&reloadTimers.size()==2,"an abandoned candidate owns only its separately prepared timer");}
        check(reloadTimers.size()==1&&reloadTimers.count(timer)&&g_settings.Profile()==old,"candidate destruction cancels its staged timer without touching current input");
    }
    {
        requested=g_settings;requested.RightClickDelayMs=37;Reload update;const auto timer=g_timer;const auto oldSettings=g_settings.Profile();failReloadTimer=true;
        check(update.Prepare(requested)&&!update.Current()&&!update.Publish()&&g_timer==timer&&reloadTimers.size()==1&&g_settings.Profile()==oldSettings,"timer allocation failure cannot publish a partial snapshot or cancel the active timer");failReloadTimer=false;
        aliasReloadTimer=true;check(update.Prepare(requested)&&g_timer==timer&&reloadTimers.count(timer)&&!retiredTimers.empty()&&retiredTimers.back()!=timer,"an aliased allocator result cannot take or cancel the live timer");aliasReloadTimer=false;
    }
    {
        requested=g_settings;requested.QuickChat=false;requested.RepeatRightClick=false;const auto old=g_timer;Reload update;
        check(!update.Prepare(requested)&&reloadTimers.size()==1&&update.Publish()&&!g_timer&&!g_settings.QuickChat&&!g_settings.RepeatRightClick,"explicit opt-outs publish without starting any replacement timer");
        dispatched.clear();Timer(nullptr,WM_TIMER,old,0);check(dispatched.empty()&&reloadTimers.count(old),"a queued old callback is harmless before its timer lease is retired");
        check(update.Cancel()&&reloadTimers.empty(),"final cleanup removes the previous timer after publication");
    }
    resetReload();
    {
        requested=g_settings;requested.QuickChatMessage="new text";Reload update;const auto old=g_settings.Profile();
        check(!update.Prepare(requested),"quick-chat-only reload preparation requires no timer");
        reentrantReload=&update;nativeCallback=6;
        check(Message(own,WM_KEYDOWN,VK_F10,0)&&sentText=="before"&&!reloadReentered&&g_settings.Profile()==old,"native chat reentry cannot publish settings midway through the existing send");
        check(update.Publish()&&g_sentChat&&!Message(own,WM_KEYDOWN,VK_F11,0),"publishing after native send retains its send throttle and unconfigured key behavior");
        Message(own,WM_KEYUP,VK_F10,0);check(!Message(own,WM_KEYDOWN,VK_F10,0),"reloading cannot bypass the active quick-chat send throttle");
    }
    resetReload();
    {
        requested=g_settings;requested.RepeatRightClick=true;Reload update;reloadTimerEvent=1;const auto old=g_settings.Profile();
        check(update.Prepare(requested)&&!update.Current()&&!g_active&&!g_timer&&reloadTimers.empty()&&g_settings.Profile()==old,"map exit inside timer creation rejects and cleans the new candidate without changing saved input options");
    }
    resetReload();
    {
        requested=g_settings;requested.RepeatRightClick=true;Reload update;mutableReloadArgument=&requested;
        check(!update.Prepare(requested)&&update.Publish()&&g_settings.RightClickDelayMs==5&&g_settings.QuickChatMessage=="before"&&reloadTimers.at(g_timer)==5,"preparation owns a deep snapshot even when a native callback edits its caller argument");
    }
    resetReload();
    {
        requested=g_settings;requested.QuickChatMessage="candidate";Reload update;check(!update.Prepare(requested),"lifecycle rejection fixture prepares its candidate");
        reloadUi+=4;check(!update.Current()&&!update.Publish()&&g_settings.QuickChatMessage=="before","a replaced UI root invalidates preparation before any input settings can publish");reloadUi-=4;
        window=other;check(!update.Publish()&&g_settings.QuickChatMessage=="before","a replaced owner window invalidates preparation without publishing");window=own;
        Leaving();Entered();check(!update.Publish()&&g_settings.QuickChatMessage=="before","leaving and reentering the same window invalidates the prior map generation");
    }
    resetReload();
    {
        requested=g_settings;Reload update;reloadWindowEvent=1;const auto calls=reloadUiCalls;
        check(update.Prepare(requested)&&reloadUiCalls==calls&&!g_active,"a lifecycle change during window lookup stops preparation before querying a retired UI");
    }
    resetReload();
    {
        requested=g_settings;Reload update;reloadUiEvent=1;check(update.Prepare(requested)&&!g_active&&!update.Current(),"a lifecycle change during UI lookup cannot leave a publishable input candidate");
    }
    resetReload();
    {
        requested=g_settings;Reload update;check(!update.Prepare(requested),"reentrant candidate fixture prepares on the owning game thread");reentrantReload=&update;reloadWindowEvent=2;
        check(update.Current()&&!reloadReentered&&g_settings.QuickChatMessage=="before","candidate validation rejects recursive publication from a native window lookup");
        bool otherPrepare=false,otherPublish=true,otherCancel=true;std::thread foreign([&]{Reload other;otherPrepare=other.Prepare(requested)!=nullptr;otherPublish=update.Publish();otherCancel=update.Cancel();});foreign.join();
        check(otherPrepare&&!otherPublish&&!otherCancel&&update.Current(),"foreign threads cannot prepare publish or cancel a game-thread input candidate");
        requested.QuickChatMessage="modified after prepare";check(update.Publish()&&g_settings.QuickChatMessage=="before","later caller edits do not mutate the owned candidate");
    }
    resetReload();
    {
        requested=g_settings;Reload update;check(!update.Prepare(requested),"concurrent foreign-validation fixture prepares its native input candidate");
        std::atomic<bool> started{false},stop{false};std::atomic<unsigned> foreignValid{0};unsigned ownerRejected=0;
        std::thread foreign([&]{started=true;while(!stop.load())if(update.Current())++foreignValid;});
        while(!started.load())std::this_thread::yield();
        for(unsigned i=0;i<20000;++i)ownerRejected+=!update.Current();
        stop=true;foreign.join();
        check(!foreignValid&&ownerRejected==0&&update.Publish(),"20000 concurrent foreign inspections cannot mutate validation guards or reject the legitimate game-thread candidate");
    }
    resetReload();
    {
        requested=g_settings;requested.QuickChatMessage="allocation-free commit";Reload update;
        check(!update.Prepare(requested),"allocation-failure fixture completes candidate preparation first");
        bool threw=false,published=false;rejectedInputAllocations=0;rejectInputAllocations=true;
        try{published=update.Publish();}catch(const std::bad_alloc&){threw=true;}
        rejectInputAllocations=false;
        check(!threw&&published&&!rejectedInputAllocations&&g_settings.QuickChatMessage=="allocation-free commit","publishing a fully prepared native input candidate performs no heap allocation");
    }
    resetReload();
    {
        requested=g_settings;Reload first,second;check(!first.Prepare(requested)&&!second.Prepare(requested),"two independent candidates can be prepared without disturbing current input");
        check(first.Publish()&&!second.Current()&&!second.Publish(),"a committed candidate invalidates other candidates prepared from the previous generation");
    }
    resetReload();
    {
        requested=g_settings;requested.RightClickDelayMs=0;Reload update;const auto old=g_settings.Profile();
        check(update.Prepare(requested)&&!update.Current()&&g_settings.Profile()==old&&reloadTimers.empty(),"invalid settings are rejected without allocating a timer or changing current input");
        requested=g_settings;check(!update.Prepare(requested),"a rejected candidate can be prepared again with valid settings");
        image[kChatOpen]=0xCC;check(!update.Publish()&&g_settings.Profile()==old,"changed native chat instructions invalidate a prepared candidate before publication");image[kChatOpen]=openCode[0];
    }
    resetReload();
    {
        Leaving();requested=g_settings;requested.QuickChat=false;requested.RepeatRightClick=true;requested.RightClickDelayMs=27;Reload update;
        check(!update.Prepare(requested)&&update.Publish()&&update.Cancel()&&!g_timer&&reloadTimers.empty()&&!g_settings.QuickChat,"preparing while outside a map preserves disabled chat and allocates no unused repeat timer");
        Entered();check(g_timer&&reloadTimers.at(g_timer)==27,"the first map entered after inactive publication starts the newly saved repeat interval");
    }
    resetReload();
    {
        requested=g_settings;requested.QuickChat=false;Reload off;image[kChatOpen]=0xCC;
        check(!off.Prepare(requested)&&off.Publish()&&!g_settings.QuickChat,"a disabled native chat feature does not require or call its unavailable ABI");
        requested.QuickChat=true;Reload on;check(on.Prepare(requested)&&!on.Current()&&!g_settings.QuickChat,"enabling chat with an unavailable native ABI rejects the whole candidate");image[kChatOpen]=openCode[0];
    }
    resetReload();
    {
        requested=g_settings;requested.RepeatRightClick=true;Reload update;check(!update.Prepare(requested)&&update.Publish(),"repeat cleanup callback fixture commits its new timer");update.Cancel();
        requested=g_settings;requested.RightClickDelayMs=17;Reload next;check(!next.Prepare(requested)&&next.Publish(),"changed repeat interval commits before retiring its previous timer");
        reloadKillEvent=1;check(next.Cancel()&&!g_active&&!g_timer&&reloadTimers.empty(),"map exit inside old-timer cleanup releases the newly active timer without reviving either generation");
    }
    resetReload();
    bool reloadCycles=true;for(unsigned i=0;i<128;++i){
        requested=g_settings;requested.QuickChatMessage="cycle-"+std::to_string(i);requested.RepeatRightClick=(i&1)!=0;requested.RightClickDelayMs=5+i%30;
        Reload update;reloadCycles=reloadCycles&&!update.Prepare(requested)&&update.Publish()&&update.Cancel()&&g_settings.QuickChatMessage==requested.QuickChatMessage&&reloadTimers.size()==((i&1)?1u:0u);
    }
    Leaving();check(reloadCycles&&reloadTimers.empty(),"128 alternating input reloads preserve exact options and leave no staged or active timer after map exit");
    resetReload();g_host.timer=SetTimer;g_host.killTimer=KillTimer;
    {
        auto pump=[](MSG& message){const auto deadline=GetTickCount64()+1000;do{if(PeekMessageW(&message,nullptr,WM_TIMER,WM_TIMER,PM_REMOVE))return true;Sleep(1);}while(GetTickCount64()<deadline);return false;};
        requested=g_settings;requested.RepeatRightClick=true;requested.RightClickDelayMs=20;Reload update;
        const bool prepared=!update.Prepare(requested);MSG pending{};const auto beforeWindow=reloadWindowCalls;const bool queued=prepared&&pump(pending);
        if(queued)DispatchMessageW(&pending);
        check(prepared&&queued&&!g_timer&&reloadWindowCalls==beforeWindow,"a real queued Windows timer callback cannot run a merely prepared input candidate");
        check(update.Publish()&&g_timer&&g_timerWindow==own&&pending.wParam==g_timer,"the production candidate allocates and adopts the real Windows timer observed in its native queue");update.Cancel();
        MSG active{};const bool activeQueued=pump(active);const auto beforeActive=reloadWindowCalls;if(activeQueued)DispatchMessageW(&active);
        check(activeQueued&&reloadWindowCalls>beforeActive&&!g_repeatRequireRelease,"a real published timer dispatch reaches the production pulse and observes physical release");
        MSG stale{};const bool staleQueued=pump(stale);
        const auto firstTimer=g_timer;requested.RightClickDelayMs=40;Reload next;
        check(!next.Prepare(requested)&&next.Publish()&&g_timer&&g_timer!=firstTimer,"a real interval change uses a distinct native timer without replacing the active ID during preparation");
        const auto beforeStale=reloadWindowCalls;if(staleQueued)DispatchMessageW(&stale);
        check(staleQueued&&reloadWindowCalls==beforeStale,"a real queued callback for the old timer is inert immediately after interval publication");
        check(next.Cancel(),"real native old-timer cleanup completes on its owning thread");
        requested.RepeatRightClick=false;Reload off;check(!off.Prepare(requested)&&off.Publish()&&off.Cancel()&&!g_timer,"explicit disabling retires the real Windows thread timer and retains the saved opt-out");
    }
    Leaving();g_thread=0;g_initialized=false;g_image={};VirtualFree(image,0,MEM_RELEASE);
    return failures?1:0;
}

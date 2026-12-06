#include "../../dllloader/dllloader/AssistSourceAutoCast.cpp"
#include "../../dllloader/dllloader/AssistSourceInput.cpp"
#ifndef WFE_SOURCE_INPUT_ROUTING
namespace WfeSourceCamera {bool OwnsMouse(unsigned){return false;}}
#endif
#include <iostream>
#include <tuple>
#include <limits>
#include <map>
#include <thread>
#include <atomic>
#ifndef WFE_SOURCE_INPUT_ROUTING
#include <cstdlib>
#include <new>
thread_local bool rejectAutoAllocations=false;
thread_local unsigned rejectedAutoAllocations=0;
void* operator new(size_t size){if(rejectAutoAllocations){++rejectedAutoAllocations;throw std::bad_alloc();}if(auto memory=std::malloc(size?size:1))return memory;throw std::bad_alloc();}
void operator delete(void* memory) noexcept{std::free(memory);}
void operator delete(void* memory,size_t) noexcept{std::free(memory);}
#endif

#ifndef WFE_SOURCE_AUTOCAST_REAL_WINDOW
namespace WfeSourceWindow {bool CanInteract(){return false;}uintptr_t GameUi(){return 0;}HWND GameWindow(){return nullptr;}LRESULT ForwardMessage(HWND,UINT,WPARAM,LPARAM){return 0;}}
#endif
#ifndef WFE_SOURCE_INPUT_ROUTING
namespace WfeSourceUtilities {bool OwnsMouse(unsigned){return false;}}
#endif

#include "AssistSourceAutoCastFixture.inl"
int main(){
    using namespace WfeSourceAutoCast;using namespace WfeSource;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_initialized,"auto-cast rejects absent Game.dll");auto invalid=WfeSettings{};invalid.AutoCastMouseDelayMs=0;check(Initialize(invalid)!=nullptr,"invalid delay settings cannot start auto-cast");
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_thread=17;g_initialized=true;
    g_host={ReadyFixture,Ui,Window,Dispatch,Thread,Key,Tick,Cursor,Client,Rect,SetTimerFixture,KillTimerFixture};
    Entered();check(timers==1&&g_timer==0xABCD&&interval==20&&callback,"auto-cast creates a unique UI-thread timer using the saved delay");
    leftSide=0x8000;Pulse();now+=19;Pulse();check(messages.empty(),"held side buttons wait for their repeat interval");now+=1;Pulse();
    check(messages.size()==2&&std::get<0>(messages[0])==WM_XBUTTONUP&&std::get<1>(messages[0])==(WPARAM{XBUTTON1}<<16)&&std::get<0>(messages[1])==WM_XBUTTONDOWN&&std::get<1>(messages[1])==((WPARAM{XBUTTON1}<<16)|MK_XBUTTON1),"XBUTTON1 repeats its own native up/down messages instead of left/right clicks");
    leftSide=0;rightSide=0x8000;Pulse();now+=20;Pulse();check(messages.size()==4&&(std::get<1>(messages.back())>>16)==XBUTTON2,"XBUTTON2 has an independent repeat identity");
    leftSide=0x8000;Pulse();now+=20;Pulse();check(messages.size()==6&&(std::get<1>(messages.back())>>16)==XBUTTON1,"both held side buttons retain original XBUTTON1 priority");
    auto before=messages.size();ready=false;now+=50;Pulse();ready=true;Pulse();check(messages.size()==before,"chat or focus loss cancels a repeat and re-arms on return");
    control=0x8000;now+=50;Pulse();check(messages.size()==before,"modifier shortcuts cannot trigger source repeats");control=0;
    cursor={1001,400};Pulse();cursor={300,400};validCursor=false;Pulse();validCursor=true;Pulse();check(messages.size()==before,"failed/out-of-client cursor positions never inject input");
    now+=20;loseAfterUp=true;Pulse();loseAfterUp=false;ready=true;check(messages.size()==before+1&&std::get<0>(messages.back())==WM_XBUTTONUP,"losing focus between side-button messages suppresses the next press");
    leftSide=rightSide=0;Pulse();before=messages.size();now+=50;callback(nullptr,WM_TIMER,g_timer+1,0);check(messages.size()==before,"foreign timer IDs cannot dispatch auto-cast input");
    std::array<BYTE,0x200> command{};const auto cmd=reinterpret_cast<uintptr_t>(command.data());Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(ClickFixture));Memory::Write(g_image.Address(0x98F6A8+0x6C),g_image.Address(0x2000));Memory::Write(cmd,g_image.Address(0x98F6A8));Memory::Write(cmd+0x190,uintptr_t{0x5678});Memory::Write(cmd+0x138,0x10u);
    check(Cast(cmd,false,true)&&clicks==1&&mode==1&&Memory::Value<uint32_t>(cmd+0x138)==0x10&&g_pending,"explicit command binding invokes native left activation and restores its temporary flag");
    Pulse();check(messages.size()==before&&g_pending,"quick cast waits for a positive native targeting state");Memory::Write(Ui()+0x1BC,uintptr_t{1});Pulse();check(messages.size()==before+2&&std::get<0>(messages[before])==WM_LBUTTONDOWN&&std::get<0>(messages[before+1])==WM_LBUTTONUP&&!g_pending,"positive targeting dispatches one bounded owner-window click pair");
    before=messages.size();check(Cast(cmd,true,true)&&mode==4&&!g_pending,"autocast toggles use native right activation without a target click");Pulse();check(messages.size()==before,"toggle operations cannot leak an extra left click");
    Cast(cmd,false,true);now+=251;Pulse();check(messages.size()==before&&!g_pending,"expired pending casts cannot click a later ability");
    Cast(cmd,false,true);ready=false;Pulse();ready=true;check(messages.size()==before&&!g_pending,"chat/focus readiness cancels pending casting");
    Cast(cmd,false,true);check(!Message(window,WM_KEYDOWN,VK_RETURN,0)&&!g_pending,"opening chat cancels pending input while preserving the physical Enter key");
    Cast(cmd,false,true);Message(window,WM_KILLFOCUS,0,0);check(!g_pending&&!g_armed,"focus messages cancel all pending source input");
    Cast(cmd,false,true);loseAfterDown=true;Pulse();loseAfterDown=false;ready=true;check(messages.size()==before+2&&std::get<0>(messages.back())==WM_LBUTTONUP,"a delivered left press is completed even if its native callback opens chat");before=messages.size();
    changeFlags=true;Cast(cmd,false,false);changeFlags=false;check(Memory::Value<uint32_t>(cmd+0x138)==0x40,"a competing native callback's command flags are preserved");
    replaceContext=true;Cast(cmd,false,true);replaceContext=false;check(Memory::Value<uint32_t>(cmd+0x138)==0x42&&!g_pending,"a replaced command context retains its new flags and cannot queue a stale target click");Memory::Write(cmd+0x190,uintptr_t{0x5678});
    recurse=true;auto oldClicks=clicks;Cast(cmd,false,false);recurse=false;check(clicks==oldClicks+1&&!g_dispatching,"reentrant command activation cannot recursively cast");
    Memory::Write(cmd+0x190,uintptr_t{0});oldClicks=clicks;check(!Cast(cmd,false,true)&&clicks==oldClicks,"inactive commands cannot be activated");Memory::Write(cmd+0x190,uintptr_t{0x5678});
    thread=18;leftSide=0x8000;Pulse();check(!Cast(cmd,false,true)&&messages.size()==before,"foreign threads cannot mutate command state or input");thread=17;leftSide=0;
    Leaving();check(killed==1&&!g_timer&&!g_active&&!g_pending,"map teardown cancels only the owned timer and pending casting");Pulse();check(messages.size()==before,"no input is dispatched after leaving the map");
    g_settings.AutoCast=false;Entered();check(timers==1&&!g_timer,"disabled auto-cast installs no mouse timer");leftSide=0x8000;now+=100;Pulse();check(messages.size()==before,"disabled auto-cast leaves held side buttons unchanged");leftSide=0;check(Cast(cmd,false,true)&&g_pending,"explicit smart cast stays independent of the held-key repetition switch");Leaving();
    g_settings.AutoCast=true;g_settings.AutoCastMouseDelayMs=1;Entered();check(interval==20,"legacy minimum repeat delay is retained without rewriting the saved value");Leaving();
    std::array<BYTE,0x300> portrait{},grid{},row{},cells{},unit{},book{},bookState{},inventory{},itemCells{};
    const auto p=reinterpret_cast<uintptr_t>(portrait.data()),gr=reinterpret_cast<uintptr_t>(grid.data()),r=reinterpret_cast<uintptr_t>(row.data()),ce=reinterpret_cast<uintptr_t>(cells.data());
    const auto u=reinterpret_cast<uintptr_t>(unit.data()),bo=reinterpret_cast<uintptr_t>(book.data()),bs=reinterpret_cast<uintptr_t>(bookState.data()),inv=reinterpret_cast<uintptr_t>(inventory.data()),ic=reinterpret_cast<uintptr_t>(itemCells.data());
    Memory::Write(Ui()+0x3C4,p);Memory::Write(p+0x1F8,u);Memory::Write(u+0x30,0x48303030u);
    Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(UnitClassFixture));Memory::Write(g_image.Address(0x5000+0x1C),g_image.Address(0x2100));Memory::Write(u,g_image.Address(0x5000));
    Memory::Write(Ui()+0x3C8,gr);Memory::Write(gr+0x124,3u);Memory::Write(gr+0x128,4u);Memory::Write(gr+0x154,r);
    for(unsigned y=0;y<3;++y){Memory::Write(r+y*0x10+4,4u);Memory::Write(r+y*0x10+8,ce+y*16);}
    for(unsigned i=0;i<12;++i)Memory::Write(ce+i*4,cmd);
    Memory::Write(p+0x148,inv);Memory::Write(inv+0x12C,6u);Memory::Write(inv+0x130,ic);for(unsigned i=0;i<6;++i)Memory::Write(ic+i*8+4,cmd);
    auto settings=nlohmann::json::object();settings["CommandBindings"]=nlohmann::json::array();
    for(unsigned i=0;i<42;++i)settings["CommandBindings"].push_back({{"Key",i==0?"Q":i==12?"1":i==18?"W":i==30?"E":""},{"SmartCast",false}});
    Jump(g_image.Address(0x46F440),reinterpret_cast<uintptr_t>(AbilityFixture));
    g_settings=WfeSettings::Parse(settings);Entered();oldClicks=clicks;
    check(Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks+1,"configured ability cell executes the current native command");Message(window,WM_KEYUP,'Q',0);
    oldClicks=clicks;check(Message(window,WM_KEYDOWN,'1',0)&&clicks==oldClicks+1,"configured inventory cell executes its own native item command");Message(window,WM_KEYUP,'1',0);
    Memory::Write(gr+0x1BC,bs);Memory::Write(bs+8,uintptr_t{1});oldClicks=clicks;
    check(Message(window,WM_KEYDOWN,'W',0)&&clicks==oldClicks+1,"spellbook and learn panel selects its separate key table");Message(window,WM_KEYUP,'W',0);Memory::Write(gr+0x1BC,uintptr_t{0});
    shop=true;oldClicks=clicks;check(Message(window,WM_KEYDOWN,'E',0)&&clicks==oldClicks+1,"shop selection chooses shop keys instead of ordinary ability keys");Message(window,WM_KEYUP,'E',0);shop=false;
    std::array<std::array<BYTE,0x200>,18> commands{};
    for(unsigned i=0;i<18;++i){const auto c=reinterpret_cast<uintptr_t>(commands[i].data());Memory::Write(c,g_image.Address(0x98F6A8));Memory::Write(c+0x190,uintptr_t{0x5678});Memory::Write(c+0x138,0x10u);
        if(i<12)Memory::Write(ce+i*4,c);else Memory::Write(ic+(i-12)*8+4,c);}
    for(unsigned i=0;i<42;++i){
        g_settings=WfeSettings{};g_settings.CommandBindings[i].Key="Q";
        shop=i>=30;Memory::Write(gr+0x1BC,i>=18&&i<30?bs:uintptr_t{0});oldClicks=clicks;
        const auto slot=i<18?i:i<30?i-18:i-30;
        const auto nativeBefore=commands;const auto claimedBefore=g_claimed;const auto heroBefore=g_heroClaimed;const auto unitsBefore=g_unitClaimed;
        const auto inputBefore=messages.size(),previewBefore=previewCalls;g_pending=true;
        check(ReservesMessage(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks&&commands==nativeBefore&&g_claimed==claimedBefore&&g_heroClaimed==heroBefore&&g_unitClaimed==unitsBefore&&g_pending&&messages.size()==inputBefore&&previewCalls==previewBefore,
            "all 42 command reservations are read-only and preserve pending casts claims native buttons and preview ownership");g_pending=false;
        check(Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks+1&&seenCommand==reinterpret_cast<uintptr_t>(commands[slot].data()),"every configured cell resolves its distinct live native button");
        check(ReservesMessage(window,WM_KEYUP,'Q',0)&&g_claimed['Q'],"reserved physical releases preserve source ownership until actual window dispatch");
        check(Message(window,WM_KEYUP,'Q',0),"every claimed command key-up is consumed without forwarding a stray release");
    }
    shop=false;Memory::Write(gr+0x1BC,uintptr_t{0});Memory::Write(gr+0x124,1u);Memory::Write(gr+0x128,0u);Memory::Write(r+4,12u);
    for(unsigned i=0;i<12;++i){g_settings=WfeSettings{};g_settings.CommandBindings[i].Key="Q";oldClicks=clicks;
        check(Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks+1&&seenCommand==reinterpret_cast<uintptr_t>(commands[i].data()),"native single-row command layouts resolve every cell independently of their column metadata");Message(window,WM_KEYUP,'Q',0);}
    Memory::Write(gr+0x124,3u);Memory::Write(gr+0x128,4u);Memory::Write(r+4,4u);
    shop=false;Memory::Write(gr+0x1BC,uintptr_t{0});g_settings=WfeSettings{};g_settings.CommandBindings[0]={"Q",true};
    oldClicks=clicks;before=messages.size();Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Pulse();
    check(clicks==oldClicks+1&&messages.size()==before+2,"per-cell smart cast confirms one target while a normal cell leaves targeting native");
    g_settings.CommandBindings[0].SmartCast=false;before=messages.size();Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Pulse();check(messages.size()==before,"disabling one cell's smart cast does not create a target click");
    oldClicks=clicks;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYDOWN,'Q',LPARAM{1}<<30);Message(window,WM_KEYUP,'Q',0);check(clicks==oldClicks+2,"enabled auto-cast retains native held-key repetition");
    g_settings.AutoCast=false;oldClicks=clicks;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYDOWN,'Q',LPARAM{1}<<30);Message(window,WM_KEYUP,'Q',0);check(clicks==oldClicks+1,"disabled auto-cast consumes repeats without repeatedly executing a command");g_settings.AutoCast=true;
    oldClicks=clicks;check(!Message(window,WM_KEYDOWN,'Q',LPARAM{1}<<30)&&clicks==oldClicks,"a repeat whose first press belongs elsewhere is never stolen");
    g_settings.HotkeysHeroesOnly=true;Memory::Write(u+0x30,0x68303030u);check(!Message(window,WM_KEYDOWN,'Q',0),"hero-only command keys preserve nonhero shortcuts");Memory::Write(u+0x30,0x48303030u);check(Message(window,WM_KEYDOWN,'Q',0),"hero-only command keys accept a native hero");Message(window,WM_KEYUP,'Q',0);g_settings.HotkeysHeroesOnly=false;
    ready=false;oldClicks=clicks;check(!Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks,"chat or lost foreground leaves physical command keys untouched");ready=true;
    Memory::Write(Ui()+0x258,1u);check(!Message(window,WM_KEYDOWN,'Q',0),"native modal UI prevents command execution");Memory::Write(Ui()+0x258,0u);
    g_settings.AutoCast=false;g_settings.CommandBindings[0].SmartCast=true;before=messages.size();
    Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Pulse();
    check(messages.size()==before+2&&!g_pending,"per-cell smart cast confirms normally when held-key and side-button repetition are disabled");g_settings.AutoCast=true;g_settings.CommandBindings[0].SmartCast=false;
    g_settings.CommandBindings[1]={"Shift+Q",false};shift=0x8000;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);
    check(seenCommand==reinterpret_cast<uintptr_t>(commands[1].data()),"an explicit Shift binding wins over the ordinary key's queue fallback");shift=0;g_settings.CommandBindings[1]={};
    g_settings.CommandBindings[0].Key="Ctrl+Q";control=0x8000;oldClicks=clicks;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);
    check(clicks==oldClicks+1,"explicit modifier chords reach the native command without bypassing unrelated modifiers");control=0;
    check(!Message(window,WM_KEYDOWN,'Q',0),"modifier chords do not activate on an unmodified key");g_settings.CommandBindings[0].Key="Q";
    g_settings.AutocastToggleKey="Alt";alt=0x8000;Message(window,WM_SYSKEYDOWN,'Q',0);Message(window,WM_SYSKEYUP,'Q',0);alt=0;
    check(mode==4&&!g_pending,"autocast helper invokes native right activation and does not queue a left click");g_settings.AutocastToggleKey="";
    Jump(g_image.Address(0xBE3A0),reinterpret_cast<uintptr_t>(SelfFixture));Memory::Write(g_image.Address(0x5000+0x10),g_image.Address(0xBE3A0));Memory::Write(bo,g_image.Address(0x5000));Memory::Write(Ui()+0x3F4,bo);
    g_settings.SelfCastKey="Ctrl";g_settings.AutoCast=false;control=0x8000;before=messages.size();Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Pulse();control=0;
    check(selfClicks==1&&seenPortrait==bo&&messages.size()==before&&!g_pending,"self cast confirms through the native portrait with no cursor click even when auto-cast is disabled");g_settings.SelfCastKey="";g_settings.AutoCast=true;
    g_settings.CommandBindings[0].SmartCast=true;before=messages.size();Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Memory::Write(p+0x1F8,uintptr_t{0});Pulse();Memory::Write(p+0x1F8,u);
    check(messages.size()==before&&!g_pending,"selection changes cancel pending cell confirmation instead of clicking a new unit's command");
    Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYDOWN,VK_RETURN,0);ready=false;
    check(Message(window,WM_KEYUP,'Q',0)&&!g_pending,"opening chat cancels targeting but completes ownership of the old key release");ready=true;
    auto nativeCommand=reinterpret_cast<uintptr_t>(commands[0].data());Memory::Write(nativeCommand+0x190,uintptr_t{0});oldClicks=clicks;
    check(Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks,"a bound empty cell cannot fall through to a legacy shortcut");Message(window,WM_KEYUP,'Q',0);Memory::Write(nativeCommand+0x190,uintptr_t{0x5678});
    Memory::Write(gr+0x124,0xFFFFFFFFu);oldClicks=clicks;check(Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks,"corrupt native grid dimensions cannot index or invoke arbitrary buttons");Message(window,WM_KEYUP,'Q',0);Memory::Write(gr+0x124,3u);
    g_settings.CommandBindings[0].SmartCast=false;Message(window,WM_KEYDOWN,'Q',0);Memory::Write(p+0x1F8,uintptr_t{0});oldClicks=clicks;
    check(Message(window,WM_KEYDOWN,'Q',LPARAM{1}<<30)&&clicks==oldClicks,"a held owned key stays consumed after its command selection disappears");Memory::Write(p+0x1F8,u);
    Message(window,WM_KILLFOCUS,0,0);ready=false;check(Message(window,WM_KEYUP,'Q',0),"focus loss retains ownership of the already consumed press until release");ready=true;
    g_settings.AutoCast=false;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KILLFOCUS,0,0);oldClicks=clicks;
    check(Message(window,WM_KEYDOWN,'Q',0)&&clicks==oldClicks+1,"a fresh physical press after a lost release clears stale ownership");Message(window,WM_KEYUP,'Q',0);
    // Replay native mouse messages against actual command, targeting and repeat paths.
    struct MouseCase { const char* name; unsigned code; UINT down,up; WPARAM w; };
    const std::array<MouseCase,7> mouseCases{{
        {"LButton",VK_LBUTTON,WM_LBUTTONDOWN,WM_LBUTTONUP,MK_LBUTTON},
        {"RButton",VK_RBUTTON,WM_RBUTTONDOWN,WM_RBUTTONUP,MK_RBUTTON},
        {"MButton",VK_MBUTTON,WM_MBUTTONDOWN,WM_MBUTTONUP,MK_MBUTTON},
        {"XButton1",VK_XBUTTON1,WM_XBUTTONDOWN,WM_XBUTTONUP,MAKEWPARAM(MK_XBUTTON1,XBUTTON1)},
        {"XButton2",VK_XBUTTON2,WM_XBUTTONDOWN,WM_XBUTTONUP,MAKEWPARAM(MK_XBUTTON2,XBUTTON2)},
        // Original WFE names its wheel directions opposite to Windows' signed delta.
        {"WheelUp",0x60000,WM_MOUSEWHEEL,0,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA))},
        {"WheelDown",0x70000,WM_MOUSEWHEEL,0,MAKEWPARAM(0,WHEEL_DELTA)},
    }};
    for(const auto& mouse:mouseCases){
        g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[0]={mouse.name,false};
        const auto parsed=WfeCommandKeys::Parse(mouse.name);
        check(parsed.code==mouse.code&&parsed.modifiers==0&&g_settings.Valid(),"original mouse/wheel names parse and validate without changing saved keys");
        oldClicks=clicks;before=messages.size();
        const bool consumed=Message(window,mouse.down,mouse.w,MAKELPARAM(300,400));
        check(consumed&&clicks==oldClicks+1&&seenCommand==nativeCommand&&messages.size()==before,"bound mouse/wheel executes the native cell without forwarding a second game action");
        if(mouse.up){
            ready=false;
            check(Message(window,mouse.up,mouse.w,0)&&!Message(window,mouse.up,mouse.w,0),"an owned mouse release is consumed once even after chat opens");
            ready=true;
        }
    }
    for(unsigned i=0;i<42;++i){
        const auto& mouse=mouseCases[i%mouseCases.size()];
        g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[i]={mouse.name,false};
        shop=i>=30;Memory::Write(gr+0x1BC,i>=18&&i<30?bs:uintptr_t{0});oldClicks=clicks;
        const auto slot=i<18?i:i<30?i-18:i-30;
        check(Message(window,mouse.down,mouse.w,0)&&clicks==oldClicks+1&&seenCommand==reinterpret_cast<uintptr_t>(commands[slot].data()),
            "mouse/wheel bindings resolve every distinct ability, item, spellbook and shop cell");
        if(mouse.up)Message(window,mouse.up,mouse.w,0);
    }
    shop=false;Memory::Write(gr+0x1BC,uintptr_t{0});
    g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[0]={"Q",false};
    g_settings.SelfCastKey="MButton";middleButton=0x8000;const auto beforeSelf=selfClicks;before=messages.size();
    Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Pulse();middleButton=0;
    check(selfClicks==beforeSelf+1&&messages.size()==before,"a held physical mouse helper confirms self-cast through the original portrait action");
    g_settings.SelfCastKey="";g_settings.AutocastToggleKey="XButton2";rightSide=0x8000;
    Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);rightSide=0;
    check(mode==4&&!g_pending,"a held physical side-button helper toggles native autocast without a target click");
    g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[0]={"WheelDown",false};
    oldClicks=clicks;
    check(Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,1),0)&&clicks==oldClicks+1,"fine-resolution wheel events preserve original WFE per-message activation");
    g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[0]={"Ctrl+XButton1",true};control=0x8000;
    oldClicks=clicks;before=messages.size();Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_CONTROL|MK_XBUTTON1,XBUTTON1),MAKELPARAM(300,400));
    Message(window,WM_XBUTTONUP,MAKEWPARAM(MK_CONTROL,XBUTTON1),0);Pulse();control=0;
    check(clicks==oldClicks+1&&messages.size()==before+2&&!g_pending,"mouse modifier chords support independent smart cast while repetition is disabled");
    check(!Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0),"mouse chords do not match when the required modifier is absent");
    g_settings.CommandBindings[0]={"MButton",false};oldClicks=clicks;
    check(Message(window,WM_MBUTTONDBLCLK,MK_MBUTTON,MAKELPARAM(5,-1))&&clicks==oldClicks+1,"mouse double-click coordinates are never interpreted as a keyboard repeat flag");Message(window,WM_MBUTTONUP,0,0);
    g_settings.CommandBindings[0]={"WheelDown",false};oldClicks=clicks;
    check(Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,240),0)&&clicks==oldClicks+1,"one native wheel message activates once even with a multi-notch delta");
    oldClicks=clicks;
    check(!Message(window,WM_MOUSEWHEEL,0,0)&&!Message(window,WM_MOUSEHWHEEL,MAKEWPARAM(0,120),0)&&clicks==oldClicks,"zero-delta and horizontal-wheel messages stay native");
    check(!Message(window,WM_XBUTTONDOWN,MAKEWPARAM(0,3),0),"unknown side-button identities stay native");
    ready=false;oldClicks=clicks;
    check(!Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0)&&clicks==oldClicks,"chat/focus guards preserve unclaimed mouse and wheel input");ready=true;
    g_settings=WfeSettings{};g_settings.CommandBindings[0]={"XButton1",false};leftSide=0x8000;
    oldClicks=clicks;before=messages.size();Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0);Pulse();now+=19;Pulse();
    const bool delayed=clicks==oldClicks+1;now+=1;Pulse();
    check(delayed&&clicks==oldClicks+2&&messages.size()==before,"held bound side buttons repeat their command at the saved interval without leaking native mouse messages");
    Message(window,WM_XBUTTONUP,MAKEWPARAM(0,XBUTTON1),0);leftSide=0;Pulse();oldClicks=clicks;now+=100;Pulse();
    check(clicks==oldClicks&&messages.size()==before,"releasing a bound side button stops command repetition");
    ready=false;leftSide=0x8000;Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0);ready=true;Pulse();now+=100;Pulse();
    check(clicks==oldClicks&&messages.size()==before,"a configured side-button press that started in chat is never stolen by the repeat timer");
    leftSide=0;Pulse();
    g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[0]={"RButton",false};rightButton=0x8000;
    WfeSourceInput::g_initialized=true;WfeSourceInput::g_active=true;WfeSourceInput::g_image=g_image;
    WfeSourceInput::g_settings=WfeSettings{};WfeSourceInput::g_settings.RepeatRightClick=true;
    WfeSourceInput::g_host={ReadyFixture,Ui,Window,Dispatch,Key,Tick,Cursor,Client,Rect,SetTimerFixture,KillTimerFixture};
    Memory::Write(g_image.Address(0xBBA0D0),g_image.Address(0x6000));Memory::Write(g_image.Address(0x616C),g_image.Address(0x7000));Memory::Write(g_image.Address(0x7000),0x12345678u);
    Message(window,WM_RBUTTONDOWN,MK_RBUTTON,0);before=messages.size();WfeSourceInput::Pulse();now+=100;WfeSourceInput::Pulse();
    check(messages.size()==before,"bound right-button commands suppress the competing native right-click repeater");
    Message(window,WM_RBUTTONUP,0,0);rightButton=0;WfeSourceInput::Pulse();g_settings.CommandBindings[0]={};rightButton=0x8000;
    WfeSourceInput::Pulse();now+=100;WfeSourceInput::Pulse();
    check(messages.size()==before+2,"unbound right clicks retain the original native repeat behavior");
    WfeSourceInput::g_active=false;WfeSourceInput::g_initialized=false;WfeSourceInput::g_timer=0;WfeSourceInput::g_timerWindow=nullptr;rightButton=0;
    g_settings=WfeSettings{};g_settings.AutoCast=false;g_settings.CommandBindings[0]={"Q",true};Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);
    check(g_pending&&!Message(window,WM_LBUTTONDOWN,MK_LBUTTON,0)&&!g_pending,"unbound physical mouse input still cancels a pending keyboard confirmation");
    // Real message -> hero grid -> native selection/camera ABIs, without executing game code.
    std::array<BYTE,0x200> heroGrid{},heroPlayer{},heroManager{},heroWar3{},heroCamera{},node{};
    std::array<std::array<BYTE,0x200>,7> heroButtons{};
    std::array<std::array<BYTE,0x300>,7> heroUnits{};
    std::array<std::array<BYTE,0xD0>,7> positions{};
    std::array<std::array<uintptr_t,4>,7> heroRows{};
    std::array<uintptr_t,7> heroItems{};
    const auto hgrid=reinterpret_cast<uintptr_t>(heroGrid.data()),hp=reinterpret_cast<uintptr_t>(heroPlayer.data()),hm=reinterpret_cast<uintptr_t>(heroManager.data()),hw=reinterpret_cast<uintptr_t>(heroWar3.data()),hc=reinterpret_cast<uintptr_t>(heroCamera.data());
    heroNode=reinterpret_cast<uintptr_t>(node.data());Memory::Write(heroNode+0xC,0x2B61676Cu);
    Jump(g_image.Address(0x1DB310),reinterpret_cast<uintptr_t>(HeroClear));Jump(g_image.Address(0x26FF80),reinterpret_cast<uintptr_t>(HeroSelect));Jump(g_image.Address(0x2735E0),reinterpret_cast<uintptr_t>(HeroFinish));Jump(g_image.Address(0x3599F0),reinterpret_cast<uintptr_t>(HeroRefresh));Jump(g_image.Address(0x344750),reinterpret_cast<uintptr_t>(HeroCamera));Jump(g_image.Address(0x37350),reinterpret_cast<uintptr_t>(HeroNode));
    Memory::Write(g_image.Address(0xBE4238),hw);Memory::Write(hw+0x28,uint16_t{3});Memory::Write(hw+0x58+3*4,hp);Memory::Write(hp+0x30,uint8_t{3});Memory::Write(hp+0x34,hm);
    Memory::Write(Ui()+0x254,hc);Memory::Write(Ui()+0x3DC,hgrid);Memory::Write(hgrid+0x124,7u);Memory::Write(hgrid+0x154,reinterpret_cast<uintptr_t>(heroRows.data()));
    Memory::Write(g_image.Address(0x5000+0x1C),g_image.Address(0x2100));
    for(unsigned i=0;i<7;++i){
        const auto hu=reinterpret_cast<uintptr_t>(heroUnits[i].data()),hb=reinterpret_cast<uintptr_t>(heroButtons[i].data()),pos=reinterpret_cast<uintptr_t>(positions[i].data());
        Memory::Write(hu,g_image.Address(0x5000));Memory::Write(hu+0xC,i+1);Memory::Write(hu+0x10,104u);Memory::Write(hu+0x28,pos);
        Memory::Write(pos,g_image.Address(0x9646F4));Memory::Write(pos+0x88,100.0f+i);Memory::Write(pos+0x8C,-200.0f-i);
        Memory::Write(hb+0x1C4,hu);heroItems[i]=hb;heroRows[i][1]=1;heroRows[i][2]=reinterpret_cast<uintptr_t>(&heroItems[i]);
    }
    auto heroJson=nlohmann::json{{"HeroHotkeys",true},{"HeroCameraMode",1},{"AutoCast",false}};
    g_settings=WfeSettings::Parse(heroJson);Memory::Write(p+0x1F8,uintptr_t{0});
    for(unsigned i=0;i<7;++i){
        const auto selections=heroSelects,cameras=heroCameras;const auto taps=g_heroTap;const auto held=g_claimed;
        check(ReservesMessage(window,WM_KEYDOWN,VK_F1+i,0)&&heroSelects==selections&&heroCameras==cameras&&g_heroTap==taps&&g_claimed==held,
            "hero reservation preserves native selection camera double-tap timing and physical ownership");
        const auto previous=heroSelects;bool down=Message(window,WM_KEYDOWN,VK_F1+i,0),up=Message(window,WM_KEYUP,VK_F1+i,0);
        check(down&&up&&heroSelects==previous+1&&seenHero==reinterpret_cast<uintptr_t>(heroUnits[i].data())&&seenManager==hm,"hero keys select each of seven native grid units without a prior selection");
        check(heroCameras==i+1&&seenCamera==hc&&heroX==100.0f+i&&heroY==-200.0f-i,"hero press camera uses each unit's native world position");
    }
    check(heroClears==7&&heroFinishes==7&&heroRefreshes==7,"hero selection clears, commits and refreshes through original native call ABIs");
    g_host.tick64=HeroTick;
    const auto press=[&](unsigned key){bool down=Message(window,WM_KEYDOWN,key,0),up=Message(window,WM_KEYUP,key,0);return down&&up;};
    Entered();g_settings.HeroCameraMode=0;auto cameras=heroCameras;auto selects=heroSelects;
    check(press(VK_F1)&&heroCameras==cameras,"tap camera selects on its first press without moving");heroNow+=1000;
    check(press(VK_F1)&&heroCameras==cameras+1,"tap camera moves at the inclusive saved double-tap timeout");heroNow+=10;
    check(press(VK_F1)&&heroCameras==cameras+1,"a successful double tap resets its pair rather than moving on every later tap");heroNow+=1001;
    check(press(VK_F1)&&heroCameras==cameras+1,"expired double-tap windows only select");
    Entered();heroNow=0x100000010ULL;cameras=heroCameras;press(VK_F1);heroNow+=5;press(VK_F2);
    check(heroCameras==cameras,"hero double-tap histories are separate across all slots and DWORD rollover");heroNow+=5;press(VK_F1);
    check(heroCameras==cameras+1,"double-tap history uses the original 64-bit monotonic clock");
    for(int cameraMode=1;cameraMode<=2;++cameraMode){
        Entered();g_settings.HeroCameraMode=cameraMode;cameras=heroCameras;selects=heroSelects;
        check(Message(window,WM_KEYDOWN,VK_F1,0)&&Message(window,WM_KEYDOWN,VK_F1,LPARAM{1}<<30)&&Message(window,WM_KEYUP,VK_F1,0)&&
            heroSelects==selects+2&&heroCameras==cameras+static_cast<unsigned>(cameraMode),"hero press/hold camera modes preserve selection repeats even with command autocast disabled");
    }
    g_settings.HeroBindings[0].MoveCamera=false;cameras=heroCameras;selects=heroSelects;press(VK_F1);press(VK_F1);
    check(heroSelects==selects+2&&heroCameras==cameras,"each hero can select without moving the camera");g_settings.HeroBindings[0].MoveCamera=true;
    g_settings.HeroBindings[0].Key="Ctrl+Q";control=0x8000;selects=heroSelects;check(press('Q')&&heroSelects==selects+1,"hero custom chords select through the native hero grid");control=0;
    check(!press('Q')&&press(VK_F1)&&heroSelects==selects+2,"a rebound hero keeps its original function-key alias without claiming an unmatched base key");
    control=0x8000;selects=heroSelects;check(!press(VK_F1)&&heroSelects==selects,"function-key aliases do not steal unrelated modifier shortcuts");control=0;
    g_settings.HeroBindings[0].Key="Ctrl+F1";control=0x8000;selects=heroSelects;
    check(press(VK_F1)&&heroSelects==selects+1,"explicit function-key chords remain usable alongside plain function-key aliases");control=0;
    g_settings.HeroBindings[0].Key="Q";g_settings.CommandBindings[0]={"Q",true};Memory::Write(p+0x1F8,u);oldClicks=clicks;selects=heroSelects;press('Q');
    check(heroSelects==selects+1&&clicks==oldClicks&&!g_pending,"heroes have original priority over command keys and smart casting");
    g_settings.HeroHotkeys=false;press('Q');check(clicks==oldClicks+1,"turning off hero shortcuts restores the existing command binding");g_settings.HeroHotkeys=true;g_settings.CommandBindings[0]={};
    g_settings.HeroBindings[0].Key="";selects=heroSelects;check(!press(VK_F1)&&heroSelects==selects,"an explicitly empty hero binding disables that slot including its function-key alias");g_settings.HeroBindings[0].Key="F1";
    ready=false;selects=heroSelects;check(!Message(window,WM_KEYDOWN,VK_F1,0),"chat or lost focus cannot start a hero selection");ready=true;
    check(!Message(window,WM_KEYDOWN,VK_F1,LPARAM{1}<<30)&&heroSelects==selects,"a hero repeat cannot steal a press begun in chat");Message(window,WM_KEYUP,VK_F1,0);
    Message(window,WM_KEYDOWN,VK_F1,0);Message(window,WM_KILLFOCUS,0,0);ready=false;
    check(Message(window,WM_KEYUP,VK_F1,0),"focus loss preserves a hero-owned release");ready=true;
    Memory::Write(Ui()+0x258,1u);selects=heroSelects;check(!press(VK_F1)&&heroSelects==selects,"native modal UI blocks hero keys");Memory::Write(Ui()+0x258,0u);
    const auto hunit=reinterpret_cast<uintptr_t>(heroUnits[0].data()),hbutton=heroItems[0];
    Memory::Write(hbutton+0x1C4,uintptr_t{0});selects=heroSelects;auto clears=heroClears;
    check(press(VK_F1)&&heroSelects==selects&&heroClears==clears,"empty hero slots stay consumed without clearing current selection");Memory::Write(hbutton+0x1C4,hunit);
    for(unsigned flag:{0x100u,0u}){
        Memory::Write(hunit+0x5C,flag);Memory::Write(heroNode+0x20,flag?0u:1u);selects=heroSelects;clears=heroClears;
        check(press(VK_F1)&&heroSelects==selects&&heroClears==clears,"unselectable or expired tagged hero objects cannot reach native selection");
    }
    Memory::Write(hunit+0x5C,0u);Memory::Write(heroNode+0x20,0u);heroExpireAfterClear=true;selects=heroSelects;
    check(press(VK_F1)&&heroSelects==selects,"hero validity is checked again after selection-clear callbacks");heroExpireAfterClear=false;Memory::Write(heroNode+0x20,0u);
    heroLoseAfterSelect=true;auto finishes=heroFinishes;cameras=heroCameras;
    check(press(VK_F1)&&heroFinishes==finishes&&heroCameras==cameras,"chat/focus changes in native selection stop later commit and camera callbacks");heroLoseAfterSelect=false;ready=true;
    heroRecurse=true;selects=heroSelects;check(press(VK_F1)&&heroSelects==selects+1,"recursive native callbacks cannot re-enter hero input dispatch");heroRecurse=false;
    g_settings.HeroBindings[0].Key="MButton";selects=heroSelects;
    check(Message(window,WM_MBUTTONDOWN,MK_MBUTTON,0)&&OwnsMouse(VK_MBUTTON)&&Message(window,WM_MBUTTONUP,0,0)&&heroSelects==selects+1,"hero mouse bindings share complete press/release ownership");
    g_settings.HeroBindings[0].Key="WheelDown";selects=heroSelects;
    check(Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0)&&heroSelects==selects+1,"hero wheel bindings retain original WFE direction names");
    g_settings.HeroBindings[0].Key="F1";g_settings.HeroCameraMode=2;Memory::Write(reinterpret_cast<uintptr_t>(positions[0].data())+0x88,std::numeric_limits<float>::quiet_NaN());cameras=heroCameras;selects=heroSelects;
    check(press(VK_F1)&&heroSelects==selects+1&&heroCameras==cameras,"invalid world coordinates suppress camera movement while preserving hero selection");
    const auto position=reinterpret_cast<uintptr_t>(positions[0].data());Memory::Write(position+0x88,100.0f);
    Memory::Write(position,g_image.Address(0x9647BC));Memory::Write(position+0xC0,321.0f);Memory::Write(position+0xC4,-654.0f);cameras=heroCameras;press(VK_F1);
    check(heroCameras==cameras+1&&heroX==321.0f&&heroY==-654.0f,"native sub-object positions use their distinct coordinate layout");
    Memory::Write(position,g_image.Address(0x9646F4));Memory::Write(position+0x24,position);cameras=heroCameras;press(VK_F1);
    check(heroCameras==cameras,"cyclic position chains stop after a bounded traversal");Memory::Write(position+0x24,uintptr_t{0});
    g_settings.HeroBindings[0].Key="XButton1";g_settings.AutoCast=true;leftSide=0x8000;g_settings.HeroCameraMode=2;selects=heroSelects;
    Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0);Pulse();now+=100;Pulse();Message(window,WM_XBUTTONUP,MAKEWPARAM(0,XBUTTON1),0);leftSide=0;
    check(heroSelects==selects+2,"owned hero side buttons repeat hero selection instead of unrelated native input");
    for(const auto& bad:std::vector<nlohmann::json>{
        {{"HeroCameraTimeoutMs",-1}},{{"HeroCameraTimeoutMs",60001}},{{"HeroCameraTimeoutMs",1.5}},{{"HeroCameraMode",3}},{{"HeroCameraMode",1.5}},{{"HeroHotkeys",1}},{{"HeroBindings",nullptr}},{{"HeroBindings",nlohmann::json::array()}}
    }){bool rejected=false;try{WfeSettings::Parse(bad);}catch(const std::exception&){rejected=true;}check(rejected,"native hero parsing rejects malformed activation, arrays, timeouts and modes");}
    Jump(g_image.Address(0x2200),reinterpret_cast<uintptr_t>(UnitOwnerFixture));Memory::Write(g_image.Address(0x5000+0xEC),g_image.Address(0x2200));
    // Unit keys must use the local selection manager, independently of portrait/hero bindings.
    g_settings=WfeSettings::Parse({{"UnitSaveKey","F8"},{"UnitSelectKey","F9"},{"UnitAutoSelectKey","F10"},{"UnitClearSelectionKey","F11"},{"UnitCameraMode",1},{"AutoCast",false}});
    for(unsigned key=VK_F8;key<=VK_F11;++key){const auto saved=g_savedUnit;const auto held=g_claimed;const auto autoSelect=g_unitAutoSelect;const auto selections=heroSelects;
        check(ReservesMessage(window,WM_KEYDOWN,key,0)&&g_savedUnit.unit==saved.unit&&g_savedUnit.low==saved.low&&g_savedUnit.high==saved.high&&g_claimed==held&&g_unitAutoSelect==autoSelect&&heroSelects==selections,
            "unit save select clear and auto-selection reservation leaves saved state native selection and claims unchanged");}
    Memory::Write(hm+0x10,1u);Memory::Write(hm+0x1D4,1u);Memory::Write(hm+0x1D8,hunit);Memory::Write(p+0x1F8,uintptr_t{0});
    selects=heroSelects;clears=heroClears;cameras=heroCameras;
    check(press(VK_F8)&&heroSelects==selects&&heroClears==clears,"unit save captures the local selection without native reselection");
    Memory::Write(hm+0x10,0u);Memory::Write(hm+0x1D4,0u);Memory::Write(hm+0x1D8,uintptr_t{0});
    check(press(VK_F9)&&heroSelects==selects+1&&seenHero==hunit,"unit select reselects the saved unit without a portrait selection");
    check(heroCameras==cameras+1,"unit on-key camera mode moves to the saved unit");
    clears=heroClears;check(press(VK_F11)&&heroClears==clears+1,"unit clear selection calls only the native selection-clear function");
    check(press(VK_F10),"unit auto-selection toggle is an owned input action");
    fixtureUnitManager=hm;unitSelectionUpdates=true;g_unitAutoSelect=false;
    const auto selection=[&](uintptr_t unit){Memory::Write(hm+0x10,unit?1u:0u);Memory::Write(hm+0x1D4,unit?1u:0u);Memory::Write(hm+0x1D8,unit);};
    selection(hunit);press(VK_F8);selects=heroSelects;cameras=heroCameras;press(VK_F9);
    check(g_savedUnit.unit==hunit&&heroSelects==selects&&heroCameras==cameras+1,"unit reselect avoids clearing an already selected saved unit but still moves on-key camera");
    selection(0);Message(window,WM_KEYDOWN,VK_F10,0);Message(window,WM_KEYDOWN,VK_F10,LPARAM{1}<<30);Message(window,WM_KEYUP,VK_F10,0);
    check(g_unitAutoSelect,"holding the auto-selection toggle changes its state only once per physical press");
    selects=heroSelects;cameras=heroCameras;GameTick();GameTick();
    check(heroSelects==selects+1&&heroCameras==cameras&&seenHero==hunit,"native game ticks restore an empty selection once and do not move on-key camera");
    g_settings.UnitCameraMode=2;cameras=heroCameras;selects=heroSelects;GameTick();GameTick();
    check(heroCameras==cameras+2&&heroSelects==selects,"always camera mode follows the saved unit without repeatedly clearing its existing selection");
    g_settings.UnitCameraMode=0;cameras=heroCameras;selection(0);press(VK_F9);check(heroCameras==cameras,"off camera mode still reselects without camera movement");
    selection(0);selects=heroSelects;Pulse();check(heroSelects==selects,"mouse/window repeat timers cannot drive automatic unit selection");GameTick();check(heroSelects==selects+1,"automatic selection is driven by the explicit native game-event entry point");
    selection(0);ready=false;selects=heroSelects;GameTick();ready=true;Memory::Write(Ui()+0x258,1u);GameTick();Memory::Write(Ui()+0x258,0u);
    check(heroSelects==selects,"chat, lost focus and modal game UI block automatic reselection");
    press(VK_F10);GameTick();check(!g_unitAutoSelect&&heroSelects==selects,"turning auto-selection off immediately stops native reselection");
    const auto otherUnit=reinterpret_cast<uintptr_t>(heroUnits[1].data());selection(otherUnit);unitOwner=4;press(VK_F8);unitOwner=3;selection(0);press(VK_F9);
    check(g_savedUnit.unit==hunit&&seenHero==hunit,"saving an enemy or neutral unit preserves the previous owned saved unit");
    for(unsigned invalidKind=0;invalidKind<3;++invalidKind){
        selection(0);selects=heroSelects;clears=heroClears;
        if(invalidKind==0)Memory::Write(hunit+0x5C,0x100u);else if(invalidKind==1)Memory::Write(heroNode+0x20,1u);else Memory::Write(hunit+0x10,105u);
        press(VK_F9);check(heroSelects==selects&&heroClears==clears,"unselectable, expired or recycled saved units never clear selection or reach native selection");
        Memory::Write(hunit+0x5C,0u);Memory::Write(heroNode+0x20,0u);Memory::Write(hunit+0x10,104u);
    }
    selection(0);Memory::Write(hm+0x10,13u);selects=heroSelects;clears=heroClears;press(VK_F9);
    check(heroSelects==selects&&heroClears==clears,"corrupt selection counts cannot enter native unit selection");selection(0);
    g_unitAutoSelect=true;selection(hunit);press(VK_F11);selects=heroSelects;
    check(!SelectionCount(hm)&&g_savedUnit.unit==hunit,"clear selection retains the saved unit and automatic-selection mode");GameTick();
    check(heroSelects==selects+1,"the next native game tick restores a cleared selection when auto-selection remains on");
    Leaving();Entered();selects=heroSelects;GameTick();press(VK_F9);
    check(!g_savedUnit.unit&&g_unitAutoSelect&&heroSelects==selects,"map transitions discard saved pointers while retaining the explicitly toggled runtime mode");
    selection(hunit);unitOwnerLeaves=true;press(VK_F8);unitOwnerLeaves=false;
    check(!g_savedUnit.unit&&!g_active,"a native owner callback that tears down the map cannot commit a stale saved pointer");Entered();
    g_settings.UnitSaveKey="Ctrl+MButton";control=0x8000;selection(hunit);
    check(Message(window,WM_MBUTTONDOWN,MK_MBUTTON,0)&&Message(window,WM_MBUTTONUP,0,0)&&g_savedUnit.unit==hunit,"unit actions support mouse chords with complete input ownership");control=0;
    for(const auto& bad:std::vector<nlohmann::json>{ {{"UnitCameraMode",-1}},{{"UnitCameraMode",3}},{{"UnitCameraMode",1.5}},{{"UnitSaveKey",nullptr}},{{"UnitSelectKey","Enter"}},{{"UnitSaveKey","Q"},{"UnitSelectKey","q"}} }){
        bool rejected=false;try{WfeSettings::Parse(bad);}catch(const std::exception&){rejected=true;}check(rejected,"native unit settings reject invalid modes, malformed keys and duplicate actions");
    }
    unitSelectionUpdates=false;g_unitAutoSelect=false;
    Memory::Write(p+0x1F8,u);
    g_settings=WfeSettings{};g_settings.CommandBindings[0]={"Q",true};previewMask=1;previewClaim=true;control=SHORT(0x8000);
    oldClicks=clicks;before=messages.size();const auto beforePreview=previewCalls;
    check(Message(window,WM_KEYDOWN,'Q',0)&&Message(window,WM_KEYUP,'Q',0)&&previewCalls==beforePreview+1&&previewUnit==u&&previewButton==reinterpret_cast<uintptr_t>(commands[0].data())&&clicks==oldClicks&&!g_pending&&messages.size()==before,
        "held preview modifier resolves a plain command and consumes both key edges without native activation or a targeting click");
    g_settings.CommandBindings[1]={"Ctrl+Q",false};Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);
    check(previewButton==reinterpret_cast<uintptr_t>(commands[1].data())&&clicks==oldClicks,"explicit command chord wins over preview modifier removal");
    g_settings.CommandBindings[2]={"Shift+Q",false};shift=SHORT(0x8000);Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);shift=0;
    check(previewButton==reinterpret_cast<uintptr_t>(commands[2].data()),"exact shifted preview chord precedes native queue fallback");
    control=0;previewMask=0;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);
    check(previewButton==reinterpret_cast<uintptr_t>(commands[0].data())&&clicks==oldClicks,"nonmodifier preview holds also suppress native casting without rewriting command modifiers");
    control=SHORT(0x8000);Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);control=0;
    check(previewButton==reinterpret_cast<uintptr_t>(commands[1].data())&&clicks==oldClicks,"nonmodifier preview protects an exact modified command chord without removing that command modifier");
    const auto firstCell=Memory::Value<uintptr_t>(ce);Memory::Write(ce,uintptr_t{0});Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Memory::Write(ce,firstCell);
    check(!previewButton&&clicks==oldClicks&&!g_pending,"a disappearing preview command cannot fall through to cast or schedule target confirmation");
    ready=false;const auto blockedPreview=previewCalls;check(!Message(window,WM_KEYDOWN,'Q',0)&&previewCalls==blockedPreview,"chat readiness blocks preview capture before command lookup");ready=true;
    previewClaim=false;Message(window,WM_KEYDOWN,'Q',0);Message(window,WM_KEYUP,'Q',0);Pulse();
    check(clicks==oldClicks+1,"releasing preview ownership restores ordinary configured command activation");
    Leaving();g_settings=WfeSettings{};
    bool unclaimed=true;for(unsigned key=0;key<256;++key)unclaimed=unclaimed&&!Message(window,WM_KEYDOWN,key,0)&&!Message(window,WM_KEYUP,key,0);check(unclaimed,"the existing profile's empty WFE key bindings never claim or invent keyboard shortcuts");
    check(g_settings.Profile().find("AUTOCAST = \r\n")!=std::string::npos,"the generated profile keeps the WFE autocast modifier unbound");
#ifndef WFE_SOURCE_INPUT_ROUTING
    // Validate the production native requirement checker against read-only Game
    // bytes, and corrupt an unexecuted private copy for each optional entry.
    const auto originalGame=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    const auto originalImage=LoadedGame();auto abiSettings=WfeSettings{};abiSettings.CommandBindings[0].Key="Q";abiSettings.HeroHotkeys=true;abiSettings.HeroBindings[0].Key="F1";abiSettings.UnitSaveKey="F8";
    check(originalGame&&originalImage.base&&!NativeRequirements(originalImage,abiSettings),"command hero and unit reload requirements match the supplied native image without executing it");
    auto abiBytes=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    if(!abiBytes){if(originalGame)FreeLibrary(originalGame);return 1;}
    GameImage abiImage{reinterpret_cast<uintptr_t>(abiBytes),0xC00000};
    const std::array<DWORD,8> required{0x46F440,0xBE3A0,0x1DB310,0x26FF80,0x2735E0,0x3599F0,0x344750,0x37350};
    if(originalGame)for(const auto rva:required)std::memcpy(abiBytes+rva,reinterpret_cast<void*>(originalImage.Address(rva)),16);
    Memory::Write(abiImage.Address(0x1DB312),abiImage.Address(0xBE4238));
    check(!NativeRequirements(abiImage,abiSettings),"optional native requirement validation accepts only the complete relocated private ABI fixture");
    bool abiThrew=false,abiValid=false;rejectAutoAllocations=true;rejectedAutoAllocations=0;try{abiValid=NativeRequirements(abiImage,abiSettings)==nullptr;}catch(const std::bad_alloc&){abiThrew=true;}rejectAutoAllocations=false;
    check(!abiThrew&&abiValid&&!rejectedAutoAllocations,"production native requirement validation performs no heap allocation");
    for(const auto rva:required){const auto byte=abiBytes[rva];abiBytes[rva]=0xCC;check(NativeRequirements(abiImage,abiSettings)!=nullptr,"each required optional native entry rejects a changed prologue before reload");abiBytes[rva]=byte;}
    auto abiOff=WfeSettings{};abiBytes[0x46F440]=abiBytes[0x1DB310]=0xCC;
    check(!NativeRequirements(abiImage,abiOff),"unconfigured command hero and unit features require no optional native entry");
    abiOff.UnitSaveKey="F8";check(NativeRequirements(abiImage,abiOff)!=nullptr,"a newly configured unit key activates its optional ABI requirements");
    VirtualFree(abiBytes,0,MEM_RELEASE);if(originalGame)FreeLibrary(originalGame);
    auto resetReload=[&]{
        Leaving();g_host={ReadyFixture,ReloadUi,ReloadWindow,Dispatch,ReloadThread,Key,Tick,Cursor,Client,Rect,ReloadTimer,ReloadKill,HeroTick,ReloadValidation};
        g_reloadOwner=GetCurrentThreadId();g_thread=thread=17;g_initialized=true;g_image={reinterpret_cast<uintptr_t>(image),0xC00000};
        g_settings={};g_settings.CommandBindings[0]={"Q",true};g_unitAutoSelect=false;
        ready=validCursor=true;loseAfterUp=loseAfterDown=changeFlags=replaceContext=recurse=false;
        shop=false;previewClaim=false;previewMask=0;control=alt=shift=leftSide=rightSide=rightButton=middleButton=0;
        reloadTimerFails=reloadTimerAliases=reloadAbiFails=reloadReentered=reloadDuringClick=false;
        reloadThreadEvent=reloadWindowEvent=reloadUiEvent=reloadTimerEvent=reloadKillEvent=reloadValidateEvent=0;
        mutableReloadArgument=nullptr;nativeReload=nullptr;reloadUi=Ui();window=reinterpret_cast<HWND>(0x1234);
        Memory::Write(Ui()+0x3FC,uintptr_t{0});Memory::Write(Ui()+0x3D0,uintptr_t{0});Memory::Write(Ui()+0x258,0u);Memory::Write(Ui()+0x1BC,uintptr_t{1});
        Memory::Write(p+0x1F8,u);Memory::Write(gr+0x124,3u);Memory::Write(gr+0x128,4u);Memory::Write(gr+0x1BC,uintptr_t{0});
        for(unsigned y=0;y<3;++y){Memory::Write(r+y*0x10+4,4u);Memory::Write(r+y*0x10+8,ce+y*16);}
        for(unsigned i=0;i<12;++i){Memory::Write(ce+i*4,reinterpret_cast<uintptr_t>(commands[i].data()));Memory::Write(reinterpret_cast<uintptr_t>(commands[i].data())+0x190,uintptr_t{0x5678});}
        messages.clear();reloadKilled.clear();Entered();now+=1000;heroNow+=1000;
    };
    resetReload();auto requested=g_settings;requested.AutoCastMouseDelayMs=37;requested.CommandBindings[0]={};requested.CommandBindings[1]={"Q",true};
    {
        Reload update;const auto oldProfile=g_settings.Profile();const auto oldTimer=g_timer;Message(window,WM_KEYDOWN,'Q',0);const auto oldClicks=clicks,oldMessages=messages.size();
        check(g_pending&&!update.Prepare(requested)&&update.Current()&&g_timer==oldTimer&&g_settings.Profile()==oldProfile&&g_pending&&reloadTimers.size()==2,
            "auto-cast preparation preserves the active timer old profile and pending confirmation while staging its replacement");
        const auto staged=reloadTimers.rbegin()->first;Timer(nullptr,WM_TIMER,staged,0);
        check(clicks==oldClicks&&messages.size()==oldMessages&&g_pending,"a staged auto-cast timer cannot finish an old pending target confirmation");
        check(update.Publish()&&g_timer==staged&&!g_pending&&!g_pendingUnit&&!g_pendingWindow&&!g_pendingUi&&g_retiredClaims['Q'],"publication adopts the prepared timer and cancels all old automated target confirmation state");
        Pulse();check(messages.size()==oldMessages,"cancelled target confirmation cannot click under the newly published settings");
        check(ReservesMessage(window,WM_KEYDOWN,'Q',LPARAM{1}<<30)&&Message(window,WM_KEYDOWN,'Q',LPARAM{1}<<30)&&clicks==oldClicks,"retired keyboard repeats cannot activate a newly rebound command cell");
        check(Message(window,WM_KEYUP,'Q',0)&&!g_retiredClaims['Q']&&!g_claimed['Q'],"the physical release retires old command ownership exactly once");
        check(Message(window,WM_KEYDOWN,'Q',0)&&seenCommand==reinterpret_cast<uintptr_t>(commands[1].data())&&clicks==oldClicks+1,"a new physical press activates the newly rebound native command");Message(window,WM_KEYUP,'Q',0);Pulse();
        check(update.Cancel()&&reloadTimers.size()==1&&reloadTimers.count(staged),"post-publication cleanup retires only the old auto-cast timer");
    }
    resetReload();
    {
        requested=g_settings;requested.AutoCastMouseDelayMs=53;Reload update;const auto timer=g_timer;const auto oldProfile=g_settings.Profile();const auto oldClaims=g_claimed;
        check(!update.Prepare(requested)&&update.Cancel()&&g_timer==timer&&reloadTimers.size()==1&&g_settings.Profile()==oldProfile&&g_claimed==oldClaims,"cancelling auto-cast preparation preserves current options and every press claim");
        reloadTimerFails=true;check(update.Prepare(requested)&&!update.Current()&&!update.Publish()&&g_timer==timer&&g_settings.Profile()==oldProfile,"timer allocation failure rejects the complete candidate without changing active commands");reloadTimerFails=false;
        reloadTimerAliases=true;const auto kills=reloadKilled.size();check(update.Prepare(requested)&&g_timer==timer&&reloadTimers.count(timer)&&reloadKilled.size()==kills,"an aliased auto-cast timer cannot cancel or take ownership of the live timer");reloadTimerAliases=false;
    }
    resetReload();
    {
        requested=g_settings;Reload update;const auto timer=g_timer;
        check(!update.Prepare(requested)&&update.Publish()&&update.Cancel()&&g_timer==timer&&reloadTimers.size()==1,"an unchanged auto-cast interval reuses its existing owned timer");
        requested.AutoCastMouseDelayMs=41;const auto old=g_settings.Profile();{Reload abandoned;check(!abandoned.Prepare(requested)&&reloadTimers.size()==2,"abandoned auto-cast preparation owns a separate native timer lease");}
        check(g_settings.Profile()==old&&g_timer==timer&&reloadTimers.size()==1,"destroying an unpublished auto-cast candidate removes only its own timer");
    }
    resetReload();
    {
        requested=g_settings;requested.AutoCast=false;requested.CommandBindings={};Reload off;const auto old=g_timer;
        check(!off.Prepare(requested)&&off.Publish()&&!g_timer&&!g_settings.AutoCast&&g_settings.CommandBindings[0].Key.empty(),"explicitly disabling auto-cast and all bindings starts no unnecessary repeat timer");
        const auto count=messages.size();Timer(nullptr,WM_TIMER,old,0);check(messages.size()==count&&off.Cancel()&&reloadTimers.empty(),"queued old auto-cast callbacks are inert before and after their lease is retired");
    }
    resetReload();
    {
        g_settings.CommandBindings[0]={"XButton1",false};leftSide=SHORT(0x8000);Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0);
        requested=g_settings;requested.CommandBindings[0]={};requested.CommandBindings[1]={"XButton1",false};Reload update;const auto before=clicks;
        check(!update.Prepare(requested)&&update.Publish(),"held mouse rebind fixture publishes a complete candidate");
        Pulse();now+=100;Pulse();check(Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0)&&clicks==before&&g_retiredClaims[VK_XBUTTON1],"retired mouse presses and side-repeat pulses cannot activate the newly rebound cell");
        Message(window,WM_XBUTTONUP,MAKEWPARAM(0,XBUTTON1),0);leftSide=0;Pulse();leftSide=SHORT(0x8000);
        check(Message(window,WM_XBUTTONDOWN,MAKEWPARAM(MK_XBUTTON1,XBUTTON1),0)&&clicks==before+1&&seenCommand==reinterpret_cast<uintptr_t>(commands[1].data()),"physical mouse release restores the newly configured side-button command");
        Message(window,WM_XBUTTONUP,MAKEWPARAM(0,XBUTTON1),0);leftSide=0;
    }
    resetReload();
    {
        g_settings.CommandBindings={};leftSide=SHORT(0x8000);Pulse();requested=g_settings;requested.AutoCastMouseDelayMs=43;Reload update;const auto before=messages.size();
        check(!update.Prepare(requested)&&update.Publish(),"unbound native side-repeat reconfiguration publishes a new interval");
        Pulse();now+=100;Pulse();check(messages.size()==before,"an unbound side button held during publication also waits for a physical release");
        leftSide=0;Pulse();leftSide=SHORT(0x8000);Pulse();now+=42;Pulse();check(messages.size()==before,"fresh unbound side repeats wait for the new exact interval");now+=1;Pulse();
        check(messages.size()==before+2,"a newly pressed unbound side button repeats only its original native mouse messages");leftSide=0;
    }
    resetReload();
    {
        requested=g_settings;requested.AutoCastMouseDelayMs=47;Reload update;mutableReloadArgument=&requested;
        check(!update.Prepare(requested)&&update.Publish()&&g_settings.AutoCastMouseDelayMs==47&&g_settings.CommandBindings[0].Key=="Q"&&reloadTimers.at(g_timer)==47,"native callbacks editing caller data cannot change the candidate snapshot or prepared interval");
    }
    resetReload();
    {
        requested=g_settings;requested.CommandBindings[0].Key="R";Reload update;check(!update.Prepare(requested),"native command reentry fixture prepares its new binding");nativeReload=&update;reloadDuringClick=true;
        check(Message(window,WM_KEYDOWN,'Q',0)&&!reloadReentered&&g_settings.CommandBindings[0].Key=="Q","native command activation cannot publish new settings inside an old command callback");
        check(update.Publish()&&!g_pending,"publication after native command completion cancels the pending old smart-cast confirmation");
    }
    resetReload();
    {
        requested=g_settings;requested.AutoCastMouseDelayMs=59;Reload update;reloadTimerEvent=1;const auto old=g_settings.Profile();
        check(update.Prepare(requested)&&!update.Current()&&!g_active&&!g_timer&&reloadTimers.empty()&&g_settings.Profile()==old,"map exit during timer preparation cancels both generations without publishing new settings");
    }
    resetReload();
    {
        requested=g_settings;Reload update;reloadValidateEvent=1;const auto windows=reloadWindowCalls;
        check(update.Prepare(requested)&&!g_active&&reloadWindowCalls==windows,"ABI callbacks changing the lifecycle stop before querying a retired window");
    }
    resetReload();
    {
        requested=g_settings;Reload update;reloadThreadEvent=1;const auto validations=reloadValidations;
        check(update.Prepare(requested)&&!g_active&&reloadValidations==validations,"reported-thread callbacks changing the map stop before ABI or UI inspection");
    }
    resetReload();
    {
        requested=g_settings;Reload update;reloadWindowEvent=1;const auto queries=reloadUiCalls;
        check(update.Prepare(requested)&&!g_active&&reloadUiCalls==queries,"map exit during window lookup stops before querying a retired UI");
    }
    resetReload();
    {
        requested=g_settings;Reload update;reloadUiEvent=1;check(update.Prepare(requested)&&!g_active&&!update.Current(),"map exit during UI lookup cannot retain a publishable candidate");
    }
    resetReload();
    {
        requested=g_settings;Reload update;check(!update.Prepare(requested),"candidate invalidation fixture prepares on the current native context");const auto old=g_settings.Profile();
        reloadUi+=4;check(!update.Publish()&&g_settings.Profile()==old,"a replaced UI root rejects publication without changing command options");reloadUi-=4;
        window=reinterpret_cast<HWND>(0x4321);check(!update.Publish(),"a replaced game window rejects the old candidate");window=reinterpret_cast<HWND>(0x1234);
        thread=18;check(!update.Publish(),"a changed reported game thread rejects the old candidate");thread=17;
        Leaving();Entered();check(!update.Publish(),"leaving and reentering the same window retires the previous map candidate");
    }
    resetReload();
    {
        requested=g_settings;Reload update;check(!update.Prepare(requested),"recursive validation fixture prepares its auto-cast candidate");nativeReload=&update;reloadWindowEvent=2;
        check(update.Current()&&!reloadReentered,"native context validation cannot recursively publish the candidate being inspected");
        bool foreignPrepare=false,foreignPublish=true,foreignCancel=true;std::thread other([&]{Reload foreign;foreignPrepare=foreign.Prepare(requested)!=nullptr;foreignPublish=update.Publish();foreignCancel=update.Cancel();});other.join();
        check(foreignPrepare&&!foreignPublish&&!foreignCancel&&update.Current(),"foreign threads cannot prepare publish or cancel an auto-cast candidate");
        bool threw=false,published=false;rejectAutoAllocations=true;rejectedAutoAllocations=0;try{published=update.Publish();}catch(const std::bad_alloc&){threw=true;}rejectAutoAllocations=false;
        check(!threw&&published&&!rejectedAutoAllocations,"a fully prepared auto-cast publication performs no heap allocation");
    }
    resetReload();
    {
        requested=g_settings;Reload update;check(!update.Prepare(requested),"late native requirement change fixture prepares its current candidate");const auto old=g_settings.Profile();reloadWindowEvent=3;
        check(!update.Publish()&&g_settings.Profile()==old,"native ABI changes during context lookup must be rejected before publication");
    }
    resetReload();
    {
        requested=g_settings;Reload first,second;check(!first.Prepare(requested)&&!second.Prepare(requested)&&first.Publish()&&!second.Current()&&!second.Publish(),"publishing one candidate retires other candidates from the same old input generation");
    }
    resetReload();
    {
        requested=g_settings;requested.AutoCastMouseDelayMs=0;Reload update;const auto old=g_settings.Profile();const auto timer=g_timer;
        check(update.Prepare(requested)&&!update.Current()&&g_settings.Profile()==old&&g_timer==timer,"invalid reconfiguration options cannot publish or replace the current timer");
        requested=g_settings;reloadAbiFails=true;check(update.Prepare(requested)&&!update.Current()&&g_timer==timer,"unavailable newly required native functions reject the complete candidate");reloadAbiFails=false;
        check(!update.Prepare(requested),"a rejected auto-cast candidate can later prepare valid options");reloadAbiFails=true;
        check(!update.Publish()&&g_settings.Profile()==old,"changed native requirements reject publication after preparation");reloadAbiFails=false;
    }
    resetReload();
    {
        g_settings.UnitSaveKey="F8";g_settings.UnitSelectKey="F9";g_settings.UnitAutoSelectKey="F10";selection(hunit);press(VK_F8);g_unitAutoSelect=true;
        const auto saved=g_savedUnit;requested=g_settings;requested.UnitSelectKey="F12";requested.UnitCameraMode=0;Reload update;
        check(saved.unit==hunit&&!update.Prepare(requested)&&update.Publish()&&g_savedUnit.unit==saved.unit&&g_savedUnit.low==saved.low&&g_unitAutoSelect,"rebound unit shortcuts retain their current valid saved unit and explicit auto-selection mode");
        selection(0);const auto selected=heroSelects;GameTick();check(heroSelects==selected+1&&seenHero==hunit,"the retained saved unit remains selectable through the production native game-tick path");update.Cancel();
        requested=g_settings;requested.UnitAutoSelectKey="";Reload disable;check(!disable.Prepare(requested)&&disable.Publish()&&!g_unitAutoSelect&&g_savedUnit.unit==hunit,"removing automatic selection's own shortcut stops its mode while retaining other configured unit actions");disable.Cancel();
        requested=g_settings;requested.UnitSaveKey=requested.UnitSelectKey="";Reload clear;check(!clear.Prepare(requested)&&clear.Publish()&&!g_savedUnit.unit,"disabling all saved-unit actions retires their stored native pointer");
    }
    resetReload();
    {
        g_settings.HeroHotkeys=true;g_settings.HeroBindings[0]={"MButton",true};g_settings.HeroCameraMode=0;heroNow+=1000;
        const auto cameras=heroCameras;Message(window,WM_MBUTTONDOWN,MK_MBUTTON,0);
        requested=g_settings;requested.HeroBindings[0].Key="F8";Reload update;const auto selected=heroSelects;
        check(g_heroTap[0]&&!update.Prepare(requested)&&update.Publish()&&g_heroTap==std::array<ULONGLONG,7>{},"hero shortcut publication retires all old double-tap camera timing");
        check(Message(window,WM_MBUTTONDOWN,MK_MBUTTON,0)&&heroSelects==selected&&Message(window,WM_MBUTTONUP,0,0),"retired hero mouse presses cannot select through the newly rebound shortcut");
        heroNow+=50;press(VK_F8);check(heroSelects==selected+1&&heroCameras==cameras,"the first fresh rebound hero press selects without inheriting an old double-tap camera move");
        heroNow+=50;press(VK_F8);check(heroCameras==cameras+1,"a second fresh rebound hero press retains the configured double-tap camera behavior");
    }
    resetReload();
    {
        requested=g_settings;Reload update;check(!update.Prepare(requested),"concurrent auto-cast inspection fixture prepares its complete candidate");
        std::atomic<bool> started{false},stop{false};std::atomic<unsigned> foreignValid{0};unsigned ownerRejected=0;
        std::thread other([&]{started=true;while(!stop.load())if(update.Current())++foreignValid;});while(!started.load())std::this_thread::yield();
        for(unsigned i=0;i<20000;++i)ownerRejected+=!update.Current();stop=true;other.join();
        check(!foreignValid&&ownerRejected==0&&update.Publish(),"20000 foreign inspections cannot modify auto-cast validation state or reject its actual owner");
    }
    resetReload();
    {
        requested=g_settings;requested.AutoCastMouseDelayMs=73;Reload update;check(!update.Prepare(requested)&&update.Publish(),"old-timer cleanup reentry fixture commits its auto-cast candidate");
        reloadKillEvent=1;check(update.Cancel()&&!g_active&&!g_timer&&reloadTimers.empty(),"map exit inside old-timer cleanup cannot revive either timer generation");
    }
    resetReload();
    bool reloadCycles=true;for(unsigned i=0;i<128;++i){
        requested=g_settings;requested.AutoCast=(i&1)!=0;requested.CommandBindings={};requested.AutoCastMouseDelayMs=20+i%40;
        Reload update;reloadCycles=reloadCycles&&!update.Prepare(requested)&&update.Publish()&&update.Cancel()&&g_settings.AutoCast==bool(i&1)&&reloadTimers.size()==((i&1)?1u:0u);
    }
    Leaving();check(reloadCycles&&reloadTimers.empty(),"128 alternating auto-cast reloads preserve opt-outs and leave no staged or active timer after exit");
    resetReload();Leaving();g_host.timer=SetTimer;g_host.kill=KillTimer;
    {
        auto pump=[](MSG& message){const auto deadline=GetTickCount64()+1000;do{if(PeekMessageW(&message,nullptr,WM_TIMER,WM_TIMER,PM_REMOVE))return true;Sleep(1);}while(GetTickCount64()<deadline);return false;};
        Entered();requested=g_settings;requested.AutoCastMouseDelayMs=37;Reload update;const auto old=g_timer;
        check(!update.Prepare(requested)&&update.Publish()&&g_timer&&g_timer!=old,"actual Windows auto-cast interval reconfiguration prepares and adopts a distinct native timer");
        check(update.Cancel(),"actual Windows old auto-cast timer is retired on its owning game thread");
        MSG queued{};const bool got=pump(queued);requested.AutoCast=false;requested.CommandBindings={};Reload off;
        check(!off.Prepare(requested)&&off.Publish()&&!g_timer&&off.Cancel(),"explicit auto-cast opt-outs stop the actual Windows thread timer");
        const auto windowQueries=reloadWindowCalls;if(got)DispatchMessageW(&queued);
        check(got&&reloadWindowCalls==windowQueries,"a real queued callback from the disabled timer cannot inspect or dispatch into the retired auto-cast context");
    }
    Leaving();g_reloadOwner=0;
#endif
    g_initialized=false;VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

namespace WfeSourceRanges {unsigned CommandModifiers(){return previewMask;}bool CaptureCommand(uintptr_t unit,uintptr_t button){++previewCalls;previewUnit=unit;previewButton=button;return previewClaim;}}

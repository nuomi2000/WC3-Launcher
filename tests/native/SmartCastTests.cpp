#include <Windows.h>
// Control focus/time/cursor without moving the user's pointer or foreground window.
static HWND testForeground = nullptr;
static DWORD testTick = 1000;
static POINT testCursor{};
static bool testCursorValid=true;
static bool testPostFails=false;
static bool testSendFails=false;
static unsigned testReleaseSends=0;
static MSG testLastRelease{};
static BOOL WINAPI TestPostMessageW(HWND window,UINT message,WPARAM key,LPARAM flags){return testPostFails?FALSE:PostMessageW(window,message,key,flags);}
static LRESULT WINAPI TestSendMessageTimeoutW(HWND window,UINT message,WPARAM key,LPARAM flags,UINT options,UINT timeout,PDWORD_PTR result){
    if(testSendFails)return 0;
    const auto sent=SendMessageTimeoutW(window,message,key,flags,options,timeout,result);
    if(sent){++testReleaseSends;testLastRelease={};testLastRelease.hwnd=window;testLastRelease.message=message;testLastRelease.wParam=key;testLastRelease.lParam=flags;}
    return sent;
}
// Use only the original file's read-only version resource; hooks execute
// against our own allocated game fixture and hidden window, never its code.
static HMODULE testGame=nullptr;
static HMODULE WINAPI TestGetModuleHandleW(LPCWSTR name){return name&&lstrcmpiW(name,L"Game.dll")==0?testGame:GetModuleHandleW(name);}
static DWORD WINAPI TestGetModuleFileNameW(HMODULE module,LPWSTR path,DWORD size){return testGame&&module==testGame?GetFullPathNameW(L"../../../plugin/Game.dll",size,path,nullptr):GetModuleFileNameW(module,path,size);}
static HWND WINAPI TestGetForegroundWindow() { return testForeground; }
static DWORD WINAPI TestGetTickCount() { return testTick; }
static BOOL WINAPI TestGetCursorPos(LPPOINT point) { *point=testCursor;return testCursorValid; }
#define GetForegroundWindow TestGetForegroundWindow
#define GetTickCount TestGetTickCount
#define GetCursorPos TestGetCursorPos
#define GetModuleHandleW TestGetModuleHandleW
#define GetModuleFileNameW TestGetModuleFileNameW
#define PostMessageW TestPostMessageW
#define SendMessageTimeoutW TestSendMessageTimeoutW
#include "../../dllloader/dllloader/SmartCast.cpp"
#undef GetForegroundWindow
#undef GetCursorPos
#undef GetModuleHandleW
#undef GetModuleFileNameW
#undef PostMessageW
#undef SendMessageTimeoutW
namespace WfeSourceAutoCast {bool claim=false;unsigned messageCalls=0;bool ReservesMessage(HWND,UINT message,WPARAM key,LPARAM){return claim&&key=='1'&&(message==WM_KEYDOWN||message==WM_KEYUP);}bool Message(HWND,UINT message,WPARAM key,LPARAM){++messageCalls;return claim&&key=='1'&&(message==WM_KEYDOWN||message==WM_KEYUP);}}
namespace WfeSourceRuntime {bool ReservesMessage(HWND window,UINT message,WPARAM key,LPARAM flags){return WfeSourceAutoCast::ReservesMessage(window,message,key,flags);}}
#undef GetTickCount
#include <iostream>
#include <thread>

namespace OrderingFixture {
enum class Scenario {QueuedRelease,PostFailure,SystemKey,SendFailure,DisableDuringRelease,FocusDuringRelease,
    ReenterKey,RebindDuringRelease,DestroyDuringRelease,PhysicalUpFirst,DrainFirst,NestedTickets,
    TicketSendFailure,EmptyTicket,ForeignUp,TakeQueuedSlot,TakeFailedSlot,TakeHeldSlot};
enum class ReleaseAction {None,Disable,FocusLoss,ReenterKey,Rebind,Destroy,PumpTickets};
struct Case {Scenario scenario;const char* name;bool postFails;ReleaseAction action=ReleaseAction::None;bool cancelsFresh=false;};
const Case cases[]={
    {Scenario::QueuedRelease,"queued release before fresh down",false},
    {Scenario::PostFailure,"failed focus post",true},
    {Scenario::SystemKey,"system-key release channel",true},
    {Scenario::SendFailure,"failed synchronous release",true},
    {Scenario::DisableDuringRelease,"disable in native release",true,ReleaseAction::Disable,true},
    {Scenario::FocusDuringRelease,"focus loss in native release",true,ReleaseAction::FocusLoss,true},
    {Scenario::ReenterKey,"same-key reentry",true,ReleaseAction::ReenterKey,true},
    {Scenario::RebindDuringRelease,"rebind and same-slot reentry",true,ReleaseAction::Rebind,true},
    {Scenario::DestroyDuringRelease,"destroy release window",true,ReleaseAction::Destroy,true},
    {Scenario::PhysicalUpFirst,"physical up before ticket",false},
    {Scenario::DrainFirst,"drain ticket before fresh down",false},
    {Scenario::NestedTickets,"nested retired tickets",false,ReleaseAction::PumpTickets},
    {Scenario::TicketSendFailure,"failed ticket delivery",false},
    {Scenario::EmptyTicket,"empty ticket rejection",true},
    {Scenario::ForeignUp,"physical up in another window",false},
    {Scenario::TakeQueuedSlot,"take slot with queued ticket",false},
    {Scenario::TakeFailedSlot,"take slot after failed post",true},
    {Scenario::TakeHeldSlot,"take slot from held key",true}
};
std::vector<char> events;
bool held=false,otherHeld=false,reentered=false;
HWND foreignWindow=nullptr;
bool foreignHeld=false;
ReleaseAction onRelease=ReleaseAction::None;
LRESULT CALLBACK Window(HWND window,UINT message,WPARAM key,LPARAM flags){
    if(window==foreignWindow&&key==VK_NUMPAD7&&(message==WM_KEYDOWN||message==WM_KEYUP)){foreignHeld=message==WM_KEYDOWN;return 0;}
    if(key==VK_NUMPAD8&&(message==WM_KEYDOWN||message==WM_KEYUP))otherHeld=message==WM_KEYDOWN;
    if(key==VK_NUMPAD7&&(message==WM_KEYDOWN||message==WM_KEYUP||message==WM_SYSKEYDOWN||message==WM_SYSKEYUP)){
        held=message==WM_KEYDOWN||message==WM_SYSKEYDOWN;events.push_back(held?'D':'U');
        if(!held){
            const auto action=onRelease;onRelease=ReleaseAction::None;
            if(action==ReleaseAction::Disable){auto off=SmartCast::g_settings;off.inventory=false;SmartCast::Reload(off);}
            if(action==ReleaseAction::FocusLoss){testForeground=nullptr;SmartCast::ObserveFocusLoss(WM_ACTIVATEAPP,FALSE);}
            if(action==ReleaseAction::ReenterKey||action==ReleaseAction::Rebind){
                auto keyCode=WPARAM{'1'};
                if(action==ReleaseAction::Rebind){auto next=SmartCast::g_settings;next.slots[0]='Z';SmartCast::Reload(next);keyCode='Z';}
                MSG nested{};nested.hwnd=window;nested.message=WM_KEYDOWN;nested.wParam=keyCode;nested.time=++testTick;
                SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&nested));
                reentered=nested.message==WM_NULL;DispatchMessageW(&nested);
            }
            if(action==ReleaseAction::Destroy)DestroyWindow(window);
            if(action==ReleaseAction::PumpTickets){MSG msg{};unsigned count=0;while(PeekMessageW(&msg,window,0,0,PM_REMOVE)&&count++<100){SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&msg));DispatchMessageW(&msg);}}
        }
        return 0;
    }
    return DefWindowProcW(window,message,key,flags);
}
template<class Check> void Run(Check report,HWND originalWindow){
    WNDCLASSW type{};type.lpfnWndProc=Window;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"SmartCast release ordering fixture";
    if(!RegisterClassW(&type)){report(false,"register the first-party native release ordering window");return;}
    for(const auto& test:cases){
        const auto scenario=test.scenario;
        const auto check=[&](bool passed,const char* detail){report(passed,(std::string(test.name)+": "+detail).c_str());};
        const auto window=CreateWindowW(type.lpszClassName,L"",WS_POPUP,0,0,200,200,nullptr,nullptr,type.hInstance,nullptr);
        if(!window){check(false,"create the private release ordering window");break;}
        events.clear();held=otherHeld=false;reentered=false;onRelease=ReleaseAction::None;testForeground=window;testPostFails=testSendFails=false;
        SmartCast::g_installed=true;SmartCast::g_reloadThread=GetCurrentThreadId();SmartCast::g_settings=SmartCastSettings{};SmartCast::g_settings.inventory=true;
        SmartCast::g_reloadKey=[](int)->SHORT{return 0;};
        const auto down=scenario==Scenario::SystemKey?WM_SYSKEYDOWN:WM_KEYDOWN,up=scenario==Scenario::SystemKey?WM_SYSKEYUP:WM_KEYUP;
        WPARAM key=scenario==Scenario::SystemKey?VK_F10:'1';SmartCast::g_settings.slots[0]=static_cast<int>(key);
        const auto physical=[&](UINT message,LPARAM flags=0){MSG msg{};msg.hwnd=window;msg.message=message;msg.wParam=key;msg.lParam=flags;msg.time=++testTick;
            SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&msg));DispatchMessageW(&msg);return msg;};
        const auto pump=[&]{MSG msg{};unsigned count=0;while(PeekMessageW(&msg,window,0,0,PM_REMOVE)&&count++<100){SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&msg));DispatchMessageW(&msg);}check(count<100,"retired release tickets cannot spin the native message loop");};
        physical(down);
        if(scenario==Scenario::EmptyTicket){
            MSG invalid{};invalid.message=RegisterWindowMessageW(L"War3Launcher.SmartCastRelease.v1");invalid.wParam=1;
            SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&invalid));DispatchMessageW(&invalid);
            check(held&&SmartCast::g_remapped[key]&&events==std::vector<char>({'D'}),"an empty or forged thread ticket cannot retire an active physical mapping");
        }
        if(scenario==Scenario::NestedTickets){MSG second{};second.hwnd=window;second.message=WM_KEYDOWN;second.wParam='2';second.time=++testTick;SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&second));DispatchMessageW(&second);}
        testForeground=nullptr;testPostFails=test.postFails;
        if(scenario!=Scenario::TakeHeldSlot)SmartCast::ObserveFocusLoss(WM_ACTIVATEAPP,FALSE);
        testPostFails=false;testForeground=window;
        if(scenario==Scenario::ForeignUp){
            foreignWindow=CreateWindowW(type.lpszClassName,L"Other native input target",WS_POPUP,0,0,200,200,nullptr,nullptr,type.hInstance,nullptr);
            foreignHeld=false;SendMessageW(foreignWindow,WM_KEYDOWN,VK_NUMPAD7,0);testForeground=foreignWindow;
            MSG release{};release.hwnd=foreignWindow;release.message=WM_KEYUP;release.wParam='1';release.time=++testTick;
            SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&release));DispatchMessageW(&release);
            check(foreignHeld&&!held&&release.wParam=='1'&&events==std::vector<char>({'D','U'}),"a physical keyup in another window releases only the original target and preserves the new window's native key");
            testForeground=window;
        }
        const bool takesSlot=scenario==Scenario::TakeQueuedSlot||scenario==Scenario::TakeFailedSlot||scenario==Scenario::TakeHeldSlot;
        if(takesSlot){auto rebound=SmartCast::g_settings;rebound.slots[0]='Z';check(!SmartCast::Reload(rebound),"a newly bound physical key can take over an occupied native inventory slot");key='Z';}
        if(scenario==Scenario::PhysicalUpFirst)physical(up);
        if(scenario==Scenario::DrainFirst||scenario==Scenario::NestedTickets||scenario==Scenario::TicketSendFailure){
            const auto sent=testReleaseSends;
            onRelease=test.action;
            if(scenario==Scenario::TicketSendFailure)testSendFails=true;
            pump();testSendFails=false;
            check(scenario==Scenario::TicketSendFailure?held&&events==std::vector<char>({'D'}):!held&&events==std::vector<char>({'D','U'}),"queued retirement either completes the native release or retains it after a failed delivery without spinning");
            if(scenario==Scenario::NestedTickets)check(!otherHeld&&testReleaseSends==sent+2,"a nested message loop defers another retired ticket and retries it once after the native callback unwinds");
        }
        if(scenario==Scenario::SendFailure)testSendFails=true;
        onRelease=scenario==Scenario::NestedTickets?ReleaseAction::None:test.action;
        const auto fresh=physical(down);
        if(scenario==Scenario::SendFailure){
            check(fresh.message==WM_NULL&&held&&SmartCast::g_remapped[key],"failed synchronous release retains the native down and its original release obligation");
            testSendFails=false;physical(up);
            check(!held&&events==std::vector<char>({'D','U'})&&!SmartCast::g_remapped[key],"a real release still balances ownership after both queued and synchronous delivery fail");
        }else if(test.cancelsFresh){
            check(fresh.message==WM_NULL&&!held&&events==std::vector<char>({'D','U'})&&!SmartCast::g_remapped[key],"a native release callback changing settings focus or window ownership cancels the stale new down");
            if(test.action==ReleaseAction::ReenterKey||test.action==ReleaseAction::Rebind)check(reentered,"reentrant input cannot acquire the native slot being released, including after rebinding");
        }else{
            check(fresh.wParam==VK_NUMPAD7&&held&&events==std::vector<char>({'D','U','D'}),"the old native release completes before the new down after queued or failed focus retirement");
            if(takesSlot){MSG oldUp{};oldUp.hwnd=window;oldUp.message=WM_KEYUP;oldUp.wParam='1';oldUp.time=++testTick;SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&oldUp));DispatchMessageW(&oldUp);
                check(held&&oldUp.wParam=='1'&&events==std::vector<char>({'D','U','D'}),"releasing the previous physical binding cannot release the new owner of the same native slot");}
            pump();
            check(held&&events==std::vector<char>({'D','U','D'}),"stale queued release tickets cannot release the new physical press");
            physical(up);check(!held&&!SmartCast::g_remapped[key]&&events==std::vector<char>({'D','U','D','U'}),"the fresh native down remains held until its own physical release");
        }
        testForeground=window;testPostFails=testSendFails=false;onRelease=ReleaseAction::None;
        if(foreignWindow){SendMessageW(foreignWindow,WM_KEYUP,VK_NUMPAD7,0);DestroyWindow(foreignWindow);foreignWindow=nullptr;}
        if(IsWindow(window)){pump();DestroyWindow(window);}
        SmartCast::ObserveFocusLoss(WM_CANCELMODE,0);
    }
    UnregisterClassW(type.lpszClassName,type.hInstance);testForeground=originalWindow;
    SmartCast::g_settings=SmartCastSettings{};SmartCast::g_installed=false;SmartCast::g_pending=false;
}
}

namespace DeferredReleaseFixture {
struct Case {
    const char* name;
    bool initialPostFails;
    bool systemKeys=false,retryPostFails=false,retrySendFails=false;
    unsigned heldSlots=2;
};
const Case cases[]={
    {"queued foreign release control",false},
    {"active foreign release after failed post",true},
    {"active system-key foreign release",true,true},
    {"deferred release retry post fails",true,false,true},
    {"deferred release retry send fails",true,false,false,true},
    {"two active foreign releases in one callback",true,false,false,false,3}
};
const Case* current=nullptr;
HWND foreign=nullptr;
std::array<bool,3> held{};
std::array<unsigned,3> nativeDowns{},nativeUps{};
bool nested=false,foreignPreserved=false,queueWorked=false;
unsigned foreignUps=0;
UINT Down(){return current->systemKeys?WM_SYSKEYDOWN:WM_KEYDOWN;}
UINT Up(){return current->systemKeys?WM_SYSKEYUP:WM_KEYUP;}
WPARAM Key(unsigned slot){return (current->systemKeys?VK_F10:'1')+slot;}
MSG Physical(HWND window,UINT message,WPARAM key){
    ++testTick;
    queueWorked=PostMessageW(window,message,key,message==Up()?static_cast<LPARAM>(0xC0000001u):1)!=0;
    MSG msg{};
    queueWorked=queueWorked&&PeekMessageW(&msg,window,message,message,PM_REMOVE)!=0;
    if(queueWorked)DispatchMessageW(&msg);
    return msg;
}
LRESULT CALLBACK Window(HWND window,UINT message,WPARAM key,LPARAM flags){
    if(message==WM_KEYDOWN||message==WM_KEYUP||message==WM_SYSKEYDOWN||message==WM_SYSKEYUP){
        if(window==foreign){
            ++foreignUps;foreignPreserved=foreignPreserved&&message==Up()&&key>=Key(1)&&key<Key(current->heldSlots);
        }else for(unsigned slot=0;slot<held.size();++slot)if(key==SmartCast::kSlotVk[slot]){
            held[slot]=message==Down();
            if(held[slot])++nativeDowns[slot];else ++nativeUps[slot];
            if(!slot&&!held[slot]&&nested){
                nested=false;
                for(unsigned other=1;other<current->heldSlots;++other)Physical(foreign,Up(),Key(other));
                testPostFails=current->retryPostFails;
            }
            return 0;
        }
    }
    return DefWindowProcW(window,message,key,flags);
}
template<class Check> void Run(Check report,HWND originalWindow){
    WNDCLASSW type{};type.lpfnWndProc=Window;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"SmartCast deferred foreign release fixture";
    if(!RegisterClassW(&type)){report(false,"register the first-party deferred release window");return;}
    for(const auto& test:cases){
        current=&test;
        const auto check=[&](bool passed,const char* detail){report(passed,(std::string(test.name)+": "+detail).c_str());};
        const auto window=CreateWindowW(type.lpszClassName,L"",WS_POPUP,0,0,200,200,nullptr,nullptr,type.hInstance,nullptr);
        foreign=CreateWindowW(type.lpszClassName,L"",WS_POPUP,0,0,200,200,nullptr,nullptr,type.hInstance,nullptr);
        if(!window||!foreign){check(false,"create both private input targets");if(window)DestroyWindow(window);if(foreign)DestroyWindow(foreign);foreign=nullptr;break;}
        held={};nativeDowns={};nativeUps={};nested=false;foreignPreserved=true;foreignUps=0;queueWorked=true;
        testPostFails=testSendFails=false;testForeground=window;
        SmartCast::g_settings=SmartCastSettings{};SmartCast::g_settings.inventory=true;
        SmartCast::g_installed=true;SmartCast::g_reloadThread=GetCurrentThreadId();SmartCast::g_reloadKey=[](int)->SHORT{return 0;};
        for(unsigned slot=0;slot<test.heldSlots;++slot){SmartCast::g_settings.slots[slot]=static_cast<int>(Key(slot));SmartCast::g_rebindBlocked[Key(slot)]=false;}
        SmartCast::g_focusHook=SetWindowsHookExW(WH_CALLWNDPROC,SmartCast::FocusHook,nullptr,GetCurrentThreadId());
        SmartCast::g_hook=SetWindowsHookExW(WH_GETMESSAGE,SmartCast::Hook,nullptr,GetCurrentThreadId());
        check(SmartCast::g_focusHook&&SmartCast::g_hook,"install real first-party input and focus hooks");
        const auto pump=[&]{MSG msg{};unsigned count=0;while(count<100&&PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){++count;DispatchMessageW(&msg);}check(count<100,"deferred releases cannot spin the native queue");};
        for(unsigned slot=0;slot<test.heldSlots;++slot)Physical(window,Down(),Key(slot));
        check(queueWorked&&held[0]&&held[1]&&(test.heldSlots<3||held[2]),"real queued physical downs acquire all native slots");
        testForeground=nullptr;testPostFails=test.initialPostFails;
        SendMessageW(window,WM_ACTIVATEAPP,FALSE,0);
        check(test.initialPostFails?SmartCast::g_remapped[Key(1)]!=0:SmartCast::g_retired[Key(1)].ticket!=0,"focus failure retains the active debt while success creates a release ticket");
        testPostFails=false;testForeground=window;nested=true;
        const auto fresh=Physical(window,Down(),Key(0));
        check(fresh.message==WM_NULL&&foreignUps==test.heldSlots-1&&foreignPreserved,"nested foreign keyups keep their physical channel and cancel the stale outer down");
        std::array<SmartCast::RetiredMapping,3> deferred{};
        for(unsigned slot=1;slot<test.heldSlots;++slot){
            deferred[slot]=SmartCast::g_retired[Key(slot)];
            check(!SmartCast::g_remapped[Key(slot)]&&deferred[slot].ticket&&deferred[slot].release.hwnd==window&&
                deferred[slot].release.message==Up()&&deferred[slot].release.wParam==SmartCast::kSlotVk[slot],
                "reentrant active or retired release retains its exact original target and native channel");
        }
        testPostFails=false;testSendFails=test.retrySendFails;pump();testSendFails=false;
        for(unsigned slot=1;slot<test.heldSlots;++slot){
            const bool retryFailed=test.retryPostFails||test.retrySendFails;
            if(retryFailed){
                const auto& debt=SmartCast::g_retired[Key(slot)];
                check(held[slot]&&nativeUps[slot]==0&&debt.ticket==deferred[slot].ticket&&!debt.queued&&
                    debt.release.hwnd==window&&SmartCast::g_nativeOwners[slot]==Key(slot),
                    "failed deferred delivery retains one unqueued release debt without losing ownership");
            }else check(!held[slot]&&nativeUps[slot]==1&&!SmartCast::g_remapped[Key(slot)]&&!SmartCast::g_retired[Key(slot)].ticket,
                "the only physical up balances the original native down after the callback unwinds");
            const auto next=Physical(window,Down(),Key(slot));
            check(next.wParam==SmartCast::kSlotVk[slot]&&held[slot]&&nativeUps[slot]==1&&nativeDowns[slot]==2,
                "a fresh press completes any failed debt before claiming the same native slot");
            if(deferred[slot].ticket)PostMessageW(window,SmartCast::g_releaseMessage,Key(slot),static_cast<LPARAM>(deferred[slot].ticket));
            pump();check(held[slot]&&nativeUps[slot]==1,"a stale deferred ticket cannot release the new native owner");
            Physical(window,Up(),Key(slot));
            check(!held[slot]&&nativeUps[slot]==2&&!SmartCast::g_nativeOwners[slot]&&!SmartCast::g_retired[Key(slot)].ticket,
                "the fresh physical release balances exactly once and clears native ownership");
        }
        Physical(window,Up(),Key(0));pump();
        check(!held[0]&&nativeUps[0]==1&&!SmartCast::g_remapped[Key(0)]&&!SmartCast::g_retired[Key(0)].ticket,
            "the interrupted outer press leaves no native release debt");
        if(SmartCast::g_focusHook)UnhookWindowsHookEx(SmartCast::g_focusHook);if(SmartCast::g_hook)UnhookWindowsHookEx(SmartCast::g_hook);
        SmartCast::g_hook=SmartCast::g_focusHook=nullptr;
        DestroyWindow(foreign);foreign=nullptr;DestroyWindow(window);
    }
    UnregisterClassW(type.lpszClassName,type.hInstance);testForeground=originalWindow;current=nullptr;
    SmartCast::g_settings=SmartCastSettings{};SmartCast::g_installed=false;SmartCast::g_pending=false;
}
}

int main() {
    int failures = 0;
    auto check = [&](bool passed, const char* name) {
        std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
        if (!passed) ++failures;
    };
    SmartCastSettings d;
    check(d.SlotOf('1') == 0 && d.SlotOf('6') == 5 && d.SlotOf('7') == -1, "default slots are 1-6");
    check(d.IsCastKey('Q') && !d.IsCastKey('1'), "default smart cast covers letters only");
    check(SmartCastSettings::ToVirtualKey("f12") == 0x7B && SmartCastSettings::ToVirtualKey("F13") == 0 &&
        SmartCastSettings::ToVirtualKey("F01") == 0 && SmartCastSettings::ToVirtualKey("") == 0 && SmartCastSettings::ToVirtualKey(" 1 ") == '1', "key names map like the launcher (trimmed, case-insensitive)");
    auto s = SmartCastSettings::Parse(nlohmann::json::parse(R"({"SmartCastKeys":"","Slot1":"Z"})"));
    check(!s.IsCastKey('Q') && s.SlotOf('Z') == 0, "empty key list disables letters; custom slot applies");
    check(SmartCast::MarkerName(42) == L"Local\\War3LauncherInGameSmartCast_42", "marker name matches the launcher");
    check(SmartCast::kSlotVk[0] == VK_NUMPAD7 && SmartCast::kSlotVk[5] == VK_NUMPAD2, "slots map to the game's numpad inventory keys");
    SmartCastSettings on; on.smartCast = true;
    check(SmartCast::Initialize(on) != nullptr && !SmartCast::g_installed, "initialize refuses to run without Game.dll 1.27a");
    check(SmartCast::Initialize(SmartCastSettings{}) == nullptr && !SmartCast::g_installed, "nothing is installed when both features are off");
    auto* game = static_cast<BYTE*>(VirtualAlloc(nullptr, 0xC00000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    auto* ui = static_cast<BYTE*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    POINT cursor{}; GetCursorPos(&cursor);
    HWND window = CreateWindowExW(0, L"STATIC", L"SmartCast fixture", WS_POPUP,
        cursor.x - 100, cursor.y - 100, 200, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!game || !ui || !window) return 1;
    POINT center{100,100};if(!ClientToScreen(window,&center))return 1;testCursor=center;
    testForeground = window;
    SmartCast::g_game = reinterpret_cast<uintptr_t>(game);
    *reinterpret_cast<DWORD*>(game + SmartCast::kGameWar3) = 1;
    *reinterpret_cast<DWORD*>(game + SmartCast::kGameUi) = reinterpret_cast<DWORD>(ui);
    auto& chat = *reinterpret_cast<DWORD*>(game + SmartCast::kIsChatting);
    auto& targeting = *reinterpret_cast<DWORD*>(ui + SmartCast::kTargetMode);
    SmartCast::g_settings.inventory = true;
    auto event = [&](UINT message, WPARAM vk, LPARAM flags = 0) {
        MSG msg{}; msg.hwnd = window; msg.message = message; msg.wParam = vk; msg.lParam = flags;msg.time=testTick;
        SmartCast::Hook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&msg));
        return msg;
    };
    auto key=[&](UINT message,WPARAM vk,LPARAM flags=0){return event(message,vk,flags).wParam;};
    auto release = [&](WPARAM vk) { key(WM_KEYUP, vk); };
    auto notify = [&](UINT message, WPARAM param) {
        MSG msg{}; msg.hwnd = window; msg.message = message; msg.wParam = param;
        SmartCast::Hook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&msg));
    };
    chat = 0;
    WfeSourceAutoCast::claim=true;WfeSourceAutoCast::messageCalls=0;SmartCast::g_pending=true;
    check(key(WM_KEYDOWN,'1')=='1'&&!SmartCast::g_pending&&!SmartCast::g_remapped['1']&&key(WM_KEYUP,'1')=='1'&&!WfeSourceAutoCast::messageCalls,
        "reserved WFE commands bypass legacy remapping without early execution or destroying the queued native message");WfeSourceAutoCast::claim=false;
    std::array<BYTE,0x200> nativeChatFrame{};*reinterpret_cast<uintptr_t*>(ui+0x3FC)=reinterpret_cast<uintptr_t>(nativeChatFrame.data());*reinterpret_cast<uint32_t*>(nativeChatFrame.data()+0x1DC)=1;
    check(key(WM_KEYDOWN,'1')=='1'&&!SmartCast::g_remapped['1'],"native open chat blocks legacy remapping even when another helper leaves the global chat flag zero");release('1');
    *reinterpret_cast<uint32_t*>(nativeChatFrame.data()+0x1DC)=0;
    check(key(WM_KEYDOWN,'1')==VK_NUMPAD7&&key(WM_KEYUP,'1')==VK_NUMPAD7,"native chat closing restores legacy remapping without retaining chat or key ownership");*reinterpret_cast<uintptr_t*>(ui+0x3FC)=0;
    *reinterpret_cast<uintptr_t*>(ui+0x3FC)=1;
    check(key(WM_KEYDOWN,'1')=='1'&&!SmartCast::g_remapped['1'],"an unreadable nonzero native chat frame blocks remapping without dereferencing untrusted memory");release('1');*reinterpret_cast<uintptr_t*>(ui+0x3FC)=0;
    *reinterpret_cast<uintptr_t*>(ui+0x3FC)=reinterpret_cast<uintptr_t>(nativeChatFrame.data());key(WM_KEYDOWN,VK_RETURN);release(VK_RETURN);testTick+=200;
    check(key(WM_KEYDOWN,'1')=='1',"Enter fallback remains blocked while helpers leave both native chat indicators zero");release('1');
    *reinterpret_cast<uint32_t*>(nativeChatFrame.data()+0x1DC)=1;SmartCast::Chatting();*reinterpret_cast<uint32_t*>(nativeChatFrame.data()+0x1DC)=0;
    check(!SmartCast::Chatting()&&key(WM_KEYDOWN,'1')==VK_NUMPAD7&&key(WM_KEYUP,'1')==VK_NUMPAD7,"an observed native open-to-closed transition clears Enter fallback even with a stale zero global flag");*reinterpret_cast<uintptr_t*>(ui+0x3FC)=0;
    check(key(WM_KEYDOWN, '1') == VK_NUMPAD7 && key(WM_KEYUP, '1') == VK_NUMPAD7,
        "foreground closed chat maps both key down and key up");
    key(WM_KEYDOWN, VK_RETURN);
    key(WM_KEYDOWN, VK_RETURN, 1 << 30); release(VK_RETURN);
    testTick += 200;
    check(key(WM_KEYDOWN, '1') == '1', "Enter latch protects typing despite a stale zero flag and repeated Enter"); release('1');
    testForeground = nullptr; notify(WM_ACTIVATEAPP, FALSE);
    testForeground = window; testTick += 200;
    check(key(WM_KEYDOWN, '1') == '1', "known open chat survives focus loss and return"); release('1');
    key(WM_KEYDOWN, VK_ESCAPE); release(VK_ESCAPE);
    check(key(WM_KEYDOWN, '1') == '1', "closing chat waits for the game to process Escape"); release('1');
    testTick += 200;
    check(key(WM_KEYDOWN, '1') == VK_NUMPAD7, "Escape restores inventory remapping after cooldown"); release('1');
    chat = 1;
    check(key(WM_KEYDOWN, '1') == '1', "positive chat flag blocks remapping"); release('1');
    chat = 2;
    check(key(WM_KEYDOWN, '1') == '1', "unexpected chat value remains unknown"); release('1');
    chat = 0;
    DWORD oldProtection = 0;
    VirtualProtect(game + (SmartCast::kIsChatting & ~0xFFF), 4096, PAGE_NOACCESS, &oldProtection);
    check(key(WM_KEYDOWN, '1') == '1', "unreadable chat flag blocks remapping"); release('1');
    DWORD ignored = 0;
    VirtualProtect(game + (SmartCast::kIsChatting & ~0xFFF), 4096, oldProtection, &ignored);
    testForeground = nullptr;
    check(key(WM_KEYDOWN, '1') == '1', "background game does not remap keys"); release('1');
    targeting = 1;
    SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick; SmartCast::g_pendingWnd = window;
    SmartCast::CheckPending();
    MSG click{};
    check(!SmartCast::g_pending && !PeekMessageW(&click, window, WM_LBUTTONDOWN, WM_LBUTTONUP, PM_REMOVE),
        "pending cast cancels without mouse messages after focus loss");
    testForeground = window;
    SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick; SmartCast::g_pendingWnd = window;
    notify(WM_ACTIVATEAPP, FALSE);
    check(!SmartCast::g_pending && !PeekMessageW(&click, window, WM_LBUTTONDOWN, WM_LBUTTONUP, PM_REMOVE),
        "deactivation cancels pending cast even if focus returns before the next poll");
    SmartCast::g_focusHook = SetWindowsHookExW(WH_CALLWNDPROC, SmartCast::FocusHook, nullptr, GetCurrentThreadId());
    SmartCast::g_pending = true;
    SendMessageW(window, WM_ACTIVATEAPP, FALSE, 0);
    check(SmartCast::g_focusHook != nullptr && !SmartCast::g_pending,
        "actual sent deactivation is observed by the focus hook");
    if (SmartCast::g_focusHook) UnhookWindowsHookEx(SmartCast::g_focusHook);
    SmartCast::g_focusHook = nullptr;
    testCursor.x+=10000;
    SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick; SmartCast::g_pendingWnd = window;
    SmartCast::CheckPending();
    check(!SmartCast::g_pending&&!PeekMessageW(&click,window,WM_LBUTTONDOWN,WM_LBUTTONUP,PM_REMOVE),
        "cursor outside the fixture client cancels targeting without mouse messages");
    testCursor=center;testCursorValid=false;
    SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick; SmartCast::g_pendingWnd = window;
    SmartCast::CheckPending();
    check(!SmartCast::g_pending&&!PeekMessageW(&click,window,WM_LBUTTONDOWN,WM_LBUTTONUP,PM_REMOVE),
        "failed cursor lookup cancels targeting without mouse messages");
    testCursorValid=true;
    SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick; SmartCast::g_pendingWnd = window;
    SmartCast::CheckPending();
    int clicks = 0;
    bool ordered=true;
    while (PeekMessageW(&click, window, WM_LBUTTONDOWN, WM_LBUTTONUP, PM_REMOVE)) {
        ordered=ordered&&click.message==(clicks==0?WM_LBUTTONDOWN:WM_LBUTTONUP)&&
            click.lParam==MAKELPARAM(100,100)&&click.wParam==(clicks==0?MK_LBUTTON:0);++clicks;
    }
    check(!SmartCast::g_pending && clicks == 2 && ordered, "foreground targeting still completes one down/up click pair");
    targeting = 0;
    key(WM_KEYDOWN, VK_RETURN); release(VK_RETURN); testTick += 200;
    key(WM_KEYDOWN, VK_RETURN); release(VK_RETURN); testTick += 200;
    check(key(WM_KEYDOWN, '1') == VK_NUMPAD7, "second Enter closes the latched chat"); release('1');
    SmartCast::g_settings.inventory = false; SmartCast::g_settings.smartCast = true;
    SmartCast::g_pending = false;
    key(WM_KEYDOWN, 'Q'); release('Q');
    check(SmartCast::g_pending, "foreground skill key arms smart cast when chat is closed");
    key(WM_KEYDOWN, VK_RETURN); release(VK_RETURN); testTick += 200;
    key(WM_KEYDOWN, 'Q'); release('Q');
    check(!SmartCast::g_pending, "latched chat cancels a previous cast and blocks new skill casts");
    key(WM_KEYDOWN, VK_ESCAPE); release(VK_ESCAPE); testTick += 200;
    VirtualProtect(game + (SmartCast::kIsChatting & ~0xFFF), 4096, PAGE_NOACCESS, &oldProtection);
    key(WM_KEYDOWN, 'E'); release('E');
    check(!SmartCast::g_pending, "unreadable chat flag blocks skill casts as well as inventory mapping");
    VirtualProtect(game + (SmartCast::kIsChatting & ~0xFFF), 4096, oldProtection, &ignored);
    key(WM_SYSKEYDOWN, VK_RETURN, 1 << 29); key(WM_SYSKEYUP, VK_RETURN, 1 << 29); testTick += 200;
    key(WM_KEYDOWN, 'E'); release('E');
    check(SmartCast::g_pending, "Alt+Enter does not open the chat latch or disable smart cast");
    SmartCast::g_pending = false;
    SmartCast::g_installed=true;SmartCast::g_reloadThread=GetCurrentThreadId();
    SmartCast::g_reloadKey=[](int key)->SHORT{return key=='Z'?SHORT(0x8000):0;};
    SmartCast::g_settings=SmartCastSettings{};SmartCast::g_settings.inventory=true;
    check(key(WM_KEYDOWN,'1')==VK_NUMPAD7,"hot settings fixture acquires the old physical inventory mapping");
    auto rebound=SmartCast::g_settings;rebound.slots[0]='Z';rebound.slots[5]='1';rebound.inventorySmartCast=false;
    check(!SmartCast::Reload(rebound)&&SmartCast::g_settings.inventory&&!SmartCast::g_settings.inventorySmartCast,"inventory live update applies inner checkboxes and keys");
    check(key(WM_KEYUP,'1')==VK_NUMPAD7&&key(WM_KEYDOWN,'1')==VK_NUMPAD2&&key(WM_KEYUP,'1')==VK_NUMPAD2,"held inventory key releases the original slot before its new slot becomes active");
    check(key(WM_KEYDOWN,'Z',LPARAM{1}<<30)=='Z'&&key(WM_KEYUP,'Z')=='Z'&&key(WM_KEYDOWN,'Z')==VK_NUMPAD7,"newly rebound held keys remain inhibited until physical release");release('Z');
    SmartCast::g_reloadKey=[](int key)->SHORT{return key=='1'||key=='Q'?SHORT(0x8000):0;};
    SmartCastSettings disabled;
    check(!SmartCast::Reload(disabled)&&!SmartCast::g_settings.inventory&&!SmartCast::g_settings.smartCast&&SmartCast::g_installed,"both masters disable live while retaining the prepared input route");
    key(WM_KEYUP,'1');key(WM_KEYUP,'Q');
    auto enabled=disabled;enabled.inventory=enabled.smartCast=true;
    check(!SmartCast::Reload(enabled)&&SmartCast::g_rebindBlocked['1']&&SmartCast::g_rebindBlocked['Q'],"enabling unchanged bindings blocks keys already held while both masters were off");
    check(key(WM_KEYDOWN,'1',LPARAM{1}<<30)=='1'&&key(WM_KEYDOWN,'Q',LPARAM{1}<<30)=='Q'&&!SmartCast::g_pending,"held keys do not remap or cast immediately after enabling");
    release('1');release('Q');key(WM_KEYDOWN,'Q');release('Q');
    check(SmartCast::g_pending,"smart cast takes effect on the next fresh key press without restarting");
    check(key(WM_KEYDOWN,'1')==VK_NUMPAD7,"reenabled inventory maps a fresh key press without restarting");
    SmartCast::g_pending=true;check(!SmartCast::Reload(disabled)&&!SmartCast::g_pending,"disabling masters cancels an armed cast immediately");
    WfeSourceAutoCast::claim=true;
    MSG repeat{};repeat.hwnd=window;repeat.message=WM_KEYDOWN;repeat.wParam='1';repeat.lParam=LPARAM{1}<<30;
    SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&repeat));
    check(repeat.message==WM_NULL&&SmartCast::g_remapped['1']&&key(WM_KEYUP,'1')==VK_NUMPAD7&&!SmartCast::g_remapped['1'],"disabling during a held mapping stops repeats and releases its native key even when WFE newly claims the physical key");
    WfeSourceAutoCast::claim=false;release('Q');key(WM_KEYDOWN,'Q');release('Q');
    check(!SmartCast::g_pending&&key(WM_KEYDOWN,'1')=='1',"disabled masters pass subsequent key presses through without casts or remapping");release('1');
    SmartCast::g_reloadKey=[](int)->SHORT{return 0;};
    enabled.smartCast=false;
    check(!SmartCast::Reload(enabled)&&SmartCast::g_settings.inventory&&!SmartCast::g_settings.smartCast&&key(WM_KEYDOWN,'1')==VK_NUMPAD7&&!SmartCast::g_pending,"inventory can enable independently while smart cast stays disabled");release('1');
    enabled.inventory=false;enabled.smartCast=true;
    check(!SmartCast::Reload(enabled)&&!SmartCast::g_settings.inventory&&SmartCast::g_settings.smartCast&&key(WM_KEYDOWN,'1')=='1',"smart cast can enable independently while inventory stays disabled");release('1');key(WM_KEYDOWN,'Q');release('Q');check(SmartCast::g_pending,"independent smart-cast enable arms its own configured skill");
    bool wrongThreadRejected=false;std::thread wrongThread([&]{wrongThreadRejected=SmartCast::Reload(disabled)!=nullptr;});wrongThread.join();
    check(wrongThreadRejected&&SmartCast::g_settings.smartCast,"input switch updates reject a different thread without changing active flags");
    SmartCast::g_reloadKey=[](int)->SHORT{return 0;};
    check(!SmartCast::Reload(disabled),"held-key review regressions begin with disabled input");
    enabled.inventory=true;enabled.smartCast=true;
    check(!SmartCast::Reload(enabled)&&key(WM_KEYDOWN,'1')==VK_NUMPAD7,"rapid-toggle fixture acquires a native inventory down");
    SmartCast::g_reloadKey=[](int key)->SHORT{return key=='1'?SHORT(0x8000):0;};
    check(!SmartCast::Reload(disabled)&&event(WM_KEYDOWN,'1',LPARAM{1}<<30).message==WM_NULL,"disabling suppresses repeats while retaining the native release obligation");
    check(!SmartCast::Reload(enabled)&&SmartCast::g_rebindBlocked['1']&&event(WM_KEYDOWN,'1',LPARAM{1}<<30).message==WM_NULL,"reenabling while the old mapped key is still held cannot resume inventory repeats");
    check(!SmartCast::Reload(enabled)&&event(WM_KEYDOWN,'1',LPARAM{1}<<30).message==WM_NULL,"unrelated repeated saves cannot unblock the retained mapped press");
    WfeSourceAutoCast::claim=true;
    check(key(WM_KEYUP,'1')==VK_NUMPAD7&&!SmartCast::g_rebindBlocked['1']&&!SmartCast::g_remapped['1'],"a blocked mapped key still releases the original native slot even when WFE reserves its physical key");
    WfeSourceAutoCast::claim=false;SmartCast::g_reloadKey=[](int)->SHORT{return 0;};
    check(key(WM_KEYDOWN,'1')==VK_NUMPAD7,"a fresh inventory press works immediately after the rapid-toggle release");release('1');

    enabled.smartCast=false;check(!SmartCast::Reload(enabled)&&key(WM_KEYDOWN,'1')==VK_NUMPAD7,"focus-loss fixture acquires an owned native down");
    testForeground=nullptr;notify(WM_ACTIVATEAPP,FALSE);notify(WM_KILLFOCUS,0);
    const auto sentBefore=testReleaseSends;
    const auto pumpRetired=[&]{MSG queued{};while(PeekMessageW(&queued,window,0,0,PM_REMOVE)){SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&queued));DispatchMessageW(&queued);}};
    pumpRetired();
    const bool retiredOnce=testReleaseSends==sentBefore+1&&testLastRelease.message==WM_KEYUP&&testLastRelease.wParam==VK_NUMPAD7&&
        (static_cast<uint32_t>(testLastRelease.lParam)&0xC0000000u)==0xC0000000u&&((testLastRelease.lParam>>16)&0xFF)==SmartCast::kSlotScan[0];
    check(retiredOnce&&!SmartCast::g_remapped['1'],"focus loss queues exactly one balanced native release before ownership is retired");
    ++testTick;check(!SmartCast::Reload(disabled),"inventory disables after its physical release happened outside the game");
    testForeground=window;++testTick;
    const auto firstNormal=event(WM_KEYDOWN,'1'),firstNormalUp=event(WM_KEYUP,'1');
    check(firstNormal.message==WM_KEYDOWN&&firstNormal.wParam=='1'&&firstNormalUp.wParam=='1',"returning after background release and disable preserves the very first normal down and up");

    testForeground=nullptr;SmartCast::g_reloadKey=[](int key)->SHORT{return key=='1'?SHORT(0x8000):0;};
    check(!SmartCast::Reload(enabled)&&SmartCast::g_rebindBlocked['1'],"background live enable blocks the key held at the save");
    MSG oldQueued{};oldQueued.hwnd=window;oldQueued.message=WM_KEYDOWN;oldQueued.wParam='1';oldQueued.time=testTick-1;
    testForeground=window;SmartCast::Hook(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&oldQueued));
    check(oldQueued.wParam=='1'&&SmartCast::g_rebindBlocked['1']&&!SmartCast::g_remapped['1'],"a fresh-looking down queued before the save cannot bypass held-key protection");
    SmartCast::g_reloadKey=[](int)->SHORT{return 0;};++testTick;
    check(key(WM_KEYDOWN,'1')==VK_NUMPAD7&&!SmartCast::g_rebindBlocked['1'],"a newer fresh press works on its first attempt after release outside the game");release('1');
    WfeSourceAutoCast::claim=true;SmartCast::g_rebindBlocked['1']=true;
    check(key(WM_KEYUP,'1')=='1'&&!SmartCast::g_rebindBlocked['1'],"a release reserved by WFE clears the native remapper's block before delegation");
    WfeSourceAutoCast::claim=false;check(key(WM_KEYDOWN,'1')==VK_NUMPAD7,"the first press after WFE releases the old key already uses its inventory mapping");release('1');

    check(key(WM_KEYDOWN,'1')==VK_NUMPAD7,"failed-release fixture acquires an owned native down");
    testPostFails=true;testForeground=nullptr;notify(WM_ACTIVATEAPP,FALSE);
    check(SmartCast::g_remapped['1']&&SmartCast::g_rebindBlocked['1'],"a failed queued native release retains the old release obligation and suppresses repeats");
    testPostFails=false;testForeground=window;
    check(event(WM_KEYDOWN,'1',LPARAM{1}<<30).message==WM_NULL&&key(WM_KEYUP,'1')==VK_NUMPAD7&&!SmartCast::g_remapped['1'],"a real keyup still balances the old mapping after a queued release failed");

    auto systemKey=enabled;systemKey.slots[0]=VK_F10;check(!SmartCast::Reload(systemKey)&&key(WM_SYSKEYDOWN,VK_F10)==VK_NUMPAD7,"system-key mapping preserves its original message channel");
    testForeground=nullptr;notify(WM_ACTIVATEAPP,FALSE);
    pumpRetired();check(testLastRelease.message==WM_SYSKEYUP&&testLastRelease.wParam==VK_NUMPAD7&&!SmartCast::g_remapped[VK_F10],"retiring a system-key mapping dispatches its paired system-key release");
    testForeground=window;release(VK_F10);check(!SmartCast::Reload(disabled),"release regressions leave both features disabled");
    const auto beforeWrap=testTick;testTick=0xFFFFFFF0u;
    auto spellOnly=disabled;spellOnly.smartCast=true;
    SmartCast::g_reloadKey=[](int key)->SHORT{return key=='Q'?SHORT(0x8000):0;};
    check(!SmartCast::Reload(spellOnly)&&SmartCast::g_rebindBlocked['Q'],"smart-cast activation protects a held key near the tick-counter wrap");
    SmartCast::g_reloadKey=[](int)->SHORT{return 0;};testTick+=32;
    key(WM_KEYDOWN,'Q');release('Q');
    check(SmartCast::g_pending&&!SmartCast::g_rebindBlocked['Q'],"a fresh skill press after a missed background release remains usable across tick-counter wrap");
    testTick=beforeWrap+1;check(!SmartCast::Reload(disabled),"wrap regression restores disabled input before the lazy-install fixture");
    SmartCast::g_installed=false;SmartCast::g_pending=false;SmartCast::g_settings=disabled;
    check(!SmartCast::Reload(disabled)&&!SmartCast::g_hook&&!SmartCast::g_installed,"saving both-off settings does not install input hooks");
    enabled=disabled;enabled.smartCast=true;
    check(SmartCast::Reload(enabled)&&!SmartCast::g_installed,"first live enable rejects an unavailable game without installing input hooks");
    testGame=reinterpret_cast<HMODULE>(game);
    SmartCast::g_reloadKey=[](int key)->SHORT{return key=='Q'?SHORT(0x8000):0;};
    check(SmartCast::ReserveDisabled()&&!SmartCast::g_installed&&SmartCast::g_marker,"cold-disabled fixture reserves the native owner without installing hooks");
    check(!SmartCast::Reload(enabled)&&SmartCast::g_installed&&SmartCast::g_hook&&SmartCast::g_focusHook&&SmartCast::g_rebindBlocked['Q'],"first live enable installs real first-party hooks on the owning thread and blocks previously held keys");
    release('Q');key(WM_KEYDOWN,'Q');release('Q');check(SmartCast::g_pending,"input route installed from an off startup actually handles skill presses");
    check(!SmartCast::Reload(disabled)&&!SmartCast::g_pending&&SmartCast::g_installed,"lazily installed input route also disables live");
    if(SmartCast::g_focusHook)UnhookWindowsHookEx(SmartCast::g_focusHook);if(SmartCast::g_hook)UnhookWindowsHookEx(SmartCast::g_hook);
    SmartCast::g_hook=SmartCast::g_focusHook=nullptr;SmartCast::g_installed=false;testGame=nullptr;
    OrderingFixture::Run(check,window);
    DeferredReleaseFixture::Run(check,window);
    // Round 27 (NC-08): nested release must not drop another held key's physical WM_KEYUP after slot swap and must clear g_rebindBlocked
    {
        SmartCast::g_installed = true; SmartCast::g_reloadThread = GetCurrentThreadId();
        SmartCast::g_reloadKey = [](int) -> SHORT { return 0; };
        SmartCastSettings twoKeys; twoKeys.inventory = true;
        twoKeys.slots[0] = '1'; twoKeys.slots[1] = '2';
        testForeground = window;
        check(!SmartCast::Reload(twoKeys) &&
              key(WM_KEYDOWN, '1') == VK_NUMPAD7 &&
              key(WM_KEYDOWN, '2') == VK_NUMPAD8,
            "Round 27 NC-08 setup acquires two simultaneous remapped inventory holds");
        auto swapped = twoKeys; swapped.slots[0] = '2'; swapped.slots[1] = '1';
        check(!SmartCast::Reload(swapped),
            "Round 27 NC-08 hot-reload swaps slots while both keys remain held");
        SmartCast::g_releasingKey = '1';
        SmartCast::g_releasingNative = VK_NUMPAD7;
        SmartCast::g_rebindBlocked['1'] = true;
        SmartCast::g_rebindBlocked['2'] = true;
        const auto otherUp = event(WM_KEYUP, '2');
        check(otherUp.message == WM_KEYUP && otherUp.wParam == VK_NUMPAD8 &&
              !SmartCast::g_remapped['2'] && !SmartCast::g_rebindBlocked['2'],
            "Round 27 NC-08 nested release preserves physical WM_KEYUP of swapped second key and clears its rebind block");
        const auto selfUp = event(WM_KEYUP, '1');
        check(selfUp.message == WM_NULL && !SmartCast::g_rebindBlocked['1'],
            "Round 27 NC-08 nested release clears g_rebindBlocked when releasing key's own physical WM_KEYUP arrives");
        SmartCast::g_releasingKey = 0; SmartCast::g_releasingNative = 0;
        SmartCast::g_remapped['1'] = 0; SmartCast::g_mappingReleases['1'] = {};
        SmartCast::g_retired['1'] = {}; SmartCast::g_nativeOwners[0] = 0;
        SmartCast::g_installed = false;
    }
    // M-03: SmartCast bridge mode installs zero WH_GETMESSAGE/WH_CALLWNDPROC hooks and preserves full remap/cast/release semantics.
    {
        testGame = reinterpret_cast<HMODULE>(game);
        testForeground = window;
        testPostFails = testSendFails = false;
        testCursor = center; testCursorValid = true; testTick += 200;
        chat = 0; targeting = 0;
        SmartCast::g_installed = false; SmartCast::g_useBridgeHooks = false;
        SmartCast::g_hook = nullptr; SmartCast::g_focusHook = nullptr;
        SmartCast::g_reloadThread = 0; SmartCast::g_pending = false;
        SmartCast::g_reloadKey = [](int) -> SHORT { return 0; };
        SmartCast::g_messageTime = []() -> DWORD { return testTick; };
        std::memset(SmartCast::g_remapped, 0, sizeof(SmartCast::g_remapped));
        std::memset(SmartCast::g_retired, 0, sizeof(SmartCast::g_retired));
        std::memset(SmartCast::g_rebindBlocked, 0, sizeof(SmartCast::g_rebindBlocked));
        std::memset(SmartCast::g_nativeOwners, 0, sizeof(SmartCast::g_nativeOwners));
        GameWindowControlsBridge::owner.store(GetCurrentThreadId(), std::memory_order_release);
        GameWindowControlsBridge::port = {};
        SmartCastSettings bridgeCfg; bridgeCfg.inventory = true; bridgeCfg.smartCast = true;
        // Before GameWindowControls attaches a window (Active() == false), SmartCast MUST keep fallback hooks
        // instead of entering bridge mode prematurely, then seamlessly upgrade on attach and downgrade on detach.
        const char* preActiveErr = SmartCast::Initialize(bridgeCfg);
        const bool stayedFallbackBeforeAttach = (preActiveErr == nullptr) && SmartCast::g_installed &&
            !SmartCast::g_useBridgeHooks && SmartCast::g_hook != nullptr && SmartCast::g_focusHook != nullptr &&
            GameWindowControlsBridge::smartCast.onBridgeAttached != nullptr &&
            GameWindowControlsBridge::smartCast.onBridgeDetached != nullptr;
        GameWindowControlsBridge::port.active = []() { return true; };
        GameWindowControlsBridge::smartCast.onBridgeAttached();
        const bool upgradedOnAttachCb = SmartCast::g_useBridgeHooks && SmartCast::g_hook == nullptr && SmartCast::g_focusHook == nullptr;
        GameWindowControlsBridge::port.active = []() { return false; };
        GameWindowControlsBridge::smartCast.onBridgeDetached();
        const bool downgradedOnDetachCb = !SmartCast::g_useBridgeHooks && SmartCast::g_hook != nullptr && SmartCast::g_focusHook != nullptr;
        if (SmartCast::g_focusHook) { UnhookWindowsHookEx(SmartCast::g_focusHook); SmartCast::g_focusHook = nullptr; }
        if (SmartCast::g_hook) { UnhookWindowsHookEx(SmartCast::g_hook); SmartCast::g_hook = nullptr; }
        SmartCast::g_installed = false; SmartCast::g_useBridgeHooks = false; SmartCast::g_pending = false;
        GameWindowControlsBridge::smartCast = {};
        check(stayedFallbackBeforeAttach && upgradedOnAttachCb && downgradedOnDetachCb,
            "M-03 SmartCast requires Bridge::Active() before skipping fallback hooks, upgrades on onBridgeAttached, and re-installs fallback hooks on onBridgeDetached");

        // Now initialize directly with an already-active bridge and verify zero-hook operation.
        GameWindowControlsBridge::port.active = []() { return true; };
        GameWindowControlsBridge::port.hasRecentFrame = []() { return true; };
        const char* bridgeErr = SmartCast::Initialize(bridgeCfg);
        const bool zeroHooks = (bridgeErr == nullptr) && SmartCast::g_installed && SmartCast::g_useBridgeHooks &&
            SmartCast::g_hook == nullptr && SmartCast::g_focusHook == nullptr &&
            GameWindowControlsBridge::smartCast.onMessage != nullptr &&
            GameWindowControlsBridge::smartCast.onPostMessage != nullptr &&
            GameWindowControlsBridge::smartCast.onFocusLoss != nullptr &&
            GameWindowControlsBridge::smartCast.onFrame != nullptr;
        UINT m = WM_KEYDOWN; WPARAM wp = '1'; LPARAM lp = 1;
        const bool downSwallowed = GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp);
        const bool mappedDown = !downSwallowed && wp == VK_NUMPAD7 && SmartCast::g_remapped['1'] == 1;
        // CompleteRelease()'s synchronous ScopedSend must pass through BridgeMessage untouched.
        const uint64_t revBefore = SmartCast::g_inputRevision;
        SmartCast::g_releasingKey = '1'; SmartCast::g_releasingNative = VK_NUMPAD7;
        bool sendPassed = false;
        {
            SmartCastSyntheticInput::ScopedSend sendGuard(window, WM_KEYUP, VK_NUMPAD7, static_cast<LPARAM>(0xC0470001u));
            UINT sm = WM_KEYUP; WPARAM swp = VK_NUMPAD7; LPARAM slp = static_cast<LPARAM>(0xC0470001u);
            sendPassed = !GameWindowControlsBridge::smartCast.onMessage(window, sm, swp, slp) &&
                SmartCast::g_inputRevision == revBefore;
        }
        SmartCast::g_releasingKey = 0; SmartCast::g_releasingNative = 0;
        m = WM_KEYUP; wp = '1'; lp = static_cast<LPARAM>(0xC0000001u);
        const bool upSwallowed = GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp);
        const bool mappedUp = !upSwallowed && wp == VK_NUMPAD7 && !SmartCast::g_remapped['1'];
        // Skill press -> onPostMessage and onFrame complete targeting click pairs.
        auto drainClicks = [&]() -> int {
            MSG c{}; int n = 0;
            while (PeekMessageW(&c, window, WM_LBUTTONDOWN, WM_LBUTTONUP, PM_REMOVE)) ++n;
            return n;
        };
        drainClicks();
        m = WM_KEYDOWN; wp = 'Q'; lp = 1;
        GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp);
        const bool armedPost = SmartCast::g_pending;
        targeting = 1;
        GameWindowControlsBridge::smartCast.onPostMessage(window, WM_KEYDOWN);
        const bool completedOnPost = !SmartCast::g_pending && drainClicks() == 2;
        targeting = 0;
        m = WM_KEYDOWN; wp = 'Q'; lp = 1;
        GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp);
        const bool armedFrame = SmartCast::g_pending;
        targeting = 1;
        GameWindowControlsBridge::smartCast.onFrame();
        const bool completedOnFrame = !SmartCast::g_pending && drainClicks() == 2;
        targeting = 0;
        // Focus loss retires held mapping and release ticket completes via onMessage.
        m = WM_KEYDOWN; wp = '1'; lp = 1;
        GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp);
        testForeground = nullptr;
        GameWindowControlsBridge::smartCast.onFocusLoss(WM_ACTIVATEAPP, FALSE);
        const bool retiredOnFocus = !SmartCast::g_remapped['1'] && SmartCast::g_retired['1'].ticket != 0;
        MSG queued{};
        bool ticketConsumed = false;
        while (PeekMessageW(&queued, window, 0, 0, PM_REMOVE)) {
            UINT tm = queued.message; WPARAM tw = queued.wParam; LPARAM tl = queued.lParam;
            if (GameWindowControlsBridge::smartCast.onMessage(queued.hwnd, tm, tw, tl)) ticketConsumed = true;
        }
        const bool retiredCleared = ticketConsumed && SmartCast::g_retired['1'].ticket == 0;
        // #202-5: Bridge and fallback hooks are strictly mutually exclusive (no double-processing during transition).
        testForeground = window;
        MSG fbKey{}; fbKey.hwnd = window; fbKey.message = WM_KEYDOWN; fbKey.wParam = '1'; fbKey.lParam = 1; fbKey.time = testTick;
        SmartCast::Hook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&fbKey));
        SmartCast::g_pending = true;
        CWPSTRUCT fbFocus{}; fbFocus.hwnd = window; fbFocus.message = WM_ACTIVATEAPP; fbFocus.wParam = FALSE;
        SmartCast::FocusHook(HC_ACTION, 0, reinterpret_cast<LPARAM>(&fbFocus));
        const bool fallbackIgnoredInBridge = fbKey.wParam == '1' && !SmartCast::g_remapped['1'] && SmartCast::g_pending;
        SmartCast::g_pending = false;

        // Switch to fallback mode: bridge callbacks must be complete no-ops until upgraded.
        SmartCast::g_useBridgeHooks = false;
        m = WM_KEYDOWN; wp = '1'; lp = 1;
        const bool bridgeIgnoredKey = !GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp) &&
            wp == '1' && !SmartCast::g_remapped['1'];
        targeting = 1; SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick; SmartCast::g_pendingWnd = window;
        GameWindowControlsBridge::smartCast.onPostMessage(window, WM_KEYDOWN);
        GameWindowControlsBridge::smartCast.onFrame();
        GameWindowControlsBridge::smartCast.onFocusLoss(WM_ACTIVATEAPP, FALSE);
        const bool bridgeIgnoredAux = SmartCast::g_pending && drainClicks() == 0;
        SmartCast::g_pending = false;

        // Fallback Hook throttles CheckPending on WM_MOUSEMOVE within <8ms.
        SmartCast::g_pending = true; SmartCast::g_pendingSince = testTick;
        SmartCast::g_lastPendingCheckTick = testTick; SmartCast::g_pendingWnd = window;
        testTick += 2;
        MSG moveMsg{}; moveMsg.hwnd = window; moveMsg.message = WM_MOUSEMOVE; moveMsg.lParam = MAKELPARAM(50, 50);
        SmartCast::Hook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&moveMsg));
        const bool throttledMove = SmartCast::g_pending && drainClicks() == 0;
        testTick += 8;
        SmartCast::Hook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&moveMsg));
        const bool completedAfter8ms = !SmartCast::g_pending && drainClicks() == 2;
        targeting = 0;

        // BridgeTick immediately upgrades fallback hooks to bridge mode and unhooks both WH_GETMESSAGE and WH_CALLWNDPROC.
        SmartCast::g_hook = SetWindowsHookExW(WH_GETMESSAGE, SmartCast::Hook, nullptr, GetCurrentThreadId());
        SmartCast::g_focusHook = SetWindowsHookExW(WH_CALLWNDPROC, SmartCast::FocusHook, nullptr, GetCurrentThreadId());
        const bool installedFallbackHooks = SmartCast::g_hook != nullptr && SmartCast::g_focusHook != nullptr;
        GameWindowControlsBridge::port.active = []() { return true; };
        GameWindowControlsBridge::port.hasRecentFrame = []() { return false; };
        GameWindowControlsBridge::smartCast.onTick();
        const bool upgradedToBridge = SmartCast::g_useBridgeHooks && SmartCast::g_hook == nullptr && SmartCast::g_focusHook == nullptr;
        // Without a recent frame boundary, ArmCast arms a short pending timer and WM_MOUSEMOVE onPostMessage throttles at 8ms.
        targeting = 0; drainClicks();
        m = WM_KEYDOWN; wp = 'Q'; lp = 1;
        GameWindowControlsBridge::smartCast.onMessage(window, m, wp, lp);
        const bool noFrameTimerArmed = SmartCast::g_pending && SmartCast::g_pendingTimer != 0;
        SmartCast::g_lastPendingCheckTick = testTick;
        targeting = 1;
        testTick += 2;
        GameWindowControlsBridge::smartCast.onPostMessage(window, WM_MOUSEMOVE);
        const bool noFrameMoveThrottled = SmartCast::g_pending && drainClicks() == 0;
        testTick += 8;
        GameWindowControlsBridge::smartCast.onPostMessage(window, WM_MOUSEMOVE);
        const bool noFrameMoveCompleted = !SmartCast::g_pending && SmartCast::g_pendingTimer == 0 && drainClicks() == 2;
        targeting = 0;
        SmartCast::DisarmPendingTimer();
        if (SmartCast::g_focusHook) { UnhookWindowsHookEx(SmartCast::g_focusHook); SmartCast::g_focusHook = nullptr; }
        if (SmartCast::g_hook) { UnhookWindowsHookEx(SmartCast::g_hook); SmartCast::g_hook = nullptr; }
        GameWindowControlsBridge::port = {};

        SmartCast::g_installed = false; SmartCast::g_useBridgeHooks = false; SmartCast::g_pending = false;
        SmartCast::g_settings = SmartCastSettings{}; SmartCast::g_messageTime = SmartCast::DefaultMessageTime;
        GameWindowControlsBridge::smartCast = {}; GameWindowControlsBridge::owner.store(0, std::memory_order_release);
        testGame = nullptr;
        check(zeroHooks && mappedDown && sendPassed && mappedUp && armedPost && completedOnPost &&
              armedFrame && completedOnFrame && retiredOnFocus && retiredCleared &&
              fallbackIgnoredInBridge && bridgeIgnoredKey && bridgeIgnoredAux &&
              throttledMove && completedAfter8ms && installedFallbackHooks && upgradedToBridge &&
              noFrameTimerArmed && noFrameMoveThrottled && noFrameMoveCompleted,
            "M-03 SmartCast bridges via GameWindowControls with zero WH_GETMESSAGE/WH_CALLWNDPROC hooks, enforces bridge/fallback mutual exclusion, auto-upgrades on tick, arms short timer without frame hook, and throttles WM_MOUSEMOVE CheckPending");
    }
    DestroyWindow(window); VirtualFree(ui, 0, MEM_RELEASE); VirtualFree(game, 0, MEM_RELEASE);
    const auto originalGame=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(originalGame&&!SmartCast::g_installed&&SmartCast::g_marker,"native owner reservation survives both-off live settings without enabling launcher fallback");
    if(SmartCast::g_marker){CloseHandle(SmartCast::g_marker);SmartCast::g_marker=nullptr;}
    if(originalGame)FreeLibrary(originalGame);
    return failures == 0 ? 0 : 1;
}


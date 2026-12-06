#include <Windows.h>
#include <iostream>
#include <vector>
struct Posted {HWND window;UINT message;WPARAM key;};
static std::vector<Posted> posted;
static HWND foreground=nullptr;
BOOL WINAPI CapturePost(HWND window,UINT message,WPARAM key,LPARAM){posted.push_back({window,message,key});return TRUE;}
SHORT WINAPI ReleasedKeys(int){return 0;}
HWND WINAPI Foreground(){return foreground;}
#define PostMessageA CapturePost
#define GetAsyncKeyState ReleasedKeys
#define GetForegroundWindow Foreground
#include "../../dllloader/dllloader/UnitInfo.cpp"
#undef GetForegroundWindow
#undef GetAsyncKeyState
#undef PostMessageA
#include "../../dllloader/dllloader/SharedChatSettings.h"
extern "C" LONG WINAPI DetourTransactionBegin(){return NO_ERROR;}
extern "C" LONG WINAPI DetourTransactionCommit(){return NO_ERROR;}
extern "C" LONG WINAPI DetourTransactionAbort(){return NO_ERROR;}
extern "C" LONG WINAPI DetourUpdateThread(HANDLE){return NO_ERROR;}
extern "C" LONG WINAPI DetourAttach(PVOID*,PVOID){return NO_ERROR;}
int main(){
    using namespace UnitInfo;
    int failures=0;auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    const auto memory=static_cast<BYTE*>(VirtualAlloc(nullptr,0xBF0000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));if(!memory)return 2;
    g_game=reinterpret_cast<uintptr_t>(memory);
    WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"UnitChatOwnedFixture";
    RegisterClassW(&cls);
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"Fixture",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,cls.hInstance,nullptr);
    HWND other=CreateWindowExW(0,cls.lpszClassName,L"Other",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,cls.hInstance,nullptr);
    if(!window||!other)return 2;
    WfeSettings wfe;SharedChatSettings::Apply(nlohmann::json::parse(R"({"NativeSendToAll":false,"Bindings":[{"Backend":2,"enabled":true,"key":"Alt+E","text":"probe"}]})"),wfe,g_settings);
    check(ChatShortcut(WM_SYSKEYDOWN,'E',0,2)&&g_settings.chatText=="probe","test uses the current shared unit-info chat binding");
    auto reset=[&]{CancelChat();g_gameWnd=window;foreground=window;posted.clear();
        *reinterpret_cast<uintptr_t*>(memory+kGameUi)=reinterpret_cast<uintptr_t>(memory+0x1000);
        *reinterpret_cast<uintptr_t*>(memory+0x1000+0x3FC)=reinterpret_cast<uintptr_t>(memory+0x3000);
        *reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=0;*reinterpret_cast<uintptr_t*>(memory+kGameWar3)=2;*reinterpret_cast<DWORD*>(memory+kIsChatting)=0;};
    auto arm=[&]{return QueueChat(g_settings.chatText,CurrentChatContext());};
    reset();foreground=other;check(!arm()&&g_chat==ChatStage::Idle&&posted.empty(),"background game cannot arm a unit-info chat ticket");
    for(bool opened:{false,true}){
        reset();check(arm(),"foreground map can arm a chat ticket");
        if(opened){ChatTick(GetTickCount());*reinterpret_cast<DWORD*>(memory+kIsChatting)=1;*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;posted.clear();}
        foreground=other;ChatTick(GetTickCount());
        check(posted.empty()&&g_chat==ChatStage::Idle,"focus loss cancels both pre-open and pre-submit chat stages");
    }
    g_focusHook=SetWindowsHookExW(WH_CALLWNDPROC,FocusHook,nullptr,GetCurrentThreadId());
    check(g_focusHook!=nullptr,"sent-focus observer installs on the owning fixture thread");
    for(UINT message:{WM_KILLFOCUS,WM_ACTIVATEAPP,WM_ACTIVATE,WM_CANCELMODE}){
        reset();arm();ChatTick(GetTickCount());posted.clear();
        SendMessageW(window,message,0,0); // Real sent message, never removed from the queue.
        *reinterpret_cast<DWORD*>(memory+kIsChatting)=1;*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;ChatTick(GetTickCount());
        check(posted.empty()&&g_chat==ChatStage::Idle,"sent focus loss cancels a ticket even after focus returns before the next tick");
    }
    for(int changed=0;changed<3;++changed){
        reset();arm();ChatTick(GetTickCount());posted.clear();*reinterpret_cast<DWORD*>(memory+kIsChatting)=1;*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;
        if(changed==0)*reinterpret_cast<uintptr_t*>(memory+kGameUi)=3;
        if(changed==1)*reinterpret_cast<uintptr_t*>(memory+kGameWar3)=0;
        if(changed==2){g_gameWnd=other;foreground=other;}
        ChatTick(GetTickCount());check(posted.empty()&&g_chat==ChatStage::Idle,"map exit or replacement UI/window cannot inherit an old chat ticket");
    }
    reset();arm();ChatTick(GetTickCount());check(posted.size()==2&&g_chat==ChatStage::WaitChatOpen,"foreground chat opens once after modifiers release");
    posted.clear();*reinterpret_cast<DWORD*>(memory+kIsChatting)=1;*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;ChatTick(GetTickCount());
    check(posted.size()==7&&g_chat==ChatStage::Idle&&std::all_of(posted.begin(),posted.end(),[&](const auto& message){return message.window==window;}),"foreground chat submits the template once to its original game window");
    posted.clear();ChatTick(GetTickCount());check(posted.empty(),"completed chat ticket never resends");
    reset();arm();g_chatDeadline=GetTickCount()-1;ChatTick(GetTickCount());check(posted.empty()&&g_chat==ChatStage::Idle,"expired unit-info chat tickets cancel without opening chat");
    reset();*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;
    check(!arm()&&posted.empty(),"native-open chat with a stale zero global cannot arm a unit-info ticket");
    reset();arm();*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;ChatTick(GetTickCount());
    check(posted.empty()&&g_chat==ChatStage::Idle,"native chat opened during modifier release cancels without submitting the user's text");
    reset();arm();ChatTick(GetTickCount());posted.clear();*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;
    ChatTick(GetTickCount());check(posted.size()==7&&g_chat==ChatStage::Idle,"native chat opening completes our own ticket even when the global stays zero");
    reset();QueueChat(u8"中",CurrentChatContext());ChatTick(GetTickCount());posted.clear();*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;
    ChatTick(GetTickCount());check(posted.size()==3&&posted[0].message==WM_UNICHAR&&posted[0].key==0x4E2D&&g_chat==ChatStage::Idle,"non-ASCII Chinese chat characters use Unicode WM_UNICHAR instead of corrupted UTF-8 byte WM_CHAR");
    reset();*reinterpret_cast<uintptr_t*>(memory+0x3000+0x1E0)=reinterpret_cast<uintptr_t>(memory+0x4000);
    *reinterpret_cast<uintptr_t*>(memory+0x4000+0x1E4)=reinterpret_cast<uintptr_t>(memory+0x4200);
    QueueChat(u8"大法師 生命 650/650",CurrentChatContext());ChatTick(GetTickCount());posted.clear();*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;
    ChatTick(GetTickCount());
    check(posted.size()==2&&std::string(reinterpret_cast<const char*>(memory+0x4200))==u8"大法師 生命 650/650"&&g_chat==ChatStage::Idle,
        "direct chat CEditBox buffer receives intact UTF-8 Chinese text and submits with Return");
    std::string overlongUtf8;
    for(int idx=0;idx<45;++idx)overlongUtf8+=u8"法"; // 45 * 3 = 135 bytes (> 127)
    reset();*reinterpret_cast<uintptr_t*>(memory+0x3000+0x1E0)=reinterpret_cast<uintptr_t>(memory+0x4000);
    *reinterpret_cast<uintptr_t*>(memory+0x4000+0x1E4)=reinterpret_cast<uintptr_t>(memory+0x4200);
    std::memset(memory+0x4200,0xCC,256);
    QueueChat(overlongUtf8,CurrentChatContext());ChatTick(GetTickCount());posted.clear();*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;
    ChatTick(GetTickCount());
    std::string writtenBuf(reinterpret_cast<const char*>(memory+0x4200));
    check(writtenBuf.size()==126&&memory[0x4200+126]==0&&memory[0x4200+128]==0xCC&&writtenBuf.substr(123,3)==u8"法",
        "WriteDirectChatBuffer truncates >127-byte UTF-8 text cleanly on a 3-byte codepoint boundary without buffer overflow");
    *reinterpret_cast<uintptr_t*>(memory+0x3000+0x1E0)=0;
    reset();arm();ChatTick(GetTickCount());posted.clear();*reinterpret_cast<uintptr_t*>(memory+0x1000+0x3FC)=1;
    *reinterpret_cast<DWORD*>(memory+kIsChatting)=1;*reinterpret_cast<DWORD*>(memory+0x3000+0x1DC)=1;ChatTick(GetTickCount());
    check(posted.empty()&&g_chat==ChatStage::Idle,"unknown native frame can never authorize text submission");
    WNDCLASSA wrapClsA{};wrapClsA.lpfnWndProc=DefWindowProcA;wrapClsA.hInstance=GetModuleHandleA(nullptr);wrapClsA.lpszClassName="Black Warcraft III";
    WNDCLASSA childClsA=wrapClsA;childClsA.lpszClassName="Warcraft III";
    RegisterClassA(&wrapClsA);RegisterClassA(&childClsA);
    HWND wrapParent=CreateWindowExA(0,wrapClsA.lpszClassName,"Warcraft III",WS_OVERLAPPEDWINDOW,0,0,200,200,nullptr,nullptr,wrapClsA.hInstance,nullptr);
    HWND wrapChild=CreateWindowExA(0,childClsA.lpszClassName,"Warcraft III",WS_CHILD,0,0,200,200,wrapParent,nullptr,wrapClsA.hInstance,nullptr);
    HWND discovered=nullptr;FindGameWindow(wrapParent,reinterpret_cast<LPARAM>(&discovered));
    reset();g_gameWnd=wrapChild;foreground=wrapParent;
    check(discovered==wrapChild&&ChatFocused(CurrentChatContext()),"wrapped game child under Black Warcraft III is discovered and recognized as focused when its wrapper is foreground");
    Snapshot hugeSnap{};
    hugeSnap.life = 3.4e38f;
    hugeSnap.maxLife = std::numeric_limits<float>::infinity();
    hugeSnap.mana = std::numeric_limits<float>::quiet_NaN();
    hugeSnap.maxMana = 100.0f;
    const std::string hugeExpanded = ExpandChat("{life}/{maxlife} {mana}/{maxmana}", hugeSnap, "Boss", "P1");
    check(!hugeExpanded.empty() && hugeExpanded.find("0") != std::string::npos && hugeExpanded.find("nan") == std::string::npos,
        "Review fix: ExpandChat safely formats extreme RPG floats and non-finite values without sprintf_s buffer crash");
    DestroyWindow(wrapParent);UnregisterClassA(childClsA.lpszClassName,wrapClsA.hInstance);UnregisterClassA(wrapClsA.lpszClassName,wrapClsA.hInstance);
    UnhookWindowsHookEx(g_focusHook);g_focusHook=nullptr;DestroyWindow(window);DestroyWindow(other);VirtualFree(memory,0,MEM_RELEASE);
    return failures?1:0;
}


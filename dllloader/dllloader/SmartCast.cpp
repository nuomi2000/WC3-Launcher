// In-process smart cast for Game.dll 1.27.0.52240.
// Keys go through the game's own input path; when the game enters targeting mode
// (CGameUI+0x1BC != 0) a left click is delivered at the cursor.
// No control groups, no fixed delays, no global input injection.
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "SmartCastSettings.h"
#include "SmartCastSyntheticInput.h"
#include "AssistSourceRuntime.h"
#include "GameWindowControlsBridge.h"
#include "LoaderWinUtils.h"
#pragma comment(lib, "User32.lib")

namespace SmartCast {
namespace {
constexpr DWORD kGameWar3 = 0xBE4238, kGameUi = 0xBE6350, kIsChatting = 0xBDAA14, kKeyEventVtbl = 0x956550;
constexpr DWORD kTargetMode = 0x1BC;
constexpr DWORD kKeyDownEvent = 0x40060064, kCancelKey = 0x200;
constexpr DWORD kPendingMs = 250;
constexpr BYTE kSlotVk[6] = { VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD1, VK_NUMPAD2 };
constexpr BYTE kSlotScan[6] = { 0x47, 0x48, 0x4B, 0x4C, 0x4F, 0x50 };

SmartCastSettings g_settings;
uintptr_t g_game = 0;
HHOOK g_hook = nullptr;
HHOOK g_focusHook = nullptr;
HANDLE g_marker = nullptr;
bool g_installed = false;
bool g_useBridgeHooks = false;
bool g_pending = false;
DWORD g_pendingSince = 0;
DWORD g_lastPendingCheckTick = 0;
HWND g_pendingWnd = nullptr;
UINT_PTR g_pendingTimer = 0;
DWORD DefaultMessageTime() { return static_cast<DWORD>(GetMessageTime()); }
DWORD (*g_messageTime)() = DefaultMessageTime;
void DisarmPendingTimer() noexcept {
    if (g_pendingTimer) {
        KillTimer(nullptr, g_pendingTimer);
        g_pendingTimer = 0;
    }
}
void ClearPending() noexcept {
    g_pending = false;
    DisarmPendingTimer();
}
void CheckPending(bool throttled = false);
void CALLBACK PendingTimerProc(HWND, UINT, UINT_PTR timer, DWORD) {
    if (timer != g_pendingTimer) {
        KillTimer(nullptr, timer);
        return;
    }
    CheckPending(false);
    if (!g_pending) DisarmPendingTimer();
}
unsigned char g_remapped[256]{}; // original slot + 1; retained across rebinding
MSG g_mappingReleases[256]{};
unsigned char g_nativeOwners[6]{};
struct RetiredMapping {MSG release{};DWORD ticket=0;bool queued=false;};
RetiredMapping g_retired[256]{};
UINT g_releaseMessage=0;
DWORD g_releaseTicket=0;
unsigned g_releasingKey=0;
WPARAM g_releasingNative=0;
bool g_retryRetired=false;
uint64_t g_inputRevision=0;
DWORD g_reloadThread=0;
bool g_rebindBlocked[256]{};
DWORD g_blockedAt[256]{};
SHORT(WINAPI* g_reloadKey)(int)=GetAsyncKeyState;
bool g_chatOpenedByEnter = false;
bool g_nativeChatObserved = false;
bool g_enterHeld = false;
bool g_chatTransition = false;
DWORD g_chatChangedAt = 0;

DWORD ReadDword(uintptr_t address) {
    __try { return *reinterpret_cast<const DWORD*>(address); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
// Only inside a running match: CGameWar3 and CGameUI both exist. Menus/lobbies keep their normal keys.
uintptr_t GameUi() { return ReadDword(g_game + kGameWar3) ? ReadDword(g_game + kGameUi) : 0; }
int ChatState() {
    __try {
        const DWORD state = *reinterpret_cast<const DWORD*>(g_game + kIsChatting);
        return state <= 1 ? static_cast<int>(state) : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int ChatFrameState(){
    const auto ui=GameUi();const auto frame=ui?ReadDword(ui+0x3FC):0;
    if(!frame)return -2; // No native frame yet: retain the global/Enter checks.
    __try{return *reinterpret_cast<const uint32_t*>(frame+0x1DC)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int SyncChatFrame(){
    const auto state=ChatFrameState();
    if(state==1)g_nativeChatObserved=true;
    else if(state==0&&g_nativeChatObserved){g_nativeChatObserved=false;g_chatOpenedByEnter=false;}
    return state;
}
// Unknown globals remain blocked. Helpers may leave the global at zero while
// the native frame is open; retain Enter fallback until an observed close.
bool Chatting() {
    const auto frame=SyncChatFrame();
    return g_chatOpenedByEnter || ChatState() != 0 || frame==1 || frame==-1 ||
        (g_chatTransition && GetTickCount() - g_chatChangedAt < 120);
}
bool IsGameForeground(HWND wnd) {
    if (!wnd || !IsWindow(wnd) || IsIconic(wnd)) return false;
    const HWND foreground = GetForegroundWindow();
    DWORD pid = 0;
    if (!foreground || GetAncestor(wnd, GA_ROOT) != foreground) return false;
    GetWindowThreadProcessId(foreground, &pid);
    return pid == GetCurrentProcessId();
}
void ObserveChatKey(const MSG& msg, int vk, bool down) {
    if (vk == VK_RETURN && !down) { g_enterHeld = false; return; }
    if (!down || !IsGameForeground(msg.hwnd)) return;
    const bool repeat = (msg.lParam & (1 << 30)) != 0;
    if (vk == VK_RETURN) {
        if (g_enterHeld || repeat) return;
        g_enterHeld = true;
        if ((msg.lParam & (1 << 29)) || (GetKeyState(VK_MENU) & 0x8000)) return;
        g_chatOpenedByEnter = !(g_chatOpenedByEnter || ChatState() == 1 || SyncChatFrame() == 1);
    } else if (vk == VK_ESCAPE && !repeat) {
        g_chatOpenedByEnter = false;
    } else return;
    g_chatTransition = true;
    g_chatChangedAt = GetTickCount();
    g_pending = false;
}
bool Targeting() { const auto ui = GameUi(); return ui && ReadDword(ui + kTargetMode) != 0; }

// Same event ForceUICancel builds (Game.dll 0x1E0E80): synchronous key event 0x200 to CGameUI.
bool CancelTargeting() {
    const auto ui = GameUi();
    if (!ui) return false;
    __try {
        DWORD evt[8]{};
        evt[0] = static_cast<DWORD>(g_game + kKeyEventVtbl);
        evt[2] = kKeyDownEvent;
        evt[4] = kCancelKey;
        const auto vt = *reinterpret_cast<const uintptr_t*>(ui);
        using Dispatch = void(__fastcall*)(uintptr_t, uintptr_t, void*);
        reinterpret_cast<Dispatch>(*reinterpret_cast<const uintptr_t*>(vt + 0xC))(ui, 0, evt);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return !Targeting();
}

bool ModifiersDown() {
    return (GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000) ||
        (GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000);
}

void ClickAtCursor(HWND wnd) {
    if (!IsGameForeground(wnd) || Chatting()) return;
    POINT p{};
    if (!GetCursorPos(&p) || !ScreenToClient(wnd, &p)) return;
    RECT rc{}; GetClientRect(wnd, &rc);
    if (!PtInRect(&rc, p)) return;
    const LPARAM pos = MAKELPARAM(p.x, p.y);
    PostMessageA(wnd, WM_LBUTTONDOWN, MK_LBUTTON, pos);
    PostMessageA(wnd, WM_LBUTTONUP, 0, pos);
}

void ArmCast(HWND wnd) {
    if (!IsGameForeground(wnd) || Chatting()) return;
    // Switching from one targeting ability to another: cancel first so the click cannot land on the old one.
    if (Targeting() && !CancelTargeting()) return;
    g_pending = true;
    g_pendingSince = GetTickCount();
    g_lastPendingCheckTick = 0;
    g_pendingWnd = wnd;
    if (g_useBridgeHooks && !GameWindowControlsBridge::HasRecentFrame() && !g_pendingTimer) {
        g_pendingTimer = SetTimer(nullptr, 0, 10, PendingTimerProc);
    }
}

void CheckPending(bool throttled) {
    if (!g_pending) return;
    const DWORD now = GetTickCount();
    if (throttled && g_lastPendingCheckTick && static_cast<DWORD>(now - g_lastPendingCheckTick) < 8u) return;
    g_lastPendingCheckTick = now;
    if (!IsGameForeground(g_pendingWnd) || now - g_pendingSince > kPendingMs || Chatting()) {
        ClearPending(); return;
    }
    // Only a positive observation completes the cast; the key may not have been processed yet.
    if (Targeting()) { ClearPending(); ClickAtCursor(g_pendingWnd); }
}

bool OwnWindow(HWND window) { return LoaderWinUtils::IsCurrentProcessWindow(window, nullptr, true); }
void ReleaseNativeOwner(int key,const MSG& release){
    for(unsigned slot=0;slot<6;++slot)if(kSlotVk[slot]==release.wParam&&g_nativeOwners[slot]==key)g_nativeOwners[slot]=0;
}
RetiredMapping NewRetiredMapping(const MSG& release){
    if(!++g_releaseTicket)++g_releaseTicket;
    return {release,g_releaseTicket,false};
}
bool PostRetired(int key){
    auto& retired=g_retired[key];
    if(!g_releaseMessage)g_releaseMessage=RegisterWindowMessageW(L"War3Launcher.SmartCastRelease.v1");
    retired.queued=g_releaseMessage&&PostMessageW(retired.release.hwnd,g_releaseMessage,key,static_cast<LPARAM>(retired.ticket));
    return retired.queued;
}
bool RetireMapping(int key){
    const auto release=g_mappingReleases[key];
    if(OwnWindow(release.hwnd)){
        g_retired[key]=NewRetiredMapping(release);
        // A private ticket can be invalidated if a new press reaches the
        // queue first. A stale queued ticket can never release a newer press.
        if(!PostRetired(key)){g_retired[key]={};return false;}
    }else ReleaseNativeOwner(key,release);
    g_remapped[key]=0;g_mappingReleases[key]={};return true;
}
bool CompleteRelease(int key){
    const auto slot=g_remapped[key];const auto retired=g_retired[key];
    if(!slot&&!retired.ticket)return true;
    if(g_releasingKey){
        // The physical up may be the only one, including in another window.
        // Preserve an active mapping as a ticket before deferring it, so the
        // outer callback can retry it just like an already-retired release.
        if(slot){
            g_retired[key]=NewRetiredMapping(g_mappingReleases[key]);
            g_remapped[key]=0;g_mappingReleases[key]={};
        }
        g_retryRetired=true;return false;
    }
    const auto release=slot?g_mappingReleases[key]:retired.release;
    g_remapped[key]=0;g_mappingReleases[key]={};g_retired[key]={};
    if(!OwnWindow(release.hwnd)){ReleaseNativeOwner(key,release);return true;}
    // Only complete on the owning thread at a GetMessage boundary, never
    // from the focus callback. Detach ownership before entering the native
    // window; reentrant input for this slot cannot acquire it halfway through.
    bool delivered=false;
    {
        struct Guard{
            int key;unsigned char slot;MSG release;RetiredMapping retired;bool delivered=false;
            ~Guard(){g_releasingKey=0;g_releasingNative=0;if(!delivered){g_remapped[key]=slot;g_mappingReleases[key]=slot?release:MSG{};g_retired[key]=retired;}}
        } guard{key,slot,release,retired};
        g_releasingKey=key;g_releasingNative=release.wParam;
        SmartCastSyntheticInput::ScopedSend syntheticSend(release.hwnd, release.message, release.wParam, release.lParam);
        DWORD_PTR ignored=0;
        delivered=guard.delivered=SendMessageTimeoutW(release.hwnd,release.message,release.wParam,release.lParam,
            SMTO_BLOCK|SMTO_ABORTIFHUNG,100,&ignored)!=0;
    }
    if(delivered)ReleaseNativeOwner(key,release);
    if(g_retryRetired){
        g_retryRetired=false;
        // A nested message loop may have taken another ticket while the
        // native release was active. Retry it after unwinding, without
        // spinning on a persistent delivery failure of the current ticket.
        for(int next=1;next<256;++next)if((delivered||next!=key)&&g_retired[next].ticket&&!g_retired[next].queued)PostRetired(next);
    }
    return delivered;
}
bool CompleteBeforePress(int key,const MSG& next){
    const auto revision=g_inputRevision;const auto ui=GameUi();const auto foreground=GetForegroundWindow();
    return CompleteRelease(key)&&revision==g_inputRevision&&ui==GameUi()&&
        foreground==GetForegroundWindow()&&OwnWindow(next.hwnd);
}
void ObserveFocusLoss(UINT message, WPARAM param) {
    if ((message == WM_ACTIVATEAPP && !param) || (message == WM_ACTIVATE && LOWORD(param) == WA_INACTIVE) ||
        message == WM_KILLFOCUS || message == WM_CANCELMODE) {
        ClearPending();
        ++g_inputRevision;
        g_enterHeld = false; // key up may be swallowed; losing focus does not close chat.
        const auto now=GetTickCount();
        for(int key=1;key<256;++key)if(g_remapped[key]){
            g_rebindBlocked[key]=true;g_blockedAt[key]=now;
            RetireMapping(key);
        }
    }
}
// Activation/focus messages are usually sent, so WH_GETMESSAGE alone cannot observe them.
LRESULT CALLBACK FocusHook(int code, WPARAM w, LPARAM l) {
    if (!g_useBridgeHooks && code >= 0) {
        const auto* msg = reinterpret_cast<const CWPSTRUCT*>(l);
        ObserveFocusLoss(msg->message, msg->wParam);
    }
    return CallNextHookEx(g_focusHook, code, w, l);
}

bool ProcessMessage(MSG& msg, bool fromBridge) {
    if(g_releaseMessage&&msg.message==g_releaseMessage){
        const auto key=static_cast<UINT_PTR>(msg.wParam);
        if(key>0&&key<256&&g_retired[key].ticket&&g_retired[key].ticket==static_cast<DWORD>(msg.lParam)&&
            g_retired[key].release.hwnd==msg.hwnd){
            g_retired[key].queued=false;CompleteRelease(static_cast<int>(key));
        }
        msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
        return true;
    }
    const bool keyboard=msg.message==WM_KEYDOWN||msg.message==WM_KEYUP||msg.message==WM_SYSKEYDOWN||msg.message==WM_SYSKEYUP;
    // CompleteRelease() sends a synchronous native keyup via SendMessageTimeoutW wrapped in ScopedSend.
    // Under WH_GETMESSAGE that sent message bypassed Hook(); under the WndProc bridge let it pass straight through.
    if(fromBridge&&keyboard&&SmartCastSyntheticInput::IsActiveSend(msg.hwnd,msg.message,msg.wParam,msg.lParam)){
        return false;
    }
    if(keyboard){
        const int vk=static_cast<int>(msg.wParam)&0xFF;
        const bool down=msg.message==WM_KEYDOWN||msg.message==WM_SYSKEYDOWN;
        if(!down)g_rebindBlocked[vk]=false;
        if(g_releasingKey){
            ++g_inputRevision;
            if(down){
                const auto slot=g_settings.inventory?g_settings.SlotOf(vk):-1;
                if(static_cast<unsigned>(vk)==g_releasingKey||static_cast<WPARAM>(vk)==g_releasingNative||
                    (slot>=0&&kSlotVk[slot]==g_releasingNative)){
                    msg.message=WM_NULL;ClearPending();return true;
                }
            }else if(static_cast<unsigned>(vk)==g_releasingKey){
                msg.message=WM_NULL;ClearPending();return true;
            }else if(g_remapped[vk]||g_retired[vk].ticket){
                const auto release=g_remapped[vk]?g_mappingReleases[vk]:g_retired[vk].release;
                if(release.wParam==g_releasingNative){
                    CompleteRelease(vk);
                    msg.message=WM_NULL;ClearPending();return true;
                }
            }else if(static_cast<WPARAM>(vk)==g_releasingNative){
                msg.message=WM_NULL;ClearPending();return true;
            }
        }
        if(down&&!(msg.lParam&(LPARAM{1}<<30))){
            // A fresh down after an owned press proves that its release
            // was missed. Balance the old native key before claiming anew.
            if(g_remapped[vk]||g_retired[vk].ticket){
                if(!CompleteBeforePress(vk,msg)){
                    msg.message=WM_NULL;ClearPending();return true;
                }
                g_rebindBlocked[vk]=false;
            }else if(g_rebindBlocked[vk]&&static_cast<LONG>(msg.time-g_blockedAt[vk])>0){
                // Releases outside this thread have no queued keyup here.
                // A newer fresh press starts a new physical cycle; older
                // already-queued downs must remain blocked after a save.
                g_rebindBlocked[vk]=false;
            }
        }
    }
    const int physicalKey=static_cast<int>(msg.wParam)&0xFF;
    const bool mapped=keyboard&&(g_remapped[physicalKey]||g_retired[physicalKey].ticket);
    // A mapping already delivered a native key down. Retain its release
    // even if this save disables inventory or gives the key to WFE.
    if(!mapped&&WfeSourceRuntime::ReservesMessage(msg.hwnd,msg.message,msg.wParam,msg.lParam)){
        ClearPending();
        // Keep the physical event intact. The game-window source callback
        // executes it once and applies the saved EnforceHotkeys policy.
        return false;
    }
    const UINT m = msg.message;
    if ((m == WM_ACTIVATEAPP && !msg.wParam) || (m == WM_ACTIVATE && LOWORD(msg.wParam) == WA_INACTIVE) ||
        m == WM_KILLFOCUS || m == WM_CANCELMODE) {
        if (!fromBridge) ObserveFocusLoss(m, msg.wParam);
    } else if (m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYDOWN || m == WM_SYSKEYUP) {
        const int vk = static_cast<int>(msg.wParam) & 0xFF;
        const bool down = m == WM_KEYDOWN || m == WM_SYSKEYDOWN;
        ObserveChatKey(msg, vk, down);
        if(g_rebindBlocked[vk]){
            if(down&&(g_remapped[vk]||g_retired[vk].ticket)){msg.message=WM_NULL;ClearPending();return true;}
            return false;
        }
        if (!down && (g_remapped[vk]||g_retired[vk].ticket)) {
            const auto release=g_remapped[vk]?g_mappingReleases[vk]:g_retired[vk].release;
            if(release.hwnd!=msg.hwnd){
                // A real keyup may now belong to another window. Balance
                // the old target without retargeting that window's input.
                CompleteRelease(vk);
            }else{
                g_remapped[vk]=0;g_mappingReleases[vk]={};g_retired[vk]={};ReleaseNativeOwner(vk,release);
                msg.message=release.message;msg.wParam=release.wParam;msg.lParam=release.lParam;
                SmartCastSyntheticInput::MarkQueuedRewrite(msg.hwnd, msg.message, msg.wParam, msg.lParam);
            }
        } else if (down) {
            if(g_remapped[vk]&&!g_settings.inventory){
                msg.message=WM_NULL;ClearPending();
                return true;
            }
            const bool repeat = (msg.lParam & (1 << 30)) != 0;
            const bool usable = IsGameForeground(msg.hwnd) && !Chatting() && !ModifiersDown() && GameUi() != 0;
            const int slot = g_settings.inventory ? (g_remapped[vk]?static_cast<int>(g_remapped[vk])-1:g_settings.SlotOf(vk)) : -1;
            if (usable && slot >= 0) {
                const auto owner=g_nativeOwners[slot];
                if(owner&&owner!=vk){
                    // Rebinding can give the same native slot to a new
                    // physical key while the old key still owes a release.
                    g_rebindBlocked[owner]=true;g_blockedAt[owner]=GetTickCount();
                    if(!CompleteBeforePress(owner,msg)||Chatting()){
                        msg.message=WM_NULL;ClearPending();return true;
                    }
                }
                msg.wParam = kSlotVk[slot];
                msg.lParam = (msg.lParam & 0xFF00FFFF) | (kSlotScan[slot] << 16);
                SmartCastSyntheticInput::MarkQueuedRewrite(msg.hwnd, msg.message, msg.wParam, msg.lParam);
                if(!g_remapped[vk]){
                    g_mappingReleases[vk]=msg;
                    g_mappingReleases[vk].message=m==WM_SYSKEYDOWN?WM_SYSKEYUP:WM_KEYUP;
                    g_mappingReleases[vk].lParam=(msg.lParam&~LPARAM{0xFFFF})|LPARAM{1}|static_cast<LPARAM>(0xC0000000u);
                }
                g_remapped[vk] = static_cast<unsigned char>(slot+1);
                g_nativeOwners[slot]=static_cast<unsigned char>(vk);
                if (!repeat && g_settings.smartCast && g_settings.inventorySmartCast) ArmCast(msg.hwnd);
                else ClearPending();
            } else if (usable && !repeat && g_settings.smartCast && g_settings.IsCastKey(vk)) {
                ArmCast(msg.hwnd);
            } else if (!repeat) {
                ClearPending(); // any other key cancels a pending cast
            }
        }
    } else if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN) {
        ClearPending(); // user acted manually
    }
    return msg.message == WM_NULL;
}

LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l);
bool BridgeMessage(HWND window, UINT& message, WPARAM& wParam, LPARAM& lParam) {
    if (!g_installed || !g_useBridgeHooks) return false;
    MSG msg{};
    msg.hwnd = window;
    msg.message = message;
    msg.wParam = wParam;
    msg.lParam = lParam;
    msg.time = g_messageTime();
    if (ProcessMessage(msg, true)) return true;
    message = msg.message;
    wParam = msg.wParam;
    lParam = msg.lParam;
    return false;
}
void BridgePostMessage(HWND, UINT message) {
    if (g_installed && g_useBridgeHooks && g_pending) CheckPending(message == WM_MOUSEMOVE);
}
void BridgeFocusLoss(UINT message, WPARAM wParam) {
    if (g_installed && g_useBridgeHooks) ObserveFocusLoss(message, wParam);
}
void BridgeFrame() {
    if (g_installed && g_useBridgeHooks && g_pending) CheckPending(false);
}
void BridgeAttached() {
    if (!g_installed || g_useBridgeHooks) return;
    if ((!g_reloadThread || g_reloadThread == GetCurrentThreadId()) && GameWindowControlsBridge::Active()) {
        g_useBridgeHooks = true;
        if (g_focusHook) { UnhookWindowsHookEx(g_focusHook); g_focusHook = nullptr; }
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    }
}
void BridgeDetached() {
    if (!g_installed || !g_useBridgeHooks) return;
    if (g_reloadThread && g_reloadThread != GetCurrentThreadId()) return;
    DisarmPendingTimer();
    g_useBridgeHooks = false;
    const DWORD tid = g_reloadThread ? g_reloadThread : GetCurrentThreadId();
    if (!g_hook) g_hook = SetWindowsHookExW(WH_GETMESSAGE, Hook, nullptr, tid);
    if (!g_focusHook) g_focusHook = SetWindowsHookExW(WH_CALLWNDPROC, FocusHook, nullptr, tid);
}
void BridgeTick() {
    if (!g_installed) return;
    if (g_useBridgeHooks && !GameWindowControlsBridge::Active()) {
        BridgeDetached();
    } else {
        BridgeAttached();
    }
    if (g_pending) CheckPending(false);
    for (int key = 1; key < 256; ++key) {
        if (g_remapped[key]) {
            if (!IsGameForeground(g_mappingReleases[key].hwnd)) {
                ObserveFocusLoss(WM_ACTIVATEAPP, FALSE);
            }
            break;
        }
    }
}

LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l) {
    if (!g_useBridgeHooks && code == HC_ACTION && w == PM_REMOVE) {
        auto* msg = reinterpret_cast<MSG*>(l);
        const UINT m = msg->message;
        if (m == WM_MOUSEMOVE || m == WM_NCMOUSEMOVE || m == WM_SETCURSOR || m == WM_NCHITTEST || m == WM_INPUT) {
            if (g_pending) CheckPending(true);
            return CallNextHookEx(g_hook, code, w, l);
        }
        ProcessMessage(*msg, false);
        CheckPending(false);
    }
    return CallNextHookEx(g_hook, code, w, l);
}

bool ReadVersion(HMODULE module, DWORD& ms, DWORD& ls) {
    return LoaderWinUtils::ReadModuleVersionDword(module, ms, ls);
}
} // namespace

// Name the launcher checks to hand keys over to the in-game implementation.
std::wstring MarkerName(DWORD pid) { return L"Local\\War3LauncherInGameSmartCast_" + std::to_wstring(pid); }
bool ReserveDisabled(){
    const auto game=GetModuleHandleW(L"Game.dll");DWORD ms=0,ls=0;
    if(!game||!ReadVersion(game,ms,ls)||ms!=MAKELONG(27,1)||ls!=MAKELONG(52240,0))return false;
    if(!g_marker)g_marker=CreateEventW(nullptr,TRUE,FALSE,MarkerName(GetCurrentProcessId()).c_str());
    if(g_marker)g_reloadThread=GetCurrentThreadId();
    return g_marker!=nullptr;
}

void BlockHeldKeys(const SmartCastSettings& next,const SmartCastSettings& old){
    const auto now=GetTickCount();
    for(int key=1;key<256;++key)if(
        (next.inventory?next.SlotOf(key):-1)!=(old.inventory?old.SlotOf(key):-1)||
        (next.smartCast&&next.IsCastKey(key))!=(old.smartCast&&old.IsCastKey(key))){
        g_rebindBlocked[key]=g_remapped[key]||g_retired[key].ticket||(g_reloadKey(key)&0x8000)!=0;
        if(g_rebindBlocked[key])g_blockedAt[key]=now;
    }
}
const char* Reload(const SmartCastSettings& settings){
    if(g_reloadThread&&g_reloadThread!=GetCurrentThreadId())return "Inventory input is not ready on this thread";
    // Keep both-off startup free of hooks; the first live enable installs the
    // same checked input route used by cold startup, on the owning UI thread.
    if(!g_installed)return Initialize(settings);
    auto next=settings;
    BlockHeldKeys(next,g_settings);
    using std::swap;swap(g_settings,next);++g_inputRevision;ClearPending();return nullptr;
}
const char* Initialize(const SmartCastSettings& settings) {
    if(g_reloadThread&&g_reloadThread!=GetCurrentThreadId())return "Inventory input is not ready on this thread";
    if (g_installed) return nullptr;
    if (!settings.inventory && !settings.smartCast) return nullptr;
    const HMODULE game = GetModuleHandleW(L"Game.dll");
    DWORD ms = 0, ls = 0;
    if (!game || !ReadVersion(game, ms, ls) || ms != MAKELONG(27, 1) || ls != MAKELONG(52240, 0))
        return "In-game smart cast requires Game.dll 1.27.0.52240; launcher fallback stays active";
    const DWORD currentTid = GetCurrentThreadId();
    g_settings = settings;
    g_game = reinterpret_cast<uintptr_t>(game);
    GameWindowControlsBridge::smartCast = { BridgeMessage, BridgePostMessage, BridgeFocusLoss, BridgeFrame, BridgeTick, BridgeAttached, BridgeDetached };
    const bool useBridge = GameWindowControlsBridge::Active();
    if (!useBridge) {
        g_hook = SetWindowsHookExW(WH_GETMESSAGE, Hook, nullptr, currentTid);
        if (!g_hook) { GameWindowControlsBridge::smartCast = {}; return "In-game smart cast message hook failed"; }
        g_focusHook = SetWindowsHookExW(WH_CALLWNDPROC, FocusHook, nullptr, currentTid);
        if (!g_focusHook) {
            UnhookWindowsHookEx(g_hook); g_hook = nullptr;
            GameWindowControlsBridge::smartCast = {};
            return "In-game smart cast focus hook failed; launcher fallback stays active";
        }
    }
    if(!g_marker)g_marker = CreateEventW(nullptr, TRUE, FALSE, MarkerName(GetCurrentProcessId()).c_str());
    if (!g_marker) {
        GameWindowControlsBridge::smartCast = {};
        if (g_focusHook) { UnhookWindowsHookEx(g_focusHook); g_focusHook = nullptr; }
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
        return "In-game smart cast marker failed; launcher fallback stays active";
    }
    g_useBridgeHooks = useBridge;
    BlockHeldKeys(g_settings,SmartCastSettings{});
    g_reloadThread=currentTid;g_installed = true;
    return nullptr;
}
} // namespace SmartCast


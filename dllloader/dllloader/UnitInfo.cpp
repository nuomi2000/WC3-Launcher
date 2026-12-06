// Built-in unit info overlay (replacement for the VMProtect-packed Mods\ShowUnitInfo.dll).
// Owner resources are shown regardless of alliance or other human players. No pause-limit removal or chat cooldown bypass.
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <tuple>
#include "UnitInfoSettings.h"
#include "UnitInfoPresentation.h"
#include "GameChatState.h"
#include "GameWindowControlsBridge.h"
#include "SmartCastSyntheticInput.h"
#include "WarcraftTextInput.h"
#include "LoaderDetourUtils.h"
#include "LoaderWinUtils.h"
#include "CodePatchThreads.h"
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")
#if !defined(_M_IX86)
#error Unit info supports Win32 only.
#endif
extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace UnitInfo {
namespace {
constexpr DWORD kGameUi = 0xBE6350, kGameWar3 = 0xBE4238, kIsChatting = 0xBDAA14;
constexpr DWORD kNodeLookup = 0x37350, kTypeName = 0x326BA0, kUnitState = 0x669B40;
constexpr DWORD kPosFinish = 0x3B720, kHeroLevel = 0x667A20, kUnitLevel = 0x667100;
constexpr DWORD kOwner = 0x668890, kPlayerName = 0x24A890, kIntValue = 0x39860, kObserverFlag = 0x30E9A0, kGetGameState = 0x1C3200;
constexpr DWORD kNativeTip = 0xBE6524, kTipVtable = 0x9949A0, kTipLayout = 0x3ADAE0, kTextSetText = 0xC1020, kHeroDescription = 0x3B9000;
constexpr BYTE kTipLayoutPrefix[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x56, 0x8B, 0xF1 };
constexpr BYTE kTextSetPrefix[] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x9C, 0, 0, 0 };
constexpr DWORD kMinImage = 0xBF0000;
constexpr UINT_PTR kTickMs = 50;

UnitInfoSettings g_settings;
uintptr_t g_game = 0;
bool g_installed = false;
DWORD g_reloadThread=0;
HHOOK g_hook = nullptr;
HHOOK g_focusHook = nullptr;
UINT_PTR g_timer = 0;
bool g_useBridgeHooks = false;
bool g_ownFocusHook = false;
HWND g_gameWnd = nullptr, g_overlay = nullptr;
WNDPROC g_gameProc = nullptr;
bool g_windowUnicode = false;
DWORD g_lastTick = 0;
DWORD g_lastTipTick = 0;
HFONT g_font = nullptr;
int g_fontPixels = 0;
HDC g_surface = nullptr;
HBITMAP g_bitmap = nullptr;
HGDIOBJ g_oldBitmap = nullptr;
DWORD* g_pixels = nullptr;
SIZE g_surfaceSize{};
HRGN g_shape = nullptr;
std::vector<BYTE> g_clipMask;
PanelLayout g_layout;

std::vector<Row> g_rows;
std::wstring g_renderedKey;

// Plain data gathered under SEH (no C++ objects with destructors allowed there).
struct Snapshot {
    bool valid;
    uintptr_t unit;
    const char* name;
    int level;
    bool hero;
    float life, maxLife, mana, maxMana, x, y;
    DWORD typeId, handle, userData;
    const char* owner;
    unsigned ownerSlot;
    bool resources;
    int gold, lumber, food, foodCap;
};

#include "UnitInfoMemory.h"
} // namespace

// Exposed for tests: builds coloured rows from a snapshot.
std::vector<Row> BuildRows(const Snapshot& s, const std::wstring& name, const std::wstring& owner) {
    const COLORREF white = RGB(240, 243, 247);
    std::vector<Row> rows;
    if (!owner.empty()) rows.push_back({ GameText(owner, white) });
    auto title = GameText(name.empty() ? L"未命名單位" : name, white);
    if (g_settings.style == 1) title.push_back({ L"   Lv." + Int(s.level), Rgb(g_settings.level) });
    rows.push_back({ std::move(title) });
    if (s.resources) rows.push_back({ {
        { L"金 " + Int(s.gold), Rgb(g_settings.gold) },
        { L"   木 " + Int(s.lumber), Rgb(g_settings.lumber) },
        { L"   人口 " + Int(s.food) + L"/" + Int(s.foodCap), Rgb(g_settings.food) }
    }, true });
    if (g_settings.style != 1) rows.push_back({ { { L"等級  " + Int(s.level), Rgb(g_settings.level) } }, !s.resources });
    const auto pair = [&](double a, double b) { return FormatValue(a, g_settings.style) + L" / " + FormatValue(b, g_settings.style); };
    rows.push_back({ { { L"生命  " + pair(s.life, s.maxLife), Rgb(g_settings.life) } },
        g_settings.style == 1 && !s.resources, g_settings.showBars, Ratio(s.life, s.maxLife), Rgb(g_settings.life) });
    if (s.maxMana > 0) rows.push_back({ { { L"魔法  " + pair(s.mana, s.maxMana), Rgb(g_settings.mana) } },
        false, g_settings.showBars, Ratio(s.mana, s.maxMana), Rgb(g_settings.mana) });
    if (g_settings.debug || g_settings.style == 2) {
        const char id[5] = { char(s.typeId >> 24), char(s.typeId >> 16), char(s.typeId >> 8), char(s.typeId), 0 };
        wchar_t rawcode[16]{};
        // Invalid/non-printable rawcodes are represented by the numeric id only.
        bool printable = true;
        for (int i = 0; i < 4; ++i) if (id[i] < 32 || id[i] > 126) printable = false;
        if (printable) swprintf_s(rawcode, L"'%hs'  ", id);
        const auto add = [&](const std::wstring& text, bool separator = false) {
            rows.push_back({ { { text, Rgb(g_settings.debugColor) } }, separator });
        };
        add(L"類型 ID  " + std::wstring(rawcode) + Int(s.typeId) + L"  " + Hex(s.typeId), true);
        add(L"Handle  " + Int(s.handle) + L"  " + Hex(s.handle));
        add(L"記憶體  " + Hex(static_cast<DWORD>(s.unit)));
        add(L"座標  " + FormatValue(s.x, 2) + L", " + FormatValue(s.y, 2));
        add(L"自訂值  " + Int(s.userData));
    }
    return rows;
}

// Exposed for tests: expands {placeholders} in the chat template (UTF-8 in, UTF-8 out).
std::string ExpandChat(const std::string& tpl, const Snapshot& s, const std::string& name, const std::string& owner) {
    auto num = [](double v) {
        if (!std::isfinite(v)) return std::string("0");
        char b[48]{};
        if (std::abs(v) >= 1e15) _snprintf_s(b, sizeof(b), _TRUNCATE, "%.3e", v);
        else _snprintf_s(b, sizeof(b), _TRUNCATE, "%.0f", v);
        return std::string(b);
    };
    const std::pair<const char*, std::string> keys[] = {
        { "{name}", name }, { "{owner}", owner }, { "{level}", std::to_string(s.level) },
        { "{life}", num(s.life) }, { "{maxlife}", num(s.maxLife) }, { "{mana}", num(s.mana) }, { "{maxmana}", num(s.maxMana) },
        { "{gold}", s.resources ? std::to_string(s.gold) : "?" }, { "{lumber}", s.resources ? std::to_string(s.lumber) : "?" },
        { "{food}", s.resources ? std::to_string(s.food) : "?" }, { "{foodcap}", s.resources ? std::to_string(s.foodCap) : "?" },
    };
    std::string out;
    for (size_t i = 0; i < tpl.size();) {
        bool hit = false;
        for (const auto& k : keys) {
            const size_t n = std::strlen(k.first);
            if (tpl.compare(i, n, k.first) == 0) { out += k.second; i += n; hit = true; break; }
        }
        if (!hit) out += tpl[i++];
    }
    for (auto& c : out) if (c == '\r' || c == '\n') c = ' ';
    if (out.size() > 250) out.resize(LoaderWinUtils::ClampUtf8Len(out.data(), out.size(), 250));
    return out;
}

namespace {
using TipLayoutFn = void(__fastcall*)(uintptr_t, uintptr_t);
using TextSetFn = void(__fastcall*)(uintptr_t, uintptr_t, const char*);
void* g_originalTipLayout = nullptr;
TextSetFn g_setTipText = nullptr;
bool(*g_gatherTipUnit)(Snapshot&, uintptr_t) = GatherUnit;

struct NativeTipHeader {
    uintptr_t frame = 0, unit = 0, callback = 0;
    DWORD enabled = 0, visible = 0, descriptionVisible = 0;
};
unsigned g_nativeTextCopies = 0;
auto NativeStatsKey(const Snapshot& s) {
    const bool details=g_settings.debug||g_settings.style==2;
    const auto q=[](float v){return std::isfinite(v)?static_cast<long long>(std::llround(v)):0LL;};
    return std::make_tuple(g_settings.style,g_settings.level,g_settings.life,g_settings.mana,
        g_settings.gold,g_settings.lumber,g_settings.food,g_settings.debugColor,details,
        s.level,q(s.life),q(s.maxLife),q(s.mana),q(s.maxMana),s.resources,
        s.resources?s.gold:0,s.resources?s.lumber:0,s.resources?s.food:0,s.resources?s.foodCap:0,
        details?s.unit:uintptr_t{},details?s.typeId:DWORD{},details?s.handle:DWORD{},
        details?s.userData:DWORD{},details?q(s.x):0LL,details?q(s.y):0LL);
}
struct NativeTipCache {
    uintptr_t tip = 0, frame = 0, unit = 0;
    DWORD originalVisible = 0;
    std::string original, rendered;
    bool statsReady=false;
    decltype(NativeStatsKey(Snapshot{})) statsKey{};
    std::string stats;
    void Reset(uintptr_t t = 0, uintptr_t f = 0, uintptr_t u = 0, DWORD vis = 0, const char* orig = "") {
        tip = t; frame = f; unit = u; originalVisible = vis;
        original.assign(orig ? orig : ""); rendered.clear();
        statsReady = false; statsKey = {}; stats.clear();
    }
} g_nativeCache;

// The global points to CUnitTip, not the command/item tooltip. +0x124 is
// its retained unit, +0x130 its description CTextFrame and +0x13C its flag.
// Do not retain/dereference a unit from the previous frame or hover target.
bool ReadNativeTipHeader(uintptr_t tip, NativeTipHeader& header, bool visibleOnly = false) {
    __try {
        if (!g_game || !tip || Read<uintptr_t>(g_game + kNativeTip) != tip ||
            Read<uintptr_t>(tip) != g_game + kTipVtable ||
            (visibleOnly && (!Read<DWORD>(tip + 0x90) || !Read<DWORD>(tip + 0x94)))) return false;
        header.frame = Read<uintptr_t>(tip + 0x130);
        header.unit = Read<uintptr_t>(tip + 0x124);
        header.callback = Read<uintptr_t>(tip + 0x14C);
        header.enabled = Read<DWORD>(tip + 0x90);
        header.visible = Read<DWORD>(tip + 0x94);
        header.descriptionVisible = Read<DWORD>(tip + 0x13C);
        return header.frame != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ReadNativeText(uintptr_t frame, char* out, size_t cap) {
    ++g_nativeTextCopies;
    __try {
        const auto text = Read<const char*>(frame + 0x9C);
        out[0] = 0;
        if (!text) return true;
        for (size_t i = 0; i < cap; ++i) {
            out[i] = text[i];
            if (!text[i]) return true;
        }
        return false; // Never truncate an original description while saving it.
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool CurrentNativeTipHeader(uintptr_t tip,const NativeTipHeader& header) {
    __try {
        return g_game&&tip&&Read<uintptr_t>(g_game+kNativeTip)==tip&&Read<uintptr_t>(tip)==g_game+kTipVtable&&
            Read<uintptr_t>(tip+0x130)==header.frame&&Read<uintptr_t>(tip+0x124)==header.unit&&
            Read<uintptr_t>(tip+0x14C)==header.callback&&Read<DWORD>(tip+0x13C)==header.descriptionVisible&&
            Read<DWORD>(tip+0x90)==header.enabled&&Read<DWORD>(tip+0x94)==header.visible;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool NativeTextEquals(uintptr_t frame,const char* text){
    __try{const auto current=Read<const char*>(frame+0x9C);return current?std::strcmp(current,text)==0:!text[0];}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool WriteNativeTip(uintptr_t tip,const NativeTipHeader& header,const char* expectedText,const char* text,DWORD visible) {
    __try {
        if(!CurrentNativeTipHeader(tip,header)||!NativeTextEquals(header.frame,expectedText))return false;
        g_setTipText(header.frame, 0, text); // SetText owns a copy; invalidates text metrics.
        // Setting text may synchronously switch the hovered unit or destroy
        // its description frame. Never apply the previous frame's visibility.
        if(!CurrentNativeTipHeader(tip,header)||!NativeTextEquals(header.frame,text))return false;
        *reinterpret_cast<DWORD*>(tip + 0x13C) = visible;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::string Utf8(const std::wstring& text) { return LoaderWinUtils::WideToUtf8(text); }

std::string NativeStats(const Snapshot& s) {
    // Player/unit names remain in their original native text frames. In the
    // abbreviated layout level usually shares the title, so supply it here.
    auto rows = BuildRows(s, L"", L"");
    rows.erase(rows.begin());
    if (g_settings.style == 1) rows.insert(rows.begin() + (s.resources ? 1 : 0),
        Row{ { { L"等級  " + Int(s.level), Rgb(g_settings.level) } } });
    std::string text;
    for (const auto& row : rows) {
        if (!text.empty()) text += "|n";
        for (const auto& part : row.segments) {
            char color[16]{};
            sprintf_s(color, "|cff%02X%02X%02X", GetRValue(part.color), GetGValue(part.color), GetBValue(part.color));
            text += color;
            for (char ch : Utf8(part.text)) { text += ch; if (ch == '|') text += '|'; }
            text += "|r";
        }
    }
    return text;
}

bool PrepareNativeTip(uintptr_t tip,bool visibleOnly=false) {
    NativeTipHeader header{};
    if (!ReadNativeTipHeader(tip, header, visibleOnly)) return false;
    // M-04: Compare rendered text in-place before allocating/copying any 8KB text buffer.
    const bool ownText = g_nativeCache.tip == tip && g_nativeCache.frame == header.frame &&
        !g_nativeCache.rendered.empty() && NativeTextEquals(header.frame, g_nativeCache.rendered.c_str());
    static thread_local char rawBuf[8192];
    static thread_local std::string priorText;
    const char* expectedText = nullptr;
    if (!ownText) {
        if (!ReadNativeText(header.frame, rawBuf, sizeof(rawBuf))) return false;
        g_nativeCache.Reset(tip, header.frame, header.unit, header.descriptionVisible, rawBuf);
        expectedText = g_nativeCache.original.c_str();
    } else if (g_nativeCache.unit != header.unit || !header.descriptionVisible) {
        // A new target may clear the flag without rewriting the old text.
        // In that case the injected text must not become its original hint.
        priorText = std::move(g_nativeCache.rendered);
        g_nativeCache.Reset(tip, header.frame, header.unit, 0, "");
        expectedText = priorText.c_str();
    } else {
        expectedText = g_nativeCache.rendered.c_str();
    }
    Snapshot snapshot{};
    if (!g_gatherTipUnit(snapshot, header.unit)) {
        const bool changed=ownText&&WriteNativeTip(tip,header,expectedText,g_nativeCache.original.c_str(),g_nativeCache.originalVisible);
        g_nativeCache.Reset();
        return changed;
    }
    if(!CurrentNativeTipHeader(tip,header)||!NativeTextEquals(header.frame,expectedText)){g_nativeCache.Reset();return false;}
    // Gather fresh data and check frame ownership on every update. Cache only
    // formatting inputs; never cache a dereferenced game object or its names.
    const auto key=NativeStatsKey(snapshot);
    if(ownText&&g_nativeCache.unit==header.unit&&g_nativeCache.statsReady&&g_nativeCache.statsKey==key&&header.descriptionVisible)return false;
    if(!g_nativeCache.statsReady||g_nativeCache.statsKey!=key){
        g_nativeCache.stats=NativeStats(snapshot);g_nativeCache.statsKey=key;g_nativeCache.statsReady=true;
    }
    static thread_local std::string text; text.clear();
    // The normal hero description is only its level, which NativeStats already
    // renders in the configured colour. Keep all other native hints intact.
    if (g_nativeCache.originalVisible && !g_nativeCache.original.empty() && header.callback != g_game + kHeroDescription) {
        text.append(g_nativeCache.original);
        text.append("|n", 2);
    }
    text.append(g_nativeCache.stats);
    const bool changed=text!=expectedText||!header.descriptionVisible;
    if (changed) {
        if (!WriteNativeTip(tip,header,expectedText,text.c_str(),1)) { g_nativeCache.Reset(); return false; }
    }
    g_nativeCache.rendered.swap(text);
    return changed;
}

bool RefreshNativeTip(uintptr_t tip,bool visibleOnly=false) {
    static thread_local bool preparing = false;
    if (g_settings.position == 2 && !preparing) {
        preparing = true;
        bool changed=false;
        try { changed=PrepareNativeTip(tip,visibleOnly); }
        catch (...) { OutputDebugStringA("SodaFat unit name frame: refresh skipped\n"); }
        preparing = false;
        return changed;
    }
    return false;
}
thread_local unsigned g_callbacks=0;
struct CallbackGuard{CallbackGuard(){++g_callbacks;}~CallbackGuard(){--g_callbacks;}};
void __fastcall NativeLayoutHook(uintptr_t tip, uintptr_t unused) {
    CallbackGuard callback;
    RefreshNativeTip(tip);
    // Let Warcraft measure all three rows and resize/anchor its own backdrop.
    // This also forwards unrelated/stale frames through the original method.
    reinterpret_cast<TipLayoutFn>(g_originalTipLayout)(tip, unused);
}

bool NativeInstructionsMatch(uintptr_t base) {
    __try {
        return std::memcmp(reinterpret_cast<void*>(base + kTipLayout), kTipLayoutPrefix, sizeof(kTipLayoutPrefix)) == 0 &&
            std::memcmp(reinterpret_cast<void*>(base + kTextSetText), kTextSetPrefix, sizeof(kTextSetPrefix)) == 0 &&
            Read<uintptr_t>(base + kTipVtable + 0x6C) == base + 0x3BC9F0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool InstallNativeAt(void* target) {
    if (!target) return false;
    g_originalTipLayout = target;
    if (LoaderDetourUtils::AttachOne(g_originalTipLayout, reinterpret_cast<void*>(NativeLayoutHook)) != NO_ERROR) {
        g_originalTipLayout = nullptr;
        return false;
    }
    return true;
}

void UpdateNativeTip() {
    uintptr_t tip = 0;
    __try { tip = Read<uintptr_t>(g_game + kNativeTip); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    // Normal heroes update through the game's description callback. Units
    // without that callback still need resource/HP updates while hovered.
    if (RefreshNativeTip(tip,true) && g_originalTipLayout) {
        __try { reinterpret_cast<TipLayoutFn>(g_originalTipLayout)(tip,0); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

void CopyRaw(const char* p, char* out, size_t cap) {
    out[0] = 0;
    if (!p) return;
    __try {
        size_t i = 0;
        for (; p[i] && i + 1 < cap; ++i) out[i] = p[i];
        out[i] = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
}
std::string SafeCopy(const char* p) { char buf[201]; CopyRaw(p, buf, sizeof(buf)); return buf; }

// ---------------- chat (Alt+E) ----------------
enum class ChatStage { Idle, WaitAltRelease, WaitChatOpen, WaitTextDrain };
ChatStage g_chat = ChatStage::Idle;
std::string g_chatText;
DWORD g_chatDeadline = 0;
struct ChatContext { HWND window=nullptr;uintptr_t ui=0,game=0,frame=0; }g_chatContext;
ChatContext CurrentChatContext(){
    const auto chat=GameChatState::Query(g_game);
    __try {return {g_gameWnd,chat.ui,g_game?Read<uintptr_t>(g_game+kGameWar3):0,chat.chat};}
    __except(EXCEPTION_EXECUTE_HANDLER){return {};}
}
bool GameForeground(HWND window) {
    if (!window || !IsWindow(window)) return false;
    const HWND root = GetAncestor(window, GA_ROOT);
    if (IsIconic(window) || (root && IsIconic(root))) return false;
    const HWND fg = GetForegroundWindow();
    const HWND fgRoot = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    return fg == window || fg == root || (fgRoot && (fgRoot == window || fgRoot == root));
}
bool ChatFocused(const ChatContext& context){
    DWORD pid=0;
    if(!context.window||!context.ui||!context.game||!IsWindow(context.window)||IsIconic(context.window)||
        !GetWindowThreadProcessId(context.window,&pid)||pid!=GetCurrentProcessId()||
        !GameForeground(context.window))return false;
    const auto current=CurrentChatContext();
    return context.window==current.window&&context.ui==current.ui&&context.game==current.game&&context.frame==current.frame;
}
LRESULT CALLBACK FocusHook(int code,WPARAM w,LPARAM l);
void CancelChat(){
    g_chat=ChatStage::Idle;g_chatText.clear();g_chatContext={};g_chatDeadline=0;
    if(g_ownFocusHook&&g_focusHook){UnhookWindowsHookEx(g_focusHook);g_focusHook=nullptr;g_ownFocusHook=false;}
}
bool QueueChat(std::string text,const ChatContext& context){
    if(g_chat!=ChatStage::Idle||text.empty()||!ChatFocused(context)||!GameChatState::Query(g_game).Closed())return false;
    g_chatText=std::move(text);g_chatContext=context;g_chat=ChatStage::WaitAltRelease;g_chatDeadline=GetTickCount()+3000;
    // Install WH_CALLWNDPROC only during an active chat sequence when the shared
    // GameWindowControls WndProc bridge is not forwarding sent focus messages.
    if(!g_useBridgeHooks&&!g_focusHook&&g_installed){
        g_focusHook=SetWindowsHookExW(WH_CALLWNDPROC,FocusHook,nullptr,GetCurrentThreadId());
        g_ownFocusHook=g_focusHook!=nullptr;
    }
    return true;
}
void ObserveChatFocus(HWND window,UINT message,WPARAM w){
    const HWND root = g_chatContext.window ? GetAncestor(g_chatContext.window, GA_ROOT) : nullptr;
    if((window==g_chatContext.window||(root&&window==root))&&
        ((message==WM_ACTIVATEAPP&&!w)||(message==WM_ACTIVATE&&LOWORD(w)==WA_INACTIVE)||
        message==WM_KILLFOCUS||message==WM_CANCELMODE||message==WM_DESTROY||message==WM_NCDESTROY))CancelChat();
}
LRESULT CALLBACK FocusHook(int code,WPARAM w,LPARAM l){
    CallbackGuard callback;
    if(code==HC_ACTION){const auto* message=reinterpret_cast<const CWPSTRUCT*>(l);ObserveChatFocus(message->hwnd,message->message,message->wParam);}
    return CallNextHookEx(g_focusHook,code,w,l);
}

bool Chatting() { return !GameChatState::Query(g_game).Closed(); }
void PostKey(UINT vk, UINT scan) {
    PostMessageA(g_gameWnd, WM_KEYDOWN, vk, 1 | (scan << 16));
    PostMessageA(g_gameWnd, WM_KEYUP, vk, 1 | (scan << 16) | 0xC0000000);
}
bool WriteDirectChatBuffer(const std::string& utf8Text) {
    if (!g_game || utf8Text.empty()) return false;
    std::array<char, 128> bytes{};
    const size_t length = LoaderWinUtils::ClampUtf8Len(utf8Text.data(), utf8Text.size(), bytes.size() - 1);
    if (length == 0) return false;
    const auto ui = WfeSource::Memory::FastValue<uintptr_t>(WfeSource::Memory::Add(g_game, kGameUi));
    const auto chatFrame = WfeSource::Memory::FastValue<uintptr_t>(WfeSource::Memory::Add(ui, 0x3FC));
    const auto edit = WfeSource::Memory::FastValue<uintptr_t>(WfeSource::Memory::Add(chatFrame, 0x1E0));
    const auto buffer = WfeSource::Memory::FastValue<uintptr_t>(WfeSource::Memory::Add(edit, 0x1E4));
    if (!buffer || !WfeSource::Memory::Range(buffer, bytes.size(), WfeSource::Memory::Writable)) return false;
    std::memcpy(bytes.data(), utf8Text.data(), length);
    return WfeSource::Memory::FastWrite(buffer, bytes);
}
void DispatchChatText(const std::string& utf8Text) {
    if (WriteDirectChatBuffer(utf8Text)) return;
    const std::wstring wide = Wide(utf8Text);
    if (WarcraftTextInput::CanQueue()) {
        WarcraftTextInput::PumpPending(g_gameWnd);
        WarcraftTextInput::QueueWideString(wide.data(), wide.size(), g_gameWnd);
        return;
    }
    for (size_t i = 0; i < wide.size(); ++i) {
        uint32_t cp = static_cast<uint16_t>(wide[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < wide.size()) {
            const uint32_t low = static_cast<uint16_t>(wide[i + 1]);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                ++i;
            }
        }
        if (cp < 0x20 || cp == 0x7F || cp == 0xFFFF) continue;
        if (cp < 0x80) {
            PostMessageA(g_gameWnd, WM_CHAR, static_cast<WPARAM>(cp), 1);
        } else {
            PostMessageA(g_gameWnd, WM_UNICHAR, static_cast<WPARAM>(cp), 1);
        }
    }
}
void ChatTick(DWORD now) {
    if (g_chat == ChatStage::Idle) return;
    if (!ChatFocused(g_chatContext)||static_cast<LONG>(now - g_chatDeadline) > 0) { CancelChat(); return; }
    const auto chat=GameChatState::Query(g_game);
    if(!chat.Known()){CancelChat();return;}
    if (g_chat == ChatStage::WaitAltRelease) {
        if ((GetAsyncKeyState(VK_MENU)|GetAsyncKeyState(VK_CONTROL)|GetAsyncKeyState(VK_SHIFT)) & 0x8000) return;
        if (!chat.Closed()) { CancelChat(); return; }
        PostKey(VK_RETURN, 0x1C);
        g_chat = ChatStage::WaitChatOpen;
        return;
    }
    if (!chat.Open()) {
        if (g_chat == ChatStage::WaitTextDrain) CancelChat();
        return;
    }
    if (g_chat == ChatStage::WaitTextDrain) {
        WarcraftTextInput::PumpPending(g_gameWnd);
        if (WarcraftTextInput::HasPending()) return;
        PostKey(VK_RETURN, 0x1C);
        CancelChat();
        return;
    }
    DispatchChatText(g_chatText);
    if (WarcraftTextInput::HasPending()) {
        g_chat = ChatStage::WaitTextDrain;
        WarcraftTextInput::PumpPending(g_gameWnd);
        return;
    }
    PostKey(VK_RETURN, 0x1C);
    CancelChat();
}
void BeginChat() {
    const auto context=CurrentChatContext();
    if(!ChatFocused(context))return;
    Snapshot s;
    if (!Gather(s)) return;
    QueueChat(ExpandChat(g_settings.chatText, s, SafeCopy(s.name), SafeCopy(s.owner)),context);
}

#include "UnitInfoOverlay.h"

// ---------------- focus-loss pause (experimental) ----------------
PauseOwner g_pauseOwner = nullptr;
bool (*g_singlePlayerSafe)() = SinglePlayerSafe;
bool SuppressBackgroundPause(UINT msg, WPARAM w) {
    return g_settings.disableSinglePlayerPause && (!g_pauseOwner || !g_pauseOwner()) &&
        ((msg == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) || (msg == WM_ACTIVATEAPP && !w)) && g_singlePlayerSafe();
}
constexpr const wchar_t* kPrevProcProp = L"SodaFat.UnitInfo.PrevProc";
constexpr const wchar_t* kPrevUnicodeProp = L"SodaFat.UnitInfo.PrevUnicode";
LRESULT CALLBACK GameProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    const WNDPROC prevProc = (hwnd == g_gameWnd && g_gameProc) ? g_gameProc : reinterpret_cast<WNDPROC>(GetPropW(hwnd, kPrevProcProp));
    const bool unicode = (hwnd == g_gameWnd && g_gameProc) ? g_windowUnicode : (GetPropW(hwnd, kPrevUnicodeProp) == reinterpret_cast<HANDLE>(2));
    ObserveChatFocus(hwnd,msg,w);
    if (msg == WM_NCDESTROY) {
        if (prevProc &&
            (unicode ? GetWindowLongPtrW : GetWindowLongPtrA)(hwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(GameProc)) {
            (unicode ? SetWindowLongPtrW : SetWindowLongPtrA)(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prevProc));
        }
        RemovePropW(hwnd, kPrevProcProp);
        RemovePropW(hwnd, kPrevUnicodeProp);
        if (hwnd == g_gameWnd) {
            g_gameProc = nullptr;
            g_windowUnicode = false;
            g_gameWnd = nullptr;
        }
        return prevProc ? (unicode ? CallWindowProcW : CallWindowProcA)(prevProc, hwnd, msg, w, l) : 0;
    }
    if (SuppressBackgroundPause(msg, w)) {
        if (g_overlay) ShowWindow(g_overlay, SW_HIDE);
        return 0; // Game never learns it lost focus, so it keeps running.
    }
    return prevProc ? (unicode ? CallWindowProcW : CallWindowProcA)(prevProc, hwnd, msg, w, l) : 0;
}

WNDPROC SubclassGameWindow(HWND hwnd) {
    if (const auto existing = reinterpret_cast<WNDPROC>(GetPropW(hwnd, kPrevProcProp))) {
        g_windowUnicode = GetPropW(hwnd, kPrevUnicodeProp) == reinterpret_cast<HANDLE>(2);
        return existing;
    }
    const bool unicode = IsWindowUnicode(hwnd) != FALSE;
    const auto prev = reinterpret_cast<WNDPROC>((unicode ? SetWindowLongPtrW : SetWindowLongPtrA)(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameProc)));
    if (prev) {
        SetPropW(hwnd, kPrevProcProp, reinterpret_cast<HANDLE>(prev));
        SetPropW(hwnd, kPrevUnicodeProp, reinterpret_cast<HANDLE>(unicode ? 2 : 1));
        g_windowUnicode = unicode;
    }
    return prev;
}

BOOL CALLBACK FindGameWindow(HWND hwnd, LPARAM out) {
    const DWORD currentTid = GetCurrentThreadId();
    const DWORD currentPid = GetCurrentProcessId();
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    char cls[64]{};
    if (pid == currentPid && GetClassNameA(hwnd, cls, sizeof(cls))) {
        HWND candidate = nullptr;
        if (std::strcmp(cls, "Warcraft III") == 0) {
            if (tid == currentTid) candidate = hwnd;
        } else if (std::strcmp(cls, "Black Warcraft III") == 0) {
            HWND child = FindWindowExA(hwnd, nullptr, "Warcraft III", nullptr);
            DWORD childPid = 0;
            if (child && GetWindowThreadProcessId(child, &childPid) == currentTid && childPid == currentPid) {
                candidate = child;
            }
        }
        if (candidate) {
            *reinterpret_cast<HWND*>(out) = candidate;
            return FALSE;
        }
    }
    return TRUE;
}

void Tick() {
    if (GameWindowControlsBridge::Active()) {
        g_useBridgeHooks = true;
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    }
    if (!g_gameWnd || !IsWindow(g_gameWnd)) {
        if (g_overlay && IsWindow(g_overlay)) DestroyWindow(g_overlay);
        ResetSurface();
        g_gameWnd = nullptr; g_overlay = nullptr; g_gameProc = nullptr; g_windowUnicode = false;
        EnumWindows(FindGameWindow, reinterpret_cast<LPARAM>(&g_gameWnd));
        if (!g_gameWnd) return;
        if (g_settings.disableSinglePlayerPause && (!g_pauseOwner || !g_pauseOwner()))
            g_gameProc = SubclassGameWindow(g_gameWnd);
    }
    const DWORD now = GetTickCount();
    if (g_settings.disableSinglePlayerPause && (!g_pauseOwner || !g_pauseOwner()) && !g_gameProc)
        g_gameProc = SubclassGameWindow(g_gameWnd);
    ChatTick(now);
    if (g_settings.position == 2) {
        if (g_lastTipTick == 0 || static_cast<DWORD>(now - g_lastTipTick) >= 100u) {
            g_lastTipTick = now;
            UpdateNativeTip();
        }
    } else {
        UpdateOverlay();
    }
}

void CALLBACK TimerTick(HWND, UINT, UINT_PTR id, DWORD) {
    if (!g_installed || !g_timer || id != g_timer) return;
    CallbackGuard callback;
    Tick();
}

unsigned ChatModifiers(LPARAM context){return (GetAsyncKeyState(VK_CONTROL)&0x8000?1u:0u)|((GetAsyncKeyState(VK_MENU)&0x8000)||(context&(LPARAM{1}<<29))?2u:0u)|(GetAsyncKeyState(VK_SHIFT)&0x8000?4u:0u)|((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000?8u:0u);}
bool ChatShortcut(UINT message,WPARAM key,LPARAM context,unsigned modifiers){return (message==WM_KEYDOWN||message==WM_SYSKEYDOWN)&&g_settings.runtimeChatKey&&key==g_settings.runtimeChatKey&&!(context&(LPARAM{1}<<30))&&modifiers==g_settings.runtimeChatModifiers;}
bool HandleChatKeyDown(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if ((message != WM_KEYDOWN && message != WM_SYSKEYDOWN) ||
        !g_settings.runtimeChatKey || wParam != g_settings.runtimeChatKey ||
        (lParam & (LPARAM{1} << 30)) || g_settings.chatText.empty() ||
        g_chat != ChatStage::Idle || !g_gameWnd || hwnd != g_gameWnd) {
        return false;
    }
    CallbackGuard callback;
    if (!SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(hwnd, message, wParam, lParam) &&
        ChatShortcut(message, wParam, lParam, ChatModifiers(lParam)) &&
        ChatFocused(CurrentChatContext()) && !Chatting()) {
        BeginChat();
        return true;
    }
    return false;
}
LRESULT CALLBACK MessageHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && w == PM_REMOVE && l) {
        auto* msg = reinterpret_cast<MSG*>(l);
        if ((msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) &&
            HandleChatKeyDown(msg->hwnd, msg->message, msg->wParam, msg->lParam)) {
            msg->message = WM_NULL;
        }
    }
    return CallNextHookEx(g_hook, code, w, l);
}

bool ReadVersion(HMODULE module, DWORD& ms, DWORD& ls) {
    return LoaderWinUtils::ReadModuleVersionDword(module, ms, ls);
}
} // namespace

bool SupportedVersion(DWORD ms, DWORD ls) { return ms == MAKELONG(27, 1) && ls == MAKELONG(52240, 0); }

const char* Reload(const UnitInfoSettings& settings){
    if(!g_installed||g_reloadThread!=GetCurrentThreadId())return "Unit information is not ready on this thread";
    if(g_callbacks){CodePatchThreads::busy=true;return "Unit information is busy";}
    auto next=settings;
    if(settings.position==2&&!g_originalTipLayout){
        if(!NativeInstructionsMatch(g_game))return "Unit name-frame instructions changed";
        g_setTipText=reinterpret_cast<TextSetFn>(g_game+kTextSetText);
        if(!InstallNativeAt(reinterpret_cast<void*>(g_game+kTipLayout)))return "Cannot prepare native unit name frame";
    }
    uintptr_t relayoutTip=0;
    if(g_settings.position==2&&settings.position!=2&&g_nativeCache.tip){
        NativeTipHeader header{};
        if(ReadNativeTipHeader(g_nativeCache.tip,header)&&header.frame==g_nativeCache.frame&&
            NativeTextEquals(header.frame,g_nativeCache.rendered.c_str())){
            const auto original=g_nativeCache.original;const auto visible=g_nativeCache.originalVisible;
            if(WriteNativeTip(g_nativeCache.tip,header,g_nativeCache.rendered.c_str(),original.c_str(),visible)){
                relayoutTip=g_nativeCache.tip;
                g_nativeCache.Reset();
            }
        }
    }
    CancelChat();using std::swap;swap(g_settings,next);g_nativeCache.statsReady=false;HideOverlay();if(g_settings.position==2)ResetSurface();g_lastTick=0;g_lastTipTick=0;
    if(relayoutTip&&g_originalTipLayout)reinterpret_cast<TipLayoutFn>(g_originalTipLayout)(relayoutTip,0);
    return nullptr;
}
const char* Initialize(const UnitInfoSettings& settings, PauseOwner pauseOwner) {
    if (g_installed) return nullptr;
    if (GetModuleHandleW(L"ShowUnitInfo.dll")) return "Standalone ShowUnitInfo.dll already loaded; built-in unit info skipped";
    const HMODULE game = GetModuleHandleW(L"Game.dll");
    DWORD ms = 0, ls = 0;
    if (!game || !ReadVersion(game, ms, ls) || !SupportedVersion(ms, ls)) return "Unit info requires Game.dll 1.27.0.52240";
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(reinterpret_cast<uintptr_t>(game) +
        reinterpret_cast<const IMAGE_DOS_HEADER*>(game)->e_lfanew);
    if (nt->OptionalHeader.SizeOfImage < kMinImage) return "Unit info: unexpected Game.dll image size";
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&Initialize), &self)) return "Cannot pin built-in unit info";
    g_settings = settings;
    g_pauseOwner = pauseOwner;
    g_game = reinterpret_cast<uintptr_t>(game);
    if (settings.position == 2 && !NativeInstructionsMatch(g_game))
        return "Unit info: native name-frame instructions do not match Game.dll 1.27a";
    const DWORD currentTid = GetCurrentThreadId();
    // Drive periodic refresh from a UI-thread timer instead of inspecting every
    // PeekMessage in a thread-wide WH_GETMESSAGE hook.
    g_timer = SetTimer(nullptr, 0, static_cast<UINT>(kTickMs), TimerTick);
    if (!g_timer) return "Unit info timer creation failed";
    GameWindowControlsBridge::unitInfo = { HandleChatKeyDown, ObserveChatFocus };
    g_useBridgeHooks = (GameWindowControlsBridge::owner.load(std::memory_order_acquire) == currentTid);
    if (!g_useBridgeHooks) {
        g_hook = SetWindowsHookExW(WH_GETMESSAGE, MessageHook, nullptr, currentTid);
        if (!g_hook) {
            GameWindowControlsBridge::unitInfo = {};
            KillTimer(nullptr, g_timer); g_timer = 0;
            return "Unit info message hook failed";
        }
    }
    if (settings.position == 2) {
        g_setTipText = reinterpret_cast<TextSetFn>(g_game + kTextSetText);
        if (!InstallNativeAt(reinterpret_cast<void*>(g_game + kTipLayout))) {
            GameWindowControlsBridge::unitInfo = {};
            g_useBridgeHooks = false;
            if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
            if (g_timer) { KillTimer(nullptr, g_timer); g_timer = 0; }
            return "Unit info: native name-frame hook transaction failed";
        }
    }
    g_reloadThread=currentTid;g_installed = true;
    return nullptr;
}
} // namespace UnitInfo

// Built-in resource trade display for Warcraft III 1.27a.
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "TradeDisplay.h"
#include "LoaderDetourUtils.h"
#include "LoaderWinUtils.h"
#include "CodePatchThreads.h"

#if !defined(_M_IX86)
#error Trade display supports Win32 only.
#endif

namespace TradeDisplay {
namespace {
constexpr DWORD kTrade = 0x251F9F;
constexpr DWORD kPlayer = 0x1F1E70;
constexpr DWORD kNameObject = 0x1D03D0;
constexpr DWORD kNameText = 0x24A890;
constexpr DWORD kUi = 0xBE6350;
constexpr DWORD kPrint = 0x3577B0;
constexpr DWORD kGameState = 0xBEDFFC;
constexpr BYTE kTradeInstructions[] = { 0x8B, 0x46, 0x30, 0x8B, 0x40, 0x38 };
uintptr_t g_game = 0;
void* g_original = nullptr;
bool g_installed = false;
DWORD g_ownerThread=0;
thread_local unsigned g_renderDepth=0;
TradeDisplaySettings g_settings;

bool ShouldDisplay(DWORD gold, DWORD wood) {
    return (g_settings.showGold && (!g_settings.hideZeroAmounts || gold != 0)) ||
        (g_settings.showWood && (!g_settings.hideZeroAmounts || wood != 0));
}

const char* PlayerColor(unsigned slot) {
    static const char* colors[] = {
        "|cffFF0202", "|cff0041FF", "|cff1BE5B8", "|cff530080", "|cffFFFC00", "|cffFE890D",
        "|cff1FBF00", "|cffE45AAF", "|cff949596", "|cff7DBEF1", "|cff0F6145", "|cff4D2903"
    };
    return slot < _countof(colors) ? colors[slot] : "|cffFFFFFF";
}

void FormatMessage(char* text, size_t capacity, unsigned sender, const char* senderName,
                   unsigned receiver, const char* receiverName, DWORD gold, DWORD wood) {
    if (!text || !capacity) return;
    _snprintf_s(text, capacity, _TRUNCATE,
        "%s%s%s%s 給 %s%s%s",
        g_settings.prefix.c_str(), g_settings.playerColors ? PlayerColor(sender) : "", senderName ? senderName : "未知玩家",
        g_settings.playerColors ? "|r" : "", g_settings.playerColors ? PlayerColor(receiver) : "",
        receiverName ? receiverName : "未知玩家", g_settings.playerColors ? "|r" : "");
    auto append = [&](DWORD amount, const char* label) {
        const auto used = std::strlen(text);
        if (used < capacity) _snprintf_s(text + used, capacity - used, _TRUNCATE, " %u[%s]", amount, label);
    };
    if (g_settings.showGold && (!g_settings.hideZeroAmounts || gold != 0)) append(gold, "|cffFFFC00金|r");
    if (g_settings.showWood && (!g_settings.hideZeroAmounts || wood != 0)) append(wood, "|cff1FBF00木|r");
}

const char* PlayerName(unsigned slot) {
    const auto player = reinterpret_cast<unsigned(__cdecl*)(unsigned)>(g_game + kPlayer)(slot);
    if (!player) return nullptr;
    const uintptr_t nameObject = g_game + kNameObject, nameText = g_game + kNameText;
    const char* result = nullptr;
    __asm {
        mov ecx, player
        call nameObject
        test eax, eax
        jz noPlayer
        push 1
        mov ecx, eax
        call nameText
    noPlayer:
        mov result, eax
    }
    return result;
}

// Layout produced by PUSHFD followed by PUSHAD. Each invocation owns its frame.
struct SavedFrame {
    DWORD edi, esi, ebp, savedEsp, ebx, edx, ecx, eax, flags;
};
static_assert(sizeof(SavedFrame) == 36);

void __cdecl RenderTrade(const SavedFrame* frame) {
    if(g_ownerThread&&GetCurrentThreadId()!=g_ownerThread)return;
    ++g_renderDepth;
    __try{
    // A stale game/UI pointer must not prevent the original transaction completing.
    __try {
        if (frame->edx > 15 || frame->ebx > 15 ||
            *reinterpret_cast<const DWORD*>(g_game + kGameState) != 0) return;
        const auto stack = reinterpret_cast<const BYTE*>(frame) + sizeof(SavedFrame);
        const DWORD gold = *reinterpret_cast<const DWORD*>(stack + 0x10);
        const DWORD wood = *reinterpret_cast<const DWORD*>(stack + 0x0C);
        if (!ShouldDisplay(gold, wood)) return;
        char text[512]{};
        FormatMessage(text, sizeof(text), frame->edx, PlayerName(frame->edx),
                      frame->ebx, PlayerName(frame->ebx), gold, wood);
        const auto ui = *reinterpret_cast<const uintptr_t*>(g_game + kUi);
        if (!ui) return;
        const uintptr_t print = g_game + kPrint;
        const char* message = text;
        const float duration = static_cast<float>(g_settings.durationSeconds);
        __asm {
            push 0FFFFFFFFh
            push duration
            push message
            mov ecx, ui
            call print
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OutputDebugStringA("SodaFat trade display: invalid game state; message skipped\n");
    }
    }__finally{--g_renderDepth;}
}

// The callback indirection also permits a game-free ABI test of the actual bridge.
void(__cdecl* g_render)(const SavedFrame*) = RenderTrade;

__declspec(naked) void TradeHook() {
    __asm {
        pushfd
        pushad
        mov eax, esp
        sub esp, 528
        and esp, 0FFFFFFF0h
        fxsave [esp]
        cld
        push eax
        push eax
        call g_render
        add esp, 4
        pop eax
        fxrstor [esp]
        mov esp, eax
        popad
        popfd
        jmp g_original
    }
}

bool IsReadable(uintptr_t address, size_t length, bool executable = false) {
    return LoaderWinUtils::IsMemoryAccessible(reinterpret_cast<const void*>(address), length, executable);
}

bool SupportedImage(HMODULE module, DWORD versionMS, DWORD versionLS) {
    if (versionMS != MAKELONG(27, 1) || versionLS != MAKELONG(52240, 0) ||
        !LoaderWinUtils::ValidatePe32Image(module, kGameState + sizeof(DWORD))) return false;
    const auto base = reinterpret_cast<uintptr_t>(module);
    for (auto offset : { kTrade, kPlayer, kNameObject, kNameText, kPrint }) {
        if (!IsReadable(base + offset, sizeof(kTradeInstructions), true)) return false;
    }
    return IsReadable(base + kUi, sizeof(DWORD)) && IsReadable(base + kGameState, sizeof(DWORD)) &&
        std::memcmp(reinterpret_cast<void*>(base + kTrade), kTradeInstructions, sizeof(kTradeInstructions)) == 0;
}

bool InstallAt(void* target) {
    if (!target) return false;
    g_original = target;
    if (LoaderDetourUtils::AttachOne(g_original, reinterpret_cast<void*>(TradeHook)) != NO_ERROR) {
        g_original = nullptr;
        return false;
    }
    return true;
}
} // namespace

const char* Reload(const TradeDisplaySettings& settings){
    if(!g_installed||g_ownerThread!=GetCurrentThreadId())return "Trade display is not ready on this thread";
    if(g_renderDepth){CodePatchThreads::busy=true;return "Trade display is busy";}
    if(!settings.Valid())return "Invalid trade display settings";
    auto next=settings;using std::swap;swap(g_settings,next);return nullptr;
}
const char* Initialize(const TradeDisplaySettings& settings) {
    if (!settings.Valid()) return "Invalid trade display settings";
    if (g_installed) return nullptr;
    if (GetModuleHandleW(L"ShowTrade.dll")) return "Standalone ShowTrade.dll already loaded; built-in display skipped";
    const HMODULE game = GetModuleHandleW(L"Game.dll");
    DWORD ms = 0, ls = 0;
    if (!game || !LoaderWinUtils::ReadModuleVersionDword(game, ms, ls) || !SupportedImage(game, ms, ls))
        return "Trade display requires Game.dll 1.27.0.52240 and unmodified trade instructions";
    if (!LoaderWinUtils::PinModuleByAddress(reinterpret_cast<const void*>(&Initialize))) return "Cannot pin built-in trade display";
    g_game = reinterpret_cast<uintptr_t>(game);
    g_settings = settings;
    if (!InstallAt(reinterpret_cast<void*>(g_game + kTrade))) return "Trade display hook transaction failed";
    g_ownerThread=GetCurrentThreadId();g_installed = true;
    return nullptr;
}
} // namespace TradeDisplay

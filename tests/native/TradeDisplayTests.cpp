#include "../../dllloader/dllloader/TradeDisplay.cpp"
#include <iostream>
#include <string>

namespace {
TradeDisplay::SavedFrame captured{};
DWORD capturedGold, capturedWood;
bool callbackDirectionClear;
void __cdecl Capture(const TradeDisplay::SavedFrame* frame) {
    captured = *frame;
    const BYTE* stack = reinterpret_cast<const BYTE*>(frame) + sizeof(*frame);
    capturedGold = *reinterpret_cast<const DWORD*>(stack + 0x10);
    capturedWood = *reinterpret_cast<const DWORD*>(stack + 0x0C);
    DWORD flags;
    __asm { pushfd }
    __asm { pop flags }
    callbackDirectionClear = (flags & 0x400) == 0;
    // Deliberately disturb the floating-point state during display.
    __asm { fninit }
    __asm { pxor xmm0, xmm0 }
}
void* target;
DWORD expectedEsp, returnedEsp, returnedEax, returnedEbx, returnedEcx, returnedEdx, returnedEsi, returnedEdi, returnedEbp, returnedFlags;
DWORD object1[32]{}, object2[32]{};
alignas(16) BYTE originalFx[512]{};
DWORD xmmInput[4] = { 1, 2, 3, 4 }, xmmOutput[4]{};
float returnedFloat;
int printCount;
uintptr_t printedUi;
std::string printedMessage;
float printedDuration;
unsigned __cdecl FixturePlayer(unsigned slot) { return slot + 100; }
unsigned __fastcall FixtureNameObject(unsigned player, unsigned) { return player + 200; }
const char* __fastcall FixtureNameText(unsigned object, unsigned, unsigned flag) {
    return flag == 1 ? (object == 302 ? "傳送者" : "接收者") : nullptr;
}
void __fastcall FixturePrint(uintptr_t ui, unsigned, const char* message, float duration, int) {
    ++printCount; printedUi = ui; printedMessage = message; printedDuration = duration;
}
void ForwardTo(BYTE* entry, void* function) {
    entry[0] = 0xE9;
    *reinterpret_cast<DWORD*>(entry + 1) = reinterpret_cast<uintptr_t>(function) - reinterpret_cast<uintptr_t>(entry + 5);
}

__declspec(naked) void InvokeFixture() {
    __asm {
        pushfd
        pushad
        fxsave originalFx
        fninit
        fld1
        movups xmm0, xmmInput
        sub esp, 16
        mov dword ptr [esp+8], 123
        mov dword ptr [esp+12], 321
        mov expectedEsp, esp
        lea esi, object1
        mov eax, 11111111h
        mov ebx, 5
        mov ecx, 33333333h
        mov edx, 2
        mov edi, 66666666h
        mov ebp, 77777777h
        push 647h
        popfd
        call target
        mov returnedEsp, esp
        mov returnedEax, eax
        mov returnedEbx, ebx
        mov returnedEcx, ecx
        mov returnedEdx, edx
        mov returnedEsi, esi
        mov returnedEdi, edi
        mov returnedEbp, ebp
        pushfd
        pop returnedFlags
        cld
        movups xmmOutput, xmm0
        fstp returnedFloat
        add esp, 16
        fxrstor originalFx
        popad
        popfd
        ret
    }
}
}

int main() {
    int failures = 0;
    auto check = [&](bool result, const char* label) {
        std::cout << (result ? "PASS " : "FAIL ") << label << '\n';
        if (!result) ++failures;
    };
    check(TradeDisplay::Initialize() != nullptr && !TradeDisplay::g_installed,
        "trade display refuses initialization without Game.dll");
    char message[512]{};
    TradeDisplay::FormatMessage(message, sizeof(message), 0, "甲", 1, "乙", 100, 20);
    check(std::string(message).find("|cffFF0202甲|r 給 |cff0041FF乙|r") != std::string::npos &&
        std::string(message).find("100[") != std::string::npos && std::string(message).find("20[") != std::string::npos,
        "trade message contains both colored names and actual resource amounts");
    TradeDisplay::FormatMessage(message, sizeof(message), 15, nullptr, 16, nullptr, 0, 0);
    check(std::string(message).find("|cffFFFFFF未知玩家") != std::string::npos, "unknown players and colors have safe fallbacks");
    std::string longName(1000, 'x');
    TradeDisplay::FormatMessage(message, sizeof(message), 1, longName.c_str(), 2, longName.c_str(), 1, 1);
    check(message[511] == 0, "oversized trade messages are bounded and terminated");

    constexpr DWORD size = 0xC00000;
    auto* image = static_cast<BYTE*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!image) return 1;
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image);
    dos->e_magic = IMAGE_DOS_SIGNATURE; dos->e_lfanew = 0x100;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(image + dos->e_lfanew);
    nt->Signature = IMAGE_NT_SIGNATURE; nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC; nt->OptionalHeader.SizeOfImage = size;
    std::memcpy(image + TradeDisplay::kTrade, TradeDisplay::kTradeInstructions, 6);
    image[TradeDisplay::kTrade + 6] = 0xC3; // Return after the two original MOV instructions.
    const auto module = reinterpret_cast<HMODULE>(image);
    check(TradeDisplay::SupportedImage(module, MAKELONG(27, 1), MAKELONG(52240, 0)), "matching version and original trade instructions pass validation");
    check(!TradeDisplay::SupportedImage(module, MAKELONG(26, 1), MAKELONG(52240, 0)) &&
        !TradeDisplay::SupportedImage(module, MAKELONG(27, 1), MAKELONG(52241, 0)), "different game versions are rejected");
    image[TradeDisplay::kTrade] = 0xE9;
    check(!TradeDisplay::SupportedImage(module, MAKELONG(27, 1), MAKELONG(52240, 0)), "preexisting or conflicting trade hook is rejected");
    image[TradeDisplay::kTrade] = TradeDisplay::kTradeInstructions[0];
    nt->OptionalHeader.SizeOfImage = 4096;
    check(!TradeDisplay::SupportedImage(module, MAKELONG(27, 1), MAKELONG(52240, 0)), "truncated module is rejected");
    nt->OptionalHeader.SizeOfImage = size;
    ForwardTo(image + TradeDisplay::kPlayer, reinterpret_cast<void*>(FixturePlayer));
    ForwardTo(image + TradeDisplay::kNameObject, reinterpret_cast<void*>(FixtureNameObject));
    ForwardTo(image + TradeDisplay::kNameText, reinterpret_cast<void*>(FixtureNameText));
    ForwardTo(image + TradeDisplay::kPrint, reinterpret_cast<void*>(FixturePrint));
    FlushInstructionCache(GetCurrentProcess(), image, size);
    TradeDisplay::g_game = reinterpret_cast<uintptr_t>(image);
    *reinterpret_cast<DWORD*>(image + TradeDisplay::kUi) = 0x999;
    struct { TradeDisplay::SavedFrame frame; DWORD stack[5]; } event{};
    event.frame.edx = 2; event.frame.ebx = 5; event.stack[3] = 123; event.stack[4] = 321;
    TradeDisplay::RenderTrade(&event.frame);
    check(printCount == 1 && printedUi == 0x999 && printedDuration == 8.0f &&
        printedMessage.find("傳送者") != std::string::npos && printedMessage.find("接收者") != std::string::npos &&
        printedMessage.find("321[") != std::string::npos && printedMessage.find("123[") != std::string::npos,
        "game-call adapter resolves both names and sends the correct UI pointer, amounts and duration");
    TradeDisplay::g_settings.prefix = "交易😺";
    TradeDisplay::g_settings.durationSeconds = 13;
    TradeDisplay::g_settings.playerColors = false;
    TradeDisplay::g_settings.showGold = false;
    TradeDisplay::g_settings.hideZeroAmounts = true;
    TradeDisplay::RenderTrade(&event.frame);
    check(printCount == 2 && printedDuration == 13.0f && printedMessage.find("交易😺") == 0 &&
        printedMessage.find("321[") == std::string::npos && printedMessage.find("123[") != std::string::npos &&
        printedMessage.find(TradeDisplay::PlayerColor(2)) == std::string::npos,
        "edited trade duration, Unicode prefix, resource selection and player colors reach the real print adapter");
    event.stack[3] = 0;
    TradeDisplay::RenderTrade(&event.frame);
    check(printCount == 2, "zero-only displayed resources suppress the message while leaving the transaction untouched");
    event.stack[3] = 123;
    TradeDisplay::g_settings = TradeDisplaySettings{};
    const int printsBeforeInvalid = printCount;
    *reinterpret_cast<DWORD*>(image + TradeDisplay::kGameState) = 1;
    TradeDisplay::RenderTrade(&event.frame);
    *reinterpret_cast<DWORD*>(image + TradeDisplay::kGameState) = 0;
    *reinterpret_cast<DWORD*>(image + TradeDisplay::kUi) = 0;
    TradeDisplay::RenderTrade(&event.frame);
    event.frame.edx = 99;
    TradeDisplay::RenderTrade(&event.frame);
    check(printCount == printsBeforeInvalid, "display skips menu state, absent UI and invalid player slots");
    target = image + TradeDisplay::kTrade;
    object1[0x30 / 4] = reinterpret_cast<DWORD>(object2);
    object2[0x38 / 4] = 0x12345678;
    TradeDisplay::g_render = Capture;
    const bool installed = TradeDisplay::InstallAt(target);
    check(installed, "trade hook installs transactionally into isolated executable fixture");
    if (installed) {
        InvokeFixture();
        check(captured.edx == 2 && captured.ebx == 5 && capturedGold == 321 && capturedWood == 123,
            "hook captures sender receiver gold and wood from original registers and stack");
        check(expectedEsp == returnedEsp && returnedEax == 0x12345678 && returnedEbx == 5 && returnedEdx == 2 &&
            returnedEcx == 0x33333333 && returnedEsi == reinterpret_cast<DWORD>(object1) && returnedEdi == 0x66666666 && returnedEbp == 0x77777777,
            "hook preserves stack and registers and executes both original game instructions");
        check((returnedFlags & 0xCD5) == (0x647 & 0xCD5) && callbackDirectionClear,
            "hook restores flags and supplies a clear direction flag to C++ display code");
        check(std::memcmp(xmmInput, xmmOutput, sizeof(xmmInput)) == 0 && returnedFloat == 1.0f,
            "hook preserves SSE and x87 state even when the display callback changes them");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&TradeDisplay::g_original, reinterpret_cast<void*>(TradeDisplay::TradeHook));
        const bool detached = DetourTransactionCommit() == NO_ERROR;
        check(detached && std::memcmp(target, TradeDisplay::kTradeInstructions, 6) == 0, "isolated fixture restores original instructions after test");
        if (!detached) return 1;
    }
    TradeDisplay::g_installed=true;TradeDisplay::g_ownerThread=GetCurrentThreadId();
    auto live=TradeDisplay::g_settings;live.durationSeconds=17;live.showGold=false;live.showWood=true;live.prefix="live";
    check(!TradeDisplay::Reload(live)&&TradeDisplay::g_settings.durationSeconds==17&&!TradeDisplay::g_settings.showGold&&TradeDisplay::g_settings.prefix=="live","trade duration prefix and inner currency switches apply without reinstalling its hook");
    TradeDisplay::g_renderDepth=1;live.durationSeconds=18;
    check(TradeDisplay::Reload(live)&&TradeDisplay::g_settings.durationSeconds==17,"a trade callback in progress cannot observe partially replaced settings");TradeDisplay::g_renderDepth=0;
    VirtualFree(image, 0, MEM_RELEASE);
    return failures ? 1 : 0;
}

#include "../../dllloader/dllloader/AssistSourceFastMenu.cpp"
#include "../../dllloader/dllloader/AssistSettings.h"
#include <array>
#include <fstream>
#include <iostream>

namespace {
using namespace WfeSourceFastMenu;
struct MenuFixture {
    std::array<uintptr_t, 0x200 / 4> menu{}, left{}, right{}, leftAnimation{}, rightAnimation{};
    uintptr_t leftChain = 0, rightChain = 0;
    void Reset() {
        menu.fill(0); left.fill(0); right.fill(0); leftAnimation.fill(0); rightAnimation.fill(0);
        leftChain = reinterpret_cast<uintptr_t>(leftAnimation.data());
        rightChain = reinterpret_cast<uintptr_t>(rightAnimation.data());
        menu[0x194 / 4] = reinterpret_cast<uintptr_t>(left.data());
        menu[0x198 / 4] = reinterpret_cast<uintptr_t>(right.data());
        left[0x174 / 4] = right[0x174 / 4] = 1;
        left[0x178 / 4] = reinterpret_cast<uintptr_t>(&leftChain);
        right[0x178 / 4] = reinterpret_cast<uintptr_t>(&rightChain);
        SetRate(leftAnimation, 1); SetRate(rightAnimation, 1);
    }
    static void SetRate(std::array<uintptr_t, 0x200 / 4>& animation, float rate) {
        std::memcpy(&animation[0x190 / 4], &rate, sizeof(rate));
    }
    float Rate(bool rightSide) const {
        float value = 0;
        const auto& animation = rightSide ? rightAnimation : leftAnimation;
        std::memcpy(&value, &animation[0x190 / 4], sizeof(value));
        return value;
    }
} fixture;
uintptr_t menuResult = 0;
std::array<uint32_t, 6> observed{};
constexpr std::array<uint32_t, 6> args{ 4, 0x87654321, 0x7FC00001, 0x12345678, 0xABCDEF01, 0xAABBCCDD };
int originalCalls = 0;
bool originalRanFirst = false;
uintptr_t __cdecl FixtureGetter() { return menuResult; }
__declspec(noinline) float __fastcall FixtureOriginal(uint32_t panel, uint32_t mode,
    uint32_t first, uint32_t second, uint32_t callback, uint32_t context) {
    observed = { panel, mode, first, second, callback, context };
    ++originalCalls;
    originalRanFirst = fixture.Rate(false) == 1 && fixture.Rate(true) == 1;
    return 0.75f;
}
float Call(Duration target) { return target(args[0], args[1], args[2], args[3], args[4], args[5]); }
uintptr_t Stack() { uintptr_t value; __asm { mov value, esp } return value; }
unsigned X87Top() { unsigned short value; __asm { fnstsw value } return (value >> 11) & 7; }
}

int main(int argc, char** argv) {
    using namespace WfeSourceFastMenu;
    int failures = 0;
    auto check = [&](bool ok, const char* message) {
        std::cout << (ok ? "PASS " : "FAIL ") << message << '\n'; failures += !ok;
    };
    check(Initialize() != nullptr && !g_installed && !g_original && !g_menu,
        "source fast menu cannot start outside a verified Warcraft process");
    check(!InstallAt(nullptr, FixtureGetter) && !InstallAt(FixtureOriginal, nullptr) && !g_installed,
        "missing hook endpoints leave the module inactive");
    // Map only to inspect real version/prologues. Do not execute Game.dll.
    const auto actual = LoadLibraryExW(L"../../../plugin/Game.dll", nullptr, DONT_RESOLVE_DLL_REFERENCES);
    DWORD ms = 0, ls = 0;
    check(actual && ReadVersion(actual, ms, ls) && SupportedImage(actual, ms, ls),
        "both menu signatures match the supplied 1.27a image with relocations applied");
    check(actual && !SupportedImage(actual, MAKELONG(26, 1), ls) && !SupportedImage(actual, ms, 52241),
        "other Warcraft versions cannot receive fixed menu offsets");
    if (actual) FreeLibrary(actual);
    auto image = static_cast<BYTE*>(VirtualAlloc(nullptr, 0x300000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!image) return 1;
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image);
    dos->e_magic = IMAGE_DOS_SIGNATURE; dos->e_lfanew = 0x100;
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(image + 0x100);
    nt->Signature = IMAGE_NT_SIGNATURE; nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC; nt->OptionalHeader.SizeOfImage = 0x300000;
    std::memcpy(image + kDuration, kDurationCode, sizeof(kDurationCode));
    std::memcpy(image + kMenuGetter, kGetterStart, sizeof(kGetterStart));
    std::memcpy(image + kMenuGetter + 10, kGetterSeh, sizeof(kGetterSeh));
    auto module = reinterpret_cast<HMODULE>(image);
    const DWORD vms = MAKELONG(27, 1), vls = MAKELONG(52240, 0);
    check(SupportedImage(module, vms, vls), "valid isolated image passes the complete offset gate");
    image[kDuration] = 0xE9;
    check(!SupportedImage(module, vms, vls), "an existing duration detour is rejected without modification");
    image[kDuration] = kDurationCode[0]; image[kMenuGetter + 10] = 0x90;
    check(!SupportedImage(module, vms, vls), "a changed menu getter is rejected before installing a hook");
    image[kMenuGetter + 10] = kGetterSeh[0]; nt->OptionalHeader.SizeOfImage = kDuration;
    check(!SupportedImage(module, vms, vls), "a truncated image cannot expose out-of-image function offsets");
    nt->OptionalHeader.SizeOfImage = 0x300000; nt->FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    check(!SupportedImage(module, vms, vls), "64-bit images cannot receive the 32-bit port");
    VirtualFree(image, 0, MEM_RELEASE);

    fixture.Reset(); menuResult = reinterpret_cast<uintptr_t>(fixture.menu.data());
    g_original = FixtureOriginal; g_menu = FixtureGetter;
    float result = Call(AnimationHook);
    check(result == 0.01f && fixture.Rate(false) == 100 && fixture.Rate(true) == 100,
        "source hook reproduces WFE's duration and both animation rates");
    check(originalCalls == 1 && originalRanFirst && observed == args,
        "original callback runs first with ECX, EDX and all four stack arguments unchanged");
    fixture.Reset(); menuResult = 0;
    check(Call(AnimationHook) == 0.75f && fixture.Rate(false) == 1 && fixture.Rate(true) == 1,
        "no active menu preserves the original duration and rates");
    menuResult = reinterpret_cast<uintptr_t>(fixture.menu.data());
    fixture.left[0x174 / 4] = 0;
    check(Call(AnimationHook) == 0.01f && fixture.Rate(false) == 1 && fixture.Rate(true) == 100,
        "an inactive panel is skipped independently of the other side");
    fixture.Reset(); fixture.left[0x178 / 4] = 0;
    check(Call(AnimationHook) == 0.01f && fixture.Rate(false) == 1 && fixture.Rate(true) == 100,
        "a missing animation chain cannot crash or prevent the other panel from updating");
    fixture.Reset(); fixture.leftChain = 0;
    check(Call(AnimationHook) == 0.01f && fixture.Rate(false) == 1 && fixture.Rate(true) == 100,
        "a null animation object is skipped");
    fixture.Reset(); fixture.menu[0x194 / 4] = 1;
    check(Call(AnimationHook) == 0.01f && fixture.Rate(false) == 1 && fixture.Rate(true) == 100,
        "an unreadable panel is skipped without dereferencing it");
    auto protectedPage = static_cast<BYTE*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!protectedPage) return 1;
    float initialRate = 3;
    std::memcpy(protectedPage + 0x190, &initialRate, sizeof(initialRate));
    DWORD old = 0;
    VirtualProtect(protectedPage, 4096, PAGE_READONLY, &old);
    fixture.Reset(); fixture.leftChain = reinterpret_cast<uintptr_t>(protectedPage);
    check(Call(AnimationHook) == 0.01f && *reinterpret_cast<float*>(protectedPage + 0x190) == 3 &&
        fixture.Rate(true) == 100, "read-only animation memory stays protected and unchanged");
    VirtualProtect(protectedPage, 4096, PAGE_READWRITE | PAGE_GUARD, &old);
    check(Call(AnimationHook) == 0.01f && fixture.Rate(true) == 100,
        "guarded animation memory is not touched");
    MEMORY_BASIC_INFORMATION info{};
    VirtualQuery(protectedPage, &info, sizeof(info));
    check((info.Protect & PAGE_GUARD) != 0, "the source hook does not consume another component's guard page");
    VirtualFree(protectedPage, 0, MEM_RELEASE);
    uintptr_t word = 123;
    check(!ReadWord(0xFFFFFFF0, 0x194, word) && word == 0,
        "overflowing object addresses are rejected before addition");

    // Real Detours on this first-party fixture verifies the compiled hook ABI,
    // trampoline, x87 return stack and rollback, without executing game/WFE code.
    g_original = nullptr; g_menu = nullptr;
    std::array<BYTE, 32> before{};
    std::memcpy(before.data(), reinterpret_cast<void*>(FixtureOriginal), before.size());
    check(DetourTransactionBegin() == NO_ERROR, "start an isolated conflicting hook transaction");
    check(!InstallAt(FixtureOriginal, FixtureGetter) && !g_installed && !g_original && !g_menu &&
        std::memcmp(before.data(), reinterpret_cast<void*>(FixtureOriginal), before.size()) == 0,
        "a failed transaction leaves target instructions and ownership unchanged");
    DetourTransactionAbort();
    const bool installed = InstallAt(FixtureOriginal, FixtureGetter);
    check(installed, "install the actual source detour on a first-party fixture");
    if (installed) {
        auto originalTrampoline = g_original;
        check(InstallAt(FixtureOriginal, FixtureGetter) && originalTrampoline == g_original,
            "repeated initialization does not add another detour");
        fixture.Reset(); menuResult = reinterpret_cast<uintptr_t>(fixture.menu.data());
        Duration volatile entry = FixtureOriginal;
        const auto stack = Stack(); const auto top = X87Top();
        bool parity = true;
        for (int i = 0; i < 1000; ++i) {
            result = Call(entry);
            parity = parity && result == 0.01f && observed == args;
        }
        check(parity && stack == Stack() && top == X87Top() && fixture.Rate(false) == 100 && fixture.Rate(true) == 100,
            "1000 calls preserve register/stack arguments, stack balance and x87 returns through the real trampoline");
        const bool detached = DetourTransactionBegin() == NO_ERROR && DetourUpdateThread(GetCurrentThread()) == NO_ERROR &&
            DetourDetach(reinterpret_cast<PVOID*>(&g_original), reinterpret_cast<PVOID>(AnimationHook)) == NO_ERROR &&
            DetourTransactionCommit() == NO_ERROR;
        check(detached && std::memcmp(before.data(), reinterpret_cast<void*>(FixtureOriginal), before.size()) == 0,
            "fixture teardown restores original instructions byte for byte");
        if (!detached) return 1;
        g_installed = false; g_original = nullptr; g_menu = nullptr;
        fixture.Reset();
        check(Call(entry) == 0.75f && fixture.Rate(false) == 1 && fixture.Rate(true) == 1,
            "with the source hook absent the original function and animations remain normal");
    }

    if (argc == 3 && std::string(argv[1]) == "--reference") {
        std::ifstream input(argv[2]); nlohmann::json reference; input >> reference;
        for (const auto& row : reference.at("cases")) {
            fixture.Reset(); menuResult = reinterpret_cast<uintptr_t>(fixture.menu.data());
            const std::string name = row.at("case");
            if (name == "no-menu") menuResult = 0;
            if (name == "left-inactive") fixture.left[0x174 / 4] = 0;
            if (name == "left-missing") fixture.menu[0x194 / 4] = 0;
            if (name == "left-null-animation") fixture.leftChain = 0;
            if (name == "both-inactive") fixture.left[0x174 / 4] = fixture.right[0x174 / 4] = 0;
            g_original = FixtureOriginal; g_menu = FixtureGetter;
            const float duration = Call(row.at("enabled").get<bool>() ? AnimationHook : FixtureOriginal);
            const bool equal = duration == row.at("duration").get<float>() &&
                fixture.Rate(false) == row.at("leftRate").get<float>() && fixture.Rate(true) == row.at("rightRate").get<float>();
            check(equal, ("unchanged WFE emulator agrees with source: " + name).c_str());
        }
    }
    return failures ? 1 : 0;
}

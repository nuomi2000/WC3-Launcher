#include "../../dllloader/dllloader/AssistSourcePatches.cpp"
#include <array>
#include <iostream>

namespace {
using namespace WfeSourcePatches;
unsigned calls = 0;
uintptr_t observedPanel = 0, observedContext = 0, observedTimer = 0;
float observedDuration = 0;
bool canStart = true;
uint32_t observedEvent = 0, observedFlags = 0;
int __fastcall CanStartFixture(uintptr_t, uintptr_t) { return canStart; }
void __fastcall TimerFixture(uintptr_t timer, uintptr_t, float seconds, uint32_t event, uintptr_t panel, uint32_t flags) {
    observedTimer = timer; observedDuration = seconds; observedEvent = event;
    observedPanel = panel; observedFlags = flags;
}
__declspec(noinline) void __fastcall CountdownFixture(uintptr_t panel, uintptr_t, uintptr_t context) {
    ++calls; observedPanel = panel; observedContext = context;
    observedTimer = panel + 0x1DC; observedEvent = 3; observedFlags = 0;
    observedDuration = canStart ? 6.0f : 1.0f;
}
}
int main() {
    using namespace WfeSource;
    using namespace WfeSourcePatches;
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::cout << (ok ? "PASS " : "FAIL ") << name << '\n'; failures += !ok;
    };
    check(Initialize(WfeSettings{}) != nullptr && !g_installed, "source core patches refuse to start without Game.dll");
    auto invalid = WfeSettings{}; invalid.CooldownRefreshMs = 0;
    check(Initialize(invalid) != nullptr && !g_installed, "invalid assistance settings cannot install any source patch");
    const auto actual = LoadLibraryExW(L"../../../plugin/Game.dll", nullptr, DONT_RESOLVE_DLL_REFERENCES);
    const auto realImage = LoadedGame();
    check(actual && realImage.base && realImage.base == reinterpret_cast<uintptr_t>(actual),
        "read-only inspection identifies the real supplied 1.27a image");
    const auto entries = BuildPatches(WfeSettings{});
    bool allMatch = true;
    for (const auto& entry : entries) allMatch &= realImage.Code(entry.rva, entry.original);
    check(entries.size() == 6 && allMatch, "all three map checks and three latency getters match real 1.27a instructions");
    check(CountdownSignatures(realImage), "countdown and timer-call prologues match the real image without executing it");
    if (actual) FreeLibrary(actual);

    auto image = static_cast<BYTE*>(VirtualAlloc(nullptr, 0xC00000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!image) return 1;
    GameImage view{reinterpret_cast<uintptr_t>(image), 0xC00000};
    auto reset = [&]() { for (const auto& entry : entries) std::memcpy(image + entry.rva, entry.original.data(), entry.original.size()); };
    auto allOriginal = [&]() {
        bool ok = true; for (const auto& entry : entries) ok &= Memory::Matches(view.Address(entry.rva), entry.original); return ok;
    };
    IMAGE_DOS_HEADER dos{}; dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
    std::memcpy(image, &dos, sizeof(dos));
    IMAGE_NT_HEADERS32 nt{}; nt.Signature = IMAGE_NT_SIGNATURE; nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC; nt.OptionalHeader.SizeOfImage = view.size;
    std::memcpy(image + 0x100, &nt, sizeof(nt));
    check(InspectGame(reinterpret_cast<HMODULE>(image), MAKELONG(27,1), 52240).base == view.base &&
        !InspectGame(reinterpret_cast<HMODULE>(image), MAKELONG(26,1), 52240).base,
        "shared image gate accepts only the expected Warcraft version");
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64; std::memcpy(image + 0x100, &nt, sizeof(nt));
    check(!InspectGame(reinterpret_cast<HMODULE>(image), MAKELONG(27,1), 52240).base,
        "shared image gate rejects 64-bit headers");
    check(!view.Address(view.size, 1) && !Memory::Add(0xFFFFFFF0, 0x100) && !Memory::Range(1, 4),
        "out-of-image, overflowing and inaccessible addresses are rejected");
    auto off = WfeSettings{}; off.RemoveMapSizeLimit = false; off.DelayReduction = false;
    check(BuildPatches(off).empty(), "explicitly disabled map-size and delay options produce no instruction edits");
    reset(); OwnedPatches patches(entries);
    DWORD beforeProtection = 0; VirtualProtect(image, view.size, PAGE_EXECUTE_READ, &beforeProtection);
    check(patches.Install(view), "the complete source patch set installs on a validated executable fixture");
    MEMORY_BASIC_INFORMATION info{}; VirtualQuery(image + entries[0].rva, &info, sizeof(info));
    check(info.Protect == PAGE_EXECUTE_READ, "instruction writes restore the original page protection");
    bool patched = true; for (const auto& entry : entries) patched &= Memory::Matches(view.Address(entry.rva), entry.patched);
    check(patched && patches.Install(view), "source patch installation is complete and idempotent");
    check(patches.Restore(view) && allOriginal(), "owned map-size and delay patches restore byte for byte");
    VirtualProtect(image, view.size, PAGE_EXECUTE_READWRITE, &beforeProtection);
    reset(); image[entries.back().rva] = 0xCC; OwnedPatches rejected(entries);
    check(!rejected.Install(view) && Memory::Matches(view.Address(entries.front().rva), entries.front().original),
        "a mismatch at the last entry rejects all edits before changing the first");
    reset(); OwnedPatches clipped({{view.size - 1, {1,2}, {3,4}}});
    check(!clipped.Install(view) && allOriginal(), "a patch crossing the declared image boundary is rejected");
    OwnedPatches overlapping({{0x1000,{0,0},{1,1}},{0x1001,{0,0},{2,2}}});
    check(!overlapping.Install(view), "overlapping instruction patches are rejected before writing");
    std::memcpy(image + entries.front().rva, entries.front().patched.data(), entries.front().patched.size());
    OwnedPatches existing(entries);
    check(existing.Install(view) && !existing.Entries().front().owned && existing.Restore(view) &&
        Memory::Matches(view.Address(entries.front().rva), entries.front().patched),
        "an identical existing helper patch is accepted without claiming or restoring it");
    reset(); OwnedPatches competing(entries); const bool installed = competing.Install(view);
    image[entries[1].rva] = 0xCC;
    check(installed && !competing.Restore(view) && image[entries[1].rva] == 0xCC &&
        Memory::Matches(view.Address(entries[0].rva), entries[0].original) &&
        Memory::Matches(view.Address(entries.back().rva), entries.back().original),
        "restoration preserves a competing change and still restores every other owned patch");
    reset();
    // Execute ONLY first-party fixture leaf getters, never mapped game code.
    auto latency = reinterpret_cast<int(__cdecl*)()>(image + entries[3].rva);
    check(latency() == 100, "isolated latency fixture initially returns the native 100 ms");
    OwnedPatches latencyPatches(BuildPatches(WfeSettings{}));
    check(latencyPatches.Install(view) && latency() == 30 && latencyPatches.Restore(view) && latency() == 100,
        "source latency edit returns 30 ms and restoration returns the original value");

    const auto customSettings=WfeSettings::Parse(nlohmann::json::parse(R"({"LanDelayMs":321,"BattleNetDelayMs":432})"));
    OwnedPatches customLatency(BuildPatches(customSettings));
    const auto lan2=reinterpret_cast<int(__cdecl*)()>(image+entries[4].rva);
    const auto bnet=reinterpret_cast<int(__cdecl*)()>(image+entries[5].rva);
    check(customLatency.Install(view)&&latency()==321&&lan2()==321&&bnet()==432,
        "independent saved LAN and Battle.net values execute as full 32-bit latency getters");
    check(customLatency.Restore(view)&&latency()==100&&lan2()==100&&bnet()==250,"custom latency values restore all original getter results");

    // Renderer cases reproduce Graphics_SetBlpLimitRemoval's parent/child gates.
    std::array<uintptr_t, 128> renderer{}; renderer[0] = 0x12345678; renderer[0xB8 / 4] = 512;
    g_image = view; Memory::Write(view.Address(kRenderer), reinterpret_cast<uintptr_t>(renderer.data()));
    for (bool graphics : {false,true}) for (bool blp : {false,true}) {
        ReleaseRenderer(); renderer[0xB8 / 4] = 512;
        g_settings = WfeSettings{}; g_settings.Graphics = graphics; g_settings.RemoveBlpLimit = blp;
        RefreshRenderer();
        check(renderer[0xB8 / 4] == (graphics && blp ? 8192U : 512U),
            "source texture limit respects both graphics and BLP opt-outs");
    }
    {
        // Round 26 P1-09: runtime core fallback with Graphics=false must never lift texture cap even if RemoveBlpLimit=true
        ReleaseRenderer();
        renderer[0xB8 / 4] = 512;
        g_settings = WfeSettings{};
        g_settings.Graphics = false;
        g_settings.RemoveBlpLimit = true;
        g_settings.runtimeCoreFallback = true;
        RefreshRenderer();
        check(renderer[0xB8 / 4] == 512U && !g_renderer,
            "Round 26 P1-09 runtimeCoreFallback with Graphics=false never bypasses BLP texture cap opt-out");
        g_settings.runtimeCoreFallback = false;
    }
    g_settings.RemoveBlpLimit=false;renderer[0xB8/4]=4096;RefreshRenderer();check(renderer[0xB8/4]==4096&&!g_renderer,"a disabled texture feature preserves a preexisting third-party cap");g_settings.RemoveBlpLimit=true;renderer[0xB8/4]=512;RefreshRenderer();
    renderer[0xB8 / 4] = 4096; RefreshRenderer();
    check(renderer[0xB8 / 4] == 4096, "renderer refresh preserves a competing cap edit");
    ReleaseRenderer(); check(renderer[0xB8 / 4] == 4096 && !g_renderer,
        "renderer release does not undo a competing edit");
    renderer[0xB8 / 4] = 1024; RefreshRenderer(); ReleaseRenderer();
    check(renderer[0xB8 / 4] == 1024, "owned renderer limits restore the previous cap");
    Memory::Write(view.Address(kRenderer), uintptr_t(0)); RefreshRenderer();
    check(!g_renderer, "renderer destruction releases stale state without a write through a null pointer");

    std::array<uintptr_t, 256> panel{}; panel[0x168 / 4] = 0x12345678;
    g_settings = WfeSettings{};
    g_countdown = reinterpret_cast<Countdown>(CountdownFixture);
    g_canStart = reinterpret_cast<CanStart>(CanStartFixture); g_timerStart = reinterpret_cast<TimerStart>(TimerFixture);
    const auto object = reinterpret_cast<uintptr_t>(panel.data());
    CountdownHook(object, 0, 0x87654321);
    check(calls == 1 && observedPanel == object && observedContext == 0x87654321 && observedTimer == object + 0x1DC &&
        observedDuration == 6.1f && observedEvent == 3 && observedFlags == 0,
        "source countdown preserves original effects/context and reschedules the existing timer to 6.1 seconds");
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"GameStartDelaySeconds":12})"));CountdownHook(object,0,99);
    check(std::fabs(observedDuration-12.1f)<.00001f&&observedContext==99,"saved game-start delay updates the actual existing timer call");
    g_settings=WfeSettings{};
    canStart = false; CountdownHook(object, 0, 123);
    check(observedDuration == 1.0f && observedContext == 123,
        "a session without the original countdown permission keeps its original timer behavior");
    canStart = true; g_settings.DelayReduction = false; CountdownHook(object, 0, 456);
    check(observedDuration == 6.0f && observedContext == 456,
        "disabling source delay reduction keeps the vanilla countdown");
    panel[0x168 / 4] = 0; g_settings.DelayReduction = true; CountdownHook(object, 0, 789);
    check(observedDuration == 6.1f && observedContext == 789,
        "player/session index zero remains a valid countdown participant");
    panel[0x168 / 4] = 0x12345678;
    g_countdown = nullptr; g_canStart = nullptr; g_timerStart = nullptr;
    std::array<BYTE,32> original{}; std::memcpy(original.data(), reinterpret_cast<void*>(CountdownFixture), original.size());
    const bool hooked = InstallCountdown(reinterpret_cast<uintptr_t>(CountdownFixture),
        reinterpret_cast<CanStart>(CanStartFixture), reinterpret_cast<TimerStart>(TimerFixture));
    check(hooked, "install the real countdown detour on a first-party thiscall fixture");
    if (hooked) {
        Countdown volatile entry = reinterpret_cast<Countdown>(CountdownFixture);
        for (unsigned i=0;i<1000;++i) entry(object,i);
        check(observedContext == 999 && observedDuration == 6.1f,
            "1000 countdown trampoline calls preserve the stack context and floating-point timer argument");
        const bool detached = DetourTransactionBegin() == NO_ERROR && DetourUpdateThread(GetCurrentThread()) == NO_ERROR &&
            DetourDetach(reinterpret_cast<PVOID*>(&g_countdown), reinterpret_cast<PVOID>(CountdownHook)) == NO_ERROR &&
            DetourTransactionCommit() == NO_ERROR;
        check(detached && std::memcmp(original.data(), reinterpret_cast<void*>(CountdownFixture), original.size()) == 0,
            "countdown fixture teardown restores original instructions");
        if (!detached) return 1;
    }
    reset();OwnedPatches live(entries);check(live.Install(view),"live settings fixture owns the original source patch set");
    auto liveSettings=WfeSettings{};liveSettings.RemoveMapSizeLimit=false;liveSettings.LanDelayMs=321;
    {
        PatchReload candidate;
        check(candidate.Prepare(live,view,OwnedPatches(BuildPatches(liveSettings)))&&Memory::Matches(view.Address(0x845EE0),{0xB8,0x41,1,0,0,0xC3})&&Memory::Matches(view.Address(entries[0].rva),entries[0].original),"live patch transaction updates delay values above 255 while restoring disabled map-limit instructions");
    }
    bool rolledBack=true;for(const auto& entry:entries)rolledBack=rolledBack&&Memory::Matches(view.Address(entry.rva),entry.patched);
    check(rolledBack&&live.Entries().size()==entries.size(),"cancelling a prepared patch replacement restores old bytes and ownership together");
    {PatchReload candidate;check(candidate.Prepare(live,view,OwnedPatches(BuildPatches(liveSettings))),"live patch replacement can be retried after rollback");candidate.Commit();}
    check(live.Entries().size()==3&&live.Restore(view)&&allOriginal(),"committed settings own only the new patch set and restore vanilla bytes on final release");
    reset();image[entries[0].rva]=0xCC;OwnedPatches mismatch;
    {PatchReload candidate;check(!candidate.Prepare(mismatch,view,OwnedPatches(entries))&&image[entries[0].rva]==0xCC,"foreign instruction edits reject live replacement before any mutation");}
    g_countdown = nullptr; g_canStart = nullptr; g_timerStart = nullptr; g_image = {};
    VirtualFree(image, 0, MEM_RELEASE);
    return failures ? 1 : 0;
}

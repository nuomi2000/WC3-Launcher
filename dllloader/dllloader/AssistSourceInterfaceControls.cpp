#include "AssistSourceInterfaceControls.h"
#include "AssistSourceWindow.h"
#include "AssistSourceGameObjects.h"
#include "AssistSourceCommon.h"

namespace WfeSourceInterfaceControls {
namespace {
using namespace WfeSource;
using namespace WfeSource::Abi;
using Update = void(__thiscall*)(uintptr_t, uintptr_t, uintptr_t);
GameImage g_image;
Update g_update = nullptr; Unary g_hide = nullptr; NodeLookup g_node = nullptr;
DWORD g_thread = 0;
bool g_installed = false, g_active = false, g_processing = false;
struct Host { decltype(&GetCurrentThreadId) thread = GetCurrentThreadId; bool(*inGame)() = WfeSourceWindow::InGame; } g_host;

bool Owner() { return g_installed && g_thread && g_thread == g_host.thread(); }
bool Active() { return enabled && Owner() && g_active && g_host.inGame(); }
bool Current(uintptr_t self, uintptr_t unit, uintptr_t vt) { return Active() && Game::Ptr(self, 8) == unit && Game::Ptr(unit, 0) == vt; }
bool Hero(uintptr_t self, uintptr_t unit, uintptr_t vt) {
    if (!Game::ProbeU32(unit, 0x1F0) || Objects::ClassId(g_image, unit) != 0x2B773375 || !Current(self, unit, vt)) return false;
    return Current(self, unit, vt) && Game::ValidTagNode(Game::LookupNode(g_node, unit + 0xC)) && Game::IsHeroUnit(unit);
}
void __fastcall UpdateHook(uintptr_t self, uintptr_t, uintptr_t first, uintptr_t second) {
    if (!g_update) return;
    if (!Owner() || g_processing) { g_update(self, first, second); return; }
    Hooks::ScopedFlag guard(g_processing);
    g_update(self, first, second);
    if (!Active() || !Game::ProbeU32(self, 0xC)) return;
    const auto unit = Game::Ptr(self, 8), vt = Game::Ptr(unit, 0);
    if (!unit || !vt || !Hero(self, unit, vt) || !Current(self, unit, vt)) return;
    const auto tip = Game::Global(g_image, 0xBE6524);
    if (!Game::ProbeU32(tip, 0x14C) || !Game::IsVt(g_image, tip, 0x9949A0) ||
        Game::Ptr(tip, 0x124) != unit || !Game::U32(tip, 0x90) || !Game::U32(tip, 0x94)) return;
    if (Current(self, unit, vt) && g_hide) g_hide(tip);
}
const std::vector<BYTE> kHoverPrologue{ 0x55,0x8B,0xEC,0x6A,0xFF };
bool PlatformHoverSignature(const GameImage& image) {
    constexpr DWORD kHover = 0x374E60;
    auto checkWrapper = [](uintptr_t target, const GameImage&) {
        return Memory::Matches(target, {0x56,0x57,0xFF,0x74,0x24,0x10,0x8B,0x7C,0x24,0x10,0x8B,0xF1,0x57,0xFF,0x15}) &&
            Memory::Matches(target + 19, {0x8B,0x46,0x0C,0x85,0xC0,0x74,0x41});
    };
    return Sig::VerifyPlatformDetour(image, GetModuleHandleW(L"kkapi_local_plugin.dll"), kHover, 28, 5, kHoverPrologue, 26, 15, checkWrapper) &&
        Sig::CodePtr(image, kHover + 5, {0x68}, 0x8DC3E9) &&
        image.Code(kHover + 10, {0x64,0xA1,0,0,0,0,0x50,0x83,0xEC,0x10,0x53,0x56,0x57,0xA1}) &&
        Sig::PtrEq(image, kHover + 24, 0xB6A774, sizeof(uintptr_t));
}
bool Signatures(const GameImage& image) {
    return (image.Code(0x374E60, {0x55,0x8B,0xEC,0x6A,0xFF,0x68}) ||PlatformHoverSignature(image)) &&
        Sig::CheckCodes(image, {
            { 0x3750F0, {0xC2,8,0} }, { 0x37350, {0x53,0x56,0x8B,0x35} },
            { 0xB96B0, {0x57,0x8B,0xF9,0x83,0xBF,0x94,0,0,0,0} },
        }) && Sig::CheckPtrs(image, { { 0x9949A0 + 0x64, 0xB96B0 }, { 0x9949A0 + 0x6C, 0x3BC9F0 } });
}
bool Install() { return Hooks::AttachOne(g_update, UpdateHook); }
void Reset() { g_installed = g_active = g_processing = false; g_update = nullptr; g_hide = nullptr; g_node = nullptr; g_thread = 0; g_image = {}; }
}
void Entered() { if (Owner()) g_active = true; }
void Leaving() { if (Owner()) g_active = false; }
const char* Initialize(const WfeSettings& settings, const GameImage& image) {
    if (!settings.Valid()) return "Invalid source interface control settings";
    if (settings.InterfaceHeroOverheadTip) return nullptr;
    if (g_installed) return Owner() ? nullptr : "Source interface controls require the owning UI thread";
    if (!image.base || !Signatures(image)) return "Source hero-tip instructions do not match 1.27a";
    g_image = image; g_thread = g_host.thread();
    Game::Bind(g_update, image, 0x374E60); Game::Bind(g_hide, image, 0xB96B0); Game::Bind(g_node, image, 0x37350);
    if (!Install()) { Reset(); return "Source hero-tip hook installation failed"; }
    enabled = true; g_installed = true; Hooks::OnRollback(Reset); return nullptr;
}
}

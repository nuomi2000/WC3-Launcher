#include "AssistSourceFastMenu.h"
#include "AssistSourceCommon.h"
#include <limits>

namespace WfeSourceFastMenu {
namespace {
using namespace WfeSource;
constexpr DWORD kDuration = 0x2E9660, kMenuGetter = 0x2C0920;
using Duration = float(__fastcall*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using MenuGetter = uintptr_t(__cdecl*)();
Duration g_original = nullptr; MenuGetter g_menu = nullptr;
bool g_installed = false, g_enabled = true;
constexpr BYTE kDurationCode[] = { 0x55,0x8B,0xEC,0x83,0xEC,0x18,0x53,0x56,0x57,0x89,0x55,0xF0,0x8B,0xF9 };
constexpr BYTE kGetterStart[] = { 0x55,0x8B,0xEC,0x6A,0xFF,0x68 };
constexpr BYTE kGetterSeh[] = { 0x64,0xA1,0,0,0,0,0x50,0x83,0xEC,0x08 };

bool ReadWord(uintptr_t object, size_t offset, uintptr_t& value) { value = 0; return object && Memory::Read(Memory::Add(object, offset), value); }
void AcceleratePanel(uintptr_t menu, size_t offset) {
    uintptr_t panel = 0, anim = 0, fields[2]{};
    if (ReadWord(menu, offset, panel) && panel && Memory::Read(Memory::Add(panel, 0x174), fields) &&
        fields[0] && ReadWord(fields[1], 0, anim) && anim) Memory::Write(Memory::Add(anim, 0x190), 100.0f);
}
uintptr_t GetMenu() {
    if (!g_menu) return 0;
    __try { return g_menu(); } __except (Memory::Exception(GetExceptionCode())) { return 0; }
}
float __fastcall AnimationHook(uint32_t panel, uint32_t mode, uint32_t first, uint32_t second, uint32_t callback, uint32_t context) {
    const float duration = g_original ? g_original(panel, mode, first, second, callback, context) : 0.0f;
    const auto menu = g_enabled ? GetMenu() : 0;
    if (!menu) return duration;
    AcceleratePanel(menu, 0x194); AcceleratePanel(menu, 0x198);
    return 0.01f;
}
bool ReadVersion(HMODULE module, DWORD& ms, DWORD& ls) {
    wchar_t path[32768]{};
    const DWORD length = GetModuleFileNameW(module, path, _countof(path));
    DWORD ignored = 0, size = length && length < _countof(path) ? GetFileVersionInfoSizeW(path, &ignored) : 0;
    if (!size || size > 1024 * 1024) return false;
    std::vector<BYTE> data(size); VS_FIXEDFILEINFO* info = nullptr; UINT count = 0;
    if (!GetFileVersionInfoW(path, 0, size, data.data()) ||
        !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &count) ||
        count < sizeof(*info) || info->dwSignature != 0xFEEF04BD) return false;
    ms = info->dwFileVersionMS; ls = info->dwFileVersionLS; return true;
}
bool SupportedImage(HMODULE module, DWORD ms, DWORD ls) {
    if (ms != MAKELONG(27, 1) || ls != MAKELONG(52240, 0)) return false;
    const auto image = Sig::PlatformImage(module);
    if (!image.base || image.size < kDuration + sizeof(kDurationCode) || image.base > (std::numeric_limits<uintptr_t>::max)() - image.size) return false;
    return Game::Executable(image.base + kMenuGetter, 10 + sizeof(kGetterSeh)) &&
        Sig::Bytes(image.base + kDuration, kDurationCode, sizeof(kDurationCode)) &&
        Sig::Bytes(image.base + kMenuGetter, kGetterStart, sizeof(kGetterStart)) &&
        Sig::Bytes(image.base + kMenuGetter + 10, kGetterSeh, sizeof(kGetterSeh));
}
bool InstallAt(Duration target, MenuGetter menu) {
    if (g_installed) return true;
    if (!target || !menu) return false;
    g_original = target; g_menu = menu;
    if (!Hooks::AttachOne(g_original, AnimationHook)) { g_original = nullptr; g_menu = nullptr; return false; }
    g_installed = true;
    Hooks::OnRollback([] { g_installed = false; g_original = nullptr; g_menu = nullptr; });
    return true;
}
}
const char* PrepareReload(bool enabled) {
    if (!enabled || g_installed) return nullptr;
    if (const auto error = Initialize()) return error;
    g_enabled = false; return nullptr;
}
void PublishSettings(bool enabled) noexcept { g_enabled = enabled; }
const char* Initialize() {
    if (g_installed) return nullptr;
    if (GetModuleHandleW(L"WFEDll.dll") || GetModuleHandleW(L"WFE.mix")) return "Standalone WFE already loaded; source fast menu skipped";
    const HMODULE game = GetModuleHandleW(L"Game.dll"); DWORD ms = 0, ls = 0;
    if (!game || !ReadVersion(game, ms, ls) || !SupportedImage(game, ms, ls))
        return "Source fast menu requires Game.dll 1.27.0.52240 with original menu instructions";
    if (!Hooks::PinModule(&Initialize)) return "Cannot pin source fast menu";
    const auto base = reinterpret_cast<uintptr_t>(game);
    return InstallAt(reinterpret_cast<Duration>(base + kDuration), reinterpret_cast<MenuGetter>(base + kMenuGetter))
        ? nullptr : "Source fast menu hook transaction failed";
}
}

#include "AssistSourceRender.h"
#include "AssistSourceCommon.h"
#include "GameWindowControlsBridge.h"

namespace WfeSourceRender {
namespace {
using namespace WfeSource;
using Render = uint32_t(__fastcall*)(uintptr_t, uintptr_t);
Render g_render = nullptr;
void (*g_pulse)() = nullptr;
void (*g_before)() = nullptr;
DWORD g_thread = 0;
decltype(&GetCurrentThreadId) g_threadId = GetCurrentThreadId;
bool g_installed = false, g_dispatching = false;

bool Signatures(const GameImage& image) {
    return Sig::CodePtr(image, 0xE3770, {0x51,0x8B,0x0D}, 0xBC5420) &&
        image.Code(0xE3777, {0x8B,1,0xFF,0x50,0x44,0xB9,1,0,0,0});
}
uint32_t __fastcall RenderHook(uintptr_t first, uintptr_t second) {
    if (g_threadId() != g_thread || g_dispatching) return g_render ? g_render(first, second) : 0;
    Hooks::ScopedFlag guard(g_dispatching);
    GameWindowControlsBridge::OnFrameBoundary(1u);
    if (g_before) g_before();
    const auto result = g_render ? g_render(first, second) : 0;
    if (g_pulse) g_pulse();
    return result;
}
bool Install(uintptr_t target) { return Hooks::AttachTarget(g_render, target, RenderHook); }
}
const char* Initialize(void (*pulse)(), void (*before)()) {
    GameImage image;
    if (const auto err = Game::InitGate(pulse != nullptr || g_installed, g_installed, true, true, Signatures, &Initialize, image,
        "Source render initialization rejected")) return err;
    if (g_installed) return nullptr;
    g_pulse = pulse; g_before = before; g_thread = g_threadId();
    if (!Install(image.Address(0xE3770))) { g_pulse = g_before = nullptr; return "Source renderer hook installation failed"; }
    g_installed = true;
    Hooks::OnRollback([] { g_installed = false; g_render = nullptr; g_pulse = g_before = nullptr; g_thread = 0; });
    return nullptr;
}
}

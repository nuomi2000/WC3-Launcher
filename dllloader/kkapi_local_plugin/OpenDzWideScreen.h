#pragma once
// ============================================================================
// OpenDzWideScreen.h — Pure Open-Source C++17 DzEnableWideScreen & DzSetCustomFovFix
// Clean C-ABI coordination with GameOptWideScreen.cpp
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "../common/PeUtils.h"

namespace opendz_widescreen {

// Shared C-ABI struct exposed by kkapi_local_plugin.dll -> GameOptWideScreen.cpp
// so GameOptWideScreen defers cleanly when a map calls DzEnableWideScreen(true).
struct WideScreenSlots {
    const uint32_t* enableFlag;
    const uint32_t* trampolineSlot;
    const uint32_t* widthSlot;
    const uint32_t* heightSlot;
};

using CreateMatrixPerspectiveFovFn = void(__fastcall*)(float*, DWORD, float, float, float, float);

class WideScreenController {
public:
    void SetEnabled(bool enabled) noexcept {
        m_enabled.store(enabled ? 1u : 0u, std::memory_order_release);
        m_enableFlagWord = enabled ? 1u : 0u;
    }

    bool IsEnabled() const noexcept {
        return m_enabled.load(std::memory_order_acquire) != 0u;
    }

    void SetCustomFovFix(float value) noexcept {
        if (!std::isfinite(value) || value <= 0.0f || value > 10.0f) {
            m_customFovFix.store(1.0f, std::memory_order_release);
            return;
        }
        m_customFovFix.store(value, std::memory_order_release);
    }

    float GetCustomFovFix() const noexcept {
        return m_customFovFix.load(std::memory_order_acquire);
    }

    void UpdateClientDimensions(uint32_t width, uint32_t height) noexcept {
        if (width > 0u && height > 0u) {
            m_widthWord = width;
            m_heightWord = height;
        }
    }

    WideScreenSlots GetSlots() const noexcept {
        return { &m_enableFlagWord, &m_trampolineWord, &m_widthWord, &m_heightWord };
    }

    void ResetForMap() noexcept {
        SetEnabled(false);
        SetCustomFovFix(1.0f);
    }

    // Pure math helper for unit testing and projection hook execution
    void ApplyProjectionScale(float* matrix, uint32_t width, uint32_t height) const noexcept {
        if (!matrix || !IsEnabled() || width == 0u || height == 0u) return;
        const double aspect = static_cast<double>(width) / static_cast<double>(height);
        if (!std::isfinite(aspect) || aspect <= 0.0) return;
        const double fovScale = static_cast<double>(GetCustomFovFix());
        const double ratioFix = (4.0 / 3.0) / aspect;
        const float scaledX = static_cast<float>(static_cast<double>(matrix[0]) * ratioFix * fovScale);
        if (std::isfinite(scaledX) && scaledX > 0.0f) {
            matrix[0] = scaledX;
        }
    }

#if defined(_M_IX86)
    bool Install127aHook(HMODULE hGameDll, HWND(*hwndProvider)() noexcept) noexcept {
        if (m_installed.load(std::memory_order_acquire) || !hGameDll) return m_installed.load(std::memory_order_acquire);
        auto* base = reinterpret_cast<uint8_t*>(hGameDll);
        IMAGE_NT_HEADERS* nt = nullptr;
        size_t imageSize = 0u;
        if (!wc3_common::ValidatePeModule(base, &nt, &imageSize)) return false;

        // Verified 1.27a CreateMatrixPerspectiveFov RVA = 0x0D31D0 (same signature as yd_loader/Main.cpp)
        static constexpr uint32_t kRva127a = 0x0D31D0u;
        static constexpr uint8_t kSig127a[16] = {
            0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x51,
            0xF3, 0x0F, 0x10, 0x45, 0x0C, 0xF3, 0x0F, 0x59, 0xC0
        };
        if (kRva127a + sizeof(kSig127a) > imageSize) return false;
        uint8_t* target = base + kRva127a;
        if (std::memcmp(target, kSig127a, sizeof(kSig127a)) != 0) {
            // Another hook (e.g. GameOptWideScreen) may already have patched 0x0D31D0.
            // In that case, we still keep our clean C-ABI flag available and avoid double-patching raw prologues.
            return false;
        }

        constexpr size_t kStealLen = 6u; // push ebp; mov ebp, esp; and esp, -8
        auto* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 32u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!tramp) return false;
        std::memcpy(tramp, target, kStealLen);
        tramp[kStealLen] = 0xE9u;
        const intptr_t relBack = (target + kStealLen) - (tramp + kStealLen + 5u);
        std::memcpy(tramp + kStealLen + 1u, &relBack, 4u);

        DWORD oldProt = 0u;
        if (!VirtualProtect(tramp, 32u, PAGE_EXECUTE_READ, &oldProt)) {
            VirtualFree(tramp, 0u, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), tramp, kStealLen + 5u);

        s_instance = this;
        s_hwndProvider = hwndProvider;
        m_origFn.store(reinterpret_cast<CreateMatrixPerspectiveFovFn>(tramp), std::memory_order_release);
        m_trampolineWord = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(tramp));

        {
            wc3_common::ScopedVirtualProtect vp(target, kStealLen, PAGE_EXECUTE_READWRITE);
            if (vp.ok()) {
                target[0] = 0xE9u;
                const intptr_t relToHook = reinterpret_cast<uint8_t*>(&HookCreateMatrixPerspectiveFov) - (target + 5u);
                std::memcpy(target + 1u, &relToHook, 4u);
                target[5] = 0x90u;
                FlushInstructionCache(GetCurrentProcess(), target, kStealLen);
                m_installed.store(true, std::memory_order_release);
                return true;
            }
        }
        m_origFn.store(nullptr, std::memory_order_release);
        m_trampolineWord = 0u;
        VirtualFree(tramp, 0u, MEM_RELEASE);
        return false;
    }
#endif

private:
    static void __fastcall HookCreateMatrixPerspectiveFov(
        float* output, DWORD edx, float fovY, float aspect, float nearZ, float farZ) {
        WideScreenController* self = s_instance;
        CreateMatrixPerspectiveFovFn orig = self ? self->m_origFn.load(std::memory_order_acquire) : nullptr;
        if (!orig) return;
        orig(output, edx, fovY, aspect, nearZ, farZ);
        if (!self || !self->IsEnabled() || !output) return;

        uint32_t w = self->m_widthWord;
        uint32_t h = self->m_heightWord;
        if (s_hwndProvider) {
            const uint64_t now = ::GetTickCount64();
            const uint64_t last = self->m_lastDimTickMs.load(std::memory_order_relaxed);
            if (w == 0u || h == 0u || (now - last) >= 250ull) {
                self->m_lastDimTickMs.store(now, std::memory_order_relaxed);
                HWND hwnd = s_hwndProvider();
                RECT rc{};
                if (hwnd && IsWindow(hwnd) && GetClientRect(hwnd, &rc)) {
                    const int cw = rc.right - rc.left;
                    const int ch = rc.bottom - rc.top;
                    if (cw > 0 && ch > 0) {
                        w = static_cast<uint32_t>(cw);
                        h = static_cast<uint32_t>(ch);
                        self->UpdateClientDimensions(w, h);
                    }
                }
            }
        }
        self->ApplyProjectionScale(output, w, h);
    }

    std::atomic<bool> m_installed{ false };
    std::atomic<uint32_t> m_enabled{ 0u };
    std::atomic<float> m_customFovFix{ 1.0f };
    std::atomic<CreateMatrixPerspectiveFovFn> m_origFn{ nullptr };
    std::atomic<uint64_t> m_lastDimTickMs{ 0ull };
    uint32_t m_enableFlagWord = 0u;
    uint32_t m_trampolineWord = 0u;
    uint32_t m_widthWord = 1280u;
    uint32_t m_heightWord = 720u;

    static inline WideScreenController* s_instance = nullptr;
    static inline HWND(*s_hwndProvider)() noexcept = nullptr;
};

} // namespace opendz_widescreen

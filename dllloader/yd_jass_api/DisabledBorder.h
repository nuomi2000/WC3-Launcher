#pragma once
#include <windows.h>
#include <stdint.h>

static constexpr uint16_t k_ResIdDisabledBorder = 101u;
static constexpr size_t k_DisabledBorderBytes = 0x4000u;

inline const uint8_t* GetDisabledBorderPixels() noexcept {
    static const uint8_t* cached = []() -> const uint8_t* {
        HMODULE hMod = nullptr;
        if (!::GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&GetDisabledBorderPixels), &hMod) || !hMod) {
            return nullptr;
        }
        HRSRC hRes = ::FindResourceW(hMod, MAKEINTRESOURCEW(k_ResIdDisabledBorder), RT_RCDATA);
        if (!hRes || ::SizeofResource(hMod, hRes) != k_DisabledBorderBytes) return nullptr;
        HGLOBAL hMem = ::LoadResource(hMod, hRes);
        return hMem ? static_cast<const uint8_t*>(::LockResource(hMem)) : nullptr;
    }();
    return cached;
}

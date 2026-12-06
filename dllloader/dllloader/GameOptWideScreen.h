#pragma once
#include <Windows.h>
#include <atomic>
#include <cstdint>
// Shared projection owner; runtime changes never modify saved helper settings.
namespace WarcraftHelperWideScreen {
bool Available();
bool Enabled();
bool Toggle(uint32_t& previous,uint32_t& written);
// Tokens contain a revision; restore only if no other controller has written.
bool Restore(uint32_t original,uint32_t written,uint32_t* restored=nullptr);

// Header-only client-area cache fed by window hooks (WM_SIZE / WM_DISPLAYCHANGE /
// WM_DESTROY / 100ms timer) so CreateMatrixPerspectiveFov avoids per-draw Win32 calls.
namespace ClientCache {
inline std::atomic<HWND> hwnd{nullptr};
inline std::atomic<uint64_t> packedSize{0}; // high32=width, low32=height; 0 means unavailable
}
inline void NotifyClientSize(HWND window,int width,int height) noexcept {
    if(!window||width<=0||height<=0){
        if(!window||ClientCache::hwnd.load(std::memory_order_acquire)==window)
            ClientCache::packedSize.store(0,std::memory_order_release);
        return;
    }
    const uint64_t packed=(static_cast<uint64_t>(static_cast<uint32_t>(width))<<32)|
        static_cast<uint64_t>(static_cast<uint32_t>(height));
    ClientCache::packedSize.store(packed,std::memory_order_release);
    ClientCache::hwnd.store(window,std::memory_order_release);
}
inline void InvalidateClientSize(HWND window=nullptr) noexcept {
    if(!window||ClientCache::hwnd.load(std::memory_order_acquire)==window){
        ClientCache::hwnd.store(nullptr,std::memory_order_release);
        ClientCache::packedSize.store(0,std::memory_order_release);
    }
}
}

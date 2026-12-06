#include "GameOptCore.h"
#include "GameOptWideScreen.h"
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>

void (__fastcall* p_orgCreateMatrixPerspectiveFov)(float*, DWORD, float, float, float, float) = nullptr;

namespace WarcraftHelperWideScreen {
namespace {
std::atomic<bool> g_installed{false};
std::atomic<uint32_t> g_state{0};
std::atomic<HMODULE> g_platformCachedMod{nullptr};
std::atomic<const uint32_t*> g_platformFlag{nullptr};
std::atomic<const uint32_t*> g_platformTramp{nullptr};
std::atomic<const uint32_t*> g_platformWPtr{nullptr};
std::atomic<const uint32_t*> g_platformHPtr{nullptr};
// 0 = unresolved, 1 = resolved ok, 2 = resolved failed (negative cache)
std::atomic<uint8_t> g_platformResolveState{0};
std::atomic<bool> g_platformProbed{false};
std::atomic<DWORD> g_platformLastProbeTick{0};
std::atomic<uint32_t> g_platformResolveCalls{0};
HMODULE(WINAPI* g_platformModuleLookup)(LPCWSTR) = GetModuleHandleW;
SRWLOCK g_platformLock = SRWLOCK_INIT;

bool TryReadPlatformWideScreenSlots(
    const uint32_t* flag,
    const uint32_t* tramp,
    const uint32_t* wPtr,
    const uint32_t* hPtr) noexcept {
    if (!flag || !tramp || !wPtr || !hPtr) return false;
    __try {
        return (*flag != 0u) && (*tramp != 0u) && (*wPtr != 0u) && (*hPtr != 0u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void TryPinPlatformModule(HMODULE mod) noexcept {
    if (!mod || g_platformModuleLookup != GetModuleHandleW) return;
    HMODULE pinned = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(mod),
        &pinned);
}

void ResetPlatformWideScreenCache() noexcept {
    AcquireSRWLockExclusive(&g_platformLock);
    g_platformProbed.store(false, std::memory_order_release);
    g_platformLastProbeTick.store(0, std::memory_order_relaxed);
    g_platformResolveState.store(0, std::memory_order_release);
    g_platformCachedMod.store(nullptr, std::memory_order_release);
    g_platformFlag.store(nullptr, std::memory_order_release);
    g_platformTramp.store(nullptr, std::memory_order_relaxed);
    g_platformWPtr.store(nullptr, std::memory_order_relaxed);
    g_platformHPtr.store(nullptr, std::memory_order_relaxed);
    g_platformResolveCalls.store(0, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_platformLock);
}

bool ReadableRange(uintptr_t addr, size_t bytes) noexcept {
    if (!addr || !bytes) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const DWORD p = mbi.Protect & 0xFFu;
    if (p != PAGE_READONLY && p != PAGE_READWRITE && p != PAGE_WRITECOPY &&
        p != PAGE_EXECUTE_READ && p != PAGE_EXECUTE_READWRITE && p != PAGE_EXECUTE_WRITECOPY) {
        return false;
    }
    const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return end > addr && (end - addr) >= bytes;
}

// Detect whether kkapi_local_plugin's DzEnableWideScreen hook is actively overriding
// the projection matrix so GameOptWideScreen defers cleanly instead of fighting or double-scaling.
// Queries the open-source OpenDzAPI C-ABI export (OpenDzGetWideScreenSlots).
bool ResolvePlatformWideScreenSlots(
    HMODULE mod,
    const uint32_t*& outFlag,
    const uint32_t*& outTrampoline,
    const uint32_t*& outWidthPtr,
    const uint32_t*& outHeightPtr) noexcept {
    outFlag = outTrampoline = outWidthPtr = outHeightPtr = nullptr;
    if (!mod) return false;

    using OpenDzSlotsFn = uint32_t(__cdecl*)(const uint32_t**, const uint32_t**, const uint32_t**, const uint32_t**);
    if (auto fn = reinterpret_cast<OpenDzSlotsFn>(GetProcAddress(mod, "OpenDzGetWideScreenSlots"))) {
        const uint32_t *f = nullptr, *t = nullptr, *w = nullptr, *h = nullptr;
        if (fn(&f, &t, &w, &h) != 0u &&
            ReadableRange(reinterpret_cast<uintptr_t>(f), sizeof(uint32_t)) &&
            ReadableRange(reinterpret_cast<uintptr_t>(t), sizeof(uint32_t)) &&
            ReadableRange(reinterpret_cast<uintptr_t>(w), sizeof(uint32_t)) &&
            ReadableRange(reinterpret_cast<uintptr_t>(h), sizeof(uint32_t))) {
            outFlag = f;
            outTrampoline = t;
            outWidthPtr = w;
            outHeightPtr = h;
            return true;
        }
    }

    return false;
}

bool PlatformWideScreenActive() noexcept {
    // Fast lock-free path once kkapi_local_plugin.dll is resolved and pinned natively (INV-06 safe).
    if (g_platformModuleLookup == GetModuleHandleW &&
        g_platformResolveState.load(std::memory_order_acquire) == 1u) {
        const uint32_t* flag = g_platformFlag.load(std::memory_order_acquire);
        const uint32_t* tramp = g_platformTramp.load(std::memory_order_relaxed);
        const uint32_t* wPtr = g_platformWPtr.load(std::memory_order_relaxed);
        const uint32_t* hPtr = g_platformHPtr.load(std::memory_order_relaxed);
        return TryReadPlatformWideScreenSlots(flag, tramp, wPtr, hPtr);
    }
    const DWORD now = GetTickCount();
    {
        AcquireSRWLockShared(&g_platformLock);
        const bool fresh = g_platformProbed.load(std::memory_order_acquire) &&
            static_cast<DWORD>(now - g_platformLastProbeTick.load(std::memory_order_relaxed)) < 1000u;
        if (fresh) {
            const uint8_t state = g_platformResolveState.load(std::memory_order_acquire);
            const uint32_t* flag = state == 1u ? g_platformFlag.load(std::memory_order_acquire) : nullptr;
            const uint32_t* tramp = state == 1u ? g_platformTramp.load(std::memory_order_relaxed) : nullptr;
            const uint32_t* wPtr = state == 1u ? g_platformWPtr.load(std::memory_order_relaxed) : nullptr;
            const uint32_t* hPtr = state == 1u ? g_platformHPtr.load(std::memory_order_relaxed) : nullptr;
            ReleaseSRWLockShared(&g_platformLock);
            return state == 1u && TryReadPlatformWideScreenSlots(flag, tramp, wPtr, hPtr);
        }
        ReleaseSRWLockShared(&g_platformLock);
    }

    const HMODULE mod = g_platformModuleLookup ? g_platformModuleLookup(L"kkapi_local_plugin.dll") : nullptr;
    const uint32_t* flag = nullptr;
    const uint32_t* tramp = nullptr;
    const uint32_t* wPtr = nullptr;
    const uint32_t* hPtr = nullptr;
    uint8_t state = 0u;

    AcquireSRWLockExclusive(&g_platformLock);
    if (!mod) {
        if (g_platformCachedMod.load(std::memory_order_acquire) != nullptr) {
            g_platformResolveState.store(0u, std::memory_order_release);
            g_platformFlag.store(nullptr, std::memory_order_release);
            g_platformTramp.store(nullptr, std::memory_order_relaxed);
            g_platformWPtr.store(nullptr, std::memory_order_relaxed);
            g_platformHPtr.store(nullptr, std::memory_order_relaxed);
            g_platformCachedMod.store(nullptr, std::memory_order_release);
        }
        g_platformLastProbeTick.store(now, std::memory_order_relaxed);
        g_platformProbed.store(true, std::memory_order_release);
        ReleaseSRWLockExclusive(&g_platformLock);
        return false;
    }

    state = g_platformResolveState.load(std::memory_order_acquire);
    if (g_platformCachedMod.load(std::memory_order_acquire) != mod || state == 0u) {
        g_platformResolveState.store(0u, std::memory_order_release);
        const uint32_t* f = nullptr;
        const uint32_t* t = nullptr;
        const uint32_t* w = nullptr;
        const uint32_t* h = nullptr;
        g_platformResolveCalls.fetch_add(1u, std::memory_order_relaxed);
        if (ResolvePlatformWideScreenSlots(mod, f, t, w, h)) {
            TryPinPlatformModule(mod);
            g_platformTramp.store(t, std::memory_order_relaxed);
            g_platformWPtr.store(w, std::memory_order_relaxed);
            g_platformHPtr.store(h, std::memory_order_relaxed);
            g_platformFlag.store(f, std::memory_order_release);
            g_platformCachedMod.store(mod, std::memory_order_release);
            g_platformResolveState.store(1u, std::memory_order_release);
            state = 1u;
        } else {
            // Negative-cache mismatched modules so we never repeat export resolution
            // or VirtualQuery checks on every projection call.
            g_platformFlag.store(nullptr, std::memory_order_release);
            g_platformTramp.store(nullptr, std::memory_order_relaxed);
            g_platformWPtr.store(nullptr, std::memory_order_relaxed);
            g_platformHPtr.store(nullptr, std::memory_order_relaxed);
            g_platformCachedMod.store(mod, std::memory_order_release);
            g_platformResolveState.store(2u, std::memory_order_release);
            state = 2u;
        }
    }
    g_platformLastProbeTick.store(now, std::memory_order_relaxed);
    g_platformProbed.store(true, std::memory_order_release);
    if (state == 1u) {
        flag = g_platformFlag.load(std::memory_order_acquire);
        tramp = g_platformTramp.load(std::memory_order_relaxed);
        wPtr = g_platformWPtr.load(std::memory_order_relaxed);
        hPtr = g_platformHPtr.load(std::memory_order_relaxed);
    }
    ReleaseSRWLockExclusive(&g_platformLock);

    return state == 1u && TryReadPlatformWideScreenSlots(flag, tramp, wPtr, hPtr);
}

bool Next(uint32_t state, bool enabled, uint32_t& next) {
    if (state > (std::numeric_limits<uint32_t>::max)() - 2) return false;
    next = ((state & ~1u) + 2) | (enabled ? 1u : 0u);
    return true;
}
}

bool Available() { return g_installed.load(std::memory_order_acquire); }
bool Enabled() { return (g_state.load(std::memory_order_acquire) & 1u) != 0; }

bool Toggle(uint32_t& previous, uint32_t& written) {
    if (!Available()) return false;
    auto state = g_state.load(std::memory_order_acquire);
    uint32_t next = 0;
    do {
        // Reserve the final revision (0xFFFFFFFE/0xFFFFFFFF) exclusively for paired Restore().
        if (state > (std::numeric_limits<uint32_t>::max)() - 4) return false;
        if (!Next(state, !(state & 1u), next)) return false;
    } while (!g_state.compare_exchange_weak(state, next, std::memory_order_acq_rel, std::memory_order_acquire));
    previous = state;
    written = next;
    return true;
}

bool Restore(uint32_t original, uint32_t written, uint32_t* restored) {
    if (!Available()) return false;
    uint32_t next = 0;
    if (!Next(written, (original & 1u) != 0, next) ||
        !g_state.compare_exchange_strong(written, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return false;
    }
    if (restored) *restored = next;
    return true;
}
}

void __fastcall CreateMatrixPerspectiveFov(float* output, DWORD edx, float fovY, float aspect, float nearZ, float farZ) {
    const auto native = [&] {
        if (p_orgCreateMatrixPerspectiveFov) p_orgCreateMatrixPerspectiveFov(output, edx, fovY, aspect, nearZ, farZ);
    };
    if (!WarcraftHelperWideScreen::Enabled() || WarcraftHelperWideScreen::PlatformWideScreenActive()) { native(); return; }
    if (!output) return;
    if (!std::isfinite(fovY) || !std::isfinite(aspect) || !std::isfinite(nearZ) || !std::isfinite(farZ) ||
        fovY <= 0 || aspect <= 0 || nearZ <= 0 || farZ <= nearZ) {
        native();
        return;
    }
    int64_t width = 0, height = 0;
    if (WarcraftHelperWideScreen::ClientCache::hwnd.load(std::memory_order_acquire) != nullptr) {
        const uint64_t packed = WarcraftHelperWideScreen::ClientCache::packedSize.load(std::memory_order_acquire);
        width = static_cast<int64_t>(static_cast<uint32_t>(packed >> 32));
        height = static_cast<int64_t>(static_cast<uint32_t>(packed & 0xFFFFFFFFu));
    } else {
        RECT rect{};
        if (!GetClientRect(GetGameInstance()->GetGameWindow(), &rect)) {
            native();
            return;
        }
        width = static_cast<int64_t>(rect.right) - rect.left;
        height = static_cast<int64_t>(rect.bottom) - rect.top;
    }
    if (width <= 0 || height <= 0) { native(); return; }
    // 4-slot thread_local projection cache (WC3 calls CreateMatrixPerspectiveFov 3-15+ times/frame with identical params)
    struct ProjCacheEntry {
        int64_t w = 0, h = 0;
        uint32_t fovBits = 0, aspBits = 0, nearBits = 0, farBits = 0;
        float xScale = 0, yScale = 0, depth = 0, zOffset = 0;
        bool valid = false;
    };
    static thread_local ProjCacheEntry s_cache[4]{};
    static thread_local unsigned s_nextSlot = 0u;
    uint32_t fovBits = 0, aspBits = 0, nearBits = 0, farBits = 0;
    std::memcpy(&fovBits, &fovY, sizeof(fovBits));
    std::memcpy(&aspBits, &aspect, sizeof(aspBits));
    std::memcpy(&nearBits, &nearZ, sizeof(nearBits));
    std::memcpy(&farBits, &farZ, sizeof(farBits));
    for (const auto& e : s_cache) {
        if (e.valid && e.w == width && e.h == height &&
            e.fovBits == fovBits && e.aspBits == aspBits && e.nearBits == nearBits && e.farBits == farBits) {
            std::memset(output, 0, sizeof(float) * 16u);
            output[0] = e.xScale;
            output[5] = e.yScale;
            output[10] = e.depth;
            output[11] = 1.0f;
            output[14] = e.zOffset;
            return;
        }
    }
    const double multiplier = static_cast<double>(width) / height * 0.75;
    const double tangent = std::tan(static_cast<double>(fovY) * 0.5 / std::sqrt(static_cast<double>(aspect) * aspect + 1.0));
    const float yScale = static_cast<float>(1.0 / tangent);
    const float xScale = static_cast<float>(1.0 / (tangent * aspect * multiplier));
    const float depth = static_cast<float>((static_cast<double>(nearZ) + farZ) / (static_cast<double>(farZ) - nearZ));
    const float zOffset = static_cast<float>(-2.0 * nearZ * farZ / (static_cast<double>(farZ) - nearZ));
    if (!std::isfinite(xScale) || !std::isfinite(yScale) || !std::isfinite(depth) || !std::isfinite(zOffset) || xScale <= 0 || yScale <= 0) {
        native();
        return;
    }
    s_cache[s_nextSlot & 3u] = { width, height, fovBits, aspBits, nearBits, farBits, xScale, yScale, depth, zOffset, true };
    ++s_nextSlot;
    std::memset(output, 0, sizeof(float) * 16u);
    output[0] = xScale;
    output[5] = yScale;
    output[10] = depth;
    output[11] = 1;
    output[14] = zOffset;
}

void WideScreen::Start() {
    using namespace WarcraftHelperWideScreen;
    if (Available()) return;
    const auto* config = GetConfig();
    if (!config->m_wideScreen && !config->m_runtimeWideScreenToggle) return;
    DWORD offset = GetGameInstance()->GetGameDllBase();
    if (!offset) return;
    switch (GetGameInstance()->GetGameVersion()) {
    case Version::v120e: offset += 0x0DBD40; break;
    case Version::v124e: offset += 0x7B6E90; break;
    case Version::v126a: offset += 0x7B66F0; break;
    case Version::v127a: offset += 0x0D31D0; break;
    case Version::v127b: offset += 0x126E30; break;
    default: return;
    }
    g_state.store(config->m_wideScreen ? 1u : 0u, std::memory_order_release);
    try {
        Game::InlineHook(reinterpret_cast<void*>(offset), reinterpret_cast<void*>(CreateMatrixPerspectiveFov), reinterpret_cast<void*&>(p_orgCreateMatrixPerspectiveFov));
        g_installed.store(true, std::memory_order_release);
    } catch (...) {
        p_orgCreateMatrixPerspectiveFov = nullptr;
        g_state.store(0, std::memory_order_release);
        throw;
    }
}

void WideScreen::Stop() {}

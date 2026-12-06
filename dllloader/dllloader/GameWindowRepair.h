#pragma once
#include <Windows.h>
#include <cstdint>
#include <climits>
#include <cstring>

namespace GameWindowRepair {
// Optional test overrides for 1.27a zero-flicker font cache reset and async timer delay.
inline uintptr_t g_gameBaseOverride = 0;
inline DWORD g_gameSizeOverride = 0;
inline UINT g_asyncRestoreDelayMs = 65u;

namespace Detail {
constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD kWritable = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD kExecutable = PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

constexpr DWORD kMinGameImageSize = 0xBF0000u;
constexpr DWORD kGxuFontWindowSizeChangedRva = 0xCF660u;
constexpr DWORD kFontRebuildCallSiteRva = 0x9B4D9u;
// Offset +6 skips any 5/6-byte Detours JMP prologue installed on Game.dll+0x153710.
constexpr DWORD kGameWndProcBodyRva = 0x153716u;
constexpr DWORD kGameWndProcSizeStoreRva = 0x15390Fu;
constexpr DWORD kLastFontRectRva = 0xBBA220u;
constexpr DWORD kLastFontRectInitRva = 0xBBA230u;
constexpr DWORD kPendingSizeRva = 0xBDAA1Cu;

inline bool Range(uintptr_t address, size_t length, DWORD access) {
    if (!address || !length) return false;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(info.Protect & access)) {
        return false;
    }
    const auto start = reinterpret_cast<uintptr_t>(info.BaseAddress);
    return address >= start && (address - start) < info.RegionSize && length <= (info.RegionSize - (address - start));
}

inline int MemoryFilter(DWORD code) {
    return (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR)
        ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

template<class T>
inline bool Read(uintptr_t address, T& value) {
    if (!Range(address, sizeof(T), kReadable)) return false;
    __try {
        std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
        return true;
    } __except (MemoryFilter(GetExceptionCode())) {
        return false;
    }
}

template<class T>
inline bool Write(uintptr_t address, const T& value) {
    if (!Range(address, sizeof(T), kWritable)) return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(T));
        return true;
    } __except (MemoryFilter(GetExceptionCode())) {
        return false;
    }
}

inline bool MatchesCode(uintptr_t address, const BYTE* expected, size_t length) {
    if (!expected || !length || !Range(address, length, kExecutable)) return false;
    __try {
        return std::memcmp(reinterpret_cast<const void*>(address), expected, length) == 0;
    } __except (MemoryFilter(GetExceptionCode())) {
        return false;
    }
}

inline bool MatchesCodeUint32(uintptr_t address, uint32_t expected) {
    if (!Range(address, sizeof(uint32_t), kExecutable)) return false;
    uint32_t actual = 0;
    __try {
        std::memcpy(&actual, reinterpret_cast<const void*>(address), sizeof(actual));
    } __except (MemoryFilter(GetExceptionCode())) {
        return false;
    }
    return actual == expected;
}

inline bool ResolveGameImage(uintptr_t& outBase, DWORD& outSize) {
    if (g_gameBaseOverride && g_gameSizeOverride >= kMinGameImageSize) {
        if (g_gameSizeOverride > (UINTPTR_MAX - g_gameBaseOverride)) return false;
        outBase = g_gameBaseOverride;
        outSize = g_gameSizeOverride;
        return true;
    }
    const HMODULE module = GetModuleHandleW(L"Game.dll");
    if (!module) return false;
    const auto base = reinterpret_cast<uintptr_t>(module);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS32 nt{};
    if (!Read(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0x100000 ||
        !Read(base + static_cast<size_t>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) ||
        nt.OptionalHeader.SizeOfImage < kMinGameImageSize ||
        nt.OptionalHeader.SizeOfImage > (UINTPTR_MAX - base)) {
        return false;
    }
    outBase = base;
    outSize = nt.OptionalHeader.SizeOfImage;
    return true;
}

inline bool Matches127aFontSignatures(uintptr_t base, DWORD size) {
    if (!base || size < kMinGameImageSize) return false;
    static constexpr BYTE kFontEntryPrefix[] = { 0x55, 0x8B, 0xEC, 0xA1 };
    static constexpr BYTE kFontEntryMid[] = {
        0x83, 0xEC, 0x20, 0xA8, 0x01, 0x75, 0x12, 0x83, 0xC8, 0x01, 0x0F, 0x57, 0xC0, 0xA3
    };
    static constexpr BYTE kFontEntryStore[] = { 0x0F, 0x11, 0x05 };
    static constexpr BYTE kCallSiteBytes[] = {
        0xE8, 0x82, 0x41, 0x03, 0x00, 0xE8, 0x9D, 0xE4, 0xFF, 0xFF, 0x85, 0xC0
    };
    static constexpr BYTE kWndProcBodyBytes[] = {
        0x53, 0x56, 0x8B, 0x75, 0x08, 0x8B, 0xD9, 0x57, 0x8B, 0xFA, 0x83, 0xFF, 0x1C
    };
    static constexpr BYTE kSizeStorePrefix[] = { 0x8B, 0x45, 0x0C, 0xA3 };
    static constexpr BYTE kSizeStoreSuffix[] = { 0xE9, 0x5B, 0xFE, 0xFF, 0xFF };

    const uint32_t initAddr = static_cast<uint32_t>(base + kLastFontRectInitRva);
    const uint32_t rectAddr = static_cast<uint32_t>(base + kLastFontRectRva);
    const uint32_t pendingSizeAddr = static_cast<uint32_t>(base + kPendingSizeRva);

    const uintptr_t fontFn = base + kGxuFontWindowSizeChangedRva;
    if (!MatchesCode(fontFn, kFontEntryPrefix, sizeof(kFontEntryPrefix)) ||
        !MatchesCodeUint32(fontFn + 0x04, initAddr) ||
        !MatchesCode(fontFn + 0x08, kFontEntryMid, sizeof(kFontEntryMid)) ||
        !MatchesCodeUint32(fontFn + 0x16, initAddr) ||
        !MatchesCode(fontFn + 0x1A, kFontEntryStore, sizeof(kFontEntryStore)) ||
        !MatchesCodeUint32(fontFn + 0x1D, rectAddr)) {
        return false;
    }
    if (!MatchesCode(base + kFontRebuildCallSiteRva, kCallSiteBytes, sizeof(kCallSiteBytes))) return false;
    if (!MatchesCode(base + kGameWndProcBodyRva, kWndProcBodyBytes, sizeof(kWndProcBodyBytes))) return false;
    const uintptr_t sizeStore = base + kGameWndProcSizeStoreRva;
    if (!MatchesCode(sizeStore, kSizeStorePrefix, sizeof(kSizeStorePrefix)) ||
        !MatchesCodeUint32(sizeStore + 0x04, pendingSizeAddr) ||
        !MatchesCode(sizeStore + 0x08, kSizeStoreSuffix, sizeof(kSizeStoreSuffix))) {
        return false;
    }
    return Range(base + kLastFontRectRva, 20u, kWritable);
}

inline void DefaultDispatchSize(HWND window, int width, int height) {
    SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(width, height));
}
} // namespace Detail

// 1.27a zero-flicker font cache invalidation: zeroes s_lastFontRect (Game+0xBBA220)
// so the next same-size WM_SIZE always rebuilds all GxuFont textures without resizing the window.
inline bool TryResetNativeFontCache() {
    uintptr_t base = 0;
    DWORD size = 0;
    if (!Detail::ResolveGameImage(base, size) || !Detail::Matches127aFontSignatures(base, size)) {
        return false;
    }
    uint32_t initFlag = 0;
    if (!Detail::Read(base + Detail::kLastFontRectInitRva, initFlag)) return false;
    if ((initFlag & 1u) != 0u) {
        const float zeroRect[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (!Detail::Write(base + Detail::kLastFontRectRva, zeroRect)) return false;
    }
    return true;
}

inline bool TryApplyZeroFlicker(HWND gameWindow, void(*dispatchSize)(HWND, int, int) = nullptr) {
    if (!gameWindow || !IsWindow(gameWindow)) return false;
    RECT client{};
    if (!GetClientRect(gameWindow, &client)) return false;
    const int cw = client.right - client.left;
    const int ch = client.bottom - client.top;
    if (cw <= 0 || ch <= 0 || cw > 0xFFFF || ch > 0xFFFF) return false;
    if (!TryResetNativeFontCache()) return false;
    if (dispatchSize) dispatchSize(gameWindow, cw, ch);
    else Detail::DefaultDispatchSize(gameWindow, cw, ch);
    return true;
}

// Two-phase asynchronous fallback for non-1.27a images: keeps the +1px size across at least
// one game frame (~65ms) so OsPollEvent consumes the changed size before restoring.
struct AsyncRepair {
    bool active = false;
    bool maximizedSizeOnly = false;
    HWND modeWindow = nullptr;
    HWND gameWindow = nullptr;
    RECT originalRect{};
    RECT writtenRect{};
    LONG_PTR style = 0;
    LONG_PTR exStyle = 0;
    int origClientW = 0;
    int origClientH = 0;
    UINT_PTR timerId = 0;
    DWORD ownerThread = 0;
    bool(*currentMode)(HWND) = nullptr;
    void(*dispatchSize)(HWND, int, int) = nullptr;
    void(*onFinished)(bool) = nullptr;
};

inline void CancelAsync(AsyncRepair& state) noexcept {
    if (state.timerId && state.ownerThread == GetCurrentThreadId()) {
        KillTimer(nullptr, state.timerId);
    }
    state = {};
}

inline bool BeginAsync(
    AsyncRepair& state,
    HWND modeWindow,
    HWND gameWindow,
    bool(*currentMode)(HWND),
    TIMERPROC timerProc,
    void(*dispatchSize)(HWND, int, int) = nullptr,
    void(*onFinished)(bool) = nullptr) {
    if (state.active || !currentMode || !currentMode(modeWindow) || !gameWindow || !IsWindow(gameWindow)) {
        return false;
    }
    RECT original{};
    if (!GetWindowRect(modeWindow, &original)) return false;
    const int64_t width = int64_t(original.right) - original.left;
    const int64_t height = int64_t(original.bottom) - original.top;
    if (width <= 0 || width >= INT_MAX || height <= 0 || height > INT_MAX) return false;

    const auto style = GetWindowLongPtrW(modeWindow, GWL_STYLE);
    const auto extended = GetWindowLongPtrW(modeWindow, GWL_EXSTYLE);
    RECT modeClient{}, gameClient{};
    const int modeCw = GetClientRect(modeWindow, &modeClient) ? (modeClient.right - modeClient.left) : 0;
    const int modeCh = GetClientRect(modeWindow, &modeClient) ? (modeClient.bottom - modeClient.top) : 0;
    const int gameCw = GetClientRect(gameWindow, &gameClient) ? (gameClient.right - gameClient.left) : 0;
    const int gameCh = GetClientRect(gameWindow, &gameClient) ? (gameClient.bottom - gameClient.top) : 0;

    const auto sendSize = dispatchSize ? dispatchSize : Detail::DefaultDispatchSize;
    const UINT delayMs = g_asyncRestoreDelayMs ? g_asyncRestoreDelayMs : 1u;

    // Guard against synchronous WndProc reentrancy during sendSize / SetWindowPos.
    state.active = true;
    bool committed = false;
    struct ActiveGuard {
        AsyncRepair& s;
        bool& ok;
        ~ActiveGuard() noexcept { if (!ok) s.active = false; }
    } activeGuard{state, committed};

    // WS_MAXIMIZE windows have SetWindowPos(w+1) clamped by Windows; send two-phase WM_SIZE instead.
    if (IsZoomed(modeWindow) || (style & WS_MAXIMIZE)) {
        if (gameCw <= 0 || gameCw >= 0xFFFF || gameCh <= 0 || gameCh > 0xFFFF) return false;
        sendSize(gameWindow, gameCw + 1, gameCh);
        if (!currentMode(modeWindow) || !IsWindow(gameWindow) ||
            GetWindowLongPtrW(modeWindow, GWL_STYLE) != style ||
            GetWindowLongPtrW(modeWindow, GWL_EXSTYLE) != extended) {
            return false;
        }
        const UINT_PTR tid = timerProc ? SetTimer(nullptr, 0, delayMs, timerProc) : 0;
        if (!tid) {
            sendSize(gameWindow, gameCw, gameCh);
            if (onFinished) onFinished(true);
            return true;
        }
        committed = true;
        state.maximizedSizeOnly = true;
        state.modeWindow = modeWindow;
        state.gameWindow = gameWindow;
        state.originalRect = original;
        state.writtenRect = original;
        state.style = style;
        state.exStyle = extended;
        state.origClientW = gameCw;
        state.origClientH = gameCh;
        state.timerId = tid;
        state.ownerThread = GetCurrentThreadId();
        state.currentMode = currentMode;
        state.dispatchSize = dispatchSize;
        state.onFinished = onFinished;
        return true;
    }

    if (!SetWindowPos(modeWindow, nullptr, 0, 0, static_cast<int>(width + 1), static_cast<int>(height),
                      SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) {
        return false;
    }
    RECT actual{}, written = original;
    ++written.right;
    // Native resize callbacks may replace or deliberately change the window.
    if (!currentMode(modeWindow) || !GetWindowRect(modeWindow, &actual) || !EqualRect(&actual, &written) ||
        GetWindowLongPtrW(modeWindow, GWL_STYLE) != style || GetWindowLongPtrW(modeWindow, GWL_EXSTYLE) != extended) {
        return false;
    }
    if (modeWindow != gameWindow && IsWindow(gameWindow) && modeCw > 0 && modeCw < INT_MAX && modeCh > 0) {
        SetWindowPos(gameWindow, nullptr, 0, 0, modeCw + 1, modeCh, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    const UINT_PTR tid = timerProc ? SetTimer(nullptr, 0, delayMs, timerProc) : 0;
    if (!tid) {
        const bool restored = SetWindowPos(modeWindow, nullptr, 0, 0, static_cast<int>(width), static_cast<int>(height),
                                           SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
        if (restored && modeWindow != gameWindow && IsWindow(gameWindow) && modeCw > 0 && modeCh > 0) {
            SetWindowPos(gameWindow, nullptr, 0, 0, modeCw, modeCh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        if (onFinished) onFinished(restored);
        return restored;
    }

    committed = true;
    state.maximizedSizeOnly = false;
    state.modeWindow = modeWindow;
    state.gameWindow = gameWindow;
    state.originalRect = original;
    state.writtenRect = written;
    state.style = style;
    state.exStyle = extended;
    state.origClientW = modeCw;
    state.origClientH = modeCh;
    state.timerId = tid;
    state.ownerThread = GetCurrentThreadId();
    state.currentMode = currentMode;
    state.dispatchSize = dispatchSize;
    state.onFinished = onFinished;
    return true;
}

inline bool CompleteAsync(AsyncRepair& state, UINT_PTR firedTimer) {
    if (!state.active || (firedTimer && state.timerId && firedTimer != state.timerId)) {
        if (firedTimer) KillTimer(nullptr, firedTimer);
        return false;
    }
    const AsyncRepair s = state;
    if (s.timerId) KillTimer(nullptr, s.timerId);
    state = {};

    if (!s.currentMode || !s.currentMode(s.modeWindow) || !IsWindow(s.gameWindow)) {
        if (s.onFinished) s.onFinished(false);
        return false;
    }

    if (s.maximizedSizeOnly) {
        if (GetWindowLongPtrW(s.modeWindow, GWL_STYLE) != s.style ||
            GetWindowLongPtrW(s.modeWindow, GWL_EXSTYLE) != s.exStyle) {
            if (s.onFinished) s.onFinished(false);
            return false;
        }
        const auto sendSize = s.dispatchSize ? s.dispatchSize : Detail::DefaultDispatchSize;
        sendSize(s.gameWindow, s.origClientW, s.origClientH);
        if (s.onFinished) s.onFinished(true);
        return true;
    }

    RECT actual{};
    if (!GetWindowRect(s.modeWindow, &actual) || !EqualRect(&actual, &s.writtenRect) ||
        GetWindowLongPtrW(s.modeWindow, GWL_STYLE) != s.style ||
        GetWindowLongPtrW(s.modeWindow, GWL_EXSTYLE) != s.exStyle) {
        if (s.onFinished) s.onFinished(false);
        return false;
    }
    const int origW = static_cast<int>(int64_t(s.originalRect.right) - s.originalRect.left);
    const int origH = static_cast<int>(int64_t(s.originalRect.bottom) - s.originalRect.top);
    const bool restored = SetWindowPos(s.modeWindow, nullptr, 0, 0, origW, origH,
                                       SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    if (restored && s.modeWindow != s.gameWindow && IsWindow(s.gameWindow) && s.origClientW > 0 && s.origClientH > 0) {
        SetWindowPos(s.gameWindow, nullptr, 0, 0, s.origClientW, s.origClientH,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (s.onFinished) s.onFinished(restored);
    return restored;
}

// Legacy synchronous helper retained for direct callers if any.
inline bool Apply(HWND window, bool(*current)(HWND)) {
    if (!current || !current(window)) return false;
    RECT original{}; if (!GetWindowRect(window, &original)) return false;
    const int64_t width = int64_t(original.right) - original.left, height = int64_t(original.bottom) - original.top;
    if (width <= 0 || width >= INT_MAX || height <= 0 || height > INT_MAX) return false;
    const auto style = GetWindowLongPtrW(window, GWL_STYLE), extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (!SetWindowPos(window, nullptr, 0, 0, static_cast<int>(width + 1), static_cast<int>(height),
                      SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) return false;
    RECT actual{}, written = original; ++written.right;
    if (!current(window) || !GetWindowRect(window, &actual) || !EqualRect(&actual, &written) ||
        GetWindowLongPtrW(window, GWL_STYLE) != style || GetWindowLongPtrW(window, GWL_EXSTYLE) != extended) return false;
    return SetWindowPos(window, nullptr, 0, 0, static_cast<int>(width), static_cast<int>(height),
                        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}
}

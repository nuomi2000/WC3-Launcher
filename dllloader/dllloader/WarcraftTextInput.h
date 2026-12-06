#pragma once
#include <Windows.h>
#include <imm.h>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include "AssistGameMemory.h"
#pragma comment(lib, "Imm32.lib")

namespace WarcraftTextInput {

constexpr DWORD kQueueInputEvent = 0x153650;
constexpr DWORD kQueueWriteIdx = 0xBDAB78;
constexpr DWORD kQueueReadIdx = 0xBDAB7C;
using QueueInputEventFn = void(__fastcall*)(uint32_t type, uint32_t wideChar, uint32_t a1, uint32_t a2, uint32_t a3);

inline void(*g_sink)(wchar_t) = nullptr;
inline LONG(*g_readComposition)(HWND window, wchar_t* buffer, size_t maxChars) = nullptr;
inline size_t(*g_nativeUsedOverride)() = nullptr;
inline uint64_t(*g_tickCountOverride)() = nullptr;
inline UINT g_codePageOverride = 0;

namespace Detail {
constexpr size_t kMaxNativeImmediate = 12u;
constexpr size_t kMaxOverflowChars = 512u;
constexpr UINT_PTR kOverflowTimerId = 0x53465449u; // 'SFTI'
constexpr uint64_t kFallbackBatchIntervalMs = 16u;
inline uintptr_t s_cachedBase = 0;
inline QueueInputEventFn s_cachedQueue = nullptr;
inline bool s_hasRingIndices = false;
inline BYTE s_pendingLeadByte = 0;
inline uint64_t s_pendingLeadTick = 0;
inline wchar_t s_pendingHighSurrogate = 0;
inline uint64_t s_pendingSurrogateTick = 0;
inline std::deque<wchar_t> s_overflow;
inline HWND s_lastWindow = nullptr;
inline HWND s_timerWindow = nullptr;
inline size_t s_fallbackBatchCount = 0;
inline uint64_t s_lastFallbackBatchTick = 0;
inline bool s_timerArmed = false;

inline uint64_t CurrentTickMs() noexcept {
    return g_tickCountOverride ? g_tickCountOverride() : GetTickCount64();
}

inline UINT EffectiveCodePage() noexcept {
    return g_codePageOverride ? g_codePageOverride : CP_ACP;
}

inline bool IsHighSurrogate(uint32_t v) noexcept { return v >= 0xD800 && v <= 0xDBFF; }
inline bool IsLowSurrogate(uint32_t v) noexcept { return v >= 0xDC00 && v <= 0xDFFF; }

inline WfeSource::GameImage InspectLoadedGame() {
    using namespace WfeSource;
    const auto module = GetModuleHandleW(L"Game.dll");
    if (!module) return {};
    const auto base = reinterpret_cast<uintptr_t>(module);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS32 nt{};
    if (!Memory::FastRead(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0x100000 ||
        !Memory::FastRead(Memory::Add(base, static_cast<size_t>(dos.e_lfanew)), nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) || nt.OptionalHeader.SizeOfImage < 0xBF0000 ||
        !Memory::Add(base, nt.OptionalHeader.SizeOfImage)) {
        return {};
    }
    return { base, nt.OptionalHeader.SizeOfImage };
}

inline bool MatchesQueueRingIndices(const WfeSource::GameImage& image) {
    using namespace WfeSource;
    return image.Code(kQueueInputEvent, {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0x35}) &&
        image.Code(kQueueInputEvent + 0x0E, {0x83, 0xFE, 0x0F}) &&
        image.Code(kQueueInputEvent + 0x1A, {0xA1}) &&
        Memory::Value<uintptr_t>(image.Address(kQueueInputEvent + 7, sizeof(uintptr_t))) == image.Address(kQueueWriteIdx, sizeof(uint32_t)) &&
        Memory::Value<uintptr_t>(image.Address(kQueueInputEvent + 0x1B, sizeof(uintptr_t))) == image.Address(kQueueReadIdx, sizeof(uint32_t));
}

inline QueueInputEventFn ResolveQueueFn() {
    const auto module = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"Game.dll"));
    if (module && s_cachedBase == module && s_cachedQueue) return s_cachedQueue;
    s_cachedBase = 0;
    s_cachedQueue = nullptr;
    s_hasRingIndices = false;
    if (!module) return nullptr;
    const auto image = InspectLoadedGame();
    if (!image.base) return nullptr;
    if (image.Code(kQueueInputEvent, {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0x35}) &&
        image.Code(kQueueInputEvent + 0x0E, {0x83, 0xFE, 0x0F})) {
        s_cachedBase = image.base;
        s_cachedQueue = reinterpret_cast<QueueInputEventFn>(image.Address(kQueueInputEvent));
        s_hasRingIndices = MatchesQueueRingIndices(image);
        return s_cachedQueue;
    }
    return nullptr;
}

inline size_t NativeQueuedCount() {
    if (g_nativeUsedOverride) return g_nativeUsedOverride();
    if (s_cachedBase && s_hasRingIndices) {
        uint32_t writeIdx = 0, readIdx = 0;
        if (WfeSource::Memory::FastRead(s_cachedBase + kQueueWriteIdx, writeIdx) &&
            WfeSource::Memory::FastRead(s_cachedBase + kQueueReadIdx, readIdx) &&
            writeIdx < 16u && readIdx < 16u) {
            return static_cast<size_t>((writeIdx - readIdx) & 0x0Fu);
        }
    }
    if (s_fallbackBatchCount != 0 && CurrentTickMs() - s_lastFallbackBatchTick >= kFallbackBatchIntervalMs) {
        s_fallbackBatchCount = 0;
    }
    return s_fallbackBatchCount;
}

inline bool EmitImmediate(wchar_t wc) {
    if (g_sink) {
        if (s_fallbackBatchCount == 0) s_lastFallbackBatchTick = CurrentTickMs();
        ++s_fallbackBatchCount;
        g_sink(wc);
        return true;
    }
    if (const auto fn = ResolveQueueFn()) {
        if (s_fallbackBatchCount == 0) s_lastFallbackBatchTick = CurrentTickMs();
        ++s_fallbackBatchCount;
        fn(1u, static_cast<uint32_t>(wc), 0u, 0u, 0u);
        return true;
    }
    return false;
}

inline void DisarmTimer() noexcept {
    if (s_timerArmed) {
        if (s_timerWindow && IsWindow(s_timerWindow)) KillTimer(s_timerWindow, kOverflowTimerId);
        s_timerWindow = nullptr;
        s_timerArmed = false;
    }
}

inline void ScheduleWake() {
    if (s_timerArmed && (s_timerWindow != s_lastWindow || !IsWindow(s_timerWindow))) DisarmTimer();
    DWORD pid = 0;
    if (!s_timerArmed && s_lastWindow && IsWindow(s_lastWindow) &&
        GetWindowThreadProcessId(s_lastWindow, &pid) == GetCurrentThreadId() &&
        pid == GetCurrentProcessId() &&
        SetTimer(s_lastWindow, kOverflowTimerId, static_cast<UINT>(kFallbackBatchIntervalMs), nullptr) != 0) {
        s_timerWindow = s_lastWindow;
        s_timerArmed = true;
    }
}

inline bool QueueUnits(const wchar_t* units, size_t count, HWND window) {
    if (window) s_lastWindow = window;
    if (g_sink && !g_nativeUsedOverride && s_overflow.empty()) {
        for (size_t i = 0; i < count; ++i) g_sink(units[i]);
        return true;
    }
    if (!g_sink && !ResolveQueueFn()) return false;
    if (!s_overflow.empty() || NativeQueuedCount() + count > kMaxNativeImmediate) {
        if (s_overflow.size() + count > kMaxOverflowChars) return false;
        for (size_t i = 0; i < count; ++i) s_overflow.push_back(units[i]);
        ScheduleWake();
        return true;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!EmitImmediate(units[i])) return false;
    }
    return true;
}
} // namespace Detail

inline void ResetState() {
    Detail::DisarmTimer();
    Detail::s_pendingLeadByte = 0;
    Detail::s_pendingLeadTick = 0;
    Detail::s_pendingHighSurrogate = 0;
    Detail::s_pendingSurrogateTick = 0;
    Detail::s_overflow.clear();
    Detail::s_lastWindow = nullptr;
    Detail::s_timerWindow = nullptr;
    Detail::s_fallbackBatchCount = 0;
    Detail::s_lastFallbackBatchTick = 0;
}

inline bool HasPending() noexcept { return !Detail::s_overflow.empty(); }
inline bool CanQueue() { return g_sink != nullptr || Detail::ResolveQueueFn() != nullptr; }

inline void PumpPending(HWND window = nullptr) {
    if (window) Detail::s_lastWindow = window;
    if (g_nativeUsedOverride || (Detail::s_cachedBase && Detail::s_hasRingIndices) ||
        (Detail::s_fallbackBatchCount != 0 &&
         Detail::CurrentTickMs() - Detail::s_lastFallbackBatchTick >= Detail::kFallbackBatchIntervalMs)) {
        Detail::s_fallbackBatchCount = 0;
    }
    if (Detail::s_overflow.empty() || !CanQueue()) {
        Detail::s_overflow.clear();
        Detail::DisarmTimer();
        return;
    }
    while (!Detail::s_overflow.empty()) {
        const wchar_t next = Detail::s_overflow.front();
        const bool isPair = Detail::IsHighSurrogate(next) && Detail::s_overflow.size() >= 2u &&
                            Detail::IsLowSurrogate(Detail::s_overflow[1]);
        const size_t needed = isPair ? 2u : 1u;
        if (Detail::NativeQueuedCount() + needed > Detail::kMaxNativeImmediate) break;
        for (size_t i = 0; i < needed; ++i) {
            if (!Detail::EmitImmediate(Detail::s_overflow.front())) {
                Detail::s_overflow.clear();
                Detail::DisarmTimer();
                return;
            }
            Detail::s_overflow.pop_front();
        }
    }
    if (!Detail::s_overflow.empty()) Detail::ScheduleWake();
    else Detail::DisarmTimer();
}

inline bool QueueCharacter(wchar_t wc, HWND window = nullptr) {
    if (wc < 0x20 || wc == 0x7F || wc == 0xFFFF || Detail::IsHighSurrogate(wc) || Detail::IsLowSurrogate(wc)) {
        return false;
    }
    return Detail::QueueUnits(&wc, 1u, window);
}

inline bool QueueSurrogatePair(wchar_t high, wchar_t low, HWND window = nullptr) {
    if (!Detail::IsHighSurrogate(high) || !Detail::IsLowSurrogate(low)) return false;
    const wchar_t pair[2] = { high, low };
    return Detail::QueueUnits(pair, 2u, window);
}

inline bool QueueCodePoint(uint32_t codepoint, HWND window = nullptr) {
    if (codepoint < 0x20 || codepoint == 0x7F || codepoint == 0xFFFF ||
        Detail::IsHighSurrogate(codepoint) || Detail::IsLowSurrogate(codepoint) || codepoint > 0x10FFFF) {
        return false;
    }
    if (codepoint <= 0xFFFF) return QueueCharacter(static_cast<wchar_t>(codepoint), window);
    const uint32_t u = codepoint - 0x10000;
    return QueueSurrogatePair(static_cast<wchar_t>(0xD800 + (u >> 10)), static_cast<wchar_t>(0xDC00 + (u & 0x3FF)), window);
}

inline size_t QueueWideString(const wchar_t* text, size_t count, HWND window = nullptr) {
    if (!text || !count) return 0;
    size_t queued = 0;
    for (size_t i = 0; i < count && text[i]; ++i) {
        const wchar_t ch = text[i];
        if (Detail::IsHighSurrogate(ch)) {
            if (i + 1 < count && Detail::IsLowSurrogate(text[i + 1])) {
                if (QueueSurrogatePair(ch, text[i + 1], window)) queued += 2;
                ++i;
            }
        } else if (!Detail::IsLowSurrogate(ch) && QueueCharacter(ch, window)) {
            ++queued;
        }
    }
    return queued;
}

inline bool FilterMessage(HWND window, UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& outResult) {
    if (window) Detail::s_lastWindow = window;
    if (message == WM_TIMER && wParam == Detail::kOverflowTimerId) {
        PumpPending(window);
        outResult = 0;
        return true;
    }
    if (!Detail::s_overflow.empty()) PumpPending(window);
    if (message != WM_UNICHAR && message != WM_IME_COMPOSITION && message != WM_IME_CHAR && message != WM_CHAR) {
        return false;
    }
    if (!CanQueue()) return false;

    auto handleSurrogate = [&](uint64_t now) -> bool {
        if (Detail::IsHighSurrogate(static_cast<uint32_t>(wParam))) {
            Detail::s_pendingLeadByte = 0;
            Detail::s_pendingHighSurrogate = static_cast<wchar_t>(wParam);
            Detail::s_pendingSurrogateTick = now;
            return true;
        }
        if (Detail::IsLowSurrogate(static_cast<uint32_t>(wParam))) {
            Detail::s_pendingLeadByte = 0;
            if (Detail::s_pendingHighSurrogate != 0) {
                const wchar_t high = Detail::s_pendingHighSurrogate;
                Detail::s_pendingHighSurrogate = 0;
                QueueSurrogatePair(high, static_cast<wchar_t>(wParam), window);
            }
            return true;
        }
        return false;
    };
    auto queueAnsiBytes = [&](UINT cp, const char* bytes, int len) {
        wchar_t wc = 0;
        if (MultiByteToWideChar(cp, 0, bytes, len, &wc, 1) == 1) QueueCharacter(wc, window);
    };

    switch (message) {
    case WM_UNICHAR:
        Detail::s_pendingLeadByte = 0;
        Detail::s_pendingHighSurrogate = 0;
        if (wParam == UNICODE_NOCHAR) { outResult = TRUE; return true; }
        QueueCodePoint(static_cast<uint32_t>(wParam), window);
        outResult = 0;
        return true;

    case WM_IME_COMPOSITION:
        Detail::s_pendingLeadByte = 0;
        Detail::s_pendingHighSurrogate = 0;
        if ((lParam & GCS_RESULTSTR) == 0) return false;
        if (g_readComposition) {
            wchar_t buf[256]{};
            const LONG count = g_readComposition(window, buf, _countof(buf) - 1);
            if (count > 0) QueueWideString(buf, static_cast<size_t>(count), window);
        } else if (window && IsWindow(window)) {
            if (const HIMC imc = ImmGetContext(window)) {
                const LONG byteCount = ImmGetCompositionStringW(imc, GCS_RESULTSTR, nullptr, 0);
                if (byteCount > 0) {
                    std::vector<wchar_t> buf(static_cast<size_t>(byteCount) / sizeof(wchar_t) + 1, L'\0');
                    const LONG readBytes = ImmGetCompositionStringW(imc, GCS_RESULTSTR, buf.data(), static_cast<DWORD>(byteCount));
                    if (readBytes > 0) QueueWideString(buf.data(), static_cast<size_t>(readBytes) / sizeof(wchar_t), window);
                }
                ImmReleaseContext(window, imc);
            }
        }
        lParam = (lParam & ~static_cast<LPARAM>(GCS_RESULTSTR)) | GCS_COMPSTR;
        return false;

    case WM_IME_CHAR: {
        Detail::s_pendingLeadByte = 0;
        const uint64_t now = Detail::CurrentTickMs();
        if (Detail::s_pendingHighSurrogate != 0 && now - Detail::s_pendingSurrogateTick > 500) Detail::s_pendingHighSurrogate = 0;
        const UINT cp = Detail::EffectiveCodePage();
        if (window && IsWindowUnicode(window)) {
            if (!handleSurrogate(now)) {
                Detail::s_pendingHighSurrogate = 0;
                QueueCodePoint(static_cast<uint32_t>(wParam), window);
            }
        } else {
            Detail::s_pendingHighSurrogate = 0;
            if (wParam > 0xFFFF) {
                QueueCodePoint(static_cast<uint32_t>(wParam), window);
            } else if (wParam > 0xFF) {
                const char dbcs[2] = { static_cast<char>((wParam >> 8) & 0xFF), static_cast<char>(wParam & 0xFF) };
                queueAnsiBytes(cp, dbcs, 2);
            } else if (wParam >= 0x80) {
                const char ch = static_cast<char>(wParam & 0xFF);
                queueAnsiBytes(cp, &ch, 1);
            } else if (wParam >= 0x20) {
                QueueCharacter(static_cast<wchar_t>(wParam), window);
            }
        }
        outResult = 0;
        return true;
    }

    case WM_CHAR: {
        const uint64_t now = Detail::CurrentTickMs();
        if (Detail::s_pendingLeadByte != 0 && now - Detail::s_pendingLeadTick > 500) Detail::s_pendingLeadByte = 0;
        if (Detail::s_pendingHighSurrogate != 0 && now - Detail::s_pendingSurrogateTick > 500) Detail::s_pendingHighSurrogate = 0;
        if (handleSurrogate(now)) { outResult = 0; return true; }
        Detail::s_pendingHighSurrogate = 0;
        if (window && IsWindowUnicode(window) && wParam >= 0x80) {
            Detail::s_pendingLeadByte = 0;
            QueueCodePoint(static_cast<uint32_t>(wParam), window);
            outResult = 0;
            return true;
        }
        if (Detail::s_pendingLeadByte == 0 && wParam < 0x80) {
            if (!Detail::s_overflow.empty() && wParam >= 0x20 && wParam != 0x7F) {
                QueueCharacter(static_cast<wchar_t>(wParam), window);
                outResult = 0;
                return true;
            }
            return false;
        }
        if (wParam > 0xFF) {
            Detail::s_pendingLeadByte = 0;
            QueueCodePoint(static_cast<uint32_t>(wParam), window);
            outResult = 0;
            return true;
        }
        const UINT cp = Detail::EffectiveCodePage();
        if (Detail::s_pendingLeadByte != 0) {
            const char dbcs[2] = { static_cast<char>(Detail::s_pendingLeadByte), static_cast<char>(wParam & 0xFF) };
            Detail::s_pendingLeadByte = 0;
            queueAnsiBytes(cp, dbcs, 2);
            outResult = 0;
            return true;
        }
        const BYTE byteVal = static_cast<BYTE>(wParam & 0xFF);
        if (IsDBCSLeadByteEx(cp, byteVal)) {
            Detail::s_pendingLeadByte = byteVal;
            Detail::s_pendingLeadTick = now;
        } else {
            const char ch = static_cast<char>(byteVal);
            queueAnsiBytes(cp, &ch, 1);
        }
        outResult = 0;
        return true;
    }

    default:
        return false;
    }
}

} // namespace WarcraftTextInput

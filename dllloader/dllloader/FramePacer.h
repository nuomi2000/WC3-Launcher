#pragma once
#include <Windows.h>
#include <intrin.h>
#include <algorithm>
#include <cstdint>

namespace WfeSource {

// Shared high-resolution frame pacer for both AssistSourceGraphics and GameOpt FpsLimiter.
// Prefers Win10 1803+ CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (~0.5ms granularity without
// global timer-period side effects), and falls back dynamically to winmm!timeBeginPeriod(1)
// + standard WaitableTimer on older OS builds. Never requires linking winmm.lib.
class HighResFramePacer {
public:
    HighResFramePacer() noexcept = default;
    ~HighResFramePacer() noexcept { Release(); }

    HighResFramePacer(const HighResFramePacer&) = delete;
    HighResFramePacer& operator=(const HighResFramePacer&) = delete;

    struct PacingWindow {
        LONGLONG spinReserveUs = 0;
        LONGLONG waitThresholdUs = 0;
        LONGLONG spinReserveTicks = 0;
        LONGLONG waitThresholdTicks = 0;
    };

    static LONGLONG UsToTicks(LONGLONG us, LONGLONG freq) noexcept {
        if (us <= 0 || freq <= 0) return 0;
        const LONGLONG sec = us / 1000000LL;
        const LONGLONG rem = us % 1000000LL;
        return sec * freq + (rem * freq) / 1000000LL;
    }

    static LONGLONG TicksToUs(LONGLONG ticks, LONGLONG freq) noexcept {
        if (ticks <= 0 || freq <= 0) return 0;
        const LONGLONG sec = ticks / freq;
        const LONGLONG rem = ticks % freq;
        return sec * 1000000LL + (rem * 1000000LL) / freq;
    }

    static LONGLONG TicksTo100Ns(LONGLONG ticks, LONGLONG freq) noexcept {
        if (ticks <= 0 || freq <= 0) return 0;
        const LONGLONG sec = ticks / freq;
        const LONGLONG rem = ticks % freq;
        return sec * 10000000LL + (rem * 10000000LL) / freq;
    }

    static LONGLONG UpdateAdaptiveSpinUs(LONGLONG currentSpinUs, LONGLONG overshootUs, bool highRes) noexcept {
        const LONGLONG minSpinUs = highRes ? 250LL : 800LL;
        const LONGLONG maxSpinUs = highRes ? 750LL : 1800LL;
        const LONGLONG initialUs = highRes ? 450LL : 1200LL;
        const LONGLONG safetyPadUs = highRes ? 120LL : 200LL;
        const LONGLONG base = (currentSpinUs > 0) ? (std::clamp)(currentSpinUs, minSpinUs, maxSpinUs) : initialUs;
        const LONGLONG target = (overshootUs > 0)
            ? (std::clamp)(overshootUs + safetyPadUs, minSpinUs, maxSpinUs)
            : minSpinUs;
        if (target > base) {
            return (std::clamp)((base * 3LL + target + 3LL) / 4LL, minSpinUs, maxSpinUs);
        }
        return (std::clamp)((base * 15LL + target) / 16LL, minSpinUs, maxSpinUs);
    }

    static PacingWindow ComputePacingWindow(LONGLONG intervalTicks, LONGLONG freq, bool highRes, LONGLONG adaptiveSpinUs) noexcept {
        const LONGLONG intervalUs = (std::max)(1LL, TicksToUs(intervalTicks, freq));
        LONGLONG spinUs = 0;
        LONGLONG waitUs = 0;
        if (highRes) {
            const LONGLONG baseSpinUs = (adaptiveSpinUs > 0)
                ? (std::clamp)(adaptiveSpinUs, 250LL, 750LL)
                : 450LL;
            const LONGLONG budgetCapUs = (std::max)(150LL, intervalUs / 4LL);
            spinUs = (std::min)(baseSpinUs, budgetCapUs);
            const LONGLONG marginUs = (std::min)(250LL, (std::max)(80LL, intervalUs / 12LL));
            waitUs = spinUs + marginUs;
        } else {
            const LONGLONG baseSpinUs = (adaptiveSpinUs > 0)
                ? (std::clamp)(adaptiveSpinUs, 800LL, 1800LL)
                : 1200LL;
            const LONGLONG budgetCapUs = (std::max)(250LL, intervalUs / 2LL);
            spinUs = (std::min)(baseSpinUs, budgetCapUs);
            const LONGLONG marginUs = (std::min)(400LL, (std::max)(100LL, intervalUs / 8LL));
            waitUs = spinUs + marginUs;
        }
        return {
            spinUs,
            waitUs,
            UsToTicks(spinUs, freq),
            UsToTicks(waitUs, freq)
        };
    }

    void Reset() noexcept {
        lastFrame_ = 0;
    }

    void Release() noexcept {
        lastFrame_ = 0;
        adaptiveSpinUs_ = 0;
        if (timer_) {
            CloseHandle(timer_);
            timer_ = nullptr;
        }
        highResTimer_ = false;
        timerAttempted_ = false;
        ReleaseFallbackPeriod();
    }

    LONGLONG LastFrame() const noexcept { return lastFrame_; }
    LONGLONG AdaptiveSpinUs() const noexcept { return adaptiveSpinUs_; }
    bool UsesHighResolutionTimer() const noexcept { return highResTimer_; }
    bool HasActiveTimer() const noexcept { return timer_ != nullptr; }
    bool HoldsFallbackPeriod() const noexcept { return periodActive_; }

    void Pace(int targetFps) noexcept {
        if (targetFps <= 0) {
            Release();
            return;
        }
        const LONGLONG freq = Frequency();
        if (freq <= 0) {
            lastFrame_ = 0;
            return;
        }
        LARGE_INTEGER nowLi{};
        if (!QueryPerformanceCounter(&nowLi)) {
            lastFrame_ = 0;
            return;
        }
        LONGLONG now = nowLi.QuadPart;
        const LONGLONG interval = (std::max)(1LL, (freq + targetFps / 2) / targetFps);
        if (lastFrame_ <= 0 || now < lastFrame_) {
            lastFrame_ = now;
            return;
        }
        const LONGLONG deadline = lastFrame_ + interval;
        if (now >= deadline) {
            // Stalled or naturally slower than the cap: never accumulate debt or burst catch-up.
            lastFrame_ = now;
            return;
        }

        EnsureTimer();
        if (adaptiveSpinUs_ <= 0) {
            adaptiveSpinUs_ = highResTimer_ ? 450LL : 1200LL;
        }

        // Precompute wait/spin thresholds in QPC ticks once per frame so the tight spin
        // loop performs zero 64-bit divisions (__alldiv on x86) and scales cleanly at 240-1000 FPS.
        const PacingWindow win = ComputePacingWindow(interval, freq, highResTimer_, adaptiveSpinUs_);

        while (now < deadline) {
            const LONGLONG remainingTicks = deadline - now;
            if (remainingTicks <= win.waitThresholdTicks) {
                break;
            }
            const LONGLONG sleepTicks = remainingTicks - win.spinReserveTicks;
            const LONGLONG beforeWait = now;
            bool usedWaitableTimer = false;
            if (timer_) {
                LARGE_INTEGER due{};
                const LONGLONG sleep100Ns = (std::max)(1LL, TicksTo100Ns(sleepTicks, freq));
                due.QuadPart = -sleep100Ns; // relative 100ns units
                if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
                    WaitForSingleObject(timer_, INFINITE);
                    usedWaitableTimer = true;
                } else {
                    const LONGLONG sleepMs = TicksToUs(sleepTicks, freq) / 1000LL;
                    Sleep(static_cast<DWORD>((std::max)(1LL, sleepMs)));
                }
            } else {
                const LONGLONG sleepMs = TicksToUs(sleepTicks, freq) / 1000LL;
                Sleep(static_cast<DWORD>((std::max)(1LL, sleepMs)));
            }

            LARGE_INTEGER nextLi{};
            if (!QueryPerformanceCounter(&nextLi) || nextLi.QuadPart < now) {
                lastFrame_ = 0;
                return;
            }
            now = nextLi.QuadPart;

            if (usedWaitableTimer) {
                const LONGLONG overshootTicks = (now - beforeWait) - sleepTicks;
                const LONGLONG overshootUs = (overshootTicks > 0) ? TicksToUs(overshootTicks, freq) : 0LL;
                adaptiveSpinUs_ = UpdateAdaptiveSpinUs(adaptiveSpinUs_, overshootUs, highResTimer_);
            }
        }

        while (now < deadline) {
            _mm_pause();
            LARGE_INTEGER nextLi{};
            if (!QueryPerformanceCounter(&nextLi) || nextLi.QuadPart < now) {
                lastFrame_ = 0;
                return;
            }
            now = nextLi.QuadPart;
        }

        // Prevent steady negative FPS drift from sub-millisecond wakeup jitter while
        // still refusing catch-up bursts after any genuine stall (> 1/4 frame late).
        lastFrame_ = (now - deadline < interval / 4) ? deadline : now;
    }

private:
    using CreateWaitableTimerExWFn = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    using TimePeriodFn = UINT(WINAPI*)(UINT);

    static constexpr DWORD kHighResTimerFlag = 0x00000002u; // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION

    static LONGLONG Frequency() noexcept {
        static LONGLONG cached = 0;
        if (cached > 0) return cached;
        LARGE_INTEGER freq{};
        if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 0;
        cached = freq.QuadPart;
        return cached;
    }

    void AcquireFallbackPeriod() noexcept {
        if (periodActive_) return;
        HMODULE loaded = nullptr;
        HMODULE winmm = GetModuleHandleW(L"winmm.dll");
        if (!winmm) {
            loaded = LoadLibraryW(L"winmm.dll");
            winmm = loaded;
        }
        if (!winmm) return;
        const auto beginFn = reinterpret_cast<TimePeriodFn>(GetProcAddress(winmm, "timeBeginPeriod"));
        const auto endFn = reinterpret_cast<TimePeriodFn>(GetProcAddress(winmm, "timeEndPeriod"));
        if (beginFn && endFn && beginFn(1u) == 0u) {
            timeEndPeriod_ = endFn;
            winmmOwned_ = loaded;
            periodActive_ = true;
        } else if (loaded) {
            FreeLibrary(loaded);
        }
    }

    void ReleaseFallbackPeriod() noexcept {
        if (periodActive_) {
            periodActive_ = false;
            if (timeEndPeriod_ && (winmmOwned_ || GetModuleHandleW(L"winmm.dll"))) {
                timeEndPeriod_(1u);
            }
            timeEndPeriod_ = nullptr;
        }
        if (winmmOwned_) {
            FreeLibrary(winmmOwned_);
            winmmOwned_ = nullptr;
        }
    }

    void EnsureTimer() noexcept {
        if (timerAttempted_) return;
        timerAttempted_ = true;
        if (HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll")) {
            const auto createEx = reinterpret_cast<CreateWaitableTimerExWFn>(
                GetProcAddress(kernel32, "CreateWaitableTimerExW"));
            if (createEx) {
                timer_ = createEx(nullptr, nullptr, kHighResTimerFlag, TIMER_ALL_ACCESS);
                if (timer_) {
                    highResTimer_ = true;
                    return;
                }
            }
        }
        AcquireFallbackPeriod();
        timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }

    HANDLE timer_ = nullptr;
    HMODULE winmmOwned_ = nullptr;
    TimePeriodFn timeEndPeriod_ = nullptr;
    LONGLONG lastFrame_ = 0;
    LONGLONG adaptiveSpinUs_ = 0;
    bool highResTimer_ = false;
    bool timerAttempted_ = false;
    bool periodActive_ = false;
};

} // namespace WfeSource

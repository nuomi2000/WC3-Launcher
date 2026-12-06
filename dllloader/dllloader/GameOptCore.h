#pragma once
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <vector>
#include "GameOptSettings.h"

enum class Version : DWORD {
    unknown = 0,
    v120e = 6074,
    v124e = 6387,
    v126a = 6401,
    v127a = 52240,
    v127b = 7085,
};

enum GxType : DWORD {
    GxType_Unknown = 0,
    GxType_OpenGL = 1,
    GxType_Direct3D = 2,
};

static const char* WarcraftRecordHeader = "Warcraft III recorded game";

class Config {
public:
    Config();
    ~Config();

    std::atomic<bool> m_unlockFps{false};
    std::atomic<bool> m_showFps{false};
    std::atomic<bool> m_wideScreen{false};
    std::atomic<bool> m_runtimeWideScreenToggle{false};
    std::atomic<bool> m_sharedWindowControls{false};
    std::atomic<bool> m_fullScreen{false};
    std::atomic<bool> m_unlockMapSize{false};
    std::atomic<bool> m_showHpBar{false};
    std::atomic<bool> m_autoRep{false};
    std::atomic<bool> m_fpsLimit{false};
    std::atomic<double> m_targetFps{0.0};
};

Config* GetConfig();

class System {
public:
    static BOOL IsKeyDown(int key) {
        return (GetAsyncKeyState(key) & 0x8000) ? TRUE : FALSE;
    }
};

class Game {
public:
    Game();
    ~Game();

    static void Hook(void* oldFuncAddr, void* newFuncAddr);
    static void InlineHook(void* oldFuncAddr, void* newFuncAddr, void*& callBackFuncAddr);
    static void DetachHook(void* oldFuncAddr, void* newFuncAddr);
    static bool TryDetachHook(void*& callback, void* replacement);
    static void PatchMemory(uintptr_t address, unsigned char* bytes, uint32_t size);
    static void WriteBytes(void* address, BYTE data);
    static void WriteNOP(void* address, DWORD count);

    DWORD SearchPatterns(void* pattern, DWORD patternLen, DWORD searchStart, DWORD searchEnd);
    HWND GetGameWindow();
    Version GetGameVersion();
    DWORD GetGameDllBase();
    bool IsWarcraft();

private:
    std::atomic<HWND> m_hWnd{nullptr};
    DWORD m_gamedllBase{0};
    HANDLE m_gamedllHandle{nullptr};
    Version m_war3Version{Version::unknown};
};

Game* GetGameInstance();

class IPlugin {
public:
    virtual ~IPlugin() = default;
    virtual void Start() = 0;
    virtual void Stop() {}
};

#define GAMEOPT_SIMPLE_PLUGIN(Name) \
    class Name : public IPlugin {   \
    public:                         \
        Name() = default;           \
        void Start() override;      \
        void Stop() override;       \
    }

GAMEOPT_SIMPLE_PLUGIN(SizeBypass);
GAMEOPT_SIMPLE_PLUGIN(ShowFPS);
GAMEOPT_SIMPLE_PLUGIN(PathFix);
GAMEOPT_SIMPLE_PLUGIN(CampaignFix);
GAMEOPT_SIMPLE_PLUGIN(U9Helper);
GAMEOPT_SIMPLE_PLUGIN(ReplayView);

class WideScreen : public IPlugin {
public:
    WideScreen() = default;
    void Start() override;
    void Stop() override;
};

class UnlockFPS : public IPlugin {
public:
    UnlockFPS() = default;
    void Start() override;
    void Stop() override;
    virtual void ResetD3D();
    virtual void ResetOpenGL();
    virtual void WriteFPSLimit();
};

class WindowFixer : public IPlugin {
public:
    WindowFixer() = default;
    void Start() override;
    void Stop() override;
};

class AutoRep : public IPlugin {
public:
    AutoRep() = default;
    void Start() override;
    void Stop() override;
    bool StartFailed() const noexcept { return m_startFailed; }
private:
    bool m_startFailed = false;
};

class ShowHPBar : public IPlugin {
public:
    ShowHPBar() = default;
    void Start() override;
    void Stop() override;
    void RequestStop() noexcept {
        s_active.store(false, std::memory_order_release);
        if (stopEvent) SetEvent(stopEvent);
    }
    bool StartFailed() const noexcept { return m_startFailed; }
    static inline std::atomic<bool> s_active{false};
private:
    HANDLE thread = nullptr;
    HANDLE stopEvent = nullptr;
    bool statusHook = false;
    bool commandHook = false;
    bool m_startFailed = false;
};

class FpsLimiter : public IPlugin {
public:
    FpsLimiter() = default;
    void Start() override;
    void Stop() override;
};

class MultiInstance : public IPlugin {
public:
    MultiInstance() = default;
    void Start() override;
    void Stop() override;
    static void ReleaseExistingGameApplicationEvent();
    static void EnsureWinsockHooks(bool allowLoadLibrary);
};

#undef GAMEOPT_SIMPLE_PLUGIN

class Helper {
public:
    Helper();
    ~Helper();
    bool LoadPlugins();
    AutoRep* GetAutoRep() const noexcept { return m_autoRep; }
    ShowHPBar* GetShowHPBar() const noexcept { return m_showHpBar; }
private:
    std::vector<IPlugin*> m_plugins;
    AutoRep* m_autoRep = nullptr;
    ShowHPBar* m_showHpBar = nullptr;
};

void StopHelperWindowWorker();

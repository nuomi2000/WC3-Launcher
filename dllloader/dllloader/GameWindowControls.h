#pragma once
#include <Windows.h>
#include <cstdint>
#include "GameWindowLayout.h"
namespace GameWindowControls {
constexpr ULONG_PTR Protocol=0x31574353; // SCW1
constexpr wchar_t OwnerProperty[]=L"SodaFat.WindowControls.Owner";
constexpr wchar_t InputGenProperty[]=L"SodaFat.WindowControls.InputGen";
// Reserve ownership before the first game window exists, without installing
// timers/hooks or invoking a game function under the loader lock.
void Announce();
enum class Command:uint32_t {Query,Repair,MouseLock,BackgroundPause,ToggleFullscreen,Status,ReloadSettings,SettingsStatus,InputKeyAvailable};
constexpr uint32_t InputKeyFree=0x494B0001,InputKeyReserved=0x494B0002;
enum class ReloadResult:uint32_t {Applied=0x48520001,Busy,Invalid,RestartRequired,Queued};
constexpr uint32_t StatusSignature=0x53430000;
struct Settings {bool mouseLock=false,disablePause=false,autoFullscreen=false,repairF7=true;GameWindowLayout layout;uint32_t reloadKey=0;};
struct Callbacks {
    bool(*wfeActive)()=nullptr;
    bool(*reserves)(HWND,UINT,WPARAM,LPARAM)=nullptr;
    bool(*fullscreen)(HWND)=nullptr;
    bool(*ensureFullscreen)(HWND)=nullptr;
    bool(*startup)(HWND,const GameWindowLayout&)=nullptr;
    uint32_t(*status)()=nullptr;
    uint32_t(*reload)()=nullptr;
    uint32_t(*reloadStatus)()=nullptr;
    uint32_t(*inputKey)(uint32_t)=nullptr;
    bool(*reconcileDisplay)(HWND)=nullptr;
};
const char* Initialize(const Settings&,const Callbacks& = {});
bool Active();
bool Repair(HWND);
bool Update(const Settings&);
void RequestStop();
}

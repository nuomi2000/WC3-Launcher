// Whole-source startup fixture. Game.dll is mapped read-only for input bytes;
// Detours may edit only a private relocated copy. No copied game instruction,
// game entry point, window callback, input API, timer or graphics API is invoked.
#include <Windows.h>
#include <iostream>
#include <vector>
#include <array>
#include <string>
#include <cstring>
#define LoadedGame ProductionLoadedGame
#include "../../dllloader/dllloader/AssistGameMemory.cpp"
#undef LoadedGame

namespace Fixture {
WfeSource::GameImage image;
WfeSource::GameImage platformImage;
std::wstring gamePath;
int fail=-1,calls=0;
WfeSource::GameImage Next(){return calls++==fail?WfeSource::GameImage{}:image;}
HMODULE WINAPI Module(LPCWSTR name){
    if(name&&_wcsicmp(name,L"Game.dll")==0)return reinterpret_cast<HMODULE>(Next().base);
    if(name&&_wcsicmp(name,L"kkapi_local_plugin.dll")==0)return reinterpret_cast<HMODULE>(platformImage.base);
    return GetModuleHandleW(name);
}
DWORD WINAPI FileName(HMODULE module,LPWSTR path,DWORD size){
    if(reinterpret_cast<uintptr_t>(module)!=image.base)return GetModuleFileNameW(module,path,size);
    if(gamePath.size()+1>size)return size;
    std::memcpy(path,gamePath.c_str(),(gamePath.size()+1)*sizeof(wchar_t));return static_cast<DWORD>(gamePath.size());
}
}
namespace WfeSource {GameImage LoadedGame(){return Fixture::Next();}}

#define GetModuleHandleW Fixture::Module
#define GetModuleFileNameW Fixture::FileName
#include "../../dllloader/dllloader/AssistSourceFastMenu.cpp"
#undef GetModuleFileNameW
#undef GetModuleHandleW
#include "../../dllloader/dllloader/AssistSourceFrames.cpp"
#include "../../dllloader/dllloader/AssistSourceSprites.cpp"
namespace WfeSourceSpriteAssets {
bool Ready(){return false;}
const char* Prepare(HMODULE,const std::wstring&){return "Fixture: startup must not prepare model resources";}
}
#include "../../dllloader/dllloader/AssistSourcePatches.cpp"
#include "../../dllloader/dllloader/AssistSourceInput.cpp"
#include "../../dllloader/dllloader/AssistSourceAutoCast.cpp"
#include "../../dllloader/dllloader/AssistSourceCooldowns.cpp"
#include "../../dllloader/dllloader/AssistSourceBuffs.cpp"
#include "../../dllloader/dllloader/AssistSourceHealthText.cpp"
#include "../../dllloader/dllloader/AssistSourceBars.cpp"
#include "../../dllloader/dllloader/AssistSourceDamage.cpp"
#include "../../dllloader/dllloader/AssistSourceTooltips.cpp"
#include "../../dllloader/dllloader/AssistSourceGraphics.cpp"
#include "../../dllloader/dllloader/FullScreenSwitcher.cpp"
#include "../../dllloader/dllloader/AssistSourceUtilities.cpp"
namespace WarcraftHelperWideScreen {
bool Available(){return true;}
bool Toggle(uint32_t&,uint32_t&){return false;}
bool Restore(uint32_t,uint32_t,uint32_t*){return false;}
}
#include "../../dllloader/dllloader/AssistSourceCamera.cpp"
#include "../../dllloader/dllloader/AssistSourceCursor.cpp"
#include "../../dllloader/dllloader/AssistSourceInterfaceControls.cpp"
#include "../../dllloader/dllloader/AssistSourceAllyAbilities.cpp"
#include "../../dllloader/dllloader/AssistSourceInterface.cpp"
#define GetModuleHandleW Fixture::Module
#include "../../dllloader/dllloader/AssistSourceWindow.cpp"
#undef GetModuleHandleW
#include "../../dllloader/dllloader/AssistSourceRender.cpp"
#include "../../dllloader/dllloader/AssistSourceRangeQueries.cpp"
#include "../../dllloader/dllloader/AssistSourceDecals.cpp"
#include "../../dllloader/dllloader/AssistSourceRanges.cpp"
namespace WfeSourceIndicatorAssets {bool Ready(){return false;}const char* Prepare(HMODULE,const std::wstring&){return "Fixture: startup must not prepare range resources";}}
#include "../../dllloader/dllloader/AssistSourceRuntime.cpp"
#include "../../dllloader/dllloader/AssistSourceSettingsReload.cpp"

namespace Fixture {
bool Ready(){return WfeSourceAllyAbilities::g_initialized&&WfeSourceAllyAbilities::g_gate&&WfeSourceAllyAbilities::g_entries[0]&&WfeSourceAllyAbilities::g_entries[1]&&WfeSourceFrames::g_installed&&WfeSourceSprites::g_installed&&WfeSourcePatches::g_installed&&WfeSourceInput::g_initialized&&WfeSourceInput::g_thread==GetCurrentThreadId()&&
    WfeSourceAutoCast::g_initialized&&WfeSourceAutoCast::g_reloadOwner==GetCurrentThreadId()&&WfeSourceCooldowns::g_initialized&&WfeSourceBuffs::g_initialized&&
    WfeSourceBuffs::Layout::g_destructor&&WfeSourceBuffs::Layout::g_thread&&WfeSourceBuffs::Layout::g_api.point&&
    WfeSourceHealthText::g_installed&&WfeSourceHealthText::g_reloadOwner==GetCurrentThreadId()&&WfeSourceBars::g_installed&&WfeSourceDamage::g_installed&&WfeSourceDamage::g_reloadOwner==GetCurrentThreadId()&&
    WfeSourceTooltips::g_installed&&WfeSourceTooltips::g_reloadOwner==GetCurrentThreadId()&&WfeSourceGraphics::g_installed&&WfeSourceFastMenu::g_installed&&
    WfeSourceUtilities::g_initialized&&WfeSourceUtilities::g_reloadOwner==GetCurrentThreadId()&&WfeSourceUtilities::g_destructor&&WfeSourceUtilities::g_thread&&WfeSourceUtilities::g_api.clear&&
    WfeSourceCamera::g_initialized&&WfeSourceCamera::g_reloadOwner==GetCurrentThreadId()&&WfeSourceCamera::g_installed&&WfeSourceCamera::g_nativeInstalled&&WfeSourceCamera::g_reset&&WfeSourceCamera::g_set&&
    std::all_of(WfeSourceCamera::g_natives.begin(),WfeSourceCamera::g_natives.end(),[](PVOID entry){return entry!=nullptr;})&&
    WfeSourceCursor::g_initialized&&WfeSourceCursor::g_thread&&WfeSourceRender::g_before&&
    WfeSourceInterfaceControls::g_installed&&WfeSourceInterfaceControls::g_update&&
    WfeSourceInterface::g_initialized&&WfeSourceInterface::g_settings.InterfaceModification&&!WfeSourceInterface::g_settings.InterfaceUpperMenuBar&&!WfeSourceInterface::g_settings.InterfaceResourceBar&&
    !WfeSourceInterface::g_settings.InterfaceMinimap&&!WfeSourceInterface::g_settings.InterfacePeonBar&&!WfeSourceInterface::g_settings.InterfaceTimeOfDay&&!WfeSourceInterface::g_settings.InterfaceHeroBar&&
    !WfeSourceInterface::g_settings.InterfaceReplayPanel&&!WfeSourceInterface::g_settings.InterfaceLeaderboard&&!WfeSourceInterface::g_settings.InterfaceMultiboard&&!WfeSourceInterface::g_settings.InterfaceAbilityBar&&!WfeSourceInterface::g_settings.InterfaceItemBar&&!WfeSourceInterface::g_settings.InterfaceInfoBar&&!WfeSourceInterface::g_settings.InterfaceBlackBars&&!WfeSourceInterface::g_settings.InterfaceConsole&&!WfeSourceInterface::g_settings.InterfaceInventoryCover&&!WfeSourceInterface::g_settings.InterfaceMinimapButtons&&!WfeSourceInterface::g_settings.InterfacePortrait&&!WfeSourceInterface::g_settings.InterfaceTooltip&&!WfeSourceInterface::g_settings.InterfaceMouseTooltip&&WfeSourceInterface::g_boardUpdates[0]&&WfeSourceInterface::g_boardUpdates[1]&&WfeSourceInterface::g_heroState&&WfeSourceLayoutLifetime::ready&&WfeSourceLayoutLifetime::destroyed&&
    FullScreenSwitcher::g_utilityShortcut.load()==(VK_F12|(2u<<16))&&WfeSourceWindow::g_installed&&WfeSourceRender::g_installed;
}
bool Empty(){return !WfeSourceRanges::g_initialized&&!WfeSourceRanges::g_active&&!WfeSourceRanges::g_image.base&&!WfeSourceRanges::g_lookup&&!WfeSourceRanges::g_focus&&
    !WfeSourceRangeQueries::g_initialized&&!WfeSourceRangeQueries::g_active&&!WfeSourceRangeQueries::g_image.base&&
    !WfeSourceDecals::g_initialized&&!WfeSourceDecals::g_active&&!WfeSourceDecals::g_image.base&&!WfeSourceDecals::g_create&&!WfeSourceDecals::g_destroy&&!WfeSourceAllyAbilities::g_initialized&&!WfeSourceAllyAbilities::g_active&&!WfeSourceAllyAbilities::g_thread&&!WfeSourceAllyAbilities::g_epoch&&!WfeSourceAllyAbilities::g_image.base&&!WfeSourceAllyAbilities::g_gate&&!WfeSourceAllyAbilities::g_visible&&!WfeSourceAllyAbilities::g_entries[0]&&!WfeSourceAllyAbilities::g_entries[1]&&!WfeSourceAllyAbilities::g_dispatch[0]&&!WfeSourceAllyAbilities::g_lookup&&!WfeSourceAllyAbilities::g_ability&&!WfeSourceAllyAbilities::g_replay&&!WfeSourceAllyAbilities::g_owner&&!WfeSourceAllyAbilities::g_hidden&&!WfeSourceFrames::g_installed&&!WfeSourceSprites::g_installed&&!WfeSourcePatches::g_installed&&!WfeSourceInput::g_initialized&&!WfeSourceInput::g_thread&&
    !WfeSourceAutoCast::g_initialized&&!WfeSourceAutoCast::g_reloadOwner&&!WfeSourceCooldowns::g_initialized&&!WfeSourceBuffs::g_initialized&&
    !WfeSourceBuffs::Layout::g_destructor&&!WfeSourceBuffs::Layout::g_thread&&!WfeSourceBuffs::Layout::g_api.point&&
    !WfeSourceHealthText::g_installed&&!WfeSourceHealthText::g_reloadOwner&&!WfeSourceBars::g_installed&&!WfeSourceDamage::g_installed&&!WfeSourceDamage::g_reloadOwner&&
    !WfeSourceTooltips::g_installed&&!WfeSourceTooltips::g_reloadOwner&&!WfeSourceGraphics::g_installed&&!WfeSourceFastMenu::g_installed&&
    !WfeSourceUtilities::g_initialized&&!WfeSourceUtilities::g_reloadOwner&&!WfeSourceUtilities::g_destructor&&!WfeSourceUtilities::g_thread&&!WfeSourceUtilities::g_api.clear&&
    !WfeSourceCamera::g_initialized&&!WfeSourceCamera::g_reloadOwner&&!WfeSourceCamera::g_installed&&!WfeSourceCamera::g_nativeInstalled&&!WfeSourceCamera::g_pendingHooks.token&&!WfeSourceCamera::g_reset&&!WfeSourceCamera::g_set&&
    std::none_of(WfeSourceCamera::g_natives.begin(),WfeSourceCamera::g_natives.end(),[](PVOID entry){return entry!=nullptr;})&&
    !WfeSourceCursor::g_initialized&&!WfeSourceCursor::g_thread&&!WfeSourceRender::g_before&&
    !WfeSourceInterfaceControls::g_installed&&!WfeSourceInterfaceControls::g_update&&
    !WfeSourceInterface::g_initialized&&!WfeSourceInterface::g_settings.InterfaceModification&&WfeSourceInterface::g_policy.empty()&&!WfeSourceInterface::g_policyUi&&!WfeSourceInterface::g_restoringPolicy&&
    WfeSourceInterface::g_layout.empty()&&!WfeSourceInterface::g_layoutUi&&!WfeSourceInterface::g_restoringLayout&&!WfeSourceInterface::g_layoutEpoch&&!WfeSourceInterface::g_boardUpdates[0]&&!WfeSourceInterface::g_boardUpdates[1]&&!WfeSourceInterface::g_boardUpdating&&!WfeSourceInterface::g_boardCall.ui&&!WfeSourceInterface::g_heroState&&!WfeSourceInterface::g_heroUpdating&&!WfeSourceInterface::g_heroCall.button&&!WfeSourceLayoutLifetime::ready&&!WfeSourceLayoutLifetime::destroyed&&
    FullScreenSwitcher::g_utilityShortcut.load()==VK_F11&&!WfeSourceWindow::g_installed&&!WfeSourceRender::g_installed;
}
bool NoUi(){return !WfeSourceRanges::g_active&&!WfeSourceRanges::g_captured.id&&!WfeSourceRangeQueries::g_active&&!WfeSourceDecals::g_active&&
    std::all_of(WfeSourceDecals::g_slots.begin(),WfeSourceDecals::g_slots.end(),[](const auto& slot){return slot.id==-1;})&&!WfeSourceInterfaceControls::g_active&&!WfeSourceInterface::g_active&&!WfeSourceInterface::g_hidden&&WfeSourceInterface::g_records.empty()&&!FullScreenSwitcher::g_started&&!FullScreenSwitcher::g_stop&&!FullScreenSwitcher::g_windowState.window&&
    !WfeSourceCamera::g_active&&!WfeSourceCamera::g_camera&&!WfeSourceCamera::g_fog.owned&&WfeSourceFrames::g_frames.empty()&&WfeSourceSprites::g_frames.empty()&&WfeSourceSprites::g_glues.empty()&&WfeSourceSprites::g_cooldowns.empty()&&WfeSourceBars::g_records.empty()&&WfeSourceDamage::g_tags.empty()&&
    !WfeSourceUtilities::g_wideOwned&&!WfeSourceUtilities::g_board.generation&&!WfeSourceBuffs::Layout::g_grid&&WfeSourceBuffs::Layout::g_icons.empty()&&!WfeSourceBuffs::Layout::g_bar.frame&&
    !WfeSourceInput::g_timer&&!WfeSourceAutoCast::g_timer&&!WfeSourceAutoCast::g_active;
}
bool CopyImage(HMODULE source,WfeSource::GameImage& destination){
    const auto base=reinterpret_cast<uintptr_t>(source);
    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    const DWORD size=nt->OptionalHeader.SizeOfImage;
    auto copy=static_cast<BYTE*>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    if(!copy)return false;
    size_t offset=0;
    while(offset<size){
        MEMORY_BASIC_INFORMATION info{};if(!VirtualQuery(reinterpret_cast<void*>(base+offset),&info,sizeof(info)))return false;
        const auto length=(std::min)(size-offset,info.RegionSize-(base+offset-reinterpret_cast<uintptr_t>(info.BaseAddress)));
        if(info.State==MEM_COMMIT&&!(info.Protect&(PAGE_GUARD|PAGE_NOACCESS)))std::memcpy(copy+offset,reinterpret_cast<void*>(base+offset),length);
        offset+=length;
    }
    const auto reloc=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    const uint32_t delta=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(copy)-base);
    size_t at=reloc.VirtualAddress,end=at+reloc.Size;
    while(at+sizeof(IMAGE_BASE_RELOCATION)<=end){
        const auto block=reinterpret_cast<const IMAGE_BASE_RELOCATION*>(copy+at);
        if(block->SizeOfBlock<sizeof(*block)||at+block->SizeOfBlock>end)return false;
        const auto entries=reinterpret_cast<const WORD*>(block+1);
        for(unsigned i=0;i<(block->SizeOfBlock-sizeof(*block))/2;++i){
            const auto kind=entries[i]>>12;const auto rva=block->VirtualAddress+(entries[i]&0xFFF);
            if(kind==IMAGE_REL_BASED_HIGHLOW&&rva+4<=size)*reinterpret_cast<uint32_t*>(copy+rva)+=delta;
            else if(kind!=IMAGE_REL_BASED_ABSOLUTE)return false;
        }
        at+=block->SizeOfBlock;
    }
    destination={reinterpret_cast<uintptr_t>(copy),size};
    return FlushInstructionCache(GetCurrentProcess(),copy,size)!=FALSE;
}
bool CopyGame(HMODULE source){
    if(!CopyImage(source,image))return false;
    // This fixture has no initialized renderer/UI/units; startup must not create any.
    WfeSource::Memory::Write(image.Address(0xBC5420),uintptr_t{});
    WfeSource::Memory::Write(image.Address(0xBE6350),uintptr_t{});
    return true;
}
}
// A preceding platform component also hooks Game.dll's pause routine. The
// private image must remain compatible without calling any copied game code.
void __fastcall PriorPause(uintptr_t, uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
int main(int argc,char** argv){
    using namespace Fixture;int failures=0;
    auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    wchar_t path[32768]{};GetFullPathNameW(L"../../../plugin/Game.dll",_countof(path),path,nullptr);gamePath=path;
    const auto original=LoadLibraryExW(path,nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&CopyGame(original),"readonly 1.27a input creates a private relocated startup fixture without executing game code");
    if(!image.base){if(original)FreeLibrary(original);return 1;}
    if(argc>1&&std::strcmp(argv[1],"--default-settings")==0){
        WfeSettings settings;
        check(!settings.InterfaceSlimCursor,"cold startup keeps slim cursor disabled by default");
        check(!WfeSourceRuntime::Initialize(settings)&&WfeSourceRuntime::Active(),"all production modules start from the default profile");
        auto next=settings;next.DamageTextSize=19;
        const auto error=WfeSourceRuntime::ReloadSettings(next);
        check(!error&&WfeSourceDamage::g_settings.DamageTextSize==19&&!WfeSourceCursor::g_settings.InterfaceSlimCursor,
            "default-disabled cursor permits the whole production settings transaction without enabling itself");
        const auto signature=image.Address(0x2C0945);const auto saved=WfeSource::Memory::Value<BYTE>(signature);
        WfeSource::Memory::Write(signature,BYTE{0xCC});next.InterfaceSlimCursor=true;next.DamageTextSize=21;
        check(WfeSourceRuntime::ReloadSettings(next)&&WfeSourceDamage::g_settings.DamageTextSize==19&&!WfeSourceCursor::g_settings.InterfaceSlimCursor,
            "hot enabling validates optional cursor ABI before publishing any other setting");
        WfeSource::Memory::Write(signature,saved);
        check(!WfeSourceRuntime::ReloadSettings(next)&&WfeSourceCursor::g_settings.InterfaceSlimCursor&&WfeSourceDamage::g_settings.DamageTextSize==21,
            "default-disabled cursor can be enabled after verified preparation");
        FreeLibrary(original);return failures?1:0;
    }
    const bool priorPause=argc>1&&std::strcmp(argv[1],"--prior-pause-hook")==0;
    const bool unknownPause=argc>1&&std::strcmp(argv[1],"--unknown-pause-hook")==0;
    PVOID previousPause=reinterpret_cast<PVOID>(image.Address(0x354240));
    uintptr_t wrapperAddr=0,slotAddr=0;
    if(priorPause||unknownPause){
        PVOID priorHook=reinterpret_cast<PVOID>(PriorPause);
        if(priorPause){
            const auto platform=LoadLibraryExW(L"../../../runtime/japi-2.0.9/plugin/warcraft3/kkapi_local_plugin.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
            const bool copied=platform&&CopyImage(platform,platformImage);
            if(platform)FreeLibrary(platform);
            for(DWORD off=0x1000;copied&&off+21<=platformImage.size;++off){
                const auto cand=platformImage.Address(off,21);
                if(cand&&WfeSource::Memory::Matches(cand,{0x80,0x3D})&&WfeSource::Memory::Value<BYTE>(cand+6)==0&&
                    WfeSource::Memory::Matches(cand+7,{0x74,7,0xA1})&&WfeSource::Memory::Matches(cand+14,{0xFF,0xE0,0x33,0xC0,0xC2,0x14,0})){
                    wrapperAddr=cand;slotAddr=WfeSource::Memory::Value<uintptr_t>(cand+10);break;
                }
            }
            if(copied&&!wrapperAddr&&platformImage.size>=0x2000){
                // OpenDzAPI clean-room kkapi_local_plugin.dll does not hook PauseGame; synthesize a valid
                // legacy-format pause wrapper inside the private test copy so PauseSignature chain checks still run.
                const uintptr_t synthFlag=platformImage.Address(0x1800,4);
                const uintptr_t synthSlot=platformImage.Address(0x1804,4);
                const uintptr_t synthCode=platformImage.Address(0x1820,21);
                DWORD oldProt=0;
                if(synthFlag&&synthSlot&&synthCode&&VirtualProtect(reinterpret_cast<void*>(synthFlag),0x100,PAGE_EXECUTE_READWRITE,&oldProt)){
                    uint8_t stub[21]={0x80,0x3D,0,0,0,0,0x00, 0x74,0x07,0xA1,0,0,0,0, 0xFF,0xE0,0x33,0xC0,0xC2,0x14,0x00};
                    const uint32_t flagVa=static_cast<uint32_t>(synthFlag);
                    const uint32_t slotVa=static_cast<uint32_t>(synthSlot);
                    std::memcpy(stub+2,&flagVa,4);
                    std::memcpy(stub+10,&slotVa,4);
                    *reinterpret_cast<uint8_t*>(synthFlag)=1u;
                    std::memcpy(reinterpret_cast<void*>(synthCode),stub,sizeof(stub));
                    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(synthCode),sizeof(stub));
                    wrapperAddr=synthCode;slotAddr=synthSlot;
                }
            }
            check(copied&&wrapperAddr&&slotAddr,"platform pause wrapper test harness is ready without invoking DLL entry point");
            if(!copied||!wrapperAddr||!slotAddr)return 1;
            priorHook=reinterpret_cast<PVOID>(wrapperAddr);
        }
        const bool attached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
            DetourAttach(&previousPause,priorHook)==NO_ERROR&&DetourTransactionCommit()==NO_ERROR;
        check(attached,"platform-style pause hook is installed before the production assistance runtime");
        if(!attached)return 1;
        if(priorPause)WfeSource::Memory::Write(slotAddr,reinterpret_cast<uintptr_t>(previousPause));
    }
    if(priorPause){
        using namespace WfeSource;
        check(WfeSourceWindow::PauseSignature(image),"bundled KKAPI wrapper and original trampoline are recognized as a compatible pause chain");
        const auto trampoline=reinterpret_cast<uintptr_t>(previousPause),wrapper=wrapperAddr;
        auto rejectByte=[&](uintptr_t address,const char* name){
            DWORD protection=0,ignored=0;
            const auto saved=Memory::Value<BYTE>(address);
            const bool changed=VirtualProtect(reinterpret_cast<void*>(address),1,PAGE_EXECUTE_READWRITE,&protection)&&
                Memory::Write(address,BYTE(saved^1));
            check(changed&&!WfeSourceWindow::PauseSignature(image),name);
            Memory::Write(address,saved);VirtualProtect(reinterpret_cast<void*>(address),1,protection,&ignored);
        };
        rejectByte(wrapper+7,"modified platform wrapper branch is rejected");
        rejectByte(trampoline,"modified original trampoline prologue is rejected");
        rejectByte(trampoline+10,"a trampoline resuming at a different game address is rejected");
        rejectByte(image.Address(0x354240+14),"a compatible platform hook cannot hide modifications in the remaining game body");
        rejectByte(image.Address(0x354240+5),"an unrecognized entry patch layout is rejected");
        auto rejectPointer=[&](uintptr_t address,const char* name){
            const auto saved=Memory::Value<uintptr_t>(address);Memory::Write(address,uintptr_t{1});
            check(!WfeSourceWindow::PauseSignature(image),name);Memory::Write(address,saved);
        };
        rejectPointer(wrapper+2,"platform enable flag outside its module is rejected");
        rejectPointer(wrapper+10,"platform original-function slot outside its module is rejected");
        rejectPointer(slotAddr,"an unreadable original trampoline fails closed");
        const auto savedModule=platformImage;platformImage={};
        check(!WfeSourceWindow::PauseSignature(image),"an identical-looking redirection without the loaded KKAPI module is rejected");
        platformImage=savedModule;
    }
    const std::vector<BYTE> baseline(reinterpret_cast<BYTE*>(image.base),reinterpret_cast<BYTE*>(image.base)+image.size);
    FullScreenSwitcher::ExchangeUtilityShortcut(VK_F11);
    WfeSettings settings;settings.InterfaceAllyAbilityBar=true;settings.InterfaceModification=true;settings.InterfaceUpperMenuBar=settings.InterfaceResourceBar=false;settings.InterfaceMinimap=settings.InterfacePeonBar=settings.InterfaceTimeOfDay=settings.InterfaceHeroBar=false;settings.InterfaceAbilityBar=settings.InterfaceItemBar=settings.InterfaceInfoBar=settings.InterfaceBlackBars=false;settings.InterfaceReplayPanel=settings.InterfaceLeaderboard=settings.InterfaceMultiboard=false;settings.InterfaceConsole=settings.InterfaceInventoryCover=false;settings.InterfaceMinimapButtons=settings.InterfacePortrait=settings.InterfaceTooltip=settings.InterfaceMouseTooltip=false;settings.InterfaceHeroOverheadTip=false;settings.InterfaceSlimCursor=true;settings.UtilityInterfaceKey="Alt+F10";settings.UtilityWideScreenKey="Alt+F11";settings.UtilityWindowModeKey="Alt+F12";settings.CameraModifiable=true;settings.CameraOverrideKey="F12";settings.HeroHotkeys=true;settings.UnitSaveKey="F8";settings.UnitSelectKey="F9";settings.UnitAutoSelectKey="F10";settings.UnitClearSelectionKey="F11";
    if(unknownPause){
        calls=0;const auto error=WfeSourceRuntime::Initialize(settings);
        check(error&&Empty()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0,
            "unknown pause redirection is rejected and the preceding hook survives rollback unchanged");
        check(error&&std::strstr(error,"pause at Game.dll+0x354240")&&std::strstr(error,"E9 "),
            "rejected hooks identify the failing function, RVA and actual entry bytes in the loader log");
        if(original)FreeLibrary(original);
        return failures?1:0;
    }
    bool rollback=true;
    for(int stage=0;stage<17;++stage){
        fail=stage;calls=0;const auto error=WfeSourceRuntime::Initialize(settings);
        const bool restored=error&&calls==stage+1&&Empty()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&NoUi()&&
            std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
        if(!restored)std::cout<<"stage "<<stage<<": "<<(error?error:"unexpected success")<<" calls="<<calls<<'\n';
        rollback=rollback&&restored;if(!restored)break;
    }
    check(rollback,"every actual source initializer rolls back earlier hooks and owned patches at all 17 failure boundaries");
    bool elementRollback=rollback;
    if(rollback)for(const auto rva:{0x382178u,0x383452u,0x38451Fu,0x99244Cu+0xD4u,0x994620u+0xD0u}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[rva]=0;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        elementRollback=elementRollback&&error&&std::strstr(error,"Source interface instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        WfeSource::Memory::Write(code,saved);elementRollback=elementRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(elementRollback,"all three HUD constructors and both CFrame visibility tables reject incompatible ABI and roll back every preceding module");
    rollback=rollback&&elementRollback;
    bool layoutRollback=rollback;
    if(rollback)for(const auto rva:{0xBB2D1u,0x383607u,0x38360Du,0x384D9Cu,0x98F364u+0x18u,0xBCE40u,0x3504F4u}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[rva]=0;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        layoutRollback=layoutRollback&&error&&std::strstr(error,"Source interface layout instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        WfeSource::Memory::Write(code,saved);layoutRollback=layoutRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(layoutRollback,"native control constructors body identity all button slots and size getters reject incompatible startup and roll back all modules");
    rollback=rollback&&layoutRollback;
    if(rollback){
        const auto code=image.Address(0xBCE40);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0xBCE40]=0;
        WfeSource::Hooks::Batch batch;bool disabledLayout=batch.Start()==NO_ERROR;
        if(disabledLayout){
            WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
            WfeSettings native;native.InterfaceMinimapButtons=native.InterfacePortrait=native.InterfaceTooltip=native.InterfaceMouseTooltip=false;
            fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledLayout=!error&&calls==1&&WfeSourceInterface::g_layout.empty()&&!WfeSourceInterface::g_layoutUi&&NoUi();
            batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledLayout=disabledLayout&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        }
        WfeSource::Memory::Write(code,saved);
        check(disabledLayout,"disabled native interface relocation does not require or invoke tooltip size getter ABI");
        rollback=rollback&&disabledLayout&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    bool blackBarsRollback=rollback;
    if(rollback)for(const auto rva:{0x35EFFEu,0x35F000u,0x35F004u,0x35F00Au}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[rva]=0;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        blackBarsRollback=blackBarsRollback&&error&&std::strstr(error,"Source black-bar viewport instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        WfeSource::Memory::Write(code,saved);blackBarsRollback=blackBarsRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(blackBarsRollback,"world viewport constructor opcodes and both native identities reject incompatible startup and roll back all modules");rollback=rollback&&blackBarsRollback;
    if(rollback){
        const auto code=image.Address(0x35F004);const auto saved=WfeSource::Memory::Value<BYTE>(code);WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0x35F004]=0;
        WfeSource::Hooks::Batch batch;bool disabledBlackBars=batch.Start()==NO_ERROR;
        if(disabledBlackBars){WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
            WfeSettings native;native.InterfaceBlackBars=false;fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledBlackBars=!error&&calls==1&&WfeSourceInterface::g_layout.empty()&&NoUi();batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledBlackBars=disabledBlackBars&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;}
        WfeSource::Memory::Write(code,saved);check(disabledBlackBars,"disabled interface does not require or invoke additional black-bar viewport ABI");rollback=rollback&&disabledBlackBars;
    }
    bool panelRollback=rollback;
    if(rollback)for(const auto rva:{0xBFC09u,0xBF771u,0x380F8Cu,0xBF8D0u,0xBF8E5u,0xBFA70u,0xBFA85u,0xBF9AAu,0xBF9C6u,0xB9D3Au,0xB9CD2u,0xB8CACu}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[rva]=0;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        panelRollback=panelRollback&&error&&std::strstr(error,"Source console and inventory-cover instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        WfeSource::Memory::Write(code,saved);panelRollback=panelRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(panelRollback,"console and cover constructors parent fields region visibility and draw-list ABI reject incompatible startup and roll back all modules");rollback=rollback&&panelRollback;
    if(rollback){
        const auto code=image.Address(0xBF8D0);const auto saved=WfeSource::Memory::Value<BYTE>(code);WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0xBF8D0]=0;
        WfeSource::Hooks::Batch batch;bool disabledPanel=batch.Start()==NO_ERROR;
        if(disabledPanel){WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
            WfeSettings native;native.InterfaceConsole=native.InterfaceInventoryCover=false;fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledPanel=!error&&calls==1&&WfeSourceInterface::g_policy.empty()&&WfeSourceInterface::g_layout.empty()&&NoUi();batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledPanel=disabledPanel&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;}
        WfeSource::Memory::Write(code,saved);check(disabledPanel,"disabled interface and unused HUD utility require no console or inventory-cover ABI");rollback=rollback&&disabledPanel;
    }
    bool infoBarRollback=rollback;
    if(rollback)for(const auto rva:{0xB8C2Eu,0xB8C30u,0x95C8A4u+0x64u,0x95C8A4u+0x68u,0x99197Cu+0x64u,0x99197Cu+0x68u}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        const auto changed=BYTE(saved^0x80u);WfeSource::Memory::Write(code,changed);auto damaged=baseline;damaged[rva]=changed;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        const bool rejected=error&&std::strstr(error,"Source info-bar and console layout instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        if(!rejected)std::cerr<<"Info-bar ABI fixture rva="<<std::hex<<rva<<std::dec<<" calls="<<calls<<" error="<<(error?error:"none")<<'\n';
        infoBarRollback=infoBarRollback&&rejected;
        WfeSource::Memory::Write(code,saved);infoBarRollback=infoBarRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(infoBarRollback,"info-bar and console class and visibility ABI mismatches reject startup and roll back all modules");rollback=rollback&&infoBarRollback;
    if(rollback){
        const auto code=image.Address(0x99197C+0x64);const auto saved=WfeSource::Memory::Value<BYTE>(code);WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0x99197C+0x64]=0;
        WfeSource::Hooks::Batch batch;bool disabledInfoBar=batch.Start()==NO_ERROR;
        if(disabledInfoBar){WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
            WfeSettings native;native.InterfaceInfoBar=false;fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledInfoBar=!error&&calls==1&&WfeSourceInterface::g_layout.empty()&&NoUi();batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledInfoBar=disabledInfoBar&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;}
        WfeSource::Memory::Write(code,saved);check(disabledInfoBar,"disabled interface does not require or invoke additional info-bar layout ABI");rollback=rollback&&disabledInfoBar;
    }
    bool replayRollback=rollback;
    if(rollback)for(const auto rva:{0x383be1u,0x383be3u,0x383be7u,0x383be9u,0x383b6eu,0x383b70u,0xb3819u,0xb381bu,0xb3821u,0xb3823u,0xbbfaeu,0xbbfb0u,0xbbd2eu,0xbbd30u,0xbfb24u,0xbfb26u,0x39769cu,0x39773fu,0x397809u,0x3978cdu,0x397994u,0x397a59u,0x397ae2u,0x397b11u,0x993b98u,0x993b9cu,0x993b20u,0x993b24u,0x95cb20u,0x95cb24u,0x95ca94u,0x95ca98u,0x95c428u,0x95c42cu}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);const auto changed=BYTE(saved^0x80u);
        WfeSource::Memory::Write(code,changed);auto damaged=baseline;damaged[rva]=changed;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        const bool sharedFont=rva==0xBFB24||rva==0xBFB26;
        const bool rejected=error&&std::strstr(error,sharedFont?"Source buff-agent instructions":"Source replay-panel instructions")&&calls==(sharedFont?6u:17u)&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        if(!rejected)std::cerr<<"Replay ABI fixture rva="<<std::hex<<rva<<std::dec<<" calls="<<calls<<" error="<<(error?error:"none")<<'\n';
        replayRollback=replayRollback&&rejected;WfeSource::Memory::Write(code,saved);replayRollback=replayRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(replayRollback,"34 replay ABI mismatches reject startup and roll back all modules");rollback=rollback&&replayRollback;
    if(rollback){
        const auto code=image.Address(0x383BE1);const auto saved=WfeSource::Memory::Value<BYTE>(code);const auto changed=BYTE(saved^0x80u);
        WfeSource::Memory::Write(code,changed);auto damaged=baseline;damaged[0x383BE1]=changed;
        WfeSource::Hooks::Batch batch;bool disabledReplay=batch.Start()==NO_ERROR;
        if(disabledReplay){WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;WfeSettings native;
            native.InterfaceReplayPanel=false;fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledReplay=!error&&calls==1&&NoUi();batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledReplay=disabledReplay&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;}
        WfeSource::Memory::Write(code,saved);check(disabledReplay,"disabled interface and unused HUD utility require no replay ABI or controls");rollback=rollback&&disabledReplay;
    }
    bool boardRollback=rollback;
    const std::vector<DWORD> boardAbiRvas{0x356900u,0x356A3Au,0x356A31u,0x356BF0u,0x356D60u,0x356D25u,
        0x381E84u,0x381E86u,0x381E8Au,0x381E90u,0x3BF247u,0x3BF249u,0x3BF24Du,0x3BF253u,
        0x356954u,0x35695Cu,0x356C19u,0x356C34u,0x356C68u,0x99293Cu+0xD0u,0x99293Cu+0xD4u,0x99532Cu+0xD0u,0x99532Cu+0xD4u};
    if(rollback)for(const auto rva:boardAbiRvas){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);const auto changed=BYTE(saved^0x80u);
        WfeSource::Memory::Write(code,changed);auto damaged=baseline;damaged[rva]=changed;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        const bool rejected=error&&std::strstr(error,rva==0x356BF0?"Source utility instructions":"Source leaderboard and multiboard instructions")&&calls==(rva==0x356BF0?12u:17u)&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        if(!rejected)std::cerr<<"Board ABI fixture rva="<<std::hex<<rva<<std::dec<<" calls="<<calls<<" error="<<(error?error:"none")<<'\n';
        boardRollback=boardRollback&&rejected;WfeSource::Memory::Write(code,saved);boardRollback=boardRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(boardRollback,"board update hooks constructors secondary identities modal selectors and visibility ABI mismatches reject startup and roll back all modules");rollback=rollback&&boardRollback;
    if(rollback){
        const auto code=image.Address(0x356900);const auto saved=WfeSource::Memory::Value<BYTE>(code);const auto changed=BYTE(saved^0x80u);
        WfeSource::Memory::Write(code,changed);auto damaged=baseline;damaged[0x356900]=changed;
        WfeSource::Hooks::Batch batch;bool disabledBoards=batch.Start()==NO_ERROR;
        if(disabledBoards){WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;WfeSettings native;
            native.InterfaceLeaderboard=native.InterfaceMultiboard=false;fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledBoards=!error&&calls==1&&!WfeSourceInterface::g_boardUpdates[0]&&!WfeSourceInterface::g_boardUpdates[1]&&NoUi();batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledBoards=disabledBoards&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;}
        WfeSource::Memory::Write(code,saved);check(disabledBoards,"disabled interface and unused HUD utility require no board update ABI or hooks");rollback=rollback&&disabledBoards;
    }
    bool commandRollback=rollback;
    if(rollback)for(const auto rva:{0x37FCC3u,0x37FCC5u,0x37FE4Cu,0x37FE4Eu,0x381C25u,0x381C27u,0x381147u,0x381279u,0x381E07u,0x990030u+0x64u,0x990030u+0x68u,0x98F6A8u+0x64u,0x98F6A8u+0x68u,0x991900u+0x64u,0x991900u+0x68u}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);const auto changed=BYTE(saved^0x80u);
        WfeSource::Memory::Write(code,changed);auto damaged=baseline;damaged[rva]=changed;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        const bool rejected=error&&std::strstr(error,"Source command and inventory layout instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        if(!rejected)std::cerr<<"Command UI ABI fixture rva="<<std::hex<<rva<<std::dec<<" calls="<<calls<<" error="<<(error?error:"none")<<'\n';
        commandRollback=commandRollback&&rejected;WfeSource::Memory::Write(code,saved);commandRollback=commandRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(commandRollback,"command inventory texture-slot pair-vector and class ABI mismatches reject startup and roll back all modules");rollback=rollback&&commandRollback;
    if(rollback){
        const auto code=image.Address(0x381E07);const auto saved=WfeSource::Memory::Value<BYTE>(code);WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0x381E07]=0;
        WfeSource::Hooks::Batch batch;bool disabledCommands=batch.Start()==NO_ERROR;
        if(disabledCommands){WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
            WfeSettings native;native.InterfaceAbilityBar=native.InterfaceItemBar=false;fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(native);
            disabledCommands=!error&&calls==1&&WfeSourceInterface::g_layout.empty()&&NoUi();batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            disabledCommands=disabledCommands&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;}
        WfeSource::Memory::Write(code,saved);check(disabledCommands,"disabled interface does not require or invoke additional command and inventory ABI");rollback=rollback&&disabledCommands;
    }
    bool heroRollback=rollback;
    if(rollback)for(const auto rva:{0x3809C7u,0x3B2C90u,0x990E44u+0x30u}){
        const auto code=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[rva]=0;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        const auto expected=rva==0x3809C7u?"Source interface instructions":"Source hero-bar instructions";
        heroRollback=heroRollback&&error&&std::strstr(error,expected)&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        WfeSource::Memory::Write(code,saved);heroRollback=heroRollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(heroRollback,"hero root constructor native indicator setter and derived visibility ABI reject incompatible startup and roll back all modules");
    rollback=rollback&&heroRollback;
    bool cancelledHero=rollback;
    if(rollback)for(unsigned cycle=0;cycle<128&&cancelledHero;++cycle){
        WfeSource::Hooks::Batch batch;
        cancelledHero=batch.Start()==NO_ERROR;
        if(!cancelledHero)break;
        WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
        WfeSettings heroOnly;heroOnly.InterfaceModification=true;heroOnly.InterfaceHeroBar=false;
        fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(heroOnly);
        cancelledHero=!error&&calls==1&&WfeSourceInterface::g_initialized&&WfeSourceInterface::g_heroState&&WfeSourceLayoutLifetime::destroyed&&NoUi();
        batch.Cancel();WfeSourceLayoutLifetime::ready=false;
        cancelledHero=cancelledHero&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(cancelledHero,"128 cancelled real hero-hook transactions clear callbacks cached ownership and staged detours without touching game UI");
    rollback=rollback&&cancelledHero;
    bool noHeroHook=rollback;
    if(rollback){
        const auto code=image.Address(0x3B2C90);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0x3B2C90]=0;
        for(unsigned choice=0;choice<2&&noHeroHook;++choice){
            WfeSource::Hooks::Batch batch;noHeroHook=batch.Start()==NO_ERROR;if(!noHeroHook)break;
            WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
            WfeSettings nativeHero;nativeHero.InterfaceModification=choice!=0;nativeHero.InterfaceHeroBar=choice!=0;
            fail=-1;calls=0;const auto error=WfeSourceInterface::Initialize(nativeHero);
            noHeroHook=!error&&calls==1&&WfeSourceInterface::g_initialized&&!WfeSourceInterface::g_heroState&&NoUi();
            batch.Cancel();WfeSourceLayoutLifetime::ready=false;
            noHeroHook=noHeroHook&&Empty()&&NoUi()&&!WfeSource::Hooks::state.active&&
                std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        }
        WfeSource::Memory::Write(code,saved);
        noHeroHook=noHeroHook&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    check(noHeroHook,"native hero defaults and a disabled master require no indicator hook or matching setter ABI");
    rollback=rollback&&noHeroHook;
    if(rollback){
        const auto code=image.Address(0x383C64);const auto saved=WfeSource::Memory::Value<BYTE>(code);
        WfeSource::Memory::Write(code,BYTE{0});auto damaged=baseline;damaged[0x383C64]=0;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        check(error&&std::strstr(error,"Source interface instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0,
            "unrecognized native resource-bar ABI rolls back every staged source module and all HUD policy state");
        WfeSource::Memory::Write(code,saved);rollback=rollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    if(rollback){
        const auto cursorCode=image.Address(0xC9670);const auto saved=WfeSource::Memory::Value<BYTE>(cursorCode);
        WfeSource::Memory::Write(cursorCode,BYTE{0});auto damaged=baseline;damaged[0xC9670]=0;fail=-1;calls=0;
        const auto cursorError=WfeSourceRuntime::Initialize(settings);
        check(cursorError&&std::strstr(cursorError,"Source cursor instructions")&&calls==17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0,
            "a cursor ABI failure after hero-tip staging rolls back every preceding hook callback and interface component");
        WfeSource::Memory::Write(cursorCode,saved);
        rollback=rollback&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
    }
    bool allyRollback=rollback;
    if(rollback)for(const auto rva:{0x66E710u,0x66E713u,0x392830u,0x3927F0u,0x392851u,0x392811u,0x39285Du,0x39281Du,0x392869u,0x392829u,0x660E40u,0x660EAAu,0x660D90u,0x660E0Au,0x651530u,0x651531u,0x651535u,0x65153Au,0x65153Fu,0x37350u,0x30E9A0u,0x46F440u,0x46F485u,0xA4A7F0u,0xA4A720u,0x668670u,0x66ADB0u}){
        const auto address=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(address);const BYTE changed=saved^0x80;
        WfeSource::Memory::Write(address,changed);auto damaged=baseline;damaged[rva]=changed;fail=-1;calls=0;
        const auto error=WfeSourceRuntime::Initialize(settings);
        const bool ok=error&&calls<=17&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&
            std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
        if(!ok)std::cout<<"Ally ABI boundary "<<std::hex<<rva<<std::dec<<": "<<(error?error:"unexpected success")<<" calls="<<calls<<'\n';
        allyRollback=allyRollback&&ok;WfeSource::Memory::Write(address,saved);
    }
    check(allyRollback,"all 27 ally ABI boundaries roll back the complete source runtime including shared helper failures");rollback=rollback&&allyRollback;
    bool rangeRollback=rollback;
    if(rollback){
        auto ranges=settings;ranges.RangeAttackKey="Ctrl+Alt+Shift+F8";
        fail=17;calls=0;const auto missing=WfeSourceRuntime::Initialize(ranges);
        rangeRollback=missing&&calls==18&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0;
        check(rangeRollback,"missing optional range Game image rolls back all earlier source startup state");
        for(const auto rva:{0x996E0u,0x99710u,0x99877u,0x9D030u,0x9D032u,0x37350u,0xA4A800u,0x6516E0u,0x6516E6u,0x651754u,0x65175Cu,0x3ADF0u,0x3ADFDu,0x3AE57u,0x46F440u,0x46F485u,0x68EDF0u,0x68EE1Bu,0x2A4B0u,0x76D400u,0x76D44Du,0x76D43Eu,0x76D445u,0x771083u,0x771084u,0x71325Eu,0x713268u,0x71333Fu,0x71337Au,0x713386u,0x736750u,0x736760u,0x73676Eu,0x736788u,0x73678Fu}){
            const auto address=image.Address(rva);const auto saved=WfeSource::Memory::Value<BYTE>(address);const BYTE changed=saved^0x80;
            WfeSource::Memory::Write(address,changed);auto damaged=baseline;damaged[rva]=changed;fail=-1;calls=0;
            const auto error=WfeSourceRuntime::Initialize(ranges);
            const bool ok=error&&calls<=18&&Empty()&&NoUi()&&!WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0;
            if(!ok)std::cout<<"Range ABI boundary "<<std::hex<<rva<<std::dec<<": "<<(error?error:"unexpected success")<<" calls="<<calls<<'\n';
            rangeRollback=rangeRollback&&ok;WfeSource::Memory::Write(address,saved);
        }
        check(rangeRollback,"all 35 range focus query and ground-image ABI boundaries roll back the full runtime and every private byte");
        const auto address=image.Address(0x996E0);const auto saved=WfeSource::Memory::Value<BYTE>(address);WfeSource::Memory::Write(address,BYTE(saved^0x80));auto damaged=baseline;damaged[0x996E0]^=0x80;
        fail=-1;calls=0;const auto ignored=WfeSourceRanges::Initialize(settings);
        check(!ignored&&!calls&&Empty()&&NoUi()&&std::memcmp(reinterpret_cast<void*>(image.base),damaged.data(),image.size)==0,"unconfigured circle controls require no range ABI or native startup work");WfeSource::Memory::Write(address,saved);
    }
    rollback=rollback&&rangeRollback;
    if(rollback){
        auto sharedOff=settings;sharedOff.runtimeUnlockFPS=false;fail=-1;calls=0;
        {
            WfeSource::Hooks::Batch transaction;
            const bool prepared=transaction.Start()==NO_ERROR&&!WfeSourceGraphics::Initialize(sharedOff);
            check(prepared&&WfeSourceGraphics::g_installed&&WfeSourceGraphics::g_settings.Graphics&&
                WfeSource::Memory::Matches(image.Address(0x5FCF9),{0x83,0xE0,0xFB}),
                "shared FPS unlock opt-out keeps original private game instructions while retaining graphics and display hooks");
        }
        check(Empty()&&NoUi()&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0,
            "cancelled shared graphics initialization restores every private byte and ownership state");
    }
    if(rollback){
        settings.RangeAttackKey="Ctrl+Alt+Shift+F8";fail=-1;calls=0;const auto error=WfeSourceRuntime::Initialize(settings);
        if(error)std::cout<<error<<'\n';
        check(!error&&Ready()&&calls==18&&WfeSourceRanges::g_initialized&&WfeSourceRangeQueries::g_initialized&&WfeSourceDecals::g_initialized&&WfeSourceRuntime::Active()&&!WfeSource::Hooks::state.active,
            "all actual source modules commit together through the production runtime");
        check(NoUi(),"successful production startup still creates no frames, game input, timers or workers before map events");
        check(WfeSource::Memory::Value<BYTE>(image.Address(0xA92B0))==0xE9&&
            WfeSource::Memory::Value<BYTE>(image.Address(0xE3770))==0xE9&&
            WfeSource::Memory::Value<BYTE>(image.Address(0x3B71A0))==0xE9,
            "frame lifecycle, rendering and tooltip hooks are active only in the private fixture");
    }
    if(WfeSourceRuntime::Active()){
        auto live=settings;live.AutoCast=false;live.BuffDuration=false;live.Cooldowns=false;live.CustomBars=false;
        live.DamageTextSize=19;live.LanDelayMs=222;live.ManaBarColor="FF44AAFF";
        const auto error=WfeSourceRuntime::ReloadSettings(live);if(error)std::cout<<error<<'\n';
        check(!error&&!WfeSourceAutoCast::g_settings.AutoCast&&!WfeSourceBuffs::g_settings.BuffDuration&&
            !WfeSourceCooldowns::g_settings.Cooldowns&&!WfeSourceBars::g_settings.CustomBars&&WfeSourceBars::g_settings.ManaBarColor=="FF44AAFF"&&
            WfeSourceDamage::g_settings.DamageTextSize==19&&WfeSourcePatches::g_settings.LanDelayMs==222&&WfeSourceRuntime::Active(),
            "the real whole-source coordinator publishes inner checkboxes colors sizes and delay instructions while keeping the runtime active");
        check(NoUi(),"whole settings publication creates no native UI resources or game calls in the lobby");
        auto invalid=live;invalid.DamageTextSize=-1;
        check(WfeSourceRuntime::ReloadSettings(invalid)&&WfeSourceDamage::g_settings.DamageTextSize==19&&!WfeSourceRuntime::g_reloading,
            "invalid whole-source settings preserve every published provider and release the reload guard");
        const auto address=image.Address(0x845EE0);const auto previous=*reinterpret_cast<BYTE*>(address);
        *reinterpret_cast<BYTE*>(address)=0xCC;live.LanDelayMs=333;live.AutoCast=true;
        check(WfeSourceRuntime::ReloadSettings(live)&&!WfeSourceAutoCast::g_settings.AutoCast&&
            WfeSourcePatches::g_settings.LanDelayMs==222&&*reinterpret_cast<BYTE*>(address)==0xCC&&!WfeSourceRuntime::g_reloading,
            "a changed owned instruction cancels all prepared real-module settings without partial publication or overwriting foreign code");
        *reinterpret_cast<BYTE*>(address)=previous;
    }
    if(original)FreeLibrary(original);
    // Active hooks deliberately retain the private image until this fixture process exits.
    // No game byte is executed and no proprietary image is written to disk or distributed.
    return failures?1:0;
}

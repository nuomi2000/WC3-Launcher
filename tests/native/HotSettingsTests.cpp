#include "../../dllloader/dllloader/HotSettingsRuntime.cpp"
#include <iostream>
#include <thread>
namespace Fixture {
std::vector<int> calls;int fail=-1;bool failRollback=false,core=false,wfe=true;unsigned stormState=1;
SmartCastSettings input;
LanBroadcastSettings lanBroadcast;
const char* Apply(int step,int value){calls.push_back(step*10+value);return (step==fail&&value==2)||(failRollback&&step==1&&value==1)?"fixture rejected settings":nullptr;}
}
namespace MapReveal {const char* Reload(const MapRevealSettings& c){return Fixture::Apply(0,c.cameraStep/100);}}
namespace UnitInfo {const char* Reload(const UnitInfoSettings& c){return Fixture::Apply(1,c.fontSize/12);}}
namespace SmartCast {const char* Reload(const SmartCastSettings& c){const auto error=Fixture::Apply(2,c.inventorySmartCast?1:2);if(!error)Fixture::input=c;return error;}}
namespace TradeDisplay {const char* Reload(const TradeDisplaySettings& c){return Fixture::Apply(3,c.durationSeconds);}}
namespace PlatformPlayerName {const char* Reload(const PlatformSimulationSettings& c){return Fixture::Apply(4,c.mapLevel);}}
namespace FullScreenSwitcher {bool Reload(const FullScreenSettings& c){return !Fixture::Apply(5,c.windowedPercent/40);}}
namespace WarcraftHelperIntegration {const char* Reload(const WarcraftHelperSettings& c){return Fixture::Apply(6,c.targetFps/100);}}
namespace WfeSourceRuntime {bool Active(){return Fixture::wfe;}const char* ReloadSettings(const WfeSettings& c){return Fixture::Apply(7,c.LanDelayMs/100);}}
namespace WfeSharedCore {bool Active(){return Fixture::core;}const char* Reload(const WfeSettings& c){return Fixture::Apply(7,c.GraphicsFpsLimit/100);}}
namespace GameWindowControls {bool Update(const Settings& c){return !Fixture::Apply(8,c.layout.width/1000);}}
namespace StormBreakerRuntime {unsigned Status(){return Fixture::stormState;}bool Reload(const StormBreakerSettings&){return !Fixture::Apply(9,2);}}
namespace LanBroadcastBridge {void UpdateConfig(const LanBroadcastSettings& c){Fixture::lanBroadcast=c;}}
int main(){
    using namespace HotSettingsRuntime;unsigned failures=0;
    const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    ModuleConfig old,next;
    old.cheatEnabled=old.showUnitInfoEnabled=old.showTradeEnabled=old.platformLocalValuesEnabled=true;
    old.smartCast.inventory=old.smartCast.smartCast=true;
    old.wfe.HeroHotkeys=false;old.wfe.QuickChat=false;old.unitInfo.chatText="";
    old.mapReveal.cameraStep=100;old.unitInfo.fontSize=12;old.tradeDisplay.durationSeconds=1;
    old.platformSimulation.mapLevel=1;old.fullscreen.windowedPercent=40;old.warcraftHelper.targetFps=100;
    old.wfe.LanDelayMs=100;old.sharedFeatures.startupWindow=GameWindowLayout{};old.sharedFeatures.startupWindow->width=1000;
    next=old;next.unitInfo.fontSize=24;next.smartCast.inventorySmartCast=false;next.tradeDisplay.durationSeconds=2;
    next.platformSimulation.mapLevel=2;next.fullscreen.windowedPercent=80;next.warcraftHelper.targetFps=200;
    next.wfe.LanDelayMs=200;next.sharedFeatures.startupWindow->width=2000;
    next.cheatEnabled=false;next.showUnitInfoEnabled=false;next.smartCast.inventory=false;next.smartCast.smartCast=false;next.memoryOptimizationEnabled=true;
    PreserveSwitches(next,old);
    check(next.cheatEnabled&&next.showUnitInfoEnabled&&!next.smartCast.inventory&&!next.smartCast.smartCast&&!next.memoryOptimizationEnabled&&!next.smartCast.inventorySmartCast,
        "runtime preserves other main switches while allowing both input masters and inner checkboxes to change");
    auto result=Apply(next,old);
    check(!result.error&&Fixture::calls==std::vector<int>({12,22,32,42,52,62,72,82}),"all enabled inner providers update in one owner-thread request");
    check(!Fixture::input.inventory&&!Fixture::input.smartCast,"disabling both input masters still reaches the input provider");
    for(int failure:{1,2,3,4,5,6,7,8}){
        Fixture::calls.clear();Fixture::fail=failure;result=Apply(next,old);
        check(result.error&&!result.restartRequired&&(failure==1?Fixture::calls==std::vector<int>{12}:Fixture::calls.back()==11),"provider rejection preserves the rejected provider and rolls back only earlier successful publications");
        if(failure>2)check(Fixture::input.inventory&&Fixture::input.smartCast,"a later rejection restores both previously running input masters");
    }
    Fixture::calls.clear();Fixture::fail=7;Fixture::failRollback=true;result=Apply(next,old);
    check(result.error&&result.restartRequired,"a rollback failure is explicitly reported as requiring restart");
    Fixture::fail=-1;Fixture::failRollback=false;Fixture::calls.clear();
    next.cheatEnabled=false;next.smartCast.inventory=false;next.smartCast.smartCast=false;next.showUnitInfoEnabled=false;
    next.showTradeEnabled=false;next.platformLocalValuesEnabled=false;next.platformPlayerNameEnabled=false;
    Fixture::wfe=false;Fixture::core=true;result=Apply(next,next);
    check(!result.error&&Fixture::calls.size()==5&&!Fixture::input.inventory&&!Fixture::input.smartCast,"shared optimization remains reloadable with disabled input settings published without enabling them");
    auto enabled=next;enabled.smartCast.inventory=true;enabled.smartCast.smartCast=true;Fixture::calls.clear();result=Apply(enabled,next);
    check(!result.error&&Fixture::input.inventory&&Fixture::input.smartCast,"both input masters can be enabled after a disabled startup");
    ModuleConfig conflicting;conflicting.cheatEnabled=true;conflicting.wfe.UtilityMouseLockKey="F11";
    conflicting.fullScreenSwitcherEnabled=true;conflicting.fullscreen.shortcut="F11";
    Fixture::calls.clear();result=Apply(conflicting,old);
    check(result.error&&Fixture::calls.empty(),"effective running master switches are checked for cross-feature key conflicts before any provider mutates");
    conflicting.fullScreenSwitcherEnabled=false;conflicting.windowsChatKeys.push_back({'E',2});
    conflicting.showUnitInfoEnabled=true;
    check(!HotSettingsKeys::Valid(conflicting),"Windows chat cannot silently steal the running unit-information shortcut");
    check(!HotSettingsKeys::WindowsChatKey("Win+F11")&&HotSettingsKeys::WindowsChatKey("Alt+Enter").code==VK_RETURN,
        "Windows-only chords remain distinct while Alt Enter overlaps native fullscreen correctly");
    ModuleConfig running;running.cheatEnabled=true;running.wfe.HeroHotkeys=false;running.wfe.QuickChat=true;
    running.wfe.QuickChatBindings=std::vector<WfeChatBinding>{{"Ctrl+Alt+Shift+F12","native"}};
    check(!HotSettingsKeys::WindowsAvailable(running,{VK_F12,7}),"Windows query uses the running cold master and native chat chord");
    running.cheatEnabled=false;
    check(HotSettingsKeys::WindowsAvailable(running,{VK_F12,7}),"disabled running master releases only its own native hotkeys");
    running.windowsChatKeys.push_back({VK_F12,7});
    check(HotSettingsKeys::WindowsAvailable(running,{VK_F12,7}),"native ownership query ignores the querying Windows chat's own saved row");
    running.fullScreenSwitcherEnabled=true;running.fullscreen.shortcut="F12";
    check(!HotSettingsKeys::WindowsAvailable(running,{VK_F12,0})&&HotSettingsKeys::WindowsAvailable(running,{VK_F12,8}),"fullscreen ownership remains distinct from Windows-modified chords");
    ModuleConfig mapKeys;mapKeys.cheatEnabled=false;mapKeys.mapHackEnabled=true;
    check(!HotSettingsKeys::WindowsAvailable(mapKeys,{VK_OEM_PLUS,4}),"map camera reserves the physical Shift Plus alias in the running ownership query");
    mapKeys.windowsChatKeys.push_back({VK_OEM_PLUS,4});
    check(!HotSettingsKeys::Valid(mapKeys),"live configuration cannot publish Windows chat over the physical map Plus alias");
    check(HotSettingsKeys::WindowsAvailable(mapKeys,{VK_OEM_PLUS,1}),"Ctrl Plus remains distinct from the physical Shift Plus alias");
    mapKeys.mapReveal.cameraEnabled=false;
    check(HotSettingsKeys::WindowsAvailable(mapKeys,{VK_OEM_PLUS,4}),"disabled map camera releases both physical Plus variants");
    mapKeys.mapReveal.toggleKey="Plus";
    check(!HotSettingsKeys::WindowsAvailable(mapKeys,{VK_OEM_PLUS,4}),"the Shift Plus alias also covers a custom map toggle without the camera");
    auto memory=old;memory.memoryOptimizationEnabled=true;Fixture::calls.clear();Fixture::stormState=4;
    result=Apply(memory,memory);check(result.error&&result.restartRequired&&Fixture::calls.empty(),"unrecoverable background memory failure blocks further publications and requests restart");
    Fixture::stormState=2;result=Apply(memory,memory);check(result.error&&result.busy&&!result.restartRequired&&Fixture::calls.empty(),"pending memory transaction reports busy before any other provider changes");
    Fixture::stormState=1;Fixture::wfe=true;
    auto lanNext=old;lanNext.lanBroadcast.enhance=true;lanNext.lanBroadcast.peerIps={"26.18.42.9"};
    result=Apply(lanNext,old);
    check(!result.error&&Fixture::lanBroadcast.enhance&&Fixture::lanBroadcast.peerIps==std::vector<std::string>{"26.18.42.9"},
        "LanBroadcastBridge live reload updates enhance and peerIps without restart");
    return failures?1:0;
}

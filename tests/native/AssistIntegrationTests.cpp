#include "../../dllloader/dllloader/AssistIntegration.h"
#include "../../dllloader/dllloader/AssistSourceRuntime.h"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <limits>
#include <vector>
#include <set>

// Boundary fixture: integration tests never initialize real game hooks or input.
unsigned runtimeAttempts=0;
namespace WfeSourceBars { Palette DefaultPalette(){ return {}; } }
namespace WfeSourceRuntime {
bool Active(){return false;}
const char* Initialize(const WfeSettings&,const WfeSourceTooltips::Labels&,const WfeSourceBars::Palette&){
    ++runtimeAttempts;return "Fixture: no game execution";
}
}

static int RunSingleMain(int argc, char** argv);
int main(int argc, char** argv) {
    if(argc>=4&&std::string(argv[1])=="--batch"&&((argc-2)%2)==0){
        for(int i=2;i<argc;i+=2){
            char* pairArgv[3]={argv[0],argv[i],argv[i+1]};
            if(int rc=RunSingleMain(3,pairArgv))return rc;
        }
        return 0;
    }
    return RunSingleMain(argc,argv);
}
static int RunSingleMain(int argc, char** argv) {
    if(argc==3&&std::string(argv[1])=="--camera-defaults-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
        check(!value.CameraModifiable&&value.CameraDefaultDistance==20000.123456789&&value.CameraDefaultHeight==-1000.123456789&&value.CameraDefaultIncline==-56.123456789&&value.CameraDefaultRotation==720.123456789,"managed precise signed and multi-turn camera defaults reach native JSON without enabling controls");
        const auto defaults=WfeSettings::Parse(nlohmann::json::object());
        check(!defaults.CameraModifiable&&defaults.CameraDefaultDistance==1650&&defaults.CameraDefaultHeight==0&&defaults.CameraDefaultIncline==304&&defaults.CameraDefaultRotation==90,"old native JSON retains the original camera initial values and disabled switch");
        const std::array<double WfeSettings::*,4> members{&WfeSettings::CameraDefaultDistance,&WfeSettings::CameraDefaultHeight,&WfeSettings::CameraDefaultIncline,&WfeSettings::CameraDefaultRotation};
        const std::array<const char*,4> names{"CameraDefaultDistance","CameraDefaultHeight","CameraDefaultIncline","CameraDefaultRotation"};
        for(size_t i=0;i<names.size();++i){
            for(const auto& bad:std::vector<nlohmann::json>{nullptr,true,"2200",nlohmann::json::array(),nlohmann::json::object(),1e300,-1e300}){
                bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{names[i],bad}});}catch(const std::exception&){rejected=true;}check(rejected,"native camera defaults reject incorrect numeric types and unrepresentable values");
            }
            for(double bad:{std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity()}){auto invalid=value;invalid.*members[i]=bad;check(!invalid.Valid(),"native camera defaults reject non-finite values before any hook");}
            for(double bound:{-static_cast<double>((std::numeric_limits<float>::max)()),static_cast<double>((std::numeric_limits<float>::max)())}){auto edge=value;edge.*members[i]=bound;check(edge.Valid(),"native camera default accepts each exact finite float endpoint");}
            for(double outside:{std::nextafter(static_cast<double>((std::numeric_limits<float>::max)()),std::numeric_limits<double>::infinity()),-std::nextafter(static_cast<double>((std::numeric_limits<float>::max)()),std::numeric_limits<double>::infinity())}){auto invalid=value;invalid.*members[i]=outside;check(!invalid.Valid(),"native camera default rejects the immediate double outside the finite float range");}
        }
        const auto profile=value.Profile();std::ofstream output(std::string(argv[2])+".native.ini",std::ios::binary);output.write(profile.data(),profile.size());output.close();
        check(static_cast<bool>(output),"native camera profile is emitted for the formal launcher importer");
        return failures?1:0;
    }
    if(argc==3&&std::string(argv[1])=="--profile-export-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto settings=WfeSettings::Parse(json);
        unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
        check(!WfeSettings{}.LegacyConfig&&!WfeSettings::Parse(nlohmann::json::object()).LegacyConfig,"native defaults and old JSON never enable legacy profile export");
        check(settings.LegacyConfig&&!settings.QuickChat&&!settings.InterfaceModification&&settings.InterfaceUpgraded&&settings.DamageTextSize==15&&settings.CameraDistanceStep==75.123456789,"managed export selection and saved game opt-outs reach native JSON unchanged");
        check(settings.QuickChatBindings&&settings.QuickChatBindings->size()==2&&settings.QuickChatBindings->front().Message==u8"  隊友 ; # = \t訊息  ","native settings preserve disabled and blank chat rows with literal UTF-8 text");
        const auto profile=settings.Profile();const std::string key="LEGACYCONFIG = ";const auto at=profile.find(key);
        check(at!=std::string::npos&&profile.find(key,at+1)==std::string::npos&&profile.find("LEGACYCONFIG = yes\r\n")!=std::string::npos,"native legacy profile emits one saved original export choice");
        check(!WfeSettings::Parse(nlohmann::json{{"LegacyConfig",false}}).LegacyConfig,"an explicit disabled export value remains disabled natively");
        for(const auto& invalid:nlohmann::json::array({nullptr,1,"yes",nlohmann::json::array(),nlohmann::json::object()})){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{"LegacyConfig",invalid}});}catch(...){rejected=true;}
            check(rejected,"native profile export setting rejects non-boolean JSON");
        }
        return failures?1:0;
    }
    if(argc==4&&std::string(argv[1])=="--profile-json"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;
        const auto settings=WfeSettings::Parse(json);const auto profile=settings.Profile();
        std::ofstream output(argv[3],std::ios::binary);output.write(profile.data(),profile.size());return output?0:1;
    }
    if(argc==3&&std::string(argv[1])=="--enforce-hotkeys-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
        check(!WfeSettings{}.EnforceHotkeys&&!WfeSettings::Parse(nlohmann::json::object()).EnforceHotkeys,"native old profiles and defaults never enable hotkey enforcement");
        check(value.EnforceHotkeys&&!value.AutoCast&&!value.FastMenu&&value.DamageTextSize==15&&value.CommandBindings[12].Key=="Ctrl+1","managed enforcement and saved opt-outs reach native settings without altered values");
        const auto text=value.Profile();const std::string key="ENFORCEHOTKEYS = ";const auto at=text.find(key);
        check(at!=std::string::npos&&text.find(key,at+1)==std::string::npos&&text.find("ENFORCEHOTKEYS = yes\r\n")!=std::string::npos,"native profile exports exactly one original enforcement key with the saved enabled value");
        check(WfeSettings{}.Profile().find("ENFORCEHOTKEYS = no\r\n")!=std::string::npos,"default native profile preserves original disabled enforcement");
        for(const auto bad:std::vector<nlohmann::json>{nullptr,1,"yes",nlohmann::json::array(),nlohmann::json::object()}){bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{"EnforceHotkeys",bad}});}catch(const std::exception&){rejected=true;}check(rejected,"native enforcement boolean parsing matches strict managed types");}
        return failures?1:0;
    }
    if(argc==3&&std::string(argv[1])=="--upgraded-interface-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;auto value=WfeSettings::Parse(json);
        unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
        check(!WfeSettings{}.InterfaceUpgraded,"native upgraded interface defaults to disabled");
        check(value.InterfaceModification&&value.InterfaceUpgraded&&value.InterfaceAutoAspectRatio&&value.InterfaceAspectRatio==4&&!value.InterfaceItemBar&&value.DamageTextSize==15,"managed upgraded UI preserves both native switches ratio IDs and other display choices");
        const auto enabled=[](const WfeSettings& s){const auto text=s.Profile();const auto section=text.find("[UPGRADEDUI]");return section!=std::string::npos&&text.find("ISENABLED = yes\r\n",section)==section+std::string("[UPGRADEDUI]\r\n").size();};
        check(enabled(value),"native INI enables upgraded UI when both saved switches are enabled");
        value.InterfaceModification=false;check(!enabled(value)&&value.InterfaceUpgraded,"disabled interface master exports no without discarding the saved upgraded choice");
        value.InterfaceModification=true;value.InterfaceUpgraded=false;check(!enabled(value),"disabled upgrade flag exports no independently of the interface master");
        for(const auto bad:std::vector<nlohmann::json>{nullptr,1,"yes",nlohmann::json::array(),nlohmann::json::object()}){bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{"InterfaceUpgraded",bad}});}catch(const std::exception&){rejected=true;}check(rejected,"native upgraded UI boolean parsing matches managed strict types");}
        return failures?1:0;
    }
    if(argc==3&&std::string(argv[1])=="--range-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
        const WfeSettings defaults;check(!defaults.RangesConfigured()&&!defaults.RangeCustomColors&&defaults.RangeAttackColor=="FF00FFFF"&&defaults.RangeSightColor=="FF00FFFF"&&defaults.RangeSpellColor=="FF00FFFF","native range defaults retain empty hold keys and original cyan colors");
        check(value.RangeAttackKey=="F8"&&value.RangeAttackHoverKey=="Shift+F8"&&value.RangeSightKey=="Alt+F8"&&value.RangeSpellKey=="Ctrl"&&value.RangeSpellHoverKey=="Ctrl+F9"&&value.RangeCustomColors&&value.RangeAttackColor=="FF123456"&&value.RangeSightColor=="AA234567"&&value.RangeSpellColor=="00345678","managed range fields reach native settings without changed values");
        for(const std::string line:{"DRAWATTACK = F8","DRAWATTACKONHOVER = Shift+F8","DRAWSIGHTRADIUS = Alt+F8","DRAWSPELLAOE = Ctrl","DRAWSPELLAOEONHOVER = Ctrl+F9","ATTACKCOLOUR = 0xFF123456","SIGHTRADIUSCOLOUR = 0xAA234567","SPELLAOECOLOUR = 0x00345678"}){
            const auto key=line.substr(0,line.find(" = ")+3);const auto first=text.find(key);
            check(first!=std::string::npos&&text.find(key,first+1)==std::string::npos&&text.find(line+"\r\n")!=std::string::npos,"each original range INI field appears exactly once with its saved value");
        }
        auto rejected=[](const nlohmann::json& data){try{WfeSettings::Parse(data);return false;}catch(const std::exception&){return true;}};
        for(const auto name:{"RangeAttackKey","RangeAttackHoverKey","RangeSightKey","RangeSpellKey","RangeSpellHoverKey"}){
            bool valid=true;for(const char* good:{"","F8","Ctrl","Alt","Shift","Ctrl+Alt+Shift+F12","MButton","Shift+XButton1"})valid=valid&&!rejected(nlohmann::json{{name,good}});
            check(valid,"native range hold grammar matches managed supported keyboard mouse and helper bindings");
            bool invalid=true;for(const nlohmann::json bad:std::vector<nlohmann::json>{nullptr,1,true,nlohmann::json::array(),nlohmann::json::object(),"WheelUp","WheelDown","Enter","Ctrl+","Ctrl+Ctrl+F8","Win+F8","bad\ntext",std::string(41,'x')})invalid=invalid&&rejected(nlohmann::json{{name,bad}});
            check(invalid,"native range holds reject malformed types wheel events and unbounded keys");
        }
        bool colors=true;for(const auto name:{"RangeAttackColor","RangeSightColor","RangeSpellColor"})for(const nlohmann::json bad:std::vector<nlohmann::json>{nullptr,1,true,"","FFF","FFFFFFFFF","FFGG0000","0xFF00FF"})colors=colors&&rejected(nlohmann::json{{name,bad}});
        check(colors,"native range colors require exactly eight ARGB hexadecimal digits");
        for(const nlohmann::json bad:std::vector<nlohmann::json>{nullptr,1,"yes"})check(rejected(nlohmann::json{{"RangeCustomColors",bad}}),"native range color switch requires an actual JSON boolean");
        WfeSettings shared;shared.RangeAttackKey="F8";shared.RangeSightKey="f8";shared.RangeSpellKey=shared.SelfCastKey="Ctrl";check(shared.Valid(),"range controls allow shared circle keys and pure helper modifiers");
        WfeSettings conflict;conflict.RangeAttackKey="Q";conflict.CommandBindings[0].Key="q";check(!conflict.Valid(),"range controls cannot consume the same configured source command chord");
        for(auto member:{&WfeSettings::UnitSaveKey,&WfeSettings::UtilityPauseKey,&WfeSettings::CameraOverrideKey,&WfeSettings::SelfCastKey,&WfeSettings::AutocastToggleKey}){WfeSettings item;item.RangeAttackKey="Ctrl+F8";item.*member="ctrl+f8";check(!item.Valid(),"native range conflicts reject duplicate existing action chords");}
        WfeSettings hero;hero.RangeAttackKey="F1";hero.HeroHotkeys=true;check(!hero.Valid(),"range hero conflicts respect enabled original hero hotkeys");hero.HeroHotkeys=false;check(hero.Valid(),"disabled hero hotkeys do not reserve range keys");
        WfeSettings chat;chat.RangeAttackKey="NumPad6";chat.QuickChat=true;check(!chat.Valid(),"range holds cannot steal enabled quick-chat input");chat.QuickChat=false;check(chat.Valid(),"disabled quick chat does not reserve a range key");
        return failures?1:0;
    }
    if(argc==3&&std::string(argv[1])=="--ally-ability-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceAllyAbilityBar||value.InterfaceModification||!value.InterfaceAbilityBar||!value.InterfaceItemBar)return 1;
        const WfeSettings defaults;if(defaults.InterfaceAllyAbilityBar||defaults.InterfaceModification)return 1;
        const std::string needle="ISALLYABILITYBAR = ";const auto first=text.find(needle);
        if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find("ISALLYABILITYBAR = yes\r\n")==std::string::npos)return 1;
        for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("yes")}){
            try{WfeSettings::Parse(nlohmann::json{{"InterfaceAllyAbilityBar",item}});return 1;}catch(const std::exception&){}
        }
        std::cout<<"PASS managed native ally ability display reaches unique original key independently of interface master\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--replay-ui-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceReplayPanel||!value.InterfaceLeaderboard||!value.InterfaceMultiboard)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceReplayPanel||defaults.InterfaceModification)return 1;
        const std::string needle="ISREPLAYPANEL = ";const auto first=text.find(needle);
        if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find("ISREPLAYPANEL = no\r\n")==std::string::npos)return 1;
        for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            try{WfeSettings::Parse(nlohmann::json{{"InterfaceReplayPanel",item}});return 1;}catch(const std::exception&){}
        }
        std::cout<<"PASS managed native replay display reaches unique original key with board choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--board-ui-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceLeaderboard||value.InterfaceMultiboard||!value.InterfaceBlackBars||!value.InterfaceAbilityBar||!value.InterfaceItemBar)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceLeaderboard||!defaults.InterfaceMultiboard||defaults.InterfaceModification)return 1;
        for(const auto key:{"ISLEADERBOARD","ISMULTIBOARD"}){const auto needle=std::string(key)+" = ";const auto first=text.find(needle);
            if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find(std::string(key)+" = no\r\n")==std::string::npos)return 1;}
        for(const auto key:{"InterfaceLeaderboard","InterfaceMultiboard"})for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            try{WfeSettings::Parse(nlohmann::json{{key,item}});return 1;}catch(const std::exception&){}
        }
        std::cout<<"PASS managed native board display settings reach unique original keys with unrelated choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--command-ui-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceAbilityBar||value.InterfaceItemBar||!value.InterfaceInfoBar||!value.InterfaceInventoryCover||!value.InterfaceConsole)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceAbilityBar||!defaults.InterfaceItemBar||defaults.InterfaceModification)return 1;
        for(const auto key:{"ISABILITYBAR","ISITEMBAR"}){const auto needle=std::string(key)+" = ";const auto first=text.find(needle);
            if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find(std::string(key)+" = no\r\n")==std::string::npos)return 1;}
        for(const auto key:{"InterfaceAbilityBar","InterfaceItemBar"})for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            try{WfeSettings::Parse(nlohmann::json{{key,item}});return 1;}catch(const std::exception&){}
        }
        std::cout<<"PASS managed native command and inventory settings reach unique original keys with unrelated choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--info-bar-settings-parity"){
        std::ifstream input(argv[2]);if(!input)return 1;nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceInfoBar||!value.InterfaceConsole||!value.InterfaceInventoryCover||!value.InterfaceBlackBars||!value.InterfaceHeroBar)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceInfoBar||defaults.InterfaceModification)return 1;
        const std::string needle="ISINFOBAR = ";const auto first=text.find(needle);
        if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find("ISINFOBAR = no\r\n")==std::string::npos)return 1;
        for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            try{WfeSettings::Parse(nlohmann::json{{"InterfaceInfoBar",item}});return 1;}catch(const std::exception&){}
        }
        std::cout<<"PASS managed native info-bar settings reach a unique original key with other saved choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--black-bars-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceBlackBars||!value.InterfaceConsole||!value.InterfaceInventoryCover||!value.InterfaceHeroBar)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceBlackBars||defaults.InterfaceModification)return 1;
        const std::string needle="ISBLACKBARS = ";const auto first=text.find(needle);
        if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find("ISBLACKBARS = no\r\n")==std::string::npos)return 1;
        for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            try{WfeSettings::Parse(nlohmann::json{{"InterfaceBlackBars",item}});return 1;}catch(const std::exception&){}
        }
        if(runtimeAttempts)return 1;
        std::cout<<"PASS managed native black-bar settings reach a unique original key with other saved choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--hud-panels-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceConsole||value.InterfaceInventoryCover||!value.InterfacePortrait||!value.InterfaceHeroBar||!value.InterfaceMouseTooltip)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceConsole||!defaults.InterfaceInventoryCover||defaults.InterfaceModification)return 1;
        for(const auto key:{"ISCONSOLE","ISINVENTORYCOVER"}){
            const auto needle=std::string(key)+" = ";const auto first=text.find(needle);
            if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find(std::string(key)+" = no\r\n")==std::string::npos)return 1;
        }
        for(const auto key:{"InterfaceConsole","InterfaceInventoryCover"})for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{key,item}});}catch(...){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed native console and cover settings reach unique original keys with unrelated choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--hud-controls-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceMinimapButtons||value.InterfacePortrait||value.InterfaceTooltip||value.InterfaceMouseTooltip||!value.InterfaceHeroBar||!value.InterfaceMinimap||!value.InterfaceHeroOverheadTip||value.InterfaceSlimCursor)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceMinimapButtons||!defaults.InterfacePortrait||!defaults.InterfaceTooltip||!defaults.InterfaceMouseTooltip||defaults.InterfaceModification)return 1;
        for(const auto key:{"ISMINIMAPBUTTONS","ISPORTRAIT","ISTOOLTIP","ISATTACHTOOLTIP"}){
            const auto needle=std::string(key)+" = ";const auto first=text.find(needle);
            if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find(std::string(key)+" = no\r\n")==std::string::npos)return 1;
        }
        for(const auto key:{"InterfaceMinimapButtons","InterfacePortrait","InterfaceTooltip","InterfaceMouseTooltip"})for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{key,item}});}catch(...){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed native layout controls reach unique original keys without changing unrelated interface settings\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--hero-bar-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceHeroBar||!value.InterfaceUpperMenuBar||!value.InterfaceResourceBar||!value.InterfaceMinimap||!value.InterfacePeonBar||!value.InterfaceTimeOfDay||!value.InterfaceHeroOverheadTip||value.InterfaceSlimCursor)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceHeroBar||defaults.InterfaceModification)return 1;
        const std::string needle="ISHEROBAR = ";const auto first=text.find(needle);
        if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos||text.find("ISHEROBAR = no\r\n")==std::string::npos)return 1;
        for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{"InterfaceHeroBar",item}});}catch(...){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed native hero-bar setting reaches one original profile field with unrelated interface choices preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--hud-elements-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||!value.InterfaceUpperMenuBar||!value.InterfaceResourceBar||value.InterfaceMinimap||value.InterfacePeonBar||value.InterfaceTimeOfDay||!value.InterfaceHeroOverheadTip||value.InterfaceSlimCursor)return 1;
        const WfeSettings defaults;if(!defaults.InterfaceMinimap||!defaults.InterfacePeonBar||!defaults.InterfaceTimeOfDay||defaults.InterfaceModification)return 1;
        for(const auto key:{"ISMINIMAP","ISPEONBAR","ISTIMEOFDAYINDICATOR","ISUPPERMENUBAR","ISRESOURCEBAR"}){
            const auto needle=std::string(key)+" = ";const auto first=text.find(needle);
            if(first==std::string::npos||text.find(needle,first+1)!=std::string::npos)return 1;
        }
        for(const auto key:{"ISMINIMAP","ISPEONBAR","ISTIMEOFDAYINDICATOR"})if(text.find(std::string(key)+" = no\r\n")==std::string::npos)return 1;
        for(const auto key:{"InterfaceMinimap","InterfacePeonBar","InterfaceTimeOfDay"})for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{key,item}});}catch(...){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed native minimap peon and time settings reach unique original profile fields with unrelated features preserved\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--hud-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.InterfaceModification||value.InterfaceUpperMenuBar||value.InterfaceResourceBar||!value.InterfaceHeroOverheadTip||value.InterfaceSlimCursor||text.find("ISCUSTOMUIDRAW = yes\r\nISUPPERMENUBAR = no\r\nISRESOURCEBAR = no\r\n")==std::string::npos)return 1;
        const WfeSettings defaults;if(defaults.InterfaceModification||!defaults.InterfaceUpperMenuBar||!defaults.InterfaceResourceBar)return 1;
        for(const auto key:{"InterfaceModification","InterfaceUpperMenuBar","InterfaceResourceBar"})for(const auto item:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("no")}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{key,item}});}catch(...){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed native HUD visibility settings reach original profile fields without enabling unrelated features\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--camera-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto text=value.Profile();
        if(!value.CameraModifiable||value.CameraDistanceStep!=75||value.CameraHeightStep!=25||value.CameraInclineStep!=5||value.CameraRotationStep!=15||value.CameraFarZ!=12345||value.CameraFogZ!=23456||value.CameraDistanceMin!=300||value.CameraDistanceMax!=9000||value.CameraHeightMin!=-250||value.CameraHeightMax!=2500||value.CameraOverrideKey!="Ctrl+F12"||value.CameraRestoreKey!="Alt+F12"||value.CameraDistanceKey!="Ctrl"||value.CameraHeightKey!="Alt"||value.CameraInclineKey!="Shift"||value.CameraRotationKey!="Space"||text.find("CAMERAMODIFIABLE = yes")==std::string::npos||text.find("FARZ = 12345")==std::string::npos||text.find("FOGZ = 23456")==std::string::npos||text.find("CAMERAOVERRRIDE = Ctrl+F12")==std::string::npos)return 1;
        for(const char* bad:{R"({"CameraDistanceMin":9000})",R"({"CameraHeightMin":3000})",R"({"CameraFarZ":99})",R"({"CameraFogZ":1000001})",R"({"CameraDistanceStep":0})",R"({"CameraInclineStep":361})",R"({"CameraModifiable":1})",R"({"CameraOverrideKey":"Ctrl"})",R"({"CameraDistanceKey":"WheelUp"})",R"({"CameraHeightKey":null})",R"({"CameraOverrideKey":"F8","CameraRestoreKey":"f8"})",R"({"CameraOverrideKey":"NumPad6"})",R"({"CameraOverrideKey":"F1","HeroHotkeys":true})",R"({"CameraOverrideKey":"F8","UtilityMouseLockKey":"F8"})"}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(bad));}catch(...){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed camera settings reach native bounds modifiers and legacy profile with malformed values rejected\n";return 0;
    }

    if(argc==3&&std::string(argv[1])=="--quick-chat-boundary"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto rows=value.ChatBindings();
        if(rows.size()!=256||rows.front().Key!="A"||rows.back().Key!="Ctrl+Alt+Shift+5"||value.Profile().find("Key255 = Ctrl+Alt+Shift+5\r\nMsg255 = row255")==std::string::npos)return 1;
        bool rejected=false;json["QuickChatBindings"].push_back({{"Key","F10"},{"Message","overflow"}});try{WfeSettings::Parse(json);}catch(...){rejected=true;}if(!rejected)return 1;
        std::cout<<"PASS 256 managed quick-chat rows reach native parsing and legacy export while a 257th row is rejected before allocation\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--quick-chat-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto rows=value.ChatBindings();const auto profile=value.Profile();
        if(!value.QuickChat||value.QuickChatSendToAll||rows.size()!=4||rows[1].Key!="Ctrl+F10"||rows[1].Message!=u8"盟友提醒"||rows[3].Key!="Alt+WheelUp"||profile.find("SENDTOALL = no\r\nKey0 = NumPad6\r\nMsg0 = first\r\nKey1 = Ctrl+F10\r\n")==std::string::npos||profile.find("Key3 = Alt+WheelUp")==std::string::npos)return 1;
        std::cout<<"PASS managed multiple quick-chat rows and ally-only channel reach native parsing and sequential legacy profile unchanged\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--interface-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto profile=value.Profile();
        if(value.InterfaceHeroOverheadTip||profile.find("ISHEROOVERHEADTIP = no\r\n")==std::string::npos||profile.find("ISCUSTOMUIDRAW = no\r\n")==std::string::npos||!WfeSettings{}.InterfaceHeroOverheadTip)return 1;
        for(const auto& bad:nlohmann::json::array({{{"InterfaceHeroOverheadTip",nullptr}},{{"InterfaceHeroOverheadTip",1}},{{"InterfaceHeroOverheadTip","no"}}})){
            bool rejected=false;try{WfeSettings::Parse(bad);}catch(const std::exception&){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS managed hero-tip opt-out reaches strict native parsing and the original visibility profile without enabling other interface switches\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--cursor-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);const auto profile=value.Profile();
        if(!value.InterfaceSlimCursor||!value.InterfaceAutoAspectRatio||value.InterfaceAspectRatio!=3||profile.find("ISSLIMCURSOR = yes\r\n")==std::string::npos||profile.find("ISAUTOASPECTRATIO = yes\r\nASPECTRATIOID = 3\r\n")==std::string::npos||profile.find("ISCUSTOMUIDRAW = no\r\n")==std::string::npos)return 1;
        for(const auto& bad:nlohmann::json::array({{{"InterfaceSlimCursor",nullptr}},{{"InterfaceSlimCursor",1}},{{"InterfaceAutoAspectRatio","yes"}},{{"InterfaceAspectRatio",nullptr}},{{"InterfaceAspectRatio",true}},{{"InterfaceAspectRatio","3"}},{{"InterfaceAspectRatio",1.5}},{{"InterfaceAspectRatio",-1}},{{"InterfaceAspectRatio",5}},{{"InterfaceAspectRatio",0xFFFFFFFFFFFFFFFFull}}})){
            bool rejected=false;try{WfeSettings::Parse(bad);}catch(const std::exception&){rejected=true;}if(!rejected)return 1;
        }
        if(WfeSettings::Parse(nlohmann::json{{"InterfaceAspectRatio",4}}).InterfaceAspectRatio!=4)return 1;
        std::cout<<"PASS managed slim cursor and aspect settings reach strict native parsing and all original profile fields\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--utility-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        const std::array<std::string,9> keys{"Ctrl+F8","Alt+F9","Shift+F10","XButton1","Ctrl+MButton","Shift+WheelUp","Alt+F12","Ctrl+Alt+F12","Shift+F12"};
        const std::array<std::string,9> names{"UTILMOUSELOCK","UTILPAUSE","UTILCLEARMESSAGES","UTILCLEARCHAT","UTILTOGGLEMULTIBOARD","UTILSHOWHIDEMULTIBOARD","UTILWINDOWMODE","UTILWIDESCREEN","UTILUI"};
        const auto values=value.UtilityKeys();const auto profile=value.Profile();
        for(size_t i=0;i<keys.size();++i)if(*values[i]!=keys[i]||profile.find(names[i]+" = "+keys[i]+"\r\n")==std::string::npos){std::cerr<<"FAIL utility key/profile mismatch at "<<i<<": "<<keys[i]<<'\n';return 1;}
        for(const char* invalid:{R"({"UtilityWindowModeKey":null})",R"({"UtilityWindowModeKey":1})",R"({"UtilityWindowModeKey":"Ctrl+Ctrl+F8"})",R"({"UtilityWindowModeKey":"F8","CameraOverrideKey":"F8"})",R"({"UtilityWindowModeKey":"F8","UnitSaveKey":"F8"})",R"({"UtilityWindowModeKey":"F8","UtilityMouseLockKey":"F8"})",R"({"UtilityWindowModeKey":"F1","HeroHotkeys":true})",R"({"UtilityWindowModeKey":"NumPad6"})"}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(invalid));}catch(const std::exception&){rejected=true;}if(!rejected){std::cerr<<"FAIL native window utility accepted conflicting or malformed fixture "<<invalid<<'\n';return 1;}
        }
        std::cout<<"PASS nine managed utility shortcuts reach native parsing and legacy profile with their exact keys and modifiers\n";
        std::cout<<"PASS native window utility rejects malformed values and competing key ownership\n";
        for(const char* bad:{R"({"UtilityWideScreenKey":null})",R"({"UtilityWideScreenKey":1})",R"({"UtilityWideScreenKey":"Ctrl+Ctrl+F8"})",R"({"UtilityWideScreenKey":"F8","CameraOverrideKey":"F8"})",R"({"UtilityWideScreenKey":"F8","UnitSaveKey":"F8"})",R"({"UtilityWideScreenKey":"F8","UtilityWindowModeKey":"F8"})",R"({"UtilityWideScreenKey":"F1","HeroHotkeys":true})",R"({"UtilityWideScreenKey":"NumPad6"})",R"({"UtilityWideScreenKey":"F8","SelfCastKey":"F8"})"}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(bad));}catch(const std::exception&){rejected=true;}if(!rejected)return 1;
        }
        std::cout<<"PASS native widescreen utility rejects malformed values and competing key ownership\n";
        for(const char* bad:{R"({"UtilityInterfaceKey":null})",R"({"UtilityInterfaceKey":1})",R"({"UtilityInterfaceKey":"Ctrl+Ctrl+F8"})",R"({"UtilityInterfaceKey":"F8","CameraOverrideKey":"F8"})",R"({"UtilityInterfaceKey":"F8","UnitSaveKey":"F8"})",R"({"UtilityInterfaceKey":"F8","UtilityWindowModeKey":"F8"})",R"({"UtilityInterfaceKey":"F8","UtilityWideScreenKey":"F8"})",R"({"UtilityInterfaceKey":"F1","HeroHotkeys":true})",R"({"UtilityInterfaceKey":"NumPad6"})",R"({"UtilityInterfaceKey":"F8","SelfCastKey":"F8"})"}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(bad));}catch(const std::exception&){rejected=true;}if(!rejected)return 1;
        }
        auto interfaceConflict=WfeSettings{};interfaceConflict.UtilityInterfaceKey="F8";interfaceConflict.CommandBindings[0].Key="F8";
        if(interfaceConflict.Valid())return 1;
        if(WfeSettings::Parse(nlohmann::json{{"UtilityInterfaceKey","NumPad6"},{"QuickChat",false}}).UtilityInterfaceKey!="NumPad6")return 1;
        std::cout<<"PASS native interface utility rejects malformed values and competing key ownership while preserving disabled switches\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--buff-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        if(value.BuffIndicator||value.BuffFade||!value.BuffUpgradedBar||value.BuffTextSize!=2.5||value.BuffRefreshMs!=5||value.BuffDuration||!value.AuraDuration||!value.CooldownOverrideIndicator||
            value.Profile().find("OVERRIDEINDICATOR = yes\r\n")==std::string::npos||
            value.Profile().find("ISUPGRADEDBUFFBAR = yes\r\nSHOWINDICATOR = no\r\nENABLEFADE = no\r\nTEXTSIZE = 2.5\r\n")==std::string::npos)return 1;
        std::cout<<"PASS managed buff display switches, text size and interval reach native parsing and profile unchanged"<<std::endl;return 0;
    }
    if(argc==3&&std::string(argv[1])=="--graphics-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        if(value.GraphicsRefreshRate!=144||value.GraphicsFpsLimit!=0||value.VSync||value.FrameBufferUnlocked||value.FpsDisplay||value.FpsInLobby||value.AdvancedFps||value.GraphicsAutoUpdate||
            value.Profile().find("FPSREFRESHRATE = 144")==std::string::npos)return 1;
        std::cout<<"PASS managed graphics refresh rate and opt-outs reach native parsing and legacy profile unchanged"<<std::endl;return 0;
    }
    if(argc==3&&std::string(argv[1])=="--unit-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        if(value.UnitSaveKey!="Ctrl+F8"||value.UnitSelectKey!="Alt+MButton"||value.UnitAutoSelectKey!="XButton2"||value.UnitClearSelectionKey!="Shift+WheelDown"||value.UnitCameraMode!=2)return 1;
        const auto profile=value.Profile();
        if(profile.find("UNITSAVE = Ctrl+F8")==std::string::npos||profile.find("UNITSELECT = Alt+MButton")==std::string::npos||profile.find("UNITAUTOSELECTION = XButton2")==std::string::npos||profile.find("UNITCLEARSELECTION = Shift+WheelDown")==std::string::npos||profile.find("UNITMOVECAMERA = Always")==std::string::npos)return 1;
        std::cout<<"PASS managed unit settings reach native actions and all three legacy camera modes"<<std::endl;return 0;
    }
    if(argc==3&&std::string(argv[1])=="--hero-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        const std::array<std::string,7> keys{"Q","Ctrl+W","Alt+E","Shift+R","MButton","XButton2","WheelUp"};
        if(!value.HeroHotkeys||value.HeroCameraTimeoutMs!=4321||value.HeroCameraMode!=2)return 1;
        const auto profile=value.Profile();
        for(size_t i=0;i<7;++i)if(value.HeroBindings[i].Key!=keys[i]||value.HeroBindings[i].MoveCamera!=(i%2==0)||profile.find("KEY_"+std::to_string(i+1)+" = "+keys[i])==std::string::npos)return 1;
        if(profile.find("CAMERAMOVETIMEOUT = 4321")==std::string::npos||profile.find("CAMERAMOVECONTROL = 2")==std::string::npos||profile.find("MOVECAMERA_2 = no")==std::string::npos)return 1;
        std::cout<<"PASS managed hero settings drive native keys, camera switches and generated legacy profile"<<std::endl;return 0;
    }
    if(argc==3&&std::string(argv[1])=="--mouse-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        if(value.SelfCastKey!="MButton"||value.AutocastToggleKey!="XButton2")return 1;
        const std::array<std::string,12> names{"LButton","RButton","MButton","XButton1","XButton2","WheelUp","WheelDown",
            "Ctrl+WheelUp","Alt+WheelDown","Shift+XButton1","Ctrl+Alt+XButton2","Ctrl+Shift+MButton"};
        const auto profile=value.Profile();
        for(size_t i=0;i<42;++i){
            const auto expected=i>=12&&i<18?"F"+std::to_string(i-11):names[i<12?i:i<30?i-18:i-30];
            if(value.CommandBindings[i].Key!=expected||value.CommandBindings[i].SmartCast!=(i%2==0)||
                !WfeCommandKeys::Parse(expected)||profile.find(WfeCommandKeys::Name(i)+" = "+expected+"\r\n")==std::string::npos)return 1;
        }
        std::cout<<"PASS managed mouse/wheel names, modifiers, helpers and flags reach native parsing and profile export unchanged\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--command-settings-parity"){
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        if(!value.HotkeysHeroesOnly||value.SelfCastKey!="Ctrl"||value.AutocastToggleKey!="Alt")return 1;
        const auto profile=value.Profile();
        for(size_t i=0;i<42;++i){
            const auto expected=i>=12&&i<18?"NumPad"+std::to_string(i-12):"F"+std::to_string(i<12?i+1:i<30?i-17:i-29);
            if(value.CommandBindings[i].Key!=expected||value.CommandBindings[i].SmartCast!=(i%2==0)||
                profile.find(WfeCommandKeys::Name(i)+" = "+expected+"\r\n")==std::string::npos)return 1;
        }
        std::cout<<"PASS managed command keys and per-cell flags reach native parsing and profile export unchanged\n";return 0;
    }
    if(argc==3&&std::string(argv[1])=="--bars-settings-parity") {
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;const auto value=WfeSettings::Parse(json);
        const bool valid=value.HealthBarHeight==.012&&value.ManaBarHeight==.006&&value.OwnHealthBarColor=="FF112233"&&value.AllyHealthBarColor=="FF223344"&&
            value.EnemyHealthBarColor=="FF334455"&&value.AggressiveHealthBarColor=="FF445566"&&value.PassiveHealthBarColor=="FF556677";
        std::cout<<(valid?"PASS ":"FAIL ")<<"managed and native bar heights and faction colors agree without changing old switches\n";return valid?0:1;
    }
    if(argc==3&&std::string(argv[1])=="--settings-parity") {
        std::ifstream input(argv[2]);nlohmann::json json;input>>json;
        const auto value=WfeSettings::Parse(json);
        const bool valid=value.PhysicalDamageOffset==-250.5&&value.MagicalDamageOffset==125.5&&value.DamageHeight==80&&
            value.DamageAngle==270&&value.DamageSpeed==200&&value.LanDelayMs==321&&value.BattleNetDelayMs==432&&value.GameStartDelaySeconds==12&&
            !value.CooldownDisplayTime&&value.CooldownShadowColor=="FF123456"&&value.TruncateDigits&&value.HealthTextColor=="FF112233"&&value.ManaTextColor=="FFABCDEF";
        std::cout<<(valid?"PASS ":"FAIL ")<<"managed serialization and native parsing agree on every advanced WFE option\n";
        return valid?0:1;
    }
    if (argc == 3 && (std::string(argv[1]) == "--profile" || std::string(argv[1]) == "--profile-slow-menu")) {
        std::ofstream file(argv[2], std::ios::binary);
        const auto settings = std::string(argv[1]) == "--profile-slow-menu" ?
            WfeSettings::Parse(nlohmann::json::parse(R"({"FastMenu":false})")) : WfeSettings{};
        const auto profile = settings.Profile();
        file.write(profile.data(), profile.size());
        return file ? 0 : 1;
    }
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::cout << (ok ? "PASS " : "FAIL ") << name << '\n';
        if (!ok) ++failures;
    };
    auto read = [](const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    };
    for(const auto& invalid:nlohmann::json::array({
        {{"SelfCastKey","WheelUp"}},{{"AutocastToggleKey","WheelDown"}},{{"SelfCastKey","Ctrl+MButton"}},
        {{"CommandBindings",nullptr}},{{"CommandBindings",nlohmann::json::array()}},{{"SelfCastKey","Ctrl+Q"}},{{"AutocastToggleKey","Enter"}},{{"SelfCastKey","Ctrl"},{"AutocastToggleKey","ctrl"}}
    })) {bool rejected=false;try{WfeSettings::Parse(invalid);}catch(...){rejected=true;}check(rejected,"native command settings reject malformed tables and invalid helper keys");}
    WfeSettings settings;
    auto uniqueProfile=[](const std::string& text){
        std::istringstream stream(text);std::string line,section;std::set<std::pair<std::string,std::string>> entries;
        while(std::getline(stream,line)){
            if(!line.empty()&&line.back()=='\r')line.pop_back();if(line.empty())continue;
            if(line.front()=='['&&line.back()==']'){section=line.substr(1,line.size()-2);continue;}
            const auto equal=line.find('=');if(equal==std::string::npos)return false;
            auto key=line.substr(0,equal);while(!key.empty()&&(key.back()==' '||key.back()=='\t'))key.pop_back();
            if(!entries.emplace(section,key).second)return false;
        }
        return true;
    };
    check(uniqueProfile(settings.Profile()),"default exported INI contains no duplicate section/key pairs and is readable by strict importers");
    const auto customCamera=WfeSettings::Parse(nlohmann::json::parse(R"({"CameraModifiable":true,"CameraDistanceStep":75.5,"CameraDistanceMin":600,"CameraDistanceMax":8000,"CameraHeightMin":-200,"CameraHeightMax":3000,"CameraFarZ":25000,"CameraFogZ":21000})"));
    const auto cameraProfile=customCamera.Profile();
    check(uniqueProfile(cameraProfile)&&cameraProfile.find("CAMERAMODIFIABLE = yes\r\n")!=std::string::npos&&cameraProfile.find("DISTANCESTEP = 75.5\r\n")!=std::string::npos&&cameraProfile.find("HEIGHT_MIN = -200\r\n")!=std::string::npos&&cameraProfile.find("FARZ = 25000\r\n")!=std::string::npos&&cameraProfile.find("FOGZ = 21000\r\n")!=std::string::npos,"configured camera values export once without a later disabled/default block");
    check(settings.Profile().find("FASTMENU = yes\r\n") != std::string::npos,
        "WFE preserves the previous enabled menu-animation acceleration");
    const auto slowMenu = WfeSettings::Parse(nlohmann::json::parse(R"({"FastMenu":false})"));
    check(!slowMenu.FastMenu && slowMenu.Profile().find("FASTMENU = no\r\n") != std::string::npos &&
        slowMenu.Profile().find("FASTMENU = yes") == std::string::npos,
        "explicitly disabling menu acceleration reaches the runtime profile without conflicting keys");
    check(WfeSettings::Parse(nlohmann::json::parse(R"({"ManaBar":false})")).FastMenu,
        "existing WFE settings without the new field recover the previous menu acceleration");
    bool rejectedMenu = false;
    try { WfeSettings::Parse(nlohmann::json::parse(R"({"FastMenu":"yes"})")); }
    catch (...) { rejectedMenu = true; }
    check(rejectedMenu, "menu acceleration rejects a non-boolean config value");
    check(settings.Profile().find("ISHEROOVERHEADTIP = yes\r\n") != std::string::npos,
        "WFE keeps the native unit name frame visible for built-in resource display");
    {
        auto edited = settings;
        edited.HealthManaText = false; edited.HealthRegen = false; edited.ManaRegen = false;
        edited.ManaBar = false; edited.Cooldowns = false;
        edited.DamageNumbers = true; edited.MouseLock = true; edited.RepeatRightClick = true;
        edited.DisablePause = true; edited.BuffDuration = true; edited.AuraDuration = true;
        const auto profile = edited.Profile();
        check(profile.find("ISHEROOVERHEADTIP = yes\r\n") != std::string::npos,
            "turning optional assistance on or off cannot hide native resource information");
        check(profile.find("WIDESCREEN = no") != std::string::npos &&
            profile.find("[CAMERA]\r\nCAMERAMODIFIABLE = no") != std::string::npos &&
            profile.find("[HEROBINDS]\r\nENABLE = no") != std::string::npos &&
            profile.find("[LAUNCHER]\r\nBORDERLESS = no") != std::string::npos &&
            profile.find("NS_X3Y2 = \r\nSMARTCAST = no\r\nAUTOCAST = no\r\nISENABLED = no") != std::string::npos,
            "edited WFE options preserve existing window, camera and key functions");
    }
    check(settings.Valid() && settings.Cooldowns && settings.ManaBar && settings.DamageNumbers &&
        settings.LoadingNotification && settings.Buffs && settings.BuffDuration && settings.AuraDuration,
        "WFE restores old enabled notifications, status durations and damage display");
    const auto off = WfeSettings::Parse(nlohmann::json::parse(R"({"Graphics":false,"AutoCast":false,"RemoveMapSizeLimit":false,"CustomBars":false,"HealthBar":false,"HealthBarColors":false,"HealthBarPlayerColors":false,"ExtendedBars":false,"Buffs":false,"DelayReduction":false,"QuickChat":false,"LoadingNotification":false,"BuffDuration":false,"AuraDuration":false,"DamageNumbers":false})"));
    check(off.Profile().find("[GRAPHICS]\r\nISENABLED = no") != std::string::npos &&
        off.Profile().find("AUTOCAST = no\r\nREMOVEMAPSIZELIMIT = no") != std::string::npos &&
        off.Profile().find("[CUSTOMBARS]\r\nISENABLED = no") != std::string::npos &&
        off.Profile().find("[BUFFUI]") != std::string::npos && !off.Buffs &&
        off.Profile().find("[DELAY]\r\nISENABLED = no") != std::string::npos &&
        off.Profile().find("Key0 = ") == std::string::npos && !off.DamageNumbers && !off.LoadingNotification,
        "explicit off states reach the runtime, including master switches and shortcut removal");
    check(!settings.VSync && !settings.MouseLock && !settings.DisablePause && !settings.RepeatRightClick &&
        !settings.CompactNumbers && !settings.PercentNumbers && !settings.ManaHeroesOnly && !settings.ManaBarColors &&
        !settings.CooldownMinutes && !settings.CooldownOverrideIndicator && !settings.DamageHeroesOnly,
        "the original disabled optional functions stay disabled");
    for (const auto& input : {R"({"QuickChatKey":"NumPad6\n[LAUNCHER]"})", R"({"QuickChatMessage":"hello\nWORLD"})",
        R"({"GraphicsFpsLimit":-1})", R"({"AutoCastMouseDelayMs":0})", R"({"Graphics":"yes"})"}) {
        bool rejected = false;
        try { WfeSettings::Parse(nlohmann::json::parse(input)); } catch (...) { rejected = true; }
        check(rejected, "new legacy controls reject invalid types, limits and INI injection");
    }
    for(const auto& input:{R"({"PhysicalDamageOffset":-2001})",R"({"MagicalDamageOffset":2001})",R"({"DamageHeight":5001})",
        R"({"DamageAngle":361})",R"({"DamageSpeed":-1})",R"({"LanDelayMs":1.5})",R"({"BattleNetDelayMs":4294967296})",
        R"({"GameStartDelaySeconds":301})",R"({"CooldownDisplayTime":1})",R"({"CooldownShadowColor":"bad"})",
        R"({"TruncateDigits":1})",R"({"HealthTextColor":null})",R"({"ManaTextColor":"bad"})"}) {
        bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(input));}catch(...){rejected=true;}
        check(rejected,"native advanced WFE inputs reject invalid types and bounds before any game writes");
    }
    for(const char* name:{"UtilityMouseLockKey","UtilityPauseKey","UtilityClearMessagesKey","UtilityClearChatKey","UtilityToggleMultiboardKey","UtilityShowHideMultiboardKey"}){
        for(const auto& bad:{nlohmann::json(nullptr),nlohmann::json(1),nlohmann::json("Q\n[HOTKEYS]"),nlohmann::json("Ctrl+Ctrl+Q"),nlohmann::json(std::string(41,'Q'))}){
            bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{name,bad}});}catch(...){rejected=true;}
            check(rejected,"native utility fields reject invalid types names and INI injection");
        }
    }
    for(const char* input:{R"({"UtilityMouseLockKey":"Ctrl+F8","UtilityPauseKey":"ctrl+f8"})",R"({"UtilityMouseLockKey":"Q","UnitSaveKey":"q"})",R"({"UtilityMouseLockKey":"NumPad6","QuickChat":true})",R"({"UtilityMouseLockKey":"F1","HeroHotkeys":true})"}){
        bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(input));}catch(...){rejected=true;}check(rejected,"native utility bindings reject ambiguous input ownership");
    }
    for(const char* input:{R"({"QuickChatBindings":null})",R"({"QuickChatBindings":[null]})",R"({"QuickChatBindings":[{"Key":null,"Message":"bad"}]})",R"({"QuickChatBindings":[{"Key":"F10","Message":null}]})",R"({"QuickChatBindings":[{"Key":"F10","Message":"first"},{"Key":"f10","Message":"duplicate"}]})",R"({"QuickChatBindings":[{"Key":"F10","Message":""}]})",R"({"QuickChatSendToAll":1})"}){
        bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(input));}catch(...){rejected=true;}check(rejected,"native multiple quick-chat parsing rejects malformed rows duplicate ownership and invalid channel types");
    }
    const auto blankChat=WfeSettings::Parse(nlohmann::json::parse(R"({"QuickChatBindings":[{}, {"Key":"F10","Message":"active"}]})"));check(blankChat.ChatBindings().size()==2&&blankChat.Profile().find("Key0 = F10\r\nMsg0 = active")!=std::string::npos&&blankChat.Profile().find("Key1 = ")==std::string::npos,"native blank chat rows stay editable while legacy export compacts active pairs");
    for(const char* input:{R"({"QuickChat":false,"QuickChatMessage":""})",R"({"QuickChat":false,"QuickChatBindings":[{"Key":"F10","Message":""}]})"}){
        auto disabledChat=WfeSettings::Parse(nlohmann::json::parse(input));
        check(disabledChat.Valid()&&!disabledChat.QuickChat&&disabledChat.QuickChatMessage.empty()&&disabledChat.QuickChatSendToAll,"native disabled quick chat accepts empty legacy and canonical messages without enabling saved switches");
        disabledChat.QuickChat=true;check(!disabledChat.Valid(),"native enabling an incomplete quick-chat row requires a message");
    }
    const auto emptyChat=WfeSettings::Parse(nlohmann::json::parse(R"({"QuickChatBindings":[],"QuickChat":true})"));check(emptyChat.ChatBindings().empty()&&emptyChat.Profile().find("Key0 = ")==std::string::npos,"native empty quick-chat lists stay empty instead of recreating legacy defaults");
    const auto canonicalChat=WfeSettings::Parse(nlohmann::json::parse(R"({"QuickChatBindings":[{"Key":"F11","Message":"canonical"}],"QuickChatKey":"F10","QuickChatMessage":"legacy"})"));check(canonicalChat.QuickChatKey=="F11"&&canonicalChat.QuickChatMessage=="canonical","native canonical quick-chat rows override legacy aliases independent of JSON ordering");
    const auto advanced=WfeSettings::Parse(nlohmann::json::parse(R"({"PhysicalDamageOffset":-250.5,"MagicalDamageOffset":125.5,"DamageHeight":80,"DamageAngle":270,"DamageSpeed":200,"LanDelayMs":321,"BattleNetDelayMs":432,"GameStartDelaySeconds":12,"CooldownDisplayTime":false,"CooldownShadowColor":"FF123456","TruncateDigits":true,"HealthTextColor":"FF112233","ManaTextColor":"FFABCDEF"})")).Profile();
    bool exported=true;
    for(const auto* text:{"PHYSICALOFFSET = -250.5\r\n","MAGICALOFFSET = 125.5\r\n","HEIGHT = 80\r\n","ANGLE = 270\r\n","SPEED = 200\r\n",
        "LAN = 321\r\n","BATTLE.NET = 432\r\n","GAMESTART = 12\r\n","DISPLAYTIME = no\r\n","SHADOWCOLOUR = 0xFF123456\r\n",
        "ISDIGITTRUNCATE = yes\r\n","[CUSTOM_HEALTH]\r\nCOLOUR = 0xFF112233\r\n","[CUSTOM_MANA]\r\nCOLOUR = 0xFFABCDEF\r\n"})exported=exported&&advanced.find(text)!=std::string::npos;
    check(exported,"all advanced WFE settings export with invariant values and their original profile keys");
    for(const auto& input:{R"({"HealthBarHeight":0})",R"({"ManaBarHeight":0.051})",R"({"HealthBarHeight":".004"})",
        R"({"OwnHealthBarColor":null})",R"({"AllyHealthBarColor":"green"})",R"({"EnemyHealthBarColor":"bad"})",
        R"({"AggressiveHealthBarColor":"FFFFFFFF\n[DELAY]"})",R"({"PassiveHealthBarColor":123})"}) {
        bool rejected=false;try{WfeSettings::Parse(nlohmann::json::parse(input));}catch(...){rejected=true;}
        check(rejected,"native bar settings reject invalid types and unsafe heights before any game writes");
    }
    const auto bars=WfeSettings::Parse(nlohmann::json::parse(R"({"HealthBarHeight":0.012,"ManaBarHeight":0.006,"OwnHealthBarColor":"FF112233","AllyHealthBarColor":"FF223344","EnemyHealthBarColor":"FF334455","AggressiveHealthBarColor":"FF445566","PassiveHealthBarColor":"FF556677"})")).Profile();
    bool barsExported=true;for(const auto* text:{"YOURCOLOUR = 0xFF112233\r\n","ALLYCOLOUR = 0xFF223344\r\n","ENEMYCOLOUR = 0xFF334455\r\n",
        "NEUTRALAGGRESSIVECOLOUR = 0xFF445566\r\n","NEUTRALPASSIVECOLOUR = 0xFF556677\r\n","HEIGHT = 0.012\r\n","[MANABAR]\r\nHEIGHT = 0.006\r\n"})barsExported=barsExported&&bars.find(text)!=std::string::npos;
    check(barsExported,"bar heights and faction colors export with original keys and invariant formatting");
    settings.CooldownRefreshMs = 250; settings.CooldownMinutes = true;
    settings.ManaBarColor = "FF55AAFF"; settings.DamageNumbers = true;
    settings.DamageDurationSeconds = 3.5; settings.RightClickDelayMs = 75;
    const auto profile=settings.Profile();
    check(profile.find("REFRESHTIME = 250")!=std::string::npos&&profile.find("DISPLAYMINUTES = yes")!=std::string::npos&&
        profile.find("DURATION = 3.5")!=std::string::npos&&profile.find("COLOUR = 0xFF55AAFF")!=std::string::npos,
        "edited interval, minutes, duration and colors retain invariant legacy import/export values");
    const auto module=GetModuleHandleW(nullptr);
    WfeSourceTooltips::Labels defaults;
    check(!WfeIntegration::LoadLabels(module,{},defaults)&&defaults["ATTACK_RELOAD"]==u8"攻擊間隔:"&&
        defaults["MAGIC_RESIST"]==u8"魔法抗性:"&&defaults["COOLDOWN"]==u8"冷卻時間:",
        "source runtime reads the original Traditional Chinese translation directly from memory");
    bool noLegacyResources=true;
    for(WORD id:{5101,5102,5104,5105})noLegacyResources=noLegacyResources&&!FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
    check(noLegacyResources,"executable embeds no legacy WFE DLL, archive, color INI or command resources");
    check(runtimeAttempts==0&&!GetModuleHandleW(L"WFEDll.dll"),"reading language data cannot execute or load either backend");
    wchar_t temp[32768]{};GetTempPathW(_countof(temp),temp);
    const auto root=std::filesystem::path(temp)/(L"WC3-SourceLanguage-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    std::filesystem::create_directory(root);
    const auto game=root/L"語言測試😀";
    std::filesystem::create_directories(game/"Mods");
    auto write=[](const std::filesystem::path& file,const std::string& value){std::ofstream out(file,std::ios::binary);out.write(value.data(),value.size());};
    auto load=[&](){WfeSourceTooltips::Labels labels;check(!WfeIntegration::LoadLabels(module,game.wstring(),labels),"language import is read-only and accepts Unicode game directories");return labels;};
    const std::string custom="\xEF\xBB\xBF"+std::string(u8"[localisation]\r\nattack_reload = 我的攻擊間隔:\r\nCOOLDOWN = 自訂冷卻:\r\nUNKNOWN_KEY = Ignore\r\n");
    write(game/"Mods"/"Localisation.ini",custom);
    write(game/"Localisation.ini",u8"[LOCALISATION]\nCOOLDOWN = 根目錄冷卻:\n");
    auto labels=load();
    check(labels["ATTACK_RELOAD"]==u8"我的攻擊間隔:"&&labels["COOLDOWN"]==u8"自訂冷卻:"&&labels["HEALTH"]==u8"生命:"&&
        !labels.count("UNKNOWN_KEY"),"Mods localisation has priority; BOM/case are supported and only recognized keys merge");
    check(read(game/"Mods"/"Localisation.ini")==custom&&defaults["COOLDOWN"]==u8"冷卻時間:",
        "import preserves both the user's original language file and independent defaults");
    std::filesystem::remove(game/"Mods"/"Localisation.ini");
    labels=load();check(labels["COOLDOWN"]==u8"根目錄冷卻:"&&labels["MANA"]==u8"法力:","root language remains supported when the old Mods language is absent");
    std::filesystem::remove(game/"Localisation.ini");
    for(const auto& invalid:{std::string("[LOCALISATION]\nCOOLDOWN = \xFF\n"),std::string("[OTHER]\nCOOLDOWN = Wrong\n"),
        std::string(65537,'x'),std::string(),std::string("[LOCALISATION]\nCOOLDOWN = bad")+std::string(1,'\0')+"value"}){
        write(game/"Mods"/"Localisation.ini",invalid);
        check(load()==defaults,"invalid UTF-8, sections, oversized, empty or NUL language data keeps Chinese defaults");
    }
    write(game/"Mods"/"Localisation.ini","[LOCALISATION]\nCOOLDOWN = \n");
    check(load()==defaults,"empty translated values never erase default labels");
    std::filesystem::remove(game/"Mods"/"Localisation.ini");
    check(std::distance(std::filesystem::directory_iterator(game),std::filesystem::directory_iterator{})==1&&
        std::filesystem::is_empty(game/"Mods"),"language preparation creates no extracted DLL, archive, generated profile or settings file");
    std::filesystem::remove(game/"Mods");std::filesystem::remove(game);std::filesystem::remove(root);
    WfeSourceTooltips::Labels invalidLabels{{"DAMAGE","stale"}};
    check(WfeIntegration::LoadLabels(nullptr,{},invalidLabels)&&invalidLabels.empty(),"missing embedded translations leave no partial language state");
    settings.ManaBarColor="FF00\n[LAUNCHER]";
    check(WfeIntegration::Initialize(settings)&&runtimeAttempts==0,"invalid settings cannot enter the source backend");
    settings=WfeSettings();settings.DamageDurationSeconds=std::numeric_limits<double>::infinity();
    check(!settings.Valid(),"non-finite numeric values are rejected");
    settings=WfeSettings();
    check(!WfeIntegration::CanInitialize()&&WfeIntegration::Initialize(settings)&&runtimeAttempts==0&&!GetModuleHandleW(L"WFEDll.dll"),
        "neither engine can execute outside a verified Warcraft 1.27a process");
    return failures?1:0;
}

// All executed callbacks below are first-party; Game.dll supplies ABI bytes only.
#include "../../dllloader/dllloader/AssistGameMemory.h"
namespace WfeSource {GameImage FixtureLoadedGame();}
#define LoadedGame FixtureLoadedGame
#include "../../dllloader/dllloader/AssistSourceInterface.cpp"
#undef LoadedGame
#include <iostream>
#include <limits>
#include <thread>
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceInterface;
GameImage startupImage;
// Relocate a private byte copy; copied Game instructions are never executed.
bool CopyImage(HMODULE source,WfeSource::GameImage& destination){
    const auto base=reinterpret_cast<uintptr_t>(source);
#include "AssistSourceInterfaceFixture.inl"
std::array<std::array<uintptr_t,3>,4> replayRegions{};
std::array<std::array<uintptr_t,3>,3> replayInnerRegions{};
std::array<uintptr_t,3> replayInnerChild{};
unsigned testAvCount=0;
LONG WINAPI TestAvVeh(PEXCEPTION_POINTERS ep){
    if(ep&&ep->ExceptionRecord&&ep->ExceptionRecord->ExceptionCode==EXCEPTION_ACCESS_VIOLATION)++testAvCount;
    return EXCEPTION_CONTINUE_SEARCH;
}
void NativeReplay(){
    NativeCommandUi();const auto command=Memory::Value<uintptr_t>(root+0x3C8),panel=Object(80),status=Object(81);
    const auto simple=[&](unsigned index,unsigned vt,uintptr_t parent){const auto object=Object(index);bodies[index]=object;
        objects[index].fill(0);points[index]={};Memory::Write(object,g_image.Address(vt));Memory::Write(object+4,9u);
        Memory::Write(object+0x6C,parent);Memory::Write(object+0x90,1u);Memory::Write(object+0x94,1u);
        Memory::Write(object+0x58,.333f);Memory::Write(object+0x5C,.044f);Memory::Write(object+0x60,.8f);
        Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));
        PointCall(object,0,8,parent,8,-.11f,.002f,0);};
    simple(80,0x993B34,command);Memory::Write(panel+0x124,g_image.Address(0x993BA4));Memory::Write(command+0x15C,panel);
    simple(81,0x95CABC,panel);Memory::Write(panel+0x130,status);
    for(unsigned i=0;i<4;++i){simple(82+i,0x993ABC,panel);Memory::Write(panel+0x134+i*4,Object(82+i));Memory::Write(Object(82+i)+0x160,10u+i);}
    for(unsigned i=0;i<2;++i){simple(86+i,0x95CA30,panel);Memory::Write(panel+0x148+i*4,Object(86+i));Memory::Write(Object(86+i)+0x124,i);}
    const auto menu=Object(88);objects[88].fill(0);points[88]={};bodies[88]=menu+0xB4;
    Memory::Write(panel+0x158,menu);Memory::Write(menu,g_image.Address(0x95C358));Memory::Write(menu+0x44,menu);
    Memory::Write(menu+0xB4,g_image.Address(0x95C46C));Memory::Write(menu+0xB8,9u);Memory::Write(menu+0xB0,0xA0u);
    Memory::Write(menu+0x10C,.333f);Memory::Write(menu+0x110,.044f);Memory::Write(menu+0x114,.8f);Memory::Write(menu+0x1DC,3u);
    Memory::Write(g_image.Address(0x95C358+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x95C358+0xD4),g_image.Address(0xA3BA0));
    PointCall(menu+0xB4,0,6,panel,6,.15f,.04f,0);
    const auto region=[&](unsigned index,unsigned vt,uintptr_t parent){const auto object=Object(index);objects[index].fill(0);points[index]={};bodies[index]=object;
        Memory::Write(object,g_image.Address(vt));Memory::Write(object+4,9u);Memory::Write(object+0x74,parent);Memory::Write(object+0x7C,0xF1u);
        Memory::Write(object+0x58,.333f);Memory::Write(object+0x5C,.044f);Memory::Write(object+0x60,.8f);PointCall(object,0,4,parent,4,.07f,.08f,0);};
    for(unsigned i=0;i<4;++i){region(89+i,i?0x95CE00:0x95CDC4,panel);replayRegions[i]={0,i==3?0:reinterpret_cast<uintptr_t>(replayRegions[i+1].data()),Object(89+i)};}
    Memory::Write(panel+0xD8,reinterpret_cast<uintptr_t>(replayRegions[0].data()));
    simple(93,0x95C8A4,status);replayInnerChild={0,0,Object(93)};Memory::Write(status+0x120,reinterpret_cast<uintptr_t>(replayInnerChild.data()));
    for(unsigned i=0;i<3;++i){region(94+i,i?0x95CE00:0x95CDC4,Object(93));replayInnerRegions[i]={0,i==2?0:reinterpret_cast<uintptr_t>(replayInnerRegions[i+1].data()),Object(94+i)};}
    Memory::Write(Object(93)+0xD8,reinterpret_cast<uintptr_t>(replayInnerRegions[0].data()));
    Clear(Object(96),0,0);PointCall(Object(96),0,3,Object(95),5,.07f,0,0);
    clears=refreshes=pointCalls=visibility=0;
}
int ReplayUiProbe(){
    int failures=0;const auto check=[&](bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';failures+=!ok;};
    NativeReplay();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceReplayPanel",false}});Pulse();
    Anchors panel{};ReadPoints(Object(80),panel);
    check(panel[8].present&&panel[8].relative==root+0xB4&&panel[8].point==8&&panel[8].x==2&&panel[8].y==FloatBits(0x3B03126F),
        "disabled replay panel uses its original offscreen root anchor while retaining native visibility and playback data");
    bool hidden=true;for(unsigned i:{81u,82u,83u,84u,85u,86u,87u})hidden=hidden&&Memory::Value<uint32_t>(Object(i)+0x94)==0;
    hidden=hidden&&(Memory::Value<uint32_t>(Object(88)+0xB0)&1u)!=0;
    check(hidden,"replay display hides all four playback buttons status bar fog camera checkboxes and vision menu through native visibility");
    Anchors text{};ReadPoints(Object(96),text);
    const bool sizes=Memory::Value<float>(Object(89)+0x58)==FloatBits(0x3E83126F)&&Memory::Value<float>(Object(81)+0x58)==FloatBits(0x3E21CAC1)&&
        Memory::Value<float>(Object(82)+0x58)==FloatBits(0x3D03126F)&&Memory::Value<float>(Object(86)+0x58)==FloatBits(0x3CA3D70A)&&
        Memory::Value<float>(Object(88)+0x10C)==FloatBits(0x3E27EF9E)&&text[3].relative==Object(95)&&text[3].point==5&&text[3].x==.04f;
    check(sizes,"standard replay widths and progress text separation match the original independent of visibility");
    Leaving();
    const auto at=[](uintptr_t object){Anchors a{};ReadPoints(object,a);return a;};
    for(bool master:{false,true})for(bool show:{false,true}){
        NativeReplay();std::array<Anchors,17> baseline{};for(unsigned i=80;i<=96;++i)baseline[i-80]=at(bodies[i]);
        g_settings={};g_settings.InterfaceModification=master;g_settings.InterfaceReplayPanel=show;Pulse();
        bool valid=Memory::Value<uint32_t>(Object(80)+0x94)==1&&Memory::Value<uint32_t>(Object(88)+0x1DC)==3;
        for(unsigned i=0;i<4;++i)valid=valid&&Memory::Value<uint32_t>(Object(82+i)+0x160)==10u+i;
        for(unsigned i=0;i<2;++i)valid=valid&&Memory::Value<uint32_t>(Object(86+i)+0x124)==i;
        for(unsigned i:{81u,82u,83u,84u,85u,86u,87u})valid=valid&&Memory::Value<uint32_t>(Object(i)+0x94)==(!master||show?1u:0u);
        valid=valid&&((Memory::Value<uint32_t>(Object(88)+0xB0)&1u)==(master&&!show?1u:0u));
        if(!master){for(unsigned i=80;i<=96;++i)valid=valid&&at(bodies[i])==baseline[i-80]&&Memory::Value<float>(bodies[i]+0x58)==.333f;}
        else if(show)valid=valid&&at(Object(80))==baseline[0]&&at(Object(90))==baseline[10];
        const auto mutations=clears+refreshes+pointCalls+visibility;Pulse();valid=valid&&clears+refreshes+pointCalls+visibility==mutations;
        check(valid,"replay master and visibility combinations preserve playback checked state and vision selection with an idempotent second pulse");
        g_settings.InterfaceModification=false;Pulse();
        bool restored=true;for(unsigned i=80;i<=96;++i)restored=restored&&at(bodies[i])==baseline[i-80]&&Memory::Value<float>(bodies[i]+0x58)==.333f&&Memory::Value<float>(bodies[i]+0x5C)==.044f&&Memory::Value<float>(bodies[i]+0x60)==.8f;
        for(unsigned i:{81u,82u,83u,84u,85u,86u,87u})restored=restored&&Memory::Value<uint32_t>(Object(i)+0x94)==1;
        check(restored&&Memory::Value<uint32_t>(Object(88)+0xB0)==0xA0u,"disabling interface master restores exact replay anchors dimensions visibility and menu flags");Leaving();
    }
    NativeReplay();const auto rootOriginal=at(Object(80));g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceReplayPanel=false;Pulse();g_settings.InterfaceReplayPanel=true;Pulse();
    check(at(Object(80))==rootOriginal&&at(Object(96))[3].x==.04f&&Memory::Value<float>(Object(81)+0x58)==FloatBits(0x3E21CAC1)&&Memory::Value<uint32_t>(Object(81)+0x94)==1,"re-enabling replay restores native root anchor while retaining standard widths and time text gap");Leaving();
    NativeReplay();PointCall(Object(80),0,2,Object(81),4,.123f,.234f,0);PointCall(Object(90),0,5,Object(81),1,.123f,.234f,0);
    const auto rootExtra=at(Object(80)),regionExtra=at(Object(90));g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceReplayPanel=false;Pulse();
    check(at(Object(80))[2]==rootExtra[2]&&at(Object(90))[5]==regionExtra[5],"replay offscreen positioning preserves unrelated native anchor slots");Leaving();
    check(at(Object(80))==rootExtra&&at(Object(90))==regionExtra,"map leave restores multiple replay anchors and dimensions exactly");
    NativeReplay();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceReplayPanel=false;Pulse();
    Memory::Write(Object(82)+0x58,.777f);PointCall(Object(80),0,8,Object(81),8,.77f,.88f,0);const auto foreign=at(Object(80));Pulse();
    check(Memory::Value<float>(Object(82)+0x58)==.777f&&at(Object(80))==foreign,"competing replay width and anchor edits yield ownership independently");Leaving();
    check(Memory::Value<float>(Object(82)+0x58)==.777f&&at(Object(80))==foreign,"teardown preserves competing replay edits while restoring other owned fields");
    NativeReplay();g_settings={};g_settings.InterfaceModification=true;callback=8;callbackPhase=2;callbackBody=Object(81);Pulse();const auto liveStatus=at(Object(81));
    check(liveStatus[8].x==.333f,"native or plugin anchor changes during status width refresh are preserved for controls with no requested anchor edit");Leaving();
    check(at(Object(81))==liveStatus&&Memory::Value<float>(Object(81)+0x58)==.333f,"width restoration preserves concurrent native status anchors");
    for(unsigned invalid=0;invalid<5;++invalid){
        NativeReplay();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceReplayPanel=false;
        if(invalid==0)Memory::Write(Object(80)+0x124,uintptr_t{});
        if(invalid==1)Memory::Write(Object(88)+0xB4,uintptr_t{});
        if(invalid==2)replayInnerRegions[1][1]=reinterpret_cast<uintptr_t>(replayInnerRegions[1].data());
        if(invalid==3)Memory::Write(Object(96)+0x74,Object(80));
        if(invalid==4)Memory::Write(Object(82)+0x6C,uintptr_t{1});
        const auto target=invalid==0?Object(80):invalid==1?Object(88)+0xB4:invalid==4?Object(82):Object(96);
        const auto baseline=at(target);const auto width=Memory::Value<float>(target+0x58);Pulse();
        check(at(target)==baseline&&Memory::Value<float>(target+0x58)==width,"malformed replay secondary identities region cycles reparenting and invalid parents are rejected without writes");Leaving();
    }
    NativeReplay();const auto firstOriginal=at(Object(95)),secondOriginal=at(Object(96));g_settings={};g_settings.InterfaceModification=true;Pulse();
    std::swap(replayInnerRegions[1][2],replayInnerRegions[2][2]);Pulse();
    check(at(Object(96))==secondOriginal&&at(Object(95))[3].relative==Object(96)&&at(Object(95))[3].x==.04f,"reordered native time text carries original object baselines to new list roles");Leaving();
    check(at(Object(95))==firstOriginal&&at(Object(96))==secondOriginal,"reordered replay text restores each original object");
    for(bool show:{false,true}){
        NativeReplay();std::array<Anchors,17> baseline{};for(unsigned i=80;i<=96;++i)baseline[i-80]=at(bodies[i]);
        g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceReplayPanel=show;g_settings.UtilityInterfaceKey="Alt+F10";Pulse();
        bool utility=Toggle();Pulse();bool hidden=true;for(const auto slot:kReplaySlots){bool visible=true;Visible(Describe(ReplayObject(root,slot)),visible);hidden=hidden&&!visible;}
        utility=utility&&hidden&&Toggle();Pulse();bool visible=false;Visible(Describe(Object(88)),visible);
        utility=utility&&visible==show&&at(Object(80))[8].x==(show?-.11f:2.f);Leaving();
        bool restored=true;for(unsigned i=80;i<=96;++i)restored=restored&&at(bodies[i])==baseline[i-80]&&Memory::Value<float>(bodies[i]+0x58)==.333f;
        if(!utility||!restored)std::cerr<<"Replay HUD show="<<show<<" utility="<<utility<<" hidden="<<hidden<<" restored="<<restored<<'\n';
        check(utility&&restored,"whole HUD hide and show suspend replay policy before snapshots and restore owned fields on leave");
    }
    for(int action:{1,2,3,4,9,11,12,15})for(int phase:{0,1,2,3}){
        NativeReplay();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceReplayPanel=false;
        callback=action;callbackPhase=phase;callbackBody=phase==3?Object(82):phase==2?Object(81):Object(80);reentrantMutations=0;Pulse();
        const auto mutations=clears+refreshes+pointCalls+visibility;bool valid=callback==0;
        if(action==4)valid=valid&&reentrantMutations==0;
        else if(action==1||action==15)valid=valid&&g_layout.empty()&&g_policy.empty();
        else if(action==3)valid=valid&&!root;
        else if(action==2||action==9){const auto slot=phase==3?0x1101u:phase==2?kReplayStatus:kReplayRoot;valid=valid&&g_layout.count(slot)==0&&g_policy.count(slot)==0;}
        if(action==12)valid=valid&&mutations==epochMutationCount;
        if(!valid)std::cerr<<"Replay callback action="<<action<<" phase="<<phase<<" pending="<<callback<<" layouts="<<g_layout.size()<<" policies="<<g_policy.size()<<'\n';
        check(valid,"replay callbacks stop stale writes across clear point refresh visibility leave destruction reuse and reentry boundaries");callback=0;Leaving();
    }
    NativeReplay();g_settings={};g_settings.InterfaceModification=true;Memory::Write(Object(80)+0x94,0u);Memory::Write(Object(82)+0x94,0u);Memory::Write(Object(82)+0x90,0u);Pulse();
    check(Memory::Value<uint32_t>(Object(80)+0x94)==0&&Memory::Value<uint32_t>(Object(82)+0x94)==0,"native unavailable replay root and disabled controls stay unavailable in ordinary games");Leaving();
    bool maps=true;for(unsigned i=0;i<128;++i){NativeReplay();const auto baseline=at(Object(80));g_settings={};g_settings.InterfaceModification=i%5!=0;g_settings.InterfaceReplayPanel=(i&1)!=0;Pulse();Leaving();maps=maps&&at(Object(80))==baseline&&Memory::Value<float>(Object(82)+0x58)==.333f&&g_layout.empty()&&g_policy.empty()&&g_records.empty();}
    check(maps,"128 replay map cycles restore widths anchors and visibility without retained snapshots");
    check(ReplaySignatures(LoadedGame()),"replay classes native control slot stores and visibility ABI match supplied 1.27a read-only");
    return failures;
}
#include "AssistSourceInterfaceProbes.inl"
#include "AssistUpgradedLayoutAdapterProbe.inl"
#include "AssistUpgradedVisualAdapterProbe.inl"
#include "AssistUpgradedControllerProbe.inl"
#include "AssistUpgradedHeroProbe.inl"
#include "AssistUpgradedResourceProbe.inl"
#include "AssistUpgradedInfoProbe.inl"
}
namespace WfeSourceCursor {const char* Initialize(const WfeSettings&,const WfeSource::GameImage&){return nullptr;}void Leaving(){}void Retire(uintptr_t){}}
namespace WfeSource {GameImage FixtureLoadedGame(){return Fixture::startupImage.base?Fixture::startupImage:LoadedGame();}}
namespace WfeSourceInterfaceControls{const char* Initialize(const WfeSettings&,const WfeSource::GameImage&){return nullptr;}void Entered(){}void Leaving(){}}
namespace WfeSourceWindow{bool InGame(){return Fixture::InGame();}uintptr_t GameUi(){return Fixture::Ui();}HWND GameWindow(){return nullptr;}}
int main(int argc,char** argv){
    using namespace Fixture;using namespace WfeSource;using namespace WfeSourceInterface;
    int failures=0;auto check=[&](bool value,const char* label){std::cout<<(value?"PASS ":"FAIL ")<<label<<'\n';failures+=!value;};
    check(Initialize(WfeSettings{})&&!g_initialized,"interface controls cannot start without a verified game image");
    const auto actual=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(actual&&Signatures(LoadedGame()),"interface layout and visibility ABI signatures match supplied 1.27a without executing original instructions");
    const auto image=VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_thread=GetCurrentThreadId();g_initialized=true;
    Memory::Write(g_image.Address(0x95B050+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x95B050+0xD4),g_image.Address(0xA3BA0));
    Memory::Write(g_image.Address(0x98F1E8+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x98F1E8+0x68),g_image.Address(0xBA100));
    g_api={reinterpret_cast<Flags>(Fixture::Clear),reinterpret_cast<Flags>(Refresh),reinterpret_cast<WfeSourceInterface::Point>(PointCall),reinterpret_cast<Absolute>(AbsoluteCall)};
    g_host={InGame,Ui,GetCurrentThreadId,Visibility};WfeSourceLayoutLifetime::destroyed=Retire;
    if(argc==2&&(std::string(argv[1])=="--upgraded-info-probe"||std::string(argv[1])=="--upgraded-resource-probe"||std::string(argv[1])=="--upgraded-hero-probe"||std::string(argv[1])=="--upgraded-controller-probe"||std::string(argv[1])=="--upgraded-visual-probe"||std::string(argv[1])=="--upgraded-layout-probe"||std::string(argv[1])=="--panel-probe"||std::string(argv[1])=="--black-bars-probe"||std::string(argv[1])=="--info-bar-probe"||std::string(argv[1])=="--command-ui-probe"||std::string(argv[1])=="--board-ui-probe"||std::string(argv[1])=="--replay-ui-probe")){const auto result=std::string(argv[1])=="--upgraded-info-probe"?UpgradeInfoProbe():std::string(argv[1])=="--upgraded-resource-probe"?UpgradeResourceProbe():std::string(argv[1])=="--upgraded-hero-probe"?UpgradeHeroProbe():std::string(argv[1])=="--upgraded-controller-probe"?UpgradeControllerProbe():std::string(argv[1])=="--upgraded-visual-probe"?UpgradeVisualProbe():std::string(argv[1])=="--upgraded-layout-probe"?UpgradeLayoutProbe():std::string(argv[1])=="--panel-probe"?PanelProbe():std::string(argv[1])=="--black-bars-probe"?BlackBarsProbe():std::string(argv[1])=="--info-bar-probe"?InfoBarProbe():std::string(argv[1])=="--board-ui-probe"?BoardUiProbe():std::string(argv[1])=="--replay-ui-probe"?ReplayUiProbe():CommandUiProbe();if(actual)FreeLibrary(actual);WfeSourceLayoutLifetime::destroyed=nullptr;g_initialized=false;g_image={};VirtualFree(image,0,MEM_RELEASE);return result?1:0;}
    Reset();Pulse();check(!Hidden()&&!clears&&!visibility&&!pointCalls,"saved assistance startup never hides or changes the original interface without a user action");
    auto targets=Discover(root);check(targets.size()==25,"all 25 HUD roots and nested inventory replay and buff paths are discovered");
    std::vector<Anchors> saved;std::vector<bool> shown;for(auto& r:targets){Anchors a{};ReadPoints(r.body,a);saved.push_back(a);bool v=false;Visible(r,v);shown.push_back(v);}
    Anchors world{};ReadPoints(bodies[1],world);
    check(Toggle()&&Hidden()&&g_records.size()==26,"interface hotkey hides all native HUD roots and expands the world frame");
    bool hidden=true;for(auto& r:targets){bool v=true;Anchors a{};hidden=Visible(r,v)&&!v&&ReadPoints(r.body,a)&&a[0].x==2&&a[0].y==2&&hidden;}
    Anchors expanded{};ReadPoints(bodies[1],expanded);
    check(hidden&&expanded[2].relative==bodies[0]&&expanded[2].point==2&&expanded[6].point==6&&expanded[2].x==0&&expanded[6].y==0,
        "hidden interface geometry uses native layout anchors while the world viewport fills the UI root");
    const auto oldClears=clears,oldVisible=visibility;for(unsigned i=0;i<80;++i)Pulse();
    check(clears==oldClears&&visibility==oldVisible,"unchanged hidden interface pulses perform no duplicate native mutations");
    Toggle();bool restored=!Hidden()&&g_records.empty();for(size_t i=0;i<targets.size();++i){bool v=false;Anchors a{};restored=ReadPoints(targets[i].body,a)&&a==saved[i]&&Visible(targets[i],v)&&v==shown[i]&&restored;}
    ReadPoints(bodies[1],expanded);check(restored&&expanded==world,"showing the interface restores exact original anchors and preserves elements that started hidden");
    Reset();const auto absoluteTarget=Discover(root).front();AbsoluteCall(absoluteTarget.body,0,8,.21f,.32f,0);
    Anchors absoluteOriginal{};ReadPoints(absoluteTarget.body,absoluteOriginal);Toggle();Toggle();Anchors absoluteRestored{};ReadPoints(absoluteTarget.body,absoluteRestored);
    check(absoluteRestored==absoluteOriginal&&absoluteRestored[8].absolute,
        "interface restoration reconstructs mixed absolute and relative anchors using their native float layouts");
    Reset();points[1][0].x=std::numeric_limits<float>::quiet_NaN();
    check(!Toggle()&&!Hidden()&&!clears&&!visibility,"malformed world anchors refuse interface switching before any native mutation");
    Reset();const auto malformed=Discover(root).front();const auto malformedIndex=Index(malformed.body);
    points[malformedIndex][0].vtable=0x12345678;
    check(!Describe(malformed.object).body,"unrecognized anchor classes cannot become native interface restoration snapshots");
    Reset();const auto invalidPoint=Discover(root).front();points[Index(invalidPoint.body)][0].point=9;
    check(!Describe(invalidPoint.object).body,"invalid relative point indices are rejected before native positioning APIs");
    Reset();callback=1;Toggle();Anchors after{};ReadPoints(bodies[1],after);
    check(!Hidden()&&g_records.empty()&&after[0].x==.01f&&after[0].y==.02f,"map exit inside native ClearAllPoints restores an in-flight interface mutation");
    Reset();callback=4;Toggle();Toggle();ReadPoints(bodies[1],after);
    check(!Hidden()&&g_records.empty()&&!reentrantMutations&&after[0].present&&after[0].x==.01f&&after[0].y==.02f,
        "reentrant render pulses cannot replace the saved interface baseline with partially cleared anchors");
    for(int phase:{1,2,3}){
        Reset();auto before=Discover(root);callbackPhase=phase;callback=1;Toggle();bool complete=!Hidden()&&g_records.empty();
        for(const auto& r:before){Anchors a{};bool visible=false;complete=ReadPoints(r.body,a)&&a==r.original&&Visible(r,visible)&&visible==r.originalVisible&&complete;}
        ReadPoints(bodies[1],after);complete=complete&&after[0].present&&after[0].x==.01f&&after[0].y==.02f;
        check(complete,"map exit inside point refresh and visibility callbacks restores all previously owned HUD state");
    }
    Reset();const auto referenceTarget=Discover(root).front();Clear(referenceTarget.body,0,0);PointCall(referenceTarget.body,0,0,bodies[39],0,.23f,.34f,0);
    Toggle();callback=5;callbackBody=referenceTarget.body;Toggle();ReadPoints(referenceTarget.body,after);
    check(!after[0].present,"restoration never recreates an anchor after its relative frame is destroyed inside ClearAllPoints even at the same address");
    Reset();inGame=false;check(!Toggle()&&!Hidden()&&!clears,"interface switching is unavailable in the game menu");
    Reset();const auto priorThread=g_thread;g_thread=priorThread+1;check(!Toggle()&&!Hidden(),"foreign threads cannot modify native interface frames");g_thread=priorThread;
    Reset();Toggle();const auto target=Discover(root).front();PointCall(target.body,0,0,bodies[0],0,.33f,.44f,0);Toggle();
    ReadPoints(target.body,after);check(after[0].x==.33f&&after[0].y==.44f,"showing the interface preserves another owner's later layout change");
    Reset();Toggle();const auto dynamic=Discover(root).front();PointCall(dynamic.body,0,0,bodies[0],0,.43f,.54f,0);Pulse();Toggle();
    ReadPoints(dynamic.body,after);check(after[0].x==.43f&&after[0].y==.54f,"native layout updates during hidden mode become the new restore baseline");
    Reset();Toggle();const auto retired=Discover(root).front();WfeSourceLayoutLifetime::Notify(retired.body);
    PointCall(retired.body,0,0,bodies[0],0,.63f,.74f,0);Pulse();Toggle();ReadPoints(retired.body,after);
    check(after[0].x==.63f&&after[0].y==.74f,"native frame destruction retires snapshots before the same address can be reused");
    Reset();callback=2;Toggle();check(g_records.find(bodies[1])==g_records.end(),"destruction inside a native layout callback cannot leave a stale interface record");
    Reset();Toggle();root=0;Pulse();check(!Hidden()&&g_records.empty(),"replaced game UI retires ownership without touching detached native frames");
    bool cycles=true;for(unsigned i=0;i<128;++i){Reset();auto originals=Discover(root);Toggle();Leaving();for(const auto& r:originals){Anchors a{};cycles=ReadPoints(r.body,a)&&a==r.original&&cycles;}cycles=cycles&&!Hidden()&&g_records.empty();}
    check(cycles,"128 map cycles restore every HUD layout without retaining native frame ownership");
    Leaving();g_initialized=false;WfeSourceLayoutLifetime::ready=true;WfeSourceLayoutLifetime::destroyed=nullptr;
    const auto nativeSettings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceUpperMenuBar",false},{"InterfaceResourceBar",false}});
    const bool copied=actual&&CopyImage(actual,startupImage);Hooks::Batch startup;
    const bool staged=copied&&startup.Start()==NO_ERROR;
    const auto configured=staged?Initialize(nativeSettings):"Private startup fixture unavailable";
    check(staged&&!configured,"saved HUD visibility settings initialize through the actual native component entry point");
    startup.Cancel();
    check(!g_initialized&&!g_boardUpdates[0]&&!g_boardUpdates[1]&&BoardSignatures(LoadedGame()),
        "native interface startup stages only a private relocated image and aborts all board hooks before callback fixtures");
    if(startupImage.base)VirtualFree(reinterpret_cast<void*>(startupImage.base),0,MEM_RELEASE);startupImage={};
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=nativeSettings;g_thread=GetCurrentThreadId();g_initialized=true;
    WfeSourceLayoutLifetime::destroyed=Retire;
    for(const auto vt:{0x98EF64,0x993E54}){Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));}
    g_api={reinterpret_cast<Flags>(Fixture::Clear),reinterpret_cast<Flags>(Refresh),reinterpret_cast<WfeSourceInterface::Point>(PointCall),reinterpret_cast<Absolute>(AbsoluteCall)};
    g_host={InGame,Ui,GetCurrentThreadId,Visibility};NativeHud();
    const auto menu=Memory::Value<uintptr_t>(root+0x3D0),resource=Memory::Value<uintptr_t>(root+0x3CC);
    Pulse();
    check(Memory::Value<uint32_t>(menu+0x94)==0&&Memory::Value<uint32_t>(resource+0x94)==0&&!Hidden(),
        "saved individual menu and resource switches hide their actual native roots without hiding the whole interface");
    Leaving();
    check(Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==1,
        "leaving the map restores the original visibility of the independently hidden native roots");
    g_settings.InterfaceModification=false;NativeHud();Pulse();
    check(!visibility&&g_policy.empty()&&Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==1,
        "disabled interface master leaves both roots and their hidden sub-options untouched");
    g_settings.InterfaceModification=true;
    bool choices=true;for(unsigned i=0;i<4;++i){NativeHud(false,false);g_settings.InterfaceUpperMenuBar=(i&1)!=0;g_settings.InterfaceResourceBar=(i&2)!=0;Pulse();
        choices=choices&&Memory::Value<uint32_t>(menu+0x94)==(i&1?1u:0u)&&Memory::Value<uint32_t>(resource+0x94)==(i&2?1u:0u);
        Leaving();choices=choices&&Memory::Value<uint32_t>(menu+0x94)==0&&Memory::Value<uint32_t>(resource+0x94)==0&&g_policy.empty();}
    check(choices,"all four independent visibility choices apply and restore roots that originally started hidden");
    g_settings.InterfaceUpperMenuBar=g_settings.InterfaceResourceBar=true;NativeHud(false,false);Memory::Write(menu+0x90,0u);Memory::Write(resource+0x6C,menu);Pulse();
    check(Memory::Value<uint32_t>(menu+0x94)==0&&Memory::Value<uint32_t>(resource+0x94)==0,
        "native show eligibility and hidden parent flags are preserved instead of forcing raw visibility bits");Leaving();
    g_settings.InterfaceUpperMenuBar=g_settings.InterfaceResourceBar=false;NativeHud();Pulse();const auto stableVisibility=visibility;
    for(unsigned i=0;i<10000;++i)Pulse();
    check(visibility==stableVisibility&&!clears&&!pointCalls&&g_policy.size()==2,
        "10000 unchanged policy pulses do not change native layout or repeat visibility calls");
    g_settings.InterfaceModification=false;Pulse();
    check(g_policy.empty()&&!g_policyUi&&Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==1,
        "disabling the interface master restores existing edits without changing stored sub-options");
    g_settings.InterfaceModification=true;Pulse();const auto stableAfterMaster=visibility;
    const auto foreign=CreateThread(nullptr,0,[](LPVOID)->DWORD{Pulse();Leaving();return 0;},nullptr,0,nullptr);WaitForSingleObject(foreign,INFINITE);CloseHandle(foreign);
    check(visibility==stableAfterMaster&&g_policy.size()==2,"foreign threads cannot apply or retire the UI owner's visibility policy");
    Leaving();NativeHud();inGame=false;Pulse();check(!visibility&&g_policy.empty(),"lobby rendering does not apply map HUD visibility flags");inGame=true;
    NativeHud();Memory::Write(menu,g_image.Address(0x98F1E8));Memory::Write(resource+4,8u);Pulse();
    check(!visibility&&g_policy.empty(),"lookalike vtables and invalid native layout objects cannot acquire display ownership");
    NativeHud();callback=4;callbackPhase=3;callbackBody=menu;Pulse();
    check(!reentrantMutations&&visibility==2&&g_policy.size()==2,"native visibility callbacks cannot recursively apply the policy");
    Leaving();NativeHud();callback=1;callbackPhase=3;callbackBody=menu;Pulse();
    check(!g_active&&g_policy.empty()&&Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==1,
        "map exit during the first visibility callback restores the pending edit and stops the second mutation");
    NativeHud();callback=2;callbackPhase=3;callbackBody=menu;Pulse();
    check(!Memory::Value<uintptr_t>(menu)&&g_policy.find(0x3D0)==g_policy.end(),"destruction during native hide retires policy before address reuse");
    const auto afterDestruction=visibility;Leaving();check(visibility==afterDestruction,"leaving after destruction does not restore a stale native frame");
    NativeHud();Pulse();Memory::Write(menu+0x94,1u);Pulse();const auto yieldedVisibility=visibility;Pulse();
    check(g_policy.at(0x3D0).blocked&&visibility==yieldedVisibility&&Memory::Value<uint32_t>(menu+0x94)==1,
        "a later native or plugin visibility change yields ownership without repeated overwrites");
    check(Toggle()&&Hidden()&&Toggle()&&!Hidden()&&Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==0,
        "whole-HUD hide and show preserve a competing menu edit while reapplying the owned resource setting");
    Leaving();check(Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==1,
        "final map exit preserves the competing edit and restores only the still-owned resource value");
    NativeHud();Pulse();check(Toggle()&&Hidden()&&g_policy.size()==2&&Toggle()&&!Hidden()&&Memory::Value<uint32_t>(menu+0x94)==0&&Memory::Value<uint32_t>(resource+0x94)==0,
        "utility HUD visibility restores its own baseline before applying both saved independent settings again");
    Leaving();check(Memory::Value<uint32_t>(menu+0x94)==1&&Memory::Value<uint32_t>(resource+0x94)==1,
        "utility show does not replace the independent policy's original restoration baseline");
    NativeHud();Pulse();const auto rootReplacedCalls=visibility;root=0;Pulse();Leaving();
    check(visibility==rootReplacedCalls&&g_policy.empty()&&!g_policyUi,"replaced UI roots drop snapshots without touching detached native children");
    bool policyCycles=true;for(unsigned i=0;i<128;++i){NativeHud(i%2==0,i%3==0);Pulse();Toggle();Toggle();Leaving();policyCycles=policyCycles&&Memory::Value<uint32_t>(menu+0x94)==(i%2==0?1u:0u)&&Memory::Value<uint32_t>(resource+0x94)==(i%3==0?1u:0u)&&g_policy.empty()&&!g_policyUi;}
    check(policyCycles,"128 map cycles with utility toggles restore mixed original visibility without retaining policy snapshots");
    Thunk(g_image.Address(0xB96B0),reinterpret_cast<uintptr_t>(NativeHide));Thunk(g_image.Address(0xBA100),reinterpret_cast<uintptr_t>(NativeShow));
    NativeHud();g_host.visibility=Host{}.visibility;bool nativeAbi=true;
    for(unsigned i=0;i<10000;++i){g_settings.InterfaceUpperMenuBar=g_settings.InterfaceResourceBar=(i%2)==0;uintptr_t before=0,afterStack=0;__asm mov before,esp
        Pulse();__asm mov afterStack,esp
        nativeAbi=nativeAbi&&before==afterStack&&Memory::Value<uint32_t>(menu+0x94)==(i%2==0?1u:0u)&&Memory::Value<uint32_t>(resource+0x94)==(i%2==0?1u:0u);}
    check(nativeAbi&&visibility==19998,"10000 first-party native visibility dispatches preserve thiscall object, stack and independent outputs");Leaving();g_host.visibility=Visibility;
    for(const auto vt:{0x992C60}){Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));}
    for(const auto vt:{0x99244C,0x994620}){Memory::Write(g_image.Address(vt+0xD0),g_image.Address(vt==0x99244C?0x9A320:0xA3430));Memory::Write(g_image.Address(vt+0xD4),g_image.Address(vt==0x99244C?0x9D450:0xA3BA0));}
    g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceMinimap",false},{"InterfacePeonBar",false},{"InterfaceTimeOfDay",false}});
    NativeElements();const auto minimap=Memory::Value<uintptr_t>(root+0x3C0),peon=Memory::Value<uintptr_t>(root+0x3E0),time=Memory::Value<uintptr_t>(root+0x3F8);
    Pulse();bool elementHidden=true;for(const auto object:{minimap,peon,time}){bool v=true;elementHidden=Visible(Describe(object),v)&&!v&&elementHidden;}
    check(elementHidden&&!Hidden(),"saved minimap peon and time switches hide the actual native element roots");Leaving();
    g_settings=WfeSettings{};g_settings.InterfaceModification=true;NativeHud(false,false);Memory::Write(menu+0x90,0u);Pulse();
    Memory::Write(menu+0x90,1u);Pulse();
    check(Memory::Value<uint32_t>(menu+0x94)==1&&!g_policy.at(0x3D0).blocked,"temporarily ineligible native show resumes when the original requested-visible flag allows it");Leaving();
    g_settings.InterfaceUpperMenuBar=g_settings.InterfaceResourceBar=false;
    bool elementChoices=true;
    for(unsigned choice=0;choice<8;++choice){
        NativeElements(false);g_settings.InterfaceMinimap=(choice&1)!=0;g_settings.InterfacePeonBar=(choice&2)!=0;g_settings.InterfaceTimeOfDay=(choice&4)!=0;Pulse();
        for(unsigned i=0;i<3;++i){bool visible=false;const uintptr_t object[]={minimap,peon,time};elementChoices=Visible(Describe(object[i]),visible)&&visible==((choice&(1u<<i))!=0)&&elementChoices;}
        elementChoices=elementChoices&&!clears&&!pointCalls&&g_policy.size()==5;Leaving();
        for(const auto object:{minimap,peon,time}){bool visible=true;elementChoices=Visible(Describe(object),visible)&&!visible&&elementChoices;}
    }
    check(elementChoices,"all eight minimap peon and time choices preserve independent menu settings and native geometry then restore initially hidden roots");
    g_settings.InterfaceMinimap=g_settings.InterfacePeonBar=g_settings.InterfaceTimeOfDay=false;
    g_settings.InterfaceModification=false;NativeElements();Pulse();
    check(!visibility&&g_policy.empty(),"disabled master leaves all five HUD roots and new sub-options untouched");
    g_settings.InterfaceModification=true;Pulse();const auto elementStable=visibility;for(unsigned i=0;i<10000;++i)Pulse();
    check(g_policy.size()==5&&visibility==elementStable&&!clears&&!pointCalls,"10000 five-element policy pulses do not repeat mutations or reposition independent native frames");Leaving();
    NativeElements();Pulse();bool toggles=Toggle()&&Hidden()&&Toggle()&&!Hidden();
    for(const auto object:{minimap,peon,time}){bool visible=true;toggles=Visible(Describe(object),visible)&&!visible&&toggles;}
    Leaving();for(const auto object:{minimap,peon,time}){bool visible=false;toggles=Visible(Describe(object),visible)&&visible&&toggles;}
    check(toggles,"whole-HUD toggles reapply all three saved element switches and map exit restores their earlier visibility");
    NativeElements();Memory::Write(minimap,g_image.Address(0x95B050));Memory::Write(peon+4,8u);Memory::Write(time+0x44,uintptr_t{});Pulse();
    check(visibility==2&&g_policy.size()==2,"minimap lookalikes malformed peon layouts and time wrappers fail closed without affecting valid menu policy");Leaving();
    bool elementCallbacks=true;
    for(const auto slot:{0x3C0u,0x3E0u,0x3F8u}){
        NativeElements();const auto object=Memory::Value<uintptr_t>(root+slot);callback=4;callbackPhase=3;callbackBody=Describe(object).body;Pulse();
        elementCallbacks=elementCallbacks&&!reentrantMutations&&g_policy.size()==5;Leaving();
        NativeElements();callback=2;callbackPhase=3;const auto destroyedBody=Describe(object).body;callbackBody=destroyedBody;Pulse();
        elementCallbacks=elementCallbacks&&!Memory::Value<uintptr_t>(destroyedBody)&&g_policy.find(slot)==g_policy.end();Leaving();
        elementCallbacks=elementCallbacks&&!Memory::Value<uintptr_t>(destroyedBody)&&g_policy.empty();
        NativeElements();callback=1;callbackPhase=3;callbackBody=Describe(object).body;Pulse();
        elementCallbacks=elementCallbacks&&!g_active&&g_policy.empty();for(const auto target:{minimap,peon,time}){bool visible=false;elementCallbacks=Visible(Describe(target),visible)&&visible&&elementCallbacks;}
    }
    check(elementCallbacks,"each new native element handles recursive rendering destruction and synchronous map exit without stale restoration");
    NativeElements();Pulse();Memory::Write(time+0xB0,0x52u);Pulse();const auto yieldedTime=visibility;
    bool elementYield=g_policy.at(0x3F8).blocked&&Toggle()&&Toggle();
    elementYield=elementYield&&Memory::Value<uint32_t>(time+0xB0)==0x52u;Leaving();
    check(elementYield&&Memory::Value<uint32_t>(time+0xB0)==0x52u&&visibility>yieldedTime,"time-indicator native flags and a competing visibility edit survive utility toggles and final restoration");
    g_settings.InterfacePeonBar=true;NativeElements(false);Memory::Write(peon+0x90,0u);Pulse();const auto pendingPeon=visibility;
    for(unsigned i=0;i<1000;++i)Pulse();bool eligible=visibility==pendingPeon&&!g_policy.at(0x3E0).owned&&!g_policy.at(0x3E0).blocked;
    Memory::Write(peon+0x90,1u);Memory::Write(peon+0x6C,menu);Pulse();eligible=eligible&&!Memory::Value<uint32_t>(peon+0x94);
    Memory::Write(menu+0x94,1u);Pulse();eligible=eligible&&Memory::Value<uint32_t>(peon+0x94)==1&&!g_policy.at(0x3E0).blocked;
    check(eligible,"peon show waits without repeated calls for native requested visibility and visible parent then resumes");Leaving();
    bool allCycles=true;g_settings.InterfacePeonBar=false;
    for(unsigned cycle=0;cycle<128;++cycle){NativeElements(cycle%2==0);Pulse();Toggle();Toggle();Leaving();
        for(const auto object:{minimap,peon,time}){bool visible=false;allCycles=Visible(Describe(object),visible)&&visible==(cycle%2==0)&&allCycles;}
        allCycles=allCycles&&g_policy.empty()&&!g_policyUi;}
    check(allCycles,"128 map cycles restore all five policy snapshots across mixed initial visibility and full-HUD toggles");
    Thunk(g_image.Address(0x9A320),reinterpret_cast<uintptr_t>(NativeFrameHide));Thunk(g_image.Address(0xA3430),reinterpret_cast<uintptr_t>(NativeFrameHide));
    Thunk(g_image.Address(0x9D450),reinterpret_cast<uintptr_t>(NativeFrameShow));Thunk(g_image.Address(0xA3BA0),reinterpret_cast<uintptr_t>(NativeFrameShow));
    NativeElements();g_settings.InterfaceUpperMenuBar=g_settings.InterfaceResourceBar=true;g_host.visibility=Host{}.visibility;bool frameAbi=true;
    for(unsigned i=0;i<10000;++i){g_settings.InterfaceMinimap=g_settings.InterfacePeonBar=g_settings.InterfaceTimeOfDay=i%2==0;uintptr_t before=0,after=0;__asm mov before,esp
        Pulse();__asm mov after,esp
        frameAbi=frameAbi&&before==after;for(const auto object:{minimap,peon,time}){bool visible=false;frameAbi=Visible(Describe(object),visible)&&visible==(i%2==0)&&frameAbi;}}
    check(frameAbi&&visibility==29997,"10000 first-party mixed CFrame and simple-frame dispatches preserve thiscall object stack and all three outputs");Leaving();g_host.visibility=Visibility;
    g_settings.InterfaceMinimap=g_settings.InterfacePeonBar=g_settings.InterfaceTimeOfDay=false;bool synchronousYield=true;
    for(const auto slot:{0x3C0u,0x3E0u,0x3F8u}){
        NativeElements();const auto object=Memory::Value<uintptr_t>(root+slot);callback=6;callbackPhase=3;callbackBody=Describe(object).body;Pulse();
        const auto stable=visibility;Pulse();bool visible=false;
        synchronousYield=synchronousYield&&g_policy.at(slot).blocked&&visibility==stable&&Visible(Describe(object),visible)&&visible;Leaving();
    }
    check(synchronousYield,"synchronous competing visibility writes yield each new element without repeatedly overwriting the other owner");
    NativeElements(false);g_settings.InterfacePeonBar=true;callback=7;callbackPhase=3;callbackBody=peon;Pulse();const auto deferredCalls=visibility;
    for(unsigned i=0;i<1000;++i)Pulse();bool duringCall=visibility==deferredCalls&&!g_policy.at(0x3E0).owned&&!g_policy.at(0x3E0).blocked;
    Memory::Write(peon+0x90,1u);Pulse();
    check(duringCall&&Memory::Value<uint32_t>(peon+0x94)==1&&!g_policy.at(0x3E0).blocked,"native show deferred during its callback waits without ownership then resumes when eligible");Leaving();
    for(const auto vt:{0x990ED8,0x990E44}){Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));}
    Memory::Write(g_image.Address(0x95A8A4+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x95A8A4+0xD4),g_image.Address(0xA3BA0));
    g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceHeroBar",false}});NativeHero();Pulse();
    const auto heroes=Memory::Value<uintptr_t>(root+0x3DC);bool heroHidden=Memory::Value<uint32_t>(heroes+0x94)==0;
    for(const auto button:heroButtons){const auto r=Describe(Memory::Value<uintptr_t>(button+0x1D8));bool visible=true;heroHidden=Visible(r,visible)&&!visible&&heroHidden;}
    check(heroHidden,"saved hero-bar switch hides the native row and all seven independent indicator frames");Leaving();
    check(HeroHookSignatures(LoadedGame()),"native hero indicator setter argument cache and derived show-hide ABI match supplied 1.27a without executing it");
    const auto originalHero=reinterpret_cast<HeroState>(NativeHeroState);g_heroState=originalHero;
    check(InstallHeroHook()&&g_heroState!=originalHero,"hero indicator interceptor installs real detours on the first-party native callback");
    NativeHero();Pulse();bool heroUpdates=true;
    for(unsigned i=0;i<7;++i){const auto button=heroButtons[i];originalHero(button,1);bool visible=true;
        heroUpdates=heroUpdates&&heroSeen==button&&heroValue==1&&Memory::Value<uint32_t>(button+0x1D4)==1&&Visible(Describe(Memory::Value<uintptr_t>(button+0x1D8)),visible)&&!visible;}
    check(heroUpdates&&heroStates==7,"all seven native indicator updates preserve original cached states while the hidden hero bar prevents stray sprites");
    Leaving();bool currentHero=true;for(const auto button:heroButtons){bool visible=false;currentHero=Visible(Describe(Memory::Value<uintptr_t>(button+0x1D8)),visible)&&visible&&currentHero;}
    check(currentHero,"hero-bar restoration uses each button's latest native indicator cache instead of stale initial visibility");
    NativeHero();Pulse();g_settings.InterfaceHeroBar=true;Pulse();originalHero(heroButtons[0],0x1234u);bool heroVisible=false;
    check(heroSeen==heroButtons[0]&&heroValue==0x1234u&&Memory::Value<uint32_t>(heroButtons[0]+0x1D4)==0x1234u&&Visible(Describe(Object(34)),heroVisible)&&heroVisible,
        "visible hero bar forwards the complete original state argument and current native output unchanged");Leaving();
    g_settings.InterfaceHeroBar=false;g_settings.InterfaceModification=false;NativeHero();Pulse();originalHero(heroButtons[0],1);heroVisible=false;
    check(Visible(Describe(Object(34)),heroVisible)&&heroVisible&&Memory::Value<uint32_t>(Memory::Value<uintptr_t>(root+0x3DC)+0x94)==1,
        "disabled interface master preserves native hero updates despite a saved hidden hero sub-option");Leaving();g_settings.InterfaceModification=true;
    NativeHero();Pulse();Memory::Write(heroes+0x94,1u);Pulse();originalHero(heroButtons[0],1);heroVisible=false;
    check(g_policy.at(0x3DC).blocked&&Visible(Describe(Object(34)),heroVisible)&&heroVisible,"a competing hero-root visibility change also yields indicator control");Leaving();
    NativeHero();g_settings.InterfaceModification=false;Pulse();Toggle();originalHero(heroButtons[0],1);heroVisible=true;
    check(Hidden()&&Visible(Describe(Object(34)),heroVisible)&&!heroVisible,"whole-HUD utility hiding suppresses later hero indicators even when the interface master is disabled");
    Toggle();heroVisible=false;check(!Hidden()&&Visible(Describe(Object(34)),heroVisible)&&heroVisible,"whole-HUD utility show restores the updated native hero indicator cache");Leaving();g_settings.InterfaceModification=true;
    NativeHero();Pulse();const auto foreignHero=CreateThread(nullptr,0,[](LPVOID)->DWORD{reinterpret_cast<HeroState>(NativeHeroState)(heroButtons[0],1);return 0;},nullptr,0,nullptr);
    WaitForSingleObject(foreignHero,INFINITE);CloseHandle(foreignHero);heroVisible=false;
    check(Visible(Describe(Object(34)),heroVisible)&&heroVisible,"foreign-thread hero updates forward native state without UI-owner mutations");Leaving();
    NativeHero();Pulse();inGame=false;originalHero(heroButtons[0],1);heroVisible=false;
    check(Visible(Describe(Object(34)),heroVisible)&&heroVisible,"lobby hero callbacks forward the original indicator state without applying map policy");inGame=true;Leaving();
    bool heroCallbacks=true;
    for(int action:{1,2,3,4,5,6,7}){NativeHero();Pulse();heroAction=action;originalHero(heroButtons[0],1);
        heroCallbacks=heroCallbacks&&heroStates==(action==6?2u:1u)&&!g_heroUpdating&&!g_heroCall.button;
        if(action==1)heroCallbacks=heroCallbacks&&!g_active;
        if(action==2)heroCallbacks=heroCallbacks&&!Memory::Value<uintptr_t>(heroButtons[0]);
        if(action==3)heroCallbacks=heroCallbacks&&!Memory::Value<uintptr_t>(Object(34)+0xB4);
        if(action==4||action==7){bool visible=false;heroCallbacks=heroCallbacks&&Visible(Describe(Object(34)),visible)&&visible;}
        if(action==6){bool visible=true;heroCallbacks=heroCallbacks&&Memory::Value<uint32_t>(heroButtons[0]+0x1D4)==0&&Visible(Describe(Object(34)),visible)&&!visible;}
        Leaving();}
    check(heroCallbacks,"hero native callbacks handle map exit destruction same-address reuse UI replacement recursion and a new map without stale writes");
    NativeHero();Pulse();const auto outside=Object(43),outsideSprite=Object(44);
    Memory::Write(outside,g_image.Address(0x990E44));Memory::Write(outside+4,9u);Memory::Write(outside+0x6C,heroes);Memory::Write(outside+0x1D4,0u);Memory::Write(outside+0x1D8,outsideSprite);
    Memory::Write(outsideSprite,g_image.Address(0x95A8A4));Memory::Write(outsideSprite+0x44,outsideSprite);Memory::Write(outsideSprite+0xB4,g_image.Address(0x95A994));Memory::Write(outsideSprite+0xB8,9u);Memory::Write(outsideSprite+0xB0,1u);
    originalHero(outside,1);heroVisible=false;
    check(Visible(Describe(outsideSprite),heroVisible)&&heroVisible,"a lookalike hero button outside the verified row vectors keeps its original indicator output");
    Memory::Write(heroes+0x124,0xFFFFFFFFu);originalHero(heroButtons[0],1);heroVisible=false;
    check(Visible(Describe(Object(34)),heroVisible)&&heroVisible,"malformed hero-grid metadata fails closed while forwarding the native state update");Leaving();
    bool heroCycles=true;for(unsigned cycle=0;cycle<128;++cycle){NativeHero();Pulse();for(unsigned i=0;i<7;++i)originalHero(heroButtons[i],(cycle+i)%2);Toggle();Toggle();Leaving();
        for(unsigned i=0;i<7;++i){bool visible=false;heroCycles=Visible(Describe(Object(34+i)),visible)&&visible==((cycle+i)%2!=0)&&heroCycles;}
        heroCycles=heroCycles&&g_policy.empty()&&!g_heroCall.button&&!g_heroUpdating;}
    check(heroCycles,"128 map cycles and HUD toggles restore all seven current native hero states without retaining callback ownership");
    NativeHero();Pulse();bool heroAbi=true;
    for(unsigned i=0;i<10000;++i){const auto button=heroButtons[i%7];const uint32_t state=(i/7)%2;uintptr_t before=0,after=0;__asm mov before,esp
        originalHero(button,state);__asm mov after,esp
        bool visible=true;heroAbi=heroAbi&&before==after&&heroSeen==button&&heroValue==state&&Memory::Value<uint32_t>(button+0x1D4)==state&&Visible(Describe(Memory::Value<uintptr_t>(button+0x1D8)),visible)&&!visible;}
    check(heroAbi&&heroStates==10000,"10000 real first-party hero detour calls preserve thiscall registers ret4 stack original argument and native cache");Leaving();
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_heroState),reinterpret_cast<PVOID>(HeroStateHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR&&g_heroState==originalHero,
        "first-party hero detour detaches without retaining native redirection");g_heroState=nullptr;
    for(const auto vt:{0x95C9A4u,0x98F364u,0x95C8A4u}){Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));}
    Memory::Write(g_image.Address(0x9922FC+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x9922FC+0xD4),g_image.Address(0xA3BA0));
    NativeControls();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceMinimapButtons",false},{"InterfacePortrait",false},{"InterfaceTooltip",false},{"InterfaceMouseTooltip",false}});Pulse();
    bool controlsHidden=true;
    for(const auto slot:{0x408u,0x40Cu,0x410u,0x414u,0x418u,0x3F4u,0x1CCu}){const auto r=Describe(Memory::Value<uintptr_t>(root+slot));Anchors a{};
        controlsHidden=controlsHidden&&ReadPoints(r.body,a)&&a[slot==0x3F4?6:slot==0x1CC?8:0].present&&a[slot==0x3F4?6:slot==0x1CC?8:0].x==(slot==0x3F4?1.f:2.f);}
    check(controlsHidden,"saved minimap buttons portrait and tooltip switches use the original offscreen anchor paths");Leaving();
    check(LayoutSignatures(LoadedGame()),"native button portrait tooltip constructors member stores and scaled-size getter ABI match supplied 1.27a read-only");
    for(const auto vt:{0x98F364u,0x95C8A4u,0x95C850u,0x992424u}){Memory::Write(g_image.Address(vt+0x18),g_image.Address(0xBCE40));Memory::Write(g_image.Address(vt+0x1C),g_image.Address(0xBCDF0));}
    constexpr unsigned controlSlots[]={0x408u,0x40Cu,0x410u,0x414u,0x418u,0x3F4u,0x1CCu};
    constexpr uint32_t buttonY[]={0xBEE978D5u,0xBEF4BC6Au,0xBEFF7CEEu,0xBF05A1CBu,0xBF0C8B44u};
    const auto close=[](float a,float b){return std::abs(a-b)<.000001f;};
    const auto at=[&](unsigned slot){Anchors a{};ReadPoints(Describe(Memory::Value<uintptr_t>(root+slot)).body,a);return a;};
    bool combinations=true;
    for(unsigned mask=0;mask<16;++mask){
        NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMinimapButtons=(mask&1)!=0;g_settings.InterfacePortrait=(mask&2)!=0;g_settings.InterfaceTooltip=(mask&4)!=0;g_settings.InterfaceMouseTooltip=(mask&8)!=0;
        std::array<Anchors,7> baseline{};std::array<bool,7> visible{};std::array<std::array<float,3>,7> sizes{};
        for(unsigned i=0;i<7;++i){const auto r=Describe(Memory::Value<uintptr_t>(root+controlSlots[i]));baseline[i]=at(controlSlots[i]);
            if(r.frame)Memory::Write(r.object+0xB0,(i+mask)%2?0x51u:0x50u);else Memory::Write(r.body+0x94,(i+mask)%2);
            Visible(r,visible[i]);sizes[i]=Memory::Value<std::array<float,3>>(r.body+0x58);}
        Pulse();
        for(unsigned i=0;i<7;++i){const auto slot=controlSlots[i];const auto r=Describe(Memory::Value<uintptr_t>(root+slot));const auto a=at(slot);bool shown=false;
            combinations=combinations&&Visible(r,shown)&&shown==visible[i]&&Memory::Value<std::array<float,3>>(r.body+0x58)==sizes[i];
            if(i<5)combinations=combinations&&(g_settings.InterfaceMinimapButtons?a==baseline[i]:a[0].present&&a[0].relative==root+0xB4&&a[0].point==0&&a[0].x==2.f&&a[0].y==FloatBits(buttonY[i]));
            else if(i==5)combinations=combinations&&(g_settings.InterfacePortrait?a==baseline[i]:a[6].present&&a[6].relative==Describe(Memory::Value<uintptr_t>(root+0x428)).body&&a[6].point==6&&a[6].x==1.f&&a[6].y==1.f);
            else combinations=combinations&&a[8].present&&a[8].relative==root+0xB4&&a[8].point==0&&
                (g_settings.InterfaceTooltip?(g_settings.InterfaceMouseTooltip?close(a[8].x,.222f)&&close(a[8].y,-.1925f):a[8].x==.8f&&a[8].y==-.435f):a[8].x==2.f&&a[8].y==2.f);
        }
        combinations=combinations&&visibility==0;Leaving();
        for(unsigned i=0;i<7;++i)combinations=combinations&&at(controlSlots[i])==baseline[i];
        combinations=combinations&&g_layout.empty()&&!g_layoutUi&&!g_restoringLayout;
    }
    check(combinations,"all 16 native control choices preserve visibility dimensions and exact original anchors then restore every frame");
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceMinimapButtons=g_settings.InterfacePortrait=g_settings.InterfaceTooltip=g_settings.InterfaceMouseTooltip=false;
    const auto beforeDisabled=at(0x1CC);Pulse();check(at(0x1CC)==beforeDisabled&&!clears&&!pointCalls&&!visibility&&!pointerReads&&g_layout.empty(),"disabled interface master leaves native positioning and mouse queries untouched");Leaving();
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;Pulse();const auto unchanged=pointCalls;
    for(unsigned i=0;i<128;++i)Pulse();check(pointCalls==unchanged,"unchanged native tooltip geometry does not repeat positioning or refresh calls");
    bool quadrants=true;const POINT pixels[]={{125,100},{900,100},{125,500},{900,500}};const float expectedX[]={.222f,.72f,.222f,.72f},expectedY[]={-.1925f,-.1925f,-.4925f,-.4925f};
    for(unsigned i=0;i<4;++i){pointerPoint=pixels[i];Pulse();const auto a=at(0x1CC);quadrants=quadrants&&close(a[8].x,expectedX[i])&&close(a[8].y,expectedY[i]);}
    check(quadrants,"mouse-attached tooltip uses all four original client-coordinate quadrants and native decoration bounds");
    pointerPoint={125,100};const auto tooltip=Memory::Value<uintptr_t>(root+0x1CC),extra=Memory::Value<uintptr_t>(root+0x16C);
    Memory::Write(tooltip+0x58,.24f);Memory::Write(tooltip+0x5C,.1f);Memory::Write(tooltip+0x60,1.5f);Memory::Write(extra+0x60,2.f);Pulse();auto tooltipAt=at(0x1CC);
    check(close(tooltipAt[8].x,.464f)&&close(tooltipAt[8].y,-.2825f),"native tooltip size and scale changes recompute attachment without overwriting either native dimension");
    Memory::Write(root+0x16C,uintptr_t{});Pulse();tooltipAt=at(0x1CC);check(close(tooltipAt[8].x,.46f)&&close(tooltipAt[8].y,-.2425f),"an absent optional native decoration contributes zero bounds to mouse attachment");
    const auto invalidBaseline=tooltipAt;Memory::Write(tooltip+0x58,std::numeric_limits<float>::quiet_NaN());pointerPoint={900,500};Pulse();
    check(at(0x1CC)==invalidBaseline,"invalid native tooltip dimensions prevent layout mutation without calling an unverified size method");Memory::Write(tooltip+0x58,.24f);
    bool pointerFailures=true;
    for(unsigned failure=0;failure<10;++failure){ResetPointer();pointerPoint={900,500};
        if(failure==0)pointerWindow=false;if(failure==1)pointerFocus=false;if(failure==2)pointerIconic=true;
        if(failure==3)pointerCursorOk=false;if(failure==4)pointerClientOk=false;if(failure==5)pointerRectOk=false;
        if(failure==6)pointerRect.right=0;if(failure==7)pointerRect.bottom=0;if(failure==8)pointerRect.right=-1;if(failure==9)pointerRect.bottom=-1;
        const auto a=at(0x1CC);const auto calls=pointCalls;Pulse();pointerFailures=pointerFailures&&at(0x1CC)==a&&pointCalls==calls;
    }
    check(pointerFailures,"unfocused minimized missing failed or zero-size client windows preserve the last valid tooltip position");ResetPointer();
    pointerPoint={-500,-500};float cursorX=0,cursorY=0;bool clamped=CursorCoordinates(cursorX,cursorY)&&cursorX==0&&cursorY==0;
    pointerPoint={5000,5000};clamped=clamped&&CursorCoordinates(cursorX,cursorY)&&cursorX==1&&cursorY==1;
    check(clamped,"out-of-client mouse coordinates use the original zero-to-one clamp without integer overflow");
    pointerNativeWindow=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"First-party coordinate fixture",WS_POPUP,10,10,500,400,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    ResetPointer();pointerPoint={100,80};bool realClient=pointerNativeWindow&&ClientToScreen(pointerNativeWindow,&pointerPoint);
    g_pointer.client=ScreenToClient;g_pointer.rect=GetClientRect;g_pointer.iconic=IsIconic;
    realClient=realClient&&CursorCoordinates(cursorX,cursorY)&&close(cursorX,.16f)&&close(cursorY,.1125f)&&!IsWindowVisible(pointerNativeWindow);
    check(realClient,"actual Win32 client conversion works on a hidden first-party window without moving the user's mouse");
    if(pointerNativeWindow)DestroyWindow(pointerNativeWindow);pointerNativeWindow=nullptr;ResetPointer();
    // Round 27 (NC-09): CursorCoordinates resolves GA_ROOT for WS_CHILD inside Black Warcraft III wrapper window
    {
        static HWND wrappedTop = nullptr;
        wrappedTop = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Wrapper fixture", WS_POPUP, 10, 10, 500, 400, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        pointerNativeWindow = wrappedTop ? CreateWindowExW(0, L"STATIC", L"Child fixture", WS_CHILD, 0, 0, 500, 400, wrappedTop, nullptr, GetModuleHandleW(nullptr), nullptr) : nullptr;
        ResetPointer();
        pointerPoint = {100, 80};
        bool wrappedOk = wrappedTop && pointerNativeWindow && ClientToScreen(pointerNativeWindow, &pointerPoint);
        g_pointer.foreground = []() -> HWND { return wrappedTop; };
        g_pointer.client = ScreenToClient;
        g_pointer.rect = GetClientRect;
        g_pointer.iconic = IsIconic;
        float wx = 0, wy = 0;
        wrappedOk = wrappedOk && CursorCoordinates(wx, wy) && close(wx, .16f) && close(wy, .1125f);
        check(wrappedOk, "Round 27 NC-09 CursorCoordinates resolves same-thread GA_ROOT wrapper window for WS_CHILD game canvas");
        if (wrappedTop) DestroyWindow(wrappedTop);
        wrappedTop = nullptr;
        pointerNativeWindow = nullptr;
        ResetPointer();
    }
    // Round 27 (NC-03): ConsoleTextures & ReplayRegion honor exact TSExplicitList sentinel ~(parent + 0xD4) and reject arbitrary unreadable pointers
    {
        NativePanels();
        const auto console = Memory::Value<uintptr_t>(root + 0x428);
        const auto exactSentinel = ~Memory::Add(console, 0xD4);
        consoleNodes[3].next = exactSentinel;
        check(ConsoleTextures(root).size() == 3,
            "Round 27 NC-03 ConsoleTextures terminates cleanly on exact TSExplicitList sentinel ~(console + 0xD4)");
        consoleNodes[3].next = 0xDEADBEEFu;
        check(ConsoleTextures(root).empty(),
            "Round 27 NC-03 ConsoleTextures still fails closed on arbitrary unreadable high-address corruption");
        NativeReplay();
        const auto panel = ReplayRoot(root);
        const auto savedNext = replayRegions[2][1];
        if (panel) {
            replayRegions[2][1] = ~Memory::Add(panel, 0xD4);
        }
        check(panel != 0 && ReplayRegion(panel, 2) == Object(91) && ReplayRegion(panel, 3) == 0,
            "Round 27 NC-03 ReplayRegion terminates cleanly on exact TSExplicitList sentinel ~(panel + 0xD4)");
        replayRegions[2][1] = savedNext;
    }
    // R-03: LAA-safe TSList sentinel guard in ComputePulseFingerprint triggers zero hardware AVs and ignores obj+0x9C text pointer churn
    {
        NativePanels();
        NativeReplay();
        const auto console = Memory::Value<uintptr_t>(root + 0x428);
        const auto panel = ReplayRoot(root);
        const auto inner = Object(93);
        const auto consoleSentinel = ~Memory::Add(console, 0xD4);
        const auto replaySentinel = panel ? ~Memory::Add(panel, 0xD4) : 0u;
        const auto innerSentinel = ~Memory::Add(inner, 0xD4);
        const bool laaGuardOk =
            !ValidListNode(0u, consoleSentinel) &&
            !ValidListNode(0x00000004u, consoleSentinel) &&
            !ValidListNode(consoleSentinel, consoleSentinel) &&
            !ValidListNode(0xFFFF0001u, consoleSentinel) &&
            !ValidListNode(0x80000003u, consoleSentinel) &&
            ValidListNode(0x80001000u, consoleSentinel) &&
            ValidListNode(0xB2340010u, consoleSentinel) &&
            ValidListNode(0xFFFE0000u, consoleSentinel);

        const auto savedConsoleNext = consoleNodes[3].next;
        const auto savedReplayNext = replayRegions[2][1];
        const auto savedInnerNext = replayInnerRegions[2][1];
        consoleNodes[3].next = consoleSentinel;
        if (panel) replayRegions[2][1] = replaySentinel;
        replayInnerRegions[2][1] = innerSentinel;

        testAvCount = 0;
        PVOID vehHandle = AddVectoredExceptionHandler(1, TestAvVeh);
        uint64_t fpSum = 0;
        for (unsigned i = 0; i < 64; ++i) {
            fpSum ^= ComputePulseFingerprint(root, 3, true);
        }
        if (vehHandle) RemoveVectoredExceptionHandler(vehHandle);
        (void)fpSum;

        consoleNodes[3].next = savedConsoleNext;
        replayRegions[2][1] = savedReplayNext;
        replayInnerRegions[2][1] = savedInnerNext;

        // Verify obj+0x9C text pointer changes do not churn ComputePulseFingerprint
        const auto fontObj = Object(95);
        LayoutRecord fontRec{};
        fontRec.slot = 0x5555u;
        fontRec.frame.object = fontObj;
        fontRec.frame.body = fontObj;
        g_layout[fontRec.slot] = fontRec;
        g_infoFonts[fontRec.slot] = {1u, nullptr};
        Memory::Write(fontObj + 0x9C, reinterpret_cast<uintptr_t>("hp 100/100"));
        const uint64_t fpA = ComputePulseFingerprint(root, 3, true);
        Memory::Write(fontObj + 0x9C, reinterpret_cast<uintptr_t>("hp 99/100 reallocated"));
        const uint64_t fpB = ComputePulseFingerprint(root, 3, true);
        g_infoFonts.erase(fontRec.slot);
        g_layout.erase(fontRec.slot);

        check(laaGuardOk && testAvCount == 0 && fpA == fpB,
            "R-03 ComputePulseFingerprint guards TSList sentinels with LAA-safe checks (0 AVs) and ignores CSimpleFontString +0x9C text pointer churn");

        // Dynamic CHeroBar hero addition and first-cooldown / cover emergence must immediately invalidate steady fingerprint.
        const auto savedHeroRoot = Memory::Value<uintptr_t>(root + 0x3DC);
        const auto heroGridObj = Object(97);
        const auto heroBtnObj = Object(98);
        const auto heroBarObj = Object(99);
        objects[97].fill(0); objects[98].fill(0); objects[99].fill(0);
        std::array<uintptr_t, 4> heroRowHeader{};
        std::array<uintptr_t, 2> heroRowEntries{ heroBtnObj, 0 };
        heroRowHeader[1] = 1u;
        heroRowHeader[2] = reinterpret_cast<uintptr_t>(heroRowEntries.data());
        Memory::Write(heroGridObj, g_image.Address(0x990ED8));
        Memory::Write(heroGridObj + 0x124, 0u);
        Memory::Write(heroGridObj + 0x128, 1u);
        Memory::Write(heroGridObj + 0x154, reinterpret_cast<uintptr_t>(heroRowHeader.data()));
        Memory::Write(root + 0x3DC, heroGridObj);
        testAvCount = 0;
        PVOID vehHero = AddVectoredExceptionHandler(1, TestAvVeh);
        const uint64_t fpHero0 = ComputePulseFingerprint(root, 3, true);
        Memory::Write(heroGridObj + 0x124, 1u);
        const uint64_t fpHero1 = ComputePulseFingerprint(root, 3, true);
        Memory::Write(heroBtnObj + 0x1CC, heroBarObj);
        const uint64_t fpHero2 = ComputePulseFingerprint(root, 3, true);
        Memory::Write(root + 0x3DC, savedHeroRoot);

        // Unowned button cooldown sprite (+0x1A8 -> +0x174) and cover (+0x194) first emergence must change fingerprint.
        const auto btnObj = Object(100);
        const auto btnSpriteObj = Object(101);
        const auto btnCoverObj = Object(102);
        objects[100].fill(0); objects[101].fill(0); objects[102].fill(0);
        Memory::Write(btnObj, g_image.Address(0x98F6A8));
        Memory::Write(btnObj + 0x1A8, btnSpriteObj);
        Memory::Write(btnSpriteObj + 0x174, 0u);
        Memory::Write(btnObj + 0x194, uintptr_t{0});
        LayoutRecord btnRec{};
        btnRec.slot = 0x6666u;
        btnRec.frame.object = btnObj;
        btnRec.frame.body = btnObj;
        g_layout[btnRec.slot] = btnRec;
        const uint64_t fpBtn0 = ComputePulseFingerprint(root, 3, true);
        Memory::Write(btnSpriteObj + 0x174, 1u);
        const uint64_t fpBtn1 = ComputePulseFingerprint(root, 3, true);
        Memory::Write(btnObj + 0x194, btnCoverObj);
        const uint64_t fpBtn2 = ComputePulseFingerprint(root, 3, true);
        g_layout.erase(btnRec.slot);
        if (vehHero) RemoveVectoredExceptionHandler(vehHero);
        check(fpHero0 != fpHero1 && fpHero1 != fpHero2 && fpBtn0 != fpBtn1 && fpBtn1 != fpBtn2 && testAvCount == 0,
            "ComputePulseFingerprint detects dynamic CHeroBar additions and first-time ability cooldown sprite/cover creation with 0 AVs");
    }
    Leaving();
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMinimapButtons=g_settings.InterfacePortrait=g_settings.InterfaceTooltip=false;Pulse();
    const auto foreignLayoutTarget=Describe(Memory::Value<uintptr_t>(root+0x410));PointCall(foreignLayoutTarget.body,0,4,root+0xB4,4,.321f,.654f,0);const auto foreignPoints=at(0x410);Pulse();
    bool yielded=g_layout.at(0x410).blocked;Toggle();Toggle();Leaving();
    check(yielded&&at(0x410)==foreignPoints,"a competing minimap button position survives full-HUD toggles and final layout restoration");
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMinimapButtons=g_settings.InterfacePortrait=g_settings.InterfaceTooltip=false;Pulse();
    callback=11;callbackPhase=0;callbackBody=Memory::Value<uintptr_t>(root+0x1CC);const bool crossedMap=Toggle();callbackBody=0;
    check(!crossedMap&&!Hidden()&&g_active&&g_layout.empty()&&g_records.empty(),"HUD hide cannot cross a map epoch changed by independent layout restoration");Leaving();
    NativeControls();ResetPointer();g_settings={};Toggle();callback=12;callbackPhase=0;callbackBody=bodies[1];const bool showedNewMap=Toggle();callbackBody=0;Anchors newWorld{};ReadPoints(bodies[1],newWorld);
    check(!showedNewMap&&!Hidden()&&g_active&&g_records.empty()&&!newWorld[0].present&&newWorld[4].present&&newWorld[4].x==.456f&&
        clears+refreshes+pointCalls+visibility==epochMutationCount,"HUD show stops old snapshots when restoration enters another map with reused frame addresses");Leaving();
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMouseTooltip=false;
    callback=8;callbackPhase=1;callbackBody=Memory::Value<uintptr_t>(root+0x1CC);Pulse();const auto synchronous=at(0x1CC);const auto synchronousCalls=pointCalls;Pulse();Leaving();
    check(at(0x1CC)==synchronous&&pointCalls==synchronousCalls,"synchronous native positioning competition yields control instead of repeating or restoring stale tooltip anchors");callbackBody=0;
    bool layoutCallbacks=true;
    for(const auto slot:controlSlots)for(unsigned phase=0;phase<3;++phase)for(const auto action:{1,2,3,4,9,11}){
        NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMinimapButtons=g_settings.InterfacePortrait=g_settings.InterfaceTooltip=false;
        const auto target=Describe(Memory::Value<uintptr_t>(root+slot));const auto originalPoints=at(slot);callback=action;callbackPhase=phase;callbackBody=target.body;Pulse();
        if(action==1)layoutCallbacks=layoutCallbacks&&!g_active&&g_layout.empty()&&at(slot)==originalPoints;
        if(action==2||action==9)layoutCallbacks=layoutCallbacks&&g_layout.find(slot)==g_layout.end();
        if(action==3)layoutCallbacks=layoutCallbacks&&!root;
        if(action==4)layoutCallbacks=layoutCallbacks&&!reentrantMutations;
        if(action==11)layoutCallbacks=layoutCallbacks&&g_active&&g_layout.empty()&&at(slot)==originalPoints;
        callback=0;callbackBody=0;Leaving();
    }
    check(layoutCallbacks,"all seven layout targets handle clear point refresh reentry destruction same-address reuse UI replacement and map changes without stale writes");
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMinimapButtons=g_settings.InterfacePortrait=g_settings.InterfaceTooltip=false;
    callback=10;callbackPhase=1;callbackBody=Describe(Memory::Value<uintptr_t>(root+0x3F4)).body;Pulse();const auto retiredPortrait=at(0x3F4);Leaving();
    check(at(0x3F4)==retiredPortrait,"a retired console reference cannot be restored into a reused relative portrait anchor");callbackBody=0;
    bool coordinateCallbacks=true;
    for(const auto action:{1,2,3,4}){NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;pointerAction=action;Pulse();
        if(action==1)coordinateCallbacks=coordinateCallbacks&&!g_active&&g_layout.empty();
        if(action==2)coordinateCallbacks=coordinateCallbacks&&g_layout.find(0x1CC)==g_layout.end();
        if(action==3)coordinateCallbacks=coordinateCallbacks&&g_active&&g_layout.empty();
        if(action==4)coordinateCallbacks=coordinateCallbacks&&!root;
        Leaving();}
    check(coordinateCallbacks,"window-coordinate callbacks can leave replace or retire the tooltip without applying an outdated layout snapshot");
    bool layoutCycles=true;
    for(unsigned cycle=0;cycle<128;++cycle){NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceMinimapButtons=cycle%2!=0;g_settings.InterfacePortrait=cycle%3!=0;g_settings.InterfaceTooltip=cycle%4!=0;g_settings.InterfaceMouseTooltip=cycle%5!=0;
        std::array<Anchors,7> baseline{};for(unsigned i=0;i<7;++i)baseline[i]=at(controlSlots[i]);Pulse();Toggle();Toggle();Leaving();
        for(unsigned i=0;i<7;++i)layoutCycles=layoutCycles&&at(controlSlots[i])==baseline[i];
        layoutCycles=layoutCycles&&g_layout.empty()&&!g_layoutUi&&!g_restoringLayout;}
    check(layoutCycles,"128 map cycles restore every original layout across all display choices mouse attachment and full-HUD hiding");
    NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;layoutProbeCalls=0;const auto savedPoint=g_api.point;g_api.point=reinterpret_cast<WfeSourceInterface::Point>(NativePointProbe);bool layoutAbi=true;
    for(unsigned i=0;i<10000;++i){pointerPoint=i%2?POINT{900,500}:POINT{125,100};uintptr_t before=0,after=0;__asm mov before,esp
        Pulse();__asm mov after,esp
        const auto a=at(0x1CC);layoutAbi=layoutAbi&&before==after&&pointProbe.body==Memory::Value<uintptr_t>(root+0x1CC)&&pointProbe.relative==root+0xB4&&pointProbe.point==8&&pointProbe.relativePoint==0&&pointProbe.flags==0&&pointProbe.x==a[8].x&&pointProbe.y==a[8].y;}
    g_api.point=savedPoint;check(layoutAbi&&layoutProbeCalls==10000,"10000 first-party native layout calls preserve thiscall object float slots all point arguments and ret28 stack cleanup");Leaving();
    // M-01: Mouse tooltip movement stays on zero-VirtualQuery steady fast path without full HUD re-runs.
    {
        const auto savedPointerApi=g_pointer;const auto savedPointerPoint=pointerPoint;
        NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;
        Pulse();Pulse();
        const bool steadyPrimed=g_steadyValid;
        const uint64_t hitsBefore=g_steadyHits,fullBefore=g_fullPasses;
        bool sweepAccurate=true;
        for(unsigned step=0;step<200;++step){
            const unsigned q=step&3u;
            pointerPoint=pixels[q];
            Pulse();
            const auto a=at(0x1CC);
            sweepAccurate=sweepAccurate&&close(a[8].x,expectedX[q])&&close(a[8].y,expectedY[q]);
        }
        check(steadyPrimed&&g_steadyValid&&sweepAccurate&&(g_steadyHits-hitsBefore)==200&&(g_fullPasses-fullBefore)==0,
            "M-01 mouse movement across 200 frames updates tooltip 0x1CC on steady fast path with zero full HUD passes");
        Leaving();
        bool steadyCallbacks=true;
        for(const auto action:{1,2,3,4}){
            NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;
            Pulse();Pulse();
            const bool primed=g_steadyValid;
            pointerPoint={900,500};pointerAction=action;
            Pulse();
            steadyCallbacks=steadyCallbacks&&primed&&!g_steadyValid;
            if(action==1)steadyCallbacks=steadyCallbacks&&!g_active&&g_layout.empty();
            if(action==2)steadyCallbacks=steadyCallbacks&&g_layout.find(0x1CC)==g_layout.end();
            if(action==3)steadyCallbacks=steadyCallbacks&&g_active&&g_layout.empty();
            if(action==4)steadyCallbacks=steadyCallbacks&&!root;
            Leaving();
        }
        g_pointer=savedPointerApi;pointerPoint=savedPointerPoint;
        check(steadyCallbacks,"M-01 steady-state tooltip fast path invalidates and aborts cleanly on reentrant leave retire or UI replacement");
    }
    // H-4: Unrelated CLayoutFrame destruction (e.g. HP bars, damage tags) must not invalidate steady HUD state or trigger full passes.
    {
        NativeControls();ResetPointer();g_settings={};g_settings.InterfaceModification=true;
        Pulse();Pulse();
        const bool primed=g_steadyValid;
        const uint64_t upgradeEpochBefore=g_upgradeEpoch,layoutEpochBefore=g_layoutEpoch,fullBefore=g_fullPasses;
        for(unsigned i=0;i<100;++i){
            Retire(Object(110+(i%10)));
        }
        const bool stayedSteady=primed&&g_steadyValid&&g_upgradeEpoch==upgradeEpochBefore&&g_layoutEpoch==layoutEpochBefore;
        Pulse();
        const bool zeroFullPassesAfterUnrelated=(g_fullPasses==fullBefore);
        const auto trackedBody=Describe(Memory::Value<uintptr_t>(root+0x3F4)).body;
        Retire(trackedBody);
        const bool retiredTrackedInvalidates=!g_steadyValid&&g_upgradeEpoch==upgradeEpochBefore+1&&g_layout.find(0x3F4)==g_layout.end();
        check(stayedSteady&&zeroFullPassesAfterUnrelated&&retiredTrackedInvalidates,
            "H-4 Retire ignores unrelated CLayoutFrame destruction in steady state while immediately invalidating tracked HUD elements");
        Leaving();
    }
    failures+=PanelProbe();failures+=BlackBarsProbe();failures+=InfoBarProbe();failures+=CommandUiProbe();failures+=BoardUiProbe();failures+=ReplayUiProbe();failures+=UpgradeLayoutProbe();failures+=UpgradeVisualProbe();failures+=UpgradeControllerProbe();failures+=UpgradeHeroProbe();failures+=UpgradeResourceProbe();failures+=UpgradeInfoProbe();
    if(actual)FreeLibrary(actual);WfeSourceLayoutLifetime::destroyed=nullptr;g_image={};g_initialized=false;VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

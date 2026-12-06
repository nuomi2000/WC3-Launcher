// Exercise the production render -> runtime -> interface chain. Every executed
// native callback and every mutable frame below belongs to this test fixture.
#include "../../dllloader/dllloader/AssistSourceInfoBindings.h"
namespace WfeSourceInfoBindings {
unsigned fixtureGraphVisits=0;
bool CountComplete(const WfeSource::GameImage& image,const CompleteSnapshot& value){++fixtureGraphVisits;return MatchesComplete(image,value);}
bool CountStructure(const WfeSource::GameImage& image,const CompleteSnapshot& value){++fixtureGraphVisits;return MatchesStructure(image,value);}
}
#define MatchesComplete CountComplete
#define MatchesStructure CountStructure
#define main InterfaceFixtureMain
#include "AssistSourceInterfaceTests.cpp"
#undef main
#undef MatchesComplete
#undef MatchesStructure
#include "../../dllloader/dllloader/AssistSourceRender.cpp"
#include "../../dllloader/dllloader/AssistSourceRuntime.cpp"

namespace RuntimeFixture {
unsigned draws=0,before=0,after=0,monitorReads=0,clock=100;
unsigned cancelBoundary=0;
uintptr_t first=0,second=0;
bool nested=false;
__declspec(noinline) uint32_t __fastcall Draw(uintptr_t a,uintptr_t b){
    ++draws;first=a;second=b;
    if(nested){nested=false;WfeSourceRender::RenderHook(7,8);}
    return uint32_t(a^b^0x12345678u);
}
HWND Window(){return reinterpret_cast<HWND>(Fixture::Object(219));}
HMONITOR WINAPI Monitor(HWND,DWORD){++monitorReads;return reinterpret_cast<HMONITOR>(1);}
BOOL WINAPI MonitorInfo(HMONITOR,LPMONITORINFO value){value->rcMonitor={0,0,2520,1080};value->rcWork={0,0,2000,1000};return TRUE;}
DWORD WINAPI Tick(){return clock;}
void Setup(WfeSourceInfoBindings::Panel panel){
    Fixture::InfoFixture::runtimeCallback={};Fixture::InfoFixture::Setup(panel,true);
    Fixture::g_settings.InterfaceUpgraded=true;Fixture::g_settings.InterfaceAutoAspectRatio=false;
    Fixture::g_settings.InterfaceAspectRatio=3;
    Fixture::g_aspectHost={Window,Monitor,MonitorInfo,Tick};
    WfeSourceRuntime::g_thread=GetCurrentThreadId();WfeSourceRuntime::g_active=true;
    WfeSourceRuntime::g_leaving=WfeSourceRuntime::g_pulsing=false;
}
uint32_t Render(){return Draw(0x11223344,0x55667788);}
}

// Other independently tested runtime components remain inert at this boundary.
namespace WfeSourceFrames {const char* Initialize(){return nullptr;}void Clear(){}}
namespace WfeSourcePatches {const char* Initialize(const WfeSettings&){return nullptr;}void RefreshRenderer(){}}
namespace WfeSourceInput {const char* Initialize(const WfeSettings&){return nullptr;}void Entered(){}void Leaving(){}void Pulse(){}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){return false;}bool Message(HWND,UINT,WPARAM,LPARAM){return false;}}
namespace WfeSourceAutoCast {const char* Initialize(const WfeSettings&){return nullptr;}void Entered(){}void Leaving(){}void GameTick(){}void Pulse(){}void ObserveMessage(HWND,UINT,WPARAM,LPARAM){}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){return false;}bool Message(HWND,UINT,WPARAM,LPARAM){return false;}}
namespace WfeSourceCooldowns {const char* Initialize(const WfeSettings&){return nullptr;}void Leaving(){}void Pulse(){}}
namespace WfeSourceBuffs {const char* Initialize(const WfeSettings&){return nullptr;}void Leaving(){}void Pulse(){}}
namespace WfeSourceHealthText {const char* Initialize(const WfeSettings&){return nullptr;}}
namespace WfeSourceBars {Palette DefaultPalette(){return {};}const char* Initialize(const WfeSettings&,const Palette&){return nullptr;}void Leaving(){}void Pulse(){}}
namespace WfeSourceDamage {const char* Initialize(const WfeSettings&){return nullptr;}void Leaving(){}}
namespace WfeSourceTooltips {Labels DefaultLabels(){return {};}const char* Initialize(const WfeSettings&,const Labels&){return nullptr;}}
namespace WfeSourceGraphics {const char* Initialize(const WfeSettings&){return nullptr;}bool Message(uint32_t,intptr_t){return false;}void Entered(){}void Leaving(){}void Pulse(){++RuntimeFixture::after;}}
namespace WfeSourceCamera {const char* Initialize(const WfeSettings&){return nullptr;}void Entered(){}void Leaving(){}void Pulse(){}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){return false;}bool Message(HWND,UINT,WPARAM,LPARAM){return false;}}
namespace WfeSourceUtilities {const char* Initialize(const WfeSettings&){return nullptr;}void Entered(){}void Leaving(){}void Pulse(){}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){return false;}bool Message(HWND,UINT,WPARAM,LPARAM){return false;}}
namespace WfeSourceFastMenu {const char* Initialize(){return nullptr;}}
namespace WfeSourceWindow {const char* Initialize(const WfeSettings&,const Callbacks&){return nullptr;}}
namespace WfeSourceCursor {void Pulse(){++RuntimeFixture::before;}}
namespace WfeSourceRanges {const char* Initialize(const WfeSettings&){return nullptr;}void Entered(){}void Leaving(){}void Pulse(){}void ObserveMessage(UINT,WPARAM,LPARAM){}}

int main(){
    std::cout<<std::unitbuf;
    using namespace Fixture;using namespace RuntimeFixture;namespace B=WfeSourceInfoBindings;
    int failures=0;auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    auto image=VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);
    if(!image)return 1;g_image={reinterpret_cast<uintptr_t>(image),0xC00000};
    g_thread=GetCurrentThreadId();g_initialized=true;
    Memory::Write(g_image.Address(0x95B050+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x95B050+0xD4),g_image.Address(0xA3BA0));
    Memory::Write(g_image.Address(0x98F1E8+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x98F1E8+0x68),g_image.Address(0xBA100));
    g_api={reinterpret_cast<Flags>(Fixture::Clear),reinterpret_cast<Flags>(Refresh),reinterpret_cast<WfeSourceInterface::Point>(PointCall),reinterpret_cast<Absolute>(AbsoluteCall)};
    g_host={InGame,Ui,GetCurrentThreadId,Visibility};WfeSourceLayoutLifetime::destroyed=Retire;
    check(!WfeSourceAspectRatio::Initialize(),"shared native aspect resolver initializes on the render owner thread");
    WfeSourceRender::g_thread=GetCurrentThreadId();WfeSourceRender::g_before=WfeSourceRuntime::BeforeRender;WfeSourceRender::g_pulse=WfeSourceRuntime::RenderPulse;
    check(WfeSourceRender::Install(reinterpret_cast<uintptr_t>(Draw)),"production renderer installs real Detours on first-party native drawing");
    const auto writes=[] {return clears+pointCalls+refreshes+visibility;};
    for(unsigned p=0;p<6;++p){
        Setup(B::Panel(p));B::PlanSet plan;const bool decoded=B::BuildPlans(g_image,root,B::Panel(p),3,true,true,plan);
        const auto baseline=InfoFixture::Capture(plan),expected=InfoFixture::Expected(plan,baseline);
        uintptr_t stackBefore=0,stackAfter=0;__asm mov stackBefore,esp
        const auto result=Render();__asm mov stackAfter,esp
        check(decoded&&stackBefore==stackAfter&&result==(0x11223344u^0x55667788u^0x12345678u)&&first==0x11223344&&second==0x55667788,
            "actual render hook preserves native registers return value and stack for every selection kind");
        check(decoded&&!plan.targets.empty()&&g_upgradedActive&&InfoFixture::Equal(expected)&&g_layout.count(unsigned(plan.targets.front().binding.object)),
            "actual runtime pulse dispatches all typed selection roles through the upgraded interface");
        check(Memory::Value<float>(Object(54)+0x58)==FloatBits(0x3CA3D70A)&&UpgradePoints(Object(48))[4].present,
            "ordinary command and inventory layout is reached alongside the selected information panel");
        const auto oldWrites=writes();B::fixtureGraphVisits=0;for(unsigned i=0;i<20;++i)Render();
        check(writes()==oldWrites,"stable upgraded render frames preserve existing ownership without repeated native geometry writes");
        if(p!=unsigned(B::Panel::Item))check(B::fixtureGraphVisits<=80,"stable geometry-only production passes validate each complete graph a bounded number of times independent of target count");
        WfeSourceRuntime::Leaving();
        check(InfoFixture::Equal(baseline)&&InfoFixture::FontsRestored()&&g_layout.empty()&&!g_upgradedActive,
            "production map teardown restores selected information geometry fonts and all layout ownership");
        InfoFixture::Cleanup();check(InfoFixture::Balanced(),"production teardown balances every original and acquired information font reference");
    }
    Setup(B::Panel::Item);B::PlanSet rootPlan;B::BuildRootPlan(g_image,root,3,true,true,rootPlan);
    const auto info=rootPlan.root.binding.object;const auto rootBaseline=InfoFixture::Capture(rootPlan);
    Memory::Write(info+0x130+unsigned(B::Panel::Item)*4,uintptr_t{});
    Render();check(InfoFixture::Equal(InfoFixture::Expected(rootPlan,rootBaseline))&&!InfoFixture::fontAcquires,
        "no selection still lays out the live information root without loading fonts or requiring a panel");
    Setup(B::Panel::Item);B::PlanSet item;B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,item);
    const auto itemBaseline=InfoFixture::Capture(item);Memory::Write(InfoFixture::panel+0x94,0u);Render();
    check(!InfoFixture::fontAcquires&&Memory::Value<float>(item.targets[0].binding.object+0x58)==itemBaseline.at(item.targets[0].binding.object).width,
        "a hidden typed panel is skipped while ordinary upgraded controls continue to update");
    Memory::Write(InfoFixture::panel+0x94,1u);Render();check(InfoFixture::fontAcquires==2&&InfoFixture::Equal(InfoFixture::Expected(item,itemBaseline)),
        "a panel becoming visible after the native draw is dispatched in the same production render callback");
    g_settings.InterfaceUpgraded=false;Render();check(!g_upgradedActive&&InfoFixture::FontsRestored()&&g_infoFonts.empty(),
        "disabling only upgraded mode restores item fonts before standard interface policy resumes");
    g_settings.InterfaceModification=false;Render();check(InfoFixture::Equal(itemBaseline)&&g_layout.empty(),
        "disabling the interface master restores the shared original snapshot after mode switching");
    Setup(B::Panel::Item);g_settings.InterfaceUpgraded=false;Render();check(!InfoFixture::fontAcquires&&!g_upgradedActive,
        "the default disabled upgrade flag cannot enter the new font or compressed layout paths");
    Setup(B::Panel::Group);g_settings.InterfaceAutoAspectRatio=true;monitorReads=0;Render();Render();
    check(monitorReads==1&&Memory::Value<float>(Object(54)+0x58)==FloatBits(0x3CA3D70A),
        "automatic native monitor ratio reaches the upgraded runtime and reuses its shared monitor sample");
    Setup(B::Panel::Item);Render();const auto visibleWrites=writes();check(Toggle()&&Hidden(),"upgraded HUD can be hidden using the existing public interface toggle");
    const auto hiddenWrites=writes();Render();check(writes()==hiddenWrites,"hidden HUD render pulses suspend upgraded layouts and font acquisition");
    check(Toggle()&&!Hidden(),"the public HUD toggle restores the upgraded interface");Render();check(writes()>=visibleWrites&&g_upgradedActive,
        "upgraded geometry resumes after the HUD returns");
    for(const int action:{180,181,182,183})for(unsigned phase=0;phase<3;++phase){
        Setup(B::Panel::Group);callback=action;callbackPhase=phase;callbackBody=InfoFixture::grid;
        InfoFixture::runtimeCallback=[](int a,uintptr_t body){
            if(a==180)WfeSourceRuntime::Leaving();
            if(a==181){WfeSourceRuntime::Leaving();WfeSourceRuntime::Entered();}
            if(a==182){g_settings.InterfaceUpgraded=false;}
            if(a==183){WfeSourceLayoutLifetime::Notify(body);Memory::Write(body,uintptr_t{});}
            cancelBoundary=clears+pointCalls+refreshes+visibility;
        };
        Render();check(callback==0&&writes()==cancelBoundary&&!g_infoPass&&!g_upgradeWriting&&!g_upgradeControlling&&!g_pulsing,
            "production native callbacks unwind pass and reentry guards on teardown new maps disable and destruction");
        if(action==182){Render();check(!g_upgradedActive,"callback disabling upgraded mode restores before the next standard render");}
        InfoFixture::runtimeCallback={};InfoFixture::Cleanup();check(InfoFixture::Balanced(),"cancelled production passes retain no font resources or deferred restoration");
    }
    for(const int action:{180,182,184})for(unsigned phase=3;phase<=8;++phase){
        Setup(B::Panel::Item);B::PlanSet set;B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,set);
        const auto saved=InfoFixture::Capture(set);callback=action;callbackPhase=phase;callbackBody=set.targets[0].binding.object;
        InfoFixture::runtimeCallback=[](int a,uintptr_t){
            if(a==180)WfeSourceRuntime::Leaving();
            if(a==182)g_settings.InterfaceUpgraded=false;
            if(a==184)g_settings.InterfaceModification=false;
        };
        Render();check(callback==0&&!g_infoFontCalls&&!g_infoDeferredRestore&&!g_infoPass&&!g_pulsing,
            "actual font lookup acquisition retention release invalidation and refresh can cancel the production upgraded pass");
        Render();WfeSourceRuntime::Leaving();
        check(InfoFixture::Equal(saved)&&InfoFixture::FontsRestored(),"production font cancellation restores both geometry and exact original font references");
        InfoFixture::runtimeCallback={};InfoFixture::Cleanup();check(InfoFixture::Balanced(),"cancelled production font operations release every owned native reference");
    }
    Setup(B::Panel::Item);const auto beforeWorker=writes();std::thread worker([]{Render();});worker.join();
    check(writes()==beforeWorker&&!InfoFixture::fontAcquires,"foreign-thread native rendering forwards drawing without touching game UI ownership");
    const auto initialAfter=after;const auto initialBefore=before;nested=true;Render();
    check(after==initialAfter+1&&before==initialBefore+1,"nested native drawing cannot recursively dispatch source runtime layouts");
    bool cycles=true;for(unsigned i=0;i<128;++i){Setup(B::Panel(i%6));Render();WfeSourceRuntime::Leaving();InfoFixture::Cleanup();cycles=cycles&&g_layout.empty()&&InfoFixture::Balanced();}
    check(cycles,"128 real render and runtime map lifecycles balance all upgraded selection and ordinary layout ownership");
    // M-01: Upgraded HUD + visible Item panel converges to steady state and stays at 0 graph visits across mouse movement.
    {
        Setup(B::Panel::Item);
        ResetPointer();
        Memory::Write(g_image.Address(0x98F364u+0x64),g_image.Address(0xB96B0));
        Memory::Write(g_image.Address(0x98F364u+0x68),g_image.Address(0xBA100));
        for(const auto vt:{0x98F364u,0x95C8A4u,0x95C850u,0x992424u}){Memory::Write(g_image.Address(vt+0x18),g_image.Address(0xBCE40));Memory::Write(g_image.Address(vt+0x1C),g_image.Address(0xBCDF0));}
        const auto tooltip=Memory::Value<uintptr_t>(root+0x1CC);
        Memory::Write(tooltip+0x58,.12f);Memory::Write(tooltip+0x5C,.08f);Memory::Write(tooltip+0x60,1.f);
        g_settings.InterfaceModification=true;g_settings.InterfaceUpgraded=true;
        g_settings.InterfaceTooltip=true;g_settings.InterfaceMouseTooltip=true;
        Render();Render();
        const bool steadyReady=g_steadyValid;
        B::fixtureGraphVisits=0;
        const uint64_t hitsBefore=g_steadyHits,fullBefore=g_fullPasses;
        const unsigned pointsBefore=pointCalls;
        const POINT sweep[]={{125,100},{900,100},{125,500},{900,500}};
        for(unsigned i=0;i<40;++i){pointerPoint=sweep[i&3u];Render();}
        check(steadyReady&&g_steadyValid&&B::fixtureGraphVisits==0&&(g_steadyHits-hitsBefore)==40&&(g_fullPasses-fullBefore)==0&&(pointCalls-pointsBefore)>=39,
            "M-01 upgraded HUD with visible Item panel stays on zero-graph-visit steady fast path across mouse movement");
        WfeSourceRuntime::Leaving();InfoFixture::Cleanup();
    }
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
        DetourDetach(reinterpret_cast<PVOID*>(&WfeSourceRender::g_render),reinterpret_cast<PVOID>(WfeSourceRender::RenderHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR,
        "production renderer fixture detaches its native hook cleanly");
    InfoFixture::Cleanup();WfeSourceRuntime::g_active=false;WfeSourceLayoutLifetime::destroyed=nullptr;
    WfeSourceRender::g_pulse=WfeSourceRender::g_before=nullptr;g_initialized=false;g_image={};VirtualFree(image,0,MEM_RELEASE);
    return failures?1:0;
}

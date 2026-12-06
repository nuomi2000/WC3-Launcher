#include "../../dllloader/dllloader/AssistSourceBuffs.cpp"
#include "AssistSourceFrameFixture.h"
#include <array>
#include <iostream>
#include <limits>

namespace {
using namespace WfeSourceBuffs;
bool inGame=true,aura=false;DWORD now=1000;uintptr_t uiAddress=0,resolvedNode=0;
uintptr_t retireOnLayoutClear=0,retireOnLayoutRefresh=0;
unsigned timerCalls=0;uint32_t type=0x42666572;
int retireQueryAt=0;unsigned typeCalls=0,durationCalls=0;
void RetireQuery(int stage){if(retireQueryAt==stage){retireQueryAt=0;Leaving();}}
bool InGameFixture(){return inGame;}
uintptr_t UiFixture(){return uiAddress;}
DWORD WINAPI TickFixture(){return now;}
uint32_t __fastcall TypeFixture(uintptr_t,uintptr_t){++typeCalls;RetireQuery(2);return type;}
int __fastcall AuraFixture(uintptr_t,uintptr_t){RetireQuery(1);return aura;}
void __fastcall TimerFixture(uintptr_t self,uintptr_t,float* out){++timerCalls;*out=WfeSource::Memory::Value<float>(self+4);RetireQuery(3);}
void __fastcall DurationFixture(uintptr_t self,uintptr_t,float* out){++durationCalls;*out=WfeSource::Memory::Value<float>(self+8);}
uintptr_t __fastcall NodeFixture(uint32_t low,uint32_t high){RetireQuery(4);return low==7&&high==8?resolvedNode:0;}
struct NativePoint {uintptr_t vtable=0,relative=0;uint32_t point=0;float x=0,y=0;};
std::array<std::array<NativePoint,9>,3> nativePoints{};
std::array<uintptr_t,3> layoutFrames{};
unsigned layoutClears=0,layoutPoints=0,layoutRefreshes=0;
size_t LayoutIndex(uintptr_t frame){for(size_t i=0;i<layoutFrames.size();++i)if(layoutFrames[i]==frame)return i;return layoutFrames.size();}
void __fastcall LayoutClearFixture(uintptr_t frame,uintptr_t,uint32_t){
    ++layoutClears;for(uint32_t i=0;i<9;++i)WfeSource::Memory::Write(frame+8+i*4,uintptr_t{0});
    if(retireOnLayoutClear){const auto retired=retireOnLayoutClear;retireOnLayoutClear=0;Layout::DtorHook(retired,0);}
}
void __fastcall LayoutPointFixture(uintptr_t frame,uintptr_t,uint32_t point,uintptr_t relative,uint32_t relativePoint,float x,float y,uint32_t){
    ++layoutPoints;const auto index=LayoutIndex(frame);if(index>=layoutFrames.size()||point>=9)return;
    auto& value=nativePoints[index][point];value={g_image.Address(0x95D470),relative,relativePoint,x,y};
    WfeSource::Memory::Write(frame+8+point*4,reinterpret_cast<uintptr_t>(&value));
}
void __fastcall LayoutAbsoluteFixture(uintptr_t frame,uintptr_t,uint32_t point,float x,float y,uint32_t){
    const auto index=LayoutIndex(frame);if(index>=layoutFrames.size()||point>=9)return;
    auto& value=nativePoints[index][point];value={g_image.Address(0x95D45C),0,0,0,0};
    WfeSource::Memory::Write(reinterpret_cast<uintptr_t>(&value)+4,x);WfeSource::Memory::Write(reinterpret_cast<uintptr_t>(&value)+8,y);
    WfeSource::Memory::Write(frame+8+point*4,reinterpret_cast<uintptr_t>(&value));
}
void __fastcall LayoutRefreshFixture(uintptr_t,uintptr_t,uint32_t){
    ++layoutRefreshes;
    if(retireOnLayoutRefresh){const auto retired=retireOnLayoutRefresh;retireOnLayoutRefresh=0;Layout::DtorHook(retired,0);}
}
unsigned layoutDestroyed=0;
uintptr_t layoutNotification=0,layoutVtableBeforeNotify=0;unsigned layoutNotified=0,layoutDestroyedBeforeNotify=0;
void LayoutNotifyFixture(uintptr_t frame){
    layoutNotification=frame;++layoutNotified;layoutDestroyedBeforeNotify=layoutDestroyed;
    layoutVtableBeforeNotify=WfeSource::Memory::Value<uintptr_t>(frame);
}
__declspec(noinline) void __fastcall LayoutDtorFixture(uintptr_t frame,uintptr_t){
    ++layoutDestroyed;WfeSource::Memory::Write(frame,g_image.Address(0x95CB54));
}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);
    std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
}
int main(){
    using namespace WfeSource;using namespace WfeSourceBuffs;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    const auto options=WfeSettings::Parse(nlohmann::json{{"BuffIndicator",false},{"BuffFade",false},{"BuffUpgradedBar",true},{"BuffTextSize",2.5},{"BuffRefreshMs",5}});
    check(!options.BuffIndicator&&!options.BuffFade&&options.BuffUpgradedBar&&options.BuffTextSize==2.5&&options.BuffRefreshMs==5,
        "native buff settings parse all four original display controls and the 5ms interval");
    check(options.Profile().find("ISUPGRADEDBUFFBAR = yes\r\nSHOWINDICATOR = no\r\nENABLEFADE = no\r\nTEXTSIZE = 2.5\r\n")!=std::string::npos,
        "buff display controls reach the exported legacy profile unchanged");
    for(const auto& input:nlohmann::json::array({{{"BuffTextSize",0.49}},{{"BuffTextSize",4.01}},{{"BuffTextSize","large"}},{{"BuffTextSize",nullptr}},
        {{"BuffIndicator",1}},{{"BuffFade","yes"}},{{"BuffUpgradedBar",nullptr}},{{"BuffRefreshMs",4}},{{"BuffRefreshMs",5.5}}})){
        bool rejected=false;try{WfeSettings::Parse(input);}catch(...){rejected=true;}
        check(rejected,"native buff display controls reject invalid types and bounds");
    }
    check(Initialize(WfeSettings{})!=nullptr&&!g_initialized,"buff backend rejects a missing Game.dll");
    auto invalid=WfeSettings{};invalid.BuffRefreshMs=0;check(Initialize(invalid)!=nullptr&&!g_initialized,"invalid buff refresh intervals are rejected");
    const auto real=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(real&&LoadedGame().Code(0x37350,{0x53,0x56,0x8B,0x35})&&Layout::Signatures(LoadedGame()),
        "buff agent, grid, point, font-string and layout lifecycle instructions match original 1.27a without execution");if(real)FreeLibrary(real);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_initialized=true;g_host={InGameFixture,UiFixture,TickFixture};g_nodeLookup=NodeFixture;
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(TimerFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(DurationFixture));
    Jump(g_image.Address(0x2200),reinterpret_cast<uintptr_t>(TypeFixture));Jump(g_image.Address(0x2300),reinterpret_cast<uintptr_t>(AuraFixture));
    Memory::Write(g_image.Address(0x3000+0x18),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3000+0x10),g_image.Address(0x2100));
    Memory::Write(g_image.Address(0x3100+0x1C),g_image.Address(0x2200));Memory::Write(g_image.Address(0x3100+0x1E8),g_image.Address(0x2300));
    std::array<BYTE,0xA00> ui{},portrait{},info{},grid{},icon{},buff{},node{},fadeModel{},nextFadeModel{};
    std::array<uintptr_t,8> row{};std::array<uintptr_t,4> items{};auto ptr=[](auto& object){return reinterpret_cast<uintptr_t>(object.data());};
    uiAddress=ptr(ui);Memory::Write(ptr(ui)+0x3C4,ptr(portrait));Memory::Write(ptr(portrait)+0x130,ptr(info));Memory::Write(ptr(info)+0x16C,ptr(grid));
    Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(grid)+0x128,1u);Memory::Write(ptr(grid)+0x154,ptr(row));row[1]=1;row[2]=ptr(items);items[0]=ptr(icon);
    Memory::Write(ptr(icon),g_image.Address(0x98F148));Memory::Write(ptr(icon)+0x90,.0165f);Memory::Write(ptr(icon)+0x94,.018f);Memory::Write(ptr(icon)+0x978,ptr(buff));
    Memory::Write(ptr(buff),g_image.Address(0x3100));Memory::Write(ptr(buff)+0x84,g_image.Address(0x3000));Memory::Write(ptr(buff)+0x88,12.0f);Memory::Write(ptr(buff)+0x8C,20.0f);
    Memory::Write(ptr(icon)+0x99C,ptr(fadeModel));Memory::Write(ptr(fadeModel)+0x13C,0u);
    auto snapshot=ReadBuff(ptr(icon));check(snapshot.object==ptr(buff)&&!snapshot.aura&&snapshot.remaining==12&&snapshot.duration==20,
        "normal buff snapshots read remaining and total duration from the native timer ABI");
    aura=true;snapshot=ReadBuff(ptr(icon));check(snapshot.aura&&snapshot.remaining==12,"aura classification uses the original buff virtual method");aura=false;
    Memory::Write(ptr(buff)+0x48,1u);Memory::Write(ptr(buff)+0xAC,5.5f);check(ReadBuff(ptr(icon)).remaining==5.5f,"stacked buffs use the original direct duration field");Memory::Write(ptr(buff)+0x48,0u);
    type=0x42707364;Memory::Write(ptr(buff)+0x114,7u);Memory::Write(ptr(buff)+0x118,8u);resolvedNode=ptr(node);Memory::Write(ptr(node)+0x54,ptr(buff));
    check(Resolve(ptr(buff))==ptr(buff),"wrapped buff classes resolve their tagged backing object");
    Memory::Write(ptr(buff)+0x118,0xFFFFFFFFu);check(!Resolve(ptr(buff)),"invalid object tags cannot resolve a backing buff");Memory::Write(ptr(buff)+0x118,8u);type=0x42666572;
    Memory::Write(ptr(icon)+0x90,0u);check(!ReadBuff(ptr(icon)).object,"hidden/zero-size icons cannot reveal an inactive buff");Memory::Write(ptr(icon)+0x90,.0165f);
    Memory::Write(ptr(buff)+0x88,std::numeric_limits<float>::quiet_NaN());check(!ReadBuff(ptr(icon)).object,"non-finite buff timer values fail closed");Memory::Write(ptr(buff)+0x88,12.0f);
    check(Collect(ptr(ui)).size()==1,"native portrait buff grid resolves the displayed buff icons");Pulse();
    check(g_buffs.size()==1&&WfeSourceFrames::displays.size()==1&&WfeSourceSprites::displays.size()==1,
        "a render pulse creates a duration text and native model indicator for an active buff");
    const auto text=g_buffs[ptr(icon)].text;const auto indicator=g_buffs[ptr(icon)].indicator;
    const auto progress=[&]{return WfeSourceSprites::displays.at(g_buffs.at(ptr(icon)).indicator.generation).remaining;};
    check(WfeSourceFrames::displays[text.generation].text=="12"&&WfeSourceFrames::displays[text.generation].visible&&
        WfeSourceFrames::displays[text.generation].anchor==ptr(icon)&&WfeSourceFrames::displays[text.generation].point==7&&
        WfeSourceFrames::displays[text.generation].y==-.0115f,"duration appears below the corresponding native buff icon");
    check(progress()==.6f&&WfeSourceSprites::Alive(indicator)&&WfeSourceSprites::displays.at(indicator.generation).icon==ptr(icon),
        "progress indicator reflects the remaining fraction of the native total duration");
    check(WfeSourceFrames::displays[text.generation].style.size==.0105f,"standard buff bar retains the original fixed duration text size");
    check(Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==1&&g_buffs[ptr(icon)].fade.owned,
        "buff fade enables the original native icon model field");
    g_settings.BuffUpgradedBar=true;g_settings.BuffTextSize=2.5;now+=100;Pulse();
    check(WfeSourceFrames::displays[text.generation].style.size==.025f,"upgraded buff text converts saved size into original native UI units");
    g_settings.BuffTextSize=.5;now+=100;Pulse();
    check(WfeSourceFrames::displays[text.generation].style.size==.005f,"existing duration frames accept the lower custom text size");
    g_settings.BuffUpgradedBar=false;now+=100;Pulse();
    check(WfeSourceFrames::displays[text.generation].style.size==.0105f,"disabling upgraded text restores standard size while retaining the custom value");
    g_settings.BuffIndicator=false;now+=100;Pulse();
    check(WfeSourceFrames::displays[text.generation].visible&&!WfeSourceSprites::Alive(indicator)&&WfeSourceSprites::displays.empty(),
        "duration text remains visible when only the progress indicator is disabled");
    g_settings.BuffIndicator=true;g_settings.BuffFade=false;now+=100;Pulse();
    check(Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==0,"explicitly disabling buff fade reaches the native model without hiding duration text");
    g_settings.BuffFade=true;now+=100;Pulse();
    Memory::Write(ptr(buff)+0x88,5.0f);Memory::Write(ptr(buff)+0x8C,5.0f);now+=100;Pulse();
    check(progress()==1,
        "an in-place buff refresh from 20 seconds to 5 seconds starts with full progress");
    Memory::Write(ptr(buff)+0x88,2.5f);now+=100;Pulse();
    check(progress()==.5f,
        "a shortened buff counts down against its current native duration");
    Memory::Write(ptr(buff)+0x48,1u);Memory::Write(ptr(buff)+0xAC,10.f);now+=100;Pulse();
    Memory::Write(ptr(buff)+0xAC,5.f);now+=100;Pulse();
    check(progress()==.5f,
        "buffs without a native total retain their estimated duration during countdown");
    Memory::Write(ptr(buff)+0xAC,8.f);now+=100;Pulse();
    check(progress()==1,
        "an in-place timer restart resets an estimated duration without observing an expired frame");
    Memory::Write(ptr(buff)+0x48,0u);Memory::Write(ptr(buff)+0x88,12.f);Memory::Write(ptr(buff)+0x8C,20.f);now+=100;Pulse();
    const auto oldCalls=timerCalls;now+=99;Pulse();check(timerCalls==oldCalls,"saved buff refresh interval throttles native timer queries");
    g_settings.BuffDuration=false;now+=1;Pulse();
    check(!WfeSourceFrames::displays[text.generation].visible&&WfeSourceSprites::Alive(g_buffs.at(ptr(icon)).indicator),
        "ordinary buff progress remains visible when only duration text is disabled");
    aura=true;now+=100;Pulse();check(WfeSourceFrames::displays[text.generation].visible,"aura duration remains independently enabled");
    g_settings.AuraDuration=false;now+=100;Pulse();check(!WfeSourceFrames::displays[text.generation].visible,"disabling aura durations hides aura overlays");
    g_settings.BuffDuration=true;g_settings.AuraDuration=true;aura=false;const auto reuseIndicator=g_buffs.at(ptr(icon)).indicator;const auto createdBeforeExpire=WfeSourceSprites::created;
    Memory::Write(ptr(buff)+0x88,0.0f);now+=100;Pulse();
    check(!WfeSourceFrames::displays[text.generation].visible&&WfeSourceSprites::Alive(reuseIndicator)&&!WfeSourceSprites::displays.at(reuseIndicator.generation).visible,"expired buffs hide both duration text and reusable indicator sprite without destroying the indicator");
    Memory::Write(ptr(buff)+0x88,8.0f);now+=100;Pulse();
    check(WfeSourceFrames::displays[text.generation].visible&&WfeSourceSprites::created==createdBeforeExpire&&
        g_buffs.at(ptr(icon)).indicator.generation==reuseIndicator.generation&&WfeSourceSprites::displays.at(reuseIndicator.generation).visible,
        "R-04 reapplied buffs reuse both existing text frame and indicator sprite without recreating native models");
    row[1]=0;now+=100;Pulse();check(g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),"removed buff icons release both owned overlays");
    check(Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==0,"removing a buff restores only its own native fade write");
    row[1]=1;now+=100;Pulse();g_settings.Buffs=false;Pulse();check(g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),"master buff switch disables all native overlay work");
    g_settings.Buffs=true;now+=100;Pulse();inGame=false;Pulse();check(g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty()&&!g_clock,"map exit releases all buff state");
    inGame=true;now=0xFFFFFFF0;Pulse();const auto wrapCalls=timerCalls;now=0x54;Pulse();check(timerCalls>wrapCalls,"buff refresh survives GetTickCount wraparound");Leaving();
    auto& fadeBuff=g_buffs[ptr(icon)];
    Memory::Write(ptr(fadeModel)+0x13C,0u);ApplyFade(ptr(icon),fadeBuff);
    Memory::Write(ptr(fadeModel)+0x13C,0u);ApplyFade(ptr(icon),fadeBuff);
    check(fadeBuff.fade.blocked&&Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==0,
        "buff fade yields when another owner changes its last native write");
    Destroy(ptr(icon),fadeBuff);g_buffs.clear();
    auto& replaced=g_buffs[ptr(icon)];ApplyFade(ptr(icon),replaced);
    Memory::Write(ptr(icon)+0x99C,ptr(nextFadeModel));Memory::Write(ptr(nextFadeModel)+0x13C,0u);ApplyFade(ptr(icon),replaced);
    check(Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==1&&Memory::Value<uint32_t>(ptr(nextFadeModel)+0x13C)==1,
        "replaced icon models are not restored through stale ownership");
    Destroy(ptr(icon),replaced);g_buffs.clear();
    check(Memory::Value<uint32_t>(ptr(nextFadeModel)+0x13C)==0,"current icon model restores its original fade value on cleanup");
    Memory::Write(ptr(icon)+0x90,0u);auto& hidden=g_buffs[ptr(icon)];ApplyFade(ptr(icon),hidden);
    check(!hidden.fade.owned&&Memory::Value<uint32_t>(ptr(nextFadeModel)+0x13C)==0,"zero-size buff icons do not claim native fade state");
    g_buffs.clear();Memory::Write(ptr(icon)+0x90,.0165f);
    Memory::Write(ptr(nextFadeModel)+0x13C,2u);auto& invalidFade=g_buffs[ptr(icon)];ApplyFade(ptr(icon),invalidFade);
    check(!invalidFade.fade.owned&&Memory::Value<uint32_t>(ptr(nextFadeModel)+0x13C)==2,"unknown native fade values remain untouched");
    g_buffs.clear();Memory::Write(ptr(icon)+0x99C,uintptr_t{1});auto& badModel=g_buffs[ptr(icon)];ApplyFade(ptr(icon),badModel);
    check(!badModel.fade.owned,"unreadable native fade models cannot trigger a write");
    g_buffs.clear();Memory::Write(ptr(icon)+0x99C,ptr(fadeModel));Memory::Write(ptr(fadeModel)+0x13C,1u);
    auto& alreadyEnabled=g_buffs[ptr(icon)];ApplyFade(ptr(icon),alreadyEnabled);
    check(!alreadyEnabled.fade.owned,"already-enabled native fade is accepted without claiming another owner's value");
    Destroy(ptr(icon),alreadyEnabled);g_buffs.clear();
    g_settings.BuffFade=false;auto& explicitlyOff=g_buffs[ptr(icon)];ApplyFade(ptr(icon),explicitlyOff);
    check(explicitlyOff.fade.owned&&Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==0,"disabled fade temporarily owns the native enabled value");
    Destroy(ptr(icon),explicitlyOff);g_buffs.clear();
    check(Memory::Value<uint32_t>(ptr(fadeModel)+0x13C)==1,"disabled fade restores a previously-enabled native value");
    g_settings.BuffDuration=false;g_settings.AuraDuration=false;g_settings.BuffIndicator=false;g_settings.BuffFade=true;g_clock=false;now+=100;Pulse();
    check(WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),"disabled duration and indicator controls create no overlay frames");
    Leaving();g_settings.BuffDuration=true;g_settings.AuraDuration=true;g_settings.BuffIndicator=true;g_settings.BuffRefreshMs=5;g_clock=false;now+=100;Pulse();
    const auto fastCalls=timerCalls;now+=4;Pulse();check(timerCalls==fastCalls,"5ms refresh does not query native timers early");
    now+=1;Pulse();check(timerCalls>fastCalls,"5ms refresh queries native timers at the original minimum interval");Leaving();
    WfeSourceSprites::failCreate=true;g_clock=false;now+=100;Pulse();
    const auto failedAttempt=WfeSourceSprites::attempts;const auto failedText=g_buffs.at(ptr(icon)).text;
    check(WfeSourceFrames::displays.at(failedText.generation).visible&&WfeSourceSprites::displays.empty(),
        "a native model failure leaves independent duration text working without substituting a text progress bar");
    now+=995;Pulse();check(WfeSourceSprites::attempts==failedAttempt,"failed model preparation does not repeat on every 5ms refresh");
    WfeSourceSprites::failCreate=false;now+=5;Pulse();
    check(WfeSourceSprites::Alive(g_buffs.at(ptr(icon)).indicator)&&WfeSourceSprites::attempts==failedAttempt+1,
        "transient model preparation retries after one second and restores the original indicator route");
    Leaving();
    Memory::Write(ptr(grid)+0x124,0xFFFFFFFFu);check(Collect(ptr(ui)).empty(),"corrupt buff grid dimensions cannot trigger unbounded traversal");
    bool abi=true;for(unsigned i=0;i<1000;++i)abi=abi&&ReadBuff(ptr(icon)).remaining==8.0f;
    check(abi,"1000 buff timer/virtual calls preserve native stack and outputs");
    // Exercise the production pulse and native CLayoutFrame point structures.
    // Native points are recreated by these first-party ABI fixtures; they are
    // never byte-copied back after the native clear operation frees them.
    Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(grid)+0x128,1u);
    Memory::Write(ptr(grid),g_image.Address(0x98F1E8));Memory::Write(ptr(grid)+4,9u);
    Memory::Write(ptr(ui),g_image.Address(0x98C3EC));Memory::Write(ptr(ui)+0xB4,g_image.Address(0x98C4D4));
    std::array<BYTE,0xC4> label{};Memory::Write(ptr(label),g_image.Address(0x95CE00));Memory::Write(ptr(label)+4,9u);
    Memory::Write(ptr(grid)+0x15C,ptr(label));Memory::Write(ptr(icon)+4,9u);
    layoutFrames={ptr(grid),ptr(label),ptr(icon)};
    LayoutPointFixture(ptr(grid),0,8,ptr(ui)+0xB4,8,-.27f,.008f,0);
    LayoutPointFixture(ptr(label),0,5,ptr(grid),3,-.01f,0,0);
    LayoutAbsoluteFixture(ptr(grid),0,2,.4f,.3f,0);
    Memory::Write(ptr(grid)+0x58,.12f);Memory::Write(ptr(grid)+0x5C,.015f);
    Memory::Write(ptr(icon)+0x58,.015f);Memory::Write(ptr(icon)+0x5C,.015f);
    Layout::g_api={reinterpret_cast<Layout::Flags>(LayoutClearFixture),reinterpret_cast<Layout::Point>(LayoutPointFixture),
        reinterpret_cast<Layout::Absolute>(LayoutAbsoluteFixture),reinterpret_cast<Layout::Flags>(LayoutRefreshFixture)};
    Layout::g_thread=GetCurrentThreadId();g_settings.BuffUpgradedBar=true;g_clock=false;now+=100;Pulse();
    check(Layout::Install(reinterpret_cast<uintptr_t>(LayoutDtorFixture)),"first-party layout destructor fixture installs the actual native lifecycle hook");
    WfeSourceLayoutLifetime::destroyed=LayoutNotifyFixture;
    check(std::fabs(Memory::Value<float>(ptr(grid)+0x58)-.0182725f*1.1f)<1e-7f&&
        std::fabs(Memory::Value<float>(ptr(grid)+0x5C)-.0165f*1.25f)<1e-7f&&
        nativePoints[0][8].relative==ptr(ui)+0xB4&&std::fabs(nativePoints[0][8].x-(.0182725f-.435f))<1e-7f&&
        std::fabs(nativePoints[0][8].y-(.008f+.0165f+.13f))<1e-7f&&Memory::Value<uintptr_t>(ptr(grid)+8+2*4)==0,
        "upgraded buff bar relocates and expands the actual native grid using original 1.27a layout values");
    check(nativePoints[1][5].relative==ptr(grid)&&nativePoints[1][5].x==-1&&
        Memory::Value<float>(ptr(icon)+0x58)==.0182725f&&Memory::Value<float>(ptr(icon)+0x5C)==.0165f,
        "upgraded layout hides the native status label and sizes each native buff icon for duration text");
    const auto stablePoints=layoutPoints,stableClears=layoutClears;now+=100;Pulse();
    check(layoutPoints==stablePoints&&layoutClears==stableClears,"unchanged upgraded buff layout does not churn native anchor allocations each refresh");
    g_settings.BuffDuration=false;now+=100;Pulse();
    check(std::fabs(Memory::Value<float>(ptr(grid)+0x58)-.0182725f*1.05f)<1e-7f&&
        Memory::Value<float>(ptr(grid)+0x5C)==.0165f&&std::fabs(nativePoints[0][8].y-(.0165f+.13f))<1e-7f,
        "duration toggle updates upgraded grid spacing independently of native model indicators");
    g_settings.BuffUpgradedBar=false;now+=100;Pulse();
    check(Memory::Value<float>(ptr(grid)+0x58)==.12f&&Memory::Value<float>(ptr(grid)+0x5C)==.015f&&
        nativePoints[0][8].x==-.27f&&nativePoints[0][8].y==.008f&&Memory::Value<uintptr_t>(ptr(grid)+8+2*4)!=0&&
        Memory::Value<float>(reinterpret_cast<uintptr_t>(&nativePoints[0][2])+4)==.4f&&
        nativePoints[1][5].x==-.01f&&Memory::Value<float>(ptr(icon)+0x58)==.015f,
        "disabling upgraded layout reconstructs original relative and absolute anchors and restores grid label and icon sizes");
    Leaving();
    g_settings.BuffUpgradedBar=true;g_settings.BuffDuration=true;g_clock=false;now+=100;Pulse();
    nativePoints[0][8].x=.2f;Memory::Write(ptr(grid)+0x58,.42f);now+=100;Pulse();
    check(nativePoints[0][8].x==.2f&&Memory::Value<float>(ptr(grid)+0x58)==.42f&&Layout::g_bar.blocked,
        "competing plugin anchor and width edits yield grid ownership without being overwritten");
    const auto competingPoints=layoutPoints;now+=100;Pulse();
    check(layoutPoints==competingPoints&&nativePoints[0][8].x==.2f,"later pulses cannot reacquire a grid yielded to another plugin");
    Leaving();check(nativePoints[0][8].x==.2f&&Memory::Value<float>(ptr(grid)+0x58)==.42f,
        "map exit preserves another plugin's later anchor and width edits");
    g_clock=false;now+=100;Pulse();
    check(Layout::g_grid==ptr(grid)&&Layout::g_bar.pointsOwned,"a fresh map captures the current native layout as its own restoration baseline");
    LayoutDtorFixture(ptr(grid),0);
    check(layoutNotified==1&&layoutNotification==ptr(grid)&&layoutDestroyedBeforeNotify==0&&layoutVtableBeforeNotify==g_image.Address(0x98F1E8),
        "shared layout lifecycle dispatcher notifies interface ownership before the actual native destructor changes frame identity");
    check(layoutDestroyed==1&&!Layout::g_grid&&Layout::g_icons.empty()&&!Layout::g_bar.frame,
        "actual native destructor routing retires all layout snapshots before grid address reuse");
    const auto destroyedPoints=layoutPoints;Leaving();
    check(layoutPoints==destroyedPoints,"leaving after native grid destruction cannot restore stale point references");
    Memory::Write(ptr(grid),g_image.Address(0x98F1E8));
    LayoutClearFixture(ptr(grid),0,0);LayoutPointFixture(ptr(grid),0,8,ptr(ui)+0xB4,8,-.27f,.008f,0);
    g_settings.BuffUpgradedBar=false;g_clock=false;now+=100;
    const auto defaultPoints=layoutPoints;Pulse();
    check(layoutPoints==defaultPoints&&!Layout::g_grid,"default disabled upgraded-bar switch leaves all native anchors untouched");
    g_settings.BuffUpgradedBar=true;g_clock=false;now+=100;Pulse();
    Memory::Write(ptr(grid)+0x124,2u);Memory::Write(ptr(grid)+0x128,4u);now+=100;Pulse();
    check(std::fabs(nativePoints[0][8].x-(4*.0182725f-.435f))<1e-7f&&
        std::fabs(nativePoints[0][8].y-(.008f+2*.0165f+.13f))<1e-7f,
        "native grid row and column changes update upgraded position without recapturing its original baseline");
    const auto ownerPoints=layoutPoints;Layout::g_thread=GetCurrentThreadId()+1;
    g_settings.BuffUpgradedBar=false;Layout::Pulse(ptr(ui),Collect(ptr(ui)));
    check(layoutPoints==ownerPoints&&Layout::g_grid==ptr(grid),"foreign threads cannot modify or discard owned native layout state");
    Layout::g_thread=GetCurrentThreadId();g_settings.BuffUpgradedBar=true;
    items[0]=0;g_clock=false;now+=100;Pulse();g_settings.Buffs=false;now+=100;Pulse();
    check(!Layout::g_grid&&Layout::g_icons.empty()&&nativePoints[0][8].x==-.27f,
        "disabling the buff master switch restores upgraded layout even when no timed buff overlays exist");
    g_settings.Buffs=true;Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(grid)+0x128,1u);items[0]=ptr(icon);
    std::array<BYTE,0x60> oldParent{};Memory::Write(ptr(oldParent),g_image.Address(0x98C4D4));
    LayoutClearFixture(ptr(grid),0,0);LayoutPointFixture(ptr(grid),0,8,ptr(oldParent),8,.1f,.2f,0);
    g_clock=false;now+=100;Pulse();LayoutDtorFixture(ptr(oldParent),0);
    // A replacement of the same native class at the same address must not
    // resurrect the old parent's anchor when the display is later disabled.
    Memory::Write(ptr(oldParent),g_image.Address(0x98C4D4));
    const auto invalidParentPoints=layoutPoints;Leaving();
    check(layoutPoints==invalidParentPoints+1&&nativePoints[0][8].relative==ptr(ui)+0xB4,
        "restoration cannot recreate anchors targeting a retired original frame even after same-class address reuse");
    bool layoutAbi=true;
    for(unsigned cycle=0;cycle<128;++cycle){
        g_settings.BuffUpgradedBar=true;g_clock=false;now+=100;Pulse();
        layoutAbi=layoutAbi&&Layout::g_grid==ptr(grid)&&nativePoints[0][8].relative==ptr(ui)+0xB4;
        Leaving();layoutAbi=layoutAbi&&!Layout::g_grid&&Layout::g_icons.empty();
    }
    check(layoutAbi,"128 upgraded layout apply and restore cycles preserve native point and refresh ABI outputs");
    g_settings=WfeSettings{};g_settings.BuffUpgradedBar=true;g_clock=false;now+=100;
    const auto pointsBeforeRetirement=layoutPoints;retireOnLayoutClear=ptr(grid);Pulse();
    check(!Layout::g_grid&&!Layout::g_bar.frame&&Layout::g_icons.empty()&&layoutPoints==pointsBeforeRetirement&&
        g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),
        "native grid retirement during anchor clearing cancels all later point writes and layout registrations");Leaving();
    Memory::Write(ptr(grid),g_image.Address(0x98F1E8));
    LayoutClearFixture(ptr(grid),0,0);LayoutPointFixture(ptr(grid),0,8,ptr(ui)+0xB4,8,-.27f,.008f,0);
    Memory::Write(ptr(icon)+0x58,.015f);Memory::Write(ptr(icon)+0x5C,.015f);
    now+=100;Pulse();retireOnLayoutRefresh=ptr(icon);Leaving();
    check(Layout::g_icons.empty()&&!Layout::g_grid&&nativePoints[0][8].x==-.27f&&
        Memory::Value<uintptr_t>(ptr(icon))==g_image.Address(0x95CB54),
        "icon retirement during native restoration retains iterator safety while restoring the other live layout frames");
    Memory::Write(ptr(icon),g_image.Address(0x98F148));
    now+=100;retireOnLayoutRefresh=ptr(icon);const auto beforeRetiredIconQueries=timerCalls;Pulse();
    check(timerCalls==beforeRetiredIconQueries&&g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),
        "icon retirement during native layout refresh cancels discovery before querying or attaching to its old object");
    Leaving();Memory::Write(ptr(icon),g_image.Address(0x98F148));
    g_settings=WfeSettings{};g_settings.BuffUpgradedBar=false;
    for(const auto step:{0,1,2,3}){
        Leaving();WfeSourceFrames::Clear();now+=100;
        if(step==0)WfeSourceFrames::callbacks.create=[](){Leaving();};
        if(step==1)WfeSourceFrames::callbacks.point=[](){Leaving();};
        if(step==2)WfeSourceFrames::callbacks.text=[](){Leaving();};
        if(step==3)WfeSourceFrames::callbacks.show=[](){Leaving();};
        Pulse();
        check(g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),
            "buff callbacks leaving the map cannot access retired records or leave new text and indicators behind");
        WfeSourceFrames::callbacks={};Leaving();WfeSourceFrames::Clear();
    }
    for(const auto step:{0,1}){
        Leaving();now+=100;
        if(step==0)WfeSourceSprites::callbacks.create=[](){Leaving();};
        else WfeSourceSprites::callbacks.progress=[](){Leaving();};
        Pulse();
        check(g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty(),
            "buff model callbacks cancel the remaining pulse and destroy unpublished indicators");
        WfeSourceSprites::callbacks={};Leaving();
    }
    now+=100;Pulse();const auto beforeCleanup=WfeSourceFrames::created;
    WfeSourceFrames::callbacks.destroy=[](){now+=100;Pulse();Leaving();};Leaving();
    check(g_buffs.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::displays.empty()&&WfeSourceFrames::created==beforeCleanup,
        "buff cleanup callbacks cannot recursively repopulate the overlay collection");
    for(int stage=1;stage<=4;++stage){
        type=stage==4?0x42707364:0x42666572;retireQueryAt=stage;
        const auto beforeType=typeCalls,beforeTimer=timerCalls,beforeDuration=durationCalls;
        check(!ReadBuff(ptr(icon)).object&&durationCalls==beforeDuration&&
            (stage==3||timerCalls==beforeTimer)&&(stage!=1||typeCalls==beforeType)&&
            (stage!=4||typeCalls==beforeType+1),
            "buff native queries stop before subsequent class, node and duration calls after synchronous map retirement");
    }
    type=0x42666572;
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
        DetourDetach(reinterpret_cast<PVOID*>(&Layout::g_destructor),reinterpret_cast<PVOID>(Layout::DtorHook))==NO_ERROR&&
        DetourTransactionCommit()==NO_ERROR,"native layout destructor fixture detaches cleanly");
    WfeSourceLayoutLifetime::destroyed=nullptr;VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

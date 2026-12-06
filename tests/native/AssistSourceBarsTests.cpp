#include <Windows.h>
static unsigned memoryQueries=0;
SIZE_T WINAPI CountedVirtualQuery(LPCVOID address,PMEMORY_BASIC_INFORMATION info,SIZE_T size){++memoryQueries;return VirtualQuery(address,info,size);}
#define VirtualQuery CountedVirtualQuery
#include "../../dllloader/dllloader/AssistSourceBars.cpp"
#undef VirtualQuery
#include <chrono>
#include "AssistSourceFrameFixture.h"
#include <array>
#include <iostream>
#include <limits>

namespace {
using namespace WfeSourceBars;using namespace WfeSource;
DWORD thread=17,tick=1000;bool inGame=true,failAlloc=false,failCtor=false;
unsigned allocations=0,destructions=0,updates=0,healthUpdates=0,layouts=0,colors=0,showCalls=0,hideCalls=0;
unsigned pointCalls=0,stalePoints=0,unitNodeLookups=0,allianceNodeLookups=0;uintptr_t testHealth=0;
bool destroyManaOnLayout=false,recreateManaOnUpdate=false,replacedSameAddress=false,leaveOnManaUpdate=false;
bool reenterManaUpdate=false,replaceHealthOnHide=false,replaceHealthOnShow=false;
bool leaveOnHealthUpdate=false,replaceHealthOnUpdate=false,hideHealthOnManaShow=false;
bool leaveOnAllocation=false,leaveOnManaDestroy=false,retrackOnManaDestroy=false,reenterCreationOnAllocate=false;
unsigned constructors=0;uintptr_t testUnit=0;std::shared_ptr<Record> callbackRecord;
uintptr_t unitNode=0,manaNode=0,allianceNode=0,seenSelf=0,seenUnit=0;uint32_t seenLayer=0;float seenX=0,seenY=0;
std::array<std::array<BYTE,0x200>,8> pool{},sprites{},points{};std::array<bool,8> used{};
int ownerSlot=0,replay=0;
int __cdecl ReplayFixture(){return replay;}
DWORD WINAPI ThreadFixture(){return thread;}DWORD WINAPI TickFixture(){return tick;}bool InGameFixture(){return inGame;}
uintptr_t __fastcall NodeFixture(uint32_t low,uint32_t high){if(low==1&&high==2){++unitNodeLookups;return unitNode;}if(low==3&&high==4)return manaNode;if(low==5&&high==6){++allianceNodeLookups;return allianceNode;}return 0;}
uint32_t __fastcall ClassFixture(uintptr_t,uintptr_t){return 0x2B773375;}int __fastcall OwnerFixture(uintptr_t,uintptr_t){return ownerSlot;}
void __fastcall DirtyFixture(uintptr_t,uintptr_t){}
uintptr_t __stdcall AllocateFixture(size_t bytes,const char*,uint32_t,uint32_t){
    ++allocations;if(failAlloc||bytes!=0x158)return 0;for(size_t i=0;i<pool.size();++i)if(!used[i]){used[i]=true;pool[i].fill(0);
        if(leaveOnAllocation){leaveOnAllocation=false;Leaving();}
        if(reenterCreationOnAllocate){reenterCreationOnAllocate=false;CreateMana(g_records[testHealth]);}
        return reinterpret_cast<uintptr_t>(pool[i].data());}return 0;
}
void __stdcall FreeFixture(uintptr_t self,const char*,uint32_t,uint32_t){for(size_t i=0;i<pool.size();++i)if(self==reinterpret_cast<uintptr_t>(pool[i].data()))used[i]=false;}
uintptr_t __fastcall ConstructFixture(uintptr_t self,uintptr_t,uintptr_t parent,uintptr_t unit,uint32_t type){
    ++constructors;
    if(failCtor||parent||type)return 0;Memory::Write(self,g_image.Address(0x98F52C));Memory::Write(self+0x154,unit);Memory::Write(self+0x90,1u);Memory::Write(self+0x94,1u);
    for(size_t i=0;i<pool.size();++i)if(self==reinterpret_cast<uintptr_t>(pool[i].data())){
        const auto sprite=reinterpret_cast<uintptr_t>(sprites[i].data());Memory::Write(sprite,g_image.Address(0x3000));
        Memory::Write(self+0x134,sprite);Memory::Write(self+0xC,reinterpret_cast<uintptr_t>(points[i].data()));Memory::Write(sprite+0x68,RawColor(0xFF0000FF));
    }
    return self;
}
__declspec(noinline) uintptr_t __fastcall DestroyFixture(uintptr_t self,uintptr_t,uint32_t flags){
    if(self!=testHealth&&leaveOnManaDestroy){leaveOnManaDestroy=false;Leaving();}
    if(self!=testHealth&&retrackOnManaDestroy){retrackOnManaDestroy=false;callbackRecord=Track(testHealth,testUnit);CreateMana(callbackRecord);}
    ++destructions;if(flags&1){FreeFixture(self,nullptr,0,0);Memory::Write(self,uintptr_t{0});}return self;
}
__declspec(noinline) void __fastcall UpdateFixture(uintptr_t self,uintptr_t,uintptr_t unit){
    ++updates;seenSelf=self;seenUnit=unit;Memory::Write(self+0x154,unit);if(Health(unit)==self)++healthUpdates;
    if(self==testHealth&&leaveOnHealthUpdate){leaveOnHealthUpdate=false;Leaving();}
    if(self==testHealth&&replaceHealthOnUpdate){replaceHealthOnUpdate=false;auto item=g_records[self];Retire(item,false);Memory::Write(self+0x5C,.015f);Memory::Write(self+0x94,0u);auto next=Track(self,unit);CreateMana(next);Memory::Write(next->mana+0x94,0u);}
    if(self!=testHealth&&recreateManaOnUpdate){recreateManaOnUpdate=false;auto item=g_records[testHealth];DestroyHook(self,0,1);CreateMana(item);replacedSameAddress=item->mana==self;}
    if(self!=testHealth&&leaveOnManaUpdate){leaveOnManaUpdate=false;Leaving();}
    if(self!=testHealth&&reenterManaUpdate){reenterManaUpdate=false;Refresh(g_records[testHealth]);}
}
__declspec(noinline) void __fastcall HideFixture(uintptr_t self,uintptr_t){
    ++hideCalls;
    Memory::Write(self+0x94,0u);
    if(self==testHealth&&replaceHealthOnHide){replaceHealthOnHide=false;auto item=g_records[self];const auto unit=item->unit;Retire(item,false);Memory::Write(self+0x94,1u);CreateMana(Track(self,unit));}
}
__declspec(noinline) void __fastcall ShowFixture(uintptr_t self,uintptr_t){
    ++showCalls;
    Memory::Write(self+0x94,1u);
    if(self==testHealth&&replaceHealthOnShow){replaceHealthOnShow=false;auto item=g_records[self];const auto unit=item->unit;Retire(item,false);Memory::Write(self+0x94,0u);auto next=Track(self,unit);CreateMana(next);Memory::Write(next->mana+0x94,0u);}
    if(self!=testHealth&&hideHealthOnManaShow){hideHealthOnManaShow=false;HideHook(testHealth,0);}
}
void __fastcall LayoutFixture(uintptr_t self,uintptr_t,uint32_t){++layouts;if(destroyManaOnLayout&&self!=testHealth){destroyManaOnLayout=false;DestroyHook(self,0,1);}}
void __fastcall LayerFixture(uintptr_t self,uintptr_t,uint32_t value){seenLayer=value;Memory::Write(self+0x84,value);}
void __fastcall ColorFixture(uintptr_t self,uintptr_t,const uint32_t* value){++colors;Memory::Write(self+0x68,RawColor(*value));}
void __fastcall PointFixture(uintptr_t self,uintptr_t,uint32_t point,float x,float y,uint32_t update){++pointCalls;if(!Identity(self))++stalePoints;seenX=x;seenY=y;if(point!=1||update!=1)std::abort();seenSelf=self;}
void __fastcall CurrentFixture(uintptr_t,uintptr_t,float* out){*out=25;}
int __fastcall LevelFixture(uintptr_t,uintptr_t){return 7;}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
}
int main(){
    using namespace WfeSourceBars;using namespace WfeSource;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_installed,"overhead bars reject a missing Game.dll");
    auto invalid=WfeSettings{};invalid.ManaBarColor="invalid";check(Initialize(invalid)!=nullptr&&!g_installed,"invalid bar colors cannot install native hooks");
    const auto real=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(real&&Signatures(LoadedGame()),"stat-bar constructors, virtual methods, colors and unit bindings match 1.27a without execution");if(real)FreeLibrary(real);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_palette=DefaultPalette();g_thread=17;g_threadId=ThreadFixture;g_tick=TickFixture;g_inGame=InGameFixture;
    g_api={AllocateFixture,FreeFixture,reinterpret_cast<Construct>(ConstructFixture),reinterpret_cast<Destroy>(DestroyFixture),reinterpret_cast<Update>(UpdateFixture),
        reinterpret_cast<Unary>(HideFixture),reinterpret_cast<Unary>(ShowFixture),reinterpret_cast<Flags>(LayoutFixture),reinterpret_cast<Flags>(LayerFixture),
        reinterpret_cast<Color>(ColorFixture),reinterpret_cast<Absolute>(PointFixture),reinterpret_cast<Current>(CurrentFixture),NodeFixture,reinterpret_cast<Level>(LevelFixture),ReplayFixture};
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(ClassFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(OwnerFixture));Jump(g_image.Address(0x2200),reinterpret_cast<uintptr_t>(DirtyFixture));
    Memory::Write(g_image.Address(0x3000+0x1C),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3000+0xEC),g_image.Address(0x2100));Memory::Write(g_image.Address(0x3000+0x24),g_image.Address(0x2200));
    std::array<BYTE,0x300> unit{},health{},unitUi{},healthPoint{},sprite{},war3{},player{},ui{};std::array<BYTE,0x100> node{},mana{};
    auto ptr=[](auto& value){return reinterpret_cast<uintptr_t>(value.data());};const auto u=ptr(unit),h=ptr(health),s=ptr(sprite);
    unitNode=ptr(node);manaNode=ptr(mana);Memory::Write(unitNode+0xC,0x2B61676Cu);Memory::Write(manaNode+0x84,50.f);
    Memory::Write(u,g_image.Address(0x3000));Memory::Write(u+0xC,1u);Memory::Write(u+0x10,2u);Memory::Write(u+0xC0,3u);Memory::Write(u+0xC4,4u);Memory::Write(u+0x30,0x48626C6Du);
    Memory::Write(u+0x50,ptr(unitUi));Memory::Write(ptr(unitUi)+0xC,h);Memory::Write(h,g_image.Address(0x98F52C));Memory::Write(h+0x154,u);
    Memory::Write(h+0xC,ptr(healthPoint));Memory::Write(ptr(healthPoint)+4,.5f);Memory::Write(ptr(healthPoint)+8,.4f);Memory::Write(h+0x58,.08f);Memory::Write(h+0x5C,.008f);
    Memory::Write(h+0x90,1u);Memory::Write(h+0x94,1u);Memory::Write(h+0x84,3u);Memory::Write(h+0x134,s);Memory::Write(s,g_image.Address(0x3000));Memory::Write(s+0x68,RawColor(0xFF44AA55));
    Memory::Write(g_image.Address(0xBE4238),ptr(war3));Memory::Write(ptr(war3)+0x58,ptr(player));Memory::Write(ptr(player)+0x264,1u);
    Memory::Write(g_image.Address(0xBE6350),ptr(ui));Memory::Write(ptr(ui),g_image.Address(0x98C3EC));
    std::array<uintptr_t,1> list{u};Memory::Write(g_image.Address(0xBE6554),1u);Memory::Write(g_image.Address(0xBE6558),reinterpret_cast<uintptr_t>(list.data()));
    UpdateHook(h,0,u);auto record=g_records[h];
    check(healthUpdates==1&&record&&Identity(record->mana)&&seenUnit==u&&seenLayer==3&&Memory::Value<float>(h+0x5C)==.004f,
        "native health update runs first and creates a separate native mana bar without replacing the unit's original bar pointer");
    check(Health(u)==h&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF0000FF),"health color follows the player's configured color while preserving the native bar ownership");
    check(Memory::Value<float>(record->mana+0x58)==.08f&&Memory::Value<float>(record->mana+0x5C)==.004f&&seenX==.5f&&std::fabs(seenY-.394f)<.00001f,
        "mana bar copies native width and follows its world-space projection with a separate vertical offset");
    check(WfeSourceFrames::displays[record->level.generation].text=="7"&&WfeSourceFrames::displays[record->level.generation].visible,
        "extended hero bars display the native hero level using an owned frame");
    const auto idleLayouts=layouts,idleColors=colors,idleUpdates=updates,idlePoints=pointCalls,idleShows=showCalls,idleQueries=memoryQueries,idleUnitLookups=unitNodeLookups;const auto stableStart=std::chrono::steady_clock::now();
    for(int i=0;i<1000;++i)Refresh(record);
    const auto stableTime=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-stableStart).count();
    std::cout<<"PERF stable_bars samples=1000 layout_calls="<<layouts-idleLayouts<<" color_calls="<<colors-idleColors<<" native_updates="<<updates-idleUpdates<<" microseconds="<<stableTime<<'\n';
    check(layouts==idleLayouts&&updates==idleUpdates+1000,"unchanged mana dimensions skip native relayout while keeping every native value update");
    check(colors==idleColors,"unchanged health colors avoid redundant native vertex-color setters");
    check(pointCalls==idlePoints&&showCalls==idleShows&&memoryQueries==idleQueries+1000,"unchanged bar coordinates and already-visible mana bars skip redundant native show/point calls and source-side VirtualQuery syscalls");
    check(unitNodeLookups==idleUnitLookups+1000,"R-04 Refresh validates unit identity once per pass instead of re-querying unit nodes after every non-destructive callback");
    {
        std::array<BYTE,0x100> genericFrame{};
        const auto gf=ptr(genericFrame);
        Memory::Write(gf,g_image.Address(0x3000));
        const auto showsBefore=showCalls,hidesBefore=hideCalls,updatesBefore=updates;
        ShowHook(gf,0);HideHook(gf,0);
        check(showCalls==showsBefore+1&&hideCalls==hidesBefore+1&&updates==updatesBefore,"non-statbar CSimpleFrame Show/Hide calls fast-pass without bar tracking overhead");
    }
    Memory::Write(ptr(healthPoint)+4,.6f);Memory::Write(ptr(healthPoint)+8,.3f);
    const auto beforeShowSyncUpdates=updates,beforeShowSyncPoints=pointCalls;ShowHook(h,0);
    check(updates==beforeShowSyncUpdates&&pointCalls==beforeShowSyncPoints+1&&seenX==.6f&&std::fabs(seenY-.294f)<.00001f,"per-frame ShowHook on an already-visible bar syncs updated coordinates without repeating a full Refresh");
    Memory::Write(ptr(healthPoint)+4,.5f);Memory::Write(ptr(healthPoint)+8,.4f);ShowHook(h,0);
    Memory::Write(record->mana+0x58,.06f);const auto changedLayout=layouts;Refresh(record);
    check(layouts==changedLayout+1&&Memory::Value<float>(record->mana+0x58)==.08f,"native mana dimension changes remain visible to the change-only layout update");
    Memory::Write(s+0x68,RawColor(0xFF123456));const auto changedColor=colors;Refresh(record);
    check(colors==changedColor+1&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF0000FF),"actual native color changes are reapplied instead of trusting a stale cached value");
    std::array<BYTE,0x300> ally{},enemy{},aggressive{},passive{},context{},alliance{};
    allianceNode=ptr(alliance);Memory::Write(ptr(context)+0x40,5u);Memory::Write(ptr(context)+0x44,6u);
    Memory::Write(ptr(player)+0x38,ptr(context));Memory::Write(allianceNode+0x78,2u);
    Memory::Write(ptr(war3)+0x5C,ptr(ally));Memory::Write(ptr(war3)+0x60,ptr(enemy));
    Memory::Write(ptr(war3)+0x58+12*4,ptr(aggressive));Memory::Write(ptr(war3)+0x58+15*4,ptr(passive));
    Memory::Write(ptr(ally)+0x30,uint8_t{1});Memory::Write(ptr(enemy)+0x30,uint8_t{2});
    Memory::Write(ptr(aggressive)+0x30,uint8_t{12});Memory::Write(ptr(passive)+0x30,uint8_t{15});
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"HealthBarHeight":0.012,"ManaBarHeight":0.006,"HealthBarPlayerColors":false,"OwnHealthBarColor":"FF112233","AllyHealthBarColor":"FF223344","EnemyHealthBarColor":"FF334455","AggressiveHealthBarColor":"FF445566","PassiveHealthBarColor":"FF556677"})"));
    Refresh(record);
    check(Memory::Value<float>(h+0x5C)==.012f&&Memory::Value<float>(record->mana+0x5C)==.006f&&std::fabs(seenY-.386f)<.00001f,
        "saved health and mana heights reach native bars and mana spacing follows the new health height");
    check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF112233),"own faction color reaches the actual native sprite");
    ownerSlot=1;Refresh(record);check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF223344),"allied faction color uses the native alliance mask");
    {
        const auto allianceBefore=allianceNodeLookups;
        for(int i=0;i<10;++i)Refresh(record);
        Memory::Write(allianceNode+0x78,0u);Refresh(record);
        const bool bitFlipped=Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF334455);
        Memory::Write(allianceNode+0x78,2u);Refresh(record);
        check(allianceNodeLookups==allianceBefore&&bitFlipped&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF223344),
            "R-04 HealthColor caches alliance node lookup per local context while reading live alliance bitmask changes immediately");
    }
    ownerSlot=2;Refresh(record);check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF334455),"enemy faction color remains distinct from shared visibility");
    ownerSlot=12;Refresh(record);check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF445566),"1.27a neutral aggressive owner is player slot twelve");
    ownerSlot=15;Refresh(record);check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF556677),"1.27a neutral passive owner is player slot fifteen");
    replay=1;Memory::Write(ptr(war3)+0x2A,uint16_t{1});ownerSlot=1;Refresh(record);
    check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF112233),"replay faction colors follow the selected viewpoint instead of the original local player");
    Memory::Write(ptr(ally)+0x38,ptr(context));Memory::Write(allianceNode+0x78,1u);ownerSlot=0;Refresh(record);
    check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF223344),"replay allied colors use the selected player's own alliance context");
    replay=0;Memory::Write(allianceNode+0x78,2u);g_settings.HealthBarPlayerColors=true;ownerSlot=0;Refresh(record);
    check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF0000FF),"player palette mode takes precedence over custom faction colors");g_settings.HealthBarPlayerColors=false;
    g_settings.HealthBarColors=false;Memory::Write(s+0x68,RawColor(0xFF765432));const auto savedColorCalls=colors;Refresh(record);
    check(colors==savedColorCalls&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF765432),"disabling health colors preserves native styling even with custom faction values");g_settings.HealthBarColors=true;
    ownerSlot=16;Refresh(record);check(colors==savedColorCalls,"invalid owner slots preserve native styling without indexing the player array");
    ownerSlot=2;Memory::Write(ptr(player)+0x38,uintptr_t{0});Refresh(record);
    check(colors==savedColorCalls,"missing alliance context preserves native color without guessing enemy membership");Memory::Write(ptr(player)+0x38,ptr(context));
    ownerSlot=0;Refresh(record);Leaving();
    check(Memory::Value<float>(h+0x5C)==.008f&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF44AA55),
        "custom height and faction color cleanup restore exact captured native values");
    UpdateHook(h,0,u);record=g_records[h];Memory::Write(h+0x5C,.02f);Refresh(record);
    check(Memory::Value<float>(h+0x5C)==.02f&&std::fabs(seenY-.378f)<.00001f,"a competing health height is preserved and mana follows its actual position");
    Leaving();check(Memory::Value<float>(h+0x5C)==.02f,"cleanup does not undo another plugin's later health height");
    g_settings=WfeSettings{};Memory::Write(h+0x5C,.008f);UpdateHook(h,0,u);record=g_records[h];
    g_settings.ExtendedBars=false;Refresh(record);check(!WfeSourceFrames::displays[record->level.generation].visible,"extended hero style can be disabled independently");g_settings.ExtendedBars=true;
    g_settings.HealthBarPlayerColors=false;Refresh(record);check(Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF00FF00),"disabled player colors use the saved profile's green health color");g_settings.HealthBarPlayerColors=true;
    g_settings.HealthBarColors=false;Memory::Write(s+0x68,RawColor(0xFFFF9900));const auto beforeColor=colors;Refresh(record);
    check(colors==beforeColor&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFFFF9900),"disabled health-color customization preserves the game's own color update");g_settings.HealthBarColors=true;
    g_settings.ManaBarColors=true;g_settings.ManaBarColor="FF112233";Refresh(record);check(Memory::Value<uint32_t>(Memory::Add(Memory::Value<uintptr_t>(record->mana+0x134),0x68))==RawColor(0xFF112233),"custom mana color uses the native ARGB conversion");g_settings.ManaBarColors=false;
    g_settings.HealthBar=false;Refresh(record);check(!Memory::Value<uint32_t>(h+0x94)&&Memory::Value<uint32_t>(record->mana+0x94)&&seenY==.4f,
        "health bar can be hidden while the independent mana bar uses the vacated position");
    HideHook(h,0);check(!record->nativeVisible&&!Memory::Value<uint32_t>(record->mana+0x94)&&!WfeSourceFrames::displays[record->level.generation].visible,
        "native fog/offscreen hiding also hides source mana and hero-level overlays");
    ShowHook(h,0);check(record->nativeVisible&&!Memory::Value<uint32_t>(h+0x94)&&Memory::Value<uint32_t>(record->mana+0x94),"native visibility restoration respects the source health switch");
    {
        Memory::Write(ptr(healthPoint)+4,.7f);Memory::Write(ptr(healthPoint)+8,.25f);
        const auto beforeHiddenUpdates=updates,beforeHiddenPoints=pointCalls;
        ShowHook(h,0);
        check(updates==beforeHiddenUpdates&&!Memory::Value<uint32_t>(h+0x94)&&Memory::Value<uint32_t>(record->mana+0x94)&&
            pointCalls==beforeHiddenPoints+1&&seenX==.7f&&std::fabs(seenY-.25f)<.00001f,
            "R-04 per-frame ShowHook with HealthBar disabled hides the health bar and syncs mana coordinates on the fast path without full Refresh");
        Memory::Write(ptr(healthPoint)+4,.5f);Memory::Write(ptr(healthPoint)+8,.4f);
        ShowHook(h,0);
    }
    g_settings.HealthBar=true;
    g_settings.ManaHeroesOnly=true;Memory::Write(u+0x30,0x68666F6Fu);Refresh(record);check(!Memory::Value<uint32_t>(record->mana+0x94)&&!WfeSourceFrames::displays[record->level.generation].visible,
        "hero-only mana excludes normal units and extended hero labels");
    Memory::Write(u+0x1F0,uintptr_t{1});Refresh(record);check(Memory::Value<uint32_t>(record->mana+0x94),"units with native hero data remain eligible even with nonstandard object IDs");Memory::Write(u+0x1F0,uintptr_t{0});Memory::Write(u+0x30,0x48626C6Du);
    g_settings.ManaBar=false;Refresh(record);check(!Memory::Value<uint32_t>(record->mana+0x94),"mana master switch hides its native source bar");g_settings.ManaBar=true;
    Memory::Write(manaNode+0x84,0.f);Refresh(record);check(!Memory::Value<uint32_t>(record->mana+0x94),"units with no mana do not display an empty source bar");
    Memory::Write(manaNode+0x84,std::numeric_limits<float>::quiet_NaN());check(MaximumMana(u)==0,"non-finite maximum mana is rejected");Memory::Write(manaNode+0x84,50.f);
    auto oldMana=record->mana;DestroyHook(oldMana,0,1);check(!record->mana&&!g_mana.count(oldMana),"game-initiated destruction invalidates owned mana pointers");Refresh(record);check(Identity(record->mana),"a destroyed mana bar can be recreated without reusing its old ownership");
    g_settings.CustomBars=false;const auto beforeDisabled=allocations;const auto oldUpdates=updates;UpdateHook(h,0,u);Pulse();
    check(allocations==beforeDisabled&&updates==oldUpdates+1,"disabled custom-bars master switch still forwards vanilla updates and does no source work");g_settings.CustomBars=true;
    thread=18;const auto beforeForeign=updates;UpdateHook(h,0,u);Pulse();check(updates==beforeForeign+1,"foreign-thread bar updates forward native behavior without source UI changes");thread=17;
    Memory::Write(h+0x5C,.009f);Memory::Write(s+0x68,RawColor(0xFF998877));Leaving();
    check(g_records.empty()&&g_mana.empty()&&Memory::Value<float>(h+0x5C)==.009f&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF998877),"cleanup destroys source children and preserves competing size/color changes");
    Memory::Write(h+0x5C,.008f);Memory::Write(h+0x94,1u);Memory::Write(s+0x68,RawColor(0xFF44AA55));Pulse();record=g_records[h];check(record&&Identity(record->mana),"bounded native unit-list traversal discovers existing bars after initialization");
    const auto beforeSteadyPulse=updates;tick+=100;Pulse();tick+=200;Pulse();check(updates==beforeSteadyPulse,"steady-state pulses skip redundant Refresh calls on already-tracked bars");
    Leaving();check(Memory::Value<float>(h+0x5C)==.008f&&Memory::Value<uint32_t>(s+0x68)==RawColor(0xFF44AA55),"owned health styling restores the exact captured native size and color");
    failAlloc=true;UpdateHook(h,0,u);record=g_records[h];check(record&&!record->mana,"allocation failure keeps the native health bar usable");failAlloc=false;
    failCtor=true;Refresh(record);check(!record->mana&&std::count(used.begin(),used.end(),true)==0,"failed mana construction frees its raw allocation");failCtor=false;Leaving();
    g_sampled=false;Memory::Write(g_image.Address(0xBE6554),65537u);const auto beforeBound=allocations;Pulse();check(allocations==beforeBound&&g_records.empty(),"corrupt unit counts cannot trigger unbounded iteration or allocation");Memory::Write(g_image.Address(0xBE6554),1u);
    std::vector<uintptr_t> emptyUnits(4000);Memory::Write(g_image.Address(0xBE6554),4000u);Memory::Write(g_image.Address(0xBE6558),reinterpret_cast<uintptr_t>(emptyUnits.data()));
    const auto scanQueries=memoryQueries;const auto scanStart=std::chrono::steady_clock::now();
    for(int i=0;i<100;++i){g_sampled=false;Pulse();}
    const auto scanTime=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-scanStart).count();
    std::cout<<"PERF unit_pointer_scan samples=100 entries=4000 memory_queries="<<memoryQueries-scanQueries<<" microseconds="<<scanTime<<'\n';
    check(memoryQueries-scanQueries<=500,"unit pointer-list traversal validates a bounded snapshot instead of querying every pointer slot separately");
    std::array<uintptr_t,2> pointerCopy{11,22};
    check(CopyUnits(0,nullptr,0)&&!CopyUnits(0,pointerCopy.data(),1)&&!CopyUnits(reinterpret_cast<uintptr_t>(emptyUnits.data()),pointerCopy.data(),65537),"bounded unit snapshots reject invalid pointers and excessive counts while permitting an empty list");
    const auto pages=static_cast<BYTE*>(VirtualAlloc(nullptr,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(pages){DWORD previous=0;VirtualProtect(pages+4096,4096,PAGE_NOACCESS,&previous);
        check(!CopyUnits(reinterpret_cast<uintptr_t>(pages+4092),pointerCopy.data(),2)&&pointerCopy[0]==11&&pointerCopy[1]==22,"unit snapshot reads cannot cross a guarded region or partially overwrite the destination");VirtualFree(pages,0,MEM_RELEASE);
    }else check(false,"guarded unit snapshot fixture allocation");
    Memory::Write(g_image.Address(0xBE6554),1u);Memory::Write(g_image.Address(0xBE6558),reinterpret_cast<uintptr_t>(list.data()));
    testHealth=h;g_settings=WfeSettings{};g_settings.ExtendedBars=false;ownerSlot=0;inGame=true;
    Memory::Write(h+0x5C,.008f);Memory::Write(h+0x94,1u);UpdateHook(h,0,u);record=g_records[h];
    const auto pointsBeforeLayout=stalePoints;Memory::Write(record->mana+0x58,.06f);destroyManaOnLayout=true;Refresh(record);
    check(stalePoints==pointsBeforeLayout&&!record->mana,"mana destruction inside native layout cancels subsequent positioning of the freed frame");Refresh(record);
    const auto pointsBeforeReuse=pointCalls;recreateManaOnUpdate=true;replacedSameAddress=false;Refresh(record);
    check(replacedSameAddress&&Identity(record->mana)&&pointCalls==pointsBeforeReuse,"same-address mana replacement invalidates the outer update instead of inheriting its old frame generation");Refresh(record);
    std::array<uintptr_t,2> reentryList{u,u};Memory::Write(g_image.Address(0xBE6554),2u);Memory::Write(g_image.Address(0xBE6558),reinterpret_cast<uintptr_t>(reentryList.data()));g_sampled=false;leaveOnManaUpdate=true;Pulse();
    check(g_records.empty()&&g_mana.empty(),"map exit during a bar callback stops the remaining copied unit list from recreating old-map overlays");Leaving();
    Memory::Write(g_image.Address(0xBE6554),1u);Memory::Write(g_image.Address(0xBE6558),reinterpret_cast<uintptr_t>(list.data()));
    Memory::Write(h+0x94,1u);UpdateHook(h,0,u);record=g_records[h];const auto beforeReentry=updates;reenterManaUpdate=true;Refresh(record);
    check(updates==beforeReentry+1,"same-record refresh reentry cannot recursively repeat native mana updates");
    replaceHealthOnHide=true;HideHook(h,0);record=g_records[h];
    check(record->nativeVisible&&Identity(record->mana)&&Memory::Value<uint32_t>(record->mana+0x94)==1,"an obsolete hide callback cannot hide a replacement health record or its mana child");
    replaceHealthOnShow=true;ShowHook(h,0);record=g_records[h];
    check(!record->nativeVisible&&Identity(record->mana)&&Memory::Value<uint32_t>(record->mana+0x94)==0,"an obsolete show callback cannot expose a replacement hidden health record or its mana child");Leaving();
    Memory::Write(h+0x94,1u);UpdateHook(h,0,u);leaveOnHealthUpdate=true;UpdateHook(h,0,u);
    check(g_records.empty()&&g_mana.empty(),"map exit inside the original health update cannot be followed by recreation of old-map bars");Leaving();
    Memory::Write(h+0x94,1u);UpdateHook(h,0,u);replaceHealthOnUpdate=true;const auto beforeHealthReuse=layouts;UpdateHook(h,0,u);record=g_records[h];
    check(layouts==beforeHealthReuse&&Memory::Value<float>(h+0x5C)==.015f&&!record->nativeVisible,"replacement health records keep their own geometry and hidden state when an obsolete native update returns");Leaving();
    Memory::Write(h+0x94,1u);g_settings.ExtendedBars=true;UpdateHook(h,0,u);record=g_records[h];Memory::Write(record->mana+0x94,0u);hideHealthOnManaShow=true;Refresh(record);
    check(!record->nativeVisible&&!Memory::Value<uint32_t>(record->mana+0x94)&&!WfeSourceFrames::displays[record->level.generation].visible,"native hiding during mana visibility callbacks cannot re-show the hero level using an earlier visibility snapshot");Leaving();
    testUnit=u;g_settings.ExtendedBars=false;Memory::Write(h+0x94,1u);UpdateHook(h,0,u);record=g_records[h];DropMana(record);
    auto beforeConstructors=constructors;leaveOnAllocation=true;CreateMana(record);
    check(constructors==beforeConstructors&&g_records.empty()&&std::count(used.begin(),used.end(),true)==0,"map exit inside mana allocation frees the raw block without constructing against the retired unit");Leaving();
    Memory::Write(h+0x94,1u);UpdateHook(h,0,u);record=g_records[h];record->unit=u+4;leaveOnManaDestroy=true;
    auto replacement=Track(h,u);
    check(!replacement&&g_records.empty()&&g_mana.empty(),"map exit while retiring a previous bar cancels the pending replacement registration");Leaving();
    Memory::Write(h+0x94,1u);UpdateHook(h,0,u);record=g_records[h];record->unit=u+4;retrackOnManaDestroy=true;replacement=Track(h,u);
    check(callbackRecord&&replacement==callbackRecord&&Tracked(h)==callbackRecord&&Identity(callbackRecord->mana),"registration created during native cleanup is retained instead of being overwritten by an older Track call");
    Leaving();Retire(callbackRecord,false);callbackRecord.reset();
    Memory::Write(h+0x94,1u);UpdateHook(h,0,u);record=g_records[h];DropMana(record);beforeConstructors=constructors;reenterCreationOnAllocate=true;CreateMana(record);
    check(constructors==beforeConstructors+1&&Identity(record->mana)&&std::count(used.begin(),used.end(),true)==1,"recursive allocation callbacks cannot construct duplicate mana children for the same health record");Leaving();
    check(Install(),"install real Detours on first-party stat-bar update, destructor and visibility fixtures");
    auto update=reinterpret_cast<Update>(UpdateFixture);g_settings.ManaBar=false;g_settings.ExtendedBars=false;bool abi=true;
    for(unsigned i=0;i<1000;++i){const auto before=healthUpdates;update(h,u);abi=abi&&healthUpdates==before+1&&seenUnit==u;}
    check(abi,"1000 native bar updates preserve thiscall arguments and stack cleanup");
    auto destroy=reinterpret_cast<Destroy>(DestroyFixture);check(destroy(h,0)==h&&g_records.empty(),"native bar destruction retires owned overlays before forwarding flags and the original return value");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_api.update),reinterpret_cast<PVOID>(UpdateHook));DetourDetach(reinterpret_cast<PVOID*>(&g_api.destroy),reinterpret_cast<PVOID>(DestroyHook));
        DetourDetach(reinterpret_cast<PVOID*>(&g_api.hide),reinterpret_cast<PVOID>(HideHook));DetourDetach(reinterpret_cast<PVOID*>(&g_api.show),reinterpret_cast<PVOID>(ShowHook));check(DetourTransactionCommit()==NO_ERROR,"stat-bar fixtures detach cleanly");}
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

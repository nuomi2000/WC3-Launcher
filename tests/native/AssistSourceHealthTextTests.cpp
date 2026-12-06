#include "../../dllloader/dllloader/AssistSourceHealthText.cpp"
#include <array>
#include <iostream>
#include <map>
#include <limits>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <new>

bool denyHealthAllocation=false;
void* operator new(size_t size){if(denyHealthAllocation)throw std::bad_alloc();if(auto p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](size_t size){return ::operator new(size);}void operator delete(void* p) noexcept{std::free(p);}void operator delete[](void* p) noexcept{std::free(p);}void operator delete(void* p,size_t) noexcept{std::free(p);}void operator delete[](void* p,size_t) noexcept{std::free(p);}

namespace {
using namespace WfeSourceHealthText;
DWORD thread=17;int replay=0,ownerSlot=0;
uintptr_t unitNode=0,lifeNode=0,manaNode=0,visionNode=0,observerNode=0;
unsigned originals=0,writes=0;uintptr_t observedPortrait=0;
unsigned nodeQueries=0,ownerQueries=0;
std::string order;
std::map<uintptr_t,std::string> values;
void(*onOriginal)()=nullptr;void(*onText)()=nullptr;void(*onThread)()=nullptr;void(*onValidate)()=nullptr;
void(*onNode)()=nullptr;void(*onClass)()=nullptr;void(*onOwner)()=nullptr;
uintptr_t changingPortrait=0,nextUnit=0,nextManaFont=0;
bool nativeValid=true,nativeLabels=false,callbackRejected=false;unsigned validations=0,callbackCalls=0;
Reload* inspected=nullptr;bool nestedRejected=false;
void Invoke(void(*&callback)()){const auto action=callback;callback=nullptr;if(action)action();}
DWORD WINAPI ThreadFixture(){Invoke(onThread);return thread;}
const char* ValidateFixture(const WfeSource::GameImage&,const WfeSettings&){++validations;Invoke(onValidate);return nativeValid?nullptr:"Fixture health/mana ABI changed";}
void RejectCallbackReload(){++callbackCalls;Reload candidate;auto target=g_settings;target.CompactNumbers=!target.CompactNumbers;
    callbackRejected=callbackRejected&&candidate.Prepare(target)!=nullptr&&!candidate.Current()&&!candidate.Publish();}
void InspectCallbackReload(){if(inspected)nestedRejected=!inspected->Current()&&inspected->Prepare(g_settings)!=nullptr&&!inspected->Publish()&&!inspected->Cancel();}
int __cdecl ReplayFixture(){return replay;}
uintptr_t __fastcall NodeFixture(uint32_t low,uint32_t high){
    ++nodeQueries;Invoke(onNode);
    if(low==1&&high==2)return unitNode;if(low==7&&high==8)return lifeNode;if(low==9&&high==10)return manaNode;
    if(low==11&&high==12)return visionNode;if(low==20&&high==21)return observerNode;return 0;
}
uint32_t __fastcall ClassFixture(uintptr_t,uintptr_t){Invoke(onClass);return 0x2B773375;}
int __fastcall OwnerFixture(uintptr_t,uintptr_t){++ownerQueries;Invoke(onOwner);return ownerSlot;}
void __fastcall TextFixture(uintptr_t frame,uintptr_t,const char* value){++writes;values[frame]=value;order+='T';Invoke(onText);}
__declspec(noinline) void __fastcall UpdateFixture(uintptr_t self,uintptr_t){++originals;observedPortrait=self;order+='U';
    if(nativeLabels){values[WfeSource::Memory::Value<uintptr_t>(self+0x240)]="native health";values[WfeSource::Memory::Value<uintptr_t>(self+0x244)]="native mana";}Invoke(onOriginal);}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);
    std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
}
template<class Check>void ReloadChecks(Check check,uintptr_t portrait,uintptr_t healthFont,uintptr_t manaFont){
    using namespace WfeSource;using namespace WfeSourceHealthText;
    const auto baseline=g_settings;g_settings={};g_validate=ValidateFixture;
    auto target=g_settings;target.HealthTextColor="FF112233";target.ManaTextColor="FFABCDEF";target.CompactNumbers=true;target.PercentNumbers=true;target.HealthRegen=false;
    {Reload candidate;check(!candidate.Prepare(target),"health/mana candidate accepts all independently configured display values");target.HealthTextColor="FF998877";
     const auto before=writes;check(candidate.Publish()&&g_settings.HealthTextColor=="FF112233"&&writes==before,"health/mana candidate owns its prepared values independently of subsequent caller edits");}
    UpdateHook(portrait,0);check(values[healthFont]=="|cFF11223350|r |cFF11223350.00%|r"&&values[manaFont]=="|cFFABCDEF25|r |cFFABCDEF50.00%|r |cFFABCDEF-1.50|r","published colors percentages compact values and separate regeneration are consumed by both real portrait text paths");
    nativeLabels=true;{auto disabled=g_settings;disabled.HealthManaText=false;Reload candidate;check(!candidate.Prepare(disabled)&&candidate.Publish(),"health/mana master switch can be disabled through the owned candidate");}
    const auto beforeDisabled=writes;UpdateHook(portrait,0);check(writes==beforeDisabled&&values[healthFont]=="native health"&&values[manaFont]=="native mana","disabling custom health/mana formatting lets the next native update restore both original labels");nativeLabels=false;
    g_settings={};{Reload candidate;auto modified=g_settings;modified.CompactNumbers=true;check(!candidate.Prepare(modified)&&candidate.Cancel()&&!candidate.Current()&&!g_settings.CompactNumbers,"cancelling a prepared health/mana candidate preserves all currently active options");}
    {Reload candidate;auto modified=g_settings;modified.CompactNumbers=true;check(!candidate.Prepare(modified),"unpublished health/mana candidate prepares before scope cleanup");}check(!g_settings.CompactNumbers,"destroying an unpublished health/mana candidate leaves active formatting unchanged");
    {Reload candidate;auto invalid=g_settings;invalid.HealthTextColor="invalid";check(candidate.Prepare(invalid)!=nullptr&&!candidate.Current()&&!g_settings.CompactNumbers,"invalid health/mana colors are rejected before replacing the live settings");}
    {Reload candidate;const char* error=nullptr;try{denyHealthAllocation=true;error=candidate.Prepare(g_settings);}catch(...){error=nullptr;}denyHealthAllocation=false;check(error&&!candidate.Current()&&!g_settings.CompactNumbers,"allocation failure during health/mana preparation retains the complete old settings");}
    {Reload candidate;auto modified=g_settings;modified.CompactNumbers=true;check(!candidate.Prepare(modified),"portrait lifecycle change fixture prepares an otherwise valid candidate");UpdateHook(portrait,0);check(!candidate.Current()&&!candidate.Publish()&&!g_settings.CompactNumbers,"an intervening native portrait update invalidates a prepared display candidate");}
    callbackCalls=0;callbackRejected=true;onOriginal=RejectCallbackReload;onText=RejectCallbackReload;UpdateHook(portrait,0);
    check(callbackCalls==2&&callbackRejected&&!g_settings.CompactNumbers&&values[healthFont].find(" / ")!=std::string::npos&&values[manaFont].find(" / ")!=std::string::npos,"native original and text-setter callbacks cannot replace options halfway through a two-label portrait update");
    for(unsigned point=0;point<2;++point){Reload candidate;auto modified=g_settings;modified.CompactNumbers=true;const bool prepared=!candidate.Prepare(modified);auto& query=point?onValidate:onThread;query=[](){++g_epoch;};check(prepared&&!candidate.Current()&&!candidate.Publish()&&!g_settings.CompactNumbers,"thread and native-validation callbacks cannot publish after a portrait lifecycle change");}
    for(unsigned point=0;point<2;++point){Reload candidate;inspected=&candidate;auto& query=point?onValidate:onThread;query=InspectCallbackReload;nestedRejected=false;check(!candidate.Prepare(g_settings)&&nestedRejected&&candidate.Current(),"health/mana query reentry cannot inspect prepare publish or cancel during preparation");query=InspectCallbackReload;nestedRejected=false;check(candidate.Current()&&nestedRejected,"health/mana query reentry cannot mutate a candidate during final inspection");inspected=nullptr;}
    {Reload first,second;auto a=g_settings,b=g_settings;a.HealthTextColor="FF112233";b.HealthTextColor="FFABCDEF";check(!first.Prepare(a)&&!second.Prepare(b)&&first.Publish(),"two health/mana candidates can prepare against the same live configuration");check(!second.Current()&&!second.Publish()&&g_settings.HealthTextColor=="FF112233","the first health/mana publication invalidates competing stale candidates instead of overwriting newer settings");}
    {Reload candidate;check(!candidate.Prepare(g_settings),"foreign-thread health/mana inspection fixture prepares on its owner");const auto before=validations;std::atomic<bool> rejected{true};std::thread other([&]{for(unsigned i=0;i<20000;++i)if(candidate.Current()||candidate.Prepare(g_settings)==nullptr||candidate.Publish()||candidate.Cancel())rejected=false;});other.join();check(rejected&&validations==before&&candidate.Current(),"20000 foreign-thread health/mana operations do not call native validation or alter candidate state");}
    {Reload candidate;auto modified=g_settings;modified.CompactNumbers=true;const bool prepared=!candidate.Prepare(modified);nativeValid=false;check(prepared&&!candidate.Current()&&!candidate.Publish()&&!g_settings.CompactNumbers,"a native ABI change after preparation preserves current health/mana settings");nativeValid=true;}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings);const auto text=g_setText;g_setText=nullptr;check(prepared&&!candidate.Current()&&!candidate.Publish(),"replacing the native text binding invalidates the previously prepared health/mana candidate");g_setText=text;}
    bool cycles=true;for(unsigned i=0;i<128;++i){Reload candidate;auto modified=g_settings;modified.HealthRegen=i&1;modified.ManaRegen=!(i&1);cycles=cycles&&!candidate.Prepare(modified);bool published=false;try{denyHealthAllocation=true;published=candidate.Current()&&candidate.Publish();}catch(...){published=false;}denyHealthAllocation=false;cycles=cycles&&published&&g_settings.HealthRegen==bool(i&1)&&g_settings.ManaRegen==!bool(i&1);}check(cycles,"128 health/mana settings transactions inspect and publish without allocating memory");
    // Private original-byte fixture: native entry points are never executed.
    const auto savedImage=g_image;const auto savedUpdate=g_update;const auto savedText=g_setText;const auto savedNode=g_nodeLookup;const auto savedObserver=g_observer;
    auto module=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);const auto source=LoadedGame();
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,source.size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));check(module&&source.base&&image,"health/mana native validation fixture allocates a separate non-executed Game image");
    if(module&&source.base&&image){
        std::memcpy(image,reinterpret_cast<void*>(source.base),source.size);g_image={reinterpret_cast<uintptr_t>(image),source.size};Memory::Write(g_image.Address(0x95CE00),g_image.Address(0xC06B0));
        std::vector<BYTE> before(image,image+source.size);g_settings={};g_validate=NativeRequirements;g_setText=reinterpret_cast<SetText>(g_image.Address(0xC1020));g_nodeLookup=reinterpret_cast<NodeLookup>(g_image.Address(0x37350));g_observer=reinterpret_cast<Observer>(g_image.Address(0x30E9A0));
        check(Install(g_image.Address(0x3BB8C0)),"health/mana original update hook installs only on the private non-executed image");
        {Reload candidate;auto modified=g_settings;modified.CompactNumbers=true;check(!candidate.Prepare(modified)&&candidate.Current(),"default health/mana validator accepts its owned native trampoline and original font/agent bindings");bool published=false;try{denyHealthAllocation=true;published=candidate.Publish();}catch(...){published=false;}denyHealthAllocation=false;check(published,"real health/mana native validation and setting publication allocate no memory");}
        for(DWORD rva:std::array<DWORD,8>{0x3BB8C0,0x3BB8C5,0xC1020,0x3BBA18,0x3BBF5A,0x95CE00,0x37350,0x30E9A0}){const BYTE byte=image[rva];image[rva]^=0xFF;Reload candidate;check(candidate.Prepare(g_settings)!=nullptr,"damaged health/mana entry tail font store vtable agent or observer instructions reject settings before publication");image[rva]=byte;}
        {Reload candidate;check(!candidate.Prepare(g_settings),"health/mana owned-trampoline corruption fixture prepares");auto code=reinterpret_cast<BYTE*>(g_update);const BYTE byte=*code;DWORD protection=0,ignored=0;const bool writable=VirtualProtect(code,1,PAGE_EXECUTE_READWRITE,&protection)!=FALSE;if(writable)*code^=0xFF;check(writable&&!candidate.Current()&&!candidate.Publish(),"a changed owned portrait trampoline rejects publication of previously prepared settings");if(writable){*code=byte;VirtualProtect(code,1,protection,&ignored);FlushInstructionCache(GetCurrentProcess(),code,1);}}
        bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_update),reinterpret_cast<PVOID>(UpdateHook))==NO_ERROR;
        if(detached)detached=DetourTransactionCommit()==NO_ERROR;else DetourTransactionAbort();check(detached&&std::memcmp(image,before.data(),source.size)==0,"health/mana fixture detaches and restores every private image byte without executing original instructions");VirtualFree(image,0,MEM_RELEASE);
    }else if(image)VirtualFree(image,0,MEM_RELEASE);
    if(module)FreeLibrary(module);g_image=savedImage;g_update=savedUpdate;g_setText=savedText;g_nodeLookup=savedNode;g_observer=savedObserver;g_validate=ValidateFixture;g_settings=baseline;
}
int main(){
    using namespace WfeSource;using namespace WfeSourceHealthText;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_installed,"portrait backend rejects a missing Game.dll");
    auto invalid=WfeSettings{};invalid.CooldownTextSize=0;check(Initialize(invalid)!=nullptr&&!g_installed,"invalid settings cannot install the portrait hook");
    const auto real=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(real&&Signatures(LoadedGame()),"portrait update, native font string, agent lookup and replay bindings match 1.27a without execution");if(real)FreeLibrary(real);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_thread=17;g_threadId=ThreadFixture;g_installed=true;g_reloadOwner=GetCurrentThreadId();
    g_validate=ValidateFixture;
    g_nodeLookup=NodeFixture;g_setText=reinterpret_cast<SetText>(TextFixture);g_observer=ReplayFixture;
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(ClassFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(OwnerFixture));
    Memory::Write(g_image.Address(0x3000+0x1C),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3000+0xEC),g_image.Address(0x2100));
    std::array<BYTE,0x300> portrait{},unit{},healthFont{},manaFont{},war3{},local{},other{},vision{};
    std::array<BYTE,0x100> unitNodeData{},lifeNodeData{},manaNodeData{},visionNodeData{},observerNodeData{};
    auto ptr=[](auto& object){return reinterpret_cast<uintptr_t>(object.data());};
    unitNode=ptr(unitNodeData);lifeNode=ptr(lifeNodeData);manaNode=ptr(manaNodeData);visionNode=ptr(visionNodeData);observerNode=ptr(observerNodeData);
    // Game 3BBA18 stores the CSimpleFontString itself at portrait+240;
    // 3BBF5A passes portrait+244 directly to C1020. Neither is a container.
    Memory::Write(ptr(portrait)+0x238,ptr(unit));Memory::Write(ptr(portrait)+0x240,ptr(healthFont));Memory::Write(ptr(portrait)+0x244,ptr(manaFont));
    Memory::Write(ptr(healthFont)+0x8C,0x8Cu);Memory::Write(ptr(manaFont)+0x8C,0x8Cu);
    Memory::Write(ptr(healthFont),g_image.Address(0x95CE00));Memory::Write(ptr(manaFont),g_image.Address(0x95CE00));
    Memory::Write(ptr(portrait)+0x248,50u);Memory::Write(ptr(portrait)+0x24C,100u);Memory::Write(ptr(portrait)+0x250,25u);Memory::Write(ptr(portrait)+0x254,50u);
    Memory::Write(ptr(unit),g_image.Address(0x3000));Memory::Write(ptr(unit)+0xC,1u);Memory::Write(ptr(unit)+0x10,2u);
    Memory::Write(unitNode+0xC,0x2B61676Cu);Memory::Write(ptr(unit)+0xA0,7u);Memory::Write(ptr(unit)+0xA4,8u);
    Memory::Write(ptr(unit)+0xC0,9u);Memory::Write(ptr(unit)+0xC4,10u);Memory::Write(lifeNode+0x7C,5.25f);Memory::Write(manaNode+0x7C,-1.5f);
    Memory::Write(g_image.Address(0xBE4238),ptr(war3));Memory::Write(ptr(war3)+0x58,ptr(local));Memory::Write(ptr(war3)+0x60,ptr(other));
    Memory::Write(ptr(other)+0x30,uint8_t{2});
    g_update=reinterpret_cast<Update>(UpdateFixture);UpdateHook(ptr(portrait),0);
    check(originals==1&&writes==2&&order=="UTT"&&observedPortrait==ptr(portrait),"native portrait update runs first and preserves this pointer before both text replacements");
    check(values[ptr(healthFont)]=="|cFFFFFF0050|r / |cFFFFFF00100|r |cFFFFFF00+5.25|r"&&
        values[ptr(manaFont)]=="|cFF0000FF25|r / |cFF0000FF50|r |cFF0000FF-1.50|r",
        "existing native font strings show current/max values, health colors and independent signed health/mana regeneration");
    {const auto oldSettings=g_settings;auto target=g_settings;target.CompactNumbers=true;target.HealthTextColor="FF112233";target.HealthRegen=false;
     const auto beforeWrites=writes;Reload candidate;
     check(!candidate.Prepare(target)&&candidate.Current()&&writes==beforeWrites&&!g_settings.CompactNumbers,"health/mana reload prepares a complete snapshot without writing either native font");
     check(candidate.Publish()&&g_settings.CompactNumbers&&g_settings.HealthTextColor=="FF112233"&&!g_settings.HealthRegen&&writes==beforeWrites,"health/mana reload publishes formatting and independent regeneration options together without native calls");
     UpdateHook(ptr(portrait),0);check(values[ptr(healthFont)]=="|cFF11223350|r"&&values[ptr(manaFont)]=="|cFF0000FF25|r |cFF0000FF-1.50|r","the next original portrait update consumes all published formatting and regeneration options");g_settings=oldSettings;}
    check(HealthColor(0,100)==0xFFFF0000&&HealthColor(100,100)==0xFF00FF00&&HealthColor(200,100)==0xFF00FF00,
        "health colors clamp correctly for empty, full and overfilled values");
    g_settings.CompactNumbers=true;g_settings.PercentNumbers=true;UpdateHook(ptr(portrait),0);
    check(values[ptr(healthFont)]=="|cFFFFFF0050|r |cFFFFFF0050.00%|r |cFFFFFF00+5.25|r",
        "saved compact mode preserves WFE's current-only display and appends the optional percentage");
    g_settings.HealthRegen=false;UpdateHook(ptr(portrait),0);
    check(values[ptr(healthFont)].find("+5.25")==std::string::npos&&values[ptr(manaFont)].find("-1.50")!=std::string::npos,
        "health regeneration can be disabled without disabling mana regeneration");g_settings.HealthRegen=true;
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"TruncateDigits":true,"HealthTextColor":"FF112233","ManaTextColor":"FFABCDEF"})"));
    Memory::Write(ptr(portrait)+0x248,123450u);Memory::Write(ptr(portrait)+0x24C,999999u);
    Memory::Write(ptr(portrait)+0x250,1999u);Memory::Write(ptr(portrait)+0x254,1000000u);UpdateHook(ptr(portrait),0);
    check(values[ptr(healthFont)]=="|cFF112233123.45k|r / |cFF1122331000.00k|r |cFF112233+5.25|r"&&
        values[ptr(manaFont)]=="|cFFABCDEF2.00k|r / |cFFABCDEF1.00m|r |cFFABCDEF-1.50|r",
        "saved digit abbreviations and separate health/mana colors reach both original font strings with regeneration intact");
    check(Format(999,999,0,false,true).find("999|r")!=std::string::npos&&
        Format(99999999,99999999,0,false,true).find("100.00m|r")!=std::string::npos&&
        Format(100000000,100000000,0,false,true).find("0.10b|r")!=std::string::npos,
        "digit abbreviation preserves original WFE thousand, million and 100-million thresholds");
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"TruncateDigits":true,"CompactNumbers":true,"PercentNumbers":true})"));UpdateHook(ptr(portrait),0);
    check(values[ptr(healthFont)].find(" / ")==std::string::npos&&values[ptr(healthFont)].find("123.45k|r")!=std::string::npos&&
        values[ptr(healthFont)].find("12.35%|r")!=std::string::npos&&values[ptr(healthFont)].find("+5.25|r")!=std::string::npos,
        "abbreviations combine with current-only values, percent and regeneration without abbreviating the rate");
    g_settings=WfeSettings{};Memory::Write(ptr(portrait)+0x248,50u);Memory::Write(ptr(portrait)+0x24C,100u);
    Memory::Write(ptr(portrait)+0x250,25u);Memory::Write(ptr(portrait)+0x254,50u);
    ownerSlot=2;UpdateHook(ptr(portrait),0);check(values[ptr(healthFont)].find("+5.25")==std::string::npos,
        "non-shared enemy regeneration is not added to the native visible values");
    Memory::Write(ptr(local)+0x38,ptr(vision));Memory::Write(ptr(vision)+0x40,11u);Memory::Write(ptr(vision)+0x44,12u);Memory::Write(visionNode+0x78,4u);
    UpdateHook(ptr(portrait),0);check(values[ptr(healthFont)].find("+5.25")!=std::string::npos,"shared-vision player mask enables regeneration for allied selections");
    Memory::Write(visionNode+0x78,0u);Memory::Write(ptr(local)+0xF8,20u);Memory::Write(ptr(local)+0xFC,21u);Memory::Write(observerNode+0x78,1u);
    check(SharedVision(ptr(unit)),"observer player data follows the original unrestricted regeneration behavior");Memory::Write(observerNode+0x78,0u);ownerSlot=0;
    Memory::Write(lifeNode+0x7C,std::numeric_limits<float>::quiet_NaN());check(Regeneration(ptr(unit),false)==0,"non-finite regeneration values are discarded");Memory::Write(lifeNode+0x7C,5.25f);
    const auto beforeDisabled=writes;g_settings.HealthManaText=false;UpdateHook(ptr(portrait),0);
    check(writes==beforeDisabled&&originals>1,"disabled health/mana master switch preserves the complete native update");g_settings.HealthManaText=true;
    thread=18;const auto beforeForeign=writes;UpdateHook(ptr(portrait),0);check(writes==beforeForeign,"foreign-thread portrait calls cannot modify native frame text");thread=17;
    Memory::Write(ptr(healthFont),uintptr_t{123});const auto beforeChanged=writes;UpdateHook(ptr(portrait),0);
    check(writes==beforeChanged+1,"foreign/recreated font-string class identity is preserved");Memory::Write(ptr(healthFont),g_image.Address(0x95CE00));
    Memory::Write(unitNode+0x20,1u);const auto beforeInvalid=writes;UpdateHook(ptr(portrait),0);check(writes==beforeInvalid,"invalid/retired units do not expose stale regeneration or touch native text");Memory::Write(unitNode+0x20,0u);
    Memory::Write(ptr(portrait)+0x254,0u);UpdateHook(ptr(portrait),0);check(values[ptr(manaFont)].empty(),"units without mana retain a blank mana label");
    check(Format(0,0,5,false,true).empty(),"zero maximum avoids percentage division by zero");
    Memory::Write(ptr(portrait)+0x254,50u);ReloadChecks(check,ptr(portrait),ptr(healthFont),ptr(manaFont));
    // First-party native queries/setters can synchronously select a different
    // unit or tear down the old portrait. The old formatting pass must stop.
    std::array<BYTE,0x300> replacementUnit{},replacementMana{};
    changingPortrait=ptr(portrait);nextUnit=ptr(replacementUnit);nextManaFont=ptr(replacementMana);
    Memory::Write(nextManaFont,g_image.Address(0x95CE00));
    Memory::Write(nextUnit,g_image.Address(0x3000));Memory::Write(nextUnit+0xC,1u);Memory::Write(nextUnit+0x10,2u);
    const auto healthSettings=g_settings;g_settings=WfeSettings{};ownerSlot=0;
    const auto restorePortrait=[&]{
        onOriginal=onText=onNode=onClass=onOwner=nullptr;nativeLabels=false;
        Memory::Write(changingPortrait,uintptr_t{0});Memory::Write(changingPortrait+0x238,ptr(unit));
        Memory::Write(changingPortrait+0x244,ptr(manaFont));Memory::Write(g_image.Address(0xBE4238),ptr(war3));
        Memory::Write(unitNode+0x20,0u);
    };
    nativeLabels=true;const auto beforeReselection=writes;
    onText=[](){Memory::Write(changingPortrait+0x238,nextUnit);Memory::Write(changingPortrait+0x244,nextManaFont);UpdateHook(changingPortrait,0);};
    UpdateHook(changingPortrait,0);
    check(writes==beforeReselection+1&&values[nextManaFont]=="native mana"&&values[ptr(healthFont)]=="native health",
        "portrait selection reentry from the health setter preserves the new native labels without applying the old unit's mana regeneration");
    restorePortrait();
    const auto beforeNodeRetirement=writes,beforeOwnerQueries=ownerQueries;onNode=[](){Memory::Write(changingPortrait+0x238,uintptr_t{0});};UpdateHook(changingPortrait,0);
    check(writes==beforeNodeRetirement&&ownerQueries==beforeOwnerQueries,"portrait unit retirement during native node lookup cancels later visibility queries and both text writes");restorePortrait();
    const auto beforeOwnerRetirement=writes;onOwner=[](){Memory::Write(unitNode+0x20,1u);};UpdateHook(changingPortrait,0);
    check(writes==beforeOwnerRetirement,"unit retirement during native ownership lookup cannot publish stale portrait regeneration");restorePortrait();
    const auto beforeMapRetirement=writes,beforeMapQueries=nodeQueries;onClass=[](){Memory::Write(g_image.Address(0xBE4238),uintptr_t{0});};UpdateHook(changingPortrait,0);
    check(writes==beforeMapRetirement&&nodeQueries==beforeMapQueries,"map retirement during native unit classification cancels portrait text publication");restorePortrait();
    const auto beforePortraitRetirement=writes;onOriginal=[](){Memory::Write(changingPortrait,uintptr_t{0x1234});};UpdateHook(changingPortrait,0);
    check(writes==beforePortraitRetirement,"native portrait teardown during the original update cannot be followed by custom font writes");restorePortrait();
    g_settings=healthSettings;
    {
        // R-04: Verify live font+0x9C text match skips redundant native SetText while
        // native overwrites or value changes immediately re-apply formatted text.
        const auto savedSettings=g_settings;g_settings=WfeSettings{};ownerSlot=0;
        UpdateHook(ptr(portrait),0);
        std::array<char,256> liveHp{},liveMp{};
        const auto copyTo=[](std::array<char,256>& dst,const std::string& src){
            dst.fill('\0');
            const size_t n=src.size()<dst.size()-1?src.size():dst.size()-1;
            std::memcpy(dst.data(),src.data(),n);
        };
        copyTo(liveHp,values[ptr(healthFont)]);
        copyTo(liveMp,values[ptr(manaFont)]);
        Memory::Write(ptr(healthFont)+0x9C,reinterpret_cast<uintptr_t>(liveHp.data()));
        Memory::Write(ptr(manaFont)+0x9C,reinterpret_cast<uintptr_t>(liveMp.data()));
        const auto writesBeforeSteady=writes;
        for(unsigned i=0;i<10;++i)UpdateHook(ptr(portrait),0);
        const bool steadySkipped=writes==writesBeforeSteady;
        // Native portrait reset overwrites health back to plain white text; only health should rewrite.
        copyTo(liveHp,"50 / 100");
        UpdateHook(ptr(portrait),0);
        const bool nativeResetRecovered=writes==writesBeforeSteady+1&&values[ptr(healthFont)]=="|cFFFFFF0050|r / |cFFFFFF00100|r |cFFFFFF00+5.25|r";
        copyTo(liveHp,values[ptr(healthFont)]);
        // Changing current HP updates only health text.
        Memory::Write(ptr(portrait)+0x248,40u);
        UpdateHook(ptr(portrait),0);
        const bool valueChangeUpdated=writes==writesBeforeSteady+2&&values[ptr(healthFont)].find("40|r")!=std::string::npos;
        Memory::Write(ptr(portrait)+0x248,50u);
        Memory::Write(ptr(healthFont)+0x9C,uintptr_t{0});
        Memory::Write(ptr(manaFont)+0x9C,uintptr_t{0});
        g_settings=savedSettings;
        check(steadySkipped&&nativeResetRecovered&&valueChangeUpdated,
            "R-04 portrait health/mana cache skips redundant SetText when live font+0x9C already matches and immediately rewrites on native reset or value change");
    }
    const auto beforeNull=originals;UpdateHook(0,0);check(originals==beforeNull,"null portrait calls do not invoke a native object method");
    check(Install(reinterpret_cast<uintptr_t>(UpdateFixture)),"install real Detours on a first-party native portrait update fixture");
    const auto beforeAbi=originals;bool abi=true;for(unsigned i=0;i<1000;++i){UpdateFixture(ptr(portrait),0);abi=abi&&observedPortrait==ptr(portrait);}
    check(abi&&originals==beforeAbi+1000,"1000 hooked native portrait updates preserve the zero-stack-argument thiscall ABI");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_update),reinterpret_cast<PVOID>(UpdateHook));check(DetourTransactionCommit()==NO_ERROR,"portrait fixture detaches cleanly");}
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

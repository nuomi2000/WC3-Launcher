#include "../../dllloader/dllloader/AssistSourceDamage.cpp"
#include <iostream>
#include <limits>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <new>
bool denyDamageAllocation=false;
void* operator new(size_t size){if(denyDamageAllocation)throw std::bad_alloc();if(auto p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](size_t size){return ::operator new(size);}void operator delete(void* p) noexcept{std::free(p);}void operator delete[](void* p) noexcept{std::free(p);}void operator delete(void* p,size_t) noexcept{std::free(p);}void operator delete[](void* p,size_t) noexcept{std::free(p);}

namespace WfeSourceWindow { bool InGame(){return false;} }
namespace {
using namespace WfeSourceDamage;using namespace WfeSource;
DWORD thread=17;bool inGame=true,visible=true,failCreate=false,recursive=false;int nativeResult=91,replay=0,ownerSlot=0;
unsigned calls=0,created=0,removed=0;float nextDamage=123.9f,seenSize=0,seenLife=0,seenFade=0;uint32_t seenColor=0,seenPhysical=0,seenFlags=0;
uintptr_t seenTarget=0,seenEvent=0,seenManager=0,unitNode=0,allianceNode=0;uint32_t seenVisiblePlayer=0;
Vector seenPosition,seenVelocity;std::string seenText;
std::array<std::array<BYTE,0x34>,100> tags{};std::array<uintptr_t,100> fonts{};std::array<bool,100> active{};
void(*onOriginal)()=nullptr;void(*onCreate)()=nullptr;void(*onRemove)()=nullptr;void(*onThread)()=nullptr;void(*onGame)()=nullptr;void(*onValidate)()=nullptr;
void(*onGround)()=nullptr;void(*onVisible)()=nullptr;void(*onNode)()=nullptr;void(*onLookup)()=nullptr;
unsigned grounds=0,lookups=0,nodeLookups=0;uintptr_t changingWorld=0,changingUnit=0;
uintptr_t queriedManager=0;uint32_t queriedId=0;
uint32_t recyclingId=0;
bool nativeValid=true,callbackRejected=false,nestedRejected=false;unsigned validations=0,callbackCalls=0;Reload* inspected=nullptr;
void Invoke(void(*&callback)()){const auto action=callback;callback=nullptr;if(action)action();}
DWORD WINAPI ThreadFixture(){Invoke(onThread);return thread;}bool InGameFixture(){Invoke(onGame);return inGame;}int ReplayFixture(){return replay;}
const char* ValidateFixture(const GameImage&,const WfeSettings&){++validations;Invoke(onValidate);return nativeValid?nullptr:"Fixture damage ABI changed";}
void RejectCallbackReload(){++callbackCalls;Reload candidate;auto target=g_settings;target.DamageNumbers=!target.DamageNumbers;callbackRejected=callbackRejected&&candidate.Prepare(target)!=nullptr&&!candidate.Current()&&!candidate.Publish();}
void InspectCallbackReload(){if(inspected)nestedRejected=!inspected->Current()&&inspected->Prepare(g_settings)!=nullptr&&!inspected->Publish()&&!inspected->Cancel();}
uintptr_t __fastcall NodeFixture(uint32_t a,uint32_t b){++nodeLookups;Invoke(onNode);return a==1&&b==2?unitNode:a==3&&b==4?allianceNode:0;}
uint32_t __fastcall ClassFixture(uintptr_t,uintptr_t){return 0x2B773375;}int __fastcall OwnerFixture(uintptr_t,uintptr_t){return ownerSlot;}
int __fastcall VisibleFixture(uintptr_t unit,uintptr_t,uint32_t player,uint32_t zero,uint32_t flags){seenTarget=unit;seenVisiblePlayer=player;Invoke(onVisible);return visible&&zero==0&&flags==4;}
float __fastcall GroundFixture(int type,uint32_t zero,float,float,uint32_t flags){++grounds;Invoke(onGround);return type==-2&&zero==0&&flags==0?75.f:std::numeric_limits<float>::quiet_NaN();}
__declspec(noinline) int __fastcall DamageFixture(uintptr_t self,uintptr_t,float* amount,uintptr_t event,uint32_t physical,uint32_t flags){
    ++calls;seenTarget=self;seenEvent=event;seenPhysical=physical;seenFlags=flags;if(amount)*amount=nextDamage;Invoke(onOriginal);return nativeResult;
}
__declspec(noinline) void __fastcall RemoveFixture(uintptr_t manager,uintptr_t,uint32_t id){
    ++removed;seenManager=manager;if(id<active.size()){active[id]=false;Memory::Write(reinterpret_cast<uintptr_t>(tags[id].data())+0x30,0x10u);}Invoke(onRemove);
}
uintptr_t __fastcall LookupFixture(uintptr_t manager,uintptr_t,uint32_t id){++lookups;queriedManager=manager;queriedId=id;Invoke(onLookup);return manager==Manager()&&id<active.size()&&active[id]?reinterpret_cast<uintptr_t>(tags[id].data()):0;}
void ReuseLookupTag(){
    if(queriedId>=active.size())return;
    const auto id=queriedId,manager=queriedManager,font=fonts[id];
    RemoveHook(manager,0,id);active[id]=true;fonts[id]=font;
    Memory::Write(reinterpret_cast<uintptr_t>(tags[id].data())+0x2C,font);
    Memory::Write(reinterpret_cast<uintptr_t>(tags[id].data())+0x30,1u);
}
__declspec(noinline) int __fastcall CreateFixture(uintptr_t manager,uintptr_t,const uint32_t* color,const char* text,const Vector* position,float size,const Vector* velocity,float lifespan,float fade,int* id,uint32_t show,uint32_t permanent,int desired){
    if(failCreate||show!=1||permanent||desired!=-1)return 0;
    for(uint32_t i=0;i<active.size();++i)if(!active[i]){
        active[i]=true;*id=i;++created;seenManager=manager;seenColor=*color;seenText=text;seenPosition=*position;seenSize=size;seenVelocity=*velocity;seenLife=lifespan;seenFade=fade;
        fonts[i]+=0x100;Memory::Write(reinterpret_cast<uintptr_t>(tags[i].data())+0x2C,fonts[i]);Memory::Write(reinterpret_cast<uintptr_t>(tags[i].data())+0x30,1u);
        Invoke(onCreate);if(recursive){float damage=0;uintptr_t attacker=seenTarget;DamageHook(seenTarget,0,&damage,reinterpret_cast<uintptr_t>(&attacker),1,0);}
        return 1;
    }
    return 0;
}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
}
template<class Check,class Fire>void ReloadChecks(Check check,Fire fire){
    using namespace WfeSourceDamage;using namespace WfeSource;
    Leaving();const auto baseline=g_settings;const auto physical=g_physical,magical=g_magical;g_validate=ValidateFixture;g_settings={};
    fire();const auto id=g_tags.begin()->first;const auto owned=g_tags.begin()->second;const auto count=g_tags.size(),beforeRemoved=removed,beforeCreated=created;
    auto target=g_settings;target.PhysicalDamageColor="FF112233";target.MagicalDamageColor="FFABCDEF";
    {Reload candidate;check(!candidate.Prepare(target),"damage candidate prepares alongside an already visible native source text tag");target.PhysicalDamageColor="FF998877";
     bool published=false;try{denyDamageAllocation=true;published=candidate.Current()&&candidate.Publish();}catch(...){published=false;}denyDamageAllocation=false;
     check(published&&g_physical==0xFF112233&&g_magical==0xFFABCDEF&&g_tags.size()==count&&g_tags.at(id).address==owned.address&&g_tags.at(id).font==owned.font&&removed==beforeRemoved&&created==beforeCreated,"damage publication owns its colors and preserves existing native tags without allocating creating or removing text");}
    {auto disabled=g_settings;disabled.DamageNumbers=false;Reload candidate;check(!candidate.Prepare(disabled)&&candidate.Publish()&&g_tags.size()==count&&removed==beforeRemoved,"disabling new damage text retains current timed tags until their normal native expiration");}
    fire();check(created==beforeCreated,"disabled damage settings forward combat without creating another text tag");RemoveHook(Manager(),0,id);check(g_tags.empty()&&!active[id],"the normal native expiry path still releases tags retained across setting updates");g_settings={};
    {Reload candidate;auto next=g_settings;next.DamageTextSize=23;check(!candidate.Prepare(next)&&candidate.Cancel()&&!candidate.Current()&&g_settings.DamageTextSize!=23,"cancelling damage settings preserves the active text size and caches");}
    {Reload candidate;auto next=g_settings;next.DamageTextSize=23;check(!candidate.Prepare(next),"unpublished damage candidate prepares before destructor cleanup");}check(g_settings.DamageTextSize!=23,"unpublished damage candidate destruction leaves live settings unchanged");
    {Reload candidate;auto invalid=g_settings;invalid.MagicalDamageColor="invalid";check(candidate.Prepare(invalid)!=nullptr&&!candidate.Current(),"invalid damage colors cannot enter the parsed live caches");}
    {Reload candidate;const char* error=nullptr;try{denyDamageAllocation=true;error=candidate.Prepare(g_settings);}catch(...){error=nullptr;}denyDamageAllocation=false;check(error&&!candidate.Current(),"damage preparation allocation failure leaves no partial settings candidate");}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings);fire();check(prepared&&!candidate.Current()&&!candidate.Publish(),"an intervening damage callback invalidates an earlier configuration candidate");}Leaving();
    callbackRejected=true;callbackCalls=0;onOriginal=RejectCallbackReload;onCreate=RejectCallbackReload;fire();onRemove=RejectCallbackReload;Leaving();
    check(callbackRejected&&callbackCalls==3&&!g_callbacks&&!g_drawing,"original damage create and cleanup callbacks cannot publish settings halfway through native tag ownership changes");
    for(unsigned point=0;point<3;++point){Reload candidate;auto& query=point==0?onThread:point==1?onGame:onValidate;inspected=&candidate;query=InspectCallbackReload;nestedRejected=false;check(!candidate.Prepare(g_settings)&&nestedRejected&&candidate.Current(),"damage query reentry cannot prepare inspect publish or cancel an outer candidate");query=InspectCallbackReload;nestedRejected=false;check(candidate.Current()&&nestedRejected,"damage final inspection retains its candidate guard across native and host callbacks");inspected=nullptr;}
    {Reload candidate;check(!candidate.Prepare(g_settings),"foreign damage candidate fixture prepares on its owner");const auto before=validations;std::atomic<bool> rejected{true};std::thread other([&]{for(unsigned i=0;i<20000;++i)if(candidate.Current()||candidate.Prepare(g_settings)==nullptr||candidate.Publish()||candidate.Cancel())rejected=false;});other.join();check(rejected&&validations==before&&candidate.Current(),"20000 foreign damage candidate operations cannot query native bindings or change publication state");}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings);inGame=false;check(prepared&&!candidate.Current()&&!candidate.Publish(),"a map-active change invalidates the prepared damage configuration");inGame=true;}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings);nativeValid=false;check(prepared&&!candidate.Current()&&!candidate.Publish(),"changed damage native instructions preserve the complete previous settings");nativeValid=true;}
    {Reload first,second;auto next=g_settings;next.DamageTextSize=23;check(!first.Prepare(next)&&!second.Prepare(g_settings)&&first.Publish()&&!second.Current()&&!second.Publish()&&g_settings.DamageTextSize==23,"newer damage publication cannot be overwritten by another candidate from the old generation");}
    bool cycles=true;for(unsigned i=0;i<128;++i){Reload candidate;auto next=g_settings;next.PhysicalDamageColor=i&1?"FF112233":"FFABCDEF";cycles=cycles&&!candidate.Prepare(next);bool published=false;try{denyDamageAllocation=true;published=candidate.Current()&&candidate.Publish();}catch(...){published=false;}denyDamageAllocation=false;cycles=cycles&&published&&g_physical==(i&1?0xFF112233u:0xFFABCDEFu);}check(cycles,"128 damage setting updates validate and publish parsed caches without allocation");
    const auto savedImage=g_image;const auto savedApi=g_api;auto game=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);const auto source=LoadedGame();auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,source.size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));check(game&&source.base&&image,"damage ABI fixture allocates an independent non-executed original-byte image");
    if(game&&source.base&&image){
        std::memcpy(image,reinterpret_cast<void*>(source.base),source.size);g_image={reinterpret_cast<uintptr_t>(image),source.size};std::vector<BYTE> before(image,image+source.size);g_validate=NativeRequirements;
        g_api={reinterpret_cast<Damage>(g_image.Address(0x67DC40)),reinterpret_cast<Create>(g_image.Address(0x876C70)),reinterpret_cast<Lookup>(g_image.Address(0x8770E0)),reinterpret_cast<Remove>(g_image.Address(0x877060)),reinterpret_cast<Visible>(g_image.Address(0x6516E0)),reinterpret_cast<Ground>(g_image.Address(0x76FAB0)),reinterpret_cast<Replay>(g_image.Address(0x30E9A0)),reinterpret_cast<NodeLookup>(g_image.Address(0x37350))};
        check(Install(),"damage and expiry Detours install only on the private original-byte image");{Reload candidate;check(!candidate.Prepare(g_settings)&&candidate.Current(),"default damage validator recognizes both real owned trampolines and all native tag bindings");bool published=false;try{denyDamageAllocation=true;published=candidate.Publish();}catch(...){published=false;}denyDamageAllocation=false;check(published,"real damage native validation and publication do not allocate memory");}
        for(DWORD rva:std::array<DWORD,10>{0x67DC40,0x67DC46,0x877060,0x877065,0x876C70,0x8770E0,0x6516E0,0x76FAB0,0x30E9A0,0x37350}){const BYTE byte=image[rva];image[rva]^=0xFF;Reload candidate;check(candidate.Prepare(g_settings)!=nullptr,"each changed damage expiry tail creation lookup visibility terrain observer or agent entry rejects publication");image[rva]=byte;}
        for(const auto entry:std::array<std::pair<uintptr_t,size_t>,2>{{{reinterpret_cast<uintptr_t>(g_api.damage),6},{reinterpret_cast<uintptr_t>(g_api.remove),5}}}){Reload candidate;check(!candidate.Prepare(g_settings),"damage owned-trampoline return-jump fixture prepares");auto code=reinterpret_cast<BYTE*>(entry.first+entry.second);const BYTE byte=*code;DWORD protection=0,ignored=0;const bool writable=VirtualProtect(code,1,PAGE_EXECUTE_READWRITE,&protection)!=FALSE;if(writable)*code^=0xFF;check(writable&&!candidate.Current()&&!candidate.Publish(),"changed damage or expiry trampoline return jumps invalidate a prepared native candidate");if(writable){*code=byte;VirtualProtect(code,1,protection,&ignored);FlushInstructionCache(GetCurrentProcess(),code,1);}}
        bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_api.damage),reinterpret_cast<PVOID>(DamageHook))==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_api.remove),reinterpret_cast<PVOID>(RemoveHook))==NO_ERROR;if(detached)detached=DetourTransactionCommit()==NO_ERROR;else DetourTransactionAbort();check(detached&&std::memcmp(image,before.data(),source.size)==0,"damage reload fixture restores every private image byte without executing original Game instructions");VirtualFree(image,0,MEM_RELEASE);
    }else if(image)VirtualFree(image,0,MEM_RELEASE);if(game)FreeLibrary(game);g_image=savedImage;g_api=savedApi;g_validate=ValidateFixture;g_settings=baseline;g_physical=physical;g_magical=magical;
}
int main(){
    using namespace WfeSourceDamage;using namespace WfeSource;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_installed,"damage text rejects missing Game.dll before installing hooks");
    auto invalid=WfeSettings{};invalid.DamageDurationSeconds=std::numeric_limits<double>::infinity();check(Initialize(invalid)!=nullptr,"invalid damage settings reject initialization");
    const auto game=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(game&&Signatures(LoadedGame()),"damage, text-tag manager, visibility and terrain bindings match native 1.27a without execution");if(game)FreeLibrary(game);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_thread=17;g_threadId=ThreadFixture;g_inGame=InGameFixture;g_physical=0xFFFF0000;g_magical=0xFF0000FF;g_installed=true;g_reloadOwner=GetCurrentThreadId();g_validate=ValidateFixture;
    g_api={reinterpret_cast<Damage>(DamageFixture),reinterpret_cast<Create>(CreateFixture),reinterpret_cast<Lookup>(LookupFixture),reinterpret_cast<Remove>(RemoveFixture),reinterpret_cast<Visible>(VisibleFixture),GroundFixture,ReplayFixture,NodeFixture};
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(ClassFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(OwnerFixture));
    Memory::Write(g_image.Address(0x3000+0x1C),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3000+0xEC),g_image.Address(0x2100));
    std::array<BYTE,0x400> unit{},war3{},instance{},local{},ally{},enemy{},context{},node{},alliance{};
    auto ptr=[](auto& value){return reinterpret_cast<uintptr_t>(value.data());};const auto u=ptr(unit);unitNode=ptr(node);allianceNode=ptr(alliance);
    Memory::Write(u,g_image.Address(0x3000));Memory::Write(u+0xC,1u);Memory::Write(u+0x10,2u);Memory::Write(unitNode+0xC,0x2B61676Cu);Memory::Write(u+0x30,0x48626C6Du);
    Memory::Write(u+0x284,1000.f);Memory::Write(u+0x288,2000.f);
    Memory::Write(g_image.Address(0xBE4238),ptr(war3));Memory::Write(ptr(war3)+0x1C,ptr(instance));Memory::Write(ptr(war3)+0x58,ptr(local));Memory::Write(ptr(war3)+0x5C,ptr(ally));Memory::Write(ptr(war3)+0x60,ptr(enemy));
    Memory::Write(ptr(local)+0x30,uint8_t{0});Memory::Write(ptr(ally)+0x30,uint8_t{1});Memory::Write(ptr(enemy)+0x30,uint8_t{2});Memory::Write(ptr(local)+0x38,ptr(context));
    Memory::Write(ptr(context)+0x40,3u);Memory::Write(ptr(context)+0x44,4u);Memory::Write(allianceNode+0x78,2u);
    float amount=0;uintptr_t event=u;const auto e=reinterpret_cast<uintptr_t>(&event);
    auto fire=[&](uint32_t physical=1){return DamageHook(u,0,&amount,e,physical,0xABCD);};
    check(fire()==91&&amount==nextDamage&&calls==1&&seenEvent==e&&seenPhysical==1&&seenFlags==0xABCD,"native damage executes first and its output, arguments and return value remain unchanged");
    check(created==1&&seenText=="123"&&seenColor==g_physical&&seenPosition.x==900&&seenPosition.y==2000&&seenPosition.z==100,"physical damage uses the actual post-processing amount, physical color and world-space offset");
    // Original WFE 4CB99 multiplies SIZE by 0.0023 (constant FA6D4).
    // The separate 0.0005546875 multiplier at 4CB71 converts SPEED only.
    check(std::fabs(seenSize-.0253f)<.000001f&&seenLife==2&&seenFade==2&&std::fabs(seenVelocity.x)<.000001f&&
        std::fabs(seenVelocity.y-.05546875f)<.000001f&&g_tags.size()==1,"default damage font matches original WFE size while retaining its independent upward speed");Leaving();
    g_settings.DamageTextSize=23;g_settings.DamageDurationSeconds=.5;fire(0);
    check(created==2&&seenColor==g_magical&&seenPosition.x==1050&&seenLife==.5f&&std::fabs(seenSize-.0529f)<.000001f,"magical damage independently uses its color, offset and original WFE user font-size conversion");Leaving();
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"PhysicalDamageOffset":-250,"MagicalDamageOffset":125,"DamageHeight":80,"DamageAngle":0,"DamageSpeed":200})"));
    fire();check(seenPosition.x==750&&seenPosition.z==155&&std::fabs(seenVelocity.x-.1109375f)<.000001f&&std::fabs(seenVelocity.y)<.000001f,
        "saved physical offset, height, angle and speed reach the actual native text-tag call");Leaving();
    fire(0);check(seenPosition.x==1125&&seenPosition.z==155,"saved magical offset is independent from the physical offset");Leaving();
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"DamageAngle":270,"DamageSpeed":0})"));fire();
    check(seenVelocity.x==0&&seenVelocity.y==0,"zero speed produces stationary damage text");Leaving();
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"DamageAngle":270,"DamageSpeed":100})"));fire();
    check(std::fabs(seenVelocity.x)<.000001f&&std::fabs(seenVelocity.y+.05546875f)<.000001f,"saved angle supports downward motion without changing font size");Leaving();
    g_settings=WfeSettings{};
    g_settings.DamageOwn=false;auto before=created;fire();check(created==before,"own damage can be excluded independently");g_settings.DamageOwn=true;
    ownerSlot=1;g_settings.DamageAllies=false;fire();check(created==before,"allied damage can be excluded independently");g_settings.DamageAllies=true;fire();check(created==before+1,"native alliance mask includes allied attackers");Leaving();
    ownerSlot=2;g_settings.DamageAllies=false;g_settings.DamageEnemies=false;before=created;const auto beforeNodeLookups=nodeLookups;fire();
    check(created==before&&(nodeLookups-beforeNodeLookups)==2,"M-1 skips alliance Node() lookup when both allied and enemy damage filters are disabled");
    g_settings.DamageAllies=true;g_settings.DamageEnemies=true;ownerSlot=0;
    g_settings.DamageHeroesOnly=true;Memory::Write(u+0x30,0x68666F6Fu);before=created;fire();check(created==before,"hero-only filtering excludes normal attackers");Memory::Write(u+0x1F0,uintptr_t{1});fire();check(created==before+1,"native hero data permits heroes with a nonstandard object ID");Leaving();Memory::Write(u+0x1F0,uintptr_t{0});Memory::Write(u+0x30,0x48626C6Du);
    visible=false;before=created;fire();check(created==before,"invisible targets do not reveal damage through fog");visible=true;
    replay=1;Memory::Write(ptr(war3)+0x2A,uint16_t{1});ownerSlot=1;g_settings.DamageOwn=false;fire();check(created==before&&seenVisiblePlayer==1,"replays use the selected viewpoint for visibility and owner filtering");replay=0;ownerSlot=0;g_settings.DamageOwn=true;
    nativeResult=0;fire();check(created==before,"rejected native damage never draws text");nativeResult=91;
    for(const auto value:{0.f,.99f,-5.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){nextDamage=value;fire();}check(created==before,"zero, healing, sub-unit and non-finite damage cannot create text");nextDamage=123.9f;
    Memory::Write(u+0x284,std::numeric_limits<float>::quiet_NaN());fire();check(created==before,"invalid coordinates cannot reach native terrain or text creation");Memory::Write(u+0x284,1000.f);
    g_settings.DamageNumbers=false;fire();check(created==before,"damage master switch forwards original processing without overlays");g_settings.DamageNumbers=true;
    thread=18;fire();check(created==before,"foreign-thread damage cannot mutate game UI");thread=17;inGame=false;fire();check(created==before,"damage outside an active map cannot create text");inGame=true;
    recursive=true;fire();check(created==before+1&&!g_drawing,"synchronous callbacks cannot recursively create damage overlays");recursive=false;Leaving();
    failCreate=true;before=created;fire();check(created==before&&g_tags.empty(),"native text-tag allocation failure leaves no owned pointer");failCreate=false;
    for(unsigned i=0;i<101;++i)fire();check(g_tags.size()==100&&std::count(active.begin(),active.end(),true)==100,"native text-tag capacity remains bounded when the pool is full");Leaving();check(g_tags.empty()&&std::count(active.begin(),active.end(),true)==0,"map cleanup removes only live source slots and is idempotent");Leaving();
    fire();const auto first=g_tags.begin()->first;RemoveHook(Manager(),0,first);check(g_tags.empty(),"game expiry invalidates source ownership before the native slot is freed");
    fire();const auto owned=g_tags.begin()->first;const auto record=g_tags.begin()->second;Memory::Write(record.address+0x2C,record.font+1);before=removed;Leaving();check(removed==before,"cleanup preserves a slot whose font identity has changed");RemoveFixture(Manager(),0,owned);
    fire();const auto oldManager=Manager();Memory::Write(ptr(war3)+0x1C,uintptr_t{0});before=removed;Leaving();check(removed==before,"replaced map managers cannot be accessed during source cleanup");Memory::Write(ptr(war3)+0x1C,ptr(instance));for(uint32_t i=0;i<100;++i)if(active[i])RemoveFixture(oldManager,0,i);
    {const auto oldSettings=g_settings;const auto oldPhysical=g_physical,oldMagical=g_magical;auto target=g_settings;target.PhysicalDamageColor="FF112233";target.MagicalDamageColor="FFABCDEF";target.DamageTextSize=23;Reload candidate;const auto beforeCreated=created;
     check(!candidate.Prepare(target)&&candidate.Current()&&g_physical==oldPhysical&&created==beforeCreated,"damage reload prepares new parsed colors and size without changing live tags or settings");
     check(candidate.Publish()&&g_physical==0xFF112233&&g_magical==0xFFABCDEF&&g_settings.DamageTextSize==23&&created==beforeCreated,"damage reload publishes settings and both parsed color caches together without native text creation");
     fire();const bool physical=seenColor==0xFF112233&&std::fabs(seenSize-.0529f)<.000001f;fire(0);check(physical&&seenColor==0xFFABCDEF,"new physical and magical damage events consume the complete published color and size snapshot");Leaving();g_settings=oldSettings;g_physical=oldPhysical;g_magical=oldMagical;}
    ReloadChecks(check,fire);
    // Retire or replace native map/unit state inside the query chain. No
    // original game instruction or externally owned pointer is executed.
    changingWorld=ptr(war3);changingUnit=u;const auto damageSettings=g_settings;g_settings=WfeSettings{};
    const auto resetDamageProbe=[&]{
        onGround=onVisible=onNode=onLookup=onCreate=nullptr;inGame=true;
        Memory::Write(g_image.Address(0xBE4238),ptr(war3));Memory::Write(ptr(war3)+0x1C,ptr(instance));
        Memory::Write(u+0xC,1u);Memory::Write(u+0x10,2u);Memory::Write(unitNode+0x20,0u);
        Leaving();for(uint32_t i=0;i<active.size();++i)if(active[i])RemoveFixture(Manager(),0,i);
    };
    resetDamageProbe();
    auto beforeQueryCreate=created;auto beforeQueryLookup=lookups;
    onGround=[](){Leaving();Memory::Write(changingWorld+0x1C,uintptr_t{0});};fire();
    check(created==beforeQueryCreate&&lookups==beforeQueryLookup&&g_tags.empty(),
        "damage map retirement during terrain lookup cannot invoke creation or lookup on the old native manager");resetDamageProbe();
    beforeQueryCreate=created;const auto beforeQueryGround=grounds;
    onVisible=[](){Leaving();inGame=false;};fire();
    check(created==beforeQueryCreate&&grounds==beforeQueryGround&&g_tags.empty(),
        "damage retirement during native visibility lookup cancels terrain and tag creation");resetDamageProbe();
    beforeQueryCreate=created;onVisible=[](){Memory::Write(changingUnit+0xC,7u);};fire();
    check(created==beforeQueryCreate&&g_tags.empty(),
        "a unit tag replaced during damage visibility lookup cannot be used for later native terrain or text creation");resetDamageProbe();
    beforeQueryLookup=lookups;onCreate=[](){Leaving();};fire();
    check(lookups==beforeQueryLookup&&g_tags.empty(),
        "native tag creation returning after map retirement cannot query or republish an abandoned tag");resetDamageProbe();
    onLookup=[](){Leaving();};fire();
    check(g_tags.empty(),"native tag lookup returning after map retirement cannot revive source ownership");resetDamageProbe();
    fire();const auto reusedId=g_tags.begin()->first;const auto beforeReuseRemoved=removed;
    onLookup=ReuseLookupTag;Leaving();
    check(g_tags.empty()&&active[reusedId]&&removed==beforeReuseRemoved+1,
        "damage cleanup preserves a native successor reusing the same manager slot address and font during lookup");resetDamageProbe();
    fire();const auto foreignId=g_tags.begin()->first;const auto foreignTag=g_tags.begin()->second;
    const auto beforeForeignRemoved=removed;
    std::thread nativeExpiry([&]{RemoveHook(foreignTag.manager,0,foreignId);});nativeExpiry.join();
    // The native pool can reuse every visible identity before the owner next
    // queries it. A later stable lookup must not renew the old ownership.
    active[foreignId]=true;fonts[foreignId]=foreignTag.font;
    Memory::Write(reinterpret_cast<uintptr_t>(tags[foreignId].data())+0x2C,foreignTag.font);
    Memory::Write(reinterpret_cast<uintptr_t>(tags[foreignId].data())+0x30,1u);
    const auto beforeForeignLookup=lookups;Leaving();
    check(g_tags.empty()&&active[foreignId]&&removed==beforeForeignRemoved+1&&lookups==beforeForeignLookup,
        "damage cleanup rejects prior foreign-thread retirement before lookup and preserves a native successor with the same manager slot address and font");resetDamageProbe();
    onLookup=ReuseLookupTag;fire();
    check(g_tags.empty()&&active[queriedId],
        "damage creation cannot claim a native successor reusing its pending slot address and font during lookup");resetDamageProbe();
    fire();recyclingId=g_tags.begin()->first;
    onCreate=[](){RemoveHook(Manager(),0,recyclingId);};fire();
    check(g_tags.size()==1&&g_tags.begin()->first!=recyclingId&&active[g_tags.begin()->first],
        "normal expiry of another native tag slot does not cancel ownership of the newly created damage text");resetDamageProbe();
    g_settings=damageSettings;
    check(Install(),"real Detours install on first-party damage and text-tag expiry fixtures");
    auto native=reinterpret_cast<Damage>(DamageFixture);g_settings.DamageNumbers=false;bool abi=true;for(unsigned i=0;i<1000;++i){const auto previous=calls;abi=abi&&native(u,&amount,e,i,0x1234)==91&&calls==previous+1&&seenPhysical==i&&seenFlags==0x1234&&seenEvent==e;}check(abi,"1000 native damage calls preserve thiscall output, stack cleanup and return value");
    g_settings.DamageNumbers=true;native(u,&amount,e,1,0);const auto id=g_tags.begin()->first;reinterpret_cast<Remove>(RemoveFixture)(Manager(),id);check(g_tags.empty(),"real expiry hook retires ownership before forwarding manager and slot arguments");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_api.damage),reinterpret_cast<PVOID>(DamageHook));DetourDetach(reinterpret_cast<PVOID*>(&g_api.remove),reinterpret_cast<PVOID>(RemoveHook));check(DetourTransactionCommit()==NO_ERROR,"damage fixtures detach cleanly");}
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

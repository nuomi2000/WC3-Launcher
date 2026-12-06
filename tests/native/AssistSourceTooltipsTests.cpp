#include "../../dllloader/dllloader/AssistSourceTooltips.cpp"
#include <iostream>
#include <limits>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <new>
bool denyTooltipAllocation=false;
void* operator new(size_t size){if(denyTooltipAllocation)throw std::bad_alloc();if(auto p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](size_t size){return ::operator new(size);}void operator delete(void* p) noexcept{std::free(p);}void operator delete[](void* p) noexcept{std::free(p);}void operator delete(void* p,size_t) noexcept{std::free(p);}void operator delete[](void* p,size_t) noexcept{std::free(p);}

namespace {
using namespace WfeSourceTooltips;using namespace WfeSource;
DWORD thread=17;unsigned attacks=0,defenses=0,sets=0,seenWeapon=0,moves=0,sights=0,miscCalls=0;
unsigned nativeQueries=0,queriesAtRetirement=0;
uintptr_t tooltip=0,seenIcon=0,seenUnit=0,seenBonus=0,seenContext=0,replaceIcon=0,replacement=0;
uintptr_t nestedTooltipUnit=0,replacementWorld=0;
bool recurse=false;int ownerSlot=0;float seenArmor=0;
std::string seenTitle,seenBody,seenExtra,nativeBody="Native upgrade description",nativeExtra="Native attack/armor type";
std::map<std::pair<uint32_t,uint32_t>,uintptr_t> nodes;
std::map<uint32_t,uintptr_t> abilities;
void(*onMove)()=nullptr;void(*onAttack)()=nullptr;void(*onDefense)()=nullptr;void(*onSet)()=nullptr;void(*onThread)()=nullptr;void(*onValidate)()=nullptr;
void(*onNode)()=nullptr;void(*onClass)()=nullptr;void(*onString)()=nullptr;void(*onReduction)()=nullptr;
void(*onAbility)()=nullptr;void(*onSight)()=nullptr;void(*onOwner)()=nullptr;void(*onMisc)()=nullptr;
bool nativeValid=true,callbackRejected=false,nestedRejected=false;unsigned validations=0,callbackCalls=0;Reload* inspected=nullptr;
void Invoke(void(*&callback)()){const auto action=callback;callback=nullptr;if(action)action();}
DWORD WINAPI ThreadFixture(){Invoke(onThread);return thread;}
const char* ValidateFixture(const GameImage&,const WfeSettings&){++validations;Invoke(onValidate);return nativeValid?nullptr:"Fixture tooltip ABI changed";}
void RejectCallbackReload(){++callbackCalls;Reload candidate;auto target=g_settings;target.ExtendedAttack=!target.ExtendedAttack;callbackRejected=callbackRejected&&candidate.Prepare(target,g_labels)!=nullptr&&!candidate.Current()&&!candidate.Publish();}
void InspectCallbackReload(){if(inspected)nestedRejected=!inspected->Current()&&inspected->Prepare(g_settings,g_labels)!=nullptr&&!inspected->Publish()&&!inspected->Cancel();}
void RetireCurrentUnit(){Memory::Write(nodes[{1,2}]+0x20,1u);queriesAtRetirement=nativeQueries;}
uintptr_t __fastcall NodeFixture(uint32_t low,uint32_t high){++nativeQueries;Invoke(onNode);const auto found=nodes.find({low,high});return found==nodes.end()?0:found->second;}
uint32_t __fastcall ClassFixture(uintptr_t,uintptr_t){++nativeQueries;Invoke(onClass);return 0x2B773375;}int __fastcall OwnerFixture(uintptr_t,uintptr_t){++nativeQueries;Invoke(onOwner);return ownerSlot;}
void PutText(uintptr_t address,size_t offset,size_t capacity,const std::string& value){std::memset(reinterpret_cast<void*>(address+offset),0,capacity);std::memcpy(reinterpret_cast<void*>(address+offset),value.data(),(std::min)(capacity-1,value.size()));}
void NativeText(){PutText(tooltip,0x124,0x100,"Native title");PutText(tooltip,0x224,0x401,nativeBody);PutText(tooltip,0x625,0x400,nativeExtra);}
__declspec(noinline) void __fastcall AttackFixture(uintptr_t icon,uintptr_t,uintptr_t unit,const int* bonus,uintptr_t context,unsigned weapon){++attacks;seenIcon=icon;seenUnit=unit;seenBonus=reinterpret_cast<uintptr_t>(bonus);seenContext=context;seenWeapon=weapon;NativeText();Invoke(onAttack);}
__declspec(noinline) void __fastcall DefenseFixture(uintptr_t icon,uintptr_t,uintptr_t unit,const float* bonus,const float* upgrade){++defenses;seenIcon=icon;seenUnit=unit;seenBonus=reinterpret_cast<uintptr_t>(bonus);seenContext=reinterpret_cast<uintptr_t>(upgrade);NativeText();Invoke(onDefense);}
void __fastcall SetFixture(uintptr_t self,uintptr_t,const char* title,const char* body,const char* extra){++sets;seenTitle=title;seenBody=body;seenExtra=extra;PutText(self,0x124,0x100,title);PutText(self,0x224,0x401,body);PutText(self,0x625,0x400,extra);Invoke(onSet);}
int __fastcall StringFixture(const char* key,char* text,unsigned size){++nativeQueries;Invoke(onString);if(std::strcmp(key,"COLON_RANGE")==0)strcpy_s(text,size,"Range: ");return 1;}
void __fastcall MoveFixture(uintptr_t,uintptr_t,float* value){++nativeQueries;++moves;*value=400;Invoke(onMove);if(replaceIcon)Memory::Write(replaceIcon+0x128,replacement);if(recurse){float bonus=0;DefenseHook(seenIcon,0,seenUnit,&bonus,&bonus);}}
void __fastcall SightFixture(uintptr_t,uintptr_t,float* value){++nativeQueries;++sights;*value=1800;Invoke(onSight);}
float* __fastcall ReductionFixture(float* out,const float* armor){++nativeQueries;seenArmor=*armor;*out=*armor>=0?*armor*.06f/(1+*armor*.06f):-.2f;Invoke(onReduction);return out;}
uintptr_t __fastcall AbilityFixture(uint32_t id,uintptr_t){++nativeQueries;Invoke(onAbility);const auto found=abilities.find(id);return found==abilities.end()?0:found->second;}
float* __fastcall MiscFixture(float* out,const char* section,const char* key,unsigned index){++nativeQueries;if(std::strcmp(section,"Misc")==0&&std::strcmp(key,"DyingRevealRadius")==0&&!index)++miscCalls;*out=300;Invoke(onMisc);return out;}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
}
template<class Check,class AttackCall,class DefenseCall>void ReloadChecks(Check check,AttackCall attackCall,DefenseCall defenseCall){
    using namespace WfeSource;using namespace WfeSourceTooltips;
    const auto baseline=g_settings;const auto previousLabels=g_labels;g_settings={};g_labels=DefaultLabels();g_validate=ValidateFixture;
    auto target=g_settings;target.ExtendedAttack=false;target.DetailedDefense=false;auto translated=DefaultLabels();translated["DAMAGE"]="新傷害";
    {Reload candidate;const auto before=sets;check(!candidate.Prepare(target,translated)&&candidate.Current()&&sets==before,"tooltip candidate prepares translated values without any native setter call");target.ExtendedAttack=true;translated["DAMAGE"]="Caller changed";
     bool published=false;try{denyTooltipAllocation=true;published=candidate.Current()&&candidate.Publish();}catch(...){published=false;}denyTooltipAllocation=false;
     check(published&&!g_settings.ExtendedAttack&&!g_settings.DetailedDefense&&g_labels["DAMAGE"]=="新傷害"&&sets==before,"tooltip publication owns independent settings and translations without allocation or native text writes");}
    attackCall();const bool applied=seenTitle=="新傷害: 17 - 27";const auto beforeDisabled=sets;defenseCall();check(applied&&sets==beforeDisabled&&std::string(reinterpret_cast<const char*>(tooltip+0x124))=="Native title","published translated attack details and disabled defense behavior reach the actual original rebuild paths");
    g_settings={};g_labels=DefaultLabels();{auto labels=DefaultLabels();labels["DAMAGE"]=std::string("bad\0label",9);labels["ARMOUR"]="";labels["ATTACK_RELOAD"]="line\nbreak";labels["SPEED_BONUS"]=std::string(129,'X');labels["MAGIC_RESIST"]="  合法翻譯  ";labels["UNKNOWN"]="Ignored";Reload candidate;
     check(!candidate.Prepare(g_settings,labels)&&candidate.Publish()&&g_labels["DAMAGE"]=="傷害"&&g_labels["ARMOUR"]=="防禦"&&g_labels["ATTACK_RELOAD"]=="攻擊間隔"&&g_labels["SPEED_BONUS"]=="攻速加成"&&g_labels["MAGIC_RESIST"]=="  合法翻譯  "&&g_labels.size()==6,"tooltip reload keeps startup's bounded known-label fallback policy including embedded NUL and Unicode values");}g_labels=DefaultLabels();
    {Reload candidate;auto next=g_settings;next.ExtendedAttack=false;auto labels=DefaultLabels();labels["DAMAGE"]="Cancelled";check(!candidate.Prepare(next,labels)&&candidate.Cancel()&&!candidate.Current()&&g_settings.ExtendedAttack&&g_labels["DAMAGE"]=="傷害","tooltip cancellation preserves both active settings and translated label cache");}
    {Reload candidate;auto next=g_settings;next.ExtendedAttack=false;check(!candidate.Prepare(next,DefaultLabels()),"unpublished tooltip candidate prepares before destructor cleanup");}check(g_settings.ExtendedAttack,"unpublished tooltip candidate destruction retains all live attack settings");
    {Reload candidate;auto invalid=g_settings;invalid.DamageSpeed=-1;check(candidate.Prepare(invalid,g_labels)!=nullptr&&!candidate.Current(),"invalid full settings cannot create a partial tooltip candidate");}
    {Reload candidate;const char* error=nullptr;try{denyTooltipAllocation=true;error=candidate.Prepare(g_settings,g_labels);}catch(...){error=nullptr;}denyTooltipAllocation=false;check(error&&!candidate.Current()&&g_labels["DAMAGE"]=="傷害","tooltip allocation failure leaves the old settings and translation cache intact");}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings,g_labels);attackCall();check(prepared&&!candidate.Current()&&!candidate.Publish(),"a native attack rebuild invalidates the prepared tooltip generation");}
    callbackCalls=0;callbackRejected=true;onAttack=RejectCallbackReload;onSet=RejectCallbackReload;attackCall();onDefense=RejectCallbackReload;onSet=RejectCallbackReload;defenseCall();check(callbackRejected&&callbackCalls==4&&!g_callbacks&&!g_painting,"original attack defense and both native setters reject mid-rebuild configuration publication");
    for(unsigned point=0;point<2;++point){Reload candidate;auto& query=point?onValidate:onThread;inspected=&candidate;query=InspectCallbackReload;nestedRejected=false;check(!candidate.Prepare(g_settings,g_labels)&&nestedRejected&&candidate.Current(),"tooltip query reentry cannot prepare inspect publish or cancel its outer candidate");query=InspectCallbackReload;nestedRejected=false;check(candidate.Current()&&nestedRejected,"tooltip final inspection retains candidate guards throughout host and ABI validation");inspected=nullptr;}
    {Reload candidate;check(!candidate.Prepare(g_settings,g_labels),"foreign tooltip fixture prepares on its owner");const auto before=validations;std::atomic<bool> rejected{true};std::thread other([&]{for(unsigned i=0;i<20000;++i)if(candidate.Current()||candidate.Prepare(g_settings,g_labels)==nullptr||candidate.Publish()||candidate.Cancel())rejected=false;});other.join();check(rejected&&validations==before&&candidate.Current(),"20000 foreign tooltip candidate operations never inspect native bindings or mutate the label cache");}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings,g_labels);const auto original=g_labels;g_labels["DAMAGE"]="Concurrent";check(prepared&&!candidate.Current()&&!candidate.Publish()&&g_labels["DAMAGE"]=="Concurrent","a competing translation cache change is preserved instead of overwritten by a stale tooltip candidate");g_labels=original;}
    {Reload candidate;const bool prepared=!candidate.Prepare(g_settings,g_labels);nativeValid=false;check(prepared&&!candidate.Current()&&!candidate.Publish(),"changed native tooltip instructions reject publication of previously prepared options");nativeValid=true;}
    {Reload first,second;auto labels=g_labels;labels["DAMAGE"]="Newer";check(!first.Prepare(g_settings,labels)&&!second.Prepare(g_settings,g_labels)&&first.Publish()&&!second.Current()&&!second.Publish()&&g_labels["DAMAGE"]=="Newer","newer translated tooltip publication invalidates competing candidates from the old generation");}
    bool cycles=true;for(unsigned i=0;i<128;++i){Reload candidate;auto next=g_settings;next.ExtendedAttack=i&1;auto labels=DefaultLabels();labels["DAMAGE"]=i&1?"One":"Two";cycles=cycles&&!candidate.Prepare(next,labels);bool published=false;try{denyTooltipAllocation=true;published=candidate.Current()&&candidate.Publish();}catch(...){published=false;}denyTooltipAllocation=false;cycles=cycles&&published&&g_settings.ExtendedAttack==bool(i&1)&&g_labels["DAMAGE"]==(i&1?"One":"Two");}check(cycles,"128 tooltip setting and language transactions inspect and publish without allocating memory");
    const auto savedImage=g_image;const auto savedApi=g_api;auto game=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);const auto source=LoadedGame();auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,source.size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));check(game&&source.base&&image,"tooltip ABI fixture allocates a separate non-executed original-byte image");
    if(game&&source.base&&image){
        std::memcpy(image,reinterpret_cast<void*>(source.base),source.size);g_image={reinterpret_cast<uintptr_t>(image),source.size};std::vector<BYTE> before(image,image+source.size);g_validate=NativeRequirements;
        g_api={reinterpret_cast<Attack>(g_image.Address(0x3B71A0)),reinterpret_cast<Defense>(g_image.Address(0x3B6B70)),reinterpret_cast<SetText>(g_image.Address(0x3B10A0)),reinterpret_cast<GlobalString>(g_image.Address(0x90B00)),reinterpret_cast<NodeLookup>(g_image.Address(0x37350)),reinterpret_cast<RealOut>(g_image.Address(0x5DF1E0)),reinterpret_cast<RealOut>(g_image.Address(0x3ADF0)),reinterpret_cast<ArmorReduction>(g_image.Address(0x64FBF0)),reinterpret_cast<AbilityData>(g_image.Address(0x68EDF0)),reinterpret_cast<MiscReal>(g_image.Address(0x2A4B0))};
        check(Install(),"attack and defense Detours install on the private original-byte image only");{Reload candidate;check(!candidate.Prepare(g_settings,g_labels)&&candidate.Current(),"default tooltip validator recognizes both nine-byte owned trampolines and all native statistic bindings");bool published=false;try{denyTooltipAllocation=true;published=candidate.Publish();}catch(...){published=false;}denyTooltipAllocation=false;check(published,"real tooltip native validation and label publication allocate no memory");}
        for(DWORD rva:std::array<DWORD,10>{0x3B71A0,0x3B6B70,0x3B10A0,0x90B00,0x37350,0x5DF1E0,0x3ADF0,0x64FBF0,0x68EDF0,0x2A4B0}){const BYTE byte=image[rva];image[rva]^=0xFF;Reload candidate;check(candidate.Prepare(g_settings,g_labels)!=nullptr,"each changed tooltip original setter string agent real armor ability or misc entry rejects publication");image[rva]=byte;}
        for(const auto entry:{reinterpret_cast<uintptr_t>(g_api.attack),reinterpret_cast<uintptr_t>(g_api.defense)}){Reload candidate;check(!candidate.Prepare(g_settings,g_labels),"tooltip owned-trampoline return-jump fixture prepares");auto code=reinterpret_cast<BYTE*>(entry+9);const BYTE byte=*code;DWORD protection=0,ignored=0;const bool writable=VirtualProtect(code,1,PAGE_EXECUTE_READWRITE,&protection)!=FALSE;if(writable)*code^=0xFF;check(writable&&!candidate.Current()&&!candidate.Publish(),"changed attack or defense trampoline return jumps invalidate an already prepared tooltip candidate");if(writable){*code=byte;VirtualProtect(code,1,protection,&ignored);FlushInstructionCache(GetCurrentProcess(),code,1);}}
        bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_api.attack),reinterpret_cast<PVOID>(AttackHook))==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_api.defense),reinterpret_cast<PVOID>(DefenseHook))==NO_ERROR;if(detached)detached=DetourTransactionCommit()==NO_ERROR;else DetourTransactionAbort();check(detached&&std::memcmp(image,before.data(),source.size)==0,"tooltip reload fixture restores the entire private image without executing any original Game instructions");VirtualFree(image,0,MEM_RELEASE);
    }else if(image)VirtualFree(image,0,MEM_RELEASE);if(game)FreeLibrary(game);g_image=savedImage;g_api=savedApi;g_validate=ValidateFixture;g_settings=baseline;g_labels=previousLabels;
}
int main(){
    using namespace WfeSourceTooltips;using namespace WfeSource;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_installed,"tooltips reject missing Game.dll before any hook installation");
    const auto game=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(game&&Signatures(LoadedGame()),"all tooltip, misc, ability and real-field bindings match native 1.27a without executing game code");if(game)FreeLibrary(game);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_labels=DefaultLabels();g_thread=17;g_threadId=ThreadFixture;g_installed=true;g_reloadOwner=GetCurrentThreadId();g_validate=ValidateFixture;
    g_api={reinterpret_cast<Attack>(AttackFixture),reinterpret_cast<Defense>(DefenseFixture),reinterpret_cast<SetText>(SetFixture),StringFixture,NodeFixture,reinterpret_cast<RealOut>(MoveFixture),reinterpret_cast<RealOut>(SightFixture),ReductionFixture,reinterpret_cast<AbilityData>(AbilityFixture),MiscFixture};
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(ClassFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(OwnerFixture));
    Memory::Write(g_image.Address(0x3000+0x1C),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3000+0xEC),g_image.Address(0x2100));
    auto ptr=[](auto& value){return reinterpret_cast<uintptr_t>(value.data());};
    std::array<BYTE,0x400> unit{},attack{},movement{},node{},sightNode{},war3{},player{};
    std::array<BYTE,0xA40> text{},otherText{};std::array<BYTE,0x200> attackIcon{},defenseIcon{};
    const auto u=ptr(unit),a=ptr(attack),m=ptr(movement),ai=ptr(attackIcon),di=ptr(defenseIcon);tooltip=ptr(text);
    Memory::Write(u,g_image.Address(0x3000));Memory::Write(u+0xC,1u);Memory::Write(u+0x10,2u);nodes[{1,2}]=ptr(node);Memory::Write(ptr(node)+0xC,0x2B61676Cu);
    Memory::Write(u+0x1E8,a);Memory::Write(u+0x1EC,m);Memory::Write(ai,g_image.Address(0x9912CC));Memory::Write(di,g_image.Address(0x991340));Memory::Write(ai+0x128,tooltip);Memory::Write(di+0x128,tooltip);
    Memory::Write(u+0x104,3u);Memory::Write(u+0x108,4u);nodes[{3,4}]=ptr(sightNode);
    Memory::Write(g_image.Address(0xBE4238),ptr(war3));Memory::Write(ptr(war3)+0x58,ptr(player));
    for(const auto offset:{0x84,0x90,0xA8,0x9C,0x250,0x150})Memory::Write(a+offset,2u);
    Memory::Write(a+0x88,2);Memory::Write(a+0x94,6);Memory::Write(a+0xAC,10);Memory::Write(a+0xA0,5);
    Memory::Write(a+0x8C,3);Memory::Write(a+0x98,4);Memory::Write(a+0xB0,20);Memory::Write(a+0xA4,-2);
    Memory::Write(a+0x258,600.f);Memory::Write(a+0x260,900.f);Memory::Write(a+0x158,2.f);Memory::Write(a+0x160,4.f);Memory::Write(a+0x1B0,2.f);
    Memory::Write(g_image.Address(0xBE7A08),.2f);Memory::Write(g_image.Address(0xBE7A04),5.f);Memory::Write(u+0xE0,10.f);Memory::Write(m+0x70,300.f);
    int bonus=5;float armorBonus=2,upgrade=3;auto hitAttack=[&](unsigned weapon=0){AttackHook(ai,0,u,&bonus,0xABCDE,weapon);};auto hitDefense=[&](){DefenseHook(di,0,u,&armorBonus,&upgrade);};
    hitAttack();check(attacks==1&&sets==1&&seenIcon==ai&&seenUnit==u&&seenBonus==reinterpret_cast<uintptr_t>(&bonus)&&seenContext==0xABCDE&&seenWeapon==0,"native attack runs first with every original argument preserved");
    check(seenTitle=="傷害: 12 - 22 |cFF00FF00+5|r","extended attack displays the native base range and signed bonus without double counting");
    check(seenBody.find(nativeBody)==0&&seenExtra==nativeExtra&&seenBody.find("Range: 600.000")!=std::string::npos,"upgrade/type descriptions survive and native colon labels are not duplicated");
    check(seenBody.find("0.500 |cFF00FF00+0.500|r")!=std::string::npos&&seenBody.find("2.000 |cFFFF0000-1.000|r")!=std::string::npos&&seenBody.find("100.00%")!=std::string::npos,"extended attack reports speed, interval and percentage bonus with precision");
    hitAttack();check(seenBody.find(nativeBody)==0&&seenBody.find("Range:",seenBody.find("Range:")+1)==std::string::npos,"repeated native rebuilds do not accumulate source stat lines");
    g_settings.ExtendedAttack=false;hitAttack();check(seenTitle=="傷害: 17 - 27"&&seenBody.find("攻擊間隔: 1.000")!=std::string::npos,"extended attack can be disabled while retaining detailed total stats");g_settings.ExtendedAttack=true;
    bonus=-2;hitAttack(1);check(seenTitle=="傷害: 23 - 32 |cFFFF0000-2|r"&&seenBody.find("Range: 900.000")!=std::string::npos,"secondary weapons have independent arrays and negative bonuses");bonus=5;
    Memory::Write(a+0x1B0,100.f);hitAttack();check(seenBody.find("400.00%")!=std::string::npos,"attack speed is clamped to the map-defined maximum");Memory::Write(a+0x1B0,-10.f);hitAttack();check(seenBody.find("-80.00%")!=std::string::npos,"attack speed is clamped to the map-defined minimum");Memory::Write(a+0x1B0,2.f);
    Memory::Write(a+0x158,0.f);hitAttack();check(seenBody.find("攻擊間隔")==std::string::npos&&seenBody.find("Range:")!=std::string::npos,"zero attack intervals cannot divide by zero or discard valid range stats");Memory::Write(a+0x158,2.f);
    Memory::Write(a+0xA8,0xFFFFFFFFu);hitAttack();check(seenTitle=="Native title","malformed native array counts preserve the original attack title");Memory::Write(a+0xA8,2u);
    Memory::Write(a+0xAC,INT_MAX);Memory::Write(a+0x94,INT_MAX);Memory::Write(a+0x88,INT_MAX);hitAttack();check(seenTitle.find("461168601")!=std::string::npos,"custom-map damage arithmetic uses wide intermediates without signed overflow");Memory::Write(a+0xAC,10);Memory::Write(a+0x94,6);Memory::Write(a+0x88,2);
    hitDefense();check(defenses==1&&seenIcon==di&&seenUnit==u&&seenBonus==reinterpret_cast<uintptr_t>(&armorBonus)&&seenContext==reinterpret_cast<uintptr_t>(&upgrade),"native defense runs first with both real pointers preserved");
    check(seenTitle=="防禦: 8.000 |cFF00FF00+5.000|r"&&seenBody.find("傷害減免:")!=std::string::npos&&seenBody.find("移動速度: 300.000 |cFF00FF00+100.000|r")!=std::string::npos,"extended defense includes upgrade-adjusted armor, native reduction and movement bonus");
    check(seenBody.find("視野: 1800.000")!=std::string::npos&&seenBody.find("魔法抗性: 0.00%")!=std::string::npos,"valid sight fields and zero magic resistance are reported accurately");
    g_settings.ExtendedDefense=false;hitDefense();check(seenTitle=="防禦: 13.000"&&std::fabs(seenArmor-13)<.001f&&seenBody.find("移動速度: 400.000")!=std::string::npos,"normal defense uses the same native total armor as Warcraft's tooltip");g_settings.ExtendedDefense=true;
    Memory::Write(u+0x20,8u);hitDefense();check(seenTitle=="Native title"&&seenBody.find("傷害減免:")==std::string::npos,"invulnerable units keep the native invulnerability title");Memory::Write(u+0x20,0u);
    Memory::Write(m+0x7C,1u);auto before=moves;hitDefense();check(moves==before&&seenBody.find("-300.000")!=std::string::npos,"immobile movement state bypasses native speed access and reports zero");Memory::Write(m+0x7C,0u);
    Memory::Write(u+0x104,0xFFFFFFFFu);before=sights;hitDefense();check(sights==before&&seenBody.find("視野:")==std::string::npos,"missing sight nodes never enter the unguarded native real accessor");Memory::Write(u+0x104,3u);
    Memory::Write(ptr(player)+0x20,uint8_t{2});Memory::Write(u+0x20,0x400u);Memory::Write(a+0x244,500.f);hitDefense();check(seenBody.find("視野: 550.000")!=std::string::npos,"neutral restricted units use the original range plus 50 sight cap");Memory::Write(a+0x244,0.f);hitDefense();check(seenBody.find("視野: 250.000")!=std::string::npos,"restricted units without an attack use the original 250 sight cap");Memory::Write(ptr(player)+0x20,uint8_t{0});Memory::Write(u+0x20,0u);
    Memory::Write(u+0x5C,0x20u);hitDefense();check(miscCalls==1&&seenBody.find("視野: 300.000")!=std::string::npos,"dying units apply the map's native DyingRevealRadius setting");Memory::Write(u+0x5C,0u);
    std::array<std::array<BYTE,0x90>,3> ability{},definition{},abilityNode{},data{};std::array<std::array<BYTE,0xD0>,3> levels{};
    for(uint32_t i=0;i<3;++i){nodes[{10+i,20+i}]=ptr(abilityNode[i]);Memory::Write(ptr(abilityNode[i])+0x54,ptr(ability[i]));Memory::Write(ptr(ability[i])+0x54,ptr(definition[i]));Memory::Write(ptr(definition[i])+0x30,i==2?0x41497372u:0x41496464u);Memory::Write(ptr(ability[i])+0x34,0x41303030u+i);abilities[0x41303030u+i]=ptr(data[i]);Memory::Write(ptr(data[i])+0x3C,2u);Memory::Write(ptr(data[i])+0x54,ptr(levels[i]));Memory::Write(ptr(ability[i])+0x50,1u);if(i<2){Memory::Write(ptr(ability[i])+0x24,11u+i);Memory::Write(ptr(ability[i])+0x28,21u+i);}}
    Memory::Write(u+0x1DC,10u);Memory::Write(u+0x1E0,20u);Memory::Write(ptr(levels[0])+0x68+0x30,.8f);Memory::Write(ptr(levels[1])+0x68+0x30,.5f);Memory::Write(ptr(levels[2])+0x68+0x24,.25f);
    hitDefense();check(seenBody.find("魔法抗性: 70.00%")!=std::string::npos,"custom ability IDs resolve their own levels and combine stacked factors with resistance");
    Memory::Write(ptr(levels[0])+0x68+0x30,0.f);hitDefense();
    check(seenBody.find("魔法抗性: 100.00%")!=std::string::npos,"a zero magic damage multiplier remains full resistance when followed by other multipliers");
    Memory::Write(ptr(levels[0])+0x68+0x30,.8f);Memory::Write(ptr(levels[1])+0x68+0x30,0.f);hitDefense();
    check(seenBody.find("魔法抗性: 100.00%")!=std::string::npos,"a zero magic damage multiplier remains full resistance when preceded by another multiplier");
    Memory::Write(ptr(ability[0])+0x24,0xFFFFFFFFu);Memory::Write(ptr(levels[0])+0x68+0x30,0.f);hitDefense();
    check(seenBody.find("魔法抗性: 100.00%")!=std::string::npos,"a single zero magic damage multiplier is distinguished from no resistance ability");
    Memory::Write(ptr(ability[0])+0x24,11u);Memory::Write(ptr(levels[0])+0x68+0x30,.8f);Memory::Write(ptr(levels[1])+0x68+0x30,.5f);
    Memory::Write(ptr(ability[2])+0x24,10u);Memory::Write(ptr(ability[2])+0x28,20u);hitDefense();check(seenBody.find("70.00%")!=std::string::npos,"cyclic ability lists terminate without repeating resistance factors");Memory::Write(ptr(ability[2])+0x24,0xFFFFFFFFu);
    Memory::Write(ptr(ability[0])+0x50,2u);hitDefense();check(seenBody.find("魔法抗性: 62.50%")!=std::string::npos,"out-of-range ability levels are ignored without dereferencing their data");Memory::Write(ptr(ability[0])+0x50,1u);
    g_settings.MagicResistance=false;hitDefense();check(seenBody.find("魔法抗性:")==std::string::npos&&seenBody.find("視野:")!=std::string::npos,"magic resistance switch leaves other defense details enabled");g_settings.MagicResistance=true;
    g_labels["DAMAGE"]="自訂傷害";g_labels["MAGIC_RESIST"]="Custom resistance";hitAttack();check(seenTitle.find("自訂傷害:")==0,"imported localisation labels are used in attack titles");hitDefense();check(seenBody.find("Custom resistance:")!=std::string::npos,"imported localisation labels are used in defense details");
    g_labels["DAMAGE"]="傷害: ";g_labels["ARMOUR"]="防禦:\t";hitAttack();check(seenTitle.find("傷害: ")==0&&seenTitle.find("::")==std::string::npos,"legacy damage labels retain exactly one colon");hitDefense();check(seenTitle.find("防禦: ")==0&&seenTitle.find("::")==std::string::npos,"legacy armor labels retain exactly one colon");g_labels=DefaultLabels();
    nativeBody=std::string(1024,'X');hitAttack();check(seenBody==nativeBody&&seenExtra==nativeExtra,"a full native tooltip keeps every original byte and skips lines that do not fit");nativeBody="Native upgrade description";
    {
        auto nextUnit=unit,nextMovement=movement;std::array<BYTE,0x400> nextNode{};
        nestedTooltipUnit=ptr(nextUnit);Memory::Write(nestedTooltipUnit+0xC,1000u);Memory::Write(nestedTooltipUnit+0x10,2000u);
        Memory::Write(ptr(nextNode)+0xC,0x2B61676Cu);nodes[{1000,2000}]=ptr(nextNode);
        Memory::Write(ptr(nextMovement)+0x70,600.f);Memory::Write(nestedTooltipUnit+0x1EC,ptr(nextMovement));
        onMove=[](){float nextBonus=2,nextUpgrade=3;DefenseHook(seenIcon,0,nestedTooltipUnit,&nextBonus,&nextUpgrade);};
        before=sets;hitDefense();
        check(sets==before,"a newer valid unit with identical native tooltip text cancels the obsolete outer repaint");
        nodes.erase({1000,2000});nestedTooltipUnit=0;
    }
    {const auto beforeSight=sights;onMove=[](){Memory::Write(nodes[{1,2}]+0x20,1u);};hitDefense();
     check(sights==beforeSight,"unit retirement inside movement lookup cancels later native sight queries");Memory::Write(ptr(node)+0x20,0u);}
    for(auto callback:std::array<void(**)(),9>{&onNode,&onClass,&onString,&onReduction,&onAbility,&onMove,&onSight,&onOwner,&onMisc}){
        queriesAtRetirement=0;before=sets;Memory::Write(u+0x5C,0x20u);*callback=RetireCurrentUnit;hitDefense();
        check(queriesAtRetirement&&nativeQueries==queriesAtRetirement&&sets==before,"each defense native query cancels all remaining queries and text writes after unit retirement");
        *callback=nullptr;Memory::Write(ptr(node)+0x20,0u);Memory::Write(u+0x5C,0u);
    }
    {before=sets;queriesAtRetirement=0;onString=RetireCurrentUnit;hitAttack();
     check(queriesAtRetirement&&nativeQueries==queriesAtRetirement&&sets==before,"attack localization retirement stops subsequent speed queries and text writes");Memory::Write(ptr(node)+0x20,0u);}
    {
        std::array<BYTE,0x400> successorNode{};Memory::Write(ptr(successorNode)+0xC,0x2B61676Cu);nodes[{1000,2000}]=ptr(successorNode);
        onDefense=[](){Memory::Write(seenUnit+0xC,1000u);Memory::Write(seenUnit+0x10,2000u);};before=sets;hitDefense();
        check(sets==before,"native original unit replacement cannot turn an old defense request into ownership of its successor");
        Memory::Write(u+0xC,1u);Memory::Write(u+0x10,2u);nodes.erase({1000,2000});
    }
    {
        std::array<BYTE,0x400> nextWorld{};
        for(bool attackRequest:{false,true})for(auto next:std::array<uintptr_t,2>{0,ptr(nextWorld)}){
            replacementWorld=next;const auto beforeQueries=nativeQueries;before=sets;
            auto replace=[](){Memory::Write(g_image.Address(0xBE4238),replacementWorld);};
            if(attackRequest){onAttack=replace;hitAttack();}else {onDefense=replace;hitDefense();}
            check(nativeQueries==beforeQueries&&sets==before,"original attack or defense world replacement cancels the old request before any source query");
            Memory::Write(g_image.Address(0xBE4238),ptr(war3));
        }
        replacementWorld=0;
    }
    replaceIcon=di;replacement=ptr(otherText);before=sets;hitDefense();check(sets==before,"native callbacks replacing a tooltip invalidate the pending source update");replaceIcon=0;Memory::Write(di+0x128,tooltip);
    recurse=true;before=sets;hitDefense();check(sets==before&&!g_painting,"a nested native tooltip rebuild cancels obsolete outer painting without recursion");recurse=false;
    before=sets;thread=18;hitAttack();hitDefense();check(sets==before,"foreign-thread rebuilds only execute original native behavior");thread=17;
    g_settings.DetailedAttack=false;g_settings.DetailedDefense=false;before=sets;hitAttack();hitDefense();check(sets==before,"both master switches leave original tooltips untouched");g_settings.DetailedAttack=true;g_settings.DetailedDefense=true;
    Memory::Write(ptr(node)+0x20,1u);before=sets;hitAttack();hitDefense();check(sets==before,"retired unit nodes cannot be rendered");Memory::Write(ptr(node)+0x20,0u);
    Memory::Write(ai,g_image.Address(0x991340));before=sets;hitAttack();check(sets==before,"a different native icon class is never repurposed");Memory::Write(ai,g_image.Address(0x9912CC));
    NativeText();std::memset(reinterpret_cast<void*>(tooltip+0x224),'X',0x401);PaintAttack(ai,u,&bonus,0);check(sets==before,"unterminated native buffers are rejected without unbounded reads");
    {const auto oldSettings=g_settings;const auto oldLabels=g_labels;auto target=g_settings;target.ExtendedAttack=false;target.DetailedDefense=false;auto labels=DefaultLabels();labels["DAMAGE"]="Reloaded damage";Reload candidate;const auto beforeSets=sets;
     check(!candidate.Prepare(target,labels)&&candidate.Current()&&g_labels==oldLabels&&sets==beforeSets,"tooltip reload prepares complete settings and translations without touching native tooltip text");
     check(candidate.Publish()&&g_labels["DAMAGE"]=="Reloaded damage"&&!g_settings.ExtendedAttack&&!g_settings.DetailedDefense&&sets==beforeSets,"tooltip reload publishes localized labels and independent attack defense switches together");
     hitAttack();const bool translated=seenTitle=="Reloaded damage: 17 - 27";hitDefense();check(translated&&std::string(reinterpret_cast<const char*>(tooltip+0x124))=="Native title","the next native tooltip updates consume translated attack settings and restore disabled defense content");g_settings=oldSettings;g_labels=oldLabels;}
    ReloadChecks(check,hitAttack,hitDefense);
    check(Install(),"real Detours install on first-party attack and defense fixture functions");
    auto attackCall=reinterpret_cast<Attack>(AttackFixture);auto defenseCall=reinterpret_cast<Defense>(DefenseFixture);bool abi=true;
    for(unsigned i=0;i<1000;++i){const auto oldA=attacks,oldD=defenses;attackCall(ai,u,&bonus,0xBEEF,i%2);abi=abi&&attacks==oldA+1&&seenContext==0xBEEF&&seenWeapon==i%2;defenseCall(di,u,&armorBonus,&upgrade);abi=abi&&defenses==oldD+1&&seenContext==reinterpret_cast<uintptr_t>(&upgrade);}
    check(abi,"1000 attack and defense calls preserve thiscall registers, real pointers and stack cleanup");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_api.attack),reinterpret_cast<PVOID>(AttackHook));DetourDetach(reinterpret_cast<PVOID*>(&g_api.defense),reinterpret_cast<PVOID>(DefenseHook));check(DetourTransactionCommit()==NO_ERROR,"tooltip fixtures detach cleanly");}
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

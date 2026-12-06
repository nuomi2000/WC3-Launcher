#include "../../dllloader/dllloader/AssistSourceRangeQueries.cpp"
#include <iostream>
#include <limits>
#include <vector>
#include <thread>
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceRangeQueries;
GameImage image;std::array<std::array<uint8_t,0x500>,14> objects{};
uintptr_t Obj(unsigned n){return reinterpret_cast<uintptr_t>(objects[n].data());}
uintptr_t ui=0;DWORD thread=0;bool inGame=true,visible=true,args=true,reentrant=false;
unsigned calls=0,trigger=0,action=0,lastStage=0;float sight=1800,dying=500;
uint32_t abilityClass=0x41487462,id=0x41303031;
bool InGame(){return inGame;}uintptr_t Ui(){return ui;}DWORD WINAPI Thread(){return GetCurrentThreadId();}
void Touch(unsigned stage){
    ++calls;lastStage=stage;if(stage!=trigger)return;trigger=0;const auto mode=action;
    if(mode==1)Leaving();
    if(mode==2){Leaving();Entered();}
    if(mode==3)ui=Obj(11);
    if(mode==4)Memory::Write(Obj(3)+0xC,99u);
    if(mode==5)Memory::Write(Obj(2)+0x1D8,Obj(12));
    if(mode==6)Memory::Write(image.Address(0xBE4238),Obj(13));
    if(mode==7)Memory::Write(Obj(1)+0x30,uint8_t{1});
    if(mode==8)Memory::Write(Obj(3)+0x58,1u);
    if(mode==9)Memory::Write(Obj(6)+0x50,1u);
    if(mode==10)Memory::Write(Obj(6)+0xC,99u);
    if(mode==11)Memory::Write(Obj(7)+0x20,1u);
    if(mode==12)Memory::Write(Obj(8)+0x54,Obj(13));
    if(mode==13)Memory::Write(Obj(8)+0x3C,0u);
    if(mode==14)Memory::Write(Obj(3)+0x104,99u);
    if(mode==15)Memory::Write(Obj(4)+0x20,1u);
    if(mode==16){Geometry output;reentrant=!Attack(Obj(3),output)&&!Sight(Obj(3),output)&&!Spell(Obj(3),id,output);}
}
uintptr_t __fastcall Lookup(uint32_t low,uint32_t high){
    args=args&&high==2;if(low==1){Touch(1);return Obj(4);}if(low==3){Touch(3);return Obj(5);}if(low==5){Touch(6);return Obj(7);}return 0;
}
uint32_t __fastcall Visible(uintptr_t unit,uintptr_t,uint32_t slot,uint32_t flags,uint32_t mask){args=args&&unit==Obj(3)&&slot==0&&flags==0&&mask==4;Touch(2);return visible?1:0;}
void __fastcall SightValue(uintptr_t field,uintptr_t,float* result){args=args&&field==Obj(3)+0xFC;Touch(4);*result=sight;}
uintptr_t __fastcall FindAbility(uintptr_t unit,uintptr_t,uint32_t rawId,int a,int b,int c,int d){args=args&&unit==Obj(3)&&rawId==id&&!a&&b==1&&c==1&&d==1;Touch(5);return Obj(6);}
uintptr_t __fastcall Definition(uint32_t rawId,uintptr_t){args=args&&rawId==id;Touch(7);return Obj(8);}
float* __fastcall MiscValue(float* result,const char* section,const char* key,unsigned index){args=args&&std::strcmp(section,"Misc")==0&&std::strcmp(key,"DyingRevealRadius")==0&&!index;Touch(9);*result=dying;return result;}
uint32_t Class(const GameImage&,uintptr_t ability){args=args&&ability==Obj(6);Touch(8);return abilityClass;}
void Setup(){
    Reset();for(auto& a:objects)a.fill(0);ui=Obj(0);thread=GetCurrentThreadId();inGame=visible=args=true;reentrant=false;
    calls=trigger=action=lastStage=0;sight=1800;dying=500;abilityClass=0x41487462;
    g_image=image;g_thread=thread;g_host={InGame,Ui,Thread,Class};g_initialized=true;
    g_api={Lookup,reinterpret_cast<WfeSourceRangeQueries::Visible>(Visible),reinterpret_cast<RealOut>(SightValue),reinterpret_cast<Ability>(FindAbility),reinterpret_cast<WfeSourceRangeQueries::Definition>(Definition),MiscValue};
    Memory::Write(ui,image.Address(0x98C3EC));Memory::Write(ui+0xB8,9u);
    Memory::Write(image.Address(0xBE4238),Obj(10));Memory::Write(Obj(10)+0x28,uint16_t{0});Memory::Write(Obj(10)+0x58,Obj(1));
    Memory::Write(Obj(1)+0x34,Obj(2));Memory::Write(Obj(2)+0x10,1u);Memory::Write(Obj(2)+0x1D8,Obj(3));
    Memory::Write(Obj(3),image.Address(0xA4A704));Memory::Write(Obj(3)+0xC,1u);Memory::Write(Obj(3)+0x10,2u);
    Memory::Write(Obj(3)+0x104,3u);Memory::Write(Obj(3)+0x108,2u);
    Memory::Write(Obj(3)+0x284,123.f);Memory::Write(Obj(3)+0x288,-456.f);Memory::Write(Obj(3)+0x28C,78.f);
    Memory::Write(Obj(3)+0x1E8,Obj(9));Memory::Write(Obj(9)+0x250,1u);Memory::Write(Obj(9)+0x258,600.f);
    Memory::Write(Obj(4)+0xC,0x2B61676Cu);Memory::Write(Obj(7)+0xC,0x2B61676Cu);
    Memory::Write(Obj(6),uintptr_t{0x12345678});Memory::Write(Obj(6)+0xC,5u);Memory::Write(Obj(6)+0x10,2u);Memory::Write(Obj(6)+0x34,id);
    Memory::Write(Obj(8)+0x3C,3u);Memory::Write(Obj(8)+0x54,Obj(12));
    Memory::Write(Obj(12)+0x18,800.f);Memory::Write(Obj(12)+0x1C,250.f);Memory::Write(Obj(12)+0x20,1000.f);
    Memory::Write(Obj(12)+0x68+0x18,900.f);Memory::Write(Obj(12)+0x68+0x1C,350.f);Entered();
}
bool CopyImage(HMODULE source,GameImage& destination){
    const auto base=reinterpret_cast<uintptr_t>(source);const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);const DWORD size=nt->OptionalHeader.SizeOfImage;
    auto copy=static_cast<BYTE*>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!copy)return false;
    size_t offset=0;
    while(offset<size){MEMORY_BASIC_INFORMATION info{};if(!VirtualQuery(reinterpret_cast<void*>(base+offset),&info,sizeof(info)))return false;
        const auto length=(std::min)(size-offset,info.RegionSize-(base+offset-reinterpret_cast<uintptr_t>(info.BaseAddress)));
        if(info.State==MEM_COMMIT&&!(info.Protect&(PAGE_GUARD|PAGE_NOACCESS)))std::memcpy(copy+offset,reinterpret_cast<void*>(base+offset),length);offset+=length;}
    const auto reloc=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];const uint32_t delta=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(copy)-base);
    size_t at=reloc.VirtualAddress,end=at+reloc.Size;
    while(at+sizeof(IMAGE_BASE_RELOCATION)<=end){const auto block=reinterpret_cast<const IMAGE_BASE_RELOCATION*>(copy+at);
        if(block->SizeOfBlock<sizeof(*block)||at+block->SizeOfBlock>end)return false;const auto entries=reinterpret_cast<const WORD*>(block+1);
        for(unsigned i=0;i<(block->SizeOfBlock-sizeof(*block))/2;++i){const auto kind=entries[i]>>12;const auto rva=block->VirtualAddress+(entries[i]&0xFFF);
            if(kind==IMAGE_REL_BASED_HIGHLOW&&rva+4<=size)*reinterpret_cast<uint32_t*>(copy+rva)+=delta;else if(kind!=IMAGE_REL_BASED_ABSOLUTE)return false;}at+=block->SizeOfBlock;}
    destination={reinterpret_cast<uintptr_t>(copy),size};return FlushInstructionCache(GetCurrentProcess(),copy,size)!=FALSE;
}
}
namespace WfeSourceWindow {bool InGame(){return Fixture::InGame();}uintptr_t GameUi(){return Fixture::Ui();}}
int main(){
    using namespace Fixture;unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&CopyImage(original,image),"range queries inspect a private relocated native image without executing supplied instructions");if(!image.base)return 1;
    const std::vector<BYTE> baseline(reinterpret_cast<BYTE*>(image.base),reinterpret_cast<BYTE*>(image.base)+image.size);
    check(Signatures(image),"1.27a range query native lookup visibility real-out ability definition and miscellaneous ABIs match");
    for(const auto rva:{0x37350u,0xA4A800u,0x6516E0u,0x6516E6u,0x651754u,0x65175Cu,0x3ADF0u,0x3ADFDu,0x3AE57u,0x46F440u,0x46F485u,0x68EDF0u,0x68EE1Bu,0x2A4B0u}){
        const auto byte=Memory::Value<BYTE>(image.Address(rva));Memory::Write(image.Address(rva),BYTE(byte^0x80));
        check(Initialize(image,true)!=nullptr&&!g_initialized&&!g_api.lookup&&!g_image.base,"damaged range-query ABI rejects all native bindings before state changes");Memory::Write(image.Address(rva),byte);
    }
    check(!Initialize({},false)&&!g_initialized,"disabled queries install no hooks and require no native image");
    {Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!Initialize(image,true),"range-query bindings participate in whole-runtime initialization");batch.Cancel();check(!g_initialized&&!g_image.base&&!g_api.ability,"runtime rollback clears all range-query bindings without native execution");}
    Geometry result;Setup();check(Attack(Obj(3),result)&&result.x==123&&result.y==-456&&result.z==78&&result.size==1564&&args,"ranged attack conversion and current unit world coordinates match original");
    bool melee=true;for(float radius:{0.f,150.f,151.f,-1.f,9000.f}){Memory::Write(Obj(9)+0x258,radius);const auto clamped=(std::clamp)(radius,0.f,8192.f);melee=melee&&Attack(Obj(3),result)&&result.size==clamped*(clamped>150.f?2.5f:3.f)+64.f;}
    check(melee,"melee threshold zero range negative clamp and 8192 upper clamp preserve original attack sizing");
    Setup();check(Sight(Obj(3),result)&&result.size==4500&&args,"sight reads the registered native real field and original 2.5 conversion");
    Memory::Write(Obj(1)+0x20,uint8_t{2});Memory::Write(Obj(3)+0x20,0x400u);Memory::Write(Obj(9)+0x244,600.f);
    check(Sight(Obj(3),result)&&result.size==1625,"burrowed limited vision uses attack range plus fifty before circle conversion");
    Memory::Write(Obj(9)+0x244,0.f);check(Sight(Obj(3),result)&&result.size==625,"limited vision zero attack range falls back to 250");
    Setup();Memory::Write(Obj(3)+0x5C,0x20u);check(Sight(Obj(3),result)&&result.size==1250&&args,"dying reveal radius is read from native map settings instead of a fixed guess");
    Setup();check(Spell(Obj(3),id,result)&&result.size==625&&args,"spell AoE uses current selected-unit ability and current object data");
    Memory::Write(Obj(6)+0x50,1u);check(Spell(Obj(3),id,result)&&result.size==875,"ability level changes are read freshly without cached ability pointers");
    Memory::Write(Obj(6)+0x50,0u);abilityClass=0x4145626C;check(Spell(Obj(3),id,result)&&result.size==2500,"blink uses DataA range rather than ordinary AoE");
    abilityClass=0x41487462;Memory::Write(Obj(12)+0x1C,0.f);check(Spell(Obj(3),id,result)&&result.size==2000,"zero AoE falls back to the ability cast range");
    bool special=true;for(uint32_t raw:{0u,0x41736569u,0x41486572u,0x416D6169u,0x41706974u,0x4173656Cu,0x41736964u,0x41737564u}){Setup();special=special&&!Spell(Obj(3),raw,result)&&!calls;}
    check(special,"shop hero-build select and inventory controls never become spell indicators");
    for(unsigned query=0;query<3;++query){
        Setup();visible=false;check(!(query==0?Attack(Obj(3),result):query==1?Sight(Obj(3),result):Spell(Obj(3),id,result))&&lastStage==2&&!result.size,"native visibility refuses hidden-unit range data before other queries");
    }
    bool lifetime=true;
    for(unsigned query=0;query<3;++query)for(unsigned stage:{1u,2u,3u,4u,5u,6u,7u,8u,9u})for(unsigned mode:{1u,2u,3u,4u,5u,6u,7u,8u,15u}){
        if(query==0&&stage>2)continue;if(query==1&&(stage==5||stage==6||stage==7||stage==8))continue;if(query==2&&(stage==3||stage==4||stage==9))continue;
        Setup();if(stage==9)Memory::Write(Obj(3)+0x5C,0x20u);trigger=stage;action=mode;
        const auto ok=query==0?Attack(Obj(3),result):query==1?Sight(Obj(3),result):Spell(Obj(3),id,result);
        lifetime=lifetime&&!ok&&!trigger&&!result.size&&!g_busy;
    }
    check(lifetime,"every native query boundary rejects map generations world roots player identities selected-unit reuse and retired agent nodes");
    bool abilityLifetime=true;
    for(unsigned stage:{6u,7u,8u})for(unsigned mode:{9u,10u,11u}){Setup();trigger=stage;action=mode;abilityLifetime=abilityLifetime&&!Spell(Obj(3),id,result)&&!result.size;}
    for(unsigned mode:{12u,13u}){Setup();trigger=8;action=mode;abilityLifetime=abilityLifetime&&!Spell(Obj(3),id,result)&&!result.size;}
    check(abilityLifetime,"ability tag level live node and level-table changes cancel stale AoE reads");
    Setup();trigger=4;action=14;check(!Sight(Obj(3),result)&&!result.size,"sight field replacement inside native real lookup cancels the output");
    Setup();Memory::Write(Obj(3)+0x5C,0x20u);trigger=9;action=14;check(!Sight(Obj(3),result)&&!result.size,"sight field replacement inside dying reveal lookup also cancels the output");
    bool recursion=true;for(unsigned stage:{1u,2u,5u,6u,7u,8u}){Setup();trigger=stage;action=16;recursion=recursion&&Spell(Obj(3),id,result)&&reentrant&&!g_busy&&args;}
    check(recursion,"all spell native callbacks reject reentrant range queries and release the guard");
    bool malformed=true;
    for(unsigned mode=0;mode<12;++mode){Setup();
        if(mode==0)Memory::Write(Obj(2)+0x10,13u);if(mode==1)Memory::Write(Obj(2)+0x10,0u);if(mode==2)Memory::Write(Obj(3)+0xC,0xFFFFFFFFu);
        if(mode==3)Memory::Write(Obj(3)+0x1E8,uintptr_t{0});if(mode==4)Memory::Write(Obj(9)+0x250,3u);if(mode==5)Memory::Write(Obj(9)+0x258,std::numeric_limits<float>::quiet_NaN());
        if(mode==6)Memory::Write(Obj(3)+0x284,std::numeric_limits<float>::infinity());if(mode==7)Memory::Write(Obj(3)+0x58,16u);if(mode==8)Memory::Write(ui+0xB8,0u);
        if(mode==9)g_thread+=1;if(mode==10)inGame=false;if(mode==11)Memory::Write(Obj(1)+0x30,uint8_t{16});
        malformed=malformed&&!Attack(Obj(3),result)&&!result.size;}
    check(malformed,"malformed selection identity owner root thread and nonfinite geometry never produce an attack image");
    bool badSpell=true;for(unsigned mode=0;mode<7;++mode){Setup();if(mode==0)Memory::Write(Obj(8)+0x3C,4097u);if(mode==1)Memory::Write(Obj(6)+0x50,3u);
        if(mode==2)Memory::Write(Obj(8)+0x54,uintptr_t{0});if(mode==3)Memory::Write(Obj(12)+0x1C,-1.f);if(mode==4)Memory::Write(Obj(12)+0x1C,std::numeric_limits<float>::infinity());
        if(mode==5)abilityClass=0;if(mode==6)Memory::Write(Obj(6)+0x34,0u);badSpell=badSpell&&!Spell(Obj(3),id,result)&&!result.size;}
    check(badSpell,"unreadable oversized missing or invalid spell level data stops before image creation");
    Setup();const auto beforeCalls=calls;bool foreign=false;std::thread worker([&]{Geometry other;foreign=!Attack(Obj(3),other)&&!Sight(Obj(3),other)&&!Spell(Obj(3),id,other);});worker.join();
    check(foreign&&calls==beforeCalls,"foreign-thread queries never call native game APIs");
    Setup();bool abi=true;for(unsigned i=0;i<10000;++i){uintptr_t before=0,after=0;__asm mov before,esp
        const bool a=Attack(Obj(3),result),b=Sight(Obj(3),result),c=Spell(Obj(3),id,result);__asm mov after,esp
        abi=abi&&a&&b&&c&&before==after&&args;}
    check(abi,"10000 first-party query cycles preserve fastcall and thiscall ECX EDX ret4 ret12 ret20 ABI stack balance");
    Setup();bool cycles=true;for(unsigned i=0;i<128;++i){cycles=cycles&&Attack(Obj(3),result)&&Sight(Obj(3),result)&&Spell(Obj(3),id,result);Leaving();cycles=cycles&&!Attack(Obj(3),result)&&!Sight(Obj(3),result)&&!Spell(Obj(3),id,result);Entered();}
    check(cycles,"128 map lifecycles clear all query activity without retaining units or abilities");
    Reset();Memory::Write(image.Address(0xBE4238),*reinterpret_cast<const uintptr_t*>(baseline.data()+0xBE4238));
    check(std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0,"private native instructions and globals are unchanged after range-query fixtures");
    if(original)FreeLibrary(original);VirtualFree(reinterpret_cast<void*>(image.base),0,MEM_RELEASE);return failures?1:0;
}

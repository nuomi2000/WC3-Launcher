// Only first-party callbacks execute. Original Game/WFE code supplies ABI bytes.
#include "../../dllloader/dllloader/AssistSourceAllyAbilities.cpp"
#include <iostream>
#include <vector>
#include <cstring>
#include <limits>
namespace Fixture {
using namespace WfeSource;
using namespace WfeSourceAllyAbilities;
GameImage image;
std::array<std::array<uintptr_t,0x500/4>,12> objects{};
uintptr_t Obj(unsigned i){return reinterpret_cast<uintptr_t>(objects[i].data());}
uintptr_t ui=0;bool inGame=true,hidden=false,replay=false,nativeVisible=false;DWORD thread=0;
unsigned gateCalls=0,entryCalls=0,dispatchCalls=0,abilityCalls=0,lookupCalls=0;
uintptr_t seenUnit=0,seenAbility=0;uint32_t seenId=0,specialId=0;int seenIndex=-1;
int action=0,trigger=0;bool args=true;
bool InGame(){return inGame;}uintptr_t Ui(){return ui;}bool Hidden(){return hidden;}DWORD WINAPI Thread(){return thread;}
void Callback(int stage){
    if(stage!=trigger)return;const auto a=action;action=trigger=0;
    if(a==1)Leaving();
    if(a==2){Leaving();Entered();}
    if(a==3)Retire(ui+0xB4);
    if(a==4)Memory::Write(Obj(1)+0xC,99u);
    if(a==5)ui=Obj(11);
    if(a==6)Memory::Write(Obj(9)+0xC,99u);
    if(a==7)Memory::Write(Obj(10)+8,0x777u);
    if(a==8)Memory::Write(Obj(6)+0x20,1u);
    if(a==9)Memory::Write(Obj(3)+0x38,uintptr_t{0});
    if(a==10)Memory::Write(Obj(4)+0x30,uint8_t{7});
    if(a==11)args=args&&GateHook(Obj(1),0)==77&&FirstHook(Obj(1),Obj(9))==91&&SecondHook(Obj(1),Obj(9))==92;
}
uintptr_t __fastcall LookupProbe(uint32_t low,uint32_t high){
    ++lookupCalls;
    if(low==11&&high==22){Callback(1);return Obj(6);}
    if(low==31&&high==32){Callback(4);return Obj(7);}
    if(low==41&&high==42){Callback(5);return Obj(8);}
    return 0;
}
int __cdecl ReplayProbe(){Callback(2);return replay;}
int __fastcall OwnerProbe(uintptr_t unit,uintptr_t){args=args&&unit==Obj(1);Callback(3);return Memory::Value<int>(unit+0x58);}
uintptr_t __fastcall AbilityProbe(uintptr_t unit,uintptr_t,uint32_t id,int a,int b,int c,int d){
    ++abilityCalls;args=args&&unit==Obj(1)&&a==0&&b==1&&c==1&&d==1;Callback(6);return id==specialId?Obj(9):0;
}
uint32_t __fastcall VisibleProbe(uintptr_t unit,uintptr_t){args=args&&unit==Obj(1);Callback(7);return nativeVisible;}
void __fastcall DispatchFirst(uintptr_t unit,uintptr_t,uint32_t id){++dispatchCalls;seenUnit=unit;seenId=id;seenIndex=0;Callback(8);}
void __fastcall DispatchSecond(uintptr_t unit,uintptr_t,uint32_t id){++dispatchCalls;seenUnit=unit;seenId=id;seenIndex=1;Callback(8);}
__declspec(noinline) uint32_t __fastcall NativeGate(uintptr_t unit,uintptr_t){++gateCalls;seenUnit=unit;return 77;}
__declspec(noinline) uint32_t __fastcall NativeFirst(uintptr_t unit,uintptr_t ability){++entryCalls;seenUnit=unit;seenAbility=ability;return 91;}
__declspec(noinline) uint32_t __fastcall NativeSecond(uintptr_t unit,uintptr_t ability){++entryCalls;seenUnit=unit;seenAbility=ability;return 92;}
void Setup(){
    Reset();for(auto& object:objects)object.fill(0);
    ui=Obj(0);thread=GetCurrentThreadId();inGame=true;hidden=replay=nativeVisible=false;
    action=trigger=0;gateCalls=entryCalls=dispatchCalls=abilityCalls=lookupCalls=0;seenUnit=seenAbility=seenId=specialId=0;seenIndex=-1;args=true;
    g_image=image;g_host={InGame,Ui,Thread};g_thread=thread;g_hidden=Hidden;g_initialized=true;
    g_gate=reinterpret_cast<Predicate>(NativeGate);g_entries={NativeFirst,NativeSecond};g_dispatch={reinterpret_cast<Dispatch>(DispatchFirst),reinterpret_cast<Dispatch>(DispatchSecond)};
    g_visible=reinterpret_cast<Predicate>(VisibleProbe);g_lookup=LookupProbe;g_owner=reinterpret_cast<Owner>(OwnerProbe);g_replay=ReplayProbe;g_ability=reinterpret_cast<Ability>(AbilityProbe);
    for(const auto root:{ui,Obj(11)}){Memory::Write(root,image.Address(0x98C3EC));Memory::Write(root+0xB8,9u);}
    Memory::Write(image.Address(0xBE4238),Obj(2));Memory::Write(Obj(1),image.Address(0xA4A704));
    Memory::Write(Obj(1)+0xC,11u);Memory::Write(Obj(1)+0x10,22u);Memory::Write(Obj(1)+0x20,2u);Memory::Write(Obj(1)+0x28,1u);Memory::Write(Obj(1)+0x58,1u);
    Memory::Write(Obj(2)+0x28,uint16_t{0});Memory::Write(Obj(2)+0x2A,uint16_t{3});Memory::Write(Obj(2)+0x58,Obj(3));Memory::Write(Obj(2)+0x5C,Obj(4));Memory::Write(Obj(2)+0x64,Obj(3));
    Memory::Write(Obj(3)+0x38,Obj(5));Memory::Write(Obj(3)+0xF8,31u);Memory::Write(Obj(3)+0xFC,32u);
    Memory::Write(Obj(4)+0x30,uint8_t{1});Memory::Write(Obj(5)+0x40,41u);Memory::Write(Obj(5)+0x44,42u);
    Memory::Write(Obj(6)+0xC,0x2B61676Cu);Memory::Write(Obj(8)+0x78,2u);
    Memory::Write(Obj(9),image.Address(0xA4A700));Memory::Write(Obj(9)+0xC,51u);Memory::Write(Obj(9)+0x10,52u);Memory::Write(Obj(9)+0x1BC,Obj(10));Memory::Write(Obj(10)+8,0xD00F3u);
    Entered();
}
bool Empty(){return !g_initialized&&!g_active&&!g_busy&&!g_thread&&!g_epoch&&!g_retiredUi&&!g_image.base&&!g_gate&&!g_visible&&!g_entries[0]&&!g_entries[1]&&!g_dispatch[0]&&!g_dispatch[1]&&!g_lookup&&!g_ability&&!g_replay&&!g_owner&&!g_hidden;}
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
    using namespace Fixture;unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';if(!ok)++failures;};
    const auto actual=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(actual&&CopyImage(actual,image),"ally ABI uses only a private relocated copy of supplied 1.27a instructions");if(!image.base)return 1;
    const std::vector<BYTE> baseline(reinterpret_cast<BYTE*>(image.base),reinterpret_cast<BYTE*>(image.base)+image.size);
    check(Signatures(image),"all three ally callbacks and their native helpers match supplied 1.27a calling conventions");
    WfeSettings settings;settings.InterfaceAllyAbilityBar=true;
    for(const auto rva:{0x66E710u,0x66E713u,0x392830u,0x3927F0u,0x392851u,0x392811u,0x39285Du,0x39281Du,0x392869u,0x392829u,0x660E40u,0x660EAAu,0x660D90u,0x660E0Au,0x651530u,0x651531u,0x651535u,0x65153Au,0x65153Fu,0x37350u,0x30E9A0u,0x46F440u,0x46F485u,0xA4A7F0u,0xA4A720u,0x668670u,0x66ADB0u}){
        const auto saved=Memory::Value<BYTE>(image.Address(rva));Memory::Write(image.Address(rva),BYTE(saved^0x80));
        check(Initialize(settings,image,Hidden)!=nullptr&&Empty(),"damaged ally ABI fails before hooks or component state are created");Memory::Write(image.Address(rva),saved);
    }
    {Hooks::Batch batch;check(batch.Start()==NO_ERROR,"ally startup participates in shared source transaction");
        const auto error=Initialize(settings,image,Hidden);if(error)std::cout<<error<<'\n';
        check(!error&&g_initialized&&g_gate&&g_entries[0]&&g_entries[1]&&!g_active&&!settings.InterfaceModification,"independent ally switch stages all three hooks without interface master or map work");batch.Cancel();
        check(Empty()&&std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0,"cancelled ally startup removes all hooks and restores the entire private image");}
    {const auto saved=Memory::Value<BYTE>(image.Address(0x66E710));Memory::Write(image.Address(0x66E710),BYTE(saved^0x80));WfeSettings off;
        check(!Initialize(off,{},Hidden)&&!Initialize(off,image,Hidden)&&Empty(),"default disabled ally feature requires no game signatures hooks or state");Memory::Write(image.Address(0x66E710),saved);}
    Setup();check(GateHook(Obj(1),0)==1&&args&&abilityCalls==0,"shared-vision allies expose native skill buttons without special-ability fallback");
    Setup();Memory::Write(Obj(8)+0x78,0u);check(GateHook(Obj(1),0)==0&&abilityCalls==3&&args,"enemy without shared vision remains hidden after all original shop ability checks");
    for(const auto id:{0x416D6169u,0x41736569u,0x4173656Cu}){Setup();Memory::Write(Obj(8)+0x78,0u);specialId=id;
        check(GateHook(Obj(1),0)==1&&args,"native shop and unit-selection abilities retain original WFE selection exception");}
    Setup();Memory::Write(Obj(7)+0x78,1u);Memory::Write(Obj(8)+0x78,0u);check(GateHook(Obj(1),0)==1,"observers display units without a shared-vision bit");
    Setup();replay=true;Memory::Write(Obj(2)+0x28,uint16_t{0xFFFF});check(GateHook(Obj(1),0)==1,"replay uses the native observing player slot instead of the live player slot");
    for(int owner:{-1,16,100}){Setup();Memory::Write(Obj(1)+0x58,owner);check(!GateHook(Obj(1),0),"invalid owner slots do not shift bits or read outside the player table");}
    Setup();Memory::Write(Obj(1)+0x58,15u);Memory::Write(Obj(2)+0x58+15*4,Obj(4));Memory::Write(Obj(4)+0x30,uint8_t{15});Memory::Write(Obj(8)+0x78,1u<<15);
    check(GateHook(Obj(1),0)==1,"neutral player slot fifteen uses a bounded owner vision bit");
    Setup();check(GateHook(0,0)==77&&GateHook(Obj(10),0)==77&&gateCalls==2,"null and non-unit global predicate callers retain native results");
    for(int mode=0;mode<4;++mode){Setup();if(mode==0)hidden=true;if(mode==1)thread^=0x80;if(mode==2)Leaving();if(mode==3)inGame=false;
        check(GateHook(Obj(1),0)==77&&FirstHook(Obj(1),Obj(9))==91&&SecondHook(Obj(1),Obj(9))==92&&!lookupCalls&&!dispatchCalls,"hidden HUD foreign thread lobby and map exit preserve native callbacks without custom queries");}
    for(int bad=0;bad<4;++bad){Setup();if(bad==0)Memory::Write(Obj(1)+0xC,0xFFFFFFFFu);if(bad==1)Memory::Write(Obj(6)+0xC,0u);if(bad==2)Memory::Write(Obj(6)+0x20,1u);if(bad==3)Memory::Write(Obj(1)+0x28,0u);
        check(!GateHook(Obj(1),0),"retired tagged units or missing live unit state cannot expose ally skills");}
    for(unsigned i=0;i<2;++i){Setup();const auto entry=i?SecondHook:FirstHook;
        check(entry(Obj(1),Obj(9))==1&&dispatchCalls==1&&seenUnit==Obj(1)&&seenId==0xD00F3&&seenIndex==static_cast<int>(i)&&args&&!entryCalls,"both native skill handlers extend shared visibility and forward the original order ID");
        Setup();check(!entry(0,Obj(9))&&!entry(Obj(1),0)&&!dispatchCalls&&!entryCalls,"null native skill arguments return zero without original or custom dispatch");
        Setup();Memory::Write(Obj(8)+0x78,0u);check(entry(Obj(1),Obj(9))==1&&!dispatchCalls&&!entryCalls,"hidden enemy skills cannot dispatch through either ally callback");
        Setup();nativeVisible=true;Memory::Write(Obj(8)+0x78,0u);check(entry(Obj(1),Obj(9))==1&&dispatchCalls==1,"native eligible units keep native skill dispatch even without shared vision");
        Setup();Memory::Write(Obj(1)+0x58,0u);Memory::Write(Obj(8)+0x78,0u);check(entry(Obj(1),Obj(9))==1&&dispatchCalls==1,"local ownership keeps the original visible-unit fallback");
        for(const auto order:{uintptr_t{0},uintptr_t{1},uintptr_t{0x80000000},uintptr_t{0xFFFFFFFF}}){Setup();Memory::Write(Obj(9)+0x1BC,order);
            check(entry(Obj(1),Obj(9))==1&&dispatchCalls==1&&seenId==0xD0142,"invalid native order pointer uses original fallback order without dereferencing it");}
        for(unsigned flags:{1u,0u,3u}){Setup();Memory::Write(Obj(1)+0x20,flags);check(entry(Obj(1),Obj(9))==1&&!dispatchCalls,"native visible-unit state flags suppress invalid ally skill operations");}
        Setup();Memory::Write(Obj(1)+0x5C,0x100u);check(entry(Obj(1),Obj(9))==1&&!dispatchCalls,"native hidden-unit bit is preserved by visible-unit fallback");
        {void* unreadable=VirtualAlloc(nullptr,0x1000,MEM_RESERVE,PAGE_NOACCESS);const auto unmappedAddr=reinterpret_cast<uintptr_t>(unreadable);
        Setup();Memory::Write(Obj(9)+0x1BC,unmappedAddr);check(unmappedAddr>=0x10000&&unmappedAddr<=0x7FFFFFFF&&entry(Obj(1),Obj(9))==1&&!dispatchCalls,"unreadable in-range order nodes stop before native dispatch");
        if(unreadable)VirtualFree(unreadable,0,MEM_RELEASE);}
    }
    bool gateLifetime=true;
    for(int stage=1;stage<=6;++stage)for(int a=1;a<=5;++a){Setup();if(stage==6){Memory::Write(Obj(8)+0x78,0u);specialId=0x4173656C;}trigger=stage;action=a;
        gateLifetime=gateLifetime&&GateHook(Obj(1),0)==0&&!dispatchCalls&&!g_busy;}
    check(gateLifetime,"all native gate query boundaries cancel on map change root retirement unit tag reuse or UI replacement");
    bool handleLifetime=true;
    for(int index=0;index<2;++index)for(int stage=1;stage<=7;++stage){if(stage==6)continue;
        for(int a=1;a<=8;++a){if(stage==1&&(a==6||a==7))continue;Setup();trigger=stage;action=a;const auto entry=index?SecondHook:FirstHook;
            handleLifetime=handleLifetime&&entry(Obj(1),Obj(9))==1&&!dispatchCalls&&!g_busy;}}
    check(handleLifetime,"both native skill handlers cancel stale dispatch after every query across map unit ability and order lifetimes");
    bool reentrant=true;
    for(int stage=1;stage<=7;++stage){Setup();if(stage==6){Memory::Write(Obj(8)+0x78,0u);specialId=0x4173656C;}trigger=stage;action=11;
        const auto result=stage==7?FirstHook(Obj(1),Obj(9)):GateHook(Obj(1),0);
        reentrant=reentrant&&result==1&&args&&gateCalls==1&&entryCalls==2&&!g_busy&&dispatchCalls==(stage==7?1u:0u);}
    check(reentrant,"reentrant callbacks preserve native results without recursively extending ally queries or retaining the busy guard");
    Setup();trigger=1;action=7;check(FirstHook(Obj(1),Obj(9))==1&&dispatchCalls==1&&seenId==0x777,"order changes before capture use the current native order rather than an earlier snapshot");
    Setup();trigger=1;action=6;check(SecondHook(Obj(1),Obj(9))==1&&dispatchCalls==1,"ability changes before capture can be safely captured as current state");
    Setup();trigger=5;action=9;check(!GateHook(Obj(1),0),"shared-vision context replacement inside lookup cancels stale visibility");
    Setup();trigger=5;action=10;check(!GateHook(Obj(1),0),"owner identity change inside lookup cancels stale vision bit");
    Setup();Retire(ui+0xB4);check(!GateHook(Obj(1),0)&&FirstHook(Obj(1),Obj(9))==1&&!dispatchCalls,"retired root remains blocked until a new map lifecycle or different native root");
    ui=Obj(11);check(GateHook(Obj(1),0)==1,"different valid game root can resume ally display after native UI recreation");
    Setup();bool cycles=true;for(unsigned i=0;i<128;++i){Entered();cycles=cycles&&GateHook(Obj(1),0)==1&&FirstHook(Obj(1),Obj(9))==1;Leaving();cycles=cycles&&!g_active&&!g_busy;}
    check(cycles&&dispatchCalls==128,"128 map enter leave cycles preserve independent ally hooks without retained unit objects");
    Setup();PVOID gate=reinterpret_cast<PVOID>(NativeGate),first=reinterpret_cast<PVOID>(NativeFirst),second=reinterpret_cast<PVOID>(NativeSecond);
    bool attached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourAttach(&gate,reinterpret_cast<PVOID>(GateHook))==NO_ERROR&&
        DetourAttach(&first,reinterpret_cast<PVOID>(FirstHook))==NO_ERROR&&DetourAttach(&second,reinterpret_cast<PVOID>(SecondHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR;
    check(attached,"real Detours attaches three first-party ally callbacks without executing copied native instructions");
    if(attached){g_gate=reinterpret_cast<Predicate>(gate);g_entries={reinterpret_cast<Entry>(first),reinterpret_cast<Entry>(second)};
        const auto callGate=reinterpret_cast<Entry>(NativeGate),callFirst=reinterpret_cast<Entry>(NativeFirst),callSecond=reinterpret_cast<Entry>(NativeSecond);bool abi=true;
        for(unsigned i=0;i<20000;++i){uintptr_t before=0,after=0;__asm mov before,esp
            const auto a=callGate(Obj(1),0x12345678),b=callFirst(Obj(1),Obj(9)),c=callSecond(Obj(1),Obj(9));
            Memory::Write(Obj(8)+0x78,0u);specialId=0x4173656C;const auto shop=callGate(Obj(1),0x87654321);Memory::Write(Obj(8)+0x78,2u);specialId=0;__asm mov after,esp
            abi=abi&&before==after&&a==1&&b==1&&c==1&&shop==1&&args&&seenId==0xD00F3&&seenUnit==Obj(1);}
        check(abi&&dispatchCalls==40000&&abilityCalls==60000&&!gateCalls&&!entryCalls,"20000 first-party detour cycles preserve ECX EDX ret0 ret4 and ret20 skill callback ABIs");
        hidden=true;check(callGate(Obj(1),0)==77&&callFirst(Obj(1),Obj(9))==91&&callSecond(Obj(1),Obj(9))==92,"three real detour trampolines preserve native results while HUD is hidden");
        const bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(&gate,reinterpret_cast<PVOID>(GateHook))==NO_ERROR&&
            DetourDetach(&first,reinterpret_cast<PVOID>(FirstHook))==NO_ERROR&&DetourDetach(&second,reinterpret_cast<PVOID>(SecondHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR;
        check(detached,"all first-party ally detours detach together");}
    Reset();Memory::Write(image.Address(0xBE4238),*reinterpret_cast<const uintptr_t*>(baseline.data()+0xBE4238));
    check(std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0,"original native input and all private native instructions remain unchanged after isolated ally fixtures");
    if(actual)FreeLibrary(actual);VirtualFree(reinterpret_cast<void*>(image.base),0,MEM_RELEASE);return failures?1:0;
}

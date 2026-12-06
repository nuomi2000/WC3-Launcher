// Game.dll is read for signatures only. Every executed function is first-party.
#include "../../dllloader/dllloader/AssistSourceInterfaceControls.cpp"
#include <array>
#include <iostream>
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceInterfaceControls;
std::array<BYTE,0x20> hover{};
std::array<BYTE,0x300> unit{},other{};
std::array<BYTE,0x40> node{};
std::array<BYTE,0x160> tip{};
bool inGame=true;DWORD ownerThread=0;
unsigned updates=0,hides=0,nodes=0,classes=0;int callback=0,classCallback=0,nodeCallback=0;
uintptr_t seenSelf=0,seenFirst=0,seenSecond=0;uint32_t classId=0x2B773375;
template<class T> uintptr_t Ptr(T& value){return reinterpret_cast<uintptr_t>(value.data());}
DWORD WINAPI Thread(){return ownerThread;}bool InGame(){return inGame;}
void Callback(int& value){const auto action=value;value=0;
    if(action==1)Leaving();
    if(action==2)Memory::Write(Ptr(hover)+8,Ptr(other));
    if(action==3)Memory::Write(Ptr(tip)+0x124,Ptr(other));
    if(action==4){UpdateHook(Ptr(hover),0,0xABC,0xDEF);}
    if(action==5)Memory::Write(Ptr(node)+0x20,1u);
}
__declspec(noinline) void __fastcall Original(uintptr_t self,uintptr_t,uintptr_t first,uintptr_t second){
    ++updates;seenSelf=self;seenFirst=first;seenSecond=second;
    // Like the real native update, a new hover can show the original tooltip.
    Memory::Write(Ptr(tip)+0x94,1u);Callback(callback);
}
__declspec(noinline) void __fastcall Hide(uintptr_t self,uintptr_t){++hides;Memory::Write(self+0x94,0u);}
uintptr_t __fastcall NodeCall(uint32_t low,uint32_t high){++nodes;Callback(nodeCallback);return low==1&&high==2?Ptr(node):0;}
uint32_t __fastcall ClassCall(uintptr_t,uintptr_t){++classes;Callback(classCallback);return classId;}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);
    std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
void SetUp(){
    hover.fill(0);unit.fill(0);other.fill(0);node.fill(0);tip.fill(0);
    updates=hides=nodes=classes=0;callback=classCallback=nodeCallback=0;classId=0x2B773375;inGame=true;ownerThread=GetCurrentThreadId();
    g_host={Thread,InGame};g_thread=ownerThread;g_installed=true;g_active=g_processing=false;
    g_hide=reinterpret_cast<Unary>(Hide);g_node=NodeCall;
    Memory::Write(Ptr(hover)+8,Ptr(unit));Memory::Write(Ptr(unit),g_image.Address(0x1000));
    Memory::Write(Ptr(unit)+0xC,1u);Memory::Write(Ptr(unit)+0x10,2u);Memory::Write(Ptr(unit)+0x30,0x4870616Cu);
    Memory::Write(Ptr(node)+0xC,0x2B61676Cu);Memory::Write(Ptr(node)+0x20,0u);
    Memory::Write(Ptr(tip),g_image.Address(0x9949A0));Memory::Write(Ptr(tip)+0x90,1u);Memory::Write(Ptr(tip)+0x94,1u);Memory::Write(Ptr(tip)+0x124,Ptr(unit));
    Memory::Write(g_image.Address(0xBE6524),Ptr(tip));Entered();
}
void Call(uintptr_t self=Ptr(hover),uintptr_t first=0x1234,uintptr_t second=0x5678){
    // Invoke the real first-party function through thiscall; Detours must route
    // to the production hook and preserve both stack arguments and cleanup.
    reinterpret_cast<Update>(&Original)(self,first,second);
}
}
namespace WfeSourceWindow {bool InGame(){return Fixture::inGame;}}
int main(){
    using namespace Fixture;using namespace WfeSource;using namespace WfeSourceInterfaceControls;
    int failures=0;auto check=[&](bool value,const char* name){std::cout<<(value?"PASS ":"FAIL ")<<name<<'\n';failures+=!value;};
    WfeSettings settings;check(settings.InterfaceHeroOverheadTip&&!Initialize(settings,{})&&!g_installed&&!g_update,
        "default hero overhead tips preserve the native resource frame without requesting an extra hook");
    settings.InterfaceHeroOverheadTip=false;check(Initialize(settings,{})&&!g_installed&&!g_update,"explicit hero-tip opt-out requires a verified game image");
    const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&Signatures(LoadedGame()),"hero hover update stack cleanup agent lookup and CUnitTip visibility ABIs match supplied 1.27a without execution");if(original)FreeLibrary(original);
    const auto image=VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(ClassCall));Memory::Write(g_image.Address(0x101C),g_image.Address(0x2000));
    g_update=reinterpret_cast<Update>(Original);check(Install(),"first-party native hover fixture installs the actual hero-tip visibility hook");
    SetUp();Call();check(updates==1&&hides==1&&seenSelf==Ptr(hover)&&seenFirst==0x1234&&seenSecond==0x5678&&!Memory::Value<uint32_t>(Ptr(tip)+0x94),
        "explicit opt-out hides the matching hero native tip only after forwarding the original hover update");
    SetUp();Memory::Write(Ptr(unit)+0x30,0x68666F6Fu);Call();check(updates==1&&!hides&&Memory::Value<uint32_t>(Ptr(tip)+0x94),"ordinary unit tooltips and their resource messages remain visible");
    SetUp();Memory::Write(Ptr(unit)+0x30,0x68666F6Fu);Memory::Write(Ptr(unit)+0x1F0,1u);Call();check(hides==1,"custom heroes with lowercase raw IDs use native hero data for tooltip filtering");
    SetUp();classId=0x2B773364;Call();check(!hides&&!nodes,"non-unit objects cannot enter hero tooltip filtering");
    SetUp();Memory::Write(Ptr(node)+0x20,1u);Call();check(!hides,"retired unit agent nodes cannot hide a live tooltip");
    SetUp();Memory::Write(Ptr(unit)+0xC,0xFFFFFFFFu);Call();check(!hides&&!nodes,"invalid native agent tags never reach agent lookup");
    SetUp();Memory::Write(Ptr(tip)+0x124,Ptr(other));Call();check(!hides,"updating a different hero never hides another unit's current resource tooltip");
    SetUp();Memory::Write(Ptr(tip),uintptr_t{0});Call();check(!hides,"unrecognized tooltip classes receive no native visibility calls");
    SetUp();Memory::Write(Ptr(tip)+0x90,0u);Call();check(!hides,"a tooltip disabled by the native UI is not shown or hidden again");
    SetUp();Leaving();Call();check(updates==1&&!hides&&!g_active,"map exit disables tooltip policy while preserving the original native update");
    SetUp();inGame=false;Call();check(updates==1&&!hides,"hero tooltip policy cannot affect menu UI");
    SetUp();++ownerThread;Call();check(updates==1&&!hides,"foreign threads only forward the original hover ABI");
    for(int action:{1,2,3}){SetUp();callback=action;Call();check(updates==1&&!hides,"native hover callbacks that leave or replace the hovered unit cancel tooltip changes");}
    SetUp();classCallback=1;Call();check(!hides&&!nodes,"map exit inside native unit-class lookup cancels agent and tooltip access");
    SetUp();classCallback=2;Call();check(!hides&&!nodes,"hover replacement inside unit-class lookup cancels the stale unit request");
    SetUp();nodeCallback=1;Call();check(!hides,"map exit inside native agent lookup cancels tooltip visibility changes");
    SetUp();nodeCallback=5;Call();check(!hides,"native agent retirement during lookup cancels tooltip visibility changes");
    SetUp();callback=4;Call();check(updates==2&&hides==1&&!g_processing,"reentrant native hover updates forward both calls and apply tooltip visibility once");
    SetUp();bool abi=true;for(unsigned i=0;i<10000;++i){Call(Ptr(hover),i,i^0xA5A5A5A5u);abi=abi&&seenSelf==Ptr(hover)&&seenFirst==i&&seenSecond==(i^0xA5A5A5A5u);}
    check(abi&&updates==10000&&hides==10000,"10000 real detoured first-party hover calls preserve ECX two stack slots and return cleanup");
    SetUp();bool cycles=true;for(unsigned i=0;i<128;++i){Entered();Call();Leaving();Call();cycles=cycles&&!g_active&&!g_processing&&Memory::Value<uint32_t>(Ptr(tip)+0x94);}
    check(cycles&&updates==256&&hides==128,"128 map cycles apply only the explicit hero-tip opt-out without retaining tooltip pointers");
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
        DetourDetach(reinterpret_cast<PVOID*>(&g_update),reinterpret_cast<PVOID>(UpdateHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR,
        "first-party native hover fixture detaches the production hook cleanly");
    Reset();
    // These startup-only instructions are generated here; no copied Game.dll
    // instructions are executed. Cancelling the runtime batch must discard
    // both the pending Detour and this component's published state.
    const GameImage startup{reinterpret_cast<uintptr_t>(image),0xC00000};
    const std::array<BYTE,14> prologue{0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0,0x90,0x90,0x90,0x90};
    std::memcpy(reinterpret_cast<void*>(startup.Address(0x374E60)),prologue.data(),prologue.size());
    const std::array<BYTE,3> cleanup{0xC2,8,0};
    std::memcpy(reinterpret_cast<void*>(startup.Address(0x3750F0)),cleanup.data(),cleanup.size());
    const std::array<BYTE,4> agent{0x53,0x56,0x8B,0x35};
    std::memcpy(reinterpret_cast<void*>(startup.Address(0x37350)),agent.data(),agent.size());
    const std::array<BYTE,10> hide{0x57,0x8B,0xF9,0x83,0xBF,0x94,0,0,0,0};
    std::memcpy(reinterpret_cast<void*>(startup.Address(0xB96B0)),hide.data(),hide.size());
    Memory::Write(startup.Address(0x994A04),startup.Address(0xB96B0));
    Memory::Write(startup.Address(0x994A0C),startup.Address(0x3BC9F0));
    bool rollback=true;
    for(unsigned i=0;i<128;++i){
        Hooks::Batch batch;rollback=rollback&&batch.Start()==NO_ERROR;
        const auto error=Initialize(settings,startup);
        rollback=rollback&&!error&&g_installed&&g_update&&Hooks::state.count==1;
        batch.Cancel();
        rollback=rollback&&!g_installed&&!g_active&&!g_processing&&!g_update&&!g_hide&&!g_node&&!g_thread&&!g_image.base&&
            !Hooks::state.active&&std::memcmp(reinterpret_cast<void*>(startup.Address(0x374E60)),prologue.data(),prologue.size())==0;
        if(!rollback)break;
    }
    check(rollback,"128 cancelled whole-runtime startup transactions restore hero-tip hooks and all owning-thread state");
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

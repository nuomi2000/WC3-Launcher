#include "../../dllloader/dllloader/AssistSourceDecals.cpp"
#include <iostream>
#include <algorithm>
#include <limits>
#include <thread>
#include <vector>
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceDecals;
GameImage image;std::array<uint8_t,0x300> manager{},otherManager{};
std::array<std::array<uint8_t,0xA0>,8> table{},movedTable{},otherTable{};
std::array<uint8_t,0x100> world{},otherWorld{};
template<class T> uintptr_t Ptr(T& object){return reinterpret_cast<uintptr_t>(&object);}
DWORD thread=0;bool inGame=true,args=true,reentrant=false;
unsigned creates=0,destroys=0;int action=0;uintptr_t seenManager=0;int32_t seenId=-1;
bool InGame(){return inGame;}DWORD WINAPI Thread(){return thread;}
uintptr_t Manager(){return Memory::Value<uintptr_t>(image.Address(0xBEE158));}
uintptr_t Row(uintptr_t m,int id){return Memory::Value<uintptr_t>(m+0x2CC)+id*0xA0;}
__declspec(noinline) void __fastcall NativeDestroy(uintptr_t m,uintptr_t,int32_t id){
    ++destroys;seenManager=m;seenId=id;
    Memory::Write(Row(m,id)+0x4C,uintptr_t{0});Memory::Write(Row(m,id)+4,Memory::Value<uint32_t>(Row(m,id)+4)&~1u);
    const auto mode=action;action=0;
    if(mode==5){Leaving();Entered();}
    if(mode==6)Memory::Write(image.Address(0xBE4238),Ptr(otherWorld));
}
int32_t __fastcall NativeCreate(const char* texture,const float* size,const float* position,const float* origin,uint32_t type){
    ++creates;args=args&&std::strcmp(texture,Texture)==0&&type==1&&size[0]==size[1]&&size[0]*.5f==origin[0]&&origin[0]==origin[1];
    const auto m=Manager();const auto count=Memory::Value<uint32_t>(m+0x2C8);int32_t id=0;
    while(id<static_cast<int32_t>(count)&&(Memory::Value<uint32_t>(Row(m,id)+4)&1))++id;
    if(id>=8)return -1;
    if(id==static_cast<int32_t>(count))Memory::Write(m+0x2C8,count+1);
    const auto row=Row(m,id);const Shape shape{position[0],position[1],position[2],origin[0],origin[1],size[0],size[1]};
    Memory::Write(row,1u);Memory::Write(row+4,0x10403u);Memory::Write(row+0xC,shape);
    Memory::Write(row+0x48,0xFFABCDEFu);Memory::Write(row+0x4C,uintptr_t(0x1000+id));
    const auto mode=action;action=0;
    if(mode==1)Leaving();
    if(mode==2){Leaving();Entered();}
    if(mode==3)Memory::Write(image.Address(0xBEE158),Ptr(otherManager));
    if(mode==4)DestroyHook(m,0,id);
    if(mode==7)reentrant=!Draw(Kind::Sight,{1,2,3,400},0xFFFFFFFF,true,true);
    return id;
}
void SetUp(){
    Reset();manager.fill(0);otherManager.fill(0);world.fill(0);otherWorld.fill(0);
    for(auto& a:table)a.fill(0);for(auto& a:movedTable)a.fill(0);for(auto& a:otherTable)a.fill(0);
    g_image=image;g_thread=thread=GetCurrentThreadId();g_host={InGame,Thread};g_initialized=true;inGame=true;args=true;creates=destroys=0;action=0;seenId=-1;seenManager=0;reentrant=false;
    g_create=NativeCreate;g_destroy=reinterpret_cast<Destroy>(NativeDestroy);
    Memory::Write(image.Address(0xBE4238),Ptr(world));Memory::Write(image.Address(0xBEE158),Ptr(manager));
    Memory::Write(Ptr(manager)+0x2C4,8u);Memory::Write(Ptr(manager)+0x2CC,Ptr(table));
    Memory::Write(Ptr(otherManager)+0x2C4,8u);Memory::Write(Ptr(otherManager)+0x2CC,Ptr(otherTable));Entered();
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
namespace WfeSourceWindow {bool InGame(){return Fixture::InGame();}}
int main(){
    using namespace Fixture;unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&CopyImage(original,image),"decal native ABI uses a private relocated copy and never executes supplied Game instructions");if(!image.base)return 1;
    const std::vector<BYTE> baseline(reinterpret_cast<BYTE*>(image.base),reinterpret_cast<BYTE*>(image.base)+image.size);
    check(Signatures(image),"native decal creation ECX EDX ret12 manager storage image flags and destroy ret4 match supplied 1.27a");
    for(const auto rva:{0x76D400u,0x76D44Du,0x76D43Eu,0x76D445u,0x771083u,0x771084u,0x71325Eu,0x713268u,0x71333Fu,0x71337Au,0x713386u,0x736750u,0x736760u,0x73676Eu,0x736788u,0x73678Fu}){
        const auto byte=Memory::Value<BYTE>(image.Address(rva));Memory::Write(image.Address(rva),BYTE(byte^0x80));
        check(Initialize(image,true)!=nullptr&&!g_initialized&&!g_destroy&&!g_create&&!g_image.base,"damaged ground-image ABI rejects initialization before hooks or rendering state");Memory::Write(image.Address(rva),byte);
    }
    check(!Initialize({},false)&&!g_initialized&&!g_image.base,"unused range rendering requires no game signatures hooks or native state");
    {Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!Initialize(image,true)&&g_initialized&&!g_active,"ground-image hook stages without allocating images or executing native game instructions");batch.Cancel();}
    check(!g_initialized&&!g_destroy&&!g_create&&!g_image.base&&std::memcmp(baseline.data(),reinterpret_cast<void*>(image.base),image.size)==0,"cancelled ground-image startup restores private bytes and all component state");
    SetUp();check(!Draw(Kind::Attack,{},0,true,false)&&!creates,"hidden empty ground-image slots do not allocate native images");
    for(const auto kind:{Kind::Attack,Kind::Sight,Kind::Spell})check(Draw(kind,{120,-340,12,600},0xAA123456,true,true),"each independent range owns a native ground image with world position centered geometry and ARGB tint");
    check(creates==3&&args&&g_slots[0].id==0&&g_slots[1].id==1&&g_slots[2].id==2,"exactly three native images use verified ECX EDX and all three stack arguments");
    const auto row=Row(Ptr(manager),0);
    check(Memory::Value<Shape>(row+0xC).width==600&&Memory::Value<Shape>(row+0xC).originX==300&&Memory::Value<uint32_t>(row+0x48)==0xAA123456&&Memory::Value<uint32_t>(row+4)==0x1024B,"original ground-image positioning size dirty bits and colour preserve unrelated native flags");
    check(!Draw(Kind::Attack,{},0,false,false)&&!((Memory::Value<uint32_t>(row+4))&2)&&creates==3,"hiding a range reuses its slot without allocating or deleting it");
    check(Draw(Kind::Attack,{-1,5,7,800},0x01020304,false,true)&&Memory::Value<uint32_t>(row+0x48)==0xFFABCDEF&&creates==3,"disabling custom colour restores original native tint while keeping the range visible");
    Memory::Write(row+4,Memory::Value<uint32_t>(row+4)|0x8400u);
    check(Draw(Kind::Attack,{-1,5,7,800},0x01020304,false,true)&&(Memory::Value<uint32_t>(row+4)&0x8400u)==0x8400u,"existing native image updates preserve later water-plane and unrelated renderer flags");
    for(const auto invalid:std::array<Geometry,5>{{{0,0,0,0},{0,0,0,-1},{0,0,0,1000001},{std::numeric_limits<float>::quiet_NaN(),0,0,10},{0,0,0,std::numeric_limits<float>::infinity()}}}){
        check(!Draw(Kind::Attack,invalid,0,true,true)&&!(Memory::Value<uint32_t>(row+4)&2)&&creates==3,"invalid native geometry hides an existing range without propagating NaN infinity or unbounded size");
    }
    Draw(Kind::Attack,{1,2,3,444},0xFF112233,true,true);const auto old=table;movedTable=table;Memory::Write(Ptr(manager)+0x2CC,Ptr(movedTable));
    check(Draw(Kind::Attack,{4,5,6,888},0xFF112244,true,true)&&table==old&&Memory::Value<Shape>(Row(Ptr(manager),0)+0xC).width==888,"native table relocation rebinds by image index without writing obsolete array storage");
    Leaving();check(destroys==3&&seenManager==Ptr(manager)&&!g_active&&std::all_of(g_slots.begin(),g_slots.end(),[](const Slot& s){return s.id==-1;}),"map exit releases exactly three still-owned native textures and clears every image index");
    for(const int field:{0,4,0xC,0x48,0x4C}){
        SetUp();Draw(Kind::Attack,{1,2,3,444},0xFF112233,true,true);const auto r=Row(Ptr(manager),0);Memory::Write(r+field,Memory::Value<uint32_t>(r+field)^(field==4?0x40u:0x10u));const auto foreign=table;
        check(!Draw(Kind::Attack,{4,5,6,888},0xFF112244,true,true)&&g_slots[0].blocked&&table==foreign,"native image identity geometry tint and visibility competition yields without overwriting foreign state");Leaving();check(!destroys&&table==foreign,"map cleanup never deletes an image after a competing owner changed it");
    }
    for(const int mode:{1,2,3,4,7}){
        SetUp();action=mode;const bool result=Draw(Kind::Attack,{1,2,3,444},0xFF112233,true,true);
        check(mode==7?result&&reentrant&&creates==1:!result&&g_slots[0].id==-1,"native image creation callbacks cancel stale map manager or deleted-index work and reject reentry");
    }
    SetUp();Draw(Kind::Attack,{1,2,3,444},0xFF112233,true,true);const auto originalRow=table[0];
    std::thread worker([]{DestroyHook(Ptr(manager),0,0);});worker.join();table[0]=originalRow;
    check(!Draw(Kind::Attack,{4,5,6,888},0xFF112244,true,true)&&table[0]==originalRow&&g_slots[0].blocked,"foreign-thread native deletion retires an image before an identical slot reuse can fool ownership checks");
    SetUp();Draw(Kind::Attack,{1,2,3,444},0xFF112233,true,true);const auto intact=table;inGame=false;Leaving();check(!destroys&&table==intact,"cleanup after native game context disappears never calls its stale image manager");
    SetUp();Draw(Kind::Attack,{1,2,3,444},0xFF112233,true,true);++thread;const auto beforeForeign=table;
    check(!Draw(Kind::Attack,{4,5,6,888},0,true,true)&&table==beforeForeign&&creates==1,"foreign threads cannot create or mutate local range rendering");thread=GetCurrentThreadId();Leaving();
    for(const int mode:{5,6}){SetUp();for(auto k:{Kind::Attack,Kind::Sight,Kind::Spell})Draw(k,{1,2,3,444},0,true,true);action=mode;Leaving();check(destroys==1,"native release callbacks that enter a new map or replace world state stop remaining cleanup calls");}
    bool cycles=true;for(unsigned n=0;n<128;++n){SetUp();for(auto k:{Kind::Attack,Kind::Sight,Kind::Spell})cycles=Draw(k,{float(n),2,3,444},0xFF123456,true,true)&&cycles;Leaving();cycles=cycles&&creates==3&&destroys==3&&!g_active;}
    check(cycles,"128 ground-image map cycles create update and release exactly the owned three slots");
    SetUp();check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourAttach(reinterpret_cast<PVOID*>(&g_destroy),reinterpret_cast<PVOID>(DestroyHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR,"first-party native ground-image destroy fixture installs the actual production detour");
    bool abi=true;for(unsigned n=0;n<10000;++n){Entered();abi=Draw(Kind::Attack,{1,2,3,444},0xFF123456,true,true)&&abi;const auto id=g_slots[0].id;
        reinterpret_cast<Destroy>(NativeDestroy)(Ptr(manager),id);abi=abi&&seenManager==Ptr(manager)&&seenId==id&&g_bindings[0].retired.load()&&!Draw(Kind::Attack,{4,5,6,888},0,true,true);}
    check(abi&&destroys==10000&&args,"10000 first-party native image detours preserve manager ECX index stack ret4 and creation ret12 while retiring reused slots");
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_destroy),reinterpret_cast<PVOID>(DestroyHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR,"first-party ground-image detour detaches without retained native redirection");
    Reset();VirtualFree(reinterpret_cast<void*>(image.base),0,MEM_RELEASE);if(original)FreeLibrary(original);return failures?1:0;
}

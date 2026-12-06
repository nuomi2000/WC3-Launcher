#include "../../dllloader/dllloader/AssistSourceFrames.cpp"
#include "AssistSourceSpriteFixture.h"
#include "../../dllloader/dllloader/AssistSourceBuffs.cpp"
#include <array>
#include <iostream>
#include <limits>
#include <algorithm>
#include <vector>

namespace WfeSourceWindow { bool InGame(){return false;} uintptr_t GameUi(){return 0;} }

namespace {
using namespace WfeSourceFrames;
std::array<std::array<BYTE,0x240>,8> pool{};
std::array<std::array<uint32_t,2>,8> flags{};
std::array<bool,8> allocated{};
unsigned allocations=0,frees=0,constructs=0,destroys=0,destructors=0,fonts=0,texts=0,shows=0,hides=0,layouts=0;
bool failAlloc=false,failCtor=false,failFont=false,failMaster=false,destroyOnSet=false,destroyOnFont=false;
bool clearOnAllocate=false,clearOnConstruct=false;
int fontReturn=-1;
uintptr_t buffUi=0;
bool BuffInGameFixture(){return true;}
uintptr_t BuffUiFixture(){return buffUi;}
uint32_t __fastcall BuffTypeFixture(uintptr_t,uintptr_t){return 0x42666572;}
int __fastcall BuffAuraFixture(uintptr_t,uintptr_t){return 0;}
DWORD thread=17;
uintptr_t observedSelf=0,observedRelative=0,observedParent=0;
uint32_t observedPoint=0,observedRelativePoint=0,observedUpdate=0,observedLayer=0,observedPriority=0;
float observedX=0,observedY=0,observedSize=0;
std::string observedText,observedFont;
bool treeMode=false;
std::vector<uintptr_t> renderChildren,retired;
unsigned removals=0;
uint32_t detachArgument=0;
DWORD WINAPI ThreadFixture(){return thread;}
uintptr_t __stdcall AllocateFixture(size_t size,const char*,uint32_t,uint32_t){
    ++allocations;if(failAlloc||size!=0x240)return 0;
    for(size_t i=0;i<pool.size();++i)if(!allocated[i]){
        allocated[i]=true;pool[i].fill(0);const auto raw=reinterpret_cast<uintptr_t>(pool[i].data());
        if(clearOnAllocate){clearOnAllocate=false;Clear();}return raw;
    }
    return 0;
}
void __stdcall FreeFixture(uintptr_t address,const char*,uint32_t,uint32_t){
    ++frees;for(size_t i=0;i<pool.size();++i)if(address==reinterpret_cast<uintptr_t>(pool[i].data()))allocated[i]=false;
}
uintptr_t __fastcall ConstructFixture(uintptr_t self,uintptr_t,uintptr_t parent,uint32_t layer,uint32_t priority){
    ++constructs;observedSelf=self;observedParent=parent;observedLayer=layer;observedPriority=priority;
    if(failCtor)return 0;
    WfeSource::Memory::Write(self,g_image.Address(kTextVtable));
    WfeSource::Memory::Write(self+0xB4,g_image.Address(kTextBodyVtable));
    for(size_t i=0;i<pool.size();++i)if(self==reinterpret_cast<uintptr_t>(pool[i].data()))
        WfeSource::Memory::Write(self+0x1F0,reinterpret_cast<uintptr_t>(flags[i].data()));
    if(treeMode){
        WfeSource::Memory::Write(self+0x20,parent);
        renderChildren.push_back(self);
    }
    if(clearOnConstruct){clearOnConstruct=false;Clear();}
    return self;
}
__declspec(noinline) void __fastcall DestructorFixture(uintptr_t self,uintptr_t){
    ++destructors;observedSelf=self;
    if(treeMode)WfeSource::Memory::Write(self,g_image.Address(0x95214C));
}
void __fastcall DestroyFixture(uintptr_t self,uintptr_t){++destroys;DestructorFixture(self,0);FreeFixture(self,nullptr,0,0);}
void __fastcall ImmediateRemoveFixture(uintptr_t self,uintptr_t,uint32_t){DestroyFixture(self,0);}
// The generic deleting destructor does not unlink its parent. The native UI
// removal entry instead detaches first, then lets the game drain its queue.
void __fastcall RemoveFixture(uintptr_t self,uintptr_t,uint32_t detach){
    ++removals;detachArgument=detach;
    if(detach){
        renderChildren.erase(std::remove(renderChildren.begin(),renderChildren.end(),self),renderChildren.end());
        WfeSource::Memory::Write(self+0x20,uintptr_t{0});
    }
    retired.push_back(self);
}
void DrainRetired(){auto pending=retired;retired.clear();for(auto self:pending)DestroyFixture(self,0);}
uintptr_t InvalidRenderTarget(){
    for(auto child:renderChildren){
        const auto table=WfeSource::Memory::Value<uintptr_t>(child);
        if(table!=g_image.Address(kTextVtable))return WfeSource::Memory::Value<uintptr_t>(table+0x24);
    }
    return 0;
}
void FirstPartyEntry(DWORD rva,uintptr_t target){
    const auto entry=g_image.Address(rva);DWORD protection=0;
    VirtualProtect(reinterpret_cast<void*>(entry),5,PAGE_EXECUTE_READWRITE,&protection);
    WfeSource::Memory::Write(entry,BYTE{0xE9});
    WfeSource::Memory::Write(entry+1,static_cast<int32_t>(target-entry-5));
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(entry),5);
}
void __fastcall HideFixture(uintptr_t self,uintptr_t){++hides;observedSelf=self;}
void __fastcall ShowFixture(uintptr_t self,uintptr_t){++shows;observedSelf=self;}
int __fastcall FontFixture(uintptr_t self,uintptr_t,const char* path,float size,uint32_t){
    ++fonts;observedSelf=self;observedFont=path;observedSize=size;
    const bool success=!failFont&&!(failMaster&&observedFont=="WFEFonts\\Master.ttf");
    WfeSource::Memory::Write(self+0x30,success?reinterpret_cast<uintptr_t>(flags.data()):uintptr_t{0});
    if(destroyOnFont)DestroyFixture(self,0);
    return fontReturn<0?success:fontReturn;
}
void __fastcall TextFixture(uintptr_t self,uintptr_t,const char* value){
    ++texts;observedSelf=self;observedText=value;
    if(destroyOnSet)DestroyFixture(self,0);
}
void __fastcall FlagsFixture(uintptr_t self,uintptr_t,uint32_t value){observedSelf=self;observedUpdate=value;++layouts;}
void __fastcall PointFixture(uintptr_t self,uintptr_t,uint32_t point,uintptr_t relative,uint32_t relativePoint,float x,float y,uint32_t update){
    observedSelf=self;observedPoint=point;observedRelative=relative;observedRelativePoint=relativePoint;observedX=x;observedY=y;observedUpdate=update;
}
void __fastcall AbsoluteFixture(uintptr_t self,uintptr_t,uint32_t point,float x,float y,uint32_t update){
    observedSelf=self;observedPoint=point;observedX=x;observedY=y;observedUpdate=update;
}
}
int main(){
    using namespace WfeSource;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize()!=nullptr&&!g_installed,"missing Game.dll rejects all frame operations");
    const auto real=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(real&&Signatures(LoadedGame()),"allocator, frame methods, vtable slots and destructor match 1.27a without execution");
    if(real)FreeLibrary(real);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(!image)return 1;g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_threadId=ThreadFixture;g_thread=17;g_installed=true;
    g_api={AllocateFixture,FreeFixture,reinterpret_cast<Construct>(ConstructFixture),reinterpret_cast<Flags>(ImmediateRemoveFixture),
        reinterpret_cast<Unary>(HideFixture),reinterpret_cast<Unary>(ShowFixture),reinterpret_cast<Font>(FontFixture),
        reinterpret_cast<TextValue>(TextFixture),reinterpret_cast<Flags>(FlagsFixture),reinterpret_cast<Flags>(FlagsFixture),
        reinterpret_cast<Flags>(FlagsFixture),reinterpret_cast<PointValue>(PointFixture),reinterpret_cast<Absolute>(AbsoluteFixture)};
    std::array<uintptr_t,100> parent{},button{};
    parent[0]=g_image.Address(0x98C3EC);parent[0xB4/4]=g_image.Address(0x98C4D4);button[0]=g_image.Address(0x98F6A8);
    const auto p=reinterpret_cast<uintptr_t>(parent.data()),b=reinterpret_cast<uintptr_t>(button.data());
    check(InstallDestructor(reinterpret_cast<uintptr_t>(DestructorFixture)),"install real Detours on a first-party destructor fixture");
    Style style;style.size=.02f;style.color=0xFF00FFFF;
    auto text=Create(p,style);
    check(Alive(text)&&observedParent==p&&observedLayer==4&&observedPriority==5000&&constructs==1,
        "allocate and construct a hidden native CTextFrame with the exact parent/layer/priority ABI");
    check(Memory::Value<uint32_t>(text.address+0x1F4)==style.color&&Memory::Value<float>(text.address+0x210)==style.shadowX&&
        (Memory::Value<uint32_t>(text.address+0xC)&2)&&flags[0][0]==0x8C&&hides==1,
        "font, color, native shadow, dirty flags and non-interactive overlay style are applied");
    check(Point(text,4,b,4,.01f,-.02f)&&observedSelf==text.address+0xB4&&observedRelative==b&&observedPoint==4&&
        observedRelativePoint==4&&observedX==.01f&&observedY==-.02f&&observedUpdate==1,
        "point anchoring converts the text body but preserves command-button layout addresses");
    check(Point(text,0,p,0,0,0)&&observedRelative==p+0xB4,"GameUI anchors use its secondary layout object");
    Memory::Write(p,g_image.Address(0x95C768));
    check(Point(text,2,p,2,0,0)&&observedRelative==p+0xB4,"lobby CSimpleTop anchors use the verified secondary layout object");
    Memory::Write(p,g_image.Address(0x98C3EC));
    Memory::Write(b,g_image.Address(0x98F52C));
    check(Point(text,5,b,3,0,0)&&observedRelative==b,"native stat bars use their primary layout address for hero-level anchors");
    Memory::Write(b,g_image.Address(0x98F6A8));
    check(AbsolutePoint(text,2,.79f,.59f)&&observedSelf==text.address+0xB4&&observedPoint==2&&observedX==.79f&&observedY==.59f,
        "absolute anchoring preserves float stack arguments");
    check(ClearPoints(text)&&observedSelf==text.address+0xB4&&observedUpdate==1,"clear-points preserves the native update flag");
    check(!Point(text,9,b,4,0,0)&&!Point(text,4,123,4,0,0)&&!AbsolutePoint(text,4,std::numeric_limits<float>::infinity(),0),
        "invalid anchors, non-finite coordinates and unknown parent layouts are rejected");
    const auto oldTexts=texts;
    check(SetText(text,"12.5")&&SetText(text,"12.5")&&texts==oldTexts+1&&observedText=="12.5",
        "unchanged text is cached without redundant game allocations");
    check(!SetText(text,std::string("a\0b",3))&&!SetText(text,std::string(16385,'x')),"embedded NUL and oversized text are rejected");
    const auto oldShows=shows;check(Show(text,true)&&Show(text,true)&&shows==oldShows+1&&Show(text,false),
        "visibility changes invoke the correct zero-argument show/hide methods once");
    failMaster=true;check(SetStyle(text,style)&&observedFont=="Fonts\\FRIZQT__.TTF","source frames use the native game font without a WFE archive dependency");failMaster=false;
    auto invalid=style;invalid.size=0;check(!SetStyle(text,invalid),"invalid font size is rejected");
    thread=18;const auto beforeAlloc=allocations;
    check(!Alive(text)&&!SetText(text,"foreign")&&!Create(p,style).address&&allocations==beforeAlloc,
        "foreign threads cannot create or mutate game frames");thread=17;
    const auto stale=text;const auto oldDestructors=destructors;
    DestructorFixture(text.address,0);FreeFixture(text.address,nullptr,0,0);
    check(!Alive(stale)&&destructors==oldDestructors+1,"native parent destruction invalidates an owned handle before forwarding");
    text=Create(p,style);
    check(text.address==stale.address&&text.generation!=stale.generation&&Alive(text)&&!Alive(stale),
        "allocator address reuse cannot revive a stale generation");
    auto oldHandle=stale;const auto oldDestroys=destroys;Destroy(oldHandle);
    check(!oldHandle.address&&Alive(text)&&destroys==oldDestroys,"destroying a stale handle preserves a new frame at the same address");
    const auto destroyedAddress=text.address;Destroy(text);
    check(!text.address&&!g_frames.count(destroyedAddress)&&destroys==oldDestroys+1,"owned destruction unlinks and frees exactly once");
    failAlloc=true;check(!Create(p,style).address,"allocation failure creates no owned record");failAlloc=false;
    failCtor=true;const auto oldFrees=frees;check(!Create(p,style).address&&frees==oldFrees+1,"constructor failure frees the raw allocation");failCtor=false;
    failFont=true;const auto failedDestroys=destroys;
    check(!Create(p,style).address&&destroys==failedDestroys+1&&g_frames.empty(),"failed font setup destroys the verified frame");failFont=false;
    destroyOnFont=true;const auto priorLayouts=layouts;check(!Create(p,style).address&&g_frames.empty()&&layouts==priorLayouts,"font callbacks destroying a frame cannot receive later style or layout writes");destroyOnFont=false;
    text=Create(p,style);destroyOnSet=true;
    check(!SetText(text,"destroyed by callback")&&!Alive(text),"synchronous game callbacks cannot leave an iterator or handle alive after destruction");destroyOnSet=false;
    text=Create(p,style);const auto foreignDestroys=destroys;Memory::Write(text.address,uintptr_t{123});Destroy(text);
    check(destroys==foreignDestroys&&g_frames.empty(),"changed class identity yields ownership without invoking a foreign destructor");
    allocated.fill(false);auto a=Create(p,style),c=Create(p,style);Clear();Clear();
    check(g_frames.empty()&&!Alive(a)&&!Alive(c),"map cleanup destroys every owned frame and is idempotent");
    const auto beforeCanceledConstruct=constructs,beforeCanceledFree=frees;
    clearOnAllocate=true;auto canceled=Create(p,style);
    check(!canceled.address&&constructs==beforeCanceledConstruct&&frees==beforeCanceledFree+1&&g_frames.empty(),
        "map cleanup during raw text allocation cancels construction and releases only the unconstructed allocation");
    Destroy(canceled);Clear();
    clearOnConstruct=true;canceled=Create(p,style);
    check(!canceled.address&&g_frames.empty(),
        "map cleanup during text construction removes the unpublished frame instead of registering a late overlay");
    Destroy(canceled);Clear();
    bool abi=true;
    for(unsigned i=0;i<1000;++i){
        auto item=Create(p,style);abi=abi&&Alive(item)&&Point(item,4,b,4,.1f,.2f)&&SetText(item,std::to_string(i))&&
            Show(item,true)&&AbsolutePoint(item,2,.5f,.6f);Destroy(item);
    }
    check(abi&&g_frames.empty(),"1000 create/style/anchor/text/destructor cycles preserve all native calling conventions");
    // Exercise the production native-entry selection, with first-party stubs
    // at both entries. No Game.dll instruction is executed by this regression.
    FirstPartyEntry(0x31FB0,reinterpret_cast<uintptr_t>(DestroyFixture));
    FirstPartyEntry(0xA1870,reinterpret_cast<uintptr_t>(RemoveFixture));
    Memory::Write(g_image.Address(kTextVtable+0x24),g_image.Address(0x99210));
    Memory::Write(g_image.Address(0x95214C+0x24),g_image.Address(0xA6B67C));
    g_api.destroy=NativeBindings(g_image).destroy;treeMode=true;
    auto previousSelection=Create(p,style),currentSelection=Create(p,style);
    const auto queuedHandle=previousSelection;const auto beforeRemoval=removals;
    Destroy(previousSelection);
    check(!InvalidRenderTarget()&&renderChildren.size()==1&&renderChildren.front()==currentSelection.address&&
        removals==beforeRemoval+1&&detachArgument==1,
        "selection changes unlink old text before render traversal can dispatch to Game.dll+A6B67C");
    check(!Alive(queuedHandle)&&!SetText(queuedHandle,"stale")&&Alive(currentSelection),
        "retired text loses source ownership immediately while current selection stays alive");
    Clear();
    check(renderChildren.empty()&&!InvalidRenderTarget(),"map cleanup removes every text from the render tree before deferred deletion");
    DrainRetired();renderChildren.clear();allocated.fill(false);
    failFont=true;const auto failedRemoval=removals;
    check(!Create(p,style).address&&removals==failedRemoval+1&&renderChildren.empty()&&!InvalidRenderTarget(),
        "failed font setup also unlinks the new frame instead of leaving a dead render child");
    failFont=false;DrainRetired();renderChildren.clear();allocated.fill(false);
    bool selectionCycles=true;
    for(unsigned i=0;i<1000;++i){
        auto oldSelection=Create(p,style),newSelection=Create(p,style);
        const auto staleSelection=oldSelection;Destroy(oldSelection);
        selectionCycles=selectionCycles&&!Alive(staleSelection)&&Alive(newSelection)&&!InvalidRenderTarget()&&
            renderChildren.size()==1&&retired.size()==1;
        DrainRetired();Clear();
        selectionCycles=selectionCycles&&renderChildren.empty()&&retired.size()==1&&!InvalidRenderTarget();
        DrainRetired();
    }
    check(selectionCycles&&g_frames.empty()&&retired.empty(),
        "1000 selection/map-exit cycles preserve the render tree and deferred-removal stack arguments");
    // Native 9CE60 stores the font at +30, then dispatches A9D10 -> BD630.
    // That last call leaves a layout-list value in EAX, often zero, rather
    // than a font success flag. Exercise the complete buff drawing seam with
    // the production frame implementation, not WfeSourceFrameFixture mocks.
    std::array<BYTE,0x500> buffGameUi{};
    std::array<BYTE,0x200> portrait{},info{},grid{},buff{};
    std::array<BYTE,0xA00> icon{};
    std::array<uintptr_t,4> row{},items{};
    auto ptr=[](auto& object){return reinterpret_cast<uintptr_t>(object.data());};
    buffUi=ptr(buffGameUi);Memory::Write(buffUi,g_image.Address(0x98C3EC));
    Memory::Write(buffUi+0xB4,g_image.Address(0x98C4D4));
    Memory::Write(buffUi+0x3C4,ptr(portrait));Memory::Write(ptr(portrait)+0x130,ptr(info));Memory::Write(ptr(info)+0x16C,ptr(grid));
    Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(grid)+0x128,1u);Memory::Write(ptr(grid)+0x154,ptr(row));
    row[1]=1;row[2]=ptr(items);items[0]=ptr(icon);
    Memory::Write(ptr(icon),g_image.Address(0x98F148));Memory::Write(ptr(icon)+0x90,1u);Memory::Write(ptr(icon)+0x94,1u);
    Memory::Write(ptr(icon)+0x978,ptr(buff));Memory::Write(ptr(buff),g_image.Address(0x3100));
    Memory::Write(ptr(buff)+0x48,1u);Memory::Write(ptr(buff)+0xAC,12.f);
    FirstPartyEntry(0x2000,reinterpret_cast<uintptr_t>(BuffTypeFixture));FirstPartyEntry(0x2100,reinterpret_cast<uintptr_t>(BuffAuraFixture));
    Memory::Write(g_image.Address(0x3100+0x1C),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3100+0x1E8),g_image.Address(0x2100));
    WfeSourceBuffs::g_image=g_image;WfeSourceBuffs::g_settings=WfeSettings{};WfeSourceBuffs::g_initialized=true;
    WfeSourceBuffs::g_host.inGame=BuffInGameFixture;WfeSourceBuffs::g_host.ui=BuffUiFixture;
    fontReturn=0;WfeSourceBuffs::Pulse();
    const auto duration=WfeSourceBuffs::g_buffs[ptr(icon)].text;
    const auto indicator=WfeSourceBuffs::g_buffs[ptr(icon)].indicator;
    check(Alive(duration)&&WfeSourceSprites::Alive(indicator)&&g_frames[duration.address].text=="12"&&g_frames[duration.address].visible&&
        WfeSourceSprites::displays.at(indicator.generation).icon==ptr(icon)&&renderChildren.size()==1,
        "buff duration renders through production frames when native font layout leaves zero in EAX");
    WfeSourceBuffs::g_settings.BuffDuration=false;WfeSourceBuffs::g_clock=false;WfeSourceBuffs::Pulse();
    check(Alive(duration)&&!g_frames[duration.address].visible&&WfeSourceSprites::Alive(indicator),
        "the full buff/frame path preserves independent duration and progress switches");
    WfeSourceBuffs::g_settings.BuffDuration=true;WfeSourceBuffs::g_settings.BuffUpgradedBar=true;WfeSourceBuffs::g_settings.BuffTextSize=2.5;
    WfeSourceBuffs::g_clock=false;WfeSourceBuffs::Pulse();
    check(Alive(duration)&&observedSize==.025f,
        "custom buff size reaches the production native font ABI");
    WfeSourceBuffs::Leaving();DrainRetired();
    failFont=true;fontReturn=1;
    const auto missingFont=Create(p,style);
    check(!missingFont.address&&g_frames.empty()&&renderChildren.empty(),
        "nonzero native layout EAX cannot accept a missing font object");
    if(missingFont.address){auto cleanup=missingFont;Destroy(cleanup);}DrainRetired();
    failFont=false;fontReturn=-1;
    treeMode=false;
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_destructor),reinterpret_cast<PVOID>(DestructorHook));check(DetourTransactionCommit()==NO_ERROR,"destructor fixture detaches cleanly");}
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

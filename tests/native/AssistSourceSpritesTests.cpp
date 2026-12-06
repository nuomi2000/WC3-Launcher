#include "../../dllloader/dllloader/AssistSourceSprites.cpp"
#include "../../dllloader/dllloader/AssistSourceBuffs.cpp"
#include "../../dllloader/dllloader/AssistSourceCooldowns.cpp"
#include <iostream>
#include <vector>
#include <limits>

namespace WfeSourceSpriteAssets {
bool Ready(){return false;}
const char* Prepare(HMODULE,const std::wstring&){return "Fixture assets are controlled explicitly";}
}
namespace WfeSourceWindow {bool InGame(){return false;}uintptr_t GameUi(){return 0;}}
namespace WfeSourceFrames {
Text fixtureText;std::string fixtureValue;bool fixtureVisible=false;uint64_t fixtureGeneration=0;
const char* Initialize(){return nullptr;}
Text Create(uintptr_t,const Style&,uint32_t,uint32_t){return fixtureText={1,++fixtureGeneration};}
bool Alive(Text text){return text.generation&&text.generation==fixtureText.generation;}
bool SetText(Text text,std::string_view value){if(!Alive(text))return false;fixtureValue.assign(value.data(),value.size());return true;}
bool SetStyle(Text text,const Style&){return Alive(text);}
bool Show(Text text,bool value){if(!Alive(text))return false;fixtureVisible=value;return true;}
bool ClearPoints(Text text){return Alive(text);}
bool Point(Text text,uint32_t,uintptr_t,uint32_t,float,float){return Alive(text);}
bool AbsolutePoint(Text text,uint32_t,float,float){return Alive(text);}
void Destroy(Text& text){if(Alive(text))fixtureText={};text={};}
void Clear(){fixtureText={};}
}
namespace {
using namespace WfeSource;using namespace WfeSourceSprites;
struct Slot {std::array<BYTE,0x1B0> bytes{};bool allocated=false;uintptr_t model=0;};
std::array<Slot,8> pool{};
std::array<BYTE,0x1A4> modelBytes{};
std::vector<uintptr_t> renderChildren,simpleChildren,retired;
DWORD thread=17;bool failAssets=false,failFrame=false,failModel=false,failLoad=false,failGlue=false,failAnimation=false,removeOnSeek=false;
unsigned prepared=0,allocated=0,freed=0,modelCreates=0,modelFrees=0,attachments=0,removes=0,glueBases=0,seeks=0,hidden=0,shown=0;
uintptr_t observedUi=0,observedIcon=0,observedFrame=0,observedModel=0;
uint32_t observedLayer=0,observedPriority=0,observedDeleteFlags=0,observedTagFallback=0;
std::array<uint32_t,4> loadArguments{};
std::string loadPath,tagName;float seekTime=-1;
std::array<BYTE,0x1B0> cooldownFrame{};
std::array<BYTE,0x1A4> cooldownModel{};
std::array<BYTE,0x24> cooldownResource{};
std::array<char,1024> cooldownPath{};
uintptr_t cooldownModelPointer=0;
unsigned cooldownLoads=0;
int retireConstructionAt=0;unsigned animations=0;
bool replaceOnDetach=false;Sprite detachmentSuccessor;
bool notifySourceLayout=false;
void RetireConstruction(int stage){if(retireConstructionAt==stage){retireConstructionAt=0;Clear();}}
bool retireCooldownOnLoad=false;
bool recreateCooldownOnLoad=false;
unsigned cooldownAnimationFlags=99;
void __fastcall ReleaseFixture(uintptr_t model,uintptr_t);
__declspec(noinline) void __fastcall FrameDtorFixture(uintptr_t frame,uintptr_t);
__declspec(noinline) uintptr_t __fastcall FrameDeleteFixture(uintptr_t frame,uintptr_t,uint32_t flags);
void __fastcall CooldownLoadFixture(uintptr_t model,const char* path,uint32_t a,uint32_t b,uint32_t c,uint32_t flags){
    ++cooldownLoads;loadArguments={a,b,c,flags};loadPath=path;
    std::strncpy(cooldownPath.data(),path,cooldownPath.size()-1);
    Memory::Write(model+0x60,reinterpret_cast<uintptr_t>(cooldownResource.data()));
    Memory::Write(model+0x20,failLoad&&loadPath==WfeSourceSpriteAssets::CooldownModel?uintptr_t{0}:reinterpret_cast<uintptr_t>(cooldownResource.data()));
    if(retireCooldownOnLoad)FrameDtorFixture(reinterpret_cast<uintptr_t>(cooldownFrame.data()),0);
    if(recreateCooldownOnLoad){
        recreateCooldownOnLoad=false;const auto frame=reinterpret_cast<uintptr_t>(cooldownFrame.data());
        FrameDtorFixture(frame,0);Memory::Write(frame,g_image.Address(kFrameVtable));
        std::strcpy(cooldownPath.data(),"UI\\Feedback\\Cooldown\\RecreatedMap.mdx");SetCooldownArt(frame,true);
    }
}
uintptr_t __fastcall RetainFixture(uintptr_t model,uintptr_t){
    Memory::Write(model+4,Memory::Value<uint32_t>(model+4)+1);return model;
}
void __fastcall CooldownAttachFixture(uintptr_t frame,uintptr_t,uintptr_t model,uint32_t index,uintptr_t attachment){
    if(frame!=reinterpret_cast<uintptr_t>(cooldownFrame.data())||model!=cooldownModelPointer||index!=0xFFFFFFFF||attachment)return;
    ReleaseFixture(model,0);RetainFixture(model,0);++attachments;
}
uintptr_t buffUi=0;DWORD buffTick=100;bool buffInGame=true;
uintptr_t BuffUiFixture(){return buffUi;}DWORD WINAPI BuffTickFixture(){return buffTick;}bool BuffGameFixture(){return buffInGame;}
uint32_t __fastcall BuffClassFixture(uintptr_t,uintptr_t){return 0x42666572;}
int __fastcall BuffAuraFixture(uintptr_t,uintptr_t){return 0;}
void Jump(uintptr_t address,uintptr_t target){
    std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);
    std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());
}
DWORD WINAPI ThreadFixture(){return thread;}
const char* PrepareFixture(){++prepared;return failAssets?"Fixture: missing model archive":nullptr;}
Slot* Find(uintptr_t self){for(auto& slot:pool)if(reinterpret_cast<uintptr_t>(slot.bytes.data())==self)return &slot;return nullptr;}
uintptr_t __stdcall AllocateFixture(size_t size,const char*,uint32_t,uint32_t){
    if(size!=0x1B0&&size!=0x128)return 0;
    if(size==0x128&&failGlue)return 0;
    for(auto& slot:pool)if(!slot.allocated){slot.bytes.fill(0);slot.model=0;slot.allocated=true;++allocated;return reinterpret_cast<uintptr_t>(slot.bytes.data());}
    return 0;
}
void __stdcall FreeFixture(uintptr_t self,const char*,uint32_t,uint32_t){if(auto slot=Find(self)){slot->allocated=false;++freed;}}
uintptr_t __fastcall FrameFixture(uintptr_t self,uintptr_t,uintptr_t ui,uint32_t layer,uint32_t priority){
    observedUi=ui;observedLayer=layer;observedPriority=priority;
    if(failFrame)return 0;
    Memory::Write(self,g_image.Address(kFrameVtable));Memory::Write(self+0xB4,g_image.Address(kBodyVtable));
    Memory::Write(self+0x178,reinterpret_cast<uintptr_t>(&Find(self)->model));
    renderChildren.push_back(self);return self;
}
uintptr_t __fastcall FactoryFixture(uint32_t type,uintptr_t unused){
    if(type!=1||unused||failModel||Memory::Value<uint32_t>(reinterpret_cast<uintptr_t>(modelBytes.data())+4))return 0;
    modelBytes.fill(0);const auto model=reinterpret_cast<uintptr_t>(modelBytes.data());
    Memory::Write(model,g_image.Address(kModelVtable));Memory::Write(model+4,1u);++modelCreates;return model;
}
uintptr_t __fastcall FlagsFixture(uint32_t type,uintptr_t unused){return type==1&&!unused?0x220:0;}
void __fastcall LoadFixture(uintptr_t model,const char* path,uint32_t a,uint32_t b,uint32_t c,uint32_t flags){
    observedModel=model;loadPath=path;loadArguments={a,b,c,flags};
    if(failLoad)return;
    Memory::Write(model+0x20,reinterpret_cast<uintptr_t>(modelBytes.data()));Memory::Write(model+0x30,reinterpret_cast<uintptr_t>(modelBytes.data()));
    Memory::Write(model+0x2C,int16_t{-2});
    // A rotated matrix must preserve its orientation when scaled.
    const std::array<float,9> rotation{0,1,0,-1,0,0,0,0,1};Memory::Write(model+0x108,rotation);RetireConstruction(2);
}
void __fastcall ReleaseFixture(uintptr_t model,uintptr_t){
    const auto count=Memory::Value<uint32_t>(model+4);
    if(count){Memory::Write(model+4,count-1);if(count==1)++modelFrees;}
}
void __fastcall AttachFixture(uintptr_t frame,uintptr_t unused,uintptr_t model,uint32_t index,uintptr_t attachment){
    if(unused||index!=0xFFFFFFFF||attachment)return;
    ++attachments;auto slot=Find(frame);if(!slot)return;
    if(slot->model)ReleaseFixture(slot->model,0);
    slot->model=model;Memory::Write(frame+0x174,1u);
    if(model)Memory::Write(model+4,Memory::Value<uint32_t>(model+4)+1);
    if(!model&&replaceOnDetach){
        replaceOnDetach=false;
        renderChildren.erase(std::remove(renderChildren.begin(),renderChildren.end(),frame),renderChildren.end());
        FrameDeleteFixture(frame,0,1);failGlue=false;
        detachmentSuccessor=CreateDuration(observedUi,observedIcon);
    }
}
void __fastcall RemoveFixture(uintptr_t frame,uintptr_t,uint32_t detach){
    if(detach!=1)return;++removes;
    renderChildren.erase(std::remove(renderChildren.begin(),renderChildren.end(),frame),renderChildren.end());retired.push_back(frame);
}
void __fastcall BaseGlueFixture(uintptr_t glue,uintptr_t){
    ++glueBases;simpleChildren.erase(std::remove(simpleChildren.begin(),simpleChildren.end(),glue),simpleChildren.end());
    if(notifySourceLayout)WfeSourceBuffs::Layout::DtorHook(glue+0xB4,0);
    Memory::Write(glue,g_image.Address(0x95C8A4));
}
__declspec(noinline) void __fastcall FrameDtorFixture(uintptr_t frame,uintptr_t){
    Memory::Write(frame,g_image.Address(0x95214C));
}
__declspec(noinline) uintptr_t __fastcall FrameDeleteFixture(uintptr_t frame,uintptr_t,uint32_t flags){
    observedDeleteFlags=flags;Memory::Write(frame,g_image.Address(0x95214C));
    if(flags&1)FreeFixture(frame,nullptr,0,0);return frame;
}
__declspec(noinline) void __fastcall GlueDtorFixture(uintptr_t glue,uintptr_t){
    RemoveFixture(Memory::Value<uintptr_t>(glue+0x124),0,1);BaseGlueFixture(glue,0);
}
uintptr_t __fastcall DeleteGlueFixture(uintptr_t glue,uintptr_t,uint32_t flags){
    GlueDtorFixture(glue,0);if(flags&1)FreeFixture(glue,nullptr,0,0);return glue;
}
uintptr_t __fastcall GlueFixture(uintptr_t self,uintptr_t,uintptr_t icon,uintptr_t frame){
    observedIcon=icon;observedFrame=frame;Memory::Write(self,g_image.Address(kGlueVtable));Memory::Write(self+0x124,frame);
    simpleChildren.push_back(self);RetireConstruction(3);return self;
}
void __fastcall HideFixture(uintptr_t frame,uintptr_t){++hidden;Memory::Write(frame+0xB0,Memory::Value<uint32_t>(frame+0xB0)|1u);RetireConstruction(1);}
void __fastcall ShowFixture(uintptr_t frame,uintptr_t){++shown;Memory::Write(frame+0xB0,Memory::Value<uint32_t>(frame+0xB0)&~1u);}
uint32_t __fastcall TagFixture(const char* name,uint32_t fallback){tagName=name;observedTagFallback=fallback;RetireConstruction(4);return 47;}
float __fastcall AnimationFixture(uintptr_t model,const uint32_t* tags,uint32_t count,uint32_t flags){
    ++animations;
    cooldownAnimationFlags=flags;
    if(!failAnimation&&tags&&*tags==47&&count==1&&flags==2)Memory::Write(model+0x2C,int16_t{0});
    return 1;
}
void __fastcall SeekFixture(uintptr_t model,uintptr_t,float seconds){
    ++seeks;observedModel=model;seekTime=seconds;
    if(removeOnSeek&&!g_frames.empty())DeleteGlueFixture(g_frames.begin()->second.glue,0,1);
}
void Drain(){auto queue=retired;retired.clear();for(auto frame:queue)FrameDeleteFixture(frame,0,1);}
void Bind(){
    g_api={AllocateFixture,FreeFixture,reinterpret_cast<FrameCtor>(FrameFixture),reinterpret_cast<GlueCtor>(GlueFixture),
        FactoryFixture,FlagsFixture,LoadFixture,AttachFixture,reinterpret_cast<Unary>(ReleaseFixture),
        reinterpret_cast<Remove>(RemoveFixture),reinterpret_cast<Delete>(DeleteGlueFixture),reinterpret_cast<Unary>(BaseGlueFixture),
        reinterpret_cast<Unary>(HideFixture),reinterpret_cast<Unary>(ShowFixture),TagFixture,AnimationFixture,reinterpret_cast<Seek>(SeekFixture),
        reinterpret_cast<Retain>(RetainFixture)};
}
}
int main(){
    using namespace WfeSource;using namespace WfeSourceSprites;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize({})!=nullptr,"missing game image rejects native sprite installation");
    const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&Signatures(LoadedGame()),"all sprite construction, animation, reference and lifecycle instructions match 1.27a without execution");
    if(original)FreeLibrary(original);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_thread=17;g_host={PrepareFixture,ThreadFixture};g_installed=true;Bind();
    check(Install(reinterpret_cast<uintptr_t>(FrameDtorFixture),reinterpret_cast<uintptr_t>(FrameDeleteFixture),reinterpret_cast<uintptr_t>(GlueDtorFixture)),
        "first-party fixtures install all native sprite and glue destructor hooks");
    Memory::Write(g_image.Address(0xBED148),11u);Memory::Write(g_image.Address(0xBED144),22u);Memory::Write(g_image.Address(0xBED140),33u);
    std::array<BYTE,0x500> ui{};std::array<BYTE,0xA00> icon{};const auto parent=reinterpret_cast<uintptr_t>(ui.data()),anchor=reinterpret_cast<uintptr_t>(icon.data());
    Memory::Write(parent,g_image.Address(0x98C3EC));Memory::Write(anchor,g_image.Address(0x98F148));
    const auto beforeInvalid=prepared;
    check(!CreateDuration(0,anchor).address&&!CreateDuration(parent,1).address&&prepared==beforeInvalid&&allocated==0,
        "invalid native UI and icon identities fail before model preparation or frame allocation");
    auto sprite=CreateDuration(parent,anchor);
    check(Alive(sprite),"duration indicators construct an actual native sprite model and icon glue instead of text bars");
    if(!Alive(sprite))return 1;
    check(observedUi==parent&&observedLayer==0&&observedPriority==5000&&observedIcon==anchor&&observedFrame==sprite.address,
        "native duration frames retain the original UI layer, render priority and icon attachment ABI");
    check(loadPath==WfeSourceSpriteAssets::DurationModel&&loadArguments==std::array<uint32_t,4>{11,22,33,0x220}&&prepared==1,
        "embedded resources are prepared before native model loading with the original three object tables and flags");
    check(tagName=="stand"&&observedTagFallback==4&&Memory::Value<int16_t>(observedModel+0x2C)==0,
        "stand animation resolves through the native tag parser and selects sequence zero with original flags");
    check(Memory::Value<float>(observedModel+0xE8)==1&&Memory::Value<float>(observedModel+0x190)==0&&
        (Memory::Value<BYTE>(observedModel+0x181)&8)&&Memory::Value<uint32_t>(observedModel+4)==1&&hidden==1&&shown==1,
        "native model opacity and frozen animation preserve a single frame-owned reference");
    check(Memory::Value<float>(observedModel+0x10C)==.4f&&Memory::Value<float>(observedModel+0x114)==-.6f&&
        Memory::Value<float>(observedModel+0x128)==1&&Memory::Value<float>(observedModel+0x108)==0,
        "original indicator dimensions preserve a rotated model matrix rather than resetting its orientation");
    check(Progress(sprite,.75f)&&seekTime==.25f,"remaining duration seeks the original model using elapsed seconds rather than a reversed progress ratio");
    const auto unchanged=seeks;check(Progress(sprite,.75f)&&seeks==unchanged,"unchanged model progress does not repeat native seek calls");
    check(Progress(sprite,2)&&seekTime==0&&Progress(sprite,-1)&&seekTime==1&&!Progress(sprite,std::numeric_limits<float>::quiet_NaN()),
        "native sprite progress clamps finite duration fractions and rejects non-finite input");
    {
        const auto hBefore=hidden,sBefore=shown;
        check(Show(sprite,true)&&shown==sBefore&&Show(sprite,false)&&hidden==hBefore+1&&Show(sprite,false)&&hidden==hBefore+1&&
            Show(sprite,true)&&shown==sBefore+1&&Show(sprite,true)&&shown==sBefore+1,
            "R-04 WfeSourceSprites::Show toggles native hide/show idempotently without redundant calls");
        // R-04 ghosting regression: native CSimpleGlue::Show clears frame+0xB0 bit 0 directly on unit/slot refresh.
        // Show(sprite, false) must observe live native flags and re-hide instead of skipping due to stale cache.
        check(Show(sprite,false),"sprite hides cleanly before external native show simulation");
        const auto hGhostBefore=hidden;
        Memory::Write(sprite.address+0xB0,Memory::Value<uint32_t>(sprite.address+0xB0)&~1u);
        const bool hidGhost=Show(sprite,false)&&hidden==hGhostBefore+1&&(Memory::Value<uint32_t>(sprite.address+0xB0)&1u)!=0u;
        // Symmetrically, if native hides frame+0xB0 bit 0 externally while cache thinks visible, Show(sprite, true) must re-show.
        check(Show(sprite,true),"sprite shows cleanly before external native hide simulation");
        const auto sHiddenBefore=shown;
        Memory::Write(sprite.address+0xB0,Memory::Value<uint32_t>(sprite.address+0xB0)|1u);
        const bool reshowOk=Show(sprite,true)&&shown==sHiddenBefore+1&&(Memory::Value<uint32_t>(sprite.address+0xB0)&1u)==0u;
        check(hidGhost&&reshowOk,
            "R-04 WfeSourceSprites::Show checks live CSpriteFrame+0xB0 bit 0 so external CSimpleGlue::Show/Hide never leaves ghost or missing indicators");
    }
    const auto stale=sprite;thread=18;const auto createdBefore=allocated;Destroy(sprite);
    check(sprite.generation==stale.generation&&!Alive(sprite)&&!Progress(sprite,.5f)&&!CreateDuration(parent,anchor).address&&allocated==createdBefore,
        "foreign threads cannot alter sprite handles, progress, resources or native UI objects");thread=17;
    Destroy(sprite);check(!sprite.address&&!Alive(stale)&&renderChildren.empty()&&simpleChildren.empty()&&g_frames.empty()&&g_glues.empty()&&modelFrees==1&&removes==1,
        "removing a duration indicator unlinks its glue and frame before deferred destruction and releases its model once");
    Drain();auto reused=CreateDuration(parent,anchor);
    check(Alive(reused)&&reused.address==stale.address&&reused.generation!=stale.generation&&!Alive(stale)&&!Progress(stale,.5f),
        "reallocated native frame addresses never revive stale duration handles");
    const auto orphanGlue=g_frames.at(reused.address).glue;const auto beforeOrphan=removes;
    FrameDeleteFixture(reused.address,0,1);
    check(!Alive(reused)&&g_frames.empty()&&g_glues.at(orphanGlue).orphaned&&observedDeleteFlags==1,
        "native virtual frame deletion invalidates ownership before forwarding its flags and return ABI");
    // The game has already removed this frame from its own tree in this case.
    renderChildren.clear();DeleteGlueFixture(orphanGlue,0,1);
    check(removes==beforeOrphan&&g_glues.empty()&&simpleChildren.empty(),
        "later parent glue teardown skips only the already-destroyed child and still unlinks the simple frame");
    auto nondeleting=CreateDuration(parent,anchor);const auto nondeleteGlue=g_frames.at(nondeleting.address).glue;
    FrameDtorFixture(nondeleting.address,0);
    check(!Alive(nondeleting)&&g_frames.empty()&&g_glues.at(nondeleteGlue).orphaned,
        "nondeleting frame destructor paths also release models and invalidate duration ownership");
    renderChildren.clear();FreeFixture(nondeleting.address,nullptr,0,0);DeleteGlueFixture(nondeleteGlue,0,1);
    auto callback=CreateDuration(parent,anchor);removeOnSeek=true;
    check(!Progress(callback,.5f)&&g_frames.empty()&&simpleChildren.empty(),"synchronous native destruction during a seek cannot update a retired duration record");
    removeOnSeek=false;Drain();
    for(int failure=0;failure<6;++failure){
        failAssets=failure==0;failFrame=failure==1;failModel=failure==2;failLoad=failure==3;failGlue=failure==4;failAnimation=failure==5;
        const auto modelBefore=modelCreates,freeBefore=modelFrees;const auto result=CreateDuration(parent,anchor);
        check(!result.address&&g_frames.empty()&&g_glues.empty()&&simpleChildren.empty()&&renderChildren.empty()&&modelCreates-modelBefore==modelFrees-freeBefore,
            "resource, constructor, factory, model, glue and animation failures leave no live native indicator or model reference");
        Drain();
    }
    failAssets=failFrame=failModel=failLoad=failGlue=failAnimation=false;
    auto cleared=CreateDuration(parent,anchor);Clear();
    check(!Alive(cleared)&&g_frames.empty()&&g_glues.empty()&&renderChildren.empty()&&simpleChildren.empty(),
        "map teardown clears every owned duration sprite and orphaned glue");
    Drain();
    std::array<BYTE,0x200> portrait{},info{},grid{},buff{};std::array<uintptr_t,4> row{},items{};
    const auto ptr=[](auto& data){return reinterpret_cast<uintptr_t>(data.data());};
    buffUi=parent;Memory::Write(parent+0x3C4,ptr(portrait));Memory::Write(ptr(portrait)+0x130,ptr(info));Memory::Write(ptr(info)+0x16C,ptr(grid));
    Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(grid)+0x128,1u);Memory::Write(ptr(grid)+0x154,ptr(row));
    row[1]=1;row[2]=ptr(items);items[0]=anchor;
    Memory::Write(anchor+0x90,.0165f);Memory::Write(anchor+0x94,.018f);Memory::Write(anchor+0x978,ptr(buff));
    Memory::Write(ptr(buff),g_image.Address(0x3000));Memory::Write(ptr(buff)+0x48,1u);Memory::Write(ptr(buff)+0xAC,12.f);
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(BuffClassFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(BuffAuraFixture));
    Memory::Write(g_image.Address(0x3000+0x1C),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3000+0x1E8),g_image.Address(0x2100));
    WfeSourceBuffs::g_image=g_image;WfeSourceBuffs::g_settings=WfeSettings{};WfeSourceBuffs::g_initialized=true;
    WfeSourceBuffs::g_host={BuffGameFixture,BuffUiFixture,BuffTickFixture};WfeSourceBuffs::Pulse();
    auto routed=WfeSourceBuffs::g_buffs.at(anchor).indicator;
    check(Alive(routed)&&WfeSourceFrames::fixtureValue=="12"&&WfeSourceFrames::fixtureVisible&&seekTime==0&&g_frames.size()==1,
        "production buff discovery constructs and seeks the actual native sprite implementation while retaining separate duration text");
    Memory::Write(ptr(buff)+0xAC,6.f);buffTick+=100;WfeSourceBuffs::Pulse();
    check(Alive(routed)&&seekTime==.5f&&WfeSourceFrames::fixtureValue=="6",
        "production buff timer updates reach native model animation with the original elapsed direction");
    WfeSourceBuffs::g_settings.BuffDuration=false;buffTick+=100;WfeSourceBuffs::Pulse();
    check(Alive(routed)&&!WfeSourceFrames::fixtureVisible,"disabling duration text leaves the production native model indicator active");
    {
        const auto allocBefore=allocated,modelsBefore=modelCreates,hideBefore=hidden,showBefore=shown;
        Memory::Write(ptr(buff)+0xAC,0.f);buffTick+=100;WfeSourceBuffs::Pulse();
        const bool hiddenOnExpire=Alive(routed)&&hidden==hideBefore+1&&allocated==allocBefore&&modelCreates==modelsBefore;
        Memory::Write(ptr(buff)+0xAC,6.f);buffTick+=100;WfeSourceBuffs::Pulse();
        check(hiddenOnExpire&&Alive(routed)&&WfeSourceBuffs::g_buffs.at(anchor).indicator.generation==routed.generation&&
            shown==showBefore+1&&allocated==allocBefore&&modelCreates==modelsBefore,
            "R-04 production buff expiry/reapply hides and reuses the native sprite indicator with zero frame or model reallocation");
    }
    WfeSourceBuffs::g_settings.BuffIndicator=false;WfeSourceBuffs::g_settings.BuffDuration=true;buffTick+=100;
    WfeSourceBuffs::Layout::g_thread=GetCurrentThreadId();notifySourceLayout=true;WfeSourceBuffs::Pulse();notifySourceLayout=false;
    WfeSourceBuffs::Layout::g_thread=0;
    check(!Alive(routed)&&g_frames.empty()&&g_glues.empty()&&WfeSourceFrames::fixtureVisible,
        "disabling the indicator removes native model and glue objects while retaining production duration text");Drain();
    check(WfeSourceBuffs::g_buffs.size()==1&&WfeSourceFrames::fixtureText.generation&&WfeSourceFrames::fixtureVisible,
        "shared native layout destruction of a source-owned indicator does not retire its live buff or independent duration text");
    WfeSourceBuffs::g_settings.BuffIndicator=true;buffTick+=100;WfeSourceBuffs::Pulse();routed=WfeSourceBuffs::g_buffs.at(anchor).indicator;
    buffInGame=false;WfeSourceBuffs::Pulse();
    check(!Alive(routed)&&WfeSourceBuffs::g_buffs.empty()&&g_frames.empty()&&g_glues.empty()&&simpleChildren.empty()&&renderChildren.empty(),
        "actual buff map-exit routing clears native sprite, glue and duration ownership before game teardown");
    Drain();check(allocated==freed&&modelCreates==modelFrees,"all first-party frame allocations and native sprite references balance after lifecycle tests");
    bool abi=true;
    for(unsigned i=0;i<128;++i){
        auto repeated=CreateDuration(parent,anchor);
        abi=abi&&Alive(repeated)&&Progress(repeated,static_cast<float>(i%101)/100);
        Destroy(repeated);Drain();
    }
    check(abi&&allocated==freed&&modelCreates==modelFrees&&g_frames.empty()&&g_glues.empty(),
        "128 native duration construction, tag, animation, seek and teardown cycles preserve stack outputs and balanced ownership");
    const auto cf=ptr(cooldownFrame),cm=ptr(cooldownModel),cr=ptr(cooldownResource);
    cooldownModelPointer=cm;Memory::Write(cf,g_image.Address(kFrameVtable));Memory::Write(cf+0xB4,g_image.Address(kBodyVtable));
    Memory::Write(cf+0x174,1u);Memory::Write(cf+0x178,reinterpret_cast<uintptr_t>(&cooldownModelPointer));
    Memory::Write(cm,g_image.Address(0x9646F4));Memory::Write(cm+4,1u);Memory::Write(cm+0x60,cr);
    Memory::Write(cm+0x20,cr);Memory::Write(cr+0x1C,reinterpret_cast<uintptr_t>(cooldownPath.data()));
    std::strcpy(cooldownPath.data(),"UI\\Feedback\\Cooldown\\CustomMap.mdx");g_api.load=CooldownLoadFixture;g_api.attach=CooldownAttachFixture;
    const auto noNewFrames=allocated;
    check(SetCooldownArt(cf,true)&&loadPath=="WFEModels\\CooldownUI\\Model.mdx"&&cooldownLoads==1&&allocated==noNewFrames,
        "cooldown override replaces native artwork in place without allocating another frame or timer");
    check(SetCooldownArt(cf,false)&&std::string(cooldownPath.data())=="UI\\Feedback\\Cooldown\\CustomMap.mdx"&&cooldownLoads==2,
        "disabling cooldown override restores the map's original model path");
    check(Memory::Value<uint32_t>(cm+4)==1&&loadArguments==std::array<uint32_t,4>{11,22,33,0x220}&&cooldownModelPointer==cm,
        "in-place cooldown replacement keeps the native model identity and balances temporary references using the verified load ABI");
    for(const auto vt:{0x9646F4u,0x9648D4u,0x9647BCu,0x96485Cu}){
        Memory::Write(cm,g_image.Address(vt));Memory::Write(cm+0x7C,cm+0x7C);
        const auto loads=cooldownLoads;const bool applied=SetCooldownArt(cf,true);
        check(applied&&SetCooldownArt(cf,true)&&cooldownLoads==loads+1,
            "all four native sprite types replace cooldown art once without restarting it on each refresh");
        if(vt==0x9647BCu||vt==0x96485Cu)check(cooldownAnimationFlags==0,"Uber cooldown art uses the original stand animation flags");
        check(SetCooldownArt(cf,false)&&Memory::Value<uint32_t>(cm+4)==1,"all sprite variants restore original art with balanced references");
    }
    Memory::Write(cm,g_image.Address(0x96485C));Memory::Write(cm+0x24,cr);
    const auto attachedLoads=cooldownLoads;
    check(!SetCooldownArt(cf,true)&&cooldownLoads==attachedLoads,"custom parent attachments remain untouched by cooldown art replacement");Memory::Write(cm+0x24,uintptr_t{0});
    Memory::Write(cm+0x7C,cr);
    check(!SetCooldownArt(cf,true)&&cooldownLoads==attachedLoads,"custom child attachment trees remain owned by their creating plugin");Memory::Write(cm+0x7C,cm+0x7C);
    thread=18;check(!SetCooldownArt(cf,true)&&cooldownLoads==attachedLoads,"foreign threads cannot replace native cooldown models");thread=17;
    failAssets=true;check(!SetCooldownArt(cf,true)&&g_cooldowns.empty()&&cooldownLoads==attachedLoads,"missing cooldown model resources leave native artwork unchanged");failAssets=false;
    failLoad=true;check(!SetCooldownArt(cf,true)&&g_cooldowns.empty()&&std::string(cooldownPath.data())=="UI\\Feedback\\Cooldown\\CustomMap.mdx"&&Memory::Value<uint32_t>(cm+4)==1,
        "failed cooldown model loading restores the original path without leaking native references");failLoad=false;
    check(SetCooldownArt(cf,true),"cooldown art can recover after a transient resource failure");
    std::strcpy(cooldownPath.data(),"OtherPlugin\\Cooldown.mdx");const auto externalLoads=cooldownLoads;
    check(!SetCooldownArt(cf,true)&&SetCooldownArt(cf,false)&&cooldownLoads==externalLoads&&std::string(cooldownPath.data())=="OtherPlugin\\Cooldown.mdx",
        "another plugin's replacement art yields ownership and survives cleanup");
    std::strcpy(cooldownPath.data(),"UI\\Feedback\\Cooldown\\CustomMap.mdx");SetCooldownArt(cf,true);FrameDtorFixture(cf,0);
    Memory::Write(cf,g_image.Address(kFrameVtable));const auto retiredLoads=cooldownLoads;
    check(g_cooldowns.empty()&&SetCooldownArt(cf,false)&&cooldownLoads==retiredLoads,
        "native frame destruction retires cooldown snapshots before same-address reuse");
    std::strcpy(cooldownPath.data(),"UI\\Feedback\\Cooldown\\CustomMap.mdx");retireCooldownOnLoad=true;
    check(!SetCooldownArt(cf,true)&&g_cooldowns.empty(),"native destruction during model loading cannot reattach or revive a retired cooldown frame");retireCooldownOnLoad=false;
    Memory::Write(cf,g_image.Address(kFrameVtable));std::strcpy(cooldownPath.data(),"UI\\Feedback\\Cooldown\\CustomMap.mdx");
    std::array<BYTE,0x800> command{};std::array<BYTE,0x180> commands{};std::array<uintptr_t,4> cooldownRow{},cooldownItems{};
    Memory::Write(parent+0x3C8,ptr(commands));Memory::Write(ptr(commands)+0x124,1u);Memory::Write(ptr(commands)+0x128,1u);
    Memory::Write(ptr(commands)+0x154,ptr(cooldownRow));cooldownRow[1]=1;cooldownRow[2]=ptr(cooldownItems);cooldownItems[0]=ptr(command);
    Memory::Write(ptr(command),g_image.Address(0x98F6A8));Memory::Write(ptr(command)+0x19C,cf);
    WfeSourceCooldowns::g_image=g_image;WfeSourceCooldowns::g_initialized=true;WfeSourceCooldowns::g_settings=WfeSettings{};
    WfeSourceCooldowns::g_settings.CooldownOverrideIndicator=true;WfeSourceCooldowns::g_host={BuffGameFixture,BuffUiFixture,BuffTickFixture};buffInGame=true;
    Memory::Write(cf+0x188,12345u);WfeSourceCooldowns::Pulse();
    check(std::string(cooldownPath.data())==WfeSourceSpriteAssets::CooldownModel&&Memory::Value<uint32_t>(cf+0x188)==12345,
        "production command discovery reaches actual native cooldown art without modifying the native timer state");
    WfeSourceCooldowns::g_settings.Cooldowns=false;WfeSourceCooldowns::Pulse();
    check(g_cooldowns.empty()&&WfeSourceCooldowns::g_buttons.empty()&&std::string(cooldownPath.data())=="UI\\Feedback\\Cooldown\\CustomMap.mdx",
        "the master cooldown switch restores actual artwork even when the command has no active countdown");
    WfeSourceCooldowns::g_settings.Cooldowns=true;buffTick+=100;WfeSourceCooldowns::Pulse();buffInGame=false;WfeSourceCooldowns::Pulse();
    check(g_cooldowns.empty()&&std::string(cooldownPath.data())=="UI\\Feedback\\Cooldown\\CustomMap.mdx",
        "production map exit restores native cooldown art and retires its ownership");
    bool cooldownAbi=true;for(unsigned i=0;i<128;++i)cooldownAbi=cooldownAbi&&SetCooldownArt(cf,true)&&SetCooldownArt(cf,false)&&Memory::Value<uint32_t>(cm+4)==1;
    check(cooldownAbi&&g_cooldowns.empty(),"128 native cooldown replacement and restoration cycles preserve stack outputs and references");
    recreateCooldownOnLoad=true;
    check(!SetCooldownArt(cf,true)&&g_cooldowns.size()==1&&g_cooldowns.at(cf).original=="UI\\Feedback\\Cooldown\\RecreatedMap.mdx",
        "an interrupted native load preserves artwork ownership created by a synchronous same-address replacement");
    ClearCooldownArt();check(g_cooldowns.empty()&&std::string(cooldownPath.data())=="UI\\Feedback\\Cooldown\\RecreatedMap.mdx",
        "the newly recreated cooldown frame restores its own original path instead of an abandoned snapshot");
    Bind();Clear();Drain();
    for(int stage=1;stage<=4;++stage){
        const auto beforeModels=modelCreates,beforeFrees=modelFrees,beforeAttachments=attachments,beforeAnimations=animations;
        retireConstructionAt=stage;const auto canceled=CreateDuration(parent,anchor);
        check(!canceled.address&&g_frames.empty()&&g_glues.empty()&&renderChildren.empty()&&simpleChildren.empty()&&
            modelCreates-beforeModels==modelFrees-beforeFrees&&
            (stage!=1||modelCreates==beforeModels)&&(stage>2||attachments==beforeAttachments)&&
            (stage!=4||animations==beforeAnimations),
            "native construction retirement stops later model work and balances unpublished frame, model and glue ownership");
        // Reset only first-party static fixture storage between independent
        // failure probes, including cases which expose missing production cleanup.
        retireConstructionAt=0;Clear();Drain();renderChildren.clear();simpleChildren.clear();
        g_frames.clear();g_glues.clear();for(auto& slot:pool)slot.allocated=false;modelBytes.fill(0);
    }
    failGlue=true;replaceOnDetach=true;const auto abandoned=CreateDuration(parent,anchor);
    check(!abandoned.address&&Alive(detachmentSuccessor)&&renderChildren.size()==1&&
        renderChildren.front()==detachmentSuccessor.address&&retired.empty(),
        "partial duration cleanup cannot remove a new generation created at the same native address during model detachment");
    replaceOnDetach=false;failGlue=false;Clear();Drain();
    for(int route=0;route<3;++route){
        auto owned=CreateDuration(parent,anchor);replaceOnDetach=true;
        if(route==0)Destroy(owned);
        if(route==1)FrameDtorFixture(owned.address,0);
        if(route==2)FrameDeleteFixture(owned.address,0,1);
        check(Alive(detachmentSuccessor)&&renderChildren.size()==1&&
            renderChildren.front()==detachmentSuccessor.address&&retired.empty(),
            "glue and direct native destructor paths preserve a same-address successor created during model detachment");
        replaceOnDetach=false;Clear();Drain();renderChildren.clear();simpleChildren.clear();
        g_frames.clear();g_glues.clear();for(auto& slot:pool)slot.allocated=false;modelBytes.fill(0);
    }
    g_installed=false;VirtualFree(image,0,MEM_RELEASE);
    return failures?1:0;
}

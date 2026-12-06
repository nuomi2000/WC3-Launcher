#include "../../dllloader/dllloader/AssistSourceRanges.cpp"
#include <iostream>
#include <vector>
#include <algorithm>
#include <thread>
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceRanges;
GameImage image;std::array<std::array<uint8_t,0x600>,21> objects{};
uintptr_t Obj(unsigned n){return reinterpret_cast<uintptr_t>(objects[n].data());}
uintptr_t ui=0;std::array<SHORT,256> keys{};bool ready=true,hidden=false,assetError=false,args=true,reentrant=false;
unsigned loaded=0,prepareCalls=0,queryCalls=0,focusCalls=0,drawCalls=0,lookupCalls=0,trigger=0,action=0;
unsigned queryEntered=0,queryLeft=0,decalEntered=0,decalLeft=0;int initializeFailure=0;
bool queryInitialized=false,decalInitialized=false;
struct Drawn {Geometry geometry;uint32_t color=0;bool custom=false,visible=false;};std::array<Drawn,3> drawn{};
bool Ready(){return ready;}bool Hidden(){return hidden;}uintptr_t Ui(){return ui;}
SHORT WINAPI Key(int code){return code>=0&&code<256?keys[code]:0;}
void Press(unsigned key){keys[key]=SHORT(0x8000);}void Release(unsigned key){keys[key]=0;}
void Touch(unsigned stage){
    if(stage!=trigger)return;trigger=0;const auto mode=action;
    if(mode==1)Leaving();if(mode==2){Leaving();Entered();}
    if(mode==3)ui=Obj(19);if(mode==4)Memory::Write(Obj(3)+0xC,99u);
    if(mode==5)Memory::Write(Obj(2)+0x1D8,Obj(19));if(mode==6)Memory::Write(image.Address(0xBE4238),Obj(19));
    if(mode==7)Memory::Write(Obj(4)+0x20,1u);if(mode==8)keys.fill(0);
    if(mode==9){Memory::Write(ui+0x3FC,Obj(13));Memory::Write(Obj(13)+0x1DC,1u);}
    if(mode==10)ready=false;if(mode==11)hidden=true;
    if(mode==12)reentrant=CaptureCommand(Obj(3),Obj(6));
}
uintptr_t __fastcall Lookup(uint32_t low,uint32_t high){++lookupCalls;args=args&&low==1&&high==2;Touch(1);return Obj(4);}
uintptr_t __fastcall Focus(uintptr_t manager,uintptr_t,uintptr_t point){++focusCalls;args=args&&manager==Obj(15)&&point==image.Address(0xB66308);Touch(2);return Obj(6);}
const char* Prepare(){++prepareCalls;Touch(3);return assetError?"Fixture asset unavailable":nullptr;}
bool Attack(uintptr_t unit,Geometry& result){++queryCalls;args=args&&unit==Obj(3);Touch(4);result={123,456,7,1600};return true;}
bool Sight(uintptr_t unit,Geometry& result){++queryCalls;args=args&&unit==Obj(3);Touch(5);result={123,456,7,4500};return true;}
bool Spell(uintptr_t unit,uint32_t id,Geometry& result){++queryCalls;args=args&&unit==Obj(3)&&id==0x41303031;Touch(6);result={123,456,7,625};return true;}
bool Draw(Kind kind,const Geometry& geometry,uint32_t color,bool custom,bool visible){++drawCalls;const auto n=static_cast<size_t>(kind);drawn[n]={geometry,color,custom,visible};Touch(7);return visible;}
void Setup(){
    Reset();for(auto& object:objects)object.fill(0);keys.fill(0);drawn={};ui=Obj(0);ready=args=true;hidden=assetError=reentrant=false;
    loaded=prepareCalls=queryCalls=focusCalls=drawCalls=lookupCalls=trigger=action=0;queryEntered=queryLeft=decalEntered=decalLeft=0;initializeFailure=0;queryInitialized=decalInitialized=false;
    g_settings={};g_settings.RangeAttackKey="F8";g_settings.RangeAttackHoverKey="F9";g_settings.RangeSightKey="F10";g_settings.RangeSpellKey="Ctrl";g_settings.RangeSpellHoverKey="F11";
    g_settings.RangeCustomColors=true;g_settings.RangeAttackColor="FF123456";g_settings.RangeSightColor="FF234567";g_settings.RangeSpellColor="FF345678";
    g_image=image;g_thread=GetCurrentThreadId();g_initialized=true;g_lookup=Lookup;g_focus=reinterpret_cast<WfeSourceRanges::Focus>(Focus);
    g_host={Ready,Ui,Hidden,GetCurrentThreadId,Key,Prepare,Attack,Sight,Spell,Draw};
    Memory::Write(ui,image.Address(0x98C3EC));Memory::Write(ui+0xB8,9u);
    Memory::Write(image.Address(0xBE4238),Obj(20));Memory::Write(image.Address(0xBBA0D0),Obj(5));Memory::Write(image.Address(0xBB9D84),Obj(15));
    Memory::Write(Obj(20)+0x28,uint16_t{0});Memory::Write(Obj(20)+0x58,Obj(1));Memory::Write(Obj(1)+0x34,Obj(2));Memory::Write(Obj(2)+0x10,1u);Memory::Write(Obj(2)+0x1D8,Obj(3));
    Memory::Write(Obj(3),image.Address(0xA4A704));Memory::Write(Obj(3)+0xC,1u);Memory::Write(Obj(3)+0x10,2u);Memory::Write(Obj(4)+0xC,0x2B61676Cu);
    Memory::Write(Obj(5),image.Address(0x95C768));Memory::Write(Obj(5)+0x16C,Obj(6));Memory::Write(Obj(6),image.Address(0x98F6A8));Memory::Write(Obj(6)+0x190,Obj(7));
    Memory::Write(Obj(7)+4,0x41303031u);Memory::Write(Obj(7)+8,0xD0064u);Memory::Write(ui+0x3C8,Obj(8));Memory::Write(Obj(8)+0x124,1u);Memory::Write(Obj(8)+0x154,Obj(9));
    Memory::Write(Obj(9)+4,1u);Memory::Write(Obj(9)+8,Obj(10));Memory::Write(Obj(10),Obj(6));Memory::Write(Obj(11),image.Address(0x9911EC));Memory::Write(Obj(11)+0x6C,Obj(12));
    Memory::Write(Obj(12),image.Address(0x9912CC));Memory::Write(Obj(15),image.Address(0x95C768));Entered();
}
bool Visible(unsigned n){return drawn[n].visible;}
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
namespace WfeSource {GameImage LoadedGame(){++Fixture::loaded;return Fixture::image;}}
namespace WfeSourceWindow {bool InGame(){return Fixture::ready;}bool CanInteract(){return Fixture::Ready();}uintptr_t GameUi(){return Fixture::Ui();}}
namespace WfeSourceInterface {bool Hidden(){return Fixture::Hidden();}}
namespace WfeSourceIndicatorAssets {bool Ready(){return false;}const char* Prepare(HMODULE,const std::wstring&){return "Production asset I/O must not run in the control fixture";}}
namespace WfeSourceRangeQueries {
const char* Initialize(const WfeSource::GameImage& image,bool enabled){Fixture::args=Fixture::args&&image.base==Fixture::image.base&&enabled;if(Fixture::initializeFailure==1)return "Query initialization failed";Fixture::queryInitialized=true;WfeSource::Hooks::OnRollback([]{Fixture::queryInitialized=false;});return nullptr;}
void Entered(){++Fixture::queryEntered;}void Leaving(){++Fixture::queryLeft;}
bool Attack(uintptr_t u,WfeSourceDecals::Geometry& g){return Fixture::Attack(u,g);}bool Sight(uintptr_t u,WfeSourceDecals::Geometry& g){return Fixture::Sight(u,g);}bool Spell(uintptr_t u,uint32_t id,WfeSourceDecals::Geometry& g){return Fixture::Spell(u,id,g);}}
namespace WfeSourceDecals {
const char* Initialize(const WfeSource::GameImage& image,bool enabled){Fixture::args=Fixture::args&&image.base==Fixture::image.base&&enabled;if(Fixture::initializeFailure==2)return "Decal initialization failed";Fixture::decalInitialized=true;WfeSource::Hooks::OnRollback([]{Fixture::decalInitialized=false;});return nullptr;}
void Entered(){++Fixture::decalEntered;}void Leaving(){++Fixture::decalLeft;for(auto& item:Fixture::drawn)item.visible=false;}
bool Draw(Kind k,const Geometry& g,uint32_t c,bool custom,bool visible){return Fixture::Draw(k,g,c,custom,visible);}}
int main(){
    using namespace Fixture;unsigned failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&CopyImage(original,image),"range control inspects a private relocated native image without executing supplied Game instructions");if(!image.base)return 1;
    const std::vector<BYTE> baseline(reinterpret_cast<BYTE*>(image.base),reinterpret_cast<BYTE*>(image.base)+image.size);
    check(Signatures(image),"native mouse focus finder ECX manager ret4 focus storage and unit lookup match 1.27a");
    WfeSettings settings;check(!Initialize(settings)&&!loaded&&!g_initialized,"empty range defaults do not load native functions prepare textures or install hooks");settings.RangeAttackKey="F8";
    for(const auto rva:{0x996E0u,0x99710u,0x99877u,0x9D030u,0x9D032u,0x37350u}){const auto byte=Memory::Value<BYTE>(image.Address(rva));Memory::Write(image.Address(rva),BYTE(byte^0x80));check(Initialize(settings)!=nullptr&&!g_initialized&&!g_lookup&&!g_focus,"damaged focus ABI rejects the optional controller before any state or hooks");Memory::Write(image.Address(rva),byte);}
    {Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!Initialize(settings)&&queryInitialized&&decalInitialized,"optional controller stages both range queries and images in the caller startup transaction");batch.Cancel();check(!g_initialized&&!g_image.base&&!queryInitialized&&!decalInitialized,"startup cancellation resets optional controller and both downstream components");}
    for(int stage=1;stage<=2;++stage){initializeFailure=stage;check(Initialize(settings)!=nullptr&&!g_initialized&&!g_image.base&&!queryInitialized&&!decalInitialized,"each child initialization failure rolls back all staged controller state");}initializeFailure=0;
    Setup();Pulse();check(!lookupCalls&&!prepareCalls&&!queryCalls&&drawCalls==3&&!Visible(0)&&!Visible(1)&&!Visible(2),"released keys perform no unit native queries or texture I/O and hide existing indicators");
    const auto steadyDraws=drawCalls;for(int i=0;i<50;++i){ObserveMessage(WM_MOUSEMOVE,0,0);Pulse();}
    check(drawCalls==steadyDraws&&!lookupCalls&&!queryCalls,"PC-11 idle pulses and WM_MOUSEMOVE skip redundant Hide/Ready work after initial hide");
    Press(VK_F8);Pulse();check(Visible(0)&&!Visible(1)&&!Visible(2)&&drawn[0].geometry.size==1600&&drawn[0].color==0xFF123456&&drawn[0].custom&&args,"attack hold routes selected unit geometry and saved ARGB tint only to attack image");
    Release(VK_F8);Pulse();check(!Visible(0),"releasing attack key hides its image without toggling persistent state");
    Setup();Press(VK_F10);Pulse();check(Visible(1)&&drawn[1].geometry.size==4500&&drawn[1].color==0xFF234567&&!Visible(0)&&!Visible(2),"sight hold routes independent geometry and tint to sight image");
    Setup();Press(VK_F9);Pulse();check(!Visible(0),"attack hover binding ignores a skill button and does not target units beneath cursor");
    Memory::Write(Obj(5)+0x16C,Obj(11));Pulse();check(Visible(0)&&!Visible(2),"native CIconCover parent redirects to the selected unit damage panel icon");
    Setup();Press(VK_F11);Pulse();check(Visible(2)&&drawn[2].geometry.size==625&&drawn[2].color==0xFF345678&&args,"spell hover verifies live command membership and resolves current ability ID");
    Setup();Press(VK_CONTROL);check(CommandModifiers()==1&&CaptureCommand(Obj(3),Obj(6)),"preview modifier claims an explicitly bound source command before casting");
    Memory::Write(Obj(5)+0x16C,Obj(11));Pulse();check(Visible(2)&&g_captured.id==0x41303031,"captured spell remains previewed after cursor leaves its button using only raw ability ID");
    g_settings.RangeAttackHoverKey="Ctrl+F9";Press(VK_F9);Pulse();check(Visible(0)&&Visible(2),"attack hover can display concurrently with a captured spell preview");
    Release(VK_CONTROL);Release(VK_F9);ObserveMessage(WM_KEYUP,VK_CONTROL,0);Pulse();check(!g_captured.id&&!Visible(2),"preview key release clears captured ID and hides spell image");
    Setup();Press(VK_CONTROL);check(CaptureCommand(Obj(3),0)&&!g_captured.id,"unavailable command data still consumes preview and cannot fall through to actual casting");
    bool modifiedPreview=true;for(unsigned modifier:{VK_SHIFT,VK_MENU}){
        Setup();Press(VK_CONTROL);Press(modifier);modifiedPreview=modifiedPreview&&CommandModifiers()==1&&CaptureCommand(Obj(3),Obj(6));Pulse();modifiedPreview=modifiedPreview&&Visible(2);
    }
    check(modifiedPreview,"pure preview modifier remains held with additional command modifiers and never exposes a casting fallback");
    Setup();g_settings.RangeSpellKey="Ctrl+F8";Press(VK_CONTROL);Press(VK_F8);Press(VK_SHIFT);
    check(CommandModifiers()==1&&CaptureCommand(Obj(3),Obj(6)),"configured preview chord accepts an additional modifier required by the source command binding");
    Release(VK_CONTROL);check(!CommandModifiers()&&!CaptureCommand(Obj(3),Obj(6)),"preview chord still requires every configured modifier and its physical hold key");
    Setup();g_settings.RangeSpellKey="Space";Press(VK_SPACE);Press(VK_CONTROL);check(CaptureCommand(Obj(3),Obj(6)),"nonmodifier preview hold protects modified command bindings without claiming their modifiers");
    Setup();g_settings.RangeAttackKey="Ctrl+F8";Press(VK_CONTROL);Press(VK_SHIFT);Press(VK_F8);Pulse();check(!Visible(0),"ordinary circle shortcuts retain exact modifier matching independently of preview protection");
    Setup();Press(VK_F11);Pulse();Memory::Write(Obj(7)+8,0xD0007u);Memory::Write(Obj(7)+4,0u);Pulse();check(Visible(2)&&g_lastSpell.id==0x41303031,"neutral command order preserves last raw spell ID only in the same selected-unit generation");
    Memory::Write(Obj(3)+0xC,4u);Pulse();check(!Visible(2)&&!g_lastSpell.id,"unit tag reuse invalidates last spell and neutral order cannot recover a stale ability");
    Setup();Press(VK_F11);Memory::Write(Obj(10),uintptr_t{0});Pulse();check(!Visible(2)&&!queryCalls,"lookalike command button outside the current command grid and inventory is rejected");
    Setup();Press(VK_F11);Memory::Write(Obj(5)+0x16C,uintptr_t{0});Pulse();check(Visible(2)&&focusCalls==1&&args,"native cursor hit-test fallback is used when primary focus is absent");
    Memory::Write(ui+0x3BC,Obj(6));Pulse();check(!Visible(2),"native hover fallback excludes game-world backdrop from spell controls");
    Setup();Press(VK_F8);g_settings.RangeCustomColors=false;Pulse();check(Visible(0)&&!drawn[0].custom,"disabling custom colors preserves range visibility and requests the native texture tint");
    Setup();g_settings.RangeSightKey="F8";Press(VK_F8);Pulse();check(Visible(0)&&Visible(1),"shared range hold keys deliberately support simultaneous independent circles");
    bool gating=true;for(unsigned mode=0;mode<5;++mode){Setup();Press(VK_F8);Pulse();if(mode==0)ready=false;if(mode==1)hidden=true;if(mode==2){Memory::Write(ui+0x3FC,Obj(13));Memory::Write(Obj(13)+0x1DC,1u);}if(mode==3)Memory::Write(ui+0x258,1u);if(mode==4){Memory::Write(ui+0x3D0,Obj(14));}
        Pulse();gating=gating&&!Visible(0)&&g_inhibited[0];ready=true;hidden=false;Memory::Write(ui+0x3FC,uintptr_t{0});Memory::Write(ui+0x258,0u);Memory::Write(ui+0x3D0,uintptr_t{0});Pulse();gating=gating&&!Visible(0);Release(VK_F8);Pulse();Press(VK_F8);Pulse();gating=gating&&Visible(0);}
    check(gating,"chat focus HUD modal menu and cinematic guards hide ranges and require a fresh press after resuming");
    Setup();Press(VK_F8);Pulse();ObserveMessage(WM_KILLFOCUS,0,0);Pulse();check(!Visible(0)&&g_inhibited[0],"focus loss immediately hides circles and inhibits held keys even before foreground polling catches up");
    Setup();Press(VK_F8);Pulse();ObserveMessage(WM_KEYDOWN,VK_RETURN,0);Pulse();check(!Visible(0),"opening chat cancels ranges immediately without consuming or forwarding extra key events");
    Setup();assetError=true;Press(VK_F8);Pulse();const auto failedCalls=prepareCalls;Pulse();check(!Visible(0)&&LastError()&&prepareCalls==failedCalls&&!queryCalls,"asset failure suppresses drawing without repeated per-frame disk access");
    Leaving();assetError=false;Entered();Release(VK_F8);Pulse();Press(VK_F8);Pulse();check(Visible(0)&&!LastError(),"a new map can retry a previous texture preparation failure");
    bool lifetime=true;for(unsigned stage:{1u,2u,3u,4u,5u,6u,7u})for(unsigned mode:{1u,2u,3u,4u,5u,6u,7u,9u,10u,11u}){
        Setup();Press(VK_F8);Press(VK_F10);Press(VK_F11);if(stage==2)Memory::Write(Obj(5)+0x16C,uintptr_t{0});trigger=stage;action=mode;Pulse();
        lifetime=lifetime&&!trigger&&!g_busy;if(mode!=2)lifetime=lifetime&&!Visible(0)&&!Visible(1)&&!Visible(2);}
    check(lifetime,"each lookup focus asset query and draw callback cancels stale map root selected-unit tag node chat or modal work");
    bool release=true;for(unsigned stage:{1u,2u,3u,4u,5u,6u,7u}){Setup();Press(VK_F8);Press(VK_F10);Press(VK_F11);if(stage==2)Memory::Write(Obj(5)+0x16C,uintptr_t{0});trigger=stage;action=8;Pulse();release=release&&!Visible(0)&&!Visible(1)&&!Visible(2);}
    check(release,"key release inside preparation or a native range query prevents later visible image updates");
    Setup();Press(VK_CONTROL);trigger=6;action=12;Pulse();check(reentrant&&Visible(2)&&!g_busy,"reentrant command capture during preview consumes the command without nested queries or casting");
    Setup();Press(VK_F8);Pulse();const auto before=drawCalls;std::thread worker([&]{Pulse();ObserveMessage(WM_KILLFOCUS,0,0);Leaving();});worker.join();check(drawCalls==before&&Visible(0)&&g_active,"foreign-thread callbacks cannot draw cancel or end the UI-owned range lifecycle");
    Setup();Press(VK_F8);Pulse();Entered();check(decalLeft==1&&queryLeft==1&&decalEntered==2&&!Visible(0),"duplicate map entry releases previous owned images before starting a new generation");
    bool cycles=true;for(unsigned i=0;i<128;++i){Release(VK_F8);Pulse();Press(VK_F8);Pulse();cycles=cycles&&Visible(0);Leaving();cycles=cycles&&!g_active&&!Visible(0)&&!g_captured.id;Entered();}check(cycles,"128 full range map lifecycles clear capture and release native drawing ownership");
    Setup();Press(VK_F11);Memory::Write(Obj(5)+0x16C,uintptr_t{0});bool abi=true;for(unsigned i=0;i<10000;++i){uintptr_t before=0,after=0;__asm mov before,esp
        Pulse();__asm mov after,esp
        abi=abi&&before==after&&Visible(2)&&args;}
    check(abi&&focusCalls==10000,"10000 first-party cursor fallback and range dispatch cycles preserve thiscall ret4 stack balance");
    Reset();for(auto rva:{0xBE4238u,0xBBA0D0u,0xBB9D84u})Memory::Write(image.Address(rva),*reinterpret_cast<const uintptr_t*>(baseline.data()+rva));
    check(std::memcmp(reinterpret_cast<void*>(image.base),baseline.data(),image.size)==0,"control tests leave all private native instructions and globals unchanged");
    if(original)FreeLibrary(original);VirtualFree(reinterpret_cast<void*>(image.base),0,MEM_RELEASE);return failures?1:0;
}

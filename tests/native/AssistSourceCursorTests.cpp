// Original Game/WFE instructions are inspected only; executed code is ours.
#include "../../dllloader/dllloader/AssistSourceAspectRatio.cpp"
#include "../../dllloader/dllloader/AssistSourceCursor.cpp"
#include "../../dllloader/dllloader/AssistSourceRender.cpp"
#include <iostream>
#include <limits>
namespace Fixture {
using namespace WfeSource;using namespace WfeSourceCursor;
std::array<std::array<BYTE,0x180>,2> roots{},cursors{},models{};
std::array<uintptr_t,2> slots{},entries{};
DWORD thread=0,tick=0;unsigned monitors=0,infos=0;bool monitorOk=true,infoOk=true,cancelMonitor=false;
RECT monitorRect{0,0,1920,1080};
template<class T>uintptr_t Ptr(T& value){return reinterpret_cast<uintptr_t>(value.data());}
DWORD WINAPI Thread(){return thread;}DWORD WINAPI Tick(){return tick;}
HWND Window(){return reinterpret_cast<HWND>(123);}
HMONITOR WINAPI Monitor(HWND window,DWORD flags){++monitors;if(cancelMonitor)Reset();return monitorOk&&window==Window()&&flags==MONITOR_DEFAULTTONEAREST?reinterpret_cast<HMONITOR>(456):nullptr;}
BOOL WINAPI Info(HMONITOR handle,LPMONITORINFO info){++infos;if(!infoOk||handle!=reinterpret_cast<HMONITOR>(456)||info->cbSize!=sizeof(MONITORINFO))return FALSE;info->rcMonitor=monitorRect;info->rcWork={0,0,1000,900};return TRUE;}
const Matrix identity{1,0,0,0,1,0,0,0,1};
Matrix Read(unsigned i=0,size_t offset=0x64){return Memory::Value<Matrix>(Ptr(models[i])+offset);}
unsigned draws=0,prepared=0,posts=0;uintptr_t drawFirst=0,drawSecond=0;float drawWidth=0;
__declspec(noinline) uint32_t __fastcall Draw(uintptr_t first,uintptr_t second){++draws;drawFirst=first;drawSecond=second;drawWidth=Read()[0];return 0xCAFEBABE;}
void Prepare(){++prepared;Pulse();}void Post(){++posts;}
void SetUp(){
    for(auto* group:{&roots,&cursors,&models})for(auto& value:*group)value.fill(0);
    g_written={};g_initialized=true;g_thread=thread=GetCurrentThreadId();g_settings={};g_settings.InterfaceSlimCursor=true;
    WfeSourceAspectRatio::Reset();WfeSourceAspectRatio::Initialize();
    tick=monitors=infos=0;monitorOk=infoOk=true;cancelMonitor=false;monitorRect={0,0,1920,1080};g_host={Thread,Window,Monitor,Info,Tick};
    for(unsigned i=0;i<2;++i){
        Memory::Write(Ptr(roots[i]),g_image.Address(i?0x98C3EC:0x97C3F8));Memory::Write(Ptr(roots[i])+0xB8,9u);Memory::Write(Ptr(roots[i])+0x16C,Ptr(cursors[i]));
        Memory::Write(Ptr(cursors[i]),g_image.Address(0x95D0BC));Memory::Write(Ptr(cursors[i])+0x44,Ptr(cursors[i]));Memory::Write(Ptr(cursors[i])+0xB8,9u);Memory::Write(Ptr(cursors[i])+0x174,1u);
        // Original RVA 87AFF/87B05 and 87BF8/87BFE: [sprite+178] is
        // the array and its first element is the model, without an extra link.
        entries[i]=Ptr(models[i]);slots[i]=reinterpret_cast<uintptr_t>(&entries[i]);Memory::Write(Ptr(cursors[i])+0x178,reinterpret_cast<uintptr_t>(&entries[i]));
        Memory::Write(Ptr(models[i]),g_image.Address(0x9646F4));Memory::Write(Ptr(models[i])+0x64,identity);Memory::Write(Ptr(models[i])+0x60,0x12345678u);Memory::Write(Ptr(models[i])+0x88,12.75f);
    }
    Memory::Write(g_image.Address(0xBE5384),Ptr(roots[0]));Memory::Write(g_image.Address(0xBE6350),uintptr_t{0});
}
bool Near(const Matrix& a,const Matrix& b){for(unsigned i=0;i<9;++i)if(std::abs(a[i]-b[i])>0.00001f)return false;return true;}
}
namespace WfeSourceWindow {HWND GameWindow(){return nullptr;}}
int main(){
    using namespace Fixture;using namespace WfeSourceCursor;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    WfeSettings settings;check(!Initialize(settings,{})&&!g_initialized,"disabled slim cursor performs no game lookup writes hooks or monitor queries");
    settings.InterfaceSlimCursor=true;check(Initialize(settings,{})&&!g_initialized,"enabled slim cursor requires a verified 1.27a game image");
    const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(original&&Signatures(LoadedGame()),"menu and map cursor roots match native 1.27a getters and menu class without executing original instructions");if(original)FreeLibrary(original);
    const auto storage=VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);if(!storage)return 1;
    g_image={reinterpret_cast<uintptr_t>(storage),0xC00000};
    SetUp();const auto sprite=Ptr(cursors[0]),nativeModel=Ptr(models[0]);
    auto target=WfeSourceModel::Discover(g_image,sprite);
    check(target.sprite==sprite&&target.array==reinterpret_cast<uintptr_t>(&entries[0])&&target.model==nativeModel&&target.vtable==g_image.Address(0x9646F4)&&target.matrix==nativeModel+0x64,
        "shared sprite decoder follows the original two MOV instructions to the model without dereferencing its vtable as a pointer");
    check(!WfeSourceModel::MatrixOffset({},0)&&!WfeSourceModel::MatrixOffset(g_image,0)&&!WfeSourceModel::Discover({},sprite).matrix,
        "missing game images and null model vtables cannot qualify as a native model class");
    const auto readOnly=VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);DWORD previous=0,discard=0;
    bool protectedModel=false;if(readOnly){Memory::Write(reinterpret_cast<uintptr_t>(readOnly),g_image.Address(0x9646F4));Memory::Write(reinterpret_cast<uintptr_t>(readOnly)+0x64,identity);entries[0]=reinterpret_cast<uintptr_t>(readOnly);protectedModel=VirtualProtect(readOnly,0x1000,PAGE_READONLY,&previous)!=FALSE;}
    check(protectedModel&&!WfeSourceModel::Discover(g_image,sprite).matrix,"read-only model matrices are rejected before any cursor writes");
    if(readOnly){VirtualProtect(readOnly,0x1000,previous,&discard);VirtualFree(readOnly,0,MEM_RELEASE);}
    for(unsigned invalid=0;invalid<6;++invalid){SetUp();
        if(invalid==0)Memory::Write(sprite+0x174,0u);
        if(invalid==1)Memory::Write(sprite+0x178,uintptr_t{});
        if(invalid==2)entries[0]=0;
        if(invalid==3)Memory::Write(nativeModel,g_image.Address(0x95A8A4));
        if(invalid==4)Memory::Write(sprite+0x178,reinterpret_cast<uintptr_t>(&slots[0]));
        if(invalid==5)entries[0]=1;
        check(!WfeSourceModel::Discover(g_image,sprite).matrix,"shared sprite decoding rejects missing arrays invalid models and the previous erroneous extra pointer link");
    }
    SetUp();Memory::Write(sprite+0x178,reinterpret_cast<uintptr_t>(&slots[0]));Pulse();
    check(Read()==identity&&!g_written[0].target.model,"production cursor rejects the old test-only extra-link layout without modifying a model");
    SetUp();target=WfeSourceModel::Discover(g_image,sprite);slots[0]=nativeModel;Memory::Write(sprite+0x178,reinterpret_cast<uintptr_t>(&slots[0]));const auto relocated=WfeSourceModel::Discover(g_image,sprite);
    check(relocated.model==target.model&&relocated.matrix==target.matrix&&!WfeSourceModel::Same(target,relocated),"sprite array replacement is detected even when the same live model remains selected");
    Pulse();Pulse();check(Near(Read(),Matrix{.75f,0,0,0,1,0,0,0,1}),"production cursor handles a relocated native model array without cumulative scaling");
    const std::array<Matrix,3> axes{{Matrix{0,-1,0,1,0,0,0,0,1},Matrix{1,0,0,0,0,-1,0,1,0},Matrix{0,0,1,0,1,0,-1,0,0}}};
    const std::array<Matrix,3> scaledAxes{{Matrix{0,-.5f,0,1,0,0,0,0,1},Matrix{.5f,0,0,0,0,-1,0,1,0},Matrix{0,0,1,0,1,0,-1,0,0}}};
    for(unsigned i=0;i<axes.size();++i){Matrix result{};check(WfeSourceModel::ScaleX(axes[i],.5f,result)&&Near(result,scaledAxes[i]),"shared model reconstruction matches independent ninety-degree axis vectors while scaling only native X components");}
    for(unsigned invalid=0;invalid<5;++invalid){Matrix input=identity,output;output.fill(123.f);const auto before=output;float scale=.5f;
        if(invalid==0)input[6]=1.01f;if(invalid==1)input[3]=std::numeric_limits<float>::quiet_NaN();if(invalid==2)scale=0;if(invalid==3)scale=-1;if(invalid==4)scale=std::numeric_limits<float>::infinity();
        check(!WfeSourceModel::ScaleX(input,scale,output)&&output==before,"invalid model transform inputs reject atomically without replacing the caller output");
    }
    SetUp();Pulse();Matrix slim=identity;slim[0]=0.75f;
    check(Near(Read(),slim)&&Memory::Value<uint32_t>(Ptr(models[0])+0x60)==0x12345678&&Memory::Value<float>(Ptr(models[0])+0x88)==12.75f&&!monitors,
        "native menu cursor matrix becomes slim without modifying translation or unrelated model fields");
    SetUp();Memory::Write(g_image.Address(0xBE6350),Ptr(roots[1]));Pulse();check(Near(Read(0),slim)&&Near(Read(1),slim),"menu and map cursor instances both receive their native model transforms");
    for(uintptr_t vt:{0x9646F4u,0x9648D4u,0x9647BCu,0x96485Cu}){
        SetUp();const auto offset=vt==0x9646F4||vt==0x9648D4?0x64u:0x108u;Memory::Write(Ptr(models[0]),g_image.Address(static_cast<DWORD>(vt)));Memory::Write(Ptr(models[0])+offset,identity);Pulse();
        check(Near(Read(0,offset),slim),"all four original mini and uber cursor model classes use the correct native matrix offset");
    }
    for(int ratio=0;ratio<=4;++ratio){SetUp();g_settings.InterfaceAspectRatio=ratio;Pulse();check(Read()[0]==(ratio>=3?0.5f:0.75f)&&!monitors,"all five original manual aspect IDs preserve native clamping and cursor width without querying Windows");}
    for(const auto& row:std::array<std::array<int,3>,8>{{{800,600,1},{1920,1080,2},{1920,1200,3},{2520,1080,4},{3840,1080,5},{3440,1440,0},{0,1080,0},{1920,0,0}}}){
        check(WfeSourceAspectRatio::MonitorId({-100,-200,row[0]-100,row[1]-200})==static_cast<uint32_t>(row[2]),"native monitor aspect matching uses exact full-monitor dimensions including negative origins");
    }
    SetUp();g_settings.InterfaceAutoAspectRatio=true;monitorRect={0,0,1920,1200};Pulse();check(Read()[0]==0.5f&&monitors==1&&infos==1,"automatic aspect selection reads the full game-window monitor instead of its work area");
    int shared=99;
    check(WfeSourceAspectRatio::Read(g_settings,shared,[]{return true;},{g_host.window,g_host.monitor,g_host.info,g_host.tick})&&shared==3&&monitors==1,
        "The actual cursor path shares its resolved ratio with an interface consumer without a second monitor query");
    tick=999;Pulse();check(monitors==1,"monitor inspection is throttled independently of native cursor drawing");
    tick=1000;monitorRect={0,0,3840,1080};Pulse();check(Read()[0]==0.75f&&monitors==2,"32:9 detection keeps the original cursor table fallback for an unsupported fifth entry");
    SetUp();g_settings.InterfaceAutoAspectRatio=true;monitorOk=false;Pulse();check(Read()[0]==0.75f&&!infos,"missing game monitor uses the original default cursor width");
    SetUp();g_settings.InterfaceAutoAspectRatio=true;infoOk=false;Pulse();check(Read()[0]==0.75f,"failed monitor information uses the original cursor fallback");
    SetUp();g_settings.InterfaceAutoAspectRatio=true;cancelMonitor=true;Pulse();check(Read()==identity&&!g_initialized&&!WfeSourceAspectRatio::g_sample.valid&&!WfeSourceAspectRatio::g_sample.ratio,"monitor callbacks that cancel source startup cannot publish cursor writes or monitor state");
    g_image={reinterpret_cast<uintptr_t>(storage),0xC00000};SetUp();++thread;Pulse();check(Read()==identity&&!monitors,"foreign render threads cannot mutate cursor models or query the desktop");
    SetUp();Memory::Write(Ptr(cursors[0]),g_image.Address(0x95A8A4));Pulse();check(Read()==identity,"a generic sprite frame cannot masquerade as the native CCursorFrame class");
    for(int invalid=0;invalid<6;++invalid){SetUp();
        if(invalid==0)Memory::Write(Ptr(roots[0]),uintptr_t{0});
        if(invalid==1)Memory::Write(Ptr(cursors[0])+0x44,uintptr_t{0});
        if(invalid==2)Memory::Write(Ptr(cursors[0])+0x174,0u);
        if(invalid==3)entries[0]=0;
        if(invalid==4)Memory::Write(Ptr(models[0]),g_image.Address(0x95A8A4));
        if(invalid==5)Memory::Write(Ptr(models[0])+0x64,std::numeric_limits<float>::quiet_NaN());
        const auto before=Read();Pulse();const auto after=Read();check(std::memcmp(before.data(),after.data(),sizeof(Matrix))==0,"invalid native UI cursor chains model classes and non-finite matrices remain untouched");
    }
    SetUp();const float c=std::sqrt(0.5f);const Matrix rotated{c,-c,0,c,c,0,0,0,1};Memory::Write(Ptr(models[0])+0x64,rotated);Pulse();const auto once=Read();
    for(unsigned i=0;i<10000;++i)Pulse();check(Read()==once,"10000 before-draw cursor pulses never derive rotation repeatedly from their own scaled matrix");
    Matrix expected{};Transform(rotated,0.5f,expected);g_settings.InterfaceAspectRatio=3;Pulse();
    check(Near(Read(),expected),"changing aspect after a cursor write preserves the unscaled native orientation");
    const Matrix turned{0,-1,0,1,0,0,0,0,1};Memory::Write(Ptr(models[0])+0x64,turned);Pulse();Transform(turned,0.5f,expected);
    check(Near(Read(),expected),"a later native cursor rotation becomes the new transform baseline instead of restoring an older orientation");
    SetUp();Memory::Write(Ptr(models[0])+0x64,rotated);Memory::Write(g_image.Address(0xBE6350),Ptr(roots[1]));
    entries[1]=Ptr(models[0]);Pulse();Transform(rotated,0.75f,expected);
    check(Near(Read(),expected),"shared menu and game cursor models are transformed once while preserving a common native baseline");
    Memory::Write(g_image.Address(0xBE5384),uintptr_t{0});g_settings.InterfaceAspectRatio=3;Pulse();Transform(rotated,0.5f,expected);
    check(Near(Read(),expected),"shared cursor ownership survives menu-root retirement without repeated angle extraction");
    Retire(Ptr(cursors[1])+0xB4);check(!g_written[0].target.model&&!g_written[1].target.model,"native cursor layout destruction clears model ownership before frame address reuse");
    SetUp();bool cycles=true;for(unsigned i=0;i<128;++i){Memory::Write(Ptr(models[0])+0x64,identity);Pulse();Leaving();cycles=cycles&&!g_written[0].target.model&&!g_written[1].target.model&&Read()[0]==0.75f;}
    check(cycles,"128 map exits retire cursor model identities without retaining native pointers");
    SetUp();WfeSourceRender::g_thread=thread;WfeSourceRender::g_threadId=Thread;WfeSourceRender::g_before=Prepare;WfeSourceRender::g_pulse=Post;
    check(WfeSourceRender::Install(reinterpret_cast<uintptr_t>(Draw)),"first-party cursor rendering fixture installs the actual native render detour");
    const auto draw=reinterpret_cast<uint32_t(__fastcall*)(uintptr_t,uintptr_t)>(Draw);bool drawn=true;
    for(unsigned i=0;i<10000;++i){Memory::Write(Ptr(models[0])+0x64,identity);drawn=drawn&&draw(i,i^0x5678)==0xCAFEBABE&&drawFirst==i&&drawSecond==(i^0x5678)&&drawWidth==0.75f;}
    check(drawn&&draws==10000&&prepared==10000&&posts==10000,"10000 actual render detours apply native cursor transforms before drawing and preserve ECX EDX and results");
    ++thread;Memory::Write(Ptr(models[0])+0x64,identity);draw(1,2);check(prepared==10000&&posts==10000&&drawWidth==1,"foreign renderer threads forward the original draw without cursor or post-render callbacks");--thread;
    check(DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&WfeSourceRender::g_render),reinterpret_cast<PVOID>(WfeSourceRender::RenderHook))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR,"cursor rendering fixture detaches the production render hook cleanly");
    Reset();const GameImage startup{reinterpret_cast<uintptr_t>(storage),0xC00000};
    Memory::Write(startup.Address(0x2C0945),BYTE{0xA1});Memory::Write(startup.Address(0x2C0946),startup.Address(0xBE5384));
    Memory::Write(startup.Address(0x34F3C8),BYTE{0xA1});Memory::Write(startup.Address(0x34F3C9),startup.Address(0xBE6350));
    Memory::Write(startup.Address(0x2A7905),std::array<BYTE,2>{0xC7,6});Memory::Write(startup.Address(0x2A7907),startup.Address(0x97C3F8));
    Memory::Write(startup.Address(0xC9670),std::array<BYTE,2>{0xC7,6});Memory::Write(startup.Address(0xC9672),startup.Address(0x95D0BC));
    WfeSourceAspectRatio::Reset();
    bool rollback=true;for(unsigned i=0;i<128;++i){WfeSource::Hooks::Batch batch;rollback=rollback&&batch.Start()==NO_ERROR&&!Initialize(settings,startup)&&g_initialized;batch.Cancel();rollback=rollback&&!g_initialized&&!g_image.base&&!g_thread&&!g_written[0].target.model&&!g_written[1].target.model&&!WfeSourceAspectRatio::g_sample.valid&&!WfeSourceAspectRatio::g_thread;}
    check(rollback,"128 cancelled runtime startup transactions restore cursor settings caches and render-thread ownership");
    g_image=startup;SetUp();Pulse();auto off=g_settings;off.InterfaceSlimCursor=false;PublishSettings(off);
    Pulse();check(Read()==identity&&!g_written[0].target.model,"hot disabling restores only the owned cursor matrix");
    Memory::Write(Ptr(models[0])+0x64,identity);Pulse();check(Read()==identity,"disabled cursor never scales a later native redraw");
    SetUp();Pulse();off=g_settings;off.InterfaceSlimCursor=false;PublishSettings(off);
    Memory::Write(Ptr(models[0])+0x64,turned);Pulse();check(Read()==turned,"hot disabling preserves competing native or plugin transforms");
    SetUp();Pulse();off=g_settings;off.InterfaceSlimCursor=false;PublishSettings(off);
    Memory::Write(Ptr(roots[0])+0x16C,uintptr_t{});Pulse();check(Read()[0]==.75f&&!g_written[0].target.model,"disable never follows a retired cursor identity");
    SetUp();Memory::Write(g_image.Address(0xBE6350),Ptr(roots[1]));entries[1]=Ptr(models[0]);Pulse();
    off=g_settings;off.InterfaceSlimCursor=false;PublishSettings(off);Pulse();check(Read()==identity&&!g_written[0].target.model&&!g_written[1].target.model,"aliased menu and game cursor transforms restore exactly once");
    auto on=g_settings;on.InterfaceSlimCursor=true;PublishSettings(on);Pulse();check(Read()[0]==.75f,"hot reenable reapplies cursor scaling from the restored native input");
    VirtualFree(storage,0,MEM_RELEASE);return failures?1:0;
}


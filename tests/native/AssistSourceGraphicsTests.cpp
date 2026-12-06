#include "../../dllloader/dllloader/AssistSourceGraphics.cpp"
#include "../../dllloader/dllloader/AssistSourceRender.cpp"
#include "AssistSourceFrameFixture.h"
#include <iostream>
#include <limits>
#include <vector>
#include <fstream>
#include <filesystem>
namespace WfeSourceWindow { HWND GameWindow(){return nullptr;} }

namespace {
using namespace WfeSourceGraphics;
DWORD thread=17,tick=1000;bool inGame=false,windowed=true,failParameters=false,failFrequency=false;
unsigned parametersCalls=0,resets=0,glCalls=0,sleeps=0,yields=0,renderCalls=0,pulseCalls=0;
uintptr_t seenRenderer=0,seenFirst=0,seenSecond=0;bool glEnabled=false,glFail=false;
HGLRC glContext=nullptr;
LONGLONG now=100000;Parameters resetValues{};uint32_t displayRate=144,nativeRefresh=60,pixelFormat=D3DFMT_X8R8G8B8;
std::vector<std::pair<uint32_t,uint32_t>> options;std::vector<uint32_t> commits;
DWORD WINAPI ThreadFixture(){return thread;}DWORD WINAPI TickFixture(){return tick;}
BOOL WINAPI CounterFixture(LARGE_INTEGER* out){out->QuadPart=now;return TRUE;}
BOOL WINAPI FrequencyFixture(LARGE_INTEGER* out){out->QuadPart=1000000;return !failFrequency;}
void WINAPI SleepFixture(DWORD ms){++sleeps;now+=ms*1000;}
BOOL WINAPI YieldFixture(){++yields;now+=100;return TRUE;}
bool InGameFixture(){return inGame;}uint32_t RateFixture(){return displayRate;}
bool SupportsFixture(uint32_t width,uint32_t height,uint32_t rate,uint32_t format){return width==1920&&height==1080&&format==D3DFMT_X8R8G8B8&&(rate==60||rate==144);}
Usage UsageFixture(){return {512,4096};}
void ResetFixture(uintptr_t renderer,Parameters* value){++resets;seenRenderer=renderer;resetValues=*value;}
bool GlFixture(bool enabled){++glCalls;if(glFail)return false;glEnabled=enabled;return true;}
HGLRC GlContextFixture(){return glContext;}
uintptr_t __cdecl OptionsFixture(){return 1234;}
int __fastcall SetFixture(uintptr_t self,uintptr_t,uint32_t index,uint32_t value){if(self!=1234)return 0;options.emplace_back(index,value);return 1;}
int __fastcall CommitFixture(uintptr_t self,uintptr_t,uint32_t index){if(self!=1234)return 0;commits.push_back(index);return 1;}
__declspec(noinline) int __fastcall ParametersFixture(uintptr_t renderer,uintptr_t,Parameters* values){
    ++parametersCalls;seenRenderer=renderer;if(failParameters)return 0;
    values->fill(0);(*values)[0]=1920;(*values)[1]=1080;(*values)[2]=pixelFormat;(*values)[8]=windowed?1:0;(*values)[12]=nativeRefresh;(*values)[13]=1;return 1;
}
unsigned preparations=0;std::vector<int> renderOrder;bool reenterDraw=false;
__declspec(noinline) uint32_t __fastcall RenderFixture(uintptr_t first,uintptr_t second){renderOrder.push_back(2);++renderCalls;if(reenterDraw){reenterDraw=false;WfeSourceRender::RenderHook(11,12);}seenFirst=first;seenSecond=second;return 0x17345678;}
void PrepareFixture(){++preparations;renderOrder.push_back(1);}
void RecursivePrepareFixture(){PrepareFixture();WfeSourceRender::RenderHook(7,8);}
void PulseFixture(){renderOrder.push_back(3);++pulseCalls;}
void RecursivePulseFixture(){++pulseCalls;WfeSourceRender::RenderHook(9,10);}
std::filesystem::path transportOutput;
bool transportLegacyAck=false;
LRESULT WINAPI TransportWindow(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_COPYDATA){
        if(!WfeSourceGraphics::Message(message,l))return FALSE;
        std::ofstream output(transportOutput,std::ios::binary);
        output.write(reinterpret_cast<const char*>(WfeSourceGraphics::g_requested.data()),sizeof(RefreshRequest));
        output.close();PostQuitMessage(output?0:1);return output?(transportLegacyAck?TRUE:static_cast<LRESULT>(WfeSourceGraphics::RefreshProtocol)):FALSE;
    }
    return DefWindowProcW(window,message,w,l);
}
int TransportServer(const char* ready,const char* output,bool legacyAck){
    // First-party hidden HWND and parser only: no game image or game code.
    g_thread=17;g_host.thread=ThreadFixture;g_installed=true;g_settings=WfeSettings{};transportOutput=output;transportLegacyAck=legacyAck;
    WNDCLASSW klass{};klass.lpfnWndProc=TransportWindow;klass.hInstance=GetModuleHandleW(nullptr);klass.lpszClassName=L"Warcraft III";
    if(!RegisterClassW(&klass))return 2;
    const auto window=CreateWindowExW(0,klass.lpszClassName,L"WC3 first-party graphics transport",WS_OVERLAPPED,0,0,1,1,nullptr,nullptr,klass.hInstance,nullptr);
    if(!window)return 3;
    {std::ofstream signal(ready);signal<<GetCurrentProcessId();}
    MSG message{};int status=0;
    while((status=GetMessageW(&message,nullptr,0,0))>0){TranslateMessage(&message);DispatchMessageW(&message);}
    DestroyWindow(window);return status<0?4:static_cast<int>(message.wParam);
}
}
int main(int argc,char** argv){
    if(argc==4&&(std::string(argv[1])=="--transport-server"||std::string(argv[1])=="--transport-server-legacy-ack"))return TransportServer(argv[2],argv[3],std::string(argv[1])=="--transport-server-legacy-ack");
    using namespace WfeSource;using namespace WfeSourceGraphics;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_installed,"graphics backend rejects a missing game module");
    auto invalid=WfeSettings{};invalid.GraphicsFpsLimit=1001;check(Initialize(invalid)!=nullptr&&!g_installed,"invalid FPS limits cannot install native graphics hooks");
    check(WfeSourceRender::Initialize(nullptr)!=nullptr,"render backend requires a callback");
    const auto real=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(real&&Signatures(LoadedGame())&&WfeSourceRender::Signatures(LoadedGame()),"Direct3D, game-option and render register signatures match 1.27a without executing it");if(real)FreeLibrary(real);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));if(!image)return 1;
    g_image={reinterpret_cast<uintptr_t>(image),0xC00000};g_settings=WfeSettings{};g_thread=17;
    g_host={ThreadFixture,TickFixture,CounterFixture,FrequencyFixture,SleepFixture,YieldFixture,InGameFixture,RateFixture,UsageFixture,ResetFixture,GlFixture,SupportsFixture};
    g_parameters=reinterpret_cast<GetParameters>(ParametersFixture);g_options=OptionsFixture;
    g_setOption=reinterpret_cast<SetOption>(SetFixture);g_commitOption=reinterpret_cast<CommitOption>(CommitFixture);
    std::array<BYTE,0x200> top{};std::array<BYTE,0x800> renderer{},renderer2{};
    const auto parent=reinterpret_cast<uintptr_t>(top.data()),render=reinterpret_cast<uintptr_t>(renderer.data()),other=reinterpret_cast<uintptr_t>(renderer2.data());
    Memory::Write(parent,g_image.Address(0x95C768));Memory::Write(parent+0xB4,g_image.Address(0x95C850));
    Memory::Write(g_image.Address(0xBBA0D0),parent);Memory::Write(g_image.Address(0xBC5420),render);
    Memory::Write(render+0x50,14425u);Memory::Write(other+0x50,6000u);Memory::Write(g_image.Address(0xB665C8),1u);
    Memory::Write(g_image.Address(0xB685D8),1u);
    Parameters values{};check(ParametersHook(render,0,&values)==1&&seenRenderer==render&&values[0]==1920&&values[1]==1080&&values[13]==0x80000000&&values[12]==0,
        "Direct3D parameter override preserves native geometry and applies immediate windowed presentation");
    windowed=false;g_settings.VSync=true;ParametersHook(render,0,&values);
    check(values[13]==0&&values[12]==60,"VSync follows the saved switch while fullscreen refresh preserves the native supported mode");
    g_settings.GraphicsFpsLimit=240;ParametersHook(render,0,&values);
    check(values[12]==60,"a 240 FPS software limit cannot request an unsupported 240 Hz fullscreen mode");g_settings.GraphicsFpsLimit=0;
    displayRate=60;ParametersHook(render,0,&values);
    check(values[12]==60,"default graphics settings preserve a 60 Hz fullscreen mode without a 64 Hz minimum");
    nativeRefresh=0;ParametersHook(render,0,&values);check(values[12]==0,"the native default fullscreen refresh value remains unchanged");
    displayRate=240;nativeRefresh=144;g_settings.GraphicsFpsLimit=30;ParametersHook(render,0,&values);
    check(values[12]==144,"fullscreen refresh stays at the native mode independently of monitor and software FPS limits");
    auto manualSettings=WfeSettings::Parse(nlohmann::json{{"GraphicsRefreshRate",144}});
    check(manualSettings.Profile().find("FPSREFRESHRATE = 144")!=std::string::npos,"manual refresh rate reaches the exported legacy profile");
    nativeRefresh=60;g_settings=manualSettings;ParametersHook(render,0,&values);
    check(values[12]==144,"an explicit supported fullscreen refresh overrides the native default");
    pixelFormat=D3DFMT_R5G6B5;ParametersHook(render,0,&values);
    check(values[12]==60,"a refresh supported only at a different pixel format preserves the native mode");pixelFormat=D3DFMT_X8R8G8B8;
    bool badRate=false;try{WfeSettings::Parse(nlohmann::json{{"GraphicsRefreshRate",-1}});}catch(...){badRate=true;}
    check(badRate,"negative refresh rates are rejected by the native settings parser");
    g_settings.GraphicsRefreshRate=240;ParametersHook(render,0,&values);
    check(values[12]==60,"unsupported manual refresh preserves the native fullscreen mode");
    windowed=true;g_settings.GraphicsRefreshRate=144;ParametersHook(render,0,&values);
    check(values[12]==0,"manual fullscreen refresh cannot override the windowed desktop presentation");windowed=false;
    for(const auto& bad:std::array<nlohmann::json,5>{nlohmann::json(-1),nlohmann::json(1001),nlohmann::json(144.5),nlohmann::json("144"),nlohmann::json(true)}){
        bool rejected=false;try{WfeSettings::Parse(nlohmann::json{{"GraphicsRefreshRate",bad}});}catch(...){rejected=true;}
        check(rejected,"manual refresh rejects malformed and out-of-range JSON values");
    }
    g_settings=WfeSettings{};
    displayRate=144;nativeRefresh=60;g_settings.GraphicsFpsLimit=0;
    g_settings.Graphics=false;ParametersHook(render,0,&values);check(values[12]==60&&values[13]==1,"disabled graphics leaves native presentation parameters unchanged");g_settings.Graphics=true;
    thread=18;ParametersHook(render,0,&values);check(values[12]==60&&values[13]==1,"foreign renderer threads preserve native parameters");thread=17;
    failParameters=true;values.fill(77);check(ParametersHook(render,0,&values)==0&&values[13]==77,"failed native parameter queries are not rewritten");failParameters=false;
    const auto beforeNull=parametersCalls;check(!ParametersHook(render,0,nullptr)&&!ParametersHook(0,0,&values)&&parametersCalls==beforeNull,"null renderer/output pointers do not call native methods");
    g_settings.VSync=false;Pulse();
    check(options==std::vector<std::pair<uint32_t,uint32_t>>{{4,144},{17,144},{22,64},{13,0}}&&commits==std::vector<uint32_t>{4,17,22,13}&&Memory::Value<uint32_t>(g_image.Address(0xB685D8))==0,
        "game options apply refresh, FPS minimum and independent frame-buffer unlock with the validated thiscall ABI");
    check(resets==1&&seenRenderer==render&&resetValues[13]==0x80000000,"automatic graphics update refreshes the active Direct3D device once");
    check(resetValues[12]==60,"automatic device reset receives the supported native fullscreen refresh");
    check(WfeSourceFrames::displays[g_fps.generation].text=="FPS: 144.25"&&WfeSourceFrames::displays[g_fps.generation].visible&&
        WfeSourceFrames::displays[g_memory.generation].text=="Memory(MB): 512.00/4096 (12.50%)",
        "lobby FPS and advanced memory display use owned text frames and the actual 4 GB capacity");
    const auto oldOptions=options.size();Pulse();check(resets==1&&options.size()==oldOptions,"successive frames do not repeat device resets or persistent option writes");
    Memory::Write(render+0x50,12000u);tick+=249;Pulse();check(WfeSourceFrames::displays[g_fps.generation].text=="FPS: 144.25","FPS sample interval throttles text updates");
    ++tick;Pulse();check(WfeSourceFrames::displays[g_fps.generation].text=="FPS: 120.00","FPS refresh occurs at 250 milliseconds");
    g_settings.FpsInLobby=false;Pulse();check(!WfeSourceFrames::displays[g_fps.generation].visible&&!WfeSourceFrames::displays[g_memory.generation].visible,"lobby switch hides both FPS and advanced information");
    inGame=true;Pulse();check(WfeSourceFrames::displays[g_fps.generation].visible,"game FPS remains visible when lobby FPS is disabled");
    g_settings.AdvancedFps=false;Pulse();check(WfeSourceFrames::displays[g_fps.generation].visible&&!WfeSourceFrames::displays[g_memory.generation].visible,"advanced information has an independent switch");
    g_settings.FpsDisplay=false;Pulse();check(!WfeSourceFrames::displays[g_fps.generation].visible,"FPS master switch hides the source overlay");g_settings.FpsDisplay=true;
    g_settings.GraphicsAutoUpdate=false;Entered();Pulse();check(resets==1&&options.size()==oldOptions,"disabled automatic update does not reset the device or reapply settings on map entry");
    g_settings.GraphicsAutoUpdate=true;Entered();Pulse();check(resets==2&&options.size()==oldOptions+4,"enabled automatic update reapplies graphics once per map entry");
    displayRate=60;Entered();Pulse();
    check(options[options.size()-4]==std::make_pair(4u,60u)&&options[options.size()-3]==std::make_pair(17u,60u)&&resetValues[12]==60,
        "60 Hz display settings and automatic reset do not persist an invented 64 Hz refresh");displayRate=144;
    Memory::Write(g_image.Address(0xBC5420),other);Pulse();check(resets==4,"a replacement renderer triggers its own single refresh");
    Memory::Write(g_image.Address(0xB665C8),0u);Entered();Pulse();check(glCalls==1&&!glEnabled&&resets==4,"OpenGL refresh uses its own swap-interval path (type 0)");
    g_settings.VSync=true;Entered();Pulse();check(glCalls==2&&glEnabled,"OpenGL VSync follows the saved option");
    g_settings.GraphicsFpsLimit=100;g_lastFrame=0;now=100000;LimitFrames();now+=2000;LimitFrames();
    check(sleeps>0&&yields>0&&now>=110000&&now<111000,"FPS limiter waits only the remainder of a frame through injectable clock and wait APIs");
    const auto waitCount=sleeps+yields;g_settings.GraphicsFpsLimit=0;LimitFrames();check(!g_lastFrame&&sleeps+yields==waitCount,"zero FPS limit is fully unlocked and does not wait");
    g_settings.GraphicsFpsLimit=100;failFrequency=true;LimitFrames();check(!g_lastFrame,"failed performance frequency queries do not enter a wait loop");failFrequency=false;
    {
        HighResFramePacer pacer;
        LARGE_INTEGER freq{},t0{},t1{};
        QueryPerformanceFrequency(&freq);
        pacer.Pace(200); // prime first frame
        QueryPerformanceCounter(&t0);
        for(int i=0;i<8;++i)pacer.Pace(200);
        QueryPerformanceCounter(&t1);
        const double avgMs=static_cast<double>(t1.QuadPart-t0.QuadPart)*1000.0/static_cast<double>(freq.QuadPart)/8.0;
        check(avgMs>=4.0&&avgMs<=7.0,"PC-01 HighResFramePacer paces 200 FPS near 5ms/frame without 15.6ms timer oversleep");
        // R-01: Precomputed tick thresholds, budget capping at 300/800 FPS, and adaptive EMA bounds
        {
            constexpr LONGLONG k10MHz=10000000LL;
            const auto w300=HighResFramePacer::ComputePacingWindow(k10MHz/300,k10MHz,true,0);
            const auto w800=HighResFramePacer::ComputePacingWindow(k10MHz/800,k10MHz,true,750);
            const auto w800Fb=HighResFramePacer::ComputePacingWindow(k10MHz/800,k10MHz,false,1800);
            check(w300.spinReserveUs==450&&w300.waitThresholdUs==700&&w300.spinReserveTicks==4500&&w300.waitThresholdTicks==7000&&
                w800.spinReserveUs<=312&&w800.waitThresholdUs<1250&&w800Fb.spinReserveUs<=625&&w800Fb.waitThresholdUs<1250,
                "R-01 HighResFramePacer precomputes tick windows and caps spin reserve below frame budget at 300-800 FPS");
            LONGLONG spin=450;
            for(int i=0;i<32;++i)spin=HighResFramePacer::UpdateAdaptiveSpinUs(spin,20000,true);
            const bool cappedHigh=(spin==750);
            for(int i=0;i<96;++i)spin=HighResFramePacer::UpdateAdaptiveSpinUs(spin,0,true);
            const bool convergedLow=(spin>=250&&spin<=270);
            check(cappedHigh&&convergedLow,"R-01 HighResFramePacer adaptive EMA clamps spikes to 750us and converges down toward 250us");
            pacer.Reset();
            pacer.Pace(300);
            QueryPerformanceCounter(&t0);
            for(int i=0;i<12;++i)pacer.Pace(300);
            QueryPerformanceCounter(&t1);
            const double avg300Ms=static_cast<double>(t1.QuadPart-t0.QuadPart)*1000.0/static_cast<double>(freq.QuadPart)/12.0;
            check(avg300Ms>=2.4&&avg300Ms<=5.0,"R-01 HighResFramePacer paces 300 FPS accurately with adaptive spin reserve");
        }
        pacer.Pace(0);
        check(!pacer.LastFrame()&&!pacer.AdaptiveSpinUs()&&!pacer.HasActiveTimer()&&!pacer.HoldsFallbackPeriod(),"PC-01 HighResFramePacer releases timer and fallback period cleanly on live FpsLimit=0");
    }
    g_settings.GraphicsFpsLimit=0;const auto created=WfeSourceFrames::created;WfeSourceFrames::Clear();Pulse();check(WfeSourceFrames::created>created,"game-owned parent teardown invalidates and recreates source FPS text generations");
    const auto oldDeleted=WfeSourceFrames::deleted;Leaving();check(!g_fps.generation&&!g_memory.generation&&WfeSourceFrames::deleted>oldDeleted,"map leave destroys only the owned FPS/memory frames");
    const auto beforeForeign=resets;thread=18;Entered();Pulse();check(resets==beforeForeign&&!g_fps.generation,"foreign-thread rendering cannot create frames or refresh graphics");thread=17;
    Memory::Write(g_image.Address(0xB685D8),7u);RestoreBuffer();check(Memory::Value<uint32_t>(g_image.Address(0xB685D8))==7,"frame-buffer cleanup preserves a competing component's later edit");
    g_frameBufferOwned=true;g_frameBufferOriginal=1;g_frameBufferWritten=0;Memory::Write(g_image.Address(0xB685D8),0u);RestoreBuffer();check(Memory::Value<uint32_t>(g_image.Address(0xB685D8))==1,"owned frame-buffer edits restore the captured original");
    g_installed=true;g_settings.GraphicsAutoUpdate=false;g_settings.GraphicsFpsLimit=0;g_settings.MouseLock=true;g_settings.BuffDuration=false;
    RefreshRequest request{1,144,0,0,0,0,0,0,0};COPYDATASTRUCT data{kRefreshRequest,sizeof(request),request.data()};
    const auto payload=reinterpret_cast<intptr_t>(&data);const auto oldResets=resets;
    check(Message(WM_COPYDATA,payload)&&g_requestPending&&resets==oldResets&&g_settings.FrameBufferUnlocked,
        "manual graphics requests queue a snapshot without resetting the device or mutating settings in the window callback");
    const auto beforeGlQuery=parametersCalls;Pulse();
    check(!g_requestPending&&resets==oldResets&&glCalls==3&&!glEnabled&&!g_settings.FrameBufferUnlocked&&!g_settings.FpsDisplay&&
        g_settings.GraphicsRefreshRate==144&&g_settings.MouseLock&&!g_settings.BuffDuration,
        "the render callback applies only requested graphics fields without enabling other game features");
    check(parametersCalls==beforeGlQuery,"manual OpenGL refresh never calls a Direct3D method on its renderer object");
    const auto refreshedOptions=options.size();Pulse();
    check(glCalls==3&&options.size()==refreshedOptions,"one manual request causes one graphics refresh even with automatic updates disabled");
    Memory::Write(g_image.Address(0xB665C8),1u);Message(WM_COPYDATA,payload);Pulse();
    check(resets==oldResets+1&&resetValues[12]==144&&resetValues[13]==0x80000000&&
        options[options.size()-4]==std::make_pair(4u,144u),"manual Direct3D refresh uses a supported explicit mode and the saved VSync switch");
    request[1]=240;Message(WM_COPYDATA,payload);Pulse();
    check(resetValues[12]==60&&options[options.size()-4]==std::make_pair(4u,60u),"unsupported refresh cannot enter either native options or Direct3D reset parameters");
    request[1]=144;windowed=true;Message(WM_COPYDATA,payload);Pulse();
    check(resetValues[12]==0&&options[options.size()-4]==std::make_pair(4u,144u),"windowed refresh uses the current desktop rate and zero D3D fullscreen refresh");windowed=false;
    const auto beforeBad=resets;
    for(size_t i=0;i<request.size();++i){auto previous=request[i];request[i]=i?1001:2;
        check(!Message(WM_COPYDATA,payload)&&!g_requestPending,"invalid request fields cannot queue a graphics reset");request[i]=previous;}
    data.cbData-=4;check(!Message(WM_COPYDATA,payload),"truncated graphics requests are rejected");data.cbData+=4;
    data.dwData=0;check(!Message(WM_COPYDATA,payload),"unrelated WM_COPYDATA protocols are ignored");data.dwData=kRefreshRequest;
    data.lpData=reinterpret_cast<void*>(1);check(!Message(WM_COPYDATA,payload),"unreadable graphics request data is rejected");data.lpData=request.data();
    check(!Message(WM_COPYDATA,1)&&!Message(WM_KEYDOWN,payload),"invalid request headers and unrelated window messages cannot apply settings");
    thread=18;check(!Message(WM_COPYDATA,payload),"foreign threads cannot queue graphics changes");thread=17;
    g_settings.Graphics=false;check(!Message(WM_COPYDATA,payload),"manual refresh cannot enable disabled native graphics");g_settings.Graphics=true;
    g_installed=false;check(!Message(WM_COPYDATA,payload),"an inactive native backend never acknowledges graphics requests");g_installed=true;
    check(resets==beforeBad&&!g_requestPending,"rejected messages leave pending state and renderer unchanged");
    if(argc==3&&std::string(argv[1])=="--managed-graphics-request"){
        std::ifstream stream(argv[2],std::ios::binary);RefreshRequest managed{};stream.read(reinterpret_cast<char*>(managed.data()),sizeof(managed));
        check(stream.gcount()==sizeof(managed)&&stream.peek()==std::ifstream::traits_type::eof()&&managed==request,"managed graphics wire format matches all nine native fields exactly");
        data.lpData=managed.data();check(Message(WM_COPYDATA,payload)&&g_requested==managed,"managed graphics request is accepted by the actual native message parser");g_requestPending=false;data.lpData=request.data();
    }
    g_refreshDisplay=false;const auto unchangedResets=resets;
    auto chatOnly=g_settings;chatOnly.QuickChatMessage="changed chat";PublishSettings(chatOnly);Pulse();
    check(resets==unchangedResets&&!g_refreshDisplay,"saving unrelated inner settings does not reset the graphics device");
    auto changedGraphics=g_settings;changedGraphics.VSync=!changedGraphics.VSync;PublishSettings(changedGraphics);Pulse();
    check(resets==unchangedResets+1,"a changed inner VSync checkbox refreshes the native device on the next render");
    Memory::Write(g_image.Address(0xB685D8),uint32_t{7});g_frameBufferOwned=false;g_applied=false;
    auto withFb=g_settings;withFb.Graphics=true;withFb.runtimeCoreFallback=false;withFb.FrameBufferUnlocked=true;
    PublishSettings(withFb);Pulse();
    check(g_frameBufferOwned&&Memory::Value<uint32_t>(g_image.Address(0xB685D8))==0,"enabled source graphics owns framebuffer flag when unlocked");
    const auto beforeDisableResets=resets;
    auto disabledGraphics=g_settings;disabledGraphics.Graphics=false;
    const auto savedParams=g_parameters;
    g_parameters=reinterpret_cast<GetParameters>(ParametersFixture);
    PublishSettings(disabledGraphics);Pulse();
    g_parameters=savedParams;
    check(!g_frameBufferOwned&&Memory::Value<uint32_t>(g_image.Address(0xB685D8))==7&&resets==beforeDisableResets+1,
        "disabling Graphics via live reload restores owned framebuffer memory and resets the renderer to native parameters");
    PublishSettings(withFb);Pulse();
    auto fallback=g_settings;fallback.runtimeCoreFallback=true;fallback.runtimeUnlockFPS=false;
    const auto optionCount=options.size();PublishSettings(fallback);Pulse();Parameters native{};ParametersHook(render,0,&native);
    check(options.size()==optionCount+1&&options.back().first==22&&native[13]==1&&!g_frameBufferOwned,"shared FPS fallback preserves native VSync and framebuffer settings while updating only its owned limit");
    // Round 27 (NC-10): OpenGL mode restores native VSync when hot-reloading back to fallback with unlockFPS disabled
    const auto fallbackBase=g_settings;
    Memory::Write(g_image.Address(0xB665C8),0u);g_openGlSyncOwned=false;
    const auto glCallsBeforeFallback=glCalls;
    auto glFallback=fallbackBase;PublishSettings(glFallback);g_refreshDisplay=true;Pulse();
    check(glCalls==glCallsBeforeFallback&&!g_openGlSyncOwned,"Round 27 NC-10 fallback OpenGL mode never modifies native VSync when it was never owned");
    auto glUnlock=fallbackBase;glUnlock.runtimeUnlockFPS=true;glUnlock.VSync=false;
    PublishSettings(glUnlock);Pulse();
    check(glCalls==glCallsBeforeFallback+1&&!glEnabled&&g_openGlSyncOwned,"Round 27 NC-10 OpenGL unlockFPS disables VSync and marks ownership");
    auto glRestore=fallbackBase;glRestore.runtimeUnlockFPS=false;glRestore.VSync=false;
    PublishSettings(glRestore);Pulse();
    check(glCalls==glCallsBeforeFallback+2&&glEnabled&&!g_openGlSyncOwned,"Round 27 NC-10 OpenGL fallback restores native VSync after unlocking was disabled via live reload");
    // R-02: OpenGL VSync applies even when GraphicsAutoUpdate=false, retries after failed context, and reapplies on HGLRC recreation
    {
        const auto savedCtxFn=g_host.openGlContext;
        g_host.openGlContext=GlContextFixture;
        glContext=reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x1001));
        glFail=false;
        auto glAutoOff=WfeSettings{};glAutoOff.Graphics=true;glAutoOff.GraphicsAutoUpdate=false;glAutoOff.VSync=false;glAutoOff.runtimeUnlockFPS=true;glAutoOff.runtimeCoreFallback=false;
        g_settings=glAutoOff;g_refreshDisplay=false;g_openGlSyncOwned=false;g_openGlSyncApplied=false;g_lastOpenGlContext=nullptr;
        const auto c0=glCalls;
        Pulse();
        const bool appliedWithAutoUpdateOff=(glCalls==c0+1&&!glEnabled&&g_openGlSyncOwned&&g_openGlSyncApplied&&g_lastOpenGlContext==glContext);
        Pulse();
        const bool steadyNoRepeat=(glCalls==c0+1);
        check(appliedWithAutoUpdateOff&&steadyNoRepeat,"R-02 OpenGL applies wglSwapIntervalEXT(0) even when GraphicsAutoUpdate=false without repeating on steady frames");

        g_openGlSyncApplied=false;g_openGlSyncOwned=false;g_lastOpenGlContext=nullptr;g_refreshDisplay=true;
        glContext=nullptr;glFail=true;
        const auto c1=glCalls;
        Pulse();
        const bool retainedPendingOnFail=(glCalls==c1+1&&!g_openGlSyncApplied&&!g_openGlSyncOwned&&g_refreshDisplay);
        glContext=reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x2002));glFail=false;
        Pulse();
        const bool retriedWhenReady=(glCalls==c1+2&&!glEnabled&&g_openGlSyncApplied&&g_openGlSyncOwned&&!g_refreshDisplay&&g_lastOpenGlContext==glContext);
        Pulse();
        const bool steadyAfterRetry=(glCalls==c1+2);
        check(retainedPendingOnFail&&retriedWhenReady&&steadyAfterRetry,"R-02 OpenGL retains pending refresh when context is not ready and retries cleanly on the next frame");

        glContext=reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x3003));
        Pulse();
        const bool reappliedOnNewContext=(glCalls==c1+3&&!glEnabled&&g_lastOpenGlContext==glContext);
        Pulse();
        const bool steadyAfterContextSwitch=(glCalls==c1+3);
        check(reappliedOnNewContext&&steadyAfterContextSwitch,"R-02 OpenGL reapplies wglSwapIntervalEXT once when HGLRC is recreated on the same renderer");

        // L-2: Latch persistent wglSwapIntervalEXT failure per non-null (HGLRC, desired) to stop per-frame wglGetProcAddress + VirtualQuery churn.
        glContext=reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x4004));
        glFail=true;
        g_openGlSyncApplied=false;g_openGlSyncOwned=false;g_lastOpenGlContext=nullptr;
        g_openGlFailedContext=nullptr;g_openGlFailedDesired=false;g_refreshDisplay=false;
        const auto cFail0=glCalls;
        for(int i=0;i<20;++i)Pulse();
        const bool latchedAfterSingleFail=(glCalls==cFail0+1&&g_openGlFailedContext==glContext&&!g_openGlSyncApplied);
        glContext=reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x5005));
        glFail=false;
        Pulse();
        const bool retriedAndSucceededOnNewContext=(glCalls==cFail0+2&&g_openGlSyncApplied&&g_openGlSyncOwned&&g_openGlFailedContext==nullptr&&g_lastOpenGlContext==glContext);
        check(latchedAfterSingleFail&&retriedAndSucceededOnNewContext,
            "L-2 OpenGL latches wglSwapIntervalEXT failure per non-null HGLRC without per-frame retries and recovers on new context");

        glContext=nullptr;glFail=false;g_host.openGlContext=savedCtxFn;
        g_openGlSyncOwned=false;g_openGlSyncApplied=false;g_lastOpenGlContext=nullptr;
        g_openGlFailedContext=nullptr;g_openGlFailedDesired=false;
    }
    Memory::Write(g_image.Address(0xB665C8),1u);
    g_settings=WfeSettings{};g_settings.VSync=true;g_installed=false;
    Memory::Write(g_image.Address(0x5FCF9),std::array<BYTE,3>{0x83,0xE0,0xFB});
    OwnedPatches patch({{0x5FCF9,{0x83,0xE0,0xFB},{0x83,0xE0,0xFF}}});
    check(patch.Install(g_image)&&Memory::Matches(g_image.Address(0x5FCF9),{0x83,0xE0,0xFF})&&patch.Restore(g_image),"FPS unlock changes the AND mask without corrupting its ModRM byte");
    check(Install(reinterpret_cast<uintptr_t>(ParametersFixture)),"install real Detours on a first-party Direct3D parameter fixture");
    auto query=reinterpret_cast<GetParameters>(ParametersFixture);bool abi=true;for(unsigned i=0;i<1000;++i){Parameters p{};abi=abi&&query(render,&p)==1&&p[13]==0;}
    check(abi,"1000 native Direct3D parameter calls preserve thiscall pointer and stack cleanup");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&g_parameters),reinterpret_cast<PVOID>(ParametersHook));check(DetourTransactionCommit()==NO_ERROR,"Direct3D fixture detaches cleanly");}
    WfeSourceRender::g_thread=17;WfeSourceRender::g_threadId=ThreadFixture;WfeSourceRender::g_pulse=PulseFixture;WfeSourceRender::g_before=PrepareFixture;
    check(WfeSourceRender::Install(reinterpret_cast<uintptr_t>(RenderFixture)),"install real Detours on a first-party native render fixture");
    auto renderCall=reinterpret_cast<uint32_t(__fastcall*)(uintptr_t,uintptr_t)>(RenderFixture);abi=true;
    for(unsigned i=0;i<1000;++i)abi=abi&&renderCall(123,456)==0x17345678&&seenFirst==123&&seenSecond==456;
    check(abi&&pulseCalls==1000,"1000 render callbacks preserve incoming ECX/EDX and the original result");
    bool ordered=preparations==1000&&renderOrder.size()==3000;for(size_t i=0;i+2<renderOrder.size();i+=3)ordered=ordered&&renderOrder[i]==1&&renderOrder[i+1]==2&&renderOrder[i+2]==3;
    check(ordered,"render preparation native draw and post-render callback execute in that order exactly once");
    WfeSourceRender::g_pulse=RecursivePulseFixture;renderCall(1,2);check(pulseCalls==1001&&seenFirst==9,"recursive native rendering does not recurse into source callbacks");
    WfeSourceRender::g_before=RecursivePrepareFixture;WfeSourceRender::g_pulse=PulseFixture;renderOrder.clear();const auto previousPreparations=preparations;const auto previousPosts=pulseCalls;renderCall(1,2);
    check(preparations==previousPreparations+1&&pulseCalls==previousPosts+1&&renderOrder==std::vector<int>{1,2,2,3}&&seenFirst==1,"render preparation reentry forwards native drawing without recursively invoking either source callback");
    WfeSourceRender::g_before=PrepareFixture;renderOrder.clear();const auto beforeNativePreparation=preparations,beforeNativePost=pulseCalls;reenterDraw=true;
    check(renderCall(3,4)==0x17345678&&seenFirst==3&&seenSecond==4&&preparations==beforeNativePreparation+1&&pulseCalls==beforeNativePost+1&&renderOrder==std::vector<int>{1,2,2,3},
        "native renderer reentry cannot duplicate before-draw transforms or post-render frame limiting");
    thread=18;const auto beforePulse=pulseCalls;renderCall(1,2);check(pulseCalls==beforePulse,"foreign render threads call the original renderer without source UI work");thread=17;
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&WfeSourceRender::g_render),reinterpret_cast<PVOID>(WfeSourceRender::RenderHook));check(DetourTransactionCommit()==NO_ERROR,"render fixture detaches cleanly");}
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

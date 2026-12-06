// Monitor callbacks are first-party; no original Game/WFE instructions run.
#include "../../dllloader/dllloader/AssistSourceAspectRatio.cpp"
#include <iostream>
#include <thread>
#include <limits>
namespace WfeSourceWindow {HWND GameWindow(){return nullptr;}}
namespace Fixture {
using namespace WfeSourceAspectRatio;
unsigned passes=0,failures=0,windows=0,monitors=0,infos=0,ticks=0;
bool alive=true,monitorOk=true,infoOk=true,abi=true;
DWORD now=0;HWND window=reinterpret_cast<HWND>(123);
RECT rectangle{0,0,1920,1080};
enum class Event {Tick,Window,Monitor,Info};
Event trigger=Event::Tick;std::function<void()> callback;
void Emit(Event event){if(callback&&event==trigger){auto fn=std::move(callback);callback={};fn();}}
DWORD WINAPI Tick(){++ticks;Emit(Event::Tick);return now;}
HWND Window(){++windows;Emit(Event::Window);return window;}
HWND OtherWindow(){return Window();}
HMONITOR WINAPI Monitor(HWND value,DWORD flags){++monitors;abi=abi&&value==window&&flags==MONITOR_DEFAULTTONEAREST;Emit(Event::Monitor);return monitorOk?reinterpret_cast<HMONITOR>(456):nullptr;}
BOOL WINAPI Info(HMONITOR value,LPMONITORINFO data){++infos;abi=abi&&value==reinterpret_cast<HMONITOR>(456)&&data&&data->cbSize==sizeof(MONITORINFO);
    if(data){data->rcMonitor=rectangle;data->rcWork={0,0,800,600};}Emit(Event::Info);return infoOk;}
Host host{Window,Monitor,Info,Tick};WfeSettings settings;
void Check(bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';ok?++passes:++failures;}
bool AliveGate(){return alive;}
void Setup(){
    Reset();Initialize();windows=monitors=infos=ticks=0;alive=monitorOk=infoOk=abi=true;now=0;window=reinterpret_cast<HWND>(123);
    rectangle={0,0,1920,1080};callback={};settings={};settings.InterfaceAutoAspectRatio=true;host={Window,Monitor,Info,Tick};
}
}
int main(){
    using namespace Fixture;using namespace WfeSourceAspectRatio;
    int output=99;
    Check(!Read(settings,output,AliveGate,host)&&output==99&&!windows&&!monitors&&!ticks,"Uninitialized aspect service has no outputs or desktop calls");
    Check(!Initialize()&&!Initialize()&&!windows&&!monitors&&!ticks,"Same game-thread startup is idempotent and performs no desktop queries");
    for(const auto& row:std::array<std::array<int,3>,11>{{
        {800,600,1},{1920,1080,2},{1920,1200,3},{2520,1080,4},{3840,1080,5},{3440,1440,0},
        {0,1080,0},{1920,0,0},{-1920,1080,0},{1920,-1080,0},{0,0,0}}})
        Check(MonitorId({-100,-200,row[0]-100,row[1]-200})==uint32_t(row[2]),"Native monitor ID uses exact full-monitor ratios and rejects unusable dimensions");
    for(int id=0;id<=4;++id){Setup();settings.InterfaceAutoAspectRatio=false;settings.InterfaceAspectRatio=id;output=99;
        Check(Read(settings,output,AliveGate,{nullptr,nullptr,nullptr,nullptr})&&output==(id==4?3:id)&&!windows&&!monitors&&!infos&&!ticks,
            "All five saved manual choices retain original 0..3 clamping without any Windows calls");}
    for(int id:{-1,5,(std::numeric_limits<int>::max)()}){Setup();settings.InterfaceAspectRatio=id;output=99;
        Check(!Read(settings,output,AliveGate,host)&&output==99&&!windows&&!monitors&&!ticks,"Invalid saved choices are rejected without output cache or desktop changes");}
    Setup();Check(Read(settings,output,AliveGate,host)&&output==2&&abi&&monitors==1&&infos==1,"Automatic lookup passes native monitor ABI and uses the full monitor instead of work area");
    now=999;rectangle={0,0,1920,1200};int cursor=99,interfaceValue=99;
    Check(Read(settings,cursor,AliveGate,host)&&Read(settings,interfaceValue,AliveGate,host)&&cursor==2&&interfaceValue==cursor&&monitors==1,
        "Cursor and interface consumers share one unchanged monitor sample within one second");
    now=1000;Check(Read(settings,output,AliveGate,host)&&output==3&&monitors==2,"A new sample after one second updates all consumers to the same native table ID");
    now=1100;window=reinterpret_cast<HWND>(124);rectangle={0,0,2520,1080};
    Check(Read(settings,output,AliveGate,host)&&output==4&&monitors==3,"A replaced game HWND immediately invalidates a cached monitor association");
    host.window=OtherWindow;rectangle={0,0,3840,1080};
    Check(Read(settings,output,AliveGate,host)&&output==5&&monitors==4,"A different monitor API set cannot inherit another consumer's cached sample");
    Setup();now=0xFFFFFF00u;Read(settings,output,AliveGate,host);now=500;
    Check(Read(settings,output,AliveGate,host)&&monitors==1,"GetTickCount wraparound preserves a still-fresh shared sample");
    now=1000;Check(Read(settings,output,AliveGate,host)&&monitors==2,"GetTickCount wraparound expires the sample after the actual interval");
    for(bool missingMonitor:{false,true}){Setup();monitorOk=!missingMonitor;infoOk=false;
        Check(Read(settings,output,AliveGate,host)&&output==0&&monitors==1&&infos==(missingMonitor?0u:1u),"Missing monitor or failed information returns a defined native-table fallback");
        Check(Read(settings,output,AliveGate,host)&&output==0&&monitors==1,"Failed monitor sampling is shared and throttled without repeated desktop queries");}
    Setup();alive=false;output=99;
    Check(!Read(settings,output,AliveGate,host)&&!Read(settings,output,{},host)&&output==99&&!ticks&&!windows&&!g_sample.valid,
        "A missing or stale UI lifetime gate cannot query Windows or publish monitor state");
    Setup();Read(settings,output,AliveGate,host);now=1000;rectangle={0,0,1920,1200};trigger=Event::Info;callback=[]{alive=false;};output=99;
    Check(!Read(settings,output,AliveGate,host)&&output==99&&g_sample.valid&&g_sample.ratio==2&&g_sample.tick==0,
        "A cancelled refresh preserves another consumer's last complete cache entry");
    alive=true;Check(Read(settings,output,AliveGate,host)&&output==3&&g_sample.tick==1000,
        "A later live consumer can retry an invalidated monitor sample without inheriting partial data");
    for(Event event:{Event::Tick,Event::Window,Event::Monitor,Event::Info})for(unsigned action=0;action<4;++action){Setup();trigger=event;output=99;
        callback=[&]{if(action==0)alive=false;if(action==1){Reset();Initialize();}
            if(action==2)settings.InterfaceAutoAspectRatio=false;
            if(action==3){int nested=77;abi=abi&&!Read(settings,nested,AliveGate,host)&&nested==77;}};
        const bool read=Read(settings,output,AliveGate,host);
        Check(action==3?(read&&output==2&&g_sample.valid&&abi):(!read&&output==99&&!g_sample.valid),
            "Each native monitor stage rejects stale lifetime configuration generation or reentry before publication");
        Check(!g_reading,"Monitor cancellation and nested reads always release the sampler's busy guard");
    }
    Setup();output=99;bool requested=true,initialized=true;
    std::thread worker([&]{initialized=Initialize()==nullptr;requested=Read(settings,output,AliveGate,host);});worker.join();
    Check(!initialized&&!requested&&output==99&&!windows&&!monitors&&!ticks,"Foreign threads cannot initialize query or mutate the game-thread aspect service");
    Setup();output=99;bool reset=false;
    Check(!Read(settings,output,[&]{if(!reset){reset=true;Reset();Initialize();}return true;},host)&&output==99&&!g_sample.valid,
        "A lifetime check cannot reset and revive an old request into the new service generation");
    Setup();bool repeated=true;for(unsigned i=0;i<128;++i){settings.InterfaceAspectRatio=i%5;settings.InterfaceAutoAspectRatio=(i&1)!=0;
        now=i*1000;rectangle=i%2?RECT{0,0,1920,1200}:RECT{0,0,1920,1080};int first=99,second=99;
        const auto reads=monitors;repeated=repeated&&Read(settings,first,AliveGate,host)&&Read(settings,second,AliveGate,host)&&first==second&&
            monitors==reads+(settings.InterfaceAutoAspectRatio?1u:0u);}
    Check(repeated&&abi,"128 automatic/manual changes keep paired consumers coherent with one monitor query per sample");
    Reset();std::cout<<passes<<" PASS, "<<failures<<" FAIL\n";return failures?1:0;
}

// Executes first-party projection stubs only; no game instruction is called.
#include "../../dllloader/dllloader/GameOptWideScreen.cpp"
#include <iostream>
#include <array>
#include <thread>
#include <cstring>
#include "../../dllloader/dllloader/third_party/detours/detours.h"
#include "../../dllloader/dllloader/AssistFeatureOwnership.h"
namespace Fixture {
HWND window=nullptr;
int nativeCalls=0;
int baseCalls=0,hookCalls=0;bool hookFailure=false;
Version version=Version::v127a;
std::array<float,4> nativeArgs{};DWORD nativeEdx=0;
__declspec(noinline) void __fastcall Projection(float* output,DWORD edx,float fov,float aspect,float nearZ,float farZ){
    ++nativeCalls;nativeEdx=edx;nativeArgs={fov,aspect,nearZ,farZ};
    if(output)for(unsigned i=0;i<16;++i)output[i]=700.0f+i;
}
}
Game::Game(){} Game::~Game(){}
Game* GetGameInstance(){static Game game;return &game;}
HWND Game::GetGameWindow(){return Fixture::window;}
DWORD Game::GetGameDllBase(){++Fixture::baseCalls;return static_cast<DWORD>(reinterpret_cast<uintptr_t>(Fixture::Projection)-0xD31D0);}
Version Game::GetGameVersion(){return Fixture::version;}
void Game::InlineHook(void* target,void* detour,void*& callback){
    ++Fixture::hookCalls;callback=target;
    if(Fixture::hookFailure)throw std::runtime_error("injected first-party hook failure");
    if(DetourTransactionBegin()!=NO_ERROR)throw std::runtime_error("fixture begin failed");
    if(DetourUpdateThread(GetCurrentThread())!=NO_ERROR||DetourAttach(&callback,detour)!=NO_ERROR){DetourTransactionAbort();throw std::runtime_error("fixture attach failed");}
    if(DetourTransactionCommit()!=NO_ERROR)throw std::runtime_error("fixture commit failed");
}
Config::Config(){} Config::~Config(){}
Config* GetConfig(){static Config value;return &value;}
int main(){
    using namespace Fixture;using namespace WarcraftHelperWideScreen;
    int failures=0;auto check=[&](bool value,const char* name){std::cout<<(value?"PASS ":"FAIL ")<<name<<'\n';failures+=!value;};
    WarcraftHelperSettings requested;requested.wideScreen=false;WfeSettings wfe;wfe.Graphics=false;wfe.RemoveMapSizeLimit=false;wfe.UtilityWideScreenKey="Ctrl+F6";
    auto resolved=ResolveHelperFeatures(requested,wfe,true);
    check(resolved.runtimeWideScreenToggle&&!resolved.wideScreen&&!resolved.unlockFPS&&!resolved.showFPS&&
        resolved.autoFullScreen==requested.autoFullScreen&&!resolved.unlockMapSize&&resolved.showHPBar==requested.showHPBar&&
        resolved.autoSaveReplay==requested.autoSaveReplay&&!resolved.fpsLimit&&resolved.targetFps==requested.targetFps,
        "shared source graphics takes FPS and map-limit ownership without enabling a saved disabled widescreen setting");
    check(!ResolveHelperFeatures(requested,wfe,false).runtimeWideScreenToggle,"disabled WFE cannot prepare a projection hook through a saved hotkey");
    wfe.UtilityWideScreenKey.clear();check(ResolveHelperFeatures(requested,wfe,true).runtimeWideScreenToggle,"shared core prepares an inert projection hook so its inner checkbox can be enabled live later");
    check(!WarcraftHelperSettings::Parse(nlohmann::json::parse(R"({"runtimeWideScreenToggle":true,"RuntimeWideScreenToggle":true,"WideScreen":false})")).runtimeWideScreenToggle,
        "user JSON cannot directly enable the internal runtime projection preparation flag");
    p_orgCreateMatrixPerspectiveFov=Fixture::Projection;
    g_state=1;
    std::array<float,16> matrix{};
    CreateMatrixPerspectiveFov(matrix.data(),0xAABBCCDD,1.2f,4.0f/3.0f,100.0f,10000.0f);
    check(Fixture::nativeCalls==1&&matrix[0]==700&&matrix[15]==715&&Fixture::nativeEdx==0xAABBCCDD&&Fixture::nativeArgs[0]==1.2f,
        "unavailable client dimensions preserve the native projection matrix and arguments");
    g_state=0;nativeCalls=0;
    CreateMatrixPerspectiveFov(matrix.data(),123,1.2f,1.3f,10,5000);
    check(nativeCalls==1&&matrix[0]==700&&nativeEdx==123,"disabled widescreen forwards the exact native projection instead of recomputing a replacement");
    uint32_t before=91,written=92;
    check(!Available()&&!Toggle(before,written)&&!Restore(0,0)&&before==91&&written==92,"unavailable projection controls leave state and output tokens untouched");
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"SodaFatWideScreenHiddenFixture";
    if(!RegisterClassW(&wc))return 1;
    window=CreateWindowExW(0,wc.lpszClassName,L"Projection fixture",WS_POPUP,0,0,1280,720,nullptr,nullptr,wc.hInstance,nullptr);if(!window)return 1;
    g_state=1;bool ratios=true;
    for(const auto size:std::array<std::pair<int,int>,5>{{{800,600},{1280,720},{2560,1080},{600,900},{1,1}}}){
        SetWindowPos(window,nullptr,0,0,size.first,size.second,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        nativeCalls=0;CreateMatrixPerspectiveFov(matrix.data(),321,1.2f,4.0f/3.0f,100,10000);
        const double wanted=1.0/((4.0/3.0)*size.first/size.second*.75);
        ratios=ratios&&nativeCalls==0&&std::abs(matrix[0]/matrix[5]-wanted)<.00001&&matrix[11]==1&&matrix[15]==0&&
            std::abs(matrix[10]-10100.0f/9900.0f)<.000001f&&std::abs(matrix[14]+2000000.0f/9900.0f)<.0001f;
        for(unsigned i=0;i<16;++i)if(i!=0&&i!=5&&i!=10&&i!=11&&i!=14)ratios=ratios&&matrix[i]==0;
    }
    check(ratios,"native projection matrix adapts to 4:3 widescreen ultrawide portrait and tiny client areas without changing depth terms");
    const float nan=std::numeric_limits<float>::quiet_NaN(),inf=std::numeric_limits<float>::infinity();bool fallbacks=true;
    for(const auto args:std::array<std::array<float,4>,9>{{{nan,1.3f,10,1000},{1.2f,inf,10,1000},{0,1.3f,10,1000},{1.2f,0,10,1000},{1.2f,1.3f,0,1000},{1.2f,1.3f,10,10},{1.2f,1.3f,100,10},{1.2f,1.3f,10,inf},{-1,1.3f,10,1000}}}){
        nativeCalls=0;CreateMatrixPerspectiveFov(matrix.data(),0xDEADBEEF,args[0],args[1],args[2],args[3]);
        fallbacks=fallbacks&&nativeCalls==1&&nativeEdx==0xDEADBEEF&&matrix[0]==700&&std::memcmp(args.data(),nativeArgs.data(),sizeof(args))==0;
    }
    check(fallbacks,"invalid projection inputs fall back to native behavior with raw floating-point arguments preserved");
    nativeCalls=0;CreateMatrixPerspectiveFov(nullptr,0,1.2f,1.3f,10,1000);check(nativeCalls==0,"enabled projection never writes a null matrix pointer");
    SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);nativeCalls=0;
    CreateMatrixPerspectiveFov(matrix.data(),7,1.2f,1.3f,10,1000);check(nativeCalls==1&&matrix[0]==700,"zero-sized client areas preserve native projection");
    SetWindowPos(window,nullptr,0,0,1280,720,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    g_installed=true;g_state=0;
    check(Toggle(before,written)&&before==0&&written==3&&Enabled(),"runtime projection toggles publish an enabled bit and a new ownership revision");
    const auto first=written;Toggle(before,written);Toggle(before,written);
    check(Enabled()&&!Restore(0,first),"foreign controls returning to the same enabled bit still invalidate an old restore token");
    g_state=0;Toggle(before,written);check(Restore(before,written)&&!Enabled(),"owned projection changes restore the exact preceding enabled state");
    g_state=0xFFFFFFFE;before=91;written=92;
    check(!Toggle(before,written)&&!Restore(0,0xFFFFFFFE)&&g_state==0xFFFFFFFE&&before==91&&written==92,"exhausted projection revisions refuse ABA-prone state wrapping");
    g_state=0;std::atomic<bool> concurrent{true};std::array<std::thread,4> threads;
    for(auto& thread:threads)thread=std::thread([&]{for(unsigned i=0;i<5000;++i){uint32_t a,b;if(!Toggle(a,b)||b<=a)concurrent=false;}});
    for(auto& thread:threads)thread.join();
    check(concurrent&&g_state==40000&&!Enabled(),"20000 concurrent projection toggles preserve every revision and the final enabled parity");
    g_installed=false;g_state=0;p_orgCreateMatrixPerspectiveFov=nullptr;
    auto* config=GetConfig();config->m_wideScreen=false;config->m_runtimeWideScreenToggle=false;
    WideScreen control;control.Start();check(baseCalls==0&&hookCalls==0&&!Available(),"disabled projection without a configured hotkey installs no hook and reads no game base");
    config->m_runtimeWideScreenToggle=true;version=static_cast<Version>(999);control.Start();
    check(hookCalls==0&&!Available(),"unsupported game versions cannot prepare a runtime projection hook");version=Version::v127a;
    config->m_wideScreen=true;hookFailure=true;bool failed=false;try{control.Start();}catch(const std::exception&){failed=true;}
    check(failed&&!Available()&&!Enabled()&&!p_orgCreateMatrixPerspectiveFov&&config->m_wideScreen,"failed projection hooks clear bindings and runtime state while retaining the saved request");
    hookFailure=false;config->m_wideScreen=false;control.Start();
    check(Available()&&!Enabled()&&!config->m_wideScreen,"an explicit hotkey prepares native pass-through without enabling the saved disabled feature");
    bool abi=true;nativeCalls=0;
    for(unsigned i=0;i<10000;++i){
        Toggle(before,written);const float fov=1.0f+(i%50)*.01f;
        Projection(matrix.data(),0xA0000000u+i,fov,1.3f,10,5000);
        if(i&1)abi=abi&&matrix[0]==700&&nativeEdx==0xA0000000u+i&&nativeArgs==std::array<float,4>{fov,1.3f,10,5000};
        else abi=abi&&std::isfinite(matrix[0])&&matrix[0]>0&&matrix[0]!=700;
    }
    check(abi&&nativeCalls==5000&&!Enabled(),"10000 first-party detoured projection calls preserve fastcall registers float slots and stack cleanup across runtime changes");
    const auto priorHooks=hookCalls;control.Start();
    check(hookCalls==priorHooks&&!Enabled()&&!config->m_wideScreen,"repeated projection initialization preserves runtime and saved states without another hook");
    const bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
        DetourDetach(reinterpret_cast<PVOID*>(&p_orgCreateMatrixPerspectiveFov),reinterpret_cast<PVOID>(CreateMatrixPerspectiveFov))==NO_ERROR&&DetourTransactionCommit()==NO_ERROR;
    check(detached,"projection fixture detours detach cleanly");g_installed=false;g_state=0;p_orgCreateMatrixPerspectiveFov=nullptr;
    {
        // PC-03: verify negative cache prevents repeated PE/VirtualQuery scans on mismatched modules
        ResetPlatformWideScreenCache();
        g_platformModuleLookup=[](LPCWSTR)->HMODULE{return GetModuleHandleW(nullptr);};
        bool anyActive=false;
        for(int i=0;i<50;++i)anyActive=anyActive||PlatformWideScreenActive();
        check(!anyActive&&g_platformResolveCalls.load()==1u&&g_platformResolveState.load()==2u,
            "PC-03 PlatformWideScreenActive negative-caches mismatched modules without repeating PE/VirtualQuery scans");
        // Verify fast client-size notification overrides projection without GetClientRect and clears cleanly
        p_orgCreateMatrixPerspectiveFov=Fixture::Projection;
        g_state=1;
        NotifyClientSize(window,2560,1080);
        nativeCalls=0;CreateMatrixPerspectiveFov(matrix.data(),321,1.2f,4.0f/3.0f,100,10000);
        const double expectedUltra=1.0/((4.0/3.0)*(2560.0/1080.0)*0.75);
        check(nativeCalls==0&&std::abs(matrix[0]/matrix[5]-expectedUltra)<0.0001,
            "PC-03 NotifyClientSize feeds cached projection dimensions directly");
        InvalidateClientSize(window);
        check(ClientCache::hwnd.load()==nullptr&&ClientCache::packedSize.load()==0u,
            "PC-03 InvalidateClientSize clears cached window dimensions");
        g_platformModuleLookup=GetModuleHandleW;
        ResetPlatformWideScreenCache();
        g_state=0;p_orgCreateMatrixPerspectiveFov=nullptr;
    }
    check(!IsWindowVisible(window),"projection verification never displays or activates its first-party fixture window");
    DestroyWindow(window);window=nullptr;UnregisterClassW(wc.lpszClassName,wc.hInstance);
    return failures?1:0;
}

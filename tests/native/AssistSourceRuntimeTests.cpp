#include "../../dllloader/dllloader/AssistSourceRuntime.cpp"
#include <iostream>
#include <vector>

namespace Fixture {
bool utilityClaim=false,autoClaim=false,interfaceHidden=false;
bool rangeEnabled=false,rangeStaged=false;
int fail=-1;bool inGame=true,claim=false,reenter=false;unsigned visits=0;
std::array<bool,17> staged{};std::vector<int> undone;std::vector<std::string> calls,profiles;
WfeSourceWindow::Callbacks callbacks;void(*render)()=nullptr;void(*beforeRender)()=nullptr;
WfeSourceTooltips::Labels labels;WfeSourceBars::Palette palette{};
template<unsigned Index> void Undo(){staged[Index]=false;undone.push_back(Index);if constexpr(Index==14)callbacks={};if constexpr(Index==15)render=beforeRender=nullptr;}
template<unsigned Index> const char* Step(const WfeSettings* settings=nullptr){
    ++visits;if(settings)profiles.push_back(settings->Profile());
    if(fail==Index)return "Fixture stage failed";
    staged[Index]=true;WfeSource::Hooks::OnRollback(Undo<Index>);return nullptr;
}
void Record(const char* call){calls.emplace_back(call);}
void Reset(){WfeSourceRuntime::g_active=false;WfeSourceRuntime::g_thread=0;staged.fill(false);rangeEnabled=rangeStaged=false;undone.clear();visits=0;calls.clear();profiles.clear();callbacks={};render=beforeRender=nullptr;}
void UndoRange(){rangeEnabled=rangeStaged=false;undone.push_back(17);}
using Native=int(__cdecl*)(int);volatile unsigned nativeCalls=0;
__declspec(noinline) int NativeA(int value){++nativeCalls;return value+1;}__declspec(noinline) int NativeB(int value){++nativeCalls;return value+2;}
Native originalA=NativeA,originalB=NativeB;
int HookA(int value){return originalA(value)+10;}int HookB(int value){return originalB(value)+20;}
bool StageA(){if(WfeSource::Hooks::Begin()!=NO_ERROR)return false;if(DetourUpdateThread(GetCurrentThread())!=NO_ERROR||DetourAttach(reinterpret_cast<PVOID*>(&originalA),reinterpret_cast<PVOID>(HookA))!=NO_ERROR){WfeSource::Hooks::Abort();return false;}return WfeSource::Hooks::Commit()==NO_ERROR;}
bool StageB(){if(WfeSource::Hooks::Begin()!=NO_ERROR)return false;if(DetourUpdateThread(GetCurrentThread())!=NO_ERROR||DetourAttach(reinterpret_cast<PVOID*>(&originalB),reinterpret_cast<PVOID>(HookB))!=NO_ERROR){WfeSource::Hooks::Abort();return false;}return WfeSource::Hooks::Commit()==NO_ERROR;}
bool Detach(){if(DetourTransactionBegin()!=NO_ERROR)return false;DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&originalA),reinterpret_cast<PVOID>(HookA));DetourDetach(reinterpret_cast<PVOID*>(&originalB),reinterpret_cast<PVOID>(HookB));return DetourTransactionCommit()==NO_ERROR;}
}
namespace WfeSourceFrames {const char* Initialize(){return Fixture::Step<0>();}void Clear(){Fixture::Record("frames.clear");}}
namespace WfeSourcePatches {const char* Initialize(const WfeSettings& s){return Fixture::Step<1>(&s);}void RefreshRenderer(){Fixture::Record("patches.render");}}
namespace WfeSourceInput {const char* Initialize(const WfeSettings& s){return Fixture::Step<2>(&s);}void Entered(){Fixture::Record("input.enter");}void Leaving(){Fixture::Record("input.leave");}void Pulse(){Fixture::Record("input.pulse");}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){Fixture::Record("input.reserve");return Fixture::claim;}bool Message(HWND,UINT,WPARAM,LPARAM){Fixture::Record("input.message");return Fixture::claim;}}
namespace WfeSourceAutoCast {const char* Initialize(const WfeSettings& s){return Fixture::Step<3>(&s);}void Entered(){Fixture::Record("auto.enter");}void Leaving(){Fixture::Record("auto.leave");}void GameTick(){Fixture::Record("auto.game-tick");}void Pulse(){Fixture::Record("auto.pulse");}void ObserveMessage(HWND,UINT,WPARAM,LPARAM){}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){Fixture::Record("auto.reserve");return Fixture::autoClaim;}bool Message(HWND,UINT,WPARAM,LPARAM){Fixture::Record("auto.message");return Fixture::autoClaim;}}
namespace WfeSourceCooldowns {const char* Initialize(const WfeSettings& s){return Fixture::Step<4>(&s);}void Leaving(){Fixture::Record("cooldown.leave");}void Pulse(){Fixture::Record("cooldown.pulse");}}
namespace WfeSourceBuffs {const char* Initialize(const WfeSettings& s){return Fixture::Step<5>(&s);}void Leaving(){Fixture::Record("buff.leave");}void Pulse(){Fixture::Record("buff.pulse");}}
namespace WfeSourceHealthText {const char* Initialize(const WfeSettings& s){return Fixture::Step<6>(&s);}}
namespace WfeSourceBars {Palette DefaultPalette(){return {};}const char* Initialize(const WfeSettings& s,const Palette& p){Fixture::palette=p;return Fixture::Step<7>(&s);}void Leaving(){Fixture::Record("bars.leave");}void Pulse(){Fixture::Record("bars.pulse");}}
namespace WfeSourceDamage {const char* Initialize(const WfeSettings& s){return Fixture::Step<8>(&s);}void Leaving(){Fixture::Record("damage.leave");}}
namespace WfeSourceTooltips {Labels DefaultLabels(){return {};}const char* Initialize(const WfeSettings& s,const Labels& l){Fixture::labels=l;return Fixture::Step<9>(&s);}}
namespace WfeSourceGraphics {const char* Initialize(const WfeSettings& s){return Fixture::Step<10>(&s);}bool Message(uint32_t message,intptr_t){if(message!=WM_COPYDATA)return false;Fixture::Record("graphics.request");return true;}void Entered(){Fixture::Record("graphics.enter");}void Leaving(){Fixture::Record("graphics.leave");}void Pulse(){Fixture::Record("graphics.pulse");if(Fixture::reenter&&Fixture::render)Fixture::render();}}
namespace WfeSourceCamera {const char* Initialize(const WfeSettings& s){return Fixture::Step<12>(&s);}void Entered(){Fixture::Record("camera.enter");}void Leaving(){Fixture::Record("camera.leave");}void Pulse(){Fixture::Record("camera.pulse");}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){Fixture::Record("camera.reserve");return false;}bool Message(HWND,UINT,WPARAM,LPARAM){Fixture::Record("camera.message");return false;}}
namespace WfeSourceUtilities {const char* Initialize(const WfeSettings& s){return Fixture::Step<11>(&s);}void Entered(){Fixture::Record("utility.enter");}void Leaving(){Fixture::Record("utility.leave");}void Pulse(){Fixture::Record("utility.pulse");}bool OwnsPress(HWND,UINT,WPARAM,LPARAM){return false;}bool ReservesMessage(HWND,UINT,WPARAM,LPARAM){Fixture::Record("utility.reserve");return Fixture::utilityClaim;}bool Message(HWND,UINT,WPARAM,LPARAM){Fixture::Record("utility.message");return Fixture::utilityClaim;}}
namespace WfeSourceFastMenu {const char* Initialize(){return Fixture::Step<13>();}}
namespace WfeSourceWindow {const char* Initialize(const WfeSettings& s,const Callbacks& c){const auto error=Fixture::Step<14>(&s);if(!error)Fixture::callbacks=c;return error;}bool InGame(){return Fixture::inGame;}}
namespace WfeSourceInterface {const char* Initialize(const WfeSettings& s){return Fixture::Step<16>(&s);}bool Hidden(){return Fixture::interfaceHidden;}void Entered(){Fixture::Record("interface.enter");}void Leaving(){Fixture::Record("interface.leave");}void Pulse(){Fixture::Record("interface.pulse");}}
namespace WfeSourceCursor {void Pulse(){Fixture::Record("cursor.prepare");}}
namespace WfeSourceRender {const char* Initialize(void(*pulse)(),void(*before)()){const auto error=Fixture::Step<15>();if(!error){Fixture::render=pulse;Fixture::beforeRender=before;}return error;}}

int main(){
    using namespace Fixture;using namespace WfeSource::Hooks;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    {Batch batch;check(batch.Start()==NO_ERROR,"whole-runtime native hook transaction starts");check(StageA()&&NativeA(1)==2,"a component commit stages its hook without exposing it");check(StageB()&&NativeB(1)==3,"a second component shares the pending native transaction");check(batch.Finish()==NO_ERROR&&NativeA(1)==12&&NativeB(1)==23,"all staged hooks become active through one native commit");}
    check(Detach()&&NativeA(1)==2&&NativeB(1)==3,"first-party batch fixtures detach cleanly");
    {Batch batch;check(batch.Start()==NO_ERROR&&StageA(),"a cancellable batch can stage a native hook");OnRollback(Undo<0>);OnRollback(Undo<1>);batch.Cancel();check(NativeA(1)==2&&undone==std::vector<int>{1,0}&&!state.active,"abort leaves native instructions unchanged and restores component state in reverse order");}
    undone.clear();{Batch batch;batch.Start();StageA();OnRollback(Undo<2>);}check(NativeA(1)==2&&undone==std::vector<int>{2},"early returns invoke transaction abort and rollback automatically");
    {Batch batch;batch.Start();StageA();check(Begin()==NO_ERROR&&Abort()==NO_ERROR&&batch.Finish()!=NO_ERROR&&NativeA(1)==2,"a failed component prevents the earlier component hook from activating");}
    {Batch batch;batch.Start();Batch nested;check(nested.Start()!=NO_ERROR&&state.active,"nested whole-runtime batches cannot replace an existing native transaction");batch.Cancel();}
    check(StageA()&&NativeA(1)==12,"standalone component installers retain immediate-commit behavior");
    if(DetourTransactionBegin()==NO_ERROR){DetourUpdateThread(GetCurrentThread());DetourDetach(reinterpret_cast<PVOID*>(&originalA),reinterpret_cast<PVOID>(HookA));check(DetourTransactionCommit()==NO_ERROR,"standalone hook fixture detaches cleanly");}
    Reset();WfeSettings settings;auto invalid=settings;invalid.AutoCastMouseDelayMs=0;check(WfeSourceRuntime::Initialize(invalid)!=nullptr&&visits==0&&!WfeSourceRuntime::Active(),"invalid settings cannot enter runtime staging");
    bool allRollback=true;
    for(int i=0;i<17;++i){Reset();fail=i;const auto error=WfeSourceRuntime::Initialize(settings);std::vector<int> expected;for(int j=i-1;j>=0;--j)expected.push_back(j);allRollback=allRollback&&error&&!WfeSourceRuntime::Active()&&!state.active&&std::none_of(staged.begin(),staged.end(),[](bool active){return active;})&&undone==expected&&visits==i+1&&calls.empty();}
    check(allRollback,"failure at every one of 17 stages rolls back all earlier state and never starts UI/timers");
    Reset();fail=-1;settings.FastMenu=false;check(!WfeSourceRuntime::Initialize(settings)&&WfeSourceRuntime::Active()&&!staged[13]&&visits==16,"a disabled fast-menu setting never installs its source hook");
    Reset();settings.FastMenu=true;WfeSourceTooltips::Labels language{{"DAMAGE","Custom"}};WfeSourceBars::Palette colors{};colors[0]=0xFF123456;
    check(!WfeSourceRuntime::Initialize(settings,language,colors)&&WfeSourceRuntime::Active()&&std::all_of(staged.begin(),staged.end(),[](bool active){return active;}),"all source modules become ready only after successful batch commit");
    check(labels==language&&palette==colors&&std::all_of(profiles.begin(),profiles.end(),[&](const auto& profile){return profile==settings.Profile();}),"all saved settings, language labels and player colors reach their source modules unchanged");
    check(calls.empty()&&callbacks.entered&&callbacks.leaving&&callbacks.pulse&&callbacks.message&&callbacks.gameTick&&render,"initialization starts no map UI or input before the native map lifecycle");
    check(WfeSourceRuntime::Status()==12&&calls.empty(),"owning-thread status reads active map state without running UI or input actions");
    interfaceHidden=true;check(WfeSourceRuntime::Status()==28&&interfaceHidden&&calls.empty(),"runtime status reports the actual temporary HUD flag without changing it");interfaceHidden=false;
    inGame=false;check(WfeSourceRuntime::Status()==4,"runtime status distinguishes active assistance in the lobby from a loaded map");inGame=true;
    WfeSourceRuntime::g_leaving=true;check(WfeSourceRuntime::Status()==32,"map teardown reports unknown busy status instead of reading destroyed UI");WfeSourceRuntime::g_leaving=false;
    WfeSourceRuntime::g_pulsing=true;check(WfeSourceRuntime::Status()==32,"reentrant rendering cannot expose a partial runtime status snapshot");WfeSourceRuntime::g_pulsing=false;
    WfeSourceRuntime::g_thread=GetCurrentThreadId()+1;check(WfeSourceRuntime::Status()==32,"foreign status queries cannot inspect game UI on the wrong thread");WfeSourceRuntime::g_thread=GetCurrentThreadId();
    calls.clear();beforeRender();check(calls==std::vector<std::string>{"cursor.prepare"},"the runtime routes cursor transforms before native rendering instead of post-render overlays");
    calls.clear();inGame=false;beforeRender();inGame=true;check(calls==std::vector<std::string>{"cursor.prepare"},"cursor preparation remains active in the original main-menu environment");
    calls.clear();WfeSourceRuntime::g_leaving=true;beforeRender();WfeSourceRuntime::g_leaving=false;check(calls.empty(),"map teardown prevents before-render cursor work during native destruction callbacks");
    const auto oldVisits=visits;check(!WfeSourceRuntime::Initialize(settings)&&visits==oldVisits,"repeated initialization does not install a second backend");
    callbacks.entered();check(calls==std::vector<std::string>{"interface.enter","input.enter","auto.enter","graphics.enter","utility.enter","camera.enter"},"map entry activates input and schedules graphics refresh");
    calls.clear();callbacks.pulse();check(calls==std::vector<std::string>{"utility.pulse","input.pulse","auto.pulse","camera.pulse"},"window messages only pulse input and cannot reset graphics or sleep for FPS limiting");
    calls.clear();callbacks.gameTick();check(calls==std::vector<std::string>{"auto.game-tick"},"native game events route unit auto-selection independently of input and rendering timers");
    calls.clear();render();check(calls==std::vector<std::string>{"patches.render","bars.pulse","cooldown.pulse","buff.pulse","interface.pulse","graphics.pulse"},"rendering updates source overlays before FPS limiting");
    calls.clear();interfaceHidden=true;render();interfaceHidden=false;
    check(calls==std::vector<std::string>{"patches.render","bars.pulse","interface.pulse","graphics.pulse"},"hidden interface suspends dependent HUD layout updates while keeping world bars and rendering active");
    calls.clear();inGame=false;render();check(calls==std::vector<std::string>{"patches.render","graphics.pulse"},"lobby rendering cannot touch map units, buffs or cooldown panels");inGame=true;
    calls.clear();reenter=true;render();reenter=false;check(std::count(calls.begin(),calls.end(),"graphics.pulse")==1,"nested rendering callbacks cannot recursively redraw or limit frames");
    calls.clear();claim=true;check(callbacks.message(nullptr,WM_KEYDOWN,VK_NUMPAD6,0)&&calls==std::vector<std::string>{"utility.message","auto.message","input.message"},"auto-cast observes cancellation before quick chat claims its configured key");claim=false;
    calls.clear();autoClaim=true;check(callbacks.message(nullptr,WM_KEYDOWN,'Q',0)&&calls==std::vector<std::string>{"utility.message","auto.message"},"owned command keys cannot also trigger quick chat");autoClaim=false;
    calls.clear();utilityClaim=true;check(callbacks.message(nullptr,WM_KEYDOWN,VK_F8,0)&&calls==std::vector<std::string>{"utility.message"},"utility keys claim input before commands and quick chat");utilityClaim=false;
    calls.clear();check(callbacks.message(nullptr,WM_COPYDATA,0,1)&&calls==std::vector<std::string>{"graphics.request"},"graphics refresh messages reach only the graphics queue and never input or rendering APIs");
    calls.clear();utilityClaim=true;check(WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls==std::vector<std::string>{"utility.reserve"},"runtime queue matching gives utility bindings the same priority as execution");utilityClaim=false;
    calls.clear();autoClaim=true;check(WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls==std::vector<std::string>{"utility.reserve","auto.reserve"},"runtime queue matching gives command bindings priority over quick chat and camera");autoClaim=false;
    calls.clear();claim=true;check(WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls==std::vector<std::string>{"utility.reserve","auto.reserve","input.reserve"},"runtime queue matching reaches quick chat without executing any message callback");claim=false;
    calls.clear();check(!WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls==std::vector<std::string>{"utility.reserve","auto.reserve","input.reserve","camera.reserve"},"unbound input queries all four modules without invoking observers or native actions");
    calls.clear();WfeSourceRuntime::g_reserving=true;check(!WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls.empty(),"recursive queue queries cannot enter module callbacks again");WfeSourceRuntime::g_reserving=false;
    calls.clear();WfeSourceRuntime::g_leaving=true;check(!WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls.empty(),"runtime teardown cannot reserve new input");WfeSourceRuntime::g_leaving=false;
    calls.clear();WfeSourceRuntime::g_thread=GetCurrentThreadId()+1;check(!WfeSourceRuntime::ReservesMessage(nullptr,WM_KEYDOWN,'1',0)&&calls.empty(),"foreign runtime threads cannot query source key ownership");WfeSourceRuntime::g_thread=GetCurrentThreadId();
    calls.clear();callbacks.leaving();check(calls==std::vector<std::string>{"camera.leave","utility.leave","input.leave","auto.leave","interface.leave","damage.leave","bars.leave","cooldown.leave","buff.leave","graphics.leave","frames.clear"},"map teardown cancels input first and destroys owned UI only after dependent features release it");
    Reset();settings.RangeAttackKey="F8";fail=17;
    check(WfeSourceRuntime::Initialize(settings)&&visits==18&&!rangeStaged&&!WfeSourceRuntime::Active()&&!state.active&&std::none_of(staged.begin(),staged.end(),[](bool active){return active;}),"optional range initializer failure rolls back every earlier runtime module before activation");
    Reset();fail=-1;check(!WfeSourceRuntime::Initialize(settings)&&rangeStaged&&visits==18,"configured range controls share the complete runtime startup transaction");
    callbacks.entered();check(calls.back()=="range.enter","map entry activates range controls after the input and interface components");
    calls.clear();utilityClaim=true;check(callbacks.message(nullptr,WM_KEYDOWN,VK_F8,0)&&calls==std::vector<std::string>{"range.message","utility.message"},"range cancellation observes input even when another source helper claims that message");utilityClaim=false;
    calls.clear();render();check(std::find(calls.begin(),calls.end(),"range.pulse")<std::find(calls.begin(),calls.end(),"graphics.pulse"),"range drawing runs on the game render path before graphics frame limiting");
    calls.clear();callbacks.leaving();check(calls.front()=="range.leave"&&calls.back()=="frames.clear","range images retire before other helpers release the current native UI");
    Reset();check(!WfeSourceRuntime::Active()&&!state.active&&WfeSourceRuntime::Status()==0,"runtime fixtures leave no native transaction or active backend");return failures?1:0;
}

namespace WfeSourceRanges {const char* Initialize(const WfeSettings& s){if(!s.RangesConfigured())return nullptr;++Fixture::visits;if(Fixture::fail==17)return "Fixture range failure";Fixture::rangeEnabled=Fixture::rangeStaged=true;WfeSource::Hooks::OnRollback(Fixture::UndoRange);return nullptr;}void Entered(){if(Fixture::rangeEnabled)Fixture::Record("range.enter");}void Leaving(){if(Fixture::rangeEnabled)Fixture::Record("range.leave");}void Pulse(){if(Fixture::rangeEnabled)Fixture::Record("range.pulse");}void ObserveMessage(UINT,WPARAM,LPARAM){if(Fixture::rangeEnabled)Fixture::Record("range.message");}}

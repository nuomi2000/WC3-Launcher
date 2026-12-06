#include "../../dllloader/dllloader/AssistSourceCamera.cpp"
#include <iostream>
#include <tuple>
#include <limits>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <new>
bool denyCameraAllocation=false;
void* operator new(size_t size){if(denyCameraAllocation)throw std::bad_alloc();if(auto p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](size_t size){return ::operator new(size);}
void operator delete(void* p) noexcept{std::free(p);}void operator delete[](void* p) noexcept{std::free(p);}
void operator delete(void* p,size_t) noexcept{std::free(p);}void operator delete[](void* p,size_t) noexcept{std::free(p);}
namespace WfeSourceWindow {bool CanInteract(){return false;}uintptr_t GameUi(){return 0;}HWND GameWindow(){return nullptr;}}
namespace Fixture {
using namespace WfeSourceCamera;using namespace WfeSource;
std::array<BYTE,0x500> ui{},camera{};std::array<BYTE,0x400> world{};std::array<BYTE,0x100> fog{};
template<class T> uintptr_t Ptr(T& value){return reinterpret_cast<uintptr_t>(&value);}
HWND window=reinterpret_cast<HWND>(0x1234);bool ready=true,leaveReset=false,leaveSet=false,reenter=false,replace=false;
DWORD thread=37;std::array<SHORT,256> keys{};unsigned resets=0,sets=0,natives=0,lastNative=99;
unsigned queryPoint=0,queryAction=0,validations=0;bool nativeValid=true,nestedRejected=false;Reload* inspecting=nullptr;
void Query(unsigned point){
 if(point!=queryPoint)return;const auto action=queryAction;queryAction=queryPoint=0;
 if(action==1)Leaving();else if(action==2)++thread;else if(action==3)window=reinterpret_cast<HWND>(0x5678);
 else if(action==4)Memory::Write(Ptr(ui)+0x254,uintptr_t{});else if(action==5)Memory::Write(Ptr(world)+0x334,uintptr_t{});
 else if(action==6)nativeValid=false;
 else if(action==7&&inspecting)nestedRejected=!inspecting->Current()&&inspecting->Prepare(g_settings)!=nullptr&&inspecting->Stage()!=nullptr&&!inspecting->Publish()&&!inspecting->Cancel();
}
const char* Validate(const WfeSource::GameImage&,const WfeSettings&){++validations;Query(4);return nativeValid?nullptr:"Fixture native ABI changed";}
float lastDuration=0;int lastFlag=0;uintptr_t lastCamera=0;
std::array<float,7> actualView{};
std::tuple<unsigned,float,float,int> lastSetCall{};
std::vector<std::tuple<unsigned,float,int>> fields;std::vector<uint32_t> slots;
bool Ready(){return ready;}uintptr_t Ui(){Query(2);return Ptr(ui);}HWND Window(){Query(1);return window;}DWORD WINAPI Thread(){Query(3);return thread;}SHORT WINAPI Key(int key){return key>=0&&key<256?keys[key]:0;}
void __fastcall Reset(uintptr_t self,uintptr_t,float duration,int flag){++resets;lastCamera=self;lastDuration=duration;lastFlag=flag;if(reenter)Message(window,WM_KEYDOWN,VK_F8,0);if(leaveReset)Leaving();}
void __fastcall Set(uintptr_t self,uintptr_t,unsigned field,float value,float duration,int degrees){++sets;lastCamera=self;lastSetCall={field,value,duration,degrees};if(field<actualView.size())actualView[field]=value;if(duration==0)fields.emplace_back(field,value,degrees);if(leaveSet)Leaving();if(replace)Memory::Write(Ptr(ui)+0x254,uintptr_t{});}
template<unsigned Index,typename... Args> __declspec(noinline) void __cdecl Native(Args... args){++natives;lastNative=Index;slots={args...};}
const std::array<PVOID,14> targets{
 reinterpret_cast<PVOID>(Native<0,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<1,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<2,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<3,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<4,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<5,uint32_t,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<6,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<7,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<8,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<9,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<10,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<11,uint32_t,uint32_t,uint32_t>),reinterpret_cast<PVOID>(Native<12,uint32_t>),reinterpret_cast<PVOID>(Native<13,uint32_t,uint32_t,uint32_t,uint32_t>)};
constexpr std::array<unsigned,14> argc{2,2,2,3,3,4,3,3,3,2,3,3,1,4};
void Call(PVOID fn,unsigned count){constexpr uint32_t a=0xAABBCCDD,b=0x12345678,c=0x87654321,d=0xDEADBEEF;
 if(count==1)reinterpret_cast<void(__cdecl*)(uint32_t)>(fn)(a);
 else if(count==2)reinterpret_cast<void(__cdecl*)(uint32_t,uint32_t)>(fn)(a,b);
 else if(count==3)reinterpret_cast<void(__cdecl*)(uint32_t,uint32_t,uint32_t)>(fn)(a,b,c);
 else reinterpret_cast<void(__cdecl*)(uint32_t,uint32_t,uint32_t,uint32_t)>(fn)(a,b,c,d);
}
void Setup(){
 Clear();ui.fill(0);camera.fill(0);world.fill(0);fog.fill(0);keys.fill(0);ready=true;thread=37;window=reinterpret_cast<HWND>(0x1234);leaveReset=leaveSet=reenter=replace=false;resets=sets=natives=0;fields.clear();slots.clear();queryPoint=queryAction=validations=0;nativeValid=true;nestedRejected=false;inspecting=nullptr;
 g_initialized=true;g_reloadOwner=GetCurrentThreadId();g_thread=37;g_host={Ready,Ui,Window,Key,Thread,Validate};g_settings=WfeSettings{};g_settings.CameraModifiable=true;
 g_settings.CameraDistanceKey="Ctrl";g_settings.CameraHeightKey="Alt";g_settings.CameraInclineKey="Shift";g_settings.CameraRotationKey="Space";g_settings.CameraOverrideKey="F8";g_settings.CameraRestoreKey="F9";
 g_reset=reinterpret_cast<WfeSourceCamera::Reset>(Fixture::Reset);g_set=reinterpret_cast<WfeSourceCamera::Set>(Fixture::Set);g_natives=targets;
 Memory::Write(Ptr(ui)+0x254,Ptr(camera));Memory::Write(Ptr(camera),uintptr_t{0x1111});Memory::Write(Ptr(ui)+0x3BC,Ptr(world));Memory::Write(Ptr(world)+0x334,Ptr(fog));Memory::Write(Ptr(fog),uintptr_t{0x2222});Memory::Write(Ptr(fog)+0xBC,7777.0f);Memory::Write(Ptr(fog)+0xAD,BYTE{0x11});
 Entered();
}
bool Down(unsigned key,LPARAM flags=0){return Message(window,WM_KEYDOWN,key,flags);}bool Up(unsigned key){return Message(window,WM_KEYUP,key,0);}
}
template<class Check>void ReloadChecks(Check check){
 using namespace Fixture;using namespace WfeSourceCamera;using namespace WfeSource;
 const auto live=[](){Setup();g_installed=g_nativeInstalled=true;};
 const auto publish=[](Reload& reload){Hooks::Batch batch;return batch.Start()==NO_ERROR&&!reload.Stage()&&batch.Finish()==NO_ERROR&&reload.Publish();};
 live();g_values={2700,100,310,110};auto wanted=g_settings;wanted.CameraFarZ=25000;wanted.CameraFogZ=26000;wanted.CameraDistanceStep=75;wanted.CameraDefaultDistance=3200;
 const auto previousFog=g_fog;const auto previousSets=sets,previousResets=resets;const auto previousEpoch=g_epoch;
 {Reload candidate;check(!candidate.Prepare(wanted)&&candidate.Current()&&sets==previousSets&&resets==previousResets&&g_epoch==previousEpoch&&g_fog.written==previousFog.written,"reload preparation and inspection preserve camera values fog writes native calls and generation");
  wanted.CameraFarZ=99000;check(publish(candidate)&&g_settings.CameraFarZ==25000&&g_values==std::array<float,4>{2700,100,310,110}&&sets==previousSets&&g_refreshPending,"reload owns its full candidate and defers all native effects until the runtime pulse");}
 actualView[0]=4700;actualView[2]=320;actualView[5]=180;actualView[6]=250;const auto externalView=actualView;
 fields.clear();Pulse();check(fields.size()==1&&fields[0]==std::make_tuple(1u,25000.0f,0)&&g_values[0]==2700&&Memory::Value<float>(Ptr(fog)+0xBC)==26000,"post-publication pulse changes only clipping while preserving this map's current manual view");
 check(actualView[0]==externalView[0]&&actualView[2]==externalView[2]&&actualView[5]==externalView[5]&&actualView[6]==externalView[6],"reload clipping refresh preserves actual camera fields changed by the game or map outside source adjustment keys");
 Down(VK_F9);Up(VK_F9);check(g_values[0]==3200,"manual restore after reload uses the newly saved initial camera values");
 keys[VK_CONTROL]=SHORT(0x8000);Down(VK_ADD);check(g_claimed[VK_ADD]==2,"live old camera step claims its held adjustment key");
 {auto disabled=g_settings;disabled.CameraModifiable=false;disabled.CameraOverrideKey=disabled.CameraRestoreKey="";Reload candidate;check(!candidate.Prepare(disabled)&&publish(candidate)&&g_claimed[VK_ADD]==1&&!g_active&&g_fog.owned,"disabling camera retires held step repetition while postponing owned fog restoration");}
 const auto retiredView=g_values;check(ReservesMessage(window,WM_KEYDOWN,VK_ADD,LPARAM{1}<<30)&&Down(VK_ADD,LPARAM{1}<<30)&&g_values==retiredView,"retired held camera keys remain reserved without applying new or old step repeats");
 Pulse();check(!g_fog.owned&&Memory::Value<float>(Ptr(fog)+0xBC)==7777&&g_values==retiredView,"disabled pulse restores only owned fog without resetting the player's camera");check(Up(VK_ADD)&&!g_claimed[VK_ADD]&&!Down(VK_ADD),"physical release ends retired camera ownership even after all controls are disabled");
 live();g_settings.CameraOverrideKey="RButton";Message(window,WM_RBUTTONDOWN,0,0);
 {auto disabled=g_settings;disabled.CameraModifiable=false;disabled.CameraOverrideKey=disabled.CameraRestoreKey="";Reload candidate;check(!candidate.Prepare(disabled)&&publish(candidate)&&!g_override&&OwnsMouse(VK_RBUTTON),"disabled reload cancels override but retains an owned mouse press until its release");}
 check(Message(window,WM_RBUTTONUP,0,0)&&!OwnsMouse(VK_RBUTTON),"camera-owned mouse release remains handled after reload disables every binding");Pulse();
 live();Memory::Write(Ptr(fog)+0xBC,9999.0f);{auto target=g_settings;target.CameraFogZ=30000;Reload candidate;check(!candidate.Prepare(target)&&publish(candidate),"reload accepts settings without overwriting a competing fog edit during preparation");}Pulse();Leaving();check(Memory::Value<float>(Ptr(fog)+0xBC)==9999,"a competing fog writer retains its value through reload refresh and map exit");
 live();{Reload candidate;auto invalid=g_settings;invalid.CameraFarZ=1;check(candidate.Prepare(invalid)!=nullptr&&g_settings.CameraFarZ==5000&&!g_pendingHooks.token,"invalid reload settings leave the previous camera fully active");}
 live();{Reload candidate;auto target=g_settings;target.CameraOverrideKey="Ctrl+Alt+Shift+F12";const char* error=nullptr;denyCameraAllocation=true;try{error=candidate.Prepare(target);}catch(...){error=nullptr;}denyCameraAllocation=false;
  check(error&&!candidate.Current()&&g_settings.CameraOverrideKey=="F8"&&!g_pendingHooks.token,"allocation failure during preparation retains old camera options and hook ownership");}
 for(unsigned point=1;point<=4;++point)for(unsigned action=1;action<=6;++action){
  live();auto target=g_settings;target.CameraFarZ=25000;Reload candidate;queryPoint=point;queryAction=action;
  const auto error=candidate.Prepare(target);const bool capturedWindow=!error&&action==3&&(point==1||point==4)&&candidate.Current();
  const auto name="preparation rejects stale state or coherently captures an early window change: point "+std::to_string(point)+" action "+std::to_string(action);
  check((error||capturedWindow)&&g_settings.CameraFarZ==5000&&!g_pendingHooks.token,name.c_str());
 }
 for(unsigned point=1;point<=4;++point)for(unsigned action=1;action<=6;++action){
  live();auto target=g_settings;target.CameraFarZ=25000;Reload candidate;const bool prepared=!candidate.Prepare(target);queryPoint=point;queryAction=action;
  const auto name="inspection rejects stale state without partial publication: point "+std::to_string(point)+" action "+std::to_string(action);
  check(prepared&&!candidate.Current()&&!candidate.Publish()&&g_settings.CameraFarZ==5000,name.c_str());
 }
 for(unsigned point=1;point<=4;++point){live();Reload candidate;inspecting=&candidate;queryPoint=point;queryAction=7;check(!candidate.Prepare(g_settings)&&nestedRejected&&candidate.Current(),"query callbacks cannot recursively prepare inspect stage publish or cancel the same camera candidate");}
 live();{Reload candidate;check(!candidate.Prepare(g_settings),"foreign-thread test prepares on the actual owning game thread");const auto beforeValidation=validations;std::atomic<bool> rejected{true};
  std::thread foreign([&]{for(unsigned i=0;i<20000;++i)if(candidate.Current()||candidate.Prepare(g_settings)==nullptr||candidate.Stage()==nullptr||candidate.Publish()||candidate.Cancel())rejected=false;});foreign.join();
  check(rejected&&validations==beforeValidation&&candidate.Current(),"20000 foreign-thread inspections never query the host or mutate candidate flags");}
 live();{Reload candidate;check(!candidate.Prepare(g_settings)&&candidate.Stage()!=nullptr&&!candidate.Publish(),"reload cannot stage outside the shared native transaction or publish before commit");Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!candidate.Stage()&&!candidate.Publish(),"staged native hooks remain unpublished while the runtime transaction is still open");check(candidate.Cancel()&&batch.Finish()!=NO_ERROR&&!g_pendingHooks.token&&g_settings.CameraFarZ==5000,"cancelling a staged candidate aborts its shared transaction without dangling plan callbacks");}
 live();{Reload candidate;auto target=g_settings;target.CameraFarZ=25000;check(!candidate.Prepare(target),"commit-failure candidate prepares without modifying previous options");Hooks::Batch batch;bool staged=batch.Start()==NO_ERROR&&!candidate.Stage();Hooks::state.failed=true;check(staged&&batch.Finish()!=NO_ERROR&&!candidate.Publish()&&!g_pendingHooks.token&&g_settings.CameraFarZ==5000,"failed native commit rolls back camera bindings before any settings are published");}
 live();{Reload candidate;auto target=g_settings;target.CameraFarZ=25000;check(!candidate.Prepare(target),"post-commit cancellation candidate prepares");Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!candidate.Stage()&&batch.Finish()==NO_ERROR&&candidate.Cancel()&&g_settings.CameraFarZ==5000&&!g_pendingHooks.token,"cancel after native commit retains old settings and releases the candidate's native bookkeeping");}
 {Hooks::Batch batch;check(batch.Start()==NO_ERROR,"shared hook transaction starts on its actual creator thread");std::atomic<bool> rejected{true};std::thread other([&]{for(unsigned i=0;i<20000;++i){if(batch.Start()==NO_ERROR||batch.Finish()==NO_ERROR)rejected=false;batch.Cancel();}});other.join();check(rejected&&Hooks::state.active&&batch.Finish()==NO_ERROR,"20000 foreign-thread attempts cannot commit cancel or strand the owner's native transaction");}
 live();{auto target=g_settings;target.CameraFarZ=24000;Reload candidate;check(!candidate.Prepare(target)&&publish(candidate),"deferred refresh cancellation prepares without native effects");const auto before=sets;leaveSet=true;Pulse();check(sets==before+1&&!g_inMap&&!g_active&&!g_refreshPending,"map exit inside deferred native refresh stops all subsequent setters and pending work");}
 live();{auto target=g_settings;target.CameraDefaultDistance=3200;Reload candidate;check(!candidate.Prepare(target)&&publish(candidate),"camera replacement fixture publishes saved initial values without resetting the existing view");std::array<BYTE,0x500> replacement{};Memory::Write(Ptr(replacement),uintptr_t{0x3333});Memory::Write(Ptr(ui)+0x254,Ptr(replacement));fields.clear();const auto before=resets;Pulse();check(resets==before+1&&fields.size()==5&&g_values[0]==3200,"a replaced camera captures and applies saved defaults once without duplicating the deferred refresh");Leaving();}
 {Setup();Leaving();g_installed=g_nativeInstalled=true;g_settings.CameraModifiable=false;g_settings.CameraOverrideKey="";g_settings.CameraRestoreKey="";g_settings.CameraDefaultDistance=1650;Entered();g_values={0,0,0,0};
  auto enableMidMap=g_settings;enableMidMap.CameraModifiable=true;enableMidMap.CameraDefaultDistance=2950;
  Reload candidate;fields.clear();
  check(!candidate.Prepare(enableMidMap)&&publish(candidate)&&fields.empty(),"mid-map CameraModifiable false->true defers camera capture until Pulse");
  Pulse();
  check(g_values[0]==2950.0f&&fields.size()==5,"mid-map CameraModifiable false->true captures and applies saved defaults on the first Pulse");
  Leaving();}
 live();bool cycles=true;for(unsigned i=0;i<128;++i){auto target=g_settings;target.CameraFarZ=25000+i;Reload candidate;cycles=cycles&&!candidate.Prepare(target);Hooks::Batch batch;cycles=cycles&&batch.Start()==NO_ERROR&&!candidate.Stage()&&batch.Finish()==NO_ERROR;bool ok=false;try{denyCameraAllocation=true;ok=candidate.Current()&&candidate.Publish();}catch(...){ok=false;}denyCameraAllocation=false;cycles=cycles&&ok&&g_settings.CameraFarZ==25000+i;Pulse();}check(cycles,"128 camera reloads publish without allocation and apply only after the runtime pulse");Leaving();
 // Original Game is read-only. Detours edits a private image copy, and no
 // copied game instruction or trampoline is ever called by these hook checks.
 Clear();g_host={};HMODULE game=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);const auto source=LoadedGame();
 auto copy=static_cast<BYTE*>(VirtualAlloc(nullptr,source.size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
 check(game&&source.base&&copy,"native reload checks allocate an independent non-executed Game image");
 if(game&&source.base&&copy){
  std::memcpy(copy,reinterpret_cast<const void*>(source.base),source.size);
  const GameImage image{reinterpret_cast<uintptr_t>(copy),source.size};
  const auto reset=[&](unsigned mode){Clear();g_host={};g_image=image;g_initialized=true;g_reloadOwner=GetCurrentThreadId();g_thread=GetCurrentThreadId();g_settings={};g_settings.CameraModifiable=mode>=2;g_settings.CameraRestoreKey=mode>=1?"F9":"";g_settings.CameraOverrideKey=mode>=3?"F8":"";
   if(mode){g_reset=reinterpret_cast<WfeSourceCamera::Reset>(image.Address(0x341350));g_set=reinterpret_cast<WfeSourceCamera::Set>(image.Address(0x345760));}
   if(mode>=3)for(size_t i=0;i<14;++i)g_natives[i]=reinterpret_cast<PVOID>(image.Address(kNativeRvas[i]));
   if(mode>=2){const bool installed=Install(mode>=3);g_installed=installed;g_nativeInstalled=installed&&mode>=3;return installed;}return true;};
  const auto detach=[&](){bool ok=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR;if(ok&&g_installed)ok=DetourDetach(reinterpret_cast<PVOID*>(&g_reset),reinterpret_cast<PVOID>(ResetHook))==NO_ERROR;for(size_t i=0;ok&&g_nativeInstalled&&i<14;++i)ok=DetourDetach(&g_natives[i],kHooks[i])==NO_ERROR;if(!ok){DetourTransactionAbort();return false;}return DetourTransactionCommit()==NO_ERROR;};
  WfeSettings enabled;enabled.CameraModifiable=true;enabled.CameraOverrideKey="F8";enabled.CameraRestoreKey="F9";
  for(unsigned mode=0;mode<4;++mode){
   const bool initialized=reset(mode);std::vector<BYTE> before(copy,copy+source.size);Reload candidate;
   check(initialized&&!candidate.Prepare(enabled)&&candidate.Current(),"native preparation recognizes disabled restore-only reset-only and full existing hook states");Hooks::Batch batch;
   check(batch.Start()==NO_ERROR&&!candidate.Stage()&&candidate.Current()&&std::memcmp(copy,before.data(),source.size)==0,"staging missing native hooks leaves all original code bytes untouched until commit");
   check(batch.Finish()==NO_ERROR&&candidate.Current()&&g_installed&&g_nativeInstalled&&g_settings.CameraModifiable==(mode>=2),"native commit establishes only missing hooks while previous settings remain in effect");
   check(candidate.Cancel()&&g_installed==(mode>=2)&&g_nativeInstalled==(mode>=3)&&std::memcmp(copy,before.data(),source.size)==0,"post-commit cancellation restores exactly the newly added hooks and retains existing ones");
   check(detach()&&std::memcmp(copy,reinterpret_cast<void*>(source.base),source.size)==0,"hook fixture teardown restores every private image byte without touching the original module");
  }
  check(reset(0),"read-only ABI corruption checks start from the disabled camera state");
  {Hooks::Batch batch;check(batch.Start()==NO_ERROR,"actual missing-hook destruction fixture starts its shared transaction");{Reload candidate;check(!candidate.Prepare(enabled)&&!candidate.Stage(),"destroyed candidate stages real missing hooks without retaining a plan pointer in rollback callbacks");}check(batch.Finish()!=NO_ERROR&&!g_pendingHooks.token&&!g_installed&&!g_nativeInstalled&&!g_reset&&!g_set&&std::memcmp(copy,reinterpret_cast<void*>(source.base),source.size)==0,"candidate destruction aborts pending real hooks and restores all prior bindings");}
  {Reload candidate;check(!candidate.Prepare(enabled),"implicit post-commit rollback prepares real missing hooks");Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!candidate.Stage()&&batch.Finish()==NO_ERROR,"implicit post-commit rollback commits its temporary native hooks");}check(!g_pendingHooks.token&&!g_installed&&!g_nativeInstalled&&std::memcmp(copy,reinterpret_cast<void*>(source.base),source.size)==0,"unpublished committed candidate destruction removes only its temporary hooks");
  {Reload candidate;auto restoreOnly=enabled;restoreOnly.CameraModifiable=false;restoreOnly.CameraOverrideKey="";check(!candidate.Prepare(restoreOnly)&&publish(candidate)&&!g_installed&&!g_nativeInstalled&&g_reset&&g_set&&std::memcmp(copy,reinterpret_cast<void*>(source.base),source.size)==0,"enabling only manual restore binds the validated native API without installing unused hooks");}check(reset(0),"restore-only publication leaves a clean disabled fixture for subsequent checks");
  BYTE changedReset=0;
  {Reload candidate;check(!candidate.Prepare(enabled),"abandoned candidate cleanup prepares real missing hooks");Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!candidate.Stage()&&batch.Finish()==NO_ERROR,"abandoned candidate cleanup commits temporary hooks");changedReset=copy[0x341350];copy[0x341350]^=0xFF;}
  check(g_pendingHooks.token&&g_pendingHooks.abandoned&&!g_settings.CameraModifiable,"unremovable committed candidate retains independent cleanup state and old settings after destruction");
  {Reload candidate;check(candidate.Prepare(enabled)!=nullptr&&g_pendingHooks.abandoned,"new reload rejects unresolved competing code without overwriting it");}copy[0x341350]=changedReset;
  {Reload candidate;check(!candidate.Prepare(enabled)&&!g_pendingHooks.token&&!g_installed&&!g_nativeInstalled&&std::memcmp(copy,reinterpret_cast<void*>(source.base),source.size)==0,"a later reload cleans an abandoned temporary hook set after native ownership is restored");}
  for(DWORD rva:std::vector<DWORD>{0x345760,0x341350,kNativeRvas[0],kNativeRvas[1],kNativeRvas[2],kNativeRvas[3],kNativeRvas[4],kNativeRvas[5],kNativeRvas[6],kNativeRvas[7],kNativeRvas[8],kNativeRvas[9],kNativeRvas[10],kNativeRvas[11],kNativeRvas[12],kNativeRvas[13]}){
   BYTE saved=copy[rva];copy[rva]^=0xFF;Reload candidate;check(candidate.Prepare(enabled)!=nullptr&&!g_installed&&!g_nativeInstalled&&!g_pendingHooks.token,"each of 16 damaged native entries is rejected before staging any hook");copy[rva]=saved;
  }
  {Reload candidate;check(!candidate.Prepare(enabled),"real owned-trampoline checks prepare all missing camera hooks");Hooks::Batch batch;check(batch.Start()==NO_ERROR&&!candidate.Stage()&&batch.Finish()==NO_ERROR&&candidate.Current(),"owned signatures recognize all 15 real Detours trampolines and their original continuation addresses");
   const auto rawReset=image.Address(0x341350);BYTE saved=*reinterpret_cast<BYTE*>(rawReset);*reinterpret_cast<BYTE*>(rawReset)^=0xFF;
   check(!candidate.Current()&&!candidate.Cancel()&&g_pendingHooks.token,"competing edits to an owned hook are rejected without overwriting the competing code");*reinterpret_cast<BYTE*>(rawReset)=saved;
   for(size_t i=0;i<14;++i){auto trampoline=static_cast<BYTE*>(g_natives[i]);BYTE byte=*trampoline;DWORD protection=0,ignored=0;const bool writable=VirtualProtect(trampoline,1,PAGE_EXECUTE_READWRITE,&protection)!=FALSE;
    if(writable)*trampoline^=0xFF;check(writable&&!candidate.Current(),"each damaged owned native trampoline is rejected during final validation");if(writable){*trampoline=byte;VirtualProtect(trampoline,1,protection,&ignored);FlushInstructionCache(GetCurrentProcess(),trampoline,1);}}
   bool allocationFree=false;try{denyCameraAllocation=true;allocationFree=candidate.Current()&&candidate.Publish();}catch(...){allocationFree=false;}denyCameraAllocation=false;
   check(allocationFree&&g_installed&&g_nativeInstalled&&!g_pendingHooks.token,"actual native ownership validation and publication require no heap allocation");
   check(detach()&&std::memcmp(copy,reinterpret_cast<void*>(source.base),source.size)==0,"published camera hook fixture releases all private code changes");
  }
  Clear();VirtualFree(copy,0,MEM_RELEASE);
 }else if(copy)VirtualFree(copy,0,MEM_RELEASE);
 if(game)FreeLibrary(game);Clear();g_host={};
}
int main(){using namespace Fixture;using namespace WfeSourceCamera;using namespace WfeSource;int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
 Setup();g_override=true;g_values={2700,100,310,110};fields.clear();
 check(AdjustDistance(100)&&g_values[0]==2800&&actualView[0]==2800&&lastSetCall==std::make_tuple(0u,2800.0f,.5f,1),"map-reveal distance uses the shared setter even while native camera calls are blocked");
 const auto viewAfterShared=g_values;const auto sharedSets=sets;
 check(!AdjustDistance(std::numeric_limits<float>::infinity())&&g_values==viewAfterShared&&sets==sharedSets,"non-finite shared distance cannot change camera state");
 const auto retainedView=g_values;g_applying=true;
 check(AdjustDistance(100)&&g_values==retainedView&&sets==sharedSets,"shared camera reentry is consumed without escaping into blocked native fallback");g_applying=false;
 bool foreignAdjusted=true;std::thread sharedForeign([&]{foreignAdjusted=AdjustDistance(100);});sharedForeign.join();
 check(!foreignAdjusted&&g_values==retainedView&&sets==sharedSets,"foreign threads cannot alter shared camera distance");
 check(AdjustDistance(100000)&&g_values[0]==g_settings.CameraDistanceMax,"shared distance obeys the same upper limit as WFE adjustment keys");
 check(AdjustDistance(-100000)&&g_values[0]==g_settings.CameraDistanceMin,"shared distance obeys the same lower limit as WFE adjustment keys");
 const auto finalSharedSets=sets;
 Leaving();check(!AdjustDistance(100)&&sets==finalSharedSets,"inactive shared camera preserves the caller's legacy fallback");Clear();
 check(Initialize(WfeSettings{})!=nullptr&&!g_initialized,"camera rejects missing Game.dll before installing any hook");
 const auto original=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
 check(original&&Signatures(LoadedGame()),"camera reset field setter and all 14 native signatures match original 1.27a without execution");
 if(original){check(!Initialize(WfeSettings{})&&g_initialized&&!g_installed&&!g_reset&&!g_set&&std::all_of(g_natives.begin(),g_natives.end(),[](auto fn){return fn==nullptr;}),"disabled camera initializes without installing hooks or retaining unused native bindings");Clear();FreeLibrary(original);}
 Setup();check(g_settings.Valid()&&resets==1&&sets==5&&fields[0]==std::make_tuple(5u,90.0f,1)&&fields[1]==std::make_tuple(0u,1650.0f,1)&&fields[2]==std::make_tuple(2u,304.0f,1)&&fields[3]==std::make_tuple(1u,5000.0f,0)&&fields[4]==std::make_tuple(6u,0.0f,1),"camera entry applies original field order units and default values through native APIs");
 check(Memory::Value<float>(Ptr(fog)+0xBC)==20000&&Memory::Value<BYTE>(Ptr(fog)+0xAD)==0x19,"FogZ reaches the original world node and marks only its native dirty bit");
 keys[VK_CONTROL]=0x8000;Down(VK_ADD);Up(VK_ADD);check(g_values[0]==1700,"held distance key plus native add key uses saved distance step");
 Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0);check(g_values[0]==1650,"positive wheel motion decreases distance with the original WFE direction");Message(window,WM_MOUSEWHEEL,MAKEWPARAM(0,-120),0);check(g_values[0]==1700,"negative wheel motion increases distance");
 keys.fill(0);keys[VK_MENU]=0x8000;Down(VK_SUBTRACT);Up(VK_SUBTRACT);check(g_values[1]==-50,"held height key uses an independent signed height step");
 keys.fill(0);keys[VK_SHIFT]=0x8000;Down(VK_ADD);Up(VK_ADD);check(g_values[2]==314,"held incline key uses the saved angular step");
 keys.fill(0);keys[VK_SPACE]=0x8000;g_values[3]=355;Down(VK_ADD);Up(VK_ADD);check(g_values[3]==5,"rotation wraps at 360 degrees");Down(VK_SUBTRACT);Up(VK_SUBTRACT);check(g_values[3]==355,"negative rotation wraps without negative native angles");
 keys.fill(0);auto before=sets;check(!Down(VK_ADD)&&sets==before,"an unheld configured incline modifier leaves ordinary plus input untouched");g_settings.CameraInclineKey="";Down(VK_ADD);Up(VK_ADD);check(g_values[2]==324,"blank incline key retains original direct adjustment behavior");
 keys[VK_CONTROL]=0x8000;g_values[0]=7990;Down(VK_ADD);Up(VK_ADD);check(g_values[0]==8000,"distance adjustments respect the original configurable maximum");g_values[0]=260;Down(VK_SUBTRACT);Up(VK_SUBTRACT);check(g_values[0]==250,"distance adjustments respect the original configurable minimum");
 keys.fill(0);keys[VK_MENU]=0x8000;g_values[1]=1990;Down(VK_ADD);Up(VK_ADD);check(g_values[1]==2000,"height respects its independent maximum");g_values[1]=-140;Down(VK_SUBTRACT);Up(VK_SUBTRACT);check(g_values[1]==-150,"height respects its independent minimum");
 Setup();before=sets;ready=false;check(!Down(VK_ADD)&&!Down(VK_F8)&&sets==before&&!g_override,"chatting or an inactive game blocks camera changes and override activation");ready=true;
 check(!Message(reinterpret_cast<HWND>(0x5678),WM_KEYDOWN,VK_F8,0)&&!g_override,"foreign windows cannot activate camera controls");keys[VK_LWIN]=0x8000;check(!Down(VK_F8),"Windows shortcuts never activate camera controls");keys.fill(0);
 Down(VK_F8);check(g_override,"override hotkey enables camera interception only in the current map");Down(VK_F8,1u<<30);check(g_override,"held override keys cannot toggle twice through autorepeat");ready=false;check(Up(VK_F8),"claimed camera key releases remain owned if chat opens after keydown");ready=true;
 before=natives;for(size_t i=0;i<14;++i)Call(kHooks[i],argc[i]);check(natives==before,"camera override blocks all 14 map camera natives including targets fields resets and setups");
 Down(VK_F8);Up(VK_F8);bool forward=true;for(size_t i=0;i<14;++i){Call(kHooks[i],argc[i]);forward=forward&&lastNative==i&&slots.size()==argc[i]&&slots[0]==0xAABBCCDD&&slots.back()==(argc[i]==1?0xAABBCCDD:argc[i]==2?0x12345678:argc[i]==3?0x87654321:0xDEADBEEF);}check(forward&&natives==before+14,"disabled override forwards every original cdecl argument slot without interpreting handles or real pointers");
 Down(VK_F8);Up(VK_F8);g_values[0]=3000;Down(VK_F9);Up(VK_F9);check(!g_override&&g_values==std::array<float,4>{1650,0,304,90},"restore resets all four camera values and returns map control");
 Setup();before=resets;auto oldSets=sets;ResetHook(Ptr(camera),0,.75f,1);check(resets==before+1&&lastDuration==.75f&&lastFlag==1&&sets==oldSets+5,"native reset hook preserves original arguments and reapplies camera values after exactly one original call");
 Setup();keys[VK_CONTROL]=0x8000;Down(VK_ADD);Down(VK_ADD,1u<<30);check(g_values[0]==1750&&Up(VK_ADD),"held adjustment keys repeat while consuming exactly the matching release");
 Setup();g_settings.CameraOverrideKey="RButton";Message(window,WM_RBUTTONDOWN,0,0);check(OwnsMouse(VK_RBUTTON),"camera-owned mouse actions are exposed to repeat-right-click arbitration");Message(window,WM_KILLFOCUS,0,0);check(!OwnsMouse(VK_RBUTTON),"camera focus loss releases owned mouse input without toggling saved switches");
 Setup();Memory::Write(Ptr(fog)+0xAD,BYTE{0x99});Leaving();check(Memory::Value<float>(Ptr(fog)+0xBC)==7777&&Memory::Value<BYTE>(Ptr(fog)+0xAD)==0x91,"map exit restores owned FogZ and preserves unrelated dirty bits");
 Setup();Memory::Write(Ptr(fog)+0xBC,9999.0f);Apply(false);Leaving();check(Memory::Value<float>(Ptr(fog)+0xBC)==9999,"competing fog writers retain their value through subsequent refresh and map exit");
 Setup();before=sets;leaveReset=true;Apply(true);check(!g_active&&sets==before&&!g_camera&&!g_override,"map exit inside native reset prevents all pending field updates");
 Setup();before=sets;leaveSet=true;Apply(false);check(!g_active&&sets==before+1,"map exit inside a native field callback stops the rest of camera application");
 Setup();before=sets;replace=true;Apply(false);check(sets==before+1&&!Current(),"a replaced camera target invalidates pending writes after the first native callback");
 replace=false;Pulse();check(Memory::Value<float>(Ptr(fog)+0xBC)==7777,"camera replacement releases still-referenced owned fog before dropping its snapshot");
 Setup();g_settings.CameraModifiable=false;Down(VK_F8);Up(VK_F8);Down(VK_F8);Up(VK_F8);check(Memory::Value<float>(Ptr(fog)+0xBC)==7777&&!g_fog.owned,"disabling override with camera adjustment off releases its owned FogZ");
 Setup();before=sets;reenter=true;Down(VK_F8);Up(VK_F8);check(g_override&&sets==before+5,"reentrant native callbacks cannot toggle or recursively apply camera controls");
 Setup();thread=38;before=sets;check(!Down(VK_F8)&&!OwnsMouse(VK_RBUTTON),"foreign threads cannot mutate camera ownership");ResetHook(Ptr(camera),0,.5f,1);check(sets==before,"foreign native resets keep only the original behavior");thread=37;
 Setup();Leaving();g_settings.CameraModifiable=false;g_settings.CameraOverrideKey="";before=sets;Entered();check(sets==before&&!g_fog.owned&&!Down(VK_ADD),"disabled camera settings retain native camera and fog behavior without enabling any option");
 Setup();bool cycles=true;for(unsigned i=0;i<128;++i){Down(VK_F8);Up(VK_F8);cycles=cycles&&g_override;Leaving();cycles=cycles&&!g_active&&!g_override&&!g_fog.owned;Entered();}check(cycles,"128 camera map cycles reset override input ownership values and fog snapshots");Leaving();
 Setup();const auto originalValues=g_values;const auto originalFog=fog;const auto originalSets=sets,originalResets=resets;const auto epoch=g_epoch;
 check(ReservesMessage(window,WM_KEYDOWN,VK_F8,0)&&!g_override&&!g_claimed[VK_F8]&&g_values==originalValues&&fog==originalFog&&sets==originalSets&&resets==originalResets&&g_epoch==epoch,"camera override reservation does not alter native fields fog values input claims or generation");
 check(ReservesMessage(window,WM_KEYDOWN,VK_F9,0)&&!g_claimed[VK_F9]&&sets==originalSets&&resets==originalResets,"camera restore reservation does not reset the native camera");
 keys[VK_CONTROL]=SHORT(0x8000);check(ReservesMessage(window,WM_KEYDOWN,VK_ADD,LPARAM{1}<<30)&&g_values==originalValues&&sets==originalSets,"camera step reservation retains values and permits configured repeated adjustment");
 check(ReservesMessage(window,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(-1,-1))&&g_values==originalValues&&sets==originalSets,"camera wheel inspection retains values and the original wheel direction");keys.fill(0);
 Down(VK_F8);const auto ownedSets=sets;check(ReservesMessage(window,WM_KEYUP,VK_F8,0)&&g_claimed[VK_F8]&&ReservesMessage(window,WM_KEYDOWN,VK_F8,LPARAM{1}<<30)&&sets==ownedSets,"camera release and repeat reservation retains ownership without reapplying the camera");
 check(!ReservesMessage(window,WM_KILLFOCUS,0,0)&&g_claimed[VK_F8]&&Up(VK_F8)&&!g_claimed[VK_F8],"camera inspection cannot prematurely discard a held key");
 ready=false;check(!ReservesMessage(window,WM_KEYDOWN,VK_F9,0),"chat readiness blocks new camera reservations");ready=true;thread=38;
 check(!ReservesMessage(window,WM_KEYDOWN,VK_F9,0),"foreign threads cannot reserve camera input");thread=37;
 check(!ReservesMessage(reinterpret_cast<HWND>(0x5678),WM_KEYDOWN,VK_F9,0),"foreign windows cannot reserve camera input");Leaving();
 // Detours exercise first-party fixture functions only. Never execute Game.dll.
 Setup();g_installed=g_nativeInstalled=true;g_values={2700,100,310,110};auto reloadSettings=g_settings;reloadSettings.CameraFarZ=25000;reloadSettings.CameraDistanceStep=75;
 {Reload candidate;check(!candidate.Prepare(reloadSettings),"live camera reload prepares a complete settings candidate without resetting current view");Hooks::Batch transaction;bool committed=transaction.Start()==NO_ERROR&&!candidate.Stage()&&transaction.Finish()==NO_ERROR;
  check(committed&&candidate.Publish(),"camera reload publishes only after the shared native transaction commits");
  check(g_settings.CameraFarZ==25000&&g_settings.CameraDistanceStep==75&&g_values==std::array<float,4>{2700,100,310,110},"camera reload replaces saved options while retaining the player's current manual view");}
 Leaving();
 ReloadChecks(check);
 Setup();Leaving();g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"CameraModifiable":true,"CameraDefaultDistance":2200.5,"CameraDefaultHeight":123.25,"CameraDefaultIncline":315.75,"CameraDefaultRotation":135.5,"CameraRestoreKey":"F9"})"));fields.clear();Entered();
 check(g_values==std::array<float,4>{2200.5f,123.25f,315.75f,135.5f},"JSON custom defaults reach native camera entry");
 check(fields.size()==5&&fields[0]==std::make_tuple(5u,135.5f,1)&&fields[1]==std::make_tuple(0u,2200.5f,1)&&fields[2]==std::make_tuple(2u,315.75f,1)&&fields[4]==std::make_tuple(6u,123.25f,1),"native setters receive saved camera defaults in original units and field order");
 g_values={3000,10,10,10};fields.clear();Down(VK_F9);Up(VK_F9);
 check(g_values==std::array<float,4>{2200.5f,123.25f,315.75f,135.5f}&&fields.size()==5,"restore hotkey returns to saved custom camera defaults");Leaving();
 Setup();Leaving();g_settings.CameraDefaultDistance=20000;g_settings.CameraDefaultHeight=-1000;g_settings.CameraDefaultIncline=-56.25;g_settings.CameraDefaultRotation=720.5;fields.clear();Entered();
 check(g_settings.Valid()&&g_values==std::array<float,4>{8000,-150,-56.25f,720.5f}&&g_settings.CameraDefaultDistance==20000&&g_settings.CameraDefaultHeight==-1000,"entry clamps distance and height to saved limits without discarding signed angles multi-turn values or stored defaults");
 check(fields.size()==5&&fields[0]==std::make_tuple(5u,720.5f,1)&&fields[2]==std::make_tuple(2u,-56.25f,1),"native setters retain original signed angular units without normalizing stored values");
 fields.clear();ResetHook(Ptr(camera),0,.5f,1);check(fields.size()==5&&fields[1]==std::make_tuple(0u,8000.0f,1)&&fields[4]==std::make_tuple(6u,-150.0f,1),"native reset reapplies custom bounded camera defaults");
 g_values={1,2,3,4};fields.clear();Down(VK_F9);Up(VK_F9);check(g_values==std::array<float,4>{8000,-150,-56.25f,720.5f}&&fields.size()==5,"restore keeps runtime bounds and saved signed defaults");
 bool customCycles=true;for(unsigned i=0;i<128;++i){g_values={1,2,3,4};Leaving();Entered();customCycles=customCycles&&g_values==std::array<float,4>{8000,-150,-56.25f,720.5f};}check(customCycles,"128 map cycles retain four custom camera defaults and runtime limits");
 Leaving();g_settings.CameraModifiable=false;before=sets;Entered();check(sets==before&&!g_fog.owned,"configured custom defaults with override available do not change camera until the user activates it");fields.clear();Down(VK_F8);Up(VK_F8);
 check(g_override&&fields.size()==5&&fields[0]==std::make_tuple(5u,720.5f,1)&&fields[1]==std::make_tuple(0u,8000.0f,1),"explicit override uses custom defaults even when continuous camera adjustment is disabled");
 fields.clear();Down(VK_F9);Up(VK_F9);check(!g_override&&fields.empty()&&!g_fog.owned&&Memory::Value<float>(Ptr(fog)+0xBC)==7777,"restore with continuous adjustment disabled returns map control without injecting custom camera fields");
 Leaving();g_settings.CameraModifiable=false;g_settings.CameraOverrideKey="";g_settings.CameraRestoreKey="";before=sets;Entered();check(!g_active&&sets==before&&!g_fog.owned&&g_settings.CameraDefaultDistance==20000,"custom defaults alone never enable camera writes or fog ownership");Leaving();
 g_reset=reinterpret_cast<WfeSourceCamera::Reset>(Fixture::Reset);g_natives=targets;check(Install(),"all 15 camera detours install atomically on first-party fixture functions");
 auto invokeTargets=targets;bool abi=true;uintptr_t stackBefore=0,stackAfter=0;
 __asm mov stackBefore,esp
 for(unsigned round=0;round<1000;++round)for(size_t i=0;i<14;++i){Call(invokeTargets[i],argc[i]);abi=abi&&lastNative==i&&slots.size()==argc[i];}
 __asm mov stackAfter,esp
 check(abi&&stackBefore==stackAfter,"14000 camera native calls preserve raw slots and stack cleanup through real detour trampolines");
 bool detached=DetourTransactionBegin()==NO_ERROR&&DetourUpdateThread(GetCurrentThread())==NO_ERROR&&DetourDetach(reinterpret_cast<PVOID*>(&g_reset),reinterpret_cast<PVOID>(ResetHook))==NO_ERROR;
 for(size_t i=0;i<14&&detached;++i)detached=DetourDetach(&g_natives[i],kHooks[i])==NO_ERROR;
 check(detached&&DetourTransactionCommit()==NO_ERROR,"camera fixture detours detach cleanly");Clear();return failures?1:0;
}

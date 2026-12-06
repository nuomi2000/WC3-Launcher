namespace {
using namespace WfeSourceAutoCast;using namespace WfeSource;
bool ready=true,validCursor=true,loseAfterUp=false,loseAfterDown=false,changeFlags=false,replaceContext=false,recurse=false;
DWORD thread=17,now=1000;SHORT leftSide=0,rightSide=0,rightButton=0,middleButton=0,control=0,alt=0,shift=0;unsigned timers=0,killed=0,clicks=0,mode=0;UINT interval=0;
HWND window=reinterpret_cast<HWND>(0x1234);std::array<BYTE,0x500> ui{};
POINT cursor{300,400};RECT rect{0,0,1000,800};TIMERPROC callback=nullptr;
std::vector<std::tuple<UINT,WPARAM,LPARAM>> messages;
std::map<UINT_PTR,UINT> reloadTimers;
std::vector<UINT_PTR> reloadKilled;
UINT_PTR nextReloadTimer=0xC000;
bool reloadTimerFails=false,reloadTimerAliases=false,reloadAbiFails=false,reloadReentered=false;
unsigned reloadNeeds=0,reloadValidations=0,reloadWindowCalls=0,reloadUiCalls=0;
int reloadThreadEvent=0,reloadWindowEvent=0,reloadUiEvent=0,reloadTimerEvent=0,reloadKillEvent=0,reloadValidateEvent=0;
uintptr_t reloadUi=0;
WfeSourceAutoCast::Reload* nativeReload=nullptr;
WfeSettings* mutableReloadArgument=nullptr;
bool reloadDuringClick=false;
const char* ReloadValidation(const GameImage&,const WfeSettings& settings){
    ++reloadValidations;reloadNeeds=(Commands(settings)?1u:0u)|(settings.HeroHotkeys?2u:0u)|(UnitBindings(settings)?4u:0u);
    if(reloadValidateEvent==1){reloadValidateEvent=0;Leaving();}
    return reloadAbiFails?"First-party ABI failure":nullptr;
}
DWORD WINAPI ReloadThread(){if(reloadThreadEvent==1){reloadThreadEvent=0;Leaving();}return thread;}
HWND ReloadWindow(){++reloadWindowCalls;if(reloadWindowEvent==1){reloadWindowEvent=0;Leaving();}if(reloadWindowEvent==2){reloadWindowEvent=0;reloadReentered=nativeReload->Publish();}if(reloadWindowEvent==3){reloadWindowEvent=0;reloadAbiFails=true;}return window;}
uintptr_t ReloadUi(){++reloadUiCalls;if(reloadUiEvent==1){reloadUiEvent=0;Leaving();}return reloadUi;}
UINT_PTR WINAPI ReloadTimer(HWND target,UINT_PTR id,UINT period,TIMERPROC proc){
    if(target||id||!proc||reloadTimerFails)return 0;if(reloadTimerAliases)return g_timer;
    const auto timer=++nextReloadTimer;reloadTimers[timer]=period;
    if(mutableReloadArgument){mutableReloadArgument->AutoCastMouseDelayMs=91;mutableReloadArgument->CommandBindings[0].Key="T";mutableReloadArgument=nullptr;}
    if(reloadTimerEvent==1){reloadTimerEvent=0;Leaving();}return timer;
}
BOOL WINAPI ReloadKill(HWND target,UINT_PTR id){if(target)return FALSE;const auto existed=reloadTimers.erase(id)!=0;reloadKilled.push_back(id);if(reloadKillEvent==1){reloadKillEvent=0;Leaving();}return existed;}
bool ReadyFixture(){return ready;}uintptr_t Ui(){return reinterpret_cast<uintptr_t>(ui.data());}HWND Window(){return window;}
DWORD WINAPI Thread(){return thread;}DWORD WINAPI Tick(){return now;}
SHORT WINAPI Key(int key){return key==VK_XBUTTON1?leftSide:key==VK_XBUTTON2?rightSide:key==VK_RBUTTON?rightButton:key==VK_MBUTTON?middleButton:key==VK_CONTROL?control:key==VK_MENU?alt:key==VK_SHIFT?shift:0;}
BOOL WINAPI Cursor(LPPOINT point){*point=cursor;return validCursor;}BOOL WINAPI Client(HWND,LPPOINT){return TRUE;}BOOL WINAPI Rect(HWND,LPRECT out){*out=rect;return TRUE;}
UINT_PTR WINAPI SetTimerFixture(HWND target,UINT_PTR id,UINT period,TIMERPROC proc){if(target||id)return 0;++timers;interval=period;callback=proc;return 0xABCD;}
BOOL WINAPI KillTimerFixture(HWND target,UINT_PTR id){if(target||id!=0xABCD)return FALSE;++killed;return TRUE;}
LRESULT Dispatch(HWND target,UINT message,WPARAM key,LPARAM flags){if(target!=window)return 0;messages.emplace_back(message,key,flags);if(loseAfterUp&&message==WM_XBUTTONUP)ready=false;if(loseAfterDown&&message==WM_LBUTTONDOWN)ready=false;Pulse();return 1;}
bool shop=false;uintptr_t seenCommand=0,seenPortrait=0;unsigned selfClicks=0;
unsigned previewMask=0,previewCalls=0;bool previewClaim=false;uintptr_t previewUnit=0,previewButton=0;
void __fastcall SelfFixture(uintptr_t self,uintptr_t,unsigned mode){seenPortrait=self;if(mode==1)++selfClicks;}
uint32_t __fastcall UnitClassFixture(uintptr_t,uintptr_t){return 0x2B773375;}
bool unitOwnerLeaves=false;int unitOwner=3;int __fastcall UnitOwnerFixture(uintptr_t,uintptr_t){if(unitOwnerLeaves)Leaving();return unitOwner;}
uintptr_t fixtureUnitManager=0;bool unitSelectionUpdates=false;
uintptr_t __fastcall AbilityFixture(uintptr_t,uintptr_t,uint32_t id,int,int,int,int){return shop&&id==0x416D6169?1:0;}
int __fastcall ClickFixture(uintptr_t self,uintptr_t,unsigned kind){seenCommand=self;++clicks;mode=kind;if(changeFlags)Memory::Write(self+0x138,0x40u);if(replaceContext)Memory::Write(self+0x190,uintptr_t{0x9876});if(recurse)Cast(self,false,true);if(reloadDuringClick){reloadDuringClick=false;reloadReentered=nativeReload->Publish();}return 1;}
unsigned heroClears=0,heroSelects=0,heroFinishes=0,heroRefreshes=0,heroCameras=0;
uintptr_t seenHero=0,seenManager=0,seenCamera=0,heroNode=0;
float heroX=0,heroY=0;ULONGLONG heroNow=1000;bool heroExpireAfterClear=false,heroLoseAfterSelect=false,heroRecurse=false;
ULONGLONG WINAPI HeroTick(){return heroNow;}
void __fastcall HeroClear(uintptr_t,uintptr_t){++heroClears;if(unitSelectionUpdates){Memory::Write(fixtureUnitManager+0x10,0u);Memory::Write(fixtureUnitManager+0x1D4,0u);Memory::Write(fixtureUnitManager+0x1D8,uintptr_t{0});}if(heroExpireAfterClear)Memory::Write(heroNode+0x20,1u);if(heroRecurse)Message(window,WM_KEYDOWN,VK_F2,0);}
void __fastcall HeroSelect(uintptr_t self,uintptr_t,uintptr_t unit,unsigned player,int zero,int one,int another){if(player==3&&zero==0&&one==1&&another==1){++heroSelects;seenHero=unit;seenManager=self;if(unitSelectionUpdates){Memory::Write(self+0x10,1u);Memory::Write(self+0x1D4,1u);Memory::Write(self+0x1D8,unit);}if(heroLoseAfterSelect)ready=false;}}
void __fastcall HeroFinish(uintptr_t self,uintptr_t,int zero){if(self==seenManager&&!zero)++heroFinishes;}
void __fastcall HeroRefresh(uintptr_t self,uintptr_t){if(!self)++heroRefreshes;}
void __fastcall HeroCamera(uintptr_t self,uintptr_t,float x,float y,int a,int b,int c){if(!a&&!b&&!c){++heroCameras;seenCamera=self;heroX=x;heroY=y;}}
uintptr_t __fastcall HeroNode(uint32_t low,uint32_t high){return low>=1&&low<=7&&high==104?heroNode:0;}
void Jump(uintptr_t address,uintptr_t target){std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());}
}

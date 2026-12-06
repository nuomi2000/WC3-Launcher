#include "../../dllloader/dllloader/AssistSourceCooldowns.cpp"
#include <iostream>
#include "AssistSourceFrameFixture.h"
#include <limits>

namespace {
using namespace WfeSourceCooldowns;
uintptr_t uiAddress=0;bool inGame=true;DWORD now=1000;
unsigned timerCalls=0;uintptr_t timerAddress=0;
bool classAccepted=true;
int retireQueryAt=0;unsigned classQueries=0;
bool InGameFixture(){return inGame;}
uintptr_t UiFixture(){return uiAddress;}
DWORD WINAPI TickFixture(){return now;}
bool __fastcall ClassFixture(uintptr_t type,uint32_t parent){
    ++classQueries;if(retireQueryAt==2){retireQueryAt=0;Leaving();}
    return classAccepted&&type==0x41417370&&parent==0x41417370;
}
void __fastcall TimerFixture(uintptr_t self,uintptr_t,float* value){++timerCalls;timerAddress=self;*value=WfeSource::Memory::Value<float>(self+4);}
uint32_t __fastcall TypeFixture(uintptr_t,uintptr_t){if(retireQueryAt==1){retireQueryAt=0;Leaving();}return 0x41417370;}
void Jump(uintptr_t address,uintptr_t target){
    std::array<BYTE,7> code{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(code.data()+1,&target,4);
    std::memcpy(reinterpret_cast<void*>(address),code.data(),code.size());FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),code.size());
}
}
int main(){
    using namespace WfeSource;using namespace WfeSourceCooldowns;
    int failures=0;auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    check(Initialize(WfeSettings{})!=nullptr&&!g_initialized,"cooldown backend rejects a missing Game.dll");
    auto invalid=WfeSettings{};invalid.CooldownRefreshMs=0;
    check(Initialize(invalid)!=nullptr&&!g_initialized,"invalid refresh intervals cannot activate cooldowns");
    const auto real=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    check(real&&LoadedGame().Code(0x2FBF0,{0x81,0xFA,0x61,0x67,0x61,0x2B,0x74,0x13}),
        "ability-class binding matches the original 1.27a instructions without execution");
    if(real)FreeLibrary(real);
    auto image=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    if(!image)return 1;g_image={reinterpret_cast<uintptr_t>(image),0xC00000};
    Jump(g_image.Address(0x2000),reinterpret_cast<uintptr_t>(TimerFixture));Jump(g_image.Address(0x2100),reinterpret_cast<uintptr_t>(TypeFixture));
    Memory::Write(g_image.Address(0x3000+0x18),g_image.Address(0x2000));Memory::Write(g_image.Address(0x3100+0x1C),g_image.Address(0x2100));
    std::array<BYTE,0x800> ui{},grid{},portrait{},inventory{},button{},itemButton{},context{},itemContext{},ability{},itemAbility{},model{},sprite{};
    std::array<uintptr_t,4> row{},rowItems{},inventoryItems{},sprites{};
    auto ptr=[](auto& object){return reinterpret_cast<uintptr_t>(object.data());};
    uiAddress=ptr(ui);g_host={InGameFixture,UiFixture,TickFixture};g_initialized=true;g_unitClass=ClassFixture;g_settings=WfeSettings{};
    Memory::Write(ptr(ui)+0x3C8,ptr(grid));Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(grid)+0x128,1u);
    Memory::Write(ptr(grid)+0x154,ptr(row));row[1]=1;row[2]=ptr(rowItems);rowItems[0]=ptr(button);
    Memory::Write(ptr(ui)+0x3C4,ptr(portrait));Memory::Write(ptr(portrait)+0x148,ptr(inventory));
    Memory::Write(ptr(inventory)+0x12C,1u);Memory::Write(ptr(inventory)+0x130,ptr(inventoryItems));inventoryItems[1]=ptr(itemButton);
    for(auto address:{ptr(button),ptr(itemButton)}){Memory::Write(address,g_image.Address(0x98F6A8));Memory::Write(address+0x19C,ptr(model));}
    Memory::Write(ptr(button)+0x190,ptr(context));Memory::Write(ptr(itemButton)+0x190,ptr(itemContext));
    Memory::Write(ptr(context)+0x6D4,ptr(ability));Memory::Write(ptr(itemContext)+0x6D4,ptr(itemAbility));
    Memory::Write(ptr(ability),g_image.Address(0x3100));Memory::Write(ptr(ability)+0x34,0x41487065u);
    Memory::Write(ptr(ability)+0x20,0x200u);Memory::Write(ptr(ability)+0xD0,g_image.Address(0x3000));Memory::Write(ptr(ability)+0xD4,12.5f);
    check(Remaining(ptr(context))==12.5f&&timerAddress==ptr(ability)+0xD0,"normal abilities read the embedded timer through the exact thiscall output-pointer ABI");
    Memory::Write(ptr(ability)+0x20,0x600u);check(Remaining(ptr(context))==0,"inactive/disabled ability timers are not displayed");Memory::Write(ptr(ability)+0x20,0x200u);
    classAccepted=false;check(Remaining(ptr(context))==0,"non-spell ability classes are excluded");classAccepted=true;
    for(uint32_t type:{0x41486572u,0x41706974u,0x41736964u,0x41737564u}){Memory::Write(ptr(ability)+0x34,type);check(Remaining(ptr(context))==0,"passive/selection command types keep their original no-timer behavior");}
    Memory::Write(ptr(ability)+0x34,0x41487065u);
    Memory::Write(ptr(itemAbility)+0x34,0x41736569u);Memory::Write(ptr(itemAbility)+0xC8,1u);Memory::Write(ptr(itemAbility)+0xCC,7u);Memory::Write(ptr(itemContext)+8,7u);
    Memory::Write(ptr(itemAbility)+0x1D0,1u);Memory::Write(ptr(itemAbility)+0x1C4,g_image.Address(0x3000));Memory::Write(ptr(itemAbility)+0x1C8,60.9f);
    check(Remaining(ptr(itemContext))==60.9f&&timerAddress==ptr(itemAbility)+0x1C4,"inventory commands resolve the matching item's active timer");
    Memory::Write(ptr(itemAbility)+0x1D0,0u);Memory::Write(ptr(itemAbility)+0x318,g_image.Address(0x3000));Memory::Write(ptr(itemAbility)+0x31C,.4f);
    check(Remaining(ptr(itemContext))==.4f&&timerAddress==ptr(itemAbility)+0x318,"inventory commands use the alternate timer when the primary timer is inactive");
    Memory::Write(ptr(itemAbility)+0xC8,13u);check(Remaining(ptr(itemContext))==0,"corrupt inventory counts are bounded before array traversal");Memory::Write(ptr(itemAbility)+0xC8,1u);
    Memory::Write(ptr(ability)+0xD4,std::numeric_limits<float>::quiet_NaN());check(Remaining(ptr(context))==0,"non-finite game timer values are ignored");Memory::Write(ptr(ability)+0xD4,12.5f);
    check(Format(.4f,false)=="0.4"&&Format(12.5f,false)=="12"&&Format(61.9f,true)=="1:01"&&Format(61.9f,false)=="62"&&Format(0,false).empty(),
        "cooldown formatting preserves fractions, rounded seconds, optional minutes and expired values");
    check(Collect(ptr(ui)).size()==2,"command grids and inventory entries are collected without duplicate buttons");
    Pulse();
    check(g_buttons.size()==2&&WfeSourceFrames::displays.size()==2,"render pulse creates overlays for both skill and item cooldowns");
    const auto commandText=g_buttons[ptr(button)].text;
    const auto& display=WfeSourceFrames::displays[commandText.generation];
    check(display.visible&&display.text=="12"&&display.anchor==ptr(button)&&display.style.size==.02f&&display.style.color==0xFFFFFFFF,
        "cooldown text uses the saved size/color and anchors to the corresponding native button");
    const auto oldCalls=timerCalls;now+=99;Pulse();check(timerCalls==oldCalls,"refresh interval throttles timer queries and text updates");
    now+=1;Memory::Write(ptr(ability)+0xD4,0.0f);Pulse();
    check(!WfeSourceFrames::displays[commandText.generation].visible,"expired cooldown hides the overlay without destroying its reusable frame");
    g_settings.CooldownMinutes=true;g_settings.CooldownTextColor="FF00FF00";g_settings.CooldownTextSize=1.5;
    WfeSourceFrames::Destroy(g_buttons[ptr(button)].text);Memory::Write(ptr(ability)+0xD4,65.0f);now+=100;Pulse();
    const auto updated=g_buttons[ptr(button)].text;
    check(WfeSourceFrames::displays[updated.generation].text=="1:05"&&WfeSourceFrames::displays[updated.generation].style.color==0xFF00FF00,
        "saved minutes and color options reach the displayed frame");
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"CooldownShadowColor":"FF123456"})"));
    WfeSourceFrames::Destroy(g_buttons[ptr(button)].text);now+=100;Pulse();
    const auto shadowText=g_buttons[ptr(button)].text;
    check(WfeSourceFrames::displays[shadowText.generation].style.shadow==0xFF123456,"saved cooldown shadow color reaches the actual frame style");
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"CooldownDisplayTime":false})"));now+=100;Pulse();
    check(!WfeSourceFrames::displays[shadowText.generation].visible,"cooldown time can be hidden while native indicator handling remains active");
    g_settings=WfeSettings{};now+=100;Pulse();
    check(WfeSourceFrames::displays[shadowText.generation].visible,"enabling cooldown time resumes the existing overlay");
    Memory::Write(ptr(model)+0x174,1u);Memory::Write(ptr(model)+0x178,ptr(sprites));sprites[0]=ptr(sprite);
    Memory::Write(ptr(sprite),g_image.Address(0x9646F4));const std::array<float,9> original{1,0,0,0,1,0,0,0,1};Memory::Write(ptr(sprite)+0x64,original);
    g_settings.CooldownIndicator=false;now+=100;Pulse();
    check(Memory::Value<std::array<float,9>>(ptr(sprite)+0x64)==std::array<float,9>{},"disabling the indicator suppresses its verified sprite transform");
    g_settings.CooldownIndicator=true;now+=100;Pulse();
    check(Memory::Value<std::array<float,9>>(ptr(sprite)+0x64)==original,"re-enabling the indicator restores the owned original transform");
    auto& indicator=g_buttons[ptr(button)].indicator;Suppress(ptr(button),indicator);auto competing=original;competing[0]=2;Memory::Write(ptr(sprite)+0x64,competing);Restore(indicator);
    check(Memory::Value<std::array<float,9>>(ptr(sprite)+0x64)==competing,"cleanup preserves a competing indicator transform change");
    g_settings=WfeSettings::Parse(nlohmann::json::parse(R"({"CooldownOverrideIndicator":true,"CooldownIndicator":false,"CooldownDisplayTime":false})"));now+=100;Pulse();
    check(WfeSourceSprites::cooldownArt[ptr(model)]&&!WfeSourceFrames::displays[shadowText.generation].visible&&
        Memory::Value<std::array<float,9>>(ptr(sprite)+0x64)==std::array<float,9>{},
        "saved cooldown art, hidden native indicator and hidden timer text remain independent for skills and inventory");
    WfeSourceSprites::failCooldown=true;now+=100;Pulse();const auto artAttempts=WfeSourceSprites::cooldownChanges;
    now+=100;Pulse();check(WfeSourceSprites::cooldownChanges==artAttempts,
        "failed cooldown art preparation retries at most once per second per command while timer processing continues");
    WfeSourceSprites::failCooldown=false;now+=1000;Pulse();
    check(WfeSourceSprites::cooldownChanges>artAttempts,"cooldown artwork retries after transient resource failures");
    g_settings.CooldownOverrideIndicator=false;now+=100;Pulse();
    check(!WfeSourceSprites::cooldownArt[ptr(model)],"disabling only the artwork switch restores art without enabling indicator or text");
    row[1]=0;now+=100;Pulse();check(!g_buttons.count(ptr(button))&&!WfeSourceFrames::Alive(shadowText),"recreated or removed command buttons release their overlays");
    g_settings.Cooldowns=false;now+=100;Pulse();check(g_buttons.empty()&&WfeSourceFrames::displays.empty(),"disabled master cooldown switch creates no frames and cleans existing overlays");
    g_settings.Cooldowns=true;row[1]=1;now+=100;Pulse();inGame=false;Pulse();
    check(g_buttons.empty()&&WfeSourceFrames::displays.empty()&&!g_clock,"map exit clears all cooldown state and timers");
    inGame=true;now=0xFFFFFFF0;Pulse();const auto wrapped=timerCalls;now=0x54;Pulse();
    check(timerCalls>wrapped,"refresh intervals remain correct across GetTickCount wraparound");Leaving();
    Memory::Write(ptr(grid)+0x124,0xFFFFFFFFu);Memory::Write(ptr(inventory)+0x12C,0xFFFFFFFFu);
    check(Collect(ptr(ui)).empty(),"corrupt UI array dimensions fail closed without unbounded traversal");
    bool abi=true;for(unsigned i=0;i<1000;++i)abi=abi&&Remaining(ptr(context))==65.0f;
    check(abi,"1000 native timer and class queries preserve stack and output values");
    Memory::Write(ptr(grid)+0x124,1u);Memory::Write(ptr(inventory)+0x12C,1u);g_settings=WfeSettings{};
    for(const auto step:{0,1,2,3}){
        Leaving();WfeSourceFrames::Clear();now+=100;
        if(step==0)WfeSourceFrames::callbacks.create=[](){Leaving();};
        if(step==1)WfeSourceFrames::callbacks.point=[](){Leaving();};
        if(step==2)WfeSourceFrames::callbacks.text=[](){Leaving();};
        if(step==3)WfeSourceFrames::callbacks.show=[](){Leaving();};
        Pulse();
        check(g_buttons.empty()&&WfeSourceFrames::displays.empty(),"cooldown callbacks leaving the map cannot write retired records or recreate remaining overlays");
        WfeSourceFrames::callbacks={};Leaving();WfeSourceFrames::Clear();
    }
    now+=100;WfeSourceSprites::callbacks.art=[](){Leaving();};Pulse();
    check(g_buttons.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceSprites::cooldownArt.empty(),
        "cooldown artwork callbacks cancel the remaining pulse and release newly loaded art");
    now+=100;Pulse();const auto beforeCleanup=WfeSourceFrames::created;
    WfeSourceFrames::callbacks.destroy=[](){now+=100;Pulse();Leaving();};Leaving();
    check(g_buttons.empty()&&WfeSourceFrames::displays.empty()&&WfeSourceFrames::created==beforeCleanup,
        "cooldown cleanup callbacks cannot recursively repopulate the overlay collection");
    for(int stage=1;stage<=2;++stage){
        const auto beforeClass=classQueries,beforeTimer=timerCalls;retireQueryAt=stage;
        check(Remaining(ptr(context))==0&&timerCalls==beforeTimer&&(stage!=1||classQueries==beforeClass),
            "cooldown native queries stop before the next class or timer call after synchronous map retirement");
    }
    VirtualFree(image,0,MEM_RELEASE);return failures?1:0;
}

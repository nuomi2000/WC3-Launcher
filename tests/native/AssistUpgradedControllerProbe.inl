// First-party UI objects/callbacks only; original Game/WFE bytes are never run.
std::array<std::array<uintptr_t,0x200/4>,13> controllerModels{},controllerSprites{};
std::array<std::array<uintptr_t,0x100/4>,18> controllerCovers{};
std::array<uintptr_t,13> controllerEntries{};
std::array<std::array<uintptr_t,0x200/4>,7> controllerHeroModels{},controllerHeroSprites{};
std::array<std::array<uintptr_t,0x100/4>,7> controllerHeroCovers{};
std::array<std::array<uintptr_t,0x158/4>,14> controllerHeroStatus{};
std::array<uintptr_t,7> controllerHeroEntries{};
void NativeControllerHeroes(){
    controllerHeroModels={};controllerHeroSprites={};controllerHeroCovers={};controllerHeroStatus={};controllerHeroEntries={};
    for(const auto vt:{0x990ED8u,0x990E44u,0x98F52Cu}){
        Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));}
    const auto grid=Memory::Value<uintptr_t>(root+0x3DC);const auto index=Index(Describe(grid).body);bodies[index]=grid;
    Memory::Write(grid,g_image.Address(0x990ED8));Memory::Write(grid+0x44,uintptr_t{});Memory::Write(grid+4,9u);
    Memory::Write(grid+0x90,1u);Memory::Write(grid+0x94,1u);Memory::Write(grid+0x124,7u);Memory::Write(grid+0x128,1u);
    Memory::Write(grid+0x154,reinterpret_cast<uintptr_t>(heroRows.data()));Clear(grid,0,0);
    for(unsigned i=0;i<7;++i){const auto button=Object(70+i);bodies[70+i]=button;heroButtons[i]=button;
        heroRows[i]={1,1,reinterpret_cast<uintptr_t>(&heroButtons[i]),0};Memory::Write(button,g_image.Address(0x990E44));
        Memory::Write(button+0x44,uintptr_t{});Memory::Write(button+4,9u);Memory::Write(button+0x6C,grid);
        Memory::Write(button+0x90,1u);Memory::Write(button+0x94,1u);Memory::Write(button+0x58,FloatBits(0x3D1BA5E3));
        Clear(button,0,0);PointCall(button,0,0,grid,0,0,-.04f*i,0);
        const auto sprite=reinterpret_cast<uintptr_t>(controllerHeroSprites[i].data()),model=reinterpret_cast<uintptr_t>(controllerHeroModels[i].data());
        controllerHeroEntries[i]=model;Memory::Write(model,g_image.Address(0x9646F4));Memory::Write(model+0x64,VisualIdentity());
        Memory::Write(sprite,g_image.Address(0x95A8A4));Memory::Write(sprite+0x44,sprite);
        Memory::Write(sprite+0xB4,g_image.Address(0x95A994));Memory::Write(sprite+0xB8,9u);Memory::Write(sprite+0xB0,i%2?0u:1u);
        Memory::Write(sprite+0x174,1u);Memory::Write(sprite+0x178,reinterpret_cast<uintptr_t>(&controllerHeroEntries[i]));
        Memory::Write(button+0x1D4,i%2);Memory::Write(button+0x1D8,sprite);
        const auto cover=reinterpret_cast<uintptr_t>(controllerHeroCovers[i].data());Memory::Write(cover,g_image.Address(0x95C8A4));
        Memory::Write(cover+4,9u);Memory::Write(cover+0x6C,button);Memory::Write(cover+0x90,1u);Memory::Write(cover+0x94,1u);
        Memory::Write(cover+0x58,.015625f);Memory::Write(button+0x194,cover);
        for(unsigned n=0;n<2;++n){const auto bar=reinterpret_cast<uintptr_t>(controllerHeroStatus[i*2+n].data());
            Memory::Write(bar,g_image.Address(0x98F52C));Memory::Write(bar+4,9u);Memory::Write(bar+0x6C,button);
            Memory::Write(bar+0x90,1u);Memory::Write(bar+0x94,1u);Memory::Write(bar+0x58,FloatBits(0x3D1BA5E3));
            Memory::Write(button+0x1CC+n*4,bar);
        }
    }
}
void ControllerCallback(int action,uintptr_t){
    if(action==120){const auto before=clears+pointCalls+refreshes+visibility;
        ApplyNativeUpgradedInterface(4,true);Pulse();Toggle();reentrantMutations+=clears+pointCalls+refreshes+visibility-before;}
    if(action==121)std::swap(commandButtons[0],commandButtons[1]);
    if(action==122){const auto bar=Memory::Value<uintptr_t>(root+0x3D0),first=Memory::Value<uintptr_t>(bar+0x138);
        Memory::Write(bar+0x138,Memory::Value<uintptr_t>(bar+0x130));Memory::Write(bar+0x130,first);}
    if(action==123)Memory::Write(root+0xB4,g_image.Address(0x95C850));
    if(action==124)g_settings.InterfaceModification=false;
    if(action==125)WfeSourceLayoutLifetime::Notify(Memory::Value<uintptr_t>(root+0x3D0));
}
DWORD WINAPI ControllerForeignThread(void*){return ApplyNativeUpgradedInterface(1,true).applied;}
void NativeController(){
    NativeCommandUi();NativeUpgradeRoles();
    Memory::Write(root+0xB4,g_image.Address(0x98C4D4));
    const auto minimap=Memory::Value<uintptr_t>(root+0x3C0),clock=Memory::Value<uintptr_t>(root+0x3F8);
    Memory::Write(minimap+0xB4,g_image.Address(0x992538));Memory::Write(clock+0xB4,g_image.Address(0x994710));
    const auto black=Memory::Value<uintptr_t>(root+0x3FC),blackIndex=Index(Describe(black).body);
    bodies[blackIndex]=black+0xB4;Memory::Write(black,g_image.Address(0x98FCBC));Memory::Write(black+0x44,black);
    Memory::Write(black+0xB4,g_image.Address(0x98FDB8));Memory::Write(black+0xB8,9u);Memory::Write(black+0xB0,0u);
    Memory::Write(g_image.Address(0x98FCBC+0xD0),g_image.Address(0x9A320));Memory::Write(g_image.Address(0x98FCBC+0xD4),g_image.Address(0x9D450));
    Clear(black+0xB4,0,0);PointCall(black+0xB4,0,0,root+0xB4,0,.03f,.04f,0);
    const auto right=Object(93);bodies[93]=right;Memory::Write(root+0x3E8,right);
    Memory::Write(right,g_image.Address(0x95CF38));Memory::Write(right+0x44,uintptr_t{});Memory::Write(right+4,9u);
    Memory::Write(right+0x90,1u);Memory::Write(right+0x94,1u);Memory::Write(right+0x58,.12f);
    Clear(right,0,0);PointCall(right,0,0,root+0xB4,0,.04f,.05f,0);
    const auto menu=Memory::Value<uintptr_t>(root+0x3D0);
    Memory::Write(g_image.Address(0x98EF64+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x98EF64+0x68),g_image.Address(0xBA100));
    constexpr unsigned menuFields[]={0x138,0x130,0x134,0x160};
    for(unsigned i=0;i<4;++i){const auto button=Object(66+i);bodies[66+i]=button;
        Memory::Write(menu+menuFields[i],button);Memory::Write(button,g_image.Address(0x95C9A4));
        Memory::Write(button+0x44,uintptr_t{});Memory::Write(button+4,9u);Memory::Write(button+0x6C,menu);
        Memory::Write(button+0x90,1u);Memory::Write(button+0x94,1u);Memory::Write(button+0x58,.05f);
        Clear(button,0,0);PointCall(button,0,0,root+0xB4,0,.08f*i,.1f,0);
    }
    controllerModels={};controllerSprites={};controllerCovers={};controllerEntries={};
    Memory::Write(g_image.Address(0x95A8A4+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x95A8A4+0xD4),g_image.Address(0xA3BA0));
    for(unsigned i=0;i<13;++i){const auto sprite=i==12?clock:reinterpret_cast<uintptr_t>(controllerSprites[i].data());
        if(i<12){Memory::Write(Object(54+i)+0x1A8,sprite);Memory::Write(sprite,g_image.Address(0x95A8A4));
            Memory::Write(sprite+0x44,sprite);Memory::Write(sprite+0xB4,g_image.Address(0x95A994));
            Memory::Write(sprite+0xB8,9u);Memory::Write(sprite+0xB0,0u);}
        const auto model=reinterpret_cast<uintptr_t>(controllerModels[i].data());controllerEntries[i]=model;
        Memory::Write(model,g_image.Address(0x9646F4));Memory::Write(model+0x64,VisualIdentity());
        Memory::Write(sprite+0x174,1u);Memory::Write(sprite+0x178,reinterpret_cast<uintptr_t>(&controllerEntries[i]));
    }
    for(unsigned i=0;i<18;++i){const auto cover=reinterpret_cast<uintptr_t>(controllerCovers[i].data()),button=Object(i<12?54+i:48+i-12);
        Memory::Write(cover,g_image.Address(0x95C8A4));Memory::Write(cover+4,9u);Memory::Write(cover+0x6C,button);
        Memory::Write(cover+0x90,1u);Memory::Write(cover+0x94,1u);Memory::Write(cover+0x58,.015625f);
        Memory::Write(button+0x194,cover);
    }
    g_settings.InterfaceModification=true;g_settings.InterfaceMinimap=g_settings.InterfacePeonBar=g_settings.InterfacePortrait=true;
    g_settings.InterfaceTimeOfDay=g_settings.InterfaceAbilityBar=g_settings.InterfaceItemBar=true;
    g_settings.InterfaceUpperMenuBar=g_settings.InterfaceMinimapButtons=true;
    NativeControllerHeroes();
    // CResourceBar's actual native simple-frame ABI is also needed by region
    // parent identity checks. This fixture image starts with zeroed vtables.
    Memory::Write(g_image.Address(0x993E54+0x64),g_image.Address(0xB96B0));
    Memory::Write(g_image.Address(0x993E54+0x68),g_image.Address(0xBA100));
    clears=refreshes=pointCalls=visibility=reentrantMutations=0;
}
struct ControllerSnapshot {Record frame;float width;bool visible;};
std::vector<ControllerSnapshot> ControllerBaseline(){
    unsigned skipped=0;std::vector<ControllerSnapshot> result;
    for(const auto& target:DiscoverUpgradeTargets(root,skipped)){auto frame=Describe(target.object);bool visible=false;Visible(frame,visible);
        result.push_back({frame,Memory::Value<float>(frame.body+0x58),visible});}
    return result;
}
bool ControllerRestored(const std::vector<ControllerSnapshot>& baseline){
    bool ok=true;for(const auto& old:baseline){bool visible=false;Anchors pointsNow{};
        ok=Identity(old.frame)&&ReadPoints(old.frame.body,pointsNow)&&pointsNow==old.frame.original&&
            Memory::Value<float>(old.frame.body+0x58)==old.width&&Visible(old.frame,visible)&&visible==old.visible&&ok;}
    for(const auto& cover:controllerCovers)ok=Memory::Value<float>(reinterpret_cast<uintptr_t>(cover.data())+0x58)==.015625f&&ok;
    for(const auto& model:controllerModels)ok=VisualRead(reinterpret_cast<uintptr_t>(model.data())+0x64)==VisualIdentity()&&ok;
    for(const auto& cover:controllerHeroCovers)ok=Memory::Value<float>(reinterpret_cast<uintptr_t>(cover.data())+0x58)==.015625f&&ok;
    for(const auto& model:controllerHeroModels)ok=VisualRead(reinterpret_cast<uintptr_t>(model.data())+0x64)==VisualIdentity()&&ok;
    return ok&&g_layout.empty()&&g_policy.empty()&&!g_upgradeWriting&&!g_upgradeControlling;
}
int UpgradeControllerProbe(){
    int failures=0;const auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    const auto writes=[] {return clears+pointCalls+refreshes+visibility;};
    for(const int ratio:{0,1,2,3,4,99}){
        NativeController();const auto baseline=ControllerBaseline();const auto result=ApplyNativeUpgradedInterface(ratio,true);
        check(result.discovered==57&&result.applied==57&&!result.skipped&&!result.stopped,"fifteen native component kinds discover and dispatch all 57 verified controls");
        const bool wide=ratio==3||ratio==4;const auto command=Object(54),item=Object(48),mini=Memory::Value<uintptr_t>(root+0x408);
        const auto commandModel=reinterpret_cast<uintptr_t>(controllerModels[0].data())+0x64;
        check(Memory::Value<float>(command+0x58)==FloatBits(wide?0x3CA3D70A:0x3CE147AE)&&
            VisualRead(commandModel)[0]==FloatBits(wide?0x3F07AE14:0x3F39999A)&&
            Memory::Value<float>(reinterpret_cast<uintptr_t>(controllerCovers[0].data())+0x58)==FloatBits(wide?0x3C23D70A:0x3C4CCCCD)&&
            Memory::Value<float>(mini+0x58)==FloatBits(wide?0x3C449BA6:0x3C83126F),"native ratio mapping preserves independent button width model scale and cover width values");
        const auto itemPoints=UpgradePoints(item),portraitPoints=UpgradePoints(Memory::Value<uintptr_t>(root+0x3F4)+0xB4);
        check(itemPoints[4].present&&itemPoints[4].x==FloatBits(wide?0x3D8B4396:0x3DC7AE14)&&
            portraitPoints[6].relative==Object(90)+0xB4&&portraitPoints[6].x==FloatBits(wide?0x3E9A9FBE:0x3E851EB8),"inventory and portrait use original field identities and separate native relative bodies");
        const auto firstMenu=UpgradePoints(Object(66));
        check(firstMenu[0].relative==root+0xB4&&firstMenu[0].x==FloatBits(wide?0x3E43D70A:0x3DCCCCCD)&&
            Memory::Value<float>(Object(67)+0x58)==FloatBits(wide?0x3D3851EC:0x3D83126F),"upper menu child order matches original native named fields rather than sorted offsets");
        const auto before=writes();const auto again=ApplyNativeUpgradedInterface(ratio,true);
        check(again.applied==57&&!again.stopped&&writes()==before,"unchanged full upgraded pass performs no additional native calls");
        Leaving();check(ControllerRestored(baseline),"full upgraded leave restores all anchors widths matrices covers and visibility snapshots");
    }
    NativeController();auto baseline=ControllerBaseline();ApplyNativeUpgradedInterface(3,true);
    const auto standard=ApplyNativeUpgradedInterface(3,false);
    check(standard.applied==57&&!standard.stopped&&UpgradePoints(Object(48))==baseline[26].frame.original,"switching to standard layout restores item geometry through the same owner");
    Leaving();check(ControllerRestored(baseline),"upgraded standard leave sequence never recaptures edited geometry as baseline");
    NativeController();baseline=ControllerBaseline();ApplyNativeUpgradedInterface(2,true);
    std::swap(inventoryPairs[0],inventoryPairs[3]);std::swap(commandButtons[0],commandButtons[3]);
    const auto reordered=ApplyNativeUpgradedInterface(4,true);
    check(reordered.applied==57&&!reordered.stopped&&UpgradePoints(Object(48))[4].x==FloatBits(0x3CAE147B)+FloatBits(0x3D8B4396),"reordered inventory is positioned by current index while retaining object restoration ownership");
    Leaving();check(ControllerRestored(baseline),"command and inventory reorder retain each live object original state");
    for(const auto action:{120,121,122,125,1,11,15,115,123,124}){
        NativeController();baseline=ControllerBaseline();callback=action;callbackPhase=2;
        callbackBody=action==122||action==125?Object(66):Object(54);const auto result=ApplyNativeUpgradedInterface(1,true);callbackBody=0;
        if(action==120)check(result.applied==57&&!result.stopped&&!reentrantMutations,"nested full controller standard pulse and HUD toggle are blocked throughout native dispatch");
        else check(result.stopped&&result.applied<57,"native callback reorder retirement map exit or settings change cancels remaining controller writes");
        if(action==123)check(VisualRead(reinterpret_cast<uintptr_t>(controllerModels[0].data())+0x64)==VisualIdentity()&&
            Memory::Value<float>(reinterpret_cast<uintptr_t>(controllerCovers[0].data())+0x58)==.015625f,
            "root body replacement cancels remaining subcomponents of the current element immediately");
        if(action==125)check(!g_layout.count(unsigned(Object(66)))&&!g_layout.count(unsigned(Object(67))),
            "native menu retirement discards its child owners and prevents remaining child writes");
        if(action==123)Memory::Write(root+0xB4,g_image.Address(0x98C4D4));
        g_settings.InterfaceModification=true;Leaving();
        if(action==120||action==121||action==122||action==1||action==11||action==123||action==124)
            check(ControllerRestored(baseline),"controller cancellation restores every still-live owned element without retaining a stale pass guard");
    }
    NativeController();baseline=ControllerBaseline();g_settings.InterfaceMinimap=g_settings.InterfacePeonBar=g_settings.InterfaceTimeOfDay=false;
    g_settings.InterfacePortrait=g_settings.InterfaceAbilityBar=g_settings.InterfaceItemBar=g_settings.InterfaceMinimapButtons=g_settings.InterfaceUpperMenuBar=false;
    const auto hidden=ApplyNativeUpgradedInterface(1,true);bool shown=true;Visible(Describe(Memory::Value<uintptr_t>(root+0x3C0)),shown);
    check(hidden.applied==57&&!hidden.stopped&&!shown&&UpgradePoints(Object(48))[4].x==2.f&&
        UpgradePoints(Memory::Value<uintptr_t>(root+0x3F4)+0xB4)[6].relative==Memory::Value<uintptr_t>(root+0x428),"all existing visibility gates retain original hide and offscreen semantics in upgraded layout");
    Leaving();check(ControllerRestored(baseline),"hidden upgraded controls and parent menu policy restore together");
    for(const auto action:{120,1,11}){
        NativeController();baseline=ControllerBaseline();g_settings.InterfaceUpperMenuBar=false;
        callback=action;callbackPhase=3;callbackBody=Memory::Value<uintptr_t>(root+0x3D0);
        const auto result=ApplyNativeUpgradedInterface(1,true);callbackBody=0;
        if(action==120)check(result.applied==57&&!result.stopped&&!reentrantMutations,
            "controller guard also blocks reentry during the shared parent visibility policy before geometry starts");
        else check(result.stopped&&!result.discovered&&g_layout.empty(),
            "map transitions during parent visibility policy cancel geometry discovery before any layout snapshot is acquired");
        Leaving();check(ControllerRestored(baseline),"policy callback cancellation preserves parent and element restoration baselines");
    }
    NativeController();ApplyNativeUpgradedInterface(1,true);const auto menuFirst=Object(66);
    Memory::Write(menuFirst+0x58,.777f);const auto foreignMenu=ApplyNativeUpgradedInterface(4,true);Leaving();
    check(foreignMenu.applied==57&&Memory::Value<float>(menuFirst+0x58)==.777f,
        "foreign menu width edits retain control across ratio changes and leave restoration");
    NativeController();ApplyNativeUpgradedInterface(1,true);const auto originalRecord=g_layout.find(unsigned(Object(54)))->second;
    const auto command=Memory::Value<uintptr_t>(root+0x3C8);Memory::Write(command+0x128,97u);
    const auto badList=ApplyNativeUpgradedInterface(4,true);
    check(badList.skipped&&g_layout.find(unsigned(Object(54)))->second.frame.generation==originalRecord.frame.generation,
        "temporarily invalid command metadata preserves live restoration baselines");
    Memory::Write(command+0x128,4u);ApplyNativeUpgradedInterface(4,true);Leaving();
    check(Memory::Value<float>(Object(54)+0x58)==FloatBits(0x3D1BA5E3),"valid command recovery restores original width rather than its previously edited value");
    NativeController();const auto right=Memory::Value<uintptr_t>(root+0x3E8);Memory::Write(right,g_image.Address(0x95C8A4));
    const auto wrong=ApplyNativeUpgradedInterface(1,true);
    check(wrong.applied==56&&wrong.skipped==1&&!wrong.stopped&&!g_layout.count(0x3E8),"unsupported console class is skipped while independent verified controls still apply");Leaving();
    NativeController();Memory::Write(root+0x3E8,Memory::Value<uintptr_t>(root+0x3E4));const auto duplicate=ApplyNativeUpgradedInterface(1,true);
    check(duplicate.applied==56&&duplicate.skipped==1&&!g_layout.count(0x3E8),"aliased native root fields cannot create two restoration owners for one component");Leaving();
    for(unsigned gate=0;gate<4;++gate){NativeController();const auto before=writes();
        if(gate==0)g_settings.InterfaceModification=false;if(gate==1)g_hidden=true;if(gate==2)g_active=false;if(gate==3)inGame=false;
        const auto result=ApplyNativeUpgradedInterface(1,true);check(!result.applied&&writes()==before,"master inactive out-of-game and hidden gates prevent upgraded native writes");
        g_hidden=false;inGame=true;Leaving();}
    NativeController();baseline=ControllerBaseline();ApplyNativeUpgradedInterface(1,true);g_settings.InterfaceModification=false;
    const auto disabled=ApplyNativeUpgradedInterface(4,true);
    check(!disabled.applied&&ControllerRestored(baseline),"disabling the master setting restores upgraded geometry and standard visibility from shared snapshots");Leaving();
    NativeController();const auto beforeThread=writes();DWORD threadResult=1;
    const auto thread=CreateThread(nullptr,0,ControllerForeignThread,nullptr,0,nullptr);
    if(thread){WaitForSingleObject(thread,10000);GetExitCodeThread(thread,&threadResult);CloseHandle(thread);}
    check(thread&&threadResult==0&&writes()==beforeThread&&g_layout.empty(),"foreign-thread controller entry cannot discover snapshot or mutate native UI controls");Leaving();
    bool cycles=true;for(unsigned i=0;i<128;++i){NativeController();const auto old=ControllerBaseline();
        const auto result=ApplyNativeUpgradedInterface(int(i%6),true);Leaving();cycles=cycles&&result.applied==57&&ControllerRestored(old);}
    check(cycles,"128 full native controller cycles preserve independent original geometry and release all ownership");
    return failures;
}

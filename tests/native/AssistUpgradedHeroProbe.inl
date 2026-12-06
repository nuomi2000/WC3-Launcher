// Actual native class/field identities, first-party objects and callbacks only.
void HeroUpgradeCallback(int action,uintptr_t body){
    if(action==130)WfeSourceLayoutLifetime::Notify(Memory::Value<uintptr_t>(root+0x3DC));
    if(action==131)WfeSourceLayoutLifetime::Notify(Object(70));
    if(action==132)WfeSourceLayoutLifetime::Notify(reinterpret_cast<uintptr_t>(controllerHeroSprites[0].data())+0xB4);
    if(action==133)std::swap(heroButtons[0],heroButtons[3]);
    if(action==134)WfeSourceLayoutLifetime::Notify(body);
    if(action==135)Memory::Write(body+0x6C,Object(71));
    if(action==136){const auto before=clears+pointCalls+refreshes+visibility;Pulse();Toggle();ApplyNativeUpgradedInterface(4,true);
        reentrantMutations+=clears+pointCalls+refreshes+visibility-before;}
    if(action==137){Leaving();Entered();}
    if(action==138)heroRows[0].count=2;
}
int UpgradeHeroProbe(){
    int failures=0;const auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    for(const int ratio:{0,1,2,3,4,99}){
        NativeController();const auto old=ControllerBaseline();const auto result=ApplyNativeUpgradedInterface(ratio,true);const bool wide=ratio==3||ratio==4;
        bool geometry=true,states=true;
        for(unsigned i=0;i<7;++i){const auto hero=Object(70+i),sprite=reinterpret_cast<uintptr_t>(controllerHeroSprites[i].data());
            geometry=geometry&&Memory::Value<float>(hero+0x58)==FloatBits(wide?0x3CA3D70A:0x3CE147AE)&&
                Memory::Value<float>(reinterpret_cast<uintptr_t>(controllerHeroStatus[i*2].data())+0x58)==FloatBits(wide?0x3CA3D70A:0x3CE147AE)&&
                Memory::Value<float>(reinterpret_cast<uintptr_t>(controllerHeroStatus[i*2+1].data())+0x58)==FloatBits(wide?0x3CA3D70A:0x3CE147AE)&&
                Memory::Value<float>(reinterpret_cast<uintptr_t>(controllerHeroCovers[i].data())+0x58)==FloatBits(wide?0x3C23D70A:0x3C4CCCCD)&&
                VisualRead(reinterpret_cast<uintptr_t>(controllerHeroModels[i].data())+0x64)[0]==FloatBits(wide?0x3F07AE14:0x3F39999A);
            states=states&&Memory::Value<uint32_t>(hero+0x1D4)==i%2&&Memory::Value<uint32_t>(sprite+0xB0)==(i%2?0u:1u);
        }
        check(result.applied==57&&geometry,"all seven native hero buttons both stat bars covers and indicator models use independent original aspect values");
        check(states,"upgraded geometry preserves native hero indicator state caches and conditional visibility");
        ApplyNativeUpgradedInterface(ratio,false);bool standard=true;
        for(unsigned i=0;i<7;++i)standard=standard&&Memory::Value<float>(Object(70+i)+0x58)==FloatBits(0x3D1BA5E3)&&
            VisualRead(reinterpret_cast<uintptr_t>(controllerHeroModels[i].data())+0x64)==VisualIdentity();
        check(standard,"standard hero transition restores original fixed icon widths and unit model scale without changing anchors");
        Leaving();check(ControllerRestored(old),"hero geometry and inherited controller snapshots restore together across native layout transitions");
    }
    NativeController();const auto grid=Memory::Value<uintptr_t>(root+0x3DC);
    for(const auto mutation:{0u,1u,2u,3u}){
        const auto savedRows=Memory::Value<uint32_t>(grid+0x124),savedColumns=Memory::Value<uint32_t>(grid+0x128);
        const auto savedCount=heroRows[0].count,savedButton=heroButtons[1];
        if(mutation==0)Memory::Write(grid+0x124,33u);if(mutation==1)Memory::Write(grid+0x128,33u);
        if(mutation==2)heroRows[0].count=2;if(mutation==3)heroButtons[1]=heroButtons[0];
        check(!HeroItems(root).valid,"native hero discovery rejects oversized metadata mismatched rows and duplicated children");
        Memory::Write(grid+0x124,savedRows);Memory::Write(grid+0x128,savedColumns);heroRows[0].count=savedCount;heroButtons[1]=savedButton;
    }
    Leaving();
    NativeController();auto old=ControllerBaseline();g_settings.InterfaceHeroBar=false;const auto hidden=ApplyNativeUpgradedInterface(1,true);
    bool geometryKept=true,indicatorsHidden=true;
    for(unsigned i=0;i<7;++i){geometryKept=geometryKept&&Memory::Value<float>(Object(70+i)+0x58)==FloatBits(0x3D1BA5E3)&&
        VisualRead(reinterpret_cast<uintptr_t>(controllerHeroModels[i].data())+0x64)==VisualIdentity();
        indicatorsHidden=indicatorsHidden&&(Memory::Value<uint32_t>(reinterpret_cast<uintptr_t>(controllerHeroSprites[i].data())+0xB0)&1u);}
    check(hidden.applied==57&&geometryKept&&indicatorsHidden,"hidden hero bar keeps child geometry and lets native parent policy hide every indicator");
    Leaving();check(ControllerRestored(old),"native hero parent restoration recovers each original conditional indicator visibility");
    NativeController();old=ControllerBaseline();ApplyNativeUpgradedInterface(1,true);std::swap(heroButtons[0],heroButtons[3]);
    const auto reordered=ApplyNativeUpgradedInterface(4,true);Leaving();
    check(reordered.applied==57&&ControllerRestored(old),"hero row reorder keeps button stat-bar and model baselines attached to native object identity");
    NativeController();const auto detached=reinterpret_cast<uintptr_t>(controllerHeroStatus[0].data());Memory::Write(detached+0x6C,Object(71));
    const auto invalidChild=ApplyNativeUpgradedInterface(1,true);
    check(invalidChild.applied==56&&invalidChild.skipped==1&&!g_layout.count(unsigned(detached))&&Memory::Value<float>(detached+0x58)==FloatBits(0x3D1BA5E3),
        "a stat bar assigned to a different hero parent is rejected before its width is touched");Leaving();
    NativeController();old=ControllerBaseline();Memory::Write(Object(70)+0x1D8,uintptr_t{});
    const auto lazy=ApplyNativeUpgradedInterface(1,true);
    check(lazy.applied==57&&Memory::Value<float>(Object(70)+0x58)==FloatBits(0x3CE147AE),"lazy missing hero indicator model permits independent icon stat-bar and cover updates");Leaving();
    NativeController();old=ControllerBaseline();const auto sprite=reinterpret_cast<uintptr_t>(controllerHeroSprites[0].data());
    Memory::Write(sprite,g_image.Address(0x95A760));const auto malformed=ApplyNativeUpgradedInterface(1,true);
    check(malformed.applied==56&&malformed.skipped==1&&Memory::Value<float>(Object(70)+0x58)==FloatBits(0x3D1BA5E3)&&
        Memory::Value<float>(reinterpret_cast<uintptr_t>(controllerHeroCovers[0].data())+0x58)==.015625f,
        "non-null malformed hero indicator fails the complete preflight before icon or cover writes");Leaving();
    NativeController();controllerHeroEntries[1]=controllerHeroEntries[0];const auto alias=ApplyNativeUpgradedInterface(1,true);
    check(alias.applied==56&&alias.skipped==1&&VisualRead(reinterpret_cast<uintptr_t>(controllerHeroModels[0].data())+0x64)[0]==FloatBits(0x3F39999A),
        "two hero sprites sharing a model cannot acquire two owners or scale the same matrix twice");Leaving();
    check(VisualRead(reinterpret_cast<uintptr_t>(controllerHeroModels[0].data())+0x64)==VisualIdentity(),
        "shared model rejection retains exactly one original matrix for leave restoration");
    NativeController();controllerEntries[1]=controllerEntries[0];const auto commandAlias=ApplyNativeUpgradedInterface(1,true);Leaving();
    check(commandAlias.applied==56&&commandAlias.skipped==1&&VisualRead(reinterpret_cast<uintptr_t>(controllerModels[0].data())+0x64)==VisualIdentity(),
        "shared-model ownership protection also covers two original command buttons");
    NativeController();controllerHeroEntries[0]=controllerEntries[0];const auto crossAlias=ApplyNativeUpgradedInterface(1,true);
    check(crossAlias.applied==56&&crossAlias.skipped==1&&Memory::Value<float>(Object(70)+0x58)==FloatBits(0x3D1BA5E3)&&
        VisualRead(reinterpret_cast<uintptr_t>(controllerModels[0].data())+0x64)[0]==FloatBits(0x3F39999A),
        "shared-model protection applies across command and hero families before any second-parent geometry write");Leaving();
    NativeController();const auto stat=reinterpret_cast<uintptr_t>(controllerHeroStatus[0].data());ApplyNativeUpgradedInterface(1,true);
    Memory::Write(stat+0x58,.777f);const auto foreign=ApplyNativeUpgradedInterface(4,true);Leaving();
    check(foreign.applied==57&&Memory::Value<float>(stat+0x58)==.777f,"foreign hero stat-bar widths retain control across aspect transitions and leave");
    for(const auto action:{130,131,132,133,134,135,136,137,138}){
        NativeController();old=ControllerBaseline();callback=action;callbackPhase=2;
        callbackBody=action==134||action==135?reinterpret_cast<uintptr_t>(controllerHeroStatus[0].data()):Object(70);
        const auto result=ApplyNativeUpgradedInterface(1,true);callbackBody=0;
        if(action==136)check(result.applied==57&&!result.stopped&&!reentrantMutations,"hero geometry callbacks block nested controller standard pulse and HUD utility writes");
        else check(result.stopped&&Memory::Value<float>(Object(71)+0x58)==FloatBits(0x3D1BA5E3),
            "hero parent child retirement row reorder and live parent replacement stop the rest of the native pass");
        if(action==138)heroRows[0].count=1;
        Leaving();if(action==132||action==133||action==136||action==137||action==138)
            check(ControllerRestored(old),"hero callback cancellation restores still-live native geometry and releases map owners");
    }
    return failures;
}

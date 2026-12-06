// Original Game/WFE code is never executed. Native layouts use independent
// fixture identities and all callbacks are the first-party Interface fixture.
std::array<uintptr_t,0x200/4> visualModel{},visualReplacement{};
uintptr_t visualEntry=0,visualSecondEntry=0,visualRetiredCover=0,visualRetiredSprite=0;
LayoutRecord visualNestedRecord{};UP::Plan visualNestedPlan{};
void VisualCallback(int action,uintptr_t body){
    if(action==110||action==111){const auto target=action==110?Object(94):Object(96)+0xB4;
        const auto type=Memory::Value<uintptr_t>(target);WfeSourceLayoutLifetime::Notify(target);Memory::Write(target,type);}
    if(action==112)visualEntry=reinterpret_cast<uintptr_t>(visualReplacement.data());
    if(action==113)Memory::Write(body+0x58,.777f);
    if(action==114){const auto before=clears+pointCalls+refreshes+visibility;Pulse();Toggle();ApplyNativeUpgradedElement(visualNestedRecord,visualNestedPlan);reentrantMutations+=clears+pointCalls+refreshes+visibility-before;}
    if(action==115)WfeSourceLayoutLifetime::Notify(Memory::Value<uintptr_t>(root+0x3C8));
    if(action==116){auto changed=WfeSourceModel::Matrix{{.42f,0,0,0,1,0,0,0,1}};Memory::Write(reinterpret_cast<uintptr_t>(visualModel.data())+0x64,changed);Leaving();}
    if(action==117){WfeSourceLayoutLifetime::Notify(visualRetiredCover);WfeSourceLayoutLifetime::Notify(visualRetiredSprite);}
}
WfeSourceModel::Matrix VisualIdentity(){return {{1,0,0,0,1,0,0,0,1}};}
uintptr_t VisualMatrix(unsigned type=0){return reinterpret_cast<uintptr_t>(visualModel.data())+(type<2?0x64:0x108);}
WfeSourceModel::Matrix VisualRead(uintptr_t address){WfeSourceModel::Matrix value{};Memory::Read(address,value);return value;}
LayoutRecord NativeVisual(bool button=false,unsigned type=0,bool command=false){
    if(button)NativeCommandUi();else NativeUpgrade();
    g_layoutUi=root;g_settings={};g_settings.InterfaceModification=true;
    const std::array<unsigned,4> types{{0x9646F4,0x9648D4,0x9647BC,0x96485C}};
    visualModel={};visualReplacement={};visualModel[0]=g_image.Address(types[type]);visualEntry=reinterpret_cast<uintptr_t>(visualModel.data());
    const auto clock=Memory::Value<uintptr_t>(root+0x3F8),object=button?Object(command?54:48):clock;
    const auto sprite=button?Object(96):object;
    if(button){
        const auto cover=Object(94);bodies[94]=cover;Memory::Write(cover,g_image.Address(0x95C8A4));Memory::Write(cover+0x44,uintptr_t{});
        Memory::Write(cover+4,9u);Memory::Write(cover+0x6C,object);Memory::Write(cover+0x90,1u);Memory::Write(cover+0x94,1u);
        Memory::Write(cover+0x58,.015625f);Clear(cover,0,0);Memory::Write(object+0x194,cover);
        bodies[96]=sprite+0xB4;Memory::Write(sprite,g_image.Address(0x95A8A4));Memory::Write(sprite+0x44,sprite);
        Memory::Write(sprite+0xB4,g_image.Address(0x95A994));Memory::Write(sprite+0xB8,9u);Memory::Write(sprite+0xB0,0u);
        Clear(sprite+0xB4,0,0);Memory::Write(object+0x1A8,sprite);
        Memory::Write(g_image.Address(0x95A8A4+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(0x95A8A4+0xD4),g_image.Address(0xA3BA0));
    }
    Memory::Write(sprite+0x174,1u);Memory::Write(sprite+0x178,reinterpret_cast<uintptr_t>(&visualEntry));
    Memory::Write(VisualMatrix(type),VisualIdentity());
    LayoutRecord r;r.slot=button?unsigned(object):0x3F8;r.frame=Describe(object);r.frame.generation=++g_generation;
    if(button){r.parent=command?Memory::Value<uintptr_t>(root+0x3C8):InventoryParent(root);r.parentBody=r.parent;r.ancestor=command?0:CoverParent(root);}
    g_layout[r.slot]=r;clears=refreshes=pointCalls=visibility=reentrantMutations=0;return r;
}
int UpgradeVisualProbe(){
    int failures=0;const auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    for(unsigned type=0;type<4;++type){
        auto r=NativeVisual(false,type);UP::Plan p;p.modelXScale={UP::Scalar::Set,.75f};
        auto expected=VisualIdentity();expected[0]=.75f;
        check(ApplyNativeUpgradedElement(r,p)&&VisualRead(VisualMatrix(type))==expected,"all four original sprite classes use the native first-array-element model and X matrix");
        const auto before=refreshes+visibility+clears+pointCalls;
        check(ApplyNativeUpgradedElement(r,p)&&VisualRead(VisualMatrix(type))==expected&&before==refreshes+visibility+clears+pointCalls,"repeated model scaling is idempotent without native refresh callbacks");
        p.modelXScale.value=.55f;expected[0]=.55f;
        check(ApplyNativeUpgradedElement(r,p)&&VisualRead(VisualMatrix(type))==expected,"ratio change reconstructs from the owned baseline instead of multiplying the previous scale");
        Leaving();check(VisualRead(VisualMatrix(type))==VisualIdentity()&&g_layout.empty(),"map leave restores a live owned model matrix exactly");
    }
    auto r=NativeVisual();UP::Plan p;p.modelXScale={UP::Scalar::Set,.75f};ApplyNativeUpgradedElement(r,p);
    auto foreign=VisualIdentity();foreign[0]=.42f;Memory::Write(VisualMatrix(),foreign);Leaving();
    check(VisualRead(VisualMatrix())==foreign,"map leave preserves an animated or competing matrix changed after the last write");
    r=NativeVisual(true);UP::Build({UP::Element::ItemButton,1,true,true,0,6},p);
    const auto width=Memory::Value<float>(r.frame.body+0x58);const auto cover=Object(94);const auto anchors=UpgradePoints(r.frame.body);
    check(ApplyNativeUpgradedElement(r,p)&&Memory::Value<float>(r.frame.body+0x58)==p.width.value&&Memory::Value<float>(cover+0x58)==.0125f,"full item plan applies icon dimensions and independent native cover width together");
    Leaving();check(Memory::Value<float>(r.frame.body+0x58)==width&&Memory::Value<float>(cover+0x58)==.015625f&&UpgradePoints(r.frame.body)==anchors,"full item plan restores width cover and native anchors independently");
    for(int ratio:{1,2,3,4}){
        r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,ratio,true,true,0,12},p);
        auto expected=VisualIdentity();expected[0]=ratio<3?.725f:.53f;
        check(CommandItems(root).valid&&CommandItems(root).buttons.size()==12&&ApplyNativeUpgradedElement(r,p)&&
            VisualRead(VisualMatrix())==expected&&Memory::Value<float>(Object(94)+0x58)==(ratio<3?.0125f:.01f),"native command rows apply the original four-ratio icon model and cover sizes");
        Leaving();check(VisualRead(VisualMatrix())==VisualIdentity()&&Memory::Value<float>(Object(94)+0x58)==.015625f,"command button components restore through the shared layout owner");
    }
    for(auto slot:{0x3C0u,0x3E0u,0x3F8u}){
        NativeUpgrade();r=UpgradeRecord(slot);p={};p.visibility=UP::Visibility::Hide;
        bool shown=true;
        check(ApplyNativeUpgradedElement(r,p)&&Visible(r.frame,shown)&&!shown,"full upgraded visibility uses the native frame or simple-frame methods");
        Leaving();check(Visible(r.frame,shown)&&shown&&g_policy.empty(),"visibility uses the existing policy snapshot and restores on map leave");
    }
    for(unsigned bad=0;bad<13;++bad){
        r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);
        const auto native=UpgradePoints(r.frame.body);const auto initialWidth=Memory::Value<float>(r.frame.body+0x58);
        if(bad==0)p.modelXScale.value=std::numeric_limits<float>::quiet_NaN();
        if(bad==1)p.coverWidth.value=0;
        if(bad==2)p.visibility=static_cast<UP::Visibility>(255);
        if(bad==3)Memory::Write(Object(96),g_image.Address(0x95B050));
        if(bad==4)Memory::Write(Object(96)+0xB4,g_image.Address(0x95C850));
        if(bad==5)Memory::Write(Object(96)+0x178,uintptr_t{});
        if(bad==6)visualEntry=visualModel[0]; // The rejected old extra-indirection layout.
        if(bad==7)Memory::Write(Object(94),g_image.Address(0x98F6A8));
        if(bad==8)Memory::Write(Object(94)+0x6C,Object(55));
        if(bad==9)Memory::Write(Object(94)+0x58,std::numeric_limits<float>::infinity());
        if(bad==10){auto invalid=VisualIdentity();invalid[6]=2;Memory::Write(VisualMatrix(),invalid);}
        if(bad==11)p.modelXScale.action=static_cast<UP::Scalar>(255);
        if(bad==12)p.coverWidth.action=static_cast<UP::Scalar>(255);
        const auto matrix=VisualRead(VisualMatrix());
        check(!ApplyNativeUpgradedElement(r,p)&&!clears&&!refreshes&&!pointCalls&&!visibility&&
            Memory::Value<float>(r.frame.body+0x58)==initialWidth&&UpgradePoints(r.frame.body)==native&&VisualRead(VisualMatrix())==matrix,
            "malformed visual components reject the entire plan before any 2-D mutation");Leaving();
    }
    for(unsigned bad=0;bad<7;++bad){
        r=NativeVisual(true,0,true);p={};p.width={UP::Scalar::Set,.02f};
        const auto command=Memory::Value<uintptr_t>(root+0x3C8),width=Memory::Value<uint32_t>(r.frame.body+0x58);
        if(bad==0)Memory::Write(command+0x124,97u);
        if(bad==1)Memory::Write(command+0x128,0u);
        if(bad==2)commandRows[0].count=3;
        if(bad==3)commandButtons[1]=commandButtons[0];
        if(bad==4)Memory::Write(command+0x154,uintptr_t{});
        if(bad==5)Memory::Write(Object(54)+0x6C,Object(46));
        if(bad==6)Memory::Write(Object(55),g_image.Address(0x95C8A4));
        check(!CommandItems(root).valid&&!ApplyNativeUpgradedElement(r,p)&&!refreshes&&Memory::Value<uint32_t>(r.frame.body+0x58)==width,
            "invalid command grid dimensions rows membership duplicates or button classes reject pointer-keyed writes");Leaving();
    }
    r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);
    Memory::Write(r.frame.object+0x1A8,uintptr_t{});Memory::Write(r.frame.object+0x194,uintptr_t{});
    check(ApplyNativeUpgradedElement(r,p)&&Memory::Value<float>(r.frame.body+0x58)==.0275f&&!r.model.owned&&!r.cover.owned,"lazy absent native components allow safe icon layout and remain unowned");
    Memory::Write(r.frame.object+0x1A8,Object(96));Memory::Write(r.frame.object+0x194,Object(94));
    auto expected=VisualIdentity();expected[0]=.725f;
    check(ApplyNativeUpgradedElement(r,p)&&VisualRead(VisualMatrix())==expected&&r.cover.owned,"components created later are discovered and acquire fresh original snapshots");Leaving();
    r=NativeVisual(true,0,true);p={};p.coverWidth={UP::Scalar::Set,.015625f};
    check(ApplyNativeUpgradedElement(r,p)&&!r.cover.owned,"equal cover width does not claim ownership");
    Memory::Write(Object(94)+0x58,.07f);p.coverWidth.value=.0125f;ApplyNativeUpgradedElement(r,p);Leaving();
    check(Memory::Value<float>(Object(94)+0x58)==.07f,"first actual cover write captures the latest native baseline after an earlier no-op");
    r=NativeVisual();p={};p.modelXScale={UP::Scalar::Set,1};
    check(ApplyNativeUpgradedElement(r,p)&&!r.model.owned,"equal model transform does not claim ownership");
    foreign=VisualIdentity();foreign[0]=.41f;Memory::Write(VisualMatrix(),foreign);p.modelXScale.value=.75f;
    ApplyNativeUpgradedElement(r,p);Leaving();check(VisualRead(VisualMatrix())==foreign,"first actual model write restores the latest native baseline after an earlier no-op");
    for(int action:{1,3,4,9,11,15,110,111,114,115,116}){
        r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);
        visualNestedRecord=r;visualNestedPlan=p;callback=action;callbackPhase=2;callbackBody=Object(94);
        const bool applied=ApplyNativeUpgradedElement(r,p);
        bool ok=(action==4||action==114)?applied&&!reentrantMutations:!applied;
        if(action==1||action==11||action==15||action==115)ok=ok&&g_layout.empty();
        if(action==110)ok=ok&&g_layout.count(r.slot)&&!g_layout.at(r.slot).cover.owned;
        if(action==111)ok=ok&&g_layout.count(r.slot)&&!g_layout.at(r.slot).model.owned;
        if(action==116){foreign=VisualIdentity();foreign[0]=.42f;ok=ok&&VisualRead(VisualMatrix())==foreign;}
        check(ok&&!g_upgradeWriting,"cover refresh stops safely on map change root loss retire reuse and blocks nested interface writes");Leaving();
    }
    r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);
    callback=113;callbackPhase=2;callbackBody=Object(94);ApplyNativeUpgradedElement(r,p);Leaving();
    check(Memory::Value<float>(Object(94)+0x58)==.777f&&VisualRead(VisualMatrix())==VisualIdentity(),"foreign cover width survives teardown while independently owned model scale restores");
    r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);
    visualReplacement[0]=visualModel[0];const auto replacement=reinterpret_cast<uintptr_t>(visualReplacement.data())+0x64;Memory::Write(replacement,VisualIdentity());
    callback=112;callbackPhase=2;callbackBody=Object(94);ApplyNativeUpgradedElement(r,p);Leaving();
    check(VisualRead(replacement)==VisualIdentity()&&VisualRead(VisualMatrix())[0]==.725f,"replaced model pointer never receives the retired model's original matrix during teardown");
    for(int action:{1,3,9,11,15,114}){
        r=NativeVisual();p={};p.modelXScale={UP::Scalar::Set,.75f};p.visibility=UP::Visibility::Hide;
        visualNestedRecord=r;visualNestedPlan=p;callback=action;callbackPhase=3;callbackBody=r.frame.body;
        const bool applied=ApplyNativeUpgradedElement(r,p);
        check((action==114?applied&&!reentrantMutations:!applied)&&!g_upgradeWriting,"native visibility callback cancels writes after lifecycle changes and rejects full-adapter reentry");Leaving();
    }
    r=NativeVisual();p={};p.visibility=UP::Visibility::Hide;ApplyNativeUpgradedElement(r,p);
    Memory::Write(r.frame.object+0xB0,0u);ApplyNativeUpgradedElement(r,p);Leaving();bool visible=false;
    check(Visible(r.frame,visible)&&visible,"a competing visibility edit relinquishes shared policy ownership and survives teardown");
    r=NativeVisual(true,0,true);p={};p.coverWidth={UP::Scalar::Set,.0125f};
    const auto readonly=VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);bool readonlyOk=false;
    if(readonly){std::memcpy(readonly,reinterpret_cast<void*>(Object(94)),0x124);DWORD previous=0;
        if(VirtualProtect(readonly,0x1000,PAGE_READONLY,&previous)){
            Memory::Write(r.frame.object+0x194,reinterpret_cast<uintptr_t>(readonly));readonlyOk=!ApplyNativeUpgradedElement(r,p)&&!refreshes;
            DWORD unused=0;VirtualProtect(readonly,0x1000,previous,&unused);
        }Memory::Write(r.frame.object+0x194,Object(94));VirtualFree(readonly,0,MEM_RELEASE);
    }
    check(readonlyOk,"read-only native cover allocation rejects all writes without changing page protections");Leaving();
    for(unsigned off=0;off<8;++off){
        r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);const auto original=Memory::Value<float>(r.frame.body+0x58);
        const auto thread=g_thread;
        if(off==0)g_settings.InterfaceModification=false;
        if(off==1)g_active=false;
        if(off==2)g_hidden=true;
        if(off==3)inGame=false;
        if(off==4)g_thread=thread+1;
        if(off==5)g_restoringLayout=true;
        if(off==6)g_restoringPolicy=true;
        if(off==7)g_busy=true;
        check(!ApplyNativeUpgradedElement(r,p)&&!refreshes&&!clears&&!pointCalls&&!visibility&&Memory::Value<float>(r.frame.body+0x58)==original&&VisualRead(VisualMatrix())==VisualIdentity(),
            "disabled master inactive map hidden HUD wrong thread and teardown refuse every full-component write");
        g_settings.InterfaceModification=true;g_active=true;g_hidden=false;inGame=true;g_thread=thread;g_restoringLayout=g_restoringPolicy=g_busy=false;Leaving();
    }
    NativeUpgrade();r=UpgradeRecord(0x3E0);p={};p.visibility=UP::Visibility::Show;
    Memory::Write(r.frame.object+0x90,0u);Memory::Write(r.frame.object+0x94,0u);
    check(ApplyNativeUpgradedElement(r,p)&&!visibility&&!g_policy.at(r.slot).owned,"native deferred show does not claim visibility when the requested flag is disabled");
    Memory::Write(r.frame.object+0x90,1u);ApplyNativeUpgradedElement(r,p);Leaving();bool shown=false;
    check(Visible(r.frame,shown)&&!shown,"later successful native show restores the original hidden state rather than a synthetic baseline");
    NativeUpgrade();r=UpgradeRecord(0x3C0);g_settings.InterfaceMinimap=false;ApplyPolicy();p={};p.visibility=UP::Visibility::Show;
    check(ApplyNativeUpgradedElement(r,p)&&Visible(r.frame,shown)&&shown,"upgraded visibility and the existing standard policy share one snapshot owner");Leaving();
    check(Visible(r.frame,shown)&&shown,"shared policy never captures its own standard hide as the restoration baseline");
    r=NativeVisual();p={};p.modelXScale={UP::Scalar::Set,.75f};
    const WfeSourceModel::Matrix rotateX{{1,0,0,0,0,-1,0,1,0}},scaledX{{.75f,0,0,0,0,-1,0,1,0}};
    const std::array<float,3> translation{{123,456,789}};Memory::Write(VisualMatrix(),rotateX);Memory::Write(VisualMatrix()+sizeof(rotateX),translation);
    bool rotated=ApplyNativeUpgradedElement(r,p);const auto actual=VisualRead(VisualMatrix());
    for(unsigned i=0;i<actual.size();++i)rotated=rotated&&std::fabs(actual[i]-scaledX[i])<.000001f;
    std::array<float,3> after{};Memory::Read(VisualMatrix()+sizeof(rotateX),after);
    check(rotated&&after==translation,"independent ninety-degree native model vector scales only X and preserves translation fields");Leaving();
    check(VisualRead(VisualMatrix())==rotateX,"nontrivial rotation restores the exact original matrix without Euler rounding");
    r=NativeVisual(true,0,true);UP::Build({UP::Element::AbilityButton,1,true,true,0,12},p);ApplyNativeUpgradedElement(r,p);
    // A second independently owned command button tests teardown's copied
    // record list when an earlier callback retires another live component.
    const auto second=Object(55),secondCover=Object(95),secondSprite=Object(97);
    std::memcpy(reinterpret_cast<void*>(secondCover),reinterpret_cast<void*>(Object(94)),0x124);bodies[95]=secondCover;
    Memory::Write(secondCover+0x6C,second);Memory::Write(secondCover+0x58,.015625f);
    std::memcpy(reinterpret_cast<void*>(secondSprite),reinterpret_cast<void*>(Object(96)),0x1B0);bodies[97]=secondSprite+0xB4;
    Memory::Write(secondSprite+0x44,secondSprite);visualReplacement[0]=visualModel[0];visualSecondEntry=reinterpret_cast<uintptr_t>(visualReplacement.data());
    Memory::Write(visualSecondEntry+0x64,VisualIdentity());Memory::Write(secondSprite+0x178,reinterpret_cast<uintptr_t>(&visualSecondEntry));
    Memory::Write(second+0x194,secondCover);Memory::Write(second+0x1A8,secondSprite);
    LayoutRecord secondRecord;secondRecord.slot=unsigned(second);secondRecord.frame=Describe(second);secondRecord.frame.generation=++g_generation;
    secondRecord.parent=secondRecord.parentBody=Memory::Value<uintptr_t>(root+0x3C8);g_layout[secondRecord.slot]=secondRecord;
    bool acquired=ApplyNativeUpgradedElement(secondRecord,p);
    auto first=g_layout.begin(),other=std::next(first);visualRetiredCover=other->second.cover.frame.body;visualRetiredSprite=other->second.model.target.sprite+0xB4;
    const auto retiredMatrix=other->second.model.target.matrix;
    callback=117;callbackPhase=2;callbackBody=first->second.cover.frame.body;Leaving();
    check(acquired&&g_layout.empty()&&Memory::Value<float>(visualRetiredCover+0x58)==.0125f&&VisualRead(retiredMatrix)[0]==.725f,
        "teardown reloads live ownership after another record retires and reuses cover and sprite addresses");
    for(bool reapply:{false,true}){
        r=NativeVisual();p={};p.modelXScale={UP::Scalar::Set,.75f};ApplyNativeUpgradedElement(r,p);
        visualSecondEntry=visualEntry;Memory::Write(r.frame.object+0x178,reinterpret_cast<uintptr_t>(&visualSecondEntry));
        bool reapplied=true;
        if(reapply){p.modelXScale.value=.55f;reapplied=ApplyNativeUpgradedElement(r,p)&&VisualRead(VisualMatrix())[0]==.55f;}
        Leaving();check(reapplied&&VisualRead(VisualMatrix())==VisualIdentity(),"native model-array relocation preserves the same live model's original matrix with or without another apply");
    }
    r=NativeVisual(true);p={};p.width={UP::Scalar::Set,.02f};p.visibility=UP::Visibility::Hide;
    const auto unsupportedWidth=Memory::Value<float>(r.frame.body+0x58);
    check(!ApplyNativeUpgradedElement(r,p)&&!refreshes&&!visibility&&Memory::Value<float>(r.frame.body+0x58)==unsupportedWidth,
        "unsupported visibility ownership rejects the full plan before a valid width can be partially changed");Leaving();
    bool cycles=true;
    for(unsigned i=0;i<128;++i){r=NativeVisual(true,i%4,true);UP::Build({UP::Element::AbilityButton,int(i%4)+1,true,true,0,12},p);
        cycles=cycles&&ApplyNativeUpgradedElement(r,p);Leaving();cycles=cycles&&g_layout.empty()&&g_policy.empty()&&VisualRead(VisualMatrix(i%4))==VisualIdentity()&&Memory::Value<float>(Object(94)+0x58)==.015625f;}
    check(cycles,"128 map cycles keep model cover policy and 2-D snapshots independent and leave no retained targets");
    return failures;
}

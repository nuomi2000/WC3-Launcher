int BoardUiProbe(){
    int failures=0;const auto check=[&](bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';failures+=!ok;};
    NativeBoards();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceLeaderboard",false},{"InterfaceMultiboard",false}});Pulse();
    bool leaderboard=true,multiboard=true;Visible(Describe(Memory::Value<uintptr_t>(root+0x3A8)),leaderboard);Visible(Describe(Memory::Value<uintptr_t>(root+0x3AC)),multiboard);
    check(!leaderboard,"disabled leaderboard uses its native CFrame visibility path independently of the multiboard");
    check(!multiboard,"disabled multiboard uses its native CFrame visibility path without changing its collapse or utility state");Leaving();
    const auto at=[](uintptr_t body){Anchors points{};ReadPoints(body,points);return points;};
    const auto shown=[](uintptr_t object){bool visible=false;return Visible(Describe(object),visible)&&visible;};
    bool choices=true;
    for(bool master:{false,true})for(bool lead:{false,true})for(bool multi:{false,true}){NativeBoards();
        const auto l=Memory::Value<uintptr_t>(root+0x3A8),m=Memory::Value<uintptr_t>(root+0x3AC);const auto lb=at(l+0xB4),mb=at(m+0xB4);
        g_settings={};g_settings.InterfaceModification=master;g_settings.InterfaceLeaderboard=lead;g_settings.InterfaceMultiboard=multi;Pulse();
        choices=choices&&shown(l)==(!master||lead)&&shown(m)==(!master||multi)&&!Memory::Value<uint32_t>(m+0x1B8)&&!Memory::Value<uint32_t>(root+0x3B0);
        if(!master)choices=choices&&!clears&&!pointCalls&&!visibility;Leaving();
        choices=choices&&shown(l)&&shown(m)&&at(l+0xB4)==lb&&at(m+0xB4)==mb;}
    check(choices,"all eight interface leaderboard and multiboard choices preserve native collapse utility flags and exact map-exit baselines");
    NativeBoards();const auto l=Memory::Value<uintptr_t>(root+0x3A8),m=Memory::Value<uintptr_t>(root+0x3AC);
    Memory::Write(l+0xB0,0xA1u);Memory::Write(m+0xB0,0xA1u);g_settings={};g_settings.InterfaceModification=true;Pulse();
    check(!shown(l)&&!shown(m),"enabled board display never forces a map-hidden native leaderboard or multiboard visible");Leaving();
    bool layout=true;
    for(bool bars:{false,true})for(bool multi:{false,true})for(unsigned state=0;state<2;++state)for(bool modal:{false,true}){NativeBoards();
        const auto lead=Memory::Value<uintptr_t>(root+0x3A8),board=Memory::Value<uintptr_t>(root+0x3AC);Memory::Write(board+0x1B8,state);Memory::Write(root+0x39C,modal?1u:0u);
        g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceBlackBars=bars;g_settings.InterfaceMultiboard=multi;Pulse();
        Anchors expectedMulti{},expectedLeader{};const auto relative=modal?Object(69)+0xB4:bodies[1];const auto relativeVt=Memory::Value<uintptr_t>(relative);
        expectedMulti[2]={true,false,relative,relativeVt,modal?8u:2u,modal?0.f:FloatBits(0x38D1B717),FloatBits(modal?0xBA83126F:bars?0xBB51B717:0xBCC08312)};
        const auto leadRelative=multi?Object(state?67:66)+0xB4:relative;
        expectedLeader[2]={true,false,leadRelative,Memory::Value<uintptr_t>(leadRelative),multi||modal?8u:2u,multi||modal?0.f:FloatBits(0xBBA3D70A),FloatBits(multi?0xBBA3D70A:modal?0xBA83126F:bars?0xBC75C28F:0xBD0F5C29)};
        layout=layout&&at(board+0xB4)==expectedMulti&&at(lead+0xB4)==expectedLeader;Leaving();}
    check(layout,"native board positioning matches original black-bar modal-window and both multiboard-content anchor branches");
    g_boardUpdates={reinterpret_cast<BoardUpdate>(NativeLeaderboardUpdate),reinterpret_cast<BoardUpdate>(NativeMultiboardUpdate)};
    NativeBoards();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceLeaderboard=g_settings.InterfaceMultiboard=false;Pulse();
    boardNativeCalls={};MultiboardHook(root,0,Memory::Value<uintptr_t>(root+0x3AC));
    check(boardNativeCalls[0]==1&&boardNativeCalls[1]==1&&!shown(Memory::Value<uintptr_t>(root+0x3A8))&&!shown(Memory::Value<uintptr_t>(root+0x3AC)),"native multiboard updates forward both original functions once and immediately retain independent display gates");
    Leaving();
    // R-03: Steady-state BoardHook refreshes without structural changes keep the steady HUD cache intact
    {
        NativeBoards();g_settings={};g_settings.InterfaceModification=true;
        const auto steadyMulti=Memory::Value<uintptr_t>(root+0x3AC);
        Pulse();Pulse();
        const bool primed=g_steadyValid;
        const uint64_t hitsBefore=g_steadyHits,fullBefore=g_fullPasses;
        for(unsigned i=0;i<20;++i){
            MultiboardHook(root,0,steadyMulti);
            Pulse();
        }
        const bool steadyPreserved=primed&&g_steadyValid&&(g_steadyHits-hitsBefore)==20&&(g_fullPasses-fullBefore)==0;
        Memory::Write(steadyMulti+0x1B8,1u);
        MultiboardHook(root,0,steadyMulti);
        Pulse();
        const bool collapseDetected=(g_fullPasses-fullBefore)>=1;
        check(steadyPreserved&&collapseDetected,"R-03 BoardHook preserves steady-state pulse cache across content-only multiboard refreshes while still catching collapse changes");
        Leaving();
    }
    bool utilities=true;
    for(bool master:{false,true})for(bool allowed:{false,true}){NativeBoards();g_settings={};g_settings.InterfaceModification=master;g_settings.InterfaceMultiboard=allowed;Pulse();
        const auto board=Memory::Value<uintptr_t>(root+0x3AC);Memory::Write(root+0x3B0,1u);MultiboardHook(root,0,board);Pulse();
        utilities=utilities&&!shown(board)&&Memory::Value<uint32_t>(root+0x3B0)==1;
        Memory::Write(root+0x3B0,0u);MultiboardHook(root,0,board);Pulse();utilities=utilities&&shown(board)==(!master||allowed);
        Memory::Write(board+0x1B8,1u);MultiboardHook(root,0,board);utilities=utilities&&Memory::Value<uint32_t>(board+0x1B8)==1;Leaving();}
    check(utilities,"native utility hide show and collapse updates cooperate with both saved display states without toggling unrelated settings");
    NativeBoards();g_settings={};g_settings.InterfaceModification=true;Pulse();Toggle();const auto wholeBoard=Memory::Value<uintptr_t>(root+0x3AC);
    MultiboardHook(root,0,wholeBoard);const bool wholeHidden=Hidden()&&!shown(wholeBoard)&&at(wholeBoard+0xB4)[0].x==2;
    Memory::Write(root+0x3B0,1u);MultiboardHook(root,0,wholeBoard);Toggle();
    check(wholeHidden&&!Hidden()&&!shown(wholeBoard),"native updates cannot expose boards through whole-HUD hiding and resume the latest native hidden state");Leaving();
    bool callbacks=true;
    for(int action:{1,2,3,4,9,11,12,15})for(unsigned index=0;index<2;++index){NativeBoards();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceLeaderboard=g_settings.InterfaceMultiboard=false;Pulse();
        const auto board=Memory::Value<uintptr_t>(root+(index?0x3AC:0x3A8));callback=action;callbackPhase=4;callbackBody=board+0xB4;epochMutationCount=0;
        BoardHook(index,root,board);
        bool caseOk=true;
        if(action==1||action==11||action==12||action==15)caseOk=caseOk&&g_policy.empty()&&g_layout.empty();
        if(action==2)caseOk=caseOk&&Memory::Value<uintptr_t>(board+0xB4)==0;
        if(action==3)caseOk=caseOk&&root==0;
        if(action==4)caseOk=caseOk&&!reentrantMutations;
        if(action==12)caseOk=caseOk&&epochMutationCount&&clears+pointCalls+refreshes+visibility==boardNativeCompletion;
        caseOk=caseOk&&!g_boardUpdating&&!g_boardCall.ui;
        if(!caseOk)std::cerr<<"Board callback case action="<<action<<" index="<<index<<" policy="<<g_policy.size()<<" layout="<<g_layout.size()<<" mutations="<<clears+pointCalls+refreshes+visibility<<" epochMutations="<<epochMutationCount<<'\n';
        callbacks=callbacks&&caseOk;Leaving();}
    check(callbacks,"board native callbacks stop post-processing after map changes root loss destruction same-address reuse or reentrant source updates");
    bool nested=true;
    for(int action:{20,21})for(int phase=0;phase<3;++phase){NativeBoards();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceBlackBars=false;
        callback=action;callbackPhase=phase;callbackBody=Memory::Value<uintptr_t>(root+0x3A8)+0xB4;Pulse();Pulse();
        Anchors wanted{};wanted[2]={true,false,Object(66)+0xB4,g_image.Address(0x95C850),8,0,FloatBits(0xBBA3D70A)};
        nested=nested&&!g_boardUpdating&&!g_boardCall.ui&&g_layout.count(0x3A8)&&g_layout.count(0x3AC)&&at(Memory::Value<uintptr_t>(root+0x3A8)+0xB4)==wanted;Leaving();}
    check(nested,"native board events inside clear point and refresh callbacks invalidate only affected generations and recover without recursive writes");
    bool visibilityCallbacks=true;
    for(int action:{20,21}){NativeBoards();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceLeaderboard=g_settings.InterfaceMultiboard=false;
        callback=action;callbackPhase=3;callbackBody=Memory::Value<uintptr_t>(root+0x3A8)+0xB4;Pulse();Pulse();
        visibilityCallbacks=visibilityCallbacks&&!shown(Memory::Value<uintptr_t>(root+0x3A8))&&!shown(Memory::Value<uintptr_t>(root+0x3AC))&&!g_boardUpdating;Leaving();}
    check(visibilityCallbacks,"native board updates during visibility callbacks replace the pending policy generation and converge on both saved gates");
    bool retiredRelative=true;
    for(int phase=0;phase<3;++phase){NativeBoards();g_settings={};g_settings.InterfaceModification=true;
        const auto lead=Memory::Value<uintptr_t>(root+0x3A8);callback=22;callbackPhase=phase;callbackBody=lead+0xB4;Pulse();
        retiredRelative=retiredRelative&&g_layout.count(0x3A8)&&g_layout.find(0x3A8)->second.frame.referencesRetired;
        const auto before=clears+pointCalls+refreshes+visibility;Pulse();retiredRelative=retiredRelative&&before==clears+pointCalls+refreshes+visibility;Leaving();}
    check(retiredRelative,"retiring and reusing a multiboard content reference during layout prevents old anchor writes and restoration");
    bool cycles=true;
    for(unsigned i=0;i<128;++i){NativeBoards();g_settings={};g_settings.InterfaceModification=i%5!=0;g_settings.InterfaceLeaderboard=(i&1)!=0;g_settings.InterfaceMultiboard=(i&2)!=0;g_settings.InterfaceBlackBars=(i&4)!=0;Pulse();
        const auto board=Memory::Value<uintptr_t>(root+0x3AC);MultiboardHook(root,0,board);cycles=cycles&&Toggle()&&Toggle();Leaving();cycles=cycles&&g_layout.empty()&&g_policy.empty()&&g_records.empty()&&!g_boardCall.ui&&!g_boardUpdating;}
    check(cycles,"128 board map cycles coordinate saved choices native updates whole-HUD toggles and clean lifetime teardown");
    NativeBoards();g_settings={};g_settings.InterfaceModification=true;Memory::Write(root+0x1AC,uintptr_t{});Pulse();
    check(!shown(Memory::Value<uintptr_t>(root+0x3A8))&&!shown(Memory::Value<uintptr_t>(root+0x3AC)),"board display follows the original GameUI visibility gate rather than showing panels during a native hidden phase");Leaving();
    bool malformed=true;
    for(unsigned bad=0;bad<6;++bad){NativeBoards();const auto lead=Memory::Value<uintptr_t>(root+0x3A8),multi=Memory::Value<uintptr_t>(root+0x3AC);
        if(bad==0)Memory::Write(lead,g_image.Address(0x95B050));
        if(bad==1)Memory::Write(lead+0xB4,g_image.Address(0x95C850));
        if(bad==2)Memory::Write(multi,g_image.Address(0x95B050));
        if(bad==3)Memory::Write(multi+0xB4,g_image.Address(0x95C850));
        if(bad==4)Memory::Write(root+0x3B0,2u);
        if(bad==5){Memory::Write(multi+0x1B8,2u);Memory::Write(multi+0x198,uintptr_t{});Memory::Write(multi+0x1A4,uintptr_t{});}
        const auto beforeLead=at(lead+0xB4),beforeMulti=at(multi+0xB4);g_settings={};g_settings.InterfaceModification=true;Pulse();
        if(bad==0||bad==1||bad==4||bad==5)malformed=malformed&&at(lead+0xB4)==beforeLead;
        if(bad==2||bad==3||bad==4)malformed=malformed&&at(multi+0xB4)==beforeMulti;Leaving();}
    check(malformed,"wrong board classes secondary identities utility flags and content selectors fail closed before unsafe positioning");
    NativeBoards();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceLeaderboard=g_settings.InterfaceMultiboard=false;Pulse();
    const auto foreignLead=Memory::Value<uintptr_t>(root+0x3A8),foreignMulti=Memory::Value<uintptr_t>(root+0x3AC);
    Visibility(Describe(foreignLead).show,foreignLead);Visibility(Describe(foreignMulti).show,foreignMulti);Pulse();Leaving();
    check(shown(foreignLead)&&shown(foreignMulti),"competing leaderboard and multiboard visibility edits yield ownership and remain intact on map exit");
    NativeBoards();g_settings={};g_settings.InterfaceModification=true;Pulse();
    const auto dataBoard=Memory::Value<uintptr_t>(root+0x3AC);const auto preserved=Memory::Value<uint32_t>(dataBoard+0xB0);
    Memory::Write(dataBoard+0x1B8,1u);g_settings.InterfaceMultiboard=false;Pulse();
    check(Memory::Value<uint32_t>(dataBoard+0xB0)==(preserved|1u)&&Memory::Value<uint32_t>(dataBoard+0x1B8)==1,"board display changes only the native visibility bit while retaining unrelated flags and collapsed state");Leaving();
    g_active=false;boardAbiOnly=true;boardNativeCalls={};g_boardUpdates={reinterpret_cast<BoardUpdate>(NativeLeaderboardUpdate),reinterpret_cast<BoardUpdate>(NativeMultiboardUpdate)};
    const auto entryLead=g_boardUpdates[0],entryMulti=g_boardUpdates[1];bool abi=InstallBoardHooks();
    if(abi){for(unsigned i=0;i<10000;++i){uintptr_t stackBefore=0,stackAfter=0;__asm mov stackBefore,esp
            entryLead(0x11110000u+i,0x22220000u+i);abi=abi&&boardSeenUi==0x11110000u+i&&boardSeenObject==0x22220000u+i;
            entryMulti(0x33330000u+i,0x44440000u+i);abi=abi&&boardSeenUi==0x33330000u+i&&boardSeenObject==0x44440000u+i;
            __asm mov stackAfter,esp
            abi=abi&&stackBefore==stackAfter;}
        abi=abi&&boardNativeCalls[0]==10000&&boardNativeCalls[1]==10000;
        if(DetourTransactionBegin()==NO_ERROR){const bool detached=DetourUpdateThread(GetCurrentThread())==NO_ERROR&&
            DetourDetach(reinterpret_cast<PVOID*>(&g_boardUpdates[0]),reinterpret_cast<PVOID>(LeaderboardHook))==NO_ERROR&&
            DetourDetach(reinterpret_cast<PVOID*>(&g_boardUpdates[1]),reinterpret_cast<PVOID>(MultiboardHook))==NO_ERROR;
            if(detached)abi=DetourTransactionCommit()==NO_ERROR&&abi;else{DetourTransactionAbort();abi=false;}}
        else abi=false;}
    boardAbiOnly=false;check(abi,"20000 first-party board detour calls preserve both thiscall UI and stack arguments with ret4 cleanup and detach cleanly");
    check(BoardSignatures(LoadedGame()),"leaderboard multiboard native update ret4 slot-store visibility and class ABI match supplied 1.27a read-only");
    return failures;
}
int CommandUiProbe(){
    int failures=0;const auto check=[&](bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';failures+=!ok;};
    const auto at=[](uintptr_t object){Anchors a{};ReadPoints(object,a);return a;};
    NativeCommandUi();const auto commands=Memory::Value<uintptr_t>(root+0x3C8);const auto baseline=at(commands);
    g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceAbilityBar",false},{"InterfaceItemBar",false}});Pulse();
    Anchors commandHidden{};commandHidden[8]={true,false,root+0xB4,g_image.Address(0x95C850),8,2.f,.002f};
    check(at(commands)==commandHidden,"disabled ability bar uses the original bottom-right offscreen anchor without changing command data or native visibility");
    Anchors textureHidden{};textureHidden[4]={true,false,root+0xB4,g_image.Address(0x95C850),4,2.f,FloatBits(0xBE333333)};
    bool items=at(Object(47))==textureHidden;
    for(unsigned i=0;i<6;++i){Anchors wanted{};wanted[4]={true,false,root+0xB4,g_image.Address(0x95C850),4,2.f,float(6u>>1)*.039f-.32f-float(i>>1)*.039f};items=items&&at(Object(48+i))==wanted;}
    check(items,"disabled item bar relocates its distinct native texture and all six inventory buttons with original paired-row offsets");
    Leaving();check(at(commands)==baseline,"leaving restores the original command-bar baseline");
    bool containers=true;
    for(int action:{14,16}){NativeCommandUi();std::array<Anchors,6> before{};for(unsigned i=0;i<6;++i)before[i]=at(Object(48+i));
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceAbilityBar",false},{"InterfaceItemBar",false}});
        callback=action;callbackPhase=0;callbackBody=Object(47);Pulse();
        for(unsigned i=0;i<6;++i)containers=containers&&at(Object(48+i))==before[i]&&!g_layout.count(unsigned(Object(48+i)));
        Leaving();}
    check(containers,"retiring info or inventory containers during texture layout cancels every pending item-button write");
    NativeCommandUi();const auto visibleOriginal=at(Memory::Value<uintptr_t>(root+0x3C8));g_settings={};g_settings.InterfaceModification=true;Pulse();
    Anchors visibleCommand{};visibleCommand[8]={true,false,root+0xB4,g_image.Address(0x95C850),8,-.0075f,.002f};
    check(at(Memory::Value<uintptr_t>(root+0x3C8))==visibleCommand,"visible ability bar uses the exact original standard bottom-right offsets");Leaving();
    check(at(Memory::Value<uintptr_t>(root+0x3C8))==visibleOriginal,"standard ability positioning restores the pre-feature native baseline");
    bool masterOff=true;
    for(bool ability:{false,true})for(bool item:{false,true}){NativeCommandUi();std::array<Anchors,8> original{};
        original[0]=at(Memory::Value<uintptr_t>(root+0x3C8));for(unsigned i=0;i<7;++i)original[i+1]=at(Object(47+i));
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceAbilityBar",ability},{"InterfaceItemBar",item}});Pulse();
        masterOff=masterOff&&!clears&&!pointCalls&&!refreshes&&!visibility&&g_layout.empty()&&original[0]==at(Memory::Value<uintptr_t>(root+0x3C8));
        for(unsigned i=0;i<7;++i)masterOff=masterOff&&original[i+1]==at(Object(47+i));Leaving();}
    check(masterOff,"disabled interface master preserves all four command and inventory display combinations without native calls");
    NativeCommandUi();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceAbilityBar=g_settings.InterfaceItemBar=false;
    std::array<std::array<uintptr_t,0x800/4>,12> commandData{};for(unsigned i=0;i<12;++i)commandData[i]=objects[54+i];
    std::array<uint32_t,6> allowed{},shown{};std::array<float,6> widths{};
    for(unsigned i=0;i<6;++i){allowed[i]=Memory::Value<uint32_t>(Object(48+i)+0x90);shown[i]=Memory::Value<uint32_t>(Object(48+i)+0x94);widths[i]=Memory::Value<float>(Object(48+i)+0x58);}
    const auto pairs=inventoryPairs;Pulse();bool nativeData=inventoryPairs==pairs;
    for(unsigned i=0;i<12;++i)nativeData=nativeData&&objects[54+i]==commandData[i];
    for(unsigned i=0;i<6;++i)nativeData=nativeData&&Memory::Value<uint32_t>(Object(48+i)+0x90)==allowed[i]&&Memory::Value<uint32_t>(Object(48+i)+0x94)==shown[i]&&Memory::Value<float>(Object(48+i)+0x58)==widths[i];
    check(nativeData&&Memory::Value<uint32_t>(Object(47)+0x7C)==0xF1u,"display-only command layout preserves all twelve command cells inventory IDs sizes allowed flags visibility and texture flags");
    const auto idle=clears+pointCalls+refreshes+visibility;Pulse();check(clears+pointCalls+refreshes+visibility==idle,"unchanged command and item display policy does not repeat native layout calls");
    g_settings.InterfaceModification=false;Pulse();check(at(Memory::Value<uintptr_t>(root+0x3C8))==baseline&&g_layout.empty(),"disabling interface modification restores owned command and inventory positions immediately");Leaving();
    NativeCommandUi();std::array<Anchors,6> itemBaseline{};for(unsigned i=0;i<6;++i)itemBaseline[i]=at(Object(48+i));
    g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;Pulse();std::swap(inventoryPairs[0],inventoryPairs[3]);Pulse();
    bool reordered=true;for(unsigned i=0;i<6;++i){Anchors wanted{};wanted[4]={true,false,root+0xB4,g_image.Address(0x95C850),4,2.f,float(6u>>1)*.039f-.32f-float(i>>1)*.039f};reordered=reordered&&at(inventoryPairs[i].button)==wanted;}
    Leaving();for(unsigned i=0;i<6;++i)reordered=reordered&&at(Object(48+i))==itemBaseline[i];
    check(reordered,"inventory reordering follows button identity and restores each original object instead of a different slot");
    NativeCommandUi();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceAbilityBar=g_settings.InterfaceItemBar=false;Pulse();
    const auto command=Memory::Value<uintptr_t>(root+0x3C8);Clear(command,0,0);AbsoluteCall(command,0,4,.31f,.41f,0);
    Clear(Object(48),0,0);AbsoluteCall(Object(48),0,4,.32f,.42f,0);const auto foreignCommand=at(command),foreignItem=at(Object(48));Pulse();Leaving();
    check(at(command)==foreignCommand&&at(Object(48))==foreignItem,"competing command and individual item edits yield ownership and survive teardown");
    bool malformed=true;
    for(unsigned bad=0;bad<7;++bad){NativeCommandUi();
        if(bad==0)Memory::Write(Object(46)+0x12C,33u);
        if(bad==1)Memory::Write(Object(46)+0x130,uintptr_t{});
        if(bad==2)inventoryPairs[2].button=inventoryPairs[0].button;
        if(bad==3)Memory::Write(Object(48)+0x6C,root);
        if(bad==4)Memory::Write(Object(48),g_image.Address(0x95C9A4));
        if(bad==5)Memory::Write(Object(48)+4,8u);
        if(bad==6)Memory::Write(Object(46),g_image.Address(0x95C8A4));
        std::array<Anchors,6> before{};for(unsigned i=0;i<6;++i)before[i]=at(Object(48+i));
        g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;Pulse();
        for(unsigned i=0;i<6;++i)malformed=malformed&&at(Object(48+i))==before[i]&&!g_layout.count(unsigned(Object(48+i)));Leaving();}
    check(malformed,"oversized null duplicate foreign-parent wrong-class and malformed inventory lists fail closed without writing any button");
    bool callbacks=true;
    for(int action:{1,2,3,4,9,11,12,14,15,16})for(int phase=0;phase<3;++phase)for(unsigned target=0;target<3;++target){NativeCommandUi();
        const auto object=target==0?Memory::Value<uintptr_t>(root+0x3C8):target==1?Object(47):Object(48);
        g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceAbilityBar=g_settings.InterfaceItemBar=false;
        callback=action;callbackPhase=phase;callbackBody=object;epochMutationCount=0;Pulse();
        if(action==1)callbacks=callbacks&&!g_active&&g_layout.empty();
        if(action==2)callbacks=callbacks&&Memory::Value<uintptr_t>(object)==0;
        if(action==3)callbacks=callbacks&&root==0;
        if(action==4)callbacks=callbacks&&!reentrantMutations;
        if(action==9)callbacks=callbacks&&!g_layout.count(target==0?0x3C8u:target==1?kInventoryTexture:unsigned(object));
        if(action==11||action==12)callbacks=callbacks&&g_active&&g_layout.empty();
        if(action==12)callbacks=callbacks&&epochMutationCount&&clears+pointCalls+refreshes+visibility==epochMutationCount;
        if(action==15)callbacks=callbacks&&g_layout.empty();
        if(action==14||action==16)for(unsigned i=0;i<6;++i)callbacks=callbacks&&!g_layout.count(unsigned(Object(48+i)));
        Leaving();}
    check(callbacks,"command texture and item callbacks stop stale writes on exit reentry new maps root loss destruction same-address reuse and ancestor retirement");
    bool reorderCallbacks=true;
    for(int phase=0;phase<3;++phase){NativeCommandUi();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;
        callback=17;callbackPhase=phase;callbackBody=Object(48);Pulse();Pulse();
        for(unsigned i=0;i<6;++i){Anchors wanted{};wanted[4]={true,false,root+0xB4,g_image.Address(0x95C850),4,2.f,float(6u>>1)*.039f-.32f-float(i>>1)*.039f};reorderCallbacks=reorderCallbacks&&at(inventoryPairs[i].button)==wanted;}
        Leaving();}
    check(reorderCallbacks,"native inventory reordering inside clear point and refresh callbacks keeps all current buttons hidden without stale slot ownership");
    bool invalidCallbacks=true;
    for(int action:{18,19})for(int phase=0;phase<3;++phase){NativeCommandUi();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;
        callback=action;callbackPhase=phase;callbackBody=Object(48);Pulse();
        invalidCallbacks=invalidCallbacks&&Memory::Value<uint32_t>(Object(46)+0x12C)==(action==18?0u:33u);
        for(unsigned i=0;i<6;++i)invalidCallbacks=invalidCallbacks&&!g_layout.count(unsigned(Object(48+i)));Leaving();}
    check(invalidCallbacks,"native item-vector removal or corruption during layout cannot retain button snapshots or overwrite the new metadata");
    NativeCommandUi();const auto maxInventory=Object(46);std::array<Anchors,32> maximumBaseline{};
    for(unsigned i=0;i<32;++i){const auto button=Object(48+i);bodies[48+i]=button;inventoryPairs[i]={500+i,button};
        Memory::Write(button,g_image.Address(0x98F6A8));Memory::Write(button+0x44,uintptr_t{});Memory::Write(button+4,9u);
        Memory::Write(button+0x6C,maxInventory);Memory::Write(button+0x90,1u);Memory::Write(button+0x94,1u);
        Clear(button,0,0);PointCall(button,0,0,root+0xB4,2,.01f*float(i),-.1f,0);maximumBaseline[i]=at(button);}
    Memory::Write(maxInventory+0x12C,32u);g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;Pulse();
    bool maximum=true;for(unsigned i=0;i<32;++i){Anchors wanted{};wanted[4]={true,false,root+0xB4,g_image.Address(0x95C850),4,2.f,float(32u>>1)*.039f-.32f-float(i>>1)*.039f};maximum=maximum&&at(Object(48+i))==wanted;}
    Leaving();for(unsigned i=0;i<32;++i)maximum=maximum&&at(Object(48+i))==maximumBaseline[i];
    check(maximum,"validated maximum inventory count uses original row arithmetic and restores all thirty-two distinct button baselines");
    NativeCommandUi();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;Pulse();
    WfeSourceLayoutLifetime::Notify(Object(48));Clear(Object(48),0,0);AbsoluteCall(Object(48),0,4,.21f,.22f,0);
    const auto rebuiltBaseline=at(Object(48));Pulse();const bool rebound=at(Object(48))!=rebuiltBaseline;Leaving();
    check(rebound&&at(Object(48))==rebuiltBaseline,"same-address inventory reconstruction captures the new native baseline after shared destruction notification");
    NativeCommandUi();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceItemBar=false;Pulse();
    const auto detached=at(Object(48));const auto replacement=Object(66);bodies[66]=replacement;Memory::Write(replacement,g_image.Address(0x98F6A8));
    Memory::Write(replacement+0x44,uintptr_t{});Memory::Write(replacement+4,9u);Memory::Write(replacement+0x6C,Object(46));
    Memory::Write(replacement+0x90,1u);Memory::Write(replacement+0x94,1u);Clear(replacement,0,0);AbsoluteCall(replacement,0,4,.23f,.24f,0);
    const auto replacementBaseline=at(replacement);inventoryPairs[0]={999,replacement};Pulse();
    const bool membership=!g_layout.count(unsigned(Object(48)))&&g_layout.count(unsigned(replacement))&&at(replacement)!=replacementBaseline;
    Leaving();check(membership&&at(Object(48))==detached&&at(replacement)==replacementBaseline,"inventory membership replacement retires detached snapshots and restores only the current verified object");
    bool cycles=true;
    for(unsigned cycle=0;cycle<128;++cycle){NativeCommandUi();std::array<Anchors,8> before{};
        const auto command=Memory::Value<uintptr_t>(root+0x3C8);before[0]=at(command);for(unsigned i=0;i<7;++i)before[i+1]=at(Object(47+i));
        g_settings={};g_settings.InterfaceModification=cycle%5!=0;g_settings.InterfaceAbilityBar=(cycle&1)!=0;g_settings.InterfaceItemBar=(cycle&2)!=0;g_settings.InterfaceInventoryCover=(cycle&4)!=0;g_settings.InterfaceInfoBar=(cycle&8)!=0;
        Pulse();const auto commandCurrent=at(command);std::array<Anchors,7> itemCurrent{};for(unsigned i=0;i<7;++i)itemCurrent[i]=at(Object(47+i));
        cycles=cycles&&Toggle()&&Hidden()&&Toggle()&&!Hidden()&&at(command)==commandCurrent;
        for(unsigned i=0;i<7;++i)cycles=cycles&&at(Object(47+i))==itemCurrent[i];Leaving();cycles=cycles&&at(command)==before[0]&&g_layout.empty()&&g_policy.empty()&&g_records.empty();
        for(unsigned i=0;i<7;++i)cycles=cycles&&at(Object(47+i))==before[i+1];}
    check(cycles,"128 map cycles coordinate independent ability item info and cover choices with whole-HUD hiding and exact native baseline restoration");
    check(CommandSignatures(LoadedGame()),"native command inventory button pair-vector and texture-slot ABI matches supplied 1.27a read-only");
    return failures;
}
int InfoBarProbe(){
    int failures=0;const auto check=[&](bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';failures+=!ok;};
    const auto info=[](){return Memory::Value<uintptr_t>(root+0x3C4);};
    const auto at=[&](){Anchors result{};ReadPoints(info(),result);return result;};
    NativeInfoBar();const auto baseline=at();const auto console=Memory::Value<uintptr_t>(root+0x428);
    g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
    Anchors offscreen{};offscreen[6]={true,false,console,g_image.Address(0x95C8A4),6,-1.f,0};
    check(at()==offscreen&&Memory::Value<uint32_t>(info()+0x94)==1,"disabled info bar uses original console-relative bottom-left minus-one anchor without changing native visibility");
    Memory::Write(Object(43)+0x94,0u);Memory::Write(Object(44)+0x94,1u);Pulse();
    check(at()==offscreen&&Memory::Value<uint32_t>(Object(43)+0x94)==0&&Memory::Value<uint32_t>(Object(44)+0x94)==1,"selection updates keep the info bar offscreen while native detail panels retain their own visibility");
    Leaving();check(at()==baseline,"leaving restores the exact standard info-bar baseline");
    NativeInfoBar();const auto visibleBaseline=at();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true}});Pulse();
    check(at()==visibleBaseline&&g_layout.count(0x3C4)&&!g_layout.at(0x3C4).frame.pointsOwned,"visible info bar retains its native anchors without acquiring layout ownership");Leaving();
    bool disabled=true;
    for(bool shown:{false,true}){NativeInfoBar();const auto before=at();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceInfoBar",shown}});Pulse();
        disabled=disabled&&at()==before&&!clears&&!refreshes&&!pointCalls&&!visibility&&g_layout.empty();Leaving();}
    check(disabled,"disabled interface master leaves both saved info-bar choices and all native detail state untouched");
    NativeInfoBar();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
    const auto idleCalls=clears+refreshes+pointCalls+visibility;Pulse();
    check(clears+refreshes+pointCalls+visibility==idleCalls,"unchanged hidden info bar does not repeat native layout or display calls");
    g_settings.InterfaceModification=false;Pulse();check(at()==baseline&&g_layout.empty(),"disabling the interface master restores only owned info-bar anchors");Leaving();
    NativeInfoBar();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
    g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",true}});Pulse();
    check(at()==baseline,"enabling the info bar restores its captured standard position");Leaving();
    NativeInfoBar();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
    Clear(info(),0,0);PointCall(info(),0,2,root+0xB4,2,.33f,.44f,0);const auto foreign=at();Pulse();Leaving();
    check(at()==foreign,"a competing info-bar layout edit yields ownership and survives later pulses and teardown");
    NativeInfoBar();
    bool selection=true;
    for(unsigned selected=0;selected<3;++selected){
        for(unsigned i=0;i<3;++i)Memory::Write(Object(43+i)+0x94,i==selected?1u:0u);
        std::array<std::array<uintptr_t,0x800/4>,3> childState{objects[43],objects[44],objects[45]};
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
        selection=selection&&at()==offscreen&&objects[43]==childState[0]&&objects[44]==childState[1]&&objects[45]==childState[2];
    }
    check(selection,"unit group and item detail selection preserves every child field anchor text and visibility flag");Leaving();
    bool invalid=true;
    for(unsigned bad=0;bad<6;++bad){NativeInfoBar();const auto parent=Memory::Value<uintptr_t>(root+0x428);
        if(bad==0)Memory::Write(info(),g_image.Address(0x95C8A4));
        if(bad==1)Memory::Write(info()+4,8u);
        if(bad==2)Memory::Write(info()+0x44,info());
        if(bad==3)Memory::Write(parent,g_image.Address(0x95C9A4));
        if(bad==4)Memory::Write(parent+4,8u);
        if(bad==5)Memory::Write(root+0x3C4,uintptr_t{});
        const auto before=at();
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
        invalid=invalid&&!g_layout.count(0x3C4)&&(bad==1||bad==5||at()==before);Leaving();}
    check(invalid,"wrong info class point count body identity and missing or incompatible console cannot acquire info-bar ownership");
    bool lifecycle=true;
    for(const int action:{1,2,3,4,9,11,12,15})for(int phase=0;phase<3;++phase){NativeInfoBar();
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});
        const auto object=info();callback=action;callbackPhase=phase;callbackBody=object;epochMutationCount=0;Pulse();
        if(action==1)lifecycle=lifecycle&&!g_active&&g_layout.empty();
        if(action==2)lifecycle=lifecycle&&!g_layout.count(0x3C4)&&Memory::Value<uintptr_t>(object)==0;
        if(action==3)lifecycle=lifecycle&&root==0;
        if(action==4)lifecycle=lifecycle&&!reentrantMutations;
        if(action==9)lifecycle=lifecycle&&!g_layout.count(0x3C4);
        if(action==11||action==12)lifecycle=lifecycle&&g_active&&g_layout.empty();
        if(action==12)lifecycle=lifecycle&&epochMutationCount&&clears+refreshes+pointCalls+visibility==epochMutationCount;
        if(action==15)lifecycle=lifecycle&&g_layout.empty();
        Leaving();}
    check(lifecycle,"info-bar clear point and refresh callbacks stop old-map writes on exit reentry destruction reuse UI replacement and reference retirement");
    NativeInfoBar();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});
    callback=10;callbackPhase=0;callbackBody=info();Pulse();const auto retiredCalls=clears+refreshes+pointCalls+visibility;Pulse();
    check(g_layout.count(0x3C4)&&g_layout.at(0x3C4).frame.referencesRetired&&clears+refreshes+pointCalls+visibility==retiredCalls,"retiring the relative console blocks subsequent info-bar writes and stale baseline restoration");Leaving();
    NativeInfoBar();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
    const auto replacementConsole=Object(46);bodies[46]=replacementConsole;Memory::Write(replacementConsole,g_image.Address(0x95C8A4));
    Memory::Write(replacementConsole+0x44,uintptr_t{});Memory::Write(replacementConsole+4,9u);Memory::Write(replacementConsole+0x94,1u);
    Memory::Write(root+0x428,replacementConsole);const auto stale=at();Pulse();Leaving();
    check(at()==stale,"replacing the console root cannot restore info-bar anchors relative to an unrelated native container");
    NativeInfoBar();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",false}});Pulse();
    const auto old=info();WfeSourceLayoutLifetime::Notify(old);Clear(old,0,0);PointCall(old,0,2,root+0xB4,2,.34f,.45f,0);const auto rebuilt=at();Pulse();Leaving();
    check(at()==rebuilt,"same-address info-bar reconstruction captures the new native baseline after the destructor notification");
    bool covers=true;
    for(bool showInfo:{false,true})for(bool showCover:{false,true}){NativeInfoBar();
        const auto original=at();const auto cover=Memory::Value<uintptr_t>(info()+0x14C);Anchors beforeCover{},afterCover{};ReadPoints(cover,beforeCover);
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceInfoBar",showInfo},{"InterfaceInventoryCover",showCover}});Pulse();
        ReadPoints(cover,afterCover);Anchors hiddenCover{};hiddenCover[8]={true,true,0,0,0,2.f,0.f};
        covers=covers&&at()==(showInfo?original:offscreen)&&afterCover==(showCover?beforeCover:hiddenCover);
        covers=covers&&Toggle()&&Hidden()&&Toggle()&&!Hidden()&&at()==(showInfo?original:offscreen);
        Leaving();ReadPoints(cover,afterCover);covers=covers&&at()==original&&afterCover==beforeCover;}
    check(covers,"info-bar and inventory-cover choices remain independent through whole-HUD hide show and exact baseline restoration");
    bool cycles=true;
    for(unsigned cycle=0;cycle<128;++cycle){NativeInfoBar();const auto before=at();
        g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",cycle%4!=0},{"InterfaceInfoBar",cycle%2!=0}});Pulse();
        cycles=cycles&&at()==(g_settings.InterfaceModification&&cycle%2==0?offscreen:before);
        cycles=cycles&&Toggle()&&Toggle()&&at()==(g_settings.InterfaceModification&&cycle%2==0?offscreen:before);
        Leaving();cycles=cycles&&at()==before&&g_layout.empty()&&g_policy.empty()&&g_records.empty();}
    check(cycles,"128 map cycles preserve both info-bar choices through whole-HUD toggles and original anchor restoration");
    check(InfoBarSignatures(LoadedGame()),"native info-bar and console simple-frame layout ABI matches supplied 1.27a read-only");
    return failures;
}
int BlackBarsProbe(){
    int failures=0;const auto check=[&](bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';failures+=!ok;};
    const auto world=[](){return Describe(Memory::Value<uintptr_t>(root+0x3BC),true);};
    const auto at=[&](){Anchors a{};ReadPoints(world().body,a);return a;};
    const auto expected=[&](bool bars){Anchors a{};const auto body=root+0xB4,vt=Memory::Value<uintptr_t>(body);
        a[2]={true,false,body,vt,2,0,bars?-.02f:0.f};a[6]={true,false,body,vt,6,0,bars?.13f:0.f};return a;};
    NativeBlackBars();const auto baseline=at();const auto body=world().body;
    const auto flags=Memory::Value<uint32_t>(world().object+0xB0);
    g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceBlackBars",false}});Pulse();
    check(at()==expected(false)&&Memory::Value<uint32_t>(world().object+0xB0)==flags&&visibility==0,
        "disabled black bars expand only the typed native world viewport to both full-screen anchors without hiding controls");
    Leaving();check(at()==baseline,"leaving restores the exact original world viewport anchors after black-bar changes");
    NativeBlackBars();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceBlackBars",true}});Pulse();
    check(at()==expected(true),"enabled black bars use original top minus 0.02 and bottom plus 0.13 native viewport insets");Leaving();
    bool masterOff=true;
    for(bool bars:{false,true}){NativeBlackBars();const auto before=at();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceBlackBars",bars}});Pulse();
        masterOff=masterOff&&at()==before&&!clears&&!pointCalls&&!refreshes&&g_layout.empty();Leaving();}
    check(masterOff,"disabled interface master leaves black-bar viewport anchors untouched for both saved choices");
    NativeBlackBars();const auto beforeDisable=at();g_settings.InterfaceModification=true;g_settings.InterfaceBlackBars=false;Pulse();g_settings.InterfaceModification=false;Pulse();
    check(at()==beforeDisable&&g_layout.empty(),"disabling the interface master restores its owned world viewport baseline");Leaving();
    NativeBlackBars();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceBlackBars=false;Pulse();
    const auto competed=world().body;PointCall(competed,0,4,root+0xB4,4,.456f,.789f,0);const auto competitor=at();const auto callsBefore=clears+refreshes+pointCalls;
    Pulse();Leaving();check(at()==competitor&&clears+refreshes+pointCalls==callsBefore,"a competing world viewport edit yields ownership and survives later pulses and map teardown");
    bool types=true;
    for(unsigned bad=0;bad<4;++bad){NativeBlackBars();const auto object=world().object,body=world().body;const auto baseline=at();
        if(bad==0)Memory::Write(object,g_image.Address(0x95B050));
        if(bad==1)Memory::Write(body,g_image.Address(0x95C850));
        if(bad==2)Memory::Write(object+0x44,uintptr_t{});
        if(bad==3)Memory::Write(body+4,8u);
        g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceBlackBars=false;Pulse();
        Anchors after{};if(bad!=3)types=types&&ReadPoints(body,after)&&after==baseline;
        types=types&&!clears&&!pointCalls&&!refreshes&&g_layout.empty();Leaving();}
    check(types,"wrong world class secondary layout type self pointer or native point count cannot acquire black-bar ownership");
    bool callbacks=true;
    for(int phase:{0,1,2})for(int action:{1,2,3,4,9,11,12,15}){
        NativeBlackBars();const auto body=world().body;const auto baseline=at();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceBlackBars=false;
        callbackBody=body;callbackPhase=phase;callback=action;epochMutationCount=0;Pulse();
        const auto callsAfter=clears+pointCalls+refreshes;
        if(action==1||action==11){Anchors after{};callbacks=callbacks&&ReadPoints(body,after)&&after==baseline&&g_layout.empty();}
        if(action==2||action==9||action==15)callbacks=callbacks&&g_layout.empty();
        if(action==4)callbacks=callbacks&&at()==expected(false)&&!reentrantMutations;
        if(action==12)callbacks=callbacks&&clears+pointCalls+refreshes+visibility==epochMutationCount;
        Leaving();if(action==2||action==3||action==9||action==12||action==15)callbacks=callbacks&&clears+pointCalls+refreshes==callsAfter;
    }
    check(callbacks,"native world layout callbacks cancel old-map writes on exit reentry UI replacement frame destruction reuse and root retirement");
    bool cycles=true;
    for(unsigned cycle=0;cycle<128;++cycle){NativeBlackBars();const auto baseline=at();g_settings={};g_settings.InterfaceModification=cycle%4!=0;g_settings.InterfaceBlackBars=cycle%2!=0;Pulse();
        cycles=cycles&&at()==(g_settings.InterfaceModification?expected(g_settings.InterfaceBlackBars):baseline);
        cycles=cycles&&Toggle()&&Toggle()&&at()==(g_settings.InterfaceModification?expected(g_settings.InterfaceBlackBars):baseline);
        Leaving();cycles=cycles&&at()==baseline&&g_layout.empty()&&!g_hidden;}
    check(cycles,"128 map cycles preserve both black-bar choices through whole-HUD hiding showing and exact baseline restoration");
    check(BlackBarsSignatures(LoadedGame()),"native world primary and secondary constructor identities match supplied 1.27a read-only");
    return failures;
}
int PanelProbe(){
    int failures=0;const auto check=[&](bool ok,const char* label){std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';failures+=!ok;};
    NativePanels();g_settings=WfeSettings::Parse(nlohmann::json{{"InterfaceModification",true},{"InterfaceConsole",false},{"InterfaceInventoryCover",false}});Pulse();
    bool hidden=true;for(unsigned i=1;i<10;++i)hidden=hidden&&!(Memory::Value<uint32_t>(consoleNodes[i].object+0x7C)&1u);
    const auto console=Memory::Value<uintptr_t>(root+0x428);
    check(hidden&&Memory::Value<uint32_t>(console+0x94)==1,"native console switch independently hides all nine textures without hiding their parent frame");
    const auto info=Memory::Value<uintptr_t>(root+0x3C4);const auto cover=Memory::Value<uintptr_t>(info+0x14C);Anchors a{};
    check(ReadPoints(Describe(cover).body,a)&&a[8].present&&a[8].absolute&&a[8].x==2.f&&a[8].y==0.f&&Memory::Value<float>(cover+0x58)==.095f,
        "native inventory cover switch uses original absolute offscreen anchor without changing its size");Leaving();
    check(PanelSignatures(LoadedGame()),"native console region parent visibility and info-bar constructor ABI match supplied 1.27a read-only");
    const auto coverObject=[](){return Memory::Value<uintptr_t>(Memory::Value<uintptr_t>(root+0x3C4)+0x14C);};
    const auto coverPoints=[&](){Anchors a{};ReadPoints(Describe(coverObject()).body,a);return a;};
    const auto regionFlags=[](){std::array<uint32_t,9> flags{};for(unsigned i=0;i<9;++i)flags[i]=Memory::Value<uint32_t>(consoleNodes[i+1].object+0x7C);return flags;};
    bool choices=true;
    for(unsigned choice=0;choice<4;++choice){NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=(choice&1)!=0;g_settings.InterfaceInventoryCover=(choice&2)!=0;
        const auto baseline=regionFlags();const auto original=coverPoints();Pulse();const auto flags=regionFlags();
        for(unsigned i=0;i<9;++i)choices=choices&&(flags[i]&~1u)==(baseline[i]&~1u)&&bool(flags[i]&1u)==g_settings.InterfaceConsole;
        choices=choices&&Memory::Value<uint32_t>(Memory::Value<uintptr_t>(root+0x428)+0x94)==1&&Memory::Value<float>(coverObject()+0x58)==.095f;
        choices=choices&&(g_settings.InterfaceInventoryCover?coverPoints()==original:coverPoints()[8].absolute&&coverPoints()[8].x==2.f&&coverPoints()[8].y==0.f);
        Leaving();choices=choices&&regionFlags()==baseline&&coverPoints()==original&&g_policy.empty()&&g_layout.empty();}
    check(choices,"all four console and inventory-cover choices preserve flags dimensions parent visibility and exact original state on map exit");
    NativePanels();g_settings={};g_settings.InterfaceConsole=g_settings.InterfaceInventoryCover=false;const auto untouchedFlags=regionFlags();const auto untouchedCover=coverPoints();Pulse();
    check(regionFlags()==untouchedFlags&&coverPoints()==untouchedCover&&!visibility&&!pointCalls&&g_policy.empty()&&g_layout.empty(),"disabled interface master preserves saved console and cover opt-outs without native calls");Leaving();
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=g_settings.InterfaceInventoryCover=false;Pulse();
    const auto unchangedVisibility=visibility,unchangedPoints=pointCalls;Pulse();check(visibility==unchangedVisibility&&pointCalls==unchangedPoints,"unchanged console and cover policy does not repeat native display or layout calls");
    g_settings.InterfaceModification=false;Pulse();check(regionFlags()==untouchedFlags&&coverPoints()==untouchedCover&&g_policy.empty()&&g_layout.empty(),"disabling the interface master restores owned console textures and inventory cover immediately");Leaving();
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=false;
    const auto extra=Object(40);Memory::Write(extra,g_image.Address(0x95CDC4));Memory::Write(extra+4,9u);Memory::Write(extra+0x74,Memory::Value<uintptr_t>(root+0x428));Memory::Write(extra+0x7C,0xF1u);
    consoleNodes[9].next=reinterpret_cast<uintptr_t>(&consoleNodes[10]);consoleNodes[10]={0,0,extra};Pulse();
    check(Memory::Value<uint32_t>(extra+0x7C)==0xF1u&&ConsoleTextures(root).size()==9,"console display skips non-texture entries and controls exactly the original first nine textures");Leaving();
    bool malformed=true;
    for(unsigned invalid=0;invalid<5;++invalid){NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=false;
        if(invalid==0)consoleNodes[2].next=reinterpret_cast<uintptr_t>(&consoleNodes[1]);
        if(invalid==1)consoleNodes[2].object=consoleNodes[1].object;
        if(invalid==2)Memory::Write(consoleNodes[3].object+0x74,uintptr_t{});
        if(invalid==3){for(unsigned i=0;i<260;++i)consoleNodes[i]={0,i==259?0:reinterpret_cast<uintptr_t>(&consoleNodes[i+1]),Object(41)};}
        if(invalid==4)Memory::Write(Memory::Value<uintptr_t>(root+0x428),g_image.Address(0x95C9A4));
        const auto before=regionFlags();Pulse();malformed=malformed&&regionFlags()==before&&!visibility&&ConsoleTextures(root).empty();Leaving();}
    check(malformed,"cyclic duplicate foreign-parent oversized and incompatible console ownership lists fail closed");
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=g_settings.InterfaceInventoryCover=false;Pulse();
    const auto competing=consoleNodes[1].object;Memory::Write(competing+0x7C,0xF1u);
    Clear(coverObject(),0,0);AbsoluteCall(coverObject(),0,8,.66f,.01f,0);Pulse();const auto foreignCover=coverPoints();Leaving();
    check(Memory::Value<uint32_t>(competing+0x7C)==0xF1u&&coverPoints()==foreignCover,"later native console flags and cover anchors yield ownership and survive map exit");
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=false;Pulse();
    callback=12;callbackPhase=3;callbackBody=0;epochMutationCount=0;const bool crossed=Toggle();
    check(!crossed&&!Hidden()&&g_active&&g_policy.empty()&&g_records.empty()&&epochMutationCount&&clears+refreshes+pointCalls+visibility==epochMutationCount,
        "console restoration stops old native visibility snapshots when HUD hiding synchronously enters another map");Leaving();
    bool lifecycle=true;
    for(const int action:{1,2,3,4,9,11})for(unsigned target=0;target<2;++target){NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=g_settings.InterfaceInventoryCover=false;
        const auto object=target?coverObject():consoleNodes[1].object;callback=action;callbackPhase=target?0:3;callbackBody=object;Pulse();
        if(action==1)lifecycle=lifecycle&&!g_active&&g_policy.empty()&&g_layout.empty();
        if(action==2)lifecycle=lifecycle&&Memory::Value<uintptr_t>(object)==0;
        if(action==3)lifecycle=lifecycle&&root==0;
        if(action==4)lifecycle=lifecycle&&!reentrantMutations;
        if(action==9)lifecycle=lifecycle&&(target?g_layout.find(0x1000)==g_layout.end():g_policy.find(unsigned(object))==g_policy.end());
        if(action==11)lifecycle=lifecycle&&g_active&&g_policy.empty()&&g_layout.empty();Leaving();}
    check(lifecycle,"console and cover native callbacks handle map exit reentry destruction same-address reuse UI replacement and new-map events");
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=false;callback=13;callbackPhase=3;callbackBody=consoleNodes[1].object;Pulse();
    bool parentRetired=true;for(unsigned i=1;i<10;++i)parentRetired=parentRetired&&g_policy.find(unsigned(consoleNodes[i].object))==g_policy.end();Leaving();
    check(parentRetired,"retiring the console container drops every texture snapshot before same-address parent reuse");
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceInventoryCover=false;callback=14;callbackPhase=0;callbackBody=coverObject();Pulse();
    check(g_layout.find(0x1000)==g_layout.end(),"retiring the info-bar container drops its cover snapshot before another native point write");Leaving();
    NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=false;Pulse();
    std::swap(consoleNodes[1].object,consoleNodes[3].object);Pulse();Leaving();
    bool reordered=true;for(unsigned i=1;i<10;++i)reordered=reordered&&Memory::Value<uint32_t>(Object(29+i)+0x7C)==(0xA0u|(i%2));
    check(reordered,"console texture ownership follows object identity across native list reordering without restoring a different texture");
    NativePanels();regionCalls=0;bool regionAbi=true;const auto nativeRegion=reinterpret_cast<Unary>(NativeRegionProbe);
    for(unsigned i=0;i<10000;++i){const auto object=consoleNodes[i%9+1].object;regionMethod=g_image.Address(i&1?0xBFA70:0xBF8D0);uintptr_t before=0,after=0;
        __asm mov before,esp
        nativeRegion(object);
        __asm mov after,esp
        regionAbi=regionAbi&&before==after&&regionSeen==object&&Memory::Value<uint32_t>(object+0x7C)==(0xA0u|(i&1));}
    check(regionAbi&&regionCalls==10000,"10000 first-party region show-hide callbacks preserve thiscall object ret0 stack and every unrelated native flag");Leaving();
    bool retiredHud=true;
    for(unsigned invalid=0;invalid<4;++invalid){NativePanels();g_settings={};Toggle();const auto texture=consoleNodes[1].object;const auto parent=Memory::Value<uintptr_t>(root+0x428);const auto calls=regionVisibility[texture];
        if(invalid==0)WfeSourceLayoutLifetime::Notify(parent);
        if(invalid==1)Memory::Write(texture+0x74,uintptr_t{});
        if(invalid==2)Memory::Write(parent,uintptr_t{});
        if(invalid==3)Memory::Write(texture+0x74,Memory::Value<uintptr_t>(root+0x3C4));
        Leaving();retiredHud=retiredHud&&regionVisibility[texture]==calls;}
    check(retiredHud,"whole-HUD restoration never shows textures whose native parent retired detached changed type or changed identity");
    bool cycles=true;
    for(unsigned cycle=0;cycle<128;++cycle){NativePanels();g_settings={};g_settings.InterfaceModification=true;g_settings.InterfaceConsole=(cycle&1)!=0;g_settings.InterfaceInventoryCover=(cycle&2)!=0;
        const auto flags=regionFlags();const auto anchors=coverPoints();Pulse();Toggle();Toggle();Leaving();cycles=cycles&&regionFlags()==flags&&coverPoints()==anchors&&g_policy.empty()&&g_layout.empty()&&g_records.empty();}
    check(cycles,"128 map cycles restore all original console texture flags and cover anchors across saved choices and whole-HUD toggles");
    return failures;
}
__declspec(noinline) void __fastcall NativeHeroState(uintptr_t button,uintptr_t,uint32_t state){
    ++heroStates;heroSeen=button;heroValue=state;
    if(Memory::Value<uint32_t>(button+0x1D4)!=state){const auto sprite=Memory::Value<uintptr_t>(button+0x1D8);const auto r=Describe(sprite);
        if(r.body)Visibility(state?r.show:r.hide,sprite);Memory::Write(button+0x1D4,state);}
    const auto action=heroAction;heroAction=0;
    if(action==1)Leaving();
    if(action==2){WfeSourceLayoutLifetime::Notify(button);Memory::Write(button,uintptr_t{});}
    if(action==3){const auto sprite=Memory::Value<uintptr_t>(button+0x1D8);WfeSourceLayoutLifetime::Notify(sprite+0xB4);Memory::Write(sprite+0xB4,uintptr_t{});}
    if(action==4){const auto sprite=Memory::Value<uintptr_t>(button+0x1D8);const auto vt=Memory::Value<uintptr_t>(sprite+0xB4);WfeSourceLayoutLifetime::Notify(sprite+0xB4);Memory::Write(sprite+0xB4,vt);}
    if(action==5)root=0;
    if(action==6)reinterpret_cast<void(__thiscall*)(uintptr_t,uint32_t)>(NativeHeroState)(button,state?0u:1u);
    if(action==7){Leaving();Entered();}
}
void Thunk(uintptr_t address,uintptr_t target){const unsigned char first=0xB8;Memory::Write(address,first);Memory::Write(address+1,target);Memory::Write(address+5,uint16_t(0xE0FF));FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(address),7);}

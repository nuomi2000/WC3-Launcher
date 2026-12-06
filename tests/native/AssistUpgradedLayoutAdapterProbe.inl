// Included inside the first-party Interface fixture. No original instructions run.
namespace UP=WfeSourceUpgradedLayoutPlan;
LayoutRecord upgradeNestedRecord{};UP::Plan upgradeNestedPlan{};
struct DimensionRefresh {uintptr_t body=0;uint32_t flags=0;float width=0,height=0;unsigned calls=0;} dimensionRefresh;
__declspec(noinline) void __fastcall DimensionRefreshProbe(uintptr_t body,uintptr_t,uint32_t flags){
    dimensionRefresh={body,flags,Memory::Value<float>(body+0x58),Memory::Value<float>(body+0x5C),dimensionRefresh.calls+1};
    Refresh(body,0,flags);
}
void UpgradeCallback(int action,uintptr_t body){
    if(action==100){const auto ref=bodies[90],vt=Memory::Value<uintptr_t>(ref);WfeSourceLayoutLifetime::Notify(ref);Memory::Write(ref,vt);}
    if(action==101)Memory::Write(root+0x424,Object(91));
    if(action==102){const auto before=clears+pointCalls+refreshes+visibility;Pulse();Toggle();ApplyNativeUpgradedLayout(upgradeNestedRecord,upgradeNestedPlan);reentrantMutations+=clears+pointCalls+refreshes+visibility-before;}
    if(action==103){PointCall(body,0,8,root+0xB4,4,.777f,.888f,0);Leaving();}
    if(action==104)Memory::Write(body+0x58,.777f);
    if(action==105)Memory::Write(body+0x5C,.777f);
    if(action==106)Memory::Write(body+0x58,.777f);
    if(action==107)Memory::Write(body+0x5C,std::numeric_limits<float>::quiet_NaN());
    if(action==108)Memory::Write(body+0x5C,.35f);
}
void NativeUpgradeRoles(){
    // The vtables are byte identities only; callbacks are Fixture functions.
    for(const auto vt:{0x95C9A4u,0x98F364u,0x95C8A4u,0x992C60u}){
        Memory::Write(g_image.Address(vt+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(vt+0x68),g_image.Address(0xBA100));
    }
    for(const auto vt:{0x9922FCu,0x99244Cu,0x994620u}){
        Memory::Write(g_image.Address(vt+0xD0),g_image.Address(0xA3430));Memory::Write(g_image.Address(vt+0xD4),g_image.Address(0xA3BA0));
    }
    Memory::Write(g_image.Address(0x95A760+0xD0),g_image.Address(0x9A320));Memory::Write(g_image.Address(0x95A760+0xD4),g_image.Address(0x9D450));
    Memory::Write(g_image.Address(0x95CF38+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x95CF38+0x68),g_image.Address(0xBA100));
    // Two frame roles and a raw CSimpleFrame role have intentionally different bodies.
    for(unsigned i:{90u,91u,92u}){
        const auto object=Object(i);const bool frame=i!=92;bodies[i]=frame?object+0xB4:object;
        Memory::Write(object,g_image.Address(frame?0x95A760:0x95CF38));Memory::Write(object+0x44,frame?object:uintptr_t{});
        if(frame){Memory::Write(object+0xB0,0u);Memory::Write(bodies[i],g_image.Address(0x95A848));}
        else Memory::Write(object+0x94,1u);
        Memory::Write(bodies[i]+4,9u);Memory::Write(bodies[i]+0x58,.12f);
        Clear(bodies[i],0,0);PointCall(bodies[i],0,0,root+0xB4,0,.01f,.02f,0);
    }
    Memory::Write(root+0x424,Object(90));Memory::Write(root+0x41C,Object(91));Memory::Write(root+0x3E4,Object(92));
    g_settings={};g_settings.InterfaceModification=true;g_layoutUi=root;
    clears=refreshes=pointCalls=visibility=reentrantMutations=0;
}
void NativeUpgrade(){NativeControls();NativeUpgradeRoles();}
LayoutRecord UpgradeRecord(unsigned slot){
    LayoutRecord record;record.slot=slot;record.frame=Describe(Memory::Value<uintptr_t>(root+slot));record.frame.generation=++g_generation;
    g_layout[slot]=record;return record;
}
UP::Plan UpgradeSlice(UP::Element element,int ratio=1,bool upgraded=true,bool visible=true,unsigned index=0){
    UP::Plan plan;UP::Build({element,ratio,upgraded,visible,index,12},plan);
    // Explicitly select the 2-D portion; the full controller is still pending.
    plan.modelXScale={};plan.coverWidth={};plan.visibility=UP::Visibility::Keep;return plan;
}
Anchors UpgradePoints(uintptr_t body){Anchors anchors{};ReadPoints(body,anchors);return anchors;}
int UpgradeDimensionProbe(){
    int failures=0;const auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    const auto mutations=[] {return clears+pointCalls+refreshes+visibility;};
    const auto height=[](uintptr_t body){return Memory::Value<float>(body+0x5C);};
    // Width, height and anchor ownership are independent for all native body forms.
    for(unsigned type=0;type<3;++type)for(bool foreignWidth:{false,true})for(bool foreignHeight:{false,true})for(bool foreignPoints:{false,true}){
        NativeUpgrade();unsigned slot=type==0?0x3F4:0x3E4;
        if(type==2){slot=0x408;const auto object=Object(94);bodies[94]=object;
            Memory::Write(object,g_image.Address(0x95CDC4));Memory::Write(object+4,9u);Memory::Write(object+0x44,uintptr_t{});
            Memory::Write(object+0x74,Object(92));Memory::Write(object+0x7C,1u);Memory::Write(object+0x58,.12f);Memory::Write(object+0x5C,.1f);
            Memory::Write(root+slot,object);Clear(object,0,0);PointCall(object,0,0,root+0xB4,0,.123f,.234f,0);
        }
        auto r=UpgradeRecord(slot);const auto original=UpgradePoints(r.frame.body);const auto w=Memory::Value<float>(r.frame.body+0x58),h=height(r.frame.body);
        UP::Plan p;p.width={UP::Scalar::Set,.064f};p.height={UP::Scalar::Set,.034f};p.points=UP::Points::Merge;p.anchorCount=1;p.anchors[0]={6,UP::Relative::Console,6,.2f,.3f,false};
        bool valid=ApplyNativeUpgradedLayout(r,p)&&Memory::Value<float>(r.frame.body+0x58)==.064f&&height(r.frame.body)==.034f;
        const auto unchanged=mutations();valid=valid&&ApplyNativeUpgradedLayout(r,p)&&unchanged==mutations();
        if(foreignWidth)Memory::Write(r.frame.body+0x58,.777f);
        if(foreignHeight)Memory::Write(r.frame.body+0x5C,.888f);
        if(foreignPoints)PointCall(r.frame.body,0,7,root+0xB4,3,.321f,.654f,0);
        const auto foreign=UpgradePoints(r.frame.body);valid=valid&&ApplyNativeUpgradedLayout(r,p);Leaving();
        check(valid&&Memory::Value<float>(r.frame.body+0x58)==(foreignWidth?.777f:w)&&height(r.frame.body)==(foreignHeight?.888f:h)&&
            UpgradePoints(r.frame.body)==(foreignPoints?foreign:original)&&g_layout.empty(),
            "Frame simple and region bodies restore width height and points independently while preserving plugin edits");
    }
    NativeUpgrade();auto r=UpgradeRecord(0x408);const auto body=r.frame.body;UP::Plan p;p.height={UP::Scalar::Set,height(body)};
    check(ApplyNativeUpgradedLayout(r,p)&&!r.heightOwned&&!refreshes,"An equal height request acquires no ownership and makes no native refresh");
    Memory::Write(body+0x5C,.19f);p.height.value=.034f;
    check(ApplyNativeUpgradedLayout(r,p)&&r.heightOwned&&r.heightCaptured&&r.originalHeight==.19f,"The first real height change captures native edits made after an earlier no-op");
    Leaving();check(height(body)==.19f,"Height teardown restores the latest baseline after an earlier no-op");
    NativeUpgrade();r=UpgradeRecord(0x408);Memory::Write(r.frame.body+0x5C,-0.f);p={};p.height={UP::Scalar::Set,.034f};
    bool valid=ApplyNativeUpgradedLayout(r,p);p.height.action=UP::Scalar::Restore;
    check(valid&&ApplyNativeUpgradedLayout(r,p)&&Memory::Value<uint32_t>(r.frame.body+0x5C)==0x80000000&&!r.heightOwned,
        "Explicit height restoration preserves the native signed-zero bits and releases ownership");Leaving();
    NativeUpgrade();r=UpgradeRecord(0x408);const auto originalHeight=height(r.frame.body);p={};p.height={UP::Scalar::Set,.034f};
    valid=ApplyNativeUpgradedLayout(r,p);p.height.value=originalHeight;valid=valid&&ApplyNativeUpgradedLayout(r,p);const auto noOp=mutations();p.height.action=UP::Scalar::Restore;
    check(valid&&ApplyNativeUpgradedLayout(r,p)&&mutations()==noOp&&!r.heightOwned,"Height restore releases ownership without a callback when the latest owned value already matches its baseline");Leaving();
    for(unsigned fault=0;fault<10;++fault){
        NativeUpgrade();r=UpgradeRecord(0x3F4);p=UpgradeSlice(UP::Element::Portrait);p.height={UP::Scalar::Set,.034f};
        const auto original=UpgradePoints(r.frame.body);const auto w=Memory::Value<float>(r.frame.body+0x58);
        if(fault==0)p.height.value=0;if(fault==1)p.height.value=-.1f;if(fault==2)p.height.value=2.01f;
        if(fault==3)p.height.value=std::numeric_limits<float>::quiet_NaN();if(fault==4)p.height.value=std::numeric_limits<float>::infinity();
        if(fault==5)p.height.action=static_cast<UP::Scalar>(255);
        if(fault==6)Memory::Write(r.frame.body+0x5C,std::numeric_limits<float>::quiet_NaN());
        if(fault==7)Memory::Write(r.frame.body+0x5C,std::numeric_limits<float>::infinity());
        if(fault==8)Memory::Write(root+0x424,uintptr_t{});
        if(fault==9)p.anchors[0].point=9;
        check(!ApplyNativeUpgradedLayout(r,p)&&!mutations()&&Memory::Value<float>(r.frame.body+0x58)==w&&UpgradePoints(r.frame.body)==original,
            "Invalid height plans current height or relative targets reject the entire layout before width and point writes");Leaving();
    }
    for(int action:{1,2,3,4,9,11,12,15,100,101,102,103,105}){
        NativeUpgrade();r=UpgradeRecord(0x3F4);p=UpgradeSlice(UP::Element::Portrait);p.width={};p.height={UP::Scalar::Set,.034f};
        callback=action;callbackPhase=2;callbackBody=r.frame.body;upgradeNestedRecord=r;upgradeNestedPlan=p;epochMutationCount=0;
        const bool applied=ApplyNativeUpgradedLayout(r,p);bool ok=!g_upgradeWriting;
        if(action==4||action==102||action==105)ok=ok&&applied;else ok=ok&&!applied;
        if(action==4||action==102)ok=ok&&!reentrantMutations;
        if(action==105)ok=ok&&r.heightBlocked&&!r.heightOwned&&height(r.frame.body)==.777f;
        if(action==12)ok=ok&&UpgradePoints(r.frame.body)[4].x==.456f&&mutations()==epochMutationCount;
        check(ok,"Height refresh revalidates retirement reuse map epochs and relative replacement while blocking nested layout writes");Leaving();
    }
    NativeUpgrade();r=UpgradeRecord(0x408);p={};p.width={UP::Scalar::Set,.064f};p.height={UP::Scalar::Set,.034f};
    // A width callback can change the height before its first actual write.
    callback=108;callbackPhase=2;callbackBody=r.frame.body;
    valid=ApplyNativeUpgradedLayout(r,p)&&r.originalHeight==.35f;Leaving();
    check(valid&&height(r.frame.body)==.35f,"Height captures a fresh baseline after the preceding width callback changes it");
    NativeUpgrade();r=UpgradeRecord(0x408);p={};p.height={UP::Scalar::Set,.034f};const auto callbackHeight=height(r.frame.body);callback=106;callbackPhase=2;callbackBody=r.frame.body;
    valid=ApplyNativeUpgradedLayout(r,p);Leaving();
    check(valid&&Memory::Value<float>(r.frame.body+0x58)==.777f&&height(r.frame.body)==callbackHeight,"A foreign width written during a height refresh survives independent height restoration");
    NativeUpgrade();r=UpgradeRecord(0x3F4);p=UpgradeSlice(UP::Element::Portrait);p.height={UP::Scalar::Set,.034f};const auto original=UpgradePoints(r.frame.body);
    callback=107;callbackPhase=2;callbackBody=r.frame.body;
    check(!ApplyNativeUpgradedLayout(r,p)&&std::isnan(height(r.frame.body))&&UpgradePoints(r.frame.body)==original&&r.widthOwned&&!r.heightOwned,
        "A height invalidated during width refresh stops before height and anchor writes and retains the completed width owner");Leaving();
    NativeUpgrade();r=UpgradeRecord(0x408);p={};p.height={UP::Scalar::Set,.034f};const auto disabledHeight=height(r.frame.body);valid=ApplyNativeUpgradedElement(r,p);g_settings.InterfaceModification=false;Pulse();
    check(valid&&height(r.frame.body)==disabledHeight&&g_layout.empty(),"Turning off interface modification restores height through the production Pulse path");Leaving();
    for(unsigned inactive=0;inactive<4;++inactive){NativeUpgrade();r=UpgradeRecord(0x408);p={};p.height={UP::Scalar::Set,.034f};const auto thread=g_thread;const auto beforeHeight=height(r.frame.body);
        if(inactive==0)g_active=false;if(inactive==1)g_hidden=true;if(inactive==2)inGame=false;if(inactive==3)g_thread=thread+1;
        check(!ApplyNativeUpgradedLayout(r,p)&&!mutations()&&height(r.frame.body)==beforeHeight,"Height writes reject inactive hidden out-of-game and foreign-thread entry");g_thread=thread;g_hidden=false;Leaving();
    }
    bool cycles=true;for(unsigned i=0;i<128;++i){NativeUpgrade();r=UpgradeRecord(0x3F4);p=UpgradeSlice(UP::Element::Portrait,i%5);p.height={UP::Scalar::Set,.034f};
        const auto pointsBefore=UpgradePoints(r.frame.body);cycles=cycles&&ApplyNativeUpgradedElement(r,p);Leaving();
        cycles=cycles&&height(r.frame.body)==.1f&&UpgradePoints(r.frame.body)==pointsBefore&&g_layout.empty();
    }
    check(cycles,"128 full-element height apply leave cycles restore all geometry and retire the owner");
    NativeUpgrade();r=UpgradeRecord(0x408);p={};p.width={UP::Scalar::Set,.064f};Memory::Write(r.frame.body+0x5C,std::numeric_limits<float>::quiet_NaN());
    check(ApplyNativeUpgradedLayout(r,p)&&Memory::Value<float>(r.frame.body+0x58)==.064f&&std::isnan(height(r.frame.body))&&!r.heightOwned,
        "Keeping height permits an unrelated non-finite native height without claiming or changing it");Leaving();
    NativeUpgrade();UpgradeRecord(0x408);UpgradeRecord(0x3F4);
    const auto firstSlot=g_layout.begin()->first,secondSlot=firstSlot==0x408?0x3F4u:0x408u;
    auto firstRecord=g_layout.at(firstSlot),secondRecord=g_layout.at(secondSlot);const auto secondHeight=height(secondRecord.frame.body);
    PointCall(secondRecord.frame.body,0,0,bodies[90],0,.123f,.234f,0);
    p={};p.points=UP::Points::Replace;p.anchorCount=1;p.anchors[0]={6,UP::Relative::GameUi,6,.2f,.3f,false};p.height={UP::Scalar::Set,.034f};
    const bool both=ApplyNativeUpgradedLayout(firstRecord,p)&&ApplyNativeUpgradedLayout(secondRecord,p);const auto secondWritten=UpgradePoints(secondRecord.frame.body);
    callback=100;callbackPhase=2;callbackBody=firstRecord.frame.body;Leaving();
    check(both&&UpgradePoints(secondRecord.frame.body)==secondWritten&&height(secondRecord.frame.body)==secondHeight,
        "Height restoration retains another record's relative retirement while restoring its independent height");
    NativeUpgrade();r=UpgradeRecord(0x408);p={};const auto savedRefresh=g_api.refresh;g_api.refresh=reinterpret_cast<Flags>(DimensionRefreshProbe);dimensionRefresh={};bool abi=true;
    for(unsigned i=0;i<10000;++i){p.height={UP::Scalar::Set,i%2?.034f:.044f};uintptr_t before=0,after=0;__asm mov before,esp
        const auto applied=ApplyNativeUpgradedLayout(r,p);__asm mov after,esp
        abi=abi&&applied&&before==after&&dimensionRefresh.body==r.frame.body&&!dimensionRefresh.flags&&dimensionRefresh.height==p.height.value&&dimensionRefresh.width==.12f;
    }
    g_api.refresh=savedRefresh;check(abi&&dimensionRefresh.calls==10000,"10000 first-party height refresh calls observe the written height and preserve thiscall object flags and stack cleanup");Leaving();
    return failures;
}
int UpgradeLayoutProbe(){
    int failures=0;const auto check=[&](bool ok,const char* text){std::cout<<(ok?"PASS ":"FAIL ")<<text<<'\n';failures+=!ok;};
    const auto mutations=[] {return clears+pointCalls+refreshes+visibility;};
    for(auto entry:{std::pair<UP::Element,unsigned>{UP::Element::Minimap,0x3C0},
        {UP::Element::PeonBar,0x3E0},{UP::Element::Portrait,0x3F4},{UP::Element::TimeOfDay,0x3F8},
        {UP::Element::MinimapButton,0x408},{UP::Element::BlackBar,0x3FC},
        {UP::Element::ConsoleLeft,0x3E4},{UP::Element::ConsoleRight,0x3E8}}){
        for(int ratio:{0,1,2,3,4,99}){
            NativeUpgrade();if(entry.second==0x3E8)Memory::Write(root+0x3E8,Object(93));
            auto record=UpgradeRecord(entry.second);const auto baseline=UpgradePoints(record.frame.body);const float width=Memory::Value<float>(record.frame.body+0x58);
            const auto plan=UpgradeSlice(entry.first,ratio);const bool applied=ApplyNativeUpgradedLayout(record,plan);const auto actual=UpgradePoints(record.frame.body);
            bool valid=applied&&record.frame.body;
            for(unsigned i=0;i<plan.anchorCount;++i){const auto& a=plan.anchors[i];const auto& b=actual[a.point];
                valid=valid&&b.present&&b.absolute==a.absolute&&b.x==a.x&&b.y==a.y;
                if(!a.absolute){
                    // Independent fixture identities, not the production resolver.
                    const std::array<uintptr_t,5> expected{{Object(0)+0xB4,Object(6),Object(90)+0xB4,Object(91)+0xB4,Object(92)}};
                    valid=valid&&b.relative==expected.at(static_cast<size_t>(a.relative))&&b.point==a.relativePoint;
                }
            }
            if(plan.points==UP::Points::Merge)for(unsigned point=0;point<baseline.size();++point){
                bool changed=false;for(unsigned i=0;i<plan.anchorCount;++i)changed=changed||plan.anchors[i].point==point;
                if(!changed)valid=valid&&actual[point]==baseline[point];
            }
            if(plan.points==UP::Points::Replace)valid=valid&&!actual[0].present;
            if(plan.width.action==UP::Scalar::Set)valid=valid&&Memory::Value<float>(record.frame.body+0x58)==plan.width.value;
            const auto before=mutations();valid=valid&&ApplyNativeUpgradedLayout(record,plan)&&mutations()==before;
            check(valid,"upgraded 2-D native anchor roles width ratio fallback and repeated apply are exact");
            Leaving();check(UpgradePoints(record.frame.body)==baseline&&Memory::Value<float>(record.frame.body+0x58)==width&&g_layout.empty(),"map leave restores original anchors and independently owned dimensions");
        }
    }
    NativeUpgrade();auto r=UpgradeRecord(0x3F4);const auto portrait=UpgradePoints(r.frame.body);auto plan=UpgradeSlice(UP::Element::Portrait);
    check(ApplyNativeUpgradedLayout(r,plan),"portrait upgraded anchor applies before standard hidden restore merge");
    plan=UpgradeSlice(UP::Element::Portrait,1,false,false);
    check(ApplyNativeUpgradedLayout(r,plan)&&UpgradePoints(r.frame.body)[0]==portrait[0]&&UpgradePoints(r.frame.body)[6].relative==Memory::Value<uintptr_t>(root+0x428)&&UpgradePoints(r.frame.body)[6].x==1,"standard hidden portrait restores baseline and adds offscreen console anchor");
    UP::Plan restore;restore.points=UP::Points::Restore;restore.width.action=UP::Scalar::Restore;
    check(ApplyNativeUpgradedLayout(r,restore)&&UpgradePoints(r.frame.body)==portrait&&!g_layout.at(r.slot).frame.pointsOwned&&!g_layout.at(r.slot).widthOwned,"explicit restore relinquishes both native layout fields");Leaving();
    NativeUpgrade();r=UpgradeRecord(0x408);const auto unmodified=UpgradePoints(r.frame.body);
    plan=UpgradeSlice(UP::Element::MinimapButton);ApplyNativeUpgradedLayout(r,plan);
    UP::Plan matchBaseline;matchBaseline.points=UP::Points::RestoreMerge;matchBaseline.width={UP::Scalar::Set,.12f};
    const bool matched=ApplyNativeUpgradedLayout(r,matchBaseline);const auto restoreCalls=mutations();
    check(matched&&ApplyNativeUpgradedLayout(r,restore)&&UpgradePoints(r.frame.body)==unmodified&&mutations()==restoreCalls&&!r.widthOwned&&!r.frame.pointsOwned,"explicit restore releases ownership even when previous writes already match the baseline");Leaving();
    // Regression: no-op snapshots cannot become the baseline of later edits.
    NativeUpgrade();r=UpgradeRecord(0x408);const auto body=r.frame.body;UP::Plan widthOnly;widthOnly.width={UP::Scalar::Set,.12f};
    check(ApplyNativeUpgradedLayout(r,widthOnly)&&!g_layout.at(r.slot).widthOwned,"equal width does not claim ownership");
    Memory::Write(body+0x58,.19f);widthOnly.width.value=.064f;
    check(ApplyNativeUpgradedLayout(r,widthOnly)&&r.originalWidth==.19f,"first actual edit captures latest native width after an earlier no-op");Leaving();
    check(Memory::Value<float>(body+0x58)==.19f,"width restore preserves the native edit made after the no-op");
    NativeReplay();g_settings={};g_settings.InterfaceModification=true;
    Memory::Write(Object(81)+0x58,FloatBits(0x3E21CAC1));Pulse();Memory::Write(Object(81)+0x58,.19f);Pulse();Leaving();
    check(Memory::Value<float>(Object(81)+0x58)==.19f,"production standard replay path restores the native width changed after an initial no-op");
    NativeUpgrade();r=UpgradeRecord(0x408);UP::Plan equal;equal.points=UP::Points::Merge;
    check(ApplyNativeUpgradedLayout(r,equal)&&!r.frame.pointsOwned,"equal anchor plan does not claim ownership");
    PointCall(r.frame.body,0,2,root+0xB4,5,.321f,.654f,0);const auto latest=UpgradePoints(r.frame.body);plan=UpgradeSlice(UP::Element::MinimapButton);
    check(ApplyNativeUpgradedLayout(r,plan),"first real anchor write follows a no-op and native anchor change");Leaving();
    check(UpgradePoints(r.frame.body)==latest,"anchor restore uses the latest baseline rather than the earlier no-op");
    for(bool widthChanged:{false,true})for(bool pointsChanged:{false,true}){
        NativeUpgrade();r=UpgradeRecord(0x408);const auto baseline=UpgradePoints(r.frame.body);plan=UpgradeSlice(UP::Element::MinimapButton);ApplyNativeUpgradedLayout(r,plan);
        if(widthChanged)Memory::Write(r.frame.body+0x58,.777f);if(pointsChanged)PointCall(r.frame.body,0,7,root+0xB4,3,.777f,.888f,0);
        const auto foreign=UpgradePoints(r.frame.body);ApplyNativeUpgradedLayout(r,plan);Leaving();
        check(Memory::Value<float>(r.frame.body+0x58)==(widthChanged?.777f:.12f)&&UpgradePoints(r.frame.body)==(pointsChanged?foreign:baseline),"competing width and anchor edits yield ownership independently through teardown");
    }
    for(unsigned invalid=0;invalid<13;++invalid){
        NativeUpgrade();r=UpgradeRecord(0x3F4);plan=UpgradeSlice(UP::Element::Portrait);const auto baseline=UpgradePoints(r.frame.body);const auto width=Memory::Value<float>(r.frame.body+0x58);
        if(invalid==0)plan.width.value=std::numeric_limits<float>::quiet_NaN();
        if(invalid==1)plan.anchors[0].point=9;
        if(invalid==2){plan.anchorCount=2;plan.anchors[1]=plan.anchors[0];}
        if(invalid==3)plan.anchors[0].relative=static_cast<UP::Relative>(255);
        if(invalid==4)plan.anchorCount=3;
        if(invalid==5)plan.modelXScale={UP::Scalar::Set,.7f};
        if(invalid==6)plan.coverWidth={UP::Scalar::Set,.02f};
        if(invalid==7)plan.visibility=UP::Visibility::Show;
        if(invalid==8)Memory::Write(root+0x424,uintptr_t{});
        if(invalid==9)Memory::Write(root+0x424,Object(92));
        if(invalid==10)plan.points=UP::Points::Restore;
        if(invalid==11)plan.width.action=static_cast<UP::Scalar>(255);
        if(invalid==12)plan.anchors[0].x=std::numeric_limits<float>::infinity();
        check(!ApplyNativeUpgradedLayout(r,plan)&&!mutations()&&UpgradePoints(r.frame.body)==baseline&&Memory::Value<float>(r.frame.body+0x58)==width,"unsupported components malformed plans and invalid relative frames reject before writes");Leaving();
    }
    for(int action:{1,2,3,4,9,11,12,15,100,101,102,103})for(int phase:{0,1,2}){
        NativeUpgrade();r=UpgradeRecord(0x3F4);plan=UpgradeSlice(UP::Element::Portrait);plan.width={}; // Isolate point-stage callbacks.
        callback=action;callbackPhase=phase;callbackBody=r.frame.body;upgradeNestedRecord=r;upgradeNestedPlan=plan;epochMutationCount=0;
        const auto ok=ApplyNativeUpgradedLayout(r,plan);bool valid=!g_upgradeWriting;
        if(action==4||action==102)valid=valid&&ok&&!reentrantMutations;
        else valid=valid&&!ok;
        if(action==12)valid=valid&&UpgradePoints(r.frame.body)[4].x==.456f&&mutations()==epochMutationCount;
        if(action==103)valid=valid&&UpgradePoints(r.frame.body)[8].x==.777f;
        if(action==1||action==11||action==12||action==15||action==103)valid=valid&&g_layout.empty();
        check(valid,"native callbacks stop on retirement map epochs root loss reuse and external edits while blocking reentry");Leaving();
    }
    for(int action:{1,2,3,4,9,11,12,15,100,101,102,103}){
        NativeUpgrade();r=UpgradeRecord(0x3F4);plan=UpgradeSlice(UP::Element::Portrait);
        callback=action;callbackPhase=2;callbackBody=r.frame.body;upgradeNestedRecord=r;upgradeNestedPlan=plan;epochMutationCount=0;
        const auto ok=ApplyNativeUpgradedLayout(r,plan);bool valid=!g_upgradeWriting;
        if(action==4||action==102)valid=valid&&ok&&!reentrantMutations;else valid=valid&&!ok;
        if(action==12)valid=valid&&UpgradePoints(r.frame.body)[4].x==.456f&&mutations()==epochMutationCount;
        if(action==103)valid=valid&&UpgradePoints(r.frame.body)[8].x==.777f;
        check(valid,"width-refresh callbacks revalidate map lifetime and all relative references before any anchor writes");Leaving();
    }
    NativeUpgrade();r=UpgradeRecord(0x408);plan=UpgradeSlice(UP::Element::MinimapButton);callback=104;callbackPhase=2;callbackBody=r.frame.body;
    check(ApplyNativeUpgradedLayout(r,plan)&&Memory::Value<float>(r.frame.body+0x58)==.777f&&r.widthBlocked,"width refresh callback external edit is preserved without blocking anchor ownership");Leaving();
    check(Memory::Value<float>(r.frame.body+0x58)==.777f,"external width written during refresh survives map leave");
    NativeUpgrade();UpgradeRecord(0x408);UpgradeRecord(0x3F4);
    const auto firstSlot=g_layout.begin()->first,secondSlot=firstSlot==0x408?0x3F4u:0x408u;
    auto firstRecord=g_layout.at(firstSlot),secondRecord=g_layout.at(secondSlot);
    PointCall(secondRecord.frame.body,0,0,bodies[90],0,.123f,.234f,0);
    UP::Plan owned;owned.points=UP::Points::Replace;owned.anchorCount=1;owned.anchors[0]={6,UP::Relative::GameUi,6,.2f,.3f,false};owned.width={UP::Scalar::Set,.064f};
    const bool both=ApplyNativeUpgradedLayout(firstRecord,owned)&&ApplyNativeUpgradedLayout(secondRecord,owned);
    const auto secondWritten=UpgradePoints(secondRecord.frame.body);
    callback=100;callbackPhase=2;callbackBody=firstRecord.frame.body;Leaving();
    check(both&&UpgradePoints(secondRecord.frame.body)==secondWritten,"later teardown snapshots cannot erase a relative retirement discovered by an earlier width refresh");
    for(unsigned inactive=0;inactive<4;++inactive){NativeUpgrade();r=UpgradeRecord(0x408);plan=UpgradeSlice(UP::Element::MinimapButton);const auto owner=g_thread;
        if(inactive==0)g_active=false;if(inactive==1)g_hidden=true;if(inactive==2)inGame=false;if(inactive==3)g_thread=owner+1;
        check(!ApplyNativeUpgradedLayout(r,plan)&&!mutations(),"foreign thread inactive hidden and out-of-game layouts cannot mutate native controls");g_thread=owner;g_hidden=false;Leaving();}
    bool cycles=true;for(unsigned i=0;i<128;++i){NativeUpgrade();r=UpgradeRecord(0x3F4);const auto before=UpgradePoints(r.frame.body);plan=UpgradeSlice(UP::Element::Portrait,i%5);cycles=cycles&&ApplyNativeUpgradedLayout(r,plan);Leaving();cycles=cycles&&UpgradePoints(r.frame.body)==before&&g_layout.empty()&&!g_upgradeWriting;}
    check(cycles,"128 upgraded map cycles restore anchors and leave no stale layout owner");
    NativeUpgrade();r=UpgradeRecord(0x408);plan=UpgradeSlice(UP::Element::MinimapButton);plan.width={};const auto saved=g_api.point;g_api.point=reinterpret_cast<WfeSourceInterface::Point>(NativePointProbe);layoutProbeCalls=0;bool abi=true;
    for(unsigned i=0;i<10000;++i){plan.anchors[0].x=i%2?.1f:.2f;uintptr_t before=0,after=0;__asm mov before,esp
        const bool applied=ApplyNativeUpgradedLayout(r,plan);__asm mov after,esp
        abi=abi&&applied&&before==after&&pointProbe.body==r.frame.body&&pointProbe.relative==root+0xB4&&pointProbe.point==0&&pointProbe.relativePoint==0&&pointProbe.flags==0&&pointProbe.x==plan.anchors[0].x;
    }
    g_api.point=saved;check(abi&&layoutProbeCalls==10000,"10000 first-party upgraded point calls preserve thiscall object floats flags and stack cleanup");Leaving();
    NativeUpgrade();const auto allocation=VirtualAlloc(nullptr,0x2000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    bool nativeSize=false,shortSize=false;
    if(allocation){DWORD old=0;const auto page=reinterpret_cast<uintptr_t>(allocation);
        if(VirtualProtect(reinterpret_cast<void*>(page+0x1000),0x1000,PAGE_NOACCESS,&old)){
            for(const auto size:{0x168u,0x164u}){
                const auto object=page+0x1000-size;
                std::memset(reinterpret_cast<void*>(object),0,size);Memory::Write(object,g_image.Address(0x95A760));Memory::Write(object+0x44,object);
                Memory::Write(object+0xB4,g_image.Address(0x95A848));Memory::Write(object+0xB8,9u);
                const auto frame=Describe(object);
                if(size==0x168)nativeSize=frame.frame&&frame.body==object+0xB4;
                else shortSize=!frame.body;
            }
        }VirtualFree(allocation,0,MEM_RELEASE);
    }
    check(nativeSize,"original CFrame allocation of exactly 0x168 bytes remains valid at a protected page boundary");
    check(shortSize,"truncated CFrame allocation is rejected without reading beyond its native boundary");Leaving();
    failures+=UpgradeDimensionProbe();
    return failures;
}

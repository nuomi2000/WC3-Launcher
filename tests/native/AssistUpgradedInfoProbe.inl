// Executed resource and geometry callbacks are first-party fixtures only.
namespace InfoFixture {
namespace B=WfeSourceInfoBindings;namespace P=WfeSourceInfoLayoutPlan;
struct Font {std::array<uintptr_t,9> node{};std::array<uintptr_t,0x1BC/4> graphics{};std::array<uintptr_t,8> file{};std::string path;};
std::vector<std::unique_ptr<Font>> fonts;
std::unordered_map<uintptr_t,uintptr_t> originalFonts;
unsigned next=48,fontAcquires=0,fontReleases=0,defaultReads=0;
uintptr_t panel=0,grid=0;
std::array<HeroRow,2> rows{};std::array<uintptr_t,4> members{},companions{};
bool fontAbi=true,lookupFailure=false;
std::function<void(int,uintptr_t)> runtimeCallback;
uintptr_t NewFont(const char* name,unsigned flags){
    auto f=std::make_unique<Font>();f->path=name;
    const auto n=reinterpret_cast<uintptr_t>(f->node.data()),g=reinterpret_cast<uintptr_t>(f->graphics.data()),file=reinterpret_cast<uintptr_t>(f->file.data());
    Memory::Write(n,g_image.Address(0x9645BC));Memory::Write(n+4,1u);Memory::Write(n+0x20,g);
    Memory::Write(g+0x1B8,flags);Memory::Write(g+0xA0,file);Memory::Write(file+0x1C,reinterpret_cast<uintptr_t>(f->path.c_str()));
    fonts.push_back(std::move(f));return n;
}
uintptr_t __fastcall Acquire(const char* path,unsigned flags,float height){
    ++fontAcquires;fontAbi=fontAbi&&flags==1&&height>0;const auto value=NewFont(path,flags);Callback(callbackBody,3);return value;
}
uintptr_t __fastcall Retain(uintptr_t object,uintptr_t){Memory::Write(object+4,Memory::Value<unsigned>(object+4)+1);Callback(callbackBody,4);return object;}
void __fastcall Release(uintptr_t object,uintptr_t){
    ++fontReleases;const auto count=Memory::Value<unsigned>(object+4);fontAbi=fontAbi&&count>0;
    if(count){Memory::Write(object+4,count-1);if(count==1)Memory::Write(object,uintptr_t{});}Callback(callbackBody,5);
}
void __fastcall Invalidate(uintptr_t object,uintptr_t){Callback(object,6);}
void __fastcall RefreshFont(uintptr_t object,uintptr_t,uintptr_t rect){fontAbi=fontAbi&&!rect;Callback(object,7);}
bool InitFont(WfeSourceFont::Owner& owner,uintptr_t object,WfeSourceFont::Owner::Gate gate){
    return owner.InitializeForTest(g_image,object,std::move(gate),{reinterpret_cast<uintptr_t>(&Acquire),reinterpret_cast<uintptr_t>(&Retain),
        reinterpret_cast<uintptr_t>(&Release),reinterpret_cast<uintptr_t>(&Clear),reinterpret_cast<uintptr_t>(&RefreshFont),reinterpret_cast<uintptr_t>(&Invalidate)});
}
bool ReadDefault(std::string& value,WfeSourceFont::DefaultFontResolver::Gate gate){
    ++defaultReads;if(!gate()||lookupFailure)return false;Callback(callbackBody,8);if(!gate())return false;value="Fonts\\native-default.ttf";return true;
}
uintptr_t Make(unsigned type,uintptr_t parent,bool region=false){
    if(next>=objects.size())return 0;
    const auto i=next++,object=Object(i);objects[i].fill(0);points[i]={};bodies[i]=object;
    Memory::Write(object,g_image.Address(type));Memory::Write(object+4,9u);Memory::Write(object+(region?0x74:0x6C),parent);
    Memory::Write(object+0x58,.11f);Memory::Write(object+0x5C,.07f);Memory::Write(object+0x60,region?768.f:1.f);
    if(region)Memory::Write(object+0x7C,1u);
    else{Memory::Write(object+0x90,1u);Memory::Write(object+0x94,1u);
        Memory::Write(g_image.Address(type+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(type+0x68),g_image.Address(0xBA100));}
    PointCall(object,0,0,parent,0,.011f,.022f,0);PointCall(object,0,7,parent,7,.033f,.044f,0);
    if(type==0x95CE00){const auto handle=NewFont("Fonts\\original.ttf",i%4);originalFonts[object]=handle;
        Memory::Write(object+0x8C,handle);Memory::Write(object+0x90,.013f);Memory::Write(object+0x9C,reinterpret_cast<uintptr_t>("fixture text"));}
    return object;
}
uintptr_t Child(unsigned field,unsigned type,bool region=false,uintptr_t owner=0){if(!owner)owner=panel;const auto value=Make(type,owner,region);Memory::Write(owner+field,value);return value;}
void Cleanup(){
    callback=0;callbackBody=0;Leaving();
    for(const auto& entry:originalFonts){const auto handle=Memory::Value<uintptr_t>(entry.first+0x8C);if(handle&&Memory::Value<unsigned>(handle+4))Release(handle,0);Memory::Write(entry.first+0x8C,uintptr_t{});}
}
bool Balanced(){for(const auto& f:fonts)if(f->node[1])return false;return fontAbi&&g_infoFonts.empty()&&!g_infoDeferredRestore&&!g_infoFontCalls;}
void Setup(B::Panel kind,bool full=false){
    Cleanup();fonts.clear();originalFonts.clear();if(full)NativeResources();else NativePanels();next=full?100:48;rows={};members={};companions={};
    fontAcquires=fontReleases=defaultReads=0;fontAbi=true;lookupFailure=false;
    Memory::Write(root+0xB4,g_image.Address(0x98C4D4));
    const auto info=Memory::Value<uintptr_t>(root+0x3C4),console=Memory::Value<uintptr_t>(root+0x428);
    Memory::Write(info+0x6C,console);
    constexpr unsigned types[]={0x9915F8,0x99116C,0x991678,0x991868,0x9916F8,0x991778};
    panel=Make(types[unsigned(kind)],info);Memory::Write(info+0x130+unsigned(kind)*4,panel);grid=0;
    if(kind==B::Panel::Unit){Child(0x128,0x95CE00,true);Child(0x144,0x95CABC);Child(0x148,0x95CABC);
        constexpr unsigned icons[]={0x9912CC,0x9912CC,0x991340,0x9913B4,0x991428,0x99149C,0x991510,0x991584};
        for(unsigned i=0;i<8;++i){const auto icon=Child(0x14C+i*4,icons[i]);Child(0x124,0x95CDC4,true,icon);if(i<4)Child(0x134,0x95CE00,true,icon);}
    }else if(kind==B::Panel::Building){Child(0x128,0x95CE00,true);Child(0x130,0x95CE00,true);Child(0x138,0x95CDC4,true);Child(0x134,0x95CABC);
        Child(0x13C,0x98F628);Child(0x144,0x98F628);grid=Child(0x140,0x95C928);
    }else if(kind==B::Panel::Group)grid=Child(0x130,0x95C928);
    else if(kind==B::Panel::Cargo){Child(0x128,0x95CE00,true);grid=Child(0x130,0x98F790);}
    else{Child(0x128,0x95CE00,true);if(kind==B::Panel::Item)Child(0x12C,0x95CE00,true);}
    if(kind==B::Panel::Building||kind==B::Panel::Group){
        Memory::Write(grid+0x124,2u);Memory::Write(grid+0x128,2u);
        for(unsigned i=0;i<2;++i)rows[i]={2,2,reinterpret_cast<uintptr_t>(members.data()+i*2),0};
        Memory::Write(grid+0x14C,2u);Memory::Write(grid+0x150,2u);Memory::Write(grid+0x154,reinterpret_cast<uintptr_t>(rows.data()));
        for(unsigned i=0;i<4;++i){members[i]=Make(kind==B::Panel::Group?0x9917F8:0x98F628,grid);
            if(kind==B::Panel::Group){const auto overlay=Child(0x12C,0x95C8A4,false,members[i]);Memory::Write(members[i]+0x130,Make(0x95CDC4,overlay,true));
                Child(0x134,0x98F628,false,members[i]);Child(0x138,0x98F52C,false,members[i]);Child(0x13C,0x98F52C,false,members[i]);}
        }
    }else if(kind==B::Panel::Cargo){
        Memory::Write(grid+0x134,4u);Memory::Write(grid+0x138,4u);Memory::Write(grid+0x13C,reinterpret_cast<uintptr_t>(members.data()));
        Memory::Write(grid+0x144,4u);Memory::Write(grid+0x148,4u);Memory::Write(grid+0x14C,reinterpret_cast<uintptr_t>(companions.data()));
        Memory::Write(grid+0x154,2u);Memory::Write(grid+0x158,2u);
        for(unsigned i=0;i<4;++i){members[i]=Make(0x98F720,grid);companions[i]=Make(0x95CDC4,grid,true);
            Child(0x12C,0x98F628,false,members[i]);Child(0x130,0x98F52C,false,members[i]);Child(0x134,0x98F52C,false,members[i]);}
    }
    Memory::Write(g_image.Address(0x9645BC),g_image.Address(0x17E690));Memory::Write(g_image.Address(0x9645C0),g_image.Address(0xE2170));
    g_infoFontApi={InitFont,ReadDefault};g_settings={};g_settings.InterfaceModification=true;g_layoutUi=root;
    clears=pointCalls=refreshes=0;
}
struct View {Anchors points{};float width=0,height=0;};
using Views=std::unordered_map<uintptr_t,View>;
Views Capture(const B::PlanSet& set){Views out;
    for(const auto& target:set.targets){auto& v=out[target.binding.object];ReadPoints(target.binding.object,v.points);v.width=Memory::Value<float>(target.binding.object+0x58);v.height=Memory::Value<float>(target.binding.object+0x5C);}
    auto& rootView=out[set.root.binding.object];ReadPoints(set.root.binding.object,rootView.points);rootView.width=Memory::Value<float>(set.root.binding.object+0x58);rootView.height=Memory::Value<float>(set.root.binding.object+0x5C);return out;
}
bool Equal(const Views& views){for(const auto& item:views){Anchors actual{};ReadPoints(item.first,actual);
    if(!(actual==item.second.points)||Memory::Value<float>(item.first+0x58)!=item.second.width||Memory::Value<float>(item.first+0x5C)!=item.second.height)return false;}return true;}
Views Expected(const B::PlanSet& set,const Views& baseline){auto out=baseline;auto targets=set.targets;targets.insert(targets.begin(),set.root);
    for(const auto& target:targets){auto& v=out[target.binding.object];const auto& p=target.geometry;
        if(p.width.action==UP::Scalar::Set)v.width=p.width.value;else if(p.width.action==UP::Scalar::Restore)v.width=baseline.at(target.binding.object).width;
        if(p.height.action==UP::Scalar::Set)v.height=p.height.value;else if(p.height.action==UP::Scalar::Restore)v.height=baseline.at(target.binding.object).height;
        if(p.points==UP::Points::Restore||p.points==UP::Points::RestoreMerge)v.points=baseline.at(target.binding.object).points;
        if(p.points==UP::Points::Replace)v.points={};
        for(unsigned i=0;i<p.anchorCount;++i){const auto& a=p.anchors[i];const auto relative=target.relatives[i];v.points[a.point]={true,false,relative,Memory::Value<uintptr_t>(relative),a.relativePoint,a.x,a.y};}
    }return out;
}
bool FontsRestored(){for(const auto& entry:originalFonts)if(Memory::Value<uintptr_t>(entry.first+0x8C)!=entry.second||Memory::Value<float>(entry.first+0x90)!=.013f)return false;return true;}
}
void InfoUpgradeCallback(int action,uintptr_t body){
    if(action>=180&&InfoFixture::runtimeCallback){InfoFixture::runtimeCallback(action,body);return;}
    if(action==160)Leaving();
    if(action==161){WfeSourceLayoutLifetime::Notify(body);Memory::Write(body,g_image.Address(0x95CE00));}
    if(action==162)Memory::Write(InfoFixture::panel+0x12C,uintptr_t{});
    if(action==163){const auto calls=clears+pointCalls+refreshes;Pulse();Toggle();ApplyNativeUpgradedInfo(InfoBindings::Panel::Item,3,true);reentrantMutations+=clears+pointCalls+refreshes-calls;}
    if(action==164)Memory::Write(body+0x58,.777f);
    if(action==165){Leaving();Entered();}
    if(action==166)std::swap(InfoFixture::members[0],InfoFixture::members[3]);
    if(action==167){g_settings.InterfaceModification=false;RestoreLayout();}
}
int UpgradeInfoProbe(){
    using namespace InfoFixture;int failures=0;const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    const auto savedApi=g_infoFontApi;
    for(unsigned p=0;p<6;++p)for(int ratio:{0,1,2,3,4,99}){const auto kind=B::Panel(p);Setup(kind);B::PlanSet plan;
        const bool decoded=B::BuildPlans(g_image,root,kind,ratio,true,true,plan);const auto baseline=Capture(plan);const auto expected=Expected(plan,baseline);
        const auto result=ApplyNativeUpgradedInfo(kind,ratio,true);
        check(decoded&&result.discovered==plan.targets.size()+1&&result.applied==result.discovered&&!result.stopped&&Equal(expected),
            "All six native information panels apply every resolved role dimension and relative anchor across ratio fallbacks");
        if(kind==B::Panel::Item)check(fontAcquires==2&&defaultReads==1&&g_infoFonts.size()==2&&Memory::Value<float>(plan.targets[0].binding.object+0x90)==plan.targets[0].geometry.fontHeight.value,
            "Item title and description use the resolved default font under two exact restoration owners");
        else check(!fontAcquires&&!defaultReads&&g_infoFonts.empty(),"Geometry-only information roles never try to load a font for textures or buttons");
        Leaving();check(Equal(baseline)&&FontsRestored(),"Map leave restores native information geometry and exact original font resources");Cleanup();check(Balanced(),"Information panel native references are balanced after game teardown");
    }
    Setup(B::Panel::Item);B::PlanSet item;B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,item);const auto baseline=Capture(item);
    ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
    // R-03: A steady second info pass where fonts already match must not bump g_infoNativeSerial via InfoFontReadCall
    {
        const auto serialBefore=g_infoNativeSerial;
        const auto acquiresBefore=fontAcquires;
        const auto steadySecond=ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
        check(steadySecond.applied==3&&!steadySecond.stopped&&fontAcquires==acquiresBefore&&g_infoNativeSerial==serialBefore,
            "R-03 Steady upgraded info pass reuses InfoFontReadCall without bumping g_infoNativeSerial or re-running redundant MatchesComplete");
    }
    B::PlanSet standard;B::BuildPlans(g_image,root,B::Panel::Item,3,false,true,standard);
    const auto switched=ApplyNativeUpgradedInfo(B::Panel::Item,3,false);
    check(switched.applied==3&&Equal(Expected(standard,baseline)),"Standard mode applies original item font sizes and widths while retaining the first restoration baseline");
    g_settings.InterfaceModification=false;ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
    check(Equal(baseline)&&FontsRestored()&&g_layout.empty()&&g_infoFonts.empty(),"Disabling the master restores actual originals rather than the standard-mode preset");Cleanup();check(Balanced(),"Master disable releases all held font references");
    Setup(B::Panel::Item);B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,item);const auto failedBaseline=Capture(item);lookupFailure=true;
    const auto failed=ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
    check(!failed.applied&&Equal(failedBaseline)&&!fontAcquires,"Failed native default-font lookup performs no information geometry or font writes");Cleanup();check(Balanced(),"Failed font preflight retains no resource references");
    for(unsigned fault=0;fault<2;++fault){Setup(B::Panel::Item);ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
        B::BuildPlans(g_image,root,B::Panel::Item,1,true,true,item);const auto before=Capture(item);const auto description=item.targets[1].binding.object;
        const auto handle=Memory::Value<uintptr_t>(description+0x8C),text=Memory::Value<uintptr_t>(description+0x9C);
        if(fault==0)Memory::Write(handle,uintptr_t{});else Memory::Write(description+0x9C,uintptr_t{1});
        const auto invalid=ApplyNativeUpgradedInfo(B::Panel::Item,1,true);
        check(!invalid.applied&&Equal(before),"A previously bound font with invalid resources or text rejects the entire next information pass before geometry writes");
        Memory::Write(handle,g_image.Address(0x9645BC));Memory::Write(description+0x9C,text);Cleanup();check(Balanced(),"Repairing malformed cached font input retains complete cleanup ownership");
    }
    for(int action:{160,161,162,163,165,167})for(unsigned phase:{0u,1u,2u,3u,4u,5u,6u,7u,8u}){Setup(B::Panel::Item);B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,item);
        const auto before=Capture(item);callback=action;callbackPhase=phase;callbackBody=item.targets[0].binding.object;
        const auto result=ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
        if(action==163)check(result.applied==3&&!result.stopped&&!reentrantMutations,"Information geometry font and lookup callbacks cannot reenter the controller or utility mutations");
        else if(action==160||action==167)check((phase==8?!result.applied:result.stopped)&&Equal(before)&&FontsRestored()&&g_infoFonts.empty(),
            "Leave or disable during geometry acquisition reference invalidation refresh or default lookup restores after native calls return");
        else check(result.applied<3,"Information callbacks stop stale writes after sibling replacement retirement or a map epoch change");
        Cleanup();check(Balanced(),"Cancellation during every information native stage releases each lease exactly once");
    }
    Setup(B::Panel::Building);B::PlanSet building;B::BuildPlans(g_image,root,B::Panel::Building,3,true,true,building);const auto buildingBefore=Capture(building);
    members[3]=members[0];const auto alias=ApplyNativeUpgradedInfo(B::Panel::Building,3,true);
    check(alias.applied==12&&g_layout.count(unsigned(members[0]))==1,"Aliased matrix members share one physical restoration owner");Leaving();check(Equal(buildingBefore),"Aliased information targets restore once from the true original geometry");Cleanup();check(Balanced(),"Aliased geometry does not introduce font leases");
    Setup(B::Panel::Cargo);B::PlanSet cargo;B::BuildPlans(g_image,root,B::Panel::Cargo,3,true,true,cargo);callback=166;callbackPhase=0;callbackBody=cargo.targets[2].binding.object;
    const auto reordered=ApplyNativeUpgradedInfo(B::Panel::Cargo,3,true);check(reordered.stopped&&reordered.applied<reordered.discovered,"Cargo member reorder during a native callback cancels the remaining plan");Cleanup();check(Balanced(),"Cargo callback cancellation has no resource leaks");
    Setup(B::Panel::Unit);B::PlanSet unit;B::BuildPlans(g_image,root,B::Panel::Unit,3,true,true,unit);auto unitBefore=Capture(unit);
    const auto bar=unit.targets[1].binding.object;callback=164;callbackPhase=2;callbackBody=bar;
    const auto foreign=ApplyNativeUpgradedInfo(B::Panel::Unit,3,true);Leaving();unitBefore[bar].width=.777f;
    check(!foreign.stopped&&Equal(unitBefore),"Foreign width edits made inside native refresh survive while independent information components restore");Cleanup();check(Balanced(),"Foreign geometry ownership has no effect on font resource lifetime");
    Setup(B::Panel::Item);B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,item);const auto hiddenBefore=Capture(item);
    ApplyNativeUpgradedInfo(B::Panel::Item,3,true);
    check(Toggle()&&Hidden()&&FontsRestored(),"Whole-HUD hide restores information fonts before its own layout snapshot is captured");
    check(Toggle()&&!Hidden()&&ApplyNativeUpgradedInfo(B::Panel::Item,3,true).applied==3,"Showing the HUD permits information layout and font ownership to be acquired again");
    Leaving();check(Equal(hiddenBefore)&&FontsRestored(),"HUD hide show and reacquisition preserve the first true information baseline");Cleanup();check(Balanced(),"HUD suspension releases every temporary font reference");
    Setup(B::Panel::Item);B::BuildPlans(g_image,root,B::Panel::Item,3,true,true,item);const auto standardRootBefore=Capture(item);
    g_settings.InterfaceInfoBar=false;Pulse();g_settings.InterfaceInfoBar=true;ApplyNativeUpgradedInfo(B::Panel::Item,3,true);Leaving();
    check(Equal(standardRootBefore),"Legacy info-root positioning and the complete information adapter share the same original geometry owner");Cleanup();check(Balanced(),"Sharing the info root cannot duplicate font cleanup ownership");
    Setup(B::Panel::Item);InfoResult workerResult;const auto calls=clears+pointCalls+refreshes;
    std::thread worker([&]{workerResult=ApplyNativeUpgradedInfo(B::Panel::Item,3,true);});worker.join();
    check(!workerResult.discovered&&!workerResult.applied&&calls==clears+pointCalls+refreshes&&!fontAcquires&&!defaultReads,"Foreign-thread information dispatch performs no geometry font or skin lookup calls");Cleanup();check(Balanced(),"Foreign-thread dispatch leaves no lifetime state to clean up");
    bool cycles=true;
    constexpr unsigned targetCounts[]={16,12,23,18,3,2};
    for(unsigned cycle=0;cycle<128;++cycle){const auto kind=B::Panel(cycle%6);Setup(kind);B::PlanSet set;B::BuildPlans(g_image,root,kind,cycle%4+1,true,true,set);
        const auto before=Capture(set);const auto result=ApplyNativeUpgradedInfo(kind,cycle%4+1,true);Leaving();
        cycles=cycles&&result.applied==targetCounts[cycle%6]&&!result.stopped&&Equal(before)&&FontsRestored();Cleanup();cycles=cycles&&Balanced();}
    check(cycles,"128 six-panel entry leave and reused-address cycles preserve original geometry fonts and all resource references");
    g_infoFontApi=savedApi;return failures;
}

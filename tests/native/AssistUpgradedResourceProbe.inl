// Native objects below are first-party fixtures. No original code is executed.
struct ResourceNode {uintptr_t previous=0,next=0,object=0;};
std::array<ResourceNode,9> resourceNodes{};
uintptr_t ResourceObject(unsigned i){return Object(77+i);}
void NativeResources(){
    NativeController();resourceNodes={};const auto bar=Memory::Value<uintptr_t>(root+0x3CC);
    g_settings.InterfaceResourceBar=true;
    for(unsigned i=0;i<9;++i){const auto object=ResourceObject(i);bodies[77+i]=object;
        Memory::Write(object,g_image.Address(i<3?0x95CDC4:0x95CE00));Memory::Write(object+4,9u);
        Memory::Write(object+0x44,uintptr_t{});Memory::Write(object+0x74,bar);Memory::Write(object+0x7C,1u);
        Memory::Write(object+0x58,.04f+.001f*i);Clear(object,0,0);
        PointCall(object,0,0,root+0xB4,0,.02f*i,.05f,0);PointCall(object,0,7,root+0xB4,7,.03f,.04f,0);
        resourceNodes[i]={i?reinterpret_cast<uintptr_t>(&resourceNodes[i-1]):0,
            i<8?reinterpret_cast<uintptr_t>(&resourceNodes[i+1]):0,object};
    }
    Memory::Write(bar+0xD8,reinterpret_cast<uintptr_t>(resourceNodes.data()));
    Memory::Write(bar+0x148,ResourceObject(7));Memory::Write(bar+0x14C,ResourceObject(8));
    clears=refreshes=pointCalls=visibility=reentrantMutations=0;
}
void ResourceUpgradeCallback(int action,uintptr_t body){
    const auto bar=Memory::Value<uintptr_t>(root+0x3CC);
    if(action==140)WfeSourceLayoutLifetime::Notify(bar);
    if(action==141)WfeSourceLayoutLifetime::Notify(body);
    if(action==142)std::swap(resourceNodes[0].object,resourceNodes[3].object);
    if(action==143)Memory::Write(body+0x74,Memory::Value<uintptr_t>(root+0x3D0));
    if(action==144)Memory::Write(bar+0x148,ResourceObject(3));
    if(action==145){const auto before=clears+pointCalls+refreshes+visibility;Pulse();Toggle();ApplyNativeUpgradedInterface(4,true);
        reentrantMutations+=clears+pointCalls+refreshes+visibility-before;}
    if(action==146){Leaving();Entered();}
    if(action==147)resourceNodes[1].next=reinterpret_cast<uintptr_t>(&resourceNodes[0]);
    if(action==148)Memory::Write(bar,g_image.Address(0x98EF64));
    if(action==149)Memory::Write(body+0x58,.777f);
}
int UpgradeResourceProbe(){
    int failures=0;const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';if(!ok)++failures;};
    constexpr uint32_t normal[]={0xBC75C28F,0x3D4CCCCD,0x3DEB851F,0xBE9851EC,0xBE6E147B,0xBE2B851F,0xBDBD70A4};
    constexpr uint32_t wide[]={0xBCCCCCCD,0x3CB020C5,0x3D851EB8,0xBEA66666,0xBE8F5C29,0xBE7126E9,0xBE30A3D7};
    const auto point=[&](uintptr_t object,unsigned index,uintptr_t relative,float x,float y){Anchors a{};
        return ReadPoints(object,a)&&a[index].present&&!a[index].absolute&&a[index].relative==relative&&a[index].point==index&&a[index].x==x&&a[index].y==y;};
    NativeResources();const auto nativeList=ResourceItems(root);
    check(nativeList.valid&&nativeList.regions.size()==7&&nativeList.fonts[0]==ResourceObject(7)&&nativeList.fonts[1]==ResourceObject(8),
        "Resource fixture reproduces the verified native parent ABI seven-member list and two font fields");Leaving();
    for(const int ratio:{0,1,2,3,4,99}){
        NativeResources();const auto baseline=ControllerBaseline();const auto bar=Memory::Value<uintptr_t>(root+0x3CC);
        const auto applied=ApplyNativeUpgradedInterface(ratio,true);bool geometry=true;
        for(unsigned i=0;i<7;++i){const auto object=ResourceObject(i);const auto expected=FloatBits((ratio==3||ratio==4?wide:normal)[i]);
            geometry&=point(object,i<3?0:2,bar,expected,FloatBits(0xBB4CCCCD))&&points[77+i][7].vtable!=0&&
                Memory::Value<float>(object+0x58)==(i<3?FloatBits(ratio==3||ratio==4?0x3C23D70A:0x3C4CCCCD):.04f+.001f*i);
        }
        check(applied.discovered==66&&applied.applied==66&&!applied.skipped&&!applied.stopped&&geometry,
            "Resource controller preserves native first-seven list order and table geometry for every ratio");
        if(ratio==0&&applied.applied!=66){const auto list=ResourceItems(root);
            std::cerr<<"resource diagnostics: targets="<<applied.discovered<<" applied="<<applied.applied<<" skipped="<<applied.skipped<<" stopped="<<applied.stopped
                <<" valid="<<list.valid<<" regions="<<list.regions.size()<<" parent="<<std::hex<<Memory::Value<uintptr_t>(bar)-g_image.base<<std::dec<<'\n';
            for(unsigned i=0;i<9;++i){const auto frame=Describe(ResourceObject(i));std::cerr<<i<<": body="<<bool(frame.body)<<" parent="<<(frame.regionParent==bar)<<'\n';}}
        check(point(ResourceObject(7),1,root+0xB4,FloatBits(0xBD3851EC),FloatBits(0xBDCCCCCD))&&
            point(ResourceObject(8),1,root+0xB4,FloatBits(0x3D19999A),FloatBits(0xBDCCCCCD)),
            "Two native direct resource font fields use GameUI point one");
        ApplyNativeUpgradedInterface(ratio,false);bool standard=true;
        for(unsigned i=0;i<7;++i){Anchors actual{};ReadPoints(ResourceObject(i),actual);
            standard&=actual==baseline[57+i].frame.original&&Memory::Value<float>(ResourceObject(i)+0x58)==baseline[57+i].width;}
        check(standard&&point(ResourceObject(7),1,root+0xB4,FloatBits(0xBD3851EC),FloatBits(0xBDCCCCCD)),
            "Standard mode restores saved regions while keeping direct font placement");
        Leaving();check(ControllerRestored(baseline),"Leaving restores resource widths anchors and existing controller geometry");
    }
    NativeResources();auto bar=Memory::Value<uintptr_t>(root+0x3CC);
    Memory::Write(bar+0x148,ResourceObject(3));Memory::Write(bar+0x14C,ResourceObject(5));
    const auto overlapBaseline=ControllerBaseline();const auto overlap=ApplyNativeUpgradedInterface(3,true);
    check(overlap.discovered==64&&overlap.applied==64&&!overlap.skipped&&g_layout.count(unsigned(ResourceObject(3)))==1&&
        point(ResourceObject(3),1,root+0xB4,FloatBits(0xBD3851EC),FloatBits(0xBDCCCCCD))&&
        point(ResourceObject(3),2,bar,FloatBits(0xBEA66666),FloatBits(0xBB4CCCCD)),
        "Direct fonts overlapping saved regions merge both points under one snapshot owner");
    ApplyNativeUpgradedInterface(3,false);
    Anchors overlapStandard{};ReadPoints(ResourceObject(3),overlapStandard);
    check(overlapStandard==overlapBaseline[60].frame.original,"Standard resource restore supersedes the earlier direct edit for overlapping fonts");
    Leaving();check(ControllerRestored(overlapBaseline),"Overlapping resource members restore once on leave");

    NativeResources();bar=Memory::Value<uintptr_t>(root+0x3CC);Memory::Write(ResourceObject(0),g_image.Address(0x95CE00));
    Memory::Write(bar+0x148,ResourceObject(0));const auto firstFontBaseline=ControllerBaseline();const auto firstFont=ApplyNativeUpgradedInterface(1,true);
    check(firstFont.applied==65&&!firstFont.skipped&&point(ResourceObject(0),0,bar,FloatBits(0xBC75C28F),FloatBits(0xBB4CCCCD))&&
        point(ResourceObject(0),1,root+0xB4,FloatBits(0xBD3851EC),FloatBits(0xBDCCCCCD))&&Memory::Value<float>(ResourceObject(0)+0x58)==FloatBits(0x3C4CCCCD),
        "An overlapping font in the first three native positions retains both anchors and icon width semantics");
    Leaving();check(ControllerRestored(firstFontBaseline),"First-three overlapping font restores original width and anchors once");

    NativeResources();bar=Memory::Value<uintptr_t>(root+0x3CC);
    SYSTEM_INFO system{};GetSystemInfo(&system);const auto page=system.dwPageSize;
    const auto guard=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    DWORD oldProtect=0;const bool protectedPage=guard&&VirtualProtect(guard+page,page,PAGE_NOACCESS,&oldProtect);
    if(protectedPage){const auto exact=reinterpret_cast<uintptr_t>(guard+page-0x164);std::memcpy(reinterpret_cast<void*>(exact),reinterpret_cast<void*>(bar),0x164);
        Memory::Write(root+0x3CC,exact);check(ResourceBar(root)==exact,"Exact native 0x164 resource allocation ending at a guard page is accepted");
        const auto shortParent=reinterpret_cast<uintptr_t>(guard+page-0x160);std::memmove(reinterpret_cast<void*>(shortParent),reinterpret_cast<void*>(exact),0x160);
        Memory::Write(root+0x3CC,shortParent);check(!ResourceBar(root),"Resource parent shorter than its native allocation is rejected before field reads");
        Memory::Write(root+0x3CC,bar);const auto region=reinterpret_cast<uintptr_t>(guard+page-0xC4);
        std::memcpy(reinterpret_cast<void*>(region),reinterpret_cast<void*>(ResourceObject(7)),0xC4);
        check(ResourceRegion(region,bar,true)&&Describe(region).body==region&&!ResourceRegion(region+4,bar,true),
            "Exact 0xC4 resource font allocation is accepted at a guard page while shifted incomplete objects are rejected");
    }else check(false,"Resource native allocation boundary fixture is available");
    if(guard)VirtualFree(guard,0,MEM_RELEASE);Leaving();

    NativeResources();Memory::Write(ResourceObject(0),g_image.Address(0x95CE00));
    const auto mixed=ApplyNativeUpgradedInterface(1,true);
    check(mixed.applied==66&&Memory::Value<float>(ResourceObject(0)+0x58)==FloatBits(0x3C4CCCCD),
        "Resource list preserves live mixed region types rather than filtering textures");Leaving();
    NativeResources();bar=Memory::Value<uintptr_t>(root+0x3CC);Memory::Write(bar+0x148,uintptr_t{});Memory::Write(bar+0x14C,uintptr_t{});
    const auto lazy=ApplyNativeUpgradedInterface(1,true);
    check(lazy.discovered==64&&lazy.applied==64&&!lazy.skipped,"Missing optional direct resource fonts are accepted");Leaving();
    NativeResources();resourceNodes[2].next=0;const auto shortList=ApplyNativeUpgradedInterface(1,true);
    check(shortList.discovered==62&&shortList.applied==62&&!shortList.skipped,"Short native resource prefixes retain original indices");Leaving();

    for(unsigned fault=0;fault<6;++fault){NativeResources();bar=Memory::Value<uintptr_t>(root+0x3CC);
        if(fault==0)resourceNodes[2].next=reinterpret_cast<uintptr_t>(&resourceNodes[0]);
        if(fault==1)resourceNodes[2].object=ResourceObject(0);
        if(fault==2)Memory::Write(ResourceObject(3)+0x74,Memory::Value<uintptr_t>(root+0x3D0));
        if(fault==3)Memory::Write(bar+0x148,ResourceObject(0));
        if(fault==4)Memory::Write(bar+0x14C,ResourceObject(7));
        if(fault==5)Memory::Write(ResourceObject(4),g_image.Address(0x95C8A4));
        const auto result=ApplyNativeUpgradedInterface(1,true);
        check(result.discovered==57&&result.applied==57&&result.skipped==1&&Memory::Value<float>(ResourceObject(0)+0x58)==.04f,
            "Malformed resource lists types parents cycles or duplicate direct fields reject the whole resource group before writes");Leaving();
    }
    NativeResources();const auto hiddenBaseline=ControllerBaseline();g_settings.InterfaceResourceBar=false;
    const auto hidden=ApplyNativeUpgradedInterface(3,true);bool unchanged=true;
    for(unsigned i=0;i<9;++i){Anchors actual{};ReadPoints(ResourceObject(i),actual);unchanged&=actual==hiddenBaseline[57+i].frame.original;}
    check(hidden.applied==66&&!hidden.stopped&&unchanged&&Memory::Value<uint32_t>(Memory::Value<uintptr_t>(root+0x3CC)+0x94)==0,
        "Hidden resource parent leaves all child geometry unchanged");Leaving();
    check(ControllerRestored(hiddenBaseline),"Hidden resource parent restores original visibility on leave");

    for(int action=140;action<=149;++action){NativeResources();const auto baseline=ControllerBaseline();
        callback=action;callbackPhase=0;callbackBody=ResourceObject(0);
        const auto result=ApplyNativeUpgradedInterface(3,true);
        if(action==145)check(!result.stopped&&result.applied==66&&!reentrantMutations,"Resource callbacks reject nested full-controller pulse and utility mutations");
        else if(action==149){Leaving();check(!result.stopped&&result.applied==66&&Memory::Value<float>(ResourceObject(0)+0x58)==.777f,
            "Foreign resource geometry written inside a native callback is not overwritten during restoration");}
        else check(result.stopped&&result.applied<=57&&Memory::Value<float>(ResourceObject(1)+0x58)==baseline[58].width,
            "Resource callbacks stop the whole pass on parent or child retirement reparenting reorder field replacement or map transition");
        callback=0;callbackBody=0;
        if(action==147)resourceNodes[1].next=reinterpret_cast<uintptr_t>(&resourceNodes[2]);
        Leaving();
        if(action==145||action==147)check(ControllerRestored(baseline),"Reentry or repaired resource list preserves original restoration baselines");
    }
    NativeResources();const auto foreignBaseline=ControllerBaseline();ApplyNativeUpgradedInterface(1,true);
    Memory::Write(ResourceObject(1)+0x58,.654f);ApplyNativeUpgradedInterface(3,true);Leaving();
    check(Memory::Value<float>(ResourceObject(1)+0x58)==.654f&&Memory::Value<float>(ResourceObject(0)+0x58)==foreignBaseline[57].width,
        "Foreign resource width is preserved while other resource widths restore normally");
    bool cycles=true;for(unsigned i=0;i<128;++i){NativeResources();const auto baseline=ControllerBaseline();
        const auto result=ApplyNativeUpgradedInterface(i%4+1,true);Leaving();cycles&=result.applied==66&&!result.stopped&&ControllerRestored(baseline);}
    check(cycles,"128 native resource controller entry leave cycles retain one owner and complete baselines");
    return failures;
}

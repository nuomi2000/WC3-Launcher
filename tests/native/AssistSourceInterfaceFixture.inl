    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    const DWORD size=nt->OptionalHeader.SizeOfImage;
    auto copy=static_cast<BYTE*>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    if(!copy)return false;
    size_t offset=0;
    while(offset<size){
        MEMORY_BASIC_INFORMATION info{};if(!VirtualQuery(reinterpret_cast<void*>(base+offset),&info,sizeof(info)))return false;
        const auto length=(std::min)(size-offset,info.RegionSize-(base+offset-reinterpret_cast<uintptr_t>(info.BaseAddress)));
        if(info.State==MEM_COMMIT&&!(info.Protect&(PAGE_GUARD|PAGE_NOACCESS)))std::memcpy(copy+offset,reinterpret_cast<void*>(base+offset),length);
        offset+=length;
    }
    const auto reloc=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    const uint32_t delta=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(copy)-base);
    size_t at=reloc.VirtualAddress,end=at+reloc.Size;
    while(at+sizeof(IMAGE_BASE_RELOCATION)<=end){
        const auto block=reinterpret_cast<const IMAGE_BASE_RELOCATION*>(copy+at);
        if(block->SizeOfBlock<sizeof(*block)||at+block->SizeOfBlock>end)return false;
        const auto entries=reinterpret_cast<const WORD*>(block+1);
        for(unsigned i=0;i<(block->SizeOfBlock-sizeof(*block))/2;++i){
            const auto kind=entries[i]>>12;const auto rva=block->VirtualAddress+(entries[i]&0xFFF);
            if(kind==IMAGE_REL_BASED_HIGHLOW&&rva+4<=size)*reinterpret_cast<uint32_t*>(copy+rva)+=delta;
            else if(kind!=IMAGE_REL_BASED_ABSOLUTE)return false;
        }
        at+=block->SizeOfBlock;
    }
    destination={reinterpret_cast<uintptr_t>(copy),size};
    return FlushInstructionCache(GetCurrentProcess(),copy,size)!=FALSE;
}

struct NativePoint{uintptr_t vtable=0,relative=0;uint32_t point=0;float x=0,y=0;};
std::array<std::array<uintptr_t,0x800/4>,220> objects{};
std::array<std::array<NativePoint,9>,220> points{};
std::array<uintptr_t,220> bodies{};
struct HeroRow{uint32_t capacity=1,count=1;uintptr_t items=0;uint32_t unused=0;};
std::array<HeroRow,7> heroRows{};std::array<uintptr_t,7> heroButtons{};
unsigned heroStates=0;uintptr_t heroSeen=0;uint32_t heroValue=0;
int heroAction=0;
POINT pointerPoint{125,100};RECT pointerRect{0,0,1000,600};
bool pointerWindow=true,pointerFocus=true,pointerIconic=false,pointerCursorOk=true,pointerClientOk=true,pointerRectOk=true;
unsigned pointerReads=0,layoutProbeCalls=0;int pointerAction=0;
unsigned epochMutationCount=0;
void InventoryCallback(int action);
void BoardCallback(int action);
void UpgradeCallback(int action,uintptr_t body);
void VisualCallback(int action,uintptr_t body);
void ControllerCallback(int action,uintptr_t body);
void HeroUpgradeCallback(int action,uintptr_t body);
void ResourceUpgradeCallback(int action,uintptr_t body);
void InfoUpgradeCallback(int action,uintptr_t body);
HWND pointerNativeWindow=nullptr;
struct PointProbe{uintptr_t body=0,relative=0;uint32_t point=0,relativePoint=0,flags=0;float x=0,y=0;} pointProbe;
uintptr_t root=0;bool inGame=true;unsigned clears=0,refreshes=0,pointCalls=0,visibility=0,reentrantMutations=0;int callback=0,callbackPhase=0;uintptr_t callbackBody=0;
uintptr_t Object(size_t i){return reinterpret_cast<uintptr_t>(objects[i].data());}
bool InGame(){return inGame;}uintptr_t Ui(){return root;}
size_t Index(uintptr_t body){for(size_t i=0;i<bodies.size();++i)if(bodies[i]==body)return i;return bodies.size();}
void Callback(uintptr_t body,int phase){if(phase!=callbackPhase||(callbackBody&&callbackBody!=body))return;const auto value=callback;callback=0;
    if(value==1)Leaving();
    if(value==2){WfeSourceLayoutLifetime::Notify(body);Memory::Write(body,uintptr_t{});}
    if(value==3)root=0;
    if(value==4){const auto before=clears+refreshes+pointCalls+visibility;Pulse();reentrantMutations+=clears+refreshes+pointCalls+visibility-before;}
    if(value==5)WfeSourceLayoutLifetime::Notify(bodies[39]);
    if(value==6){const auto object=Object(Index(body));const auto r=Describe(object);
        if(r.frame)Memory::Write(object+0xB0,Memory::Value<uint32_t>(object+0xB0)^1u);
        else Memory::Write(body+0x94,Memory::Value<uint32_t>(body+0x94)?0u:1u);
    }
    if(value==7){Memory::Write(body+0x90,0u);Memory::Write(body+0x94,0u);}
    if(value==8){const auto i=Index(body);if(i<points.size())for(auto& p:points[i])if(p.vtable)p.x=.333f;}
    if(value==9){const auto vt=Memory::Value<uintptr_t>(body);WfeSourceLayoutLifetime::Notify(body);Memory::Write(body,vt);}
    if(value==10){const auto console=Memory::Value<uintptr_t>(root+0x428);const auto r=Describe(console);WfeSourceLayoutLifetime::Notify(r.body);}
    if(value==11){Leaving();Entered();}
    if(value==12){Leaving();Entered();const auto i=Index(body);if(i<points.size()){
        auto& p=points[i][4];p={g_image.Address(0x95D470),root+0xB4,4,.456f,.789f};Memory::Write(body+8+4*4,reinterpret_cast<uintptr_t>(&p));}
        epochMutationCount=clears+refreshes+pointCalls+visibility;}
    if(value==13){const auto parent=Memory::Value<uintptr_t>(root+0x428);WfeSourceLayoutLifetime::Notify(parent);}
    if(value==14){const auto parent=Memory::Value<uintptr_t>(root+0x3C4);WfeSourceLayoutLifetime::Notify(parent);}
    if(value==15)WfeSourceLayoutLifetime::Notify(root+0xB4);
    if(value>=160)InfoUpgradeCallback(value,body);else if(value>=140)ResourceUpgradeCallback(value,body);else if(value>=130)HeroUpgradeCallback(value,body);else if(value>=120)ControllerCallback(value,body);else if(value>=110)VisualCallback(value,body);else if(value>=100)UpgradeCallback(value,body);else if(value>=20)BoardCallback(value);else if(value>=16)InventoryCallback(value);
}
void __fastcall Clear(uintptr_t body,uintptr_t,uint32_t){++clears;for(unsigned i=0;i<9;++i)Memory::Write(body+8+i*4,uintptr_t{});Callback(body,0);}
void __fastcall PointCall(uintptr_t body,uintptr_t,uint32_t point,uintptr_t relative,uint32_t relativePoint,float x,float y,uint32_t){
    ++pointCalls;const auto i=Index(body);if(i>=points.size()||point>=9)return;
    auto& p=points[i][point];p={g_image.Address(0x95D470),relative,relativePoint,x,y};Memory::Write(body+8+point*4,reinterpret_cast<uintptr_t>(&p));Callback(body,1);
}
void __fastcall AbsoluteCall(uintptr_t body,uintptr_t,uint32_t point,float x,float y,uint32_t){
    ++pointCalls;const auto i=Index(body);if(i>=points.size()||point>=9)return;
    // Absolute native anchors contain two floats immediately after the vtable.
    auto& p=points[i][point];p={g_image.Address(0x95D45C)};std::memcpy(&p.relative,&x,4);std::memcpy(&p.point,&y,4);
    Memory::Write(body+8+point*4,reinterpret_cast<uintptr_t>(&p));Callback(body,1);
}
void __fastcall Refresh(uintptr_t body,uintptr_t,uint32_t){++refreshes;Callback(body,2);}
__declspec(noinline) void __fastcall NativePointProbe(uintptr_t body,uintptr_t unused,uint32_t point,uintptr_t relative,uint32_t relativePoint,float x,float y,uint32_t flags){
    ++layoutProbeCalls;pointProbe={body,relative,point,relativePoint,flags,x,y};PointCall(body,unused,point,relative,relativePoint,x,y,flags);
}
unsigned regionCalls=0;uintptr_t regionSeen=0,regionMethod=0;
std::unordered_map<uintptr_t,unsigned> regionVisibility;
__declspec(noinline) void __fastcall NativeRegionProbe(uintptr_t body,uintptr_t){
    ++regionCalls;regionSeen=body;const auto flags=Memory::Value<uint32_t>(body+0x7C);
    Memory::Write(body+0x7C,regionMethod==g_image.Address(0xBF8D0)?flags&~1u:flags|1u);
}
HWND PointerWindow(){return pointerWindow?(pointerNativeWindow?pointerNativeWindow:reinterpret_cast<HWND>(Object(45))):nullptr;}
HWND WINAPI PointerForeground(){return pointerFocus?PointerWindow():nullptr;}
BOOL WINAPI PointerIconic(HWND){return pointerIconic;}
BOOL WINAPI PointerCursor(LPPOINT value){
    ++pointerReads;*value=pointerPoint;const auto action=pointerAction;pointerAction=0;
    if(action==1)Leaving();
    if(action==2){const auto tooltip=Memory::Value<uintptr_t>(root+0x1CC);WfeSourceLayoutLifetime::Notify(tooltip);}
    if(action==3){Leaving();Entered();}
    if(action==4)root=0;
    return pointerCursorOk;
}
BOOL WINAPI PointerClient(HWND,LPPOINT){return pointerClientOk;}
BOOL WINAPI PointerRect(HWND,LPRECT value){*value=pointerRect;return pointerRectOk;}
void ResetPointer(){
    pointerPoint={125,100};pointerRect={0,0,1000,600};pointerWindow=pointerFocus=pointerCursorOk=pointerClientOk=pointerRectOk=true;pointerIconic=false;pointerReads=0;pointerAction=0;
    g_pointer={PointerWindow,PointerCursor,PointerClient,PointerRect,PointerForeground,PointerIconic};
}
void HeroChildren(uintptr_t method,uintptr_t object);
void Visibility(uintptr_t method,uintptr_t object){
    ++visibility;
    if((Memory::Value<uintptr_t>(object)==g_image.Address(0x95CDC4)||Memory::Value<uintptr_t>(object)==g_image.Address(0x95CE00))){
        ++regionVisibility[object];
        const auto flags=Memory::Value<uint32_t>(object+0x7C);Memory::Write(object+0x7C,method==g_image.Address(0xBF8D0)?flags&~1u:flags|1u);Callback(object,3);return;
    }
    auto r=Describe(object);if(!r.body)return;
    if(!r.frame&&method==r.show&&(r.vtable==g_image.Address(0x98EF64)||r.vtable==g_image.Address(0x993E54)||r.vtable==g_image.Address(0x992C60)||r.vtable==g_image.Address(0x990ED8)||r.vtable==g_image.Address(0x990E44))){
        const auto parent=Memory::Value<uintptr_t>(object+0x6C);
        if(!Memory::Value<uint32_t>(object+0x90)||(parent&&!Memory::Value<uint32_t>(parent+0x94)))return;
    }
    if(r.frame){auto value=Memory::Value<uint32_t>(object+0xB0);Memory::Write(object+0xB0,method==r.hide?value|1u:value&~1u);}
    else Memory::Write(r.body+0x94,method==r.hide?0u:1u);
    HeroChildren(method,object);Callback(r.body,3);
}
void HeroChildren(uintptr_t method,uintptr_t object){
    const auto r=Describe(object);
    if(r.vtable==g_image.Address(0x990ED8)){
        const auto rows=Memory::Value<uintptr_t>(object+0x154);
        if(Memory::Value<uint32_t>(object+0x124)!=7||Memory::Value<uint32_t>(object+0x128)!=1)return;
        for(unsigned i=0;i<7;++i){const auto row=Memory::Add(rows,i*0x10);if(Memory::Value<uint32_t>(row+4)!=1)continue;
            const auto child=Memory::Value<uintptr_t>(Memory::Value<uintptr_t>(row+8));const auto frame=Describe(child);if(frame.body)Visibility(method==r.hide?frame.hide:frame.show,child);}
    }else if(r.vtable==g_image.Address(0x990E44)){
        const auto child=Memory::Value<uintptr_t>(object+0x1D8);const auto frame=Describe(child);
        if(frame.body)Visibility(method==r.show&&Memory::Value<uint32_t>(object+0x1D4)?frame.show:frame.hide,child);
    }
}
void Reset(){
    g_policy.clear();g_policyUi=0;g_restoringPolicy=false;
    ClearLayoutRecords();g_layoutUi=0;g_restoringLayout=false;
    g_records.clear();g_ui=0;g_hidden=g_busy=false;g_active=false;root=Object(0);inGame=true;callback=callbackPhase=0;callbackBody=0;
    for(auto& o:objects)o.fill(0);for(auto& p:points)p={};
    Memory::Write(root,g_image.Address(0x98C3EC));Memory::Write(root+0xB4,g_image.Address(0x95C850));Memory::Write(root+0xB8,9u);
    bodies[0]=root+0xB4;
    for(size_t i=1;i<objects.size();++i){
        const auto object=Object(i);const bool frame=(i%3)!=0||i==1;
        Memory::Write(object,g_image.Address(frame?0x95B050:0x98F1E8));
        bodies[i]=frame?object+0xB4:object;
        if(frame){Memory::Write(object+0x44,object);Memory::Write(object+0xB0,(i%4)==0?1u:0u);Memory::Write(bodies[i],g_image.Address(0x95C850));}
        else Memory::Write(object+0x94,(i%4)==0?0u:1u);
        Memory::Write(bodies[i]+4,9u);Memory::Write(bodies[i]+0x58,.1f);Memory::Write(bodies[i]+0x5C,.1f);
        PointCall(bodies[i],0,0,bodies[0],0,.01f*i,.02f*i,0);
    }
    Memory::Write(root+0x3BC,Object(1));size_t next=2;
    for(const auto offset:{0x3D0,0x3CC,0x3E4,0x3FC,0x428,0x3F4,0x408,0x40C,0x410,0x414,0x418,0x3E0,0x3DC,0x3F8,0x3C0,0x3C8,0x3C4,0x3A8,0x3AC,0x1CC})Memory::Write(root+offset,Object(next++));
    const auto info=Memory::Value<uintptr_t>(root+0x3C4),commands=Memory::Value<uintptr_t>(root+0x3C8);
    Memory::Write(info+0x14C,Object(next++));Memory::Write(info+0x150,Object(next++));Memory::Write(commands+0x15C,Object(next++));
    Memory::Write(info+0x130,Object(next));Memory::Write(Object(next)+0x16C,Object(next+1));
    clears=refreshes=pointCalls=visibility=reentrantMutations=0;Entered();
}
void NativeHud(bool menuShown=true,bool resourceShown=true){
    Reset();
    for(const auto slot:{0x3D0u,0x3CCu}){
        const auto object=Memory::Value<uintptr_t>(root+slot),index=Index(Describe(object).body);bodies[index]=object;
        Memory::Write(object,g_image.Address(slot==0x3D0?0x98EF64:0x993E54));Memory::Write(object+0x44,uintptr_t{});Memory::Write(object+4,9u);
        Memory::Write(object+0x90,1u);
        Memory::Write(object+0x94,(slot==0x3D0?menuShown:resourceShown)?1u:0u);
        PointCall(object,0,0,bodies[0],0,.1f,.2f,0);
    }
    clears=refreshes=pointCalls=visibility=0;
}
void __fastcall NativeHide(uintptr_t object,uintptr_t){Visibility(g_image.Address(0xB96B0),object);}
void __fastcall NativeShow(uintptr_t object,uintptr_t){Visibility(g_image.Address(0xBA100),object);}
void NativeElements(bool shown=true){
    NativeHud();
    for(const auto slot:{0x3C0u,0x3E0u,0x3F8u}){
        const auto object=Memory::Value<uintptr_t>(root+slot),index=Index(Describe(object).body);const bool frame=slot!=0x3E0;
        bodies[index]=frame?object+0xB4:object;
        Memory::Write(object,g_image.Address(slot==0x3C0?0x99244C:slot==0x3E0?0x992C60:0x994620));
        Memory::Write(object+0x44,frame?object:uintptr_t{});
        if(frame){Memory::Write(object+0xB0,shown?0u:1u);Memory::Write(bodies[index],g_image.Address(0x95C850));}
        else{Memory::Write(object+0x90,1u);Memory::Write(object+0x94,shown?1u:0u);}
        Memory::Write(bodies[index]+4,9u);PointCall(bodies[index],0,0,bodies[0],0,.12f,.24f,0);
    }
    clears=refreshes=pointCalls=visibility=0;
}
void __fastcall NativeFrameHide(uintptr_t object,uintptr_t){Visibility(Describe(object).hide,object);}
void __fastcall NativeFrameShow(uintptr_t object,uintptr_t){Visibility(Describe(object).show,object);}
void NativeHero(){
    NativeElements();const auto grid=Memory::Value<uintptr_t>(root+0x3DC);const auto index=Index(Describe(grid).body);bodies[index]=grid;
    Memory::Write(grid,g_image.Address(0x990ED8));Memory::Write(grid+0x44,uintptr_t{});Memory::Write(grid+4,9u);Memory::Write(grid+0x90,1u);Memory::Write(grid+0x94,1u);
    Memory::Write(grid+0x124,7u);Memory::Write(grid+0x128,1u);Memory::Write(grid+0x154,reinterpret_cast<uintptr_t>(heroRows.data()));PointCall(grid,0,0,bodies[0],0,.1f,.2f,0);
    for(unsigned i=0;i<7;++i){const auto button=Object(27+i),sprite=Object(34+i);heroButtons[i]=button;heroRows[i]={1,1,reinterpret_cast<uintptr_t>(&heroButtons[i]),0};
        bodies[27+i]=button;Memory::Write(button,g_image.Address(0x990E44));Memory::Write(button+0x44,uintptr_t{});Memory::Write(button+4,9u);
        Memory::Write(button+0x6C,grid);Memory::Write(button+0x90,1u);Memory::Write(button+0x94,1u);Memory::Write(button+0x1D4,i%2);Memory::Write(button+0x1D8,sprite);
        PointCall(button,0,0,grid,0,.1f,.2f,0);
        bodies[34+i]=sprite+0xB4;Memory::Write(sprite,g_image.Address(0x95A8A4));Memory::Write(sprite+0x44,sprite);Memory::Write(sprite+0xB0,i%2?0u:1u);
        Memory::Write(sprite+0xB4,g_image.Address(0x95A994));Memory::Write(sprite+0xB8,9u);PointCall(sprite+0xB4,0,0,button,0,0,0,0);
    }
    heroStates=0;heroSeen=0;heroValue=0;heroAction=0;clears=refreshes=pointCalls=visibility=0;
}
void NativeControls(){
    NativeElements();
    for(const auto slot:{0x408u,0x40Cu,0x410u,0x414u,0x418u,0x1CCu,0x428u}){
        const auto object=Memory::Value<uintptr_t>(root+slot),index=Index(Describe(object).body);bodies[index]=object;
        Memory::Write(object,g_image.Address(slot==0x1CC?0x98F364:slot==0x428?0x95C8A4:0x95C9A4));
        Memory::Write(object+0x44,uintptr_t{});Memory::Write(object+4,9u);Memory::Write(object+0x90,1u);Memory::Write(object+0x94,1u);
        Memory::Write(object+0x58,.12f);Memory::Write(object+0x5C,.08f);Memory::Write(object+0x60,1.f);
        PointCall(object,0,0,bodies[0],0,.1f,.2f,0);
    }
    const auto portrait=Memory::Value<uintptr_t>(root+0x3F4),index=Index(Describe(portrait).body);bodies[index]=portrait+0xB4;
    Memory::Write(portrait,g_image.Address(0x9922FC));Memory::Write(portrait+0x44,portrait);Memory::Write(portrait+0xB0,0x50u);
    Memory::Write(portrait+0xB4,g_image.Address(0x992424));Memory::Write(portrait+0xB8,9u);
    PointCall(portrait+0xB4,0,0,bodies[0],0,.11f,.22f,0);
    const auto extra=Object(42);bodies[42]=extra;Memory::Write(root+0x16C,extra);Memory::Write(extra,g_image.Address(0x95C8A4));
    Memory::Write(extra+0x44,uintptr_t{});Memory::Write(extra+4,9u);Memory::Write(extra+0x94,1u);
    Memory::Write(extra+0x58,.02f);Memory::Write(extra+0x5C,.04f);Memory::Write(extra+0x60,1.f);
    clears=refreshes=pointCalls=visibility=0;
}
struct ConsoleNode{uintptr_t previous=0,next=0,object=0;};
std::array<ConsoleNode,260> consoleNodes{};
void NativePanels(){
    NativeControls();
    regionVisibility.clear();
    Memory::Write(g_image.Address(0x95C8A4+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x95C8A4+0x68),g_image.Address(0xBA100));
    const auto console=Memory::Value<uintptr_t>(root+0x428);
    const auto info=Memory::Value<uintptr_t>(root+0x3C4);const auto infoIndex=Index(Describe(info).body);
    const auto cover=Memory::Value<uintptr_t>(info+0x14C);const auto coverIndex=Index(Describe(cover).body);
    for(auto pair:{std::pair<uintptr_t,size_t>{info,infoIndex},{cover,coverIndex}}){
        const auto object=pair.first;bodies[pair.second]=object;Memory::Write(object,g_image.Address(object==info?0x99197C:0x95C8A4));
        Memory::Write(object+0x44,uintptr_t{});Memory::Write(object+4,9u);Memory::Write(object+0x90,1u);Memory::Write(object+0x94,1u);
        Memory::Write(object+0x58,.095f);Memory::Write(object+0x5C,.05f);Memory::Write(object+0x60,1.f);PointCall(object,0,0,root+0xB4,0,.1f,.2f,0);
    }
    Memory::Write(g_image.Address(0x99197C+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x99197C+0x68),g_image.Address(0xBA100));
    for(unsigned i=0;i<10;++i){consoleNodes[i]={0,i==9?0:reinterpret_cast<uintptr_t>(&consoleNodes[i+1]),Object(i?29+i:41)};
        if(!i)continue;
        const auto object=consoleNodes[i].object;bodies[29+i]=object;Memory::Write(object,g_image.Address(0x95CDC4));
        Memory::Write(object+0x44,uintptr_t{});Memory::Write(object+4,9u);Memory::Write(object+0x74,console);Memory::Write(object+0x78,i%4);
        Memory::Write(object+0x7C,0xA0u|(i%2));Memory::Write(object+0x58,.12f);Memory::Write(object+0x5C,.08f);Memory::Write(object+0x60,1.f);
        PointCall(object,0,0,console,0,.01f*i,.02f*i,0);
    }
    Memory::Write(console+0xD8,reinterpret_cast<uintptr_t>(consoleNodes.data()));
    clears=refreshes=pointCalls=visibility=0;
}
void NativeBlackBars(){
    NativeHud();const auto object=Memory::Value<uintptr_t>(root+0x3BC);
    Memory::Write(g_image.Address(0x98DCD0+0xD0),g_image.Address(0x9A320));Memory::Write(g_image.Address(0x98DCD0+0xD4),g_image.Address(0x9D450));
    Memory::Write(object,g_image.Address(0x98DCD0));Memory::Write(object+0xB4,g_image.Address(0x98DDB8));
    clears=refreshes=pointCalls=visibility=0;
}
void NativeInfoBar(){
    NativePanels();
    const auto info=Memory::Value<uintptr_t>(root+0x3C4),console=Memory::Value<uintptr_t>(root+0x428);
    Clear(info,0,0);PointCall(info,0,6,console,6,FloatBits(0x3E9E6666),0,0);
    const uintptr_t types[]={0x9915F8,0x991868,0x9916F8};
    for(unsigned i=0;i<3;++i){const auto child=Object(43+i);bodies[43+i]=child;
        Memory::Write(child,g_image.Address(types[i]));Memory::Write(child+0x44,uintptr_t{});Memory::Write(child+4,9u);
        Memory::Write(child+0x6C,info);Memory::Write(child+0x90,1u);Memory::Write(child+0x94,i?0u:1u);
        Clear(child,0,0);PointCall(child,0,0,info,0,.01f*i,.02f*i,0);Memory::Write(info+0x130+i*4,child);
    }
    clears=refreshes=pointCalls=visibility=0;
}
struct InventoryPair{uint32_t id=0;uintptr_t button=0;bool operator==(const InventoryPair& other)const{return id==other.id&&button==other.button;}};
std::array<InventoryPair,32> inventoryPairs{};
std::array<HeroRow,3> commandRows{};std::array<uintptr_t,12> commandButtons{};
void InventoryCallback(int action){
    const auto info=Memory::Value<uintptr_t>(root+0x3C4),inventory=Memory::Value<uintptr_t>(info+0x148);
    if(action==16)WfeSourceLayoutLifetime::Notify(inventory);
    if(action==17)std::swap(inventoryPairs[0],inventoryPairs[3]);
    if(action==18)Memory::Write(inventory+0x12C,0u);
    if(action==19)Memory::Write(inventory+0x12C,33u);
}
void NativeCommandUi(){
    NativeInfoBar();const auto info=Memory::Value<uintptr_t>(root+0x3C4),command=Memory::Value<uintptr_t>(root+0x3C8);
    const auto index=Index(Describe(command).body);bodies[index]=command;Memory::Write(command,g_image.Address(0x990030));
    Memory::Write(command+0x44,uintptr_t{});Memory::Write(command+4,9u);Memory::Write(command+0x90,1u);Memory::Write(command+0x94,1u);
    Memory::Write(command+0x58,FloatBits(0x3E32B021));Memory::Write(command+0x124,3u);Memory::Write(command+0x128,4u);
    Memory::Write(command+0x154,reinterpret_cast<uintptr_t>(commandRows.data()));
    Memory::Write(g_image.Address(0x990030+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x990030+0x68),g_image.Address(0xBA100));
    Memory::Write(g_image.Address(0x98F6A8+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x98F6A8+0x68),g_image.Address(0xBA100));
    Memory::Write(g_image.Address(0x991900+0x64),g_image.Address(0xB96B0));Memory::Write(g_image.Address(0x991900+0x68),g_image.Address(0xBA100));
    Clear(command,0,0);PointCall(command,0,8,root+0xB4,8,FloatBits(0xBBF1A9FC),FloatBits(0x3B03126F),0);
    for(unsigned i=0;i<12;++i){const auto button=Object(54+i);bodies[54+i]=button;commandButtons[i]=button;
        Memory::Write(button,g_image.Address(0x98F6A8));Memory::Write(button+0x44,uintptr_t{});Memory::Write(button+4,9u);
        Memory::Write(button+0x6C,command);Memory::Write(button+0x90,i%3?1u:0u);Memory::Write(button+0x94,i%3?1u:0u);
        Memory::Write(button+0x58,FloatBits(0x3D1BA5E3));Clear(button,0,0);PointCall(button,0,0,command,0,.04f*(i%4),-.04f*(i/4),0);
    }
    for(unsigned row=0;row<3;++row)commandRows[row]={4,4,reinterpret_cast<uintptr_t>(&commandButtons[row*4]),0};
    const auto inventory=Object(46),texture=Object(47);bodies[46]=inventory;bodies[47]=texture;
    Memory::Write(info+0x148,inventory);Memory::Write(info+0x150,texture);Memory::Write(inventory,g_image.Address(0x991900));
    Memory::Write(inventory+0x44,uintptr_t{});Memory::Write(inventory+4,9u);Memory::Write(inventory+0x6C,info);
    Memory::Write(inventory+0x90,1u);Memory::Write(inventory+0x94,1u);Memory::Write(inventory+0x12C,6u);
    Memory::Write(inventory+0x130,reinterpret_cast<uintptr_t>(inventoryPairs.data()));
    Memory::Write(texture,g_image.Address(0x95CDC4));Memory::Write(texture+0x44,uintptr_t{});Memory::Write(texture+4,9u);
    Memory::Write(texture+0x74,info);Memory::Write(texture+0x7C,0xF1u);
    Clear(texture,0,0);PointCall(texture,0,4,root+0xB4,4,.11f,-.175f,0);
    for(unsigned i=0;i<6;++i){const auto button=Object(48+i);bodies[48+i]=button;inventoryPairs[i]={100+i,button};
        Memory::Write(button,g_image.Address(0x98F6A8));Memory::Write(button+0x44,uintptr_t{});Memory::Write(button+4,9u);
        Memory::Write(button+0x6C,inventory);Memory::Write(button+0x90,i%2);Memory::Write(button+0x94,i%2);
        Memory::Write(button+0x58,FloatBits(0x3D000000));Clear(button,0,0);PointCall(button,0,0,root+0xB4,2,.1f+.03f*(i%2),-.2f-.039f*(i/2),0);
    }
    clears=refreshes=pointCalls=visibility=0;
}
void NativeBoards(){
    NativeCommandUi();
    for(const auto slot:{0x3A8u,0x3ACu}){const auto object=Memory::Value<uintptr_t>(root+slot);const auto i=Index(Describe(object).body);
        Memory::Write(object,g_image.Address(slot==0x3A8?0x99293C:0x99532C));Memory::Write(object+0x44,object);bodies[i]=object+0xB4;
        Memory::Write(object+0xB4,g_image.Address(slot==0x3A8?0x992A24:0x995414));Memory::Write(object+0xB8,9u);Memory::Write(object+0xB0,0xA0u);
        Memory::Write(g_image.Address((slot==0x3A8?0x99293C:0x99532C)+0xD0),g_image.Address(0x9A320));
        Memory::Write(g_image.Address((slot==0x3A8?0x99293C:0x99532C)+0xD4),g_image.Address(0x9D450));
        Clear(object+0xB4,0,0);PointCall(object+0xB4,0,2,bodies[1],2,.001f,-.1f,0);
    }
    for(const auto i:{66u,67u,69u}){const auto object=Object(i);bodies[i]=object+0xB4;
        Memory::Write(object,g_image.Address(0x95B050));Memory::Write(object+0x44,object);Memory::Write(object+0xB0,0xA0u);
        Memory::Write(object+0xB4,g_image.Address(0x95C850));Memory::Write(object+0xB8,9u);
        Clear(object+0xB4,0,0);PointCall(object+0xB4,0,0,root+0xB4,0,.2f,.3f,0);}
    const auto multi=Memory::Value<uintptr_t>(root+0x3AC);Memory::Write(multi+0x198,Object(66));Memory::Write(multi+0x1A4,Object(67));
    Memory::Write(Object(68),Object(69));Memory::Write(root+0x3A0,Object(68));
    Memory::Write(root+0x1AC,1u);Memory::Write(root+0x3B0,0u);clears=refreshes=pointCalls=visibility=0;
}
std::array<unsigned,2> boardNativeCalls{};uintptr_t boardSeenUi=0,boardSeenObject=0;bool boardAbiOnly=false;unsigned boardNativeCompletion=0;
void __declspec(noinline) __fastcall NativeLeaderboardUpdate(uintptr_t ui,uintptr_t,uintptr_t board){
    ++boardNativeCalls[0];boardSeenUi=ui;boardSeenObject=board;if(boardAbiOnly)return;
    Memory::Write(ui+0x3A8,board);if(!board)return;const auto frame=Describe(board);
    Clear(frame.body,0,0);PointCall(frame.body,0,2,bodies[1],2,-.005f,FloatBits(0xBC75C28F),0);Refresh(frame.body,0,0);
    Visibility(frame.show,board);Callback(frame.body,4);boardNativeCompletion=clears+pointCalls+refreshes+visibility;
}
void __declspec(noinline) __fastcall NativeMultiboardUpdate(uintptr_t ui,uintptr_t,uintptr_t board){
    ++boardNativeCalls[1];boardSeenUi=ui;boardSeenObject=board;if(boardAbiOnly)return;
    Memory::Write(ui+0x3AC,board);if(board){const auto frame=Describe(board);
        if(!Memory::Value<uint32_t>(ui+0x3B0,2)){Clear(frame.body,0,0);PointCall(frame.body,0,2,bodies[1],2,FloatBits(0x38D1B717),FloatBits(0xBB51B717),0);Refresh(frame.body,0,0);}
        Visibility(Memory::Value<uint32_t>(ui+0x1AC)&&!Memory::Value<uint32_t>(ui+0x3B0,2)?frame.show:frame.hide,board);Callback(frame.body,4);}
    if(root==ui&&Memory::Value<uintptr_t>(ui+0x3A8))LeaderboardHook(ui,0,Memory::Value<uintptr_t>(ui+0x3A8));
    boardNativeCompletion=clears+pointCalls+refreshes+visibility;
}
void BoardCallback(int action){
    if(action==20)LeaderboardHook(root,0,Memory::Value<uintptr_t>(root+0x3A8));
    if(action==21)MultiboardHook(root,0,Memory::Value<uintptr_t>(root+0x3AC));
    if(action==22)WfeSourceLayoutLifetime::Notify(Object(66)+0xB4);
}

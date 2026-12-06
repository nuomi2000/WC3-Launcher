namespace DefaultFontProbe {
using WfeSourceFont::DefaultFontResolver;
unsigned calls=0;
bool abi=true;
uintptr_t result=0;
std::function<void()> callback;
uintptr_t __fastcall Getter(const char* key,uintptr_t fallback){
    ++calls;abi=abi&&key&&std::string(key)=="MasterFont"&&!fallback;
    if(callback){auto fn=std::move(callback);callback={};fn();}
    return result;
}
void Inspection(){
    const auto module=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    const auto base=reinterpret_cast<uintptr_t>(module);uintptr_t getter=7;
    Check(base&&WfeSourceFont::InspectDefaultFontGetter({base,0xCA1800},getter)&&getter==base+0x324AD0,
        "Original MasterFont getter ABI and all relocated code inspect without executing Game instructions");
    if(!base)return;
    std::memcpy(reinterpret_cast<void*>(image.Address(0x324AD0,0x92)),reinterpret_cast<const void*>(base+0x324AD0),0x92);
    for(auto relocation:std::vector<std::pair<DWORD,DWORD>>{{0x324AD9,0xBE5C6C},{0x324AE5,0x989708},
        {0x324AF4,0xBE5C6C},{0x324AFB,0x989708},{0x324B37,0x951C84}})
        Memory::Write(image.Address(relocation.first,4),image.Address(relocation.second));
    std::memcpy(reinterpret_cast<void*>(image.Address(0x989708,11)),"CustomSkin",11);
    std::memcpy(reinterpret_cast<void*>(image.Address(0x951C84,8)),"Default",8);
    getter=7;
    Check(WfeSourceFont::InspectDefaultFontGetter(image,getter)&&getter==image.Address(0x324AD0),
        "MasterFont getter relocation resolves fixture-owned code globals and native skin keys");
    for(DWORD site:{0x324AD0u,0x324AD4u,0x324AD9u,0x324ADEu,0x324AE5u,0x324AEAu,0x324AF4u,
        0x324AFBu,0x324B00u,0x324B07u,0x324B0Fu,0x324B16u,0x324B23u,0x324B37u,0x324B3Cu,
        0x324B49u,0x324B58u,0x324B61u,0x989708u,0x951C84u}){
        const auto address=image.Address(site);const auto saved=Memory::Value<BYTE>(address);
        Memory::Write(address,static_cast<BYTE>(saved^0x40));getter=7;
        Check(!WfeSourceFont::InspectDefaultFontGetter(image,getter)&&getter==7,
            "Changed lookup ABI absolute operand call return or native skin key rejects without partial publication");
        Memory::Write(address,saved);
    }
    SYSTEM_INFO system{};GetSystemInfo(&system);
    for(DWORD target:{0x324AD0u,0x22250u,0x22160u,0x326230u,0x323B70u,0x332A80u}){
        const auto page=image.Address(target&~(system.dwPageSize-1));DWORD protection=0;getter=7;
        const bool changed=VirtualProtect(reinterpret_cast<void*>(page),system.dwPageSize,PAGE_READWRITE,&protection)!=FALSE;
        Check(changed&&!WfeSourceFont::InspectDefaultFontGetter(image,getter)&&getter==7,
            "Non-executable skin lookup or direct callee is rejected before native lookup");
        if(changed){DWORD unused=0;VirtualProtect(reinterpret_cast<void*>(page),system.dwPageSize,protection,&unused);}
    }
    getter=7;
    Check(!WfeSourceFont::InspectDefaultFontGetter({},getter)&&getter==7&&
        !WfeSourceFont::InspectDefaultFontGetter({image.base,0xBE5C6F},getter)&&getter==7,
        "Missing or truncated skin globals never publish an executable getter");
    DefaultFontResolver production;
    Check(production.Initialize(image)&&!production.Initialize(image),"Production resolver initializes once after complete read-only native inspection");
    const auto entry=image.Address(0x324AD0);const auto saved=Memory::Value<BYTE>(entry);
    Memory::Write(entry,BYTE{0xE9});std::string output="unchanged";
    Check(!production.Read(output,[]{return true;})&&output=="unchanged",
        "A skin getter detoured after initialization is rejected before invoking any copied Game instructions");
    Memory::Write(entry,saved);
    FreeLibrary(module);
}
void Run(){
    Inspection();DefaultFontResolver resolver;calls=0;abi=true;callback={};
    std::string output="unchanged",name=u8"Fonts\\萬國碼.otf";result=reinterpret_cast<uintptr_t>(name.c_str());
    Check(!resolver.Read(output,[]{return true;})&&output=="unchanged"&&!calls,
        "Uninitialized default-font resolver makes no calls or output changes");
    Check(!resolver.InitializeForTest(1)&&resolver.InitializeForTest(reinterpret_cast<uintptr_t>(&Getter))&&
        !resolver.InitializeForTest(reinterpret_cast<uintptr_t>(&Getter)),"First-party resolver fixture requires executable code and initializes once");
    Check(resolver.Read(output,[]{return true;})&&output==name&&calls==1&&abi,
        "Native lookup passes MasterFont in ECX and null skin in EDX and copies all Unicode path bytes");
    const auto copied=output;name="Fonts\\changed.ttf";result=reinterpret_cast<uintptr_t>(name.c_str());
    Check(output==copied&&resolver.Read(output,[]{return true;})&&output==name&&calls==2,
        "Resolved font owns its bytes and reads the current game default on each request");
    const auto beforeCalls=calls;
    Check(!resolver.Read(output,{})&&!resolver.Read(output,[]{return false;})&&calls==beforeCalls,
        "Missing or stale lifetime gate prevents native lookup");
    for(unsigned rejected=2;rejected<=3;++rejected){unsigned gates=0;output="unchanged";
        Check(!resolver.Read(output,[&](){return ++gates!=rejected;})&&output=="unchanged"&&gates==rejected,
            "Map or UI invalidation after native lookup or path copy discards the result without publishing stale data");}
    callback=[&](){abi=abi&&!resolver.Read(output,[]{return true;});};const auto reentrantCalls=calls;
    Check(resolver.Read(output,[]{return true;})&&calls==reentrantCalls+1&&abi,
        "A native callback cannot recursively enter default-font lookup");
    const auto threadCalls=calls;bool workerResult=true;
    std::thread worker([&](){workerResult=resolver.Read(output,[]{return true;});});worker.join();
    Check(!workerResult&&calls==threadCalls,"Foreign-thread default-font lookup makes no native calls");
    for(unsigned fault=0;fault<4;++fault){output="unchanged";
        name=fault==2?"":"Fonts\ninvalid.ttf";result=fault==0?0:fault==1?1:reinterpret_cast<uintptr_t>(name.c_str());
        Check(!resolver.Read(output,[]{return true;})&&output=="unchanged",
            "Null unreadable empty or malformed native default leaves the caller's path unchanged");}
    SYSTEM_INFO system{};GetSystemInfo(&system);const auto page=system.dwPageSize;
    auto guard=static_cast<char*>(VirtualAlloc(nullptr,page*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));DWORD protection=0;
    if(guard&&VirtualProtect(guard+page,page,PAGE_NOACCESS,&protection)){
        name="Fonts\\boundary.ttf";const auto start=guard+page-name.size()-1;std::memcpy(start,name.c_str(),name.size()+1);
        result=reinterpret_cast<uintptr_t>(start);
        Check(resolver.Read(output,[]{return true;})&&output==name,"Native default ending immediately before a guard page is copied safely");
        guard[page-1]='x';output="unchanged";
        Check(!resolver.Read(output,[]{return true;})&&output=="unchanged","Unterminated native default cannot cross a guard page");
        std::memset(guard,'a',page);result=reinterpret_cast<uintptr_t>(guard);output="unchanged";
        Check(!resolver.Read(output,[]{return true;})&&output=="unchanged","Native default paths longer than the bounded filename limit are rejected");
    }else Check(false,"Default-font guard fixture allocation");
    if(guard)VirtualFree(guard,0,MEM_RELEASE);
    name="Fonts\\loop.ttf";result=reinterpret_cast<uintptr_t>(name.c_str());const auto stack=OwnerProbe::Stack();bool ok=true;
    for(unsigned i=0;i<10000&&ok;++i)ok=resolver.Read(output,[]{return true;})&&output==name;
    Check(ok&&abi&&OwnerProbe::Stack()==stack,"10000 first-party fastcall skin lookups preserve register arguments and the stack");
    OwnerProbe::Reset();WfeSourceFont::Owner owner;OwnerProbe::Init(owner);
    Check(resolver.Read(output,[]{return true;})&&owner.Set({output,.02f,1})&&OwnerProbe::acquiredPath==name&&owner.Restore(),
        "Resolved game default feeds the exact font owner and restores the original frame font");
    owner.Retire();OwnerProbe::DestroyFrame();Check(OwnerProbe::Balanced(),"Default-font lookup plus native ownership balances all fixture references");
}

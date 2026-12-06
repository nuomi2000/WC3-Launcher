#include "../../dllloader/dllloader/AssistSourceFont.h"
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <thread>
#include <vector>
using namespace WfeSource;
namespace {
unsigned passes=0,failures=0;
void Check(bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';ok?++passes:++failures;}
GameImage image;
std::array<uintptr_t,0xC4/4> frame{};
std::array<uintptr_t,0x98/4> parent{};
std::array<uintptr_t,0x24/4> handle{};
std::array<uintptr_t,0x1BC/4> font{};
std::array<uintptr_t,0x20/4> file{};
std::array<uintptr_t,3> cache{};
std::string path;
template<class T> uintptr_t At(T& object){return reinterpret_cast<uintptr_t>(object.data());}
void Setup(){
    frame={};parent={};handle={};font={};file={};cache={};path="Fonts\\FRIZQT__.TTF";
    Memory::Write(At(frame),image.Address(0x95CE00));Memory::Write(At(frame)+4,9u);
    Memory::Write(At(frame)+0x74,At(parent));Memory::Write(At(frame)+0x90,.013f);Memory::Write(At(frame)+0x8C,At(handle));
    Memory::Write(At(parent),image.Address(0x9916F8));Memory::Write(At(parent)+4,9u);
    Memory::Write(image.Address(0x9916F8+0x64),image.Address(0xB96B0));Memory::Write(image.Address(0x9916F8+0x68),image.Address(0xBA100));
    Memory::Write(At(handle)+4,1u);Memory::Write(At(handle)+0x20,At(font));
    Memory::Write(At(font)+0x1B8,1u);Memory::Write(At(font)+0xA0,At(file));Memory::Write(At(file)+0x1C,reinterpret_cast<uintptr_t>(path.c_str()));
    Memory::Write(At(frame)+0x60,768.f);Memory::Write(At(frame)+0xA0,At(cache));
    Memory::Write(At(handle),image.Address(0x9645BC));
    Memory::Write(image.Address(0x9645BC),image.Address(0x17E690));Memory::Write(image.Address(0x9645C0),image.Address(0xE2170));
    Memory::Write(At(cache),image.Address(0x9645DC));Memory::Write(At(cache)+4,1u);
    Memory::Write(image.Address(0x9645DC),image.Address(0x17E710));Memory::Write(image.Address(0x9645E0),image.Address(0x17EDB0));
}
bool Same(const WfeSourceFont::Target& a,const WfeSourceFont::Target& b){
    return a.object==b.object&&a.parent==b.parent&&a.parentVtable==b.parentVtable&&a.handle==b.handle&&a.font==b.font&&a.file==b.file&&
        a.cache==b.cache&&a.scale==b.scale&&a.value==b.value;
}
bool Same(const WfeSourceFont::NativeFunctions& a,const WfeSourceFont::NativeFunctions& b){
    return a.acquire==b.acquire&&a.retain==b.retain&&a.release==b.release&&a.clear==b.clear&&a.refresh==b.refresh&&a.invalidate==b.invalidate;
}
void ResourceTypeRegression(const WfeSourceFont::Target& original){
    for(unsigned fault=0;fault<15;++fault){Setup();auto decoded=original;
        if(fault==0)Memory::Write(At(handle),uintptr_t{});
        if(fault==1)Memory::Write(At(handle),image.Address(0x95CDC4));
        if(fault==2)Memory::Write(image.Address(0x9645BC),image.Address(0x17E710));
        if(fault==3)Memory::Write(image.Address(0x9645C0),image.Address(0xE2171));
        if(fault==4)Memory::Write(At(cache),image.Address(0x9645BC));
        if(fault==5)Memory::Write(At(cache)+4,0u);
        if(fault==6)Memory::Write(At(cache)+4,0xFFFFFFFFu);
        if(fault==7)Memory::Write(image.Address(0x9645E0),image.Address(0xE2170));
        if(fault==8)Memory::Write(At(frame)+0x60,0.f);
        if(fault==9)Memory::Write(At(frame)+0x60,-1.f);
        if(fault==10)Memory::Write(At(frame)+0x60,(std::numeric_limits<float>::infinity)());
        if(fault==11)Memory::Write(At(frame)+0x60,(std::numeric_limits<float>::quiet_NaN)());
        if(fault==12){Memory::Write(At(frame)+0x90,2.f);Memory::Write(At(frame)+0x60,(std::numeric_limits<float>::max)());}
        if(fault==13)Memory::Write(At(frame)+0x60,(std::numeric_limits<float>::denorm_min)());
        if(fault==14)Memory::Write(At(frame)+0xA0,uintptr_t{1});
        Check(!WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&Same(decoded,original),
            "Malformed native font resource class methods cache reference or effective scale rejects without partial output");
    }
}
void NativeEvidence(){
    const auto module=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    const auto base=reinterpret_cast<uintptr_t>(module);
    const auto code=[&](uintptr_t offset,const std::vector<BYTE>& bytes){return base&&Memory::Matches(base+offset,bytes);};
    Check(code(0xC0B57,{0xF3,0x0F,0x11,0x86,0x90,0,0,0})&&code(0xC0BE2,{0x89,0x86,0x8C,0,0,0})&&
        code(0x17FA10,{0x8B,0x49,0x20})&&code(0x17FA30,{0x8B,0x49,0x20})&&
        code(0xCEEF4,{0x8B,0x81,0xB8,1,0,0,0xC3})&&code(0xD94E0,{0x8B,0x89,0xA0,0,0,0})&&code(0xE1BC0,{0x8B,0x41,0x1C,0xC3})&&
        code(0x4F1CE,{0xFF,0x41,4,0x8B,0xC1,0xC3}),
        "Original font stores getter chain flags and reference count match independent Game instructions without executing them");
    const auto ptr=[&](uintptr_t offset,uintptr_t value){return base&&Memory::Value<uintptr_t>(base+offset)==base+value;};
    Check(code(0x17EE53,{0xC7,6})&&ptr(0x17EE55,0x9645BC)&&ptr(0x9645BC,0x17E690)&&ptr(0x9645C0,0xE2170)&&
        code(0x17EE17,{0x83,0xC0,0x24}),"Original allocator binds the 24-byte font hash node to its independent native class and methods");
    Check(code(0x17F70F,{0xC7,6})&&ptr(0x17F711,0x9645DC)&&ptr(0x9645DC,0x17E710)&&ptr(0x9645E0,0x17EDB0)&&
        code(0x17F708,{0xC7,0x46,4,0,0,0,0})&&code(0xC161D,{0x89,0x86,0xA0,0,0,0}),
        "Original text cache constructor and font refresh agree on TEXTBLOCK type count and frame storage");
    if(module)FreeLibrary(module);
}
void FunctionInspection(){
    using WfeSourceFont::NativeFunctions;
    const auto module=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    const auto base=reinterpret_cast<uintptr_t>(module);
    const NativeFunctions sentinel{1,2,3,4,5,6};auto functions=sentinel;
    Check(base&&WfeSourceFont::InspectNativeFunctions({base,0xCA1800},functions)&&
        functions.acquire==base+0x17F870&&functions.retain==base+0x4F200&&functions.release==base+0x4F1A0&&
        functions.clear==base+0xC0B40&&functions.refresh==base+0xC1500&&functions.invalidate==base+0xBF960,
        "Supported original font entry points pass read-only inspection without invoking native instructions");
    if(!base)return;
    for(const auto& span:std::vector<std::pair<DWORD,size_t>>{{0x4F1A0,0x12},{0x4F1E0,3},{0x4F200,0x10},
        {0xB9900,0x30},{0xBF960,0x12},{0xC0B40,0xD6},{0xC1500,0x1A4},{0x17F870,0x191}})
        std::memcpy(reinterpret_cast<void*>(image.Address(span.first,span.second)),reinterpret_cast<const void*>(base+span.first),span.second);
    Setup();functions=sentinel;
    Check(WfeSourceFont::InspectNativeFunctions(image,functions)&&functions.acquire==image.Address(0x17F870)&&
        functions.retain==image.Address(0x4F200)&&functions.release==image.Address(0x4F1A0)&&
        functions.clear==image.Address(0xC0B40)&&functions.refresh==image.Address(0xC1500)&&functions.invalidate==image.Address(0xBF960),
        "Relocated fixture resolves all inspected entry points while preserving relative call destinations");
    // Entry detours, stack cleanup, native reference operations, raw flags,
    // boolean normalization and all inspected direct calls are independent
    // corruption cases in code copied from the original image.
    for(DWORD site:{0x17F870u,0x4F200u,0x4F1A0u,0xC0B40u,0xC1500u,0x4F1E0u,0x4F20Fu,
        0x4F1A7u,0x4F1AEu,0x17F91Eu,0x17F9E0u,0x17F9FFu,0x17F988u,0x17F98Eu,
        0xC0B59u,0xC0BABu,0xC0BD5u,0xC0C14u,0xC161Fu,0xC16A2u,
        0x4F208u,0x4F1A1u,0x17F9ADu,0x17F9EAu,0xC0B64u,0xC0B7Du,0xC0BA2u,
        0xC0BDCu,0xC0C0Au,0xC1529u,0xC160Fu,0xC1697u,0xBF960u,0xBF967u,0xBF96Du,0xBF971u,
        0xB9905u,0xB9915u,0xB9923u,0xB992Eu}){
        const auto address=image.Address(site);const auto saved=Memory::Value<BYTE>(address);
        Memory::Write(address,static_cast<BYTE>(saved^0x40));functions=sentinel;
        Check(!WfeSourceFont::InspectNativeFunctions(image,functions)&&Same(functions,sentinel),
            "Modified native entry reference operation flags ABI cleanup or direct call publishes no function addresses");
        Memory::Write(address,saved);
    }
    for(DWORD table:{0x9645BCu,0x9645C0u,0x9645DCu,0x9645E0u}){
        const auto address=image.Address(table),saved=Memory::Value<uintptr_t>(address);
        Memory::Write(address,saved+1);functions=sentinel;
        Check(!WfeSourceFont::InspectNativeFunctions(image,functions)&&Same(functions,sentinel),
            "Changed native resource virtual methods reject all entry-point publication");Memory::Write(address,saved);
    }
    SYSTEM_INFO system{};GetSystemInfo(&system);
    for(DWORD target:{0x17F870u,0x4F200u,0xC0B40u,0xC1500u,0xCEBD0u,0xBF960u,0xB9900u,0x17F6E0u,0x17E690u,0xE2170u,0x17E710u,0x17EDB0u}){
        const auto page=image.Address(target&~(system.dwPageSize-1));DWORD protection=0;functions=sentinel;
        const bool changed=VirtualProtect(reinterpret_cast<void*>(page),system.dwPageSize,PAGE_READWRITE,&protection)!=FALSE;
        Check(changed&&!WfeSourceFont::InspectNativeFunctions(image,functions)&&Same(functions,sentinel),
            "Non-executable native entries callees and resource methods reject read-only inspection");
        if(changed){DWORD unused=0;VirtualProtect(reinterpret_cast<void*>(page),system.dwPageSize,protection,&unused);}
    }
    functions=sentinel;
    Check(!WfeSourceFont::InspectNativeFunctions({},functions)&&Same(functions,sentinel)&&
        !WfeSourceFont::InspectNativeFunctions({image.base,0x9645DF},functions)&&Same(functions,sentinel),
        "Missing or truncated image leaves all font function addresses unchanged");
    FreeLibrary(module);
}
void ReferencePreflight(const WfeSourceFont::Target& original){
    Setup();WfeSourceFont::Target decoded;
    Check(WfeSourceFont::PreflightReferences(image,At(frame),decoded)&&decoded.cache==At(cache)&&decoded.scale==768.f,
        "Writable typed references and physical font scale pass without retaining resources");
    Check(Memory::Value<int32_t>(At(handle)+4)==1&&Memory::Value<int32_t>(At(cache)+4)==1,
        "Successful reference preflight does not change either resource count");
    Memory::Write(At(frame)+0xA0,uintptr_t{});
    Check(WfeSourceFont::PreflightReferences(image,At(frame),decoded)&&!decoded.cache,
        "An absent lazy text cache remains a valid reference preflight");
    for(float scale:{.0001f,1.f,768.f,1024.f,100000.f}){Setup();Memory::Write(At(frame)+0x60,scale);
        Check(WfeSourceFont::PreflightReferences(image,At(frame),decoded)&&decoded.scale==scale,
            "Physical font scale is preserved without an arbitrary HUD-coordinate upper limit");}
    Setup();Memory::Write(At(handle)+4,static_cast<uint32_t>((std::numeric_limits<int32_t>::max)()));decoded=original;
    Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded),"Read-only decoding permits a positive maximum reference count");
    decoded=original;
    Check(!WfeSourceFont::PreflightReferences(image,At(frame),decoded)&&Same(decoded,original)&&
        Memory::Value<int32_t>(At(handle)+4)==(std::numeric_limits<int32_t>::max)(),
        "Reference preflight rejects retain overflow without changing output or count");
    Setup();Memory::Write(At(handle)+4,static_cast<uint32_t>((std::numeric_limits<int32_t>::max)()-1));
    Check(WfeSourceFont::PreflightReferences(image,At(frame),decoded),"Exactly one remaining reference-count increment is allowed");
    SYSTEM_INFO system{};GetSystemInfo(&system);const auto page=system.dwPageSize;
    const auto guard=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));DWORD protection=0;
    if(guard&&VirtualProtect(guard+page,page,PAGE_NOACCESS,&protection)){
        for(bool text:{false,true}){Setup();const auto extent=text?0xCu:0x24u;
            const auto resource=reinterpret_cast<uintptr_t>(guard+page-extent);
            std::memcpy(reinterpret_cast<void*>(resource),text?cache.data():handle.data(),extent);
            Memory::Write(At(frame)+(text?0xA0:0x8C),resource);
            Check(WfeSourceFont::PreflightReferences(image,At(frame),decoded),"Exact typed native resource extent before a guard page remains valid");
            Memory::Write(At(frame)+(text?0xA0:0x8C),resource+4);decoded=original;
            Check(!WfeSourceFont::PreflightReferences(image,At(frame),decoded)&&Same(decoded,original),
                "Truncated native resource rejects without crossing a guard page or publishing output");
            Memory::Write(At(frame)+(text?0xA0:0x8C),resource);VirtualProtect(guard,page,PAGE_READONLY,&protection);
            Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded),"Read-only resource remains decodable without retaining or releasing");
            decoded=original;
            Check(!WfeSourceFont::PreflightReferences(image,At(frame),decoded)&&Same(decoded,original),
                "Read-only native reference storage cannot pass a write-reference preflight");
            VirtualProtect(guard,page,PAGE_READWRITE,&protection);
        }
    }else Check(false,"Font reference guard fixture allocation");
    if(guard)VirtualFree(guard,0,MEM_RELEASE);
}
}
namespace OwnerProbe {
using WfeSourceFont::Owner;
using WfeSourceFont::Value;
struct Font {
    std::array<uintptr_t,9> node{};
    std::array<uintptr_t,0x1BC/4> graphics{};
    std::array<uintptr_t,8> file{};
    std::string path;
};
std::vector<std::unique_ptr<Font>> fonts;
std::vector<std::unique_ptr<std::array<uintptr_t,3>>> caches;
std::array<uintptr_t,0x2CC/4> renderRoot{};
enum class Event{Acquire,Retain,Release,Invalidate,Refresh};
std::function<void()> callback;
Event trigger=Event::Acquire;
unsigned acquired=0,retained=0,released=0,invalidated=0,refreshed=0,cleared=0;
bool alive=true,enabled=true,abi=true,acquireFailure=false,wrongFlags=false,wrongPath=false,reuseGlyph=false;
float acquiredHeight=0;uint32_t acquiredFlags=0;
std::string acquiredPath,text;
void Emit(Event event){if(callback&&trigger==event){auto fn=std::move(callback);callback={};fn();}}
uintptr_t NewFont(const std::string& name,uint32_t flags){
    auto resource=std::make_unique<Font>();resource->path=name;
    const auto node=At(resource->node),graphics=At(resource->graphics),fileAddress=At(resource->file);
    Memory::Write(node,image.Address(0x9645BC));Memory::Write(node+4,1u);Memory::Write(node+0x20,graphics);
    Memory::Write(graphics+0x1B8,flags);Memory::Write(graphics+0xA0,fileAddress);
    Memory::Write(fileAddress+0x1C,reinterpret_cast<uintptr_t>(resource->path.c_str()));
    fonts.push_back(std::move(resource));return node;
}
uintptr_t NewCache(){
    auto resource=std::make_unique<std::array<uintptr_t,3>>();const auto address=At(*resource);
    Memory::Write(address,image.Address(0x9645DC));Memory::Write(address+4,1u);
    caches.push_back(std::move(resource));return address;
}
uintptr_t __fastcall Acquire(const char* name,uint32_t flags,float physical){
    ++acquired;acquiredPath=name;acquiredFlags=flags;acquiredHeight=physical;
    uintptr_t result=0;
    if(!acquireFailure){
        if(reuseGlyph){result=Memory::Value<uintptr_t>(At(frame)+0x8C);const auto count=Memory::Value<int32_t>(result+4);
            abi=abi&&count>0&&count<(std::numeric_limits<int32_t>::max)();Memory::Write(result+4,count+1);}
        else result=NewFont(wrongPath?"Fonts\\wrong.ttf":name,wrongFlags?(flags^2u):flags);
    }
    Emit(Event::Acquire);return result;
}
uintptr_t __fastcall Retain(uintptr_t object,uintptr_t){
    ++retained;const auto count=Memory::Value<int32_t>(object+4);abi=abi&&count>0&&count<(std::numeric_limits<int32_t>::max)();
    Memory::Write(object+4,count+1);Emit(Event::Retain);return object;
}
void __fastcall Release(uintptr_t object,uintptr_t){
    ++released;const auto type=Memory::Value<uintptr_t>(object);const auto count=Memory::Value<int32_t>(object+4);
    abi=abi&&count>0&&(type==image.Address(0x9645BC)||type==image.Address(0x9645DC));
    if(count>0){Memory::Write(object+4,count-1);if(count==1)Memory::Write(object,uintptr_t{});}
    Emit(Event::Release);
}
void __fastcall Invalidate(uintptr_t object,uintptr_t){
    ++invalidated;abi=abi&&object==At(frame)&&alive;
    if(Memory::Value<uint32_t>(object+0x7C)&1u){const auto parent=Memory::Value<uintptr_t>(object+0x74);
        const auto root=Memory::Value<uintptr_t>(parent+0x68);
        if(root&&Memory::Value<uint32_t>(parent+0x94)){
            const uint64_t index=uint64_t{Memory::Value<uint32_t>(parent+0x84)}*5+Memory::Value<uint32_t>(object+0x78);
            abi=abi&&index<50;if(index<50)Memory::Write(root+0x204+static_cast<size_t>(index)*4,1u);
        }
    }
    Emit(Event::Invalidate);
}
void __fastcall Refresh(uintptr_t object,uintptr_t,uintptr_t rect){
    ++refreshed;abi=abi&&object==At(frame)&&rect==0&&alive;
    const auto old=Memory::Value<uintptr_t>(object+0xA0);
    if(old)Release(old,0);
    Memory::Write(object+0xA0,uintptr_t{});
    if(Memory::Value<uint32_t>(object+0x54)&&Memory::Value<uintptr_t>(object+0x9C))Memory::Write(object+0xA0,NewCache());
    Emit(Event::Refresh);
}
int __fastcall Clear(uintptr_t,uintptr_t,const char*,float,uint32_t){++cleared;abi=false;return 0;}
WfeSourceFont::NativeFunctions Functions(){return {reinterpret_cast<uintptr_t>(&Acquire),reinterpret_cast<uintptr_t>(&Retain),
    reinterpret_cast<uintptr_t>(&Release),reinterpret_cast<uintptr_t>(&Clear),reinterpret_cast<uintptr_t>(&Refresh),reinterpret_cast<uintptr_t>(&Invalidate)};}
void Reset(){
    fonts.clear();caches.clear();Setup();text="|cffff0000Test|r\nsecond line";
    Memory::Write(At(frame)+0x9C,reinterpret_cast<uintptr_t>(text.c_str()));Memory::Write(At(frame)+0x54,1u);
    Memory::Write(At(frame)+0x44,.1f);Memory::Write(At(frame)+0x48,.1f);Memory::Write(At(frame)+0x4C,.3f);Memory::Write(At(frame)+0x50,.2f);
    Memory::Write(At(frame)+0x94,0x12345678u);Memory::Write(At(frame)+0x98,0x87654321u);
    Memory::Write(At(frame)+0xA4,.3f);Memory::Write(At(frame)+0xA8,.1f);
    renderRoot={};Memory::Write(At(renderRoot),image.Address(0x95C768));Memory::Write(At(renderRoot)+0xB4,image.Address(0x95C850));
    Memory::Write(At(parent)+0x68,At(renderRoot));Memory::Write(At(parent)+0x94,1u);
    Memory::Write(At(frame)+0x7C,1u);Memory::Write(At(frame)+0x78,4u);
    callback={};acquired=retained=released=invalidated=refreshed=cleared=0;
    alive=enabled=abi=true;acquireFailure=wrongFlags=wrongPath=reuseGlyph=false;
}
bool Init(Owner& owner){return owner.InitializeForTest(image,At(frame),[](bool restoring){return alive&&(restoring||enabled);},Functions());}
bool Current(uintptr_t object,const Value& value){WfeSourceFont::Target target;
    return WfeSourceFont::DecodeSimple(image,At(frame),target)&&target.handle==object&&target.value==value;
}
void DestroyFrame(){
    alive=false;
    const auto cache=Memory::Value<uintptr_t>(At(frame)+0xA0),font=Memory::Value<uintptr_t>(At(frame)+0x8C);
    Memory::Write(At(frame)+0xA0,uintptr_t{});Memory::Write(At(frame)+0x8C,uintptr_t{});
    if(cache)Release(cache,0);if(font)Release(font,0);Memory::Write(At(frame)+4,0u);
}
bool Balanced(){
    if(!abi||cleared)return false;
    for(const auto& resource:fonts)if(Memory::Value<int32_t>(At(resource->node)+4)!=0)return false;
    for(const auto& resource:caches)if(Memory::Value<int32_t>(At(*resource)+4)!=0)return false;
    return true;
}
void ForeignFont(){
    const auto old=Memory::Value<uintptr_t>(At(frame)+0x8C),cache=Memory::Value<uintptr_t>(At(frame)+0xA0);
    const auto replacement=NewFont("Fonts\\foreign.ttf",3);
    Memory::Write(At(frame)+0x8C,replacement);Memory::Write(At(frame)+0x90,.025f);Memory::Write(At(frame)+0xA0,uintptr_t{});
    if(cache)Release(cache,0);if(old)Release(old,0);
}
void ReuseFrame(){
    frame={};const auto replacement=NewFont("Fonts\\reused.ttf",2);
    Memory::Write(At(frame),image.Address(0x95CE00));Memory::Write(At(frame)+4,9u);Memory::Write(At(frame)+0x74,At(parent));
    Memory::Write(At(frame)+0x8C,replacement);Memory::Write(At(frame)+0x90,.017f);Memory::Write(At(frame)+0x60,768.f);
    Memory::Write(At(frame)+0x54,1u);Memory::Write(At(frame)+0x9C,reinterpret_cast<uintptr_t>(text.c_str()));alive=true;
}
__declspec(naked) uintptr_t Stack(){
    __asm {
        mov eax,esp
        ret
    }
}
void Run(){
    const Value desired{"Fonts\\new.ttf",.02f,3};
    for(uint32_t originalFlags:{0u,1u,2u,3u})for(uint32_t flags:{0u,1u,2u,3u}){
        Reset();Memory::Write(At(font)+0x1B8,originalFlags);Owner owner;
        const Value original{path,.013f,originalFlags},wanted{u8"Fonts\\測試.ttf",.02f,flags};
        Check(Init(owner)&&!owner.Owns()&&!acquired&&!retained,"Font owner initialization captures no reference and makes no native call");
        const auto textPointer=Memory::Value<uintptr_t>(At(frame)+0x9C);
        Check(owner.Set(wanted)&&owner.Owns()&&owner.MatchesApplied(wanted)&&!owner.MatchesApplied({wanted.path,wanted.height+0.01f,wanted.flags})&&acquiredFlags==flags&&acquiredPath==wanted.path&&acquiredHeight==wanted.height*768.f&&
            retained==1&&Memory::Value<int32_t>(At(handle)+4)==1&&Current(Memory::Value<uintptr_t>(At(frame)+0x8C),wanted),
            "Font transaction passes raw style bits and physical height through real first-party fastcall then retains only the original reference");
        Check(owner.Restore()&&!owner.Owns()&&Current(At(handle),original)&&Memory::Value<int32_t>(At(handle)+4)==1&&
            Memory::Value<uintptr_t>(At(frame)+0x9C)==textPointer&&Memory::Value<uint32_t>(At(frame)+0x94)==0x12345678&&
            Memory::Value<uint32_t>(At(frame)+0x98)==0x87654321&&!Memory::Value<uint32_t>(At(frame)+0xA4)&&!Memory::Value<uint32_t>(At(frame)+0xA8),
            "Exact original resource height and both style bits restore without overwriting unrelated native words or text");
        owner.Retire();DestroyFrame();Check(Balanced()&&Memory::Value<int32_t>(At(handle)+4)==0,
            "Native thiscall reference and refresh calls balance all frame cache and retained font references");
    }
    Reset();{Owner owner;Init(owner);const Value same{"fonts/FRIZQT__.ttf",.013f,1};
        Check(owner.Set(same)&&!owner.Owns()&&!acquired&&!retained&&!released,
            "Case and separator equivalent font requests are no-ops without capturing a new baseline");owner.Retire();DestroyFrame();}
    Reset();{Owner owner;Init(owner);bool ok=owner.Set(desired);const auto first=Memory::Value<uintptr_t>(At(frame)+0x8C);
        const Value next{"Fonts\\next.ttf",.03f,2};ok=owner.Set(next)&&ok;
        Check(ok&&retained==1&&Memory::Value<int32_t>(first+4)==0&&owner.Restore()&&Current(At(handle),{path,.013f,1}),
            "Successive font changes keep the first baseline and release the previous written font");owner.Retire();DestroyFrame();Check(Balanced(),"Successive font changes leave no additional font or cache references");}
    Reset();{Owner owner;Init(owner);reuseGlyph=true;bool ok=true;
        for(float height:{.0131f,.0132f,.0133f})ok=owner.Set({path,height,1})&&Current(At(handle),{path,height,1})&&
            Memory::Value<int32_t>(At(handle)+4)==2&&ok;
        Check(ok&&retained==1&&owner.Restore()&&Memory::Value<int32_t>(At(handle)+4)==1&&Current(At(handle),{path,.013f,1}),
            "Rounded native glyph-cache hits can alias the original and written handle without losing or double releasing a reference");
        owner.Retire();DestroyFrame();Check(Balanced(),"Aliased acquired frame and baseline references balance independently");}
    for(unsigned failure=0;failure<3;++failure){Reset();Owner owner;Init(owner);
        acquireFailure=failure==0;wrongFlags=failure==1;wrongPath=failure==2;
        const auto before=frame;
        Check(!owner.Set(desired)&&frame==before&&!owner.Owns()&&!retained&&Memory::Value<int32_t>(At(handle)+4)==1,
            "Failed acquisition or mismatched acquired path/style preserves the complete native frame before publication");
        owner.Retire();DestroyFrame();Check(Balanced(),"Rejected acquisition releases only a verified acquired resource");
    }
    for(unsigned fault=0;fault<11;++fault){Reset();Owner owner;Init(owner);auto value=desired;
        if(fault==0)value.path="";if(fault==1)value.path="bad\nfont";if(fault==2)value.path=std::string("a\0b",3);
        if(fault==3)value.path.assign(WfeSourceFont::kMaxPathBytes,'a');if(fault==4)value.flags=4;
        if(fault==5)value.height=0;if(fault==6)value.height=-.01f;if(fault==7)value.height=2.01f;
        if(fault==8)value.height=(std::numeric_limits<float>::infinity)();if(fault==9)value.height=(std::numeric_limits<float>::quiet_NaN)();
        if(fault==10){Memory::Write(At(frame)+0x60,(std::numeric_limits<float>::max)());value.height=2;}
        const auto before=frame;
        Check(!owner.Set(value)&&frame==before&&!acquired&&!retained&&!owner.Owns(),"Invalid font requests are rejected before any native acquisition or frame write");
        owner.Retire();DestroyFrame();
    }
    for(unsigned fault=0;fault<10;++fault){Reset();WfeSourceFont::Target sentinel;WfeSourceFont::DecodeSimple(image,At(frame),sentinel);auto output=sentinel;
        if(fault<4)Memory::Write(At(frame)+0x44+fault*4,(std::numeric_limits<float>::quiet_NaN)());
        if(fault>=4&&fault<8)Memory::Write(At(frame)+0xB0+(fault-4)*4,(std::numeric_limits<float>::infinity)());
        if(fault==8)Memory::Write(At(frame)+0x9C,uintptr_t{1});
        if(fault==9){Memory::Write(At(frame)+0x44,-(std::numeric_limits<float>::max)());Memory::Write(At(frame)+0x4C,(std::numeric_limits<float>::max)());}
        Check(!WfeSourceFont::PreflightRender(image,At(frame),output)&&Same(output,sentinel),
            "Invalid native text rectangles or metrics cannot pass render preflight or publish partial output");
        DestroyFrame();
    }
    for(unsigned fault=0;fault<7;++fault){Reset();WfeSourceFont::Target original;WfeSourceFont::DecodeSimple(image,At(frame),original);auto output=original;
        if(fault==0)Memory::Write(At(parent)+0x68,uintptr_t{1});
        if(fault==1)Memory::Write(At(renderRoot),image.Address(0x95CDC4));
        if(fault==2)Memory::Write(At(renderRoot)+0xB4,image.Address(0x98C4D4));
        if(fault==3)Memory::Write(At(frame)+0x78,0xFFFFFFFFu);
        if(fault==4)Memory::Write(At(parent)+0x84,0xFFFFFFFFu);
        if(fault==5)Memory::Write(At(frame)+0x78,50u);
        if(fault==6)Memory::Write(At(parent)+0x84,10u);
        Check(!WfeSourceFont::PreflightRender(image,At(frame),output)&&Same(output,original),
            "Malformed native invalidate root class or overflowing dirty-layer index is rejected before native writes");
        DestroyFrame();
    }
    Reset();{Memory::Write(At(parent)+0x84,9u);Owner owner;Init(owner);
        Check(owner.Set(desired)&&Memory::Value<uint32_t>(At(renderRoot)+0x2C8)==1&&owner.Restore(),
            "Highest native dirty-layer element 49 remains valid and receives the original invalidation write");
        owner.Retire();DestroyFrame();Check(Balanced(),"Full native dirty-layer invalidation keeps all font references balanced");}
    Reset();{WfeSourceFont::ReferencedFont original;WfeSourceFont::DecodeReferenced(image,At(handle),original);auto result=original;
        Memory::Write(At(handle),image.Address(0x95CDC4));
        Check(!WfeSourceFont::DecodeReferenced(image,At(handle),result)&&result.handle==original.handle&&result.font==original.font&&
            result.file==original.file&&result.path==original.path&&result.flags==original.flags,
            "An acquired resource is independently rejected without attaching it to a frame or publishing partial output");
        Memory::Write(At(handle),image.Address(0x9645BC));DestroyFrame();}
    SYSTEM_INFO system{};GetSystemInfo(&system);const auto page=system.dwPageSize;
    const auto rootGuard=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));DWORD protection=0;
    if(rootGuard&&VirtualProtect(rootGuard+page,page,PAGE_NOACCESS,&protection)){
        Reset();const auto root=reinterpret_cast<uintptr_t>(rootGuard+page-0x2CC);
        std::memcpy(reinterpret_cast<void*>(root),renderRoot.data(),0x2CC);Memory::Write(At(parent)+0x68,root);WfeSourceFont::Target decoded;
        Check(WfeSourceFont::PreflightRender(image,At(frame),decoded),"Exact native dirty-array extent ending at a guard page is valid");
        Memory::Write(At(parent)+0x68,root+4);Check(!WfeSourceFont::PreflightRender(image,At(frame),decoded),"Truncated dirty-array root cannot be passed to native invalidation");
        Memory::Write(At(parent)+0x68,root);VirtualProtect(rootGuard,page,PAGE_READONLY,&protection);
        Check(!WfeSourceFont::PreflightRender(image,At(frame),decoded),"Read-only native dirty-array storage is rejected before any native calls");
        Memory::Write(At(parent)+0x94,0u);
        Check(WfeSourceFont::PreflightRender(image,At(frame),decoded),"Dormant parent invalidation preserves native behavior without requiring unused writable root storage");
        Memory::Write(At(parent)+0x94,1u);Memory::Write(At(frame)+0x7C,0u);Memory::Write(At(parent)+0x68,uintptr_t{1});
        Check(WfeSourceFont::PreflightRender(image,At(frame),decoded),"Hidden native regions never dereference an unused invalidation root");DestroyFrame();
    }else Check(false,"Native font root guard allocation");
    if(rootGuard)VirtualFree(rootGuard,0,MEM_RELEASE);
    for(bool nullText:{false,true}){Reset();Owner owner;text="";Memory::Write(At(frame)+0x9C,nullText?uintptr_t{}:reinterpret_cast<uintptr_t>(text.c_str()));Init(owner);
        Check(owner.Set(desired)&&owner.Restore()&&invalidated==2&&!refreshed&&!Memory::Value<uintptr_t>(At(frame)+0xA0),
            "Null and empty native text invalidate the new font without creating a spurious text cache");
        owner.Retire();DestroyFrame();Check(Balanced(),"Empty text follows the same balanced font reference lifetime");}
    Reset();{text.assign(1024*1024-1,'a');Memory::Write(At(frame)+0x9C,reinterpret_cast<uintptr_t>(text.c_str()));WfeSourceFont::Target decoded;
        Check(WfeSourceFont::PreflightRender(image,At(frame),decoded),"Maximum bounded native text is accepted without an arbitrary short tooltip limit");
        text.push_back('a');Memory::Write(At(frame)+0x9C,reinterpret_cast<uintptr_t>(text.c_str()));
        Check(!WfeSourceFont::PreflightRender(image,At(frame),decoded),"Overlong native text is rejected before unbounded refresh scanning");DestroyFrame();}
    Reset();{Memory::Write(At(handle)+4,static_cast<uint32_t>((std::numeric_limits<int32_t>::max)()));Owner owner;Init(owner);const auto before=frame;
        Check(!owner.Set(desired)&&frame==before&&!acquired&&!retained&&!owner.Owns()&&Memory::Value<int32_t>(At(handle)+4)==(std::numeric_limits<int32_t>::max)(),
            "A full font reference count rejects acquisition before even an aliasing native cache hit could overflow");
        Memory::Write(At(handle)+4,1u);owner.Retire();DestroyFrame();Check(Balanced(),"Reference overflow rejection leaves no additional resource references");}
    for(unsigned change=0;change<4;++change){Reset();Owner owner;Init(owner);owner.Set(desired);
        if(change==0)ForeignFont();if(change==1)Memory::Write(At(frame)+0x90,.03f);if(change==2)Memory::Write(At(frame)+0x60,1024.f);
        if(change==3)Memory::Write(At(frame)+0x74,uintptr_t{});
        const auto before=frame;
        Check(!owner.Restore()&&!owner.Owns()&&frame==before&&Memory::Value<int32_t>(At(handle)+4)==0,
            "Foreign font height scale or parent changes yield ownership and preserve the external native state");
        owner.Retire();DestroyFrame();Check(Balanced(),"Yielding foreign state releases the held original exactly once");
    }
    Reset();{Owner owner;Init(owner);owner.Set(desired);const auto old=Memory::Value<uintptr_t>(At(frame)+0xA0);Release(old,0);
        const auto replacement=NewCache();Memory::Write(At(frame)+0xA0,replacement);const auto calls=acquired;
        Check(owner.Set(desired)&&owner.Owns()&&calls==acquired&&owner.Restore()&&Memory::Value<int32_t>(replacement+4)==0,
            "Normal native text-cache replacement preserves font ownership and is released by the next restoration");
        owner.Retire();DestroyFrame();Check(Balanced(),"Text-cache rebuild does not leak or double-release font references");}
    for(Event event:{Event::Acquire,Event::Retain,Event::Release,Event::Invalidate,Event::Refresh})for(unsigned action=0;action<4;++action){
        Reset();Owner owner;Init(owner);trigger=event;
        callback=[&](){if(action==0){enabled=false;owner.Restore();}if(action==1){owner.Retire();DestroyFrame();}
            if(action==2)ForeignFont();if(action==3)abi=abi&&!owner.Set({"Fonts\\reentrant.ttf",.03f,1});};
        const bool applied=owner.Set(desired);
        if(action==0)Check(!applied&&!owner.Owns()&&Current(At(handle),{path,.013f,1})&&Memory::Value<int32_t>(At(handle)+4)==1,
            "Disable/restore during each native stage waits for the call to return and restores the original font");
        if(action==1)Check(!applied&&!owner.Owns()&&!alive&&Memory::Value<uintptr_t>(At(frame)+0x8C)==0,
            "Retirement during each native stage releases leases without writing a destroyed frame");
        if(action==2)Check(!applied&&!owner.Owns()&&Current(Memory::Value<uintptr_t>(At(frame)+0x8C),{"Fonts\\foreign.ttf",.025f,3}),
            "Foreign replacement during each native stage remains intact after transaction cancellation");
        if(action==3)Check(applied&&owner.Owns()&&acquired==1&&owner.Restore(),
            "Reentrant font sets are rejected without disturbing the outer transaction");
        owner.Retire();if(alive)DestroyFrame();Check(Balanced(),"Native callback cancellation balances every acquired retained and detached reference");
    }
    for(Event event:{Event::Acquire,Event::Retain,Event::Release,Event::Invalidate,Event::Refresh}){
        Reset();Owner owner;Init(owner);trigger=event;std::array<uintptr_t,0xC4/4> reused{};
        callback=[&](){owner.Retire();DestroyFrame();ReuseFrame();reused=frame;};
        Check(!owner.Set(desired)&&!owner.Owns()&&frame==reused&&Current(Memory::Value<uintptr_t>(At(frame)+0x8C),{"Fonts\\reused.ttf",.017f,2}),
            "Same-address same-class native reuse during every call never inherits old font writes or restoration");
        DestroyFrame();Check(Balanced(),"Frame reuse keeps detached resources and strong original lease independent of the new frame");
    }
    Reset();{Owner owner;Init(owner);owner.Set(desired);const auto before=frame;owner.Retire();const auto calls=released;
        Check(!owner.Owns()&&frame==before&&!owner.Set(desired)&&!owner.Restore()&&released==calls,
            "Explicit retirement leaves the live frame resource with the game and permanently rejects stale operations");
        DestroyFrame();Check(Balanced(),"Retirement frees only the held original and game destruction frees the current font");}
    Reset();{Owner owner;Init(owner);owner.Set(desired);const auto before=frame;const auto calls=released;
        bool set=true,restore=true;std::thread worker([&](){set=owner.Set(desired);restore=owner.Restore();owner.Retire();});worker.join();
        Check(!set&&!restore&&frame==before&&released==calls&&owner.Owns(),"Foreign-thread font operations make no calls and leave ownership for the game thread");
        enabled=false;Check(owner.Restore()&&!owner.Owns(),"The game thread restores after disable even when applying is no longer allowed");
        owner.Retire();DestroyFrame();Check(Balanced(),"Foreign-thread attempts leave no dangling reference after game-thread cleanup");}
    Reset();{Owner owner;Init(owner);bool ok=true;const auto stack=Stack();
        for(unsigned cycle=0;cycle<10000&&ok;++cycle){const Value value{"Fonts\\loop.ttf",.02f,cycle%4};
            ok=owner.Set(value)&&owner.Restore()&&Memory::Value<int32_t>(At(handle)+4)==1&&!owner.Owns();}
        Check(ok&&Stack()==stack&&retained==10000&&acquired==10000&&abi&&!cleared,
            "10000 first-party native ABI font transactions preserve stack raw flags and original reference balance");
        owner.Retire();DestroyFrame();Check(Balanced(),"10000 complete font replacements and restorations release every temporary resource");}
}
}
#include "AssistSourceFontDefaultProbe.inl"
}
int main(){
    NativeEvidence();
    const auto allocation=VirtualAlloc(nullptr,0xC00000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    if(!allocation){Check(false,"Native font fixture image allocation");return 1;}
    image={reinterpret_cast<uintptr_t>(allocation),0xC00000};
    FunctionInspection();
    Setup();WfeSourceFont::Target decoded;
    Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&decoded.object==At(frame)&&decoded.parent==At(parent)&&
        decoded.handle==At(handle)&&decoded.font==At(font)&&decoded.file==At(file)&&decoded.cache==At(cache)&&decoded.scale==768.f&&
        decoded.value.path==path&&decoded.value.height==.013f&&decoded.value.flags==1,
        "Native simple font graph decodes owned filename logical height flags and all live identities");
    const auto original=decoded;ResourceTypeRegression(original);ReferencePreflight(original);path.assign(500,'x');
    Check(decoded.value.path=="Fonts\\FRIZQT__.TTF","Decoded path owns its bytes independently of resource string replacement");
    for(uint32_t flags:{0u,1u,2u,3u,0xFFFFFFFEu}){Setup();Memory::Write(At(font)+0x1B8,flags);
        Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&decoded.value.flags==(flags&3u),
            "Native flags preserve both renderer style bits and ignore unrelated bits");}
    Setup();path=u8"Fonts\\萬國碼字體.otf";Memory::Write(At(file)+0x1C,reinterpret_cast<uintptr_t>(path.c_str()));
    Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&decoded.value.path==path,"Native font path preserves non-ASCII bytes");
    for(unsigned fault=0;fault<15;++fault){Setup();auto sentinel=original;decoded=sentinel;
        if(fault==0)Memory::Write(At(frame),image.Address(0x95CDC4));
        if(fault==1)Memory::Write(At(frame)+4,8u);
        if(fault==2)Memory::Write(At(frame)+0x74,uintptr_t{});
        if(fault==3)Memory::Write(At(parent)+4,8u);
        if(fault==4)Memory::Write(At(parent),uintptr_t{});
        if(fault==5)Memory::Write(At(parent)+0x44,At(parent));
        if(fault==6)Memory::Write(image.Address(0x9916F8+0x64),image.Address(0xBA100));
        if(fault==7)Memory::Write(At(frame)+0x8C,uintptr_t{});
        if(fault==8)Memory::Write(At(handle)+4,0u);
        if(fault==9)Memory::Write(At(handle)+4,0xFFFFFFFFu);
        if(fault==10)Memory::Write(At(handle)+0x20,uintptr_t{});
        if(fault==11)Memory::Write(At(font)+0xA0,uintptr_t{});
        if(fault==12)Memory::Write(At(file)+0x1C,uintptr_t{});
        if(fault==13){path="";Memory::Write(At(file)+0x1C,reinterpret_cast<uintptr_t>(path.c_str()));}
        if(fault==14){path="Fonts\ninvalid";Memory::Write(At(file)+0x1C,reinterpret_cast<uintptr_t>(path.c_str()));}
        Check(!WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&Same(decoded,sentinel),
            "Invalid font class parent method table reference count resource pointer or path leaves output unchanged");
    }
    for(float value:{0.f,-.01f,2.001f,(std::numeric_limits<float>::infinity)(),(std::numeric_limits<float>::quiet_NaN)()}){
        Setup();Memory::Write(At(frame)+0x90,value);decoded=original;
        Check(!WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&Same(decoded,original),"Invalid font logical heights leave output unchanged");
    }
    Setup();decoded=original;
    Check(!WfeSourceFont::DecodeSimple({},At(frame),decoded)&&Same(decoded,original)&&
        !WfeSourceFont::DecodeSimple({image.base,0x950000},At(frame),decoded)&&Same(decoded,original),"Missing or truncated game image rejects decoding without partial output");
    SYSTEM_INFO system{};GetSystemInfo(&system);const auto page=system.dwPageSize;
    const auto guard=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));DWORD protection=0;
    if(guard&&VirtualProtect(guard+page,page,PAGE_NOACCESS,&protection)){
        Setup();const auto object=reinterpret_cast<uintptr_t>(guard+page-0xC4);std::memcpy(reinterpret_cast<void*>(object),frame.data(),0xC4);
        Check(WfeSourceFont::DecodeSimple(image,object,decoded),"Exact native simple font allocation ending at a guard page is accepted");
        Memory::Write(object+0x74,reinterpret_cast<uintptr_t>(guard+page-0x94));decoded=original;
        Check(!WfeSourceFont::DecodeSimple(image,object,decoded)&&Same(decoded,original),"Truncated native parent at a guard page is rejected");
        Setup();const auto name=reinterpret_cast<uintptr_t>(guard);Memory::Write(At(file)+0x1C,name);
        std::memset(guard,'a',page);guard[page-1]=0;
        Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&decoded.value.path.size()==WfeSourceFont::kMaxPathBytes-1,
            "Maximum bounded native filename ending at a guard page is accepted");
        guard[page-1]='a';decoded=original;
        Check(!WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&Same(decoded,original),"Unterminated maximum native filename is bounded and leaves output unchanged");
        guard[page-3]='x';Memory::Write(At(file)+0x1C,reinterpret_cast<uintptr_t>(guard+page-3));
        Check(!WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&Same(decoded,original),"Unreadable native filename tail is rejected without crossing the guard page");
        const std::string shortName="Fonts\\short.ttf";const auto shortAddress=reinterpret_cast<uintptr_t>(guard+page-shortName.size()-1);
        std::memcpy(reinterpret_cast<void*>(shortAddress),shortName.c_str(),shortName.size()+1);Memory::Write(At(file)+0x1C,shortAddress);
        Check(WfeSourceFont::DecodeSimple(image,At(frame),decoded)&&decoded.value.path==shortName,"Short valid native filename immediately before a guard page remains readable");
        OwnerProbe::Reset();
        const std::string shortText="Hello";const auto shortTextAddr=reinterpret_cast<uintptr_t>(guard+page-shortText.size()-1);
        std::memcpy(reinterpret_cast<void*>(shortTextAddr),shortText.c_str(),shortText.size()+1);Memory::Write(At(frame)+0x9C,shortTextAddr);
        Check(WfeSourceFont::PreflightRender(image,At(frame),decoded),"Short valid native frame text immediately before a guard page passes render preflight");
        OwnerProbe::DestroyFrame();
        Setup();std::memcpy(guard,frame.data(),0xC4);VirtualProtect(guard,page,PAGE_READONLY,&protection);decoded=original;
        Check(!WfeSourceFont::DecodeSimple(image,reinterpret_cast<uintptr_t>(guard),decoded)&&Same(decoded,original),"Readonly font object is not a writable restoration target");
    }else Check(false,"Native font boundary fixture allocation");
    if(guard)VirtualFree(guard,0,MEM_RELEASE);
    OwnerProbe::Run();
    DefaultFontProbe::Run();
    VirtualFree(allocation,0,MEM_RELEASE);
    std::cout<<passes<<" PASS, "<<failures<<" FAIL\n";return failures?1:0;
}

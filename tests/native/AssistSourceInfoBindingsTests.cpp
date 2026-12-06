#include "../../dllloader/dllloader/AssistSourceInfoBindings.h"
#include <array>
#include <algorithm>
#include <iostream>
#include <limits>
#include <vector>
using namespace WfeSource;
namespace B=WfeSourceInfoBindings;
using E=WfeSourceInfoLayoutPlan::Element;
namespace {
unsigned passes=0,failures=0;
void Check(bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';ok?++passes:++failures;}
GameImage image;
unsigned page=0;
std::vector<void*> allocations;
uintptr_t ui=0,console=0,info=0,panel=0;
struct Type{unsigned vt,size;};
// Independently transcribed from native allocation/factory/FDF instructions.
constexpr std::array<Type,6> panels{{
    {0x9915F8,0x170},{0x99116C,0x148},{0x991678,0x134},
    {0x991868,0x134},{0x9916F8,0x130},{0x991778,0x12C}}};
constexpr std::array<Type,8> icons{{
    {0x9912CC,0x13C},{0x9912CC,0x13C},{0x991340,0x13C},{0x9913B4,0x138},
    {0x991428,0x138},{0x99149C,0x138},{0x991510,0x138},{0x991584,0x148}}};
uintptr_t Pointer(uintptr_t object,unsigned offset){return Memory::Value<uintptr_t>(object+offset);}
void Free(){for(auto p:allocations)VirtualFree(p,0,MEM_RELEASE);allocations.clear();}
uintptr_t Raw(unsigned size){
    if(!size||size>page)return 0;
    auto p=VirtualAlloc(nullptr,page*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);DWORD old=0;
    if(!p||!VirtualProtect(static_cast<char*>(p)+page,page,PAGE_NOACCESS,&old))return 0;
    allocations.push_back(p);return reinterpret_cast<uintptr_t>(p)+page-size;
}
uintptr_t Object(Type type,uintptr_t parent=0,bool region=false){
    const auto a=Raw(type.size);if(!a)return 0;
    Memory::Write(a,image.Address(type.vt));Memory::Write(a+4,9u);
    Memory::Write(a+(region?0x74:0x6C),parent);
    if(!region){Memory::Write(image.Address(type.vt+0x64),image.Address(0xB96B0));Memory::Write(image.Address(type.vt+0x68),image.Address(0xBA100));}
    return a;
}
uintptr_t Child(unsigned offset,Type type,bool region=false,uintptr_t owner=0){
    if(!owner)owner=panel;
    auto object=Object(type,owner,region);Memory::Write(owner+offset,object);return object;
}
void Setup(B::Panel kind){
    Free();ui=Object({0x98C3EC,0x42C});Memory::Write(ui+0xB4,image.Address(0x98C4D4));Memory::Write(ui+0xB8,9u);
    console=Object({0x95C8A4,0x98});info=Object({0x99197C,0x154},console);
    Memory::Write(ui+0x428,console);Memory::Write(ui+0x3C4,info);
    unsigned i=static_cast<unsigned>(kind);panel=Object(panels[i],info);Memory::Write(info+0x130+i*4,panel);
    const Type font{0x95CE00,0xC4},texture{0x95CDC4,0xC4},status{0x95CABC,0x98};
    switch(kind){
    case B::Panel::Unit:
        Child(0x128,font,true);Child(0x144,status);Child(0x148,status);
        for(unsigned j=0;j<8;++j){auto icon=Child(0x14C+j*4,icons[j]);Child(0x124,texture,true,icon);if(j<4)Child(0x134,font,true,icon);}
        break;
    case B::Panel::Building:
        Child(0x128,font,true);Child(0x130,font,true);Child(0x138,texture,true);Child(0x134,status);
        Child(0x13C,{0x98F628,0x6A4});Child(0x144,{0x98F628,0x6A4});Child(0x140,{0x95C928,0x15C});break;
    case B::Panel::Cargo:Child(0x128,font,true);Child(0x130,{0x98F790,0x164});break;
    case B::Panel::Group:Child(0x130,{0x95C928,0x15C});break;
    case B::Panel::Item:Child(0x128,font,true);Child(0x12C,font,true);break;
    case B::Panel::Destructable:Child(0x128,font,true);break;
    default:break;
    }
}
bool Decode(B::Panel kind,B::Snapshot& value){return B::DecodeFixed(image,ui,kind,value);}
void NativeEvidence(){
    auto mod=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);
    auto base=reinterpret_cast<uintptr_t>(mod);
    const auto bytes=[&](unsigned r,const std::vector<BYTE>& v){return base&&Memory::Matches(base+r,v);};
    const auto store=[&](unsigned r,BYTE modrm,unsigned vt){
        const auto address=base+vt;
        return bytes(r,{0xC7,modrm,BYTE(address),BYTE(address>>8),BYTE(address>>16),BYTE(address>>24)});
    };
    Check(bytes(0x34AC13,{0x68,0x54,1,0,0})&&bytes(0x34AC37,{0xFF,0xB7,0x28,4,0,0})&&
        bytes(0x34AC3F,{0xE8,0xFC,0x62,3,0}),"Native InfoBar allocates 154 bytes and receives the console parent");
    for(auto entry:std::array<std::pair<unsigned,unsigned>,6>{{
        {0x381BA0,0x9915F8},{0x381440,0x99116C},{0x3814A0,0x991678},
        {0x381584,0x991868},{0x381B5E,0x9916F8},{0x381500,0x991778}}}){
        Check(store(entry.first,entry.first==0x381584?BYTE(7):BYTE(6),entry.second),
            "Independent native constructor identifies each of the six panel classes");
    }
    Check(bytes(0x39645B,{0x89,0x87,0x28,1,0,0})&&bytes(0x39646D,{0x89,0x87,0x2C,1,0,0})&&
        bytes(0x395F95,{0x89,0x86,0x28,1,0,0}),"Native item title description and destructable title use their exact fixed fields");
    Check(store(0xBA4DE,6,0x95C928)&&store(0x37F05B,7,0x98F790),
        "Group building and cargo grids use independently identified native classes");
    for(auto entry:std::array<std::pair<unsigned,unsigned>,7>{{
        {0x381AAA,0x9912CC},{0x381A4A,0x991340},{0x381B3E,0x9913B4},{0x381ADE,0x991428},
        {0x381AFE,0x99149C},{0x381B1E,0x991510},{0x3819FE,0x991584}}})
        Check(store(entry.first,6,entry.second),"Each native unit icon constructor identifies its own derived class");
    for(const auto& entry:std::array<std::pair<unsigned,const char*>,7>{{
        {0x95CABC,".?AVCSimpleStatusBar@@"},{0x95CE00,".?AVCSimpleFontString@@"},
        {0x95CDC4,".?AVCSimpleTexture@@"},{0x95C928,".?AVCSimpleGrid@@"},
        {0x98F790,".?AVCCargoGrid@@"},{0x98F628,".?AVCTrainableButton@@"},{0x95C8A4,".?AVCSimpleFrame@@"}}}){
        const auto locator=base?Memory::Value<uintptr_t>(base+entry.first-4):0;
        const auto type=Memory::Value<uintptr_t>(Memory::Add(locator,12));
        std::vector<BYTE> expected(entry.second,entry.second+std::strlen(entry.second)+1);
        Check(Memory::Matches(Memory::Add(type,8),expected),"Original native RTTI independently confirms fixed child class identity");
    }
    for(const auto table:{0x99197Cu,0x95C8A4u,0x95CABCu,0x98F628u,0x95C928u,0x98F790u,
        0x9912CCu,0x991340u,0x9913B4u,0x991428u,0x99149Cu,0x991510u,0x991584u,
        0x9915F8u,0x99116Cu,0x991678u,0x991868u,0x9916F8u,0x991778u})
        Check(base&&Memory::Value<uintptr_t>(base+table+0x64)==base+0xB96B0&&
            Memory::Value<uintptr_t>(base+table+0x68)==base+0xBA100,
            "Each supported simple-frame class has the expected original hide and show ABI");
    for(const auto& entry:std::array<std::pair<unsigned,unsigned>,7>{{
        {0x348241,0x13C},{0x3483D1,0x13C},{0x3484D1,0x138},{0x3485D1,0x138},
        {0x3486D1,0x138},{0x3487D4,0x138},{0x348854,0x148}}})
        Check(bytes(entry.first,{0x68,BYTE(entry.second),BYTE(entry.second>>8),0,0}),
            "Independent native factory allocation bounds each unit icon class");
    if(mod)FreeLibrary(mod);
}
uintptr_t grid=0,headers=0,cargoButtons=0,cargoCompanions=0;
unsigned matrixColumns=0;
void VectorHeader(uintptr_t header,unsigned count,uintptr_t data){
    Memory::Write(header,count+2);Memory::Write(header+4,count);Memory::Write(header+8,data);Memory::Write(header+12,0u);
}
uintptr_t CellSlot(unsigned index){return Pointer(headers+(index/matrixColumns)*0x10,8)+(index%matrixColumns)*4;}
void MatrixSetup(B::Panel kind,unsigned rows=2,unsigned columns=6){
    Setup(kind);grid=Pointer(panel,kind==B::Panel::Group?0x130:0x140);matrixColumns=columns;
    Memory::Write(grid+0x124,rows);Memory::Write(grid+0x128,columns);
    headers=Raw(rows*0x10);VectorHeader(grid+0x14C,rows,headers);
    for(unsigned r=0;r<rows;++r){auto data=Raw(columns*4);VectorHeader(headers+r*0x10,columns,data);
        for(unsigned col=0;col<columns;++col){
            auto cell=Object(kind==B::Panel::Group?Type{0x9917F8,0x140}:Type{0x98F628,0x6A4},grid);
            Memory::Write(data+col*4,cell);
            if(kind==B::Panel::Group){const auto overlay=Child(0x12C,{0x95C8A4,0x124},false,cell);
                const auto art=Object({0x95CDC4,0xC4},overlay,true);Memory::Write(cell+0x130,art);
                Child(0x134,{0x98F628,0x6A4},false,cell);Child(0x138,{0x98F52C,0x158},false,cell);Child(0x13C,{0x98F52C,0x158},false,cell);
            }
        }
    }
}
void CargoSetup(unsigned count=10,unsigned columns=5,unsigned mode=2){
    Setup(B::Panel::Cargo);grid=Pointer(panel,0x130);cargoButtons=Raw(count*4);cargoCompanions=Raw(count*4);
    VectorHeader(grid+0x134,count,cargoButtons);VectorHeader(grid+0x144,count,cargoCompanions);
    Memory::Write(grid+0x154,mode);Memory::Write(grid+0x158,columns);
    for(unsigned i=0;i<count;++i){auto button=Object({0x98F720,0x13C},grid);Memory::Write(cargoButtons+i*4,button);
        const auto point=Raw(0x14);Memory::Write(point,image.Address(0x95D470));Memory::Write(point+4,grid);
        Memory::Write(point+8,0u);Memory::Write(point+0xC,0.01f*i);Memory::Write(point+0x10,-.02f*float(i%4));Memory::Write(button+8,point);
        Child(0x12C,{0x98F628,0x6A4},false,button);Child(0x130,{0x98F52C,0x158},false,button);Child(0x134,{0x98F52C,0x158},false,button);
        Memory::Write(cargoCompanions+i*4,Object({0x95CDC4,0xC4},grid,true));
    }
}
uint64_t GraphDigest(){uint64_t digest=1469598103934665603ull;
    for(auto p:allocations)for(unsigned i=0;i<page;++i)digest=(digest^static_cast<BYTE*>(p)[i])*1099511628211ull;
    return digest;
}
bool DecodeComplete(B::Panel kind,B::CompleteSnapshot& value){return B::DecodeComplete(image,ui,kind,value);}
bool ReplaceTarget(const B::CompleteSnapshot& value,const B::Target& target,uintptr_t replacement){
    if(target.element==E::BuildingButton)return Memory::Write(CellSlot(target.index),replacement);
    if(target.element==E::CargoButton)return Memory::Write(cargoButtons+target.index*4,replacement);
    if(target.element==E::CargoCompanion)return Memory::Write(cargoCompanions+target.index*4,replacement);
    auto owner=target.element==E::GroupPrimaryChild?value.members[target.index]:target.parent;
    for(unsigned off=0x124;off<0x140;off+=4)if(Pointer(owner,off)==target.object)return Memory::Write(owner+off,replacement);
    return false;
}
void DynamicEvidence(){
    auto mod=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);auto base=reinterpret_cast<uintptr_t>(mod);
    const auto bytes=[&](unsigned r,const std::vector<BYTE>& v){return base&&Memory::Matches(base+r,v);};
    const auto store=[&](unsigned r,BYTE modrm,unsigned vt){const auto address=base+vt;
        return bytes(r,{0xC7,modrm,BYTE(address),BYTE(address>>8),BYTE(address>>16),BYTE(address>>24)});
    };
    const auto calls=[&](unsigned site,unsigned target){
        return bytes(site,{0xE8})&&int64_t(site)+5+Memory::Value<int32_t>(base+site+1)==target;
    };
    Check(calls(0x38175F,0xBFBD0)&&store(0xBFC09,6,0x95CDC4)&&bytes(0x38173B,{0x68,0xE8,0,0,0}),
        "The original group primary constructor installs CSimpleTexture rather than the font class");
    Check(calls(0x37F20C,0xBFBD0)&&store(0xBFC09,6,0x95CDC4)&&store(0xBFB24,6,0x95CE00)&&bytes(0x37F1ED,{0x68,0xE8,0,0,0}),
        "The original cargo companion constructor installs the texture class and differs from the native font constructor");
    Check(store(0x381665,6,0x9917F8)&&store(0x37EE13,6,0x98F720)&&store(0x383F94,7,0x98F52C),
        "Original dynamic group cargo and stat bar constructors identify their classes");
    Check(bytes(0xBB108,{0x89,0x87,0x24,1,0,0})&&bytes(0xBB10E,{0x89,0xB7,0x28,1,0,0})&&
        bytes(0xBB130,{0x8B,0xBF,0x54,1,0,0})&&bytes(0xBB1A1,{0x89,0x77,4}),
        "Native matrix dimensions row pointers and row counts match independent original stores");
    Check(bytes(0x381757,{0xFF,0xB6,0x2C,1,0,0})&&bytes(0x381775,{0x89,0x86,0x30,1,0,0})&&
        bytes(0x37EF1E,{0x89,0x86,0x30,1,0,0})&&bytes(0x37EFA4,{0x89,0x86,0x34,1,0,0}),
        "Group texture uses its intermediate parent and both cargo stat bar fields match original instructions");
    for(auto vt:{0x9917F8u,0x98F720u,0x98F52Cu})
        Check(base&&Memory::Value<uintptr_t>(base+vt+0x64)==base+0xB96B0&&Memory::Value<uintptr_t>(base+vt+0x68)==base+0xBA100,
            "Dynamic native classes share the expected simple frame hide show ABI");
    if(mod)FreeLibrary(mod);
}
void DynamicChecks(){
    DynamicEvidence();
    for(const auto kind:{B::Panel::Unit,B::Panel::Item,B::Panel::Destructable}){Setup(kind);B::CompleteSnapshot value;
        Check(DecodeComplete(kind,value)&&value.dynamic.empty()&&B::MatchesComplete(image,value),"Non-list panels retain their fixed graph in the complete decoder");
    }
    for(const auto kind:{B::Panel::Group,B::Panel::Building}){MatrixSetup(kind);B::CompleteSnapshot value;
        const auto digest=GraphDigest();const auto per=kind==B::Panel::Group?4u:1u;
        Check(DecodeComplete(kind,value)&&value.rows==2&&value.columns==6&&value.members.size()==12&&
            value.dynamic.size()==12*per&&B::MatchesComplete(image,value)&&GraphDigest()==digest,
            "Complete two row matrix discovery preserves native bytes and validates every member");
        const auto before=value;auto first=Pointer(CellSlot(0),0),last=Pointer(CellSlot(11),0);
        Memory::Write(CellSlot(0),last);Memory::Write(CellSlot(11),first);
        Check(!B::MatchesComplete(image,before),"Reordered matrix membership invalidates a complete snapshot");
        Memory::Write(CellSlot(0),first);Memory::Write(CellSlot(11),last);
        auto moved=Raw(2*0x10);std::memcpy(reinterpret_cast<void*>(moved),reinterpret_cast<void*>(headers),2*0x10);Memory::Write(grid+0x154,moved);
        Check(B::MatchesComplete(image,before),"Relocated row header arrays preserve membership without retaining raw array pointers");
        auto row=Raw(6*4);std::memcpy(reinterpret_cast<void*>(row),reinterpret_cast<void*>(Pointer(moved,8)),6*4);Memory::Write(moved+8,row);
        Check(B::MatchesComplete(image,before),"Relocated row member arrays preserve membership");
        Memory::Write(row+4,uintptr_t{});B::CompleteSnapshot sparse;
        Check(DecodeComplete(kind,sparse)&&sparse.members[1]==0&&sparse.members.size()==12&&sparse.dynamic.size()==11*per&&
            std::none_of(sparse.dynamic.begin(),sparse.dynamic.end(),[](const B::Target& t){return t.index==1;}),
            "Sparse matrix null cells are skipped without changing subsequent logical indices");
        Memory::Write(row+4,first);
        Check(DecodeComplete(kind,sparse)&&sparse.members[0]==sparse.members[1]&&sparse.dynamic.size()==12*per,
            "Aliased matrix cells retain native operation order for a future single-owner writer");
        MatrixSetup(kind,0,6);Check(DecodeComplete(kind,value)&&value.members.empty(),"Zero matrix rows are accepted without dereferencing arrays");
        MatrixSetup(kind,2,0);Check(DecodeComplete(kind,value)&&value.members.empty(),"Zero matrix columns are accepted without dereferencing arrays");
        for(unsigned fault=0;fault<11;++fault){MatrixSetup(kind);DecodeComplete(kind,value);const auto saved=value;
            auto member=Pointer(CellSlot(0),0);
            switch(fault){
            case 0:Memory::Write(grid+0x124,257u);break;
            case 1:Memory::Write(grid+0x128,257u);break;
            case 2:Memory::Write(grid+0x124,64u);Memory::Write(grid+0x128,64u);break;
            case 3:Memory::Write(grid+0x14C,1u);break;
            case 4:Memory::Write(grid+0x150,1u);break;
            case 5:Memory::Write(grid+0x154,uintptr_t{});break;
            case 6:Memory::Write(headers,5u);break;
            case 7:Memory::Write(headers+4,5u);break;
            case 8:Memory::Write(headers+8,uintptr_t{});break;
            case 9:Memory::Write(member,image.Address(0x991900));break;
            case 10:Memory::Write(member+0x6C,panel);break;
            }
            Check(!DecodeComplete(kind,value)&&value==saved,"Invalid matrix dimensions headers bounds class or parent leave complete output unchanged");
        }
        MatrixSetup(kind,1,kind==B::Panel::Group?256:96);
        Check(DecodeComplete(kind,value)&&value.members.size()==(kind==B::Panel::Group?256u:96u),"Maximum supported matrix member count remains bounded and valid");
    }
    MatrixSetup(B::Panel::Group,1,1);B::CompleteSnapshot group;DecodeComplete(B::Panel::Group,group);
    const auto cell=group.members[0],art=Pointer(cell,0x130),overlay=Pointer(cell,0x12C);
    Check(group.dynamic[0].object==art&&group.dynamic[0].parent==overlay,"Group primary texture validates the intermediate simple frame parent");
    Memory::Write(art+0x74,cell);const auto savedGroup=group;
    Check(!DecodeComplete(B::Panel::Group,group)&&group==savedGroup,"Group texture parent cannot be incorrectly flattened to the cell");
    Memory::Write(cell+0x130,uintptr_t{});Memory::Write(cell+0x12C,uintptr_t{});
    Check(DecodeComplete(B::Panel::Group,group)&&group.dynamic.size()==3,"Optional absent group texture does not require an unused intermediate parent");
    Memory::Write(cell+0x134,uintptr_t{});Memory::Write(cell+0x138,uintptr_t{});Memory::Write(cell+0x13C,uintptr_t{});
    Check(DecodeComplete(B::Panel::Group,group)&&group.dynamic.empty(),"Optional group children can all be absent while the cell retains membership");
    CargoSetup();B::CompleteSnapshot cargo;const auto digest=GraphDigest();
    Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.members.size()==10&&cargo.companions.size()==10&&cargo.dynamic.size()==50&&
        cargo.columns==5&&cargo.layoutMode==2&&cargo.cargoYBits.size()==10&&GraphDigest()==digest,
        "Complete paired cargo vectors preserve bytes and all five operations per member");
    const auto button=cargo.members[0],point=Pointer(button,8);
    Memory::Write(point+0x10,0x80000000u);
    Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.cargoYBits[0]==0x80000000u,"Cargo point zero Y preserves negative zero exactly");
    const auto zeroCargo=cargo;Memory::Write(point+0xC,.333f);
    Check(B::MatchesComplete(image,zeroCargo),"Cargo X changes do not invalidate membership or preserved Y");
    Memory::Write(point+0x10,.04f);
    Check(!B::MatchesComplete(image,zeroCargo),"Cargo Y changes invalidate the preserved layout input");
    Memory::Write(cargoButtons+4,uintptr_t{});Memory::Write(cargoButtons+8,uintptr_t(1));Memory::Write(cargoCompanions+8,uintptr_t(1));
    Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.members.size()==10&&cargo.dynamic.size()==5&&cargo.cargoYBits.size()==1,
        "Cargo stops at its first null button and does not dereference later entries");
    CargoSetup(1);auto one=Pointer(cargoButtons,0);Memory::Write(cargoCompanions,uintptr_t{});
    Memory::Write(one+0x12C,uintptr_t{});Memory::Write(one+0x130,uintptr_t{});Memory::Write(one+0x134,uintptr_t{});
    Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.dynamic.size()==1,"Optional cargo companion and child fields can be absent");
    for(unsigned fault=0;fault<16;++fault){CargoSetup();DecodeComplete(B::Panel::Cargo,cargo);const auto saved=cargo;
        auto anchor=Pointer(saved.members[0],8);
        switch(fault){
        case 0:Memory::Write(grid+0x138,257u);Memory::Write(grid+0x148,257u);break;
        case 1:Memory::Write(grid+0x148,9u);break;
        case 2:Memory::Write(grid+0x134,9u);break;
        case 3:Memory::Write(grid+0x144,9u);break;
        case 4:Memory::Write(grid+0x13C,uintptr_t{});break;
        case 5:Memory::Write(grid+0x14C,uintptr_t{});break;
        case 6:Memory::Write(grid+0x158,0u);break;
        case 7:Memory::Write(grid+0x158,257u);break;
        case 8:Memory::Write(anchor,image.Address(0x95D45C));break;
        case 9:Memory::Write(anchor+8,9u);break;
        case 10:Memory::Write(anchor+4,uintptr_t{});break;
        case 11:Memory::Write(anchor+0x10,(std::numeric_limits<float>::quiet_NaN)());break;
        case 12:Memory::Write(anchor+0x10,(std::numeric_limits<float>::infinity)());break;
        case 13:Memory::Write(anchor+0x10,2.01f);break;
        case 14:Memory::Write(anchor+0x10,-2.01f);break;
        case 15:Memory::Write(saved.members[0]+8,uintptr_t{});break;
        }
        Check(!DecodeComplete(B::Panel::Cargo,cargo)&&cargo==saved,"Invalid cargo vector pairs columns or native Y input leave complete output unchanged");
    }
    for(unsigned mode:{0u,1u,2u,3u,UINT_MAX}){CargoSetup(1,1,mode);
        Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.layoutMode==mode,"Cargo mode retains the native raw value for the numeric planner");
    }
    CargoSetup(0,0);Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.members.empty()&&cargo.cargoYBits.empty(),"Empty cargo pairs allow zero columns without reading data");
    CargoSetup(256,256);Check(DecodeComplete(B::Panel::Cargo,cargo)&&cargo.dynamic.size()==1280,"Maximum supported cargo vectors are bounded and fully decoded");
    for(const auto kind:{B::Panel::Group,B::Panel::Building,B::Panel::Cargo}){
        const auto setup=[&]{if(kind==B::Panel::Cargo)CargoSetup(1);else MatrixSetup(kind,1,1);};
        setup();B::CompleteSnapshot value;DecodeComplete(kind,value);auto count=value.dynamic.size();
        for(size_t j=0;j<count;++j)for(unsigned fault=0;fault<5;++fault){setup();DecodeComplete(kind,value);const auto before=value;
            auto target=value.dynamic[j];const auto table=Pointer(target.object,0),rva=unsigned(table-image.base);
            const bool region=rva==0x95CE00||rva==0x95CDC4;unsigned minimum=region?0xC4:rva==0x98F628?0x6A4:rva==0x98F52C?0x158:0x13C;
            DWORD previous=0;const auto address=target.object-target.object%page;
            bool changed=true;
            if(fault==0)Memory::Write(target.object,uintptr_t{});
            if(fault==1)Memory::Write(target.object+4,8u);
            if(fault==2)Memory::Write(target.object+(region?0x74:0x6C),console);
            if(fault==3)changed=ReplaceTarget(before,target,Object({rva,minimum-4},target.parent,region));
            if(fault==4)VirtualProtect(reinterpret_cast<void*>(address),page,PAGE_READONLY,&previous);
            Check(changed&&!DecodeComplete(kind,value)&&value==before&&!B::MatchesComplete(image,before),
                "Every dynamic target rejects invalid class tag parent truncated extent and readonly memory");
            if(fault==4)VirtualProtect(reinterpret_cast<void*>(address),page,previous,&previous);
        }
    }
    bool cycles=true;
    for(unsigned i=0;i<128;++i){const auto kind=i%2?B::Panel::Cargo:B::Panel::Group;
        if(kind==B::Panel::Cargo)CargoSetup(2,1,2);else MatrixSetup(kind,1,2);B::CompleteSnapshot value;
        cycles=cycles&&DecodeComplete(kind,value)&&B::MatchesComplete(image,value);Memory::Write(info+0x130+unsigned(kind)*4,uintptr_t{});
        cycles=cycles&&!B::MatchesComplete(image,value);
    }
    Check(cycles,"128 complete dynamic graph replacement cycles reject removed panel membership");
}
uint32_t Bits(float value){uint32_t bits=0;std::memcpy(&bits,&value,4);return bits;}
bool SamePlanned(const B::PlannedTarget& a,const B::PlannedTarget& b){
    const auto& x=a.geometry;const auto& y=b.geometry;
    if(!(a.binding==b.binding)||a.relatives!=b.relatives||x.points!=y.points||x.anchorCount!=y.anchorCount||
        x.defaultFont!=y.defaultFont||x.fontArgument!=y.fontArgument)return false;
    const auto dimension=[](const auto& l,const auto& r){return l.action==r.action&&Bits(l.value)==Bits(r.value);};
    if(!dimension(x.width,y.width)||!dimension(x.height,y.height)||!dimension(x.fontHeight,y.fontHeight))return false;
    for(size_t i=0;i<x.anchors.size();++i){const auto& l=x.anchors[i];const auto& r=y.anchors[i];
        if(l.point!=r.point||l.relative!=r.relative||l.relativePoint!=r.relativePoint||Bits(l.x)!=Bits(r.x)||Bits(l.y)!=Bits(r.y))return false;
    }
    return true;
}
bool SamePlans(const B::PlanSet& a,const B::PlanSet& b){
    if(!(a.bindings==b.bindings)||!SamePlanned(a.root,b.root)||a.targets.size()!=b.targets.size())return false;
    for(size_t i=0;i<a.targets.size();++i)if(!SamePlanned(a.targets[i],b.targets[i]))return false;
    return true;
}
void PlanChecks(){
    using Points=WfeSourceInfoLayoutPlan::Points;
    using Scalar=WfeSourceUpgradedLayoutPlan::Scalar;
    std::array<bool,unsigned(E::Count)> roles{};
    for(unsigned k=0;k<6;++k)for(int ratio:{INT_MIN,0,1,2,3,4,INT_MAX})for(bool upgraded:{false,true})for(bool visible:{false,true}){
        const auto kind=B::Panel(k);
        if(kind==B::Panel::Group||kind==B::Panel::Building)MatrixSetup(kind);
        else if(kind==B::Panel::Cargo)CargoSetup();else Setup(kind);
        const auto digest=GraphDigest();B::PlanSet plans;
        const bool decoded=B::BuildPlans(image,ui,kind,ratio,upgraded,visible,plans);
        bool valid=decoded&&plans.targets.size()==plans.bindings.base.fixed.size()+plans.bindings.dynamic.size()&&
            plans.root.binding.object==info&&plans.root.binding.parent==console&&
            plans.root.geometry.points==(visible&&!upgraded?Points::Restore:Points::Replace)&&GraphDigest()==digest;
        if(decoded){roles[unsigned(plans.root.binding.element)]=true;
            if(!visible)valid=valid&&plans.root.relatives[0]==console&&Bits(plans.root.geometry.anchors[0].x)==0xBF800000;
            for(const auto& t:plans.targets){roles[unsigned(t.binding.element)]=true;
                if(t.binding.element==E::UnitIconLabel)valid=valid&&t.relatives[0]==Pointer(t.binding.parent,0x124)&&t.relatives[0]!=t.binding.parent;
                if(t.binding.element==E::ItemDescription&&upgraded)valid=valid&&t.relatives[0]==Pointer(panel,0x128);
                if(t.binding.element==E::UnitIconArt&&t.binding.index==6)valid=valid&&
                    (upgraded? t.geometry.height.action==Scalar::Set&&Bits(t.geometry.height.value)==0x3D0B4396:t.geometry.height.action==Scalar::Restore);
            }
        }
        Check(valid,"Native plan bridge covers ratio fallbacks mode visibility relative targets and special icon height without writes");
    }
    Check(std::all_of(roles.begin(),roles.end(),[](bool v){return v;}),"All 25 numeric Info roles bind to independently constructed native objects");
    MatrixSetup(B::Panel::Building);B::PlanSet building;
    bool fourth=B::BuildPlans(image,ui,B::Panel::Building,4,true,true,building);
    unsigned buttons=0;for(const auto& t:building.targets)if(t.binding.element==E::BuildingButton){++buttons;fourth=fourth&&Bits(t.geometry.width.value)==0x3C8B4396;}
    Check(fourth&&buttons==12,"Native building button plans use the independent fourth-ratio fallback");
    CargoSetup();const auto fifth=Pointer(cargoButtons+5*4,0);Memory::Write(Pointer(fifth,8)+0x10,0x80000000u);B::PlanSet cargo;
    bool row=B::BuildPlans(image,ui,B::Panel::Cargo,3,true,true,cargo);unsigned matches=0;
    for(const auto& t:cargo.targets)if(t.binding.element==E::CargoButton&&t.binding.index==5){++matches;
        row=row&&Bits(t.geometry.anchors[0].x)==0x3CA3D70A&&Bits(t.geometry.anchors[0].y)==0x80000000u&&t.relatives[0]==grid;
    }
    Check(row&&matches==1,"Native cargo plan feeds original Y bits and second-row index into the independent numeric rule");
    const auto before=cargo;
    Check(!B::BuildPlans({},ui,B::Panel::Cargo,3,true,true,cargo)&&SamePlans(cargo,before)&&
        !B::BuildPlans(image,ui,B::Panel::Count,3,true,true,cargo)&&SamePlans(cargo,before),
        "Invalid native plan inputs leave the whole output including every geometry field unchanged");
    Memory::Write(Pointer(fifth,8)+0x10,3.0f);
    Check(!B::BuildPlans(image,ui,B::Panel::Cargo,3,true,true,cargo)&&SamePlans(cargo,before),
        "Invalid native cargo geometry prevents partial plan publication");
}
void TextureChecks(){
    namespace P=WfeSourceUpgradedLayoutPlan;
    for(const auto kind:{B::Panel::Group,B::Panel::Cargo}){
        if(kind==B::Panel::Group)MatrixSetup(kind,1,1);else CargoSetup(1);
        const auto object=kind==B::Panel::Group?Pointer(Pointer(CellSlot(0),0),0x130):Pointer(cargoCompanions,0);
        // The independent native constructors above establish this vtable.
        Memory::Write(object,image.Address(0x95CDC4));
        B::CompleteSnapshot value;
        Check(DecodeComplete(kind,value)&&B::MatchesComplete(image,value),
            "Real group and cargo texture regions decode with their original intermediate or grid parents");
        B::PlanSet plan;const bool built=B::BuildPlans(image,ui,kind,3,true,true,plan);
        unsigned matches=0;bool geometry=false;for(const auto& t:plan.targets)if(t.binding.object==object){++matches;
            geometry=t.geometry.width.action==P::Scalar::Set&&t.geometry.fontHeight.action==P::Scalar::Keep;
        }
        Check(geometry,"A dynamic native texture receives width geometry without a font replacement request");
        Check(built&&matches==1,"Original texture types reach the native plan bridge exactly once");
        const auto saved=value;Memory::Write(object,image.Address(0x95CE00));
        Check(!DecodeComplete(kind,value)&&value==saved,"A font substituted for an expected native dynamic texture is rejected without partial publication");
        Memory::Write(object,image.Address(0x95CDC4));Memory::Write(object+0x74,console);const auto parentSaved=value;
        Check(!DecodeComplete(kind,value)&&value==parentSaved,"Native texture class validation still rejects a detached intermediate or grid parent");
    }
}
}
void MemberOwnershipRegression(){
    for(unsigned p=0;p<6;++p){const auto kind=static_cast<B::Panel>(p);Setup(kind);B::CompleteSnapshot value;
        if(!B::DecodeComplete(image,ui,kind,value)){Check(false,"Member ownership fixture decodes");continue;}
        Check(B::ContainsTarget(image,ui,kind,{E::InfoRoot,0,info,console,console}),"Native info root is recognized independently of child completeness");
        for(const auto& target:value.base.fixed)
            Check(B::ContainsTarget(image,ui,kind,target),"Each fixed native member resolves independently with exact parent and relative identity");
        if(!value.base.fixed.empty()){auto target=value.base.fixed.front();target.parent=console;
            Check(!B::ContainsTarget(image,ui,kind,target),"A fixed member cannot move its ownership to a foreign parent");}
    }
    Setup(B::Panel::Item);B::CompleteSnapshot item;B::DecodeComplete(image,ui,B::Panel::Item,item);
    const auto title=item.base.fixed[0],description=item.base.fixed[1];Memory::Write(description.object,image.Address(0x95CDC4));
    Check(!B::MatchesComplete(image,item)&&B::ContainsTarget(image,ui,B::Panel::Item,title),
        "Incomplete sibling does not prevent identifying a still-live original restoration target");
    Memory::Write(panel+0x128,uintptr_t{});
    Check(!B::ContainsTarget(image,ui,B::Panel::Item,title),"Removed member cannot be mistaken for a still-owned target");
    for(const auto kind:{B::Panel::Group,B::Panel::Building}){MatrixSetup(kind,2,2);B::CompleteSnapshot value;B::DecodeComplete(image,ui,kind,value);
        const auto member=value.dynamic.back();const auto first=Pointer(CellSlot(0),0),last=Pointer(CellSlot(3),0);
        Memory::Write(CellSlot(0),last);Memory::Write(CellSlot(3),first);
        Check(!B::MatchesComplete(image,value)&&B::ContainsTarget(image,ui,kind,member),"Dynamic member keeps one restoration owner after matrix reordering");
        Memory::Write(first,uintptr_t{});
        Check(B::ContainsTarget(image,ui,kind,member),"Malformed unrelated matrix cell cannot block a live member's identity check");
        Memory::Write(CellSlot(0),uintptr_t{});
        Check(!B::ContainsTarget(image,ui,kind,member),"Matrix removal retires the exact object membership");
    }
    CargoSetup(3,2,2);B::CompleteSnapshot cargo;B::DecodeComplete(image,ui,B::Panel::Cargo,cargo);
    const auto cargoMember=cargo.dynamic.back();const auto first=Pointer(cargoButtons,0),last=Pointer(cargoButtons+8,0);
    const auto firstArt=Pointer(cargoCompanions,0),lastArt=Pointer(cargoCompanions+8,0);
    Memory::Write(cargoButtons,last);Memory::Write(cargoButtons+8,first);Memory::Write(cargoCompanions,lastArt);Memory::Write(cargoCompanions+8,firstArt);
    Check(!B::MatchesComplete(image,cargo)&&B::ContainsTarget(image,ui,B::Panel::Cargo,cargoMember),"Paired cargo reordering preserves individual native ownership");
    Memory::Write(first,uintptr_t{});
    Check(B::ContainsTarget(image,ui,B::Panel::Cargo,cargoMember),"Unrelated malformed cargo button leaves an earlier live member identifiable");
    Memory::Write(cargoButtons,uintptr_t{});
    Check(!B::ContainsTarget(image,ui,B::Panel::Cargo,cargoMember),"Native first-null cargo termination also bounds individual membership");
    CargoSetup(3,2,2);B::DecodeComplete(image,ui,B::Panel::Cargo,cargo);const auto firstPoint=Pointer(cargo.members[0],8);
    Memory::Write(cargo.members[0]+8,uintptr_t{});
    Check(!B::MatchesComplete(image,cargo)&&B::MatchesStructure(image,cargo),"Temporary native cargo point clearing keeps structural membership valid during a write");
    Memory::Write(cargo.members[0],uintptr_t{});
    Check(!B::MatchesStructure(image,cargo),"Ignoring a transient coordinate never ignores native object class or membership corruption");
    Memory::Write(cargo.members[0]+8,firstPoint);
    CargoSetup(3,2,2);B::DecodeComplete(image,ui,B::Panel::Cargo,cargo);
    Memory::Write(grid+0x148,4u);
    Check(!B::ContainsTarget(image,ui,B::Panel::Cargo,cargo.dynamic.front()),"Unpaired native cargo vectors cannot validate individual membership");
}
void RootAndVisibilityChecks(){
    for(unsigned i=0;i<6;++i){const auto kind=B::Panel(i);Setup(kind);B::PlanSet plan;
        Check(!B::PanelVisible(image,ui,kind),"native typed panel defaults to hidden when its shown flag is zero");
        Memory::Write(panel+0x94,1u);Check(B::PanelVisible(image,ui,kind),"all six typed native panels expose their own actual shown state");
        Memory::Write(panel+0x94,2u);Check(!B::PanelVisible(image,ui,kind),"invalid native visibility values never activate a panel");
        Memory::Write(panel+0x94,1u);Memory::Write(panel+0x6C,console);Check(!B::PanelVisible(image,ui,kind),"visible panels with an unrelated parent are rejected");
        Memory::Write(info+0x130+i*4,uintptr_t{});
        Check(B::BuildRootPlan(image,ui,3,true,true,plan)&&plan.targets.empty()&&plan.root.binding.object==info&&
            plan.bindings.base.panel==B::Panel::Count&&B::MatchesComplete(image,plan.bindings),"root-only native plan remains valid without a selected panel");
        Check(B::ContainsTarget(image,ui,B::Panel::Count,plan.root.binding),"root-only ownership independently verifies the current console and information root");
        const auto saved=plan;Memory::Write(info+0x6C,ui);
        Check(!B::BuildRootPlan(image,ui,3,true,true,plan)&&plan.bindings==saved.bindings&&!B::MatchesComplete(image,saved.bindings),"root-only failures preserve output and reject changed root ancestry");
        Check(!B::PanelVisible(image,ui,B::Panel::Count),"root-only sentinel is never interpreted as a visible selection panel");
    }
    const auto mod=LoadLibraryExW(L"../../../plugin/Game.dll",nullptr,DONT_RESOLVE_DLL_REFERENCES);const auto base=reinterpret_cast<uintptr_t>(mod);
    Check(base&&Memory::Matches(base+0xB96EF,{0xC7,0x87,0x94,0,0,0,0,0,0,0})&&
        Memory::Matches(base+0xBA164,{0xC7,0x86,0x94,0,0,0,1,0,0,0}),"read-only original native hide and show instructions set panel offset 94 to zero and one");
    if(mod)FreeLibrary(mod);
}
int main(){
    NativeEvidence();SYSTEM_INFO system{};GetSystemInfo(&system);page=system.dwPageSize;
    auto allocation=VirtualAlloc(nullptr,0xC00000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    if(!allocation){Check(false,"Fixture image allocation");return 1;}
    image={reinterpret_cast<uintptr_t>(allocation),0xC00000};
    const std::array<unsigned,6> counts{15,7,2,1,2,1};
    for(unsigned i=0;i<6;++i){const auto kind=B::Panel(i);Setup(kind);B::Snapshot value;
        Check(Decode(kind,value)&&value.panel==kind&&value.object==panel&&value.info==info&&value.console==console&&
            value.fixed.size()==counts[i]&&B::MatchesFixed(image,value),"Native panel allocations and used child extents ending at guard pages decode");
        const auto original=value;
        Memory::Write(panel,image.Address(0x991900));
        Check(!Decode(kind,value)&&value==original&&!B::MatchesFixed(image,original),"Wrong panel classes reject decoding and saved membership without partial output");
        Memory::Write(panel,image.Address(panels[i].vt));Memory::Write(panel+0x6C,console);
        Check(!Decode(kind,value)&&value==original,"A panel detached from the InfoBar is rejected");
        Memory::Write(panel+0x6C,info);Memory::Write(panel+4,8u);
        Check(!Decode(kind,value)&&value==original,"Invalid panel native tags are rejected");
        auto shortPanel=Object({panels[i].vt,panels[i].size-4},info);Memory::Write(info+0x130+i*4,shortPanel);
        Check(!Decode(kind,value)&&value==original,"Truncated native panel allocation at a guard page is rejected");
        Setup(kind);Decode(kind,value);const auto saved=value;
        const auto target=value.fixed.back();const auto parentOffset=target.element==E::ItemTitle||target.element==E::ItemDescription||
            target.element==E::DestructableTitle||target.element==E::CargoTitle?0x74u:
            kind==B::Panel::Unit?0x74u:0x6Cu;
        const auto vt=Pointer(target.object,0);Memory::Write(target.object,uintptr_t{});
        Check(!Decode(kind,value)&&value==saved,"Missing fixed child class rejects the whole requested panel");
        Memory::Write(target.object,vt);Memory::Write(target.object+parentOffset,console);
        Check(!Decode(kind,value)&&value==saved,"Fixed child moved to another parent is rejected");
    }
    Setup(B::Panel::Unit);B::Snapshot unit;Decode(B::Panel::Unit,unit);
    for(unsigned j=0;j<4;++j){const auto icon=Pointer(panel,0x14C+j*4);const auto art=Pointer(icon,0x124),label=Pointer(icon,0x134);
        const auto found=std::find_if(unit.fixed.begin(),unit.fixed.end(),[&](const B::Target& t){return t.element==E::UnitIconLabel&&t.index==j;});
        Check(found!=unit.fixed.end()&&found->object==label&&found->parent==icon&&found->relative==art,
            "Unit label targets icon field 134 relative to texture field 124");
    }
    auto icon=Pointer(panel,0x14C);Memory::Write(icon+0x6C,info);auto unchanged=unit;
    Check(!Decode(B::Panel::Unit,unit)&&unit==unchanged,"Unit icon owner parent is validated before its children");
    Setup(B::Panel::Unit);Decode(B::Panel::Unit,unit);unchanged=unit;
    Memory::Write(panel+0x150,Pointer(panel,0x14C));
    Check(!Decode(B::Panel::Unit,unit)&&unit==unchanged,"Duplicated unit icon targets are rejected to avoid multiple write owners");
    Setup(B::Panel::Item);B::Snapshot item;Decode(B::Panel::Item,item);
    Check(item.fixed[1].element==E::ItemDescription&&item.fixed[1].relative==Pointer(panel,0x128),
        "Item description refers to the native title while keeping its panel parent");
    const auto baseline=item;Memory::Write(Pointer(panel,0x128)+0x90,0.02f);
    Check(B::MatchesFixed(image,item),"Geometry or font resource changes do not invalidate pointer membership");
    auto replacement=Object({0x95CE00,0xC4},panel,true);Memory::Write(panel+0x128,replacement);
    Check(!B::MatchesFixed(image,item),"Replacing a fixed field invalidates the saved relative target membership");
    for(unsigned bad=0;bad<8;++bad){Setup(B::Panel::Item);item=baseline;
        switch(bad){
        case 0:Memory::Write(ui,uintptr_t{});break;
        case 1:Memory::Write(ui+0xB4,uintptr_t{});break;
        case 2:Memory::Write(ui+0xB8,8u);break;
        case 3:Memory::Write(info+0x6C,ui);break;
        case 4:Memory::Write(console+4,8u);break;
        case 5:Memory::Write(info+0x44,info);break;
        case 6:Memory::Write(image.Address(0x99197C+0x64),uintptr_t{});break;
        case 7:Memory::Write(image.Address(0x95C8A4+0x68),uintptr_t{});break;
        }
        Check(!Decode(B::Panel::Item,item)&&item==baseline,"Corrupt UI root console InfoBar ABI or native class methods leave output unchanged");
    }
    Setup(B::Panel::Item);item=baseline;
    Check(!B::DecodeFixed({},ui,B::Panel::Item,item)&&item==baseline&&
        !B::DecodeFixed({image.base,0x980000},ui,B::Panel::Item,item)&&item==baseline,
        "Missing or truncated game image is rejected");
    for(auto kind:{B::Panel::Count,B::Panel(255)})
        Check(!Decode(kind,item)&&item==baseline,"Invalid panel enum is bounded and leaves output unchanged");
    DWORD old=0;const auto base=info-info%page;VirtualProtect(reinterpret_cast<void*>(base),page,PAGE_READONLY,&old);
    Check(!Decode(B::Panel::Item,item)&&item==baseline,"Read-only InfoBar is not accepted as a future writable target");
    VirtualProtect(reinterpret_cast<void*>(base),page,old,&old);
    bool cycles=true;
    for(unsigned i=0;i<128;++i){const auto kind=B::Panel(i%6);Setup(kind);B::Snapshot value;
        cycles=cycles&&Decode(kind,value)&&B::MatchesFixed(image,value);Memory::Write(info+0x130+(i%6)*4,uintptr_t{});
        cycles=cycles&&!B::MatchesFixed(image,value);
    }
    Check(cycles,"128 independent panel graph replacement cycles reject removed membership");
    for(unsigned i=0;i<6;++i){const auto kind=B::Panel(i);Setup(kind);B::Snapshot value;Decode(kind,value);
        const auto count=value.fixed.size();
        for(size_t j=0;j<count;++j)for(unsigned fault=0;fault<4;++fault){
            Setup(kind);Decode(kind,value);const auto before=value;const auto target=value.fixed[j];
            const auto table=Pointer(target.object,0);
            const bool region=table==image.Address(0x95CE00)||table==image.Address(0x95CDC4);
            DWORD previous=0;const auto address=target.object-target.object%page;
            if(fault==0)Memory::Write(target.object,uintptr_t{});
            if(fault==1)Memory::Write(target.object+4,8u);
            if(fault==2)Memory::Write(target.object+(region?0x74:0x6C),console);
            if(fault==3)VirtualProtect(reinterpret_cast<void*>(address),page,PAGE_READONLY,&previous);
            Check(!Decode(kind,value)&&value==before&&!B::MatchesFixed(image,before),
                "Every fixed target rejects class tag parent and writable-extent corruption without partial output");
            if(fault==3)VirtualProtect(reinterpret_cast<void*>(address),page,previous,&previous);
        }
        for(size_t j=0;j<count;++j){Setup(kind);Decode(kind,value);const auto before=value;const auto target=value.fixed[j];
            const auto table=Pointer(target.object,0);const auto rva=unsigned(table-image.base);
            const bool region=rva==0x95CE00||rva==0x95CDC4;
            unsigned size=rva==0x95CE00||rva==0x95CDC4?0xC4:rva==0x95CABC?0x98:
                rva==0x98F628?0x6A4:rva==0x95C928?0x15C:0x164;
            const auto shortened=Object({rva,size-4},target.parent,region);
            bool replaced=false;
            for(unsigned offset=0x124;offset<0x170;offset+=4){uintptr_t field=0;
                if(Memory::Read(target.parent+offset,field)&&field==target.object){
                    Memory::Write(target.parent+offset,shortened);replaced=true;break;
                }
            }
            Check(replaced&&!Decode(kind,value)&&value==before,
                "Each fixed target's truncated writable extent at a guard page is rejected");
        }
    }
    DynamicChecks();PlanChecks();TextureChecks();MemberOwnershipRegression();RootAndVisibilityChecks();Free();VirtualFree(allocation,0,MEM_RELEASE);
    std::cout<<passes<<" PASS, "<<failures<<" FAIL\n";return failures?1:0;
}

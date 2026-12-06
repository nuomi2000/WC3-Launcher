// Only first-party numeric code executes. The fixture contains read-only ROM
// vectors copied from the original WFE PE and verified by extract-evidence.py.
#include "../../dllloader/dllloader/AssistSourceUpgradedLayoutPlan.h"
#include "../../dllloader/dllloader/third_party/nlohmann/json.hpp"
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <limits>
#include <vector>
using namespace WfeSourceUpgradedLayoutPlan;
namespace {
unsigned passes=0,failures=0;
void Check(bool value,const char* name){std::cout<<(value?"PASS ":"FAIL ")<<name<<'\n';value?++passes:++failures;}
float Float(uint32_t bits){float value=0;std::memcpy(&value,&bits,4);return value;}
uint32_t Bits(float value){uint32_t bits=0;std::memcpy(&bits,&value,4);return bits;}
nlohmann::json fixture,resourceFixture;
float Original(const char* name,int aspect){const auto& table=fixture.at("tables").at(name);if((aspect<1||aspect>4)&&table.contains("fallback_word"))return Float(table.at("fallback_word").get<uint32_t>());const auto index=aspect>=1&&aspect<=4?unsigned(aspect-1):0u;return Float(table.at("words").at(index).get<uint32_t>());}
Plan Make(Element element,int ratio=0,bool upgraded=true,bool visible=true,unsigned index=0,unsigned count=0){
    Plan plan;if(!Build({element,ratio,upgraded,visible,index,count},plan))throw std::runtime_error("Unexpected invalid request");return plan;
}
bool Set(const Dimension& d,float v){return d.action==Scalar::Set&&Bits(d.value)==Bits(v);}
bool Point(const Plan& p,unsigned index,Points mode,unsigned point,Relative relative,unsigned relativePoint,float x,float y,bool absolute=false){
    if(index>=p.anchorCount)return false;const auto& a=p.anchors[index];return p.points==mode&&a.point==point&&a.relative==relative&&a.relativePoint==relativePoint&&Bits(a.x)==Bits(x)&&Bits(a.y)==Bits(y)&&a.absolute==absolute;
}
bool Empty(const Plan& p){return p.points==Points::Keep&&!p.anchorCount&&p.width.action==Scalar::Keep&&p.height.action==Scalar::Keep&&p.coverWidth.action==Scalar::Keep&&p.modelXScale.action==Scalar::Keep;}
bool Same(const Plan& a,const Plan& b){
    if(a.points!=b.points||a.anchorCount!=b.anchorCount||a.visibility!=b.visibility)return false;
    for(const auto pair:{std::make_pair(a.width,b.width),std::make_pair(a.height,b.height),std::make_pair(a.coverWidth,b.coverWidth),std::make_pair(a.modelXScale,b.modelXScale)})
        if(pair.first.action!=pair.second.action||Bits(pair.first.value)!=Bits(pair.second.value))return false;
    for(unsigned i=0;i<a.anchorCount;++i){const auto& x=a.anchors[i];const auto& y=b.anchors[i];
        if(x.point!=y.point||x.relative!=y.relative||x.relativePoint!=y.relativePoint||Bits(x.x)!=Bits(y.x)||Bits(x.y)!=Bits(y.y)||x.absolute!=y.absolute)return false;}
    return true;
}
// First-party consumer checks plan semantics across standard/upgraded/hidden
// transitions. This is not a native layout/ABI/gameplay test.
struct Layout {std::array<Anchor,9> anchors{};std::array<bool,9> present{};float width=.333f,scale=1,cover=.017f;bool visible=true;};
Layout Baseline(){Layout value;value.anchors[0]={0,Relative::Console,4,.123f,.234f};value.present[0]=true;
    value.anchors[6]={6,Relative::Console,6,.345f,.456f};value.present[6]=true;return value;}
void Apply(const Plan& p,const Layout& original,Layout& current){
    if(p.points==Points::Restore||p.points==Points::RestoreMerge){current.anchors=original.anchors;current.present=original.present;}
    else if(p.points==Points::Replace)current.present={};
    for(unsigned i=0;i<p.anchorCount;++i){const auto& a=p.anchors[i];current.anchors[a.point]=a;current.present[a.point]=true;}
    for(const auto entry:{std::make_pair(p.width,std::make_pair(&current.width,original.width)),std::make_pair(p.modelXScale,std::make_pair(&current.scale,original.scale)),std::make_pair(p.coverWidth,std::make_pair(&current.cover,original.cover))}){
        if(entry.first.action==Scalar::Set)*entry.second.first=entry.first.value;
        if(entry.first.action==Scalar::Restore)*entry.second.first=entry.second.second;
    }
    if(p.visibility!=Visibility::Keep)current.visible=p.visibility==Visibility::Show;
}
void OriginalTables(){
    for(int ratio:{1,2,3,4,0,5,-1,std::numeric_limits<int>::min(),std::numeric_limits<int>::max()}){
        auto p=Make(Element::Minimap,ratio);
        Check(p.visibility==Visibility::Show&&p.anchorCount==2&&Point(p,0,Points::Merge,6,Relative::GameUi,6,Original("minimapLeft",ratio),.006875f)&&Point(p,1,Points::Merge,2,Relative::GameUi,6,Original("minimapRight",ratio),.145f),"Original minimap corners / resolved ratio fallback");
        p=Make(Element::PeonBar,ratio);
        Check(Set(p.width,Original("buttonWidth",ratio))&&Point(p,0,Points::Merge,6,Relative::GameUi,6,Original("peonX",ratio),.1725f),"Original worker dimensions and anchor");
        p=Make(Element::Portrait,ratio);
        Check(Set(p.width,Original("portraitWidth",ratio))&&Point(p,0,Points::Merge,6,Relative::PortraitParent,6,Original("portraitX",ratio),.030625f),"Original portrait parent and size");
        p=Make(Element::TimeOfDay,ratio);
        Check(Set(p.modelXScale,Original("clockScale",ratio))&&Point(p,0,Points::Replace,4,Relative::GameUi,0,Original("clockX",ratio),0,true),"Original time indicator scale and absolute anchor");
        p=Make(Element::AbilityBar,ratio);
        Check(Set(p.width,Original("commandWidth",ratio))&&Point(p,0,Points::Merge,8,Relative::GameUi,8,Original("commandX",ratio),.003f),"Original command container size and anchor");
        p=Make(Element::AbilityButton,ratio,true,true,11,12);
        Check(Set(p.width,Original("buttonWidth",ratio))&&Set(p.coverWidth,Original("coverWidth",ratio))&&p.points==Points::Keep,"Original command button and cover dimensions");
        Check(Set(p.modelXScale,Original("commandModelScale",ratio)),"Original command model helper returns scale separately from button width");
        p=Make(Element::ItemTexture,ratio);
        Check(Point(p,0,Points::Replace,4,Relative::GameUi,4,Original("itemTextureX",ratio),-.175f),"Original inventory texture center");
        for(unsigned index=0;index<6;++index){
            p=Make(Element::ItemButton,ratio,true,true,index,6);
            const float x=float(index%2)*Original("itemColumn",ratio)+Original("itemX",ratio);
            const float y=float(3)*.039f-.32f-float(index/2)*.039f;
            Check(Set(p.width,Original("itemWidth",ratio))&&Set(p.coverWidth,Original("coverWidth",ratio))&&Point(p,0,Points::Replace,4,Relative::GameUi,4,x,y),"Original six-slot inventory grid keeps row spacing");
        }
        constexpr float ys[]={-.456f,-.478f,-.499f,-.522f,-.549f};
        for(unsigned index=0;index<5;++index){
            p=Make(Element::MinimapButton,ratio,true,true,index);
            Check(Set(p.width,Original("minimapButtonWidth",ratio))&&Point(p,0,Points::Merge,0,Relative::GameUi,0,Original("minimapButtonX",ratio),ys[index]),"Original five minimap buttons use ratio-specific widths");
        }
        for(unsigned index=0;index<4;++index){p=Make(Element::UpperMenuButton,ratio,true,true,index);
            Check(Set(p.width,Original("menuWidth",ratio))&&(index?p.points==Points::Keep:Point(p,0,Points::Merge,0,Relative::GameUi,0,Original("menuX",ratio),0)),"Original menu children keep independent anchors");}
        p=Make(Element::BlackBar,ratio);
        Check(p.anchorCount==2&&Point(p,0,Points::Merge,3,Relative::Dialog,6,Original("blackLeft",ratio),.2f)&&Point(p,1,Points::Merge,5,Relative::Dialog,8,Original("blackRight",ratio),.2f),"Original black bar references dialog body");
        p=Make(Element::ConsoleLeft,ratio);
        Check(Point(p,0,Points::Merge,7,Relative::Console,7,Original("consoleX",ratio),.18f),"Original console left background anchor");
        p=Make(Element::ConsoleRight,ratio);
        Check(Point(p,0,Points::Merge,7,Relative::ConsoleLeft,1,-.098125f-Original("consoleX",ratio),.0005f),"Original console right background uses SUBSS and table-specific fallback");
    }
}
void StandardAndHidden(){
    for(const auto element:{Element::Minimap,Element::PeonBar,Element::TimeOfDay}){
        const auto hidden=Make(element,3,true,false);Check(Empty(hidden)&&hidden.visibility==Visibility::Hide,"Native hidden frame does not resize or relocate children");
        Check(Make(element,3,false,true).points==Points::Restore,"Standard visible frame restores original anchors");
    }
    auto p=Make(Element::PeonBar,0,false);Check(Set(p.width,.038f),"Standard worker returns to original fixed button width");
    p=Make(Element::TimeOfDay,0,false);Check(Set(p.modelXScale,1),"Standard time indicator returns to unit X scale");
    p=Make(Element::AbilityBar,4,false,false);Check(Set(p.width,.1745f)&&Point(p,0,Points::Merge,8,Relative::GameUi,8,2,.002f),"Hidden standard commands use offscreen anchor, not native Hide");
    p=Make(Element::AbilityButton,4,false,false,0,12);Check(Set(p.width,.038f)&&Set(p.modelXScale,1)&&Set(p.coverWidth,.015625f),"Standard command dimensions ignore container visibility");
    p=Make(Element::Portrait,4,false,true);Check(p.width.action==Scalar::Restore&&p.points==Points::Restore,"Standard portrait restores its own captured width");
    p=Make(Element::Portrait,4,true,false);Check(p.width.action==Scalar::Set&&Point(p,0,Points::Merge,6,Relative::Console,6,1,1),"Hidden upgraded portrait overrides visible position");
    for(unsigned index=0;index<5;++index){
        p=Make(Element::MinimapButton,4,false,true,index);Check(p.width.action==Scalar::Restore&&p.points==Points::Restore,"Standard minimap button preserves per-object original width");
        p=Make(Element::MinimapButton,4,true,false,index);Check(p.width.action==Scalar::Set&&p.anchors[0].x==2,"Hidden upgraded minimap buttons keep compact dimensions");
    }
    p=Make(Element::ItemTexture,4,false,true);Check(p.points==Points::Restore,"Standard visible item texture restores its original anchors");
    p=Make(Element::ItemButton,4,false,true,0,6);Check(p.width.action==Scalar::Restore&&p.points==Points::Restore&&Set(p.coverWidth,.015625f),"Standard item restores width and anchors but uses native cover width");
    for(bool upgraded:{false,true})for(unsigned count:{1u,2u,3u,6u,7u,32u})for(unsigned index=0;index<count;++index){
        p=Make(Element::ItemButton,4,upgraded,false,index,count);
        const float row=float(count/2)*.039f-.32f-float(index/2)*.039f;
        Check(Point(p,0,Points::Replace,4,Relative::GameUi,4,2,row),"Hidden inventory uses current list row, including odd counts");
    }
    p=Make(Element::UpperMenuButton,4,true,false);Check(Empty(p)&&p.visibility==Visibility::Keep,"Hidden parent menu leaves child layout untouched");
    for(auto element:{Element::BlackBar,Element::ConsoleLeft,Element::ConsoleRight})Check(Make(element,4,false).points==Points::Restore,"Standard background restores captured anchors");
}
void HeroTables(){
    for(const int ratio:{-1,0,1,2,3,4,99}){
        const auto p=Make(Element::HeroButton,ratio,true,true,6,7);
        Check(Set(p.width,Original("buttonWidth",ratio))&&Set(p.modelXScale,Original("commandModelScale",ratio))&&
            Set(p.coverWidth,Original("coverWidth",ratio))&&p.points==Points::Keep&&p.visibility==Visibility::Keep,
            "Original hero PE vector loads independently match icon model and cover dimensions");
        const auto hp=Make(Element::HeroStatusBar,ratio,true,true,13,14);
        Check(Set(hp.width,Original("buttonWidth",ratio))&&hp.modelXScale.action==Scalar::Keep&&hp.coverWidth.action==Scalar::Keep,
            "Original hero health and mana bars change width without touching models covers or anchors");
        for(const auto e:{Element::HeroButton,Element::HeroStatusBar}){
            const auto hidden=Make(e,ratio,true,false,0,7),standard=Make(e,ratio,false,true,0,7);
            Check(Empty(hidden)&&hidden.visibility==Visibility::Keep,"Hidden hero geometry leaves native indicator policy in control");
            Check(Set(standard.width,Float(0x3D1BA5E3))&&standard.points==Points::Keep,"Standard hero geometry uses original fixed widths");
        }
    }
}
void ResourceTables(){
    Check(resourceFixture.at("format")==1&&resourceFixture.at("binary_sha256")=="10b917cd7278b4758f792b4188212954db49ef1f5c03e9c03c267b6bd3ca4f3c"&&
        resourceFixture.at("executed_original_code")==false&&resourceFixture.at("tables").size()==8&&resourceFixture.at("constants").size()==4,
        "Resource oracle identifies eight original PE loads and four immediate MOV constants");
    const auto vector=[&](const std::string& name,int ratio){const auto index=ratio>=1&&ratio<=4?ratio-1:0;
        return Float(resourceFixture.at("tables").at(name).at("words").at(index).get<uint32_t>());};
    const auto constant=[&](const char* name){return Float(resourceFixture.at("constants").at(name).at("word").get<uint32_t>());};
    for(const int ratio:{-1,0,1,2,3,4,99}){
        for(unsigned i=0;i<7;++i){const auto p=Make(Element::ResourceRegion,ratio,true,true,i,7);const auto point=i<3?0u:2u;
            Check(p.anchorCount==1&&Point(p,0,Points::Merge,point,Relative::ResourceBar,point,vector("region"+std::to_string(i)+"X",ratio),constant("regionY"))&&
                (i<3?Set(p.width,vector("iconWidth",ratio)):p.width.action==Scalar::Keep)&&p.visibility==Visibility::Keep,
                "Resource native list index uses independently extracted anchors and only first three widths");
            const auto standard=Make(Element::ResourceRegion,ratio,false,true,i,7);
            Check(standard.points==Points::Restore&&!standard.anchorCount&&standard.width.action==(i<3?Scalar::Restore:Scalar::Keep),
                "Standard resource list restores saved anchors and icon widths");
            const auto hidden=Make(Element::ResourceRegion,ratio,true,false,i,7);
            Check(Empty(hidden)&&hidden.visibility==Visibility::Keep,"Hidden resource list keeps geometry with native parent visibility");
        }
        for(unsigned i=0;i<2;++i){
            for(bool upgraded:{false,true}){const auto p=Make(Element::ResourceExtraFont,ratio,upgraded,true,i,2);
                Check(p.anchorCount==1&&Point(p,0,Points::Merge,1,Relative::GameUi,1,constant(i?"extra1X":"extra0X"),constant("extraY"))&&p.width.action==Scalar::Keep,
                    "Direct resource fonts keep original point one in both standard and upgraded modes");}
            Check(Empty(Make(Element::ResourceExtraFont,ratio,true,false,i,2)),"Hidden direct resource fonts keep native geometry");
        }
    }
}
void TransitionsAndBounds(){
    auto original=Baseline(),current=original;
    Apply(Make(Element::Portrait,3,true,true),original,current);
    current.present[2]=true;current.anchors[0].x=.9f;
    Apply(Make(Element::Portrait,3,false,false),original,current);
    Check(Make(Element::Portrait,3,false,false).points==Points::RestoreMerge&&!current.present[2]&&current.present[0]&&current.anchors[0].relative==Relative::Console&&current.anchors[0].x==original.anchors[0].x&&current.anchors[6].relative==Relative::Console&&current.anchors[6].x==1&&current.width==original.width,"Disabling upgrade while hiding portrait restores unrelated original anchors");
    bool cycles=true;
    for(unsigned loop=0;loop<128;++loop){
        current=original;Apply(Make(Element::Minimap,3,true),original,current);
        cycles&=current.present[0]&&current.present[2]&&current.present[6];
        Apply(Make(Element::Minimap,3,false),original,current);cycles&=current.present==original.present&&!current.present[2]&&current.anchors[6].x==original.anchors[6].x;
        current=original;Apply(Make(Element::TimeOfDay,4,true),original,current);cycles&=!current.present[0]&&!current.present[6]&&current.present[4];
        Apply(Make(Element::TimeOfDay,4,false),original,current);cycles&=current.present==original.present&&current.scale==1;
        current=original;Apply(Make(Element::ItemButton,3,true,true,5,6),original,current);Apply(Make(Element::ItemButton,3,false,true,5,6),original,current);cycles&=current.present==original.present&&current.width==original.width;
    }
    Check(cycles,"128 pure-plan upgrade / restore cycles preserve baselines");
    Plan sentinel=Make(Element::BlackBar,4),output=sentinel;
    for(const auto request:{Request{Element::ResourceRegion,0,true,true,0,0},Request{Element::ResourceRegion,0,true,true,0,8},
        Request{Element::ResourceRegion,0,true,true,7,7},Request{Element::ResourceRegion,0,true,true,2,2},Request{Element::ResourceExtraFont,0,true,true,2,2}})
        Check(!Build(request,output)&&Same(output,sentinel),"Invalid resource prefix or direct font index leaves output unchanged");
    for(const auto request:{Request{Element::Count},Request{Element(255)},Request{Element::MinimapButton,0,true,true,5},Request{Element::UpperMenuButton,0,true,true,4},Request{Element::AbilityButton,0,true,true,0,0},Request{Element::AbilityButton,0,true,true,96,97},Request{Element::AbilityButton,0,true,true,12,12},Request{Element::ItemButton,0,true,true,0,33},Request{Element::ItemButton,0,true,true,6,6},Request{Element::HeroButton,0,true,true,0,0},Request{Element::HeroButton,0,true,true,0,257},Request{Element::HeroButton,0,true,true,7,7},Request{Element::HeroStatusBar,0,true,true,0,513},Request{Element::HeroStatusBar,0,true,true,14,14}}){
        Check(!Build(request,output)&&Same(output,sentinel),"Invalid element or list bounds do not partially modify output");
    }
    bool invariant=true;
    for(unsigned e=0;e<unsigned(Element::Count);++e)for(int ratio=-8;ratio<=12;++ratio)for(bool upgraded:{false,true})for(bool visible:{false,true}){
        const auto p=Make(Element(e),ratio,upgraded,visible,0,6);
        invariant&=p.anchorCount<=2;
        for(unsigned i=0;i<p.anchorCount;++i){const auto& a=p.anchors[i];invariant&=a.point<9&&a.relativePoint<9&&std::isfinite(a.x)&&std::isfinite(a.y);}
        for(const auto d:{p.width,p.modelXScale,p.coverWidth})if(d.action==Scalar::Set)invariant&=d.value>0&&d.value<2&&std::isfinite(d.value);
        invariant&=(p.points!=Points::Keep&&p.points!=Points::Restore)||!p.anchorCount;
    }
    Check(invariant,"All element / ratio / visibility combinations produce bounded finite plans");
}
}
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::runtime_error("Pass the independent original vector fixture path");
        std::ifstream file(argv[1]);if(!file)throw std::runtime_error("Missing original vector fixture");file>>fixture;
        std::ifstream resourceFile(std::filesystem::path(argv[1]).parent_path()/"AssistUpgradedResourceVectors.json");
        if(!resourceFile)throw std::runtime_error("Missing original resource vector fixture");resourceFile>>resourceFixture;
        Check(fixture.at("format")==1&&fixture.at("binary_sha256")=="10b917cd7278b4758f792b4188212954db49ef1f5c03e9c03c267b6bd3ca4f3c"&&fixture.at("executed_original_code")==false&&fixture.at("tables").size()==23,"Oracle identifies unchanged original WFE and read-only extraction");
        OriginalTables();StandardAndHidden();HeroTables();ResourceTables();TransitionsAndBounds();
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';++failures;}
    std::cout<<passes<<" PASS, "<<failures<<" FAIL\n";return failures?1:0;
}

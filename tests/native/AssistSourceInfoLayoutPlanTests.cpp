#include "../../dllloader/dllloader/AssistSourceInfoLayoutPlan.h"
#include "../../dllloader/dllloader/third_party/nlohmann/json.hpp"
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
using namespace WfeSourceInfoLayoutPlan;
using Scalar=WfeSourceUpgradedLayoutPlan::Scalar;
namespace {
unsigned passes=0,failures=0;nlohmann::json fixture;
void Check(bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';ok?++passes:++failures;}
float Float(uint32_t bits){float value=0;std::memcpy(&value,&bits,4);return value;}
uint32_t Bits(float value){uint32_t bits=0;std::memcpy(&bits,&value,4);return bits;}
float Vector(const char* name,int ratio){const auto& table=fixture.at("tables").at(name);const auto& words=table.at("words");
    if(ratio>=1&&size_t(ratio)<=words.size())return Float(words.at(ratio-1).get<uint32_t>());
    return Float(table.contains("fallback")?table.at("fallback").at("word").get<uint32_t>():words.at(0).get<uint32_t>());}
float Constant(const char* name){return Float(fixture.at("constants").at(name).at("word").get<uint32_t>());}
Plan Make(Element element,int ratio,bool upgraded,unsigned index=0,unsigned count=0){Plan p;
    if(!Build({element,ratio,upgraded,index,count},p))throw std::runtime_error("Unexpected invalid info request");return p;}
bool Set(const Dimension& d,float expected){return d.action==Scalar::Set&&Bits(d.value)==Bits(expected);}
bool AnchorAt(const Plan& p,unsigned index,unsigned point,Relative relative,unsigned relativePoint,float x,float y){
    if(index>=p.anchorCount)return false;const auto& a=p.anchors[index];return a.point==point&&a.relative==relative&&a.relativePoint==relativePoint&&Bits(a.x)==Bits(x)&&Bits(a.y)==Bits(y);}
bool Point(const Plan& p,Points mode,unsigned point,Relative relative,unsigned relativePoint,float x,float y){
    const auto& a=p.anchors[0];return p.points==mode&&p.anchorCount==1&&a.point==point&&a.relative==relative&&a.relativePoint==relativePoint&&
        Bits(a.x)==Bits(x)&&Bits(a.y)==Bits(y);}
bool Same(const Plan& a,const Plan& b){
    bool same=a.points==b.points&&a.anchorCount==b.anchorCount&&a.width.action==b.width.action&&Bits(a.width.value)==Bits(b.width.value)&&
        a.height.action==b.height.action&&Bits(a.height.value)==Bits(b.height.value)&&a.fontHeight.action==b.fontHeight.action&&
        Bits(a.fontHeight.value)==Bits(b.fontHeight.value)&&a.defaultFont==b.defaultFont&&a.fontArgument==b.fontArgument;
    for(unsigned i=0;i<a.anchors.size();++i){const auto& x=a.anchors[i];const auto& y=b.anchors[i];
        same&=x.point==y.point&&x.relative==y.relative&&x.relativePoint==y.relativePoint&&Bits(x.x)==Bits(y.x)&&Bits(x.y)==Bits(y.y);}
    return same;
}
void OriginalRules(){
    for(const int ratio:{(std::numeric_limits<int>::min)(),-1,0,1,2,3,4,99,(std::numeric_limits<int>::max)()})for(bool u:{false,true}){
        const auto title=Make(Element::ItemTitle,ratio,u);
        Check(Set(title.fontHeight,u?Vector("itemTitleFont",ratio):Constant("itemStandardTitleFont"))&&title.defaultFont&&title.fontArgument==1&&
            title.width.action==Scalar::Keep&&(u?Point(title,Points::Replace,1,Relative::Parent,1,Constant("itemTitleX"),0):title.points==Points::Restore&&!title.anchorCount),
            "Original item title uses replace or restore anchors and independent native font-size words");
        const auto description=Make(Element::ItemDescription,ratio,u);
        Check(Set(description.fontHeight,u?Vector("itemDescriptionFont",ratio):Constant("itemStandardDescriptionFont"))&&
            Set(description.width,u?Vector("itemDescriptionWidth",ratio):Constant("itemStandardDescriptionWidth"))&&description.defaultFont&&description.fontArgument==1&&
            (u?Point(description,Points::Replace,1,Relative::ItemTitle,1,0,Constant("itemDescriptionY")):description.points==Points::Restore&&!description.anchorCount),
            "Original item description preserves its separate title-relative anchor font size and fixed standard width");
        const auto destructable=Make(Element::DestructableTitle,ratio,u);
        Check(destructable.fontHeight.action==Scalar::Keep&&destructable.width.action==Scalar::Keep&&!destructable.defaultFont&&
            (u?Point(destructable,Points::Replace,1,Relative::Parent,1,Constant("itemTitleX"),0):destructable.points==Points::Restore&&!destructable.anchorCount),
            "Additional destructable title is independently replaced or restored without changing fonts");
        const auto grid=Make(Element::GroupGrid,ratio,u);
        Check(Set(grid.width,u?Vector("groupGridWidth",ratio):Constant("groupStandardGridWidth"))&&
            Point(grid,Points::Merge,7,Relative::Parent,7,u?Vector("groupGridX",ratio):Constant("groupStandardGridX"),0)&&grid.fontHeight.action==Scalar::Keep,
            "Original group grid merges point seven and uses independent ratio or standard width");
        const auto primary=Make(Element::GroupPrimaryChild,ratio,u,11,12),detail=Make(Element::GroupDetailChild,ratio,u,11,12);
        Check(Set(primary.width,u?Vector("groupPrimaryChildWidth",ratio):Constant("groupStandardPrimaryChildWidth"))&&
            primary.points==Points::Keep&&!primary.anchorCount&&primary.fontHeight.action==Scalar::Keep,
            "Original group primary child widths have their own native ratio and standard values");
        Check(Set(detail.width,u?Vector("groupDetailChildWidth",ratio):Constant("groupStandardDetailChildWidth"))&&
            detail.points==Points::Keep&&!detail.anchorCount&&detail.fontHeight.action==Scalar::Keep,
            "Original group detail children share their independent native width table");
    }
}
void PanelRules(){
    for(const int ratio:{(std::numeric_limits<int>::min)(),-1,0,1,2,3,4,99,(std::numeric_limits<int>::max)()})for(bool u:{false,true}){
        Check(Point(Make(Element::BuildingTitle,ratio,u),Points::Merge,1,Relative::Parent,1,u?Vector("buildingTitleX",ratio):0,0),
            "Original building title merges a ratio offset or standard zero without clearing other points");
        Check(Point(Make(Element::BuildingDetail130,ratio,u),Points::Merge,1,Relative::Parent,7,u?Vector("buildingDetail130X",ratio):0,Constant("detailGridY")),
            "Original building 130 child keeps its distinct parent point seven and constant vertical offset");
        const auto stretch=Make(Element::BuildingDetail138,ratio,u);
        Check(stretch.points==Points::Merge&&stretch.anchorCount==2&&AnchorAt(stretch,0,6,Relative::Parent,6,0,0)&&
            AnchorAt(stretch,1,8,Relative::Parent,8,u?Vector("buildingDetail138RightX",ratio):0,0),
            "Original building 138 child merges both independent left and right anchors");
        const auto progress=Make(Element::BuildingDetail134,ratio,u);
        Check(Set(progress.width,u?Vector("buildingProgressWidth",ratio):Constant("buildingProgressStandardWidth"))&&
            Point(progress,Points::Merge,0,Relative::Parent,0,Constant(u?"buildingProgressUpX":"buildingProgressStandardX"),Constant("buildingProgressY")),
            "Original building progress width and point-zero offsets use their separate standard values");
        for(bool first:{false,true}){const auto icon=Make(first?Element::BuildingDetail144:Element::BuildingDetail13C,ratio,u);
            Check(Set(icon.width,u?Vector("buildingIconWidth",ratio):Constant("buildingIconStandardWidth"))&&
                Point(icon,Points::Merge,0,Relative::Parent,6,u?Vector("buildingIconX",ratio):Constant(first?"buildingIcon144StandardX":"buildingIcon13CStandardX"),
                    Constant(first?"buildingIcon144Y":"buildingIcon13CY")),
                "Original building icon children preserve different standard X and vertical offsets");}
        const auto grid=Make(Element::BuildingGrid,ratio,u),button=Make(Element::BuildingButton,ratio,u,95,96);
        Check(Set(grid.width,u?Vector("buildingGridWidth",ratio):Constant("buildingGridStandardWidth"))&&
            Point(grid,Points::Merge,0,Relative::Parent,6,u?Vector("buildingIconX",ratio):Constant("buildingIcon144StandardX"),Constant("buildingIcon144Y")),
            "Original building grid uses its own width with the lower icon anchor");
        Check(Set(button.width,u?Vector("buildingButtonWidth",ratio):Constant("buildingButtonStandardWidth"))&&!button.anchorCount&&button.points==Points::Keep,
            "Original building button three-entry vector has a distinct fourth-ratio and invalid-ratio fallback");
        Check(Point(Make(Element::CargoTitle,ratio,u),Points::Merge,1,Relative::Parent,1,u?Vector("cargoTitleX",ratio):0,0),
            "Original cargo title retains its own ratio-dependent offset");
        Check(Point(Make(Element::CargoGrid,ratio,u),Points::Merge,4,Relative::Parent,4,u?Vector("cargoGridX",ratio):0,Constant("detailGridY")),
            "Original cargo grid merges the center anchor and fixed vertical offset");
        for(auto role:{Element::CargoCompanion,Element::CargoPrimaryChild,Element::CargoDetailChild}){
            const auto p=Make(role,ratio,u,31,32);const bool companion=role==Element::CargoCompanion;
            Check(Set(p.width,u?Vector(companion?"cargoButtonWidth":"cargoDetailWidth",ratio):
                Constant(companion?"cargoStandardButtonWidth":role==Element::CargoPrimaryChild?"cargoStandardPrimaryWidth":"cargoStandardDetailWidth"))&&
                p.points==Points::Keep&&!p.anchorCount,
                "Original cargo companion and child widths retain independent standard values");
        }
        for(bool visible:{false,true}){Plan root;Build({Element::InfoRoot,ratio,u,0,0,0,0,0,visible},root);
            Check(visible&&!u?root.points==Points::Restore&&!root.anchorCount:
                Point(root,Points::Replace,6,Relative::Console,6,visible?Vector("infoRootX",ratio):Constant("infoRootHiddenX"),0),
                "Original Info root restores standard layout or replaces its console-relative visible or hidden anchor");}
        const auto title=Make(Element::UnitTitle,ratio,u);
        Check(u?Point(title,Points::Merge,1,Relative::Parent,1,Vector("unitTitleX",ratio),0):title.points==Points::Restore&&!title.anchorCount,
            "Original unit title merges upgraded offset and restores the full standard point set");
        for(unsigned i=0;i<2;++i){const auto bar=Make(Element::UnitBar,ratio,u,i);
            Check((u?Set(bar.width,Vector("unitBarWidth",ratio)):bar.width.action==Scalar::Restore)&&!bar.anchorCount,
                "Both original unit bars use upgraded widths or restore captured widths");}
        for(unsigned i=0;i<8;++i){const auto art=Make(Element::UnitIconArt,ratio,u,i);
            bool ok=u?Set(art.width,Vector("unitIconWidth",ratio)):art.width.action==Scalar::Restore;
            ok&=i==6?(u?Set(art.height,Constant("unitSpecialIconHeight")):art.height.action==Scalar::Restore):art.height.action==Scalar::Keep;
            if(i==1||i==3||i==4||i==6||i==7)ok&=u?Point(art,Points::Merge,i<=4?0:3,Relative::Parent,i<=4?0:3,Vector("unitIconX",ratio),0):art.points==Points::Restore&&!art.anchorCount;
            else ok&=art.points==Points::Keep&&!art.anchorCount;
            Check(ok,"Original unit icon roles retain distinct restore merge label and special-height behavior");
        }
        for(unsigned i=0;i<4;++i){const auto label=Make(Element::UnitIconLabel,ratio,u,i);
            Check(label.width.action==Scalar::Keep&&label.height.action==Scalar::Keep&&
                Point(label,Points::Merge,4,Relative::UnitIconArt,8,u?Vector("unitLabelX",ratio):Constant("unitLabelStandardX"),Constant("unitLabelY")),
                "Original unit label is a separate point-four target relative to the art point eight");}
    }
}
void CargoCoordinates(){
    for(const auto& v:fixture.at("cargo_positions")){
        Request r{Element::CargoButton,v.at("ratio").get<int>(),v.at("upgraded").get<bool>(),v.at("index").get<unsigned>(),32,
            v.at("columns").get<unsigned>(),v.at("mode").get<unsigned>(),Float(v.at("y_word").get<uint32_t>())};Plan p;
        Check(Build(r,p)&&Point(p,Points::Merge,0,Relative::Parent,0,Float(v.at("x_word").get<uint32_t>()),r.currentY)&&
            Set(p.width,r.upgraded?Vector("cargoButtonWidth",r.aspectId):Constant("cargoStandardButtonWidth")),
            "Original cargo MULSS ADDSS coordinates preserve rows non-five layouts fallback ratios and signed native Y");
    }
}
void UnitAnchorDirection(){
    for(const auto& call:fixture.at("unit_label_calls")){
        const auto i=call.at("index").get<unsigned>();const auto art=Make(Element::UnitIconArt,1,true,i);
        Check(call.at("target_field")=="0x134"&&call.at("relative_field")=="0x124"&&
            art.anchorCount==((i==1||i==3)?1u:0u)&&
            (!art.anchorCount||art.anchors[0].point==0),
            "Original ECX target is the label at 134 relative to art at 124 so art never receives the label point four");
    }
}
void Bounds(){
    const auto sentinel=Make(Element::ItemDescription,3,true);auto output=sentinel;
    for(const auto request:{Request{Element::Count},Request{Element(255)},Request{Element::GroupPrimaryChild,0,true,0,0},
        Request{Element::GroupPrimaryChild,0,true,0,257},Request{Element::GroupPrimaryChild,0,true,12,12},
        Request{Element::GroupDetailChild,0,true,0,0},Request{Element::GroupDetailChild,0,true,0,257},
        Request{Element::GroupDetailChild,0,true,12,12},Request{Element::GroupDetailChild,0,true,(std::numeric_limits<unsigned>::max)(),1}})
        Check(!Build(request,output)&&Same(output,sentinel),"Invalid info kind or group bounds leaves every output component unchanged");
    bool valid=true;
    for(unsigned e=0;e<unsigned(Element::Count);++e)for(int ratio=-12;ratio<=20;++ratio)for(bool upgraded:{false,true}){
        Plan p;if(!Build({Element(e),ratio,upgraded,0,1,5,2,.003f,false},p)){valid=false;continue;}
        valid&=p.anchorCount<=p.anchors.size()&&(p.points!=Points::Keep&&p.points!=Points::Restore||!p.anchorCount)&&
            p.defaultFont==(p.fontHeight.action==Scalar::Set)&&(!p.defaultFont||p.fontArgument==1);
        for(unsigned i=0;i<p.anchorCount;++i){const auto& a=p.anchors[i];valid&=a.point<=8&&a.relativePoint<=8&&a.relative<=Relative::UnitIconArt&&std::isfinite(a.x)&&std::isfinite(a.y);}
        for(const auto d:{p.width,p.height,p.fontHeight})if(d.action==Scalar::Set)valid&=std::isfinite(d.value)&&d.value>0&&d.value<2;
    }
    Check(valid,"Every info kind ratio fallback and mode produces bounded finite plans with explicit font policy");
    const auto item=Make(Element::ItemTitle,1,true),group=Make(Element::GroupGrid,1,true),standard=Make(Element::ItemTitle,1,false);
    Check(item.points==Points::Replace&&group.points==Points::Merge&&standard.points==Points::Restore,
        "Item clear-all and group merge semantics remain distinct from standard restoration");
    for(auto role:{Element::BuildingButton,Element::CargoButton,Element::CargoCompanion,Element::CargoPrimaryChild,Element::CargoDetailChild}){
        const auto limit=role==Element::BuildingButton?96u:256u;
        for(const auto pair:{std::pair<unsigned,unsigned>{0,0},{0,limit+1},{limit,limit}}){
            output=sentinel;
            Check(!Build({role,4,true,pair.first,pair.second,5,2,.03f},output)&&Same(output,sentinel),
                "Building and cargo invalid list sizes or indices leave anchors dimensions and font policy untouched");
        }
        Check(Build({role,4,true,limit-1,limit,5,2,.03f},output),"Building and cargo maximum supported list index remains usable");
    }
    for(auto request:{Request{Element::UnitBar,1,true,2},Request{Element::UnitIconArt,1,true,8},Request{Element::UnitIconLabel,1,true,4},
        Request{Element::CargoButton,1,true,0,1,0},Request{Element::CargoButton,1,true,0,1,257},
        Request{Element::CargoButton,1,true,0,1,5,2,2.001f},Request{Element::CargoButton,1,true,0,1,5,2,-2.001f},
        Request{Element::CargoButton,1,true,0,1,5,2,(std::numeric_limits<float>::quiet_NaN)()},
        Request{Element::CargoButton,1,true,0,1,5,2,(std::numeric_limits<float>::infinity)()}}){
        output=sentinel;Check(!Build(request,output)&&Same(output,sentinel),"Unit child bounds and cargo column or vertical data failures leave all output unchanged");
    }
    bool visibility=true;
    for(unsigned i=0;i<unsigned(Element::Count);++i){const auto e=Element(i);if(e==Element::InfoRoot)continue;
        for(bool u:{false,true}){Request r{e,4,u,0,1,5,2,.03f,true};Plan shown,hidden;
            visibility&=Build(r,shown);r.visible=false;visibility&=Build(r,hidden)&&Same(shown,hidden);}}
    Check(visibility,"Original Info children still receive identical geometry while the Info parent is hidden");
    Plan base;Build({Element::CargoButton,3,true,8,16,5,1,-0.f},base);bool modes=true;
    for(unsigned mode:{0u,3u,(std::numeric_limits<unsigned>::max)()}){Plan p;modes&=Build({Element::CargoButton,3,true,8,16,5,mode,-0.f},p)&&Same(base,p);}
    Check(modes,"Only original native cargo mode two subtracts a column count and preserves signed zero Y");
    const auto fallback=Make(Element::BuildingButton,4,true,0,1),third=Make(Element::BuildingButton,3,true,0,1);
    Check(Set(fallback.width,Float(fixture.at("tables").at("buildingButtonWidth").at("fallback").at("word").get<uint32_t>()))&&
        Bits(fallback.width.value)!=Bits(third.width.value),"Fourth building-button ratio follows the independent fallback rather than extending the three-entry vector");
}
}
int main(int argc,char** argv){
    try{if(argc!=2)throw std::runtime_error("Pass original info-vector fixture path");std::ifstream file(argv[1]);if(!file)throw std::runtime_error("Missing original info-vector fixture");file>>fixture;
        Check(fixture.at("format")==2&&fixture.at("binary_sha256")=="10b917cd7278b4758f792b4188212954db49ef1f5c03e9c03c267b6bd3ca4f3c"&&
            fixture.at("executed_original_code")==false&&fixture.at("tables").size()==29&&fixture.at("constants").size()==30&&fixture.at("functions").size()==7,
            "Info oracle records original PE vector and scalar loads independently of the replacement implementation");
        OriginalRules();PanelRules();CargoCoordinates();UnitAnchorDirection();Bounds();
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';++failures;}
    std::cout<<passes<<" PASS, "<<failures<<" FAIL\n";return failures?1:0;
}

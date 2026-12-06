#pragma once
#include "AssistGameMemory.h"
#include <array>
#include <cmath>

// Shared native sprite decoding and Euler angle matrix reconstruction.
// No native instructions, callbacks, retained pointers or global state here.
namespace WfeSourceModel {
using Matrix=std::array<float,9>;
struct Target {uintptr_t sprite=0,array=0,model=0,vtable=0,matrix=0;};
inline size_t MatrixOffset(const WfeSource::GameImage& image,uintptr_t type){
    if(!image.base||!type)return 0;
    if(type==image.Address(0x9646F4)||type==image.Address(0x9648D4))return 0x64;
    if(type==image.Address(0x9647BC)||type==image.Address(0x96485C))return 0x108;
    return 0;
}
inline Target Discover(const WfeSource::GameImage& image,uintptr_t sprite){
    using namespace WfeSource;
    uint32_t probe=0;
    if(!image.base||!Memory::FastRead(Memory::Add(sprite,0x178),probe)||!Memory::FastValue<uint32_t>(sprite+0x174))return {};
    // sprite+0x178 points to the model pointer slot; dereferencing it yields
    // the model object whose first dword is its vtable.
    const auto array=Memory::FastValue<uintptr_t>(sprite+0x178),model=Memory::FastValue<uintptr_t>(array),type=Memory::FastValue<uintptr_t>(model);
    const auto offset=MatrixOffset(image,type);
    if(!offset||!Memory::Range(Memory::Add(model,offset),sizeof(Matrix),Memory::Writable))return {};
    return {sprite,array,model,type,model+offset};
}
inline bool Same(const Target& a,const Target& b){return a.sprite==b.sprite&&a.array==b.array&&a.model==b.model&&a.vtable==b.vtable&&a.matrix==b.matrix;}
inline float Wrap(float angle){return angle<0?static_cast<float>(static_cast<double>(angle)+6.283185307179586):angle;}
inline bool ScaleX(const Matrix& input,float scale,Matrix& output){
    for(float value:input)if(!std::isfinite(value))return false;
    if(input[6]<-1||input[6]>1||!std::isfinite(scale)||scale<=0)return false;
    const float z=Wrap(static_cast<float>(std::atan2(static_cast<double>(input[7]),static_cast<double>(input[8]))));
    float y=-static_cast<float>(std::asin(static_cast<double>(input[6])));
    if(input[6]!=0&&input[8]<0)y=static_cast<float>(3.141592653589793-static_cast<double>(y));
    else if(input[6]>0&&input[8]>0)y=static_cast<float>(static_cast<double>(y)+6.283185307179586);
    const float x = Wrap(-static_cast<float>(std::atan2(double(input[3]), double(input[0]))));
    const float sz = float(std::sin(double(z))), sy = float(std::sin(double(y))), sx = float(std::sin(-double(x)));
    const float cz = float(std::cos(double(z))), cy = float(std::cos(double(y))), cx = float(std::cos(-double(x)));
    Matrix result{cx*cy*scale,-cy*sx*scale,sy,cx*sz*sy+cz*sx,cx*cz-sy*sz*sx,-cy*sz,sx*sz-cx*cz*sy,cz*sy*sx+cx*sz,cy*cz};
    for(float value:result)if(!std::isfinite(value))return false;
    output=result;return true;
}
}

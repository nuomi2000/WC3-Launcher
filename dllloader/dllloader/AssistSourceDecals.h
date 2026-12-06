#pragma once
#include "AssistGameMemory.h"

namespace WfeSourceDecals {
enum class Kind { Attack, Sight, Spell };
// Size is the full texture width, after the controller applies the original
// attack/sight/ability radius conversion. Position is in world coordinates.
struct Geometry { float x=0,y=0,z=0,size=0; };
const char* Initialize(const WfeSource::GameImage& image,bool enabled);
void Entered();
void Leaving();
// Only the range controller may use these three images. It must validate its
// unit/ability and prepare the texture archive before requesting visible work.
bool Draw(Kind kind,const Geometry& geometry,uint32_t colour,bool customColour,bool visible);
}

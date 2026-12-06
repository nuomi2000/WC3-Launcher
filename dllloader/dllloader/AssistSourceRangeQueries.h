#pragma once
#include "AssistSourceDecals.h"

namespace WfeSourceRangeQueries {
// Read-only 1.27a queries. No unit, ability, definition or selection pointer is
// retained between calls. The controller owns input and the map lifecycle.
const char* Initialize(const WfeSource::GameImage& image,bool enabled);
void Entered();
void Leaving();
bool Attack(uintptr_t selectedUnit,WfeSourceDecals::Geometry& geometry);
bool Sight(uintptr_t selectedUnit,WfeSourceDecals::Geometry& geometry);
bool Spell(uintptr_t selectedUnit,uint32_t abilityId,WfeSourceDecals::Geometry& geometry);
}

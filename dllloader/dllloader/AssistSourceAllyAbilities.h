#pragma once
#include "AssistSettings.h"
#include "AssistGameMemory.h"
namespace WfeSourceAllyAbilities {
inline bool enabled=true;
const char* Initialize(const WfeSettings&,const WfeSource::GameImage&,bool(*hidden)());
void Entered();
void Leaving();
void Retire(uintptr_t layout);
}

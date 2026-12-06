#pragma once
#include "../../dllloader/dllloader/AssistSourceSprites.h"
#include <map>
#include <cmath>
// A first-party display surface for buff routing tests. Native construction,
// animation and lifecycle ABIs are exercised separately by SpritesTests.
namespace WfeSourceSprites {
struct Display {uintptr_t ui=0,icon=0;float remaining=0;bool visible=true;};
std::map<uint64_t,Display> displays;
uint64_t serial=0;unsigned created=0,deleted=0,attempts=0;bool failCreate=false;
std::map<uintptr_t,bool> cooldownArt;
unsigned cooldownChanges=0;bool failCooldown=false;
struct Callbacks {void(*create)()=nullptr;void(*progress)()=nullptr;void(*show)()=nullptr;void(*art)()=nullptr;void(*destroy)()=nullptr;} callbacks;
void Invoke(void(*&callback)()){const auto action=callback;callback=nullptr;if(action)action();}
bool SetCooldownArt(uintptr_t frame,bool enabled){++cooldownChanges;if(enabled&&failCooldown)return false;cooldownArt[frame]=enabled;Invoke(callbacks.art);return true;}
void ClearCooldownArt(){cooldownArt.clear();}
const char* Initialize(const WfeSource::GameImage&){return nullptr;}
Sprite CreateDuration(uintptr_t ui,uintptr_t icon){
    ++attempts;if(failCreate)return {};
    const auto id=++serial;displays[id]={ui,icon,0,true};++created;Invoke(callbacks.create);return {static_cast<uintptr_t>(id),id};
}
bool Alive(Sprite sprite){return sprite.generation&&displays.count(sprite.generation);}
bool Show(Sprite sprite,bool visible){
    if(!Alive(sprite))return false;
    displays[sprite.generation].visible=visible;Invoke(callbacks.show);return Alive(sprite);
}
bool Progress(Sprite sprite,float remaining){
    if(!Alive(sprite)||!std::isfinite(remaining))return false;
    displays[sprite.generation].remaining=remaining;Invoke(callbacks.progress);return Alive(sprite);
}
void Destroy(Sprite& sprite){deleted+=static_cast<unsigned>(displays.erase(sprite.generation));sprite={};Invoke(callbacks.destroy);}
void Clear(){deleted+=static_cast<unsigned>(displays.size());displays.clear();}
const char* LastError(){return failCreate?"Fixture native model failure":nullptr;}
}

#pragma once
#include "../../dllloader/dllloader/AssistSourceFrames.h"
#include "AssistSourceSpriteFixture.h"
#include <map>

// In-memory display surface. It never calls any game, graphics or desktop API.
namespace WfeSourceFrames {
struct Display {
    std::string text; Style style; bool visible=false; uintptr_t anchor=0;
    uint32_t point=0,relativePoint=0;float x=0,y=0;
};
std::map<uint64_t,Display> displays;
uint64_t serial=0;
unsigned created=0,deleted=0;
struct Callbacks {void(*create)()=nullptr;void(*text)()=nullptr;void(*show)()=nullptr;void(*point)()=nullptr;void(*style)()=nullptr;void(*destroy)()=nullptr;} callbacks;
void Invoke(void(*&callback)()){const auto action=callback;callback=nullptr;if(action)action();}
const char* Initialize(){return nullptr;}
Text Create(uintptr_t,const Style& style,uint32_t,uint32_t){const auto id=++serial;displays[id].style=style;++created;Invoke(callbacks.create);return {static_cast<uintptr_t>(id),id};}
bool Alive(Text text){return text.generation&&displays.count(text.generation);}
bool SetText(Text text,std::string_view value){if(!Alive(text))return false;displays[text.generation].text.assign(value.data(),value.size());Invoke(callbacks.text);return Alive(text);}
bool SetStyle(Text text,const Style& value){if(!Alive(text))return false;displays[text.generation].style=value;Invoke(callbacks.style);return Alive(text);}
bool Show(Text text,bool visible){if(!Alive(text))return false;displays[text.generation].visible=visible;Invoke(callbacks.show);return Alive(text);}
bool ClearPoints(Text text){return Alive(text);}
bool Point(Text text,uint32_t point,uintptr_t relative,uint32_t relativePoint,float x,float y){
    if(!Alive(text)||point>8||relativePoint>8||!relative)return false;
    auto& display=displays[text.generation];display.anchor=relative;display.point=point;display.relativePoint=relativePoint;display.x=x;display.y=y;Invoke(callbacks.point);return Alive(text);
}
bool AbsolutePoint(Text text,uint32_t point,float x,float y){
    if(!Alive(text)||point>8)return false;auto& display=displays[text.generation];display.point=point;display.x=x;display.y=y;return true;
}
void Destroy(Text& text){deleted+=static_cast<unsigned>(displays.erase(text.generation));text={};Invoke(callbacks.destroy);}
void Clear(){displays.clear();}
}
namespace WfeSourceWindow { bool InGame(){return false;} uintptr_t GameUi(){return 0;} }

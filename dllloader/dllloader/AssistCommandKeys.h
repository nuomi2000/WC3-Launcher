#pragma once
#include <Windows.h>
#include <array>
#include <string>
#include <string_view>
#include <algorithm>

namespace WfeCommandKeys {
constexpr unsigned WheelUp=0x60000,WheelDown=0x70000;
inline bool MouseButton(unsigned code){return code==VK_LBUTTON||code==VK_RBUTTON||code==VK_MBUTTON||code==VK_XBUTTON1||code==VK_XBUTTON2;}
// Physical presses have release events. Wheel/character/focus messages do not
// own a held key and must never alias a keyboard or mouse claim.
inline unsigned HeldKey(UINT message,WPARAM key){
    switch(message){
    case WM_KEYDOWN:case WM_SYSKEYDOWN:case WM_KEYUP:case WM_SYSKEYUP:return key<256?static_cast<unsigned>(key):0;
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:case WM_LBUTTONUP:return VK_LBUTTON;
    case WM_RBUTTONDOWN:case WM_RBUTTONDBLCLK:case WM_RBUTTONUP:return VK_RBUTTON;
    case WM_MBUTTONDOWN:case WM_MBUTTONDBLCLK:case WM_MBUTTONUP:return VK_MBUTTON;
    case WM_XBUTTONDOWN:case WM_XBUTTONDBLCLK:case WM_XBUTTONUP:return HIWORD(key)==XBUTTON1?VK_XBUTTON1:HIWORD(key)==XBUTTON2?VK_XBUTTON2:0;
    default:return 0;
    }
}
inline bool ReleaseMessage(UINT message){return message==WM_KEYUP||message==WM_SYSKEYUP||message==WM_LBUTTONUP||message==WM_RBUTTONUP||message==WM_MBUTTONUP||message==WM_XBUTTONUP;}
struct Key { unsigned code=0,modifiers=0; explicit operator bool() const{return code!=0;} };
inline Key Parse(std::string_view raw){
    char buf[64]{};
    size_t len=0;
    for(char c:raw){
        if(c==' '||c=='\t')continue;
        if(static_cast<unsigned char>(c)>127||len>=sizeof(buf))return {};
        buf[len++]=(c>='a'&&c<='z')?static_cast<char>(c-32):c;
    }
    std::string_view text(buf,len);
    Key result;
    for(size_t pos=0;(pos=text.find('+'))!=std::string_view::npos;){
        const auto part=text.substr(0,pos);unsigned mask=part=="CTRL"?1:part=="ALT"?2:part=="SHIFT"?4:0;
        if(!mask||(result.modifiers&mask))return {};result.modifiers|=mask;text.remove_prefix(pos+1);
    }
    if(text.size()==1&&((text[0]>='A'&&text[0]<='Z')||(text[0]>='0'&&text[0]<='9')))result.code=static_cast<unsigned char>(text[0]);
    else if(text.size()==2&&text[0]=='F'&&text[1]>='1'&&text[1]<='9')result.code=VK_F1+(text[1]-'1');
    else if(text.size()==3&&text[0]=='F'&&text[1]=='1'&&text[2]>='0'&&text[2]<='2')result.code=VK_F10+(text[2]-'0');
    else if(text.size()==7&&text.substr(0,6)=="NUMPAD"&&text[6]>='0'&&text[6]<='9')result.code=VK_NUMPAD0+(text[6]-'0');
    else{
        for(const auto& entry:std::array<std::pair<std::string_view,unsigned>,23>{{
            {"SPACE",VK_SPACE},{"TAB",VK_TAB},{"HOME",VK_HOME},{"END",VK_END},{"INSERT",VK_INSERT},{"DELETE",VK_DELETE},
            {"PAGEUP",VK_PRIOR},{"PAGEDOWN",VK_NEXT},{"UP",VK_UP},{"DOWN",VK_DOWN},{"LEFT",VK_LEFT},{"RIGHT",VK_RIGHT},
            {"CTRL",VK_CONTROL},{"ALT",VK_MENU},{"SHIFT",VK_SHIFT},{"BACKSPACE",VK_BACK},
            {"LBUTTON",VK_LBUTTON},{"RBUTTON",VK_RBUTTON},{"MBUTTON",VK_MBUTTON},{"XBUTTON1",VK_XBUTTON1},{"XBUTTON2",VK_XBUTTON2},
            {"WHEELUP",WheelUp},{"WHEELDOWN",WheelDown}}})if(text==entry.first){result.code=entry.second;break;}
    }
    if(result.modifiers&&(result.code==VK_CONTROL||result.code==VK_MENU||result.code==VK_SHIFT))return {};
    return result.code?result:Key{};
}
struct Binding { std::string Key;bool SmartCast=false; };
inline std::string Name(size_t index){
    const auto prefix=index<12?"A":index<18?"I":index<30?"SA":"NS";
    const size_t local=index<12?index:index<18?index-12:index<30?index-18:index-30;
    const size_t columns=index>=12&&index<18?2:4;
    return std::string(prefix)+"_X"+std::to_string(local%columns)+"Y"+std::to_string(local/columns);
}
inline bool Valid(const std::array<Binding,42>& bindings){
    std::array<Key,42> parsed{};
    for(size_t i=0;i<bindings.size();++i){
        if(bindings[i].Key.empty())continue;
        const auto key=Parse(bindings[i].Key);if(!key||bindings[i].Key.size()>40)return false;
        parsed[i]=key;
        for(size_t j=0;j<i;++j){
            if(!parsed[j])continue;
            const bool sameGroup=(i<12&&j<12)||(i>=18&&i<30&&j>=18&&j<30)||(i>=30&&j>=30);
            const bool inventory=(i>=12&&i<18)||(j>=12&&j<18);
            const auto other=parsed[j];
            if((sameGroup||inventory)&&key.code==other.code&&key.modifiers==other.modifiers)return false;
        }
    }
    return true;
}
}

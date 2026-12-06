#pragma once
#include "AssistSettings.h"
#include "UnitInfoSettings.h"
namespace SharedChatSettings {
inline void Apply(const nlohmann::json& value,WfeSettings& wfe,UnitInfoSettings& info){
    if(value.is_null())return;
    if(!value.is_object()||!value.contains("Bindings")||!value["Bindings"].is_array()||value["Bindings"].size()>512)throw std::runtime_error("Invalid shared chat list");
    std::vector<WfeChatBinding> native;bool unitFound=false;size_t nativeCount=0;
    std::string unitText;WfeCommandKeys::Key unitKey{};
    for(const auto& row:value.at("Bindings")){
        if(!row.is_object())throw std::runtime_error("Invalid shared chat row");
        const auto& backend=row.at("Backend");if(!backend.is_number_integer()||backend<0||backend>2)throw std::runtime_error("Invalid chat backend");
        const int kind=backend.get<int>();const bool enabled=row.at("enabled").get<bool>();
        const auto key=row.at("key").get<std::string>(),text=row.at("text").get<std::string>();
        if(kind==1&&++nativeCount>256)throw std::runtime_error("Too many native chat rows");
        if(kind==2){if(unitFound)throw std::runtime_error("Duplicate unit chat row");unitFound=true;}
        if(!enabled||kind==0)continue;
        const auto chord=WfeCommandKeys::Parse(key);
        if(!chord||chord.code==VK_CONTROL||chord.code==VK_MENU||chord.code==VK_SHIFT||key.size()>40||text.empty()||text.find_first_of("\r\n")!=std::string::npos||text.find('\0')!=std::string::npos)throw std::runtime_error("Invalid native shared chat row");
        if(kind==1){if(!WfeSettings::ChatMessage(text))throw std::runtime_error("Invalid native shared chat message");native.push_back({key,text});}
        else {if(chord.code<=6||chord.code>255||text.size()>200)throw std::runtime_error("Invalid unit shared chat message");unitText=text;unitKey=chord;}
    }
    wfe.QuickChatBindings=std::move(native);wfe.QuickChatKey=wfe.QuickChatBindings->empty()?"":wfe.QuickChatBindings->front().Key;wfe.QuickChatMessage=wfe.QuickChatBindings->empty()?"":wfe.QuickChatBindings->front().Message;
    wfe.QuickChatSendToAll=value.at("NativeSendToAll").get<bool>();
    info.chatText=unitText;info.runtimeChatKey=unitKey.code;info.runtimeChatModifiers=unitKey.modifiers;
}
}

#pragma once
#include <Windows.h>
#include <cstdint>

// Warcraft 1.27a: helpers can leave the global flag at zero while the native
// chat frame is open. Unknown memory never authorizes an input operation.
namespace GameChatState {
inline uintptr_t Add(uintptr_t address,uintptr_t offset) noexcept {
    return address&&offset<=UINTPTR_MAX-address?address+offset:0;
}
template<class T> bool Read(uintptr_t address,T& value) noexcept {
    if(!address)return false;
    __try{value=*reinterpret_cast<const T*>(address);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Snapshot {
    int global=-1,frame=-1;
    uintptr_t ui=0,chat=0;
    bool Known() const noexcept{return global>=0&&frame>=0;}
    bool Closed() const noexcept{return global==0&&frame==0;}
    bool Open() const noexcept{return Known()&&frame==1;}
};
inline int Global(uintptr_t game) noexcept {
    uint32_t state=0;
    return Read(Add(game,0xBDAA14),state)&&state<=1?static_cast<int>(state):-1;
}
inline Snapshot Query(uintptr_t game) noexcept {
    Snapshot state;state.global=Global(game);
    uint32_t open=0;
    if(Read(Add(game,0xBE6350),state.ui)&&state.ui&&Read(Add(state.ui,0x3FC),state.chat)&&state.chat&&
        Read(Add(state.chat,0x1DC),open))state.frame=open?1:0;
    return state;
}
}

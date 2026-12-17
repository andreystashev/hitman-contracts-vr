#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "native_briefing.hpp"

static_assert(sizeof(void*)==4,"Native Contracts briefing is x86");
namespace {
template<class T>bool Read(std::uintptr_t at,T& out){SIZE_T size=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&size)&&size==sizeof(out);}
}
bool NativeBriefing::Navigate(std::uintptr_t image,std::uintptr_t osd,unsigned code){
    if(code<Down||code>Select)return false;
    using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    if(!CheckSignatures(image,read))return false;
    Window window{};
    if(!Capture(image,osd,read,[image](std::uint32_t database,std::uint32_t reference){
        return reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
    },window))return false;
    const auto fallback=Fallback(window,code,image,read);
    using Key=bool(__thiscall*)(void*,unsigned);
    reinterpret_cast<Key>(NativeProfile::Address(image,(code==Select?SelectRva:NavigationRva)))(reinterpret_cast<void*>(window.focus),code);
    if(code==Select)return true;
    std::uint32_t focus=0;
    if(!Read(window.manager+0x50,focus))return false;
    if(focus==window.focus&&fallback){
        using Focus=void(__thiscall*)(void*,std::uint32_t);
        reinterpret_cast<Focus>(NativeProfile::Address(image,FocusRva))(reinterpret_cast<void*>(window.manager),fallback);
    }
    return true;
}

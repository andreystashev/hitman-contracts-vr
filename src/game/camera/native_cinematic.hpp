#pragma once
#include "game/core/native_profile.hpp"
#include "game/hud/native_menu_state.hpp"
#include <cstdint>

namespace NativeCinematic {
enum class Kind { None, OsdMovie, VideoComponent, CutSequence };

template<class Read> bool Signatures(std::uintptr_t image,Read read){
    // Native consumers, not camera modes: OSD510BB0, VideoPlayer5CFC30,
    // and IsInCutsequence524090's actual renderer-owned sequence pointer.
    constexpr unsigned char osd[]={0x83,0xEC,0x24,0x53,0x56,0x8B,0xF1,0x8B,0x8E,0x69,0x0B,0,0,0x85,0xC9};
    constexpr unsigned char video[]={0x8B,0x86,0x48,1,0,0,0x85,0xC0,0x74,0x70};
    constexpr unsigned char sequence[]={0xA1,0xDC,0x3D,0x79,0,0x8B,0x90,0x19,0x17,0,0,0x8B,0x82,0xE2,0,0,0,0x85,0xC0};
    const auto match=[&](std::uintptr_t rva,const auto& bytes){
        return NativeProfile::Match(image,rva,bytes,sizeof(bytes),read);
    };
    return image&&match(0x110BB0,osd)&&match(0x1CFC49,video)&&match(0x124090,sequence);
}

template<class Read> Kind Capture(std::uintptr_t image,Read read){
    std::uint32_t data=0,osd=0,table=0,handle=0,check=0,method=0;
    // Every supported derived OSD retains the common Bink handle and
    // native v13C cleanup. Merely having an OSD, mode3 or a UI frame is
    // insufficient: pause/menu/loading screens are not skippable movies.
    if(read(NativeProfile::Address(image,0x393E04),data)&&data&&read(data+0x18,osd)&&osd&&read(osd,table)&&
       NativeMenuState::KnownOsdVtableRva(table-image)&&read(table+0x13C,method)&&method==NativeProfile::Address(image,0x112EF0)&&
       read(osd+0xB69,handle)&&handle&&read(handle,table)&&table==NativeProfile::Address(image,0x32A9F0)&&
       read(osd+0xB69,check)&&check==handle)return Kind::OsdMovie;
    std::uint32_t engine=0,database=0,component=0,renderer=0,sequence=0;
    if(!read(NativeProfile::Address(image,0x393DDC),engine)||!engine)return Kind::None;
    if(read(engine+0xA5,database)&&database&&read(database+0x6D39,component)&&component&&
       read(component,table)&&table==NativeProfile::Address(image,0x32AA20)&&read(component+0x148,handle)&&handle&&
       read(handle,table)&&table==NativeProfile::Address(image,0x32A9F0)&&read(database+0x6D39,check)&&check==component)
        return Kind::VideoComponent;
    // IsInCutsequence reads the common renderer's sequence owner, not a
    // D3D-specific scene object. Both native renderer constructors derive
    // from RenderWintel and retain +E2. A D3D-only type gate hid GL cutscenes.
    // Native Escape aliases still enforce each sequence's
    // cancel permission and press/release latch; we never force its end.
    if(read(engine+0x1719,renderer)&&renderer&&read(renderer,table)&&
       (table==NativeProfile::Address(image,0x32B110)||table==NativeProfile::Address(image,0x32B9A0))&&
       read(renderer+0xE2,sequence)&&sequence&&read(renderer+0xE2,check)&&check==sequence)
        return Kind::CutSequence;
    return Kind::None;
}
} // namespace NativeCinematic

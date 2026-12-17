#pragma once
#include "game/core/native_profile.hpp"
#include <cstdint>

namespace NativePosture {
constexpr std::uint32_t Valid=0x1000,Sneaking=0x2000,Crouching=0x4000,Dragging=0x8000;
// Exact retail533430 IsSneaking /5333E0 crouch predicates. Observations only;
// keyboard aliases still own all native posture changes and collisions.
template<class Read> std::uint32_t Capture(std::uintptr_t image,std::uintptr_t player,Read read){
    std::uint32_t data=0,current=0,vt=0,actor=0,movement=0;
    if(!player||!read(NativeProfile::Address(image,0x393E04),data)||!data||!read(data+8,current)||current!=player||
       !read(player,vt)||vt!=NativeProfile::Address(image,0x323D80)||!read(player+0x47C,actor)||!read(player+0xBAE,movement))return 0;
    std::uint32_t dragged=0;
    // The native drag adapter uses this reference and the same0x1800 actor
    // flags to verify ownership before starting/stopping a body drag.
    if((actor&0x1800)&&!read(player+0x478,dragged))return 0;
    return Valid|((actor&0x400)?Sneaking:0)|((movement&0x20)?Crouching:0)|
        (((actor&0x1800)&&dragged)?Dragging:0);
}
}

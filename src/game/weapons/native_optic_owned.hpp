#pragma once
#include "game/core/native_profile.hpp"

namespace NativeOpticOwned {
// The native sniper controller owns its overlay camera; +1DB references the
// scope model, independently of the shutter and world-highlight objects.
template<class Read,class Resolve>std::uintptr_t Scope(std::uintptr_t image,std::uintptr_t player,
        std::uintptr_t controller,Read read,Resolve resolve){
    std::uint32_t table=0,owner=0,sourceRef=0,source=0,state=0,sniper=0,modelRef=0,model=0,geometry=0,back=0;
    unsigned char active=0,keyhole=0,scope=0;
    if(!player||!controller||!read(player+0x13F7,scope)||scope!=1||!read(player+0x140E,keyhole)||keyhole||
       !read(player+0xBCA,sourceRef)||!sourceRef||!(source=static_cast<std::uint32_t>(resolve(sourceRef)))||
       !read(controller,table)||table!=NativeProfile::Address(image,0x320CE8)||
       !read(controller+4,owner)||owner!=source||!read(controller+0x14E,owner)||owner!=player||
       !read(controller+0x122,state)||state!=1||!read(controller+0x17D,active)||active!=1||
       !read(controller+0x5C,sniper)||!sniper||!read(sniper,table)||table!=NativeProfile::Address(image,0x320D68)||
       !read(sniper+0x1BE,owner)||owner!=source||!read(sniper+0x1DB,modelRef)||!modelRef||
       !(model=static_cast<std::uint32_t>(resolve(modelRef)))||!read(model+8,geometry)||!geometry||
       !read(geometry+0x54,back)||back!=model)return 0;
    return geometry;
}
}

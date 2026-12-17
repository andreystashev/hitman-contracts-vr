#pragma once
#include "game/core/native_profile.hpp"
#include <cstdint>

namespace NativeReloadState {
// Current, executing native hand action, not merely a pending request or F8/F9
// flag. ZPlayer's factory528140 overrides the base actor reload constructor:
// 53B950 derives724480 from719728 and may replace0D with1000000A (dual guns).
// Both classes bind actor+8 and ZIKHAND*+C. Ignoring the PLAYER class overwrites
// every actual player reload with controller IK, while checking only0C..0F
// also misses the native dual action before the weapon's F8 flag appears.
inline constexpr unsigned DualReload=0x1000000Au;
template<class Read>bool CaptureHand(std::uintptr_t image,std::uintptr_t player,unsigned side,Read read){
    std::uint32_t data=0,current=0,table=0,manager=0,action=0,kind=0,owner=0,hand=0;
    if(!image||!player||side>1||!read(NativeProfile::Address(image,0x393E04),data)||!data||!read(data+8,current)||current!=player||
       !read(player,table)||table!=NativeProfile::Address(image,0x323D80)||!read(player+0x22D,manager)||!manager||manager==player||
       !read(manager,action)||!action||action==player||action==manager||!read(action,table)||!read(action+4,kind))return false;
    const bool playerReload=table==NativeProfile::Address(image,0x324480);
    const bool dual=playerReload&&kind==DualReload;
    const bool reload=(table==NativeProfile::Address(image,0x319728)||playerReload)&&kind==(side?0xDu:0xCu);
    const bool chamber=table==NativeProfile::Address(image,0x31976C)&&kind==(side?0xEu:0xFu);
    if((!reload&&!chamber&&!dual)||!read(action+8,owner)||owner!=player||!read(action+0xC,hand)||
       hand!=player+((side||dual)?0x3AC:0x344))return false;
    // A native dual reload authors both arms, but the constructor binds its
    // primary/right ZIKHAND. Only yield the other arm when that exact native
    // left hand really has an active item; the same native ID can also occur
    // in a one-gun first-person branch (528404).
    std::uint32_t leftTable=0,leftBone=0,leftRef=0;unsigned char leftActive=0;
    if(dual&&!side&&(!read(player+0x344,leftTable)||leftTable!=NativeProfile::Address(image,0x319178)||
       !read(player+0x344+0x56,leftBone)||leftBone!=17||!read(player+0x344+0x55,leftActive)||!leftActive||
       !read(player+0x344+0x51,leftRef)||!leftRef))return false;
    std::uint32_t againData=0,againPlayer=0,againManager=0,againAction=0,againTable=0,againKind=0,againOwner=0,againHand=0;
    const bool stable=read(NativeProfile::Address(image,0x393E04),againData)&&againData==data&&read(data+8,againPlayer)&&againPlayer==player&&
        read(player+0x22D,againManager)&&againManager==manager&&read(manager,againAction)&&againAction==action&&
        read(action,againTable)&&againTable==table&&read(action+4,againKind)&&againKind==kind&&
        read(action+8,againOwner)&&againOwner==owner&&read(action+0xC,againHand)&&againHand==hand;
    if(!stable||!dual||side)return stable;
    std::uint32_t againLeftTable=0,againLeftBone=0,againLeftRef=0;unsigned char againLeftActive=0;
    return read(player+0x344,againLeftTable)&&againLeftTable==leftTable&&read(player+0x344+0x56,againLeftBone)&&againLeftBone==leftBone&&
        read(player+0x344+0x55,againLeftActive)&&againLeftActive==leftActive&&read(player+0x344+0x51,againLeftRef)&&againLeftRef==leftRef;
}
}

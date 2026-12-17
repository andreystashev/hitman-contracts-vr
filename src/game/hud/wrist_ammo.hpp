#pragma once
#include "shared/ipc/native_ui_ipc.hpp"
#include "shared/ipc/hands_ipc.hpp"
#include <cmath>

namespace WristAmmo {
inline bool Wanted(const NativeUIIPC::Frame& state,const Hands::TrackingFrame& tracking,unsigned side,DWORD now,float rollDegrees=50.f){
    if(side>1||!NativeUIIPC::Fresh(state,now)||!state.gameplay||!NativeUIIPC::ValidAmmo(state.ammo[side])||
       !tracking.present||!tracking.mounted||!Hands::Fresh(tracking.head,now)||!Hands::Fresh(tracking.hands[side].pose,now))return false;
    const auto& head=tracking.head;const auto& hand=tracking.hands[side].pose;
    const float dx=hand.position[0]-head.position[0],dy=hand.position[1]-head.position[1],dz=hand.position[2]-head.position[2];
    const float distance=dx*dx+dy*dy+dz*dz;
    if(!std::isfinite(distance)||distance<.04f||distance>2.25f||
       -(dx*head.rotation[6]+dy*head.rotation[7]+dz*head.rotation[8])<.08f)return false;
    // Device +X becoming vertical is wrist roll, independent of where the
    // viewer turns. X explicitly inspects ammunition without changing grip.
    const float rolled=std::fabs(hand.rotation[0]*head.rotation[3]+hand.rotation[1]*head.rotation[4]+hand.rotation[2]*head.rotation[5]);
    const bool action=tracking.hands[0].inputValid&&(tracking.hands[0].buttons&0x100u);
    return action||(std::isfinite(rollDegrees)&&rollDegrees>=30.f&&rollDegrees<=85.f&&
        std::isfinite(rolled)&&rolled>=std::sin(rollDegrees*.01745329252f));
}
}

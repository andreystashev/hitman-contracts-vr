#pragma once
#include "shared/ipc/hands_ipc.hpp"
#include <algorithm>
#include <cmath>

// Passive vitals require a raised left palm facing the eyes. RotationFromQuat
// stores device axes in rows; ControllerTarget maps LEFT device +X to the
// native wrist's palm (+Z). Controller +Y is the thumb direction, not palm.
// Explicit menus/actions do not require this pose.
namespace WristInspect {
class State {
    bool visible_=false;
    bool pending_=false;
    DWORD pendingSince_=0;
public:
    void Reset(){visible_=pending_=false;pendingSince_=0;}
    bool Visible(const Hands::TrackingFrame& tracking,DWORD now){
        const auto& head=tracking.head;const auto& hand=tracking.hands[Hands::Left].pose;
        if(!tracking.present||!tracking.mounted||!Hands::Fresh(head,now)||!Hands::Fresh(hand,now)){
            Reset();return false;
        }
        const float dx=hand.position[0]-head.position[0],dy=hand.position[1]-head.position[1],dz=hand.position[2]-head.position[2];
        const float distance=std::sqrt(dx*dx+dy*dy+dz*dz);
        if(!std::isfinite(distance)||distance<.2f||distance>(visible_?.85f:.75f)){Reset();return false;}
        const float gaze=-(dx*head.rotation[6]+dy*head.rotation[7]+dz*head.rotation[8])/distance;
        const float face=-(dx*hand.rotation[0]+dy*hand.rotation[1]+dz*hand.rotation[2])/distance;
        const float height=dy;
        // Tracking +Y is gravity-up; headset up tilts when looking down and
        // would falsely promote a waist-level hand to eye level. Relative
        // tracking height still follows crouching/recentring. Entry is
        // deliberate; angular/height hysteresis retains
        // a panel through small tracking movements once it has opened.
        if(!std::isfinite(gaze)||!std::isfinite(face)||!std::isfinite(height)||
           gaze<(visible_?.82f:.90f)||face<(visible_?.65f:.80f)||
           height<(visible_?-.38f:-.28f)||height>(visible_?.18f:.10f)){
            Reset();return false;
        }
        if(!visible_){
            if(!pending_){pending_=true;pendingSince_=now;}
            if(now-pendingSince_>=150){visible_=true;pending_=false;}
        }
        return visible_;
    }
};
}

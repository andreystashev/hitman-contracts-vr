#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
#include <cstdint>

// Follow physical HMD heading through the original game's yaw input. The
// native yaw already consumed by that input is removed from the shared
// camera/controller reference basis, so the HMD rotation is applied once.
namespace NativeBodyFollow {
using namespace NativeCameraMath;
inline constexpr float Pi=3.14159265359f;
inline float Wrap(float angle){return std::remainder(angle,2.f*Pi);}
inline void Compensate(Basis& basis,float consumed) {
    const float c=std::cos(consumed),s=std::sin(consumed);
    for(Vec3* row:{&basis.forward,&basis.up,&basis.right}) {
        const float x=row->x,z=row->z;row->x=x*c-z*s;row->z=x*s+z*c;
    }
}
struct Sample {
    std::uintptr_t player=0;
    std::uint32_t recenter=0,tick=0;
    Basis native{};
    Quat relativeHead{};
    bool valid=false,armed=false,manual=false,enabled=true;
};
struct Output {float consumed=0,error=0,turn=0;};
class Engine {
    std::uintptr_t player_=0;
    std::uint32_t recenter_=0,tick_=0,requestedAt_=0;
    float heading_=0,consumed_=0,target_=0,error_=0;
    bool previous_=false,manual_=false,requested_=false;
public:
    void Disarm(){previous_=requested_=false;}
    Output Tick(const Sample& sample) {
        if(player_!=sample.player||recenter_!=sample.recenter) {
            *this=Engine{};player_=sample.player;recenter_=sample.recenter;
        }
        Output output;output.consumed=consumed_;
        Quat normalized;
        if(!sample.valid||!sample.player||!ValidateBasis(sample.native)||
           !NormalizeQuaternion(sample.relativeHead,normalized)||
           std::hypot(sample.native.forward.x,sample.native.forward.z)<.5f) {
            Disarm();return output;
        }
        const float heading=std::atan2(sample.native.forward.x,sample.native.forward.z);
        const float change=Wrap(heading-heading_);
        // A scene/teleport yaw jump cannot be an acknowledged mouse turn.
        const bool following=previous_&&sample.tick-tick_<=150&&requested_&&sample.tick-requestedAt_<=150&&
            sample.armed&&!sample.manual&&!manual_&&std::fabs(change)<1.2f;
        if(following)consumed_=Wrap(consumed_+change);
        heading_=heading;tick_=sample.tick;previous_=true;manual_=sample.manual;
        const Vec3 physicalForward=Rotate(normalized,{0,0,-1});
        output.consumed=consumed_;
        // A vertical gaze has no meaningful heading. Retain compensation and
        // stop driving native input until its horizontal heading is reliable.
        if(std::hypot(physicalForward.x,physicalForward.z)<.05f) {
            requested_=false;return output;
        }
        const float target=std::atan2(physicalForward.x,-physicalForward.z);
        output.error=Wrap(target-consumed_);
        if(following&&sample.enabled){
            // A fast look over the shoulder may briefly put the head more
            // than half a turn ahead. Keep following that physical turn
            // across the wrap, but do not accumulate a queue of rotations.
            const float continuous=error_+Wrap(target-target_)-change;
            if(std::fabs(continuous)<=1.25f*Pi&&std::fabs(continuous-output.error)>Pi)
                output.error+=std::copysign(2.f*Pi,continuous);
        }
        target_=target;error_=output.error;
        if(sample.enabled&&sample.armed&&!sample.manual&&std::fabs(output.error)>.018f) {
            // Publish an angular error, not a per-render mouse displacement;
            // the host owns elapsed-time scaling and native mouse sensitivity.
            output.turn=output.error;
            requested_=true;requestedAt_=sample.tick;
        } else requested_=false;
        return output;
    }
};
} // namespace NativeBodyFollow

#pragma once
#include "game/camera/native_camera_math.hpp"
#include <algorithm>
#include <cstdint>

namespace NativeScopeMath {
using namespace NativeCameraMath;
struct Proximity {bool valid=false,enter=false,stay=false;float distance=0,angle=0;};
// Distance is measured from the physical trigger controller to the HMD.
// Native model origins and barrel attachment offsets are not lens positions.
// Directions may still be in world space so the foregrip-constrained barrel,
// rather than the raw controller rotation, supplies angular alignment.
inline Proximity EvaluateDirections(const float* head,const Vec3& eyes,const Vec3& triggerController,
                                   Vec3 headForward,Vec3 gunForward,float enterDistance=.32f,float exitDistance=.45f) {
    Proximity out;
    if(!head||!Finite(eyes)||!Finite(triggerController)||!Finite(headForward)||!Finite(gunForward)||
       !std::isfinite(enterDistance)||!std::isfinite(exitDistance)||enterDistance<.1f||exitDistance<enterDistance||exitDistance>.8f)return out;
    const Vec3 up{head[3],head[4],head[5]},delta=Subtract(triggerController,eyes);
    const float h=std::sqrt(Dot(headForward,headForward)),g=std::sqrt(Dot(gunForward,gunForward));
    if(!Finite(up)||std::fabs(Dot(up,up)-1.f)>.025f||!std::isfinite(h)||!std::isfinite(g)||h<.01f||g<.01f)return out;
    headForward=Scale(headForward,1.f/h);gunForward=Scale(gunForward,1.f/g);
    // Proximity/height use physical tracking space; angular alignment uses
    // matching world directions after the foregrip has constrained the barrel.
    const Vec3 physicalForward{-head[6],-head[7],-head[8]};
    if(!Finite(physicalForward)||std::fabs(Dot(physicalForward,physicalForward)-1.f)>.025f)return out;
    out.distance=std::sqrt(Dot(delta,delta));
    out.angle=std::acos(std::clamp(Dot(headForward,gunForward),-1.f,1.f))*57.2957795f;
    const float vertical=std::fabs(Dot(delta,up)),front=Dot(delta,physicalForward);
    out.valid=true;out.enter=out.distance<=enterDistance&&vertical<=.18f&&front>=-.08f&&out.angle<=25;
    out.stay=out.distance<=exitDistance&&vertical<=.25f&&front>=-.10f&&out.angle<=40;return out;
}
// Use complete tracking-space rows, matching Hands::RotationFromQuat. No
// weapon/socket/wrist calibration changes are part of this gesture.
inline Proximity Evaluate(const float* head,const Vec3& eyes,const float* hand,const Vec3& wrist,
                          float enterDistance=.32f,float exitDistance=.45f) {
    Proximity out;
    if(!head||!hand||!Finite(eyes)||!Finite(wrist)||!std::isfinite(enterDistance)||
       !std::isfinite(exitDistance)||enterDistance<.1f||exitDistance<enterDistance||exitDistance>.8f)return out;
    const Vec3 headForward{-head[6],-head[7],-head[8]},gunForward{-hand[6],-hand[7],-hand[8]};
    const Vec3 up{head[3],head[4],head[5]},delta=Subtract(wrist,eyes);
    if(!Finite(headForward)||!Finite(gunForward)||!Finite(up)||
       std::fabs(Dot(headForward,headForward)-1)>.025f||std::fabs(Dot(gunForward,gunForward)-1)>.025f||
       std::fabs(Dot(up,up)-1)>.025f)return out;
    out.distance=std::sqrt(Dot(delta,delta));
    out.angle=std::acos(std::clamp(Dot(headForward,gunForward),-1.f,1.f))*57.2957795f;
    const float vertical=std::fabs(Dot(delta,up)),front=Dot(delta,headForward);
    out.valid=true;
    out.enter=out.distance<=enterDistance&&vertical<=.18f&&front>=-.08f&&out.angle<=25;
    out.stay=out.distance<=exitDistance&&vertical<=.25f&&front>=-.10f&&out.angle<=40;
    return out;
}
enum class Command {None,Enter,Exit};
struct Orientation {
    Vec3 right{},up{},back{};
    Basis world{};
    bool valid=false;
    static bool Device(const float* rows) {
        if(!rows)return false;
        const Vec3 r{rows[0],rows[1],rows[2]},u{rows[3],rows[4],rows[5]},b{rows[6],rows[7],rows[8]};
        return Finite(r)&&Finite(u)&&Finite(b)&&std::fabs(Dot(r,r)-1)<.025f&&std::fabs(Dot(u,u)-1)<.025f&&
            std::fabs(Dot(b,b)-1)<.025f&&std::fabs(Dot(r,u))<.025f&&Dot(Cross(r,u),b)>.975f;
    }
    bool Capture(const float* source,Vec3 forward,Vec3 worldUp) {
        if(!Device(source)||!Finite(forward)||!Finite(worldUp))return false;
        float length=std::sqrt(Dot(forward,forward));if(length<.01f)return false;forward=Scale(forward,1/length);
        Vec3 side=Cross(worldUp,forward);length=std::sqrt(Dot(side,side));if(length<.01f)return false;side=Scale(side,1/length);
        const Basis next{forward,Cross(forward,side),side};if(!ValidateBasis(next))return false;
        right={source[0],source[1],source[2]};up={source[3],source[4],source[5]};back={source[6],source[7],source[8]};world=next;valid=true;return true;
    }
    bool ApplyRaw(const float* current,Basis& output)const {
        if(!valid||!Device(current))return false;
        const auto map=[&](Vec3 v){return Add(Add(Scale(world.right,Dot(v,right)),Scale(world.up,Dot(v,up))),Scale(world.forward,-Dot(v,back)));};
        const Basis next{Scale(map({current[6],current[7],current[8]}),-1),map({current[3],current[4],current[5]}),map({current[0],current[1],current[2]})};
        if(!ValidateBasis(next))return false;output=next;return true;
    }
    bool Apply(const float* current,Basis& output)const {
        Basis raw;if(!ApplyRaw(current,raw))return false;
        const Vec3 forward=raw.forward;
        // A rifle can roll freely without banking the world in the optic.
        // Use world vertical, with a captured-direction fallback at zenith.
        Vec3 side=Cross({0,1,0},forward);float length=std::sqrt(Dot(side,side));
        if(length<.0001f){side=Subtract(world.right,Scale(forward,Dot(world.right,forward)));length=std::sqrt(Dot(side,side));}
        if(!std::isfinite(length)||length<.0001f)return false;
        side=Scale(side,1.f/length);Basis next{forward,Cross(forward,side),side};
        if(!ValidateBasis(next))return false;output=next;return true;
    }
};
inline bool OpticalTarget(const CameraPose& optical,float range,Vec3& target) {
    if(!ValidatePose(optical)||!std::isfinite(range)||range<100||range>1000000)return false;
    const auto next=Add(optical.position,Scale(optical.basis.forward,range));if(!Finite(next))return false;target=next;return true;
}
struct Gesture {
    std::uintptr_t owner=0,weapon=0;
    bool pending=false,entering=false,blocked=false,requested=false,wasActive=false;
    std::uint32_t since=0,lastRequest=0;
    void Reset(){*this={};}
    Command Tick(std::uintptr_t player,std::uintptr_t item,bool active,bool allowed,bool fresh,
                 bool reload,const Proximity& proximity,std::uint32_t now) {
        if(owner!=player||weapon!=item){Reset();owner=player;weapon=item;}
        if(wasActive&&!active&&!requested)blocked=true; // native/manual exit stays closed until lowered
        if(active)requested=false;
        wasActive=active;
        const bool stay=fresh&&proximity.valid&&proximity.stay;
        if(!stay)blocked=false;
        if(!allowed||!fresh||reload) {
            pending=false;
            if(reload)blocked=true;
            if(active&&(!lastRequest||now-lastRequest>=250)){lastRequest=now;return Command::Exit;}
            return Command::None;
        }
        const bool want=active?!stay:(!blocked&&proximity.valid&&proximity.enter);
        if(!want){pending=false;return Command::None;}
        if(!pending||entering==active){pending=true;entering=!active;since=now;return Command::None;}
        if(now-since<(active?180u:120u)|| (lastRequest&&now-lastRequest<250))return Command::None;
        pending=false;lastRequest=now;requested=!active;
        return active?Command::Exit:Command::Enter;
    }
};
}

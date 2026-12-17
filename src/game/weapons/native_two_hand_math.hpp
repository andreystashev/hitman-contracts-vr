#pragma once
#include "game/camera/native_camera_math.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace NativeTwoHandMath {
using namespace NativeCameraMath;
struct Settings {float units=100.f,foregrip=.30f,capture=.20f;};
inline bool Valid(const Settings& value) {
    return std::isfinite(value.units)&&value.units>0&&value.units<=100000&&
        std::isfinite(value.foregrip)&&value.foregrip>=.12f&&value.foregrip<=.60f&&
        std::isfinite(value.capture)&&value.capture>=.03f&&value.capture<=.25f;
}
// A stock paired Hardballer template also reports hands=2. Treat the exact
// bounded long-gun TEMPLATE name, firearm class, projectile and hands count
// as independent requirements; an instance/display name is insufficient.
inline bool LongGun(bool firearm,bool projectile,unsigned hands,const char* name,std::size_t bytes) {
    if(!firearm||!projectile||hands!=2||!name||!bytes||bytes>64)return false;
    std::size_t length=0;
    while(length<bytes&&name[length]) {
        const char c=name[length];
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
        ++length;
    }
    if(length==bytes)return false;
    for(const char* prefix:{"Rifle_","Smg_","Shotgun_"}) {
        const auto n=std::strlen(prefix);
        if(length>n&&!std::memcmp(name,prefix,n))return true;
    }
    return false;
}
inline Vec3 Transform(const Basis& basis,Vec3 vector) {
    return Add(Add(Scale(basis.right,vector.x),Scale(basis.up,vector.y)),Scale(basis.forward,vector.z));
}
inline Vec3 RelativeTo(const Basis& basis,Vec3 vector) {
    return {Dot(vector,basis.right),Dot(vector,basis.up),Dot(vector,basis.forward)};
}
inline Basis Transform(const Basis& basis,const Basis& local) {
    return {Transform(basis,local.forward),Transform(basis,local.up),Transform(basis,local.right)};
}
// Rotate a vector in the primary wrist's coordinates onto the physical hand line.
inline bool AimSupport(const CameraPose& source,Vec3 local,Vec3 direction,CameraPose& output) {
    if(!ValidatePose(source)||!Finite(local)||!Finite(direction))return false;
    Vec3 from=Transform(source.basis,local);
    const float a=std::sqrt(Dot(from,from)),b=std::sqrt(Dot(direction,direction));
    if(!std::isfinite(a)||!std::isfinite(b)||a<.0001f||b<.0001f)return false;
    from=Scale(from,1.f/a);direction=Scale(direction,1.f/b);
    const float cosine=std::clamp(Dot(from,direction),-1.f,1.f);
    Vec3 axis=Cross(from,direction);
    const float sine=std::sqrt(Dot(axis,axis));
    if(sine>.000001f)axis=Scale(axis,1.f/sine);
    else {
        if(cosine>0.f){output=source;return true;}
        axis=Cross(from,std::fabs(Dot(from,source.basis.up))<.9f?source.basis.up:source.basis.forward);
        axis=Scale(axis,1.f/std::sqrt(Dot(axis,axis)));
    }
    const auto turn=[&](Vec3 vector){
        return Add(Add(Scale(vector,cosine),Scale(Cross(axis,vector),sine)),Scale(axis,(1.f-cosine)*Dot(axis,vector)));
    };
    CameraPose next=source;next.basis={turn(source.basis.forward),turn(source.basis.up),turn(source.basis.right)};
    if(!ValidatePose(next))return false;output=next;return true;
}
inline bool ValidSupport(const CameraPose& support,float units) {
    if(!ValidatePose(support,.05f)||!std::isfinite(units)||units<=0)return false;
    const auto local=Scale(support.position,1.f/units);
    const float length=std::sqrt(Dot(local,local));
    // Arms-down/resting poses point sideways/down, not forward on the gun.
    // Accept a native long-gun hold only, never synthesize a guessed anchor.
    return length>=.12f&&length<=.80f&&local.x>=.10f&&
        std::fabs(local.y)<=.30f&&std::fabs(local.z)<=.30f;
}
struct Sample {
    std::uintptr_t player=0,weapon=0;
    bool allowed=false;
    float grip=0;
    CameraPose hand[2]{};
    bool supportValid=false,actionList=false;
    CameraPose support{};
};
struct Result {
    bool active=false,captured=false,released=false,rejected=false;
    float distance=0,separation=0;
    CameraPose hand[2]{};
};
inline bool CaptureReach(const Settings& settings,const Result& result) {
    return std::isfinite(result.distance)&&result.distance<=settings.capture&&
        std::isfinite(result.separation)&&result.separation>=.12f&&result.separation<=.80f;
}
struct Gesture {
    std::uintptr_t player=0,weapon=0;
    bool active=false,armed=false,held=false,actionList=false;
    CameraPose gripSocket{};
    Vec3 gripLineLocal{};
    static constexpr Basis Identity{{0,0,1},{0,1,0},{1,0,0}};
    Basis steeringReference=Identity,lastSteering=Identity;
    bool Steer(const CameraPose& primary,Vec3 delta,CameraPose& right) const {
        const CameraPose source{Transform(primary.basis,steeringReference),primary.position};
        return AimSupport(source,gripLineLocal,delta,right);
    }
    bool Reset(){const bool was=active;*this={};return was;}
    Result Tick(const Settings& settings,const Sample& sample) {
        Result out;
        if(player!=sample.player||weapon!=sample.weapon) {
            out.released=Reset();player=sample.player;weapon=sample.weapon;
        }
        const bool valid=sample.player&&sample.weapon&&sample.allowed&&Valid(settings)&&
            sample.supportValid&&ValidSupport(sample.support,settings.units)&&
            std::isfinite(sample.grip)&&sample.grip>=0&&sample.grip<=1&&
            ValidatePose(sample.hand[0])&&ValidatePose(sample.hand[1]);
        if(!valid){out.released=active||out.released;active=armed=held=false;return out;}
        const Vec3 delta=Subtract(sample.hand[0].position,sample.hand[1].position);
        out.separation=std::sqrt(Dot(delta,delta))/settings.units;
        const auto& socket=active?gripSocket:sample.support;
        const auto& primary=sample.hand[1];
        const Vec3 foregrip=Add(primary.position,Transform(primary.basis,socket.position));
        const Vec3 offset=Subtract(sample.hand[0].position,foregrip);
        out.distance=std::sqrt(Dot(offset,offset))/settings.units;
        // A foregrip is held, independently of the inventory item's toggle
        // grab. Releasing it must restore the raw wrist immediately, including
        // inside an optical view; analog hysteresis still avoids grip jitter.
        if(sample.grip<=.25f){held=false;armed=true;out.released=active||out.released;active=false;return out;}
        const bool pressed=sample.grip>=.65f&&!held&&armed;
        if(sample.grip>=.65f){held=true;armed=false;}
        if(!active&&!pressed)return out;
        const bool inReach=std::isfinite(out.separation)&&out.separation>=.12f&&out.separation<=.80f;
        if((!inReach&&!(active&&sample.actionList))||(!active&&out.distance>settings.capture)) {
            out.released=active||out.released;out.rejected=pressed||active;active=false;return out;
        }
        if(!active) {
            // Preserve aim at pickup even when the controller is off-center.
            // This baseline lets support-hand motion steer the gun while the
            // visible hand stays on the same authored socket through animations.
            gripLineLocal=RelativeTo(primary.basis,delta);
            gripSocket=sample.support;
            steeringReference=lastSteering=Identity;
            actionList=false;
        }
        CameraPose right;
        if(sample.actionList||actionList){
            right={Transform(primary.basis,lastSteering),primary.position};
            if(!sample.actionList){
                // Resume steering at the current physical hand line with
                // the list's last aim, so closing it cannot snap the rifle.
                steeringReference=lastSteering;
                gripLineLocal=RelativeTo(right.basis,delta);
            }
        }else if(!Steer(primary,delta,right)) {
            out.released=active||out.released;out.rejected=true;active=false;return out;
        }
        actionList=sample.actionList;
        lastSteering={RelativeTo(primary.basis,right.basis.forward),RelativeTo(primary.basis,right.basis.up),
            RelativeTo(primary.basis,right.basis.right)};
        out.hand[1]=right;out.hand[0]=sample.hand[0];
        out.hand[0].position=Add(right.position,Transform(right.basis,gripSocket.position));
        out.hand[0].basis=Transform(right.basis,gripSocket.basis);
        out.captured=!active;out.active=active=true;
        return out;
    }
};
// Convert a constrained right wrist back to proper tracking-device rows.
// ControllerTarget uses the default native camera as the common reference;
// this inverse contains no game- or weapon-specific controller offsets.
inline bool DeviceRows(const CameraPose& wrist,float* rows) {
    if(!rows||!ValidatePose(wrist))return false;
    const Basis base;
    const auto tracking=[&](Vec3 v){return Vec3{Dot(v,base.right),Dot(v,base.up),-Dot(v,base.forward)};};
    const Vec3 r=tracking(Scale(wrist.basis.forward,-1.f)),u=tracking(wrist.basis.up),b=tracking(Scale(wrist.basis.right,-1.f));
    const float next[9]={r.x,r.y,r.z,u.x,u.y,u.z,b.x,b.y,b.z};
    for(unsigned i=0;i<9;++i)rows[i]=next[i];return true;
}
}

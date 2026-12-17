#pragma once
#include <cstdint>
#include "game/camera/native_camera_math.hpp"

namespace NativeHeadContact {
using namespace NativeCameraMath;
struct Volume {
    Basis basis{};
    float nearPlane=0,halfWidth=0,halfHeight=0;
};
struct Hit {
    bool hit=false;
    Vec3 point{},normal{};
};
struct Certificate {
    std::uintptr_t player=0,source=0;
    std::uint32_t recenter=0,tick=0;
    Vec3 origin{},movement{};
    Volume volume{};
    float fraction=0.f;
    bool Reusable(std::uintptr_t actor,std::uintptr_t camera,std::uint32_t reference,std::uint32_t now,
                  Vec3 base,Vec3 requested,const Volume& extent,float units)const{
        if(player!=actor||source!=camera||recenter!=reference||now-tick>24||
           extent.nearPlane!=volume.nearPlane||extent.halfWidth!=volume.halfWidth||extent.halfHeight!=volume.halfHeight)return false;
        const auto shift=Subtract(base,origin),travel=Subtract(requested,movement);
        const auto gaze=Subtract(extent.basis.forward,volume.basis.forward),up=Subtract(extent.basis.up,volume.basis.up);
        const auto tolerance=.002f*units;
        return Dot(shift,shift)<=tolerance*tolerance&&Dot(travel,travel)<=tolerance*tolerance&&
            Dot(gaze,gaze)<=.0001f&&Dot(up,up)<=.0001f;
    }
};

// Test the optical centre and the corners of the combined stereo near
// plane. Solve against the hit plane so purely tangential motion can proceed.
template<class Trace>
bool Sweep(Vec3 origin,Vec3 movement,const Volume& volume,float units,Trace trace,float& fraction){
    if(!Finite(origin)||!Finite(movement)||!ValidateBasis(volume.basis)||!std::isfinite(units)||units<=0||
       !std::isfinite(volume.nearPlane)||volume.nearPlane<=0||!std::isfinite(volume.halfWidth)||volume.halfWidth<=0||
       !std::isfinite(volume.halfHeight)||volume.halfHeight<=0)return false;
    const Vec3 forward=Scale(volume.basis.forward,volume.nearPlane);
    const Vec3 right=Scale(volume.basis.right,volume.halfWidth);
    const Vec3 up=Scale(volume.basis.up,volume.halfHeight);
    const Vec3 corners[]={Vec3{},forward,Add(forward,Add(right,up)),Add(forward,Subtract(right,up)),
        Add(forward,Subtract(up,right)),Subtract(forward,Add(right,up))};
    float allowed=1.f;
    for(const auto corner:corners){
        const auto path=Add(movement,corner);
        if(Dot(path,path)<.0001f)continue;
        Hit hit;
        if(!trace(origin,Add(origin,path),hit))return false;
        if(!hit.hit)continue;
        const float length=Dot(hit.normal,hit.normal);
        if(!Finite(hit.point)||!std::isfinite(length)||length<.9f||length>1.1f)return false;
        const float approach=-Dot(movement,hit.normal);
        if(approach<=.0001f*units)continue;
        const float distance=Dot(Subtract(Add(origin,corner),hit.point),hit.normal);
        allowed=std::min(allowed,std::clamp((distance-.012f*units)/approach,0.f,1.f));
    }
    fraction=allowed;
    return true;
}
}

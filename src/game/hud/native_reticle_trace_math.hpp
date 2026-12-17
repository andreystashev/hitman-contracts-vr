#pragma once
#include "game/camera/native_camera_math.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
namespace NativeReticleTraceMath {
using namespace NativeCameraMath;
// Contracts623D20/455940/487D64, independently reversed. BM uses a different
// COLI size/offsets and cannot be substituted here.
struct Collision {
    Vec3 origin{},delta{};
    std::uint32_t reserved[4]{};
    Vec3 point{};
    float fraction=1.f;
    std::uint32_t primitive=0,material=0,face=0,reference=0;
    float triangle[9]{};
    unsigned char enabled=1,padding[3]{};
};
static_assert(sizeof(Collision)==0x70&&offsetof(Collision,delta)==0xC&&offsetof(Collision,point)==0x28&&
    offsetof(Collision,fraction)==0x34&&offsetof(Collision,reference)==0x44&&offsetof(Collision,enabled)==0x6C,"Contracts COLI ABI");
inline bool Segment(Vec3 origin,Vec3 direction,float range,Collision& output) {
    const float length=Dot(direction,direction);
    if(!Finite(origin)||!Finite(direction)||length<.8f||length>1.2f||!std::isfinite(range)||range<.01f||range>1000000)return false;
    Collision next;next.origin=origin;next.delta=Scale(direction,range/std::sqrt(length));output=next;return true;
}
// A native false result is a genuine miss, regardless of leftover metadata.
// Static geometry can return true without a reference; never require an item.
inline bool Surface(bool nativeHit,const Collision& collision,float units,Vec3& point,float& distance) {
    if(!nativeHit||!std::isfinite(units)||units<=0||!Finite(collision.origin)||!Finite(collision.delta)||
       !Finite(collision.point)||!std::isfinite(collision.fraction)||collision.fraction<0||collision.fraction>1)return false;
    const float length2=Dot(collision.delta,collision.delta);if(!std::isfinite(length2)||length2<.0001f)return false;
    const auto relative=Subtract(collision.point,collision.origin);const float t=Dot(relative,collision.delta)/length2;
    const float tolerance=std::max(.01f*units,std::sqrt(length2)*.0001f);
    const auto expected=Add(collision.origin,Scale(collision.delta,collision.fraction));
    const auto error=Subtract(collision.point,expected);
    if(!std::isfinite(t)||t<-.0001f||t>1.0001f||Dot(error,error)>tolerance*tolerance)return false;
    const float d=std::sqrt(Dot(relative,relative));if(!std::isfinite(d))return false;
    point=collision.point;distance=d;return true;
}
}

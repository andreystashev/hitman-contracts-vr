#pragma once
#include "game/camera/native_camera_math.hpp"
#include <cstdint>
#include <cstddef>

namespace NativeReticle {
using namespace NativeCameraMath;
struct Sprite {
    Vec3 position{};
    // Native58A610 and captured original SpriteData use ascending V bounds:
    // +0C=u0, +10=u1, +14=v0, +18=v1 (top row: 0, .5).
    float u0=0,u1=0,v0=0,v1=0,width=0,height=0;
    std::uint32_t color=0;
};
static_assert(sizeof(Sprite)==40&&offsetof(Sprite,u0)==12&&offsetof(Sprite,v0)==20&&
    offsetof(Sprite,v1)==24&&offsetof(Sprite,width)==28,"Native HUD SpriteData ABI");
inline bool Atlas(int mode,Sprite& sprite) {
    if(mode<1||mode>8)return false;
    const unsigned icon=static_cast<unsigned>(mode-1);
    sprite.u0=float(icon%4)*.25f;sprite.u1=sprite.u0+.25f;
    sprite.v0=icon<4?0.f:.5f;sprite.v1=sprite.v0+.5f;return true;
}
inline bool Valid(const Sprite& sprite) {
    return Finite(sprite.position)&&std::isfinite(sprite.u0)&&std::isfinite(sprite.u1)&&
        std::isfinite(sprite.v0)&&std::isfinite(sprite.v1)&&sprite.u0>=0&&sprite.u1<=1&&sprite.u1>sprite.u0&&
        sprite.v0>=0&&sprite.v1<=1&&sprite.v1>sprite.v0&&std::isfinite(sprite.width)&&std::isfinite(sprite.height)&&
        sprite.width>0&&sprite.width<20&&sprite.height>0&&sprite.height<20;
}
// Native D3D8 SpriteData is ordinary camera-space XYZ (5D82DB..8351), not
// already projected screen coordinates. Invert the EXACT tracked GPU matrix:
// its asymmetric offset must be applied once, by the later GPU projection.
// The legacy native623BF0 inverse uses symmetric CPU pers/scale and cannot
// invert an off-axis stereo projection. The caller chooses a real surface or
// explicitly uses the finite direction fallback.
inline bool PlaceWorld(Vec3 world,const CameraPose& eye,const float projection[16],
                  float units,float depth,float pers,float scaleY,
                  const Sprite& original,int mode,Sprite& output,Vec3* projected=nullptr) {
    if(!Finite(world)||!ValidatePose(eye)||!projection||!Valid(original)||!std::isfinite(units)||units<=0||
       !std::isfinite(depth)||depth<1||depth>100||!std::isfinite(pers)||pers<.01f||pers>100||
       !std::isfinite(scaleY)||scaleY<.01f||scaleY>100)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return false;
    if(std::fabs(projection[11]-1)>.001f||std::fabs(projection[15])>.001f||
       projection[0]<=.001f||projection[5]<=.001f)return false;
    const Vec3 relative=Subtract(world,eye.position);
    const float z=Dot(relative,eye.basis.forward);
    if(!std::isfinite(z)||z<.1f*units)return false;
    const float x=Dot(relative,eye.basis.right)*projection[0]/z+projection[8];
    const float y=Dot(relative,eye.basis.up)*projection[5]/z+projection[9];
    if(!std::isfinite(x)||!std::isfinite(y)||std::fabs(x)>1.1f||std::fabs(y)>1.1f)return false;
    // The HUD can draw before the game first calls its atlas-mode setter.
    // Until then the initialized native sprite already has usable stock UVs.
    Sprite next=original;
    if(mode&&!Atlas(mode,next))return false;
    next.position={(x-projection[8])*depth/projection[0],(y-projection[9])*depth/projection[5],0};
    if(!Valid(next))return false;
    output=next;if(projected)*projected={x,y,z};return true;
}
inline bool Place(Vec3 muzzle,Vec3 direction,const CameraPose& eye,const float projection[16],
                  float units,float distance,float depth,float pers,float scaleY,
                  const Sprite& original,int mode,Sprite& output,Vec3* projected=nullptr) {
    if(!Finite(muzzle)||!Finite(direction)||!std::isfinite(units)||units<=0||
       !std::isfinite(distance)||distance<.25f||distance>20)return false;
    const float length2=Dot(direction,direction);if(length2<.8f||length2>1.2f)return false;
    return PlaceWorld(Add(muzzle,Scale(direction,distance*units/std::sqrt(length2))),eye,projection,units,depth,pers,scaleY,original,mode,output,projected);
}
}

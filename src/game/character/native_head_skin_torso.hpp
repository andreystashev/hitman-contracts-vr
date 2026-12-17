#pragma once
#include "native_head_skin_math.hpp"
#include <algorithm>
#include <initializer_list>

// Native FPS animation pitches the chest toward the mouse-controlled view.
// VR has independent head pitch. Correct only private GPU matrices; original
// bones, arm/hand palettes, attachments and eye anchors remain unchanged.
namespace NativeHeadSkinTorso {
using namespace NativeHeadSkinMath;
inline Vec3 Transform(const Matrix& m,Vec3 v) {
    return {m.values[0]*v.x+m.values[1]*v.y+m.values[2]*v.z,
            m.values[4]*v.x+m.values[5]*v.y+m.values[6]*v.z,
            m.values[8]*v.x+m.values[9]*v.y+m.values[10]*v.z};
}
inline bool LeanSideways(Matrix* palette,unsigned count,const Definition* definitions,unsigned spine,unsigned upper,unsigned neck,
                        Vec3 pivot,Vec3& neckTarget,float sidewaysOffset,float units) {
    if(!palette||!definitions||spine==0||spine>=upper||upper>=neck||neck>=count||count>MaximumBones||
       definitions[upper].parent!=spine||definitions[neck].parent!=upper||
       std::memcmp(definitions[spine].name,"SPINE",6)||std::memcmp(definitions[upper].name,"SPINE_1",8)||
       !Finite(pivot)||!Finite(neckTarget)||!std::isfinite(sidewaysOffset)||!std::isfinite(units)||units<=0)return false;
    if(std::fabs(sidewaysOffset)<.004f*units)return false;
    const auto from=Subtract(neckTarget,pivot);
    const float height=from.y;
    if(height<.20f*units||height>.9f*units)return false;
    const float halfRoll=-.5f*std::clamp(std::atan2(sidewaysOffset,height),-.17f,.17f);
    const Quat rotation{0.f,0.f,std::sin(halfRoll),std::cos(halfRoll)};
    const NativeRigMath::Bone original{{{0,0,1},{0,1,0},{1,0,0}},pivot};
    const NativeRigMath::Bone bent{{Rotate(rotation,{0,0,1}),Rotate(rotation,{0,1,0}),Rotate(rotation,{1,0,0})},pivot};
    const unsigned indices[]={spine,upper,neck};
    Matrix privateSkin[3];
    for(unsigned i=0;i<3;++i){
        privateSkin[i]=palette[indices[i]];
        if(!Repose(privateSkin[i],original,bent))return false;
    }
    for(unsigned i=0;i<3;++i)palette[indices[i]]=privateSkin[i];
    neckTarget=Add(pivot,Rotate(rotation,from));
    return true;
}
inline bool Upright(Matrix* palette,unsigned count,const Definition* definitions,
                    unsigned upper,unsigned neck,Vec3 pivot,float& angle) {
    if(!palette||!definitions||count>MaximumBones||upper==0||upper>=count||neck>=count||
       definitions[neck].parent!=upper||std::memcmp(definitions[upper].name,"SPINE_1",8)||
       std::memcmp(definitions[neck].name,"NECK",5)||!Finite(pivot))return false;
    const Matrix source=palette[upper];
    // Skin rotations are proper Cartesian matrices, unlike cumulative F/U/R.
    // Reject scale/shear instead of undoing an outfit's deliberate shape.
    const Vec3 x={source.values[0],source.values[4],source.values[8]};
    const Vec3 y={source.values[1],source.values[5],source.values[9]};
    const Vec3 z={source.values[2],source.values[6],source.values[10]};
    for(Vec3 axis:{x,y,z})if(!Finite(axis)||std::fabs(Dot(axis,axis)-1)>.025f)return false;
    if(std::fabs(Dot(x,y))>.025f||std::fabs(Dot(x,z))>.025f||std::fabs(Dot(y,z))>.025f||
       Dot(Cross(x,y),z)<.975f)return false;
    const float horizontal=std::hypot(z.x,z.z);
    if(horizontal<.01f)return false;
    const float s=z.x/horizontal,c=z.z/horizontal;
    const Matrix yaw={{c,0,s,0,0,1,0,0,-s,0,c,0}};
    Matrix correction;
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)
        for(unsigned k=0;k<3;++k)correction.values[row*4+col]+=yaw.values[row*4+k]*source.values[col*4+k];
    const float cosine=std::clamp((correction.values[0]+correction.values[5]+correction.values[10]-1)*.5f,-1.f,1.f);
    const float requested=std::acos(cosine);
    if(!std::isfinite(requested))return false;
    const float nextAngle=std::min(requested,.61f);
    // A hard rejection at35 degrees made the entire chest jump back to its
    // native bent pose on one eye while the other eye retained correction.
    // Saturate the SAME rigid correction continuously instead. Authored action
    // cameras already bypass this filter; no original bone is modified.
    if(requested>.61f) {
        const float denominator=2.f*std::sin(requested);
        if(std::fabs(denominator)<.001f)return false;
        const Vec3 axis={(correction.values[9]-correction.values[6])/denominator,
            (correction.values[2]-correction.values[8])/denominator,
            (correction.values[4]-correction.values[1])/denominator};
        const float c0=std::cos(nextAngle),s0=std::sin(nextAngle),t=1-c0;
        correction={{t*axis.x*axis.x+c0,t*axis.x*axis.y-s0*axis.z,t*axis.x*axis.z+s0*axis.y,0,
            t*axis.x*axis.y+s0*axis.z,t*axis.y*axis.y+c0,t*axis.y*axis.z-s0*axis.x,0,
            t*axis.x*axis.z-s0*axis.y,t*axis.y*axis.z+s0*axis.x,t*axis.z*axis.z+c0,0}};
    }
    Matrix next[2];const unsigned selected[2]={upper,neck};
    for(unsigned at=0;at<2;++at) {
        const Matrix& old=palette[selected[at]];
        for(float value:old.values)if(!std::isfinite(value))return false;
        for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)
            for(unsigned k=0;k<3;++k)next[at].values[row*4+col]+=correction.values[row*4+k]*old.values[k*4+col];
        const Vec3 oldTranslation={old.values[3],old.values[7],old.values[11]};
        const Vec3 translated=Add(pivot,Transform(correction,Subtract(oldTranslation,pivot)));
        next[at].values[3]=translated.x;next[at].values[7]=translated.y;next[at].values[11]=translated.z;
    }
    // Shared rigid correction at a fixed neck preserves its weighted collar.
    palette[upper]=next[0];palette[neck]=next[1];angle=nextAngle;return true;
}
}

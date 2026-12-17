#pragma once
#include "native_rig_math.hpp"
#include "native_hand_geometry.hpp"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <algorithm>

// Validate the original finger chains before changing or publishing poses
// from the same cumulative bone array used to skin the player.
namespace NativeRigFingers {
using namespace NativeCameraMath;
using NativeRigMath::Bone;
struct Definition {
    std::uint32_t prefix[3],parent,data[3];
    char name[20];
};
static_assert(sizeof(Definition)==48&&offsetof(Definition,name)==28,"Native bone definition ABI");
inline bool Named(const Definition& definition,const char* expected) {
    const auto bytes=std::strlen(expected)+1;
    return bytes<=sizeof(definition.name)&&!std::memcmp(definition.name,expected,bytes);
}
// fingers[thumb/index/middle/ring/pinky][base/second/third native joint].
// Positions and bases are in world space, matching the wrist and skin palette.
// A primitive with a different skeleton leaves the output untouched.
inline bool Capture(const CameraPose& root,const Bone* bones,const Definition* definitions,
                    const std::uint8_t* lookup,unsigned count,unsigned wrist,unsigned side,
                    CameraPose (&output)[5][3]) {
    if(!bones||!definitions||!lookup||side>1||count<1||count>NativeRigMath::MaximumBones||
       wrist>=count||lookup[side?0x15:0x11]!=wrist||!ValidatePose(root,.05f)||
       !Named(definitions[wrist],side?"RIGHT_HAND":"LEFT_HAND"))return false;
    CameraPose next[5][3];
    const unsigned firstId=side?0x1F:0x2E;
    for(unsigned finger=0;finger<5;++finger) {
        unsigned parent=wrist;
        for(unsigned segment=0;segment<3;++segment) {
            const unsigned index=lookup[firstId+finger*3+segment];
            char name[20];
            const char* suffix=segment==0?"":segment==1?"_1":"_2";
            std::snprintf(name,sizeof(name),"%s_FINGER_%u%s",side?"RIGHT":"LEFT",finger,suffix);
            if(index>=count||index<=parent||definitions[index].parent!=parent||
               !Named(definitions[index],name)||!ValidatePose({bones[index].basis,bones[index].position},.05f))return false;
            next[finger][segment]=NativeRigMath::ToWorld(root,bones[index]);
            if(!ValidatePose(next[finger][segment],.05f))return false;
            parent=index;
        }
    }
    std::memcpy(output,next,sizeof(next));return true;
}

inline bool PoseFreeHand(Bone* bones,const std::uint32_t* parents,const Definition* definitions,
                         const std::uint8_t* lookup,unsigned count,unsigned wrist,unsigned side,float grip,float trigger) {
    NativeHandGeometry::Shape shape;
    CameraPose checked[5][3];
    if(!parents||!NativeHandGeometry::Fallback(side,grip,trigger,shape)||
       !Capture(CameraPose{},bones,definitions,lookup,count,wrist,side,checked))return false;
    const auto& basis=bones[wrist].basis;
    const unsigned first=side?0x1F:0x2E;
    for(unsigned finger=0;finger<5;++finger)for(unsigned segment=0;segment<3;++segment){
        const auto index=first+finger*3+segment;
        const auto bone=lookup[index];
        const auto point=bones[bone].position;
        const auto current=segment<2?Subtract(bones[lookup[index+1]].position,point):bones[bone].basis.right;
        const auto& joints=shape.finger[finger].joint;
        const auto aim=NativeRigMath::Transform(basis,Subtract(joints[segment+1],joints[segment]));
        Quat turn;
        if(NativeRigMath::Align(current,aim,turn))
            NativeRigMath::RotateTree(bones,parents,count,bone,point,turn);
    }
    return true;
}

inline bool PoseTrigger(Bone* bones,const std::uint32_t* parents,const Definition* definitions,
                        const std::uint8_t* lookup,unsigned count,unsigned wrist,unsigned side,float trigger) {
    if(!parents||!std::isfinite(trigger)||trigger<=.08f)return false;
    CameraPose checked[5][3];
    if(!Capture(CameraPose{},bones,definitions,lookup,count,wrist,side,checked))return false;
    const float pressure=std::clamp((trigger-.08f)/.92f,0.f,1.f);
    constexpr float bend[3]={.14f,.24f,.14f};
    const unsigned index=(side?0x1F:0x2E)+3;
    const Vec3 axis=bones[wrist].basis.up;
    for(unsigned segment=0;segment<3;++segment){
        const unsigned bone=lookup[index+segment];
        const float angle=.5f*pressure*bend[segment],s=-std::sin(angle);
        NativeRigMath::RotateTree(bones,parents,count,bone,bones[bone].position,{axis.x*s,axis.y*s,axis.z*s,std::cos(angle)});
    }
    return true;
}

template<class Target>
inline bool Wrap(Bone* bones,const std::uint32_t* parents,const Definition* definitions,
                 const std::uint8_t* lookup,unsigned count,unsigned wrist,unsigned side,float units,float curl,Target targetFor) {
    const auto& hand=bones[wrist];
    const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{}};
    CameraPose original[5][3];
    if(!Capture(identity,bones,definitions,lookup,count,wrist,side,original))return false;
    const unsigned firstId=side?0x1F:0x2E;
    const CameraPose wristPose{hand.basis,hand.position};
    for(unsigned finger=0;finger<5;++finger){
        const auto base=NativeHandGeometry::LocalPoint(wristPose,original[finger][0].position,units);
        for(unsigned segment=0;segment<3;++segment){
            const auto bone=lookup[firstId+finger*3+segment];
            const auto point=bones[bone].position;
            const auto local=NativeHandGeometry::LocalPoint(wristPose,point,units);
            const auto target=targetFor(finger,segment,base,local);
            const auto aim=Add(hand.position,NativeRigMath::Transform(hand.basis,Scale(target,units)));
            const auto current=segment<2?Subtract(bones[lookup[firstId+finger*3+segment+1]].position,point):bones[bone].basis.right;
            Vec3 from{},to{};
            Quat turn{};
            if(NativeArmMath::Unit(current,from)&&NativeArmMath::Unit(Subtract(aim,point),to)&&
               NativeRigMath::Align(from,PhysicalReload::Blend(from,to,curl),turn))
                NativeRigMath::RotateTree(bones,parents,count,bone,point,turn);
        }
    }
    return true;
}
inline bool WrapMagazine(Bone* bones,const std::uint32_t* parents,const Definition* definitions,
                         const std::uint8_t* lookup,unsigned count,unsigned wrist,unsigned side,float units,
                         const PhysicalReload::MagazineShape& shape,float curl,bool pinch=false) {
    return Wrap(bones,parents,definitions,lookup,count,wrist,side,units,curl,
        [&](unsigned finger,unsigned segment,Vec3 base,Vec3){
            return pinch?NativeHandGeometry::RoundJointTarget(side,finger,segment,base):
                NativeHandGeometry::MagazineJointTarget(side,finger,segment,shape,base);
        });
}
inline bool WrapAmmo(Bone* bones,const std::uint32_t* parents,const Definition* definitions,
                     const std::uint8_t* lookup,unsigned count,unsigned wrist,unsigned side,float units,
                     const NativeHandGeometry::AmmoBox& box) {
    return Wrap(bones,parents,definitions,lookup,count,wrist,side,units,1.f,
        [&](unsigned finger,unsigned segment,Vec3 base,Vec3 current){
            return NativeHandGeometry::AmmoJointTarget(side,finger,segment,box,base,current);
        });
}
} // namespace NativeRigFingers

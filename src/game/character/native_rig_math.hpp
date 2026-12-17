#pragma once
#include "native_arm_math.hpp"
#include <array>
#include <cstring>

namespace NativeRigMath {
using namespace NativeCameraMath;
struct Bone {Basis basis{};Vec3 position{};};
static_assert(sizeof(Bone)==48,"Native cumulative bone stride");
constexpr unsigned MaximumBones=128;
inline Vec3 Transform(const Basis& basis,Vec3 point) {
    return Add(Add(Scale(basis.right,point.x),Scale(basis.up,point.y)),Scale(basis.forward,point.z));
}
inline Vec3 Inverse(const Basis& basis,Vec3 point) {
    return {Dot(point,basis.right),Dot(point,basis.up),Dot(point,basis.forward)};
}
inline CameraPose ToModel(const CameraPose& root,const CameraPose& world) {
    CameraPose result;
    result.position=Inverse(root.basis,Subtract(world.position,root.position));
    result.basis={Inverse(root.basis,world.basis.forward),Inverse(root.basis,world.basis.up),Inverse(root.basis,world.basis.right)};
    return result;
}
inline CameraPose ToWorld(const CameraPose& root,const Bone& bone) {
    CameraPose result;
    result.position=Add(root.position,Transform(root.basis,bone.position));
    result.basis={Transform(root.basis,bone.basis.forward),Transform(root.basis,bone.basis.up),Transform(root.basis,bone.basis.right)};
    return result;
}
inline bool Align(Vec3 from,Vec3 to,Quat& rotation) {
    Vec3 a,b;
    if(!NativeArmMath::Unit(from,a)||!NativeArmMath::Unit(to,b))return false;
    const float dot=std::clamp(Dot(a,b),-1.f,1.f);
    if(dot<-.99999f) {
        Vec3 axis=Cross(a,std::fabs(a.x)<.8f?Vec3{1,0,0}:Vec3{0,1,0});
        if(!NativeArmMath::Unit(axis,axis))return false;
        rotation={axis.x,axis.y,axis.z,0};return true;
    }
    const Vec3 cross=Cross(a,b);
    const float w=1.f+dot,length=std::sqrt(Dot(cross,cross)+w*w);
    if(!std::isfinite(length)||length<1e-7f)return false;
    rotation={cross.x/length,cross.y/length,cross.z/length,w/length};return true;
}
inline bool Descendant(unsigned index,unsigned ancestor,const std::uint32_t* parents) {
    while(index>ancestor)index=parents[index];return index==ancestor;
}
inline void RotateTree(Bone* bones,const std::uint32_t* parents,unsigned count,unsigned ancestor,Vec3 pivot,Quat rotation) {
    for(unsigned i=ancestor;i<count;++i)if(Descendant(i,ancestor,parents)) {
        auto& bone=bones[i];
        bone.position=Add(pivot,Rotate(rotation,Subtract(bone.position,pivot)));
        bone.basis={Rotate(rotation,bone.basis.forward),Rotate(rotation,bone.basis.up),Rotate(rotation,bone.basis.right)};
    }
}
inline void RebaseWrist(Bone* bones,const std::uint32_t* parents,unsigned count,unsigned wrist,const Bone& target) {
    const Bone source=bones[wrist];
    const auto direction=[&](Vec3 v){return Transform(target.basis,Inverse(source.basis,v));};
    for(unsigned i=wrist;i<count;++i)if(Descendant(i,wrist,parents)) {
        auto& bone=bones[i];
        bone.position=Add(target.position,direction(Subtract(bone.position,source.position)));
        bone.basis={direction(bone.basis.forward),direction(bone.basis.up),direction(bone.basis.right)};
    }
    bones[wrist]=target;
}
// Let the first-person shoulder follow a controller beyond the suit's
// reach instead of dragging the hand back as the body animates. The limb
// keeps its original lengths and the offset is bounded to the shoulder.
inline Vec3 FollowReach(Vec3 shoulder,Vec3 target,float reach,float maximumShift) {
    const auto delta=Subtract(target,shoulder);
    const float distance=NativeArmMath::Length(delta);
    if(!std::isfinite(distance)||!std::isfinite(reach)||!std::isfinite(maximumShift)||reach<=0.f||
       maximumShift<=0.f||distance<=reach*.96f)return shoulder;
    const float shift=std::min(distance-reach*.96f,maximumShift);
    return Add(shoulder,Scale(delta,shift/distance));
}
// Transfer the outfit's neutral arm pose through the same live torso
// joint. Neither slowing down nor a very close wrist can pull the shoulder
// away from its socket. Finger animation is preserved in wrist space.
inline Bone AttachRestBone(const Bone& restTorso,const Bone& liveTorso,const Bone& restBone){
    const auto direction=[&](Vec3 axis){return Transform(liveTorso.basis,Inverse(restTorso.basis,axis));};
    return {{direction(restBone.basis.forward),direction(restBone.basis.up),direction(restBone.basis.right)},
        Add(liveTorso.position,direction(Subtract(restBone.position,restTorso.position)))};
}
inline void SetArmRest(Bone* bones,const Bone* rest,const std::uint32_t* parents,unsigned count,
                       unsigned torso,unsigned clavicle,unsigned upper,unsigned lower,unsigned wrist){
    const auto liveTorso=bones[torso];
    const auto attach=[&](unsigned bone){return AttachRestBone(rest[torso],liveTorso,rest[bone]);};
    if(clavicle!=torso)bones[clavicle]=attach(clavicle);
    bones[upper]=attach(upper);
    bones[lower]=attach(lower);
    RebaseWrist(bones,parents,count,wrist,attach(wrist));
}
// At full reach the clavicle can rotate slightly in its socket. Both
// segments remain rigid and the shoulder never slides off its parent.
inline void ReachWithClavicle(Bone* bones,const std::uint32_t* parents,unsigned count,
                              unsigned clavicle,unsigned upper,Vec3 wrist,float reach,float maximumAngle){
    const auto pivot=bones[clavicle].position;
    const auto neutral=Subtract(bones[upper].position,pivot);
    const auto delta=Subtract(wrist,bones[upper].position);
    const auto distance=NativeArmMath::Length(delta);
    if(!std::isfinite(distance)||distance<=reach*.98f)return;
    Vec3 start,goal,axis;
    if(!NativeArmMath::Unit(neutral,start)||
       !NativeArmMath::Unit(Add(neutral,Scale(delta,(distance-reach*.98f)/distance)),goal)||
       !NativeArmMath::Unit(Cross(start,goal),axis))return;
    const float heading=std::acos(std::clamp(Dot(start,goal),-1.f,1.f));
    const float half=.5f*std::min(heading,maximumAngle);
    const auto turn=Scale(axis,std::sin(half));
    RotateTree(bones,parents,count,clavicle,pivot,{turn.x,turn.y,turn.z,std::cos(half)});
}
struct Result {NativeArmMath::Joints joints{};bool clamped=false;};
// Input/output may alias. Only the actual arm subtree is changed; fingertips
// retain their animation-local pose while following the absolute tracked wrist.
// Failure leaves output untouched, including invalid parents or wrist bases.
inline bool SolveArm(const Bone* input,const std::uint32_t* parents,unsigned count,
                     unsigned upper,unsigned lower,unsigned wrist,const CameraPose& target,
                     Vec3 pole,Bone* output,Result& result,float minimumReach=0.f) {
    if(!input||!parents||!output||count<2||count>MaximumBones||upper==0||upper>=lower||lower>=wrist||wrist>=count||
       parents[lower]!=upper||parents[wrist]!=lower||!ValidatePose(target,.05f))return false;
    for(unsigned i=1;i<count;++i)if(parents[i]>=i)return false;
    for(unsigned i=upper;i<count;++i)if(Descendant(i,upper,parents))
        if(!ValidatePose({input[i].basis,input[i].position},.05f))return false;
    NativeArmMath::Joints animated{input[upper].position,input[lower].position,input[wrist].position},solved;
    bool clamped=false;
    if(!NativeArmMath::Solve(animated,target.position,pole,solved,&clamped,minimumReach))return false;
    std::array<Bone,MaximumBones> next;
    std::memcpy(next.data(),input,count*sizeof(Bone));
    Quat rotateUpper,rotateLower;
    if(!Align(Subtract(animated.elbow,animated.shoulder),Subtract(solved.elbow,solved.shoulder),rotateUpper))return false;
    RotateTree(next.data(),parents,count,upper,animated.shoulder,rotateUpper);
    if(!Align(Subtract(next[wrist].position,next[lower].position),Subtract(solved.wrist,solved.elbow),rotateLower))return false;
    RotateTree(next.data(),parents,count,lower,next[lower].position,rotateLower);
    RebaseWrist(next.data(),parents,count,wrist,{target.basis,solved.wrist});
    next[upper].position=solved.shoulder;next[lower].position=solved.elbow;
    for(unsigned i=upper;i<count;++i)if(Descendant(i,upper,parents))
        if(!ValidatePose({next[i].basis,next[i].position},.05f))return false;
    std::memcpy(output,next.data(),count*sizeof(Bone));result={solved,clamped};return true;
}
} // namespace NativeRigMath

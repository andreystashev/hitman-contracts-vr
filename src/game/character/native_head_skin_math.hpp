#pragma once
#include "native_rig_math.hpp"
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace NativeHeadSkinMath {
using namespace NativeCameraMath;
constexpr unsigned MaximumBones=128;
struct Definition {
    std::uint32_t prefix[3],parent,data[3];
    char name[20];
};
struct Matrix {float values[12]{};};
static_assert(sizeof(Definition)==48&&offsetof(Definition,name)==28,"Contracts bone definition ABI");
static_assert(sizeof(Matrix)==48,"Contracts skin palette stride");
// Convert a bind-corrected model-space matrix between two cumulative poses.
inline bool Repose(Matrix& matrix,const NativeRigMath::Bone& from,const NativeRigMath::Bone& to) {
    if(!ValidatePose({from.basis,from.position},.05f)||!ValidatePose({to.basis,to.position},.05f))return false;
    for(float value:matrix.values)if(!std::isfinite(value))return false;
    const auto direction=[&](Vec3 point){
        return NativeRigMath::Transform(to.basis,NativeRigMath::Inverse(from.basis,point));
    };
    for(unsigned column=0;column<4;++column){
        Vec3 value{matrix.values[column],matrix.values[4+column],matrix.values[8+column]};
        value=column==3?Add(to.position,direction(Subtract(value,from.position))):direction(value);
        matrix.values[column]=value.x;matrix.values[4+column]=value.y;matrix.values[8+column]=value.z;
    }
    return true;
}

inline bool HeadMask(const Definition* definitions,unsigned count,unsigned head,bool (&output)[MaximumBones]) {
    if(!definitions||!count||count>MaximumBones||head==0||head>=count||
       std::memcmp(definitions[head].name,"HEAD",5))return false;
    bool next[MaximumBones]{};
    for(unsigned i=1;i<count;++i) {
        if(definitions[i].parent>=i)return false;
        next[i]=i==head||next[definitions[i].parent];
    }
    std::memcpy(output,next,sizeof(next));return true;
}
// Face triangles can mix HEAD descendants with their direct NECK parent.
// Collapsing HEAD alone leaves real skin triangles which cross one eye's near
// plane during running. Include only the named NECK matrix itself, never its
// other descendants: shoulder/arm matrices stay exact even in a rig parented
// beneath NECK. The complete native palette is retained for auxiliary views.
inline float NeckVisibility(float downwardPitch) {
    // Blend between the face mask at level and the authored collar below it.
    const float weight=std::clamp((downwardPitch-.28f)/.29f,0.f,1.f);
    return weight*weight*(3.f-2.f*weight);
}
inline bool NearHeadMask(const Definition* definitions,unsigned count,unsigned head,unsigned neck,
                         bool (&output)[MaximumBones]) {
    bool next[MaximumBones]{};
    if(!HeadMask(definitions,count,head,next)||neck==0||neck>=head||
       definitions[head].parent!=neck||std::memcmp(definitions[neck].name,"NECK",5))return false;
    next[neck]=true;std::memcpy(output,next,sizeof(next));return true;
}
// HEAD and NECK are IDs resolved by the primitive lookup, not fixed indices.
// Keep the transition at its anatomical parent in the SAME cumulative model
// pose used to build the native palette. The original bones remain read-only.
inline bool NeckTarget(const Definition* definitions,unsigned count,unsigned head,unsigned neck,
                       const CameraPose& posedHead,const CameraPose& posedNeck,Vec3& output) {
    if(!definitions||!count||count>MaximumBones||head>=count||neck==0||neck>=head||
       definitions[head].parent!=neck||std::memcmp(definitions[head].name,"HEAD",5)||
       std::memcmp(definitions[neck].name,"NECK",5)||
       !ValidatePose(posedHead,.05f)||!ValidatePose(posedNeck,.05f))return false;
    const Vec3 offset=Subtract(posedHead.position,posedNeck.position);
    const float length2=Dot(offset,offset);
    // Retail human anatomy uses centimetres. Broad posture bounds accept
    // standing/crouched/leaning poses while rejecting a world-space pointer
    // or corrupt bone position mistaken for cumulative model coordinates.
    if(length2<.25f||length2>40.f*40.f||posedNeck.position.y< -25.f||posedNeck.position.y>250.f||
       std::hypot(posedNeck.position.x,posedNeck.position.z)>150.f)return false;
    output=posedNeck.position;return true;
}
// The native GPU palette is bind-corrected MODEL space (verified by applying
// it to authored bind vertices). It is not the cumulative F/U/R bone array.
// The face collapses at the posed neck. Preserve the native collar matrix
// when it is fully visible and blend only its mixed weights at intermediate pitch.
inline bool CopyWithoutHead(const Matrix* input,unsigned count,const bool* mask,Vec3 modelTarget,
                            Matrix* output,unsigned& hidden,unsigned neck=MaximumBones,float neckVisibility=0.f) {
    if(!input||!mask||!output||!count||count>MaximumBones||!Finite(modelTarget))return false;
    unsigned found=0;
    for(unsigned i=0;i<count;++i) {
        if(mask[i])++found;
        for(float value:input[i].values)if(!std::isfinite(value))return false;
    }
    if(!found)return false;
    std::memmove(output,input,count*sizeof(Matrix));
    for(unsigned i=0;i<count;++i)if(mask[i]) {
        const float keep=i==neck?neckVisibility:0.f;
        if(keep==1.f)continue;
        if(keep==0.f){
            output[i]={};
            output[i].values[3]=modelTarget.x;output[i].values[7]=modelTarget.y;output[i].values[11]=modelTarget.z;
            continue;
        }
        for(float& value:output[i].values)value*=keep;
        output[i].values[3]+=modelTarget.x*(1.f-keep);
        output[i].values[7]+=modelTarget.y*(1.f-keep);
        output[i].values[11]+=modelTarget.z*(1.f-keep);
    }
    hidden=found;return true;
}
} // namespace NativeHeadSkinMath

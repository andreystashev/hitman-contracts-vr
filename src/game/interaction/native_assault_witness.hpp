#pragma once
#include "game/camera/native_camera_math.hpp"
#include <array>
#include <cstdint>
#include <cstddef>

namespace NativeAssaultWitness {
using namespace NativeCameraMath;
constexpr unsigned Capacity=200;
// TrackLinkObjects::Msg_CheckVisibleTo (495BE0) uses a pair of bits for
// each object in each observer row. Both registration and visibility must be set.
#pragma pack(push,1)
struct Seer {
    std::uint32_t reference=0;
    float range=0.f,horizontalCosine=0.f;
    unsigned char detail[20]{};
    std::array<unsigned char,50> objects{};
    bool Sees(unsigned index)const{
        return index<Capacity&&((objects[index/4]>>(2*(index%4)))&3u)==3u;
    }
};
#pragma pack(pop)
static_assert(sizeof(Seer)==82&&offsetof(Seer,objects)==0x20);
struct ObjectSlot {std::uint32_t reference=0,tracked=0;};
inline unsigned Find(const std::array<ObjectSlot,Capacity>& objects,std::uint32_t reference){
    for(unsigned i=0;i<objects.size();++i)if(reference&&objects[i].reference==reference)return i;
    return Capacity;
}
struct Seen {
    std::uintptr_t scene=0;
    std::array<std::uint32_t,Capacity> observers{};
    unsigned count=0;

    bool Has(std::uint32_t reference)const {
        const auto end=observers.begin()+count;
        return std::find(observers.begin(),end,reference)!=end;
    }
};
// Native SendHelpRequest, also sent by ZActionArbiter when an NPC is under attack.
struct HelpRequest {
    static constexpr std::uint32_t UnderAttack=4;
    Vec3 position;
    std::uint32_t kind,threat,threatSuit,reporter;
};
static_assert(sizeof(HelpRequest)==0x1C&&offsetof(HelpRequest,reporter)==0x18);
// GuardArbiter_if::SetArbiterTarget takes the live witness, target and suit.
struct ArbiterTarget {std::uint32_t witness,target,threatSuit;};
static_assert(sizeof(ArbiterTarget)==12);
// Native Arbiter::ReportNewTarget payload passed to guard scripts.
struct TargetNotice {std::uint32_t threat,threatSuit;};
static_assert(sizeof(TargetNotice)==8);
inline bool InView(Vec3 eye,Vec3 forward,Vec3 contact,float range,float horizontalCosine){
    auto offset=Subtract(contact,eye);
    const float length=std::sqrt(Dot(offset,offset));
    if(!Finite(eye)||!Finite(forward)||!Finite(contact)||!std::isfinite(length)||!std::isfinite(range)||
       !std::isfinite(horizontalCosine)||range<=0.f||length>.98f*range)return false;
    const float horizontal=std::hypot(offset.x,offset.z),heading=std::hypot(forward.x,forward.z);
    if(horizontal<=.01f||heading<=.01f)return false;
    return (offset.x*forward.x+offset.z*forward.z)>=
        std::clamp(horizontalCosine,-.3f,.98f)*horizontal*heading&&std::fabs(offset.y)<=horizontal*1.15f;
}
}

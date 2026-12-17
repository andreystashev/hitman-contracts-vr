#pragma once

#include "game/character/native_body.hpp"
#include "game/interaction/native_assault_witness.hpp"
#include "game/core/native_reference.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include <windows.h>
#include <cstddef>

namespace NativeThrownHit {
using namespace NativeCameraMath;

// Glacier's rifle-strike callback at 539110 delivers this packed MSG_DAMAGE.
// The target receives the contact position and then the strike direction.
#pragma pack(push,1)
struct Damage {
    std::uint32_t type=2,location=0;
    Vec3 point{},direction{};
    std::uint8_t flags=0;
    float strength=0;
    std::uint32_t auxiliary=0,attacker=0,reserved=0;
};
#pragma pack(pop)
static_assert(sizeof(Damage)==0x31&&offsetof(Damage,point)==0x08&&offsetof(Damage,direction)==0x14&&
              offsetof(Damage,strength)==0x21&&offsetof(Damage,attacker)==0x29);

inline Damage MakeDamage(Vec3 direction,Vec3 point,std::uint32_t attacker) {
    Damage damage;
    damage.strength=22.f;
    damage.direction=direction;
    damage.point=point;
    damage.attacker=attacker;
    return damage;
}
inline float EnterBody(Vec3 from,Vec3 to,Vec3 center,float radius,float vertical){
    const auto fit=[=](Vec3 point){return Vec3{point.x/radius,point.y/vertical,point.z/radius};};
    const auto offset=fit(Subtract(from,center));
    const auto delta=fit(Subtract(to,from));
    const float c=Dot(offset,offset)-1.f;
    if(c<=0.f)return 0.f;
    const float a=Dot(delta,delta),b=Dot(offset,delta);
    const float discriminant=b*b-a*c;
    if(a<=.00001f||b>=0.f||discriminant<0.f)return INFINITY;
    const float entry=(-b-std::sqrt(discriminant))/a;
    return entry>=0.f&&entry<=1.f?entry:INFINITY;
}

struct Flight {
    std::uint32_t reference=0,tick=0,sample=0;
    std::uintptr_t object=0;
    Vec3 position{};
    bool damaging=false,audible=false,catchable=false;
    Vec3 previous{};
    std::uintptr_t tossBody=0;
    bool blade=false;
    NativeAssaultWitness::Seen onRelease;
};

template<class Read,class IsActor>
std::uintptr_t Actor(std::uintptr_t entity,std::uintptr_t player,Read read,IsActor isActor) {
    for(unsigned depth=0;entity&&entity!=player&&depth<8;++depth){
        if(isActor(entity))return entity;
        std::uintptr_t geometry=0,parent=0,owner=0;
        if(!read(entity+8,geometry)||!read(geometry+0x50,parent)||!parent||
           !read(parent+0x54,owner)||owner==entity)return 0;
        entity=owner;
    }
    return 0;
}
} // namespace NativeThrownHit

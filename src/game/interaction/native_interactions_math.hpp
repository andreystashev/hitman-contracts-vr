#pragma once
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <array>
#include <algorithm>
#include "game/camera/native_camera_math.hpp"

namespace NativeInteractionMath {
using namespace NativeCameraMath;
// The grip point can approach a model head-on or from either side. Project
// onto the short fingertip segment while retaining ordinary palm contact.
inline float ReachDistanceSquared(Vec3 item,const CameraPose& wrist,float reach) {
    const auto offset=Subtract(item,wrist.position);
    const float along=std::clamp(Dot(offset,wrist.basis.right),0.f,reach);
    const auto delta=Subtract(offset,Scale(wrist.basis.right,along));
    return Dot(delta,delta)+.15f*along*along;
}
inline Vec3 ClosestOnSegment(Vec3 point,Vec3 from,Vec3 to){
    const auto travel=Subtract(to,from);
    const float length=Dot(travel,travel);
    if(length<=.00001f)return from;
    return Add(from,Scale(travel,std::clamp(Dot(Subtract(point,from),travel)/length,0.f,1.f)));
}
inline Vec3 ClosestOnPickupBounds(Vec3 point,const CameraPose& model,Vec3 centre,Vec3 extent){
    const auto& axes=model.basis;
    const auto offset=Subtract(point,model.position);
    const float x=std::clamp(Dot(offset,axes.right),centre.x-extent.x,centre.x+extent.x);
    const float y=std::clamp(Dot(offset,axes.up),centre.y-extent.y,centre.y+extent.y);
    const float z=std::clamp(Dot(offset,axes.forward),centre.z-extent.z,centre.z+extent.z);
    return Add(model.position,Add(Scale(axes.right,x),Add(Scale(axes.up,y),Scale(axes.forward,z))));
}
constexpr float RaisedFirearmReachMetres=.36f;
constexpr float FloorPickupReachMetres=1.75f;
inline float RaisedFirearmScore(Vec3 nearest,Vec3 palm,float units){
    const float reach=RaisedFirearmReachMetres*units;
    const auto offset=Subtract(nearest,palm);
    const float distance=Dot(offset,offset);
    return distance<=reach*reach?distance/(reach*reach):INFINITY;
}
inline bool AimsAtFloor(const CameraPose& wrist) {
    return wrist.basis.right.y<-.13f;
}
inline float UnderPalm(Vec3 offset,Vec3 aim,float units) {
    const float horizontal=std::hypot(offset.x,offset.z);
    return aim.y<=.12f&&offset.y<-.26f*units&&horizontal<=.46f*units&&
        Dot(offset,offset)<=1.92f*1.92f*units*units&&Dot(offset,aim)>=-.22f*units
        ?horizontal:INFINITY;
}
inline float BodyReachScore(Vec3 limb,Vec3 palm,Vec3 aim,float units){
    const auto delta=Subtract(limb,palm);
    const auto reach=(aim.y<-.13f?1.88f:.33f)*units;
    const auto along=std::clamp(Dot(delta,aim),0.f,reach);
    const auto lateral=Subtract(delta,Scale(aim,along));
    const auto underneath=UnderPalm(delta,aim,units);
    return std::min(Dot(lateral,lateral)+.012f*along*along,
                    .29f*underneath*underneath+.005f*delta.y*delta.y);
}
inline bool AtFloorHeight(float y,float feetY,float units){
    const float height=y-feetY;
    return height>=-.25f*units&&height<=.28f*units;
}
inline float AimedFloorPickupScore(Vec3 offset,const CameraPose& wrist,float units,bool firearm){
    if(!AimsAtFloor(wrist))return INFINITY;
    const auto aim=wrist.basis.right;
    const float along=Dot(offset,aim);
    const auto across=Subtract(offset,Scale(aim,along));
    const float lateral=std::sqrt(Dot(across,across));
    const float width=firearm?.18f*units+.45f*along:.17f*units+.35f*along;
    return along>0.f&&lateral<=width?along+5.f*lateral:INFINITY;
}
inline float FloorPickupScore(Vec3 item,const CameraPose& palm,float feetY,float units,bool firearm=false,
                              bool aimedOnly=false) {
    const auto offset=Subtract(item,palm.position);
    const auto distance=Dot(offset,offset);
    if(!AtFloorHeight(item.y,feetY,units)||distance>FloorPickupReachMetres*FloorPickupReachMetres*units*units)return INFINITY;
    if(distance<=.20f*.20f*units*units&&(!aimedOnly||AimsAtFloor(palm)))return std::sqrt(distance);
    if(offset.y>=-.20f*units)return INFINITY;
    const float directed=AimedFloorPickupScore(offset,palm,units,firearm);
    return aimedOnly?directed:std::min(directed,-offset.y+4.f*UnderPalm(offset,palm.basis.right,units));
}
inline bool Fresh(std::uint32_t now,std::uint32_t tick,std::uint32_t age=100) {return now-tick<=age;}
struct GripState {
    std::uintptr_t player=0;
    bool armed=false,held=false,releasePending=false,confirmHeld=false;
    std::uint32_t releaseTick=0;
};
struct GripEdge {bool pressed=false,released=false;};
inline GripEdge Step(GripState& state,std::uintptr_t player,bool valid,float grip,std::uint32_t tick){
    if(state.player!=player)state={player};
    if(!player||!valid||!std::isfinite(grip)||grip<0.f||grip>1.f){
        // A filtered or lost input sample is not a physical grip release.
        state.armed=false;state.releasePending=false;state.confirmHeld=state.held;
        return {};
    }
    if(state.confirmHeld){
        state.confirmHeld=false;
        state.held=grip>.25f;
        state.armed=!state.held;
        return {};
    }
    if(grip>.25f){
        state.releasePending=false;
        if(grip>=.65f&&!state.held&&state.armed){
            state.held=true;state.armed=false;return {true,false};
        }
        return {};
    }
    if(!state.held){state.armed=true;return {};}
    if(!state.releasePending){
        state.releaseTick=tick;
        state.releasePending=true;
        return {};
    }
    // A single missing value can arrive as zero even on an active controller.
    // Confirm on the next distinct sample while keeping the first edge time
    // for the throw and holster decisions.
    if(tick==state.releaseTick)return {};
    state.held=false;state.armed=true;state.releasePending=false;
    return {false,true};
}
struct Motion {
    struct Sample {Vec3 position;Basis basis;std::uint32_t tick;};
    std::array<Sample,10> samples{};
    Vec3 velocity{},spin{};
    float samplingUnits=1.f;
    std::uint32_t tick=0;
    unsigned count=0;
    bool valid=false;
};
inline void Track(Motion& state,Vec3 point,std::uint32_t tick,float unitsPerMetre,Basis basis={}) {
    if(!Finite(point)||!std::isfinite(unitsPerMetre)||unitsPerMetre<=0.f){state={};return;}
    const auto elapsed=tick-state.tick;
    if(state.count&&elapsed==0)return;
    if(state.count&&elapsed<=100){
        const auto delta=Subtract(point,state.samples[state.count-1].position);
        const float limit=.015f*elapsed*unitsPerMetre;
        if(Dot(delta,delta)>limit*limit)state={};
    }else state={};
    if(state.count==state.samples.size()){
        std::move(state.samples.begin()+1,state.samples.end(),state.samples.begin());--state.count;
    }
    state.samples[state.count++]={point,basis,tick};state.tick=tick;state.samplingUnits=unitsPerMetre;
    state.valid=false;state.velocity=state.spin={};
    unsigned first=state.count-1;
    while(first&&tick-state.samples[first-1].tick<=80)--first;
    const auto span=tick-state.samples[first].tick;
    if(span<8)return;
    // Fit the whole recent swing. The sample at release can already be
    // slowing down, and one frame's delta is sensitive to the physics rate.
    const float inverse=1.f/static_cast<float>(state.count-first);
    float meanTime=0,variance=0;Vec3 mean{},trend{};
    for(unsigned i=first;i<state.count;++i){
        meanTime+=static_cast<float>(state.samples[i].tick-state.samples[first].tick);
        mean=Add(mean,state.samples[i].position);
    }
    meanTime*=inverse;mean=Scale(mean,inverse);
    for(unsigned i=first;i<state.count;++i){
        const float dt=static_cast<float>(state.samples[i].tick-state.samples[first].tick)-meanTime;
        variance+=dt*dt;trend=Add(trend,Scale(Subtract(state.samples[i].position,mean),dt));
    }
    state.velocity=Scale(trend,1000.f/(variance*unitsPerMetre));
    state.valid=Finite(state.velocity);
    const auto& old=state.samples[first].basis;
    if(ValidateBasis(old)&&ValidateBasis(basis)){
        state.spin=Scale(Add(Cross(old.right,basis.right),Add(Cross(old.up,basis.up),Cross(old.forward,basis.forward))),500.f/span);
        const float speed=std::sqrt(Dot(state.spin,state.spin));
        if(speed>18.f)state.spin=Scale(state.spin,18.f/speed);
    }
}
inline bool ReleaseVelocity(const Motion& motion,std::uint32_t now,float maximum,Vec3& output) {
    if(!motion.valid||motion.count<2||!Fresh(now,motion.tick,50)||!Finite(motion.velocity)||!std::isfinite(maximum)||maximum<=0.f)return false;
    const auto& latest=motion.samples[motion.count-1];
    const float length=std::sqrt(Dot(motion.velocity,motion.velocity));
    if(!std::isfinite(length))return false;

    float lift=0.f;
    // Remember a real upward stroke through the few frames where the palm
    // brakes to open. A single noisy upward velocity sample is insufficient.
    for(unsigned end=1;end<motion.count;++end){
        const auto& high=motion.samples[end];
        if(latest.tick-high.tick>48)continue;
        for(unsigned start=0;start<end;++start){
            const auto& low=motion.samples[start];
            const auto time=high.tick-low.tick;
            if(time<16||time>66)continue;
            const auto delta=Scale(Subtract(high.position,low.position),1.f/motion.samplingUnits);
            const float reversal=(high.position.y-latest.position.y)/motion.samplingUnits;
            if(delta.y<.029f||delta.y<.85f*std::hypot(delta.x,delta.z)||reversal>std::min(.06f,.48f*delta.y))continue;
            lift=std::max(lift,1000.f*delta.y/static_cast<float>(time));
        }
    }
    if(length<=.31f&&lift==0.f)return false;
    const float gain=1.78f*std::clamp((length-.31f)/.52f,0.f,1.f);
    Vec3 value=Scale(motion.velocity,gain);
    if(lift>.48f&&lift>.7f*std::hypot(motion.velocity.x,motion.velocity.z)){
        value.x*=.82f;value.z*=.82f;
        value.y=std::clamp(std::max(value.y,1.65f*lift),.8f,5.4f);
    }else{
        // Opening the grip while lowering the hand gives a short drop
        // without multiplying the downward movement into a spike.
        value.y=std::max(value.y,-.8f);
    }
    const float speed=std::sqrt(Dot(value,value));
    if(speed<.24f)return false;
    if(speed>maximum)value=Scale(value,maximum/speed);
    output=value;return true;
}
struct StrikeSample {
    Vec3 trackingPoint{},trackingForward{},tip{};
    std::uint32_t tick=0;
    std::uintptr_t item=0;
    Vec3 muzzle{};
    bool barrel=false;
};
inline float WeaponSwingSpeed(const StrikeSample& previous,const StrikeSample& current){
    const auto elapsed=current.tick-previous.tick;
    if(elapsed<12||elapsed>68)return 0.f;
    const auto translation=Subtract(current.trackingPoint,previous.trackingPoint);
    const auto rotation=Scale(Subtract(current.trackingForward,previous.trackingForward),.20f);
    return 1000.f*std::sqrt(std::max(Dot(translation,translation),Dot(rotation,rotation)))/elapsed;
}
inline float MeleeSwingStrength(float speed,bool extremity,float resistance){
    if(!std::isfinite(speed))return 0.f;
    const auto force=std::clamp((speed-1.35f)/3.05f,0.f,1.f);
    const auto vulnerability=std::isfinite(resistance)?std::clamp(resistance,.22f,1.f):1.f;
    return std::max(1.f,std::round((3.f+11.f*force)*(extremity?.55f:1.f)*vulnerability));
}
inline bool StrikeSegment(StrikeSample& previous,const StrikeSample& current,float units,Vec3& from,bool blade=false,bool fist=false){
    const auto old=previous;
    const auto elapsed=current.tick-old.tick;
    if(old.tick&&old.item==current.item&&elapsed<12)return false;
    previous=current;
    if(!old.tick||old.item!=current.item||elapsed<7||elapsed>68)return false;
    const auto translation=Subtract(current.trackingPoint,old.trackingPoint);
    const auto rotation=Scale(Subtract(current.trackingForward,old.trackingForward),current.item?.20f:.10f);
    const float movement=std::max(Dot(translation,translation),Dot(rotation,rotation));
    const float minimum=(fist?.00062f:current.item?.00135f:.00195f)*elapsed;
    const auto travel=Subtract(current.tip,old.tip);
    const auto barrelTravel=Subtract(current.muzzle,old.muzzle);
    const bool barrel=current.barrel&&old.barrel;
    const float distance=barrel?std::max(Dot(travel,travel),Dot(barrelTravel,barrelTravel)):Dot(travel,travel);
    const float maximum=(blade?.019f:.0115f)*elapsed;
    if(movement<minimum*minimum||movement>maximum*maximum||distance<(fist?.000036f:.00010f)*units*units||
       distance>(barrel?1.44f:.36f)*units*units)return false;
    from=old.tip;
    return true;
}
// An empty hand has to withdraw or move sideways out of its previous
// contact before the same forward motion can count as a new strike.
struct FistStroke {
    Vec3 contact{},direction{};
    std::uint32_t tick=0;
};
inline bool FistStrokeReady(FistStroke& stroke,Vec3 point,std::uint32_t tick){
    if(!stroke.tick)return true;
    if(tick-stroke.tick<110u)return false;
    const auto motion=Subtract(point,stroke.contact);
    const float along=Dot(motion,stroke.direction);
    const auto across=Subtract(motion,Scale(stroke.direction,along));
    if(along>-.052f&&Dot(across,across)<.115f*.115f)return false;
    stroke={};
    return true;
}
inline bool DeliberateFistStrike(float speed,bool closed){
    return closed&&std::isfinite(speed)&&speed>=.80f;
}
inline bool FistKnockout(bool head,float speed,bool closed){
    return DeliberateFistStrike(speed,closed)&&(head||speed>=1.40f);
}
// Contracts 4E64C0 reads both matrices then oldPos(+48)-pos(+54),
// updating previous particle positions for the native Verlet integrator.
struct VelocityPayload {Basis oldMatrix{},matrix{};Vec3 oldPosition{},position{};};
static_assert(sizeof(VelocityPayload)==96&&offsetof(VelocityPayload,oldPosition)==72&&offsetof(VelocityPayload,position)==84,"Contracts QRigidBody SetVelocity ABI");
inline bool ThrowPayload(const CameraPose& pose,Vec3 velocityMetres,float unitsPerMetre,float step,VelocityPayload& output,Vec3 spin={}) {
    if(!ValidatePose(pose,.05f)||!Finite(velocityMetres)||!std::isfinite(unitsPerMetre)||unitsPerMetre<=0.f||
       !std::isfinite(step)||step<.002f||step>.05f)return false;
    VelocityPayload result;result.oldMatrix=result.matrix=pose.basis;result.position=pose.position;
    result.oldPosition=Subtract(pose.position,Scale(velocityMetres,unitsPerMetre*step));
    const float speed=std::sqrt(Dot(spin,spin));
    if(std::isfinite(speed)&&speed>.001f){
        const auto axis=Scale(spin,1.f/speed);
        const float angle=-std::min(speed,18.f)*step,c=std::cos(angle),s=std::sin(angle);
        const auto rotate=[&](Vec3 v){return Add(Scale(v,c),Add(Scale(Cross(axis,v),s),Scale(axis,Dot(axis,v)*(1-c))));};
        result.oldMatrix={rotate(pose.basis.forward),rotate(pose.basis.up),rotate(pose.basis.right)};
    }
    if(!Finite(result.oldPosition))return false;
    output=result;return true;
}
// Exact Contracts native CInventory REFTAB+5C. Traverse actual blocks, not
// arbitrary memory, and validate every header before accepting membership.
template<class Reader,class Visit> bool InventoryItems(std::uintptr_t inventory,Reader read,Visit visit) {
    if(!inventory)return false;
    const auto table=inventory+0x5C;std::uintptr_t first=0,last=0;
    std::uint32_t capacity=0,total=0,stride=0;
    if(!read(table+4,first)||!read(table+8,last)||!read(table+0x10,capacity)||
       !read(table+0x14,total)||!read(table+0x18,stride)||!capacity||capacity>256||total>4096||stride!=1)return false;
    if(!total)return true;
    if(!first||!last)return false;
    std::uintptr_t block=first,visited[1024]{};std::uint32_t scanned=0;
    for(unsigned b=0;block&&b<1024;++b) {
        for(unsigned i=0;i<b;++i)if(visited[i]==block)return false;
        visited[b]=block;
        std::uint32_t used=capacity;
        if(block==last&&(!read(block+8,used)||!used||used>capacity))return false;
        if(scanned+used>total)return false;
        for(std::uint32_t i=0;i<used;++i){std::uint32_t value=0;if(!read(block+0x10+i*4,value))return false;if(!visit(value))return true;}
        scanned+=used;if(block==last)return scanned==total;
        if(scanned>=total||!read(block+4,block))return false;
    }
    return false;
}
template<class Reader> bool InventoryContains(std::uintptr_t inventory,std::uint32_t reference,Reader read) {
    if(!reference)return false;
    bool found=false;
    return InventoryItems(inventory,read,[&](std::uint32_t value){found=value==reference;return !found;})&&found;
}
template<class Reader,class Visit> bool VisitClassChain(std::uintptr_t info,Reader read,Visit visit) {
    std::uintptr_t visited[32]{};
    for(unsigned i=0;info&&i<std::size(visited);++i) {
        for(unsigned j=0;j<i;++j)if(visited[j]==info)return false;
        visited[i]=info;
        std::uint32_t type=0;
        if(!read(info+0x23,type))return false;
        if(!visit(type))return true;
        if(!read(info+0xC,info))return false;
    }
    return !info;
}
template<class Reader> bool Class(std::uintptr_t entity,std::uint32_t wanted,Reader read) {
    std::uintptr_t info=0;
    if(!entity||!read(entity+0xC,info))return false;
    bool found=false;
    VisitClassChain(info,read,[&](std::uint32_t type){found=type==wanted;return !found;});
    return found;
}

enum ScanClass : unsigned { ScanItem=1, ScanActor=2, ScanUnverified=4 };
// Entities share class descriptors. Cache complete chains only within one
// traversal of the game thread's live graph. An incomplete descriptor keeps
// the existing per-entity checks, which can match before an unreadable parent.
struct ScanClasses {
    struct Entry {std::uintptr_t info=0;unsigned classes=0;};
    std::array<Entry,64> entries{};
    template<class Reader> unsigned Classify(std::uintptr_t entity,Reader read) {
        std::uintptr_t info=0;
        if(!entity||!read(entity+0xC,info)||!info)return 0;
        auto& entry=entries[((info>>4)^(info>>10))%entries.size()];
        if(entry.info==info)return entry.classes;
        unsigned roles=0;
        if(!VisitClassChain(info,read,[&](std::uint32_t type){
            if(type==0x1007D1||type==0x1007D2||type==0x1007D8)roles|=ScanItem;
            if(type==0x2003E9)roles|=ScanActor;
            return roles!=(ScanItem|ScanActor);
        }))return ScanItem|ScanActor|ScanUnverified;
        entry={info,roles};
        return roles;
    }
};
inline float DistanceSquared(Vec3 point,Vec3 hand) {
    if(!Finite(point)||!Finite(hand))return INFINITY;
    const auto delta=Subtract(point,hand);return Dot(delta,delta);
}
inline bool NearFace(const float* rotation,Vec3 head,Vec3 hand) {
    if(!Finite(head)||!Finite(hand))return false;
    const auto delta=Subtract(hand,head);
    const Vec3 forward{-rotation[6],-rotation[7],-rotation[8]},up{rotation[3],rotation[4],rotation[5]};
    return Dot(delta,delta)<=.29f*.29f&&Dot(delta,forward)>=-.11f&&
        std::fabs(Dot(delta,up))<=.17f;
}
} // namespace NativeInteractionMath

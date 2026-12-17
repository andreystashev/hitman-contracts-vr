#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "native_reticle_trace.hpp"
#include "native_reticle_trace_math.hpp"
#include "game/weapons/native_weapon_math.hpp"
#include "game/interaction/native_interactions_math.hpp"
#include <atomic>
#include <cstring>
#include <iterator>

static_assert(sizeof(void*)==4,"Native Contracts COLI queries require x86");
namespace {
using namespace NativeCameraMath;
using NativeReticleTraceMath::Collision;
std::uintptr_t image=0;
float units=100,range=10000;
bool installed=false;
SRWLOCK lock=SRWLOCK_INIT;
NativeReticleTrace::Stats stats;
NativeWeapon::AimFrame frame;
DWORD queriedAt=0;
LARGE_INTEGER frequency{};
std::atomic<DWORD> gameThread{0};
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using TraceFn=bool(__thiscall*)(void*,Collision*,int,int,int,bool,bool);
using FlagsFn=void(__thiscall*)(void*,std::uint32_t,std::uint32_t);
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes){ return bytes<=64&&NativeProfile::Match(image,rva,expected,bytes); }
std::uintptr_t Database(){return NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});}
std::uintptr_t Resolve(std::uint32_t ref){const auto db=Database();return db&&ref?reinterpret_cast<ResolveFn>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(db),ref):0;}
bool Current(std::uintptr_t player){std::uintptr_t data=0,current=0,vt=0;return player&&Read(NativeProfile::Address(image,0x393E04),data)&&Read(data+8,current)&&current==player&&Read(player,vt)&&vt==NativeProfile::Address(image,0x323D80);}
struct Exclusion {
    struct Entry {std::uintptr_t geometry=0;std::uint32_t before=0;};
    Entry entries[8]{};unsigned count=0;bool applied=false;
    bool Add(std::uintptr_t object,bool distinct=false){
        if(!object)return true;std::uintptr_t geometry=0;std::uint32_t flags=0;
        if(!Read(object+8,geometry)||!geometry||!Read(geometry+0x3C,flags))return false;
        for(unsigned i=0;i<count;++i)if(entries[i].geometry==geometry)return !distinct;
        if(count==std::size(entries))return false;
        entries[count++]={geometry,flags};
        if(applied)reinterpret_cast<FlagsFn>(NativeProfile::Address(image,0x217BE0))(reinterpret_cast<void*>(geometry),0,2);
        return true;
    }
    bool Prepare(std::uintptr_t player,bool requireOwned=true){
        if(!Add(player))return false;
        for(unsigned side=0;side<2;++side){const auto hand=player+(side?0x3AC:0x344);
            std::uintptr_t vt=0;std::uint32_t ref=0,owner=0;unsigned char enabled=0;
            if(!Read(hand,vt)||vt!=NativeProfile::Address(image,0x319178)||!Read(hand+0x55,enabled)||!Read(hand+0x51,ref))return false;
            if(!ref||!enabled)continue;const auto item=Resolve(ref);
            if(!item||!Read(item+0x50,owner)||Resolve(owner)!=player||!Add(item)){
                if(requireOwned)return false;
            }
        }
        return true;
    }
    void Apply(){
        // Native HUD588606 and bullet487CB4 use this exact reversible flag
        // operation. Mask2 selects actual bullet-collidable static/dynamic
        // geometry. Preserve every unrelated bit throughout the query.
        applied=true;
        for(unsigned i=0;i<count;++i)reinterpret_cast<FlagsFn>(NativeProfile::Address(image,0x217BE0))(reinterpret_cast<void*>(entries[i].geometry),0,2);
    }
    ~Exclusion(){if(!applied)return;
        while(count){const auto& e=entries[--count];const auto bit=e.before&2u;
            reinterpret_cast<FlagsFn>(NativeProfile::Address(image,0x217BE0))(reinterpret_cast<void*>(e.geometry),bit,bit?0u:2u);
            std::uint32_t after=0;if(!Read(e.geometry+0x3C,after)||(after&2u)!=bit){AcquireSRWLockExclusive(&lock);++stats.restoreFailed;ReleaseSRWLockExclusive(&lock);}
        }
    }
};
bool SameEquipment(const NativeWeapon::AimFrame& a,const NativeWeapon::AimFrame& b){
    for(unsigned h=0;h<2;++h) {
        if(a.hand[h].active!=b.hand[h].active||(a.hand[h].active&&
           (a.hand[h].weapon!=b.hand[h].weapon||a.hand[h].player!=b.hand[h].player)))return false;
    }
    return true;
}
Vec3 SurfaceNormal(const Collision& collision,Vec3 travel) {
    const auto* t=collision.triangle;
    const Vec3 a{t[0],t[1],t[2]},b{t[3],t[4],t[5]},c{t[6],t[7],t[8]};
    const auto normal=Cross(Subtract(b,a),Subtract(c,a));
    const auto lengthSquared=Dot(normal,normal);
    return std::isfinite(lengthSquared)&&lengthSquared>1.e-6f?
        Scale(normal,(Dot(normal,travel)>0?-1.f:1.f)/std::sqrt(lengthSquared)):Vec3{};
}
NativeReticleTrace::SegmentResult SightContact(std::uintptr_t player,Vec3 from,Vec3 to,NativeHeadContact::Hit* contact){
    using NativeReticleTrace::SegmentResult;
    if(!installed||!Current(player))return SegmentResult::Unavailable;
    const auto db=Database();
    std::uintptr_t world=0,table=0,method=0;
    if(!db||!Read(db+0xAD8,world)||!Read(world,table)||!Read(table+0x1F4,method)||
       method!=NativeProfile::Address(image,0x55940))return SegmentResult::Unavailable;
    const auto delta=Subtract(to,from);
    const auto length=std::sqrt(Dot(delta,delta));
    Collision ray;
    if(!std::isfinite(length)||length<=.01f||
       !NativeReticleTraceMath::Segment(from,Scale(delta,1.f/length),length,ray))return SegmentResult::Unavailable;
    // CheckVisible uses the vision collision mask and never edits object flags.
    if(!reinterpret_cast<TraceFn>(method)(reinterpret_cast<void*>(world),&ray,0,0x10,-1,true,true))
        return SegmentResult::Clear;
    if(contact){
        float distance=0;
        if(!NativeReticleTraceMath::Surface(true,ray,units,contact->point,distance))return SegmentResult::Unavailable;
        contact->normal=SurfaceNormal(ray,delta);
        contact->hit=true;
    }
    return SegmentResult::Hit;
}
}
namespace NativeReticleTrace {
SegmentResult TraceSight(std::uintptr_t player,Vec3 from,Vec3 to){
    return SightContact(player,from,to,nullptr);
}
bool ClearSight(std::uintptr_t player,Vec3 from,Vec3 to){
    return TraceSight(player,from,to)==SegmentResult::Clear;
}
SegmentResult TraceItem(std::uintptr_t player,std::uintptr_t excluded,Vec3 from,Vec3 to,Contact& contact,std::uintptr_t secondExcluded){
    if(!installed||!Current(player))return SegmentResult::Unavailable;
    auto delta=Subtract(to,from);const float length=std::sqrt(Dot(delta,delta));
    Collision collision;
    if(!std::isfinite(length)||length<.01f||!NativeReticleTraceMath::Segment(from,Scale(delta,1.f/length),length,collision))
        return SegmentResult::Unavailable;
    const auto db=Database();std::uintptr_t world=0,table=0,method=0,geometry=0;std::uint32_t flags=0;
    Exclusion exclusion;
    if(!db||!Read(db+0xAD8,world)||!Read(world,table)||!Read(table+0x1F4,method)||method!=NativeProfile::Address(image,0x55940)||
       !Read(world+8,geometry)||!Read(geometry+0x3C,flags)||(flags&0x400)||!exclusion.Prepare(player)||
       !exclusion.Add(excluded)||!exclusion.Add(secondExcluded))
        return SegmentResult::Unavailable;
    exclusion.Apply();
    if(!reinterpret_cast<TraceFn>(method)(reinterpret_cast<void*>(world),&collision,0,2,-1,true,true))return SegmentResult::Clear;
    float distance=0;
    if(!NativeReticleTraceMath::Surface(true,collision,units,contact.point,distance))return SegmentResult::Unavailable;
    contact.reference=collision.reference;
    contact.normal=SurfaceNormal(collision,delta);
    return SegmentResult::Hit;
}
void ObserveGameThread(){gameThread.store(GetCurrentThreadId(),std::memory_order_relaxed);}
bool CanConstrainHands(){return installed&&gameThread.load(std::memory_order_relaxed)==GetCurrentThreadId();}
bool ConstrainHands(std::uintptr_t player,const NativeHandContact::Hand (&hands)[2],bool coupled,float scale,
                    NativeHandContact::Result& result,const NativeHandContact::Bodies* bodies){
    if(!CanConstrainHands()||!Current(player))return false;
    const auto db=Database();
    std::uintptr_t world=0,table=0,method=0,geometry=0;
    std::uint32_t flags=0;
    Exclusion exclusion;
    // Use the same native collision flag as object reach and weapon
    // impact. Animated body hulls supplement this query without editing NPCs.
    if(!db||!Read(db+0xAD8,world)||!Read(world,table)||!Read(table+0x1F4,method)||
       method!=NativeProfile::Address(image,0x55940)||!Read(world+8,geometry)||!Read(geometry+0x3C,flags)||
       (flags&0x400)||!exclusion.Prepare(player,false))return false;
    for(const auto& hand:hands)if(hand.carriedItem){
        const auto item=Resolve(hand.carriedItem);
        std::uint32_t owner=0;
        if(item&&Read(item+0x50,owner)&&Resolve(owner)==player)exclusion.Add(item);
    }
    exclusion.Apply();
    const auto trace=[&](unsigned side,Vec3 from,Vec3 to,NativeHandContact::Hit& hit){
        const auto delta=Subtract(to,from);
        const auto length=std::sqrt(Dot(delta,delta));
        if(!std::isfinite(length))return false;
        if(length<.01f)return true;
        const auto direction=Scale(delta,1.f/length);
        const auto ignore=hands[side].ignoredBody;
        auto origin=from;
        for(unsigned pass=0;pass<6;++pass){
            const float remaining=Dot(Subtract(to,origin),direction);
            if(remaining<.01f)break;
            Collision ray;
            if(!NativeReticleTraceMath::Segment(origin,direction,remaining,ray))return false;
            if(!reinterpret_cast<TraceFn>(method)(reinterpret_cast<void*>(world),&ray,0,2,-1,true,true))break;
            float distance=0;Vec3 point;
            if(!NativeReticleTraceMath::Surface(true,ray,scale,point,distance)){
                // Some dynamic COLI parts return a rounded world point
                // with an otherwise valid distance along this exact ray.
                if(!std::isfinite(ray.fraction)||ray.fraction<0.f||ray.fraction>1.f)break;
                point=Add(ray.origin,Scale(ray.delta,ray.fraction));
            }
            const auto entity=ray.reference?Resolve(ray.reference):0;
            const auto read=[](auto at,auto& value){return Read(at,value);};
            if((ignore&&ray.reference==ignore)||NativeInteractionMath::Class(entity,0x2003E9,read)){
                // Actor motion is handled by soft palm contact. Leave the
                // gesture's own collision query and every native flag intact.
                if(entity&&exclusion.Add(entity,true))continue;
                origin=Add(point,Scale(direction,.007f*scale));
                continue;
            }
            hit={point,SurfaceNormal(ray,delta),true};
            break;
        }
        return true;
    };
    NativeHandContact::Result contact;
    if(!NativeHandContact::Solve(hands,coupled,scale,trace,contact))return false;
    if(bodies&&!coupled)for(unsigned side=0;side<2;++side){
        if((contact.palmMask|contact.itemMask)&(1u<<side))continue;
        const auto wrist=Add(hands[side].wrist.position,contact.offset[side]);
        const auto offset=NativeHandContact::SoftBodyOffset(hands[side],wrist,*bodies,scale);
        if(Dot(offset,offset)<.0005f*.0005f*scale*scale)continue;
        NativeHandContact::Hit obstruction;
        if(!trace(side,wrist,Add(wrist,offset),obstruction))return false;
        if(!obstruction.hit)contact.bodyOffset[side]=offset;
    }
    result=contact;
    return true;
}
bool ConstrainHead(std::uintptr_t player,Vec3 origin,Vec3 movement,const NativeHeadContact::Volume& volume,float scale,float& fraction){
    if(!CanConstrainHands()){
        // No native weapon update is required for physical lean. The
        // original vision query clips walls without borrowing COLI flags.
        const auto trace=[&](Vec3 from,Vec3 to,NativeHeadContact::Hit& hit){
            return SightContact(player,from,to,&hit)!=SegmentResult::Unavailable;
        };
        return NativeHeadContact::Sweep(origin,movement,volume,scale,trace,fraction);
    }
    if(!Current(player))return false;
    const auto db=Database();
    std::uintptr_t world=0,table=0,method=0,geometry=0;
    std::uint32_t flags=0;
    Exclusion exclusion;
    if(!db||!Read(db+0xAD8,world)||!Read(world,table)||!Read(table+0x1F4,method)||
       method!=NativeProfile::Address(image,0x55940)||!Read(world+8,geometry)||!Read(geometry+0x3C,flags)||
       (flags&0x400)||!exclusion.Prepare(player))return false;
    exclusion.Apply();
    unsigned skipped=0;
    const auto trace=[&](Vec3 from,Vec3 to,NativeHeadContact::Hit& hit){
        const auto delta=Subtract(to,from);
        const float length=std::sqrt(Dot(delta,delta));
        Collision segment;
        if(!std::isfinite(length))return false;
        if(length<.01f)return true;
        if(!NativeReticleTraceMath::Segment(from,Scale(delta,1.f/length),length,segment))return false;
        // Head lean follows scenery COLI without clipping against nearby actors or loose props.
        for(;;){
            auto candidate=segment;
            if(!reinterpret_cast<TraceFn>(method)(reinterpret_cast<void*>(world),&candidate,0,2,-1,true,true))return true;
            const auto entity=Resolve(candidate.reference);
            const auto read=[](auto at,auto& value){return Read(at,value);};
            const bool pass=NativeInteractionMath::Class(entity,0x2003E9,read)||
                NativeInteractionMath::Class(entity,0x1007D1,read);
            if(pass){
                if(skipped>=4||!exclusion.Add(entity,true))return false;
                ++skipped;
                continue;
            }
            float distance=0;
            if(!NativeReticleTraceMath::Surface(true,candidate,scale,hit.point,distance))return false;
            hit.normal=SurfaceNormal(candidate,delta);
            hit.hit=true;
            return true;
        }
    };
    return NativeHeadContact::Sweep(origin,movement,volume,scale,trace,fraction);
}
bool Configure(std::uintptr_t executable,float metres,float distance,NativeWeapon::Log log){
    image=executable;units=metres;range=metres*distance;
    if(installed)return true;
    if(!image||!std::isfinite(units)||units<=0||!std::isfinite(range)||range<.01f||range>1000000)return false;
    const unsigned char trace[]={0x8B,0x41,8,0x8B,0x48,0x3C,0xC1,0xE9,0x0A,0x83,0xEC,0x48,0xF6,0xD1,0xF6,0xC1,1,0x56,0x75,9,0x32,0xC0,0x5E,0x83,0xC4,0x48,0xC2,0x18,0};
    const unsigned char coli[]={0x8B,0xC1,0xC7,0x40,0x34,0,0,0x80,0x3F,0xC7,0x40,0x44,0,0,0,0,0xC6,0x40,0x6C,1,0xC3};
    const unsigned char flags[]={0x53,0x55,0x8B,0x6C,0x24,0x0C,0x56,0x57,0x8B,0x7C,0x24,0x18,0xBB,0,0x20,0,0};
    const unsigned char backend[]={0x8B,0x54,0x24,0x1C,0x8B,0x44,0x24,0x20,0x89,0x54,0x24,0x1C};
    if(!Match(0x55940,trace,sizeof(trace))||!Match(0x223D20,coli,sizeof(coli))||
       !Match(0x217BE0,flags,sizeof(flags))||!Match(0x2E5280,backend,sizeof(backend))){
        if(log)log("Native reticle COLI signatures differ; configured direction-marker distance retained.");return false;
    }
    QueryPerformanceFrequency(&frequency);installed=true;
    if(log)log("Native reticle surface depth: private Contracts COLI query, player/both held items excluded, static+dynamic geometry, at most2 rays/20ms.");return true;
}
void Refresh(std::uintptr_t player,const NativeWeapon::AimFrame& rays,bool gameplay){
    if(!installed)return;
    const DWORD now=GetTickCount();DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    if(!gameplay||foreground!=GetCurrentProcessId()||!Current(player)||(!rays.hand[0].active&&!rays.hand[1].active)){
        AcquireSRWLockExclusive(&lock);frame={};ReleaseSRWLockExclusive(&lock);return;
    }
    AcquireSRWLockShared(&lock);const bool limited=queriedAt&&now-queriedAt<20;const bool same=SameEquipment(frame,rays);ReleaseSRWLockShared(&lock);
    if(limited){AcquireSRWLockExclusive(&lock);++stats.rateLimited;if(!same)frame={};ReleaseSRWLockExclusive(&lock);return;}
    NativeWeapon::AimFrame next=rays;
    std::uintptr_t world=0,vt=0,method=0,geometry=0;std::uint32_t worldFlags=0;
    const auto db=Database();const bool query= db&&Read(db+0xAD8,world)&&world&&Read(world,vt)&&
        Read(vt+0x1F4,method)&&method==NativeProfile::Address(image,0x55940)&&Read(world+8,geometry)&&geometry&&Read(geometry+0x3C,worldFlags)&&!(worldFlags&0x400);
    Exclusion exclusion;const bool excluded=query&&exclusion.Prepare(player);
    if(excluded)exclusion.Apply();
    std::uint64_t calls=0,hits=0,misses=0,rejected=0;float micros=0;
    for(unsigned side=0;side<2;++side){auto& ray=next.hand[side];ray.surfaceQueried=ray.surfaceHit=false;ray.surfacePoint={};ray.surfaceReference=0;ray.surfaceDistanceUnits=0;ray.surfaceTick=0;
        if(!ray.active)continue;
        if(ray.player!=player||!NativeWeaponMath::Fresh(now,ray.tick)||NativeWeaponMath::OwnedHand(player,ray.weapon,NativeProfile::Address(image,0x319178),
               [](std::uintptr_t at,auto& value){return Read(at,value);},Resolve)!=static_cast<int>(side)){ray={};continue;}
        Collision collision;
        if(!excluded||!NativeReticleTraceMath::Segment(ray.muzzle,ray.direction,range,collision)){++rejected;continue;}
        LARGE_INTEGER start{},end{};QueryPerformanceCounter(&start);
        const bool hit=reinterpret_cast<TraceFn>(method)(reinterpret_cast<void*>(world),&collision,0,2,-1,true,true);
        QueryPerformanceCounter(&end);if(frequency.QuadPart)micros+=float(double(end.QuadPart-start.QuadPart)*1000000.0/double(frequency.QuadPart));++calls;
        ray.surfaceTick=now;
        if(!hit){ray.surfaceQueried=true;++misses;continue;}
        if(NativeReticleTraceMath::Surface(true,collision,units,ray.surfacePoint,ray.surfaceDistanceUnits)){
            ray.surfaceQueried=ray.surfaceHit=true;ray.surfaceReference=collision.reference;++hits;
        }else ++rejected;
    }
    AcquireSRWLockExclusive(&lock);frame=next;queriedAt=now;++stats.refreshes;stats.queries+=calls;stats.hits+=hits;stats.misses+=misses;stats.rejected+=rejected;
    stats.lastQueryMicros=micros;stats.maxQueryMicros=std::max(stats.maxQueryMicros,micros);
    for(unsigned h=0;h<2;++h){stats.queried[h]=next.hand[h].surfaceQueried;stats.hit[h]=next.hand[h].surfaceHit;stats.distanceUnits[h]=next.hand[h].surfaceDistanceUnits;stats.reference[h]=next.hand[h].surfaceReference;}
    ReleaseSRWLockExclusive(&lock);
}
bool Snapshot(NativeWeapon::AimFrame& output){
    AcquireSRWLockShared(&lock);auto copy=frame;ReleaseSRWLockShared(&lock);bool any=false;
    const auto now=GetTickCount();
    for(auto& ray:copy.hand){if(!NativeWeaponMath::Fresh(now,ray.tick))ray={};else any|=ray.active;}
    output=copy;return installed&&any;
}
Stats Status(){AcquireSRWLockShared(&lock);auto out=stats;ReleaseSRWLockShared(&lock);out.installed=installed;return out;}
}

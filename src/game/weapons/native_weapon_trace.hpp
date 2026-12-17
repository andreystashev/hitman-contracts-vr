#pragma once
#include "game/camera/native_camera_math.hpp"
#include <algorithm>
#include <cstdint>
#include <cstddef>

namespace NativeWeaponTrace {
using namespace NativeCameraMath;
// External synchronization is supplied by the native weapon stateLock.
template<class T,std::size_t Capacity> class EventQueue {
public:
    static_assert(Capacity>0,"Event queue must be bounded and nonempty");
    void Push(const T& event) {
        if(count_==Capacity){read_=(read_+1)%Capacity;--count_;++dropped_;}
        entries_[(read_+count_)%Capacity]=event;++count_;
    }
    bool Pop(T& output) {
        if(!count_)return false;
        output=entries_[read_];read_=(read_+1)%Capacity;--count_;return true;
    }
    std::uint64_t Dropped()const{return dropped_;}
private:
    T entries_[Capacity]{};
    std::size_t read_=0,count_=0;
    std::uint64_t dropped_=0;
};
// A projectile can hit after a newer shot replaced the status snapshot.
// Keep each recent shot's independent accumulated hit record until its
// tracked native projectile retires from the matching bounded64 ledger.
template<class T,std::size_t Capacity> struct Records {
    T entries[Capacity]{};
    std::size_t next=0;
    T* Find(std::uint64_t serial) {
        if(!serial)return nullptr;
        for(auto& entry:entries)if(entry.serial==serial)return &entry;
        return nullptr;
    }
    void Begin(const T& value){entries[next]=value;next=(next+1)%Capacity;}
};
struct CapturedRay {
    bool valid=false;
    Vec3 muzzle{},direction{},target{};
    float precision=0.f,originError=0.f,directionError=0.f,targetError=0.f;
};
struct Projectile {
    std::uintptr_t object=0,player=0,weapon=0;
    std::uint64_t serial=0;
    unsigned impacts=0;
    CapturedRay ray{};
};
// Native bullet objects are pooled and can later belong to an NPC. A new
// SHOT must discard its previous identity before a VR shot may register it.
// This ledger lives only on the native game thread and never owns objects.
struct Ledger {
    Projectile entries[64]{};
    unsigned next=0;
    Projectile* Find(std::uintptr_t object) {
        if(!object)return nullptr;
        for(auto& entry:entries)if(entry.object==object)return &entry;
        return nullptr;
    }
    void Forget(std::uintptr_t object) {if(auto* entry=Find(object))*entry={};}
    void Begin(std::uintptr_t object,std::uint64_t serial,std::uintptr_t player,std::uintptr_t weapon) {
        Forget(object);
        if(!object||!serial||!player||!weapon)return;
        entries[next]={object,player,weapon,serial,0};next=(next+1)%64;
    }
    bool Impact(std::uintptr_t object,std::uint64_t serial,std::uintptr_t player,std::uintptr_t weapon,bool& continued) {
        auto* entry=Find(object);
        if(!entry||entry->serial!=serial||entry->player!=player||entry->weapon!=weapon)return false;
        continued=entry->impacts++!=0;return true;
    }
};
inline bool RayErrors(Vec3 expectedOrigin,Vec3 expectedDirection,Vec3 nativeOrigin,Vec3 nativeDirection,
                      float& originError,float& angleDegrees) {
    if(!Finite(expectedOrigin)||!Finite(expectedDirection)||!Finite(nativeOrigin)||!Finite(nativeDirection))return false;
    const float a=Dot(expectedDirection,expectedDirection),b=Dot(nativeDirection,nativeDirection);
    if(a<.81f||a>1.21f||b<.81f||b>1.21f)return false;
    const Vec3 difference=Subtract(nativeOrigin,expectedOrigin);
    const float angle=std::acos(std::clamp(Dot(expectedDirection,nativeDirection)/std::sqrt(a*b),-1.f,1.f));
    const float error=std::sqrt(Dot(difference,difference)),degrees=angle*(180.f/3.14159265358979323846f);
    if(!std::isfinite(error)||!std::isfinite(degrees))return false;
    originError=error;angleDegrees=degrees;return true;
}
} // namespace NativeWeaponTrace

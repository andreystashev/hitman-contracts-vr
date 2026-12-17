#pragma once
#include "game/weapons/native_weapon.hpp"
#include "game/character/native_hand_contact.hpp"
#include "game/character/native_head_contact.hpp"
namespace NativeReticleTrace {
struct Contact {NativeCameraMath::Vec3 point{};std::uint32_t reference=0;NativeCameraMath::Vec3 normal{};};
// Native first contact for an item interaction. Only use on the game thread.
enum class SegmentResult {Unavailable,Clear,Hit};
SegmentResult TraceSight(std::uintptr_t player,NativeCameraMath::Vec3 from,NativeCameraMath::Vec3 to);
bool ClearSight(std::uintptr_t player,NativeCameraMath::Vec3 from,NativeCameraMath::Vec3 to);
SegmentResult TraceItem(std::uintptr_t player,std::uintptr_t excluded,NativeCameraMath::Vec3 from,NativeCameraMath::Vec3 to,
                       Contact& contact,std::uintptr_t secondExcluded=0);
void ObserveGameThread();
bool CanConstrainHands();
bool ConstrainHands(std::uintptr_t player,const NativeHandContact::Hand (&hands)[2],bool coupled,float units,
                    NativeHandContact::Result& result,const NativeHandContact::Bodies* bodies=nullptr);
bool ConstrainHead(std::uintptr_t player,NativeCameraMath::Vec3 origin,NativeCameraMath::Vec3 movement,
                   const NativeHeadContact::Volume& volume,float units,float& fraction);
struct Stats {
    bool installed=false;
    std::uint64_t refreshes=0,queries=0,hits=0,misses=0,rejected=0,restoreFailed=0,rateLimited=0;
    float lastQueryMicros=0,maxQueryMicros=0;
    bool queried[2]{},hit[2]{};
    float distanceUnits[2]{};
    std::uint32_t reference[2]{};
};
bool Configure(std::uintptr_t image,float unitsPerMetre,float rangeMetres,NativeWeapon::Log log);
// Existing native player-update thread only. At most2 rays per20ms. Uses
// private COLI data and scoped native collision-bit exclusion; no bullets.
void Refresh(std::uintptr_t player,const NativeWeapon::AimFrame& rays,bool gameplay);
bool Snapshot(NativeWeapon::AimFrame& output);
Stats Status();
}

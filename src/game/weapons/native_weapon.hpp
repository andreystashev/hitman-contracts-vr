#pragma once
#include <cstdint>
#include "game/camera/native_camera_math.hpp"

namespace NativeHandContact {struct Shape;}
namespace NativeWeapon {
struct Settings {
    bool enabled=true;
    bool directFire=true;
    float unitsPerMetre=100.f;
    float aimRangeMetres=100.f;
    float maximumMuzzleDistanceMetres=1.5f;
    void (*playEmpty)(unsigned hand)=nullptr;
};
enum class PointFailure : std::uint32_t {
    None,Hand,TrackingOwner,RawSample,RawInactive,RawStale,RigSample,RigOwner,
    RigInactive,RigStale,WristPose,MuzzleReference,MuzzleGeometry,RootPose,
    MuzzleDistance,AimRay,PreviousTarget,TriggerReleased,TriggerInvalid,DirectControl
};
struct Rejection {
    PointFailure reason=PointFailure::None;
    std::uint32_t tick=0;
    std::uintptr_t player=0,weapon=0,caller=0,rawPlayer=0,rigPlayer=0;
    int hand=-1;
    std::int32_t rawAgeMs=-1,rigAgeMs=-1;
    float muzzleDistanceUnits=-1.f;
    float trigger=0.f;
    bool rawActive=false,rigActive=false,atStart=false,ammoPreserved=false;
};
struct AimTarget {
    NativeCameraMath::Vec3 muzzle{},direction{};
    std::uint32_t tick=0;
    std::uintptr_t player=0,weapon=0;
    bool active=false;
    // Private native COLI query, never a fired projectile or guessed hit.
    bool surfaceQueried=false,surfaceHit=false;
    NativeCameraMath::Vec3 surfacePoint{};
    float surfaceDistanceUnits=0;
    std::uint32_t surfaceReference=0,surfaceTick=0;
};
struct AimFrame {AimTarget hand[2]{};};
struct ShotHit {
    std::uintptr_t reference=0,entity=0;
    NativeCameraMath::Vec3 position{};
    float distanceUnits=0.f;
    char name[64]{};
};
struct ShotTrace {
    std::uint64_t serial=0;
    std::uintptr_t player=0,weapon=0,projectile=0;
    std::uint32_t tick=0,projectiles=0,hitCount=0;
    int hand=-1;
    bool nativeCaptured=false,penetrated=false;
    NativeCameraMath::Vec3 expectedMuzzle{},expectedDirection{},nativeMuzzle{},nativeDirection{},nativeTarget{};
    float nativePrecision=0.f,muzzleErrorUnits=0.f,directionErrorDegrees=0.f,targetErrorUnits=0.f;
    ShotHit firstHit{},lastHit{};
    char weaponName[64]{};
};
struct TraceEvent {
    enum class Kind {Shot,Projectile,Impact};
    Kind kind=Kind::Shot;
    std::uint32_t tick=0;
    ShotTrace shot{};
};
struct Stats {
    bool enabled=false,installed=false,active=false;
    std::uintptr_t player=0,weapon=0;
    std::uint64_t targets=0,shots=0,starts=0,rejected=0,passthrough=0;
    std::uint64_t handTargets[2]{},handShots[2]{};
    std::uint64_t rejectedStarts=0,rejectedShots=0,ammoPreserved=0,ammoPreserveFailed=0;
    std::uint64_t gatedStarts=0,gatedShots=0;
    bool directFireInstalled=false;
    std::uint64_t directUpdates=0,directStarts[2]{},directStops[2]{},nativeStartsBlocked=0,nativeStopsSuppressed=0;
    std::uint64_t ownerlessShotsBlocked=0,ownerlessStartsBlocked=0;
    bool directArmed[2]{},directRunning[2]{};
    bool fireRootInstalled=false;
    std::uint64_t matchedRoots[2]{},rootPassthrough=0,rootRejected=0;
    float rootCorrectionUnits[2]{};
    bool leftSocketInstalled=false;
    std::uint64_t leftSocketRendered=0,leftSocketRoots=0,leftSocketRejected=0;
    float leftSocketShiftUnits=0.f;
    bool shotTraceInstalled=false;
    std::uint64_t tracedProjectiles=0,traceImpacts=0,traceRejected=0,traceEventsDropped=0;
    ShotTrace latestShot{};
    Rejection rejection{};
    Rejection gate{};
    int hand=-1;
    NativeCameraMath::Vec3 muzzle{},direction{};
    std::uint32_t tick=0;
};
using Log=void(*)(const char*);
// Install after MinHook and NativeHands/NativeRig. Source poses come from
// the actual native wrist after anatomical reach clamping. Gameplay owns
// trigger cadence, ammo, recoil, hit effects and projectile creation.
// Each equipped firearm uses its corresponding left/right wrist. Native
// firing roots include the exact renderer attachment before PosBox_Hand;
// the verified 473820 return-value hook also corrects native projectiles.
// Direct mode reads filtered HandsIPC intent on the native player-update
// thread and starts/stops each firearm independently. It consumes no mouse
// input and leaves native burst cadence, chambering and ammo updates intact.
bool Install(Settings settings,Log log);
Stats Snapshot();
// Copies durable diagnostic events in FIFO order; file IO belongs to the
// worker, never the native firing/collision thread. Bounded to256 events;
// overflow evicts the oldest event and increments Stats.traceEventsDropped.
bool PopTraceEvent(TraceEvent& output);
// Keep the marker's barrel sample current while a firearm is held idle.
void SetAimMarkersEnabled(bool value);
// Copies validated per-hand native muzzle rays. These are directions, not
// raycast hits. Safe on the render thread: this function only reads published
// module/tracking/rig snapshots and performs no game-memory or engine queries.
// Missing tracking, menus, unequipped hands or stale samples return no ray.
bool SnapshotTargets(AimFrame& output);
// Native game thread only: calculate the actual rendered barrel while idle,
// without firing or requiring a trigger/previous desktop aiming callback.
bool RefreshAim(std::uintptr_t player,std::uintptr_t item,int hand,AimTarget& output);
// Native game thread: same renderer-matched, fresh owned attachment as firing.
bool RefreshRenderedRoot(std::uintptr_t player,std::uintptr_t item,int hand,NativeCameraMath::CameraPose& output);
// Native attachment and muzzle expressed in the tracked wrist's local axes.
bool ContactOffsets(std::uintptr_t player,unsigned hand,std::uint32_t reference,NativeHandContact::Shape& shape);
// Place the free wrist at the model's authored minigun support handle.
bool MinigunSupport(std::uintptr_t player,unsigned holding,const NativeCameraMath::CameraPose& primary,
                    NativeCameraMath::CameraPose& support);
// Called before native Slip/Attach while the item still belongs to this hand.
bool BeforeHandChange(std::uintptr_t player,std::uintptr_t item,unsigned hand);
// Coherent per-hand ray plus surface depth. Native misses/unavailable query
// retain the configured direction-marker fallback in the HUD renderer.
bool SnapshotReticles(AimFrame& output);
} // namespace NativeWeapon

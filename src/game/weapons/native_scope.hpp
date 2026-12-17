#pragma once
#include <cstdint>
#include "shared/ipc/hands_ipc.hpp"
#include "game/camera/native_camera_math.hpp"
namespace NativeScope {
struct Settings {bool enabled=true,autoNearHead=true;float enterMetres=.32f,exitMetres=.45f,unitsPerMetre=100.f,aimRangeMetres=100.f;};
struct Stats {bool installed=false,active=false,supported=false;std::uint64_t updates=0,entered=0,exited=0,rejected=0,binocularViews=0,binocularTurns=0,nativeEntryBlocked=0,nativeFireBlocked=0;
    std::uintptr_t player=0,weapon=0,controller=0;float distanceMetres=0,angleDegrees=0;};
using Log=void(*)(const char*);
bool Install(Settings settings,Log log);
// Native player-update thread, after original update; no rendering or input
// injection. Physical trigger-controller/HMD proximity controls entry/exit
// through the actual retail ScopeCamera message lifecycle; model origins do
// not define a guessed lens position.
void Tick(std::uintptr_t player,const Hands::TrackingFrame* tracking,bool gameplay);
// Exact native sniper controller state, excluding the shared keyhole/binocular flag.
bool Active();
// Binoculars share the native scope controller but are state2, never a
// firearm for aim/fire. Both optical modes use the opaque native mono view.
bool BinocularActive();
bool PanelActive();
std::uintptr_t PanelEntity();
bool ExitPanel(std::uintptr_t expectedEntity);
bool OwnsWeapon(std::uintptr_t player,std::uintptr_t weapon);
// Native mono camera keeps its real origin/FOV/aperture. Only its orientation
// follows the actual one/two-hand rifle direction through the verified
// pre-entry mapping. Gun roll never banks the optical world horizon.
bool ApplyView(const NativeCameraMath::CameraPose& native,NativeCameraMath::CameraPose& output,std::uintptr_t source=0);
// Pair the rendered gameplay gaze with the exact headset sample that
// rendered it before switching to the native binocular projection.
void RememberGameplayView(std::uintptr_t player,const NativeCameraMath::CameraPose& pose,
                          const float orientation[4],long recenter,DWORD trackingTick);
// The native binocular projection keeps its lens/FOV and uses the last
// rendered gameplay eye anchor and current headset orientation.
bool ApplyBinocularView(const NativeCameraMath::CameraPose& native,NativeCameraMath::CameraPose& output,std::uintptr_t source=0);
// Same finite optical centre used by the native projectile target. Its real
// muzzle is preserved, so ordinary eye/muzzle parallax converges at this point.
bool AimTarget(std::uintptr_t player,std::uintptr_t weapon,NativeCameraMath::Vec3& output);
Stats Snapshot();
}

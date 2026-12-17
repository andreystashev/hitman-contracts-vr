#pragma once
#include <cstdint>
#include "game/camera/native_camera_math.hpp"
#include "shared/ipc/hands_ipc.hpp"

namespace NativeHands {
struct Settings {
    bool enabled=true;
    // Pose the original cumulative arm bones before native skin/shadow palettes.
    // Visible tracked hand meshes can consume VisualTargets independently.
    bool nativeArmIK=true;
    bool worldContact=true;
    float unitsPerMetre=100.f;
    float maximumReachMetres=1.25f;
};
struct VisualTargets {
    NativeCameraMath::CameraPose pose[2]{};
    NativeCameraMath::CameraPose freePose[2]{};
    float grip[2]{},trigger[2]{},unitsPerMetre=100.f;
    bool active[2]{};
    bool dialogue=false;
    bool foregrip=false;
    int minigunHand=-1;
    unsigned contactMask=0,guidedContactMask=0;
    std::uint32_t tick=0;
    std::uintptr_t player=0;
    // Same frame/reference as the controller targets, before foregrip posing.
    NativeCameraMath::CameraPose headPose{};
    NativeCameraMath::Basis trackingSpace{};
};
bool GetVisualTargets(VisualTargets& targets);
// Exact source paired with the published visual targets, for native scope
// orientation calibration. Native trigger polling must keep using raw IPC.
bool GetVisualTracking(Hands::TrackingFrame& frame);
// Camera/render thread only. This reads raw fresh input independently of
// controller position tracking, so manual turning can suspend body following.
bool ReadRightStick(float& horizontal);
struct Stats {
    bool installed=false,connected=false,hostAlive=false;
    bool fresh[2]{},owned[2]{};
    std::uint64_t applied[2]{},released=0,interrupted=0,rejected=0;
    std::uint64_t contactFrames=0,palmContacts=0,itemContacts=0;
    float contactMm=0.f;
    std::uintptr_t player=0;
};
using Log=void(*)(const char*);
// Call after MinHook initialization. All addresses and ABIs are specific to
// the supported retail Contracts executable and verified before enabling.
bool Configure(Settings settings,Log log);
// Game camera/render thread only. base supplies the untracked reference axes;
// trackedCenter is the actual VR head position WITHOUT an eye/IPD offset.
// controllerOrigin shares its certified tracking displacement and can omit
// the synthetic neck clearance applied only to the viewing position.
void Apply(std::uintptr_t player,const NativeCameraMath::CameraPose& base,
           const NativeCameraMath::CameraPose& trackedCenter,
           NativeCameraMath::Quat referenceOrientation,std::uint32_t recenterAck,
           const NativeCameraMath::Vec3* cameraHeadTracking=nullptr,std::uint64_t cameraPair=0,
           bool dialogue=false,const NativeCameraMath::Vec3* controllerOrigin=nullptr);
// Same thread, on menus, tracking loss, camera changes, or leaving VR.
// Discards pending tracking; original animation rebuilds the bones next update.
// Only the verified owned sniper view may retain its foregrip toggle while
// hiding the rig. Menus, tracking loss and camera changes use the default.
void Suspend(bool preserveSupport=false);
Stats Snapshot();
} // namespace NativeHands

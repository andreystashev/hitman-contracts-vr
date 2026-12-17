#pragma once
#include <cstdint>
#include "game/camera/native_camera_math.hpp"

namespace NativeHeadSkinMath { struct Matrix; }
namespace NativeRig {
using NativeCameraMath::Vec3;
using NativeCameraMath::CameraPose;
struct ArmPose {
    Vec3 shoulder{},elbow{};
    CameraPose wrist{};
    bool active=false,holding=false;
    // Same solved world-space skeleton as wrist/skin/shadows. Native order:
    // thumb, index, middle, ring, pinky; three phalange joints per finger.
    CameraPose fingers[5][3]{};
    bool fingersValid=false;
};
struct VisualFrame {
    ArmPose arm[2]{};
    std::uint32_t tick=0;
    std::uintptr_t player=0,bones=0;
};
struct AuthoredFrame {
    // Original animation/constraint wrists, captured before VR overwrites.
    // Used only to retain the weapon-specific native support-hand socket.
    CameraPose wrist[2]{};
    std::uint32_t tick=0,rightReference=0;
    std::uintptr_t player=0;
};
struct Stats {
    bool installed=false;
    std::uint64_t calls=0,playerCalls=0,applied[2]{},rejected=0,clamped[2]{};
    std::uint64_t fingerFrames[2]{},restFrames[2]{};
    std::uint64_t nativeMeleePasses=0;
    std::uint64_t nativeHandAnimationPasses[2]{};
    float targetError[2]{};
    std::uintptr_t player=0,bones=0;
};
using Log=void(*)(const char*);
// Hook the verified cumulative-bone stage, after native constraints and before
// native skin palette generation. The original game's bones are modified;
// this is not an additional rendered arm or shadow proxy.
bool Install(bool enabled,Log log);
void Suspend();
// Actual world-space joints and wrist basis just written to the native rig.
// Use this complete sample for connected-arm rendering: it includes anatomical
// reach clamping and the same animation-stage latency as the native mesh.
bool VisualSnapshot(VisualFrame& output);
bool AuthoredSnapshot(AuthoredFrame& output);
// Fit tracked wrists to native shoulder positions and reach in the private
// reflection palette for the current player.
std::uintptr_t ReflectionGeometry();
bool ApplyReflectionPalette(std::uintptr_t player,std::uintptr_t bones,unsigned count,NativeHeadSkinMath::Matrix* palette);
Stats Snapshot();
} // namespace NativeRig

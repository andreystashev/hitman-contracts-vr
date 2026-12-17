#pragma once
#include "native_camera_math.hpp"

// Alternating eyes are rendered by two real native simulation frames. Freeze
// sensor/local eye calibration across that pair, not the player's world root:
// running can advance the body5-8cm before the second eye is rendered.
namespace NativeCameraRootMotion {
using namespace NativeCameraMath;
inline bool Delta(Vec3 captured,Vec3 current,float units,Vec3& output) {
    if(!Finite(captured)||!Finite(current)||!std::isfinite(units)||units<=0)return false;
    const Vec3 delta=Subtract(current,captured);
    // Pair lifetime is at most100ms. Larger movement is a teleport/cache
    // discontinuity and must create a fresh pair, never stretch a stale one.
    if(Dot(delta,delta)>.5f*.5f*units*units)return false;
    output=delta;return true;
}
inline bool Follow(const CameraPose& captured,Vec3 rootDelta,CameraPose& output) {
    if(!ValidatePose(captured,.05f)||!Finite(rootDelta))return false;
    CameraPose next=captured;next.position=Add(next.position,rootDelta);
    if(!ValidatePose(next,.05f))return false;
    output=next;return true;
}
}

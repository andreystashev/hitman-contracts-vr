#pragma once
#include <cstdint>

namespace NativeAimPose {
enum class GateReason : unsigned { None,Arguments,Owner,Resources,ContextOrAction,Tracking,RestoreIdentity };
constexpr unsigned GateCount=6;
struct Stats {
    bool installed=false;
    std::uint64_t suppressed=0,passthrough=0,rejected=0;
    std::uintptr_t lastPlayer=0,lastClip=0;
    unsigned lastRestoredBones=0;
    std::uint64_t candidateCalls=0,gateCounts[GateCount]{};
    unsigned lastGateReason=0;
};
using Log=void(*)(const char*);
// Preserve native locomotion/body/head channels across the weapon-aim
// overlay only. Native upper-arm/finger aim channels and later action
// overlays remain authored; the native tracked rig still drives the arms.
bool Install(bool enabled,Log log);
Stats Snapshot();
}

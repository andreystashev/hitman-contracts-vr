#pragma once
#include <cstdint>
#include "game/character/native_hands.hpp"

namespace NativeTwoHand {
struct Settings {
    bool enabled=true;
    float unitsPerMetre=100.f,foregripMetres=.30f,captureMetres=.20f;
};
struct Stats {
    bool installed=false,enabled=false,active=false,eligible=false,armed=false,authored=false;
    std::uintptr_t player=0,weapon=0;
    std::uint64_t updates=0,captures=0,releases=0,rejected=0;
    float distanceMetres=0,separationMetres=0;
    NativeCameraMath::Vec3 supportLocal{}; // native units, right-wrist local
    int supportHand=-1;
    bool captureReady=false;
};
using Log=void(*)(const char*);
bool Configure(Settings settings,Log log);
// Camera/render thread, once after both raw controller targets are built and
// BEFORE NativeHands publishes them. Right wrist POSITION and native weapon
// sockets remain unchanged; only a freshly captured long-gun support changes
// its direction. The support position/rotation come from this weapon's actual
// native animation, captured before VR skeletal overrides; no fixed-distance
// foregrip is substituted when that original pose is unavailable.
void Constrain(std::uintptr_t player,const Hands::TrackingFrame& tracking,NativeHands::VisualTargets& targets);
// Owned native sniper view hides the rig but retains the same captured
// support/socket only while the left grip remains physically held.
void TickOptical(std::uintptr_t player,std::uintptr_t weapon,const Hands::TrackingFrame* tracking,bool allowed);
// Proper device rows after the SAME bimanual rotation as the rendered rifle.
// With no captured support this is the unchanged right-controller rotation.
bool ControllerRotation(std::uintptr_t player,std::uintptr_t weapon,const Hands::TrackingFrame& tracking,float rows[9]);
// Same render thread; NativeHands::Suspend must release the gesture as well.
// Resuming while grip is held cannot capture until physical neutral.
void Suspend();
Stats Snapshot();
}

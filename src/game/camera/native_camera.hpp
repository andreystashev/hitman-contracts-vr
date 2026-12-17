#pragma once
#include <cstdint>
#include "game/core/vr_bridge.hpp"
#include "native_camera_math.hpp"

namespace NativeCamera {
struct Settings {
    bool enabled=true,autoFirstPerson=true,levelHorizon=true;
    // OpenGL duplicates GPU draws around a single center camera per game tick.
    bool sameFrameStereo=false;
    bool headBoneAnchor=true;
    bool bodyYawFollow=true;
    float manualTurnDeadzone=.35f;
    bool actionView=true;
    bool dialogView=true;
    // Physical sideways head travel is bounded around the native eye anchor.
    float unitsPerMetre=100.f,nearMetres=.05f,maxLeanMetres=.35f;
    float eyeForwardMetres=0.f,eyeHeightMetres=0.f;
    float runningBobSmoothingMs=160.f,runningBobMaximumMetres=.075f;
    float renderFovScale=1.18f,cullingFovScale=1.1f;
    float actionBackMetres=.65f,actionUpMetres=.12f;
    bool protectiveHoodCutout=false;
};
struct Frame {
    bool cameraApplied=false,projectionApplied=false;
    bool actionView=false;
    bool firstPersonDialog=false;
    bool firstPersonAction=false;
    unsigned eye=0;
    std::uint64_t pair=0;
    VRBridge::Tracking tracking{};
    float fov[4]{};
    NativeCameraMath::CameraPose eyePose{};
    NativeCameraMath::Vec3 headCenter{};
    bool headCenterValid=false;
    NativeCameraMath::Vec3 bodyLean{};
    float projection[16]{};
};
struct Stats {
    bool installed=false;
    std::uint64_t calls=0,applied=0,projections=0,clipUpdates=0,firstPersonRequests=0,rejected=0;
    std::uint64_t headAnchors=0;
    std::uint64_t eyeAnchors=0;
    std::uint64_t actionFrames=0,actionOffsets=0;
    bool keyholeVerified=false;
    std::uint64_t keyholeFrames=0;
    std::uint64_t keyholePanelRequests=0;
    std::uint64_t scopePanelRequests=0,dialogFrames=0;
    bool assemblyVerified=false,nightvisionVerified=false;
    bool cinematicVerified=false;
    std::uint64_t cinematicFrames=0;
    std::uint64_t assemblyFrames=0,nightvisionFrames=0;
    std::uint64_t rootMotionFrames=0,rootMotionResets=0;
    float rootMotionMetres[3]{};
    std::uint64_t stableHeightFrames=0;
    bool heightStanceVerified=false;
    float animatedEyeHeight=0,stableEyeHeight=0;
    bool runningBobVerified=false,runningBobActive=false;
    std::uint64_t runningBobFrames=0,runningBobResets=0;
    float runningBobCorrectionMetres=0;
    std::uintptr_t source=0,sourceVtable=0,renderCamera=0,player=0;
    unsigned playerMode=0;
    std::uint32_t gameplayTick=0;
    float headLeanMetres[3]{},unclampedHeadLeanMetres=0;
    std::uint64_t headLeanSweeps=0,headLeanContacts=0,headLeanUnavailable=0;
    float bodyYawConsumed=0,bodyYawError=0,bodyYawCommand=0;
};
using Log=void(*)(const char*);
bool Install(Settings settings,Log log);
void Boundary();
Frame CurrentFrame();
void Published();
// Native D3D8 renders a second view from the already sampled gameplay pose.
// The right-eye translation belongs only to the copied CameraSpace.
struct RenderPair {
    std::uintptr_t camera=0;
    Frame left{},right{};
};
bool PrepareRenderPair(RenderPair&);
bool EyePublished(const RenderPair&,unsigned eye);
void BeginRightEye(const RenderPair&);
void EndRenderPair();
Stats Snapshot();
// Only call on the game's camera/render thread.
bool MenuActive();
bool CinematicActive();
std::uint64_t ScriptedFrames();
long InputContext();
// Main/render thread: a VERIFIED native camera-mode stack currently owns a
// non-gameplay shot. Allows an explicit completed-frame fallback if that
// native renderer bypasses our pose/projection hooks; not a stale-frame lease.
bool ActionViewActive();
bool WorldActionOwnsBody(std::uintptr_t player=0);
bool AllowsTransitionFrame(const Frame& frame);
void ReportActionPresentation(const Frame& frame,const char* route);
// Exact owned native sniper assembly which retains mode1. Its observer needs
// the world body primitive while the head/arm animation stays entirely native.
bool AssemblyViewActive();
bool DisguiseViewActive();
// Scope/keyhole apertures are native screen-space masks. Publish a complete
// mono frame with an opaque full-eye host layer, never a stereo scene/quad.
bool PanelActive();
// CPU HUD projection belongs to a verified copy of the current main camera.
bool IsMainSpace(std::uintptr_t space);
}

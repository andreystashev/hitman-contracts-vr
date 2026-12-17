#pragma once
#include <cstdint>

namespace NativeAimUI {
struct Settings {bool hideNativeCrosshair=true;};
struct Stats {
    bool installed=false,enabled=false;
    std::uint64_t visibilityCalls=0,modeCalls=0,hidden=0,passthrough=0,rejected=0;
    std::uintptr_t hud=0;
    bool reticlesInstalled=false,crosshairs=false;
    std::uint64_t renderCalls=0,nativeSprites=0,renderRejected=0;
    // HUD draw-list preparation precedes GPU projection setup. Report that
    // legitimate path separately from genuinely missing camera/aim data.
    std::uint64_t projectionFromFov=0,skipNoFrame=0,skipNotOwned=0,skipNoAim=0,skipOffscreen=0;
    unsigned renderFrameFlags=0; // camera=1, GPU projection=2, action=4
    std::uint64_t originalBatchesCleared=0,skipDuplicate=0,skipWrongSpace=0,aimPairs=0;
    int atlasMode=0;
    float projected[2][2]{};
};
using Log=void(*)(const char*);
// Install the signature-verified ZOnScreenDisplay render hook and, when
// requested, the native crosshair setters. MinHook must already be initialized.
bool Install(Settings settings,Log log);
Stats Snapshot();
// Final ZOnScreenDisplay texture-loop gate, after native layout/update has
// rebuilt its persistent batches. Only the original flat centre reticles
// (43/44) are suppressed; real optical panels keep their own atlas.
bool ShouldSkipNativeReticle(void* hud,unsigned textureIndex);
// Hot mod.ini preference. Sprites come from the original native HUD atlas;
// each equipped weapon retains its own finite world aim point and stereo.
void SetCrosshairs(bool enabled,float distanceMetres=5.f,float unitsPerMetre=100.f);
} // namespace NativeAimUI

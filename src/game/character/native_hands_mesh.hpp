#pragma once
#include <cstdint>
#include "game/camera/native_camera_math.hpp"
struct IDirect3DDevice8;
struct IDirect3DSurface8;
namespace NativeHandsMesh {
struct Stats {
    std::uint64_t frames=0,hands=0,failures=0,noDepth=0,aimRays=0;
    std::uint64_t nativeFingerHands=0,fallbackHands=0;
    std::uint64_t crosshairs=0;
};
// Call on the D3D8 render thread, before capture/Present. eye is the actual
// tracked eye camera and projection is the SAME 16 floats the native camera
// projection hook emitted. Hands/legacy rays use native scene depth. Optional
// reticles are drawn separately by NativeAimUI using original game sprites.
// The crosshairs preference suppresses legacy rays here; no procedural
// substitute is drawn. Restores the complete D3D8 state,
// including explicit render-target/depth/viewport restoration. No persistent
// D3D resources are allocated.
bool Draw(IDirect3DDevice8* device,const NativeCameraMath::CameraPose& eye,
          const float projection[16],float unitsPerMetre,bool aimRays=false,float aimRayLengthMetres=5.f,bool drawHands=true,
          bool crosshairs=false,float crosshairDistanceMetres=5.f,IDirect3DSurface8* sceneDepth=nullptr);
bool PrepareStockShell();
bool PrepareStockCartridges();
void Reset();
Stats Snapshot();
} // namespace NativeHandsMesh

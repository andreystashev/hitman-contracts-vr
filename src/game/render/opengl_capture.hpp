#pragma once
#include "shared/ipc/vr_ipc.hpp"
#include "game/core/native_perf.hpp"

namespace OpenGLCapture {
struct View {
    VRIPC::EyeMetadata eyes[2]{};
    float offsets[2][3]{};
    float unitsPerMetre=100.f,nearUnits=5.f;
    bool scene=false;
    // Explicit transition/loading lease from the native view adapter. Only
    // actual raster content may be shown, never an arbitrary desktop frame.
    bool rasterOnly=false;
};
using Prepare=bool(*)(View&);
// pixels==nullptr reports an already-published GPU scene (bookkeeping only).
using Publish=bool(*)(unsigned,const VRIPC::EyeMetadata&,const std::uint8_t*);
using Boundary=void(*)();
using Log=void(*)(const char*);
struct Stats {
    bool installed=false,enabled=false,context=false,framebuffers=false;
    std::uint64_t presents=0,draws=0,replayed=0,pairs=0,panels=0,rejected=0,failures=0;
    std::uint64_t worldDraws=0,screenDraws=0,panelOverrides=0;
    std::uint64_t rasterDraws=0,frontPanels=0,emptyPanelsSkipped=0,originalDraws=0;
    // captureTime includes readback, pixel transforms and sink callbacks.
    // These three are disjoint subsets accumulated per captured pair/panel. Replay
    // and original indexed/raster draw samples are per graphics operation;
    // gameTime includes those operations between presentation boundaries.
    NativePerf::Sample captureTime{},readbackTime{},pixelTransformTime{},callbackTime{},replayTime{},presentTime{},frameInterval{},gameTime{},originalDrawTime{};
    bool gammaLoaded=false;
    bool gpuRequested=false;
    std::uint64_t gpuCopies=0,gpuBusy=0,gpuFailures=0,cpuReadbacks=0;
    const char* gpuReason="disabled";
    unsigned width=0,height=0;
};
// Patches only the supported game's GL imports. Does not detour WineD3D,
// system OpenGL or any game simulation function. Must outlive the process.
bool Install(Prepare,Publish,Boundary,Log);
void SetEnabled(bool);
void SetDisableVSync(bool);
void SetGPUEnabled(bool);
void SetGPUReady(bool(*)());
Stats Snapshot();
}

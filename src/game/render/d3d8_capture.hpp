#pragma once
#include <cstdint>
#include "game/core/native_perf.hpp"

struct IDirect3DDevice8;
struct IDirect3DSurface8;

// Hooks an existing D3D8 game's presentation methods. MinHook must already be
// initialized. The hook targets the shared IDirect3DDevice8 implementation in
// the d3d8 module the game loaded (the Steam release ships a Wine wined3d
// wrapper in the game folder; a probe device from the same module exposes the
// same vtable code addresses).
namespace D3D8Capture {
// Pixels are borrowed until the synchronous callback returns. Stride may
// include row padding; forceOpaque requests alpha normalization by the sink.
using FrameCallback = bool (*)(const std::uint8_t* bgra, bool forceOpaque,
                              std::uint32_t width, std::uint32_t height,
                              std::uint32_t stride, std::uint64_t frameId,
                              std::uint32_t tick, void* user);
using FrameBoundaryCallback = void (*)(void* user);
using BeforeCaptureCallback = void (*)(IDirect3DDevice8* device,void* user);
// True means this frame was handled (published or dropped nonblocking) by
// GPU transport; false retains the established CPU capture fallback.
using GPUFrameCallback = bool (*)(IDirect3DDevice8* device,void* user);
void SetGPUCallbacks(GPUFrameCallback frame,void (*reset)(),void (*idle)()=nullptr);
bool IsSystemD3D8();
bool NativePairReady();
void UpdateNativeWindow(bool streaming);
enum class DesktopPresent { Native, Suppress, CheckDevice };
using PresentPolicy = DesktopPresent (*)(IDirect3DDevice8*,bool hiddenSystemWindow);
void SetPresentPolicy(PresentPolicy present,void (*result)(IDirect3DDevice8*,bool));
enum class PairTransfer { Staged, Deferred, Lockable, Automatic };
using PairPixels = bool (*)(const std::uint8_t* left,const std::uint8_t* right,unsigned stride,bool deferred);
void SetPairReadback(int (*eye)(IDirect3DDevice8*),bool (*leftQueued)(std::uint32_t),
                     bool (*rightQueued)(unsigned width,unsigned height,bool deferred),PairPixels publish,PairTransfer transfer);
// Optional scene draw hooks attach to the same backend implementation as
// capture. Release their default-pool resources before the native Reset.
void SetDeviceCallbacks(void (*attach)(IDirect3DDevice8*),void (*reset)());
// kind 0 = D3DTS_VIEW, 1 = D3DTS_PROJECTION. The matrix is modified in
// place (row-major D3DMATRIX); return false to pass the original through.
// Called on the game's render thread inside the device call.
using TransformCallback = bool (*)(int kind, float matrix[16], void* user);
// A block of vertex shader constants (registerCount 4-float rows) uploaded
// by one SetVertexShaderConstant call. Modify in place; return false to send
// the original data unmodified.
using ConstantCallback = bool (*)(float* rows, unsigned registerCount, void* user);

struct Stats {
    bool installed;
    bool enabled;
    bool presentHook;
    bool resetHook;
    bool transformHook;
    bool constantHook;
    std::uint64_t presents;
    std::uint64_t captured;
    std::uint64_t callbackDrops;
    std::uint64_t failures;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t multisampleType;
    std::int32_t lastCaptureResult;
    std::int32_t lastPresentResult;
    std::int32_t installResult;
    std::int32_t formatCode;
    NativePerf::Sample captureTime{},readbackTime{},callbackTime{},presentTime{},frameInterval{};
    // Disjoint parts omitted by captureTime: optional overlay before readback,
    // frame-boundary work, and native game/driver work between our hooks.
    NativePerf::Sample beforeCaptureTime{},boundaryTime{},gameTime{};
    // Same render-thread interval as gameTime, using kernel+user CPU time.
    // Scheduler accounting is coarse; compare recent multi-frame averages.
    NativePerf::Sample gameCpuTime{};
    std::uint64_t gameCpuReadFailures=0,gameCpuInvalidIntervals=0;
    std::uint32_t deviceBehaviorFlags=0,deviceAdapterOrdinal=0,deviceType=0;
    bool deviceParametersKnown=false;
    std::uint64_t directBackbufferReadbacks=0,systemMemoryReadbacks=0,directBackbufferRejected=0;
    std::uint64_t pairReadbacks=0,pairReadbackFailures=0;
    std::uint64_t deferredPairReadbacks=0,lockablePairReadbacks=0;
    std::uint64_t hiddenPresentsSkipped=0,nativeWindowRestores=0;
    bool systemD3D8=false;
    bool wineBackend=false,swapControlAvailable=false;
    // Before is the first observed real game interval; After is the latest.
    std::int32_t swapIntervalBefore=-2,swapIntervalAfter=-2;
    std::uint64_t swapIntervalChanges=0,swapIntervalRestores=0,swapIntervalFailures=0;
};

// d3d8Path optionally names the d3d8 module to probe (absolute path selects
// the game folder's Wine wrapper for tests outside the game). A null path uses
// the module the process already loaded, loading "d3d8.dll" if needed.
// onTransform, when set, intercepts every VIEW/PROJECTION SetTransform.
// onConstants, when set, intercepts vertex shader constant uploads.
bool Install(FrameCallback callback, void* user,
             FrameBoundaryCallback boundary = nullptr,
             TransformCallback onTransform = nullptr,
             void* transformUser = nullptr,
             ConstantCallback onConstants = nullptr,
             void* constantUser = nullptr,
             const wchar_t* d3d8Path = nullptr,
             BeforeCaptureCallback beforeCapture = nullptr,
             IDirect3DDevice8* existingDevice = nullptr);
void SetEnabled(bool enabled);
// Only the known Wine backend's current, device-owned WGL window is changed.
// Disabling capture/the option restores its prior interval on the render thread.
void SetDisableVSync(bool disable);
// -1: system D3D8 only; 0: legacy CopyRects; 1: try any backend. Never changes
// device creation flags. A rejected lock is cached until device/Reset change.
void SetDirectReadbackPolicy(int policy);
Stats Snapshot();
} // namespace D3D8Capture

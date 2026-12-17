#pragma once

#include <d3d11.h>

// Internal compositor values for OpenXR and host fixtures. The spelling
// matches the common host's call sites. These types never cross the LibOVR ABI.
#define OVR_CDECL __cdecl
constexpr bool OVR_SUCCESS(int result) { return result >= 0; }
constexpr bool OVR_FAILURE(int result) { return result < 0; }

using ovrResult = int;
constexpr ovrResult ovrSuccess = 0;
constexpr ovrResult ovrError_MemoryAllocationFailure = -1000;
constexpr ovrResult ovrError_InvalidParameter = -1005;
constexpr ovrResult ovrError_InvalidOperation = -1015;
constexpr ovrResult ovrError_DisplayLost = -6000;
constexpr ovrResult ovrError_RuntimeException = -7000;

using ovrSession = struct HostSession*;
using ovrTextureSwapChain = struct HostSwapChain*;
using ovrMirrorTexture = struct HostMirror*;
using ovrBool = bool;
constexpr bool ovrFalse = false;
struct ovrInitParams {};
struct ovrGraphicsLuid { unsigned char Reserved[sizeof(LUID)]; };
struct ovrErrorInfo { ovrResult Result; char ErrorString[512]; };

struct ovrVector2f { float x, y; };
struct ovrVector3f { float x, y, z; };
struct ovrQuatf { float x, y, z, w; };
struct ovrPosef { ovrQuatf Orientation; ovrVector3f Position; };
struct HostTimedPose { ovrPosef ThePose; double TimeInSeconds; };
struct ovrSizei { int w, h; };
struct HostPixel { int x, y; };
struct ovrRecti { HostPixel Pos; ovrSizei Size; };
struct ovrFovPort { float UpTan, DownTan, LeftTan, RightTan; };

enum ovrEyeType { ovrEye_Left, ovrEye_Right };
enum ovrTrackingOrigin { ovrTrackingOrigin_FloorLevel };
struct ovrEyeRenderDesc {
    ovrEyeType Eye;
    ovrFovPort Fov;
    ovrVector3f HmdToEyeOffset;
};
struct ovrHmdDesc {
    char ProductName[64];
    float DisplayRefreshRate;
    ovrFovPort DefaultEyeFov[2];
};
struct ovrSessionStatus {
    bool HmdPresent, HmdMounted, IsVisible, ShouldQuit, ShouldRecenter, DisplayLost;
};
struct ovrTrackingState {
    HostTimedPose HeadPose, HandPoses[2];
    unsigned StatusFlags, HandStatusFlags[2];
};
constexpr unsigned ovrStatus_OrientationTracked = 1;
constexpr unsigned ovrStatus_PositionTracked = 2;
constexpr unsigned ovrHand_Left = 0;

// The hands IPC retains the original wire flags for compatibility.
enum ovrControllerType {
    ovrControllerType_LTouch = 1,
    ovrControllerType_RTouch = 2,
    ovrControllerType_Touch = 3
};
constexpr unsigned ovrButton_A = 0x1, ovrButton_B = 0x2, ovrButton_RThumb = 0x4;
constexpr unsigned ovrButton_X = 0x100, ovrButton_Y = 0x200, ovrButton_LThumb = 0x400;
constexpr unsigned ovrButton_Enter = 0x100000;
constexpr unsigned ovrButton_LMask = 0x100f00, ovrButton_RMask = 0xf;
constexpr unsigned ovrTouch_LButtonMask = 0x1f00, ovrTouch_RButtonMask = 0x1f;
constexpr unsigned ovrTouch_LPoseMask = 0x6000, ovrTouch_RPoseMask = 0x60;
struct ovrInputState {
    double TimeInSeconds;
    ovrControllerType ControllerType;
    unsigned Buttons, Touches;
    float IndexTrigger[2], HandTrigger[2];
    ovrVector2f Thumbstick[2];
};

enum ovrTextureFormat { OVR_FORMAT_B8G8R8A8_UNORM_SRGB };
enum HostTextureType { ovrTexture_2D };
constexpr unsigned ovrTextureBind_DX_RenderTarget = 1, ovrTextureMisc_DX_Typeless = 1;
struct ovrTextureSwapChainDesc {
    HostTextureType Type;
    ovrTextureFormat Format;
    int ArraySize, Width, Height, MipLevels, SampleCount;
    bool StaticImage;
    unsigned MiscFlags, BindFlags;
};

enum HostLayerType { HostLayerNone, ovrLayerType_EyeFov, ovrLayerType_Quad };
constexpr unsigned ovrLayerFlag_HighQuality = 1, ovrLayerFlag_HeadLocked = 2;
struct ovrLayerHeader { HostLayerType Type; unsigned Flags; };
struct ovrLayerEyeFov {
    ovrLayerHeader Header;
    ovrTextureSwapChain ColorTexture[2];
    ovrRecti Viewport[2];
    ovrFovPort Fov[2];
    ovrPosef RenderPose[2];
    double SensorSampleTime;
};
struct ovrLayerQuad {
    ovrLayerHeader Header;
    ovrTextureSwapChain ColorTexture;
    ovrRecti Viewport;
    ovrPosef QuadPoseCenter;
    ovrVector2f QuadSize;
};
struct ovrViewScaleDesc {
    ovrVector3f HmdToEyeOffset[2];
    float HmdSpaceToWorldScaleInMeters;
};

namespace HostApi {
using Initialize = ovrResult(*)(const ovrInitParams*);
using Shutdown = void(*)();
using Create = ovrResult(*)(ovrSession*, ovrGraphicsLuid*);
using Destroy = void(*)(ovrSession);
using SetOrigin = ovrResult(*)(ovrSession, ovrTrackingOrigin);
using Hmd = ovrHmdDesc(*)(ovrSession);
using Eye = ovrEyeRenderDesc(*)(ovrSession, ovrEyeType, ovrFovPort);
using Size = ovrSizei(*)(ovrSession, ovrEyeType, ovrFovPort, float);
using Tracking = ovrTrackingState(*)(ovrSession, double, ovrBool);
using Time = double(*)();
using DisplayTime = double(*)(ovrSession, long long);
using Status = ovrResult(*)(ovrSession, ovrSessionStatus*);
using ErrorInfo = void(*)(ovrErrorInfo*);
using Recenter = ovrResult(*)(ovrSession);
using Input = ovrResult(*)(ovrSession, ovrControllerType, ovrInputState*);
using CreateChain = ovrResult(*)(ovrSession, IUnknown*, const ovrTextureSwapChainDesc*, ovrTextureSwapChain*);
using ChainLength = ovrResult(*)(ovrSession, ovrTextureSwapChain, int*);
using ChainIndex = ChainLength;
using ChainBuffer = ovrResult(*)(ovrSession, ovrTextureSwapChain, int, IID, void**);
using CommitChain = ovrResult(*)(ovrSession, ovrTextureSwapChain);
using DestroyChain = void(*)(ovrSession, ovrTextureSwapChain);
using Submit = ovrResult(*)(ovrSession, long long, const ovrViewScaleDesc*, const ovrLayerHeader* const*, unsigned);
using MirrorBuffer = ovrResult(*)(ovrSession, ovrMirrorTexture, IID, void**);
using DestroyMirror = void(*)(ovrSession, ovrMirrorTexture);
}

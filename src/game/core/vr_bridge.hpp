#pragma once
#include "shared/ipc/vr_ipc.hpp"

namespace VRBridge {
using LogCallback=void(*)(const char*);
struct Stats {
    bool requested,running,ready;
    LONG error,submitted,visible,hmdPresent;
    std::uint32_t leftSequence,rightSequence;
    float ipdMeters;
};
// Live tracking sample published by the host (VR space: x right, y up,
// z backward; forward is -z). Valid for 250 ms after trackingTick.
struct Tracking {
    bool valid;
    bool busy; // a writer overlapped the read; different from explicit invalid tracking
    float orientation[4]; // x,y,z,w
    float position[3];    // metres from the recentered floor origin
    DWORD tick;
};
void Initialize(const wchar_t* folder,LogCallback log);
// Avoid the host's intermediate CPU pixel copy; D3D8 readback is unchanged.
void SetDirectUploadEnabled(bool enabled);
bool Requested();
void Request(bool enable);
void Tick();
void SetPanelSize(unsigned widthMm,unsigned distanceMm);
void SetInputContext(LONG context);
void SetNativeInteractionsEnabled(bool enabled);
void SetNativeReloadEnabled(bool enabled);
void SetMovementYaw(float radians,float bodyTurn=0.f);
bool Ready();
// Copies the host-published per-eye offset (metres) and FOV tangents.
bool EyeConfig(int eye,float* offset,float* fov);
// Latest host tracking sample; valid=false while the host is silent.
Tracking HeadPose();
// Asks the selected compositor to recenter; ack increments on completion.
void RequestRecenter();
long RecenterAck();
// Called with the accepted eye mask after storage/lease acquisition and before
// its completed CPU frame becomes visible. Rejected frames never call it.
using BeforePublishCallback=void(*)(unsigned eyeMask);
bool PublishPair(const VRIPC::EyeMetadata (&eyes)[2],const std::uint8_t* left,const std::uint8_t* right,
                 std::uint32_t sourceStride,BeforePublishCallback beforePublish=nullptr);
bool Publish(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels,
             std::uint32_t sourceStride=0,bool forceOpaque=false,unsigned opaqueEdgeRows=0,
             BeforePublishCallback beforePublish=nullptr);
Stats Snapshot();
}

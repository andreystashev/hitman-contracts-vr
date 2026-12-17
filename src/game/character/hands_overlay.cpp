// HandsOverlay: stage-A 6DOF hand markers for Hitman Contracts VR.
// See HANDS-6DOF-PLAN-RU.md. The marker projection must stay consistent with
// BuildCameraDelta/OnTransform in contracts_vr.cpp: the delta matrix is built
// there and passed in, so only the tracking->old-camera mapping (x,y,-z)*
// unitsPerMetre lives here.
#include "hands_overlay.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace HandsOverlay {
namespace {

std::atomic<HandsIPC::SharedTracking*> shared{nullptr};
Hands::TrackingFrame frame{};   // render thread only (OnBoundary/Stamp)
std::atomic<std::uint64_t> stamped{0};

struct MarkerStyle {
    // BGRA bytes for the captured A8R8G8B8 backbuffer.
    unsigned char edge[4], core[4];
};

void StampDisc(std::uint8_t* bgra, std::uint32_t width, std::uint32_t height,
               std::uint32_t stride, float cx, float cy, float radius,
               const MarkerStyle& style) {
    const long minX=static_cast<long>(std::floor(cx-radius)),maxX=static_cast<long>(std::ceil(cx+radius));
    const long minY=static_cast<long>(std::floor(cy-radius)),maxY=static_cast<long>(std::ceil(cy+radius));
    if(maxX<0||minY<0||minX>=static_cast<long>(width)||minY>=static_cast<long>(height))return;
    const float radiusSq=radius*radius,edgeSq=(radius-1.4f)*(radius-1.4f);
    for(long y=std::max(minY,0l);y<=maxY&&y<static_cast<long>(height);++y) {
        const float dy=static_cast<float>(y)-cy;
        std::uint8_t* row=bgra+static_cast<std::size_t>(y)*stride;
        for(long x=std::max(minX,0l);x<=maxX&&x<static_cast<long>(width);++x) {
            const float dx=static_cast<float>(x)-cx;
            const float distanceSq=dx*dx+dy*dy;
            if(distanceSq>radiusSq)continue;
            const unsigned char* color=distanceSq>edgeSq?style.edge:style.core;
            std::uint8_t* pixel=row+static_cast<std::size_t>(x)*4;
            pixel[0]=color[0];pixel[1]=color[1];pixel[2]=color[2];pixel[3]=255;
        }
    }
}

// Projects one tracking-space position through the frame's camera delta and
// per-eye frustum. Returns false when the point is behind the near plane or
// off-screen.
bool ProjectMarker(const float position[3], const float delta[16], const float fov[4],
                   float unitsPerMetre, float minDepthUnits,
                   std::uint32_t width, std::uint32_t height, float& outX, float& outY) {
    // Tracking space (x right, y up, -z forward) onto the old game camera
    // frame (x right, y up, +z forward), in world units — the same mapping
    // the lean term of BuildCameraDelta assumes.
    const float v[3]={position[0]*unitsPerMetre,position[1]*unitsPerMetre,
                      -position[2]*unitsPerMetre,};
    // Row-vector homogeneous transform u = (v,1)*delta.
    const float u[3]={
        v[0]*delta[0]+v[1]*delta[4]+v[2]*delta[8]+delta[12],
        v[0]*delta[1]+v[1]*delta[5]+v[2]*delta[9]+delta[13],
        v[0]*delta[2]+v[1]*delta[6]+v[2]*delta[10]+delta[14],
    };
    if(!(std::isfinite(u[0])&&std::isfinite(u[1])&&std::isfinite(u[2])))return false;
    if(u[2]<=minDepthUnits)return false;
    // Off-center LH frustum the projection hook installed for this eye:
    // ndc = (u.xy/u.z)*2/(R+L or U+D) - (R-L or U-D)/(R+L or U+D).
    const float sumX=fov[0]+fov[1],sumY=fov[2]+fov[3];
    if(sumX<=1e-4f||sumY<=1e-4f)return false;
    const float ndcX=(u[0]/u[2])*2.f/sumX-(fov[1]-fov[0])/sumX;
    const float ndcY=(u[1]/u[2])*2.f/sumY-(fov[2]-fov[3])/sumY;
    if(ndcX<=-1.05f||ndcX>=1.05f||ndcY<=-1.05f||ndcY>=1.05f)return false;
    outX=(ndcX+1.f)*0.5f*static_cast<float>(width);
    outY=(1.f-ndcY)*0.5f*static_cast<float>(height);
    return true;
}

} // namespace

void Tick() {
    if(shared.load(std::memory_order_acquire))return;
    if(HandsIPC::SharedTracking* opened=HandsIPC::OpenConsumer(GetCurrentProcessId()))
        shared.store(opened,std::memory_order_release);
}

void OnBoundary() {
    HandsIPC::SharedTracking* producer=shared.load(std::memory_order_acquire);
    if(producer)HandsIPC::ReadFrame(producer,frame);
}

bool Stamp(std::uint8_t* bgra, std::uint32_t width, std::uint32_t height,
           std::uint32_t stride, const float delta[16], const float fov[4],
           float unitsPerMetre, float minDepthUnits) {
    if(!bgra||stride<width*4)return false;
    const DWORD now=GetTickCount();
    bool any=false;
    for(int hand=Hands::Left;hand<=Hands::Right;++hand) {
        const Hands::Pose& pose=frame.hands[hand].pose;
        if(!Hands::Fresh(pose,now))continue;
        float x,y;
        if(!ProjectMarker(pose.position,delta,fov,unitsPerMetre,minDepthUnits,width,height,x,y))continue;
        // Left: warm yellow; right: cyan. Edge ring keeps both visible on
        // light and dark scenes.
        const MarkerStyle style=hand==Hands::Left
            ?MarkerStyle{{30,140,255,255},{60,230,255,255}}
            :MarkerStyle{{255,140,30,255},{230,230,60,255}};
        StampDisc(bgra,width,height,stride,x,y,9.f,style);
        any=true;
    }
    if(any)++stamped;
    return any;
}

Status Snapshot() {
    const HandsIPC::SharedTracking* producer=shared.load(std::memory_order_acquire);
    Status status{};
    status.connected=producer!=nullptr;
    const DWORD now=GetTickCount();
    if(producer) {
        const LONG heartbeat=InterlockedCompareExchange(
            const_cast<volatile LONG*>(&producer->heartbeatTick),0,0);
        status.hostAlive=heartbeat!=0&&now-static_cast<DWORD>(heartbeat)<=5000;
    }
    status.leftFresh=Hands::Fresh(frame.hands[Hands::Left].pose,now);
    status.rightFresh=Hands::Fresh(frame.hands[Hands::Right].pose,now);
    status.stamped=stamped.load();
    return status;
}

} // namespace HandsOverlay

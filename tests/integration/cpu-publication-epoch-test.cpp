// Exercise production CPU publication and the real On12 epoch invalidator,
// without a game or headset. Including the modules exposes only fixture setup.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdio>
#include "game/core/vr_bridge.cpp"
#include "game/render/contracts_on12_capture.cpp"

namespace {
unsigned callbackCount=0,expectedEye=0;
LONG expectedSequence=0,expectedEpoch[2]{};
void BeforePublish(unsigned mask){
    assert(mask==(1u<<expectedEye));
    const auto sequence=VRBridge::Read(VRBridge::producer.Eye(expectedEye).sequence);
    assert(sequence==expectedSequence+1);
    assert(sequence&1); // CPU readers cannot accept it yet.
    for(unsigned eye=0;eye<2;++eye)
        assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[eye])==expectedEpoch[eye]);
    D3D8GPU::CpuPublished(mask);
    for(unsigned eye=0;eye<2;++eye)
        assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[eye])==expectedEpoch[eye]+LONG(eye==expectedEye));
    ++callbackCount;
}
}

int wmain(){
    D3D8GPU::Configure(true);assert(producer.shared);
    VRBridge::SetDirectUploadEnabled(true);
    assert(VRBridge::OpenMapping());
    auto* frames=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(VRBridge::producer.handle,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
    assert(frames);
    VRBridge::Request(true);
    InterlockedExchange(&frames->captureEnabled,1);
    InterlockedExchange(&frames->hostReady,1);
    InterlockedExchange(&frames->hostHeartbeatTick,GetTickCount());
    assert(VRBridge::Ready());
    const std::uint32_t source[4]={0x12445566,0x12778899,0x12aabbcc,0x12ddeeff};
    const auto* pixels=reinterpret_cast<const std::uint8_t*>(source);
    VRIPC::EyeMetadata meta{};meta.width=meta.height=2;meta.stride=8;
    meta.tick=GetTickCount();meta.frameId=20;meta.poseValid=VRIPC::kSceneFrame;
    const auto publish=[&](unsigned eye){return VRBridge::Publish(eye,meta,pixels,8,true,0,BeforePublish);};
    const auto unchanged=[&](){
        assert(callbackCount==0);
        for(unsigned eye=0;eye<2;++eye){
            assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[eye])==0);
            assert(VRBridge::Read(frames->eyes[eye].sequence)==0);
        }
    };
    // A GPU view remains current when a CPU readback is rejected by the host,
    // malformed, or cannot acquire its upload lease/storage.
    InterlockedExchange(&frames->hostReady,0);assert(!publish(0));unchanged();
    InterlockedExchange(&frames->hostReady,1);
    meta.poseValid=0;assert(!publish(0));unchanged();meta.poseValid=VRIPC::kSceneFrame;
    {VRIPC::UploadLease held(frames->eyes[0],123);assert(held);assert(!publish(0));unchanged();}
    const auto handle=VRBridge::producer.handle;
    VRBridge::producer.handle=nullptr;
    assert(!publish(0));unchanged();VRBridge::producer.handle=handle;

    // Successful fallback invalidates only its own GPU eye before the new CPU
    // frame becomes visible; another eye's ready GPU image remains usable.
    expectedEye=0;assert(publish(0));assert(callbackCount==1);
    assert(frames->eyes[0].sequence==2&&frames->eyes[1].sequence==0);
    assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[0])==1);
    assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[1])==0);
    assert(!std::memcmp(&frames->eyes[0].metadata,&meta,sizeof(meta)));
    for(unsigned i=0;i<4;++i){
        std::uint32_t pixel=0;std::memcpy(&pixel,frames->eyes[0].pixels+i*4,4);
        assert(pixel==(source[i]|0xff000000u));
    }
    expectedEye=1;expectedEpoch[0]=1;assert(publish(1));assert(callbackCount==2);
    assert(frames->eyes[0].sequence==2&&frames->eyes[1].sequence==2);
    assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[0])==1);
    assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[1])==1);
    expectedEye=0;expectedSequence=2;expectedEpoch[1]=1;
    assert(publish(0));assert(callbackCount==3);
    assert(frames->eyes[0].sequence==4&&frames->eyes[1].sequence==2);
    assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[0])==2);
    assert(ContractsOn12::Atomic(producer.shared->cpuEpoch[1])==1);

    VRIPC::EyeMetadata eyes[]{meta,meta};
    eyes[0].frameId=30;
    eyes[1].frameId=31;
    const std::uint32_t other[4]{0x23569234,0x2389ab12,0x2378d234,0x2391acdf};
    const auto* right=reinterpret_cast<const std::uint8_t*>(other);
    const auto pair=[&](){return VRBridge::PublishPair(eyes,pixels,right,8);};
    {
        VRIPC::UploadLease held(frames->eyes[1],123);
        assert(held);
        assert(!pair());
    }
    assert(frames->eyes[0].sequence==4&&frames->eyes[1].sequence==2);
    assert(frames->eyes[0].metadata.frameId==20&&frames->eyes[1].metadata.frameId==20);
    ++eyes[1].tick;
    assert(!pair());
    --eyes[1].tick;
    assert(pair());
    assert(frames->eyes[0].sequence==6&&frames->eyes[1].sequence==4);
    assert(frames->eyes[0].metadata.frameId==30&&frames->eyes[1].metadata.frameId==31);
    for(unsigned eye=0;eye<2;++eye)for(unsigned i=0;i<4;++i){
        std::uint32_t pixel=0;
        std::memcpy(&pixel,frames->eyes[eye].pixels+i*4,4);
        assert(pixel==((eye?other[i]:source[i])|0xff000000u));
    }

    VRBridge::mapping=nullptr;UnmapViewOfFile(frames);VRBridge::producer.Close();
    UnmapViewOfFile(producer.shared);producer.shared=nullptr;producer.mapping.Reset();
    std::puts("CPU publication epochs: real bridge + On12 invalidation, rejected frame/lease/storage retention, atomic stereo pairs, odd-sequence ordering, opaque pixels passed.");
    return 0;
}

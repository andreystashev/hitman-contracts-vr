#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "vr_bridge.hpp"
#include "shared/graphics/frame_copy.hpp"
#include "game/weapons/native_optic_mask.hpp"
#include "shared/vr_host_selection.hpp"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace VRBridge {
namespace {
wchar_t hostPath[MAX_PATH]{};
LogCallback logCallback=nullptr;
std::atomic<bool> requested{false},hostRunning{false};
std::atomic<LONG> bridgeError{0};
std::atomic<VRIPC::SharedFrames*> mapping{nullptr};
HANDLE hostProcess=nullptr;
SRWLOCK publishLock=SRWLOCK_INIT;
bool closing=false;
std::atomic<bool> nativeInteractionsEnabled{false};
std::atomic<bool> nativeReloadEnabled{false};
bool directUploadEnabled=false;
void Log(const char* text) {if(logCallback)logCallback(text);}
LONG Read(volatile LONG& value) {return InterlockedCompareExchange(&value,0,0);}

struct SectionView {
    void* base=nullptr;
    std::uint8_t* bytes=nullptr;
    std::size_t size=0;
    void Close(){if(base)UnmapViewOfFile(base);base=nullptr;bytes=nullptr;size=0;}
    bool Map(HANDLE section,std::size_t offset,std::size_t length){
        static const auto granularity=[](){SYSTEM_INFO info{};GetSystemInfo(&info);return info.dwAllocationGranularity;}();
        const auto lead=offset%granularity;
        base=MapViewOfFile(section,FILE_MAP_ALL_ACCESS,0,static_cast<DWORD>(offset-lead),lead+length);
        if(!base)return false;
        bytes=static_cast<std::uint8_t*>(base)+lead;
        if(!VRIPC::CommitRange(bytes,length)){
            const auto error=GetLastError();Close();SetLastError(error);return false;
        }
        size=length;return true;
    }
};

// The x64 host maps the full v8 section. Keep only stable headers and the
// actual image ranges mapped in the x86 game, whose 2 GiB VA is shared with
// the engine and graphics driver. Every view refers to the same section.
struct ProducerSection {
    HANDLE handle=nullptr;
    SectionView header,eyeHeaders[2],pixels[2];
    static constexpr std::size_t EyeOffset(unsigned eye){return offsetof(VRIPC::SharedFrames,eyes)+eye*sizeof(VRIPC::EyeFrame);}
    VRIPC::SharedFrames* Header() const{return reinterpret_cast<VRIPC::SharedFrames*>(header.bytes);}
    VRIPC::EyeFrame& Eye(unsigned eye) const{return *reinterpret_cast<VRIPC::EyeFrame*>(eyeHeaders[eye].bytes);}
    void Close(){
        for(auto& view:pixels)view.Close();
        for(auto& view:eyeHeaders)view.Close();
        header.Close();if(handle)CloseHandle(handle);handle=nullptr;
    }
    bool Open(const wchar_t* name,DWORD pid){
        handle=VRIPC::CreateSection(name);
        if(!handle)return false;
        if(!header.Map(handle,0,offsetof(VRIPC::SharedFrames,eyes))||
           !eyeHeaders[0].Map(handle,EyeOffset(0),offsetof(VRIPC::EyeFrame,pixels))||
           !eyeHeaders[1].Map(handle,EyeOffset(1),offsetof(VRIPC::EyeFrame,pixels))){
            const auto error=GetLastError();Close();SetLastError(error);return false;
        }
        auto* frames=Header();
        std::memset(frames,0,header.size);
        for(unsigned eye=0;eye<2;++eye)std::memset(&Eye(eye),0,eyeHeaders[eye].size);
        frames->version=VRIPC::kVersion;frames->bytes=sizeof(VRIPC::SharedFrames);frames->gamePid=pid;
        MemoryBarrier();frames->magic=VRIPC::kMagic;return true;
    }
    std::uint8_t* Pixels(unsigned eye,std::size_t bytes){
        auto& view=pixels[eye];
        if(bytes>view.size){
            SectionView larger;
            if(!larger.Map(handle,EyeOffset(eye)+offsetof(VRIPC::EyeFrame,pixels),bytes))return nullptr;
            view.Close();view=larger;
        }
        return view.bytes;
    }
};
ProducerSection producer;
bool OpenMapping() {
    if(mapping.load())return true;
    wchar_t name[100];VRIPC::MappingName(name,100,GetCurrentProcessId());
    if(!producer.Open(name,GetCurrentProcessId())){
        bridgeError=static_cast<LONG>(GetLastError());
        Log(bridgeError==ERROR_ALREADY_EXISTS?"VR IPC name already exists; refusing to overwrite another host session.":"VR IPC reservation or metadata commit failed.");return false;
    }
    for(unsigned eye=0;eye<2;++eye)producer.Eye(eye).uploadFeatures=directUploadEnabled?VRIPC::kDirectUploadLease:0;
    mapping=producer.Header();return true;
}
bool Start() {
    if(!hostPath[0]){bridgeError=ERROR_INVALID_PARAMETER;Log("Invalid compositor backend. Start the game through Contracts VR settings.");return false;}
    if(!OpenMapping())return false;
    auto* frames=mapping.load();
    AcquireSRWLockExclusive(&publishLock);
    // A previous host has exited before Start runs. Clear any lease it held
    // when terminated; never reclaim one from a live compositor.
    for(unsigned eye=0;eye<2;++eye)InterlockedExchange(&producer.Eye(eye).uploadLease,0);
    InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->shutdown,0);
    InterlockedExchange(&frames->captureEnabled,1);InterlockedExchange(&frames->hostError,0);
    InterlockedExchange(&frames->hostSubmittedFrames,0);
    for(unsigned eye=0;eye<2;++eye)InterlockedExchange(&producer.Eye(eye).sequence,0);
    ReleaseSRWLockExclusive(&publishLock);
    wchar_t command[MAX_PATH+80];swprintf(command,MAX_PATH+80,L"\"%ls\" --pid %lu",hostPath,GetCurrentProcessId());
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(hostPath,command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)) {
        bridgeError=static_cast<LONG>(GetLastError());InterlockedExchange(&frames->captureEnabled,0);
        Log("Cannot start the selected VR host; keep both compositor hosts beside ContractsVR.dll.");return false;
    }
    CloseHandle(process.hThread);hostProcess=process.hProcess;hostRunning=true;closing=false;bridgeError=0;
    Log("Contracts VR host started; awaiting D3D11 swapchains and headset focus.");return true;
}
}
void Initialize(const wchar_t* folder,LogCallback callback) {
    logCallback=callback;hostPath[0]=0;
    if(const auto* executable=VRHostSelection::Executable(VRHostSelection::Environment()))
        swprintf(hostPath,MAX_PATH,L"%ls%ls",folder,executable);
}
void SetDirectUploadEnabled(bool enabled){directUploadEnabled=enabled;}
bool Requested() {return requested.load();}
void Request(bool enable) {requested=enable;}
void Tick() {
    auto* frames=mapping.load();
    if(hostProcess&&WaitForSingleObject(hostProcess,0)==WAIT_OBJECT_0) {
        DWORD exitCode=0;GetExitCodeProcess(hostProcess,&exitCode);CloseHandle(hostProcess);hostProcess=nullptr;
        hostRunning=false;
        if(frames){InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->captureEnabled,0);}
        if(!closing&&requested.load()) {
            bridgeError=frames&&Read(frames->hostError)?Read(frames->hostError):static_cast<LONG>(exitCode);
            requested=false;Log("Contracts VR host exited. See the compositor host log, then press F9 to retry.");
        } else Log("Contracts VR host stopped.");
        closing=false;
    }
    if(hostProcess&&!requested.load()&&!closing) {
        closing=true;InterlockedExchange(&frames->captureEnabled,0);InterlockedExchange(&frames->shutdown,1);
        Log("Headset output stopping.");
    }
    if(!hostProcess&&requested.load()&&!Start())requested=false;
}
bool Ready() {
    auto* frames=mapping.load();
    return frames&&requested.load()&&Read(frames->captureEnabled)&&!Read(frames->shutdown)&&Read(frames->hostReady)&&
        GetTickCount()-static_cast<DWORD>(Read(frames->hostHeartbeatTick))<3000;
}
bool EyeConfig(int eye,float* offset,float* fov) {
    if(eye<0||eye>1||!Ready())return false;
    auto* frames=mapping.load();
    std::memcpy(offset,frames->eyeOffset[eye],3*sizeof(float));std::memcpy(fov,frames->eyeFov[eye],4*sizeof(float));
    for(int i=0;i<3;++i)if(!std::isfinite(offset[i])||std::fabs(offset[i])>0.2f)return false;
    for(int i=0;i<4;++i)if(!std::isfinite(fov[i])||fov[i]<=0.01f||fov[i]>10.0f)return false;
    return Ready();
}
Tracking HeadPose() {
    Tracking sample{};sample.valid=false;
    auto* frames=mapping.load();
    if(!frames||!Ready())return sample;
    for(unsigned attempt=0;attempt<3;++attempt) {
        const LONG sequence=Read(frames->trackingSequence);
        if(sequence&1){sample.busy=true;YieldProcessor();continue;}
        const DWORD tick=static_cast<DWORD>(Read(frames->trackingTick));
        if(!tick||GetTickCount()-tick>250){sample.busy=false;return sample;}
        sample.tick=tick;
        std::memcpy(sample.orientation,frames->trackingOrientation,4*sizeof(float));
        std::memcpy(sample.position,frames->trackingPosition,3*sizeof(float));
        MemoryBarrier();
        if(Read(frames->trackingSequence)!=sequence){sample.busy=true;YieldProcessor();continue;}
        sample.busy=false;
        double squared=0;for(float v:sample.orientation)squared+=double(v)*v;
        if(!std::isfinite(squared)||squared<0.9||squared>1.1)return sample;
        for(float v:sample.position)if(!std::isfinite(v))return sample;
        sample.valid=true;return sample;
    }
    return sample;
}
void RequestRecenter() {
    if(auto* frames=mapping.load())InterlockedExchange(&frames->recenterRequest,1);
}
long RecenterAck() {
    auto* frames=mapping.load();
    return frames?Read(frames->recenterAck):0;
}
bool Publish(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels,
             std::uint32_t sourceStride,bool forceOpaque,unsigned opaqueEdgeRows,
             BeforePublishCallback beforePublish) {
    if(!sourceStride)sourceStride=metadata.stride;
    std::size_t bytes=0;
    if(eye>1||!Ready()||!pixels||!metadata.width||!metadata.height||
       !VRIPC::ImageBytes(metadata.width,metadata.height,metadata.stride,bytes)||
       !FrameCopy::ValidLayout(metadata.width,metadata.height,sourceStride)||
       (metadata.poseValid!=VRIPC::kUiFrame&&metadata.poseValid!=VRIPC::kContextFrame&&
        metadata.poseValid!=VRIPC::kSceneFrame&&metadata.poseValid!=VRIPC::kScopeFrame))return false;
    auto& frame=producer.Eye(eye);
    AcquireSRWLockExclusive(&publishLock);
    if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return false;}
    // The host holds this only for UpdateSubresource. Drop a source frame on
    // contention rather than blocking the game's render thread or tearing it.
    VRIPC::UploadLease lease(frame,-1);
    if(!lease){ReleaseSRWLockExclusive(&publishLock);return false;}
    auto* target=producer.Pixels(eye,bytes);
    if(!target){
        bridgeError=static_cast<LONG>(GetLastError());ReleaseSRWLockExclusive(&publishLock);
        Log("VR IPC pixel commit failed; the previous complete frame is retained.");return false;
    }
    InterlockedIncrement(&frame.sequence);
    // Invalidate older transport images only once this CPU publication can
    // complete. The odd sequence hides the new CPU frame until pixels and its
    // transport epoch agree; a failed lease/commit keeps the previous GPU pair.
    if(beforePublish)beforePublish(1u<<eye);
    frame.metadata=metadata;
    FrameCopy::BGRA(target,pixels,metadata.width,metadata.height,sourceStride,forceOpaque);
    if(opaqueEdgeRows)NativeOpticMask::Edges(target,metadata.width,metadata.height,opaqueEdgeRows);
    InterlockedIncrement(&frame.sequence);ReleaseSRWLockExclusive(&publishLock);return true;
}
bool PublishPair(const VRIPC::EyeMetadata (&eyes)[2],const std::uint8_t* left,const std::uint8_t* right,
                 std::uint32_t sourceStride,BeforePublishCallback beforePublish) {
    const auto& a=eyes[0];const auto& b=eyes[1];
    std::size_t bytes=0;
    if(!left||!right||!Ready()||a.poseValid!=VRIPC::kSceneFrame||b.poseValid!=VRIPC::kSceneFrame||
       !a.frameId||(a.frameId&1)||b.frameId!=a.frameId+1||b.tick!=a.tick||
       b.width!=a.width||b.height!=a.height||b.stride!=a.stride||
       !VRIPC::ImageBytes(a.width,a.height,a.stride,bytes)||
       !FrameCopy::ValidLayout(a.width,a.height,sourceStride))return false;
    AcquireSRWLockExclusive(&publishLock);
    if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return false;}
    VRIPC::EyeFrame* const frames[]={&producer.Eye(0),&producer.Eye(1)};
    VRIPC::UploadLease leftLease(*frames[0],-1),rightLease(*frames[1],-1);
    if(!leftLease||!rightLease){ReleaseSRWLockExclusive(&publishLock);return false;}
    auto* leftTarget=producer.Pixels(0,bytes);
    auto* rightTarget=leftTarget?producer.Pixels(1,bytes):nullptr;
    if(!rightTarget){
        bridgeError=static_cast<LONG>(GetLastError());ReleaseSRWLockExclusive(&publishLock);return false;
    }
    InterlockedIncrement(&frames[0]->sequence);InterlockedIncrement(&frames[1]->sequence);
    if(beforePublish)beforePublish(3);
    const std::uint8_t* pixels[]{left,right};
    std::uint8_t* const targets[]{leftTarget,rightTarget};
    for(unsigned eye=0;eye<2;++eye){
        frames[eye]->metadata=eyes[eye];
        FrameCopy::BGRA(targets[eye],pixels[eye],a.width,a.height,sourceStride,true);
    }
    InterlockedIncrement(&frames[0]->sequence);InterlockedIncrement(&frames[1]->sequence);
    ReleaseSRWLockExclusive(&publishLock);return true;
}
void SetPanelSize(unsigned widthMm,unsigned distanceMm) {
    if(auto* shared=mapping.load()){InterlockedExchange(&shared->panelWidthMm,static_cast<LONG>(widthMm));InterlockedExchange(&shared->panelDistanceMm,static_cast<LONG>(distanceMm));}
}
void SetInputContext(LONG context) {
    if(auto* shared=mapping.load())InterlockedExchange(&shared->inputContext,
        (context&VRIPC::kInputContextMask)|(nativeInteractionsEnabled.load()?VRIPC::kInputNativeInteractions:0)|
        (nativeReloadEnabled.load()?VRIPC::kInputNativeReload:0));
}
void SetNativeInteractionsEnabled(bool enabled){nativeInteractionsEnabled=enabled;}
void SetNativeReloadEnabled(bool enabled){nativeReloadEnabled=enabled;}
void SetMovementYaw(float radians,float bodyTurn) {
    if(!std::isfinite(radians)||!std::isfinite(bodyTurn))return;
    if(auto* shared=mapping.load()) {
        InterlockedIncrement(&shared->movementSequence);
        shared->movementYaw=radians;
        shared->bodyTurn=std::clamp(bodyTurn,-.8f,.8f);
        InterlockedExchange(&shared->movementTick,static_cast<LONG>(GetTickCount()));
        InterlockedIncrement(&shared->movementSequence);
    }
}
Stats Snapshot() {
    Stats result{};result.requested=requested.load();result.running=hostRunning.load();result.ready=Ready();result.error=bridgeError.load();
    auto* frames=mapping.load();if(!frames)return result;
    if(Read(frames->hostError))result.error=Read(frames->hostError);
    result.submitted=Read(frames->hostSubmittedFrames);result.visible=Read(frames->hostVisible);result.hmdPresent=Read(frames->hostHmdPresent);
    result.leftSequence=Read(producer.Eye(0).sequence);result.rightSequence=Read(producer.Eye(1).sequence);
    return result;
}
}

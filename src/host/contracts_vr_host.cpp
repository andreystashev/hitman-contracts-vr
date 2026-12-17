// ContractsVRHost.exe (x64): Meta compositor host for Hitman Contracts.
// Reads alternating-eye kSceneFrame pairs (or monoscopic kUiFrame panels)
// from the game's VRIPC shared mapping, publishes live LibOVR tracking back
// into the mapping for the game's transform hook, and submits either a
// tracked stereo EyeFov layer or a head-locked quad, mirroring the Blood
// Money host.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#if defined(CONTRACTS_OPENXR_HOST) || defined(CONTRACTS_HOST_FIXTURE)
#include "compositor_types.hpp"
#else
#define OVR_CAPI_NO_UTILS
#include "OVR_CAPI.h"
#include "OVR_CAPI_D3D.h"
#endif
#include "shared/ipc/vr_ipc.hpp"
#include "shared/graphics/gpu_frame_consumer.hpp"
#include "shared/graphics/on12_frame_consumer.hpp"
#include "shared/graphics/dxvk_frame_consumer.hpp"
#include "shared/graphics/wgc_frame_consumer.hpp"
#include "shared/ipc/hands_ipc.hpp"
#include "shared/frame_metrics.hpp"
#include "shared/cpu_timer.hpp"
#include "controller_input.hpp"
#include "controller_escape.hpp"
#include "shared/ipc/native_ui_ipc.hpp"
#include "game/camera/native_posture.hpp"
#include "game/hud/wrist_ui_canvas.hpp"
#include "game/render/opaque_mono.hpp"
#include "game/hud/wrist_ammo.hpp"
#include "game/hud/wrist_inspect.hpp"
#include "game/hud/wrist_control_hints_canvas.hpp"
#ifdef CONTRACTS_OPENXR_HOST
#include "contracts_openxr_adapter.hpp"
// The recorder requests a complete application mirror through this private
// adapter; all other GetProcAddress uses continue to call the Windows API.
#define GetProcAddress ContractsOpenXR::MirrorExport
#include "recording_mirror.hpp"
#undef GetProcAddress
#else
#include "recording_mirror.hpp"
#endif
#include "launcher/meta_runtime.hpp"

static_assert(sizeof(void*)==8,"The compositor host must be compiled for x64.");
#if !defined(CONTRACTS_OPENXR_HOST) && !defined(CONTRACTS_HOST_FIXTURE)
static_assert(sizeof(ovrTrackingState)==312,"Unexpected LibOVR tracking ABI.");
#endif

namespace {
[[maybe_unused]] constexpr int kRuntimeMissing=-91001,kExportMissing=-91002,kGraphicsFailed=-91003;
constexpr int kBadFrame=-91004,kSourceMissing=-91005,kSourceProtocol=-91006;
FILE* logFile=nullptr;
std::wstring outputDirectory;

void Log(const char* message) {
    std::printf("%s\n",message);std::fflush(stdout);
    if(logFile){std::fprintf(logFile,"[%lu] %s\n",GetTickCount(),message);std::fflush(logFile);}
}

class HostFrameDiagnostics {
public:
    enum class Stage {FrameWait, SharedImages, SwapchainUpload, Submit, IdleSubmit, Count};
    enum class SceneEvent {None, Stalled, Resumed};
    using StageTimes=std::array<DWORD,static_cast<std::size_t>(Stage::Count)>;
    struct SceneTiming {
        SceneEvent event=SceneEvent::None;
        DWORD elapsed=0;
        unsigned polls=0;
        StageTimes peak{};
    };

    explicit HostFrameDiagnostics(bool enabled):enabled_(enabled){}
    DWORD StartStage() const {return enabled_?GetTickCount():0;}
    bool SlowStage(Stage stage,DWORD start,DWORD now){
        if(!enabled_)return false;
        const auto index=static_cast<std::size_t>(stage);
        const DWORD duration=now-start;
        if(watching_)scenePeak_[index]=std::max(scenePeak_[index],duration);
        if(duration<kStallMs)return false;
        auto& last=stageLog_[index];
        if(last&&now-last<2000)return false;
        last=now;
        return true;
    }
    void FinishStage(Stage stage,DWORD start){
        if(!enabled_)return;
        const auto now=GetTickCount();
        if(!SlowStage(stage,start,now))return;
        constexpr const char* names[]={"runtime wait and tracking","shared image reads","swapchain upload","runtime layer submit","runtime idle submit"};
        char message[160];
        std::snprintf(message,sizeof(message),"Compositor stall in %s (%lu ms).",names[static_cast<std::size_t>(stage)],now-start);
        Log(message);
    }
    SceneTiming ObserveScene(DWORD now,bool playing,const VRIPC::EyeMetadata* pairedEye){
        if(!enabled_)return {};
        if(!playing){watching_=reported_=false;polls_=0;scenePeak_={};return {};}
        const bool newPair=pairedEye&&(!watching_||pairedEye->frameId!=frameId_||pairedEye->tick!=frameTick_);
        if(!watching_&&!newPair)return {};
        const auto elapsed=now-lastProgress_;
        if(newPair){
            const bool resumed=reported_;
            const SceneTiming result{SceneEvent::Resumed,elapsed,polls_,scenePeak_};
            watching_=true;reported_=false;lastProgress_=now;
            polls_=0;scenePeak_={};
            frameId_=pairedEye->frameId;frameTick_=pairedEye->tick;
            if(resumed)return result;
        }else{
            ++polls_;
            if(!reported_&&elapsed>=kStallMs){
                reported_=true;
                return {SceneEvent::Stalled,elapsed,polls_,scenePeak_};
            }
        }
        return {};
    }
private:
    static constexpr DWORD kStallMs=250;
    bool enabled_,watching_=false,reported_=false;
    DWORD lastProgress_=0,frameTick_=0;
    std::uint64_t frameId_=0;
    unsigned polls_=0;
    StageTimes stageLog_{},scenePeak_{};
};

struct On12SceneProgress {
    std::uint64_t published[2]{}, completed[2]{};
    DWORD tick[2]{};
};
On12SceneProgress On12Progress(ContractsOn12::Shared& shared,unsigned generation,std::uint64_t fence){
    On12SceneProgress progress;
    for(unsigned i=0;i<ContractsOn12::SlotCount;++i){
        auto& slot=shared.slots[i];
        const unsigned eye=i/2;
        const auto state=ContractsOn12::Atomic(slot.state);
        if((state!=ContractsOn12::Ready&&state!=ContractsOn12::Reading)||slot.generation!=generation)continue;
        const auto value=slot.value;
        const auto meta=slot.metadata;
        const auto epoch=slot.transportEpoch;
        MemoryBarrier();
        if(slot.value!=value||ContractsOn12::Atomic(slot.state)!=state||slot.generation!=generation||
           epoch!=static_cast<unsigned>(ContractsOn12::Atomic(shared.cpuEpoch[eye]))||
           meta.poseValid!=VRIPC::kSceneFrame||!meta.frameId||(meta.frameId&1)!=eye)continue;
        if(meta.frameId>progress.published[eye]){
            progress.published[eye]=meta.frameId;
            progress.tick[eye]=meta.tick;
        }
        if(value<=fence&&fence!=UINT64_MAX)progress.completed[eye]=std::max(progress.completed[eye],meta.frameId);
    }
    return progress;
}

template<class T> void Release(T*& resource) {
    if(resource){resource->Release();resource=nullptr;}
}
template<class T> bool Resolve(HMODULE module,const char* name,T& function) {
    function=reinterpret_cast<T>(GetProcAddress(module,name));return function!=nullptr;
}

class ScopedTimerResolution {
public:
    ScopedTimerResolution() {
#ifndef CONTRACTS_OPENXR_HOST
        timer_=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                      TIMER_MODIFY_STATE|SYNCHRONIZE);
#endif
        module_=LoadLibraryExW(L"winmm.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        TimerFunction begin=nullptr;
        if(module_&&Resolve(module_,"timeBeginPeriod",begin)&&
           Resolve(module_,"timeEndPeriod",end_)&&begin(1)==0) {
            active_=true;
            Log("Host scheduling: 1 ms timer resolution requested for compositor capture.");
        }
    }
    ~ScopedTimerResolution() {
        if(timer_)CloseHandle(timer_);
        if(active_)end_(1);
        if(module_)FreeLibrary(module_);
    }
    void WaitForCapture(std::uint64_t lastSubmit,std::uint64_t periodUs) const {
        const auto elapsed=lastSubmit?FrameMetrics::Microseconds(lastSubmit):0;
        const auto remaining=periodUs>elapsed?periodUs-elapsed:0;
        const auto delayUs=lastSubmit?std::clamp<std::uint64_t>(remaining,100,1000):1000;
        LARGE_INTEGER due{};
        due.QuadPart=-10*static_cast<LONGLONG>(delayUs);
        if(timer_&&SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE)&&
           WaitForSingleObject(timer_,10)==WAIT_OBJECT_0)return;
        Sleep(1);
    }
    ScopedTimerResolution(const ScopedTimerResolution&)=delete;
    ScopedTimerResolution& operator=(const ScopedTimerResolution&)=delete;
private:
    using TimerFunction=UINT(WINAPI*)(UINT);
    HMODULE module_=nullptr;
    HANDLE timer_=nullptr;
    TimerFunction end_=nullptr;
    bool active_=false;
};

bool FinitePose(const ovrPosef& pose) {
    const auto& q=pose.Orientation;const auto& p=pose.Position;
    const float length=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return std::isfinite(length)&&length>0.9f&&length<1.1f&&
        std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}

bool FrameSubmissionDue(bool updated,std::uint64_t lastSubmit,std::uint64_t intervalUs) {
#ifdef CONTRACTS_OPENXR_HOST
    // xrWaitFrame already paces the host. Skipping a layer submission because
    // GetTickCount rounded a display period down ends that XR frame empty in
    // FinishIdle, which makes the view flash even though committed images exist.
    // Reuse the last layer on EVERY begun frame, including incomplete eye pairs.
    (void)updated;(void)lastSubmit;(void)intervalUs;
    return ContractsOpenXR::state.frameBegun;
#else
    // A retained eye pair still needs submissions on the headset's cadence.
    // GetTickCount can advance in 15.6 ms steps even when Sleep has finer
    // resolution, which starves the 72–120 Hz repeat path.
    return updated||!lastSubmit||FrameMetrics::Microseconds(lastSubmit)>=intervalUs;
#endif
}

ovrVector3f Rotate(const ovrQuatf& q,const ovrVector3f& value) {
    const ovrVector3f twiceCross{2*(q.y*value.z-q.z*value.y),
        2*(q.z*value.x-q.x*value.z),2*(q.x*value.y-q.y*value.x)};
    return {value.x+q.w*twiceCross.x+q.y*twiceCross.z-q.z*twiceCross.y,
        value.y+q.w*twiceCross.y+q.z*twiceCross.x-q.x*twiceCross.z,
        value.z+q.w*twiceCross.z+q.x*twiceCross.y-q.y*twiceCross.x};
}

class Renderer {
public:
    HMODULE module=nullptr;
    ovrSession session=nullptr;
    bool initialized=false;
    ovrHmdDesc hmd{};
    ovrEyeRenderDesc eyeDescription[2]{};
    ovrSizei recommendedSize[2]{};
    ovrTextureSwapChain chains[2]{};
    ID3D11Device* device=nullptr;
    ID3D11DeviceContext* context=nullptr;
    std::vector<ID3D11Texture2D*> textures[2];
    unsigned width=0,height=0;
    int error=0;
    char errorText[512]="Starting Meta compositor.";
    ovrResult lastSubmit=ovrSuccess;
    ovrSessionStatus previousStatus{};
    bool statusKnown=false;
    unsigned long long submitted=0;
    FrameMetrics::RateWindow submitRate;
    std::uint64_t uploadCalls=0,uploadTotalUs=0,submitTotalUs=0,xrDirectCopies=0;
    ovrLayerQuad quad{};
    ovrLayerEyeFov layer{};
    std::vector<std::uint32_t> opaquePixels;
    ovrTextureSwapChain uiChain=nullptr;
    std::vector<ID3D11Texture2D*> uiTextures;
    ovrLayerQuad wristLayer{};
    bool wristVisible=false,wristAvailable=false,enableWristUI=true,wristHUD=true,actionsAtHand=true,wristShowsActions=false;
    bool wristSubmitted=false;
    bool wristInspectOnly=true; // Legacy preference; status now belongs to held Y.
    WristInspect::State wristInspect;
    NativeUIIPC::Ammunition uiAmmo[2]{};
    std::uint32_t uiActionSerial=0,uiActionSelected=0;
    unsigned uiWidth=0,uiHeight=0;
    DWORD uiUploadedTick=0;
    bool uiMenu=false;
    unsigned uiSelected=0;
    int uiHealth=-1,uiAlarm=-1;
    bool uiVitals=false;
    struct AmmoPanel {
        ovrTextureSwapChain chain=nullptr;std::vector<ID3D11Texture2D*> textures;ovrLayerQuad layer{};
        bool visible=false;std::uint32_t reference=0;int magazine=-1,reserve=-2;
    } ammoPanel[2];
    struct ControlHintsPanel {
        ovrTextureSwapChain chain=nullptr;std::vector<ID3D11Texture2D*> textures;ovrLayerQuad layer{};
        bool visible=false;unsigned key=0,height=0;
    } controlHints[2];
    bool wristControlHints=false;
    bool ammoAtWeapon=true;float ammoInspectRollDegrees=50.f;
    float panelWidth=3.6f,panelDistance=2.0f;
    const char* renderMode="waiting";
#if defined(CONTRACTS_OPENXR_HOST) || defined(CONTRACTS_HOST_FIXTURE)
    HostApi::Initialize initialize=nullptr;
    HostApi::Shutdown shutdown=nullptr;
    HostApi::Create create=nullptr;
    HostApi::Destroy destroy=nullptr;
    HostApi::SetOrigin setOrigin=nullptr;
    HostApi::Hmd getHmd=nullptr;
    HostApi::Eye getEye=nullptr;
    HostApi::Size getSize=nullptr;
    HostApi::Tracking getTracking=nullptr;
    HostApi::Time getTime=nullptr;
    HostApi::DisplayTime getDisplayTime=nullptr;
    HostApi::Status getStatus=nullptr;
    HostApi::ErrorInfo lastError=nullptr;
    HostApi::Recenter recenter=nullptr;
    HostApi::Input getInput=nullptr;
    HostApi::CreateChain createChain=nullptr;
    HostApi::ChainLength chainLength=nullptr;
    HostApi::ChainIndex chainIndex=nullptr;
    HostApi::ChainBuffer chainBuffer=nullptr;
    HostApi::CommitChain commitChain=nullptr;
    HostApi::DestroyChain destroyChain=nullptr;
    HostApi::Submit submit=nullptr;
#else
    decltype(&ovr_Initialize) initialize=nullptr;
    decltype(&ovr_Shutdown) shutdown=nullptr;
    decltype(&ovr_Create) create=nullptr;
    decltype(&ovr_Destroy) destroy=nullptr;
    decltype(&ovr_SetTrackingOriginType) setOrigin=nullptr;
    decltype(&ovr_GetHmdDesc) getHmd=nullptr;
    decltype(&ovr_GetRenderDesc) getEye=nullptr;
    decltype(&ovr_GetFovTextureSize) getSize=nullptr;
    decltype(&ovr_GetTrackingState) getTracking=nullptr;
    decltype(&ovr_GetTimeInSeconds) getTime=nullptr;
    decltype(&ovr_GetPredictedDisplayTime) getDisplayTime=nullptr;
    decltype(&ovr_GetSessionStatus) getStatus=nullptr;
    decltype(&ovr_GetLastErrorInfo) lastError=nullptr;
    decltype(&ovr_RecenterTrackingOrigin) recenter=nullptr;
    decltype(&ovr_GetInputState) getInput=nullptr;
    decltype(&ovr_CreateTextureSwapChainDX) createChain=nullptr;
    decltype(&ovr_GetTextureSwapChainLength) chainLength=nullptr;
    decltype(&ovr_GetTextureSwapChainCurrentIndex) chainIndex=nullptr;
    decltype(&ovr_GetTextureSwapChainBufferDX) chainBuffer=nullptr;
    decltype(&ovr_CommitTextureSwapChain) commitChain=nullptr;
    decltype(&ovr_DestroyTextureSwapChain) destroyChain=nullptr;
    decltype(&ovr_SubmitFrame) submit=nullptr;
#endif

    ~Renderer(){Close();}
    void Error(int code,const char* text) {
        error=code;std::snprintf(errorText,sizeof(errorText),"%s",text);Log(errorText);
    }
    void ApiError(ovrResult result,const char* operation) {
        ovrErrorInfo info{};if(lastError)lastError(&info);
        char message[512];std::snprintf(message,sizeof(message),"%s failed (%d): %.420s",operation,result,info.ErrorString);
        Error(result,message);
    }
    bool Hr(HRESULT result,const char* operation) {
        if(SUCCEEDED(result))return true;
        char message[256];std::snprintf(message,sizeof(message),"%s failed (HRESULT 0x%08lx).",operation,static_cast<unsigned long>(result));
        Error(kGraphicsFailed,message);return false;
    }
    void CloseChains() {
        for(unsigned eye=0;eye<2;++eye) {
            for(auto& texture:textures[eye])Release(texture);
            textures[eye].clear();
            if(chains[eye]&&destroyChain&&session)destroyChain(session,chains[eye]);
            chains[eye]=nullptr;
        }
        width=height=0;quad={};layer={};
    }
    void Close() {
        CloseWrist();CloseAmmo();CloseControlHints();
        CloseChains();Release(context);Release(device);
        if(session&&destroy)destroy(session);session=nullptr;
        if(initialized&&shutdown)shutdown();initialized=false;
        if(module)FreeLibrary(module);module=nullptr;
    }
    void CloseWrist(){
        for(auto& texture:uiTextures)Release(texture);uiTextures.clear();
        if(uiChain&&destroyChain&&session)destroyChain(session,uiChain);
        uiChain=nullptr;uiWidth=uiHeight=0;uiUploadedTick=0;wristVisible=false;wristSubmitted=false;
    }
    void CloseAmmo(){
        for(auto& panel:ammoPanel){for(auto& texture:panel.textures)Release(texture);panel.textures.clear();
            if(panel.chain&&destroyChain&&session)destroyChain(session,panel.chain);panel={};}
    }
    void HideAmmo(){for(auto& panel:ammoPanel)panel.visible=false;}
    void HideControlHints(){for(auto& panel:controlHints)panel.visible=false;}
    void CloseControlHints(){
        for(auto& panel:controlHints){for(auto& texture:panel.textures)Release(texture);panel.textures.clear();
            if(panel.chain&&destroyChain&&session)destroyChain(session,panel.chain);panel={};}
    }
    void UpdateControlHints(const NativeUIIPC::Frame& state,const Hands::TrackingFrame& tracking,const float* headQuat,
                            DWORD now,bool active,bool actionsHeld,bool nativeGrip){
        HideControlHints();
        const ovrQuatf orientation{headQuat[0],headQuat[1],headQuat[2],headQuat[3]};
        ovrPosef headPose{};headPose.Orientation=orientation;if(!FinitePose(headPose))return;
        const bool anyFirearm=NativeUIIPC::ValidAmmo(state.ammo[0])||NativeUIIPC::ValidAmmo(state.ammo[1]);
        for(unsigned side=0;side<2;++side){
            if(!WristControlHints::Wanted(state,tracking,side,now,active,wristControlHints,actionsHeld))continue;
            const auto lines=WristControlHints::Describe(side,NativeUIIPC::ValidAmmo(state.ammo[side]),anyFirearm,nativeGrip);
            float position[3]{};if(!WristControlHints::Anchor(tracking,side,lines,position))continue;
            auto& panel=controlHints[side];const auto targetHeight=WristControlHints::Height(lines);
            if(panel.chain&&panel.height!=targetHeight){
                for(auto& texture:panel.textures)Release(texture);panel.textures.clear();destroyChain(session,panel.chain);panel={};
            }
            if(!panel.chain){
                ovrTextureSwapChainDesc desc{};desc.Type=ovrTexture_2D;desc.Format=OVR_FORMAT_B8G8R8A8_UNORM_SRGB;
                desc.ArraySize=1;desc.Width=WristControlHints::Width;desc.Height=static_cast<int>(targetHeight);desc.MipLevels=desc.SampleCount=1;
                desc.StaticImage=ovrFalse;desc.MiscFlags=ovrTextureMisc_DX_Typeless;desc.BindFlags=ovrTextureBind_DX_RenderTarget;
                if(OVR_FAILURE(createChain(session,device,&desc,&panel.chain)))continue;
                int length=0;if(OVR_FAILURE(chainLength(session,panel.chain,&length))||length<1||length>16){CloseControlHints();return;}
                panel.textures.resize(static_cast<unsigned>(length),nullptr);
                for(int n=0;n<length;++n)if(OVR_FAILURE(chainBuffer(session,panel.chain,n,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&panel.textures[static_cast<unsigned>(n)])))){CloseControlHints();return;}
                panel.height=targetHeight;
            }
            if(panel.key!=lines.key){
                const auto image=WristControlHints::Draw(lines);if(image.pixels.empty())continue;
                int index=0;if(OVR_FAILURE(chainIndex(session,panel.chain,&index))||index<0||static_cast<unsigned>(index)>=panel.textures.size())continue;
                context->UpdateSubresource(panel.textures[static_cast<unsigned>(index)],0,nullptr,image.pixels.data(),image.width*4,0);
                if(OVR_FAILURE(commitChain(session,panel.chain)))continue;panel.key=lines.key;
            }
            panel.layer={};panel.layer.Header.Type=ovrLayerType_Quad;panel.layer.Header.Flags=ovrLayerFlag_HighQuality;
            panel.layer.ColorTexture=panel.chain;panel.layer.Viewport.Size={WristControlHints::Width,static_cast<int>(targetHeight)};
            panel.layer.QuadSize={WristControlHints::PhysicalWidth,WristControlHints::PhysicalWidth*targetHeight/WristControlHints::Width};
            panel.layer.QuadPoseCenter.Orientation=orientation;panel.layer.QuadPoseCenter.Position={position[0],position[1],position[2]};
            panel.visible=true;
        }
    }
    void UpdateAmmo(const NativeUIIPC::Frame& state,const Hands::TrackingFrame& tracking,const float* headQuat,DWORD now,bool active){
        HideAmmo();if(!active||!enableWristUI||!ammoAtWeapon)return;
        const ovrQuatf orientation{headQuat[0],headQuat[1],headQuat[2],headQuat[3]};
        for(unsigned side=0;side<2;++side){
            if(!WristAmmo::Wanted(state,tracking,side,now,ammoInspectRollDegrees))continue;
            auto& panel=ammoPanel[side];const auto& count=state.ammo[side];const auto& hand=tracking.hands[side].pose;
            if(!panel.chain){ovrTextureSwapChainDesc desc{};desc.Type=ovrTexture_2D;desc.Format=OVR_FORMAT_B8G8R8A8_UNORM_SRGB;
                desc.ArraySize=1;desc.Width=256;desc.Height=96;desc.MipLevels=desc.SampleCount=1;desc.StaticImage=ovrFalse;
                desc.MiscFlags=ovrTextureMisc_DX_Typeless;desc.BindFlags=ovrTextureBind_DX_RenderTarget;
                if(OVR_FAILURE(createChain(session,device,&desc,&panel.chain)))continue;
                int length=0;if(OVR_FAILURE(chainLength(session,panel.chain,&length))||length<1||length>16){CloseAmmo();return;}
                panel.textures.resize(static_cast<unsigned>(length),nullptr);
                for(int n=0;n<length;++n)if(OVR_FAILURE(chainBuffer(session,panel.chain,n,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&panel.textures[static_cast<unsigned>(n)])))){CloseAmmo();return;}
            }
            if(panel.reference!=count.reference||panel.magazine!=count.magazine||panel.reserve!=count.reserve){
                const auto image=WristUICanvas::DrawAmmo(count);if(image.pixels.empty())continue;
                int index=0;if(OVR_FAILURE(chainIndex(session,panel.chain,&index))||index<0||static_cast<unsigned>(index)>=panel.textures.size())continue;
                context->UpdateSubresource(panel.textures[static_cast<unsigned>(index)],0,nullptr,image.pixels.data(),image.width*4,0);
                if(OVR_FAILURE(commitChain(session,panel.chain)))continue;
                panel.reference=count.reference;panel.magazine=count.magazine;panel.reserve=count.reserve;
            }
            panel.layer={};panel.layer.Header.Type=ovrLayerType_Quad;panel.layer.Header.Flags=ovrLayerFlag_HighQuality;
            panel.layer.ColorTexture=panel.chain;panel.layer.Viewport.Size={256,96};panel.layer.QuadSize={.14f,.0525f};
            panel.layer.QuadPoseCenter.Orientation=orientation;
            const auto offset=Rotate(orientation,{side?.035f:-.035f,.10f,0});
            panel.layer.QuadPoseCenter.Position={hand.position[0]-.12f*hand.rotation[6]+offset.x,
                hand.position[1]-.12f*hand.rotation[7]+offset.y,hand.position[2]-.12f*hand.rotation[8]+offset.z};
            panel.visible=true;
        }
    }
    bool PrepareWrist(unsigned targetWidth,unsigned capacityHeight){
        if(!uiChain||capacityHeight!=uiHeight||targetWidth!=uiWidth){
            CloseWrist();ovrTextureSwapChainDesc desc{};
            desc.Type=ovrTexture_2D;desc.Format=OVR_FORMAT_B8G8R8A8_UNORM_SRGB;desc.ArraySize=1;
            desc.Width=static_cast<int>(targetWidth);desc.Height=static_cast<int>(capacityHeight);desc.MipLevels=desc.SampleCount=1;
            desc.StaticImage=ovrFalse;desc.MiscFlags=ovrTextureMisc_DX_Typeless;desc.BindFlags=ovrTextureBind_DX_RenderTarget;
            if(OVR_FAILURE(createChain(session,device,&desc,&uiChain))){CloseWrist();return false;}
            int count=0;if(OVR_FAILURE(chainLength(session,uiChain,&count))||count<1||count>16){CloseWrist();return false;}
            uiTextures.resize(static_cast<unsigned>(count),nullptr);
            for(int n=0;n<count;++n)if(OVR_FAILURE(chainBuffer(session,uiChain,n,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&uiTextures[static_cast<unsigned>(n)])))){CloseWrist();return false;}
            uiWidth=targetWidth;uiHeight=capacityHeight;uiUploadedTick=0;
            const std::vector<std::uint32_t> clear(std::size_t(uiWidth)*uiHeight,0);
            for(auto* texture:uiTextures)context->UpdateSubresource(texture,0,nullptr,clear.data(),uiWidth*4,0);
        }
        return true;
    }
    bool UploadWrist(const WristUICanvas::Image& image,DWORD now){
        if(image.pixels.empty())return false;
        int index=0;if(OVR_FAILURE(chainIndex(session,uiChain,&index))||index<0||static_cast<unsigned>(index)>=uiTextures.size())return false;
        const D3D11_BOX rectangle{0,0,0,image.width,image.height,1};
        context->UpdateSubresource(uiTextures[static_cast<unsigned>(index)],0,&rectangle,image.pixels.data(),image.width*4,0);
        if(OVR_FAILURE(commitChain(session,uiChain)))return false;
        uiUploadedTick=now;
        return true;
    }
    bool UpdateWrist(const NativeUIIPC::Frame& state,bool actionsHeld,unsigned selected,
                     const Hands::TrackingFrame& tracking,const float* headQuat,DWORD now){
        wristVisible=wristAvailable=wristShowsActions=false;
        if(!enableWristUI||!NativeUIIPC::Fresh(state,now)||!state.gameplay||!tracking.present||!tracking.mounted||
           !Hands::Fresh(tracking.head,now)||!Hands::Fresh(tracking.hands[0].pose,now)){
            return false;
        }
        const auto& hand=tracking.hands[0].pose;
        ovrQuatf orientation{headQuat[0],headQuat[1],headQuat[2],headQuat[3]};
        if(state.wheel.open)return false;
        if((state.enabled&NativeUIIPC::NativeWrist)||!actionsHeld||!actionsAtHand||!NativeUIIPC::ValidActions(state.actions))return false;
        const bool menu=false,actions=true;
        const unsigned targetHeight=WristUICanvas::Height(state,false,true);
        const unsigned targetWidth=WristUICanvas::CanvasWidth(state,false,true);
        const unsigned capacityHeight=std::max(WristUICanvas::StatusHeight,16+NativeUIIPC::ActionRows*WristUICanvas::ActionRowHeight);
        if(!PrepareWrist(targetWidth,capacityHeight))return false;
        const int alarmPercent=WristUICanvas::AlarmLit(state)?1:0;
        if(!uiUploadedTick||uiMenu!=menu||uiSelected!=selected||uiHealth!=state.health||uiVitals!=(state.vitalsValid!=0)||uiAlarm!=alarmPercent||
           (actions&&(uiActionSerial!=state.actions.serial||uiActionSelected!=state.actions.selected))||
           std::memcmp(uiAmmo,state.ammo,sizeof(uiAmmo))||now-uiUploadedTick>=500){
            if(!UploadWrist(WristUICanvas::Draw(state,menu,selected,actionsAtHand),now))return false;
            uiMenu=menu;uiSelected=selected;uiHealth=state.health;uiVitals=state.vitalsValid!=0;uiAlarm=alarmPercent;
            uiActionSerial=actions?state.actions.serial:0;uiActionSelected=state.actions.selected;
            std::memcpy(uiAmmo,state.ammo,sizeof(uiAmmo));
        }
        wristLayer={};wristLayer.Header.Type=ovrLayerType_Quad;wristLayer.Header.Flags=ovrLayerFlag_HighQuality;
        wristLayer.ColorTexture=uiChain;wristLayer.Viewport.Size={static_cast<int>(targetWidth),static_cast<int>(targetHeight)};
        const float panelWidth=.40f,panelHeight=panelWidth*targetHeight/targetWidth;
        wristLayer.QuadSize={panelWidth,panelHeight};wristLayer.QuadPoseCenter.Orientation=orientation;
        wristLayer.QuadPoseCenter.Position={hand.position[0],hand.position[1]+.14f,hand.position[2]};
        wristVisible=wristAvailable=true;wristShowsActions=actions;return true;
    }
    bool Connect() {
#ifdef CONTRACTS_OPENXR_HOST
        ContractsOpenXR::SetLog(&Log);
        initialize=&ContractsOpenXR::Initialize;shutdown=&ContractsOpenXR::Shutdown;
        create=&ContractsOpenXR::Create;destroy=&ContractsOpenXR::DestroySession;setOrigin=&ContractsOpenXR::SetOrigin;
        getHmd=&ContractsOpenXR::Hmd;getEye=&ContractsOpenXR::Eye;getSize=&ContractsOpenXR::Size;
        getTracking=&ContractsOpenXR::Tracking;getTime=&ContractsOpenXR::Time;getDisplayTime=&ContractsOpenXR::DisplayTime;
        getStatus=&ContractsOpenXR::Status;lastError=&ContractsOpenXR::ErrorInfo;recenter=&ContractsOpenXR::Recenter;getInput=&ContractsOpenXR::Input;
        createChain=&ContractsOpenXR::CreateChain;chainLength=&ContractsOpenXR::ChainLength;chainIndex=&ContractsOpenXR::ChainIndex;
        chainBuffer=&ContractsOpenXR::ChainBuffer;commitChain=&ContractsOpenXR::CommitChain;destroyChain=&ContractsOpenXR::DestroyChain;submit=&ContractsOpenXR::Submit;
#else
#ifdef CONTRACTS_HOST_FIXTURE
        return false;
#else
        const auto runtime=MetaRuntime::Load();module=runtime.module;
        if(!module){Error(kRuntimeMissing,runtime.message.c_str());return false;}
        Log(runtime.message.c_str());
        const char* missing=nullptr;
#define GET(member,name) if(!missing&&!Resolve(module,name,member))missing=name
        GET(initialize,"ovr_Initialize");GET(shutdown,"ovr_Shutdown");
        GET(create,"ovr_Create");GET(destroy,"ovr_Destroy");
        GET(setOrigin,"ovr_SetTrackingOriginType");
        GET(getHmd,"ovr_GetHmdDesc");GET(getEye,"ovr_GetRenderDesc");
        GET(getSize,"ovr_GetFovTextureSize");GET(getTracking,"ovr_GetTrackingState");
        GET(getTime,"ovr_GetTimeInSeconds");GET(getDisplayTime,"ovr_GetPredictedDisplayTime");
        GET(getStatus,"ovr_GetSessionStatus");GET(lastError,"ovr_GetLastErrorInfo");
        GET(recenter,"ovr_RecenterTrackingOrigin");
        GET(getInput,"ovr_GetInputState");
        GET(createChain,"ovr_CreateTextureSwapChainDX");
        GET(chainLength,"ovr_GetTextureSwapChainLength");
        GET(chainIndex,"ovr_GetTextureSwapChainCurrentIndex");
        GET(chainBuffer,"ovr_GetTextureSwapChainBufferDX");
        GET(commitChain,"ovr_CommitTextureSwapChain");
        GET(destroyChain,"ovr_DestroyTextureSwapChain");GET(submit,"ovr_SubmitFrame");
#undef GET
        if(missing){char message[160];std::snprintf(message,sizeof(message),"Meta runtime is missing export %s.",missing);Error(kExportMissing,message);return false;}
#endif
#endif
        ovrInitParams params{};
#if !defined(CONTRACTS_OPENXR_HOST) && !defined(CONTRACTS_HOST_FIXTURE)
        params.Flags=ovrInit_RequestVersion;
        params.RequestedMinorVersion=OVR_MINOR_VERSION;params.ConnectionTimeoutMS=2000;
#endif
        ovrResult result=initialize(&params);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_Initialize");return false;}
        initialized=true;
        ovrGraphicsLuid luid{};result=create(&session,&luid);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_Create");return false;}
        result=setOrigin(session,ovrTrackingOrigin_FloorLevel);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_SetTrackingOriginType(FloorLevel)");return false;}
        hmd=getHmd(session);
        for(unsigned eye=0;eye<2;++eye){
            eyeDescription[eye]=getEye(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye]);
            recommendedSize[eye]=getSize(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye],1.0f);
        }
        IDXGIFactory1* factory=nullptr;
        if(!Hr(CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory)),"CreateDXGIFactory1"))return false;
        IDXGIAdapter1* selected=nullptr;
        for(unsigned index=0;;++index){
            IDXGIAdapter1* adapter=nullptr;
            if(factory->EnumAdapters1(index,&adapter)==DXGI_ERROR_NOT_FOUND)break;
            if(!adapter)break;
            DXGI_ADAPTER_DESC1 desc{};
            if(SUCCEEDED(adapter->GetDesc1(&desc))&&std::memcmp(&desc.AdapterLuid,luid.Reserved,sizeof(luid.Reserved))==0){selected=adapter;break;}
            adapter->Release();
        }
        factory->Release();
        if(!selected){Error(kGraphicsFailed,"The runtime's graphics adapter LUID is unavailable. The host must use the headset's GPU.");return false;}
        D3D_FEATURE_LEVEL level{};
#ifdef CONTRACTS_OPENXR_HOST
        const D3D_FEATURE_LEVEL choices[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
        std::vector<D3D_FEATURE_LEVEL> levels;for(auto choice:choices)if(choice>=ContractsOpenXR::state.requirements.minFeatureLevel)levels.push_back(choice);
        HRESULT hr=levels.empty()?E_FAIL:D3D11CreateDevice(selected,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels.data(),static_cast<unsigned>(levels.size()),D3D11_SDK_VERSION,&device,&level,&context);
#else
        HRESULT hr=D3D11CreateDevice(selected,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device,&level,&context);
#endif
        selected->Release();
        if(!Hr(hr,"D3D11CreateDevice on Meta adapter"))return false;
#ifdef CONTRACTS_OPENXR_HOST
        if(!ContractsOpenXR::AttachDevice(device)){ApiError(ContractsOpenXR::state.error,"OpenXR graphics/session setup");return false;}
#endif
        char message[240];std::snprintf(message,sizeof(message),"PC VR compositor connected: %.64s; IPD %.4f m; refresh %.1f Hz.",
            hmd.ProductName,eyeDescription[1].HmdToEyeOffset.x-eyeDescription[0].HmdToEyeOffset.x,hmd.DisplayRefreshRate);Log(message);
        error=0;std::snprintf(errorText,sizeof(errorText),"PC VR compositor connected; waiting for game frames.");
        return true;
    }
    bool Status(ovrSessionStatus& out) {
        // The installed runtime may append status fields beyond SDK 1.10.
        struct Storage{ovrSessionStatus value;unsigned char extra[64];} storage{};
        ovrResult result=getStatus(session,&storage.value);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_GetSessionStatus");return false;}
        out=storage.value;
#ifdef CONTRACTS_OPENXR_HOST
        // A real runtime view sample, never default symmetric placeholder FOV,
        // authorizes publishing an eye calibration to the game.
        if(ContractsOpenXR::Configured()){
            hmd=getHmd(session);
            for(unsigned eye=0;eye<2;++eye){eyeDescription[eye]=getEye(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye]);
                recommendedSize[eye]=getSize(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye],1.f);}
        }
#endif
        if(!statusKnown||std::memcmp(&previousStatus,&out,sizeof(out))!=0){
            char message[200];std::snprintf(message,sizeof(message),"VR session: visible=%d present=%d mounted=%d displayLost=%d shouldQuit=%d.",
                out.IsVisible,out.HmdPresent,out.HmdMounted,out.DisplayLost,out.ShouldQuit);Log(message);
            if(!out.IsVisible)Log("Headset output is not visible yet. Enter the PC VR environment and close its desktop/dashboard overlay.");
            previousStatus=out;statusKnown=true;
        }
        return true;
    }
    bool EnsureChains(unsigned imageWidth,unsigned imageHeight) {
        if(width==imageWidth&&height==imageHeight&&chains[0]&&chains[1])return true;
        if(imageWidth<16||imageHeight<16||imageWidth>VRIPC::kMaxWidth||imageHeight>VRIPC::kMaxHeight){
            Error(kBadFrame,"Capture dimensions are outside the shared-frame limits.");return false;
        }
        CloseChains();
        for(unsigned eye=0;eye<2;++eye){
            ovrTextureSwapChainDesc desc{};
            desc.Type=ovrTexture_2D;desc.Format=OVR_FORMAT_B8G8R8A8_UNORM_SRGB;
            desc.ArraySize=1;desc.Width=static_cast<int>(imageWidth);desc.Height=static_cast<int>(imageHeight);
            desc.MipLevels=1;desc.SampleCount=1;desc.StaticImage=ovrFalse;
            desc.MiscFlags=ovrTextureMisc_DX_Typeless;desc.BindFlags=ovrTextureBind_DX_RenderTarget;
            ovrResult result=createChain(session,device,&desc,&chains[eye]);
            if(OVR_FAILURE(result)){ApiError(result,"ovr_CreateTextureSwapChainDX");return false;}
            int count=0;result=chainLength(session,chains[eye],&count);
            if(OVR_FAILURE(result)||count<1||count>16){ApiError(OVR_FAILURE(result)?result:ovrError_InvalidParameter,"ovr_GetTextureSwapChainLength");return false;}
            textures[eye].resize(static_cast<unsigned>(count),nullptr);
            for(int index=0;index<count;++index){
                result=chainBuffer(session,chains[eye],index,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&textures[eye][static_cast<unsigned>(index)]));
                if(OVR_FAILURE(result)){ApiError(result,"ovr_GetTextureSwapChainBufferDX");return false;}
            }
        }
        width=imageWidth;height=imageHeight;
        layer.Header.Type=ovrLayerType_EyeFov;layer.Header.Flags=ovrLayerFlag_HighQuality;
        for(unsigned eye=0;eye<2;++eye){layer.ColorTexture[eye]=chains[eye];layer.Viewport[eye].Size={static_cast<int>(width),static_cast<int>(height)};}
        quad.Header.Type=ovrLayerType_Quad;quad.Header.Flags=ovrLayerFlag_HighQuality|ovrLayerFlag_HeadLocked;
        quad.ColorTexture=chains[0];
        quad.QuadPoseCenter={};quad.QuadPoseCenter.Orientation.w=1;
        ConfigurePanel(false);
        char message[128];std::snprintf(message,sizeof(message),"Two eye swapchains created: %u x %u BGRA sRGB.",width,height);Log(message);
        return true;
    }
    bool Upload(unsigned eye,const unsigned char* pixels,unsigned stride) {
        const auto uploadStart=FrameMetrics::Counter();
        int index=0;ovrResult result=chainIndex(session,chains[eye],&index);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_GetTextureSwapChainCurrentIndex");return false;}
        if(index<0||static_cast<unsigned>(index)>=textures[eye].size()){Error(kBadFrame,"Meta returned an invalid swapchain texture index.");return false;}
        context->UpdateSubresource(textures[eye][static_cast<unsigned>(index)],0,nullptr,pixels,stride,0);
        result=commitChain(session,chains[eye]);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_CommitTextureSwapChain");return false;}
        uploadTotalUs+=FrameMetrics::Microseconds(uploadStart);++uploadCalls;return true;
    }
    ID3D11Texture2D* PresentedSource(unsigned eye)const{
#ifdef CONTRACTS_OPENXR_HOST
        if(chains[eye]&&createChain==&ContractsOpenXR::CreateChain)
            return reinterpret_cast<const ContractsOpenXR::Chain*>(chains[eye])->directSource.p;
#else
        (void)eye;
#endif
        return nullptr;
    }
    bool UploadGPU(unsigned eye,ID3D11Texture2D* image,bool canRetainSource=false){
        const auto uploadStart=FrameMetrics::Counter();
#ifdef CONTRACTS_OPENXR_HOST
        if(canRetainSource&&chains[eye]&&createChain==&ContractsOpenXR::CreateChain){
            auto& chain=*reinterpret_cast<ContractsOpenXR::Chain*>(chains[eye]);
            if(ContractsOpenXR::CanCommitTexture(chain,image)){
                if(!ContractsOpenXR::CommitTexture(chain,image)){
                    ApiError(ContractsOpenXR::state.error,"OpenXR direct image upload");return false;
                }
                ++xrDirectCopies;uploadTotalUs+=FrameMetrics::Microseconds(uploadStart);++uploadCalls;
                return true;
            }
        }
#else
        (void)canRetainSource;
#endif
        int index=0;const auto result=chainIndex(session,chains[eye],&index);
        if(OVR_FAILURE(result)||index<0||static_cast<unsigned>(index)>=textures[eye].size()||
           !ContractsGPU::CopyTo(context,textures[eye][static_cast<unsigned>(index)],image)){
            Error(kBadFrame,"GPU swapchain copy rejected.");return false;
        }
        const auto committed=commitChain(session,chains[eye]);
        if(OVR_FAILURE(committed)){ApiError(committed,"ovr_CommitTextureSwapChain GPU");return false;}
        uploadTotalUs+=FrameMetrics::Microseconds(uploadStart);++uploadCalls;return true;
    }
    bool ConfigureOpaqueMono(){
        const auto& left=hmd.DefaultEyeFov[0];const auto& right=hmd.DefaultEyeFov[1];
        const float horizontal=std::max({left.LeftTan,left.RightTan,right.LeftTan,right.RightTan});
        const float vertical=std::max({left.UpTan,left.DownTan,right.UpTan,right.DownTan});
        const ovrFovPort fov{vertical,vertical,horizontal,horizontal};
        if(!std::isfinite(fov.LeftTan+fov.RightTan+fov.UpTan+fov.DownTan)||
           fov.LeftTan<=0||fov.RightTan<=0||fov.UpTan<=0||fov.DownTan<=0)return false;
        layer={};layer.Header.Type=ovrLayerType_EyeFov;
        layer.Header.Flags=ovrLayerFlag_HighQuality|ovrLayerFlag_HeadLocked;
        for(unsigned eye=0;eye<2;++eye){layer.ColorTexture[eye]=chains[0];layer.Viewport[eye].Size={static_cast<int>(width),static_cast<int>(height)};
            layer.Fov[eye]=fov;layer.RenderPose[eye].Orientation.w=1;}
        wristVisible=false;HideControlHints();return true;
    }
    bool UploadOpaqueMono(const unsigned char* pixels,unsigned stride){
        if(!ConfigureOpaqueMono())return false;
        const auto& fov=layer.Fov[0];const float aspect=(fov.LeftTan+fov.RightTan)/(fov.UpTan+fov.DownTan);
        if(!OpaqueMono::Compose(pixels,width,height,stride,aspect,opaquePixels))return false;
        return Upload(0,reinterpret_cast<const unsigned char*>(opaquePixels.data()),width*4);
    }
    void SetRenderMode(const char* mode) {
        if(std::strcmp(renderMode,mode)==0)return;
        renderMode=mode;
        char message[160];std::snprintf(message,sizeof(message),"Compositor render mode: %s.",mode);Log(message);
        if(std::strcmp(mode,"stale")==0)Log("Source frames stopped updating; holding the last committed layer. Return focus to the game window.");
    }
    bool ConfigurePanel(bool nativeMenu,float horizontal=.5f,float vertical=.5f) {
        // Contracts lays out ordinary windows in fixed pixels in the centre
        // of the render target. Keep the canvas at a constant angular size.
        constexpr unsigned canvasWidth=1120,canvasHeight=840;
        const unsigned viewWidth=nativeMenu?std::min(width,canvasWidth):width;
        const unsigned viewHeight=nativeMenu?std::min(height,canvasHeight):height;
        const ovrRecti view{{static_cast<int>((width-viewWidth)*std::clamp(horizontal,0.f,1.f)),
                             static_cast<int>((height-viewHeight)*std::clamp(vertical,0.f,1.f))},
                            {static_cast<int>(viewWidth),static_cast<int>(viewHeight)}};
        const float metresPerPixel=panelWidth/static_cast<float>(nativeMenu?canvasWidth:viewWidth);
        const ovrVector2f physical{viewWidth*metresPerPixel,viewHeight*metresPerPixel};
        const bool changed=quad.Viewport.Pos.x!=view.Pos.x||quad.Viewport.Pos.y!=view.Pos.y||
            quad.Viewport.Size.w!=view.Size.w||quad.Viewport.Size.h!=view.Size.h||
            quad.QuadSize.x!=physical.x||quad.QuadSize.y!=physical.y;
        quad.Viewport=view;
        quad.QuadSize=physical;
        quad.QuadPoseCenter.Position.z=-panelDistance;
        return changed;
    }
    bool SubmitQuad(double) {
        wristSubmitted=false;
        const ovrLayerHeader* layers[]={&quad.Header};
        ovrViewScaleDesc scale{};scale.HmdSpaceToWorldScaleInMeters=1.0f;
        const auto submitStart=FrameMetrics::Counter();
        lastSubmit=submit(session,static_cast<long long>(submitted+1),&scale,layers,1);
        if(OVR_FAILURE(lastSubmit)){ApiError(lastSubmit,"ovr_SubmitFrame");return false;}
#ifdef CONTRACTS_OPENXR_HOST
        if(!ContractsOpenXR::LastSubmissionHadLayers())return true;
#endif
        submitTotalUs+=FrameMetrics::Microseconds(submitStart);
        submitRate.Observe(GetTickCount());++submitted;return true;
    }
    bool SubmitStereo(double sampleTime) {
        wristSubmitted=false;
        // A held layer still describes its original tracking sample. Clearing
        // this timestamp during the half-pair interval obscures source latency.
        if(std::isfinite(sampleTime)&&sampleTime>0)layer.SensorSampleTime=sampleTime;
        const ovrLayerHeader* layers[6]={&layer.Header};unsigned count=1;
        if(!(layer.Header.Flags&ovrLayerFlag_HeadLocked)){
            if(wristVisible)layers[count++]=&wristLayer.Header;
            for(const auto& panel:ammoPanel)if(panel.visible)layers[count++]=&panel.layer.Header;
            for(const auto& panel:controlHints)if(panel.visible)layers[count++]=&panel.layer.Header;
        }
        ovrViewScaleDesc scale{};scale.HmdSpaceToWorldScaleInMeters=1.0f;
        if(!(layer.Header.Flags&ovrLayerFlag_HeadLocked))for(unsigned eye=0;eye<2;++eye)scale.HmdToEyeOffset[eye]=eyeDescription[eye].HmdToEyeOffset;
        const auto submitStart=FrameMetrics::Counter();
        lastSubmit=submit(session,static_cast<long long>(submitted+1),&scale,layers,count);
        if(OVR_FAILURE(lastSubmit)){ApiError(lastSubmit,"ovr_SubmitFrame");return false;}
#ifdef CONTRACTS_OPENXR_HOST
        if(!ContractsOpenXR::LastSubmissionHadLayers())return true;
#endif
        wristSubmitted=wristVisible&&!(layer.Header.Flags&ovrLayerFlag_HeadLocked);
        submitTotalUs+=FrameMetrics::Microseconds(submitStart);
        submitRate.Observe(GetTickCount());++submitted;return true;
    }
};

struct MenuReading {
    std::uint32_t root=0;
    DWORD tick=0;
    bool active=false;
    float horizontal=.5f,vertical=.5f;

    void Update(const NativeUIIPC::Frame& frame,ControllerInput::Input& input,DWORD now){
        if(!NativeUIIPC::MenuAvailable(frame,now)||!(frame.enabled&NativeUIIPC::FullMenu)||
           (frame.enabled&(NativeUIIPC::MissionEquipment|NativeUIIPC::ResizedMenu))){*this={};return;}
        if(root!=frame.menuRoot){
            *this={};root=frame.menuRoot;tick=now;vertical=0.f;
        }
        const auto elapsed=std::min<DWORD>(now-tick,50);
        tick=now;
        active=active?input.leftGrip>.40f:input.leftGrip>.58f;
        if(!active)return;
        constexpr float scrollPerMs=.00072f,deadzone=.18f;
        const auto velocity=[](float value){
            return std::copysign(std::max(0.f,std::fabs(value)-deadzone)/(1.f-deadzone),value);
        };
        horizontal=std::clamp(horizontal+velocity(input.rightX)*elapsed*scrollPerMs,0.f,1.f);
        vertical=std::clamp(vertical-velocity(input.rightY)*elapsed*scrollPerMs,0.f,1.f);
        input.rightX=input.rightY=0;
    }
};
bool ConfigureMenuPanel(Renderer& renderer,const NativeUIIPC::Frame& frame,const MenuReading& read,DWORD now){
    const bool window=NativeUIIPC::MenuAvailable(frame,now)&&!(frame.enabled&(NativeUIIPC::Map|NativeUIIPC::Cinematic));
    const bool authored=window&&(frame.enabled&(NativeUIIPC::MainMenu|NativeUIIPC::MissionEquipment|NativeUIIPC::ResizedMenu));
    const bool reading=window&&!authored&&(frame.enabled&NativeUIIPC::FullMenu)&&read.active&&read.root==frame.menuRoot;
    const bool fixedPixels=window&&!authored&&((frame.enabled&NativeUIIPC::CentredMenu)||reading);
    return renderer.ConfigurePanel(fixedPixels,reading?read.horizontal:.5f,reading?read.vertical:.5f);
}
struct Source {
    HANDLE mapping=nullptr,process=nullptr;
    VRIPC::SharedFrames* shared=nullptr;
    HANDLE uiMapping=nullptr;
    NativeUIIPC::Shared* ui=nullptr;
    NativeUIIPC::Frame uiFrame{};
    bool menuOpen=false,actionsHeld=false,actionGestureActive=false;
    bool uiInputActive=false;
    unsigned menuSelected=0;
    DWORD uiConnectTick=0;
    void ReadUI(DWORD now){
        if(!ui&&(!uiConnectTick||now-uiConnectTick>=1000)){
            uiConnectTick=now;wchar_t name[100];NativeUIIPC::Name(name,100,pid);
            uiMapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
            if(uiMapping)ui=static_cast<NativeUIIPC::Shared*>(MapViewOfFile(uiMapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(NativeUIIPC::Shared)));
            if(ui&&!NativeUIIPC::Compatible(ui,pid)){UnmapViewOfFile(ui);ui=nullptr;}
            if(!ui&&uiMapping){CloseHandle(uiMapping);uiMapping=nullptr;}
        }
        if(!ui)return;
        // Validate the entire wire header before any heartbeat/command write.
        // A host paired with an older DLL must not write into old frame data.
        if(!NativeUIIPC::Compatible(ui,pid)){
            UnmapViewOfFile(ui);ui=nullptr;uiFrame={};
            if(uiMapping){CloseHandle(uiMapping);uiMapping=nullptr;}
            return;
        }
        NativeUIIPC::Frame frame{};
        if(NativeUIIPC::Read(ui,frame))uiFrame=frame;
        InterlockedExchange(&ui->hostPid,static_cast<LONG>(GetCurrentProcessId()));
        InterlockedExchange(&ui->hostTick,static_cast<LONG>(now));
    }
    void Briefing(bool open,DWORD now){
        if(!NativeUIIPC::Compatible(ui,pid)||!NativeUIIPC::Fresh(uiFrame,now)||
           (open?!uiFrame.gameplay:!uiFrame.briefing)||InterlockedCompareExchange(&ui->command,0,0))return;
        InterlockedExchange(&ui->commandTick,static_cast<LONG>(now));
        InterlockedExchange(&ui->commandRoot,0);MemoryBarrier();
        InterlockedCompareExchange(&ui->command,static_cast<LONG>(open?NativeUIIPC::Command::OpenBriefing:NativeUIIPC::Command::CloseBriefing),0);
    }
    bool ActionStep(int direction,DWORD now){
        if((direction!=-1&&direction!=1)||!NativeUIIPC::Compatible(ui,pid)||
           !NativeUIIPC::Fresh(uiFrame,now)||!uiFrame.gameplay||InterlockedCompareExchange(&ui->command,0,0))return false;
        InterlockedExchange(&ui->commandTick,static_cast<LONG>(now));
        MemoryBarrier();
        return InterlockedCompareExchange(&ui->command,static_cast<LONG>(direction<0?NativeUIIPC::Command::ActionPrevious:NativeUIIPC::Command::ActionNext),0)==0;
    }
    bool BriefingNavigate(int direction,bool confirm,DWORD now){
        if(!NativeUIIPC::Compatible(ui,pid)||!NativeUIIPC::Fresh(uiFrame,now)||!uiFrame.briefing||
           InterlockedCompareExchange(&ui->command,0,0))return false;
        NativeUIIPC::Command command=NativeUIIPC::Command::None;
        if(confirm)command=NativeUIIPC::Command::BriefingSelect;
        else if(direction==-2)command=NativeUIIPC::Command::BriefingUp;
        else if(direction==2)command=NativeUIIPC::Command::BriefingDown;
        else if(direction==-1)command=NativeUIIPC::Command::BriefingLeft;
        else if(direction==1)command=NativeUIIPC::Command::BriefingRight;
        else return false;
        InterlockedExchange(&ui->commandRoot,static_cast<LONG>(uiFrame.menuRoot));
        InterlockedExchange(&ui->commandTick,static_cast<LONG>(now));MemoryBarrier();
        return InterlockedCompareExchange(&ui->command,static_cast<LONG>(command),0)==0;
    }
    bool MenuNavigate(int direction,bool confirm,bool back,int tab,DWORD now,int zoom=0,int pan=0){
        if(!NativeUIIPC::Compatible(ui,pid)||!NativeUIIPC::MenuAvailable(uiFrame,now))return false;
        NativeUIIPC::Command command=NativeUIIPC::Command::None;
        if(back)command=NativeUIIPC::Command::MenuBack;
        else if(confirm)command=NativeUIIPC::Command::MenuConfirm;
        else if(zoom>0)command=NativeUIIPC::Command::MenuZoomIn;
        else if(zoom<0)command=NativeUIIPC::Command::MenuZoomOut;
        else if(tab<0)command=NativeUIIPC::Command::MenuTabPrevious;
        else if(tab>0)command=NativeUIIPC::Command::MenuTabNext;
        else if(direction==-2)command=NativeUIIPC::Command::MenuUp;
        else if(direction==2)command=NativeUIIPC::Command::MenuDown;
        else if(direction==-1)command=NativeUIIPC::Command::MenuLeft;
        else if(direction==1)command=NativeUIIPC::Command::MenuRight;
        else if(pan==-2)command=NativeUIIPC::Command::MapPanUp;
        else if(pan==2)command=NativeUIIPC::Command::MapPanDown;
        else if(pan==-1)command=NativeUIIPC::Command::MapPanLeft;
        else if(pan==1)command=NativeUIIPC::Command::MapPanRight;
        else return false;
        // Preserve single button edges while the game thread consumes the
        // previous command; Back replaces a queued focus movement.
        const auto priority=[](NativeUIIPC::Command value){return value==NativeUIIPC::Command::MenuBack?3:
            (value==NativeUIIPC::Command::MenuConfirm||value==NativeUIIPC::Command::MenuZoomIn||value==NativeUIIPC::Command::MenuZoomOut)?2:value==NativeUIIPC::Command::None?0:1;};
        if(priority(command)>=priority(pendingMenuCommand)){
            pendingMenuCommand=command;pendingMenuTick=now;pendingMenuRoot=NativeUIIPC::MenuIdentity(uiFrame);
        }
        PumpMenuCommand(now);return true;
    }
    bool ExitOptic(DWORD now){
        if(!NativeUIIPC::Compatible(ui,pid)||!NativeUIIPC::OpticActive(uiFrame,now))return false;
        pendingMenuCommand=NativeUIIPC::Command::OpticExit;pendingMenuTick=now;pendingMenuRoot=uiFrame.menuFocus;
        PumpMenuCommand(now);return true;
    }
    void CancelMenuCommands(){pendingMenuCommand=NativeUIIPC::Command::None;pendingMenuTick=0;pendingMenuRoot=0;}
    void PumpMenuCommand(DWORD now){
        if(pendingMenuCommand==NativeUIIPC::Command::None)return;
        const bool optic=pendingMenuCommand==NativeUIIPC::Command::OpticExit;
        const bool target=optic?(NativeUIIPC::OpticActive(uiFrame,now)&&pendingMenuRoot==uiFrame.menuFocus):
            (NativeUIIPC::MenuAvailable(uiFrame,now)&&pendingMenuRoot==NativeUIIPC::MenuIdentity(uiFrame));
        if(now-pendingMenuTick>250||!NativeUIIPC::Compatible(ui,pid)||!target){
            CancelMenuCommands();return;
        }
        if(InterlockedCompareExchange(&ui->command,0,0))return;
        InterlockedExchange(&ui->commandRoot,static_cast<LONG>(pendingMenuRoot));
        InterlockedExchange(&ui->commandTick,static_cast<LONG>(now));MemoryBarrier();
        if(!InterlockedCompareExchange(&ui->command,static_cast<LONG>(pendingMenuCommand),0))CancelMenuCommands();
    }
    NativeUIIPC::Command pendingMenuCommand=NativeUIIPC::Command::None;
    DWORD pendingMenuTick=0;std::uint32_t pendingMenuRoot=0;
    void PanelSubmitted(const Renderer& renderer,bool stereo,DWORD now){
        if(!NativeUIIPC::Compatible(ui,pid))return;
        const bool visible=stereo&&renderer.wristSubmitted&&renderer.wristVisible&&uiInputActive;
        InterlockedExchange(&ui->panelTick,visible?static_cast<LONG>(now):0);
        if(visible&&renderer.wristShowsActions){
            // Refresh an unchanged receipt without a zero-tick gap on every
            // headset frame; the game can draw concurrently with this host.
            if(static_cast<std::uint32_t>(InterlockedCompareExchange(&ui->actionPanelSerial,0,0))!=renderer.uiActionSerial||
               static_cast<std::uint32_t>(InterlockedCompareExchange(&ui->actionPanelSelected,0,0))!=renderer.uiActionSelected)
                InterlockedExchange(&ui->actionPanelTick,0);
            InterlockedExchange(&ui->actionPanelSerial,static_cast<LONG>(renderer.uiActionSerial));
            InterlockedExchange(&ui->actionPanelSelected,static_cast<LONG>(renderer.uiActionSelected));
            MemoryBarrier();InterlockedExchange(&ui->actionPanelTick,static_cast<LONG>(now));
        }else InterlockedExchange(&ui->actionPanelTick,0);
    }
    // The compositor host is the single producer of controller poses.
    HandsIPC::SharedTracking* hands=nullptr;
    MenuReading menuReading;
    Hands::TrackingFrame lastHands{};
    bool fireAllowed[2]{};
    DWORD fireInputTick=0;
    unsigned handTrackingFlags[2]{},handControllerTypes[2]{};
    float rawHandPositions[2][3]{};
    float lastHeadQuat[4]{};
    bool lastHeadQuatValid=false;
    std::uint64_t handsPublished=0;
    std::uint64_t lastTrackingPoll=0;
    DWORD pid=0;
    void PublishFilteredHands() {
        if(!hands)return;
        auto frame=lastHands;
        const DWORD now=GetTickCount();
        const auto context=shared?InterlockedCompareExchange(&shared->inputContext,0,0):0;
        const bool nativeGrip=(context&VRIPC::kInputNativeInteractions)!=0;
        const bool cinematic=NativeUIIPC::CinematicActive(uiFrame,now);
        const bool optic=NativeUIIPC::OpticActive(uiFrame,now);
        const bool freshUi=NativeUIIPC::Fresh(uiFrame,now);
        const bool inventoryFocus=freshUi&&(uiFrame.enabled&NativeUIIPC::InventoryFocused);
        const bool wheelInput=freshUi&&uiFrame.wheel.open;
        // Raw Y can arrive before the mapper publishes its held-list state.
        // Block world intent on that same input sample, including reload,
        // while retaining unchanged controller/head poses for rendering.
        const bool actionInput=actionsHeld||(!optic&&!cinematic&&
            (context&VRIPC::kInputContextMask)==VRIPC::kInputGame&&(frame.hands[0].buttons&ovrButton_Y));
        const bool interactionInput=uiInputActive&&!menuOpen&&!cinematic&&!optic&&(context&VRIPC::kInputContextMask)==VRIPC::kInputGame;
        const bool opticalInput=uiInputActive&&!menuOpen&&!cinematic&&optic&&
            (context&VRIPC::kInputContextMask)==VRIPC::kInputGame;
        for(unsigned hand=0;hand<2;++hand){
            if(cinematic||actionInput||wheelInput||!fireAllowed[hand]||now-fireInputTick>100)frame.hands[hand].trigger=0;
            if(inventoryFocus||wheelInput)frame.hands[hand].buttons&=~(hand==Hands::Right?ovrButton_A:ovrButton_X);
            if(menuOpen||cinematic||(actionInput&&!inventoryFocus)||!uiInputActive)frame.hands[hand].inputValid=false;
            // NativeInteractions rejects the actual optical panel itself.
            // Keep physical grip levels here: a fabricated neutral during an
            // optic would become an unintended grab on return to the mission.
            if(nativeGrip&&!interactionInput&&!opticalInput){frame.hands[hand].grip=0;frame.hands[hand].inputValid=false;}
        }
        const LONG consumer=InterlockedCompareExchange(&hands->consumerHeartbeatTick,0,0);
        InterlockedExchange(&hands->connected,consumer!=0&&now-static_cast<DWORD>(consumer)<=HandsIPC::ConsumerTimeoutMs?1:0);
        HandsIPC::PublishFrame(hands,frame);++handsPublished;
    }
    void SetFire(bool left,bool right,DWORD now) {
        const bool changed=fireAllowed[0]!=left||fireAllowed[1]!=right;
        fireAllowed[0]=left;fireAllowed[1]=right;fireInputTick=now;
        // Release/press edges reach the game immediately without refreshing
        // the source pose timestamps or waiting for another tracking poll.
        if(changed)PublishFilteredHands();
    }
    ~Source() {
        if(ui){InterlockedExchange(&ui->panelTick,0);InterlockedExchange(&ui->actionPanelTick,0);InterlockedExchange(&ui->hostPid,0);UnmapViewOfFile(ui);}
        if(uiMapping)CloseHandle(uiMapping);
        if(shared){InterlockedExchange(&shared->hostReady,0);UnmapViewOfFile(shared);}
        if(hands){InterlockedExchange(&hands->hostPid,0);UnmapViewOfFile(hands);}
        if(mapping)CloseHandle(mapping);if(process)CloseHandle(process);
    }
    bool Open(DWORD gamePid,bool publishHands) {
        pid=gamePid;
        process=OpenProcess(SYNCHRONIZE,FALSE,pid);
        if(!process){Log("Cannot open the source game process.");return false;}
        wchar_t name[100];VRIPC::MappingName(name,100,pid);
        const DWORD deadline=GetTickCount()+5000;
        do {
            mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
            if(mapping)break;
            if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT)break;
            Sleep(50);
        }while(static_cast<LONG>(deadline-GetTickCount())>0);
        if(!mapping){Log("The game's VR capture mapping is absent. Enable capture with F9 first.");return false;}
        shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
        if(!shared){Log("Cannot map the game's VR frame buffers.");return false;}
        if(shared->magic!=VRIPC::kMagic||shared->version!=VRIPC::kVersion||shared->bytes!=sizeof(VRIPC::SharedFrames)||shared->gamePid!=pid){
            InterlockedExchange(&shared->hostError,kSourceProtocol);
            Log("Game capture and VR host use incompatible IPC versions.");return false;
        }
        InterlockedExchange(&shared->hostReady,0);InterlockedExchange(&shared->hostError,0);
        InterlockedExchange(&shared->hostSubmittedFrames,0);
        InterlockedExchange(&shared->trackingTick,0);
        InterlockedExchange(&shared->trackingSequence,0);
        InterlockedExchange(&shared->recenterRequest,0);
        InterlockedExchange(&shared->recenterAck,0);
        if(publishHands) {
            hands=HandsIPC::CreateProducer(pid);
            if(hands)Log("6DOF hands channel claimed; publishing controller poses.");
            else Log("Hands channel unavailable; the game runs without hand markers.");
        }
        return true;
    }
    bool Running() const {
        return shared&&InterlockedCompareExchange(&shared->captureEnabled,0,0)!=0&&
            InterlockedCompareExchange(&shared->shutdown,0,0)==0&&
            WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    void PublishConfiguration(const Renderer& renderer) {
#ifdef CONTRACTS_OPENXR_HOST
        if(!ContractsOpenXR::Configured()){InterlockedExchange(&shared->hostReady,0);return;}
        if(InterlockedCompareExchange(&shared->hostReady,0,0))return;
#endif
        for(unsigned eye=0;eye<2;++eye){
            const auto& offset=renderer.eyeDescription[eye].HmdToEyeOffset;
            const auto& fov=renderer.hmd.DefaultEyeFov[eye];
            shared->eyeOffset[eye][0]=offset.x;shared->eyeOffset[eye][1]=offset.y;shared->eyeOffset[eye][2]=offset.z;
            shared->eyeFov[eye][0]=fov.LeftTan;shared->eyeFov[eye][1]=fov.RightTan;
            shared->eyeFov[eye][2]=fov.UpTan;shared->eyeFov[eye][3]=fov.DownTan;
            shared->recommendedWidth[eye]=static_cast<unsigned>(renderer.recommendedSize[eye].w);
            shared->recommendedHeight[eye]=static_cast<unsigned>(renderer.recommendedSize[eye].h);
        }
        MemoryBarrier();InterlockedExchange(&shared->hostReady,1);
    }
    // Latest predicted head pose for the game's transform hook; also serves
    // F7 recenter requests coming from the game and feeds the hands channel.
    void PublishTracking(Renderer& renderer,const ovrSessionStatus& sessionStatus) {
        if(sessionStatus.ShouldRecenter)InterlockedExchange(&shared->recenterRequest,1);
        if(InterlockedCompareExchange(&shared->recenterRequest,0,0)!=0) {
            // Never let the game adopt the old origin after acknowledging a
            // recenter. The next valid sample below establishes the new one.
            InterlockedExchange(&shared->trackingTick,0);
            ovrResult result=renderer.recenter?renderer.recenter(renderer.session):ovrSuccess;
            if(OVR_FAILURE(result))renderer.ApiError(result,"ovr_RecenterTrackingOrigin");
            else {
#ifdef CONTRACTS_OPENXR_HOST
                if(renderer.error==ovrError_InvalidOperation&&!ContractsOpenXR::state.error)renderer.error=0;
#endif
                InterlockedExchange(&shared->recenterRequest,0);
                InterlockedIncrement(&shared->recenterAck);
                Log("Tracking origin recentered at the game's request.");
            }
        }
        // Pose requests otherwise run once per idle compositor iteration,
        // contending with the game's render thread between eye-pair updates.
        // QPC gives a real 2 ms limit even when GetTickCount has a coarse timer.
        if(lastTrackingPoll&&FrameMetrics::Microseconds(lastTrackingPoll)<2000)return;
        lastTrackingPoll=FrameMetrics::Counter();
        const double displayTime=renderer.getDisplayTime(renderer.session,static_cast<long long>(renderer.submitted+1));
        const ovrTrackingState tracking=renderer.getTracking(renderer.session,displayTime,ovrFalse);
        PublishHands(renderer,tracking,sessionStatus);
        if((tracking.StatusFlags&ovrStatus_OrientationTracked)==0||!FinitePose(tracking.HeadPose.ThePose)) {
            InterlockedExchange(&shared->trackingTick,0);return;
        }
        const auto& q=tracking.HeadPose.ThePose.Orientation;
        const auto& p=tracking.HeadPose.ThePose.Position;
        InterlockedIncrement(&shared->trackingSequence);
        shared->trackingOrientation[0]=q.x;shared->trackingOrientation[1]=q.y;
        shared->trackingOrientation[2]=q.z;shared->trackingOrientation[3]=q.w;
        shared->trackingPosition[0]=p.x;shared->trackingPosition[1]=p.y;shared->trackingPosition[2]=p.z;
        MemoryBarrier();
        InterlockedExchange(&shared->trackingTick,static_cast<LONG>(GetTickCount()));
        InterlockedIncrement(&shared->trackingSequence);
    }
    // Builds the 6DOF frame (head + both Touch controllers) from the same
    // tracking state the head pose uses and seqlock-publishes it. A hand needs
    // both orientation and position tracked; inputs are read per hand.
    void PublishHands(Renderer& renderer,const ovrTrackingState& tracking,
                      const ovrSessionStatus& sessionStatus) {
        lastHeadQuatValid=false;
        if(!FinitePose(tracking.HeadPose.ThePose))return;
        const DWORD now=GetTickCount();
        Hands::TrackingFrame frame{};
        const auto& head=tracking.HeadPose.ThePose;
        const float quat[4]={head.Orientation.x,head.Orientation.y,head.Orientation.z,head.Orientation.w};
        Hands::RotationFromQuat(quat,frame.head.rotation);
        frame.head.position[0]=head.Position.x;frame.head.position[1]=head.Position.y;
        frame.head.position[2]=head.Position.z;
        frame.head.sensorTime=tracking.HeadPose.TimeInSeconds;frame.head.tick=now;
        frame.head.orientationValid=(tracking.StatusFlags&ovrStatus_OrientationTracked)!=0;
        frame.head.positionValid=(tracking.StatusFlags&ovrStatus_PositionTracked)!=0;
        for(int hand=0;hand<2;++hand) {
            const unsigned int flags=tracking.HandStatusFlags[hand];
            const ovrPosef& pose=tracking.HandPoses[hand].ThePose;
            handTrackingFlags[hand]=flags;handControllerTypes[hand]=0;
            if(FinitePose(pose)) {
                rawHandPositions[hand][0]=pose.Position.x;rawHandPositions[hand][1]=pose.Position.y;
                rawHandPositions[hand][2]=pose.Position.z;
            }
            if((flags&ovrStatus_OrientationTracked)!=0&&(flags&ovrStatus_PositionTracked)!=0&&FinitePose(pose)) {
                const float rotation[4]={pose.Orientation.x,pose.Orientation.y,pose.Orientation.z,pose.Orientation.w};
                Hands::RotationFromQuat(rotation,frame.hands[hand].pose.rotation);
                frame.hands[hand].pose.position[0]=pose.Position.x;
                frame.hands[hand].pose.position[1]=pose.Position.y;
                frame.hands[hand].pose.position[2]=pose.Position.z;
                frame.hands[hand].pose.sensorTime=tracking.HandPoses[hand].TimeInSeconds;
                frame.hands[hand].pose.tick=now;
                frame.hands[hand].pose.orientationValid=true;
                frame.hands[hand].pose.positionValid=true;
            }
            if(!renderer.getInput)continue;
            const ovrControllerType type=hand==0?ovrControllerType_LTouch:ovrControllerType_RTouch;
            // The installed runtime may append fields beyond SDK 1.10.
            struct Storage{ovrInputState value;unsigned char extra[64];} storage{};
            if(OVR_FAILURE(renderer.getInput(renderer.session,type,&storage.value)))continue;
            const ovrInputState& input=storage.value;
            handControllerTypes[hand]=input.ControllerType;
            if((input.ControllerType&type)==0)continue;
            const float trigger=input.IndexTrigger[hand],grip=input.HandTrigger[hand];
            const float stickX=input.Thumbstick[hand].x,stickY=input.Thumbstick[hand].y;
            const bool ranged=trigger>=-0.01f&&trigger<=1.01f&&grip>=-0.01f&&grip<=1.01f&&
                stickX>=-1.01f&&stickX<=1.01f&&stickY>=-1.01f&&stickY<=1.01f&&
                std::isfinite(trigger)&&std::isfinite(grip)&&std::isfinite(stickX)&&std::isfinite(stickY);
            if(!ranged)continue;
            frame.hands[hand].trigger=trigger;frame.hands[hand].grip=grip;
            frame.hands[hand].visualTrigger=static_cast<uint8_t>(std::lround(255.f*std::clamp(trigger,0.f,1.f)));
            frame.hands[hand].visualGrip=static_cast<uint8_t>(std::lround(255.f*std::clamp(grip,0.f,1.f)));
            frame.hands[hand].stick[0]=stickX;frame.hands[hand].stick[1]=stickY;
            frame.hands[hand].buttons=input.Buttons&(hand==0?ovrButton_LMask:ovrButton_RMask);
            frame.hands[hand].touches=input.Touches&
                (hand==0?(ovrTouch_LButtonMask|ovrTouch_LPoseMask):(ovrTouch_RButtonMask|ovrTouch_RPoseMask));
            frame.hands[hand].inputValid=true;
        }
        frame.present=sessionStatus.HmdPresent!=0;
        frame.mounted=sessionStatus.HmdMounted!=0;
        frame.tick=now;
        lastHands=frame;
        lastHeadQuat[0]=quat[0];lastHeadQuat[1]=quat[1];
        lastHeadQuat[2]=quat[2];lastHeadQuat[3]=quat[3];
        lastHeadQuatValid=true;
        PublishFilteredHands();
    }
};

struct CapturedEye {
    FrameMetrics::RateWindow sourceRate;
    std::uint64_t readCalls=0,readTotalUs=0,rejectedReads=0;
    LONG sequence=0;
    LONG cpuSequence=0;
    ContractsGPU::Object<ID3D11Texture2D> gpuTexture;
    bool gpuTransport=false;
    bool on12Transport=false;
    bool dxvkTransport=false,wgcTransport=false;
    std::uint64_t on12PairReads=0;
    std::uint64_t dxvkPairReads=0,wgcPairReads=0;
    std::uint64_t cpuPairReads=0;
    // Keep the current and prior input, the selected eye, and the image
    // referenced by a committed XR layer outside the write destination.
    ContractsGPU::Object<ID3D11Texture2D> cpuWriteTextures[4],cpuPreviousTexture;
    VRIPC::EyeMetadata cpuPreviousMetadata{};
    std::uint64_t directUploadCalls=0,directUploadBytes=0;
    VRIPC::EyeMetadata metadata{};
    std::vector<unsigned char> pixels;
    std::vector<unsigned char> readScratch;
    LONG uploadedSequence=0;
    bool uploaded=false;
};

bool ValidMetadata(const VRIPC::EyeMetadata& metadata,bool stereo) {
    if(metadata.width<16||metadata.height<16||metadata.width>VRIPC::kMaxWidth||metadata.height>VRIPC::kMaxHeight||
        metadata.stride!=metadata.width*4||metadata.frameId==0)return false;
    if(metadata.poseValid==VRIPC::kUiFrame||metadata.poseValid==VRIPC::kContextFrame||metadata.poseValid==VRIPC::kScopeFrame)return !stereo;
    if(metadata.poseValid!=VRIPC::kSceneFrame)return false;
    for(float tangent:metadata.fov)if(!std::isfinite(tangent)||tangent<=0.01f||tangent>10.0f)return false;
    const double squared=double(metadata.headOrientation[0])*metadata.headOrientation[0]+
        double(metadata.headOrientation[1])*metadata.headOrientation[1]+
        double(metadata.headOrientation[2])*metadata.headOrientation[2]+
        double(metadata.headOrientation[3])*metadata.headOrientation[3];
    return squared>0.9&&squared<1.1;
}

bool ReadEye(const VRIPC::EyeFrame& shared,CapturedEye& eye,DWORD minimumTick) {
    auto* sequence=const_cast<volatile LONG*>(&shared.sequence);
    const LONG before=InterlockedCompareExchange(sequence,0,0);
    if(before==0||(before&1)!=0||before==eye.cpuSequence)return false;
    const auto readStart=FrameMetrics::Counter();
    VRIPC::EyeMetadata metadata{};std::memcpy(&metadata,&shared.metadata,sizeof(metadata));
    if(!ValidMetadata(metadata,false)||static_cast<LONG>(metadata.tick-minimumTick)<0)return false;
    const std::size_t bytes=static_cast<std::size_t>(metadata.stride)*metadata.height;
    eye.readScratch.resize(bytes);std::memcpy(eye.readScratch.data(),shared.pixels,bytes);
    MemoryBarrier();const LONG after=InterlockedCompareExchange(sequence,0,0);
    if(before!=after||(after&1)!=0){++eye.rejectedReads;return false;}
    eye.pixels.swap(eye.readScratch);eye.cpuSequence=after;InterlockedIncrement(&eye.sequence);eye.metadata=metadata;
    eye.gpuTexture.Reset();eye.gpuTransport=false;eye.on12Transport=false;eye.dxvkTransport=false;eye.wgcTransport=false;
    eye.readTotalUs+=FrameMetrics::Microseconds(readStart);++eye.readCalls;
    eye.sourceRate.Observe(GetTickCount());return true;
}

bool ReadEyeDirect(VRIPC::EyeFrame& shared,CapturedEye& eye,DWORD minimumTick,
                   ID3D11Device* device,ID3D11DeviceContext* context,
                   bool history=false,ID3D11Texture2D* preserve=nullptr,ID3D11Texture2D* presented=nullptr){
    if(shared.uploadFeatures!=VRIPC::kDirectUploadLease||!device||!context)return false;
    VRIPC::UploadLease lease(shared,static_cast<LONG>(GetCurrentProcessId()));if(!lease)return false;
    const auto sequence=InterlockedCompareExchange(&shared.sequence,0,0);
    if(!sequence||(sequence&1)||sequence==eye.cpuSequence)return false;
    const auto begin=FrameMetrics::Counter();const auto metadata=shared.metadata;
    // Scope composition still needs its CPU aperture/aspect processing.
    if(!ValidMetadata(metadata,false)||metadata.poseValid==VRIPC::kScopeFrame||
       static_cast<LONG>(metadata.tick-minimumTick)<0)return false;
    ContractsGPU::Object<ID3D11Texture2D> image;
    if(history){
        if(eye.metadata.width!=metadata.width||eye.metadata.height!=metadata.height){
            for(auto& texture:eye.cpuWriteTextures)texture.Reset();
            eye.cpuPreviousTexture.Reset();
        }
        for(auto& texture:eye.cpuWriteTextures){
            if(texture.p&&(texture.p==eye.gpuTexture.p||texture.p==preserve||texture.p==presented))continue;
            if(!texture.p){
                D3D11_TEXTURE2D_DESC desc{};desc.Width=metadata.width;desc.Height=metadata.height;
                desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                if(FAILED(device->CreateTexture2D(&desc,nullptr,texture.Put())))return false;
            }
            image.Retain(texture.p);break;
        }
        if(!image.p)return false;
    }else if(eye.gpuTexture.p&&eye.gpuTexture.p!=presented&&!eye.gpuTransport&&eye.metadata.width==metadata.width&&eye.metadata.height==metadata.height)
        image.Retain(eye.gpuTexture.p);
    else{
        D3D11_TEXTURE2D_DESC desc{};desc.Width=metadata.width;desc.Height=metadata.height;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        if(FAILED(device->CreateTexture2D(&desc,nullptr,image.Put())))return false;
    }
    // UpdateSubresource snapshots the source before returning. The source
    // lease covers that call, so a producer can never overwrite its pixels.
    // No readScratch/pixels vector or host-side memcpy is involved.
    context->UpdateSubresource(image.p,0,nullptr,shared.pixels,metadata.stride,0);
    if(history){
        if(eye.metadata.poseValid==VRIPC::kSceneFrame&&metadata.poseValid==VRIPC::kSceneFrame&&
           eye.metadata.width==metadata.width&&eye.metadata.height==metadata.height){
            eye.cpuPreviousTexture.Retain(eye.gpuTexture.p);eye.cpuPreviousMetadata=eye.metadata;
        }else eye.cpuPreviousTexture.Reset();
    }
    eye.metadata=metadata;eye.cpuSequence=sequence;InterlockedIncrement(&eye.sequence);
    eye.gpuTexture=std::move(image);eye.gpuTransport=false;eye.on12Transport=false;eye.dxvkTransport=false;eye.wgcTransport=false;
    ++eye.directUploadCalls;eye.directUploadBytes+=std::uint64_t(metadata.stride)*metadata.height;
    eye.readTotalUs+=FrameMetrics::Microseconds(begin);++eye.readCalls;eye.sourceRate.Observe(GetTickCount());return true;
}

struct CPUFrameCollector {
    CapturedEye incoming[2];
    unsigned epoch=1,latestEpoch[2]{},previousEpoch[2]{};
    std::uint64_t lastPair=0;
    void Commit(CapturedEye& output,unsigned side,const VRIPC::EyeMetadata& metadata,ID3D11Texture2D* texture){
        output.metadata=metadata;output.gpuTexture.Retain(texture);
        if(!texture)output.pixels.swap(incoming[side].pixels);
        output.gpuTransport=false;output.on12Transport=false;output.dxvkTransport=false;output.wgcTransport=false;
        InterlockedIncrement(&output.sequence);output.sourceRate.Observe(GetTickCount());
    }
    void Read(VRIPC::SharedFrames& shared,CapturedEye output[2],bool changed[2],DWORD minimumTick,
              ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* const presented[2]=nullptr){
        bool received[2]{},special=false,compatibility=false;
        for(unsigned side=0;side<2;++side){
            auto& input=incoming[side];auto& target=output[side];
            const auto calls=input.readCalls,ticks=input.readTotalUs,rejected=input.rejectedReads;
            const auto uploads=input.directUploadCalls,bytes=input.directUploadBytes;
            received[side]=ReadEyeDirect(shared.eyes[side],input,minimumTick,device,context,true,target.gpuTexture.p,
                                         presented?presented[side]:nullptr);
            if(!received[side])received[side]=ReadEye(shared.eyes[side],input,minimumTick);
            target.readCalls+=input.readCalls-calls;target.readTotalUs+=input.readTotalUs-ticks;
            target.rejectedReads+=input.rejectedReads-rejected;
            target.directUploadCalls+=input.directUploadCalls-uploads;target.directUploadBytes+=input.directUploadBytes-bytes;
            if(received[side]){
                previousEpoch[side]=latestEpoch[side];latestEpoch[side]=epoch;
                special|=input.metadata.poseValid!=VRIPC::kSceneFrame;
                compatibility|=input.metadata.poseValid==VRIPC::kSceneFrame&&!input.gpuTexture.p;
            }
        }
        if(!received[0]&&!received[1])return;
        for(const auto& input:incoming)
            compatibility|=input.metadata.poseValid==VRIPC::kSceneFrame&&input.sequence&&!input.gpuTexture.p;
        if(special||compatibility){
            // Mono/UI/scope and old publishers keep the proven path. Clear
            // history across these boundaries so no pre-panel eye is reused.
            ++epoch;if(!epoch)++epoch;
            for(unsigned side=0;side<2;++side){
                latestEpoch[side]=previousEpoch[side]=0;incoming[side].cpuPreviousTexture.Reset();
                if(received[side]&&(!special||incoming[side].metadata.poseValid!=VRIPC::kSceneFrame)){
                    Commit(output[side],side,incoming[side].metadata,incoming[side].gpuTexture.p);changed[side]=true;
                }
            }
            return;
        }
        struct View {const VRIPC::EyeMetadata* metadata;ID3D11Texture2D* texture;unsigned epoch;};
        View views[2][2];
        for(unsigned side=0;side<2;++side){
            auto& input=incoming[side];
            views[side][0]={&input.metadata,input.gpuTexture.p,latestEpoch[side]};
            views[side][1]={&input.cpuPreviousMetadata,input.cpuPreviousTexture.p,previousEpoch[side]};
        }
        const View* selected[2]{};std::uint64_t newest=lastPair;
        for(unsigned side=0;side<2;++side)
            if(output[side].sequence&&output[side].metadata.poseValid==VRIPC::kSceneFrame)
                newest=std::max(newest,output[side].metadata.frameId/2);
        for(const auto& left:views[0])for(const auto& right:views[1]){
            const auto& a=*left.metadata;const auto& b=*right.metadata;
            const auto pair=a.frameId/2;
            if(!left.texture||!right.texture||left.epoch!=epoch||right.epoch!=epoch||
               a.poseValid!=VRIPC::kSceneFrame||b.poseValid!=VRIPC::kSceneFrame||
               !a.frameId||(a.frameId&1)||(b.frameId&1)!=1||a.frameId+1!=b.frameId||pair<=newest||
               a.width!=b.width||a.height!=b.height||FrameMetrics::TickGap(a.tick,b.tick)>100||
               static_cast<LONG>(a.tick-minimumTick)<0||static_cast<LONG>(b.tick-minimumTick)<0||
               (output[0].sequence&&static_cast<LONG>(a.tick-output[0].metadata.tick)<0)||
               (output[1].sequence&&static_cast<LONG>(b.tick-output[1].metadata.tick)<0))continue;
            newest=pair;selected[0]=&left;selected[1]=&right;
        }
        if(!selected[0])return;
        for(unsigned side=0;side<2;++side){
            Commit(output[side],side,*selected[side]->metadata,selected[side]->texture);
            ++output[side].cpuPairReads;changed[side]=true;
        }
        lastPair=newest;
    }
};

[[maybe_unused]] bool ReadEyeOn12(ContractsOn12::Consumer& consumer,CapturedEye& eye,unsigned side,DWORD minimumTick,
                 DWORD pid,ID3D11Device* device,ID3D11DeviceContext* context){
    const auto begin=FrameMetrics::Counter();
    consumer.Poll(pid,device,context);
    if(eye.sequence&&static_cast<LONG>(eye.metadata.tick-minimumTick)>0)minimumTick=eye.metadata.tick;
    VRIPC::EyeMetadata metadata{};ID3D11Texture2D* texture=nullptr;
    if(!consumer.ReadLatest(side,minimumTick,metadata,texture,eye.gpuTexture.p))return false;
    if(!ValidMetadata(metadata,true)){consumer.RequestCPU("invalid_scene_metadata");return false;}
    eye.metadata=metadata;eye.gpuTexture.Retain(texture);eye.gpuTransport=true;eye.on12Transport=true;eye.dxvkTransport=false;eye.wgcTransport=false;
    InterlockedIncrement(&eye.sequence);eye.sourceRate.Observe(GetTickCount());
    eye.readTotalUs+=FrameMetrics::Microseconds(begin);++eye.readCalls;return true;
}

bool ReadEyesOn12(ContractsOn12::Consumer& consumer,CapturedEye eyes[2],DWORD minimumTick,
                  DWORD pid,ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* const presented[2]=nullptr){
    const auto begin=FrameMetrics::Counter();
    consumer.Poll(pid,device,context);
    DWORD minimum[2]={minimumTick,minimumTick};
    ID3D11Texture2D* preserve[2]={eyes[0].gpuTexture.p,eyes[1].gpuTexture.p};
    for(unsigned eye=0;eye<2;++eye)
        if(eyes[eye].sequence&&static_cast<LONG>(eyes[eye].metadata.tick-minimum[eye])>0)minimum[eye]=eyes[eye].metadata.tick;
    VRIPC::EyeMetadata metadata[2]{};ID3D11Texture2D* textures[2]{};
    if(!consumer.ReadLatestPair(minimum,metadata,textures,preserve,presented))return false;
    if(!ValidMetadata(metadata[0],true)||!ValidMetadata(metadata[1],true)){
        consumer.RequestCPU("invalid_scene_metadata");return false;
    }
    const auto elapsed=FrameMetrics::Microseconds(begin);
    for(unsigned eye=0;eye<2;++eye){
        auto& target=eyes[eye];target.metadata=metadata[eye];target.gpuTexture.Retain(textures[eye]);
        target.gpuTransport=true;target.on12Transport=true;target.dxvkTransport=false;target.wgcTransport=false;++target.on12PairReads;
        InterlockedIncrement(&target.sequence);target.sourceRate.Observe(GetTickCount());
        target.readTotalUs+=elapsed/2;++target.readCalls;
    }
    return true;
}

bool ReadEyesDxvk(ContractsDxvk::Consumer& consumer,CapturedEye eyes[2],DWORD firstTick,
                  ID3D11Texture2D* const presented[2]){
    const auto start=FrameMetrics::Counter();
    DWORD minimum[2]={firstTick,firstTick};
    ID3D11Texture2D* const preserve[2]={eyes[0].gpuTexture.p,eyes[1].gpuTexture.p};
    for(unsigned eye=0;eye<2;++eye)
        if(eyes[eye].sequence&&static_cast<LONG>(eyes[eye].metadata.tick-minimum[eye])>0)minimum[eye]=eyes[eye].metadata.tick;
    VRIPC::EyeMetadata metadata[2]{};
    ID3D11Texture2D* textures[2]{};
    if(!consumer.ReadLatestPair(minimum,metadata,textures,preserve,presented))return false;
    const auto elapsed=FrameMetrics::Microseconds(start);
    for(unsigned eye=0;eye<2;++eye){
        auto& target=eyes[eye];
        target.metadata=metadata[eye];target.gpuTexture.Retain(textures[eye]);target.gpuTransport=true;
        target.on12Transport=false;target.dxvkTransport=true;target.wgcTransport=false;++target.dxvkPairReads;
        InterlockedIncrement(&target.sequence);target.sourceRate.Observe(GetTickCount());
        target.readTotalUs+=elapsed/2;++target.readCalls;
    }
    return true;
}

bool ReadEyesWgc(ContractsWgc::Consumer& consumer,CapturedEye eyes[2],DWORD firstTick,
                 Source& source,ID3D11Device* device,ID3D11DeviceContext* context,
                 ID3D11Texture2D* const presented[2]=nullptr){
    const auto start=FrameMetrics::Counter();
    const auto input=InterlockedCompareExchange(&source.shared->inputContext,0,0)&VRIPC::kInputContextMask;
    DWORD minimum[2]={firstTick,firstTick};
    ID3D11Texture2D* const preserve[2]={eyes[0].gpuTexture.p,eyes[1].gpuTexture.p};
    for(unsigned eye=0;eye<2;++eye)
        if(eyes[eye].sequence&&static_cast<LONG>(eyes[eye].metadata.tick-minimum[eye])>0)minimum[eye]=eyes[eye].metadata.tick;
    VRIPC::EyeMetadata metadata[2]{};
    ID3D11Texture2D* textures[2]{};
    if(!consumer.ReadPair(source.pid,device,context,input==VRIPC::kInputGame,minimum,metadata,textures,preserve,presented))
        return false;
    if(!ValidMetadata(metadata[0],true)||!ValidMetadata(metadata[1],true)){
        consumer.InvalidMetadata();
        return false;
    }
    for(unsigned side=0;side<2;++side)
        if(eyes[side].metadata.poseValid==VRIPC::kSceneFrame&&eyes[side].metadata.frameId>=metadata[side].frameId)
            return false;
    const auto elapsed=FrameMetrics::Microseconds(start);
    for(unsigned side=0;side<2;++side){
        auto& eye=eyes[side];
        eye.metadata=metadata[side];
        eye.gpuTexture.Retain(textures[side]);
        eye.gpuTransport=eye.wgcTransport=true;
        eye.on12Transport=eye.dxvkTransport=false;
        ++eye.wgcPairReads;
        InterlockedIncrement(&eye.sequence);
        eye.sourceRate.Observe(GetTickCount());
        eye.readTotalUs+=elapsed/2;++eye.readCalls;
    }
    return true;
}

ovrPosef EyePose(const VRIPC::EyeMetadata& frame,const ovrVector3f& offset) {
    ovrPosef pose{{frame.headOrientation[0],frame.headOrientation[1],frame.headOrientation[2],frame.headOrientation[3]},
        {frame.headPosition[0],frame.headPosition[1],frame.headPosition[2]}};
    const auto rotated=Rotate(pose.Orientation,offset);
    pose.Position.x+=rotated.x;pose.Position.y+=rotated.y;pose.Position.z+=rotated.z;return pose;
}

// ---- Touch controller to keyboard/mouse translation (SendInput) ----
struct Controls : ControllerInput::Settings {
    bool enabled=true;
    bool focusOnAction=true;
    // Stage-A hand aiming: pointing the right hand beyond a deadzone cone
    // steers the mouse like the right stick does.
    bool handAim=false;
    float aimDeadzoneDeg=10.f;
    float aimPixelsPerDegree=1.5f; // per 60 fps tick beyond the deadzone
};

ControllerInput::Settings ControllerMappingSettings(const Controls& controls,const Source& source,DWORD now){
    auto settings=static_cast<const ControllerInput::Settings&>(controls);
    const LONG capabilities=source.shared?InterlockedCompareExchange(&source.shared->inputContext,0,0):0;
    settings.nativeMenus=NativeUIIPC::MenuAvailable(source.uiFrame,now);
    settings.immersiveGrip=(capabilities&VRIPC::kInputNativeInteractions)!=0;
    settings.nativeReload=(capabilities&VRIPC::kInputNativeReload)!=0;
    settings.radialInventory=NativeUIIPC::Fresh(source.uiFrame,now)&&
        (source.uiFrame.enabled&NativeUIIPC::RadialInventory);
    settings.actionTapHold=source.ui&&NativeUIIPC::Fresh(source.uiFrame,now)&&
        (source.uiFrame.enabled&NativeUIIPC::ActionHints);
    settings.radialOpen=settings.radialInventory&&(source.uiFrame.wheel.open||(source.uiFrame.enabled&NativeUIIPC::InventoryFocused));
    settings.handMenu=false;
    return settings;
}

bool SendKey(WORD vk,bool down) {
    INPUT input{};input.type=INPUT_KEYBOARD;input.ki.wVk=vk;
    // Old DirectInput titles read scancodes and ignore virtual-key events.
    const UINT scan=MapVirtualKeyW(vk,MAPVK_VK_TO_VSC_EX);
    if(scan) {
        input.ki.wVk=0;input.ki.wScan=static_cast<WORD>(scan&0xff);
        input.ki.dwFlags|=KEYEVENTF_SCANCODE;
        // Some layouts (including the installed Russian layout) return the
        // keypad scan without E0 for navigation VKs, even with VSC_EX.
        // DirectInput needs E0 to distinguish arrows from NumPad 2/4/6/8.
        const bool navigation=(vk>=VK_PRIOR&&vk<=VK_DOWN)||vk==VK_INSERT||vk==VK_DELETE;
        if((scan&0xff00)==0xe000||navigation)input.ki.dwFlags|=KEYEVENTF_EXTENDEDKEY;
    }
    if(!down)input.ki.dwFlags|=KEYEVENTF_KEYUP;
    return SendInput(1,&input,sizeof(INPUT))==1;
}
bool SendMouseButton(DWORD downFlag,DWORD upFlag,bool down) {
    INPUT input{};input.type=INPUT_MOUSE;
    input.mi.dwFlags=down?downFlag:upFlag;
    return SendInput(1,&input,sizeof(INPUT))==1;
}

bool ReadMovementYaw(VRIPC::SharedFrames* shared,DWORD now,float& yaw,float& bodyTurn) {
    const LONG before=InterlockedCompareExchange(&shared->movementSequence,0,0);
    if(before==0||(before&1)!=0)return false;
    const DWORD tick=static_cast<DWORD>(InterlockedCompareExchange(&shared->movementTick,0,0));
    const float value=shared->movementYaw;
    const float turn=shared->bodyTurn;
    MemoryBarrier();
    const LONG after=InterlockedCompareExchange(&shared->movementSequence,0,0);
    if(before!=after||(after&1)!=0||tick==0||now-tick>250||!std::isfinite(value)||!std::isfinite(turn))return false;
    yaw=value;bodyTurn=turn;return true;
}

struct GameWindowSearch {
    DWORD pid=0;
    HWND window=nullptr;
    std::uint64_t area=0;
};
BOOL CALLBACK FindGameWindow(HWND window,LPARAM argument) {
    auto& search=*reinterpret_cast<GameWindowSearch*>(argument);
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    if(pid!=search.pid||!IsWindowVisible(window)||GetWindow(window,GW_OWNER)!=nullptr||
       (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)!=0)return TRUE;
    RECT client{};
    if(!GetClientRect(window,&client))return TRUE;
    const auto width=std::max<LONG>(0,client.right-client.left),height=std::max<LONG>(0,client.bottom-client.top);
    const auto area=static_cast<std::uint64_t>(width)*height;
    if(area>search.area){search.window=window;search.area=area;}
    return TRUE;
}
bool FocusGameWindow(DWORD gamePid) {
    GameWindowSearch search;search.pid=gamePid;
    EnumWindows(&FindGameWindow,reinterpret_cast<LPARAM>(&search));
    if(!search.window)return false;
    // Create the host thread's message queue before attaching input queues.
    // No keyboard or mouse events are synthesized to bypass foreground rules.
    MSG message{};PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE);
    const DWORD thread=GetCurrentThreadId();
    const DWORD foregroundThread=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
    const DWORD gameThread=GetWindowThreadProcessId(search.window,nullptr);
    const bool attachedForeground=foregroundThread&&foregroundThread!=thread&&
        AttachThreadInput(thread,foregroundThread,TRUE)!=FALSE;
    const bool attachedGame=gameThread&&gameThread!=thread&&gameThread!=foregroundThread&&
        AttachThreadInput(thread,gameThread,TRUE)!=FALSE;
    if(IsIconic(search.window))ShowWindow(search.window,SW_RESTORE);
    BringWindowToTop(search.window);
    SetForegroundWindow(search.window);
    SetActiveWindow(search.window);
    SetFocus(search.window);
    if(attachedGame)AttachThreadInput(thread,gameThread,FALSE);
    if(attachedForeground)AttachThreadInput(thread,foregroundThread,FALSE);
    DWORD focused=0;GetWindowThreadProcessId(GetForegroundWindow(),&focused);
    return focused==gamePid;
}

bool RouteControllerClick(DWORD gamePid) {
    DWORD foregroundPid=0;GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
    if(!gamePid||foregroundPid!=gamePid) {
        Log("Controller click skipped: the game lost foreground focus.");return false;
    }
    GameWindowSearch search;search.pid=gamePid;
    EnumWindows(&FindGameWindow,reinterpret_cast<LPARAM>(&search));
    RECT client{};POINT cursor{},top{},bottom{};
    if(!search.window||!GetClientRect(search.window,&client)||!GetCursorPos(&cursor)) {
        Log("Controller click skipped: game client or cursor position is unavailable.");return false;
    }
    top={client.left,client.top};bottom={client.right,client.bottom};
    if(!ClientToScreen(search.window,&top)||!ClientToScreen(search.window,&bottom)) {
        Log("Controller click skipped: game client screen bounds are unavailable.");return false;
    }
    client={top.x,top.y,bottom.x,bottom.y};
    if(!PtInRect(&client,cursor)) {
        MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);RECT visible{};
        const HMONITOR handle=MonitorFromWindow(search.window,MONITOR_DEFAULTTONEAREST);
        if(!handle||!GetMonitorInfoW(handle,&monitor)||!IntersectRect(&visible,&client,&monitor.rcMonitor)||
           !SetCursorPos(visible.left+(visible.right-visible.left)/2,visible.top+(visible.bottom-visible.top)/2)||
           !GetCursorPos(&cursor)||!PtInRect(&client,cursor)) {
            Log("Controller click skipped: no visible game client point could be selected.");return false;
        }
    }
    // Recheck the actual destination after a possible warp. Child windows
    // belong to the same game PID; an overlapping desktop window does not.
    DWORD destinationPid=0;GetWindowThreadProcessId(WindowFromPoint(cursor),&destinationPid);
    GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
    if(destinationPid!=gamePid||foregroundPid!=gamePid) {
        Log("Controller click skipped: its destination is outside the foreground game.");return false;
    }
    return true;
}

class TouchInput {
public:
    ~TouchInput(){Suspend();}
    void Poll(const Renderer& renderer,const Controls& controls,DWORD now,
              Source& source,ControllerInput::Context context,const ovrSessionStatus& status) {
        source_=&source;
        menuMouse_=controls.menuMouse;
        DWORD foregroundPid=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
        const bool active=controls.enabled&&renderer.getInput&&
            status.IsVisible&&status.HmdPresent&&status.HmdMounted;
        if(!active){Suspend();focusActivity_=false;lastPoll=now;return;}
        if(lastPoll&&now-lastPoll<3)return;
        const float dt=std::min(50.f,static_cast<float>(lastPoll?now-lastPoll:0));
        lastPoll=now;
        // The installed runtime may append fields beyond SDK 1.10.
        struct Storage{ovrInputState value;unsigned char extra[64];} storage{};
        if(OVR_FAILURE(renderer.getInput(renderer.session,ovrControllerType_Touch,&storage.value))){Suspend();focusActivity_=false;return;}
        const ovrInputState& input=storage.value;
        const unsigned connected=input.ControllerType&ovrControllerType_Touch;
        if(!connected){Suspend();focusActivity_=false;return;}
        ControllerInput::Input sample{};
        for(unsigned hand=0;hand<2;++hand) {
            if((connected&(1u<<hand))==0)continue;
            const float x=input.Thumbstick[hand].x,y=input.Thumbstick[hand].y;
            const float trigger=input.IndexTrigger[hand],grip=input.HandTrigger[hand];
            if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(trigger)||!std::isfinite(grip)||
                std::fabs(x)>1.01f||std::fabs(y)>1.01f||trigger<-.01f||trigger>1.01f||grip<-.01f||grip>1.01f) {
                Suspend();focusActivity_=false;return;
            }
            if(hand==ovrHand_Left) {
                sample.leftX=x;sample.leftY=y;sample.leftTrigger=trigger;sample.leftGrip=grip;
                if(input.Buttons&ovrButton_X)sample.buttons|=ControllerInput::X;
                if(input.Buttons&ovrButton_Y)sample.buttons|=ControllerInput::Y;
                if(input.Buttons&ovrButton_LThumb)sample.buttons|=ControllerInput::LThumb;
                if(input.Buttons&ovrButton_Enter)sample.buttons|=ControllerInput::Menu;
            } else {
                sample.rightX=x;sample.rightY=y;sample.rightTrigger=trigger;sample.rightGrip=grip;
                if(input.Buttons&ovrButton_A)sample.buttons|=ControllerInput::A;
                if(input.Buttons&ovrButton_B)sample.buttons|=ControllerInput::B;
                if(input.Buttons&ovrButton_RThumb)sample.buttons|=ControllerInput::RThumb;
            }
        }
        const bool activity=sample.buttons||std::hypot(sample.leftX,sample.leftY)>controls.deadzone||
            std::hypot(sample.rightX,sample.rightY)>controls.deadzone||
            sample.leftTrigger>controls.trigger||sample.rightTrigger>controls.trigger||
            sample.leftGrip>controls.trigger||sample.rightGrip>controls.trigger;
        const bool focusAction=activity&&!focusActivity_;
        focusActivity_=activity;
        if(foregroundPid!=source.pid) {
            // A controller action may recover the game's window after Dash or
            // the desktop took focus. Consume the whole first action, so it
            // cannot also become fire/confirm when the window becomes active.
            Suspend();
            if(controls.focusOnAction&&focusAction&&(!lastFocusAttempt_||now-lastFocusAttempt_>=1000)) {
                lastFocusAttempt_=now;
                if(FocusGameWindow(source.pid))Log("Game focus restored by controller activity; release controls before playing.");
            }
            return;
        }
        if(context==ControllerInput::Context::Suspended){Suspend();return;}
        if(connected!=controllerMask) {
            ReleaseAll();mapper.Reset();controllerMask=connected;previousContext=context;
        }
        previousContext=context;
        inventoryMouse_=context==ControllerInput::Context::Inventory;
        sample.movementYawValid=ReadMovementYaw(source.shared,now,sample.movementYaw,sample.bodyTurn);
        const bool freshUi=NativeUIIPC::Fresh(source.uiFrame,now);
        sample.postureValid=freshUi&&(source.uiFrame.enabled&NativePosture::Valid);
        sample.sneaking=sample.postureValid&&(source.uiFrame.enabled&NativePosture::Sneaking);
        sample.crouching=sample.postureValid&&(source.uiFrame.enabled&NativePosture::Crouching);
        sample.dragging=freshUi&&(source.uiFrame.enabled&NativePosture::Dragging);
        sample.nativeUiRoot=freshUi?(NativeUIIPC::OpticActive(source.uiFrame,now)?source.uiFrame.menuFocus:source.uiFrame.menuRoot):0;
        sample.nativeUiState=freshUi?source.uiFrame.enabled&(NativeUIIPC::Cinematic|NativeUIIPC::Scope|NativeUIIPC::Binocular|NativeUIIPC::Inventory|NativeUIIPC::Map|NativeUIIPC::MapModeMask):0;
        sample.opticalRifle=freshUi&&(source.uiFrame.enabled&NativeUIIPC::Scope);
        source.menuReading.Update(source.uiFrame,sample,now);
        if(freshUi&&(source.uiFrame.enabled&NativeUIIPC::Dialogue))sample.rightX=0.f;
        const auto mappingSettings=ControllerMappingSettings(controls,source,now);
        auto desired=mapper.Step(sample,mappingSettings,context,now);
        if(source.ui){
            if(keys['E']&&!desired.keys['E']&&desired.actionGesture==ActionGesture::Mode::Native&&source.actionGestureActive)
                desired.actionGesture=ActionGesture::Mode::Cancel;
            if(desired.actionGesture!=ActionGesture::Mode::Native||desired.keys['E'])
                NativeUIIPC::PublishActionGesture(source.ui,desired.actionGesture,now);
            source.actionGestureActive=desired.keys['E']&&desired.actionGesture!=ActionGesture::Mode::Native;
        }
        if(desired.actionStep)source.ActionStep(desired.actionStep,now);
        if(desired.briefingStep||desired.briefingConfirm)source.BriefingNavigate(desired.briefingStep,desired.briefingConfirm,now);
        if(desired.menuStep||desired.menuConfirm||desired.menuBack||desired.menuTab||desired.menuZoom||desired.menuPan)
            source.MenuNavigate(desired.menuStep,desired.menuConfirm,desired.menuBack,desired.menuTab,now,desired.menuZoom,desired.menuPan);
        if(desired.opticExit)source.ExitOptic(now);
        if(context==ControllerInput::Context::Menu||context==ControllerInput::Context::Map||context==ControllerInput::Context::Briefing||context==ControllerInput::Context::Optic)
            source.PumpMenuCommand(now);
        else source.CancelMenuCommands();
        source.uiInputActive=true;source.menuOpen=desired.keys[ControllerInput::Escape];source.menuSelected=0;
        source.actionsHeld=desired.keys['E'];
        if(desired.briefingBack&&!briefingBack_)source.Briefing(false,now);
        briefingBack_=desired.briefingBack;
        source.SetFire(desired.fire[0],desired.fire[1],now);
        if(desired.recenter) {
            InterlockedExchange(&source.shared->recenterRequest,1);
            Log("Tracking recenter requested by holding the right stick click.");
        }
        mouseX+=desired.mouseX;mouseY+=desired.mouseY;
        // Hand aiming adds to the same accumulator: the head-relative yaw and
        // pitch of the head->right-hand direction beyond a deadzone cone.
        if(context==ControllerInput::Context::Game&&!desired.keys['E']&&!mappingSettings.radialOpen&&controls.handAim&&source.lastHeadQuatValid) {
            const auto* headQuat=source.lastHeadQuat;
            const Hands::Pose& right=source.lastHands.hands[Hands::Right].pose;
            const Hands::Pose& head=source.lastHands.head;
            const bool fresh=right.orientationValid&&right.positionValid&&
                right.tick!=0&&now-right.tick<=100;
            if(fresh&&head.positionValid) {
                const float direction[3]={right.position[0]-head.position[0],
                    right.position[1]-head.position[1],right.position[2]-head.position[2]};
                const ovrQuatf inverse={-headQuat[0],-headQuat[1],-headQuat[2],headQuat[3]};
                const ovrVector3f local=Rotate(inverse,{direction[0],direction[1],direction[2]});
                const float yawDeg=std::atan2(local.x,-local.z)*57.2958f;
                const float pitchDeg=std::atan2(local.y,std::sqrt(local.x*local.x+local.z*local.z))*57.2958f;
                const float aimScale=controls.aimPixelsPerDegree*(dt/16.6f);
                if(std::fabs(yawDeg)>controls.aimDeadzoneDeg)
                    mouseX+=(std::fabs(yawDeg)-controls.aimDeadzoneDeg)*(yawDeg>0?1:-1)*aimScale;
                if(std::fabs(pitchDeg)>controls.aimDeadzoneDeg)
                    mouseY-=(std::fabs(pitchDeg)-controls.aimDeadzoneDeg)*(pitchDeg>0?1:-1)*aimScale;
            }
        }
        if(std::fabs(mouseX)>=1.f||std::fabs(mouseY)>=1.f) {
            INPUT move{};move.type=INPUT_MOUSE;move.mi.dwFlags=MOUSEEVENTF_MOVE;
            move.mi.dx=static_cast<LONG>(std::lround(mouseX));
            move.mi.dy=static_cast<LONG>(std::lround(mouseY));
            if(SendInput(1,&move,sizeof(INPUT))==1) {
                mouseX-=std::lround(mouseX);mouseY-=std::lround(mouseY);
            } else mouseX=mouseY=0;
        }
        const auto escaped=escapeSeparation.Step(desired.keys[ControllerInput::Escape],desired.keys[ControllerInput::Shift],
            keys[ControllerInput::Shift],now,static_cast<std::uint32_t>(context)^sample.nativeUiRoot);
        desired.keys[ControllerInput::Escape]=escaped.escape;desired.keys[ControllerInput::Shift]=escaped.shift;
        for(unsigned vk=0;vk<keys.size();++vk)Key(static_cast<WORD>(vk),desired.keys[vk]);
        Mouse(false,desired.leftMouse);Mouse(true,desired.rightMouse);
        if(desired.wheel) {
            INPUT wheel{};wheel.type=INPUT_MOUSE;wheel.mi.dwFlags=MOUSEEVENTF_WHEEL;
            wheel.mi.mouseData=static_cast<DWORD>(desired.wheel*WHEEL_DELTA);
            SendInput(1,&wheel,sizeof(INPUT));
        }
    }
private:
    void Suspend() {
        if(source_){
            if(source_->ui&&keys['E']&&source_->actionGestureActive)
                NativeUIIPC::PublishActionGesture(source_->ui,ActionGesture::Mode::Cancel,GetTickCount());
            source_->actionGestureActive=false;
            source_->menuReading={};
            source_->uiInputActive=false;source_->menuOpen=false;source_->actionsHeld=false;source_->CancelMenuCommands();
            const DWORD now=GetTickCount();source_->SetFire(false,false,now);
            source_->PublishFilteredHands();
        }
        briefingBack_=false;
        ReleaseAll();mapper.Reset();controllerMask=0;previousContext=ControllerInput::Context::Suspended;
    }
    void ReleaseAll() {
        escapeSeparation.Reset();
        for(unsigned vk=0;vk<keys.size();++vk)Key(static_cast<WORD>(vk),false);
        Mouse(false,false);Mouse(true,false);mouseX=mouseY=0;
    }
    void Key(WORD vk,bool down) {
        const auto slot=static_cast<unsigned>(vk&0xff);
        if(slot<keys.size()&&keys[slot]==down)return;
        if(SendKey(vk,down)&&slot<keys.size())keys[slot]=down;
    }
    void Mouse(bool right,bool active) {
        bool& previous=mouseButtons[right?1:0];
        if(previous==active)return;
        // Full CUI inventory consumes IS_Equip from the native mouse device
        // alias and never consults cursor coordinates. Do not warp it to the
        // centre or let that hover disturb the independently selected row.
        if(active&&!menuMouse_&&!inventoryMouse_&&(!source_||!RouteControllerClick(source_->pid)))return;
        const DWORD down=right?MOUSEEVENTF_RIGHTDOWN:MOUSEEVENTF_LEFTDOWN;
        const DWORD up=right?MOUSEEVENTF_RIGHTUP:MOUSEEVENTF_LEFTUP;
        if(SendMouseButton(down,up,active))previous=active;
    }
    ControllerInput::Mapper mapper;
    ControllerEscape::State escapeSeparation;
    bool inventoryMouse_=false;
    bool briefingBack_=false;
    Source* source_=nullptr;
    bool menuMouse_=false;
    ControllerInput::Context previousContext=ControllerInput::Context::Suspended;
    unsigned controllerMask=0;
    bool focusActivity_=false;
    DWORD lastFocusAttempt_=0;
    DWORD lastPoll=0;
    float mouseX=0,mouseY=0;
    bool mouseButtons[2]{};
    std::array<bool,256>keys{};
};

void WriteStatus(const Renderer& renderer,const Source* source,const ovrSessionStatus& sessionStatus,
    const CapturedEye* eyes,const char* phase) {
    FILE* status=_wfopen((outputDirectory+L"ContractsVRHost-status.json").c_str(),L"wb");
    if(!status)return;
    const DWORD now=GetTickCount();
    const unsigned ageLeft=eyes&&eyes[0].uploaded?now-eyes[0].metadata.tick:0;
    const unsigned ageRight=eyes&&eyes[1].uploaded?now-eyes[1].metadata.tick:0;
    const bool ready=source&&source->shared?InterlockedCompareExchange(&source->shared->hostReady,0,0)!=0:
        renderer.session&&renderer.device&&std::strstr(phase,"finished")==nullptr&&std::strstr(phase,"error")==nullptr;
    const bool handsActive=source&&source->hands;
    const bool leftTracked=handsActive&&source->lastHands.hands[0].pose.positionValid&&
        source->lastHands.hands[0].pose.tick!=0&&now-source->lastHands.hands[0].pose.tick<=100;
    const bool rightTracked=handsActive&&source->lastHands.hands[1].pose.positionValid&&
        source->lastHands.hands[1].pose.tick!=0&&now-source->lastHands.hands[1].pose.tick<=100;
    const bool handsConsumer=handsActive&&InterlockedCompareExchange(&source->hands->connected,0,0)!=0;
    float movementYaw=0,bodyTurn=0;
    const bool movementYawValid=source&&source->shared&&ReadMovementYaw(source->shared,now,movementYaw,bodyTurn);
    std::fprintf(status,"{\n  \"version\":\"0.3-contracts-vr-host\",\"hostPid\":%lu,\"gamePid\":%lu,\"phase\":\"%s\",\n"
        "  \"hostReady\":%s,\"hmdPresent\":%s,\"hmdMounted\":%s,\"visible\":%s,\n"
        "  \"framesSubmitted\":%llu,\"submitResult\":%d,\"error\":%d,\n"
        "  \"handsActive\":%s,\"handsLeftTracked\":%s,\"handsRightTracked\":%s,"
        "\"handsConsumerAlive\":%s,\"handsPublished\":%llu,\n"
        "  \"handTrackingFlags\":[%u,%u],\"handControllerTypes\":[%u,%u],"
        "\"rawHandPositions\":[[%.4f,%.4f,%.4f],[%.4f,%.4f,%.4f]],\n"
        "  \"sourceWidth\":%u,\"sourceHeight\":%u,\"leftFrameAgeMs\":%u,\"rightFrameAgeMs\":%u,\"renderMode\":\"%s\",\"inputContext\":%ld,\n"
        "  \"movementYawValid\":%s,\"movementYawDeg\":%.2f,\"bodyTurnErrorDeg\":%.2f,\n"
        "  \"transport\":\"%s\",\"directUploadFrames\":%llu,\"hostPixelCopyBytesAvoided\":%llu,\"on12PairUpdates\":%llu,\"cpuPairUpdates\":%llu,\"runtimeRefreshHz\":%.2f,\"hostSubmitHz\":%.2f,"
        "\"observedLeftHz\":%.2f,\"observedRightHz\":%.2f,\"dxvkPairUpdates\":%llu,\"wgcPairUpdates\":%llu,\"xrDirectCopies\":%llu,\n"
        "  \"leftFrameId\":%llu,\"rightFrameId\":%llu,\"leftPoseValid\":%u,\"rightPoseValid\":%u,"
        "\"stereoPairAvailable\":%s,\n"
        "  \"ipcReadCpuMeanMs\":%.3f,\"uploadCpuMeanMs\":%.3f,\"submitCpuMeanMs\":%.3f,\"ipcRejectedReads\":%llu,\n"
        "  \"wristVisible\":%s,\"wristAvailable\":%s,\"wristMenuOpen\":%s,\"wristMenuSelected\":%u,"
        "\"nativeUIFresh\":%s,\"health\":%d,\"alarm\":%.4f,\n"
        "  \"ammoVisible\":[%s,%s],\"controlHintsVisible\":[%s,%s],\"magazines\":[%d,%d],\"reserve\":[%d,%d],\"nativeMenuRoot\":%u,\"nativeMenuFocus\":%u\n}\n",
        GetCurrentProcessId(),source?source->pid:0,phase,ready?"true":"false",
        sessionStatus.HmdPresent?"true":"false",sessionStatus.HmdMounted?"true":"false",sessionStatus.IsVisible?"true":"false",
        renderer.submitted,renderer.lastSubmit,renderer.error,
        handsActive?"true":"false",leftTracked?"true":"false",rightTracked?"true":"false",
        handsConsumer?"true":"false",static_cast<unsigned long long>(handsActive?source->handsPublished:0),
        source?source->handTrackingFlags[0]:0,source?source->handTrackingFlags[1]:0,
        source?source->handControllerTypes[0]:0,source?source->handControllerTypes[1]:0,
        source?source->rawHandPositions[0][0]:0,source?source->rawHandPositions[0][1]:0,source?source->rawHandPositions[0][2]:0,
        source?source->rawHandPositions[1][0]:0,source?source->rawHandPositions[1][1]:0,source?source->rawHandPositions[1][2]:0,
        renderer.width,renderer.height,ageLeft,ageRight,renderer.renderMode,
        source&&source->shared?InterlockedCompareExchange(&source->shared->inputContext,0,0):0,
        movementYawValid?"true":"false",movementYawValid?movementYaw*57.2957795f:0,movementYawValid?bodyTurn*57.2957795f:0,
        eyes&&eyes[0].on12Transport&&eyes[1].on12Transport?"gpu_shared_d3d12_on12":
        eyes&&eyes[0].dxvkTransport&&eyes[1].dxvkTransport?"gpu_shared_dxvk":
        eyes&&eyes[0].wgcTransport&&eyes[1].wgcTransport?"gpu_windows_capture":
        eyes&&eyes[0].gpuTransport&&eyes[1].gpuTransport?"gpu_shared_d3d11":
            eyes&&(eyes[0].gpuTexture.p||eyes[1].gpuTexture.p)?"cpu_readback_direct_upload":"cpu_shared_memory",
        static_cast<unsigned long long>(eyes?eyes[0].directUploadCalls+eyes[1].directUploadCalls:0),
        static_cast<unsigned long long>(eyes?eyes[0].directUploadBytes+eyes[1].directUploadBytes:0),
        static_cast<unsigned long long>(eyes?eyes[0].on12PairReads:0),
        static_cast<unsigned long long>(eyes?eyes[0].cpuPairReads:0),
        renderer.hmd.DisplayRefreshRate,renderer.submitRate.Hz(now),
        eyes?eyes[0].sourceRate.Hz(now):0,eyes?eyes[1].sourceRate.Hz(now):0,
        static_cast<unsigned long long>(eyes?eyes[0].dxvkPairReads:0),
        static_cast<unsigned long long>(eyes?eyes[0].wgcPairReads:0),static_cast<unsigned long long>(renderer.xrDirectCopies),
        static_cast<unsigned long long>(eyes?eyes[0].metadata.frameId:0),
        static_cast<unsigned long long>(eyes?eyes[1].metadata.frameId:0),
        eyes?eyes[0].metadata.poseValid:0,eyes?eyes[1].metadata.poseValid:0,
        eyes&&eyes[0].sequence&&eyes[1].sequence&&
            eyes[0].metadata.poseValid==VRIPC::kSceneFrame&&eyes[1].metadata.poseValid==VRIPC::kSceneFrame&&
            (eyes[0].metadata.frameId&1)==0&&(eyes[1].metadata.frameId&1)==1&&
            eyes[0].metadata.frameId/2==eyes[1].metadata.frameId/2?"true":"false",
        eyes?(eyes[0].readTotalUs+eyes[1].readTotalUs)/(1000.0*std::max<std::uint64_t>(1,eyes[0].readCalls+eyes[1].readCalls)):0,
        renderer.uploadTotalUs/(1000.0*std::max<std::uint64_t>(1,renderer.uploadCalls)),
        renderer.submitTotalUs/(1000.0*std::max<unsigned long long>(1,renderer.submitted)),
        static_cast<unsigned long long>(eyes?eyes[0].rejectedReads+eyes[1].rejectedReads:0),
        renderer.wristVisible?"true":"false",renderer.wristAvailable?"true":"false",source&&source->menuOpen?"true":"false",
        source?source->menuSelected:0,source&&NativeUIIPC::Fresh(source->uiFrame,now)?"true":"false",
        source?source->uiFrame.health:0,source?source->uiFrame.alarm:0.f,
        renderer.ammoPanel[0].visible?"true":"false",renderer.ammoPanel[1].visible?"true":"false",
        renderer.controlHints[0].visible?"true":"false",renderer.controlHints[1].visible?"true":"false",
        source?source->uiFrame.ammo[0].magazine:0,source?source->uiFrame.ammo[1].magazine:0,
        source?source->uiFrame.ammo[0].reserve:-1,source?source->uiFrame.ammo[1].reserve:-1,
        source?source->uiFrame.menuRoot:0,source?source->uiFrame.menuFocus:0);
    std::fclose(status);
}

int RunCapture(DWORD pid,unsigned seconds) {
    ScopedTimerResolution timerResolution;
    Source source;
    Renderer renderer;
    RecordingMirror::Capture recording(pid); // Destroy before the runtime/device.
    const auto settingsPath=outputDirectory+L"vr.ini";
    const bool publishHands=GetPrivateProfileIntW(L"Hands",L"Enabled",0,settingsPath.c_str())!=0;
    if(!source.Open(pid,publishHands)){Renderer unused;unused.error=kSourceMissing;CapturedEye none[2]{};WriteStatus(unused,&source,{},none,"source_missing");return 2;}
    const unsigned panelWidth=GetPrivateProfileIntW(L"VR",L"PanelWidthMm",3600,settingsPath.c_str());
    const unsigned panelDistance=GetPrivateProfileIntW(L"VR",L"PanelDistanceMm",2000,settingsPath.c_str());
    renderer.panelWidth=(panelWidth>=1500&&panelWidth<=6000?panelWidth:3600)/1000.f;
    renderer.panelDistance=(panelDistance>=750&&panelDistance<=4000?panelDistance:2000)/1000.f;
    if(!renderer.Connect()){
        InterlockedExchange(&source.shared->hostError,renderer.error);
        CapturedEye none[2]{};
        WriteStatus(renderer,&source,{},none,"runtime_error");return 3;
    }
    source.PublishConfiguration(renderer);
    Controls controls;
    controls.enabled=GetPrivateProfileIntW(L"Controls",L"Enabled",1,settingsPath.c_str())!=0;
    renderer.enableWristUI=GetPrivateProfileIntW(L"UI",L"Enabled",1,settingsPath.c_str())!=0;
    renderer.wristControlHints=WristControlHints::ReadEnabled((outputDirectory+L"mod.ini").c_str());
    renderer.wristHUD=GetPrivateProfileIntW(L"UI",L"WristHUD",1,settingsPath.c_str())!=0;
    renderer.wristInspectOnly=GetPrivateProfileIntW(L"UI",L"WristHUDInspectOnly",1,settingsPath.c_str())!=0;
    renderer.actionsAtHand=GetPrivateProfileIntW(L"UI",L"ActionsAtHand",1,settingsPath.c_str())!=0;
    renderer.ammoAtWeapon=GetPrivateProfileIntW(L"UI",L"AmmoAtWeapon",1,settingsPath.c_str())!=0;
    renderer.ammoInspectRollDegrees=static_cast<float>(std::clamp(GetPrivateProfileIntW(L"UI",L"AmmoInspectRollDegrees",50,settingsPath.c_str()),30u,85u));
    controls.handMenu=false;
    controls.focusOnAction=GetPrivateProfileIntW(L"Controls",L"FocusOnAction",1,settingsPath.c_str())!=0;
    controls.mouseSensitivity=static_cast<float>(GetPrivateProfileIntW(L"Controls",L"MouseSensitivity",14,settingsPath.c_str()));
    controls.rightStickTurnScale=std::clamp(GetPrivateProfileIntW(L"Controls",L"RightStickTurnPercent",250,settingsPath.c_str()),25u,500u)/100.f;
    controls.bodyFollowSpeed=std::clamp(GetPrivateProfileIntW(L"Controls",L"BodyFollowSpeedPercent",200,settingsPath.c_str()),25u,400u)/100.f;
    const unsigned deadzone=GetPrivateProfileIntW(L"Controls",L"DeadzonePercent",35,settingsPath.c_str());
    const unsigned trigger=GetPrivateProfileIntW(L"Controls",L"TriggerPercent",55,settingsPath.c_str());
    controls.deadzone=(deadzone>=5&&deadzone<=70?deadzone:35)/100.f;
    controls.trigger=(trigger>=20&&trigger<=95?trigger:55)/100.f;
    if(controls.mouseSensitivity<1||controls.mouseSensitivity>100)controls.mouseSensitivity=14;
    controls.handAim=GetPrivateProfileIntW(L"Controls",L"HandAim",0,settingsPath.c_str())!=0;
    const unsigned aimDeadzone=GetPrivateProfileIntW(L"Controls",L"HandAimDeadzoneDeg",10,settingsPath.c_str());
    const unsigned aimGain=GetPrivateProfileIntW(L"Controls",L"HandAimGainX10",15,settingsPath.c_str());
    controls.aimDeadzoneDeg=(aimDeadzone>=3&&aimDeadzone<=40?aimDeadzone:10);
    controls.aimPixelsPerDegree=(aimGain>=1&&aimGain<=100?aimGain:15)/10.f;
    controls.rightStickPitch=GetPrivateProfileIntW(L"Controls",L"RightStickPitch",0,settingsPath.c_str())!=0;
    controls.menuWasd=GetPrivateProfileIntW(L"Controls",L"MenuWASD",1,settingsPath.c_str())!=0;
    controls.menuMouse=GetPrivateProfileIntW(L"Controls",L"MenuMouse",0,settingsPath.c_str())!=0;
    controls.inventoryWheel=GetPrivateProfileIntW(L"Controls",L"InventoryWheel",0,settingsPath.c_str())!=0;
    controls.movementHeadRelative=GetPrivateProfileIntW(L"Controls",L"MovementHeadRelative",1,settingsPath.c_str())!=0;
    const unsigned menuSensitivity=GetPrivateProfileIntW(L"Controls",L"MenuMouseSensitivity",10,settingsPath.c_str());
    const unsigned menuThreshold=GetPrivateProfileIntW(L"Controls",L"MenuThresholdPercent",55,settingsPath.c_str());
    controls.menuMouseSensitivity=(menuSensitivity>=1&&menuSensitivity<=100?menuSensitivity:10);
    controls.menuThreshold=(menuThreshold>=35&&menuThreshold<=90?menuThreshold:55)/100.f;
    if(controls.enabled) {
        Log(controls.menuWasd?
            "Touch menus: left stick WASD selection, A confirm, B/Menu back. No stick cursor unless MenuMouse=1.":
            "Touch menus: left stick arrow selection, A confirm, B/Menu back. No stick cursor unless MenuMouse=1.");
        Log("Touch game: LT/RT fire, X left reload, A right reload, B sneak/crouch, left stick click sprint, right stick hold recenter. Hold Y for actions. Highlight Inventory to show the 3D wheel, use Grip to equip, and release Y to close. Grip at either side of the head to draw from a holster. Menu opens native pause.");
        if(controls.movementHeadRelative)Log("Head-relative movement waits for a fresh game-published input-camera basis.");
    }
    TouchInput touch;
    CapturedEye eyes[2]{};
    CPUFrameCollector cpuCollector;
    const bool completedCPUPairs=GetPrivateProfileIntW(L"VR",L"CPUCompletedPairs",1,settingsPath.c_str())!=0;
    HostFrameDiagnostics timing(GetPrivateProfileIntW(L"Diagnostics",L"PerformanceLog",1,settingsPath.c_str())!=0);
    ContractsGPU::Consumer gpuConsumer;
    ContractsOn12::Consumer on12Consumer;
    ContractsDxvk::Consumer dxvkConsumer;
    ContractsWgc::Consumer wgcConsumer;
    const bool wgcEnabled=ContractsWgc::Requested(settingsPath.c_str());
    dxvkConsumer.Open(source.pid,renderer.device,renderer.context,GetPrivateProfileIntW(L"VR",L"DXVKGPUTransport",1,settingsPath.c_str())!=0);
    ovrSessionStatus status{};
    DWORD start=GetTickCount(),lastStatus=start,lastWaitingMessage=start;
    std::uint64_t lastSubmit=0;
    const auto submitIntervalUs=std::max<std::uint64_t>(1000,static_cast<std::uint64_t>(1000000.0/
        std::max(45.f,renderer.hmd.DisplayRefreshRate)));
    const auto submitFrame=[&](bool stereo,double sampleTime){
        const auto begin=timing.StartStage();
        const bool okay=stereo?renderer.SubmitStereo(sampleTime):renderer.SubmitQuad(sampleTime);
        timing.FinishStage(HostFrameDiagnostics::Stage::Submit,begin);
        return okay;
    };
    int exitCode=0;
    while(source.Running()&&(!seconds||GetTickCount()-start<seconds*1000)){
        bool submittedThisIteration=false;
        const auto waitBegin=timing.StartStage();
        const bool statusOkay=renderer.Status(status);
        timing.FinishStage(HostFrameDiagnostics::Stage::FrameWait,waitBegin);
        if(!statusOkay){exitCode=4;break;}
        InterlockedExchange(&source.shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
        InterlockedExchange(&source.shared->hostVisible,status.IsVisible?1:0);
        InterlockedExchange(&source.shared->hostHmdPresent,status.HmdPresent?1:0);
        if(status.ShouldQuit||status.DisplayLost){
            renderer.Error(ovrError_DisplayLost,"The VR runtime requested shutdown or its display was lost. Toggle F9 after reconnecting.");exitCode=4;break;
        }
        source.PublishTracking(renderer,status);
#ifdef CONTRACTS_OPENXR_HOST
        source.PublishConfiguration(renderer);
#endif
        bool changed[2]{};
        const auto readBegin=timing.StartStage();
        ID3D11Texture2D* const presented[]{renderer.PresentedSource(0),renderer.PresentedSource(1)};
        if(completedCPUPairs)cpuCollector.Read(*source.shared,eyes,changed,start,renderer.device,renderer.context,presented);
        else for(unsigned eye=0;eye<2;++eye){
            changed[eye]=ReadEyeDirect(source.shared->eyes[eye],eyes[eye],start,renderer.device,renderer.context,false,nullptr,presented[eye]);
            if(!changed[eye])changed[eye]=ReadEye(source.shared->eyes[eye],eyes[eye],start);
        }
        gpuConsumer.Tick(source.pid,renderer.device);
        for(unsigned eye=0;eye<2;++eye){
            VRIPC::EyeMetadata metadata{};ContractsGPU::Object<ID3D11Texture2D> texture;
            if(gpuConsumer.Read(eye,renderer.device,renderer.context,start,metadata,texture,eyes[eye].gpuTexture.p,presented[eye])){
                if(!ValidMetadata(metadata,true)){gpuConsumer.Fail();continue;}
                eyes[eye].metadata=metadata;eyes[eye].gpuTexture=std::move(texture);eyes[eye].gpuTransport=true;
                eyes[eye].on12Transport=false;eyes[eye].dxvkTransport=false;eyes[eye].wgcTransport=false;
                InterlockedIncrement(&eyes[eye].sequence);eyes[eye].sourceRate.Observe(GetTickCount());changed[eye]=true;
            }
        }
        if(ReadEyesOn12(on12Consumer,eyes,start,source.pid,renderer.device,renderer.context,presented))changed[0]=changed[1]=true;
        if(ReadEyesDxvk(dxvkConsumer,eyes,start,presented))changed[0]=changed[1]=true;
        if(wgcEnabled&&ReadEyesWgc(wgcConsumer,eyes,start,source,renderer.device,renderer.context,presented))
            changed[0]=changed[1]=true;
        timing.FinishStage(HostFrameDiagnostics::Stage::SharedImages,readBegin);
        DWORD now=GetTickCount();
        source.ReadUI(now);now=GetTickCount();
        // Compute availability before mapping Menu, so tracking loss cannot
        // consume the native pause button into an invisible local panel.
        renderer.UpdateWrist(source.uiFrame,source.actionsHeld,0,source.lastHands,source.lastHeadQuat,now);
        const bool fresh[2]={eyes[0].sequence&&now-eyes[0].metadata.tick<=1000,
                             eyes[1].sequence&&now-eyes[1].metadata.tick<=1000};
        const LONG fullInputContext=InterlockedCompareExchange(&source.shared->inputContext,0,0);
        const LONG inputContext=fullInputContext&VRIPC::kInputContextMask;
        const unsigned latestEye=fresh[0]&&(!fresh[1]||
            static_cast<LONG>(eyes[0].metadata.tick-eyes[1].metadata.tick)>=0)?0:1;
        const auto latestKind=fresh[latestEye]?eyes[latestEye].metadata.poseValid:0;
        ControllerInput::Context controllerContext=ControllerInput::Context::Suspended;
        if(NativeUIIPC::CinematicActive(source.uiFrame,now))controllerContext=ControllerInput::Context::Cinematic;
        else if(NativeUIIPC::OpticActive(source.uiFrame,now))controllerContext=ControllerInput::Context::Optic;
        else if(NativeUIIPC::MenuAvailable(source.uiFrame,now))controllerContext=(source.uiFrame.enabled&NativeUIIPC::Map)?ControllerInput::Context::Map:
            (source.uiFrame.enabled&NativeUIIPC::Inventory)?ControllerInput::Context::Inventory:source.uiFrame.briefing?ControllerInput::Context::Briefing:ControllerInput::Context::Menu;
        else if(inputContext==VRIPC::kInputMenu)controllerContext=NativeUIIPC::Fresh(source.uiFrame,now)&&source.uiFrame.briefing?ControllerInput::Context::Briefing:ControllerInput::Context::Menu;
        else if(inputContext==VRIPC::kInputGame)controllerContext=ControllerInput::Context::Game;
        else if(inputContext==VRIPC::kInputInventory)controllerContext=ControllerInput::Context::Inventory;
        else if(inputContext==VRIPC::kInputMap)controllerContext=ControllerInput::Context::Map;
        else if(inputContext==VRIPC::kInputUnknown) {
            if(latestKind==VRIPC::kSceneFrame)controllerContext=ControllerInput::Context::Game;
            else if(latestKind==VRIPC::kUiFrame)controllerContext=ControllerInput::Context::Menu;
            else if(latestKind==VRIPC::kContextFrame)controllerContext=ControllerInput::Context::Actions;
        }
        touch.Poll(renderer,controls,now,source,controllerContext,status);
        if(source.uiInputActive&&status.IsVisible&&status.HmdMounted&&status.HmdPresent)
            renderer.UpdateWrist(source.uiFrame,source.actionsHeld,0,source.lastHands,source.lastHeadQuat,now);
        else renderer.wristVisible=false;
        renderer.HideAmmo(); // All status/ammunition now lives beside held-Y actions.
        renderer.UpdateControlHints(source.uiFrame,source.lastHands,source.lastHeadQuat,now,
            controls.enabled&&source.uiInputActive&&status.IsVisible&&status.HmdMounted&&status.HmdPresent&&
                controllerContext==ControllerInput::Context::Game&&latestKind==VRIPC::kSceneFrame,
            source.actionsHeld,(fullInputContext&VRIPC::kInputNativeInteractions)!=0);
        // Alternating eyes normally differ by one game frame; a moving scene
        // must not pair eyes captured from different tracked-pose pairs. A new
        // panel frame also takes priority over the previous mission's eyes.
        const auto gap=FrameMetrics::TickGap(eyes[0].metadata.tick,eyes[1].metadata.tick);
        const bool sceneViews=fresh[0]&&fresh[1]&&
            inputContext!=VRIPC::kInputMenu&&inputContext!=VRIPC::kInputSuspended&&
            inputContext!=VRIPC::kInputInventory&&inputContext!=VRIPC::kInputMap&&
            latestKind==VRIPC::kSceneFrame&&
            eyes[0].metadata.poseValid==VRIPC::kSceneFrame&&eyes[1].metadata.poseValid==VRIPC::kSceneFrame&&
            eyes[0].metadata.width==eyes[1].metadata.width&&eyes[0].metadata.height==eyes[1].metadata.height;
        const bool stereo=sceneViews&&
            (eyes[0].metadata.frameId&1)==0&&(eyes[1].metadata.frameId&1)==1&&
            eyes[0].metadata.frameId/2==eyes[1].metadata.frameId/2&&gap<=100;
        const bool pendingStereoPair=sceneViews&&!stereo&&gap<=100;
        const unsigned monoEye=latestEye;
        const bool opaque=fresh[monoEye]&&latestKind==VRIPC::kScopeFrame;
        const bool mono=fresh[monoEye]&&(latestKind==VRIPC::kUiFrame||latestKind==VRIPC::kContextFrame||opaque);
        const bool hadScene=std::strcmp(renderer.renderMode,"scene")==0||std::strcmp(renderer.renderMode,"scene_hold")==0;
        const auto sceneTiming=timing.ObserveScene(now,
            status.IsVisible&&status.HmdMounted&&controllerContext==ControllerInput::Context::Game&&(stereo||(!mono&&hadScene)),
            stereo?&eyes[1].metadata:nullptr);
        if(sceneTiming.event!=HostFrameDiagnostics::SceneEvent::None){
            const auto dxvkTick=dxvkConsumer.section?static_cast<DWORD>(ContractsDxvk::Load(dxvkConsumer.section->shared->source.tick)):0;
            const long producerAge=dxvkTick?static_cast<long>(GetTickCount()-dxvkTick):-1;
            char message[352];
            std::snprintf(message,sizeof(message),"Compositor scene frames %s after %lu ms. Eye frames %llu/%llu, DXVK producer age %ld ms. "
                "%u polls without a pair, peak stage ms wait=%lu shared=%lu upload=%lu submit=%lu idle=%lu.",
                sceneTiming.event==HostFrameDiagnostics::SceneEvent::Stalled?"stalled":"resumed",sceneTiming.elapsed,
                static_cast<unsigned long long>(eyes[0].metadata.frameId),static_cast<unsigned long long>(eyes[1].metadata.frameId),producerAge,
                sceneTiming.polls,sceneTiming.peak[0],sceneTiming.peak[1],sceneTiming.peak[2],sceneTiming.peak[3],sceneTiming.peak[4]);
            Log(message);
            if(on12Consumer.shared&&on12Consumer.generation&&on12Consumer.ready.p){
                const auto fence=on12Consumer.ready->GetCompletedValue();
                const auto progress=On12Progress(*on12Consumer.shared,on12Consumer.generation,fence);
                const auto age=[sampled=GetTickCount()](DWORD tick){return tick?static_cast<long>(sampled-tick):-1L;};
                std::snprintf(message,sizeof(message),"On12 scene ring: generation %u, ready fence %llu, published %llu/%llu "
                    "(age %ld/%ld ms), fence complete %llu/%llu.",on12Consumer.generation,static_cast<unsigned long long>(fence),
                    static_cast<unsigned long long>(progress.published[0]),static_cast<unsigned long long>(progress.published[1]),
                    age(progress.tick[0]),age(progress.tick[1]),static_cast<unsigned long long>(progress.completed[0]),
                    static_cast<unsigned long long>(progress.completed[1]));
                Log(message);
            }
        }
        if(stereo||mono) {
            const auto& selected=eyes[stereo?0:monoEye].metadata;
            const char* mode=stereo?"scene":opaque?"scope":"panel";
            const bool modeChanged=std::strcmp(renderer.renderMode,mode)!=0;
            const bool dimensionsChanged=renderer.width!=selected.width||renderer.height!=selected.height;
            const auto uploadBegin=timing.StartStage();
            if(!renderer.EnsureChains(selected.width,selected.height)){
                timing.FinishStage(HostFrameDiagnostics::Stage::SwapchainUpload,uploadBegin);exitCode=5;break;
            }
            if(dimensionsChanged){eyes[0].uploaded=eyes[1].uploaded=false;changed[0]=changed[1]=true;}
            bool uploadFailed=false;
            for(unsigned eye=0;eye<(stereo?2u:1u);++eye) {
                const unsigned sourceEye=stereo?eye:monoEye;
                if(eyes[eye].uploadedSequence==eyes[sourceEye].sequence&&eyes[eye].uploaded&&!modeChanged)continue;
                const auto& f=eyes[sourceEye].metadata;
                const bool uploaded=!opaque&&eyes[sourceEye].gpuTexture.p?renderer.UploadGPU(eye,eyes[sourceEye].gpuTexture.p,stereo):
                    opaque?renderer.UploadOpaqueMono(eyes[sourceEye].pixels.data(),f.stride):renderer.Upload(eye,eyes[sourceEye].pixels.data(),f.stride);
                if(!uploaded){uploadFailed=true;break;}
                if(stereo) {
                    renderer.layer.Header.Flags=ovrLayerFlag_HighQuality;
                    renderer.layer.ColorTexture[eye]=renderer.chains[eye];
                    renderer.layer.RenderPose[eye]=EyePose(f,renderer.eyeDescription[eye].HmdToEyeOffset);
                    renderer.layer.Fov[eye]=ovrFovPort{f.fov[2],f.fov[3],f.fov[0],f.fov[1]};
                }
                eyes[eye].uploaded=true;eyes[eye].uploadedSequence=eyes[sourceEye].sequence;
            }
            timing.FinishStage(HostFrameDiagnostics::Stage::SwapchainUpload,uploadBegin);
            if(uploadFailed){exitCode=5;break;}
            renderer.SetRenderMode(mode);
            if(opaque)renderer.wristVisible=false;
            const bool layoutChanged=mono&&!opaque&&ConfigureMenuPanel(renderer,source.uiFrame,source.menuReading,now);
            if(FrameSubmissionDue(changed[0]||changed[1]||modeChanged||layoutChanged,lastSubmit,submitIntervalUs)) {
                const double sampleTime=stereo?std::min(eyes[0].metadata.sensorTime,eyes[1].metadata.sensorTime):0;
                lastSubmit=FrameMetrics::Counter();
                if(!submitFrame(stereo||opaque,sampleTime)){exitCode=6;break;}
                source.PanelSubmitted(renderer,stereo,GetTickCount());
                submittedThisIteration=true;
                InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
            }
        } else {
            // Hold the last committed layer through short capture stalls.
            if(hadScene&&eyes[0].uploaded&&eyes[1].uploaded) {
                // A normal half-pair interval is not a renderer transition.
                // Keep the committed layer and avoid a log write plus forced
                // re-upload when its matching eye arrives (as in Blood Money).
                if(!pendingStereoPair)renderer.SetRenderMode("scene_hold");
                if(FrameSubmissionDue(false,lastSubmit,submitIntervalUs)) {
                    lastSubmit=FrameMetrics::Counter();
                    if(!submitFrame(true,0)){exitCode=6;break;}
                    source.PanelSubmitted(renderer,true,now);
                    submittedThisIteration=true;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            } else if(renderer.chains[0]&&(std::strcmp(renderer.renderMode,"scope")==0||std::strcmp(renderer.renderMode,"scope_hold")==0)) {
                renderer.SetRenderMode("scope_hold");renderer.wristVisible=false;
                if(FrameSubmissionDue(false,lastSubmit,submitIntervalUs)){
                    lastSubmit=FrameMetrics::Counter();
                    if(!submitFrame(true,0)){exitCode=6;break;}
                    source.PanelSubmitted(renderer,false,now);submittedThisIteration=true;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            } else if(renderer.chains[0]&&(std::strcmp(renderer.renderMode,"panel")==0||std::strcmp(renderer.renderMode,"stale")==0)) {
                renderer.SetRenderMode("stale");
                if(FrameSubmissionDue(false,lastSubmit,51000)) {
                    lastSubmit=FrameMetrics::Counter();
                    if(!submitFrame(false,0)){exitCode=6;break;}
                    submittedThisIteration=true;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            } else renderer.SetRenderMode("waiting");
            if(GetTickCount()-lastWaitingMessage>5000){Log("Waiting for game frames. Keep the game window rendering.");lastWaitingMessage=GetTickCount();}
        }
        if(source.ui&&(!renderer.wristVisible||!source.uiInputActive))source.PanelSubmitted(renderer,false,now);
        const unsigned recordingKind=std::strcmp(renderer.renderMode,"scene")==0||std::strcmp(renderer.renderMode,"scene_hold")==0?
            VRIPC::kSceneFrame:std::strcmp(renderer.renderMode,"scope")==0||std::strcmp(renderer.renderMode,"scope_hold")==0?
            VRIPC::kScopeFrame:std::strcmp(renderer.renderMode,"panel")==0||std::strcmp(renderer.renderMode,"stale")==0?VRIPC::kUiFrame:0;
        recording.Tick(renderer.module,renderer.session,renderer.device,renderer.context,GetTickCount(),recordingKind,
            renderer.submitted,submittedThisIteration);
        if(GetTickCount()-lastStatus>1000){WriteStatus(renderer,&source,status,eyes,renderer.submitted?"submitting":"waiting_for_frames");lastStatus=GetTickCount();}
#ifdef CONTRACTS_OPENXR_HOST
        // Waiting for the first IPC image must still complete OpenXR's frame
        // loop. This is what lets the runtime become READY before the game
        // receives its first calibrated eye configuration.
        const auto idleBegin=timing.StartStage();
        const bool idleOkay=ContractsOpenXR::FinishIdle();
        timing.FinishStage(HostFrameDiagnostics::Stage::IdleSubmit,idleBegin);
        if(!idleOkay){renderer.ApiError(ContractsOpenXR::state.error,"OpenXR idle frame");exitCode=6;break;}
        if(!ContractsOpenXR::state.running)Sleep(5);
#else
        if(!changed[0]&&!changed[1]&&!submittedThisIteration){
            const auto period=std::strcmp(renderer.renderMode,"stale")==0?51000:submitIntervalUs;
            timerResolution.WaitForCapture(recordingKind?lastSubmit:0,period);
        }
#endif
    }
    if(renderer.error)InterlockedExchange(&source.shared->hostError,renderer.error);
    InterlockedExchange(&source.shared->hostReady,0);
    WriteStatus(renderer,&source,status,eyes,exitCode?"stopped_error":"stopped");
    Log("VR compositor host stopped.");return exitCode;
}

int RunDiagnostic(bool pattern,unsigned seconds) {
    Renderer renderer;
    CapturedEye none[2]{};
    if(!renderer.Connect()){WriteStatus(renderer,nullptr,{},none,"runtime_error");return 3;}
    ovrSessionStatus status{};
    if(!renderer.Status(status)){WriteStatus(renderer,nullptr,{},none,"runtime_error");return 4;}
    if(!pattern){
        char message[180];std::snprintf(message,sizeof(message),"Native rendering check: HMD present=%d, mounted=%d; D3D11 device ready.",status.HmdPresent,status.HmdMounted);Log(message);
        WriteStatus(renderer,nullptr,status,none,"check_passed");return 0;
    }
    renderer.SetRenderMode("panel");
    constexpr unsigned width=1024,height=1024;
    if(!renderer.EnsureChains(width,height)){WriteStatus(renderer,nullptr,status,none,"swapchain_error");return 5;}
    std::vector<unsigned char> pixels(width*height*4);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
        unsigned char* color=pixels.data()+(y*width+x)*4;
        const bool line=(x%128)<4||(y%128)<4;
        color[0]=line?90:12;color[1]=line?90:12;color[2]=line?90:12;color[3]=255;
    }
    Log("Submitting a native mono grid diagnostic to the headset.");
    const DWORD start=GetTickCount();
    int exitCode=0;
    while(GetTickCount()-start<seconds*1000){
        if(!renderer.Status(status)||status.ShouldQuit||status.DisplayLost){exitCode=4;break;}
#ifdef CONTRACTS_OPENXR_HOST
        if(!ContractsOpenXR::state.running||!ContractsOpenXR::Configured()){
            if(!ContractsOpenXR::FinishIdle()){renderer.ApiError(ContractsOpenXR::state.error,"OpenXR diagnostic startup");exitCode=4;break;}
            Sleep(5);continue;
        }
#endif
        if(!renderer.Upload(0,pixels.data(),width*4)){exitCode=5;break;}
        if(!renderer.SubmitQuad(0)){exitCode=6;break;}
        Sleep(10);
    }
#ifdef CONTRACTS_OPENXR_HOST
    if(!exitCode&&!renderer.submitted){renderer.Error(-92011,"The OpenXR diagnostic did not become visible before its time limit. Enter the headset PC VR environment and retry.");exitCode=4;}
#endif
    WriteStatus(renderer,nullptr,status,none,exitCode?"diagnostic_error":"diagnostic_finished");
    char message[160];std::snprintf(message,sizeof(message),"Native diagnostic finished: %llu frames submitted; result %d.",renderer.submitted,renderer.lastSubmit);Log(message);return exitCode;
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    DWORD pid=0;bool check=false,pattern=false;unsigned seconds=0;
#ifdef CONTRACTS_OPENXR_HOST
    std::wstring probeStatus;
#endif
    for(int i=1;i<argc;++i){
        if(std::wcscmp(argv[i],L"--pid")==0&&i+1<argc)pid=std::wcstoul(argv[++i],nullptr,10);
        else if(std::wcscmp(argv[i],L"--seconds")==0&&i+1<argc)seconds=std::min(30u,static_cast<unsigned>(std::wcstoul(argv[++i],nullptr,10)));
        else if(std::wcscmp(argv[i],L"--check")==0)check=true;
#ifdef CONTRACTS_OPENXR_HOST
        else if(std::wcscmp(argv[i],L"--probe-status")==0&&i+1<argc)probeStatus=argv[++i];
#endif
        else if(std::wcscmp(argv[i],L"--test-pattern")==0)pattern=true;
        else {std::fprintf(stderr,"Usage: ContractsVRHost --pid GAME_PID [--seconds N] | --check | --test-pattern [--seconds N]\n");return 1;}
    }
    if(!pid&&!check&&!pattern){std::fprintf(stderr,"Enable VR output with F9 in the game, or use --check / --test-pattern.\n");return 1;}
    wchar_t path[MAX_PATH];GetModuleFileNameW(nullptr,path,MAX_PATH);
    outputDirectory=path;const auto slash=outputDirectory.find_last_of(L"\\/");
    outputDirectory=slash==std::wstring::npos?L"":outputDirectory.substr(0,slash+1);
    logFile=_wfopen((outputDirectory+L"ContractsVRHost.log").c_str(),L"ab");
#ifdef CONTRACTS_OPENXR_HOST
    Log("Contracts OpenXR compositor host (x64).");ContractsOpenXR::SetLog(&Log);
    const int result=check?ContractsOpenXR::Probe(probeStatus):pattern?RunDiagnostic(true,seconds?seconds:5):RunCapture(pid,seconds);
#else
    Log("Contracts Meta compositor host 0.3 (x64).");
    const int result=(check||pattern)?RunDiagnostic(pattern,seconds?seconds:5):RunCapture(pid,seconds);
#endif
    if(logFile){std::fclose(logFile);logFile=nullptr;}return result;
}

#include "game/render/gpu_buffer_profile.hpp"
// Hitman Contracts: native first-person stereo camera and D3D8 transport.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "launcher/contracts_startup_diagnostics.hpp"
#include "MinHook.h"
#include "game/render/d3d8_capture.hpp"
#include "game/render/native_d3d8_stereo.hpp"
#include "game/render/native_weather.hpp"
#include "game/hud/native_sprite_cache.hpp"
#include "game/camera/native_camera.hpp"
#include "native_profile.hpp"
#include "game/hud/native_aim_ui.hpp"
#include "game/hud/native_ui.hpp"
#include "native_vr_settings.hpp"
#include "game/character/native_hands.hpp"
#include "game/character/native_hands_mesh.hpp"
#include "game/character/native_rig.hpp"
#include "game/character/native_head_skin.hpp"
#include "game/character/native_foreground_depth.hpp"
#include "game/weapons/native_aim_pose.hpp"
#include "game/weapons/native_damage_reaction.hpp"
#include "game/interaction/native_visibility.hpp"
#include "game/weapons/native_weapon.hpp"
#include "game/interaction/native_interactions.hpp"
#include "game/weapons/native_scope.hpp"
#include "game/weapons/native_two_hand.hpp"
#include "game/hud/native_billboards.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include "game/weapons/native_reload.hpp"
#include "game/weapons/native_reload_audio.hpp"
#include "game/weapons/native_melee.hpp"
#include "vr_bridge.hpp"
#include "game/render/opengl_capture.hpp"
#include "shared/frame_trace.hpp"
#include "game/interaction/native_action_journal.hpp"
#include "game/render/contracts_on12_capture.hpp"
#include "game/render/contracts_dxvk_capture.hpp"
#include "game/render/contracts_wgc_capture.hpp"
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

namespace {
wchar_t folder[MAX_PATH]{};
FILE* logFile=nullptr;
FILE* shotLogFile=nullptr;
FILE* performanceLogFile=nullptr;
FILE* frameTraceLogFile=nullptr;
FILE* interactionLogFile=nullptr;
FILE* actionLogFile=nullptr;
DWORD interactionLogStart=0;
bool performanceLogEnabled=true;
constexpr unsigned kBasePerfCount=11,kPerfCount=kBasePerfCount+NativePerf::StageCount;
double recentPerfMs[kPerfCount]{},recentPerfTotalMs[kPerfCount]{};
std::uint64_t recentPerfSamples[kPerfCount]{};
bool shotLogEnabled=true;
std::atomic<bool> shotLogReady{false};
std::atomic<std::uint64_t> shotLogRecords{0};
std::atomic<bool> running{false};
bool autoStart=true,captureWithoutHost=false,stereo=true;
bool openGL=false;
bool d3d8StereoPair=false,automaticStereoPair=false;
bool d3d8PairReadback=true;
D3D8Capture::PairTransfer d3d8PairTransfer=D3D8Capture::PairTransfer::Automatic;
thread_local VRIPC::EyeMetadata capturedPair[2]{};
bool on12GPU=false;
bool dxvkGPU=false,wgcRequested=false;
bool showAimRays=false;
std::atomic<bool> showCrosshairs{false};
std::atomic<float> crosshairDistanceMetres{5.f};
bool nativeTorsoUpright=false;
bool foregroundDepth=true;
bool nativeBillboards=true;
bool suppressNativeWeaponAim=true;
bool suppressDamageReaction=true;
const ContractsProfile::Profile* executableProfile=nullptr;
unsigned keyholeEdgePercent=10;
float aimRayLengthMetres=5.f;
unsigned panelWidthMm=3600,panelDistanceMm=2000;
std::atomic<std::uint64_t> sceneFrames{0},panelFrames{0},incompleteFrames{0},actionFrames{0},actionPanelFrames{0};
std::atomic<std::uint64_t> sceneEyeFrames[2]{};
std::atomic<LONG> inputContext{VRIPC::kInputMenu};
NativeCamera::Settings cameraSettings;
NativeHands::Settings handsSettings;
NativeWeapon::Settings weaponSettings;
NativeVisibility::Settings visibilitySettings;
NativeUI::Settings uiSettings;
NativeInteractions::Settings interactionSettings;
NativeScope::Settings scopeSettings;
NativeTwoHand::Settings twoHandSettings;
NativePerf::Metric uiTime;
void Log(const char* text) {
    if(logFile){std::fprintf(logFile,"[%lu] %s\n",GetTickCount(),text);std::fflush(logFile);}
}
void LoadHUDSettings() {
    const auto path=std::wstring(folder)+L"mod.ini";
    showCrosshairs=GetPrivateProfileIntW(L"HUD",L"Crosshairs",0,path.c_str())!=0;
    crosshairDistanceMetres=std::clamp(GetPrivateProfileIntW(L"HUD",L"CrosshairDistanceMm",5000,path.c_str()),250u,20000u)/1000.f;
    NativeAimUI::SetCrosshairs(showCrosshairs.load(),crosshairDistanceMetres.load(),cameraSettings.unitsPerMetre);
    NativeWeapon::SetAimMarkersEnabled(showAimRays||showCrosshairs.load());
}
void LoadSettings() {
    GPUBufferProfile::Configure(folder,"Hitman Contracts",GetPrivateProfileIntW(L"Diagnostics",L"BufferProfiling",0,(std::wstring(folder)+L"vr.ini").c_str())!=0);
    const auto path=std::wstring(folder)+L"vr.ini";
    auto integer=[&](const wchar_t* key,int fallback){return GetPrivateProfileIntW(L"VR",key,fallback,path.c_str());};
    autoStart=integer(L"AutoStart",1)!=0;
    D3D8Capture::SetDisableVSync(integer(L"DisableVSync",1)!=0);
    D3D8Capture::SetDirectReadbackPolicy(static_cast<int>(integer(L"DirectBackbufferReadback",0)));
    foregroundDepth=integer(L"ForegroundDepthRepair",1)!=0;
    OpenGLCapture::SetDisableVSync(integer(L"DisableVSync",1)!=0);
    OpenGLCapture::SetGPUEnabled(integer(L"GPUTransport",0)!=0);
    on12GPU=integer(L"On12GPUTransport",1)!=0&&GetProcAddress(GetModuleHandleW(L"d3d8.dll"),"ContractsOn12RendererVersion")!=nullptr;
    D3D8GPU::Configure(on12GPU);
    dxvkGPU=DxvkGPU::Configure(!on12GPU&&integer(L"DXVKGPUTransport",1)!=0);
    OpenGLCapture::SetGPUReady(&VRBridge::Ready);
    VRBridge::SetDirectUploadEnabled(integer(L"DirectFrameUpload",1)!=0);
    captureWithoutHost=integer(L"CaptureWithoutHost",0)!=0;
    stereo=integer(L"StereoMode",2)!=0;
    wgcRequested=ContractsWgc::Requested(path.c_str());
    const auto stereoPairPolicy=integer(L"D3D8SameFrameStereo",-1);
    automaticStereoPair=stereoPairPolicy==UINT(-1);
    const bool preferPair=automaticStereoPair?on12GPU||dxvkGPU:stereoPairPolicy!=0;
    d3d8StereoPair=wgcRequested||preferPair;
    d3d8PairReadback=integer(L"D3D8PairReadback",1)!=0;
    d3d8PairTransfer=static_cast<D3D8Capture::PairTransfer>(std::min(integer(L"D3D8PairTransfer",3),3u));
    suppressDamageReaction=integer(L"SuppressDamageReaction",1)!=0;
    cameraSettings.enabled=stereo;
    cameraSettings.autoFirstPerson=integer(L"AutoFirstPerson",1)!=0;
    cameraSettings.levelHorizon=integer(L"LevelHorizon",1)!=0;
    cameraSettings.unitsPerMetre=std::clamp(integer(L"WorldUnitsPerMetre",100),1u,1000u);
    cameraSettings.nearMetres=std::clamp(integer(L"NearPlaneMm",50),10u,1000u)/1000.f;
    cameraSettings.maxLeanMetres=std::clamp(integer(L"HeadPositionMm",350),0u,500u)/1000.f;
    cameraSettings.headBoneAnchor=integer(L"HeadBoneAnchor",1)!=0;
    cameraSettings.runningBobSmoothingMs=static_cast<float>(std::clamp(integer(L"RunningBobSmoothingMs",160),0u,300u));
    cameraSettings.runningBobMaximumMetres=std::clamp(integer(L"RunningBobMaximumMm",75),0u,120u)/1000.f;
    cameraSettings.bodyYawFollow=integer(L"BodyYawFollow",1)!=0;
    cameraSettings.manualTurnDeadzone=std::clamp(GetPrivateProfileIntW(L"Controls",L"DeadzonePercent",35,path.c_str()),5u,70u)/100.f;
    cameraSettings.actionView=integer(L"ActionView",1)!=0;
    cameraSettings.dialogView=integer(L"DialogView",1)!=0;
    cameraSettings.actionBackMetres=std::clamp(integer(L"ActionBackMm",650),0u,800u)/1000.f;
    cameraSettings.actionUpMetres=std::clamp(integer(L"ActionUpMm",120),0u,300u)/1000.f;
    visibilitySettings.hidePlayerMainView=integer(L"HidePlayerMainView",1)!=0;
    visibilitySettings.showPlayerMainView=integer(L"NativePlayerBody",1)!=0;
    nativeTorsoUpright=integer(L"NativeTorsoUpright",0)!=0;
    nativeBillboards=integer(L"NativeBillboards",1)!=0;
    keyholeEdgePercent=std::clamp(integer(L"KeyholeEdgeMaskPercent",10),0u,20u);
    cameraSettings.eyeForwardMetres=std::clamp(static_cast<int>(integer(L"EyeForwardMm",0)),-250,250)/1000.f;
    cameraSettings.eyeHeightMetres=std::clamp(static_cast<int>(integer(L"EyeHeightMm",0)),-250,250)/1000.f;
    cameraSettings.renderFovScale=std::clamp(integer(L"RenderFovPercent",118),100u,150u)/100.f;
    cameraSettings.cullingFovScale=std::clamp(integer(L"CullingFovPercent",110),100u,150u)/100.f;
    handsSettings.enabled=GetPrivateProfileIntW(L"Hands",L"Enabled",1,path.c_str())!=0;
    handsSettings.nativeArmIK=GetPrivateProfileIntW(L"Hands",L"NativeArmIK",1,path.c_str())!=0;
    handsSettings.worldContact=GetPrivateProfileIntW(L"Hands",L"WorldContact",1,path.c_str())!=0;
    suppressNativeWeaponAim=GetPrivateProfileIntW(L"Hands",L"SuppressNativeWeaponAim",1,path.c_str())!=0;
    handsSettings.unitsPerMetre=cameraSettings.unitsPerMetre;
    weaponSettings.enabled=GetPrivateProfileIntW(L"Weapon",L"Enabled",1,path.c_str())!=0;
    weaponSettings.directFire=GetPrivateProfileIntW(L"Weapon",L"DirectFire",1,path.c_str())!=0;
    weaponSettings.unitsPerMetre=cameraSettings.unitsPerMetre;
    weaponSettings.aimRangeMetres=std::clamp(GetPrivateProfileIntW(L"Weapon",L"AimRangeMetres",100,path.c_str()),1u,1000u);
    weaponSettings.maximumMuzzleDistanceMetres=std::clamp(GetPrivateProfileIntW(L"Weapon",L"MaximumMuzzleDistanceMm",1500,path.c_str()),100u,2000u)/1000.f;
    showAimRays=GetPrivateProfileIntW(L"Weapon",L"AimRays",0,path.c_str())!=0;
    aimRayLengthMetres=std::clamp(GetPrivateProfileIntW(L"Weapon",L"AimRayLengthMm",5000,path.c_str()),100u,20000u)/1000.f;
    uiSettings.enabled=GetPrivateProfileIntW(L"UI",L"Enabled",1,path.c_str())!=0;
    uiSettings.wristHUD=GetPrivateProfileIntW(L"UI",L"WristHUD",1,path.c_str())!=0;
    uiSettings.hideScreenVitals=GetPrivateProfileIntW(L"UI",L"HideScreenVitals",1,path.c_str())!=0;
    uiSettings.actionsAtHand=GetPrivateProfileIntW(L"UI",L"ActionsAtHand",1,path.c_str())!=0;
    uiSettings.ammoAtWeapon=GetPrivateProfileIntW(L"UI",L"AmmoAtWeapon",1,path.c_str())!=0;
    uiSettings.hideScreenWeapon=GetPrivateProfileIntW(L"UI",L"HideScreenWeapon",1,path.c_str())!=0;
    scopeSettings.enabled=GetPrivateProfileIntW(L"Scope",L"Enabled",1,path.c_str())!=0;
    scopeSettings.autoNearHead=GetPrivateProfileIntW(L"Scope",L"AutoNearHead",1,path.c_str())!=0;
    scopeSettings.enterMetres=std::clamp(GetPrivateProfileIntW(L"Scope",L"EnterDistanceMm",320,path.c_str()),150u,500u)/1000.f;
    scopeSettings.exitMetres=std::clamp(GetPrivateProfileIntW(L"Scope",L"ExitDistanceMm",450,path.c_str()),350u,750u)/1000.f;
    scopeSettings.exitMetres=std::max(scopeSettings.exitMetres,scopeSettings.enterMetres+.05f);
    scopeSettings.unitsPerMetre=cameraSettings.unitsPerMetre;
    scopeSettings.aimRangeMetres=weaponSettings.aimRangeMetres;
    twoHandSettings.enabled=GetPrivateProfileIntW(L"TwoHand",L"Enabled",1,path.c_str())!=0;
    twoHandSettings.unitsPerMetre=cameraSettings.unitsPerMetre;
    twoHandSettings.foregripMetres=std::clamp(GetPrivateProfileIntW(L"TwoHand",L"ForegripDistanceMm",300,path.c_str()),150u,500u)/1000.f;
    twoHandSettings.captureMetres=std::clamp(GetPrivateProfileIntW(L"TwoHand",L"CaptureRadiusMm",200,path.c_str()),70u,300u)/1000.f;
    interactionSettings.enabled=GetPrivateProfileIntW(L"Interactions",L"Enabled",1,path.c_str())!=0;
    interactionSettings.handContacts=handsSettings.worldContact;
    interactionSettings.bodyDragging=GetPrivateProfileIntW(L"Interactions",L"BodyDragging",1,path.c_str())!=0;
    interactionSettings.throws=GetPrivateProfileIntW(L"Interactions",L"Throws",1,path.c_str())!=0;
    interactionSettings.throwHits=GetPrivateProfileIntW(L"Interactions",L"ThrowHits",1,path.c_str())!=0;
    interactionSettings.toggleWeaponGrip=GetPrivateProfileIntW(L"Interactions",L"ToggleWeaponGrip",0,path.c_str())!=0;
    interactionSettings.history=GetPrivateProfileIntW(L"Diagnostics",L"InteractionHistory",1,path.c_str())!=0;
    interactionSettings.unitsPerMetre=cameraSettings.unitsPerMetre;
    interactionSettings.grabRadiusMetres=std::clamp(GetPrivateProfileIntW(L"Interactions",L"GrabRadiusMm",220,path.c_str()),50u,500u)/1000.f;
    interactionSettings.bodyGrabRadiusMetres=std::clamp(GetPrivateProfileIntW(L"Interactions",L"BodyGrabRadiusMm",300,path.c_str()),100u,600u)/1000.f;
    shotLogEnabled=GetPrivateProfileIntW(L"Diagnostics",L"ShotLog",1,path.c_str())!=0;
    performanceLogEnabled=GetPrivateProfileIntW(L"Diagnostics",L"PerformanceLog",1,path.c_str())!=0;
    FrameTrace::enabled=GetPrivateProfileIntW(L"Diagnostics",L"FrameTrace",0,path.c_str())!=0;
    panelWidthMm=std::clamp(integer(L"PanelWidthMm",3600),1500u,6000u);
    panelDistanceMm=std::clamp(integer(L"PanelDistanceMm",2000),750u,4000u);
    LoadHUDSettings();
}
void CpuScenePublished(unsigned mask){
    D3D8GPU::CpuPublished(mask);DxvkGPU::CpuPublished(mask);
}
void CpuPanelPublished(unsigned){CpuScenePublished(3);}
bool OnFrame(const std::uint8_t* pixels,bool opaque,std::uint32_t width,std::uint32_t height,
             std::uint32_t stride,std::uint64_t frameId,std::uint32_t tick,void*) {
    const auto publish=[&](unsigned eye,const VRIPC::EyeMetadata& metadata,bool forceOpaque,unsigned edgeRows=0){
        const auto boundary=metadata.poseValid==VRIPC::kSceneFrame?&CpuScenePublished:&CpuPanelPublished;
        return VRBridge::Publish(eye,metadata,pixels,stride,forceOpaque,edgeRows,boundary);
    };
    {NativePerf::Measure uiMeasure(uiTime);NativeUI::Tick(width,height);}
    const auto frame=NativeCamera::CurrentFrame();const auto native=NativeCamera::Snapshot();
    const auto nativeContext=NativeCamera::InputContext();
    const bool cinematic=stereo&&NativeCamera::CinematicActive();
    const bool menu=cinematic||nativeContext!=VRIPC::kInputGame;
    const bool nativeAction=stereo&&!menu&&NativeCamera::ActionViewActive();
    const bool opticPanel=stereo&&!menu&&NativeCamera::PanelActive();
    const bool gameplay=!menu&&((native.gameplayTick&&GetTickCount()-native.gameplayTick<250)||nativeAction||opticPanel);
    inputContext=cinematic?VRIPC::kInputMenu:gameplay?VRIPC::kInputGame:
        (nativeContext==VRIPC::kInputInventory||nativeContext==VRIPC::kInputMap)?nativeContext:VRIPC::kInputMenu;
    VRBridge::SetInputContext(inputContext.load());
    if(!VRBridge::Ready())return false;
    if(stereo&&gameplay&&!NativeCamera::AllowsTransitionFrame(frame)){
        NativeCamera::ReportActionPresentation(frame,"retained previous stereo");
        ++incompleteFrames;return false;
    }
    VRIPC::EyeMetadata metadata{};
    metadata.width=width;metadata.height=height;metadata.stride=width*4;metadata.tick=NativeD3D8Stereo::CaptureTick(tick);
    if(cinematic){
        // Preserve the authored movie/cut camera, including its own masks.
        // A cinematic is a screen in VR, not a retained tracked FPS scene.
        metadata.frameId=frameId;metadata.poseValid=VRIPC::kUiFrame;
        if(!publish(0,metadata,opaque))return false;
        ++panelFrames;return true;
    }
    if(opticPanel){
        metadata.frameId=frameId;metadata.poseValid=VRIPC::kScopeFrame;
        const unsigned edgeRows=NativeScope::PanelActive()?0:height*keyholeEdgePercent/100;
        if(!publish(0,metadata,true,edgeRows))return false;
        ++panelFrames;++actionPanelFrames;return true;
    }
    if(stereo&&!menu&&frame.cameraApplied&&frame.projectionApplied&&frame.tracking.valid) {
        metadata.frameId=frame.pair*2+frame.eye;
        std::memcpy(metadata.headOrientation,frame.tracking.orientation,sizeof(metadata.headOrientation));
        std::memcpy(metadata.headPosition,frame.tracking.position,sizeof(metadata.headPosition));
        std::memcpy(metadata.fov,frame.fov,sizeof(metadata.fov));metadata.poseValid=VRIPC::kSceneFrame;
        if(!publish(frame.eye,metadata,opaque))return false;
        NativeCamera::Published();++sceneFrames;++sceneEyeFrames[frame.eye];
        NativeCamera::ReportActionPresentation(frame,"cpu stereo");
        if(frame.actionView)++actionFrames;
        return true;
    }
    // Scripted actions may render through a separate native camera path. Keep
    // publishing its completed image when explicitly recognized; an ordinary
    // incomplete stereo frame must never replace a valid tracked scene.
    const bool actionPanel=nativeAction;
    if(stereo&&gameplay&&(!actionPanel||NativeCamera::WorldActionOwnsBody())){++incompleteFrames;return false;}
    metadata.frameId=frameId;metadata.poseValid=VRIPC::kUiFrame;
    // The host displays the newest mono image from one slot. Invalidate
    // both old scene eyes on the first successful panel publication.
    if(!publish(0,metadata,opaque))return false;
    ++panelFrames;if(actionPanel){++actionPanelFrames;NativeCamera::ReportActionPresentation(frame,"native action panel");}return true;
}
bool OnD3D8WgcFrame(IDirect3DDevice8* device){
    auto& cycle=NativeD3D8Stereo::cycle;
    const auto eye=NativeD3D8Stereo::ReadEye(device);
    const bool right=eye==1;
    const auto view=NativeCamera::CurrentFrame();
    const bool gameplay=stereo&&VRBridge::Ready()&&!NativeCamera::CinematicActive()&&
        NativeCamera::InputContext()==VRIPC::kInputGame&&!NativeCamera::PanelActive();
    if(gameplay)ContractsWgc::MarkGameplay();
    else ContractsWgc::Idle();
    if(eye<0||!gameplay||!view.cameraApplied||!view.projectionApplied||!view.tracking.valid||!NativeCamera::AllowsTransitionFrame(view)||
       view.eye!=static_cast<unsigned>(eye)||view.pair!=cycle.views.left.pair){
        return right&&cycle.leftGpu;
    }
    VRIPC::EyeMetadata meta{};
    meta.frameId=view.pair*2+view.eye;
    meta.tick=NativeD3D8Stereo::CaptureTick(GetTickCount());
    meta.poseValid=VRIPC::kSceneFrame;
    std::memcpy(meta.headOrientation,view.tracking.orientation,sizeof(meta.headOrientation));
    std::memcpy(meta.headPosition,view.tracking.position,sizeof(meta.headPosition));
    std::memcpy(meta.fov,view.fov,sizeof(meta.fov));
    const bool queued=ContractsWgc::Capture(device,view.eye,meta);
    // Keep the CPU pair intact while the receiver starts and after it stalls.
    if(!right)cycle.leftGpu=queued&&ContractsWgc::Streaming();
    if(!cycle.leftGpu)return false;
    if(queued){
        if(!right){NativePerf::Measure measure(uiTime);NativeUI::Tick();}
        inputContext=VRIPC::kInputGame;
        VRBridge::SetInputContext(VRIPC::kInputGame);
        NativeCamera::Published();
        NativeCamera::ReportActionPresentation(view,"wgc stereo");
        ++sceneFrames;++sceneEyeFrames[view.eye];
        if(view.actionView)++actionFrames;
    }
    return true;
}
bool OnD3D8GPUFrame(IDirect3DDevice8* device,void*) {
    if(wgcRequested&&D3D8Capture::IsSystemD3D8())return OnD3D8WgcFrame(device);
    auto& cycle=NativeD3D8Stereo::cycle;
    const bool right=cycle.pass==NativeD3D8Stereo::Pass::Right&&cycle.device==device;
    // A stereo pair has one transport. A busy or lost GPU right eye cannot
    // complete a previously published GPU left eye with a CPU image.
    if(right&&!cycle.leftGpu)return false;
    if(!(on12GPU||dxvkGPU)||!stereo||!VRBridge::Ready()||NativeCamera::CinematicActive()||
       NativeCamera::InputContext()!=VRIPC::kInputGame||NativeCamera::PanelActive())return right;
    const auto frame=NativeCamera::CurrentFrame();
    if(!frame.cameraApplied||!frame.projectionApplied||!frame.tracking.valid||!NativeCamera::AllowsTransitionFrame(frame))return right;
    VRIPC::EyeMetadata metadata{};
    metadata.frameId=frame.pair*2+frame.eye;metadata.tick=NativeD3D8Stereo::CaptureTick(GetTickCount());metadata.poseValid=VRIPC::kSceneFrame;
    std::memcpy(metadata.headOrientation,frame.tracking.orientation,sizeof(metadata.headOrientation));
    std::memcpy(metadata.headPosition,frame.tracking.position,sizeof(metadata.headPosition));
    std::memcpy(metadata.fov,frame.fov,sizeof(metadata.fov));
    auto* source=reinterpret_cast<IUnknown*>(device);
    const auto result=on12GPU?D3D8GPU::Try(source,frame.eye,metadata):DxvkGPU::Try(source,frame.eye,metadata);
    if(result==D3D8GPU::Result::Fallback)return right;
    if(!right){NativePerf::Measure measure(uiTime);NativeUI::Tick();}
    inputContext=VRIPC::kInputGame;VRBridge::SetInputContext(VRIPC::kInputGame);
    if(result==D3D8GPU::Result::Published){
        if(cycle.pass==NativeD3D8Stereo::Pass::Left&&cycle.device==device)cycle.leftGpu=true;
        NativeCamera::Published();++sceneFrames;++sceneEyeFrames[frame.eye];if(frame.actionView)++actionFrames;
        NativeCamera::ReportActionPresentation(frame,on12GPU?"on12 stereo":"dxvk stereo");
    }
    return true;
}
bool OnD3D8LeftQueued(std::uint32_t tick){
    const auto view=NativeCamera::CurrentFrame();
    if(!view.cameraApplied||!view.projectionApplied||view.eye!=0||
       view.pair!=NativeD3D8Stereo::cycle.views.left.pair||!VRBridge::Ready()||!NativeCamera::AllowsTransitionFrame(view))return false;
    NativeD3D8Stereo::CaptureTick(tick);
    {NativePerf::Measure measure(uiTime);NativeUI::Tick();}
    inputContext=VRIPC::kInputGame;VRBridge::SetInputContext(VRIPC::kInputGame);
    NativeCamera::Published();
    return true;
}
bool OnD3D8RightQueued(unsigned width,unsigned height,bool deferred){
    const auto rightView=NativeCamera::CurrentFrame();
    const auto& leftView=NativeD3D8Stereo::cycle.views.left;
    if(!rightView.cameraApplied||!rightView.projectionApplied||rightView.eye!=1||rightView.pair!=leftView.pair||
       !NativeCamera::AllowsTransitionFrame(rightView))return false;
    const auto tick=NativeD3D8Stereo::CaptureTick(GetTickCount());
    const auto metadata=[&](const NativeCamera::Frame& view){
        VRIPC::EyeMetadata meta{};
        meta.frameId=view.pair*2+view.eye;meta.tick=tick;meta.width=width;meta.height=height;meta.stride=width*4;
        meta.poseValid=VRIPC::kSceneFrame;
        std::memcpy(meta.headOrientation,view.tracking.orientation,sizeof(meta.headOrientation));
        std::memcpy(meta.headPosition,view.tracking.position,sizeof(meta.headPosition));
        std::memcpy(meta.fov,view.fov,sizeof(meta.fov));
        return meta;
    };
    capturedPair[0]=metadata(leftView);
    capturedPair[1]=metadata(rightView);
    NativeCamera::ReportActionPresentation(rightView,"paired stereo capture");
    if(deferred)NativeCamera::Published();
    return true;
}
bool OnD3D8PairPixels(const std::uint8_t* left,const std::uint8_t* right,unsigned stride,bool deferred){
    if((deferred&&GetTickCount()-capturedPair[0].tick>100)||
       !VRBridge::PublishPair(capturedPair,left,right,stride,&CpuScenePublished))return false;
    if(!deferred)NativeCamera::Published();
    sceneFrames+=2;++sceneEyeFrames[0];++sceneEyeFrames[1];return true;
}
void Boundary(void*) {DxvkGPU::Poll();NativeForegroundDepth::Boundary();NativeCamera::Boundary();}
void ResetGpuCapture(){D3D8GPU::Reset();DxvkGPU::Reset();ContractsWgc::Reset();}
bool PrepareOpenGL(OpenGLCapture::View& view) {
    if(!VRBridge::Ready())return false;
    const auto frame=NativeCamera::CurrentFrame();
    const bool cinematic=NativeCamera::CinematicActive();
    const auto context=NativeCamera::InputContext();
    inputContext=cinematic?VRIPC::kInputMenu:context;
    const bool optic=NativeCamera::PanelActive();
    view.scene=stereo&&!cinematic&&context==VRIPC::kInputGame&&!optic;
    if(view.scene&&!NativeCamera::AllowsTransitionFrame(frame)){
        NativeCamera::ReportActionPresentation(frame,"retained previous opengl stereo");return false;
    }
    if(view.scene&&(!frame.cameraApplied||!frame.tracking.valid)){
        if(NativeCamera::WorldActionOwnsBody())return false;
        if(NativeCamera::ActionViewActive())view.scene=false;
        else {
            // Loading/video can draw pixels while the old gameplay OSD is
            // still active. Only a real raster update may authorize this
            // fallback; an ordinary lost tracked scene must stay suspended.
            view.scene=false;view.rasterOnly=true;inputContext=VRIPC::kInputSuspended;
        }
    }
    VRBridge::SetInputContext(inputContext.load());
    const DWORD sourceTick=GetTickCount();
    view.unitsPerMetre=cameraSettings.unitsPerMetre;
    view.nearUnits=std::max(1.f,cameraSettings.nearMetres*cameraSettings.unitsPerMetre);
    for(unsigned eye=0;eye<2;++eye) {
        auto& metadata=view.eyes[eye];metadata.tick=sourceTick;
        metadata.poseValid=view.scene?VRIPC::kSceneFrame:optic?VRIPC::kScopeFrame:VRIPC::kUiFrame;
        if(!view.scene)continue;
        if(!VRBridge::EyeConfig(eye,view.offsets[eye],metadata.fov))return false;
        for(float& side:metadata.fov)side*=cameraSettings.renderFovScale;
        metadata.frameId=frame.pair*2+eye;
        std::memcpy(metadata.headOrientation,frame.tracking.orientation,sizeof(metadata.headOrientation));
        std::memcpy(metadata.headPosition,frame.tracking.position,sizeof(metadata.headPosition));
    }
    return true;
}
bool PublishOpenGL(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels) {
    if(pixels&&!VRBridge::Publish(eye,metadata,pixels,metadata.stride,true))return false;
    if(metadata.poseValid==VRIPC::kSceneFrame){
        ++sceneFrames;++sceneEyeFrames[eye];
        if(!eye)NativeCamera::ReportActionPresentation(NativeCamera::CurrentFrame(),"opengl stereo");
    }
    else if(eye==0){
        NativeUI::Tick(metadata.width,metadata.height);
        ++panelFrames;
    }
    return true;
}
void OpenGLBoundary() {
    {NativePerf::Measure measure(uiTime);NativeUI::Tick();}
    NativeCamera::Boundary();
}
void BeforeCapture(IDirect3DDevice8* device,void*) {
    const auto frame=NativeCamera::CurrentFrame();
    if(handsSettings.enabled&&!frame.actionView&&frame.cameraApplied&&frame.projectionApplied&&!NativeCamera::MenuActive()&&!NativeCamera::CinematicActive()&&VRBridge::Ready())
        NativeHandsMesh::Draw(device,frame.eyePose,frame.projection,cameraSettings.unitsPerMetre,showAimRays&&weaponSettings.enabled,aimRayLengthMetres,
            !visibilitySettings.showPlayerMainView,showCrosshairs.load()&&weaponSettings.enabled,crosshairDistanceMetres.load(),NativeForegroundDepth::SceneDepth());
}
void WriteJsonName(FILE* file,const char (&name)[64]) {
    std::fputc('"',file);
    for(unsigned i=0;i<sizeof(name)&&name[i];++i) {
        const auto value=static_cast<unsigned char>(name[i]);
        if(value=='"'||value=='\\'){std::fputc('\\',file);std::fputc(value,file);}
        else if(value<32||value>=127)std::fprintf(file,"\\u%04x",static_cast<unsigned>(value));
        else std::fputc(value,file);
    }
    std::fputc('"',file);
}
void WriteShotHit(FILE* file,const NativeWeapon::ShotHit& hit) {
    std::fprintf(file,"{\"reference\":\"0x%08lx\",\"entity\":\"0x%08lx\",\"position\":[%.4f,%.4f,%.4f],\"distanceUnits\":%.4f,\"name\":",
        static_cast<unsigned long>(hit.reference),static_cast<unsigned long>(hit.entity),
        hit.position.x,hit.position.y,hit.position.z,hit.distanceUnits);
    WriteJsonName(file,hit.name);std::fputc('}',file);
}
void WriteShotTrace(FILE* file,const NativeWeapon::Stats& weapon) {
    const auto& shot=weapon.latestShot;
    std::fprintf(file,",\"shotTraceInstalled\":%s,\"tracedProjectiles\":%llu,\"traceImpacts\":%llu,\"traceRejected\":%llu,\"traceEventsDropped\":%llu,"
        "\"latestShot\":{\"serial\":%llu,\"tick\":%u,\"hand\":%d,\"projectile\":\"0x%08lx\",\"projectiles\":%u,\"hitCount\":%u,"
        "\"nativeCaptured\":%s,\"penetrated\":%s,\"nativePrecision\":%.6f,\"muzzleErrorUnits\":%.6f,\"directionErrorDegrees\":%.6f,\"targetErrorUnits\":%.6f,"
        "\"expectedMuzzle\":[%.4f,%.4f,%.4f],\"expectedDirection\":[%.6f,%.6f,%.6f],"
        "\"nativeMuzzle\":[%.4f,%.4f,%.4f],\"nativeDirection\":[%.6f,%.6f,%.6f],\"nativeTarget\":[%.4f,%.4f,%.4f],\"weaponName\":",
        weapon.shotTraceInstalled?"true":"false",static_cast<unsigned long long>(weapon.tracedProjectiles),
        static_cast<unsigned long long>(weapon.traceImpacts),static_cast<unsigned long long>(weapon.traceRejected),static_cast<unsigned long long>(weapon.traceEventsDropped),
        static_cast<unsigned long long>(shot.serial),shot.tick,shot.hand,static_cast<unsigned long>(shot.projectile),shot.projectiles,shot.hitCount,
        shot.nativeCaptured?"true":"false",shot.penetrated?"true":"false",shot.nativePrecision,
        shot.muzzleErrorUnits,shot.directionErrorDegrees,shot.targetErrorUnits,
        shot.expectedMuzzle.x,shot.expectedMuzzle.y,shot.expectedMuzzle.z,shot.expectedDirection.x,shot.expectedDirection.y,shot.expectedDirection.z,
        shot.nativeMuzzle.x,shot.nativeMuzzle.y,shot.nativeMuzzle.z,shot.nativeDirection.x,shot.nativeDirection.y,shot.nativeDirection.z,
        shot.nativeTarget.x,shot.nativeTarget.y,shot.nativeTarget.z);
    WriteJsonName(file,shot.weaponName);std::fputs(",\"firstHit\":",file);
    WriteShotHit(file,shot.firstHit);std::fputs(",\"lastHit\":",file);WriteShotHit(file,shot.lastHit);std::fputc('}',file);
}
void DrainShotLog() {
    NativeWeapon::TraceEvent event;unsigned drained=0;
    auto status=NativeWeapon::Snapshot();
    while(drained<512&&NativeWeapon::PopTraceEvent(event)) {
        ++drained;if(!shotLogFile)continue;
        const char* kind=event.kind==NativeWeapon::TraceEvent::Kind::Shot?"shot":
            event.kind==NativeWeapon::TraceEvent::Kind::Projectile?"projectile":"impact";
        SYSTEMTIME utc{};GetSystemTime(&utc);
        std::fprintf(shotLogFile,"{\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\",\"pid\":%lu,\"event\":\"%s\",\"eventTick\":%u",
            utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,
            GetCurrentProcessId(),kind,event.tick);
        status.latestShot=event.shot;WriteShotTrace(shotLogFile,status);std::fputs("}\n",shotLogFile);++shotLogRecords;
    }
    if(drained&&shotLogFile){
        const bool okay=std::fflush(shotLogFile)==0&&!std::ferror(shotLogFile);
        shotLogReady=okay;if(!okay){std::fclose(shotLogFile);shotLogFile=nullptr;Log("Shot journal write failed.");}
    }
}
void DrainFrameTrace(){
    if(!frameTraceLogFile)return;
    FrameTrace::Frame frame;while(FrameTrace::Read(frame))
        std::fprintf(frameTraceLogFile,"{\"tick\":%u,\"frameUs\":%llu,\"gameUs\":%llu,\"gameCpuUs\":%llu,\"captureUs\":%llu,\"readbackUs\":%llu,\"callbackUs\":%llu,\"presentUs\":%llu,\"beforeCaptureUs\":%llu,\"boundaryUs\":%llu}\n",
            frame.tick,static_cast<unsigned long long>(frame.intervalUs),static_cast<unsigned long long>(frame.gameUs),static_cast<unsigned long long>(frame.gameCpuUs),
            static_cast<unsigned long long>(frame.captureUs),static_cast<unsigned long long>(frame.readbackUs),static_cast<unsigned long long>(frame.callbackUs),
            static_cast<unsigned long long>(frame.presentUs),static_cast<unsigned long long>(frame.beforeCaptureUs),static_cast<unsigned long long>(frame.boundaryUs));
    static DWORD flushed=0;if(GetTickCount()-flushed>500){std::fflush(frameTraceLogFile);flushed=GetTickCount();}
}
bool OpenInteractionLog(bool continued=false){
    const auto path=std::wstring(folder)+L"ContractsVR-interactions.jsonl";
    const auto previous=std::wstring(folder)+L"ContractsVR-interactions.previous.jsonl";
    WIN32_FILE_ATTRIBUTE_DATA old{};
    if(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&old)&&(old.nFileSizeLow||old.nFileSizeHigh)&&
       !MoveFileExW(path.c_str(),previous.c_str(),MOVEFILE_REPLACE_EXISTING))return false;
    interactionLogFile=_wfopen(path.c_str(),L"wb");
    if(!interactionLogFile)return false;
    if(!continued)interactionLogStart=GetTickCount();
    SYSTEMTIME utc{};GetSystemTime(&utc);
    std::fprintf(interactionLogFile,"{\"event\":\"%s\",\"schema\":1,\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\","
        "\"pid\":%lu,\"startTick\":%lu}\n",continued?"continued":"session",utc.wYear,utc.wMonth,utc.wDay,
        utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,GetCurrentProcessId(),interactionLogStart);
    if(std::fflush(interactionLogFile)==0)return true;
    std::fclose(interactionLogFile);interactionLogFile=nullptr;return false;
}
void DrainInteractionLog(){
    if(!interactionLogFile)return;
    NativeInteractionHistory::Event event;
    unsigned drained=0;
    for(;drained<256&&NativeInteractions::PopHistoryEvent(event);++drained){
        auto* file=interactionLogFile;
        const auto& s=event.state;
        const char* hand=event.hand==0?"left":event.hand==1?"right":"";
        std::fprintf(file,"{\"event\":\"%s\",\"detail\":\"%s\",\"seq\":%u,\"ms\":%lu,\"scene\":%u,\"hand\":\"%s\","
            "\"item\":\"%08x\",\"subject\":\"%08x\",\"observer\":\"%08x\",\"code\":%d,\"result\":%d,\"label\":",
            event.name,event.detail,event.sequence,event.tick-interactionLogStart,s.scene,hand,event.item,event.subject,event.observer,
            event.code,event.result);
        WriteJsonName(file,event.label);
        std::fputs(",\"outfit\":",file);WriteJsonName(file,event.outfit);
        std::fprintf(file,",\"player\":\"%08x\",\"hands\":[\"%08x\",\"%08x\"],\"managed\":[\"%08x\",\"%08x\"],"
            "\"holsters\":[\"%08x\",\"%08x\"],\"active\":%u,\"grip\":%u,\"handSlotsValid\":%u,"
            "\"wheel\":%s,\"wheelCount\":%u,\"selected\":\"%08x\",\"alarmPercent\":%d,"
            "\"suspect\":\"%08x\",\"reportingGuard\":\"%08x\"}\n",
            s.player,s.hands[0],s.hands[1],s.managed[0],s.managed[1],s.holsters[0],s.holsters[1],s.activeMask,
            s.gripMask,s.validMask,s.wheel?"true":"false",s.wheelCount,s.selected,s.alarmPercent,s.suspect,s.reporter);
    }
    if(!drained)return;
    static std::uint64_t loggedDropped=0;
    const auto dropped=NativeInteractions::HistoryDropped();
    if(dropped!=loggedDropped){
        std::fprintf(interactionLogFile,"{\"event\":\"history.overflow\",\"lost\":%llu}\n",
            static_cast<unsigned long long>(dropped-loggedDropped));
        loggedDropped=dropped;
    }
    const bool okay=std::fflush(interactionLogFile)==0&&!std::ferror(interactionLogFile);
    if(okay&&std::ftell(interactionLogFile)<8*1024*1024)return;
    std::fclose(interactionLogFile);interactionLogFile=nullptr;
    if(!okay||!OpenInteractionLog(true))Log("Interaction history stopped because the log could not be written.");
}
bool OpenActionLog() {
    const auto path=std::wstring(folder)+L"ContractsVR-actions.jsonl";
    const auto previous=std::wstring(folder)+L"ContractsVR-actions.previous.jsonl";
    if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES&&
       !MoveFileExW(path.c_str(),previous.c_str(),MOVEFILE_REPLACE_EXISTING))return false;
    actionLogFile=_wfopen(path.c_str(),L"wb");
    if(!actionLogFile)return false;
    std::fprintf(actionLogFile,"{\"phase\":\"session\",\"schema\":1,\"pid\":%lu,\"tick\":%lu}\n",GetCurrentProcessId(),GetTickCount());
    if(std::fflush(actionLogFile)==0)return true;
    std::fclose(actionLogFile);actionLogFile=nullptr;return false;
}
void DrainActionLog(){
    if(!actionLogFile)return;
    NativeActionJournal::Event event;
    unsigned drained=0;
    const auto vector=[](FILE* file,NativeCameraMath::Vec3 v){
        if(NativeCameraMath::Finite(v))std::fprintf(file,"[%.2f,%.2f,%.2f]",v.x,v.y,v.z);
        else std::fputs("null",file);
    };
    for(;drained<256&&NativeActionJournal::Pop(event);++drained){
        auto* file=actionLogFile;
        std::fprintf(file,"{\"tick\":%lu,\"phase\":\"%s\",\"detail\":\"%s\",\"kind\":%u,"
            "\"player\":\"%08x\",\"object\":\"%08x\",\"job\":\"%08x\",\"jobType\":\"%08x\",\"jobTable\":\"%08x\",\"clip\":\"%08x\","
            "\"mode\":%u,\"force\":%u,\"lease\":%u,\"animation\":%u,\"script\":%u,\"movement\":\"%08x\","
            "\"source\":\"%08x\",\"sourceTable\":\"%08x\",\"render\":\"%08x\",\"pair\":%llu,\"eye\":%u,\"flags\":%u,\"caption\":",
            event.tick,event.phase,event.detail,event.action,event.player,event.object,event.job,event.jobType,event.jobTable,event.clip,
            event.mode,event.force,event.lease,event.animation,event.script,event.movement,event.source,event.sourceTable,event.render,
            static_cast<unsigned long long>(event.pair),event.eye,event.flags);
        const bool arm=std::strcmp(event.phase,"lever.arm")==0;
        WriteJsonName(file,event.caption);std::fputs(arm?",\"handle\":":",\"engineEye\":",file);vector(file,event.native);
        std::fputs(arm?",\"wristBefore\":":",\"boneEyes\":",file);vector(file,event.eyes);
        std::fputs(arm?",\"wristAfter\":":",\"vrEye\":",file);vector(file,event.tracked);std::fputs("}\n",file);
    }
    if(!drained)return;
    static std::uint64_t previousDropped=0;
    const auto dropped=NativeActionJournal::Dropped();
    if(dropped!=previousDropped){
        std::fprintf(actionLogFile,"{\"phase\":\"overflow\",\"lost\":%llu}\n",static_cast<unsigned long long>(dropped-previousDropped));
        previousDropped=dropped;
    }
    const bool okay=std::fflush(actionLogFile)==0&&!std::ferror(actionLogFile);
    if(okay&&std::ftell(actionLogFile)<8*1024*1024)return;
    std::fclose(actionLogFile);actionLogFile=nullptr;
    if(!okay||!OpenActionLog()){NativeActionJournal::enabled=false;Log("Action journal could not be written.");}
}
void WritePerf(FILE* file,const char* name,const NativePerf::Sample& value,unsigned index){
    static NativePerf::Sample previous[kPerfCount]{};
    const auto before=previous[index];previous[index]=value;
    const auto count=value.count>=before.count?value.count-before.count:0;
    const auto elapsed=value.totalUs>=before.totalUs?value.totalUs-before.totalUs:0;
    recentPerfMs[index]=count?double(elapsed)/(1000.*count):0.;
    recentPerfTotalMs[index]=elapsed/1000.;recentPerfSamples[index]=count;
    std::fprintf(file,"\"%s\":{\"samples\":%llu,\"recentAverageMs\":%.4f,\"lastMs\":%.4f,\"maximumMs\":%.4f,\"recentOver16Ms\":%llu",name,
        static_cast<unsigned long long>(value.count),count?double(elapsed)/(1000.*count):0.,value.lastUs/1000.,value.maximumUs/1000.,
        static_cast<unsigned long long>(value.slow>=before.slow?value.slow-before.slow:0));
    if(index>=kBasePerfCount)std::fprintf(file,",\"recentMsPerGameFrame\":%.4f,\"recentCallsPerGameFrame\":%.2f",
        recentPerfSamples[0]?recentPerfTotalMs[index]/recentPerfSamples[0]:0.,
        recentPerfSamples[0]?double(count)/recentPerfSamples[0]:0.);
    std::fputc('}',file);
}
void WriteStatus(bool captureInstalled) {
    GPUBufferProfile::Tick();
    const auto bridge=VRBridge::Snapshot();auto capture=D3D8Capture::Snapshot();
    const auto gl=OpenGLCapture::Snapshot();
    if(openGL){capture.installed=gl.installed;capture.enabled=gl.enabled;capture.presents=gl.presents;
        capture.captured=gl.pairs*2+gl.panels;capture.failures=gl.failures;capture.width=gl.width;capture.height=gl.height;
        capture.captureTime=gl.captureTime;capture.readbackTime=gl.readbackTime;capture.callbackTime=gl.callbackTime;
        capture.presentTime=gl.presentTime;capture.frameInterval=gl.frameInterval;capture.gameTime=gl.gameTime;}
    // Count images the game really produced. Repeated compositor submissions
    // and timewarp do not increase either eye's fresh-image cadence.
    static DWORD cadenceTick=0;
    static std::uint64_t cadenceCounts[4]{};
    const DWORD cadenceNow=GetTickCount(),cadenceElapsed=cadenceNow-cadenceTick;
    const std::uint64_t counts[]={capture.presents,sceneEyeFrames[0].load(),sceneEyeFrames[1].load(),panelFrames.load()};
    double cadence[4]{};
    for(unsigned i=0;i<4;++i){
        if(cadenceTick&&cadenceElapsed&&counts[i]>=cadenceCounts[i])cadence[i]=1000.*(counts[i]-cadenceCounts[i])/cadenceElapsed;
        cadenceCounts[i]=counts[i];
    }
    cadenceTick=cadenceNow;
    const auto native=NativeCamera::Snapshot();const auto frame=NativeCamera::CurrentFrame();
    const auto hands=NativeHands::Snapshot();
    const auto handMesh=NativeHandsMesh::Snapshot();
    const auto visibility=NativeVisibility::Snapshot();
    const auto rig=NativeRig::Snapshot();
    const auto headSkin=NativeHeadSkin::Snapshot();
    const auto aimPose=NativeAimPose::Snapshot();
    const auto damageReaction=NativeDamageReaction::Snapshot();
    const auto weapon=NativeWeapon::Snapshot();
    const auto aimUI=NativeAimUI::Snapshot();
    const auto interactions=NativeInteractions::Snapshot();
    const auto scope=NativeScope::Snapshot();const auto support=NativeTwoHand::Snapshot();
    const auto billboards=NativeBillboards::Snapshot();
    const auto reticleTrace=NativeReticleTrace::Status();
    const auto reload=NativeReload::Status();
    const auto melee=NativeMelee::Snapshot();
    const auto ui=NativeUI::Snapshot();
    const auto path=std::wstring(folder)+L"ContractsVR-status.json",temporary=path+L".tmp";
    FILE* file=_wfopen(temporary.c_str(),L"w");if(!file)return;
    DWORD focused=0;GetWindowThreadProcessId(GetForegroundWindow(),&focused);
    const char* phase=!captureInstalled?"capture_failed":stereo&&!native.installed?"native_camera_failed":
        bridge.ready?"submitting":bridge.running?"host_starting":"waiting_for_f9";
    std::fprintf(file,
        "{\"version\":\"steam-r13\",\"phase\":\"%s\",\"pid\":%lu,\"updatedTick\":%lu,\"gameFocused\":%s,"
        "\"hookInstalled\":%s,\"nativeCameraInstalled\":%s,\"stereoMode\":%u,\"captureEnabled\":%s,"
        "\"vrRequested\":%s,\"hostRunning\":%s,\"vrReady\":%s,\"vrError\":%ld,\"framesSubmitted\":%ld,"
        "\"nativeCameraCalls\":%llu,\"nativeCameraApplied\":%llu,\"nativeProjectionApplied\":%llu,\"clipUpdates\":%llu,"
        "\"firstPersonRequests\":%llu,\"nativeRejected\":%llu,\"playerMode\":%u,"
        "\"cameraSource\":\"0x%08lx\",\"sourceVtable\":\"0x%08lx\",\"renderCamera\":\"0x%08lx\",\"player\":\"0x%08lx\","
        "\"currentEye\":%u,\"cameraAppliedThisFrame\":%s,\"projectionAppliedThisFrame\":%s,"
        "\"sceneFrames\":%llu,\"panelFrames\":%llu,\"incompleteGameplayFrames\":%llu,"
        "\"actionFrames\":%llu,\"actionPanelFrames\":%llu,\"actionView\":%s,\"nativeActionOffsets\":%llu,"
        "\"nativeKeyholeVerified\":%s,\"nativeKeyholeFrames\":%llu,"
        "\"presents\":%llu,\"captured\":%llu,\"callbackDrops\":%llu,\"captureFailures\":%llu,"
        "\"sourceWidth\":%u,\"sourceHeight\":%u,\"sourceFormat\":%d,\"lastCaptureResult\":%d,\"installResult\":%d,"
        "\"autoFirstPerson\":%s,\"headAnchors\":%llu,\"renderFovScale\":%.2f,"
        "\"handsEnabled\":%s,\"handsInstalled\":%s,\"handsConnected\":%s,\"handsFresh\":[%s,%s],"
        "\"handsOwned\":[%s,%s],\"handsApplied\":[%llu,%llu],\"handsReleased\":%llu,\"handsInterrupted\":%llu,\"handsRejected\":%llu,"
        "\"handMeshFrames\":%llu,\"handMeshHands\":%llu,\"handMeshFailures\":%llu,\"handMeshNoDepth\":%llu,\"handMeshNativeFingers\":%llu,\"handMeshFallbacks\":%llu,"
        "\"selfHideInstalled\":%s,\"selfVisibilityCalls\":%llu,\"selfHiddenPrimitives\":%llu,\"nativePlayerBody\":%s,\"selfShownPrimitives\":%llu,"
        "\"headSkinInstalled\":%s,\"headSkinCalls\":%llu,\"headSkinApplied\":%llu,\"headSkinMatrices\":%llu,\"headSkinRejected\":%llu,\"headSkinPassthrough\":%llu,"
        "\"nativeTorsoUpright\":%s,\"torsoUprightFrames\":%llu,\"torsoUprightAngle\":%.3f,"
        "\"rigInstalled\":%s,\"rigCalls\":%llu,\"rigPlayerCalls\":%llu,\"rigApplied\":[%llu,%llu],\"rigRejected\":%llu,"
        "\"rigClamped\":[%llu,%llu],\"rigTargetErrorUnits\":[%.3f,%.3f],\"rigBones\":\"0x%08lx\",\"rigFingerFrames\":[%llu,%llu],\"rigRestArmFrames\":[%llu,%llu],"
        "\"weaponInstalled\":%s,\"weaponActive\":%s,\"weaponTargets\":%llu,\"weaponShots\":%llu,\"weaponStarts\":%llu,"
        "\"weaponRejected\":%llu,\"weaponPassthrough\":%llu,\"weapon\":\"0x%08lx\",\"weaponMuzzle\":[%.3f,%.3f,%.3f],"
        "\"weaponDirection\":[%.5f,%.5f,%.5f],\"weaponHand\":%d,\"weaponHandTargets\":[%llu,%llu],\"weaponHandShots\":[%llu,%llu],"
        "\"weaponRejectedStarts\":%llu,\"weaponRejectedShots\":%llu,\"weaponGatedStarts\":%llu,\"weaponGatedShots\":%llu,"
        "\"weaponAmmoPreserved\":%llu,\"weaponAmmoPreserveFailed\":%llu,\"weaponLastRejectReason\":%u,\"weaponLastRejectRawAgeMs\":%d,\"weaponLastRejectRigAgeMs\":%d,"
        "\"aimRaysDrawn\":%llu,\"headLeanLimitMetres\":%.2f,\"headLeanMetres\":[%.4f,%.4f,%.4f],\"unclampedHeadLeanMetres\":%.4f,"
        "\"crosshairsEnabled\":%s,\"crosshairsDrawn\":%llu,\"crosshairDistanceMetres\":%.3f,"
        "\"nativeCrosshairHook\":%s,\"nativeCrosshairHidden\":%llu,"
        "\"eyeAnchors\":%llu,\"bodyYawFollow\":%s,\"bodyYawConsumed\":%.5f,\"bodyYawError\":%.5f,\"bodyYawCommand\":%.5f,"
        "\"weaponFireRootInstalled\":%s,\"weaponMatchedRoots\":[%llu,%llu],\"weaponRootCorrectionUnits\":[%.4f,%.4f],\"weaponRootRejected\":%llu,\"weaponRootPassthrough\":%llu,"
        "\"leftSocketInstalled\":%s,\"leftSocketRendered\":%llu,\"leftSocketRoots\":%llu,\"leftSocketRejected\":%llu,\"leftSocketShiftUnits\":%.4f,"
        "\"directFireInstalled\":%s,\"directFireUpdates\":%llu,\"directFireStarts\":[%llu,%llu],\"directFireStops\":[%llu,%llu],"
        "\"directFireArmed\":[%s,%s],\"directFireRunning\":[%s,%s],\"nativeFireStartsBlocked\":%llu,\"nativeFireStopsSuppressed\":%llu,"
        "\"worldUnitsPerMetre\":%.1f,\"inputContext\":%ld",
        phase,GetCurrentProcessId(),GetTickCount(),focused==GetCurrentProcessId()?"true":"false",
        captureInstalled?"true":"false",native.installed?"true":"false",stereo?2u:0u,capture.enabled?"true":"false",
        bridge.requested?"true":"false",bridge.running?"true":"false",bridge.ready?"true":"false",bridge.error,bridge.submitted,
        static_cast<unsigned long long>(native.calls),static_cast<unsigned long long>(native.applied),
        static_cast<unsigned long long>(native.projections),static_cast<unsigned long long>(native.clipUpdates),
        static_cast<unsigned long long>(native.firstPersonRequests),static_cast<unsigned long long>(native.rejected),native.playerMode,
        static_cast<unsigned long>(native.source),static_cast<unsigned long>(native.sourceVtable),
        static_cast<unsigned long>(native.renderCamera),static_cast<unsigned long>(native.player),
        frame.eye,frame.cameraApplied?"true":"false",frame.projectionApplied?"true":"false",
        static_cast<unsigned long long>(sceneFrames.load()),static_cast<unsigned long long>(panelFrames.load()),
        static_cast<unsigned long long>(incompleteFrames.load()),
        static_cast<unsigned long long>(actionFrames.load()),static_cast<unsigned long long>(actionPanelFrames.load()),
        NativeCamera::ActionViewActive()?"true":"false",static_cast<unsigned long long>(native.actionOffsets),
        native.keyholeVerified?"true":"false",static_cast<unsigned long long>(native.keyholeFrames),static_cast<unsigned long long>(capture.presents),
        static_cast<unsigned long long>(capture.captured),static_cast<unsigned long long>(capture.callbackDrops),
        static_cast<unsigned long long>(capture.failures),capture.width,capture.height,capture.formatCode,capture.lastCaptureResult,capture.installResult,
        cameraSettings.autoFirstPerson?"true":"false",static_cast<unsigned long long>(native.headAnchors),cameraSettings.renderFovScale,
        handsSettings.enabled?"true":"false",hands.installed?"true":"false",hands.connected?"true":"false",
        hands.fresh[0]?"true":"false",hands.fresh[1]?"true":"false",hands.owned[0]?"true":"false",hands.owned[1]?"true":"false",
        static_cast<unsigned long long>(hands.applied[0]),static_cast<unsigned long long>(hands.applied[1]),
        static_cast<unsigned long long>(hands.released),static_cast<unsigned long long>(hands.interrupted),static_cast<unsigned long long>(hands.rejected),
        static_cast<unsigned long long>(handMesh.frames),static_cast<unsigned long long>(handMesh.hands),
        static_cast<unsigned long long>(handMesh.failures),static_cast<unsigned long long>(handMesh.noDepth),
        static_cast<unsigned long long>(handMesh.nativeFingerHands),static_cast<unsigned long long>(handMesh.fallbackHands),
        visibility.installed?"true":"false",static_cast<unsigned long long>(visibility.calls),static_cast<unsigned long long>(visibility.hidden),
        visibilitySettings.showPlayerMainView?"true":"false",static_cast<unsigned long long>(visibility.shown),
        headSkin.installed?"true":"false",static_cast<unsigned long long>(headSkin.calls),static_cast<unsigned long long>(headSkin.applied),
        static_cast<unsigned long long>(headSkin.headMatrices),static_cast<unsigned long long>(headSkin.rejected),static_cast<unsigned long long>(headSkin.passthrough),
        nativeTorsoUpright?"true":"false",static_cast<unsigned long long>(headSkin.torsoFrames),headSkin.torsoAngle,
        rig.installed?"true":"false",static_cast<unsigned long long>(rig.calls),static_cast<unsigned long long>(rig.playerCalls),
        static_cast<unsigned long long>(rig.applied[0]),static_cast<unsigned long long>(rig.applied[1]),static_cast<unsigned long long>(rig.rejected),
        static_cast<unsigned long long>(rig.clamped[0]),static_cast<unsigned long long>(rig.clamped[1]),rig.targetError[0],rig.targetError[1],static_cast<unsigned long>(rig.bones),
        static_cast<unsigned long long>(rig.fingerFrames[0]),static_cast<unsigned long long>(rig.fingerFrames[1]),
        static_cast<unsigned long long>(rig.restFrames[0]),static_cast<unsigned long long>(rig.restFrames[1]),
        weapon.installed?"true":"false",weapon.active?"true":"false",static_cast<unsigned long long>(weapon.targets),
        static_cast<unsigned long long>(weapon.shots),static_cast<unsigned long long>(weapon.starts),static_cast<unsigned long long>(weapon.rejected),
        static_cast<unsigned long long>(weapon.passthrough),static_cast<unsigned long>(weapon.weapon),weapon.muzzle.x,weapon.muzzle.y,weapon.muzzle.z,
        weapon.direction.x,weapon.direction.y,weapon.direction.z,weapon.hand,
        static_cast<unsigned long long>(weapon.handTargets[0]),static_cast<unsigned long long>(weapon.handTargets[1]),
        static_cast<unsigned long long>(weapon.handShots[0]),static_cast<unsigned long long>(weapon.handShots[1]),
        static_cast<unsigned long long>(weapon.rejectedStarts),static_cast<unsigned long long>(weapon.rejectedShots),
        static_cast<unsigned long long>(weapon.gatedStarts),static_cast<unsigned long long>(weapon.gatedShots),
        static_cast<unsigned long long>(weapon.ammoPreserved),static_cast<unsigned long long>(weapon.ammoPreserveFailed),
        static_cast<unsigned>(weapon.rejection.reason),weapon.rejection.rawAgeMs,weapon.rejection.rigAgeMs,
        static_cast<unsigned long long>(handMesh.aimRays),cameraSettings.maxLeanMetres,
        native.headLeanMetres[0],native.headLeanMetres[1],native.headLeanMetres[2],native.unclampedHeadLeanMetres,
        showCrosshairs.load()?"true":"false",static_cast<unsigned long long>(aimUI.nativeSprites),crosshairDistanceMetres.load(),
        aimUI.installed?"true":"false",static_cast<unsigned long long>(aimUI.hidden),
        static_cast<unsigned long long>(native.eyeAnchors),cameraSettings.bodyYawFollow?"true":"false",
        native.bodyYawConsumed,native.bodyYawError,native.bodyYawCommand,
        weapon.fireRootInstalled?"true":"false",static_cast<unsigned long long>(weapon.matchedRoots[0]),static_cast<unsigned long long>(weapon.matchedRoots[1]),
        weapon.rootCorrectionUnits[0],weapon.rootCorrectionUnits[1],static_cast<unsigned long long>(weapon.rootRejected),static_cast<unsigned long long>(weapon.rootPassthrough),
        weapon.leftSocketInstalled?"true":"false",static_cast<unsigned long long>(weapon.leftSocketRendered),static_cast<unsigned long long>(weapon.leftSocketRoots),
        static_cast<unsigned long long>(weapon.leftSocketRejected),weapon.leftSocketShiftUnits,
        weapon.directFireInstalled?"true":"false",static_cast<unsigned long long>(weapon.directUpdates),
        static_cast<unsigned long long>(weapon.directStarts[0]),static_cast<unsigned long long>(weapon.directStarts[1]),
        static_cast<unsigned long long>(weapon.directStops[0]),static_cast<unsigned long long>(weapon.directStops[1]),
        weapon.directArmed[0]?"true":"false",weapon.directArmed[1]?"true":"false",
        weapon.directRunning[0]?"true":"false",weapon.directRunning[1]?"true":"false",
        static_cast<unsigned long long>(weapon.nativeStartsBlocked),static_cast<unsigned long long>(weapon.nativeStopsSuppressed),
        cameraSettings.unitsPerMetre,inputContext.load());
    WriteShotTrace(file,weapon);
    std::fputs(",\"performance\":{",file);
    WritePerf(file,"frameInterval",capture.frameInterval,0);std::fputc(',',file);
    WritePerf(file,"capture",capture.captureTime,1);std::fputc(',',file);
    WritePerf(file,"gpuReadback",capture.readbackTime,2);std::fputc(',',file);
    WritePerf(file,"publishAndUI",capture.callbackTime,3);std::fputc(',',file);
    WritePerf(file,"nativePresent",capture.presentTime,4);std::fputc(',',file);
    WritePerf(file,"nativeUI",uiTime.Snapshot(),5);std::fputc(',',file);
    WritePerf(file,"interactionScan",interactions.scanTime,6);std::fputc(',',file);
    WritePerf(file,"beforeCapture",capture.beforeCaptureTime,7);std::fputc(',',file);
    WritePerf(file,"frameBoundary",capture.boundaryTime,8);std::fputc(',',file);
    WritePerf(file,"gameBetweenPresents",capture.gameTime,9);
    std::fputc(',',file);WritePerf(file,"gameThreadCpu",capture.gameCpuTime,10);
    std::fprintf(file,",\"gameCpuReadFailures\":%llu,\"gameCpuInvalidIntervals\":%llu,\"deviceParametersKnown\":%s,\"deviceBehaviorFlags\":%u,\"deviceAdapterOrdinal\":%u,\"deviceType\":%u",
        static_cast<unsigned long long>(capture.gameCpuReadFailures),static_cast<unsigned long long>(capture.gameCpuInvalidIntervals),
        capture.deviceParametersKnown?"true":"false",capture.deviceBehaviorFlags,capture.deviceAdapterOrdinal,capture.deviceType);
    std::fputs(",\"modCpuInclusive\":{",file);
    for(unsigned i=0;i<NativePerf::StageCount;++i){
        if(i)std::fputc(',',file);const auto stage=static_cast<NativePerf::Stage>(i);
        WritePerf(file,NativePerf::StageName(stage),NativePerf::StageMetric(stage).Snapshot(),kBasePerfCount+i);
    }
    std::fputc('}',file);
    std::fprintf(file,",\"gamePresentFps\":%.2f,\"sceneEyeFps\":[%.2f,%.2f],\"panelFps\":%.2f,\"deviceTransformHook\":%s,\"deviceConstantHook\":%s}",
        cadence[0],cadence[1],cadence[2],cadence[3],capture.transformHook?"true":"false",capture.constantHook?"true":"false");
    std::fprintf(file,",\"nativeReloadInstalled\":%s,\"nativeReloadAttempts\":[%llu,%llu],\"nativeReloadConsumed\":[%llu,%llu],\"nativeReloadPendingMask\":%u",
        reload.installed?"true":"false",static_cast<unsigned long long>(reload.attempts[0]),static_cast<unsigned long long>(reload.attempts[1]),static_cast<unsigned long long>(reload.consumed[0]),static_cast<unsigned long long>(reload.consumed[1]),reload.pendingMask);
    std::fprintf(file,",\"nativeReloadFactoryInstalled\":%s,\"nativeReloadAnimatedFactory\":[%llu,%llu],\"nativeReloadFactoryRejected\":%llu",
        reload.factoryInstalled?"true":"false",static_cast<unsigned long long>(reload.animatedFactory[0]),
        static_cast<unsigned long long>(reload.animatedFactory[1]),static_cast<unsigned long long>(reload.factoryRejected));
    std::fprintf(file,",\"physicalReloadEnabled\":%s,\"physicalReloadEjected\":[%llu,%llu],\"physicalReloadSeated\":[%llu,%llu],"
        "\"physicalReloadRacked\":[%llu,%llu],\"physicalReloadRejected\":%llu,\"physicalReloadSounds\":%llu",reload.physicalEnabled?"true":"false",
        static_cast<unsigned long long>(reload.ejected[0]),static_cast<unsigned long long>(reload.ejected[1]),
        static_cast<unsigned long long>(reload.seated[0]),static_cast<unsigned long long>(reload.seated[1]),
        static_cast<unsigned long long>(reload.racked[0]),static_cast<unsigned long long>(reload.racked[1]),
        static_cast<unsigned long long>(reload.physicalRejected),static_cast<unsigned long long>(NativeReloadAudio::Played()));
    if(reload.physicalEnabled&&FrameTrace::enabled){
        const auto vector=[&](NativeCameraMath::Vec3 value){std::fprintf(file,"[%.4f,%.4f,%.4f]",value.x,value.y,value.z);};
        const auto pose=[&](const NativeCameraMath::CameraPose& value){
            std::fputc('[',file);vector(value.position);std::fputc(',',file);vector(value.basis.right);
            std::fputc(',',file);vector(value.basis.up);std::fputc(',',file);vector(value.basis.forward);std::fputc(']',file);
        };
        std::fputs(",\"physicalReloadHead\":",file);pose(reload.head);
        std::fputs(",\"physicalReloadControllers\":[",file);pose(reload.controller[0]);std::fputc(',',file);pose(reload.controller[1]);
        std::fputs("],\"physicalReloadContacts\":[",file);
        for(unsigned side=0;side<2;++side){
            if(side)std::fputc(',',file);
            const auto& contact=reload.contacts[side];
            std::fprintf(file,"{\"valid\":%s,\"phase\":%u,\"open\":%s,\"pocket\":",contact.valid?"true":"false",contact.phase,contact.coverOpen?"true":"false");
            vector(contact.pocket);std::fputs(",\"receiver\":",file);vector(contact.receiver);
            std::fputs(",\"action\":",file);vector(contact.action);std::fputs(",\"palm\":",file);vector(contact.palm);
            std::fputs(",\"actionForward\":",file);vector(contact.actionForward);
            std::fputs(",\"socketPose\":",file);pose(contact.socket);
            std::fputs(",\"sparePose\":",file);pose(contact.spare);
            std::fputs(",\"gripMount\":",file);pose(contact.gripMount);
            std::fputs(",\"reachablePalm\":",file);vector(contact.reachablePalm);
            std::fputc('}',file);
        }
        std::fputc(']',file);
    }
    std::fprintf(file,",\"nativeWeaponAimSuppressionEnabled\":%s,\"nativeWeaponAimPoseInstalled\":%s,\"nativeWeaponAimBodyRestored\":%llu,\"nativeWeaponAimPassthrough\":%llu,\"nativeWeaponAimRejected\":%llu,\"nativeWeaponAimRestoredBones\":%u,\"nativeWeaponAimClip\":\"0x%08lx\"",
        suppressNativeWeaponAim?"true":"false",aimPose.installed?"true":"false",static_cast<unsigned long long>(aimPose.suppressed),
        static_cast<unsigned long long>(aimPose.passthrough),static_cast<unsigned long long>(aimPose.rejected),aimPose.lastRestoredBones,
        static_cast<unsigned long>(aimPose.lastClip));
    std::fprintf(file,",\"nativeWeaponAimCandidates\":%llu,\"nativeWeaponAimLastGateReason\":%u,\"nativeWeaponAimGateCounts\":[%llu,%llu,%llu,%llu,%llu,%llu]",
        static_cast<unsigned long long>(aimPose.candidateCalls),aimPose.lastGateReason,
        static_cast<unsigned long long>(aimPose.gateCounts[0]),static_cast<unsigned long long>(aimPose.gateCounts[1]),
        static_cast<unsigned long long>(aimPose.gateCounts[2]),static_cast<unsigned long long>(aimPose.gateCounts[3]),
        static_cast<unsigned long long>(aimPose.gateCounts[4]),static_cast<unsigned long long>(aimPose.gateCounts[5]));
    std::fprintf(file,",\"nativeDamageReactionInstalled\":%s,\"nativeDamageReactionCalls\":%llu,\"nativeDamageReactionSuppressed\":%llu,\"nativeDamageReactionPassthrough\":%llu",
        damageReaction.installed?"true":"false",static_cast<unsigned long long>(damageReaction.calls),
        static_cast<unsigned long long>(damageReaction.suppressed),static_cast<unsigned long long>(damageReaction.passthrough));
    std::fprintf(file,",\"ownerlessShotsBlocked\":%llu,\"ownerlessStartsBlocked\":%llu",
        static_cast<unsigned long long>(weapon.ownerlessShotsBlocked),static_cast<unsigned long long>(weapon.ownerlessStartsBlocked));
    std::fprintf(file,",\"executableProfileId\":%u,\"executableProfile\":\"%s\",\"steamExecutable\":%s",
        executableProfile?static_cast<unsigned>(executableProfile->id):0,executableProfile?executableProfile->name:"unsupported",
        executableProfile&&executableProfile->steam?"true":"false");
    std::fprintf(file,",\"reticleTraceInstalled\":%s,\"reticleQueries\":%llu,\"reticleSurfaceHits\":%llu,\"reticleSurfaceMisses\":%llu,\"reticleQueryRejected\":%llu,\"reticleCollisionRestoreFailed\":%llu,\"reticleQueryLastUs\":%.2f,\"reticleQueryMaximumUs\":%.2f,\"reticleSurfaceValid\":[%s,%s],\"reticleSurfaceDistanceUnits\":[%.3f,%.3f]",
        reticleTrace.installed?"true":"false",static_cast<unsigned long long>(reticleTrace.queries),static_cast<unsigned long long>(reticleTrace.hits),static_cast<unsigned long long>(reticleTrace.misses),static_cast<unsigned long long>(reticleTrace.rejected),static_cast<unsigned long long>(reticleTrace.restoreFailed),reticleTrace.lastQueryMicros,reticleTrace.maxQueryMicros,reticleTrace.hit[0]?"true":"false",reticleTrace.hit[1]?"true":"false",reticleTrace.distanceUnits[0],reticleTrace.distanceUnits[1]);
    std::fprintf(file,",\"worldHandContact\":%s,\"worldHandContactFrames\":%llu,\"worldPalmContacts\":%llu,\"worldItemContacts\":%llu,\"worldHandCorrectionMm\":%.2f",
        handsSettings.worldContact?"true":"false",static_cast<unsigned long long>(hands.contactFrames),
        static_cast<unsigned long long>(hands.palmContacts),static_cast<unsigned long long>(hands.itemContacts),hands.contactMm);
    std::fprintf(file,",\"billboardsInstalled\":%s,\"billboardsEnabled\":%s,\"billboardCalls\":%llu,\"billboardApplied\":%llu,\"billboardRejected\":%llu,\"billboardPassthrough\":%llu,\"billboardOwner\":\"0x%08lx\"",
        billboards.installed?"true":"false",billboards.enabled?"true":"false",static_cast<unsigned long long>(billboards.calls),static_cast<unsigned long long>(billboards.applied),static_cast<unsigned long long>(billboards.rejected),static_cast<unsigned long long>(billboards.passthrough),static_cast<unsigned long>(billboards.lastOwner));
    std::fprintf(file,",\"scopeInstalled\":%s,\"scopeActive\":%s,\"scopeSupported\":%s,\"scopeEntered\":%llu,\"scopeExited\":%llu,\"scopeRejected\":%llu,\"scopeDistanceMetres\":%.3f,\"scopeAngleDegrees\":%.3f,"
        "\"scopePanelRequests\":%llu,\"dialogFrames\":%llu,\"twoHandInstalled\":%s,\"twoHandActive\":%s,\"twoHandEligible\":%s,\"twoHandCaptures\":%llu,\"twoHandReleases\":%llu,\"twoHandDistanceMetres\":%.3f,"
        "\"headSkinOwnerSkips\":%llu,\"headSkinShadowPasses\":%llu,\"headSkinRenderStateFailed\":%llu,\"headSkinMetadataBuilds\":%llu,\"headSkinMetadataHits\":%llu,\"headSkinColorWriteMask\":%u,"
        "\"reticleOriginalBatchesCleared\":%llu,\"reticleSkipDuplicate\":%llu,\"reticleSkipWrongSpace\":%llu,\"reticleAimPairs\":%llu,"
        "\"ammoReady\":%s,\"ammoValid\":[%s,%s],\"magazine\":[%d,%d],\"reserve\":[%d,%d],\"ammoSamples\":%llu,\"hiddenWeaponBatches\":%llu,\"hiddenWeaponDraws\":%llu",
        scope.installed?"true":"false",scope.active?"true":"false",scope.supported?"true":"false",static_cast<unsigned long long>(scope.entered),static_cast<unsigned long long>(scope.exited),static_cast<unsigned long long>(scope.rejected),scope.distanceMetres,scope.angleDegrees,
        static_cast<unsigned long long>(native.scopePanelRequests),static_cast<unsigned long long>(native.dialogFrames),support.installed?"true":"false",support.active?"true":"false",support.eligible?"true":"false",static_cast<unsigned long long>(support.captures),static_cast<unsigned long long>(support.releases),support.distanceMetres,
        static_cast<unsigned long long>(headSkin.ownerSkips),static_cast<unsigned long long>(headSkin.shadowPasses),static_cast<unsigned long long>(headSkin.renderStateFailed),static_cast<unsigned long long>(headSkin.metadataBuilds),static_cast<unsigned long long>(headSkin.metadataHits),headSkin.colorWriteMask,
        static_cast<unsigned long long>(aimUI.originalBatchesCleared),static_cast<unsigned long long>(aimUI.skipDuplicate),static_cast<unsigned long long>(aimUI.skipWrongSpace),static_cast<unsigned long long>(aimUI.aimPairs),
        ui.ammoReady?"true":"false",ui.ammoValid[0]?"true":"false",ui.ammoValid[1]?"true":"false",ui.magazine[0],ui.magazine[1],ui.reserve[0],ui.reserve[1],static_cast<unsigned long long>(ui.ammoSamples),static_cast<unsigned long long>(ui.hiddenWeaponBatches),static_cast<unsigned long long>(ui.hiddenWeaponDraws));
    std::fprintf(file,",\"nativeReticleProjectionFromFov\":%llu,\"nativeReticleSkipNoFrame\":%llu,\"nativeReticleSkipNotOwned\":%llu,\"nativeReticleSkipNoAim\":%llu,\"nativeReticleSkipOffscreen\":%llu,\"nativeReticleFrameFlags\":%u",
        static_cast<unsigned long long>(aimUI.projectionFromFov),static_cast<unsigned long long>(aimUI.skipNoFrame),static_cast<unsigned long long>(aimUI.skipNotOwned),
        static_cast<unsigned long long>(aimUI.skipNoAim),static_cast<unsigned long long>(aimUI.skipOffscreen),aimUI.renderFrameFlags);
    std::fprintf(file,",\"keyholePanelRequests\":%llu,\"stableHeightFrames\":%llu,\"heightStanceVerified\":%s,\"animatedEyeHeight\":%.3f,\"stableEyeHeight\":%.3f,"
        "\"stereoBodyCorrections\":%llu,\"nativeReticlesInstalled\":%s,\"nativeReticleRenderCalls\":%llu,\"nativeReticleRejected\":%llu,\"nativeReticleAtlasMode\":%d,"
        "\"nativeReticleProjected\":[[%.5f,%.5f],[%.5f,%.5f]],"
        "\"interactionsEnabled\":%s,\"interactionsInstalled\":%s,\"interactionsActive\":%s,\"interactionUpdates\":%llu,"
        "\"interactionScans\":%llu,\"interactionCandidates\":%llu,\"interactionPickups\":[%llu,%llu],\"interactionEquips\":[%llu,%llu],\"interactionDrops\":[%llu,%llu],"
        "\"interactionTransfers\":%llu,\"interactionBodyStarts\":%llu,\"interactionBodyStops\":%llu,\"interactionThrows\":%llu,\"interactionRejected\":%llu,\"interactionRollbacks\":%llu,"
        "\"interactionThrowBodyHits\":%llu,\"interactionThrowHeadHits\":%llu,\"interactionImpactSounds\":%llu,"
        "\"interactionStockHits\":%llu,\"interactionFistHits\":%llu,\"interactionSwingSweeps\":%llu,\"replacedPickupActions\":%llu,"
        "\"interactionHeld\":[%u,%u],\"interactionCandidate\":[%u,%u],\"interactionDragged\":%u,\"interactionFailure\":%u,\"interactionArmed\":[%s,%s],\"interactionGrip\":[%s,%s]",
        static_cast<unsigned long long>(native.keyholePanelRequests),static_cast<unsigned long long>(native.stableHeightFrames),native.heightStanceVerified?"true":"false",native.animatedEyeHeight,native.stableEyeHeight,
        static_cast<unsigned long long>(headSkin.stereoCorrections),aimUI.reticlesInstalled?"true":"false",static_cast<unsigned long long>(aimUI.renderCalls),static_cast<unsigned long long>(aimUI.renderRejected),aimUI.atlasMode,
        aimUI.projected[0][0],aimUI.projected[0][1],aimUI.projected[1][0],aimUI.projected[1][1],
        interactions.enabled?"true":"false",interactions.installed?"true":"false",interactions.active?"true":"false",static_cast<unsigned long long>(interactions.updates),
        static_cast<unsigned long long>(interactions.candidateScans),static_cast<unsigned long long>(interactions.candidates),
        static_cast<unsigned long long>(interactions.pickups[0]),static_cast<unsigned long long>(interactions.pickups[1]),static_cast<unsigned long long>(interactions.equips[0]),static_cast<unsigned long long>(interactions.equips[1]),
        static_cast<unsigned long long>(interactions.drops[0]),static_cast<unsigned long long>(interactions.drops[1]),static_cast<unsigned long long>(interactions.transfers),
        static_cast<unsigned long long>(interactions.bodyStarts),static_cast<unsigned long long>(interactions.bodyStops),static_cast<unsigned long long>(interactions.throws),static_cast<unsigned long long>(interactions.rejected),static_cast<unsigned long long>(interactions.rollbacks),
        static_cast<unsigned long long>(interactions.throwBodyHits),static_cast<unsigned long long>(interactions.throwHeadHits),static_cast<unsigned long long>(interactions.impactSounds),
        static_cast<unsigned long long>(interactions.stockHits),static_cast<unsigned long long>(interactions.fistHits),
        static_cast<unsigned long long>(interactions.swingSweeps),static_cast<unsigned long long>(interactions.replacedPickupActions),
        interactions.held[0],interactions.held[1],interactions.candidate[0],interactions.candidate[1],interactions.dragged,interactions.lastFailure,
        interactions.armed[0]?"true":"false",interactions.armed[1]?"true":"false",interactions.gripHeld[0]?"true":"false",interactions.gripHeld[1]?"true":"false");
    std::fprintf(file,",\"interactionMeleeSounds\":%llu,\"interactionKnockouts\":%llu,\"interactionTossAssistSteps\":%llu,"
        "\"interactionBodyMask\":%u,\"interactionSurfaceReleases\":%llu,\"interactionWitnessReports\":%llu,\"interactionWeaponSightBlocked\":%llu",
        static_cast<unsigned long long>(interactions.meleeSounds),static_cast<unsigned long long>(interactions.knockouts),
        static_cast<unsigned long long>(interactions.tossAssistSteps),interactions.bodyMask,
        static_cast<unsigned long long>(interactions.surfaceReleases),static_cast<unsigned long long>(interactions.witnessReports),
        static_cast<unsigned long long>(interactions.weaponSightBlocked));
    std::fprintf(file,",\"headSkinViewSkips\":%llu,\"headSkinRendererSkips\":%llu,\"headSkinTargetSkips\":%llu,"
        "\"headSkinTarget\":\"0x%08lx\",\"headSkinSceneTarget\":\"0x%08lx\",\"headSkinBackbuffer\":\"0x%08lx\","
        "\"twoHandAuthored\":%s,\"twoHandSupportLocal\":[%.3f,%.3f,%.3f],"
        "\"assemblyVerified\":%s,\"assemblyFrames\":%llu,\"nightvisionVerified\":%s,\"nightvisionFrames\":%llu,"
        "\"binocularActive\":%s,\"meleeInstalled\":%s,\"meleeTool\":%s,\"meleeArmed\":%s,\"meleeHeld\":%s,\"meleeQueries\":%llu,\"meleePressedQueries\":%llu",
        static_cast<unsigned long long>(headSkin.viewSkips),static_cast<unsigned long long>(headSkin.rendererSkips),static_cast<unsigned long long>(headSkin.targetSkips),
        static_cast<unsigned long>(headSkin.lastTarget),static_cast<unsigned long>(headSkin.lastSceneTarget),static_cast<unsigned long>(headSkin.lastBackbuffer),
        support.authored?"true":"false",support.supportLocal.x,support.supportLocal.y,support.supportLocal.z,
        native.assemblyVerified?"true":"false",static_cast<unsigned long long>(native.assemblyFrames),native.nightvisionVerified?"true":"false",static_cast<unsigned long long>(native.nightvisionFrames),
        NativeScope::BinocularActive()?"true":"false",melee.installed?"true":"false",melee.tool?"true":"false",melee.armed?"true":"false",melee.held?"true":"false",
        static_cast<unsigned long long>(melee.queries),static_cast<unsigned long long>(melee.pressedQueries));
    std::fprintf(file,",\"rootMotionFrames\":%llu,\"rootMotionResets\":%llu,\"rootMotionMetres\":[%.5f,%.5f,%.5f]",
        static_cast<unsigned long long>(native.rootMotionFrames),static_cast<unsigned long long>(native.rootMotionResets),
        native.rootMotionMetres[0],native.rootMotionMetres[1],native.rootMotionMetres[2]);
    std::fprintf(file,",\"wineBackend\":%s,\"swapControlAvailable\":%s,\"swapIntervalBefore\":%d,\"swapIntervalAfter\":%d,"
        "\"swapIntervalChanges\":%llu,\"swapIntervalRestores\":%llu,\"swapIntervalFailures\":%llu",
        capture.wineBackend?"true":"false",capture.swapControlAvailable?"true":"false",capture.swapIntervalBefore,capture.swapIntervalAfter,
        static_cast<unsigned long long>(capture.swapIntervalChanges),static_cast<unsigned long long>(capture.swapIntervalRestores),static_cast<unsigned long long>(capture.swapIntervalFailures));
    std::fprintf(file,",\"nativeReloadAutomatic\":[%llu,%llu],\"binocularViews\":%llu,\"binocularTurns\":%llu,"
        "\"nativeActionExtensionsReady\":%s,\"nativeActionExtensions\":%llu,\"nativeActionMaps\":%llu,\"nativeActionBriefings\":%llu,\"nativeActionExtensionRejected\":%llu",
        static_cast<unsigned long long>(reload.automatic[0]),static_cast<unsigned long long>(reload.automatic[1]),
        static_cast<unsigned long long>(scope.binocularViews),static_cast<unsigned long long>(scope.binocularTurns),
        ui.actionExtensionsReady?"true":"false",static_cast<unsigned long long>(ui.actionExtensions),
        static_cast<unsigned long long>(ui.actionMaps),static_cast<unsigned long long>(ui.actionBriefings),static_cast<unsigned long long>(ui.actionExtensionRejected));
    std::fprintf(file,",\"nativeCinematicVerified\":%s,\"nativeCinematicFrames\":%llu,\"nativeScopeEntryBlocked\":%llu,"
        "\"nativeMeleeAnimationReady\":%s,\"nativeMeleeAnimation\":%s,\"nativeMeleeAnimationKind\":%u,\"nativeMeleeAnimationPasses\":%llu",
        native.cinematicVerified?"true":"false",static_cast<unsigned long long>(native.cinematicFrames),
        static_cast<unsigned long long>(scope.nativeEntryBlocked),melee.animationReady?"true":"false",melee.animation?"true":"false",melee.animationKind,
        static_cast<unsigned long long>(rig.nativeMeleePasses));
    std::fprintf(file,",\"cameraAttachment\":\"native-eyes\"");
    std::fprintf(file,",\"runningBobVerified\":%s,\"runningBobActive\":%s,\"runningBobFrames\":%llu,\"runningBobResets\":%llu,\"runningBobCorrectionMetres\":%.5f,"
        "\"eyeCacheSamples\":%llu,\"eyeCacheMismatches\":%llu,\"eyeCacheDeltaMetres\":[%.5f,%.5f,%.5f],\"maximumEyeCacheDeltaMetres\":%.5f,\"eyeNeckDistanceMetres\":%.5f,"
        "\"nativeHandAnimationPasses\":[%llu,%llu],\"nativeScopeFireBlocked\":%llu",
        native.runningBobVerified?"true":"false",native.runningBobActive?"true":"false",
        static_cast<unsigned long long>(native.runningBobFrames),static_cast<unsigned long long>(native.runningBobResets),native.runningBobCorrectionMetres,
        static_cast<unsigned long long>(headSkin.eyeCacheSamples),static_cast<unsigned long long>(headSkin.eyeCacheMismatches),
        headSkin.eyeCacheDeltaMetres[0],headSkin.eyeCacheDeltaMetres[1],headSkin.eyeCacheDeltaMetres[2],headSkin.maximumEyeCacheDeltaMetres,headSkin.eyeNeckDistanceMetres,
        static_cast<unsigned long long>(rig.nativeHandAnimationPasses[0]),static_cast<unsigned long long>(rig.nativeHandAnimationPasses[1]),
        static_cast<unsigned long long>(scope.nativeFireBlocked));
    std::fprintf(file,",\"reloadMagazine\":[%d,%d],\"reloadCapacity\":[%d,%d],\"reloadReserve\":[%d,%d],\"reloadState\":[%u,%u],"
        "\"reloadAnimation\":[%lu,%lu],\"reloadObservedActions\":[%llu,%llu],\"reloadMissingAnimationFrames\":[%llu,%llu]",
        reload.magazine[0],reload.magazine[1],reload.capacity[0],reload.capacity[1],reload.reserve[0],reload.reserve[1],reload.state[0],reload.state[1],
        static_cast<unsigned long>(reload.animation[0]),static_cast<unsigned long>(reload.animation[1]),
        static_cast<unsigned long long>(reload.observedActions[0]),static_cast<unsigned long long>(reload.observedActions[1]),
        static_cast<unsigned long long>(reload.missingAnimationFrames[0]),static_cast<unsigned long long>(reload.missingAnimationFrames[1]));
    std::fprintf(file,",\"nativePickupCaptions\":%llu,\"nativeSubtitlesPlaced\":%llu,\"nativeMessagesPlaced\":%llu",
        static_cast<unsigned long long>(ui.pickupsPlaced),static_cast<unsigned long long>(ui.subtitlesPlaced),
        static_cast<unsigned long long>(ui.messagesPlaced));
    std::fprintf(file,",\"nativeTieShown\":%llu",static_cast<unsigned long long>(visibility.tieShown));
    std::fprintf(file,",\"nativeUIInitialized\":%s,\"nativeUIInstalled\":%s,\"nativeUIVitalsValid\":%s,\"health\":%d,\"alarm\":%.4f,"
        "\"nativeUISamples\":%llu,\"nativeUIHiddenBatches\":%llu,\"nativeUICommands\":%llu,\"nativeUIRejected\":%llu,"
        "\"nativeActionsInstalled\":%s,\"nativeActionsValid\":%s,\"nativeActionCount\":%u,\"nativeActionSelected\":%u,"
        "\"nativeActionSamples\":%llu,\"nativeActionHiddenDraws\":%llu,"
        "\"shotLogEnabled\":%s,\"shotLogReady\":%s,\"shotLogRecords\":%llu",
        ui.initialized?"true":"false",ui.installed?"true":"false",ui.vitalsValid?"true":"false",ui.health,ui.alarm,
        static_cast<unsigned long long>(ui.samples),static_cast<unsigned long long>(ui.hiddenBatches),
        static_cast<unsigned long long>(ui.commands),static_cast<unsigned long long>(ui.rejected),
        ui.actionsInstalled?"true":"false",ui.actionsValid?"true":"false",ui.actionCount,ui.actionSelected,
        static_cast<unsigned long long>(ui.actionSamples),static_cast<unsigned long long>(ui.hiddenActionDraws),
        shotLogEnabled?"true":"false",shotLogReady.load()?"true":"false",static_cast<unsigned long long>(shotLogRecords.load()));
    static std::uint64_t glPreviousPresents=0,glPreviousPairs=0,glPreviousReplayUs=0,glPreviousOriginalUs=0,glPreviousTransformUs=0;
    const auto glFrames=gl.presents>=glPreviousPresents?gl.presents-glPreviousPresents:0;
    const auto perFrame=[&](std::uint64_t total,std::uint64_t previous){return glFrames&&total>=previous?double(total-previous)/glFrames/1000.:0.;};
    const double replayMs=perFrame(gl.replayTime.totalUs,glPreviousReplayUs),originalMs=perFrame(gl.originalDrawTime.totalUs,glPreviousOriginalUs);
    const double transformMs=perFrame(gl.pixelTransformTime.totalUs,glPreviousTransformUs);
    const double pairFps=cadenceElapsed&&gl.pairs>=glPreviousPairs?1000.*(gl.pairs-glPreviousPairs)/cadenceElapsed:0.;
    glPreviousPresents=gl.presents;glPreviousPairs=gl.pairs;glPreviousReplayUs=gl.replayTime.totalUs;
    glPreviousOriginalUs=gl.originalDrawTime.totalUs;glPreviousTransformUs=gl.pixelTransformTime.totalUs;
    const auto on12=D3D8GPU::Snapshot();
    std::fprintf(file,",\"d3d8Readback\":{\"systemD3D8\":%s,\"multisampleType\":%u,\"directBackbuffer\":%llu,\"systemMemory\":%llu,\"directRejected\":%llu}",
        capture.systemD3D8?"true":"false",capture.multisampleType,static_cast<unsigned long long>(capture.directBackbufferReadbacks),
        static_cast<unsigned long long>(capture.systemMemoryReadbacks),static_cast<unsigned long long>(capture.directBackbufferRejected));
    const auto foreground=NativeForegroundDepth::Snapshot();
    std::fprintf(file,",\"foregroundDepth\":{\"enabled\":%s,\"nativeHook\":%s,\"drawHooks\":%s,\"bodyDraws\":%llu,\"itemDraws\":%llu,\"itemReplayed\":%llu,\"learned\":%llu,\"replayed\":%llu,\"skipped\":%llu,\"failures\":%llu}",
        foreground.enabled?"true":"false",foreground.nativeHook?"true":"false",foreground.drawHooks?"true":"false",
        static_cast<unsigned long long>(foreground.bodyDraws),static_cast<unsigned long long>(foreground.itemDraws),static_cast<unsigned long long>(foreground.itemReplayed),
        static_cast<unsigned long long>(foreground.gpu.learned),static_cast<unsigned long long>(foreground.gpu.replayed),
        static_cast<unsigned long long>(foreground.gpu.skipped),static_cast<unsigned long long>(foreground.gpu.failures));
    std::fprintf(file,",\"protectiveHoodDraws\":%llu",static_cast<unsigned long long>(foreground.protectiveHoodDraws));
    std::fprintf(file,",\"draggedDepthDraws\":%llu,\"opaqueAmmoDraws\":%llu,\"preservedCarriedComposites\":%llu",
        static_cast<unsigned long long>(foreground.draggedDepthDraws),static_cast<unsigned long long>(foreground.opaqueAmmoDraws),
        static_cast<unsigned long long>(foreground.preservedCarriedComposites));
    std::fprintf(file,",\"headLeanCollision\":{\"sweeps\":%llu,\"contacts\":%llu,\"unavailable\":%llu,\"torsoDraws\":%llu}",
        static_cast<unsigned long long>(native.headLeanSweeps),static_cast<unsigned long long>(native.headLeanContacts),
        static_cast<unsigned long long>(native.headLeanUnavailable),static_cast<unsigned long long>(headSkin.leanFrames));
    std::fprintf(file,",\"on12\":{\"enabled\":%s,\"deviceVerified\":%s,\"presentationInterval\":%u,\"multisampleType\":%u,\"immediatePresentation\":%s,\"gpuCopies\":%llu,\"busy\":%llu,\"failures\":%llu,\"reason\":\"%s\"}",
        on12.enabled?"true":"false",on12.deviceOn12?"true":"false",on12.presentationInterval,on12.multisampleType,
        on12.deviceOn12&&on12.presentationInterval==0x80000000u?"true":"false",
        static_cast<unsigned long long>(on12.copies),static_cast<unsigned long long>(on12.busy),
        static_cast<unsigned long long>(on12.failures),on12.reason);
    std::fprintf(file,",\"d3d8StereoPair\":{\"installed\":%s,\"attempted\":%llu,\"completed\":%llu,\"suppressedPresents\":%llu,\"dropped\":%llu,\"pairedReadbacks\":%llu,\"pairedReadbackFailures\":%llu,\"deferredReadbacks\":%llu,\"lockableReadbacks\":%llu,\"hiddenPresentsSkipped\":%llu,\"nativeWindowRestores\":%llu}",
        NativeD3D8Stereo::installed?"true":"false",static_cast<unsigned long long>(NativeD3D8Stereo::attempted.load()),
        static_cast<unsigned long long>(NativeD3D8Stereo::completed.load()),static_cast<unsigned long long>(NativeD3D8Stereo::suppressed.load()),
        static_cast<unsigned long long>(NativeD3D8Stereo::dropped.load()),static_cast<unsigned long long>(capture.pairReadbacks),
        static_cast<unsigned long long>(capture.pairReadbackFailures),static_cast<unsigned long long>(capture.deferredPairReadbacks),
        static_cast<unsigned long long>(capture.lockablePairReadbacks),static_cast<unsigned long long>(capture.hiddenPresentsSkipped),static_cast<unsigned long long>(capture.nativeWindowRestores));
    const auto wgc=ContractsWgc::ProducerSnapshot();
    std::fprintf(file,",\"wgc\":{\"requested\":%s,\"supported\":%s,\"active\":%s,\"submittedPairs\":%llu,\"failures\":%llu,\"fallbacks\":%llu,\"lastFault\":%u,\"lastResult\":%ld}",
        wgcRequested?"true":"false",capture.systemD3D8&&NativeD3D8Stereo::installed?"true":"false",
        wgc.active?"true":"false",static_cast<unsigned long long>(wgc.submitted),static_cast<unsigned long long>(wgc.failed),
        static_cast<unsigned long long>(wgc.fallbacks),static_cast<unsigned>(wgc.fault),static_cast<long>(wgc.result));
    const auto dxvk=DxvkGPU::Snapshot();
    std::fprintf(file,",\"dxvkGpu\":{\"enabled\":%s,\"deviceVerified\":%s,\"queued\":%llu,\"ready\":%llu,\"busy\":%llu,\"failures\":%llu,\"reason\":\"%s\"}",
        dxvk.enabled?"true":"false",dxvk.deviceVerified?"true":"false",static_cast<unsigned long long>(dxvk.queued),
        static_cast<unsigned long long>(dxvk.ready),static_cast<unsigned long long>(dxvk.busy),
        static_cast<unsigned long long>(dxvk.failures),dxvk.reason);
    std::fprintf(file,",\"graphicsBackend\":\"%s\",\"openGL\":{\"context\":%s,\"framebuffers\":%s,\"draws\":%llu,\"replayedDraws\":%llu,\"sameFramePairs\":%llu,\"panels\":%llu,\"rejected\":%llu,\"failures\":%llu,\"worldDraws\":%llu,\"screenDraws\":%llu,\"panelOverrides\":%llu,\"gammaLoaded\":%s,\"rasterDraws\":%llu,\"frontPanels\":%llu,\"emptyPanelsSkipped\":%llu,\"originalDraws\":%llu,\"eyeNearMm\":%.1f,\"completedPairFps\":%.2f,\"replayWallMsPerPresentation\":%.4f,\"originalIndexedRasterWallMsPerPresentation\":%.4f,\"pixelTransformWallMsPerPresentation\":%.4f,\"gpuRequested\":%s,\"gpuCopies\":%llu,\"gpuBusy\":%llu,\"gpuFailures\":%llu,\"cpuReadbacks\":%llu,\"gpuReason\":\"%s\"}}\n",
        openGL?"OpenGL-experimental":"D3D8",gl.context?"true":"false",gl.framebuffers?"true":"false",
        static_cast<unsigned long long>(gl.draws),static_cast<unsigned long long>(gl.replayed),static_cast<unsigned long long>(gl.pairs),
        static_cast<unsigned long long>(gl.panels),static_cast<unsigned long long>(gl.rejected),static_cast<unsigned long long>(gl.failures),
        static_cast<unsigned long long>(gl.worldDraws),static_cast<unsigned long long>(gl.screenDraws),static_cast<unsigned long long>(gl.panelOverrides),gl.gammaLoaded?"true":"false",
        static_cast<unsigned long long>(gl.rasterDraws),static_cast<unsigned long long>(gl.frontPanels),static_cast<unsigned long long>(gl.emptyPanelsSkipped),
        static_cast<unsigned long long>(gl.originalDraws),cameraSettings.nearMetres*1000.f,pairFps,replayMs,originalMs,transformMs,
        gl.gpuRequested?"true":"false",static_cast<unsigned long long>(gl.gpuCopies),static_cast<unsigned long long>(gl.gpuBusy),
        static_cast<unsigned long long>(gl.gpuFailures),static_cast<unsigned long long>(gl.cpuReadbacks),gl.gpuReason);
    std::fclose(file);MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
    static DWORD lastPerformanceRecord=0;
    const DWORD now=GetTickCount();
    const bool spike=recentPerfMs[0]>25.;
    if(performanceLogFile&&focused==GetCurrentProcessId()&&inputContext.load()==VRIPC::kInputGame&&
       now-lastPerformanceRecord>=(spike?1000u:5000u)){
        lastPerformanceRecord=now;SYSTEMTIME utc{};GetSystemTime(&utc);
        std::fprintf(performanceLogFile,"{\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02uZ\",\"pid\":%lu,\"tick\":%lu,\"frameMs\":%.3f,\"captureMs\":%.3f,\"gpuReadbackMs\":%.3f,\"publishAndUIMs\":%.3f,\"nativePresentMs\":%.3f,\"nativeUIMs\":%.3f,\"interactionScanMs\":%.3f,\"beforeCaptureMs\":%.3f,\"frameBoundaryMs\":%.3f,\"gameBetweenPresentsMs\":%.3f,\"gamePresentFps\":%.2f,\"sceneEyeFps\":[%.2f,%.2f],\"panelFps\":%.2f,\"paletteCalls\":%llu,\"paletteOwnerSkips\":%llu,\"paletteMetadataBuilds\":%llu,\"projectiles\":%llu,\"sceneFrames\":%llu",
            utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,GetCurrentProcessId(),now,
            recentPerfMs[0],recentPerfMs[1],recentPerfMs[2],recentPerfMs[3],recentPerfMs[4],recentPerfMs[5],recentPerfMs[6],
            recentPerfMs[7],recentPerfMs[8],recentPerfMs[9],cadence[0],cadence[1],cadence[2],cadence[3],
            static_cast<unsigned long long>(headSkin.calls),static_cast<unsigned long long>(headSkin.ownerSkips),static_cast<unsigned long long>(headSkin.metadataBuilds),static_cast<unsigned long long>(weapon.tracedProjectiles),static_cast<unsigned long long>(sceneFrames.load()));
        const auto addressSpace=ContractsStartupDiagnostics::ReadAddressSpace();
        std::fprintf(performanceLogFile,",\"availableVirtualMiB\":%llu,\"privateMiB\":%llu",
            static_cast<unsigned long long>(addressSpace.availableMiB),
            static_cast<unsigned long long>(addressSpace.privateMiB));
        std::fprintf(performanceLogFile,",\"gameThreadCpuMs\":%.4f,\"gameCpuReadFailures\":%llu,\"gameCpuInvalidIntervals\":%llu,\"deviceParametersKnown\":%s,\"deviceBehaviorFlags\":%u,\"swapControlAvailable\":%s,\"swapInterval\":%d,\"swapIntervalFailures\":%llu,\"modCpuInclusiveMsPerGameFrame\":{",
            recentPerfMs[10],static_cast<unsigned long long>(capture.gameCpuReadFailures),static_cast<unsigned long long>(capture.gameCpuInvalidIntervals),
            capture.deviceParametersKnown?"true":"false",capture.deviceBehaviorFlags,
            capture.swapControlAvailable?"true":"false",capture.swapIntervalAfter,static_cast<unsigned long long>(capture.swapIntervalFailures));
        for(unsigned i=0;i<NativePerf::StageCount;++i){
            if(i)std::fputc(',',performanceLogFile);
            std::fprintf(performanceLogFile,"\"%s\":%.4f",NativePerf::StageName(static_cast<NativePerf::Stage>(i)),
                recentPerfSamples[0]?recentPerfTotalMs[kBasePerfCount+i]/recentPerfSamples[0]:0.);
        }
        std::fputs("}}\n",performanceLogFile);
        std::fflush(performanceLogFile);
    }
}
DWORD WINAPI Worker(void*) {
    logFile=_wfopen((std::wstring(folder)+L"ContractsVR.log").c_str(),L"ab");
    ContractsStartupDiagnostics::Initialize((std::wstring(folder)+L"ContractsVR-startup.jsonl").c_str());
    Log("Contracts VR comfort fixes: native cinematic panels, animation camera filtering, held foregrip and separate map/floor controls.");
    wchar_t executablePath[32768]{};char executableHash[65]{};
    if(!GetModuleFileNameW(nullptr,executablePath,32768)||!HashFile(executablePath,executableHash)||
       !(executableProfile=ContractsProfile::Identify(executableHash))||!NativeProfile::Select(executableProfile->id)){
        Log("Unsupported executable profile; native hooks and capture were not installed.");running=false;return 0;
    }
    char profileMessage[256]{};std::snprintf(profileMessage,sizeof(profileMessage),"Native executable profile: %s; SHA256 %s.",executableProfile->name,executableHash);Log(profileMessage);
    ContractsVRSettings::Initialize(folder);
    LoadSettings();
    if(GetPrivateProfileIntW(L"Diagnostics",L"ActionTransitions",1,(std::wstring(folder)+L"vr.ini").c_str())){
        NativeActionJournal::enabled=OpenActionLog();
        if(!NativeActionJournal::enabled)Log("Could not open ContractsVR-actions.jsonl beside the DLL.");
    }
    if(FrameTrace::enabled){
        frameTraceLogFile=_wfopen((std::wstring(folder)+L"ContractsVR-frame-times.jsonl").c_str(),L"wb");
        if(frameTraceLogFile)std::setvbuf(frameTraceLogFile,nullptr,_IOFBF,128*1024);else FrameTrace::enabled=false;
    }
    wchar_t captureBackend[32]{};
    GetEnvironmentVariableW(L"CONTRACTS_VR_CAPTURE",captureBackend,32);
    openGL=_wcsicmp(captureBackend,L"opengl")==0;
    cameraSettings.sameFrameStereo=openGL;
    VRBridge::Initialize(folder,Log);
    if(performanceLogEnabled)performanceLogFile=_wfopen((std::wstring(folder)+L"ContractsVR-performance.jsonl").c_str(),L"ab");
    if(shotLogEnabled){
        shotLogFile=_wfopen((std::wstring(folder)+L"ContractsVR-shots.jsonl").c_str(),L"ab");
        shotLogReady=shotLogFile!=nullptr;
        if(shotLogFile){std::fprintf(shotLogFile,"{\"event\":\"session\",\"pid\":%lu,\"version\":\"steam-r13\"}\n",GetCurrentProcessId());std::fflush(shotLogFile);}
        else Log("Could not open ContractsVR-shots.jsonl beside the DLL.");
    }
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK&&initialized!=MH_ERROR_ALREADY_INITIALIZED){Log("MinHook initialization failed.");WriteStatus(false);return 0;}
    if(interactionSettings.history&&!OpenInteractionLog()){
        interactionSettings.history=false;Log("Could not open ContractsVR-interactions.jsonl beside the DLL.");
    }
    ContractsStartupDiagnostics::Stage("native-hooks");
    NativeSpriteCache::Install(Log);
    if(!openGL){
        wchar_t weatherPreset[2]{};
        const bool denseWeather=GetEnvironmentVariableW(L"CONTRACTS_VR_MAX_WEATHER",weatherPreset,2)==1&&weatherPreset[0]==L'1';
        Log(NativeWeather::Install(denseWeather,Log)?"Native D3D8 weather bounds are active.":
            "Native D3D8 weather hooks could not be installed.");
    }
    if(stereo&&handsSettings.enabled)NativeHands::Configure(handsSettings,Log);
    if(stereo&&handsSettings.enabled)NativeTwoHand::Configure(twoHandSettings,Log);
    if(stereo&&handsSettings.enabled)NativeScope::Install(scopeSettings,Log);
    const bool handAudio=stereo&&handsSettings.enabled&&handsSettings.nativeArmIK&&
        (interactionSettings.enabled||weaponSettings.directFire)&&NativeReloadAudio::Initialize();
    if(handAudio){
        weaponSettings.playEmpty=&NativeReloadAudio::PlayEmpty;
        interactionSettings.holsterSound=&NativeReloadAudio::PlayHolster;
        interactionSettings.inventorySound=&NativeReloadAudio::PlayInventory;
    }
    if(stereo&&handsSettings.enabled&&handsSettings.nativeArmIK)NativeInteractions::Initialize(interactionSettings,Log);
    if(stereo&&handsSettings.enabled&&handsSettings.nativeArmIK)NativeWeapon::Install(weaponSettings,Log);
    if(stereo&&cameraSettings.maxLeanMetres>0.f&&!NativeReticleTrace::Status().installed)
        NativeReticleTrace::Configure(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),
            cameraSettings.unitsPerMetre,weaponSettings.aimRangeMetres,Log);
    bool physicalReloadAvailable=false;
    if(stereo&&!openGL&&weaponSettings.directFire&&NativeWeapon::Snapshot().directFireInstalled){
        physicalReloadAvailable=NativeReload::ConfigurePhysical(weaponSettings.unitsPerMetre,Log,
            handAudio?&NativeReloadAudio::Play:nullptr,&NativeInteractions::ReturnRoundsToNewReserve);
        if(physicalReloadAvailable&&!NativeHandsMesh::PrepareStockShell())Log("Stock shotgun shells could not be read from the installed game.");
        if(physicalReloadAvailable&&!NativeHandsMesh::PrepareStockCartridges())Log("Stock cartridges could not be read from the installed game.");
        Log(handAudio&&physicalReloadAvailable?"Physical reload cues loaded from the installed Contracts sound bank.":
            "Physical reload sound bank or playback unavailable.");
    }
    VRBridge::SetNativeInteractionsEnabled(NativeInteractions::Enabled()&&NativeWeapon::Snapshot().directFireInstalled);
    if(stereo)NativeVisibility::Install(visibilitySettings,Log);
    if(stereo)NativeDamageReaction::Install(suppressDamageReaction,Log);
    if(stereo)NativeBillboards::Install(nativeBillboards,Log,cameraSettings.unitsPerMetre);
    if(stereo&&!openGL&&visibilitySettings.showPlayerMainView)
        NativeHeadSkin::Install(true,Log,nativeTorsoUpright,cameraSettings.unitsPerMetre);
    const NativeForegroundDepth::EquipmentCutout cutout=uiSettings.enabled&&(uiSettings.ammoAtWeapon||uiSettings.actionsAtHand)?
        NativeForegroundDepth::EquipmentCutout{NativeUI::ConsumeEquipmentCutout,NativeUI::EnableEquipmentCutout}:NativeForegroundDepth::EquipmentCutout{};
    if(stereo&&!openGL&&NativeForegroundDepth::Install(foregroundDepth,Log,cutout,
        physicalReloadAvailable?&NativeReload::AugHandleMotion:nullptr,
        physicalReloadAvailable?&NativeReload::WaltherPartMotion:nullptr,
        [](std::uintptr_t player,NativeForegroundDepth::CarriedReferences& references){
            if(!NativeInteractions::Enabled())return;
            const auto state=NativeInteractions::Snapshot();
            if(state.player!=player)return;
            references.ammo={state.heldAmmo[0],state.heldAmmo[1]};
            references.dragged={state.heldBodies[0],state.heldBodies[1]};
        },visibilitySettings.showPlayerMainView)){
        cameraSettings.protectiveHoodCutout=visibilitySettings.showPlayerMainView;
        D3D8Capture::SetDeviceCallbacks(NativeForegroundDepth::AttachDeviceHooks,[]{NativeHandsMesh::Reset();NativeForegroundDepth::Reset();});
    }
    if(stereo)NativeCamera::Install(cameraSettings,Log);
    if(stereo&&handsSettings.enabled&&handsSettings.nativeArmIK)
        NativeAimPose::Install(suppressNativeWeaponAim&&NativeRig::Snapshot().installed,Log);
    if(stereo){
        const bool reticles=!openGL&&weaponSettings.enabled;
        uiSettings.nativeHudRender=NativeAimUI::Install({reticles},Log);
        if(!uiSettings.nativeHudRender&&reticles)uiSettings.nativeHudRender=NativeAimUI::Install({false},Log);
        uiSettings.unitsPerMetre=cameraSettings.unitsPerMetre;
        NativeUI::Initialize(uiSettings,Log);
    }
    const auto installStereoPair=[&](bool requirePresentableWindow){
        const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
        // The original path arms after system D3D8 detection and checks the
        // game's window before each pair. WGC validates its own eye windows.
        if(steam&&!on12GPU&&!dxvkGPU&&!wgcRequested&&!requirePresentableWindow)return;
        // Steam's DXVK limiter counts native Presents. Keep one Present per eye
        // so paired rendering retains the same configured frame-rate limit.
        const bool installedPair=NativeD3D8Stereo::Install(requirePresentableWindow,steam&&dxvkGPU);
        Log(installedPair?"Native D3D8 same-frame stereo armed for first-person gameplay.":
            "Native D3D8 same-frame stereo unavailable for this executable.");
        if(installedPair)Log(NativeStereoNpcCadence::installed?
            "Native NPC weapon and guard updates follow the simulation cadence during paired stereo.":
            "Native NPC cadence hooks unavailable for this executable.");
        if(installedPair)Log(NativeD3D8Stereo::preparePalette?
            "The second stereo view uses a private copy of the NPC animation interpolation cache.":
            "Native NPC interpolation isolation unavailable for this executable.");
        if(installedPair&&(d3d8PairReadback||wgcRequested)&&!on12GPU)
            D3D8Capture::SetPairReadback(NativeD3D8Stereo::ReadEye,OnD3D8LeftQueued,OnD3D8RightQueued,
                                        OnD3D8PairPixels,d3d8PairTransfer);
    };
    if(stereo&&!openGL&&d3d8StereoPair)installStereoPair(false);
    if((on12GPU||dxvkGPU||wgcRequested)&&!openGL)
        D3D8Capture::SetGPUCallbacks(OnD3D8GPUFrame,ResetGpuCapture,wgcRequested?ContractsWgc::Reset:nullptr);
    const auto installD3D8=[&](IDirect3DDevice8* device){
        return D3D8Capture::Install(OnFrame,nullptr,Boundary,nullptr,nullptr,nullptr,nullptr,nullptr,BeforeCapture,device);
    };
    auto* device=openGL?nullptr:NativeD3D8Stereo::RendererDevice();
    bool captured=openGL?OpenGLCapture::Install(PrepareOpenGL,PublishOpenGL,OpenGLBoundary,Log):installD3D8(device);
    if(!captured&&!openGL&&!device){
        if(auto* current=NativeD3D8Stereo::RendererDevice())captured=installD3D8(current);
    }
    if(captured&&stereo&&!openGL&&!d3d8StereoPair&&automaticStereoPair&&d3d8PairReadback&&D3D8Capture::IsSystemD3D8())
        installStereoPair(true);
    if(captured)Log(openGL?"Experimental native OpenGL capture installed: two GPU eye targets per game frame. D3D8 overlays and head masking are unavailable.":
        "D3D8 capture installed; device matrices and shader constants are left to the engine.");
    else Log("Graphics capture hook installation failed.");
    ContractsStartupDiagnostics::Result(captured?0:static_cast<DWORD>(D3D8Capture::Snapshot().installResult));
    ContractsStartupDiagnostics::Stage("bridge-loop");
    if(captured&&autoStart)VRBridge::Request(true);
    bool previousF9=false,previousF7=false;DWORD lastStatus=0;
    while(running.load()) {
        if(openGL)OpenGLCapture::SetEnabled(VRBridge::Requested()||VRBridge::Ready()||captureWithoutHost);
        else {
            D3D8Capture::SetEnabled(VRBridge::Requested()||VRBridge::Ready()||captureWithoutHost);
            D3D8Capture::UpdateNativeWindow(VRBridge::Requested());
        }
        const bool f9=(GetAsyncKeyState(VK_F9)&0x8000)!=0,f7=(GetAsyncKeyState(VK_F7)&0x8000)!=0;
        DWORD focused=0;GetWindowThreadProcessId(GetForegroundWindow(),&focused);
        if(f9&&!previousF9&&focused==GetCurrentProcessId()){VRBridge::Request(!VRBridge::Requested());Log("F9: headset output toggled.");}
        if(f7&&!previousF7&&focused==GetCurrentProcessId()&&VRBridge::Ready()){VRBridge::RequestRecenter();Log("F7: recenter requested.");}
        previousF9=f9;previousF7=f7;VRBridge::Tick();VRBridge::SetPanelSize(panelWidthMm,panelDistanceMm);DrainShotLog();DrainFrameTrace();
        DrainInteractionLog();DrainActionLog();
        if(GetTickCount()-lastStatus>=1000){LoadHUDSettings();WriteStatus(captured);lastStatus=GetTickCount();}Sleep(10);
    }
    VRBridge::Request(false);VRBridge::Tick();D3D8Capture::UpdateNativeWindow(false);WriteStatus(captured);
    NativeReloadAudio::Shutdown();
    DrainInteractionLog();if(interactionLogFile)std::fclose(interactionLogFile);interactionLogFile=nullptr;
    NativeActionJournal::enabled=false;
    DrainActionLog();if(actionLogFile)std::fclose(actionLogFile);actionLogFile=nullptr;
    DrainFrameTrace();if(frameTraceLogFile)std::fclose(frameTraceLogFile);frameTraceLogFile=nullptr;
    if(performanceLogFile)std::fclose(performanceLogFile);performanceLogFile=nullptr;
    if(logFile)std::fclose(logFile);logFile=nullptr;return 0;
}
}
BOOL APIENTRY DllMain(HMODULE module,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);GetModuleFileNameW(module,folder,MAX_PATH);
        wchar_t* tail=wcsrchr(folder,L'\\');if(tail)tail[1]=0;
        running=true;HANDLE thread=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);if(thread)CloseHandle(thread);
    } else if(reason==DLL_PROCESS_DETACH)running=false;
    return TRUE;
}

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "MinHook.h"
#include "native_camera.hpp"
#include "native_camera_math.hpp"
#include "native_camera_body_follow.hpp"
#include "native_camera_action.hpp"
#include "native_camera_owned.hpp"
#include "native_camera_root_motion.hpp"
#include "native_camera_height.hpp"
#include "native_camera_running_bob.hpp"
#include "game/character/native_body.hpp"
#include "game/character/native_hands.hpp"
#include "game/character/native_rig.hpp"
#include "game/hud/native_inventory_view.hpp"
#include "game/hud/native_wrist_hud.hpp"
#include "game/hud/native_menu_state.hpp"
#include "game/interaction/native_visibility.hpp"
#include "game/weapons/native_scope.hpp"
#include "native_cinematic.hpp"
#include "game/core/native_perf.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include "game/interaction/native_action_journal.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts native hooks require x86");
extern "C" {
void* ContractsCameraTrampoline=nullptr;
void __cdecl ContractsCameraApply(const std::uint32_t* saved);
}

namespace {
using namespace NativeCameraMath;
using NativeCameraOwned::WorldAction;
using NativeCameraOwned::WorldSequence;
constexpr std::uintptr_t kPoseRva=0xC1938,kSpaceRva=0x223720,kProjectionRva=0x1E6340;
constexpr std::uintptr_t kGameDataRva=0x393E04,kPlayerVtableRva=0x323D80,kSourceVtableRva=0x3207B0;
constexpr std::uintptr_t kToggleRva=0x1368D0;
using CopyCamera=void*(__thiscall*)(void*,const void*);
using Projection=void(__thiscall*)(void*,float*,void*,const std::uint32_t*,bool);
CopyCamera originalCopy=nullptr;
Projection originalProjection=nullptr;
using BalconyStart=bool(__thiscall*)(void*);
using BalconyEnd=void(__thiscall*)(void*);
using PushCameraMode=void(__thiscall*)(void*,unsigned);
using ReleaseBodyCache=void(__thiscall*)(void*,void*);
BalconyStart originalBalconyStart=nullptr;
BalconyEnd originalBalconyEnd=nullptr;
PushCameraMode originalPushCameraMode=nullptr;
ReleaseBodyCache originalReleaseBodyCache=nullptr;
std::uintptr_t balconyPushCaller=0;
std::uintptr_t visibleCacheReleaseCaller=0;
thread_local std::uintptr_t balconyStartingPlayer=0;
NativeCamera::Settings settings;
NativeCamera::Log logger=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},applied{0},projections{0},clipUpdates{0},fpRequests{0},rejected{0};
std::atomic<std::uint64_t> headAnchors{0};
std::atomic<std::uint64_t> eyeAnchors{0};
std::atomic<std::uint64_t> actionFrames{0},actionOffsets{0};
std::atomic<bool> keyholeVerified{false};
std::atomic<std::uint64_t> keyholeFrames{0};
std::atomic<std::uint64_t> keyholePanelRequests{0};
std::atomic<std::uint64_t> scopePanelRequests{0},dialogFrames{0};
std::atomic<bool> assemblyVerified{false},nightvisionVerified{false},disguiseVerified{false};
std::atomic<bool> cinematicVerified{false};
std::atomic<std::uint64_t> cinematicFrames{0};
std::atomic<std::uint64_t> assemblyFrames{0},nightvisionFrames{0};
std::atomic<std::uint64_t> stableHeightFrames{0};
std::atomic<bool> heightStanceVerified{false};
std::atomic<float> animatedEyeHeight{0},stableEyeHeight{0};
std::atomic<bool> runningBobVerified{false},runningBobActive{false};
std::atomic<float> runningBobCorrectionMetres{0};
std::atomic<std::uint64_t> runningBobFrames{0},runningBobResets{0};
NativeCameraRunningBob::Filter runningBob;
std::atomic<std::uintptr_t> lastSource{0},lastVtable{0},lastRender{0},lastPlayer{0};
std::atomic<unsigned> playerMode{0};
std::atomic<DWORD> gameplayTick{0};
std::atomic<float> headLeanX{0},headLeanY{0},headLeanZ{0},unclampedHeadLean{0};
std::atomic<std::uint64_t> headLeanSweeps{0},headLeanContacts{0},headLeanUnavailable{0};
std::atomic<float> bodyYawConsumed{0},bodyYawError{0},bodyYawCommand{0};
std::atomic<std::uint64_t> rootMotionFrames{0},rootMotionResets{0};
std::atomic<float> rootMotionX{0},rootMotionY{0},rootMotionZ{0};
NativeCamera::Frame frame;
bool published=false;
unsigned eye=0,generation=1;
std::uint64_t nextPair=1;
std::uintptr_t renderCamera=0;
bool rightEyeReplay=false;
Vec3 leftEyeReplayPosition{};
struct Space {void* at=nullptr;unsigned generation=0;bool inventory=false;};
Space spaces[32]{};
struct Pair {
    bool valid=false;
    std::uintptr_t source=0,player=0;
    DWORD tick=0;
    LONG recenter=0;
    std::uint64_t id=0;
    CameraPose center;
    CameraPose body;
    bool bodyValid=false;
    bool actionView=false;
    bool dialog=false;
    bool assembly=false,disguise=false;
    WorldSequence sequence;
    unsigned mode=0;
    VRBridge::Tracking head{};
} pair;
Quat referenceOrientation;
Vec3 referencePosition;
bool referenceValid=false;
LONG referenceAck=0;
std::uintptr_t referencePlayer=0;
NativeBodyFollow::Engine bodyFollow;
NativeCameraAction::TrackingReference actionTracking;
struct WorldCameraState {
    WorldSequence sequence;
    std::uintptr_t player=0;
    DWORD lastOwned=0;
    NativeCameraAction::AuthoredHeading heading;
    NativeCameraAction::AuthoredEyes eyes;
    NativeBody::BalconyEyes balconyEyes;
    NativeBody::EyeAnchor actionAnchor;
    bool reusedBalconyEyes=false;
    CameraPose actionCenter;
    Vec3 actionRoot{};
    DWORD actionEyeTick=0;
    LONG actionRecenter=0;
    Vec3 lastDirection{};
    float lastHeight=0.f,releaseHeight=0.f;
    std::uintptr_t lastViewPlayer=0;
    DWORD lastViewTick=0;
    LONG lastRecenter=0;
    DWORD releaseTick=0;
    float releaseYaw=0.f;
    Vec3 lastEyeLocal{};
    std::uintptr_t eyeOwner=0;
    CameraPose gameplayBase{};
    NativeHeadContact::Certificate leanCertificate;
    Basis dialogueBasis{};
    Vec3 dialogueEntryOffset{};
    float dialogueHeading=0.f;
    DWORD dialogueTick=0;
    bool dialogueActive=false,gameplayBaseValid=false;
};
thread_local WorldCameraState worldCamera;
struct BalconyLifetime {
    std::uintptr_t player=0,scene=0;
    WorldSequence sequence;
    DWORD started=0,finished=0,normalSince=0;
};
thread_local BalconyLifetime balcony;
struct RetainedBody {
    std::uintptr_t scene=0,geometry=0,manager=0,cache=0;
};
thread_local RetainedBody retainedBody;
thread_local DWORD actionTraceUntil=0;
SRWLOCK frameLock=SRWLOCK_INIT;

template<class T> bool Read(std::uintptr_t at,T& value) {
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);
}
bool Matching(std::uintptr_t rva,const unsigned char* bytes,std::size_t count) { return count<=48&&NativeProfile::Match(image,rva,bytes,count); }
void WriteLog(const char* text) {if(logger)logger(text);}
void SaveFrame(const NativeCamera::Frame& value) {
    AcquireSRWLockExclusive(&frameLock);frame=value;ReleaseSRWLockExclusive(&frameLock);
}
bool Player(std::uintptr_t& player,unsigned& mode) {
    std::uintptr_t data=0,vt=0;
    return Read(NativeProfile::Address(image,kGameDataRva),data)&&Read(data+8,player)&&Read(player,vt)&&vt==NativeProfile::Address(image,kPlayerVtableRva)&&
        Read(player+0x1413,mode);
}
std::uintptr_t ActionScene(){
    std::uintptr_t scene=0;
    const auto database=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    Read(database?database+0xAD8:0,scene);
    return scene;
}
void ReleaseRetainedBody(){
    const auto body=retainedBody;
    retainedBody={};
    if(!body.cache||body.scene!=ActionScene())return;
    std::uintptr_t owner=0,table=0,entry=0;
    std::uint16_t handle=0;std::uint8_t references=0;
    if(Read(body.cache+0x38,owner)&&owner==body.geometry&&Read(body.cache+0x3E,references)&&!references&&
       Read(body.geometry+0x5A,handle)&&handle&&Read(body.manager+0x98,table)&&table&&
       Read(table+4*(handle&0xFFFu),entry)&&entry==body.cache)
        originalReleaseBodyCache(reinterpret_cast<void*>(body.manager),reinterpret_cast<void*>(body.cache));
}
void __fastcall ReleaseBodyCacheHook(void* manager,void*,void* object){
    const auto cache=reinterpret_cast<std::uintptr_t>(object);
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(balcony.player&&caller==visibleCacheReleaseCaller&&VRBridge::Requested()&&VRBridge::Ready()){
        std::uintptr_t player=0,geometry=0,owner=0;
        unsigned mode=0;std::uint8_t references=0,bones=0;
        if(Player(player,mode)&&player==balcony.player&&balcony.scene==ActionScene()&&
           Read(player+8,geometry)&&geometry&&Read(cache+0x38,owner)&&owner==geometry&&
           Read(cache+0x3E,references)&&!references&&Read(cache+0x3F,bones)&&bones&&
           (!retainedBody.cache||retainedBody.cache==cache)){
            // The visibility list can release this body while its jump still
            // plays. Keep the native skin cache enrolled in the animator.
            retainedBody={balcony.scene,geometry,reinterpret_cast<std::uintptr_t>(manager),cache};
            return;
        }
    }
    if(retainedBody.cache==cache)retainedBody={};
    originalReleaseBodyCache(manager,object);
}
NativeActionJournal::Event ActionState(std::uintptr_t player,WorldSequence sequence,const char* phase,const char* detail){
    NativeActionJournal::Event event;
    event.player=player;event.object=sequence.object;event.action=static_cast<unsigned>(sequence.kind);event.phase=phase;event.detail=detail;
    std::uintptr_t manager=0,table=0;
    unsigned char lease=0,animation=0,script=0;
    Read(player+0x22D,manager);Read(manager,event.job);Read(event.job,table);Read(event.job+4,event.jobType);
    if(sequence.kind==WorldAction::Balcony&&event.jobType==0x10000020)Read(event.job+0xC,event.clip);
    event.jobTable=table>=image?table-image:0;
    Read(player+0x1413,event.mode);Read(player+0x1405,event.force);Read(player+0x13F4,lease);
    Read(player+0x13F9,animation);Read(player+0x1404,script);Read(player+0xBAE,event.movement);
    event.lease=lease;event.animation=animation;event.script=script;
    return event;
}
bool OwnedBalconyJob(std::uintptr_t job,std::uintptr_t& player){
    std::uintptr_t table=0;std::uint32_t type=0;unsigned mode=0;
    return Player(player,mode)&&job&&Read(job,table)&&table==NativeProfile::Address(image,0x324E10)&&
        Read(job+4,type)&&type==0x10000020u&&Read(job+8,table)&&table==player;
}
void __fastcall PushCameraModeHook(void* object,void*,unsigned mode){
    // This native call pushes and balances the balcony's camera lease.
    // Keep its stack and timing intact, including the final pop on abort.
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(mode==3&&caller==balconyPushCaller&&reinterpret_cast<std::uintptr_t>(object)==balconyStartingPlayer)mode=1;
    originalPushCameraMode(object,mode);
}
bool __fastcall BalconyStartHook(void* object,void*){
    const auto job=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t player=0;
    const bool owned=settings.actionView&&VRBridge::Requested()&&VRBridge::Ready()&&OwnedBalconyJob(job,player);
    if(owned){
        balcony={player,ActionScene(),{WorldAction::Balcony,static_cast<std::uint32_t>(job)},GetTickCount()};
        if(NativeActionJournal::enabled)NativeActionJournal::Record(ActionState(player,balcony.sequence,"balcony.begin","native animation starts"));
    }
    const auto oldStarting=balconyStartingPlayer;
    balconyStartingPlayer=owned?player:0;
    const bool started=originalBalconyStart(object);
    balconyStartingPlayer=oldStarting;
    if(owned&&!started&&balcony.sequence.object==job)balcony={};
    return started;
}
void __fastcall BalconyEndHook(void* object,void*){
    const auto job=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t player=0;
    if(OwnedBalconyJob(job,player)&&balcony.player==player&&balcony.sequence.object==job){
        balcony.finished=GetTickCount();
        if(NativeActionJournal::enabled)NativeActionJournal::Record(ActionState(player,balcony.sequence,"balcony.end","native camera released"));
    }
    originalBalconyEnd(object);
}
void InstallBalconyHooks(){
    if(!settings.actionView)return;
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto start=image+(steam?0x141F20:0x141F10),end=image+(steam?0x141FF0:0x141FE0);
    const auto push=image+(steam?0x1367D0:0x1367C0);
    const auto table=NativeProfile::Address(image,0x324E10);
    std::uintptr_t startMethod=0,endMethod=0;
    constexpr unsigned char startPrefix[]={0x51,0x55,0x56,0x8B,0xF1,0x8B,0x4E,0x08,0x8B,0x01,0x57,0xFF,0x90,0x80,0x02,0,0};
    constexpr unsigned char endPrefix[]={0x56,0x8B,0xF1,0x8B,0x4E,0x08,0x8B,0x01,0xFF,0x90,0x84,0x02,0,0};
    // Compare the actual vtable leaves and both prologues before detouring.
    unsigned char a[sizeof(startPrefix)]{},b[sizeof(endPrefix)]{};
    if(!Read(table+8,startMethod)||startMethod!=start||!Read(table+0x14,endMethod)||endMethod!=end||
       !Read(start,a)||std::memcmp(a,startPrefix,sizeof(a))||!Read(end,b)||std::memcmp(b,endPrefix,sizeof(b)))return;
    auto* enter=reinterpret_cast<void*>(start);auto* leave=reinterpret_cast<void*>(end);
    if(MH_CreateHook(enter,reinterpret_cast<void*>(&BalconyStartHook),reinterpret_cast<void**>(&originalBalconyStart))!=MH_OK)return;
    if(MH_CreateHook(leave,reinterpret_cast<void*>(&BalconyEndHook),reinterpret_cast<void**>(&originalBalconyEnd))!=MH_OK){
        MH_RemoveHook(enter);return;
    }
    if(MH_EnableHook(enter)!=MH_OK||MH_EnableHook(leave)!=MH_OK){
        MH_DisableHook(enter);MH_DisableHook(leave);MH_RemoveHook(enter);MH_RemoveHook(leave);return;
    }
    // 541F2F calls the lease routine, whose 53673C call pushes camera mode 3.
    const auto lease=image+(steam?0x136740:0x136730);
    const auto callsTarget=[](std::uintptr_t call,std::uintptr_t target){
        std::uint8_t opcode=0;std::int32_t displacement=0;
        return Read(call,opcode)&&opcode==0xE8&&Read(call+1,displacement)&&call+5+displacement==target;
    };
    constexpr unsigned char pushPrefix[]={0x8D,0x81,0x23,0x14,0,0,0xBA,0x04,0,0,0};
    unsigned char live[sizeof(pushPrefix)]{};
    if(callsTarget(start+0x1F,lease)&&callsTarget(lease+0xC,push)&&Read(push,live)&&!std::memcmp(live,pushPrefix,sizeof(live))){
        auto* target=reinterpret_cast<void*>(push);
        balconyPushCaller=lease+0x11;
        if(MH_CreateHook(target,reinterpret_cast<void*>(&PushCameraModeHook),reinterpret_cast<void**>(&originalPushCameraMode))==MH_OK&&
           MH_EnableHook(target)!=MH_OK)MH_RemoveHook(target);
    }
    const auto release=image+(steam?0x2B5320:0x2B4FF0);
    const auto cull=image+(steam?0x2BE66A:0x2BE33A);
    constexpr unsigned char releasePrefix[]={0x56,0x8B,0x74,0x24,0x08,0x56,0xE8};
    constexpr unsigned char zeroReferences[]={0xFE,0x4B,0x3E,0x75,0x0C,0x8B,0x8F,0x79,0,2,0,0x53};
    unsigned char releaseBytes[sizeof(releasePrefix)]{},cullBytes[sizeof(zeroReferences)]{};
    if(callsTarget(cull,release)&&Read(release,releaseBytes)&&!std::memcmp(releaseBytes,releasePrefix,sizeof(releaseBytes))&&
       Read(cull-sizeof(zeroReferences),cullBytes)&&!std::memcmp(cullBytes,zeroReferences,sizeof(cullBytes))){
        auto* target=reinterpret_cast<void*>(release);
        visibleCacheReleaseCaller=cull+5;
        if(MH_CreateHook(target,reinterpret_cast<void*>(&ReleaseBodyCacheHook),reinterpret_cast<void**>(&originalReleaseBodyCache))==MH_OK&&
           MH_EnableHook(target)!=MH_OK)MH_RemoveHook(target);
    }
    WriteLog("Native balcony animation lifetime verified.");
}
WorldSequence BalconyHandoff(std::uintptr_t player,unsigned mode,int forced,unsigned lease,DWORD now){
    if(!balcony.player)return {};
    if(balcony.player!=player||balcony.scene!=ActionScene()||now-balcony.started>30000||
       (balcony.finished&&now-balcony.finished>3800)){balcony={};return {};}
    if(balcony.finished){
        std::uint32_t movement=0;
        if(mode!=1||forced||lease||!Read(player+0xBAE,movement)||(movement&0x700u))balcony.normalSince=0;
        else if(!balcony.normalSince)balcony.normalSince=now;
        else if(now-balcony.normalSince>=310){
            if(NativeActionJournal::enabled)NativeActionJournal::Record(ActionState(player,balcony.sequence,"balcony.normal","first-person handoff complete"));
            balcony={};return {};
        }
    }
    return balcony.sequence;
}
bool Assembly(std::uintptr_t player) {
    return assemblyVerified&&NativeCameraOwned::SniperAssembly(image,player,[](auto at,auto& value){return Read(at,value);});
}
bool Nightvision(std::uintptr_t source,std::uintptr_t player) {
    if(!nightvisionVerified)return false;
    using Resolve=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
    return NativeCameraOwned::Nightvision(image,source,player,[](auto at,auto& value){return Read(at,value);},
        [](std::uint32_t reference)->std::uintptr_t {
            const auto database=reference?NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);}):0;
            if(!database)return 0;
            return reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
        });
}
bool Disguise(std::uintptr_t player) {
    return disguiseVerified&&NativeCameraOwned::ChangingClothes(image,player,
        [](auto at,auto& value){return Read(at,value);});
}
NativeCameraAction::View CameraView(std::uintptr_t player,unsigned mode,std::uintptr_t source=0,bool* ownedNightvision=nullptr,
                                   WorldSequence* worldSequence=nullptr,bool rememberWorld=true) {
    std::int32_t forced=0;unsigned char thirdPersonLease=0,keyhole=0,dialog=0;
    if(!Read(player+0x1405,forced)||!Read(player+0x13F4,thirdPersonLease)||
       (keyholeVerified.load()&&!Read(player+0x140E,keyhole))||
       (settings.dialogView&&!Read(player+0x414,dialog)))return NativeCameraAction::View::Invalid;
    const bool nightvision=mode==1&&source&&Nightvision(source,player);
    if(ownedNightvision)*ownedNightvision=nightvision;
    if(settings.autoFirstPerson&&!keyhole&&!dialog&&Disguise(player))return NativeCameraAction::View::FirstPerson;
    const bool assembly=Assembly(player);
    const auto view=NativeCameraAction::Select(mode,forced,thirdPersonLease,keyhole,dialog,assembly,nightvision);
    if(settings.actionView&&mode<=3&&forced>=0&&forced<=16&&thirdPersonLease<=1&&
       (view!=NativeCameraAction::View::Invalid||mode==0)&&!keyhole){
        const auto now=GetTickCount();
        const auto live=NativeCameraOwned::CaptureWorldSequence(image,player,[](auto at,auto& value){return Read(at,value);});
        auto sequence=live;
        const auto handoff=BalconyHandoff(player,mode,forced,thirdPersonLease,now);
        if(handoff.kind!=WorldAction::None&&(live.kind==WorldAction::None||live.kind==WorldAction::Vault))sequence=handoff;
        const bool recentBalcony=worldCamera.player==player&&worldCamera.sequence.kind==WorldAction::Balcony&&
            worldCamera.lastOwned&&now-worldCamera.lastOwned<=2200;
        if(dialog&&sequence.kind!=WorldAction::Balcony)return view;
        if(recentBalcony&&sequence.kind==WorldAction::Vault)sequence=worldCamera.sequence;
        if(sequence.kind!=WorldAction::None&&worldSequence&&rememberWorld){
            if(worldCamera.player!=player||worldCamera.sequence!=sequence){
                worldCamera.heading.Reset();
                worldCamera.eyes.Reset();
                worldCamera.balconyEyes={};
                worldCamera.actionEyeTick=0;
            }
            worldCamera.sequence=sequence;worldCamera.player=player;
            if(live.kind!=WorldAction::None)worldCamera.lastOwned=now;
        }else if(sequence.kind==WorldAction::None&&recentBalcony&&
                 (mode!=1||forced||thirdPersonLease||now-worldCamera.lastOwned<=440)){
            // The camera stack can pop before the last landing render.
            // Keep the same tracked reference through that handoff, even
            // if one intermediate frame already reports ordinary FPS.
            sequence=worldCamera.sequence;
        }else if(sequence.kind==WorldAction::None&&mode!=1&&worldCamera.player==player&&worldCamera.lastOwned&&
                 now-worldCamera.lastOwned<=200){
            // The last owned animation eye can outlive its modifier for a
            // camera-stack tick. Follow the same body across that handoff.
            std::uint32_t manager=0,pending=0;
            if(Read(player+0x22D,manager)&&(!manager||(Read(manager,pending)&&!pending)))sequence=worldCamera.sequence;
        }
        if(sequence.kind!=WorldAction::None&&(view!=NativeCameraAction::View::Invalid||sequence.kind==WorldAction::Balcony||sequence.kind==WorldAction::Finisher)){
            if(worldSequence)*worldSequence=sequence;
            return NativeCameraAction::View::NativeAction;
        }
    }
    return view;
}
NativeCameraAction::LookLimits WorldLookLimits(WorldAction action) {
    constexpr auto degree=NativeCameraAction::Pi/180.f;
    if(action==WorldAction::Lockpick)return {76.f*degree,65.f*degree,60.f*degree,12.f*degree};
    if(action==WorldAction::Finisher)return {60.f*degree,54.f*degree,60.f*degree,10.f*degree};
    if(action==WorldAction::Ladder)return {65.f*degree,72.f*degree,68.f*degree,12.f*degree};
    if(action==WorldAction::Balcony||action==WorldAction::Vault)return {60.f*degree,68.f*degree,60.f*degree,12.f*degree};
    return {55.f*degree,65.f*degree,60.f*degree,12.f*degree};
}
bool HookFinisher(WorldSequence sequence){
    std::uintptr_t table=0;
    return sequence.kind==WorldAction::Finisher&&Read(sequence.object,table)&&
        table==NativeProfile::Address(image,0x324BE0);
}
bool WorldEyes(std::uintptr_t player,WorldSequence sequence,LONG recenter,CameraPose& center,Vec3& root) {
    const auto action=sequence.kind;
    NativeBody::EyeAnchor anchor;
    const auto units=settings.unitsPerMetre;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto now=GetTickCount();
    const bool jumping=action==WorldAction::Balcony,finisher=action==WorldAction::Finisher,scripted=action==WorldAction::Scripted;
    const auto eyeMotion=jumping?NativeBody::EyeMotion::Balcony:
        (finisher||scripted)?NativeBody::EyeMotion::Finisher:NativeBody::EyeMotion::Standing;
    if(NativeBody::ReadEyeAnchor(image,player,read,anchor,units,eyeMotion)){
        worldCamera.lastEyeLocal=anchor.eyeLocal;worldCamera.eyeOwner=player;
    }else{
        if(!NativeBody::WorldRoot(player,read,anchor.root))return false;
        const auto local=worldCamera.eyeOwner==player?worldCamera.lastEyeLocal:Vec3{-.07f*units,1.62f*units,0.f};
        anchor.eyeLocal=anchor.headLocal=local;
        anchor.eyeWorld=Add(anchor.root.position,NativeBody::Transform(anchor.root.basis,local));
        anchor.headWorld=anchor.eyeWorld;
    }
    worldCamera.reusedBalconyEyes=jumping&&worldCamera.balconyEyes.Follow(anchor,now,balcony.finished!=0,units);
    worldCamera.actionAnchor=anchor;
    if(!NativeCameraAction::DialogEyes(anchor.root,anchor.eyeWorld,center))return false;
    root=anchor.root.position;
    const auto levelRoot=CameraPose{center.basis,anchor.root.position};
    const bool quietEyes=finisher||scripted||action==WorldAction::Lever;
    const float influence=quietEyes?.06f:action==WorldAction::Lockpick?.08f:action==WorldAction::Ladder?.12f:.24f;
    center.position=worldCamera.eyes.Follow(levelRoot,anchor.eyeWorld,units,influence,now,quietEyes);
    auto facing=center.basis.forward;
    if((jumping||finisher||action==WorldAction::Vault)&&(anchor.animated||worldCamera.reusedBalconyEyes)&&anchor.eyes){
        const auto gaze=Subtract(anchor.eyeWorld,anchor.headWorld);
        if(std::hypot(gaze.x,gaze.z)>.025f*units)facing=gaze;
        else if(finisher){
            const auto level=Cross(anchor.eyeAcross,{0,1,0});
            if(std::hypot(level.x,level.z)>.018f*units)facing=level;
        }
    }
    const bool continuous=worldCamera.lastViewPlayer==player&&worldCamera.lastRecenter==recenter&&now-worldCamera.lastViewTick<150;
    worldCamera.heading.Follow(center,facing,continuous?worldCamera.lastDirection:center.basis.forward,now,finisher);
    if(HookFinisher(sequence))
        center.position=NativeCameraAction::HookEyeClearance(center.position,anchor.eyeWorld,NativeBody::FaceForward(anchor),units);
    else if(anchor.eyes)center.position=NativeCameraAction::KeepAheadOfHead(center.position,anchor.eyeWorld,anchor.headWorld,
        levelRoot.basis.forward,units,quietEyes?.045f:.16f);
    center.position=Add(center.position,NativeBody::ProtectiveHoodClearance(player,anchor,units,read,settings.protectiveHoodCutout));
    center.position.y+=settings.eyeHeightMetres*units;
    return true;
}
void ClearActionView(std::uintptr_t player,Vec3 root,CameraPose& center,std::uintptr_t victim=0){
    const auto units=settings.unitsPerMetre;
    root.y=center.position.y;
    const auto reach=Subtract(center.position,root);
    const float distance=std::sqrt(Dot(reach,reach));
    const auto direction=distance>.01f?Scale(reach,1.f/distance):center.basis.forward;
    const auto end=Add(center.position,Scale(direction,.08f*units));
    NativeReticleTrace::Contact contact;
    if(NativeReticleTrace::TraceItem(player,0,root,end,contact,victim)==NativeReticleTrace::SegmentResult::Hit)
        center.position=NativeCameraAction::ClearEyeOfSurface(root,center.position,end,contact.point,.07f*units);
}
void ClearFinisherView(std::uintptr_t player,Vec3 root,WorldSequence sequence,CameraPose& center){
    const auto victim=sequence.victim;
    const float units=settings.unitsPerMetre;
    NativeBody::EyeAnchor other;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(victim&&NativeBody::ReadEyeAnchor(image,victim,read,other,units,NativeBody::EyeMotion::Finisher)){
        // The collision mesh can lag the victim's animated face in close
        // combat. Use the same skeleton as the renderer for head clearance.
        const auto head=other.eyes?Add(other.headWorld,Scale(Subtract(other.eyeWorld,other.headWorld),.38f)):other.headWorld;
        const bool hook=HookFinisher(sequence);
        if(hook||Dot(Subtract(center.position,head),Subtract(center.position,head))<units*units){
            if(hook)center.position=NativeCameraAction::ClearHookVictim(center.position,root,head,other.root.position,center.basis.forward,units);
            else center.position=NativeCameraAction::KeepClearOfVictim(center.position,root,head,center.basis.forward,units);
            ClearActionView(player,root,center,victim);
            return;
        }
    }
    ClearActionView(player,root,center);
}
bool LevelBasis(CameraPose& pose) {
    const float length=std::hypot(pose.basis.forward.x,pose.basis.forward.z);
    if(!std::isfinite(length)||length<.01f)return false;
    pose.basis.forward={pose.basis.forward.x/length,0.f,pose.basis.forward.z/length};
    pose.basis.up={0.f,1.f,0.f};
    pose.basis.right=Cross(pose.basis.up,pose.basis.forward);
    return ValidatePose(pose);
}

// The five displaced instructions execute in MinHook's trampoline. Preserve
// registers, flags, x87 and SSE state: this is an interior hook, not a call site.
__attribute__((naked)) void PoseHook() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "movl %esp,%eax\n\t"
        "subl $544,%esp\n\t"
        "andl $-16,%esp\n\t"
        "fxsave (%esp)\n\t"
        "movl %eax,512(%esp)\n\t"
        "fninit\n\t"
        "subl $12,%esp\n\t"
        "pushl %eax\n\t"
        "call _ContractsCameraApply\n\t"
        "addl $16,%esp\n\t"
        "fxrstor (%esp)\n\t"
        "movl 512(%esp),%esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "jmp *_ContractsCameraTrampoline\n\t");
}

void* __fastcall CopyHook(void* space,void*,const void* camera) {
    const auto before=NativeCamera::CurrentFrame();
    const bool playerView=before.cameraApplied&&(!before.actionView||before.firstPersonDialog||before.firstPersonAction);
    NativeVisibility::SetActive(lastPlayer.load(),playerView&&reinterpret_cast<std::uintptr_t>(camera)==renderCamera);
    // A stack address can be reused for another view during this very frame.
    // Invalidate before every copy, including copies of untracked cameras.
    for(auto& item:spaces)if(item.at==space)item={};
    void* result=originalCopy(space,camera);
    const auto current=NativeCamera::CurrentFrame();
    if(camera&&reinterpret_cast<std::uintptr_t>(camera)==NativeInventoryView::camera){
        auto* bytes=static_cast<unsigned char*>(space);
        unsigned count=0;std::memcpy(&count,bytes+0x134,sizeof(count));
        // ItemViewer still culls using its screen-menu camera. Its old side
        // planes can discard a long model as it turns on the wrist.
        constexpr float previewFov[4]={1.25f,1.25f,1.25f,1.25f};
        if(count>=6&&count<=12){
            ApplyVisibilityProjection(reinterpret_cast<float*>(bytes+0x104),previewFov);
            ApplyClipFov(reinterpret_cast<float*>(bytes+0x30),previewFov);
        }
        for(auto& item:spaces)if(!item.at){item={space,generation,true};break;}
        return result;
    }
    if(!current.cameraApplied||reinterpret_cast<std::uintptr_t>(camera)!=renderCamera)return result;
    auto* bytes=static_cast<unsigned char*>(space);
    unsigned count=0;std::memcpy(&count,bytes+0x134,sizeof(count));
    if(count<6||count>12)return result;
    if(rightEyeReplay){
        // The native copy stores world origin at +24 and portal origin at
        // +128. Both are initialized from the same camera position. Keep the
        // native camera and its movement queue untouched during the replay.
        Vec3 position,portal;
        std::memcpy(&position,bytes+0x24,sizeof(position));
        std::memcpy(&portal,bytes+0x128,sizeof(portal));
        const auto nearLeft=[&](Vec3 value){
            const auto delta=Add(value,Scale(leftEyeReplayPosition,-1.f));
            return Finite(delta)&&Dot(delta,delta)<.25f;
        };
        if(!nearLeft(position)||!nearLeft(portal))return result;
        std::memcpy(bytes+0x24,&current.eyePose.position,sizeof(position));
        std::memcpy(bytes+0x128,&current.eyePose.position,sizeof(portal));
    }
    // Contracts' CameraSpace owns normalized outward planes before both the
    // view-space visibility query and projection construction. Use conservative
    // angular bounds; visibility is rebuilt at each actual eye position.
    float cullingFov[4];
    float otherOffset[3],otherFov[4];
    for(unsigned side=0;side<4;++side)cullingFov[side]=current.fov[side];
    if(VRBridge::EyeConfig(1-current.eye,otherOffset,otherFov))
        for(unsigned side=0;side<4;++side)cullingFov[side]=std::max(cullingFov[side],otherFov[side]*settings.renderFovScale);
    for(float& side:cullingFov)side*=settings.cullingFovScale;
    if(!ApplyVisibilityProjection(reinterpret_cast<float*>(bytes+0x104),cullingFov)||
       !ApplyClipFov(reinterpret_cast<float*>(bytes+0x30),cullingFov))return result;
    const float nearUnits=std::max(1.f,settings.nearMetres*settings.unitsPerMetre);
    std::memcpy(bytes+0xFC,&nearUnits,sizeof(float));
    auto* planes=reinterpret_cast<float*>(bytes+0x30);
    if(planes[2]<-.9f)planes[3]=nearUnits;
    ++clipUpdates;
    for(auto& item:spaces)if(!item.at){item={space,generation};return result;}
    return result;
}

void __fastcall ProjectionHook(void* renderer,void*,float* output,void* space,const std::uint32_t* viewport,bool infiniteFar) {
    originalProjection(renderer,output,space,viewport,infiniteFar);
    const Space* match=nullptr;
    for(const auto& item:spaces)if(item.at==space&&item.generation==generation){match=&item;break;}
    if(!match||!output||std::fabs(output[11]-1.f)>.001f||std::fabs(output[15])>.001f)return;
    auto current=NativeCamera::CurrentFrame();
    if(match->inventory){
        if(current.cameraApplied&&NativeInventoryView::presentationValid){
            const auto& palm=NativeInventoryView::presentationPalm;
            const auto& eye=current.eyePose;
            const auto toEye=[&](Vec3 world){return Vec3{Dot(world,eye.basis.right),Dot(world,eye.basis.up),Dot(world,eye.basis.forward)};};
            const std::array<Vec3,3> axes{toEye(palm.basis.right),toEye(palm.basis.up),toEye(palm.basis.forward)};
            const auto anchor=toEye(Subtract(palm.position,eye.position));
            CameraPose stock;
            // 623720 writes the native camera's F/U/R and world origin to
            // the first 48 bytes of CameraSpace.
            std::memcpy(&stock,space,sizeof(stock));
            if(NativeInventoryView::Project(output,current.fov,anchor,settings.unitsPerMetre,stock,axes))return;
        }
        // Tracking can vanish between the gameplay and draw callbacks.
        // Keep the stock scene outside the eye until the selector closes.
        output[8]+=8.f;
        return;
    }
    if(!current.cameraApplied)return;
    float farUnits=0;std::memcpy(&farUnits,static_cast<unsigned char*>(space)+0x100,sizeof(float));
    const float nearUnits=std::max(1.f,settings.nearMetres*settings.unitsPerMetre);
    if(!ApplyEyeProjection(output,current.fov,nearUnits,farUnits,infiniteFar))return;
    current.projectionApplied=true;std::memcpy(current.projection,output,sizeof(current.projection));SaveFrame(current);++projections;
}
}

extern "C" void __cdecl ContractsCameraApply(const std::uint32_t* saved) {
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::Camera));
    ++calls;
    if(!settings.enabled)return;
    // pushad layout: EDI,ESI,EBP,ESP,EBX,EDX,ECX,EAX; then EFLAGS.
    const auto source=static_cast<std::uintptr_t>(saved[2]);
    const auto render=static_cast<std::uintptr_t>(saved[6]);
    const auto nativeStack=reinterpret_cast<std::uintptr_t>(saved)+36;
    std::uintptr_t vt=0;unsigned mode=0;std::uintptr_t player=0;
    lastSource=source;lastRender=render;
    if(!Read(source,vt))return;
    lastVtable=vt;
    static std::uintptr_t loggedVtable=0;
    if(vt!=loggedVtable){
        loggedVtable=vt;char message[160];
        std::snprintf(message,sizeof(message),"Camera source=%08lx vtable=%08lx render=%08lx.",
            static_cast<unsigned long>(source),static_cast<unsigned long>(vt),static_cast<unsigned long>(render));
        WriteLog(message);
    }
    // First-person/third-person controllers in the retail PC build also use
    // a base ZCAMERA as their source (observed in an actual loaded mission).
    if(!Player(player,mode))return;
    lastPlayer=player;playerMode=mode;gameplayTick=GetTickCount();
    if(!VRBridge::Requested()||NativeCamera::MenuActive()){ReleaseRetainedBody();worldCamera={};balcony={};bodyFollow.Disarm();actionTracking.Reset();VRBridge::SetMovementYaw(0,0);NativeHands::Suspend();NativeVisibility::SetActive(0,false);return;}
    // First-person switching builds a cached primitive visibility list. Wait
    // for the host before changing mode, so that list sees the VR hide policy.
    if(!VRBridge::Ready()){bodyFollow.Disarm();actionTracking.Reset();VRBridge::SetMovementYaw(0,0);referenceValid=false;pair.valid=false;NativeHands::Suspend();return;}
    if(NativeCamera::CinematicActive()) {
        // Preserve actual movie/cut-sequence cameras, independently of the
        // ordinary character-attached gameplay eye anchor.
        ReleaseRetainedBody();worldCamera={};balcony={};bodyFollow.Disarm();actionTracking.Reset();VRBridge::SetMovementYaw(0,0);
        pair.valid=false;referenceValid=false;NativeHands::Suspend();NativeVisibility::SetActive(0,false);
        renderCamera=0;SaveFrame({});++cinematicFrames;return;
    }
    if(NativeScope::PanelActive()) {
        worldCamera={};
        CameraPose nativeScope,trackedScope;
        std::memcpy(&nativeScope.basis,reinterpret_cast<void*>(nativeStack+0x34),sizeof(Basis));
        std::memcpy(&nativeScope.position,reinterpret_cast<void*>(nativeStack+0x18),sizeof(Vec3));
        const bool binocular=!NativeScope::Active();
        const bool tracked=binocular?NativeScope::ApplyBinocularView(nativeScope,trackedScope,source):
            NativeScope::ApplyView(nativeScope,trackedScope,source);
        if(tracked){
            std::memcpy(reinterpret_cast<void*>(nativeStack+0x34),&trackedScope.basis,sizeof(Basis));
            if(binocular)std::memcpy(reinterpret_cast<void*>(nativeStack+0x18),&trackedScope.position,sizeof(Vec3));
        }
        bodyFollow.Disarm();actionTracking.Reset();VRBridge::SetMovementYaw(0,0);
        pair.valid=false;NativeHands::Suspend(NativeScope::Active());NativeVisibility::SetActive(0,false);
        renderCamera=0;SaveFrame({});++scopePanelRequests;return;
    }
    bool ownedNightvision=false;
    WorldSequence sequence;
    const auto view=CameraView(player,mode,source,&ownedNightvision,&sequence);
    if(retainedBody.cache&&!balcony.player)ReleaseRetainedBody();
    const bool disguise=settings.autoFirstPerson&&view==NativeCameraAction::View::FirstPerson&&Disguise(player);
    const bool action=settings.actionView&&view==NativeCameraAction::View::NativeAction;
    Vec3 engineEye{};
    if(NativeActionJournal::enabled&&(action||actionTraceUntil))
        std::memcpy(&engineEye,reinterpret_cast<void*>(nativeStack+0x18),sizeof(engineEye));
    const auto trace=[&](const char* detail,const NativeCamera::Frame* current=nullptr){
        if(!NativeActionJournal::enabled)return;
        const auto now=GetTickCount();
        if(action||sequence.kind!=WorldAction::None)actionTraceUntil=now+750;
        if(!actionTraceUntil||static_cast<LONG>(now-actionTraceUntil)>0)return;
        static DWORD logged=0;static unsigned lastMode=99;static WorldSequence lastSequence;static const char* lastDetail=nullptr;
        if(mode==lastMode&&sequence==lastSequence&&detail==lastDetail&&now-logged<25)return;
        logged=now;lastMode=mode;lastSequence=sequence;lastDetail=detail;
        auto event=ActionState(player,sequence,"camera",detail);
        event.source=source;event.sourceTable=vt>=image?vt-image:0;event.render=render;event.eye=eye;
        event.native=engineEye;
        NativeBody::EyeAnchor anchor;
        const bool actionAnchor=current&&current->firstPersonAction&&worldCamera.actionEyeTick&&worldCamera.sequence==sequence;
        if(actionAnchor)anchor=worldCamera.actionAnchor;
        if(actionAnchor||NativeBody::ReadEyeAnchor(image,player,[](auto at,auto& value){return Read(at,value);},anchor,settings.unitsPerMetre)){
            event.eyes=anchor.eyeWorld;event.flags=(anchor.animated?1u:0u)|(anchor.eyes?2u:0u);
            if(actionAnchor&&worldCamera.reusedBalconyEyes)event.flags|=8u;
        }
        if(current){event.tracked=current->headCenter;event.pair=current->pair;event.flags|=current->firstPersonAction?4u:0u;}
        NativeActionJournal::Record(event);
    };
    if(view==NativeCameraAction::View::Invalid||(!action&&view==NativeCameraAction::View::NativeAction)) {
        trace("native mode rejected");
        bodyFollow.Disarm();actionTracking.Reset();VRBridge::SetMovementYaw(0,0);pair.valid=false;NativeHands::Suspend();return;
    }
    unsigned char keyhole=0;
    if(action&&keyholeVerified.load()&&Read(player+0x140E,keyhole)&&
       NativeCameraAction::NativePanel(mode,keyhole)) {
        // Do not split the native screen-space keyhole aperture across two
        // eye projections. OnFrame's validated action fallback publishes the
        // untouched completed native frame identically to both eyes.
        bodyFollow.Disarm();actionTracking.Reset();VRBridge::SetMovementYaw(0,0);
        pair.valid=false;NativeHands::Suspend();NativeVisibility::SetActive(0,false);
        renderCamera=0;SaveFrame({});++keyholePanelRequests;return;
    }
    // A forced camera may use a source subclass unknown to this retail hook.
    // Its complete native image is still allowed by ActionViewActive(), but
    // no unverified geometry layout is used for tracked stereo here.
    const bool nightvision=mode==1&&view==NativeCameraAction::View::FirstPerson&&ownedNightvision;
    if(vt!=NativeProfile::Address(image,kSourceVtableRva)&&vt!=NativeProfile::Address(image,0x312608)&&!nightvision&&
       sequence.kind==WorldAction::None) {
        trace("unsupported native camera source");
        bodyFollow.Disarm();VRBridge::SetMovementYaw(0,0);pair.valid=false;NativeHands::Suspend();
        NativeVisibility::SetActive(0,false);renderCamera=0;SaveFrame({});return;
    }
    if(settings.autoFirstPerson&&view==NativeCameraAction::View::ThirdPerson) {
        trace("native third-person mode");
        bodyFollow.Disarm();VRBridge::SetMovementYaw(0,0);
        unsigned forced=0;
        if(Read(player+0x1405,forced)&&forced==0) {
            NativeVisibility::SetActive(player,true);
            using Toggle=void(__thiscall*)(void*,bool);
            reinterpret_cast<Toggle>(NativeProfile::Address(image,kToggleRva))(reinterpret_cast<void*>(player),true);
            ++fpRequests;
            WriteLog("Native player camera switched to first person.");
        }
        // The pose on this call was computed by the previous camera mode.
        pair.valid=false;return;
    }
    if(mode!=1&&!action&&!disguise){bodyFollow.Disarm();VRBridge::SetMovementYaw(0,0);pair.valid=false;NativeHands::Suspend();return;}
    const auto already=NativeCamera::CurrentFrame();
    CameraPose base;
    std::memcpy(&base.basis,reinterpret_cast<void*>(nativeStack+0x34),sizeof(Basis));
    std::memcpy(&base.position,reinterpret_cast<void*>(nativeStack+0x18),sizeof(Vec3));
    if(!ValidatePose(base)){
        if(sequence.kind==WorldAction::None){++rejected;return;}
        // The final animation eye comes from the player's body. A
        // transitional native observer matrix is not needed to build it.
        base={};
    }
    if(!action&&settings.levelHorizon&&!LevelBasis(base)){++rejected;return;}
    if(!VRBridge::Ready()){bodyFollow.Disarm();VRBridge::SetMovementYaw(0,0);referenceValid=false;pair.valid=false;NativeHands::Suspend();return;}
    float offset[3],fov[4];
    if(!VRBridge::EyeConfig(eye,offset,fov)||!ValidFov(fov))return;
    if(settings.sameFrameStereo)for(float& axis:offset)axis=0;
    for(float& side:fov)side*=settings.renderFovScale;
    const DWORD now=GetTickCount();const LONG ack=VRBridge::RecenterAck();
    CameraPose currentBody;Vec3 rootDelta;
    const bool currentBodyValid=!action&&NativeBody::WorldRoot(player,[](auto at,auto& value){return Read(at,value);},currentBody);
    if(!action&&pair.valid&&pair.bodyValid&&currentBodyValid&&
       !NativeCameraRootMotion::Delta(pair.body.position,currentBody.position,settings.unitsPerMetre,rootDelta)) {
        pair.valid=false;++rootMotionResets;
    }
    unsigned char dialog=0;if(settings.dialogView&&!Read(player+0x414,dialog))return;
    const bool assembly=action&&sequence.kind==WorldAction::None&&Assembly(player);
    if(!pair.valid||pair.source!=source||pair.player!=player||pair.recenter!=ack||pair.actionView!=action||pair.dialog!=(dialog==1)||pair.assembly!=assembly||pair.disguise!=disguise||pair.sequence!=sequence||pair.mode!=mode||now-pair.tick>100||(eye==0&&!already.cameraApplied)) {
        auto tracking=VRBridge::HeadPose();
        // A contended IPC read does not revoke a coherent, still-fresh pair.
        // Keep its ORIGINAL sensor tick; explicit loss/invalid poses never
        // enter this fallback, and recenter/owner changes cannot reuse it.
        if(!tracking.valid&&tracking.busy&&pair.valid&&pair.source==source&&pair.player==player&&pair.recenter==ack&&pair.actionView==action&&pair.mode==mode&&
           pair.head.valid&&static_cast<LONG>(now-pair.head.tick)>=0&&now-pair.head.tick<=100)
            tracking=pair.head;
        if(!tracking.valid||VRBridge::RecenterAck()!=ack){trace("tracking unavailable");bodyFollow.Disarm();VRBridge::SetMovementYaw(0,0);pair.valid=false;NativeHands::Suspend();return;}
        pair.valid=true;pair.source=source;pair.player=player;pair.tick=now;pair.recenter=ack;
        pair.actionView=action;pair.dialog=dialog==1;pair.assembly=assembly;pair.disguise=disguise;pair.sequence=sequence;
        pair.mode=mode;pair.id=nextPair++;pair.center=base;pair.head=tracking;
        NativeBody::EyeAnchor anchor;
        const auto read=[](auto at,auto& value){return Read(at,value);};
        pair.bodyValid=NativeBody::ReadEyeAnchor(image,player,read,anchor,settings.unitsPerMetre);
        if(pair.bodyValid) {
            pair.body=anchor.root;
            if(action&&dialog==1&&!assembly&&sequence.kind==WorldAction::None) {
                if(!NativeCameraAction::DialogEyes(anchor.root,anchor.eyeWorld,pair.center)){
                    pair.valid=false;return;
                }
                pair.center.position=Add(pair.center.position,NativeBody::ProtectiveHoodClearance(player,anchor,settings.unitsPerMetre,read,
                    settings.protectiveHoodCutout));
                pair.center.position.y+=settings.eyeHeightMetres*settings.unitsPerMetre;
            } else if(action&&sequence.kind==WorldAction::None) {
                bool moved=false;CameraPose observer;
                const bool observed=(assembly||mode==2||mode==3)?NativeCameraAction::SideObserver(base,anchor.eyeWorld,mode,settings.unitsPerMetre,observer,moved):
                    NativeCameraAction::Observer(base,anchor.eyeWorld,mode,settings.unitsPerMetre,
                       settings.actionBackMetres,settings.actionUpMetres,observer,moved);
                if(observed) {
                    pair.center=observer;if(moved)++actionOffsets;
                }
            } else if(!action&&(settings.headBoneAnchor||disguise)) {
                if(disguise){
                    pair.center.basis={Scale(anchor.root.basis.forward,-1.f),anchor.root.basis.up,Scale(anchor.root.basis.right,-1.f)};
                    if(!LevelBasis(pair.center)){pair.valid=false;return;}
                }
                pair.center.position=Add(anchor.eyeWorld,NativeBody::ProtectiveHoodClearance(player,anchor,settings.unitsPerMetre,read,
                    settings.protectiveHoodCutout));
                animatedEyeHeight=stableEyeHeight=anchor.eyeLocal.y;
                pair.center.position.y+=settings.eyeHeightMetres*settings.unitsPerMetre;
                ++headAnchors;
                if(anchor.eyes)++eyeAnchors;
            }
        }else if(disguise){pair.valid=false;return;}
    }
    Quat head{pair.head.orientation[0],pair.head.orientation[1],pair.head.orientation[2],pair.head.orientation[3]};
    Vec3 position{pair.head.position[0],pair.head.position[1],pair.head.position[2]};
    const bool firstPersonDialog=action&&dialog==1&&!assembly&&pair.bodyValid&&sequence.kind==WorldAction::None;
    if((!action||firstPersonDialog)&&(!referenceValid||referenceAck!=ack||referencePlayer!=player)) {
        if(!MakeYawReference(head,referenceOrientation))return;
        referencePosition=position;referenceAck=ack;referencePlayer=player;referenceValid=true;
        bodyFollow={};worldCamera.dialogueActive=false;
    }
    const bool leavingDialogue=!action&&worldCamera.dialogueActive;
    if(!firstPersonDialog)worldCamera.dialogueActive=false;
    CameraPose center=pair.center;
    const bool worldAction=action&&sequence.kind!=WorldAction::None;
    Vec3 actionRoot;
    bool firstPersonAction=worldAction&&WorldEyes(player,sequence,ack,center,actionRoot);
    if(firstPersonAction){
        worldCamera.actionCenter=center;worldCamera.actionRoot=actionRoot;
        worldCamera.actionEyeTick=now;worldCamera.actionRecenter=ack;
    }else if(worldAction&&worldCamera.player==player&&worldCamera.sequence==sequence&&worldCamera.actionEyeTick&&
             worldCamera.actionRecenter==ack&&now-worldCamera.actionEyeTick<=110){
        center=worldCamera.actionCenter;actionRoot=worldCamera.actionRoot;firstPersonAction=true;
    }
    if(worldAction&&!firstPersonAction){
        trace("body eyes unavailable");
        pair.valid=false;NativeHands::Suspend();return;
    }
    Quat relative;Vec3 displacement;
    if(action) {
        runningBob.Reset();runningBobActive=false;runningBobCorrectionMetres=0;
        bodyFollow.Disarm();bodyYawCommand=0;VRBridge::SetMovementYaw(0,0);NativeVisibility::SetActive(0,false);
        if(!firstPersonDialog)NativeHands::Suspend();
        if(dialog)++dialogFrames;
        if(assembly)++assemblyFrames;
        if(firstPersonDialog){
            if(!RelativeTrackingPose(head,position,referenceOrientation,referencePosition,relative,displacement))return;
            if(!worldCamera.dialogueActive){
                const bool handoff=worldCamera.gameplayBaseValid&&worldCamera.lastViewPlayer==player&&
                    worldCamera.lastRecenter==ack&&now-worldCamera.lastViewTick<=160;
                worldCamera.dialogueBasis=handoff?worldCamera.gameplayBase.basis:center.basis;
                worldCamera.dialogueHeading=0.f;
                worldCamera.dialogueEntryOffset={};
                if(handoff){
                    const auto delta=Subtract(worldCamera.gameplayBase.position,center.position);
                    const float limit=.38f*settings.unitsPerMetre;
                    if(Dot(delta,delta)<limit*limit)worldCamera.dialogueEntryOffset=delta;
                }
                worldCamera.dialogueTick=now;worldCamera.dialogueActive=true;
            }
            relative=NativeCameraAction::LevelDialogueGaze(relative,worldCamera.dialogueHeading);
        }else{
            const unsigned trackingMode=firstPersonAction?16u+static_cast<unsigned>(sequence.kind):mode+(assembly?8u:0u);
            if(!actionTracking.Apply(player,static_cast<std::uint32_t>(ack),trackingMode,
                                     head,position,relative,displacement,sequence.object,firstPersonAction))return;
        }
        if(firstPersonAction){
            relative=NativeCameraAction::LimitLook(relative,actionTracking.dialogHeading,WorldLookLimits(sequence.kind));
            displacement={};
        }
    } else {
        actionTracking.Reset();
        if(!RelativeTrackingPose(head,position,referenceOrientation,referencePosition,relative,displacement))return;
    }
    const float length=std::sqrt(Dot(displacement,displacement));
    const float maxLean=action||disguise?0.f:settings.maxLeanMetres;
    // The camera can peek sideways from the native eye anchor. Its height
    // and depth still come from the native stance and the head rotation.
    displacement={std::clamp(displacement.x,-maxLean,maxLean),0.f,0.f};
    unclampedHeadLean=length;
    CameraPose posed;
    CameraPose trackedCenter;
    Vec3 bodyLean{};
    if(!action) {
        Vec3 protectiveHoodForward{};
        // Pair-local eye/head calibration remains frozen, but the actual
        // player body advances between these two native simulation frames.
        // Apply the SAME current-root delta to camera and hand target base.
        rootDelta={};
        if(pair.bodyValid&&currentBodyValid&&
           NativeCameraRootMotion::Delta(pair.body.position,currentBody.position,settings.unitsPerMetre,rootDelta)&&
           NativeCameraRootMotion::Follow(center,rootDelta,center)) {
            if(Dot(rootDelta,rootDelta)>.000001f)++rootMotionFrames;
        }
        rootMotionX=rootDelta.x/settings.unitsPerMetre;rootMotionY=rootDelta.y/settings.unitsPerMetre;rootMotionZ=rootDelta.z/settings.unitsPerMetre;
        if(settings.headBoneAnchor||disguise) {
            NativeBody::EyeAnchor liveAnchor;
            if(NativeBody::ReadEyeAnchor(image,player,[](auto at,auto& value){return Read(at,value);},liveAnchor,settings.unitsPerMetre)) {
                worldCamera.lastEyeLocal=liveAnchor.eyeLocal;worldCamera.eyeOwner=player;
                center.position=liveAnchor.eyeWorld;
                const auto read=[](auto at,auto& value){return Read(at,value);};
                center.position=Add(center.position,NativeBody::ProtectiveHoodClearance(player,liveAnchor,settings.unitsPerMetre,
                    read,settings.protectiveHoodCutout));
                if(NativeBody::ProtectiveHood(player,read)){
                    if(settings.protectiveHoodCutout&&!liveAnchor.eyes)protectiveHoodForward=NativeBody::FaceForward(liveAnchor);
                }
                center.position.y+=settings.eyeHeightMetres*settings.unitsPerMetre;
                animatedEyeHeight=stableEyeHeight=liveAnchor.eyeLocal.y;
                std::uintptr_t geometry=0;std::uint32_t primitive=0,actor=0,requested=0,movement=0;unsigned char nativeAction=1;
                const bool eligible=runningBobVerified&&heightStanceVerified&&!disguise&&liveAnchor.animated&&liveAnchor.eyes&&
                    Read(player+8,geometry)&&Read(geometry+0x68,primitive)&&
                    Read(player+0x47C,actor)&&Read(player+0xBB6,requested)&&Read(player+0xBAE,movement)&&
                    Read(player+0x13F9,nativeAction)&&!nativeAction&&!(actor&0x1800u)&&liveAnchor.root.basis.up.y>.97f;
                const auto stance=NativeCameraHeight::Stance(actor,requested,movement);
                const NativeCameraRunningBob::Sample sample={player,primitive,now,stance,
                    liveAnchor.root.position,liveAnchor.eyeLocal,settings.unitsPerMetre,eligible,NativeCameraRunningBob::Running(actor)};
                const auto correction=runningBob.Apply(sample,settings.runningBobSmoothingMs,settings.runningBobMaximumMetres);
                center.position=Add(center.position,NativeBody::Transform(liveAnchor.root.basis,correction));
                stableEyeHeight=liveAnchor.eyeLocal.y+correction.y;
                runningBobActive=runningBob.active;runningBobCorrectionMetres=correction.y/settings.unitsPerMetre;
                runningBobFrames=runningBob.frames;runningBobResets=runningBob.resets;
            }
        }
        DWORD foregroundPid=0;GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
        float rightStick=0;NativeHands::ReadRightStick(rightStick);
        NativeBodyFollow::Sample follow;
        follow.player=player;follow.recenter=static_cast<std::uint32_t>(ack);follow.tick=now;
        follow.native=center.basis;follow.relativeHead=relative;follow.valid=pair.bodyValid;
        follow.armed=foregroundPid==GetCurrentProcessId();follow.manual=std::fabs(rightStick)>settings.manualTurnDeadzone;
        follow.enabled=settings.bodyYawFollow&&!disguise;
        const auto heading=bodyFollow.Tick(follow);
        bodyYawConsumed=heading.consumed;bodyYawError=heading.error;bodyYawCommand=heading.turn;
        NativeBodyFollow::Compensate(center.basis,heading.consumed);
        if(worldCamera.lastViewPlayer==player&&worldCamera.lastRecenter==ack){
            if(leavingDialogue){
                using NativeCameraAction::AuthoredHeading;
                worldCamera.releaseYaw=std::remainder(AuthoredHeading::Yaw(worldCamera.dialogueBasis.forward)-
                    AuthoredHeading::Yaw(center.basis.forward),2.f*NativeCameraAction::Pi);
                worldCamera.releaseHeight=0.f;worldCamera.releaseTick=now;
            }else if(worldCamera.lastOwned&&now-worldCamera.lastOwned<=1600&&!worldCamera.releaseTick){
                CameraPose gameplay;
                if(Compose(center,relative,{}, {},settings.unitsPerMetre,gameplay)){
                    using NativeCameraAction::AuthoredHeading;
                    worldCamera.releaseYaw=std::remainder(AuthoredHeading::Yaw(worldCamera.lastDirection)-
                        AuthoredHeading::Yaw(gameplay.basis.forward),2.f*NativeCameraAction::Pi);
                    const float limit=.065f*settings.unitsPerMetre;
                    worldCamera.releaseHeight=std::clamp(worldCamera.lastHeight-center.position.y,-limit,limit);
                    worldCamera.releaseTick=now;
                }
            }
            constexpr unsigned releaseMs=300;
            const auto age=now-worldCamera.releaseTick;
            if(worldCamera.releaseTick&&age<releaseMs){
                const float blend=1.f-static_cast<float>(age)/releaseMs;
                const float weight=blend*blend*(3.f-2.f*blend);
                const float angle=worldCamera.releaseYaw*weight;
                const Quat turn{0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
                center.basis={Rotate(turn,center.basis.forward),Rotate(turn,center.basis.up),Rotate(turn,center.basis.right)};
                center.position.y+=worldCamera.releaseHeight*weight;
            }
        }else worldCamera.releaseTick=0;
        center.position=Add(center.position,Scale(center.basis.forward,settings.eyeForwardMetres*settings.unitsPerMetre));
        if(!Compose(center,relative,displacement,{0,0,0},settings.unitsPerMetre,trackedCenter)){++rejected;return;}
        if(pair.bodyValid) {
            Vec3 forward=trackedCenter.basis.forward;forward.y=0;
            const Vec3 nativeForward=Scale(pair.body.basis.forward,-1.f);
            const Vec3 nativeRight=Scale(pair.body.basis.right,-1.f);
            if(Dot(forward,forward)>.001f)
                VRBridge::SetMovementYaw(std::atan2(Dot(forward,nativeRight),Dot(forward,nativeForward)),heading.turn);
        } else VRBridge::SetMovementYaw(0,0);
        worldCamera.gameplayBase=center;worldCamera.gameplayBaseValid=true;
        if(disguise)NativeHands::Suspend();
        else{
            const auto motion=Subtract(trackedCenter.position,center.position);
            auto clearance=NeckArc(trackedCenter.basis,center.basis.right,settings.unitsPerMetre,motion);
            if(Dot(protectiveHoodForward,protectiveHoodForward)>.5f)
                clearance=NativeBody::ProtectiveHoodNeckArc(trackedCenter.basis,protectiveHoodForward,
                    settings.unitsPerMetre,motion,clearance);
            const auto eyeTravel=Add(motion,clearance);
            const float contactThreshold=.004f*settings.unitsPerMetre;
            float fraction=1.f;
            const bool peeking=Dot(motion,motion)>contactThreshold*contactThreshold;
            if(peeking){
                const auto nearPlane=std::max(1.f,settings.nearMetres*settings.unitsPerMetre);
                const float eyeSpacing=.05f*settings.unitsPerMetre;
                float horizontal=std::max(fov[0],fov[1]),vertical=std::max(fov[2],fov[3]);
                float otherOffset[3],otherFov[4];
                if(VRBridge::EyeConfig(1-eye,otherOffset,otherFov)&&ValidFov(otherFov)){
                    horizontal=std::max(horizontal,std::max(otherFov[0],otherFov[1])*settings.renderFovScale);
                    vertical=std::max(vertical,std::max(otherFov[2],otherFov[3])*settings.renderFovScale);
                }
                const NativeHeadContact::Volume volume={trackedCenter.basis,nearPlane,
                    nearPlane*horizontal+eyeSpacing,nearPlane*vertical};
                auto& certificate=worldCamera.leanCertificate;
                const auto recenter=static_cast<std::uint32_t>(ack);
                // A stereo pair freezes the sensor sample. The right eye
                // can still have a new native root and different wall clearance.
                if(certificate.Reusable(player,source,recenter,now,center.position,eyeTravel,volume,settings.unitsPerMetre)){
                    fraction=certificate.fraction;
                }else if(NativeReticleTrace::ConstrainHead(player,center.position,eyeTravel,volume,settings.unitsPerMetre,fraction)){
                    certificate={player,source,recenter,now,center.position,eyeTravel,volume,fraction};
                    ++headLeanSweeps;if(fraction<.999f)++headLeanContacts;
                }else{
                    certificate={};
                    fraction=0.f;
                    ++headLeanUnavailable;
                }
            }else worldCamera.leanCertificate={};
            displacement=Scale(displacement,fraction);
            bodyLean=Scale(motion,fraction);
            // Locate the tracking space at the certified eye translation.
            // Synthetic neck clearance belongs to the camera alone, so
            // looking down does not move the controller in the world.
            const auto controllerOrigin=Add(center.position,bodyLean);
            if(peeking)clearance=Scale(clearance,fraction);
            trackedCenter.position=Add(controllerOrigin,clearance);
            if(VRBridge::RecenterAck()!=ack){pair.valid=false;NativeHands::Suspend();return;}
            NativeHands::Apply(player,center,trackedCenter,referenceOrientation,static_cast<std::uint32_t>(ack),&position,pair.id,
                false,&controllerOrigin);
            center.position=Add(center.position,clearance);
            if(VRBridge::RecenterAck()==ack)
                NativeScope::RememberGameplayView(player,trackedCenter,pair.head.orientation,ack,pair.head.tick);
        }
    } else if(firstPersonDialog){
        center.basis=worldCamera.dialogueBasis;
        const float blend=1.f-std::min((now-worldCamera.dialogueTick)/190.f,1.f);
        center.position=Add(center.position,Scale(worldCamera.dialogueEntryOffset,blend*blend*(3.f-2.f*blend)));
        if(!Compose(center,relative,displacement,{},settings.unitsPerMetre,trackedCenter)){NativeHands::Suspend();++rejected;return;}
        const auto controllerOrigin=trackedCenter.position;
        const auto clearance=NeckArc(trackedCenter.basis,center.basis.right,settings.unitsPerMetre,
                                    Subtract(trackedCenter.position,center.position));
        trackedCenter.position=Add(trackedCenter.position,clearance);
        NativeHands::Apply(player,center,trackedCenter,referenceOrientation,static_cast<std::uint32_t>(ack),&position,pair.id,
            true,&controllerOrigin);
        center.position=Add(center.position,clearance);
    } else if(firstPersonAction){
        if(!Compose(center,relative,{},{},settings.unitsPerMetre,trackedCenter)){++rejected;return;}
        if(sequence.kind==WorldAction::Finisher)ClearFinisherView(player,actionRoot,sequence,center);
        else if(sequence.kind==WorldAction::Lockpick)ClearActionView(player,actionRoot,center);
        else center.position=Add(center.position,NeckArc(trackedCenter.basis,center.basis.right,settings.unitsPerMetre));
        trackedCenter.position=center.position;
    }
    if(!Compose(center,relative,displacement,{offset[0],offset[1],offset[2]},settings.unitsPerMetre,posed)){++rejected;return;}
    headLeanX=displacement.x;headLeanY=displacement.y;headLeanZ=displacement.z;
    if(!action||firstPersonAction||firstPersonDialog){
        if(action)worldCamera.gameplayBaseValid=false;
        worldCamera.lastDirection=posed.basis.forward;
        worldCamera.lastHeight=trackedCenter.position.y;
        worldCamera.lastViewPlayer=player;
        worldCamera.lastViewTick=now;
        worldCamera.lastRecenter=ack;
        if(!action){
            if(worldCamera.sequence.kind!=WorldAction::Balcony||now-worldCamera.releaseTick>260)worldCamera.lastOwned=0;
            worldCamera.heading.Reset();
            worldCamera.eyes.Reset();
        }
        else worldCamera.releaseTick=0;
    }
    std::memcpy(reinterpret_cast<void*>(nativeStack+0x34),&posed.basis,sizeof(Basis));
    std::memcpy(reinterpret_cast<void*>(nativeStack+0x18),&posed.position,sizeof(Vec3));
    const bool sameRender=renderCamera==render;
    renderCamera=render;
    NativeCamera::Frame next;
    next.cameraApplied=true;next.eye=eye;next.pair=pair.id;next.tracking=pair.head;
    next.actionView=action;
    next.firstPersonDialog=firstPersonDialog;
    next.firstPersonAction=firstPersonAction;
    next.projectionApplied=already.projectionApplied&&already.pair==pair.id&&sameRender;
    next.eyePose=posed;
    next.headCenter=trackedCenter.position;next.headCenterValid=!action||firstPersonDialog||firstPersonAction;
    next.bodyLean=bodyLean;
    if(next.projectionApplied)std::memcpy(next.projection,already.projection,sizeof(next.projection));
    std::memcpy(next.fov,fov,sizeof(fov));SaveFrame(next);++applied;
    trace(firstPersonAction?"body eyes applied":firstPersonDialog?"dialog eyes applied":action?"native observer applied":"regular eyes applied",&next);
    if(action){++actionFrames;if(mode==0)++keyholeFrames;}
    if(nightvision)++nightvisionFrames;
    NativeVisibility::SetActive(player,!action||firstPersonDialog||firstPersonAction);
}

namespace NativeCamera {
bool Install(Settings value,Log log) {
    settings=value;logger=log;image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    cinematicVerified=NativeCinematic::Signatures(image,[](std::uintptr_t at,auto& item){return Read(at,item);});
    // Interpret +140E only on the verified retail keyhole begin/end path.
    // Failure keeps ordinary stereo operational but does not admit mode0.
    const unsigned char keyholeBegin[]={0x83,0xEC,0x14,0x56,0x8B,0xF1,0x8B,0x46,4,0xC7,0x40,0x58,0xAA,0x61,0x9C,0x3F};
    const unsigned char keyholeSet[]={0xC6,0x86,0x0E,0x14,0,0,1,0x5E,0x83,0xC4,0x14,0xC3};
    const unsigned char keyholeClear[]={0xC6,0x80,0x0E,0x14,0,0,0,0x5E,0x59,0xC3};
    keyholeVerified=Matching(0xF2730,keyholeBegin,sizeof(keyholeBegin))&&
        Matching(0xF2868,keyholeSet,sizeof(keyholeSet))&&Matching(0xF294C,keyholeClear,sizeof(keyholeClear));
    // Verify both native action starts, including their different lease flags.
    constexpr unsigned char bodyDisguise[]={0x39,0x99,0x13,0x14,0,0,0x88,0x99,0xF4,0x13,0,0};
    constexpr unsigned char clothesDisguise[]={0x88,0x99,0x70,0x13,0,0,0x8B,0x4E,8};
    disguiseVerified=Matching(0x13B40A,bodyDisguise,sizeof(bodyDisguise))&&
        Matching(0x13B64A,clothesDisguise,sizeof(clothesDisguise));
    const unsigned char assemblyCtor[]={0x89,0x56,0x1C,0xC7,6,0x0C,0x46,0x72,0,0xC7,0x46,0x30,0,0,0,0};
    const unsigned char assemblyActive[]={0x88,0x99,9,0x14,0,0,0x8B,0x4E,0x10,0x8B,0x11,0x53,0xFF,0x92,0xFC,1,0,0};
    const unsigned char assemblyUnpack[]={0x8B,0x88,0x5C,0x14,0,0,0x89,0x4E,0x18};
    const unsigned char assemblyPack[]={0x8B,0x88,0x60,0x14,0,0,0x89,0x4E,0x18};
    assemblyVerified=Matching(0x13D85D,assemblyCtor,sizeof(assemblyCtor))&&Matching(0x13D8DE,assemblyActive,sizeof(assemblyActive))&&
        Matching(0x13DA3B,assemblyUnpack,sizeof(assemblyUnpack))&&Matching(0x13D983,assemblyPack,sizeof(assemblyPack));
    const unsigned char fpController[]={0xC7,6,0,7,0x72,0,0x8B,0xC6,0x5E};
    const unsigned char nvgClass[]={0xC7,6,0x28,0x0A,0x72,0};
    const unsigned char nvgOwner[]={0x8B,0x46,4,0x89,0x87,0x92,1,0,0};
    const unsigned char nvgActive[]={0xC6,0x86,0xC3,1,0,0,1};
    const unsigned char fpPlayer[]={0x8B,0x41,0x50,0x85,0xC0,0x75,1,0xC3,0x8B,0x40,0x3C};
    const unsigned char resolve[]={0x8B,0x49,4,0xE9,0xC8,0x5B,0,0};
    nightvisionVerified=Matching(0xEE63A,fpController,sizeof(fpController))&&Matching(0xF02D3,nvgClass,sizeof(nvgClass))&&
        Matching(0xEE41A,nvgOwner,sizeof(nvgOwner))&&Matching(0xEE391,nvgActive,sizeof(nvgActive))&&
        Matching(0xEA900,fpPlayer,sizeof(fpPlayer))&&Matching(0x299A0,resolve,sizeof(resolve));
    WriteLog(assemblyVerified?"Native sniper pack/unpack observer verified: exact current action owner and active sequence; hands remain native during assembly.":
        "Native sniper assembly signatures differ; no assembly-camera override.");
    WriteLog(nightvisionVerified?"Native nightvision source verified: owned active first-person controller retains tracked eyes and original body/hands.":
        "Native nightvision signatures differ; unowned subclass cameras remain native.");
    const unsigned char stanceSignature[]={0xA1,0xDC,0x3D,0x79,0,0x8A,0x50,0x6A,0x84,0xD2,0x8B,0x81,0x7C,4,0,0,
        0x75,0x14,0x8B,0x91,0xB6,0x0B,0,0,0x25,0,4,0,0,0x83,0xE2,0x0A};
    const unsigned char crouchSignature[]={0xF6,0x86,0xAE,0x0B,0,0,0x20,0x75,0x0D,0xF6,0x86,0xB6,0x0B,0,0,5};
    heightStanceVerified=Matching(0x133430,stanceSignature,sizeof(stanceSignature))&&Matching(0x13340A,crouchSignature,sizeof(crouchSignature));
    const unsigned char runningSignature[]={0x8B,0x81,0x7C,4,0,0,0xA9,0x60,0x61,0,0,0x74,0x0D,
        0xA9,0,0,1,0,0x75,6,0xB8,1,0,0,0,0xC3,0x33,0xC0,0xC3};
    std::uintptr_t runningMethod=0;
    runningBobVerified=Matching(0x60940,runningSignature,sizeof(runningSignature))&&
        Read(NativeProfile::Address(image,kPlayerVtableRva+0x364),runningMethod)&&runningMethod==NativeProfile::Address(image,0x60940);
    WriteLog(keyholeVerified?"Native keyhole camera verified: player+140E authorizes its mode0 view; ordinary zero modes remain rejected.":
        "Native keyhole signatures differ; mode0 camera remains rejected.");
    const unsigned char poseSignature[]={0x8B,0x55,0,0x57,0x8D,0x44,0x24,0x18,0x50,0x8D,0x4C,0x24,0x38,0x51,0x8B,0xCD,0xFF,0x52,0x40,0x8B,0x4E,4,0x8B,0x11,0x8D,0x44,0x24,0x18,0x50,0x8D,0x44,0x24,0x38,0x50,0xFF,0x52,0x3C};
    const unsigned char spaceSignature[]={0x51,0x53,0x55,0x56,0x8B,0xF1,0x57,0x8B,0x7C,0x24,0x18,0x8B,7};
    const unsigned char projectionSignature[]={0x83,0xEC,0x14,0x8B,0x44,0x24,0x20,0x8B,0x10,0x53,0x56,0x8B,0xF1};
    const unsigned char toggleSignature[]={0x8A,0x44,0x24,4,0x84,0xC0,0x56,0x8B,0xF1};
    if(!Matching(0xC1920,poseSignature,sizeof(poseSignature))||!Matching(kSpaceRva,spaceSignature,sizeof(spaceSignature))||
       !Matching(kProjectionRva,projectionSignature,sizeof(projectionSignature))||!Matching(kToggleRva,toggleSignature,sizeof(toggleSignature))) {
        WriteLog("Native camera signatures differ; no camera hooks installed.");return false;
    }
    void* targets[]={reinterpret_cast<void*>(NativeProfile::Address(image,kPoseRva)),reinterpret_cast<void*>(NativeProfile::Address(image,kSpaceRva)),reinterpret_cast<void*>(NativeProfile::Address(image,kProjectionRva))};
    void* hooks[]={reinterpret_cast<void*>(&PoseHook),reinterpret_cast<void*>(&CopyHook),reinterpret_cast<void*>(&ProjectionHook)};
    void** originals[]={&ContractsCameraTrampoline,reinterpret_cast<void**>(&originalCopy),reinterpret_cast<void**>(&originalProjection)};
    unsigned created=0;
    for(;created<3;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool ok=created==3;
    if(ok)for(unsigned i=0;i<3;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){ok=false;break;}
    if(ok)ok=MH_ApplyQueued()==MH_OK;
    if(!ok){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}WriteLog("Native camera hook installation failed.");return false;}
    installed=true;InstallBalconyHooks();
    WriteLog("Native pose, CameraSpace and engine projection hooks installed; memory probing disabled.");return true;
}
Frame CurrentFrame() {
    AcquireSRWLockShared(&frameLock);auto result=frame;ReleaseSRWLockShared(&frameLock);return result;
}
void Published(){published=true;}
bool PrepareRenderPair(RenderPair& output){
    const auto left=CurrentFrame();
    if(!renderCamera||left.eye||!left.cameraApplied||!left.tracking.valid||
       left.actionView||!left.headCenterValid||playerMode.load()!=1||
       !VRBridge::Ready()||InputContext()!=VRIPC::kInputGame||CinematicActive()||PanelActive())return false;
    float leftOffset[3]{},rightOffset[3]{},leftFov[4]{};
    Frame right=left;
    if(!VRBridge::EyeConfig(0,leftOffset,leftFov)||!VRBridge::EyeConfig(1,rightOffset,right.fov))return false;
    for(float& side:right.fov)side*=settings.renderFovScale;
    if(!ValidFov(right.fov))return false;
    const Vec3 delta{rightOffset[0]-leftOffset[0],rightOffset[1]-leftOffset[1],rightOffset[2]-leftOffset[2]};
    right.eyePose.position=Add(left.eyePose.position,Scale(MapTracking(left.eyePose.basis,delta),settings.unitsPerMetre));
    if(!ValidatePose(right.eyePose))return false;
    right.eye=1;right.projectionApplied=false;
    output={renderCamera,left,right};return true;
}
bool EyePublished(const RenderPair& candidate,unsigned expected){
    const auto current=CurrentFrame();
    return published&&renderCamera==candidate.camera&&current.cameraApplied&&current.projectionApplied&&
        current.eye==expected&&current.pair==candidate.left.pair;
}
void BeginRightEye(const RenderPair& candidate){
    leftEyeReplayPosition=candidate.left.eyePose.position;rightEyeReplay=true;
    renderCamera=candidate.camera;SaveFrame(candidate.right);
}
void EndRenderPair(){
    rightEyeReplay=false;eye=0;pair.valid=false;
    if(renderCamera)Boundary();
}
void Boundary() {
    NativeVisibility::SetActive(0,false);
    const auto previous=CurrentFrame();
    if(settings.sameFrameStereo){eye=0;pair.valid=false;}
    else if(published&&previous.cameraApplied&&previous.projectionApplied)eye=1-previous.eye;
    else if(!previous.cameraApplied){eye=0;pair.valid=false;}
    published=false;renderCamera=0;SaveFrame({});
    if(!VRBridge::Ready()){pair.valid=false;referenceValid=false;actionTracking.Reset();eye=0;}
    if(!previous.cameraApplied||!VRBridge::Ready()){runningBob.Reset();runningBobActive=false;runningBobCorrectionMetres=0;}
    if(!previous.cameraApplied||!VRBridge::Ready())NativeHands::Suspend(VRBridge::Ready()&&NativeScope::Active());
    if(!previous.cameraApplied||!VRBridge::Ready()){bodyFollow.Disarm();bodyYawCommand=0;VRBridge::SetMovementYaw(0,0);}
    for(auto& space:spaces)space={};
    ++generation;
}
Stats Snapshot() {
    Stats s;
    s.installed=installed.load();s.calls=calls.load();s.applied=applied.load();s.projections=projections.load();s.clipUpdates=clipUpdates.load();
    s.firstPersonRequests=fpRequests.load();s.rejected=rejected.load();s.headAnchors=headAnchors.load();s.eyeAnchors=eyeAnchors.load();s.source=lastSource.load();s.sourceVtable=lastVtable.load();
    s.renderCamera=lastRender.load();s.player=lastPlayer.load();s.playerMode=playerMode.load();s.gameplayTick=gameplayTick.load();
    s.headLeanMetres[0]=headLeanX;s.headLeanMetres[1]=headLeanY;s.headLeanMetres[2]=headLeanZ;s.unclampedHeadLeanMetres=unclampedHeadLean;
    s.headLeanSweeps=headLeanSweeps;s.headLeanContacts=headLeanContacts;s.headLeanUnavailable=headLeanUnavailable;
    s.bodyYawConsumed=bodyYawConsumed;s.bodyYawError=bodyYawError;s.bodyYawCommand=bodyYawCommand;
    s.actionFrames=actionFrames;s.actionOffsets=actionOffsets;s.keyholeVerified=keyholeVerified;s.keyholeFrames=keyholeFrames;
    s.keyholePanelRequests=keyholePanelRequests;s.scopePanelRequests=scopePanelRequests;s.dialogFrames=dialogFrames;s.stableHeightFrames=stableHeightFrames;
    s.assemblyVerified=assemblyVerified;s.nightvisionVerified=nightvisionVerified;s.assemblyFrames=assemblyFrames;s.nightvisionFrames=nightvisionFrames;
    s.cinematicVerified=cinematicVerified;s.cinematicFrames=cinematicFrames;
    s.rootMotionFrames=rootMotionFrames;s.rootMotionResets=rootMotionResets;
    s.rootMotionMetres[0]=rootMotionX;s.rootMotionMetres[1]=rootMotionY;s.rootMotionMetres[2]=rootMotionZ;
    s.heightStanceVerified=heightStanceVerified;s.animatedEyeHeight=animatedEyeHeight;s.stableEyeHeight=stableEyeHeight;
    s.runningBobVerified=runningBobVerified;s.runningBobActive=runningBobActive;s.runningBobFrames=runningBobFrames;
    s.runningBobResets=runningBobResets;s.runningBobCorrectionMetres=runningBobCorrectionMetres;
    return s;
}
long InputContext() {
    if(!installed.load())return VRIPC::kInputUnknown;
    std::uintptr_t data=0,osd=0,vt=0;
    if(!Read(NativeProfile::Address(image,kGameDataRva),data)||!Read(data+0x18,osd)||!Read(osd,vt)||
       !NativeMenuState::KnownOsdVtableRva(vt-image))return VRIPC::kInputUnknown;
    unsigned char flags[6]{};
    if(!Read(osd+0xB97,flags))return VRIPC::kInputUnknown;
    return NativeMenuState::DecodeFlags(flags);
}
// Menu backgrounds also contain a real ZHM3Player and a generic ZCAMERA.
// Require the live gameplay OSD; camera calls alone cannot identify a mission.
bool MenuActive(){return InputContext()!=VRIPC::kInputGame;}
bool CinematicActive(){
    if(!installed||!cinematicVerified||!VRBridge::Requested()||!VRBridge::Ready())return false;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto cinematic=NativeCinematic::Capture(image,read);
    if(cinematic!=NativeCinematic::Kind::CutSequence||!settings.actionView||MenuActive())
        return cinematic!=NativeCinematic::Kind::None;
    std::uintptr_t player=0;
    unsigned mode=0;
    if(!Player(player,mode))return true;
    std::uint8_t dialogue=0;
    if(Read(player+0x414,dialogue)&&dialogue==1)return false;
    // Some level prompts start a rendered cutsequence to play 47's own
    // full-body clip. Let its verified player camera own the stereo view.
    const auto sequence=NativeCameraOwned::CaptureWorldSequence(image,player,read);
    return sequence.kind!=WorldAction::Scripted&&sequence.kind!=WorldAction::Finisher;
}
std::uint64_t ScriptedFrames(){
    return cinematicFrames.load(std::memory_order_relaxed)+actionFrames.load(std::memory_order_relaxed);
}
bool ActionViewActive() {
    std::uintptr_t player=0;unsigned mode=0;
    return installed.load()&&settings.actionView&&VRBridge::Requested()&&VRBridge::Ready()&&!MenuActive()&&!CinematicActive()&&
        !NativeScope::PanelActive()&&Player(player,mode)&&CameraView(player,mode,lastSource.load())==NativeCameraAction::View::NativeAction;
}
bool WorldActionOwnsBody(std::uintptr_t owner){
    std::uintptr_t player=0;unsigned mode=0;
    if(!installed.load()||!settings.actionView||!VRBridge::Requested()||!VRBridge::Ready()||MenuActive()||
       CinematicActive()||NativeScope::PanelActive()||!Player(player,mode)||(owner&&owner!=player)||mode>3)return false;
    WorldSequence sequence;
    return CameraView(player,mode,0,nullptr,&sequence,false)==NativeCameraAction::View::NativeAction&&
        sequence.kind!=WorldAction::None;
}
bool AllowsTransitionFrame(const Frame& candidate){
    if(candidate.firstPersonAction||(!balcony.player&&!NativeCameraOwned::scriptedLever.player&&!NativeCameraOwned::scriptedAction.action))return true;
    return !WorldActionOwnsBody();
}
void ReportActionPresentation(const Frame& candidate,const char* route){
    if(!NativeActionJournal::enabled||!actionTraceUntil)return;
    const auto now=GetTickCount();
    if(static_cast<LONG>(now-actionTraceUntil)>0)return;
    const auto sequence=candidate.firstPersonAction?worldCamera.sequence:WorldSequence{};
    const auto kind=static_cast<unsigned>(sequence.kind);
    static DWORD last=0;static const char* lastRoute=nullptr;static unsigned lastAction=0;
    if(now-last<28&&route==lastRoute&&kind==lastAction)return;
    last=now;lastRoute=route;lastAction=kind;
    const auto player=lastPlayer.load();
    if(!player)return;
    auto event=ActionState(player,sequence,"present",route);
    event.eye=candidate.eye;event.render=renderCamera;event.source=lastSource.load();
    event.pair=candidate.pair;event.tracked=candidate.headCenter;
    event.flags=(candidate.cameraApplied?1u:0u)|(candidate.projectionApplied?2u:0u)|(candidate.firstPersonAction?4u:0u);
    NativeActionJournal::Record(event);
}
bool AssemblyViewActive() {
    std::uintptr_t player=0;unsigned mode=0;
    return installed.load()&&settings.actionView&&VRBridge::Requested()&&VRBridge::Ready()&&!MenuActive()&&!CinematicActive()&&
        !NativeScope::PanelActive()&&Player(player,mode)&&mode==1&&Assembly(player);
}
bool DisguiseViewActive() {
    std::uintptr_t player=0;unsigned mode=0;
    return installed&&settings.autoFirstPerson&&Player(player,mode)&&Disguise(player)&&
        CameraView(player,mode)==NativeCameraAction::View::FirstPerson;
}
bool PanelActive() {
    if(!installed||!VRBridge::Requested()||!VRBridge::Ready()||MenuActive())return false;
    if(NativeScope::PanelActive())return true;
    std::uintptr_t player=0;unsigned mode=0;unsigned char keyhole=0;
    return keyholeVerified&&Player(player,mode)&&Read(player+0x140E,keyhole)&&NativeCameraAction::NativePanel(mode,keyhole);
}
bool IsMainSpace(std::uintptr_t space) {
    if(!CurrentFrame().cameraApplied||!space)return false;
    for(const auto& item:spaces)if(!item.inventory&&reinterpret_cast<std::uintptr_t>(item.at)==space&&item.generation==generation)return true;
    return false;
}
}

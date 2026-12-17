#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "native_hands.hpp"
#include "native_hands_math.hpp"
#include "game/weapons/native_two_hand.hpp"
#include "native_hands_pair.hpp"
#include "native_rig.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include "game/interaction/native_interactions.hpp"
#include "game/weapons/native_reload.hpp"
#include "shared/ipc/hands_ipc.hpp"
#include "game/core/native_perf.hpp"
#include <atomic>
#include <chrono>

static_assert(sizeof(void*)==4,"Contracts native hands require x86");
namespace {
using namespace NativeCameraMath;
constexpr std::uintptr_t kGameDataRva=0x393E04,kPlayerVtableRva=0x323D80;
NativeHands::Settings settings;
std::uintptr_t image=0,owner=0;
std::uint32_t lastRecenter=0;
std::atomic<bool> installed{false},connected{false},hostAlive{false};
std::atomic<bool> fresh[2]{};
std::atomic<std::uint64_t> released{0},rejected{0};
std::atomic<std::uint64_t> contactFrames{0},palmContacts{0},itemContacts{0};
std::atomic<float> contactMm{0};
std::atomic<std::uintptr_t> publishedPlayer{0};
HandsIPC::SharedTracking* shared=nullptr;
DWORD openAttempt=0;
Hands::TrackingFrame cachedFrame;
NativeHandsPair::Sample visualSample;
Hands::TrackingFrame publishedTracking;
LONG cachedHost=0;
bool haveCachedFrame=false;
SRWLOCK visualLock=SRWLOCK_INIT;
NativeHands::VisualTargets visualTargets;
struct ContactFrame {
    std::uint64_t pair=0;
    DWORD tick=0,verifiedAt=0;
    std::uintptr_t player=0;
    std::uint32_t recenter=0;
    std::chrono::steady_clock::time_point sampled{};
    std::chrono::steady_clock::time_point lastMotion[2]{};
    unsigned active=0,guided=0;
    bool foregrip=false,valid=false;
    Vec3 anchor{};
    CameraPose input[2]{},requested[2]{},solved[2]{};
    float grip[2]{};
    std::uint32_t item[2]{},body[2]{};
    CameraPose guide[2]{};
    NativeHandContact::Result correction;
} contactFrame;

template<class T> bool Read(std::uintptr_t at,T& value) {
    SIZE_T count=0;
    return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&count)&&count==sizeof(value);
}
void ApplyWorldContact(const CameraPose& base,std::uint64_t pair,std::uint32_t recenter,NativeHands::VisualTargets& targets) {
    if(!settings.worldContact||!NativeReticleTrace::CanConstrainHands())return;
    const unsigned mask=(targets.active[0]?1u:0u)|(targets.active[1]?2u:0u);
    if(!mask)return;
    const auto equipment=NativeInteractions::Snapshot();
    std::uint32_t references[2]{},bodiesHeld[2]{};
    bool carriedAmmo[2]{};
    NativeReload::MagazineHand reload[2]{};
    unsigned guided=0;
    for(unsigned side=0;side<2;++side)if(targets.active[side]){
        const auto slot=targets.player+(side?0x3AC:0x344);
        unsigned char enabled=0;
        if(!Read(slot+0x55,enabled)||!enabled||!Read(slot+0x51,references[side]))references[side]=0;
        if(equipment.player==targets.player){
            if(!references[side]&&equipment.heldAmmo[side]){
                references[side]=equipment.heldAmmo[side];carriedAmmo[side]=true;
            }
            if(equipment.bodyMask&(1u<<side))
                bodiesHeld[side]=NativeInteractions::ContactBodyToIgnore(targets.player,side);
        }
        reload[side]=NativeReload::SupportGrip(targets.player,side);
        if(reload[side].guided&&ValidatePose(reload[side].wrist,.05f))guided|=1u<<side;
    }
    const auto unchanged=[&]{
        if(!pair||pair!=contactFrame.pair||mask!=contactFrame.active||targets.foregrip!=contactFrame.foregrip||
           guided!=contactFrame.guided||targets.player!=contactFrame.player||
           recenter!=contactFrame.recenter||targets.tick!=contactFrame.tick)return false;
        const float epsilon=.00035f*settings.unitsPerMetre;
        const auto samePosition=[&](Vec3 a,Vec3 b){const auto delta=Subtract(a,b);return Dot(delta,delta)<epsilon*epsilon;};
        const auto samePose=[&](const CameraPose& a,const CameraPose& b){
            return samePosition(a.position,b.position)&&Dot(a.basis.right,b.basis.right)>=.999998f&&
                Dot(a.basis.up,b.basis.up)>=.999998f;
        };
        if(!samePosition(base.position,contactFrame.anchor))return false;
        for(unsigned side=0;side<2;++side)if(targets.active[side]){
            if(references[side]!=contactFrame.item[side]||bodiesHeld[side]!=contactFrame.body[side]||
               !samePose(targets.pose[side],contactFrame.input[side])||std::fabs(targets.grip[side]-contactFrame.grip[side])>.01f||
               ((guided&(1u<<side))&&!samePose(reload[side].wrist,contactFrame.guide[side])))
                return false;
        }
        return true;
    };
    if(!unchanged()){
        NativeHandContact::Hand hands[2]{};
        const float units=settings.unitsPerMetre;
        const auto now=targets.tick;
        const auto baseTravel=Subtract(base.position,contactFrame.anchor);
        const auto forward=base.basis.forward;
        const float horizontal=std::hypot(forward.x,forward.z);
        const auto backward=horizontal>.01f?Vec3{-forward.x/horizontal,0.f,-forward.z/horizontal}:Vec3{};
        const bool recent=contactFrame.valid&&now-contactFrame.tick<=85&&
            contactFrame.player==targets.player&&contactFrame.recenter==recenter&&Dot(baseTravel,baseTravel)<.33f*.33f*units*units;
        const auto old=contactFrame;
        contactFrame={};contactFrame.pair=pair;contactFrame.active=mask;contactFrame.foregrip=targets.foregrip;
        contactFrame.guided=guided;
        contactFrame.tick=now;contactFrame.anchor=base.position;contactFrame.player=targets.player;contactFrame.recenter=recenter;
        // Coarse Windows ticks can repeat for several VR frames. Use
        // actual elapsed time to keep recovery even between eye pairs.
        contactFrame.sampled=std::chrono::steady_clock::now();
        const float elapsed=std::chrono::duration<float>(contactFrame.sampled-old.sampled).count();
        for(unsigned side=0;side<2;++side){
            auto& hand=hands[side];
            if(!targets.active[side])continue;
            hand.active=true;hand.wrist=targets.pose[side];hand.grip=targets.grip[side];
            contactFrame.input[side]=hand.wrist;contactFrame.grip[side]=hand.grip;
            hand.bodyTravel=baseTravel;
            hand.backward=backward;
            hand.shoulder=Add(Add(base.position,{0,-.23f*units,0}),Scale(base.basis.right,(side?.145f:-.145f)*units));
            hand.ignoredBody=contactFrame.body[side]=bodiesHeld[side];
            if(guided&(1u<<side)){
                hand.wrist=reload[side].wrist;contactFrame.guide[side]=hand.wrist;
            }
            const auto reference=references[side];
            hand.softPalm=!reference&&!hand.ignoredBody&&!(guided&(1u<<side));
            if(carriedAmmo[side]){
                if(NativeInteractions::ContactAmmoOffsets(targets.player,side,hand.item))hand.carriedItem=reference;
            }else if(reference){
                if(!NativeWeapon::ContactOffsets(targets.player,side,reference,hand.item))
                    NativeInteractions::ContactOffsets(targets.player,side,reference,hand.item,hand.wrist,targets.headPose);
            }
            contactFrame.item[side]=reference;
            contactFrame.requested[side]=hand.wrist;
            const auto travel=Subtract(hand.wrist.position,old.requested[side].position);
            const unsigned sideBit=1u<<side;
            hand.hasPrevious=recent&&old.foregrip==targets.foregrip&&(old.active&sideBit)&&!((old.guided^contactFrame.guided)&sideBit)&&
                Dot(travel,travel)<.65f*.65f*units*units;
            if(hand.hasPrevious){
                const float movement=.0015f*units;
                const auto& prior=old.requested[side].basis;
                const auto& current=hand.wrist.basis;
                const auto localTravel=Subtract(travel,baseTravel);
                const bool displaced=Dot(localTravel,localTravel)>movement*movement||
                    Dot(prior.right,current.right)<.9998f||Dot(prior.up,current.up)<.9998f;
                contactFrame.lastMotion[side]=displaced?contactFrame.sampled:old.lastMotion[side];
                hand.moving=contactFrame.sampled-contactFrame.lastMotion[side]<std::chrono::milliseconds(55);
            }
            hand.sameItem=old.item[side]==reference;
            hand.elapsedSeconds=elapsed;
            hand.previous=old.solved[side];
            hand.previousTarget=old.requested[side].position;
            hand.previousOffset=old.correction.offset[side];
            if(hand.hasPrevious&&hand.sameItem)hand.previousBodyOffset=old.correction.bodyOffset[side];
            hand.unresolved=hand.hasPrevious&&(old.correction.unresolvedMask&sideBit);
        }
        NativeHandContact::Bodies bodies;
        const bool palms=!targets.foregrip&&((hands[0].active&&hands[0].softPalm)||(hands[1].active&&hands[1].softPalm));
        if(palms)NativeInteractions::ContactBodies(targets.player,base.position,bodies);
        contactFrame.valid=NativeReticleTrace::ConstrainHands(targets.player,hands,targets.foregrip,units,contactFrame.correction,palms?&bodies:nullptr);
        auto& result=contactFrame.correction;
        if(contactFrame.valid){
            contactFrame.verifiedAt=now;
            ++contactFrames;
            if(result.palmMask)++palmContacts;
            if(result.itemMask)++itemContacts;
        }else if(recent&&old.active==mask&&old.guided==contactFrame.guided&&
                 targets.foregrip==old.foregrip&&old.verifiedAt&&now-old.verifiedAt<=30&&
                 (!hands[0].active||(hands[0].hasPrevious&&hands[0].sameItem))&&
                 (!hands[1].active||(hands[1].hasPrevious&&hands[1].sameItem))){
            // Keep the last certified correction for a brief interruption
            // of COLI without extending its lifetime on unverified samples.
            result=old.correction;
            const NativeHandContact::Reach limit{units};
            for(unsigned side=0;side<2;++side){
                const auto& hand=hands[side];
                result.offset[side]=limit.Limit(NativeHandContact::UnverifiedOffset(hand,units));
                result.bodyOffset[side]=Scale(hand.previousBodyOffset,std::exp(-std::clamp(elapsed,0.f,.05f)/.032f));
            }
            if(targets.foregrip){
                const auto offset=hands[1].item.firearm?result.offset[1]:hands[0].item.firearm?result.offset[0]:
                    Scale(Add(result.offset[0],result.offset[1]),.5f);
                result.offset[0]=result.offset[1]=offset;
            }
            contactFrame.verifiedAt=old.verifiedAt;
            contactFrame.valid=true;
        }
        if(contactFrame.valid){
            for(unsigned side=0;side<2;++side)
                contactFrame.solved[side]={hands[side].wrist.basis,
                    Add(hands[side].wrist.position,result.offset[side])};
            contactMm=1000.f*std::sqrt(std::max(Dot(result.offset[0],result.offset[0]),Dot(result.offset[1],result.offset[1])))/units;
        }else contactMm=0;
    }
    if(!contactFrame.valid)return;
    targets.contactMask=contactFrame.correction.palmMask|contactFrame.correction.itemMask;
    const float threshold=.001f*settings.unitsPerMetre;
    for(unsigned side=0;side<2;++side)
        if(Dot(contactFrame.correction.offset[side],contactFrame.correction.offset[side])>threshold*threshold)
            targets.contactMask|=1u<<side;
    if(targets.foregrip&&targets.contactMask)targets.contactMask=mask;
    targets.guidedContactMask=contactFrame.guided;
    for(unsigned side=0;side<2;++side)if(targets.active[side]){
        const auto offset=contactFrame.correction.offset[side];
        if(contactFrame.guided&(1u<<side))targets.pose[side]=contactFrame.guide[side];
        targets.pose[side].position=Add(targets.pose[side].position,Add(offset,contactFrame.correction.bodyOffset[side]));
        targets.freePose[side].position=Add(targets.freePose[side].position,offset);
    }
}
bool CurrentPlayer(std::uintptr_t player,bool dialogue) {
    std::uintptr_t data=0,current=0,vtable=0;unsigned mode=0;unsigned char dialog=0;
    return player&&Read(NativeProfile::Address(image,kGameDataRva),data)&&Read(data+8,current)&&current==player&&
        Read(player,vtable)&&vtable==NativeProfile::Address(image,kPlayerVtableRva)&&Read(player+0x1413,mode)&&
        (dialogue?(mode==1||mode==2||mode==3)&&Read(player+0x414,dialog)&&dialog==1:mode==1);
}
void DetachChannel(DWORD now) {
    // OpenConsumer closes its section handle after mapping. The view can
    // outlive a terminated producer while the name disappears; another host
    // then creates a DIFFERENT section with the same name. Never keep polling
    // that orphaned view or send its heartbeat to an already replaced host.
    if(shared)UnmapViewOfFile(shared);
    shared=nullptr;connected=false;hostAlive=false;
    haveCachedFrame=false;cachedHost=0;cachedFrame={};
    openAttempt=now; // bounded reconnect: at most one open attempt per second
}
bool Sample(Hands::TrackingFrame& frame) {
    const DWORD now=GetTickCount();
    if(!shared&&(openAttempt==0||now-openAttempt>=1000)) {
        openAttempt=now;shared=HandsIPC::OpenConsumer(GetCurrentProcessId());
        connected=shared!=nullptr;
    }
    if(!shared)return false;
    // Producer connected acknowledges OUR heartbeat. Waiting for connected
    // before sending the first heartbeat deadlocks a newly opened consumer.
    InterlockedExchange(&shared->consumerHeartbeatTick,static_cast<LONG>(now));
    const LONG heartbeat=InterlockedCompareExchange(&shared->heartbeatTick,0,0);
    const LONG host=InterlockedCompareExchange(&shared->hostPid,0,0);
    const bool shutdown=InterlockedCompareExchange(&shared->shutdown,0,0)!=0;
    const DWORD heartbeatNow=GetTickCount();
    const LONG heartbeatAge=static_cast<LONG>(heartbeatNow-static_cast<DWORD>(heartbeat));
    if(shutdown||heartbeatAge>static_cast<LONG>(HandsIPC::ConsumerTimeoutMs)) {
        DetachChannel(heartbeatNow);return false;
    }
    const bool alive=host!=0&&heartbeatAge>=0;
    hostAlive=alive;
    if(!alive){haveCachedFrame=false;cachedHost=0;return false;}
    if(cachedHost!=host){haveCachedFrame=false;cachedHost=host;}
    Hands::TrackingFrame candidate;
    const bool read=HandsIPC::ReadFrame(shared,candidate);
    if(InterlockedCompareExchange(&shared->shutdown,0,0)!=0) {
        DetachChannel(GetTickCount());return false;
    }
    if(InterlockedCompareExchange(&shared->hostPid,0,0)!=host) {
        haveCachedFrame=false;cachedHost=0;hostAlive=false;return false;
    }
    const DWORD sampleNow=GetTickCount();
    if(read) {
        // An explicit invalid/unmounted frame must revoke the previous pose.
        // Only a torn seqlock read may reuse the last accepted payload.
        haveCachedFrame=candidate.present&&candidate.mounted&&Hands::Fresh(candidate.head,sampleNow);
        if(!haveCachedFrame)return false;
        cachedFrame=candidate;
    } else if(!haveCachedFrame||!cachedFrame.present||!cachedFrame.mounted||!Hands::Fresh(cachedFrame.head,sampleNow)) {
        haveCachedFrame=false;return false;
    }
    frame=cachedFrame; // Preserve original sample ticks; no freshness extension.
    return true;
}
} // namespace

namespace NativeHands {
bool Configure(Settings value,Log log) {
    if(installed)return true;
    settings=value;
    if(!settings.enabled)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    // ZIKHAND::SetTarget only stores action callbacks/targets; it does not
    // drive these rendered arm bones. The verified skeleton stage consumes
    // these world-space tracking samples instead, before skin/shadow palettes.
    if(settings.nativeArmIK&&!NativeRig::Install(true,log)&&log)
        log("Native skeleton hook unavailable; tracked hand targets remain available.");
    installed=true;
    if(log)log("Tracked 6DOF hand targets enabled; native action-target state is preserved.");
    if(settings.worldContact&&log)log("Tracked hand and weapon world contact enabled for the verified native COLI thread.");
    return true;
}

void Apply(std::uintptr_t player,const CameraPose& base,const CameraPose& trackedCenter,
           Quat referenceOrientation,std::uint32_t recenterAck,const Vec3* cameraHeadTracking,std::uint64_t cameraPair,
           bool dialogue,const Vec3* controllerOrigin) {
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::Hands));
    if(!installed)return;
    if(!CurrentPlayer(player,dialogue)||!ValidatePose(base)||!ValidatePose(trackedCenter)){Suspend();++rejected;return;}
    if(owner!=player||lastRecenter!=recenterAck) {
        Suspend();haveCachedFrame=false;owner=player;lastRecenter=recenterAck;
    }
    publishedPlayer=player;
    Hands::TrackingFrame frame;
    if(!Sample(frame)){Suspend();return;}
    const DWORD now=GetTickCount();
    Hands::TrackingFrame coherent;
    if(!visualSample.Select(player,recenterAck,cameraPair,frame,now,coherent)){Suspend();return;}
    frame=coherent;
    // Relative hand translation must subtract the head from the SAME IPC
    // source frame, never an older head from another shared mapping. The
    // shared camera trackedCenter still determines the world eye anchor.
    (void)cameraHeadTracking;
    const Vec3 head{frame.head.position[0],frame.head.position[1],frame.head.position[2]};
    VisualTargets nextVisual;nextVisual.tick=now;nextVisual.player=player;nextVisual.headPose=trackedCenter;
    nextVisual.dialogue=dialogue;
    nextVisual.unitsPerMetre=settings.unitsPerMetre;
    Quat reference;
    if(!NormalizeQuaternion(referenceOrientation,reference)){Suspend();return;}
    const Quat inverse=Conjugate(reference);
    nextVisual.trackingSpace={MapTracking(base.basis,Rotate(inverse,{0,0,-1})),
        MapTracking(base.basis,Rotate(inverse,{0,1,0})),MapTracking(base.basis,Rotate(inverse,{1,0,0}))};
    for(int side=0;side<2;++side) {
        const auto& pose=frame.hands[side].pose;
        const bool valid=Hands::Fresh(pose,now);fresh[side]=valid;
        if(!valid)continue;
        CameraPose target;
        const auto& handOrigin=controllerOrigin?*controllerOrigin:trackedCenter.position;
        if(!NativeHandsMath::ControllerTarget(base,handOrigin,referenceOrientation,pose.rotation,
              {pose.position[0],pose.position[1],pose.position[2]},head,side,
              settings.unitsPerMetre,settings.maximumReachMetres,target)) {
            ++rejected;continue;
        }
        nextVisual.pose[side]=target;nextVisual.active[side]=true;
        nextVisual.freePose[side]=target;
        nextVisual.grip[side]=frame.hands[side].visualGrip/255.f;
        nextVisual.trigger[side]=frame.hands[side].visualTrigger/255.f;
    }
    if(dialogue)NativeTwoHand::Suspend();
    else {
        NativeTwoHand::Constrain(player,frame,nextVisual);
        if(!nextVisual.foregrip&&nextVisual.active[0]&&nextVisual.active[1]){
            const auto inventory=NativeInteractions::Snapshot();
            for(unsigned holding=0;holding<2;++holding){
                const unsigned support=1-holding;
                if(inventory.player==player&&inventory.heldAmmo[support])continue;
                if(NativeWeapon::MinigunSupport(player,holding,nextVisual.pose[holding],nextVisual.pose[support])){
                    nextVisual.minigunHand=static_cast<int>(holding);
                    nextVisual.foregrip=true;
                    break;
                }
            }
        }
        ApplyWorldContact(base,cameraPair,recenterAck,nextVisual);
    }
    AcquireSRWLockExclusive(&visualLock);visualTargets=nextVisual;publishedTracking=frame;ReleaseSRWLockExclusive(&visualLock);
}
void Suspend(bool preserveSupport) {
    if(!preserveSupport)NativeTwoHand::Suspend();
    visualSample.Reset();
    contactFrame={};contactMm=0;
    AcquireSRWLockExclusive(&visualLock);
    for(int side=0;side<2;++side)if(visualTargets.active[side])++released;
    visualTargets={};
    publishedTracking={};
    ReleaseSRWLockExclusive(&visualLock);
    for(auto& active:fresh)active=false;
    // Returning from the same owned optic must not turn its retained support
    // into a player-change reset. A changed player/recenter still revokes it
    // in Apply before any new visual targets can be published.
    if(!preserveSupport)owner=0;
    publishedPlayer=0;
    // Animation rebuilds cumulative bones every update. Clearing the pending
    // sample relinquishes the rig without writing stale animation back.
    NativeRig::Suspend();
}
bool GetVisualTargets(VisualTargets& targets) {
    AcquireSRWLockShared(&visualLock);const auto copy=visualTargets;ReleaseSRWLockShared(&visualLock);
    const DWORD now=GetTickCount();
    if(static_cast<LONG>(now-copy.tick)<0||now-copy.tick>100||(!copy.active[0]&&!copy.active[1]))return false;
    targets=copy;return true;
}
bool GetVisualTracking(Hands::TrackingFrame& output) {
    AcquireSRWLockShared(&visualLock);const auto copy=publishedTracking;const auto player=visualTargets.player;ReleaseSRWLockShared(&visualLock);
    if(!player||!copy.present||!copy.mounted||!Hands::Fresh(copy.head,GetTickCount()))return false;
    output=copy;return true;
}
bool ReadRightStick(float& horizontal) {
    horizontal=0.f;
    // Manual body turning still has priority when visible tracked hands are
    // disabled. Sampling raw host input does not install or pose the rig.
    Hands::TrackingFrame frame;
    if(!Sample(frame))return false;
    const DWORD now=GetTickCount();
    if(!frame.hands[1].inputValid||static_cast<LONG>(now-frame.tick)<0||now-frame.tick>100||
       !std::isfinite(frame.hands[1].stick[0]))return false;
    horizontal=frame.hands[1].stick[0];return true;
}
Stats Snapshot() {
    Stats result;
    result.installed=installed;result.connected=connected;result.hostAlive=hostAlive;
    result.player=publishedPlayer;result.released=released;result.rejected=rejected;
    result.contactFrames=contactFrames;result.palmContacts=palmContacts;result.itemContacts=itemContacts;result.contactMm=contactMm;
    const auto rig=NativeRig::Snapshot();NativeRig::VisualFrame actual;
    const bool active=NativeRig::VisualSnapshot(actual)&&actual.player==result.player;
    for(int side=0;side<2;++side){result.fresh[side]=fresh[side];result.owned[side]=active&&actual.arm[side].active;result.applied[side]=rig.applied[side];}
    return result;
}
} // namespace NativeHands

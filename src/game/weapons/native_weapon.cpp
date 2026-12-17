#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "MinHook.h"
#include "native_weapon.hpp"
#include "native_weapon_math.hpp"
#include "native_weapon_input.hpp"
#include "game/interaction/native_interactions.hpp"
#include "native_weapon_trace.hpp"
#include "game/character/native_hands.hpp"
#include "game/character/native_hands_math.hpp"
#include "game/character/native_rig.hpp"
#include "game/camera/native_camera.hpp"
#include "game/camera/native_camera_owned.hpp"
#include "native_scope.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include "native_reload.hpp"
#include "native_melee.hpp"
#include "game/core/native_perf.hpp"
#include "game/core/vr_bridge.hpp"
#include <array>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <initializer_list>

static_assert(sizeof(void*)==4,"Contracts native weapon requires x86");
namespace {
using namespace NativeCameraMath;
// Retail Contracts executable SHA-256 51a17df3...859f09d. All constants are
// RVAs, not Blood Money layouts. Constructor 0x4758A0: ZItemWeapon is 0x101
// bytes, vtable 0x718280. SetTarget writes the PACKED vector at item+0x73.
constexpr std::uintptr_t kTarget=0x76C00,kFire=0x77240,kStart=0x76DF0;
constexpr std::uintptr_t kOwnerGetter=0x74130;
constexpr std::uintptr_t kFireRoot=0x73820,kItemRoot=0x73920,kResolve=0x299A0;
constexpr std::uintptr_t kGameData=0x393E04,kEngine=0x393DDC;
constexpr std::uintptr_t kPlayerVtable=0x323D80,kHandVtable=0x319178,kWeaponVtable=0x318280;
constexpr std::uintptr_t kDebitCaller=0x77CB7;
constexpr std::uintptr_t kStop=0x77070,kPlayerUpdate=0x127520,kGlobalStopCaller=0x78109;
constexpr std::uintptr_t kRenderRoot=0x748F0;
constexpr std::uintptr_t kSetChamber=0x76BE0;
constexpr unsigned char setChamberSignature[]={0x56,0x8B,0xF1,0x8B,0x06,0xFF,0x90,0x74,0x02,0,0,
                                               0x85,0xC0,0x74,0x0A,0x8A,0x4C,0x24,0x08,0x88,0x8E,0xF7,0,0,0};
constexpr std::uintptr_t kBulletCommand=0x88550,kBulletDirection=0x88730,kBulletImpact=0x871C0,kBulletVtable=0x3197A8;
using TargetFn=void(__thiscall*)(void*,const Vec3*);
using FireFn=void(__thiscall*)(void*);
using RootFn=void(__thiscall*)(void*,Basis*,Vec3*);
using RenderRootFn=void(__thiscall*)(void*,Basis*,Vec3*,std::uintptr_t,unsigned);
using BulletCommandFn=int(__thiscall*)(void*,std::uint16_t,void*);
using BulletDirectionFn=void(__thiscall*)(void*,const Vec3*,float,unsigned);
using BulletImpactFn=void(__thiscall*)(void*,void*);
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
TargetFn originalTarget=nullptr;
RootFn originalRoot=nullptr;
RenderRootFn originalRenderRoot=nullptr;
BulletCommandFn originalBulletCommand=nullptr;
BulletDirectionFn originalBulletDirection=nullptr;
BulletImpactFn originalBulletImpact=nullptr;
FireFn originalFire=nullptr,originalStart=nullptr;
FireFn originalStop=nullptr,originalPlayerUpdate=nullptr;
FireFn finishNativeAim=nullptr;
std::uintptr_t image=0;
NativeWeapon::Settings settings;
NativeWeapon::Log logger=nullptr;
std::atomic<bool> enabled{false},installed{false};
std::atomic<bool> aimMarkersEnabled{false};
std::atomic<std::uint64_t> targets{0},shots{0},starts{0},rejected{0},passthrough{0};
std::atomic<std::uint64_t> handTargets[2]{},handShots[2]{};
std::atomic<std::uint64_t> rejectedStarts{0},rejectedShots{0},ammoPreserved{0},ammoPreserveFailed{0};
std::atomic<std::uint64_t> gatedStarts{0},gatedShots{0};
std::atomic<std::uint64_t> directUpdates{0},directStarts[2]{},directStops[2]{},nativeStartsBlocked{0},nativeStopsSuppressed{0};
std::atomic<std::uint64_t> ownerlessShotsBlocked{0},ownerlessStartsBlocked{0};
std::atomic<bool> directArmed[2]{},directRunning[2]{};
std::atomic<std::uint64_t> matchedRoots[2]{},rootPassthrough{0},rootRejected{0};
std::atomic<float> rootCorrectionUnits[2]{};
std::atomic<std::uint64_t> leftSocketRendered{0},leftSocketRoots{0},leftSocketRejected{0};
std::atomic<float> leftSocketShiftUnits{0.f};
std::atomic<std::uint64_t> traceSerial{0},tracedProjectiles{0},traceImpacts{0},traceRejected{0};
std::atomic<DWORD> lastRawTick{0},lastRigTick{0},lastLogTick{0};
std::atomic<std::uintptr_t> lastRawPlayer{0},lastRigPlayer{0};
SRWLOCK stateLock=SRWLOCK_INIT;
NativeWeapon::Stats latest;
NativeWeapon::AimFrame aimFrame;
NativeWeapon::ShotTrace latestShot;
NativeWeaponTrace::Ledger projectileLedger;
NativeWeaponTrace::Records<NativeWeapon::ShotTrace,64> shotRecords;
NativeWeaponTrace::EventQueue<NativeWeapon::TraceEvent,256> traceEvents;
// Caller holds stateLock. The hook only copies fixed-size snapshots here;
// PopTraceEvent lets the worker do formatting and disk IO off this thread.
void TraceEvent(NativeWeapon::TraceEvent::Kind kind,const NativeWeapon::ShotTrace& shot) {
    traceEvents.Push({kind,GetTickCount(),shot});
}
struct ShotContext {std::uint64_t serial=0;std::uintptr_t player=0,weapon=0;Vec3 target{};};
thread_local ShotContext shotContext;
NativeWeapon::Rejection lastRejection;
NativeWeapon::Rejection lastGate;
thread_local bool inTarget=false;
thread_local bool inPlayerUpdate=false,driving=false;
thread_local std::uintptr_t pendingAimReleasePlayer=0;
NativeWeaponMath::DirectFireState fireState[2];
NativeWeaponInput::Reader controlReader;

bool SampleControls(Hands::TrackingFrame& output) {
    return controlReader.Sample(output);
}

template<class T> bool Read(std::uintptr_t address,T& value) {
    SIZE_T bytes=0;
    return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
}
bool Matching(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes) { return bytes<=64&&NativeProfile::Match(image,rva,expected,bytes); }
bool Writable(std::uintptr_t at,std::size_t bytes) {
    MEMORY_BASIC_INFORMATION page{};
    if(!at||at+bytes<at||!VirtualQuery(reinterpret_cast<void*>(at),&page,sizeof(page))||page.State!=MEM_COMMIT||
       (page.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    const DWORD protection=page.Protect&0xFF;
    return (protection==PAGE_READWRITE||protection==PAGE_WRITECOPY||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY)&&
        at+bytes<=reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize;
}
std::uintptr_t Resolve(std::uint32_t reference) {
    std::uintptr_t engine=0,database=0,locator=0;
    if(!reference||!Read(NativeProfile::Address(image,kEngine),engine)||!Read(engine+0xA5,database)||!database||
       !Read(database+4,locator)||!locator)return 0;
    return reinterpret_cast<ResolveFn>(NativeProfile::Address(image,kResolve))(reinterpret_cast<void*>(database),reference);
}
bool CurrentPlayer(std::uintptr_t& player,bool requireFirstPerson=true) {
    std::uintptr_t data=0,vtable=0;std::uint32_t mode=0;
    return Read(NativeProfile::Address(image,kGameData),data)&&data&&Read(data+8,player)&&player&&
        Read(player,vtable)&&vtable==NativeProfile::Address(image,kPlayerVtable)&&
        (!requireFirstPerson||(Read(player+0x1413,mode)&&mode==1));
}
bool OnOwnedLadder(std::uintptr_t player){
    return NativeCameraOwned::CaptureLadder(image,player,[](auto at,auto& value){return Read(at,value);}).kind==
        NativeCameraOwned::WorldAction::Ladder;
}
bool ReloadBlockedByPlayerAction(std::uintptr_t player){
    return NativeWeaponMath::DeadOrDying(player,[](auto at,auto& value){return Read(at,value);})||OnOwnedLadder(player);
}
bool OwnsTrackedReload(std::uintptr_t player){
    std::uintptr_t current=0;
    return settings.directFire&&enabled&&VRBridge::Requested()&&VRBridge::Ready()&&
        CurrentPlayer(current,false)&&current==player;
}
bool BlockUnscopedReload(std::uintptr_t player){
    return OwnsTrackedReload(player)&&ReloadBlockedByPlayerAction(player);
}
int OwnedHand(std::uintptr_t player,std::uintptr_t item) {
    std::uintptr_t itemVtable=0,target=0,root=0;
    std::uint32_t owner=0,projectileAlign=0;
    // ZIKHAND::GetItem 0x47FD50: test enabled+0x55 then resolve ZREF+0x51.
    // Validate both, its exact subobject/vtable and corresponding wrist ID.
    const int side=NativeWeaponMath::OwnedHand(player,item,NativeProfile::Address(image,kHandVtable),
        [](std::uintptr_t at,auto& out){return Read(at,out);},Resolve);
    if(side<0||
       !NativeWeaponMath::WeaponClass(item,[](std::uintptr_t at,auto& out){return Read(at,out);})||
       // Melee/tools also derive from ZItemWeapon. This integration owns only
       // firearms with the verified native projectile-align layout; retain
       // native interactions for other equipped items.
       !Read(item+0xA0,projectileAlign)||!projectileAlign||
       !Read(item+0x50,owner)||Resolve(owner)!=player||
       !Read(item,itemVtable)||itemVtable<NativeProfile::Address(image,0x300000)||itemVtable>=NativeProfile::Address(image,0x390000)||
       !Read(itemVtable+0x238,target)||target!=NativeProfile::Address(image,kTarget)||
       !Read(itemVtable+0x1D8,root)||root!=NativeProfile::Address(image,kItemRoot))return -1;
    return side;
}
bool Managed(std::uintptr_t item,std::uintptr_t& player,int& side) {
    return enabled.load()&&installed.load()&&VRBridge::Requested()&&VRBridge::Ready()&&
        !NativeCamera::ActionViewActive()&&!NativeCamera::CinematicActive()&&CurrentPlayer(player)&&(side=OwnedHand(player,item))>=0&&
        NativeCamera::InputContext()==VRIPC::kInputGame;
}
std::uintptr_t EquippedFirearm(std::uintptr_t player,int side) {
    const auto hand=player+(side?0x3AC:0x344);
    unsigned char active=0;
    std::uint32_t reference=0;
    const auto item=Read(hand+0x55,active)&&active&&Read(hand+0x51,reference)?Resolve(reference):0;
    return item&&OwnedHand(player,item)==side?item:0;
}
FireFn FindNativeAimRelease() {
    const auto profile=NativeProfile::Selected();
    if(profile!=ContractsProfile::Id::Legacy174&&profile!=ContractsProfile::Id::Steam175)return nullptr;
    const auto shift=profile==ContractsProfile::Id::Steam175?0x10u:0u;
    const auto release=image+0x135670+shift;
    const auto endAim=image+0x1355E0+shift;
    constexpr unsigned char signature[]{
        0x53,0x55,0x56,0x8B,0xF1,0x57,0x8D,0x8E,0xCB,0x02,0,0,0xE8,0xCF,0xA4,0xF3,0xFF,
        0x84,0xC0,0x74,0x25,0x8B,0x1E,0x83,0xEC,0x10,0x8B,0xEC,0x33,0xC0,0x89,0x45,0,
        0x33,0xC9,0x89,0x4D,4,0x33,0xD2,0x83,0xCF,0xFF,0x89,0x55,8,0x52,0x8B,0xCE,
        0x89,0x7D,0x0C,0xFF,0x93,0xD4,3,0,0,0x5F,0x5E,0x5D,0x5B,0xC3
    };
    unsigned char actual[sizeof(signature)]{};
    std::uintptr_t method=0;
    if(!Read(release,actual)||std::memcmp(actual,signature,sizeof(signature))||
       !Read(NativeProfile::Address(image,kPlayerVtable+0x3D4),method)||method!=endAim)return nullptr;
    return reinterpret_cast<FireFn>(release);
}
void FinishAimAfterHandChange(std::uintptr_t player) {
    const auto pending=pendingAimReleasePlayer;
    pendingAimReleasePlayer=0;
    if(!pending||pending!=player||!finishNativeAim||!OwnsTrackedReload(player)||
       NativeCamera::ActionViewActive()||NativeCamera::CinematicActive()||NativeScope::Active()||
       NativeCamera::InputContext()!=VRIPC::kInputGame)return;
    std::uint32_t mode=0;
    unsigned char aiming=0;
    if(!Read(player+0x1413,mode)||mode!=1||!Read(player+0x2CB,aiming)||!aiming)return;

    // The transaction can transfer a gun, equip another one or roll back.
    // Check the native references after both hands' grips have been processed.
    for(const auto offset:{0x395u,0x3FDu}) {
        std::uint32_t reference=0,projectile=0;
        if(!Read(player+offset,reference))return;
        if(!reference)continue;
        const auto item=Resolve(reference);
        if(!item||(NativeWeaponMath::WeaponClass(item,[](auto at,auto& value){return Read(at,value);})&&
                   (!Read(item+0xA0,projectile)||projectile)))return;
    }
    // Native firing starts player aim. Stock IsKilling still sees that state
    // after tracked holstering unless the normal player aim teardown runs.
    finishNativeAim(reinterpret_cast<void*>(player));
}
bool HandAlign(std::uintptr_t item,CameraPose& handAlign) {
    std::uintptr_t geometry=0;std::uint32_t reference=0;
    if(!Read(item+0x54,reference)||!reference)return false;
    const auto align=Resolve(reference);
    return align&&Read(align+8,geometry)&&geometry&&Read(geometry,handAlign);
}
bool RenderAttachment(std::uintptr_t player,std::uintptr_t item,int side,CameraPose& attachment,CameraPose& handAlign) {
    std::uintptr_t modifier=0;
    std::uint32_t count=0,held=0;
    if(side<0||side>1||!Read(player+0x74,modifier)||!modifier||!Read(modifier+0x65,count)||!count||count>8||
       !Read(player+(side?0x3AC:0x344)+0x51,held)||!held||!HandAlign(item,handAlign))return false;
    // Native 6AC450 looks up this exact equipped reference and bone. The
    // renderer 6B740A additionally uses its stored 48-byte attachment pose.
    for(std::uint32_t i=0;i<count;++i) {
        const auto entry=modifier+0x69+i*0x38;
        std::uint32_t reference=0,bone=0;
        if(!Read(entry,reference)||!Read(entry+4,bone))return false;
        if(reference==held&&bone==static_cast<unsigned>(side?21:17))return Read(entry+8,attachment);
    }
    return false;
}
CameraPose MountedRoot(const CameraPose& wrist,const CameraPose& attachment,const CameraPose& align) {
    const auto mounted=PhysicalReload::World(wrist,attachment);
    const auto basis=NativeWeaponMath::Compose(NativeWeaponMath::Inverse(align.basis),mounted.basis);
    return {basis,Subtract(mounted.position,NativeWeaponMath::Transform(basis,align.position))};
}
bool ScopeReloadPose(std::uintptr_t player,const Hands::TrackingFrame& raw,NativeReload::PhysicalPose& pose){
    std::uintptr_t item=0;
    int holding=-1;
    for(int side=0;side<2;++side){
        std::uint32_t reference=0;
        if(!Read(player+(side?0x3AC:0x344)+0x51,reference))continue;
        const auto held=Resolve(reference);
        if(OwnedHand(player,held)==side&&NativeScope::OwnsWeapon(player,held)){item=held;holding=side;break;}
    }
    CameraPose attachment,align;
    if(!item||!RenderAttachment(player,item,holding,attachment,align)||!ValidatePose(attachment,.05f)||!ValidatePose(align,.05f))return false;
    // The optical camera suspends the visible rig. Measure the bolt gesture
    // in tracking space using the same held-item attachment as the stereo rig.
    const CameraPose origin{{{0,0,1},{0,1,0},{1,0,0}},{}};
    const Vec3 head{raw.head.position[0],raw.head.position[1],raw.head.position[2]};
    if(!Hands::Fresh(raw.head,GetTickCount()))return false;
    pose.head=origin;
    for(unsigned side=0;side<2;++side){
        const auto& hand=raw.hands[side];
        pose.valid[side]=hand.inputValid&&Hands::Fresh(hand.pose,GetTickCount())&&
            NativeHandsMath::ControllerTarget(origin,{},Quat{0,0,0,1},hand.pose.rotation,
                {hand.pose.position[0],hand.pose.position[1],hand.pose.position[2]},head,
                static_cast<int>(side),settings.unitsPerMetre,1.25f,pose.hand[side]);
    }
    if(!pose.valid[holding])return false;
    pose.scopedRoot=MountedRoot(pose.hand[holding],attachment,align);
    if(!ValidatePose(pose.scopedRoot,.05f))return false;
    pose.scopedWeapon=item;
    return true;
}
bool RightWristBind(std::uintptr_t player,Basis& rightBind) {
    std::uintptr_t modifier=0,base=0,engine=0,render=0,resources=0;
    std::uint32_t count=0,primitive=0,lookup=0,bind=0;unsigned char index=0;
    return Read(player+0x74,modifier)&&modifier&&Read(modifier+0xD,count)&&count>1&&count<=128&&
        Read(player+8,base)&&base&&Read(base+0x68,primitive)&&primitive&&
        Read(NativeProfile::Address(image,kEngine),engine)&&engine&&Read(engine+0x18AE,render)&&render&&
        Read(render+0x20,resources)&&resources&&Read(resources+primitive+0x8C,lookup)&&lookup&&
        Read(resources+primitive+0x84,bind)&&bind&&Read(resources+lookup+0x15,index)&&index<count&&
        Read(resources+bind+index*sizeof(Basis),rightBind)&&ValidateBasis(rightBind,.05f);
}
bool LiveRig(std::uintptr_t player,int side,NativeRig::VisualFrame& rig) {
    NativeHands::VisualTargets raw;
    if(side<0||side>1||NativeHands::Snapshot().player!=player||!NativeHands::GetVisualTargets(raw)||!raw.active[side]||
       !NativeRig::VisualSnapshot(rig)||rig.player!=player||!rig.arm[side].active||!rig.arm[side].holding)return false;
    const DWORD now=GetTickCount();
    return NativeWeaponMath::Fresh(now,raw.tick)&&NativeWeaponMath::Fresh(now,rig.tick);
}
bool IsMinigun(std::uintptr_t item){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    return NativeReference::ItemTemplateIs(item,"Spec_MiniGun_01",read,Resolve);
}
bool NormalizeLeftAttachment(std::uintptr_t player,std::uintptr_t item,const CameraPose& wrist,const CameraPose& align,
                             CameraPose& root,bool minigun) {
    if(minigun){
        // This rear handle is far outside the receiver. A mirrored pistol
        // offset moves the entire motor away from both hands. Keep its
        // original axis and put the model's grip directly on the wrist.
        root.position=Subtract(wrist.position,NativeWeaponMath::Transform(root.basis,align.position));
        return ValidatePose(root,.05f);
    }
    Basis rightBind;CameraPose normalized;
    float centreline=0.f;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(std::fabs(align.position.x)>5.f){
        Vec3 muzzle;
        if(NativeReference::ItemAlignmentPoint(item,0xA0,muzzle,read,Resolve)&&
           std::fabs(muzzle.x)>3.3f&&std::fabs(muzzle.x)<8.f&&std::fabs(align.position.x-muzzle.x)<4.f){
            // The paired CZ2000 model offsets both the barrel and grip.
            // Mirror about that off-centre receiver, including split copies.
            centreline=muzzle.x;
        }
    }
    if(!RightWristBind(player,rightBind)||!NativeWeaponMath::NormalizeLeftSocket(root,wrist,rightBind,align,
            settings.maximumMuzzleDistanceMetres*settings.unitsPerMetre,normalized))return false;
    normalized.position=Subtract(normalized.position,Scale(root.basis.right,2.f*centreline));
    root=normalized;return true;
}
bool LeftSocket(std::uintptr_t player,std::uintptr_t item,const CameraPose& wrist,const CameraPose& align,
                CameraPose& root,bool render,bool minigun) {
    const auto before=root.position;
    if(!NormalizeLeftAttachment(player,item,wrist,align,root,minigun)){++leftSocketRejected;return false;}
    const auto correction=Subtract(root.position,before);
    leftSocketShiftUnits=std::sqrt(Dot(correction,correction));
    if(render)++leftSocketRendered;else ++leftSocketRoots;
    return true;
}
bool MatchRoot(std::uintptr_t player,std::uintptr_t item,int side,const NativeRig::ArmPose& arm,CameraPose& root) {
    CameraPose attachment,align,corrected;
    if(!RenderAttachment(player,item,side,attachment,align)||
       !NativeWeaponMath::RendererMatchedRoot(root,align,attachment,corrected)) {++rootRejected;return false;}
    if(side==0){
        const bool minigun=IsMinigun(item);
        auto wrist=arm.wrist;
        if((minigun&&!NativeWeaponMath::AttachmentWrist(corrected,align,attachment,wrist))||
           !LeftSocket(player,item,wrist,align,corrected,false,minigun)){++rootRejected;return false;}
    }
    const Vec3 correction=Subtract(corrected.position,root.position);
    rootCorrectionUnits[side]=std::sqrt(Dot(correction,correction));++matchedRoots[side];
    root=corrected;return true;
}
bool AdjustHandTool(std::uintptr_t item,unsigned bone,Basis* matrix,Vec3* position) {
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uintptr_t table=0,player=0;
    if((bone!=17&&bone!=21)||!Read(item,table))return false;
    const bool pipe=table==NativeProfile::Address(image,0x317D88)&&
        NativeReference::ItemTemplateIs(item,"Item_OpiumPipe_01",read,Resolve);
    const bool stun=table==NativeProfile::Address(image,0x3226E0)&&
        NativeReference::ItemTemplateIs(item,"CC_StunGun_01",read,Resolve);
    const bool flower=table==NativeProfile::Address(image,0x317D88)&&
        NativeReference::ItemTemplateIs(item,"Item_FlowerBox_01",read,Resolve);
    if((!pipe&&!stun&&!flower)||!VRBridge::Ready()||!VRBridge::Requested()||!CurrentPlayer(player)||
       NativeCamera::ActionViewActive())return false;
    const int side=bone==17?0:1;
    if(NativeWeaponMath::OwnedHand(player,item,NativeProfile::Address(image,kHandVtable),read,Resolve)!=side)return false;
    NativeRig::VisualFrame rig;
    CameraPose align,corrected;
    if(!LiveRig(player,side,rig)||!HandAlign(item,align)||!Writable(reinterpret_cast<std::uintptr_t>(matrix),sizeof(Basis))||
       !Writable(reinterpret_cast<std::uintptr_t>(position),sizeof(Vec3)))return false;
    const CameraPose root{*matrix,*position};
    const auto& wrist=rig.arm[side].wrist;
    bool adjusted=false;
    if(flower){
        NativeHands::VisualTargets targets;
        adjusted=NativeHands::GetVisualTargets(targets)&&targets.player==player&&
            NativeWeaponMath::FlowerBoxGrip(wrist,targets.headPose,settings.unitsPerMetre,corrected);
    }else adjusted=stun?NativeWeaponMath::StunGunGrip(align,wrist,side,settings.unitsPerMetre,corrected):
        NativeWeaponMath::OpiumPipeGrip(root,align,corrected);
    if(!adjusted)return false;
    *matrix=corrected.basis;*position=corrected.position;
    return true;
}
void __fastcall RenderRootHook(void* object,void*,Basis* matrix,Vec3* position,std::uintptr_t owner,unsigned bone) {
    originalRenderRoot(object,matrix,position,owner,bone);
    if(AdjustHandTool(reinterpret_cast<std::uintptr_t>(object),bone,matrix,position))return;
    // Native renderer 6B765C calls v68 after its attachment composition.
    // 4748F0 is __thiscall void(item,mat*,pos*,owner,bone), RET 0x10.
    // Only the verified LEFT_HAND attachment of this player's held firearm
    // changes. Its original orientation, wrist/arm and right gun stay exact.
    if(bone!=17)return;
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t player=0;int side=-1;
    if(!Managed(item,player,side)||side!=0)return;
    NativeRig::VisualFrame rig;
    if(!LiveRig(player,side,rig))return;
    CameraPose root,align;
    if(!Read(reinterpret_cast<std::uintptr_t>(matrix),root.basis)||
       !Read(reinterpret_cast<std::uintptr_t>(position),root.position)||!HandAlign(item,align)||
       !Writable(reinterpret_cast<std::uintptr_t>(position),sizeof(Vec3))) {++leftSocketRejected;return;}
    // Ordinary firearms follow the posed left hand. The minigun's native
    // paired mount instead shares its draw transform with the support arm.
    auto wrist=rig.arm[0].wrist;
    const bool minigun=IsMinigun(item);
    CameraPose attachment;
    if(minigun&&(!RenderAttachment(player,item,side,attachment,align)||
       !NativeWeaponMath::AttachmentWrist(root,align,attachment,wrist))){++leftSocketRejected;return;}
    if(LeftSocket(player,item,wrist,align,root,true,minigun))std::memcpy(position,&root.position,sizeof(Vec3));
}
void __fastcall RootHook(void* object,void*,Basis* matrix,Vec3* position) {
    originalRoot(object,matrix,position);
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t player=0;int side=-1;
    if(!Managed(item,player,side)){++rootPassthrough;return;}
    NativeRig::VisualFrame rig;
    if(!LiveRig(player,side,rig)) {++rootPassthrough;return;}
    CameraPose corrected;
    if(!Read(reinterpret_cast<std::uintptr_t>(matrix),corrected.basis)||
       !Read(reinterpret_cast<std::uintptr_t>(position),corrected.position)||
       !Writable(reinterpret_cast<std::uintptr_t>(matrix),sizeof(Basis))||
       !Writable(reinterpret_cast<std::uintptr_t>(position),sizeof(Vec3))) {++rootRejected;return;}
    if(!MatchRoot(player,item,side,rig.arm[side],corrected))return;
    // Only these caller-owned return values change. Both the actual native
    // projectile path and Point's beam read this same verified 473820 root.
    std::memcpy(matrix,&corrected.basis,sizeof(Basis));std::memcpy(position,&corrected.position,sizeof(Vec3));
}
bool ReadWorldPose(std::uintptr_t object,CameraPose& output) {
    std::uintptr_t geometry=0;
    if(!Read(object+8,geometry)||!geometry)return false;
    CameraPose result{{{0,0,1},{0,1,0},{1,0,0}}, {}};
    std::uintptr_t visited[32]{};
    for(unsigned i=0;geometry&&i<32;++i) {
        for(unsigned j=0;j<i;++j)if(visited[j]==geometry)return false;
        visited[i]=geometry;CameraPose local;
        if(!Read(geometry,local)||!ValidatePose(local,.05f))return false;
        result.position=Add(local.position,NativeWeaponMath::Transform(local.basis,result.position));
        result.basis=NativeWeaponMath::Compose(result.basis,local.basis);
        if(!Read(geometry+0x50,geometry))return false;
    }
    if(geometry||!ValidatePose(result,.05f))return false;
    output=result;return true;
}
bool TrackedProjectileOwner(std::uintptr_t projectile,const NativeWeaponTrace::Projectile& entry) {
    std::uintptr_t vtable=0;std::uint32_t owner=0,weapon=0;
    return Read(projectile,vtable)&&vtable==NativeProfile::Address(image,kBulletVtable)&&
        Read(projectile+0x2C,owner)&&Resolve(owner)==entry.player&&
        Read(projectile+0x30,weapon)&&Resolve(weapon)==entry.weapon;
}
void CopyProjectileRay(NativeWeapon::ShotTrace& shot,const NativeWeaponTrace::Projectile& projectile) {
    const auto& ray=projectile.ray;
    shot.projectile=projectile.object;shot.nativeCaptured=ray.valid;
    shot.nativeMuzzle=ray.muzzle;shot.nativeDirection=ray.direction;shot.nativeTarget=ray.target;
    shot.nativePrecision=ray.precision;shot.muzzleErrorUnits=ray.originError;
    shot.directionErrorDegrees=ray.directionError;shot.targetErrorUnits=ray.targetError;
}
int __fastcall BulletCommandHook(void* object,void*,std::uint16_t message,void* argument) {
    const auto projectile=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t vtable=0;std::uint16_t shotMessage=0;
    if(Read(projectile,vtable)&&vtable==NativeProfile::Address(image,kBulletVtable)&&Read(projectile+0x55,shotMessage)&&message==shotMessage) {
        projectileLedger.Forget(projectile); // Includes native/NPC pool reuse.
        if(shotContext.serial&&reinterpret_cast<std::uintptr_t>(argument)==shotContext.weapon) {
            projectileLedger.Begin(projectile,shotContext.serial,shotContext.player,shotContext.weapon);
            ++tracedProjectiles;
            AcquireSRWLockExclusive(&stateLock);
            if(auto* shot=shotRecords.Find(shotContext.serial)) {
                shot->projectile=projectile;++shot->projectiles;
                if(latestShot.serial==shot->serial)latestShot=*shot;
            }
            ReleaseSRWLockExclusive(&stateLock);
        }
    }
    return originalBulletCommand(object,message,argument);
}
void __fastcall BulletDirectionHook(void* object,void*,const Vec3* target,float precision,unsigned type) {
    Vec3 nativeTarget{};
    const bool targetValid=Read(reinterpret_cast<std::uintptr_t>(target),nativeTarget)&&Finite(nativeTarget);
    originalBulletDirection(object,target,precision,type);
    const auto projectile=reinterpret_cast<std::uintptr_t>(object);
    auto* entry=projectileLedger.Find(projectile);
    if(!entry||shotContext.serial!=entry->serial||shotContext.weapon!=entry->weapon)return;
    CameraPose native;
    if(!targetValid||!std::isfinite(precision)||!TrackedProjectileOwner(projectile,*entry)||!ReadWorldPose(projectile,native)) {
        ++traceRejected;return;
    }
    // Native 487C24/4884CF advances along MINUS BaseGeom's final row.
    // Capture AFTER native target normalization and its genuine dispersion.
    const Vec3 direction=Scale(native.basis.right,-1.f);
    AcquireSRWLockExclusive(&stateLock);
    if(auto* shot=shotRecords.Find(entry->serial)) {
        float originError=0,angle=0;
        if(NativeWeaponTrace::RayErrors(shot->expectedMuzzle,shot->expectedDirection,native.position,direction,originError,angle)) {
            const Vec3 difference=Subtract(nativeTarget,shotContext.target);
            entry->ray={true,native.position,direction,nativeTarget,precision,originError,angle,std::sqrt(Dot(difference,difference))};
            CopyProjectileRay(*shot,*entry);
            if(latestShot.serial==shot->serial)latestShot=*shot;
            TraceEvent(NativeWeapon::TraceEvent::Kind::Projectile,*shot);
        } else ++traceRejected;
    }
    ReleaseSRWLockExclusive(&stateLock);
}
void __fastcall BulletImpactHook(void* object,void*,void* collision) {
    const auto projectile=reinterpret_cast<std::uintptr_t>(object);
    auto* entry=projectileLedger.Find(projectile);
    if(entry) {
        NativeWeapon::ShotHit hit;
        const auto coli=reinterpret_cast<std::uintptr_t>(collision);
        std::uint32_t reference=0;
        if(TrackedProjectileOwner(projectile,*entry)&&Read(coli+0x44,reference)&&reference&&
           Read(coli+0x28,hit.position)&&Finite(hit.position)&&Read(projectile+0x38,hit.distanceUnits)&&
           std::isfinite(hit.distanceUnits)) {
            hit.reference=reference;hit.entity=Resolve(reference);
            std::uintptr_t name=0;
            if(hit.entity&&Read(hit.entity+4,name)&&name)Read(name,hit.name);
            hit.name[sizeof(hit.name)-1]='\0';
            bool continued=false;
            projectileLedger.Impact(projectile,entry->serial,entry->player,entry->weapon,continued);++traceImpacts;
            AcquireSRWLockExclusive(&stateLock);
            if(auto* shot=shotRecords.Find(entry->serial)) {
                // Concurrent pellets/older shots retain THEIR initial native
                // ray, rather than inheriting the last captured pellet's ray.
                CopyProjectileRay(*shot,*entry);
                if(!shot->hitCount)shot->firstHit=hit;
                shot->lastHit=hit;++shot->hitCount;
                shot->penetrated=shot->penetrated||continued;
                if(latestShot.serial==shot->serial)latestShot=*shot;
                TraceEvent(NativeWeapon::TraceEvent::Kind::Impact,*shot);
            }
            ReleaseSRWLockExclusive(&stateLock);
        } else ++traceRejected;
    }
    originalBulletImpact(object,collision);
}
struct ScopedShotTrace {
    ShotContext previous;
    ScopedShotTrace(std::uintptr_t player,std::uintptr_t weapon,int side,Vec3 target,const NativeWeapon::AimTarget* expected=nullptr):previous(shotContext) {
        NativeWeapon::ShotTrace next;
        next.serial=++traceSerial;next.player=player;next.weapon=weapon;next.hand=side;next.tick=GetTickCount();
        std::uintptr_t name=0;
        if(Read(weapon+4,name)&&name)Read(name,next.weaponName);
        next.weaponName[sizeof(next.weaponName)-1]='\0';
        AcquireSRWLockExclusive(&stateLock);
        next.expectedMuzzle=expected?expected->muzzle:aimFrame.hand[side].muzzle;
        next.expectedDirection=expected?expected->direction:aimFrame.hand[side].direction;
        latestShot=next;shotRecords.Begin(next);TraceEvent(NativeWeapon::TraceEvent::Kind::Shot,next);
        ReleaseSRWLockExclusive(&stateLock);
        shotContext={next.serial,player,weapon,target};
    }
    ~ScopedShotTrace(){shotContext=previous;}
};
void InvalidateItem(std::uintptr_t item) {
    AcquireSRWLockExclusive(&stateLock);
    for(auto& hand:aimFrame.hand)if(hand.weapon==item)hand={};
    ReleaseSRWLockExclusive(&stateLock);
}
void InvalidateHand(std::uintptr_t player,int side) {
    if(side<0||side>1)return;
    AcquireSRWLockExclusive(&stateLock);
    if(aimFrame.hand[side].player==player)aimFrame.hand[side]={};
    ReleaseSRWLockExclusive(&stateLock);
}
bool Point(std::uintptr_t player,std::uintptr_t item,int side,Vec3& output,NativeWeapon::Rejection* detail=nullptr,
           bool requireTrigger=false) {
    using Failure=NativeWeapon::PointFailure;
    NativeWeapon::Rejection diagnostic;
    diagnostic.player=player;diagnostic.weapon=item;diagnostic.hand=side;diagnostic.tick=GetTickCount();
    // If a snapshot API reports absent/stale, retain the last observed age for
    // this same player. -1 means we have never observed a valid sample here.
    if(lastRawPlayer.load()==player)diagnostic.rawAgeMs=static_cast<LONG>(diagnostic.tick-lastRawTick.load());
    if(lastRigPlayer.load()==player)diagnostic.rigAgeMs=static_cast<LONG>(diagnostic.tick-lastRigTick.load());
    const auto fail=[&](Failure why){
        diagnostic.reason=why;if(detail)*detail=diagnostic;
        if(why!=Failure::TriggerReleased)InvalidateHand(player,side);
        return false;
    };
    NativeHands::VisualTargets hands;
    NativeRig::VisualFrame rig;
    if(side<0||side>1)return fail(Failure::Hand);
    diagnostic.rawPlayer=NativeHands::Snapshot().player;
    if(diagnostic.rawPlayer!=player)return fail(Failure::TrackingOwner);
    if(!NativeHands::GetVisualTargets(hands))return fail(Failure::RawSample);
    lastRawPlayer=player;lastRawTick=hands.tick;diagnostic.rawAgeMs=static_cast<LONG>(GetTickCount()-hands.tick);
    diagnostic.rawActive=hands.active[side];
    if(!diagnostic.rawActive)return fail(Failure::RawInactive);
    if(!NativeWeaponMath::Fresh(GetTickCount(),hands.tick))return fail(Failure::RawStale);
    diagnostic.trigger=hands.trigger[side];
    if(requireTrigger&&settings.directFire) {
        Hands::TrackingFrame controls;
        if(!SampleControls(controls)||!controls.hands[side].inputValid||!Hands::Fresh(controls.hands[side].pose,GetTickCount()))
            return fail(Failure::RawSample);
        diagnostic.trigger=controls.hands[side].trigger;
    }
    if(requireTrigger) {
        if(!NativeWeaponMath::ValidTrigger(diagnostic.trigger))return fail(Failure::TriggerInvalid);
        if(!NativeWeaponMath::TriggerHeld(diagnostic.trigger))return fail(Failure::TriggerReleased);
    }
    if(!NativeRig::VisualSnapshot(rig))return fail(Failure::RigSample);
    lastRigPlayer=rig.player;lastRigTick=rig.tick;diagnostic.rigPlayer=rig.player;
    diagnostic.rigAgeMs=static_cast<LONG>(GetTickCount()-rig.tick);diagnostic.rigActive=rig.arm[side].active;
    if(rig.player!=player)return fail(Failure::RigOwner);
    // A newly equipped item can precede its first rebuilt holding skeleton.
    // Match RootHook's gate so no start/beam can use a corrected muzzle
    // while the native projectile still sees an uncorrected previous rig.
    if(!diagnostic.rigActive||!rig.arm[side].holding)return fail(Failure::RigInactive);
    if(!NativeWeaponMath::Fresh(GetTickCount(),rig.tick))return fail(Failure::RigStale);
    if(!ValidatePose(rig.arm[side].wrist,.05f))return fail(Failure::WristPose);
    // Native FireRound 0x477240 obtains the item root through 0x473820.
    // Its projectile align is item+0xA0, PosBox_MuzzleExit. Read-only equipped
    // entity names confirm +0xA4 is PosBox_CartridgeEject and +0xA8 MuzzleSmoke.
    // Reuse the exact root helper, including its authored main-item correction.
    std::uint32_t alignReference=0;std::uintptr_t align=0,geometry=0;
    Vec3 local{},muzzle{},direction{};CameraPose root;
    if(!Read(item+0xA0,alignReference)||!(align=Resolve(alignReference)))return fail(Failure::MuzzleReference);
    if(!Read(align+8,geometry)||!geometry||!Read(geometry+0x24,local))return fail(Failure::MuzzleGeometry);
    originalRoot(reinterpret_cast<void*>(item),&root.basis,&root.position);
    const Basis uncorrected=root.basis;
    if(!MatchRoot(player,item,side,rig.arm[side],root))return fail(Failure::RootPose);
    if(!NativeWeaponMath::MuzzlePoint(root,local,muzzle))return fail(Failure::RootPose);
    const Vec3 offset=Subtract(muzzle,rig.arm[side].wrist.position);
    diagnostic.muzzleDistanceUnits=std::sqrt(Dot(offset,offset));
    if(diagnostic.muzzleDistanceUnits>settings.maximumMuzzleDistanceMetres*settings.unitsPerMetre)return fail(Failure::MuzzleDistance);
    // Nonidentity authored attachment bases rotate the visible barrel too.
    // Apply the same native-root delta to the wrist ray instead of allowing
    // a correctly translated laser to point away from its rendered barrel.
    CameraPose aimWrist=rig.arm[side].wrist;
    aimWrist.basis=NativeWeaponMath::Compose(aimWrist.basis,
        NativeWeaponMath::Compose(NativeWeaponMath::Inverse(uncorrected),root.basis));
    if(!NativeWeaponMath::ControllerAim(aimWrist,muzzle,settings.aimRangeMetres*settings.unitsPerMetre,
              settings.maximumMuzzleDistanceMetres*settings.unitsPerMetre,output,&direction))return fail(Failure::AimRay);
    NativeWeapon::Stats next;next.active=true;next.player=player;next.weapon=item;
    next.hand=side;next.muzzle=muzzle;next.direction=direction;next.tick=GetTickCount();
    NativeWeapon::AimTarget ray;ray.active=true;ray.player=player;ray.weapon=item;
    ray.muzzle=muzzle;ray.direction=direction;ray.tick=next.tick;
    AcquireSRWLockExclusive(&stateLock);latest=next;aimFrame.hand[side]=ray;ReleaseSRWLockExclusive(&stateLock);
    if(detail)*detail=diagnostic;
    return true;
}
void RefreshAimMarkers(std::uintptr_t actor){
    if(!aimMarkersEnabled||!installed||!enabled||!originalRoot)return;
    std::uint32_t mode=0;
    if(!Read(actor+0x1413,mode)||mode!=1)return;
    NativeWeapon::AimFrame previous;
    AcquireSRWLockShared(&stateLock);previous=aimFrame;ReleaseSRWLockShared(&stateLock);
    const auto now=GetTickCount();
    for(int side=0;side<2;++side){
        const auto item=EquippedFirearm(actor,side);
        const auto& ray=previous.hand[side];
        if(!item){
            if(ray.active)InvalidateHand(actor,side);
            continue;
        }
        // The native target callback need not run for an idle held weapon.
        // Reuse a just-published ray or sample the tracked barrel independently.
        if(ray.active&&ray.player==actor&&ray.weapon==item&&NativeWeaponMath::Fresh(now,ray.tick,12))continue;
        Vec3 target;
        Point(actor,item,side,target);
    }
}
bool PreserveAmmo(std::uintptr_t item,std::uintptr_t caller) {
    if(caller!=NativeProfile::Address(image,kDebitCaller))return false;
    unsigned char spends=0;std::int32_t before=0,credit=0;
    if(!Read(item+0xFF,spends)||!Read(item+0x83,before)){++ammoPreserveFailed;return false;}
    const auto action=NativeWeaponMath::PreserveRejectedShot(true,spends!=0,before,credit);
    if(action==NativeWeaponMath::AmmoPreservation::NotRequired)return false;
    if(action!=NativeWeaponMath::AmmoPreservation::Compensate||!Writable(item+0x83,sizeof(credit))) {
        ++ammoPreserveFailed;return false;
    }
    // No game callbacks occur between return address 477CB7 and the verified
    // debit at 477CD0. This credit is consumed immediately by that debit.
    std::memcpy(reinterpret_cast<void*>(item+0x83),&credit,sizeof(credit));
    ++ammoPreserved;return true;
}
void Rejected(NativeWeapon::Rejection detail,bool start,std::uintptr_t caller) {
    detail.atStart=start;detail.caller=caller;detail.tick=GetTickCount();
    if(start)++rejectedStarts;
    else {++rejectedShots;detail.ammoPreserved=PreserveAmmo(detail.weapon,caller);}
    ++rejected;
    AcquireSRWLockExclusive(&stateLock);lastRejection=detail;ReleaseSRWLockExclusive(&stateLock);
    const DWORD now=GetTickCount(),previous=lastLogTick.load();
    if(logger&&(!previous||now-previous>=1000)&&lastLogTick.exchange(now)==previous) {
        char line[512];
        std::snprintf(line,sizeof(line),"Native weapon reject: stage=%s reason=%u hand=%d player=%08lx weapon=%08lx caller=%08lx rawAge=%ld rigAge=%ld rawPlayer=%08lx rigPlayer=%08lx rawActive=%d rigActive=%d muzzleDistance=%.3f ammoPreserved=%d",
            start?"start":"fire",static_cast<unsigned>(detail.reason),detail.hand,
            static_cast<unsigned long>(detail.player),static_cast<unsigned long>(detail.weapon),static_cast<unsigned long>(caller),
            static_cast<long>(detail.rawAgeMs),static_cast<long>(detail.rigAgeMs),static_cast<unsigned long>(detail.rawPlayer),
            static_cast<unsigned long>(detail.rigPlayer),detail.rawActive,detail.rigActive,detail.muzzleDistanceUnits,detail.ammoPreserved);
        logger(line);
    }
}
void Gated(NativeWeapon::Rejection detail,bool start,std::uintptr_t caller) {
    detail.atStart=start;detail.caller=caller;detail.tick=GetTickCount();
    if(start)++gatedStarts;
    else {++gatedShots;detail.ammoPreserved=PreserveAmmo(detail.weapon,caller);}
    AcquireSRWLockExclusive(&stateLock);lastGate=detail;ReleaseSRWLockExclusive(&stateLock);
}
void Cancelled(NativeWeapon::Rejection detail,bool start,std::uintptr_t caller) {
    if(detail.reason==NativeWeapon::PointFailure::TriggerReleased)Gated(detail,start,caller);
    else Rejected(detail,start,caller);
}
bool Empty(std::uintptr_t item) {
    unsigned char spends=0;std::int32_t magazine=0;
    return Read(item+0xFF,spends)&&spends&&Read(item+0x83,magazine)&&magazine==0;
}
bool Busy(std::uintptr_t item,bool includeEmpty=true) {
    unsigned char reload=0,chamber=0;
    if(!Read(item+0xF8,reload)||!Read(item+0xF9,chamber)||reload||chamber)return true;
    std::uintptr_t player=0;int side=-1;
    if(CurrentPlayer(player,false)&&(side=OwnedHand(player,item))>=0&&
       NativeReload::HandBusy(player,item,static_cast<unsigned>(side)))return true;
    return includeEmpty&&Empty(item);
}
bool NativeFireMethod(std::uintptr_t item,unsigned slot,FireFn base,FireFn& method) {
    std::uintptr_t table=0,address=0;
    if(!Read(item,table)||!Read(table+slot,address)||address<NativeProfile::Address(image,0x1000)||address>=NativeProfile::Address(image,0x300000))return false;
    const auto baseAddress=slot==0x2C0?NativeProfile::Address(image,kStart):NativeProfile::Address(image,kStop);
    method=address==baseAddress?base:reinterpret_cast<FireFn>(address);return true;
}
bool ReadyBeltWeapon(std::uintptr_t item){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!IsMinigun(item)&&!NativeReference::ItemTemplateIs(item,"Rifle_M60_01",read,Resolve))return true;
    int loaded=0;
    unsigned char ready=0,disabled=0;
    if(!Read(item+0x83,loaded)||loaded<=0||!Read(item+0xFD,disabled)||disabled||!Read(item+0xF7,ready))return false;
    if(ready)return true;
    // Native Start requires the readiness byte even on an open-bolt belt
    // weapon. Set it after the trigger and reload gates, then let Start
    // drive cadence and the minigun's spin delay.
    using SetChamber=void(__thiscall*)(void*,bool);
    if(!Matching(kSetChamber,setChamberSignature,sizeof(setChamberSignature)))return false;
    reinterpret_cast<SetChamber>(NativeProfile::Address(image,kSetChamber))(reinterpret_cast<void*>(item),true);
    return Read(item+0xF7,ready)&&ready;
}
void DriveDirectFire(std::uintptr_t actor,bool allowStart,bool onLadder) {
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::WeaponControl));
    std::uintptr_t current=0;
    if(!settings.directFire||!CurrentPlayer(current,false)||current!=actor)return;
    ++directUpdates;
    std::uint32_t mode=0;unsigned char updateBlocked=0,dialog=0;
    const bool scopedView=NativeScope::Active();
    const bool scene=!onLadder&&VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::ActionViewActive()&&!NativeCamera::CinematicActive()&&Read(actor+0x1413,mode)&&(mode==1||scopedView)&&
        Read(actor+0xB4E,updateBlocked)&&!updateBlocked&&Read(actor+0x414,dialog)&&!dialog&&
        NativeCamera::InputContext()==VRIPC::kInputGame;
    Hands::TrackingFrame controls;
    const bool sampled=scene&&SampleControls(controls);
    for(int side=0;side<2;++side) {
        const auto item=EquippedFirearm(actor,side);
        const bool scopedWeapon=scopedView&&NativeScope::OwnsWeapon(actor,item);
        const bool input=sampled&&(!scopedView||scopedWeapon)&&controls.hands[side].inputValid&&
            Hands::Fresh(controls.hands[side].pose,GetTickCount())&&NativeWeaponMath::ValidTrigger(controls.hands[side].trigger);
        const bool pressed=input&&NativeWeaponMath::TriggerHeld(controls.hands[side].trigger);
        const bool reloading=item&&Busy(item,false);
        const bool empty=item&&Empty(item);
        const bool busy=reloading||empty;
        const auto& previous=fireState[side];
        if(settings.playEmpty&&pressed&&empty&&!reloading&&previous.player==actor&&
           previous.weapon==item&&previous.armed&&!previous.running)
            settings.playEmpty(static_cast<unsigned>(side));
        Vec3 target;NativeWeapon::Rejection diagnostic;
        bool poseReady=fireState[side].running;
        if(allowStart&&input&&pressed&&item&&!busy&&(fireState[side].armed||fireState[side].running)) {
            // Native scope camera owns its optical target. Its authored
            // mono view deliberately suspends the outside tracked rig;
            // requiring that rig here would make the rifle stop firing100ms
            // after entering scope. Physical trigger/freshness gates remain.
            poseReady=scopedWeapon?NativeScope::AimTarget(actor,item,target):Point(actor,item,side,target,&diagnostic);
            if(scopedWeapon&&!poseReady){
                diagnostic.reason=NativeWeapon::PointFailure::RawSample;
                diagnostic.player=actor;diagnostic.weapon=item;diagnostic.hand=side;
            }
            if(!poseReady&&fireState[side].armed&&!fireState[side].running)
                Rejected(diagnostic,true,NativeProfile::Address(image,kPlayerUpdate));
        } else if(!allowStart&&!fireState[side].running)poseReady=false;
        const auto plan=NativeWeaponMath::DirectFireStep(fireState[side],actor,item,input,pressed,poseReady,busy);
        if(plan.stopWeapon) {
            std::uintptr_t ownerNow=0;
            if(CurrentPlayer(ownerNow,false)&&ownerNow==plan.stopPlayer&&OwnedHand(ownerNow,plan.stopWeapon)==side) {
                FireFn method=nullptr;
                if(NativeFireMethod(plan.stopWeapon,0x2C4,originalStop,method)) {
                    driving=true;method(reinterpret_cast<void*>(plan.stopWeapon));driving=false;++directStops[side];
                }
            }
        }
        if(plan.start&&allowStart) {
            // Native Start owns burst/chamber/cadence and immediately calls
            // the native updater when appropriate. No shared mouse edge,
            // weapon-state +FA bit or hand selection is involved here.
            FireFn method=nullptr;
            if(NativeFireMethod(item,0x2C0,originalStart,method)&&ReadyBeltWeapon(item)) {
                originalTarget(reinterpret_cast<void*>(item),&target);
                driving=true;method(reinterpret_cast<void*>(item));driving=false;
                ++directStarts[side];++starts;
            } else {fireState[side].running=false;fireState[side].armed=false;}
        }
        directArmed[side]=fireState[side].armed;directRunning[side]=fireState[side].running;
    }
}
void StopForReload(std::uintptr_t player,std::uintptr_t item,unsigned side) {
    if(side>1||OwnedHand(player,item)!=static_cast<int>(side))return;
    // The native stop also starts the firearm's end-of-fire sound. A quiet
    // Grip release must not create that world sound for an idle gun.
    std::uint32_t queuedShots=0;
    unsigned char nativeFiring=0;
    std::array<std::uint32_t,4> sound{};
    const bool readState=Read(item+0x8B,queuedShots)&&Read(item+0xFA,nativeFiring)&&Read(item+0xAC,sound);
    const bool driven=fireState[side].weapon==item&&fireState[side].running;
    // AC/B0/B8 belong to the firing cycle. B4 is the already-playing tail.
    const bool mustStop=driven||!readState||queuedShots||nativeFiring||sound[0]||sound[1]||sound[3];
    FireFn method=nullptr;
    if(mustStop&&NativeFireMethod(item,0x2C4,originalStop,method)) {
        driving=true;method(reinterpret_cast<void*>(item));driving=false;++directStops[side];
    }
    fireState[side].running=false;fireState[side].armed=false;
    directRunning[side]=false;directArmed[side]=false;
}
void __fastcall PlayerUpdateHook(void* object,void*) {
    if(inPlayerUpdate){originalPlayerUpdate(object);return;}
    inPlayerUpdate=true;
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    const bool ownsReload=OwnsTrackedReload(actor);
    using ReloadPolicy=NativeReload::StockPolicy;
    const auto policy=ownsReload&&NativeReload::ButtonOnly()&&!NativeCamera::ActionViewActive()&&
        !NativeCamera::CinematicActive()&&NativeCamera::InputContext()==VRIPC::kInputGame?
        ReloadPolicy::ButtonOnly:ReloadPolicy::Native;
    // The stock updater can enter climbing or dying and request a refill
    // before returning. Check the live owned action at the native call too.
    const NativeReload::StockReloadScope stockReload(ownsReload?actor:0,policy,&ReloadBlockedByPlayerAction);
    const auto blockReload=[&]{return ownsReload&&ReloadBlockedByPlayerAction(actor);};
    // Stop old bursts before the player/weapon updater can spend a round.
    // Start new physical edges after native input/action handling, while the
    // validated muzzle and previously rendered tracked wrist remain fresh.
    DriveDirectFire(actor,false,OnOwnedLadder(actor));
    const bool physical=NativeReload::PhysicalEnabled(),interactions=NativeInteractions::Enabled();
    Hands::TrackingFrame controls;
    // Poll once so a Grip edge cannot arrive after the pocket gets its turn
    // yet before this same game update attempts a world pickup.
    const bool sampled=(physical||interactions)&&SampleControls(controls);
    if(physical){
        NativeHands::VisualTargets hands;
        NativeReload::PhysicalPose pose;
        pose.reference=static_cast<std::uint32_t>(VRBridge::RecenterAck());
        const bool haveHands=NativeHands::GetVisualTargets(hands)&&hands.player==actor;
        if(haveHands){
            pose.head=hands.headPose;
            for(unsigned side=0;side<2;++side){pose.hand[side]=hands.freePose[side];pose.valid[side]=hands.active[side];}
        }
        constexpr unsigned touchY=0x200u;
        const bool actions=NativeInteractions::WheelView().open||(sampled&&(controls.hands[0].buttons&touchY));
        const bool scoped=sampled&&NativeScope::Active()&&ScopeReloadPose(actor,controls,pose);
        pose.suspendGestures=actions||NativeCamera::ActionViewActive()||(NativeScope::PanelActive()&&!scoped);
        const bool gameplay=settings.directFire&&enabled&&VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::CinematicActive()&&
            NativeCamera::InputContext()==VRIPC::kInputGame&&!blockReload();
        if(interactions&&sampled&&gameplay&&haveHands&&!pose.suspendGestures){
            const auto priority=NativeInteractions::PickupGripPriority(actor,hands,controls);
            pose.foregripMask=priority.foregrip;
            pose.heldForegripMask=priority.heldForegrip;
            pose.floorGripMask=priority.floor;
        }
        NativeReload::TickPhysical(actor,sampled?&controls:nullptr,pose,gameplay,
            interactions&&NativeInteractions::Snapshot().dragged,&StopForReload,&NativeWeapon::RefreshRenderedRoot);
    }
    // One native game-thread interaction poll; reuse the exact host/heartbeat
    // reader used by independent firing. Native drag can own a third-person
    // camera, so its release must remain readable outside the FPS fire gate.
    if(interactions) {
        const bool gameplay=VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::CinematicActive()&&
            NativeCamera::InputContext()==VRIPC::kInputGame;
        NativeInteractions::Tick(actor,sampled?&controls:nullptr,gameplay&&!NativeScope::PanelActive());
    }
    FinishAimAfterHandChange(actor);
    {
        // Observe the empty magazine BEFORE the native update can refill or
        // chamber it. Otherwise a complete native transition inside Update
        // can evade the post-update F8/F9/empty gates and keep an old burst.
        Hands::TrackingFrame reloadControls;
        const bool sampled=SampleControls(reloadControls);
        NativeReload::Tick(actor,sampled?&reloadControls:nullptr,settings.directFire&&enabled&&VRBridge::Requested()&&VRBridge::Ready()&&
            !NativeCamera::ActionViewActive()&&!NativeCamera::CinematicActive()&&!NativeScope::Active()&&
            NativeCamera::InputContext()==VRIPC::kInputGame&&!blockReload(),&StopForReload);
    }
    {
        Hands::TrackingFrame meleeControls;
        const bool sampled=SampleControls(meleeControls);
        NativeMelee::Begin(actor,sampled?&meleeControls:nullptr,
            settings.directFire&&enabled&&VRBridge::Requested(),
            VRBridge::Ready()&&!NativeCamera::CinematicActive()&&NativeCamera::InputContext()==VRIPC::kInputGame,
            static_cast<std::uint32_t>(VRBridge::RecenterAck()),&NativeInteractions::PrepareFinisher,
            NativeInteractions::Snapshot().dragged!=0);
        // Native actions can grab a hand item during this update. Concealment
        // belongs to the observer queries, so stock actions see the real slot.
        originalPlayerUpdate(object);
        NativeMelee::End();
    }
    // Mission completion can revoke the player/reference collection inside
    // the original update. Do not enter native scope/reload/geometry methods
    // with that previous scene's actor, even while its bytes remain readable.
    std::uintptr_t current=0;
    if(!CurrentPlayer(current,false)||current!=actor||
       !NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);})) {
        NativeReload::CancelPhysical();
        for(unsigned side=0;side<2;++side){fireState[side]={};directArmed[side]=directRunning[side]=false;}
        AcquireSRWLockExclusive(&stateLock);aimFrame={};latest.active=false;ReleaseSRWLockExclusive(&stateLock);
        inPlayerUpdate=false;return;
    }
    NativeReticleTrace::ObserveGameThread();
    {
        Hands::TrackingFrame scopeControls;
        const bool sampled=SampleControls(scopeControls);
        NativeScope::Tick(actor,sampled?&scopeControls:nullptr,VRBridge::Requested()&&VRBridge::Ready()&&
            NativeCamera::InputContext()==VRIPC::kInputGame&&!blockReload());
        NativeReload::Tick(actor,sampled?&scopeControls:nullptr,settings.directFire&&enabled&&VRBridge::Requested()&&VRBridge::Ready()&&
            !NativeCamera::ActionViewActive()&&!NativeCamera::CinematicActive()&&!NativeScope::Active()&&
            NativeCamera::InputContext()==VRIPC::kInputGame&&!blockReload(),&StopForReload);
    }
    DriveDirectFire(actor,true,OnOwnedLadder(actor));
    {
        const bool showAim=VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::ActionViewActive()&&
            !NativeCamera::CinematicActive()&&!NativeScope::Active()&&NativeCamera::InputContext()==VRIPC::kInputGame;
        if(showAim)RefreshAimMarkers(actor);
        NativeWeapon::AimFrame rays;
        AcquireSRWLockShared(&stateLock);rays=aimFrame;ReleaseSRWLockShared(&stateLock);
        NativeReticleTrace::Refresh(actor,rays,showAim);
    }
    inPlayerUpdate=false;
}
void __fastcall StopHook(void* object,void*) {
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t player=0;
    const int side=settings.directFire&&CurrentPlayer(player,false)?OwnedHand(player,item):-1;
    if(side>=0&&!driving) {
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        Hands::TrackingFrame controls;
        const bool own=fireState[side].player==player&&fireState[side].weapon==item&&fireState[side].running;
        const bool gameplay=VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::ActionViewActive()&&
            NativeCamera::InputContext()==VRIPC::kInputGame&&!OnOwnedLadder(player);
        const bool fresh=gameplay&&SampleControls(controls)&&controls.hands[side].inputValid&&
            Hands::Fresh(controls.hands[side].pose,GetTickCount());
        if(NativeWeaponMath::SuppressGlobalFireStop(caller==NativeProfile::Address(image,kGlobalStopCaller),own,gameplay,Busy(item),fresh,
               fresh&&NativeWeaponMath::TriggerHeld(controls.hands[side].trigger))) {
            ++nativeStopsSuppressed;return;
        }
        // Reloads, chamber actions and scripted stops retain ownership. They
        // cannot finish into a new controller shot until physical neutral.
        if(own){fireState[side].running=false;fireState[side].armed=false;directRunning[side]=false;directArmed[side]=false;}
    }
    originalStop(object);
}
void __fastcall TargetHook(void* object,void*,const Vec3* point) {
    if(inTarget){originalTarget(object,point);return;}
    inTarget=true;
    std::uintptr_t player=0;int side=-1;Vec3 tracked;
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    const bool managed=!NativeScope::Active()&&Managed(item,player,side);
    if(managed&&Point(player,item,side,tracked)) {
        originalTarget(object,&tracked);++targets;++handTargets[side];
    } else {if(!managed)InvalidateItem(item);originalTarget(object,point);++passthrough;}
    if(managed) {
        // Some animation paths refresh only the primary native target. Sample
        // its other equipped firearm here too, so both render-only rays stay
        // current while triggers are released. Ownership is validated on this
        // engine thread; SnapshotTargets never resolves game references.
        const int other=1-side;
        const auto otherItem=EquippedFirearm(player,other);
        if(otherItem&&otherItem!=item) {
            Vec3 unused;Point(player,otherItem,other,unused);
        } else InvalidateHand(player,other);
    }
    inTarget=false;
}
bool MissingNativeFireOwner(std::uintptr_t item) {
    std::uintptr_t table=0,getter=0;std::uint32_t reference=0;
    // The stock FireWeapon477240 calls this getter then immediately invokes
    // 440170 on its result WITHOUT a null check. Death/drop can clear +50
    // before the already queued477C10 burst reaches this call. Only the
    // verified474130 getter layout may be inspected; custom classes retain
    // their own ownership policy.
    if(!Read(item,table)||!table||!Read(table+0x204,getter)||getter!=NativeProfile::Address(image,kOwnerGetter)||
       !Read(item+0x50,reference))return false;
    return !reference||!Resolve(reference);
}
void WithdrawOwnerlessFire(std::uintptr_t item) {
    for(unsigned side=0;side<2;++side)if(fireState[side].weapon==item) {
        fireState[side].armed=fireState[side].running=false;
        directArmed[side]=directRunning[side]=false;
    }
    InvalidateItem(item);
}
void __fastcall FireHook(void* object,void*) {
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    // This guard MUST precede action/cinematic/native passthrough. In the
    // actual death dump4132, mode3 took that bypass with a detached pistol,
    // and the native owner/type query dereferenced ECX=0 at440170.
    if(MissingNativeFireOwner(item)) {
        WithdrawOwnerlessFire(item);
        PreserveAmmo(item,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));
        ++ownerlessShotsBlocked;return;
    }
    // Scripted action views retain their original native shot policy. The
    // direct driver disarms physical triggers separately at player Update.
    if(NativeCamera::ActionViewActive()){originalFire(object);++passthrough;return;}
    std::uintptr_t player=0;int side=-1;
    if(settings.directFire&&VRBridge::Requested()&&CurrentPlayer(player,false)&&(side=OwnedHand(player,item))>=0&&
       (!VRBridge::Ready()||NativeCamera::InputContext()!=VRIPC::kInputGame||OnOwnedLadder(player)||Busy(item)||
        fireState[side].player!=player||fireState[side].weapon!=item||!fireState[side].running)) {
        NativeWeapon::Rejection diagnostic;diagnostic.reason=NativeWeapon::PointFailure::DirectControl;
        diagnostic.player=player;diagnostic.weapon=item;diagnostic.hand=side;
        Gated(diagnostic,false,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return;
    }
    if(NativeScope::OwnsWeapon(player,item)) {
        Hands::TrackingFrame controls;
        const bool held=side==1&&SampleControls(controls)&&controls.hands[1].inputValid&&
            Hands::Fresh(controls.hands[1].pose,GetTickCount())&&NativeWeaponMath::ValidTrigger(controls.hands[1].trigger)&&
            NativeWeaponMath::TriggerHeld(controls.hands[1].trigger);
        Vec3 target,previous;NativeWeapon::AimTarget expected;
        using Failure=NativeWeapon::PointFailure;
        auto failure=Failure::None;
        Vec3 muzzleLocal;
        CameraPose root;
        const auto read=[](auto at,auto& value){return Read(at,value);};
        if(settings.directFire&&!held)failure=Failure::TriggerReleased;
        else if(!NativeScope::AimTarget(player,item,target)||
                !NativeReference::ItemAlignmentPoint(item,0xA0,muzzleLocal,read,Resolve))failure=Failure::RawSample;
        else if(!Read(item+0x73,previous)||!Finite(previous))failure=Failure::PreviousTarget;
        else{
            originalRoot(object,&root.basis,&root.position);
            if(!ValidatePose(root)||!NativeWeaponMath::MuzzlePoint(root,muzzleLocal,expected.muzzle))failure=Failure::RootPose;
            else{
                const auto ray=Subtract(target,expected.muzzle);
                const float length=std::sqrt(Dot(ray,ray));
                if(!std::isfinite(length)||length<1.f)failure=Failure::AimRay;
                else expected.direction=Scale(ray,1.f/length);
            }
        }
        if(failure!=Failure::None) {
            NativeWeapon::Rejection diagnostic;diagnostic.reason=failure;
            diagnostic.player=player;diagnostic.weapon=item;diagnostic.hand=side;
            Gated(diagnostic,false,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return;
        }
        originalTarget(object,&target);
        {ScopedShotTrace trace(player,item,1,target,&expected);originalFire(object);}
        if(OwnedHand(player,item)==1)originalTarget(object,&previous);
        ++shots;++handShots[1];return;
    }
    if(!Managed(item,player,side)){originalFire(object);++passthrough;return;}
    Vec3 tracked,previous;NativeWeapon::Rejection diagnostic;
    // Never release a VR shot toward the old desktop-mouse target when the
    // controller or its native muzzle is unavailable. FireStart also rejects
    // stale input before the native burst/ammunition operation can start.
    if(!Point(player,item,side,tracked,&diagnostic,true)) {
        Cancelled(diagnostic,false,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return;
    }
    if(!Read(item+0x73,previous)||!Finite(previous)) {
        diagnostic.reason=NativeWeapon::PointFailure::PreviousTarget;
        Rejected(diagnostic,false,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return;
    }
    originalTarget(object,&tracked);
    {ScopedShotTrace trace(player,item,side,tracked);originalFire(object);}
    // Preserve the game's ordinary target lifecycle outside this shot. A
    // native event could change equipment; revalidate before restoring it.
    if(OwnedHand(player,item)==side)originalTarget(object,&previous);
    ++shots;++handShots[side];
}
void __fastcall StartHook(void* object,void*) {
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    if(MissingNativeFireOwner(item)){WithdrawOwnerlessFire(item);++ownerlessStartsBlocked;return;}
    if(driving){originalStart(object);return;}
    if(NativeCamera::ActionViewActive()){originalStart(object);++passthrough;return;}
    std::uintptr_t player=0;int side=-1;
    if(settings.directFire&&VRBridge::Requested()&&CurrentPlayer(player,false)&&(side=OwnedHand(player,item))>=0&&!driving) {
        ++nativeStartsBlocked;return; // Direct game-thread driver owns edges.
    }
    if(!Managed(item,player,side)){originalStart(object);++passthrough;return;}
    Vec3 tracked;NativeWeapon::Rejection diagnostic;
    if(!Point(player,item,side,tracked,&diagnostic,true)) {
        Cancelled(diagnostic,true,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return;
    }
    originalTarget(object,&tracked);originalStart(object);++starts;
}
bool Hook(std::uintptr_t rva,void* callback,void** original) {
    return MH_CreateHook(reinterpret_cast<void*>(NativeProfile::Address(image,rva)),callback,original)==MH_OK;
}
void RemoveHooks() {
    for(const auto rva:{kTarget,kFire,kStart,kStop,kPlayerUpdate,kFireRoot,kRenderRoot,kBulletCommand,kBulletDirection,kBulletImpact})MH_RemoveHook(reinterpret_cast<void*>(NativeProfile::Address(image,rva)));
}
} // namespace

namespace NativeWeapon {
bool Install(Settings value,Log log) {
    if(installed.load())return true;
    settings=value;logger=log;enabled=settings.enabled;
    if(!settings.enabled)return true;
    if(!std::isfinite(settings.unitsPerMetre)||settings.unitsPerMetre<=0.f||settings.unitsPerMetre>100000.f||
       !std::isfinite(settings.aimRangeMetres)||settings.aimRangeMetres<1.f||settings.aimRangeMetres>1000.f||
       settings.aimRangeMetres*settings.unitsPerMetre>1000000.f||
       !std::isfinite(settings.maximumMuzzleDistanceMetres)||settings.maximumMuzzleDistanceMetres<=0.f||
       settings.maximumMuzzleDistanceMetres>2.f||
       settings.maximumMuzzleDistanceMetres*settings.unitsPerMetre>100000.f)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char targetSignature[]={0x8B,0x44,0x24,4,0x8B,0x10,0x89,0x51,0x73,0x8B,0x50,4,
        0x89,0x51,0x77,0x8B,0x40,8,0x89,0x41,0x7B,0xC2,4,0};
    const unsigned char fireSignature[]={0x81,0xEC,0x10,1,0,0,0x53,0x55,0x56,0x57,0x8B,0xF1,0x8B,6,
        0x68,0x74,0,0x20,0,0xFF,0x90,4,2,0,0,0x8B,0xC8,0xE8,0x10,0x8F,0xFC,0xFF};
    const unsigned char startSignature[]={0x53,0x56,0x8B,0xF1,0x8B,6,0xFF,0x90,0x34,2,0,0,0x85,0xC0};
    const unsigned char rootSignature[]={0x83,0xEC,0x38,0x56,0x8B,0xF1,0x8B,0x4C,0x24,0x44,0x8B,6,0x57,
        0x8B,0x7C,0x24,0x44,0x51,0x57,0x8B,0xCE,0xFF,0x90,0xD8,1,0,0};
    const unsigned char resolveSignature[]={0x8B,0x49,4,0xE9,0xC8,0x5B,0,0};
    const unsigned char ownerGetterSignature[]={0x8B,0x41,0x50,0x85,0xC0,0x75,1,0xC3,0x50,
        0xA1,0xDC,0x3D,0x79,0,0x8B,0x88,0xA5,0,0,0,0xE8,0x57,0x58,0xFB,0xFF,0xC3};
    const unsigned char itemRootSignature[]={0x53,0x55,0x56,0x57,0x8B,0xF9,0x8B,7,0xFF,0x90,4,2,0,0,
        0x8B,0xF0,0x85,0xF6};
    const unsigned char attachmentSignature[]={0x53,0x8B,0xD9,0x83,0xBB,0x13,0x14,0,0,2,0x74,0x1E};
    const unsigned char handGetSignature[]={0x8A,0x41,0x55,0x84,0xC0,0x75,3,0x33,0xC0,0xC3,
        0x8B,0x41,0x51};
    const unsigned char debitSignature[]={0x8B,0x16,0x8B,0xCE,0xFF,0x92,0xC8,2,0,0,
        0x8A,0x86,0xFF,0,0,0,0x84,0xC0,0x74,0x1E,0x8B,0x8E,0x83,0,0,0,
        0x8B,0x86,0x9C,0,0,0,0x49,0x85,0xC0,0x89,0x8E,0x83,0,0,0,0x75,7,
        0xC6,0x86,0xF7,0,0,0,0};
    const unsigned char stopSignature[]={0x56,0x6A,0x10,0x8B,0xF1,0xE8,0x96,0x81,0xFC,0xFF,0x6A,1,0x8B,0xCE,
        0xC7,0x86,0x8B,0,0,0,0,0,0,0};
    const unsigned char playerUpdateSignature[]={0x83,0xEC,0x18,0x56,0x8B,0xF1,0x8A,0x86,0x4E,0xB,0,0,0x84,0xC0,
        0xC6,0x86,0x18,0xD,0,0,1};
    const unsigned char globalStopSignature[]={0x88,0x9E,0xFA,0,0,0,0xFF,0x92,0xC4,2,0,0};
    const unsigned char renderRootSignature[]={0x83,0xEC,0x38,0x53,0x56,0x57,0x8B,0xF9,0x8B,7,
        0xFF,0x90,0xEC,1,0,0,0x8B,0xF0,0x85,0xF6,0x75,2,0x8B,0xF7};
    const unsigned char renderRootReturn[]={0x5F,0x5E,0x5B,0x83,0xC4,0x38,0xC2,0x10,0};
    const unsigned char bulletCommandSignature[]={0x66,0x8B,0x44,0x24,4,0x83,0xEC,0x0C,0x56,0x8B,0xF1,0x66,0x3B,0x46,0x55};
    const unsigned char bulletDirectionSignature[]={0x83,0xEC,0x74,0x53,0x56,0x8B,0xF1,0x8B,6,0x8D,0x4C,0x24,0x1C,0x51,0x8B,0xCE};
    const unsigned char bulletImpactSignature[]={0x81,0xEC,0xF8,0,0,0,0x53,0x55,0x56,0x8B,0xB4,0x24,8,1,0,0,0x8B,0x46,0x44};
    std::uintptr_t targetSlot=0,fireSlot=0,startSlot=0,rootSlot=0,ownerAttachment=0,stopSlot=0,updateSlot=0,renderSlot=0,ownerSlot=0;
    std::uintptr_t bulletCommandSlot=0,bulletDirectionSlot=0,bulletImpactSlot=0;
    if(!Matching(kTarget,targetSignature,sizeof(targetSignature))||!Matching(kFire,fireSignature,sizeof(fireSignature))||
       !Matching(kStart,startSignature,sizeof(startSignature))||!Matching(kFireRoot,rootSignature,sizeof(rootSignature))||
       !Matching(kResolve,resolveSignature,sizeof(resolveSignature))||
       !Matching(kOwnerGetter,ownerGetterSignature,sizeof(ownerGetterSignature))||
       !Matching(kItemRoot,itemRootSignature,sizeof(itemRootSignature))||
       !Matching(0x133520,attachmentSignature,sizeof(attachmentSignature))||
       !Matching(0x7FD50,handGetSignature,sizeof(handGetSignature))||
       !Matching(0x77CAD,debitSignature,sizeof(debitSignature))||
       !Matching(kStop,stopSignature,sizeof(stopSignature))||
       !Matching(kPlayerUpdate,playerUpdateSignature,sizeof(playerUpdateSignature))||
       !Matching(0x780FD,globalStopSignature,sizeof(globalStopSignature))||
       !Matching(kRenderRoot,renderRootSignature,sizeof(renderRootSignature))||
       !Matching(0x749D2,renderRootReturn,sizeof(renderRootReturn))||
       !Matching(kBulletCommand,bulletCommandSignature,sizeof(bulletCommandSignature))||
       !Matching(kBulletDirection,bulletDirectionSignature,sizeof(bulletDirectionSignature))||
       !Matching(kBulletImpact,bulletImpactSignature,sizeof(bulletImpactSignature))||
       !Read(NativeProfile::Address(image,kBulletVtable+0xC4),bulletCommandSlot)||bulletCommandSlot!=NativeProfile::Address(image,kBulletCommand)||
       !Read(NativeProfile::Address(image,kBulletVtable+0x138),bulletDirectionSlot)||bulletDirectionSlot!=NativeProfile::Address(image,kBulletDirection)||
       !Read(NativeProfile::Address(image,kBulletVtable+0x134),bulletImpactSlot)||bulletImpactSlot!=NativeProfile::Address(image,kBulletImpact)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x238),targetSlot)||targetSlot!=NativeProfile::Address(image,kTarget)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x204),ownerSlot)||ownerSlot!=NativeProfile::Address(image,kOwnerGetter)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x2C8),fireSlot)||fireSlot!=NativeProfile::Address(image,kFire)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x2C0),startSlot)||startSlot!=NativeProfile::Address(image,kStart)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x2C4),stopSlot)||stopSlot!=NativeProfile::Address(image,kStop)||
       !Read(NativeProfile::Address(image,kPlayerVtable+0xBC),updateSlot)||updateSlot!=NativeProfile::Address(image,kPlayerUpdate)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x68),renderSlot)||renderSlot!=NativeProfile::Address(image,kRenderRoot)||
       !Read(NativeProfile::Address(image,kWeaponVtable+0x1D8),rootSlot)||rootSlot!=NativeProfile::Address(image,kItemRoot)||
       !Read(NativeProfile::Address(image,kPlayerVtable+0x1A0),ownerAttachment)||ownerAttachment!=NativeProfile::Address(image,0x133520)) {
        if(log)log("Native weapon signatures differ; controller ballistics remains disabled.");return false;
    }
    if(settings.directFire) {
        finishNativeAim=FindNativeAimRelease();
        if(!finishNativeAim&&log)log("Native player aim release signature differs.");
    }
    if(!Hook(kTarget,reinterpret_cast<void*>(&TargetHook),reinterpret_cast<void**>(&originalTarget))||
       !Hook(kFire,reinterpret_cast<void*>(&FireHook),reinterpret_cast<void**>(&originalFire))||
       !Hook(kStart,reinterpret_cast<void*>(&StartHook),reinterpret_cast<void**>(&originalStart))||
       !Hook(kStop,reinterpret_cast<void*>(&StopHook),reinterpret_cast<void**>(&originalStop))||
       !Hook(kPlayerUpdate,reinterpret_cast<void*>(&PlayerUpdateHook),reinterpret_cast<void**>(&originalPlayerUpdate))||
       !Hook(kFireRoot,reinterpret_cast<void*>(&RootHook),reinterpret_cast<void**>(&originalRoot))||
       !Hook(kRenderRoot,reinterpret_cast<void*>(&RenderRootHook),reinterpret_cast<void**>(&originalRenderRoot))||
       !Hook(kBulletCommand,reinterpret_cast<void*>(&BulletCommandHook),reinterpret_cast<void**>(&originalBulletCommand))||
       !Hook(kBulletDirection,reinterpret_cast<void*>(&BulletDirectionHook),reinterpret_cast<void**>(&originalBulletDirection))||
       !Hook(kBulletImpact,reinterpret_cast<void*>(&BulletImpactHook),reinterpret_cast<void**>(&originalBulletImpact))) {
        RemoveHooks();return false;
    }
    for(const auto rva:{kTarget,kFire,kStart,kStop,kPlayerUpdate,kFireRoot,kRenderRoot,kBulletCommand,kBulletDirection,kBulletImpact}) {
        if(MH_EnableHook(reinterpret_cast<void*>(NativeProfile::Address(image,rva)))!=MH_OK) {
            for(const auto previous:{kTarget,kFire,kStart,kStop,kPlayerUpdate,kFireRoot,kRenderRoot,kBulletCommand,kBulletDirection,kBulletImpact})MH_DisableHook(reinterpret_cast<void*>(NativeProfile::Address(image,previous)));
            RemoveHooks();return false;
        }
    }
    installed=true;
    if(settings.directFire)NativeMelee::Install(image,log);
    const bool reloadAvailable=NativeReload::Initialize(image,log);
    if(settings.directFire&&reloadAvailable)NativeReload::SetStockInhibition(&BlockUnscopedReload);
    VRBridge::SetNativeReloadEnabled(settings.directFire&&reloadAvailable);
    NativeReticleTrace::Configure(image,settings.unitsPerMetre,settings.aimRangeMetres,log);
    if(log)log("Native left/right controller fire enabled: independent game-thread edges and renderer-matched projectile roots.");
    return true;
}
Stats Snapshot() {
    AcquireSRWLockShared(&stateLock);auto result=latest;result.rejection=lastRejection;result.gate=lastGate;
    result.latestShot=latestShot;result.traceEventsDropped=traceEvents.Dropped();ReleaseSRWLockShared(&stateLock);
    result.enabled=enabled.load();result.installed=installed.load();
    result.directFireInstalled=result.enabled&&result.installed&&settings.directFire;result.directUpdates=directUpdates.load();
    result.fireRootInstalled=result.enabled&&result.installed;
    result.shotTraceInstalled=result.enabled&&result.installed;result.tracedProjectiles=tracedProjectiles.load();
    result.traceImpacts=traceImpacts.load();result.traceRejected=traceRejected.load();
    result.leftSocketInstalled=result.enabled&&result.installed;
    result.leftSocketRendered=leftSocketRendered.load();result.leftSocketRoots=leftSocketRoots.load();
    result.leftSocketRejected=leftSocketRejected.load();result.leftSocketShiftUnits=leftSocketShiftUnits.load();
    result.rootPassthrough=rootPassthrough.load();result.rootRejected=rootRejected.load();
    result.nativeStartsBlocked=nativeStartsBlocked.load();result.nativeStopsSuppressed=nativeStopsSuppressed.load();
    result.ownerlessShotsBlocked=ownerlessShotsBlocked.load();result.ownerlessStartsBlocked=ownerlessStartsBlocked.load();
    result.active=result.active&&NativeWeaponMath::Fresh(GetTickCount(),result.tick)&&VRBridge::Requested()&&VRBridge::Ready();
    result.targets=targets.load();result.shots=shots.load();result.starts=starts.load();
    for(unsigned side=0;side<2;++side){result.handTargets[side]=handTargets[side].load();result.handShots[side]=handShots[side].load();
        result.directStarts[side]=directStarts[side].load();result.directStops[side]=directStops[side].load();
        result.directArmed[side]=directArmed[side].load();result.directRunning[side]=directRunning[side].load();
        result.matchedRoots[side]=matchedRoots[side].load();result.rootCorrectionUnits[side]=rootCorrectionUnits[side].load();}
    result.rejected=rejected.load();result.passthrough=passthrough.load();
    result.rejectedStarts=rejectedStarts.load();result.rejectedShots=rejectedShots.load();
    result.gatedStarts=gatedStarts.load();result.gatedShots=gatedShots.load();
    result.ammoPreserved=ammoPreserved.load();result.ammoPreserveFailed=ammoPreserveFailed.load();return result;
}
bool PopTraceEvent(TraceEvent& output) {
    AcquireSRWLockExclusive(&stateLock);const bool have=traceEvents.Pop(output);ReleaseSRWLockExclusive(&stateLock);
    return have;
}
bool ContactOffsets(std::uintptr_t player,unsigned hand,std::uint32_t reference,NativeHandContact::Shape& shape) {
    if(!installed||hand>1||!reference)return false;
    const auto item=Resolve(reference);
    if(!item||OwnedHand(player,item)!=static_cast<int>(hand))return false;
    CameraPose attachment,align;
    if(!RenderAttachment(player,item,static_cast<int>(hand),attachment,align)||
       !ValidatePose(attachment,.05f)||!ValidatePose(align,.05f))return false;
    const auto& wrist=NativeHandContact::LocalWrist;
    auto model=MountedRoot(wrist,attachment,align);
    if(hand==0&&!NormalizeLeftAttachment(player,item,wrist,align,model,IsMinigun(item)))return false;
    Vec3 muzzle;
    if(!NativeReference::ItemAlignmentPoint(item,0xA0,muzzle,[](auto at,auto& value){return Read(at,value);},Resolve)||
       !NativeWeaponMath::MuzzlePoint(model,muzzle,muzzle))return false;
    const auto grip=Add(model.position,NativeWeaponMath::Transform(model.basis,align.position));
    const auto barrel=Subtract(muzzle,grip);
    const float length=std::sqrt(Dot(barrel,barrel));
    const float units=settings.unitsPerMetre;
    if(!std::isfinite(length)||length<.02f*units||Dot(muzzle,muzzle)>4.f*units*units)return false;
    shape={};
    shape.firearm=true;
    shape.Push(muzzle);
    if(length>.28f*units)shape.Push(Subtract(grip,Scale(barrel,std::min(.4f,.34f*units/length))));
    Vec3 centre,extent;
    if(NativeInteractions::ContactItemBounds(item,centre,extent))shape.AddBounds(model,centre,extent);
    return true;
}
bool RefreshAim(std::uintptr_t player,std::uintptr_t item,int hand,AimTarget& output) {
    output={};std::uintptr_t current=0;int owned=-1;
    if(hand<0||hand>1||!originalRoot||!Managed(item,current,owned)||current!=player||owned!=hand||
       NativeScope::PanelActive())return false;
    Vec3 target;
    if(!Point(player,item,hand,target,nullptr,false))return false;
    AcquireSRWLockShared(&stateLock);const auto ray=aimFrame.hand[hand];ReleaseSRWLockShared(&stateLock);
    if(!ray.active||ray.player!=player||ray.weapon!=item||!NativeWeaponMath::Fresh(GetTickCount(),ray.tick))return false;
    output=ray;return true;
}
bool RefreshRenderedRoot(std::uintptr_t player,std::uintptr_t item,int hand,CameraPose& output) {
    output={};std::uintptr_t current=0;int owned=-1;NativeRig::VisualFrame rig;
    if(hand<0||hand>1||!originalRoot||!Managed(item,current,owned)||current!=player||owned!=hand||
       NativeScope::PanelActive()||!LiveRig(player,hand,rig))return false;
    CameraPose root;
    originalRoot(reinterpret_cast<void*>(item),&root.basis,&root.position);
    if(!MatchRoot(player,item,hand,rig.arm[hand],root)||!ValidatePose(root,.05f))return false;
    output=root;return true;
}
bool MinigunSupport(std::uintptr_t player,unsigned holding,const CameraPose& primary,CameraPose& support){
    if(!player||holding>1||!originalRoot||!ValidatePose(primary,.05f))return false;
    const auto hand=player+(holding?0x3AC:0x344);
    const auto other=player+(holding?0x344:0x3AC);
    unsigned char active=0,otherActive=0;
    std::uint32_t reference=0,otherRef=0;
    if(!Read(hand+0x55,active)||!active||!Read(hand+0x51,reference)||!reference||
       !Read(other+0x55,otherActive)||(otherActive&&(!Read(other+0x51,otherRef)||otherRef)))return false;
    const auto item=Resolve(reference);
    NativeRig::VisualFrame rig;
    if(!IsMinigun(item)||OwnedHand(player,item)!=static_cast<int>(holding)||
       !NativeRig::VisualSnapshot(rig)||rig.player!=player||!rig.arm[holding].active||!rig.arm[holding].holding)return false;
    // The motor is mounted through an additional native transform that can
    // differ from the skeletal forearm basis in either slot. Measure its
    // model socket against the same already-built wrist, then carry that
    // local relationship into the two new target poses.
    CameraPose root,modelSupport;
    originalRoot(reinterpret_cast<void*>(item),&root.basis,&root.position);
    if(!MatchRoot(player,item,holding,rig.arm[holding],root)||!NativeWeaponMath::MinigunSupport(root,modelSupport))return false;
    const auto relative=PhysicalReload::Local(rig.arm[holding].wrist,modelSupport);
    if(!ValidatePose(relative,.05f)||Dot(relative.position,relative.position)>.81f*settings.unitsPerMetre*settings.unitsPerMetre)return false;
    const auto posed=PhysicalReload::World(primary,relative);
    if(!ValidatePose(posed,.05f))return false;
    support=posed;return true;
}
bool BeforeHandChange(std::uintptr_t player,std::uintptr_t item,unsigned hand) {
    if(hand>1||!NativeReload::CanChangeHands(player,item)||OwnedHand(player,item)!=static_cast<int>(hand))return false;
    // Stop before Slip revokes ownership: an old-side stop after Attach
    // would be rejected and could leave the native burst running in new hand.
    StopForReload(player,item,hand);
    unsigned char aiming=0;
    if(finishNativeAim&&settings.directFire&&Read(player+0x2CB,aiming)&&aiming)pendingAimReleasePlayer=player;
    fireState[hand]={};
    InvalidateHand(player,static_cast<int>(hand));
    return true;
}
void SetAimMarkersEnabled(bool value){aimMarkersEnabled=value;}
bool SnapshotTargets(AimFrame& output) {
    output={};
    if(!installed.load()||!enabled.load()||!VRBridge::Requested()||!VRBridge::Ready()||NativeCamera::ActionViewActive()||NativeScope::Active())return false;
    const auto player=NativeHands::Snapshot().player;
    NativeHands::VisualTargets raw;NativeRig::VisualFrame rig;
    if(!player||!NativeHands::GetVisualTargets(raw)||!NativeRig::VisualSnapshot(rig)||rig.player!=player)return false;
    AimFrame copy;
    AcquireSRWLockShared(&stateLock);copy=aimFrame;ReleaseSRWLockShared(&stateLock);
    const DWORD now=GetTickCount();bool any=false;
    for(unsigned side=0;side<2;++side) {
        const auto& ray=copy.hand[side];
        if(NativeWeaponMath::AimAvailable(now,ray.tick,player,ray.player,ray.weapon,ray.active,
               raw.active[side],rig.arm[side].active,rig.arm[side].holding)&&
           NativeWeaponMath::Fresh(now,raw.tick)&&NativeWeaponMath::Fresh(now,rig.tick)) {
            output.hand[side]=ray;any=true;
        }
    }
    if(output.hand[0].active&&output.hand[1].active&&NativeWeaponMath::SharedWeaponRay(
           output.hand[0].player,output.hand[0].weapon,output.hand[1].player,output.hand[1].weapon))
        output.hand[0].active=false; // Shared long-gun ref owns one primary ray.
    return any;
}
bool SnapshotReticles(AimFrame& output) {
    AimFrame live;if(!SnapshotTargets(live)){output={};return false;}
    AimFrame surface;
    if(!NativeReticleTrace::Snapshot(surface)){output=live;return true;}
    output=live;
    for(unsigned h=0;h<2;++h)if(live.hand[h].active&&surface.hand[h].active&&
        live.hand[h].player==surface.hand[h].player&&live.hand[h].weapon==surface.hand[h].weapon)
        output.hand[h]=surface.hand[h];
    return true;
}
} // namespace NativeWeapon

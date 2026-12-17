#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_rig.hpp"
#include "native_rig_math.hpp"
#include "native_rig_fingers.hpp"
#include "native_head_skin_math.hpp"
#include "native_hands.hpp"
#include "native_body.hpp"
#include "game/camera/native_camera_owned.hpp"
#include "game/interaction/native_action_journal.hpp"
#include "game/weapons/native_melee.hpp"
#include "game/weapons/native_reload.hpp"
#include "game/interaction/native_interactions.hpp"
#include "game/weapons/native_reload_state.hpp"
#include "game/core/native_reference.hpp"
#include "game/weapons/native_weapon_math.hpp"
#include "game/core/native_perf.hpp"
#include <array>
#include <atomic>
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts native rig requires x86");
namespace {
using namespace NativeCameraMath;
using NativeRigMath::Bone;
constexpr std::uintptr_t kRigRva=0x2AC150,kGameDataRva=0x393E04,kPlayerVtableRva=0x323D80;
using FinishBones=void(__thiscall*)(void*,Bone*,std::uint32_t,void*);
FinishBones original=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},playerCalls{0},applied[2]{},rejected{0},clamped[2]{};
std::atomic<std::uint64_t> fingerFrames[2]{},restFrames[2]{};
std::atomic<std::uint64_t> nativeMeleePasses{0};
std::atomic<std::uint64_t> nativeHandAnimationPasses[2]{};
std::atomic<float> targetError[2]{};
std::atomic<std::uintptr_t> lastPlayer{0},lastBones{0},reflectionGeometry{0};
SRWLOCK visualLock=SRWLOCK_INIT;
NativeRig::VisualFrame visual;
NativeRig::AuthoredFrame authored;
struct ArmPalette {
    std::uintptr_t player=0;
    DWORD tick=0;
    unsigned count=0;
    bool changed[NativeRigMath::MaximumBones]{};
    std::array<Bone,NativeRigMath::MaximumBones> original{},tracked{},reflected{};
};
ArmPalette armPalette;
thread_local bool inHook=false;
bool ReadBytes(std::uintptr_t at,void* value,std::size_t bytes) {
    SIZE_T count=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),value,bytes,&count)&&count==bytes;
}
template<class T> bool Read(std::uintptr_t at,T& value) {
    return ReadBytes(at,&value,sizeof(value));
}
bool Matching(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes) { return bytes<=64&&NativeProfile::Match(image,rva,expected,bytes); }
bool Writable(std::uintptr_t at,std::size_t bytes) {
    MEMORY_BASIC_INFORMATION page{};
    if(!at||at+bytes<at||!VirtualQuery(reinterpret_cast<void*>(at),&page,sizeof(page))||page.State!=MEM_COMMIT||
       (page.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    const DWORD protection=page.Protect&0xff;
    return (protection==PAGE_READWRITE||protection==PAGE_WRITECOPY||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY)&&
        at+bytes<=reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize;
}
bool Player(std::uintptr_t modifier,std::uintptr_t owner,std::uint32_t primitive,Bone* bones) {
    std::uintptr_t data=0,current=0,vtable=0,nativeModifier=0,base=0;std::uint32_t mode=0,handle=0;
    unsigned char dialogue=0;
    return Read(NativeProfile::Address(image,kGameDataRva),data)&&Read(data+8,current)&&current==owner&&Read(owner,vtable)&&vtable==NativeProfile::Address(image,kPlayerVtableRva)&&
        Read(owner+0x74,nativeModifier)&&nativeModifier==modifier&&Read(owner+8,base)&&Read(base+0x68,handle)&&handle==primitive&&
        Read(owner+0x1413,mode)&&bones&&
        (mode==1||(mode<=3&&NativeCameraOwned::scriptedLever.player==owner)||
         ((mode==2||mode==3)&&Read(owner+0x414,dialogue)&&dialogue==1));
}
bool Holding(std::uintptr_t player,unsigned hand) {
    // Packed native ZIKHAND fields: this is observation only. An item owned
    // by either hand needs a closed visible grip, including non-weapons.
    const std::uintptr_t at=player+(hand==0?0x344:0x3AC);
    std::uintptr_t vtable=0;std::uint32_t bone=0,item=0;unsigned char enabled=0;
    return Read(at,vtable)&&vtable==NativeProfile::Address(image,0x319178)&&Read(at+0x56,bone)&&bone==(hand==0?0x11u:0x15u)&&
        Read(at+0x51,item)&&item!=0&&Read(at+0x55,enabled)&&enabled!=0;
}
bool SolvePlayer(std::uintptr_t modifier,Bone* bones,std::uint32_t primitive,std::uintptr_t owner) {
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::ArmIK));
    const auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    const auto sequence=NativeCameraOwned::CaptureWorldSequence(image,owner,read);
    const auto& lever=NativeCameraOwned::scriptedLever;
    const auto now=GetTickCount();
    const auto elapsed=now-lever.tick;
    const bool reach=sequence.kind==NativeCameraOwned::WorldAction::Lever&&(lever.job||elapsed<NativeCameraOwned::LeverReachMs);
    if(sequence.kind!=NativeCameraOwned::WorldAction::None&&!reach){
        // The stock clips already drive the hands to the rung, lock or switch.
        NativeRig::Suspend();return true;
    }
    if(!reach&&NativeMelee::AnimationOwnsArms(owner)){
        // The native action already authored the swing/charge/finisher here.
        // Leave both original arm subtrees byte-for-byte intact; never freeze
        // an attack at controller coordinates or publish the previous aim ray.
        NativeRig::Suspend();++nativeMeleePasses;return true;
    }
    NativeHands::VisualTargets tracked;
    if(!reach&&(!NativeHands::GetVisualTargets(tracked)||tracked.player!=owner))return false;
    unsigned char dialogue=0;
    Read(owner+0x414,dialogue);
    if(!reach&&tracked.dialogue!=(dialogue==1))return false;
    // Native reload/chamber actions retain their own arm until completion,
    // including the first render before F8/F9 is set. The other hand remains
    // tracked; stale controller wrist/support caches cannot move this item.
    const auto resolve=[&](std::uint32_t reference)->std::uintptr_t{
        const auto database=reference?NativeReference::Database(image,read):0;
        using Resolve=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
        return database?reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(
            reinterpret_cast<void*>(database),reference):0;
    };
    const bool nativeHand[2]={NativeReloadState::CaptureHand(image,owner,0,read),
        NativeReloadState::CaptureHand(image,owner,1,read)};
    const int minigunHand=tracked.minigunHand;
    for(unsigned hand=0;hand<2;++hand)if(nativeHand[hand])++nativeHandAnimationPasses[hand];
    CameraPose root;
    if(!NativeBody::WorldRoot(owner,read,root))return false;
    std::uintptr_t engine=0,render=0,resources=0;std::uint32_t count=0,definitions=0,lookup=0;
    if(!Read(modifier+0xD,count)||count<2||count>NativeRigMath::MaximumBones||
       !Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0x18AE,render)||!Read(render+0x20,resources)||!resources||
       !Read(resources+primitive+0x88,definitions)||!definitions||!Read(resources+primitive+0x8C,lookup)||!lookup||
       !Writable(reinterpret_cast<std::uintptr_t>(bones),count*sizeof(Bone)))return false;
    std::array<std::uint32_t,NativeRigMath::MaximumBones> parents{};
    std::array<Bone,NativeRigMath::MaximumBones> working,next;
    std::array<NativeRigFingers::Definition,NativeRigMath::MaximumBones> definitionData;
    std::array<std::uint8_t,0x60> boneLookup;
    // One coherent read of each native array avoids hundreds of VM queries
    // per animation stage and mixed-frame bone samples.
    if(!ReadBytes(resources+definitions,definitionData.data(),count*sizeof(NativeRigFingers::Definition))||
       !ReadBytes(resources+lookup,boneLookup.data(),boneLookup.size())||
       !ReadBytes(reinterpret_cast<std::uintptr_t>(bones),working.data(),count*sizeof(Bone)))return false;
    for(unsigned i=0;i<count;++i) {
        parents[i]=definitionData[i].parent;
        if(i&&parents[i]>=i)return false;
    }
    if(reach){
        const unsigned hand=Holding(owner,1)&&!Holding(owner,0)?0:1;
        const unsigned id=hand?0x13:0xF;
        const unsigned upper=boneLookup[id],lower=boneLookup[id+1],wrist=boneLookup[id+2];
        CameraPose handle;
        if(upper>=count||wrist>=count||!NativeBody::WorldRoot(lever.owner,read,handle))return false;
        const float units=lever.units;
        const auto from=NativeRigMath::ToWorld(root,working[wrist]).position;
        const auto shoulder=NativeRigMath::ToWorld(root,working[upper]).position;
        const auto handleOffset=Subtract(handle.position,shoulder);
        if(Dot(handleOffset,handleOffset)>2.56f*units*units)return false;
        const auto ease=[](float t){t=std::clamp(t,0.f,1.f);return t*t*(3.f-2.f*t);};
        const float returning=lever.job?(lever.returnTick?ease((now-lever.returnTick)/static_cast<float>(NativeCameraOwned::LeverReturnMs)):0.f):
            ease((static_cast<float>(elapsed)-500.f)/440.f);
        const float extension=ease(elapsed/230.f)*(1.f-returning);
        const float pull=lever.job?ease((static_cast<float>(elapsed)-460.f)/620.f):ease((static_cast<float>(elapsed)-230.f)/270.f);
        auto toward=Subtract(shoulder,handle.position);toward.y=0.f;
        const float range=std::hypot(toward.x,toward.z);
        if(range>.01f)toward=Scale(toward,1.f/range);
        const auto contact=Add(handle.position,Add(Scale(toward,(.055f+pull*.10f)*units),{0,(.07f-pull*.10f)*units,0}));
        const auto wristWorld=Add(from,Scale(Subtract(contact,from),extension));
        CameraPose target{working[wrist].basis,NativeRigMath::ToModel(root,{root.basis,wristWorld}).position};
        NativeRigMath::Result solved;
        if(!NativeRigMath::SolveArm(working.data(),parents.data(),count,upper,lower,wrist,target,
            {hand?-.75f:.75f,-.7f,.45f},next.data(),solved))return false;
        if(!Holding(owner,hand))NativeRigFingers::PoseFreeHand(next.data(),parents.data(),definitionData.data(),boneLookup.data(),
            count,wrist,hand,extension*(.25f+.45f*pull),0.f);
        for(unsigned i=upper;i<count;++i)if(NativeRigMath::Descendant(i,upper,parents.data()))bones[i]=next[i];
        NativeRig::Suspend();
        if(NativeActionJournal::enabled){
            static DWORD last=0;
            if(now-last>=28){
                last=now;
                NativeActionJournal::Event event;
                event.phase="lever.arm";event.detail=solved.clamped?"reach clamped to arm length":"reach applied to drawn skeleton";
                event.action=static_cast<unsigned>(sequence.kind);event.player=owner;event.object=sequence.object;event.eye=hand;
                event.job=lever.job;event.flags=lever.returnTick?1u:0u;
                event.native=handle.position;event.eyes=from;event.tracked=NativeRigMath::ToWorld(root,next[wrist]).position;
                NativeActionJournal::Record(event);
            }
        }
        return true;
    }
    NativeRig::AuthoredFrame originalPose;
    const unsigned leftWrist=boneLookup[0x11],rightWrist=boneLookup[0x15];
    if(!nativeHand[0]&&!nativeHand[1]&&leftWrist<count&&rightWrist<count&&
       NativeRigFingers::Named(definitionData[leftWrist],"LEFT_HAND")&&
       NativeRigFingers::Named(definitionData[rightWrist],"RIGHT_HAND")&&Holding(owner,1)&&
       Read(owner+0x3AC+0x51,originalPose.rightReference)) {
        originalPose.wrist[0]=NativeRigMath::ToWorld(root,working[leftWrist]);
        originalPose.wrist[1]=NativeRigMath::ToWorld(root,working[rightWrist]);
        if(ValidatePose(originalPose.wrist[0],.05f)&&ValidatePose(originalPose.wrist[1],.05f)) {
            originalPose.player=owner;originalPose.tick=GetTickCount();
        }
    }
    AcquireSRWLockExclusive(&visualLock);authored=originalPose;ReleaseSRWLockExclusive(&visualLock);
    NativeRig::VisualFrame rendered;rendered.tick=tracked.tick;rendered.player=owner;rendered.bones=reinterpret_cast<std::uintptr_t>(bones);
    const auto originalBones=working;
    const float trackedUnits=tracked.unitsPerMetre;
    std::uint32_t standing=0;
    std::array<Bone,NativeRigMath::MaximumBones> rest;
    const bool hasRest=Read(resources+primitive+0x80,standing)&&standing&&
        ReadBytes(resources+standing,rest.data(),count*sizeof(Bone));
    struct ArmAnchor {unsigned torso=0,clavicle=0;bool valid=false;};
    const auto restAnchor=[&](unsigned upper,unsigned lower,unsigned wrist,unsigned side){
        ArmAnchor anchor;
        if(!hasRest||!upper||upper>=lower||lower>=wrist||wrist>=count||parents[lower]!=upper||parents[wrist]!=lower)
            return anchor;
        const auto clavicle=parents[upper];
        const bool named=NativeRigFingers::Named(definitionData[clavicle],side?"RIGHT_CLAVICLE":"LEFT_CLAVICLE");
        const auto torso=named?parents[clavicle]:clavicle;
        const auto valid=[](const Bone& bone){return ValidatePose({bone.basis,bone.position},.05f);};
        const bool sound=valid(rest[torso])&&valid(originalBones[torso])&&valid(rest[clavicle])&&
            valid(rest[upper])&&valid(rest[lower])&&valid(rest[wrist]);
        return ArmAnchor{torso,clavicle,sound};
    };
    const auto armReach=[](const auto& palette,unsigned upper,unsigned lower,unsigned wrist){
        return NativeArmMath::Length(Subtract(palette[lower].position,palette[upper].position))+
            NativeArmMath::Length(Subtract(palette[wrist].position,palette[lower].position));
    };
    const int minigunSupport=minigunHand>=0&&!nativeHand[0]&&!nativeHand[1]?1-minigunHand:-1;
    auto reflected=originalBones;
    bool changed[NativeRigMath::MaximumBones]{};
    bool any=false,mirrorAvailable=false;
    std::array<Bone,NativeRigMath::MaximumBones> mirrorArm;
    for(unsigned slot=0;slot<2;++slot){
        const unsigned hand=minigunHand==1?1-slot:slot;
        if(!tracked.active[hand]||nativeHand[hand])continue;
        const unsigned id=hand==0?0xF:0x13;
        const unsigned upper=boneLookup[id],lower=boneLookup[id+1],wrist=boneLookup[id+2];
        auto grip=NativeReload::SupportGrip(owner,hand);
        NativeHandGeometry::AmmoBox box;
        const bool holdingAmmo=NativeInteractions::AmmoGrip(owner,hand,box);
        const auto sideFlag=1u<<hand;
        auto wristPose=grip.guided&&!(tracked.guidedContactMask&sideFlag)?grip.wrist:tracked.pose[hand];
        const bool supportingMinigun=minigunSupport==static_cast<int>(hand)&&!holdingAmmo&&!grip.guided;
        if(supportingMinigun){
            const auto& primary=rendered.arm[1-hand];
            if(primary.active){
                const auto offset=PhysicalReload::Local(tracked.pose[1-hand],tracked.pose[hand]);
                wristPose=PhysicalReload::World(primary.wrist,offset);
            }
        }else if(static_cast<int>(hand)==minigunHand&&minigunSupport>=0&&!tracked.contactMask){
            // Move the shared grip inward if the free arm cannot reach it.
            const auto supportId=minigunSupport?0x13u:0xFu;
            const unsigned upperSupport=boneLookup[supportId],lowerSupport=boneLookup[supportId+1],wristSupport=boneLookup[supportId+2];
            if(upperSupport<lowerSupport&&lowerSupport<wristSupport&&wristSupport<count&&
               parents[lowerSupport]==upperSupport&&parents[wristSupport]==lowerSupport){
                const auto anchor=restAnchor(upperSupport,lowerSupport,wristSupport,static_cast<unsigned>(minigunSupport));
                const auto& palette=anchor.valid?rest:originalBones;
                const auto shoulder=anchor.valid?NativeRigMath::AttachRestBone(rest[anchor.torso],
                    originalBones[anchor.torso],rest[upperSupport]).position:originalBones[upperSupport].position;
                const float reach=armReach(palette,upperSupport,lowerSupport,wristSupport);
                const auto predicted=NativeRigMath::ToModel(root,tracked.pose[minigunSupport]).position;
                const float retract=minigunHand==0?.46f:.24f;
                const auto reachable=NativeRigMath::FollowReach(predicted,shoulder,reach,retract*trackedUnits);
                wristPose.position=Add(wristPose.position,NativeRigMath::Transform(root.basis,Subtract(reachable,predicted)));
            }
        }
        const CameraPose target=NativeRigMath::ToModel(root,wristPose);
        NativeRigMath::Result solved;
        const Vec3 pole={hand==0?.75f:-.75f,-.7f,.45f};
        const auto anchor=restAnchor(upper,lower,wrist,hand);
        if(anchor.valid){
            NativeRigMath::SetArmRest(working.data(),rest.data(),parents.data(),count,
                anchor.torso,anchor.clavicle,upper,lower,wrist);
            if(anchor.clavicle!=anchor.torso)
                NativeRigMath::ReachWithClavicle(working.data(),parents.data(),count,anchor.clavicle,upper,
                    target.position,armReach(rest,upper,lower,wrist),.42f);
        }
        // A deeply folded elbow produces crossing sleeves even though the
        // bones still meet. Use a small anatomical limit at the wrist while
        // the entire shoulder joint remains attached to the torso.
        // Let a wrist blocked by a wall tuck in further than an ordinary
        // free hand. The minimum reach must not extend it back into COLI.
        const bool pairedMinigun=supportingMinigun||(minigunSupport>=0&&minigunHand==0&&hand==0);
        const float minimumReach=grip.guided||pairedMinigun?0.f:((tracked.contactMask&sideFlag)?.04f:.125f)*trackedUnits;
        if(!NativeRigMath::SolveArm(working.data(),parents.data(),count,upper,lower,wrist,target,pole,next.data(),solved,minimumReach)) {
            if(anchor.valid)working[anchor.clavicle]=originalBones[anchor.clavicle];
            for(unsigned i=upper;i<count;++i)if(NativeRigMath::Descendant(i,upper,parents.data()))
                working[i]=originalBones[i];
            continue;
        }
        const bool wrapped=holdingAmmo?NativeRigFingers::WrapAmmo(next.data(),parents.data(),definitionData.data(),
            boneLookup.data(),count,wrist,hand,trackedUnits,box):
            grip.curl>0.f&&NativeRigFingers::WrapMagazine(next.data(),parents.data(),definitionData.data(),
                boneLookup.data(),count,wrist,hand,grip.units,grip.shape,grip.curl,grip.pinch);
        const bool holding=Holding(owner,hand);
        if(!holding&&!wrapped)NativeRigFingers::PoseFreeHand(next.data(),parents.data(),definitionData.data(),
            boneLookup.data(),count,wrist,hand,supportingMinigun?1.f:tracked.grip[hand],supportingMinigun?0.f:tracked.trigger[hand]);
        if(holding&&!wrapped&&tracked.trigger[hand]>.08f){
            std::uint32_t reference=0,projectile=0;
            if(Read(owner+(hand?0x3AC:0x344)+0x51,reference)){
                const auto item=resolve(reference);
                if(NativeWeaponMath::WeaponClass(item,read)&&Read(item+0xA0,projectile)&&projectile)
                    NativeRigFingers::PoseTrigger(next.data(),parents.data(),definitionData.data(),
                        boneLookup.data(),count,wrist,hand,tracked.trigger[hand]);
            }
        }
        // The reflection uses the same controller target with the native
        // shoulder and arm lengths. Carry the finger pose over in wrist space.
        NativeRigMath::Result reflection;
        const bool mirrorSolved=NativeRigMath::SolveArm(originalBones.data(),parents.data(),count,upper,lower,wrist,
            target,pole,mirrorArm.data(),reflection);
        if(mirrorSolved){
            mirrorAvailable=true;
            for(unsigned i=wrist;i<count;++i)if(NativeRigMath::Descendant(i,wrist,parents.data()))
                reflected[i]=next[i];
            NativeRigMath::RebaseWrist(reflected.data(),parents.data(),count,wrist,mirrorArm[wrist]);
        }
        if(anchor.valid&&anchor.clavicle!=anchor.torso){
            std::memcpy(bones+anchor.clavicle,next.data()+anchor.clavicle,sizeof(Bone));
            changed[anchor.clavicle]=mirrorSolved;
        }
        for(unsigned i=upper;i<count;++i)if(NativeRigMath::Descendant(i,upper,parents.data())) {
            if(mirrorSolved&&!NativeRigMath::Descendant(i,wrist,parents.data()))reflected[i]=mirrorArm[i];
            std::memcpy(bones+i,next.data()+i,sizeof(Bone));
            changed[i]=mirrorSolved;
        }
        working=next;
        auto& arm=rendered.arm[hand];arm.active=true;arm.holding=holding||wrapped||supportingMinigun;
        arm.shoulder=Add(root.position,NativeRigMath::Transform(root.basis,solved.joints.shoulder));
        arm.elbow=Add(root.position,NativeRigMath::Transform(root.basis,solved.joints.elbow));
        arm.wrist=NativeRigMath::ToWorld(root,working[wrist]);
        if(holdingAmmo)NativeInteractions::FollowAmmoGrip(owner,hand,arm.wrist);
        arm.fingersValid=NativeRigFingers::Capture(root,working.data(),definitionData.data(),
            boneLookup.data(),count,wrist,hand,arm.fingers);
        if(arm.fingersValid)++fingerFrames[hand];
        targetError[hand]=NativeArmMath::Length(Subtract(arm.wrist.position,wristPose.position));
        if(solved.clamped)++clamped[hand];
        if(anchor.valid)++restFrames[hand];
        ++applied[hand];any=true;
    }
    AcquireSRWLockExclusive(&visualLock);
    visual=rendered;
    armPalette.count=any?count:0;
    if(any) {
        armPalette.player=owner;armPalette.tick=GetTickCount();
        std::memcpy(armPalette.changed,changed,count*sizeof(bool));
        for(unsigned i=0;i<count;++i)if(changed[i]) {
            armPalette.original[i]=originalBones[i];
            armPalette.tracked[i]=working[i];
            armPalette.reflected[i]=reflected[i];
        }
    }
    ReleaseSRWLockExclusive(&visualLock);
    std::uintptr_t geometry=0;
    if(mirrorAvailable)Read(owner+8,geometry);
    reflectionGeometry=geometry;
    return any||nativeHand[0]||nativeHand[1];
}
void __fastcall FinishHook(void* modifier,void*,Bone* bones,std::uint32_t primitive,void* owner) {
    ++calls;
    original(modifier,bones,primitive,owner);
    if(inHook||!Player(reinterpret_cast<std::uintptr_t>(modifier),reinterpret_cast<std::uintptr_t>(owner),primitive,bones))return;
    ++playerCalls;lastPlayer=reinterpret_cast<std::uintptr_t>(owner);lastBones=reinterpret_cast<std::uintptr_t>(bones);
    inHook=true;
    if(!SolvePlayer(reinterpret_cast<std::uintptr_t>(modifier),bones,primitive,reinterpret_cast<std::uintptr_t>(owner))){
        NativeRig::Suspend();++rejected;
    }
    inHook=false;
}
} // namespace
namespace NativeRig {
bool Install(bool enabled,Log log) {
    if(installed)return true;
    if(!enabled)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char signature[]={0x83,0xEC,0x30,0x53,0x56,0x57,0x8B,0xF1,0xE8,0x93,0xE2,0xFF,0xFF};
    const unsigned char caller[]={0x57,0x50,0x8B,0xCB,0xE8,0x17,0xA7,0,0,0x50,0x8B,0xCE,0xE8,0x8F,0xC3,0xFF,0xFF};
    if(!Matching(kRigRva,signature,sizeof(signature))||!Matching(0x2AFDB0,caller,sizeof(caller))) {
        if(log)log("Native rig signatures differ; original skeleton retained.");return false;
    }
    void* target=reinterpret_cast<void*>(NativeProfile::Address(image,kRigRva));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&FinishHook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    installed=true;
    if(log)log("Native player skeleton hook enabled after constraints and before skin/shadow palettes (6AC150).");
    return true;
}
void Suspend(){
    reflectionGeometry=0;
    AcquireSRWLockExclusive(&visualLock);visual={};authored={};armPalette.count=0;ReleaseSRWLockExclusive(&visualLock);
}
std::uintptr_t ReflectionGeometry(){return reflectionGeometry.load();}
bool ApplyReflectionPalette(std::uintptr_t player,std::uintptr_t bones,unsigned count,NativeHeadSkinMath::Matrix* palette) {
    if(!palette||!count)return false;
    std::array<Bone,NativeRigMath::MaximumBones> live;
    AcquireSRWLockShared(&visualLock);
    const bool matching=armPalette.player==player&&armPalette.count==count&&
        GetTickCount()-armPalette.tick<=100&&ReadBytes(bones,live.data(),count*sizeof(Bone));
    bool applied=false;
    if(matching)for(unsigned i=0;i<count;++i)if(armPalette.changed[i]){
        if((std::memcmp(&live[i],&armPalette.tracked[i],sizeof(Bone))&&
            std::memcmp(&live[i],&armPalette.original[i],sizeof(Bone)))||
           !NativeHeadSkinMath::Repose(palette[i],live[i],armPalette.reflected[i])){
            applied=false;break;
        }
        applied=true;
    }
    ReleaseSRWLockShared(&visualLock);
    return applied;
}
bool VisualSnapshot(VisualFrame& output) {
    AcquireSRWLockShared(&visualLock);const auto copy=visual;ReleaseSRWLockShared(&visualLock);
    const DWORD now=GetTickCount();
    if(static_cast<LONG>(now-copy.tick)<0||now-copy.tick>100||(!copy.arm[0].active&&!copy.arm[1].active))return false;
    output=copy;return true;
}
bool AuthoredSnapshot(AuthoredFrame& output) {
    AcquireSRWLockShared(&visualLock);const auto copy=authored;ReleaseSRWLockShared(&visualLock);
    if(!copy.player||!copy.rightReference||GetTickCount()-copy.tick>100)return false;
    output=copy;return true;
}
Stats Snapshot() {
    Stats result;result.installed=installed;result.calls=calls;result.playerCalls=playerCalls;result.rejected=rejected;result.player=lastPlayer;result.bones=lastBones;
    result.nativeMeleePasses=nativeMeleePasses;
    for(unsigned hand=0;hand<2;++hand)result.nativeHandAnimationPasses[hand]=nativeHandAnimationPasses[hand];
    for(unsigned hand=0;hand<2;++hand){result.applied[hand]=applied[hand];result.clamped[hand]=clamped[hand];result.targetError[hand]=targetError[hand];result.fingerFrames[hand]=fingerFrames[hand];}
    for(unsigned hand=0;hand<2;++hand)result.restFrames[hand]=restFrames[hand];
    return result;
}
} // namespace NativeRig

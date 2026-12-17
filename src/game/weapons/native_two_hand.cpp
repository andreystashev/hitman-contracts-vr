#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "native_two_hand.hpp"
#include "native_reload.hpp"
#include "native_two_hand_math.hpp"
#include "native_weapon_math.hpp"
#include "game/camera/native_camera.hpp"
#include "game/character/native_rig.hpp"
#include "game/character/native_rig_math.hpp"
#include "game/character/native_hands_math.hpp"
#include "game/core/vr_bridge.hpp"
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts two-hand native ownership requires x86");
namespace {
using namespace NativeCameraMath;
std::uintptr_t image=0;
NativeTwoHand::Settings settings;
bool configured=false;
NativeTwoHandMath::Gesture gesture;
SRWLOCK statsLock=SRWLOCK_INIT;
NativeTwoHand::Stats stats;
std::uintptr_t supportPlayer=0,supportWeapon=0;
CameraPose opticalSupport;
bool haveOpticalSupport=false;
bool opticalSession=false;
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
template<class T>bool Read(std::uintptr_t at,T& output) {
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&output,sizeof(output),&got)&&got==sizeof(output);
}
bool Match(std::uintptr_t rva,const unsigned char* bytes,std::size_t count) { return count<=32&&NativeProfile::Match(image,rva,bytes,count); }
std::uintptr_t Resolve(std::uint32_t reference) {
    std::uintptr_t engine=0,database=0,locator=0;
    if(!reference||!Read(NativeProfile::Address(image,0x393DDC),engine)||!engine||!Read(engine+0xA5,database)||!database||
       !Read(database+4,locator)||!locator)return 0;
    return reinterpret_cast<ResolveFn>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
}
bool Current(std::uintptr_t player) {
    std::uintptr_t data=0,current=0,table=0;std::uint32_t mode=0;
    return player&&Read(NativeProfile::Address(image,0x393E04),data)&&data&&Read(data+8,current)&&current==player&&
        Read(player,table)&&table==NativeProfile::Address(image,0x323D80)&&Read(player+0x1413,mode)&&mode==1;
}
std::uintptr_t LongGun(std::uintptr_t player,std::uint32_t* reference=nullptr) {
    std::uint32_t refs[2]{};unsigned char active[2]{};
    for(unsigned h=0;h<2;++h) {
        const auto hand=player+(h?0x3AC:0x344);std::uintptr_t table=0;std::uint32_t bone=0;
        if(!Read(hand,table)||table!=NativeProfile::Address(image,0x319178)||!Read(hand+0x56,bone)||bone!=(h?21u:17u)||
           !Read(hand+0x55,active[h])||!Read(hand+0x51,refs[h]))return 0;
    }
    // A distinct left item keeps its own full tracking. Do not turn a pair of
    // pistols (or a tool in the support hand) into a two-hand gun by proximity.
    if(!active[1]||!refs[1]||(active[0]&&refs[0]&&refs[0]!=refs[1]))return 0;
    const auto item=Resolve(refs[1]);
    if(!item||!NativeWeaponMath::WeaponClass(item,[](std::uintptr_t at,auto& value){return Read(at,value);}))return 0;
    std::uint32_t owner=0,typeRef=0,projectileRef=0,hands=0;std::uintptr_t table=0,target=0,root=0;
    if(!Read(item+0x50,owner)||Resolve(owner)!=player||!Read(item+0x4C,typeRef)||
       !Read(item+0xA0,projectileRef)||!projectileRef||!Read(item,table)||table<NativeProfile::Address(image,0x300000)||table>=NativeProfile::Address(image,0x390000)||
       !Read(table+0x238,target)||target!=NativeProfile::Address(image,0x76C00)||!Read(table+0x1D8,root)||root!=NativeProfile::Address(image,0x73920))return 0;
    const auto type=Resolve(typeRef),projectile=Resolve(projectileRef);
    std::uintptr_t name=0,geometry=0;char text[64]{};CameraPose align;
    if(!type||!projectile||!Read(type+0x49,hands)||!Read(type+4,name)||!name||!Read(name,text)||
       !Read(projectile+8,geometry)||!geometry||!Read(geometry,align)||!ValidatePose(align,.05f)||
       !NativeTwoHandMath::LongGun(true,true,hands,text,sizeof(text)))return 0;
    if(reference)*reference=refs[1];return item;
}
bool Idle(std::uintptr_t player,std::uintptr_t item) {
    std::uintptr_t manager=0,action=0;unsigned char reload=0,chamber=0,draw=0;
    return Read(player+0x22D,manager)&&manager&&Read(manager,action)&&!action&&
       Read(player+0x1409,draw)&&!draw&&Read(item+0xF8,reload)&&!reload&&Read(item+0xF9,chamber)&&!chamber;
}
bool ChamberOnly(std::uintptr_t player,std::uintptr_t item) {
    std::uintptr_t manager=0,action=0;unsigned char reload=0,chamber=0,draw=0;
    // A shot/bolt cycle temporarily removes the original holding pose. Keep
    // an already held SAME-weapon socket through it, never capture the moving
    // chamber animation as a new anchor or preserve a reload/script action.
    return Read(player+0x22D,manager)&&manager&&Read(manager,action)&&!action&&
        Read(player+0x1409,draw)&&!draw&&Read(item+0xF8,reload)&&!reload&&
        Read(item+0xF9,chamber)&&chamber==1;
}
bool Support(std::uintptr_t player,std::uintptr_t item,std::uint32_t reference,CameraPose& local) {
    if(!Idle(player,item))return false;
    NativeRig::AuthoredFrame original;
    if(!NativeRig::AuthoredSnapshot(original)||original.player!=player||original.rightReference!=reference||
       GetTickCount()-original.tick>100)return false;
    local=NativeRigMath::ToModel(original.wrist[1],original.wrist[0]);
    return NativeTwoHandMath::ValidSupport(local,settings.unitsPerMetre);
}
bool Fresh(const Hands::TrackingFrame& tracking,const NativeHands::VisualTargets& targets,DWORD now,bool actionList) {
    if(!tracking.present||!tracking.mounted||!Hands::Fresh(tracking.head,now)||
       now-tracking.tick>100||now-targets.tick>100)return false;
    for(unsigned h=0;h<2;++h)if((!actionList&&!tracking.hands[h].inputValid)||
       !Hands::Fresh(tracking.hands[h].pose,now)||!targets.active[h])return false;
    return true;
}
bool TrackingHands(const Hands::TrackingFrame& tracking,CameraPose (&hands)[2]) {
    const CameraPose base;const Vec3 head{tracking.head.position[0],tracking.head.position[1],tracking.head.position[2]};
    for(unsigned h=0;h<2;++h) {
        const auto& pose=tracking.hands[h].pose;
        if(!NativeHandsMath::ControllerTarget(base,{}, {},pose.rotation,
            {pose.position[0],pose.position[1],pose.position[2]},head,static_cast<int>(h),settings.unitsPerMetre,2.f,hands[h]))return false;
    }
    return true;
}
void Publish(const NativeTwoHandMath::Sample& sample,const NativeTwoHandMath::Result& result,bool captureInput) {
    ++stats.updates;stats.player=sample.player;stats.weapon=sample.weapon;stats.eligible=sample.weapon!=0;
    stats.active=result.active;stats.armed=gesture.armed;stats.authored=sample.supportValid;
    stats.supportLocal=result.active?gesture.gripSocket.position:(sample.supportValid?sample.support.position:Vec3{});
    stats.captures+=result.captured;stats.releases+=result.released;stats.rejected+=result.rejected;
    stats.distanceMetres=result.distance;stats.separationMetres=result.separation;
    stats.supportHand=sample.allowed&&sample.supportValid?0:-1;
    stats.captureReady=captureInput&&stats.supportHand==0&&
        NativeTwoHandMath::CaptureReach({settings.unitsPerMetre,settings.foregripMetres,settings.captureMetres},result);
}
}
namespace NativeTwoHand {
bool Configure(Settings value,Log log) {
    configured=false;
    if(!NativeTwoHandMath::Valid({value.unitsPerMetre,value.foregripMetres,value.captureMetres}))return false;
    settings=value;image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char resolve[]={0x8B,0x49,4,0xE9,0xC8,0x5B,0,0};
    if(value.enabled&&!Match(0x299A0,resolve,sizeof(resolve))) {
        if(log)log("Two-hand support resolver signature differs; controller poses retained.");return false;
    }
    configured=true;gesture.Reset();AcquireSRWLockExclusive(&statsLock);stats={};stats.enabled=value.enabled;stats.installed=value.enabled;
    haveOpticalSupport=opticalSession=false;supportPlayer=supportWeapon=0;ReleaseSRWLockExclusive(&statsLock);
    if(log&&value.enabled)log("Long-gun foregrip: hold left grip on the native authored support anchor; release restores independent hands.");
    return true;
}
void Constrain(std::uintptr_t player,const Hands::TrackingFrame& tracking,NativeHands::VisualTargets& targets) {
    const auto now=GetTickCount();DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    constexpr unsigned touchY=0x200u;
    const bool actionList=(tracking.hands[0].buttons&touchY)!=0;
    const bool allowed=configured&&settings.enabled&&image&&foreground==GetCurrentProcessId()&&targets.player==player&&
        !NativeReload::OwnsGrip(player,0)&&
        VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::ActionViewActive()&&!NativeCamera::CinematicActive()&&
        NativeCamera::InputContext()==VRIPC::kInputGame&&Current(player)&&Fresh(tracking,targets,now,actionList);
    std::uint32_t reference=0;const auto weapon=allowed?LongGun(player,&reference):0;
    NativeTwoHandMath::Sample sample;sample.player=player;sample.weapon=weapon;sample.allowed=allowed&&weapon;
    sample.actionList=actionList;
    // The action list disables interaction intent on both hands. Keep the
    // existing visual hold from the unfiltered grip and tracked wrist data.
    sample.grip=actionList?tracking.hands[0].visualGrip/255.f:tracking.hands[0].grip;
    sample.hand[0]=targets.pose[0];sample.hand[1]=targets.pose[1];
    sample.supportValid=weapon&&Support(player,weapon,reference,sample.support);
    const bool wantsReload=weapon&&NativeReload::PrefersGrip(player,weapon,0,targets.freePose[0]);
    AcquireSRWLockExclusive(&statsLock);
    // Do not rotate the weapon into a fresh foregrip before reload can
    // process the same physical Grip at the pocket or charging handle.
    if((actionList||(wantsReload&&sample.grip>.25f))&&
       (!gesture.active||gesture.player!=player||gesture.weapon!=weapon))sample.allowed=false;
    if(sample.supportValid){opticalSupport=sample.support;supportPlayer=player;supportWeapon=weapon;haveOpticalSupport=true;opticalSession=false;}
    else if(haveOpticalSupport&&weapon&&supportPlayer==player&&supportWeapon==weapon&&
        ((opticalSession&&Idle(player,weapon))||(gesture.active&&sample.grip>.25f&&(actionList||ChamberOnly(player,weapon))))) {
        // The owned optic hides the rig, so its original skeleton snapshot is
        // intentionally empty on the first return frame. Keep the already
        // verified SAME weapon socket until original animation publishes again.
        // A held support also keeps its same socket through a bolt cycle or
        // the action list, where no new physical grip is permitted.
        sample.support=opticalSupport;sample.supportValid=true;
    } else if(!weapon||supportPlayer!=player||supportWeapon!=weapon)haveOpticalSupport=opticalSession=false;
    const auto result=gesture.Tick({settings.unitsPerMetre,settings.foregripMetres,settings.captureMetres},sample);
    if(actionList)gesture.armed=false;
    targets.foregrip=result.active;
    if(result.active){targets.pose[0]=result.hand[0];targets.pose[1]=result.hand[1];}
    Publish(sample,result,!actionList&&!wantsReload);
    ReleaseSRWLockExclusive(&statsLock);
}
void TickOptical(std::uintptr_t player,std::uintptr_t weapon,const Hands::TrackingFrame* tracking,bool allowed) {
    const DWORD now=GetTickCount();DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    AcquireSRWLockExclusive(&statsLock);
    NativeTwoHandMath::Sample sample;sample.player=player;sample.weapon=weapon;
    const bool own=haveOpticalSupport&&supportPlayer==player&&supportWeapon==weapon;
    if(allowed&&own)opticalSession=true;
    sample.supportValid=own;sample.support=opticalSupport;
    sample.allowed=configured&&settings.enabled&&allowed&&!NativeCamera::CinematicActive()&&own&&tracking&&foreground==GetCurrentProcessId()&&
        VRBridge::Requested()&&VRBridge::Ready()&&tracking->present&&tracking->mounted&&Hands::Fresh(tracking->head,now)&&now-tracking->tick<=100;
    if(tracking) {
        sample.grip=tracking->hands[0].grip;
        for(unsigned h=0;h<2;++h)sample.allowed=sample.allowed&&tracking->hands[h].inputValid&&Hands::Fresh(tracking->hands[h].pose,now);
        if(sample.allowed)sample.allowed=TrackingHands(*tracking,sample.hand);
    }
    const auto result=gesture.Tick({settings.unitsPerMetre,settings.foregripMetres,settings.captureMetres},sample);
    Publish(sample,result,false);
    ReleaseSRWLockExclusive(&statsLock);
}
bool ControllerRotation(std::uintptr_t player,std::uintptr_t weapon,const Hands::TrackingFrame& tracking,float rows[9]) {
    if(!rows||!Hands::Fresh(tracking.hands[1].pose,GetTickCount()))return false;
    NativeTwoHandMath::Gesture steer;
    bool active=false;
    AcquireSRWLockShared(&statsLock);
    active=gesture.active&&gesture.player==player&&gesture.weapon==weapon&&haveOpticalSupport&&supportPlayer==player&&supportWeapon==weapon;
    steer=gesture;ReleaseSRWLockShared(&statsLock);
    if(!active){std::memcpy(rows,tracking.hands[1].pose.rotation,9*sizeof(float));return true;}
    CameraPose hands[2],constrained;
    if(!TrackingHands(tracking,hands)||!steer.Steer(hands[1],Subtract(hands[0].position,hands[1].position),constrained))return false;
    return NativeTwoHandMath::DeviceRows(constrained,rows);
}
void Suspend() {
    AcquireSRWLockExclusive(&statsLock);const bool released=gesture.Reset();
    haveOpticalSupport=opticalSession=false;supportPlayer=supportWeapon=0;opticalSupport={};
    stats.active=false;stats.armed=false;stats.eligible=false;stats.authored=false;stats.supportLocal={};stats.player=0;stats.weapon=0;stats.releases+=released;
    stats.supportHand=-1;stats.captureReady=false;
    ReleaseSRWLockExclusive(&statsLock);
}
Stats Snapshot(){AcquireSRWLockShared(&statsLock);auto out=stats;ReleaseSRWLockShared(&statsLock);return out;}
}

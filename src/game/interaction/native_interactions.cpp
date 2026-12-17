#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "native_interactions.hpp"
#include "game/weapons/native_melee.hpp"
#include "native_interactions_math.hpp"
#include "game/hud/native_inventory_view.hpp"
#include "game/weapons/native_weapon_math.hpp"
#include "game/weapons/native_weapon.hpp"
#include "game/weapons/native_weapon_trace.hpp"
#include "game/weapons/native_reload.hpp"
#include "game/weapons/native_scope.hpp"
#include "game/weapons/native_two_hand.hpp"
#include "game/character/native_hands.hpp"
#include "game/character/native_rig.hpp"
#include "game/character/native_rig_fingers.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include "game/hud/native_reticle_trace_math.hpp"
#include "game/weapons/native_thrown_hit.hpp"
#include "game/camera/native_camera.hpp"
#include "game/camera/native_camera_owned.hpp"
#include "game/core/vr_bridge.hpp"
#include <atomic>
#include <cstring>
#include <algorithm>
#include <vector>
static_assert(sizeof(void*)==4,"Contracts interactions require x86");
namespace {
using namespace NativeCameraMath;
using namespace NativeInteractionMath;
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using ReferenceFn=std::uint32_t(__thiscall*)(void*,void*);
using AddFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using RemoveFn=void(__thiscall*)(void*,std::uint32_t,bool);
using OwnerFn=std::uint32_t(__thiscall*)(void*,std::uint32_t,void*,bool);
using ParentFn=std::uintptr_t(__thiscall*)(void*);
using AttachFn=std::uint32_t(__thiscall*)(void*,std::uint32_t);
using VoidFn=void(__thiscall*)(void*);
using StateFn=bool(__thiscall*)(void*,unsigned,void*);
using RootFn=void(__thiscall*)(void*,Basis*,Vec3*);
using SetRootFn=void(__thiscall*)(void*,const Basis*,const Vec3*);
using DropFn=void(__thiscall*)(void*,void*,bool);
using ActionFn=std::uintptr_t(__thiscall*)(void*,unsigned);
using BoneFn=bool(__thiscall*)(void*,unsigned,Vec3*);
std::uintptr_t image=0,currentPlayer=0,sceneRoot=0;
DWORD gameThread=0,lastInputTick=0;
NativeInteractions::Settings settings;
std::atomic<bool> installed{false},enabled{false};
bool wheelReady=false,pairReady=false;
InventoryWheel::View wheel;
SRWLOCK wheelLock=SRWLOCK_INIT;
InventoryWheel::View publishedWheel;
struct WheelRequest {std::uintptr_t player=0;DWORD tick=0;};
WheelRequest wheelRequest;
DWORD wheelRetry=0;
InventoryWheel::Scroll wheelScroll;
SRWLOCK statsLock=SRWLOCK_INIT;
NativeInteractions::Stats stats,published;
NativeInteractions::PickupHint pickupHint,publishedHint;
SRWLOCK historyLock=SRWLOCK_INIT;
NativeWeaponTrace::EventQueue<NativeInteractionHistory::Event,1024> historyEvents;
struct HistorySample {
    DWORD tick=0,logged=0;
    std::uint32_t scene=0,player=0,sequence=0,suspect=0,reporter=0;
    std::uintptr_t owner=0,root=0;
    std::uint32_t victim=0,victimTick=0;
    int alarm=-1,loggedAlarm=-1;
    char outfit[64]{};
    std::array<std::uint16_t,7> nativeMessages{};
} history;
constexpr const char* historyMessageNames[]={
    "HelpRequest","ReportNewTarget","MSG_DAMAGE","EnterAlarmState","WeaponDetected","UnderAttack","SuspectSpotted"
};
constexpr const char* historyMessageEvents[]={
    "ai.help","ai.target","ai.damage","ai.alarm","ai.weapon_detected","ai.under_attack","ai.suspect_spotted"
};
bool genericItemsReady=false;
struct BodyPhysics {
    std::uintptr_t wake=0,point=0,pin=0,unpin=0;
    explicit operator bool()const{return wake&&point&&pin&&unpin;}
};
BodyPhysics bodyPhysics;
struct BodyHold {
    std::uint32_t reference=0;
    std::uintptr_t actor=0,modifier=0,ragdoll=0,solver=0;
    unsigned limb=0;
    Vec3 offset{},target{};
    DWORD updated=0;
};
BodyHold bodyHolds[2];
std::uintptr_t selectPickupIcon=0,equipmentReserve=0,equipmentSetReserve=0,equipmentFindReserve=0;
std::uintptr_t releaseBounds=0,releaseBodyCenter=0,releaseBodyOffset=0;
std::uintptr_t toggleNightvision=0,hideStoredGeometry=0,showItemGeometry=0;
bool throwDamageReady=false;
std::uintptr_t findVisionObject=0,findWitnessMessage=0,sendWitnessMessage=0,findWitnessEye=0;
std::uintptr_t contactDispatch=0;
std::uintptr_t sendLevelPickup=0,dispatchLevelDrop=0,findLevelItemMessage=0;
std::uintptr_t setArbiterTarget=0;
std::uint32_t assaultArbiter=0;
DWORD arbiterRetry=0;
using VisibleWeaponFn=void(__thiscall*)(void*,void*);
VisibleWeaponFn originalVisibleWeapon=nullptr;
VisibleWeaponFn originalRawWeapon=nullptr;
VisibleWeaponFn originalWeaponAllowed=nullptr;
VisibleWeaponFn originalIsDeadBody=nullptr;
bool tossAssistReady=false;
std::uintptr_t applyNpcHealthDamage=0;
std::uintptr_t playNpcImpact=0,registerBody=0,removeRigidBody=0;
std::uintptr_t guardLoadout=0,guardDrop=0,guardFinishGunDrop=0,enablePickup=0;
VoidFn originalGuardDropAll=nullptr;
using DropLeftFn=void(__thiscall*)(void*);
DropLeftFn originalDropLeft=nullptr;
std::uintptr_t twoHandDropCaller=0;
struct DropAudio {
    std::uintptr_t play=0,lookup=0,emit=0;
};
DropAudio dropAudio;
struct BladeBlood {
    std::uintptr_t draw=0,lookup=0,amount=0;
};
BladeBlood bladeBlood;
std::atomic<DWORD> savedInventoryTick{0};
std::uintptr_t issuedScene=0;
using GiveAll=void(__cdecl*)();
GiveAll originalGiveAll=nullptr;
std::array<NativeThrownHit::Flight,8> flights{};
GripState gripState[2];Motion motion[2];
bool releaseInWheel[2]{};
int releaseInHolster[2]{-1,-1};
int holsterHover[2]{-1,-1};
std::uintptr_t holsterScene=0;
StrikeSample strikes[2];
FistStroke fistStrokes[2];
DWORD lastStrike=0;
struct Receipt {std::uint32_t reference=0;std::uintptr_t object=0;};
bool SameItem(Receipt a,Receipt b){return a.reference==b.reference&&a.object==b.object;}
Receipt receipt[2];
struct StunHand {
    NativeWeaponMath::StunTrigger trigger;
    DWORD soundAt=0,contactAt=0;
};
StunHand stunHands[2];
Vec3 ammoCentre[2];
NativeHandGeometry::AmmoBox ammoGripShape[2]{};
std::vector<Receipt> holsters[2];
Receipt bulkyHolsters[2];
DWORD nextShoulderReconcile=0;
struct ShoulderDraw {std::uint32_t reference=0;int slot=-1;};
ShoulderDraw drawnShoulder[2];
bool ShoulderRequired(std::uintptr_t item);
Receipt ShoulderItem(int slot){return holsters[slot].empty()?Receipt{}:holsters[slot].back();}
Receipt BulkyShoulderItem(int slot){return bulkyHolsters[slot];}
int AssignedShoulder(Receipt item){
    if(item.reference)for(int slot=0;slot<2;++slot)
        if(std::any_of(holsters[slot].begin(),holsters[slot].end(),[&](auto entry){return SameItem(entry,item);}))return slot;
    return -1;
}
void UnassignShoulder(Receipt item){
    for(int slot=0;slot<2;++slot){
        auto& stack=holsters[slot];
        stack.erase(std::remove_if(stack.begin(),stack.end(),[&](auto entry){return SameItem(entry,item);}),stack.end());
        if(SameItem(bulkyHolsters[slot],item))bulkyHolsters[slot]={};
    }
}
void AssignShoulder(int slot,Receipt item){
    UnassignShoulder(item);
    holsters[slot].push_back(item);
    if(ShoulderRequired(item.object))bulkyHolsters[slot]=item;
}
void ResetShoulders(){
    for(int slot=0;slot<2;++slot){
        holsters[slot].clear();bulkyHolsters[slot]={};drawnShoulder[slot]={};holsterHover[slot]=releaseInHolster[slot]=-1;
    }
    nextShoulderReconcile=0;
}
Receipt interruptedHold[2];
Receipt scriptHolstered[2];
Receipt scopedHold[2];
bool usedSyringe=false;
std::atomic<std::uintptr_t> menuObserved{0},actionMenuOwner{0},scriptedActionObserved{0};
struct ContainerRequest {
    std::uintptr_t player=0;
    NativeInteractions::ContainerAction action{};
    Receipt item;
    DWORD tick=0;
};
struct NearbyCase {std::uintptr_t player=0;Receipt item;DWORD tick=0;};
NearbyCase nearbyCase;
DWORD nextNearbyCase=0;
ContainerRequest containerRequest;
SRWLOCK containerLock=SRWLOCK_INIT;
struct RifleCase {Receipt rifle,container;};
RifleCase rifleCase;
std::uint64_t scriptedFrames=0;
bool scriptActive=false,checkReturnedItems=false;
DWORD scriptCommandAt=0;
enum class KnockoutReaction {Ordinary, StunGun, Blunt};
constexpr DWORD BluntRecoilTime=1150;
constexpr DWORD RecoilCheckDelay=144;
struct PendingKnockout {
    Receipt victim;
    DWORD tick=0;
    float headHeight=0.f;
    KnockoutReaction reaction=KnockoutReaction::Ordinary;
    std::uintptr_t activeBluntClip=0;
    std::uintptr_t renderedBluntClip=0;
    DWORD checkRecoilAt=0;
    std::uint16_t recoilFrame=0;
    bool fallbackRecoil=false;
};
std::array<PendingKnockout,4> knockouts{};
struct FistLook {Receipt victim;std::uint32_t player=0;DWORD tick=0;bool warn=false;};
std::array<FistLook,8> fistLooks{};
struct BodyPreview {
    std::uintptr_t actor=0,modifier=0;
    Vec3 root{};
    std::array<Vec3,4> points{};
    unsigned available=0;
    std::array<Vec3,16> sleepingPose{};
    DWORD poseTick=0;
    bool poseValid=false,settled=false;
};
struct DownedTarget {
    Receipt actor;
    std::uintptr_t scene=0;
    BodyPreview body{};
    DWORD settling=0;
    bool ownsRagdoll=false;
};
std::array<DownedTarget,64> downedTargets{};
unsigned downedCursor=0;
DWORD nextDownedUpdate=0,nextBodyPoseCapture=0;
struct PendingHandChange {std::uint32_t reference=0;DWORD tick=0;bool fromWheel=false;};
PendingHandChange pendingDraw[2];
std::uint32_t wheelDraw[2]{};
std::array<std::uint32_t,4> excludedFromWheel{};
struct ReleaseImpulse {Vec3 velocity{},spin{};bool thrown=false;};
struct PendingRelease {std::uint32_t reference=0;DWORD tick=0;ReleaseImpulse impulse;bool stow=false;int holster=-1;};
PendingRelease pendingDrop[2];
struct PendingThrow {
    Receipt item{};
    Vec3 velocity{},spin{};
    DWORD tick=0;
    bool thrown=false,placing=false,restoreOrigin=false,blade=false;
    CameraPose placement{};
};
PendingThrow pendingThrows[2];
struct Candidate {std::uint32_t reference=0;bool body=false,sniperCase=false,smallLoot=false;};
Candidate candidates[512]{};unsigned candidateCount=0,candidateCursor=0;
std::array<BodyPreview,512> bodyPreviews;
std::array<std::uint32_t,192> strikeActors{};
unsigned strikeActorCount=0,strikeActorCursor=0;
void AddCandidate(std::uintptr_t object,bool body);
bool ItemBounds(std::uintptr_t item,Vec3& centre,Vec3& extent,bool visibleOnly=true);
struct Target {
    Candidate candidate{};
    Vec3 point{};
    float score=1.f;
    const BodyPreview* body=nullptr;
    bool precisePickup=false,raised=false,aimedFloor=false;
    std::uintptr_t object=0;
};
Target nearHand[2];DWORD nextHover=0;
std::uintptr_t pickupPlayer=0;
bool pickupPress[2]{};
struct Walk {std::uintptr_t geometry=0,next=0;std::uint32_t remaining=0;};
Walk walk[64]{};unsigned depth=0,walkCount=0;DWORD nextScan=0;
template<class T> bool Read(std::uintptr_t address,T& value) {
    SIZE_T got=0;return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&got)&&got==sizeof(value);
}
template<class T> bool WriteValue(std::uintptr_t address,const T& value) {
    SIZE_T written=0;return address&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&written)&&written==sizeof(value);
}
bool Prefix(unsigned rva,const unsigned char* bytes,unsigned count) { return count<=64&&NativeProfile::Match(image,rva,bytes,count); }
template<std::size_t N>
bool SameBytes(std::uintptr_t address,const unsigned char (&expected)[N]) {
    unsigned char actual[N]{};
    return Read(address,actual)&&std::memcmp(actual,expected,N)==0;
}
BodyPhysics FindBodyPhysics(){
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const BodyPhysics physics{image+(steam?0x6AD50:0x6AD40),image+(steam?0x2AE040:0x2ADD10),
        image+(steam?0x2D6D50:0x2D68D0),image+(steam?0x2D6E30:0x2D69B0)};
    constexpr unsigned char wake[]={0x53,0x8B,0x5C,0x24,8,0x84,0xDB,0x56,0x8B,0xF1,0x74,0x31,0xF6,0x86,0x80,6,0,0,1};
    constexpr unsigned char point[]={0x8B,0x44,0x24,4,0x33,0xD2,0x89,0x10,0x89,0x50,4,0x89,0x50,8,0x8B,0x89,0x8B,2,0,0};
    constexpr unsigned char pin[]={0x83,0xEC,0x0C,0x53,0x55,0x8B,0x6C,0x24,0x1C,0x56,0x57,0x8B,0x7C,0x24,0x20,0x8B,0xF1,0x8B,0x44,0xBE,0x43};
    constexpr unsigned char unpin[]={0x8B,0x44,0x24,4,0xC7,0x44,0x81,0x43,0,0,0,0,0xC2,4,0};
    return SameBytes(physics.wake,wake)&&SameBytes(physics.point,point)&&
        SameBytes(physics.pin,pin)&&SameBytes(physics.unpin,unpin)?physics:BodyPhysics{};
}
DropAudio FindDropAudio() {
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const DropAudio audio{
        image+(steam?0x42CF0:0x42CE0),
        image+(steam?0x27FF10:0x27FBE0),
        image+(steam?0x27F990:0x27F660)
    };
    constexpr unsigned char retailPlay[]={0xA1,0xDC,0x3D,0x79,0,0x83,0xEC,0x0C,0x53,0x55,0x56,0x57,0x8B,0xF9,0x8B,0x88,0xAA,0x18,0,0};
    constexpr unsigned char steamPlay[]={0xA1,0x7C,0x45,0x79,0,0x83,0xEC,0x0C,0x53,0x55,0x56,0x57,0x8B,0xF9,0x8B,0x88,0xAA,0x18,0,0};
    constexpr unsigned char lookup[]={0x8B,0x91,0x32,0x4B,0,0,0x85,0xD2,0x75,5,0x33,0xC0,0xC2,4,0,0x8B,2,0x56,0x8B,0x74,0x24,8,3,0xC2};
    constexpr unsigned char emit[]={0x57,0x8B,0x7C,0x24,0x10,0x85,0xFF,0x74,0x51,0x8B,0x89,0x2A,0x4B,0,0,0x85,0xC9,0x74,0x47};
    if(!SameBytes(audio.play,steam?steamPlay:retailPlay)||!SameBytes(audio.lookup,lookup)||!SameBytes(audio.emit,emit))return {};
    return audio;
}
// Native hearing table at 76624C: 0 uses the sample's category, 6 is
// Msg_Sound_Impact. Category 4 is a character footstep.
enum class WorldCue : unsigned { SampleDefault=0, Impact=6 };
bool PlayWorldCue(std::uintptr_t item,const CameraPose& pose,Vec3 point,const char* name,const char* fallback,WorldCue category) {
    std::uintptr_t system=0,sound=0,table=0,bank=0,listeners=0,lookup=0,emit=0;
    if(!Read(NativeProfile::Address(image,0x393DDC),system)||!system||!Read(system+0x18AA,sound)||!sound||
       !Read(sound,table)||(table!=NativeProfile::Address(image,0x33A150)&&table!=NativeProfile::Address(image,0x33A5C8))||
       !Read(sound+0x4B32,bank)||!bank||!Read(sound+0x4B2A,listeners)||!listeners||
       !Read(table+0x6C,lookup)||lookup!=dropAudio.lookup||!Read(table+0xE4,emit)||emit!=dropAudio.emit)return false;
    using FindSound=std::uint32_t(__thiscall*)(void*,const char*);
    using PlayAtEntity=std::uint32_t(__thiscall*)(void*,const Vec3*,const Vec3*,std::uint32_t,unsigned,unsigned,unsigned);
    const auto find=reinterpret_cast<FindSound>(lookup);
    auto sample=find(reinterpret_cast<void*>(sound),name);
    if(!sample&&fallback)sample=find(reinterpret_cast<void*>(sound),fallback);
    if(!sample)return false;
    // The positional sound method accepts the contact in the emitter's
    // local space, then sends the world point to the native AI hearing queue.
    const Vec3 offset=Subtract(point,pose.position);
    const auto& basis=pose.basis;
    const Vec3 location{Dot(offset,basis.right),Dot(offset,basis.up),Dot(offset,basis.forward)};
    constexpr Vec3 direction{0.f,0.f,1.f};
    return reinterpret_cast<PlayAtEntity>(dropAudio.play)(reinterpret_cast<void*>(item),&direction,&location,sample,static_cast<unsigned>(category),0,0)!=0;
}
std::uintptr_t Database() {return NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});}
std::uintptr_t Resolve(std::uint32_t ref) {const auto db=Database();return ref&&db?reinterpret_cast<ResolveFn>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(db),ref):0;}
std::uint32_t Reference(std::uintptr_t object) {const auto db=Database();return object&&db?reinterpret_cast<ReferenceFn>(NativeProfile::Address(image,0x29980))(reinterpret_cast<void*>(db),reinterpret_cast<void*>(object)):0;}
bool Player(std::uintptr_t player) {
    std::uintptr_t data=0,current=0,vt=0;
    return player&&Read(NativeProfile::Address(image,0x393E04),data)&&data&&Read(data+8,current)&&current==player&&Read(player,vt)&&vt==NativeProfile::Address(image,0x323D80)&&Database();
}
std::uintptr_t Inventory(std::uintptr_t player) {
    std::uintptr_t inventory=0,vt=0,owner=0;
    return Read(player+0x44B,inventory)&&inventory&&Read(inventory,vt)&&vt==NativeProfile::Address(image,0x31B208)&&
        Read(inventory+4,owner)&&owner==player?inventory:0;
}
bool Contains(std::uintptr_t player,std::uint32_t reference) {
    return InventoryContains(Inventory(player),reference,[](std::uintptr_t at,auto& value){return Read(at,value);});
}
bool HandReferences(std::uintptr_t player,std::uint32_t (&refs)[2]) {
    for(int h=0;h<2;++h) {
        const auto object=player+(h?0x3AC:0x344);std::uintptr_t vt=0;std::uint32_t bone=0;unsigned char active=0;
        if(!Read(object,vt)||vt!=NativeProfile::Address(image,0x319178)||!Read(object+0x56,bone)||bone!=static_cast<unsigned>(h?21:17)||
           !Read(object+0x55,active)||!Read(object+0x51,refs[h])||(refs[h]&&!active))return false;
    }
    return true;
}
std::uintptr_t FirearmType(std::uintptr_t item) {
    std::uintptr_t vt=0,ownerMethod=0,stateMethod=0;std::uint32_t typeRef=0,hands=0;
    if(!Class(item,0x1007D2,[](std::uintptr_t at,auto& value){return Read(at,value);})||
       !Read(item,vt)||!Read(vt+0x200,ownerMethod)||ownerMethod!=NativeProfile::Address(image,0x73C20)||
       !Read(vt+0x1E0,stateMethod)||stateMethod!=NativeProfile::Address(image,0x77F80)||!Read(item+0x4C,typeRef))return 0;
    const auto type=Resolve(typeRef);std::uint32_t projectile=0;
    return type&&Read(type+0x49,hands)&&(hands==1||hands==2)&&Read(item+0xA0,projectile)&&projectile&&Resolve(projectile)?type:0;
}
// The stock holster and inventory both consult the template's v210
// getter. It reads the concealment class at +4D in both PC builds.
bool ConcealableFirearm(std::uintptr_t type) {
    std::uintptr_t table=0,method=0;
    std::uint32_t concealment=1;
    const auto getter=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x729D0:0x729C0);
    return type&&Read(type,table)&&Read(table+0x210,method)&&method==getter&&
        Read(type+0x4D,concealment)&&concealment==0;
}
std::uintptr_t AmmoBoxType(std::uintptr_t item){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uintptr_t table=0;
    std::uint32_t typeRef=0;
    if(!genericItemsReady||!Read(item,table)||table!=NativeProfile::Address(image,0x318560)||!Class(item,0x1007D8,read)||
       !Read(item+0x4C,typeRef))return 0;
    const auto type=Resolve(typeRef);
    return Class(type,0x1007D5,read)?type:0;
}
std::uintptr_t ContainerMethod(std::uintptr_t item,unsigned slot,std::uintptr_t retail){
    std::uintptr_t table=0,method=0;
    const auto address=image+retail+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x10:0);
    return Read(item,table)&&table==NativeProfile::Address(image,0x318C28)&&
        Read(table+slot,method)&&method==address?method:0;
}
std::uintptr_t ContainerType(std::uintptr_t item){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uint32_t typeRef=0;
    if(!genericItemsReady||!ContainerMethod(item,0x200,0x79000)||!ContainerMethod(item,0x1E0,0x79810)||
       !Class(item,0x1007DA,read)||!Read(item+0x4C,typeRef))return 0;
    const auto type=Resolve(typeRef);
    return Class(type,0x1007D9,read)?type:0;
}
std::uintptr_t HeldItemType(std::uintptr_t item) {
    if(const auto firearm=FirearmType(item))return firearm;
    if(const auto ammo=AmmoBoxType(item))return ammo;
    if(const auto container=ContainerType(item))return container;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!genericItemsReady||!Class(item,0x1007D1,read)||Class(item,0x1007D8,read))return 0;
    std::uintptr_t table=0,owner=0,state=0,typeGetter=0;
    std::uint32_t typeRef=0,hands=0;
    if(!Read(item,table)||!Read(table+0x200,owner)||owner!=NativeProfile::Address(image,0x73C20)||
       !Read(table+0x1F8,typeGetter)||typeGetter!=NativeProfile::Address(image,0x74220)||!Read(table+0x1E0,state)||
       (state!=NativeProfile::Address(image,0x77F80)&&state!=NativeProfile::Address(image,0x745F0))||!Read(item+0x4C,typeRef))return 0;
    const auto type=Resolve(typeRef);
    return type&&Read(type+0x49,hands)&&(hands==1||hands==2)?type:0;
}
bool OneHandItem(std::uintptr_t item) {
    const auto type=HeldItemType(item);std::uint32_t hands=0;
    return type&&Read(type+0x49,hands)&&hands==1;
}
NativeInteractions::ContainerAction ContainerUse(std::uintptr_t item){
    using NativeInteractions::ContainerAction;
    if(!HeldItemType(item))return ContainerAction::None;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(NativeReference::ItemTemplateIs(item,"Item_Suitcase_Sniper_01",read,Resolve))return ContainerAction::UnpackRifle;
    if(NativeReference::ItemTemplateIs(item,"Item_FlowerBox_01",read,Resolve))return ContainerAction::UnpackShotgun;
    return ContainerAction::None;
}
bool MissionCredential(std::uintptr_t item){
    const auto type=HeldItemType(item);
    std::uintptr_t name=0;
    char key[64]{};
    return type&&Read(type+4,name)&&Read(name,key)&&std::memchr(key,0,sizeof(key))&&
        (!std::strncmp(key,"Item_Key_",9)||!std::strncmp(key,"Item_KeyCard_",13)||
         !std::strncmp(key,"Item_Invitation_",16)||!std::strcmp(key,"Item_SafeCombination_01"));
}
bool FirearmFamily(std::uintptr_t type,char (&key)[64]){
    std::uintptr_t name=0;
    if(!type||!Read(type+4,name)||!Read(name,key)||!std::memchr(key,0,sizeof(key)))return false;
    // The stock pair resolver produces a one-handed template with a Dual
    // suffix. GiveAll can independently give the same model's stock _01.
    for(const auto* suffix:{"_Dual_01","_PICKUP","_Dual","_01"}){
        const auto length=std::strlen(key),end=std::strlen(suffix);
        if(length>end&&std::strcmp(key+length-end,suffix)==0){
            key[length-end]=0;
            break;
        }
    }
    return key[0]!=0;
}
bool ExposedShoulderItem(std::uintptr_t item){
    if(const auto gun=FirearmType(item)){
        char family[64]{};
        if(!ConcealableFirearm(gun))return true;
        return FirearmFamily(gun,family)&&(!std::strcmp(family,"Gun_SawnOffShutgun")||!std::strcmp(family,"Spec_MiniGun"));
    }
    const auto type=HeldItemType(item);
    char name[64]{};
    std::uintptr_t label=0;
    if(!type||!Read(type+4,label)||!Read(label,name)||!std::memchr(name,0,sizeof(name)))return false;
    constexpr const char* largeTools[]={"CC_Shovel_01","CC_FirePoker_01","CC_CueStick_01","CC_Sword_Chinese_01"};
    return std::any_of(std::begin(largeTools),std::end(largeTools),[&](const char* tool){return !std::strcmp(name,tool);});
}
bool ShoulderRequired(std::uintptr_t item){
    return ContainerUse(item)!=NativeInteractions::ContainerAction::None||ExposedShoulderItem(item);
}
bool CanStow(std::uintptr_t item){return !ShoulderRequired(item);}
const PhysicalReload::Profile* ReloadProfile(std::uintptr_t type){
    std::uintptr_t label=0;
    char name[64]{};
    return type&&Read(type+4,label)&&Read(label,name)&&std::memchr(name,0,sizeof(name))?
        PhysicalReload::FindProfile(name):nullptr;
}
bool PairedFirearm(std::uintptr_t item) {
    const auto type=FirearmType(item);
    std::uintptr_t name=0;
    std::uint32_t hands=0;
    char key[64]{};
    if(!type||!Read(type+0x49,hands)||hands!=2||!Read(type+4,name)||!Read(name,key)||!std::memchr(key,0,sizeof(key)))return false;
    // These are the aggregate types in the stock pair resolver. The sawn-off
    // pickup also uses the two-hand tag for its stock animation.
    constexpr const char* pairs[]={"Gun_Hardballer_PICKUP","Gun_Hardballer_Silenced_PICKUP","Gun_DesertEagle_PICKUP",
        "Smg_UziMicro_PICKUP","Smg_UziMicro_Silenced_PICKUP","Gun_500Magnum_PICKUP","Gun_Glock18_PICKUP",
        "Gun_CZ-G2000_PICKUP","Gun_SIG-220_PICKUP","Gun_SawnOffShutgun_PICKUP"};
    if(std::strstr(key,"_Dual_"))return true;
    return std::any_of(std::begin(pairs),std::end(pairs),[&](const char* pair){return std::strcmp(key,pair)==0;});
}
bool Crate(std::uintptr_t item){
    return ContainerType(item)||(HeldItemType(item)&&NativeReference::ItemTemplateIs(item,"Item_Crate_Grocery_01",
        [](auto at,auto& value){return Read(at,value);},Resolve));
}
bool Garrote(std::uintptr_t item){
    if(!HeldItemType(item))return false;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    return NativeReference::ItemTemplateIs(item,"CC_FiberWire_01",read,Resolve)||
        NativeReference::ItemTemplateIs(item,"CC_Fiberwire_01",read,Resolve);
}
bool Pillow(std::uintptr_t item){
    return HeldItemType(item)&&NativeReference::ItemTemplateIs(item,"Item_Pillow_01",
        [](auto at,auto& value){return Read(at,value);},Resolve);
}
bool IndependentItem(std::uintptr_t item) {
    if(AmmoBoxType(item))return false;
    return OneHandItem(item)||(FirearmType(item)&&!PairedFirearm(item))||Crate(item)||Garrote(item)||Pillow(item)||MissionCredential(item)||
        (!FirearmType(item)&&ExposedShoulderItem(item))||
        (HeldItemType(item)&&(NativeReference::ItemTemplateIs(item,"Item_Binoculars_01",
             [](auto at,auto& value){return Read(at,value);},Resolve)||
         NativeReference::ItemTemplateIs(item,"CC_CueStick_01",[](auto at,auto& value){return Read(at,value);},Resolve)));
}
void HistoryLabel(std::uintptr_t address,char (&text)[64]){
    std::uintptr_t label=0;
    if(!Read(address,label)||!Read(label,text)||!std::memchr(text,0,sizeof(text)))text[0]=0;
    // Native scene and item identifiers use an ASCII subset. Keep any bytes
    // outside it away from the JSON writer.
    for(auto* c=text;*c;++c)if(static_cast<unsigned char>(*c)<32||static_cast<unsigned char>(*c)>=127)*c='?';
}
void RecordHistory(const char* name,const char* detail="",int hand=-1,Receipt item={},
                   std::uint32_t subject=0,std::uint32_t observer=0,int code=0,int result=0){
    if(!settings.history||!history.owner||history.owner!=currentPlayer||gameThread!=GetCurrentThreadId())return;
    NativeInteractionHistory::Event event;
    event.name=name;event.detail=detail;event.hand=hand;event.item=item.reference;
    event.subject=subject;event.observer=observer;event.code=code;event.result=result;
    event.sequence=++history.sequence;event.tick=GetTickCount();
    auto& state=event.state;
    state.scene=history.scene;state.player=history.player;state.wheel=wheel.open!=0;state.wheelCount=wheel.count;
    if(InventoryWheel::Valid(wheel))state.selected=wheel.items[wheel.selected].reference;
    state.alarmPercent=history.alarm;state.suspect=history.suspect;state.reporter=history.reporter;
    std::memcpy(event.outfit,history.outfit,sizeof(event.outfit));
    for(unsigned h=0;h<2;++h){
        const auto slot=currentPlayer+(h?0x3AC:0x344);
        std::uintptr_t vtable=0;std::uint8_t active=0;
        if(Read(slot,vtable)&&vtable==NativeProfile::Address(image,0x319178)&&
           Read(slot+0x55,active)&&Read(slot+0x51,state.hands[h])){
            state.validMask|=1u<<h;
            if(active)state.activeMask|=1u<<h;
        }
        if(gripState[h].held)state.gripMask|=1u<<h;
        state.managed[h]=receipt[h].reference;
        state.holsters[h]=ShoulderItem(h).reference;
    }
    if(const auto type=item.object?HeldItemType(item.object):0)HistoryLabel(type+4,event.label);
    else if(!std::strcmp(name,"scene"))HistoryLabel(history.root+4,event.label);
    AcquireSRWLockExclusive(&historyLock);
    historyEvents.Push(event);
    ReleaseSRWLockExclusive(&historyLock);
}
bool PlayerOwns(std::uintptr_t player,std::uint32_t reference,std::uintptr_t item) {
    std::uint32_t owner=0;
    return item&&Resolve(reference)==item&&Read(item+0x50,owner)&&Resolve(owner)==player;
}
bool Owned(std::uintptr_t player,std::uint32_t reference,std::uintptr_t item) {
    return PlayerOwns(player,reference,item)&&HeldItemType(item)&&Contains(player,reference);
}
void NotifyLevelPickup(std::uintptr_t player,Receipt item){
    std::uint32_t level=0;
    std::uint16_t event=0;
    if(!sendLevelPickup||!Owned(player,item.reference,item.object)||
       !Read(player+0xBBE,level)||!level||!Read(player+0x11C4,event)||!event)return;
    // Use the player's stock LevelControl and pickup message, so the active
    // mission receives the same item instance as it would from its action list.
    using Send=void(__thiscall*)(void*,std::uint32_t,std::uint16_t,void*);
    reinterpret_cast<Send>(sendLevelPickup)(reinterpret_cast<void*>(player),level,event,reinterpret_cast<void*>(item.object));
}
void NotifyLevelDrop(std::uintptr_t player,Receipt item){
    std::uint32_t level=0,owner=0;
    if(!dispatchLevelDrop||Resolve(item.reference)!=item.object||!Read(item.object+0x50,owner)||owner||
       !Read(player+0xBBE,level)||!level)return;
    const auto db=Database(),controller=Resolve(level);
    if(!db||!controller)return;
    using Find=std::uint16_t(__thiscall*)(void*,const char*,unsigned);
    const auto event=reinterpret_cast<Find>(findLevelItemMessage)(reinterpret_cast<void*>(db),"levelcontrolnotifydropitem",0);
    if(!event)return;
    using Dispatch=void(__thiscall*)(void*,std::uint16_t,void*,void*);
    reinterpret_cast<Dispatch>(dispatchLevelDrop)(reinterpret_cast<void*>(controller),event,reinterpret_cast<void*>(item.object),nullptr);
}
bool CarryingAmmo(std::uintptr_t player,Receipt item){
    return item.reference&&AmmoBoxType(item.object)&&PlayerOwns(player,item.reference,item.object)&&!Contains(player,item.reference);
}
void PruneShoulders(std::uintptr_t player,const std::uint32_t (&held)[2]){
    for(int slot=0;slot<2;++slot){
        auto& stack=holsters[slot];
        stack.erase(std::remove_if(stack.begin(),stack.end(),[&](auto item){
            if(item.reference!=held[0]&&item.reference!=held[1]&&Owned(player,item.reference,item.object))return false;
            if(SameItem(bulkyHolsters[slot],item))bulkyHolsters[slot]={};
            return true;
        }),stack.end());
    }
}
bool ProtectIndependentPair(std::uintptr_t player,std::uintptr_t caller){
    if(caller!=twoHandDropCaller||!twoHandDropCaller||player!=currentPlayer||!NativeInteractions::Enabled()||
       !VRBridge::Requested()||!VRBridge::Ready()||NativeCamera::InputContext()!=VRIPC::kInputGame||!Player(player))return false;
    std::uint32_t held[2]{};
    if(!HandReferences(player,held)||!held[0]||!held[1]||held[0]==held[1])return false;
    const auto left=Resolve(held[0]),right=Resolve(held[1]);
    const bool managed=(held[0]==receipt[0].reference&&left==receipt[0].object)||
        (held[1]==receipt[1].reference&&right==receipt[1].object);
    return managed&&Owned(player,held[0],left)&&Owned(player,held[1],right)&&IndependentItem(left)&&IndependentItem(right);
}
void __fastcall DropLeftHook(void* actor,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!ProtectIndependentPair(reinterpret_cast<std::uintptr_t>(actor),caller))originalDropLeft(actor);
}
std::vector<Receipt> IssuedFirearms(std::uintptr_t actor){
    std::vector<Receipt> items;
    if(!InventoryItems(Inventory(actor),[](auto at,auto& value){return Read(at,value);},[&](std::uint32_t ref){
        const auto item=Resolve(ref);
        if(FirearmType(item)&&PlayerOwns(actor,ref,item))items.push_back({ref,item});
        return true;
    }))items.clear();
    return items;
}
void ReadyNewFirearms(std::uintptr_t player,const std::vector<Receipt>& prior={}){
    for(const auto& item:IssuedFirearms(player)){
        if(std::any_of(prior.begin(),prior.end(),[&](Receipt existing){
            return existing.reference==item.reference&&existing.object==item.object;
        }))continue;
        if(NativeReload::ChamberIssuedWeapon(player,item.object))
            RecordHistory("weapon.issued","initial magazine", -1,item);
    }
}
void __cdecl GiveAllHook(){
    if(!NativeInteractions::Enabled()||!NativeReload::PhysicalEnabled()||!VRBridge::Requested()||!VRBridge::Ready()){
        originalGiveAll();return;
    }
    const auto player=currentPlayer;
    const auto before=Player(player)?IssuedFirearms(player):std::vector<Receipt>{};
    originalGiveAll();
    if(Player(player))ReadyNewFirearms(player,before);
}
void GuardIndependentPair(bool steam){
    const auto drop=image+(steam?0x128920:0x128910);
    const auto policy=image+(steam?0x13162F:0x13161F);
    constexpr unsigned char dropEntry[]={0x56,0x8B,0xF1,0x8B,6,0x57,0xFF,0x90,0x24,4,0,0};
    constexpr unsigned char dropPolicy[]={0x83,0xF8,2,0x75,7,0x8B,0xCD,0xE8,0xE5,0x72,0xFF,0xFF};
    if(!SameBytes(drop,dropEntry)||!SameBytes(policy,dropPolicy))return;
    // The stock player update drops the left item when the right weapon
    // advertises its two-handed animation. Keep VR's two verified pickups
    // here, while other calls to the native drop retain their behavior.
    auto* target=reinterpret_cast<void*>(drop);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&DropLeftHook),reinterpret_cast<void**>(&originalDropLeft))!=MH_OK)return;
    twoHandDropCaller=policy+sizeof(dropPolicy);
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);twoHandDropCaller=0;}
}
bool CanMove(std::uintptr_t player,std::uintptr_t item){
    return item&&(FirearmType(item)?NativeReload::CanChangeHands(player,item):NativeReload::CanChangeUtilityHands(player));
}
bool BeforeChange(std::uintptr_t player,std::uintptr_t item,unsigned hand){
    return FirearmType(item)?NativeWeapon::BeforeHandChange(player,item,hand):NativeReload::CanChangeUtilityHands(player);
}
const NativeThrownHit::Flight* CatchFlight(std::uintptr_t item){
    if(!item)return nullptr;
    for(const auto& flight:flights)
        if(flight.object==item&&flight.catchable&&Fresh(GetTickCount(),flight.tick,2400)&&Resolve(flight.reference)==item)return &flight;
    return nullptr;
}
bool WorldItem(std::uintptr_t item,bool pickupAction) {
    std::uint32_t owner=0;unsigned char disabled=0;std::uintptr_t geometry=0;std::uint32_t flags=0;
    if(!HeldItemType(item)||!Read(item+0x50,owner)||owner||!Read(item+0x6E,disabled)||disabled||
       !Read(item+8,geometry)||!geometry||!Read(geometry+0x3C,flags)||(flags&0x04000800u))return false;
    if(AmmoBoxType(item)&&(!removeRigidBody||!enablePickup))return false;
    if(!pickupAction||CatchFlight(item))return true;
    for(const auto& pending:pendingThrows)
        if(pending.item.object==item&&pending.item.reference&&Fresh(GetTickCount(),pending.tick,150))return true;
    // 473EE0 retrieves this item's REAL Pickup action through its native
    // Action component. 4740B0 calls491AE0 (clear bit0) for EnablePickup(true),
    // and491AF0 (set bit0) for false: +4A bit0 means DISABLED.
    const auto action=reinterpret_cast<ActionFn>(NativeProfile::Address(image,0x73EE0))(reinterpret_cast<void*>(item),0);
    unsigned char flagsAction=0;return action&&Read(action+0x4A,flagsAction)&&!(flagsAction&1);
}
bool DragAvailable(std::uintptr_t actor) {
    unsigned char enabledFlag=0;
    if(!Class(actor,0x2003E9,[](std::uintptr_t at,auto& value){return Read(at,value);})||
       !Read(actor+0x75D,enabledFlag)||!(enabledFlag&0x10))return false;
    // 51B1BC..1D1 creates a real native Action of type9; 473EE0's
    // generic getter only searches the owner's Action component. A stale
    // actor flag/prefab cannot become draggable without its enabled entry.
    const auto action=reinterpret_cast<ActionFn>(NativeProfile::Address(image,0x73EE0))(reinterpret_cast<void*>(actor),9);
    unsigned char actionFlags=0;
    return action&&Read(action+0x4A,actionFlags)&&!(actionFlags&1);
}
bool WorldPose(std::uintptr_t object,CameraPose& pose) {
    std::uintptr_t geometry=0;
    if(!object||!Read(object+8,geometry)||!geometry)return false;
    reinterpret_cast<RootFn>(NativeProfile::Address(image,0x3EB70))(reinterpret_cast<void*>(object),&pose.basis,&pose.position);
    return ValidatePose(pose,.05f);
}
void Slip(std::uintptr_t player,int h) {reinterpret_cast<VoidFn>(NativeProfile::Address(image,(h?0x80DF0:0x80E10)))(reinterpret_cast<void*>(player));}
void Attach(std::uintptr_t player,std::uint32_t ref,int h) {
    reinterpret_cast<AttachFn>(NativeProfile::Address(image,(h?0x80B20:0x80B00)))(reinterpret_cast<void*>(player),ref);
}
bool SetState(std::uintptr_t item,unsigned state) {
    std::uintptr_t table=0,method=0;
    return Read(item,table)&&Read(table+0x1E0,method)&&
        (method==NativeProfile::Address(image,0x77F80)||(genericItemsReady&&method==NativeProfile::Address(image,0x745F0))||
         (ContainerType(item)&&method==ContainerMethod(item,0x1E0,0x79810)))&&
        reinterpret_cast<StateFn>(method)(reinterpret_cast<void*>(item),state,nullptr);
}
OwnerFn SetItemOwner(std::uintptr_t item){
    const auto method=ContainerMethod(item,0x200,0x79000);
    return reinterpret_cast<OwnerFn>(method?method:NativeProfile::Address(image,0x73C20));
}
void ShowItemGeometry(std::uintptr_t item){
    std::uintptr_t geometry=0,owner=0,parent=0;
    std::uint32_t flags=0;
    if(showItemGeometry&&Read(item+8,geometry)&&Read(geometry+0x54,owner)&&owner==item&&
       Read(geometry+0x50,parent)&&parent&&Read(geometry+0x3C,flags)&&(flags&0x400))
        reinterpret_cast<VoidFn>(showItemGeometry)(reinterpret_cast<void*>(item));
}
void StoreGeometry(std::uintptr_t item){
    SetState(item,1);
    std::uintptr_t geometry=0,owner=0;
    std::uint32_t flags=0;
    // State1 can return early on an already stored item whose geometry was
    // still enabled by hand drawing. Retire it through the same native
    // geometry routine, invalidating its draw cache and children.
    if(hideStoredGeometry&&Read(item+8,geometry)&&Read(geometry+0x54,owner)&&owner==item&&
       Read(geometry+0x3C,flags)&&!(flags&0x400))
        reinterpret_cast<VoidFn>(hideStoredGeometry)(reinterpret_cast<void*>(item));
}
void Reject(unsigned code){
    ++stats.rejected;stats.lastFailure=code;
    if(!settings.history)return;
    static unsigned lastCode=0;
    static DWORD logged=0;
    const auto now=GetTickCount();
    if(code!=lastCode||now-logged>=500){
        RecordHistory("interaction.rejected","native check",-1,{},0,0,static_cast<int>(code));
        lastCode=code;logged=now;
    }
}

bool EquipImpl(std::uintptr_t player,std::uint32_t ref,int h,bool pickup);
struct ReserveCredit {Receipt created;int previous=0;};
bool CreditReserve(std::uintptr_t player,std::uintptr_t weapon,int rounds,ReserveCredit& credit);
void UndoReserveCredit(std::uintptr_t player,std::uintptr_t weapon,const ReserveCredit& credit);

bool SplitPair(std::uintptr_t player,std::uint32_t ref,std::uint32_t (&result)[2],int pickupHand=-1) {
    if(!pairReady||!ref||pickupHand>1||!Player(player))return false;
    const auto original=Resolve(ref), inventory=Inventory(player), db=Database();
    const auto originalType=FirearmType(original);
    std::uint32_t hands=0,before[2]{};
    std::uintptr_t active=0,root=0;
    if(!originalType||!Owned(player,ref,original)||!Read(originalType+0x49,hands)||hands!=2||
       !HandReferences(player,before)||!Read(player+0x13D6,active)||
       !Read(db+0xAD8,root)||!root||!NativeReload::CanChangeHands(player,original))return false;

    const bool attached=active==original;
    if(pickupHand>=0&&(attached||before[pickupHand]))return false;
    // The same prototype resolver and ITEM factory used by 52C010 for the
    // game's stock paired pistols. Each half has a one-hand weapon type.
    using FindPair=std::uintptr_t(__thiscall*)(void*,void*);
    using Create=std::uintptr_t(__thiscall*)(void*,void*);
    using Count=unsigned(__thiscall*)(void*);
    using SetCount=void(__thiscall*)(void*,unsigned);
    using SetChamber=void(__thiscall*)(void*,bool);
    using Destroy=void(__thiscall*)(void*,unsigned);
    const auto type=reinterpret_cast<FindPair>(NativeProfile::Address(image,0x12BAD0))(
        reinterpret_cast<void*>(player),reinterpret_cast<void*>(originalType));
    std::uintptr_t table=0,method=0;
    if(!Class(type,0x1007D4,[](auto at,auto& value){return Read(at,value);})||!Read(type+0x49,hands)||hands!=1||
       !Read(type,table)||!Read(table+0x1DC,method)||method!=NativeProfile::Address(image,0x72BA0))return false;

    Receipt sides[2]{};
    bool appended[2]{};
    unsigned reserveOverflow=0;
    ReserveCredit credit;
    bool credited=false;
    const auto ownerRef=Reference(player);
    const auto remove=reinterpret_cast<RemoveFn>(NativeProfile::Address(image,0xA1620));
    const auto add=reinterpret_cast<AddFn>(NativeProfile::Address(image,0xA13D0));
    const auto setOwner=reinterpret_cast<OwnerFn>(NativeProfile::Address(image,0x73C20));
    const auto rollback=[&] {
        if(credited)UndoReserveCredit(player,sides[0].object,credit);
        for(unsigned i=0;i<2;++i){
            const auto item=sides[i];
            if(appended[i]&&Contains(player,item.reference))remove(reinterpret_cast<void*>(inventory),item.reference,true);
            if(attached||!item.object)continue;
            std::uintptr_t vt=0,dispose=0;
            if(!Read(item.object,vt)||!Read(vt+0x128,dispose)||dispose!=NativeProfile::Address(image,0x10D720))continue;
            if(PlayerOwns(player,item.reference,item.object))setOwner(reinterpret_cast<void*>(item.object),0,reinterpret_cast<void*>(root),false);
            reinterpret_cast<Destroy>(dispose)(reinterpret_cast<void*>(item.object),1);
        }
        ++stats.rollbacks;
        return false;
    };

    if(attached){
        for(unsigned i=0;i<2;++i){
            sides[i]={before[i],Resolve(before[i])};
            if(!before[i]||before[0]==before[1]||!PlayerOwns(player,before[i],sides[i].object)||
               FirearmType(sides[i].object)!=type||Contains(player,before[i])||!NativeReload::CanChangeHands(player,sides[i].object))return false;
        }
    }else{
        std::uint32_t rounds=0;
        if(!ownerRef||Resolve(ownerRef)!=player||!Read(original,table)||!Read(table+0x274,method)||
           method!=NativeProfile::Address(image,0x76B70)||!Read(original+0x83,rounds)||rounds>200)return false;
        const auto create=reinterpret_cast<Create>(NativeProfile::Address(image,0x72BA0));
        const auto feedCapacity=PhysicalReload::FixedFeedCapacity(ReloadProfile(type));
        std::uint32_t capacity=0;
        for(unsigned i=0;i<2;++i){
            const auto item=create(reinterpret_cast<void*>(type),reinterpret_cast<void*>(root));
            sides[i]={Reference(item),item};
            if(!sides[i].reference||Resolve(sides[i].reference)!=item||FirearmType(item)!=type||!Read(item,table)||
               !Read(table+0x278,method)||method!=NativeProfile::Address(image,0x76BD0))return rollback();
            const auto nativeCapacity=reinterpret_cast<Count>(NativeProfile::Address(image,0x76B80))(reinterpret_cast<void*>(item));
            if(!nativeCapacity||nativeCapacity>100)return rollback();
            const auto ownCapacity=feedCapacity?static_cast<unsigned>(feedCapacity):nativeCapacity;
            if(capacity&&ownCapacity!=capacity)return rollback();
            capacity=ownCapacity;
            // A range pickup can hold a full ammo box's worth of rounds.
            // Load each independent gun once and credit the rest once.
            const auto loaded=std::min(rounds,2*capacity);
            reserveOverflow=rounds-loaded;
            const auto first=pickupHand>=0?static_cast<unsigned>(pickupHand):1u;
            const auto count=loaded/2+(i==first?loaded%2:0);
            reinterpret_cast<SetCount>(method)(reinterpret_cast<void*>(item),count);
            reinterpret_cast<SetChamber>(NativeProfile::Address(image,0x76BE0))(reinterpret_cast<void*>(item),count!=0);
            SetState(item,1);
            setOwner(reinterpret_cast<void*>(item),ownerRef,reinterpret_cast<void*>(root),false);
            if(!PlayerOwns(player,sides[i].reference,item))return rollback();
        }
    }
    for(unsigned i=0;i<2;++i){
        const auto item=sides[i];
        const auto accepted=add(reinterpret_cast<void*>(inventory),item.reference);
        appended[i]=Contains(player,item.reference);
        if(accepted!=item.object||!appended[i]||!PlayerOwns(player,item.reference,item.object))return rollback();
    }
    if(reserveOverflow){
        credited=CreditReserve(player,sides[0].object,static_cast<int>(reserveOverflow),credit);
        if(!credited)return rollback();
    }
    if(attached&&!WriteValue(player+0x13D6,std::uintptr_t(0)))return rollback();
    remove(reinterpret_cast<void*>(inventory),ref,true);
    if(Contains(player,ref)){
        if(attached)WriteValue(player+0x13D6,active);
        return rollback();
    }
    // Keep the original's world state until the requested half is attached.
    // The world pickup caller can restore it if the hand transaction fails.
    if(pickupHand>=0){
        if(!EquipImpl(player,sides[pickupHand].reference,pickupHand,false))return rollback();
        StoreGeometry(sides[1-pickupHand].object);
    }
    // Leave the retired stock aggregate in native stored state until scene cleanup.
    StoreGeometry(original);
    result[0]=sides[0].reference;result[1]=sides[1].reference;
    RecordHistory("inventory.split_pair","left and right",-1,{ref,original},result[0],result[1],static_cast<int>(reserveOverflow));
    return true;
}
using BodyWake=bool(__thiscall*)(void*,bool,bool,bool);
using BodyPoint=bool(__thiscall*)(void*,Vec3*,unsigned);
using BodyPin=bool(__thiscall*)(void*,unsigned,const Vec3*);
using BodyUnpin=void(__thiscall*)(void*,unsigned);
bool WakeRagdoll(std::uintptr_t actor,bool sleepAllowed){
    // The last native argument selects one reserved ragdoll (6AE160).
    // Independent grips use the regular pool, which allocates per actor.
    return reinterpret_cast<BodyWake>(bodyPhysics.wake)(reinterpret_cast<void*>(actor),true,sleepAllowed,false);
}
constexpr unsigned BodyLimbs[]{10,11,14,15};
struct PhysicsParticle {Vec3 collision,current,previous,acceleration;float mass;};
static_assert(sizeof(PhysicsParticle)==0x34&&offsetof(PhysicsParticle,current)==0xC&&offsetof(PhysicsParticle,previous)==0x18);
using BodyParticlesFrame=std::array<PhysicsParticle,16>;
bool BodyOwner(std::uintptr_t actor){
    std::uintptr_t table=0,wake=0;
    std::uint32_t nativeDragger=0;
    return bodyPhysics&&Read(actor,table)&&Read(table+0x264,wake)&&wake==bodyPhysics.wake&&
        Read(actor+0x719,nativeDragger)&&!nativeDragger;
}
bool ScriptedOrtmeyerCorpse(std::uintptr_t actor);
bool CanGripBody(std::uintptr_t actor){
    unsigned char state=0,drag=0;
    if(!Read(actor+0x75E,state))return false;
    const bool authored=ScriptedOrtmeyerCorpse(actor);
    if(!authored&&!(state&8)&&(!Read(actor+0x75D,drag)||!(drag&0x10)))return false;
    return BodyOwner(actor)&&Class(actor,0x2003E9,[](auto at,auto& value){return Read(at,value);})&&
        (authored||(state&8)||DragAvailable(actor));
}
bool BodyHeld(){return bodyHolds[0].reference||bodyHolds[1].reference;}
bool BodyObjects(std::uintptr_t actor,BodyHold& objects){
    objects.actor=actor;
    return Read(actor+0x74,objects.modifier)&&objects.modifier&&
        Read(objects.modifier+0x28B,objects.ragdoll)&&objects.ragdoll&&
        Read(objects.ragdoll+0x183,objects.solver)&&objects.solver;
}
bool BodyParticles(const BodyHold& body,std::uintptr_t& particles,BodyParticlesFrame& data){
    unsigned count=0;
    return Read(body.solver+0x2D,count)&&count==data.size()&&
        Read(body.solver+0x13,particles)&&Read(particles,data);
}
bool DropGuardGun(std::uintptr_t actor,std::uint32_t gun,bool issueLoadout){
    std::uintptr_t table=0,drop=0;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!guardDrop||!Class(actor,0x2007D0,read)||!Read(actor,table)||!Read(table+0x414,drop)||drop!=guardDrop)return false;
    const auto actorRef=Reference(actor);
    std::uint32_t held[2]{};
    if(!actorRef||Resolve(actorRef)!=actor||!HandReferences(actor,held))return false;
    if(!gun&&issueLoadout&&guardLoadout&&!held[0]&&!held[1]){
        std::uint32_t assigned=0;unsigned char state=0;
        // +715 is the stock item template shared by this guard type. The
        // game's loadout helper instantiates it once and sets +75E bit 4.
        if(!Read(actor+0x75E,state)||(state&0x10)||!Read(actor+0x715,assigned)||
           !Class(Resolve(assigned),0x1007D3,read))return false;
        using Issue=std::uint32_t(__thiscall*)(void*);
        gun=reinterpret_cast<Issue>(guardLoadout)(reinterpret_cast<void*>(actor));
    }
    const auto item=Resolve(gun);
    if(!FirearmType(item)||!PlayerOwns(actor,gun,item))return false;
    const int hand=held[1]==gun?1:held[0]==gun?0:-1;
    if(hand>=0){
        // Stock ZHitman3Actor drops from the attached pose after detaching.
        // A shared two-handed item can occupy both slots but drops once.
        for(int h=1;h>=0;--h)if(held[h]==gun)Slip(actor,h);
        std::uint32_t after[2]{};
        if(Resolve(actorRef)!=actor||!PlayerOwns(actor,gun,item)||!HandReferences(actor,after)||
           after[0]==gun||after[1]==gun)return false;
    }else{
        CameraPose pose;
        if(!NativeBody::WorldRoot(actor,read,pose))return false;
        const float units=settings.unitsPerMetre;
        pose.position.y+=.78f*units;
        BodyHold body;
        std::uintptr_t particles=0;std::array<PhysicsParticle,16> data;
        unsigned char active=0;
        if(BodyObjects(actor,body)&&Read(body.ragdoll+0x15,active)&&active&&BodyParticles(body,particles,data)&&
           Finite(data[5].current)&&DistanceSquared(pose.position,data[5].current)<2.25f*units*units)
            pose.position=data[5].current;
        pose.position=Add(pose.position,Scale(pose.basis.right,.12f*units));
        reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(
            reinterpret_cast<void*>(item),&pose.basis,&pose.position);
        SetState(item,0);
    }
    using DropItem=void(__thiscall*)(void*,void*);
    reinterpret_cast<DropItem>(drop)(reinterpret_cast<void*>(actor),reinterpret_cast<void*>(item));
    std::uint32_t remaining=0;
    if(Resolve(gun)!=item||!WorldItem(item,false))return false;
    if(Resolve(actorRef)==actor){
        if(hand>=0&&guardFinishGunDrop)
            reinterpret_cast<DropItem>(guardFinishGunDrop)(reinterpret_cast<void*>(actor),reinterpret_cast<void*>(item));
        if(Read(actor+0x711,remaining)&&remaining==gun)WriteValue(actor+0x711,0u);
    }
    if(!WorldItem(item,true)&&enablePickup){
        using Pickup=void(__thiscall*)(void*,bool);
        reinterpret_cast<Pickup>(enablePickup)(reinterpret_cast<void*>(item),true);
    }
    AddCandidate(item,false);nextHover=0;
    RecordHistory("guard.weapon_drop",hand>=0?"held weapon":"concealed weapon",hand,{gun,item},actorRef,0,0,WorldItem(item,true));
    return true;
}
void __fastcall GuardDropAllHook(void* object,void*){
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    std::uint32_t stored=0;
    if(NativeInteractions::Enabled()&&gameThread==GetCurrentThreadId()&&actor!=currentPlayer&&
       VRBridge::Requested()&&VRBridge::Ready())Read(actor+0x711,stored);
    originalGuardDropAll(object);
    if(stored)DropGuardGun(actor,stored,false);
}
void ReleaseUnconsciousLoadout(std::uintptr_t actor){
    unsigned char state=0;
    std::uint32_t stored=0,held[2]{};
    if(!guardDrop||!Read(actor+0x75E,state)||!(state&8)||!HandReferences(actor,held)||!Read(actor+0x711,stored))return;
    if(held[1])DropGuardGun(actor,held[1],false);
    if(held[0]&&held[0]!=held[1])DropGuardGun(actor,held[0],false);
    if(stored&&stored!=held[0]&&stored!=held[1])DropGuardGun(actor,stored,false);
    else if(!stored&&!held[0]&&!held[1])DropGuardGun(actor,0,true);
}
bool ScriptedOrtmeyerCorpse(std::uintptr_t actor){
    // The Asylum's opening corpse has no stock drag action. Match its
    // authored pose and costume before allowing the original ragdoll solver.
    constexpr char costume[]="OrtMeyer_01";
    std::uintptr_t dress=0;
    char name[sizeof(costume)]{};
    unsigned char flags=0;
    return Read(actor+0x75D,flags)&&flags==0xCE&&Read(actor+0x58,dress)&&Read(dress,name)&&
        !std::memcmp(name,costume,sizeof(costume));
}
void ReleaseBodyItems(std::uintptr_t actor,bool keyOnly=false){
    const auto inventory=Inventory(actor);
    if(!inventory||!guardDrop)return;
    std::uintptr_t table=0,method=0;
    std::uint32_t held[2]{};
    if(!Read(actor,table)||!Read(table+0x414,method)||method!=guardDrop||!HandReferences(actor,held))return;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto action=reinterpret_cast<ActionFn>(NativeProfile::Address(image,0x73EE0));
    std::vector<Receipt> loot;
    if(!InventoryItems(inventory,read,[&](std::uint32_t ref){
        const auto item=Resolve(ref);
        if(ref==held[0]||ref==held[1]||FirearmType(item)||!HeldItemType(item)||!PlayerOwns(actor,ref,item))return true;
        if(keyOnly&&!NativeReference::ItemTemplateIs(item,"Item_Key_Car_01",read,Resolve))return true;
        if(AmmoBoxType(item)){
            std::uint32_t amount=0;
            if(!Read(item+0x6F,amount)||!amount||amount>1000000)return true;
        }else if(!action(reinterpret_cast<void*>(item),0))return true;
        loot.push_back({ref,item});
        return true;
    })||loot.empty())return;
    CameraPose pose;
    if(!NativeBody::WorldRoot(actor,read,pose))return;
    const float units=settings.unitsPerMetre;
    Vec3 origin=Add(pose.position,{0,.22f*units,0});
    BodyHold body;
    std::uintptr_t particles=0;
    std::array<PhysicsParticle,16> data;
    if(BodyObjects(actor,body)&&BodyParticles(body,particles,data)&&Finite(data[5].current)&&
       DistanceSquared(data[5].current,pose.position)<2.25f*units*units)origin=data[5].current;
    using DropItem=void(__thiscall*)(void*,void*);
    const auto drop=reinterpret_cast<DropItem>(method);
    for(unsigned i=0;i<loot.size();++i){
        const auto item=loot[i];
        if(!PlayerOwns(actor,item.reference,item.object))continue;
        float side=i%2?1.f:-1.f;
        if(keyOnly){
            CameraPose player;
            if(NativeBody::WorldRoot(currentPlayer,read,player)&&Dot(Subtract(player.position,origin),pose.basis.right)>0.f)side=1.f;
        }
        const auto along=.10f*static_cast<float>(i/2);
        const auto position=Add(origin,Scale(Add(Scale(pose.basis.right,(keyOnly?.48f:.26f)*side),Scale(pose.basis.forward,along)),units));
        reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(
            reinterpret_cast<void*>(item.object),&pose.basis,&position);
        SetState(item.object,0);
        ShowItemGeometry(item.object);
        drop(reinterpret_cast<void*>(actor),reinterpret_cast<void*>(item.object));
        if(Resolve(item.reference)!=item.object||!WorldItem(item.object,false))continue;
        ShowItemGeometry(item.object);
        if(enablePickup){
            using Pickup=void(__thiscall*)(void*,bool);
            reinterpret_cast<Pickup>(enablePickup)(reinterpret_cast<void*>(item.object),true);
        }
        AddCandidate(item.object,false);nextHover=0;
        RecordHistory("body.item_drop","loose inventory item",-1,item,Reference(actor));
    }
}
void SaveBodyPose(const BodyHold& body,BodyPreview& preview,DWORD now){
    std::uintptr_t particles=0;
    std::array<PhysicsParticle,16> data;
    preview.poseValid=false;
    if(!BodyParticles(body,particles,data))return;
    for(unsigned i=0;i<data.size();++i){
        if(!Finite(data[i].current))return;
        preview.sleepingPose[i]=data[i].current;
    }
    preview.modifier=body.modifier;
    preview.poseTick=now;preview.poseValid=true;
}
DownedTarget* RecordedBody(Receipt actor,std::uintptr_t scene){
    const auto entry=std::find_if(downedTargets.begin(),downedTargets.end(),[&](const auto& body){
        return body.actor.reference==actor.reference&&body.actor.object==actor.object&&body.scene==scene;
    });
    return entry==downedTargets.end()?nullptr:&*entry;
}
void WatchBodySettle(Receipt actor,DWORD now,bool ownsRagdoll=false){
    std::uintptr_t scene=0;
    if(!Read(Database()+0xAD8,scene)||!scene)return;
    if(auto* entry=RecordedBody(actor,scene)){
        entry->body={};
        entry->settling=now;
        entry->ownsRagdoll=entry->ownsRagdoll||ownsRagdoll;
    }
}
void CaptureDownedBodyPoses(DWORD now,std::uintptr_t scene){
    if(nextBodyPoseCapture&&static_cast<LONG>(now-nextBodyPoseCapture)<0)return;
    nextBodyPoseCapture=now+80;
    for(auto& entry:downedTargets){
        if(!entry.settling)continue;
        const auto actor=entry.actor.object;
        BodyHold body;
        unsigned char active=0;
        if(entry.scene!=scene||Resolve(entry.actor.reference)!=actor||!CanGripBody(actor)||
           !Fresh(now,entry.settling,12000)||!BodyObjects(actor,body)||
           !Read(body.ragdoll+0x15,active)||!active){
            entry.settling=0;
            continue;
        }
        if(bodyHolds[0].actor==actor||bodyHolds[1].actor==actor)continue;
        CameraPose root;
        if(!WorldPose(actor,root))continue;
        auto& pose=entry.body;
        SaveBodyPose(body,pose,now);
        if(!pose.poseValid)continue;
        pose.actor=actor;pose.root=root.position;pose.settled=true;
        for(unsigned i=0;i<std::size(BodyLimbs);++i)pose.points[i]=pose.sleepingPose[BodyLimbs[i]];
        pose.available=(1u<<std::size(BodyLimbs))-1u;
    }
}
bool RestoreBodyPose(const BodyHold& body,const BodyPreview& preview){
    std::uintptr_t particles=0;
    std::array<PhysicsParticle,16> data;
    if(!preview.poseValid||preview.actor!=body.actor||preview.modifier!=body.modifier||
       !BodyParticles(body,particles,data))return false;
    const auto units=settings.unitsPerMetre;
    if(!preview.settled){
        const auto shift=Subtract(preview.sleepingPose[0],data[0].current);
        if(!Finite(shift)||Dot(shift,shift)>.25f*units*units)return false;
        for(unsigned i=0;i<data.size();++i){
            if(!Finite(data[i].current)||DistanceSquared(Add(data[i].current,shift),preview.sleepingPose[i])>.0144f*units*units)
                return false;
        }
    }
    // Once the native pool recycles its solver, an offscreen body's new
    // particles can come from the standing rig. Restore its own settled
    // world-space pose before pinning any limb or stepping physics.
    for(unsigned i=0;i<data.size();++i){
        data[i].collision=data[i].current=data[i].previous=preview.sleepingPose[i];
        data[i].acceleration={};
    }
    return WriteValue(particles,data);
}
bool CurrentBodyPreview(const BodyPreview& preview,std::uintptr_t actor,Vec3 root,DWORD now){
    const float units=settings.unitsPerMetre;
    return preview.actor==actor&&
        (DistanceSquared(preview.root,root)<.04f*units*units||
         (!preview.settled&&preview.poseValid&&Fresh(now,preview.poseTick,2500)));
}
bool OwnBodyPin(const BodyHold& held){
    BodyHold current;
    unsigned assigned=0,nativeDragger=0;
    Vec3 target;
    return held.reference&&Resolve(held.reference)==held.actor&&
        Read(held.actor+0x719,nativeDragger)&&!nativeDragger&&BodyObjects(held.actor,current)&&
        current.modifier==held.modifier&&current.ragdoll==held.ragdoll&&
        Read(current.ragdoll+0x43+4*held.limb,assigned)&&assigned==1&&
        Read(current.ragdoll+0xC3+sizeof(Vec3)*held.limb,target)&&DistanceSquared(held.target,target)<.001f;
}
void StopBody(std::uintptr_t player,unsigned hand){
    auto& held=bodyHolds[hand];
    if(OwnBodyPin(held)){
        reinterpret_cast<BodyUnpin>(bodyPhysics.unpin)(reinterpret_cast<void*>(held.ragdoll),held.limb);
        if(bodyHolds[1-hand].actor!=held.actor&&Player(player)&&BodyOwner(held.actor)){
            WakeRagdoll(held.actor,true);
            WatchBodySettle({held.reference,held.actor},GetTickCount());
        }
        RecordHistory("body.release","limb unpinned",hand,{},held.reference,bodyHolds[1-hand].reference,held.limb);
        ++stats.bodyStops;
    }
    held={};
}
float LimbReach(Vec3 limb,Vec3 palm,Vec3 aim){
    return BodyReachScore(limb,palm,aim,settings.unitsPerMetre);
}
bool NearestBodyLimb(const BodyHold& body,Vec3 palm,Vec3 aim,float& nearest,unsigned& limb,Vec3& point,
                     BodyPreview* preview=nullptr,std::uintptr_t player=0,std::uintptr_t otherBody=0){
    bool found=false;
    for(unsigned i=0;i<std::size(BodyLimbs);++i){
        const auto index=BodyLimbs[i];
        Vec3 candidate;
        unsigned assigned=0;
        if(!Read(body.ragdoll+0x43+4*index,assigned)||assigned||
           !reinterpret_cast<BodyPoint>(bodyPhysics.point)(reinterpret_cast<void*>(body.modifier),&candidate,index)||
           !Finite(candidate))continue;
        if(preview){preview->points[i]=candidate;preview->available|=1u<<i;}
        const auto distance=LimbReach(candidate,palm,aim);
        if(distance>=nearest)continue;
        NativeReticleTrace::Contact obstruction;
        if(player&&NativeReticleTrace::TraceItem(player,body.actor,palm,candidate,obstruction,otherBody)==NativeReticleTrace::SegmentResult::Hit&&
           DistanceSquared(obstruction.point,candidate)>.0064f*settings.unitsPerMetre*settings.unitsPerMetre)continue;
        nearest=distance;limb=index;point=candidate;found=true;
    }
    return found;
}
enum class HitKind {Thrown,ThrownBlade,Stock,Blade,ColdWeapon,Tool,Fist,Stun};
enum class ToolKind {None,Blunt,Blade,ColdWeapon,Special,Stun};
ToolKind PhysicalTool(std::uintptr_t type){
    std::uintptr_t pointer=0;
    char name[64]{};
    if(!Read(type+4,pointer)||!Read(pointer,name)||!std::memchr(name,0,sizeof(name)))return ToolKind::None;
    if(!std::strncmp(name,"CC_Knife",8)||!std::strcmp(name,"CC_Sword_Chinese_01")||
       !std::strcmp(name,"CC_MeatHook_01"))return ToolKind::Blade;
    if(!std::strcmp(name,"CC_CueStick_01")||!std::strcmp(name,"CC_FirePoker_01")||
       !std::strcmp(name,"CC_Shovel_01"))return ToolKind::ColdWeapon;
    if(!std::strcmp(name,"CC_StunGun_01"))return ToolKind::Stun;
    if(!std::strncmp(name,"CC_Fiber",8)||!std::strncmp(name,"CC_Syringe",10)||
       !std::strncmp(name,"CC_BoltGun",10))return ToolKind::Special;
    return ToolKind::Blunt;
}
bool ItemBounds(std::uintptr_t item,Vec3& centre,Vec3& extent,bool visibleOnly){
    std::uintptr_t table=0,bounds=0;
    if(!releaseBounds||!Read(item,table)||!Read(table+0x1D0,bounds)||bounds!=releaseBounds)return false;
    using Bounds=void(__thiscall*)(void*,Vec3*,Vec3*,bool);
    reinterpret_cast<Bounds>(bounds)(reinterpret_cast<void*>(item),&centre,&extent,visibleOnly);
    const float units=settings.unitsPerMetre;
    return Finite(centre)&&Finite(extent)&&Dot(centre,centre)<=4.f*units*units&&Dot(extent,extent)<=4.f*units*units&&
        extent.x>=0&&extent.y>=0&&extent.z>=0&&extent.x+extent.y+extent.z>=.001f*units;
}
Vec3 ToolTip(Vec3 centre,Vec3 extent,Vec3 wristInItem){
    const Vec3 axis=extent.x>=extent.y&&extent.x>=extent.z?Vec3{extent.x,0,0}:
        extent.y>=extent.z?Vec3{0,extent.y,0}:Vec3{0,0,extent.z};
    return Add(centre,Scale(axis,Dot(Subtract(centre,wristInItem),axis)>=0.f?1.f:-1.f));
}
bool AimThrownBlade(CameraPose& pose,Vec3 localAxis,Vec3 velocity){
    Vec3 from,to;
    if(!NativeArmMath::Unit(NativeWeaponMath::Transform(pose.basis,localAxis),from)||!NativeArmMath::Unit(velocity,to))return false;
    auto axis=Cross(from,to);
    const float cosine=std::clamp(Dot(from,to),-1.f,1.f);
    const float sine=std::sqrt(Dot(axis,axis));
    if(sine<.0001f&&cosine>0.f)return true;
    if(sine<.0001f){
        if(!NativeArmMath::Unit(Cross(from,std::fabs(from.y)<.8f?Vec3{0,1,0}:Vec3{1,0,0}),axis))return false;
    }else axis=Scale(axis,1.f/sine);
    const auto rotate=[&](Vec3 v){
        return Add(Add(Scale(v,cosine),Scale(Cross(axis,v),sine)),Scale(axis,Dot(axis,v)*(1.f-cosine)));
    };
    const Basis aimed{rotate(pose.basis.forward),rotate(pose.basis.up),rotate(pose.basis.right)};
    if(!ValidateBasis(aimed,.05f))return false;
    pose.basis=aimed;
    return true;
}
bool ActorStrikeTarget(std::uintptr_t actor){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    unsigned char state=0;
    if(!Class(actor,0x2003E9,read)||!Read(actor+0x75E,state)||(state&8)||DragAvailable(actor)||ScriptedOrtmeyerCorpse(actor))
        return false;
    return std::none_of(knockouts.begin(),knockouts.end(),[&](const auto& pending){return pending.victim.object==actor;});
}
struct VisionFrame {
    std::uintptr_t scene=0,tracker=0,component=0;
    DWORD sampled=0;
    std::array<NativeAssaultWitness::ObjectSlot,NativeAssaultWitness::Capacity> objects{};
    std::array<NativeAssaultWitness::Seer,NativeAssaultWitness::Capacity> seers{};
};
bool ReadVision(VisionFrame& out){
    if(!findVisionObject)return false;
    const auto db=Database();
    std::uintptr_t table=0,find=0;
    if(!Read(db+0xAD8,out.scene)||!Read(out.scene,table)||!Read(table+0x174,find)||find!=findVisionObject)return false;
    using Find=std::uintptr_t(__thiscall*)(void*,const char*,unsigned);
    const auto tracker=reinterpret_cast<Find>(find)(reinterpret_cast<void*>(out.scene),"TrackLinkObjects",0);
    if(!Read(tracker,table)||table!=NativeProfile::Address(image,0x314240))return false;
    out.tracker=tracker;
    using FindComponent=std::uintptr_t(__thiscall*)(void*,const char*);
    const auto component=reinterpret_cast<FindComponent>(NativeProfile::Address(image,0x3F530));
    for(const auto* name:{"CheckVisible","ZLIST_CheckVisible"}){
        const auto sight=component(reinterpret_cast<void*>(tracker),name);
        if(Read(sight,table)&&table==NativeProfile::Address(image,0x31A6D8)){
            out.component=sight;
            return Read(sight+0x48,out.objects)&&Read(sight+0x688,out.seers);
        }
    }
    return false;
}
const VisionFrame* CurrentVision(){
    static VisionFrame sight;
    static DWORD sampled=0;
    std::uintptr_t scene=0;
    const DWORD now=GetTickCount();
    if(!Read(Database()+0xAD8,scene)||!scene)return nullptr;
    if(scene!=sight.scene||!sight.component||now-sampled>=16){
        sight={};
        if(!ReadVision(sight)){sight={};return nullptr;}
        sight.sampled=sampled=now;
    }
    return &sight;
}
bool WitnessLooksAt(std::uintptr_t player,const VisionFrame& vision,const NativeAssaultWitness::Seer& observer,
                    std::uintptr_t actor,Vec3 point){
    if(!findWitnessEye||!Finite(point)||!std::isfinite(observer.range)||observer.range<=0.f)return false;
    CameraPose root;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!NativeBody::WorldRoot(actor,read,root)||
       DistanceSquared(root.position,point)>observer.range*observer.range)return false;
    Vec3 eye,forward,offset;
    std::memcpy(&offset,observer.detail+4,sizeof(offset));
    using Eye=void(__thiscall*)(void*,Vec3*,Vec3*,void*,const Vec3*,bool);
    reinterpret_cast<Eye>(findWitnessEye)(reinterpret_cast<void*>(vision.component),&eye,&forward,
        reinterpret_cast<void*>(actor),&offset,true);
    if(!NativeAssaultWitness::InView(eye,forward,point,observer.range,observer.horizontalCosine))return false;
    const auto segment=Subtract(point,eye);
    const float length=std::sqrt(Dot(segment,segment));
    const float trim=std::min(.07f*settings.unitsPerMetre,.25f*length);
    point=Subtract(point,Scale(segment,trim/length));
    return NativeReticleTrace::ClearSight(player,eye,point);
}
bool WitnessSource(std::uintptr_t player,Vec3& point) {
    NativeBody::EyeAnchor head;
    if(!NativeBody::ReadEyeAnchor(image,player,[](auto at,auto& value){return Read(at,value);},head,settings.unitsPerMetre))
        return false;
    point=Subtract(head.eyeWorld,{0,.23f*settings.unitsPerMetre,0});
    return Finite(point);
}

// The scripting engine stores each input/output value in an 8-byte cell.
// GetVisibleWeaponTypeOfCharacter uses inputs (target, observer), output 0.
std::uintptr_t ScriptCell(std::uintptr_t arguments,std::uintptr_t member,unsigned index) {
    std::uintptr_t list=0,vector=0,values=0;
    std::uint32_t start=0,count=0;
    if(!Read(arguments+member,list)||!Read(list,vector)||!Read(vector,values)||!values||
       !Read(list+4,start)||!Read(list+8,count)||index>=count||start>8192)return 0;
    return values+8*(start+index);
}

bool IsTrackedUnconscious(std::uint32_t ref,std::uintptr_t actor,std::uintptr_t scene){
    if(!ref||!actor||!scene)return false;
    const auto record=std::find_if(downedTargets.begin(),downedTargets.end(),[&](const auto& entry){
        return entry.scene==scene&&entry.actor.reference==ref&&entry.actor.object==actor;});
    unsigned char state=0;
    return record!=downedTargets.end()&&Read(actor+0x75E,state)&&(state&8);
}
void __fastcall IsDeadBodyHook(void* function,void*,void* arguments){
    originalIsDeadBody(function,arguments);
    if(!NativeInteractions::Enabled()||gameThread!=GetCurrentThreadId()||!currentPlayer||
       !VRBridge::Requested()||!VRBridge::Ready())return;
    const auto call=reinterpret_cast<std::uintptr_t>(arguments);
    std::uint32_t body=0;
    std::uintptr_t scene=0;
    if(Read(ScriptCell(call,0x0C,0),body)&&Read(Database()+0xAD8,scene)&&
       IsTrackedUnconscious(body,Resolve(body),scene))
        WriteValue(ScriptCell(call,0x10,0),1u);
}
void UpdateDownedTargets(DWORD now){
    if(!originalIsDeadBody||!findWitnessMessage||!sendWitnessMessage||
       (nextDownedUpdate&&static_cast<LONG>(now-nextDownedUpdate)<0))return;
    nextDownedUpdate=now+250;
    if(std::none_of(downedTargets.begin(),downedTargets.end(),[](const auto& body){return body.actor.reference!=0;}))return;
    VisionFrame sight;
    if(!ReadVision(sight))return;
    using Id=std::uint16_t(__thiscall*)(void*,const char*,unsigned);
    using Send=void(__thiscall*)(void*,void*,std::uint16_t,void*);
    const auto message=reinterpret_cast<Id>(findWitnessMessage)(reinterpret_cast<void*>(Database()),"Msg_ObjectAdd",0);
    if(!message)return;
    for(auto& body:downedTargets){
        if(!body.actor.reference)continue;
        const auto ref=body.actor.reference;
        const auto actor=Resolve(ref);
        if(body.scene!=sight.scene||actor!=body.actor.object){body={};continue;}
        if(IsTrackedUnconscious(ref,actor,sight.scene)&&NativeAssaultWitness::Find(sight.objects,ref)==NativeAssaultWitness::Capacity){
            // Actor death registers a target (never a seer) with the same
            // by-value ZREF before native guards start evaluating bodies.
            reinterpret_cast<Send>(sendWitnessMessage)(reinterpret_cast<void*>(actor),reinterpret_cast<void*>(sight.tracker),
                message,reinterpret_cast<void*>(static_cast<std::uintptr_t>(ref)));
        }
    }
}

bool UnseenWeapon(std::uintptr_t player,std::uint32_t observerRef,const VisionFrame& vision){
    using NativeReticleTrace::SegmentResult;
    const auto row=std::find_if(vision.seers.begin(),vision.seers.end(),[&](const auto& entry){return entry.reference==observerRef;});
    const auto actor=Resolve(observerRef);
    if(!observerRef||!actor||actor==player)return false;
    Vec3 from,forward;
    const bool seer=row!=vision.seers.end()&&findWitnessEye&&
        std::isfinite(row->range)&&row->range>0.f&&std::isfinite(row->horizontalCosine);
    if(seer){
        Vec3 offset;
        std::memcpy(&offset,row->detail+4,sizeof(offset));
        using Eye=void(__thiscall*)(void*,Vec3*,Vec3*,void*,const Vec3*,bool);
        reinterpret_cast<Eye>(findWitnessEye)(reinterpret_cast<void*>(vision.component),&from,&forward,
            reinterpret_cast<void*>(actor),&offset,true);
        if(!Finite(from)||!Finite(forward)||std::hypot(forward.x,forward.z)<=.01f)return false;
    }else{
        // Sight rows are populated incrementally. A valid NPC without a row
        // can still have a wall between its native eye and the tracked gun.
        NativeBody::EyeAnchor eye;
        const auto read=[](auto at,auto& value){return Read(at,value);};
        if(!Class(actor,0x2003E9,read)||!NativeBody::ReadEyeAnchor(image,actor,read,eye,settings.unitsPerMetre))return false;
        from=eye.eyeWorld;
    }

    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return false;
    NativeHands::VisualTargets tracking;
    const bool hands=NativeHands::GetVisualTargets(tracking)&&tracking.player==player&&Fresh(GetTickCount(),tracking.tick);
    const auto units=settings.unitsPerMetre;
    unsigned checked=0;
    for(unsigned hand=0;hand<2;++hand){
        const auto item=Resolve(held[hand]);
        if(!FirearmType(item))continue;
        const bool wrist=hands&&tracking.active[hand]&&ValidatePose(tracking.pose[hand],.05f);
        CameraPose gun;
        const bool geometry=WorldPose(item,gun)&&(!wrist||
            DistanceSquared(gun.position,tracking.pose[hand].position)<(CanStow(item)?.16f:1.44f)*units*units);
        if(!wrist&&!geometry)return false;

        // The guard can see the player above cover while the weapon is held
        // below it. Test the held object, using the tracked grip during draw
        // while the stock weapon geometry can still be at its old position.
        const std::array<Vec3,2> points{wrist?tracking.pose[hand].position:gun.position,gun.position};
        const unsigned count=wrist&&geometry?2u:1u;
        for(unsigned i=0;i<count;++i){
            auto point=points[i];
            ++checked;
            if(seer&&!NativeAssaultWitness::InView(from,forward,point,row->range,row->horizontalCosine))continue;
            Vec3 direction;
            if(NativeArmMath::Unit(Subtract(point,from),direction))
                point=Subtract(point,Scale(direction,.07f*units));
            if(NativeReticleTrace::TraceSight(player,from,point)!=SegmentResult::Hit)return false;
        }
    }
    // A valid eye/cone excludes points behind the guard even in open space.
    return checked!=0;
}

bool TrackedPistol(unsigned hand,std::uint32_t held){
    const auto& own=receipt[hand];
    return held&&held==own.reference&&Resolve(held)==own.object&&ConcealableFirearm(FirearmType(own.object));
}

bool NoWeaponWitness(std::uintptr_t player){
    const auto* sight=CurrentVision();
    const auto reference=Reference(player);
    if(!sight||!reference)return false;
    const auto target=NativeAssaultWitness::Find(sight->objects,reference);
    for(const auto& seer:sight->seers){
        if(!seer.reference||seer.reference==reference)continue;
        if((target==NativeAssaultWitness::Capacity||seer.Sees(target))&&!UnseenWeapon(player,seer.reference,*sight))return false;
    }
    return true;
}
bool TrackedPistolsNotFiring(const std::uint32_t (&held)[2]){
    if(!held[0]&&!held[1])return false;
    for(unsigned hand=0;hand<2;++hand)if(held[hand]){
        unsigned char firing=0;
        if(!TrackedPistol(hand,held[hand])||!Read(receipt[hand].object+0xFA,firing)||firing)return false;
    }
    return true;
}

struct ShoulderWeapon {
    Receipt item;
    int kind=0;
};
using ShoulderWeapons=std::array<ShoulderWeapon,2>;

ShoulderWeapons ExposedShoulders(std::uintptr_t player){
    ShoulderWeapons result{};
    const Receipt shoulders[]{BulkyShoulderItem(0),BulkyShoulderItem(1)};
    if(!shoulders[0].reference&&!shoulders[1].reference)return result;
    std::uint32_t held[2]{};
    if(!Read(player+0x395,held[0])||!Read(player+0x3FD,held[1]))return result;
    for(unsigned side=0;side<2;++side){
        const auto item=shoulders[side];
        if(!item.reference||item.reference==held[0]||item.reference==held[1]||
           !Owned(player,item.reference,item.object)||!ExposedShoulderItem(item.object))continue;
        std::uintptr_t name=0;
        char label[64]{};
        const auto firearm=FirearmType(item.object);
        if(!firearm){result[side]={item,1};continue;}
        if(!Read(firearm+4,name)||!Read(name,label)||!std::memchr(label,0,sizeof(label)))continue;
        // Match the weapon categories used by GetWeaponTypeOfCharacter.
        const int kind=!_strnicmp(label,"CC_",3)?1:!_strnicmp(label,"Gun",3)?2:
            !_strnicmp(label,"Sub",3)||!_strnicmp(label,"Smg",3)?3:!_strnicmp(label,"Rifle",5)?4:5;
        result[side]={item,kind};
    }
    return result;
}

unsigned ShoulderSight(std::uintptr_t player,const ShoulderWeapons& weapons,const VisionFrame* vision,std::uint32_t observer=0){
    if(!vision||!vision->component||(!weapons[0].kind&&!weapons[1].kind))return 0;
    struct SightSample {
        std::uintptr_t player=0,scene=0;
        std::uint32_t refs[2]{};
        DWORD tick=0,visionTick=0;
        Vec3 points[2][2]{};
        Vec3 playerRoot{};
        unsigned extent=0;
        std::array<std::int8_t,NativeAssaultWitness::Capacity> seen{};
    };
    static SightSample sample;
    const auto now=GetTickCount();
    if(sample.player!=player||sample.scene!=vision->scene||sample.visionTick!=vision->sampled||now-sample.tick>=16||
       sample.refs[0]!=weapons[0].item.reference||sample.refs[1]!=weapons[1].item.reference){
        sample.player=player;sample.scene=vision->scene;sample.tick=now;sample.visionTick=vision->sampled;
        sample.refs[0]=weapons[0].item.reference;sample.refs[1]=weapons[1].item.reference;
        sample.seen.fill(-1);sample.extent=0;
        Vec3 centre;
        CameraPose root;
        const auto read=[](auto at,auto& value){return Read(at,value);};
        if(!NativeBody::WorldRoot(player,read,root))return 0;
        sample.playerRoot=root.position;
        const auto scale=settings.unitsPerMetre;
        if(!WitnessSource(player,centre))centre=Add(root.position,{0,1.43f*scale,0});
        centre=Subtract(centre,Scale(root.basis.forward,.14f*scale));
        for(unsigned side=0;side<2;++side){
            if(!weapons[side].kind)continue;
            const auto point=Add(centre,Scale(root.basis.right,(side?.23f:-.23f)*scale));
            sample.points[side][0]=Add(point,{0,.15f*scale,0});
            sample.points[side][1]=Subtract(point,{0,.24f*scale,0});
            sample.extent|=1u<<side;
        }
    }
    auto visible=[&](const auto& row,std::uintptr_t actor){
        unsigned char flags=0;
        if(!Read(actor+0x687,flags)||!(flags&8))return 0u;
        // The stock visible-weapon query also requires close range for
        // melee weapons and pistols. Long guns use the ordinary sight cone.
        bool canInspectClose=false;
        if((weapons[0].kind>0&&weapons[0].kind<=2)||(weapons[1].kind>0&&weapons[1].kind<=2)){
            float radius=0;
            CameraPose observerRoot;
            const auto read=[](auto at,auto& value){return Read(at,value);};
            canInspectClose=Read(actor+0x6F1,radius)&&std::isfinite(radius)&&radius>0.f&&
                NativeBody::WorldRoot(actor,read,observerRoot)&&DistanceSquared(observerRoot.position,sample.playerRoot)<radius*radius;
        }
        unsigned seen=0;
        for(unsigned side=0;side<2;++side){
            if((sample.extent&(1u<<side))&&(weapons[side].kind>2||canInspectClose)&&
               (WitnessLooksAt(player,*vision,row,actor,sample.points[side][0])||
                WitnessLooksAt(player,*vision,row,actor,sample.points[side][1])))seen|=1u<<side;
        }
        return seen;
    };
    unsigned seen=0;
    for(unsigned i=0;i<vision->seers.size()&&seen!=sample.extent;++i){
        const auto& row=vision->seers[i];
        if(!row.reference||(observer&&row.reference!=observer))continue;
        if(sample.seen[i]<0){
            const auto actor=Resolve(row.reference);
            sample.seen[i]=static_cast<std::int8_t>(actor!=player&&ActorStrikeTarget(actor)?visible(row,actor):0);
        }
        seen|=static_cast<unsigned>(sample.seen[i]);
        if(observer)return seen;
    }
    return seen;
}

int MostVisibleShoulder(const ShoulderWeapons& weapons,unsigned visible){
    return std::max(visible&1u?weapons[0].kind:0,visible&2u?weapons[1].kind:0);
}

bool OutfitPermitsShoulder(std::uintptr_t player,std::uintptr_t item){
    std::uintptr_t list=0,table=0,begin=0,next=0;
    if(!Read(player+0x1359,list)||!list)return true;
    const auto inCode=[&](std::uintptr_t address){return address>=image+0x1000&&address<image+0x30D000;};
    if(!Read(list,table)||table<image+0x30D000||table>=image+0x39B000||
       !Read(table+0x48,begin)||!inCode(begin)||!Read(table+0x58,next)||!inCode(next))return true;

    // The native IsWeaponAllowed walks the disguise's REFTAB and compares
    // its resolved entries to the firearm's v268 permission object.
    auto permission=HeldItemType(item);
    if(FirearmType(item)){
        std::uintptr_t methods=0,getter=0;
        const auto expected=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x74C10:0x74C00);
        constexpr unsigned char readPermission[]={0x8B,0x81,0xEC,0,0,0,0xC3};
        if(!Read(item,methods)||!Read(methods+0x268,getter)||getter!=expected||
           !SameBytes(getter,readPermission)||!Read(item+0xEC,permission))return true;
    }
    using Begin=void(__thiscall*)(void*,void*);
    using Next=std::uint32_t(__thiscall*)(void*,void*);
    std::uintptr_t iterator[3]{};
    reinterpret_cast<Begin>(begin)(reinterpret_cast<void*>(list),iterator);
    for(unsigned i=0;i<256;++i){
        const auto ref=reinterpret_cast<Next>(next)(reinterpret_cast<void*>(list),iterator);
        if(!iterator[0])return false;
        if(permission&&Resolve(ref)==permission)return true;
    }
    return true;
}

constexpr const char* RawQuery="weapon.type";
constexpr const char* VisibleQuery="weapon.visible";
constexpr const char* AllowedQuery="weapon.allowed";
void HistoryWeapon(const char* query,const char* decision,std::uint32_t observer,int native,int result){
    if(!settings.history||!history.owner)return;
    struct Sample {std::uint32_t scene=0,observer=0;const char* query=nullptr;const char* decision=nullptr;
        DWORD tick=0;int native=0,result=0;};
    static std::array<Sample,128> samples;
    auto found=std::find_if(samples.begin(),samples.end(),[&](const auto& s){
        return s.scene==history.scene&&s.query==query&&s.observer==observer;
    });
    const auto now=GetTickCount();
    const bool relevant=query==AllowedQuery?(!native||!result):(native>0||result>0);
    if(found!=samples.end()){
        const bool same=found->native==native&&found->result==result&&!std::strcmp(found->decision,decision);
        if(same&&(!relevant||now-found->tick<2000))return;
    }else{
        if(!relevant)return;
        found=std::max_element(samples.begin(),samples.end(),[&](const auto& a,const auto& b){
            return now-a.tick<now-b.tick;
        });
    }
    *found={history.scene,observer,query,decision,now,native,result};
    RecordHistory(query,decision,-1,{},history.player,observer,native,result);
}

void __fastcall RawWeaponHook(void* function,void*,void* arguments){
    originalRawWeapon(function,arguments);
    if(!NativeInteractions::Enabled()||!currentPlayer||gameThread!=GetCurrentThreadId()||
       (!settings.history&&!receipt[0].reference&&!receipt[1].reference&&holsters[0].empty()&&holsters[1].empty())||
       !VRBridge::Requested()||!VRBridge::Ready()||
       NativeCamera::InputContext()!=VRIPC::kInputGame)return;
    const auto call=reinterpret_cast<std::uintptr_t>(arguments);
    std::uintptr_t inputs=0;
    unsigned arity=0;
    std::uint32_t target=0;
    int kind=0;
    const auto result=ScriptCell(call,0x10,0);
    if(!Read(call+0x0C,inputs)||!Read(inputs+8,arity)||arity!=1||!Read(result,kind)||
       !Read(ScriptCell(call,0x0C,0),target)||Resolve(target)!=currentPlayer)return;
    // GetVisibleWeaponType also calls this stock leaf with two arguments.
    // Leave that result to its exact observer check. The one-argument query
    // can run outside Player::Update and otherwise cache an unseen draw.
    std::uint32_t held[2]{};
    // Reloading keeps the held weapon subject to the same sight check.
    const bool hidden=kind>0&&HandReferences(currentPlayer,held)&&TrackedPistolsNotFiring(held)&&
        NoWeaponWitness(currentPlayer);
    const auto weapons=ExposedShoulders(currentPlayer);
    const auto* sight=(weapons[0].kind||weapons[1].kind)?CurrentVision():nullptr;
    const int carried=MostVisibleShoulder(weapons,ShoulderSight(currentPlayer,weapons,sight));
    const int native=hidden?0:kind;
    const int answer=carried?std::max(native,carried):native;
    if(answer!=kind&&!WriteValue(result,answer))return;
    if(hidden&&answer==0)++stats.weaponSightBlocked;
    HistoryWeapon(RawQuery,carried?"exposed shoulder":hidden?"no weapon witness":"native",0,kind,answer);
}

void __fastcall VisibleWeaponHook(void* function,void*,void* arguments) {
    originalVisibleWeapon(function,arguments);
    if(!NativeInteractions::Enabled()||!VRBridge::Requested()||!VRBridge::Ready()||!currentPlayer||
       gameThread!=GetCurrentThreadId()||NativeCamera::InputContext()!=VRIPC::kInputGame)return;

    const auto call=reinterpret_cast<std::uintptr_t>(arguments);
    const auto result=ScriptCell(call,0x10,0);
    std::uint32_t target=0,observer=0;
    int kind=0;
    if(!Read(result,kind)||!Read(ScriptCell(call,0x0C,0),target)||Resolve(target)!=currentPlayer||
       !Read(ScriptCell(call,0x0C,1),observer)||!observer)return;
    std::uint32_t held[2]{};
    const auto tracked=[&](unsigned h){return held[h]&&receipt[h].reference==held[h]&&
        Resolve(held[h])==receipt[h].object&&FirearmType(receipt[h].object);};
    const bool checkHeld=kind>0&&HandReferences(currentPlayer,held)&&(tracked(0)||tracked(1));
    const auto weapons=ExposedShoulders(currentPlayer);
    // Native 595440 applies a distance check even if the player is behind a
    // wall. Confirm sight for this exact observer before exposing a VR gun
    // in the hand or on either shoulder.
    const auto* sight=(checkHeld||weapons[0].kind||weapons[1].kind)?CurrentVision():nullptr;
    const bool hidden=checkHeld&&sight&&UnseenWeapon(currentPlayer,observer,*sight);
    const int carried=MostVisibleShoulder(weapons,ShoulderSight(currentPlayer,weapons,sight,observer));
    const int native=hidden?0:kind;
    const int answer=carried?std::max(native,carried):native;
    if(answer!=kind&&!WriteValue(result,answer))return;
    if(hidden&&answer==0)++stats.weaponSightBlocked;
    HistoryWeapon(VisibleQuery,carried?"exposed shoulder":hidden?"blocked line of sight":"native",observer,kind,answer);
}

void __fastcall WeaponAllowedHook(void* function,void*,void* arguments){
    originalWeaponAllowed(function,arguments);
    if(!NativeInteractions::Enabled()||!currentPlayer||gameThread!=GetCurrentThreadId()||
       (!settings.history&&!receipt[0].reference&&!receipt[1].reference&&holsters[0].empty()&&holsters[1].empty())||
       !VRBridge::Requested()||!VRBridge::Ready()||
       NativeCamera::InputContext()!=VRIPC::kInputGame)return;
    const auto result=ScriptCell(reinterpret_cast<std::uintptr_t>(arguments),0x10,0);
    int allowed=0;
    if(!Read(result,allowed)||(allowed!=0&&allowed!=1))return;
    std::uint32_t held[2]{};
    // IsWeaponAllowed also runs outside the scoped Player::Update. Empty
    // hands return true in the original. Apply that same answer for a
    // verified concealed draw only while nobody can see either pistol.
    const bool suppressed=!allowed&&HandReferences(currentPlayer,held)&&TrackedPistolsNotFiring(held)&&
        NoWeaponWitness(currentPlayer);
    bool shoulderDenied=false;
    if(allowed||suppressed){
        const auto weapons=ExposedShoulders(currentPlayer);
        const auto* sight=(weapons[0].kind||weapons[1].kind)?CurrentVision():nullptr;
        const auto seen=ShoulderSight(currentPlayer,weapons,sight);
        for(unsigned side=0;side<2&&!shoulderDenied;++side)
            shoulderDenied=(seen&(1u<<side))&&!OutfitPermitsShoulder(currentPlayer,weapons[side].item.object);
    }
    const int answer=!shoulderDenied&&(allowed||suppressed);
    if(answer!=allowed&&!WriteValue(result,answer))return;
    HistoryWeapon(AllowedQuery,shoulderDenied?"exposed shoulder":suppressed?"no weapon witness":"native",0,allowed,answer);
}

bool AssaultSourcePoints(std::uintptr_t player,std::array<Vec3,3>& points){
    NativeBody::EyeAnchor attacker;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!NativeBody::ReadEyeAnchor(image,player,read,attacker,settings.unitsPerMetre))return false;
    const auto chest=Subtract(attacker.eyeWorld,{0,.23f*settings.unitsPerMetre,0});
    const auto shoulder=Scale(attacker.root.basis.right,.22f*settings.unitsPerMetre);
    points={attacker.eyeWorld,Add(chest,shoulder),Subtract(chest,shoulder)};
    return true;
}
bool WitnessSeesAttacker(std::uintptr_t player,const VisionFrame& vision,const NativeAssaultWitness::Seer& observer,
                         std::uintptr_t actor,const std::array<Vec3,3>& sources){
    return std::any_of(sources.begin(),sources.end(),[&](Vec3 point){
        return WitnessLooksAt(player,vision,observer,actor,point);
    });
}
NativeAssaultWitness::Seen WitnessesOnRelease(std::uintptr_t player,Vec3 launch){
    NativeAssaultWitness::Seen seen;
    VisionFrame vision;
    std::array<Vec3,3> sources;
    if(!ReadVision(vision)||!AssaultSourcePoints(player,sources))return seen;
    const auto playerRef=Reference(player);
    seen.scene=vision.scene;
    for(const auto& observer:vision.seers){
        if(!observer.reference||observer.reference==playerRef||seen.Has(observer.reference))continue;
        const auto actor=Resolve(observer.reference);
        if(ActorStrikeTarget(actor)&&WitnessLooksAt(player,vision,observer,actor,launch)&&
           WitnessSeesAttacker(player,vision,observer,actor,sources))
            seen.observers[seen.count++]=observer.reference;
    }
    return seen;
}
NativeAssaultWitness::Seen AssaultWitnesses(std::uintptr_t player,std::uint32_t playerRef,std::uint32_t victimRef,
                                             Vec3 point,const NativeAssaultWitness::Seen* release){
    using namespace NativeAssaultWitness;
    Seen seen;
    VisionFrame vision;
    if(!findWitnessMessage||!sendWitnessMessage||!ReadVision(vision)||
       (release&&release->scene&&release->scene!=vision.scene))return seen;
    seen.scene=vision.scene;
    std::array<Vec3,3> sources;
    const bool haveSource=AssaultSourcePoints(player,sources);
    for(const auto& observer:vision.seers){
        if(!observer.reference||observer.reference==playerRef||observer.reference==victimRef||seen.Has(observer.reference))continue;
        const auto actor=Resolve(observer.reference);
        if(!ActorStrikeTarget(actor)||!WitnessLooksAt(player,vision,observer,actor,point))continue;
        // The native visibility table is updated over several simulation
        // ticks. Attribute the attack only after a current sight ray or
        // an observed release by the same NPC.
        if(!(release&&release->scene==vision.scene&&release->Has(observer.reference))&&
           !(haveSource&&WitnessSeesAttacker(player,vision,observer,actor,sources)))continue;
        seen.observers[seen.count++]=observer.reference;
    }
    return seen;
}
std::uintptr_t AssaultArbiter(std::uintptr_t db,std::uintptr_t scene){
    if(!setArbiterTarget||sceneRoot!=scene)return 0;
    constexpr std::uint32_t StaticReference=0x40000000;
    const auto arbiterTable=NativeProfile::Address(image,0x316A40);
    const auto current=Resolve(assaultArbiter);
    std::uintptr_t table=0;
    if(Read(current,table)&&table==arbiterTable)return current;

    const auto now=GetTickCount();
    if(arbiterRetry&&static_cast<LONG>(now-arbiterRetry)<0)return 0;
    arbiterRetry=now+500;
    // ZRefCollection::GetGeometry resolves static scene references as
    // byte offsets into the level's geometry pool.
    struct Geometry {
        unsigned char prefix[0x3C];
        std::uint32_t flags;
        unsigned char attachment[0x14];
        std::uintptr_t owner;
        unsigned char suffix[0x18];
    };
    static_assert(sizeof(Geometry)==0x70&&offsetof(Geometry,owner)==0x54);
    std::uintptr_t collection=0,storage=0,base=0;
    std::uint32_t bytes=0;
    if(!Read(db+4,collection)||!Read(collection+0x14,storage)||!Read(storage+4,base)||!base||
       !Read(storage+0xC,bytes)||bytes<sizeof(Geometry)||bytes>32u*1024u*1024u||base+bytes<base)return 0;
    std::array<Geometry,128> window;
    const std::size_t size=bytes/sizeof(Geometry);
    for(std::size_t first=0;first<size;first+=window.size()){
        const auto count=std::min(window.size(),size-first);
        const auto length=count*sizeof(Geometry);
        SIZE_T received=0;
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(base+first*sizeof(Geometry)),
                              window.data(),length,&received)||received!=length)continue;
        for(std::size_t i=0;i<count;++i){
            const auto& entry=window[i];
            if(entry.flags&0x04000000u)continue;
            std::uintptr_t geometry=0,actors=0;
            if(!Read(entry.owner,table)||table!=arbiterTable||
               !Read(entry.owner+8,geometry)||geometry!=base+(first+i)*sizeof(Geometry)||
               !Read(entry.owner+0x18,actors)||!actors)continue;
            const auto ref=StaticReference|static_cast<std::uint32_t>((first+i)*sizeof(Geometry));
            if(Resolve(ref)!=entry.owner)continue;
            assaultArbiter=ref;
            return entry.owner;
        }
    }
    return 0;
}

void SampleHistory(std::uintptr_t player,std::uintptr_t scene,DWORD now){
    if(!settings.history||!scene)return;
    const bool changed=history.owner!=player||history.root!=scene;
    if(changed){
        const auto sequence=history.sequence,number=history.scene+1;
        history={};history.owner=player;history.root=scene;history.scene=number;
        history.sequence=sequence;history.player=Reference(player);
        if(findWitnessMessage){
            using MessageId=std::uint16_t(__thiscall*)(void*,const char*,unsigned);
            for(unsigned i=0;i<history.nativeMessages.size();++i)history.nativeMessages[i]=
                reinterpret_cast<MessageId>(findWitnessMessage)(reinterpret_cast<void*>(Database()),historyMessageNames[i],0);
        }
    }
    if(!changed&&now-history.tick<125)return;
    history.tick=now;
    const auto previousSuspect=history.suspect,previousReporter=history.reporter;
    char previousOutfit[64];std::memcpy(previousOutfit,history.outfit,sizeof(history.outfit));
    HistoryLabel(player+0x58,history.outfit);
    std::uint32_t hudRef=0;
    std::uintptr_t hud=0,table=0;
    float tension=0.f;
    if(Read(player+0xBE6,hudRef)&&(hud=Resolve(hudRef))&&Read(hud,table)&&table==NativeProfile::Address(image,0x328AB8)&&
       Read(hud+0xCB8,tension)&&std::isfinite(tension)&&tension>=-.02f&&tension<=1.02f)
        history.alarm=static_cast<int>(std::lround(std::clamp(tension,0.f,1.f)*100.f));
    else history.alarm=-1;
    if(assaultArbiter){
        const auto arbiter=Resolve(assaultArbiter);
        if(Read(arbiter,table)&&table==NativeProfile::Address(image,0x316A40)){
            Read(arbiter+0x24,history.suspect);Read(arbiter+0x30,history.reporter);
        }
    }
    // Keep quiet periods small while retaining threshold crossings and the
    // build-up to a warning on the same clock as hand and witness events.
    const int before=history.loggedAlarm;
    const bool alarmChanged=std::abs(history.alarm-before)>=4||
        ((before<3)!=(history.alarm<3))||((before<99)!=(history.alarm<99));
    if(changed||alarmChanged||previousSuspect!=history.suspect||previousReporter!=history.reporter||
       std::strcmp(previousOutfit,history.outfit)||now-history.logged>=4000){
        RecordHistory(changed?"scene":"state",changed?"mission entered":alarmChanged?"alarm changed":"snapshot",
                      -1,{},history.suspect,history.reporter,before,history.alarm);
        history.logged=now;history.loggedAlarm=history.alarm;
    }
}

using HistorySend=void(__thiscall*)(void*,void*,std::uint16_t,void*);
HistorySend originalHistorySend=nullptr;
using HistoryDispatch=void(__thiscall*)(void*,std::uint16_t,void*,void*);
HistoryDispatch originalHistoryDispatch=nullptr;
bool NpcHasFirearm(std::uintptr_t actor);
bool ArmedSecurityWitness(std::uintptr_t actor){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    return Class(actor,0x2007D0,read)&&NpcHasFirearm(actor);
}
void ObserveHistoryMessage(void* sender,void* receiver,std::uint16_t message,void* payload){
    if(history.player&&gameThread==GetCurrentThreadId()&&currentPlayer==history.owner&&message){
        const auto matches=std::find(history.nativeMessages.begin(),history.nativeMessages.end(),message);
        if(matches!=history.nativeMessages.end()){
            const auto from=reinterpret_cast<std::uintptr_t>(sender),to=reinterpret_cast<std::uintptr_t>(receiver);
            const auto data=reinterpret_cast<std::uintptr_t>(payload);
            const unsigned kind=static_cast<unsigned>(matches-history.nativeMessages.begin());
            const auto fromRef=Reference(from),toRef=Reference(to);
            const bool recent=history.victim&&Fresh(GetTickCount(),history.victimTick,10000);
            std::uint32_t subject=0,actor=fromRef;
            int code=message;
            if(kind==0){
                NativeAssaultWitness::HelpRequest help;
                if(Read(data,help)){subject=help.threat;actor=help.reporter;code=static_cast<int>(help.kind);}
            }else if(kind==1){
                NativeAssaultWitness::TargetNotice notice;
                if(Read(data,notice))subject=notice.threat;
            }else if(kind==2){
                NativeThrownHit::Damage damage;
                if(Read(data,damage)){actor=damage.attacker;code=static_cast<int>(damage.type);}
                subject=toRef;
            }
            if(subject==history.player||from==currentPlayer||to==currentPlayer||
               (kind==2&&actor==history.player)||
               (recent&&(actor==history.victim||fromRef==history.victim||toRef==history.victim))||
               (kind>=3&&(history.suspect==history.player||(history.alarm>0&&kind==3)))){
                const auto read=[](auto at,auto& value){return Read(at,value);};
                const char* recipient=ArmedSecurityWitness(to)?"guard":Class(to,0x2003E9,read)?"unarmed":"other";
                RecordHistory(historyMessageEvents[kind],recipient,-1,{actor,0},subject,toRef,code);
            }
        }
    }
}
void __fastcall HistorySendHook(void* sender,void*,void* receiver,std::uint16_t message,void* payload){
    ObserveHistoryMessage(sender,receiver,message,payload);
    originalHistorySend(sender,receiver,message,payload);
}
void __fastcall HistoryDispatchHook(void* receiver,void*,std::uint16_t message,void* payload,void* sender){
    ObserveHistoryMessage(sender,receiver,message,payload);
    originalHistoryDispatch(receiver,message,payload,sender);
}

void ReportWitnesses(std::uintptr_t player,std::uintptr_t victim,std::uint32_t playerRef,std::uint32_t victimRef,
                     Vec3 point,const NativeAssaultWitness::Seen& seen){
    using namespace NativeAssaultWitness;
    if(!seen.count)return;
    const auto db=Database();
    std::uintptr_t scene=0;
    std::uint32_t dress=0;
    char label[64]{};
    if(!db||!Read(db+0xAD8,scene)||scene!=seen.scene||
       !Read(player+0x58,dress)||!Read(dress,label)||!std::memchr(label,0,sizeof(label)))return;
    using MessageId=std::uint16_t(__thiscall*)(void*,const char*,unsigned);
    using Send=void(__thiscall*)(void*,void*,std::uint16_t,void*);
    const auto messageId=reinterpret_cast<MessageId>(findWitnessMessage);
    const auto help=messageId(reinterpret_cast<void*>(db),"HelpRequest",0);
    const auto report=messageId(reinterpret_cast<void*>(db),"ReportNewTarget",0);
    if(!help)return;
    std::uint32_t eyewitness=0;
    bool armedEyewitness=false;
    for(unsigned i=0;i<seen.count;++i){
        const auto reference=seen.observers[i];
        const auto actor=Resolve(reference);
        if(!ActorStrikeTarget(actor))continue;
        if(!eyewitness)eyewitness=reference;
        if(ArmedSecurityWitness(actor)){
            eyewitness=reference;
            armedEyewitness=true;
            break;
        }
    }
    const auto arbiter=eyewitness?AssaultArbiter(db,seen.scene):0;
    if(arbiter){
        const ArbiterTarget target{eyewitness,playerRef,dress};
        using Assign=void(__thiscall*)(void*,const ArbiterTarget*);
        reinterpret_cast<Assign>(setArbiterTarget)(reinterpret_cast<void*>(arbiter),&target);
        if(settings.history){
            history.suspect=playerRef;history.reporter=eyewitness;
            RecordHistory("assault.suspect",armedEyewitness?"guard arbiter":"unarmed eyewitness",-1,{},playerRef,eyewitness);
        }
    }
    CameraPose attacker;
    if(NativeBody::WorldRoot(player,[](auto at,auto& value){return Read(at,value);},attacker))point=attacker.position;
    const auto send=reinterpret_cast<Send>(sendWitnessMessage);
    for(unsigned i=0;i<seen.count;++i){
        if(Resolve(playerRef)!=player||Resolve(victimRef)!=victim)return;
        const auto reference=seen.observers[i];
        const auto actor=Resolve(reference);
        if(!ActorStrikeTarget(actor))continue;
        const bool armed=ArmedSecurityWitness(actor);
        RecordHistory("assault.witness",armed?"guard":"unarmed",-1,{},victimRef,reference);
        auto* observer=reinterpret_cast<void*>(actor);
        if(arbiter&&report){
            // The arbiter's two-word notice establishes the attacker before
            // this eyewitness evaluates the threat position in the help request.
            TargetNotice target{playerRef,dress};
            send(reinterpret_cast<void*>(arbiter),observer,report,&target);
            if(Resolve(playerRef)!=player||Resolve(victimRef)!=victim)return;
            if(Resolve(reference)!=actor||!ActorStrikeTarget(actor))continue;
        }
        HelpRequest request{point,HelpRequest::UnderAttack,playerRef,dress,victimRef};
        // Arbiter-sourced help gives an unarmed eyewitness the attributed
        // threat. Victim-sourced help also serves ordinary body discovery.
        const auto sender=!armed&&arbiter?arbiter:victim;
        send(reinterpret_cast<void*>(sender),observer,help,&request);
        ++stats.witnessReports;
    }
}
// Native ZCloseCombat's selected hit quiets or pitches the exact NPC sample.
std::uintptr_t sharpNpcSound=0,sharpDamage=0,sharpActionTable=0,sharpSwingSound=0,npcPainName=0;
BladeBlood FindBladeBlood() {
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const BladeBlood native{
        image+(steam?0x4BB80:0x4BB70),image+(steam?0x2127E0:0x2124B0),image+(steam?0x10D3A0:0x10D390)
    };
    constexpr unsigned char retailDraw[]={0xA1,0xDC,0x3D,0x79,0,0x83,0xEC,0x30,0x56,0x8B,0xF1,0x8A,0x48,0x66,0x84,0xC9,0x57};
    constexpr unsigned char steamDraw[]={0xA1,0x7C,0x45,0x79,0,0x83,0xEC,0x30,0x56,0x8B,0xF1,0x8A,0x48,0x66,0x84,0xC9,0x57};
    constexpr unsigned char lookup[]={0x8B,0x44,0x24,4,0x8B,0x54,0x24,8,0x6A,4,0x50,0x52};
    constexpr unsigned char amount[]={0x85,0xC9,0x75,9,0xD9,5,0x18,0xE4,0x70,0,0xC2,4,0,0x8B,0x49,0x54};
    return SameBytes(native.draw,steam?steamDraw:retailDraw)&&SameBytes(native.lookup,lookup)&&SameBytes(native.amount,amount)?native:BladeBlood{};
}
bool StockBladeBlood(std::uintptr_t victim,Vec3 point,Vec3 direction) {
    using namespace NativeReticleTraceMath;
    using Trace=bool(__thiscall*)(void*,Collision*,int,int,int,bool,bool);
    using Lookup=void(__thiscall*)(void*,const char*,std::uint32_t*);
    using Amount=float(__thiscall*)(void*,float);
    using Draw=void(__thiscall*)(void*,const Collision*,unsigned,float,bool);
    const float units=settings.unitsPerMetre;
    const auto db=Database();
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uintptr_t engine=0,world=0,table=0,trace=0,lookup=0,amount=0;
    unsigned char blood=0;
    if(!bladeBlood.draw||!db||!Class(victim,0x2003E9,read)||
       !Read(NativeProfile::Address(image,0x393DDC),engine)||!engine||!Read(engine+0x66,blood)||!blood||
       !Read(db+0xAD8,world)||!world||!Read(world,table)||!Read(table+0x1F4,trace)||
       trace!=NativeProfile::Address(image,0x55940))return false;
    const auto cast=reinterpret_cast<Trace>(trace);
    // The original type-9 handler has already attempted this directional
    // geometry trace. Leave its splatter and actor-linked spray alone.
    Collision original;
    if(!Segment(point,direction,350.f,original)||cast(reinterpret_cast<void*>(world),&original,0,1,-1,true,false))return false;
    const Vec3 down{.24f*direction.x,-1.f,.24f*direction.z};
    Collision floor;
    Vec3 surface;
    float distance=0.f;
    if(!Segment(Add(point,{0,.04f*units,0}),down,1.85f*units,floor)||
       !cast(reinterpret_cast<void*>(world),&floor,0,1,-1,true,false)||!Surface(true,floor,units,surface,distance))return false;
    const auto& triangle=floor.triangle;
    const Vec3 a{triangle[0],triangle[1],triangle[2]},b{triangle[3],triangle[4],triangle[5]},c{triangle[6],triangle[7],triangle[8]};
    const auto normal=Cross(Subtract(b,a),Subtract(c,a));
    const auto area=Dot(normal,normal);
    if(!std::isfinite(area)||area<.0001f||normal.y*normal.y<.25f*area)return false;
    // The scene DB owns `rBloodSplatters` and its four mesh variants. The
    // NPC blood budget is the same callback used by native hits and shots.
    const auto registry=db+0x2C59;
    if(!Read(registry,table)||!Read(table+0x88,lookup)||lookup!=bladeBlood.lookup||
       !Read(NativeProfile::Address(image,0x394C04),amount)||(amount&&amount!=bladeBlood.amount))return false;
    std::uint32_t reference=0;
    reinterpret_cast<Lookup>(lookup)(reinterpret_cast<void*>(registry),"rBloodSplatters",&reference);
    const auto effect=Resolve(reference);
    if(!Class(effect,0x2000F1,read))return false;
    const auto firstVariant=GetTickCount()&3;
    std::uintptr_t mesh=0;
    unsigned variant=0;
    for(unsigned i=0;i<4&&!mesh;++i){
        variant=(firstVariant+i)&3;
        if(!Read(effect+0x4F9+4*variant,mesh))return false;
    }
    std::uint32_t before=0,after=0;
    if(!mesh||!Read(effect+0x38,before)||
       (amount&&!(reinterpret_cast<Amount>(amount)(reinterpret_cast<void*>(victim),30.f)>0.f)))return false;
    reinterpret_cast<Draw>(bladeBlood.draw)(reinterpret_cast<void*>(effect),&floor,variant,48.f,false);
    return Read(effect+0x38,after)&&before!=after;
}
bool StockWeaponHit(std::uintptr_t player,std::uintptr_t victim,Receipt weapon,Vec3 point,Vec3 direction,
                    bool coldWeapon=false,bool nativeRight=false){
    const auto expectedTool=coldWeapon?ToolKind::ColdWeapon:ToolKind::Blade;
    if(!sharpDamage||!sharpActionTable||!weapon.object||Resolve(weapon.reference)!=weapon.object||
       !Finite(point)||!Finite(direction))return false;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    // The stock action asks for the template through its forwarding slot.
    // HeldItemType has already verified the method reached by this thunk.
    std::uintptr_t table=0,templateForwarder=0;
    const auto forwarder=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x75B60:0x75B50);
    constexpr unsigned char forwardTemplate[]={0x8B,1,0xFF,0xA0,0xF8,1,0,0};
    if(!Read(weapon.object,table)||!Read(table+0x268,templateForwarder)||templateForwarder!=forwarder||
       !SameBytes(forwarder,forwardTemplate)||PhysicalTool(HeldItemType(weapon.object))!=expectedTool||
       !Class(victim,0x2003E9,read))return false;
    // This stock hit callback only reads these fields from its 0x5F-byte
    // action. It performs the original victim-space conversion and message.
    std::array<unsigned char,0x5F> action{};
    const auto put=[&](unsigned offset,const auto& value){std::memcpy(action.data()+offset,&value,sizeof(value));};
    auto hitTable=sharpActionTable;
    auto hitCallback=sharpDamage;
    std::uintptr_t impactSound=0;
    if(coldWeapon){
        struct StockTool {const char* name;std::uintptr_t table,hit,sound;};
        constexpr StockTool stock[]={
            {"CC_CueStick_01",0x324AF0,0x1403A0,0x140510},
            {"CC_FirePoker_01",0x324A00,0x13EC70,0x1400C0},
            {"CC_Shovel_01",0x324B68,0x1405A0,0x140680}
        };
        const auto tool=std::find_if(std::begin(stock),std::end(stock),[&](const StockTool& entry){
            return NativeReference::ItemTemplateIs(weapon.object,entry.name,read,Resolve);
        });
        if(tool==std::end(stock))return false;
        hitTable=NativeProfile::Address(image,tool->table);
        const auto code=sharpDamage-0x13EC70;
        std::uintptr_t hit=0,kind=0,strength=0,sound=0;
        if(!Read(hitTable+0xC,hit)||hit!=code+tool->hit||!Read(hitTable+0x28,kind)||kind!=sharpDamage-0x10||
           !Read(hitTable+0x2C,strength)||strength!=sharpDamage-0x2A0||
           !Read(hitTable+0x58,sound)||sound!=code+tool->sound)return false;
        impactSound=sound;
        // Cue and shovel may remove their model through the original
        // right-hand slot on a lethal hit. Left-hand swings use the same
        // stock damage and sound without touching the other hand.
        if(nativeRight)hitCallback=hit;
    }else if(NativeReference::ItemTemplateIs(weapon.object,"CC_MeatHook_01",read,Resolve)){
        const auto hookTable=NativeProfile::Address(image,0x324BE0);
        const auto hookStrength=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x1406F0:0x1406E0);
        std::uintptr_t callback=0,kind=0,strength=0;
        if(Read(hookTable+0xC,callback)&&callback==sharpDamage&&Read(hookTable+0x28,kind)&&kind==sharpDamage-0x10&&
           Read(hookTable+0x2C,strength)&&strength==hookStrength)hitTable=hookTable;
    }
    put(0,hitTable);put(8,player);put(0xC,victim);put(0x10,.5f);
    action[0x30]=1;
    put(0x33,Subtract(point,Scale(direction,3.f)));put(0x3F,Add(point,Scale(direction,3.f)));put(0x4B,weapon.object);
    using Hit=void(__thiscall*)(void*);
    if(impactSound){
        using Sound=void(__thiscall*)(void*,void*);
        reinterpret_cast<Sound>(impactSound)(action.data(),reinterpret_cast<void*>(victim));
    }else if(sharpSwingSound)reinterpret_cast<Hit>(sharpSwingSound)(action.data());
    reinterpret_cast<Hit>(hitCallback)(action.data());
    return true;
}
bool ImpactSound(std::uintptr_t victim,Vec3 point,HitKind kind,std::uintptr_t item){
    std::uintptr_t table=0,sound=0;
    CameraPose pose;
    if(kind==HitKind::ColdWeapon){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        const auto type=[&](const char* name){return NativeReference::ItemTemplateIs(item,name,read,Resolve);};
        const char* sample=type("CC_CueStick_01")?"W_Cuestick_Hit_01":
            type("CC_Shovel_01")?"W_Shovel_Hit_01":"W_Firepoker_Hit_01";
        if(dropAudio.play&&WorldPose(victim,pose)&&PlayWorldCue(victim,pose,point,sample,nullptr,WorldCue::SampleDefault))return true;
    }
    if(kind==HitKind::Blade||kind==HitKind::ThrownBlade){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        const auto type=[&](const char* name){return NativeReference::ItemTemplateIs(item,name,read,Resolve);};
        const char* sample=type("CC_Sword_Chinese_01")?"W_SwordChinese_Cut_01":
            type("CC_MeatHook_01")?"W_MeatHook_Hit_01":"W_KitchenKnife_Cut_01";
        if(dropAudio.play&&WorldPose(victim,pose)&&PlayWorldCue(victim,pose,point,sample,nullptr,WorldCue::SampleDefault))return true;
        if(!sharpNpcSound)return false;
        const char* group=type("CC_MeatHook_01")?"*MeatHook_Hit*":
            type("CC_Knife_MeatCleaver_01")?"*MeatCleaver_Hit*":
            type("CC_Sword_Chinese_01")?"*SwordChinese_Cut*":"*Knife_Cut*";
        using NpcSound=void(__thiscall*)(void*,void*,const char*,float,float);
        reinterpret_cast<NpcSound>(sharpNpcSound)(nullptr,reinterpret_cast<void*>(victim),group,200.f,100.f);
        return true;
    }
    using Play=std::uint32_t(__thiscall*)(void*,const char*);
    if(playNpcImpact&&Read(victim,table)&&Read(table+0x584,sound)&&sound==playNpcImpact&&
       reinterpret_cast<Play>(sound)(reinterpret_cast<void*>(victim),kind==HitKind::Fist?"*Punch*":"*Punch_Rifle*"))return true;
    return dropAudio.play&&WorldPose(victim,pose)&&PlayWorldCue(victim,pose,point,"Punch_Body_01","Impact_Flesh_01",WorldCue::SampleDefault);
}
bool PlayNpcReaction(std::uintptr_t victim,const char* name,PendingKnockout* knockout=nullptr);
using NpcLook=void(__thiscall*)(void*,std::uint32_t);
NpcLook originalKnockoutLook=nullptr;
constexpr unsigned char knockoutLookSignature[]={0xF6,0x81,0x3D,0x01,0,0,0x01,0x8B,0x44,0x24,0x04,
                                                0x89,0x81,0x0F,0x05,0,0,0x74,0x0C};
NpcLook NpcLookAt(std::uintptr_t victim);
void ClearKnockoutAttention(std::uintptr_t actor){
    std::uint32_t look=0,aimAt=0;
    unsigned char aiming=0;
    if(Read(actor+0x50F,look)&&look)
        if(const auto method=NpcLookAt(actor))method(reinterpret_cast<void*>(actor),0);
    if(!Read(actor+0x2CB,aiming)||!Read(actor+0x304,aimAt)||(!aiming&&!aimAt))return;
    const auto shift=NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x10u:0u;
    const auto stop=image+0x6FB60+shift,clear=image+0x6FAE0+shift;
    const auto getter=image+0x848A0+shift;
    constexpr unsigned char getterCode[]={0x81,0xC1,0xCB,0x02,0,0,0xE9,0x45,0xB2,0xFE,0xFF};
    constexpr unsigned char stopCode[]={0x8A,0x54,0x24,4,0x8A,1,0x88,0x11,0xC2,4,0};
    constexpr unsigned char clearCode[]={0x8B,0x44,0x24,4,0x89,0x41,0x39,0xC2,4,0};
    std::uintptr_t table=0,method=0;
    if(!Read(actor,table)||!Read(table+0x3E4,method)||method!=getter||
       !SameBytes(getter,getterCode)||!SameBytes(stop,stopCode)||!SameBytes(clear,clearCode))return;
    auto* controller=reinterpret_cast<void*>(actor+0x2CB);
    using Active=bool(__thiscall*)(void*,bool);
    reinterpret_cast<Active>(stop)(controller,false);
    reinterpret_cast<NpcLook>(clear)(controller,0);
}
void StopKnockoutFire(Receipt victim){
    std::uint32_t held[2]{};
    if(!HandReferences(victim.object,held))return;
    const auto stop=NativeProfile::Address(image,0x77070);
    for(unsigned hand=0;hand<2;++hand){
        if(!held[hand]||(hand&&held[hand]==held[0]))continue;
        const auto item=Resolve(held[hand]);
        std::uintptr_t table=0,method=0;
        std::int32_t queued=0;
        std::array<std::uint32_t,4> sounds{};
        if(FirearmType(item)&&PlayerOwns(victim.object,held[hand],item)&&
           Read(item+0x8B,queued)&&Read(item+0xAC,sounds)&&(queued>0||sounds[0]||sounds[1]||sounds[3])&&
           Read(item,table)&&Read(table+0x2C4,method)&&method==stop){
            // Native Stop clears the burst and its looped audio. B4 is the
            // end-of-fire sound already playing after that stop.
            reinterpret_cast<VoidFn>(stop)(reinterpret_cast<void*>(item));
            if(Resolve(victim.reference)!=victim.object)return;
        }
    }
}
void NotifyNativeStun(std::uintptr_t victim){
    using Reaction=void(__fastcall*)(void*,const char*);
    reinterpret_cast<Reaction>(NativeProfile::Address(image,0x13E970))(
        reinterpret_cast<void*>(victim),reinterpret_cast<const char*>(NativeProfile::Address(image,0x3691E0)));
}
using Animate=std::uintptr_t(__thiscall*)(void*,std::uintptr_t,unsigned,unsigned,unsigned,unsigned);
Animate originalKnockoutAnimate=nullptr;
VoidFn originalKnockoutAction=nullptr;
std::uintptr_t optionalKnockoutOverlayReturn=0;
struct KnockoutPoseOwner {
    std::uintptr_t recoil=0;
    bool ragdoll=false;
};
KnockoutPoseOwner OwnsKnockoutPose(std::uintptr_t actor){
    if(!actor||GetCurrentThreadId()!=gameThread||!NativeInteractions::Enabled())return {};
    const auto body=std::find_if(downedTargets.begin(),downedTargets.end(),[&](const auto& entry){
        return entry.ownsRagdoll&&entry.actor.object==actor;
    });
    unsigned char state=0,actions=0;
    std::uintptr_t scene=0;
    if(body!=downedTargets.end()&&Read(Database()+0xAD8,scene)&&scene==body->scene&&
       Resolve(body->actor.reference)==actor&&Read(actor+0x75E,state)&&(state&8)&&
       Read(actor+0x75D,actions)&&!(actions&0x20))return {0,true};
    const auto reaction=std::find_if(knockouts.begin(),knockouts.end(),[&](const auto& pending){
        return pending.activeBluntClip&&pending.victim.object==actor&&Resolve(pending.victim.reference)==actor;
    });
    if(reaction!=knockouts.end()&&Read(actor+0x75E,state)&&!(state&8))return {reaction->activeBluntClip,false};
    return {};
}
void __fastcall KnockoutLookAt(void* object,void*,std::uint32_t target){
    if(target){
        const auto owner=OwnsKnockoutPose(reinterpret_cast<std::uintptr_t>(object));
        if(owner.ragdoll||owner.recoil)return;
    }
    originalKnockoutLook(object,target);
}
void __fastcall KnockoutAction(void* object,void*){
    // This native handler can schedule a fresh damage response while the
    // guard is reeling. Its action immediately installs timers on the track
    // returned by the animator. Skip scheduling instead of returning a null
    // track from inside the callback.
    const auto owner=OwnsKnockoutPose(reinterpret_cast<std::uintptr_t>(object));
    if(!owner.ragdoll&&!owner.recoil)originalKnockoutAction(object);
}
std::uintptr_t __fastcall KnockoutAnimate(void* object,void*,std::uintptr_t clip,unsigned flags,
                                         unsigned group,unsigned duration,unsigned speed){
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    // Only this verified wrapper discards the overlay's return value. Other
    // callers can attach timers to the returned track without a null check.
    if(clip&&reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==optionalKnockoutOverlayReturn){
        const auto owner=OwnsKnockoutPose(actor);
        if(owner.ragdoll){
            ClearKnockoutAttention(actor);
            return 0;
        }
        if(owner.recoil&&owner.recoil!=clip){
            char name[3]{};
            // Both clips animate the victim's arms and torso. AI stance and
            // movement layers can pull the hands off the face, even when the
            // correct base clip is still listed. Facial tracks remain live.
            if(Read(clip+0x4C,name)&&std::memcmp(name,"FA_",3))return 0;
        }
    }
    return originalKnockoutAnimate(object,clip,flags,group,duration,speed);
}
void InstallKnockoutAnimation(bool steam){
    auto* look=reinterpret_cast<void*>(image+(steam?0x6A800:0x6A7F0));
    if(SameBytes(reinterpret_cast<std::uintptr_t>(look),knockoutLookSignature)&&
       MH_CreateHook(look,reinterpret_cast<void*>(&KnockoutLookAt),reinterpret_cast<void**>(&originalKnockoutLook))==MH_OK&&
       MH_EnableHook(look)!=MH_OK){MH_RemoveHook(look);originalKnockoutLook=nullptr;}

    const auto action=image+(steam?0x11B770:0x11B760);
    constexpr unsigned char retailAction[]={0x6A,0xFF,0x68,0x5B,0x4C,0x70,0,0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25};
    constexpr unsigned char steamAction[]={0x6A,0xFF,0x68,0x2B,0x51,0x70,0,0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25};
    auto* actionTarget=reinterpret_cast<void*>(action);
    if(SameBytes(action,steam?steamAction:retailAction)&&
       MH_CreateHook(actionTarget,reinterpret_cast<void*>(&KnockoutAction),reinterpret_cast<void**>(&originalKnockoutAction))==MH_OK&&
       MH_EnableHook(actionTarget)!=MH_OK){MH_RemoveHook(actionTarget);originalKnockoutAction=nullptr;}

    const auto play=image+(steam?0x7E760:0x7E750);
    const auto overlayCall=image+(steam?0x7E8B9:0x7E8A9);
    constexpr unsigned char optionalOverlay[]={0xFF,0x92,0x40,1,0,0,0x8B,0xC7,0x8B,0x4C,0x24,0x20};
    constexpr unsigned char retailPrefix[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0xDB,0x0B,0x70,0,0x50,0x64,0x89,0x25};
    constexpr unsigned char steamPrefix[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0xAB,0x10,0x70,0,0x50,0x64,0x89,0x25};
    auto* target=reinterpret_cast<void*>(play);
    if(!SameBytes(play,steam?steamPrefix:retailPrefix)||!SameBytes(overlayCall,optionalOverlay)||
       MH_CreateHook(target,reinterpret_cast<void*>(&KnockoutAnimate),reinterpret_cast<void**>(&originalKnockoutAnimate))!=MH_OK)
        return;
    optionalKnockoutOverlayReturn=overlayCall+6;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalKnockoutAnimate=nullptr;}
}
bool SuspendKnockoutActor(std::uintptr_t victim){
    std::uintptr_t table=0,transition=0;
    if(!Read(victim,table)||!Read(table+0x54C,transition)||
       transition!=NativeProfile::Address(image,0x65E70))return false;
    using Suspend=void(__thiscall*)(void*,bool);
    reinterpret_cast<Suspend>(transition)(reinterpret_cast<void*>(victim),false);
    return true;
}
using ProjectileHit=void(__thiscall*)(void*,void*);
ProjectileHit originalKnockoutProjectileHit=nullptr;
void __fastcall KnockoutProjectileHit(void* object,void*,void* payload){
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    unsigned char state=0;
    Receipt victim{};
    using Activity=std::uint32_t(__thiscall*)(void*);
    using SetActivity=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    constexpr auto getActivity=0x65E70u,setActivity=0x65E50u;
    if(gameThread==GetCurrentThreadId()&&currentPlayer&&Read(actor+0x75E,state)&&(state&8)){
        std::uintptr_t scene=0,table=0,get=0,set=0;
        const auto ref=Reference(actor);
        if(ref&&Resolve(ref)==actor&&Read(Database()+0xAD8,scene)&&scene&&RecordedBody({ref,actor},scene)&&
           Read(actor,table)&&Read(table+0x498,get)&&get==image+getActivity&&
           Read(table+0x494,set)&&set==image+setActivity&&reinterpret_cast<Activity>(get)(object)==0&&
           WriteValue(actor+0x75E,static_cast<unsigned char>(state&~8))){
            // A VR knockout suspends the actor. Temporarily admit the hit to
            // stock damage so it can perform a lethal transition and notify scripts.
            reinterpret_cast<SetActivity>(set)(object,1);
            victim={ref,actor};
        }
    }
    originalKnockoutProjectileHit(object,payload);
    if(victim.reference&&Resolve(victim.reference)==actor&&
       reinterpret_cast<Activity>(image+getActivity)(object)!=0){
        // A nonlethal hit leaves the actor unconscious. Preserve the other
        // flag bits and any damage applied by the engine.
        reinterpret_cast<SetActivity>(image+setActivity)(object,0);
        if(Read(actor+0x75E,state))WriteValue(actor+0x75E,static_cast<unsigned char>(state|8));
    }
}
void InstallKnockoutProjectileHit(){
    const auto hit=image+0x11A330;
    constexpr unsigned char hitSignature[]={0x81,0xEC,0x90,0,0,0,0x53,0x55,0x8B,0xAC,0x24,0x9C,0,0,0,0x8B,0x45,0x0C};
    constexpr unsigned char getSignature[]={0x8B,0x81,0x27,5,0,0,0xC3};
    constexpr unsigned char setSignature[]={0x8B,0x54,0x24,4,0x8B,0x81,0x27,5,0,0,0x89,0x91,0x27,5,0,0,0xC2,4,0};
    if(!SameBytes(hit,hitSignature)||!SameBytes(image+0x65E70,getSignature)||!SameBytes(image+0x65E50,setSignature))return;
    auto* target=reinterpret_cast<void*>(hit);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&KnockoutProjectileHit),
                      reinterpret_cast<void**>(&originalKnockoutProjectileHit))==MH_OK&&MH_EnableHook(target)!=MH_OK){
        MH_RemoveHook(target);originalKnockoutProjectileHit=nullptr;
    }
}
void StopKnockoutLocomotion(Receipt victim){
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto stop=image+(steam?0x6ADE0u:0x6ADD0u);
    constexpr unsigned char retailPrefix[]={0xA1,0xDC,0x3D,0x79,0,0x56,0x8B,0xF1,0x8B,0x88,0xAA,0x18,0,0,0x85,0xC9};
    constexpr unsigned char steamPrefix[]={0xA1,0x7C,0x45,0x79,0,0x56,0x8B,0xF1,0x8B,0x88,0xAA,0x18,0,0,0x85,0xC9};
    std::uintptr_t table=0,activityGetter=0;
    if(!victim.reference||Resolve(victim.reference)!=victim.object||
       !Read(victim.object,table)||!Read(table+0x498,activityGetter)||
       activityGetter!=image+(steam?0x65E70u:0x65E60u)||
       !(steam?SameBytes(stop,steamPrefix):SameBytes(stop,retailPrefix)))return;
    // The native NPC teardown releases its active locomotion controller.
    // The unconscious flag and ragdoll remain live for physics and dragging.
    reinterpret_cast<VoidFn>(stop)(reinterpret_cast<void*>(victim.object));
}
bool PlayBluntRecoil(PendingKnockout& pending,DWORD now){
    const auto victim=pending.victim;
    const char* recoil=pending.fallbackRecoil?"Near_Death_Fall":"HitHeadFrontBig";
    if(!PlayNpcReaction(victim.object,recoil,&pending))return false;
    pending.tick=now;
    pending.checkRecoilAt=now+RecoilCheckDelay;
    pending.recoilFrame=0;
    RecordHistory("assault.animation",recoil,-1,{},victim.reference);
    return true;
}
std::uint16_t BluntRecoilFrame(const PendingKnockout& pending){
    std::uintptr_t tracks=0;
    unsigned count=0;
    const auto actor=pending.victim.object;
    if(!pending.renderedBluntClip||!Read(actor+0x1C,tracks)||!tracks||!Read(actor+0x20,count)||count>32)return 0;
    for(unsigned i=0;i<count;++i){
        const auto track=tracks+0x14*i;
        std::uintptr_t clip=0;
        std::uint8_t flags=0;
        std::uint16_t frame=0;
        if(Read(track+2,flags)&&(flags&1)&&Read(track+0x10,clip)&&clip==pending.renderedBluntClip&&Read(track,frame)&&frame)return frame;
    }
    return 0;
}
bool StartBluntKnockout(PendingKnockout& pending,DWORD now){
    const auto victim=pending.victim;
    const auto shift=NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x10u:0u;
    const auto clear=image+0x7E600+shift, cancel=image+0x6ADA0+shift;
    const auto stop=image+0x69EF0+shift, refresh=image+0x69FA0+shift;
    constexpr unsigned char clearSignature[]={0x83,0xEC,0x0C,0x56,0x8B,0xF1,0x8B,0x46,0x18};
    constexpr unsigned char cancelSignature[]={0x56,0x8B,0xF1,0xE8,0x28,0xBF,0xFF,0xFF,0x84,0xC0,0x74,0x1F};
    constexpr unsigned char stopSignature[]={0x8B,0x44,0x24,0x04,0x56,0x8B,0xF1,0x57,0x8B,0xBE,0x71,0x05};
    constexpr unsigned char refreshSignature[]={0x83,0xEC,0x30,0x56,0x8B,0xF1,0xE8,0x25,0xCD,0xFF,0xFF,0x84};
    std::uintptr_t table=0,method=0;
    if(!Read(victim.object,table)||!Read(table+0x138,method)||method!=clear||
       !Read(table+0x518,method)||method!=stop||!Read(table+0x51C,method)||method!=refresh||
       !SameBytes(clear,clearSignature)||!SameBytes(cancel,cancelSignature)||
       !SameBytes(stop,stopSignature)||!SameBytes(refresh,refreshSignature)||
       !SuspendKnockoutActor(victim.object)||Resolve(victim.reference)!=victim.object)return false;
    // Let the stock head reaction play before handing the pose to physics.
    using Stop=void(__thiscall*)(void*,unsigned);
    auto* actor=reinterpret_cast<void*>(victim.object);
    reinterpret_cast<VoidFn>(cancel)(actor);
    reinterpret_cast<Stop>(stop)(actor,1);
    reinterpret_cast<VoidFn>(refresh)(actor);
    StopKnockoutFire(victim);
    if(Resolve(victim.reference)!=victim.object)return false;
    reinterpret_cast<VoidFn>(clear)(actor);
    StopKnockoutLocomotion(victim);
    if(Resolve(victim.reference)!=victim.object)return false;
    ClearKnockoutAttention(victim.object);
    if(PlayBluntRecoil(pending,now))return true;
    if(pending.fallbackRecoil||Resolve(victim.reference)!=victim.object)return false;
    pending.fallbackRecoil=true;
    return PlayBluntRecoil(pending,now);
}
bool KeepBluntRecoil(PendingKnockout& pending,DWORD now){
    if(!pending.checkRecoilAt||static_cast<LONG>(now-pending.checkRecoilAt)<0)return true;
    pending.checkRecoilAt=now+RecoilCheckDelay;
    const auto frame=BluntRecoilFrame(pending);
    if(frame&&frame!=pending.recoilFrame){pending.recoilFrame=frame;return true;}
    if(pending.fallbackRecoil)return false;
    // A queued reaction can still lose its render track. Play the stock fall
    // before handing the pose off when the recoil is no longer visible.
    pending.fallbackRecoil=true;
    return StartBluntKnockout(pending,now);
}
bool StartKnockout(std::uintptr_t victim,std::uint32_t reference,float headHeight,
                   KnockoutReaction reaction=KnockoutReaction::Ordinary){
    auto slot=std::find_if(knockouts.begin(),knockouts.end(),[](const auto& pending){return !pending.victim.reference;});
    std::uintptr_t table=0,transition=0;
    if(slot==knockouts.end()||!Read(victim,table)||!Read(table+0x54C,transition)||
       transition!=NativeProfile::Address(image,0x65E70))return false;
    *slot={{reference,victim},GetTickCount(),headHeight,reaction};
    std::uintptr_t scene=0;
    if(Read(Database()+0xAD8,scene)&&scene){
        auto recorded=std::find_if(downedTargets.begin(),downedTargets.end(),[&](const auto& body){
            return !body.actor.reference||(body.scene==scene&&body.actor.reference==reference);
        });
        if(recorded==downedTargets.end())recorded=downedTargets.begin()+downedCursor++%downedTargets.size();
        *recorded={{reference,victim},scene};
    }
    if(reaction==KnockoutReaction::Blunt){
        if(!StartBluntKnockout(*slot,slot->tick)&&Resolve(reference)==victim){
            StopKnockoutFire(slot->victim);
            SuspendKnockoutActor(victim);
            slot->tick-=BluntRecoilTime;
        }
        return true;
    }
    if(!SuspendKnockoutActor(victim)||Resolve(reference)!=victim)return true;
    StopKnockoutFire(slot->victim);
    NotifyNativeStun(victim);
    return true;
}
void UpdateKnockouts(DWORD now){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    for(auto& pending:knockouts){
        if(!pending.victim.reference)continue;
        const auto victim=Resolve(pending.victim.reference);
        if(victim!=pending.victim.object){pending={};continue;}
        // A strike can start later in this same update than the tick passed
        // to this function. Wait for its animation even on that first frame.
        unsigned char state=0;
        const auto elapsed=static_cast<LONG>(now-pending.tick);
        const bool blunt=pending.reaction==KnockoutReaction::Blunt;
        const auto reactionTime=pending.reaction==KnockoutReaction::StunGun?1800L:(blunt?static_cast<LONG>(BluntRecoilTime):850L);
        if(elapsed<0)continue;
        if(!Read(victim+0x75E,state)){pending={};continue;}
        if(elapsed<reactionTime){
            StopKnockoutFire(pending.victim);
            if(Resolve(pending.victim.reference)!=victim){pending={};continue;}
            if(state&8){
                if(elapsed>=100)ReleaseUnconsciousLoadout(victim);
                continue;
            }
            if(!blunt)continue;
            ClearKnockoutAttention(victim);
            if(KeepBluntRecoil(pending,now))continue;
            if(Resolve(pending.victim.reference)!=victim){pending={};continue;}
        }
        NativeBody::EyeAnchor pose;
        const float units=settings.unitsPerMetre;
        const bool down=!blunt&&NativeBody::ReadEyeAnchor(image,victim,read,pose,units)&&pose.animated&&
            pose.headWorld.y<pending.headHeight-.26f*units;
        if(!Read(victim+0x75E,state)){pending={};continue;}
        const bool nativeBody=blunt&&(state&8);
        if(blunt&&!nativeBody){
            pending.activeBluntClip=0;
            NotifyNativeStun(victim);
            if(Resolve(pending.victim.reference)!=victim){pending={};continue;}
            ClearKnockoutAttention(victim);
        }
        if(Read(victim+0x75E,state)){
            const bool addBody=blunt?!nativeBody:!down||(pending.reaction==KnockoutReaction::StunGun&&!(state&8));
            bool registered=false;
            if(addBody&&registerBody&&bodyPhysics){
                // Some actor reaction graphs leave the victim standing or omit the final
                // unconscious state. Finish the transition with the game's body physics.
                using Register=void(__thiscall*)(void*,bool);
                reinterpret_cast<Register>(registerBody)(reinterpret_cast<void*>(victim),true);
                if(Resolve(pending.victim.reference)!=victim){pending={};continue;}
                registered=BodyOwner(victim)&&Read(victim+0x75E,state)&&
                    WriteValue(victim+0x75E,static_cast<unsigned char>(state|8));
            }
            if(Read(victim+0x75E,state)&&(state&8)){
                // The native reaction can set the flag before our timer even
                // while AI still has locomotion and attention for this actor.
                if(blunt||registered){
                    if(blunt)WatchBodySettle(pending.victim,now,true);
                    StopKnockoutLocomotion(pending.victim);
                    if(Resolve(pending.victim.reference)!=victim){pending={};continue;}
                    if(blunt)ClearKnockoutAttention(victim);
                    if(BodyOwner(victim)){
                        BodyHold body;
                        unsigned char active=0;
                        const bool activeBody=BodyObjects(victim,body)&&Read(body.ragdoll+0x15,active)&&active;
                        if((activeBody||WakeRagdoll(victim,true))&&!blunt)WatchBodySettle(pending.victim,now);
                    }
                    if(Resolve(pending.victim.reference)!=victim){pending={};continue;}
                }
                ReleaseUnconsciousLoadout(victim);
                ++stats.knockouts;
            }
            RecordHistory("assault.outcome",(state&8)?"unconscious":"native reaction",-1,{},pending.victim.reference,0,state);
            if(settings.bodyDragging&&CanGripBody(victim))AddCandidate(victim,true);
        }
        pending={};
    }
}
bool DownedStrikeTarget(std::uintptr_t actor){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    unsigned char state=0;
    return Class(actor,0x2003E9,read)&&Read(actor+0x75E,state)&&((state&8)||DragAvailable(actor)||ScriptedOrtmeyerCorpse(actor));
}
void NudgeStruckBody(std::uintptr_t actor,std::uint32_t reference,Vec3 point,Vec3 travel){
    if(!BodyOwner(actor))return;
    const bool carrying=bodyHolds[0].actor==actor||bodyHolds[1].actor==actor;
    BodyHold body;
    unsigned char active=0;
    if((!BodyObjects(actor,body)||!Read(body.ragdoll+0x15,active)||!active)&&
       (carrying||!WakeRagdoll(actor,false)||Resolve(reference)!=actor||!BodyObjects(actor,body)))return;
    std::uintptr_t particles=0;
    BodyParticlesFrame data;
    const float units=settings.unitsPerMetre;
    if(!BodyParticles(body,particles,data))return;
    float nearest=.34f*.34f*units*units;
    unsigned index=data.size();
    for(unsigned i=0;i<data.size();++i){
        if(carrying){
            unsigned pinned=0;
            if(!Read(body.ragdoll+0x43+4*i,pinned)||pinned)continue;
        }
        const auto& p=data[i];
        const float distance=DistanceSquared(p.current,point);
        if(p.mass>0.f&&std::isfinite(p.mass)&&Finite(p.previous)&&distance<nearest){index=i;nearest=distance;}
    }
    Vec3 direction;
    if(index==data.size()||!NativeArmMath::Unit(travel,direction))return;
    // A contact changes one native Verlet particle's momentum. The
    // engine's own constraints carry it to the rest of the body.
    const auto velocity=Add(Scale(direction,.015f*units),{0,.004f*units,0});
    WriteValue(particles+index*sizeof(PhysicsParticle)+offsetof(PhysicsParticle,previous),Subtract(data[index].previous,velocity));
}
bool RepairBladeReactionState(std::uintptr_t victim){
    std::uintptr_t table=0,setter=0;
    std::uint32_t marker=0;
    const auto stockSetter=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x65E50:0x65E40);
    const unsigned char signature[]={0x8B,0x54,0x24,4,0x8B,0x81,0x27,5,0,0,0x89,0x91,0x27,5,0,0};
    // Older builds routed the player pain cue through the NPC's spray state
    // setter. Restore the default only for that exact stale resource pointer.
    return npcPainName&&ActorStrikeTarget(victim)&&Read(victim+0x527,marker)&&marker==npcPainName&&
        Read(victim,table)&&Read(table+0x494,setter)&&setter==stockSetter&&SameBytes(setter,signature)&&
        WriteValue(victim+0x527,std::uint32_t{1});
}
void BladeVictimReaction(std::uintptr_t victim,std::uint32_t victimRef){
    if(Resolve(victimRef)!=victim||!ActorStrikeTarget(victim))return;
    std::uintptr_t table=0,voice=0;
    if(npcPainName&&playNpcImpact&&Read(victim,table)&&Read(table+0x584,voice)&&voice==playNpcImpact){
        using Voice=std::uint32_t(__thiscall*)(void*,const char*);
        if(reinterpret_cast<Voice>(voice)(reinterpret_cast<void*>(victim),reinterpret_cast<const char*>(npcPainName)))
            RecordHistory("assault.voice","native pain", -1,{},victimRef);
    }
}
void NotifyStruckActor(std::uintptr_t player,std::uintptr_t victim,std::uint32_t playerRef,std::uint32_t victimRef,Vec3 point){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!findWitnessMessage||!sendWitnessMessage)return;
    const auto db=Database();
    std::uint32_t dress=0;
    if(!db||!Read(player+0x58,dress)||!dress)return;
    CameraPose root;
    if(NativeBody::WorldRoot(player,read,root))point=root.position;
    using MessageId=std::uint16_t(__thiscall*)(void*,const char*,unsigned);
    using Send=void(__thiscall*)(void*,void*,std::uint16_t,void*);
    const auto message=reinterpret_cast<MessageId>(findWitnessMessage)(reinterpret_cast<void*>(db),"HelpRequest",0);
    if(message){
        NativeAssaultWitness::HelpRequest threat{point,NativeAssaultWitness::HelpRequest::UnderAttack,playerRef,dress,victimRef};
        reinterpret_cast<Send>(sendWitnessMessage)(reinterpret_cast<void*>(player),reinterpret_cast<void*>(victim),message,&threat);
    }
}

bool ReadNpcHealth(std::uintptr_t actor,std::uintptr_t& health,float& value){
    std::uintptr_t table=0;
    return applyNpcHealthDamage&&Read(actor+0x54,health)&&Read(health,table)&&
        table==NativeProfile::Address(image,0x32240C)&&Read(health+4,value)&&std::isfinite(value)&&value>0.f;
}
void SubtractNpcHealth(std::uintptr_t actor,float before,float strength){
    if(before<=.01f)return;
    using Damage=float(__thiscall*)(void*,float);
    reinterpret_cast<Damage>(applyNpcHealthDamage)(reinterpret_cast<void*>(actor),std::min(strength,(before-.01f)/.015f));
}
bool PlayNpcReaction(std::uintptr_t victim,const char* name,PendingKnockout* knockout){
    // Play stock gesture and hit clips directly, without sending a damage message.
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto lookup=image+(steam?0x7C0E0:0x7C0D0);
    const auto play=image+(steam?0x7E910:0x7E900);
    constexpr unsigned char lookupSignature[]={0x56,0x8B,0xF1,0x8B,0x46,0x5C,0x85,0xC0,0x57,0x75};
    constexpr unsigned char playSignature[]={0x8B,0x54,0x24,0x08,0x8B,0x01,0x68,0,0,0x80,0x3F};
    std::uintptr_t table=0,method=0;
    if(!Read(victim,table)||!Read(table+0x134,method)||method!=lookup||
       !Read(table+0x148,method)||method!=play||!SameBytes(lookup,lookupSignature)||
       !SameBytes(play,playSignature))return false;
    auto* object=reinterpret_cast<void*>(victim);
    using Lookup=std::uintptr_t(__thiscall*)(void*,const char*);
    using Play=std::uintptr_t(__thiscall*)(void*,std::uintptr_t,unsigned);
    const auto clip=reinterpret_cast<Lookup>(lookup)(object,name);
    if(!clip)return false;
    // The native player can layer reactions above its first track. Protect
    // this exact clip before entering the animator, regardless of track order.
    if(knockout){knockout->activeBluntClip=clip;knockout->renderedBluntClip=0;}
    const auto track=reinterpret_cast<Play>(play)(object,clip,1);
    if(knockout){
        if(track)Read(track+0x10,knockout->renderedBluntClip);
        else knockout->activeBluntClip=0;
    }
    return track!=0;
}
bool FistFlinch(std::uintptr_t victim,bool light,bool rear,bool right=false){
    if(!light)return PlayNpcReaction(victim,rear?"HitTorsoBack":"HitTorsoFront");
    const char* flinch=right?(rear?"UB_HitShoullderRightBack":"UB_HitShoulderRightFront"):
                            (rear?"UB_HitShoulderLeftBack":"UB_HitShoulderLeftFront");
    return PlayNpcReaction(victim,flinch);
}
NpcLook NpcLookAt(std::uintptr_t victim){
    const auto look=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x6A800:0x6A7F0);
    std::uintptr_t table=0,method=0;
    return Read(victim,table)&&Read(table+0x588,method)&&method==look&&
        (originalKnockoutLook||SameBytes(look,knockoutLookSignature))?
        reinterpret_cast<NpcLook>(look):nullptr;
}
bool LookAtTap(FistLook& entry,std::uint32_t player){
    // Borrow the game's LookAt slot briefly when no script uses it.
    std::uint32_t focus=0;
    if(!Read(entry.victim.object+0x50F,focus)||focus)return false;
    const auto look=NpcLookAt(entry.victim.object);
    if(!look)return false;
    entry.player=player;
    look(reinterpret_cast<void*>(entry.victim.object),player);
    return true;
}
bool NpcHasFirearm(std::uintptr_t actor){
    std::uint32_t held[2]{},issued=0,assigned=0;
    if(HandReferences(actor,held)&&(FirearmType(Resolve(held[0]))||FirearmType(Resolve(held[1]))))return true;
    if(Read(actor+0x711,issued)&&FirearmType(Resolve(issued)))return true;
    // Guards can have a concealed firearm template before native loadout
    // code instantiates the gun. Check the template, not just the actor class.
    const auto read=[](auto at,auto& value){return Read(at,value);};
    return Read(actor+0x715,assigned)&&Class(Resolve(assigned),0x1007D3,read);
}
bool ArmedNpcAimingAtPlayer(std::uintptr_t actor,std::uint32_t player){
    if(!player)return false;
    // AimWeaponAtGeom sets the aim controller active and records the object
    // it is tracking. A general alarm can leave bystanders and guards idle.
    const auto getter=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x848B0:0x848A0);
    constexpr unsigned char signature[]={0x81,0xC1,0xCB,0x02,0,0,0xE9,0x45,0xB2,0xFE,0xFF};
    std::uintptr_t table=0,method=0;
    unsigned char aiming=0;
    std::uint32_t target=0;
    return Read(actor,table)&&Read(table+0x3E4,method)&&method==getter&&SameBytes(getter,signature)&&
        Read(actor+0x2CB,aiming)&&aiming&&Read(actor+0x304,target)&&target==player&&NpcHasFirearm(actor);
}
void UpdateFistLooks(DWORD now,bool release){
    for(auto& entry:fistLooks){
        if(!entry.victim.reference)continue;
        const auto victim=Resolve(entry.victim.reference);
        if(victim!=entry.victim.object){entry={};continue;}
        const auto elapsed=now-entry.tick;
        const bool awake=ActorStrikeTarget(victim);
        if(awake&&ArmedNpcAimingAtPlayer(victim,Reference(currentPlayer))){
            // Combat now owns the actor's attention. Don't clear its look slot.
            if(entry.warn)RecordHistory("contact.suppressed","queued slap while aiming at player",-1,{},entry.victim.reference);
            entry={};
            continue;
        }
        if(!release&&awake&&elapsed<1800u){
            if(entry.warn&&elapsed>=220u){
                entry.warn=false;
                const bool armed=NpcHasFirearm(victim);
                const char* clip=armed?"Deny_Access":"UB_Grumble";
                if(!PlayNpcReaction(victim,clip)){
                    clip=armed?"UB_Grumble":"Deny_Access";
                    if(!PlayNpcReaction(victim,clip))continue;
                }
                RecordHistory("contact.gesture",clip,-1,{},entry.victim.reference);
            }
            continue;
        }
        std::uint32_t focus=0;
        if(entry.player&&Read(victim+0x50F,focus)&&focus==entry.player)
            if(const auto look=NpcLookAt(victim))look(reinterpret_cast<void*>(victim),0);
        entry={};
    }
}
void LocalBladeContact(std::uintptr_t victim,NativeThrownHit::Damage& damage){
    RepairBladeReactionState(victim);
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto shift=steam?0x10u:0u;
    std::uintptr_t table=0,point=0,direction=0;
    if(Read(victim,table)&&Read(table+0x4C,point)&&Read(table+0x50,direction)&&
       ((point==image+0x65B20+shift&&direction==image+0x65C50+shift)||
        (point==image+0x3EB00+shift&&direction==image+0x3EB60+shift))){
        // Use the same world-to-contact transform as the stock knife callback.
        using Transform=void(__thiscall*)(void*,Vec3*);
        auto* actor=reinterpret_cast<void*>(victim);
        Vec3 localPoint=damage.point,localDirection=damage.direction;
        reinterpret_cast<Transform>(point)(actor,&localPoint);
        reinterpret_cast<Transform>(direction)(actor,&localDirection);
        if(Finite(localPoint)&&Finite(localDirection)){
            damage.point=localPoint;damage.direction=localDirection;
            return;
        }
    }
    CameraPose root;
    if(NativeBody::WorldRoot(victim,[](auto at,auto& value){return Read(at,value);},root)){
        const auto inverse=NativeWeaponMath::Inverse(root.basis);
        damage.point=NativeWeaponMath::Transform(inverse,Subtract(damage.point,root.position));
        damage.direction=NativeWeaponMath::Transform(inverse,damage.direction);
    }
}
float TrackedMeleeStrength(std::uintptr_t victim,const NativeThrownHit::Damage& damage,
                           const NativeBody::EyeAnchor& pose,bool havePose,bool head,Vec3 point,float speed){
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto locate=image+(steam?0x70870:0x70860);
    const auto sensitivity=image+(steam?0x84C10:0x84C00);
    constexpr unsigned char locateSignature[]={0x83,0xEC,0x18,0x8B,0x44,0x24,0x20};
    constexpr unsigned char sensitivitySignature[]={0x0F,0xB6,0x44,0x24,0x04,0x83,0xF8,0x09};
    std::uintptr_t table=0,method=0;
    float resistance=1.f;
    bool extremity=havePose&&!head&&point.y<pose.root.position.y+(pose.headWorld.y-pose.root.position.y)*.42f;
    if(Read(victim,table)&&Read(table+0x2A0,method)&&method==locate&&
       SameBytes(locate,locateSignature)&&SameBytes(sensitivity,sensitivitySignature)){
        using Locate=std::uint16_t*(__thiscall*)(void*,std::uint16_t*,const Vec3*,const Vec3*);
        using Sensitivity=float(__thiscall*)(void*,unsigned);
        auto* actor=reinterpret_cast<void*>(victim);
        const Vec3 origin=damage.point,direction=damage.direction;
        std::uint16_t region=0xFF;
        reinterpret_cast<Locate>(locate)(actor,&region,&origin,&direction);
        const auto zone=static_cast<unsigned>(region&0xFF);
        if(zone<=9){
            // The projectile resistance uses the same hit regions. A protected
            // part can absorb a slash, while multipliers above one stay capped.
            resistance=reinterpret_cast<Sensitivity>(sensitivity)(actor,zone);
            extremity=!head&&(zone==0||zone>=4);
        }
    }
    return MeleeSwingStrength(speed,extremity,resistance);
}
bool Impact(std::uintptr_t player,const NativeReticleTrace::Contact& contact,Vec3 travel,HitKind kind=HitKind::Thrown,
            bool hitHead=false,const NativeAssaultWitness::Seen* onRelease=nullptr,int hand=-1,Receipt strikeItem={},
            float strikeSpeed=3.5f,bool closedFist=true) {
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto victim=NativeThrownHit::Actor(Resolve(contact.reference),player,read,
        [&](auto item){return Class(item,0x2003E9,read);});
    const bool blade=kind==HitKind::Blade||kind==HitKind::ThrownBlade||kind==HitKind::ColdWeapon;
    const bool coldWeapon=kind==HitKind::ColdWeapon;
    const bool trackedMelee=blade&&kind!=HitKind::ThrownBlade;
    const bool down=DownedStrikeTarget(victim);
    const bool awake=ActorStrikeTarget(victim);
    if(!awake&&!down)return false;
    const auto db=Database();const auto playerRef=Reference(player),victimRef=Reference(victim);
    if(!db||!playerRef||!victimRef||Resolve(playerRef)!=player||Resolve(victimRef)!=victim)return false;
    NativeBody::EyeAnchor pose;
    const float units=settings.unitsPerMetre;
    const bool havePose=NativeBody::ReadEyeAnchor(image,victim,read,pose,units);
    const bool head=havePose&&(hitHead||DistanceSquared(contact.point,Scale(Add(pose.headWorld,pose.eyeWorld),.5f))<=.0441f*units*units);
    // Capture sight before the native knockout/reaction can remove the victim
    // from an observer's list. Only dispatch if the strike actually lands.
    const bool fist=kind==HitKind::Fist;
    const bool lightFist=fist&&!DeliberateFistStrike(strikeSpeed,closedFist);
    const auto witnesses=awake&&!lightFist?AssaultWitnesses(player,playerRef,victimRef,contact.point,onRelease):NativeAssaultWitness::Seen{};
    const auto report=[&]{ReportWitnesses(player,victim,playerRef,victimRef,contact.point,witnesses);};
    const char* strikeNames[]={"thrown item","thrown blade","gun stock","blade","cold weapon","tool","fist","stun gun"};
    const auto strikeName=strikeNames[static_cast<unsigned>(kind)];
    if(settings.history){
        history.victim=victimRef;history.victimTick=GetTickCount();
        if(lightFist)RecordHistory("contact.light","reaction only",hand,strikeItem,victimRef,0,
            std::isfinite(strikeSpeed)?static_cast<int>(std::clamp(strikeSpeed,0.f,20.f)*100.f):0,head?1:0);
        else RecordHistory("assault.hit",strikeName,hand,strikeItem,victimRef,0,static_cast<int>(witnesses.count),head?1:0);
    }
    if(kind==HitKind::Stun){
        if(!awake||!StartKnockout(victim,victimRef,pose.headWorld.y,KnockoutReaction::StunGun))return false;
        RecordHistory("assault.stun","native stun reaction",hand,strikeItem,victimRef);
        report();return true;
    }
    if(awake&&lightFist&&ArmedNpcAimingAtPlayer(victim,playerRef)){
        RecordHistory("contact.suppressed","slap while aiming at player",hand,strikeItem,victimRef);
        return true;
    }
    if(ImpactSound(victim,contact.point,kind,strikeItem.object))++stats.meleeSounds;
    if(down){
        Vec3 direction;
        if(blade&&NativeArmMath::Unit(travel,direction)&&
           StockWeaponHit(player,victim,strikeItem,contact.point,direction,coldWeapon)&&kind==HitKind::Blade&&
           Resolve(victimRef)==victim&&StockBladeBlood(victim,contact.point,direction))
            RecordHistory("assault.blood","native splatter",hand,strikeItem,victimRef);
        if(Resolve(victimRef)==victim)NudgeStruckBody(victim,victimRef,contact.point,travel);
        RecordHistory("assault.body_contact",strikeName,hand,strikeItem,victimRef);
        return true;
    }
    if(fist){
        const bool rear=Dot(travel,NativeBody::FaceForward(pose))>0.f;
        if(havePose&&FistKnockout(head,strikeSpeed,closedFist)&&
           StartKnockout(victim,victimRef,pose.headWorld.y,KnockoutReaction::Blunt))
            RecordHistory("assault.knockout","closed-fist strike",hand,strikeItem,victimRef);
        else if(lightFist){
            const Receipt target{victimRef,victim};
            const auto pending=std::find_if(fistLooks.begin(),fistLooks.end(),[&](const auto& entry){
                return SameItem(entry.victim,target);
            });
            const auto slot=std::find_if(fistLooks.begin(),fistLooks.end(),[](const auto& entry){
                return !entry.victim.reference;
            });
            if(pending==fistLooks.end()&&slot!=fistLooks.end()){
                const auto forward=NativeBody::FaceForward(pose);
                const auto right=Cross(Vec3{0,1,0},forward);
                CameraPose playerRoot;
                const bool behind=havePose&&NativeBody::WorldRoot(player,read,playerRoot)?
                    Dot(Subtract(playerRoot.position,pose.root.position),forward)<-.12f*units:rear;
                const bool struckRight=havePose&&Dot(Subtract(contact.point,pose.headWorld),right)>0.f;
                const bool animation=FistFlinch(victim,true,behind,struckRight);
                *slot={target,0,GetTickCount(),true};
                const bool looked=Resolve(victimRef)==victim&&LookAtTap(*slot,playerRef);
                if(animation||looked)RecordHistory("contact.reaction","light hit flinch",hand,strikeItem,victimRef,
                    0,animation?1:0,looked?1:0);
            }
        }else FistFlinch(victim,false,rear);
        if(!lightFist){
            if(Resolve(victimRef)==victim&&ActorStrikeTarget(victim))
                NotifyStruckActor(player,victim,playerRef,victimRef,contact.point);
            report();
        }
        return true;
    }
    const bool bluntHead=head&&kind==HitKind::Stock;
    if(!bluntHead&&!blade&&head&&StartKnockout(victim,victimRef,pose.headWorld.y,KnockoutReaction::Blunt)){
        if(kind==HitKind::Thrown)++stats.throwHeadHits;
        RecordHistory("assault.knockout",strikeName,hand,strikeItem,victimRef);
        report();return true;
    }
    using FindMessage=std::uint16_t(__thiscall*)(void*,const char*,unsigned);
    using SendMessage=void(__thiscall*)(void*,void*,std::uint16_t,void*);
    const auto message=reinterpret_cast<FindMessage>(NativeProfile::Address(image,0x25EE0))(
        reinterpret_cast<void*>(db),reinterpret_cast<const char*>(NativeProfile::Address(image,0x365708)),0);
    if(!message)return false;
    Vec3 direction;
    if(!NativeArmMath::Unit(travel,direction))return false;
    auto damage=NativeThrownHit::MakeDamage(direction,contact.point,playerRef);
    std::uintptr_t health=0;
    float before=0,after=0;
    const bool trackedHealth=ReadNpcHealth(victim,health,before);
    if(blade){
        // Type 9 drives the stock edged reaction and attached blood.
        damage.type=9;
        LocalBladeContact(victim,damage);
        damage.strength=trackedMelee?TrackedMeleeStrength(victim,damage,pose,havePose,head,contact.point,strikeSpeed):40.f;
        if(trackedMelee)RecordHistory("assault.melee_damage",strikeName,hand,strikeItem,victimRef,0,
            static_cast<int>(damage.strength),static_cast<int>(std::clamp(strikeSpeed,0.f,20.f)*100.f));
    }
    const auto deliver=[&]{
        if(bluntHead&&contactDispatch){
            // The original rifle callback sends MSG_DAMAGE to the
            // victim with the attacker in the payload. This lets the victim
            // alert nearby actors before its consciousness state changes.
            reinterpret_cast<HistoryDispatch>(contactDispatch)(reinterpret_cast<void*>(victim),message,&damage,nullptr);
        }else reinterpret_cast<SendMessage>(NativeProfile::Address(image,0x3FCA0))(
            reinterpret_cast<void*>(player),reinterpret_cast<void*>(victim),message,&damage);
    };
    if(bluntHead){
        damage.strength=trackedHealth?std::clamp((before-.01f)/.015f,0.f,8.f):0.f;
        if(StartKnockout(victim,victimRef,pose.headWorld.y,KnockoutReaction::Blunt)){
            // Keep the stock amount of damage. Sending MSG_DAMAGE would
            // queue a second recoil reaction over the knockout animation.
            if(trackedHealth&&Resolve(victimRef)==victim)SubtractNpcHealth(victim,before,damage.strength);
            RecordHistory("assault.knockout",strikeName,hand,strikeItem,victimRef);
        }else deliver();
        report();return true;
    }
    deliver();
    if(kind==HitKind::Blade&&Resolve(victimRef)==victim&&StockBladeBlood(victim,contact.point,direction))
        RecordHistory("assault.blood","native splatter",hand,strikeItem,victimRef);
    if(trackedMelee&&Resolve(victimRef)==victim&&ActorStrikeTarget(victim)){
        BladeVictimReaction(victim,victimRef);
        NotifyStruckActor(player,victim,playerRef,victimRef,contact.point);
    }
    // Some NPC profiles play the original blunt response without deducting
    // health. Apply the native NPC health callback once in that case.
    std::uintptr_t currentHealth=0;
    if(!blade&&trackedHealth&&Resolve(victimRef)==victim&&Read(victim+0x54,currentHealth)&&currentHealth==health&&
       Read(health+4,after)&&after==before&&after>.01f){
        // Leave lethal state changes to the original response handlers.
        SubtractNpcHealth(victim,after,damage.strength);
    }
    report();
    if(kind==HitKind::Thrown||kind==HitKind::ThrownBlade)++stats.throwBodyHits;
    return true;
}
bool StrikeActorHull(std::uintptr_t player,Vec3 from,Vec3 to,NativeReticleTrace::Contact& hit,bool& headHit){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const float units=settings.unitsPerMetre;
    float nearest=INFINITY;
    std::uint32_t selected=0;
    const std::uint32_t carried[]{
        OwnBodyPin(bodyHolds[0])?bodyHolds[0].reference:0,
        OwnBodyPin(bodyHolds[1])?bodyHolds[1].reference:0};
    for(unsigned i=0;i<strikeActorCount+2;++i){
        const bool held=i<2;
        const auto ref=held?carried[i]:strikeActors[i-2];
        if(!ref||(i>0&&ref==carried[0])||(i>1&&ref==carried[1]))continue;
        const auto actor=Resolve(ref);
        CameraPose root;
        if(!actor||actor==player||(!held&&(!NativeBody::WorldRoot(actor,read,root)||
           std::hypot(root.position.x-from.x,root.position.z-from.z)>1.78f*units)))continue;
        if(DownedStrikeTarget(actor)){
            float entry=INFINITY;
            BodyHold body;
            std::uintptr_t particles=0;
            BodyParticlesFrame data;
            std::uint8_t active=0;
            if(BodyObjects(actor,body)&&Read(body.ragdoll+0x15,active)&&active&&BodyParticles(body,particles,data)){
                for(const auto& part:data)if(Finite(part.current)&&
                    std::min(DistanceSquared(part.current,from),DistanceSquared(part.current,to))<4.f*units*units)
                    entry=std::min(entry,NativeThrownHit::EnterBody(from,to,part.current,.12f*units,.12f*units));
            }
            if(!held&&!std::isfinite(entry)){
                std::uintptr_t table=0,boneFn=0,modifier=0;
                unsigned count=0;
                if(Read(actor,table)&&Read(table+0x2B0,boneFn)&&boneFn==NativeProfile::Address(image,0x70490)&&
                   Read(actor+0x74,modifier)&&Read(modifier+0xD,count)&&count<=96){
                    for(unsigned n=0;n<count;++n){
                        Vec3 local;
                        if(reinterpret_cast<BoneFn>(boneFn)(reinterpret_cast<void*>(actor),n,&local)&&Finite(local)&&Dot(local,local)<3.24f*units*units){
                            const auto bone=Add(root.position,NativeWeaponMath::Transform(root.basis,local));
                            entry=std::min(entry,NativeThrownHit::EnterBody(from,to,bone,.10f*units,.10f*units));
                        }
                    }
                }
            }
            if(entry<nearest){nearest=entry;selected=ref;headHit=false;}
            continue;
        }
        if(held||!ActorStrikeTarget(actor))continue;
        NativeBody::EyeAnchor pose;
        if(!NativeBody::ReadEyeAnchor(image,actor,read,pose,units))continue;
        const auto head=Scale(Add(pose.headWorld,pose.eyeWorld),.5f);
        const auto height=Subtract(head,root.position);
        if(height.y<.55f*units||height.y>2.15f*units)continue;
        const auto torso=Add(root.position,Scale(height,.67f));
        const auto hips=Add(root.position,Scale(height,.34f));
        const float headEntry=NativeThrownHit::EnterBody(from,to,head,.19f*units,.19f*units);
        const float entry=std::min({headEntry,
            NativeThrownHit::EnterBody(from,to,torso,.27f*units,.23f*height.y),
            NativeThrownHit::EnterBody(from,to,hips,.22f*units,.27f*height.y)
        });
        if(entry<nearest){nearest=entry;selected=ref;headHit=headEntry==entry;}
    }
    if(!selected)return false;
    hit={Add(from,Scale(Subtract(to,from),nearest)),selected};
    return true;
}
bool HeldToolPose(std::uintptr_t player,int hand,std::uintptr_t item,std::uint32_t reference,
                  const CameraPose& wrist,CameraPose& model,Vec3& grasp){
    std::uintptr_t modifier=0,geometry=0;
    std::uint32_t count=0,alignment=0;
    CameraPose socket;
    if(!Read(player+0x74,modifier)||!Read(modifier+0x65,count)||count>8||
       !Read(item+0x54,alignment)||!Read(Resolve(alignment)+8,geometry)||
       !Read(geometry,socket)||!ValidatePose(socket,.05f))return false;
    for(unsigned i=0;i<count;++i){
        const auto slot=modifier+0x69+i*0x38;
        std::uint32_t equipped=0,bone=0;
        if(!Read(slot,equipped)||equipped!=reference||!Read(slot+4,bone)||bone!=(hand?21u:17u))continue;
        CameraPose attachment;
        if(!Read(slot+8,attachment)||!ValidatePose(attachment,.05f))return false;
        const auto mount=PhysicalReload::World(wrist,attachment);
        model.basis=NativeWeaponMath::Compose(NativeWeaponMath::Inverse(socket.basis),mount.basis);
        model.position=Subtract(mount.position,NativeWeaponMath::Transform(model.basis,socket.position));
        grasp=socket.position;
        if(PhysicalTool(HeldItemType(item))==ToolKind::Stun){
            CameraPose corrected;
            if(!NativeWeaponMath::StunGunGrip(socket,wrist,hand,settings.unitsPerMetre,corrected))return false;
            model=corrected;grasp=NativeWeaponMath::StunGunHandle;
        }
        return ValidatePose(model,.05f);
    }
    return false;
}
bool TickStun(std::uintptr_t player,int hand,std::uint32_t reference,const CameraPose& wrist,
              const CameraPose& head,float trigger,DWORD now){
    auto& state=stunHands[hand];
    const auto item=Resolve(reference);
    std::uintptr_t table=0;
    if(!Read(item,table)||table!=NativeProfile::Address(image,0x3226E0)||
       PhysicalTool(HeldItemType(item))!=ToolKind::Stun||!Owned(player,reference,item)){
        state={};
        return false;
    }
    strikes[hand]={};
    if(!state.trigger.Update(reference,true,trigger,now))return true;
    CameraPose model;
    Vec3 grasp;
    if(!HeldToolPose(player,hand,item,reference,wrist,model,grasp))return true;

    // The stock short discharge plays from the live hand. A gun left
    // tracking-mismatched by a menu or grip transition cannot keep pulsing.
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto electrodes=NativeWeaponMath::StunGunElectrodes;
    const auto emitter=Add(model.position,NativeWeaponMath::Transform(model.basis,Scale(Add(electrodes[0],electrodes[1]),.5f)));
    if(!state.soundAt||now-state.soundAt>=350u){
        state.soundAt=now;
        CameraPose playerRoot;
        if(dropAudio.play&&NativeBody::WorldRoot(player,read,playerRoot)&&
           PlayWorldCue(player,playerRoot,emitter,"W_StunGun_Hit_01",nullptr,WorldCue::SampleDefault)){
            ++stats.meleeSounds;
            RecordHistory("stun.discharge","original electric sound",hand,{reference,item});
        }
    }

    if(state.contactAt&&now-state.contactAt<40u)return true;
    state.contactAt=now;
    const float units=settings.unitsPerMetre;
    const auto direction=model.basis.up;
    const auto handle=Add(model.position,NativeWeaponMath::Transform(model.basis,grasp));
    for(const auto electrode:NativeWeaponMath::StunGunElectrodes){
        const auto tip=Add(model.position,NativeWeaponMath::Transform(model.basis,electrode));
        const auto start=Subtract(tip,Scale(direction,.035f*units));
        const auto end=Add(tip,Scale(direction,.055f*units));
        NativeReticleTrace::Contact hit;
        const auto trace=NativeReticleTrace::TraceItem(player,item,handle,end,hit);
        if(trace==NativeReticleTrace::SegmentResult::Unavailable)continue;
        if(trace==NativeReticleTrace::SegmentResult::Clear||DistanceSquared(hit.point,tip)>.075f*.075f*units*units){
            // The native actor collision can extend past the animated body.
            // Require actual electrode contact and keep any world hit blocking it.
            NativeReticleTrace::Contact contact;
            bool hitHead=false;
            if(!StrikeActorHull(player,start,end,contact,hitHead)||
               (trace==NativeReticleTrace::SegmentResult::Hit&&hit.reference!=contact.reference))continue;
            hit=contact;
        }
        const auto victim=NativeThrownHit::Actor(Resolve(hit.reference),player,read,
            [&](auto actor){return Class(actor,0x2003E9,read);});
        if(!ActorStrikeTarget(victim))continue;
        const auto shoulder=Add(Add(head.position,{0,-.23f*units,0}),Scale(head.basis.right,(hand?.14f:-.14f)*units));
        NativeReticleTrace::Contact obstruction;
        if(NativeReticleTrace::TraceItem(player,item,shoulder,handle,obstruction,victim)!=
           NativeReticleTrace::SegmentResult::Clear)continue;
        if(Impact(player,hit,direction,HitKind::Stun,false,nullptr,hand,{reference,item}))break;
    }
    return true;
}
void Swing(std::uintptr_t player,int hand,const Hands::Pose& tracking,const CameraPose& wrist,
           std::uint32_t reference,DWORD now,bool closedHand){
    if(bodyHolds[hand].reference){strikes[hand]={};fistStrokes[hand]={};return;}
    const auto item=Resolve(reference);
    const bool firearm=FirearmType(item)!=0;
    const auto tool=item&&!firearm?PhysicalTool(HeldItemType(item)):ToolKind::None;
    if(reference&&!firearm&&(tool==ToolKind::None||tool==ToolKind::Stun)){strikes[hand]={};return;}
    if(item&&!firearm&&NativeMelee::AnimationOwnsArms(player)){strikes[hand]={};return;}
    const bool meleeWeapon=tool==ToolKind::Blade||tool==ToolKind::ColdWeapon;
    const auto* matrix=tracking.rotation;
    const float units=settings.unitsPerMetre;
    const Vec3 raw{tracking.position[0],tracking.position[1],tracking.position[2]};
    const Vec3 front{-matrix[6],-matrix[7],-matrix[8]};
    auto tip=Add(wrist.position,Scale(wrist.basis.right,(firearm?-.115f:.11f)*units));
    Vec3 otherEnd;
    bool hasSpan=false;
    if(firearm){
        CameraPose weapon;
        reinterpret_cast<RootFn>(NativeProfile::Address(image,0x73820))(reinterpret_cast<void*>(item),&weapon.basis,&weapon.position);
        if(ValidatePose(weapon,.05f)){
            const auto read=[](auto at,auto& value){return Read(at,value);};
            Vec3 gripLocal,muzzleLocal;
            if(NativeReference::ItemAlignmentPoint(item,0x54,gripLocal,read,Resolve)&&
               NativeReference::ItemAlignmentPoint(item,0xA0,muzzleLocal,read,Resolve)&&Finite(gripLocal)&&Finite(muzzleLocal)){
                const auto grip=Add(weapon.position,NativeWeaponMath::Transform(weapon.basis,gripLocal));
                const auto frontEnd=Add(weapon.position,NativeWeaponMath::Transform(weapon.basis,muzzleLocal));
                const float length=Dot(Subtract(frontEnd,grip),weapon.basis.forward);
                if(DistanceSquared(grip,wrist.position)<.32f*.32f*units*units&&length>.08f*units&&length<1.40f*units){
                    tip=Subtract(grip,Scale(weapon.basis.forward,std::clamp(.40f*length,.06f*units,.36f*units)));
                    otherEnd=frontEnd;hasSpan=true;
                }
            }else if(DistanceSquared(weapon.position,wrist.position)<.103f*units*units){
                const auto stock=Subtract(weapon.position,Scale(weapon.basis.forward,.15f*units));
                tip=Scale(Add(tip,stock),.5f);
            }
        }
    }else if(item&&tool!=ToolKind::Special){
        CameraPose model;
        Vec3 centre,extent,grasp;
        if(meleeWeapon&&HeldToolPose(player,hand,item,reference,wrist,model,grasp)&&ItemBounds(item,centre,extent,false)){
            // Compose the same stock attachment as the renderer. The loose
            // item's scene root retains its old position when attached.
            tip=Add(model.position,NativeWeaponMath::Transform(model.basis,ToolTip(centre,extent,grasp)));
            const auto tail=tool==ToolKind::ColdWeapon?Subtract(Scale(centre,2.f),ToolTip(centre,extent,grasp)):centre;
            otherEnd=Add(model.position,NativeWeaponMath::Transform(model.basis,tail));
            hasSpan=DistanceSquared(tip,otherEnd)>.0004f*units*units;
        }else if(!meleeWeapon&&WorldPose(item,model)&&ItemBounds(item,centre,extent)&&
                 DistanceSquared(model.position,wrist.position)<1.44f*units*units){
            const auto local=NativeWeaponMath::Transform(NativeWeaponMath::Inverse(model.basis),Subtract(wrist.position,model.position));
            tip=Add(model.position,NativeWeaponMath::Transform(model.basis,ToolTip(centre,extent,local)));
        }
        if(meleeWeapon&&!hasSpan){
            // Keep a usable edge before the original attachment is first drawn.
            otherEnd=wrist.position;
            tip=Add(wrist.position,Scale(wrist.basis.right,.29f*units));
            hasSpan=true;
        }
    }
    if(strikes[hand].tick==tracking.tick)return;
    const auto previous=strikes[hand];
    // The held tool is still excluded from collision. Ordinary swings
    // with a wire, syringe or bolt gun use the bare-hand contact and reaction.
    const auto kind=firearm?HitKind::Stock:tool==ToolKind::Blade?HitKind::Blade:
        tool==ToolKind::ColdWeapon?HitKind::ColdWeapon:
        tool==ToolKind::Blunt?HitKind::Tool:HitKind::Fist;
    const bool fist=kind==HitKind::Fist;
    auto& stroke=fistStrokes[hand];
    const bool ready=!fist||FistStrokeReady(stroke,raw,tracking.tick);
    if(!fist)stroke={};
    Vec3 from;
    if(!StrikeSegment(strikes[hand],{raw,front,tip,tracking.tick,item,otherEnd,hasSpan},units,from,tool==ToolKind::Blade,fist)||
       !ready||(lastStrike&&now-lastStrike<(fist?220u:320u)))return;
    ++stats.swingSweeps;
    const Receipt strikeItem{reference,item};
    const float strikeSpeed=fist?
        1000.f*NativeHandContact::Length(Subtract(raw,previous.trackingPoint))/(tracking.tick-previous.tick):
        meleeWeapon?WeaponSwingSpeed(previous,strikes[hand]):0.f;
    const auto contact=[&](Vec3 start,Vec3 current){
        const auto travel=Subtract(current,start);
        const float distance=std::sqrt(Dot(travel,travel));
        if(distance<(fist?.006f:.01f)*units)return false;
        const auto end=Add(current,Scale(travel,(fist?.046f:.085f)*units/distance));
        NativeReticleTrace::Contact hit;
        const auto col=NativeReticleTrace::TraceItem(player,item,start,end,hit);
        if(col==NativeReticleTrace::SegmentResult::Unavailable)return false;
        if(col==NativeReticleTrace::SegmentResult::Hit&&Impact(player,hit,travel,kind,false,nullptr,hand,strikeItem,strikeSpeed,closedHand))return true;
        const auto visibleEnd=col==NativeReticleTrace::SegmentResult::Hit?hit.point:end;
        bool head=false;
        return StrikeActorHull(player,start,visibleEnd,hit,head)&&
            Impact(player,hit,travel,kind,head,nullptr,hand,strikeItem,strikeSpeed,closedHand);
    };
    bool hit=false;
    if(previous.barrel&&hasSpan){
        const auto currentSpan=Subtract(otherEnd,tip),oldSpan=Subtract(previous.muzzle,from);
        const float spacing=(meleeWeapon?.065f:.22f)*units;
        const auto steps=static_cast<unsigned>(std::clamp(std::ceil(std::sqrt(Dot(currentSpan,currentSpan))/spacing),1.f,12.f));
        for(unsigned i=0;i<=steps&&!hit;++i){
            const float along=static_cast<float>(i)/steps;
            hit=contact(Add(from,Scale(oldSpan,along)),Add(tip,Scale(currentSpan,along)));
        }
    }else{
        hit=contact(from,tip);
    }
    if(!hit)return;
    if(fist){
        Vec3 direction;
        if(NativeArmMath::Unit(Subtract(raw,previous.trackingPoint),direction))
            stroke={raw,direction,tracking.tick};
    }
    lastStrike=now;
    if(item)++stats.stockHits;else ++stats.fistHits;
}
void SlowToss(const NativeThrownHit::Flight& flight,float step,float elapsed){
    std::uintptr_t table=0,owner=0,system=0,particles=0;
    unsigned count=0;
    const auto body=flight.tossBody;
    if(!body||!Read(body,table)||table!=NativeProfile::Address(image,0x320368)||!Read(body+4,owner)||owner!=flight.object||
       !Read(body+0x40,system)||!system||!Read(system+0x39,count)||count!=4||!Read(system+0x1F,particles)||!particles)return;
    // SetVelocity writes these same previous Verlet positions. Reduce only
    // vertical momentum, equally across the particles to keep the spin.
    std::array<PhysicsParticle,4> data{};
    if(!Read(particles,data))return;
    float descent=0.f;
    for(const auto& particle:data){
        if(!Finite(particle.current)||!Finite(particle.previous)||particle.mass!=1.f)return;
        descent+=particle.previous.y-particle.current.y;
    }
    descent*=.25f;
    const float acceleration=5.8f*settings.unitsPerMetre;
    const float correction=std::min({descent*.48f,acceleration*step*elapsed,.038f*settings.unitsPerMetre});
    if(correction<=.0001f)return;
    for(unsigned i=0;i<data.size();++i)
        WriteValue(particles+sizeof(PhysicsParticle)*i+offsetof(PhysicsParticle,previous)+offsetof(Vec3,y),data[i].previous.y-correction);
    ++stats.tossAssistSteps;
}
void ObserveFlights(std::uintptr_t player,bool active,DWORD now,float step){
    if(!active){flights={};return;}
    const float units=settings.unitsPerMetre;
    for(auto& flight:flights){
        if(!flight.reference)continue;
        std::uint32_t owner=0;
        CameraPose pose;
        if(now-flight.tick>2400||Resolve(flight.reference)!=flight.object||!Read(flight.object+0x50,owner)||owner||!WorldPose(flight.object,pose)){
            flight={};continue;
        }
        const unsigned elapsed=now-flight.sample;
        if(elapsed<10)continue;
        const auto travel=Subtract(pose.position,flight.position);
        const float distance=std::sqrt(Dot(travel,travel));
        if(elapsed>160||distance>.025f*elapsed*units){flight={};continue;}
        const float minimumSpeed=(flight.audible||flight.tossBody)?.00035f:.0011f;
        if((flight.audible||flight.damaging||flight.tossBody)&&distance>minimumSpeed*elapsed*units){
            NativeReticleTrace::Contact hit;
            // The centre of a real model can stop just shy of its contact
            // surface. Probe a small allowance beyond its measured travel.
            const auto tip=Add(pose.position,Scale(travel,(flight.blade?.15f:flight.audible?.075f:.045f)*units/distance));
            const auto trace=NativeReticleTrace::TraceItem(player,flight.object,flight.position,tip,hit);
            const bool collision=trace==NativeReticleTrace::SegmentResult::Hit;
            bool struck=false;
            if(flight.damaging&&trace!=NativeReticleTrace::SegmentResult::Unavailable&&distance>.0011f*elapsed*units){
                const auto kind=flight.blade?HitKind::ThrownBlade:HitKind::Thrown;
                const Receipt thrown{flight.reference,flight.object};
                struck=collision&&Impact(player,hit,travel,kind,false,&flight.onRelease,-1,thrown);
                if(!struck){
                    const auto end=collision?hit.point:tip;
                    bool head=false;
                    NativeReticleTrace::Contact actor;
                    struck=StrikeActorHull(player,flight.position,end,actor,head)&&
                        Impact(player,actor,travel,kind,head,&flight.onRelease,-1,thrown);
                }
            }
            if(struck||collision){
                // The ownerless item is the emitter. Guards hear an impact
                // at the contact point without a fabricated player footstep.
                if(!struck&&flight.audible&&PlayWorldCue(flight.object,pose,hit.point,"Drop_Gun_02","DropGun",WorldCue::Impact)){
                    ++stats.impactSounds;
                    RecordHistory("world.impact_sound","ownerless item",-1,{flight.reference,flight.object},hit.reference);
                }
                flight={};continue;
            }
        }
        if(flight.tossBody&&now-flight.tick<1750&&travel.y<-.00012f*elapsed*units)
            SlowToss(flight,step,.001f*static_cast<float>(elapsed));
        flight.previous=flight.position;flight.position=pose.position;flight.sample=now;
    }
}
bool SurfaceReleasePose(std::uintptr_t player,std::uintptr_t item,CameraPose& pose){
    Vec3 center,extent;
    if(!releaseBodyCenter||!ItemBounds(item,center,extent))return false;
    const auto units=settings.unitsPerMetre;

    const auto worldCenter=Add(pose.position,NativeWeaponMath::Transform(pose.basis,center));
    std::array<Vec3,8> corners;
    float bottom=worldCenter.y;
    for(unsigned i=0;i<corners.size();++i){
        const Vec3 corner{i&1?extent.x:-extent.x,i&2?extent.y:-extent.y,i&4?extent.z:-extent.z};
        corners[i]=Add(worldCenter,NativeWeaponMath::Transform(pose.basis,corner));
        bottom=std::min(bottom,corners[i].y);
    }
    const auto supportBelow=[&](Vec3 point,float depth,NativeReticleTrace::Contact& support){
        return NativeReticleTrace::TraceItem(player,item,Add(point,{0,.055f*units,0}),
            Subtract(point,{0,depth*units,0}),support)==NativeReticleTrace::SegmentResult::Hit&&support.normal.y>=.65f;
    };
    NativeReticleTrace::Contact support;
    bool supported=supportBelow({worldCenter.x,bottom,worldCenter.z},.30f,support);
    if(!supported){
        for(const auto& corner:corners){
            if(corner.y-bottom>.14f*units||!supportBelow(corner,.095f,support))continue;
            supported=true;
            break;
        }
    }
    if(!supported)return false;
    float lift=std::max(0.f,support.point.y+.006f*units-bottom);
    for(const auto& corner:corners){
        NativeReticleTrace::Contact edge;
        if(supportBelow(corner,.025f,edge))lift=std::max(lift,edge.point.y+.006f*units-corner.y);
    }
    if(lift>.09f*units)return false;
    // Keep native collision edges around the surface. A gentle release only
    // restores a pose whose footprint is clear of walls and raised borders.
    const float height=std::max(support.point.y+.025f*units,worldCenter.y+lift);
    for(const auto& corner:corners){
        NativeReticleTrace::Contact border;
        if(NativeReticleTrace::TraceItem(player,item,{worldCenter.x,height,worldCenter.z},
           {corner.x,height,corner.z},border)==NativeReticleTrace::SegmentResult::Hit&&
           std::fabs(border.normal.y)<.65f)return false;
    }
    pose.position.y+=lift;
    return true;
}
bool ClearReleaseOrigin(std::uintptr_t player,std::uintptr_t item,const CameraPose& pose){
    Vec3 centre,extent;
    if(!ItemBounds(item,centre,extent))return false;
    const auto transform=[&](Vec3 local){return Add(pose.position,NativeWeaponMath::Transform(pose.basis,local));};
    const auto middle=transform(centre);
    for(const auto axis:{Vec3{extent.x,0,0},Vec3{0,extent.y,0},Vec3{0,0,extent.z}}){
        if(Dot(axis,axis)<.01f)continue;
        NativeReticleTrace::Contact contact;
        if(NativeReticleTrace::TraceItem(player,item,transform(Subtract(centre,axis)),middle,contact)!=NativeReticleTrace::SegmentResult::Clear||
           NativeReticleTrace::TraceItem(player,item,middle,transform(Add(centre,axis)),contact)!=NativeReticleTrace::SegmentResult::Clear)return false;
    }
    return true;
}
bool RestoreReleaseBody(std::uintptr_t item,std::uintptr_t body,std::uintptr_t system,
                        const CameraPose& oldPose,const CameraPose& released){
    if(!releaseBodyCenter||!releaseBodyOffset)return false;
    unsigned count=0;
    std::uintptr_t particles=0;
    Vec3 center;
    std::array<PhysicsParticle,4> data{};
    if(!Read(system+0x39,count)||count!=data.size()||!Read(system+0x1F,particles)||!Read(particles,data)||
       !Read(body+0x83,center)||!Finite(center))return false;
    const float limit=4.f*settings.unitsPerMetre*settings.unitsPerMetre;
    if(DistanceSquared(center,oldPose.position)>limit)return false;
    const auto inverse=NativeWeaponMath::Inverse(oldPose.basis);
    const auto move=[&](Vec3 point){
        const auto local=NativeWeaponMath::Transform(inverse,Subtract(point,oldPose.position));
        return Add(released.position,NativeWeaponMath::Transform(released.basis,local));
    };
    for(auto& p:data){
        if(!Finite(p.current)||DistanceSquared(p.current,center)>limit||p.mass!=1.f)return false;
        p.collision=p.previous=p.current=move(p.current);
    }
    if(!WriteValue(particles,data))return false;
    reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(
        reinterpret_cast<void*>(item),&released.basis,&released.position);
    const auto movedCenter=move(center);
    using SetCenter=void(__thiscall*)(void*,const Vec3*);
    reinterpret_cast<SetCenter>(releaseBodyCenter)(reinterpret_cast<void*>(body),&movedCenter);
    reinterpret_cast<VoidFn>(releaseBodyOffset)(reinterpret_cast<void*>(body));
    return true;
}
void ThrowUpdates(std::uintptr_t player,bool active) {
    using FindFn=std::uintptr_t(__thiscall*)(void*,const char*);
    using VelocityFn=void(__thiscall*)(void*,const VelocityPayload*);
    const DWORD now=GetTickCount();
    if(!pendingThrows[0].item.reference&&!pendingThrows[1].item.reference&&
       std::none_of(flights.begin(),flights.end(),[](const auto& flight){return flight.reference!=0;}))return;
    std::uintptr_t system=0;
    float frameSeconds=0;
    if(!Read(NativeProfile::Address(image,0x393DDC),system)||!system||!Read(system+0x2C,frameSeconds)||
       !std::isfinite(frameSeconds)||frameSeconds<=0.f)frameSeconds=.018f;
    const float physicsStep=std::clamp(frameSeconds,.002f,.035f);
    ObserveFlights(player,active,now,physicsStep);
    for(auto& pending:pendingThrows) {
        if(!pending.item.reference)continue;
        if(!active||!Fresh(now,pending.tick,150)||Resolve(pending.item.reference)!=pending.item.object||
           Contains(player,pending.item.reference)){pending={};continue;}
        std::uint32_t owner=1;std::uintptr_t body=0,table=0,bodyOwner=0,particles=0;
        if(!Read(pending.item.object+0x50,owner)){pending={};continue;}
        if(owner)continue;
        body=reinterpret_cast<FindFn>(NativeProfile::Address(image,0x3F530))(reinterpret_cast<void*>(pending.item.object),"QRigidBody");
        if(!body)continue; // native drop can finish body initialization next tick
        if(!Read(body,table)||table!=NativeProfile::Address(image,0x320368)||!Read(body+4,bodyOwner)||bodyOwner!=pending.item.object){
            pending={};continue;
        }
        if(!Read(body+0x40,particles)||!particles)continue;
        CameraPose pose;VelocityPayload payload;
        if(!WorldPose(pending.item.object,pose)){pending={};continue;}
        const bool straightBlade=pending.blade;
        if(pending.restoreOrigin){
            if(RestoreReleaseBody(pending.item.object,body,particles,pose,pending.placement)){
                pose=pending.placement;
                if(pending.placing)++stats.surfaceReleases;
            }
        }
        // SetVelocity accepts the last particle position, not metres per
        // second. Use the engine update step so launches stay the same at
        // different render rates.
        const auto velocity=pending.velocity;
        if(ThrowPayload(pose,velocity,settings.unitsPerMetre,physicsStep,payload,straightBlade?Vec3{}:Scale(pending.spin,.55f))) {
            reinterpret_cast<VelocityFn>(NativeProfile::Address(image,0xE64C0))(reinterpret_cast<void*>(body),&payload);
            if(pending.thrown)++stats.throws;
            const bool damaging=pending.thrown&&throwDamageReady&&settings.throwHits;
            const bool audible=dropAudio.play&&FirearmType(pending.item.object);
            const bool catchable=!pending.placing;
            if(damaging||audible||catchable)for(auto& flight:flights)if(!flight.reference){
                flight={pending.item.reference,now,now,pending.item.object,pose.position,damaging,audible,catchable,
                        pose.position,tossAssistReady&&pending.thrown?body:0,straightBlade,
                         damaging?WitnessesOnRelease(player,pose.position):NativeAssaultWitness::Seen{}};
                break;
            }
        }
        pending={};
    }
}
bool Drop(std::uintptr_t player,int h,const ReleaseImpulse& impulse={}) {
    if(h<0||h>1)return false;
    const auto own=receipt[h];std::uint32_t before[2]{},after[2]{};
    const bool ammo=CarryingAmmo(player,own);
    if(!own.reference||!HandReferences(player,before)||
       (!ammo&&(before[h]!=own.reference||!Owned(player,own.reference,own.object)))){Reject(10);return false;}
    const bool shared=before[1-h]==own.reference;
    if(shared&&FirearmType(own.object)){Reject(10);return false;}
    CameraPose pose;
    // Capture before slipping: this is the renderer-matched native firing
    // root, including the verified left socket. No controller offsets.
    if(FirearmType(own.object))reinterpret_cast<RootFn>(NativeProfile::Address(image,0x73820))(reinterpret_cast<void*>(own.object),&pose.basis,&pose.position);
    else {
        if(!WorldPose(own.object,pose)){
            NativeHands::VisualTargets tracked;
            if(!Crate(own.object)||!NativeHands::GetVisualTargets(tracked)||tracked.player!=player||
               !tracked.active[h]||!ValidatePose(tracked.freePose[h],.05f)){Reject(11);return false;}
            pose=tracked.freePose[h];
        }
        NativeRig::VisualFrame solved;
        if(!ammo&&NativeRig::VisualSnapshot(solved)&&solved.player==player&&Fresh(GetTickCount(),solved.tick)&&solved.arm[h].active&&
           DistanceSquared(pose.position,solved.arm[h].wrist.position)>.0576f*settings.unitsPerMetre*settings.unitsPerMetre)
            pose.position=solved.arm[h].wrist.position;
    }
    if(!ValidatePose(pose,.05f)){Reject(11);return false;}
    if(!BeforeChange(player,own.object,static_cast<unsigned>(h))){Reject(28);return false;}
    // Native drop action 4856F0 follows Slip -> item State0 -> actor v414.
    // SetWorldPose preserves the captured world position across OwnerDraw off.
    if(!ammo){
        Slip(player,h);
        if(shared&&HandReferences(player,after)&&after[1-h]==own.reference)Slip(player,1-h);
    }
    const auto opposite=shared?0:before[1-h];
    const auto expected=ammo?before[h]:0;
    if(!HandReferences(player,after)||after[h]!=expected||after[1-h]!=opposite){Reject(12);return false;}
    receipt[h]={};
    if(shared)receipt[1-h]={};
    reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(reinterpret_cast<void*>(own.object),&pose.basis,&pose.position);
    SetState(own.object,0);
    // 483460 invokes SetOwner(0,worldParent,true), genuine inventory removal,
    // collision sweep and native QRigidBody creation. The extra bool is the
    // native drop parent policy; false matches the ordinary world-parent path.
    reinterpret_cast<DropFn>(NativeProfile::Address(image,0x83460))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(own.object),false);
    std::uint32_t owner=1;
    if(!HandReferences(player,after)||after[h]!=expected||after[1-h]!=opposite||Resolve(own.reference)!=own.object||
       !Read(own.object+0x50,owner)||owner||Contains(player,own.reference)){Reject(13);return false;}
    if(ammo&&enablePickup){
        ShowItemGeometry(own.object);
        using Pickup=void(__thiscall*)(void*,bool);
        reinterpret_cast<Pickup>(enablePickup)(reinterpret_cast<void*>(own.object),true);
    }
    auto placement=pose;
    const bool placing=!impulse.thrown&&SurfaceReleasePose(player,own.object,placement);
    bool blade=false;
    const bool throwingBlade=impulse.thrown&&!FirearmType(own.object)&&PhysicalTool(HeldItemType(own.object))==ToolKind::Blade;
    if(throwingBlade){
        Vec3 centre,extent;
        if(ItemBounds(own.object,centre,extent)){
            NativeHands::VisualTargets hands;
            Vec3 gripCentre{};
            if(NativeHands::GetVisualTargets(hands)&&hands.player==player&&hands.active[h])
                gripCentre=NativeWeaponMath::Transform(NativeWeaponMath::Inverse(pose.basis),
                    Subtract(hands.freePose[h].position,pose.position));
            const auto point=ToolTip(centre,extent,gripCentre);
            blade=AimThrownBlade(placement,Subtract(point,centre),impulse.velocity);
        }else blade=AimThrownBlade(placement,{0,0,1},impulse.velocity);
    }
    bool restoreOrigin=placing||ClearReleaseOrigin(player,own.object,placement);
    if(!restoreOrigin&&blade){
        placement=pose;
        restoreOrigin=ClearReleaseOrigin(player,own.object,placement);
    }
    AddCandidate(own.object,false);
    nextHover=0;
    const DWORD now=GetTickCount();
    // Native Drop supplies a fixed impulse. Replace it with the captured
    // gesture or zero before the next physics step.
    pendingThrows[h]={own,impulse.velocity,impulse.spin,now,impulse.thrown,placing,restoreOrigin,blade,placement};
    RecordHistory("world.release",impulse.thrown?"throw":placing?"place":"drop",h,own);
    if(!ammo)NotifyLevelDrop(player,own);
    ++stats.drops[h];return true;
}
bool StowAmmo(std::uintptr_t player,int hand){
    const auto box=receipt[hand];
    const auto inventory=Inventory(player),type=AmmoBoxType(box.object);
    const auto actorRef=Reference(player);
    std::uintptr_t root=0;
    std::uint32_t rounds=0;
    if(!CarryingAmmo(player,box)||!inventory||!type||!actorRef||!Read(Database()+0xAD8,root)||!root||
       !Read(box.object+0x6F,rounds)||rounds>1000000)return false;
    const auto setOwner=reinterpret_cast<OwnerFn>(NativeProfile::Address(image,0x73C20));
    setOwner(reinterpret_cast<void*>(box.object),0,reinterpret_cast<void*>(root),false);
    // Use the native inventory insertion so identical calibres merge and
    // a previously unowned calibre receives its own reserve entry.
    const auto supply=reinterpret_cast<AddFn>(NativeProfile::Address(image,0xA13D0))(
        reinterpret_cast<void*>(inventory),box.reference);
    const auto supplyRef=Reference(supply);
    if(supplyRef&&AmmoBoxType(supply)==type&&PlayerOwns(player,supplyRef,supply)&&Contains(player,supplyRef)){
        StoreGeometry(supply);
        receipt[hand]={};
        RecordHistory("ammo.stow","added to reserve",hand,box,supplyRef,0,0,static_cast<int>(rounds));
        NotifyLevelPickup(player,{supplyRef,supply});
        return true;
    }
    if(Resolve(box.reference)==box.object){
        if(Contains(player,box.reference))return false;
        setOwner(reinterpret_cast<void*>(box.object),actorRef,reinterpret_cast<void*>(root),false);
    }
    return false;
}
bool Stow(std::uintptr_t player,int hand,bool shoulder=false){
    const auto own=receipt[hand];
    if(CarryingAmmo(player,own))return StowAmmo(player,hand);
    std::uint32_t held[2]{};
    if(!own.reference||!HandReferences(player,held)||held[hand]!=own.reference||
       !Owned(player,own.reference,own.object)||(!shoulder&&!CanStow(own.object)))return false;
    const bool shared=held[1-hand]==own.reference;
    if((shared&&PairedFirearm(own.object))||!BeforeChange(player,own.object,shared?1u:static_cast<unsigned>(hand)))return false;
    const auto opposite=shared?0:held[1-hand];
    Slip(player,hand);
    if(shared&&HandReferences(player,held)&&held[1-hand]==own.reference)Slip(player,1-hand);
    if(!HandReferences(player,held)||held[hand]||held[1-hand]!=opposite)return false;
    StoreGeometry(own.object);
    receipt[hand]={};
    if(interruptedHold[hand].reference==own.reference)interruptedHold[hand]={};
    if(shared)receipt[1-hand]={};
    if(!shoulder)RecordHistory("inventory.stow","wheel or native inventory",hand,own);
    return true;
}
int HolsterAt(const NativeHands::VisualTargets& targets,int hand,int latched){
    const Vec3 up{0.f,1.f,0.f};
    auto right=targets.headPose.basis.right;
    right.y=0;
    const float length=std::hypot(right.x,right.z);
    if(!std::isfinite(length)||length<.5f)return -1;
    right=Scale(right,1.f/length);
    const auto forward=Cross(right,up);
    const auto relative=Scale(Subtract(targets.freePose[hand].position,targets.headPose.position),1.f/settings.unitsPerMetre);
    const float side=Dot(relative,right);
    if(std::fabs(side)<.10f)return -1;
    const int slot=side>0.f?1:0;
    const float behind=-Dot(relative,forward);
    if(behind<(latched==slot?.025f:.065f))return -1;
    const float sideways=(std::fabs(side)-.31f)/.26f;
    const float vertical=(relative.y+.14f)/.30f;
    const float depth=(behind-.16f)/.35f;
    return sideways*sideways+vertical*vertical+depth*depth<(latched==slot?1.28f:1.f)?slot:-1;
}
bool RemoveNightvision(std::uintptr_t player,int hand,const Hands::TrackingFrame& tracking){
    unsigned char worn=0,optic=0;
    std::uint32_t held[2]{};
    if(!toggleNightvision||!Read(player+0x1373,worn)||worn!=1||!Read(player+0x13F7,optic)||optic||
       !HandReferences(player,held)||held[hand])return false;
    const auto& head=tracking.head;
    const auto& reach=tracking.hands[hand].pose;
    if(!NearFace(head.rotation,{head.position[0],head.position[1],head.position[2]},
                 {reach.position[0],reach.position[1],reach.position[2]}))return false;
    reinterpret_cast<VoidFn>(toggleNightvision)(reinterpret_cast<void*>(player));
    return Read(player+0x1373,worn)&&worn==0;
}
bool PlaceInShoulder(std::uintptr_t player,int hand,int slot,Receipt item,bool held,bool silent=false);
bool StowCompact(std::uintptr_t player,int hand,Receipt item,bool held,bool shoulder=false);
bool Holster(std::uintptr_t player,int hand,int slot=-1){
    slot=slot<0?hand:slot;
    if(!CarryingAmmo(player,receipt[hand]))return PlaceInShoulder(player,hand,slot,receipt[hand],true);
    if(!StowAmmo(player,hand))return false;
    if(settings.holsterSound)settings.holsterSound(true,static_cast<unsigned>(slot));
    return true;
}
bool StowFromWheel(std::uintptr_t player,int hand){
    const auto item=receipt[hand];
    if(CarryingAmmo(player,item))return StowAmmo(player,hand);
    if(drawnShoulder[hand].reference==item.reference&&drawnShoulder[hand].slot>=0)
        return PlaceInShoulder(player,hand,drawnShoulder[hand].slot,item,true,true);
    if(CanStow(item.object))return StowCompact(player,hand,item,true);
    const int slot=BulkyShoulderItem(hand).reference&&!BulkyShoulderItem(1-hand).reference?1-hand:hand;
    return PlaceInShoulder(player,hand,slot,item,true,true);
}
void UndoPickup(std::uintptr_t player,std::uintptr_t inventory,std::uint32_t ref,std::uintptr_t item,
                const CameraPose& original,std::uintptr_t originalParent) {
    if(Resolve(ref)!=item)return;
    std::uint32_t owner=0,held[2]{};
    if(!Read(item+0x50,owner)||!HandReferences(player,held)||held[0]==ref||held[1]==ref)return;
    if(owner&&Resolve(owner)==player) {
        SetItemOwner(item)(reinterpret_cast<void*>(item),0,reinterpret_cast<void*>(originalParent),true);
        if(!Read(item+0x50,owner))return;
    }
    if(owner)return; // native scripts/new owners retain their own lifecycle
    if(Contains(player,ref))reinterpret_cast<RemoveFn>(NativeProfile::Address(image,0xA1620))(reinterpret_cast<void*>(inventory),ref,true);
    reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(reinterpret_cast<void*>(item),&original.basis,&original.position);
}
bool RegisterWorldItem(std::uintptr_t player,std::uintptr_t inventory,std::uint32_t ref,std::uintptr_t item,
                       CameraPose& original,std::uintptr_t& parent) {
    if(!WorldItem(item,true)||Contains(player,ref)){Reject(21);return false;}
    std::uintptr_t geometry=0,parentGeometry=0;
    if(!WorldPose(item,original)||!Read(item+8,geometry)||!Read(geometry+0x50,parentGeometry)||
       (parentGeometry&&!Read(parentGeometry+0x54,parent))){Reject(26);return false;}
    const auto playerRef=Reference(player);
    const auto actorParent=reinterpret_cast<ParentFn>(NativeProfile::Address(image,0x40760))(reinterpret_cast<void*>(player));
    if(!playerRef||Resolve(playerRef)!=player||!actorParent){Reject(27);return false;}
    // The synchronous owner notification appends the reference once.
    SetItemOwner(item)(reinterpret_cast<void*>(item),playerRef,reinterpret_cast<void*>(actorParent),true);
    if(Owned(player,ref,item))return true;
    UndoPickup(player,inventory,ref,item,original,parent);
    Reject(22);return false;
}
void FinishWorldPickup(std::uint32_t ref,std::uintptr_t item){
    if(removeRigidBody){
        // Stock pickup removes this component when taking an item. Wait
        // until the hand transaction succeeds so rollback keeps its physics.
        using Remove=void(__thiscall*)(void*,const char*);
        reinterpret_cast<Remove>(removeRigidBody)(reinterpret_cast<void*>(item),"QRigidBody");
    }
    for(auto& flight:flights)if(flight.reference==ref&&flight.object==item)flight={};
}
void MoveAmmoBox(unsigned side,const CameraPose& wrist){
    if(!ValidatePose(wrist,.05f))return;
    const auto pose=PhysicalReload::World(wrist,NativeHandGeometry::AmmoMount(ammoGripShape[side],settings.unitsPerMetre));
    const auto position=Subtract(pose.position,NativeBody::Transform(pose.basis,ammoCentre[side]));
    reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(reinterpret_cast<void*>(receipt[side].object),&pose.basis,&position);
}
bool GrabAmmo(std::uintptr_t player,int hand,Receipt box,const CameraPose& wrist){
    const auto actorRef=Reference(player);
    std::uintptr_t root=0;
    Vec3 centre{},extent=Scale({.035f,.021f,.054f},settings.unitsPerMetre);
    Vec3 measuredCentre,measuredExtent;
    if(!removeRigidBody||!enablePickup||!actorRef||!Read(Database()+0xAD8,root)||!root||
       !AmmoBoxType(box.object)||!WorldItem(box.object,true)||Contains(player,box.reference)||
       !CanMove(player,box.object)||!ValidatePose(wrist,.05f))return false;
    if(ItemBounds(box.object,measuredCentre,measuredExtent,false)){
        centre=measuredCentre;
        extent=measuredExtent;
    }
    // Native IK hands consume ammo on attach. Move the box under the world
    // root until release, using the original reserve item for inventory.
    const auto setOwner=reinterpret_cast<OwnerFn>(NativeProfile::Address(image,0x73C20));
    setOwner(reinterpret_cast<void*>(box.object),actorRef,reinterpret_cast<void*>(root),false);
    if(!CarryingAmmo(player,box))return false;
    ShowItemGeometry(box.object);
    using Pickup=void(__thiscall*)(void*,bool);
    reinterpret_cast<Pickup>(enablePickup)(reinterpret_cast<void*>(box.object),false);
    FinishWorldPickup(box.reference,box.object);
    receipt[hand]=box;drawnShoulder[hand]={};ammoCentre[hand]=centre;
    ammoGripShape[hand]={Scale(extent,1.f/settings.unitsPerMetre)};
    MoveAmmoBox(static_cast<unsigned>(hand),wrist);
    ++stats.pickups[hand];
    RecordHistory("world.pickup","carrying ammunition",hand,box);
    return true;
}
bool EquipImpl(std::uintptr_t player,std::uint32_t ref,int h,bool pickup) {
    std::uint32_t before[2]{},after[2]{};const auto item=Resolve(ref);
    if(h<0||h>1||!Player(player)||!HandReferences(player,before)||before[h]||CarryingAmmo(player,receipt[h])||!IndependentItem(item)){Reject(20);return false;}
    const auto inventory=Inventory(player);if(!inventory){Reject(25);return false;}
    // Native delayed reloads retain ZIKHAND*, including its currently empty
    // slot. A fresh pickup/equip must not replace that action's future item.
    if(!CanMove(player,item)){Reject(28);return false;}
    const auto other=before[1-h];const bool transfer=other==ref;
    CameraPose worldBefore;std::uintptr_t worldParent=0;
    if(pickup){if(!RegisterWorldItem(player,inventory,ref,item,worldBefore,worldParent))return false;}
    else if(!Owned(player,ref,item)){Reject(23);return false;}
    if(transfer){
        if(!BeforeChange(player,item,static_cast<unsigned>(1-h))){Reject(28);return false;}
        Slip(player,1-h);
    }
    const auto previousReceipt=receipt[h];
    // Native equip can dispatch hand/AI queries reentrantly. Give those
    // queries the new receipt as soon as the verified real slot owns it.
    receipt[h]={ref,item};
    Attach(player,ref,h);
    if(!HandReferences(player,after)||after[h]!=ref||after[1-h]!=(transfer?0:other)||!Owned(player,ref,item)) {
        if(HandReferences(player,after)&&after[h]==ref)Slip(player,h);
        if(transfer&&HandReferences(player,after)&&!after[1-h]&&Owned(player,ref,item))Attach(player,ref,1-h);
        if(pickup)UndoPickup(player,inventory,ref,item,worldBefore,worldParent);
        receipt[h]=previousReceipt;
        ++stats.rollbacks;Reject(24);return false;
    }
    if(pickup)FinishWorldPickup(ref,item);
    SetState(item,2);SetState(item,0); // exact native pickup completion485040
    const int shoulder=AssignedShoulder({ref,item});
    if(shoulder>=0)UnassignShoulder({ref,item});
    for(auto& saved:scriptHolstered)if(SameItem(saved,{ref,item}))saved={};
    const auto origin=drawnShoulder[1-h];
    drawnShoulder[h]={ref,transfer&&origin.reference==ref?origin.slot:shoulder};
    if(transfer){receipt[1-h]={};drawnShoulder[1-h]={};++stats.transfers;}
    if(pickup)++stats.pickups[h];else ++stats.equips[h];
    RecordHistory(pickup?"world.pickup":shoulder>=0?"holster.draw":"inventory.draw",
                  transfer?"hand transfer":shoulder==0?"left shoulder":shoulder==1?"right shoulder":"item attached",h,{ref,item});
    if(pickup)NotifyLevelPickup(player,{ref,item});
    return true;
}

bool PickupWorldPair(std::uintptr_t player,std::uint32_t ref,int hand){
    std::uint32_t held[2]{};
    if(!pairReady||hand<0||hand>1||!Player(player)||!HandReferences(player,held)||held[hand]||
       CarryingAmmo(player,receipt[hand]))return false;
    const auto item=Resolve(ref),inventory=Inventory(player);
    if(!inventory||!PairedFirearm(item)||!CanMove(player,item))return false;
    CameraPose original;
    std::uintptr_t parent=0;
    if(!RegisterWorldItem(player,inventory,ref,item,original,parent))return false;
    std::uint32_t split[2]{};
    if(!SplitPair(player,ref,split,hand)){
        UndoPickup(player,inventory,ref,item,original,parent);
        return false;
    }
    if(Resolve(ref)==item)FinishWorldPickup(ref,item);
    ++stats.pickups[hand];
    const Receipt acquired{split[hand],Resolve(split[hand])};
    RecordHistory("world.pickup","one weapon from pair",hand,acquired);
    NotifyLevelPickup(player,acquired);
    return true;
}

bool TransferNearbyPillow(std::uintptr_t player,int hand,const NativeHands::VisualTargets& targets){
    const int other=1-hand;
    std::uint32_t held[2]{};
    if(!targets.active[other]||!HandReferences(player,held)||held[hand]||!Pillow(Resolve(held[other])))return false;
    const auto item=Resolve(held[other]);
    const auto units=settings.unitsPerMetre;
    const auto& handPose=targets.freePose[hand];
    const auto palm=Add(handPose.position,Scale(handPose.basis.right,.055f*units));
    CameraPose pillowPose;
    Vec3 grasp,centre,extent;
    if(HeldToolPose(player,other,item,held[other],targets.pose[other],pillowPose,grasp)&&ItemBounds(item,centre,extent,false)){
        const auto offset=NativeWeaponMath::Transform(NativeWeaponMath::Inverse(pillowPose.basis),Subtract(palm,pillowPose.position));
        const Vec3 nearest{std::clamp(offset.x,centre.x-extent.x,centre.x+extent.x),
                           std::clamp(offset.y,centre.y-extent.y,centre.y+extent.y),
                           std::clamp(offset.z,centre.z-extent.z,centre.z+extent.z)};
        if(DistanceSquared(offset,nearest)>.01f*units*units)return false;
    }else if(DistanceSquared(palm,targets.pose[other].position)>.0484f*units*units)return false;
    if(!EquipImpl(player,held[other],hand,false))return false;
    pendingDrop[other]={};pendingDraw[other]={};motion[other]={};wheelDraw[other]=0;
    return true;
}

bool WeaponWithinHandoffReach(std::uintptr_t player,int donor,const NativeHands::VisualTargets& targets,
                              const NativeTwoHand::Stats& support){
    const int receiver=1-donor;
    const auto item=receipt[donor];
    std::uint32_t held[2]{};
    if(!item.reference||!FirearmType(item.object)||!targets.active[donor]||!targets.active[receiver]||
       !HandReferences(player,held)||held[donor]!=item.reference||held[receiver]||receipt[receiver].reference||
       pendingDraw[receiver].reference||bodyHolds[receiver].reference||
       NativeReload::OwnsGrip(player,receiver)||NativeReload::SparePocketFocus(player,receiver))return false;
    if(support.player==player&&support.weapon==item.object&&support.supportHand==receiver&&support.active)return true;

    const auto& wrist=targets.freePose[receiver];
    if(!ValidatePose(wrist,.05f)||!ValidatePose(targets.pose[donor],.05f))return false;
    const float units=settings.unitsPerMetre;
    const auto palm=Add(wrist.position,Scale(wrist.basis.right,.055f*units));
    if(DistanceSquared(palm,targets.pose[donor].position)<=.0484f*units*units)return true;
    Vec3 centre,extent;
    if(!ItemBounds(item.object,centre,extent,false))return false;
    CameraPose model;
    reinterpret_cast<RootFn>(NativeProfile::Address(image,0x73820))(
        reinterpret_cast<void*>(item.object),&model.basis,&model.position);
    return ValidatePose(model,.05f)&&
           DistanceSquared(palm,ClosestOnPickupBounds(palm,model,centre,extent))<=.0144f*units*units;
}

bool TryWeaponHandoff(std::uintptr_t player,int donor,const NativeHands::VisualTargets& targets,
                      const Hands::TrackingFrame& controls,const NativeTwoHand::Stats& support,DWORD now){
    const int receiver=1-donor;
    const auto& hand=controls.hands[receiver];
    const auto& grip=gripState[receiver];
    // Resolve either hand order, including a receiving Grip pressed on this update.
    const bool receiving=grip.player==player&&hand.inputValid&&Hands::Fresh(hand.pose,now)&&
        std::isfinite(hand.grip)&&hand.grip<=1.f&&
        (grip.held?hand.grip>.25f:grip.armed&&hand.grip>=.65f);
    if(!receiving||!WeaponWithinHandoffReach(player,donor,targets,support)||
       !EquipImpl(player,receipt[donor].reference,receiver,false))return false;

    gripState[receiver]={player,false,true};
    pendingDrop[receiver]={};
    pendingDraw[donor]={};
    motion[donor]=motion[receiver]={};
    wheelDraw[donor]=wheelDraw[receiver]=0;
    return true;
}

bool HookOrSyringe(std::uintptr_t item) {
    const auto read=[](auto at,auto& value){return Read(at,value);};
    return NativeReference::ItemTemplateIs(item,"CC_MeatHook_01",read,Resolve)||
        NativeReference::ItemTemplateIs(item,"CC_Syringe_01",read,Resolve);
}
void FinishUsedSyringe(std::uintptr_t player,bool gameplay) {
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uintptr_t manager=0,action=0;
    if(Read(player+0x22D,manager)&&Read(manager,action)&&
       NativeCameraOwned::CaptureInjection(image,player,action,read).kind==NativeCameraOwned::WorldAction::Finisher){
        usedSyringe=true;
        return;
    }
    if(!gameplay||!usedSyringe)return;
    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return;
    const auto syringe=Resolve(held[1]);
    if(NativeReference::ItemTemplateIs(syringe,"CC_Syringe_01",read,Resolve)&&Owned(player,held[1],syringe)){
        // Stock completion can refill the same item or remove the last dose.
        // Respect its reserve transaction and retire the visible syringe.
        receipt[1]={held[1],syringe};
        if(!Stow(player,1))return;
    }
    const auto& interrupted=interruptedHold[1];
    if(NativeReference::ItemTemplateIs(interrupted.object,"CC_Syringe_01",read,Resolve))
        interruptedHold[1]={};
    usedSyringe=false;
}

void RememberInterruptedItems(std::uintptr_t player){
    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return;
    for(unsigned hand=0;hand<2;++hand){
        const Receipt saved=held[hand]?Receipt{held[hand],Resolve(held[hand])}:receipt[hand];
        if(!interruptedHold[hand].reference&&(hand||saved.reference!=held[1])&&
           IndependentItem(saved.object)&&Owned(player,saved.reference,saved.object))
            interruptedHold[hand]=saved;
        pendingDrop[hand]={};pendingDraw[hand]={};motion[hand]={};wheelDraw[hand]=0;scopedHold[hand]={};
    }
}

bool ResumeHeldItem(std::uintptr_t player,int hand,float grip){
    const auto saved=interruptedHold[hand];
    if(!saved.reference)return false;
    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return true;
    if(!Owned(player,saved.reference,saved.object)||(held[1-hand]==saved.reference&&(!hand||held[hand]!=saved.reference))||
       (held[hand]&&held[hand]!=saved.reference)){
        interruptedHold[hand]={};return false;
    }
    if(!std::isfinite(grip)||grip<0.f||grip>1.f||!CanMove(player,saved.object))return true;
    const bool keep=grip>.25f;
    if(held[hand])receipt[hand]=saved;
    if(keep){
        if(!held[hand]&&!EquipImpl(player,saved.reference,hand,false))return true;
    }else{
        const auto origin=drawnShoulder[hand];
        const int slot=origin.reference==saved.reference&&origin.slot>=0?origin.slot:hand;
        if(!PlaceInShoulder(player,hand,slot,saved,held[hand]!=0))return true;
        if(AssignedShoulder(saved)==slot)scriptHolstered[slot]=saved;
    }
    gripState[hand]={player,!keep,keep};
    pendingDrop[hand]={};wheelDraw[hand]=0;motion[hand]={};
    interruptedHold[hand]={};
    return true;
}

bool RecoverScriptHolster(std::uintptr_t player,int shoulder){
    auto& saved=scriptHolstered[shoulder];
    if(!saved.reference)return false;
    if(!Owned(player,saved.reference,saved.object)){saved={};return false;}
    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return false;
    const int hand=held[shoulder]==saved.reference?shoulder:held[1-shoulder]==saved.reference?1-shoulder:-1;
    if(hand<0)return false;
    // The native unlock queues its weapon draw after returning to gameplay.
    // A real VR draw clears this receipt in EquipImpl.
    receipt[hand]=saved;
    if(PlaceInShoulder(player,hand,shoulder,saved,true,true)){
        gripState[hand]={player};pendingDrop[hand]={};motion[hand]={};wheelDraw[hand]=0;
        RecordHistory("holster.restore","native redraw after action",hand,saved,0,0,shoulder);
    }
    return true;
}

bool EquipFromWheel(std::uintptr_t player,std::uint32_t ref,int hand,bool fromWheel=true) {
    auto item=Resolve(ref);
    if(hand<0||hand>1||CarryingAmmo(player,receipt[hand])||AmmoBoxType(item)||!PlayerOwns(player,ref,item)||!Contains(player,ref))return false;
    if(fromWheel&&ShoulderRequired(item)&&AssignedShoulder({ref,item})<0)return false;
    std::uint32_t before[2]{};
    if(!HandReferences(player,before)||before[1-hand]==ref)return false;
    std::uintptr_t activePair=0;
    if(Read(player+0x13D6,activePair)&&activePair&&activePair!=item){
        std::uint32_t split[2]{};
        if(!SplitPair(player,Reference(activePair),split)||!HandReferences(player,before)||before[1-hand]==ref)return false;
    }
    if(!IndependentItem(item)){
        std::uint32_t split[2]{};
        if(SplitPair(player,ref,split)){
            ref=split[hand]==before[1-hand]?split[1-hand]:split[hand];item=Resolve(ref);
            if(!ref||ref==before[1-hand])return false;
        }else{
            // A paired pickup may need another frame to finish splitting.
            // Entering native draw here would clear unrelated held items.
            if(FirearmType(item)||!hand||!wheelReady||before[1-hand])return false;
            using Select=void(__thiscall*)(void*,std::uint32_t);
            reinterpret_cast<Select>(NativeProfile::Address(image,0x12AA90))(reinterpret_cast<void*>(player),ref);
            if(HeldItemType(item))pendingDraw[hand]={ref,GetTickCount(),fromWheel};
            return true;
        }
    }
    if(before[hand]==ref){receipt[hand]={ref,item};return true;}
    const auto previous=Resolve(before[hand]);
    int borrowedShoulder=-1;
    if(before[hand]){
        if(!CanStow(previous))borrowedShoulder=AssignedShoulder({ref,item});
        const bool mayStore=CanStow(previous)||borrowedShoulder>=0;
        if(!Owned(player,before[hand],previous)||!mayStore||!CanMove(player,item)||
           !BeforeChange(player,previous,static_cast<unsigned>(hand)))return false;
        Slip(player,hand);
    }
    if(EquipImpl(player,ref,hand,false)){
        if(previous){
            StoreGeometry(previous);
            if(borrowedShoulder>=0)AssignShoulder(borrowedShoulder,{before[hand],previous});
            else StowCompact(player,hand,{before[hand],previous},false);
        }
        return true;
    }
    std::uint32_t after[2]{};
    if(previous&&HandReferences(player,after)&&!after[hand]&&Owned(player,before[hand],previous))Attach(player,before[hand],hand);
    return false;
}

void ClearWheel(){
    NativeInventoryView::Close();NativeInventoryView::ResetPresentation();
    wheel={};wheelScroll.Reset();excludedFromWheel={};
}

struct FirearmEntry {
    Receipt item;
    std::uintptr_t type=0;
    unsigned copies=1,priority=0;
    char family[64]{};
};

using FindReserve=std::uintptr_t(__thiscall*)(void*,void*);
Receipt CreateReserve(std::uintptr_t player,std::uintptr_t inventory,std::uintptr_t weapon){
    if(!equipmentFindReserve)return {};
    const auto find=reinterpret_cast<FindReserve>(equipmentFindReserve);
    auto* actor=reinterpret_cast<void*>(player);
    auto* item=reinterpret_cast<void*>(weapon);
    if(find(actor,item))return {};
    const auto type=FirearmType(weapon);
    std::uintptr_t table=0,method=0;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!Class(type,0x1007D3,read)||!Read(type,table)||!Read(table+0x244,method)||
       method!=NativeProfile::Address(image,0x754C0))return {};
    using AmmoTypeFn=std::uintptr_t(__thiscall*)(void*,unsigned);
    const auto blueprint=reinterpret_cast<AmmoTypeFn>(method)(reinterpret_cast<void*>(type),0);
    if(!Class(blueprint,0x1007D5,read))return {};
    const auto ref=Reference(blueprint);
    if(!ref||Resolve(ref)!=blueprint)return {};
    // The stock inventory creates an AmmoItem from its weapon's ammo type
    // when this caliber has never been picked up.
    const auto ammo=reinterpret_cast<AddFn>(NativeProfile::Address(image,0xA13D0))(
        reinterpret_cast<void*>(inventory),ref);
    const auto ammoRef=Reference(ammo);
    if(!Class(ammo,0x1007D8,read)||!PlayerOwns(player,ammoRef,ammo)||!Contains(player,ammoRef))return {};
    if(find(actor,item)!=ammo){
        reinterpret_cast<RemoveFn>(NativeProfile::Address(image,0xA1620))(
            reinterpret_cast<void*>(inventory),ammoRef,true);
        return {};
    }
    return {ammoRef,ammo};
}

using SetReserveFn=void(__thiscall*)(void*,void*,int);
void UndoReserveCredit(std::uintptr_t player,std::uintptr_t weapon,const ReserveCredit& credit){
    reinterpret_cast<SetReserveFn>(equipmentSetReserve)(reinterpret_cast<void*>(player),
        reinterpret_cast<void*>(weapon),credit.previous);
    if(credit.created.reference)
        reinterpret_cast<RemoveFn>(NativeProfile::Address(image,0xA1620))(
            reinterpret_cast<void*>(Inventory(player)),credit.created.reference,true);
}
bool CreditReserve(std::uintptr_t player,std::uintptr_t weapon,int rounds,ReserveCredit& credit){
    constexpr int maximumReserve=1000000;
    if(rounds<=0||rounds>maximumReserve||!equipmentReserve||!equipmentSetReserve)return false;
    using Ammo=std::int32_t(__thiscall*)(void*,void*);
    const auto get=reinterpret_cast<Ammo>(equipmentReserve);
    const auto set=reinterpret_cast<SetReserveFn>(equipmentSetReserve);
    const auto find=reinterpret_cast<FindReserve>(equipmentFindReserve);
    auto* actor=reinterpret_cast<void*>(player);
    auto* item=reinterpret_cast<void*>(weapon);
    auto supply=find?find(actor,item):0;
    if(supply){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        if(!Class(supply,0x1007D8,read)||!PlayerOwns(player,Reference(supply),supply)||
           !Read(supply+0x6F,credit.previous))return false;
    }else if(find){
        credit.created=CreateReserve(player,Inventory(player),weapon);
        if(!credit.created.reference)return false;
        supply=credit.created.object;
    }else credit.previous=get(actor,item);
    if(credit.previous<0||credit.previous>maximumReserve-rounds)return false;
    const auto total=credit.previous+rounds;
    set(actor,item,total);
    int stored=0;
    if(supply?Read(supply+0x6F,stored)&&stored==total:get(actor,item)==total)return true;
    UndoReserveCredit(player,weapon,credit);
    return false;
}

bool RetireExtraFirearm(std::uintptr_t player,std::uintptr_t inventory,std::uintptr_t root,
                        Receipt item,Receipt retained){
    if(!root||!Owned(player,item.reference,item.object)||!Owned(player,retained.reference,retained.object)||
       !CanMove(player,item.object))return false;
    std::uint32_t held[2]{};
    int loaded=0;
    if(!HandReferences(player,held)||held[0]==item.reference||held[1]==item.reference||
       !Read(item.object+0x83,loaded)||loaded<0)return false;
    ReserveCredit credit;
    if(loaded&&!CreditReserve(player,retained.object,loaded,credit))return false;
    const auto remove=reinterpret_cast<RemoveFn>(NativeProfile::Address(image,0xA1620));
    remove(reinterpret_cast<void*>(inventory),item.reference,true);
    if(Contains(player,item.reference)){
        if(loaded)UndoReserveCredit(player,retained.object,credit);
        return false;
    }
    if(Resolve(item.reference)==item.object){
        if(PlayerOwns(player,item.reference,item.object))
            reinterpret_cast<OwnerFn>(NativeProfile::Address(image,0x73C20))(
                reinterpret_cast<void*>(item.object),0,reinterpret_cast<void*>(root),false);
        StoreGeometry(item.object);
    }
    return true;
}

bool SameFirearm(std::uintptr_t a,std::uintptr_t b){
    const auto first=FirearmType(a),second=FirearmType(b);
    if(!first||!second)return false;
    if(first==second)return true;
    char firstKey[64]{},secondKey[64]{};
    return FirearmFamily(first,firstKey)&&FirearmFamily(second,secondKey)&&!std::strcmp(firstKey,secondKey);
}

bool DropStoredShoulder(std::uintptr_t player,int slot,Receipt item){
    std::uint32_t hands[2]{};
    CameraPose pose;
    if(!HandReferences(player,hands)||hands[0]==item.reference||hands[1]==item.reference||
       !Owned(player,item.reference,item.object)||!CanMove(player,item.object)||
       !NativeBody::WorldRoot(player,[](auto at,auto& value){return Read(at,value);},pose))return false;
    const auto units=settings.unitsPerMetre;
    pose.position=Add(pose.position,Scale(pose.basis.right,(slot?.28f:-.28f)*units));
    pose.position=Add(pose.position,Scale(pose.basis.forward,.18f*units));
    pose.position.y+=.85f*units;
    reinterpret_cast<SetRootFn>(NativeProfile::Address(image,0x3EB90))(reinterpret_cast<void*>(item.object),&pose.basis,&pose.position);
    SetState(item.object,0);
    reinterpret_cast<DropFn>(NativeProfile::Address(image,0x83460))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(item.object),false);
    std::uint32_t owner=1;
    if(Resolve(item.reference)!=item.object||!Read(item.object+0x50,owner)||owner||Contains(player,item.reference)){
        if(Owned(player,item.reference,item.object))StoreGeometry(item.object);
        return false;
    }
    ShowItemGeometry(item.object);
    UnassignShoulder(item);
    if(!pendingThrows[slot].item.reference)
        pendingThrows[slot]={item,{},{},GetTickCount(),false,false,ClearReleaseOrigin(player,item.object,pose),false,pose};
    AddCandidate(item.object,false);
    nextHover=0;
    RecordHistory("world.release","shoulder replaced",slot,item);
    NotifyLevelDrop(player,item);
    ++stats.drops[slot];
    return true;
}

bool StowCompact(std::uintptr_t player,int hand,Receipt item,bool held,bool shoulder){
    if(!Owned(player,item.reference,item.object)||!CanStow(item.object))return false;
    if(!FirearmType(item.object)){
        if(held)return Stow(player,hand,shoulder);
        StoreGeometry(item.object);
        return true;
    }
    std::uint32_t hands[2]{};
    if(!HandReferences(player,hands))return false;
    const auto inventory=Inventory(player);
    Receipt retained;
    unsigned copies=0,matchedCount=0;
    std::array<std::uint32_t,2> matched{};
    if(!InventoryItems(inventory,[](auto at,auto& value){return Read(at,value);},[&](std::uint32_t ref){
        if(copies>=2||ref==item.reference||ref==hands[0]||ref==hands[1]||
           ref==pendingDraw[0].reference||ref==pendingDraw[1].reference||
           std::find(matched.begin(),matched.end(),ref)!=matched.end())return true;
        const auto gun=Resolve(ref);
        if(!PlayerOwns(player,ref,gun)||!SameFirearm(item.object,gun)||ShoulderRequired(gun))return true;
        matched[matchedCount++]=ref;
        copies+=PairedFirearm(gun)?2u:1u;
        if(!retained.reference)retained={ref,gun};
        return true;
    }))return false;
    const auto origin=drawnShoulder[hand];
    if(held&&!Stow(player,hand,shoulder))return false;
    if(copies<2){
        if(!held)StoreGeometry(item.object);
        return true;
    }
    std::uintptr_t root=0;
    Read(Database()+0xAD8,root);
    if(!RetireExtraFirearm(player,inventory,root,item,retained)){
        if(held&&EquipImpl(player,item.reference,hand,false))drawnShoulder[hand]=origin;
        return false;
    }
    UnassignShoulder(item);
    RecordHistory("inventory.merge","ammunition",hand,item,retained.reference);
    return true;
}

bool PlaceInShoulder(std::uintptr_t player,int hand,int slot,Receipt item,bool held,bool silent){
    if(hand<0||hand>1||slot<0||slot>1||!Owned(player,item.reference,item.object))return false;
    std::uint32_t hands[2]{};
    if(!HandReferences(player,hands)||(held?hands[hand]!=item.reference:
       (hands[0]==item.reference||hands[1]==item.reference)))return false;
    PruneShoulders(player,hands);
    if(!held&&AssignedShoulder(item)==slot)return true;
    if(!ShoulderRequired(item.object)){
        if(!StowCompact(player,hand,item,held,true))return false;
    }else{
        const auto prior=BulkyShoulderItem(slot);
        const bool merge=prior.reference&&SameFirearm(prior.object,item.object);
        const auto origin=drawnShoulder[hand];
        if(held&&!Stow(player,hand,true))return false;
        if(prior.reference){
            std::uintptr_t root=0;
            if(merge)Read(Database()+0xAD8,root);
            const bool replaced=merge?RetireExtraFirearm(player,Inventory(player),root,item,prior):DropStoredShoulder(player,slot,prior);
            if(!replaced){
                if(held&&EquipImpl(player,item.reference,hand,false))drawnShoulder[hand]=origin;
                return false;
            }
        }
        if(!held&&Owned(player,item.reference,item.object))StoreGeometry(item.object);
    }
    const bool stored=Owned(player,item.reference,item.object);
    if(stored&&IndependentItem(item.object))AssignShoulder(slot,item);
    RecordHistory("holster.store",stored?(FirearmType(item.object)?"weapon":"utility"):"merged ammunition",hand,item,0,0,slot);
    if(settings.holsterSound&&!silent)settings.holsterSound(true,static_cast<unsigned>(slot));
    return true;
}

bool ReconcileShoulders(std::uintptr_t player){
    std::uint32_t hands[2]{};
    if(!HandReferences(player,hands))return false;
    PruneShoulders(player,hands);
    std::vector<Receipt> outside;
    if(!InventoryItems(Inventory(player),[](auto at,auto& value){return Read(at,value);},[&](std::uint32_t reference){
        if(reference==hands[0]||reference==hands[1]||reference==pendingDraw[0].reference||reference==pendingDraw[1].reference)return true;
        const Receipt item{reference,Resolve(reference)};
        if(PlayerOwns(player,reference,item.object)&&AssignedShoulder(item)<0&&ShoulderRequired(item.object)&&IndependentItem(item.object)&&
           std::none_of(outside.begin(),outside.end(),[&](auto previous){return SameItem(previous,item);}))outside.push_back(item);
        return true;
    }))return false;
    bool reconciled=true;
    for(const auto item:outside){
        const int free=!BulkyShoulderItem(0).reference?0:!BulkyShoulderItem(1).reference?1:-1;
        if(free>=0){
            if(!PlaceInShoulder(player,free,free,item,false,true))reconciled=false;
        }else if(!DropStoredShoulder(player,0,item))reconciled=false;
    }
    return reconciled;
}

bool InventoryFirearms(std::uintptr_t player,std::vector<std::uint32_t>& allowed,
                       const std::array<std::uint32_t,2>& returned={}){
    const auto inventory=Inventory(player);
    std::uint32_t held[2]{};
    std::uintptr_t active=0,root=0;
    if(!HandReferences(player,held)||!Read(player+0x13D6,active))return false;
    PruneShoulders(player,held);
    Read(Database()+0xAD8,root);
    std::vector<FirearmEntry> guns;
    if(!InventoryItems(inventory,[](auto at,auto& value){return Read(at,value);},[&](std::uint32_t ref){
        const auto item=Resolve(ref),type=FirearmType(item);
        if(!type||!PlayerOwns(player,ref,item)||
           std::any_of(guns.begin(),guns.end(),[&](const auto& gun){return gun.item.reference==ref;}))return true;
        // Shoulder weapons appear in the same wheel and count toward the
        // two stored copies. Both physically held guns are independent.
        if(item==active||ref==held[0]||ref==held[1]||ref==pendingDraw[0].reference||
           ref==pendingDraw[1].reference)return true;
        if(ShoulderRequired(item)){
            if(AssignedShoulder({ref,item})>=0&&std::find(allowed.begin(),allowed.end(),ref)==allowed.end())allowed.push_back(ref);
            return true;
        }
        const unsigned copies=PairedFirearm(item)?2:1;
        const bool depositing=ref==returned[0]||ref==returned[1];
        const bool inShoulder=AssignedShoulder({ref,item})>=0;
        FirearmEntry entry{{ref,item},type,copies,inShoulder?3u:depositing?0u:copies};
        if(!FirearmFamily(type,entry.family))entry.family[0]=0;
        guns.push_back(entry);
        return true;
    }))return false;
    std::stable_sort(guns.begin(),guns.end(),[](const auto& a,const auto& b){return a.priority>b.priority;});

    std::vector<FirearmEntry> kept;
    for(const auto& gun:guns){
        unsigned stored=0;
        Receipt recipient;
        for(const auto& other:kept){
            if(gun.type!=other.type&&(!gun.family[0]||std::strcmp(gun.family,other.family)))continue;
            stored+=other.copies;
            if(!recipient.reference)recipient=other.item;
        }
        if(stored+gun.copies>2&&recipient.reference&&RetireExtraFirearm(player,inventory,root,gun.item,recipient))
            continue;
        kept.push_back(gun);
        allowed.push_back(gun.item.reference);
    }
    return true;
}

bool RebuildWheel(std::uintptr_t player,std::uint32_t selected=0,const std::array<std::uint32_t,2>& returned={}){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return false;
    const std::array<std::uint32_t,4> hidden{held[0],held[1],pendingDraw[0].reference,pendingDraw[1].reference};
    if(selected&&std::find(hidden.begin(),hidden.end(),selected)!=hidden.end()){
        // Keep the next visible neighbour when the highlighted item was drawn.
        selected=0;
        for(unsigned offset=1;offset<wheel.count;++offset){
            const auto next=wheel.items[(wheel.selected+offset)%wheel.count].reference;
            if(std::find(hidden.begin(),hidden.end(),next)==hidden.end()){
                selected=next;
                break;
            }
        }
    }
    NativeInventoryView::Close();
    std::vector<std::uint32_t> allowed;
    if(!InventoryFirearms(player,allowed,returned)||!NativeInventoryView::Open())return false;
    const auto visible=[&](std::uint32_t ref,std::uintptr_t item){
        if(ShoulderRequired(item))return AssignedShoulder({ref,item})>=0;
        return !AmmoBoxType(item)&&(!FirearmType(item)||std::find(allowed.begin(),allowed.end(),ref)!=allowed.end());
    };
    const bool populated=InventoryItems(Inventory(player),read,[&](std::uint32_t ref){
        const auto item=Resolve(ref),type=HeldItemType(item);
        if(type&&PlayerOwns(player,ref,item)&&visible(ref,item)&&std::find(hidden.begin(),hidden.end(),ref)==hidden.end())
            NativeInventoryView::AddMissing(ref,type);
        return true;
    });
    const auto caption=[&](std::uintptr_t item,char (&name)[64]){
        const auto type=FirearmType(item);
        return type&&OneHandItem(item)&&NativeInventoryView::ItemCaption(Database(),type,name,true);
    };
    if(!populated||!NativeInventoryView::FilterHeld(hidden,Resolve,caption,visible)||
       !NativeInventoryView::ShowModels(selected)||!NativeInventoryView::Snapshot(wheel))return false;
    excludedFromWheel=hidden;
    return NativeInventoryView::Step(0);
}
void OpenWheel(std::uintptr_t player) {
    // Split aggregate instances before the stock widget takes its snapshot.
    // This keeps its model rows and Grip selections tied to the same refs.
    std::vector<std::uint32_t> pairs;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!InventoryItems(Inventory(player),read,[&](std::uint32_t ref){
        if(PairedFirearm(Resolve(ref)))pairs.push_back(ref);
        return true;
    }))return;
    for(const auto ref:pairs){std::uint32_t split[2]{};SplitPair(player,ref,split);}
    ReconcileShoulders(player);
    if(!RebuildWheel(player))ClearWheel();
}

void UpdateWheel(std::uintptr_t player,DWORD now,bool usable){
    AcquireSRWLockShared(&wheelLock);
    const auto request=wheelRequest;
    ReleaseSRWLockShared(&wheelLock);
    if(!usable||request.player!=player||!Fresh(GetTickCount(),request.tick,250)){
        if(wheel.open)ClearWheel();
        wheelRetry=0;
        return;
    }
    if(wheel.open||(wheelRetry&&static_cast<LONG>(now-wheelRetry)<0))return;
    OpenWheel(player);
    wheelRetry=now+180;
}
void ResetPickupFocus(){
    nextHover=0;pickupPlayer=0;nearHand[0]=nearHand[1]={};pickupPress[0]=pickupPress[1]=false;pickupHint={};
}
void ResetWalk(){depth=0;walkCount=0;nextScan=0;candidateCount=candidateCursor=0;strikeActorCount=strikeActorCursor=0;
    sceneRoot=0;assaultArbiter=0;arbiterRetry=0;ResetPickupFocus();
}
bool BeginNode(std::uintptr_t entity,Walk& node) {
    static_assert(sizeof(std::uintptr_t)==4,"native scene graph layout");
    std::array<std::uint32_t,2> links{};
    if(!entity||!Read(entity+0x3C,links)||links[0]>8192)return false;
    node={0,links[1],links[0]};
    if(!node.remaining||!node.next)return true;
    std::uintptr_t owner=0;
    return Read(entity+8,node.geometry)&&node.geometry&&
           Read(node.geometry+0x54,owner)&&owner==entity;
}
void AddCandidate(std::uintptr_t object,bool body) {
    const auto ref=Reference(object);if(!ref||Resolve(ref)!=object)return;
    for(unsigned i=0;i<candidateCount;++i)if(candidates[i].reference==ref)return;
    const unsigned index=candidateCount<std::size(candidates)?candidateCount++:candidateCursor++%std::size(candidates);
    candidates[index]={ref,body,!body&&ContainerUse(object)==NativeInteractions::ContainerAction::UnpackRifle,
                       !body&&(AmmoBoxType(object)||MissionCredential(object))};
    bodyPreviews[index]={};
}
NativePerf::Metric scanTime;
void Scan(std::uintptr_t player,DWORD now) {
    NativePerf::Measure measure(scanTime);
    const auto db=Database();std::uintptr_t root=0;
    if(!db||!Read(db+0xAD8,root)||!root){ResetWalk();return;}
    if(root!=sceneRoot){ResetWalk();sceneRoot=root;}
    if(!depth) {
        if(nextScan&&static_cast<LONG>(now-nextScan)<0)return;
        if(!BeginNode(root,walk[0]))return;
        depth=1;walkCount=0;++stats.candidateScans;
    }
    ScanClasses classes;
    const auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    for(unsigned budget=0;depth&&budget<128;++budget) {
        auto& frame=walk[depth-1];
        if(!frame.remaining||!frame.next){--depth;continue;}
        const auto geometry=frame.next;
        std::array<std::uintptr_t,5> links{};
        --frame.remaining;
        if(!Read(geometry+0x50,links)||links[0]!=frame.geometry||!links[1]||links[4]==geometry){
            --depth;continue;
        }
        const auto child=links[1];
        frame.next=links[4];
        if(++walkCount>16384){depth=0;break;}
        if(child!=player) {
            const unsigned roles=classes.Classify(child,read);
            if((roles&ScanItem)&&WorldItem(child,false))AddCandidate(child,false);
            else if((settings.bodyDragging||throwDamageReady||settings.handContacts)&&(roles&ScanActor)&&
                    (!(roles&ScanUnverified)||Class(child,0x2003E9,read))) {
                if(CanGripBody(child)){
                    if(settings.bodyDragging)AddCandidate(child,true);
                    ReleaseBodyItems(child,ScriptedOrtmeyerCorpse(child));
                }else if(ScriptedOrtmeyerCorpse(child))ReleaseBodyItems(child,true);
                if(throwDamageReady||settings.handContacts){
                    const auto ref=Reference(child);
                    const auto end=strikeActors.begin()+strikeActorCount;
                    if(ref&&std::find(strikeActors.begin(),end,ref)==end){
                        if(strikeActorCount<strikeActors.size())strikeActors[strikeActorCount++]=ref;
                        else strikeActors[strikeActorCursor++%strikeActors.size()]=ref;
                    }
                }
            }
        }
        if(depth<64&&BeginNode(child,walk[depth]))++depth;
    }
    if(!depth)nextScan=now+1000;
    stats.candidates=candidateCount;
}
void SleepingBodyLimbs(std::uintptr_t actor,const CameraPose& root,BodyPreview& preview){
    const auto units=settings.unitsPerMetre;
    std::uintptr_t table=0,getBone=0,modifier=0,geometry=0,engine=0,render=0,resources=0;
    unsigned count=0,primitive=0,lookup=0;
    if(!Read(actor,table)||!Read(table+0x2B0,getBone)||getBone!=NativeProfile::Address(image,0x70490)||
       !Read(actor+0x74,modifier)||!Read(modifier+0xD,count)||!count||count>96||
       !Read(actor+8,geometry)||!Read(geometry+0x68,primitive)||!primitive||
       !Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0x18AE,render)||
       !Read(render+0x20,resources)||!resources||!Read(resources+primitive+0x8C,lookup)||!lookup)return;
    // These are the four semantic bone IDs used to initialise particles
    // 10, 11, 14 and 15 in the stock ragdoll. The actual skeleton indices
    // depend on the costume and come from the primitive's lookup table.
    constexpr unsigned stockLimbBones[]{0x15,0x11,0x09,0x05};
    for(unsigned i=0;i<std::size(stockLimbBones);++i){
        std::uint8_t index=0xff;
        Vec3 local;
        if(Read(resources+lookup+stockLimbBones[i],index)&&index<count&&
           reinterpret_cast<BoneFn>(getBone)(reinterpret_cast<void*>(actor),index,&local)&&
           Finite(local)&&Dot(local,local)<6.25f*units*units){
            preview.points[i]=Add(root.position,NativeBody::Transform(root.basis,local));
            preview.available|=1u<<i;
        }
    }
}
float BodyDistance(std::uintptr_t body,Vec3 palm,Vec3 aim,BodyPreview& saved,DWORD now){
    if(!CanGripBody(body))return INFINITY;
    BodyHold objects;
    float nearest=INFINITY;
    unsigned limb=0;
    Vec3 point;
    CameraPose root;
    const float units=settings.unitsPerMetre;
    if(!WorldPose(body,root))return INFINITY;
    unsigned char active=0;
    if(BodyObjects(body,objects)&&Read(objects.ragdoll+0x15,active)&&active){
        if(saved.actor!=body)saved={};
        saved.actor=body;saved.root=root.position;saved.available=0;saved.settled=false;
        NearestBodyLimb(objects,palm,aim,nearest,limb,point,&saved);
        for(unsigned i=0;i<saved.points.size();++i)if((saved.available&(1u<<i))&&
            DistanceSquared(saved.points[i],palm)<3.24f*units*units){
            SaveBodyPose(objects,saved,now);
            break;
        }
        return nearest;
    }

    if(DistanceSquared(root.position,palm)>12.25f*units*units)return INFINITY;
    std::uintptr_t scene=0;
    if(Read(Database()+0xAD8,scene)&&scene){
        const auto* recorded=RecordedBody({Reference(body),body},scene);
        if(recorded&&recorded->body.poseValid&&CurrentBodyPreview(recorded->body,body,root.position,now))
            saved=recorded->body;
    }
    if(!CurrentBodyPreview(saved,body,root.position,now))saved={};
    saved.actor=body;
    saved.root=root.position;
    if(!saved.poseValid||!saved.available){
        saved.available=0;
        SleepingBodyLimbs(body,root,saved);
    }
    for(unsigned i=0;i<saved.points.size();++i)if(saved.available&(1u<<i))
        nearest=std::min(nearest,LimbReach(saved.points[i],palm,aim));
    return nearest;
}
bool StartBody(std::uintptr_t player,std::uint32_t ref,int hand,Vec3 palm,DWORD now,Vec3 aim={},const BodyPreview* preview=nullptr){
    std::uint32_t items[2]{};
    const auto actor=Resolve(ref);
    if(hand<0||hand>1||!settings.bodyDragging||bodyHolds[hand].reference||!Player(player)||!CanGripBody(actor)||
       !HandReferences(player,items)||items[hand]||!Finite(palm)||!Finite(aim)){Reject(30);return false;}
    const auto& other=bodyHolds[1-hand];
    const bool sharedBody=other.actor==actor;
    BodyHold hold;
    unsigned char active=0;
    const bool wasActive=BodyObjects(actor,hold)&&Read(hold.ragdoll+0x15,active)&&active;
    CameraPose root;
    const bool restore=!wasActive&&!sharedBody&&preview&&preview->poseValid&&WorldPose(actor,root)&&
        CurrentBodyPreview(*preview,actor,root.position,now);
    const bool needsWake=!sharedBody&&!wasActive;
    const auto radius=settings.bodyGrabRadiusMetres*settings.unitsPerMetre;
    float distance=radius*radius;
    const auto fail=[&](const char* reason,bool undoWake){
        if(undoWake&&needsWake&&Resolve(ref)==actor)WakeRagdoll(actor,true);
        RecordHistory("body.grab.rejected",reason,hand,{},ref,other.reference);
        Reject(31);return false;
    };
    if(needsWake&&!WakeRagdoll(actor,false))return fail("no ragdoll available in native pool",false);
    if(Resolve(ref)!=actor||!BodyObjects(actor,hold))return fail("ragdoll unavailable",true);
    const bool restored=restore&&RestoreBodyPose(hold,*preview);
    const auto dragging=other.reference&&Resolve(other.reference)==other.actor?other.actor:0;
    if(!NearestBodyLimb(hold,palm,aim,distance,hold.limb,hold.target,nullptr,player,dragging)){
        if(!needsWake||!preview||restored)return fail("no reachable free limb",true);
        // A sleeping actor may have only its visual skeleton available.
        // Allow the small offset between the end bone and its constraint.
        const auto tolerance=radius+.09f*settings.unitsPerMetre;
        distance=tolerance*tolerance;
        if(!NearestBodyLimb(hold,palm,aim,distance,hold.limb,hold.target,nullptr,player,dragging))return fail("no reachable free limb",true);
    }
    if(!reinterpret_cast<BodyPin>(bodyPhysics.pin)(reinterpret_cast<void*>(hold.ragdoll),hold.limb,&hold.target))return fail("solver refused limb pin",true);
    hold.reference=ref;hold.offset=Subtract(hold.target,palm);hold.updated=now;
    bodyHolds[hand]=hold;++stats.bodyStarts;
    RecordHistory("body.grab",sharedBody?"second limb":"limb pinned",hand,{},ref,other.reference,hold.limb);
    return true;
}
bool RecoverBodyPin(BodyHold& held,Vec3 palm,DWORD now){
    if(!held.reference||Resolve(held.reference)!=held.actor||!CanGripBody(held.actor))return false;
    BodyHold current;
    if(!BodyObjects(held.actor,current)){
        std::uintptr_t modifier=0,ragdoll=0;
        if(!Read(held.actor+0x74,modifier)||!Read(modifier+0x28B,ragdoll)||ragdoll||
           !WakeRagdoll(held.actor,false)||
           Resolve(held.reference)!=held.actor||!BodyObjects(held.actor,current))return false;
    }
    unsigned assigned=0;
    Vec3 point;
    if(!Read(current.ragdoll+0x43+4*held.limb,assigned)||assigned||
       !reinterpret_cast<BodyPoint>(bodyPhysics.point)(reinterpret_cast<void*>(current.modifier),&point,held.limb)||
       !Finite(point)||DistanceSquared(held.target,point)>settings.unitsPerMetre*settings.unitsPerMetre||
       !reinterpret_cast<BodyPin>(bodyPhysics.pin)(reinterpret_cast<void*>(current.ragdoll),held.limb,&point))return false;
    held.modifier=current.modifier;held.ragdoll=current.ragdoll;
    held.target=point;held.offset=Subtract(point,palm);held.updated=now;
    return true;
}
void PullBody(std::uintptr_t player,unsigned hand,Vec3 palm,DWORD now,const CameraPose* head=nullptr){
    auto& bodyHold=bodyHolds[hand];
    if(!Finite(palm)||!BodyOwner(bodyHold.actor)||(!OwnBodyPin(bodyHold)&&!RecoverBodyPin(bodyHold,palm,now))){
        StopBody(player,hand);return;
    }
    const auto elapsed=std::min<DWORD>(now-bodyHold.updated,50);
    if(!elapsed)return;
    const auto units=settings.unitsPerMetre;
    unsigned char active=0;
    if((!Read(bodyHold.ragdoll+0x15,active)||!active)&&
       (!WakeRagdoll(bodyHold.actor,false)||(!OwnBodyPin(bodyHold)&&!RecoverBodyPin(bodyHold,palm,now)))){
        StopBody(player,hand);return;
    }
    const float dt=static_cast<float>(elapsed)*.001f;
    const auto offsetLength=std::sqrt(Dot(bodyHold.offset,bodyHold.offset));
    bodyHold.offset=Scale(bodyHold.offset,std::max(0.f,1.f-1.45f*units*dt/std::max(offsetLength,.001f)));
    auto desired=Add(palm,bodyHold.offset);
    if(head&&Finite(head->position)){
        auto relative=Subtract(desired,head->position);
        const float distance=std::sqrt(Dot(relative,relative));
        const float clearance=.23f*units;
        if(distance<clearance){
            if(distance<.01f)relative=head->basis.forward;
            else relative=Scale(relative,1.f/distance);
            desired=Add(head->position,Scale(relative,clearance));
        }
    }
    const auto delta=Subtract(desired,bodyHold.target);
    const auto length=std::sqrt(Dot(delta,delta));
    auto point=Add(bodyHold.target,Scale(delta,std::min(1.f-std::exp(-18.f*dt),2.85f*units*dt/std::max(length,.001f))));
    Vec3 particle;
    if(!reinterpret_cast<BodyPoint>(bodyPhysics.point)(reinterpret_cast<void*>(bodyHold.modifier),&particle,bodyHold.limb)||
       !Finite(particle)){StopBody(player,hand);return;}
    const auto lead=Subtract(point,particle);
    const auto leadSquared=Dot(lead,lead);
    // The stock solver cancels a pin if its target remains more than 50
    // world units ahead of the particle. Keep tension even at a blocked body.
    const float maxLead=std::min(32.f,.32f*units);
    if(leadSquared>maxLead*maxLead)point=Add(particle,Scale(lead,maxLead/std::sqrt(leadSquared)));
    if(!reinterpret_cast<BodyPin>(bodyPhysics.pin)(reinterpret_cast<void*>(bodyHold.ragdoll),bodyHold.limb,&point)){
        StopBody(player,hand);return;
    }
    bodyHold.target=point;bodyHold.updated=now;
}
bool ContactItem(std::uintptr_t contact,std::uintptr_t item){
    if(!contact)return false;
    for(unsigned depth=0;contact&&depth<5;++depth){
        if(contact==item)return true;
        std::uintptr_t geometry=0,parent=0,owner=0;
        if(!Read(contact+8,geometry)||!Read(geometry+0x50,parent)||!Read(parent+0x54,owner)||owner==contact)return false;
        contact=owner;
    }
    return false;
}
Target PointedTarget(std::uintptr_t player,int hand,const NativeHands::VisualTargets& targets,const std::uint32_t (&held)[2],
                     const Target* required=nullptr){
    if(held[hand]||CarryingAmmo(player,receipt[hand])||bodyHolds[hand].reference||!targets.active[hand])return {};
    const auto units=settings.unitsPerMetre;
    const auto& tracked=targets.freePose[hand];
    const auto& wrist=ValidatePose(tracked,.05f)?tracked:targets.pose[hand];
    const float itemRadius=(settings.grabRadiusMetres+.065f)*units;
    const float bodyRadius=settings.bodyGrabRadiusMetres*units;
    auto palmPose=wrist;
    palmPose.position=Add(wrist.position,Scale(Add(Scale(wrist.basis.right,.04f),Scale(wrist.basis.forward,.018f)),units));
    const auto palm=palmPose.position;
    const auto& bodyWrist=wrist;
    const auto bodyPalm=Add(bodyWrist.position,Scale(bodyWrist.basis.right,.06f*units));
    const DWORD now=GetTickCount();
    CameraPose feet;
    const bool haveFeet=NativeBody::WorldRoot(player,[](auto at,auto& value){return Read(at,value);},feet);
    const bool aimsDown=haveFeet&&AimsAtFloor(wrist);
    const float floorReach=FloorPickupReachMetres*units;
    const float reach=aimsDown?floorReach:RaisedFirearmReachMetres*units;
    NativeReticleTrace::Contact aimed;
    const auto rayEnd=Add(palm,Scale(wrist.basis.right,reach));
    const auto hit=NativeReticleTrace::TraceItem(player,0,palm,rayEnd,aimed);
    const auto aimedItem=hit==NativeReticleTrace::SegmentResult::Hit?Resolve(aimed.reference):0;

    // Keep a handful of neighbours so an occluded candidate need not block
    // a reachable gun under the same broad pointing cone.
    std::array<Target,6> best{};
    for(auto& entry:best)entry.score=INFINITY;
    Target bodyTarget;bodyTarget.score=INFINITY;
    const auto prioritize=[&](Target target){
        if(!std::isfinite(target.score)||target.score>=best.back().score)return;
        auto slot=std::lower_bound(best.begin(),best.end(),target.score,[](const Target& entry,float score){return entry.score<score;});
        std::move_backward(slot,best.end()-1,best.end());
        *slot=target;
    };
    for(unsigned i=0;i<candidateCount;++i){
        const auto candidate=candidates[i];
        if(required&&required->candidate.reference!=candidate.reference)continue;
        const auto object=Resolve(candidate.reference);
        if(required&&required->object!=object)continue;
        if(candidate.body){
            const float score=BodyDistance(object,bodyPalm,bodyWrist.basis.right,bodyPreviews[i],now)/(bodyRadius*bodyRadius);
            if(score<1.f){
                const float bias=bodyHolds[1-hand].reference==candidate.reference?.14f:0.f;
                if(score+bias<bodyTarget.score)bodyTarget={candidate,bodyPalm,score+bias,&bodyPreviews[i]};
            }
            continue;
        }
        CameraPose pose;
        if(!WorldItem(object,false)||!WorldPose(object,pose)||DistanceSquared(pose.position,palm)>4.f*units*units||
           (!hand&&!IndependentItem(object)&&!PairedFirearm(object)&&!AmmoBoxType(object))||!WorldItem(object,true))continue;
        const bool shortItem=OneHandItem(object);
        const auto along=Scale(pose.basis.forward,(shortItem?.13f:.29f)*units);
        const auto begin=Subtract(pose.position,along),end=Add(pose.position,along);
        auto nearest=ClosestOnSegment(palm,begin,end);
        const bool firearm=FirearmType(object)!=0;
        const bool onFloor=haveFeet&&AtFloorHeight(pose.position.y,feet.position.y,units);
        const bool raised=firearm&&!onFloor;
        Vec3 centre,extent;
        const bool bounds=(raised||DistanceSquared(pose.position,palm)<.49f*units*units)&&ItemBounds(object,centre,extent);
        if(bounds)nearest=ClosestOnPickupBounds(palm,pose,centre,extent);
        const auto palmGap=DistanceSquared(nearest,palm);
        float score=INFINITY;
        if(raised){
            const auto nearby=RaisedFirearmScore(nearest,palm,units);
            // Raised weapons compete by actual palm-to-model distance, even
            // when an adjacent weapon happens to intersect the aim ray.
            if(std::isfinite(nearby))score=nearby-.24f;
        }else if(!onFloor||palmGap<=floorReach*floorReach){
            const float value=ReachDistanceSquared(nearest,wrist,.31f*units)/(itemRadius*itemRadius);
            if(value<1.f)score=value;
        }
        // A nearby item can win Grip without pointing, provided the same
        // obstruction check applied to all pickup candidates succeeds.
        if(!raised&&palmGap<=.20f*.20f*units*units)
            score=std::min(score,-.24f+.08f*std::sqrt(palmGap)/units);
        bool precisePickup=false,aimedFloor=false;

        if(const auto* flight=CatchFlight(object)){
            const auto forward=Subtract(pose.position,flight->previous);
            const float length=std::sqrt(Dot(forward,forward));
            const auto ahead=length>.001f?Add(pose.position,Scale(forward,std::min(2.0f,.21f*units/length))):pose.position;
            const auto point=ClosestOnSegment(palm,flight->previous,ahead);
            const auto catchRadius=itemRadius*1.27f;
            const float value=.48f*DistanceSquared(point,palm)/(catchRadius*catchRadius);
            if(value<.48f&&value<score){score=value;nearest=pose.position;}
        }
        if(!raised&&aimedItem&&ContactItem(aimedItem,object)&&
           (std::isfinite(RaisedFirearmScore(aimed.point,palm,units))||
            (aimsDown&&onFloor&&DistanceSquared(aimed.point,palm)<=floorReach*floorReach))){
            // A direct hit on the item takes precedence over a wide limb
            // target, including small keys lying beside a body.
            const auto direct=-.20f+.08f*std::sqrt(DistanceSquared(aimed.point,palm))/units;
            if(direct<score){score=direct;nearest=aimed.point;}
            aimedFloor=aimsDown&&onFloor;
        }
        if(onFloor){
            // A long item can be aimed at anywhere along its model, even
            // when neither end nor its origin is exactly under the ray.
            const auto projected=ClosestOnSegment(pose.position,palm,rayEnd);
            const auto tip=bounds?ClosestOnPickupBounds(projected,pose,centre,extent):ClosestOnSegment(projected,begin,end);
            const auto directed=FloorPickupScore(tip,palmPose,feet.position.y,units,firearm);
            if(std::isfinite(directed)&&1.f+directed/units<score){score=1.f+directed/units;nearest=tip;}
            aimedFloor=aimedFloor||std::isfinite(FloorPickupScore(tip,palmPose,feet.position.y,units,firearm,true));
        }
        if(candidate.smallLoot&&(!onFloor||palmGap<=floorReach*floorReach)&&DistanceSquared(pose.position,palm)<3.70f*units*units){
            auto centre=pose.position;
            Vec3 offset,extent;
            if(AmmoBoxType(object)&&ItemBounds(object,offset,extent))
                centre=Add(centre,NativeWeaponMath::Transform(pose.basis,offset));
            const auto pointing=Add(palm,Scale(wrist.basis.right,floorReach));
            const float depth=Dot(Subtract(centre,palm),wrist.basis.right);
            const float gap=DistanceSquared(centre,ClosestOnSegment(centre,palm,pointing));
            const float radius=.14f*units+.10f*std::max(depth,0.f);
            if(depth>=0.f&&depth<=floorReach&&gap<radius*radius&&(!onFloor||aimsDown)){
                // Pointing at a key takes priority over the body that held it.
                score=std::min(score,-.12f+.10f*std::sqrt(gap)/radius);
                nearest=centre;precisePickup=true;
                aimedFloor=aimedFloor||onFloor;
            }else if(onFloor){
                const auto underneath=UnderPalm(Subtract(centre,palm),wrist.basis.right,units);
                if(underneath<=.36f*units&&std::isfinite(FloorPickupScore(centre,palmPose,feet.position.y,units))){
                    score=std::min(score,-.06f+.10f*underneath/units);
                    nearest=centre;precisePickup=true;
                }
            }
        }
        prioritize({candidate,nearest,score,nullptr,precisePickup,raised,aimedFloor,object});
    }
    for(auto result:best){
        if(!result.candidate.reference)break;
        NativeReticleTrace::Contact obstacle;
        const auto object=Resolve(result.candidate.reference);
        CameraPose model;
        if(object!=result.object||!WorldPose(object,model))continue;
        if(NativeReticleTrace::TraceItem(player,0,palm,result.point,obstacle)==NativeReticleTrace::SegmentResult::Hit){
            const auto blocking=Resolve(obstacle.reference);
            const auto distance=DistanceSquared(obstacle.point,result.point);
            if(!ContactItem(blocking,object)&&distance>.0064f*units*units){
                // A shelf edge can cover the palm's lowest approach point
                // while the player can see and reach the upper face.
                const auto& eyes=targets.headPose;
                Vec3 centre,extent;
                if(result.raised&&ValidatePose(eyes,.05f)&&DistanceSquared(eyes.position,model.position)<4.f*units*units&&
                   ItemBounds(object,centre,extent)){
                    const auto exposed=ClosestOnPickupBounds(eyes.position,model,centre,extent);
                    NativeReticleTrace::Contact cover;
                    const auto visibility=NativeReticleTrace::TraceItem(player,0,eyes.position,exposed,cover);
                    if(visibility==NativeReticleTrace::SegmentResult::Clear||
                       (visibility==NativeReticleTrace::SegmentResult::Hit&&ContactItem(Resolve(cover.reference),object))){
                        result.point=model.position;
                        return result;
                    }
                }
                const auto read=[](auto at,auto& value){return Read(at,value);};
                const auto body=NativeThrownHit::Actor(blocking,player,read,[&](auto actor){
                    return Class(actor,0x2003E9,read)&&(CanGripBody(actor)||ScriptedOrtmeyerCorpse(actor));
                });
                if(!body||(!result.precisePickup&&!OneHandItem(object))||distance>(result.precisePickup?.16f:.0256f)*units*units)continue;
                if(result.precisePickup){
                    NativeReticleTrace::Contact behind;
                    if(NativeReticleTrace::TraceItem(player,body,palm,result.point,behind)==NativeReticleTrace::SegmentResult::Hit&&
                       !ContactItem(Resolve(behind.reference),object)&&DistanceSquared(behind.point,result.point)>.0064f*units*units)continue;
                }
            }
        }
        result.point=model.position;
        return result;
    }
    return !required&&bodyTarget.candidate.reference?bodyTarget:Target{};
}
unsigned PickupIconBatch(std::uintptr_t type){
    if(!selectPickupIcon||!type)return 0;
    // The stock HUD selector matches native item types to weapon batches.
    // Supply its private icon field and the batch count pointers it writes.
    // The live HUD and its equipped-weapon selection are never involved.
    std::uint32_t count=0;
    std::array<std::uintptr_t,0xCA0/4> scratch{};
    for(unsigned i=2;i<=47;++i)scratch[(0x2B0+0x2C*i)/4]=reinterpret_cast<std::uintptr_t>(&count);
    using Select=void(__thiscall*)(void*,const void*);
    reinterpret_cast<Select>(selectPickupIcon)(scratch.data(),reinterpret_cast<const void*>(type));
    const auto batch=scratch[0xC98/4];
    return batch>=3&&batch<=42?batch:0;
}
void ReadEquipmentAmmo(std::uintptr_t player,std::uintptr_t item,NativeInteractions::Equipment& result){
    std::uintptr_t table=0,capacity=0;
    int loaded=-1;
    if(Read(item+0x83,loaded)&&loaded>=0&&loaded<=1000000){
        result.magazine=loaded;
        if(Read(item,table)&&Read(table+0x27C,capacity)&&capacity==NativeProfile::Address(image,0x76B80)){
            using Getter=int(__thiscall*)(void*);
            result.capacity=reinterpret_cast<Getter>(capacity)(reinterpret_cast<void*>(item));
        }
        const auto* profile=ReloadProfile(FirearmType(item));
        const auto fixedCapacity=PhysicalReload::FixedFeedCapacity(profile);
        if(fixedCapacity)result.capacity=(PairedFirearm(item)?2:1)*fixedCapacity;
        // The native loaded counter already includes the chambered round.
        // Only detachable magazines can retain an additional round.
        if(result.capacity>0&&result.capacity<1000000&&result.magazine>result.capacity){
            const bool fixedFeed=fixedCapacity||(profile&&profile->feed==PhysicalReload::Feed::Tube)||PairedFirearm(item);
            result.magazine=std::min(result.magazine,result.capacity+(fixedFeed?0:1));
        }
        if(equipmentReserve){
            // The same firearm-specific reserve getter used by manual reload.
            using Reserve=int(__thiscall*)(void*,void*);
            result.reserve=reinterpret_cast<Reserve>(equipmentReserve)(
                reinterpret_cast<void*>(player),reinterpret_cast<void*>(item));
        }
    }
}
bool ForegripContact(std::uintptr_t player,const NativeTwoHand::Stats& support,int hand){
    return support.player==player&&support.supportHand==hand&&(support.active||support.captureReady);
}
void RefreshPickupFocus(std::uintptr_t player,DWORD now,const NativeHands::VisualTargets& targets,
                       const Hands::TrackingFrame& controls,const std::uint32_t (&held)[2]){
    if(pickupPlayer!=player){ResetPickupFocus();pickupPlayer=player;}
    const auto support=NativeTwoHand::Snapshot();
    const bool refresh=!nextHover||static_cast<LONG>(now-nextHover)>=0;
    for(int h=0;h<2;++h){
        if(!controls.hands[h].inputValid||!targets.active[h]||held[h]||CarryingAmmo(player,receipt[h])||
           bodyHolds[h].reference||ForegripContact(player,support,h)||NativeReload::OwnsGrip(player,h)){
            nearHand[h]={};pickupPress[h]=false;
            continue;
        }
        const bool pressing=controls.hands[h].grip>=.65f&&gripState[h].armed&&!gripState[h].held;
        if(pressing&&!pickupPress[h]){
            // A Grip edge may arrive just as the next hover is due. Recheck
            // the offered instance, and never silently switch to its neighbour.
            const auto offered=nearHand[h];
            const bool pin=offered.candidate.reference&&!offered.candidate.body;
            nearHand[h]=PointedTarget(player,h,targets,held,pin?&offered:nullptr);
        }else if(refresh&&!pressing)nearHand[h]=PointedTarget(player,h,targets,held);
        pickupPress[h]=pressing;
    }
    if(refresh)nextHover=now+25;
}
void UpdatePickupHint(std::uintptr_t player,DWORD now,const NativeHands::VisualTargets& targets,const Hands::TrackingFrame& controls){
    std::uint32_t held[2]{};
    if(!HandReferences(player,held)){ResetPickupFocus();return;}
    RefreshPickupFocus(player,now,targets,controls,held);
    int chosen=-1;
    for(int h=0;h<2;++h){
        const auto& target=nearHand[h];
        const bool pocket=NativeReload::SparePocketFocus(player,h);
        stats.candidate[h]=pocket?0:target.candidate.reference;
        if(stats.candidate[h]&&!target.candidate.body&&(chosen<0||target.score<nearHand[chosen].score))chosen=h;
    }
    if(chosen<0){pickupHint={};return;}
    const auto& target=nearHand[chosen];
    const auto reference=target.candidate.reference;
    const auto object=Resolve(reference);
    if(object!=target.object||!WorldItem(object,false)){pickupHint={};return;}
    auto& equipment=pickupHint.equipment;
    if(equipment.reference!=reference){
        pickupHint={};
        const auto type=HeldItemType(object);
        if(!type)return;
        unsigned hands=0;
        equipment.firearm=FirearmType(object)==type;
        const bool singlePickup=Read(type+0x49,hands)&&hands==1&&equipment.firearm;
        if(!NativeInventoryView::ItemCaption(Database(),type,equipment.caption,singlePickup))return;
        equipment.iconBatch=PickupIconBatch(type);
        equipment.reference=reference;
    }
    pickupHint.player=player;pickupHint.tick=now;pickupHint.hand=chosen;
    pickupHint.position[0]=target.point.x;pickupHint.position[1]=target.point.y;pickupHint.position[2]=target.point.z;
}
void Grab(std::uintptr_t player,int hand,const NativeHands::VisualTargets& targets) {
    std::uint32_t held[2]{};if(!HandReferences(player,held)){Reject(40);return;}
    if(CarryingAmmo(player,receipt[hand]))return;
    if(held[hand]) {
        std::uintptr_t aggregate=0;
        if(Read(player+0x13D6,aggregate)&&aggregate){
            std::uint32_t split[2]{};
            SplitPair(player,Reference(aggregate),split);
        }
        const auto item=Resolve(held[hand]);
        if((held[1-hand]!=held[hand]||!FirearmType(item))&&Owned(player,held[hand],item))receipt[hand]={held[hand],item};
        return;
    }
    const auto target=nearHand[hand];
    const auto chosen=target.candidate;
    if(NativeReload::SparePocketFocus(player,hand))return;
    stats.candidate[hand]=chosen.reference;
    if(chosen.reference) {
        if(chosen.body){
            const auto& wrist=targets.freePose[hand];
            StartBody(player,chosen.reference,hand,
                Add(wrist.position,Scale(wrist.basis.right,.06f*settings.unitsPerMetre)),GetTickCount(),wrist.basis.right,target.body);
        }
        else {
            const auto item=Resolve(chosen.reference);
            if(item!=target.object||!WorldItem(item,true))return;
            if(AmmoBoxType(item))GrabAmmo(player,hand,{chosen.reference,item},targets.pose[hand]);
            else if(PairedFirearm(item))PickupWorldPair(player,chosen.reference,hand);
            else if(IndependentItem(item))EquipImpl(player,chosen.reference,hand,true);
            else if(wheelReady&&hand&&CanMove(player,item)){
                CameraPose original;std::uintptr_t parent=0;
                const auto inventory=Inventory(player);
                if(inventory&&RegisterWorldItem(player,inventory,chosen.reference,item,original,parent)){
                    if(EquipFromWheel(player,chosen.reference,hand,false)){
                        if(Owned(player,chosen.reference,item))FinishWorldPickup(chosen.reference,item);
                        ++stats.pickups[hand];
                        NotifyLevelPickup(player,{chosen.reference,item});
                    }
                    else UndoPickup(player,inventory,chosen.reference,item,original,parent);
                }
            }
        }
        return;
    }
}
void Publish(){stats.installed=installed;stats.enabled=enabled;stats.player=currentPlayer;
    stats.dragged=bodyHolds[0].reference?bodyHolds[0].reference:bodyHolds[1].reference;
    stats.bodyMask=(bodyHolds[0].reference?1u:0u)|(bodyHolds[1].reference?2u:0u);
    for(int h=0;h<2;++h){
        stats.held[h]=receipt[h].reference;
        stats.heldAmmo[h]=CarryingAmmo(currentPlayer,receipt[h])?receipt[h].reference:0;
        stats.heldBodies[h]=OwnBodyPin(bodyHolds[h])?bodyHolds[h].reference:0;
        stats.armed[h]=gripState[h].armed;
        stats.gripHeld[h]=gripState[h].held;
    }
    AcquireSRWLockExclusive(&statsLock);published=stats;publishedHint=pickupHint;ReleaseSRWLockExclusive(&statsLock);
}
bool CaseAvailable(std::uintptr_t player,Receipt container){
    if(Owned(player,container.reference,container.object))return true;
    std::uint32_t owner=0;
    CameraPose actor,box;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const float range=1.60f*settings.unitsPerMetre;
    return container.reference&&Resolve(container.reference)==container.object&&Read(container.object+0x50,owner)&&!owner&&
        NativeBody::WorldRoot(player,read,actor)&&WorldPose(container.object,box)&&
        DistanceSquared(actor.position,box.position)<=range*range;
}
void UpdateNearbyCase(std::uintptr_t player,const CameraPose* eyes,DWORD now){
    if(eyes&&nextNearbyCase&&static_cast<LONG>(now-nextNearbyCase)<0)return;
    nextNearbyCase=eyes?now+70:0;
    NearbyCase next{player,{},now};
    std::uint32_t held[2]{};
    if(eyes&&ValidatePose(*eyes,.05f)&&HandReferences(player,held)&&(!held[0]||!held[1])&&!BodyHeld()){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        CameraPose feet;
        if(NativeBody::WorldRoot(player,read,feet)){
            const float units=settings.unitsPerMetre;
            float closest=1.35f*1.35f*units*units;
            auto facing=eyes->basis.forward;
            facing.y=0.f;
            if(!NativeArmMath::Unit(facing,facing))facing=NativeBody::FaceForward({feet});
            for(unsigned i=0;i<candidateCount;++i){
                if(!candidates[i].sniperCase)continue;
                const auto ref=candidates[i].reference;
                const auto item=Resolve(ref);
                CameraPose world;
                if(!WorldItem(item,true)||!WorldPose(item,world))continue;
                auto offset=Subtract(world.position,feet.position);
                const float height=std::fabs(offset.y);
                offset.y=0.f;
                const float distance=Dot(offset,offset);
                if(height>1.35f*units||distance>=closest||
                   (distance>.19f*.19f*units*units&&Dot(facing,offset)<.50f*std::sqrt(distance)))continue;
                NativeReticleTrace::Contact obstacle;
                const auto centre=Add(world.position,{0,.08f*units,0});
                if(NativeReticleTrace::TraceItem(player,item,eyes->position,centre,obstacle)!=
                   NativeReticleTrace::SegmentResult::Clear)continue;
                closest=distance;next.item={ref,item};
            }
        }
    }
    AcquireSRWLockExclusive(&containerLock);
    nearbyCase=next;
    ReleaseSRWLockExclusive(&containerLock);
}
NativeInteractions::ContainerAction ReadAvailableContainer(std::uintptr_t player,Receipt& container,int& side,bool& onGround){
    using NativeInteractions::ContainerAction;
    if(!Player(player))return ContainerAction::None;
    std::uint32_t held[2]{};
    if(!HandReferences(player,held))return ContainerAction::None;
    AcquireSRWLockShared(&containerLock);
    const auto kit=rifleCase;
    const auto floor=nearbyCase;
    ReleaseSRWLockShared(&containerLock);
    for(const int h:{1,0}){
        if(held[h]&&held[h]==kit.rifle.reference&&
           (!held[1-h]||(h&&held[1-h]==kit.container.reference))&&
           Owned(player,held[h],kit.rifle.object)&&CaseAvailable(player,kit.container)){
            container=kit.container;side=h;return ContainerAction::PackRifle;
        }
    }
    for(const int h:{1,0}){
        const auto item=Resolve(held[h]);
        const auto action=ContainerUse(item);
        if(action==ContainerAction::None||!Owned(player,held[h],item))continue;
        container={held[h],item};side=h;return action;
    }
    if((!held[0]||!held[1])&&floor.player==player&&floor.item.reference&&Fresh(GetTickCount(),floor.tick,220)&&
       Resolve(floor.item.reference)==floor.item.object&&WorldItem(floor.item.object,true)){
        container=floor.item;side=held[1]?0:1;onGround=true;return ContainerAction::UnpackRifle;
    }
    return ContainerAction::None;
}
void ObserveRifleCase(std::uintptr_t player){
    std::uintptr_t manager=0,action=0,table=0,owner=0,rifle=0,container=0;
    std::uint32_t kind=0,packing=0;
    if(!Read(player+0x22D,manager)||!Read(manager,action)||!Read(action,table)||
       table!=NativeProfile::Address(image,0x32460C)||!Read(action+4,kind)||kind!=0x10000014u||
       !Read(action+0x10,owner)||owner!=player||!Read(action+0x1C,packing)||packing||
       !Read(action+8,rifle)||!FirearmType(rifle)||!Read(action+0xC,container)||
       ContainerUse(container)!=NativeInteractions::ContainerAction::UnpackRifle)return;
    const auto rifleRef=Reference(rifle),caseRef=Reference(container);
    if(rifleRef&&caseRef&&Resolve(rifleRef)==rifle&&Resolve(caseRef)==container){
        AcquireSRWLockExclusive(&containerLock);
        rifleCase={{rifleRef,rifle},{caseRef,container}};
        ReleaseSRWLockExclusive(&containerLock);
    }
}
bool QueuePackRifle(std::uintptr_t player,int side){
    const auto rifle=rifleCase.rifle.object,container=rifleCase.container.object;
    const auto steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto allocate=image+(steam?0x121F10:0x121F00);
    const auto construct=image+(steam?0x13D840:0x13D830);
    const auto can=NativeProfile::Address(image,0x130CE0);
    const auto actorTable=NativeProfile::Address(image,0x323D80);
    constexpr unsigned char constructor[]={0x8B,0x44,0x24,4,0x56,0x50,0x8B,0xF1,0xE8,0x13,0x38,0,0};
    constexpr unsigned char ready[]={0x56,0x8B,0xF1,0x8B,6,0x6A,0xFF,0xFF,0x90,0xF8,2,0,0};
    std::uintptr_t push=0,clip=0,actor=0;
    std::uint16_t first=0,last=0;
    if(!Read(player,actor)||actor!=actorTable||!Read(actorTable+0x304,push)||push!=image+(steam?0x70520:0x70510)||
       !Read(player+0xF52,clip)||!Read(clip+4,first)||!Read(clip+6,last)||last<=first||
       !SameBytes(construct,constructor)||!SameBytes(can,ready)||!CanMove(player,rifle))return false;
    unsigned char allocator[11]{};
    if(!Read(allocate,allocator)||allocator[0]!=0x8B||allocator[1]!=0x0D||allocator[6]!=0x85||
       allocator[7]!=0xC9||allocator[8]!=0x74||allocator[9]!=0x0B||allocator[10]!=0x8B)return false;
    using Can=bool(__thiscall*)(void*,bool);
    auto* owner=reinterpret_cast<void*>(player);
    if(!reinterpret_cast<Can>(can)(owner,true))return false;
    if(side==0&&!EquipImpl(player,rifleCase.rifle.reference,1,false))return false;
    using Alloc=void*(__cdecl*)(unsigned);
    auto* storage=reinterpret_cast<Alloc>(allocate)(0x35);
    if(!storage)return false;
    using Make=void*(__thiscall*)(void*,unsigned,void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,unsigned);
    auto* action=reinterpret_cast<Make>(construct)(storage,0x10000014u,owner,clip,rifle,container,1u);
    using Push=void(__thiscall*)(void*,void*);
    reinterpret_cast<Push>(push)(owner,action);
    return true;
}
void UseContainer(std::uintptr_t player,DWORD now){
    using NativeInteractions::ContainerAction;
    AcquireSRWLockExclusive(&containerLock);
    const auto request=containerRequest;containerRequest={};
    ReleaseSRWLockExclusive(&containerLock);
    if(request.player!=player||!Fresh(now,request.tick,400)||BodyHeld())return;
    Receipt container;int side=-1;bool onGround=false;
    if(request.action==ContainerAction::None||ReadAvailableContainer(player,container,side,onGround)!=request.action||
       request.item.reference!=container.reference||request.item.object!=container.object||
       !CanMove(player,container.object))return;
    if(request.action==ContainerAction::PackRifle){
        if(QueuePackRifle(player,side))RecordHistory("container.pack","stock assembly animation",side,container);
        return;
    }
    using Select=void(__thiscall*)(void*,std::uint32_t);
    const auto select=NativeProfile::Address(image,0x12AA90);
    constexpr unsigned char selection[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    if(!select||!NativeProfile::Match(image,0x12AA90,selection,sizeof(selection)))return;
    if(onGround&&!EquipImpl(player,container.reference,side,true))return;
    if(request.action==ContainerAction::UnpackShotgun){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        if(NativeCameraOwned::StartScriptedAction(player,container.reference,container.object,read,now,true))
            NativeInteractions::ObserveScriptedItemAction(player);
    }
    reinterpret_cast<Select>(select)(reinterpret_cast<void*>(player),container.reference);
    RecordHistory("container.use",onGround?"floor case":"stock inventory selection",side,container);
}
} // namespace
namespace NativeInteractions {
GripPriority PickupGripPriority(std::uintptr_t player,const NativeHands::VisualTargets& targets,
                               const Hands::TrackingFrame& controls){
    if(!Enabled()||player!=currentPlayer||targets.player!=player||gameThread!=GetCurrentThreadId()||
       wheel.open||NativeCamera::ActionViewActive()||NativeScope::PanelActive())return {};
    const auto support=NativeTwoHand::Snapshot();
    const unsigned foregrip=(ForegripContact(player,support,0)?1u:0u)|(ForegripContact(player,support,1)?2u:0u);
    const unsigned heldForegrip=support.active?foregrip:0;
    const bool lookingDown=(targets.active[0]&&AimsAtFloor(targets.freePose[0]))||
        (targets.active[1]&&AimsAtFloor(targets.freePose[1]));
    std::uint32_t held[2]{};
    if(!lookingDown||!HandReferences(player,held))return {foregrip,heldForegrip,0};
    RefreshPickupFocus(player,GetTickCount(),targets,controls,held);
    const unsigned floor=(nearHand[0].aimedFloor&&AimsAtFloor(targets.freePose[0])?1u:0u)|
        (nearHand[1].aimedFloor&&AimsAtFloor(targets.freePose[1])?2u:0u);
    return {foregrip,heldForegrip,floor};
}
bool ReturnRoundsToNewReserve(std::uintptr_t player,std::uintptr_t weapon,int rounds){
    if(!Enabled()||!Player(player)||!equipmentSetReserve||rounds<=0||rounds>2049)return false;
    const auto inventory=Inventory(player);
    if(!inventory||!Owned(player,Reference(weapon),weapon))return false;
    const auto supply=CreateReserve(player,inventory,weapon);
    if(!supply.reference)return false;
    using SetReserve=void(__thiscall*)(void*,void*,int);
    reinterpret_cast<SetReserve>(equipmentSetReserve)(reinterpret_cast<void*>(player),reinterpret_cast<void*>(weapon),rounds);
    int stored=0;
    if(Resolve(supply.reference)==supply.object&&Read(supply.object+0x6F,stored)&&stored==rounds)return true;
    reinterpret_cast<RemoveFn>(NativeProfile::Address(image,0xA1620))(reinterpret_cast<void*>(inventory),supply.reference,true);
    return false;
}
bool Initialize(Settings requested,Log log) {
    settings=requested;enabled=requested.enabled;
    if(!settings.enabled)return true;
    if(!std::isfinite(settings.unitsPerMetre)||settings.unitsPerMetre<1.f||settings.unitsPerMetre>10000.f||
       !std::isfinite(settings.grabRadiusMetres)||settings.grabRadiusMetres<.03f||settings.grabRadiusMetres>.5f||
       !std::isfinite(settings.bodyGrabRadiusMetres)||settings.bodyGrabRadiusMetres<.03f||settings.bodyGrabRadiusMetres>.6f||
       !std::isfinite(settings.maximumThrowMetresPerSecond)||settings.maximumThrowMetresPerSecond<.5f||
       settings.maximumThrowMetresPerSecond>15.f)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    struct Signature {unsigned rva;const char* hex;};
    // Contracts-specific methods and packed layouts, not BM SDK addresses.
    const Signature signatures[]={
        {0x29980,"8b4904e9585b0000"},{0x299A0,"8b4904e9c85b0000"},
        {0xA13D0,"a1dc3d790083ec0853558b6c241456578bf9"},
        {0xA15D6,"8b475c8d4f5c55ff50048b7f3c85ff"},
        {0xA1610,"5e5d5b83c408c20400"},
        {0xA1620,"a1dc3d790083ec0c538b5c241456578bf9"},
        {0x73C20,"538b5c240855568bf18b46503bc357"},
        {0x73D18,"85ed74508b15dc3d79008b8aa500000056"},
        {0x40760,"8b49088b415085c07405e951811d00"},
        {0xA0EFC,"663b3db856790075178b4c2420518bcee8bf040000"},
        {0x80B00,"568b7424088bc18b90440300008d88440300005650ff5208"},
        {0x80B20,"568b7424088bc18b90ac0300008d88ac0300005650ff5208"},
        {0x80DF0,"8bc18b90ac0300008d88ac03000050ff520cc3"},
        {0x80E10,"8bc18b90440300008d884403000050ff520cc3"},
        {0x83460,"b8bcc90000e8a693170053568bb424c8c900008b06578bf9"},
        {0x73EE0,"682c917500e846b6fcff85c07503c20400"},
        {0x3EB70,"8b4908e9689a1d00"}, {0x3EB90,"8b4908e9e8981d00"},
        {0x77F80,"5356578bf18b0633db53ff5058"},
        {0x3F530,"83ec0c5356578bf98b4f08e8c0951d00"},
        {0xE64C0,"83ec78568bf18b464085c00f84b6060000"},
        {0xE395E,"c70668037200"}, {0xE6B87,"5e83c478c20400"},
        {0x91AE0,"80614afec3"},{0x91AF0,"80494a01c3"},
        {0x740E9,"6a008bcee8eefdffff84db8bc8740ae8e3d90100"}
    };
    const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    for(const auto& s:signatures) {
        const auto length=std::strlen(s.hex)/2;unsigned char bytes[64]{};
        if(length>64)return false;
        for(unsigned i=0;i<length;++i)bytes[i]=static_cast<unsigned char>((digit(s.hex[i*2])<<4)|digit(s.hex[i*2+1]));
        if(!Prefix(s.rva,bytes,static_cast<unsigned>(length))){if(log)log("Native interactions signatures differ; grips retain fallback controls.");return false;}
    }
    const unsigned char reserveCount[]={0xA1,0xDC,0x3D,0x79,0,0x53,0x8B,0xD9,0x8B,0x88,0xA5,0,0,0};
    if(Prefix(0x81290,reserveCount,sizeof(reserveCount)))equipmentReserve=NativeProfile::Address(image,0x81290);
    constexpr unsigned char setReserve[]={0x56,0x8B,0x74,0x24,0x0C,0x85,0xF6,0x7D,0x02,0x33,0xF6};
    if(Prefix(0x81330,setReserve,sizeof(setReserve)))equipmentSetReserve=NativeProfile::Address(image,0x81330);
    constexpr unsigned char findReserve[]={0x56,0x57,0x8B,0xF9,0x8B,0x87,0x4B,0x04,0,0,0x85,0xC0};
    if(Prefix(0x811F0,findReserve,sizeof(findReserve)))equipmentFindReserve=NativeProfile::Address(image,0x811F0);
    const unsigned char select[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0x3B,0x50,0x70,0,0x50,0x64,0x89};
    const unsigned char pair[]={0x8B,0x89,0xDA,0x0B,0,0,0xA1,0xDC,0x3D,0x79,0,0x53,0x56,0x57,0x51,0x8B};
    const unsigned char create[]={0x56,0x57,0x8B,0xF9,0x8B,7,0xFF,0x90,0xE0,1,0,0,0x8B,0x0D,0xDC,0x3D};
    constexpr unsigned char count[]={0x8B,0x44,0x24,4,0x89,0x81,0x83,0,0,0,0xC2,4,0};
    constexpr unsigned char chamber[]={0x56,0x8B,0xF1,0x8B,6,0xFF,0x90,0x74,2,0,0};
    constexpr unsigned char reserveSetter[]={0x8B,0x44,0x24,4,0x89,0x41,0x6F,0xC2,4,0};
    const unsigned char dispose[]={0x56,0x8B,0xF1,0xE8,0x18,0,0,0,0xF6,0x44,0x24,8,1};
    const unsigned char genericState[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0x2B,7,0x70,0,0x50};
    genericItemsReady=Prefix(0x745F0,genericState,sizeof(genericState));
    const bool steamProfile=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const unsigned char legacyHide[]={0x8B,0x49,8,0xE9,0x88,0x99,0x1D,0};
    const unsigned char steamHide[]={0x8B,0x49,8,0xE9,0xA8,0x9C,0x1D,0};
    const auto hide=image+(steamProfile?0x3D7E0:0x3D7D0);
    if(SameBytes(hide,steamProfile?steamHide:legacyHide))hideStoredGeometry=hide;
    constexpr unsigned char legacyShow[]={0x8B,0x49,8,0xE9,0xF8,0x99,0x1D,0};
    constexpr unsigned char steamShow[]={0x8B,0x49,8,0xE9,0x18,0x9D,0x1D,0};
    const auto show=hide+0x10;
    if(SameBytes(show,steamProfile?steamShow:legacyShow))showItemGeometry=show;
    const unsigned char iconSelect[]={0x56,0x8B,0x74,0x24,8,0x85,0xF6,0x57,0x8B,0xF9,0xC6,0x87,0x9C,0x0C,0,0,0};
    const unsigned char iconWrite[]={0x8B,0x8F,8,3,0,0,0x89,0x87,0x98,0x0C,0,0,0x6B,0xC0,0x2C,0xC7,1,1,0,0,0};
    if(Prefix(0x189DB0,iconSelect,sizeof(iconSelect))&&Prefix(0x18A3E0,iconWrite,sizeof(iconWrite)))
        selectPickupIcon=NativeProfile::Address(image,0x189DB0);
    const unsigned char send[]={0x53,0x8B,0x5C,0x24,0x10,0x55,0x8B,0x6C,0x24,0x10,0x56};
    const unsigned char findMessage[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0x24,0xE9,0x6F,0,0x50};
    const unsigned char reaction[]={0xA1,0xDC,0x3D,0x79,0,0x56,0x6A,0,0x52,0x6A,0,0x8B,0xF1};
    const unsigned char npcHealth[]={0x85,0xC9,0x75,9,0xD9,5,0x18,0xE4,0x70,0,0xC2,4,0,0x8B,0x49,0x54};
    if(Prefix(0x10D390,npcHealth,sizeof(npcHealth)))applyNpcHealthDamage=NativeProfile::Address(image,0x10D390);
    const unsigned char conscious[]={0x8A,0x44,0x24,4,0x83,0xEC,0x30,0x53,0x56,0x8B,0xF1,0x84,0xC0};
    constexpr char damageName[]="MSG_DAMAGE",stunName[]="Hit_By_StunGun";
    char damageNameLive[sizeof(damageName)]{},stunNameLive[sizeof(stunName)]{};
    throwDamageReady=Prefix(0x3FCA0,send,sizeof(send))&&Prefix(0x25EE0,findMessage,sizeof(findMessage))&&Prefix(0x13E970,reaction,sizeof(reaction))&&
       Prefix(0x65E70,conscious,sizeof(conscious))&&Read(NativeProfile::Address(image,0x365708),damageNameLive)&&!std::memcmp(damageNameLive,damageName,sizeof(damageName))&&
       Read(NativeProfile::Address(image,0x3691E0),stunNameLive)&&!std::memcmp(stunNameLive,stunName,sizeof(stunName));
    if(throwDamageReady){
        InstallKnockoutAnimation(steamProfile);
        if(steamProfile)InstallKnockoutProjectileHit();
    }
    dropAudio=FindDropAudio();
    bladeBlood=FindBladeBlood();
    const auto steamMelee=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto slash=image+(steamMelee?0x13EC80:0x13EC70);
    const auto bladeNpcSound=image+(steamMelee?0x13F730:0x13F720);
    const auto actionTable=NativeProfile::Address(image,0x324CD0);
    constexpr unsigned char bladeHit[]={0x83,0xEC,0x40,0x53,0x56,0x8B,0xF1,0x8A,0x46,0x31,0x33,0xDB};
    constexpr unsigned char bladeSound[]={0x56,0x8B,0x74,0x24,8,0x68,0xE8,0x03,0x20,0,0x8B,0xCE};
    std::uintptr_t soundKind=0,damageStrength=0;
    if(SameBytes(slash,bladeHit)&&Read(actionTable+0x28,soundKind)&&soundKind==slash-0x10&&
       Read(actionTable+0x2C,damageStrength)&&damageStrength==slash-0x2A0){
        sharpDamage=slash;sharpActionTable=actionTable;
    }
    if(SameBytes(bladeNpcSound,bladeSound))sharpNpcSound=bladeNpcSound;
    const auto swing=image+(steamMelee?0x13F6A0:0x13F690);
    const unsigned char swingSound[]={0x8B,0x49,8,0x8B,1,0x56,0x68};
    std::uintptr_t swingSlot=0;
    if(SameBytes(swing,swingSound)&&Read(actionTable+0x54,swingSlot)&&swingSlot==swing)
        sharpSwingSound=swing;
    const auto painCall=image+(steamMelee?0x12EC91:0x12EC81);
    unsigned char painBytes[15]{};
    std::uint32_t painText=0;
    char painPattern[6]{};
    constexpr unsigned char painPrefix[]={0x8B,6,0x68},painVirtual[]={0x8B,0xCE,0xFF,0x90,0x94,4,0,0};
    if(Read(painCall,painBytes)&&!std::memcmp(painBytes,painPrefix,sizeof(painPrefix))&&
       !std::memcmp(painBytes+7,painVirtual,sizeof(painVirtual))&&Read(painCall+3,painText)&&
       Read(painText,painPattern)&&!std::memcmp(painPattern,"Pain*",sizeof(painPattern)))npcPainName=painText;
    bodyPhysics=FindBodyPhysics();
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto bounds=image+(steam?0x421E0:0x421D0);
    const auto bodyCenter=image+(steam?0xE64A0:0xE6490);
    const auto bodyOffset=image+(steam?0xE4CE0:0xE4CD0);
    constexpr unsigned char boundsPrefix[]={0x83,0xEC,0x54,0x53,0x56,0x8B,0x71,0x40,0x85,0xF6,0xC7,0x44,0x24,0x14};
    constexpr unsigned char bodyResetPrefix[]={0x83,0xEC,0x68,0x56,0x8B,0xF1,0x8B,0x46,0x40,0x85,0xC0,0x0F,0x84,0xDF,3,0,0};
    constexpr unsigned char bodyCenterPrefix[]={0x8B,0x44,0x24,4,0x8B,0x10,0x89,0x91,0x83,0,0,0,0x8B,0x50,4,0x89,0x91,0x87,0,0,0};
    constexpr unsigned char bodyOffsetPrefix[]={0x83,0xEC,0x14,0x56,0x8B,0xF1,0x8B,0x4E,4,0x8B,0x49,8,0x8D,0x44,0x24,0x0C};
    if(SameBytes(bounds,boundsPrefix)&&SameBytes(bodyCenter,bodyCenterPrefix)&&SameBytes(bodyOffset,bodyOffsetPrefix)&&
       SameBytes(image+(steam?0xE4D50:0xE4D40),bodyResetPrefix)){
        releaseBounds=bounds;releaseBodyCenter=bodyCenter;releaseBodyOffset=bodyOffset;
    }
    const auto npcSound=image+(steam?0x6AEA0:0x6AE90);
    const auto bodyAction=image+(steam?0x11B150:0x11B140);
    const auto removeComponent=image+(steam?0x3F790:0x3F780);
    constexpr unsigned char soundRetail[]={0xA1,0xDC,0x3D,0x79,0,0x56,0x8B,0xF1,0x8B,0x88,0xAA,0x18,0,0,0x85,0xC9};
    constexpr unsigned char soundSteam[]={0xA1,0x7C,0x45,0x79,0,0x56,0x8B,0xF1,0x8B,0x88,0xAA,0x18,0,0,0x85,0xC9};
    constexpr unsigned char dragAction[]={0x53,0x55,0x56,0x57,0x8B,0xF9,0x8A,0x87,0x5D,7,0,0,0xA8,0x10};
    if(SameBytes(npcSound,steam?soundSteam:soundRetail))playNpcImpact=npcSound;
    const auto visionFind=image+(steam?0x429A0:0x42990);
    const auto witnessSend=image+(steam?0x3FCB0:0x3FCA0);
    const auto visionQuery=image+(steam?0x95BF0:0x95BE0);
    const auto visionEye=image+(steam?0x95090:0x95080);
    const auto levelPickup=image+(steam?0x3FCF0:0x3FCE0);
    const auto dispatch=image+(steam?0x3FD30:0x3FD20);
    constexpr unsigned char pickupRetail[]={0x8B,0x44,0x24,4,0x56,0x8B,0xF1,0x8B,0x0D,0xDC,0x3D,0x79,0,0x8B,0x89,0xA5,0,0,0,0x50};
    constexpr unsigned char pickupSteam[]={0x8B,0x44,0x24,4,0x56,0x8B,0xF1,0x8B,0x0D,0x7C,0x45,0x79,0,0x8B,0x89,0xA5,0,0,0,0x50};
    constexpr unsigned char pickupCall[]={0x8B,0x95,0xBE,0x0B,0,0,0x33,0xC9,0x66,0x8B,0x8D,0xC4,0x11,0,0,0x57,0x51,0x52,0x8B,0xCD,0xE8,0xB6,0x70,0xF1,0xFF};
    constexpr unsigned char dispatchSignature[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x66,0x85,0xFF,0x8B,0xF1,0x74,0x28};
    if(SameBytes(levelPickup,steam?pickupSteam:pickupRetail)&&SameBytes(image+(steam?0x128C21:0x128C11),pickupCall)){
        sendLevelPickup=levelPickup;
        if(SameBytes(dispatch,dispatchSignature)&&Prefix(0x25EE0,findMessage,sizeof(findMessage))){
            findLevelItemMessage=NativeProfile::Address(image,0x25EE0);
            dispatchLevelDrop=dispatch;
        }
    }
    constexpr unsigned char visionFindSignature[]={0x53,0x55,0x56,0x8B,0xD9,0x8B,3,0x57,0xFF,0x50,0x1C,0x85,0xC0};
    constexpr unsigned char witnessSendSignature[]={0x53,0x8B,0x5C,0x24,0x10,0x55,0x8B,0x6C,0x24,0x10,0x56};
    constexpr unsigned char visionQuerySignature[]={0x55,0x8B,0x6C,0x24,8,0x8B,0x45,0,0x56,0x8B,0xF1,0x50,0x8D,0x4C,0x24,0x10};
    constexpr unsigned char visionEyeSignature[]={0x8A,0x44,0x24,0x14,0x83,0xEC,0x24,0x84,0xC0,0x56,0x57,0x74,0x7B};
    if(SameBytes(visionEye,visionEyeSignature))findWitnessEye=visionEye;
    if(SameBytes(visionFind,visionFindSignature)&&SameBytes(witnessSend,witnessSendSignature)&&
       SameBytes(visionQuery,visionQuerySignature)){
        findVisionObject=visionFind;sendWitnessMessage=witnessSend;
        findWitnessMessage=NativeProfile::Address(image,0x25EE0);
        if(SameBytes(dispatch,dispatchSignature))contactDispatch=dispatch;
        if(settings.history){
            auto* target=reinterpret_cast<void*>(witnessSend);
            if(MH_CreateHook(target,reinterpret_cast<void*>(&HistorySendHook),reinterpret_cast<void**>(&originalHistorySend))==MH_OK&&
               MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalHistorySend=nullptr;}
            target=reinterpret_cast<void*>(contactDispatch);
            if(contactDispatch&&
               MH_CreateHook(target,reinterpret_cast<void*>(&HistoryDispatchHook),reinterpret_cast<void**>(&originalHistoryDispatch))==MH_OK&&
               MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalHistoryDispatch=nullptr;}
        }
    }
    const auto targetAssign=image+(steam?0x622C0:0x622B0);
    constexpr unsigned char targetAssignRetail[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0x07,0x8B,0xF1,0x8B,0x0D,0xDC,0x3D,0x79,0,0x8B,0x89,0xA5,0,0,0,0x50};
    constexpr unsigned char targetAssignSteam[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0x07,0x8B,0xF1,0x8B,0x0D,0x7C,0x45,0x79,0,0x8B,0x89,0xA5,0,0,0,0x50};
    if(SameBytes(targetAssign,steam?targetAssignSteam:targetAssignRetail))setArbiterTarget=targetAssign;
    const auto isDeadBody=image+(steam?0x195520:0x1953C0);
    constexpr unsigned char isDeadBodySignature[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0x4F,0x0C,0x6A,0,0xE8};
    if(findVisionObject&&SameBytes(isDeadBody,isDeadBodySignature)){
        auto* target=reinterpret_cast<void*>(isDeadBody);
        if(MH_CreateHook(target,reinterpret_cast<void*>(&IsDeadBodyHook),reinterpret_cast<void**>(&originalIsDeadBody))==MH_OK&&
           MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalIsDeadBody=nullptr;}
    }
    const auto visibleWeapon=image+(steam?0x1955A0:0x195440);
    constexpr unsigned char visibleWeaponSignature[]={0x83,0xEC,0x18,0x53,0x56,0x57,0x8B,0x7C,0x24,0x28,0x8B,0xD9,0x8B,0x4F,0x0C,0x6A,1};
    if(findVisionObject&&findWitnessEye&&SameBytes(visibleWeapon,visibleWeaponSignature)&&
       MH_CreateHook(reinterpret_cast<void*>(visibleWeapon),reinterpret_cast<void*>(&VisibleWeaponHook),
                     reinterpret_cast<void**>(&originalVisibleWeapon))==MH_OK){
        if(MH_EnableHook(reinterpret_cast<void*>(visibleWeapon))!=MH_OK){
            MH_RemoveHook(reinterpret_cast<void*>(visibleWeapon));originalVisibleWeapon=nullptr;
        }else if(log)log("Native guard weapon visibility requires observer line of sight for tracked firearms.");
    }
    const auto rawWeapon=image+(steam?0x195680:0x195520);
    constexpr unsigned char rawWeaponSignature[]={0x83,0xEC,0x08,0x53,0x8B,0x5C,0x24,0x10,0x8B,0x4B,0x0C,0x56,0x57,0x33,0xFF,0x57};
    if(findVisionObject&&findWitnessEye&&SameBytes(rawWeapon,rawWeaponSignature)){
        auto* target=reinterpret_cast<void*>(rawWeapon);
        if(MH_CreateHook(target,reinterpret_cast<void*>(&RawWeaponHook),reinterpret_cast<void**>(&originalRawWeapon))==MH_OK&&
           MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalRawWeapon=nullptr;}
    }
    const auto weaponAllowed=image+(steam?0x19A810:0x19A6B0);
    constexpr unsigned char allowedRetail[]={0xA1,0x04,0x3E,0x79,0,0x8B,0x48,8,0x56,0xE8,0x52,0x3F,0xF9,0xFF,
        0x8B,0x4C,0x24,8,0x8B,0x49,0x10,0x6A,0};
    constexpr unsigned char allowedSteam[]={0xA1,0xA4,0x45,0x79,0,0x8B,0x48,8,0x56,0xE8,0x02,0x3E,0xF9,0xFF,
        0x8B,0x4C,0x24,8,0x8B,0x49,0x10,0x6A,0};
    if(findVisionObject&&findWitnessEye&&SameBytes(weaponAllowed,steam?allowedSteam:allowedRetail)){
        auto* target=reinterpret_cast<void*>(weaponAllowed);
        if(MH_CreateHook(target,reinterpret_cast<void*>(&WeaponAllowedHook),reinterpret_cast<void**>(&originalWeaponAllowed))==MH_OK&&
           MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalWeaponAllowed=nullptr;}
    }
    if(SameBytes(bodyAction,dragAction))registerBody=bodyAction;
    const auto issue=image+(steam?0x119970:0x119960);
    const auto drop=image+(steam?0x828F0:0x828E0);
    const auto pickup=image+(steam?0x740C0:0x740B0);
    constexpr unsigned char issuePrefix[]={0x53,0x56,0x57,0x8B,0xF9,0x8A,0x87,0x5E,7,0,0,0xB3,0x10,0x84,0xC3};
    constexpr unsigned char dropPrefix[]={0x53,0x56,0x8B,0xB4,0x24,0xE0,0xC9,0,0,0x8B,6,0x57,0x8B,0xF9};
    constexpr unsigned char pickupPrefix[]={0x53,0x56,0x8B,0xF1,0x8B,0x46,0x4C,0x85,0xC0,0x74,0x4C,0x8A,0x5C,0x24,0x0C};
    if(SameBytes(issue,issuePrefix)&&SameBytes(drop+10,dropPrefix)&&SameBytes(pickup,pickupPrefix)){
        guardLoadout=issue;guardDrop=drop;enablePickup=pickup;
        const auto finish=image+(steam?0x119FF0:0x119FE0);
        constexpr unsigned char finishPrefix[]={0x56,0x8B,0x74,0x24,8,0x85,0xF6,0x74,0x49,0x68,0xD2,7,0x10,0,0x8B,0xCE};
        if(SameBytes(finish,finishPrefix))guardFinishGunDrop=finish;
        const auto dropAll=image+(steam?0x119F80:0x119F70);
        constexpr unsigned char dropAllPrefix[]={0x56,0x8B,0xF1,0x8B,6,0x57,0xFF,0x90,0x28,4,0,0};
        if(SameBytes(dropAll,dropAllPrefix)){
            auto* target=reinterpret_cast<void*>(dropAll);
            if(MH_CreateHook(target,reinterpret_cast<void*>(&GuardDropAllHook),reinterpret_cast<void**>(&originalGuardDropAll))==MH_OK&&
               MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalGuardDropAll=nullptr;}
        }
    }
    constexpr unsigned char removeSignature[]={0x8B,0x44,0x24,4,0x56,0x50,0x8B,0xF1,0xE8,0xA3,0xFD,0xFF,0xFF,0x85,0xC0,0x74,8,0x50,0x8B,0xCE};
    if(SameBytes(removeComponent,removeSignature))removeRigidBody=removeComponent;
    GuardIndependentPair(steam);
    if(settings.enabled){
        constexpr unsigned char retailGrant[]={0x51,0xA1,0xDC,0x3D,0x79,0,0x8B,0x88,0xA5,0,0,0,0x56,0xE8,0x7E,0x1E,0xED,0xFF};
        constexpr unsigned char steamGrant[]={0x51,0xA1,0x7C,0x45,0x79,0,0x8B,0x88,0xA5,0,0,0,0x56,0xE8,0x7E,0x1E,0xED,0xFF};
        auto* target=reinterpret_cast<void*>(image+(steam?0x155AF0:0x155AE0));
        if(SameBytes(reinterpret_cast<std::uintptr_t>(target),steam?steamGrant:retailGrant)&&
           MH_CreateHook(target,reinterpret_cast<void*>(&GiveAllHook),reinterpret_cast<void**>(&originalGiveAll))==MH_OK&&
           MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalGiveAll=nullptr;}
    }
    constexpr unsigned char previousParticle[]={0x8B,0x44,0x24,4,0x8B,0x49,0x13,0x6B,0xC0,0x34,0x8D,0x44,8,0x18};
    tossAssistReady=SameBytes(image+(steam?0xDE0F0:0xDE0E0),previousParticle);
    wheelReady=Prefix(0x12AA90,select,sizeof(select))&&NativeInventoryView::Install(image,[](auto item,Vec3& centre,Vec3& extent){return ItemBounds(item,centre,extent);});
    constexpr unsigned char nightvisionToggle[]={0x51,0x56,0x8B,0xF1,0xE8,0xD7,0xC1,0xFF,0xFF,0x84,0xC0,0x75,0x55};
    if(Prefix(0x132370,nightvisionToggle,sizeof(nightvisionToggle)))toggleNightvision=NativeProfile::Address(image,0x132370);
    pairReady=Prefix(0x12BAD0,pair,sizeof(pair))&&Prefix(0x72BA0,create,sizeof(create))&&
        Prefix(0x76BD0,count,sizeof(count))&&Prefix(0x76BE0,chamber,sizeof(chamber))&&Prefix(0x10D720,dispose,sizeof(dispose))&&
        Prefix(0x78440,reserveSetter,sizeof(reserveSetter));
    installed=true;
    if(log)log("Native hand interactions enabled: real inventory/hand slots, native world drop and tracked ragdoll grip.");
    Publish();return true;
}
bool Enabled(){return installed.load()&&enabled.load();}
bool PrepareFinisher(std::uintptr_t player,std::uintptr_t item){
    if(!item)return false;
    if(!Enabled())return true;
    if(player!=currentPlayer||!lastInputTick||!Fresh(GetTickCount(),lastInputTick))return false;
    std::uint32_t held[2]{};
    if(!HandReferences(player,held)||Resolve(held[1])!=item||!Owned(player,held[1],item))return false;
    const auto kind=PhysicalTool(HeldItemType(item));
    if(kind==ToolKind::Stun)return false;
    if(kind==ToolKind::Blade||kind==ToolKind::ColdWeapon){
        // The stock targeting code resolves this same focus reference before
        // preparing a paired action. The later free-hit path also accepts
        // front targets, so reject them before forwarding the trigger.
        std::uint32_t reference=0;
        if(!Read(player+0x1314,reference))return false;
        const auto victim=Resolve(reference);
        if(!ActorStrikeTarget(victim))return false;
        const auto read=[](auto at,auto& value){return Read(at,value);};
        NativeBody::EyeAnchor body;
        CameraPose actor;
        if(!NativeBody::ReadEyeAnchor(image,victim,read,body,settings.unitsPerMetre)||
           !NativeBody::WorldRoot(player,read,actor))return false;
        auto approach=Subtract(actor.position,body.root.position);
        const float height=std::fabs(approach.y);
        approach.y=0.f;
        Vec3 direction;
        if(height>.65f*settings.unitsPerMetre||
           Dot(approach,approach)>1.10f*1.10f*settings.unitsPerMetre*settings.unitsPerMetre||
           !NativeArmMath::Unit(approach,direction)||Dot(direction,NativeBody::FaceForward(body))>-.55f)return false;
    }
    if(!Garrote(item)||!held[0]||held[0]==held[1])return true;
    // The right-hand wire animation needs the left hand as support.
    const auto left=Resolve(held[0]);
    if(!IndependentItem(left)||!Owned(player,held[0],left)||!CanMove(player,item))return false;
    receipt[0]={held[0],left};
    if(!Holster(player,0))return false;
    pendingDrop[0]={};motion[0]={};wheelDraw[0]=0;
    return true;
}
void ObserveNativeMenu(std::uintptr_t player) {
    if(player&&Enabled())menuObserved.store(player,std::memory_order_release);
}

void ObserveScriptedItemAction(std::uintptr_t player){
    if(!player||!Enabled())return;
    if(player==currentPlayer&&GetCurrentThreadId()==gameThread&&!scriptActive)RememberInterruptedItems(player);
    scriptedActionObserved.store(player,std::memory_order_release);
}

void ObserveActionMenu(std::uintptr_t player){
    if(!Enabled())return;
    const auto previous=actionMenuOwner.exchange(player,std::memory_order_acq_rel);
    if(player&&previous!=player)ObserveNativeMenu(player);
}
ContainerAction AvailableContainerAction(std::uintptr_t player){
    Receipt item;int side=-1;bool onGround=false;
    return Enabled()?ReadAvailableContainer(player,item,side,onGround):ContainerAction::None;
}
void RequestContainerAction(std::uintptr_t player,ContainerAction action){
    if(!Enabled()||action==ContainerAction::None)return;
    Receipt item;int side=-1;bool onGround=false;
    if(ReadAvailableContainer(player,item,side,onGround)!=action)return;
    AcquireSRWLockExclusive(&containerLock);
    containerRequest={player,action,item,GetTickCount()};
    ReleaseSRWLockExclusive(&containerLock);
}

void Tick(std::uintptr_t player,const Hands::TrackingFrame* controls,bool allowInteraction) {
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::Interactions));
    if(!Enabled()||!Player(player))return;
    ++stats.updates;gameThread=GetCurrentThreadId();
    if(currentPlayer!=player){
        scriptedFrames=NativeCamera::ScriptedFrames();scriptActive=checkReturnedItems=false;
        scriptCommandAt=0;
        interruptedHold[0]=interruptedHold[1]=scriptHolstered[0]=scriptHolstered[1]={};usedSyringe=false;
        scopedHold[0]=scopedHold[1]={};
        StopBody(player,0);StopBody(player,1);currentPlayer=player;
        UpdateFistLooks(GetTickCount(),true);
        flights={};knockouts={};lastStrike=0;
        AcquireSRWLockExclusive(&containerLock);rifleCase={};nearbyCase={};containerRequest={};ReleaseSRWLockExclusive(&containerLock);
        downedTargets={};downedCursor=0;nextDownedUpdate=nextBodyPoseCapture=0;
        strikes[0]=strikes[1]={};fistStrokes[0]=fistStrokes[1]={};stunHands[0]=stunHands[1]={};
        for(unsigned h=0;h<2;++h){receipt[h]={};gripState[h]={};motion[h]={};pendingThrows[h]={};pendingDraw[h]={};pendingDrop[h]={};wheelDraw[h]=0;}
        ClearWheel();ResetWalk();nextNearbyCase=0;
        holsterScene=0;issuedScene=0;ResetShoulders();
    }
    const DWORD now=GetTickCount();unsigned char blocked=1,dialog=1;
    const bool nativeInput=Read(player+0xB4E,blocked)&&!blocked&&Read(player+0x414,dialog)&&!dialog;
    const bool tracking=VRBridge::Requested()&&VRBridge::Ready();
    const bool gameplay=tracking&&NativeCamera::InputContext()==VRIPC::kInputGame;
    const bool action=NativeCamera::ActionViewActive();
    // Changing clothes can use the first-person camera throughout the action.
    const bool changingClothes=tracking&&NativeCameraOwned::ChangingClothes(image,player,
        [](auto at,auto& value){return Read(at,value);});
    const bool scripted=NativeCamera::CinematicActive()||changingClothes||(action&&!BodyHeld());
    const bool nativeMenu=tracking&&!gameplay;
    const bool sawMenu=menuObserved.exchange(0,std::memory_order_acq_rel)==player;
    const bool paused=scripted||nativeMenu;
    const bool pauseChanged=paused!=scriptActive;
    const auto stamp=NativeCamera::ScriptedFrames();
    const bool sawAction=scriptedActionObserved.exchange(0,std::memory_order_acq_rel)==player;
    const bool actionFramesChanged=stamp!=scriptedFrames&&!BodyHeld();
    if(sawAction)scriptCommandAt=now;
    if(!paused&&pauseChanged)scriptCommandAt=0;
    if(sawAction||actionFramesChanged||(!paused&&pauseChanged))checkReturnedItems=true;
    std::uint32_t occupied[2]{};
    if((paused||sawMenu||sawAction||actionFramesChanged)&&!scriptActive)RememberInterruptedItems(player);
    scriptedFrames=stamp;scriptActive=paused;
    const bool base=gameplay&&nativeInput&&allowInteraction&&!scripted&&
        controls&&controls->present&&controls->mounted&&Hands::Fresh(controls->head,now);
    stats.active=base;lastInputTick=base?now:0;
    std::uintptr_t root=0;
    if(Read(Database()+0xAD8,root)&&root&&root!=holsterScene){
        if(holsterScene){
            UpdateFistLooks(now,true);
            nextNearbyCase=0;
            interruptedHold[0]=interruptedHold[1]=scriptHolstered[0]=scriptHolstered[1]={};usedSyringe=checkReturnedItems=false;
            scopedHold[0]=scopedHold[1]={};
            scriptCommandAt=0;
        }
        holsterScene=root;ResetShoulders();
    }
    UpdateFistLooks(now,!gameplay);
    FinishUsedSyringe(player,base);
    // Some original action messages start a script on the following updates.
    const bool waitingForScript=scriptCommandAt&&now-scriptCommandAt<180u;
    if(base&&checkReturnedItems&&!waitingForScript&&HandReferences(player,occupied)){
        // A script can hand back a different prop than the one it took.
        // Adopt the live result before deciding whether Grip held it over.
        for(unsigned h=0;h<2;++h){
            const Receipt returned{occupied[h],Resolve(occupied[h])};
            if((h||occupied[0]!=occupied[1])&&IndependentItem(returned.object)&&Owned(player,returned.reference,returned.object))
                interruptedHold[h]=returned;
        }
        checkReturnedItems=false;
        scriptCommandAt=0;
    }
    ObserveRifleCase(player);
    if(base&&root&&!waitingForScript&&!checkReturnedItems&&
       (!nextShoulderReconcile||static_cast<LONG>(now-nextShoulderReconcile)>=0)){
        nextShoulderReconcile=now+(ReconcileShoulders(player)?1000u:250u);
    }
    SampleHistory(player,root,now);
    if(base&&root&&issuedScene!=root&&NativeReload::PhysicalEnabled()){
        issuedScene=root;
        const auto restored=savedInventoryTick.exchange(0);
        if(!restored||now-restored>8000)ReadyNewFirearms(player);
    }
    if(pauseChanged)RecordHistory(paused?"input.suspend":"input.resume",scripted?"scripted action":nativeMenu?"native menu":"gameplay");
    // A sleeping controller or two occupied hands cannot pick up a world
    // object. Avoid walking every NPC/geometry node in those common states.
    const bool previouslyChoosing=wheel.open!=0;
    const bool wheelInput=base&&!BodyHeld()&&controls->hands[0].inputValid&&
        (previouslyChoosing||Hands::Fresh(controls->hands[0].pose,now));
    UpdateWheel(player,now,wheelInput);
    if(previouslyChoosing!=(wheel.open!=0))RecordHistory(wheel.open?"inventory.open":"inventory.close","action wheel");
    NativeHands::VisualTargets targets;
    const bool pose=NativeHands::GetVisualTargets(targets)&&targets.player==player&&Fresh(now,targets.tick);
    NativeRig::VisualFrame solved;
    const bool haveRig=pose&&NativeRig::VisualSnapshot(solved)&&solved.player==player&&Fresh(now,solved.tick);
    if(wheel.open){
        if(pose&&targets.active[0])
            NativeInventoryView::FollowPalm(haveRig&&solved.arm[0].active?solved.arm[0].wrist:targets.freePose[0],
                                            targets.headPose,settings.unitsPerMetre);
        else NativeInventoryView::presentationValid=false;
        const auto& hand=controls->hands[1];
        if(!hand.inputValid)wheelScroll.Reset();
        const int step=hand.inputValid?wheelScroll.Update(hand.stick[0],hand.stick[1]):0;
        if(!NativeInventoryView::Step(step)||!NativeInventoryView::Snapshot(wheel))ClearWheel();
        else if(settings.history&&step&&InventoryWheel::Valid(wheel)){
            const auto selected=wheel.items[wheel.selected].reference;
            RecordHistory("inventory.select","stick",-1,{selected,Resolve(selected)},0,0,step);
        }
    }
    const bool choosing=wheel.open!=0;
    const bool actionMenu=actionMenuOwner.load(std::memory_order_acquire)==player;
    bool wheelChanged=false;
    std::array<std::uint32_t,2> returned{};
    if(base&&!choosing&&HandReferences(player,occupied)){
        bool searching=false;
        for(unsigned h=0;h<2;++h)searching=searching||(!occupied[h]&&controls->hands[h].inputValid&&Hands::Fresh(controls->hands[h].pose,now));
        if(searching||throwDamageReady||settings.handContacts)Scan(player,now);
    }
    UpdateNearbyCase(player,base&&pose&&!choosing?&targets.headPose:nullptr,now);
    if(base&&!choosing)UseContainer(player,now);
    auto reachTargets=targets;
    if(haveRig){
        for(unsigned h=0;h<2;++h)if(solved.arm[h].active&&
           DistanceSquared(targets.pose[h].position,solved.arm[h].wrist.position)<.0225f*settings.unitsPerMetre*settings.unitsPerMetre)
            reachTargets.pose[h].position=solved.arm[h].wrist.position;
    }
    if(base&&pose&&!choosing)UpdatePickupHint(player,now,reachTargets,*controls);
    else {ResetPickupFocus();stats.candidate[0]=stats.candidate[1]=0;}
    bool shouldersChecked=false;
    const auto foregrip=NativeTwoHand::Snapshot();
    for(int h=0;h<2;++h) {
        const bool valid=base&&controls->hands[h].inputValid&&Hands::Fresh(controls->hands[h].pose,now);
        const bool closedFist=valid&&controls->hands[h].grip>.57f;
        if(valid&&!receipt[h].reference&&!interruptedHold[h].reference&&HandReferences(player,occupied)&&
           occupied[h]&&(h||occupied[0]!=occupied[1])){
            const auto item=Resolve(occupied[h]);
            if((ShoulderRequired(item)||HookOrSyringe(item))&&IndependentItem(item)&&Owned(player,occupied[h],item))
                interruptedHold[h]={occupied[h],item};
        }
        // Keep the gun through the action list. Its Inventory entry still
        // uses the wheel's normal grip and return transactions.
        if(valid&&waitingForScript&&!choosing)continue;
        if(valid&&actionMenu&&!choosing&&interruptedHold[h].reference)continue;
        if(valid&&!actionMenu&&!choosing&&!checkReturnedItems&&RecoverScriptHolster(player,h))continue;
        if(valid&&!actionMenu&&!checkReturnedItems&&ResumeHeldItem(player,h,controls->hands[h].grip))continue;
        const bool ammo=CarryingAmmo(player,receipt[h]);
        if(ammo&&valid&&pose&&targets.active[h]&&(!haveRig||!solved.arm[h].active))
            MoveAmmoBox(static_cast<unsigned>(h),targets.pose[h]);
        const bool focusedItem=nearHand[h].candidate.reference&&!nearHand[h].candidate.body;
        const bool aimingAtFloor=nearHand[h].aimedFloor;
        const bool gripReserved=ForegripContact(player,foregrip,h)||NativeReload::OwnsGrip(player,h)||
            NativeReload::SparePocketFocus(player,h);
        const int slot=valid&&pose&&targets.active[h]&&!BodyHeld()&&!aimingAtFloor&&
            !NativeCamera::ActionViewActive()&&(ammo||!gripReserved)?HolsterAt(targets,h,holsterHover[h]):-1;
        if(slot>=0&&!shouldersChecked&&HandReferences(player,occupied)){
            PruneShoulders(player,occupied);shouldersChecked=true;
        }
        const int stowAtHolster=slot>=0&&HeldItemType(receipt[h].object)?slot:-1;
        const auto holster=slot>=0?ShoulderItem(slot):Receipt{};
        const bool drawAtHolster=!choosing&&holster.reference&&HandReferences(player,occupied)&&!occupied[h]&&!receipt[h].reference;
        const int hover=drawAtHolster?slot:stowAtHolster;
        if(hover>=0&&hover!=holsterHover[h]&&!(drawAtHolster&&closedFist)&&settings.holsterSound)
            settings.holsterSound(false,static_cast<unsigned>(hover));
        holsterHover[h]=hover;
        auto& grip=gripState[h];
        const float gripValue=valid?controls->hands[h].grip:0.f;
        if(gameplay&&!allowInteraction&&!paused&&!settings.toggleWeaponGrip&&receipt[h].reference&&
           !SameItem(scopedHold[h],receipt[h])&&
           NativeScope::OwnsWeapon(player,receipt[h].object))
            scopedHold[h]=receipt[h];
        if(valid&&scopedHold[h].reference&&std::isfinite(gripValue)&&gripValue>=0.f&&gripValue<=1.f){
            // The optic suspended world input. Resume the rifle's hold so the
            // normal two-sample release can distinguish open Grip from noise.
            if(!settings.toggleWeaponGrip&&SameItem(scopedHold[h],receipt[h]))grip={player,false,true};
            scopedHold[h]={};
        }
        const bool wasReleasing=grip.releasePending;
        const bool recoveringGrip=grip.confirmHeld;
        const auto edge=Step(grip,player,valid,gripValue,valid?controls->hands[h].pose.tick:0);
        if((grip.releasePending||edge.released)&&!wasReleasing){
            releaseInWheel[h]=choosing||previouslyChoosing;releaseInHolster[h]=stowAtHolster;
        }
        if(!valid) {
            motion[h]={};strikes[h]={};stunHands[h]={};
            if(settings.toggleWeaponGrip&&!ammo){receipt[h]={};grip.held=false;grip.confirmHeld=false;}
            if(!allowInteraction)pendingDraw[h]={};
            if(bodyHolds[h].reference&&(!base||!Fresh(now,bodyHolds[h].updated,150)))StopBody(player,h);
            continue;
        }
        if(edge.pressed&&!receipt[h].reference)motion[h]={};
        if(!grip.releasePending&&!edge.released&&(grip.held||(settings.toggleWeaponGrip&&receipt[h].reference))){
            const auto& source=controls->hands[h].pose;
            const auto* r=source.rotation;
            Track(motion[h],{source.position[0],source.position[1],source.position[2]},source.tick,1.f,
                {{r[6],r[7],r[8]},{r[3],r[4],r[5]},{r[0],r[1],r[2]}});
        }
        ReleaseImpulse impulse;
        if((edge.released||(edge.pressed&&settings.toggleWeaponGrip))&&pose&&settings.throws&&
           ReleaseVelocity(motion[h],edge.released?grip.releaseTick:now,settings.maximumThrowMetresPerSecond,impulse.velocity)){
            const auto vertical=impulse.velocity.y;
            impulse.velocity=MapTracking(targets.trackingSpace,{impulse.velocity.x,0.f,impulse.velocity.z});
            impulse.velocity.y=vertical;
            impulse.spin=Scale(MapTracking(targets.trackingSpace,motion[h].spin),-.54f);
            impulse.thrown=true;
        }
        const auto heldReference=receipt[h].reference;
        const bool wheelItem=heldReference&&wheelDraw[h]==heldReference;
        const bool releasedWithWheel=heldReference&&previouslyChoosing&&!choosing&&
            std::isfinite(controls->hands[h].grip)&&controls->hands[h].grip<=.25f;
        if(edge.released||releasedWithWheel||(recoveringGrip&&!grip.held&&(wheelItem||ammo||Crate(receipt[h].object)))){
            if(bodyHolds[h].reference)StopBody(player,h);
            else if(!settings.toggleWeaponGrip&&heldReference){
                int holsterRelease=-1;
                if(!recoveringGrip)holsterRelease=wasReleasing||edge.released?releaseInHolster[h]:stowAtHolster;
                const bool returnToWheel=holsterRelease<0&&
                    (!recoveringGrip?(releaseInWheel[h]||choosing||previouslyChoosing):wheelItem);
                // A release already inside the shoulder holster is a stow.
                // Fast motion while reaching for it must never launch a gun.
                pendingDrop[h]={heldReference,now,impulse,returnToWheel,holsterRelease};
                RecordHistory("grip.release",holsterRelease>=0?"shoulder":returnToWheel?"wheel":"world",h,receipt[h],0,0,holsterRelease);
            }
        }
        // Once the wheel has closed with Grip still down, release acts as a
        // world drop. A release already in flight keeps its wheel destination.
        if(!choosing&&!previouslyChoosing&&!grip.releasePending&&grip.held&&!pendingDrop[h].reference)
            wheelDraw[h]=0;
        const bool receivingWeapon=edge.pressed&&!choosing&&!actionMenu&&!aimingAtFloor&&!drawAtHolster&&pose&&
            !NativeCamera::ActionViewActive()&&WeaponWithinHandoffReach(player,1-h,reachTargets,foregrip);
        const bool removedGoggles=edge.pressed&&!receivingWeapon&&!ammo&&!choosing&&!BodyHeld()&&!NativeCamera::ActionViewActive()&&
            !focusedItem&&!gripReserved&&RemoveNightvision(player,h,*controls);
        if(edge.pressed&&!receivingWeapon&&!removedGoggles&&(ammo||!gripReserved)&&!bodyHolds[h].reference&&
           (!NativeCamera::ActionViewActive()||BodyHeld())&&pose&&targets.active[h]){
            pendingDrop[h]={};
            if(settings.history){
                const auto selected=choosing&&InventoryWheel::Valid(wheel)?wheel.items[wheel.selected].reference:0;
                RecordHistory("grip.press",choosing?"wheel":slot>=0?"shoulder":"world",h,
                              selected?Receipt{selected,Resolve(selected)}:drawAtHolster?holster:receipt[h],0,0,slot);
            }
            if(choosing){
                if(settings.toggleWeaponGrip&&receipt[h].reference){
                    const bool firearm=FirearmType(receipt[h].object)!=0;
                    if(stowAtHolster>=0?Holster(player,h,stowAtHolster):StowFromWheel(player,h)){
                        wheelChanged=true;returned[h]=heldReference;
                        if(stowAtHolster<0&&settings.inventorySound)settings.inventorySound(true,firearm,h);
                    }
                }else if(InventoryWheel::Valid(wheel)&&EquipFromWheel(player,wheel.items[wheel.selected].reference,h)){
                    wheelDraw[h]=receipt[h].reference;
                    if(wheelDraw[h]&&settings.inventorySound)
                        settings.inventorySound(false,FirearmType(receipt[h].object)!=0,h);
                    motion[h]={};wheelChanged=true;
                }
            }else if(settings.toggleWeaponGrip&&receipt[h].reference){
                if(stowAtHolster>=0)Holster(player,h,stowAtHolster);
                else Drop(player,h,impulse);
            }else if(focusedItem)Grab(player,h,reachTargets);
            else if(drawAtHolster){
                if(EquipImpl(player,holster.reference,h,false)&&settings.holsterSound)
                    settings.holsterSound(true,static_cast<unsigned>(slot));
            }else if(!TransferNearbyPillow(player,h,reachTargets))Grab(player,h,reachTargets);
        }
        if(bodyHolds[h].reference){
            if(!grip.held||((!pose||!targets.active[h])&&!Fresh(now,bodyHolds[h].updated,150)))StopBody(player,h);
            else if(pose&&targets.active[h]){
                const auto& wrist=targets.freePose[h];
                // The solver pins the center of the limb. Keep that center
                // outside the palm and approach with the same damped pull.
                const auto gripPoint=Add(wrist.position,Scale(Add(Scale(wrist.basis.right,.06f),
                    Scale(wrist.basis.forward,.045f)),settings.unitsPerMetre));
                PullBody(player,h,gripPoint,now,&targets.headPose);
            }
        }
        // Native scripts/inventory own their item changes. Do not resurrect a
        // stale receipt or re-attach an object behind a scripted animation.
        std::uint32_t held[2]{};
        if(receipt[h].reference&&!CarryingAmmo(player,receipt[h])&&
           (!HandReferences(player,held)||held[h]!=receipt[h].reference||!Owned(player,receipt[h].reference,receipt[h].object))){
            RecordHistory("hand.detached","native hand changed",h,receipt[h],held[h]);
            receipt[h]={};
        }
        auto& drawing=pendingDraw[h];
        if(drawing.reference){
            if(!Fresh(now,drawing.tick,1800))drawing={};
            else if(HandReferences(player,held)&&held[h]==drawing.reference&&Owned(player,drawing.reference,Resolve(drawing.reference))){
                receipt[h]={drawing.reference,Resolve(drawing.reference)};
                RecordHistory("inventory.draw","native draw completed",h,receipt[h]);
                if(drawing.fromWheel){
                    wheelDraw[h]=receipt[h].reference;
                    if(settings.inventorySound)settings.inventorySound(false,FirearmType(receipt[h].object)!=0,h);
                }
                if(!settings.toggleWeaponGrip&&!gripState[h].held)
                    pendingDrop[h]={receipt[h].reference,now,{},drawing.fromWheel};
                drawing={};
            }
        }
        auto& releasing=pendingDrop[h];
        if(releasing.reference){
            if(releasing.reference!=receipt[h].reference)releasing={};
            else if(releasing.holster<0&&!releasing.stow&&!choosing&&!actionMenu&&pose&&
                    !NativeCamera::ActionViewActive()&&TryWeaponHandoff(player,h,reachTargets,*controls,foregrip,now))releasing={};
            else if(CanMove(player,receipt[h].object)){
                if(!Fresh(now,releasing.tick,180))releasing.impulse={};
                const bool firearm=FirearmType(receipt[h].object)!=0;
                const bool committed=releasing.holster>=0?Holster(player,h,releasing.holster):
                    releasing.stow?StowFromWheel(player,h):Drop(player,h,releasing.impulse);
                if(committed&&(releasing.stow||releasing.holster>=0)){
                    wheelChanged=true;returned[h]=releasing.reference;
                    if(releasing.stow&&settings.inventorySound)settings.inventorySound(true,firearm,h);
                }
                if(committed||!receipt[h].reference){releasing={};wheelDraw[h]=0;}
            }
        }
        if(edge.released&&!settings.toggleWeaponGrip)motion[h]={};
        if(throwDamageReady&&!ammo&&!choosing&&pose&&reachTargets.active[h]&&!NativeCamera::ActionViewActive()&&
           HandReferences(player,held)){
            const auto& toolWrist=haveRig&&solved.arm[h].active?solved.arm[h].wrist:reachTargets.pose[h];
            if(actionMenu)stunHands[h]={};
            else if(TickStun(player,h,held[h],toolWrist,targets.headPose,controls->hands[h].trigger,now))continue;
            const auto& swingWrist=held[h]?reachTargets.pose[h]:targets.freePose[h];
            Swing(player,h,controls->hands[h].pose,swingWrist,held[h],now,closedFist);
        }else{
            strikes[h]={};fistStrokes[h]={};stunHands[h]={};
        }
    }
    std::uint32_t wheelHands[2]{};
    if(choosing&&HandReferences(player,wheelHands)){
        const std::array<std::uint32_t,4> current{wheelHands[0],wheelHands[1],pendingDraw[0].reference,pendingDraw[1].reference};
        wheelChanged=wheelChanged||current!=excludedFromWheel;
    }
    if(choosing&&wheelChanged){
        const auto selected=InventoryWheel::Valid(wheel)?wheel.items[wheel.selected].reference:0;
        if(!RebuildWheel(player,selected,returned))ClearWheel();
    }else if(returned[0]||returned[1]){
        std::vector<std::uint32_t> allowed;
        InventoryFirearms(player,allowed,returned);
    }
    if(gameplay){
        UpdateKnockouts(now);
        UpdateDownedTargets(now);
        if(settings.bodyDragging&&root)CaptureDownedBodyPoses(now,root);
    }
    ThrowUpdates(player,gameplay);
    AcquireSRWLockExclusive(&wheelLock);
    if(wheel.open||publishedWheel.open)publishedWheel=wheel;
    ReleaseSRWLockExclusive(&wheelLock);
    Publish();
}
bool Equip(std::uintptr_t player,std::uint32_t reference,int hand) {
    if(!Enabled()||GetCurrentThreadId()!=gameThread||!lastInputTick||!Fresh(GetTickCount(),lastInputTick)||NativeCamera::InputContext()!=VRIPC::kInputGame||NativeCamera::ActionViewActive())return false;
    const bool result=EquipImpl(player,reference,hand,false);Publish();return result;
}
bool WheelAvailable(){return Enabled()&&wheelReady;}
void ObserveSavedInventory(){savedInventoryTick.store(GetTickCount());}
bool AmmoGrip(std::uintptr_t player,unsigned side,NativeHandGeometry::AmmoBox& shape){
    if(side>1||!Enabled()||player!=currentPlayer||GetCurrentThreadId()!=gameThread||
       !CarryingAmmo(player,receipt[side]))return false;
    shape=ammoGripShape[side];
    return true;
}
void FollowAmmoGrip(std::uintptr_t player,unsigned side,const CameraPose& wrist){
    NativeHandGeometry::AmmoBox box;
    if(AmmoGrip(player,side,box))MoveAmmoBox(side,wrist);
}
bool ContactAmmoOffsets(std::uintptr_t player,unsigned side,NativeHandContact::Shape& shape){
    NativeHandGeometry::AmmoBox box;
    if(!AmmoGrip(player,side,box))return false;
    const auto units=settings.unitsPerMetre;
    shape.AddBounds(NativeHandGeometry::AmmoMount(box,units),{},Scale(box.extent,units));
    return true;
}
void ContactBodies(std::uintptr_t player,Vec3 reachOrigin,NativeHandContact::Bodies& bodies){
    if(!Enabled()||player!=currentPlayer||GetCurrentThreadId()!=gameThread||!Finite(reachOrigin))return;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto units=settings.unitsPerMetre;
    struct Nearby {
        struct Entry {std::uint32_t ref=0;float distance=INFINITY;};
        std::array<Entry,9> actors{};
        std::uintptr_t player=0,scene=0;
        DWORD tick=0;
        Vec3 centre{};
    };
    static thread_local Nearby nearby;
    const DWORD now=GetTickCount();
    if(nearby.player!=player||nearby.scene!=sceneRoot||now-nearby.tick>=80||
       DistanceSquared(nearby.centre,reachOrigin)>.09f*units*units){
        nearby={};nearby.player=player;nearby.scene=sceneRoot;nearby.tick=now;nearby.centre=reachOrigin;
        for(unsigned n=0;n<strikeActorCount;++n){
            const auto ref=strikeActors[n];
            const auto actor=Resolve(ref);
            CameraPose root;
            if(!actor||actor==player||!NativeBody::WorldRoot(actor,read,root))continue;
            auto delta=Subtract(root.position,reachOrigin);
            const auto distance=delta.x*delta.x+delta.z*delta.z;
            if(std::fabs(delta.y)>2.9f*units||distance>6.25f*units*units)continue;
            auto spot=std::find_if(nearby.actors.begin(),nearby.actors.end(),
                [&](const auto& entry){return distance<entry.distance;});
            if(spot!=nearby.actors.end()){
                std::move_backward(spot,nearby.actors.end()-1,nearby.actors.end());
                *spot={ref,distance};
            }
        }
    }
    for(const auto& entry:nearby.actors){
        if(!entry.ref)break;
        const auto actor=Resolve(entry.ref);
        unsigned char state=0;
        NativeBody::EyeAnchor eye;
        if(!actor||actor==player||!Read(actor+0x75E,state)||(state&8)||ScriptedOrtmeyerCorpse(actor)||
           DragAvailable(actor)||!NativeBody::ReadEyeAnchor(image,actor,read,eye,units))continue;
        // Use one root-centered torso volume. Animated arms and the native
        // combat sweeps can move independently without dragging the wrists.
        const float height=std::clamp(eye.headWorld.y-eye.root.position.y,.65f*units,1.85f*units);
        bodies.Add(entry.ref,Add(eye.root.position,{0,.32f*height,0}),
            Add(eye.root.position,{0,.82f*height,0}),.17f*units);
    }
}
std::uint32_t ContactBodyToIgnore(std::uintptr_t player,unsigned side){
    return side<2&&player==currentPlayer&&GetCurrentThreadId()==gameThread&&OwnBodyPin(bodyHolds[side])?
        bodyHolds[side].reference:0;
}
bool ContactItemBounds(std::uintptr_t item,Vec3& centre,Vec3& extent){
    return ItemBounds(item,centre,extent,true);
}
bool ContactOffsets(std::uintptr_t player,unsigned hand,std::uint32_t reference,NativeHandContact::Shape& shape,
                    const CameraPose& wrist,const CameraPose& head){
    if(!installed||hand>1||!reference)return false;
    const auto item=Resolve(reference);
    if(!item||FirearmType(item)||!Owned(player,reference,item))return false;
    CameraPose model;
    Vec3 centre,extent,grasp;
    if(!ContactItemBounds(item,centre,extent))return false;
    if(ContainerUse(item)==ContainerAction::UnpackShotgun){
        CameraPose box;
        if(!NativeWeaponMath::FlowerBoxGrip(wrist,head,settings.unitsPerMetre,box))return false;
        const auto inverse=NativeWeaponMath::Inverse(wrist.basis);
        model={NativeWeaponMath::Compose(box.basis,inverse),
               NativeWeaponMath::Transform(inverse,Subtract(box.position,wrist.position))};
        shape={};shape.AddBounds(model,centre,extent);return true;
    }
    if(!HeldToolPose(player,static_cast<int>(hand),item,reference,NativeHandContact::LocalWrist,model,grasp))return false;
    const auto tool=PhysicalTool(HeldItemType(item));
    shape={};
    if(tool==ToolKind::Stun){
        for(const auto tip:NativeWeaponMath::StunGunElectrodes)
            shape.Push(Add(model.position,NativeWeaponMath::Transform(model.basis,tip)));
    }else{
        const auto tip=ToolTip(centre,extent,grasp);
        shape.Push(Add(model.position,NativeWeaponMath::Transform(model.basis,tip)));
    }
    shape.AddBounds(model,centre,extent);
    return true;
}
bool ReplacesPickup(std::uint32_t command){
    if(!Enabled()||!command||!VRBridge::Requested()||!VRBridge::Ready()||
       NativeCamera::InputContext()!=VRIPC::kInputGame)return false;
    // ActionDisplay's command is the same generation-checked component
    // token used by CUI's stock selection handler.
    const auto action=NativeReference::ActionComponent(image,command,[](auto at,auto& value){return Read(at,value);});
    std::uintptr_t owner=0,table=0;
    std::uint32_t kind=0;
    if(!action||!Read(action,table)||table!=NativeProfile::Address(image,0x31A310)||
       !Read(action+0x3C,kind)||(kind!=0&&kind!=9)||!Read(action+4,owner)||!owner)return false;
    // Only the owner's reciprocal action slots describe pickup or dragging.
    // The optional action payload is script-specific and can contain floats.
    if(kind==0){
        if(!sendLevelPickup||!WorldItem(owner,true)||
           (!IndependentItem(owner)&&!(pairReady&&PairedFirearm(owner))&&!AmmoBoxType(owner)))return false;
    }else if(!settings.bodyDragging||!BodyOwner(owner)||!DragAvailable(owner))return false;
    const auto findAction=reinterpret_cast<ActionFn>(NativeProfile::Address(image,0x73EE0));
    if(findAction(reinterpret_cast<void*>(owner),kind)!=action)return false;
    if(kind==0)++stats.replacedPickupActions;
    return true;
}
void SetWheelPreview(std::uintptr_t player){
    AcquireSRWLockExclusive(&wheelLock);wheelRequest={player,GetTickCount()};ReleaseSRWLockExclusive(&wheelLock);
}
InventoryWheel::View WheelView(){
    AcquireSRWLockShared(&wheelLock);const auto snapshot=publishedWheel;ReleaseSRWLockShared(&wheelLock);return snapshot;
}
bool ReadPickupHint(PickupHint& hint){
    AcquireSRWLockShared(&statsLock);hint=publishedHint;ReleaseSRWLockShared(&statsLock);
    return hint.equipment.reference&&hint.equipment.caption[0]&&Fresh(GetTickCount(),hint.tick,100);
}
bool EquipmentFor(std::uintptr_t player,std::uint32_t ref,Equipment& output){
    const auto item=Resolve(ref);
    if(!PlayerOwns(player,ref,item))return false;
    const auto firearm=FirearmType(item);
    const auto type=firearm?firearm:HeldItemType(item);
    if(!type)return false;
    Equipment result;result.reference=ref;result.iconBatch=PickupIconBatch(type);
    if(!NativeInventoryView::ItemCaption(Database(),type,result.caption,firearm&&IndependentItem(item))&&!result.iconBatch)return false;
    result.firearm=firearm;
    if(firearm)ReadEquipmentAmmo(player,item,result);
    output=result;
    return true;
}
bool ReadEquipment(std::uintptr_t player,int hand,Equipment& output){
    output={};
    std::uint32_t refs[2]{};
    if(!Enabled()||hand<0||hand>1||!Player(player)||!HandReferences(player,refs))return false;
    if(CarryingAmmo(player,receipt[hand]))return EquipmentFor(player,receipt[hand].reference,output);
    if(!refs[hand]||(!hand&&Resolve(refs[0])==Resolve(refs[1])))return false;
    Equipment item;
    if(!EquipmentFor(player,refs[hand],item))return false;
    output=item;
    return true;
}
bool ReadWheelEquipment(std::uintptr_t player,std::uint32_t reference,Equipment& output){
    if(!reference||!Enabled()||!Player(player)||!InventoryWheel::Valid(wheel))return false;
    if(EquipmentFor(player,reference,output))return true;
    const auto entry=std::find_if(wheel.items,wheel.items+wheel.count,[&](const auto& row){return row.reference==reference;});
    if(entry==wheel.items+wheel.count)return false;
    const auto& selected=*entry;
    const auto item=Resolve(selected.reference);
    if(!PlayerOwns(player,selected.reference,item))return false;
    Equipment result;
    if(!WideCharToMultiByte(CP_ACP,0,selected.caption,-1,result.caption,sizeof(result.caption),nullptr,nullptr))return false;
    result.reference=selected.reference;
    result.iconBatch=PickupIconBatch(HeldItemType(item));
    output=result;
    return true;
}
Stats Snapshot(){AcquireSRWLockShared(&statsLock);auto result=published;ReleaseSRWLockShared(&statsLock);result.scanTime=scanTime.Snapshot();return result;}
bool PopHistoryEvent(NativeInteractionHistory::Event& event){
    AcquireSRWLockExclusive(&historyLock);
    const bool present=historyEvents.Pop(event);
    ReleaseSRWLockExclusive(&historyLock);
    return present;
}
std::uint64_t HistoryDropped(){
    AcquireSRWLockShared(&historyLock);
    const auto dropped=historyEvents.Dropped();
    ReleaseSRWLockShared(&historyLock);
    return dropped;
}
} // namespace NativeInteractions

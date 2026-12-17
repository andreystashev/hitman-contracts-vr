#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "native_scope.hpp"
#include "native_scope_math.hpp"
#include "native_weapon_math.hpp"
#include "native_weapon.hpp"
#include "game/character/native_hands.hpp"
#include "game/camera/native_camera.hpp"
#include "native_two_hand.hpp"
#include "native_reload.hpp"
#include "game/core/native_perf.hpp"
#include "game/core/vr_bridge.hpp"
#include <atomic>
#include <cstring>
#include "MinHook.h"

static_assert(sizeof(void*)==4,"Native ScopeCamera requires x86");
namespace {
std::uintptr_t image=0;
NativeScope::Settings settings;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> binocularViews{0},binocularTurns{0};
std::atomic<std::uint64_t> nativeEntryBlocked{0};
std::atomic<std::uint64_t> nativeFireBlocked{0};
SRWLOCK lock=SRWLOCK_INIT;
NativeScope::Stats stats;
NativeScopeMath::Gesture gesture;
NativeScopeMath::Gesture binocularGesture;
unsigned binocularHand=0;
NativeScopeMath::Orientation orientation;
NativeScopeMath::Orientation headOrientation;
std::uintptr_t mappedPlayer=0,mappedWeapon=0;
std::uint32_t mappedTick=0,steeringTick=0;
LONG mappedRecenter=0;
NativeCameraMath::Basis steering;
NativeCameraMath::CameraPose optical;
bool opticalValid=false;
DWORD opticalTick=0;
// Resolved only on the player-update thread. Render/worker classification
// validates this identity by reads, without calling FindComponent there.
std::uintptr_t scopePlayer=0,scopeEntity=0,scopeComponent=0;
std::uint32_t scopeReference=0;
std::uintptr_t binocularGeometry=0;
std::uint32_t binocularReference=0;
Hands::Pose binocularHead;
bool binocularHeadValid=false,binocularFromGameplay=false;
LONG binocularHeadRecenter=0,binocularMapRecenter=0;
NativeScopeMath::Orientation binocularMap;
struct GameplayView {
    NativeScopeMath::Orientation orientation;
    NativeCameraMath::Vec3 position{};
    std::uintptr_t player=0;
    LONG recenter=0;
    DWORD tick=0;
} gameplayView;
NativeCameraMath::Vec3 binocularOrigin{};
std::uintptr_t binocularMapPlayer=0,binocularMapEntity=0;
std::uint32_t binocularMapReference=0;
NativeCameraMath::Basis lastBinocularBasis;
bool haveLastBinocularBasis=false;
struct PendingEntry {
    std::uintptr_t player=0,weapon=0,entity=0,component=0;
    std::uint32_t reference=0,tick=0;
    LONG recenter=0;
    bool Matches(std::uintptr_t p,std::uintptr_t w,std::uintptr_t e,std::uintptr_t c,std::uint32_t r,LONG a)const {
        return player&&player==p&&weapon==w&&entity==e&&component==c&&reference==r&&recenter==a;
    }
} pendingEntry;
struct ReloadButton {
    std::uintptr_t player=0,weapon=0;LONG recenter=0;DWORD tick=0;
    bool armed=false,closed=false;
    bool Step(std::uintptr_t p,std::uintptr_t w,LONG a,DWORD now,bool valid,bool pressed) {
        if(player!=p||weapon!=w||recenter!=a){*this={};player=p;weapon=w;recenter=a;}
        if(tick&&now-tick>100)armed=false;
        tick=now;
        if(!valid){armed=false;return false;}
        if(!pressed){armed=true;return false;}
        if(!armed)return false;
        armed=false;return true;
    }
} reloadButton;
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using FindFn=std::uintptr_t(__thiscall*)(void*,const char*);
using BoolFn=bool(__thiscall*)(void*);
BoolFn originalEnter=nullptr;
using HeldItem=std::uintptr_t(__thiscall*)(void*);
HeldItem originalRightItem=nullptr;
std::uintptr_t scopeItemCaller=0;
using FireMessageFn=void(__thiscall*)(void*);
FireMessageFn originalFireMessage=nullptr;
using SendFn=void(__thiscall*)(void*,void*,std::uint32_t,void*);
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t size){ return size<=64&&NativeProfile::Match(image,rva,expected,size); }
std::uintptr_t Resolve(std::uint32_t ref){const auto db=ref?NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);}):0;
    return db?reinterpret_cast<ResolveFn>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(db),ref):0;}
bool Current(std::uintptr_t player){std::uintptr_t data=0,current=0,vt=0;return player&&Read(NativeProfile::Address(image,0x393E04),data)&&Read(data+8,current)&&current==player&&Read(player,vt)&&vt==NativeProfile::Address(image,0x323D80);}
bool Mode(std::uintptr_t player){unsigned char scope=0;return Current(player)&&Read(player+0x13F7,scope)&&scope==1;}
bool ScopedWeapon(std::uintptr_t player,std::uintptr_t item){
    std::uintptr_t vt=0;std::uint32_t owner=0;
    if(!item||!NativeWeaponMath::WeaponClass(item,[](std::uintptr_t at,auto& value){return Read(at,value);})||
       !Read(item+0x50,owner)||Resolve(owner)!=player||!Read(item,vt)||
       NativeWeaponMath::OwnedHand(player,item,NativeProfile::Address(image,0x319178),[](auto at,auto& value){return Read(at,value);},Resolve)<0)return false;
    std::uintptr_t start=0;
    // Only the exact retail native scoped-weapon entry adapter. It performs
    // the template v230 capability check again before touching ScopeCamera.
    if(!Read(vt+0x280,start)||start!=NativeProfile::Address(image,0x77E90))return false;
    std::uint32_t typeRef=0;if(!Read(item+0x4C,typeRef))return false;
    const auto type=Resolve(typeRef);std::uintptr_t table=0,capability=0;
    if(!type||!Read(type,table)||table<NativeProfile::Address(image,0x300000)||table>=NativeProfile::Address(image,0x390000)||
       !Read(table+0x230,capability)||capability!=NativeProfile::Address(image,0x75470))return false;
    // Actual ZItemWeaponTemplate::HasScope475470 is `mov al,[ecx+EB];ret`.
    unsigned char scope=0;return Read(type+0xEB,scope)&&scope==1;
}
std::uintptr_t ScopedHand(std::uintptr_t player,unsigned side){
    const auto slot=player+(side?0x3AC:0x344);
    std::uint32_t reference=0;
    if(!Read(slot+0x51,reference))return 0;
    const auto item=Resolve(reference);
    return ScopedWeapon(player,item)&&NativeWeaponMath::OwnedHand(player,item,NativeProfile::Address(image,0x319178),
        [](auto at,auto& value){return Read(at,value);},Resolve)==static_cast<int>(side)?item:0;
}
bool RifleRows(std::uintptr_t player,std::uintptr_t item,unsigned side,const Hands::TrackingFrame& tracking,float rows[9]){
    if(side==1)return NativeTwoHand::ControllerRotation(player,item,tracking,rows);
    std::memcpy(rows,tracking.hands[0].pose.rotation,9*sizeof(float));
    return true;
}
std::uintptr_t __fastcall ScopeItemHook(void* actor,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto player=reinterpret_cast<std::uintptr_t>(actor);
    if(caller==scopeItemCaller&&VRBridge::Requested()&&VRBridge::Ready()&&Current(player)){
        // This is the original ScopeCamera's one query for the rifle
        // providing its mask and zoom. The real hand slots stay untouched.
        const auto left=ScopedHand(player,0);
        if(left&&(pendingEntry.player==player?pendingEntry.weapon==left:!ScopedHand(player,1)))return left;
    }
    return originalRightItem(actor);
}
void InstallScopeItemHook(NativeScope::Log log){
    constexpr unsigned char getter[]={0x8B,0x81,0xAC,0x03,0,0,0x81,0xC1,0xAC,0x03,0,0,0xFF,0x60,0x10};
    constexpr unsigned char call[]={0xFF,0x92,0x28,0x04,0,0,0x8B,0xF8,0x3B,0xFE,0x89,0x7C,0x24,0x10};
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto getterRva=steam?0x80A40u:0x80A30u;
    const auto callRva=steam?0xF2AABu:0xF2A9Bu;
    const auto route=image+getterRva;
    std::uintptr_t method=0;
    unsigned char a[sizeof(getter)]{},b[sizeof(call)]{};
    if(!Read(NativeProfile::Address(image,0x323D80)+0x428,method)||method!=route||
       !Read(route,a)||std::memcmp(a,getter,sizeof(a))||!Read(image+callRva,b)||std::memcmp(b,call,sizeof(b)))return;
    auto* target=reinterpret_cast<void*>(route);
    scopeItemCaller=image+callRva+6;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&ScopeItemHook),reinterpret_cast<void**>(&originalRightItem))!=MH_OK){
        originalRightItem=nullptr;return;
    }
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalRightItem=nullptr;return;}
    if(log)log("Native ScopeCamera selects the scoped rifle from either hand.");
}
bool Controller(std::uintptr_t player,std::uintptr_t& entity,std::uintptr_t& component){
    std::uint32_t ref=0;if(!Read(player+0xBCA,ref)||!(entity=Resolve(ref)))return false;
    component=reinterpret_cast<FindFn>(NativeProfile::Address(image,0x3F530))(reinterpret_cast<void*>(entity),"ZHM2ScopeCamera");
    std::uintptr_t table=0,owner=0,ownerEntity=0;
    return component&&Read(component,table)&&table==NativeProfile::Address(image,0x320CE8)&&Read(component+4,ownerEntity)&&ownerEntity==entity&&
        Read(component+0x14E,owner)&&owner==player;
}
bool Scoped(std::uintptr_t player,std::uintptr_t entity,std::uintptr_t component){
    std::uintptr_t vt=0,owner=0,ownerEntity=0;unsigned state=0;unsigned char keyhole=0,active=0;
    // IsScopeMode13F7 is shared by binocular/keyhole views. Only state1 is
    // the native sniper lifecycle; never classify or steer state3 keyholes.
    return Mode(player)&&Read(player+0x140E,keyhole)&&keyhole==0&&entity&&component&&
        Read(component,vt)&&vt==NativeProfile::Address(image,0x320CE8)&&Read(component+4,ownerEntity)&&ownerEntity==entity&&
        Read(component+0x14E,owner)&&owner==player&&Read(component+0x122,state)&&state==1&&
        Read(component+0x17D,active)&&active==1;
}
bool Binocular(std::uintptr_t player,std::uintptr_t entity,std::uintptr_t component,std::uintptr_t geometry,std::uint32_t reference){
    std::uintptr_t vt=0,owner=0,ownerEntity=0;std::uint32_t state=0,live=0;unsigned char keyhole=0,active=0;
    return Mode(player)&&Read(player+0x140E,keyhole)&&!keyhole&&entity&&component&&geometry&&reference&&
        Read(component,vt)&&vt==NativeProfile::Address(image,0x320CE8)&&Read(component+4,ownerEntity)&&ownerEntity==entity&&
        Read(component+0x14E,owner)&&owner==player&&Read(component+0x122,state)&&state==2&&
        Read(component+0x17D,active)&&active==1&&Read(component+0x40,live)&&live==reference&&
        Read(geometry,vt)&&vt==NativeProfile::Address(image,0x320530);
}
bool Exit(std::uintptr_t player,std::uintptr_t entity,std::uintptr_t component){
    std::uint16_t message=0;
    if(!Scoped(player,entity,component)||!Read(component+0x6E,message)||!message)return false;
    reinterpret_cast<SendFn>(NativeProfile::Address(image,0x3FCA0))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(entity),message,nullptr);
    return true;
}
std::uintptr_t HeldBinocular(std::uintptr_t player,unsigned side){
    const auto hand=player+(side?0x3AC:0x344);
    std::uintptr_t table=0;
    std::uint32_t reference=0,owner=0,bone=0;
    unsigned char enabled=0;
    if(!Read(hand,table)||table!=NativeProfile::Address(image,0x319178)||!Read(hand+0x56,bone)||bone!=(side?21u:17u)||
       !Read(hand+0x55,enabled)||!enabled||!Read(hand+0x51,reference))return 0;
    const auto item=Resolve(reference);
    return item&&Read(item+0x50,owner)&&Resolve(owner)==player&&
        NativeReference::ItemTemplateIs(item,"Item_Binoculars_01",[](auto at,auto& value){return Read(at,value);},Resolve)?item:0;
}
void TickBinocular(std::uintptr_t player,std::uintptr_t entity,std::uintptr_t component,bool active,bool idle,
                   const Hands::TrackingFrame* tracking,bool gameplay,DWORD now){
    auto item=HeldBinocular(player,1);
    unsigned side=1;
    if(!item){item=HeldBinocular(player,0);side=0;}
    // The stock optical camera may temporarily hide the selected hand.
    if(active&&binocularGesture.owner==player&&binocularGesture.weapon){
        item=binocularGesture.weapon;
        side=binocularHand;
    }
    if(!item){binocularGesture.Reset();return;}
    binocularHand=side;
    unsigned char dialog=1;
    const bool allowed=gameplay&&entity&&component&&Read(player+0x414,dialog)&&!dialog&&(active||idle);
    const bool fresh=tracking&&tracking->present&&tracking->mounted&&Hands::Fresh(tracking->head,now)&&
        tracking->hands[side].inputValid&&Hands::Fresh(tracking->hands[side].pose,now);
    NativeScopeMath::Proximity proximity;
    if(fresh){
        const auto& head=tracking->head;
        const auto& hand=tracking->hands[side].pose;
        const NativeCameraMath::Vec3 forward{-head.rotation[6],-head.rotation[7],-head.rotation[8]};
        proximity=NativeScopeMath::EvaluateDirections(head.rotation,{head.position[0],head.position[1],head.position[2]},
            {hand.position[0],hand.position[1],hand.position[2]},forward,forward,settings.enterMetres,settings.exitMetres);
    }
    const auto command=binocularGesture.Tick(player,item,active,allowed,fresh,false,proximity,now);
    const auto send=reinterpret_cast<SendFn>(NativeProfile::Address(image,0x3FCA0));
    if(command==NativeScopeMath::Command::Enter&&settings.autoNearHead){
        std::uint16_t reset=0,use=0;
        // Exact player selection path 52AB86 uses these two messages.
        if(Read(player+0x117E,reset)&&reset&&Read(player+0x1180,use)&&use&&reset!=use){
            send(reinterpret_cast<void*>(player),reinterpret_cast<void*>(entity),reset,nullptr);
            send(reinterpret_cast<void*>(player),reinterpret_cast<void*>(entity),use,nullptr);
        }
    }else if(command==NativeScopeMath::Command::Exit&&active){
        std::uint16_t leave=0;
        if(Read(component+0x6E,leave)&&leave)
            send(reinterpret_cast<void*>(player),reinterpret_cast<void*>(entity),leave,nullptr);
    }
}
bool __fastcall EnterHook(void* object,void*) {
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t playerData=0,player=0,table=0,canFire=0;unsigned char ready=0;
    // Native SetState477F80 calls v280 before its fire start. That desktop
    // capability adapter also sends coolioSTART, so an ordinary VR trigger
    // could briefly open the optic despite no near-head request. Scope Tick
    // calls the original adapter explicitly; all other owned VR calls retain
    // its exact CanFireNow result without sending an unsolicited camera START.
    if(installed&&VRBridge::Requested()&&VRBridge::Ready()&&
       Read(NativeProfile::Address(image,0x393E04),playerData)&&playerData&&Read(playerData+8,player)&&
       Current(player)&&ScopedWeapon(player,item)&&Read(item,table)&&
       Read(table+0x26C,canFire)&&canFire==NativeProfile::Address(image,0x75B60)&&Read(item+0xF7,ready)&&ready<=1) {
        ++nativeEntryBlocked;return ready!=0;
    }
    return originalEnter?originalEnter(object):reinterpret_cast<BoolFn>(NativeProfile::Address(image,0x77E90))(object);
}
void __fastcall FireMessageHook(void* object,void*) {
    const auto item=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t data=0,player=0;
    // Native cadence477C10 calls v284 BEFORE FireRound, including direct
    // controller fire that bypasses SetState/v280. Its477DC0 adapter sends
    // coolioFIRE (75E498), not STOP: ScopeCamera accepts that event even
    // without our near-face START. Preserve it only inside the owned optic.
    if(installed&&VRBridge::Requested()&&VRBridge::Ready()&&
       Read(NativeProfile::Address(image,0x393E04),data)&&data&&Read(data+8,player)&&Current(player)&&
       ScopedWeapon(player,item)&&!NativeScope::OwnsWeapon(player,item)){
        ++nativeFireBlocked;return;
    }
    if(originalFireMessage)originalFireMessage(object);
}
}
namespace NativeScope {
bool Install(Settings value,Log log){
    settings=value;image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if(installed||!settings.enabled)return true;
    if(!std::isfinite(value.enterMetres)||value.enterMetres<.1f||value.enterMetres>.6f||
       !std::isfinite(value.exitMetres)||value.exitMetres<value.enterMetres||value.exitMetres>.8f||
       !std::isfinite(value.unitsPerMetre)||value.unitsPerMetre<=0||value.unitsPerMetre>100000||
       !std::isfinite(value.aimRangeMetres)||value.aimRangeMetres<1||value.aimRangeMetres>1000||
       value.unitsPerMetre*value.aimRangeMetres>1000000)return false;
    const unsigned char isScope[]={0xA1,4,0x3E,0x79,0,0x8B,0x48,8,0x8B,0x54,0x24,4,0x53,0x8A,0x99,0xF7,0x13,0,0};
    const unsigned char enter[]={0x83,0xEC,8,0x56,0x8B,0xF1,0x8B,6,0xFF,0x90,0x68,2,0,0,0x8B,0x10,0x8B,0xC8,0xFF,0x92,0x30,2,0,0};
    const unsigned char leave[]={0x66,0x3B,0x46,0x6E,0x75,0x25,0x33,0xDB,0x5F,0x89,0x9E,0x86,0,0,0};
    const unsigned char send[]={0x53,0x8B,0x5C,0x24,0x10,0x55,0x8B,0x6C,0x24,0x10,0x56,0x8B,0x74,0x24,0x10};
    const unsigned char find[]={0x83,0xEC,0x0C,0x53,0x56,0x57,0x8B,0xF9,0x8B,0x4F,8};
    const unsigned char capability[]={0x8A,0x81,0xEB,0,0,0,0xC3};
    const unsigned char canFire[]={0x8A,0x81,0xF7,0,0,0,0xC3};
    const unsigned char fireMessage[]={0x83,0xEC,8,0x56,0x8B,0xF1,0x8B,6,0xFF,0x90,0x68,2,0,0,0x8B,0x10,0x8B,0xC8,0xFF,0x92,0x30,2,0,0,0x84,0xC0,0x0F,0x84,0x9F,0,0,0};
    if(!Match(0x195E50,isScope,sizeof(isScope))||!Match(0x77E90,enter,sizeof(enter))||
       !Match(0xF2CD4,leave,sizeof(leave))||!Match(0x3FCA0,send,sizeof(send))||!Match(0x3F530,find,sizeof(find))||
       !Match(0x75470,capability,sizeof(capability))||!Match(0x75B60,canFire,sizeof(canFire))||
       !Match(0x77DC0,fireMessage,sizeof(fireMessage))){
        if(log)log("Native scope signatures differ; original scope controls retained.");return false;
    }
    auto* entry=reinterpret_cast<void*>(NativeProfile::Address(image,0x77E90));
    auto* fire=reinterpret_cast<void*>(NativeProfile::Address(image,0x77DC0));
    if(MH_CreateHook(entry,reinterpret_cast<void*>(&EnterHook),reinterpret_cast<void**>(&originalEnter))!=MH_OK)return false;
    if(MH_CreateHook(fire,reinterpret_cast<void*>(&FireMessageHook),reinterpret_cast<void**>(&originalFireMessage))!=MH_OK){
        MH_RemoveHook(entry);originalEnter=nullptr;return false;
    }
    if(MH_EnableHook(entry)!=MH_OK||MH_EnableHook(fire)!=MH_OK){
        MH_DisableHook(entry);MH_DisableHook(fire);MH_RemoveHook(fire);MH_RemoveHook(entry);
        originalEnter=nullptr;originalFireMessage=nullptr;return false;
    }
    installed=true;InstallScopeItemHook(log);if(log)log("Native ScopeCamera: near-face START owns entry; native per-shot coolioFIRE retained only inside the owned optic.");return true;
}
bool Active(){
    if(!installed)return false;
    AcquireSRWLockShared(&lock);
    const auto player=scopePlayer,entity=scopeEntity,component=scopeComponent;const auto reference=scopeReference;
    ReleaseSRWLockShared(&lock);
    std::uint32_t currentReference=0;
    return reference&&Read(player+0xBCA,currentReference)&&currentReference==reference&&Scoped(player,entity,component);
}
bool BinocularActive(){
    if(!installed)return false;
    AcquireSRWLockShared(&lock);
    const auto player=scopePlayer,entity=scopeEntity,component=scopeComponent,geometry=binocularGeometry;
    const auto reference=scopeReference,binoRef=binocularReference;
    ReleaseSRWLockShared(&lock);
    std::uint32_t current=0;return reference&&Read(player+0xBCA,current)&&current==reference&&
        Binocular(player,entity,component,geometry,binoRef);
}
bool PanelActive(){return Active()||BinocularActive();}
std::uintptr_t PanelEntity(){
    if(!PanelActive())return 0;AcquireSRWLockShared(&lock);const auto entity=scopeEntity;ReleaseSRWLockShared(&lock);return entity;
}
bool ExitPanel(std::uintptr_t expectedEntity){
    if(!expectedEntity||!VRBridge::Requested()||!VRBridge::Ready()||PanelEntity()!=expectedEntity)return false;
    AcquireSRWLockShared(&lock);const auto player=scopePlayer,component=scopeComponent;ReleaseSRWLockShared(&lock);
    std::uint16_t message=0;if(!Current(player)||!Read(component+0x6E,message)||!message)return false;
    // Original binocular4F1832 and sniper4F1AFE ScopeExit paths dispatch this
    // same message. The native lifecycle clears mode/camera/held-item state.
    reinterpret_cast<SendFn>(NativeProfile::Address(image,0x3FCA0))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(expectedEntity),message,nullptr);
    return true;
}
bool OwnsWeapon(std::uintptr_t player,std::uintptr_t weapon){
    if(!Active()||!Current(player))return false;
    AcquireSRWLockShared(&lock);const auto selected=stats.weapon;ReleaseSRWLockShared(&lock);
    return weapon&&selected==weapon&&ScopedWeapon(player,weapon);
}
bool ApplyView(const NativeCameraMath::CameraPose& native,NativeCameraMath::CameraPose& output,std::uintptr_t source){
    if(!Active()||!NativeCameraMath::ValidatePose(native))return false;
    const auto now=GetTickCount();
    AcquireSRWLockExclusive(&lock);
    // 4F2960 creates the actual ZHM2SniperCamera at controller+5C;
    // 4F2C30 disables/destroys that same camera on exit. Reflections and
    // other auxiliary cameras must retain their genuine native direction.
    std::uintptr_t sniper=0;
    const bool ownSource=!source||(scopePlayer==mappedPlayer&&scopeComponent&&
        Read(scopeComponent+0x5C,sniper)&&(source==scopeEntity||(sniper&&source==sniper)));
    const bool valid=orientation.valid&&Current(mappedPlayer)&&mappedRecenter==VRBridge::RecenterAck()&&now-steeringTick<=100;
    if(valid&&ownSource){optical=native;optical.basis=steering;opticalValid=true;opticalTick=steeringTick;output=optical;}
    else if(ownSource)opticalValid=false;
    ReleaseSRWLockExclusive(&lock);return valid&&ownSource;
}
void RememberGameplayView(std::uintptr_t player,const NativeCameraMath::CameraPose& pose,
                         const float orientation[4],LONG recenter,DWORD trackingTick){
    if(!installed||!player||!orientation||!trackingTick||!NativeCameraMath::ValidatePose(pose))return;
    float rows[9]{};
    Hands::RotationFromQuat(orientation,rows);
    NativeScopeMath::Orientation mapping;
    if(!mapping.Capture(rows,pose.basis.forward,pose.basis.up))return;
    AcquireSRWLockExclusive(&lock);
    gameplayView={mapping,pose.position,player,recenter,trackingTick};
    ReleaseSRWLockExclusive(&lock);
}
bool ApplyBinocularView(const NativeCameraMath::CameraPose& native,NativeCameraMath::CameraPose& output,std::uintptr_t source){
    if(!BinocularActive()||!NativeCameraMath::ValidatePose(native))return false;
    const DWORD now=GetTickCount();const LONG ack=VRBridge::RecenterAck();
    const auto renderedTracking=VRBridge::HeadPose();
    AcquireSRWLockExclusive(&lock);
    const bool own=!source||source==scopeEntity||source==binocularGeometry;
    bool valid=own&&binocularHeadValid&&binocularHeadRecenter==ack&&Hands::Fresh(binocularHead,now);
    if(valid&&(!binocularMap.valid||binocularMapPlayer!=scopePlayer||binocularMapEntity!=scopeEntity||
               binocularMapReference!=binocularReference||binocularMapRecenter!=ack)) {
        haveLastBinocularBasis=false;
        binocularFromGameplay=gameplayView.player==scopePlayer&&gameplayView.recenter==ack&&
            now-gameplayView.tick<=300&&gameplayView.orientation.valid;
        if(binocularFromGameplay){
            binocularMap=gameplayView.orientation;
            binocularOrigin=gameplayView.position;
        }else valid=binocularMap.Capture(binocularHead.rotation,native.basis.forward,native.basis.up);
        if(valid){binocularMapPlayer=scopePlayer;binocularMapEntity=scopeEntity;binocularMapReference=binocularReference;binocularMapRecenter=ack;}
    }
    float renderedRows[9]{};
    const float* rows=binocularHead.rotation;
    if(binocularFromGameplay&&renderedTracking.valid&&now-renderedTracking.tick<=100){
        Hands::RotationFromQuat(renderedTracking.orientation,renderedRows);
        rows=renderedRows;
    }
    NativeCameraMath::Basis basis;
    valid=valid&&binocularMap.ApplyRaw(rows,basis)&&VRBridge::RecenterAck()==ack;
    if(valid){
        using namespace NativeCameraMath;
        if(haveLastBinocularBasis) {
            const Vec3 changes[3]={Subtract(basis.forward,lastBinocularBasis.forward),Subtract(basis.up,lastBinocularBasis.up),Subtract(basis.right,lastBinocularBasis.right)};
            bool changed=false;for(const auto& v:changes)changed=changed||Dot(v,v)>1e-8f;
            if(changed)++binocularTurns;
        }
        lastBinocularBasis=basis;haveLastBinocularBasis=true;++binocularViews;
        output=native;output.basis=basis;
        if(binocularFromGameplay)output.position=binocularOrigin;
    }
    ReleaseSRWLockExclusive(&lock);return valid;
}
bool AimTarget(std::uintptr_t player,std::uintptr_t weapon,NativeCameraMath::Vec3& output){
    if(!OwnsWeapon(player,weapon))return false;
    AcquireSRWLockShared(&lock);
    const bool valid=opticalValid&&mappedPlayer==player&&mappedWeapon==weapon&&mappedRecenter==VRBridge::RecenterAck()&&
        GetTickCount()-opticalTick<=100&&NativeScopeMath::OpticalTarget(optical,settings.unitsPerMetre*settings.aimRangeMetres,output);
    ReleaseSRWLockShared(&lock);return valid;
}
void Tick(std::uintptr_t player,const Hands::TrackingFrame* tracking,bool gameplay){
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::ScopeControl));
    if(!installed||!Current(player))return;
    gameplay=gameplay&&!NativeCamera::CinematicActive();
    const auto now=GetTickCount();
    DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    bool entered=false,exited=false,rejected=false;
    NativeScope::Stats next;next.installed=true;next.player=player;
    std::uintptr_t entity=0,component=0;
    const bool controller=Controller(player,entity,component);next.controller=component;
    std::uint32_t reference=0,state=0;unsigned char keyhole=0;
    const bool identity=controller&&Read(player+0xBCA,reference)&&reference;
    std::uint32_t binoRef=0;std::uintptr_t bino=0,binocularTable=0;
    if(identity&&Read(component+0x40,binoRef)&&binoRef){bino=Resolve(binoRef);if(!bino||!Read(bino,binocularTable)||binocularTable!=NativeProfile::Address(image,0x320530)){bino=0;binoRef=0;}}
    next.active=identity&&Scoped(player,entity,component);
    const std::uintptr_t rifles[]{ScopedHand(player,0),ScopedHand(player,1)};
    unsigned side=rifles[1]?1u:0u;
    if(rifles[0]&&rifles[1]){
        AcquireSRWLockShared(&lock);const auto selected=stats.weapon;ReleaseSRWLockShared(&lock);
        if(next.active||pendingEntry.player)side=selected==rifles[0]?0u:1u;
        else if(tracking&&Hands::Fresh(tracking->head,now)){
            const auto distance=[&](unsigned hand){
                const auto& input=tracking->hands[hand];
                if(!input.inputValid||!Hands::Fresh(input.pose,now))return INFINITY;
                const auto* h=input.pose.position;
                const auto* e=tracking->head.position;
                return std::hypot(h[0]-e[0],h[1]-e[1],h[2]-e[2]);
            };
            if(distance(0)<distance(1))side=0;
        }
    }
    const auto item=rifles[side];
    next.weapon=item;next.supported=item!=0;
    const bool pendingIdentity=identity&&pendingEntry.Matches(player,item,entity,component,reference,VRBridge::RecenterAck());
    const bool awaiting=pendingIdentity&&now-pendingEntry.tick<500;
    const bool otherPanel=(Mode(player)&&!next.active&&!awaiting)||!Read(player+0x140E,keyhole)||keyhole!=0||
        (controller&&(!Read(component+0x122,state)||state>1));
    const bool binocularActive=identity&&Binocular(player,entity,component,bino,binoRef);
    const LONG recenter=VRBridge::RecenterAck();
    AcquireSRWLockExclusive(&lock);
    const bool sameBinocular=scopePlayer==player&&scopeEntity==entity&&binocularReference==binoRef&&scopeReference==reference;
    scopePlayer=identity?player:0;scopeEntity=identity?entity:0;scopeComponent=identity?component:0;scopeReference=identity?reference:0;
    binocularGeometry=bino;binocularReference=binoRef;
    binocularHeadValid=identity&&bino&&binoRef&&!next.active&&gameplay&&foreground==GetCurrentProcessId()&&
        tracking&&tracking->present&&tracking->mounted&&Hands::Fresh(tracking->head,now)&&NativeScopeMath::Orientation::Device(tracking->head.rotation)&&
        binocularActive;
    if(binocularHeadValid){binocularHead=tracking->head;binocularHeadRecenter=VRBridge::RecenterAck();}
    if(!binocularActive||!sameBinocular||binocularMapRecenter!=recenter||(!binocularHeadValid&&!binocularFromGameplay)){
        binocularMap={};binocularFromGameplay=false;haveLastBinocularBasis=false;
    }
    if(otherPanel){orientation={};headOrientation={};mappedPlayer=mappedWeapon=0;mappedTick=steeringTick=0;opticalValid=false;gesture.Reset();}
    ReleaseSRWLockExclusive(&lock);
    TickBinocular(player,entity,component,binocularActive,identity&&bino&&!otherPanel&&!next.active&&!state,tracking,
        gameplay&&foreground==GetCurrentProcessId(),now);
    if(pendingEntry.player) {
        if(pendingIdentity&&next.active&&now-pendingEntry.tick<=500){entered=true;pendingEntry={};}
        else if(!awaiting||otherPanel) {
            pendingEntry={};rejected=true;
            // Failed/cancelled queued entry cannot repeatedly restart while
            // the rifle stays raised. Lowering releases the normal latch.
            gesture.pending=false;gesture.requested=false;gesture.blocked=true;
        }
    }
    unsigned char reload=0,chamber=0,dialog=0;
    const bool fresh=tracking&&tracking->present&&tracking->mounted&&Hands::Fresh(tracking->head,now)&&
        tracking->hands[side].inputValid&&Hands::Fresh(tracking->hands[side].pose,now);
    if(next.active||pendingEntry.player)
        NativeTwoHand::TickOptical(player,item,tracking,side==1&&gameplay&&!otherPanel);
    const bool stateReadable=!item||(Read(item+0xF8,reload)&&Read(item+0xF9,chamber));
    const bool reloading=item&&(!stateReadable||reload!=0);
    const bool chambering=item&&(!stateReadable||chamber!=0);
    if(!next.active&&!otherPanel&&!pendingEntry.player&&fresh&&item) {
        NativeHands::VisualTargets visual;Hands::TrackingFrame source;NativeWeapon::AimTarget ray;
        if(NativeHands::GetVisualTargets(visual)&&visual.player==player&&visual.active[side]&&NativeHands::GetVisualTracking(source)&&
           Hands::Fresh(source.head,now)&&Hands::Fresh(source.hands[side].pose,now)&&
           NativeWeapon::RefreshAim(player,item,static_cast<int>(side),ray)&&ray.active&&ray.player==player&&ray.weapon==item) {
            NativeScopeMath::Orientation nextMap,nextHead;float device[9];
            if(RifleRows(player,item,side,source,device)&&
               nextMap.Capture(device,ray.direction,visual.pose[side].basis.up)&&
               nextHead.Capture(source.head.rotation,visual.headPose.basis.forward,visual.headPose.basis.up)) {
                AcquireSRWLockExclusive(&lock);orientation=nextMap;headOrientation=nextHead;
                mappedPlayer=player;mappedWeapon=item;mappedRecenter=VRBridge::RecenterAck();mappedTick=now;ReleaseSRWLockExclusive(&lock);
            }
        }
    }
    AcquireSRWLockExclusive(&lock);
    const bool mapped=orientation.valid&&mappedPlayer==player&&mappedWeapon==item&&mappedRecenter==VRBridge::RecenterAck()&&
        (next.active||pendingEntry.player==player||now-mappedTick<=100);
    float device[9];NativeCameraMath::Basis headWorld;
    const bool deviceValid=fresh&&RifleRows(player,item,side,*tracking,device);
    const bool steered=mapped&&deviceValid&&orientation.Apply(device,steering)&&headOrientation.Apply(tracking->head.rotation,headWorld);
    NativeScopeMath::Proximity proximity;
    if(steered){const auto& head=tracking->head;const auto& hand=tracking->hands[side].pose;
        // Raising the trigger controller to the HMD is the physical gesture.
        // A weapon model's origin can be near its midpoint and must not move
        // this volume toward the player's chest. Only aim follows the actual
        // constrained barrel, including foregrip support.
        proximity=NativeScopeMath::EvaluateDirections(head.rotation,{head.position[0],head.position[1],head.position[2]},
            {hand.position[0],hand.position[1],hand.position[2]},headWorld.forward,steering.forward,settings.enterMetres,settings.exitMetres);}
    if(steered)steeringTick=tracking->hands[side].pose.tick;
    if(!next.active)opticalValid=false;
    ReleaseSRWLockExclusive(&lock);
    const bool allowed=gameplay&&foreground==GetCurrentProcessId()&&item&&controller&&!otherPanel&&steered&&
        Read(player+0x414,dialog)&&!dialog&&Read(player+0x140E,keyhole)&&!keyhole;
    const bool reloadInput=gameplay&&foreground==GetCurrentProcessId()&&item&&controller&&!otherPanel&&fresh&&
        Read(player+0x414,dialog)&&!dialog;
    const bool reloadPressed=reloadButton.Step(player,item,VRBridge::RecenterAck(),now,reloadInput,
        fresh&&(tracking->hands[side].buttons&(side?0x1u:0x100u))); // Raw Touch A / X.
    // Leave the optic before its normal native reload processor runs. The
    // query uses actual magazine/reserve data and never manufactures ammo.
    const bool emptyReload=reloadInput&&next.active&&tracking->hands[side].trigger>=.55f&&
        (!gesture.lastRequest||now-gesture.lastRequest>=250)&&NativeReload::EmptyWithReserve(player,item);
    const bool reloadEdge=reloadPressed||emptyReload;
    if(fresh&&proximity.valid&&!proximity.stay)reloadButton.closed=false;
    if(reloadEdge&&(next.active||pendingEntry.player))reloadButton.closed=true;
    const bool exitForReload=reloadEdge&&next.active;
    if(exitForReload) {
        // ScopeExit can acknowledge asynchronously. Queue this exact item
        // for native reload; Touch A no longer also generates keyboard R.
        exited=controller&&Exit(player,entity,component);rejected|=!exited;
        if(exited&&!NativeReload::RequestPhysical(player,item,reloadPressed))NativeReload::RequestManual(player,item);
        gesture.pending=false;gesture.blocked=true;gesture.requested=true;gesture.wasActive=true;gesture.lastRequest=now;
    }
    next.distanceMetres=proximity.distance;next.angleDegrees=proximity.angle;
    const auto command=exitForReload?NativeScopeMath::Command::None:
        gesture.Tick(player,item,next.active,allowed&&!pendingEntry.player&&(!chambering||next.active),fresh,
            reloading||reloadButton.closed,proximity,now);
    if(command==NativeScopeMath::Command::Exit){exited=controller&&Exit(player,entity,component);rejected|=!exited;}
    else if(command==NativeScopeMath::Command::Enter&&settings.autoNearHead){
        // The native return value is CanFireNow (item+F7), not an entry ACK.
        // coolioSTART queues a transition. Confirm this same native
        // controller for at most500ms instead of treating a late state as
        // failure or sending duplicate START commands while it is pending.
        pendingEntry={player,item,entity,component,reference,now,VRBridge::RecenterAck()};
        const auto enter=originalEnter?originalEnter:reinterpret_cast<BoolFn>(NativeProfile::Address(image,0x77E90));
        enter(reinterpret_cast<void*>(item));
        if(Scoped(player,entity,component)){entered=true;pendingEntry={};}
    }
    AcquireSRWLockExclusive(&lock);next.updates=stats.updates+1;next.entered=stats.entered+entered;next.exited=stats.exited+exited;
    next.rejected=stats.rejected+rejected;stats=next;ReleaseSRWLockExclusive(&lock);
}
Stats Snapshot(){AcquireSRWLockShared(&lock);auto out=stats;ReleaseSRWLockShared(&lock);out.active=Active();out.binocularViews=binocularViews.load();out.binocularTurns=binocularTurns.load();out.nativeEntryBlocked=nativeEntryBlocked.load();out.nativeFireBlocked=nativeFireBlocked.load();return out;}
}

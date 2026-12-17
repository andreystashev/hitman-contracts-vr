#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "game/core/native_vr_settings.hpp"
#include "MinHook.h"
#include "native_reload.hpp"
#include "native_shotgun_shell.hpp"
#include "native_weapon_math.hpp"
#include "native_reload_state.hpp"
#include <deque>
#include "game/core/native_perf.hpp"
#include "game/character/native_body.hpp"
#include "game/character/native_rig.hpp"
#include "game/hud/native_reticle_trace.hpp"
#include "physical_reload.hpp"
#include <array>
#include <cstring>
#include <initializer_list>
#include <iterator>
static_assert(sizeof(void*)==4,"Contracts native reload requires x86");
namespace {
std::uintptr_t image=0;
bool installed=false;
bool factoryInstalled=false;
SRWLOCK lock=SRWLOCK_INIT;
NativeReload::Stats stats;
std::uintptr_t owner=0,weapons[2]{};
DWORD attempted[2]{};
struct Request {std::uintptr_t item=0;bool manual=false;};
Request requests[2]{};
bool reloadArmed[2]{},reloadDown[2]{};
constexpr unsigned ReloadButtons[]={0x100u,1u}; // Touch X (left), A (right)
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using ReadyFn=bool(__thiscall*)(void*,bool);
using AmmoFn=int(__thiscall*)(void*,void*);
using ReloadFn=void(__thiscall*)(void*,void*);
using StateFn=bool(__thiscall*)(void*,unsigned);
using CapacityFn=int(__thiscall*)(void*);
using FactoryFn=std::uintptr_t(__thiscall*)(void*,unsigned);
FactoryFn originalFactory=nullptr;
using SetCountFn=void(__thiscall*)(void*,int);
using SetReserveFn=void(__thiscall*)(void*,void*,int);
using SubmitPartsFn=void(__thiscall*)(void*);
ReloadFn originalProcessor=nullptr,originalInstantReload=nullptr;
SubmitPartsFn originalSubmitParts=nullptr;
std::atomic<bool> physicalEnabled{false};
bool stockHooksInstalled=false;
struct StockReload {
    std::uintptr_t player=0;
    NativeReload::StockPolicy policy=NativeReload::StockPolicy::Native;
    NativeReload::ReloadInhibited inhibited=nullptr;
};
thread_local StockReload stockReload;
std::atomic<NativeReload::ReloadInhibited> stockInhibited{nullptr};
namespace PR=PhysicalReload;
using namespace NativeCameraMath;
struct PhysicalItem {
    std::uint32_t reference=0;
    std::uintptr_t item=0,geometry=0;
    PR::Reload reload;
    int observedLoaded=0;
    bool supported=false,observedChamber=false,loading=false;
    const PR::Profile* profile=nullptr;
    std::uintptr_t nativeAction=0,nativeHammer=0,nativeMagazine=0,nativeGate=0,feedAnchor=0;
    std::uintptr_t augReceiver=0,waltherReceiver=0;
    PR::MagazineShape shape{};
    Basis magazineBasis{{0,0,1},{0,1,0},{1,0,0}};
    bool measuredMagazine=false;
};
struct FallingMagazine {
    CameraPose pose{};
    float floor=0;
    std::uint32_t tick=0;
    bool active=false;
    PR::Prop prop=PR::Prop::PistolMagazine;
    const PR::Profile* profile=nullptr;
    unsigned side=0;
    std::uint32_t landed=0;
    std::uintptr_t source=0;
    Vec3 velocity{};
    NativeReload::CartridgeModel cartridge=NativeReload::CartridgeModel::Magnum;
    bool tracedFloor=false;
};
struct PhysicalSession {
    std::uintptr_t player=0,scene=0;
    std::uint32_t reference=0;
    std::deque<PhysicalItem> items;
    PhysicalItem* held[2]{};
    PR::Edge grip[2]{},button[2]{};
    struct ButtonRequest { std::uint32_t reference=0; std::uint32_t tick=0; };
    ButtonRequest reloadButton[2]{};
    FallingMagazine dropped[8]{};
    unsigned nextDrop=0;
    std::uint32_t lastSample=0;
    bool hasSample=false,ownsReload=false;
    std::uintptr_t requested=0,scopedWeapon=0;
    std::uint32_t requestedAt=0;
    bool requestedEject=false;
};
PhysicalSession physical;
thread_local bool physicalGameThread=false;
NativeReload::PhysicalVisual physicalVisual;
struct MeshMotion {
    std::uintptr_t item=0,root=0,geometry=0;
    Vec3 offset{};
    float rotation=0;
    bool hide=false,placed=false;
    CameraPose placement{};
};
struct MeshMotions {
    std::uintptr_t player=0;
    MeshMotion part[12]{};
    std::array<std::uintptr_t,2> hiddenMagazines{};
    unsigned count=0;
    unsigned claimed=0,sparePocket=0;
    NativeReload::MagazineHand grip[2]{};
    struct GripOffer {
        std::uintptr_t weapon=0;
        CameraPose pocket{},handle{};
        float actionRadius=0.f,actionBack=0.f,actionFront=0.f;
        bool spare=false,bolt=false,needsChamber=false;
    } offer[2];
    std::uintptr_t augReceiver=0;
    float augTravel=0.f;
    NativeReload::WaltherParts walther;
};
MeshMotions meshMotions;
std::uint32_t physicalVisualTick=0;
float physicalUnits=100.f;
NativeReload::PlayCue playCue=nullptr;
NativeReload::ReturnRounds returnRoundsToNewReserve=nullptr;
struct Dispatch {std::uintptr_t player=0,item=0;unsigned side=0;};
thread_local Dispatch dispatch;
struct DispatchLease {
    Dispatch previous;
    DispatchLease(std::uintptr_t player,std::uintptr_t item,unsigned side):previous(dispatch){dispatch={player,item,side};}
    ~DispatchLease(){dispatch=previous;}
};
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes){ return bytes<=32&&NativeProfile::Match(image,rva,expected,bytes); }
std::uintptr_t Resolve(std::uint32_t ref){const auto db=ref?NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);}):0;return db?
    reinterpret_cast<ResolveFn>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(db),ref):0;}
bool Current(std::uintptr_t player){std::uintptr_t data=0,current=0,vt=0;return player&&Read(NativeProfile::Address(image,0x393E04),data)&&Read(data+8,current)&&current==player&&Read(player,vt)&&vt==NativeProfile::Address(image,0x323D80)&&
    NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});}
std::uintptr_t Hand(std::uintptr_t player,unsigned side,bool idle=true){
    const auto hand=player+(side?0x3AC:0x344);std::uintptr_t vt=0;std::uint32_t bone=0,ref=0,ownerRef=0,projectile=0;unsigned char active=0;
    if(!Read(hand,vt)||vt!=NativeProfile::Address(image,0x319178)||!Read(hand+0x56,bone)||bone!=(side?21u:17u)||
       !Read(hand+0x55,active)||!active||!Read(hand+0x51,ref))return 0;
    const auto item=Resolve(ref);
    if(!item||!NativeWeaponMath::WeaponClass(item,[](auto at,auto& value){return Read(at,value);})||
       !Read(item+0x50,ownerRef)||Resolve(ownerRef)!=player||!Read(item+0xA0,projectile)||!projectile||
       NativeWeaponMath::OwnedHand(player,item,NativeProfile::Address(image,0x319178),[](auto at,auto& value){return Read(at,value);},Resolve)!=static_cast<int>(side))return 0;
    unsigned char reload=0,chamber=0;
    return Read(item+0xF8,reload)&&Read(item+0xF9,chamber)&&(!idle||(!reload&&!chamber))?item:0;
}
std::uintptr_t __fastcall FactoryHook(void* actor,void*,unsigned kind){
    const auto player=reinterpret_cast<std::uintptr_t>(actor);
    const auto scoped=dispatch;
    const unsigned nativeKind=scoped.side?0xDu:0xCu;
    // Only our synchronous, game-thread native532460 call leases this route.
    // Desktop/NPC factories, unrelated native actions and later updates keep
    // their exact original ZPlayer behavior. No vtable/player flag is patched.
    if(installed&&factoryInstalled&&scoped.player==player&&scoped.item&&scoped.side<2&&
       (kind==nativeKind||(scoped.side&&kind==NativeReloadState::DualReload))&&
       Current(player)&&Hand(player,scoped.side,false)==scoped.item){
        std::uintptr_t clip=0,clipTable=0;
        // Base485EE0 always falls back to this hand's authored reload_gun.
        // A missing cache must never become an invented animation/timer.
        if(Read(player+(scoped.side?0x285:0x281),clip)&&clip&&Read(clip,clipTable)&&clipTable){
            const auto action=reinterpret_cast<FactoryFn>(NativeProfile::Address(image,0x80390))(actor,nativeKind);
            AcquireSRWLockExclusive(&lock);
            if(action)++stats.animatedFactory[scoped.side];else ++stats.factoryRejected;
            ReleaseSRWLockExclusive(&lock);return action;
        }
        AcquireSRWLockExclusive(&lock);++stats.factoryRejected;ReleaseSRWLockExclusive(&lock);
    }
    return originalFactory(actor,kind);
}
bool NativeBusy(std::uintptr_t player){
    std::uintptr_t vt=0,method=0;
    if(!Read(player,vt)||vt!=NativeProfile::Address(image,0x323D80)||!Read(vt+0x2F8,method)||method!=NativeProfile::Address(image,0x70740))return true;
    for(unsigned state=0xC;state<=0xF;++state)
        if(reinterpret_cast<StateFn>(method)(reinterpret_cast<void*>(player),state))return true;
    return reinterpret_cast<StateFn>(method)(reinterpret_cast<void*>(player),NativeReloadState::DualReload);
}
const PR::Profile* ItemProfile(std::uintptr_t item,std::uintptr_t* type=nullptr);

bool UsesPhysical(std::uintptr_t player,std::uintptr_t item){
    if(!NativeReload::PhysicalEnabled()||!physicalGameThread||player!=physical.player||!item)return false;
    if(item==physical.requested&&GetTickCount()-physical.requestedAt<=900)return true;
    if(!physical.ownsReload||(physical.scopedWeapon&&physical.scopedWeapon!=item))return false;
    for(const auto* entry:physical.held)
        if(entry&&entry->item==item&&entry->supported)return true;
    // A wheel/world pickup may have attached the new weapon after the
    // gesture poll. Block the stock reload on that very first frame too.
    std::uintptr_t table=0,countSetter=0;
    unsigned char spends=0;
    return Read(item,table)&&Read(table+0x278,countSetter)&&countSetter==NativeProfile::Address(image,0x76BD0)&&
        Read(item+0xFF,spends)&&spends&&ItemProfile(item);
}
NativeReload::StockPolicy PolicyFor(std::uintptr_t player){
    using NativeReload::StockPolicy;
    if(!player)return StockPolicy::Native;
    const bool updating=stockReload.player==player;
    const auto inhibit=updating?stockReload.inhibited:stockInhibited.load();
    if(inhibit&&inhibit(player))return StockPolicy::Inhibited;
    return updating?stockReload.policy:StockPolicy::Native;
}
bool SuppressStockReload(std::uintptr_t player,std::uintptr_t item,bool finishing){
    using NativeReload::StockPolicy;
    const auto policy=PolicyFor(player);
    if(policy==StockPolicy::Native||!Current(player))return false;
    if(policy==StockPolicy::Inhibited)return true;
    if(dispatch.player==player&&dispatch.item&&(!item||dispatch.item==item))return false;
    if(finishing&&item){
        for(unsigned side=0;side<2;++side)
            if(Hand(player,side,false)==item&&NativeReloadState::CaptureHand(image,player,side,
                [](auto at,auto& value){return Read(at,value);}))return false;
    }
    return true;
}
void __fastcall ProcessorHook(void* actor,void*,void* item){
    const auto player=reinterpret_cast<std::uintptr_t>(actor);
    if(SuppressStockReload(player,reinterpret_cast<std::uintptr_t>(item),false))return;
    const auto weapon=item?reinterpret_cast<std::uintptr_t>(item):
        (NativeReload::PhysicalEnabled()&&physicalGameThread&&physical.player==player?Hand(player,1,false):0);
    if(!UsesPhysical(player,weapon)||!Current(player)||
       (Hand(player,0,false)!=weapon&&Hand(player,1,false)!=weapon))originalProcessor(actor,item);
}
void __fastcall InstantReloadHook(void* actor,void*,void* item){
    const auto player=reinterpret_cast<std::uintptr_t>(actor),weapon=reinterpret_cast<std::uintptr_t>(item);
    if(SuppressStockReload(player,weapon,true))return;
    if(!UsesPhysical(player,weapon)||!Current(player)||
       (Hand(player,0,false)!=weapon&&Hand(player,1,false)!=weapon))originalInstantReload(actor,item);
}
void Queue(std::uintptr_t item,bool manual){
    if(!item)return;
    for(auto& request:requests)if(request.item==item){request.manual|=manual;return;}
    for(auto& request:requests)if(!request.item){request={item,manual};return;}
}
int Capacity(std::uintptr_t item){
    std::uintptr_t vt=0,capacity=0;
    if(!Read(item,vt)||!Read(vt+0x27C,capacity)||capacity!=NativeProfile::Address(image,0x76B80))return -1;
    const int maximum=reinterpret_cast<CapacityFn>(capacity)(reinterpret_cast<void*>(item));
    return maximum>0&&maximum<=1000000?maximum:-1;
}
bool Partial(std::uintptr_t item,int magazine){
    const int maximum=Capacity(item);return maximum>0&&magazine<maximum;
}
void Observe(std::uintptr_t player){
    std::int32_t magazine[2]{-1,-1},capacity[2]{-1,-1},reserve[2]{-1,-1};
    std::uint32_t state[2]{};std::uintptr_t animation[2]{};
    for(unsigned side=0;side<2;++side){
        const auto item=Hand(player,side,false);if(!item)continue;
        Read(item+0x83,magazine[side]);capacity[side]=Capacity(item);
        reserve[side]=reinterpret_cast<AmmoFn>(NativeProfile::Address(image,0x81290))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(item));
        if(NativeReloadState::CaptureHand(image,player,side,[](auto at,auto& value){return Read(at,value);})){
            std::uintptr_t manager=0,action=0;
            if(Read(player+0x22D,manager)&&Read(manager,action)&&Read(action+4,state[side]))Read(action+0x24,animation[side]);
        }
    }
    AcquireSRWLockExclusive(&lock);
    for(unsigned side=0;side<2;++side){
        if(state[side]&&state[side]!=stats.state[side])++stats.observedActions[side];
        if((state[side]==0xC||state[side]==0xD||state[side]==NativeReloadState::DualReload)&&!animation[side])++stats.missingAnimationFrames[side];
        stats.magazine[side]=magazine[side];stats.capacity[side]=capacity[side];stats.reserve[side]=reserve[side];
        stats.state[side]=state[side];stats.animation[side]=animation[side];
    }
    ReleaseSRWLockExclusive(&lock);
}
bool ManualIntent(std::uintptr_t player,unsigned bit,std::uint32_t& mask){
    // Same per-hand intent as native531263/5312A2. Never change the magazine,
    // reserve, reload flags or action queue.532460 owns consuming this bit.
    std::uint32_t current=0;if(!Read(player+0x138A,current))return false;
    current|=bit;SIZE_T wrote=0;
    if(!WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(player+0x138A),&current,sizeof(current),&wrote)||wrote!=sizeof(current))return false;
    mask=current;return true;
}
bool WithdrawManualIntent(std::uintptr_t player,unsigned bit,std::uint32_t& mask){
    std::uint32_t current=0;if(!Read(player+0x138A,current))return false;
    current&=~bit;SIZE_T wrote=0;
    if(!WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(player+0x138A),&current,sizeof(current),&wrote)||wrote!=sizeof(current))return false;
    mask=current;return true;
}
const PR::Profile* ItemProfile(std::uintptr_t item,std::uintptr_t* type){
    std::uint32_t templateRef=0;std::uintptr_t name=0;char value[64]{};
    if(!Read(item+0x4C,templateRef))return nullptr;
    const auto prototype=Resolve(templateRef);
    if(!prototype||!Read(prototype+4,name)||!Read(name,value))return nullptr;
    if(type)*type=prototype;
    return std::memchr(value,0,sizeof(value))?PR::FindProfile(value):nullptr;
}
void FindNativeParts(PhysicalItem& entry){
    std::uint32_t count=0;
    std::uintptr_t child=0;
    if(!originalSubmitParts||!Read(entry.item+0x3C,count)||count>64||!Read(entry.item+0x40,child))return;
    for(unsigned i=0;i<count&&child;++i){
        std::uintptr_t parent=0,object=0,name=0,next=0,ownedGeometry=0;
        std::uint32_t primitive=0;
        char value[16]{};
        if(!Read(child+0x50,parent)||parent!=entry.geometry||
           !Read(child+0x60,next)||next==child)return;
        if(Read(child+0x68,primitive)&&primitive&&Read(child+0x54,object)&&object&&
           Read(object+8,ownedGeometry)&&ownedGeometry==child&&Read(object+4,name)&&Read(name,value)){
            const auto named=[&](const char* part){
                const auto length=std::strlen(part);
                return !std::strncmp(value,part,length)&&(!value[length]||value[length]=='#');
            };
            switch(entry.profile->action){
            case PR::Action::Slide: if(named("Slide"))entry.nativeAction=child; break;
            case PR::Action::Bolt: if(named("Bolt")||named("ChargingHandle")||named("Slide"))entry.nativeAction=child; break;
            case PR::Action::Pump: if(named("Pump")||named("Forend")||named("Slide"))entry.nativeAction=child; break;
            case PR::Action::Cylinder: if(named("Cylinder")||named("Drum")||named("Slide"))entry.nativeAction=child; break;
            case PR::Action::Hinge: if(named("Barrel")||named("Breech")||named("Slide"))entry.nativeAction=child; break;
            case PR::Action::Cover: if(named("Cover")||named("FeedCover")||named("Slide"))entry.nativeAction=child; break;
            case PR::Action::Motor: break; // The stock game owns continuous barrel spin.
            }
            if(PR::Detachable(entry.profile->feed)&&(named("Magazine")||named("Mag")||named("Clip")))
                entry.nativeMagazine=child;
            if(entry.profile->feed==PR::Feed::Tube&&(named("Loader")||named("Carrier")||named("Gate")))
                entry.nativeGate=child;
            if((entry.profile->feed==PR::Feed::Break&&named("Clip"))||
               (entry.profile->feed==PR::Feed::Cylinder&&named("Slugs")))entry.feedAnchor=child;
            if(named("SteyrPara")&&std::strcmp(entry.profile->name,"Smg_SteyrAug")==0)entry.augReceiver=child;
            if(named("WaltherWA2000")&&std::strcmp(entry.profile->name,"Rifle_Sniper_WaltherWA2000")==0)entry.waltherReceiver=child;
            if(named("Hammer"))entry.nativeHammer=child;
        }
        child=next;
    }
}
PhysicalItem* SelectPhysical(std::uintptr_t player,unsigned side,std::uintptr_t item,int loaded){
    std::uint32_t reference=0;
    std::uintptr_t geometry=0;
    if(!item||!Read(player+(side?0x3AC:0x344)+0x51,reference)||!reference||
       !Read(item+8,geometry)||!geometry)return nullptr;
    for(auto& entry:physical.items){
        if(entry.reference==reference&&entry.item==item&&entry.geometry==geometry)return &entry;
    }
    const auto* profile=ItemProfile(item);
    if(!profile||profile->action==PR::Action::Motor)return nullptr;
    auto* available=&physical.items.emplace_back();
    available->reference=reference;
    available->item=item;
    available->geometry=geometry;
    available->observedLoaded=loaded;
    available->profile=profile;
    FindNativeParts(*available);
    return available;
}
bool ReadPhysicalAmmo(std::uintptr_t player,std::uintptr_t item,PR::Ammo& ammo){
    std::uintptr_t vt=0,countSetter=0;unsigned char spends=0,chamber=0;
    if(!Read(item,vt)||!Read(vt+0x278,countSetter)||countSetter!=NativeProfile::Address(image,0x76BD0)||
       !Read(item+0xFF,spends)||!spends||!Read(item+0xF7,chamber)||!Read(item+0x83,ammo.loaded))return false;
    std::uintptr_t prototype=0;
    const auto* profile=ItemProfile(item,&prototype);
    const int stockCapacity=Capacity(item);
    const auto fixedCapacity=PR::FixedFeedCapacity(profile);
    ammo.capacity=fixedCapacity&&stockCapacity>0?fixedCapacity:stockCapacity;
    std::uint32_t hands=0;
    if(stockCapacity>0&&profile&&profile->feed==PR::Feed::Cylinder&&Read(prototype+0x49,hands)&&hands==2)
        ammo.capacity=2*fixedCapacity;
    const auto reserveMethod=reinterpret_cast<AmmoFn>(NativeProfile::Address(image,0x81290));
    ammo.reserve=reserveMethod(reinterpret_cast<void*>(player),reinterpret_cast<void*>(item));
    ammo.chamber=chamber&&ammo.loaded>0;
    // Scripted range pickups can come with 30 rounds in smaller magazines.
    // The capacity limits the next insertion, not the existing native load.
    return ammo.capacity>0&&ammo.capacity<=2048&&ammo.loaded>=0&&ammo.loaded<=2049&&
        ammo.reserve>=0&&ammo.reserve<=1000000;
}
bool CommitPhysical(std::uintptr_t player,std::uintptr_t item,const PR::Ammo& before,const PR::Ammo& after){
    auto* actor=reinterpret_cast<void*>(player);
    auto* object=reinterpret_cast<void*>(item);
    const auto setCount=reinterpret_cast<SetCountFn>(NativeProfile::Address(image,0x76BD0));
    const auto setReserve=reinterpret_cast<SetReserveFn>(NativeProfile::Address(image,0x81330));
    const auto writeChamber=[item](bool chamber){
        const unsigned char ready=chamber?1:0;
        SIZE_T wrote=0;
        return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(item+0xF7),&ready,sizeof(ready),&wrote)&&wrote==sizeof(ready);
    };
    // Verify the readiness write before creating a new inventory entry. If
    // reserve changes cannot commit, restore the original loaded state.
    setCount(object,after.loaded);
    if(!writeChamber(after.chamber)){setCount(object,before.loaded);return false;}
    if(before.reserve==after.reserve)return true;
    setReserve(actor,object,after.reserve);
    const auto reserve=reinterpret_cast<AmmoFn>(NativeProfile::Address(image,0x81290));
    if(reserve(actor,object)==after.reserve)return true;
    if(!before.reserve&&after.reserve>0&&returnRoundsToNewReserve&&
       returnRoundsToNewReserve(player,item,after.reserve))return true;
    setReserve(actor,object,before.reserve);
    setCount(object,before.loaded);
    writeChamber(before.chamber);
    return false;
}
bool AlignPoint(std::uintptr_t item,unsigned offset,Vec3& point){
    return NativeReference::ItemAlignmentPoint(item,offset,point,
        [](auto at,auto& value){return Read(at,value);},Resolve)&&Finite(point);
}
float PistolSlideForward(const PR::Profile& profile){
    // Fully forward local-Z binds of the single-pistol Slide nodes.
    if(std::strcmp(profile.name,"Gun_Hardballer")==0)return -9.14f;
    if(std::strcmp(profile.name,"Gun_DesertEagle")==0)return 13.84f;
    if(std::strcmp(profile.name,"Gun_Glock18")==0)return 2.52f;
    if(std::strcmp(profile.name,"Gun_SIG-220")==0)return 6.99f;
    return 10.59f; // CZ-G2000
}
bool Anchors(const PhysicalItem& entry,const CameraPose& root,CameraPose& receiver,CameraPose& slide){
    const auto item=entry.item;
    const auto& profile=*entry.profile;
    Vec3 grip{},muzzle{},eject{};
    if(!AlignPoint(item,0x54,grip)||!AlignPoint(item,0xA0,muzzle))return false;
    const bool haveEject=AlignPoint(item,0xA4,eject);
    const auto point=[&](Vec3 local){return Add(root.position,PR::Transform(root.basis,local));};
    const auto hand=point(grip),tip=point(muzzle);
    const auto rear=haveEject?point(eject):hand;
    const bool pistol=profile.action==PR::Action::Slide;
    const bool breech=profile.feed==PR::Feed::Break||profile.feed==PR::Feed::Cylinder;
    auto forward=pistol||breech?root.basis.forward:Subtract(tip,rear);
    const float length=std::sqrt(Dot(forward,forward));
    if(!std::isfinite(length)||length<.001f||(!pistol&&!breech&&
       (length<.015f*physicalUnits||length>1.65f*physicalUnits)))return false;
    forward=Scale(forward,1.f/length);
    auto up=Subtract(root.basis.up,Scale(forward,Dot(root.basis.up,forward)));
    const float height=std::sqrt(Dot(up,up));
    if(height<.2f)return false;
    up=Scale(up,1.f/height);
    if(!pistol&&!breech&&haveEject&&Dot(up,Subtract(rear,hand))<0.f)up=Scale(up,-1.f);
    const Basis basis{forward,up,Cross(up,forward)};
    receiver={basis,Add(Add(PR::Blend(hand,tip,profile.receiverAlong),Scale(up,profile.receiverDown*physicalUnits)),
                        Scale(basis.right,profile.receiverSide*physicalUnits))};
    const bool dragunov=std::strcmp(profile.name,"Rifle_Sniper_Dragunov")==0;
    // Use the stock Slide bind when the separate SVD part is not available.
    const Vec3 actionAnchor=dragunov?point({3.14f,14.17f,-8.28f}):
        Add(haveEject?rear:Add(hand,Scale(up,.064f*physicalUnits)),Scale(forward,-.025f*physicalUnits));
    // Local +Z is the authored receiver's travel axis. The line from the
    // ejection port to the muzzle can slant through the model.
    slide={root.basis,actionAnchor};
    Vec3 local{};
    const auto feedAnchor=entry.nativeMagazine?entry.nativeMagazine:entry.feedAnchor?entry.feedAnchor:entry.nativeGate;
    // A separate native magazine supplies the actual seated socket wholesale.
    if(feedAnchor&&Read(feedAnchor+0x24,local)&&Finite(local)&&
       PR::Near(point(local),entry.nativeMagazine?hand:receiver.position,(entry.nativeMagazine?1.f:.24f)*physicalUnits))
        receiver.position=point(local);
    if(entry.nativeAction&&Read(entry.nativeAction+0x24,local)&&Finite(local)){
        if(pistol)local.z=PistolSlideForward(profile);
        if(PR::Near(point(local),slide.position,.32f*physicalUnits))slide.position=point(local);
    }
    if(std::strcmp(profile.name,"Gun_CZ-G2000")==0){
        // The separate slide pivots at its muzzle end. Grip reaches the
        // serrations using the rear of its authored mesh.
        slide.position=point({muzzle.x,13.3f,-7.6f});
        // The factory magazine is part of the fixed CZ2000 grip. Its
        // heel is centred between Z -9.8 and -4.2 in the authored model.
        receiver={PR::SwingHinge(root.basis,root.basis.right,.17f),point({muzzle.x,.05f,-7.35f})};
    }else if(std::strcmp(profile.name,"Gun_SIG-220")==0){
        slide.position=point({0.f,14.2f,-10.3f});
        receiver={root.basis,point({0.f,.01f,-12.18f})};
    }else if(std::strcmp(profile.name,"Gun_DesertEagle")==0){
        slide.position=point({0.f,13.8f,-1.f});
    }else if(std::strcmp(profile.name,"Rifle_AK47")==0){
        // The side of the statically authored action remains the same in
        // both hands. The larger reach zone includes the top of the handle.
        slide.position=point({3.0f,16.4f,-6.0f});
    }else if(std::strcmp(profile.name,"Rifle_Sniper_R93")==0){
        // The slide pivot is inside the gun. Grip the projecting knob.
        slide.position=point({9.0f,9.6f,-21.8f});
    }else if(std::strcmp(profile.name,"Rifle_Sniper_WaltherWA2000")==0){
        receiver={root.basis,point({-.25f,4.30f,-28.6f})};
        slide.position=point({1.1f,11.9f,-23.4f});
    }else if(std::strcmp(profile.name,"Smg_SteyrAug")==0){
        // Center of the stock handle and its stem in receiver coordinates.
        slide.position=point({-3.35f,15.5f,20.95f});
    }else if(profile.feed==PR::Feed::Tube){
        // Loader is the long fore-end mesh. The opening sits below the
        // receiver alongside the original Slide and cartridge port.
        receiver={root.basis,point({-.68f,9.f,-15.f})};
    }else if(profile.feed==PR::Feed::Belt&&entry.nativeMagazine){
        CameraPose clip;
        if(Read(entry.nativeMagazine,clip)&&ValidatePose(clip,.05f)){
            const auto feedUp=PR::Transform(root.basis,clip.basis.forward);
            if(Dot(feedUp,root.basis.up)>.5f&&std::fabs(Dot(feedUp,root.basis.forward))<.03f)
                receiver.basis={root.basis.forward,feedUp,Cross(feedUp,root.basis.forward)};
        }
    }
    if(profile.feed==PR::Feed::Cylinder){
        CameraPose cylinder{{{0,0,1},{0,1,0},{1,0,0}},{-.08f,15.34f,-.86f}},bind;
        if(entry.nativeAction&&Read(entry.nativeAction,bind)&&ValidatePose(bind,.05f))cylinder=bind;
        slide=PR::World(root,cylinder);
        receiver=PR::Magnum500RearFace(slide);
    }
    if(profile.feed==PR::Feed::Break){
        const bool shortBarrel=std::strcmp(profile.name,"Gun_SawnOffShutgun")==0;
        receiver={root.basis,point(shortBarrel?Vec3{.04f,8.34f,-5.48f}:Vec3{-.15f,11.97f,-13.42f})};
    }
    return ValidatePose(receiver,.05f)&&ValidatePose(slide,.05f);
}
CameraPose OpenFeed(const PhysicalItem& entry,const CameraPose& root,const CameraPose& part,float open){
    if(entry.profile->feed==PR::Feed::Cylinder){
        // Hinge below the left side of the cylinder. Model-space measurements
        // are shared by the rendered part and its rear loading face.
        const auto pivot=Add(root.position,PR::Transform(root.basis,{-2.3f,10.8f,-6.7f}));
        return PR::SwingPart(part,pivot,root.basis.forward,.94f*open);
    }
    if(entry.profile->feed==PR::Feed::Break){
        const bool shortBarrel=std::strcmp(entry.profile->name,"Gun_SawnOffShutgun")==0;
        const Vec3 hinge=shortBarrel?Vec3{0.f,5.7f,1.3f}:Vec3{-.2f,9.4f,-10.8f};
        const auto pivot=Add(root.position,PR::Transform(root.basis,hinge));
        return PR::SwingPart(part,pivot,root.basis.right,.68f*open);
    }
    return part;
}
bool ReadMagazineShape(std::uintptr_t geometry,const CameraPose& mount,PR::MagazineShape& shape,Basis& orientation){
    // Verified static 0x181 position/normal/colour/UV primitive format.
    // Restrict the read to the identified native magazine child.
    std::uintptr_t engine=0,renderer=0,resources=0;
    std::uint32_t primitive=0,format=0,offset=0;
    std::uint16_t count=0;
    if(!Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0x18AE,renderer)||
       !Read(renderer+0x20,resources)||!resources||!Read(geometry+0x68,primitive)||!primitive||
       !Read(resources+primitive,format)||format!=0x181||!Read(resources+primitive+0xE,count)||
       !Read(resources+primitive+0x14,offset)||!offset||!count||count>1024)return false;
    struct Vertex {Vec3 point;std::uint32_t other[6];};
    static_assert(sizeof(Vertex)==36,"Static primitive vertex stride");
    std::array<Vertex,1024> vertices;
    const auto bytes=count*sizeof(Vertex);
    SIZE_T read=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(resources+offset),vertices.data(),bytes,&read)||read!=bytes)
        return false;
    struct Bounds {
        Vec3 low{1,1,1},high{-1,-1,-1};
        void Include(Vec3 point){
            low={std::min(low.x,point.x),std::min(low.y,point.y),std::min(low.z,point.z)};
            high={std::max(high.x,point.x),std::max(high.y,point.y),std::max(high.z,point.z)};
        }
        Vec3 Centre()const{return PR::Blend(low,high,.5f);}
        bool Valid()const{return high.y>=low.y;}
    } hull,lower,middle,upper,aligned;
    for(unsigned i=0;i<count;++i){
        const auto point=Scale(Add(mount.position,PR::Transform(mount.basis,vertices[i].point)),1.f/physicalUnits);
        if(!Finite(point)||std::abs(point.x)>.5f||std::abs(point.y)>.5f||std::abs(point.z)>.5f)return false;
        vertices[i].point=point;
        hull.Include(point);
    }
    const auto height=hull.high.y-hull.low.y;
    if(height<.025f||height>.35f)return false;
    for(unsigned i=0;i<count;++i){
        const auto point=vertices[i].point;
        const float fraction=(point.y-hull.low.y)/height;
        if(fraction>=.78f)upper.Include(point);
        else if(fraction>=.40f)middle.Include(point);
        else lower.Include(point);
    }
    // A curved magazine can bend away from its insertion axis below the
    // mouth. Use the nearest available shaft section below the upper lip.
    const auto shaft=middle.Valid()?middle.Centre():lower.Centre();
    const auto tip=upper.Centre();
    const float tilt=std::clamp(std::atan2(tip.z-shaft.z,tip.y-shaft.y),-.48f,.48f);
    const auto cosine=std::cos(tilt),sine=std::sin(tilt);
    const Basis axis{{0,-sine,cosine},{0,cosine,sine},{1,0,0}};
    const auto inverse=PR::Inverse(axis);
    for(unsigned i=0;i<count;++i)aligned.Include(PR::Transform(inverse,vertices[i].point));
    const auto span=Subtract(aligned.high,aligned.low);
    if(span.x<.008f||span.x>.13f||span.y<.025f||span.y>.35f||span.z<.014f||span.z>.18f)return false;
    shape={aligned.Centre(),span.x*.5f,span.z*.5f,aligned.high.y,PR::Transform(inverse,tip).z};
    shape.grasp.y=aligned.low.y+span.y*.36f;
    orientation=axis;
    return true;
}
CameraPose Pocket(const CameraPose& head,const CameraPose* body,const CameraPose& receiver,unsigned support){
    auto right=body?Scale(body->basis.right,-1.f):head.basis.right;
    right.y=0.f;
    const float length=std::sqrt(Dot(right,right));
    right=length>.2f?Scale(right,1.f/length):Vec3{1,0,0};
    const Vec3 forward=Cross(right,{0,1,0});
    Vec3 centre=head.position;
    if(body){centre.x=body->position.x;centre.z=body->position.z;}
    return {receiver.basis,Add(centre,Scale(Add(Add(Scale(right,support?.22f:-.22f),
        Scale(forward,.13f)),{0,-.49f,0}),physicalUnits))};
}
void PublishVisual(const NativeReload::PhysicalVisual& visual,std::uint32_t tick,const MeshMotions& motions={}){
    AcquireSRWLockExclusive(&lock);
    physicalVisual=visual;physicalVisualTick=tick;meshMotions=motions;
    ReleaseSRWLockExclusive(&lock);
}
bool WritePose(std::uintptr_t geometry,const CameraPose& pose){
    SIZE_T wrote=0;
    return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(geometry),&pose,sizeof(pose),&wrote)&&wrote==sizeof(pose);
}
bool WriteDrawFlags(std::uintptr_t geometry,std::uint32_t flags){
    SIZE_T wrote=0;
    return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(geometry+0x3C),&flags,sizeof(flags),&wrote)&&wrote==sizeof(flags);
}
void __fastcall SubmitPartsHook(void* renderer,void*){
    MeshMotions motions;
    if(NativeReload::PhysicalEnabled()){
        AcquireSRWLockShared(&lock);
        if(GetTickCount()-physicalVisualTick<=100)motions=meshMotions;
        ReleaseSRWLockShared(&lock);
    }
    std::uint32_t mode=0;
    if(!motions.count||!Current(motions.player)||!Read(motions.player+0x1413,mode)||mode!=1){
        originalSubmitParts(renderer);
        return;
    }
    // Native 6B7140 copies each child BaseGeom's local pose into its draw
    // cache before dispatching materials. Override only separate, identified
    // model parts during that call and immediately restore their local pose.
    CameraPose before[std::size(motions.part)]{};
    std::uint32_t flags[std::size(motions.part)]{};
    std::uintptr_t changed[std::size(motions.part)]{},hidden[std::size(motions.part)]{};
    for(unsigned i=0;i<motions.count;++i){
        const auto& part=motions.part[i];
        std::uintptr_t parent=0,ownerGeometry=0;
        if(!Read(part.item+8,ownerGeometry)||ownerGeometry!=part.root||
           !Read(part.geometry+0x50,parent)||parent!=part.root)continue;
        if(part.hide){
            if(Read(part.geometry+0x3C,flags[i])&&WriteDrawFlags(part.geometry,flags[i]|0xC00u))hidden[i]=part.geometry;
            continue;
        }
        if(!Read(part.geometry,before[i])||!ValidatePose(before[i],.05f))continue;
        if(part.placed){
            if(WritePose(part.geometry,part.placement))changed[i]=part.geometry;
            continue;
        }
        auto pose=before[i];
        pose.position=Add(pose.position,part.offset);
        if(part.rotation!=0.f)pose.basis=PR::SwingHinge(pose.basis,Scale(pose.basis.right,-1.f),part.rotation);
        if(WritePose(part.geometry,pose))changed[i]=part.geometry;
    }
    originalSubmitParts(renderer);
    for(unsigned i=motions.count;i>0;--i){
        if(changed[i-1])WritePose(changed[i-1],before[i-1]);
        if(hidden[i-1])WriteDrawFlags(hidden[i-1],flags[i-1]);
    }
}
void ResetGestures(){
    for(auto& entry:physical.items)entry.reload.CancelGesture();
    physical.held[0]=physical.held[1]=nullptr;
    for(unsigned side=0;side<2;++side){
        physical.grip[side]=physical.button[side]={};
        physical.reloadButton[side]={};
    }
    physical.hasSample=false;
    PublishVisual({},0);
    AcquireSRWLockExclusive(&lock);stats.contacts[0]=stats.contacts[1]={};ReleaseSRWLockExclusive(&lock);
}
void AppendPart(NativeReload::PhysicalVisual& visual,const CameraPose& pose,NativeReload::Part part,
                PR::Prop prop=PR::Prop::PistolMagazine,NativeReload::CartridgeModel cartridge=NativeReload::CartridgeModel::Slug,
                const CameraPose* wrist=nullptr,int side=-1){
    if(visual.count>=std::size(visual.parts))return;
    auto& output=visual.parts[visual.count++];
    output={pose,part,prop,cartridge};
    if(wrist){output.wristLocal=PR::Local(*wrist,pose);output.wrist=side;}
}
CameraPose DropPose(const FallingMagazine& drop,DWORD now){
    const float elapsed=float(now-drop.tick)/1000.f;
    auto pose=drop.pose;
    const float gravity=9.8f*physicalUnits;
    const float fall=std::max(0.f,drop.pose.position.y-drop.floor);
    const float impact=(drop.velocity.y+std::sqrt(drop.velocity.y*drop.velocity.y+2.f*gravity*fall))/gravity;
    const float time=std::min(elapsed,impact);
    pose.position=Add(pose.position,Scale(drop.velocity,time));
    pose.position.y=elapsed>=impact?drop.floor:pose.position.y-.5f*gravity*time*time;
    const float angle=(drop.prop==PR::Prop::Cartridge||drop.prop==PR::Prop::Shell)?time*18.f:std::min(time,.43f)*4.f;
    const auto side=pose.basis.right,up=pose.basis.up;
    pose.basis.up=Add(Scale(up,std::cos(angle)),Scale(side,std::sin(angle)));
    pose.basis.right=Cross(pose.basis.up,pose.basis.forward);
    return pose;
}
void ExpireDropped(DWORD now){
    for(auto& drop:physical.dropped){
        if(!drop.active)continue;
        const auto pose=DropPose(drop,now);
        if(pose.position.y==drop.floor&&!drop.landed){
            drop.landed=now;
            if(drop.tracedFloor&&playCue&&drop.profile)playCue(*drop.profile,PR::Cue::Impact,drop.side);
        }
        if(now-drop.tick>1200||(drop.landed&&(!drop.tracedFloor||now-drop.landed>350)))drop.active=false;
    }
}
NativeReload::CartridgeModel EjectedCartridge(const PR::Profile& profile){
    using NativeReload::CartridgeModel;
    if(profile.feed==PR::Feed::Cylinder||!std::strcmp(profile.name,"Gun_DesertEagle")||
       !std::strcmp(profile.name,"Rifle_Sniper_PGM"))return CartridgeModel::Magnum;
    if(!std::strncmp(profile.name,"Rifle_",6)||!std::strcmp(profile.name,"Smg_SteyrAug"))return CartridgeModel::Rifle;
    return CartridgeModel::Pistol;
}
NativeReload::Part ActionPart(PR::Action action){
    using Part=NativeReload::Part;
    switch(action){
    case PR::Action::Slide:return Part::Slide;
    case PR::Action::Bolt:return Part::Bolt;
    case PR::Action::Pump:return Part::Pump;
    case PR::Action::Cylinder:return Part::Cylinder;
    case PR::Action::Hinge:return Part::Hinge;
    case PR::Action::Cover:case PR::Action::Motor:return Part::Cover;
    }
    return Part::Slide;
}
}
namespace NativeReload {
void SetStockInhibition(ReloadInhibited inhibited){stockInhibited=inhibited;}
StockReloadScope::StockReloadScope(std::uintptr_t player,StockPolicy policy,ReloadInhibited inhibited)
    :previousPlayer(stockReload.player),previousPolicy(stockReload.policy),previousInhibited(stockReload.inhibited){
    stockReload={player,policy,inhibited};
}
StockReloadScope::~StockReloadScope(){stockReload={previousPlayer,previousPolicy,previousInhibited};}

bool Initialize(std::uintptr_t executable,Log log){
    image=executable;if(installed)return true;
    // 531522/53157F use this same complete processor. Its cached-spare gate
    // at5314FF may stay zero after a native inventory ammo acquisition.
    const unsigned char processor[]={0x55,0x56,0x57,0x8B,0x7C,0x24,0x10,0x85,0xFF,0x8B,0xF1,0x75,0x1E};
    const unsigned char ready[]={0x56,0x8B,0xF1,0x8B,6,0x6A,0xFF,0xFF,0x90,0xF8,2,0,0,0x84,0xC0};
    const unsigned char ammo[]={0xA1,0xDC,0x3D,0x79,0,0x53,0x8B,0xD9,0x8B,0x88,0xA5,0,0,0};
    const unsigned char action[]={0x53,0x56,0x57,0x8B,0x7C,0x24,0x10,0x8B,0xF1,0x8B,6,0x57,0xFF,0x90,0x7C,4,0,0,0x85,0xC0};
    const unsigned char states[]={0x83,0xEC,0x0C,0x56,0x57,0x8B,0x7C,0x24,0x18,0x83,0xFF,0xFF,0x8B,0xF1};
    const unsigned char capacity[]={0x56,0x8B,0xF1,0x8B,6,0xFF,0x90,0x68,2,0,0};
    const unsigned char intent[]={0xC7,0x86,0x8A,0x13,0,0,1,0,0,0};
    const unsigned char leftIntent[]={0x83,0x8E,0x8A,0x13,0,0,2};
    const unsigned char factory[]={0x6A,0xFF,0x68,0xB3,0x4F,0x70,0,0x64,0xA1,0,0,0,0,0x50};
    const unsigned char actorFactory[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0xE5,0x0C,0x70,0,0x50,0x8B,0x44,0x24,0x10,0x48,0x83,0xF8,0x0E};
    std::uintptr_t ammoSlot=0,actionSlot=0,factorySlot=0,leftCase=0,rightCase=0;
    if(!image||!Match(0x132460,processor,sizeof(processor))||!Match(0x130CE0,ready,sizeof(ready))||
       !Match(0x81290,ammo,sizeof(ammo))||!Match(0x84020,action,sizeof(action))||
       !Match(0x70740,states,sizeof(states))||!Match(0x76B80,capacity,sizeof(capacity))||
       !Match(0x131263,intent,sizeof(intent))||!Match(0x1312A2,leftIntent,sizeof(leftIntent))||
       !Read(NativeProfile::Address(image,0x323D80+0x47C),ammoSlot)||ammoSlot!=NativeProfile::Address(image,0x81290)||
       !Read(NativeProfile::Address(image,0x323D80+0x40C),actionSlot)||actionSlot!=NativeProfile::Address(image,0x84020)||
       !Match(0x128140,factory,sizeof(factory))||!Match(0x80390,actorFactory,sizeof(actorFactory))||
       !Read(NativeProfile::Address(image,0x323D80+0x308),factorySlot)||factorySlot!=NativeProfile::Address(image,0x128140)||
       !Read(NativeProfile::Address(image,0x808AC+11*4),leftCase)||leftCase!=NativeProfile::Address(image,0x80760)||
       !Read(NativeProfile::Address(image,0x808AC+12*4),rightCase)||rightCase!=NativeProfile::Address(image,0x806FC)){
        if(log)log("Native pending reload signatures differ; original reload handling retained.");return false;
    }
    const auto target=reinterpret_cast<void*>(NativeProfile::Address(image,0x128140));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&FactoryHook),reinterpret_cast<void**>(&originalFactory))!=MH_OK){
        if(log)log("Native reload factory hook unavailable; original reload handling retained.");return false;
    }
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalFactory=nullptr;
        if(log)log("Native reload factory hook activation failed; original reload handling retained.");return false;
    }
    factoryInstalled=installed=true;
    const unsigned char instant[]={0x53,0x55,0x56,0x8B,0x74,0x24,0x10,0x57,0x8B,0xF9,0x8B,0x07,0x56};
    const auto normal=reinterpret_cast<void*>(NativeProfile::Address(image,0x132460));
    const auto refill=reinterpret_cast<void*>(NativeProfile::Address(image,0x81360));
    if(Match(0x81360,instant,sizeof(instant))&&
       MH_CreateHook(normal,reinterpret_cast<void*>(&ProcessorHook),reinterpret_cast<void**>(&originalProcessor))==MH_OK){
        if(MH_CreateHook(refill,reinterpret_cast<void*>(&InstantReloadHook),reinterpret_cast<void**>(&originalInstantReload))==MH_OK){
            stockHooksInstalled=MH_EnableHook(normal)==MH_OK&&MH_EnableHook(refill)==MH_OK;
            if(!stockHooksInstalled)MH_RemoveHook(refill);
        }
        if(!stockHooksInstalled){MH_RemoveHook(normal);originalProcessor=nullptr;originalInstantReload=nullptr;}
    }
    if(!stockHooksInstalled&&log)log("Native reload interruption guards unavailable on this executable.");
    if(log)log("Native R/A and empty-magazine reload: scoped per-hand body animations, native timings and actual inventory ammo.");return true;
}
bool ConfigurePhysical(float units,Log log,PlayCue audio,ReturnRounds returnRounds){
    if(!installed||!stockHooksInstalled||!std::isfinite(units)||units<1.f||units>1000.f)return false;
    if(physicalEnabled.load())return true;
    const unsigned char reserve[]={0x56,0x8B,0x74,0x24,0x0C,0x85,0xF6,0x7D,0x02,0x33,0xF6};
    const unsigned char count[]={0x8B,0x44,0x24,0x04,0x89,0x81,0x83,0,0,0,0xC2,0x04,0};
    std::uintptr_t reserveSlot=0;
    if(!Match(0x81330,reserve,sizeof(reserve))||!Match(0x76BD0,count,sizeof(count))||
       !Read(NativeProfile::Address(image,0x323D80+0x480),reserveSlot)||reserveSlot!=NativeProfile::Address(image,0x81330)){
        if(log)log("Physical reload: native ammunition ABI unavailable.");
        return false;
    }
    physicalUnits=units;
    playCue=audio;
    returnRoundsToNewReserve=returnRounds;
    const unsigned char submitParts[]={0x81,0xEC,0xBC,0,0,0,0x53,0x55,0x8B,0xE9,0x8A,0x45,7,0x84,0xC0};
    if(Match(0x2B7140,submitParts,sizeof(submitParts))){
        const auto target=reinterpret_cast<void*>(NativeProfile::Address(image,0x2B7140));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&SubmitPartsHook),reinterpret_cast<void**>(&originalSubmitParts))==MH_OK&&
           MH_EnableHook(target)!=MH_OK){
            MH_RemoveHook(target);
            originalSubmitParts=nullptr;
        }
    }
    NativeShotgunShell::StockUziClip();
    physicalEnabled=true;
    if(log)log("Physical reload enabled: weapon-specific magazines, individual rounds, charging parts and feed covers.");
    return true;
}
bool ButtonOnly(){return !ContractsVRSettings::PhysicalReload();}
bool PhysicalEnabled(){return physicalEnabled.load()&&!ButtonOnly();}
bool ChamberIssuedWeapon(std::uintptr_t player,std::uintptr_t weapon){
    if(!physicalEnabled.load()||!Current(player)||!ItemProfile(weapon))return false;
    std::uint32_t ownerRef=0;
    if(!Read(weapon+0x50,ownerRef)||Resolve(ownerRef)!=player)return false;
    PR::Ammo before;
    if(!ReadPhysicalAmmo(player,weapon,before)||before.loaded)return false;
    auto ready=before;
    ready.loaded=before.capacity;
    // A newly issued gun starts ready, including the continuous minigun belt.
    // Native GiveAll may share one reserve between several issued guns.
    ready.reserve=std::max(0,before.reserve-ready.loaded);
    ready.chamber=true;
    return CommitPhysical(player,weapon,before,ready);
}
void TickPhysical(std::uintptr_t player,const Hands::TrackingFrame* raw,const PhysicalPose& pose,
                  bool gameplay,bool dragActive,StopHand stop,RenderedRoot renderedRoot){
    if(!PhysicalEnabled()||!Current(player))return;
    physicalGameThread=true;
    const auto database=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    std::uintptr_t scene=0;
    if(!database||!Read(database+0xAD8,scene)||!scene){CancelPhysical();return;}
    if(physical.player!=player||physical.scene!=scene){
        physical={};
        physical.player=player;
        physical.scene=scene;
    }
    DWORD foreground=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    std::uint32_t mode=0;unsigned char dialog=0,blocked=0,optic=0,keyhole=0;
    const auto scoped=pose.scopedWeapon&&(Hand(player,0,false)==pose.scopedWeapon||Hand(player,1,false)==pose.scopedWeapon)?pose.scopedWeapon:0;
    if(physical.scopedWeapon!=scoped){ResetGestures();physical.scopedWeapon=scoped;}
    physical.ownsReload=gameplay&&foreground==GetCurrentProcessId()&&stop&&renderedRoot&&
        Read(player+0x1413,mode)&&(mode==1||scoped)&&Read(player+0x414,dialog)&&!dialog&&Read(player+0xB4E,blocked)&&!blocked&&
        Read(player+0x13F7,optic)&&(scoped?optic==1:optic==0)&&Read(player+0x140E,keyhole)&&!keyhole;
    if(PolicyFor(player)==StockPolicy::Inhibited){
        physical.ownsReload=false;
        physical.requested=0;
    }
    if(!physical.ownsReload||pose.suspendGestures){
        ResetGestures();
        return;
    }
    if(physical.reference!=pose.reference){
        ResetGestures();
        physical.reference=pose.reference;
    }
    const auto now=GetTickCount();
    if(physical.requested&&now-physical.requestedAt>900)physical.requested=0;
    const bool tracked=raw&&raw->present&&raw->mounted&&Hands::Fresh(raw->head,now)&&ValidatePose(pose.head,.05f);
    const bool newSample=tracked&&(!physical.hasSample||physical.lastSample!=raw->tick);
    if(!tracked){
        for(unsigned side=0;side<2;++side){
            physical.grip[side]=physical.button[side]={};
            physical.reloadButton[side]={};
        }
        physical.hasSample=false;
    }else if(newSample){
        physical.hasSample=true;
        physical.lastSample=raw->tick;
    }
    bool occupied[2]{true,true};
    std::uint32_t heldReference[2]{};
    PR::Hand grip[2],button[2];
    for(unsigned side=0;side<2;++side){
        std::uint8_t active=0;std::uint32_t ref=0;
        const auto slot=player+(side?0x3AC:0x344);
        if(Read(slot+0x55,active)&&Read(slot+0x51,ref)){
            occupied[side]=active&&ref;
            if(active)heldReference[side]=ref;
        }
        const bool valid=tracked&&pose.valid[side]&&raw->hands[side].inputValid&&Hands::Fresh(raw->hands[side].pose,now)&&
            ValidatePose(pose.hand[side],.05f);
        grip[side].palm=pose.hand[side];
        grip[side].palm.position=Add(pose.hand[side].position,Scale(pose.hand[side].basis.right,PR::PalmAhead*physicalUnits));
        if(newSample||!valid)physical.grip[side].Update(valid,valid?raw->hands[side].grip:0.f,grip[side]);
        else grip[side].valid=true;
        const bool validButton=tracked&&raw->hands[side].inputValid&&Hands::Fresh(raw->hands[side].pose,now);
        if(newSample||!validButton)physical.button[side].Update(validButton,
            validButton&&(raw->hands[side].buttons&ReloadButtons[side])?1.f:0.f,button[side]);
        auto& reloadButton=physical.reloadButton[side];
        if(reloadButton.reference!=heldReference[side]||now-reloadButton.tick>400)reloadButton={};
        if(!scoped&&button[side].pressed&&heldReference[side])reloadButton={heldReference[side],now};
    }
    const bool busy=NativeBusy(player);
    CameraPose body;
    const bool bodyRead=tracked&&NativeBody::WorldRoot(player,[](auto at,auto& value){return Read(at,value);},body)&&
        pose.head.position.y-body.position.y>=.4f*physicalUnits&&pose.head.position.y-body.position.y<=2.5f*physicalUnits&&
        std::hypot(pose.head.position.x-body.position.x,pose.head.position.z-body.position.z)<.65f*physicalUnits;
    const float floor=bodyRead?body.position.y:pose.head.position.y-1.65f*physicalUnits;
    if(tracked)ExpireDropped(now);
    PhysicalVisual visual;
    visual.player=player;
    const FallingMagazine* nativeDropped[2]{};
    Stats::Contacts contacts[2]{};
    NativeRig::VisualFrame rig;
    const bool haveRig=tracked&&NativeRig::VisualSnapshot(rig)&&rig.player==player;
    MeshMotions motions;
    motions.player=player;
    int loaded[2]{};
    PhysicalItem* previous[2]{physical.held[0],physical.held[1]};
    for(unsigned side=0;side<2;++side){
        const auto item=Hand(player,side,false);
        physical.held[side]=item&&Read(item+0x83,loaded[side])?SelectPhysical(player,side,item,loaded[side]):nullptr;
    }
    for(unsigned side=0;side<2;++side)
        if(previous[side]&&previous[side]!=physical.held[side])previous[side]->reload.CancelGesture();
    for(unsigned side=0;side<2;++side){
        const unsigned support=1-side;
        auto* entry=physical.held[side];
        auto& reloadButton=physical.reloadButton[side];
        if(!entry)continue;
        const auto item=entry->item;
        const auto& profile=*entry->profile;
        const bool breakAction=profile.feed==PR::Feed::Break;
        const bool buttonEject=reloadButton.reference==entry->reference;
        const bool eject=!scoped&&(buttonEject||(physical.requested==item&&physical.requestedEject));
        // The mission can issue an item before assembling its separate mesh parts.
        if(eject&&PR::Detachable(profile.feed)&&!entry->nativeMagazine)FindNativeParts(*entry);
        const bool toggleBreak=breakAction&&buttonEject;
        if(scoped&&(scoped!=item||profile.action!=PR::Action::Bolt)){
            entry->reload.CancelGesture();
            continue;
        }
        if(loaded[side]>entry->observedLoaded&&entry->reload.phase==PR::Phase::Idle)entry->reload.inserted=true;
        if(!entry->reload.inserted)motions.hiddenMagazines[side]=entry->nativeMagazine;
        const bool spent=loaded[side]<entry->observedLoaded;
        entry->observedLoaded=loaded[side];
        PR::Input input;
        CameraPose root;
        const bool validRoot=scoped?ValidatePose(root=pose.scopedRoot,.05f):
            tracked&&renderedRoot(player,item,static_cast<int>(side),root);
        const bool canGesture=tracked&&grip[side].valid&&validRoot&&
            Anchors(*entry,root,input.receiver,input.slide);
        const bool nativeIdle=!busy&&Hand(player,side)==item;
        if(!canGesture&&toggleBreak&&nativeIdle){
            PR::Ammo before;
            if(ReadPhysicalAmmo(player,item,before)&&entry->reload.phase!=PR::Phase::Seating){
                input.eject=true;input.feed=profile.feed;input.now=now;
                auto after=before;
                auto next=entry->reload;
                next.Step(input,after);
                stop(player,item,side);
                if(CommitPhysical(player,item,before,after)){
                    entry->reload=next;
                    entry->loading=next.coverOpen;
                    entry->observedLoaded=after.loaded;
                    entry->observedChamber=after.chamber;
                    reloadButton={};
                    if(playCue)playCue(profile,next.coverOpen?PR::Cue::Open:PR::Cue::Close,side);
                }
            }
        }
        if(!canGesture||!nativeIdle){
            if(!nativeIdle||!grip[support].valid||!entry->reload.CompletingReleasedMotion())entry->reload.CancelGesture();
            continue;
        }
        input.hand=grip[support];
        input.eject=eject;
        input.feed=profile.feed;input.prop=profile.prop;input.readyOnInsert=profile.readyOnInsert;
        input.handCyclesAction=profile.handCyclesAction;
        input.opensTube=profile.automaticCycle&&profile.feed==PR::Feed::Tube;
        input.roundsPerGrip=profile.roundsPerGrip;
        input.actionOnly=scoped!=0;
        input.support=support;
        CameraPose mount{},bind{};
        const bool haveMount=entry->nativeMagazine&&Read(entry->nativeMagazine,bind)&&ValidatePose(bind,.05f);
        if(haveMount){
            const auto seated=PR::World(root,bind);
            if(!entry->measuredMagazine){
                entry->shape=PR::DefaultShape(profile.prop);
                ReadMagazineShape(entry->nativeMagazine,PR::Local(input.receiver,seated),entry->shape,entry->magazineBasis);
                entry->measuredMagazine=true;
            }
            input.receiver.basis=PR::Compose(entry->magazineBasis,input.receiver.basis);
            mount=PR::Local(input.receiver,seated);
        }
        input.shape=haveMount?entry->shape:PR::DefaultShape(profile.prop);
        const bool czMagazine=!haveMount&&std::strcmp(profile.name,"Gun_CZ-G2000")==0;
        constexpr float czMagazineCentre=.040f;
        if(czMagazine){
            input.shape.grasp.y+=czMagazineCentre;
            input.shape.top+=czMagazineCentre;
        }
        if(czMagazine||std::strcmp(profile.name,"Gun_SIG-220")==0){
            input.actionBack=.073f;input.actionFront=.18f;
        }
        if(std::strcmp(profile.name,"Gun_DesertEagle")==0){
            input.actionBack=.09f;input.actionFront=.14f;
            input.actionRadius=.112f;input.actionTravel=.036f;
            input.wristAction=true;
        }
        if(std::strcmp(profile.name,"Rifle_AK47")==0)input.actionRadius=.117f;
        const auto closedReceiver=input.receiver;
        if(profile.feed==PR::Feed::Cylinder||profile.feed==PR::Feed::Break)
            input.receiver=OpenFeed(*entry,root,closedReceiver,entry->reload.CoverAmount(now));
        if(profile.action==PR::Action::Pump)input.actionTravel=.076f;
        if(profile.action==PR::Action::Bolt&&profile.cycleAfterShot)input.actionTravel=.081f;
        const auto supportBit=1u<<support;
        const bool ownsGrip=entry->reload.OwnsGrip();
        // Rendering may have provisionally captured the foregrip on this
        // same physical edge before the game-thread poll reaches reload.
        const bool heldForegrip=(pose.heldForegripMask&supportBit)&&!ownsGrip&&!input.hand.pressed;
        input.supportUnavailable=dragActive||heldForegrip||(occupied[support]&&heldReference[support]!=heldReference[side]);
        if(input.supportUnavailable&&entry->reload.OwnsGrip())entry->reload.CancelGesture();
        // Ejection only needs the controller on the weapon side. A currently
        // occupied or inactive opposite hand cannot claim a new gesture.
        const bool acceptsButton=entry->reload.phase==PR::Phase::Idle||
            (breakAction&&entry->reload.phase!=PR::Phase::Seating);
        if(acceptsButton&&input.eject){
            input.hand.valid=true;
            reloadButton={};
        }
        input.units=physicalUnits;input.now=now;
        input.pocket=Pocket(pose.head,bodyRead?&body:nullptr,input.receiver,support);
        if(profile.feed==PR::Feed::Break||profile.feed==PR::Feed::Tube)
            input.pocket.position.y+=.09f*physicalUnits;
        const bool blockedBefore=entry->reload.BlocksFire();
        const auto prior=entry->reload;
        // Match the reach limit of the visible native arm. Pocket and action
        // input still use the controller; the carried mesh and guide use the hand.
        if(!scoped&&haveRig&&rig.arm[support].active&&input.hand.valid){
            const auto& arm=rig.arm[support];
            NativeArmMath::Joints reachable;
            const auto pole=Subtract(arm.elbow,arm.shoulder);
            const NativeArmMath::Joints joints{arm.shoulder,arm.elbow,arm.wrist.position};
            if(NativeArmMath::Solve(joints,pose.hand[support].position,pole,reachable)){
                input.reachablePalm=input.hand.palm;
                input.reachablePalm.position=Add(reachable.wrist,Scale(input.hand.palm.basis.right,PR::PalmAhead*physicalUnits));
                input.limitedReach=true;
            }
        }
        PR::Ammo ammo;
        if(!ReadPhysicalAmmo(player,item,ammo)){entry->reload.CancelGesture();entry->supported=false;continue;}
        if((input.opensTube||PR::FixedFeedCapacity(&profile))&&ammo.loaded>ammo.capacity){
            // Recover the excess from guns saved by older VR builds.
            auto corrected=ammo;
            corrected.reserve+=ammo.loaded-ammo.capacity;
            corrected.loaded=ammo.capacity;
            if(CommitPhysical(player,item,ammo,corrected)){
                ammo=corrected;
                entry->observedLoaded=corrected.loaded;
            }
        }
        if(profile.feed==PR::Feed::Break){
            for(unsigned i=0;i<2;++i)
                input.roundDestination[i]={(i+ammo.loaded==0?.013f:-.013f)*physicalUnits,0,.027f*physicalUnits};
        }else if(profile.feed==PR::Feed::Cylinder){
            for(unsigned i=0;i<2;++i)input.roundDestination[i]=PR::Magnum500RoundOffset(i+ammo.loaded,physicalUnits);
        }
        entry->supported=true;
        if(spent&&entry->reload.inserted&&!entry->reload.coverOpen)entry->loading=false;
        if(profile.automaticCycle&&entry->reload.phase==PR::Phase::Idle&&!entry->reload.coverOpen){
            if(!ammo.chamber&&ammo.loaded>0){
                auto ready=ammo;
                ready.chamber=true;
                if(CommitPhysical(player,item,ammo,ready))ammo=ready;
            }
        }else if(spent&&profile.cycleAfterShot&&entry->observedChamber&&ammo.chamber){
            auto unready=ammo;
            unready.chamber=false;
            if(CommitPhysical(player,item,ammo,unready))ammo=unready;
        }
        entry->observedChamber=ammo.chamber;
        const bool bolt=profile.action==PR::Action::Bolt&&input.handCyclesAction;
        const bool needsChamber=bolt&&entry->reload.inserted&&ammo.loaded>0&&!ammo.chamber;
        if(needsChamber)PR::WidenBoltReachForChambering(input);
        if(entry->reload.phase==PR::Phase::Idle&&!input.actionOnly&&!input.supportUnavailable){
            auto& offer=motions.offer[support];
            offer={item,input.pocket,input.slide,input.actionRadius,input.actionBack,input.actionFront,
                   entry->reload.SpareCount(input,ammo)>0,bolt,needsChamber};
        }
        const bool reachedPocket=entry->reload.PocketSpare(input,ammo)>0;
        if(reachedPocket)motions.sparePocket|=supportBit;
        const bool chargingHandle=bolt&&entry->reload.phase==PR::Phase::Idle&&
            !input.supportUnavailable&&PR::GripsActionHandle(input,needsChamber);
        // A downward controller is a normal pocket stance. A fresh Grip
        // at a real spare or bolt beats an opportunistic foregrip or item.
        if(!reachedPocket&&!chargingHandle&&!ownsGrip&&((pose.foregripMask|pose.floorGripMask)&supportBit))
            input.supportUnavailable=true;
        // Near the loading parts, give the support hand's Grip to the live
        // reload even if it is just outside the action's capture zone.
        const bool reachLoadingParts=entry->loading&&!input.supportUnavailable&&input.hand.valid&&physical.grip[support].down&&
            (reachedPocket||PR::Near(input.hand.palm.position,input.slide.position,.16f*physicalUnits)||
             PR::Near(input.hand.palm.position,input.receiver.position,.13f*physicalUnits));
        const auto before=ammo;
        const auto event=entry->reload.Step(input,ammo);
        if(physical.requested==item)physical.requested=0;
        if(event!=PR::Event::None){
            const bool ammoChanged=before.loaded!=ammo.loaded||before.reserve!=ammo.reserve||before.chamber!=ammo.chamber;
            if(event!=PR::Event::Latch&&event!=PR::Event::Back&&event!=PR::Event::Forward)stop(player,item,side);
            if(ammoChanged&&(Hand(player,side)!=item||!CommitPhysical(player,item,before,ammo))){
                entry->reload=prior;
                entry->reload.CancelGesture();
                ammo=before;
                AcquireSRWLockExclusive(&lock);++stats.physicalRejected;ReleaseSRWLockExclusive(&lock);
            }else{
                entry->observedLoaded=ammo.loaded;
                entry->observedChamber=ammo.chamber;
                if(event==PR::Event::Eject||event==PR::Event::Open||event==PR::Event::Seat)entry->loading=true;
                if(event==PR::Event::Chamber||event==PR::Event::Close)entry->loading=false;
                AcquireSRWLockExclusive(&lock);
                if(event==PR::Event::Eject)++stats.ejected[side];
                if(event==PR::Event::Seat)++stats.seated[side];
                if(event==PR::Event::Chamber)++stats.racked[side];
                ReleaseSRWLockExclusive(&lock);
                if(playCue)switch(event){
                case PR::Event::Eject:playCue(profile,PR::Cue::Eject,side);break;
                case PR::Event::Latch:break; // Alignment is quiet until the game magazine actually seats.
                case PR::Event::Seat:playCue(profile,PR::Cue::Seat,side);break;
                case PR::Event::Back:playCue(profile,PR::Cue::Back,side);break;
                case PR::Event::Forward:playCue(profile,PR::Cue::Cycle,side);break;
                case PR::Event::Chamber:break;
                case PR::Event::Open:playCue(profile,PR::Cue::Open,side);break;
                case PR::Event::Close:playCue(profile,PR::Cue::Close,side);break;
                case PR::Event::TakeSpare:playCue(profile,PR::Cue::TakeSpare,support);break;
                case PR::Event::None:break;
                }
                if(event==PR::Event::Eject&&profile.feed!=PR::Feed::Belt){
                    auto& drop=physical.dropped[physical.nextDrop++%std::size(physical.dropped)];
                    const float fallbackFloor=std::min(floor+.035f*physicalUnits,input.receiver.position.y-.20f*physicalUnits);
                    const auto launch=Scale(input.receiver.basis.up,-.6f*physicalUnits);
                    drop={input.receiver,fallbackFloor,now,true,profile.prop,&profile,side,0,haveMount?item:0,launch};
                    NativeReticleTrace::Contact contact;
                    const auto below=Add(input.receiver.position,{0,-3.f*physicalUnits,0});
                    if(NativeReticleTrace::TraceItem(player,item,input.receiver.position,below,contact,Hand(player,support,false))==
                        NativeReticleTrace::SegmentResult::Hit&&contact.normal.y>.35f&&
                        contact.point.y<=input.receiver.position.y-.035f*physicalUnits){
                        drop.floor=contact.point.y+.035f*physicalUnits;
                        drop.tracedFloor=true;
                    }
                }
                if(event==PR::Event::Chamber&&before.chamber&&ammo.loaded<before.loaded){
                    auto ejection=input.slide;
                    // Start the visual at the same authored port used by the stock weapon.
                    Vec3 port;
                    if(AlignPoint(item,0xA4,port))ejection.position=PR::World(root,CameraPose{{},port}).position;
                    const auto velocity=Scale(Add(Scale(root.basis.right,.95f),Scale(root.basis.up,1.3f)),physicalUnits);
                    auto& drop=physical.dropped[physical.nextDrop++%std::size(physical.dropped)];
                    const auto prop=profile.prop==PR::Prop::Shell?PR::Prop::Shell:PR::Prop::Cartridge;
                    drop={ejection,floor+.012f*physicalUnits,now,true,prop,nullptr,side,0,0,velocity,EjectedCartridge(profile)};
                }
            }
        }else if(!blockedBefore&&entry->reload.BlocksFire())stop(player,item,side);
        if(entry->reload.OwnsGrip()||prior.OwnsGrip()||reachLoadingParts)motions.claimed|=1u<<support;
        contacts[side]={true,entry->reload.coverOpen,static_cast<unsigned>(entry->reload.phase),
            input.pocket.position,input.receiver.position,input.slide.position,input.hand.palm.position,input.slide.basis.forward,
            input.receiver,entry->reload.magazine,PR::SpareMount(input),
            input.limitedReach?input.reachablePalm.position:input.hand.palm.position};
        const bool carrying=entry->reload.MagazineVisible();
        bool renderedMagazine=false;
        if(carrying){
            const auto phase=entry->reload.phase;
            const auto wrist=PR::WristForSpare(entry->reload.magazine,PR::SpareMount(input));
            const float progress=1.f-PR::Smooth(float(now-entry->reload.started)/90.f);
            const float curl=phase==PR::Phase::Seating?progress:1.f;
            motions.grip[support]={wrist,input.shape,curl,input.units,phase==PR::Phase::Latched,!PR::Detachable(profile.feed)};
        }
        if(entry->nativeMagazine&&!entry->reload.inserted){
            MeshMotion motion{item,entry->geometry,entry->nativeMagazine,{},0.f,true};
            if(haveMount){
                const FallingMagazine* drop=nullptr;
                if(!carrying)for(const auto& candidate:physical.dropped)
                    if(candidate.active&&candidate.source==item&&
                       (!drop||now-candidate.tick<now-drop->tick))drop=&candidate;
                if(carrying||drop){
                    const auto grip=carrying?entry->reload.magazine:DropPose(*drop,now);
                    const auto world=PR::World(grip,mount);
                    const bool independent=std::strcmp(profile.name,"Smg_UziMicro")==0&&
                        NativeShotgunShell::StockUziClip().valid&&ValidatePose(world,.05f);
                    if(independent){
                        // The cached Uzi socket draw can survive a local part
                        // override. Keep it hidden and draw the loose stock clip once.
                        AppendPart(visual,world,Part::UziMagazine);
                    }else{
                        motion.placement=PR::Local(root,world);
                        motion.placed=ValidatePose(motion.placement,.05f);
                        motion.hide=!motion.placed;
                    }
                    nativeDropped[side]=independent||motion.placed?drop:nullptr;
                    renderedMagazine=carrying&&(independent||motion.placed);
                }
            }
            motions.hiddenMagazines[side]=motion.hide?motion.geometry:0;
            motions.part[motions.count++]=motion;
        }else motions.hiddenMagazines[side]=0;
        if(entry->waltherReceiver&&!entry->reload.inserted){
            CameraPose nativeReceiver;
            if(Read(entry->waltherReceiver,nativeReceiver)&&ValidatePose(nativeReceiver,.05f)){
                const auto worldReceiver=PR::World(root,nativeReceiver);
                motions.walther.geometry=entry->waltherReceiver;
                motions.walther.removeMagazine=true;
                if(carrying){
                    const auto offset=PR::Local(input.receiver,worldReceiver);
                    motions.walther.magazine=PR::Local(worldReceiver,PR::World(entry->reload.magazine,offset));
                    motions.walther.carryMagazine=ValidatePose(motions.walther.magazine,.05f);
                    renderedMagazine=motions.walther.carryMagazine;
                }
            }
        }
        const bool seating=entry->reload.phase==PR::Phase::Seating;
        const auto rounds=entry->reload.spareRounds;
        const auto* cylinderWrist=profile.feed==PR::Feed::Cylinder&&haveRig&&rig.arm[side].active?
            &rig.arm[side].wrist:nullptr;
        if(entry->feedAnchor&&entry->reload.CoverAmount(now)>.02f)
            motions.part[motions.count++]={item,entry->geometry,entry->feedAnchor,{},0.f,true};
        if(carrying&&!renderedMagazine&&PR::Detachable(profile.feed)){
            auto spare=entry->reload.magazine;
            if(czMagazine)spare.position=Add(spare.position,Scale(spare.basis.up,czMagazineCentre*input.units));
            AppendPart(visual,spare,Part::Ammo,profile.prop);
        }else if(carrying&&!PR::Detachable(profile.feed)){
            for(int i=0;i<rounds;++i)
                if(!seating||entry->reload.SeatProgress(input,i)<1.f)
                    AppendPart(visual,entry->reload.RoundPose(input,i),Part::Ammo,profile.prop,CartridgeModel::Slug,
                        entry->reload.phase==PR::Phase::Carry?nullptr:cylinderWrist,side);
        }
        if(breakAction&&entry->reload.CoverAmount(now)>.02f){
            int seated=ammo.loaded;
            for(int n=0;seating&&n<rounds;++n)
                if(entry->reload.SeatProgress(input,n)>=1.f)++seated;
            for(int n=0;n<std::min(seated,2);++n){
                auto shell=input.receiver;
                const bool shortBarrel=std::strcmp(profile.name,"Gun_SawnOffShutgun")==0;
                const float lateral=n==0?.013f:-.013f;
                shell.position=PR::World(input.receiver,CameraPose{{},{lateral*physicalUnits,0,
                    (shortBarrel?.026f:.027f)*physicalUnits}}).position;
                AppendPart(visual,shell,Part::Ammo,PR::Prop::Shell);
            }
        }
        if(profile.feed==PR::Feed::Cylinder&&entry->reload.CoverAmount(now)>.02f){
            int seated=ammo.loaded;
            for(int n=0;seating&&n<rounds;++n)
                if(entry->reload.SeatProgress(input,n)>=1.f)++seated;
            for(int i=0;i<seated&&i<5;++i){
                auto seatedRound=input.receiver;
                seatedRound.position=Add(seatedRound.position,PR::Transform(seatedRound.basis,
                    PR::Magnum500RoundOffset(i,physicalUnits)));
                AppendPart(visual,seatedRound,Part::Ammo,profile.prop,CartridgeModel::Slug,cylinderWrist,side);
            }
        }
        if(!input.opensTube&&entry->nativeGate&&(entry->reload.phase==PR::Phase::Latched||seating)){
            const float factor=entry->reload.phase==PR::Phase::Seating?
                1.f-PR::Smooth(float(now-entry->reload.started)/125.f):1.f;
            motions.part[motions.count++]={item,entry->geometry,entry->nativeGate,{},.50f*factor};
        }
        const float open=(PR::HasCover(profile.feed)||input.opensTube)?entry->reload.CoverAmount(now):0.f;
        if(open>0.f&&(profile.action==PR::Action::Cylinder||profile.action==PR::Action::Hinge||profile.action==PR::Action::Cover)){
            const bool roll=profile.action==PR::Action::Cylinder;
            const bool hinge=profile.action==PR::Action::Hinge;
            const float angle=(roll?1.05f:hinge?.68f:.85f)*open;
            CameraPose bind;
            if(entry->nativeAction&&(!(hinge||roll)||(Read(entry->nativeAction,bind)&&ValidatePose(bind,.05f)))){
                MeshMotion motion{item,entry->geometry,entry->nativeAction,{},angle};
                if(hinge||roll){
                    const auto part=OpenFeed(*entry,root,PR::World(root,bind),open);
                    motion.placement=PR::Local(root,part);
                    motion.placed=true;
                }
                motions.part[motions.count++]=motion;
            }else if(profile.feed!=PR::Feed::Belt){
                auto part=OpenFeed(*entry,root,input.slide,open);
                if(!hinge&&!roll)part.basis=PR::SwingHinge(part.basis,input.slide.basis.right,angle);
                AppendPart(visual,part,ActionPart(profile.action));
            }
        }
        float travel=entry->reload.travel;
        if(input.opensTube)travel=input.actionTravel*open;
        const bool resetPistol=profile.action==PR::Action::Slide&&!ammo.chamber;
        if(travel>0.f||resetPistol){
            const auto offset=Scale(input.slide.basis.forward,-travel*physicalUnits);
            if(travel>0.f&&entry->augReceiver){
                motions.augReceiver=entry->augReceiver;motions.augTravel=travel*physicalUnits;
            }
            if(travel>0.f&&entry->waltherReceiver){
                motions.walther.geometry=entry->waltherReceiver;
                motions.walther.boltTravel=travel*physicalUnits;
            }
            if(entry->nativeAction){
                const auto local=PR::Transform(PR::Inverse(root.basis),offset);
                MeshMotion motion{item,entry->geometry,entry->nativeAction,local};
                CameraPose slidePose;
                if(profile.action==PR::Action::Slide&&Read(entry->nativeAction,slidePose)&&ValidatePose(slidePose,.05f)){
                    // Use absolute travel from the forward bind, including
                    // the empty frame and the frame after seating a fresh mag.
                    slidePose.position.z=PistolSlideForward(profile)-travel*physicalUnits;
                    motion.placement=slidePose;motion.placed=true;
                }
                motions.part[motions.count++]=motion;
            }else if(travel>0.f&&!entry->augReceiver&&!entry->waltherReceiver){
                auto part=input.slide;
                part.position=Add(part.position,offset);
                AppendPart(visual,part,ActionPart(profile.action));
            }
            if(travel>0.f&&entry->nativeHammer)
                motions.part[motions.count++]={item,entry->geometry,entry->nativeHammer,{},-.55f*std::min(entry->reload.travel/.038f,1.f)};
        }
        if(entry->reload.phase==PR::Phase::Slide){
            auto wrist=input.hand.palm;
            auto contact=entry->reload.slideStart;
            contact.z-=travel*physicalUnits;
            wrist.position=Subtract(PR::World(input.slide,CameraPose{{},contact}).position,Scale(wrist.basis.right,PR::PalmAhead*physicalUnits));
            motions.grip[support]={wrist,{},0.f,input.units,true};
        }
    }
    if(tracked)for(const auto& drop:physical.dropped)
        if(drop.active&&nativeDropped[0]!=&drop&&nativeDropped[1]!=&drop)
            AppendPart(visual,DropPose(drop,now),Part::Ammo,drop.prop,drop.cartridge);
    if(scoped)PublishVisual({},now);else PublishVisual(visual,now,motions);
    AcquireSRWLockExclusive(&lock);
    stats.contacts[0]=contacts[0];stats.contacts[1]=contacts[1];
    stats.head=pose.head;stats.controller[0]=pose.hand[0];stats.controller[1]=pose.hand[1];
    ReleaseSRWLockExclusive(&lock);
}
bool OwnsGrip(std::uintptr_t player,unsigned side){
    if(!PhysicalEnabled()||side>1)return false;
    AcquireSRWLockShared(&lock);
    const bool owned=meshMotions.player==player&&(meshMotions.claimed&(1u<<side))&&GetTickCount()-physicalVisualTick<=100;
    ReleaseSRWLockShared(&lock);
    return owned;
}
bool SparePocketFocus(std::uintptr_t player,unsigned side){
    if(!PhysicalEnabled()||side>1)return false;
    AcquireSRWLockShared(&lock);
    const bool offered=meshMotions.player==player&&(meshMotions.sparePocket&(1u<<side))&&GetTickCount()-physicalVisualTick<=100;
    ReleaseSRWLockShared(&lock);
    return offered;
}
bool PrefersGrip(std::uintptr_t player,std::uintptr_t weapon,unsigned side,const CameraPose& wrist){
    if(!PhysicalEnabled()||side>1||!weapon||!ValidatePose(wrist,.05f))return false;
    AcquireSRWLockShared(&lock);
    const auto offer=meshMotions.player==player&&GetTickCount()-physicalVisualTick<=100?
        meshMotions.offer[side]:MeshMotions::GripOffer{};
    ReleaseSRWLockShared(&lock);
    if(offer.weapon!=weapon)return false;
    PR::Input input;
    input.units=physicalUnits;input.pocket=offer.pocket;input.slide=offer.handle;
    input.actionRadius=offer.actionRadius;input.actionBack=offer.actionBack;input.actionFront=offer.actionFront;
    input.hand.valid=true;input.hand.palm=wrist;
    input.hand.palm.position=Add(wrist.position,Scale(wrist.basis.right,PR::PalmAhead*input.units));
    return (offer.spare&&PR::ReachesPocket(input))||(offer.bolt&&PR::GripsActionHandle(input,offer.needsChamber));
}
bool AugHandleMotion(std::uintptr_t& model,float& travel){
    if(!PhysicalEnabled())return false;
    AcquireSRWLockShared(&lock);
    const bool active=meshMotions.augReceiver&&GetTickCount()-physicalVisualTick<=100;
    model=active?meshMotions.augReceiver:0;
    travel=active?meshMotions.augTravel:0.f;
    ReleaseSRWLockShared(&lock);
    return active;
}
bool WaltherPartMotion(WaltherParts& parts){
    AcquireSRWLockShared(&lock);
    const bool valid=PhysicalEnabled()&&meshMotions.walther.geometry&&GetTickCount()-physicalVisualTick<=100;
    parts=valid?meshMotions.walther:WaltherParts{};
    ReleaseSRWLockShared(&lock);
    return valid;
}
std::array<std::uintptr_t,2> HiddenMagazines(){
    if(!PhysicalEnabled())return {};
    AcquireSRWLockShared(&lock);
    const auto player=meshMotions.player;
    auto magazines=GetTickCount()-physicalVisualTick<=100?meshMotions.hiddenMagazines:std::array<std::uintptr_t,2>{};
    ReleaseSRWLockShared(&lock);
    if(!magazines[0]&&!magazines[1])return {};
    if(!Current(player))return {};
    for(unsigned side=0;side<magazines.size();++side){
        if(!magazines[side])continue;
        std::uintptr_t parent=0;
        const auto heldBy=[&](unsigned hand){
            const auto item=Hand(player,hand,false);
            std::uintptr_t root=0;
            return item&&Read(item+8,root)&&root==parent;
        };
        // A transfer can update the native hand slots before the next reload sample.
        if(!Read(magazines[side]+0x50,parent)||!parent||(!heldBy(side)&&!heldBy(1-side)))magazines[side]=0;
    }
    return magazines;
}
MagazineHand SupportGrip(std::uintptr_t player,unsigned side){
    if(!PhysicalEnabled()||side>1)return {};
    AcquireSRWLockShared(&lock);
    const auto grip=meshMotions.player==player&&GetTickCount()-physicalVisualTick<=100?meshMotions.grip[side]:MagazineHand{};
    ReleaseSRWLockShared(&lock);
    return grip;
}
bool RequestPhysical(std::uintptr_t player,std::uintptr_t item,bool eject){
    if(!PhysicalEnabled()||!physicalGameThread||physical.player!=player||!Current(player)||PolicyFor(player)==StockPolicy::Inhibited||
       (Hand(player,0,false)!=item&&Hand(player,1,false)!=item)||!ItemProfile(item))return false;
    PR::Ammo ammo;
    if(!ReadPhysicalAmmo(player,item,ammo))return false;
    physical.requested=item;physical.requestedAt=GetTickCount();physical.requestedEject=eject;
    return true;
}
void CancelPhysical(){
    if(!physical.player)return;
    physical={};
    PublishVisual({},0);
    AcquireSRWLockExclusive(&lock);stats.contacts[0]=stats.contacts[1]={};ReleaseSRWLockExclusive(&lock);
}
PhysicalVisual PhysicalParts(){
    if(!PhysicalEnabled())return {};
    AcquireSRWLockShared(&lock);
    const auto visual=GetTickCount()-physicalVisualTick<=100?physicalVisual:PhysicalVisual{};
    ReleaseSRWLockShared(&lock);
    return visual;
}
bool EmptyWithReserve(std::uintptr_t player,std::uintptr_t weapon){
    if(!installed||ButtonOnly()||!Current(player)||!weapon||PolicyFor(player)==StockPolicy::Inhibited||UsesPhysical(player,weapon))return false;
    const int side=NativeWeaponMath::OwnedHand(player,weapon,NativeProfile::Address(image,0x319178),
        [](auto at,auto& value){return Read(at,value);},Resolve);
    std::int32_t magazine=0;
    return side>=0&&Hand(player,static_cast<unsigned>(side))==weapon&&Read(weapon+0x83,magazine)&&magazine==0&&
        reinterpret_cast<AmmoFn>(NativeProfile::Address(image,0x81290))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(weapon))>0;
}
bool CanChangeUtilityHands(std::uintptr_t player){
    return installed&&Current(player)&&!NativeBusy(player);
}
bool CanChangeHands(std::uintptr_t player,std::uintptr_t weapon){
    if(!weapon||!CanChangeUtilityHands(player))return false;
    unsigned char reload=0,chamber=0;
    return Read(weapon+0xF8,reload)&&!reload&&Read(weapon+0xF9,chamber)&&!chamber;
}
bool HandBusy(std::uintptr_t player,std::uintptr_t weapon,unsigned side){
    if(!installed||side>1||!Current(player)||!weapon||Hand(player,side,false)!=weapon)return false;
    if(UsesPhysical(player,weapon)&&physical.held[side]&&physical.held[side]->item==weapon&&physical.held[side]->reload.BlocksFire())
        return true;
    if(NativeReloadState::CaptureHand(image,player,side,[](auto at,auto& value){return Read(at,value);}))return true;
    std::uintptr_t vt=0,method=0;
    if(!Read(player,vt)||!Read(vt+0x2F8,method)||method!=NativeProfile::Address(image,0x70740))return false;
    const unsigned reload=side?0xDu:0xCu,chamber=side?0xEu:0xFu;
    return reinterpret_cast<StateFn>(method)(reinterpret_cast<void*>(player),reload)||
        reinterpret_cast<StateFn>(method)(reinterpret_cast<void*>(player),chamber)||
        reinterpret_cast<StateFn>(method)(reinterpret_cast<void*>(player),NativeReloadState::DualReload);
}
bool RequestManual(std::uintptr_t player,std::uintptr_t weapon){
    if(!installed||!Current(player)||!weapon||PolicyFor(player)==StockPolicy::Inhibited||
       (Hand(player,0,false)!=weapon&&Hand(player,1,false)!=weapon))return false;
    if(UsesPhysical(player,weapon))return false;
    if(owner!=player){owner=player;weapons[0]=weapons[1]=0;attempted[0]=attempted[1]=0;
        requests[0]=requests[1]={};reloadArmed[0]=reloadArmed[1]=reloadDown[0]=reloadDown[1]=false;}
    Queue(weapon,true);return true;
}
void Tick(std::uintptr_t player,const Hands::TrackingFrame* raw,bool gameplay,StopHand stop){
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::ReloadControl));
    if(!installed)return;
    const auto stockPolicy=PolicyFor(player);
    const bool buttonOnly=ButtonOnly();
    if(buttonOnly)CancelPhysical();
    std::uint32_t mask=0;const auto now=GetTickCount();
    const bool current=Current(player);
    if(current)Read(player+0x138A,mask);
    if(current&&stockPolicy==StockPolicy::Inhibited){
        // Pending button/keyboard requests must not replay after the native
        // action restores the hands to the player.
        reloadArmed[0]=reloadArmed[1]=reloadDown[0]=reloadDown[1]=false;
        requests[0]=requests[1]={};
        if(mask&3u)WithdrawManualIntent(player,mask&3u,mask);
        AcquireSRWLockExclusive(&lock);stats.pendingMask=mask&3u;ReleaseSRWLockExclusive(&lock);
        return;
    }
    if(current)Observe(player);
    AcquireSRWLockExclusive(&lock);stats.pendingMask=mask&3u;ReleaseSRWLockExclusive(&lock);
    DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    std::uint32_t mode=0;unsigned char scope=0,keyhole=0,dialog=0,blocked=0;
    const bool fresh=raw&&raw->present&&raw->mounted&&Hands::Fresh(raw->head,now);
    if(!gameplay||!current||foreground!=GetCurrentProcessId()||!fresh||!stop||
       !Read(player+0x1413,mode)||mode!=1||!Read(player+0x13F7,scope)||scope||!Read(player+0x140E,keyhole)||keyhole||
       !Read(player+0x414,dialog)||dialog||!Read(player+0xB4E,blocked)||blocked){
        reloadArmed[0]=reloadArmed[1]=reloadDown[0]=reloadDown[1]=false;
        // ScopeExit is asynchronous. Keep its exact-item request until the
        // same live player's native optic flag clears. Focus/tracking loss
        // or a non-optical menu revokes it. No R bit waits in the old slot.
        unsigned char optical=0;
        if(!current||owner!=player||foreground!=GetCurrentProcessId()||!fresh||
           !Read(player+0x13F7,optical)||!optical)requests[0]=requests[1]={};
        return;
    }
    if(owner!=player){owner=player;weapons[0]=weapons[1]=0;attempted[0]=attempted[1]=0;
        requests[0]=requests[1]={};reloadArmed[0]=reloadArmed[1]=reloadDown[0]=reloadDown[1]=false;}
    std::uintptr_t held[2]={Hand(player,0,false),Hand(player,1,false)};
    // Requests identify the actual inventory item, never the old slot. A
    // transfer can move a queued request; holstering/removal cancels it.
    for(auto& request:requests)if(request.item!=held[0]&&request.item!=held[1])request={};
    for(unsigned side=0;side<2;++side){
        if(weapons[side]!=held[side]){
            attempted[side]=0;weapons[side]=held[side];
            std::int32_t magazine=0;
            if(!buttonOnly&&held[side]&&Read(held[side]+0x83,magazine)&&magazine==0)Queue(held[side],false);
        }
    }
    for(unsigned side=0;side<2;++side){
        if(!raw->hands[side].inputValid||!Hands::Fresh(raw->hands[side].pose,now)){
            reloadArmed[side]=reloadDown[side]=false;
            continue;
        }
        const bool down=(raw->hands[side].buttons&ReloadButtons[side])!=0;
        if(!down)reloadArmed[side]=true;
        if(down&&!reloadDown[side]&&reloadArmed[side]){
            reloadArmed[side]=false;
            const auto item=Hand(player,side);std::int32_t magazine=0;
            if(item&&!UsesPhysical(player,item)&&Read(item+0x83,magazine)&&magazine>=0&&Partial(item,magazine))Queue(item,true);
        }
        reloadDown[side]=down;
    }
    // Native532460 itself refuses a second reload while0C/0D is live. Keep
    // the other item's intent until the previous native action/chamber ends,
    // including the interval before item+F8 is set. Do not interrupt it.
    if(NativeBusy(player))return;
    for(const unsigned side:{1u,0u}){
        const unsigned bit=side?1u:2u;
        if(!raw->hands[side].inputValid||!Hands::Fresh(raw->hands[side].pose,now))continue;
        const auto item=Hand(player,side);if(!item)continue;
        if(UsesPhysical(player,item)){
            if(mask&bit)WithdrawManualIntent(player,bit,mask);
            for(auto& request:requests)if(request.item==item)request={};
            continue;
        }
        std::int32_t magazine=0;
        if(!Read(item+0x83,magazine)||magazine<0||magazine>1000000)continue;
        Request* queued=nullptr;
        for(auto& request:requests)if(request.item==item)queued=&request;
        const bool nativeRequest=(mask&bit)!=0;
        const bool manual=queued&&queued->manual;
        if(manual&&!Partial(item,magazine)){*queued={};if(!nativeRequest)continue;}
        if(queued&&!queued->manual&&(buttonOnly||magazine>0)){*queued={};queued=nullptr;}
        const bool automatic=!buttonOnly&&!nativeRequest&&!manual&&magazine==0&&
            (queued||NativeWeaponMath::TriggerHeld(raw->hands[side].trigger));
        if(!nativeRequest&&!manual&&!automatic)continue;
        if(attempted[side]&&now-attempted[side]<250)continue;
        if(!reinterpret_cast<ReadyFn>(NativeProfile::Address(image,0x130CE0))(reinterpret_cast<void*>(player),true))continue;
        attempted[side]=now;
        if(reinterpret_cast<AmmoFn>(NativeProfile::Address(image,0x81290))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(item))<=0)continue;
        const bool introduced=manual&&!nativeRequest;
        if(introduced&&!ManualIntent(player,bit,mask))continue;
        const bool requested=(mask&bit)!=0;
        stop(player,item,side);
        {
            DispatchLease lease(player,item,side);
            reinterpret_cast<ReloadFn>(NativeProfile::Address(image,0x132460))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(item));
        }
        Observe(player); // Also sample an action installed synchronously by this dispatch.
        std::uint32_t after=mask;if(Read(player+0x138A,after))mask=after;
        const bool accepted=requested&&!(mask&bit);
        // A refused module-created intent is withdrawn in this SAME call.
        // Otherwise a subsequent Slip/Attach could make native532460 apply
        // that slot bit to a different item before our next update. Preserve
        // genuine native keyboard-R bits and the queued exact-item request.
        if(introduced&&!accepted)WithdrawManualIntent(player,bit,mask);
        // The native processor consumes the bit when it accepts the action.
        // Empty-mag requests have no bit, and remain retryable if refused.
        if(queued&&(requested?accepted:NativeBusy(player)||Hand(player,side)!=item)) *queued={};
        AcquireSRWLockExclusive(&lock);++stats.attempts[side];
        if(accepted)++stats.consumed[side];
        if(automatic)++stats.automatic[side];
        stats.pendingMask=mask&3u;ReleaseSRWLockExclusive(&lock);
        break; // native per-hand actions and reserve transactions are serial
    }
}

Stats Status(){AcquireSRWLockShared(&lock);auto out=stats;ReleaseSRWLockShared(&lock);out.installed=installed;out.factoryInstalled=factoryInstalled;out.physicalEnabled=PhysicalEnabled();return out;}
}

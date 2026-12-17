// Production PlayerUpdateHook AND production NativeReload::Tick. Private
// retail-layout objects/native leaf thunks only: no game, input or named IPC.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <deque>
#include <map>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
namespace Fixture {
constexpr std::uintptr_t Player=0x10000,Left=0x20000,Right=0x30000;
constexpr std::uintptr_t Muzzle=0x82000,Grip=0x82100,Modifier=0x82200,MuzzleGeometry=0x82300,GripGeometry=0x82400;
DWORD now=100;
void* mapping=nullptr;
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
[[noreturn]] void Fatal(const char* label){std::fprintf(stderr,"FAIL: unexpected fixture call: %s\n",label);std::exit(1);}
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
BOOL WINAPI Read(HANDLE,LPCVOID address,LPVOID output,SIZE_T bytes,SIZE_T* got){
    const auto it=memory.find(reinterpret_cast<std::uintptr_t>(address));
    if(it==memory.end()||it->second.size()!=bytes){if(got)*got=0;return FALSE;}
    std::memcpy(output,it->second.data(),bytes);if(got)*got=bytes;return TRUE;
}
BOOL WINAPI Write(HANDLE,LPVOID address,LPCVOID value,SIZE_T bytes,SIZE_T* got){
    if(reinterpret_cast<std::uintptr_t>(address)!=Player+0x138A||bytes!=sizeof(std::uint32_t))Fatal("write outside native reload-intent word");
    std::uint32_t mask=0;std::memcpy(&mask,value,bytes);Put(Player+0x138A,mask);if(got)*got=bytes;return TRUE;
}
template<class T>T Get(std::uintptr_t at){T value{};SIZE_T got=0;if(!Read(nullptr,reinterpret_cast<void*>(at),&value,sizeof(value),&got)){
    std::fprintf(stderr,"FAIL: missing private memory %08lx size%zu\n",static_cast<unsigned long>(at),sizeof(value));std::exit(1);}return value;}
DWORD Now(){return now;}
HWND Foreground(){return reinterpret_cast<HWND>(1);}
DWORD Focus(HWND,DWORD* pid){*pid=GetCurrentProcessId();return 1;}
HANDLE WINAPI OpenMapping(DWORD,BOOL,LPCWSTR){return reinterpret_cast<HANDLE>(1);}
LPVOID WINAPI Map(HANDLE,DWORD,DWORD,DWORD,SIZE_T){return mapping;}
BOOL WINAPI Close(HANDLE){return TRUE;}
BOOL WINAPI Unmap(LPCVOID){return TRUE;}
}
#define ReadProcessMemory Fixture::Read
#define WriteProcessMemory Fixture::Write
#define GetTickCount Fixture::Now
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::Focus
#define OpenFileMappingW Fixture::OpenMapping
#define MapViewOfFile Fixture::Map
#define CloseHandle Fixture::Close
#define UnmapViewOfFile Fixture::Unmap
#include "game/weapons/native_weapon.cpp"
// Separate namespace keeps the two production .cpp private globals separate.
// All public/shared headers are included at global scope before this include.
#include "game/weapons/native_reload_state.hpp"
#include "game/core/native_vr_settings.hpp"
#include "game/character/native_body.hpp"
#include "game/weapons/physical_reload.hpp"
#include "game/weapons/native_shotgun_shell.hpp"
#include <iterator>
namespace ReloadImplementation {
namespace NativeReload {
using ::NativeReload::Stats;using ::NativeReload::Log;using ::NativeReload::StopHand;
using ::NativeReload::PlayCue;using ::NativeReload::ReturnRounds;using ::NativeReload::WaltherParts;
using ::NativeReload::PhysicalPose;using ::NativeReload::PhysicalVisual;
using ::NativeReload::Part;using ::NativeReload::RenderedRoot;using ::NativeReload::MagazineHand;
using ::NativeReload::CartridgeModel;
using ::NativeReload::ReloadInhibited;using ::NativeReload::StockPolicy;
class StockReloadScope {
public:
    StockReloadScope(std::uintptr_t player,StockPolicy policy,ReloadInhibited inhibited);
    ~StockReloadScope();
private:
    std::uintptr_t previousPlayer;
    StockPolicy previousPolicy;
    ReloadInhibited previousInhibited;
};
bool ButtonOnly();
bool PhysicalEnabled();
void CancelPhysical();
}
#include "game/weapons/native_reload.cpp"
}
#undef ReadProcessMemory
#undef WriteProcessMemory
#undef GetTickCount
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
#undef OpenFileMappingW
#undef MapViewOfFile
#undef CloseHandle
#undef UnmapViewOfFile
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){Fixture::Fatal("MH_CreateHook");}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){Fixture::Fatal("MH_EnableHook");}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){Fixture::Fatal("MH_DisableHook");}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){Fixture::Fatal("MH_RemoveHook");}

namespace Fixture {
unsigned checks=0,originalUpdates=0,fastRefills=0,reloadDispatches=0,startCalls=0,stops=0;
unsigned activeState=0;
bool scope=false,scopeExitRequest=false,cinematic=false,releaseCollection=false,replaceActor=false;
bool probeStockRefill=false;
unsigned scopeTicks=0,reticleRefreshes=0;
unsigned shotCalls=0,aimStops=0;
enum class StowAttempt {None,Failed,Successful};
StowAttempt stowAttempt=StowAttempt::None;
Vec3 nativeTarget{},firedTarget{};
Vec3 renderedRootPosition{0,145,0};
NativeHands::VisualTargets trackedHands;
NativeRig::VisualFrame heldRig;
std::vector<char> order;
HandsIPC::SharedTracking shared{};
Hands::TrackingFrame raw;
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
std::uintptr_t __thiscall Resolve(void* database,std::uint32_t reference){
    if(database!=reinterpret_cast<void*>(0x70000))Fatal("Resolve database");
    return reference==1?Player:reference==2?Left:reference==3?Right:reference==5?Muzzle:reference==6?Grip:0;
}
bool __thiscall State(void* actor,unsigned state){if(actor!=reinterpret_cast<void*>(Player))Fatal("state actor");return activeState==state;}
bool __thiscall Ready(void* actor,bool hands){if(actor!=reinterpret_cast<void*>(Player)||!hands)Fatal("ready actor/hands");return true;}
int __thiscall Ammo(void* actor,void* item){
    if(actor!=reinterpret_cast<void*>(Player)||(item!=reinterpret_cast<void*>(Left)&&item!=reinterpret_cast<void*>(Right)))Fatal("ammo actor/item");
    return 70;
}
int __thiscall Capacity(void* item){if(item!=reinterpret_cast<void*>(Left)&&item!=reinterpret_cast<void*>(Right))Fatal("capacity item");return 7;}
void __thiscall Stop(void* item){if(item!=reinterpret_cast<void*>(Left)&&item!=reinterpret_cast<void*>(Right))Fatal("stop item");++stops;order.push_back('S');}
void __thiscall Start(void*){++startCalls;order.push_back('F');}
void __thiscall FinishAim(void* actor){
    if(actor!=reinterpret_cast<void*>(Player)||!Get<std::uint8_t>(Player+0x2CB))Fatal("native aim stop actor/state");
    ++aimStops;
    order.push_back('A');
    Put(Player+0x2CB,std::uint8_t(0));
}
void __thiscall Target(void*,const Vec3* target){nativeTarget=*target;}
void __thiscall Root(void*,Basis* basis,Vec3* position){
    *basis={{0,0,1},{0,1,0},{1,0,0}};
    *position=renderedRootPosition;
}
void __thiscall Fire(void* item){
    if(item!=reinterpret_cast<void*>(Right))Fatal("fire item");
    ++shotCalls;firedTarget=nativeTarget;
    Put(Right+0x83,Get<int>(Right+0x83)-1);
}
void __thiscall Reload(void* actor,void* item){
    if(actor!=reinterpret_cast<void*>(Player)||item!=reinterpret_cast<void*>(Right)||activeState)Fatal("reload actor/item/busy");
    Check(!fireState[1].running&&!fireState[1].armed,"real reload module invokes real StopForReload before native action dispatch");
    ++reloadDispatches;order.push_back('Q');activeState=0xD;
    Put(Player+0x138A,Get<std::uint32_t>(Player+0x138A)&~1u);
    // Native0D exists before its deferred update has set either F8 or F9.
}
void __thiscall InstantRefill(void*,void*){++fastRefills;Put(Right+0x83,7);}
void __thiscall OriginalUpdate(void* actor){
    if(actor!=reinterpret_cast<void*>(Player))Fatal("native update actor");++originalUpdates;order.push_back('N');
    if(releaseCollection){Put(0x70004,0u);return;}
    if(replaceActor){Put(0x60008,Player+4);return;}
    // Independently reversed531170 can reach actor's immediate refill helper
    // before our old post-update poll sees zero. Model that native leaf only;
    // the interception/order and entire reload eligibility module are real.
    if(!activeState&&!scope&&Get<int>(Right+0x83)==0){
        if(probeStockRefill)ReloadImplementation::InstantReloadHook(actor,nullptr,reinterpret_cast<void*>(Right));
        else InstantRefill(actor,reinterpret_cast<void*>(Right));
    }
}
std::uintptr_t Stack(){std::uintptr_t value;__asm__ __volatile__("movl %%esp,%0":"=r"(value));return value;}
void Publish(){
    now+=16;raw.tick=raw.head.tick=raw.hands[0].pose.tick=raw.hands[1].pose.tick=now;
    HandsIPC::PublishFrame(&shared,raw);
}
void Update(){Publish();const auto before=Stack();PlayerUpdateHook(reinterpret_cast<void*>(Player),nullptr);
    Check(before==Stack(),"actual player-update/reload callbacks preserve x86 caller stack");}
void Reset(){
    activeState=0;scope=scopeExitRequest=cinematic=releaseCollection=replaceActor=false;originalUpdates=fastRefills=reloadDispatches=startCalls=stops=scopeTicks=reticleRefreshes=0;order.clear();
    Put(0x60008,Player);Put(0x70004,0x80000u);
    Put(Player+0x1413,1u);Put(Player+0x2CB,std::uint8_t(0));
    Put(Player+0x395,2u);Put(Player+0x3FD,3u);
    aimStops=0;stowAttempt=StowAttempt::None;
    fireState[0]={Player,Left,true,false};fireState[1]={Player,Right,true,true};
    ReloadImplementation::owner=0;ReloadImplementation::requests[0]=ReloadImplementation::requests[1]={};
    ReloadImplementation::attempted[0]=ReloadImplementation::attempted[1]=0;
    ReloadImplementation::weapons[0]=ReloadImplementation::weapons[1]=0;
    Put(Left+0x83,7);Put(Right+0x83,0);Put(Player+0x138A,0u);
    Put(Player+0x13F7,std::uint8_t(0));raw.hands[0].trigger=0;raw.hands[1].trigger=1;
    raw.hands[1].buttons=0;Publish();
}
}
namespace NativeReload {
bool Initialize(std::uintptr_t,Log){Fixture::Fatal("reload Initialize");}
bool ButtonOnly(){return ReloadImplementation::NativeReload::ButtonOnly();}
bool PhysicalEnabled(){return false;}
void SetStockInhibition(ReloadInhibited inhibited){ReloadImplementation::NativeReload::SetStockInhibition(inhibited);}
StockReloadScope::StockReloadScope(std::uintptr_t player,StockPolicy policy,ReloadInhibited inhibited)
    :previousPlayer(ReloadImplementation::stockReload.player),previousPolicy(ReloadImplementation::stockReload.policy),
     previousInhibited(ReloadImplementation::stockReload.inhibited){ReloadImplementation::stockReload={player,policy,inhibited};}
StockReloadScope::~StockReloadScope(){ReloadImplementation::stockReload={previousPlayer,previousPolicy,previousInhibited};}
void TickPhysical(std::uintptr_t,const Hands::TrackingFrame*,const PhysicalPose&,bool,bool,StopHand,RenderedRoot){}
void CancelPhysical(){}
void Tick(std::uintptr_t actor,const Hands::TrackingFrame* controls,bool gameplay,StopHand stop){
    Fixture::order.push_back('R');ReloadImplementation::NativeReload::Tick(actor,controls,gameplay,stop);
}
bool HandBusy(std::uintptr_t actor,std::uintptr_t item,unsigned side){return ReloadImplementation::NativeReload::HandBusy(actor,item,side);}
bool CanChangeHands(std::uintptr_t actor,std::uintptr_t item){return ReloadImplementation::NativeReload::CanChangeHands(actor,item);}
bool RequestManual(std::uintptr_t actor,std::uintptr_t item){return ReloadImplementation::NativeReload::RequestManual(actor,item);}
}
namespace NativeInteractions {
bool ContactItemBounds(std::uintptr_t,NativeCameraMath::Vec3&,NativeCameraMath::Vec3&){return false;}
bool Enabled(){return Fixture::stowAttempt!=Fixture::StowAttempt::None;}
void Tick(std::uintptr_t player,const Hands::TrackingFrame*,bool gameplay){
    using namespace Fixture;
    const auto attempt=stowAttempt;
    stowAttempt=StowAttempt::None;
    if(!gameplay||player!=Player||!NativeWeapon::BeforeHandChange(player,Right,1))Fatal("VR stow transaction");
    if(attempt==StowAttempt::Successful)Put(Player+0x3FD,0u);
}
Stats Snapshot(){return {};}
InventoryWheel::View WheelView(){return {};}
bool PrepareFinisher(std::uintptr_t,std::uintptr_t){return false;}
}
NativeInteractions::GripPriority NativeInteractions::PickupGripPriority(std::uintptr_t,const NativeHands::VisualTargets&,const Hands::TrackingFrame&){return {};}
namespace NativeMelee {bool Install(std::uintptr_t,Log){Fixture::Fatal("melee Install");}void Begin(std::uintptr_t,const Hands::TrackingFrame*,bool,bool,std::uint32_t,PrepareTool,bool){}void End(){}}
namespace NativeScope {
bool Active(){return Fixture::scope;}bool PanelActive(){return Fixture::scope;}
bool OwnsWeapon(std::uintptr_t,std::uintptr_t){return false;}
bool AimTarget(std::uintptr_t,std::uintptr_t,Vec3&){return false;}
void Tick(std::uintptr_t actor,const Hands::TrackingFrame*,bool){
    ++Fixture::scopeTicks;
    if(Fixture::scopeExitRequest){Fixture::scopeExitRequest=false;Fixture::scope=false;
        Fixture::Put(Fixture::Player+0x13F7,std::uint8_t(0));
        NativeReload::RequestManual(actor,Fixture::Right);
    }
}
}
namespace NativeCamera {bool ActionViewActive(){return false;}bool CinematicActive(){return Fixture::cinematic;}long InputContext(){return VRIPC::kInputGame;}}
namespace NativeHands {
Stats Snapshot(){Stats stats;stats.player=Fixture::trackedHands.player;return stats;}
bool GetVisualTargets(VisualTargets& targets){targets=Fixture::trackedHands;return targets.player!=0;}
}
namespace NativeRig {
bool VisualSnapshot(VisualFrame& frame){frame=Fixture::heldRig;return frame.player!=0;}
}
namespace NativeReticleTrace {
SegmentResult TraceItem(std::uintptr_t,std::uintptr_t,NativeCameraMath::Vec3,NativeCameraMath::Vec3,Contact&,std::uintptr_t){
    return SegmentResult::Unavailable;
}
bool Configure(std::uintptr_t,float,float,NativeWeapon::Log){Fixture::Fatal("reticle Configure");}
void ObserveGameThread(){}
void Refresh(std::uintptr_t,const NativeWeapon::AimFrame&,bool){++Fixture::reticleRefreshes;}
bool Snapshot(NativeWeapon::AimFrame&){return false;}
}
namespace VRBridge {bool Requested(){return true;}bool Ready(){return true;}long RecenterAck(){return 0;}void SetNativeReloadEnabled(bool){Fixture::Fatal("bridge SetNativeReloadEnabled");}}

int main(){using namespace Fixture;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"private native-call image allocated");image=reinterpret_cast<std::uintptr_t>(allocation);
    const auto jump=[&](unsigned rva,std::uintptr_t function){auto* at=reinterpret_cast<unsigned char*>(image+rva);at[0]=0xE9;
        const auto offset=static_cast<std::int32_t>(function-image-rva-5);std::memcpy(at+1,&offset,4);};
    jump(0x299A0,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));jump(0x70740,reinterpret_cast<std::uintptr_t>(&Fixture::State));
    jump(0x130CE0,reinterpret_cast<std::uintptr_t>(&Fixture::Ready));jump(0x81290,reinterpret_cast<std::uintptr_t>(&Fixture::Ammo));
    jump(0x132460,reinterpret_cast<std::uintptr_t>(&Fixture::Reload));jump(0x76B80,reinterpret_cast<std::uintptr_t>(&Fixture::Capacity));
    FlushInstructionCache(GetCurrentProcess(),allocation,0x400000);
    originalStop=&Fixture::Stop;originalStart=&Fixture::Start;originalTarget=&Fixture::Target;originalPlayerUpdate=&Fixture::OriginalUpdate;
    settings={};installed=enabled=true;ReloadImplementation::image=image;ReloadImplementation::installed=true;
    Put(image+0x393E04,std::uintptr_t(0x60000));Put(0x60008,Player);Put(Player,image+0x323D80);Put(Player+0x1413,1u);
    Put(image+0x393DDC,std::uintptr_t(0x61000));Put(0x610A5,std::uintptr_t(0x70000));Put(0x70004,std::uintptr_t(0x80000));
    Put(image+0x323D80+0x2F8,image+0x70740);
    for(unsigned side=0;side<2;++side){const auto hand=Player+(side?0x3AC:0x344),item=side?Right:Left,descriptor=0x81000+side*0x100;
        Put(hand,image+0x319178);Put(hand+0x55,std::uint8_t(1));Put(hand+0x56,side?21u:17u);Put(hand+0x51,side?3u:2u);
        Put(item,image+0x318280);Put(item+0xC,descriptor);Put(descriptor+0x23,0x1007D2u);Put(item+0x50,1u);Put(item+0xA0,5u);
        Put(item+0xF8,std::uint8_t(0));Put(item+0xF9,std::uint8_t(0));Put(item+0xFF,std::uint8_t(1));
        Put(item+0x8B,0u);Put(item+0xFA,std::uint8_t(0));Put(item+0xAC,std::array<std::uint32_t,4>{});
    }
    for(const auto slot:{0x238u,0x1D8u,0x2C0u,0x2C4u,0x27Cu})Put(image+0x318280+slot,
        image+(slot==0x238?kTarget:slot==0x1D8?kItemRoot:slot==0x2C0?kStart:slot==0x2C4?kStop:0x76B80));
    for(const auto flag:{0x13F7,0x140E,0x414,0xB4E})Put(Player+flag,std::uint8_t(0));
    raw.present=raw.mounted=true;raw.head.orientationValid=raw.head.positionValid=true;
    for(auto& hand:raw.hands){hand.inputValid=true;hand.pose.orientationValid=hand.pose.positionValid=true;}
    shared.magic=HandsIPC::Magic;shared.version=HandsIPC::Version;shared.bytes=sizeof(shared);shared.gamePid=GetCurrentProcessId();shared.hostPid=47;mapping=&shared;
    Reset();Update();
    const auto queue=std::find(order.begin(),order.end(),'Q'),native=std::find(order.begin(),order.end(),'N');
    Check(reloadDispatches==1&&queue<native&&originalUpdates==1&&!fastRefills,
        "production PRE reload poll queues right0D before original update can instant-refill the empty magazine");
    Check(Get<int>(Right+0x83)==0&&Get<int>(Left+0x83)==7&&activeState==0xD,
        "empty right/full left stay unchanged until their actual asynchronous native action completes");
    Check(!fireState[1].running&&!fireState[1].armed&&!startCalls&&!Get<std::uint8_t>(Right+0xF8),
        "queued0D ownership stops the direct burst before F8 exists and held right trigger cannot restart it");
    Check(std::count(order.begin(),order.end(),'R')==2,
        "real PRE and POST reload passes both run around the same native player update");
    Update();Check(reloadDispatches==1&&!startCalls&&!fastRefills,"held trigger during native action cannot enqueue or start another right burst");
    activeState=0;Put(Right+0x83,7);Update();
    Check(!startCalls&&!fireState[1].running&&!fireState[1].armed,
        "native reload completion with held trigger remains disarmed even if F8 never appeared between polls");
    raw.hands[1].trigger=0;Update();Check(fireState[1].armed,"fresh physical neutral rearms after the completed native reload");
    Reset();Put(Left+0x83,0);Put(Right+0x83,7);raw.hands[1].trigger=0;
    static unsigned clicks[2]{};
    settings.playEmpty=[](unsigned hand){++clicks[hand];};
    const auto pollTrigger=[&]{Publish();DriveDirectFire(Player,false,false);};
    pollTrigger();raw.hands[0].trigger=1;pollTrigger();pollTrigger();
    Check(clicks[0]==1&&!clicks[1]&&!startCalls,"one empty click on the pressed hand with no native firing request");
    raw.hands[0].trigger=0;pollTrigger();raw.hands[0].trigger=1;
    Put(Left+0xF8,std::uint8_t(1));pollTrigger();
    Check(clicks[0]==1,"native reload ownership suppresses the empty click");
    Put(Left+0xF8,std::uint8_t(0));settings.playEmpty=nullptr;raw.hands[0].trigger=0;
    Reset();Put(Right+0x83,3);activeState=0xD;
    Check(Busy(Right)&&!Busy(Left),
        "positive-magazine queued right0D blocks only its actual gun before F8/F9 without borrowing the left hand's ownership");
    Update();
    Check(!fireState[1].running&&!fireState[1].armed&&!startCalls&&!reloadDispatches,
        "an already queued partial native reload revokes the held right press without another dispatch or trigger restart");
    Reset();Put(Right+0x83,3);activeState=0x1000000A;
    Check(Busy(Right)&&Busy(Left),"actual player dual reload1000000A blocks both equipped pistols despite positive magazines and absent F8");
    Update();
    Check(!fireState[1].running&&!fireState[1].armed&&!startCalls&&!reloadDispatches&&!fastRefills,
        "real PRE/POST update preserves the native dual reload and disarms a held right trigger rather than restarting it");
    activeState=0;Put(Right+0x83,7);Update();
    Check(!fireState[1].armed&&!startCalls,"native dual reload completion cannot manufacture a fresh right press from the held trigger");
    Reset();scope=true;scopeExitRequest=true;Put(Player+0x13F7,std::uint8_t(1));Update();
    const auto scopedQueue=std::find(order.begin(),order.end(),'Q'),scopedNative=std::find(order.begin(),order.end(),'N');
    Check(reloadDispatches==1&&scopedQueue>scopedNative&&activeState==0xD&&!fastRefills,
        "POST pass still dispatches the exact scope-exit request created after original update; PRE pass alone is insufficient");
    Reset();Put(Right+0x83,3);raw.hands[1].trigger=0;Update();
    Check(NativeReload::RequestManual(Player,Right),"fixture queues an actual exact-item request before cinematic ownership begins");
    cinematic=true;raw.hands[1].buttons=1;Update();
    Check(!reloadDispatches&&!activeState&&Get<int>(Right+0x83)==3&&
          !ReloadImplementation::requests[0].item&&!ReloadImplementation::requests[1].item,
        "actual PRE and POST gates reject cinematic mode1/stale OSDGame/fresh A and withdraw an existing non-optical request");
    cinematic=false;Update();
    Check(!reloadDispatches&&!activeState&&Get<std::uint32_t>(Player+0x138A)==0,
        "cinematic completion with A already held cannot dispatch a stale queued or physical reload");
    raw.hands[1].buttons=0;Update();raw.hands[1].buttons=1;Update();
    Check(reloadDispatches==1&&activeState==0xD,
        "fresh A neutral then press restores native reload only after cinematic ownership has ended");
    constexpr std::uintptr_t ladder=0x96000;
    Reset();probeStockRefill=true;ReloadImplementation::originalInstantReload=&InstantRefill;
    Put(Player+0x148E,ladder);Put(ladder,image+0x325320);Put(ladder+0x48A,Player);
    Put(ladder+0x478,std::uint8_t(1));Put(ladder+0x48E,std::uint8_t(0));Put(ladder+0x498,std::uint8_t(0));
    Update();
    Check(!fastRefills&&!reloadDispatches&&Get<int>(Right+0x83)==0&&!startCalls,
        "the owned climb blocks stock and tracked reload in a first-person update with an empty weapon");
    Put(Player+0x148E,0u);Put(Right+0x83,3);raw.hands[1].trigger=0;Update();
    raw.hands[1].buttons=1;Update();
    Check(reloadDispatches==1&&activeState==0xD,"a fresh button reload works after the native ladder releases ownership");
    Reset();Put(Player+0xE59,std::uint8_t(1));Update();
    Check(!fastRefills&&!reloadDispatches&&Get<int>(Right+0x83)==0,
        "native predying slow-motion blocks automatic refill without relying on the cinematic-camera flag");
    Put(Player+0xE59,std::uint8_t(0));probeStockRefill=false;
    Reset();Put(Right+0x83,7);releaseCollection=true;
    aimFrame.hand[1].active=true;aimFrame.hand[1].player=Player;aimFrame.hand[1].weapon=Right;
    Update();
    Check(originalUpdates==1&&std::count(order.begin(),order.end(),'R')==1&&!scopeTicks&&!reticleRefreshes,
        "collection released inside original mission-ending update prevents all post-update scope/reload/geometry entry");
    Check(!fireState[0].running&&!fireState[1].running&&!fireState[0].armed&&!fireState[1].armed&&
          !aimFrame.hand[1].active&&!inPlayerUpdate,
        "mission teardown forgets old burst/rays and releases hook guard without calling a destroyed weapon");
    Reset();Put(Right+0x83,7);replaceActor=true;Update();
    Check(originalUpdates==1&&std::count(order.begin(),order.end(),'R')==1&&!scopeTicks&&!reticleRefreshes&&!inPlayerUpdate,
        "actor replacement inside original update cannot run post-update adapters on the old readable player");
    Reset();Put(Right+0x83,7);Update();
    Check(scopeTicks==1&&reticleRefreshes==1&&std::count(order.begin(),order.end(),'R')==2,
        "a valid later scene restores the ordinary native post-update pipeline after teardown");
    Reset();
    Check(NativeWeapon::BeforeHandChange(Player,Left,0)&&!stops&&!fireState[0].armed,
          "returning an unfired pistol to the wheel clears input without starting a native firing tail");
    Check(NativeWeapon::BeforeHandChange(Player,Right,1)&&stops==1&&!fireState[1].running,
          "changing hands during a real VR burst still runs the original stop before detaching");
    Put(Left+0x8B,2u);
    Check(NativeWeapon::BeforeHandChange(Player,Left,0)&&stops==2,
          "a queued native burst also stops even when the VR trigger is idle");
    Put(Left+0x8B,0u);
    Put(Left+0xAC,std::array<std::uint32_t,4>{0,0,42,0});
    Check(NativeWeapon::BeforeHandChange(Player,Left,0)&&stops==2,
          "an existing end sound gets no duplicate stop from a later Grip release");
    finishNativeAim=&Fixture::FinishAim;
    Reset();Put(Right+0x83,7);Put(Player+0x395,0u);
    Put(Player+0x2CB,std::uint8_t(1));stowAttempt=StowAttempt::Successful;
    Update();
    const auto nativeStop=std::find(order.begin(),order.end(),'S');
    const auto aimStop=std::find(order.begin(),order.end(),'A');
    const auto nativeUpdate=std::find(order.begin(),order.end(),'N');
    Check(stops==1&&aimStops==1&&nativeStop<aimStop&&aimStop<nativeUpdate&&!Get<std::uint8_t>(Player+0x2CB),
          "stowing the last firearm stops the burst and native aim before the next stock update");
    Update();
    Check(aimStops==1,"the successful firearm release stops native aim once");

    Reset();Put(Right+0x83,7);Put(Player+0x395,0u);
    Put(Player+0x2CB,std::uint8_t(1));stowAttempt=StowAttempt::Failed;
    Update();
    Check(!aimStops&&Get<std::uint8_t>(Player+0x2CB)&&Get<std::uint32_t>(Player+0x3FD)==3,
          "a failed slip preserves native aim while the firearm remains held");
    Put(Player+0x3FD,0u);Update();
    Check(!aimStops&&Get<std::uint8_t>(Player+0x2CB),
          "a later unrelated inventory change cannot consume an earlier failed release");

    Reset();Put(Right+0x83,7);Put(Player+0x2CB,std::uint8_t(1));stowAttempt=StowAttempt::Successful;
    Update();
    Check(!aimStops&&Get<std::uint8_t>(Player+0x2CB)&&Get<std::uint32_t>(Player+0x395)==2,
          "stowing one firearm preserves native aim for the firearm in the other hand");
    Check(NativeWeapon::BeforeHandChange(Player,Left,0),"the remaining firearm can begin its own release");
    Put(Player+0x395,0u);Update();
    Check(aimStops==1&&!Get<std::uint8_t>(Player+0x2CB),"releasing the other firearm finishes native aim");

    Reset();Put(Right+0x83,7);Put(Left+0xA0,0u);
    Put(Player+0x2CB,std::uint8_t(1));stowAttempt=StowAttempt::Successful;
    Update();
    Check(aimStops==1&&!Get<std::uint8_t>(Player+0x2CB)&&Get<std::uint32_t>(Player+0x395)==2,
          "a held melee weapon does not keep firearm aim active after stowing the last gun");
    Put(Left+0xA0,5u);

    Reset();Put(Right+0x83,7);Put(Player+0x395,99u);
    Put(Player+0x2CB,std::uint8_t(1));stowAttempt=StowAttempt::Successful;
    Update();
    Check(!aimStops&&Get<std::uint8_t>(Player+0x2CB),"an unresolved hand reference cannot confirm firearm aim should stop");

    Reset();Put(Right+0x83,7);Put(Player+0x395,0u);Put(Player+0x3FD,0u);
    Put(Player+0x2CB,std::uint8_t(1));Update();
    Check(!aimStops&&Get<std::uint8_t>(Player+0x2CB),"empty hands without a VR release preserve script-owned native aim");

    Reset();Put(Right+0x83,7);Put(Player+0x395,0u);Put(Player+0x2CB,std::uint8_t(1));
    Check(NativeWeapon::BeforeHandChange(Player,Right,1),"a valid release records its native owner");
    Put(Player+0x3FD,0u);cinematic=true;Update();
    Check(!aimStops&&Get<std::uint8_t>(Player+0x2CB),"cinematic ownership preserves native aim after a release");
    finishNativeAim=nullptr;
    Reset();Put(Right+0x83,7);fireState[1].running=false;
    const Basis forward{{0,0,1},{0,1,0},{1,0,0}};
    Put(Right+0x54,6u);Put(Right+0x73,Vec3{11,22,33});Put(Player+0x74,Modifier);
    Put(Muzzle+8,MuzzleGeometry);Put(MuzzleGeometry+0x24,Vec3{10,0,0});
    Put(Grip+8,GripGeometry);Put(GripGeometry,CameraPose{forward,{}});
    Put(Modifier+0x65,1u);Put(Modifier+0x69,3u);Put(Modifier+0x6D,21u);
    Put(Modifier+0x71,CameraPose{forward,{}});
    originalRoot=&Fixture::Root;originalFire=&Fixture::Fire;
    trackedHands.player=heldRig.player=Player;trackedHands.tick=heldRig.tick=now;
    trackedHands.active[1]=true;
    // The visual contact has pushed the weapon to the wall. A shot must
    // still reach the original firearm with that same direction.
    trackedHands.contactMask=2;
    heldRig.arm[1].active=heldRig.arm[1].holding=true;
    heldRig.arm[1].wrist={forward,{0,145,0}};
    DriveDirectFire(Player,true,false);
    Check(startCalls==1&&fireState[1].running&&nativeTarget.x==10010.f,
          "visual wall contact permits the direct trigger to pass the tracked muzzle ray to native FireStart");
    FireHook(reinterpret_cast<void*>(Right),nullptr);
    Check(shotCalls==1&&Get<int>(Right+0x83)==6&&firedTarget.x==10010.f&&firedTarget.y==145.f&&firedTarget.z==0.f,
          "visual wall contact permits FireRound and the native round spends one cartridge");
    Check(nativeTarget.x==11&&nativeTarget.y==22&&nativeTarget.z==33,
          "native target is restored after the contact shot");
    raw.hands[1].trigger=0;Publish();
    FireHook(reinterpret_cast<void*>(Right),nullptr);
    Check(shotCalls==1&&Get<int>(Right+0x83)==6&&lastGate.reason==NativeWeapon::PointFailure::TriggerReleased,
          "an actual released trigger still cancels a queued native round");
    NativeWeapon::SetAimMarkersEnabled(true);
    aimFrame={};
    trackedHands.tick=heldRig.tick=now;
    const auto beforeIdleShots=shotCalls,beforeIdleStarts=startCalls;
    const auto beforeIdleTarget=nativeTarget;
    NativeWeapon::AimFrame markers;
    Update();
    Check(NativeWeapon::SnapshotReticles(markers)&&markers.hand[1].weapon==Right&&
          !markers.hand[0].active&&markers.hand[1].muzzle.x==10.f,
          "native update publishes an idle held firearm marker without aiming callbacks or trigger input");
    const auto beforeIdleMove=markers.hand[1].muzzle;
    now+=120;
    trackedHands.tick=heldRig.tick=now;
    heldRig.arm[1].wrist.position.z+=12.f;
    renderedRootPosition.z+=12.f;
    Update();
    Check(NativeWeapon::SnapshotReticles(markers)&&markers.hand[1].muzzle.z>beforeIdleMove.z&&
          shotCalls==beforeIdleShots&&startCalls==beforeIdleStarts&&
          nativeTarget.x==beforeIdleTarget.x&&nativeTarget.y==beforeIdleTarget.y&&nativeTarget.z==beforeIdleTarget.z,
          "idle marker survives the native target grace period and follows the tracked barrel without mutating firing state");
    Put(Player+0x3AC+0x51,0u);
    Update();
    Check(!NativeWeapon::SnapshotReticles(markers),"detaching a firearm removes its marker before another native target callback");
    VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual weapon update + reload integration x86: %u checks passed; no game/input.\n",checks);
}

// Actual production adapter, private fake native objects/call thunks. No
// headset, game process, input, named IPC or calls into the retail executable.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <array>
#include <cstring>
#include <cstdio>
#include <cstdlib>
namespace Fixture {
DWORD now=100;
DWORD Now(){return now;}
bool focused=true;
HWND Foreground(){return reinterpret_cast<HWND>(1);}
DWORD ForegroundPid(HWND,DWORD* pid){*pid=focused?GetCurrentProcessId():0;return 1;}
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T bytes,SIZE_T* got){
    const auto i=memory.find(reinterpret_cast<std::uintptr_t>(at));
    if(i==memory.end()||i->second.size()!=bytes){if(got)*got=0;return FALSE;}
    std::memcpy(out,i->second.data(),bytes);if(got)*got=bytes;return TRUE;
}
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
template<class T>T Get(std::uintptr_t at){T value{};SIZE_T got=0;if(!Read(nullptr,reinterpret_cast<void*>(at),&value,sizeof(value),&got))std::abort();return value;}
}
#define ReadProcessMemory Fixture::Read
#define GetTickCount Fixture::Now
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::ForegroundPid
#include "game/weapons/native_scope.cpp"
#undef GetTickCount
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
#undef ReadProcessMemory
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
constexpr std::uintptr_t Player=0x10000,Type=0x30000,Entity=0x40000,Component=0x50000;
std::uintptr_t Item=0x20000;
unsigned entries=0,exits=0,checks=0;
unsigned binocularResets=0,binocularStarts=0;
unsigned nativeFireMessages=0,nativeFireRounds=0;
unsigned manualReloadRequests=0;
std::uintptr_t reloadRequestPlayer=0,reloadRequestWeapon=0;
bool reloadRequestedAfterExit=false;
bool queuedEntry=false;
bool twoHand=false,emptyReserve=false;
float effectiveRows[9]={1,0,0,0,1,0,0,0,1};
unsigned opticalUpdates=0;
unsigned idleAimRefreshes=0,cachedAimReads=0;
unsigned renderedRootRefreshes=0;
bool idleAimReady=true,renderedRootReady=true,vrRequested=true,cinematic=false;
NativeCameraMath::Vec3 renderedOriginOffset{};
Hands::TrackingFrame visualTracking;
LONG recenter=0;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
bool SamePose(const NativeCameraMath::CameraPose& a,const NativeCameraMath::CameraPose& b) {
    using namespace NativeCameraMath;
    const Vec3 delta[4]={Subtract(a.position,b.position),Subtract(a.basis.forward,b.basis.forward),
        Subtract(a.basis.up,b.basis.up),Subtract(a.basis.right,b.basis.right)};
    for(const auto& v:delta)if(Dot(v,v)>1e-8f)return false;return true;
}
std::uintptr_t __thiscall Resolve(void* object,std::uint32_t ref){
    if(object!=reinterpret_cast<void*>(0x70000))std::abort();
    if(!Get<std::uint32_t>(0x70004))std::abort();
    return ref==1?Player:ref==2?Item:ref==3?Type:ref==4?Entity:ref==5?0x90000:0;
}
std::uintptr_t __thiscall Find(void* entity,const char* name){
    if(entity!=reinterpret_cast<void*>(Entity)||std::strcmp(name,"ZHM2ScopeCamera"))std::abort();
    return Component;
}
bool __thiscall Enter(void* item){
    if(item!=reinterpret_cast<void*>(Item))std::abort();++entries;
    if(queuedEntry)return false;
    Put(Player+0x13F7,static_cast<unsigned char>(1));Put(Component+0x122,1u);Put(Component+0x17D,static_cast<unsigned char>(1));
    return false; // Real native tail reports item+F7 CanFireNow, NOT entry ACK.
}
void __thiscall FireMessage(void* item){if(item!=reinterpret_cast<void*>(Item))std::abort();++nativeFireMessages;}
void __thiscall FireRound(void* item){if(item!=reinterpret_cast<void*>(Item))std::abort();++nativeFireRounds;}
void __thiscall Exit(void* sender,void* target,std::uint32_t message,void* argument){
    if(sender!=reinterpret_cast<void*>(Player)||target!=reinterpret_cast<void*>(Entity)||argument)std::abort();
    if(message==0x457){++binocularResets;return;}
    if(message==0x458){
        if(binocularResets!=binocularStarts+1)std::abort();
        ++binocularStarts;
        Put(Player+0x13F7,static_cast<unsigned char>(1));Put(Component+0x122,2u);Put(Component+0x17D,static_cast<unsigned char>(1));
        return;
    }
    if(message!=0x456)std::abort();
    ++exits;Put(Player+0x13F7,static_cast<unsigned char>(0));Put(Component+0x122,0u);Put(Component+0x17D,static_cast<unsigned char>(0));
}
std::uintptr_t Stack(){std::uintptr_t result;__asm__ __volatile__("movl %%esp,%0":"=r"(result));return result;}
void Tick(Hands::TrackingFrame* frame,bool gameplay=true){
    if(frame){frame->head.tick=frame->hands[1].pose.tick=now;visualTracking=*frame;}
    const auto stack=Stack();NativeScope::Tick(Player,frame,gameplay);
    Check(stack==Stack(),"native enter/exit thiscall adapters preserve caller stack");
}
void Active(bool value){Put(Player+0x13F7,static_cast<unsigned char>(value));Put(Component+0x122,value?1u:0u);Put(Component+0x17D,static_cast<unsigned char>(value));}
}
namespace NativeHands {
NativeCameraMath::Basis binocularTestHeadBasis;
bool GetVisualTargets(VisualTargets& out){out={};out.player=Fixture::Player;out.headPose.basis=binocularTestHeadBasis;out.active[1]=true;out.pose[1].basis.up={0,1,0};
    out.headPose.position={0,160,0};out.headPose.basis={{0,0,1},{0,1,0},{1,0,0}};return true;}
bool GetVisualTracking(Hands::TrackingFrame& out){out=Fixture::visualTracking;return true;}
}
namespace NativeWeapon {
bool SnapshotTargets(AimFrame& out){++Fixture::cachedAimReads;out={};return false;}
bool RefreshRenderedRoot(std::uintptr_t player,std::uintptr_t item,int side,NativeCameraMath::CameraPose& out){
    ++Fixture::renderedRootRefreshes;out={};
    if(!Fixture::renderedRootReady||player!=Fixture::Player||item!=Fixture::Item||side!=1)return false;
    const auto& pose=Fixture::visualTracking.hands[1].pose;const auto& shift=Fixture::renderedOriginOffset;
    out.position={100*(pose.position[0]+shift.x),100*(pose.position[1]+shift.y),-100*(pose.position[2]+shift.z)};return true;
}
bool RefreshAim(std::uintptr_t player,std::uintptr_t item,int side,AimTarget& out){
    ++Fixture::idleAimRefreshes;out={};
    if(!Fixture::idleAimReady||player!=Fixture::Player||item!=Fixture::Item||side!=1)return false;
    out.active=true;out.player=player;out.weapon=item;out.tick=Fixture::now;out.direction={0,0,1};
    const auto& pose=Fixture::visualTracking.hands[1].pose;const auto& shift=Fixture::renderedOriginOffset;
    out.muzzle={100*(pose.position[0]+shift.x),100*(pose.position[1]+shift.y),100-100*(pose.position[2]+shift.z)};return true;
}
}
namespace NativeTwoHand {
void TickOptical(std::uintptr_t,std::uintptr_t,const Hands::TrackingFrame*,bool){++Fixture::opticalUpdates;}
bool ControllerRotation(std::uintptr_t,std::uintptr_t,const Hands::TrackingFrame& tracking,float rows[9]) {
    std::memcpy(rows,Fixture::twoHand?Fixture::effectiveRows:tracking.hands[1].pose.rotation,9*sizeof(float));return true;
}
}
namespace NativeReload {
bool RequestPhysical(std::uintptr_t,std::uintptr_t,bool){return false;}
bool EmptyWithReserve(std::uintptr_t,std::uintptr_t){return Fixture::emptyReserve;}
bool RequestManual(std::uintptr_t player,std::uintptr_t item){
    ++Fixture::manualReloadRequests;Fixture::reloadRequestPlayer=player;Fixture::reloadRequestWeapon=item;
    Fixture::reloadRequestedAfterExit=!NativeScope::Active();return true;
}
}
namespace NativeCamera {bool CinematicActive(){return Fixture::cinematic;}}
namespace VRBridge {long RecenterAck(){return Fixture::recenter;}bool Requested(){return Fixture::vrRequested;}bool Ready(){return true;} Tracking HeadPose(){return {};}}
int main(){
    using namespace Fixture;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"private native-call image allocated independently of ASLR");image=reinterpret_cast<std::uintptr_t>(allocation);
    std::array<unsigned char,0x110> nativeItem{};Item=reinterpret_cast<std::uintptr_t>(nativeItem.data());
    const auto jump=[&](std::uintptr_t rva,std::uintptr_t function){auto* at=reinterpret_cast<unsigned char*>(image+rva);at[0]=0xE9;
        const auto delta=static_cast<std::int32_t>(function-(image+rva)-5);std::memcpy(at+1,&delta,4);FlushInstructionCache(GetCurrentProcess(),at,5);};
    jump(0x299A0,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));jump(0x3F530,reinterpret_cast<std::uintptr_t>(&Fixture::Find));
    jump(0x77E90,reinterpret_cast<std::uintptr_t>(&Fixture::Enter));jump(0x3FCA0,reinterpret_cast<std::uintptr_t>(&Fixture::Exit));
    originalFireMessage=&Fixture::FireMessage;
    // Exact two virtual calls from retail477CA3..477CB7, wrapped only in
    // callee-save ESI. This reproduces the actual cadence that bypasses v280.
    const unsigned char cadence[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0xCE,0xFF,0x90,0x84,2,0,0,
        0x8B,0x16,0x8B,0xCE,0xFF,0x92,0xC8,2,0,0,0x5E,0xC3};
    std::memcpy(reinterpret_cast<void*>(image+0x2000),cadence,sizeof(cadence));
    const auto message=reinterpret_cast<std::uintptr_t>(&FireMessageHook),round=reinterpret_cast<std::uintptr_t>(&Fixture::FireRound);
    std::memcpy(reinterpret_cast<void*>(image+0x318280+0x284),&message,sizeof(message));
    std::memcpy(reinterpret_cast<void*>(image+0x318280+0x2C8),&round,sizeof(round));
    const std::uintptr_t nativeTable=image+0x318280;std::memcpy(nativeItem.data(),&nativeTable,sizeof(nativeTable));
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(image+0x2000),sizeof(cadence));
    const auto fireCadence=reinterpret_cast<FireMessageFn>(image+0x2000);
    installed=true;settings={};
    Put(image+0x393E04,std::uintptr_t(0x60000));Put(std::uintptr_t(0x60008),Player);Put(Player,image+0x323D80);
    Put(image+0x393DDC,std::uintptr_t(0x61000));Put(std::uintptr_t(0x610A5),std::uintptr_t(0x70000));Put(0x70004,0x80000u);
    Put(Player+0x414,static_cast<unsigned char>(0));Put(Player+0x140E,static_cast<unsigned char>(0));Put(Player+0xBCA,4u);
    Put(Player+0x3AC,image+0x319178);Put(Player+0x402,21u);Put(Player+0x401,static_cast<unsigned char>(1));Put(Player+0x3FD,2u);
    Put(Item+0xC,std::uintptr_t(0x62000));Put(std::uintptr_t(0x62023),0x1007D2u);Put(Item+0x50,1u);Put(Item+0x4C,3u);
    Put(Item,image+0x318280);Put(image+0x318280+0x280,image+0x77E90);Put(Type,image+0x318800);
    Put(image+0x318280+0x26C,image+0x75B60);Put(Item+0xF7,static_cast<unsigned char>(1));
    Put(image+0x318800+0x230,image+0x75470);Put(Type+0xEB,static_cast<unsigned char>(1));
    Put(Item+0xF8,static_cast<unsigned char>(0));Put(Item+0xF9,static_cast<unsigned char>(0));
    Put(Component,image+0x320CE8);Put(Component+4,Entity);Put(Component+0x5C,std::uintptr_t(0x80000));Put(Component+0x14E,Player);Put(Component+0x6E,std::uint16_t(0x456));Active(false);
    Hands::TrackingFrame tracking;tracking.present=tracking.mounted=true;
    auto& head=tracking.head;head.position[1]=1.6f;head.orientationValid=head.positionValid=true;
    const float identity[]={1,0,0,0,1,0,0,0,1};std::memcpy(head.rotation,identity,sizeof(identity));
    tracking.hands[1].pose=head;tracking.hands[1].inputValid=true;
    auto& wrist=tracking.hands[1].pose;wrist.position[0]=.1f;wrist.position[1]=1.52f;wrist.position[2]=-.2f;
    const auto hipStack=Stack();fireCadence(reinterpret_cast<void*>(Item));
    Check(Stack()==hipStack&&nativeFireMessages==0&&nativeFireRounds==1&&NativeScope::Snapshot().nativeFireBlocked==1&&
          NativeScope::Snapshot().nativeEntryBlocked==0,
        "actual cadence v284 coolioFIRE is suppressed during hip fire while v2C8 still fires; v280 START guard alone never sees this path");
    Tick(&tracking);now=219;Tick(&tracking);Check(entries==0,"native entry is not called before proximity dwell");
    now=220;Tick(&tracking);Check(entries==1&&NativeScope::Snapshot().entered==1&&NativeScope::Snapshot().rejected==0,
        "actual adapter acknowledges native START state even when CanFireNow returns false");
    Check(idleAimRefreshes>=3&&!renderedRootRefreshes&&!cachedAimReads,
        "near-head optical entry refreshes actual idle barrel aim without substituting the rendered attachment for the controller");
    Active(true);now=240;Tick(&tracking);Check(NativeScope::Active()&&NativeScope::OwnsWeapon(Player,Item)&&!NativeScope::OwnsWeapon(Player,Item+1),
        "scope rendering/firing belongs only to the exact current equipped right weapon");
    fireCadence(reinterpret_cast<void*>(Item));
    Check(nativeFireMessages==1&&nativeFireRounds==2&&NativeScope::Snapshot().nativeFireBlocked==1,
        "the same retail cadence preserves native coolioFIRE and projectile creation inside the actual owned optic");
    NativeCameraMath::CameraPose native,posed;native.position={10,170,-20};NativeCameraMath::Vec3 target;
    Check(NativeScope::ApplyView(native,posed)&&posed.position.x==10&&posed.position.y==170&&posed.position.z==-20&&posed.basis.forward.z==1&&
        NativeScope::AimTarget(Player,Item,target)&&target.x==10&&target.y==170&&target.z==9980,
        "actual scope adapter preserves native optical origin and exposes its exact camera-centre target to projectile hook");
    Check(NativeScope::ApplyView(native,posed,Entity)&&NativeScope::ApplyView(native,posed,0x80000)&&
        !NativeScope::ApplyView(native,posed,0x90000)&&NativeScope::AimTarget(Player,Item,target),
        "only actual ScopeCamera/native SniperCamera can steer optical aim; auxiliary view cannot overwrite its target");
    Put(Item+0xF9,static_cast<unsigned char>(1));now=250;const auto beforeChamber=exits;Tick(&tracking);
    Check(NativeScope::Active()&&exits==beforeChamber&&NativeScope::ApplyView(native,posed),
        "shot chamber flag alone cannot close and flash an already owned optical view");
    Put(Item+0xF9,static_cast<unsigned char>(0));
    const float turned[]={0,0,-1,0,1,0,1,0,0};std::memcpy(wrist.rotation,turned,sizeof(turned));now=260;Tick(&tracking);
    Check(NativeScope::ApplyView(native,posed)&&posed.basis.forward.x==-1&&NativeScope::AimTarget(Player,Item,target)&&
        target.x==-9990&&target.y==170&&target.z==-20,
        "moving physical rifle after scope entry changes BOTH rendered mono orientation and actual native firing target");
    const NativeCameraMath::Vec3 muzzle{30,140,-10};const auto delta=NativeCameraMath::Subtract(target,muzzle);
    const auto length=std::sqrt(NativeCameraMath::Dot(delta,delta));const auto hit=NativeCameraMath::Add(muzzle,NativeCameraMath::Scale(delta,1/length*length));
    Check(NativeCameraMath::Dot(NativeCameraMath::Subtract(hit,target),NativeCameraMath::Subtract(hit,target))<1e-5f&&
        NativeCameraMath::Dot(NativeCameraMath::Subtract(target,posed.position),posed.basis.right)==0,
        "production AimTarget is precisely on optical centre and reachable by a shot from unchanged physical muzzle");
    std::memcpy(wrist.rotation,identity,sizeof(identity));now=270;Tick(&tracking);
    now=500;wrist.position[2]=-.8f;Tick(&tracking);now=680;Tick(&tracking);
    Check(exits==1&&!NativeScope::Active(),"lowering dispatches verified native OUT sender/target/message/null payload rather than writing camera fields");
    Active(true);wrist.position[2]=-.2f;Put(Item+0xF8,static_cast<unsigned char>(1));now=1000;Tick(&tracking);
    Check(exits==2&&!NativeScope::Active(),"real native reload flag exits scoped view");
    Put(Item+0xF8,static_cast<unsigned char>(0));now=1300;Tick(&tracking);now=1500;Tick(&tracking);
    Check(entries==1,"finishing reload with gun still raised does not immediately reopen scope");
    Active(true);now=1800;Tick(nullptr);Check(exits==3,"lost host/controller tracking exits actual native scope lifecycle");
    Active(false);gesture.Reset();Put(Type+0xEB,static_cast<unsigned char>(0));now=2000;Tick(&tracking);now=2200;Tick(&tracking);
    Check(entries==1&&!NativeScope::Snapshot().supported,"ordinary firearm cannot auto-enter merely because it shares scoped-weapon virtual methods");
    Put(Type+0xEB,static_cast<unsigned char>(1));Put(Component+0x14E,Player+1);gesture.Reset();now=2500;Tick(&tracking);now=2700;Tick(&tracking);
    Check(entries==1,"foreign ScopeCamera ownership cannot issue native entry");
    Put(Component+0x14E,Player);gesture.Reset();now=3000;Tick(&tracking,false);now=3200;Tick(&tracking,false);
    Check(entries==1,"non-game menu/focus context cannot auto-enter scope");
    gesture.Reset();focused=false;now=3500;Tick(&tracking);now=3700;Tick(&tracking);
    Check(entries==1,"fresh tracking from an unfocused game cannot request native scope entry");
    focused=true;Active(true);++recenter;
    Check(!NativeScope::ApplyView(native,posed)&&!NativeScope::AimTarget(Player,Item,target),
        "recenter cannot reuse an old scope world orientation or fire toward its stale optical target");
    const auto entriesBefore=entries,exitsBefore=exits;
    Put(Player+0x140E,static_cast<unsigned char>(1));
    Check(!NativeScope::Active(),"explicit keyhole flag rejects even a transient state1 shared scope camera");
    Put(Player+0x140E,static_cast<unsigned char>(0));Put(Component+0x122,3u);
    Check(!NativeScope::Active(),"native state3 is independently excluded before keyhole byte catches up");
    Put(Player+0x140E,static_cast<unsigned char>(1));now=4000;
    Check(!NativeScope::Active()&&!NativeScope::OwnsWeapon(Player,Item)&&!NativeScope::ApplyView(native,posed)&&!NativeScope::AimTarget(Player,Item,target),
        "shared IsScopeMode flag cannot classify, steer or fire a real keyhole as sniper optics");
    Tick(&tracking);now=4300;Tick(nullptr);
    Check(!NativeScope::Snapshot().active&&entries==entriesBefore&&exits==exitsBefore&&Get<std::uint32_t>(Component+0x122)==3,
        "keyhole tracking loss/lowering never dispatches sniper START or OUT and preserves native state3");
    Put(Player+0x140E,static_cast<unsigned char>(0));Put(Component+0x122,2u);now=4500;Tick(&tracking);
    Check(!NativeScope::Active()&&entries==entriesBefore&&exits==exitsBefore,"native binocular state2 is not a sniper lifecycle either");
    Put(Component+0x122,1u);Put(Component+0x17D,static_cast<unsigned char>(0));
    Check(!NativeScope::Active(),"state1 without native active17D cannot acquire scope classification");
    Active(false);gesture.Reset();queuedEntry=true;now=5000;Tick(&tracking);now=5120;
    const auto acknowledged=NativeScope::Snapshot().entered,rejections=NativeScope::Snapshot().rejected;
    Tick(&tracking);const auto pendingStarts=entries;
    Check(pendingEntry.player==Player&&NativeScope::Snapshot().entered==acknowledged&&NativeScope::Snapshot().rejected==rejections,
        "queued native START is pending, not falsely rejected before asynchronous state change");
    Put(Player+0x13F7,static_cast<unsigned char>(1));Put(Component+0x122,1u);Put(Component+0x17D,static_cast<unsigned char>(0));
    now=5400;Tick(&tracking);
    Check(entries==pendingStarts&&orientation.valid&&!NativeScope::Active(),
        "own native entry transition preserves rifle mapping without repeating START after250ms");
    Active(true);now=5500;Tick(&tracking);
    Check(!pendingEntry.player&&NativeScope::Snapshot().entered==acknowledged+1&&NativeScope::Snapshot().rejected==rejections&&NativeScope::Active(),
        "same controller's delayed active state acknowledges entry exactly once within500ms");
    Active(false);gesture.Reset();now=6000;Tick(&tracking);now=6120;Tick(&tracking);const auto timedStarts=entries;
    now=6620;Tick(&tracking);now=6800;Tick(&tracking);
    Check(entries==timedStarts&&!pendingEntry.player&&NativeScope::Snapshot().rejected==rejections+1,
        "unacknowledged native entry expires at500ms once and stays latched until rifle lowered");
    gesture.Reset();now=7000;Tick(&tracking);now=7120;Tick(&tracking);const auto beforeKeyholeExits=exits;
    Put(Player+0x140E,static_cast<unsigned char>(1));Put(Player+0x13F7,static_cast<unsigned char>(1));Put(Component+0x122,3u);now=7140;Tick(&tracking);
    Check(!pendingEntry.player&&!NativeScope::Active()&&exits==beforeKeyholeExits,
        "keyhole replacing a pending entry cancels its acknowledgement without any sniper OUT");
    Put(Player+0x140E,static_cast<unsigned char>(0));Active(false);gesture.Reset();queuedEntry=false;now=8000;Tick(&tracking);
    Active(true);now=8020;Tick(&tracking);const auto aExits=exits,aStarts=entries,aReloads=manualReloadRequests;
    tracking.hands[1].buttons=1;now=8040;Tick(&tracking);
    Check(exits==aExits+1&&!NativeScope::Active()&&reloadButton.closed,
        "fresh physical A exits real scope immediately even without reload F8/F9 flags or spare ammunition");
    Check(manualReloadRequests==aReloads+1&&reloadRequestPlayer==Player&&reloadRequestWeapon==Item&&reloadRequestedAfterExit,
        "actual scoped A exit queues reload on that exact native weapon after OUT instead of relying on a desktop R pulse");
    now=8060;Tick(&tracking);now=8080;Tick(&tracking);
    Check(exits==aExits+1&&manualReloadRequests==aReloads+1,
        "held A cannot repeat native OUT or enqueue another native reload request");
    tracking.hands[1].buttons=0;now=8100;Tick(&tracking);now=8400;Tick(&tracking);
    Check(entries==aStarts,"A reload cancellation remains closed with rifle raised through native exit transition");
    // A held while losing focus must be released after focus returns.
    reloadButton.closed=false;gesture.Reset();Active(true);focused=false;tracking.hands[1].buttons=1;now=8500;Tick(&tracking);Active(true);focused=true;now=8520;Tick(&tracking);
    const auto beforeHeldA=exits,beforeHeldReloads=manualReloadRequests;now=8540;Tick(&tracking);
    Check(exits==beforeHeldA&&manualReloadRequests==beforeHeldReloads,
        "focus restoration with A already held cannot create a fresh exit or native reload edge");
    tracking.hands[1].buttons=0;now=8560;Tick(&tracking);tracking.hands[1].buttons=1;now=8580;Tick(&tracking);
    Check(exits==beforeHeldA+1&&manualReloadRequests==beforeHeldReloads+1&&reloadRequestWeapon==Item,
        "fresh neutral then A rearms one scoped exit and reload on the same weapon after focus loss");
    Put(Player+0x3FD,0u);Put(Component+0x40,5u);Put(std::uintptr_t(0x90000),image+0x320530);
    Put(Player+0x13F7,static_cast<unsigned char>(1));Put(Component+0x122,2u);Put(Component+0x17D,static_cast<unsigned char>(1));
    now=9000;Tick(&tracking);
    Check(NativeScope::BinocularActive()&&NativeScope::PanelActive()&&!NativeScope::Active()&&NativeScope::PanelEntity()==Entity,
        "verified binocular state2 with its real camera is an opaque panel, never a sniper firearm");
    Check(!NativeScope::OwnsWeapon(Player,Item)&&!NativeScope::ApplyView(native,posed),"binocular classification cannot acquire weapon aim or rifle steering");
    const auto binoCounters=NativeScope::Snapshot();
    Check(NativeScope::ApplyBinocularView(native,posed,Entity)&&SamePose(posed,native),
        "binocular entry calibrates fresh HMD rotation against the exact native view without moving its origin");
    std::memcpy(head.rotation,turned,sizeof(turned));now=9020;Tick(&tracking);
    Check(NativeScope::ApplyBinocularView(native,posed,0x90000)&&std::fabs(posed.basis.forward.z-1.f)<1e-5f&&
          posed.position.x==native.position.x&&posed.position.y==native.position.y&&posed.position.z==native.position.z,
        "turning only the headset steers the verified native binocular camera with no positional displacement");
    Check(NativeScope::Snapshot().binocularViews==binoCounters.binocularViews+2&&NativeScope::Snapshot().binocularTurns==binoCounters.binocularTurns+1,
        "binocular diagnostics count actual camera applications and changed HMD directions separately");
    const auto headDriven=posed;const float irrelevantGunRoll[9]={0,1,0,-1,0,0,0,0,1};
    std::memcpy(wrist.rotation,irrelevantGunRoll,sizeof(irrelevantGunRoll));tracking.hands[1].inputValid=false;wrist.positionValid=false;
    now=9040;Tick(&tracking);
    Check(NativeScope::ApplyBinocularView(native,posed,Entity)&&SamePose(posed,headDriven),
        "binocular looking ignores rifle roll and does not require tracked controllers");
    Check(NativeScope::Snapshot().binocularTurns==binoCounters.binocularTurns+1,
        "gun roll alone cannot count as a binocular head turn");
    Check(!NativeScope::ApplyBinocularView(native,posed,Entity+4),"auxiliary camera cannot acquire binocular HMD steering");
    ++recenter;Check(!NativeScope::ApplyBinocularView(native,posed,Entity),"recenter immediately invalidates an old binocular tracking epoch");
    now=9060;Tick(&tracking);
    Check(NativeScope::ApplyBinocularView(native,posed,Entity)&&SamePose(posed,native),
        "first fresh post-recenter binocular sample establishes a new relative view");
    now=9161;Check(!NativeScope::ApplyBinocularView(native,posed,Entity),"old HMD tracking cannot continue steering binoculars");
    head.orientationValid=false;Tick(&tracking);Check(!NativeScope::ApplyBinocularView(native,posed,Entity),"explicit HMD tracking loss revokes binocular looking");
    head.orientationValid=true;std::memcpy(head.rotation,identity,sizeof(identity));std::memcpy(wrist.rotation,identity,sizeof(identity));
    tracking.hands[1].inputValid=true;wrist.positionValid=true;now=9180;Tick(&tracking);
    Check(NativeScope::ApplyBinocularView(native,posed,Entity)&&SamePose(posed,native),
        "restored HMD tracking restarts binocular calibration without reusing a lost pose");
    Put(std::uintptr_t(0x90000),image+0x320534);Check(!NativeScope::BinocularActive(),"wrong binocular camera class rejects generic shared scope flag");
    Put(std::uintptr_t(0x90000),image+0x320530);Put(Component+0x40,6u);Check(!NativeScope::BinocularActive(),"changed binocular reference invalidates cached camera identity");
    Put(Component+0x40,5u);Put(Player+0x140E,static_cast<unsigned char>(1));Check(!NativeScope::PanelActive(),"keyhole state cannot be misclassified as binocular optics");
    Put(Player+0x140E,static_cast<unsigned char>(0));const auto binoExits=exits;
    Check(!NativeScope::ExitPanel(Entity+4)&&exits==binoExits,"stale optical command cannot close a different native panel");
    const auto beforeExitStack=Stack();Check(NativeScope::ExitPanel(Entity)&&Stack()==beforeExitStack&&exits==binoExits+1&&!NativeScope::PanelActive(),
        "binocular Back dispatches exact native6E lifecycle and preserves the thiscall stack");
    Put(Player+0x3FD,2u);Active(false);gesture.Reset();reloadButton={};
    const float rawTurned45[9]={.70710678f,0,-.70710678f,0,1,0,.70710678f,0,.70710678f};
    std::memcpy(wrist.rotation,rawTurned45,sizeof(rawTurned45));tracking.hands[1].buttons=0;twoHand=true;
    const auto supportedEntries=entries;now=9500;Tick(&tracking);now=9620;Tick(&tracking);
    Check(entries==supportedEntries+1&&NativeScope::Active()&&NativeScope::Snapshot().angleDegrees<.01f,
        "actual scope adapter enters on the constrained barrel direction despite a45degree raw right-controller angle");
    const float rolled[9]={0,1,0,-1,0,0,0,0,1};std::memcpy(effectiveRows,rolled,sizeof(rolled));std::memcpy(wrist.rotation,rolled,sizeof(rolled));
    now=9640;Tick(&tracking);
    Check(NativeScope::ApplyView(native,posed)&&std::fabs(posed.basis.up.y-1.f)<1e-5f&&std::fabs(posed.basis.forward.z-1.f)<1e-5f&&opticalUpdates>0,
        "sideways supported rifle stays optically level and continues polling bimanual support after entry");
    const auto emptyExits=exits,emptyReloads=manualReloadRequests;emptyReserve=true;tracking.hands[1].trigger=1;now=10000;Tick(&tracking);
    Check(exits==emptyExits+1&&!NativeScope::Active()&&manualReloadRequests==emptyReloads+1&&reloadRequestWeapon==Item&&reloadRequestedAfterExit,
        "empty scoped firearm exits and queues the exact native weapon with reserve before reload resumes");
    emptyReserve=false;tracking.hands[1].trigger=0;twoHand=false;
    originalEnter=&Fixture::Enter;
    const auto beforeHip=entries;const auto beforeGuardStack=Stack();
    Check(EnterHook(reinterpret_cast<void*>(Item),nullptr)&&Stack()==beforeGuardStack&&entries==beforeHip&&!NativeScope::Active(),
        "ordinary owned VR fire-state v280 retains true CanFireNow without sending optical START");
    Put(Item+0xF7,static_cast<unsigned char>(0));
    Check(!EnterHook(reinterpret_cast<void*>(Item),nullptr)&&entries==beforeHip&&NativeScope::Snapshot().nativeEntryBlocked==2,
        "suppressed desktop optical entry preserves false CanFireNow and counts both guarded native calls");
    Put(Item+0xF7,static_cast<unsigned char>(1));vrRequested=false;
    Check(!EnterHook(reinterpret_cast<void*>(Item),nullptr)&&entries==beforeHip+1,
        "disabling VR preserves the genuine native optical capability adapter");
    vrRequested=true;Active(false);Put(Item+0x50,4u);
    Check(!EnterHook(reinterpret_cast<void*>(Item),nullptr)&&entries==beforeHip+2,
        "foreign equipped-item ownership preserves original entry rather than suppressing another actor");
    const auto foreignMessages=nativeFireMessages;fireCadence(reinterpret_cast<void*>(Item));
    Check(nativeFireMessages==foreignMessages+1,"native scope FIRE from a foreign owner is not filtered as this player's hip fire");
    Put(Item+0x50,1u);vrRequested=false;fireCadence(reinterpret_cast<void*>(Item));vrRequested=true;
    Check(nativeFireMessages==foreignMessages+2,"VR-off preserves original native scope FIRE even with the same equipped firearm");
    Put(Item+0x50,1u);Active(false);gesture.Reset();reloadButton={};pendingEntry={};orientation={};headOrientation={};
    mappedPlayer=mappedWeapon=0;idleAimReady=false;now=11000;Tick(&tracking);now=11120;Tick(&tracking);
    Check(entries==beforeHip+2,"missing fresh native muzzle data cannot manufacture an idle scope mapping");
    idleAimReady=true;now=11200;Tick(&tracking);now=11320;Tick(&tracking);
    Check(entries==beforeHip+3&&NativeScope::Active()&&NativeScope::Snapshot().nativeEntryBlocked==2,
        "explicit near-head VR gesture bypasses the desktop-entry guard through the original native adapter exactly once");
    Active(false);gesture.Reset();pendingEntry={};reloadButton={};cinematic=true;now=12000;Tick(&tracking);now=12120;Tick(&tracking);
    Check(entries==beforeHip+3&&!NativeScope::Active(),"native cutscene marker blocks proximity auto-entry even if native player mode still looks like gameplay");
    cinematic=false;Active(false);gesture.Reset();pendingEntry={};reloadButton={};orientation={};headOrientation={};mappedPlayer=mappedWeapon=0;
    std::memcpy(wrist.rotation,identity,sizeof(identity));wrist.position[2]=-.45f;renderedOriginOffset={0,0,.25f};
    const auto beforeGeometry=entries;now=13000;Tick(&tracking);now=13120;Tick(&tracking);
    Check(entries==beforeGeometry&&!NativeScope::Active()&&NativeScope::Snapshot().distanceMetres>.45f,
        "model origin near the face cannot open the scope while the physical trigger controller stays45cm away");
    wrist.position[2]=-.2f;renderedOriginOffset={0,0,-.65f};now=13400;Tick(&tracking);now=13520;Tick(&tracking);
    Check(entries==beforeGeometry+1&&NativeScope::Active()&&NativeScope::Snapshot().distanceMetres<.25f,
        "raising the trigger controller to the HMD enters even when the model midpoint and muzzle remain far forward");
    wrist.position[2]=-.9f;now=13780;Tick(&tracking);now=13960;Tick(&tracking);
    Check(!NativeScope::Active(),"lowering the physical trigger controller exits without requiring a live rig inside the optical view");
    gesture.Reset();pendingEntry={};now=14000;Tick(&tracking);now=14120;Tick(&tracking);
    Check(entries==beforeGeometry+1&&!NativeScope::Active(),"holding the rifle away cannot enter via an old near-face rendered origin");
    wrist.position[2]=-.2f;renderedOriginOffset={.25f,0,0};renderedRootReady=false;orientation={};headOrientation={};mappedPlayer=mappedWeapon=0;
    gesture.Reset();now=14500;Tick(&tracking);now=14620;Tick(&tracking);
    Check(entries==beforeGeometry+2&&NativeScope::Active()&&!renderedRootRefreshes,
        "physical trigger-controller proximity is independent of model-origin offset or a separately available rendered root");
    Active(false);gesture.Reset();pendingEntry={};
    Put(Player+0x3FD,0u);Put(Player+0x344,image+0x319178);Put(Player+0x344+0x56,17u);
    Put(Player+0x344+0x55,std::uint8_t(1));Put(Player+0x344+0x51,2u);
    const auto leftHipMessages=nativeFireMessages;const auto leftHipBlocked=NativeScope::Snapshot().nativeFireBlocked;
    fireCadence(reinterpret_cast<void*>(Item));
    Check(nativeFireMessages==leftHipMessages&&NativeScope::Snapshot().nativeFireBlocked==leftHipBlocked+1,
        "transferring a scoped firearm into the left hand cannot bypass the hip-fire event guard through a right-only optic capability check");
    Put(Player+0x344+0x51,0u);Put(Player+0x3FD,2u);
    Put(Player+0x117E,std::uint16_t(0x457));Put(Player+0x1180,std::uint16_t(0x458));
    Put(Type+4,std::uintptr_t(0x63700));
    const char binocularName[48]="Item_Binoculars_01";Put(0x63700,binocularName);
    Put(Type+0xEB,static_cast<unsigned char>(0));
    wrist.position[2]=-.62f;
    now=15200;Tick(&tracking);now=15400;Tick(&tracking);
    Check(binocularStarts==0&&!NativeScope::PanelActive(),"held binocular stays closed away from the face");
    wrist.position[2]=-.20f;
    using namespace NativeCameraMath;
    constexpr float pitchY=-.5f,pitchZ=.8660254f;
    NativeHands::binocularTestHeadBasis={{0,pitchY,pitchZ},{0,pitchZ,-pitchY},{1,0,0}};
    now=15500;tracking.head.tick=wrist.tick=now;visualTracking=tracking;Tick(&tracking);
    now=15640;tracking.head.tick=wrist.tick=now;visualTracking=tracking;
    const float rendered[4]={0,0,0,1};
    const CameraPose renderedView{NativeHands::binocularTestHeadBasis,{12,160,20}};
    NativeScope::RememberGameplayView(Player,renderedView,rendered,recenter,now);
    Tick(&tracking);
    Check(binocularResets==1&&binocularStarts==1&&NativeScope::BinocularActive()&&!NativeScope::Active(),
        "raising an owned binocular sends the exact native player messages and enters camera state two");
    now=15660;Tick(&tracking);
    Check(NativeScope::ApplyBinocularView(native,posed,Entity)&&std::abs(posed.basis.forward.y-pitchY)<1e-5f&&posed.position.y==160,
        "VR binocular entry uses the last world headset direction even when the native optic points elsewhere");
    const float yaw=10.f*3.14159265358979323846f/180.f;
    const float turn[9]={std::cos(yaw),0,-std::sin(yaw),0,1,0,std::sin(yaw),0,std::cos(yaw)};
    std::memcpy(head.rotation,turn,sizeof(turn));now=15680;Tick(&tracking);
    Check(NativeScope::ApplyBinocularView(native,posed,Entity)&&
          std::abs(Dot(posed.basis.forward,NativeHands::binocularTestHeadBasis.forward)-std::cos(yaw))<1e-5f,
        "the same ten degree HMD turn yields ten degrees of binocular yaw");
    std::memcpy(head.rotation,identity,sizeof(identity));
    Put(Player+0x3FD,0u);wrist.position[2]=-.66f;
    now=15900;Tick(&tracking);now=16100;Tick(&tracking);
    Check(!NativeScope::PanelActive()&&binocularStarts==1,
        "lowering the originating controller exits even if the optic has hidden its native hand slot");
    Put(0x70004,0u);Check(!::Resolve(2u),"scope adapter never enters native Resolve after scene reference collection is released");
    Put(0x70004,0x80000u);Check(::Resolve(2u)==Item,"scope reference resolution resumes for a live collection");
    VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual native scope adapter x86: %u checks passed; no game/input.\n",checks);
}

// Replays the native call chain from real dump4132, against the production
// FireHook. No game, host, input, IPC producer or executable is modified.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "game/weapons/native_weapon.cpp"
#include "native-weapon-death-fixture.hpp"
namespace Fixture {
unsigned checks=0,fireCalls=0,startCalls=0;
bool action=true,requested=true;
std::uintptr_t player=0,npc=0,item=0,database=0,fragment=0;
template<class T>void Put(std::uintptr_t at,const T& value){std::memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));}
template<class T>T Get(std::uintptr_t at){T value{};std::memcpy(&value,reinterpret_cast<void*>(at),sizeof(value));return value;}
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
[[noreturn]] void Unexpected(const char* text){std::fprintf(stderr,"FAIL: unexpected %s\n",text);std::exit(2);}
void Jump(std::uintptr_t at,std::uintptr_t target){Put(at,std::uint8_t(0xE9));Put(at+1,static_cast<std::int32_t>(target-at-5));}
std::uintptr_t __thiscall Resolve(void* owner,std::uint32_t reference){
    if(reinterpret_cast<std::uintptr_t>(owner)!=database)Unexpected("resolve database");
    return reference==1?player:reference==2?npc:0;
}
std::uintptr_t __thiscall AlternateOwner(void*){return npc;}
void __thiscall Start(void*){++startCalls;}
std::uintptr_t Stack(){std::uintptr_t value;__asm__ __volatile__("movl %%esp,%0":"=r"(value));return value;}
extern "C" __attribute__((naked)) void __fastcall RunShot(void*,void*){
    __asm__ __volatile__("pushl %%esi\n pushl %%edi\n movl %%ecx,%%esi\n leal 0x93(%%esi),%%edi\n call *%0\n popl %%edi\n popl %%esi\n ret\n"::"m"(fragment));
}
LONG WINAPI Fault(EXCEPTION_POINTERS* error){
    std::fprintf(stderr,"Private death-fire regression fault EIP=%08lx imageRVA=%08lx ECX=%08lx checks=%u\n",
        error->ContextRecord->Eip,error->ContextRecord->Eip-static_cast<DWORD>(image),error->ContextRecord->Ecx,checks);
    ExitProcess(99);
}
void Reset(std::uint32_t reference=0){
    std::memset(reinterpret_cast<void*>(item),0,0x110);Put(item,image+kWeaponVtable);Put(item+0x50,reference);
    Put(item+0x83,7);Put(item+0x8B,1);Put(item+0x9C,0u);Put(item+0xF7,std::uint8_t(1));Put(item+0xFF,std::uint8_t(1));
    fireState[0]={player,0,false,false};fireState[1]={player,item,true,true};directArmed[1]=directRunning[1]=true;
    aimFrame.hand[1]={};aimFrame.hand[1].player=player;aimFrame.hand[1].weapon=item;aimFrame.hand[1].active=true;
    action=requested=true;fireCalls=startCalls=0;
}
void Shot(){const auto before=Stack();RunShot(reinterpret_cast<void*>(item),nullptr);Check(before==Stack(),"native updater/FireHook preserve the x86 caller stack");}
}
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){Fixture::Unexpected("create hook");}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){Fixture::Unexpected("enable hook");}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){Fixture::Unexpected("disable hook");}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){Fixture::Unexpected("remove hook");}
namespace NativeCamera {bool ActionViewActive(){return Fixture::action;}bool CinematicActive(){return false;}long InputContext(){return VRIPC::kInputGame;}}
namespace VRBridge {bool Requested(){return Fixture::requested;}bool Ready(){return Fixture::requested;}long RecenterAck(){return 0;}void SetNativeReloadEnabled(bool){}}
namespace NativeHands {Stats Snapshot(){return {};}bool GetVisualTargets(VisualTargets&){return false;}}
namespace NativeRig {bool VisualSnapshot(VisualFrame&){return false;}}
namespace NativeScope {bool Active(){return false;}bool PanelActive(){return false;}bool OwnsWeapon(std::uintptr_t,std::uintptr_t){return false;}
bool AimTarget(std::uintptr_t,std::uintptr_t,NativeCameraMath::Vec3&){return false;}void Tick(std::uintptr_t,const Hands::TrackingFrame*,bool){}}
namespace NativeInteractions {bool ContactItemBounds(std::uintptr_t,NativeCameraMath::Vec3&,NativeCameraMath::Vec3&){return false;}bool Enabled(){return false;}void Tick(std::uintptr_t,const Hands::TrackingFrame*,bool){}Stats Snapshot(){return {};}InventoryWheel::View WheelView(){return {};}bool PrepareFinisher(std::uintptr_t,std::uintptr_t){return false;}}
NativeInteractions::GripPriority NativeInteractions::PickupGripPriority(std::uintptr_t,const NativeHands::VisualTargets&,const Hands::TrackingFrame&){return {};}
namespace NativeMelee {bool Install(std::uintptr_t,Log){return false;}void Begin(std::uintptr_t,const Hands::TrackingFrame*,bool,bool,std::uint32_t,PrepareTool,bool){}void End(){}}
namespace NativeReload {bool Initialize(std::uintptr_t,Log){return false;}bool HandBusy(std::uintptr_t,std::uintptr_t,unsigned){return false;}
bool PhysicalEnabled(){return false;}
void TickPhysical(std::uintptr_t,const Hands::TrackingFrame*,const PhysicalPose&,bool,bool,StopHand,RenderedRoot){}
void CancelPhysical(){}
bool CanChangeHands(std::uintptr_t,std::uintptr_t){return true;}bool RequestManual(std::uintptr_t,std::uintptr_t){return false;}
void Tick(std::uintptr_t,const Hands::TrackingFrame*,bool,StopHand){}}
namespace NativeReticleTrace {
bool Configure(std::uintptr_t,float,float,NativeWeapon::Log){return false;}
void ObserveGameThread(){}
void Refresh(std::uintptr_t,const NativeWeapon::AimFrame&,bool){}
}
int main(){using namespace Fixture;
    AddVectoredExceptionHandler(1,&Fault);
    auto* arena=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(arena!=nullptr,"private retail-layout image allocated");image=reinterpret_cast<std::uintptr_t>(arena);
    player=image+0x3A0000;npc=image+0x3A2000;item=image+0x3A4000;database=image+0x3A6000;
    Put(image+kEngine,image+0x3A7000);Put(image+0x3A7000+0xA5,database);Put(database+4,1u);
    Put(image+kGameData,image+0x3A8000);Put(image+0x3A8000+8,player);Put(player,image+kPlayerVtable);Put(player+0x1413,3u);
    std::memcpy(reinterpret_cast<void*>(image+kFire),DeathWeaponFixture::FirePrefix,sizeof(DeathWeaponFixture::FirePrefix));
    std::memcpy(reinterpret_cast<void*>(image+kOwnerGetter),DeathWeaponFixture::OwnerGetter,sizeof(DeathWeaponFixture::OwnerGetter));
    Put(image+kOwnerGetter+10,image+kEngine);
    std::memcpy(reinterpret_cast<void*>(image+0x40170),DeathWeaponFixture::TypeQuery,sizeof(DeathWeaponFixture::TypeQuery));
    Jump(image+kResolve,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));
    // Native prefix continuation: record reaching the safe owner query, then
    // perform the original477240 epilogue without unrelated projectile code.
    const unsigned char finish[]={0xFF,0x05,0,0,0,0,0x5F,0x5E,0x5D,0x5B,0x81,0xC4,0x10,0x01,0,0,0xC3};
    std::memcpy(reinterpret_cast<void*>(image+0x77260),finish,sizeof(finish));Put(image+0x77262,reinterpret_cast<std::uintptr_t>(&fireCalls));
    fragment=image+0x77CAD;std::memcpy(reinterpret_cast<void*>(fragment),DeathWeaponFixture::ShotDebit,sizeof(DeathWeaponFixture::ShotDebit));
    Put(fragment+sizeof(DeathWeaponFixture::ShotDebit),std::uint8_t(0xC3));
    Put(image+kWeaponVtable+0x204,image+kOwnerGetter);Put(image+kWeaponVtable+0x2C8,reinterpret_cast<std::uintptr_t>(&FireHook));
    originalFire=reinterpret_cast<FireFn>(image+kFire);originalStart=&Fixture::Start;settings={};installed=enabled=true;
    FlushInstructionCache(GetCurrentProcess(),arena,0x400000);
    Reset();Shot();
    Check(!fireCalls,"real death/action native call never reaches null-owner440170 from dump4132");
    Check(Get<int>(item+0x83)==7&&Get<int>(item+0x8B)==0,"cancelled shot preserves native ammo while original burst update drains its queued count");
    Check(!fireState[1].running&&!fireState[1].armed&&!directRunning[1]&&!directArmed[1],"detached death item revokes both software and published firing ownership");
    Check(!aimFrame.hand[1].active&&!aimFrame.hand[1].weapon,"detached item's retained muzzle/reticle target is invalidated");
    Reset();Put(item+0x8B,2);Shot();Shot();
    Check(!fireCalls&&Get<int>(item+0x83)==7&&Get<int>(item+0x8B)==0,"a multi-round native burst drains safely after death without firing or spending ammunition");
    Reset(42);Shot();Check(!fireCalls&&Get<int>(item+0x83)==7,"expired nonzero owner reference is cancelled before the native null query");
    Reset(1);Shot();Check(fireCalls==1&&Get<int>(item+0x83)==6,"valid native scripted/action shot retains its original owner check and ammo debit");
    Check(fireState[1].running&&fireState[1].armed,"valid owned action does not withdraw the VR driver");
    Reset(2);requested=false;action=false;Shot();Check(fireCalls==1&&Get<int>(item+0x83)==6,"valid NPC/native shot passes unchanged outside VR");
    Reset();requested=false;action=false;Shot();Check(!fireCalls&&Get<int>(item+0x83)==7,"F9/off cannot reintroduce a detached native firing crash");
    Reset();StartHook(reinterpret_cast<void*>(item),nullptr);Check(!startCalls&&!fireState[1].running,"detached item cannot restart a queued burst through action passthrough");
    Reset(1);StartHook(reinterpret_cast<void*>(item),nullptr);Check(startCalls==1,"valid action fire start retains native behavior");
    Reset();driving=true;StartHook(reinterpret_cast<void*>(item),nullptr);driving=false;Check(!startCalls,"direct-driver bypass also rejects an item detached during a native callback");
    Reset();Put(image+kWeaponVtable+0x204,reinterpret_cast<std::uintptr_t>(&AlternateOwner));Shot();
    Check(fireCalls==1&&Get<int>(item+0x83)==6,"an unverified custom owner getter is not treated as the stock packed+50 layout");
    const auto stats=NativeWeapon::Snapshot();Check(stats.ownerlessShotsBlocked==5&&stats.ownerlessStartsBlocked==2,"production stats expose the exact rejected detached fire/start events");
    VirtualFree(arena,0,MEM_RELEASE);
    std::printf("Actual native death/action weapon adapter x86: %u checks passed; dump4132 call path replayed; no game/input.\n",checks);
}

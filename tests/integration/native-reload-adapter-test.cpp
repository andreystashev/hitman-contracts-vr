// Production adapter, real x86 ABI thunks and asynchronous native reload states.
// No game, input, named IPC or retail engine calls.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <limits>
namespace Fixture {
constexpr std::uintptr_t Player=0x10000,Left=0x20000,Right=0x30000,Replacement=0x40000;
DWORD now=100;bool focused=true,writesAllowed=true;
bool reloadInhibited=false;
DWORD Now(){return now;}
HWND Foreground(){return reinterpret_cast<HWND>(1);}
DWORD ForegroundPid(HWND,DWORD* pid){*pid=focused?GetCurrentProcessId():0;return 1;}
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
unsigned writes=0;
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T bytes,SIZE_T* got){const auto i=memory.find(reinterpret_cast<std::uintptr_t>(at));
    if(i==memory.end()||i->second.size()!=bytes){if(got)*got=0;return FALSE;}std::memcpy(out,i->second.data(),bytes);if(got)*got=bytes;return TRUE;}
BOOL WINAPI Write(HANDLE,LPVOID at,LPCVOID value,SIZE_T bytes,SIZE_T* got){
    if(reinterpret_cast<std::uintptr_t>(at)==0x96000&&bytes==48){
        const auto* start=static_cast<const unsigned char*>(value);
        memory[0x96000]={start,start+bytes};if(got)*got=bytes;return TRUE;
    }
    if(reinterpret_cast<std::uintptr_t>(at)==Right+0xF7&&bytes==1){
        if(!writesAllowed){if(got)*got=0;return FALSE;}
        std::uint8_t ready=0;std::memcpy(&ready,value,1);Put(Right+0xF7,ready);if(got)*got=1;return TRUE;
    }
    // Native R only writes the request word.
    if(reinterpret_cast<std::uintptr_t>(at)!=Player+0x138A||bytes!=sizeof(std::uint32_t))std::abort();
    if(!writesAllowed){if(got)*got=0;return FALSE;}
    std::uint32_t mask=0;std::memcpy(&mask,value,sizeof(mask));Put(Player+0x138A,mask);++writes;if(got)*got=bytes;return TRUE;
}
template<class T>T Get(std::uintptr_t at){T value{};SIZE_T got=0;if(!Read(nullptr,reinterpret_cast<void*>(at),&value,sizeof(value),&got))std::abort();return value;}
}
#define ReadProcessMemory Fixture::Read
#define WriteProcessMemory Fixture::Write
#define GetTickCount Fixture::Now
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::ForegroundPid
#include "game/character/native_rig.hpp"
namespace NativeRig {bool VisualSnapshot(VisualFrame&){return false;}}
#include "game/weapons/native_reload.cpp"
namespace NativeReticleTrace {
SegmentResult TraceItem(std::uintptr_t,std::uintptr_t,NativeCameraMath::Vec3,NativeCameraMath::Vec3,Contact&,std::uintptr_t){
    return SegmentResult::Unavailable;
}
}
#undef ReadProcessMemory
#undef WriteProcessMemory
#undef GetTickCount
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
#include "native-reload-factory-fixture.hpp"
namespace Fixture {
unsigned checks=0,calls[2]{},stops[2]{},itemCalls[3]{};
unsigned baseFactoryCalls=0,originalFactoryCalls=0,lastFactoryKind=0;
std::uintptr_t lastFactoryResult=0;
bool replayFactory=false;
int spare=14;bool ready=true,refuse=false,hasReserveSlot=true,renderRootReady=true;
struct Active {unsigned state=0,side=0;std::uintptr_t item=0;} active;
unsigned extraState=0;
unsigned stateQueries=0;
unsigned nativeFallbacks=0;
CameraPose drawnPart;
std::vector<unsigned> order;
Hands::TrackingFrame raw;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
unsigned Index(std::uintptr_t item){if(item==Left)return 0;if(item==Right)return 1;if(item==Replacement)return 2;std::abort();}
std::uintptr_t __thiscall Resolve(void* db,std::uint32_t ref){if(db!=reinterpret_cast<void*>(0x70000))std::abort();return ref==1?Player:ref==2?Left:ref==3?Right:ref==4?Replacement:0;}
std::uintptr_t Held(unsigned side){return Resolve(reinterpret_cast<void*>(0x70000),Get<std::uint32_t>(Player+(side?0x3AC:0x344)+0x51));}
unsigned Side(std::uintptr_t item){if(Held(1)==item)return 1;if(Held(0)==item)return 0;std::abort();}
bool __thiscall Ready(void* actor,bool hands){if(actor!=reinterpret_cast<void*>(Player)||!hands)std::abort();return ready;}
bool __thiscall HasState(void* actor,unsigned state){if(actor!=reinterpret_cast<void*>(Player))std::abort();++stateQueries;return state==active.state||state==extraState;}
int __thiscall Capacity(void* item){Index(reinterpret_cast<std::uintptr_t>(item));return 7;}
int __thiscall Ammo(void* actor,void* item){if(actor!=reinterpret_cast<void*>(Player))std::abort();Index(reinterpret_cast<std::uintptr_t>(item));return spare;}
void Stop(std::uintptr_t actor,std::uintptr_t item,unsigned side){if(actor!=Player||side>1||Side(item)!=side)std::abort();++stops[side];order.push_back(10+side);}
std::uintptr_t __thiscall BaseFactory(void* actor,unsigned kind){
    if(actor!=reinterpret_cast<void*>(Player)||(kind!=0xC&&kind!=0xD))std::abort();
    ++baseFactoryCalls;lastFactoryKind=kind;return 0x90000;
}
std::uintptr_t __thiscall OriginalFactory(void*,unsigned kind){++originalFactoryCalls;lastFactoryKind=kind;return 0xA0000;}
void __thiscall Reload(void* actor,void* weapon){
    if(actor!=reinterpret_cast<void*>(Player))std::abort();const auto item=reinterpret_cast<std::uintptr_t>(weapon);const unsigned side=Side(item);
    if(order.empty()||order.back()!=10+side)std::abort();
    Check(!active.state,"no second native reload may dispatch while a previous asynchronous hand state exists");
    ++calls[side];++itemCalls[Index(item)];order.push_back(20+side);
    if(refuse)return;
    if(replayFactory)lastFactoryResult=FactoryHook(actor,nullptr,side?0xD:0xC);
    // 484020 -> v384 creates0D/right or0C/left.485CA0 binds HAND*, not item;
    // 486163 resolves that hand's CURRENT item on its deferred update.
    // F8 is deliberately still zero before that deferred animation update.
    active={side?0xDu:0xCu,side,item};
    Put(Player+0x138A,Get<std::uint32_t>(Player+0x138A)&~(side?1u:2u));
}
void Finish(){
    Check(active.state&&Held(active.side)==active.item,"native asynchronous completion still owns its original item in the original hand");
    const int magazine=Get<int>(active.item+0x83),added=std::min(spare,std::max(0,7-magazine));
    Put(active.item+0x83,magazine+added);spare-=added;
    Put(active.item+0xF8,std::uint8_t(0));Put(active.item+0xF9,std::uint8_t(0));active={};
}
std::uintptr_t Stack(){std::uintptr_t value;__asm__ __volatile__("movl %%esp,%0":"=r"(value));return value;}
void Tick(bool gameplay=true,bool refresh=true){
    now+=300;if(refresh)raw.head.tick=raw.hands[0].pose.tick=raw.hands[1].pose.tick=now;
    const int l=Get<int>(Left+0x83),r=Get<int>(Right+0x83),replacement=Get<int>(Replacement+0x83),reserve=spare;
    const auto before=Stack();NativeReload::Tick(Player,&raw,gameplay,&Stop);
    Check(before==Stack(),"actual readiness/state/capacity/ammo/reload thiscall thunks preserve the caller stack");
    Check(l==Get<int>(Left+0x83)&&r==Get<int>(Right+0x83)&&replacement==Get<int>(Replacement+0x83)&&reserve==spare,
        "dispatch never refills ammunition synchronously or edits native reserve or magazines");
}
void Refs(std::uint32_t left,std::uint32_t right){Put(Player+0x344+0x51,left);Put(Player+0x3AC+0x51,right);}
void Reset(){
    active={};extraState=0;ready=true;refuse=false;focused=true;writesAllowed=true;spare=14;
    raw={};raw.present=raw.mounted=true;raw.head.orientationValid=raw.head.positionValid=true;
    for(auto& hand:raw.hands){hand.inputValid=true;hand.pose.orientationValid=hand.pose.positionValid=true;}
    Refs(2,3);Put(Player+0x138A,0u);Put(Player+0x1413,1u);
    for(const auto offset:{0x13F7,0x140E,0x414,0xB4E})Put(Player+offset,std::uint8_t(0));
    for(const auto item:{Left,Right,Replacement}){Put(item+0x83,item==Right?3:2);Put(item+0x50,1u);Put(item+0xF8,std::uint8_t(0));Put(item+0xF9,std::uint8_t(0));}
    Tick(false);Tick(); // Context loss clears intent; physical neutral arms A.
    calls[0]=calls[1]=stops[0]=stops[1]=0;for(auto& count:itemCalls)count=0;order.clear();writes=0;
}
void PressA(){raw.hands[1].buttons=1;Tick();}
void PressX(){raw.hands[0].buttons=0x100;Tick();}
void __thiscall SetCount(void* item,int count){Put(reinterpret_cast<std::uintptr_t>(item)+0x83,count);}
void __thiscall SetReserve(void*,void*,int reserve){if(hasReserveSlot)spare=reserve;}
bool ReturnRounds(std::uintptr_t player,std::uintptr_t item,int rounds){
    if(player!=Player||item!=Right||hasReserveSlot||rounds!=30)std::abort();
    hasReserveSlot=true;spare=rounds;
    return true;
}
void __thiscall NativeFallback(void*,void*){++nativeFallbacks;}
bool ReloadInhibited(std::uintptr_t actor){return actor==Player&&reloadInhibited;}
void __thiscall SubmitParts(void*){drawnPart=Get<CameraPose>(0x96000);}
bool RenderedRoot(std::uintptr_t player,std::uintptr_t item,int side,CameraPose& root){
    if(!renderRootReady||player!=Player||item!=Right||side<0||side>1||Held(unsigned(side))!=item)return false;
    root={{{0,0,1},{0,1,0},{1,0,0}},{0,114,12}};
    return true;
}
void PhysicalFrame(const NativeReload::PhysicalPose& pose,unsigned ms=16,bool gameplay=true){
    now+=ms;
    raw.tick=raw.head.tick=raw.hands[0].pose.tick=raw.hands[1].pose.tick=now;
    const auto stack=Stack();
    NativeReload::TickPhysical(Player,&raw,pose,gameplay,false,&Stop,&RenderedRoot);
    Check(stack==Stack(),"physical transaction preserves native caller stack");
}
}
int main(){using namespace Fixture;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);Check(allocation!=nullptr,"private native ABI image allocation");
    image=reinterpret_cast<std::uintptr_t>(allocation);installed=true;
    const auto jump=[&](std::uintptr_t rva,std::uintptr_t fn){auto* at=reinterpret_cast<unsigned char*>(image+rva);at[0]=0xE9;const auto delta=static_cast<std::int32_t>(fn-image-rva-5);std::memcpy(at+1,&delta,4);FlushInstructionCache(GetCurrentProcess(),at,5);};
    jump(0x80390,reinterpret_cast<std::uintptr_t>(&BaseFactory));originalFactory=&OriginalFactory;factoryInstalled=true;
    jump(0x299A0,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));jump(0x130CE0,reinterpret_cast<std::uintptr_t>(&Fixture::Ready));
    jump(0x81290,reinterpret_cast<std::uintptr_t>(&Fixture::Ammo));jump(0x132460,reinterpret_cast<std::uintptr_t>(&Fixture::Reload));
    jump(0x70740,reinterpret_cast<std::uintptr_t>(&Fixture::HasState));jump(0x76B80,reinterpret_cast<std::uintptr_t>(&Fixture::Capacity));
    Put(image+0x393E04,std::uintptr_t(0x60000));Put(0x60008,Player);Put(Player,image+0x323D80);
    Put(image+0x323D80+0x2F8,image+0x70740);Put(image+0x393DDC,std::uintptr_t(0x61000));Put(0x610A5,std::uintptr_t(0x70000));Put(0x70004,0x80000u);
    for(unsigned side=0;side<2;++side){const auto hand=Player+(side?0x3AC:0x344);Put(hand,image+0x319178);Put(hand+0x56,side?21u:17u);Put(hand+0x55,std::uint8_t(1));}
    for(const auto item:{Left,Right,Replacement}){const auto descriptor=0x80000+Index(item)*0x100,table=image+0x318000+Index(item)*0x400;
        Put(item+0xC,descriptor);Put(descriptor+0x23,0x1007D2u);Put(item,table);Put(table+0x27C,image+0x76B80);Put(item+0xA0,0x40000500u+Index(item));}
    Put(Player+0x1395,0u);Reset();
    Put(Player+0x138A,3u);Tick();
    Check(calls[1]==1&&!calls[0]&&active.state==0xD&&Get<std::uint32_t>(Player+0x138A)==2,"stock both-hand request dispatches right first and retains left intent during the asynchronous native state");
    Check(!Get<std::uint8_t>(Right+0xF8)&&!NativeReload::CanChangeHands(Player,Right)&&!NativeReload::CanChangeHands(Player,Left),"native queued0D blocks transfer before the first reload flag or animation update");
    Check(NativeReload::HandBusy(Player,Right,1)&&!NativeReload::HandBusy(Player,Left,0),
          "queued right reload owns firing before F8 appears without blocking the independent left pistol");
    Tick();Tick();Check(calls[1]==1&&!calls[0],"long-running native action cannot be retried or overlapped after the250ms throttle");
    Put(Right+0xF8,std::uint8_t(1));Tick();Finish();Tick();
    Check(calls[0]==1&&calls[1]==1&&active.state==0xC&&Get<std::uint32_t>(Player+0x138A)==0,"left request starts after actual right completion rather than disappearing during the right animation");
    Check(NativeReload::HandBusy(Player,Left,0)&&!NativeReload::HandBusy(Player,Right,1),
          "deferred left reload owns only the left pistol firing path");
    Finish();Check(Get<int>(Left+0x83)==7&&Get<int>(Right+0x83)==7&&spare==5&&order==std::vector<unsigned>({11,21,10,20}),"each original magazine receives only native reserve on its asynchronous completion");
    Reset();raw.hands[1].buttons=1;Tick(false);Tick();
    Check(!calls[0]&&!calls[1],"held A on context resume cannot initiate reload before physical neutral");
    raw.hands[1].buttons=0;Tick();PressA();Check(calls[1]==1&&writes==1&&active.state==0xD,"fresh A reloads only the right weapon");
    Finish();Tick();Check(!calls[0]&&calls[1]==1&&writes==1,"holding A cannot reload the left weapon");
    PressX();Check(calls[0]==1&&active.state==0xC,"X reloads the left weapon even while A stays held");Finish();Tick();
    Check(calls[0]==1&&calls[1]==1&&writes==2,"holding both buttons after completion spends no more reserve");
    Reset();ready=false;PressA();Refs(3,4);ready=true;Tick();
    Check(calls[0]==1&&!calls[1]&&active.item==Right&&!itemCalls[2],"queued A follows the same weapon into left hand; replacement in old right slot cannot inherit it");Finish();
    Reset();Put(Right+0x83,7);refuse=true;PressX();
    Check(calls[0]==1&&!active.state&&Get<std::uint32_t>(Player+0x138A)==0,"refused manual reload withdraws only its introduced slot bit while retaining exact-item intent");
    Refs(4,2);refuse=false;Tick();
    Check(calls[1]==1&&active.item==Left&&!itemCalls[2]&&Get<std::uint32_t>(Player+0x138A)==0,"refused X then transfer cannot leave a stale native bit reloading the replacement in the old hand");Finish();
    Reset();Put(Player+0x138A,1u);refuse=true;Tick();
    Check(calls[1]==1&&!active.state&&Get<std::uint32_t>(Player+0x138A)==1&&!writes,"genuine pre-existing native R intent stays untouched when processor refuses it");
    Reset();ready=false;Refs(0,3);Put(Right+0x83,0);Tick();Refs(3,0);ready=true;Tick();
    Check(calls[0]==1&&!calls[1]&&active.item==Right&&!raw.hands[0].trigger&&!raw.hands[1].trigger,"empty transferred firearm automatically reloads new left hand with both triggers neutral");Finish();
    Reset();Refs(0,3);Put(Right+0x83,7);Tick();Refs(3,0);Tick();Check(!calls[0]&&!calls[1],"transferring full magazine cannot create automatic reload");
    Reset();ready=false;PressA();Put(Right+0x83,7);ready=true;Tick();
    Check(!calls[0]&&!calls[1],"queued A discards the exact weapon already filled by engine");
    Reset();Put(Right+0x83,0);raw.hands[1].trigger=1;Tick();
    Check(calls[1]==1&&!calls[0]&&!writes,"empty directly fired right gun requests automatic reload without manufacturing R bits");Finish();
    Reset();Put(Right+0x83,0);spare=0;raw.hands[1].trigger=1;Tick();
    Check(!calls[0]&&!calls[1]&&!stops[0]&&!stops[1],"no real reserve cannot stop either running gun or manufacture ammo");
    spare=4;Tick();Check(calls[1]==1&&active.item==Right,"new native reserve allows formerly empty gun to reload");Finish();
    Reset();Put(Right+0x83,0);
    Check(NativeReload::EmptyWithReserve(Player,Right)&&!NativeReload::EmptyWithReserve(Player,Left)&&!NativeReload::EmptyWithReserve(Player,0x99900),"scope exit query requires truly empty owned idle firearm and native reserve");
    raw.hands[1].trigger=std::numeric_limits<float>::quiet_NaN();Tick();Check(!calls[1],"invalid trigger cannot initiate auto reload");
    raw.hands[1].trigger=1;raw.hands[1].inputValid=false;Tick();Check(!calls[1],"invalid hand input blocks auto reload");raw.hands[1].inputValid=true;
    raw.hands[1].pose.orientationValid=false;Tick();Check(!calls[1],"missing hand tracking blocks auto reload");raw.hands[1].pose.orientationValid=true;
    raw.head.tick=now-101;Tick(true,false);Check(!calls[1],"stale headset input blocks auto reload");
    raw.mounted=false;Tick();Check(!calls[1],"unmounted headset blocks auto reload");raw.mounted=true;
    focused=false;Tick();Check(!calls[1],"unfocused game blocks auto reload");focused=true;
    Tick(false);Check(!calls[1],"non-game context blocks auto reload");
    for(const auto flag:{0x13F7,0x140E,0x414,0xB4E}){Put(Player+flag,std::uint8_t(1));Tick();Check(!calls[1],"optic/keyhole/dialog/blocked state owns reload context");Put(Player+flag,std::uint8_t(0));}
    for(const auto flag:{0xF8,0xF9}){Put(Right+flag,std::uint8_t(1));Tick();Check(!calls[1]&&!NativeReload::CanChangeHands(Player,Right)&&!NativeReload::EmptyWithReserve(Player,Right),"native reload/chamber flags block reload and transfer");Put(Right+flag,std::uint8_t(0));}
    for(unsigned state=0xC;state<=0xF;++state){extraState=state;Tick();Check(!calls[1]&&!NativeReload::CanChangeHands(Player,Right),"all native hand reload/chamber states block transfer even while F8/F9 clear");}extraState=0;
    extraState=0x1000000A;Tick();
    Check(!calls[0]&&!calls[1]&&!NativeReload::CanChangeHands(Player,Right)&&!NativeReload::CanChangeHands(Player,Left)&&
        NativeReload::HandBusy(Player,Right,1)&&NativeReload::HandBusy(Player,Left,0),
        "actual player dual reload1000000A blocks both firing paths, item transfers and duplicate dispatch before F8/F9");
    extraState=0;
    ready=false;Tick();Check(!calls[1],"native readiness stays authoritative for eligible empty gun");ready=true;
    Put(Right+0x50,0u);Tick();Check(!calls[1],"foreign item cannot consume player automatic reload");Put(Right+0x50,1u);
    Put(Player+0x344+0x51,3u);Tick();Check(calls[1]==1&&!calls[0],"shared long-gun reference dispatches once through primary right hand");Finish();
    // NativeScope exits asynchronously: its exact-item request arrives before
    // the native optic flag clears, while the ordinary gameplay gate is false.
    Reset();NativeReload::RequestManual(Player,Right);Put(Player+0x13F7,std::uint8_t(1));Tick(false);Tick(false);
    Check(!calls[0]&&!calls[1]&&!writes&&Get<std::uint32_t>(Player+0x138A)==0,
        "external optic reload intent waits through native optic exit without keyboard R or premature dispatch");
    Put(Player+0x13F7,std::uint8_t(0));Tick();
    Check(calls[1]==1&&!calls[0]&&active.item==Right&&writes==1,
        "native optic exit dispatches only the exact requested firearm through its existing manual-intent processor");Finish();Tick();
    Check(calls[1]==1&&!calls[0],"completed external optic reload cannot repeat on subsequent gameplay frames");
    Reset();NativeReload::RequestManual(Player,Right);Tick(false);Tick();
    Check(!calls[0]&&!calls[1]&&!writes,"ordinary menu context cancels external reload intent rather than preserving it as an optic exit");
    Reset();NativeReload::RequestManual(Player,Right);Put(Player+0x13F7,std::uint8_t(1));focused=false;Tick(false);
    focused=true;Put(Player+0x13F7,std::uint8_t(0));Tick();
    Check(!calls[0]&&!calls[1]&&!writes,"focus loss cancels even an external optic request before native exit");
    Reset();NativeReload::RequestManual(Player,Replacement);Tick();
    Check(!calls[0]&&!calls[1]&&!writes,"external reload request cannot attach to an inventory replacement absent from either tracked hand");
    Reset();writesAllowed=false;PressA();Check(!calls[0]&&!calls[1]&&!stops[0]&&!stops[1],"failed native-intent write cannot start or stop either weapon");
    Reset();
    ContractsVRSettings::Detail::physicalReload=false;
    originalProcessor=originalInstantReload=&NativeFallback;
    const auto stockCalls=nativeFallbacks;
    {
        NativeReload::StockReloadScope scope(Player,NativeReload::StockPolicy::ButtonOnly,&ReloadInhibited);
        Check(NativeReload::ButtonOnly()&&!NativeReload::PhysicalEnabled(),"turning physical reload off selects native button reload immediately");
        Put(Right+0x83,0);raw.hands[1].trigger=1;Tick();
        Refs(3,2);Tick();Refs(2,3);Tick();
        Check(!calls[0]&&!calls[1]&&!NativeReload::EmptyWithReserve(Player,Right),
              "button-only mode cannot reload for a held trigger, transfer, or empty optic");
        ProcessorHook(reinterpret_cast<void*>(Player),nullptr,nullptr);
        InstantReloadHook(reinterpret_cast<void*>(Player),nullptr,reinterpret_cast<void*>(Right));
        Check(nativeFallbacks==stockCalls,"native fallback cannot bypass button-only policy inside the tracked player's update");
        {
            DispatchLease lease(Player,Right,1);
            ProcessorHook(reinterpret_cast<void*>(Player),nullptr,reinterpret_cast<void*>(Right));
        }
        Check(nativeFallbacks==stockCalls+1,"the native processor accepts a synchronous exact-hand button reload");
        PressA();Check(calls[1]==1&&!calls[0]&&active.item==Right,"A refills only the right weapon in button-only mode");Finish();
        PressX();Check(calls[0]==1&&calls[1]==1&&active.item==Left,"X refills only the left weapon in button-only mode");Finish();
        raw.hands[0].buttons=raw.hands[1].buttons=0;Tick();
        ready=false;Put(Right+0x83,1);PressA();
        reloadInhibited=true;ready=true;
        Put(Player+0x138A,0x11u);
        ProcessorHook(reinterpret_cast<void*>(Player),nullptr,nullptr);
        InstantReloadHook(reinterpret_cast<void*>(Player),nullptr,reinterpret_cast<void*>(Right));
        Tick();
        Check(nativeFallbacks==stockCalls+1&&calls[1]==1&&Get<std::uint32_t>(Player+0x138A)==0x10,
              "a native action starting mid-update inhibits both reload paths and clears only pending reload bits");
        reloadInhibited=false;Tick();
        Check(calls[1]==1,"the queued request and held button do not replay on the first frame after interruption");
        raw.hands[1].buttons=0;Tick();PressA();
        Check(calls[1]==2&&active.item==Right,"reload resumes normally on a new right-button press");Finish();
    }
    NativeReload::SetStockInhibition(&ReloadInhibited);
    reloadInhibited=true;
    ProcessorHook(reinterpret_cast<void*>(Player),nullptr,nullptr);
    InstantReloadHook(reinterpret_cast<void*>(Player),nullptr,reinterpret_cast<void*>(Right));
    Check(nativeFallbacks==stockCalls+1,"native message or action callbacks outside player update still honor the live inhibition");
    reloadInhibited=false;
    NativeReload::SetStockInhibition(nullptr);
    InstantReloadHook(reinterpret_cast<void*>(Player),nullptr,reinterpret_cast<void*>(Right));
    Check(nativeFallbacks==stockCalls+2,"native behavior resumes when the tracked player update lease ends");
    nativeFallbacks=stockCalls;
    ContractsVRSettings::Detail::physicalReload=true;
    // Original480390 chooses the body reload action, hand pointer and authored
    // clip caches itself. This is separate from the callback ABI fixture above.
    std::array<unsigned char,0x400> nativeActor{};
    for(const unsigned offset:{0x281u,0x285u,0x289u,0x28Du,0x2B1u,0x2B5u}){
        const std::uint32_t clip=0xB0000+offset;std::memcpy(nativeActor.data()+offset,&clip,sizeof(clip));
    }
    const auto actorAddress=reinterpret_cast<std::uintptr_t>(nativeActor.data());
    const auto field=[](const auto& bytes,unsigned offset){std::uint32_t value=0;std::memcpy(&value,bytes.data()+offset,sizeof(value));return value;};
    for(const unsigned kind:{0xCu,0xDu}){
        const auto action=NativeReloadFactoryFixture::Make(actorAddress,kind);
        Check(field(action,0)==0x719728&&field(action,4)==kind&&field(action,8)==actorAddress&&
            field(action,0xC)==actorAddress+(kind==0xC?0x344:0x3AC),
            "original480390 factory binds exact native0C/0D state, owner and corresponding ZIKHAND");
        Check(field(action,0x10)==0xB0000+(kind==0xC?0x281:0x285)&&field(action,0x14)==0xB0289&&
            field(action,0x18)==0xB02B1&&field(action,0x1C)==0xB028D&&field(action,0x20)==0xB02B5,
            "original factory supplies real actor reload clip caches instead of the player instant-refill constructor's zero clip");
    }
    Reset();replayFactory=true;Put(Player+0x285,0xB0000u);Put(0xB0000,0xB1000u);Put(Right+0x83,0);raw.hands[1].trigger=1.f;
    const auto beforeFactory=NativeReload::Status();Tick();
    Check(baseFactoryCalls==1&&!originalFactoryCalls&&lastFactoryKind==0xD&&lastFactoryResult==0x90000&&
        NativeReload::Status().animatedFactory[1]==beforeFactory.animatedFactory[1]+1,
        "actual Tick leases the body factory only around its native right reload processor");
    Check(!dispatch.player&&!dispatch.item&&FactoryHook(reinterpret_cast<void*>(Player),nullptr,0xD)==0xA0000&&baseFactoryCalls==1,
        "factory lease ends before later native updates or desktop reload calls");
    {
        DispatchLease lease(Player,Right,1);
        Check(FactoryHook(reinterpret_cast<void*>(Player),nullptr,0x1000000A)==0x90000&&lastFactoryKind==0xD,
            "leased FPS dual instant request uses native right body reload while the exact left item stays queued");
        Check(FactoryHook(reinterpret_cast<void*>(Player+4),nullptr,0xD)==0xA0000&&
              FactoryHook(reinterpret_cast<void*>(Player),nullptr,0xE)==0xA0000&&
              FactoryHook(reinterpret_cast<void*>(Player),nullptr,0xC)==0xA0000,
            "foreign actors, chamber actions and the unleased hand retain the original player factory");
        const auto rejected=NativeReload::Status().factoryRejected;Put(Player+0x285,0u);
        Check(FactoryHook(reinterpret_cast<void*>(Player),nullptr,0xD)==0xA0000&&
            NativeReload::Status().factoryRejected==rejected+1,"missing authored clip cache preserves original handling and is diagnosed without fabricated timing or ammo");
    }
    Check(!dispatch.player&&!dispatch.item,"nested scoped factory calls cannot leak native reload ownership");
    Reset();
    replayFactory=false;
    jump(0x76BD0,reinterpret_cast<std::uintptr_t>(&SetCount));
    jump(0x81330,reinterpret_cast<std::uintptr_t>(&SetReserve));
    Put(Get<std::uintptr_t>(Right)+0x278,image+0x76BD0);
    Put(Right+8,0x91000u);Put(Right+0x4C,4u);
    Put(Right+0x3C,1u);Put(Right+0x40,0x96000u);Put(0x96050,0x91000u);
    Put(0x96060,0u);Put(0x96068,1u);Put(0x96054,0x96100u);Put(0x96104,0x96200u);Put(0x96108,0x96000u);
    char modelPart[16]="Slide";Put(0x96200,modelPart);
    const CameraPose authoredPart{{{0,0,1},{0,1,0},{1,0,0}},{0,5,4}};
    Put(0x96000,authoredPart);
    Put(Replacement+4,0x92000u);
    char prototypeName[64]="Gun_Hardballer_Silenced_01";Put(0x92000,prototypeName);
    Put(Replacement+8,0x93000u);Put(0x93024,Vec3{0,2,8});
    Put(Left+8,0x94000u);Put(0x94024,Vec3{0,0,0});
    Put(Right+0x54,2u);Put(Right+0xA0,4u);
    Put(Right+0xFF,std::uint8_t(1));Put(Right+0xF7,std::uint8_t(1));
    Put(0x70000+0xAD8,0x95000u);
    originalProcessor=originalInstantReload=&NativeFallback;
    originalSubmitParts=&SubmitParts;
    physicalEnabled=true;
    NativeReload::PhysicalPose physicalPose;
    const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
    physicalPose.head={basis,{0,170,0}};
    for(unsigned side=0;side<2;++side){
        physicalPose.valid[side]=true;physicalPose.hand[side].basis=basis;
    }
    Refs(0,3);
    Put(Right+0x83,30);Put(Right+0xF7,std::uint8_t(0));spare=0;hasReserveSlot=false;
    PR::Ammo range;
    Check(ReadPhysicalAmmo(Player,Right,range)&&range.loaded==30&&range.capacity==7&&!range.chamber,
        "stock training pickup exposes all authored rounds even when its native capacity is smaller");
    auto chambered=range;chambered.chamber=true;
    Check(CommitPhysical(Player,Right,range,chambered)&&Get<int>(Right+0x83)==30&&Get<std::uint8_t>(Right+0xF7)&&!hasReserveSlot,
        "racking a loaded training weapon leaves its round count and missing reserve entry alone");
    Put(Right+0xF7,std::uint8_t(0));
    auto ejected=range;ejected.loaded=0;ejected.reserve=30;
    Check(!CommitPhysical(Player,Right,range,ejected)&&Get<int>(Right+0x83)==30&&!Get<std::uint8_t>(Right+0xF7),
        "a failed native reserve credit rolls back the exact magazine and chamber state");
    returnRoundsToNewReserve=&ReturnRounds;
    Check(CommitPhysical(Player,Right,range,ejected)&&Get<int>(Right+0x83)==0&&spare==30&&hasReserveSlot,
        "training eject creates the matching reserve entry and returns exactly the existing rounds");
    returnRoundsToNewReserve=nullptr;
    Put(Right+0x83,3);Put(Right+0xF7,std::uint8_t(1));spare=14;
    PhysicalFrame(physicalPose);
    raw.hands[0].buttons=0x100;PhysicalFrame(physicalPose);
    Check(Get<int>(Right+0x83)==3,"X cannot eject a magazine from the right-hand firearm");
    raw.hands[0].buttons=0;PhysicalFrame(physicalPose);
    renderRootReady=false;raw.hands[1].buttons=1;PhysicalFrame(physicalPose);
    Check(Get<int>(Right+0x83)==3,"a missing render root defers the ejection instead of using an unverified visual pose");
    renderRootReady=true;raw.hands[1].buttons=0;PhysicalFrame(physicalPose);
    const auto dropped=NativeReload::PhysicalParts();
    Check(Get<int>(Right+0x83)==1&&Get<std::uint8_t>(Right+0xF7)&&spare==16&&dropped.count==1&&
          dropped.parts[0].prop==PR::Prop::PistolMagazine,
        "queued ejection credits reserve and shows an old magazine even without a movable native part");
    PhysicalFrame(physicalPose,650);
    Check(NativeReload::PhysicalParts().count==0,
        "a magazine without a verified floor expires instead of hanging at the inferred floor");
    auto* actor=reinterpret_cast<void*>(Player);
    auto* held=reinterpret_cast<void*>(Right);
    ProcessorHook(actor,nullptr,held);InstantReloadHook(actor,nullptr,held);
    Check(!nativeFallbacks,"both engine refill paths cede the verified exact item to the gesture");
    raw.hands[1].buttons=0;PhysicalFrame(physicalPose);
    // Transfer the same item across slots before bringing a spare from the other side.
    Refs(3,0);PhysicalFrame(physicalPose);
    Check(physical.held[0]&&!physical.held[0]->reload.inserted,"empty magazine well follows the same item across native hand slots");
    auto& palm=physicalPose.hand[1];
    palm.position={15.5f,121,13};
    physicalPose.floorGripMask=2;
    PhysicalFrame(physicalPose);
    Check(NativeReload::SparePocketFocus(Player,1)&&NativeReload::PrefersGrip(Player,Right,1,palm),
          "a genuine spare is offered before world pickup despite a directed floor candidate");
    raw.hands[1].grip=.8f;PhysicalFrame(physicalPose);
    Check(NativeReload::OwnsGrip(Player,1),"a floor candidate cannot consume the opposite Grip inside an available spare pocket");
    physicalPose.floorGripMask=0;
    CameraPose rx,sl;
    CameraPose rendered;RenderedRoot(Player,Right,0,rendered);Anchors(*physical.held[0],rendered,rx,sl);
    auto stage=rx;stage.position=Subtract(rx.position,Scale(rx.basis.up,3));
    const auto insertionWrist=PR::GripWrist(stage,PR::DefaultShape(PR::Prop::PistolMagazine),1,100.f);
    palm=insertionWrist;PhysicalFrame(physicalPose);
    raw.hands[1].grip=0;PhysicalFrame(physicalPose);
    writesAllowed=false;
    PhysicalFrame(physicalPose,215);
    Check(Get<int>(Right+0x83)==1&&spare==16&&!physical.held[0]->reload.inserted,
        "failed native readiness write rolls back loaded ammo and reserve together");
    writesAllowed=true;
    palm={basis,{15.5f,121,13}};raw.hands[1].grip=.8f;PhysicalFrame(physicalPose);
    palm=insertionWrist;PhysicalFrame(physicalPose);
    raw.hands[1].grip=0;PhysicalFrame(physicalPose);PhysicalFrame(physicalPose,215);
    Check(Get<int>(Right+0x83)==8&&Get<std::uint8_t>(Right+0xF7)&&spare==9&&physical.held[0]->reload.inserted,
        "seating commits reserve and preserves a previously chambered round");
    palm={basis,Add(sl.position,{0,12,0})};raw.hands[1].grip=.8f;PhysicalFrame(physicalPose);
    Check(NativeReload::OwnsGrip(Player,1)&&!NativeReload::HandBusy(Player,Right,0),
        "a grip near the reload parts cannot transfer the firearm while the hand finds the slide");
    raw.hands[1].grip=0;PhysicalFrame(physicalPose);
    palm={basis,Subtract(sl.position,{6.5f,0,0})};raw.hands[1].grip=.8f;PhysicalFrame(physicalPose);
    Check(NativeReload::HandBusy(Player,Right,0),"slide gesture blocks only the original gun's firing path");
    palm.position=Subtract(palm.position,Scale(sl.basis.forward,4.f));PhysicalFrame(physicalPose);
    SubmitPartsHook(nullptr,nullptr);
    Check(drawnPart.position.z<authoredPart.position.z-3.f&&
        Get<CameraPose>(0x96000).position.z==authoredPart.position.z,
        "authored slide moves only within its exact native render submission and restores the original asset pose");
    raw.hands[1].grip=0;PhysicalFrame(physicalPose);
    renderRootReady=false;PhysicalFrame(physicalPose);
    renderRootReady=true;PhysicalFrame(physicalPose,90);
    Check(Get<int>(Right+0x83)==7&&Get<std::uint8_t>(Right+0xF7)&&spare==9&&!NativeReload::HandBusy(Player,Right,0),
        "a released slide completes exactly once despite a temporary missing render root");
    const auto roundCount=[](){
        const auto visual=NativeReload::PhysicalParts();
        unsigned rounds=0;
        for(unsigned i=0;i<visual.count;++i)if(visual.parts[i].prop==PR::Prop::Cartridge)++rounds;
        return rounds;
    };
    Check(roundCount()==1,"one visual cartridge is ejected with the previously chambered round");
    PhysicalFrame(physicalPose);
    Check(roundCount()==1,"subsequent update does not duplicate the visual cartridge");
    raw.hands[1].buttons=1;PhysicalFrame(physicalPose);
    Check(Get<int>(Right+0x83)==7,"A cannot eject a magazine from the left-hand firearm");
    raw.hands[0].buttons=0x100;PhysicalFrame(physicalPose);
    Check(Get<int>(Right+0x83)==1,"X ejects the exact loaded firearm after transfer to the left hand");
    physicalPose.suspendGestures=true;
    PhysicalFrame(physicalPose);
    ProcessorHook(actor,nullptr,held);InstantReloadHook(actor,nullptr,held);
    Check(!nativeFallbacks,"drawing through the inventory keeps both stock refill paths gated after gesture ownership clears");
    PhysicalFrame(physicalPose,16,false);
    ProcessorHook(actor,nullptr,held);InstantReloadHook(actor,nullptr,held);
    Check(nativeFallbacks==2,"both native reload paths resume outside physical gameplay");
    NativeReload::CancelPhysical();
    char scopeName[64]="Rifle_Sniper_R93_01";Put(0x92000,scopeName);
    Put(Right+0x83,5);Put(Right+0xF7,std::uint8_t(1));
    Put(Player+0x13F7,std::uint8_t(1));
    Refs(0,3);raw.hands[0].buttons=0;raw.hands[1].buttons=0;
    raw.hands[0].grip=0;raw.hands[1].grip=0;
    physicalPose.suspendGestures=false;
    physicalPose.scopedWeapon=Right;
    RenderedRoot(Player,Right,1,physicalPose.scopedRoot);
    PhysicalFrame(physicalPose);
    Check(physical.ownsReload&&physical.held[1]&&physical.held[1]->supported,
          "the exact scoped bolt-action weapon owns the physical reload while the stereo rig is suspended");
    Anchors(*physical.held[1],physicalPose.scopedRoot,rx,sl);
    physicalPose.hand[0]={basis,Subtract(sl.position,{6.5f,0,0})};
    raw.hands[0].grip=.8f;PhysicalFrame(physicalPose);
    Check(NativeReload::HandBusy(Player,Right,1),"racking the scoped weapon gates its fire");
    physicalPose.hand[0].position=Subtract(physicalPose.hand[0].position,Scale(sl.basis.forward,7.f));
    PhysicalFrame(physicalPose);
    raw.hands[0].grip=0;
    PhysicalFrame(physicalPose);PhysicalFrame(physicalPose,90);
    Check(Get<int>(Right+0x83)==4&&Get<std::uint8_t>(Right+0xF7)&&Get<std::uint8_t>(Player+0x13F7)==1,
          "a complete bolt cycle updates ammunition while keeping the same optical mode");
    physicalPose.scopedWeapon=Left;PhysicalFrame(physicalPose);
    Check(!physical.ownsReload,"the optic cannot lease reload to a different weapon");
    Put(Player+0x13F7,std::uint8_t(0));
    physicalPose.scopedWeapon=0;
    for(const auto* name:{"Smg_MP5-A3_01","Rifle_AK47_01","Rifle_Sniper_Dragunov_01"}){
        NativeReload::CancelPhysical();
        char longGunName[64]{};std::strncpy(longGunName,name,sizeof(longGunName)-1);Put(0x92000,longGunName);
        Put(Right+0x83,5);Put(Right+0xF7,std::uint8_t(0));
        raw.hands[0].grip=0;PhysicalFrame(physicalPose);
        RenderedRoot(Player,Right,1,rendered);Anchors(*physical.held[1],rendered,rx,sl);
        const bool dragunov=std::strstr(name,"Dragunov");
        if(dragunov){
            const auto stockHandle=Add(rendered.position,PR::Transform(rendered.basis,{3.139f,14.172f,-8.277f}));
            Check(PR::Near(sl.position,stockHandle,.01f),"Dragunov uses its stock Slide bind without a separate part");
        }
        const auto palm=Add(sl.position,Scale(sl.basis.up,dragunov?10.5f:0.f));
        const CameraPose wrist{sl.basis,Subtract(palm,Scale(sl.basis.right,PR::PalmAhead*100.f))};
        physicalPose.hand[0]=wrist;
        if(dragunov){
            Check(NativeReload::PrefersGrip(Player,Right,0,wrist),
                  "an empty Dragunov chamber offers the full charging handle reach to the renderer");
            auto beyondHandle=wrist;
            beyondHandle.position=Add(wrist.position,Scale(sl.basis.forward,25.f));
            Check(!NativeReload::PrefersGrip(Player,Right,0,beyondHandle),
                  "an empty chamber does not reserve the fore-end away from the handle");
        }
        physicalPose.foregripMask=1;physicalPose.heldForegripMask=1;
        raw.hands[0].grip=.8f;PhysicalFrame(physicalPose);
        Check(physical.held[1]->reload.phase==PR::Phase::Slide&&NativeReload::OwnsGrip(Player,0),
              "the charging handle beats a provisional foregrip on a fresh Grip with an empty chamber");
        physicalPose.hand[0].position=Subtract(physicalPose.hand[0].position,Scale(sl.basis.forward,8.f));
        PhysicalFrame(physicalPose);
        raw.hands[0].grip=0;PhysicalFrame(physicalPose);PhysicalFrame(physicalPose,90);
        Check(Get<int>(Right+0x83)==5&&Get<std::uint8_t>(Right+0xF7),
              "a complete rack chambers an existing round without adding ammunition");
        if(dragunov){
            physicalPose.heldForegripMask=0;
            PhysicalFrame(physicalPose);
            Check(!NativeReload::PrefersGrip(Player,Right,0,wrist),
                  "the chambered Dragunov gives the same near-foregrip reach back to the support pose");
            physicalPose.hand[0]=wrist;raw.hands[0].grip=.8f;PhysicalFrame(physicalPose);
            Check(!NativeReload::OwnsGrip(Player,0)&&physical.held[1]->reload.phase==PR::Phase::Idle,
                  "a loaded rifle keeps foregrip priority beyond direct handle contact");
            raw.hands[0].grip=0;PhysicalFrame(physicalPose);
        }
        physicalPose.foregripMask=physicalPose.heldForegripMask=0;
    }
    NativeReload::CancelPhysical();
    char uziName[64]="Smg_UziMicro_Silenced_01";Put(0x92000,uziName);
    char magazinePart[16]="Magazine";Put(0x96200,magazinePart);
    Put(Right+0x83,6);Put(Right+0xF7,std::uint8_t(1));spare=14;
    Refs(3,0);raw.hands[0].buttons=0;raw.hands[1].buttons=0;
    Put(Right+0x50,0u);
    PhysicalFrame(physicalPose);
    raw.hands[0].buttons=0x100;
    PhysicalFrame(physicalPose);
    Check(!physical.held[0]&&Get<int>(Right+0x83)==6,"an early X press waits for ownership of the same left slot");
    Put(Right+0x50,1u);raw.hands[0].buttons=0;
    Put(0x96068,0u);renderRootReady=false;PhysicalFrame(physicalPose);
    Check(physical.held[0]&&!physical.held[0]->nativeMagazine,"the issued Uzi can enter the hand before its magazine mesh is ready");
    Put(0x96068,1u);renderRootReady=true;PhysicalFrame(physicalPose);
    Check(Get<int>(Right+0x83)==1&&spare==19&&physical.held[0]->nativeMagazine==0x96000&&
          !physical.held[0]->reload.inserted,"the queued eject finds the late Uzi mesh and returns the magazine rounds once");
    SubmitPartsHook(nullptr,nullptr);
    const auto firstMagazinePose=drawnPart;
    PhysicalFrame(physicalPose,110);SubmitPartsHook(nullptr,nullptr);
    Check(drawnPart.position.y<firstMagazinePose.position.y-5.f&&!NativeReload::HiddenMagazines()[0],
          "the original Uzi magazine drops from its socket before the cached draw is hidden");
    renderRootReady=false;PhysicalFrame(physicalPose);
    const auto fallingMagazine=NativeReload::PhysicalParts();
    Check(NativeReload::HiddenMagazines()[0]==0x96000&&fallingMagazine.count==1&&
          fallingMagazine.parts[0].prop==PR::Prop::NarrowMagazine,
          "a missing render pose hides the old cached magazine while one loose magazine keeps falling");
    PhysicalFrame(physicalPose,1250);
    Check(NativeReload::HiddenMagazines()[0]==0x96000&&!NativeReload::PhysicalParts().count,
          "the loose Uzi magazine expires and the cached draw stays hidden with an empty well");
    Refs(0,3);
    Check(NativeReload::HiddenMagazines()[0]==0x96000,
          "the cached Uzi magazine stays hidden between a native hand transfer and the next reload sample");
    renderRootReady=true;
    NativeReload::CancelPhysical();
    constexpr std::uintptr_t beltBox=0x96300;
    Refs(0,3);
    Put(beltBox+0x50,Get<std::uintptr_t>(Right+8));
    MeshMotions detached;
    detached.player=Player;
    detached.hiddenMagazines[1]=beltBox;
    PublishVisual({},now,detached);
    Check(NativeReload::HiddenMagazines()==detached.hiddenMagazines,
          "cached material draw suppression receives only the exact detached belt box");
    Refs(0,0);
    Check(!NativeReload::HiddenMagazines()[1],"holstering clears the belt-box hide even before the next pose update");
    Refs(0,3);
    Put(beltBox+0x50,Left);
    Check(!NativeReload::HiddenMagazines()[1],"a detached box cannot hide a part that changed weapon parents");
    PublishVisual({},now,detached);
    now+=101;
    Check(!NativeReload::HiddenMagazines()[1],"the detached box cannot hide geometry from a stale visual frame");
    NativeReload::CancelPhysical();physicalEnabled=false;
    Put(0x70004,0u);Check(!::Resolve(2u),"reload adapter rejects old item references after scene collection teardown");
    const auto beforeTeardownQueries=stateQueries;requests[0]={Right,true};reloadArmed[1]=true;Tick();
    Check(!Current(Player)&&stateQueries==beforeTeardownQueries&&!requests[0].item&&!reloadArmed[1],
        "readable old player with a released collection cannot enter native action-state methods and loses pending reload intent");
    VirtualFree(allocation,0,MEM_RELEASE);std::printf("Actual asynchronous native reload adapter x86: %u checks passed; no game/input.\n",checks);
}

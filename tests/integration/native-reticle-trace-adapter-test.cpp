// Actual private-COLI production adapter and native x86 ABI thunks. No game,
// input, headset, projectiles, engine callbacks or named IPC are involved.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
namespace Fixture {
DWORD now=100;bool focused=true;
DWORD Now(){return now;}
HWND Foreground(){return reinterpret_cast<HWND>(1);}
DWORD ForegroundPid(HWND,DWORD* pid){*pid=focused?GetCurrentProcessId():0;return 1;}
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T bytes,SIZE_T* got){const auto i=memory.find(reinterpret_cast<std::uintptr_t>(at));
    if(i==memory.end()||i->second.size()!=bytes){if(got)*got=0;return FALSE;}std::memcpy(out,i->second.data(),bytes);if(got)*got=bytes;return TRUE;}
template<class T>T Get(std::uintptr_t at){T value{};SIZE_T bytes=0;if(!Read(nullptr,reinterpret_cast<void*>(at),&value,sizeof(value),&bytes))std::abort();return value;}
}
#define ReadProcessMemory Fixture::Read
#define GetTickCount Fixture::Now
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::ForegroundPid
#include "game/hud/native_reticle_trace.cpp"
#undef ReadProcessMemory
#undef GetTickCount
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
namespace Fixture {
constexpr std::uintptr_t Player=0x10000,Left=0x20000,Right=0x30000,NewRight=0x31000,World=0x40000;
constexpr std::uintptr_t PlayerGeom=0x50000,LeftGeom=0x51000,RightGeom=0x52000,WorldGeom=0x53000;
constexpr std::uintptr_t Actor=0x41000,ActorGeom=0x54000,ActorClass=0x55000;
constexpr std::uint32_t PlayerFlags=0xA9809282,LeftFlags=0x02950886,RightFlags=0x02950884;
unsigned calls=0,flagCalls=0,checks=0;enum class Result{Hits,Miss,Invalid,Wall,Corner};Result result=Result::Hits;
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
std::uintptr_t __thiscall Resolve(void* object,std::uint32_t ref){if(object!=reinterpret_cast<void*>(0x70000))std::abort();return ref==1?Player:ref==2?Left:ref==3?Right:ref==4?NewRight:ref==5?Actor:0;}
void __thiscall Flags(void* geom,std::uint32_t set,std::uint32_t clear){
    const auto at=reinterpret_cast<std::uintptr_t>(geom)+0x3C;
    if((set&~2u)||(clear&~2u))std::abort();Put(at,(Get<std::uint32_t>(at)&~clear)|set);++flagCalls;
}
bool __thiscall Trace(void* world,Collision* c,int group,int mask,int ignored,bool dynamic,bool statics){
    const bool vision=mask==0x10;
    if(world!=reinterpret_cast<void*>(World)||group||(mask!=2&&!vision)||ignored!=-1||!dynamic||!statics)std::abort();
    if(!vision&&((Get<std::uint32_t>(PlayerGeom+0x3C)&2)||(Get<std::uint32_t>(LeftGeom+0x3C)&2)||(Get<std::uint32_t>(RightGeom+0x3C)&2)))std::abort();
    if(result==Result::Wall||result==Result::Corner){
        const bool actor=!vision&&c->origin.z<30.f&&(Get<std::uint32_t>(ActorGeom+0x3C)&2);
        const float plane=actor?30.f:60.f;
        ++calls;
        if(c->origin.z>=plane||c->origin.z+c->delta.z<plane)return false;
        c->fraction=(plane-c->origin.z)/c->delta.z;
        c->point=Add(c->origin,Scale(c->delta,c->fraction));
        if(result==Result::Corner&&!actor&&c->point.x>0.f)return false;
        c->reference=actor?5:0;
        const float triangle[]={0,0,plane,0,1,plane,1,0,plane};
        std::memcpy(c->triangle,triangle,sizeof(triangle));
        return true;
    }
    if(c->origin.y!=160||c->delta.x||c->delta.y||c->delta.z!=10000||c->fraction!=1||c->reference||c->enabled!=1)std::abort();
    ++calls;
    if(result==Result::Miss){c->reference=0xDEADBEEF;c->point={NAN,NAN,NAN};return false;}
    c->fraction=c->origin.x<0?.01f:.02f;c->point=Add(c->origin,Scale(c->delta,c->fraction));
    c->reference=c->origin.x<0?0:0x40044440;
    if(result==Result::Invalid)c->point.x+=10;
    return true;
}
std::uintptr_t Stack(){std::uintptr_t value;__asm__ __volatile__("movl %%esp,%0":"=r"(value));return value;}
void Refresh(NativeWeapon::AimFrame& rays,bool gameplay=true){for(auto& ray:rays.hand)ray.tick=now;
    const auto before=Stack();NativeReticleTrace::Refresh(Player,rays,gameplay);Check(before==Stack(),"native Trace RET18 and Flags RET8 preserve real caller stack");
    Check(Get<std::uint32_t>(PlayerGeom+0x3C)==PlayerFlags&&Get<std::uint32_t>(LeftGeom+0x3C)==LeftFlags&&
        Get<std::uint32_t>(RightGeom+0x3C)==RightFlags,"player and both weapon collision flags restored exactly, including originally clearbit2");}
}
int main(){
    using namespace Fixture;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"independent native-call image allocated safely");image=reinterpret_cast<std::uintptr_t>(allocation);
    const auto jump=[&](std::uintptr_t rva,std::uintptr_t function){auto* at=reinterpret_cast<unsigned char*>(image+rva);at[0]=0xE9;
        const auto offset=static_cast<std::int32_t>(function-(image+rva)-5);std::memcpy(at+1,&offset,4);FlushInstructionCache(GetCurrentProcess(),at,5);};
    jump(0x299A0,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));jump(0x217BE0,reinterpret_cast<std::uintptr_t>(&Fixture::Flags));
    jump(0x55940,reinterpret_cast<std::uintptr_t>(&Fixture::Trace));installed=true;units=100;range=10000;QueryPerformanceFrequency(&frequency);
    Put(image+0x393E04,std::uintptr_t(0x60000));Put(std::uintptr_t(0x60008),Player);Put(Player,image+0x323D80);
    Put(image+0x393DDC,std::uintptr_t(0x61000));Put(std::uintptr_t(0x610A5),std::uintptr_t(0x70000));Put(0x70004,0x80000u);Put(std::uintptr_t(0x70AD8),World);
    Put(World,image+0x3151C8);Put(image+0x3151C8+0x1F4,image+0x55940);Put(World+8,WorldGeom);Put(WorldGeom+0x3C,2u);
    Put(Player+8,PlayerGeom);Put(Left+8,LeftGeom);Put(Right+8,RightGeom);Put(NewRight+8,RightGeom);
    Put(PlayerGeom+0x3C,PlayerFlags);Put(LeftGeom+0x3C,LeftFlags);Put(RightGeom+0x3C,RightFlags);
    for(unsigned h=0;h<2;++h){const auto hand=Player+(h?0x3AC:0x344);Put(hand,image+0x319178);Put(hand+0x55,static_cast<unsigned char>(1));Put(hand+0x56,h?21u:17u);Put(hand+0x51,h?3u:2u);}
    Put(Left+0x50,1u);Put(Right+0x50,1u);Put(NewRight+0x50,1u);
    NativeWeapon::AimFrame rays;
    for(unsigned h=0;h<2;++h){auto& ray=rays.hand[h];ray.active=true;ray.player=Player;ray.weapon=h?Right:Left;ray.muzzle={h?20.f:-20.f,160,30};ray.direction={0,0,1};}
    Refresh(rays);NativeWeapon::AimFrame snapshot;Check(NativeReticleTrace::Snapshot(snapshot)&&calls==2,"two actual equipped hands use two native private collision segments");
    Check(snapshot.hand[0].surfaceQueried&&snapshot.hand[0].surfaceHit&&snapshot.hand[0].surfaceReference==0&&snapshot.hand[0].surfaceDistanceUnits==100,
        "native static wall result with ref0 is a genuine surface at1m");
    Check(snapshot.hand[1].surfaceQueried&&snapshot.hand[1].surfaceHit&&snapshot.hand[1].surfaceReference==0x40044440&&snapshot.hand[1].surfaceDistanceUnits==200,
        "native dynamic result retains its actual independent hit and reference");
    now=110;rays.hand[0].muzzle.x-=5;Refresh(rays);
    Check(calls==2&&NativeReticleTrace::Snapshot(snapshot)&&snapshot.hand[0].muzzle.x==-20&&snapshot.hand[0].surfacePoint.x==-20,
        "rate limit preserves the entire coherent queried ray+surface rather than mixing a new muzzle with old endpoint");
    now=120;result=Result::Miss;Refresh(rays);NativeReticleTrace::Snapshot(snapshot);
    Check(calls==4&&snapshot.hand[0].surfaceQueried&&!snapshot.hand[0].surfaceHit&&snapshot.hand[0].surfaceReference==0&&
        snapshot.hand[0].surfacePoint.x==0,"native false result cannot become a fake hit from poisoned leftover point/reference");
    now=140;result=Result::Invalid;Refresh(rays);NativeReticleTrace::Snapshot(snapshot);
    Check(!snapshot.hand[0].surfaceQueried&&!snapshot.hand[0].surfaceHit&&NativeReticleTrace::Status().rejected==2,
        "malformed native hit off the segment is invalidated instead of published as surface");
    now=160;result=Result::Hits;Refresh(rays);now=261;
    Check(!NativeReticleTrace::Snapshot(snapshot)&&!snapshot.hand[0].active&&!snapshot.hand[0].surfaceHit,"surface snapshots expire100ms from original aim sample, never extended by renderer reads");
    now=280;Refresh(rays);const auto countBefore=calls;focused=false;now=300;Refresh(rays);
    Check(calls==countBefore&&!NativeReticleTrace::Snapshot(snapshot),"focus loss clears surfaces and makes no geometry calls");focused=true;
    now=320;Refresh(rays);now=325;Put(Player+0x3FD,4u);rays.hand[1].weapon=NewRight;Refresh(rays);
    Check(calls==countBefore+2&&!NativeReticleTrace::Snapshot(snapshot),"equipment change cannot bypass query budget or inherit the old weapon's surface");
    now=340;Refresh(rays);Check(NativeReticleTrace::Snapshot(snapshot)&&snapshot.hand[1].weapon==NewRight,"new equipped firearm receives its own surface after bounded query interval");
    const auto beforeInvalid=calls;now=360;Put(NewRight+0x50,0u);Refresh(rays);
    NativeReticleTrace::Snapshot(snapshot);
    Check(calls==beforeInvalid&&!snapshot.hand[0].surfaceQueried&&!snapshot.hand[0].surfaceHit&&NativeReticleTrace::Status().restoreFailed==0,
        "incomplete owner/exclusion preparation issues no query and leaves flags intact");
    Put(NewRight+0x50,1u);
    NativeReticleTrace::Contact itemHit;
    Check(NativeReticleTrace::TraceItem(Player,0,{-20,160,30},{-20,160,10030},itemHit)==NativeReticleTrace::SegmentResult::Hit&&
          !itemHit.reference&&itemHit.point.z==130,"first static collision blocks reaching and thrown hits even with no entity reference");
    Check(NativeReticleTrace::TraceItem(Player,Left,{20,160,30},{20,160,10030},itemHit)==NativeReticleTrace::SegmentResult::Hit&&
          itemHit.reference==0x40044440&&Get<std::uint32_t>(LeftGeom+0x3C)==LeftFlags,
          "thrown geometry is excluded once and dynamic first contact survives the query");
    result=Result::Wall;
    Put(Actor+8,ActorGeom);Put(Actor+0xC,ActorClass);Put(ActorClass+0x23,0x2003E9u);Put(ActorGeom+0x3C,0x202u);
    NativeHandContact::Hand hands[2]{};
    hands[1].active=true;hands[1].shoulder={0,160,0};
    hands[1].wrist={{{-1,0,0},{0,1,0},{0,0,1}},{0,145,42}};
    hands[1].item={{Vec3{65,0,0}},1};
    NativeHandContact::Result contact;
    const NativeHeadContact::Volume volume={{{0,0,1},{0,1,0},{1,0,0}},5.f,10.f,6.f};
    const NativeHeadContact::Certificate cert={Player,1,2,100,{0,160,0},{0,0,28},volume,.75f};
    Check(cert.Reusable(Player,1,2,120,{0,160.1f,0},{0,0,28.1f},volume,100)&&
          !cert.Reusable(Player,1,2,125,{0,160,0},{0,0,28},volume,100)&&
          !cert.Reusable(Player,1,3,120,{0,160,0},{0,0,28},volume,100)&&
          !cert.Reusable(Player,1,2,120,{0,160,0},{0,0,29},volume,100),
          "only almost identical fresh tracking in the same camera reference reuses a collision-free or clipped result");
    float leanFraction=1.f;
    Check(!NativeReticleTrace::ConstrainHands(Player,hands,false,100,contact),
          "contact requires the verified native player-update thread");
    const auto flagsBeforeLean=flagCalls;
    Check(NativeReticleTrace::ConstrainHead(Player,{0,160,0},{0,0,70},volume,100,leanFraction)&&
          std::fabs(leanFraction*70.f-53.8f)<.01f&&flagCalls==flagsBeforeLean,
          "without a native weapon update, the vision query still clips the head and leaves every collision flag alone");
    Check(NativeReticleTrace::ConstrainHead(Player,{0,160,0},{0,0,-5},volume,100,leanFraction)&&leanFraction==1.f,
          "retreat remains free when a sampled point on the near plane coincides with the neutral eye");
    NativeReticleTrace::ObserveGameThread();
    const auto beforeContact=Stack();
    Check(NativeReticleTrace::ConstrainHands(Player,hands,false,100,contact)&&Stack()==beforeContact&&
          contact.palmMask==0&&contact.itemMask==2&&std::fabs(contact.offset[1].z+49.5f)<.01f,
          "the closest native actor cannot pull a firearm off the wall clearance pose");
    hands[1].ignoredBody=5;
    Check(NativeReticleTrace::ConstrainHands(Player,hands,false,100,contact)&&contact.itemMask==2&&
          std::fabs(contact.offset[1].z+49.5f)<.01f,"a held body may be skipped but the wall behind it still blocks the weapon");
    const auto rifle=hands[1];
    hands[1].ignoredBody=0;hands[1].item={};hands[1].wrist.position.z=20.f;
    NativeHandContact::Bodies bodies;
    bodies.Add(5,{0,130,31},{0,160,31},5.f);
    Check(NativeReticleTrace::ConstrainHands(Player,hands,false,100,contact,&bodies)&&
          !contact.palmMask&&std::fabs(contact.offset[1].z)<.001f&&contact.bodyOffset[1].z<0.f&&contact.bodyOffset[1].z>=-3.2f,
          "native actor collision only applies a bounded cosmetic correction to the touching palm");
    hands[1]=rifle;
    Check(NativeReticleTrace::ConstrainHead(Player,{0,160,0},{0,0,70},volume,100,leanFraction)&&
          std::fabs(leanFraction*70.f-53.8f)<.01f&&Stack()==beforeContact,
          "the combined stereo near-plane stops in front of the wall behind the actor");
    Check(NativeReticleTrace::ConstrainHead(Player,{0,160,0},{20,0,0},volume,100,leanFraction)&&leanFraction==1.f,
          "free lateral lean follows the headset without translation loss");
    result=Result::Corner;
    hands[1].shoulder.x=12.f;hands[1].wrist.position.x=12.f;
    Check(NativeReticleTrace::ConstrainHands(Player,hands,false,100,contact)&&!contact.itemMask,
          "the visual barrel remains free next to the edge of the wall");
    Check(Get<std::uint32_t>(ActorGeom+0x3C)==0x202u&&Get<std::uint32_t>(PlayerGeom+0x3C)==PlayerFlags&&
          Get<std::uint32_t>(LeftGeom+0x3C)==LeftFlags&&Get<std::uint32_t>(RightGeom+0x3C)==RightFlags,
          "world contact restores collision flags for the actor, player and equipped hands after the batch");
    now=380;Put(0x70004,0u);const auto teardownCalls=calls;Refresh(rays);
    Check(!::Resolve(2u)&&calls==teardownCalls,"reticle adapter skips native reference and geometry queries after collection teardown");
    VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual native COLI reticle adapter x86: %u checks passed; no game/input.\n",checks);
}

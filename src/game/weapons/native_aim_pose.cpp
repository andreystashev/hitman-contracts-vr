#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_aim_pose.hpp"
#include "native_aim_pose_channels.hpp"
#include "game/character/native_hands.hpp"
#include "game/camera/native_camera.hpp"
#include "native_melee.hpp"
#include "native_reload_state.hpp"
#include "native_scope.hpp"
#include "game/core/vr_bridge.hpp"
#include <atomic>
#include <array>
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts weapon aim channel hook requires x86");
extern "C" {
void* NativeAimPosePreTrampoline=nullptr;
void* NativeAimPosePostTrampoline=nullptr;
void __cdecl NativeAimPoseBefore(const std::uint32_t* saved);
void __cdecl NativeAimPoseAfter(const std::uint32_t* saved);
}
namespace {
using namespace NativeAimPoseChannels;
constexpr std::uintptr_t kBefore=0x2AC964,kAfter=0x2AD1A1;
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> suppressed{0},passthrough{0},rejected{0};
std::atomic<std::uintptr_t> lastPlayer{0},lastClip{0};
std::atomic<unsigned> lastRestoredBones{0};
std::atomic<std::uint64_t> candidateCalls{0},gateCounts[NativeAimPose::GateCount]{};
std::atomic<unsigned> lastGateReason{0};
using Gate=NativeAimPose::GateReason;
bool Fail(Gate& reason,Gate value){reason=value;return false;}
void Skipped(Gate reason){
    const auto index=static_cast<unsigned>(reason);
    if(index&&index<=NativeAimPose::GateCount){++gateCounts[index-1];lastGateReason=index;}
}
struct Identity {
    std::uintptr_t stack=0,player=0,modifier=0,geometry=0,primitive=0,resources=0,lookup=0,descriptors=0,source=0;
    unsigned count=0,rightReference=0,animationStamp=0;
    LONG recenter=0;
};
struct Lease {
    bool valid=false;
    Identity identity;
    std::array<bool,MaximumBones> body{};
    std::array<Descriptor,MaximumBones> before{};
};
// An unrelated/nested skeletal build cannot consume a different native
// stack frame's backup. Exhaustion simply retains its complete native pose.
thread_local std::array<Lease,4> leases;
bool ReadBytes(std::uintptr_t at,void* out,std::size_t bytes){
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),out,bytes,&got)&&got==bytes;
}
template<class T>bool Read(std::uintptr_t at,T& out){return ReadBytes(at,&out,sizeof(out));}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes){ return bytes<=32&&NativeProfile::Match(image,rva,expected,bytes); }
bool Writable(std::uintptr_t at,std::size_t bytes){
    MEMORY_BASIC_INFORMATION page{};
    if(!at||at+bytes<at||!VirtualQuery(reinterpret_cast<void*>(at),&page,sizeof(page))||page.State!=MEM_COMMIT||
       (page.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    const DWORD access=page.Protect&0xff;
    return (access==PAGE_READWRITE||access==PAGE_WRITECOPY||access==PAGE_EXECUTE_READWRITE||access==PAGE_EXECUTE_WRITECOPY)&&
        at+bytes<=reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize;
}
bool CaptureIdentity(std::uintptr_t stack,Identity& output,Gate& failure,bool* candidate=nullptr){
    if(candidate)*candidate=false;
    Identity next;next.stack=stack;
    std::uintptr_t data=0,current=0,table=0,nativeModifier=0,handTable=0,engine=0,renderer=0;
    std::uint32_t mode=0,primitive=0,bone=0;std::uintptr_t expectedSource=0;unsigned char active=0;
    if(!installed||!stack||!Read(stack+0xE4,next.player)||!next.player||
       !Read(NativeProfile::Address(image,0x393E04),data)||!data||!Read(data+8,current)||current!=next.player)return Fail(failure,Gate::Owner);
    if(candidate)*candidate=true;
    if(!Read(next.player,table)||table!=NativeProfile::Address(image,0x323D80)||!Read(next.player+8,next.geometry)||!next.geometry)
        return Fail(failure,Gate::Owner);
    // Caller6AFB16 pushes three arguments before MOV EAX,[ESP+30]. That
    // reads its ORIGINAL local+24, the player.v1BC/47C0A0 result (player+5C),
    // not local+28's primitive handle. The two are unrelated native values.
    if(!Read(stack+0x1C,next.modifier)||!Read(stack+0xE0,next.descriptors)||!next.modifier||!next.descriptors||
       !Read(next.player+0x74,nativeModifier)||nativeModifier!=next.modifier||
       !Read(next.geometry+0x68,primitive)||!primitive||!Read(stack+0xD4,next.source)||
       !Read(next.player+0x5C,expectedSource)||next.source!=expectedSource||
       !Read(stack+0xD8,next.lookup)||!next.lookup||!Read(next.modifier+0xD,next.count)||
       next.count<8||next.count>MaximumBones)return Fail(failure,Gate::Arguments);
    if(!Read(next.player+0x1413,mode)||mode!=1)return Fail(failure,Gate::ContextOrAction);
    if(!Read(next.player+0x3AC,handTable)||handTable!=NativeProfile::Address(image,0x319178)||
       !Read(next.player+0x3AC+0x56,bone)||bone!=21||!Read(next.player+0x3AC+0x55,active)||!active||
       !Read(next.player+0x3AC+0x51,next.rightReference)||!next.rightReference)return Fail(failure,Gate::Owner);
    if(!Read(NativeProfile::Address(image,0x393DDC),engine)||!engine||!Read(engine+0x34,next.animationStamp)||
       !Read(engine+0x18AE,renderer)||!renderer||!Read(renderer+0x20,next.resources)||!next.resources)return Fail(failure,Gate::Resources);
    next.primitive=primitive;next.recenter=VRBridge::RecenterAck();output=next;return true;
}
bool Same(const Identity& a,const Identity& b){
    return a.stack==b.stack&&a.player==b.player&&a.modifier==b.modifier&&a.geometry==b.geometry&&
        a.primitive==b.primitive&&a.resources==b.resources&&a.lookup==b.lookup&&a.descriptors==b.descriptors&&a.count==b.count&&
        a.rightReference==b.rightReference&&a.animationStamp==b.animationStamp&&a.recenter==b.recenter&&a.source==b.source;
}
bool Allowed(const Identity& identity,Gate& failure){
    if(!VRBridge::Requested()||!VRBridge::Ready()||NativeCamera::InputContext()!=VRIPC::kInputGame||
       NativeCamera::ActionViewActive()||NativeCamera::CinematicActive()||NativeCamera::AssemblyViewActive()||
       NativeScope::PanelActive()||NativeMelee::AnimationOwnsArms(identity.player))return Fail(failure,Gate::ContextOrAction);
    const auto reader=[](auto at,auto& value){return Read(at,value);};
    if(NativeReloadState::CaptureHand(image,identity.player,0,reader)||NativeReloadState::CaptureHand(image,identity.player,1,reader))return Fail(failure,Gate::ContextOrAction);
    NativeHands::VisualTargets targets;Hands::TrackingFrame tracking;
    const DWORD now=GetTickCount();
    const bool fresh=NativeHands::GetVisualTargets(targets)&&targets.player==identity.player&&targets.active[1]&&
        static_cast<LONG>(now-targets.tick)>=0&&now-targets.tick<=100&&NativeHands::GetVisualTracking(tracking)&&
        tracking.present&&tracking.mounted&&Hands::Fresh(tracking.head,now)&&Hands::Fresh(tracking.hands[1].pose,now);
    return fresh?true:Fail(failure,Gate::Tracking);
}
bool Metadata(const Identity& identity,std::array<bool,MaximumBones>& mask){
    const auto resources=identity.resources;std::uint32_t definitionsOffset=0,lookupOffset=0;
    std::array<Definition,MaximumBones> definitions;std::array<unsigned char,0x60> lookup;
    return Read(resources+identity.primitive+0x88,definitionsOffset)&&definitionsOffset&&
        Read(resources+identity.primitive+0x8C,lookupOffset)&&lookupOffset&&resources+lookupOffset==identity.lookup&&
        ReadBytes(resources+definitionsOffset,definitions.data(),identity.count*sizeof(Definition))&&
        ReadBytes(resources+lookupOffset,lookup.data(),lookup.size())&&BodyMask(definitions.data(),identity.count,lookup.data(),mask);
}
std::uintptr_t NativeStack(const std::uint32_t* saved){return saved?static_cast<std::uintptr_t>(saved[3])+4:0;}
}
extern "C" void __cdecl NativeAimPoseBefore(const std::uint32_t* saved){
    const auto stack=NativeStack(saved);
    for(auto& lease:leases)if(lease.valid&&lease.identity.stack==stack)lease.valid=false;
    Identity identity;Gate failure=Gate::None;bool candidate=false;
    const bool captured=CaptureIdentity(stack,identity,failure,&candidate);
    if(candidate)++candidateCalls;
    if(!captured||!Allowed(identity,failure)){if(candidate)Skipped(failure);++passthrough;return;}
    Lease* available=nullptr;for(auto& lease:leases)if(!lease.valid){available=&lease;break;}
    if(!available||!Metadata(identity,available->body)||
       !ReadBytes(identity.descriptors,available->before.data(),identity.count*sizeof(Descriptor))){Skipped(Gate::Resources);++rejected;return;}
    Identity again;
    if(!CaptureIdentity(stack,again,failure)||!Same(identity,again)){Skipped(Gate::RestoreIdentity);++rejected;return;}
    available->identity=identity;available->valid=true;
}
extern "C" void __cdecl NativeAimPoseAfter(const std::uint32_t* saved){
    const auto stack=NativeStack(saved);Lease* selected=nullptr;
    for(auto& lease:leases)if(lease.valid&&lease.identity.stack==stack){selected=&lease;break;}
    // The native zero-weight and zero-clip branches can enter AFTER without
    // passing BEFORE. They must never apply an older frame's saved channels.
    if(!selected)return;
    selected->valid=false;
    Identity current;std::uintptr_t clip=0;Gate failure=Gate::None;
    if(!CaptureIdentity(stack,current,failure)||!Same(current,selected->identity)){Skipped(Gate::RestoreIdentity);++rejected;return;}
    if(!Allowed(current,failure)){Skipped(failure);++rejected;return;}
    if(!Read(stack+0x50,clip)||!clip||!Writable(current.descriptors,current.count*sizeof(Descriptor))){Skipped(Gate::RestoreIdentity);++rejected;return;}
    // Restore at the exact end of the AIM block. Native higher-priority
    // actions still run AFTER this boundary and can author the complete body.
    const auto restored=Restore(selected->before.data(),reinterpret_cast<Descriptor*>(current.descriptors),
                                current.count,selected->body.data());
    if(restored){++suppressed;lastPlayer=current.player;lastClip=clip;lastRestoredBones=restored;lastGateReason=0;}
}
extern "C" __attribute__((naked)) void NativeAimPosePreHook(){
    __asm__ __volatile__(
        "pushfl\n\tpushal\n\tmovl %esp,%eax\n\tsubl $544,%esp\n\tandl $-16,%esp\n\t"
        "fxsave (%esp)\n\tmovl %eax,512(%esp)\n\tfninit\n\tsubl $12,%esp\n\tpushl %eax\n\t"
        "call _NativeAimPoseBefore\n\taddl $16,%esp\n\tfxrstor (%esp)\n\tmovl 512(%esp),%esp\n\t"
        "popal\n\tpopfl\n\tjmp *_NativeAimPosePreTrampoline\n\t");
}
extern "C" __attribute__((naked)) void NativeAimPosePostHook(){
    __asm__ __volatile__(
        "pushfl\n\tpushal\n\tmovl %esp,%eax\n\tsubl $544,%esp\n\tandl $-16,%esp\n\t"
        "fxsave (%esp)\n\tmovl %eax,512(%esp)\n\tfninit\n\tsubl $12,%esp\n\tpushl %eax\n\t"
        "call _NativeAimPoseAfter\n\taddl $16,%esp\n\tfxrstor (%esp)\n\tmovl 512(%esp),%esp\n\t"
        "popal\n\tpopfl\n\tjmp *_NativeAimPosePostTrampoline\n\t");
}
namespace NativeAimPose {
bool Install(bool enabled,Log log){
    if(installed)return true;if(!enabled)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char getter[]={0x56,0x8B,0xF1,0x8A,0x86,0xDA,0x13,0,0,0x84,0xC0,0x57};
    const unsigned char before[]={0x8B,0x45,0,0x8B,0xCD,0xFF,0x90,0xB8,3,0,0,0x85,0xC0,0x89,0x44,0x24,0x50,0x0F,0x84,0x26,8,0,0};
    const unsigned char after[]={0x8B,0x54,0x24,0x3C,0x3B,0x53,0x61,0x0F,0x84,0xA7,0,0,0};
    const unsigned char count[]={0x8B,0x4B,0x0D,0x8B,0x94,0x24,0xE0,0,0,0,0x6B,0xC9,0x1D};
    const unsigned char stamp[]={0xA1,0xDC,0x3D,0x79,0,0x8B,0x48,0x34};
    const unsigned char sourceGetter[]={0x8B,0x41,0x5C,0xC3};
    const unsigned char caller[]={0x55,0x56,0x8D,0x4C,0x24,0x44,0x51,0x8B,0xD8,0x8B,0x44,0x24,0x30,0x53,0x52,0x50,0x8B,0xCF,0xE8,0xE3,0xCB,0xFF,0xFF};
    std::uintptr_t method=0;
    if(!Match(0x133690,getter,sizeof(getter))||!Match(kBefore,before,sizeof(before))||!Match(kAfter,after,sizeof(after))||
       !Match(0x2AC72D,count,sizeof(count))||!Match(0x2B41EC,stamp,sizeof(stamp))||
       !Match(0x7C0A0,sourceGetter,sizeof(sourceGetter))||!Match(0x2AFB16,caller,sizeof(caller))||
       !Read(NativeProfile::Address(image,0x323D80+0x3B8),method)||method!=NativeProfile::Address(image,0x133690)){
        if(log)log("Native weapon-aim channel signatures differ; authored body pose retained.");return false;
    }
    void* targets[]={reinterpret_cast<void*>(NativeProfile::Address(image,kBefore)),reinterpret_cast<void*>(NativeProfile::Address(image,kAfter))};
    void* hooks[]={reinterpret_cast<void*>(&NativeAimPosePreHook),reinterpret_cast<void*>(&NativeAimPosePostHook)};
    void** originals[]={&NativeAimPosePreTrampoline,&NativeAimPosePostTrampoline};
    unsigned created=0;for(;created<2;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool okay=created==2;
    if(okay)for(unsigned i=0;i<2;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
        NativeAimPosePreTrampoline=NativeAimPosePostTrampoline=nullptr;
        if(log)log("Native weapon-aim channel hooks unavailable; authored body pose retained.");return false;
    }
    installed=true;if(log)log("Native weapon AIM overlay retains baseline body/head channels and authored arm/finger grips; later actions remain native.");return true;
}
Stats Snapshot(){
    Stats result;result.installed=installed;result.suppressed=suppressed;result.passthrough=passthrough;result.rejected=rejected;
    result.lastPlayer=lastPlayer;result.lastClip=lastClip;result.lastRestoredBones=lastRestoredBones;
    result.candidateCalls=candidateCalls;result.lastGateReason=lastGateReason;
    for(unsigned i=0;i<NativeAimPose::GateCount;++i)result.gateCounts[i]=gateCounts[i];
    return result;
}
}

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_damage_reaction.hpp"
#include "game/camera/native_camera.hpp"
#include "game/core/vr_bridge.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <initializer_list>

static_assert(sizeof(void*)==4,"Contracts native damage animation requires x86");
namespace {
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},suppressed{0},passthrough{0};
std::atomic<std::uintptr_t> lastPlayer{0},lastClip{0};
using Play=std::uintptr_t(__thiscall*)(void*,const char*,unsigned);
Play originalPlay=nullptr;
template<class T>bool Read(std::uintptr_t at,T& out){
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&got)&&got==sizeof(out);
}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t count){ return count<=32&&NativeProfile::Match(image,rva,expected,count); }
bool HitClip(std::uintptr_t name){
    // Exactly the eight ordinary body-part responses returned by52ED60.
    // Poison/death, melee actions and arbitrary clips can never match.
    for(const auto rva:{0x35D148u,0x35D158u,0x35D168u,0x35D17Cu,
                        0x35D18Cu,0x35D1A4u,0x35D1BCu,0x35D1D0u})
        if(name==NativeProfile::Address(image,rva))return true;
    return false;
}
bool OwnedLiveHit(std::uintptr_t player,std::uintptr_t name,unsigned flags){
    if(!installed||!VRBridge::Requested()||!VRBridge::Ready()||NativeCamera::InputContext()!=VRIPC::kInputGame||
       !player||flags!=1||!HitClip(name))return false;
    std::uintptr_t data=0,current=0,table=0,pending=0;
    unsigned mode=0;unsigned char dead=0;float health=0;
    if(!Read(NativeProfile::Address(image,0x393E04),data)||!data||!Read(data+8,current)||current!=player||
       !Read(player,table)||table!=NativeProfile::Address(image,0x323D80)||!Read(player+0x1413,mode)||
       (mode!=1&&!NativeCamera::WorldActionOwnsBody(player))||
       !Read(player+0xE59,dead)||dead||!Read(player+0xE1B,health)||!std::isfinite(health)||health<=0||
       !Read(player+0x241,pending)||pending!=name)return false;
    // The selection can change after a disguise/load or nested native call.
    std::uintptr_t again=0,againPlayer=0,againTable=0;
    return Read(NativeProfile::Address(image,0x393E04),again)&&again==data&&Read(data+8,againPlayer)&&againPlayer==player&&
        Read(player,againTable)&&againTable==table;
}
std::uintptr_t __fastcall PlayHook(void* owner,void*,const char* name,unsigned flags){
    //47E8D0 is shared by all actors and all named animation requests. ONLY
    // the genuine CALL52ECE8 after damage/death/pain/cooldown may be filtered.
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(caller==NativeProfile::Address(image,0x12ECEE)){
        ++calls;
        const auto player=reinterpret_cast<std::uintptr_t>(owner),clip=reinterpret_cast<std::uintptr_t>(name);
        if(OwnedLiveHit(player,clip,flags)){
            ++suppressed;lastPlayer=player;lastClip=clip;return 0;
        }
        ++passthrough;
    }
    return originalPlay(owner,name,flags);
}
}
namespace NativeDamageReaction {
bool Install(bool enabled,Log log){
    if(installed)return true;if(!enabled)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char play[]={0x56,0x8B,0xF1,0x8B,0x4C,0x24,8,0x8B,6,0x51,0x8B,0xCE,0xFF,0x90,0x34,1,0,0};
    const unsigned char dispatch[]={0x8B,0x86,0x41,2,0,0,0x8B,0x16,0x6A,1,0x50,0x8B,0xCE,0xFF,0x92,0x44,1,0,0,0x5E,0xC2,4,0};
    const unsigned char deathBranch[]={0x8A,0x86,0x59,0x0E,0,0,0x84,0xC0,0x75,0x39};
    const unsigned char hitSetter[]={0x8B,0x44,0x24,4,0x89,0x81,0x41,2,0,0,0xC2,4,0};
    const unsigned char hitSelector[]={0x8B,0x4C,0x24,4,0x0F,0xB6,0x11,0x33,0xC0,0x83,0xFA,9,0x77,0x56};
    std::uintptr_t playMethod=0,setMethod=0,selector=0;
    if(!Match(0x7E8D0,play,sizeof(play))||!Match(0x12ECDB,dispatch,sizeof(dispatch))||
       !Match(0x12EC3E,deathBranch,sizeof(deathBranch))||!Match(0x60820,hitSetter,sizeof(hitSetter))||
       !Match(0x12ED60,hitSelector,sizeof(hitSelector))||!Read(NativeProfile::Address(image,0x323D80+0x144),playMethod)||playMethod!=NativeProfile::Address(image,0x7E8D0)||
       !Read(NativeProfile::Address(image,0x323D80+0x3F8),setMethod)||setMethod!=NativeProfile::Address(image,0x60820)||
       !Read(NativeProfile::Address(image,0x323D80+0x4FC),selector)||selector!=NativeProfile::Address(image,0x12ED60)){
        if(log)log("Native damage-reaction signatures differ; original animation retained.");return false;
    }
    auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x7E8D0));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&PlayHook),reinterpret_cast<void**>(&originalPlay))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalPlay=nullptr;return false;}
    installed=true;
    if(log)log("Only the living VR player's final damage-flinch animation is suppressed; native health, death, pain and eye attachment retained.");
    return true;
}
Stats Snapshot(){Stats s;s.installed=installed;s.calls=calls;s.suppressed=suppressed;s.passthrough=passthrough;
    s.lastPlayer=lastPlayer;s.lastClip=lastClip;return s;}
}

#pragma once
#include "game/core/native_profile.hpp"
#include "game/weapons/native_melee.hpp"
#include <array>
#include <cstdint>
#include <cstring>

// Read-only retail identities. A camera subclass or a generic animation bit
// alone never authorizes ownership of the player's VR view.
namespace NativeCameraOwned {
enum class WorldAction {None, Lockpick, Ladder, Balcony, Switch, Vault, Lever, Finisher, Scripted};
struct WorldSequence {
    WorldAction kind=WorldAction::None;
    std::uint32_t object=0,victim=0;
};
inline bool operator!=(WorldSequence a,WorldSequence b){return a.kind!=b.kind||a.object!=b.object;}
inline bool operator==(WorldSequence a,WorldSequence b){return !(a!=b);}

struct ScriptedLever {
    std::uint32_t player=0,action=0,owner=0,tick=0;
    std::int32_t forcedAtEntry=0;
    float units=100.f;
    std::uint32_t jobTable=0,job=0,returnTick=0;
};
inline constexpr std::uint32_t LeverReachMs=940;
inline constexpr std::uint32_t LeverReturnMs=340;
inline thread_local ScriptedLever scriptedLever;
template<class Read>bool StartScriptedLever(std::uintptr_t image,std::uintptr_t player,std::uintptr_t action,
                                             std::uint32_t actorReference,Read read,std::uint32_t now,float units=100.f){
    std::uint32_t table=0,kind=0,owner=0,tag=0,target=0,caption=0;
    std::uint16_t message=0;
    std::int32_t forced=0;
    char name[6]{};
    if(!player||!actorReference||!action||!read(action,table)||table!=NativeProfile::Address(image,0x31A310)||
       !read(action+0x3C,kind)||(kind!=6&&kind!=0x12)||!read(action+0x40,message)||!message||
       !read(action+0x42,target)||!target||!read(action+4,owner)||!owner||
       !read(player+0x1405,forced)||forced<0||forced>12)return false;
    char shortCaption[sizeof("Pull lever")]{},longCaption[sizeof("Pull the lever")]{};
    // The actor executing the action and the recipient of its script
    // message are separate. In some scenes that recipient is the level.
    const bool named=read(action+0x63,caption)&&
        ((read(caption,shortCaption)&&!std::memcmp(shortCaption,"Pull lever",sizeof(shortCaption)))||
         (read(caption,longCaption)&&!std::memcmp(longCaption,"Pull the lever",sizeof(longCaption))));
    const bool tagged=target==actorReference&&read(owner+4,tag)&&read(tag,name)&&!std::memcmp(name,"Lever",sizeof(name));
    if(!named&&!tagged)return false;
    scriptedLever={static_cast<std::uint32_t>(player),static_cast<std::uint32_t>(action),owner,now,forced,units,
        static_cast<std::uint32_t>(NativeProfile::Address(image,0x324FCC))};
    return true;
}
template<class Read>WorldSequence CaptureScriptedLever(std::uintptr_t player,Read read,std::uint32_t now){
    auto& lever=scriptedLever;
    if(!lever.action)return {};
    std::uint8_t animated=0;
    std::int32_t forced=0;
    const auto elapsed=now-lever.tick;
    if(lever.player!=player||elapsed>8000||!read(player+0x13F9,animated)||!read(player+0x1405,forced)){
        lever={};return {};
    }
    std::uint32_t manager=0,job=0,table=0,type=0,actor=0;
    if(read(player+0x22D,manager)&&manager&&read(manager,job)&&job&&read(job,table)&&table==lever.jobTable&&
       read(job+4,type)&&type==0x1000002D&&read(job+8,actor)&&actor==player&&
       (lever.job==job||(!lever.job&&elapsed<=LeverReachMs))){
        // BreakSatBox owns the turn, reach and pull on the Traditions lever.
        // This job stays active with camera mode 1 and no scripted flag.
        lever.job=job;lever.returnTick=0;
        return {WorldAction::Lever,lever.action};
    }
    if(lever.job){
        if(!lever.returnTick)lever.returnTick=now;
        if(now-lever.returnTick<LeverReturnMs)return {WorldAction::Lever,lever.action};
        lever={};return {};
    }
    const bool authored=elapsed<=5000&&(animated==1||forced>lever.forcedAtEntry);
    if(elapsed>LeverReachMs&&!authored){lever={};return {};}
    return {WorldAction::Lever,lever.action};
}

struct ScriptedAction {
    std::uint32_t player=0,reference=0,action=0,tick=0;
    std::int32_t entryLease=0;
    bool started=false,inventory=false;
};
inline thread_local ScriptedAction scriptedAction;

template<class Read>bool StartScriptedAction(std::uintptr_t player,std::uint32_t reference,std::uintptr_t action,Read read,std::uint32_t now,
                                              bool inventory=false){
    auto& pending=scriptedAction;
    if(pending.player==player&&pending.reference==reference&&pending.action==action&&pending.inventory==inventory&&now-pending.tick<=100)return true;
    std::uint8_t animated=0,dialog=0;
    std::int32_t forced=0;
    if(!player||!reference||!action||!read(player+0x13F9,animated)||animated||
       !read(player+0x414,dialog)||dialog||!read(player+0x1405,forced)||forced!=0)return false;
    pending={static_cast<std::uint32_t>(player),reference,static_cast<std::uint32_t>(action),now,forced,false,inventory};
    return true;
}
template<class Read>WorldSequence CaptureScriptedAction(std::uintptr_t player,Read read,std::uint32_t now){
    auto& pending=scriptedAction;
    if(!pending.action)return {};
    std::uint32_t reference=0,mode=0;
    std::int32_t forced=0;
    std::uint8_t animated=0,dialog=0;
    // The flower-box inventory handler starts its scene clip directly.
    // Unlike an activated world action it leaves the E-action token intact.
    if(player!=pending.player||(pending.inventory?now-pending.tick>8000:
       (!read(player+0xBBA,reference)||reference!=pending.reference))||
       !read(player+0x414,dialog)||dialog||!read(player+0x1413,mode)||
       !read(player+0x1405,forced)||!read(player+0x13F9,animated)){
        pending={};return {};
    }
    // The level script owns the original full-body clip. For example, the
    // soup message consumes the item before setting both native flags.
    if(mode==3&&animated==1&&forced>pending.entryLease&&(pending.started||now-pending.tick<=800)){
        pending.started=true;
        return {WorldAction::Scripted,pending.action};
    }
    if(pending.started||now-pending.tick>800)pending={};
    return {};
}

template<class Read>WorldSequence CaptureInjection(std::uintptr_t image,std::uintptr_t player,std::uintptr_t action,Read read) {
    std::uint32_t table=0,type=0,owner=0,target=0;
    std::uint8_t started=0;
    if(action&&read(action,table)&&table==NativeProfile::Address(image,0x3244F0)&&
       read(action+4,type)&&type==0x1000000Du&&read(action+0xC,owner)&&owner==player&&
       read(action+0x10,target)&&target&&target!=player&&read(action+0x24,started)&&started==1)
        return {WorldAction::Finisher,static_cast<std::uint32_t>(action),target};
    return {};
}

template<class Read>WorldSequence CaptureLadder(std::uintptr_t image,std::uintptr_t player,Read read) {
    // Player's cached climb modifier. +478 is the IsHitmanOnLadder byte,
    // +48E owns the camera transition, and +498 is the dismount handoff.
    std::uint32_t ladder=0,table=0,owner=0;
    std::uint8_t attached=0,transition=0,dismount=0;
    if(player&&read(player+0x148E,ladder)&&ladder&&read(ladder,table)&&table==NativeProfile::Address(image,0x325320)&&
       read(ladder+0x48A,owner)&&owner==player&&read(ladder+0x478,attached)&&read(ladder+0x48E,transition)&&
       read(ladder+0x498,dismount)&&(attached==1||transition==1||dismount==1))
        return {WorldAction::Ladder,ladder};
    return {};
}

template<class Read>WorldSequence CaptureWorldSequence(std::uintptr_t image,std::uintptr_t player,Read read) {
    if(!player)return {};
    std::uint32_t manager=0,action=0,table=0,type=0,owner=0,target=0;
    if(read(player+0x22D,manager)&&manager&&read(manager,action)&&action&&read(action,table)&&read(action+4,type)){
        if(type==0x1000000F&&table==NativeProfile::Address(image,0x324540)&&
           read(action+0x10,owner)&&owner==player&&read(action+0x14,target)&&target)
            return {WorldAction::Lockpick,target};
        // Several stock balcony exits deliberately pass a null landing guide.
        if(type==0x10000020&&table==NativeProfile::Address(image,0x324E10)&&
           read(action+8,owner)&&owner==player)
            return {WorldAction::Balcony,action};
        // Both classes play the stock Push_Button_Left/Right clips. The
        // first is used by the power-switch handler, the second by MD/safes.
        if(type==0x10000029&&(table==NativeProfile::Address(image,0x324F78)||table==NativeProfile::Address(image,0x324FA4))&&
           read(action+8,owner)&&owner==player&&read(action+0x1C,target)&&target)
            return {WorldAction::Switch,action};
        // 5439F0 plays the complete player animation from +0C and pushes
        // its world camera when +10 is set. Poison Milk uses this queue.
        std::uint8_t animationCamera=0;
        if(type==0x10000024&&table==NativeProfile::Address(image,0x324F28)&&
           read(action+8,owner)&&owner==player&&read(action+0xC,target)&&target&&
           read(action+0x10,animationCamera)&&animationCamera==1)
            return {WorldAction::Scripted,action};
        // 542D20 queues Poison_Container, used by the borscht pot in C02-1.
        // Its timed markers put the bottle in the left hand and remove it.
        // The job owns both arms even though the camera stack stays in mode 1.
        std::uint32_t phase=0,clip=0,prop=0;
        if(type==0x10000025&&table==NativeProfile::Address(image,0x324EB0)&&
           read(action+0xC,owner)&&owner==player&&read(action+0x8,phase)&&phase<=2&&
           read(action+0x10,clip)&&clip&&read(action+0x14,prop)&&prop&&read(action+0x18,target)&&target)
            return {WorldAction::Scripted,action};
        // Seafood Massacre uses the poison job that keeps the player's
        // current alignment. Delivery goes to a scene object and message
        // instead of an alignment object at +18. Both executables use 724ED8.
        std::uint32_t recipient=0;
        std::uint16_t message=0;
        if(type==0x10000025&&table==image+0x324ED8&&read(action+0xC,owner)&&owner==player&&
           read(action+8,phase)&&phase<=2&&read(action+0x10,clip)&&clip&&read(action+0x14,prop)&&prop&&
           read(action+0x18,target)&&!target&&read(action+0x1C,recipient)&&recipient&&
           read(action+0x20,message)&&message)
            return {WorldAction::Scripted,action};
        // The same native job animates packing and unpacking a sniper.
        if(type==0x10000014u&&table==NativeProfile::Address(image,0x32460C)&&
           read(action+0x10,owner)&&owner==player&&read(action+0x14,clip)&&clip)
            return {WorldAction::Scripted,action};
        std::uint8_t paired=0;
        if((type==0x10000017u||type==0x10000026u)&&NativeMelee::AuthoredToolAction(image,table,type)&&
           read(action+8,owner)&&owner==player&&read(action+0xC,target)&&target&&target!=player&&
           read(action+0x31,paired)&&paired==1)
            return {WorldAction::Finisher,action,target};
        // The original syringe trigger takes 530390 -> 53C4F0. Its +24
        // confirms 53C720 attached to a real NPC and pushed the camera.
        if(type==0x1000000Du){
            const auto injection=CaptureInjection(image,player,action,read);
            if(injection.kind!=WorldAction::None)return injection;
        }
    }
    // The garrote job completes as soon as it starts the paired clip in
    // modifier 0B. 54C2C0 stores the validated victim independently of the
    // clip. Empty swings never start this modifier with a victim.
    NativeMelee::Animation wire;
    std::uint32_t variant=0;
    if(NativeMelee::CaptureSwingModifier(image,player,read,wire)&&read(wire.action+0x23,variant)&&variant<=3&&
       read(wire.action+0x2B,target)&&target&&target!=player)
        return {WorldAction::Finisher,wire.action,target};
    // The lockpick queues a body-alignment clip before allocating the action.
    // Its completion byte is the very same +133D checked by the lock factory.
    std::uint32_t alignment=0,completion=0;
    std::uint8_t aligning=0;
    if(read(player+0x133F,target)&&target&&read(player+0x1482,alignment)&&alignment&&
       read(alignment,table)&&table==NativeProfile::Address(image,0x325240)&&read(alignment+0x1C,owner)&&owner==player&&
       read(alignment+0x5A,completion)&&completion==player+0x133D&&read(alignment+0x20,aligning)){
        std::uint8_t ready=0;
        if(aligning==1||(read(player+0x133D,ready)&&ready==1))return {WorldAction::Lockpick,target};
    }
    // Movement modifier slot 4 enters on the stock wall/window request bits
    // and owns the whole motion until its active byte and both bits clear.
    std::uint32_t vault=0,movement=0;
    std::uint8_t active=0;
    if(read(player+0xA09,vault)&&vault&&read(vault,table)&&table==NativeProfile::Address(image,0x3251B0)&&
       read(vault+0x21,owner)&&owner==player&&read(vault+0x20,active)&&
       (active==1||(read(player+0xBAE,movement)&&(movement&0x300u))))
        return {WorldAction::Vault,vault};
    const auto ladder=CaptureLadder(image,player,read);
    if(ladder.kind!=WorldAction::None)return ladder;
    const auto now=GetTickCount();
    const auto lever=CaptureScriptedLever(player,read,now);
    return lever.kind!=WorldAction::None?lever:CaptureScriptedAction(player,read,now);
}

template<class Read>bool ChangingClothes(std::uintptr_t image,std::uintptr_t player,Read read) {
    std::uint32_t manager=0,action=0,table=0,owner=0;
    // Both ChangeClothes actions own the third-person lease. The body
    // variant does not set the script's IsChangingClothes byte.
    return player&&read(player+0x22D,manager)&&manager&&read(manager,action)&&action&&
        read(action,table)&&(table==NativeProfile::Address(image,0x32442C)||table==NativeProfile::Address(image,0x324454))&&
        read(action+8,owner)&&owner==player;
}

template<class Read>bool SniperAssembly(std::uintptr_t image,std::uintptr_t player,Read read) {
    std::uint32_t manager=0,action=0,table=0,type=0,owner=0,kind=0,sequence=0,expected=0;
    unsigned char locked=0,playing=0;
    return player&&read(player+0x1409,locked)&&locked==1&&read(player+0x13F9,playing)&&playing==1&&
        read(player+0x22D,manager)&&manager&&read(manager,action)&&action&&
        read(action,table)&&table==NativeProfile::Address(image,0x32460C)&&read(action+4,type)&&type==0x10000014&&
        read(action+0x10,owner)&&owner==player&&read(action+0x1C,kind)&&kind<=1&&
        read(action+0x18,sequence)&&sequence&&read(player+(kind?0x1460:0x145C),expected)&&sequence==expected;
}
template<class Read,class Resolve>bool NightvisionController(std::uintptr_t image,std::uintptr_t component,
        std::uintptr_t entity,std::uintptr_t source,std::uintptr_t player,Read read,Resolve resolve) {
    std::uint32_t table=0,owner=0,attachment=0,playerRef=0,sourceRef=0,overlay=0,back=0;unsigned char active=0;
    return component&&read(component,table)&&table==NativeProfile::Address(image,0x320700)&&
        read(component+4,owner)&&owner==entity&&read(component+0x1C3,active)&&active==1&&
        read(component+0x1C4,sourceRef)&&sourceRef&&(overlay=static_cast<std::uint32_t>(resolve(sourceRef)))&&
        read(overlay,table)&&table==NativeProfile::Address(image,0x320A28)&&read(overlay+0x192,back)&&back==entity&&
        (source==entity||source==overlay)&&
        read(component+0x50,attachment)&&attachment&&read(attachment+0x3C,playerRef)&&
        playerRef&&resolve(playerRef)==player;
}
template<class Read,class Resolve>bool Nightvision(std::uintptr_t image,std::uintptr_t source,std::uintptr_t player,
        Read read,Resolve resolve) {
    std::uint32_t table=0,entity=0,holder=0,list=0,block=0,last=0,capacity=0,count=0,step=0;
    std::uint32_t pool=0,generations=0,objects=0;
    if(!source||!player||!read(source,table))return false;
    // The native FP source is copied before NightvisionOverlay is composed.
    // Accept either endpoint only after proving the same reciprocal native
    // controller -> NVG ZREF -> overlay+192 -> FP entity ownership chain.
    if(table==NativeProfile::Address(image,0x320A28)) {
        if(!read(source+0x192,entity)||!entity)return false;
    }else if(table==NativeProfile::Address(image,0x312608)||table==NativeProfile::Address(image,0x3207B0))entity=static_cast<std::uint32_t>(source);
    else return false;
    if(!read(entity,table)||
       (table!=NativeProfile::Address(image,0x312608)&&table!=NativeProfile::Address(image,0x3207B0))||
       !read(entity+0x10,holder)||!holder||!read(holder+8,list)||!list||
       !read(list,table)||table!=NativeProfile::Address(image,0x32C654)||!read(list+4,block)||!block||
       !read(list+8,last)||!last||!read(list+0x10,capacity)||!capacity||capacity>64||
       !read(list+0x14,count)||!count||count>64||!read(list+0x18,step)||step!=1||
       !read(NativeProfile::Address(image,0x393DD0),pool)||!pool||!read(pool+0x24,generations)||!generations||
       !read(pool+0x28,objects)||!objects)return false;
    std::array<std::uint32_t,32> seen{};unsigned visited=0;
    for(unsigned n=0;block&&n<seen.size();++n) {
        for(unsigned prior=0;prior<n;++prior)if(seen[prior]==block)return false;
        seen[n]=block;std::uint32_t used=capacity;
        if(block==last&&!read(block+8,used))return false;
        if(used>capacity||visited+used>count)return false;
        for(unsigned index=0;index<used;++index) {
            std::uint32_t handle=0,generation=0,component=0;
            if(!read(block+0x10+index*4,handle))return false;
            if(!handle)continue;
            const auto slot=handle&0x3FFFFu;
            if(!read(generations+slot*4,generation)||(generation>>18)!=(handle>>18)||
               !read(objects+slot*4,component)||!component)continue;
            if(NightvisionController(image,component,entity,source,player,read,resolve))return true;
        }
        visited+=used;
        if(block==last)return false;
        if(!read(block+4,block))return false;
    }
    return false;
}
}

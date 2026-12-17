#pragma once
#include "game/core/native_profile.hpp"
#include <cstdint>
#include <initializer_list>
#include "shared/ipc/hands_ipc.hpp"

namespace NativeMelee {
using Log=void(*)(const char*);
struct Stats {
    bool installed=false,tool=false,armed=false,held=false;
    std::uint64_t queries=0,pressedQueries=0;
    bool animationReady=false,animation=false;
    std::uint64_t animationChecks=0,animationPreserved=0;
    std::uint32_t animationKind=0;
    std::uintptr_t player=0,item=0;
};
// Routes only the original player's FireWeapon alias query in 531170. The
// original input/target/action/animation pipeline still owns each attack.
bool Install(std::uintptr_t image,Log log);
// Bracket the ORIGINAL own-player Update on its native thread. Input is the
// raw, host-filtered trigger sample, independent of suspended visual IK.
using PrepareTool=bool(*)(std::uintptr_t player,std::uintptr_t item);
void Begin(std::uintptr_t player,const Hands::TrackingFrame* raw,bool enabled,bool gameplay,std::uint32_t recenter,
           PrepareTool prepareTool=nullptr,bool walkOnly=false);
void End();
// Only an owned native close-combat action or its active native strike
// modifier may take the arm skeleton. Holding a knife/trigger is insufficient.
bool AnimationOwnsArms(std::uintptr_t player);
struct Animation {std::uint32_t action=0,kind=0;};
// Stock close-combat actions derived from53EB00. Shared53EBB0 captures the
// exact equipped item at+4B.17 is a family with tool-specific hit/recovery
// classes, not one generic swing. Knife26, syringe1E and tube2C share this ABI.
inline bool AuthoredToolAction(std::uintptr_t image,std::uint32_t table,std::uint32_t kind){
    if(kind==0x10000017u){
        for(const auto rva:{0x3247A0u,0x324820u,0x324898u,0x324910u,0x324988u,
                            0x324A00u,0x324A78u,0x324AF0u,0x324B68u,0x324BE0u,0x324C58u})
            if(table==NativeProfile::Address(image,rva))return true;
        return false;
    }
    return (kind==0x1000001Eu&&table==NativeProfile::Address(image,0x324728))||
           (kind==0x10000026u&&table==NativeProfile::Address(image,0x324CD0))||
           (kind==0x1000002Cu&&table==NativeProfile::Address(image,0x324D48));
}
template<class Read>bool CaptureQueuedAnimation(std::uintptr_t image,std::uintptr_t player,std::uintptr_t item,Read read,Animation& out){
    std::uint32_t data=0,current=0,table=0,manager=0,action=0,kind=0,owner=0;
    if(!image||!player||!item||!read(NativeProfile::Address(image,0x393E04),data)||!data||!read(data+8,current)||current!=player||
       !read(player,table)||table!=NativeProfile::Address(image,0x323D80)||!read(player+0x22D,manager)||!manager||manager==player||
       !read(manager,action)||!action||action==player||action==manager||!read(action,table)||!read(action+4,kind))return false;
    // Knife use5325C0(type8)->52F7D0->540B00 creates26, not08. Its virtual
    // hit540C90 checks CC_Knife_MeatCleaver_01 and otherwise selects Knife_Alt
    // clips through52FAD0.53EBB0 captures the real right item at+4B; +C is the
    // victim, not the owner. The queued action owns charge, hit and recovery.
    const bool authoredTool=AuthoredToolAction(image,table,kind);
    // 53ACE0/530175 is the garrote path (MSG_ACTIVATEPIANOWIRE), not a knife
    // swing. It also owns the actor at+8 and keeps the victim separately at+C.
    const bool swing=authoredTool||(table==NativeProfile::Address(image,0x324400)&&kind==0x10000008);
    // Other verified constructors/call sites:53C150/52F165,53C4F0/5303EB,
    // 53D2A0/5304B6. Kind0F is lockpicking;11 is explosive activation.
    const bool known=swing||(table==NativeProfile::Address(image,0x3244C8)&&kind==0x1000000C)||
        (table==NativeProfile::Address(image,0x3244F0)&&kind==0x1000000D)||(table==NativeProfile::Address(image,0x324568)&&kind==0x10000010);
    const unsigned ownerOffset=swing?0x8:0xC;
    const unsigned itemOffset=authoredTool?0x4B:0x14;
    std::uint32_t attackItem=0;
    if(!known||!read(action+ownerOffset,owner)||owner!=player||
       ((authoredTool||kind==0x1000000D)&&(!read(action+itemOffset,attackItem)||attackItem!=item)))return false;
    std::uint32_t againData=0,againPlayer=0,againManager=0,againAction=0,againTable=0,againKind=0,againOwner=0,againItem=0;
    if(!read(NativeProfile::Address(image,0x393E04),againData)||againData!=data||!read(data+8,againPlayer)||againPlayer!=player||
       !read(player+0x22D,againManager)||againManager!=manager||!read(manager,againAction)||againAction!=action||
       !read(action,againTable)||againTable!=table||!read(action+4,againKind)||againKind!=kind||
       !read(action+ownerOffset,againOwner)||againOwner!=owner||
       ((authoredTool||kind==0x1000000D)&&(!read(action+itemOffset,againItem)||againItem!=attackItem)))return false;
    out={action,kind};return true;
}
template<class Read>bool CaptureSwingModifier(std::uintptr_t image,std::uintptr_t player,Read read,Animation& out){
    // Contact transfers from53B03F/53B09E to54C2C0 and completes the queued
    // action immediately. The authored strike then belongs to native modifier
    // 0B (537AB0 -> v568/4600C0 -> player+9F9+0B*4). Watching only the queue
    // restores controller IK during the actual hit. Use the same active+20
    // predicate as54C0C0, cleared by the matching clip's native stop54C4A0.
    std::uint32_t data=0,current=0,table=0,modifier=0,owner=0,baseOwner=0,type=0,clip=0;
    unsigned char active=0;
    if(!image||!player||!read(NativeProfile::Address(image,0x393E04),data)||!data||!read(data+8,current)||current!=player||
       !read(player,table)||table!=NativeProfile::Address(image,0x323D80)||!read(player+0xA25,modifier)||!modifier||modifier==player||
       !read(modifier,table)||table!=NativeProfile::Address(image,0x3253C0)||!read(modifier+0x20,active)||active!=1||
       !read(modifier+4,owner)||owner!=player||!read(modifier+0x1C,baseOwner)||baseOwner!=player||
       !read(modifier+0x27,owner)||owner!=player||!read(modifier+0x10,type)||type!=0xB||
       !read(modifier+0x2F,clip)||!clip)return false;
    std::uint32_t againData=0,againPlayer=0,againModifier=0,againTable=0,againOwner=0,againType=0,againClip=0;
    unsigned char againActive=0;
    if(!read(NativeProfile::Address(image,0x393E04),againData)||againData!=data||!read(data+8,againPlayer)||againPlayer!=player||
       !read(player+0xA25,againModifier)||againModifier!=modifier||!read(modifier,againTable)||againTable!=table||
       !read(modifier+0x20,againActive)||againActive!=active||!read(modifier+0x27,againOwner)||againOwner!=player||
       !read(modifier+0x10,againType)||againType!=type||!read(modifier+0x2F,againClip)||againClip!=clip)return false;
    out={modifier,type};return true;
}
template<class Read>bool CaptureAnimation(std::uintptr_t image,std::uintptr_t player,std::uintptr_t item,Read read,Animation& out){
    return item&&(CaptureQueuedAnimation(image,player,item,read,out)||CaptureSwingModifier(image,player,read,out));
}
Stats Snapshot();
}

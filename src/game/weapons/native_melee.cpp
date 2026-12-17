#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "MinHook.h"
#include "native_melee.hpp"
#include "native_weapon_math.hpp"
#include <cstring>
#include <initializer_list>

static_assert(sizeof(void*)==4,"Contracts native melee input requires x86");
namespace {
std::uintptr_t image=0;
bool installed=false;
bool animationReady=false;
using ResolveFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using InputFn=bool(__thiscall*)(void*,void*,std::uintptr_t);
InputFn originalInput=nullptr;
using SwingFn=bool(__thiscall*)(void*);
SwingFn originalSwing=nullptr;
std::uintptr_t swingCaller=0;
SRWLOCK statsLock=SRWLOCK_INIT;
NativeMelee::Stats stats;
struct Route {std::uintptr_t manager=0,alias=0,run=0,runToggle=0;bool overrideInput=false,held=false;};
thread_local Route route;
struct Intent {
    std::uintptr_t player=0,item=0;
    std::uint32_t recenter=0,tick=0;
    bool armed=false;
} intent;
thread_local std::uintptr_t vrPlayer=0;
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes){ return bytes<=48&&NativeProfile::Match(image,rva,expected,bytes); }
std::uintptr_t Resolve(std::uint32_t reference){
    const auto database=reference?NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);}):0;
    return database?
        reinterpret_cast<ResolveFn>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference):0;
}
bool ToolName(const char (&name)[64]){
    std::size_t length=0;while(length<sizeof(name)&&name[length])++length;
    if(length==sizeof(name))return false;
    // Exact native templates dispatched by 531AD0 and the stock knife path.
    // The linked mission remote uses the same stock FireWeapon alias.
    for(const char* allowed:{"CC_FiberWire_01","CC_Fiberwire_01","CC_Syringe_01","CC_MeatHook_01",
            "CC_FirePoker_01","CC_CueStick_01","CC_Shovel_01","CC_Sword_Chinese_01",
            "CC_CardboardTube_01","CC_StunGun_01","CC_BoltGun_01","BombRemoteControl"})
        if(!std::strcmp(name,allowed))return true;
    if(length<=9||std::memcmp(name,"CC_Knife_",9))return false;
    for(std::size_t i=9;i<length;++i)if(!((name[i]>='a'&&name[i]<='z')||(name[i]>='A'&&name[i]<='Z')||
        (name[i]>='0'&&name[i]<='9')||name[i]=='_'))return false;
    return true;
}
std::uintptr_t RightHandItem(std::uintptr_t player){
    const auto hand=player+0x3AC;
    std::uintptr_t table=0;
    std::uint32_t bone=0,reference=0,owner=0;unsigned char active=0;
    if(!Read(hand,table)||table!=NativeProfile::Address(image,0x319178)||!Read(hand+0x56,bone)||bone!=21u||
       !Read(hand+0x55,active)||!active||!Read(hand+0x51,reference))return 0;
    const auto item=Resolve(reference);
    return item&&Read(item+0x50,owner)&&Resolve(owner)==player?item:0;
}
std::uintptr_t ToolItem(std::uintptr_t item,bool* nativeUse=nullptr){
    std::uintptr_t table=0,typeMethod=0,name=0;std::uint32_t typeReference=0;
    char text[64]{};
    if(!item||!Read(item,table)||
       table<NativeProfile::Address(image,0x300000)||table>=NativeProfile::Address(image,0x390000)||!Read(table+0x1F8,typeMethod)||typeMethod!=NativeProfile::Address(image,0x74220)||
       !Read(item+0x4C,typeReference))return 0;
    const auto type=Resolve(typeReference);
    if(!type||!Read(type+4,name)||!name||!Read(name,text)||!ToolName(text))return 0;
    if(nativeUse)*nativeUse=!std::strcmp(text,"BombRemoteControl")||
        !std::strcmp(text,"CC_FiberWire_01")||!std::strcmp(text,"CC_Fiberwire_01")||
        !std::strcmp(text,"CC_Syringe_01")||swingCaller;
    return item;
}
std::uintptr_t Tool(std::uintptr_t player){
    return ToolItem(RightHandItem(player));
}
bool Current(std::uintptr_t player,std::uintptr_t& manager,std::uintptr_t& alias){
    std::uintptr_t data=0,current=0,table=0,engine=0,inputMethod=0;
    return player&&Read(NativeProfile::Address(image,0x393E04),data)&&data&&Read(data+8,current)&&current==player&&
        Read(player,table)&&table==NativeProfile::Address(image,0x323D80)&&Read(player+0xD49,alias)&&alias&&
        Read(NativeProfile::Address(image,0x393DDC),engine)&&engine&&Read(engine+0x1711,manager)&&manager&&
        Read(manager,table)&&Read(table+0x2C,inputMethod)&&inputMethod==NativeProfile::Address(image,0x91D0);
}
bool VerifiedToolActions(){
    // Retail factories and derived constructors all retain the53EB00 owner
    // layout and53EBB0 item capture. Keep exact class/type/call validation;
    // no unrelated action with the same broad17 ID may take tracked arms.
    struct Entry {std::uint32_t constructor,table,kind,factoryKind;bool sixArguments;};
    const Entry entries[]={
        {0x13E9A0,0x324728,0x1000001E,0x12F795,false},
        {0x13FA50,0x324820,0x10000017,0,false},
        {0x13FB20,0x324898,0x10000017,0x12F6F8,false},
        {0x13FCB0,0x324910,0x10000017,0,false},
        {0x13FD90,0x324988,0x10000017,0x12F9FB,false},
        {0x140010,0x324A00,0x10000017,0x12FD28,false},
        {0x1401A0,0x324A78,0x10000017,0x12FE85,false},
        {0x140330,0x324AF0,0x10000017,0x12FC62,false},
        {0x140530,0x324B68,0x10000017,0x12FDE2,false},
        {0x1406A0,0x324BE0,0x10000017,0x12FF43,true},
        {0x140950,0x324C58,0x10000017,0x12FA9B,false},
        {0x140B00,0x324CD0,0x10000026,0x12F853,true},
        {0x140E00,0x324D48,0x1000002C,0x12F933,true},
    };
    for(const auto& entry:entries){
        unsigned char call[5]{},store[6]{};std::int32_t displacement=0;std::uintptr_t initialize=0;
        if(!Read(NativeProfile::Address(image,entry.constructor+0x1E),call)||call[0]!=0xE8)return false;
        std::memcpy(&displacement,call+1,4);
        if(NativeProfile::Address(image,entry.constructor+0x23)+displacement!=NativeProfile::Address(image,0x13EB00)||
           !Read(NativeProfile::Address(image,entry.constructor+(entry.sixArguments?0x2A:0x23)),store)||store[0]!=0xC7||store[1]!=6)return false;
        std::uint32_t table=0;std::memcpy(&table,store+2,4);
        if(table!=NativeProfile::Address(image,entry.table)||!Read(NativeProfile::Address(image,entry.table+8),initialize)||initialize!=NativeProfile::Address(image,0x13EBB0))return false;
        if(entry.factoryKind){
            unsigned char site[12]{};std::uint32_t kind=0;
            if(!Read(NativeProfile::Address(image,entry.factoryKind),site)||site[0]!=0x68||site[5]!=0x8B||site[6]!=0xC8||site[7]!=0xE8)return false;
            std::memcpy(&kind,site+1,4);std::memcpy(&displacement,site+8,4);
            if(kind!=entry.kind||NativeProfile::Address(image,entry.factoryKind+12)+displacement!=NativeProfile::Address(image,entry.constructor))return false;
        }
    }
    return true;
}
bool __fastcall PlainSwingHook(void* action,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    std::uintptr_t owner=0;
    if(vrPlayer&&caller==swingCaller&&Read(reinterpret_cast<std::uintptr_t>(action)+8,owner)&&owner==vrPlayer)
        return false;
    return originalSwing(action);
}
bool InstallPlainSwingGate(){
    // The stock shared action has already tried the paired target path at
    // this call. Returning false takes its own "no attack" cleanup exit.
    constexpr unsigned char gate[]={0x8B,0x16,0x8B,0xCE,0xFF,0x52,0x38,0x84,0xC0,0x75,0x0A,
        0x5F,0x5E,0x5D,0x81,0xC4,0xAC,0,0,0,0xC3};
    constexpr unsigned char plain[]={0xB0,1,0xC3,0x90,0x90};
    const auto table=NativeProfile::Address(image,0x324CD0);
    std::uintptr_t start=0,method=0;
    if(!Read(table+0x10,start)||!Read(table+0x38,method)||method!=NativeProfile::Address(image,0x13E9F0)||
       !Match(0x13E9F0,plain,sizeof(plain)))return false;
    unsigned char code[0x44E]{};
    if(start<image+0x1000||start>=image+0x300000||!Read(start,code))return false;
    std::uintptr_t caller=0;
    for(unsigned i=0;i+sizeof(gate)<=sizeof(code);++i){
        if(std::memcmp(code+i,gate,sizeof(gate)))continue;
        if(caller)return false;
        caller=start+i+7;
    }
    if(!caller)return false;
    auto* target=reinterpret_cast<void*>(method);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&PlainSwingHook),reinterpret_cast<void**>(&originalSwing))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    swingCaller=caller;return true;
}
bool __fastcall InputHook(void* manager,void*,void* alias,std::uintptr_t context){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto button=reinterpret_cast<std::uintptr_t>(alias);
    if(route.manager==reinterpret_cast<std::uintptr_t>(manager)&&button&&
       (button==route.run||button==route.runToggle))return false;
    if(route.overrideInput&&caller==NativeProfile::Address(image,0x13119D)&&route.manager==reinterpret_cast<std::uintptr_t>(manager)&&
       route.alias==reinterpret_cast<std::uintptr_t>(alias)){
        AcquireSRWLockExclusive(&statsLock);++stats.queries;if(route.held)++stats.pressedQueries;ReleaseSRWLockExclusive(&statsLock);
        return route.held;
    }
    // GetState uses its ORIGINAL caller when context==0. Calling its
    // trampoline without forwarding that caller changes alias activation.
    return originalInput(manager,alias,context?context:caller);
}
}
namespace NativeMelee {
bool Install(std::uintptr_t executable,Log log){
    if(installed)return true;image=executable;
    const unsigned char baseAction[]={0x8B,0xC1,0x8B,0x4C,0x24,4,0x89,0x48,4,0xC7,0,0xC0,0x4D,0x72,0};
    const unsigned char swingOwner[]={0x89,0x4E,8};
    const unsigned char swingTable[]={0xC7,6,0,0x44,0x72,0};
    const unsigned char swingKind[]={0x56,0x68,8,0,0,0x10,0x8B,0xC8,0xE8,0x66,0xAB,0,0};
    const unsigned char knifeKind[]={0x56,0x68,0x26,0,0,0x10,0x8B,0xC8,0xE8,0xA1,0x12,1,0};
    const unsigned char knifeTable[]={0xC7,6,0xD0,0x4C,0x72,0};
    const unsigned char knifeOwner[]={0x89,0x4E,8};
    const unsigned char knifeItem[]={0x89,0x46,0x4B};
    const unsigned char simpleOwner[]={0x89,0x56,0x0C};
    const unsigned char simpleTable[]={0xC7,6,0xC8,0x44,0x72,0};
    const unsigned char simpleKind[]={0x56,0x68,0x0C,0,0,0x10,0x8B,0xC8,0xE8,0xE6,0xCF,0,0};
    const unsigned char chargedItem[]={0x89,0x46,0x14};
    const unsigned char chargedTable[]={0xC7,6,0xF0,0x44,0x72,0};
    const unsigned char chargedKind[]={0x56,0x68,0x0D,0,0,0x10,0x8B,0xC8,0xE8,0,0xC1,0,0};
    const unsigned char combatTable[]={0xC7,6,0x68,0x45,0x72,0};
    const unsigned char combatKind[]={0x56,0x68,0x10,0,0,0x10,0x8B,0xCF,0xE8,0xE5,0xCD,0,0};
    const unsigned char modifierSlot[]={0x8B,0x44,0x24,4,0x8B,0x84,0x81,0xF9,9,0,0,0xC2,4,0};
    const unsigned char modifierFind[]={0x8B,1,0x6A,0xB,0xFF,0x90,0x68,5,0,0,0xC3};
    const unsigned char modifierKind[]={0x6A,0xB,0x56,0x8B,0xC8,0xE8,0xF6,0x47,1,0};
    const unsigned char modifierOwner[]={0x89,0x7E,0x27};
    const unsigned char modifierTable[]={0xC7,6,0xC0,0x53,0x72,0};
    const unsigned char modifierActive[]={0x8A,0x41,0x20,0x84,0xC0,0xF,0x95,0xC0,0xC2,0xC,0};
    const unsigned char modifierStart[]={0xC6,0x41,0x20,1};
    const unsigned char modifierStop[]={0x8B,0x44,0x24,4,0x3B,0x41,0x2F,0x75,4,0xC6,0x41,0x20,0,0xC2,4,0};
    animationReady=image&&Match(0x141050,baseAction,sizeof(baseAction))&&
        Match(0x12F852,knifeKind,sizeof(knifeKind))&&Match(0x140B2A,knifeTable,sizeof(knifeTable))&&
        Match(0x13EB17,knifeOwner,sizeof(knifeOwner))&&Match(0x13EBE7,knifeItem,sizeof(knifeItem))&&
        Match(0x13ACF9,swingOwner,sizeof(swingOwner))&&Match(0x13AD1E,swingTable,sizeof(swingTable))&&Match(0x13016D,swingKind,sizeof(swingKind))&&
        Match(0x13C170,simpleOwner,sizeof(simpleOwner))&&Match(0x13C180,simpleTable,sizeof(simpleTable))&&Match(0x12F15D,simpleKind,sizeof(simpleKind))&&
        Match(0x13C509,chargedItem,sizeof(chargedItem))&&Match(0x13C511,simpleOwner,sizeof(simpleOwner))&&Match(0x13C523,chargedTable,sizeof(chargedTable))&&Match(0x1303E3,chargedKind,sizeof(chargedKind))&&
        Match(0x13D2C0,simpleOwner,sizeof(simpleOwner))&&Match(0x13D2D0,combatTable,sizeof(combatTable))&&Match(0x1304AE,combatKind,sizeof(combatKind))&&
        Match(0x600C0,modifierSlot,sizeof(modifierSlot))&&Match(0x137AB0,modifierFind,sizeof(modifierFind))&&Match(0x137850,modifierKind,sizeof(modifierKind))&&
        Match(0x14C065,modifierOwner,sizeof(modifierOwner))&&Match(0x14C075,modifierTable,sizeof(modifierTable))&&Match(0x14C0D2,modifierActive,sizeof(modifierActive))&&
        Match(0x14C2E5,modifierStart,sizeof(modifierStart))&&Match(0x14C4A0,modifierStop,sizeof(modifierStop))&&VerifiedToolActions();
    if(log)log(animationReady?"Owned native close-combat actions and their active strike modifier retain original arm animation; idle tools remain tracked.":"Native close-combat animation signatures differ; arm tracking policy retained.");
    const unsigned char input[]={0x55,0x8B,0xEC,0x56,0x8B,0xF1,0x8B,0x4D,8,0x32,0xC0,0x85,0xC9,0x57,0x74,0x6F};
    const unsigned char query[]={0x8B,0x86,0x49,0x0D,0,0,0x8B,0x11,0x57,0x33,0xDB,0x53,0x50,0xFF,0x52,0x2C,
        0x8A,0x8E,0x83,0x13,0,0};
    const unsigned char type[]={0x8B,0x41,0x4C,0x8B,0x0D,0xDC,0x3D,0x79,0,0x8B,0x89,0xA5,0,0,0};
    const unsigned char resolve[]={0x8B,0x49,4,0xE9,0xC8,0x5B,0,0};
    if(!image||!Match(0x91D0,input,sizeof(input))||!Match(0x13118D,query,sizeof(query))||
       !Match(0x74220,type,sizeof(type))||!Match(0x299A0,resolve,sizeof(resolve))){
        if(log)log("Native melee input signatures differ; ordinary native input retained.");return false;
    }
    auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x91D0));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&InputHook),reinterpret_cast<void**>(&originalInput))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    const bool paired=InstallPlainSwingGate();
    installed=true;
    if(log)log(paired?"Right VR trigger routes contextual tool actions and blocks unpaired native swings.":
        "Right VR trigger routes the native wire, syringe and mission remote actions.");
    return true;
}
void Begin(std::uintptr_t player,const Hands::TrackingFrame* raw,bool enabled,bool gameplay,std::uint32_t recenter,
           PrepareTool prepareTool,bool walkOnly){
    route={};vrPlayer=0;std::uintptr_t manager=0,alias=0;
    if(!installed||(!enabled&&!walkOnly)||!Current(player,manager,alias)){intent={};return;}
    route.manager=manager;
    if(gameplay&&walkOnly){
        // Alias slots from the player's original Run / RunToggle binding
        // table (521C63 and 521C75). The movement direction stays native.
        Read(player+0xD59,route.run);Read(player+0xD5D,route.runToggle);
        // Run is a native toggle too. The game resets it at 53605C when
        // changing posture; apply the same reset while a limb is held.
        unsigned char toggle=0;
        if(Read(player+0x136E,toggle)&&toggle==1){
            constexpr unsigned char stopped=0;
            SIZE_T written=0;
            WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(player+0x136E),&stopped,sizeof(stopped),&written);
        }
    }
    if(!enabled){intent={};return;}
    vrPlayer=player;
    const auto now=GetTickCount();DWORD focus=0;GetWindowThreadProcessId(GetForegroundWindow(),&focus);
    const bool live=gameplay&&focus==GetCurrentProcessId()&&raw&&raw->present&&raw->mounted&&Hands::Fresh(raw->head,now);
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto right=RightHandItem(player);
    std::uint32_t projectile=0;
    const bool firearm=NativeWeaponMath::WeaponClass(right,read)&&Read(right+0xA0,projectile)&&projectile;
    route.alias=alias;route.overrideInput=!firearm;

    bool nativeUse=false,held=false;
    const auto tool=ToolItem(right,&nativeUse);
    if(!tool||!nativeUse)intent={};
    else{
        if(intent.player!=player||intent.item!=tool||intent.recenter!=recenter||now-intent.tick>100)
            intent={player,tool,recenter,now,false};
        intent.tick=now;
        if(!live||!raw->hands[1].inputValid||!Hands::Fresh(raw->hands[1].pose,now)||
           !NativeWeaponMath::ValidTrigger(raw->hands[1].trigger))intent.armed=false;
        else if(raw->hands[1].trigger<=.25f)intent.armed=true;
        else if(intent.armed&&NativeWeaponMath::TriggerHeld(raw->hands[1].trigger)&&
                (!prepareTool||prepareTool(player,tool)))held=true;
    }
    if(held){route.overrideInput=true;route.held=true;}
    AcquireSRWLockExclusive(&statsLock);stats.tool=tool&&nativeUse;stats.player=player;stats.item=stats.tool?tool:0;
    stats.armed=intent.armed;stats.held=held;ReleaseSRWLockExclusive(&statsLock);
}
void End(){route={};vrPlayer=0;}
bool AnimationOwnsArms(std::uintptr_t player){
    Animation animation{};const auto item=animationReady?Tool(player):0;
    const bool own=item&&CaptureAnimation(image,player,item,[](std::uintptr_t at,auto& value){return Read(at,value);},animation)&&Tool(player)==item;
    AcquireSRWLockExclusive(&statsLock);++stats.animationChecks;stats.animation=own;stats.animationKind=own?animation.kind:0;
    if(own)++stats.animationPreserved;ReleaseSRWLockExclusive(&statsLock);return own;
}
Stats Snapshot(){AcquireSRWLockShared(&statsLock);auto out=stats;ReleaseSRWLockShared(&statsLock);out.installed=installed;out.animationReady=animationReady;return out;}
}

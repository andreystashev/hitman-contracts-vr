// Production input hook + real x86 thiscall/caller thunks, private fixture only.
// No game process, injected input, attacks, targets, ammunition or named IPC.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <limits>
namespace Fixture {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
DWORD now=100,focus=0;
std::uintptr_t watchedAddress=0;std::uint32_t replacement=0;unsigned watchedReads=0;
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T bytes,SIZE_T* got){
    const auto key=reinterpret_cast<std::uintptr_t>(at);auto it=memory.upper_bound(key);
    if(it==memory.begin()){if(got)*got=0;return FALSE;}--it;const auto offset=key-it->first;
    if(offset>it->second.size()||bytes>it->second.size()-offset){if(got)*got=0;return FALSE;}
    std::memcpy(out,it->second.data()+offset,bytes);
    if(watchedAddress==key&&bytes==sizeof(replacement)&&++watchedReads==2)std::memcpy(out,&replacement,sizeof(replacement));
    if(got)*got=bytes;return TRUE;
}
BOOL WINAPI Write(HANDLE,LPVOID address,LPCVOID value,SIZE_T size,SIZE_T* bytes){
    const auto* source=static_cast<const unsigned char*>(value);
    memory[reinterpret_cast<std::uintptr_t>(address)]={source,source+size};
    if(bytes)*bytes=size;
    return TRUE;
}
DWORD Tick(){return now;}
HWND Foreground(){return reinterpret_cast<HWND>(1);}
DWORD Focus(HWND,DWORD* out){*out=focus;return 1;}
}
#define ReadProcessMemory Fixture::Read
#define WriteProcessMemory Fixture::Write
#define GetTickCount Fixture::Tick
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::Focus
#include "game/weapons/native_melee.cpp"
#undef ReadProcessMemory
#undef WriteProcessMemory
#undef GetTickCount
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
constexpr std::uintptr_t Player=0x10000,Item=0x20000,Type=0x30000,Name=0x40000,Manager=0x50000,Alias=0x60000,Firearm=0xC0000;
unsigned checks=0,nativeQueries=0,preparations=0;std::uintptr_t nativeContext=0,nativeAlias=0;
void Check(bool okay,const char* label){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
std::uintptr_t __thiscall Resolve(void* db,std::uint32_t ref){if(db!=reinterpret_cast<void*>(0x80000))std::abort();return ref==1?Player:ref==2?Item:ref==3?Type:ref==4?Firearm:0;}
bool __thiscall NativeInput(void* input,void* alias,std::uintptr_t context){
    if(input!=reinterpret_cast<void*>(Manager))std::abort();++nativeQueries;
    nativeAlias=reinterpret_cast<std::uintptr_t>(alias);nativeContext=context;return true;
}
bool Prepare(std::uintptr_t player,std::uintptr_t item){++preparations;return player==Player&&item==Item;}
bool __thiscall StockSwing(void*){return true;}
void NameOf(const char* name){char value[64]{};std::strncpy(value,name,sizeof(value)-1);Put(Name,value);}
Hands::TrackingFrame raw;
void Begin(float trigger,bool game=true,std::uint32_t recenter=0){raw.hands[1].trigger=trigger;raw.head.tick=raw.hands[1].pose.tick=now;
    NativeMelee::Begin(Player,&raw,true,game,recenter);}
std::uintptr_t Stack(){std::uintptr_t out;__asm__ __volatile__("movl %%esp,%0":"=r"(out));return out;}
bool NativePoll(){const auto before=Stack();const bool out=reinterpret_cast<bool(*)()>(image+0x13118B)();
    Check(before==Stack(),"exact native FireWeapon caller and actual RET8 hook preserve caller stack");return out;}
}
int main(){using namespace Fixture;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"private native-caller fixture allocation");image=reinterpret_cast<std::uintptr_t>(allocation);installed=true;originalInput=&Fixture::NativeInput;focus=GetCurrentProcessId();
    auto* resolve=reinterpret_cast<unsigned char*>(image+0x299A0);resolve[0]=0xE9;
    auto offset=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(&Fixture::Resolve)-reinterpret_cast<std::uintptr_t>(resolve)-5);std::memcpy(resolve+1,&offset,4);
    // CALL ends at the EXACT native return address53119D; hook observes its
    // genuine machine return address, not a test-only bypass/helper argument.
    auto* code=reinterpret_cast<unsigned char*>(image+0x13118B);
    const unsigned char caller[]={0xB9,0,0,0,0,0x6A,0,0x68,0,0,0,0,0x90,0xE8,0,0,0,0,0xC3};
    std::memcpy(code,caller,sizeof(caller));std::memcpy(code+1,&Manager,4);std::memcpy(code+8,&Alias,4);
    offset=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(&InputHook)-(image+0x13119D));std::memcpy(code+14,&offset,4);
    FlushInstructionCache(GetCurrentProcess(),allocation,0x400000);
    Put(image+0x393E04,std::uintptr_t(0x70000));Put(std::uintptr_t(0x70008),Player);Put(Player,image+0x323D80);Put(Player+0xD49,Alias);
    Put(image+0x393DDC,std::uintptr_t(0x71000));Put(std::uintptr_t(0x710A5),std::uintptr_t(0x80000));Put(0x80004,0x90000u);Put(std::uintptr_t(0x72711),Manager);
    Put(Manager,std::uintptr_t(0x90000));Put(std::uintptr_t(0x9002C),image+0x91D0);
    const auto hand=Player+0x3AC;Put(hand,image+0x319178);Put(hand+0x56,21u);Put(hand+0x55,std::uint8_t(1));Put(hand+0x51,2u);
    Put(Item+0x50,1u);Put(Item,image+0x318280);Put(image+0x318280+0x1F8,image+0x74220);Put(Item+0x4C,3u);Put(Type+4,Name);
    NameOf("CC_FiberWire_01");raw.present=raw.mounted=true;raw.head.orientationValid=raw.head.positionValid=true;
    raw.hands[1].inputValid=true;raw.hands[1].pose.orientationValid=raw.hands[1].pose.positionValid=true;
    Begin(.9f);Check(!NativePoll()&&nativeQueries==0,"held trigger on tool equip cannot start a native attack before neutral");
    now=120;Begin(0);Check(!NativePoll()&&NativeMelee::Snapshot().armed,"physical neutral arms held tool without attacking");
    now=140;Begin(.9f);Check(NativePoll()&&nativeQueries==0&&NativeMelee::Snapshot().held,"filtered right trigger supplies original native FireWeapon query");
    now=160;Begin(.8f);Check(NativePoll(),"native held semantics persist for garrote/charged finishers rather than a synthetic click");
    now=180;Begin(0);Check(!NativePoll(),"physical release reaches native release-edge bookkeeping");
    NativeMelee::End();const auto before=Stack();InputFn volatile hook=reinterpret_cast<InputFn>(reinterpret_cast<std::uintptr_t>(&InputHook));
    Check(hook(reinterpret_cast<void*>(Manager),reinterpret_cast<void*>(Alias),0)&&before==Stack()&&nativeContext!=0,
        "outside own Update original query retains its actual nonzero caller context and RET8 ABI");
    Check(hook(reinterpret_cast<void*>(Manager),reinterpret_cast<void*>(Alias),0x12345678)&&nativeContext==0x12345678,
        "explicit alias context passes through unchanged");
    constexpr std::uintptr_t run=Alias+0x10,toggle=Alias+0x20;
    Put(Player+0xD59,run);Put(Player+0xD5D,toggle);Put(Player+0x136E,std::uint8_t(1));
    NativeMelee::Begin(Player,nullptr,false,true,0,nullptr,true);
    std::uint8_t wasRunning=1;
    Check(Fixture::Read(nullptr,reinterpret_cast<void*>(Player+0x136E),&wasRunning,sizeof(wasRunning),nullptr)&&!wasRunning,
        "grabbing a body clears the native persistent running state");
    Check(!hook(reinterpret_cast<void*>(Manager),reinterpret_cast<void*>(run),0)&&
          !hook(reinterpret_cast<void*>(Manager),reinterpret_cast<void*>(toggle),0)&&
           hook(reinterpret_cast<void*>(Manager),reinterpret_cast<void*>(Alias),0),
        "holding a limb disables both sprint aliases even when direct VR attacks are disabled, preserving other commands");
    NativeMelee::End();
    Check(hook(reinterpret_cast<void*>(Manager),reinterpret_cast<void*>(run),0),
        "releasing the limb restores the original sprint query");

    Begin(0);std::uintptr_t other=Alias+4;std::memcpy(code+8,&other,4);FlushInstructionCache(GetCurrentProcess(),code,sizeof(caller));
    Check(NativePoll()&&nativeAlias==other&&nativeContext==image+0x13119D,"other alias at exact caller remains native with original caller context");
    std::memcpy(code+8,&Alias,4);FlushInstructionCache(GetCurrentProcess(),code,sizeof(caller));
    now=200;Begin(1);Check(NativePoll(),"valid alias resumes normal trigger routing");
    focus=GetCurrentProcessId()+1;now=220;Begin(1);Check(!NativePoll()&&!NativeMelee::Snapshot().armed,"focus loss sends release and disarms native attack source");
    focus=GetCurrentProcessId();now=240;Begin(1);Check(!NativePoll(),"focus resume with held trigger requires fresh neutral");
    now=260;Begin(0);now=280;Begin(1);Check(NativePoll(),"neutral then fresh press restores native attack input");
    now=400;Begin(1);Check(!NativePoll(),"input update gap longer100ms disarms held attack");
    now=420;Begin(0);now=440;Begin(1,true,1);Check(!NativePoll(),"recenter invalidates a previously armed trigger");
    now=460;Begin(0,true,1);now=480;Begin(1,false,1);Check(!NativePoll(),"menu context sends native release without changing tool/inventory");
    now=500;Begin(0);raw.hands[1].pose.tick=now-101;NativeMelee::Begin(Player,&raw,true,true,0);Check(!NativePoll(),"stale hand tracking releases attack even while raw trigger is retained");
    for(const char* name:{"CC_MeatHook_01","CC_Syringe_01","CC_Knife_MeatCleaver_01","CC_Fiberwire_01","CC_StunGun_01",
            "CC_FirePoker_01","CC_CueStick_01","CC_Shovel_01","CC_Sword_Chinese_01","CC_CardboardTube_01","CC_BoltGun_01"}){
        NameOf(name);Check(Tool(Player)==Item,"actual native close-combat template accepted");}
    NameOf("BombRemoteControl");++now;Begin(0);++now;Begin(1);
    Check(Tool(Player)==Item&&NativePoll(),"the Bjarkhov remote reaches the original FireWeapon alias on a fresh right trigger");
    for(const char* name:{"Gun_Hardballer_01","Item_Binoculars_01","Item_NightVision_01","CC_Unknown_01","CC_Knife_/bad"}){
        NameOf(name);Check(!Tool(Player),"firearms optics and unverified tools cannot acquire melee input route");}
    NameOf("CC_Syringe_01");Put(Item+0x50,0u);Check(!Tool(Player),"foreign or unowned tool cannot route player trigger");Put(Item+0x50,1u);
    Put(hand+0x56,17u);Check(!Tool(Player),"wrong native hand bone rejects a stale/mistyped subobject");Put(hand+0x56,21u);
    raw.hands[1].trigger=std::numeric_limits<float>::quiet_NaN();NativeMelee::Begin(Player,&raw,true,true,0);Check(!NativePoll(),"non-finite trigger cannot start an attack");
    const auto left=Player+0x344;
    Put(left,image+0x319178);Put(left+0x56,17u);Put(left+0x55,std::uint8_t(1));Put(left+0x51,2u);
    Put(hand+0x51,0u);
    raw.hands[0]=raw.hands[1];
    const auto triggers=[&](float leftValue,float rightValue){
        ++now;raw.head.tick=now;raw.hands[0].pose.tick=raw.hands[1].pose.tick=now;
        raw.hands[0].trigger=leftValue;raw.hands[1].trigger=rightValue;
        NativeMelee::Begin(Player,&raw,true,true,0,&Fixture::Prepare);
        return NativePoll();
    };
    swingCaller=image+0x13200B;
    for(const char* name:{"CC_Knife_Kitchen_01","CC_Syringe_01","CC_FiberWire_01"}){
        NameOf(name);
        Check(!triggers(0.f,0.f)&&!triggers(1.f,0.f)&&!triggers(1.f,1.f)&&preparations==0,
              "a tool stays in the left hand on either trigger and never enters native preparation");
        Check(RightHandItem(Player)==0,"original right slot remains empty");
    }
    constexpr std::uintptr_t firearmClass=0xC1000;
    Put(Firearm+0x50,1u);Put(Firearm+0xC,firearmClass);Put(firearmClass+0x23,0x1007D2u);Put(Firearm+0xA0,1u);
    Put(hand+0x51,4u);
    const auto queriesBeforeFirearm=nativeQueries;
    Check(triggers(1.f,0.f)&&nativeQueries==queriesBeforeFirearm+1&&preparations==0&&
          RightHandItem(Player)==Firearm&&!NativeMelee::Snapshot().held,
        "a left tool leaves the right firearm, original alias, and firearm ownership available");
    Put(left+0x51,0u);Put(hand+0x51,2u);NameOf("CC_Knife_Kitchen_01");
    Check(!triggers(1.f,0.f)&&preparations==0,"left trigger cannot prepare even a tool held on the right");
    Check(triggers(1.f,1.f)&&preparations==1&&RightHandItem(Player)==Item,
        "a fresh right trigger still prepares the original right-hand tool");
    auto* plain=reinterpret_cast<unsigned char*>(image+0x132000);
    const unsigned char plainCall[]={0xB9,0,0,0,0,0xFF,0x15,0,0,0,0,0xC3};
    std::memcpy(plain,plainCall,sizeof(plainCall));
    constexpr std::uintptr_t owner=0xB0000;
    const auto fnSlot=image+0x132010;
    void* hookAddress=reinterpret_cast<void*>(&PlainSwingHook);
    std::memcpy(plain+1,&owner,4);std::memcpy(plain+7,&fnSlot,4);
    std::memcpy(reinterpret_cast<void*>(fnSlot),&hookAddress,4);
    FlushInstructionCache(GetCurrentProcess(),plain,sizeof(plainCall));
    originalSwing=&Fixture::StockSwing;
    Put(owner+8,Player);
    Check(!reinterpret_cast<bool(*)()>(plain)(),"owned unpaired fallback returns native failure before the swing starts");
    Put(owner+8,Player+4);
    Check(reinterpret_cast<bool(*)()>(plain)(),"another actor retains the unpaired fallback");
    NativeMelee::End();Put(owner+8,Player);
    Check(reinterpret_cast<bool(*)()>(plain)(),"outside VR native actors retain their own attack");
    const std::uintptr_t actionManager=0xA0000,action=0xB0000;animationReady=true;NameOf("CC_Knife_Kitchen_01");
    Put(Player+0x22D,actionManager);Put(actionManager,std::uintptr_t(0));
    Check(!NativeMelee::AnimationOwnsArms(Player),"idle held knife retains tracked arms rather than disabling IK merely because a tool is equipped");
    for(const auto identity:{std::pair<std::uint32_t,std::uint32_t>{0x324CD0,0x10000026},{0x324400,0x10000008},{0x3244C8,0x1000000C},{0x3244F0,0x1000000D},{0x324568,0x10000010},
            {0x324728,0x1000001E},{0x324820,0x10000017},{0x324898,0x10000017},{0x324910,0x10000017},{0x324988,0x10000017},
            {0x324A00,0x10000017},{0x324A78,0x10000017},{0x324AF0,0x10000017},{0x324B68,0x10000017},{0x324BE0,0x10000017},{0x324C58,0x10000017},{0x324D48,0x1000002C}}){
        Put(actionManager,action);Put(action,image+identity.first);Put(action+4,identity.second);Put(action+8,Player);
        Put(action+0xC,(identity.second==0x1000000C||identity.second==0x1000000D||identity.second==0x10000010)?Player:std::uintptr_t(0));Put(action+0x14,Item);Put(action+0x4B,Item);
        Check(NativeMelee::AnimationOwnsArms(Player)&&NativeMelee::Snapshot().animationKind==identity.second,
              "verified current owned native close-combat action authorizes original arm animation independently of trigger level");
    }
    Put(action,image+0x324CD0);Put(action+4,0x10000026u);Put(action+8,Player);Put(action+0xC,Player+4);
    NativeMelee::End();
    Check(NativeMelee::AnimationOwnsArms(Player),"knife render ownership survives input End and accepts its separate victim+C independently of trigger routing");
    Put(action+0x4B,Item+4);Check(!NativeMelee::AnimationOwnsArms(Player),"native knife action must still identify the actual equipped close-combat item captured at+4B");Put(action+0x4B,Item);
    watchedAddress=action+0x4B;watchedReads=0;replacement=static_cast<std::uint32_t>(Item+4);
    Check(!NativeMelee::AnimationOwnsArms(Player),"knife captured-item changes during coherent sampling reject stale ownership");watchedAddress=0;
    Put(action,image+0x324400);Put(action+4,0x10000008u);Put(action+8,Player);Put(action+0xC,Player+4);
    Check(NativeMelee::AnimationOwnsArms(Player),"ordinary native swing owns arms with a separate non-player victim at+C");
    Put(action+8,Player+4);Put(action+0xC,Player);
    Check(!NativeMelee::AnimationOwnsArms(Player),"being the victim of another actor's swing cannot acquire arm ownership");Put(action+8,Player);
    watchedAddress=action+8;watchedReads=0;replacement=static_cast<std::uint32_t>(Player+4);
    Check(!NativeMelee::AnimationOwnsArms(Player),"ordinary swing owner+8 is coherently rechecked before animation takeover");watchedAddress=0;
    Put(action,image+0x3244F0);Put(action+4,0x1000000Cu);
    Check(!NativeMelee::AnimationOwnsArms(Player),"mismatched exact action class/type cannot suppress tracking");Put(action+4,0x1000000Du);
    Put(action+0xC,Player+4);Check(!NativeMelee::AnimationOwnsArms(Player),"another actor's action cannot own the player's arms");Put(action+0xC,Player);
    Put(action+0x14,Item+4);Check(!NativeMelee::AnimationOwnsArms(Player),"charged attack must name the same actual held close-combat item");Put(action+0x14,Item);
    watchedAddress=actionManager;watchedReads=0;replacement=static_cast<std::uint32_t>(action+0x100);
    Check(!NativeMelee::AnimationOwnsArms(Player),"active action change between coherent ownership reads revokes animation authority");watchedAddress=0;
    Put(0x70008,Player+4);Check(!NativeMelee::AnimationOwnsArms(Player),"previous player cannot keep animation ownership after actor replacement");Put(0x70008,Player);
    NameOf("Gun_Hardballer_01");Check(!NativeMelee::AnimationOwnsArms(Player),"firearm holding cannot acquire close-combat arm authority from a stale action");NameOf("CC_Knife_Kitchen_01");
    Put(action,image+0x324518);Put(action+4,0x10000011u);
    Check(!NativeMelee::AnimationOwnsArms(Player),"native explosive activation class11 is not a melee swing even if a knife remains equipped");
    Put(action,image+0x324540);Put(action+4,0x1000000Fu);Put(action+0x10,Player);
    Check(!NativeMelee::AnimationOwnsArms(Player),"native lockpick class0F cannot masquerade as an ordinary weapon swing");
    Put(action,image+0x3244F0);Put(action+4,0x1000000Du);animationReady=false;
    Check(!NativeMelee::AnimationOwnsArms(Player),"unverified retail constructor signatures cannot authorize native arm takeover");animationReady=true;
    Put(actionManager,std::uintptr_t(0));Check(!NativeMelee::AnimationOwnsArms(Player)&&!NativeMelee::Snapshot().animation,"native action completion immediately returns the arms to tracking without a timer");
    const std::uintptr_t strike=0xC0000;
    Put(Player+0xA25,strike);Put(strike,image+0x3253C0);Put(strike+4,Player);Put(strike+0x10,0xBu);
    Put(strike+0x1C,Player);Put(strike+0x27,Player);Put(strike+0x2F,std::uint32_t(0xD0000));Put(strike+0x20,std::uint8_t(0));
    Check(!NativeMelee::AnimationOwnsArms(Player),"idle native close-combat modifier does not suppress tracked hands");
    Put(strike+0x20,std::uint8_t(1));
    Check(NativeMelee::AnimationOwnsArms(Player)&&NativeMelee::Snapshot().animationKind==0xB,
        "active owned native strike modifier preserves arms after its initiating queued action has completed");
    Put(strike+0x27,Player+4);Check(!NativeMelee::AnimationOwnsArms(Player),"foreign strike modifier cannot animate this player's arms");Put(strike+0x27,Player);
    Put(strike+4,Player+4);Check(!NativeMelee::AnimationOwnsArms(Player),"modifier's base and derived player ownership must agree");Put(strike+4,Player);
    Put(strike+0x10,0xAu);Check(!NativeMelee::AnimationOwnsArms(Player),"another native modifier type cannot masquerade as an authored close-combat strike");Put(strike+0x10,0xBu);
    watchedAddress=strike+0x2F;watchedReads=0;replacement=0xD0010;
    Check(!NativeMelee::AnimationOwnsArms(Player),"native strike clip replacement during ownership capture rejects mixed animation state");watchedAddress=0;
    watchedAddress=Player+0xA25;watchedReads=0;replacement=static_cast<std::uint32_t>(strike+0x100);
    Check(!NativeMelee::AnimationOwnsArms(Player),"native strike modifier replacement during capture rejects stale ownership");watchedAddress=0;
    NameOf("Gun_Hardballer_01");Check(!NativeMelee::AnimationOwnsArms(Player),"active stale strike modifier cannot disable firearm tracking");NameOf("CC_Knife_Kitchen_01");
    Put(strike+0x20,std::uint8_t(0));Check(!NativeMelee::AnimationOwnsArms(Player),"native matching-clip stop immediately returns the skeleton to tracking");
    Put(0x80004,0u);Check(!::Resolve(2u),"melee adapter rejects a retained player/item after the reference collection is released");
    NativeMelee::End();VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual native melee FireWeapon adapter x86: %u checks passed; no game/input/attacks.\n",checks);
}

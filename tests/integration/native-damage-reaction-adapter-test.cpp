// Executes the original retail52EB70 damage body in private memory, through
// its genuine virtual CALL52ECE8 and the production hook. No game/input/IPC.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include "game/camera/native_camera.hpp"
#include "native-damage-fixture.hpp"

namespace Fixture {
std::uintptr_t arena=0,player=0,other=0,data=0,engine=0,modifier=0;
bool requested=true,ready=true,worldAction=false;long context=VRIPC::kInputGame;
unsigned checks=0,healthNotifications=0,painCalls=0,deathCalls=0,playCalls=0,createCalls=0,enableCalls=0;
std::uintptr_t playedOwner=0,playedName=0;unsigned playedFlags=0;
HMODULE WINAPI Module(LPCWSTR){return reinterpret_cast<HMODULE>(arena);}
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
}
namespace VRBridge {bool Requested(){return Fixture::requested;}bool Ready(){return Fixture::ready;}}
namespace NativeCamera {
long InputContext(){return Fixture::context;}
bool WorldActionOwnsBody(std::uintptr_t player){return Fixture::worldAction&&player==Fixture::player;}
}
#define GetModuleHandleW Fixture::Module
#include "game/weapons/native_damage_reaction.cpp"
#undef GetModuleHandleW

namespace Fixture {
template<class T>void Put(std::uintptr_t at,T value){std::memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));}
template<class T>T Get(std::uintptr_t at){T value;std::memcpy(&value,reinterpret_cast<void*>(at),sizeof(value));return value;}
std::uintptr_t __thiscall NativePlay(void* owner,const char* name,unsigned flags){
    ++playCalls;playedOwner=reinterpret_cast<std::uintptr_t>(owner);playedName=reinterpret_cast<std::uintptr_t>(name);playedFlags=flags;return 0xA1B2C3D4;
}
void __thiscall Notify(void*,unsigned,unsigned,int){++healthNotifications;}
void __thiscall NotifyDamage(void*){}
bool __thiscall False(void*){return false;}
void* __thiscall Modifier(void*){return reinterpret_cast<void*>(modifier);}
std::uintptr_t __thiscall Pain(void*,const char*){++painCalls;return 0;}
void __thiscall Death(void*){++deathCalls;}
void __thiscall Knockdown(void*,unsigned,unsigned){++deathCalls;}
void Jump(std::uintptr_t address,std::uintptr_t target){
    Put(address,std::uint8_t(0xE9));Put(address+1,static_cast<std::int32_t>(target-address-5));
}
std::uintptr_t Stack(){std::uintptr_t value;__asm__ __volatile__("movl %%esp,%0":"=r"(value));return value;}
LONG WINAPI Fault(EXCEPTION_POINTERS* error){
    const auto& c=*error->ContextRecord;
    std::fprintf(stderr,"Private native adapter fault: EIP=%08lx imageRVA=%08lx EAX=%08lx ECX=%08lx EDX=%08lx ESP=%08lx ESI=%08lx\n",
        c.Eip,c.Eip-static_cast<DWORD>(arena),c.Eax,c.Ecx,c.Edx,c.Esp,c.Esi);
    std::fprintf(stderr,"arena=%08lx exe=%08lx checks=%u notifications=%u pain=%u death=%u play=%u\n",static_cast<DWORD>(arena),
        reinterpret_cast<DWORD>(GetModuleHandleW(nullptr)),checks,healthNotifications,painCalls,deathCalls,playCalls);return EXCEPTION_EXECUTE_HANDLER;
}
void Reset(std::uintptr_t owner=0){
    if(!owner)owner=player;std::memset(reinterpret_cast<void*>(owner),0,0x1800);
    Put(owner,arena+0x323D80);Put(owner+0x1413,1u);Put(owner+0xE1B,100.f);Put(owner+0xE1F,100.f);
    Put(owner+0x241,arena+0x35D158);Put(data+8,player);Put(engine+0x38,1000u);
    requested=ready=true;worldAction=false;context=VRIPC::kInputGame;healthNotifications=painCalls=deathCalls=playCalls=0;
}
void Damage(float amount,std::uintptr_t owner=0){
    if(!owner)owner=player;
    const auto before=Stack();reinterpret_cast<void(__thiscall*)(void*,float)>(arena+0x12EB70)(reinterpret_cast<void*>(owner),amount);
    Check(before==Stack(),"original damage function and RET8 animation hook preserve the native x86 stack");
}
void CheckNormalDamage(){
    Check(Get<float>(player+0xE1B)==90.f,"real native body still subtracts hitpoints before suppression");
    Check(healthNotifications==1&&painCalls==1&&deathCalls==0,"native damage notification and pain sound execute without a death transition");
    Check(Get<unsigned>(player+0xC06)==1000,"original512ms damage reaction cooldown is retained");
}
}
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID target,LPVOID hook,LPVOID* trampoline){
    if(reinterpret_cast<std::uintptr_t>(target)!=Fixture::arena+0x7E8D0||hook!=reinterpret_cast<void*>(&PlayHook))return MH_ERROR_UNSUPPORTED_FUNCTION;
    ++Fixture::createCalls;*trampoline=reinterpret_cast<void*>(&Fixture::NativePlay);return MH_OK;
}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){++Fixture::enableCalls;return MH_OK;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_OK;}

int main(){using namespace Fixture;
    SetUnhandledExceptionFilter(&Fault);SetErrorMode(SEM_NOGPFAULTERRORBOX);
    arena=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x800000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    Check(arena!=0,"private retail damage image allocated");player=arena+0x400000;other=arena+0x405000;
    data=arena+0x410000;engine=arena+0x420000;modifier=arena+0x430000;
    std::memcpy(reinterpret_cast<void*>(arena+0x12EB70),NativeDamageFixture::DamageBody,sizeof(NativeDamageFixture::DamageBody));
    for(const auto offset:NativeDamageFixture::DamageBodyAbsoluteOffsets){const auto at=arena+0x12EB70+offset;Put(at,Get<std::uintptr_t>(at)-0x400000+arena);}
    std::memcpy(reinterpret_cast<void*>(arena+0x1FC610),NativeDamageFixture::FloatToInteger,sizeof(NativeDamageFixture::FloatToInteger));
    Put(arena+0x393E04,data);Put(arena+0x393DDC,engine);Put(arena+0x30E420,0.f);Put(arena+0x313290,100.f);
    const unsigned char playSignature[]={0x56,0x8B,0xF1,0x8B,0x4C,0x24,8,0x8B,6,0x51,0x8B,0xCE,0xFF,0x90,0x34,1,0,0};
    const unsigned char setter[]={0x8B,0x44,0x24,4,0x89,0x81,0x41,2,0,0,0xC2,4,0};
    const unsigned char selector[]={0x8B,0x4C,0x24,4,0x0F,0xB6,0x11,0x33,0xC0,0x83,0xFA,9,0x77,0x56};
    std::memcpy(reinterpret_cast<void*>(arena+0x7E8D0),playSignature,sizeof(playSignature));
    std::memcpy(reinterpret_cast<void*>(arena+0x60820),setter,sizeof(setter));
    std::memcpy(reinterpret_cast<void*>(arena+0x12ED60),selector,sizeof(selector));
    Put(arena+0x323D80+0x144,arena+0x7E8D0);Put(arena+0x323D80+0x3F8,arena+0x60820);Put(arena+0x323D80+0x4FC,arena+0x12ED60);
    Check(!NativeDamageReaction::Install(false,nullptr)&&!createCalls,"disabled setting installs no hook");
    auto* site=reinterpret_cast<unsigned char*>(arena+0x12ECE8);const auto opcode=*site;*site=0x90;
    Check(!NativeDamageReaction::Install(true,nullptr)&&!createCalls,"changed exact native damage dispatch signature refuses installation");*site=opcode;
    Check(NativeDamageReaction::Install(true,nullptr)&&createCalls==1&&enableCalls==1,"production install validates native dispatch selector and player vtable slots");
    Jump(arena+0x7E8D0,reinterpret_cast<std::uintptr_t>(&PlayHook));
    Jump(arena+0x3FCE0,reinterpret_cast<std::uintptr_t>(&Notify));Jump(arena+0x12EA10,reinterpret_cast<std::uintptr_t>(&NotifyDamage));
    Jump(arena+0x12ED20,reinterpret_cast<std::uintptr_t>(&False));Jump(arena+0x137AB0,reinterpret_cast<std::uintptr_t>(&Modifier));
    Jump(arena+0x12E550,reinterpret_cast<std::uintptr_t>(&False));Jump(arena+0x1341F0,reinterpret_cast<std::uintptr_t>(&Death));
    Put(arena+0x323D80+0x494,reinterpret_cast<std::uintptr_t>(&Pain));Put(arena+0x323D80+0x49C,reinterpret_cast<std::uintptr_t>(&Knockdown));
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(arena),0x800000);
    Reset();Damage(10);CheckNormalDamage();Check(!playCalls&&NativeDamageReaction::Snapshot().suppressed==1,"only authored player damage flinch is omitted after genuine native damage dispatch");
    for(const auto rva:{0x35D148u,0x35D158u,0x35D168u,0x35D17Cu,0x35D18Cu,0x35D1A4u,0x35D1BCu,0x35D1D0u}){
        Reset();Put(player+0x241,arena+rva);Damage(10);CheckNormalDamage();Check(!playCalls,"all eight original body-part flinch clips are suppressed");
    }
    Reset();ready=false;Damage(10);CheckNormalDamage();Check(playCalls==1,"VR host unavailable retains the native animation");
    Reset();requested=false;Damage(10);CheckNormalDamage();Check(playCalls==1,"F9 off retains the native animation");
    Reset();context=VRIPC::kInputMenu;Damage(10);CheckNormalDamage();Check(playCalls==1,"menu/background native damage remains outside VR game filter");
    Reset();Put(player+0x1413,3u);Damage(10);CheckNormalDamage();Check(playCalls==1,"non-first-person native camera mode remains authored");
    Reset();Put(player+0x1413,3u);worldAction=true;Damage(10);CheckNormalDamage();
    Check(!playCalls,"a verified world action suppresses its hit flinch even with the third-person camera mode pushed");
    Reset();Put(player+0x241,arena+0x35EC80);Damage(10);CheckNormalDamage();Check(playCalls==1,"death poison and unverified clips never match the flinch whitelist");
    Reset(other);Damage(10,other);Check(Get<float>(other+0xE1B)==90.f&&playCalls==1,"another actor at the exact caller retains damage and its reaction");
    Reset();Put(data+8,other);Damage(10);CheckNormalDamage();Check(playCalls==1,"stale replaced current player cannot suppress another actor's response");
    Reset();Damage(110);Check(Get<float>(player+0xE1B)==-10.f&&healthNotifications==1&&deathCalls==1&&!painCalls&&!playCalls,"real fatal damage follows original death branch before animation hook");
    Reset();Put(player+0xBAE,0x400u);Damage(110);Check(deathCalls==1&&!playCalls,"native alternative fatal/knockdown branch remains intact");
    Reset();Put(player+0xE59,std::uint8_t(1));Damage(10);Check(Get<float>(player+0xE1B)==100.f&&!healthNotifications&&!playCalls,"already dead actor preserves native early return");
    Reset();Put(player+0xC06,999u);Damage(10);Check(Get<float>(player+0xE1B)==90.f&&painCalls==1&&!playCalls&&Get<unsigned>(player+0xC06)==999,"native cooldown can skip animation without suppressing hitpoints or sound");
    Reset();Play volatile hook=reinterpret_cast<Play>(reinterpret_cast<std::uintptr_t>(&PlayHook));const auto before=Stack();
    Check(hook(reinterpret_cast<void*>(player),reinterpret_cast<char*>(arena+0x35D158),1)==0xA1B2C3D4&&Stack()==before&&playCalls==1,"same hit clip from any other caller retains return value flags and RET8 ABI");
    Check(playedOwner==player&&playedName==arena+0x35D158&&playedFlags==1,"original actor name and flags forwarded unchanged outside exact damage caller");
    const auto stats=NativeDamageReaction::Snapshot();Check(stats.installed&&stats.suppressed>=9&&stats.passthrough>=7,"diagnostic counters distinguish verified suppression and guarded passthrough");
    VirtualFree(reinterpret_cast<void*>(arena),0,MEM_RELEASE);
    std::printf("Actual native player damage adapter x86: %u checks passed; health/death/pain/cooldown retained, only flinch playback omitted; no game/input.\n",checks);
}

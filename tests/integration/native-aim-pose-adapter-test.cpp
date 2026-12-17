// Production descriptor callbacks and mid-function x86 ABI, private memory only.
// Replays the retail virtual call/TEST/JZ at6AC964 and the7-byte post boundary;
// no game process, headset, input, or external memory writes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstddef>
#include "game/character/native_hands.hpp"
#include "game/camera/native_camera.hpp"
#include "game/weapons/native_scope.hpp"
#include "game/weapons/native_melee.hpp"
#include "game/core/vr_bridge.hpp"
namespace Fixture {
constexpr unsigned Count=18;
unsigned checks=0;DWORD now=1000;LONG recenter=3;
bool requested=true,ready=true,tracking=true,action=false,cinematic=false,assembly=false,scope=false,melee=false;
long context=VRIPC::kInputGame;
std::uintptr_t arena=0,player=0,modifier=0,geometry=0,resources=0,descriptors=0,clip=0,source=0;
NativeHands::VisualTargets visual;Hands::TrackingFrame raw;
bool missingClip=false,higherPriority=false,changeReference=false;
unsigned getterCalls=0,aimCalls=0,priorityCalls=0;
DWORD Tick(){return now;}
BOOL WINAPI Read(HANDLE process,LPCVOID at,LPVOID out,SIZE_T bytes,SIZE_T* got){
    const auto okay=ReadProcessMemory(process,at,out,bytes,got);
    // Real native sites may retain live X87/XMM state across these callbacks.
    // Deliberately exercise both in an otherwise ordinary read-only leaf.
    __asm__ __volatile__("pxor %%xmm0,%%xmm0\n\tpxor %%xmm5,%%xmm5\n\tfninit":::"xmm0","xmm5");
    return okay;
}
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
}
namespace NativeHands {
bool GetVisualTargets(VisualTargets& out){if(!Fixture::tracking)return false;out=Fixture::visual;return true;}
bool GetVisualTracking(Hands::TrackingFrame& out){if(!Fixture::tracking)return false;out=Fixture::raw;return true;}
}
namespace NativeCamera {
long InputContext(){return Fixture::context;}
bool ActionViewActive(){return Fixture::action;}
bool CinematicActive(){return Fixture::cinematic;}
bool AssemblyViewActive(){return Fixture::assembly;}
}
namespace NativeScope {bool PanelActive(){return Fixture::scope;}}
namespace NativeMelee {bool AnimationOwnsArms(std::uintptr_t){return Fixture::melee;}}
namespace VRBridge {
bool Requested(){return Fixture::requested;}
bool Ready(){return Fixture::ready;}
long RecenterAck(){return Fixture::recenter;}
}
#define ReadProcessMemory Fixture::Read
#define GetTickCount Fixture::Tick
#include "game/weapons/native_aim_pose.cpp"
#undef ReadProcessMemory
#undef GetTickCount
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_QueueEnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_ApplyQueued(){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
using NativeAimPoseChannels::Descriptor;
using NativeAimPoseChannels::Definition;
std::array<Descriptor,Count> baseline,aimed;
template<class T>void Put(std::uintptr_t at,const T& value){std::memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));}
template<class T>T Get(std::uintptr_t at){T out;std::memcpy(&out,reinterpret_cast<void*>(at),sizeof(out));return out;}
std::uintptr_t __thiscall Getter(void* owner){if(reinterpret_cast<std::uintptr_t>(owner)!=player)std::abort();++getterCalls;return missingClip?0:clip;}
void __cdecl ApplyAim(Descriptor* out){
    ++aimCalls;std::memcpy(out,aimed.data(),sizeof(aimed));
    if(changeReference)Put(player+0x3AC+0x51,9u);
}
void __cdecl ApplyPriority(Descriptor* out){if(higherPriority){++priorityCalls;out[5].bytes[0]=0xF1;}}
void FillDescriptors(){
    for(unsigned bone=0;bone<Count;++bone)for(unsigned byte=0;byte<sizeof(Descriptor);++byte){
        baseline[bone].bytes[byte]=static_cast<unsigned char>(bone*11+byte);
        aimed[bone].bytes[byte]=static_cast<unsigned char>(0xC0+bone*3+byte);
    }
    std::memcpy(reinterpret_cast<void*>(descriptors),baseline.data(),sizeof(baseline));
}
void Reset(){
    requested=ready=tracking=true;action=cinematic=assembly=scope=melee=false;context=VRIPC::kInputGame;
    missingClip=higherPriority=changeReference=false;recenter=3;now=1000;
    getterCalls=aimCalls=priorityCalls=0;
    Put(arena+0x393E04,arena+0x506000);Put(arena+0x506008,player);
    Put(player,arena+0x323D80);Put(player+8,geometry);Put(player+0x5C,source);Put(player+0x74,modifier);Put(player+0x1413,1u);Put(player+0x22D,0u);
    Put(geometry+0x68,0x400u);Put(modifier+0xD,Count);Put(modifier+0x61,0u);
    Put(player+0x3AC,arena+0x319178);Put(player+0x3AC+0x55,static_cast<unsigned char>(1));
    Put(player+0x3AC+0x56,21u);Put(player+0x3AC+0x51,7u);
    Put(arena+0x393DDC,arena+0x508000);Put(arena+0x508000+0x34,123u);
    Put(arena+0x508000+0x18AE,arena+0x50A000);Put(arena+0x50A020,resources);
    Put(resources+0x488,0x1000u);Put(resources+0x48C,0x2000u);
    std::array<Definition,Count> definitions{};
    const char* names[]={"GROUND","PELVIS","SPINE","SPINE_1","NECK","HEAD",
        "LEFT_CLAVICLE","LEFT_UPPER_ARM","LEFT_FOREARM","LEFT_HAND","LEFT_FINGER_0",
        "RIGHT_CLAVICLE","RIGHT_UPPER_ARM","RIGHT_FOREARM","RIGHT_HAND","RIGHT_FINGER_0","LEFT_EYE","RIGHT_EYE"};
    const unsigned parents[]={~0u,0,1,2,3,4,4,6,7,8,9,4,11,12,13,14,5,5};
    for(unsigned n=0;n<Count;++n){definitions[n].parent=parents[n];std::strcpy(definitions[n].name,names[n]);}
    std::memcpy(reinterpret_cast<void*>(resources+0x1000),definitions.data(),sizeof(definitions));
    std::array<unsigned char,0x60> lookup;lookup.fill(0xFF);
    lookup[0x17]=5;lookup[0x16]=4;lookup[0xE]=6;lookup[0xF]=7;lookup[0x10]=8;lookup[0x11]=9;
    lookup[0x12]=11;lookup[0x13]=12;lookup[0x14]=13;lookup[0x15]=14;lookup[0x48]=16;lookup[0x46]=17;
    std::memcpy(reinterpret_cast<void*>(resources+0x2000),lookup.data(),lookup.size());
    visual={};visual.player=player;visual.tick=now;visual.active[1]=true;
    raw={};raw.present=raw.mounted=true;raw.head.orientationValid=raw.head.positionValid=true;raw.head.tick=now;
    raw.hands[1].pose=raw.head;raw.hands[1].inputValid=true;
    FillDescriptors();
}
struct Frame {
    std::array<std::uint32_t,0x100/4> words{};
    std::array<std::uint32_t,9> saved{};
    explicit Frame(std::uintptr_t buffer){
        const auto at=reinterpret_cast<std::uintptr_t>(words.data());saved[3]=static_cast<std::uint32_t>(at-4);
        Put(at+0xE4,player);Put(at+0x1C,modifier);Put(at+0xE0,buffer);Put(at+0x50,clip);
        Put(at+0xD4,source);Put(at+0xD8,resources+0x2000);
    }
};
bool Arm(unsigned bone){return bone>=6&&bone<=15;}
void CheckPose(bool restored,const char* message){
    const auto* actual=reinterpret_cast<const Descriptor*>(descriptors);
    for(unsigned bone=0;bone<Count;++bone){
        const auto& expected=restored&&!Arm(bone)?baseline[bone]:aimed[bone];
        Check(!std::memcmp(actual+bone,&expected,sizeof(Descriptor)),message);
    }
}
void DirectPass(bool restored){
    Frame frame(descriptors);NativeAimPoseBefore(frame.saved.data());ApplyAim(reinterpret_cast<Descriptor*>(descriptors));
    NativeAimPoseAfter(frame.saved.data());CheckPose(restored,"actual production callbacks preserve exact body or native arm/finger descriptor bytes");
}
struct alignas(16) Cpu {std::uint32_t regs[8]{},flags=0;alignas(16) unsigned char fx[512]{};};
Cpu expectedBefore,observedBefore,expectedAfter,observedAfter;
alignas(16) const std::uint32_t XmmSeed[4]={0x12345678,0xABCDEF01,0x99887766,0x0F1E2D3C};
struct Code {
    unsigned char* memory;std::vector<unsigned char> bytes;
    explicit Code(unsigned char* out):memory(out){}
    std::size_t At()const{return bytes.size();}
    void B(std::initializer_list<unsigned char> value){bytes.insert(bytes.end(),value);}
    void D(std::uintptr_t value){const auto v=static_cast<std::uint32_t>(value);for(unsigned n=0;n<4;++n)bytes.push_back(static_cast<unsigned char>(v>>(n*8)));}
    void Relative(unsigned char instruction,std::uintptr_t target){B({instruction});const auto end=reinterpret_cast<std::uintptr_t>(memory)+At()+4;D(target-end);}
    void Patch(std::size_t at,std::uintptr_t target){const auto end=reinterpret_cast<std::uintptr_t>(memory)+at+4;const auto value=static_cast<std::uint32_t>(target-end);std::memcpy(bytes.data()+at,&value,4);}
    void Snapshot(Cpu& out){
        for(unsigned reg=0;reg<8;++reg){B({0x89,static_cast<unsigned char>(5+reg*8)});D(reinterpret_cast<std::uintptr_t>(&out.regs[reg]));}
        B({0x9C,0x8F,0x05});D(reinterpret_cast<std::uintptr_t>(&out.flags));
        B({0x0F,0xAE,0x05});D(reinterpret_cast<std::uintptr_t>(out.fx));
    }
    void Seed(){
        B({0xDB,0xE3,0xD9,0xE8,0xD9,0xEB}); // FNINIT,FLD1,FLDPI; retain two live X87 values.
        for(unsigned reg=0;reg<8;++reg){B({0xF3,0x0F,0x6F,static_cast<unsigned char>(5+reg*8)});D(reinterpret_cast<std::uintptr_t>(XmmSeed));}
        B({0xB8});D(0x12345678);B({0xB9});D(modifier);B({0xBA});D(0x33445566);
        B({0xBB});D(modifier);B({0xBD});D(player);B({0xBE});D(0x55667788);B({0xBF});D(0x778899AA);
        B({0x68});D(0x246);B({0x9D});
    }
    void Finish(){std::memcpy(memory,bytes.data(),bytes.size());FlushInstructionCache(GetCurrentProcess(),memory,bytes.size());}
};
using NativeBuild=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,Descriptor*,std::uintptr_t,std::uintptr_t);
NativeBuild MakeNativeBoundary(){
    auto* code=reinterpret_cast<unsigned char*>(arena+0x600000);Code c(code);
    // Retail6AC710 prolog: nativeESP=entryESP-D0; argument4/E0 is descriptors,
    // argument5/E4 owner. The actual native5/7byte trampoline instructions
    // execute after each complete production register/FPU preservation hook.
    c.B({0x81,0xEC,0xC0,0,0,0,0x53,0x55,0x56,0x57,0x89,0xCB,0x89,0x5C,0x24,0x1C});
    c.B({0xC7,0x44,0x24,0x3C,0,0,0,0,0xC7,0x44,0x24,0x50,0,0,0,0});
    c.Seed();c.Snapshot(expectedBefore);c.Relative(0xE9,reinterpret_cast<std::uintptr_t>(&NativeAimPosePreHook));
    const auto nativeCall=c.At();
    c.B({0xFF,0x90,0xB8,3,0,0,0x85,0xC0,0x89,0x44,0x24,0x50,0x0F,0x84});const auto zeroClip=c.At();c.D(0);
    c.B({0xFF,0xB4,0x24,0xE0,0,0,0});c.Relative(0xE8,reinterpret_cast<std::uintptr_t>(&ApplyAim));c.B({0x83,0xC4,4});
    const auto postSeed=c.At();c.Seed();c.Snapshot(expectedAfter);c.Relative(0xE9,reinterpret_cast<std::uintptr_t>(&NativeAimPosePostHook));
    const auto final=c.At();c.B({0xFF,0xB4,0x24,0xE0,0,0,0});c.Relative(0xE8,reinterpret_cast<std::uintptr_t>(&ApplyPriority));c.B({0x83,0xC4,4});
    c.B({0xDB,0xE3,0x5F,0x5E,0x5D,0x5B,0x81,0xC4,0xC0,0,0,0,0xC2,0x18,0});
    const auto preTrampoline=c.At();c.Snapshot(observedBefore);c.B({0x8B,0x45,0,0x8B,0xCD});c.Relative(0xE9,reinterpret_cast<std::uintptr_t>(code)+nativeCall);
    const auto postTrampoline=c.At();c.Snapshot(observedAfter);c.B({0x8B,0x54,0x24,0x3C,0x3B,0x53,0x61});c.Relative(0xE9,reinterpret_cast<std::uintptr_t>(code)+final);
    c.Patch(zeroClip,reinterpret_cast<std::uintptr_t>(code)+postSeed);c.Finish();
    NativeAimPosePreTrampoline=code+preTrampoline;NativeAimPosePostTrampoline=code+postTrampoline;
    return reinterpret_cast<NativeBuild>(code);
}
void __cdecl InitCallerDescriptors(Descriptor* out){std::memcpy(out,baseline.data(),sizeof(baseline));}
void __cdecl CopyCallerDescriptors(const Descriptor* from){std::memcpy(reinterpret_cast<void*>(descriptors),from,sizeof(baseline));}
using RetailCaller=void(__thiscall*)(void*);
RetailCaller MakeRetailCaller(NativeBuild build){
    auto* memory=reinterpret_cast<unsigned char*>(arena+0x610000);Code c(memory);
    // Execute the original v1BC getter47C0A0 in private memory too. Source
    // and primitive deliberately differ, as they do in the real live game.
    auto* getter=reinterpret_cast<unsigned char*>(arena+0x612000);
    const unsigned char getterCode[]={0x8B,0x41,0x5C,0xC3};std::memcpy(getter,getterCode,sizeof(getterCode));
    Put(arena+0x323D80+0x1BC,reinterpret_cast<std::uintptr_t>(getter));
    c.B({0x53,0x55,0x56,0x57,0x81,0xEC,0x80,2,0,0,0x89,0xCE}); // saved regs, 280 bytes, ESI=owner
    c.B({0x8D,0x44,0x24,0x3C,0x50});c.Relative(0xE8,reinterpret_cast<std::uintptr_t>(&InitCallerDescriptors));c.B({0x83,0xC4,4});
    // Actual6AFAE0..E8: MOV EDX,[ESI];CALL[EDX+1BC];MOV[ESP+24],EAX.
    c.B({0x8B,0xCE,0x8B,0x16,0xFF,0x92,0xBC,1,0,0,0x89,0x44,0x24,0x24});
    c.B({0xC7,0x44,0x24,0x28});c.D(0x400); // actual distinct primitive local+28
    c.B({0xBA});c.D(resources+0x2000);c.B({0xBF});c.D(modifier);c.B({0xBD});c.D(0);c.B({0xB8});c.D(0);
    // Original6AFB16..6AFB27 byte-for-byte. Three preceding PUSHes mean
    // [ESP+30] reads original+24/source, not original+28/primitive.
    c.B({0x55,0x56,0x8D,0x4C,0x24,0x44,0x51,0x8B,0xD8,0x8B,0x44,0x24,0x30,0x53,0x52,0x50,0x8B,0xCF});
    c.Relative(0xE8,reinterpret_cast<std::uintptr_t>(build)); // original CALL relocated to private native boundary
    c.B({0x8D,0x44,0x24,0x3C,0x50});c.Relative(0xE8,reinterpret_cast<std::uintptr_t>(&CopyCallerDescriptors));c.B({0x83,0xC4,4});
    c.B({0x81,0xC4,0x80,2,0,0,0x5F,0x5E,0x5D,0x5B,0xC3});c.Finish();
    FlushInstructionCache(GetCurrentProcess(),getter,sizeof(getterCode));return reinterpret_cast<RetailCaller>(memory);
}
void CheckCpu(const Cpu& expected,const Cpu& actual,const char* label){
    Check(!std::memcmp(expected.regs,actual.regs,sizeof(expected.regs)),label);
    Check(expected.flags==actual.flags,"mid-function hook preserves original EFLAGS exactly");
    Check(!std::memcmp(expected.fx,actual.fx,416),"mid-function hook preserves complete defined X87/MMX/XMM/MXCSR state despite hostile read leaf");
}
}
int main(){
    using namespace Fixture;
    arena=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x800000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    Check(arena!=0,"private native image arena allocation");
    player=arena+0x500000;modifier=arena+0x502000;geometry=arena+0x504000;resources=arena+0x50C000;descriptors=arena+0x520000;clip=arena+0x530000;source=arena+0x550000;
    image=arena;installed=true;Reset();
    Put(arena+0x323D80+0x3B8,reinterpret_cast<std::uintptr_t>(&Getter));
    const auto build=MakeNativeBoundary();
    const auto caller=MakeRetailCaller(build);caller(reinterpret_cast<void*>(player));
    Check(source!=Get<std::uint32_t>(geometry+0x68),"real caller source pointer deliberately differs from primitive like the live game");
    CheckPose(true,"actual retail caller PUSH/MOV/CALL sequence enters the production fix with its real v1BC source argument");
    Check(NativeAimPose::Snapshot().candidateCalls&&NativeAimPose::Snapshot().suppressed&&NativeAimPose::Snapshot().lastGateReason==0,
        "successful actual caller is distinguishable from installed-but-never-applied in exported diagnostics");
    Reset();
    build(reinterpret_cast<void*>(modifier),source,resources+0x2000,0,reinterpret_cast<Descriptor*>(descriptors),player,0);
    Check(getterCalls==1&&aimCalls==1,"original retail virtualcall/TEST/JZ branch still executes real aim clip rather than disabling its arm/finger channels");
    CheckPose(true,"native aim-boundary run restores baseline body/head and keeps both authored arm/finger branches byte-for-byte");
    Check(!std::memcmp(reinterpret_cast<Descriptor*>(descriptors)+6,aimed.data()+6,sizeof(Descriptor))&&
          !std::memcmp(reinterpret_cast<Descriptor*>(descriptors)+11,aimed.data()+11,sizeof(Descriptor)),
          "both native clavicle channels remain exact so their shared NECK transform preserves authored foregrip geometry");
    CheckCpu(expectedBefore,observedBefore,"pre-hook preserves every GPR and original native stack pointer");
    CheckCpu(expectedAfter,observedAfter,"post-hook preserves every GPR and original native stack pointer");
    Check(NativeAimPose::Snapshot().lastRestoredBones==8&&NativeAimPose::Snapshot().lastPlayer==player&&NativeAimPose::Snapshot().lastClip==clip,
          "production diagnostics identify actual restored body channels and the original clip");
    Reset();higherPriority=true;
    build(reinterpret_cast<void*>(modifier),source,resources+0x2000,0,reinterpret_cast<Descriptor*>(descriptors),player,0);
    Check(priorityCalls==1&&reinterpret_cast<Descriptor*>(descriptors)[5].bytes[0]==0xF1,
          "later higher-priority native action can still author HEAD after the end-of-AIM restoration");
    Reset();missingClip=true;
    build(reinterpret_cast<void*>(modifier),source,resources+0x2000,0,reinterpret_cast<Descriptor*>(descriptors),player,0);
    Check(!aimCalls&&!std::memcmp(reinterpret_cast<void*>(descriptors),baseline.data(),sizeof(baseline)),
          "actual native zero-clip JZ cannot restore an older frame's descriptor lease");
    Reset();DirectPass(true);
    Reset();
    const auto sourceSkips=NativeAimPose::Snapshot().gateCounts[0];
    build(reinterpret_cast<void*>(modifier),0x500,resources+0x2000,0,reinterpret_cast<Descriptor*>(descriptors),player,0);
    CheckPose(false,"native source argument must match player.v1BC field5C, not the primitive handle");
    Check(NativeAimPose::Snapshot().gateCounts[0]==sourceSkips+1&&NativeAimPose::Snapshot().lastGateReason==1,
        "actual source argument mismatch is exposed as argument gate rather than silent passthrough");
    Reset();
    build(reinterpret_cast<void*>(modifier),source,resources+0x2001,0,reinterpret_cast<Descriptor*>(descriptors),player,0);
    CheckPose(false,"native source lookup must match validated player resource metadata before saving any channels");
    Check(NativeAimPose::Snapshot().lastGateReason==3,"lookup/metadata failures are distinguishable from actor and tracking gates");
    for(unsigned gate=0;gate<12;++gate){
        Reset();switch(gate){
        case 0:requested=false;break;case 1:ready=false;break;case 2:context=VRIPC::kInputMenu;break;
        case 3:action=true;break;case 4:cinematic=true;break;case 5:assembly=true;break;case 6:scope=true;break;
        case 7:melee=true;break;case 8:tracking=false;break;case 9:raw.head.tick=now-101;break;
        case 10:raw.hands[1].pose.positionValid=false;break;case 11:visual.active[1]=false;break;}
        DirectPass(false);
        Check(NativeAimPose::Snapshot().lastGateReason==(gate<8?4u:5u),"context/action and stale tracking skips have distinct diagnostic reasons");
    }
    for(unsigned mutation=0;mutation<13;++mutation){
        Reset();Frame frame(descriptors);NativeAimPoseBefore(frame.saved.data());ApplyAim(reinterpret_cast<Descriptor*>(descriptors));
        switch(mutation){
        case 0:++recenter;break;case 1:Put(player+0x3AC+0x51,9u);break;case 2:Put(geometry+0x68,0x500u);break;
        case 3:Put(modifier+0xD,Count+1);break;case 4:Put(player+0x74,modifier+4);break;case 5:tracking=false;break;
        case 6:Put(arena+0x506008,player+4);break;case 7:Put(player+0x1413,2u);break;
        case 8:Put(arena+0x508000+0x34,124u);break;case 9:Put(arena+0x50A020,resources+4);break;
        case 10:Put(reinterpret_cast<std::uintptr_t>(frame.words.data())+0xE0,descriptors+0x1000);break;
        case 11:Put(player+0x5C,source+0x100);break;
        case 12:Put(player+0x5C,source+0x100);Put(reinterpret_cast<std::uintptr_t>(frame.words.data())+0xD4,source+0x100);break;}
        NativeAimPoseAfter(frame.saved.data());CheckPose(false,"changed frame/owner/outfit/weapon/tracking identity cannot consume a saved native body pose");
    }
    Reset();Frame noBefore(descriptors);ApplyAim(reinterpret_cast<Descriptor*>(descriptors));NativeAimPoseAfter(noBefore.saved.data());
    CheckPose(false,"zero-weight native path entering only AFTER never restores an old lease");
    Reset();Frame outer(descriptors),inner(descriptors+0x1000);
    std::memcpy(reinterpret_cast<void*>(descriptors+0x1000),baseline.data(),sizeof(baseline));
    NativeAimPoseBefore(outer.saved.data());NativeAimPoseBefore(inner.saved.data());
    ApplyAim(reinterpret_cast<Descriptor*>(descriptors+0x1000));NativeAimPoseAfter(inner.saved.data());
    Check(!std::memcmp(reinterpret_cast<void*>(descriptors),baseline.data(),sizeof(baseline)),
          "nested native stack consumes only its own descriptor backup");
    ApplyAim(reinterpret_cast<Descriptor*>(descriptors));NativeAimPoseAfter(outer.saved.data());CheckPose(true,"outer native stack retains its own lease after nested build completes");
    Reset();Frame readOnly(descriptors);NativeAimPoseBefore(readOnly.saved.data());ApplyAim(reinterpret_cast<Descriptor*>(descriptors));
    DWORD oldProtection=0;
    Check(VirtualProtect(reinterpret_cast<void*>(descriptors),0x1000,PAGE_READONLY,&oldProtection)!=FALSE,"private descriptor page can become read-only between boundaries");
    NativeAimPoseAfter(readOnly.saved.data());CheckPose(false,"read-only descriptor destination declines restoration without a process memory write");
    DWORD unusedProtection=0;Check(VirtualProtect(reinterpret_cast<void*>(descriptors),0x1000,oldProtection,&unusedProtection)!=FALSE,"private descriptor page protection restored");
    Reset();Put(resources+0x1000+6*sizeof(Definition)+offsetof(Definition,parent),7u);DirectPass(false);
    Reset();std::strcpy(reinterpret_cast<char*>(resources+0x1000+6*sizeof(Definition)+offsetof(Definition,name)),"NOT_A_CLAVICLE");DirectPass(false);
    Reset();Put(resources+0x2000+0xE,static_cast<unsigned char>(7));DirectPass(false);
    Reset();Put(resources+0x1000+7*sizeof(Definition)+offsetof(Definition,parent),4u);DirectPass(false);
    Reset();Put(resources+0x1000+11*sizeof(Definition)+offsetof(Definition,parent),3u);DirectPass(false);
    // Build actual current native base reload and player dual states in private
    // memory; both must keep their complete authored body, not just the arms.
    for(const unsigned kind:{0xDu,0x1000000Au}){
        Reset();const auto manager=arena+0x540000,state=arena+0x541000;
        Put(player+0x22D,manager);Put(manager,state);Put(state,arena+(kind==0xD?0x319728:0x324480));
        Put(state+4,kind);Put(state+8,player);Put(state+0xC,player+0x3AC);DirectPass(false);
    }
    std::printf("Actual native AIM descriptor boundaries x86: %u checks passed; body/head restored, grip/action/ABI preserved; no game/input.\n",checks);
    VirtualFree(reinterpret_cast<void*>(arena),0,MEM_RELEASE);
}

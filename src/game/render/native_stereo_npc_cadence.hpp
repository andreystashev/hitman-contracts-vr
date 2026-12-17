#pragma once
#include "game/core/native_profile.hpp"
#include "native_stereo_npc_pose.hpp"
#include "MinHook.h"

namespace NativeStereoNpcCadence {
inline std::uintptr_t systemAddress=0,nativeTick=0,nativePhase=0,guardCallers[2]{};
inline bool installed=false;
using GuardCadence=int(__thiscall*)(void*,unsigned,unsigned);
inline GuardCadence originalGuardCadence=nullptr;

struct ReplayFrame {
    std::uintptr_t engine=0;
    unsigned frame=0;
};
struct Simulation {
    std::uintptr_t engine=0;
    NativeStereoNpcPose::ActorCadence clock{};
};
inline thread_local Simulation simulation;

template<class T> T EngineValue(std::uintptr_t address) {
    return *reinterpret_cast<const volatile T*>(address);
}

inline ReplayFrame CaptureRenderFrame() {
    if(!installed)return {};
    const auto engine=EngineValue<std::uintptr_t>(systemAddress);
    return engine?ReplayFrame{engine,EngineValue<unsigned>(engine+0x34)}:ReplayFrame{};
}

inline void ObserveExtraRender(ReplayFrame prior) {
    const auto current=CaptureRenderFrame();
    if(prior.engine&&prior.engine==current.engine&&current.frame==prior.frame+1&&simulation.engine!=prior.engine)
        simulation={prior.engine,{}};
}

inline unsigned ActorFrame(std::uintptr_t engine,unsigned stock) {
    if(!engine||simulation.engine!=engine||engine!=EngineValue<std::uintptr_t>(systemAddress))return stock;
    const auto phase=EngineValue<unsigned>(nativePhase);
    if(phase>=8)return stock;
    return simulation.clock.Frame(stock,phase,EngineValue<unsigned>(engine+0x38)!=EngineValue<unsigned>(nativeTick));
}

extern "C" __attribute__((used)) inline void* ContractsNpcCadenceResume=nullptr;

extern "C" __attribute__((used,force_align_arg_pointer)) inline unsigned __cdecl
ContractsNpcCadenceActorFrame(std::uintptr_t engine) {
    return ActorFrame(engine,EngineValue<unsigned>(engine+0x34));
}

// Replace only the stock XOR/TEST phase check. Leave its caller's registers,
// the branch and the entire weapon action path in their native form.
inline __attribute__((naked)) void CheckActorPhase() {
    __asm__ __volatile__(
        "pushal\n\tmovl %esp,%eax\n\tsubl $528,%esp\n\tandl $-16,%esp\n\t"
        "fxsave (%esp)\n\tmovl %eax,512(%esp)\n\t"
        "subl $12,%esp\n\tpushl 20(%eax)\n\tcall _ContractsNpcCadenceActorFrame\n\taddl $16,%esp\n\t"
        "movl 512(%esp),%edx\n\txorl %eax,24(%edx)\n\tfxrstor (%esp)\n\tmovl %edx,%esp\n\tpopal\n\t"
        "testb $15,%cl\n\tjmp *_ContractsNpcCadenceResume\n\t");
}

inline int __fastcall CheckGuardPhase(void* actor,void*,unsigned interval,unsigned frame) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(simulation.engine&&(caller==guardCallers[0]||caller==guardCallers[1]))
        frame=ActorFrame(EngineValue<std::uintptr_t>(systemAddress),frame);
    return originalGuardCadence(actor,interval,frame);
}

inline bool Match(std::uintptr_t address,const void* expected,std::size_t size) {
    unsigned char bytes[32]{};
    SIZE_T read=0;
    return size<=sizeof(bytes)&&address&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(address),bytes,size,&read)&&read==size&&!std::memcmp(bytes,expected,size);
}

inline void Install(std::uintptr_t image,bool steam) {
    const auto inlineSite=image+(steam?0x6597D:0x6596D);
    const auto guardSite=image+(steam?0x65220:0x65210);
    const auto guardFirst=image+(steam?0x119020:0x119010);
    const auto guardSecond=image+(steam?0x119037:0x119027);
    constexpr unsigned char actorCheck[]{0x33,0x4a,0x34,0xf6,0xc1,0x0f,0x75,0x6a};
    constexpr unsigned char guardCheck[]{0x8b,0x81,0xf3,0x04,0x00,0x00,0x33,0x44,0x24,0x08,0x24,0x0f,0xf6,0xd8,0x1b,0xc0,0x40,0xc2,0x08,0x00};
    constexpr unsigned char firstCall[]{0xe8,0xfb,0xc1,0xf4,0xff,0x84,0xc0,0x74,0x4c};
    constexpr unsigned char secondCall[]{0xe8,0xe4,0xc1,0xf4,0xff,0x84,0xc0,0x75,0x18};
    constexpr unsigned char steamClock[]{0x8b,0x0d,0xb8,0x4e,0x79,0x00,0x8d,0x42,0x38,0x8b,0x10,0x3b,0xca};
    constexpr unsigned char legacyClock[]{0x8b,0x0d,0x18,0x47,0x79,0x00,0x8d,0x42,0x38,0x8b,0x10,0x3b,0xca};
    const auto nativeClock=image+(steam?0x65540:0x65530);
    if(!Match(inlineSite,actorCheck,sizeof(actorCheck))||!Match(guardSite,guardCheck,sizeof(guardCheck))||
       !Match(guardFirst,firstCall,sizeof(firstCall))||!Match(guardSecond,secondCall,sizeof(secondCall))||
       !Match(nativeClock,steam?steamClock:legacyClock,sizeof(steamClock)))return;
    systemAddress=NativeProfile::Address(image,0x393DDC);
    nativeTick=NativeProfile::Address(image,0x394718);
    nativePhase=NativeProfile::Address(image,0x394778);
    if(!systemAddress||!nativeTick||!nativePhase)return;
    guardCallers[0]=guardFirst+5;
    guardCallers[1]=guardSecond+5;
    ContractsNpcCadenceResume=reinterpret_cast<void*>(inlineSite+6);
    auto* actor=reinterpret_cast<void*>(inlineSite);
    auto* guard=reinterpret_cast<void*>(guardSite);
    if(MH_CreateHook(actor,reinterpret_cast<void*>(&CheckActorPhase),nullptr)!=MH_OK)return;
    if(MH_CreateHook(guard,reinterpret_cast<void*>(&CheckGuardPhase),reinterpret_cast<void**>(&originalGuardCadence))!=MH_OK){
        MH_RemoveHook(actor);
        return;
    }
    if(MH_EnableHook(actor)!=MH_OK||MH_EnableHook(guard)!=MH_OK){
        MH_RemoveHook(actor);
        MH_RemoveHook(guard);
        return;
    }
    installed=true;
}
}

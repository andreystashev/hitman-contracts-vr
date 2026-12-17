#pragma once
#include "vr_ipc.hpp"

// Optional side channel, inspired by Blood Money's GPU ring. The CPU ABI stays
// unchanged, so an old/missing host simply keeps the CPU capture path.
// No pixels or pointers cross this x86/x64 boundary. Handles are DXGI legacy
// shared handles (GetSharedHandle), not NT handles: never CloseHandle them.
namespace ContractsGPU {
constexpr std::uint32_t Magic=0x47564348,Version=1,SlotCount=4;
enum : LONG { Free=0,Ready=1 };
inline LONG Atomic(volatile LONG& value){return InterlockedCompareExchange(&value,0,0);}
#pragma pack(push,8)
struct alignas(64) Slot {
    volatile LONG state;
    std::uint32_t generation,cpuEpoch,eye;
    std::uint64_t handle;
    VRIPC::EyeMetadata metadata;
    std::uint8_t gamma[3][256];
    std::uint8_t reserved[24];
};
struct alignas(64) Shared {
    std::uint32_t magic,version,bytes,gamePid;
    volatile LONG gate,consumerPid,consumerTick,consumerEnabled;
    std::uint32_t generation,width,height,format;
    LUID adapter;
    volatile LONG cpuEpoch[2];
    LUID consumerAdapter;
    std::uint8_t reserved[56];
    Slot slots[SlotCount];
};
#pragma pack(pop)
static_assert(sizeof(Slot)==896&&offsetof(Slot,metadata)==24,"GPU slot ABI");
static_assert(sizeof(Shared)==3712&&offsetof(Shared,slots)==128,"GPU mapping ABI");
inline void Name(wchar_t* out,std::size_t count,DWORD pid){swprintf(out,count,L"Local\\ContractsVR-GPU-%lu",pid);}
inline bool Compatible(const Shared* p,DWORD pid){return p&&p->magic==Magic&&p->version==Version&&p->bytes==sizeof(Shared)&&p->gamePid==pid;}
inline bool SameAdapter(LUID a,LUID b){return a.HighPart==b.HighPart&&a.LowPart==b.LowPart;}
// Serialize generation changes with resource opening/queuing. Never wait on
// the other process: a paused consumer must not freeze the game render thread.
struct Guard {
    Shared* shared=nullptr;
    explicit Guard(Shared* p){if(p&&InterlockedCompareExchange(&p->gate,1,0)==0)shared=p;}
    ~Guard(){if(shared)InterlockedExchange(&shared->gate,0);}
    explicit operator bool()const{return shared!=nullptr;}
    Guard(const Guard&)=delete;Guard& operator=(const Guard&)=delete;
};
}

// Isolated x86 regression for the ACTUAL production palette thunk. No game,
// hooks, IPC, input or headset runtime is opened by this fixture.
#include "game/character/native_head_skin.cpp"
#include <cstdio>
#include <cstdlib>
#include <cstddef>

extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" unsigned NativeSkinAbiFrames;
namespace NativeVisibility {
bool ActiveForDraw(std::uintptr_t){return false;}
std::uintptr_t CandidateGeometryForDraw(){NativeCamera::CurrentFrame();return 0;}
}
namespace NativeRig {
std::uintptr_t ReflectionGeometry(){return 0;}
bool ApplyReflectionPalette(std::uintptr_t,std::uintptr_t,unsigned,NativeHeadSkinMath::Matrix*){return false;}
}
namespace NativeCamera {
bool PanelActive(){return false;}
Frame CurrentFrame() {
    ++NativeSkinAbiFrames;
    // Deliberately exercise everything an ordinary C++ helper may clobber.
    // The native leaf's callers are entitled to retain their live x87/XMM
    // state even though such state is not generally preserved by C++ calls.
    __asm__ __volatile__(
        "fninit\n\tfld1\n\t"
        "pxor %%xmm0,%%xmm0\n\tpxor %%xmm1,%%xmm1\n\t"
        "pxor %%xmm2,%%xmm2\n\tpxor %%xmm3,%%xmm3\n\t"
        "pxor %%xmm4,%%xmm4\n\tpxor %%xmm5,%%xmm5\n\t"
        "pxor %%xmm6,%%xmm6\n\tpxor %%xmm7,%%xmm7\n\t"
        :::"xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7");
    return {};
}
}
struct alignas(16) AbiState {
    std::uint32_t registers[9]{}; // PUSHAD, then EFLAGS
    std::uint8_t padding[12]{};
    alignas(16) std::uint8_t fx[512]{};
};
static_assert(offsetof(AbiState,fx)==48&&sizeof(AbiState)==560,"Aligned ABI fixture state");
extern "C" {
AbiState* NativeSkinAbiOutput=nullptr;
unsigned NativeSkinAbiFrames=0;
void* NativeSkinAbiFunction=nullptr;
std::uint32_t NativeSkinAbiCalls=0,NativeSkinAbiCount=72,NativeSkinAbiBase=0x10002000;
std::uint16_t NativeSkinAbiControl=0x077F;
alignas(16) std::uint32_t NativeSkinAbiPattern[32]={
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
void NativeSkinAbiReturnSite();
void NativeSkinAbiRunEnd();
__attribute__((naked)) void NativeSkinAbiOriginal() {
    __asm__ __volatile__(
        "incl _NativeSkinAbiCalls\n\t"
        "movl _NativeSkinAbiBase,%eax\n\t"
        "movl _NativeSkinAbiCount,%ecx\n\t"
        "leal (%ecx,%ecx,2),%ecx\n\t"
        "shll $4,%ecx\n\t"
        "addl %ecx,%eax\n\t"
        "ret\n\t");
}
__attribute__((naked)) void NativeSkinAbiRun() {
    __asm__ __volatile__(
        "pushfl\n\tpushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\t"
        "fninit\n\tfldpi\n\tfldcw _NativeSkinAbiControl\n\t"
        "movups _NativeSkinAbiPattern,%xmm0\n\t"
        "movups _NativeSkinAbiPattern+16,%xmm1\n\t"
        "movups _NativeSkinAbiPattern+32,%xmm2\n\t"
        "movups _NativeSkinAbiPattern+48,%xmm3\n\t"
        "movups _NativeSkinAbiPattern+64,%xmm4\n\t"
        "movups _NativeSkinAbiPattern+80,%xmm5\n\t"
        "movups _NativeSkinAbiPattern+96,%xmm6\n\t"
        "movups _NativeSkinAbiPattern+112,%xmm7\n\t"
        "movl $0x11223344,%eax\n\tmovl $0x55667788,%ecx\n\t"
        "movl $0x22334455,%edx\n\tmovl $0x33445566,%ebx\n\t"
        "movl $0x44556677,%ebp\n\tmovl $0x66778899,%esi\n\tmovl $0x778899AA,%edi\n\t"
        "call *_NativeSkinAbiFunction\n\t"
        ".globl _NativeSkinAbiReturnSite\n\t_NativeSkinAbiReturnSite:\n\t"
        "pushfl\n\tpushal\n\t"
        "movl %esp,%esi\n\tmovl _NativeSkinAbiOutput,%edi\n\tmovl $9,%ecx\n\trep movsl\n\t"
        "movl _NativeSkinAbiOutput,%eax\n\tfxsave 48(%eax)\n\t"
        "addl $36,%esp\n\tfninit\n\t"
        "popl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tpopfl\n\tret\n\t"
        ".globl _NativeSkinAbiRunEnd\n\t_NativeSkinAbiRunEnd:\n\t");
}
}
namespace {
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
}
int main() {
    // The linked fixture itself may land below a GPU caller RVA under x86
    // ASLR. Copy its position-independent caller into a bounded high page:
    // all global accesses and the target call use absolute x86 operands, so
    // the exact GPR/EFLAGS/x87/XMM setup and capture instructions stay intact.
    const auto runStart=reinterpret_cast<std::uintptr_t>(&NativeSkinAbiRun);
    const auto runEnd=reinterpret_cast<std::uintptr_t>(&NativeSkinAbiRunEnd);
    const auto returnOffset=reinterpret_cast<std::uintptr_t>(&NativeSkinAbiReturnSite)-runStart;
    Check(runEnd>runStart&&runEnd-runStart<4096&&returnOffset<runEnd-runStart,"bounded actual ABI caller code and return site");
    unsigned char* callerCode=nullptr;
    for(std::uintptr_t at=0x10000000;at<0x70000000&&!callerCode;at+=0x10000)
        callerCode=static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(at),4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(callerCode!=nullptr,"private ABI caller page is above every GPU RVA");
    std::memcpy(callerCode,reinterpret_cast<void*>(runStart),runEnd-runStart);
    DWORD oldProtect=0;
    Check(VirtualProtect(callerCode,4096,PAGE_EXECUTE_READ,&oldProtect)!=FALSE&&
        FlushInstructionCache(GetCurrentProcess(),callerCode,runEnd-runStart)!=FALSE,"actual private ABI caller is executable and flushed");
    const auto run=reinterpret_cast<void(*)()>(callerCode);
    const auto returnSite=reinterpret_cast<std::uintptr_t>(callerCode)+returnOffset;
    NativeHeadSkinTrampoline=reinterpret_cast<void*>(&NativeSkinAbiOriginal);
    for(const auto profile:{ContractsProfile::Id::Legacy174,ContractsProfile::Id::Steam175}){
        Check(NativeProfile::Select(profile),"fixture selects verified game profile");
        for(int caller=-1;caller<3;++caller){
            const unsigned slot=caller<0?0:static_cast<unsigned>(caller);
            const auto rva=NativeProfile::Address(0,kGpuCallers[slot]);
            image=returnSite-rva-(caller<0?1u:0u);
            CacheAddresses();
            Check(rva&&NativeHeadSkinGpuReturns[slot]==returnSite-(caller<0?1u:0u),
                  "exact or one-byte-adjacent private return address uses cached profile mapping");
            for(std::uint32_t count:{0u,1u,72u,128u}) {
                AbiState expected,actual;
                NativeSkinAbiCount=count;NativeSkinAbiBase=count?0x10002000:0;
                NativeSkinAbiFunction=reinterpret_cast<void*>(&NativeSkinAbiOriginal);NativeSkinAbiOutput=&expected;run();
                const auto callsBefore=NativeSkinAbiCalls;
                const auto fastBefore=NativeHeadSkinFastPasses.load();
                NativeSkinAbiFunction=reinterpret_cast<void*>(&PaletteHook);NativeSkinAbiOutput=&actual;run();
                Check(NativeSkinAbiCalls==callsBefore+1,"production thunk calls the original getter exactly once");
                Check(NativeHeadSkinFastPasses==fastBefore+(caller<0?1u:0u),"only non-GPU native calls bypass timed FP preservation");
                Check(actual.registers[7]==expected.registers[7],"passthrough EAX is exact native palette pointer");
                Check(actual.registers[6]==count*48,"native ECX=count*48 side effect is retained");
                Check(actual.registers[5]==0x22334455,"EDX cache retained for native6BA510 caller");
                Check(actual.registers[3]==expected.registers[3],"ESP and caller return stack restored exactly");
                Check(!std::memcmp(actual.registers,expected.registers,sizeof(actual.registers)),"all native post-call GPR and EFLAGS effects match original leaf");
                Check(!std::memcmp(actual.fx,expected.fx,sizeof(actual.fx)),"live x87 stack/control and all XMM registers survive both paths");
            }
        }
    }
    const auto stats=NativeHeadSkin::Snapshot();
    Check(stats.calls==32&&stats.passthrough==32&&calls==24,"both routes contribute to diagnostics, only GPU calls enter the timed filter");
    Check(NativeSkinAbiFrames==18,"all six mapped GPU sites reach the owner helper for each non-null palette");
    Check(VirtualFree(callerCode,0,MEM_RELEASE)!=FALSE,"private ABI caller page released");
    std::printf("Native head skin x86 ABI: %u checks passed.\n",checks);
}

#pragma once
#include <cassert>
#include "shared/ipc/gpu_frame_ipc.hpp"
namespace ContractsGPUTest {
struct Control {
    volatile LONG command,ack,done;
    std::uint32_t width,height;
    std::uint64_t pair;
    std::uint32_t reference,reserved;
    std::uint8_t pixels[2][400*300*4];
};
static_assert(sizeof(Control)==960040,"test x86/x64 control ABI");
inline void Name(wchar_t* name,DWORD pid){swprintf(name,100,L"Local\\ContractsGPU-Test-%lu",pid);}
template<class Predicate> void Until(Predicate done){
    const auto start=GetTickCount();while(!done()){assert(GetTickCount()-start<15000);Sleep(1);}
}
}

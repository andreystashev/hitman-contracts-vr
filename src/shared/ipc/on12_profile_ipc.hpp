#pragma once
#include <windows.h>
#include <cstdint>
#include <cwchar>
namespace On12Profile {
enum Category {Draw,DrawUP,State,Texture,Constants,BufferLock,Target,Copy,BufferUnlock,CategoryCount};
constexpr unsigned Magic=0x50564350;
// Diagnostic-only flags. Dropping draws deliberately changes the test image;
// it is never a player optimization and is absent from release renderers.
constexpr LONG Count=1,Time=2,DropAlpha=4,DropAll=8;
struct LockGroup {
    unsigned usage=0,pool=0,flags=0,length=0,index=0;
    std::uint64_t calls=0,ticks=0,bytes=0,full=0;
};
struct Totals {
    std::uint64_t frames=0,calls[CategoryCount]{},ticks[CategoryCount]{};
    std::uint64_t alphaDraws=0,opaqueDraws=0,primitives=0,gpuSamples=0;
    double gpuMs=0;
    std::uint64_t gpuUnavailable=0;
    LockGroup locks[24]{};
};
struct Shared {
    unsigned magic,pid;volatile LONG flags,sequence;DWORD tick;
    std::uint64_t frequency;Totals totals;
};
inline void Name(wchar_t* out,unsigned size,DWORD pid){swprintf(out,size,L"Local\\ContractsVR-RenderProfile-%lu",pid);}
}

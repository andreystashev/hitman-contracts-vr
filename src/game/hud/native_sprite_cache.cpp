#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "game/core/native_profile.hpp"
#include "native_sprite_cache.hpp"
#include <cstdint>
#include <cstring>

extern "C" {
void* ContractsSpriteCacheTrampoline=nullptr;

// The native rWINOBJSPRITEHOLDER iterator probes a 16-bit in-use flag.
// Return an occupied record for a stale handle so it continues to the next
// entry and ultimately uses its original allocation fallback.
std::uintptr_t __cdecl ContractsValidateSpriteSlot(std::uintptr_t record,std::uint32_t handle) {
    static const std::uint16_t occupied[]={0,0,0,1};
    std::uint16_t flag=0;
    SIZE_T read=0;
    if(handle<0x80000000u&&record>=handle&&record<=UINTPTR_MAX-7&&
       ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(record+6),&flag,sizeof(flag),&read)&&read==sizeof(flag))
        return record;
    return reinterpret_cast<std::uintptr_t>(occupied);
}
}

namespace {
__attribute__((naked)) void CheckSpriteSlot() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "pushl 0(%esp)\n\t"
        "pushl %eax\n\t"
        "call _ContractsValidateSpriteSlot\n\t"
        "addl $8, %esp\n\t"
        "movl %eax, 28(%esp)\n\t"
        "popal\n\t"
        "popfl\n\t"
        "jmp *_ContractsSpriteCacheTrampoline");
}
}

bool NativeSpriteCache::Install(Log log) {
    const auto profile=NativeProfile::Selected();
    if(profile!=ContractsProfile::Id::Legacy174&&profile!=ContractsProfile::Id::Steam175)return false;
    const auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto address=image+(profile==ContractsProfile::Id::Steam175?0xB3BB8:0xB3BA8);
    constexpr unsigned char expected[]={0x8B,0x4A,0x18,0x8B,1,0x57,0xFF,0x50,0x10,0x66,0x39,0x58,6,0x74,0x43,0x8B,0x16};
    unsigned char actual[sizeof(expected)]{};
    SIZE_T read=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address-9),actual,sizeof(actual),&read)||
       read!=sizeof(actual)||std::memcmp(actual,expected,sizeof(actual)))return false;
    auto* target=reinterpret_cast<void*>(address);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&CheckSpriteSlot),&ContractsSpriteCacheTrampoline)!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    if(log)log("Native sprite cache now skips unreadable free-list entries.");
    return true;
}

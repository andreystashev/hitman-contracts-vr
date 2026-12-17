#pragma once
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include "launcher/profile.hpp"
#include "native_profile_data.hpp"

// Native addresses are expressed in the independently researched1.74 domain.
// A profile is selected once, before hooks install. Private standalone native
// fixtures intentionally default to1.74 and need no additional linked object.
namespace NativeProfile {
inline std::atomic<unsigned> selected{static_cast<unsigned>(ContractsProfile::Id::Legacy174)};
inline ContractsProfile::Id Selected(){return static_cast<ContractsProfile::Id>(selected.load(std::memory_order_relaxed));}
inline bool Select(ContractsProfile::Id id){selected.store(static_cast<unsigned>(id),std::memory_order_relaxed);
    return id==ContractsProfile::Id::Legacy174||id==ContractsProfile::Id::Steam175;}
namespace Detail {
inline const Entry* Find(std::uintptr_t rva){
    std::size_t first=0,last=sizeof(Entries)/sizeof(Entries[0]);
    while(first<last){const auto middle=first+(last-first)/2;if(Entries[middle].legacy<rva)first=middle+1;else last=middle;}
    return first<sizeof(Entries)/sizeof(Entries[0])&&Entries[first].legacy==rva?&Entries[first]:nullptr;
}
inline std::uintptr_t SteamRva(std::uintptr_t rva){
    // ZDrawBuffer's constructor6E0D80 stores73E4E8 in Steam1.75.
    // An extra eight-byte block precedes this table, beyond the usual+10.
    // Its DrawSprites slot+24 must resolve to6E0EF0, not6E0E60.
    if(rva==0x33E4D0)return 0x33E4E8;
    // Native OpenGL renderer vtable: constructors store these exact values
    // in the independently checked 1.74 / Steam 1.75 executables.
    if(rva==0x32B9A0)return 0x32B9A8;
    // The wall, alignment and ladder modifier tables have identical RVAs.
    if(rva==0x3251B0||rva==0x325240||rva==0x325320)return rva;
    // Bounds, import tables and native class tables remain explicit. The
    // extra late-rdata block moves the three referenced late tables by16.
    if(!rva||rva==0x1000||rva==0x300000||rva==0x390000)return rva;
    if(rva>=0x30D000&&rva<0x32BE00)return rva;
    if(rva>=0x32BE00&&rva<0x358000)return rva+0x10;
    if(rva>=0x393000&&rva<0x4C0000)return rva+0x7A0;
    switch(rva){
    case 0x35D148:case 0x35D158:case 0x35D168:case 0x35D17C:
    case 0x35D18C:case 0x35D1A4:case 0x35D1BC:case 0x35D1D0:return rva+0x120;
    case 0x36A82C:case 0x36A844:return rva+0x518;
    case 0x35E1B4:return 0x35E344; // AllLevels/Items/ShortNames
    case 0x365708:return 0x365B44; // MSG_DAMAGE
    case 0x3691E0:return 0x3696D8; // Hit_By_StunGun
    default:break;
    }
    std::size_t first=0,last=sizeof(Entries)/sizeof(Entries[0]);
    while(first<last){const auto middle=first+(last-first)/2;if(Entries[middle].legacy<=rva)first=middle+1;else last=middle;}
    if(!first)return 0;const auto& entry=Entries[first-1];
    // Constructors/signature fields/call-end expressions may address an
    // interior byte, but never silently infer a distant unmapped function.
    return rva-entry.legacy<PrefixBytes?entry.steam+(rva-entry.legacy):0;
}
}
inline std::uintptr_t Address(std::uintptr_t image,std::uintptr_t legacyRva){
    const auto id=Selected();if(id==ContractsProfile::Id::Unsupported)return 0;
    const auto rva=id==ContractsProfile::Id::Steam175?Detail::SteamRva(legacyRva):legacyRva;
    if((legacyRva&&!rva)||rva>(std::numeric_limits<std::uintptr_t>::max)()-image)return 0;
    return image+rva;
}
inline std::uintptr_t LegacyRva(std::uintptr_t actualRva){
    const auto id=Selected();if(id==ContractsProfile::Id::Legacy174)return actualRva;
    if(id!=ContractsProfile::Id::Steam175)return 0;
    if(actualRva==0x33E4E8)return 0x33E4D0;
    if(actualRva==0x32B9A8)return 0x32B9A0;
    if(actualRva==0x3251B0||actualRva==0x325240||actualRva==0x325320)return actualRva;
    if(actualRva>=0x30D000&&actualRva<0x32BE00)return actualRva;
    if(actualRva>=0x32BE10&&actualRva<0x358010)return actualRva-0x10;
    if(actualRva>=0x3937A0&&actualRva<0x4C07A0)return actualRva-0x7A0;
    const Detail::Entry* best=nullptr;std::uintptr_t distance=Detail::PrefixBytes;
    for(const auto& entry:Detail::Entries)if(actualRva>=entry.steam&&actualRva-entry.steam<distance){best=&entry;distance=actualRva-entry.steam;}
    return best?best->legacy+distance:0;
}
inline std::uintptr_t LegacyRva(std::uintptr_t image,std::uintptr_t actual){return actual>=image?LegacyRva(actual-image):0;}
inline std::uintptr_t RendererField(std::uintptr_t legacyOffset){
    if(Selected()==ContractsProfile::Id::Steam175)switch(legacyOffset){
    case 0x1292:case 0x1369:case 0x13E6:case 0x13EE:case 0x1402:return legacyOffset+4;
    default:break;
    }
    return legacyOffset;
}
inline const unsigned char* ExpectedBytes(std::uintptr_t legacyRva,const unsigned char* expected,std::size_t bytes){
    if(!expected||!bytes)return nullptr;const auto id=Selected();
    if(id==ContractsProfile::Id::Legacy174)return expected;
    if(id!=ContractsProfile::Id::Steam175||bytes>Detail::PrefixBytes)return nullptr;
    const auto* entry=Detail::Find(legacyRva);
    // No masks or wildcard live guards: accept only the exact source1.74
    // prefix paired with the independently captured immutable Steam prefix.
    return entry&&!std::memcmp(entry->oldBytes,expected,bytes)?entry->newBytes:nullptr;
}
template<class Reader>bool Match(std::uintptr_t image,std::uintptr_t legacyRva,const unsigned char* expected,std::size_t bytes,Reader read){
    const auto* wanted=ExpectedBytes(legacyRva,expected,bytes);const auto at=Address(image,legacyRva);
    if(!wanted||!at)return false;
    for(std::size_t i=0;i<bytes;++i){unsigned char value=0;if(!read(at+i,value)||value!=wanted[i])return false;}return true;
}
inline bool Match(std::uintptr_t image,std::uintptr_t legacyRva,const unsigned char* expected,std::size_t bytes){
    const auto* wanted=ExpectedBytes(legacyRva,expected,bytes);const auto at=Address(image,legacyRva);
    if(!wanted||!at||bytes>Detail::PrefixBytes)return false;
    unsigned char actual[Detail::PrefixBytes]{};SIZE_T got=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),actual,bytes,&got)&&got==bytes&&!std::memcmp(actual,wanted,bytes);
}
} // namespace NativeProfile

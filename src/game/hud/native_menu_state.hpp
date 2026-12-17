#pragma once
#include "game/core/native_profile.hpp"
#include "shared/ipc/vr_ipc.hpp"
#include <cstddef>
#include <cstdint>

namespace NativeMenuState {

// Contracts EXE 51a17df3...: every derived constructor below calls the
// common OSD constructor at VA 0x50F820 before installing its final vtable.
// All preserve its six UI flags at +0xB97..+0xB9C. Addresses are RVAs so the
// reader can compare them after subtracting the loaded executable base.
inline bool KnownOsdVtableRva(std::uintptr_t rva) {
    switch(NativeProfile::LegacyRva(rva)) {
    case 0x3210F0: // vtable assignment VA 0x4F7FC2
    case 0x321238: // 0x4F9192; observed live in Asylum with pause flag set
    case 0x321380: // 0x4F9377
    case 0x3216B8: // 0x4FE372
    case 0x321800: // 0x4FE552
    case 0x321948: // 0x5023C2
    case 0x321A90: // 0x5025A2
    case 0x321BD8: // 0x503771
    case 0x321D20: // 0x507572
    case 0x321E68: // 0x5086E2
    case 0x321FB8: // 0x5088D2
    case 0x322100: // 0x50C042
    case 0x322248: // 0x50CCB2
    case 0x322E50: // final common OSD vtable, assigned VA 0x50F96A
    case 0x322F98: // base construction vtable, assigned VA 0x50F84D
        return true;
    default:
        return false;
    }
}

// Priority matches the native overlays: pause/cheat/briefing suppress game
// controls even if an inventory/map flag remains set underneath the menu.
inline LONG DecodeFlags(const std::uint8_t* flags,std::size_t count=6) {
    if(!flags||count!=6)return VRIPC::kInputUnknown;
    for(std::size_t i=0;i<count;++i)if(flags[i]>1)return VRIPC::kInputUnknown;
    if(flags[0]||flags[1]||flags[3]||flags[4])return VRIPC::kInputMenu;
    if(flags[5])return VRIPC::kInputInventory;
    if(flags[2])return VRIPC::kInputMap;
    return VRIPC::kInputGame;
}

} // namespace NativeMenuState

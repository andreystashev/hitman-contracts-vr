#include "game/hud/native_menu_state.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks=0;
void Check(bool condition,const char* description) {
    ++checks;
    if(!condition){std::fprintf(stderr,"FAIL: %s\n",description);std::exit(1);}
}
void KnownTables() {
    // Absolute EXE addresses independently recovered from constructor stores.
    const std::uintptr_t tables[]={0x7210F0,0x721238,0x721380,0x7216B8,
        0x721800,0x721948,0x721A90,0x721BD8,0x721D20,0x721E68,
        0x721FB8,0x722100,0x722248,0x722E50,0x722F98};
    for(std::uintptr_t absolute:tables) {
        Check(NativeMenuState::KnownOsdVtableRva(absolute-0x400000),"constructor-proven OSD subclass is accepted");
        Check(!NativeMenuState::KnownOsdVtableRva(absolute),"absolute pointer cannot be mistaken for an OSD RVA");
        Check(!NativeMenuState::KnownOsdVtableRva(absolute-0x400000+1),"unaligned adjacent vtable byte is rejected");
    }
    const std::uintptr_t unrelated[]={0,0x321070,0x322390,0x323018,0x323D80,0x3207B0,
        static_cast<std::uintptr_t>(-1)};
    for(auto rva:unrelated)Check(!NativeMenuState::KnownOsdVtableRva(rva),"unproven or unrelated vtable stays unknown");
}
void AllFlagCombinations() {
    for(unsigned mask=0;mask<64;++mask) {
        std::uint8_t flags[6]{};
        for(unsigned i=0;i<6;++i)flags[i]=static_cast<std::uint8_t>((mask>>i)&1);
        LONG expected=VRIPC::kInputGame;
        if(mask&((1u<<0)|(1u<<1)|(1u<<3)|(1u<<4)))expected=VRIPC::kInputMenu;
        else if(mask&(1u<<5))expected=VRIPC::kInputInventory;
        else if(mask&(1u<<2))expected=VRIPC::kInputMap;
        Check(NativeMenuState::DecodeFlags(flags)==expected,"all valid overlay combinations use native priority");
    }
    const std::uint8_t asylumPause[6]={1,0,0,0,0,0};
    Check(NativeMenuState::KnownOsdVtableRva(0x321238)&&
        NativeMenuState::DecodeFlags(asylumPause)==VRIPC::kInputMenu,
        "live Asylum OSD pause sample cannot classify as gameplay");
}
void InvalidFlags() {
    for(unsigned field=0;field<6;++field)for(unsigned value=2;value<256;++value) {
        std::uint8_t flags[6]{};flags[field]=static_cast<std::uint8_t>(value);
        Check(NativeMenuState::DecodeFlags(flags)==VRIPC::kInputUnknown,"non-boolean flag is rejected");
    }
    const std::uint8_t flags[6]{};
    Check(NativeMenuState::DecodeFlags(nullptr)==VRIPC::kInputUnknown,"missing flag storage is unknown");
    Check(NativeMenuState::DecodeFlags(flags,5)==VRIPC::kInputUnknown,"truncated flag block is unknown");
    Check(NativeMenuState::DecodeFlags(flags,7)==VRIPC::kInputUnknown,"different layout is not accepted");
}
}

int main() {
    KnownTables();AllFlagCombinations();InvalidFlags();
    std::printf("Native OSD state: %u checks passed.\n",checks);
    return 0;
}

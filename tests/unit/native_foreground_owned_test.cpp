#include "game/character/native_foreground_owned.hpp"
#include <map>
#include <cassert>
#include <cstdio>
#include <type_traits>

int main(){
    using namespace NativeForegroundOwned;
    std::map<std::uintptr_t,std::uintptr_t> memory;
    unsigned reads=0,resolves=0;
    const auto read=[&](auto at,auto& output){++reads;const auto i=memory.find(at);if(i==memory.end())return false;
        output=static_cast<std::remove_reference_t<decltype(output)>>(i->second);return true;};
    const auto resolve=[&](std::uint32_t reference)->std::uintptr_t{++resolves;return reference==10?0x300:reference==20?0x400:0;};
    Roots roots;constexpr std::uintptr_t player=0x1000;
    memory[player+8]=0x100;memory[player+0x344+0x55]=1;memory[player+0x344+0x51]=10;
    memory[player+0x3AC+0x55]=1;memory[player+0x3AC+0x51]=20;
    memory[0x308]=0x200;memory[0x408]=0x500;
    memory[player+0x74]=0x600;memory[0x665]=2;memory[0x669]=20;memory[0x6A1]=999;
    roots.Collect(player,read,resolve);assert(roots.values[0]==0x100&&roots.values[1]==0x200&&roots.values[2]==0x500&&roots.values[3]==0);
    memory[0x750]=0x800;memory[0x850]=0x200;memory[0x950]=0x500;
    assert(roots.Classify(0x100,read)==1);assert(roots.Classify(0x700,read)==2);assert(roots.Classify(0x900,read)==2);
    assert(roots.Classify(0,read)==0&&roots.Classify(0xDEAD,read)==0);
    roots.optic=0x800;assert(roots.Classify(0x700,read)==3&&roots.Classify(0x900,read)==2);
    roots.optic=0;roots.ammo[0]=0x800;
    assert(roots.Classify(0x700,read)==4&&roots.Classify(0x900,read)==2);
    roots.ammo={};
    memory[0xA50]=0xB00;memory[0xB50]=0xA00;assert(roots.Classify(0xA00,read)==0);
    for(unsigned i=0;i<17;++i)memory[0x2000+i*0x100+0x50]=i==16?0x200:0x2100+i*0x100;
    assert(roots.Classify(0x2000,read)==0);
    Cache cache;assert(cache.Classify(roots,0x700,read)==2);const auto before=reads;
    assert(cache.Classify(roots,0x700,read)==2&&reads==before);
    memory[player+0x344+0x55]=0;memory[player+0x3AC+0x55]=0;memory[0x665]=0;
    roots.Collect(player,read,resolve);cache.Clear();assert(cache.Classify(roots,0x700,read)==0&&cache.Classify(roots,0x900,read)==0);
    memory[0x665]=9;const auto old=resolves;roots.Collect(player,read,resolve);assert(resolves==old);
    roots.Collect(0,read,resolve);assert(roots.Classify(0x100,read)==0);
    std::puts("Foreground ownership: body, both hands, referenced children, attachments, foreign/cyclic/deep graphs and frame invalidation passed.");
}

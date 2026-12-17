#pragma once
#include <array>
#include <cstdint>

namespace NativeForegroundOwned {
// Rendered submeshes of referenced items point to their owner's geometry via
// +50. The entry's geometry need not equal the item's referenced root.
struct Roots {
    std::uintptr_t optic=0;
    std::array<std::uintptr_t,11> values{};
    std::array<std::uintptr_t,2> ammo{};
    std::array<std::uintptr_t,2> dragged{};
    void Add(std::uintptr_t root) {
        if(!root)return;
        for(auto value:values)if(value==root)return;
        for(auto& value:values)if(!value){value=root;return;}
    }
    template<class Read,class Resolve>void Collect(std::uintptr_t player,Read read,Resolve resolve) {
        values={};optic=0;std::uintptr_t root=0;
        ammo={};dragged={};
        if(!player||!read(player+8,root)||!root)return;
        Add(root);
        const auto item=[&](std::uint32_t reference){const auto entity=reference?resolve(reference):0;
            std::uintptr_t geometry=0;if(entity&&read(entity+8,geometry))Add(geometry);};
        for(unsigned side=0;side<2;++side){
            const auto hand=player+(side?0x3AC:0x344);std::uint8_t active=0;std::uint32_t reference=0;
            if(read(hand+0x55,active)&&active&&read(hand+0x51,reference))item(reference);
        }
        std::uintptr_t modifier=0;std::uint32_t count=0;
        if(!read(player+0x74,modifier)||!modifier||!read(modifier+0x65,count)||count>8)return;
        for(std::uint32_t i=0;i<count;++i){std::uint32_t reference=0;
            if(read(modifier+0x69+i*0x38,reference))item(reference);}
    }
    // 0 foreign, 1 player, 2 attached item, 3 scope, 4 ammo, 5 dragged actor.
    template<class Read>unsigned Classify(std::uintptr_t geometry,Read read)const {
        std::array<std::uintptr_t,16> seen{};
        for(unsigned n=0;n<seen.size()&&geometry;++n){
            if(optic&&geometry==optic)return 3;
            for(const auto box:ammo)if(box==geometry)return 4;
            for(const auto actor:dragged)if(actor==geometry)return 5;
            for(unsigned i=0;i<values.size();++i)if(values[i]&&values[i]==geometry)return i?2:1;
            for(unsigned i=0;i<n;++i)if(seen[i]==geometry)return 0;
            seen[n]=geometry;if(!read(geometry+0x50,geometry))return 0;
        }
        return 0;
    }
};
// The engine repeats materials on the same geometry within an eye frame.
// Refresh every Present; no persistent pointer identity or allocation here.
struct Cache {
    struct Entry {std::uintptr_t geometry=0;unsigned kind=0;};
    std::array<Entry,1024> entries{};
    void Clear(){entries={};}
    template<class Read>unsigned Classify(const Roots& roots,std::uintptr_t geometry,Read read){
        if(!geometry)return 0;
        auto& entry=entries[(geometry>>4)%entries.size()];
        if(entry.geometry==geometry)return entry.kind;
        entry={geometry,roots.Classify(geometry,read)};return entry.kind;
    }
};
}

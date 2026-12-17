#pragma once
#include "game/core/native_profile.hpp"
#include <array>
#include <cstdint>
#include <cstring>

namespace NativeBriefing {
constexpr unsigned Down=0x100,Up=0x101,Left=0x102,Right=0x103,Select=0x104;
constexpr std::uintptr_t NavigationRva=0xB9C80,SelectRva=0xB9CF0,FocusRva=0xB7D60;
struct Signature {std::uintptr_t rva;unsigned count;std::array<unsigned char,20> bytes;};
inline constexpr std::array<Signature,6> Signatures{{
    {NavigationRva,17,{0x8B,0x44,0x24,4,0x05,0,0xFF,0xFF,0xFF,0x83,0xF8,3,0x56,0x8B,0xF1,0x77,0x49}},
    {0xB9CDA,6,{0x32,0xC0,0x5E,0xC2,4,0}},
    {SelectRva,18,{0x81,0x7C,0x24,4,4,1,0,0,0x75,0x0D,0x8B,1,0xFF,0x90,0x18,2,0,0}},
    {FocusRva,15,{0x53,0x55,0x56,0x8B,0xF1,0x8B,0x46,0x50,0x57,0x8B,0x7C,0x24,0x14,0x3B,0xC7}},
    {0xB7DFC,7,{0x5F,0x5E,0x5D,0x5B,0xC2,4,0}},
    {0x299A0,8,{0x8B,0x49,4,0xE9,0xC8,0x5B,0,0}}
}};
template<class Read>bool CheckSignatures(std::uintptr_t image,Read read){
    for(const auto& signature:Signatures)
        if(!NativeProfile::Match(image,signature.rva,signature.bytes.data(),signature.count,read))return false;
    return true;
}
// Engine/render thread only. Calls the original native widget navigation,
// activation and focus notification methods; never edits focus/UI state.
bool Navigate(std::uintptr_t image,std::uintptr_t osd,unsigned code);

struct Window {std::uint32_t manager=0,root=0,focus=0;};
template<class Read>bool ReferenceGlobals(std::uintptr_t database,Read read,std::uint32_t& windows,std::uint32_t& briefing,bool requireBriefing=true,std::uint32_t* map=nullptr,std::uint32_t* osd=nullptr){
    const auto table=database+0x2C59+0x4008;
    std::uint32_t block=0,last=0,capacity=0,total=0,collection=0;
    // The database wrapper/variables survive part of level teardown. Its
    // native Resolve entry immediately dereferences database+4; never call it
    // while the owned reference collection has already been released.
    if(!database||!read(database+4,collection)||!collection||!read(table+4,block)||!read(table+8,last)||!read(table+0x10,capacity)||
       !read(table+0x14,total)||!capacity||capacity>256||!total||total>4096)return false;
    std::array<std::uint32_t,128> visited{};unsigned blocks=0,records=0;
    while(block&&blocks<visited.size()){
        for(unsigned i=0;i<blocks;++i)if(visited[i]==block)return false;
        visited[blocks++]=block;
        std::uint32_t count=capacity;
        if(block==last&&!read(block+8,count))return false;
        if(count>capacity||count>total-records)return false;
        for(unsigned i=0;i<count;++i){
            std::uint32_t record=0,length=0,size=0;
            if(!read(block+0x10+i*4,record)||!record||!read(record,length)||!read(record+8,size))return false;
            if(size==4&&length==9){std::array<char,9> name{};
                if(!read(record+12,name))return false;
                if(!std::memcmp(name.data(),"rWindows",9)&&!read(record+12+length,windows))return false;
            }else if(size==4&&length==14){std::array<char,14> name{};
                if(!read(record+12,name))return false;
                if(!std::memcmp(name.data(),"rBRIEFINGMENU",14)&&!read(record+12+length,briefing))return false;
            }else if(map&&size==4&&length==11){std::array<char,11> name{};
                if(!read(record+12,name))return false;
                if(!std::memcmp(name.data(),"rIngameMap",11)&&!read(record+12+length,*map))return false;
            }else if(osd&&size==4&&length==5){std::array<char,5> name{};
                if(!read(record+12,name))return false;
                if(!std::memcmp(name.data(),"rOSD",5)&&!read(record+12+length,*osd))return false;
            }
        }
        records+=count;
        if(block==last)return records==total&&windows&&(!requireBriefing||briefing);
        if(!read(block+4,block))return false;
    }
    return false;
}
template<class Read>bool Owned(std::uint32_t widget,std::uint32_t root,Read read){
    std::uint32_t geometry=0,rootGeometry=0;
    if(!widget||!root||!read(widget+8,geometry)||!read(root+8,rootGeometry)||!geometry||!rootGeometry)return false;
    std::array<std::uint32_t,16> visited{};
    for(unsigned depth=0;geometry&&depth<visited.size();++depth){
        std::uint32_t flags=0;
        // Native Hide4B9670 ->43EBD0 ->617E00 sets geometry flag0800.
        if(!read(geometry+0x3C,flags)||(flags&0x800))return false;
        if(geometry==rootGeometry)return true;
        for(unsigned i=0;i<depth;++i)if(visited[i]==geometry)return false;
        visited[depth]=geometry;
        if(!read(geometry+0x50,geometry))return false;
    }
    return false;
}
template<class Read,class Resolve>bool Capture(std::uintptr_t image,std::uintptr_t osd,Read read,Resolve resolve,Window& out){
    std::array<std::uint8_t,6> flags{};std::uint32_t engine=0,database=0,windows=0,briefing=0;
    if(!osd||!read(osd+0xB97,flags)||flags!=std::array<std::uint8_t,6>{0,0,0,1,0,0}||
       !read(NativeProfile::Address(image,0x393DDC),engine)||!read(engine+0xA5,database)||!ReferenceGlobals(database,read,windows,briefing))return false;
    Window next{resolve(database,windows),resolve(database,briefing),0};std::uint32_t table=0,owner=0;
    if(!next.manager||!next.root||!read(next.manager,table)||table!=NativeProfile::Address(image,0x31CC18)||
       !read(next.root,table)||table!=NativeProfile::Address(image,0x31E918)||!read(next.manager+0x50,next.focus)||
       !Owned(next.focus,next.root,read)||!read(next.focus+0x48,owner)||owner!=next.manager||
       !read(next.focus,table)||(table!=NativeProfile::Address(image,0x325E38)&&table!=NativeProfile::Address(image,0x326368)))return false;
    std::uint8_t state=0;
    if(!read(next.focus+0x58,state)||(state&3)!=1)return false;
    out=next;return true;
}

// The shipped Objectives graph has no outgoing link from its last visible
// objective to Details/Back (training hides objectives2..8). Keep its native
// links first, then bridge only this verified gap with native SetFocus.
// Stable native widget names identify controls; localized captions are unused.
template<class Read>std::uint32_t Fallback(const Window& window,unsigned code,std::uintptr_t image,Read read){
    if(code<Down||code>Right)return 0;
    std::array<std::uint32_t,10> choices{};
    struct Node{std::uint32_t object;unsigned depth;};
    std::array<Node,128> pending{};unsigned used=1,scanned=0;
    pending[0]={window.root,0};
    std::array<std::uint32_t,128> visited{};
    while(used){
        const auto node=pending[--used];
        if(scanned==visited.size()||node.depth>4)return 0;
        for(unsigned i=0;i<scanned;++i)if(visited[i]==node.object)return 0;
        visited[scanned++]=node.object;
        std::uint32_t table=0;
        if(!read(node.object,table))return 0;
        if(table==NativeProfile::Address(image,0x325E38)||table==NativeProfile::Address(image,0x326368)){
            std::uint32_t nameAddress=0,owner=0;std::uint8_t state=0;std::array<char,8> name{};
            if(!read(node.object+4,nameAddress)||!read(nameAddress,name)||!read(node.object+0x48,owner)||
               !read(node.object+0x58,state)||owner!=window.manager)return 0;
            if((state&3)==1&&Owned(node.object,window.root,read)){
                unsigned slot=10;
                if(name[0]>='1'&&name[0]<='8'&&!name[1])slot=static_cast<unsigned>(name[0]-'1');
                else if(!std::memcmp(name.data(),"Details",8))slot=8;
                else if(!std::memcmp(name.data(),"Back",5))slot=9;
                if(slot<choices.size()){if(choices[slot])return 0;choices[slot]=node.object;}
            }
        }
        // Text/border widgets do not share Group's child-list layout.
        if(table!=NativeProfile::Address(image,0x31E918)&&table!=NativeProfile::Address(image,0x31C3E0))continue;
        std::uint32_t count=0,geometry=0,parentGeometry=0;
        if(!read(node.object+0x3C,count)||!read(node.object+0x40,geometry)||!read(node.object+8,parentGeometry)||count>128)return 0;
        for(unsigned i=0;i<count;++i){
            std::uint32_t parent=0,child=0;
            if(!geometry||!read(geometry+0x50,parent)||parent!=parentGeometry||!read(geometry+0x54,child)||!child||used==pending.size())return 0;
            pending[used++]={child,node.depth+1};
            if(!read(geometry+0x60,geometry))return 0;
        }
    }
    unsigned current=10;
    for(unsigned i=0;i<choices.size();++i)if(choices[i]==window.focus)current=i;
    if(current==10)return 0;
    const bool forward=code==Down||code==Right;
    for(unsigned step=1;step<choices.size();++step){
        const unsigned index=forward?(current+step)%10:(current+10-step)%10;
        if(choices[index])return choices[index];
    }
    return 0;
}
}

#pragma once
#include "shared/ipc/native_ui_ipc.hpp"
#include "game/core/native_profile.hpp"
#include <array>
#include <algorithm>
#include <cstring>

// Verified Contracts ActionDisplay725668. Portable extraction only: never
// changes selection, entry data, rendering flags or the native E lifecycle.
namespace NativeActionList {
struct Entry {std::uint32_t command=0;char caption[64]{};std::uint32_t extra=0;};
static_assert(sizeof(Entry)==0x48,"Native ActionDisplay entry");
struct State {std::uint32_t count=0,selected=0;std::uint8_t open=0,hidden=0;};
constexpr std::uintptr_t NextRva=0x14EFA0,PreviousRva=0x14F000;
inline unsigned KeepSelectionVisible(unsigned total,unsigned rows,unsigned selected,unsigned first){
    if(!rows||total<=rows)return 0;
    first=std::min(first,total-rows);
    if(selected<first)return selected;
    return selected-first<rows?first:selected-rows+1;
}
template<class Read>bool ReadState(std::uintptr_t display,Read read,State& out){
    State next{};
    if(!read(display+0x6C,next.count)||next.count>128||!read(display+0x267C,next.selected)||
       !read(display+0x2703,next.open)||next.open>1||!read(display+0x2701,next.hidden)||next.hidden>1||
       (next.count&&next.selected>=next.count))return false;
    out=next;return true;
}

// Native v100/v104 implement bounded selection, scrolling, sound and text
// refresh. The caller must also validate command freshness/game context and
// the method signatures before invoking this target on the engine thread.
template<class Read>std::uintptr_t NavigationTarget(std::uintptr_t exe,std::uintptr_t display,int direction,Read read){
    std::uint32_t table=0;State state{};
    if((direction!=-1&&direction!=1)||!display||!read(display,table)||table!=NativeProfile::Address(exe,0x325668)||
       !ReadState(display,read,state)||!state.count||!state.open||state.hidden)return 0;
    return NativeProfile::Address(exe,direction<0?PreviousRva:NextRva);
}
template<class Read,class Convert>bool Capture(std::uintptr_t exe,std::uintptr_t display,Read read,Convert convert,NativeUIIPC::Actions& output){
    NativeUIIPC::Actions next{};std::uintptr_t table=0;State before,after;
    if(!display||!read(display,table)||table!=NativeProfile::Address(exe,0x325668)||!ReadState(display,read,before))return false;
    if(!before.count||!before.open||before.hidden){output=next;return true;}
    std::array<Entry,128> entries{};
    if(!read(display+0x70,entries))return false;
    std::uint32_t hash=(2166136261u^static_cast<std::uint32_t>(display))*16777619u;
    for(unsigned i=0;i<before.count;++i){
        if(!entries[i].caption[0]||!std::memchr(entries[i].caption,0,sizeof(entries[i].caption)))return false;
        const auto* bytes=reinterpret_cast<const unsigned char*>(&entries[i]);
        // The last word and caption padding are native sorting/animation
        // data. They must not revoke a visually identical displayed list.
        const auto length=std::strlen(entries[i].caption);
        for(unsigned b=0;b<sizeof(entries[i].command)+length+1;++b)hash=(hash^bytes[b])*16777619u;
    }
    hash=(hash^before.count)*16777619u;
    next.total=before.count;next.selected=before.selected;
    next.count=std::min(before.count,NativeUIIPC::ActionRows);
    unsigned first=0;
    read(display+0x2678,first);
    next.first=KeepSelectionVisible(before.count,next.count,before.selected,first);
    for(unsigned row=0;row<next.count;++row)
        if(!convert(entries[next.first+row].caption,next.caption[row],NativeUIIPC::ActionCaptionLength)||!next.caption[row][0])return false;
    if(!ReadState(display,read,after)||before.count!=after.count||before.selected!=after.selected||before.open!=after.open||before.hidden!=after.hidden)return false;
    next.valid=next.open=1;next.serial=hash?hash:1;
    if(!NativeUIIPC::ValidActions(next))return false;
    output=next;return true;
}
inline bool Matches(const NativeUIIPC::Actions& live,std::uint32_t serial,std::uint32_t selected){
    return NativeUIIPC::ValidActions(live)&&live.serial==serial&&live.selected==selected;
}
}

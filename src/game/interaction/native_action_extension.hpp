#pragma once
#include "game/core/native_profile.hpp"
#include "native_action_list.hpp"
#include <array>
#include <cstring>

// Verified retail ActionDisplay. Native entries and their sorting keys have
// capacity128; the original E lifecycle and native Cancel remain in charge.
namespace NativeActionExtension {
using NativeActionList::Entry;
using NativeActionList::State;
constexpr std::uint32_t MapId=0xF2564D50u,BriefingId=0xF2564252u,InventoryId=0xF256494Eu;
constexpr std::uint32_t UnpackRifleId=0xF2565246u,UnpackShotgunId=0xF2565347u,PackRifleId=0xF2565052u;
constexpr std::uintptr_t CommitRva=0x14EAC0,RefreshRva=0x14F060,MapRva=0x111EE0;
enum class Request {None,Map,Briefing,Inventory};
enum class Change {Rejected,Unchanged,Changed};
struct DoorPolicy {
    std::uint32_t door=0,peek=0;
    Entry doorEntry{},peekEntry{},container{};
    std::uint32_t Primary()const{return door?door:peek;}
    std::uint32_t Secondary()const{return door?peek:0;}
    const Entry& PrimaryEntry()const{return Primary()==door?doorEntry:peekEntry;}
};
inline bool Container(std::uint32_t command){return command==UnpackRifleId||command==UnpackShotgunId||command==PackRifleId;}
inline bool Reserved(std::uint32_t command){return command==MapId||command==BriefingId||command==InventoryId||Container(command);}
inline Entry Choice(Request request){
    Entry entry{};
    if(request==Request::Inventory){entry.command=InventoryId;std::strcpy(entry.caption,"Inventory");entry.extra=0x3F800000u;}
    else {
        entry.command=request==Request::Map?MapId:BriefingId;
        std::strcpy(entry.caption,request==Request::Map?"Map":"Mission briefing");
        entry.extra=request==Request::Map?0xBF800000u:0xC0000000u;
    }
    return entry;
}
inline bool IsChoice(const Entry& entry,Request request){
    const auto expected=Choice(request);return !std::memcmp(&entry,&expected,sizeof(entry));
}
inline bool Cancel(const Entry& entry){
    // Native CUI55ADCA..55AE0F creates the localized Cancel with command0,
    // priority0. It is not an English-caption heuristic.
    return entry.command==0&&entry.extra==0&&entry.caption[0]&&
        std::memchr(entry.caption,0,sizeof(entry.caption));
}
template<class Read>bool Header(std::uintptr_t image,std::uintptr_t display,Read read,State& state){
    std::uint32_t table=0;
    return display&&read(display,table)&&table==NativeProfile::Address(image,0x325668)&&NativeActionList::ReadState(display,read,state);
}
template<class Read>unsigned Tail(std::uintptr_t display,const State& state,Read read){
    std::array<Entry,2> entries{};
    Entry last{};
    if(state.count>=4&&read(display+0x70+(state.count-1)*sizeof(Entry),last)&&IsChoice(last,Request::Inventory))
        return read(display+0x70,entries)&&
            IsChoice(entries[0],Request::Briefing)&&IsChoice(entries[1],Request::Map)?3:0;
    return state.count>=3&&read(display+0x70+(state.count-2)*sizeof(Entry),entries)&&
        IsChoice(entries[0],Request::Map)&&IsChoice(entries[1],Request::Briefing)?2:0;
}
inline unsigned CancelIndex(unsigned count,unsigned extension){return extension==3?2:count-extension-1;}
inline bool VirtualSelection(const State& state,unsigned extension){
    if(extension==3)return state.selected<2||state.selected==state.count-1;
    return state.selected>=state.count-2;
}

class Extension {
    std::uintptr_t owner=0;
    bool createdCancel=false;
    std::uint8_t originalHidden=0;
    static constexpr unsigned Capacity=128;
    struct Rows {
        std::array<Entry,Capacity> entries{};
        std::array<std::uint32_t,Capacity> sort{};
    } original;
    std::array<unsigned,Capacity> nativeIndex{};
    unsigned originalCount=0,originalCancel=Capacity,orderedCount=0;

    template<class Read,class Write>
    bool WriteList(std::uintptr_t display,const State& state,const Rows& rows,
                   unsigned selected,unsigned count,std::uint8_t hidden,Read read,Write write){
        Rows previous;
        const auto entries=display+0x70,sort=display+0x2470;
        if(!read(entries,previous.entries)||!read(sort,previous.sort))return false;
        if(write(entries,rows.entries)&&write(sort,rows.sort)&&write(display+0x2701,hidden)&&
           write(display+0x267C,selected)&&write(display+0x6C,count))return true;
        write(entries,previous.entries);write(sort,previous.sort);
        write(display+0x2701,state.hidden);write(display+0x267C,state.selected);write(display+0x6C,state.count);
        return false;
    }

    template<class Read,class Write>
    Change Order(std::uintptr_t display,const State& state,const char* localizedCancel,Read read,Write write,DoorPolicy door){
        Rows current;
        if(!read(display+0x70,current.entries)||!read(display+0x2470,current.sort))return Change::Rejected;
        auto cancelAt=Capacity;
        bool hasDoor=false,hasPeek=false;
        for(unsigned i=0;i<state.count;++i){
            const auto& entry=current.entries[i];
            if(Cancel(entry))cancelAt=i;
            if(door.door&&entry.command==door.door)hasDoor=true;
            if(door.peek&&entry.command==door.peek)hasPeek=true;
        }
        Entry cancel{};
        if(cancelAt!=Capacity)cancel=current.entries[cancelAt];
        else{
            if(!localizedCancel||!localizedCancel[0])return Change::Rejected;
            std::size_t length=0;
            while(length<sizeof(cancel.caption)&&localizedCancel[length])++length;
            if(length==sizeof(cancel.caption))return Change::Rejected;
            std::memcpy(cancel.caption,localizedCancel,length+1);
        }
        unsigned sourceCount=state.count;
        const auto missing=hasDoor&&!hasPeek?door.peekEntry:hasPeek&&!hasDoor?door.doorEntry:Entry{};
        const unsigned added=(cancelAt==Capacity?4:3)+(missing.command?1:0)+(door.container.command?1:0);
        if(state.count>Capacity-added)return Change::Rejected;
        if(missing.command){
            current.entries[sourceCount]=missing;
            current.sort[sourceCount++]=missing.extra;
        }
        // ActionDisplay paints successive indices upward. Reverse the engine's
        // priority order so its main action is directly below Inventory.
        Rows view=current;
        view.entries[0]=Choice(Request::Briefing);
        view.entries[1]=Choice(Request::Map);
        view.entries[2]=cancel;
        view.sort[0]=view.entries[0].extra;
        view.sort[1]=view.entries[1].extra;
        view.sort[2]=0;
        nativeIndex.fill(Capacity);
        nativeIndex[2]=cancelAt;
        unsigned at=3;
        if(door.container.command){
            view.entries[at]=door.container;
            view.sort[at++]=door.container.extra;
        }
        const auto append=[&](unsigned index){
            view.entries[at]=current.entries[index];
            view.sort[at]=current.sort[index];
            nativeIndex[at++]=index;
        };
        const auto primary=door.Primary(),secondary=door.Secondary();
        unsigned primaryIndex=Capacity,secondaryIndex=Capacity;
        for(unsigned i=sourceCount;i>0;--i){
            const auto index=i-1;
            if(index==cancelAt)continue;
            const auto command=current.entries[index].command;
            if(primary&&command==primary)primaryIndex=index;
            else if(secondary&&command==secondary)secondaryIndex=index;
            else append(index);
        }
        if(secondaryIndex!=Capacity)append(secondaryIndex);
        if(primaryIndex!=Capacity)append(primaryIndex);
        view.entries[at]=Choice(Request::Inventory);
        view.sort[at]=view.entries[at].extra;
        if(!WriteList(display,state,view,at-1,at+1,0,read,write))return Change::Rejected;
        original=current;originalCount=state.count;originalCancel=cancelAt;orderedCount=at+1;
        return Change::Changed;
    }

    template<class Read,class Write>
    bool RestoreOrder(std::uintptr_t display,const State& state,bool commit,Read read,Write write,
                      unsigned* temporaryCount=nullptr){
        if(owner!=display||state.count!=orderedCount)return false;
        auto count=originalCount;
        auto chosen=nativeIndex[state.selected];
        Rows restored=original;
        const bool expose=chosen==originalCount&&commit&&temporaryCount;
        if(chosen==originalCount){
            if(expose)++count;
            else chosen=originalCancel;
        }
        if(chosen==Capacity)chosen=originalCancel;
        if(chosen==Capacity&&commit){
            Entry cancel;
            if(!read(display+0x70+2*sizeof(Entry),cancel)||!Cancel(cancel))return false;
            chosen=count++;
            restored.entries[chosen]=cancel;
            restored.sort[chosen]=0;
        }
        if(!WriteList(display,state,restored,chosen==Capacity?0:chosen,count,
                      count?0:originalHidden,read,write))return false;
        if(expose)*temporaryCount=originalCount;
        Forget();
        return true;
    }
    template<unsigned N,class Read,class Write>
    bool InstallRows(std::uintptr_t display,const State& state,unsigned first,unsigned selected,
                const std::array<Entry,N>& entries,const std::array<std::uint32_t,N>& priorities,Read read,Write write){
        const auto entryAt=display+0x70+first*sizeof(Entry),sortAt=display+0x2470+first*4;
        std::array<Entry,N> savedEntries{};std::array<std::uint32_t,N> savedSort{};
        if(!read(entryAt,savedEntries)||!read(sortAt,savedSort))return false;
        const std::uint8_t visible=0;
        const std::uint32_t count=first+N;
        if(write(entryAt,entries)&&write(sortAt,priorities)&&write(display+0x2701,visible)&&
           (selected==state.selected||write(display+0x267C,selected))&&write(display+0x6C,count))return true;
        // Count is published last. On a failed write restore our private tail
        // before it can become part of the native list; never exceed capacity.
        write(display+0x6C,state.count);write(display+0x267C,state.selected);
        write(entryAt,savedEntries);write(sortAt,savedSort);write(display+0x2701,state.hidden);
        return false;
    }
public:
    std::uintptr_t Owner()const{return owner;}
    void Forget(){owner=0;orderedCount=0;createdCancel=false;originalHidden=0;}
    bool Ordered()const{return orderedCount!=0;}
    template<class Read,class Write>
    Change Ensure(std::uintptr_t image,std::uintptr_t display,const char* localizedCancel,Read read,Write write,
                  bool inventory=false,DoorPolicy door={}){
        State state;
        if(!Header(image,display,read,state)||!state.open)return Change::Rejected;
        if(const auto count=Tail(display,state,read)){
            Entry cancel{};
            if(!read(display+0x70+CancelIndex(state.count,count)*sizeof(Entry),cancel)||!Cancel(cancel))return Change::Rejected;
            if(count==3&&(!Ordered()||owner!=display))return Change::Rejected;
            if(owner!=display){Forget();owner=display;}
            return Change::Unchanged;
        }
        if(inventory){
            if((state.count&&state.hidden)||(!state.count&&state.selected))return Change::Rejected;
            const auto result=Order(display,state,localizedCancel,read,write,door);
            if(result==Change::Changed){owner=display;originalHidden=state.hidden;}
            return result;
        }
        if(state.count>128-2||(state.count&&state.hidden)||(!state.count&&state.selected))return Change::Rejected;
        Entry cancel{};
        if(state.count){
            if(!read(display+0x70+(state.count-1)*sizeof(Entry),cancel)||!Cancel(cancel))return Change::Rejected;
        }else{
            if(!localizedCancel||!localizedCancel[0])return Change::Rejected;
            std::size_t length=0;while(length<sizeof(cancel.caption)&&localizedCancel[length])++length;
            if(length==sizeof(cancel.caption))return Change::Rejected;
            std::memcpy(cancel.caption,localizedCancel,length+1);
        }
        bool added=false;
        if(!state.count){
            const std::array<Entry,3> entries={cancel,Choice(Request::Map),Choice(Request::Briefing)};
            const std::array<std::uint32_t,3> priorities={0,0xBF800000u,0xC0000000u};
            added=InstallRows<3>(display,state,0,0,entries,priorities,read,write);
        }else{
            const std::array<Entry,2> entries={Choice(Request::Map),Choice(Request::Briefing)};
            const std::array<std::uint32_t,2> priorities={0xBF800000u,0xC0000000u};
            added=InstallRows<2>(display,state,state.count,state.selected,entries,priorities,read,write);
        }
        if(!added)return Change::Rejected;
        owner=display;createdCancel=state.count==0;originalHidden=state.hidden;
        return Change::Changed;
    }
    // Called BEFORE the original native commit returns Entry*. For a virtual
    // choice the original method receives the actual localized Cancel index.
    // The caller still gets the genuine native pointer, never a made-up ID.
    template<class Read,class Write>
    Request PrepareCommit(std::uintptr_t image,std::uintptr_t display,Read read,Write write,
                          unsigned* temporaryCount=nullptr){
        State state;
        if(!Header(image,display,read,state))return Request::None;
        const auto tail=Tail(display,state,read);
        if(!tail)return Request::None;
        if(tail==3){
            Entry chosen{};
            if(!read(display+0x70+state.selected*sizeof(Entry),chosen)||
               !RestoreOrder(display,state,true,read,write,temporaryCount))
                return Request::None;
            for(const auto request:{Request::Inventory,Request::Map,Request::Briefing})
                if(IsChoice(chosen,request))return request;
            return Request::None;
        }
        const std::uint32_t count=state.count-tail;
        const auto cancelIndex=CancelIndex(state.count,tail);
        Entry cancel{};const bool hasCancel=read(display+0x70+cancelIndex*sizeof(Entry),cancel)&&Cancel(cancel);
        const bool virtualChoice=VirtualSelection(state,tail);
        Entry chosen{};
        Request request=Request::None;
        if(virtualChoice&&hasCancel&&read(display+0x70+state.selected*sizeof(Entry),chosen)){
            if(IsChoice(chosen,Request::Inventory))request=Request::Inventory;
            else if(IsChoice(chosen,Request::Map))request=Request::Map;
            else if(IsChoice(chosen,Request::Briefing))request=Request::Briefing;
        }
        // An orphaned virtual choice without its Cancel must return nullptr
        // through the native GetEntry bounds check, rather than execute it.
        const std::uint32_t selected=virtualChoice||state.selected==cancelIndex?(hasCancel?count-1:count):state.selected;
        if(!write(display+0x267C,selected))return Request::None;
        if(!write(display+0x6C,count)){write(display+0x267C,state.selected);return Request::None;}
        Forget();return request;
    }
    // Before a native insertion or removal, restore its sortable source
    // array. The next refresh can rebuild from the new contextual actions.
    template<class Read,class Write>
    bool BeforeMutation(std::uintptr_t image,std::uintptr_t display,Read read,Write write){
        State state;
        if(!Ordered()||owner!=display)return true;
        if(!Header(image,display,read,state)||Tail(display,state,read)!=3){Forget();return true;}
        return RestoreOrder(display,state,false,read,write);
    }
    template<class Read,class Write>
    bool Remove(std::uintptr_t image,Read read,Write write){
        const auto display=owner;State state;
        if(!Header(image,display,read,state)){Forget();return false;}
        const auto tail=Tail(display,state,read);
        if(!tail){Forget();return false;}
        if(tail==3)return RestoreOrder(display,state,false,read,write);
        std::uint32_t count=state.count-tail;
        Entry cancel{};
        const auto cancelIndex=CancelIndex(state.count,tail);
        const bool hasCancel=read(display+0x70+cancelIndex*sizeof(Entry),cancel)&&Cancel(cancel);
        const bool removeCancel=createdCancel&&!state.open&&count==1&&hasCancel;
        if(removeCancel)count=0;
        const std::uint32_t selected=count?((VirtualSelection(state,tail)||state.selected==cancelIndex)?count-1:state.selected):0;
        if(!write(display+0x267C,selected))return false;
        if(!write(display+0x6C,count)){write(display+0x267C,state.selected);return false;}
        if(removeCancel)write(display+0x2701,originalHidden);
        Forget();return true;
    }
};

struct Pending {
    Request request=Request::None;
    std::uintptr_t player=0,osd=0;
    std::uint32_t tick=0;
    void Clear(){*this={};}
    bool Valid(std::uintptr_t ownPlayer,std::uintptr_t ownOsd,std::uint32_t now)const{
        return request!=Request::None&&player==ownPlayer&&osd==ownOsd&&now-tick<=250;
    }
};
}

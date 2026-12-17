#include "game/interaction/native_action_list.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
namespace {
unsigned checks=0;
void Check(bool ok,const char* label){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
constexpr std::uintptr_t Image=0x400000,Display=0x10000;
struct Fixture {
    std::vector<unsigned char> memory=std::vector<unsigned char>(0x2800);
    bool mutate=false;
    template<class T>void Put(unsigned offset,const T& value){std::memcpy(memory.data()+offset,&value,sizeof(value));}
    Fixture(){const std::uintptr_t table=Image+0x325668;Put(0,table);std::uint32_t count=3;Put(0x6C,count);unsigned char open=1;Put(0x2703,open);
        Entry(0,"Open door");Entry(1,"Look through keyhole");Entry(2,"Cancel");}
    void Entry(unsigned index,const char* caption){NativeActionList::Entry entry{};entry.command=264523+index;std::strncpy(entry.caption,caption,63);Put(0x70+index*0x48,entry);}
    template<class T>bool Read(std::uintptr_t at,T& value){if(at<Display||at-Display+sizeof(value)>memory.size())return false;std::memcpy(&value,memory.data()+at-Display,sizeof(value));
        if(mutate&&at==Display+0x70){const std::uint32_t selected=1;Put(0x267C,selected);}return true;}
    bool Capture(NativeUIIPC::Actions& out){return NativeActionList::Capture(Image,Display,[&](std::uintptr_t at,auto& v){return Read(at,v);},
        [](const char* in,wchar_t* wide,unsigned capacity){return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,in,-1,wide,static_cast<int>(capacity))>1;},out);}
};
void NativeCaptionsAndSelection(){
    Fixture f;NativeUIIPC::Actions first{};Check(f.Capture(first)&&NativeUIIPC::ValidActions(first),"read verified native ActionDisplay with real door/keyhole/cancel entries");
    Check(first.total==3&&first.count==3&&first.selected==0&&first.first==0,"native complete action list and current selection copied");
    Check(std::wcscmp(first.caption[0],L"Open door")==0&&std::wcscmp(first.caption[1],L"Look through keyhole")==0&&std::wcscmp(first.caption[2],L"Cancel")==0,"captions are actual native text, including cancel");
    const std::uint32_t second=1;f.Put(0x267C,second);NativeUIIPC::Actions selected{};Check(f.Capture(selected)&&selected.selected==1&&selected.serial==first.serial,"native W/S selection changes highlight without inventing a command");
    Check(!NativeActionList::Matches(selected,first.serial,first.selected)&&NativeActionList::Matches(selected,selected.serial,1),"original render is suppressed only for the actually submitted native selection");
    const std::uint32_t sorting=0x43211234;f.Put(0x70+0x44,sorting);f.memory[0x70+4+50]=123;NativeUIIPC::Actions stable{};
    Check(f.Capture(stable)&&stable.serial==selected.serial,"native sort distance and unused caption padding do not invalidate identical menu content");
    f.Entry(0,"Close door");NativeUIIPC::Actions changed{};Check(f.Capture(changed)&&changed.serial!=first.serial&&!NativeActionList::Matches(changed,first.serial,1),"changed real interaction invalidates old panel rendering lease");
    f.Entry(0,u8"\u041e\u0442\u043a\u0440\u044b\u0442\u044c \u0434\u0432\u0435\u0440\u044c");Check(f.Capture(changed)&&std::wcscmp(changed.caption[0],L"\u041e\u0442\u043a\u0440\u044b\u0442\u044c \u0434\u0432\u0435\u0440\u044c")==0,"localized UTF-8 native caption survives the pointer-free Unicode bridge");
}
void OriginalFallback(){
    for(unsigned kind=0;kind<6;++kind){Fixture f;NativeUIIPC::Actions out{};out.serial=99;
        if(kind==0){const std::uintptr_t wrong=0x725669;f.Put(0,wrong);}
        if(kind==1){const std::uint32_t count=129;f.Put(0x6C,count);}
        if(kind==2){const std::uint32_t selected=3;f.Put(0x267C,selected);}
        if(kind==3)std::memset(f.memory.data()+0x74,'x',64);
        if(kind==4){const unsigned char hidden=2;f.Put(0x2701,hidden);}
        if(kind==5)f.mutate=true;
        Check(!f.Capture(out)&&out.serial==99,"unsupported/incomplete/racing native action data is rejected and leaves original render available");
    }
    for(unsigned kind=0;kind<3;++kind){Fixture f;NativeUIIPC::Actions out{};out.valid=out.open=1;
        if(kind==0){const unsigned char open=0;f.Put(0x2703,open);}
        if(kind==1){const unsigned char hidden=1;f.Put(0x2701,hidden);}
        if(kind==2){const std::uint32_t count=0;f.Put(0x6C,count);}
        Check(f.Capture(out)&&!NativeUIIPC::ValidActions(out)&&!out.open,"native release/hidden/empty list clears the hand panel immediately");
    }
}
void LongList(){
    Fixture f;const std::uint32_t count=128;f.Put(0x6C,count);
    for(unsigned i=0;i<count;++i){char text[64];std::snprintf(text,64,"Native mission choice %u",i);f.Entry(i,text);}
    for(std::uint32_t selected=0;selected<count;++selected){f.Put(0x267C,selected);NativeUIIPC::Actions out{};
        Check(f.Capture(out)&&NativeUIIPC::ValidActions(out)&&out.count==7&&out.first<=selected&&selected<out.first+out.count,"bounded visible hand panel always includes native selection in a128-entry list");
        wchar_t text[64];swprintf(text,64,L"Native mission choice %u",selected);Check(std::wcscmp(out.caption[selected-out.first],text)==0,"scroll window retains exact native selected caption");}
    f.Put(0x2678,3u);
    for(unsigned selected:{3u,6u,9u}){
        f.Put(0x267C,selected);NativeUIIPC::Actions out{};
        Check(f.Capture(out)&&out.first==3&&out.selected==selected,"focus moves within the exported viewport without scrolling the rows");
    }
    Check(NativeActionList::KeepSelectionVisible(count,7,10,3)==4&&
          NativeActionList::KeepSelectionVisible(count,7,2,3)==2,
          "focus beyond either edge scrolls only far enough to reveal the next action");
    NativeUIIPC::Actions invalid{};invalid.valid=invalid.open=1;invalid.serial=1;invalid.total=invalid.count=1;invalid.selected=0;
    Check(!NativeUIIPC::ValidActions(invalid),"wire reader rejects empty action text before hiding original list");
}
void NativeNavigation(){
    Fixture f;auto read=[&](std::uintptr_t at,auto& value){return f.Read(at,value);};
    Check(NativeActionList::NavigationTarget(Image,Display,1,read)==0x54EFA0&&
          NativeActionList::NavigationTarget(Image,Display,-1,read)==0x54F000,"native next/previous resolve to verified no-argument v104/v100 methods");
    for(unsigned kind=0;kind<7;++kind){Fixture bad;
        if(kind==0){const std::uint32_t table=0x725669;bad.Put(0,table);}
        if(kind==1){const std::uint32_t count=129;bad.Put(0x6C,count);}
        if(kind==2){const std::uint32_t count=0;bad.Put(0x6C,count);}
        if(kind==3){const std::uint32_t selected=3;bad.Put(0x267C,selected);}
        if(kind==4){const unsigned char open=0;bad.Put(0x2703,open);}
        if(kind==5){const unsigned char hidden=1;bad.Put(0x2701,hidden);}
        Check(!NativeActionList::NavigationTarget(Image,Display,kind==6?2:1,[&](std::uintptr_t at,auto& value){return bad.Read(at,value);}),"unsupported/closed/hidden/invalid list cannot receive a native selection call");
    }
    using namespace NativeUIIPC;
    Check(ActionDirection(Command::ActionPrevious)==-1&&ActionDirection(Command::ActionNext)==1&&ActionDirection(Command::OpenBriefing)==0,"action and briefing commands cannot be confused");
    Check(BriefingNavigationCode(Command::BriefingUp)==0x101&&BriefingNavigationCode(Command::BriefingDown)==0x100&&
          BriefingNavigationCode(Command::BriefingLeft)==0x102&&BriefingNavigationCode(Command::BriefingRight)==0x103&&
          BriefingNavigationCode(Command::BriefingSelect)==0x104&&BriefingNavigationCode(Command::ActionNext)==0,"briefing bridge uses verified native hexadecimal widget codes without overlapping world actions");
    Check(FreshCommand(47,1000,1000,1250)&&!FreshCommand(47,1000,1000,1251),"native command lease includes250ms boundary and expires immediately after");
    Check(!FreshCommand(0,1000,1000,1100)&&!FreshCommand(47,0,1000,1100)&&!FreshCommand(47,1000,0,1100),"missing producer or heartbeat cannot navigate native actions");
    Check(FreshCommand(47,0xFFFFFFF0u,0xFFFFFFF0u,50)&&!FreshCommand(47,0xFFFFFFF0u,0xFFFFFFF0u,235),"command freshness handles Windows tick wrap without extending its lease");
}
void SubmittedPanelReceipt(){
    Fixture f;NativeUIIPC::Actions live{};Check(f.Capture(live),"receipt fixture captures an actual native list");
    NativeUIIPC::Shared wire;wire.hostPid=47;wire.hostTick=1000;
    wire.actionPanelSerial=static_cast<LONG>(live.serial);wire.actionPanelSelected=static_cast<LONG>(live.selected);
    Check(!NativeUIIPC::ActionPanelVisible(&wire,live,1000),"prepared but unsubmitted wrist content cannot suppress native actions");
    wire.actionPanelTick=1000;
    Check(NativeUIIPC::ActionPanelVisible(&wire,live,1100)&&!NativeUIIPC::ActionPanelVisible(&wire,live,1101),"submitted wrist replacement expires at the100ms tracking boundary");
    ++wire.actionPanelSelected;Check(!NativeUIIPC::ActionPanelVisible(&wire,live,1000),"receipt for a different highlight cannot hide the live selection");--wire.actionPanelSelected;
    ++wire.actionPanelSerial;Check(!NativeUIIPC::ActionPanelVisible(&wire,live,1000),"receipt for a different list cannot hide live interaction text");--wire.actionPanelSerial;
    wire.hostTick=749;Check(!NativeUIIPC::ActionPanelVisible(&wire,live,1000),"stale host heartbeat revokes a newer wrist receipt");
    wire.hostTick=1000;wire.hostPid=0;Check(!NativeUIIPC::ActionPanelVisible(&wire,live,1000),"disconnected host cannot retain native action suppression");wire.hostPid=47;
    wire.version=1;Check(!NativeUIIPC::ActionPanelVisible(&wire,live,1000),"incompatible wire cannot acknowledge native action replacement");wire.version=NativeUIIPC::Version;
    wire.hostTick=wire.actionPanelTick=static_cast<LONG>(0xFFFFFFF0u);
    Check(NativeUIIPC::ActionPanelVisible(&wire,live,50)&&!NativeUIIPC::ActionPanelVisible(&wire,live,85),"receipt lifetime remains bounded across Windows tick wrap");
    Check(!NativeUIIPC::ActionPanelVisible(nullptr,live,1000)&&!NativeUIIPC::ActionPanelVisible(&wire,NativeUIIPC::Actions{},50),"missing bridge or invalid native list never revokes the native fallback");
}
}
int main(){NativeCaptionsAndSelection();OriginalFallback();LongList();NativeNavigation();SubmittedPanelReceipt();std::printf("Native action list: %u checks passed.\n",checks);}

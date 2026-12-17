#include "game/interaction/native_action_extension.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
namespace {
using namespace NativeActionExtension;
constexpr std::uintptr_t Image=0x400000,Display=0x10000;
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
struct Fixture {
    std::vector<unsigned char> memory=std::vector<unsigned char>(0x2800);
    Extension extension;
    unsigned writes=0,failWrite=0;
    template<class T>void Put(unsigned offset,const T& value){std::memcpy(memory.data()+offset,&value,sizeof(value));}
    template<class T>T Get(unsigned offset){T value{};std::memcpy(&value,memory.data()+offset,sizeof(value));return value;}
    template<class T>bool Read(std::uintptr_t address,T& value){
        if(address<Display||address-Display+sizeof(value)>memory.size())return false;
        std::memcpy(&value,memory.data()+address-Display,sizeof(value));return true;
    }
    template<class T>bool Write(std::uintptr_t address,const T& value){
        if(++writes==failWrite||address<Display||address-Display+sizeof(value)>memory.size())return false;
        Put(static_cast<unsigned>(address-Display),value);return true;
    }
    Fixture(){Put(0,std::uint32_t(Image+0x325668));Put(0x2703,std::uint8_t(1));SetList(3);}
    void SetList(unsigned count){
        Put(0x6C,static_cast<std::uint32_t>(count));Put(0x267C,std::uint32_t(0));
        for(unsigned n=0;n<count;++n){
            Entry entry{};entry.command=264523+n;std::snprintf(entry.caption,64,"Native choice %u",n);
            entry.extra=0x42C80000;Put(0x70+n*sizeof(Entry),entry);Put(0x2470+n*4,std::uint32_t(0x42C80000));
        }
        if(count){Entry cancel{};std::strcpy(cancel.caption,"Abbrechen");Put(0x70+(count-1)*sizeof(Entry),cancel);Put(0x2470+(count-1)*4,std::uint32_t(0));}
    }
    Change Ensure(const char* cancel=nullptr,bool inventory=false,DoorPolicy door={}){return extension.Ensure(Image,Display,cancel,
        [&](std::uintptr_t at,auto& value){return Read(at,value);},[&](std::uintptr_t at,const auto& value){return Write(at,value);},inventory,door);}
    Request Commit(unsigned* temporaryCount=nullptr){return extension.PrepareCommit(Image,Display,
        [&](std::uintptr_t at,auto& value){return Read(at,value);},[&](std::uintptr_t at,const auto& value){return Write(at,value);},temporaryCount);}
    bool Remove(){return extension.Remove(Image,
        [&](std::uintptr_t at,auto& value){return Read(at,value);},[&](std::uintptr_t at,const auto& value){return Write(at,value);});}
};
void AppendAndCommit(){
    for(unsigned selected=0;selected<5;++selected){
        Fixture f;const auto originals=f.memory;
        Check(f.Ensure()==Change::Changed&&f.Get<std::uint32_t>(0x6C)==5,"two VR commands append to actual bounded native list");
        Check(!std::memcmp(f.memory.data()+0x70,originals.data()+0x70,3*sizeof(Entry)),"genuine native choices and localized Cancel remain byte-identical and in order");
        Check(IsChoice(f.Get<Entry>(0x70+3*sizeof(Entry)),Request::Map)&&IsChoice(f.Get<Entry>(0x70+4*sizeof(Entry)),Request::Briefing),"Map then Briefing follow the original Cancel");
        Check(f.Get<std::uint32_t>(0x2470+3*4)==0xBF800000u&&f.Get<std::uint32_t>(0x2470+4*4)==0xC0000000u,"native descending sort priorities keep both commands after Cancel0");
        const auto once=f.memory;Check(f.Ensure()==Change::Unchanged&&once==f.memory,"another frame cannot append duplicate commands");
        f.Put(0x267C,static_cast<std::uint32_t>(selected));f.Put(0x2703,std::uint8_t(0));
        const auto request=f.Commit();
        Check(request==(selected==3?Request::Map:selected==4?Request::Briefing:Request::None),"only selected virtual entries request a panel when E commits");
        Check(f.Get<std::uint32_t>(0x6C)==3&&f.Get<std::uint32_t>(0x267C)==(selected<3?selected:2),"original commit receives the same real choice or genuine Cancel index");
    }
}
void EmptyAndCapacity(){
    Fixture empty;empty.SetList(0);empty.Put(0x2701,std::uint8_t(1));
    Check(empty.Ensure()==Change::Rejected&&empty.Get<std::uint32_t>(0x6C)==0,"empty native list needs an actual localized Cancel caption");
    empty.Put(0x267C,std::uint32_t(5));
    Check(empty.Ensure("Annuler")==Change::Rejected&&!empty.Get<std::uint32_t>(0x6C),"stale empty-list selection cannot become an out-of-bounds new menu selection");
    empty.Put(0x267C,std::uint32_t(0));
    Check(empty.Ensure("Annuler")==Change::Changed&&empty.Get<std::uint32_t>(0x6C)==3&&!empty.Get<std::uint8_t>(0x2701),"Map and Briefing are accessible even when there are no world actions");
    const auto cancel=empty.Get<Entry>(0x70);
    Check(Cancel(cancel)&&!std::strcmp(cancel.caption,"Annuler"),"empty-list Cancel uses the engine locale instead of an English identifier");
    empty.Put(0x2703,std::uint8_t(0));Check(empty.Remove()&&!empty.Get<std::uint32_t>(0x6C)&&empty.Get<std::uint8_t>(0x2701)==1,"closing an otherwise empty list restores its original hidden empty state");
    for(unsigned count:{126u,127u,128u}){
        Fixture f;f.SetList(count);const auto original=f.memory;const auto result=f.Ensure();
        Check(count==126?(result==Change::Changed&&f.Get<std::uint32_t>(0x6C)==128):(result==Change::Rejected&&f.memory==original),"native entry and sorting arrays never exceed their verified128-slot capacity");
    }
}
void InvalidAndFailedWrites(){
    for(unsigned kind=0;kind<5;++kind){
        Fixture f;
        if(kind==0)f.Put(0,std::uint32_t(Image+0x325669));
        if(kind==1)f.Put(0x2703,std::uint8_t(0));
        if(kind==2){auto entry=f.Get<Entry>(0x70+2*sizeof(Entry));entry.command=123;f.Put(0x70+2*sizeof(Entry),entry);}
        if(kind==3)f.Put(0x267C,std::uint32_t(3));
        if(kind==4)f.Put(0x2701,std::uint8_t(1));
        const auto original=f.memory;
        Check(f.Ensure()==Change::Rejected&&f.memory==original,"wrong owner/closed/hidden/missing-Cancel/invalid-selected data cannot be modified");
    }
    for(unsigned phase=1;phase<=4;++phase){Fixture f;const auto original=f.memory;f.failWrite=phase;
        Check(f.Ensure()==Change::Rejected&&f.memory==original&&!f.extension.Owner(),"failed entry/sort/visibility/count publication restores the complete prior native state");}
    Fixture duplicate;duplicate.Ensure();duplicate.Put(0x2703,std::uint8_t(0));duplicate.Remove();
    duplicate.SetList(2);duplicate.Put(0x2703,std::uint8_t(1));
    Check(duplicate.Ensure()==Change::Changed&&duplicate.Get<std::uint32_t>(0x6C)==4,"a rebuilt/reopened interaction gets one fresh extension with its own Cancel");
    Fixture orphan;orphan.Ensure();auto bad=orphan.Get<Entry>(0x70+2*sizeof(Entry));bad.command=999;orphan.Put(0x70+2*sizeof(Entry),bad);
    orphan.Put(0x267C,std::uint32_t(4));
    Check(orphan.Commit()==Request::None&&orphan.Get<std::uint32_t>(0x6C)==3&&orphan.Get<std::uint32_t>(0x267C)==3,
          "orphaned private selection becomes the native out-of-bounds nullptr result instead of another world action");
}
void PendingOwnership(){
    Pending pending{Request::Map,47,94,0xfffffff0u};
    Check(pending.Valid(47,94,0xEA)&&!pending.Valid(47,94,0xEB),"deferred native panel request has a250ms lease across tick wrap");
    Check(!pending.Valid(48,94,0x10)&&!pending.Valid(47,95,0x10),"player or OSD ownership change revokes the deferred selection");
    pending.Clear();Check(!pending.Valid(47,94,0x10),"consumed panel selection cannot be replayed");
}
void InventoryAction(){
    Fixture f;
    Check(f.Ensure(nullptr,true)==Change::Changed&&f.Get<std::uint32_t>(0x6C)==6,"inventory adds one actionable row while retaining Map and Briefing");
    Check(f.Get<std::uint32_t>(0x267C)==4&&Cancel(f.Get<Entry>(0x70+2*sizeof(Entry)))&&
          f.Get<Entry>(0x70+4*sizeof(Entry)).command==264523&&f.Get<Entry>(0x70+3*sizeof(Entry)).command==264524&&
          IsChoice(f.Get<Entry>(0x70+1*sizeof(Entry)),Request::Map)&&
          IsChoice(f.Get<Entry>(0x70),Request::Briefing),"inventory sits above the selected main action, followed by other context and lower navigation");
    Check(IsChoice(f.Get<Entry>(0x70+5*sizeof(Entry)),Request::Inventory),"stock action list receives the inventory caption and owned command");
    f.Put(0x267C,std::uint32_t(5));f.Put(0x2703,std::uint8_t(0));
    Check(f.Commit()==Request::Inventory&&f.Get<std::uint32_t>(0x6C)==3&&f.Get<std::uint32_t>(0x267C)==2,
          "inventory commits once and the stock handler gets the genuine Cancel index");
    Check(Cancel(f.Get<Entry>(0x70+2*sizeof(Entry)))&&!f.Get<std::uint32_t>(0x2470+2*4),
          "native Cancel and its sort key are restored before calling the game");
    Fixture door;
    door.Put(0x6C,std::uint32_t(2));
    Check(door.Ensure("Annuler",true)==Change::Changed&&door.Get<std::uint32_t>(0x6C)==6&&door.Get<std::uint32_t>(0x267C)==4,
          "an open door list without native Cancel still starts on the priority action");
    door.Put(0x267C,std::uint32_t(3));
    Check(door.Commit()==Request::None&&door.Get<std::uint32_t>(0x267C)==1&&door.Get<Entry>(0x70+sizeof(Entry)).command==264524,
          "secondary context selection returns the exact native entry before commit");
    Fixture alone;alone.SetList(0);
    Check(alone.Ensure("Abbrechen",true)==Change::Changed&&alone.Get<std::uint32_t>(0x267C)==2&&
          Cancel(alone.Get<Entry>(0x70+2*sizeof(Entry))),"away from context the menu begins on Cancel just below Inventory");
    f.SetList(126);f.Put(0x2703,std::uint8_t(1));
    Check(f.Ensure(nullptr,true)==Change::Rejected&&f.Get<std::uint32_t>(0x6C)==126,"inventory extension respects stock action capacity");
    for(unsigned phase=1;phase<=5;++phase){
        Fixture failure;const auto original=failure.memory;failure.failWrite=phase;
        Check(failure.Ensure(nullptr,true)==Change::Rejected&&failure.memory==original,"a failed inventory layout keeps native rows and selection");
    }
    Fixture posture;
    DoorPolicy policy{264523,264524,posture.Get<Entry>(0x70),posture.Get<Entry>(0x70+sizeof(Entry))};
    Check(posture.Ensure(nullptr,true,policy)==Change::Changed&&posture.Get<std::uint32_t>(0x6C)==6&&
          posture.Get<Entry>(0x70+4*sizeof(Entry)).command==264523&&posture.Get<Entry>(0x70+3*sizeof(Entry)).command==264524,
          "the door stays directly below Inventory with its keyhole below it");
    Check(posture.Ensure(nullptr,true,policy)==Change::Unchanged&&posture.Get<std::uint32_t>(0x267C)==4,
          "the door stays selected while the action menu remains open");
    posture.Put(0x267C,3u);
    Check(posture.Commit()==Request::None&&posture.Get<std::uint32_t>(0x267C)==1&&
          posture.Get<Entry>(0x70+sizeof(Entry)).command==264524,"keyhole commit maps back to the exact original command");
    Fixture carrying;
    carrying.SetList(0);
    DoorPolicy kit;
    kit.container.command=PackRifleId;
    std::strcpy(kit.container.caption,"Pack rifle");
    Check(carrying.Ensure("Cancel",true,kit)==Change::Changed&&carrying.Get<std::uint32_t>(0x267C)==3&&
          Container(carrying.Get<Entry>(0x70+3*sizeof(Entry)).command),
          "a held rifle case action is selected under Inventory when there is no world action");
    Check(carrying.Commit()==Request::None&&carrying.Get<std::uint32_t>(0x6C)==1&&
          Cancel(carrying.Get<Entry>(0x70)),"committing the virtual case action exposes only Cancel to the native selector");
    Fixture single;
    single.Put(0x70+sizeof(Entry),single.Get<Entry>(0x70+2*sizeof(Entry)));single.Put(0x6C,2u);
    Check(single.Ensure(nullptr,true,policy)==Change::Changed&&single.Get<Entry>(0x70+3*sizeof(Entry)).command==264524,
          "when Open is listed alone, its keyhole is inserted below it");
    single.Put(0x267C,3u);
    unsigned originalCount=128;
    Check(single.Commit(&originalCount)==Request::None&&originalCount==2&&single.Get<std::uint32_t>(0x6C)==3&&
          single.Get<std::uint32_t>(0x267C)==2&&single.Get<Entry>(0x70+2*sizeof(Entry)).command==264524,
          "the missing sibling is visible to native Commit for one call and reports its original count");
}
}
int main(){AppendAndCommit();EmptyAndCapacity();InvalidAndFailedWrites();PendingOwnership();InventoryAction();std::printf("Native action extension: %u checks passed.\n",checks);}

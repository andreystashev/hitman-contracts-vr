#include "game/hud/native_briefing.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <cstring>
namespace {
unsigned checks=0;
void Check(bool okay,const char* what){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    void Zero(std::uintptr_t at,unsigned n){for(unsigned i=0;i<n;++i)bytes[at+i]=0;}
    template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(T);++i)bytes[at+i]=p[i];}
    template<class T>bool Read(std::uintptr_t at,T& value)const{auto* p=reinterpret_cast<unsigned char*>(&value);for(unsigned i=0;i<sizeof(T);++i){auto found=bytes.find(at+i);if(found==bytes.end())return false;p[i]=found->second;}return true;}
};
struct Fixture {
    static constexpr std::uintptr_t Image=0x400000,Database=0x10000,Table=Database+0x2C59+0x4008;
    static constexpr std::uint32_t Engine=0x9000,Osd=0x2000,Manager=0x3000,Root=0x4000,Row=0x5000,Details=0x6000,Back=0x7000,Group=0x8000;
    static constexpr std::uint32_t RootGeom=0x20000,RowGeom=0x20100,DetailGeom=0x20200,BackGeom=0x20300,GroupGeom=0x20400;
    Memory memory;
    Fixture(){
        for(auto p:{Engine,Osd,Manager,Root,Row,Details,Back,Group,RootGeom,RowGeom,DetailGeom,BackGeom,GroupGeom})memory.Zero(p,0xC00);
        memory.Put(Image+0x393DDC,Engine);memory.Put(Engine+0xA5,std::uint32_t(Database));memory.Put(Database+4,0x60000u);memory.Put(Osd+0xB9A,std::uint8_t(1));
        memory.Put(Manager,std::uint32_t(Image+0x31CC18));memory.Put(Manager+0x50,Row);
        Object(Root,RootGeom,0,Image+0x31E918);Object(Group,GroupGeom,RootGeom,Image+0x31C3E0);
        Object(Row,RowGeom,RootGeom,Image+0x326368);Object(Details,DetailGeom,GroupGeom,Image+0x325E38);Object(Back,BackGeom,GroupGeom,Image+0x325E38);
        Name(Row,"1");Name(Details,"Details");Name(Back,"Back");
        memory.Put(Root+0x3C,std::uint32_t(2));memory.Put(Root+0x40,RowGeom);memory.Put(RowGeom+0x60,GroupGeom);
        memory.Put(Group+0x3C,std::uint32_t(2));memory.Put(Group+0x40,BackGeom);memory.Put(BackGeom+0x60,DetailGeom);
        memory.Zero(Table,0x20);memory.Zero(0x30000,0x40);memory.Put(Table+4,std::uint32_t(0x30000));memory.Put(Table+8,std::uint32_t(0x30000));
        memory.Put(Table+0x10,std::uint32_t(32));memory.Put(Table+0x14,std::uint32_t(2));memory.Put(0x30008,std::uint32_t(2));
        Record(0x31000,"rWindows",0x111);Record(0x31100,"rBRIEFINGMENU",0x222);
        memory.Put(0x30010,std::uint32_t(0x31000));memory.Put(0x30014,std::uint32_t(0x31100));
    }
    void Object(std::uint32_t at,std::uint32_t geom,std::uint32_t parent,std::uint32_t table){memory.Put(at,table);memory.Put(at+8,geom);memory.Put(at+0x48,Manager);memory.Put(at+0x58,std::uint8_t(1));memory.Put(geom+0x50,parent);memory.Put(geom+0x54,at);}
    void Name(std::uint32_t object,const char* name){const auto p=object+0xB00;memory.Put(object+4,p);memory.Zero(p,8);for(unsigned i=0;i<std::strlen(name);++i)memory.Put(p+i,name[i]);}
    void Record(std::uint32_t at,const char* name,std::uint32_t ref){const auto length=static_cast<std::uint32_t>(std::strlen(name)+1);memory.Zero(at,128);memory.Put(at,length);memory.Put(at+8,std::uint32_t(4));for(unsigned i=0;i<length;++i)memory.Put(at+12+i,name[i]);memory.Put(at+12+length,ref);}
    auto Reader(){return [this](std::uintptr_t at,auto& value){return memory.Read(at,value);};}
    bool Capture(NativeBriefing::Window& window){return NativeBriefing::Capture(Image,Osd,Reader(),[](std::uint32_t database,std::uint32_t ref){return database==Database?(ref==0x111?Manager:ref==0x222?Root:0u):0u;},window);}
    std::uint32_t Next(NativeBriefing::Window window,unsigned code){return NativeBriefing::Fallback(window,code,Image,Reader());}
};
void Selection(){
    Fixture f;NativeBriefing::Window window{};Check(f.Capture(window),"actual native globals, classes, context and focus ancestry validate");
    Check(window.focus==Fixture::Row&&window.manager==Fixture::Manager&&window.root==Fixture::Root,"resolved own native focus is returned");
    Check(f.Next(window,NativeBriefing::Down)==Fixture::Details,"broken objective Down link reaches actual Details button through native fallback plan");
    Check(f.Next(window,NativeBriefing::Right)==Fixture::Details,"right stick traverses controls even with absent native Right link");
    Check(f.Next(window,NativeBriefing::Up)==Fixture::Back,"previous control wraps within owned briefing");
    window.focus=Fixture::Details;Check(f.Next(window,NativeBriefing::Down)==Fixture::Back,"Details advances to Back independent of reverse native child order");
    window.focus=Fixture::Back;Check(f.Next(window,NativeBriefing::Down)==Fixture::Row,"Back wraps to the actual visible objective");
    Check(!f.Next(window,NativeBriefing::Select)&&!f.Next(window,0x105)&&!f.Next(window,100),"activation, cancel and erroneous decimal codes never become focus steps");
    window.focus=Fixture::Row;f.memory.Put(Fixture::Details+0x58,std::uint8_t(2));Check(f.Next(window,NativeBriefing::Down)==Fixture::Back,"native disabled controls are skipped");
    f.memory.Put(Fixture::Back+0x58,std::uint8_t(0));Check(!f.Next(window,NativeBriefing::Down),"native invisible controls and the current control are not selected");
    f.memory.Put(Fixture::Details+0x58,std::uint8_t(1));f.memory.Put(Fixture::GroupGeom+0x3C,std::uint32_t(0x800));
    Check(!f.Next(window,NativeBriefing::Down),"hidden ancestor geometry excludes its buttons");
}
void Guards(){
    for(unsigned kind=0;kind<9;++kind){Fixture f;NativeBriefing::Window window{};
        switch(kind){
        case 0:f.memory.Put(Fixture::Osd+0xB9A,std::uint8_t(0));break;
        case 1:f.memory.Put(Fixture::Osd+0xB97,std::uint8_t(1));break;
        case 2:f.memory.Put(Fixture::RowGeom+0x50,std::uint32_t(0));break;
        case 3:f.memory.Put(Fixture::Row+0x48,std::uint32_t(0xBAD));break;
        case 4:f.memory.Put(Fixture::Manager,std::uint32_t(0));break;
        case 5:f.memory.Put(Fixture::Root,std::uint32_t(0));break;
        case 6:f.memory.Put(Fixture::Row+0x58,std::uint8_t(2));break;
        case 7:f.memory.Put(Fixture::RowGeom+0x50,Fixture::RowGeom);break;
        case 8:f.memory.Put(Fixture::RootGeom+0x3C,std::uint32_t(0x800));break;
        }
        Check(!f.Capture(window),"menu, foreign owner, stale class, disabled, hidden and cyclic focus reject");
    }
    Fixture f;NativeBriefing::Window window{};
    f.memory.Put(Fixture::Table+0x14,std::uint32_t(4097));Check(!f.Capture(window),"unbounded native global table rejects");
    f.memory.Put(Fixture::Table+0x14,std::uint32_t(2));f.memory.Put(0x31100+8,std::uint32_t(8));Check(!f.Capture(window),"missing or stale briefing reference rejects");
    Fixture cycle;cycle.memory.Put(Fixture::Table+8,std::uint32_t(0x39900));cycle.memory.Put(Fixture::Table+0x10,std::uint32_t(2));cycle.memory.Put(Fixture::Table+0x14,std::uint32_t(4));cycle.memory.Put(0x30004,std::uint32_t(0x30000));Check(!cycle.Capture(window),"native variable table cycle rejects without scanning memory");
    Fixture foreign;Check(foreign.Capture(window),"valid fixture restores independently");foreign.memory.Put(Fixture::GroupGeom+0x50,std::uint32_t(0xBAD));Check(!foreign.Next(window,NativeBriefing::Down),"foreign child-list parent never becomes fallback target");
    Fixture badSibling;Check(badSibling.Capture(window),"second independent valid fixture");badSibling.memory.Put(Fixture::BackGeom+0x60,Fixture::BackGeom);Check(!badSibling.Next(window,NativeBriefing::Down),"cyclic subtree rejects bounded fallback");
}
void Signatures(){
    Memory memory;auto read=[&](std::uintptr_t at,auto& value){return memory.Read(at,value);};
    Check(!NativeBriefing::CheckSignatures(Fixture::Image,read),"unreadable native method signatures reject before any call");
    for(const auto& signature:NativeBriefing::Signatures)for(unsigned i=0;i<signature.count;++i)memory.Put(Fixture::Image+signature.rva+i,signature.bytes[i]);
    Check(NativeBriefing::CheckSignatures(Fixture::Image,read),"verified original navigation, select, focus and resolver signatures match");
    for(const auto& signature:NativeBriefing::Signatures){
        memory.Put(Fixture::Image+signature.rva,static_cast<unsigned char>(signature.bytes[0]^1));
        Check(!NativeBriefing::CheckSignatures(Fixture::Image,read),"any incompatible original native method signature fails closed");
        memory.Put(Fixture::Image+signature.rva,signature.bytes[0]);
    }
}
}
int main(){Selection();Guards();Signatures();std::printf("Native briefing: %u checks passed.\n",checks);}

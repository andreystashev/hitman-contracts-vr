#include "game/core/native_reference.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

namespace {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
unsigned checks=0;
void Check(bool okay,const char* message){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
template<class T>void Put(std::uintptr_t at,T value){const auto* bytes=reinterpret_cast<const unsigned char*>(&value);memory[at]={bytes,bytes+sizeof(value)};}
template<class T>bool Read(std::uintptr_t at,T& value){const auto found=memory.find(at);if(found==memory.end()||found->second.size()!=sizeof(value))return false;
    std::memcpy(&value,found->second.data(),sizeof(value));return true;}
}
int main(){
    constexpr std::uintptr_t image=0x400000;
    const auto database=[&](){return NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});};
    Check(!database(),"unreadable engine is not a live reference database");
    Put(image+0x393DDC,0u);Check(!database(),"null engine does not read a low database field");
    Put(image+0x393DDC,0x10000u);Check(!database(),"unreadable database pointer is rejected");
    Put(0x100A5,0u);Check(!database(),"null database is rejected");
    Put(0x100A5,0x20000u);Check(!database(),"unreadable reference collection is rejected");
    Put(0x20004,0u);Check(!database(),"surviving database wrapper without its collection is rejected at scene unload");
    Put(0x20004,0x30000u);Check(database()==0x20000,"native adapters receive the live database wrapper, not its collection");
    Put(0x20004,0u);Check(!database(),"collection release is observed immediately without a cached database lease");
    Put(0x100A5,0x40000u);Put(0x40004,0x50000u);Check(database()==0x40000,"new level can resolve through its new collection");
    memory.erase(0x40004);Check(!database(),"freed collection field is rejected through a failed read");
    std::printf("Native reference lifetime: %u checks passed\n",checks);
}

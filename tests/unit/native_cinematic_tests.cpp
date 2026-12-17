#include "game/camera/native_cinematic.hpp"
#include "shared/ipc/native_ui_ipc.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
namespace {
unsigned checks=0;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(value);++i)bytes[at+i]=p[i];}
    template<class T>bool Read(std::uintptr_t at,T& value)const{auto* p=reinterpret_cast<unsigned char*>(&value);for(unsigned i=0;i<sizeof(value);++i){auto found=bytes.find(at+i);if(found==bytes.end())return false;p[i]=found->second;}return true;}
    void U(std::uintptr_t at,std::uint32_t value){Put(at,value);}
    auto Reader(){return [this](std::uintptr_t at,auto& value){return Read(at,value);};}
};
constexpr std::uintptr_t image=0x400000,data=0x10000000,osd=0x11000000,movie=0x12000000;
constexpr std::uintptr_t engine=0x13000000,db=0x14000000,component=0x15000000,scene=0x16000000;
void Sources(){
    using NativeCinematic::Kind;
    Memory m;m.U(image+0x393E04,data);m.U(data+0x18,osd);m.U(osd,image+0x3216B8);
    m.U(image+0x3216B8+0x13C,image+0x112EF0);m.U(osd+0xB69,0);m.U(image+0x393DDC,engine);
    m.U(engine+0xA5,db);m.U(db+0x6D39,0);m.U(engine+0x1719,scene);m.U(scene,image+0x32B110);m.U(scene+0xE2,0);
    const auto capture=[&]{return NativeCinematic::Capture(image,m.Reader());};
    Check(capture()==Kind::None,"ordinary mission/menu/loading with no native playback is not a cinematic");
    m.U(osd+0xB69,movie);m.U(movie,image+0x32A9F0);
    Check(capture()==Kind::OsdMovie,"mission OSD Bink movie is recognized without a generic VideoPlayer singleton");
    m.U(movie,image+0x32A9F4);Check(capture()==Kind::None,"unrelated OSD pointer is not interpreted as Bink playback");
    m.U(movie,image+0x32A9F0);m.U(osd,image+0x3216BC);
    Check(capture()==Kind::None,"unknown OSD classes cannot expose a false movie handle");
    m.U(osd,image+0x3216B8);m.U(image+0x3216B8+0x13C,image+0x112EF4);
    Check(capture()==Kind::None,"changed OSD movie cleanup ABI rejects cinematic detection");
    m.U(image+0x3216B8+0x13C,image+0x112EF0);
    unsigned reads=0;auto unstable=[&](std::uintptr_t at,auto& value){if(at==osd+0xB69&&++reads==2){m.U(at,0);}return m.Read(at,value);};
    Check(NativeCinematic::Capture(image,unstable)==Kind::None,"movie cleared during capture cannot publish a stale cinematic");
    m.U(db+0x6D39,component);m.U(component,image+0x32AA20);m.U(component+0x148,movie);
    Check(capture()==Kind::VideoComponent,"active native VideoPlayer is recognized independently of mission OSD");
    m.U(component+0x148,0);Check(capture()==Kind::None,"queued or finished component without a movie is not active playback");
    m.U(component+0x148,movie);m.U(component,image+0x32AA24);
    Check(capture()==Kind::None,"unrelated native database singleton is rejected");
    m.U(db+0x6D39,0);m.U(scene+0xE2,0x17000000);
    Check(capture()==Kind::CutSequence,"native IsInCutsequence scene condition recognizes authored cut sequence");
    m.U(scene,image+0x32B9A0);Check(capture()==Kind::CutSequence,"OpenGL renderer shares the native cut-sequence owner");
    m.U(scene+0xE2,0);Check(capture()==Kind::None,"OpenGL renderer alone does not imply a cut sequence");
    m.U(scene+0xE2,0x17000000);
    m.U(scene,image+0x32B114);Check(capture()==Kind::None,"wrong scene class cannot advertise a cut sequence");
    Memory empty;Check(NativeCinematic::Capture(image,empty.Reader())==Kind::None,"unavailable native globals remain inactive");
}
void BridgeFlags(){
    NativeUIIPC::Frame f{};f.tick=100;f.enabled=NativeUIIPC::Enabled;
    Check(NativeUIIPC::Fresh(f,200)&&!NativeUIIPC::MenuAvailable(f,200)&&!NativeUIIPC::CinematicActive(f,200),"fresh UI data alone is neither an active menu nor movie");
    f.enabled|=NativeUIIPC::Cinematic;
    Check(NativeUIIPC::CinematicActive(f,200)&&!NativeUIIPC::MenuAvailable(f,200),"additive v3 cinematic flag selects movie controls without changing layout");
    f.menuRoot=0x12345678;
    Check(!NativeUIIPC::CinematicActive(f,200)&&NativeUIIPC::MenuAvailable(f,200),"actual native window retains navigation priority over underlying movie");
    f.menuRoot=0;Check(!NativeUIIPC::CinematicActive(f,351),"expired movie flag cannot reroute subsequent gameplay buttons");
    f.enabled=NativeUIIPC::Cinematic;
    Check(!NativeUIIPC::Fresh(f,200)&&!NativeUIIPC::CinematicActive(f,200),"capability flag without enabled bit cannot enable an inactive channel");
    Check(sizeof(NativeUIIPC::Frame)==6148&&sizeof(NativeUIIPC::Shared)==6212&&NativeUIIPC::Version==7,"cinematic metadata and held inventory share the fixed UIv7 layout");
}
}
int main(){Sources();BridgeFlags();std::printf("Native cinematic: %u checks passed.\n",checks);}

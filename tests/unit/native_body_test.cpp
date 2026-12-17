#include "game/character/native_body.hpp"
#include "game/character/native_protective_hood.hpp"
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace NativeCameraMath;
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T> void Put(std::uintptr_t at,const T& value) {
        const auto* p=reinterpret_cast<const unsigned char*>(&value);
        for(std::size_t i=0;i<sizeof(T);++i)bytes[at+i]=p[i];
    }
    template<class T> bool Read(std::uintptr_t at,T& value) const {
        T result;auto* p=reinterpret_cast<unsigned char*>(&result);
        for(std::size_t i=0;i<sizeof(T);++i){const auto found=bytes.find(at+i);if(found==bytes.end())return false;p[i]=found->second;}
        value=result;return true;
    }
};
void Check(bool ok,const char* message){if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Close(Vec3 a,Vec3 b){return std::fabs(a.x-b.x)<.001f&&std::fabs(a.y-b.y)<.001f&&std::fabs(a.z-b.z)<.001f;}
void Name(Memory& memory,std::uintptr_t at,const char* name) {
    std::array<char,20> value{};std::strncpy(value.data(),name,value.size()-1);memory.Put(at,value);
}
int main(){
    Memory m;constexpr std::uintptr_t image=0x400000,player=0x10000,base=0x20000,parent=0x21000,
        engine=0x30000,render=0x31000,resource=0x1000000,control=0x40000,manager=0x41000,
        table=0x42000,cache=0x50000,bones=0x51000;
    const Basis identity{{0,0,1},{0,1,0},{1,0,0}};
    const Basis turned{{.6f,0,.8f},{0,1,0},{.8f,0,-.6f}};
    m.Put(player+4,std::uintptr_t(0xDEADBEEF));m.Put(player+8,base);
    m.Put(base,identity);m.Put(base+0x24,Vec3{});m.Put(base+0x50,parent);
    m.Put(parent,turned);m.Put(parent+0x24,Vec3{100,10,200});m.Put(parent+0x50,std::uintptr_t(0));
    m.Put(image+0x393DDC,engine);m.Put(engine+0x18AE,render);m.Put(render+0x20,resource);
    m.Put(base+0x68,std::uint32_t(0x100));m.Put(resource+0x100+0x8C,std::uint32_t(0x1000));
    m.Put(resource+0x100+0x80,std::uint32_t(0x2000));m.Put(resource+0x1000+0x17,std::uint8_t(5));
    m.Put(resource+0x2000+5*0x30+0x24,Vec3{0,157,1});
    m.Put(engine+0x1719,control);m.Put(control+0x9E,manager);m.Put(manager+0x98,table);
    m.Put(base+0x5A,std::uint16_t(0x143));m.Put(table+4*0x143,cache);m.Put(cache+0x38,base);
    m.Put(cache+0x3F,std::uint8_t(72));m.Put(cache+0x48,bones);m.Put(bones+0x90+5*0x30+0x24,Vec3{2,100,-3});
    auto read=[&](auto at,auto& value){return m.Read(at,value);};NativeBody::EyeAnchor anchor;
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor),"animated head readable");
    Check(anchor.animated&&anchor.headIndex==5,"head ID lookup, live cache and +8 BaseGeom");
    Check(Close(anchor.headWorld,{99.8f,110,196.4f}),"animated crouching head transforms through parents");
    std::array<char,sizeof("BombWorker_01_HMas")> outfit{};
    std::strcpy(outfit.data(),"BombWorker_01_HMas");
    m.Put(player+0x58,std::uintptr_t(0x654000));m.Put(0x654000,outfit);
    Check(Close(NativeBody::ProtectiveHoodClearance(player,anchor,100.f,read),{-5.4f,10.5f,-7.2f}),
          "the radiation suit uses a visor-height anchor behind the outer plane");
    Check(Close(NativeBody::ProtectiveHoodClearance(player,anchor,100.f,read,false),{-8.4f,1.8f,-11.2f}),
          "renderers without the mesh cut keep their existing camera clearance");
    anchor.eyes=true;
    Check(Close(NativeBody::ProtectiveHoodClearance(player,anchor,100.f,read),{}),"real eye sockets take precedence over a suit fallback");
    anchor.eyes=false;
    const Vec3 suitForward=NativeBody::FaceForward(anchor);
    const Basis lookingDown{{0,-1,0},{0,0,1},{1,0,0}};
    Check(Close(NativeBody::ProtectiveHoodNeckArc(turned,suitForward,100.f,{},{}),{}),
          "protective suit camera stays at its eye anchor while looking straight ahead");
    Check(Close(NativeBody::ProtectiveHoodNeckArc(lookingDown,suitForward,100.f,Scale(suitForward,4.f),{2,7,-1}),
          {-10.2f,7.f,-13.6f}),"downward suit correction follows the torso axis and accounts for physical forward movement");
    outfit[0]='X';m.Put(0x654000,outfit);
    Check(Close(NativeBody::ProtectiveHoodClearance(player,anchor,100.f,read),{}),"ordinary outfits keep their native eye clearance");
    Name(m,0x654000,"Paramedic_01_HMas");
    Check(Close(NativeBody::ProtectiveHoodClearance(player,anchor,100.f,read),{-3.9f,6.8f,-5.2f}),
          "the rescue outfit without eyes uses its own first-person clearance");
    constexpr std::uintptr_t helmet=0x22000,helmetEntity=0x23000,helmetName=0x24000;
    Name(m,helmetName,"FiremanHelmet");
    m.Put(helmet+0x54,helmetEntity);m.Put(helmetEntity+4,helmetName);m.Put(helmet+0x50,base);
    Check(NativeProtectiveHood::FireHelmetPart(helmet,base,read),"the named helmet belongs to the local suit");
    Check(!NativeProtectiveHood::FireHelmetPart(helmet,parent+8,read)&&
          !NativeProtectiveHood::FireHelmetPart(base,base,read),"foreign helmets and the suit body retain native rendering");
    Name(m,0x654000,"Hitman2");
    constexpr std::uintptr_t rescueTemplate=0x26000,rescueLabel=0x26100;
    Name(m,rescueLabel,"Paramedic_01_HMas");
    m.Put(player+0x1351,rescueTemplate);m.Put(rescueTemplate+4,rescueLabel);
    Check(NativeBody::RescueHelmet(player,read),"the native wardrobe template can identify the fireman independently of the actor label");
    m.Put(player+0x1351,std::uintptr_t(0));
    m.Put(cache+0x38,std::uintptr_t(0x99999));
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.animated,"reused cache owner rejected");
    Check(Close(anchor.headWorld,{100.6f,167,200.8f}),"authored fallback uses root and head height");
    m.Put(cache+0x38,base);m.Put(cache+0x3F,std::uint8_t(5));
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.animated,"bone count boundary rejects cache");
    m.Put(cache+0x3F,std::uint8_t(72));m.Put(bones+0x90+5*0x30+0x24,Vec3{900,100,0});
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.animated,"invalid live pose falls back");
    Check(!anchor.eyes&&Close(anchor.eyeWorld,anchor.headWorld),"missing eye definitions retain checked head fallback");
    constexpr std::uintptr_t definitions=resource+0x3000;
    m.Put(resource+0x100+0x88,std::uint32_t(0x3000));
    m.Put(resource+0x1000+0x48,std::uint8_t(12));m.Put(resource+0x1000+0x46,std::uint8_t(19));
    m.Put(definitions+12*0x30+0xC,std::uint32_t(5));m.Put(definitions+19*0x30+0xC,std::uint32_t(5));
    Name(m,definitions+12*0x30+0x1C,"LEFT_EYE");Name(m,definitions+19*0x30+0x1C,"RIGHT_EYE");
    m.Put(bones+0x90+5*0x30+0x24,Vec3{0,84,-216});
    m.Put(bones+0x90+12*0x30+0x24,Vec3{3,86,-226});
    m.Put(bones+0x90+19*0x30+0x24,Vec3{-3,86,-226});
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.animated,
          "ordinary input still rejects a skeleton far from its model root");
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor,100.f,NativeBody::EyeMotion::Balcony)&&
          anchor.animated&&anchor.eyes&&Close(anchor.eyeLocal,{0,86,-226}),
          "the authored balcony anchor follows the eyes moving beyond the rail before the actor root follows");
    NativeBody::BalconyEyes balcony;
    Check(!balcony.Follow(anchor,1000),"live balcony eyes take precedence over the cached transform");
    m.Put(cache+0x38,std::uintptr_t(0x99999));
    m.Put(parent+0x24,Vec3{103,10,200});
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor,100.f,NativeBody::EyeMotion::Balcony)&&
          balcony.Follow(anchor,1031)&&Close(anchor.eyeWorld,Add(anchor.root.position,NativeBody::Transform(anchor.root.basis,{0,86,-226}))),
          "a temporarily missing pose cache cannot flash the standing anchor mid-jump");
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor,100.f,NativeBody::EyeMotion::Balcony)&&balcony.Follow(anchor,1650)&&
          Close(anchor.eyeLocal,{0,86,-226}),"a longer culled span cannot revert to the standing pose in an active jump");
    for(unsigned tick=1680;tick<=2130;tick+=30){
        NativeBody::ReadEyeAnchor(image,player,read,anchor,100.f,NativeBody::EyeMotion::Balcony);
        balcony.Follow(anchor,tick,true);
    }
    Check(Close(anchor.eyeLocal,{0,157,1}),"landing blends to the standing anchor through a missing pose cache");
    m.Put(cache+0x38,base);m.Put(parent+0x24,Vec3{100,10,200});
    // An actual captured retail pose: HEAD has animated pitch/roll, and the
    // eyes are 14.3 cm away from its pivot. Their orientation is irrelevant
    // to HMD rotation; only their common anatomical position is the anchor.
    const Vec3 liveHead{3.3293669f,154.9772186f,-13.3747625f};
    const Vec3 leftEye{6.4523764f,153.2082520f,-27.8587761f};
    const Vec3 rightEye{-.2814567f,152.0288849f,-27.5500298f};
    const Vec3 eyes{3.0854598f,152.6185684f,-27.7044029f};
    m.Put(bones+0x90+5*0x30+0x24,liveHead);
    m.Put(bones+0x90+12*0x30+0x24,leftEye);m.Put(bones+0x90+19*0x30+0x24,rightEye);
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&anchor.animated&&anchor.eyes,"named animated eye bones accepted");
    Check(Close(anchor.eyeLocal,eyes)&&Close(anchor.headLocal,liveHead),"actual eyes are distinct from the HEAD animation pivot");
    Check(Close(anchor.eyeWorld,{85.845726f,162.618568f,175.985199f}),"eye midpoint follows native reversed X/Z and parent yaw exactly");
    const Vec3 oldAnchor=Add(anchor.headWorld,Vec3{0,6,0});
    Check(std::sqrt(Dot(Subtract(oldAnchor,anchor.eyeWorld),Subtract(oldAnchor,anchor.eyeWorld)))>16.f,"old pivot plus global height is demonstrably outside the eye point");
    // Once a geometry cache belongs to another actor, both points must come
    // from one authored pose, never an animated HEAD plus standing eyes.
    m.Put(resource+0x2000+12*0x30+0x24,Vec3{3.4f,166,-14});
    m.Put(resource+0x2000+19*0x30+0x24,Vec3{-3.4f,166,-14});
    m.Put(cache+0x38,std::uintptr_t(0x99999));
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&anchor.eyes&&!anchor.animated&&Close(anchor.eyeLocal,{0,166,-14}),"standing fallback uses the same verified eye pair");
    m.Put(cache+0x38,base);
    Name(m,definitions+12*0x30+0x1C,"LEFT_EYELID");
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.eyes&&Close(anchor.eyeLocal,liveHead),"lookalike names cannot turn another bone into an eye");
    Name(m,definitions+12*0x30+0x1C,"LEFT_EYE");m.Put(definitions+12*0x30+0xC,std::uint32_t(4));
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.eyes,"eye ID with wrong parent rejected");
    m.Put(definitions+12*0x30+0xC,std::uint32_t(5));
    m.Put(bones+0x90+19*0x30+0x24,Vec3{-35,152,-27});
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.eyes,"implausible inter-eye distance rejected");
    m.Put(bones+0x90+19*0x30+0x24,rightEye);m.Put(resource+0x1000+0x46,std::uint8_t(12));
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&!anchor.eyes,"duplicate eye lookup cannot invent an IPD");
    m.Put(resource+0x1000+0x46,std::uint8_t(19));m.Put(cache+0x3F,std::uint8_t(19));
    Check(NativeBody::ReadEyeAnchor(image,player,read,anchor)&&anchor.animated&&!anchor.eyes,"eye outside live cache is never read as an animated bone");
    m.Put(parent+0x50,base);NativeBody::EyeAnchor before=anchor;
    Check(!NativeBody::ReadEyeAnchor(image,player,read,anchor)&&Close(before.headWorld,anchor.headWorld),"cycle rejected without output mutation");
    std::puts("Native body anchor tests passed.");
}

#include "game/camera/native_camera_owned.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace {
unsigned checks=0;
void Check(bool ok,const char* label){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
struct Memory {
    std::unordered_map<std::uintptr_t,unsigned char> data;
    template<class T>void Set(std::uintptr_t at,T value){const auto* bytes=reinterpret_cast<const unsigned char*>(&value);for(unsigned n=0;n<sizeof(T);++n)data[at+n]=bytes[n];}
    template<class T>bool Read(std::uintptr_t at,T& value)const{unsigned char bytes[sizeof(T)]{};for(unsigned n=0;n<sizeof(T);++n){const auto i=data.find(at+n);if(i==data.end())return false;bytes[n]=i->second;}std::memcpy(&value,bytes,sizeof(T));return true;}
};
}
int main(){
    constexpr std::uint32_t image=0x400000,player=0x10000,manager=0x20000,action=0x30000;
    Memory m;auto read=[&](auto at,auto& value){return m.Read(at,value);};
    auto assembly=[&](){return NativeCameraOwned::SniperAssembly(image,player,read);};
    m.Set(player+0x22D,manager);m.Set(manager,action);m.Set(action,image+0x32460C);m.Set(action+4,0x10000014u);
    m.Set(action+0x10,player);m.Set(action+0x1C,0u);m.Set(action+0x18,0x90000u);m.Set(player+0x145C,0x90000u);
    m.Set(player+0x1460,0xA0000u);m.Set(player+0x1409,static_cast<unsigned char>(1));m.Set(player+0x13F9,static_cast<unsigned char>(1));
    Check(assembly(),"owned active sniper unpack sequence authorizes side observer");
    m.Set(action+0x1C,1u);m.Set(action+0x18,0xA0000u);Check(assembly(),"owned pack sequence also authorizes observer");
    const auto good=m;
    for(const auto bad:{0u,0x10000015u}){m=good;m.Set(action+4,bad);Check(!assembly(),"other native action types retain original camera ownership");}
    m=good;m.Set(action+0x10,player+4);Check(!assembly(),"another actor cannot acquire the player's view");
    m=good;m.Set(action+0x1C,2u);Check(!assembly(),"unknown action subtype rejected");
    m=good;m.Set(action+0x18,0x90000u);Check(!assembly(),"pack cannot use unpack sequence identity");
    m=good;m.Set(player+0x1409,static_cast<unsigned char>(0));Check(!assembly(),"completed assembly releases observer immediately");
    m=good;m.Set(player+0x13F9,static_cast<unsigned char>(0));Check(!assembly(),"inactive action instance is insufficient");
    m=good;m.Set(action,image+0x324610);Check(!assembly(),"similar vtable is not admitted");
    m=good;m.Set(manager,0u);Check(!assembly(),"empty current action queue leaves ordinary FPS");

    using NativeCameraOwned::WorldAction;
    {
        constexpr auto ref=0x40000100u;
        auto& pending=NativeCameraOwned::scriptedAction;
        const auto capture=[&](std::uint32_t now){return NativeCameraOwned::CaptureScriptedAction(player,read,now);};
        m.Set(player+0xBBA,ref);m.Set(player+0x414,std::uint8_t{0});m.Set(player+0x13F9,std::uint8_t{0});
        m.Set(player+0x1405,0);m.Set(player+0x1413,1u);
        Check(NativeCameraOwned::StartScriptedAction(player,ref,action,read,100),"accepted level action waits for the native clip");
        Check(capture(170).kind==WorldAction::None,"taking the prop alone does not acquire the camera");
        m.Set(player+0x1413,3u);m.Set(player+0x13F9,std::uint8_t{1});
        Check(capture(230).kind==WorldAction::None,"level animation must also hold the native camera lease");
        m.Set(player+0x1405,1);
        Check(capture(250).kind==WorldAction::Scripted&&capture(9000).object==action,"stock clip controls the full action duration");
        m.Set(player+0x13F9,std::uint8_t{0});
        Check(capture(9100).kind==WorldAction::None&&!pending.action,"end of the clip returns camera ownership");
        m.Set(player+0x1405,0);m.Set(player+0x1413,1u);
        Check(NativeCameraOwned::StartScriptedAction(player,ref,action,read,9200),"unrelated accepted checks can expire");
        m.Set(player+0x1413,3u);m.Set(player+0x13F9,std::uint8_t{1});m.Set(player+0x1405,1);
        Check(capture(10100).kind==WorldAction::None&&!pending.action,"unrelated later animation cannot claim the accepted action");
        m.Set(player+0x13F9,std::uint8_t{0});m.Set(player+0x1405,0);m.Set(player+0x1413,1u);
        m.Set(player+0xBBA,0x40000200u);
        Check(NativeCameraOwned::StartScriptedAction(player,ref,action,read,10120,true),
              "the hotel inventory action is admitted even with a different last world prompt");
        Check(capture(10190).kind==WorldAction::None,"inventory selection does not itself change the view");
        m.Set(player+0x1413,3u);m.Set(player+0x13F9,std::uint8_t{1});m.Set(player+0x1405,1);
        Check(capture(10200).kind==WorldAction::Scripted,"the stock flower-box camera lease stays first person");
        m.Set(player+0x1413,1u);m.Set(player+0x13F9,std::uint8_t{0});m.Set(player+0x1405,0);
        Check(capture(13000).kind==WorldAction::None&&!pending.action,"unpacking relinquishes the camera as soon as the native clip ends");
        m=good;
    }
    constexpr std::uint32_t ladder=0x50000;
    const auto world=[&](){return NativeCameraOwned::CaptureWorldSequence(image,player,read);};
    const auto climb=[&](){return NativeCameraOwned::CaptureLadder(image,player,read);};
    m.Set(action,image+0x324F28);m.Set(action+4,0x10000024u);
    m.Set(action+8,player);m.Set(action+0xC,0x90000u);m.Set(action+0x10,std::uint8_t{1});
    Check(world().kind==WorldAction::Scripted&&world().object==action,"player's queued prop clip owns the camera");
    m.Set(action+0x10,std::uint8_t{0});
    Check(world().kind==WorldAction::None,"background prop animation does not acquire the camera");
    m.Set(action+0x10,std::uint8_t{1});m.Set(action+8,player+4);
    Check(world().kind==WorldAction::None,"a prop clip for a different actor cannot acquire the camera");
    m.Set(action,image+0x324EB0);m.Set(action+4,0x10000025u);m.Set(action+8,1u);
    m.Set(action+0xC,player);m.Set(action+0x10,0x91000u);m.Set(action+0x14,0x92000u);m.Set(action+0x18,0x93000u);
    Check(world().kind==WorldAction::Scripted&&world().object==action,"borscht job owns both arms while the bottle is attached");
    m.Set(action+8,2u);
    Check(world().kind==WorldAction::Scripted,"borscht job keeps the stock hand pose through the return motion");
    m.Set(action+8,3u);
    Check(world().kind==WorldAction::None,"finished borscht job gives the hands back to tracking");
    m=good;
    for(const auto profile:{ContractsProfile::Id::Legacy174,ContractsProfile::Id::Steam175}){
        NativeProfile::Select(profile);
        m.Set(player+0x148E,ladder);m.Set(ladder,image+0x325320);m.Set(ladder+0x48A,player);
        constexpr std::array<unsigned,3> phases{0x478,0x48E,0x498};
        for(const auto phase:phases){
            for(const auto offset:phases)m.Set(ladder+offset,std::uint8_t(offset==phase));
            Check(world().kind==WorldAction::Ladder&&world().object==ladder,"entry, rungs and dismount share the real ladder identity");
            Check(climb().kind==WorldAction::Ladder&&climb().object==ladder,"the weapon gate can read each owned ladder phase without camera state");
        }
        m.Set(ladder+0x498,std::uint8_t(0));
        Check(world().kind==WorldAction::None,"idle climb modifier leaves ordinary tracking in control");
        Check(climb().kind==WorldAction::None,"the weapon gate releases the idle ladder modifier");
        m.Set(ladder+0x478,std::uint8_t(1));m.Set(ladder+0x48A,player+4);
        Check(world().kind==WorldAction::None,"a foreign climb modifier cannot bind the current camera");
        Check(climb().kind==WorldAction::None,"the weapon gate rejects another actor's ladder modifier");
        m.Set(manager,action);m.Set(action+4,0x10000029u);m.Set(action+8,player);m.Set(action+0x1C,0xA0000u);
        for(const auto table:{0x324F78u,0x324FA4u}){
            m.Set(action,static_cast<std::uint32_t>(NativeProfile::Address(image,table)));
            Check(world().kind==WorldAction::Switch,"both native button animation classes relinquish tracked arms");
        }
        m.Set(action,image+0x324ED8);m.Set(action+4,0x10000025u);m.Set(action+8,1u);
        m.Set(action+0xC,player);m.Set(action+0x10,0xA0100u);m.Set(action+0x14,0xA0200u);
        m.Set(action+0x18,0u);m.Set(action+0x1C,0x40002000u);m.Set(action+0x20,std::uint16_t(0x333u));
        Check(world().kind==WorldAction::Scripted&&world().object==action,
              "the message-target poison job owns the view even without a position marker");
        m.Set(action+0x20,std::uint16_t(0));
        Check(world().kind==WorldAction::None,"a message-target poison job must have an authored completion message");
        m.Set(action+8,player);
        m.Set(action,image+0x324E10);m.Set(action+4,0x10000020u);m.Set(action+0xC,0u);
        Check(world().kind==WorldAction::Balcony&&world().object==action,
              "stock balcony exits that supply no landing guide still own the complete clip");
        m.Set(action,image+0x324CD0);m.Set(action+4,0x10000026u);m.Set(action+0xC,0xA0000u);
        m.Set(action+0x31,std::uint8_t(0));
        Check(world().kind==WorldAction::None,"an ordinary knife swing retains the usual camera");
        m.Set(action+0x31,std::uint8_t(1));
        Check(world().kind==WorldAction::Finisher&&world().object==action,"paired knife clip owns the first-person view");
        m.Set(action,image+0x324BE0);m.Set(action+4,0x10000017u);
        Check(world().kind==WorldAction::Finisher,"paired meathook clip uses the same view");
        m.Set(action,image+0x3244F0);m.Set(action+4,0x1000000Du);
        m.Set(action+0xC,player);m.Set(action+0x10,0xA0000u);m.Set(action+0x24,std::uint8_t(0));
        Check(world().kind==WorldAction::None,"lining up an injection leaves the camera in control");
        m.Set(action+0x24,std::uint8_t(1));
        Check(world().kind==WorldAction::Finisher&&world().victim==0xA0000u,
              "stock syringe job takes over once it starts the paired injection");
        m.Set(action+0xC,player+4);
        Check(world().kind==WorldAction::None,"a different actor's finisher never claims the view");
        m.Set(manager,0u);
        constexpr std::uint32_t data=0xCC000u,wire=0xCE000u;
        m.Set(static_cast<std::uint32_t>(NativeProfile::Address(image,0x393E04)),data);m.Set(data+8,player);
        m.Set(player,image+0x323D80);m.Set(player+0xA25,wire);m.Set(wire,image+0x3253C0);
        m.Set(wire+4,player);m.Set(wire+0x1C,player);m.Set(wire+0x27,player);m.Set(wire+0x10,0xBu);
        m.Set(wire+0x20,std::uint8_t(1));m.Set(wire+0x23,0u);m.Set(wire+0x2F,0xCF000u);
        m.Set(wire+0x2B,0u);
        Check(world().kind==WorldAction::None,"a garrote miss cannot seize the camera");
        m.Set(wire+0x2B,0xA0000u);
        Check(world().kind==WorldAction::Finisher&&world().object==wire&&world().victim==0xA0000u,
              "garrote enters through the paired clip after the native queue has ended");
        m.Set(wire+0x20,std::uint8_t(0));
        Check(world().kind==WorldAction::None,"the garrote's matching animation completion releases the camera");
        m.Set(player+0x133F,0xA0000u);m.Set(player+0x1482,action);m.Set(action,image+0x325240);
        m.Set(action+0x1C,player);m.Set(action+0x20,std::uint8_t(1));m.Set(action+0x5A,player+0x133D);
        Check(world().kind==WorldAction::Lockpick&&world().object==0xA0000u,"the verified lock alignment is owned before the queue starts");
        m.Set(action+0x5A,player+0x133E);
        Check(world().kind==WorldAction::None,"an unrelated alignment cannot take over the lock sequence");
        m.Set(player+0x133F,0u);
        m.Set(player+0xA09,action);m.Set(action,image+0x3251B0);m.Set(action+0x21,player);
        m.Set(action+0x20,std::uint8_t(0));m.Set(player+0xBAE,0x100u);
        Check(world().kind==WorldAction::Vault,"the native wall-climb request owns the pre-animation frame");
        m.Set(player+0xBAE,0x200u);
        Check(world().kind==WorldAction::Vault,"the native window-climb request owns the same movement modifier");
        m.Set(player+0xBAE,0u);m.Set(action+0x20,std::uint8_t(1));
        Check(world().kind==WorldAction::Vault,"the movement modifier owns the rest of the climb");
        m.Set(action+0x20,std::uint8_t(0));
    }
    NativeProfile::Select(ContractsProfile::Id::Legacy174);

    constexpr std::uint32_t leverOwner=0x61000,leverTag=0x62000,actorReference=0x40017F40;
    m.Set(action,image+0x31A310);m.Set(action+4,leverOwner);m.Set(leverOwner+4,leverTag);
    m.Set(leverTag,std::array<char,6>{'L','e','v','e','r',0});m.Set(action+0x3C,6u);m.Set(action+0x40,std::uint16_t(0xC2));
    m.Set(action+0x42,actorReference);m.Set(player+0x1405,0);m.Set(player+0x13F9,std::uint8_t(0));
    Check(!NativeCameraOwned::StartScriptedLever(image,player,action,actorReference+1,read,100),
          "another actor's scripted use command cannot claim the VR arms");
    Check(NativeCameraOwned::StartScriptedLever(image,player,action,actorReference,read,100)&&
          NativeCameraOwned::CaptureScriptedLever(player,read,105).kind==WorldAction::Lever,
          "the stock Pull lever command owns the arms before its animation is evaluated");
    m.Set(player+0x13F9,std::uint8_t(1));
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,150).kind==WorldAction::Lever&&
          NativeCameraOwned::CaptureScriptedLever(player,read,1200).kind==WorldAction::Lever,
          "the lever retains its native arm animation through active scripted playback");
    m.Set(player+0x13F9,std::uint8_t(0));
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,1250).kind==WorldAction::None,
          "completed lever animation returns control to tracked hands");
    Check(NativeCameraOwned::StartScriptedLever(image,player,action,actorReference,read,1300),
          "the same lever starts a fresh animation on a later use");
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,2200).kind==WorldAction::Lever&&
          NativeCameraOwned::scriptedLever.owner==leverOwner,
          "a script-only lever holds the hands through the reach without waiting on the animation queue");
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,2250).kind==WorldAction::None,
          "the script-only reach returns the arms once the movement completes");
    constexpr std::uint32_t leverCaption=0x66000;
    m.Set(action+0x63,leverCaption);m.Set(action+0x42,0x40012240u);
    m.Set(leverCaption,std::array<char,15>{'P','u','l','l',' ','t','h','e',' ','l','e','v','e','r',0});
    m.Set(action+0x3C,0x12u);
    Check(NativeCameraOwned::StartScriptedLever(image,player,action,actorReference,read,8600),
          "a verified Pull the lever action may send the script message to the level");
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,9570).kind==WorldAction::None,
          "the second native scripted action class also releases its reach");

    constexpr std::uint32_t leverJob=0x68000;
    m.Set(manager,leverJob);m.Set(leverJob,image+0x324FCC);m.Set(leverJob+4,0x1000002Du);m.Set(leverJob+8,player);
    Check(NativeCameraOwned::StartScriptedLever(image,player,action,actorReference,read,10000)&&
          NativeCameraOwned::CaptureScriptedLever(player,read,10030).kind==WorldAction::Lever&&
          NativeCameraOwned::scriptedLever.job==leverJob,"the boxed lever binds the verified stock job to its owner");
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,11700).kind==WorldAction::Lever,
          "the stock pull stays first person with no forced camera or generic animation flag");
    m.Set(manager,0u);
    Check(NativeCameraOwned::CaptureScriptedLever(player,read,11730).kind==WorldAction::Lever&&
          NativeCameraOwned::scriptedLever.returnTick==11730&&
          NativeCameraOwned::CaptureScriptedLever(player,read,12090).kind==WorldAction::None,
          "the arms get a short return after the native job exits, then head and controller tracking resume");

    constexpr std::uint32_t source=0xB0000,entity=0xC0000,holder=0xD0000,list=0xE0000,block=0xF0000;
    constexpr std::uint32_t pool=0x110000,gen=0x120000,objects=0x130000,component=0x140000,attachment=0x150000;
    constexpr std::uint32_t handle=0x4000Eu,sourceRef=0x40003B80u,playerRef=0x401580A0u;
    m=Memory{};m.Set(source,image+0x320A28);m.Set(source+0x192,entity);m.Set(entity,image+0x312608);
    m.Set(entity+0x10,holder);m.Set(holder+8,list);m.Set(list,image+0x32C654);m.Set(list+4,block);m.Set(list+8,block);
    m.Set(list+0x10,2u);m.Set(list+0x14,1u);m.Set(list+0x18,1u);m.Set(block+8,1u);m.Set(block+0x10,handle);
    m.Set(image+0x393DD0,pool);m.Set(pool+0x24,gen);m.Set(pool+0x28,objects);m.Set(gen+14*4,0x40000u);m.Set(objects+14*4,component);
    m.Set(component,image+0x320700);m.Set(component+4,entity);m.Set(component+0x1C3,static_cast<unsigned char>(1));
    m.Set(component+0x1C4,sourceRef);m.Set(component+0x50,attachment);m.Set(attachment+0x3C,playerRef);
    const auto resolve=[&](std::uint32_t ref)->std::uintptr_t{return ref==sourceRef?source:ref==playerRef?player:0;};
    auto nvg=[&](){return NativeCameraOwned::Nightvision(image,source,player,read,resolve);};
    Check(nvg(),"retail own active NVG component binds source and actual player's FP attachment");
    auto nvgFp=[&](){return NativeCameraOwned::Nightvision(image,entity,player,read,resolve);};
    Check(nvgFp(),"actual generic FP copy source owns the same active reciprocal NVG overlay");
    const auto valid=m;
    struct Bad32 {std::uint32_t at,value;};
    const Bad32 bad32[]={{source,image+0x320530},{source+0x192,0},{entity,image+0x323D80},{list,image+0x32C658},
        {list+0x10,65},{list+0x14,65},{list+0x18,3},{block+8,3},{gen+14*4,0x80000},{component,image+0x3207B0},
        {component+4,entity+4},{component+0x1C4,playerRef},{component+0x50,0},{attachment+0x3C,sourceRef}};
    for(const auto bad:bad32){m=valid;m.Set(bad.at,bad.value);Check(!nvg(),"stale, foreign, corrupt or unbounded NVG ownership is rejected");}
    m=valid;m.Set(component+0x1C3,static_cast<unsigned char>(0));Check(!nvg()&&!nvgFp(),"native NVG exit clears both endpoint permissions immediately");
    m=valid;m.Set(component+0x1C3,static_cast<unsigned char>(2));Check(!nvg(),"invalid NVG state cannot broaden view ownership");
    m=valid;m.data.erase(attachment+0x3C);Check(!nvg(),"unreadable current-player ownership fails closed");
    m=valid;m.Set(source+0x192,entity+4);Check(!nvg()&&!nvgFp(),"both endpoint paths require actual overlay to point back to its owning FP source");
    m=valid;m.Set(source,image+0x320530);Check(!nvgFp(),"an active binocular reference cannot authorize FP NVG ownership");
    m=valid;m.Set(component+4,entity+4);Check(!nvgFp(),"generic FP source cannot borrow a different controller owner");
    m=valid;m.Set(attachment+0x3C,sourceRef);Check(!nvgFp(),"generic FP ownership requires the current player attachment too");
    m=valid;m.data.erase(source+0x192);Check(!nvgFp(),"unreadable reciprocal NVG link fails closed for an otherwise valid FP camera");
    m=valid;m.Set(entity,image+0x3207B0);Check(nvg()&&nvgFp(),"verified native FP entity subclass retains both matching endpoint routes");
    m=valid;m.Set(entity,image+0x320A28);Check(!nvgFp(),"an unrelated overlay cannot masquerade as the FP source entity");
    m=valid;m.Set(component,image+0x320000);m.Set(list+8,block+0x100);m.Set(list+0x14,64u);m.Set(block+4,block);
    m.Set(block+0x14,0u);Check(!nvg(),"cyclic component blocks terminate without unbounded scan");
    m=valid;Check(!NativeCameraOwned::Nightvision(image,source,player+4,read,resolve)&&
        !NativeCameraOwned::Nightvision(image,entity,player+4,read,resolve),"NVG for another player never owns either current view endpoint");
    std::printf("Native owned camera identities: %u checks passed.\n",checks);
}

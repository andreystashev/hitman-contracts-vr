#include "game/hud/native_ui_data.hpp"
#include "game/hud/wrist_ammo.hpp"
#include <map>
#include <cstdio>
#include <cstdlib>
namespace {
unsigned checks=0;
void Check(bool value,const char* name){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",name);std::exit(1);}}
struct Fixture {
    std::map<std::uintptr_t,unsigned char> memory;
    static constexpr std::uint32_t image=0x400000,player=0x10000,item=0x20000,type=0x30000,ammo=0x40000,vt=0x710000;
    unsigned calls=0,findCalls=0;int reserve=84;std::uint32_t foundAmmo=ammo;
    template<class T>void Put(std::uintptr_t address,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned n=0;n<sizeof(T);++n)memory[address+n]=p[n];}
    template<class T>bool Read(std::uintptr_t address,T& value){auto* p=reinterpret_cast<unsigned char*>(&value);for(unsigned n=0;n<sizeof(T);++n){const auto at=memory.find(address+n);if(at==memory.end())return false;p[n]=at->second;}return true;}
    Fixture(){
        Put(player,image+0x323D80);Put(image+0x323D80+0x478,image+0x811F0);
        Put(player+0x44B,0x60000u);Put(0x60000,image+0x31B208);Put(0x60004,player);Put(image+0x31B208+0x7C,image+0xA1180);
        for(unsigned side=0;side<2;++side){const auto hand=player+(side?0x3AC:0x344);
            Put(hand,image+0x319178);Put(hand+0x56,side?21u:17u);Put(hand+0x55,std::uint8_t(1));Put(hand+0x51,0x111u);}
        Put(item,vt);Put(item+0xC,0x50000u);Put(0x50023,0x1007D2u);Put(item+0x50,0x222u);Put(item+0xA0,0x777u);
        Put(vt+0x274,image+0x76B70);Put(vt+0x27C,image+0x76B80);Put(vt+0x268,image+0x75B50);Put(vt+0x1F8,image+0x74220);
        Put(item+0x4C,0x333u);Put(type,0x720000u);Put(type+0xC,0x50040u);Put(0x50063,0x1007D3u);
        Put(0x720228,image+0x75490);Put(0x720244,image+0x754C0);
        Put(ammo,0x730000u);Put(ammo+0xC,0x50080u);Put(0x500A3,0x1007D8u);Put(ammo+0x50,0x222u);
        Put(0x730230,image+0x78430);Put(item+0x83,std::int32_t(7));
    }
    bool Capture(unsigned side,NativeUIIPC::Ammunition& out){
        return NativeUIData::CaptureAmmo(image,player,side,[this](auto a,auto& v){return Read(a,v);},
            [](std::uint32_t ref){return ref==0x111?item:ref==0x222?player:ref==0x333?type:ref==0x444?ammo:0u;},
            [this](std::uint32_t own,std::uint32_t object){Check(own==player&&object==item,"native reserve lookup receives current player and corresponding firearm");++findCalls;return foundAmmo;},
            [this](std::uintptr_t object){Check(object==ammo,"reserve count uses the actual owned inventory AmmoItem");++calls;return reserve;},out);
    }
};
void ActualAmmo(){
    Fixture f;NativeUIIPC::Ammunition out;
    Check(f.Capture(0,out)&&out.reference==0x111&&out.magazine==7&&out.reserve==84,"left actual magazine and native reserve survive snapshot");
    Check(f.Capture(1,out)&&f.calls==2,"right hand validates its own bone and active slot");
    f.Put(Fixture::item+0xA0,0u);Check(!f.Capture(0,out)&&f.calls==2,"melee/tool ZItemWeapon without native projectile align never shows a gun ammunition panel");f.Put(Fixture::item+0xA0,0x777u);
    f.Put(Fixture::player+0x344+0x55,std::uint8_t(0));Check(!f.Capture(0,out)&&f.calls==2,"holstered item never calls reserve getter");
    f.Put(Fixture::player+0x344+0x55,std::uint8_t(1));f.Put(Fixture::item+0x50,0x999u);Check(!f.Capture(0,out)&&f.calls==2,"NPC or foreign-owner item cannot leak onto hand HUD");
    f.Put(Fixture::item+0x50,0x222u);f.Put(0x730230,0x1234u);Check(!f.Capture(1,out)&&f.calls==2,"unverified native AmmoItem getter is never invoked");
    f.Put(0x730230,Fixture::image+0x78430);f.foundAmmo=0x999u;Check(!f.Capture(1,out)&&f.calls==2,"foreign/missing native reserve object prevents unsafe count call");
    f.foundAmmo=Fixture::ammo;f.Put(Fixture::item+0x83,std::int32_t(-1));Check(!f.Capture(1,out)&&f.calls==2,"invalid magazine prevents reserve call");
    f.Put(Fixture::item+0x83,std::int32_t(0));f.foundAmmo=0;
    // Native WA2000 capacity is6, even when no AmmoSniper exists at all.
    f.Put(0x720258,std::uint32_t(6));Check(f.Capture(1,out)&&out.magazine==0&&out.reserve==0&&f.calls==2,"capacity6 without an inventory AmmoItem publishes empty reserve0");
    f.foundAmmo=Fixture::ammo;f.reserve=6;Check(f.Capture(1,out)&&out.reserve==6,"adding actual six-round AmmoSniper publishes reserve6");
    f.Put(Fixture::ammo+0x50,0x999u);const auto before=f.calls;Check(!f.Capture(1,out)&&f.calls==before,"NPC-owned ammunition cannot become player reserve");f.Put(Fixture::ammo+0x50,0x222u);
    f.Put(0x500A3,0x1007D3u);Check(!f.Capture(1,out)&&f.calls==before,"ammo template is not an inventory AmmoItem");f.Put(0x500A3,0x1007D8u);
    f.Put(Fixture::image+0x323D80+0x478,0x1234u);const auto finds=f.findCalls;Check(!f.Capture(1,out)&&f.findCalls==finds,"unknown player reserve lookup ABI is never called");f.Put(Fixture::image+0x323D80+0x478,Fixture::image+0x811F0);
    f.reserve=-2;Check(!f.Capture(1,out),"invalid native reserve never publishes fabricated ammunition");
    Check(!f.Capture(2,out),"non-hand index rejects");
    for(unsigned index:{0u,1u,2u,3u,42u,45u,46u,47u})Check(NativeUIIPC::WeaponBatch(index),"verified native item/ammo sprite group is bounded");
    for(unsigned index:{43u,44u,48u,49u,50u,51u,54u,55u})Check(!NativeUIIPC::WeaponBatch(index),"unrelated native HUD/actions/vitals groups remain visible to their own policy");
}
void Inspection(){
    NativeUIIPC::Frame frame{};frame.tick=1000;frame.enabled=frame.gameplay=1;frame.ammo[1]={1,47,6,98};
    Hands::TrackingFrame tracking;tracking.present=tracking.mounted=true;
    for(auto* pose:{&tracking.head,&tracking.hands[0].pose,&tracking.hands[1].pose}){pose->tick=1000;pose->orientationValid=pose->positionValid=true;pose->rotation[0]=pose->rotation[4]=pose->rotation[8]=1;}
    tracking.head.position[1]=1.65f;tracking.hands[1].pose.position[1]=1.25f;tracking.hands[1].pose.position[2]=-.45f;
    Check(!WristAmmo::Wanted(frame,tracking,1,1000),"ordinary aiming does not show ammo panel");
    tracking.hands[0].inputValid=true;tracking.hands[0].buttons=0x100;
    Check(WristAmmo::Wanted(frame,tracking,1,1000),"X inspects ammunition without changing native grip");
    tracking.hands[0].buttons=0;const float roll[4]={0,0,.70710678f,.70710678f};Hands::RotationFromQuat(roll,tracking.hands[1].pose.rotation);
    Check(WristAmmo::Wanted(frame,tracking,1,1000),"rolled wrist shows its actual owned weapon magazine");
    Check(!WristAmmo::Wanted(frame,tracking,0,1000),"other unarmed hand receives no fictitious ammo");
    Check(!WristAmmo::Wanted(frame,tracking,1,1101),"expired 6DOF hand hides contextual ammo immediately");
    frame.gameplay=0;Check(!WristAmmo::Wanted(frame,tracking,1,1000),"Map and native menus suppress world ammo overlays");frame.gameplay=1;
    tracking.hands[1].pose.position[2]=.45f;Check(!WristAmmo::Wanted(frame,tracking,1,1000),"rolled controller behind viewer does not leave a floating label");
}
}
int main(){ActualAmmo();Inspection();std::printf("Native UI data: %u checks passed.\n",checks);}

#include "game/weapons/native_two_hand_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeTwoHandMath;
namespace {
unsigned checks=0;
void Check(bool okay,const char* label){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-7f;}
Sample Ready() {
    Sample s;s.player=1;s.weapon=2;s.allowed=true;
    s.hand[1].basis={{-1,0,0},{0,1,0},{0,0,1}};s.hand[1].position={10,140,30};
    s.hand[0].basis={{1,0,0},{0,-1,0},{0,0,1}};s.hand[0].position={10,140,60};
    s.supportValid=true;s.support.position={30,0,0};
    s.support.basis={{0,0,-1},{0,-1,0},{1,0,0}};return s;
}
}
int main() {
    for(const char* name:{"Rifle_AK47_01","Rifle_Sniper_Dragunov_01","Smg_SteyrAug_01","Shotgun_Spas12_01"})
        Check(LongGun(true,true,2,name,std::strlen(name)+1),"real two-hand long-gun template is eligible");
    for(const char* name:{"Hardballer_PICKUP","Gun_Hardballer_PICKUP","Item_Binoculars_01","Rifle_","not_Rifle_AK47_01","rifle_AK47_01"})
        Check(!LongGun(true,true,2,name,std::strlen(name)+1),"paired pistols, tools, fake prefixes and empty names remain excluded");
    Check(!LongGun(false,true,2,"Rifle_AK47_01",14)&&!LongGun(true,false,2,"Rifle_AK47_01",14)&&
        !LongGun(true,true,1,"Rifle_AK47_01",14),"class, valid projectile and actual native hands2 are independent requirements");
    char unterminated[64];std::memset(unterminated,'A',sizeof(unterminated));std::memcpy(unterminated,"Rifle_",6);
    Check(!LongGun(true,true,2,unterminated,sizeof(unterminated)),"bounded template names require an actual terminator");
    Gesture g;Settings settings;auto s=Ready();s.grip=.8f;
    Check(!g.Tick(settings,s).active&&!g.armed,"already held grip cannot capture after startup");
    s.grip=0;Check(!g.Tick(settings,s).active&&g.armed,"physical neutral arms the next support edge");
    s.grip=.8f;auto out=g.Tick(settings,s);
    Check(out.active&&out.captured,"fresh near-foregrip left-grip edge captures support");
    Check(!std::memcmp(&out.hand[1].position,&s.hand[1].position,sizeof(Vec3)),"support never translates the right weapon wrist");
    Check(Near(out.hand[1].basis.right,{0,0,1})&&Near(out.hand[0].position,{10,140,60}),"native wrist retains authored support distance");
    Check(Near(out.hand[0].basis.up,Transform(out.hand[1].basis,s.support.basis.up)),"support uses the native weapon hold wrist rotation");
    s.hand[0].position={30,150,60};out=g.Tick(settings,s);
    const auto line=Subtract(s.hand[0].position,s.hand[1].position);const auto direction=Scale(line,1/std::sqrt(Dot(line,line)));
    Check(out.active&&!out.captured&&Near(out.hand[1].basis.right,direction),"moving the support hand rotates the held rifle toward the real hand line");
    Check(Near(out.hand[0].position,Add(s.hand[1].position,Scale(direction,30))),"support stays at the bounded weapon-relative anchor");
    g.Reset();s=Ready();s.support.position={24,-4,7};
    s.hand[0].position=Add(s.hand[1].position,Transform(s.hand[1].basis,s.support.position));
    s.grip=0;g.Tick(settings,s);s.grip=1;out=g.Tick(settings,s);
    Check(out.active&&Near(out.hand[0].position,s.hand[0].position),"off-axis authored foregrip fits actual native weapon rather than a universal30cm point");
    Check(Near(out.hand[1].basis.right,s.hand[1].basis.right),"native on-socket grip does not bias barrel direction toward the offset wrist line");
    s.hand[0].position=Add(s.hand[1].position,{10,14,26});out=g.Tick(settings,s);
    const auto actual=Subtract(out.hand[0].position,out.hand[1].position),physical=Subtract(s.hand[0].position,s.hand[1].position);
    const auto actualUnit=Scale(actual,1/std::sqrt(Dot(actual,actual))),physicalUnit=Scale(physical,1/std::sqrt(Dot(physical,physical)));
    Check(out.active&&Near(actualUnit,physicalUnit)&&std::fabs(std::sqrt(Dot(actual,actual))-std::sqrt(Dot(s.support.position,s.support.position)))<1e-5f,
        "bimanual rotation preserves native foregrip height/lateral offset and length while following both controllers");
    g.Reset();s=Ready();s.hand[0].position.x+=12;
    g.Tick(settings,s);s.grip=1;out=g.Tick(settings,s);
    Check(out.captured&&Near(out.hand[1].basis.right,s.hand[1].basis.right)&&Near(out.hand[0].position,Ready().hand[0].position),
        "off-center grab leaves the rifle aim steady and seats the support hand on the foregrip");
    const Vec3 capturedLine{30,0,-12};
    s.hand[0].position.x+=10;out=g.Tick(settings,s);
    auto steeredLine=Transform(out.hand[1].basis,capturedLine);
    const auto newLine=Subtract(s.hand[0].position,s.hand[1].position);
    Check(out.active&&out.hand[1].basis.right.x>.2f&&Near(Scale(steeredLine,1/std::sqrt(Dot(steeredLine,steeredLine))),
        Scale(newLine,1/std::sqrt(Dot(newLine,newLine)))),"moving the support hand still steers relative to the off-center grab");
    const auto heldPose=out;
    s.support.position={38,-6,2};s.support.basis=Ready().hand[1].basis;
    out=g.Tick(settings,s);
    Check(out.active&&Near(out.hand[1].basis.right,heldPose.hand[1].basis.right)&&Near(out.hand[0].position,heldPose.hand[0].position)&&
        Near(out.hand[0].basis.up,heldPose.hand[0].basis.up),"idle pose updates cannot move the foregrip socket while it is held");
    s.grip=0;g.Tick(settings,s);s.grip=1;
    s.hand[0].position=Add(s.hand[1].position,Transform(s.hand[1].basis,s.support.position));out=g.Tick(settings,s);
    Check(out.captured&&Near(out.hand[0].position,s.hand[0].position)&&Near(out.hand[0].basis.up,Transform(s.hand[1].basis,s.support.basis.up)),
        "a new Grip uses the current authored foregrip pose");
    s=Ready();s.grip=0;g.Reset();g.Tick(settings,s);s.grip=1;g.Tick(settings,s);
    s.grip=.4f;Check(g.Tick(settings,s).active,"grip hysteresis tolerates normal analog jitter");
    s.grip=.2f;out=g.Tick(settings,s);Check(!out.active&&out.released&&g.armed,"physical release immediately drops only foregrip support and rearms a fresh grab");
    s.grip=.8f;out=g.Tick(settings,s);Check(out.active&&out.captured&&!g.armed,"a second physical grip press grabs the nearby foregrip again");
    Check(g.Tick(settings,s).active,"holding grip retains support without toggling it off");
    s.grip=0;g.Tick(settings,s);
    s=Ready();s.grip=.8f;s.hand[0].position={80,140,60};out=g.Tick(settings,s);
    Check(!out.active&&out.rejected,"press away from the foregrip cannot capture a long gun remotely");
    s.hand[0].position=Ready().hand[0].position;
    Check(!g.Tick(settings,s).active,"moving a held grip into range is not a new rising edge");
    s.grip=0;g.Tick(settings,s);s.grip=.8f;Check(g.Tick(settings,s).active,"release and a fresh near press can capture again");
    s.weapon=3;out=g.Tick(settings,s);Check(out.released&&!out.active&&!g.armed,"weapon swaps cancel support and require neutral");
    s.grip=0;g.Tick(settings,s);s.grip=.8f;g.Tick(settings,s);s.allowed=false;
    out=g.Tick(settings,s);Check(out.released&&!out.active&&!g.armed,"focus, menu or tracking loss releases support");
    s.allowed=true;Check(!g.Tick(settings,s).active,"returning from a menu while grip is held cannot recapture");
    s.grip=0;g.Tick(settings,s);s.grip=.8f;g.Tick(settings,s);s.hand[0].position={10,140,111};
    Check(g.Tick(settings,s).released,"support outside80cm breaks the latch");
    for(float separation:{.01f,.119f,.801f,2.f}) {
        g.Reset();s=Ready();s.hand[0].position=Add(s.hand[1].position,{0,0,separation*100});s.grip=0;g.Tick(settings,s);
        s.grip=1;Check(!g.Tick(settings,s).active,"degenerate or excessively wide hand separation cannot constrain a gun");
    }
    for(Vec3 d: {Vec3{1,0,0},Vec3{0,1,0},Vec3{0,0,-1},Vec3{-1,-2,3},Vec3{.001f,0,-1}}) {
        CameraPose result;const auto source=Ready().hand[1];
        Check(AimSupport(source,{1,0,0},d,result)&&ValidatePose(result),"proper direction rotation preserves reflected native F/U/R handedness");
        const auto normalized=Scale(d,1/std::sqrt(Dot(d,d)));
        Check(Near(result.basis.right,normalized)&&Near(result.position,source.position),"vertical/backward support does not invert the gun or move its socket");
    }
    g.Reset();s=Ready();s.grip=0;g.Tick(settings,s);s.grip=1;s.hand[0].position.x=std::numeric_limits<float>::quiet_NaN();
    Check(!g.Tick(settings,s).active&&!g.armed,"corrupt tracking cannot retain a support latch");
    Check(!Valid({100,.01f,.2f})&&!Valid({100,.3f,2})&&!Valid({0,.3f,.2f}),"unsafe foregrip/radius/world scale is rejected");
    for(Vec3 anchor:{Vec3{0,-30,0},Vec3{-30,0,0},Vec3{30,40,0},Vec3{90,0,0}}){
        s=Ready();s.support.position=anchor;s.grip=0;g.Reset();g.Tick(settings,s);s.grip=1;
        Check(!g.Tick(settings,s).active,"resting/backward/implausible original arm pose cannot become a fake foregrip");
    }
    s=Ready();s.supportValid=false;s.grip=0;g.Reset();g.Tick(settings,s);s.grip=1;
    Check(!g.Tick(settings,s).active,"missing native authored socket has no guessed fixed-distance fallback");
    std::printf("Native two-hand support math: %u checks passed.\n",checks);
}

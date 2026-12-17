#include "game/camera/native_camera_height.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <vector>
using namespace NativeCameraHeight;
struct Memory {
 std::map<std::uintptr_t,std::vector<unsigned char>> blocks;
 template<class T>void Set(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);blocks[at]={p,p+sizeof(T)};}
 template<class T>bool Read(std::uintptr_t at,T& output){auto i=blocks.find(at);if(i==blocks.end()||i->second.size()!=sizeof(T))return false;std::memcpy(&output,i->second.data(),sizeof(T));return true;}
};

namespace {unsigned checks=0;void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}}
int main(){
    Anchor anchor;float y=0;bool settled=false;
    const Pose neutral{true,true,true,167.194f,2.18f};
    Check(Stance(0,0)==0&&Stance(0x400,0)==4&&Stance(0,8)==2&&Stance(0,2)==1&&Stance(0x400,10)==7,
        "native posture bits remain distinct; hit/reload/movement flags cannot change stance");
    Check(Stance(0xfffbfbff,0xfffffff0,0xffffffdf)==0,"all unrelated actor/request/movement bits leave eye-height stance unchanged");
    Check(Stance(0,0,0x20)==8&&Stance(0,1)==8&&Stance(0,4)==8&&Stance(0x400,10,0x20)==15,
        "actual native crouch movement bit and requested crouch bits own slots independent of sneak");
    for(unsigned t=0;t<=200;t+=20)Check(anchor.Apply(1,2,0,166,t,100,y,settled),"standing eyes measured from actual native anatomy");
    Check(settled&&std::fabs(y-166)<.001f,"settled standing height is calibrated without guessed forward/up offsets");
    for(float hit:{145.f,112.f,80.f,140.f,165.f}) {
        Check(anchor.Apply(1,2,0,hit,anchor.tick+20,100,y,settled)&&settled&&std::fabs(y-166)<.001f,
            "taking repeated hits cannot drag HMD up/down through native head animation");
        Check(std::fabs((y+40)-(166+40))<.001f,"actor-root floor/stairs/elevator travel remains live outside local eye anchor");
    }
    for(unsigned t=320;t<=960;t+=20)Check(anchor.Apply(1,2,8,110,t,100,y,settled),"deliberate native crouch gets its own measured eye height");
    Check(settled&&std::fabs(y-110)<.001f,"native button crouch still lowers view to its true settled eyes");
    for(unsigned t=980;t<=1500;t+=20)Check(anchor.Apply(1,2,0,166,t,100,y,settled),"standing again returns to separately remembered standing height");
    Check(std::fabs(y-166)<.001f,"camera finishes a stance transition without hit-reaction bob");
    Check(anchor.Apply(1,3,0,173,1520,100,y,settled)&&!settled&&y==173,"outfit/primitive replacement measures its own anatomy");
    Check(anchor.Apply(9,3,0,169,1540,100,y,settled)&&!settled&&y==169,"mission/player replacement cannot inherit a stale height");
    const auto before=anchor;
    Check(!anchor.Apply(9,3,0,std::numeric_limits<float>::quiet_NaN(),1560,100,y,settled)&&anchor.current==before.current,
        "invalid native eyes do not partially mutate anchor");
    Anchor interrupted;
    for(unsigned t=0;t<=160;t+=20)Check(interrupted.Apply(10,20,0,112,t,100,y,settled),
        "initial hit-pose calibration can be reproduced without a game");
    Check(settled&&interrupted.height[0]==112,"regression begins with learned112cm hit height");
    for(unsigned t=180;t<680;t+=20) {
        interrupted.Apply(10,20,0,166,t,100,y,settled,neutral);
        Check(interrupted.height[0]==112,"higher eye height cannot rewrite a learned slot before500ms");
    }
    interrupted.Apply(10,20,0,166,680,100,y,settled,neutral);
    Check(interrupted.height[0]==166&&y>112&&y<166,
        "sustained166cm eyes recover initial112cm reference after500ms with a bounded camera transition");
    for(unsigned t=700;t<=1100;t+=20)interrupted.Apply(10,20,0,166,t,100,y,settled,neutral);
    Check(y==166,"recovered camera finishes its upward transition at actual standing height");
    for(float hit:{112.f,90.f,150.f,165.f}) {
        interrupted.Apply(10,20,0,hit,interrupted.tick+20,100,y,settled);
        Check(interrupted.height[0]==166&&y==166,"subsequent hit dips cannot lower recovered standing reference");
    }
    for(unsigned t=1200;t<=1900;t+=20)interrupted.Apply(10,20,8,110,t,100,y,settled);
    Check(interrupted.height[8]==110&&interrupted.height[0]==166&&y==110,
        "upward recovery cannot transfer standing height into the independent crouch slot");
    Anchor transient;
    for(unsigned t=0;t<=160;t+=20)transient.Apply(11,21,0,166,t,100,y,settled);
    for(unsigned t=180;t<500;t+=20)transient.Apply(11,21,0,180,t,100,y,settled);
    transient.Apply(11,21,0,166,500,100,y,settled);
    Check(transient.height[0]==166&&!transient.recovering,"short upward reaction cannot promote calibrated height");
    for(unsigned t=520;t<=1200;t+=20)transient.Apply(11,21,0,167.9f,t,100,y,settled);
    Check(transient.height[0]==166,"idle motion below2cm cannot drift the standing reference upward");
    Anchor low;
    for(unsigned t=0;t<=160;t+=20)low.Apply(12,22,0,161.473f,t,100,y,settled);
    for(unsigned t=180;t<680;t+=20) {
        low.Apply(12,22,0,166.207f,t,100,y,settled,neutral);
        Check(low.height[0]==161.473f,"observed4.734cm eye error still requires sustained recovery");
    }
    low.Apply(12,22,0,166.207f,680,100,y,settled,neutral);
    Check(low.height[0]==166.207f,"observed sub5cm baseline error recovers to the actual native eyes");
    for(unsigned t=700;t<=1100;t+=20)low.Apply(12,22,0,166.207f,t,100,y,settled,neutral);
    Check(y==166.207f,"persistent collar-height error no longer survives for the whole mission");
    for(unsigned t=1120;t<=2100;t+=20)low.Apply(12,22,0,161.473f,t,100,y,settled);
    Check(low.height[0]==166.207f&&y==166.207f,"a sustained downward hit pose cannot undo recovered anatomical height");
    // Captured retail47 named neutral and posed bones, in model centimetres.
    using namespace NativeCameraMath;
    Anatomy authored{{0,167.1941f,-10.663f},{0,157.5163f,.1676f},{0,150.7333f,.7426f},{0,117.0686f,-.2939f}};
    Vec3 head{-1.2204f,157.3987f,.5557f},eye{-.5058f,166.2198f,-10.9612f};
    Vec3 neck{-1.0083f,150.5947f,.5263f},spine{.0374f,116.9307f,.7277f};
    const auto real=CheckPose(authored,head,eye,neck,spine,0,100);
    Check(real.valid&&real.eligible&&real.standing&&real.tolerance>2&&real.tolerance<2.3f,
        "actual166.22cm native upright pose matches outfit anatomy and supplies size-derived tolerance");
    auto liftedEye=eye;liftedEye.y=171.695f;
    const auto lookingUp=CheckPose(authored,head,liftedEye,neck,spine,0,100);
    Check(lookingUp.valid&&!lookingUp.eligible,"head look-up elevation cannot be a neutral standing calibration");
    const Vec3 raise{0,5.6f,0};
    const auto script=CheckPose(authored,Add(head,raise),Add(eye,raise),Add(neck,raise),Add(spine,raise),0,100);
    Check(script.valid&&!script.eligible,"even a long completely upright scripted lift is outside actual standing anatomy");
    auto bentNeck=neck;bentNeck.z+=15;
    Check(!CheckPose(authored,head,eye,bentNeck,spine,0,100).eligible,"damaged/bent torso cannot certify a neutral pose");
    const Vec3 lower{0,-56,0};
    const auto crouch=CheckPose(authored,Add(head,lower),Add(eye,lower),Add(neck,lower),Add(spine,lower),8,100);
    Check(crouch.valid&&crouch.eligible&&!crouch.standing,"actual requested crouch anatomy remains eligible in its independent stance");
    Check(!CheckPose(authored,Add(head,lower),Add(eye,lower),Add(neck,lower),Add(spine,lower),0,100).eligible,
        "same low unrequested pose cannot overwrite the standing baseline");
    Anchor actualCrouch;
    for(unsigned t=0;t<=200;t+=20)actualCrouch.Apply(60,70,Stance(0,0,0),166.2198f,t,100,y,settled,real);
    for(unsigned t=220;t<=820;t+=20)actualCrouch.Apply(60,70,Stance(0,0,0x20),110.2198f,t,100,y,settled,crouch);
    Check(settled&&y==110.2198f&&actualCrouch.height[8]==110.2198f&&actualCrouch.height[0]==166.2198f,
        "native BAE20 crouch lowers actual camera while preserving separately trusted standing eyes");
    for(unsigned t=840;t<=1440;t+=20)actualCrouch.Apply(60,70,Stance(0,0,0),166.2198f,t,100,y,settled,real);
    Check(y==166.2198f,"native crouch release restores standing instead of learning the crouched height");
    const auto bentCrouch=CheckPose(authored,Add(head,lower),Add(eye,lower),Add(bentNeck,lower),Add(spine,lower),8,100);
    Anchor initialCrouch;initialCrouch.Apply(61,71,8,110.2198f,0,100,y,settled,bentCrouch);
    Check(bentCrouch.valid&&!bentCrouch.eligible&&y==110.2198f,
        "unsettled bent crouch retains native lowered viewpoint rather than forcing authored standing height");
    Anchor elevated;
    for(unsigned t=0;t<=160;t+=20)elevated.Apply(30,40,0,171.695f,t,100,y,settled);
    Check(elevated.height[0]==171.695f&&!elevated.trusted[0],"legacy saved high scripted plateau reproduced");
    for(unsigned t=180;t<680;t+=20){elevated.Apply(30,40,0,166.2198f,t,100,y,settled,real);Check(elevated.height[0]==171.695f,"downward correction waits for500ms of verified neutral pose");}
    elevated.Apply(30,40,0,166.2198f,680,100,y,settled,real);
    Check(elevated.height[0]==166.2198f&&elevated.trusted[0]&&y>166.2198f&&y<171.695f,
        "old171.695cm reference recovers down to actual166.22cm without a sudden camera jump");
    for(unsigned t=700;t<=1100;t+=20)elevated.Apply(30,40,0,166.2198f,t,100,y,settled,real);
    Check(y==166.2198f,"valid eye-height recovery reaches exact measured neutral eyes");
    for(unsigned t=1120;t<=7120;t+=20)elevated.Apply(30,40,0,171.8198f,t,100,y,settled,script);
    Check(elevated.height[0]==166.2198f&&y==166.2198f,"six-second scripted high plateau cannot ratchet a trusted reference");
    for(float dip:{112.f,90.f,150.f,165.f})elevated.Apply(30,40,0,dip,elevated.tick+20,100,y,settled,lookingUp);
    Check(y==166.2198f,"subsequent damage reactions still leave HMD height stable");
    for(unsigned t=7300;t<=7900;t+=20)elevated.Apply(30,40,8,110.2198f,t,100,y,settled,crouch);
    Check(elevated.height[8]==110.2198f&&elevated.height[0]==166.2198f&&y==110.2198f,
        "intentional native crouch remains lowered while standing reference stays independent");
    for(unsigned t=7920;t<=8500;t+=20)elevated.Apply(30,40,0,166.2198f,t,100,y,settled,real);
    Check(y==166.2198f,"standing returns to exact calibrated eyes after crouch");
    Anchor initialHit;
    for(unsigned t=0;t<=1200;t+=20)initialHit.Apply(31,41,0,112,t,100,y,settled,lookingUp);
    Check(!settled&&y==authored.eyes.y,"a startup damage plateau uses native authored eyes instead of learning112cm");
    for(unsigned t=1220;t<=1600;t+=20)initialHit.Apply(31,41,0,166.2198f,t,100,y,settled,real);
    Check(settled&&initialHit.trusted[0]&&y==166.2198f,"startup settles at actual neutral eyes when animation ends");
    Anchor gap;
    for(unsigned t=0;t<=160;t+=20)gap.Apply(32,42,0,171.695f,t,100,y,settled);
    for(unsigned t=180;t<=400;t+=20)gap.Apply(32,42,0,166.2198f,t,100,y,settled,real);
    gap.Apply(32,42,0,166.2198f,2000,100,y,settled,real);
    Check(gap.height[0]==171.695f,"menu/script render gap cannot count as observed500ms calibration");
    for(unsigned t=2020;t<=2500;t+=20)gap.Apply(32,42,0,166.2198f,t,100,y,settled,real);
    Check(gap.height[0]==166.2198f,"continuous valid frames recover after long authored action");
    Memory memory;const std::uintptr_t image=0x400000,engine=0x1000000,render=0x1100000,resources=0x2000000,base=0x3000000,control=0x3100000,manager=0x3200000,table=0x3300000,cache=0x3400000,block=0x3500000;
    const std::uint32_t model=0x8000,defs=0x9000,lookup=0xA000,standing=0xB000;
    memory.Set(image+0x393DDC,engine);memory.Set(engine+0x18AE,render);memory.Set(render+0x20,resources);
    memory.Set(resources+model+0x88,defs);memory.Set(resources+model+0x8C,lookup);memory.Set(resources+model+0x80,standing);
    std::array<std::uint8_t,0x49> ids{};ids.fill(0xFF);ids[0x17]=31;ids[0x48]=12;ids[0x46]=19;ids[0x16]=8;ids[0xC]=3;memory.Set(resources+lookup,ids);
    const unsigned indices[]={31,12,19,8,3};const char* names[]={"HEAD","LEFT_EYE","RIGHT_EYE","NECK","SPINE_1"};
    const std::uint32_t parents[]={8,31,31,3,2};
    for(unsigned i=0;i<5;++i){std::array<char,20> name{};std::strcpy(name.data(),names[i]);memory.Set(resources+defs+indices[i]*48+28,name);memory.Set(resources+defs+indices[i]*48+12,parents[i]);}
    CameraPose neutralBone;neutralBone.basis={{0,0,1},{0,1,0},{1,0,0}};
    for(unsigned i=0;i<5;++i){neutralBone.position=i==0?authored.head:i==1||i==2?authored.eyes:i==3?authored.neck:authored.spine;memory.Set(resources+standing+indices[i]*48,neutralBone);}
    memory.Set(base+0x5A,std::uint16_t(0x0406));memory.Set(engine+0x1719,control);memory.Set(control+0x9E,manager);memory.Set(manager+0x98,table);memory.Set(table+4*0x406,cache);
    memory.Set(cache+0x38,base);memory.Set(cache+0x48,block);memory.Set(cache+0x3F,std::uint8_t(40));neutralBone.position=neck;memory.Set(block+0x90+8*48,neutralBone);neutralBone.position=spine;memory.Set(block+0x90+3*48,neutralBone);
    PoseGate gate;Pose measured;const auto reader=[&](auto at,auto& out){return memory.Read(at,out);};
    Check(gate.Measure(image,base,model,0,head,eye,100,reader,measured)&&measured.eligible,
        "actual adapter resolves named eyes/head/neck through dynamic IDs, including HEAD index31 rather than fixed5/17");
    memory.blocks.erase(resources+lookup);
    Check(gate.Measure(image,base,model,0,head,eye,100,reader,measured)&&measured.eligible,"immutable named outfit metadata cached across eye pairs");
    memory.Set(cache+0x38,std::uintptr_t(base+128));Check(!gate.Measure(image,base,model,0,head,eye,100,reader,measured),"stale bone-cache owner cannot authorize a neutral camera height");memory.Set(cache+0x38,base);
    auto malformed=real;malformed.reference=std::numeric_limits<float>::quiet_NaN();const auto oldHeight=elevated.current;
    Check(!elevated.Apply(30,40,0,166,elevated.tick+20,100,y,settled,malformed)&&elevated.current==oldHeight,"malformed pose evidence cannot partially mutate learned height");
    std::printf("Native eye-height stabilization: %u checks passed.\n",checks);
}

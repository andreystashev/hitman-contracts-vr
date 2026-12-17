#include "game/camera/native_camera_body_follow.hpp"
#include "game/character/native_hands_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeCameraMath;
using namespace NativeBodyFollow;
namespace {
unsigned checks=0;
void Check(bool value,const char* name){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",name);std::exit(1);}}
bool Near(float a,float b){return std::fabs(a-b)<.0001f;}
bool Same(Vec3 a,Vec3 b){return Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z);}
Basis Heading(float angle){return {{std::sin(angle),0,std::cos(angle)},{0,1,0},{std::cos(angle),0,-std::sin(angle)}};}
Quat PhysicalRight(float angle){return {0,-std::sin(angle*.5f),0,std::cos(angle*.5f)};}
}
int main(){
    Engine engine;Sample sample;sample.player=0x1234;sample.tick=1000;
    sample.native=Heading(0);sample.relativeHead=PhysicalRight(.6f);sample.valid=sample.armed=true;
    auto first=engine.Tick(sample);
    Check(Near(first.error,.6f)&&Near(first.turn,.6f)&&Near(first.consumed,0),"physical right heading requests positive native turn");
    sample.tick+=16;sample.native=Heading(.1f);
    auto followed=engine.Tick(sample);
    Check(Near(followed.consumed,.1f)&&Near(followed.error,.5f),"actual completed native yaw is consumed");
    CameraPose anchor;anchor.basis=sample.native;anchor.position={3,166,-14};
    Compensate(anchor.basis,followed.consumed);
    CameraPose view;
    Check(Compose(anchor,sample.relativeHead,{},{},100,view)&&Same(view.basis.forward,Heading(.6f).forward),"native body follow does not double HMD rotation");
    const Vec3 expectedPosition=anchor.position;
    Check(Same(view.position,expectedPosition),"body heading compensation never moves anatomical eye origin");
    const float identity[9]={1,0,0,0,1,0,0,0,1};
    CameraPose handBefore,handAfter;
    CameraPose previous;previous.basis=Heading(0);previous.position=anchor.position;
    Check(NativeHandsMath::ControllerTarget(previous,previous.position,{},identity,{.2f,1.3f,-.4f},{0,1.6f,0},1,100,1.25f,handBefore)&&
          NativeHandsMath::ControllerTarget(anchor,anchor.position,{},identity,{.2f,1.3f,-.4f},{0,1.6f,0},1,100,1.25f,handAfter)&&
          Same(handBefore.position,handAfter.position)&&Same(handBefore.basis.right,handAfter.basis.right),"hands use the same compensated world reference as camera");
    sample.tick+=16;sample.native=Heading(.3f);sample.manual=true;
    auto manual=engine.Tick(sample);
    Check(Near(manual.consumed,.1f)&&Near(manual.turn,0),"manual stick turn is never consumed as auto body following");
    sample.tick+=16;sample.native=Heading(.4f);sample.manual=false;
    auto manualTail=engine.Tick(sample);
    Check(Near(manualTail.consumed,.1f),"last manual native update remains in world reference");
    sample.tick+=16;sample.native=Heading(.5f);sample.armed=false;
    auto unfocused=engine.Tick(sample);
    Check(Near(unfocused.consumed,.1f)&&Near(unfocused.turn,0),"focus loss suspends input without jumping camera reference");
    sample.tick+=16;sample.native=Heading(.6f);sample.armed=true;
    auto resumed=engine.Tick(sample);
    Check(Near(resumed.consumed,.1f),"focus resume does not consume the unfocused native turn");
    sample.tick+=500;sample.native=Heading(.7f);
    Check(Near(engine.Tick(sample).consumed,.1f),"stale acknowledgement is not consumed");
    sample.tick+=16;sample.native=Heading(2.7f);
    Check(Near(engine.Tick(sample).consumed,.1f),"scripted heading jump is not attributed to mouse following");
    sample.recenter=1;sample.tick+=16;
    Check(Near(engine.Tick(sample).consumed,0),"explicit recenter resets body compensation");
    sample.tick+=16;sample.native=Heading(2.8f);engine.Tick(sample);
    sample.player=0x5678;sample.tick+=16;
    Check(Near(engine.Tick(sample).consumed,0),"new player never inherits another actor's body compensation");
    sample.valid=false;sample.tick+=16;
    Check(Near(engine.Tick(sample).turn,0),"tracking loss revokes native turning");
    sample.valid=true;sample.relativeHead={std::sin(.785398163f),0,0,std::cos(.785398163f)};sample.tick+=16;
    Check(Near(engine.Tick(sample).turn,0),"vertical HMD gaze never requests arbitrary yaw");
    sample.relativeHead=PhysicalRight(2.f);sample.tick+=16;
    Check(Near(engine.Tick(sample).turn,2.f),"full large heading error reaches host adaptive catch-up");
    sample.enabled=false;sample.tick+=16;
    Check(Near(engine.Tick(sample).turn,0),"configured body follow off preserves native manual turning");
    for(float side:{-1.f,1.f}){
        constexpr float degrees=.01745329252f;
        Engine behind;
        Sample s;
        s.player=1;s.tick=500;s.valid=s.armed=true;s.native=Heading(0);
        s.relativeHead=PhysicalRight(side*175.f*degrees);
        Check(side*behind.Tick(s).turn>0,"body follows a rapid turn over either shoulder");
        s.tick+=16;s.native=Heading(side*3.f*degrees);
        s.relativeHead=PhysicalRight(side*190.f*degrees);
        const auto crossed=behind.Tick(s);
        Check(Near(crossed.turn,side*187.f*degrees),"crossing behind keeps the physical turn direction");
        const auto repeatedEye=behind.Tick(s);
        Check(Near(repeatedEye.consumed,crossed.consumed)&&Near(repeatedEye.turn,crossed.turn),
              "a second eye with the same pose and native heading cannot consume the turn twice");
        for(float step:{35.f,70.f,105.f,140.f}){
            s.tick+=16;s.native=Heading(side*step*degrees);
            behind.Tick(s);
        }
        s.tick+=16;s.relativeHead=PhysicalRight(side*105.f*degrees);
        Check(Near(behind.Tick(s).turn,-side*35.f*degrees),"a real head reversal follows back toward the new target");

        Engine fastSpin;
        s.native=Heading(0);s.relativeHead=PhysicalRight(side*175.f*degrees);
        fastSpin.Tick(s);
        s.tick+=16;s.relativeHead=PhysicalRight(side*250.f*degrees);
        Check(Near(fastSpin.Tick(s).turn,-side*110.f*degrees),"a full spin does not leave a backlog of body rotation");
        s.tick+=500;s.relativeHead=PhysicalRight(side*185.f*degrees);
        Check(Near(fastSpin.Tick(s).turn,-side*175.f*degrees),"a stale pose does not preserve an ambiguous rear turn");
    }
    // Exhaustively verify signs and compensation at many native/head headings,
    // including the +/-pi boundary where wrapped differences are essential.
    for(int i=-30;i<=30;++i)for(int j=-25;j<=25;++j) {
        const float initial=i*.1f,physical=j*.1f,delta=physical<0?-.04f:.04f;
        Engine test;Sample s;s.player=1;s.tick=0xfffffff0u;s.native=Heading(initial);
        s.relativeHead=PhysicalRight(physical);s.valid=s.armed=true;
        const auto before=test.Tick(s);s.tick=0x10;s.native=Heading(initial+delta);
        const auto after=test.Tick(s);Basis basis=s.native;Compensate(basis,after.consumed);
        CameraPose result;
        Check(Compose({basis,{}},s.relativeHead,{},{},100,result)&&
              Same(result.basis.forward,Heading(initial+physical+(before.turn==0?delta:0)).forward),"all native and HMD yaw signs, wrap and double-turn compensation");
    }
    std::printf("Native body heading follow: %u checks passed.\n",checks);
}

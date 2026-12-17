#include "game/camera/native_camera_running_bob.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeCameraRunningBob;
namespace {
unsigned checks=0;
void Check(bool value,const char* label){
    ++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}
}
}
int main(){
    Check(Running(0x20)&&Running(0x40)&&!Running(0)&&!Running(0x10020),"native running predicate");
    Filter filter;
    Sample s{1,2,100,0,{0,0,0},{0,166,5},100,true,false};
    const auto update=[&] {return filter.Apply(s,160,.075f);};
    Check(Dot(update(),filter.eyes)==0,"first gameplay sample starts at the live eye");
    s.tick+=16;s.root.x+=2.f;s.eyes.x+=4.f;s.eyes.y+=4.f;s.eyes.z+=2.f;
    const auto correction=update();
    Check(filter.moving&&correction.x>=-2.5f&&correction.y< -3.f&&correction.z==0.f,
        "walking damps lateral and vertical bob while keeping the live fore-aft eye position");
    Check(update().y==correction.y,"a repeated eye tick cannot add animation drift");
    for(unsigned n=0;n<100;++n){
        s.tick+=16;s.eyes.y=166+(n%2?4.f:-4.f);s.root.x+=7.f;s.root.y+=.8f;s.running=true;
        const auto running=update();
        Check(std::fabs(running.y+s.eyes.y-166.f)<.2f&&running.z==0.f,
            "the eye height remains stable without carrying a backward shift at each stride");
        Check(std::fabs(running.y)<7.5001f,"stair/root height remains independent of bounded running gait");
    }
    s.tick+=48;s.running=false;s.eyes.y=170.f;
    Check(std::fabs(update().y+4.f)<.55f&&filter.moving,"planted feet cannot reintroduce gait between steps");
    s.tick+=16;s.stance=8;s.eyes.y-=39;
    Check(update().y==0,"crouch begins at the live crouched height without carrying the walk offset");
    s.tick+=16;s.primitive++;
    Check(update().y==0,"disguise resets local animation history");
    s.tick+=16;s.root.x+=100.f;
    Check(update().y==0,"teleport clears local animation history");
    s.tick+=200;
    Check(update().y==0,"long capture gap clears history");
    s.eyes.y+=10.f;
    s.eyes.z-=10.f;
    s.running=true;
    for(unsigned n=0;n<110;++n){s.tick+=16;s.root.x+=4.f;update();}
    const auto settled=update();
    Check(std::fabs(settled.y)<.75f&&settled.z==0.f,"the camera settles into a sustained gait after an action");
    s.eligible=false;
    Check(update().y==0&&!filter.valid,"owned action uses its original view");
    s.eligible=true;
    Check(filter.Apply(s,0,.075f).y==0&&!filter.valid,"zero smoothing retains the native eye");
    s.eyes.y=std::numeric_limits<float>::quiet_NaN();
    Check(update().y==0&&!filter.valid,"invalid bone sample never reaches the eye pose");
    std::printf("Locomotion camera: %u checks passed.\n",checks);
}

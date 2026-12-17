#include "game/hud/wrist_inspect.hpp"
#include "game/character/native_hands_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
namespace {
unsigned checks=0;
void Check(bool value,const char* name){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",name);std::exit(1);}}
void Stamp(Hands::TrackingFrame& t,DWORD now){t.head.tick=t.hands[0].pose.tick=now;}
Hands::TrackingFrame Pose(){
    Hands::TrackingFrame t{};t.present=t.mounted=true;
    for(auto* p:{&t.head,&t.hands[0].pose}){p->orientationValid=p->positionValid=true;p->rotation[0]=p->rotation[4]=p->rotation[8]=1;}
    t.head.position[1]=1.6f;t.hands[0].pose.position[1]=1.45f;t.hands[0].pose.position[2]=-.4f;
    // A real left controller rolled inward: device +X (palm) faces +Z,
    // toward the player's eyes. Device +Y remains thumb-up, not eye-facing.
    const float q[]={0,-.707106781f,0,.707106781f};Hands::RotationFromQuat(q,t.hands[0].pose.rotation);
    Stamp(t,100);return t;
}
bool Step(WristInspect::State& state,Hands::TrackingFrame& t,DWORD now){Stamp(t,now);return state.Visible(t,now);}
bool Open(WristInspect::State& state,Hands::TrackingFrame& t,DWORD now=100){
    state.Reset();Check(!Step(state,t,now),"inspection requires deliberate dwell instead of a passing hand");
    return Step(state,t,now+150);
}
}
int main(){
    WristInspect::State state;auto t=Pose();
    NativeCameraMath::CameraPose base,target;
    const auto& hand=t.hands[0].pose;
    Check(NativeHandsMath::ControllerTarget(base,{}, {},hand.rotation,{0,-.15f,-.4f},{},0,1.f,1.f,target),
          "canonical inspection pose passes the actual native wrist target transform");
    const auto expected=NativeCameraMath::MapTracking(base.basis,{hand.rotation[0],hand.rotation[1],hand.rotation[2]});
    Check(NativeCameraMath::Dot(expected,target.basis.forward)>.999f,
          "native local palm +Z and inspection share LEFT device +X, proven through ControllerTarget");
    Check(Open(state,t),"raised palm facing the eyes opens after150ms");
    t.hands[0].pose.position[0]=.2f;
    Check(Step(state,t,260),"angular hysteresis retains a slightly off-centre raised palm");
    state.Reset();Check(!Step(state,t,270)&&!Step(state,t,500),"same off-centre hand cannot start inspection");
    t=Pose();Check(Open(state,t),"deliberate inspection rearms");
    const float away[]={0,.707106781f,0,.707106781f};Hands::RotationFromQuat(away,t.hands[0].pose.rotation);
    Check(!Step(state,t,260),"turning the palm away immediately hides the panel");
    t=Pose();const float oldUpperFace[]={.382683432f,0,0,.923879533f};Hands::RotationFromQuat(oldUpperFace,t.hands[0].pose.rotation);
    Check(!Open(state,t),"controller top aimed at eyes with palm sideways never opens the HUD");
    t=Pose();t.hands[0].pose.position[1]=1.05f;
    const float down[]={-.382683432f,0,0,.923879533f};Hands::RotationFromQuat(down,t.head.rotation);
    Check(!Open(state,t),"looking down at a low hand cannot bypass raised-height requirement");
    t=Pose();t.hands[0].pose.position[1]=1.1f;t.hands[0].pose.position[2]=-.5f;
    Hands::RotationFromQuat(down,t.head.rotation);
    // Real quaternion rotates LEFT palm +X onto(0,+sqrt(.5),+sqrt(.5)).
    // Both gaze and palm exactly face each other, and the old HEADUP dot
    // falsely reports height0 although this hand is physically50cm below.
    const float lowPalmToEyes[]={0,-.5f,.5f,.707106781f};Hands::RotationFromQuat(lowPalmToEyes,t.hands[0].pose.rotation);
    const float projectedHeight=-.5f*t.head.rotation[4]-.5f*t.head.rotation[5];
    const float gaze=(.5f*t.head.rotation[7]+.5f*t.head.rotation[8])/.707106781f;
    const float face=(.5f*t.hands[0].pose.rotation[1]+.5f*t.hands[0].pose.rotation[2])/.707106781f;
    Check(std::fabs(projectedHeight)<.001f&&gaze>.999f&&face>.999f,
          "pitched-head low-palm regression reproduces passing angular gates and falsely level head-up projection");
    Check(!Open(state,t),"looking directly down at an inward-facing waist-level palm cannot bypass gravity-up height gate");
    t=Pose();t.hands[0].pose.position[2]=.4f;Check(!Open(state,t),"palm behind the head stays hidden");
    t=Pose();t.hands[0].pose.position[0]=2;Check(!Open(state,t),"unreachable hand stays hidden");
    t=Pose();Check(Open(state,t),"fresh tracking can reopen inspection");
    Check(!state.Visible(t,351),"expired hand and head tracking immediately hide vitals");
    t=Pose();t.mounted=false;Check(!Open(state,t),"unmounted headset hides vitals");
    t=Pose();t.hands[0].pose.position[0]=std::numeric_limits<float>::quiet_NaN();Check(!Open(state,t),"nonfinite pose cannot reveal panel");
    t=Pose();Check(!Step(state,t,100)&&!Step(state,t,180),"briefly passing the correct pose does not reveal information");
    t.hands[0].pose.position[1]=.9f;Check(!Step(state,t,200),"lowering resets pending dwell");
    t=Pose();Check(!Step(state,t,220)&&!Step(state,t,350)&&Step(state,t,370),"returning after interruption must complete a fresh dwell");
    t=Pose();Check(Open(state,t,0xffffffb0u),"inspection dwell and tracking freshness survive tick wrap");
    t=Pose();Check(Open(state,t),"raised palm starts in standing reference");
    t.head.position[1]-=.7f;t.hands[0].pose.position[1]-=.7f;
    Check(Step(state,t,260),"crouching both head and hand preserves physical relative inspection height");
    std::printf("Wrist inspection: %u checks passed.\n",checks);
}

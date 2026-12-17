#include "game/weapons/native_scope_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeScopeMath;
namespace {unsigned checks=0;void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}}
int main(){
    const float identity[]={1,0,0,0,1,0,0,0,1};
    const Vec3 eyes{0,1.6f,0};
    const auto raised=Evaluate(identity,eyes,identity,{.10f,1.52f,-.20f});
    Check(raised.valid&&raised.enter&&raised.stay,"supported rifle raised near face enters; tracking rows point forward -Z");
    auto far=Evaluate(identity,eyes,identity,{.1f,1.3f,-.6f});
    Check(far.valid&&!far.enter&&!far.stay,"lowered rifle leaves proximity volume");
    const auto hysteresis=Evaluate(identity,eyes,identity,{.1f,1.52f,-.36f});
    Check(!hysteresis.enter&&hysteresis.stay,"distinct exit radius prevents scope flicker around entry threshold");
    const float backward[]={-1,0,0,0,1,0,0,0,-1};
    Check(!Evaluate(identity,eyes,backward,{.1f,1.52f,-.2f}).enter,"rifle facing backwards cannot auto-open scope near headset");
    Check(!Evaluate(identity,eyes,identity,{0,1.6f,.2f}).stay,"controller behind head cannot retain native optic");
    const float rawTurned45[]={.70710678f,0,-.70710678f,0,1,0,.70710678f,0,.70710678f};
    Check(!Evaluate(identity,eyes,rawTurned45,{.1f,1.52f,-.2f}).enter&&
          EvaluateDirections(identity,eyes,{.1f,1.52f,-.2f},{0,0,1},{0,0,1}).enter,
          "a foregrip-aligned actual barrel can enter even when the raw right controller is angled away");
    Check(!Evaluate(identity,eyes,identity,{std::numeric_limits<float>::quiet_NaN(),0,0}).valid,"invalid tracking cannot issue native scope entry");
    Check(EvaluateDirections(identity,eyes,{.1f,1.52f,-.2f},{0,0,1},{0,0,1}).enter,
        "trigger controller near the HMD enters without inventing a lens from the weapon model origin");
    Check(!EvaluateDirections(identity,eyes,{.1f,1.52f,-.45f},{0,0,1},{0,0,1}).enter,
        "a trigger controller45cm from the HMD cannot enter even if a model attachment could be nearer");
    Check(!EvaluateDirections(identity,eyes,{.1f,1.15f,-.1f},{0,0,1},{0,0,1}).stay,
        "controller at chest height is outside the HMD proximity volume");
    Check(!EvaluateDirections(identity,eyes,{.1f,1.52f,-.2f},{0,0,1},{0,0,-1}).enter,
        "a near controller still requires the actual barrel to point along the headset view");
    Orientation aim;Basis basis;
    Check(aim.Capture(identity,{0,0,1},{0,1,0})&&aim.Apply(identity,basis)&&basis.forward.z==1&&ValidateBasis(basis),
        "native optical basis initially matches verified rifle world aim with reflected FUR handedness");
    const float turned[]={0,0,-1,0,1,0,1,0,0};
    Check(aim.Apply(turned,basis)&&basis.forward.x==-1&&std::fabs(basis.forward.z)<1e-6f,
        "right controller rotation steers scope after entry independently of old mouse/body heading");
    for(float angle:{0.f,.5f,1.570796327f,3.141592654f,-1.570796327f}) {
        const float c=std::cos(angle),s=std::sin(angle);const float rolled[9]={c,s,0,-s,c,0,0,0,1};Basis steady;
        Check(aim.Apply(rolled,steady)&&ValidateBasis(steady)&&std::fabs(steady.forward.z-1.f)<1e-5f&&
              std::fabs(steady.up.y-1.f)<1e-5f&&std::fabs(steady.right.x-1.f)<1e-5f,
              "rifle roll at any tested angle cannot bank the optical world horizon");
        Orientation capturedRolled;
        Check(capturedRolled.Capture(rolled,{0,0,1},{s,c,0})&&capturedRolled.Apply(rolled,steady)&&std::fabs(steady.up.y-1.f)<1e-5f,
              "entering with an already sideways rifle starts with a level optical horizon");
    }
    for(float pitch:{-1.570796327f,-1.5707f,1.5707f,1.570796327f}) {
        const float c=std::cos(pitch),s=std::sin(pitch);const float vertical[9]={1,0,0,0,c,s,0,-s,c};Basis steady;
        Check(aim.Apply(vertical,steady)&&ValidateBasis(steady)&&std::fabs(steady.forward.y-s)<1e-5f,
              "vertical and nearly vertical scope directions keep a finite level basis without changing aim");
    }
    CameraPose optic;optic.position={120,160,-40};optic.basis=basis;Vec3 target;
    Check(OpticalTarget(optic,10000,target)&&target.x==-9880&&target.y==160&&target.z==-40,
        "mono scope image and native projectile share one exact finite optical centre target");
    const Vec3 muzzle{140,150,-10},to=Subtract(target,muzzle);const auto direction=Scale(to,1/std::sqrt(Dot(to,to)));
    const auto impact=Add(muzzle,Scale(direction,std::sqrt(Dot(to,to))));
    Check(Dot(Subtract(impact,target),Subtract(impact,target))<1e-5f&&Dot(Subtract(target,optic.position),optic.basis.right)==0&&
        Dot(Subtract(target,optic.position),optic.basis.up)==0,
        "native physical muzzle ray converges on the exact optical crosshair centre despite ordinary eye/muzzle parallax");
    Check(!aim.Apply(backward,basis)||ValidateBasis(basis),"scope mapping cannot emit an invalid native basis at180degrees");
    Gesture g;
    Check(g.Tick(1,2,false,true,true,false,raised,0)==Command::None,"entry starts a dwell without immediate camera toggle");
    Check(g.Tick(1,2,false,true,true,false,raised,119)==Command::None,"119ms still below entry dwell");
    Check(g.Tick(1,2,false,true,true,false,raised,120)==Command::Enter,"120ms sustained raised rifle requests actual native scope");
    Check(g.Tick(1,2,true,true,true,false,raised,140)==Command::None,"native active acknowledgement retains scope");
    Check(g.Tick(1,2,true,true,true,false,far,400)==Command::None,"lowering starts exit hysteresis");
    Check(g.Tick(1,2,true,true,true,false,far,579)==Command::None,"brief lowering does not exit scope");
    Check(g.Tick(1,2,true,true,true,false,far,580)==Command::Exit,"180ms lowered rifle exits via native lifecycle");
    g.Tick(1,2,false,true,true,false,raised,850);
    Check(g.Tick(1,2,false,true,true,false,raised,1000)==Command::None,"manual native cancellation while raised does not reopen immediately");
    g.Tick(1,2,false,true,true,false,far,1020);g.Tick(1,2,false,true,true,false,raised,1040);
    Check(g.Tick(1,2,false,true,true,false,raised,1160)==Command::Enter,"lowering then raising rearms after cancellation");
    g.Tick(1,2,true,true,true,false,raised,1180);
    Check(g.Tick(1,2,true,true,true,true,raised,1450)==Command::Exit,"native reload exits scope without waiting for lowering");
    g.Tick(1,2,false,true,true,true,raised,1470);
    Check(g.Tick(1,2,false,true,true,false,raised,1900)==Command::None,"finishing reload while still raised does not reopen unexpectedly");
    Gesture loss;loss.Tick(1,2,true,true,true,false,raised,0);
    Check(loss.Tick(1,2,true,true,false,false,raised,20)==Command::Exit,"tracking loss exits a native scope safely");
    Gesture replaced;replaced.Tick(1,2,false,true,true,false,raised,0);
    Check(replaced.Tick(1,3,false,true,true,false,raised,120)==Command::None,"weapon replacement cannot reuse previous weapon entry dwell");
    Check(replaced.Tick(1,3,false,false,true,false,raised,400)==Command::None,"menus/dialog/action gating cannot request entry");
    std::printf("Native scope policy: %u checks passed.\n",checks);
}

#include "game/character/native_hands_pair.hpp"
#include "game/character/native_hands_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {unsigned checks=0;void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}}
int main(){
    Hands::TrackingFrame a;a.present=a.mounted=true;
    const float identity[]={1,0,0,0,1,0,0,0,1};
    a.head.orientationValid=a.head.positionValid=true;a.head.tick=100;a.head.position[1]=1.6f;
    std::memcpy(a.head.rotation,identity,sizeof(identity));
    for(auto& h:a.hands){h.pose=a.head;h.inputValid=true;h.pose.position[0]=.2f;h.pose.position[1]=1.3f;h.pose.position[2]=-.4f;}
    NativeHandsPair::Sample cache;Hands::TrackingFrame out;
    Check(cache.Select(1,2,3,a,100,out),"first eye stores a valid source frame");
    auto moved=a;moved.head.tick=moved.hands[0].pose.tick=moved.hands[1].pose.tick=120;
    moved.head.position[0]+=.12f;for(auto& h:moved.hands)h.pose.position[0]+=.12f;
    Check(cache.Select(1,2,3,moved,120,out)&&out.head.tick==100&&out.hands[1].pose.tick==100,
        "second eye cannot mix a new controller sample with the old stereo head sample");
    NativeCameraMath::CameraPose base,target;base.position={100,170,200};
    const auto relative=[&](const Hands::TrackingFrame& f){return NativeHandsMath::ControllerTarget(base,base.position,{},f.hands[1].pose.rotation,
        {f.hands[1].pose.position[0],f.hands[1].pose.position[1],f.hands[1].pose.position[2]},
        {f.head.position[0],f.head.position[1],f.head.position[2]},1,100,1.25f,target);};
    Check(relative(out),"coherent pair produces native controller target");const auto first=target.position;
    Check(cache.Select(1,2,4,moved,120,out)&&out.head.tick==120&&relative(out)&&
        NativeCameraMath::Dot(NativeCameraMath::Subtract(target.position,first),NativeCameraMath::Subtract(target.position,first))<1e-6f,
        "new pair updates source but translating HMD and held controllers together cannot shift wrists relative to shared eye anchor");
    moved.hands[1].pose.position[0]+=.1f;moved.hands[1].pose.tick=140;moved.head.tick=140;
    Check(cache.Select(1,2,5,moved,140,out)&&relative(out)&&
        NativeCameraMath::Dot(NativeCameraMath::Subtract(target.position,first),NativeCameraMath::Subtract(target.position,first))>99.f,
        "independent physical hand movement updates normally in the next pair");
    auto lost=moved;lost.hands[1].pose.positionValid=false;
    Check(cache.Select(1,2,5,lost,145,out)&&!Hands::Fresh(out.hands[1].pose,145),"explicit controller tracking loss clears a frozen hand immediately");
    Check(cache.Select(1,2,5,moved,150,out)&&!Hands::Fresh(out.hands[1].pose,150),"recovery cannot resurrect a cleared hand halfway through an eye pair");
    Check(cache.Select(1,3,5,moved,150,out)&&Hands::Fresh(out.hands[1].pose,150),"recenter invalidates cache and samples current valid controller pose");
    Check(cache.Select(2,3,5,moved,150,out)&&cache.player==2,"new native player cannot inherit the previous owner's frozen sample");
    cache.Reset();Check(!cache.valid&&cache.player==0,"Suspend/disarm clears source ownership and frozen poses");
    auto absent=moved;absent.present=false;
    Check(!cache.Select(2,3,5,absent,150,out)&&!cache.valid,"explicit host absence invalidates cache rather than extending freshness");
    Check(!cache.Select(2,3,6,moved,241,out),"a new pair cannot revive a raw frame older than100ms");
    std::printf("Coherent native hand stereo source: %u checks passed.\n",checks);
}

#include "game/render/native_stereo_npc_pose.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

int main(){
    using namespace NativeStereoNpcPose;
    static Pair pair;
    unsigned checks=0;
    const auto check=[&](bool ok,const char* message){
        ++checks;
        if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}
    };
    pair.Begin();

    constexpr Key guard{100,200,300,400,2};
    Bone left[2]{},right[2]{};
    left[0].position={2.f,12.f,-4.f};
    left[1].position={-15.f,25.f,6.f};
    left[1].basis.forward={.4f,0.f,.9f};
    right[1].position={70.f,20.f,-7.f};
    float distance=501.f;
    constexpr float leftDistance=497.f;
    unsigned reads=0,writes=0;
    const auto read=[&](Bone* output,std::size_t size){
        ++reads;
        check(size==sizeof(left),"reads exact native bone byte count");
        std::memcpy(output,left,size);
        return true;
    };
    const auto write=[&](const Bone* sample,std::size_t size,float shadowDistance){
        ++writes;
        check(size==sizeof(right),"writes exact native bone byte count");
        std::memcpy(right,sample,size);
        distance=shadowDistance;
        return true;
    };
    check(!pair.Replay(guard,write),"no prior left eye keeps the native output");
    check(!pair.Save(guard,std::numeric_limits<float>::quiet_NaN(),read),"invalid shadow distance remains native");
    check(!pair.Save(guard,leftDistance,[](auto*,auto){return false;}),"failed native read cannot be replayed");
    check(!pair.Replay(guard,write),"failed left read cannot affect the right eye");
    check(pair.Save(guard,leftDistance,read)&&reads==1,"summarize original pose and distance once");
    check(pair.Save(guard,10.f,read)&&reads==1,"another left draw cannot replace the recorded pose");

    check(!pair.Replay({101,200,300,400,2},write),"different actor remains native");
    check(!pair.Replay({100,201,300,400,2},write),"different native modifier remains native");
    check(!pair.Replay({100,200,301,400,2},write),"different primitive remains native");
    check(!pair.Replay({100,200,300,401,2},write),"advanced animation epoch remains native");
    check(!pair.Replay({100,200,300,400,3},write),"different skeleton remains native");
    check(!pair.Replay(guard,[](auto*,auto,float){return false;}),"failed write allows the original builder");
    check(writes==0&&distance==501.f&&right[1].position.x==70.f,"rejected replays leave pose and shadow distance intact");
    check(pair.Replay(guard,write)&&writes==1,"same native actor and animation epoch reuses left eye");
    check(!std::memcmp(right,left,sizeof(left))&&distance==leftDistance,"both exact cast pose and shadow distance are shared");
    pair.Begin();
    check(!pair.Replay(guard,write)&&writes==1,"next pair cannot inherit the previous pose");

    constexpr Preparation sources{600,700};
    check(!pair.Prepared(guard.modifier,sources).Valid(),"unseen modifier uses native preparation");
    check(pair.Save(guard,leftDistance,read,sources),"left eye records its exact preparation buffers");
    check(pair.Prepared(guard.modifier,sources).Matches(guard),"matching preparation recovers the actor and animation identity");
    check(!pair.Prepared(guard.modifier,{601,700}).Valid(),"different bone output uses native preparation");
    check(!pair.Prepared(guard.modifier,{600,701}).Valid(),"different interpolation buffer uses native preparation");
    check(!pair.Prepared(guard.modifier+1,sources).Valid(),"different modifier cannot borrow another actor's preparation");
    pair.Begin();
    check(!pair.Prepared(guard.modifier,sources).Valid(),"next pair cannot inherit the previous preparation");

    for(unsigned i=0;i<MaxActors;++i)
        check(pair.Save({100+i,200+i,300,400,2},leftDistance,[](auto*,auto){return true;}),"capture storage stays available through the bound");
    check(!pair.Save({100+MaxActors,200+MaxActors,300,400,2},leftDistance,read),"capacity falls back without overwriting a pose");

    ActorCadence cadence;
    unsigned visited=0,nativeVisited=0;
    for(unsigned frame=0;frame<32;++frame){
        const unsigned primary=frame&7,renderFrame=frame*2;
        const auto phase=cadence.Frame(renderFrame,primary,false);
        check((phase&7)==primary,"corrected schedule retains the native actor update parity");
        check(cadence.Frame(renderFrame+1,primary,false)==phase,"second eye cannot advance the actor schedule");
        check(cadence.Frame(renderFrame+1,primary,true)==((phase+1)&15),"early guard uses upcoming actor phase");
        visited|=1u<<phase;
        nativeVisited|=1u<<(renderFrame&15);
    }
    check(visited==0xffff&&nativeVisited==0x5555,"paired rendering visits every native actor cadence slot");
    std::printf("Native stereo NPC palette: %u checks passed.\n",checks);
}

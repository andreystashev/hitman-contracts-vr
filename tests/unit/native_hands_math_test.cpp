#include "game/character/native_hands_math.hpp"
#include "game/character/native_hand_contact.hpp"
#include "shared/ipc/hands_ipc.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

using namespace NativeCameraMath;
namespace {
int failures=0;
void Check(bool condition,const char* message) {if(!condition){++failures;std::printf("FAIL: %s\n",message);}}
bool Near(float a,float b){return std::fabs(a-b)<.0001f;}
bool Same(Vec3 a,Vec3 b){return Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z);}
bool Same(const Basis& a,const Basis& b){return Same(a.forward,b.forward)&&Same(a.up,b.up)&&Same(a.right,b.right);}
void WorldContact() {
    using namespace NativeHandContact;
    Hand hands[2]{};
    for(unsigned side=0;side<2;++side){
        hands[side].active=true;
        hands[side].shoulder={side?16.f:-16.f,130.f,0.f};
        hands[side].wrist={{{-1,0,0},{0,1,0},{0,0,1}},{side?22.f:-22.f,112.f,30.f}};
    }
    const auto wall=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.z<55.f&&to.z>=55.f){
            const float t=(55.f-from.z)/(to.z-from.z);
            hit={Add(from,Scale(Subtract(to,from),t)),{0,0,-1},true};
        }
        return true;
    };
    Result result;
    Check(Solve(hands,false,100.f,wall,result)&&!result.palmMask&&!result.itemMask,
          "free palms retain full tracking before the obstacle");
    hands[0].wrist.position={-38.f,112.f,70.f};
    Check(Solve(hands,false,100.f,wall,result)&&result.palmMask==1&&
          Near(result.offset[0].x,0)&&Near(result.offset[0].y,0)&&
          hands[0].wrist.position.z+result.offset[0].z+14.5f<55.f&&Same(result.offset[1],{}),
          "wrist and fingertips stay in front of the wall with tangential movement and independent hands");
    hands[0].wrist.position.z=27.f;
    hands[1].item={{Vec3{65.f,0,0}},1};
    Check(Solve(hands,true,100.f,wall,result)&&result.itemMask==2&&
          Same(result.offset[0],result.offset[1])&&Near(30.f+result.offset[1].z+65.f,52.5f),
          "actual muzzle reach moves both weapon grips together by the same amount");
    const auto floor=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.y>75.f&&to.y<=75.f){
            const float t=(75.f-from.y)/(to.y-from.y);
            hit={Add(from,Scale(Subtract(to,from),t)),{0,1,0},true};
        }
        return true;
    };
    hands[1].wrist.position.y=70.f;
    Check(Solve(hands,false,100.f,floor,result)&&result.palmMask==2&&result.offset[1].y>=8.8f&&result.offset[1].y<12.f,
          "horizontal surfaces resist the palm without switching to a fixed wall axis");
    hands[1].wrist.position.y=112.f;
    hands[1].wrist.position.z=-18.f;
    Check(Solve(hands,true,100.f,wall,result)&&!result.itemMask&&Same(result.offset[1],{}),
          "pulling back restores the exact tracked pose when the muzzle clears");
    // The current shoulder ray passes clear of the post. The previous
    // world-space wrist and the requested lateral move cross it.
    hands[0].active=false;hands[1].item={};hands[1].hasPrevious=true;
    hands[1].shoulder={-25,112,27};hands[1].previous.position={-15,112,30};hands[1].wrist.position={25,112,30};
    const auto post=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.x<0.f&&to.x>=0.f&&from.z>=29.f&&from.z<=33.f){
            const auto t=-from.x/(to.x-from.x);
            hit={Add(from,Scale(Subtract(to,from),t)),{-1,0,0},true};
        }
        return true;
    };
    Check(Solve(hands,false,100.f,post,result)&&result.palmMask==2&&
          hands[1].wrist.position.x+result.offset[1].x<=-3.09f,
        "a jamb stops a quick lateral wrist sweep when the player's shoulder has not passed it");
    hands[1].shoulder.x=18.f;
    Check(Solve(hands,false,100.f,post,result)&&Same(result.offset[1],{}),
          "a wrist can return to the shoulder side of a jamb after a stale sample");
    Bodies bodies;
    bodies.Add(4,{0,130,55},{0,145,55},10);
    bodies.Add(8,{0,15,74},{30,15,74},8);
    Hit actor;
    bodies.Trace({0,138,0},{0,138,90},0,2.f,actor);
    Check(actor.hit&&Near(actor.point.z,45.f)&&Near(actor.normal.z,-1.f),"animated capsule supplies a real entry and outward normal");
    actor={};
    bodies.Trace({0,138,0},{0,138,90},4,2.f,actor);
    Check(!actor.hit,"only the held ragdoll may be skipped by its gripping hand");
    bodies.Trace({15,14,38},{15,14,95},0,2.f,actor);
    Check(actor.hit&&actor.point.z>65.f&&actor.point.z<67.f,"a horizontal body stops a low wrist");
    actor={};
    bodies.Trace({15,14,70},{15,14,40},0,2.f,actor);
    Check(!actor.hit,"an outward retreat can exit a collider after tracking resumes");
    const auto preceding=result;
    const auto unavailable=[](unsigned,Vec3,Vec3,Hit&){return false;};
    Check(!Solve(hands,false,100.f,unavailable,result)&&Same(result.offset[1],preceding.offset[1]),
          "a missing native query cannot publish a partial correction");
}
void SmoothWorldContact() {
    using namespace NativeHandContact;
    constexpr float units=100.f;
    Hand hands[2]{};
    auto& hand=hands[1];
    hand.active=true;
    hand.shoulder={20.f,130.f,0.f};
    hand.wrist={{{-1,0,0},{0,1,0},{0,0,1}},{20.f,112.f,48.f}};
    const auto wall=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.z<55.f&&to.z>=55.f){
            const float t=(55.f-from.z)/(to.z-from.z);
            hit={Add(from,Scale(Subtract(to,from),t)),{0,0,-1},true};
        }
        return true;
    };
    const auto gap=[](unsigned,Vec3,Vec3,Hit&){return true;};
    Result result;
    const auto remember=[&]{
        hand.previousTarget=hand.wrist.position;
        hand.previousOffset=result.offset[1];
        hand.previous={hand.wrist.basis,Add(hand.wrist.position,hand.previousOffset)};
        hand.elapsedSeconds=.011f;hand.hasPrevious=true;hand.sameItem=true;
    };
    Check(Solve(hands,false,units,wall,result)&&result.palmMask==2,"initial palm stops at a hard surface");
    const float blocked=result.offset[1].z;
    for(unsigned i=0;i<12;++i){
        remember();
        hand.wrist.position.x+=1.f;
        Check(Solve(hands,false,units,wall,result)&&std::fabs(result.offset[1].x)<.001f&&
            hand.wrist.position.z+result.offset[1].z+.145f*units<=55.f-.022f*units,
            "sliding across a wall leaves tracked tangential movement intact");
    }
    remember();
    Check(Solve(hands,false,units,gap,result)&&result.offset[1].z<0.f&&result.offset[1].z>=blocked&&
          result.offset[1].z-hand.previousOffset.z<2.76f,
        "losing a grazing ray for one frame releases only a bounded amount of contact");
    remember();
    Check(Solve(hands,false,units,wall,result)&&hand.wrist.position.z+result.offset[1].z+14.5f<55.f&&
          std::fabs(result.offset[1].z-blocked)<1.1f,"returning contact does not fling the wrist through the wall");
    remember();
    hand.wrist.position.z-=25.f;
    Check(Solve(hands,false,units,wall,result)&&Same(result.offset[1],{}),
        "pulling the controller far enough away clears the contact immediately");
    remember();
    hand.wrist.position.z=55.f-14.5f-2.3f+.8f;
    Check(Solve(hands,false,units,wall,result)&&result.offset[1].z<-.8f&&result.offset[1].z>-1.2f,
        "a small approach blends into the collision limit with no sudden jump");
    const float supported=result.offset[1].z;
    for(unsigned i=0;i<14;++i){
        remember();hand.elapsedSeconds=i%2?.016f:0.f;
        Check(Solve(hands,false,units,wall,result)&&Near(result.offset[1].z,supported),
            "repeated contact cannot pump the soft margin, including repeated timer values");
    }
    remember();hands[0]=hand;hands[0].active=true;
    hands[0].previous.position.x-=12.f;hands[0].previousTarget.x-=12.f;hands[0].wrist.position.x-=12.f;
    Check(Solve(hands,true,units,gap,result)&&Same(result.offset[0],result.offset[1]),
        "two coupled hands recover contact as one rigid grip");
}
void RunPastDoor() {
    using namespace NativeHandContact;
    Hand hands[2]{};
    for(unsigned side=0;side<2;++side){
        auto& hand=hands[side];
        hand.active=hand.hasPrevious=true;
        hand.wrist=hand.previous={{{-1,0,0},{0,1,0},{0,0,1}},{side?1.f:-1.f,115.f,40.f}};
        hand.elapsedSeconds=.01f;hand.bodyTravel={4,0,0};
    }
    auto post=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(std::min(from.x,to.x)<=6.f&&std::max(from.x,to.x)>6.f&&from.x!=to.x){
            const auto t=(6.f-from.x)/(to.x-from.x);
            hit={Add(from,Scale(Subtract(to,from),t)),{from.x<6.f?-1.f:1.f,0,0},true};
        }
        return true;
    };
    Result result;
    bool touched=false;
    for(unsigned frame=0;frame<24;++frame){
        for(auto& hand:hands){
            hand.previousTarget=hand.wrist.position;
            hand.wrist.position=Add(hand.wrist.position,hand.bodyTravel);
            hand.shoulder={hand.wrist.position.x,130.f,0.f};
        }
        Check(Solve(hands,false,100.f,post,result),"lateral movement across a jamb is solved");
        touched|=result.palmMask!=0;
        for(unsigned side=0;side<2;++side){
            hands[side].previousOffset=result.offset[side];
            hands[side].previous.position=Add(hands[side].wrist.position,result.offset[side]);
        }
        Check(hands[0].previous.position.x<=hands[1].previous.position.x+.4f,
              "separate wall corrections cannot drag a wrist across the other hand");
        if(frame>10)Check(Same(result.offset[0],{})&&Same(result.offset[1],{}),
              "both wrists track the controllers after crossing the doorway");
    }
    Check(touched,"the lateral run includes a jamb contact");
}
void LightWallContact(){
    using namespace NativeHandContact;
    constexpr float units=100.f;
    Hand hands[2]{};
    auto& hand=hands[1];
    hand.active=true;hand.backward={.6f,0,-.8f};
    hand.shoulder={0,122,20};
    hand.wrist={{{-1,0,0},{0,1,0},{0,0,1}},{0,112,48}};
    const auto wall=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.z<55.f&&to.z>=55.f){
            const float at=(55.f-from.z)/(to.z-from.z);
            hit={Add(from,Scale(Subtract(to,from),at)),{0,0,-1},true};
        }
        return true;
    };
    Result result;
    Check(Solve(hands,false,units,wall,result)&&result.palmMask==2&&
          Near(result.offset[1].x,0)&&hand.wrist.position.z+result.offset[1].z+14.5f<55.f,
          "an oblique view never pushes a bare wrist along the wall");
    hand.hasPrevious=hand.sameItem=true;hand.elapsedSeconds=.011f;
    hand.previousTarget=hand.wrist.position;hand.previousOffset={0,0,-24};
    hand.previous={hand.wrist.basis,Add(hand.previousTarget,hand.previousOffset)};
    hand.wrist.position.x+=6.f;
    Check(Solve(hands,false,units,wall,result)&&Near(result.offset[1].x,0)&&
          result.offset[1].z>-24.f&&result.offset[1].z<-20.f,
          "a still-clear wrist tracks along the wall while a large previous correction settles");

    const auto post=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.x<0.f&&to.x>=0.f){
            const float at=-from.x/(to.x-from.x);
            const auto point=Add(from,Scale(Subtract(to,from),at));
            if(point.z>=29.f&&point.z<=33.f)hit={point,{-1,0,0},true};
        }
        return true;
    };
    hand.hasPrevious=hand.sameItem=hand.moving=true;hand.elapsedSeconds=.011f;
    hand.backward={0,0,-1};hand.shoulder={-25,112,27};
    hand.wrist.position={25,112,30};hand.previousTarget=hand.previous.position={-15,112,30};
    hand.previousOffset={};
    hand.previous.basis=hand.wrist.basis;
    Check(Solve(hands,false,units,post,result)&&result.palmMask==2&&hand.wrist.position.x+result.offset[1].x<0,
          "a newly crossed trim edge still blocks a fast sweep");
    const auto blocked=result.offset[1];
    hand.previousTarget=hand.wrist.position;
    hand.previousOffset=blocked;hand.previous.position=Add(hand.wrist.position,blocked);
    hand.wrist.position.x+=2.f;
    Check(Solve(hands,false,units,post,result)&&!result.palmMask&&
          result.offset[1].x>blocked.x+.25f&&result.offset[1].x<blocked.x+2.8f,
          "once the arm bypasses the trim, a continued wrist move sheds the stale sweep without snapping");
}
void GrazingPalmAtJamb(){
    using namespace NativeHandContact;
    struct Sweep {
        unsigned side,frames;
        float trimStart,trimHeight,rotation,interval,startTime;
        const char* expectation;
    };
    const Sweep sweeps[]={
        {0,135,12.f,17.f,.36f,.013f,0.f,"the left palm can release a rotating wrist past the jamb without snapping"},
        {1,500,16.f,15.f,.20f,.011f,.004f,"the right palm can approach the raised face without snapping"},
    };
    for(const auto& sweep:sweeps){
        const auto wall=[&](unsigned,Vec3 from,Vec3 to,Hit& hit){
            const auto ray=Subtract(to,from);
            const float trimEnd=sweep.trimStart+24.f;
            float nearest=1.00001f;
            const auto intersect=[&](float t,Vec3 normal,bool onFace){
                if(onFace&&t>=0.f&&t<=1.f&&t<nearest){
                    nearest=t;hit={Add(from,Scale(ray,t)),normal,true};
                }
            };
            if(ray.z<0.f){
                intersect(-from.z/ray.z,{0,0,1},true);
                const float t=(sweep.trimHeight-from.z)/ray.z;
                const float x=from.x+ray.x*t;
                intersect(t,{0,0,1},x>=sweep.trimStart&&x<=trimEnd);
            }
            if(ray.x>0.f){
                const float t=(sweep.trimStart-from.x)/ray.x,z=from.z+ray.z*t;
                intersect(t,{-1,0,0},z>0.f&&z<sweep.trimHeight);
            }else if(ray.x<0.f){
                const float t=(trimEnd-from.x)/ray.x,z=from.z+ray.z*t;
                intersect(t,{1,0,0},z>0.f&&z<sweep.trimHeight);
            }
            return true;
        };
        Hand hands[2]{};
        auto& palm=hands[sweep.side];
        palm.active=palm.moving=true;
        palm.shoulder={10.f,16.f,65.f};palm.backward={-.6f,0,.8f};palm.elapsedSeconds=sweep.interval;
        Result contact;
        float biggestCorrection=0.f;
        bool clear=true;
        for(unsigned frame=0;frame<sweep.frames;++frame){
            const float time=sweep.startTime+frame*sweep.interval;
            const float turn=sweep.rotation*std::sin(time*11.f);
            const Vec3 fingers{std::sin(turn),0.f,-std::cos(turn)},up{0,-1,0};
            const float slide=38.f*std::sin(2.8f*std::max(0.f,time-.65f))+(sweep.side?19.f:-19.f);
            const float depth=16.f-22.f*std::min(time/.65f,1.f)+24.f*std::clamp((time-4.9f)/.6f,0.f,1.f);
            const Vec3 tip{slide,0.f,depth};
            palm.wrist={{Cross(fingers,up),up,fingers},Subtract(tip,Scale(fingers,14.5f))};
            if(!Solve(hands,false,100.f,wall,contact)){Check(false,"a grazing palm can be solved against the jamb");return;}
            const auto offset=contact.offset[sweep.side];
            if(frame>3)biggestCorrection=std::max(biggestCorrection,Length(Subtract(palm.previousOffset,offset)));
            const auto correctedTip=Add(tip,offset);
            const bool overTrim=correctedTip.x>=sweep.trimStart&&correctedTip.x<=sweep.trimStart+24.f;
            clear=clear&&correctedTip.z>=(overTrim?sweep.trimHeight:0.f);
            palm.hasPrevious=palm.sameItem=true;
            palm.unresolved=(contact.unresolvedMask&(1u<<sweep.side))!=0;
            palm.previousTarget=palm.wrist.position;
            palm.previousOffset=offset;
            palm.previous={palm.wrist.basis,Add(palm.wrist.position,offset)};
        }
        Check(clear,"the corrected fingertips stay outside both solid faces");
        Check(biggestCorrection<4.5f,sweep.expectation);
        if(!sweep.side)Check(palm.previousOffset.z<11.f,"the palm releases its contact after reaching the other side of the trim");
    }
}
void RecheckLimitedReach(){
    using namespace NativeHandContact;
    Hand hands[2]{};
    for(unsigned side=0;side<2;++side){
        auto& hand=hands[side];hand.active=true;
        hand.wrist={{{-1,0,0},{0,1,0},{0,0,1}},{side?140.f:11.f,115.f,40.f}};
        hand.shoulder={-16.f,115.f,40.f};
    }
    const auto wall=[](unsigned side,Vec3 from,Vec3 to,Hit& hit){
        if(side==1&&from.x<0.f&&to.x>=0.f){
            const float t=-from.x/(to.x-from.x);
            hit={Add(from,Scale(Subtract(to,from),t)),{-1,0,0},true};
        }
        return true;
    };
    Result result;
    Check(Solve(hands,false,100.f,wall,result)&&result.unresolvedMask==2,
          "an extreme requested position is marked infeasible past the correction limit");
    auto& right=hands[1];
    right.previous=right.wrist;
    right.previous.position=Add(right.wrist.position,result.offset[1]);
    right.previousOffset=result.offset[1];right.previousTarget=right.wrist.position;
    right.hasPrevious=right.unresolved=true;
    right.wrist.position.x=12.f;
    Check(Solve(hands,false,100.f,wall,result)&&result.unresolvedMask==0&&
          Add(right.wrist.position,result.offset[1]).x<-3.09f,
          "the shoulder recovers a wrist across a thin face, even if the other controller almost touches the raw wrist");
}
void RifleContact(){
    using namespace NativeHandContact;
    Hand hands[2]{};
    for(unsigned side=0;side<2;++side){
        hands[side].active=true;
        hands[side].wrist={{{-1,0,0},{0,1,0},{0,0,1}},{10.f,120.f,side?1.f:36.f}};
        hands[side].shoulder={10.f,135.f,-20.f};
        hands[side].backward={0,0,-1};
        hands[side].elapsedSeconds=.011f;hands[side].sameItem=true;
    }
    auto& rifle=hands[1];
    rifle.item.Push({65.f,0,0});rifle.item.firearm=true;
    const auto wall=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.z<68.f&&to.z>=68.f){
            const auto t=(68.f-from.z)/(to.z-from.z);
            hit={Add(from,Scale(Subtract(to,from),t)),{0,0,-1},true};
        }
        return true;
    };
    Result result;
    unsigned probes=0;
    const auto clear=[&](unsigned,Vec3,Vec3,Hit&){++probes;return true;};
    Check(Solve(hands,true,100.f,clear,result)&&probes==5,
          "rifle and connected support use the weapon and wrist probes without the redundant palm flanks");
    Check(Solve(hands,true,100.f,wall,result)&&result.offset[1].z<0.f,
          "a rifle retracts along the arm as its muzzle approaches a wall");
    for(unsigned n=0;n<63;++n){
        for(unsigned side=0;side<2;++side){
            auto& hand=hands[side];
            hand.hasPrevious=true;hand.previousTarget=hand.wrist.position;
            hand.previousOffset=result.offset[side];
            hand.previous={hand.wrist.basis,Add(hand.wrist.position,result.offset[side])};
        }
        for(auto& hand:hands)hand.wrist.position.z+=(n<18?.65f:n<31||n>=50?0.f:-1.5f);
        Check(Solve(hands,true,100.f,wall,result)&&std::fabs(result.offset[1].z-rifle.previousOffset.z)<2.8f,
              "the rifle retracts and returns continuously");
        const auto right=Add(rifle.wrist.position,result.offset[1]);
        const auto left=Add(hands[0].wrist.position,result.offset[0]);
        Check(right.z+65.f<=68.f-2.49f&&Same(result.offset[0],result.offset[1])&&
              std::fabs(Length(Subtract(left,right))-35.f)<.004f,
              "the muzzle stays in front of the wall with the tracked orientation and a rigid foregrip");
    }
    Check(Same(result.offset[1],{}),
          "the rifle returns to the tracking pose after the wall clears");

    rifle.hasPrevious=true;rifle.sameItem=true;
    rifle.previousTarget=rifle.wrist.position;
    rifle.previousOffset={0,0,-14.f};
    const auto released=RecoverOffset(rifle,100.f);
    Check(released.z>rifle.previousOffset.z&&released.z<-12.f,
          "an uncertain edge sample can only relax a firearm's correction gradually");
    rifle.previous.position=Add(rifle.previousTarget,rifle.previousOffset);
    rifle.wrist.position.x+=4.f;
    const auto following=Add(rifle.wrist.position,UnverifiedOffset(rifle,100.f));
    Check(Near(following.x,rifle.previous.position.x+4.f)&&following.z>rifle.previous.position.z,
          "an unavailable sweep keeps sideways movement and eases the previous local retraction");
    rifle.previousOffset={};
    Check(Same(UnverifiedOffset(rifle,100.f),{}),"a clear firearm never freezes with an uncertified opposite-hand sweep");
    rifle.sameItem=false;
    Check(Same(RecoverOffset(rifle,100.f),{}),
          "a replacement firearm cannot inherit contact from the old model");
}
void SoftActorContact(){
    using namespace NativeHandContact;
    Hand hand;
    hand.active=true;
    hand.wrist={{{-1,0,0},{0,1,0},{0,0,1}},{0,110,42}};
    Bodies bodies;
    bodies.Add(1,{0,95,62},{0,136,62},14);
    const auto offset=SoftBodyOffset(hand,hand.wrist.position,bodies,100.f);
    Check(offset.z<0.f&&offset.z>=-3.2f&&std::fabs(offset.x)<.001f,
          "a bare palm can touch an NPC with at most 3.2 cm of visual pushback");
    hand.hasPrevious=true;hand.elapsedSeconds=.011f;hand.previousBodyOffset=offset;
    const auto released=SoftBodyOffset(hand,hand.wrist.position,Bodies{},100.f);
    Check(released.z>offset.z&&released.z<0.f,"actor clearance eases the local palm offset without pinning the wrist");
    hand.item.Push({65,0,0});
    Check(Same(SoftBodyOffset(hand,hand.wrist.position,bodies,100.f),{}),"animated bodies cannot displace a held rifle");
    hand.item={};hand.ignoredBody=1;
    Check(Same(SoftBodyOffset(hand,hand.wrist.position,bodies,100.f),{}),"a ragdoll grip keeps its own interaction pose");
}
void ObliqueWallAndJamb(){
    using namespace NativeHandContact;
    const auto corner=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        const auto movement=Subtract(to,from);
        float closest=2.f;
        const auto surface=[&](float phase,Vec3 normal){
            if(phase>=0.f&&phase<=1.f&&phase<closest){
                closest=phase;
                hit={Add(from,Scale(movement,phase)),normal,true};
            }
        };
        if(from.z<55.f&&to.z>=55.f){
            const float phase=(55.f-from.z)/movement.z;
            if(from.x+phase*movement.x<=0.f)surface(phase,{0,0,-1});
        }
        if(from.x>0.f&&to.x<=0.f){
            const float phase=-from.x/movement.x;
            if(from.z+phase*movement.z>=55.f)surface(phase,{1,0,0});
        }
        return true;
    };
    Hand hands[2]{};
    for(unsigned side=0;side<2;++side){
        auto& hand=hands[side];
        hand.active=true;
        hand.shoulder={14.f,130.f,15.f};
        hand.wrist={{{-1,0,0},{0,1,0},{0,0,1}},{side?12.49f:4.f,110.f,side?45.f:47.f}};
        hand.backward={0,0,-1};
        hand.elapsedSeconds=.011f;
    }
    auto& rifle=hands[1];
    rifle.item.Push({40.f,0,50.f});rifle.item.firearm=true;
    Result result;
    Check(Solve(hands,true,100.f,corner,result)&&result.itemMask==2&&Near(result.offset[1].x,0.f),
          "the front of a finite wall takes up rifle reach without moving the wrist sideways");
    const auto oldOffset=result.offset[1];
    for(unsigned n=0;n<20;++n){
        for(unsigned side=0;side<2;++side){
            auto& hand=hands[side];
            hand.hasPrevious=true;hand.previousTarget=hand.wrist.position;
            hand.previousOffset=result.offset[side];
            hand.previous={hand.wrist.basis,Add(hand.wrist.position,result.offset[side])};
            hand.wrist.position.x+=(n?.30f:.02f);
        }
        Check(Solve(hands,true,100.f,corner,result)&&Same(result.offset[0],result.offset[1])&&
              std::fabs(result.offset[1].x)<.02f&&std::fabs(result.offset[1].z-oldOffset.z)<3.f,
              "crossing the corner with the muzzle in contact does not shove either wrist sideways");
        Hit interpenetration;
        const auto wrist=Add(rifle.wrist.position,result.offset[1]);
        corner(1,wrist,Add(wrist,{-50.f,0.f,40.f}),interpenetration);
        Check(!interpenetration.hit,"the fixed-orientation rifle still clears both faces of the corner");
    }
    const auto beside=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        if(from.x>0.f&&to.x<=0.f){
            const auto phase=-from.x/(to.x-from.x);
            hit={Add(from,Scale(Subtract(to,from),phase)),{1,0,0},true};
        }
        return true;
    };
    for(auto& hand:hands)hand.hasPrevious=false;
    Check(Solve(hands,true,100.f,beside,result)&&result.offset[1].x>0.f&&Near(result.offset[1].z,0.f),
          "a real side wall stops the rifle when rearward motion cannot clear it");
}
void StepContact(){
    using namespace NativeHandContact;
    const auto step=[](unsigned,Vec3 from,Vec3 to,Hit& hit){
        const auto direction=Subtract(to,from);
        float closest=2.f;
        const auto enter=[&](float phase,Vec3 normal){
            if(phase>=0.f&&phase<=1.f&&phase<closest){
                closest=phase;
                hit={Add(from,Scale(direction,phase)),normal,true};
            }
        };
        for(const float depth:{55.f,40.f})if(from.z<depth&&to.z>=depth){
            const float phase=(depth-from.z)/direction.z;
            if((from.x+phase*direction.x<0.f)==(depth==55.f))enter(phase,{0,0,-1});
        }
        if(from.x<0.f&&to.x>=0.f){
            const float phase=-from.x/direction.x;
            const float depth=from.z+phase*direction.z;
            if(depth>=40.f&&depth<55.f)enter(phase,{-1,0,0});
        }
        return true;
    };
    Hand hands[2]{};
    auto& hand=hands[1];
    hand.active=hand.sameItem=true;
    hand.wrist={{{-1,0,0},{0,1,0},{0,0,1}},{-4.5f,110.f,45.f}};
    hand.shoulder={-4.5f,135.f,5.f};
    hand.backward={0,0,-1};
    hand.elapsedSeconds=.01f;
    Result result;
    Check(Solve(hands,false,100.f,step,result)&&result.palmMask==2,"the hand starts at the recessed face");
    for(unsigned i=0;i<16;++i){
        hand.hasPrevious=true;
        hand.moving=i<6;
        hand.previousTarget=hand.wrist.position;
        hand.previousOffset=result.offset[1];
        hand.previous={hand.wrist.basis,Add(hand.wrist.position,result.offset[1])};
        hand.wrist.position.x=hand.shoulder.x=.55f;
        Check(Solve(hands,false,100.f,step,result),"the raised face can be reached continuously");
        const auto wrist=Add(hand.wrist.position,result.offset[1]);
        Check(Length(Subtract(wrist,hand.previous.position))<=2.401f,
              "a sudden change in face depth cannot teleport the visible wrist");
        Hit inside;
        step(1,wrist,Add(wrist,{0,0,14.5f}),inside);
        Check(!inside.hit,"the eased position still keeps the fingertips in front of the geometry");
    }
    Check(std::fabs(result.offset[1].x)<.01f&&hand.wrist.position.z+result.offset[1].z<25.f,
          "the wrist resumes tracked lateral placement at the protruding face");
}
}
int main() {
    WorldContact();
    SmoothWorldContact();
    RunPastDoor();
    LightWallContact();
    GrazingPalmAtJamb();
    RecheckLimitedReach();
    RifleContact();
    SoftActorContact();
    ObliqueWallAndJamb();
    StepContact();
    CameraPose base; base.position={10,150,20};
    const float identity[9]={1,0,0,0,1,0,0,0,1};
    CameraPose left,right;
    Check(NativeHandsMath::ControllerTarget(base,base.position,{},identity,{-0.2f,1.3f,-.4f},{0,1.6f,0},0,100,1.25f,left),"left pose accepted");
    Check(Same(left.position,{50,120,40}),"controller translated from live head to native head, exactly once");
    Check(NativeHandsMath::ControllerTarget(base,base.position,{},identity,{.2f,1.3f,-.4f},{0,1.6f,0},1,100,1.25f,right),"right pose accepted");
    Check(Same(right.position,{50,120,0}),"right controller remains on right side");
    Check(Same(left.basis.right,base.basis.forward)&&Same(right.basis.right,base.basis.forward),"native wrist +X/fingers point along controller -Z");
    Check(Same(Scale(left.basis.up,-1),base.basis.up)&&Same(right.basis.up,base.basis.up),"mirrored thumbs both point up");
    Check(ValidatePose(left)&&ValidatePose(right),"native wrist bases retain native handedness");

    const float angle=.5f*3.14159265358979323846f;
    const float q[4]={0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
    float rotation[9];Hands::RotationFromQuat(q,rotation);
    CameraPose turned;
    Check(NativeHandsMath::ControllerTarget(base,base.position,{},rotation,{0,1.6f,-.4f},{0,1.6f,0},1,100,1.25f,turned),"yawed controller accepted");
    Check(Same(turned.basis.right,Scale(base.basis.right,-1)),"positive physical yaw turns fingers left, without matrix inversion");

    CameraPose recentered;
    const Quat reference{q[0],q[1],q[2],q[3]};
    const Vec3 hand=Rotate(reference,{.2f,-.3f,-.4f});
    const Vec3 headTracking{3.f,1.6f,-2.f};
    Check(NativeHandsMath::ControllerTarget(base,base.position,reference,rotation,Add(headTracking,hand),headTracking,1,100,1.25f,recentered),"recentered controller accepted");
    Check(Same(recentered.position,right.position)&&Same(recentered.basis,right.basis),"recenter yaw uses same reference for position and rotation");
    CameraPose translatedPair;
    const Vec3 pairHead{.1f,1.6f,0};
    const Vec3 pairWorldHead=Add(base.position,Scale(MapTracking(base.basis,{.1f,0,0}),100));
    Check(NativeHandsMath::ControllerTarget(base,pairWorldHead,{},identity,{.2f,1.3f,-.4f},pairHead,1,100,1.25f,translatedPair),"translated stereo pair accepted");
    Check(Same(translatedPair.position,right.position),"stationary world controller remains fixed when matching camera-pair head translates");

    // Character-eye lock deliberately ignores a stale room-scale origin.
    // Controller position must remain relative to the same physical head,
    // even after a large common relocation of the user and controllers.
    CameraPose anatomical=base;anatomical.position={3.08546f,152.61857f,-27.70440f};
    CameraPose headLocked,lockedHand,movedLockedHand;
    const Vec3 physicalHead{.35f,.78f,.46f},physicalHand{.55f,.48f,.06f};
    Check(Compose(anatomical,{}, {},{},100,headLocked)&&Same(headLocked.position,anatomical.position),"zero head translation anchors the camera at actual eye midpoint");
    Check(NativeHandsMath::ControllerTarget(anatomical,headLocked.position,{},identity,physicalHand,physicalHead,1,100,1.25f,lockedHand),"head-locked anatomical hand target accepted");
    const Vec3 relocated{-.8f,.6f,.9f};
    Check(NativeHandsMath::ControllerTarget(anatomical,headLocked.position,{},identity,Add(physicalHand,relocated),Add(physicalHead,relocated),1,100,1.25f,movedLockedHand),"relocated physical user remains tracked");
    Check(Same(lockedHand.position,movedLockedHand.position)&&Same(lockedHand.basis,movedLockedHand.basis),"head locking does not drag hands toward old room origin");
    Check(Same(Subtract(lockedHand.position,anatomical.position),{40,-30,-20}),"hand translation shares exact anatomical camera origin and reference axes");

    CameraPose clamped;
    Check(NativeHandsMath::ControllerTarget(base,{0,0,0},{},identity,{0,0,-10},{0,0,0},1,100,1.25f,clamped),"out-of-reach sample accepted with clamp");
    Check(Same(clamped.position,{125,0,0}),"hand reach clamped radially in metres");
    CameraPose previous=clamped;
    float corrupt[9]={1,0,0,0,1,0,0,0,std::numeric_limits<float>::quiet_NaN()};
    Check(!NativeHandsMath::ControllerTarget(base,{0,0,0},{},corrupt,{0,0,0},{0,0,0},1,100,1.25f,clamped),"invalid controller orientation rejected");
    Check(Same(previous.position,clamped.position)&&Same(previous.basis,clamped.basis),"invalid sample leaves output untouched");
    Check(!NativeHandsMath::ControllerTarget(base,{0,0,0},{},identity,{0,0,0},{0,0,0},2,100,1.25f,clamped),"invalid hand side rejected");

    Hands::Pose pose;pose.orientationValid=true;pose.positionValid=true;pose.tick=100;
    Check(Hands::Fresh(pose,200)&&!Hands::Fresh(pose,201)&&!Hands::Fresh(pose,99),"controller tracking expires and rejects future timestamps");
    pose.tick=0xfffffff0;
    Check(Hands::Fresh(pose,0x20),"tracking expiry tolerates DWORD timer wrap");
    std::printf("Native hands math: %s\n",failures?"FAILED":"passed");
    return failures?1:0;
}

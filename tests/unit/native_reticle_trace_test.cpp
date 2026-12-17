#include "game/hud/native_reticle_trace_math.hpp"
#include "game/hud/native_reticle.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeReticleTraceMath;
namespace {unsigned checks=0;void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}}
int main(){
    Collision c;Check(Segment({20,160,30},{0,0,1},10000,c),"physical controller muzzle creates native100m collision segment");
    Check(c.origin.x==20&&c.delta.z==10000&&c.fraction==1&&c.reference==0&&c.enabled==1,
        "private COLI initializes exact native constructor semantics without old projectile state");
    c.fraction=.01f;c.point={20,160,130};Vec3 point;float distance=0;
    Check(Surface(true,c,100,point,distance)&&distance==100,"native static hit at1m does not require an item reference");
    c.reference=0x40012340;Check(Surface(true,c,100,point,distance),"real dynamic actor/item hit uses the same segment validation");
    const auto oldPoint=point;const auto oldDistance=distance;
    Check(!Surface(false,c,100,point,distance)&&distance==oldDistance&&point.z==oldPoint.z,
        "native miss cannot reuse a stale valid point/reference left in collision storage");
    c.point.x+=2;Check(!Surface(true,c,100,point,distance),"malformed hit away from queried ray cannot claim surface depth");
    c.point.x-=2;c.fraction=.2f;Check(!Surface(true,c,100,point,distance),"point inconsistent with native hit fraction is rejected");
    c.fraction=-.01f;Check(!Surface(true,c,100,point,distance),"behind-segment fraction cannot create a surface marker");
    c.fraction=1.01f;Check(!Surface(true,c,100,point,distance),"beyond-segment fraction cannot create a surface marker");
    c.fraction=std::numeric_limits<float>::quiet_NaN();Check(!Surface(true,c,100,point,distance),"nonfinite native fraction is rejected");
    c.fraction=.01f;c.point.z=std::numeric_limits<float>::infinity();Check(!Surface(true,c,100,point,distance),"nonfinite hit point cannot reach renderer");
    Collision before=c;Check(!Segment({},{0,0,0},10000,c)&&c.fraction==before.fraction,"invalid ray cannot partially mutate private native query");
    NativeReticle::Sprite sprite;sprite.width=.5f;sprite.height=.5f;NativeReticle::Atlas(3,sprite);
    CameraPose left,right;left.basis=right.basis={{0,0,1},{0,1,0},{1,0,0}};left.position.x=-3.2f;right.position.x=3.2f;
    const float fov[]={1,1,1,1};float projection[16];ApplyEyeProjection(projection,fov,5,30000,false);
    NativeReticle::Sprite a,b;Vec3 la,ra,lf,rf;
    Check(NativeReticle::PlaceWorld({0,0,100},left,projection,100,10,.6f,1,sprite,3,a,&la)&&
        NativeReticle::PlaceWorld({0,0,100},right,projection,100,10,.6f,1,sprite,3,b,&ra),"both eyes project the SAME actual near-wall hit");
    Check(std::fabs((la.x-ra.x)-.064f)<1e-6f,"actual1m wall reticle has physical IPD/1m stereo disparity");
    Check(NativeReticle::Place({},{0,0,1},left,projection,100,5,10,.6f,1,sprite,3,a,&lf)&&
        NativeReticle::Place({},{0,0,1},right,projection,100,5,10,.6f,1,sprite,3,b,&rf),"native MISS retains explicitly configured5m direction fallback");
    Check(std::fabs((la.x-ra.x)-5*(lf.x-rf.x))<1e-6f,"surface depth removes the exact5x vergence error of fixed5m marker on1m geometry");
    std::printf("Native reticle surface geometry: %u checks passed.\n",checks);
}

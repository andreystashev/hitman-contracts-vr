#include "game/hud/native_reticle.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
using namespace NativeReticle;
namespace {unsigned checks=0;void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}}
int main(){
    Sprite original;original.width=.664545655f;original.height=.82501137f;original.color=0xffc8e8ff;
    Atlas(3,original);
    for(int mode=1;mode<=8;++mode){auto icon=original;Check(Atlas(mode,icon)&&Valid(icon),"all eight original native atlas cells remain valid");
        Check(icon.u0==float((mode-1)%4)/4&&icon.u1-icon.u0==.25f&&icon.v0==(mode>4?.5f:0)&&icon.v1-icon.v0==.5f,
            "UV field order matches real58A610: u0,u1,v0,v1");
        Check(icon.width==original.width&&icon.height==original.height&&icon.color==original.color,
            "native atlas selection preserves original icon dimensions and colour");}
    // Independent live PID4848 texture43/44 bytes, not produced by Atlas().
    const float captured[]={0,0,0,.25f,.5f,0,.5f,.519199967f,.692266643f};
    Sprite live;std::memcpy(&live,captured,sizeof(captured));live.color=0xffffffff;
    Check(Valid(live)&&live.u0==.25f&&live.u1==.5f&&live.v0==0&&live.v1==.5f,
        "captured original native top-row SpriteData is valid in its real memory layout");
    auto bottom=live;Atlas(6,bottom);float bottomBytes[9];std::memcpy(bottomBytes,&bottom,sizeof(bottomBytes));
    Check(bottomBytes[3]==.25f&&bottomBytes[4]==.5f&&bottomBytes[5]==.5f&&bottomBytes[6]==1,
        "native bottom-row UVs occupy exact +0C/+10/+14/+18 fields");
    CameraPose eye;eye.basis={{0,0,1},{0,1,0},{1,0,0}};
    const float fov[]={1.1f,.9f,1.05f,.95f};float projection[16];ApplyEyeProjection(projection,fov,5,30000,false);
    Sprite left,right;Vec3 a,b;
    Check(Place({-25,3,20},{0,0,1},eye,projection,100,5,10,.6019f,1.074f,original,3,left,&a),"left native weapon ray projects to its own sprite");
    Check(Place({25,-3,20},{0,0,1},eye,projection,100,5,10,.6019f,1.074f,original,3,right,&b),"right native weapon ray projects independently");
    Check(a.x<b.x&&a.y>b.y,"both native weapons retain distinct directions and vertical position");
    Check(std::fabs(left.position.x*projection[0]/10+projection[8]-a.x)<1e-6f&&
        std::fabs(left.position.y*projection[5]/10+projection[9]-a.y)<1e-6f,
        "native XYZ sprite plus exact GPU projection round-trips asymmetric eye position once");
    CameraPose other=eye;other.position.x=6.4f;Sprite shifted;Vec3 c;
    Check(Place({-25,3,20},{0,0,1},other,projection,100,5,10,.6019f,1.074f,original,3,shifted,&c)&&c.x<a.x,
        "finite native aim point has correct IPD disparity instead of duplicated screen coordinates");
    Check(std::fabs((a.x-c.x)-6.4f*projection[0]/520)<1e-6f,"stereo disparity equals actual native muzzle endpoint depth");
    Check(left.width==original.width&&left.height==original.height&&left.color==original.color,
        "placing a weapon reticle cannot replace native textured sprite styling");
    const auto before=left;
    Check(!Place({0,0,-1000},{0,0,-1},eye,projection,100,5,10,.6f,1,original,3,left)&&!std::memcmp(&left,&before,sizeof(left)),
        "behind-eye aim never mutates queued native sprite data");
    Check(!Place({},{0,0,1},eye,projection,100,.1f,10,.6f,1,original,3,left),"unsafe aim distance rejected");
    Check(Place({},{0,0,1},eye,projection,100,5,10,.6f,1,live,0,left)&&
        left.u0==live.u0&&left.u1==live.u1&&left.v0==live.v0&&left.v1==live.v1,
        "an authorized weapon marker retains the original sprite UVs before the first native atlas mode");
    Check(!Place({},{0,0,1},eye,projection,100,5,10,0,1,original,3,left),"invalid native HUD camera cannot invent pixel scaling");
    auto invalid=original;invalid.width=std::numeric_limits<float>::quiet_NaN();
    Check(!Place({},{0,0,1},eye,projection,100,5,10,.6f,1,invalid,3,left),"nonfinite native sprite rejected atomically");
    const float realFov[2][4]={{1.510f,1.180f,1.311f,1.406f},{1.180f,1.510f,1.311f,1.406f}};
    const Vec3 surface{27,8,1586};float visible[2][2]{};
    for(unsigned side=0;side<2;++side){
        auto e=eye;e.position.x=side?3.2f:-3.2f;float p[16];ApplyEyeProjection(p,realFov[side],5,30000,false);
        Sprite fixed;Vec3 expected;
        Check(PlaceWorld(surface,e,p,100,10,.3311258f,1.074f,original,3,fixed,&expected),"real asymmetric headset FOV places one native surface");
        visible[side][0]=fixed.position.x*p[0]/10+p[8];visible[side][1]=fixed.position.y*p[5]/10+p[9];
        Check(std::fabs(visible[side][0]-expected.x)<1e-6f&&std::fabs(visible[side][1]-expected.y)<1e-6f,
            "later GPU draw applies each eye offset exactly once, independent of old symmetric CPU pers");
        const float legacy=expected.x*.5f/.3311258f*p[0]+p[8];
        Check(std::fabs(legacy-expected.x)>.10f,"regression has meaningful separation: old CPU inverse creates a large doubled-eye centre error");
    }
    const float correctedL=(visible[0][0]-(realFov[0][0]-realFov[0][1])/(realFov[0][0]+realFov[0][1]))*(realFov[0][0]+realFov[0][1])*.5f;
    const float correctedR=(visible[1][0]-(realFov[1][0]-realFov[1][1])/(realFov[1][0]+realFov[1][1]))*(realFov[1][0]+realFov[1][1])*.5f;
    Check(std::fabs(correctedL-correctedR-6.4f/surface.z)<1e-6f,"real asymmetric eye images reconstruct only actual6.4cm IPD surface disparity");
    std::printf("Original native reticle geometry: %u checks passed.\n",checks);
}

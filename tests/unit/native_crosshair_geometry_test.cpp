#include "game/hud/native_crosshair_geometry.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
using namespace NativeCrosshairGeometry;
namespace {
unsigned checks=0;
void Check(bool okay,const char* message){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-6f;}
}
int main(){
    CameraPose eye;eye.basis={{0,0,1},{0,1,0},{1,0,0}};
    Shape left,right;
    Check(Build({-25,-10,40},{0,0,1},eye,100,5,left),"left native muzzle ray creates its own reticle");
    Check(Build({25,-10,40},{0,0,1},eye,100,5,right),"right native muzzle ray creates its own reticle");
    Check(Near(left.center,{-25,-10,540})&&Near(right.center,{25,-10,540}),"centres come from native muzzle plus aim distance, not wrist or screen centre");
    for(unsigned i=0;i<VertexCount;++i) {
        Check(Finite(left.vertices[i].position)&&Finite(right.vertices[i].position),"all crosshair geometry is finite");
        Check(left.vertices[i].color==(i<24?0xff101010u:0xffeeeeeeu),"outline precedes off-white cross arms");
    }
    CameraPose other=eye;eye.position.x=-3.2f;other.position.x=3.2f;Shape a,b;
    Check(Build({0,0,40},{0,0,1},eye,100,5,a)&&Build({0,0,40},{0,0,1},other,100,5,b),"each tracked stereo eye builds its own projected marker");
    Check(Near(a.center,b.center),"stereo eyes agree on one actual world aimpoint");
    const auto project=[](Vec3 p,const CameraPose& camera){auto v=Subtract(p,camera.position);return Dot(v,camera.basis.right)/Dot(v,camera.basis.forward);};
    Check(project(a.center,eye)>0&&project(b.center,other)<0,"finite-distance marker has correct stereo disparity instead of screen-locked double vision");
    Shape far;Check(Build({0,0,40},{0,0,1},eye,100,10,far),"bounded range can be configured");
    const float nearSize=project(a.vertices[0].position,eye)-project(a.center,eye);
    const float farSize=project(far.vertices[0].position,eye)-project(far.center,eye);
    Check(std::fabs(nearSize-farSize)<1e-6f,"crosshair retains angular size at different aim distances");
    CameraPose turned;turned.position={123,50,-456};turned.basis={{1,0,0},{0,1,0},{0,0,-1}};
    Shape rotated;Check(Build({160,20,-430},{1,0,0},turned,100,5,rotated)&&Near(rotated.center,{660,20,-430}),"native world yaw and translations preserve barrel direction");
    const auto unchanged=rotated;
    Check(!Build({0,0,-600},{0,0,1},other,100,5,rotated)&&!std::memcmp(&unchanged,&rotated,sizeof(rotated)),"markers behind the viewer are rejected without changing output");
    Check(!Build({},{0,0,0},eye,100,5,rotated),"invalid zero barrel direction rejected");
    Check(!Build({},{0,0,1},eye,100,.1f,rotated)&&!Build({},{0,0,1},eye,100,21,rotated),"unsafe aim-distance settings rejected");
    Check(!Build({},{0,0,1},eye,std::numeric_limits<float>::quiet_NaN(),5,rotated),"nonfinite world scale cannot create overlay vertices");
    std::printf("Native per-weapon crosshair geometry: %u checks passed.\n",checks);
}

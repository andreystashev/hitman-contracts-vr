#include "game/hud/native_billboards_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <initializer_list>
using namespace NativeCameraMath;
namespace {unsigned checks=0;void Check(bool yes,const char* message){++checks;if(!yes){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}bool Near(Vec3 a,Vec3 b,float e=.003f){const auto d=Subtract(a,b);return Dot(d,d)<e*e;}}
int main(){
 using namespace NativeBillboardsMath;
 Check(SkyName("Moon",5)&&SkyName("Cloud_03",9)&&SkyName("CLOUDS_02",10),"only bounded named sky sprites accepted");
 for(const char* name:{"Rain","HUD_Moon","MoonParticle","Sky_Sphere_01","Blood","Moonlight"})Check(!SkyName(name,unsigned(std::strlen(name)+1)),"non-sky and authored sky geometry rejected");
 const char noTerm[]={'M','o','o','n'};Check(!SkyName(noTerm,4),"unterminated asset name rejected");
 const Vec3 center{12,166,-57},object{12811,28000,13600};Basis expected{};bool first=true;
 for(float yaw:{-1.5707963f,0.f,.42f,1.5707963f})for(float pitch:{-.7f,0.f,.55f}){
  CameraPose base;base.basis={{0,0,1},{0,1,0},{1,0,0}};base.position=center;
  Quat q=Multiply({0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)},{std::sin(pitch*.5f),0,0,std::cos(pitch*.5f)});
  for(float offset:{-.0315f,.0315f}){
   CameraPose eye;Check(Compose(base,q,{},{offset,0,0},100,eye),"fixture actual tracked eye valid");
   CameraPose view;view.basis=Inverse(eye.basis);view.position=Scale(Transform(view.basis,eye.position),-1);
   Check(MainView(view,eye,100),"native view belongs to exact current eye");
   Basis fixed;Check(Facing(object,center,view.basis,fixed),"private billboard view basis valid");
   Basis world{Transform(eye.basis,fixed.forward),Transform(eye.basis,fixed.up),Transform(eye.basis,fixed.right)};
   if(first){expected=world;first=false;}Check(Near(expected.forward,world.forward)&&Near(expected.up,world.up)&&Near(expected.right,world.right),"world orientation independent of HMD yaw/pitch and stereo eye");
   const Vec3 modelVertex{33,77,0};const Vec3 direct=Transform(view.basis,Add(object,Transform(world,modelVertex)));
   const Vec3 corrected=Add(Transform(view.basis,object),Transform(fixed,modelVertex));
   Check(Near(direct,corrected,.02f),"native vertex view transformation equals stable world billboard");

   auto mirror=view;mirror.position.x+=50;Check(!MainView(mirror,eye,100),"auxiliary or mirror origin cannot inherit current frame authorization");
   auto wrong=view;wrong.basis=base.basis;if(std::fabs(yaw)+std::fabs(pitch)>.01f)Check(!MainView(wrong,eye,100),"stale or other view orientation rejected");
  }
 }
 Basis untouched;const Basis before=untouched;Check(!Facing(center,center,untouched,untouched)&&!std::memcmp(&before,&untouched,sizeof(before)),"degenerate eye/object leaves output unchanged");
 Check(!Facing({0,100,0},{0,0,0},before,untouched),"vertical pole degeneracy safely preserves native basis");
 auto invalid=before;invalid.forward.x=std::numeric_limits<float>::quiet_NaN();Check(!Facing(object,center,invalid,untouched),"nonfinite view rejected");
 std::printf("Native billboard world/view maths: %u checks passed.\n",checks);
}

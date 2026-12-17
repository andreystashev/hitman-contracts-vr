#include "game/character/native_head_skin_view.hpp"
#include <map>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using namespace NativeHeadSkinView;
namespace {unsigned checks=0;void Check(bool b,const char* s){++checks;if(!b){std::fprintf(stderr,"FAIL: %s\n",s);std::exit(1);}}}
int main(){
 std::uint32_t saved[11]{};std::map<std::uintptr_t,std::uintptr_t> fields;const auto read=[&](auto at,auto& out){auto i=fields.find(at);if(i==fields.end())return false;out=i->second;return true;};Draw draw;
 saved[1]=0x8000;saved[2]=0x1000;fields[0x100C]=0x9000;
 Check(Extract(saved,0x1D593C,read,draw)&&draw.view==0x9000&&draw.renderer==0x8000,"standard skinned GPU path extracts actual EBP-frame camera and ESI renderer");
 saved[4]=0x7000;fields[reinterpret_cast<std::uintptr_t>(saved)+44+0x1E4]=0xA000;
 Check(Extract(saved,0x1D62B4,read,draw)&&draw.view==0xA000&&draw.renderer==0x7000,"second GPU path uses correct original caller ESP and EBX renderer");
 saved[4]=0x2000;fields[0x200C]=0xB000;
 Check(Extract(saved,0x1D6D62,read,draw)&&draw.view==0xB000&&draw.renderer==0x8000,"aligned GPU path extracts original EBX argument frame, not EBP scratch");
 const auto before=draw;Check(!Extract(saved,0x1D593D,read,draw)&&draw.view==before.view,"unknown caller cannot guess layout or mutate output");
 CameraPose eye;eye.basis={{0,0,1},{0,1,0},{1,0,0}};eye.position={12,166,-57};CameraPose view;view.basis=Inverse(eye.basis);view.position=Scale(Transform(view.basis,eye.position),-1);
 Check(Matches(view,eye),"exact native model-to-view camera matches current VR eye");
 for(float x:{6.3f,50.f,1000.f}){auto other=view;other.position.x+=x;Check(!Matches(other,eye),"opposite stereo eye, mirror and shadow origin cannot inherit main-view head cut");}
 auto mirror=view;mirror.basis.right=Scale(mirror.basis.right,-1);Check(!Matches(mirror,eye),"mirror reflection handedness retains original full head");
 for(float yaw:{.3f,1.57f,3.14f}){CameraPose next;const Quat q={0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)};Check(Compose(eye,q,{},{},100,next),"tracked camera fixture valid");auto matching=view;matching.basis=Inverse(next.basis);matching.position=Scale(Transform(matching.basis,next.position),-1);Check(Matches(matching,next)&&!Matches(view,next),"actual current view accepted and stale view rejected after HMD turn");}
 constexpr std::uintptr_t image=0x400000,renderer=0x20000,engine=0x30000;std::uintptr_t target=0;
 fields[image+0x393DDC]=engine;fields[engine+0x5D]=0;fields[renderer+0x13E6]=0xEA63A70;fields[renderer+0x13EE]=0xEA637D0;
 Check(SceneTarget(image,renderer,read,target)&&target==0xEA63A70,"real captured native main scene offscreen pointer selected without requiring presentable backbuffer");
 fields[engine+0x5D]=1;fields[engine+0x5E]=0x3F800000;
 Check(SceneTarget(image,renderer,read,target)&&target==0xEA637D0,"native effect amount selects alternate main color surface");
 fields[engine+0x5E]=0xBF800000;
 Check(SceneTarget(image,renderer,read,target)&&target==0xEA63A70,"minus-one native effect sentinel restores ordinary scene selection");
 fields.erase(renderer+0x13E6);const auto retained=target;
 Check(!SceneTarget(image,renderer,read,target)&&target==retained,"unreadable scene target cannot guess another offscreen surface");
 std::printf("Native head skin material-view ownership: %u checks passed.\n",checks);
}

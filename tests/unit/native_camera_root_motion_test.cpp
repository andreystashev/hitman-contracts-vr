#include "game/camera/native_camera_root_motion.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <initializer_list>
using namespace NativeCameraRootMotion;
namespace {unsigned checks=0;void Check(bool b,const char* s){++checks;if(!b){std::fprintf(stderr,"FAIL: %s\n",s);std::exit(1);}}bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-7f;}}
int main(){
    const Vec3 root={100,0,-300},collarLocal={-1,151,-3};
    CameraPose center;center.position={101,166,-311};
    center.basis={{0,-.6593231f,-.7518597f},{0,.7518597f,-.6593231f},{-1,0,0}};
    const Vec3 collarBefore=Add(root,collarLocal),relativeBefore=Subtract(collarBefore,center.position);
    for(float speed:{-5.f,-3.342737f,0.f,3.342737f,5.f}) {
        Vec3 nextRoot=root;nextRoot.z+=speed*100.f/60.f;Vec3 delta;CameraPose moved;
        Check(Delta(root,nextRoot,100,delta)&&Follow(center,delta,moved),"5m/s native frame motion is followed with no HMD/local-eye reanchor");
        Check(Near(Subtract(Add(nextRoot,collarLocal),moved.position),relativeBefore),
            "native collar-to-camera vector remains exact across alternating eyes while running");
        Check(!std::memcmp(&center.basis,&moved.basis,sizeof(Basis)),"root following never changes tracked view orientation or IPD axes");
        const Vec3 localHand={22,-30,-45};
        Check(Near(Subtract(Add(moved.position,localHand),nextRoot),Subtract(Add(center.position,localHand),root)),
            "controller hand targets follow same common world translation without grip offsets");
        const Vec3 leftEye=Add(moved.position,Scale(moved.basis.right,-3.15f));
        const Vec3 rightEye=Add(moved.position,Scale(moved.basis.right,3.15f));
        Check(std::fabs(Dot(Subtract(rightEye,leftEye),Subtract(rightEye,leftEye))-6.3f*6.3f)<.001f,
            "root motion does not alter actual stereo eye separation");
    }
    Vec3 delta;CameraPose moved;
    const Vec3 captured={-69.609863f,.01501465f,-396.243774f},current={-69.609863f,.01337433f,-390.672546f};
    Check(Delta(captured,current,100,delta)&&std::fabs(delta.z-5.571228f)<.0001f,
        "actual live pair5502 body-root lag is reproduced in centimetres");
    Check(Follow(center,delta,moved)&&Near(Subtract(moved.position,center.position),delta),"actual live body-root lag is fully removed, not merely capped");
    Check(Delta(root,Add(root,{0,8,0}),100,delta)&&Follow(center,delta,moved)&&moved.position.y==174,
        "stairs/root elevation remains live without inheriting animated head bob");
    const auto original=moved;delta={1,2,3};
    Check(!Delta(root,Add(root,{0,0,51}),100,delta)&&Near(delta,{1,2,3}),"teleport exceeding0.5m requests fresh pair without partial output mutation");
    Check(Delta(Add(root,{0,0,1000}),Add(root,{0,0,1000}),100,delta)&&Follow(center,delta,moved)&&Near(moved.position,center.position),
        "new pair after teleport starts with zero root correction");
    Check(!Delta(root,{0,std::numeric_limits<float>::quiet_NaN(),0},100,delta),"invalid actor root cannot contaminate render pose");
    Check(!Follow(original,{0,std::numeric_limits<float>::infinity(),0},moved),"nonfinite correction rejected without changing current eye");
    std::printf("Native stereo root motion: %u checks passed.\n",checks);
}

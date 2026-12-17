#include "game/character/native_arm_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace NativeCameraMath;
using NativeArmMath::Joints;
namespace {
unsigned checks=0;
void Check(bool okay,const char* message){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Near(float a,float b,float tolerance=.002f){return std::fabs(a-b)<tolerance;}
bool Same(Vec3 a,Vec3 b){return NativeArmMath::Length(Subtract(a,b))<.002f;}
void CheckLengths(const Joints& before,const Joints& after) {
    Check(Same(before.shoulder,after.shoulder),"shoulder stays attached to the body");
    Check(Near(NativeArmMath::Length(Subtract(before.elbow,before.shoulder)),NativeArmMath::Length(Subtract(after.elbow,after.shoulder))),"upper arm keeps anatomical length");
    Check(Near(NativeArmMath::Length(Subtract(before.wrist,before.elbow)),NativeArmMath::Length(Subtract(after.wrist,after.elbow))),"forearm keeps anatomical length");
}
}
int main() {
    // Independently read from the live Contracts animated skeleton, in cm.
    const Joints original[2]={{{18.84f,144.19f,1.98f},{21.74f,117.91f,2.46f},{24.97f,92.54f,-1.91f}},
        {{-19.86f,143.53f,2.01f},{-26.38f,117.97f,3.74f},{-25.22f,93.75f,-5.48f}}};
    for(const auto& rig:original) {
        for(int x=-4;x<=4;++x)for(int y=-4;y<=4;++y)for(int z=-4;z<=4;++z) {
            const Vec3 target=Add(rig.shoulder,{x*16.f,y*16.f,z*16.f});
            Joints solved;
            Check(NativeArmMath::Solve(rig,target,{rig.shoulder.x>0?1.f:-1.f,-.4f,-.2f},solved),"full workspace including shoulder singularity solves");
            CheckLengths(rig,solved);
            const float reach=NativeArmMath::Length(Subtract(target,rig.shoulder));
            if(reach>5.f&&reach<48.f)Check(Same(solved.wrist,target),"reachable controller target is reached exactly");
        }
        Joints solved;bool clamped=false;
        Check(NativeArmMath::Solve(rig,Add(rig.shoulder,{0,0,500}),{0,0,1},solved,&clamped)&&clamped,"far target and collinear pole are handled");
        CheckLengths(rig,solved);
        const auto previous=solved;
        Check(!NativeArmMath::Solve(rig,{0,std::numeric_limits<float>::quiet_NaN(),0},{0,0,1},solved),"invalid tracking is rejected");
        Check(Same(solved.elbow,previous.elbow)&&Same(solved.wrist,previous.wrist),"invalid target leaves the rig unchanged");
    }
    Joints zero{},output;
    Check(!NativeArmMath::Solve(zero,{1,2,3},{0,0,1},output),"missing bone lengths are rejected");
    const Joints straight{{0,0,0},{0,30,0},{0,60,0}};
    Check(NativeArmMath::Solve(straight,{0,0,0},{0,1,0},output),"equal lengths and fully folded target remain finite");
    CheckLengths(straight,output);
    std::printf("Native arm reach: %u checks passed.\n",checks);return 0;
}

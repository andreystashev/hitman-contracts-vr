#include "game/character/native_rig_math.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>

using namespace NativeCameraMath;
using namespace NativeRigMath;
namespace {
int failures=0,checks=0;
void Check(bool okay,const char* label) {
    ++checks;if(!okay){++failures;if(failures<20)std::printf("FAIL: %s\n",label);}
}
bool Near(Vec3 a,Vec3 b,float tolerance=.002f) {return NativeArmMath::Length(Subtract(a,b))<tolerance;}
Basis Along(Vec3 direction) {
    Vec3 right,up;NativeArmMath::Unit(direction,right);
    const Vec3 seed=std::fabs(right.y)<.8f?Vec3{0,1,0}:Vec3{0,0,1};
    NativeArmMath::Unit(Subtract(seed,Scale(right,Dot(seed,right))),up);
    return {Cross(right,up),up,right};
}
}
int main() {
    constexpr unsigned count=12,upper=3,lower=4,wrist=5;
    const std::uint32_t parents[count]={0,0,0,2,3,4,5,6,0,8,9,10};
    std::array<Bone,count> animated{};
    for(auto& b:animated)b.basis={{0,0,1},{0,1,0},{1,0,0}};
    // Read-only native Contracts standing-pose arm lengths/coordinates.
    animated[upper].position={18.8f,144.05f,1.69f};
    animated[lower].position=Add(animated[upper].position,{2.8944f,-26.2732f,.4736f});
    animated[wrist].position=Add(animated[lower].position,{3.2268f,-25.3678f,-4.3685f});
    animated[upper].basis=Along(Subtract(animated[lower].position,animated[upper].position));
    animated[lower].basis=Along(Subtract(animated[wrist].position,animated[lower].position));
    animated[wrist].basis=Along({.2f,-.8f,-.3f});
    animated[6].basis=animated[wrist].basis;animated[7].basis=animated[wrist].basis;
    animated[6].position=Add(animated[wrist].position,Transform(animated[wrist].basis,{4.f,1.f,0}));
    animated[7].position=Add(animated[6].position,Transform(animated[wrist].basis,{3.f,0,.5f}));
    for(unsigned i=8;i<count;++i)animated[i].position={-float(i),100.f+float(i),2.f};
    const float upperLength=NativeArmMath::Length(Subtract(animated[lower].position,animated[upper].position));
    const float lowerLength=NativeArmMath::Length(Subtract(animated[wrist].position,animated[lower].position));
    const Vec3 fingerLocal=Inverse(animated[wrist].basis,Subtract(animated[7].position,animated[wrist].position));
    const Quat rotation{.18257418f,.36514836f,-.18257418f,.89442719f};
    Basis absolute;
    absolute.forward=Rotate(rotation,{0,0,1});absolute.up=Rotate(rotation,{0,1,0});absolute.right=Rotate(rotation,{1,0,0});
    Check(ValidateBasis(absolute),"test wrist orientation is native orthonormal");
    for(int x=-3;x<=3;++x)for(int y=-3;y<=3;++y)for(int z=-3;z<=3;++z) {
        CameraPose target{absolute,Add(animated[upper].position,{float(x)*19.f,float(y)*19.f,float(z)*19.f})};
        std::array<Bone,count> posed;Result result;
        const bool okay=SolveArm(animated.data(),parents,count,upper,lower,wrist,target,{.75f,-.7f,.45f},posed.data(),result);
        Check(okay,"native subtree solve succeeds for workspace target");if(!okay)continue;
        Check(Near(posed[upper].position,animated[upper].position),"shoulder remains attached to clavicle");
        Check(std::fabs(NativeArmMath::Length(Subtract(posed[lower].position,posed[upper].position))-upperLength)<.002f,"native upper-arm length preserved");
        Check(std::fabs(NativeArmMath::Length(Subtract(posed[wrist].position,posed[lower].position))-lowerLength)<.002f,"native forearm length preserved");
        Check(Near(Scale(posed[upper].basis.right,upperLength),Subtract(posed[lower].position,posed[upper].position)),"upper-arm local X follows solved segment");
        Check(Near(Scale(posed[lower].basis.right,lowerLength),Subtract(posed[wrist].position,posed[lower].position)),"forearm local X follows solved segment");
        Check(Near(posed[wrist].basis.right,absolute.right)&&Near(posed[wrist].basis.up,absolute.up)&&Near(posed[wrist].basis.forward,absolute.forward),"absolute tracked wrist rotation preserved");
        Check(Near(Inverse(posed[wrist].basis,Subtract(posed[7].position,posed[wrist].position)),fingerLocal),"finger descendants retain animated wrist-relative pose");
        Check(!std::memcmp(posed.data()+8,animated.data()+8,4*sizeof(Bone)),"opposite arm is byte-for-byte unchanged");
        Check(!std::memcmp(posed.data(),animated.data(),upper*sizeof(Bone)),"head and clavicle are byte-for-byte unchanged");
        const float distance=NativeArmMath::Length(Subtract(target.position,animated[upper].position));
        Check(distance>upperLength+lowerLength?result.clamped:true,"unreachable controller position reports anatomical clamp");
        if(distance>1.f&&distance<upperLength+lowerLength-.01f)
            Check(Near(posed[wrist].position,target.position),"reachable target is reached exactly");
    }
    Check(Near(FollowReach({0,0,0},{40,0,0},50.f,25.f),{}),
        "a controller in reach keeps the neutral shoulder");
    Check(Near(FollowReach({0,0,0},{64,0,0},50.f,25.f),{16,0,0})&&
        Near(FollowReach({0,0,0},{120,0,0},50.f,25.f),{25,0,0}),
        "the first-person shoulder follows reach continuously up to a bounded offset");
    constexpr unsigned torso=1,clavicle=2;
    auto bound=animated;
    bound[torso].position={0.f,139.f,-2.f};
    bound[clavicle].position={7.f,143.f,0.f};
    auto live=bound;
    for(const float sway:{-.12f,.20f,-.25f,.07f,0.f}){
        const Quat rock{std::sin(sway*.5f),0,0,std::cos(sway*.5f)};
        live[torso]={{{0,0,1},{0,1,0},{1,0,0}},Add(bound[torso].position,{0,sway*7.f,sway*15.f})};
        live[torso].basis={Rotate(rock,live[torso].basis.forward),Rotate(rock,live[torso].basis.up),Rotate(rock,live[torso].basis.right)};
        live[clavicle].position=Add(bound[clavicle].position,{10,15,19});
        live[upper].position=Add(bound[upper].position,{14,-7,-21});
        SetArmRest(live.data(),bound.data(),parents,count,torso,clavicle,upper,lower,wrist);
        const auto ref=AttachRestBone(bound[torso],live[torso],bound[upper]);
        Check(Near(live[upper].position,ref.position)&&
              Near(Inverse(live[clavicle].basis,Subtract(live[upper].position,live[clavicle].position)),Inverse(bound[clavicle].basis,Subtract(bound[upper].position,bound[clavicle].position))),
              "native upper-arm swing cannot move its joint away from the rebased clavicle");
        Result close;
        const CameraPose nearby{absolute,Add(ref.position,{1.f,-2.f,2.f})};
        Check(SolveArm(live.data(),parents,count,upper,lower,wrist,nearby,{.75f,-.7f,.45f},live.data(),close,12.f)&&
              close.clamped&&Near(live[upper].position,ref.position)&&
              std::fabs(NativeArmMath::Length(Subtract(live[wrist].position,live[lower].position))-lowerLength)<.002f&&
              NativeArmMath::Length(Subtract(close.joints.wrist,close.joints.shoulder))>11.99f,
              "a close tracking target folds a connected sleeve without sliding its shoulder joint");
    }
    SetArmRest(live.data(),bound.data(),parents,count,torso,clavicle,upper,lower,wrist);
    const auto atSocket=live[clavicle].position;
    const auto shoulderBefore=live[upper].position;
    const Vec3 far=Add(shoulderBefore,{0,0,73.f});
    ReachWithClavicle(live.data(),parents,count,clavicle,upper,far,upperLength+lowerLength,.42f);
    Check(Near(live[clavicle].position,atSocket)&&
        std::fabs(NativeArmMath::Length(Subtract(live[upper].position,atSocket))-
                  NativeArmMath::Length(Subtract(shoulderBefore,atSocket)))<.002f&&
        NativeArmMath::Length(Subtract(far,live[upper].position))<72.f,
        "full VR reach rotates the clavicle while both ends of the shoulder joint stay attached");
    // Native root is a proper R/U/F coordinate transform despite stored F/U/R
    // rows having negative determinant. Include a translated, rotated root.
    CameraPose root{absolute,{48.f,22.f,9900.f}},local{animated[wrist].basis,animated[wrist].position};
    const CameraPose world=ToWorld(root,{local.basis,local.position});
    const CameraPose roundtrip=ToModel(root,world);
    Check(Near(roundtrip.position,local.position,.003f)&&Near(roundtrip.basis.right,local.basis.right)&&Near(roundtrip.basis.up,local.basis.up),"native model/world wrist roundtrip handles translated reflected storage basis");
    std::array<Bone,count> untouched=animated;Result result;
    CameraPose invalid{absolute,{1,2,3}};invalid.basis.right.x=std::numeric_limits<float>::quiet_NaN();
    Check(!SolveArm(animated.data(),parents,count,upper,lower,wrist,invalid,{0,1,0},untouched.data(),result)&&!std::memcmp(untouched.data(),animated.data(),sizeof(animated)),"invalid wrist rejects without mutating bones");
    auto cyclic=std::array<std::uint32_t,count>{};std::memcpy(cyclic.data(),parents,sizeof(parents));cyclic[7]=7;
    Check(!SolveArm(animated.data(),cyclic.data(),count,upper,lower,wrist,local,{0,1,0},untouched.data(),result)&&!std::memcmp(untouched.data(),animated.data(),sizeof(animated)),"cyclic hierarchy rejects without mutating bones");
    auto aliased=animated;
    Check(SolveArm(aliased.data(),parents,count,upper,lower,wrist,{absolute,{20,130,20}},{0,-1,0},aliased.data(),result),"in-place native bone array is supported");
    std::printf("Native rig pose math: %d checks, %s\n",checks,failures?"FAILED":"passed");
    return failures?1:0;
}

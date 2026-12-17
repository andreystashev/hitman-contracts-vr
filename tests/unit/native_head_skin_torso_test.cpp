#include "game/character/native_head_skin_torso.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeHeadSkinTorso;
namespace {
unsigned checks=0;
void Check(bool ok,const char* text){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
Vec3 Point(const Matrix& matrix,Vec3 point){return Add(Transform(matrix,point),{matrix.values[3],matrix.values[7],matrix.values[11]});}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-5f;}
}
int main(){
    std::array<Definition,72> definitions{};
    definitions[4].parent=3;std::memcpy(definitions[3].name,"SPINE_1",8);std::memcpy(definitions[4].name,"NECK",5);
    definitions[3].parent=2;std::memcpy(definitions[2].name,"SPINE",6);
    for(float direction:{-1.f,1.f}){
        std::array<Matrix,72> palette;
        for(auto& value:palette)value={{1,0,0,0,0,1,0,0,0,0,1,0}};
        const auto original=palette;
        const Vec3 spine={0,108,-3},neck={2,151,8};
        auto bentNeck=neck;
        Check(LeanSideways(palette.data(),72,definitions.data(),2,3,4,spine,bentNeck,35.f*direction,100),
            "wall-safe head travel feeds a bounded torso bend");
        const float side=(bentNeck.x-neck.x)*direction;
        const auto beforeNeck=Subtract(neck,spine),afterNeck=Subtract(bentNeck,spine);
        Check(side>6.f&&side<8.f&&Near(Point(palette[2],spine),spine)&&
            std::fabs(Dot(afterNeck,afterNeck)-Dot(beforeNeck,beforeNeck))<.01f,
            "the collar follows a limited side roll around the spine");
        Check(std::fabs(bentNeck.z-neck.z)<.001f&&std::fabs(Point(palette[3],{1,127,-16}).z+16.f)<.001f,
            "side roll leaves chest and collar depth intact");
        for(unsigned i=0;i<72;++i)if(i<2||i>4)
            Check(!std::memcmp(&palette[i],&original[i],sizeof(Matrix)),"torso lean preserves wrists, fingers and legs");
    }
    for(float pitch:{-.5f,-.17f,0.f,.17f,.5f})for(float yaw:{-.8f,0.f,.8f}) {
        std::array<Matrix,72> palette;
        const float cp=std::cos(pitch),sp=std::sin(pitch),cy=std::cos(yaw),sy=std::sin(yaw);
        const Matrix source={{cy,sy*sp,sy*cp,0,0,cp,-sp,0,-sy,cy*sp,cy*cp,0}};
        for(auto& matrix:palette)matrix=source;
        const auto before=palette;const Vec3 pivot={2,150,-4};float angle=-1;
        Check(Upright(palette.data(),72,definitions.data(),3,4,pivot,angle),"native spine pitch removed while retaining model-space yaw");
        Check(std::fabs(angle-std::fabs(pitch))<.001f,"correction measures only upper torso tilt");
        Check(Near(Transform(palette[3],{0,1,0}),{0,1,0}),"upper spine no longer follows independent native mouse pitch");
        for(unsigned i=0;i<72;++i)if(i!=3&&i!=4)
            Check(!std::memcmp(&palette[i],&before[i],sizeof(Matrix)),"hand/finger/clavicle/leg palettes stay byte-identical");
        const Vec3 atNeck={cy*pivot.x-sy*pivot.z,sy*sp*pivot.x+cp*pivot.y+cy*sp*pivot.z,
            sy*cp*pivot.x-sp*pivot.y+cy*cp*pivot.z};
        Check(Near(Point(palette[4],atNeck),pivot),"torso correction is anchored at original posed neck");
        const Vec3 a={1,155,-5},b={-3,157,6};
        const Vec3 oldA=Point(before[3],a),oldB=Point(before[4],b);
        const Vec3 newA=Point(palette[3],a),newB=Point(palette[4],b);
        const auto oldDelta=Subtract(oldA,oldB),newDelta=Subtract(newA,newB);
        Check(std::fabs(Dot(oldDelta,oldDelta)-Dot(newDelta,newDelta))<.01f,"shared rigid transform preserves collar distances across upper-spine/neck weights");
    }
    std::array<Matrix,72> real{};
    real[3]={{.99854f,.01839f,.05076f,-1.41937f,-.02688f,.98470f,.17219f,1.7045f,-.04682f,-.17330f,.98376f,21.03989f}};
    real[4]={{.99854f,.02665f,.04695f,-2.66238f,-.02688f,.99963f,.00434f,-.42139f,-.04682f,-.00559f,.99889f,-4.25068f}};
    float angle=0;const Vec3 neck={1.38973f,150.2592f,-4.35211f};
    Check(Upright(real.data(),72,definitions.data(),3,4,neck,angle)&&angle>.15f&&angle<.2f,"actual captured FPS chest loses ten degrees of tilt without moving arm transforms");
    const auto original=real;auto wrong=definitions;wrong[4].parent=2;
    Check(!Upright(real.data(),72,wrong.data(),3,4,neck,angle)&&!std::memcmp(real.data(),original.data(),sizeof(real)),"foreign hierarchy rejected atomically");
    wrong=definitions;wrong[3].name[0]='X';
    Check(!Upright(real.data(),72,wrong.data(),3,4,neck,angle),"lookup alone cannot select an unrelated outfit bone");
    real[3].values[0]=std::numeric_limits<float>::quiet_NaN();
    Check(!Upright(real.data(),72,definitions.data(),3,4,neck,angle),"invalid skin palette never normalized into visible geometry");
    std::array<Matrix,72> previous{};
    for(float pitch:{.609f,.61f,.611f,.8f,1.2f}) {
        std::array<Matrix,72> current{};
        for(auto& m:current)m={{1,0,0,0,0,std::cos(pitch),-std::sin(pitch),0,0,std::sin(pitch),std::cos(pitch),0}};
        const auto native=current;
        Check(Upright(current.data(),72,definitions.data(),3,4,neck,angle)&&angle<=.61001f,
            "large hit-reaction bends saturate correction instead of switching chest geometry off");
        if(pitch==.611f) {
            const Vec3 a=Point(previous[3],{0,140,-15}),b=Point(current[3],{0,140,-15});
            const auto d=Subtract(a,b);
            Check(Dot(d,d)<.02f,"crossing the old35-degree threshold cannot jump the collar by centimetres");
        }
        for(unsigned i=5;i<64;++i)Check(!std::memcmp(&current[i],&native[i],sizeof(Matrix)),
            "saturated torso correction still preserves original arm/finger matrices exactly");
        previous=current;
    }
    std::printf("Native torso GPU correction: %u checks passed.\n",checks);
}

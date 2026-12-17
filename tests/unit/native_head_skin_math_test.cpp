#include "game/character/native_head_skin_math.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeHeadSkinMath;
namespace {
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-6f;}
Vec3 Skin(const Matrix& matrix,Vec3 point) {
    const auto* m=matrix.values;return {m[0]*point.x+m[1]*point.y+m[2]*point.z+m[3],
        m[4]*point.x+m[5]*point.y+m[6]*point.z+m[7],m[8]*point.x+m[9]*point.y+m[10]*point.z+m[11]};
}
}
int main(){
    constexpr unsigned count=72,head=5;
    std::array<Definition,count> definitions{};
    for(unsigned i=1;i<count;++i)definitions[i].parent=i-1;
    std::memcpy(definitions[head].name,"HEAD",5);
    std::memcpy(definitions[4].name,"NECK",5);
    // Real order: head/face children5..25; arms reconnect to the neck4.
    for(unsigned i=6;i<=25;++i)definitions[i].parent=head;
    definitions[26].parent=4;definitions[45].parent=4;definitions[64].parent=1;
    bool mask[MaximumBones]{};
    Check(HeadMask(definitions.data(),count,head,mask),"named HEAD ID index builds a valid descendant mask");
    for(unsigned i=0;i<count;++i)Check(mask[i]==(i>=5&&i<=25),"only head/face subtree selected; neck, arms, legs untouched");
    std::array<Matrix,count> input,output;
    for(unsigned i=0;i<count;++i)input[i]={{1,0,0,float(i),0,1,0,2.f*i,0,0,1,-float(i)}};
    const auto original=input;
    // Actual cumulative retail neck/head points. The GPU palette and these
    // translations are both model-space, independent of HMD yaw and IPD.
    CameraPose posedHead,posedNeck;
    posedHead.position={-1.83672f,157.16673f,-2.61238f};
    posedNeck.position={-1.37955f,150.39566f,-2.07952f};
    Vec3 target;
    Check(NeckTarget(definitions.data(),count,head,4,posedHead,posedNeck,target)&&Near(target,posedNeck.position),
        "collapse point is the named posed HEAD parent NECK, resolved by lookup indices");
    unsigned hidden=0;
    Check(CopyWithoutHead(input.data(),count,mask,target,output.data(),hidden)&&hidden==21,"private palette copy hides head and all facial bones");
    Check(!std::memcmp(input.data(),original.data(),sizeof(input)),"original engine palette is byte-for-byte unchanged");
    for(unsigned i=0;i<count;++i) {
        if(!mask[i])Check(!std::memcmp(&input[i],&output[i],sizeof(Matrix)),"native body/hands/weapon skin matrices preserved byte-for-byte");
        else for(Vec3 bind: {Vec3{0,157,0},Vec3{3.4f,167,-10.6f},Vec3{-30,80,22}})
            Check(Near(Skin(output[i],bind),target),"head-only triangles degenerate at anatomical neck, not eye or feet");
    }
    // A real captured mixed collar vertex uses HEAD=.5 and NECK=.5. The
    // unmodified neck contribution stays near the collar; sending its head
    // contribution toward the eye was responsible for live near-plane slivers.
    const Vec3 neckContribution={-2.7f,158.1f,5.5f};
    const Vec3 collar=Add(Scale(neckContribution,.5f),Scale(Skin(output[head],{}),.5f));
    Check(collar.y<160.f&&std::sqrt(Dot(Subtract(collar,target),Subtract(collar,target)))<6.f,
        "mixed HEAD/NECK collar vertex stays within anatomical neck region");
    const Vec3 sideEye={-1.f,168.f,-11.f};
    const Vec3 oldEyeCollar=Add(Scale(neckContribution,.5f),Scale(sideEye,.5f));
    Check(collar.y<oldEyeCollar.y-8.f,"neck target removes the former upward pull toward headset eye");
    const Vec3 beforeTarget=target;
    auto wrongNeck=definitions;wrongNeck[4].name[0]='X';
    Check(!NeckTarget(wrongNeck.data(),count,head,4,posedHead,posedNeck,target)&&Near(target,beforeTarget),
        "non-neck parent is rejected without output mutation");
    wrongNeck=definitions;wrongNeck[head].parent=3;
    Check(!NeckTarget(wrongNeck.data(),count,head,4,posedHead,posedNeck,target),"lookup NECK must be actual HEAD parent");
    auto corruptNeck=posedNeck;corruptNeck.position.y-=100;
    Check(!NeckTarget(definitions.data(),count,head,4,posedHead,corruptNeck,target),"implausible head-to-neck length cannot produce a skin spike");
    auto invalid=definitions;invalid[20].parent=20;const auto saved=output;
    bool oldMask[MaximumBones];std::memcpy(oldMask,mask,sizeof(mask));
    Check(!HeadMask(invalid.data(),count,head,mask)&&!std::memcmp(oldMask,mask,sizeof(mask)),"cyclic head hierarchy rejected without partial mask");
    invalid=definitions;invalid[head].name[0]='N';
    Check(!HeadMask(invalid.data(),count,head,mask),"a different bone at ID17 is never treated as HEAD");
    auto badInput=input;badInput[25].values[11]=std::numeric_limits<float>::quiet_NaN();
    Check(!CopyWithoutHead(badInput.data(),count,mask,target,output.data(),hidden)&&!std::memcmp(saved.data(),output.data(),sizeof(output)),"nonfinite native palette rejects without partially modifying scratch");
    auto inplace=input;
    Check(CopyWithoutHead(inplace.data(),count,mask,target,inplace.data(),hidden)&&!std::memcmp(inplace.data(),saved.data(),sizeof(inplace)),"in-place private scratch processing is supported");
    bool nearMask[MaximumBones]{};
    Check(NearHeadMask(definitions.data(),count,head,4,nearMask),"near-eye skin mask requires named HEAD with its exact named NECK parent");
    for(unsigned i=0;i<count;++i)Check(nearMask[i]==(i>=4&&i<=25),
        "only direct NECK and HEAD subtree selected; other NECK-child arms and their fingers stay unmodified");
    auto native=input;
    native[4]={{.99278772f,-.05853015f,.10462676f,7.36519718f,.05881051f,.99826920f,.00040555f,-.07701111f,
        -.10446940f,.00575053f,.99451149f,-3.68486118f}};
    std::array<Matrix,count> oldCut,newCut;
    bool headOnly[MaximumBones]{};Check(HeadMask(definitions.data(),count,head,headOnly),"captured face regression builds original HEAD-only mask");
    Check(CopyWithoutHead(native.data(),count,headOnly,posedNeck.position,oldCut.data(),hidden)&&
        CopyWithoutHead(native.data(),count,nearMask,posedNeck.position,newCut.data(),hidden)&&hidden==22,
        "actual skin face transition can be compared with old and corrected private palettes");
    // Original standard47 face part4 strip triangle61/62/63. These exact
    // vertices survived HEAD-only removal through their50% NECK weights.
    const Vec3 bind[3]={{2.2392323f,155.1295929f,-11.9061718f},{-.00023614f,155.1877136f,-7.6770220f},{3.1171031f,156.0408325f,-6.1769080f}};
    const unsigned bones[3][3]={{6,0,0},{4,5,6},{4,5,6}};
    const float weights[3][3]={{1,0,0},{.5f,.34963468f,.15036532f},{.5f,.4f,.1f}};
    const auto skin=[&](const auto& palette,unsigned vertex){Vec3 point{};for(unsigned j=0;j<3;++j)point=Add(point,Scale(Skin(palette[bones[vertex][j]],bind[vertex]),weights[vertex][j]));return point;};
    Vec3 beforeFace[3],afterFace[3];
    for(unsigned i=0;i<3;++i){beforeFace[i]=skin(oldCut,i);afterFace[i]=skin(newCut,i);Check(Near(afterFace[i],posedNeck.position),"captured blended face vertex collapses exactly with both named skin bones");}
    const auto oldArea=Cross(Subtract(beforeFace[1],beforeFace[0]),Subtract(beforeFace[2],beforeFace[0]));
    const auto newArea=Cross(Subtract(afterFace[1],afterFace[0]),Subtract(afterFace[2],afterFace[0]));
    Check(Dot(oldArea,oldArea)>.1f&&Dot(newArea,newArea)<1e-8f,
        "real surviving face skin triangle has positive area before fix and zero rasterizable area afterward");
    const Vec3 eye={0,166,-11},downForward={0,-.659323f,-.75186f};
    const float depth0=Dot(Subtract(beforeFace[0],eye),downForward),depth1=Dot(Subtract(beforeFace[1],eye),downForward),depth2=Dot(Subtract(beforeFace[2],eye),downForward);
    Check(depth0<5&&depth1>5&&depth2<5,"real offending skin triangle crosses5cm near plane at actual41degree down gaze");
    for(float runY:{-6.f,0.f,3.f,6.f}){auto running=native;running[4].values[7]+=runY;auto at=posedNeck.position;at.y+=runY;
        Check(CopyWithoutHead(running.data(),count,nearMask,at,newCut.data(),hidden),"running pose remains a valid private skin cut");
        const auto a=skin(newCut,0),b=skin(newCut,1),c=skin(newCut,2),cross=Cross(Subtract(b,a),Subtract(c,a));
        Check(Dot(cross,cross)<1e-8f,"animated neck crossing eye plane cannot resurrect a left/right skin wedge");
        for(unsigned bone:{3u,26u,45u,64u})Check(!std::memcmp(&newCut[bone],&running[bone],sizeof(Matrix)),"SPINE/tie, shoulder/arms and legs remain exact native skin matrices");
    }
    auto badNear=definitions;badNear[4].name[0]='X';bool preserved[MaximumBones];std::memcpy(preserved,nearMask,sizeof(preserved));
    Check(!NearHeadMask(badNear.data(),count,head,4,nearMask)&&!std::memcmp(preserved,nearMask,sizeof(preserved)),"unknown neck anatomy cannot partially broaden hidden skin mask");
    std::printf("Native head skin palette: %u checks passed.\n",checks);
}

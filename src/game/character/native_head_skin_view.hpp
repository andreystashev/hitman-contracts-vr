#pragma once
#include "game/core/native_profile.hpp"
#include "game/camera/native_camera_math.hpp"
#include <cstdint>
namespace NativeHeadSkinView {
using namespace NativeCameraMath;
struct Draw {std::uintptr_t view=0,renderer=0;};
// Native5E5250 selects its world color surface through5E5220 before drawing
// the scene. Contracts commonly renders there before postprocessing/present;
// it is not necessarily the swap-chain backbuffer. No other texture qualifies.
template<class Reader>bool SceneTargetFromEngine(std::uintptr_t engine,std::uintptr_t renderer,Reader read,std::uintptr_t& output) {
    std::uintptr_t target=0;std::uint8_t effect=0;std::uint32_t amount=0;
    if(!renderer||!engine||!read(engine+0x5D,effect))return false;
    if(effect&&!read(engine+0x5E,amount))return false;
    if(!read(renderer+NativeProfile::RendererField((effect&&amount!=0xBF800000u)?0x13EE:0x13E6),target)||!target)return false;
    output=target;return true;
}
template<class Reader>bool SceneTarget(std::uintptr_t image,std::uintptr_t renderer,Reader read,std::uintptr_t& output) {
    std::uintptr_t engine=0;
    return renderer&&read(NativeProfile::Address(image,0x393DDC),engine)&&SceneTargetFromEngine(engine,renderer,read,output);
}
// Exact three retail skinned GPU call frames, not a presumed current camera.
// saved is PaletteHook's PUSHAD/EFLAGS/cache/native-return snapshot. The
// caller has already matched one of the profile's verified return sites.
template<class Reader>bool Extract(const std::uint32_t* saved,std::uintptr_t callerRva,Reader read,Draw& output) {
    if(!saved)return false;Draw next;
    if(callerRva==0x1D593C){next.renderer=saved[1];if(!read(std::uintptr_t(saved[2])+0xC,next.view))return false;}
    else if(callerRva==0x1D62B4){next.renderer=saved[4];if(!read(reinterpret_cast<std::uintptr_t>(saved)+44+0x1E4,next.view))return false;}
    else if(callerRva==0x1D6D62){next.renderer=saved[1];if(!read(std::uintptr_t(saved[4])+0xC,next.view))return false;}
    else return false;
    if(!next.view||!next.renderer)return false;output=next;return true;
}
inline Vec3 Transform(const Basis& b,Vec3 v){return Add(Add(Scale(b.right,v.x),Scale(b.up,v.y)),Scale(b.forward,v.z));}
inline Basis Inverse(const Basis& b){const float* p=reinterpret_cast<const float*>(&b);Basis out;float* q=reinterpret_cast<float*>(&out);for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)q[i*3+j]=p[(2-j)*3+2-i];return out;}
inline bool Matches(const CameraPose& materialView,const CameraPose& eye,float units=100.f) {
    if(!ValidatePose(materialView,.05f)||!ValidatePose(eye,.05f)||!std::isfinite(units)||units<=0)return false;
    const auto basis=Inverse(materialView.basis);const auto position=Scale(Transform(basis,materialView.position),-1.f);
    const Vec3 delta=Subtract(position,eye.position),f=Subtract(basis.forward,eye.basis.forward),u=Subtract(basis.up,eye.basis.up),r=Subtract(basis.right,eye.basis.right);
    return Dot(delta,delta)<=.01f*.01f*units*units&&Dot(f,f)<.0001f&&Dot(u,u)<.0001f&&Dot(r,r)<.0001f;
}
}

#pragma once
#include "game/camera/native_camera_math.hpp"
#include <cstring>
namespace NativeBillboardsMath {
using namespace NativeCameraMath;
inline Vec3 Transform(const Basis& b,Vec3 v) {return Add(Add(Scale(b.right,v.x),Scale(b.up,v.y)),Scale(b.forward,v.z));}
inline Basis Inverse(const Basis& b) {
 const float* p=reinterpret_cast<const float*>(&b);Basis result;float* q=reinterpret_cast<float*>(&result);
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)q[i*3+j]=p[(2-j)*3+2-i];return result;
}
inline bool MainView(const CameraPose& view,const CameraPose& eye,float units) {
 if(!ValidatePose(view,.05f)||!ValidatePose(eye,.05f)||!std::isfinite(units)||units<=0)return false;
 const Basis camera=Inverse(view.basis);
 const Vec3 p=Scale(Transform(camera,view.position),-1.f),delta=Subtract(p,eye.position);
 const Vec3 a=Subtract(camera.forward,eye.basis.forward),b=Subtract(camera.up,eye.basis.up),c=Subtract(camera.right,eye.basis.right);
 return Dot(delta,delta)<=.01f*.01f*units*units&&Dot(a,a)<.0001f&&Dot(b,b)<.0001f&&Dot(c,c)<.0001f;
}
inline bool SkyName(const char* name,unsigned maximum) {
 unsigned n=0;while(n<maximum&&name[n])++n;if(n==maximum||!n)return false;
 const auto prefix=[&](const char* text,unsigned size){if(n<size)return false;for(unsigned i=0;i<size;++i){char c=name[i];if(c>='A'&&c<='Z')c=char(c+'a'-'A');if(c!=text[i])return false;}return n==size||name[size]=='_'||name[size]==' '||(name[size]>='0'&&name[size]<='9');};
 return prefix("moon",4)||prefix("cloud",5)||prefix("clouds",6);
}
// A native billboard resets its composed view-space rotation to identity.
// Instead face the shared eye LOCATION, then compose that world basis with
// the actual eye view. The engine keeps its original transformed position.
inline bool Facing(Vec3 object,Vec3 center,const Basis& view,Basis& output) {
 if(!Finite(object)||!Finite(center)||!ValidateBasis(view,.05f))return false;
 Vec3 f=Subtract(object,center);float length=std::sqrt(Dot(f,f));if(!std::isfinite(length)||length<.1f)return false;f=Scale(f,1.f/length);
 Vec3 r=Cross({0,1,0},f);length=std::sqrt(Dot(r,r));if(!std::isfinite(length)||length<.01f)return false;r=Scale(r,1.f/length);
 const Vec3 u=Cross(f,r);Basis next{Transform(view,f),Transform(view,u),Transform(view,r)};
 if(!ValidateBasis(next,.05f))return false;output=next;return true;
}
}

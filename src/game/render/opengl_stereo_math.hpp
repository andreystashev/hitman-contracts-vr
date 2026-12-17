#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace OpenGLStereoMath {
enum class Pass {World,Screen};
// A perspective matrix alone does not make a draw world geometry. Native
// screen sprites can retain that matrix while disabling depth testing.
inline Pass Classify(const float* projection,bool depthTest){
    if(!projection||!depthTest)return Pass::Screen;
    return std::fabs(projection[11]+1.f)<.001f&&std::fabs(projection[15])<.001f?Pass::World:Pass::Screen;
}
struct Gamma {
    std::uint8_t lut[3][256]{};
    Gamma(){for(unsigned c=0;c<3;++c)for(unsigned i=0;i<256;++i)lut[c][i]=static_cast<std::uint8_t>(i);}
    void Set(const std::uint16_t* ramp){
        for(unsigned c=0;c<3;++c)for(unsigned i=0;i<256;++i)
            lut[c][i]=static_cast<std::uint8_t>((static_cast<unsigned>(ramp[c*256+i])+128)/257);
    }
    void Apply(std::uint8_t* bgra,std::size_t pixels)const{
        for(std::size_t i=0;i<pixels;++i){auto* p=bgra+i*4;p[0]=lut[2][p[0]];p[1]=lut[1][p[1]];p[2]=lut[0][p[2]];}
    }
};
// Column-major OpenGL, right-handed eye space, NDC depth -1..1.
inline bool Perspective(const float* p) {
    if(!p)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(p[i]))return false;
    return std::fabs(p[11]+1.f)<.001f&&std::fabs(p[15])<.001f;
}
inline bool Projection(float* output,const float* fov,float nearPlane,float farPlane) {
    const bool infiniteFar=std::isinf(farPlane)&&farPlane>0;
    if(!output||!fov||!std::isfinite(nearPlane)||(!std::isfinite(farPlane)&&!infiniteFar)||nearPlane<=0||farPlane<=nearPlane)return false;
    for(unsigned i=0;i<4;++i)if(!std::isfinite(fov[i])||fov[i]<.05f||fov[i]>5.f)return false;
    float p[16]{};
    p[0]=2/(fov[0]+fov[1]);p[5]=2/(fov[2]+fov[3]);
    p[8]=(fov[1]-fov[0])/(fov[0]+fov[1]);
    p[9]=(fov[2]-fov[3])/(fov[2]+fov[3]);
    p[10]=infiniteFar?-1.f:-(farPlane+nearPlane)/(farPlane-nearPlane);p[11]=-1;
    p[14]=infiniteFar?-2*nearPlane:-2*farPlane*nearPlane/(farPlane-nearPlane);
    for(float v:p)if(!std::isfinite(v))return false;
    std::memcpy(output,p,sizeof(p));return true;
}
inline bool FlipBGRA(std::uint8_t* destination,const std::uint8_t* source,unsigned width,unsigned height) {
    if(!destination||!source||!width||!height||width>8192||height>8192||destination==source)return false;
    const auto stride=std::size_t(width)*4;
    for(unsigned y=0;y<height;++y)std::memcpy(destination+stride*y,source+stride*(height-y-1),stride);
    return true;
}
}

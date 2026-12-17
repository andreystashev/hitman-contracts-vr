#include "game/render/opengl_stereo_math.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
int main() {
    float p[16];const float fov[]={1.f,1.5f,1.2f,.8f};
    assert(OpenGLStereoMath::Projection(p,fov,5,10000));
    assert(OpenGLStereoMath::Perspective(p));
    assert(OpenGLStereoMath::Classify(p,true)==OpenGLStereoMath::Pass::World);
    assert(OpenGLStereoMath::Classify(p,false)==OpenGLStereoMath::Pass::Screen);
    auto ndc=[&](float x,float y,float z,unsigned axis){return (p[axis]*x+p[4+axis]*y+p[8+axis]*z+p[12+axis])/-z;};
    assert(std::fabs(ndc(-5,0,-5,0)+1)<1e-6f);
    assert(std::fabs(ndc(7.5f,0,-5,0)-1)<1e-6f);
    assert(std::fabs(ndc(0,6,-5,1)-1)<1e-6f);
    assert(std::fabs(ndc(0,-4,-5,1)+1)<1e-6f);
    assert(std::fabs(ndc(0,0,-5,2)+1)<1e-6f);
    assert(std::fabs(ndc(0,0,-10000,2)-1)<1e-6f);
    assert(!OpenGLStereoMath::Projection(p,fov,0,10));
    assert(!OpenGLStereoMath::Projection(p,fov,10,10));
    assert(OpenGLStereoMath::Projection(p,fov,5,std::numeric_limits<float>::infinity()));
    assert(p[10]==-1&&p[14]==-10&&OpenGLStereoMath::Perspective(p));
    float invalid[]={1,1,std::numeric_limits<float>::quiet_NaN(),1};
    assert(!OpenGLStereoMath::Projection(p,invalid,1,10));
    unsigned char bottomUp[]={1,2,3,4,5,6,7,8},topDown[8]{};
    assert(OpenGLStereoMath::FlipBGRA(topDown,bottomUp,1,2));
    assert(topDown[0]==5&&topDown[4]==1);
    assert(!OpenGLStereoMath::FlipBGRA(topDown,bottomUp,0,2));
    assert(!OpenGLStereoMath::FlipBGRA(topDown,topDown,1,2));
    std::uint16_t ramp[3][256];
    for(unsigned c=0;c<3;++c)for(unsigned i=0;i<256;++i)ramp[c][i]=static_cast<std::uint16_t>(i*257);
    OpenGLStereoMath::Gamma gamma;unsigned char sample[]={20,40,60,128};gamma.Set(&ramp[0][0]);gamma.Apply(sample,1);
    assert(sample[0]==20&&sample[1]==40&&sample[2]==60&&sample[3]==128);
    ramp[0][60]=65535;ramp[1][40]=0;ramp[2][20]=32768;gamma.Set(&ramp[0][0]);gamma.Apply(sample,1);
    assert(sample[0]==128&&sample[1]==0&&sample[2]==255&&sample[3]==128);
    std::puts("OpenGL stereo projection and image orientation: passed");
}

#pragma once
#include "game/camera/native_camera_math.hpp"
#include <array>
#include <cstdint>
#include <initializer_list>

// A fixed-distance direction indicator, not an engine collision query. The
// native muzzle ray determines its WORLD centre; each actual eye supplies the
// billboard axes/projection. Never place both weapons at the screen centre.
namespace NativeCrosshairGeometry {
using namespace NativeCameraMath;
constexpr unsigned VertexCount=48; // four outlined arms, 2 triangles per layer
struct Vertex {Vec3 position{};std::uint32_t color=0;};
struct Shape {Vec3 center{};std::array<Vertex,VertexCount> vertices{};};
inline bool Build(Vec3 muzzle,Vec3 direction,const CameraPose& eye,float units,float distanceMetres,Shape& output) {
    if(!Finite(muzzle)||!Finite(direction)||!ValidatePose(eye)||!std::isfinite(units)||units<=0||units>100000||
       !std::isfinite(distanceMetres)||distanceMetres<.25f||distanceMetres>20.f)return false;
    const float length2=Dot(direction,direction);
    if(!std::isfinite(length2)||length2<.8f||length2>1.2f)return false;
    Shape next;next.center=Add(muzzle,Scale(direction,distanceMetres*units/std::sqrt(length2)));
    const Vec3 relative=Subtract(next.center,eye.position);
    const float depth=Dot(relative,eye.basis.forward);
    if(!Finite(next.center)||!std::isfinite(depth)||depth<.10f*units)return false;
    // Constant angular size: a compact cross with a clear central gap. The
    // dark outline remains visible against both bright walls and dark levels.
    // Keep the bright stroke wider than one pixel even at a 640px-wide,
    // 90-degree fixture view; subpixel strokes can vanish in one stereo eye.
    const float outer=.010f*depth,gap=.0030f*depth,width=.0023f*depth,border=.0012f*depth;
    unsigned at=0;
    const auto quad=[&](float x0,float y0,float x1,float y1,std::uint32_t color) {
        const auto world=[&](float x,float y){return Add(next.center,Add(Scale(eye.basis.right,x),Scale(eye.basis.up,y)));};
        const Vec3 a=world(x0,y0),b=world(x1,y0),c=world(x0,y1),d=world(x1,y1);
        for(Vec3 position:{a,b,c,c,b,d})next.vertices[at++]={position,color};
    };
    for(unsigned layer=0;layer<2;++layer) {
        const float extra=layer?0.f:border;
        const float w=width+extra,o=outer+extra,g=gap-extra;
        const std::uint32_t color=layer?0xffeeeeee:0xff101010;
        quad(-o,-w,-g,w,color);quad(g,-w,o,w,color);
        quad(-w,-o,w,-g,color);quad(-w,g,w,o,color);
    }
    output=next;return true;
}
}

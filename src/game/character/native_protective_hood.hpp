#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include "game/camera/native_camera_math.hpp"

namespace NativeProtectiveHood {
template<class Read>bool FireHelmetPart(std::uintptr_t geometry,std::uintptr_t playerRoot,Read read,bool attached=false){
    if(!geometry||!playerRoot||geometry==playerRoot)return false;
    std::uintptr_t entity=0,name=0,root=0;
    std::array<char,15> label{};
    if(!read(geometry+0x54,entity)||!entity||!read(entity+4,name)||!name||!read(name,label)||
       !std::memchr(label.data(),0,label.size())||
       (std::strcmp(label.data(),"FiremanHelmet")&&std::strcmp(label.data(),"fire_helmet")))return false;
    if(attached)return true;
    root=geometry;
    for(unsigned i=0;i<12;++i){
        std::uintptr_t parent=0;
        if(!read(root+0x50,parent)||!parent||parent==root)return false;
        if(parent==playerRoot)return true;
        root=parent;
    }
    return false;
}
// BombWorker_01_HMas has no eye bones. Its transparent visor is a separate
// packet, but the opaque hood and breathing assembly share the torso packet
// and are weighted to NECK and SPINE_1. The index signatures describe the
// retail asset; an unfamiliar mesh must keep its original draws.
constexpr unsigned VisorVertices=10,VisorPrimitives=8;
constexpr unsigned BodyVertices=1280,BodyPrimitives=2026;
constexpr unsigned BodyIndexWords=2220,BodyFirstStrip=BodyPrimitives+2;
constexpr unsigned BodyVisibleTriangles=991;
// Boundary edges of the original fabric, ordered along the surviving faces.
// 179 and 203 are the same skinned point on opposite sides of the UV seam.
constexpr std::array<std::uint16_t,16> CollarRim={131,202,201,200,206,205,203,178,177,176,175,174,139,137,135,133};
constexpr std::array<std::uint16_t,6> HoseSocketRim={524,525,526,527,528,529};
constexpr unsigned SealedVertices=BodyVertices+CollarRim.size()+HoseSocketRim.size()+2;
constexpr unsigned SealedTriangles=BodyVisibleTriangles+CollarRim.size()+HoseSocketRim.size();
struct Vertex {
    NativeCameraMath::Vec3 position;
    float weights[3];
    std::uint8_t boneRegisters[4];
    NativeCameraMath::Vec3 normal;
    std::uint32_t diffuse;
    float u,v;
};
static_assert(sizeof(Vertex)==52,"native skinned position, weights, indices, normal and UV");
using BodyWords=std::array<std::uint16_t,BodyIndexWords>;
using VisorWords=std::array<std::uint16_t,VisorPrimitives+4>;
using BodyVerticesWithSeals=std::array<Vertex,SealedVertices>;
using BodyIndices=std::array<std::uint16_t,SealedTriangles*3>;

template<std::size_t N> std::uint32_t Signature(const std::array<std::uint16_t,N>& words){
    std::uint32_t hash=2166136261u;
    for(const auto word:words)hash=(hash^word)*16777619u;
    return hash;
}
inline bool VisorMatches(const VisorWords& words){
    return Signature(words)==0x7c9ca89du;
}
inline bool NearFace(std::uint16_t vertex){
    // The original strip uses separate vertices at the seams with the suit.
    // These ranges select the front hoses, respirator, and opaque hood.
    return (vertex>=209&&vertex<225)||(vertex>=276&&vertex<408)||
        (vertex>=426&&vertex<479)||(vertex>=554&&vertex<764);
}
template<std::size_t N>
void SealRim(const std::array<std::uint16_t,N>& rim,NativeCameraMath::Vec3 normal,float recess,float uvScale,
             BodyVerticesWithSeals& vertices,BodyIndices& output,unsigned& vertex,unsigned& index){
    using namespace NativeCameraMath;
    Vec3 center{};
    for(const auto source:rim)center=Add(center,vertices[source].position);
    center=Scale(center,1.f/N);
    const unsigned start=vertex,hub=start+N;
    for(unsigned i=0;i<N;++i){
        // Preserve the seam's exact bind positions and original bone weights.
        auto edge=vertices[rim[i]];
        edge.normal=normal;
        // Sample an uninterrupted patch of fabric on the native torso atlas.
        edge.u=.708f+(edge.position.x-center.x)*uvScale;
        edge.v=.600f+(edge.position.z-center.z)*uvScale;
        vertices[vertex++]=edge;
        output[index++]=static_cast<std::uint16_t>(start+(i+1)%N);
        output[index++]=static_cast<std::uint16_t>(start+i);
        output[index++]=static_cast<std::uint16_t>(hub);
    }
    auto inside=vertices[start];
    inside.position=Subtract(center,Scale(normal,recess));
    inside.u=.708f;inside.v=.600f;
    vertices[vertex++]=inside;
}
inline bool BuildSealedBody(const BodyWords& words,BodyVerticesWithSeals& vertices,BodyIndices& output){
    if(words[0]!=2||words[1]!=BodyFirstStrip||Signature(words)!=0xbf88ad03u)return false;
    unsigned written=0;
    for(unsigned i=0;i<BodyPrimitives;++i){
        const auto a=words[i+2],b=words[i+3],c=words[i+4];
        if(a>=BodyVertices||b>=BodyVertices||c>=BodyVertices)return false;
        if(a==b||a==c||b==c)continue;
        const bool hide=NearFace(a);
        if(hide!=NearFace(b)||hide!=NearFace(c))return false;
        if(hide)continue;
        if(written+3>output.size())return false;
        output[written++]=i%2?b:a;
        output[written++]=i%2?a:b;
        output[written++]=c;
    }
    if(written!=BodyVisibleTriangles*3)return false;
    unsigned nextVertex=BodyVertices;
    SealRim(CollarRim,{0.f,1.f,0.f},2.f,.0009f,vertices,output,nextVertex,written);
    SealRim(HoseSocketRim,{-.88f,.45f,.16f},.15f,.006f,vertices,output,nextVertex,written);
    return true;
}
}

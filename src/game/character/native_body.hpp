#pragma once
#include "game/core/native_profile.hpp"
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <array>
#include <cstring>
#include "game/camera/native_camera_math.hpp"

// Read-only Contracts retail 1.74 player geometry. Unlike Blood Money's SDK,
// ZGEOM+4 is a name; its BaseGeom is at +8. BaseGeom rows use reversed X/Z
// multiplication, verified against native 618730/618840.
namespace NativeBody {
using namespace NativeCameraMath;
struct EyeAnchor {
    CameraPose root{};
    Vec3 headLocal{},headWorld{};
    Vec3 eyeLocal{},eyeWorld{},eyeAcross{};
    unsigned headIndex=0;
    bool animated=false,eyes=false;
};
enum class EyeMotion { Standing, Balcony, Finisher };

inline Vec3 FaceForward(const EyeAnchor& anchor){
    auto forward=Subtract(anchor.eyeWorld,anchor.headWorld);
    forward.y=0.f;
    float length=std::hypot(forward.x,forward.z);
    if(anchor.eyes&&length>.01f)return Scale(forward,1.f/length);
    forward={-anchor.root.basis.forward.x,0,-anchor.root.basis.forward.z};
    length=std::hypot(forward.x,forward.z);
    return length>.01f?Scale(forward,1.f/length):Vec3{0,0,-1};
}

template<class Read>bool ProtectiveHood(std::uintptr_t player,Read read){
    // C02-1 uses this exact outfit name when checking radiation exposure.
    constexpr char suit[]="BombWorker_01_HMas";
    std::array<char,sizeof(suit)> dress{};
    std::uintptr_t name=0;
    return player&&read(player+0x58,name)&&name&&read(name,dress)&&!std::memcmp(dress.data(),suit,sizeof(suit));
}
template<class Read>bool RescueHelmet(std::uintptr_t player,Read read){
    constexpr char suit[]="Paramedic_01_HMas";
    std::array<char,sizeof(suit)> dress{};
    std::uintptr_t name=0;
    if(!player)return false;
    const auto matches=[&](std::uintptr_t at){
        return at&&read(at,dress)&&!std::memcmp(dress.data(),suit,sizeof(suit));
    };
    if(read(player+0x58,name)&&matches(name))return true;
    std::uintptr_t outfit=0;
    return read(player+0x1351,outfit)&&outfit&&read(outfit+4,name)&&matches(name);
}
template<class Read>bool DefaultSuit(std::uintptr_t player,Read read){
    constexpr char suit[]="Hitman2";
    std::array<char,sizeof(suit)> label{};
    std::uintptr_t outfit=0,name=0;
    return player&&read(player+0x1351,outfit)&&outfit&&read(outfit+4,name)&&name&&
        read(name,label)&&!std::memcmp(label.data(),suit,sizeof(suit));
}
inline Vec3 ProtectiveHoodEyeOffset(const EyeAnchor& anchor,float units,bool meshCutout){
    if(!meshCutout)return Add(Scale(FaceForward(anchor),.14f*units),{0,.018f*units,0});
    if(anchor.eyes)return {};
    // The retail suit has a low HEAD pivot and no LEFT_EYE/RIGHT_EYE pair.
    // Centre the view at the height of the visor, behind its outer plane.
    return Add(Scale(FaceForward(anchor),.09f*units),{0,.105f*units,0});
}
template<class Read>Vec3 ProtectiveHoodClearance(std::uintptr_t player,const EyeAnchor& anchor,float units,Read read,
                                               bool meshCutout=true){
    if(ProtectiveHood(player,read))return ProtectiveHoodEyeOffset(anchor,units,meshCutout);
    if(RescueHelmet(player,read)&&!anchor.eyes)return Add(Scale(FaceForward(anchor),.065f*units),{0,.068f*units,0});
    return {};
}
inline Vec3 ProtectiveHoodNeckArc(const Basis& head,Vec3 suitForward,float units,Vec3 trackingMotion,Vec3 ordinaryArc){
    // The suit is much deeper than the ordinary jacket. Looking down brings
    // the camera in front of the chest along the suit's axis, even with
    // the head turned. This offset belongs to the eyes, not the hand rig.
    const float pitch=std::clamp((-head.forward.y-.42f)/.52f,0.f,1.f);
    const float advance=.21f*units*pitch*pitch*(3.f-2.f*pitch);
    const auto offset=Scale(suitForward,std::max(0.f,advance-std::max(0.f,Dot(suitForward,trackingMotion))));
    return {offset.x,ordinaryArc.y,offset.z};
}
inline Vec3 Transform(const Basis& matrix,Vec3 vector) {
    return Add(Add(Scale(matrix.right,vector.x),Scale(matrix.up,vector.y)),
               Scale(matrix.forward,vector.z));
}
template<class Reader> bool WorldRoot(std::uintptr_t player,Reader read,CameraPose& output) {
    std::uintptr_t geometry=0,visited[32]{};
    if(!player||!read(player+8,geometry)||!geometry)return false;
    CameraPose next;next.basis={{0,0,1},{0,1,0},{1,0,0}};
    unsigned depth=0;
    while(geometry) {
        if(depth==32)return false;
        for(unsigned i=0;i<depth;++i)if(visited[i]==geometry)return false;
        visited[depth++]=geometry;
        Basis local;Vec3 translation;std::uintptr_t parent=0;
        if(!read(geometry,local)||!read(geometry+0x24,translation)||
           !read(geometry+0x50,parent)||!ValidateBasis(local,.05f)||!Finite(translation))return false;
        next.basis.forward=Transform(local,next.basis.forward);
        next.basis.up=Transform(local,next.basis.up);
        next.basis.right=Transform(local,next.basis.right);
        next.position=Add(Transform(local,next.position),translation);
        geometry=parent;
    }
    if(!ValidatePose(next,.05f))return false;
    output=next;return true;
}

// The cached animated bone array is the same one selected by 6B4160/6BA4D0.
// Cache geometry indices are 12 bits with a generation; check the cache's
// owner BaseGeom before reading it. A cache can be absent before first draw,
// so the primitive's authored standing head is a checked fallback.
template<class Reader> bool ReadEyeAnchor(std::uintptr_t image,std::uintptr_t player,
    Reader read,EyeAnchor& output,float unitsPerMetre=100.f,EyeMotion motion=EyeMotion::Standing) {
    if(!image||!player||!std::isfinite(unitsPerMetre)||unitsPerMetre<=0)return false;
    EyeAnchor result;
    if(!WorldRoot(player,read,result.root))return false;
    std::uintptr_t base=0,engine=0,render=0,resources=0;
    std::uint32_t handle=0,lookupOffset=0,standingOffset=0,definitionsOffset=0;
    if(!read(player+8,base)||!base||!read(NativeProfile::Address(image,0x393DDC),engine)||!engine||
       !read(engine+0x18AE,render)||!render||!read(render+0x20,resources)||!resources||
       !read(base+0x68,handle)||!handle)return false;
    const std::uintptr_t primitive=resources+handle;
    if(!read(primitive+0x8C,lookupOffset)||!lookupOffset||
       !read(primitive+0x80,standingOffset)||!standingOffset)return false;
    std::uint8_t index=0xff;
    if(!read(resources+lookupOffset+0x17,index)||index==0xff||index>=128)return false;
    result.headIndex=index;
    const auto validHead=[&](Vec3 point) {
        return Finite(point)&&point.y>.35f*unitsPerMetre&&point.y<2.5f*unitsPerMetre&&
            std::hypot(point.x,point.z)<1.5f*unitsPerMetre;
    };
    const auto validAnimated=[&](Vec3 point) {
        if(motion==EyeMotion::Standing)return validHead(point);
        if(motion==EyeMotion::Finisher)
            return Finite(point)&&point.y>-.50f*unitsPerMetre&&point.y<2.70f*unitsPerMetre&&
                std::hypot(point.x,point.z)<1.8f*unitsPerMetre;
        // The balcony clip translates the skeleton away from BaseGeom
        // while climbing the rail. BaseGeom catches up at the landing.
        return Finite(point)&&point.y>-2.f*unitsPerMetre&&point.y<4.f*unitsPerMetre&&
            std::hypot(point.x,point.z)<5.f*unitsPerMetre;
    };
    std::uintptr_t control=0,manager=0,table=0,cache=0,boneBlock=0,owner=0;
    std::uintptr_t transforms=resources+standingOffset;
    std::uint16_t geometryHandle=0;std::uint8_t count=0;
    if(read(engine+0x1719,control)&&control&&read(control+0x9E,manager)&&manager&&
       read(manager+0x98,table)&&table&&read(base+0x5A,geometryHandle)&&geometryHandle&&
       read(table+4*(geometryHandle&0xFFFu),cache)&&cache&&
       read(cache+0x38,owner)&&owner==base&&
       read(cache+0x3F,count)&&count>index&&count<=128&&
       read(cache+0x48,boneBlock)&&boneBlock&&
       read(boneBlock+0x90+static_cast<std::uintptr_t>(index)*0x30+0x24,result.headLocal)&&
       validAnimated(result.headLocal)) {
        result.animated=true;transforms=boneBlock+0x90;
    }
    if(!result.animated&&(!read(resources+standingOffset+static_cast<std::uintptr_t>(index)*0x30+0x24,result.headLocal)||
                         !validHead(result.headLocal)))return false;
    result.headWorld=Add(result.root.position,Transform(result.root.basis,result.headLocal));
    if(!Finite(result.headWorld))return false;
    result.eyeLocal=result.headLocal;
    // HEAD is an animation pivot behind the face, not an eye point. Retail
    // human rigs contain LEFT_EYE/RIGHT_EYE; their cumulative translations
    // include the actual animated head rotation. A fixed world-up/forward
    // offset from HEAD is therefore wrong when the native animation tilts.
    // Validate names, parentage and anatomy as well as IDs: other primitives
    // and disguises must never be interpreted solely by a byte lookup.
    std::uint8_t left=0xff,right=0xff;
    std::uint32_t leftParent=0,rightParent=0;
    std::array<char,20> leftName{},rightName{};
    Vec3 leftEye,rightEye;
    const auto validSocket=[&](Vec3 point){return result.animated?validAnimated(point):validHead(point);};
    if(read(primitive+0x88,definitionsOffset)&&definitionsOffset&&
       read(resources+lookupOffset+0x48,left)&&read(resources+lookupOffset+0x46,right)&&
       left<128&&right<128&&left!=right&&left!=index&&right!=index&&
       (!result.animated||(left<count&&right<count))&&
       read(resources+definitionsOffset+static_cast<std::uintptr_t>(left)*0x30+0xC,leftParent)&&leftParent==index&&
       read(resources+definitionsOffset+static_cast<std::uintptr_t>(right)*0x30+0xC,rightParent)&&rightParent==index&&
       read(resources+definitionsOffset+static_cast<std::uintptr_t>(left)*0x30+0x1C,leftName)&&
       read(resources+definitionsOffset+static_cast<std::uintptr_t>(right)*0x30+0x1C,rightName)&&
       !std::memcmp(leftName.data(),"LEFT_EYE",9)&&!std::memcmp(rightName.data(),"RIGHT_EYE",10)&&
       read(transforms+static_cast<std::uintptr_t>(left)*0x30+0x24,leftEye)&&
       read(transforms+static_cast<std::uintptr_t>(right)*0x30+0x24,rightEye)&&
       validSocket(leftEye)&&validSocket(rightEye)) {
        const Vec3 separation=Subtract(leftEye,rightEye);
        const Vec3 midpoint=Scale(Add(leftEye,rightEye),.5f);
        const Vec3 offset=Subtract(midpoint,result.headLocal);
        const float distance2=Dot(separation,separation),offset2=Dot(offset,offset);
        if(distance2>=.02f*.02f*unitsPerMetre*unitsPerMetre&&
           distance2<=.10f*.10f*unitsPerMetre*unitsPerMetre&&
           offset2<=.30f*.30f*unitsPerMetre*unitsPerMetre) {
            result.eyeLocal=midpoint;result.eyeAcross=Transform(result.root.basis,Scale(separation,-1.f));result.eyes=true;
        }
    }
    result.eyeWorld=Add(result.root.position,Transform(result.root.basis,result.eyeLocal));
    if(!Finite(result.eyeWorld))return false;
    output=result;return true;
}

struct BalconyEyes {
    Vec3 head{},eye{};
    std::uint32_t tick=0;
    bool sockets=false,valid=false,recovering=false;
    bool Follow(EyeAnchor& anchor,std::uint32_t now,bool landing=false,float units=100.f){
        const auto dt=static_cast<float>(std::min(now-tick,55u));
        tick=now;
        if(anchor.animated){
            if(!recovering){head=anchor.headLocal;eye=anchor.eyeLocal;sockets=anchor.eyes;valid=true;return false;}
        }else{
            if(!valid)return false;
            recovering=true;
        }
        // A first-person view can leave BaseGeom behind the camera for
        // several seconds. Its culled render cache then has no live bones.
        // Keep following root translation with the last animated offsets.
        // Blend back to current bones when the mesh or the landing returns.
        if(landing||anchor.animated){
            const auto delta=Subtract(anchor.eyeLocal,eye);
            const float distance=std::sqrt(Dot(delta,delta));
            const float step=.006f*units*dt;
            if(distance<=step){recovering=false;head=anchor.headLocal;eye=anchor.eyeLocal;sockets=anchor.eyes;return false;}
            const float weight=step/distance;
            eye=Add(eye,Scale(delta,weight));
            head=Add(head,Scale(Subtract(anchor.headLocal,head),weight));
        }
        anchor.headLocal=head;anchor.eyeLocal=eye;anchor.eyes=sockets;
        anchor.headWorld=Add(anchor.root.position,Transform(anchor.root.basis,head));
        anchor.eyeWorld=Add(anchor.root.position,Transform(anchor.root.basis,eye));
        return true;
    }
};
} // namespace NativeBody

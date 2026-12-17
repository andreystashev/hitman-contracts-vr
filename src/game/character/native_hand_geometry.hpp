#pragma once
#include "game/camera/native_camera_math.hpp"
#include "game/weapons/physical_reload.hpp"
#include <algorithm>
#include <array>
#include <cmath>

// Procedural glove anatomy in native wrist-local METRES: +X fingers, +Z
// palm, thumb toward -Y left / +Y right. No controller or weapon offsets.
namespace NativeHandGeometry {
using namespace NativeCameraMath;
constexpr unsigned FingerCount=5,NativeJoints=3,PalmRings=3,RingSides=12;
struct Finger {Vec3 joint[4]{};float radius=0;};
struct Shape {
    Finger finger[FingerCount]{}; // thumb, index, middle, ring, pinky
    Vec3 palm[PalmRings][RingSides]{};
    Vec3 palmFront{};
};
struct AmmoBox { Vec3 extent{}; }; // Native model axes in metres.
inline Vec3 AmmoCentre(const AmmoBox& box) {
    return {std::max(.06f,.136f-box.extent.x),0.f,.024f+box.extent.y};
}
inline CameraPose AmmoMount(const AmmoBox& box,float units) {
    // The broad face rests on the palm. Model Y, the thin axis of the
    // cardboard box, points out of the palm; its longest axis runs along it.
    return {{{0,-1,0},{0,0,1},{1,0,0}},Scale(AmmoCentre(box),units)};
}
inline Vec3 LocalPoint(const CameraPose& wrist,Vec3 world,float unitsPerMetre) {
    const Vec3 relative=Scale(Subtract(world,wrist.position),1.f/unitsPerMetre);
    return {Dot(relative,wrist.basis.right),Dot(relative,wrist.basis.up),Dot(relative,wrist.basis.forward)};
}
inline Vec3 LocalDirection(const CameraPose& wrist,Vec3 world) {
    return {Dot(world,wrist.basis.right),Dot(world,wrist.basis.up),Dot(world,wrist.basis.forward)};
}
inline float Length(Vec3 value){return std::sqrt(Dot(value,value));}
inline float Radius(unsigned finger) {
    constexpr float values[FingerCount]={.0105f,.009f,.0092f,.0088f,.0075f};
    return values[finger];
}
inline void Palm(Shape& shape) {
    std::array<Vec3,4> knuckles;
    shape.palmFront={};
    float low=1.f,high=-1.f;
    for(unsigned i=0;i<4;++i) {
        knuckles[i]=shape.finger[i+1].joint[0];
        low=std::min(low,knuckles[i].y-shape.finger[i+1].radius*.8f);
        high=std::max(high,knuckles[i].y+shape.finger[i+1].radius*.8f);
        shape.palmFront=Add(shape.palmFront,Scale(knuckles[i],.25f));
    }
    std::sort(knuckles.begin(),knuckles.end(),[](Vec3 a,Vec3 b){return a.y<b.y;});
    const float centre=(low+high)*.5f,width=(high-low)*.5f;
    constexpr float pi=3.14159265358979323846f;
    for(unsigned i=0;i<RingSides;++i) {
        const float angle=2*pi*i/RingSides,c=std::cos(angle),s=std::sin(angle);
        shape.palm[0][i]={-.012f,c*.025f,s*.013f};
        shape.palm[1][i]={.036f,centre*.4f+c*(.025f*.4f+width*.6f),shape.palmFront.z*.4f+s*.015f};
        const float y=centre+c*width;
        Vec3 front=y<knuckles[0].y?knuckles[0]:knuckles[3];
        for(unsigned j=0;j<3;++j)if(y>=knuckles[j].y&&y<=knuckles[j+1].y) {
            const float span=knuckles[j+1].y-knuckles[j].y;
            const float t=span>1e-6f?(y-knuckles[j].y)/span:0.f;
            front=Add(Scale(knuckles[j],1.f-t),Scale(knuckles[j+1],t));break;
        }
        // The front follows the actual MCP arch rather than ending halfway
        // along the native palm. Finger-root volumes overlap this surface.
        shape.palm[2][i]={front.x-.004f,y,front.z+s*.013f};
    }
}
inline bool Anatomy(const Shape& shape,unsigned side) {
    if(side>1)return false;
    for(unsigned f=0;f<FingerCount;++f) {
        for(unsigned j=0;j<4;++j)if(!Finite(shape.finger[f].joint[j])||Length(shape.finger[f].joint[j])>.35f)return false;
        for(unsigned j=0;j<3;++j) {
            const float length=Length(Subtract(shape.finger[f].joint[j+1],shape.finger[f].joint[j]));
            if(length<.004f||length>.09f)return false;
        }
        const auto base=shape.finger[f].joint[0];
        if(base.x<(f==0?.015f:.05f)||base.x>.16f)return false;
    }
    return shape.finger[0].joint[0].y*(side==0?-1.f:1.f)>.01f;
}
// Exact native MCP/PIP/DIP positions and distal bone axis from the SAME rig
// snapshot as the wrist. Only the unmodelled terminal tip is extrapolated.
// Inputs are world-space game units; output is local metres. Failure leaves
// output untouched, so invalid/mixed skeleton data can use the fallback.
inline bool FromNative(unsigned side,const CameraPose& wrist,
                       const CameraPose (&fingers)[FingerCount][NativeJoints],
                       float unitsPerMetre,Shape& output) {
    if(side>1||!ValidatePose(wrist,.05f)||!std::isfinite(unitsPerMetre)||unitsPerMetre<.001f||unitsPerMetre>100000.f)return false;
    Shape next;
    for(unsigned f=0;f<FingerCount;++f) {
        auto& finger=next.finger[f];finger.radius=Radius(f);
        for(unsigned j=0;j<NativeJoints;++j) {
            if(!ValidatePose(fingers[f][j],.05f))return false;
            finger.joint[j]=LocalPoint(wrist,fingers[f][j].position,unitsPerMetre);
        }
        Vec3 axis=LocalDirection(wrist,fingers[f][2].basis.right);
        const float length=Length(axis);
        if(!std::isfinite(length)||length<.95f||length>1.05f)return false;
        // Native +X is verified along every first/second phalanx. The final
        // bone supplies its own distal orientation, including held animation.
        const float tipLength=Length(Subtract(finger.joint[2],finger.joint[1]))*.65f;
        finger.joint[3]=Add(finger.joint[2],Scale(axis,tipLength/length));
    }
    if(!Anatomy(next,side))return false;
    Palm(next);output=next;return true;
}
// Measured Contracts LEFT_HAND bind anatomy (centimetres / 100), mirrored
// about wrist Y for the right hand. This preserves native palm length when
// native fingers are unavailable, and retains analog free-hand animation.
inline bool Fallback(unsigned side,float grip,float trigger,Shape& output) {
    if(side>1||!std::isfinite(grip)||!std::isfinite(trigger))return false;
    grip=std::clamp((grip-.12f)/.88f,0.f,1.f);
    trigger=std::clamp((trigger-.08f)/.92f,0.f,1.f);
    constexpr Vec3 bind[FingerCount][NativeJoints]={
        {{.0351985f,-.0321264f,.0134241f},{.0615999f,-.0615215f,.0304992f},{.0888350f,-.0796727f,.0471491f}},
        {{.1010844f,-.0298941f,-.0031973f},{.1389569f,-.0342179f,.0080903f},{.1686619f,-.0376094f,.0169436f}},
        {{.1045223f,-.0055901f,-.0008448f},{.1508211f,-.0038974f,.0146481f},{.1799596f,-.0028263f,.0249678f}},
        {{.0985419f,.0204418f,.0010594f},{.1415112f,.0249469f,.0151016f},{.1664440f,.0275608f,.0234922f}},
        {{.0899283f,.0378887f,.0042474f},{.1215829f,.0452318f,.0205154f},{.1367720f,.0487300f,.0288349f}}
    };
    Shape next;
    // The pad of a closed thumb comes in over the index side. Its proximal
    // joint remains outside the palm's webbing, including at partial Grip.
    constexpr float thumbOpenYaw[3]={-.57f,-.50f,-.44f};
    constexpr float thumbClosedYaw[3]={-.32f,-.055f,.27f};
    constexpr float relaxedBend[5][3]={{.23f,.29f,.35f},{.12f,.23f,.33f},{.15f,.31f,.43f},
        {.20f,.38f,.53f},{.25f,.46f,.65f}};
    constexpr float gripBend[5][3]={{.30f,.50f,.66f},{1.05f,1.99f,2.55f},{1.16f,2.22f,2.81f},
        {1.23f,2.28f,2.89f},{1.30f,2.38f,2.99f}};
    constexpr float openYaw[5]={0,-.041f,-.006f,.031f,.076f};
    constexpr float closedYaw[5]={0,-.028f,-.015f,-.042f,-.082f};
    for(unsigned f=0;f<FingerCount;++f) {
        auto& finger=next.finger[f];finger.radius=Radius(f);
        const float amount=f==0?grip*grip:f==1?trigger:grip;
        finger.joint[0]=bind[f][0];
        for(unsigned segment=0;segment<3;++segment) {
            const unsigned tip=std::min(segment+1,2u);
            const float length=Length(Subtract(bind[f][tip],bind[f][tip-1]))*(segment==2?.65f:1.f);
            const float pitch=relaxedBend[f][segment]+(gripBend[f][segment]-relaxedBend[f][segment])*amount;
            const float fromYaw=f==0?thumbOpenYaw[segment]:openYaw[f];
            const float toYaw=f==0?thumbClosedYaw[segment]:closedYaw[f];
            const float yaw=fromYaw+(toYaw-fromYaw)*amount;
            const float across=std::sin(yaw),along=std::cos(yaw);
            const Vec3 direction={along*std::cos(pitch),across,along*std::sin(pitch)};
            finger.joint[segment+1]=Add(finger.joint[segment],Scale(direction,length));
        }
        if(side==1)for(auto& joint:finger.joint)joint.y=-joint.y;
    }
    if(!Anatomy(next,side))return false;
    Palm(next);output=next;return true;
}
inline Vec3 MagazineJointTarget(unsigned side,unsigned finger,unsigned segment,
                                const PhysicalReload::MagazineShape& magazine,Vec3 base) {
    const auto centre=PhysicalReload::GripCentre(magazine);
    const float edge=centre.x+magazine.halfLength;
    const float outer=centre.z+magazine.halfWidth;
    const float radius=Radius(finger);
    if(finger==0){
        const float thumb=side?1.f:-1.f;
        const Vec3 targets[]={{centre.x-.022f,thumb*.047f,outer*.54f},
            {centre.x-.010f,thumb*.030f,outer+radius},
            {centre.x+.018f,thumb*.010f,outer+radius}};
        return targets[segment];
    }
    const Vec3 targets[]={{edge+radius*.8f,base.y,centre.z-.007f},
        {edge+radius*.75f,base.y,outer+radius*.8f},
        {edge-.026f,base.y,outer+radius*.7f}};
    return targets[segment];
}
inline Vec3 AmmoJointTarget(unsigned side,unsigned finger,unsigned segment,
                            const AmmoBox& box,Vec3 base,Vec3 current) {
    const auto centre=AmmoCentre(box);
    const auto inner=centre.z-box.extent.y;
    const auto radius=Radius(finger);
    const auto clearance=radius*.8f;
    const auto lip=inner-clearance;
    const auto height=inner+box.extent.y*(segment==1?.7f:1.6f);
    const auto curl=[&](float outside,float underneath){
        const auto amount=segment?std::clamp(outside/.008f,0.f,1.f):0.f;
        return underneath+(height-underneath)*amount;
    };
    if(finger==0){
        const auto sign=side?1.f:-1.f;
        const auto edge=box.extent.z+clearance;
        const auto x=centre.x+(segment==0?-.028f:segment==1?-.013f:.006f);
        // The thumb moves around the side before it presses into the box.
        const auto outside=sign*current.y;
        return {x,sign*std::max(outside,edge),curl(outside-edge,std::min(current.z,lip))};
    }
    const auto edge=centre.x+box.extent.x+clearance;
    // Follow the bottom surface with the proximal joints. Only curl a joint
    // across the front face after the preceding joint has cleared its edge.
    return {std::max({edge,base.x+.014f,current.x}),base.y,curl(current.x-edge,lip)};
}
inline Vec3 RoundJointTarget(unsigned side,unsigned finger,unsigned segment,Vec3 base){
    const float thumb=side?1.f:-1.f;
    const float vertical=base.y;
    if(finger==0){
        const Vec3 targets[]={{.060f,.050f*thumb,.029f},{.086f,.045f*thumb,.041f},{.111f,.027f*thumb,.046f}};
        return targets[segment];
    }
    if(finger<=2){
        const Vec3 targets[]={{.133f,vertical,.023f},{.130f,.009f*thumb,.048f},{.111f,.005f*thumb,.053f}};
        return targets[segment];
    }
    const Vec3 targets[]={{.119f,vertical,.041f},{.099f,vertical,.060f},{.078f,vertical,.041f}};
    return targets[segment];
}
inline bool WrapMagazine(unsigned side,const PhysicalReload::MagazineShape& magazine,float curl,Shape& output,bool pinch=false) {
    if(!Fallback(side,0,0,output))return false;
    for(unsigned f=0;f<FingerCount;++f){
        auto& finger=output.finger[f];
        const auto open=finger;
        for(unsigned segment=0;segment<NativeJoints;++segment){
            const auto current=finger.joint[segment];
            const auto aim=pinch?RoundJointTarget(side,f,segment,open.joint[0]):MagazineJointTarget(side,f,segment,magazine,open.joint[0]);
            Vec3 wrapped{},direction{};
            const auto original=Subtract(open.joint[segment+1],open.joint[segment]);
            if(NativeArmMath::Unit(Subtract(aim,current),wrapped)&&
               NativeArmMath::Unit(PhysicalReload::Blend(Scale(original,1.f/Length(original)),wrapped,curl),direction))
                finger.joint[segment+1]=Add(current,Scale(direction,Length(original)));
            else finger.joint[segment+1]=Add(current,original);
        }
    }
    Palm(output);
    return true;
}
} // namespace NativeHandGeometry

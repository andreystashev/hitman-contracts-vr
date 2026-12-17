#pragma once
#include "game/core/native_profile.hpp"
#include "native_camera_math.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace NativeCameraHeight {
inline unsigned Stance(std::uint32_t actorFlags,std::uint32_t requestedFlags,std::uint32_t movementFlags=0) {
    // 533430 is Sneaking; 5333E0 independently tests movement+BAE bit20
    // or requested+BB6 bits05 for Crouching. Never reuse standing height.
    return ((actorFlags&0x400)?4u:0u)|((requestedFlags&8)?2u:0u)|((requestedFlags&2)?1u:0u)|
        (((movementFlags&0x20)||(requestedFlags&5))?8u:0u);
}
struct Pose {
    bool valid=false,eligible=false,standing=false;
    float reference=0,tolerance=0;
};
struct Anatomy {
    NativeCameraMath::Vec3 eyes{},head{},neck{},spine{};
};
// Use this outfit's actual neutral eyes and torso proportions. A sustained
// animation plateau alone is not proof of a new standing height: looking up
// raises the eyes around HEAD, while scripts can raise the complete skeleton.
inline Pose CheckPose(const Anatomy& authored,NativeCameraMath::Vec3 head,
    NativeCameraMath::Vec3 eyes,NativeCameraMath::Vec3 neck,NativeCameraMath::Vec3 spine,
    unsigned stance,float units) {
    using namespace NativeCameraMath;
    Pose p;if(stance>=16||!std::isfinite(units)||units<=0||!Finite(authored.eyes)||!Finite(authored.head)||
        !Finite(authored.neck)||!Finite(authored.spine)||!Finite(head)||!Finite(eyes)||!Finite(neck)||!Finite(spine))return p;
    const Vec3 headEye=Subtract(authored.eyes,authored.head),torso=Subtract(authored.neck,authored.spine);
    const Vec3 currentHeadEye=Subtract(eyes,head),currentTorso=Subtract(neck,spine);
    const float radius=std::sqrt(Dot(headEye,headEye)),length=std::sqrt(Dot(torso,torso));
    const float currentRadius=std::sqrt(Dot(currentHeadEye,currentHeadEye)),currentLength=std::sqrt(Dot(currentTorso,currentTorso));
    if(radius<.04f*units||radius>.25f*units||length<.1f*units||length>.6f*units||currentLength<.01f*units||
       authored.eyes.y<.4f*units||authored.eyes.y>2.3f*units)return p;
    p.valid=true;p.standing=stance==0;p.reference=authored.eyes.y;
    // ~15% of the native head-to-eye radius admits ordinary idle drift, but
    // rejects eye elevation from looking up. No universal guessed eye Y.
    p.tolerance=radius*.15f;
    const bool neutralHead=std::fabs(currentHeadEye.y-headEye.y)<=p.tolerance&&
        std::fabs(currentRadius-radius)<=radius*.1f;
    const bool upright=std::fabs(currentLength-length)<=length*.05f&&
        currentTorso.y/currentLength>=torso.y/length-.03f;
    const bool stature=p.standing?std::fabs(eyes.y-p.reference)<=p.tolerance:eyes.y<=p.reference+p.tolerance;
    p.eligible=neutralHead&&upright&&stature;return p;
}
// Named immutable outfit metadata is cached. The native bone cache is checked
// against the current geometry before reading its posed NECK/SPINE_1; camera
// anchoring still uses the original eyes, hands and root unchanged.
struct PoseGate {
    std::uintptr_t resources=0,primitive=0,geometry=0,cache=0;
    std::uint16_t cacheId=0;
    unsigned neck=0,spine=0;
    Anatomy anatomy{};
    void Reset(){*this={};}
    template<class Reader> bool Measure(std::uintptr_t image,std::uintptr_t base,std::uint32_t model,
        unsigned stance,NativeCameraMath::Vec3 head,NativeCameraMath::Vec3 eyes,float units,Reader read,Pose& output) {
        using namespace NativeCameraMath;
        std::uintptr_t engine=0,render=0,data=0;
        if(!image||!base||!model||!read(NativeProfile::Address(image,0x393DDC),engine)||!engine||!read(engine+0x18AE,render)||
           !render||!read(render+0x20,data)||!data)return false;
        if(data!=resources||model!=primitive||base!=geometry) {
            std::uint32_t definitions=0,lookup=0,standing=0;std::array<std::uint8_t,0x49> ids{};
            if(!read(data+model+0x88,definitions)||!definitions||!read(data+model+0x8C,lookup)||!lookup||
               !read(data+model+0x80,standing)||!standing||!read(data+lookup,ids))return false;
            const unsigned indices[]={ids[0x17],ids[0x48],ids[0x46],ids[0x16],ids[0xC]};
            const char* names[]={"HEAD","LEFT_EYE","RIGHT_EYE","NECK","SPINE_1"};
            CameraPose poses[5]{};std::uint32_t parents[5]{};
            for(unsigned i=0;i<5;++i){
                std::array<char,20> name{};
                if(indices[i]>=128||!read(data+definitions+indices[i]*0x30+0x1C,name)||
                   std::strncmp(name.data(),names[i],name.size())||!read(data+definitions+indices[i]*0x30+0xC,parents[i])||
                   !read(data+standing+indices[i]*0x30,poses[i])||!ValidatePose(poses[i],.05f))return false;
                for(unsigned j=0;j<i;++j)if(indices[i]==indices[j])return false;
            }
            if(parents[1]!=indices[0]||parents[2]!=indices[0]||parents[0]!=indices[3]||parents[3]!=indices[4])return false;
            Anatomy next{Scale(Add(poses[1].position,poses[2].position),.5f),poses[0].position,poses[3].position,poses[4].position};
            const auto test=CheckPose(next,next.head,next.eyes,next.neck,next.spine,0,units);
            if(!test.valid||!test.eligible)return false;
            resources=data;primitive=model;neck=indices[3];spine=indices[4];anatomy=next;cache=0;
        }
        std::uint16_t id=0;if(!read(base+0x5A,id)||!id)return false;
        if(base!=geometry||id!=cacheId||!cache) {
            std::uintptr_t control=0,manager=0,table=0,next=0;
            if(!read(engine+0x1719,control)||!control||!read(control+0x9E,manager)||!manager||!read(manager+0x98,table)||
               !table||!read(table+4*(id&0xFFFu),next)||!next)return false;
            geometry=base;cacheId=id;cache=next;
        }
        std::uintptr_t owner=0,block=0;std::uint8_t count=0;CameraPose posedNeck,posedSpine;
        if(!read(cache+0x38,owner)||owner!=base||!read(cache+0x48,block)||!block||!read(cache+0x3F,count)||
           count<=neck||count<=spine||count>128||!read(block+0x90+neck*0x30,posedNeck)||
           !read(block+0x90+spine*0x30,posedSpine)||!ValidatePose(posedNeck,.05f)||!ValidatePose(posedSpine,.05f))return false;
        output=CheckPose(anatomy,head,eyes,posedNeck.position,posedSpine.position,stance,units);return output.valid;
    }
};
// Freeze settled pose-local HEIGHT, never world Y. Separate stance slots keep
// deliberate crouching and live root/stairs travel. Only anatomically valid
// calibration can become trusted; temporal stability alone cannot ratchet it.
struct Anchor {
    std::uintptr_t owner=0,primitive=0;
    float height[16]{},candidate=0,current=0;
    bool ready[16]{},trusted[16]{},pending=false,valid=false;
    unsigned previous=0;
    std::uint32_t since=0,tick=0;
    float recoveryCandidate=0;
    bool recovering=false;
    unsigned recoveryStance=0;
    std::uint32_t recoverySince=0;
    void Reset(){*this={};}
    bool Apply(std::uintptr_t player,std::uintptr_t model,unsigned stance,float native,
               std::uint32_t now,float units,float& output,bool& settled,const Pose& pose={}) {
        if(!player||!model||stance>=16||!std::isfinite(native)||!std::isfinite(units)||units<=0||
           native<.4f*units||native>2.3f*units||
           (pose.valid&&(!std::isfinite(pose.reference)||!std::isfinite(pose.tolerance)||pose.reference<.4f*units||
            pose.reference>2.3f*units||pose.tolerance<=0||pose.tolerance>.1f*units)))return false;
        if(owner!=player||primitive!=model){Reset();owner=player;primitive=model;}
        const bool changed=!valid||previous!=stance;
        const bool gap=valid&&now-tick>100;
        if(changed||gap){recovering=false;pending=false;}
        const std::uint32_t elapsed=valid?std::min(now-tick,100u):0;
        const bool anatomical=pose.valid&&pose.eligible&&pose.standing==(stance==0);
        if(!ready[stance]) {
            if(pose.valid&&!anatomical)pending=false;
            else if(!pending||std::fabs(native-candidate)>.015f*units) {
                candidate=native;since=now;pending=true;
            } else if(now-since>=160) {
                height[stance]=candidate;ready[stance]=true;trusted[stance]=anatomical;pending=false;
            }
        }
        if(ready[stance]&&pose.valid&&pose.standing&&std::fabs(height[stance]-pose.reference)>pose.tolerance)
            trusted[stance]=false;
        if(ready[stance]&&!trusted[stance]&&anatomical) {
            if(std::fabs(native-height[stance])<.015f*units)trusted[stance]=true;
            else if(std::fabs(native-height[stance])>=.02f*units) {
                // Recover either a low initial damage pose or an old high
                // scripted plateau, only after500ms of real neutral anatomy.
                if(!recovering||recoveryStance!=stance||std::fabs(native-recoveryCandidate)>.015f*units) {
                    recoveryCandidate=native;recoverySince=now;recoveryStance=stance;recovering=true;
                } else if(now-recoverySince>=500) {
                    height[stance]=recoveryCandidate;trusted[stance]=true;recovering=false;
                }
            } else recovering=false;
        } else recovering=false;
        float target=ready[stance]?height[stance]:native;
        if(!ready[stance]&&pose.valid&&!anatomical&&pose.standing)target=pose.reference;
        if(!valid)current=target;
        else {const float step=1.5f*units*float(elapsed)*.001f;current+=std::clamp(target-current,-step,step);}
        previous=stance;valid=true;tick=now;output=current;settled=ready[stance];return true;
    }
};
}

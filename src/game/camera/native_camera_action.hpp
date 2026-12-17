#pragma once
#include "native_camera_math.hpp"
#include <cstdint>
#include <limits>

// Contracts stores a five-entry camera-mode stack at player+1413. Native
// 536680/5366E0/536730 push modes1/3 and increment +1405; 536780 pops it.
// A pushed mode1 is still an authored action camera, not ordinary FPS.
namespace NativeCameraAction {
using namespace NativeCameraMath;
enum class View { Invalid, FirstPerson, ThirdPerson, NativeAction };
inline View Select(unsigned mode,std::int32_t forced,unsigned char thirdPersonLease,unsigned char keyhole=0,unsigned char dialog=0,bool ownedAssembly=false,bool ownedNightvision=false) {
    if(mode>3||forced<0||forced>16||thirdPersonLease>1||keyhole>1||dialog>1)return View::Invalid;
    // Native keyhole begin4F2868/end4F294C set/clear player+140E. Its
    // camera stack is mode0 without the ordinary forced counter. Zero alone
    // is NOT sufficient; menus/unknown cameras must retain strict rejection.
    if(mode==0)return keyhole?View::NativeAction:View::Invalid;
    // Native NVG retains a single pushed FPS lease while its overlay is on.
    // Only exact reciprocal FP-controller ownership can identify this lease;
    // another pushed action, dialog, assembly or keyhole keeps native control.
    if(ownedNightvision&&mode==1&&forced==1&&!thirdPersonLease&&!keyhole&&!dialog&&!ownedAssembly)return View::FirstPerson;
    if(keyhole||dialog||ownedAssembly||forced||thirdPersonLease||mode==2)return View::NativeAction;
    return mode==1?View::FirstPerson:View::ThirdPerson;
}
// The native keyhole includes a screen-space aperture/stencil, not geometry
// that can be rendered from two eye origins. Keep its completed authored
// image intact and let the existing action-panel publisher duplicate it.
inline bool NativePanel(unsigned mode,unsigned char verifiedKeyhole) {
    return mode<=3&&verifiedKeyhole==1;
}
inline bool LookAt(Vec3 position,Vec3 target,CameraPose& output) {
    Vec3 forward=Subtract(target,position);
    const float length=std::sqrt(Dot(forward,forward));
    if(!Finite(position)||!Finite(target)||!std::isfinite(length)||length<.01f)return false;
    forward=Scale(forward,1.f/length);
    const float horizontal=std::hypot(forward.x,forward.z);
    if(horizontal<.01f)return false;
    const Vec3 right={forward.z/horizontal,0,-forward.x/horizontal};
    CameraPose next;next.position=position;next.basis={forward,Cross(forward,right),right};
    if(!ValidatePose(next))return false;
    output=next;return true;
}
// Preserve a genuine authored observer shot, including its native collision
// response. Only a pushed FIRST-PERSON shot still inside the body needs a
// short observer offset. This fallback never moves the actor or wrist targets.
inline bool Observer(const CameraPose& native,Vec3 eyes,unsigned mode,float units,
                     float backMetres,float upMetres,CameraPose& output,bool& offset) {
    if(!ValidatePose(native)||!Finite(eyes)||!std::isfinite(units)||units<=0||
       !std::isfinite(backMetres)||backMetres<0||backMetres>.8f||
       !std::isfinite(upMetres)||std::fabs(upMetres)>.3f)return false;
    CameraPose next=native;bool moved=false;
    const Vec3 delta=Subtract(native.position,eyes);
    if(mode==1&&backMetres>0&&Dot(delta,delta)<.6f*.6f*units*units) {
        const float horizontal=std::hypot(native.basis.forward.x,native.basis.forward.z);
        if(horizontal<.01f)return false;
        const Vec3 forward={native.basis.forward.x/horizontal,0,native.basis.forward.z/horizontal};
        Vec3 position=Add(eyes,Scale(forward,-backMetres*units));position.y+=upMetres*units;
        Vec3 target=eyes;target.y-=.45f*units;
        if(!LookAt(position,target,next))return false;
        moved=true;
    }
    output=next;offset=moved;return true;
}
// Keep authored action cameras which are already outside the player. Some
// pushed action modes reuse the FPS origin and need a short observer offset.
inline bool SideObserver(const CameraPose& native,Vec3 eyes,unsigned mode,float units,CameraPose& output,bool& offset) {
    if(!ValidatePose(native)||!Finite(eyes)||!std::isfinite(units)||units<=0)return false;
    if(mode<1||mode>3||Dot(Subtract(native.position,eyes),Subtract(native.position,eyes))>=.8f*.8f*units*units){output=native;offset=false;return true;}
    const float length=std::hypot(native.basis.forward.x,native.basis.forward.z);
    if(length<.01f)return false;
    const Vec3 forward={native.basis.forward.x/length,0,native.basis.forward.z/length};
    const Vec3 right={forward.z,0,-forward.x};
    Vec3 position=Add(Add(eyes,Scale(forward,-.45f*units)),Scale(right,.8f*units));position.y+=.1f*units;
    Vec3 target=eyes;target.y-=.35f*units;
    if(!LookAt(position,target,output))return false;
    offset=true;return true;
}
// Native SetDialog484B80 owns the speaking/listening animation. The view
// takes the actor's eye origin and heading while that animation runs.
inline bool DialogEyes(const CameraPose& root,Vec3 eyes,CameraPose& output) {
    Vec3 forward=Scale(root.basis.forward,-1.f);
    forward.y=0.f;
    return LookAt(eyes,Add(eyes,forward),output);
}
inline constexpr float Pi=3.14159265f;
struct LookLimits {float yaw,down,up,roll;};

inline Quat DialogRotation(float yaw,float pitch,float roll) {
    const Quat turn{0,-std::sin(yaw*.5f),0,std::cos(yaw*.5f)};
    const Quat tilt{std::sin(pitch*.5f),0,0,std::cos(pitch*.5f)};
    const Quat bank{0,0,std::sin(roll*.5f),std::cos(roll*.5f)};
    return Multiply(Multiply(turn,tilt),bank);
}

struct LookAngles {float yaw,pitch,roll;};
inline LookAngles TrackedLook(Quat rotation,float& heading) {
    const auto forward=Rotate(rotation,{0,0,-1});
    const float horizontal=std::hypot(forward.x,forward.z);
    // Unwrap the heading through the rear seam. At the poles, keep the last
    // heading because the forward vector has no horizontal direction.
    if(horizontal>.01f) {
        const float yaw=std::atan2(forward.x,-forward.z);
        heading+=std::remainder(yaw-heading,2.f*Pi);
    }
    const float pitch=std::atan2(forward.y,horizontal);
    const auto levelRight=Rotate(Conjugate(DialogRotation(heading,pitch,0)),Rotate(rotation,{1,0,0}));
    return {heading,pitch,std::atan2(levelRight.y,levelRight.x)};
}
inline Quat LimitLook(Quat rotation,float& heading,LookLimits limits) {
    const auto look=TrackedLook(rotation,heading);
    return DialogRotation(std::clamp(look.yaw,-limits.yaw,limits.yaw),std::clamp(look.pitch,-limits.down,limits.up),
                          std::clamp(look.roll,-limits.roll,limits.roll));
}
inline Quat LevelDialogueGaze(Quat rotation,float& heading) {
    const auto look=TrackedLook(rotation,heading);
    return DialogRotation(look.yaw,look.pitch,0.f);
}

inline Vec3 ClearEyeOfSurface(Vec3 from,Vec3 eye,Vec3 end,Vec3 hit,float clearance) {
    const auto ray=Subtract(end,from);
    const float span=std::sqrt(Dot(ray,ray));
    if(!Finite(hit)||!std::isfinite(span)||span<.01f)return eye;
    const auto direction=Scale(ray,1.f/span);
    const float along=Dot(Subtract(eye,from),direction);
    const float surface=Dot(Subtract(hit,from),direction);
    if(surface<0.f||surface>span)return eye;
    return Add(eye,Scale(direction,std::min(0.f,surface-clearance-along)));
}

inline Vec3 KeepAheadOfHead(Vec3 view,Vec3 eye,Vec3 head,Vec3 facing,float units,float maxCorrection=.16f) {
    Vec3 face=Subtract(eye,head);
    face.y=0.f;
    const float separation=std::hypot(face.x,face.z);
    if(separation>.018f*units)facing=Scale(face,1.f/separation);
    const float front=std::max(.032f*units,separation-.025f*units);
    const float shortfall=front-Dot(Subtract(view,head),facing);
    return Add(view,Scale(facing,std::clamp(shortfall,0.f,maxCorrection*units)));
}

// The finished pose must leave space for both eye offsets and the near plane.
// Stay on the side of the victim facing the player's body when the two
// animated head points overlap, including during a rapid turn.
inline Vec3 KeepClearOfVictim(Vec3 view,Vec3 playerRoot,Vec3 victimHead,Vec3 facing,float units,float clearanceMetres=.19f) {
    const auto gap=Subtract(view,victimHead);
    const float radius=clearanceMetres*units;
    if(Dot(gap,gap)>=radius*radius)return view;
    auto behind=Subtract(playerRoot,victimHead);
    behind.y=0;
    const float length=std::hypot(behind.x,behind.z);
    behind=length>.045f*units?Scale(behind,1.f/length):Scale(facing,-1.f);
    const float height=std::clamp(gap.y,-radius,radius);
    const float clearance=std::sqrt(std::max(0.f,radius*radius-height*height));
    const auto lateral=Subtract(Vec3{gap.x,0,gap.z},Scale(behind,Dot(gap,behind)));
    const float reach=std::sqrt(std::max(0.f,clearance*clearance-Dot(lateral,lateral)));
    return Add(view,Scale(behind,std::max(0.f,reach-Dot(gap,behind))));
}
inline Vec3 HookEyeClearance(Vec3 stabilized,Vec3 eyes,Vec3 faceForward,float units) {
    const auto drift=Subtract(stabilized,eyes);
    const float distance=std::sqrt(Dot(drift,drift));
    if(distance>.065f*units)stabilized=Add(eyes,Scale(drift,.065f*units/distance));
    return Add(Add(stabilized,Scale(faceForward,.098f*units)),{0,.025f*units,0});
}

inline Vec3 ClearHookVictim(Vec3 view,Vec3 playerRoot,Vec3 head,Vec3 victimRoot,Vec3 facing,float units) {
    const auto chest=Add(head,Scale(Subtract(victimRoot,head),.43f));
    const auto axis=Subtract(chest,head);
    const float lengthSquared=Dot(axis,axis);
    if(lengthSquared<.0025f*units*units)return KeepClearOfVictim(view,playerRoot,head,facing,units,.23f);
    const float along=std::clamp(Dot(Subtract(view,head),axis)/lengthSquared,0.f,1.f);
    const auto centre=Add(head,Scale(axis,along));
    return KeepClearOfVictim(view,playerRoot,centre,facing,units,.23f+.07f*along);
}
struct AuthoredHeading {
    float yaw=0.f;
    std::uint32_t tick=0;
    bool valid=false;
    void Reset(){*this={};}
    static float Yaw(Vec3 forward){return std::atan2(forward.x,forward.z);}
    void Follow(CameraPose& pose,Vec3 animated,Vec3 entry,std::uint32_t now,bool followFinisher=false){
        if(!valid){yaw=Yaw(entry);tick=now;valid=true;}
        const float elapsed=.001f*static_cast<float>(std::min(now-tick,50u));
        tick=now;
        // Only deliberate turns affect the level body heading. Headset
        // pitch and roll are composed separately from this animation.
        const float yawError=std::remainder(Yaw(animated)-yaw,2.f*Pi);
        if(std::fabs(yawError)>.028f)
            yaw+=std::clamp(yawError*std::min(1.f,elapsed/(followFinisher?.074f:.155f)),
                -(followFinisher?9.f:5.5f)*elapsed,(followFinisher?9.f:5.5f)*elapsed);
        const Vec3 forward{std::sin(yaw),0.f,std::cos(yaw)};
        LookAt(pose.position,Add(pose.position,forward),pose);
    }
};

struct AuthoredEyes {
    Vec3 entryOffset{},offset{},body{},filteredBody{};
    std::uint32_t tick=0;
    bool valid=false;
    void Reset(){*this={};}
    Vec3 Follow(const CameraPose& root,Vec3 eye,float units,float influence,std::uint32_t now,bool quiet=false){
        const auto world=Subtract(eye,root.position);
        const Vec3 local{Dot(world,root.basis.right),world.y,Dot(world,root.basis.forward)};
        const auto delta=Subtract(root.position,body);
        if(!valid||Dot(delta,delta)>4.f*units*units){
            entryOffset=offset=local;body=filteredBody=root.position;tick=now;valid=true;
            return eye;
        }
        const float dt=static_cast<float>(std::min(now-tick,55u));
        tick=now;body=root.position;
        const auto shift=Subtract(local,entryOffset);
        const auto toward=Add(entryOffset,Vec3{shift.x*influence,shift.y*influence,shift.z*influence});
        const auto residual=Subtract(toward,offset);
        offset=Add(offset,Vec3{residual.x*dt/(dt+90.f),residual.y*dt/(dt+155.f),residual.z*dt/(dt+90.f)});
        const auto limit=[&](float smoothed,float measured,float maxLag){
            return measured+std::clamp(smoothed-measured,-maxLag*units,maxLag*units);
        };
        const auto rootResidual=Subtract(body,filteredBody);
        filteredBody={body.x,limit(filteredBody.y+rootResidual.y*dt/(dt+85.f),body.y,.08f),body.z};
        // Root translation supplies the real height change on stairs and in
        // jumps. Limit how far the view can drift from the animated face.
        const float horizontal=quiet?.14f:.065f;
        const auto right=Scale(root.basis.right,limit(offset.x,local.x,horizontal));
        const auto forward=Scale(root.basis.forward,limit(offset.z,local.z,horizontal));
        return Add(filteredBody,{right.x+forward.x,limit(offset.y,local.y,quiet?.19f:.11f),right.z+forward.z});
    }
};

// Gameplay recenter is deliberately separate. An authored camera starts with
// its original view, then adds HMD free look relative to action entry; its
// position continues to follow the actual native animation every stereo pair.
struct TrackingReference {
    std::uintptr_t player=0;
    std::uint32_t recenter=0;
    unsigned mode=0;
    std::uint32_t sequence=0;
    Quat orientation{};
    Vec3 position{};
    float dialogHeading=0.f,entryPitch=0.f,entryRoll=0.f;
    bool valid=false;
    void Reset(){*this={};}
    bool Apply(std::uintptr_t owner,std::uint32_t zero,unsigned currentMode,Quat head,Vec3 at,
               Quat& rotation,Vec3& displacement,std::uint32_t currentSequence=0,bool levelReference=false) {
        Quat normalized;
        if(!owner||!NormalizeQuaternion(head,normalized)||!Finite(at))return false;
        const bool entering=!valid||player!=owner||recenter!=zero||mode!=currentMode||sequence!=currentSequence;
        if(entering) {
            Reset();
            orientation=normalized;
            if(levelReference&&!MakeYawReference(normalized,orientation))return false;
            player=owner;recenter=zero;mode=currentMode;sequence=currentSequence;position=at;valid=true;
        }
        if(!RelativeTrackingPose(normalized,at,orientation,position,rotation,displacement))return false;
        if(levelReference){
            const auto look=TrackedLook(rotation,dialogHeading);
            if(entering){entryPitch=look.pitch;entryRoll=look.roll;}
            // Start level. As the player levels their headset, retire only
            // the portion of the entry offset they have moved through.
            entryPitch=std::clamp(look.pitch,std::min(0.f,entryPitch),std::max(0.f,entryPitch));
            entryRoll=std::clamp(look.roll,std::min(0.f,entryRoll),std::max(0.f,entryRoll));
            rotation=DialogRotation(look.yaw,look.pitch-entryPitch,look.roll-entryRoll);
        }
        return true;
    }
};
}

#pragma once
#include <cstdint>
#include "game/camera/native_camera_math.hpp"

// Contracts BaseGeom uses +X * matrix row 2 and +Z * row 0.
// This is not ordinary row-major multiplication (native 0x618730).
namespace NativeWeaponMath {
using namespace NativeCameraMath;
// Native IsHitmanDeadOrDying (1.74 534BB0, Steam 534BC0). The player sets
// its own dying byte before slowing the clock and clears it on recovery.
template<class Read>bool DeadOrDying(std::uintptr_t player,Read read) {
    if(!player)return false;
    std::uint32_t state=0;
    std::uint8_t dying=0;
    return (read(player+0x47C,state)&&(state&0x40000u))||
        (read(player+0xE59,dying)&&dying!=0);
}
inline Vec3 Transform(const Basis& matrix,Vec3 vector) {
    return Add(Add(Scale(matrix.right,vector.x),Scale(matrix.up,vector.y)),
               Scale(matrix.forward,vector.z));
}
inline Basis Compose(const Basis& local,const Basis& parent) {
    return {Transform(parent,local.forward),Transform(parent,local.up),Transform(parent,local.right)};
}
inline Basis Inverse(const Basis& matrix) {
    return {{matrix.right.z,matrix.up.z,matrix.forward.z},
            {matrix.right.y,matrix.up.y,matrix.forward.y},
            {matrix.right.x,matrix.up.x,matrix.forward.x}};
}
// Native 6B74C5 -> 6B756D..762D -> weapon v68 (4748F0) composes the
// attachment BEFORE undoing PosBox_Hand. Native 473820 omits that attachment.
// Reconstruct its pre-hand-align root, then use the exact renderer order.
// This corrects the returned firing root only; it does not move game objects.
inline bool RendererMatchedRoot(const CameraPose& firingRoot,const CameraPose& handAlign,
                                const CameraPose& attachment,CameraPose& output) {
    if(!ValidatePose(firingRoot,.05f)||!ValidatePose(handAlign,.05f)||!ValidatePose(attachment,.05f)||
       Dot(handAlign.position,handAlign.position)>1000000.f||
       Dot(attachment.position,attachment.position)>1000000.f)return false;
    const Basis bone=Compose(handAlign.basis,firingRoot.basis);
    const Vec3 origin=Add(firingRoot.position,Transform(firingRoot.basis,handAlign.position));
    CameraPose result;
    result.basis=Compose(Inverse(handAlign.basis),Compose(attachment.basis,bone));
    result.position=Subtract(Add(origin,Transform(bone,attachment.position)),Transform(result.basis,handAlign.position));
    if(!ValidatePose(result,.05f))return false;
    output=result;return true;
}
inline bool AttachmentWrist(const CameraPose& root,const CameraPose& handAlign,
                            const CameraPose& attachment,CameraPose& wrist) {
    if(!ValidatePose(root,.05f)||!ValidatePose(handAlign,.05f)||!ValidatePose(attachment,.05f)||
       Dot(handAlign.position,handAlign.position)>1000000.f||
       Dot(attachment.position,attachment.position)>1000000.f)return false;
    const auto mounted=Compose(handAlign.basis,root.basis);
    const auto basis=Compose(Inverse(attachment.basis),mounted);
    const auto mount=Add(root.position,Transform(root.basis,handAlign.position));
    const CameraPose recovered{basis,Subtract(mount,Transform(basis,attachment.position))};
    if(!ValidatePose(recovered,.05f))return false;
    wrist=recovered;return true;
}
inline bool MinigunSupport(const CameraPose& root,CameraPose& support) {
    if(!ValidatePose(root,.05f))return false;
    // Steam's stock two-hand pose puts the support wrist here relative to
    // the actual minigun model. The fixed model socket works in either hand.
    constexpr CameraPose socket{{{.29f,.94f,-.19f},{.75f,-.35f,-.56f},{.59f,-.02f,.80f}},
                                {-9.2f,26.35f,-28.3f}};
    const CameraPose world{Compose(socket.basis,root.basis),Add(root.position,Transform(root.basis,socket.position))};
    if(!ValidatePose(world,.05f))return false;
    support=world;return true;
}
// The pipe's authored offset is below its long stem. Align the actual
// shaft at the stock wrist mount, keeping the authored hand position along
// the shaft. The bowl points away from the hand along the original model.
inline bool OpiumPipeGrip(const CameraPose& stockRoot,const CameraPose& stockSocket,CameraPose& held) {
    if(!ValidatePose(stockRoot,.05f)||!ValidatePose(stockSocket,.05f))return false;
    const Basis socket{{0,0,1},{-1,0,0},{0,1,0}};
    const Vec3 stem{.37f,-.74f,stockSocket.position.z};
    const Vec3 mount=Add(stockRoot.position,Transform(stockRoot.basis,stockSocket.position));
    const auto mountBasis=Compose(stockSocket.basis,stockRoot.basis);
    const auto pose=Compose(Inverse(socket),mountBasis);
    const CameraPose corrected{pose,Subtract(mount,Transform(pose,stem))};
    if(!ValidatePose(corrected,.05f))return false;
    held=corrected;return true;
}

// C01-1 PosBox_Hand supplies the original tilt and roll. Rest the handle
// in the tracked palm with the electrodes on the thumb side.
inline constexpr Vec3 StunGunHandle{.0123f,11.75f,-3.21f};
inline constexpr Vec3 StunGunElectrodes[]={{.0065f,24.70f,-.6284f},{.0065f,24.70f,-5.7557f}};
inline bool StunGunGrip(const CameraPose& stockSocket,const CameraPose& wrist,int hand,float units,CameraPose& held){
    constexpr Vec3 originalSocket{2.26f,.7982f,-7.6036f};
    const auto offset=Subtract(stockSocket.position,originalSocket);
    if(hand<0||hand>1||!ValidatePose(stockSocket,.05f)||Dot(offset,offset)>1.f||!ValidatePose(wrist,.05f)||
       !std::isfinite(units)||units<=0.f)return false;
    // The tracked thumbs use opposite wrist Y signs and turn with the wrist.
    const float thumb=hand?1.f:-1.f;
    const Basis grip{wrist.basis.forward,Scale(wrist.basis.right,-thumb),Scale(wrist.basis.up,thumb)};
    const auto basis=Compose(Inverse(stockSocket.basis),grip);
    const auto palm=Add(wrist.position,Transform(wrist.basis,{.078f*units,0,.019f*units}));
    held={basis,Subtract(palm,Transform(basis,StunGunHandle))};
    return true;
}

// FloweBox_01 is a long rigid package. Its stock hand socket puts the
// 96 cm axis through the torso in tracked poses. Rest the underside near
// the back of the box on the palm, with the long axis directed outward.
inline bool FlowerBoxGrip(const CameraPose& wrist,const CameraPose& head,float units,CameraPose& held){
    if(!ValidatePose(wrist,.05f)||!ValidatePose(head,.05f)||!std::isfinite(units)||units<=0.f)return false;
    const Vec3 up{0,1,0};
    auto forward=Subtract(wrist.position,head.position);
    forward.y=0.f;
    if(Dot(forward,forward)<.14f*.14f*units*units){
        forward=head.basis.forward;
        forward.y=0.f;
        if(Dot(forward,forward)<.0144f)forward=Cross(head.basis.right,up);
    }
    auto outward=wrist.basis.right;
    outward.y=0.f;
    const auto unit=[](Vec3 v,Vec3& direction){
        const float length=std::hypot(v.x,v.z);
        if(length<.12f)return false;
        direction=Scale(v,1.f/length);return true;
    };
    if(!unit(forward,forward))return false;
    if(!unit(outward,outward)||Dot(outward,forward)<.36f)outward=forward;
    const Basis basis{outward,up,Cross(up,outward)};
    const auto palm=Add(wrist.position,Scale(wrist.basis.right,.059f*units));
    // The rendered box spans local Z [-48,48]. Holding at -41 leaves
    // only seven centimetres of package behind the palm.
    held={basis,Subtract(palm,Transform(basis,{0,-8.f,-41.f}))};
    return ValidatePose(held,.05f);
}

// The native left/right MCPs mirror about wrist Y, whereas the stock left
// item attachment offsets the gun independently. Use this weapon's own
// PosBox_Hand and the ORIGINAL right wrist bind to derive its fitting right
// socket; mirror only that socket position. Preserve the native left gun
// orientation, actual wrist, finger bones and right weapon without changes.
// No equipped right item or world-space positional calibration is required.
inline bool NormalizeLeftSocket(const CameraPose& renderedRoot,const CameraPose& wrist,
                                const Basis& rightBind,const CameraPose& handAlign,
                                float maximumCorrection,CameraPose& output) {
    if(!ValidatePose(renderedRoot,.05f)||!ValidatePose(wrist,.05f)||!ValidateBasis(rightBind,.05f)||
       !ValidatePose(handAlign,.05f)||!std::isfinite(maximumCorrection)||maximumCorrection<=0.f||
       maximumCorrection>100000.f||Dot(handAlign.position,handAlign.position)>1000000.f)return false;
    const Basis rightSocket=Compose(Inverse(handAlign.basis),Inverse(rightBind));
    const Vec3 rightPosition=Scale(Transform(rightSocket,handAlign.position),-1.f);
    const Vec3 leftPosition{rightPosition.x,-rightPosition.y,rightPosition.z};
    CameraPose result=renderedRoot;
    result.position=Add(wrist.position,Transform(wrist.basis,leftPosition));
    const Vec3 adjustment=Subtract(result.position,renderedRoot.position);
    if(!ValidatePose(result,.05f)||Dot(adjustment,adjustment)>maximumCorrection*maximumCorrection)return false;
    output=result;return true;
}
inline bool Fresh(std::uint32_t now,std::uint32_t tick,std::uint32_t maximumAge=100) {
    // Unsigned subtraction also handles GetTickCount's wrap; future samples
    // are rejected rather than interpreted as freshly tracked data.
    return now-tick<=maximumAge;
}
inline bool ValidTrigger(float value) {return std::isfinite(value)&&value>=0.f&&value<=1.f;}
inline bool TriggerHeld(float value) {return ValidTrigger(value)&&value>=.55f;}
struct StunTrigger {
    std::uint32_t reference=0,tick=0;
    bool armed=false,held=false;

    bool Update(std::uint32_t item,bool valid,float value,std::uint32_t now) {
        if(!item||!valid||!ValidTrigger(value)){*this={};return false;}
        if(reference!=item||now-tick>100)*this={item,now};
        tick=now;
        if(value<=.25f){armed=true;held=false;}
        else if(armed&&TriggerHeld(value))held=true;
        return held;
    }
};
inline bool SharedWeaponRay(std::uintptr_t leftPlayer,std::uintptr_t leftWeapon,
                            std::uintptr_t rightPlayer,std::uintptr_t rightWeapon) {
    return leftPlayer&&leftPlayer==rightPlayer&&leftWeapon&&leftWeapon==rightWeapon;
}
inline bool AimAvailable(std::uint32_t now,std::uint32_t tick,std::uintptr_t currentPlayer,
                         std::uintptr_t publishedPlayer,std::uintptr_t weapon,
                         bool active,bool rawActive,bool rigActive,bool holding) {
    return currentPlayer&&publishedPlayer==currentPlayer&&weapon&&active&&rawActive&&rigActive&&holding&&Fresh(now,tick);
}
inline bool MuzzlePoint(const CameraPose& root,Vec3 alignPosition,Vec3& output) {
    if(!ValidatePose(root,.05f)||!Finite(alignPosition)||Dot(alignPosition,alignPosition)>1000000.f)return false;
    const Vec3 result=Add(root.position,Transform(root.basis,alignPosition));
    if(!Finite(result))return false;
    output=result;return true;
}
inline bool ControllerAim(const CameraPose& wrist,Vec3 muzzle,float range,float maximumDistance,
                          Vec3& output,Vec3* direction=nullptr) {
    if(!ValidatePose(wrist,.05f)||!Finite(muzzle)||!std::isfinite(range)||range<1.f||range>1000000.f||
       !std::isfinite(maximumDistance)||maximumDistance<=0.f||maximumDistance>100000.f)return false;
    const Vec3 offset=Subtract(muzzle,wrist.position);
    if(Dot(offset,offset)>maximumDistance*maximumDistance)return false;
    // NativeHandsMath's wrist +X/finger axis is its matrix's final row.
    // It equals the controller's -Z ray for both hands, including left/right
    // thumb mirroring. CameraPose::basis.forward would point across the grip.
    Vec3 ray=wrist.basis.right;
    const float length=std::sqrt(Dot(ray,ray));
    if(!std::isfinite(length)||length<.9f||length>1.1f)return false;
    ray=Scale(ray,1.f/length);
    const Vec3 result=Add(muzzle,Scale(ray,range));
    if(!Finite(result))return false;
    output=result;if(direction)*direction=ray;return true;
}
template<class Reader> bool WeaponClass(std::uintptr_t item,Reader read) {
    std::uintptr_t info=0,visited[32]{};
    if(!item||!read(item+0xC,info))return false;
    for(unsigned count=0;info&&count<32;++count) {
        for(unsigned i=0;i<count;++i)if(visited[i]==info)return false;
        visited[count]=info;
        std::uint32_t type=0;
        if(!read(info+0x23,type))return false;
        if(type==0x1007D2)return true; // ZItemWeapon, factory 0x47A810.
        if(!read(info+0xC,info))return false;
    }
    return false;
}
template<class Reader,class Resolver>
int OwnedHand(std::uintptr_t player,std::uintptr_t item,std::uintptr_t expectedHandVtable,
              Reader read,Resolver resolve) {
    if(!player||!item)return -1;
    // Prefer the right hand if a two-handed weapon is represented in both
    // slots. Each distinct dual-wield item otherwise selects its own wrist.
    for(int side=1;side>=0;--side) {
        const auto hand=player+(side?0x3AC:0x344);
        std::uintptr_t vtable=0;std::uint32_t bone=0,reference=0;unsigned char active=0;
        if(read(hand,vtable)&&vtable==expectedHandVtable&&read(hand+0x56,bone)&&
           bone==static_cast<unsigned>(side?21:17)&&read(hand+0x55,active)&&active&&
           read(hand+0x51,reference)&&reference&&resolve(reference)==item)return side;
    }
    return -1;
}
enum class AmmoPreservation { NotRequired,Compensate,Invalid };
inline AmmoPreservation PreserveRejectedShot(bool verifiedDebitCaller,bool spendsAmmo,
                                           std::int32_t ammunition,std::int32_t& compensated) {
    if(!verifiedDebitCaller||!spendsAmmo)return AmmoPreservation::NotRequired;
    if(ammunition<0||ammunition>1000000)return AmmoPreservation::Invalid;
    // Native 0x477CC1..0x477CD0 decrements this immediately after FireRound
    // returns, even when our hook cancels projectile creation. A one-round
    // credit at this exact caller therefore preserves, rather than adds ammo.
    compensated=ammunition+1;return AmmoPreservation::Compensate;
}
struct DirectFireState {
    std::uintptr_t player=0,weapon=0;
    bool armed=false,running=false;
};
struct DirectFirePlan {
    std::uintptr_t stopPlayer=0,stopWeapon=0;
    bool start=false;
};
inline DirectFirePlan DirectFireStep(DirectFireState& state,std::uintptr_t player,std::uintptr_t weapon,
                                    bool inputActive,bool pressed,bool poseReady,bool busy) {
    DirectFirePlan plan;
    const auto stop=[&](){if(state.running){plan.stopPlayer=state.player;plan.stopWeapon=state.weapon;}state.running=false;};
    if(state.player!=player||state.weapon!=weapon) {
        stop();state={player,weapon,false,false};
    }
    if(!player||!weapon||!inputActive){stop();state.armed=false;return plan;}
    if(!pressed){stop();state.armed=true;return plan;}
    // Scripted/reload ownership revokes the current press. Fresh neutral is
    // required after that action; it cannot finish into an unintended shot.
    if(busy){stop();state.armed=false;return plan;}
    if(!state.armed)return plan;
    // A valid physical edge can wait for the next native wrist rebuild. A
    // temporary pose miss does not consume it; actual tracking loss above
    // revokes arming and still requires neutral before a new press.
    if(!poseReady){stop();return plan;}
    if(!state.running){state.running=true;plan.start=true;}
    return plan;
}
inline bool SuppressGlobalFireStop(bool exactCaller,bool running,bool gameplay,bool busy,
                                   bool inputFresh,bool pressed) {
    return exactCaller&&running&&gameplay&&!busy&&inputFresh&&pressed;
}
} // namespace NativeWeaponMath

#include "game/camera/native_camera_action.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using namespace NativeCameraAction;
namespace {
unsigned checks=0;
void Check(bool ok,const char* text){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-6f;}
}
int main(){
    Check(Select(1,0,0)==View::FirstPerson,"ordinary FPS retains eye/rig ownership");
    Check(Select(1,1,0,0,0,false,true)==View::FirstPerson,"exact owned NVG single FPS lease retains tracked eyes rather than an observer camera");
    Check(Select(1,1,0,0,0,false,false)==View::NativeAction,"generic single FPS lease without exact active NVG remains authored");
    Check(Select(1,2,0,0,0,false,true)==View::NativeAction,"an additional forced action during NVG preserves native camera ownership");
    Check(Select(1,1,1,0,0,false,true)==View::NativeAction,"NVG never overrides a forced third-person action lease");
    Check(Select(1,1,0,1,0,false,true)==View::NativeAction,"NVG does not steal a keyhole transition");
    Check(Select(1,1,0,0,1,false,true)==View::NativeAction,"NVG does not steal a native dialog view");
    Check(Select(1,1,0,0,0,true,true)==View::NativeAction,"NVG preserves genuine native sniper unpack/pack animations");
    Check(Select(2,1,0,0,0,false,true)==View::NativeAction&&Select(3,1,0,0,0,false,true)==View::NativeAction,
        "NVG ownership cannot admit native non-FPS action modes");
    Check(Select(0,1,0,0,0,false,true)==View::Invalid&&Select(1,-1,0,0,0,false,true)==View::Invalid,
        "NVG cannot admit unknown or corrupt camera modes/stack counts");
    Check(Select(1,0,0,0,0,true)==View::NativeAction,"verified owned sniper assembly overrides ordinary mode1 during its actual sequence");
    Check(Select(0,0,0,0,0,true)==View::Invalid,"assembly cannot admit unknown mode0 cameras");
    Check(Select(1,0,0,0,1)==View::NativeAction,"actual native dialog flag owns observer camera without requiring a forced-mode lease");
    Check(Select(0,0,0,0,1)==View::Invalid&&Select(1,0,0,0,2)==View::Invalid,
        "dialog cannot authorize unknown camera mode or corrupt flag");
    Check(Select(3,0,0)==View::ThirdPerson,"ordinary third-person can still auto-switch once");
    for(unsigned mode:{1u,2u,3u}) {
        Check(Select(mode,1,0)==View::NativeAction,"pushed camera cannot be forced back to FPS");
        Check(Select(mode,0,1)==View::NativeAction,"native forced-third-person lease owns its shot");
    }
    Check(Select(2,0,0)==View::NativeAction,"native non-FPS mode is shown instead of dropped");
    Check(Select(0,0,0,1)==View::NativeAction,"actual keyhole camera mode0 is accepted only with its native active flag");
    Check(Select(0,1,0,0)==View::Invalid&&Select(0,0,1,0)==View::Invalid,
        "unrelated forced/third-person leases cannot authorize an unknown mode0 camera");
    for(unsigned mode:{1u,2u,3u})Check(Select(mode,0,0,1)==View::NativeAction,
        "keyhole entry/exit transition retains native ownership until its flag clears");
    Check(Select(0,0,0,2)==View::Invalid&&Select(1,0,0,2)==View::Invalid,
        "corrupt keyhole flag never broadens camera ownership");
    Check(Select(1,0,0,0)==View::FirstPerson,"native keyhole flag clear restores ordinary eye/rig camera");
    Check(NativePanel(0,1)&&NativePanel(1,1)&&NativePanel(3,1),
        "verified keyhole and its transitions retain the identical native aperture image for both eyes");
    Check(!NativePanel(0,0)&&!NativePanel(1,0)&&!NativePanel(4,1)&&!NativePanel(0,2),
        "ordinary or corrupt cameras cannot request the native keyhole panel");
    for(unsigned bad:{0u,4u,0xffffffffu})Check(Select(bad,0,0)==View::Invalid,"unknown modes cannot authorize fallback frames");
    Check(Select(1,-1,0)==View::Invalid&&Select(1,17,0)==View::Invalid&&Select(1,0,2)==View::Invalid,
        "corrupt native stack/lease cannot authorize fallback");
    CameraPose native;native.position={12,170,-300};CameraPose result;bool offset=true;
    const Vec3 eyes={10,170,0};
    Check(Observer(native,eyes,3,100,.65f,.12f,result,offset)&&!offset&&Near(result.position,native.position),
        "authored third-person origin is preserved, not replaced by skeletal eye anchor");
    native.position=eyes;native.basis={{0,0,1},{0,1,0},{1,0,0}};
    Check(Observer(native,eyes,0,100,.65f,.12f,result,offset)&&!offset&&Near(result.position,native.position),
        "keyhole retains exact authored camera origin and cannot acquire a third-person offset");
    Check(Observer(native,eyes,1,100,.65f,.12f,result,offset)&&offset&&Near(result.position,{10,182,-65}),
        "pushed FPS action gets a short third-person observer position");
    Check(result.basis.forward.z>.7f&&result.basis.forward.y<0&&ValidatePose(result),
        "observer looks toward animated upper body with native FUR handedness");
    Check(DialogEyes(native,eyes,result)&&Near(result.position,eyes),
        "dialog camera uses the animated player eye origin");
    Check(result.basis.forward.z<-.99f&&ValidatePose(result),"dialog camera looks along the actor's forward direction");
    Check(SideObserver(native,eyes,3,100,result,offset)&&offset&&Near(result.position,{90,180,-45}),
        "verified pushed third-person melee action still inside actor gets the same side observer");
    Check(SideObserver(native,eyes,0,100,result,offset)&&!offset&&Near(result.position,native.position),
        "native aperture mode0 cannot acquire a side-observer offset");
    const auto old=result;
    Check(!Observer(native,eyes,1,100,4,.12f,result,offset)&&Near(old.position,result.position),"invalid camera distance cannot mutate output");
    TrackingReference action;Quat rotation;Vec3 displacement;
    const float angle=.8f;const Quat head={0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
    Check(action.Apply(7,10,3,head,{1,1.7f,2},rotation,displacement)&&std::fabs(rotation.w-1)<1e-5f&&Near(displacement,{}),
        "action entry starts in its genuine native view regardless of prior gameplay yaw");
    const Quat turned=Multiply(head,{0,std::sin(.1f),0,std::cos(.1f)});
    Check(action.Apply(7,10,3,turned,{1,1.7f,2},rotation,displacement)&&std::fabs(rotation.y-std::sin(.1f))<1e-5f,
        "HMD free look remains available inside action view");
    Check(action.Apply(7,11,3,turned,{1,1.7f,2},rotation,displacement)&&std::fabs(rotation.w-1)<1e-5f,
        "recenter reanchors only action-local tracking");
    const auto degrees=[](float value){return value*Pi/180.f;};
    float dialogueHeading=0.f;
    constexpr LookAngles looks[]={{22,-16,8},{100,-72,33},{174,50,-25},{-176,50,-25},{-100,-60,0}};
    for(const auto look:looks){
        const auto tilted=DialogRotation(degrees(look.yaw),degrees(look.pitch),degrees(look.roll));
        const auto level=LevelDialogueGaze(tilted,dialogueHeading);
        const auto expected=DialogRotation(degrees(look.yaw),degrees(look.pitch),0.f);
        Check(Near(Rotate(level,{0,0,-1}),Rotate(tilted,{0,0,-1}))&&
              Near(Rotate(level,{0,1,0}),Rotate(expected,{0,1,0})),
              "dialogue keeps the complete headset gaze and removes only its roll");
    }
    const Quat gameplayReference{0,std::sin(.4f),0,std::cos(.4f)};
    const auto entering=Multiply(gameplayReference,DialogRotation(.7f,-.8f,0.f));
    Check(RelativeTrackingPose(entering,{.25f,1.65f,-.4f},gameplayReference,{0,1.7f,0},rotation,displacement)&&
          Near(Rotate(LevelDialogueGaze(rotation,dialogueHeading),{0,0,-1}),Rotate(rotation,{0,0,-1}))&&
          std::hypot(displacement.x,displacement.z)>.4f,
          "dialogue inherits the gameplay headset reference for gaze and room-scale motion");
    action.Reset();Check(!action.valid,"ordinary gameplay releases action-local reference");
    AuthoredEyes stableEyes;
    CameraPose floor{};
    Check(Near(stableEyes.Follow(floor,{0,165,0},100.f,.2f,1000),{0,165,0}),"authored eye filter starts at the actual eye");
    const auto nod=stableEyes.Follow(floor,{5,174,4},100.f,.2f,1016);
    Check(std::fabs(nod.y-165.f)<1.f&&std::fabs(nod.x)<1.f,"the same root with a sudden bone nod keeps its eye steady");
    floor.position.y=85.f;
    Vec3 risen{};
    for(unsigned i=0;i<30;++i)risen=stableEyes.Follow(floor,{0,250,0},100.f,.2f,1032+i*16);
    Check(std::fabs(risen.y-250.f)<1.f,"the eye still travels the actual height of the moving body");
    const auto guarded=KeepAheadOfHead({2,156,-6},{2,164,9},{2,157,0},{0,0,1},100.f);
    Check(Near(guarded,{2,156,6.5f}),"a smoothed eye cannot enter the neck when a climb advances the face");
    Check(Near(KeepAheadOfHead({2,156,10},{2,164,9},{2,157,0},{0,0,1},100.f),{2,156,10}),
          "an eye clear of the neck keeps its original translation");
    Check(Near(KeepAheadOfHead({5,156,3},{9,164,3},{0,157,3},{0,0,1},100.f),{6.5f,156,3}),
          "clearance follows the face when the body looks sideways across a balcony");
    const Vec3 victim{0.f,162.f,10.f};
    const auto clear=KeepClearOfVictim({3.f,168.f,10.f},{0,0,-30},victim,{0,0,1},100.f);
    const auto gap=Subtract(clear,victim);
    Check(clear.z<victim.z&&clear.x==3.f&&clear.y==168.f&&Dot(gap,gap)>=18.99f*18.99f,
          "a paired finisher clears both eyes on the player's side of the victim");
    Check(Near(KeepClearOfVictim({0,161,36},{0,0,-30},victim,{0,0,1},100.f),{0,161,36}),
          "the victim volume does not move an already clear camera");
    const auto hookEyes=HookEyeClearance({0,137,-8},{0,167,0},{0,0,1},100.f);
    Check(hookEyes.y>163.f&&hookEyes.z>7.f,"hook view stays outside 47's face during the animated turn");
    const auto clearChest=ClearHookVictim({0,111,-3},{0,0,-30},{0,161,0},{0,0,0},{0,0,1},100.f);
    Check(clearChest.z<-24.f,"hook view clears the victim's chest as well as the head");
    AuthoredHeading turn;
    CameraPose followed;
    for(unsigned n=0;n<32;++n)
        turn.Follow(followed,{0,0,-1},{0,0,1},2000+n*16,true);
    Check(followed.basis.forward.z<-.95f&&Near(followed.basis.up,{0,1,0}),
          "a scripted 180-degree turn follows the actor while maintaining a level horizon");
    const auto gaze=DialogRotation(.7f,-.58f,0.f);
    Check(action.Apply(8,1,9,gaze,{},rotation,displacement,17,true)&&
          Near(Rotate(rotation,{0,0,-1}),{0,0,-1}),
          "world-action entry starts level even with a tilted headset");
    Check(action.Apply(8,1,9,DialogRotation(.7f,0.f,0.f),{},rotation,displacement,17,true)&&
          Near(Rotate(rotation,{0,0,-1}),{0,0,-1}),
          "world-action view stays level when the physical headset returns to horizontal");
    std::printf("Native action camera: %u checks passed.\n",checks);
}

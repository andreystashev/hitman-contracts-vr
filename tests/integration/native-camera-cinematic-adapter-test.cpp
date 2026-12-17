// Production camera adapter on private objects/image. No game, headset,
// named IPC, real hooks, OS input or process-memory writes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <map>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
namespace Fixture {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
unsigned checks=0,suspends=0,toggles=0,handApplies=0;
bool requested=true,ready=true,trackingEnabled=false,playerVisible=false;
LONG recenter=0;
std::uint64_t counter=1000000;
float rightStick=0,bodyTurn=0;
std::array<float,4> headRotation{{0,0,0,1}};
std::array<float,3> headPosition{};
float leanFraction=1.f;
unsigned leanQueries=0;
bool doorAhead=false;
BOOL WINAPI Counter(LARGE_INTEGER* value){value->QuadPart=static_cast<LONGLONG>(counter);return TRUE;}
BOOL WINAPI Frequency(LARGE_INTEGER* value){value->QuadPart=1000000;return TRUE;}
DWORD Tick(){return 100+static_cast<DWORD>((counter-1000000)/15625)*16;}
HWND Foreground(){return reinterpret_cast<HWND>(1);}
DWORD ForegroundPid(HWND,DWORD* pid){*pid=GetCurrentProcessId();return 1;}
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T bytes,SIZE_T* got){
    const auto i=memory.find(reinterpret_cast<std::uintptr_t>(at));
    if(i==memory.end()||i->second.size()!=bytes){if(got)*got=0;return FALSE;}
    std::memcpy(out,i->second.data(),bytes);if(got)*got=bytes;return TRUE;
}
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void __thiscall Toggle(void*,bool){++toggles;}
void* __thiscall CopyCameraSpace(void* space,const void*){return space;}
std::uintptr_t Stack(){std::uintptr_t at=0;__asm__ __volatile__("movl %%esp,%0":"=r"(at));return at;}
}
#define ReadProcessMemory Fixture::Read
#define QueryPerformanceCounter Fixture::Counter
#define QueryPerformanceFrequency Fixture::Frequency
#define GetTickCount Fixture::Tick
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::ForegroundPid
#include "game/camera/native_camera.cpp"
namespace NativeRig {bool VisualSnapshot(VisualFrame&){return false;}}
#undef ReadProcessMemory
#undef QueryPerformanceCounter
#undef QueryPerformanceFrequency
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
namespace Fixture {
NativeCameraMath::CameraPose handsBase{},handsHead{};
NativeCameraMath::Vec3 handOrigin{};
bool handDialogue=false;
}
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_QueueEnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_ApplyQueued(){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace VRBridge {
bool Requested(){return Fixture::requested;}bool Ready(){return Fixture::ready;}
void SetMovementYaw(float,float turn){Fixture::bodyTurn=turn;}
long RecenterAck(){return Fixture::recenter;}
bool EyeConfig(int eye,float* offset,float* fov){
    if(!Fixture::trackingEnabled)return false;
    offset[0]=eye?.032f:-.032f;offset[1]=offset[2]=0;
    for(unsigned i=0;i<4;++i)fov[i]=1;return true;
}
Tracking HeadPose(){
    Tracking value{};value.valid=Fixture::trackingEnabled;
    std::memcpy(value.orientation,Fixture::headRotation.data(),sizeof(value.orientation));
    std::memcpy(value.position,Fixture::headPosition.data(),sizeof(value.position));
    value.tick=GetTickCount();return value;
}
}
namespace NativeScope {
bool Active(){return false;}bool PanelActive(){return false;}
bool ApplyView(const NativeCameraMath::CameraPose&,NativeCameraMath::CameraPose&,std::uintptr_t){return false;}
void RememberGameplayView(std::uintptr_t,const NativeCameraMath::CameraPose&,const float*,long,DWORD){}
bool ApplyBinocularView(const NativeCameraMath::CameraPose&,NativeCameraMath::CameraPose&,std::uintptr_t){return false;}
}
namespace NativeVisibility {void SetActive(std::uintptr_t,bool active){Fixture::playerVisible=active;}}
namespace NativeReticleTrace {
bool ConstrainHead(std::uintptr_t,Vec3,Vec3,const NativeHeadContact::Volume&,float,float& fraction){
    ++Fixture::leanQueries;fraction=Fixture::leanFraction;return true;
}
SegmentResult TraceItem(std::uintptr_t,std::uintptr_t,Vec3 from,Vec3,Contact& contact,std::uintptr_t){
    if(!Fixture::doorAhead)return SegmentResult::Clear;
    contact.point={from.x,from.y,from.z+12.f};
    return SegmentResult::Hit;
}
}
namespace NativeHands {
bool GetVisualTargets(VisualTargets&){return false;}
bool ReadRightStick(float& value){value=Fixture::rightStick;return true;}
void Suspend(bool){++Fixture::suspends;}
void Apply(std::uintptr_t,const NativeCameraMath::CameraPose& base,const NativeCameraMath::CameraPose& head,
    NativeCameraMath::Quat,std::uint32_t,const NativeCameraMath::Vec3*,std::uint64_t,bool dialogue,const NativeCameraMath::Vec3* origin){
    ++Fixture::handApplies;Fixture::handsBase=base;Fixture::handsHead=head;Fixture::handDialogue=dialogue;
    Fixture::handOrigin=origin?*origin:head.position;
}
}
int main(){
    using namespace Fixture;
    auto* allocation=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    Check(allocation!=nullptr,"private retail-layout image allocated");image=reinterpret_cast<std::uintptr_t>(allocation);
    auto* entry=allocation+kToggleRva;entry[0]=0xE9;
    const auto delta=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(&Fixture::Toggle)-(image+kToggleRva)-5);
    std::memcpy(entry+1,&delta,4);FlushInstructionCache(GetCurrentProcess(),entry,5);
    constexpr std::uintptr_t player=0x10000,source=0x20000,data=0x30000,osd=0x40000,engine=0x50000,db=0x60000,scene=0x70000,component=0x80000,movie=0x90000;
    Put(image+kGameDataRva,data);Put(data+8,player);Put(player,image+kPlayerVtableRva);Put(player+0x1413,3u);
    Put(source,image+0x312608);Put(data+0x18,osd);Put(osd,image+0x3216B8);
    Put(osd+0xB97,std::array<unsigned char,6>{});Put(image+0x3216B8+0x13C,image+0x112EF0);
    Put(osd+0xB69,0u);Put(image+0x393DDC,engine);Put(engine+0xA5,db);Put(db+0x6D39,0u);
    Put(engine+0x1719,scene);Put(scene,image+0x32B110);Put(scene+0xE2,0u);
    Put(player+0x1405,0);Put(player+0x13F4,static_cast<unsigned char>(0));Put(player+0x414,static_cast<unsigned char>(0));
    settings={};installed=true;cinematicVerified=true;keyholeVerified=false;
    std::array<std::uint32_t,80> saved{};saved[2]=source;saved[6]=0xA0000;
    CameraPose original;original.position={123,180,-456};original.basis={{0,0,1},{0,1,0},{1,0,0}};
    const auto nativeStack=reinterpret_cast<std::uintptr_t>(saved.data())+36;
    std::memcpy(reinterpret_cast<void*>(nativeStack+0x18),&original.position,sizeof(original.position));
    std::memcpy(reinterpret_cast<void*>(nativeStack+0x34),&original.basis,sizeof(original.basis));
    const auto unchanged=saved;
    const auto shot=[&](NativeCinematic::Kind kind){
        Put(osd+0xB69,kind==NativeCinematic::Kind::OsdMovie?movie:0u);Put(movie,image+0x32A9F0);
        Put(db+0x6D39,kind==NativeCinematic::Kind::VideoComponent?component:0u);Put(component,image+0x32AA20);Put(component+0x148,movie);
        Put(scene+0xE2,kind==NativeCinematic::Kind::CutSequence?0xB0000u:0u);
        pair.valid=true;referenceValid=true;renderCamera=saved[6];NativeCamera::Frame old;old.cameraApplied=old.projectionApplied=true;SaveFrame(old);
        const auto before=suspends;const auto stack=Stack();
        ContractsCameraApply(saved.data());
        Check(Stack()==stack,"production camera CDECL entry preserves the x86 caller stack");
        Check(NativeCamera::CinematicActive(),"verified native movie/cut-sequence source retains independent camera ownership");
        Check(toggles==0&&handApplies==0&&suspends==before+1,"cinematic mode3 cannot auto-switch to FPS or pose tracked arms");
        Check(!pair.valid&&!referenceValid&&!renderCamera&&!NativeCamera::CurrentFrame().cameraApplied,
            "cinematic entry revokes prior gameplay stereo pair/projection/head reference");
        Check(!std::memcmp(saved.data(),unchanged.data(),sizeof(saved)),"actual camera adapter preserves native authored pose and stack bytes");
        Check(!NativeCamera::ActionViewActive(),"cinematic cannot fall through to tracked third-person action rendering");
    };
    shot(NativeCinematic::Kind::OsdMovie);shot(NativeCinematic::Kind::VideoComponent);shot(NativeCinematic::Kind::CutSequence);
    Put(scene,image+0x32B9A0);shot(NativeCinematic::Kind::CutSequence);Put(scene,image+0x32B110);
    Put(osd+0xB69,0u);Put(db+0x6D39,0u);Put(scene+0xE2,0u);
    Check(!NativeCamera::CinematicActive(),"finished native playback immediately releases cinematic ownership");
    ContractsCameraApply(saved.data());Check(toggles==1,"ordinary non-forced third-person gameplay can still auto-switch after cinematic end");
    Check(cinematicFrames==4,"camera counter records only genuinely owned native cinematic calls");
    Put(scene+0xE2,0xB0000u);cinematicVerified=false;
    Check(!NativeCamera::CinematicActive(),"unverified cinematic ABI cannot seize camera ownership");
    cinematicVerified=true;requested=false;Check(!NativeCamera::CinematicActive(),"disabled VR leaves ordinary game's cinema lifecycle alone");
    requested=true;Put(scene+0xE2,0u);Put(player+0x1413,1u);Put(player+0x1405,0);
    constexpr std::uintptr_t geometry=0xD0000,resources=0x100000,lookup=0x101000;
    constexpr std::uintptr_t cache=0x130000,bones=0x140000,definitions=resources+0x3000;
    Put(player+8,geometry);Put(geometry,original.basis);Put(geometry+0x50,std::uintptr_t(0));
    Put(geometry+0x24,Vec3{100,20,300});Put(geometry+0x68,0x400u);
    Put(engine+0x18AE,std::uintptr_t(0xA1000));Put(std::uintptr_t(0xA1020),resources);
    const auto primitive=[&](std::uint32_t handle){
        Put(resources+handle+0x8C,0x1000u);Put(resources+handle+0x80,0x2000u);Put(resources+handle+0x88,0x3000u);
    };primitive(0x400);
    Put(lookup+0x17,std::uint8_t(5));Put(lookup+0x48,std::uint8_t(6));Put(lookup+0x46,std::uint8_t(7));
    Put(scene+0x9E,std::uintptr_t(0x110000));Put(std::uintptr_t(0x110098),std::uintptr_t(0x120000));
    Put(geometry+0x5A,std::uint16_t(1));Put(std::uintptr_t(0x120004),cache);
    Put(cache+0x38,geometry);Put(cache+0x3F,std::uint8_t(8));Put(cache+0x48,bones);
    std::array<char,20> leftName{},rightName{};
    std::memcpy(leftName.data(),"LEFT_EYE",9);std::memcpy(rightName.data(),"RIGHT_EYE",10);
    Put(definitions+6*0x30+0xC,5u);Put(definitions+7*0x30+0xC,5u);
    Put(definitions+6*0x30+0x1C,leftName);Put(definitions+7*0x30+0x1C,rightName);
    const auto height=[&](float value){
        Put(bones+0x90+5*0x30+0x24,Vec3{0,value,0});
        Put(bones+0x90+6*0x30+0x24,Vec3{-3.2f,value,10});
        Put(bones+0x90+7*0x30+0x24,Vec3{3.2f,value,10});
    };height(166);
    NativeBody::EyeAnchor anchor;
    Check(NativeBody::ReadEyeAnchor(image,player,[](auto at,auto& value){return Read(at,value);},anchor)&&anchor.eyes&&anchor.animated,
        "fixture uses production animated head/eye lookup with verified names, parents and cache ownership");
    trackingEnabled=true;pair={};referenceValid=false;settings.bodyYawFollow=false;settings.renderFovScale=1;
    const auto render=[&](unsigned whichEye,const Basis* nativeBasis=nullptr){
        counter+=7000;saved=unchanged;SaveFrame({});eye=whichEye;
        if(nativeBasis)std::memcpy(reinterpret_cast<void*>(nativeStack+0x34),nativeBasis,sizeof(*nativeBasis));
        const auto before=Stack();ContractsCameraApply(saved.data());
        Check(before==Stack(),"attached camera keeps actual x86 adapter ABI");return NativeCamera::CurrentFrame();
    };
    const auto samePoint=[](Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<.00001f;};
    const auto first=render(0);const auto firstPair=first.pair;
    Check(first.cameraApplied&&!first.actionView&&samePoint(handsHead.position,{100,186,310}),
        "ordinary FPS camera and tracked hand origin are attached to actual animated eye midpoint");
    Check(samePoint(first.eyePose.position,{96.8f,186,310}),"left eye has exact32mm SDK offset outside attached head origin");
    Put(geometry+0x24,Vec3{104,20,308});height(126);
    const auto second=render(1);
    Check(second.cameraApplied&&second.pair==firstPair&&samePoint(handsHead.position,{104,146,318}),
        "running root advance and40cm crouch before second eye move the camera immediately without standing-height or root-lag filter");
    Check(samePoint(second.eyePose.position,{107.2f,146,318}),
        "second eye follows current animated head while retaining coherent sensor pose and exact SDK IPD");
    height(90);const auto ducked=render(0);
    Check(ducked.cameraApplied&&samePoint(handsHead.position,{104,110,318}),
        "full body duck/posture animation cannot leave the viewer floating at the former standing eye height");
    Put(geometry+0x68,0x500u);primitive(0x500);height(158);
    const auto changed=render(1);
    Check(changed.cameraApplied&&samePoint(handsHead.position,{104,178,318}),
        "primitive/disguise change inside a stereo pair rereads the new owned eye anchor immediately");
    const auto before=handsHead.position;render(1);
    Check(samePoint(before,handsHead.position),"duplicate native camera call cannot accumulate root displacement or smoothing drift");
    // A recenter/model-independent user offset remains explicit and small.
    settings.eyeHeightMetres=.02f;render(0);
    Check(samePoint(handsHead.position,{104,180,318}),"explicit configured eye-height offset remains additive to the live eye anchor");
    Check(toggles==1&&handApplies==6,"attached gameplay applies tracked hands without changing native FPS mode");
    const auto beforeLean=leanQueries;
    headPosition[0]=.30f;leanFraction=.4f;
    const auto peekLeft=render(0),peekRight=render(1);
    Check(peekLeft.cameraApplied&&peekLeft.pair==peekRight.pair&&leanQueries==beforeLean+1&&
          samePoint(peekLeft.bodyLean,{12,0,0})&&samePoint(peekRight.bodyLean,peekLeft.bodyLean),
          "both eyes and the torso share a single verified lean result");
    Check(samePoint(peekLeft.headCenter,{116,180,318})&&samePoint(peekRight.headCenter,peekLeft.headCenter)&&
          samePoint(Subtract(peekRight.eyePose.position,peekLeft.eyePose.position),{6.4f,0,0})&&
          samePoint(handOrigin,peekLeft.headCenter),
          "blocked tracking displacement is shared by the eyes and wrist origin with exact stereo separation");
    Put(geometry+0x24,Vec3{107,20,308});
    leanFraction=.2f;
    const auto movedRight=render(1);
    Check(movedRight.pair==peekLeft.pair&&leanQueries==beforeLean+2&&samePoint(movedRight.bodyLean,{6,0,0})&&
          samePoint(movedRight.headCenter,{113,180,318})&&samePoint(handOrigin,movedRight.headCenter),
          "a changed native root invalidates the lean certificate inside a pair without replacing the tracking sample");
    Put(geometry+0x24,Vec3{104,20,308});
    leanFraction=.4f;
    const auto sideQueries=leanQueries;
    for(float depth:{-.24f,.24f}){
        headPosition={0,-.08f,depth};
        const auto nod=render(0);
        Check(samePoint(nod.headCenter,{104,180,318})&&samePoint(nod.bodyLean,{})&&leanQueries==sideQueries,
            "moving physically forward, backward or down keeps the native eye anchor and pose");
        Check(samePoint(handOrigin,nod.headCenter),"eye position and relative controller tracking use the same anatomical origin");
    }
    headPosition={-.20f,0.f,-.16f};
    const auto diagonal=render(0);
    Check(samePoint(diagonal.bodyLean,{-8,0,0})&&samePoint(diagonal.headCenter,{96,180,318})&&leanQueries==sideQueries+1,
        "a diagonal lean uses its sideways component and shares the wall limit");
    ++recenter;
    const auto recentered=render(1);
    Check(recentered.pair!=diagonal.pair&&samePoint(recentered.bodyLean,{})&&
          samePoint(recentered.headCenter,{104,180,318})&&samePoint(handOrigin,recentered.headCenter),
          "recenter resets both tracking origins immediately without reusing the prior pair or wall correction");
    headPosition={};leanFraction=1.f;
    settings.eyeHeightMetres=0;runningBobVerified=heightStanceVerified=true;
    ++recenter;
    Put(player+0x47C,0x20u);Put(player+0xBB6,0u);Put(player+0xBAE,0u);Put(player+0x13F9,std::uint8_t(0));
    height(166);render(0);height(167);Put(geometry+0x24,Vec3{112,20,324});
    const auto softened=render(1);const auto softHead=handsHead.position;
    Check(softened.cameraApplied&&softHead.x==112&&softHead.z==334&&softHead.y<186.5f&&softHead.y>=186.f,
        "production locomotion filter removes the gait sample while world XZ follows the current root");
    Check(samePoint(handsBase.position,handsHead.position)&&std::fabs(softened.eyePose.position.y-softHead.y)<.001f,
        "actual hand base and both camera eyes use the same bounded correction, without avatar or hands detaching");
    height(126);Put(player+0xBB6,1u);render(0);
    Check(samePoint(handsHead.position,{112,146,334})&&!runningBobActive,
        "production requested crouch immediately bypasses running bob and follows full40cm native duck");
    Put(player+0xBB6,0u);height(166);render(1);height(167);render(0);
    Put(geometry+0x68,0x600u);primitive(0x600);height(158);render(1);
    Check(samePoint(handsHead.position,{112,178,334}),"production disguise/primitive change cannot reuse a prior running correction");
    height(159);render(0);Put(player+0x13F9,std::uint8_t(1));height(158.5f);render(1);
    Check(samePoint(handsHead.position,{112,178.5f,334}),"active native dressing/script action bypasses bob even for a small first animation step");
    Put(player+0x13F9,std::uint8_t(0));height(158);render(0);height(159);render(1);
    const float stairStart=handsHead.position.y;
    Put(geometry+0x24,Vec3{112,24,324});render(0);
    Check(handsHead.position.x==112&&handsHead.position.z==334&&
          std::fabs(handsHead.position.y-stairStart-4.f)<.5f,
          "vertical root/stairs travel remains immediate with local gait filtering enabled");
    settings.bodyYawFollow=true;
    const auto sideLook=Multiply({0,-.544639f,0,.838671f},{-.529919f,0,0,.848048f});
    headRotation={sideLook.x,sideLook.y,sideLook.z,sideLook.w};
    const auto shoulder=render(0);
    Check(shoulder.cameraApplied&&std::fabs(bodyYawCommand.load()-1.1519f)<.001f&&shoulder.eyePose.basis.forward.y<-.85f,
          "production camera sends the baseline heading correction at a steep running glance");
    Check(std::fabs(std::fabs(shoulder.headCenter.x-handsBase.position.x)-2.f)<.001f&&
          shoulder.headCenter.y>handOrigin.y+4.f&&samePoint(shoulder.headCenter,handsHead.position)&&
          samePoint(handOrigin,handsBase.position),
          "synthetic clearance changes the view without moving the wrists; the rig receives the actual displayed eye position");
    settings.bodyYawFollow=false;
    const auto entryLook=NativeCameraAction::DialogRotation(.44f,-.43f,0.f);
    headRotation={entryLook.x,entryLook.y,entryLook.z,entryLook.w};
    const auto beforeDialogue=render(0);
    const auto beforeDialogHands=handApplies;
    Put(player+0x1413,3u);Put(player+0x414,std::uint8_t(1));height(165);
    const auto dialog=render(0);
    Check(dialog.cameraApplied&&dialog.actionView&&dialog.firstPersonDialog&&dialog.headCenterValid&&
          samePoint(dialog.headCenter,beforeDialogue.headCenter)&&
          samePoint(dialog.eyePose.basis.forward,beforeDialogue.eyePose.basis.forward),
          "native mode3 conversation starts from the current tracked head position and gaze");
    const auto wide=NativeCameraAction::DialogRotation(NativeCameraAction::Pi,-1.1f,.6f);
    headRotation={wide.x,wide.y,wide.z,wide.w};
    const auto firstTurnedDialog=render(0);
    const auto turnedDialog=render(1);
    Check(turnedDialog.pair==firstTurnedDialog.pair&&samePoint(turnedDialog.eyePose.basis.forward,firstTurnedDialog.eyePose.basis.forward),
          "both eyes use the same conversation tracking sample when looking backwards");
    const auto levelLook=NativeCameraAction::DialogRotation(NativeCameraAction::Pi,-1.1f,0.f);
    CameraPose expectedDialog;
    Check(Compose({worldCamera.dialogueBasis,{}},levelLook,{}, {},settings.unitsPerMetre,expectedDialog)&&
          turnedDialog.firstPersonDialog&&samePoint(turnedDialog.eyePose.basis.forward,expectedDialog.basis.forward)&&
          samePoint(turnedDialog.eyePose.basis.up,expectedDialog.basis.up),
          "native mode3 preserves rear and downward gaze with a level horizon");
    Check(handApplies==beforeDialogHands+3&&handDialogue&&
          samePoint(handsHead.basis.forward,turnedDialog.eyePose.basis.forward)&&
          samePoint(handsBase.basis.forward,worldCamera.dialogueBasis.forward),
          "dialogue publishes tracked hands from the conversation reference while the player looks backwards");
    std::array<unsigned char,0x140> dialogSpace{};
    originalCopy=&CopyCameraSpace;
    const auto* main=reinterpret_cast<const void*>(renderCamera);
    CopyHook(dialogSpace.data(),nullptr,main);
    Check(main&&playerVisible,"dialog leaves the head cut active through the real main camera copy");
    CopyHook(dialogSpace.data(),nullptr,reinterpret_cast<const void*>(renderCamera+4));
    Check(!playerVisible,"dialog can never keep the main-view cut active through an auxiliary camera copy");
    auto unrelated=NativeCamera::CurrentFrame();unrelated.firstPersonDialog=false;SaveFrame(unrelated);
    CopyHook(dialogSpace.data(),nullptr,main);
    Check(!playerVisible,"other authored cameras copy without enabling the head cut");
    headRotation={0,0,0,1};
    Put(player+0x1413,1u);Put(player+0x414,std::uint8_t(0));
    const auto afterDialog=render(1);
    Check(afterDialog.cameraApplied&&!afterDialog.firstPersonDialog&&!handDialogue&&handApplies==beforeDialogHands+4,
          "dialog end immediately restores tracked gameplay hands");
    const auto manager=image+0x387000,clothes=image+0x387040;
    disguiseVerified=true;
    Put(player+0x22D,manager);Put(manager,clothes);Put(clothes+8,player);
    Put(player+0x1413,3u);Put(player+0x13F4,std::uint8_t(1));
    Put(player+0x1370,std::uint8_t(0));
    for(const auto table:{0x32442Cu,0x324454u}){
        Put(clothes,image+table);
        const auto changing=render(0);
        Check(changing.cameraApplied&&!changing.actionView&&changing.headCenterValid&&
              samePoint(changing.headCenter,{112,189,334})&&NativeCamera::DisguiseViewActive(),
              "each owned change-clothes action uses the actual player eyes during its third-person lease");
    }
    Put(clothes+8,player+4);
    Check(!NativeCamera::DisguiseViewActive()&&NativeCamera::ActionViewActive(),
          "a foreign action owner cannot take over the player's first-person camera");
    const auto align=image+0x3870C0;
    Put(manager,0u);Put(player+0x133F,0xA0000u);Put(player+0x1482,align);
    Put(align,image+0x325240);Put(align+0x1C,player);Put(align+0x20,std::uint8_t(1));Put(align+0x5A,player+0x133D);
    const auto beforeSequence=handApplies;
    doorAhead=true;
    const auto lockpick=render(0);
    Check(lockpick.cameraApplied&&lockpick.actionView&&lockpick.firstPersonAction&&lockpick.headCenterValid&&
          samePoint(lockpick.headCenter,{112,189,329.f})&&handApplies==beforeSequence,
          "the lockpick alignment before the queue opens in the animated eyes on the near side of the door");
    Put(manager,clothes);Put(clothes,image+0x324540);Put(clothes+4,0x1000000Fu);Put(clothes+0x10,player);Put(clothes+0x14,0xA0000u);
    Put(player+0x133F,0u);
    const auto lockedLook=NativeCameraAction::DialogRotation(1.4f,-1.2f,.4f);
    headRotation={lockedLook.x,lockedLook.y,lockedLook.z,lockedLook.w};
    const auto lockLook=render(0);
    Check(lockLook.firstPersonAction&&samePoint(lockLook.headCenter,lockpick.headCenter)&&
          lockLook.eyePose.basis.forward.y<-.89f&&lockLook.eyePose.basis.forward.y>-.92f,
          "looking away from the lock respects the neck limit and keeps both eyes on the same side of the door");
    Check(std::fabs(std::remainder(NativeCameraAction::AuthoredHeading::Yaw(lockLook.eyePose.basis.forward)-
          NativeCameraAction::AuthoredHeading::Yaw(lockpick.eyePose.basis.forward),2.f*NativeCameraAction::Pi))>1.24f,
          "while lockpicking the player can look more than seventy degrees to the side");
    CopyHook(dialogSpace.data(),nullptr,main);
    Check(playerVisible,"the authored eye view enables body visibility and head filtering for the main camera");
    CopyHook(dialogSpace.data(),nullptr,reinterpret_cast<const void*>(renderCamera+4));
    Check(!playerVisible,"authored actions preserve the native mirror camera");
    doorAhead=false;
    Put(clothes,image+0x324E10);Put(clothes+4,0x10000020u);Put(clothes+8,player);Put(clothes+0xC,0xA1000u);
    headRotation={0,0,0,1};
    const auto jump=render(0);
    Check(jump.firstPersonAction&&std::fabs(jump.eyePose.basis.forward.y)<.01f,
          "the first balcony frame keeps a level horizon when the user looks level");
    Put(geometry+0x24,Vec3{112,54,400});height(173);
    const auto landing=render(1);
    Check(landing.firstPersonAction&&std::fabs(landing.headCenter.z-410)<8.f&&landing.headCenter.y>203,
          "the camera travels with the body and smooths the active jump's vertical movement");
    for(unsigned i=0;i<63;++i){worldCamera.heading.tick-=16;render(i%2);}
    Check(NativeCamera::CurrentFrame().eyePose.basis.forward.z>.99f,
          "a reversed native bone gaze turns the player's view through the balcony animation");
    Put(clothes,image+0x320000);Put(clothes+4,0x10000040u);
    worldCamera.lastOwned-=650;
    Check(NativeCamera::WorldActionOwnsBody(player)&&render(0).firstPersonAction,
          "the late climb-on phase keeps the body and flinch policy with the tracked balcony camera");
    Put(manager,0u);Put(player+0x1413,0u);Put(player+0x1405,0);
    Check(NativeCamera::WorldActionOwnsBody(player)&&render(0).firstPersonAction,
          "a no-mode frame during the balcony landing keeps the tracked eyes");
    Put(player+0x1413,1u);Put(player+0x13F4,std::uint8_t(0));
    Put(player+0xBAE,0x400u);worldCamera.lastOwned=GetTickCount()-120;
    Check(NativeCamera::WorldActionOwnsBody(player)&&render(1).firstPersonAction,
          "the first normal FPS mode frame still follows the landing pose");
    Put(player+0xBAE,0u);worldCamera.lastOwned=GetTickCount()-500;
    Check(!NativeCamera::WorldActionOwnsBody(player),"ordinary gameplay regains the hands once the balcony handoff finishes");
    balcony={player,ActionScene(),{WorldAction::Balcony,clothes},GetTickCount()-1800,GetTickCount()-500};
    Put(player+0x1413,3u);Put(player+0x1405,1);
    Check(!NativeCamera::AllowsTransitionFrame({})&&render(0).firstPersonAction,
          "the native balcony lifetime prevents raw third-person publication when the queue is already empty");
    balcony={};Put(player+0x1405,0);
    Put(manager,clothes);
    Put(clothes,image+0x324F78);Put(clothes+4,0x10000029u);Put(clothes+0x1C,0xA2000u);
    Put(player+0x1413,1u);Put(player+0x13F4,std::uint8_t(0));
    Check(render(0).firstPersonAction&&handApplies==beforeSequence,"the stock FPS power switch keeps its own arm animation");
    const auto ladder=image+0x388000;
    worldCamera={};
    headRotation={0,0,0,1};
    Put(manager,0u);Put(player+0x148E,ladder);Put(ladder,image+0x325320);Put(ladder+0x48A,player);
    Put(ladder+0x48E,std::uint8_t(1));Put(ladder+0x478,std::uint8_t(0));Put(ladder+0x498,std::uint8_t(0));
    const auto mount=render(0);
    Check(mount.firstPersonAction&&mount.eyePose.basis.forward.z<-.99f,"mounting starts centered on the native ladder");
    const auto down=NativeCameraAction::DialogRotation(.35f,-.8f,0.f);
    headRotation={down.x,down.y,down.z,down.w};
    Put(player+0x1413,3u);Put(ladder+0x478,std::uint8_t(1));height(170);
    const auto climbing=render(0);
    Check(climbing.firstPersonAction&&climbing.eyePose.basis.forward.y<-.70f,
          "the stock ladder camera mode change keeps the player's current limited head turn");
    Put(ladder+0x48E,std::uint8_t(0));Put(ladder+0x478,std::uint8_t(0));Put(ladder+0x498,std::uint8_t(1));
    Check(render(0).firstPersonAction,"the dismount pose still uses the animated eyes after detaching from the rung");
    for(unsigned i=0;i<25;++i){worldCamera.heading.tick-=16;render(i%2);}
    Put(ladder+0x498,std::uint8_t(0));
    Check(render(0).firstPersonAction,"the last native third-person stack frame keeps the completed ladder in first person");
    headRotation={0,0,0,1};
    Put(geometry+0x24,Vec3{112,24,324});height(165);
    Put(player+0x22D,0u);Put(player+0x1413,1u);Put(player+0x13F4,std::uint8_t(0));
    const auto afterLadder=render(0);
    Check(!afterLadder.firstPersonAction&&handApplies==beforeSequence+1&&std::fabs(afterLadder.headCenter.z-334.f)<.01f,
          "leaving the ladder restores controller poses without carrying the climb's horizontal offset");
    worldCamera={};pair={};++recenter;
    settings.bodyYawFollow=true;settings.sameFrameStereo=true;
    render(0);
    const float degrees=NativeCameraAction::Pi/180.f;
    const auto physicalYaw=[&](float angle){
        const float half=angle*degrees*.5f;
        headRotation={0,-std::sin(half),0,std::cos(half)};
    };
    physicalYaw(175.f);render(0);
    Check(Fixture::bodyTurn>0,"the real camera adapter publishes a body turn before reaching the rear view");
    const float turned=3.f*degrees;
    const Basis nativeTurn{{std::sin(turned),0,std::cos(turned)},{0,1,0},{std::cos(turned),0,-std::sin(turned)}};
    Put(geometry,nativeTurn);physicalYaw(190.f);
    const auto rearLeft=render(0,&nativeTurn);
    const float command=Fixture::bodyTurn;
    Check(std::fabs(command-187.f*degrees)<.001f&&samePoint(handsBase.basis.forward,original.basis.forward),
          "the rear head turn continues in its physical direction and the consumed body yaw is removed from hand tracking");
    const auto rearRight=render(1,&nativeTurn);
    Check(rearLeft.pair==rearRight.pair&&std::fabs(Fixture::bodyTurn-command)<.001f&&
          samePoint(rearRight.eyePose.basis.forward,rearLeft.eyePose.basis.forward),
          "the second stereo eye maintains the same corrected rear view and body turn request");
    // Exercise the production projection hook on a deliberately asymmetric
    // Quest frustum. The GPU and direct hand/HUD projection must match the
    // exact same SDK FOV delivered in frame metadata.
    std::array<unsigned char,0x140> projectionSpace{};const float farUnits=30000;
    std::memcpy(projectionSpace.data()+0x100,&farUnits,sizeof(farUnits));
    originalProjection=[](void*,float* output,void*,const std::uint32_t*,bool){std::memset(output,0,16*sizeof(float));output[11]=1;};
    spaces[0]={projectionSpace.data(),generation};NativeCamera::Frame projected{};projected.cameraApplied=true;
    projected.fov[0]=1.510f;projected.fov[1]=1.180f;projected.fov[2]=1.311f;projected.fov[3]=1.406f;
    SaveFrame(projected);float engineMatrix[16]{};ProjectionHook(nullptr,nullptr,engineMatrix,projectionSpace.data(),nullptr,false);
    const auto delivered=NativeCamera::CurrentFrame();
    Check(delivered.projectionApplied&&!std::memcmp(engineMatrix,delivered.projection,sizeof(engineMatrix)),
        "actual projection hook publishes the same matrix that it returns to the renderer");
    const auto ndc=[&](float x,float y){return Vec3{x*engineMatrix[0]+engineMatrix[8],y*engineMatrix[5]+engineMatrix[9],0};};
    Check(std::fabs(ndc(-delivered.fov[0],0).x+1)<.00001f&&std::fabs(ndc(delivered.fov[1],0).x-1)<.00001f,
        "actual asymmetric GPU hook horizontal edges match the compositor metadata");
    Check(std::fabs(ndc(0,delivered.fov[2]).y-1)<.00001f&&std::fabs(ndc(0,-delivered.fov[3]).y+1)<.00001f,
        "actual asymmetric GPU hook vertical edges match the compositor metadata");
    VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual native cinematic/attached camera adapter x86: %u checks passed; no game/input.\n",checks);
}

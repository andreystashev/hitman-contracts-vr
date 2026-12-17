// Actual production adapter, synthetic native references. No game or input.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace Fixture {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
std::map<std::uint32_t,std::uintptr_t> references;
DWORD now=1000,focus=0;
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID output,SIZE_T bytes,SIZE_T* got) {
    const auto address=reinterpret_cast<std::uintptr_t>(at);auto it=memory.upper_bound(address);
    if(it==memory.begin()){if(got)*got=0;return FALSE;}--it;
    const auto offset=address-it->first;
    if(offset>it->second.size()||bytes>it->second.size()-offset){if(got)*got=0;return FALSE;}
    std::memcpy(output,it->second.data()+offset,bytes);if(got)*got=bytes;return TRUE;
}
template<class T>void Put(std::uintptr_t at,const T& value){const auto* data=reinterpret_cast<const unsigned char*>(&value);memory[at]={data,data+sizeof(value)};}
DWORD WINAPI Tick(){return now;}
HWND WINAPI Foreground(){return reinterpret_cast<HWND>(1);}
DWORD WINAPI Focus(HWND,LPDWORD output){if(output)*output=focus;return 1;}
}
#define ReadProcessMemory Fixture::Read
#define GetTickCount Fixture::Tick
#define GetForegroundWindow Fixture::Foreground
#define GetWindowThreadProcessId Fixture::Focus
#include "game/weapons/native_two_hand.cpp"
#undef ReadProcessMemory
#undef GetTickCount
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
namespace Fixture {bool prefersReload=false;}
namespace NativeReload {
bool OwnsGrip(std::uintptr_t,unsigned){return false;}
bool PrefersGrip(std::uintptr_t,std::uintptr_t,unsigned,const NativeCameraMath::CameraPose&){return Fixture::prefersReload;}
}
namespace Fixture {
constexpr std::uintptr_t Player=0x1000,Item=0x3000,Class=0x4000,Type=0x5000,Align=0x6000,Geometry=0x7000,Name=0x8000;
bool ready=true,action=false,cinematic=false;long context=VRIPC::kInputGame;unsigned checks=0;
bool authoredAvailable=true;NativeRig::AuthoredFrame authoredFrame;
std::uintptr_t __thiscall Resolve(void*,std::uint32_t ref){return references.count(ref)?references[ref]:0;}
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void TypeName(const char* name){char text[64]{};std::strncpy(text,name,sizeof(text)-1);Put(Name,text);}
NativeHands::VisualTargets Targets() {
    NativeHands::VisualTargets out;out.player=Player;out.tick=now;out.active[0]=out.active[1]=true;
    out.pose[1].basis={{-1,0,0},{0,1,0},{0,0,1}};out.pose[1].position={10,140,30};
    out.pose[0].basis={{1,0,0},{0,-1,0},{0,0,1}};out.pose[0].position={10,140,60};
    out.grip[0]=.7f;out.trigger[1]=.8f;return out;
}
Hands::TrackingFrame Tracking(float grip) {
    Hands::TrackingFrame out;out.present=out.mounted=true;out.tick=now;
    out.head.tick=now;out.head.positionValid=out.head.orientationValid=true;
    for(auto& h:out.hands){h.inputValid=true;h.pose.tick=now;h.pose.positionValid=h.pose.orientationValid=true;}
    out.hands[0].grip=grip;return out;
}
void Call(float grip,NativeHands::VisualTargets& output){const auto input=Tracking(grip);NativeTwoHand::Constrain(Player,input,output);}
void Capture(){auto target=Targets();Call(0,target);Call(1,target);}
}
namespace NativeCamera {long InputContext(){return Fixture::context;}bool ActionViewActive(){return Fixture::action;}bool CinematicActive(){return Fixture::cinematic;}}
namespace VRBridge {bool Requested(){return true;}bool Ready(){return Fixture::ready;}}
namespace NativeRig {bool AuthoredSnapshot(AuthoredFrame& output){output=Fixture::authoredFrame;return Fixture::authoredAvailable;}}
int main() {
    using namespace Fixture;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"private synthetic image allocated without fixed-address collisions");image=reinterpret_cast<std::uintptr_t>(allocation);
    auto* thunk=reinterpret_cast<unsigned char*>(image+0x299A0);thunk[0]=0xE9;
    const auto displacement=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(&Fixture::Resolve)-reinterpret_cast<std::uintptr_t>(thunk)-5);
    std::memcpy(thunk+1,&displacement,4);FlushInstructionCache(GetCurrentProcess(),thunk,5);
    configured=true;focus=GetCurrentProcessId();
    Put(image+0x393E04,std::uintptr_t(0xA000));Put(std::uintptr_t(0xA008),Player);Put(Player,image+0x323D80);Put(Player+0x1413,std::uint32_t(1));
    Put(image+0x393DDC,std::uintptr_t(0xB000));Put(std::uintptr_t(0xB0A5),std::uintptr_t(0xC000));Put(std::uintptr_t(0xC004),std::uintptr_t(0xD000));
    for(unsigned h=0;h<2;++h){const auto hand=Player+(h?0x3AC:0x344);Put(hand,image+0x319178);Put(hand+0x56,std::uint32_t(h?21:17));
        Put(hand+0x55,std::uint8_t(h?1:0));Put(hand+0x51,std::uint32_t(h?101:0));}
    references={{101,Item},{102,Player},{103,Type},{104,Align},{105,0xE000}};
    Put(Item+0xC,Class);Put(Class+0x23,std::uint32_t(0x1007D2));
    Put(Item+0x50,std::uint32_t(102));Put(Item+0x4C,std::uint32_t(103));Put(Item+0xA0,std::uint32_t(104));
    Put(Item,image+0x318280);Put(image+0x318280+0x238,image+0x76C00);Put(image+0x318280+0x1D8,image+0x73920);
    Put(Type+0x49,std::uint32_t(2));Put(Type+4,Name);TypeName("Rifle_AK47_01");Put(Align+8,Geometry);Put(Geometry,CameraPose{});
    Put(Player+0x22D,std::uintptr_t(0xF000));Put(std::uintptr_t(0xF000),std::uintptr_t(0));Put(Player+0x1409,std::uint8_t(0));
    Put(Item+0xF8,std::uint8_t(0));Put(Item+0xF9,std::uint8_t(0));
    authoredFrame.player=Player;authoredFrame.tick=now;authoredFrame.rightReference=101;
    authoredFrame.wrist[1]=Targets().pose[1];authoredFrame.wrist[0]=Targets().pose[0];
    Check(LongGun(Player)==Item,"actual right-hand ref, owner, firearm class, projectile and long-gun template validate together");
    auto target=Targets();const auto before=target;Call(1,target);
    Check(!NativeTwoHand::Snapshot().active&&!std::memcmp(&target,&before,sizeof(target)),"startup held grip leaves all raw targets unchanged");
    Capture();Check(NativeTwoHand::Snapshot().active&&NativeTwoHand::Snapshot().captures==1,"fresh near left-grip capture reaches the actual production adapter");
    target=Targets();target.pose[0].position.x+=10;const auto rightPosition=target.pose[1].position;
    Call(1,target);
    Check(!std::memcmp(&rightPosition,&target.pose[1].position,sizeof(rightPosition))&&target.pose[1].basis.right.x>.3f,
        "production support rotates the native weapon axis while preserving its right wrist position");
    Check(target.grip[0]==.7f&&target.trigger[1]==.8f&&target.tick==now&&target.active[0]&&target.active[1],"support does not rewrite triggers, grip intent, freshness or tracking flags");
    auto actionListInput=Tracking(0);
    actionListInput.hands[0].buttons=0x200u;
    actionListInput.hands[0].visualGrip=255;
    for(auto& hand:actionListInput.hands)hand.inputValid=false;
    const auto aimBeforeList=target.pose[1].basis.right;
    target=Targets();target.pose[0].position.x+=10;
    authoredAvailable=false;
    NativeTwoHand::Constrain(Player,actionListInput,target);
    Check(target.foregrip&&target.pose[1].basis.right.x>.3f&&!NativeTwoHand::Snapshot().captureReady,
          "held-Y list retains the same rifle grip with only visual controller input");
    target=Targets();target.pose[0].position.x-=12;
    NativeTwoHand::Constrain(Player,actionListInput,target);
    Check(target.foregrip&&Dot(target.pose[1].basis.right,aimBeforeList)>.99999f,
          "moving the menu hand does not jerk the right wrist while Y is held");
    authoredAvailable=true;
    target=Targets();target.pose[0].position.x-=12;Call(1,target);
    Check(target.foregrip&&Dot(target.pose[1].basis.right,aimBeforeList)>.99999f,
          "releasing Y rebases the support hand without snapping the gun");
    target=Targets();target.pose[0].position.x-=5;Call(1,target);
    Check(target.foregrip&&Dot(target.pose[1].basis.right,aimBeforeList)<.999f,
          "after the menu, the support hand steers again from the rebased pose");
    actionListInput.hands[0].visualGrip=0;
    NativeTwoHand::Constrain(Player,actionListInput,target);
    Check(!NativeTwoHand::Snapshot().active&&!NativeTwoHand::Snapshot().armed,
          "releasing support in the list relinquishes the pose without arming a grab");
    actionListInput.hands[0].visualGrip=255;
    NativeTwoHand::Constrain(Player,actionListInput,target);
    Check(!NativeTwoHand::Snapshot().active,"the list cannot capture a new grip while it owns world input");
    authoredAvailable=true;
    target=Targets();Call(0,target);
    Check(NativeTwoHand::Snapshot().supportHand==0&&NativeTwoHand::Snapshot().captureReady,
          "fresh left palm within the authored support zone advertises capture priority");
    prefersReload=true;
    Call(1,target);
    Check(!target.foregrip&&!NativeTwoHand::Snapshot().active,"the physical reload contact wins a fresh Grip over the offered foregrip");
    Call(0,target);
    Check(NativeTwoHand::Snapshot().armed&&!NativeTwoHand::Snapshot().captureReady,
          "releasing Grip at the bolt rearms the hand without offering the foregrip at the bolt");
    prefersReload=false;
    Call(1,target);
    Check(target.foregrip&&NativeTwoHand::Snapshot().active,"the first Grip after moving off the bolt can capture the foregrip");
    prefersReload=true;
    target=Targets();Call(1,target);
    Check(target.foregrip&&NativeTwoHand::Snapshot().active,"a physical reload contact does not interrupt an established foregrip");
    prefersReload=false;
    Capture();
    Put(Item+0xF9,std::uint8_t(1));authoredAvailable=false;target=Targets();Call(1,target);
    Check(NativeTwoHand::Snapshot().active&&NativeTwoHand::Snapshot().authored,
        "shot chamber cycle retains the already held same-weapon socket when the native animation snapshot disappears");
    Call(0,target);Check(!NativeTwoHand::Snapshot().active,"release during a chamber cycle drops foregrip support immediately");
    Call(1,target);Check(!NativeTwoHand::Snapshot().active,"a chamber animation cannot supply a fresh guessed capture socket");
    Put(Item+0xF9,std::uint8_t(0));authoredAvailable=true;Capture();
    focus=GetCurrentProcessId()+1;target=Targets();const auto unfocused=target;Call(1,target);
    Check(!NativeTwoHand::Snapshot().active&&!std::memcmp(&target,&unfocused,sizeof(target)),"focus loss releases support without moving raw controllers");
    focus=GetCurrentProcessId();Call(1,target);Check(!NativeTwoHand::Snapshot().active,"focus resume with held grip requires neutral");
    Capture();context=VRIPC::kInputMenu;Call(1,target);context=VRIPC::kInputGame;
    Check(!NativeTwoHand::Snapshot().active,"native menus release support");
    Capture();cinematic=true;Call(1,target);cinematic=false;
    Check(!NativeTwoHand::Snapshot().active,"native cutscene with an otherwise gameplay mode releases foregrip support");
    Capture();auto stale=Tracking(1);stale.hands[0].pose.tick=now-101;target=Targets();NativeTwoHand::Constrain(Player,stale,target);
    Check(!NativeTwoHand::Snapshot().active,"stale support tracking cannot keep a long-gun latch alive");
    Capture();NativeTwoHand::Suspend();Check(!NativeTwoHand::Snapshot().active&&!NativeTwoHand::Snapshot().armed,"NativeHands suspend clears the latch and neutral arming");
    TypeName("Hardballer_PICKUP");Check(!LongGun(Player),"stock paired hands2 Hardballer is not a long gun");
    TypeName("Smg_SteyrAug_01");Check(LongGun(Player)==Item,"real hands2 SteyrAug remains eligible");
    Put(Type+0x49,std::uint32_t(1));Check(!LongGun(Player),"one-hand firearm stays independent");Put(Type+0x49,std::uint32_t(2));
    Put(Player+0x399,std::uint8_t(1));Put(Player+0x395,std::uint32_t(105));
    Check(!LongGun(Player),"a distinct item held in the left slot forbids support");Put(Player+0x399,std::uint8_t(0));
    Put(Item+0x50,std::uint32_t(105));Check(!LongGun(Player),"foreign-owned long gun cannot control current-player hands");Put(Item+0x50,std::uint32_t(102));
    Put(Item+0xA0,std::uint32_t(999));Check(!LongGun(Player),"invalid projectile align reference excludes tools and corrupt firearms");Put(Item+0xA0,std::uint32_t(104));
    CameraPose socket;Check(Support(Player,Item,101,socket)&&std::fabs(socket.position.x-30)<1e-5f,"actual original native hold supplies weapon-specific foregrip");
    authoredFrame.rightReference=999;Check(!Support(Player,Item,101,socket),"previous weapon's animation cannot supply a replacement gun socket");authoredFrame.rightReference=101;
    authoredFrame.tick=now-101;Check(!Support(Player,Item,101,socket),"expired native authored pose cannot shift a fresh controller");authoredFrame.tick=now;
    Put(std::uintptr_t(0xF000),std::uintptr_t(0xF100));Check(!Support(Player,Item,101,socket),"native draw/reload/scripted action cannot be captured as a support socket");Put(std::uintptr_t(0xF000),std::uintptr_t(0));
    authoredAvailable=false;Capture();Check(!NativeTwoHand::Snapshot().active,"missing native socket disables support without a guessed30cm fallback");authoredAvailable=true;
    Capture();auto optical=Tracking(1);
    const float identityQuat[4]={0,0,0,1};Hands::RotationFromQuat(identityQuat,optical.head.rotation);
    for(auto& hand:optical.hands)Hands::RotationFromQuat(identityQuat,hand.pose.rotation);
    optical.head.position[1]=1.6f;
    optical.hands[1].pose.position[0]=.1f;optical.hands[1].pose.position[1]=1.4f;optical.hands[1].pose.position[2]=-.2f;
    optical.hands[0].pose.position[0]=.1f;optical.hands[0].pose.position[1]=1.4f;optical.hands[0].pose.position[2]=-.5f;
    Put(Player+0x1413,std::uint32_t(3)); // Native owned scope hides the FP rig.
    NativeTwoHand::TickOptical(Player,Item,&optical,true);
    Check(NativeTwoHand::Snapshot().active,"owned optical view retains the foregrip while physical grip stays held");
    float effective[9];Check(NativeTwoHand::ControllerRotation(Player,Item,optical,effective)&&std::fabs(effective[8]-1.f)<1e-5f,
        "native support rotation initially matches the same authored straight rifle axis");
    optical.hands[0].pose.position[0]+=.15f;NativeTwoHand::TickOptical(Player,Item,&optical,true);
    Check(NativeTwoHand::ControllerRotation(Player,Item,optical,effective)&&effective[6]<-.4f&&effective[8]>.8f,
        "moving only the foregrip steers the optical rifle although right-controller rotation is unchanged");
    optical.hands[0].grip=0;NativeTwoHand::TickOptical(Player,Item,&optical,true);
    Check(!NativeTwoHand::Snapshot().active,"physical grip release drops support inside the native optical view");
    Check(NativeTwoHand::ControllerRotation(Player,Item,optical,effective)&&std::fabs(effective[6])<1e-5f&&effective[8]==1.f,
        "released foregrip restores the unchanged one-hand controller rotation");
    NativeTwoHand::TickOptical(Player,Item,&optical,true);Check(!NativeTwoHand::Snapshot().active,"released optical support stays independent until a fresh grip");
    optical.hands[0].grip=0;NativeTwoHand::TickOptical(Player,Item,&optical,true);
    optical.hands[0].grip=1;NativeTwoHand::TickOptical(Player,Item,&optical,true);Check(NativeTwoHand::Snapshot().active,"fresh near grip press can reattach the optical support");
    Check(NativeTwoHand::ControllerRotation(Player,Item,optical,effective)&&std::fabs(effective[6])<1e-5f&&std::fabs(effective[8]-1.f)<1e-5f,
        "off-center grip does not pull the aim away from the target inside the scope");
    optical.hands[0].pose.position[0]+=.10f;
    Check(NativeTwoHand::ControllerRotation(Player,Item,optical,effective)&&effective[6]<-.2f&&effective[8]>.9f,
        "the scope uses the captured baseline to steer from the latest support controller position");
    Put(Player+0x1413,std::uint32_t(1));authoredAvailable=false;target=Targets();Call(1,target);
    Check(NativeTwoHand::Snapshot().active,"returning from the optic preserves its verified same-weapon socket before the native rig publishes again");
    authoredAvailable=true;Put(Player+0x1413,std::uint32_t(3));
    optical.hands[0].pose.positionValid=false;NativeTwoHand::TickOptical(Player,Item,&optical,true);
    Check(!NativeTwoHand::Snapshot().active,"optical tracking loss clears support instead of preserving a stale second hand");
    NativeTwoHand::Suspend();Put(Player+0x1413,std::uint32_t(1));
    Put(Class+0x23,std::uint32_t(0));Put(Class+0xC,Class);Check(!LongGun(Player),"cyclic foreign native class chain is bounded and rejected");
    VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual native two-hand adapter: %u checks passed; no game/input.\n",checks);
}

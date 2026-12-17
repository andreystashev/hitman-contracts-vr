// Production rig hook with native-action ownership reader and private bones.
// No game, runtime, process writes, injected input or real attacks.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "game/character/native_rig_math.hpp"
#include "game/character/native_hands.hpp"
#include "game/weapons/native_melee.hpp"
#include "native-knife-fixture.hpp"
#include "native-hand-action-fixture.hpp"
#include "native-melee-action-fixture.hpp"
namespace Fixture {
std::uintptr_t Player=0x10000;
constexpr std::uintptr_t Image=0x400000,Modifier=0x20000,Geometry=0x30000,
    Engine=0x40000,Render=0x50000,Resources=0x60000,ActionManager=0x70000,Action=0x80000,Item=0x90000,
    StrikeModifier=0xD0000;
constexpr unsigned Primitive=0x400,Count=9;
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
std::array<NativeRigMath::Bone,Count> nativeBones;
NativeRigMath::Bone* currentBones=nullptr;
NativeHands::VisualTargets targets;
bool tracking=true,verifiedTool=true;unsigned checks=0,nativeFinishes=0;
DWORD now=100;
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);
    // Replacing a complete native object also replaces previously patched
    // fields inside it, as a real memory write would.
    for(auto it=memory.upper_bound(at);it!=memory.end()&&it->first<at+sizeof(value);)it=memory.erase(it);
    memory[at]={p,p+sizeof(value)};}
BOOL WINAPI Read(HANDLE,LPCVOID address,LPVOID out,SIZE_T bytes,SIZE_T* got){
    const auto key=reinterpret_cast<std::uintptr_t>(address);
    if(currentBones&&key==reinterpret_cast<std::uintptr_t>(currentBones)&&bytes<=Count*sizeof(*currentBones)){
        std::memcpy(out,currentBones,bytes);if(got)*got=bytes;return TRUE;
    }
    auto it=memory.upper_bound(key);
    if(it==memory.begin()){if(got)*got=0;return FALSE;}--it;const auto offset=key-it->first;
    if(offset>it->second.size()||bytes>it->second.size()-offset){if(got)*got=0;return FALSE;}
    std::memcpy(out,it->second.data()+offset,bytes);if(got)*got=bytes;return TRUE;
}
template<class T>bool Reader(std::uintptr_t at,T& value){SIZE_T got=0;return Read(nullptr,reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);}
void Check(bool okay,const char* label){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
DWORD Tick(){return now;}
}
namespace PhysicalReload { struct MagazineShape; }
#include "game/interaction/native_interactions.hpp"
namespace NativeInteractions {
bool AmmoGrip(std::uintptr_t,unsigned,NativeHandGeometry::AmmoBox&){return false;}
void FollowAmmoGrip(std::uintptr_t,unsigned,const NativeCameraMath::CameraPose&){}
}
namespace NativeHands {
bool GetVisualTargets(VisualTargets& out){if(!Fixture::tracking)return false;out=Fixture::targets;return true;}
}
namespace NativeMelee {
// Tool/constructor verification is exercised by native-melee-adapter-test.
// This adapter uses the same production coherent action reader, not a bool
// "attacking" stub, to drive the real bone-overwriting stage below.
bool AnimationOwnsArms(std::uintptr_t player){
    Animation action;return Fixture::verifiedTool&&CaptureAnimation(Fixture::Image,player,Fixture::Item,
        [](std::uintptr_t at,auto& value){return Fixture::Reader(at,value);},action);
}
}
#define ReadProcessMemory Fixture::Read
#define GetTickCount Fixture::Tick
#include "game/weapons/native_reload.hpp"
namespace NativeReload {MagazineHand SupportGrip(std::uintptr_t,unsigned){return {};}}
#include "game/character/native_rig.cpp"
#undef ReadProcessMemory
#undef GetTickCount
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
void __thiscall Original(void* modifier,NativeRigMath::Bone* bones,std::uint32_t primitive,void* owner){
    if(modifier!=reinterpret_cast<void*>(Modifier)||primitive!=Primitive||owner!=reinterpret_cast<void*>(Player))std::abort();
    ++nativeFinishes;std::memcpy(bones,nativeBones.data(),sizeof(nativeBones));
}
void Pass(std::array<NativeRigMath::Bone,Count>& bones){currentBones=bones.data();
    FinishHook(reinterpret_cast<void*>(Modifier),nullptr,bones.data(),Primitive,reinterpret_cast<void*>(Player));}
void NativeGarrote(){
    // Exact supported EXE machine code from53ACE0 and541050. Run the native
    // constructor itself against private memory: this fixture must reproduce
    // the garrote type08 layout, especially owner+8 and initially-null victim+C,
    // instead of inventing another action with the old finisher's layout.
    const unsigned char swing[]={
        0x8B,0x44,0x24,4,0x56,0x50,0x8B,0xF1,0xE8,0x63,0x63,0,0,
        0x8B,0x4C,0x24,0x0C,0x8B,0x54,0x24,0x14,0x8B,0x44,0x24,0x10,
        0x89,0x4E,8,0x8B,0x4C,0x24,0x18,0x89,0x56,0x10,0x8B,0x54,0x24,0x1C,
        0x89,0x46,0x14,0x33,0xC0,0x89,0x4E,0x18,0x89,0x56,0x1C,
        0x89,0x46,0x20,0x89,0x46,0x24,0x88,0x46,0x30,0x89,0x46,0x0C,
        0xC7,6,0,0x44,0x72,0,0x8B,0xC6,0x5E,0xC2,0x18,0};
    const unsigned char base[]={0x8B,0xC1,0x8B,0x4C,0x24,4,0x89,0x48,4,0xC7,0,0xC0,0x4D,0x72,0,0xC2,4,0};
    auto* code=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x7000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    Check(code!=nullptr,"private native swing constructor fixture allocation");
    // Keep their original relative distance, so the original CALL instruction
    // and native RET18/RET4 conventions execute without a helper replacement.
    std::memcpy(code,swing,sizeof(swing));std::memcpy(code+0x6370,base,sizeof(base));
    FlushInstructionCache(GetCurrentProcess(),code,0x7000);
    using Constructor=void*(__thiscall*)(void*,std::uint32_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uint32_t);
    std::array<unsigned char,0x3D> action;action.fill(0xAA);
    void* result=reinterpret_cast<Constructor>(code)(action.data(),0x10000008,Player,0xB0000,0xB0100,0xB0200,0x767D84);
    Check(result==action.data(),"actual native swing constructor returns its private action object");
    std::uint32_t owner=0,victim=1,kind=0;
    std::memcpy(&owner,action.data()+8,4);std::memcpy(&victim,action.data()+0xC,4);std::memcpy(&kind,action.data()+4,4);
    Check(owner==Player&&!victim&&kind==0x10000008,"native constructor proves ordinary swing owner+8 and null victim+C");
    Put(Action,action);Put(ActionManager,Action);VirtualFree(code,0,MEM_RELEASE);
}
struct NativeStrike {
    unsigned char* code=nullptr;std::array<unsigned char,0x53> state;
    NativeStrike(){
        // Exact ctor chain54C050->549A30->45B600->458080 and begin/stop from
        // the supported binary. Their relative CALLs remain unchanged. Only
        // 54CD10 (external animation-node adjustments) is a private RET stub;
        // native ownership/state writes run unchanged, without game calls.
        const unsigned char modifier[]={0x8B,0x44,0x24,8,0x56,0x57,0x8B,0x7C,0x24,0xC,0x50,0x57,0x8B,0xF1,0xE8,0xCD,0xD9,0xFF,0xFF,0x33,0xC0,0x89,0x7E,0x27,0x89,0x46,0x33,0x89,0x46,0x37,0x89,0x46,0x3B,0x88,0x46,0x20,0x5F,0xC7,6,0xC0,0x53,0x72,0,0x8B,0xC6,0x5E,0xC2,8,0};
        const unsigned char modifierBase[]={0x8B,0x44,0x24,8,0x56,0x57,0x8B,0x7C,0x24,0xC,0x50,0x57,0x8B,0xF1,0xE8,0xBD,0x1B,0xF1,0xFF,0x89,0x7E,0x1C,0x5F,0xC7,6,0xF8,0x51,0x72,0,0x8B,0xC6,0x5E,0xC2,8,0};
        const unsigned char controllerBase[]={0x8B,0x44,0x24,8,0x56,0x8B,0xF1,0x8B,0x4C,0x24,8,0x50,0x51,0x8B,0xCE,0xE8,0x6C,0xCA,0xFF,0xFF,0xC7,6,0xF8,0x5F,0x71,0,0x8B,0xC6,0x5E,0xC2,8,0};
        const unsigned char behaviorBase[]={0x8B,0xC1,0x56,0x8B,0x74,0x24,0xC,0x33,0xD2,0x8D,0x48,0x14,0x89,0x11,0x89,0x70,0x10,0x8D,0x74,0x24,0xC,0x3B,0xCE,0xC7,0,0x50,0x5E,0x71,0,0x89,0x50,0xC,0x5E,0x74,2,0x89,0x11,0x8B,0x4C,0x24,4,0x89,0x50,0x18,0x89,0x48,4,0x89,0x50,8,0xC2,8,0};
        const unsigned char strikeStart[]={0x8B,0x44,0x24,0x10,0x8B,0x54,0x24,4,0x89,0x41,0x23,0x8B,0x44,0x24,8,0x89,0x51,0x2F,0x8B,0x54,0x24,0xC,0x89,0x41,0x2B,0x89,0x51,0x43,0x8D,0x41,0x33,0x8D,0x54,0x24,0x10,0x3B,0xC2,0xC6,0x41,0x20,1,0x74,6,0xC7,0,0,0,0,0,0xC6,0x41,0x22,0,0xE8,0x16,0xA,0,0,0xC2,0x10,0};
        const unsigned char strikeStop[]={0x8B,0x44,0x24,4,0x3B,0x41,0x2F,0x75,4,0xC6,0x41,0x20,0,0xC2,4,0};
        code=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x100000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
        Check(code!=nullptr,"private native strike modifier fixture allocation");
        std::memcpy(code,behaviorBase,sizeof(behaviorBase));std::memcpy(code+0x3580,controllerBase,sizeof(controllerBase));
        std::memcpy(code+0xF19B0,modifierBase,sizeof(modifierBase));std::memcpy(code+0xF3FD0,modifier,sizeof(modifier));
        std::memcpy(code+0xF4240,strikeStart,sizeof(strikeStart));std::memcpy(code+0xF4420,strikeStop,sizeof(strikeStop));code[0xF4C90]=0xC3;
        FlushInstructionCache(GetCurrentProcess(),code,0x100000);state.fill(0xAA);
        using Constructor=void*(__thiscall*)(void*,std::uintptr_t,std::uint32_t);
        Check(reinterpret_cast<Constructor>(code+0xF3FD0)(state.data(),Player,0xB)==state.data(),"actual strike modifier constructor chain returns the owned native modifier");
        Publish();
    }
    ~NativeStrike(){VirtualFree(code,0,MEM_RELEASE);}
    void Publish(){Put(StrikeModifier,state);Put(Player+0xA25,StrikeModifier);}
    void Start(){using Begin=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uint32_t);
        reinterpret_cast<Begin>(code+0xF4240)(state.data(),0xB0100,0xC0000,0x767D84,0);Publish();}
    void Stop(std::uintptr_t clip){using End=void(__thiscall*)(void*,std::uintptr_t);
        reinterpret_cast<End>(code+0xF4420)(state.data(),clip);Publish();}
};
void Setup(){
    image=Image;original=&Original;
    Put(Image+0x393E04,std::uintptr_t(0xA0000));Put(0xA0008,Player);Put(Player,Image+0x323D80);
    Put(Player+0x74,Modifier);Put(Player+8,Geometry);Put(Player+0x1413,1u);Put(Player+0x22D,ActionManager);Put(ActionManager,std::uintptr_t(0));
    const NativeCameraMath::Basis identity{{0,0,1},{0,1,0},{1,0,0}};
    Put(Geometry,identity);Put(Geometry+0x24,NativeCameraMath::Vec3{});Put(Geometry+0x50,std::uintptr_t(0));Put(Geometry+0x68,Primitive);
    Put(Modifier+0xD,Count);Put(Image+0x393DDC,Engine);Put(Engine+0x18AE,Render);Put(Render+0x20,Resources);
    Put(Resources+Primitive+0x88,0x1000u);Put(Resources+Primitive+0x8C,0x2000u);
    std::array<NativeRigFingers::Definition,Count> definitions{};const unsigned parents[Count]={0,0,1,2,0,4,5,0,0};
    for(unsigned i=0;i<Count;++i){definitions[i].parent=parents[i];nativeBones[i].basis=identity;}
    std::strcpy(definitions[3].name,"LEFT_HAND");std::strcpy(definitions[6].name,"RIGHT_HAND");
    std::strcpy(definitions[7].name,"LEFT_EYE");std::strcpy(definitions[8].name,"RIGHT_EYE");Put(Resources+0x1000,definitions);
    std::array<unsigned char,0x60> lookup;lookup.fill(0xFF);lookup[0xF]=1;lookup[0x10]=2;lookup[0x11]=3;lookup[0x13]=4;lookup[0x14]=5;lookup[0x15]=6;lookup[0x48]=7;lookup[0x46]=8;Put(Resources+0x2000,lookup);
    nativeBones[1].position={18.8f,144.05f,1.69f};nativeBones[2].position={21.7f,117.8f,2.1f};nativeBones[3].position={24.9f,92.4f,-2.2f};
    nativeBones[4].position={-18.8f,144.05f,1.69f};nativeBones[5].position={-21.7f,117.8f,2.1f};nativeBones[6].position={-24.9f,92.4f,-2.2f};
    for(unsigned hand=0;hand<2;++hand){const auto at=Player+(hand?0x3AC:0x344);
        Put(at,Image+0x319178);Put(at+0x56,hand?21u:17u);Put(at+0x51,hand?2u:0u);Put(at+0x55,static_cast<unsigned char>(hand?1:0));
        targets.pose[hand]={identity,{hand?-25.f:25.f,130.f,20.f}};targets.active[hand]=true;
    }
    nativeBones[7].position={3.f,166.f,-12.f};nativeBones[8].position={-3.f,166.f,-12.f};
    targets.headPose={identity,{0,166.f,-12.f}};
    targets.tick=now;targets.player=Player;targets.trigger[1]=1.f;
}
}
int main(){using namespace Fixture;NativeKnifeFixture::Replay knife;Fixture::Player=knife.Player();Setup();std::array<NativeRigMath::Bone,Count> bones;
    Pass(bones);NativeRig::VisualFrame visible;NativeRig::AuthoredFrame authored;
    Check(nativeFinishes==1&&std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"idle held knife with held trigger still runs actual controller IK and changes native arm bones");
    Check(NativeRig::VisualSnapshot(visible)&&visible.arm[0].active&&visible.arm[1].active,"idle knife publishes the real tracked wrist frame");
    Check(NativeRig::AuthoredSnapshot(authored),"idle knife produces an authored support snapshot before animation takeover");
    std::array<NativeHeadSkinMath::Matrix,Count> palette{};
    for(unsigned i=0;i<Count;++i) {
        const auto& b=bones[i];
        palette[i]={{b.basis.right.x,b.basis.up.x,b.basis.forward.x,b.position.x,
            b.basis.right.y,b.basis.up.y,b.basis.forward.y,b.position.y,
            b.basis.right.z,b.basis.up.z,b.basis.forward.z,b.position.z}};
    }
    const auto tracked=palette;
    const auto address=reinterpret_cast<std::uintptr_t>(bones.data());
    const auto packed=palette[0];
    Check(NativeRig::ReflectionGeometry()==Geometry&&NativeRig::ApplyReflectionPalette(Fixture::Player,address,Count,palette.data())&&
        !std::memcmp(&palette[0],&packed,sizeof(packed)),"reflection replaces only the player's tracked arm bones");
    const auto position=[](const NativeHeadSkinMath::Matrix& m){return NativeCameraMath::Vec3{m.values[3],m.values[7],m.values[11]};};
    const auto distance=[](NativeCameraMath::Vec3 lhs,NativeCameraMath::Vec3 rhs){return NativeArmMath::Length(NativeCameraMath::Subtract(lhs,rhs));};
    for(unsigned hand=0;hand<2;++hand) {
        const unsigned upper=1+hand*3,lower=upper+1,wrist=upper+2;
        Check(distance(position(palette[upper]),nativeBones[upper].position)<.001f&&
            distance(position(palette[wrist]),targets.pose[hand].position)<.001f,
            "a reflected arm stays connected to the authored shoulder and follows the live wrist");
        Check(std::fabs(distance(position(palette[lower]),position(palette[wrist]))-
            distance(nativeBones[lower].position,nativeBones[wrist].position))<.001f,
            "a reflected arm preserves native forearm length");
    }
    palette=tracked;
    bones[6].position.z+=3.f;
    Check(!NativeRig::ApplyReflectionPalette(Fixture::Player,address,Count,palette.data()),"a reused cumulative buffer with another pose is rejected");
    bones[6].position.z-=3.f;
    now+=101;
    Check(!NativeRig::ApplyReflectionPalette(Fixture::Player,address,Count,palette.data()),"old pose cannot be used after a lifecycle transition");
    now-=101;
    Put(Resources+Primitive+0x80,0x3000u);
    Put(Resources+0x3000,nativeBones);
    const auto originalArms=nativeBones;
    Pass(bones);
    Check(NativeRig::VisualSnapshot(visible),"neutral sleeve snapshot is available");
    const auto restingShoulder=visible.arm[0].shoulder,restingElbow=visible.arm[0].elbow;
    const auto restingWrist=visible.arm[0].wrist;
    const NativeCameraMath::Quat turn{0,0,.34202014f,.93969262f};
    for(unsigned i=1;i<=3;++i){
        auto& bone=nativeBones[i];
        bone.position=NativeCameraMath::Add(bone.position,{3.f,7.f,-12.f});
        bone.basis={NativeCameraMath::Rotate(turn,bone.basis.forward),NativeCameraMath::Rotate(turn,bone.basis.up),
                     NativeCameraMath::Rotate(turn,bone.basis.right)};
    }
    Pass(bones);
    Check(NativeRig::VisualSnapshot(visible)&&
        NativeArmMath::Length(NativeCameraMath::Subtract(visible.arm[0].shoulder,restingShoulder))<.001f&&
        NativeArmMath::Length(NativeCameraMath::Subtract(visible.arm[0].elbow,restingElbow))<.001f&&
        NativeArmMath::Length(NativeCameraMath::Subtract(visible.arm[0].wrist.position,restingWrist.position))<.001f,
        "walking translation and rotation cannot move the same controller pose or rotate its sleeves");
    nativeBones=originalArms;
    Check(knife.Run(Item,[](const auto& nativeAction){Put(Action,nativeAction);Put(ActionManager,Action);}),
        "actual native knife factory52F7D0 executes constructor chain and53EBB0 initialization before queue publication");
    Check(knife.Kind()==0x10000026&&knife.CapturedItem()==Item,
        "native factory itself selects knife26 and initialization captures the real held item at+4B");
    nativeBones[5].position={-40,140,-10};nativeBones[6].position={-20,165,-30};Pass(bones);
    Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),
        "actual knife factory output preserves the native knife wind-up through production FinishBones instead of controller IK");
    Check(!NativeRig::VisualSnapshot(visible)&&!NativeRig::AuthoredSnapshot(authored),
        "native knife action clears stale controller and support snapshots before any native swing is rendered");
    for(unsigned frame=0;frame<4;++frame){
        nativeBones[5].position.x+=5;nativeBones[6].position.z-=8;Pass(bones);
        Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),
            "verified knife action preserves each changing authored hit/recovery pose on subsequent render passes");
    }
    Put(ActionManager,std::uintptr_t(0));Pass(bones);
    Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones))&&NativeRig::VisualSnapshot(visible),
        "actual native knife queue completion restores controller IK immediately");
    const auto appliedBefore=NativeRig::Snapshot().applied[1];
    const auto garroteBefore=NativeRig::Snapshot().nativeMeleePasses;NativeGarrote();
    nativeBones[5].position={-40,140,-10};nativeBones[6].position={-20,165,-30};Pass(bones);
    Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"actual native type08 constructor's wind-up survives the production FinishBones hook without controller IK");
    Check(NativeRig::Snapshot().applied[1]==appliedBefore&&NativeRig::Snapshot().nativeMeleePasses==garroteBefore+1,"garrote bypasses the actual bone solver even with no victim or target-specific finisher");
    Check(!NativeRig::VisualSnapshot(visible)&&!NativeRig::AuthoredSnapshot(authored),"ordinary swing clears both stale tracked wrist and support snapshots");
    // Native action+28 states1/2/3/4 cover release, contact and recovery.
    // A target appears at+C after5302A0; it must not be read as the owner.
    for(unsigned state=1;state<=4;++state){
        Put(Action+0x28,state);Put(Action+0xC,std::uint32_t(0xC0000));
        nativeBones[5].position.x+=3;nativeBones[6].position.y-=6;Pass(bones);
        Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"each original swing/recovery pose remains intact across repeated native bone passes");
    }
    // A real targeted hit completes the queued08 immediately after54C2C0.
    // Its type0B modifier continues authoring arms with an EMPTY action queue.
    Put(ActionManager,std::uintptr_t(0));NativeStrike strike;
    Pass(bones);Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"idle native strike modifier leaves controller IK enabled");
    strike.Start();nativeBones[6].position.y-=12;Pass(bones);
    Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"native54C2C0 handoff preserves actual hit animation after the initiating action is gone");
    Check(!NativeRig::VisualSnapshot(visible)&&!NativeRig::AuthoredSnapshot(authored),"active strike modifier clears tracked wrist caches even with an empty action queue");
    strike.Stop(0xB0104);Pass(bones);
    Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"unrelated animation stop cannot interrupt the owned native strike");
    strike.Stop(0xB0100);Pass(bones);
    Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones))&&NativeRig::VisualSnapshot(visible),"actual54C4A0 matching-clip completion resumes controller IK in the very next pass");
    const auto meleeBefore=NativeRig::Snapshot().nativeMeleePasses;
    Put(ActionManager,Action);Put(Action,Image+0x3244F0);Put(Action+4,0x1000000Du);Put(Action+0xC,Fixture::Player);Put(Action+0x14,Item);
    nativeBones[5].position={-40,140,-10};nativeBones[6].position={-20,165,-30};Pass(bones);
    Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"active owned native attack preserves the complete original wind-up/swing bone array byte for byte");
    Check(NativeRig::Snapshot().nativeMeleePasses==meleeBefore+1,"targeted finisher still bypasses actual bone solving rather than posing stationary controller hands over the animation");
    Check(!NativeRig::VisualSnapshot(visible)&&!NativeRig::AuthoredSnapshot(authored),"native attack clears both stale visual aim and authored support snapshots immediately");
    Put(ActionManager,std::uintptr_t(0));Pass(bones);
    Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones))&&NativeRig::VisualSnapshot(visible),"native action completion resumes tracking in the next bone pass without a release timer");
    Put(ActionManager,Action);Put(Action+0xC,Fixture::Player+4);Pass(bones);
    Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"foreign action does not suppress the actual tracked rig");
    Put(Action+0xC,Fixture::Player);Put(Action,Image+0x324518);Put(Action+4,0x10000011u);Pass(bones);
    Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"explosive activation is not mistaken for a close-combat arm animation");
    Put(Action,Image+0x3244F0);Put(Action+4,0x1000000Du);verifiedTool=false;Pass(bones);
    Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),"unverified held item does not acquire original-animation authority");
    for(const bool chambering:{false,true})for(unsigned side=0;side<2;++side){
        const auto action=NativeHandActionFixture::Make(Fixture::Player,side,chambering);Put(Action,action);Put(ActionManager,Action);
        const auto before=NativeRig::Snapshot();nativeBones[side?6:3].position.y+=11;Pass(bones);
        const unsigned first=side?4:1,otherFirst=side?1:4;
        Check(!std::memcmp(bones.data()+first,nativeBones.data()+first,3*sizeof(NativeRigMath::Bone)),
            "actual native reload/chamber constructor preserves only its owned hand's arm bones before any F8/F9 flag");
        Check(std::memcmp(bones.data()+otherFirst,nativeBones.data()+otherFirst,3*sizeof(NativeRigMath::Bone))&&
            NativeRig::Snapshot().applied[side]==before.applied[side]&&NativeRig::Snapshot().applied[1-side]==before.applied[1-side]+1,
            "the other hand continues using actual controller IK during native reload or chamber animation");
        Check(NativeRig::VisualSnapshot(visible)&&!visible.arm[side].active&&visible.arm[1-side].active&&!NativeRig::AuthoredSnapshot(authored),
            "native animated hand cannot retain a stale tracked wrist ray or two-handed support snapshot");
        Put(ActionManager,std::uintptr_t(0));Pass(bones);
        Check(std::memcmp(bones.data()+first,nativeBones.data()+first,3*sizeof(NativeRigMath::Bone)),
            "native hand-action completion restores that hand's controller pose without a timer");
    }
    Put(Action,NativeHandActionFixture::Make(Fixture::Player,1,false));Put(ActionManager,Action);Put(Action+0xC,std::uint32_t(Fixture::Player+0x344));Pass(bones);
    Check(std::memcmp(bones.data()+4,nativeBones.data()+4,3*sizeof(NativeRigMath::Bone)),"native action type and actual ZIKHAND pointer must agree before tracked arm ownership is yielded");
    for(const unsigned kind:{0xCu,0xDu,0x1000000Au}){
        Put(Fixture::Player+0x344+0x55,std::uint8_t(1));Put(Fixture::Player+0x344+0x51,3u);
        const auto playerAction=NativeHandActionFixture::MakePlayer(Fixture::Player,kind);Put(Action,playerAction);Put(ActionManager,Action);
        Check(NativeReloadState::CaptureHand(Image,Fixture::Player,kind==0xC?0:1,[](auto at,auto& value){return Fixture::Reader(at,value);}),
            "original53B950 ZPlayer constructor proves actual player reload class and owner/hand layout");
        const auto before=NativeRig::Snapshot();Pass(bones);
        const bool dual=kind==0x1000000A;const unsigned side=kind==0xC?0:1,first=side?4:1;
        Check(!std::memcmp(bones.data()+first,nativeBones.data()+first,3*sizeof(NativeRigMath::Bone))&&
              NativeRig::Snapshot().nativeHandAnimationPasses[side]==before.nativeHandAnimationPasses[side]+1,
              "actual player reload leaves native arm bones visible instead of overwriting them with stationary controller IK");
        if(dual){
            Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones))&&!NativeRig::VisualSnapshot(visible)&&!NativeRig::AuthoredSnapshot(authored),
                "native dual reload1000000A owns both actual active arms and cannot retain a tracked gun/support ray");
            Put(Fixture::Player+0x344+0x55,std::uint8_t(0));Pass(bones);
            Check(std::memcmp(bones.data()+1,nativeBones.data()+1,3*sizeof(NativeRigMath::Bone))&&
                !std::memcmp(bones.data()+4,nativeBones.data()+4,3*sizeof(NativeRigMath::Bone)),
                "one-gun first-person1000000A branch does not steal the empty left controller");
        }
        Put(ActionManager,std::uintptr_t(0));Pass(bones);
        Check(std::memcmp(bones.data()+first,nativeBones.data()+first,3*sizeof(NativeRigMath::Bone)),
            "actual player reload completion resumes controller tracking in the next bone pass");
    }
    NativeMeleeActionFixture::Replay stockTools;Fixture::Player=stockTools.Player();verifiedTool=true;
    for(unsigned index=0;index<sizeof(NativeMeleeActionFixture::Entries)/sizeof(NativeMeleeActionFixture::Entries[0]);++index){
        Setup();Pass(bones);const auto before=NativeRig::Snapshot().nativeMeleePasses;
        const auto& entry=NativeMeleeActionFixture::Entries[index];
        Check(stockTools.Run(index,Item,[](const auto& action){Put(Action,action);Put(ActionManager,Action);}),
            "each exact native stock tool factory constructs and initializes its own attack before queue publication");
        std::uint32_t nativeClass=0,nativeKind=0,nativeOwner=0,nativeItem=0;
        Check(Reader(Action,nativeClass)&&Reader(Action+4,nativeKind)&&Reader(Action+8,nativeOwner)&&Reader(Action+0x4B,nativeItem)&&
              nativeClass==entry.table&&nativeKind==entry.kind&&nativeOwner==Fixture::Player&&nativeItem==Item,
              "real factory/constructor/53EBB0 chooses exact tool class, native kind, actor and captured equipped item");
        nativeBones[5].position={-40,140,-10};nativeBones[6].position={-20,165,-30};Pass(bones);
        Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones))&&NativeRig::Snapshot().nativeMeleePasses==before+1,
            "hook shovel poker cue sword syringe tube stun and bolt attacks retain authored arms through production FinishHook");
        Check(!NativeRig::VisualSnapshot(visible)&&!NativeRig::AuthoredSnapshot(authored),
            "every native stock tool action revokes stale controller aiming and support snapshots");
        for(unsigned frame=0;frame<3;++frame){
            nativeBones[5].position.z-=6;nativeBones[6].position.y-=7;Pass(bones);
            Check(!std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),
                "changing native tool wind-up contact and recovery poses survive all subsequent rig passes");
        }
        Put(Action+0x4B,Item+4);Pass(bones);
        Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),
            "a native stock tool action bound to another actual item cannot take controller arm ownership");
        Put(Action+0x4B,Item);Put(Action+8,Fixture::Player+4);Pass(bones);
        Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones)),
            "a foreign native stock tool action cannot take this player's controller arms");
        Put(ActionManager,std::uintptr_t(0));Pass(bones);
        Check(std::memcmp(bones.data(),nativeBones.data(),sizeof(bones))&&NativeRig::VisualSnapshot(visible),
            "each native stock tool action completion resumes tracking immediately without a guessed animation timer");
    }
    std::printf("Actual native rig/melee adapter x86: %u checks passed; no game/input/attacks.\n",checks);
}

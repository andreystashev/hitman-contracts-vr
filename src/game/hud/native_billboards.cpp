#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_billboards.hpp"
#include "native_billboards_math.hpp"
#include "game/camera/native_camera.hpp"
#include <atomic>
#include <cstring>
static_assert(sizeof(void*)==4,"Native billboard leaf requires x86");
extern "C" {void* NativeBillboardsTrampoline=nullptr;std::uintptr_t NativeBillboardsReturn=0;void __cdecl NativeBillboardsFilter(const std::uint32_t*);}
namespace {
using namespace NativeCameraMath;
std::uintptr_t image=0;float units=100.f;bool enabled=false;std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},applied{0},rejected{0},passthrough{0};std::atomic<std::uintptr_t> lastOwner{0},lastCaller{0};
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);}
bool Match(std::uintptr_t rva,const unsigned char* bytes,unsigned n){ return n<=64&&NativeProfile::Match(image,rva,bytes,n); }
bool ColorPass() {
 std::uintptr_t device=0,table=0,get=0;if(!Read(NativeProfile::Address(image,0x3A1BE4),device)||!Read(device,table)||!Read(table+0xCC,get)||!get)return false;
 using GetState=HRESULT(WINAPI*)(void*,DWORD,DWORD*);DWORD mask=0;
 return SUCCEEDED(reinterpret_cast<GetState>(get)(reinterpret_cast<void*>(device),168,&mask))&&(mask&7u)!=0;
}
// The original identity leaf changes EAX=0, EDX=1.f and EFLAGS. Some callers
// retain all other CPU/FPU state. Ordinary calls bypass the helper entirely;
// the one verified material caller preserves the COMPLETE native post-state.
__attribute__((naked)) void IdentityHook(){__asm__ __volatile__(
 "pushfl\n\tpushl %eax\n\tmovl _NativeBillboardsReturn,%eax\n\tcmpl %eax,8(%esp)\n\tpopl %eax\n\tjne 1f\n\tpopfl\n\t"
 "call *_NativeBillboardsTrampoline\n\tpushfl\n\tpushal\n\tmovl %esp,%eax\n\tsubl $544,%esp\n\tandl $-16,%esp\n\tfxsave (%esp)\n\tmovl %eax,512(%esp)\n\tfninit\n\tsubl $12,%esp\n\tpushl %eax\n\tcall _NativeBillboardsFilter\n\taddl $16,%esp\n\tfxrstor (%esp)\n\tmovl 512(%esp),%esp\n\tpopal\n\tpopfl\n\tret\n\t"
 "1: popfl\n\tjmp *_NativeBillboardsTrampoline\n\t");}
}
extern "C" void __cdecl NativeBillboardsFilter(const std::uint32_t* saved){
 ++calls;lastCaller=saved[9];if(!enabled){++passthrough;return;}
 // At5D40C7 ECX is this function's stack+70 temporary basis; the three
 // original material arguments remain at+228/+22C/+230. EBP is primitive.
 const std::uintptr_t target=saved[6],primitive=saved[2];std::uint32_t flags=0;
 std::uintptr_t entry=0,viewAt=0,node=0,cache=0,geometry=0,entity=0,table=0,nameAt=0;
 char name[64]{};
 if(!target||!Read(primitive+0x20,flags)||!(flags&0x10000000u)||!Read(target+0x1B8,entry)||!Read(target+0x1BC,viewAt)||
    !Read(entry+0x18,node)||!Read(node+8,cache)||!Read(cache+0x38,geometry)||!Read(geometry+0x54,entity)||
    !Read(entity,table)||table!=NativeProfile::Address(image,0x315918)||!Read(entity+8,node)||node!=geometry||!Read(entity+4,nameAt)||
    !Read(nameAt,name)||!NativeBillboardsMath::SkyName(name,sizeof(name))){++passthrough;return;}
 lastOwner=entity;
 const auto frame=NativeCamera::CurrentFrame();
 if(!frame.cameraApplied||frame.actionView||frame.eye>1||!frame.pair||!VRBridge::Requested()||!VRBridge::Ready()||
    NativeCamera::MenuActive()||NativeCamera::ActionViewActive()||NativeCamera::PanelActive()){++passthrough;return;}
 CameraPose view,model;std::uintptr_t privateModel=0;
 if(!Read(viewAt,view)||!NativeBillboardsMath::MainView(view,frame.eyePose,units)||!ColorPass()||!Read(entry+0x10,privateModel)||
    !Read(privateModel?privateModel:cache+8,model)||!ValidatePose(model,.05f)){++rejected;return;}
 float offset[3]{},fov[4]{};if(!VRBridge::EyeConfig(frame.eye,offset,fov)){++rejected;return;}
 const Vec3 eyeOffset=MapTracking(frame.eyePose.basis,{offset[0],offset[1],offset[2]});
 const Vec3 center=Subtract(frame.eyePose.position,Scale(eyeOffset,units));Basis next;
 if(!NativeBillboardsMath::Facing(model.position,center,view.basis,next)){++rejected;return;}
 // target is a verified native stack local, never a persistent object/cache.
 std::memcpy(reinterpret_cast<void*>(target),&next,sizeof(next));++applied;
}
namespace NativeBillboards {
bool Install(bool value,Log log,float scale){
 enabled=value;units=scale;image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));NativeBillboardsReturn=NativeProfile::Address(image,0x1D40CC);
 const unsigned char leaf[]={0x33,0xC0,0x89,0x41,0x1C,0x89,0x41,0x20,0xBA,0,0,0x80,0x3F,0x89,0x51,0x18};
 const unsigned char caller[]={0xF7,0x45,0x20,0,0,0,0x10,0x74,9,0x8D,0x4C,0x24,0x70,0xE8,0x44,0xA2,4,0};
 const unsigned char material[]={0x81,0xEC,0x14,2,0,0,0x8B,0x41,0x0C};
 const unsigned char modelSelect[]={0x8B,0x51,0x18,0x8B,0x5A,8,0x89,0x44,0x24,0x20,0x8B,0x41,0x10,0x83,0xC3,8};
 if(!value)return true;
 if(!std::isfinite(scale)||scale<=0||scale>10000||!Match(0x21E310,leaf,sizeof(leaf))||!Match(0x1D40BA,caller,sizeof(caller))||
    !Match(0x1D3CF0,material,sizeof(material))||!Match(0x1D3D9A,modelSelect,sizeof(modelSelect))){if(log)log("Native Moon/Cloud billboard signatures differ; transforms unchanged.");return false;}
 auto* at=reinterpret_cast<void*>(NativeProfile::Address(image,0x21E310));
 if(MH_CreateHook(at,reinterpret_cast<void*>(&IdentityHook),&NativeBillboardsTrampoline)!=MH_OK)return false;
 if(MH_EnableHook(at)!=MH_OK){MH_RemoveHook(at);return false;}
 installed=true;if(log)log("Native Moon/Cloud private billboard basis faces eye location; authored sky spheres and world transforms preserved.");return true;
}
Stats Snapshot(){Stats s;s.installed=installed;s.enabled=enabled;s.calls=calls;s.applied=applied;s.rejected=rejected;s.passthrough=passthrough;s.lastOwner=lastOwner;s.lastCaller=lastCaller;return s;}
}

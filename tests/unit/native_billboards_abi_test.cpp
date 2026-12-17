// Actual production leaf thunk + candidate/view/pass regression. No game/input.
#include "game/hud/native_billboards.cpp"
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <initializer_list>
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace {NativeCamera::Frame fakeFrame;unsigned frameReads=0;bool menu=false,action=false,panel=false,ready=true;DWORD mask=7;HRESULT WINAPI GetState(void*,DWORD state,DWORD* output){if(state!=168)return E_FAIL;*output=mask;return S_OK;}}
namespace NativeCamera {
Frame CurrentFrame(){++frameReads;__asm__ __volatile__("fninit\n\tfld1\n\tpxor %%xmm0,%%xmm0\n\tpxor %%xmm1,%%xmm1\n\tpxor %%xmm2,%%xmm2\n\tpxor %%xmm3,%%xmm3\n\tpxor %%xmm4,%%xmm4\n\tpxor %%xmm5,%%xmm5\n\tpxor %%xmm6,%%xmm6\n\tpxor %%xmm7,%%xmm7\n\t":::"xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7");return fakeFrame;}
bool MenuActive(){return menu;}bool ActionViewActive(){return action;}bool PanelActive(){return panel;}
}
namespace VRBridge {bool Requested(){return ready;}bool Ready(){return ready;}bool EyeConfig(int eye,float* offset,float*){offset[0]=eye?.0315f:-.0315f;offset[1]=offset[2]=0;return true;}}
struct alignas(16) AbiState {std::uint32_t registers[9]{};std::uint8_t padding[12]{};alignas(16) std::uint8_t fx[512]{};};
static_assert(offsetof(AbiState,fx)==48,"aligned native FXSAVE");
extern "C" {
AbiState* BillboardAbiOutput=nullptr;void* BillboardAbiFunction=nullptr;std::uint32_t BillboardAbiCalls=0;void* BillboardAbiBasis=nullptr;void* BillboardAbiPrimitive=nullptr;
std::uint16_t BillboardAbiControl=0x077F;
alignas(16) std::uint32_t BillboardAbiPattern[32]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
void BillboardAbiReturnSite();
__attribute__((naked)) void BillboardAbiOriginal(){__asm__ __volatile__(
 "incl _BillboardAbiCalls\n\txorl %eax,%eax\n\tmovl %eax,28(%ecx)\n\tmovl %eax,32(%ecx)\n\tmovl $0x3F800000,%edx\n\tmovl %edx,24(%ecx)\n\tmovl %eax,12(%ecx)\n\tmovl %edx,16(%ecx)\n\tmovl %eax,20(%ecx)\n\tmovl %eax,(%ecx)\n\tmovl %eax,4(%ecx)\n\tmovl %edx,8(%ecx)\n\tret\n\t");}
__attribute__((naked)) void BillboardAbiRun(){__asm__ __volatile__(
 "pushfl\n\tpushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\tfninit\n\tfldpi\n\tfldcw _BillboardAbiControl\n\t"
 "movups _BillboardAbiPattern,%xmm0\n\tmovups _BillboardAbiPattern+16,%xmm1\n\tmovups _BillboardAbiPattern+32,%xmm2\n\tmovups _BillboardAbiPattern+48,%xmm3\n\tmovups _BillboardAbiPattern+64,%xmm4\n\tmovups _BillboardAbiPattern+80,%xmm5\n\tmovups _BillboardAbiPattern+96,%xmm6\n\tmovups _BillboardAbiPattern+112,%xmm7\n\t"
 "movl $0x11223344,%eax\n\tmovl _BillboardAbiBasis,%ecx\n\tmovl $0x22334455,%edx\n\tmovl $0x33445566,%ebx\n\tmovl _BillboardAbiPrimitive,%ebp\n\tmovl $0x66778899,%esi\n\tmovl $0x778899AA,%edi\n\tcall *_BillboardAbiFunction\n\t.globl _BillboardAbiReturnSite\n\t_BillboardAbiReturnSite:\n\t"
 "pushfl\n\tpushal\n\tmovl %esp,%esi\n\tmovl _BillboardAbiOutput,%edi\n\tmovl $9,%ecx\n\trep movsl\n\tmovl _BillboardAbiOutput,%eax\n\tfxsave 48(%eax)\n\taddl $36,%esp\n\tfninit\n\tpopl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tpopfl\n\tret\n\t");}
}
namespace {unsigned checks=0;void Check(bool yes,const char* message){++checks;if(!yes){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}template<class T>void Put(void* base,unsigned at,const T& value){std::memcpy(static_cast<unsigned char*>(base)+at,&value,sizeof(value));}}
int main(){
 using namespace NativeCameraMath;
 auto* allocation=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x400000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));Check(allocation!=nullptr,"isolated synthetic image allocated without fixed game addresses");image=reinterpret_cast<std::uintptr_t>(allocation);enabled=true;units=100;
 unsigned char target[0x200]{},entry[48]{},node[32]{},cache[96]{},geometry[128]{},entity[32]{},primitive[128]{},device[8]{},table[0xD0]{};char name[64]="Moon";
 const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
 CameraPose model;model.basis={{0,0,1},{0,1,0},{1,0,0}};model.position={12811,28000,13600};CameraPose view;view.basis=model.basis;view.position={0,-166,0};
 fakeFrame.cameraApplied=true;fakeFrame.pair=3;fakeFrame.eyePose.basis=model.basis;fakeFrame.eyePose.position={0,166,0};
 Put(target,0x1B8,ptr(entry));Put(target,0x1BC,ptr(&view));Put(entry,0x18,ptr(node));Put(node,8,ptr(cache));Put(cache,8,model);Put(cache,0x38,ptr(geometry));Put(geometry,0x54,ptr(entity));Put(entity,0,image+0x315918);Put(entity,4,ptr(name));Put(entity,8,ptr(geometry));Put(primitive,0x20,std::uint32_t(0x30540010));Put(device,0,ptr(table));Put(table,0xCC,reinterpret_cast<std::uintptr_t>(&GetState));Put(allocation,0x3A1BE4,ptr(device));
 BillboardAbiBasis=target;BillboardAbiPrimitive=primitive;NativeBillboardsTrampoline=reinterpret_cast<void*>(&BillboardAbiOriginal);
 const auto originalModel=model;const auto originalView=view;
 for(bool selected:{false,true}){
  NativeBillboardsReturn=selected?reinterpret_cast<std::uintptr_t>(&BillboardAbiReturnSite):0;AbiState expected,actual;
  BillboardAbiFunction=reinterpret_cast<void*>(&BillboardAbiOriginal);BillboardAbiOutput=&expected;BillboardAbiRun();
  const auto before=BillboardAbiCalls;BillboardAbiFunction=reinterpret_cast<void*>(&IdentityHook);BillboardAbiOutput=&actual;BillboardAbiRun();
  Check(BillboardAbiCalls==before+1,"original identity runs exactly once for known and foreign callers");Check(actual.registers[7]==0&&actual.registers[5]==0x3F800000,"native EAX and EDX leaf side effects exact");
  Check(!std::memcmp(actual.registers,expected.registers,sizeof(expected.registers)),"all native GPR/flags and stack restored exactly");Check(!std::memcmp(actual.fx,expected.fx,sizeof(expected.fx)),"x87 control/stack and XMM0..7 preserved across real clobbering C++ filter");
 }
 Check(calls==1&&applied==1&&frameReads==1,"only verified billboard caller enters filter and updates private basis");
 Check(!std::memcmp(cache+8,&originalModel,sizeof(model))&&!std::memcmp(&view,&originalView,sizeof(view)),"persistent original model and view poses untouched");
 Check(target[36]==0&&target[40]==0&&target[44]==0,"private transformed position bytes untouched");
 std::uint32_t saved[10]{};saved[2]=std::uint32_t(ptr(primitive));saved[6]=std::uint32_t(ptr(target));saved[9]=std::uint32_t(NativeBillboardsReturn);
 auto Reject=[&](const char* message){const auto before=applied.load();NativeBillboardsFilter(saved);Check(applied==before,message);};
 menu=true;Reject("menus preserve native billboards");menu=false;action=true;Reject("authored action camera preserves native billboards");action=false;panel=true;Reject("scope and keyhole mono panels preserve native billboards");panel=false;
 mask=8;Reject("native alpha-only shadow pass remains untouched");mask=0;Reject("depth-only pass remains untouched");mask=7;
 view.position.x+=20;Reject("mirror/auxiliary view position rejected");view=originalView;
 std::strcpy(name,"Rain");const auto reads=frameReads;Reject("rain and particle geometry untouched");Check(frameReads==reads,"non-sky reset exits before frame/D3D reads");std::strcpy(name,"Moon");
 Put(primitive,0x20,std::uint32_t(0x540010));Reject("authored sky primitive without reset flag untouched");Put(primitive,0x20,std::uint32_t(0x30540010));
 Put(entity,8,std::uintptr_t(0));Reject("stale geometry owner rejected");Put(entity,8,ptr(geometry));
 ready=false;Reject("host loss preserves original native basis");ready=true;fakeFrame.actionView=true;Reject("stale gameplay frame cannot override action scene");fakeFrame.actionView=false;
 const auto before=applied.load();NativeBillboardsFilter(saved);Check(applied==before+1,"normal main RGB view resumes after transient guards");
 VirtualFree(allocation,0,MEM_RELEASE);std::printf("Native billboard actual x86 ABI/adapter: %u checks passed.\n",checks);
}

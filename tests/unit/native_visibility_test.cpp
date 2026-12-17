// Actual production WantHideHook and ActiveForDraw, isolated from the game.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <map>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace Fixture {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
template<class T>void Put(std::uintptr_t at,T value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(T)};}
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T size,SIZE_T* got){const auto i=memory.find(reinterpret_cast<std::uintptr_t>(at));if(i==memory.end()||i->second.size()!=size){if(got)*got=0;return FALSE;}std::memcpy(out,i->second.data(),size);if(got)*got=size;return TRUE;}
}
#define ReadProcessMemory Fixture::Read
#include "game/interaction/native_visibility.cpp"
#undef ReadProcessMemory
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
constexpr std::uintptr_t Player=0x10000,Geometry=0x20000,Data=0x30000;
bool action=false,assembly=false,panel=false,cinematic=false,vr=true,originalResult=false;unsigned checks=0,originalCalls=0;
bool dialog=false,worldAction=false;
long context=VRIPC::kInputGame;
void Check(bool ok,const char* label){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
bool __attribute__((thiscall)) Original(void*,std::uint32_t){++originalCalls;return originalResult;}
}
namespace NativeCamera {bool ActionViewActive(){return Fixture::action;}bool AssemblyViewActive(){return Fixture::assembly;}bool PanelActive(){return Fixture::panel;}bool CinematicActive(){return Fixture::cinematic;}long InputContext(){return Fixture::context;}bool MenuActive(){return Fixture::context!=VRIPC::kInputGame;}}
NativeCamera::Frame NativeCamera::CurrentFrame(){Frame frame;frame.cameraApplied=frame.firstPersonDialog=Fixture::dialog;return frame;}
bool NativeCamera::DisguiseViewActive(){return false;}
bool NativeCamera::WorldActionOwnsBody(std::uintptr_t owner){return Fixture::worldAction&&owner==Fixture::Player;}
namespace VRBridge {bool Requested(){return Fixture::vr;}bool Ready(){return Fixture::vr;}}
int main(){
    using namespace Fixture;
    // Do not derive the synthetic image from a function in this executable:
    // Windows may map an ASLR-enabled x86 test below the native caller RVA.
    // Reserve a private high page instead, then execute the SAME stdcall-to-
    // fastcall wrapper so WantHideHook observes a real matching return address.
    unsigned char* callerCode=nullptr;
    for(std::uintptr_t at=0x10000000;at<0x70000000&&!callerCode;at+=0x10000)
        callerCode=static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(at),4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(callerCode!=nullptr,"private caller page is above every synthetic image RVA");
    unsigned char wrapper[]={
        0xFF,0x74,0x24,0x08, // push [esp+8]: four-byte flags slot
        0x8B,0x4C,0x24,0x08, // mov ecx,[esp+8]: object after that push
        0x31,0xD2,           // xor edx,edx: unused fastcall argument
        0xB8,0,0,0,0,       // mov eax,WantHideHook
        0xFF,0xD0,          // call eax: callee RET4 consumes flags
        0xC2,0x08,0x00};    // stdcall RET8 consumes wrapper arguments
    const auto target=reinterpret_cast<std::uintptr_t>(&WantHideHook);
    std::memcpy(wrapper+11,&target,sizeof(target));std::memcpy(callerCode,wrapper,sizeof(wrapper));
    DWORD oldProtect=0;
    Check(VirtualProtect(callerCode,4096,PAGE_EXECUTE_READ,&oldProtect)!=FALSE&&
        FlushInstructionCache(GetCurrentProcess(),callerCode,sizeof(wrapper))!=FALSE,"private caller code is executable and flushed");
    const auto callerReturn=reinterpret_cast<std::uintptr_t>(callerCode+17);
    const auto invoke=reinterpret_cast<bool(__stdcall*)(void*,std::uint32_t)>(callerCode);
    originalWantHide=&Original;
    installed=true;enabled=true;showBody=true;
    const auto setup=[&](std::uintptr_t caller){image=callerReturn-NativeProfile::Address(0,caller);
        memory.clear();Put(NativeProfile::Address(image,kGameDataRva),Data);Put(Data+8,Player);Put(Player,NativeProfile::Address(image,kPlayerVtableRva));Put(Player+8,Geometry);Put(Player+0x1413,1u);
        activePlayer=Player;activeGeometry=Geometry;activeThread=GetCurrentThreadId();activeTick=GetTickCount();};
    const auto call=[&](unsigned flags){return invoke(reinterpret_cast<void*>(Player),flags);};
    setup(kPrimitiveCallerRva);Check(!call(1)&&call(0),"ordinary main VR view shows original world body and hides obsolete FPS variant");
    Check(lastCaller.load()==callerReturn&&NativeProfile::Address(image,kPrimitiveCallerRva)==callerReturn,
        "production hook observes the exact executable private caller without address overflow");
    Check(NativeVisibility::ActiveForDraw(Player),"ordinary main view can privately remove its own head");
    action=true;assembly=true;activeTick=0;activePlayer=0;
    const auto before=originalCalls;
    Check(!call(1)&&call(0)&&originalCalls==before,"exact mode1 sniper observer keeps world body after IK/main-head scope suspension");
    Check(!NativeVisibility::ActiveForDraw(Player),"assembly observer never cuts its original animated head");
    assembly=false;originalResult=true;Check(call(1)&&originalCalls==before+1,"unrelated native action retains exact original visibility result");
    assembly=true;panel=true;Check(call(1)&&originalCalls==before+2,"native scope/keyhole/binocular panel keeps original policy even during assembly");panel=false;
    setup(kCachedPrimitiveCallerRva);Check(!call(1)&&call(0),"exact assembly also builds cached world primitive list without FPS variant");
    assembly=false;worldAction=true;Put(Player+0x1413,3u);activeTick=0;
    Check(!call(1)&&call(0),"the native lever or traversal body is cached before the tracked camera has submitted a frame");
    worldAction=false;assembly=true;
    setup(0x2DEDA9);const auto beforeMirror=originalCalls;Check(call(1)&&originalCalls==beforeMirror+1,
        "separate mirror caller cannot inherit assembly main-view visibility override");
    setup(kPrimitiveCallerRva);vr=false;Check(call(1),"host/tracking disconnect retains native visibility");vr=true;
    Put(Player+0x1413,3u);Check(call(1),"native third-person actions keep complete native policy rather than mode1 exception");
    dialog=true;assembly=false;Check(!call(1)&&call(0)&&NativeVisibility::ActiveForDraw(Player),
        "verified first-person dialog shows the original body without drawing its head across the view");
    dialog=false;assembly=true;
    Put(Player+0x1413,1u);Put(Data+8,std::uintptr_t(Player+4));Check(call(1),"foreign actor cannot inherit assembly body policy");
    // No renderer, device or GL state exists in this fixture. The exact CPU
    // consumer used by the GL manager must restore the native world primitive
    // on both independently mapped executable profiles, including the cached
    // list built before a main draw has acquired its current-thread lease.
    for(const auto profile:{ContractsProfile::Id::Legacy174,ContractsProfile::Id::Steam175}){
        Check(NativeProfile::Select(profile),"supported executable profile selected for shared GL/D3D visibility");
        action=assembly=panel=false;context=VRIPC::kInputGame;vr=true;originalResult=true;
        setup(kPrimitiveCallerRva);const auto oldCalls=originalCalls;
        Check(!call(1)&&call(0)&&originalCalls==oldCalls,"shared primitive caller shows world body and suppresses obsolete FPS primitive without a D3D device");
        setup(kCachedPrimitiveCallerRva);activeTick=0;activePlayer=0;
        Check(!call(1)&&call(0),"shared cached-list caller restores full body even before render-thread activation");
        cinematic=true;const auto cinematicCalls=originalCalls;
        Check(call(1)&&originalCalls==cinematicCalls+1,"native cut sequence retains authored cached visibility even while OSD context remains gameplay");
        cinematic=false;
        setup(kPrimitiveCallerRva);cinematic=true;
        Check(!NativeVisibility::ActiveForDraw(Player),"native cinematic cannot inherit the previous live player head-mask lease");
        cinematic=false;setup(kCachedPrimitiveCallerRva);activeTick=0;activePlayer=0;
        context=VRIPC::kInputMenu;const auto menuCalls=originalCalls;
        Check(call(1)&&originalCalls==menuCalls+1,"menu cannot inherit the cached-list world-body override");
    }
    const auto tieHook=reinterpret_cast<std::uintptr_t>(&WantTieHideHook);
    Check(VirtualProtect(callerCode,4096,PAGE_EXECUTE_READWRITE,&oldProtect)!=FALSE,"tie test can rebind the native caller");
    std::memcpy(callerCode+11,&tieHook,sizeof(tieHook));FlushInstructionCache(GetCurrentProcess(),callerCode,sizeof(wrapper));
    setup(kCachedPrimitiveCallerRva);context=VRIPC::kInputGame;
    originalTieHide=&Original;
    constexpr std::uintptr_t tie=0x40000,outfit=0x50000,name=0x51000;
    Put(Player+0x1355,tie);Put(Player+0x1351,outfit);Put(outfit+4,name);
    Put(name,std::array<char,8>{'H','i','t','m','a','n','2','\0'});
    Check(!invoke(reinterpret_cast<void*>(tie),1)&&tieShown==1,"original suit uses the separate native animated tie");
    Check(invoke(reinterpret_cast<void*>(tie+4),1),"foreign tie keeps native visibility");
    Put(name,std::array<char,8>{'D','i','s','g','u','i','s','e'});
    Check(invoke(reinterpret_cast<void*>(tie),1),"the original tie remains hidden with a disguise");
    NativeProfile::Select(ContractsProfile::Id::Legacy174);
    Check(VirtualFree(callerCode,0,MEM_RELEASE)!=FALSE,"private caller page is released");
    std::printf("Actual native body visibility policy: %u checks passed; no game/input.\n",checks);
}

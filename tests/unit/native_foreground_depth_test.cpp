// Actual x86 production dispatcher adapter; synthetic native objects only.
#include "game/character/native_foreground_depth.cpp"
#include <cassert>
#include <cstdio>
#include <vector>
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
NativeCamera::Frame frame;bool ready=true,panel=false,menu=false,cinematic=false,activeBody=true;
unsigned expected=0,calls=0;void* expectedManager=nullptr;
std::uintptr_t expectedHood=0,bodyGeometry=0,playerEntity=0;
std::array<std::uintptr_t,2> beltBoxes{};
bool checkBeltDraw=false;
unsigned beltDraws=0;
HRESULT beltResult=D3D_OK;
std::uintptr_t __thiscall Original(void* manager,std::uintptr_t entry,std::uintptr_t options){
    assert(manager==expectedManager&&entry&&options==0x12345678&&owned==expected&&hoodDraw.geometry==expectedHood);
    if(checkBeltDraw)beltResult=DrawHook(nullptr,108,[]{++beltDraws;return D3DERR_INVALIDCALL;});
    ++calls;return 0x98765432;
}
template<class T>void Put(void* pointer,unsigned offset,T value){std::memcpy(static_cast<unsigned char*>(pointer)+offset,&value,sizeof(value));}
}
namespace NativeCamera {
Frame CurrentFrame(){return Fixture::frame;}
bool PanelActive(){return Fixture::panel;}bool MenuActive(){return Fixture::menu;}bool CinematicActive(){return Fixture::cinematic;}
}
namespace VRBridge {bool Ready(){return Fixture::ready;}bool Requested(){return Fixture::ready;}}
namespace NativeScope {
bool Active(){return Fixture::panel;}
Stats Snapshot(){return {};}
}
namespace NativeVisibility {
bool ActiveForDraw(std::uintptr_t player){return Fixture::activeBody&&player==Fixture::playerEntity;}
}
namespace NativeReload {
std::array<std::uintptr_t,2> HiddenMagazines(){return Fixture::beltBoxes;}
}
int main(){
    using namespace Fixture;using namespace NativeCameraMath;
    auto* allocation=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x400000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(allocation);
    image=reinterpret_cast<std::uintptr_t>(allocation);enabled=nativeHook=drawHooks=true;
    std::vector<unsigned char> manager(131900),renderer(0x1500);unsigned char engine[128]{},entry[64]{},node[32]{},cache[96]{},body[128]{},child[128]{},item[128]{};
    const auto ptr=[](void* value){return reinterpret_cast<std::uintptr_t>(value);};
    Put(allocation,0x393DDC,ptr(engine));Put(renderer.data(),0x13E6,std::uintptr_t(0x123400));
    Put(manager.data(),kManagerRenderer,ptr(renderer.data()));Put(entry,0x18,ptr(node));Put(node,8,ptr(cache));Put(cache,0x38,ptr(child));Put(child,0x50,ptr(item));
    frame.cameraApplied=frame.projectionApplied=true;frame.eyePose.basis={{0,0,1},{0,1,0},{1,0,0}};frame.eyePose.position={12,166,-57};
    CameraPose view;view.basis=NativeHeadSkinView::Inverse(frame.eyePose.basis);view.position=Scale(NativeHeadSkinView::Transform(view.basis,frame.eyePose.position),-1);
    Put(manager.data(),kManagerView,view);roots.values[0]=ptr(body);roots.values[1]=ptr(item);rootsReady=true;
    originalDispatch=&Original;expectedManager=manager.data();Dispatch volatile replacement=reinterpret_cast<Dispatch>(reinterpret_cast<void*>(&DispatchHook));
    const auto call=[&](unsigned kind){expected=kind;assert(replacement(manager.data(),ptr(entry),0x12345678)==0x98765432);assert(owned==0&&!hoodDraw.geometry);};
    call(2);assert(sceneColor==0x123400);
    Put(cache,0x38,ptr(body));call(1);
    panel=true;call(0);panel=false;menu=true;call(0);menu=false;cinematic=true;call(0);cinematic=false;
    Put(cache,0x38,ptr(child));roots.optic=ptr(child);ownership.Clear();panel=true;call(3);
    menu=true;call(0);menu=false;cinematic=true;call(0);cinematic=false;
    panel=false;call(0);panel=true;ready=false;call(0);ready=true;panel=false;
    roots.optic=0;roots.dragged[0]=ptr(child);ownership.Clear();call(5);
    roots.dragged={};roots.ammo[1]=ptr(child);ownership.Clear();call(4);
    roots.ammo={};
    roots.optic=0;ownership.Clear();Put(cache,0x38,ptr(body));
    ready=false;call(0);ready=true;frame.actionView=true;call(0);frame.actionView=false;
    frame.projectionApplied=false;call(0);frame.projectionApplied=true;
    auto mirror=view;mirror.position.x+=100;Put(manager.data(),kManagerView,mirror);call(0);Put(manager.data(),kManagerView,view);
    Put(cache,0x38,std::uintptr_t(0xDEAD));call(0);Put(cache,0x38,ptr(child));
    for(unsigned i=0;i<1000;++i)call(2); // thiscall ECX, two stack arguments, RET8 and native EAX.
    unsigned char player[128]{};
    char suit[]="BombWorker_01_HMas";
    bodyGeometry=ptr(body);playerEntity=ptr(player);
    Put(body,0x54,playerEntity);Put(player,8,bodyGeometry);Put(player,0x58,ptr(suit));
    protectiveHoodEnabled=true;Put(cache,0x38,bodyGeometry);
    CollectHoodOwner(playerEntity);
    expectedHood=bodyGeometry;call(1);
    frame.actionView=true;expectedHood=0;call(0);
    frame.firstPersonAction=true;expectedHood=bodyGeometry;call(0);
    frame.actionView=frame.firstPersonAction=false;
    Put(manager.data(),kManagerView,mirror);expectedHood=0;call(0);
    Put(manager.data(),kManagerView,view);Put(cache,0x38,ptr(child));call(2);
    Put(cache,0x38,bodyGeometry);activeBody=false;call(1);activeBody=true;
    suit[0]='X';CollectHoodOwner(playerEntity);call(1);suit[0]='B';
    protectiveHoodEnabled=false;
    NativeForegroundDepth::Boundary();assert(!owned&&!sceneColor&&!rootsReady&&ownership.entries[0].geometry==0);
    const auto count=calls;enabled=false;call(0);assert(calls==count+1);
    checkBeltDraw=true;
    beltBoxes[1]=ptr(child);
    NativeForegroundDepth::Boundary();
    Put(cache,0x38,ptr(child));call(0);
    assert(beltResult==D3D_OK&&!beltDraws&&!drawHiddenMagazine);
    Put(cache,0x38,ptr(item));call(0);
    assert(beltResult==D3DERR_INVALIDCALL&&beltDraws==1&&!drawHiddenMagazine);
    beltBoxes={};
    NativeForegroundDepth::Boundary();
    Put(cache,0x38,ptr(child));call(0);
    assert(beltResult==D3DERR_INVALIDCALL&&beltDraws==2&&!drawHiddenMagazine);
    VirtualFree(allocation,0,MEM_RELEASE);
    std::puts("Foreground native adapter: x86 dispatcher ABI, child items/body, current eye, menu/action/mirror/host guards, detached belt box and boundary passed.");
}

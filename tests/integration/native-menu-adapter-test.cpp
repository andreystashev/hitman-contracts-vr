// Actual native menu adapter with isolated x86 dispatcher/focus thunks.
// No game, input events, engine memory, disk saves or retail engine calls.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace Fixture {
std::map<std::uintptr_t,unsigned char> memory;
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(T);++i)memory[at+i]=p[i];}
void Zero(std::uintptr_t at,unsigned bytes){for(unsigned i=0;i<bytes;++i)memory[at+i]=0;}
BOOL WINAPI Read(HANDLE,LPCVOID source,LPVOID output,SIZE_T count,SIZE_T* got){
    auto* p=static_cast<unsigned char*>(output);const auto at=reinterpret_cast<std::uintptr_t>(source);
    for(SIZE_T i=0;i<count;++i){const auto found=memory.find(at+i);if(found==memory.end()){if(got)*got=0;return FALSE;}p[i]=found->second;}
    if(got)*got=count;return TRUE;
}
template<class T>T Get(std::uintptr_t at){T result{};SIZE_T count=0;if(!Read(nullptr,reinterpret_cast<void*>(at),&result,sizeof(result),&count))std::abort();return result;}
}
#define ReadProcessMemory Fixture::Read
#include "game/hud/native_menu_navigation.cpp"
#undef ReadProcessMemory
namespace Fixture {
constexpr unsigned Manager=0x1000,Main=0x2000,Open=0x3000,Quit=0x4000,Load=0x5000,Scroll=0x6000,Row1=0x7000,Row2=0x8000,Back=0x9000,Row9=0x14000,Disabled=0x16000;
constexpr unsigned Engine=0x40000,Database=0x50000,Vars=Database+0x2C59+0x4008,Cursor=0x18000,CursorGeometry=0x19000,Map=0x63000;
std::uintptr_t image=0;unsigned checks=0,focusCalls=0,dispatchCalls=0,activated=0,cursorCalls=0,floorActivations=0,resolverCalls=0;
bool retailScroll=false,consumeVertical=false,disableRow1OnUp=false;
bool retailMap=false;
bool focusSentinelCallbacks=false;unsigned sentinelCallbacks=0;
bool nativeScrollEffect=false;unsigned captionScrolls=0;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void Class(unsigned at,unsigned kind,unsigned parent){Zero(at,64);Put(at+0x23,kind);Put(at+0xC,parent);}
void Object(unsigned at,unsigned geometry,unsigned parent,unsigned table,unsigned info){Zero(at,0x400);Zero(geometry,0x100);
    Put(at,table);Put(at+8,geometry);Put(at+0xC,info);Put(at+0x48,Manager);Put(at+0x58,static_cast<unsigned char>(1));
    Put(geometry+0x50,parent);Put(geometry+0x54,at);}
void Label(unsigned object,const char* text,unsigned order){Put(object+4,object+0x300);Zero(object+0x300,64);
    for(unsigned n=0;text[n];++n)Put(object+0x300+n,text[n]);Put(object+0x54,order);}
unsigned __thiscall Resolve(void* database,unsigned reference){++resolverCalls;if(database!=reinterpret_cast<void*>(Database))std::abort();
    return reference==0x111?Manager:reference==0x222?Main:reference==0x333?Load:reference==0x444?Row1:(reference==0x555||reference==0x556)?Cursor:0;}
void __thiscall SetCursorHidden(void* manager,bool hidden){
    if(manager!=reinterpret_cast<void*>(Manager))std::abort();++cursorCalls;
    Put(Manager+0x5E3,static_cast<unsigned char>(hidden));Put(CursorGeometry+0x3C,hidden?0x800u:0u);
}
void __thiscall SetFocus(void* manager,unsigned object){if(manager!=reinterpret_cast<void*>(Manager)||(retailScroll&&(object==Scroll||object==Disabled)))std::abort();++focusCalls;Put(Manager+0x50,object);
    if(focusSentinelCallbacks&&object==Row1){++sentinelCallbacks;Put(Manager+0x50,Row2);}}
bool __thiscall Dispatch(void* manager,unsigned phase,unsigned code,unsigned extra,unsigned target){
    if(manager!=reinterpret_cast<void*>(Manager)||extra||target!=Get<unsigned>(Manager+0x50))std::abort();++dispatchCalls;
    if(disableRow1OnUp&&target==Row2&&code==NativeMenuNavigation::Up){Put(Row1+0x58,static_cast<unsigned char>(0));Put(0x1103C,0x9900800u);}
    // Real LoadMenu can scroll caption contents and recycle the same focused
    // row, returning false. Its sentinel becomes disabled at the new boundary.
    if(nativeScrollEffect&&target==Row2&&code==NativeMenuNavigation::Up&&phase==4){
        ++captionScrolls;Put(Row1+0x58,static_cast<unsigned char>(0));Put(0x1103C,0x9900800u);return false;}
    if(consumeVertical&&target==Quit&&
       (code==NativeMenuNavigation::Up||code==NativeMenuNavigation::Down))return true;
    // Native generic controls navigate on their graph; absent row links are
    // unhandled. Activation runs on the paired native release, not key-down.
    if(phase!=0x10)return false;
    if(retailMap&&target==Row2&&code==NativeMenuNavigation::Confirm){
        ++floorActivations;Put(Map+0x224,static_cast<unsigned char>(9));return true;
    }
    if(code==NativeMenuNavigation::Confirm){
        if(target==Open){Put(Manager+0xD0,0x22020u);SetFocus(manager,retailScroll?Row2:Scroll);return true;}
        if(target==Row1||target==Row2||target==Row9){activated=target;return true;}
    }
    if(code==NativeMenuNavigation::Back&&Get<unsigned>(Manager+0xD0)==0x22020){
        Put(Manager+0xD0,0x22014u);SetFocus(manager,Open);return true;
    }
    return false;
}
std::uintptr_t Stack(){std::uintptr_t result;__asm__ __volatile__("movl %%esp,%0":"=r"(result));return result;}
bool Step(unsigned code,unsigned root){const auto before=Stack();const bool result=NativeMenuNavigation::Navigate(image,code,root);
    Check(before==Stack(),"actual dispatcher RET16 and focus RET4 thiscall thunks preserve caller stack");return result;}
void Setup(){
    memory.clear();retailMap=retailScroll=consumeVertical=disableRow1OnUp=focusSentinelCallbacks=nativeScrollEffect=false;
    NativeMenuNavigation::ForgetFocus();cursorOwnership={};
    const auto jump=[](std::uintptr_t rva,std::uintptr_t target){auto* at=reinterpret_cast<unsigned char*>(image+rva);at[0]=0xE9;
        const auto delta=static_cast<std::int32_t>(target-image-rva-5);std::memcpy(at+1,&delta,4);FlushInstructionCache(GetCurrentProcess(),at,5);};
    jump(0x299A0,reinterpret_cast<std::uintptr_t>(&Resolve));jump(NativeMenuNavigation::FocusRva,reinterpret_cast<std::uintptr_t>(&SetFocus));
    jump(NativeMenuNavigation::DispatchRva,reinterpret_cast<std::uintptr_t>(&Dispatch));
    jump(0xB78D0,reinterpret_cast<std::uintptr_t>(&SetCursorHidden));
    for(const auto& signature:NativeBriefing::Signatures)for(unsigned i=0;i<signature.count;++i)Put(image+signature.rva+i,signature.bytes[i]);
    const NativeBriefing::Signature signatures[]={
        {0xB71F0,16,{0x83,0xEC,0x14,0x8B,0x44,0x24,0x1C,0x53,0x8B,0x5C,0x24,0x1C,0x56,0x8B,0x74,0x24}},
        {0xB727B,3,{0xC2,0x10,0}},{0xB8110,16,{0x83,0xEC,0x0C,0x56,0x8D,0xB1,0xB0,0,0,0,0x33,0xC0,0x85,0xF6,0x74,0x18}},
        {0xB814A,5,{0x5E,0x83,0xC4,0x0C,0xC3}},{0x20E380,15,{0x8B,0x44,0x24,4,0x8B,0x10,0x85,0xD2,0x75,5,0x8B,0x51,0x20,0xEB,2}}};
    for(const auto& signature:signatures)for(unsigned i=0;i<signature.count;++i)Put(image+signature.rva+i,signature.bytes[i]);
    const std::array<unsigned char,12> cursorPrefix{{0x56,0x8B,0xF1,0x8B,0x46,0x58,0x8B,0x0D,0xDC,0x3D,0x79,0}};
    Put(image+0xB78D0,cursorPrefix);Put(image+0xB7908,std::array<unsigned char,3>{{0xC2,4,0}});
    Put(image+0x393DDC,Engine);Put(Engine+0xA5,Database);Put(Database+4,0x51000u);Zero(Vars,0x30);Zero(0x21000,0x100);
    Put(Vars+4,0x21000u);Put(Vars+8,0x21000u);Put(Vars+0x10,32u);Put(Vars+0x14,1u);Put(0x21008,1u);Put(0x21010,0x21500u);
    Zero(0x21500,64);Put(0x21500,9u);Put(0x21508,4u);const char windows[]="rWindows";Put(0x2150C,windows);Put(0x21515,0x111u);
    Class(0x31000,NativeMenuNavigation::WindowKind,0);Class(0x31100,NativeMenuNavigation::ButtonKind,0x31000);Class(0x31200,0x10003B,0x31100);
    Object(Manager,0xA000,0,image+0x31CC18,0x31000);Object(Main,0xB000,0xA000,image+0x31E918,0x31000);
    Object(Open,0xC000,0xB000,image+0x31CEE8,0x31100);Object(Quit,0xD000,0xB000,image+0x31CEE8,0x31100);
    Object(Load,0xE000,0xA000,image+0x31E918,0x31000);Object(Scroll,0xF000,0xE000,image+0x31E108,0x31200);
    Object(Row1,0x11000,0xF000,image+0x325E38,0x31100);Object(Row2,0x12000,0xF000,image+0x325E38,0x31100);
    Object(Back,0x13000,0xE000,image+0x31CEE8,0x31100);
    Label(Load,"LoadMenu",0);Label(Open,"Load",1);Label(Quit,"Quit",2);Label(Scroll,"SaveGameScrollArea",1);Label(Row1,"Slot01",1);Label(Row2,"Slot02",2);Label(Back,"Back",2);
    Put(Main+0x3C,2u);Put(Main+0x40,0xC000u);Put(0xC060,0xD000u);
    Put(Load+0x3C,2u);Put(Load+0x40,0xF000u);Put(0xF060,0x13000u);
    Put(Scroll+0x3C,2u);Put(Scroll+0x40,0x11000u);Put(0x11060,0x12000u);
    const auto stack=Manager+0xB0;Zero(0x22000,0x100);Put(stack,static_cast<unsigned>(image+0x32C90C));Put(stack+4,0x22000u);Put(stack+8,0x22000u);
    Put(stack+0x10,24u);Put(stack+0x14,2u);Put(stack+0x18,3u);Put(stack+0x20,0x22014u);Put(0x22008,6u);Put(0x22010,0x222u);Put(0x2201C,0x333u);
    Put(Manager+0x50,Open);Put(Manager+0x64,0u);Put(Manager+0x68,0u);
    Put(Manager+0x58,0x555u);Put(Manager+0x5E3,static_cast<unsigned char>(0));Zero(Cursor,0x100);Zero(CursorGeometry,0x100);Put(Cursor+8,CursorGeometry);
}
void MapFloorConfirm(){
    Setup();retailMap=true;Put(Vars+0x14,2u);Put(0x21008,2u);Put(0x21014,0x21600u);Zero(0x21600,64);
    Put(0x21600,11u);Put(0x21608,4u);Put(0x2160C,"rIngameMap");Put(0x21617,0x40043u);
    Put(image+0x393DD0,0x60000u);Put(0x60024,0x61000u);Put(0x60028,0x62000u);
    Put(0x6110C,0x40000u);Put(0x6210C,Map);Zero(Map,0x240);Put(Map,static_cast<unsigned>(image+0x326900));Put(Map+4,Load);Put(Map+0x224,static_cast<unsigned char>(8));
    Label(Load,"IngameMap",0);Label(Row2,"MapButton",1);Put(Manager+0xD0,0x22020u);Put(Manager+0x50,Row2);
    const auto before=floorActivations;
    Check(Step(NativeMenuNavigation::Confirm,Load)&&floorActivations==before+1&&Get<unsigned char>(Map+0x224)==9,
          "A activates actual MapButton floor-picker lifecycle through native paired confirmation instead of zoom interception");
    const auto dispatchBefore=dispatchCalls;
    Check(!Step(NativeMenuNavigation::ZoomIn,Load|1u)&&dispatchCalls==dispatchBefore,
          "zoom trigger in a live floor picker cannot activate its selected floor or close the picker");
}
void CursorLifecycle(){
    Setup();using namespace NativeMenuNavigation;
    Check(NativeMenuNavigation::IsCursorGeometry(image,CursorGeometry)&&!NativeMenuNavigation::IsCursorGeometry(image,CursorGeometry+4),
          "geometry guard resolves only the live rWindows cursor through native manager reference and entity ownership");
    Put(Manager+0xD0,0x22020u);Put(Manager+0x50,Row2);Window window{Manager,Load,Row2,0};controllerFocus.Remember(window,0,0);
    auto calls=cursorCalls;const auto stack=Stack();UpdateControllerOwnership(image,true);
    Check(Stack()==stack&&cursorCalls==calls+1&&Get<unsigned char>(Manager+0x5E3)==1,"controller-owned native menu hides only its resolved game cursor with RET4 ABI");
    // Native CloseWindow already hides the geometry. Restoring a former
    // visible-menu snapshot here used to Show it in front of the VR player.
    Put(Manager+0xD0,0u);calls=cursorCalls;UpdateControllerOwnership(image,false,true);
    Check(cursorCalls==calls&&Get<unsigned char>(Manager+0x5E3)==1&&Get<unsigned>(CursorGeometry+0x3C)==0x800,
          "closed Map/menu cursor lease cannot resurrect an already hidden native cursor in gameplay");
    Put(Manager+0x5E3,static_cast<unsigned char>(0));Put(CursorGeometry+0x3C,0u);UpdateControllerOwnership(image,false,true);
    Check(cursorCalls==calls+1&&Get<unsigned char>(Manager+0x5E3)==1,"fresh native cursor Show during VR gameplay is hidden without touching desktop input");
    calls=cursorCalls;Put(CursorGeometry+0x3C,0u);UpdateControllerOwnership(image,false,true);
    Check(cursorCalls==calls+1&&Get<unsigned>(CursorGeometry+0x3C)==0x800,
          "direct cursor geometry Show is repaired even when the manager incorrectly still reports hidden");
    calls=cursorCalls;UpdateControllerOwnership(image,false,false);
    Check(cursorCalls==calls&&Get<unsigned char>(Manager+0x5E3)==1,"VR shutdown does not Show a cursor from an expired gameplay lease");
    Put(Manager+0xD0,0x22020u);Put(Manager+0x5E3,static_cast<unsigned char>(0));Put(CursorGeometry+0x3C,0u);UpdateControllerOwnership(image,false,false);
    Check(cursorCalls==calls&&!Get<unsigned char>(Manager+0x5E3),"ordinary non-VR native mouse menus retain their own visible cursor");
    controllerFocus.Remember(window,0,0);UpdateControllerOwnership(image,true);Put(Manager+0x64,1u);UpdateControllerOwnership(image,true);
    Check(!Get<unsigned char>(Manager+0x5E3),"genuine mouse movement inside the same still-open menu restores its original cursor visibility");
    controllerFocus.Remember(window,1,0);UpdateControllerOwnership(image,true);UpdateControllerOwnership(image,false,false);
    Check(!Get<unsigned char>(Manager+0x5E3),"disabling VR in the same live native menu restores normal mouse use");
    controllerFocus.Remember(window,1,0);UpdateControllerOwnership(image,true);calls=cursorCalls;
    Put(Manager+0xD0,0x22014u);Put(Manager+0x50,Open);UpdateControllerOwnership(image,false,false);
    Check(cursorCalls==calls,"cursor visibility snapshot from a closed child cannot overwrite a different active root");
    Put(Manager+0xD0,0x22020u);Put(Manager+0x50,Row2);Put(Manager+0x5E3,static_cast<unsigned char>(0));controllerFocus.Remember(window,1,0);
    UpdateControllerOwnership(image,true);calls=cursorCalls;Put(Manager+0x58,0x556u);UpdateControllerOwnership(image,false,false);
    Check(cursorCalls==calls,"replaced cursor reference revokes the lease instead of changing the replacement object");
    Setup();Put(Manager+0xD0,0x22020u);Put(Manager+0x50,Row2);controllerFocus.Remember(window,0,0);
    UpdateControllerOwnership(image,true);calls=cursorCalls;
    UpdateControllerOwnership(image,false,false,true);
    Check(cursorCalls==calls&&Get<unsigned char>(Manager+0x5E3)==1,
          "movie over a still-open native window cannot restore that menu's visible cursor");
    Put(Manager+0x5E3,static_cast<unsigned char>(0));UpdateControllerOwnership(image,false,false,true);
    Check(cursorCalls==calls+1&&Get<unsigned char>(Manager+0x5E3)==1,
          "native cursor Show during a movie is hidden without changing the desktop pointer");
}
}
int main(){using namespace Fixture;using namespace NativeMenuNavigation;
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"private native ABI image allocation");image=reinterpret_cast<std::uintptr_t>(allocation);Setup();
    Check(Available(image),"actual adapter captures main menu without a player or HUD");
    Check(Step(Confirm,Main)&&Get<unsigned>(Manager+0xD0)==0x22020&&Get<unsigned>(Manager+0x50)==Scroll,
          "native paired confirm enters Load child window and preserves its initial scroll focus");
    const auto beforeEntry=dispatchCalls;
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row1&&dispatchCalls==beforeEntry,
          "stick enters nested save list through native SetFocus rather than activating Back");
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row2,"next stick step reaches second real save-slot row");
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row1,"previous stick step returns within the same nested list");
    Check(Step(Confirm,Load)&&activated==Row1,"A confirms the selected save row through the native release dispatcher");
    Check(Step(TabNext,Load)&&Get<unsigned>(Manager+0x50)==Fixture::Back,"tab leaves rows for child-window controls without selecting parent's Quit");
    Check(Step(Left,Load)&&Get<unsigned>(Manager+0x50)==Scroll,"horizontal return restores native scroll-container focus");
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row1,"list can be entered again after navigating its parent controls");
    Check(Step(NativeMenuNavigation::Back,Load)&&Get<unsigned>(Manager+0xD0)==0x22014&&Get<unsigned>(Manager+0x50)==Open,
          "native Back closes only the Load child and returns to the parent Load button");
    const auto oldDispatches=dispatchCalls;
    Check(!Step(Confirm,Load)&&dispatchCalls==oldDispatches,"queued confirm for closed child cannot activate anything in its parent");
    // VM_READ of the retail LoadMenu: ScrollArea's own control state is0 and
    // geometry has0800, but enabled child slots are real native focus targets.
    // Slot9 and Slot1 both have priority1; most other slots can be disabled.
    retailScroll=true;Put(Scroll+0x58,static_cast<unsigned char>(0));Put(0xF03C,0xB900800u);Put(Scroll+0x54,0u);Put(Fixture::Back+0x54,0u);
    Object(Row9,0x15000,0xF000,image+0x325E38,0x31100);Label(Row9,"Slot 9",1);
    Object(Disabled,0x17000,0xF000,image+0x325E38,0x31100);Label(Disabled,"Slot 3",3);Put(Disabled+0x58,static_cast<unsigned char>(0));Put(0x1703C,0x9900800u);
    Put(Scroll+0x3C,4u);Put(0x11060,0x15000u);Put(0x15060,0x17000u);Put(0x17060,0x12000u);
    consumeVertical=true;SetFocus(reinterpret_cast<void*>(Manager),Quit);ForgetFocus();
    Check(Step(Down,Main)&&Get<unsigned>(Manager+0x50)==Quit,"handled arrows on ordinary buttons retain native focus semantics");
    SetFocus(reinterpret_cast<void*>(Manager),Open);ForgetFocus();
    Check(Step(Confirm,Main)&&Get<unsigned>(Manager+0x50)==Row2,"actual LoadMenu keeps native focus on enabled Slot2 below hidden state0ScrollArea");
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row1,"unhandled missing native graph link reaches an independently enabled list row");
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row9,"missing-link fallback reaches the other enabled priority1 row");
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row2,"missing-link row fallback wraps inside its own scroll list");
    disableRow1OnUp=true;
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row9,"native callback row-state refresh is revalidated before choosing fallback focus");
    disableRow1OnUp=false;Put(Row1+0x58,static_cast<unsigned char>(1));Put(0x1103C,0u);SetFocus(reinterpret_cast<void*>(Manager),Row2);ForgetFocus();
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row9,"row fallback reaches retail Slot9 despite hidden scroll ancestor");
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row1,"duplicate native priority1 does not trap Slot9 or skip Slot1");
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row2,"row cycle skips actual disabled slots");
    Check(Step(TabNext,Load)&&Get<unsigned>(Manager+0x50)==Fixture::Back,"tab exits disabled structural scroll to actual childCancel");
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row9,"Down reenters enabled slots without trying to focus disabledScrollArea");
    Check(Step(Confirm,Load)&&activated==Row9,"retail-shaped nested slot confirms through native dispatcher");
    Check(Step(NativeMenuNavigation::Back,Load)&&Get<unsigned>(Manager+0xD0)==0x22014&&Get<unsigned>(Manager+0x50)==Open,
          "Back from a live row still returns only to parentMainMenu");
    focusSentinelCallbacks=true;
    Check(Step(Confirm,Main)&&Get<unsigned>(Manager+0x50)==Row2,"native scroll focus callback fixture reopens actual Load child");
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row2&&sentinelCallbacks==1,
          "native SetFocus notification may synchronously redirect a requested row to a recycled live row");
    const auto beforeNextCommand=sentinelCallbacks;
    Check(Step(Down,Load)&&Get<unsigned>(Manager+0x50)==Row9&&sentinelCallbacks==beforeNextCommand,
          "next controller command remembers actual callback focus and never restores a guessed scroll sentinel");
    SetFocus(reinterpret_cast<void*>(Manager),Row2);ForgetFocus();Put(Row2+0x6C,0x444u);nativeScrollEffect=true;
    Put(Row1+0x58,static_cast<unsigned char>(0));Put(0x1103C,0x9900800u);
    const auto beforeNativeScroll=sentinelCallbacks;
    Check(Step(Up,Load)&&Get<unsigned>(Manager+0x50)==Row2&&captionScrolls==1&&sentinelCallbacks==beforeNativeScroll,
          "native hidden state0 sentinel scrolls with unchanged focus and false return without a second fallback scroll");
    MapFloorConfirm();CursorLifecycle();Setup();
    NativeMenuNavigation::Window live{};Check(NativeMenuNavigation::Snapshot(image,live),"live frontend reference collection remains navigable");
    const auto resolvesBeforeTeardown=resolverCalls;Put(Database+4,0u);
    Check(!NativeMenuNavigation::Snapshot(image,live)&&resolverCalls==resolvesBeforeTeardown,
        "dump2780: stale variable table with released database collection never enters native Resolve");
    Put(Database+4,0x51000u);Check(NativeMenuNavigation::Snapshot(image,live),"navigation resumes when the owned database collection is ready again");
    VirtualFree(allocation,0,MEM_RELEASE);std::printf("Actual nested native menu adapter x86: %u checks passed; no game/input.\n",checks);
}

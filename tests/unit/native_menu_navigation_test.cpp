#include "game/hud/native_menu_navigation.hpp"
#include <map>
#include <cstdio>
#include <cstdlib>
namespace {
unsigned checks=0;
void Check(bool value,const char* label){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    void Zero(std::uintptr_t at,unsigned size){for(unsigned i=0;i<size;++i)bytes[at+i]=0;}
    template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(T);++i)bytes[at+i]=p[i];}
    template<class T>bool Read(std::uintptr_t at,T& value)const{auto* p=reinterpret_cast<unsigned char*>(&value);for(unsigned i=0;i<sizeof(T);++i){const auto found=bytes.find(at+i);if(found==bytes.end())return false;p[i]=found->second;}return true;}
};
struct Fixture {
    static constexpr std::uintptr_t Image=0x400000,Database=0x10000,Vars=Database+0x2C59+0x4008;
    static constexpr std::uint32_t Manager=0x1000,Root=0x2000,One=0x3000,Two=0x4000,Back=0x5000;
    Memory memory;
    Fixture(){
        for(const auto at:{Manager,Root,One,Two,Back,0x9000u,0xA000u,0xB000u,0xC000u,0xD000u,0xE000u})memory.Zero(at,0x400);
        memory.Put(Image+0x393DDC,0x9000u);memory.Put(0x90A5,std::uint32_t(Database));memory.Put(Database+4,0x60000u);
        memory.Zero(Vars,0x30);memory.Zero(0x20000,0x100);memory.Put(Vars+4,0x20000u);memory.Put(Vars+8,0x20000u);
        memory.Put(Vars+0x10,32u);memory.Put(Vars+0x14,1u);memory.Put(0x20008,1u);memory.Put(0x20010,0x21000u);
        memory.Zero(0x21000,64);memory.Put(0x21000,9u);memory.Put(0x21008,4u);const char key[]="rWindows";memory.Put(0x2100C,key);memory.Put(0x21015,0x111u);
        Class(0x30000,NativeMenuNavigation::WindowKind,0);Class(0x30100,NativeMenuNavigation::ButtonKind,0x30000);
        Object(Manager,0xA000,0,Image+0x31CC18,0x30000);Object(Root,0xB000,0xA000,Image+0x31E918,0x30000);
        Object(One,0xC000,0xB000,Image+0x325E38,0x30100);Object(Two,0xD000,0xB000,Image+0x31CEE8,0x30100);Object(Back,0xE000,0xB000,Image+0x325E38,0x30100);
        memory.Put(Manager+0x50,One);
        const auto stack=Manager+0xB0;memory.Zero(0x22000,0x100);memory.Put(stack,std::uint32_t(Image+0x32C90C));memory.Put(stack+4,0x22000u);memory.Put(stack+8,0x22000u);
        memory.Put(stack+0x10,24u);memory.Put(stack+0x14,2u);memory.Put(stack+0x18,3u);memory.Put(stack+0x20,0x22014u);memory.Put(0x22008,6u);
        memory.Put(0x22010,0x222u);memory.Put(0x2201C,0x333u); // Physically last is a stale child, not the active window.
        Name(One,"Objectives",1);Name(Two,"Details",2);Name(Back,"Back",3);
        memory.Put(Root+0x3C,3u);memory.Put(Root+0x40,0xC000u);memory.Put(0xC060,0xD000u);memory.Put(0xD060,0xE000u);
    }
    void Class(std::uint32_t at,std::uint32_t kind,std::uint32_t parent){memory.Zero(at,64);memory.Put(at+0x23,kind);memory.Put(at+0xC,parent);}
    void Object(std::uint32_t at,std::uint32_t geom,std::uint32_t parent,std::uint32_t table,std::uint32_t info){memory.Put(at,table);memory.Put(at+8,geom);memory.Put(at+0xC,info);memory.Put(at+0x48,Manager);memory.Put(at+0x58,std::uint8_t(1));memory.Put(geom+0x50,parent);memory.Put(geom+0x54,at);}
    void Name(std::uint32_t object,const char* name,unsigned order){const auto address=object+0x300;memory.Put(object+4,address);memory.Zero(address,64);for(unsigned i=0;i<std::strlen(name);++i)memory.Put(address+i,name[i]);memory.Put(object+0x54,order);}
    auto Reader(){return [this](std::uintptr_t at,auto& value){return memory.Read(at,value);};}
    bool Capture(NativeMenuNavigation::Window& out){return NativeMenuNavigation::Capture(Image,Reader(),[](std::uint32_t database,std::uint32_t ref){return database==Database?(ref==0x111?Manager:ref==0x222?Root:ref==0x333?One:0u):0u;},out);}
};
void Windows(){
    Fixture f;NativeMenuNavigation::Window window{};
    Check(f.Capture(window),"front-end window capture needs no player, HUD, OSD or briefing global");
    Check(window.root==Fixture::Root&&window.focus==Fixture::One,"linked active record overrides physically later stale window");
    f.memory.Put(Fixture::Manager+0xD0,0x22020u);Check(f.Capture(window)&&window.root==Fixture::One,"active linked node may select a later physical record");
    f.memory.Put(Fixture::Manager+0xD0,0x22014u);f.memory.Put(Fixture::One+0x58,std::uint8_t(2));Check(f.Capture(window)&&!window.focus,"stale disabled focus can be restored within valid active window");
    f.memory.Put(Fixture::One+0x58,std::uint8_t(1));f.memory.Put(0xC050,0u);Check(f.Capture(window)&&!window.focus,"foreign focus is excluded without abandoning the valid owned menu");
    f.memory.Put(0xB050,0u);Check(!f.Capture(window),"active root outside the native manager subtree rejects");
    Fixture hidden;hidden.memory.Put(0xB03C,0x800u);Check(!hidden.Capture(window),"hidden active window rejects");
    Fixture badNode;badNode.memory.Put(Fixture::Manager+0xD0,0x23014u);Check(!badNode.Capture(window),"active node outside allocated native records rejects");
    Fixture misaligned;misaligned.memory.Put(Fixture::Manager+0xD0,0x22018u);Check(!misaligned.Capture(window),"active node must match the verified three-word native record boundary");
    Fixture stale;stale.memory.Put(Fixture::Manager+0xD0,0u);Check(!stale.Capture(window),"empty native window stack rejects even if old allocated records remain");
    Fixture kind;kind.memory.Put(0x3000C,0x30000u);Check(!NativeMenuNavigation::KindOf(Fixture::Root,0xBADC0DE,kind.Reader()),"cyclic native class ancestry is bounded");
}
void Selection(){
    Fixture f;NativeMenuNavigation::Window window{};Check(f.Capture(window),"selection fixture captures real owned window");NativeMenuNavigation::Controls controls;
    Check(NativeMenuNavigation::Collect(Fixture::Image,window,f.Reader(),controls)&&controls.count==3,"actual native row/button subclasses are collected");
    using namespace NativeMenuNavigation;
    Check(Fallback(controls,Fixture::One,Down)==Fixture::Two,"next control uses native control priority");
    Check(Fallback(controls,Fixture::One,Up)==Fixture::Back,"previous control wraps inside active root");
    Check(Fallback(controls,Fixture::Back,TabNext)==Fixture::One,"tab next has bounded forward fallback");
    Check(Fallback(controls,Fixture::One,TabPrevious)==Fixture::Back,"tab previous has bounded reverse fallback");
    Check(Fallback(controls,Fixture::One,Back)==Fixture::Back,"unhandled Back targets only the actual named native Back control");
    Check(!Fallback(controls,Fixture::One,Confirm)&&!Fallback(controls,Fixture::One,100),"confirm and malformed decimal codes never silently change selection");
    f.memory.Put(Fixture::Two+0x58,std::uint8_t(2));Check(Collect(Fixture::Image,window,f.Reader(),controls)&&controls.count==2,"disabled controls are omitted");
    f.memory.Put(0xE03C,0x800u);Check(Collect(Fixture::Image,window,f.Reader(),controls)&&controls.count==1&&!Fallback(controls,Fixture::One,Back),"hidden Back cannot accidentally activate a different exit or quit control");
    f.Name(Fixture::One,"Quit",1);Check(Collect(Fixture::Image,window,f.Reader(),controls)&&!Fallback(controls,Fixture::One,Back),"Back fallback never maps to native Quit");
    f.memory.Put(0xC060,0xC000u);Check(!Collect(Fixture::Image,window,f.Reader(),controls),"cyclic widget hierarchy rejects fallback collection");
    Check(NativeCode(TabPrevious)==Left&&NativeCode(TabNext)==Right&&NativeCode(Back)==Back,"native tab and cancel codes retain exact hexadecimal ZWindows values");
}
void NestedScrollControls(){
    Fixture f;using namespace NativeMenuNavigation;
    constexpr unsigned scroll=0x6000,row1=0x7000,row2=0x8000,scrollGeometry=0xF000,row1Geometry=0xF400,row2Geometry=0xF800;
    for(const auto at:{scroll,row1,row2,scrollGeometry,row1Geometry,row2Geometry})f.memory.Zero(at,0x400);
    f.Class(0x30200,0x10003B,0x30100); // Native ZScrollArea -> ZCONTROL -> ZWINDOW.
    f.Object(scroll,scrollGeometry,0xB000,Fixture::Image+0x31E108,0x30200);
    f.Object(row1,row1Geometry,scrollGeometry,Fixture::Image+0x325E38,0x30100);
    f.Object(row2,row2Geometry,scrollGeometry,Fixture::Image+0x325E38,0x30100);
    f.Name(scroll,"SaveGameScrollArea",2);f.Name(row1,"SaveSlot01",1);f.Name(row2,"SaveSlot02",2);
    f.memory.Put(0xC060,scrollGeometry);f.memory.Put(scrollGeometry+0x60,0xE000u);
    f.memory.Put(scroll+0x3C,2u);f.memory.Put(scroll+0x40,row1Geometry);f.memory.Put(row1Geometry+0x60,row2Geometry);
    Window window{};Check(f.Capture(window),"nested Load/Save fixture preserves exact active native root");
    Controls controls;
    Check(Collect(Fixture::Image,window,f.Reader(),controls)&&controls.count==5,
          "ZScrollArea remains selectable and exposes its nested native save-slot controls");
    Check(ContainerEntry(controls,scroll,Down)==row1&&ContainerEntry(controls,scroll,Up)==row2,
          "vertical stick enters first or last native row of the focused scroll container");
    Check(Fallback(controls,row1,Down)==row2&&Fallback(controls,row2,Down)==row1&&Fallback(controls,row1,Up)==row2,
          "row navigation and wrapping stay inside the list despite colliding outer priorities");
    Check(Fallback(controls,row1,Right)==Fixture::Back&&Fallback(controls,row1,TabPrevious)==Fixture::One,
          "horizontal and tab navigation leave the list for the parent's neighboring buttons");
    Check(Fallback(controls,row2,Back)==Fixture::Back&&!Fallback(controls,row2,Confirm),
          "nested selection never guesses activation and Back still identifies the native parent exit");
    FocusMemory remembered;window.focus=row1;remembered.Remember(window);
    window.focus=Fixture::Back;Check(remembered.Restore(window,controls)==row1,
          "controller focus memory retains a nested row across stationary mouse hover");
    f.memory.Put(row1+0x58,std::uint8_t(2));
    Check(Collect(Fixture::Image,window,f.Reader(),controls)&&ContainerEntry(controls,scroll,Down)==row2,
          "disabled save slots are skipped inside the native scroll container");
    f.memory.Put(scroll+0x58,std::uint8_t(2));
    Check(Collect(Fixture::Image,window,f.Reader(),controls)&&controls.count==4&&
          Fallback(controls,Fixture::One,Down)==row2&&Fallback(controls,row2,Right)==Fixture::Back,
          "noninteractive scroll container groups enabled rows without becoming a native focus target");
    f.memory.Put(scrollGeometry+0x3C,0x800u);f.memory.Put(scroll+0x58,std::uint8_t(0));
    f.memory.Put(Fixture::Manager+0x50,row2);
    Check(f.Capture(window)&&window.focus==row2&&Collect(Fixture::Image,window,f.Reader(),controls)&&controls.count==4,
          "actual LoadMenu hidden state0 ScrollArea preserves independently enabled native row focus");
    window.focus=scroll;remembered.Remember(window);
    Check(!remembered.Restore(window,controls),"disabled structural ScrollArea is never restored as actual focus");
    f.memory.Put(row2Geometry+0x3C,0x800u);
    Check(f.Capture(window)&&!window.focus&&Collect(Fixture::Image,window,f.Reader(),controls)&&
          Fallback(controls,Fixture::One,Down)==Fixture::Back,
          "hidden actual row still rejects and an empty structural group cannot trap navigation");
    f.memory.Put(row2Geometry+0x3C,0u);
    f.memory.Put(0xB03C,0x800u);Check(!f.Capture(window),"hidden actual root still rejects despite scroll-container exception");
    f.memory.Put(0xB03C,0u);
    f.memory.Put(scroll+0x58,std::uint8_t(1));f.memory.Put(row1Geometry+0x50,0xA000u);
    Check(!Collect(Fixture::Image,window,f.Reader(),controls),"foreign child geometry rejects nested traversal before native focus calls");
}
void RetailLoadPriorities(){
    using namespace NativeMenuNavigation;
    Controls controls;
    controls.values[0]={0xA000,0,true,0,true}; // Cancel outside the scroll list.
    controls.values[1]={0xB000,0,false,0,false}; // Retail ScrollArea: state0,geometry0800.
    controls.values[2]={0xC000,1,false,0xB000,true}; // Slot9 duplicates Slot1's priority.
    controls.values[3]={0xD000,1,false,0xB000,true};
    controls.values[4]={0xE000,2,false,0xB000,true};controls.count=5;
    Check(Fallback(controls,0xE000,Down)==0xC000&&Fallback(controls,0xC000,Down)==0xD000&&
          Fallback(controls,0xD000,Down)==0xE000,"equal-priority retail Slot9 and Slot1 stay individually reachable in a bounded row cycle");
    Check(Fallback(controls,0xD000,TabNext)==0xA000&&Fallback(controls,0xA000,Down)==0xC000&&
          Fallback(controls,0xA000,Up)==0xE000,"Cancel can leave and reenter disabled retail ScrollArea without focusing its disabled container");
}
void StableIntentAndMapBack(){
    Fixture f;using namespace NativeMenuNavigation;Window window{};Check(f.Capture(window),"stable focus fixture captures");
    Controls controls;Check(Collect(Fixture::Image,window,f.Reader(),controls),"stable focus controls collect");
    FocusMemory memory;Check(!memory.Restore(window,controls)&&!Fallback(controls,0,Confirm),"first Confirm without valid focus never guesses Back or any first button");
    memory.Remember(window);window.focus=Fixture::Back;
    Check(memory.Restore(window,controls)==Fixture::One,"mouse-hover replacement cannot redirect controller Confirm to Back");
    memory.Remember(window,120,140);Check(memory.PointerUnchanged(120,140)&&!memory.PointerUnchanged(121,140),"real mouse movement revokes controller focus restoration rather than fighting desktop input");
    window.focus=Fixture::One;memory.Remember(window,120,140);
    Window before=window;window.focus=Fixture::Two;Check(!SameReleaseTarget(before,window),"key-up cannot release or activate the next native button");
    window=before;Check(SameReleaseTarget(before,window),"unchanged native focus receives its paired release");
    window.root=Fixture::Two;Check(!memory.Restore(window,controls),"focus cache cannot cross native child/load windows");
    window.root=Fixture::Root;controls.values[0].object=0;Check(!memory.Restore(window,controls),"disabled or removed cached focus cannot be restored");
    Check(MapBack(8,false)==MapBackAction::CloseWindow,"ordinary Map Back retains native window close");
    Check(MapBack(9,false)==MapBackAction::CloseFloors,"floor list Back returns to Map before closing its window");
    Check(MapBack(10,true)==MapBackAction::RestoreMap,"Legend Back uses the native saved map restoration");
    Check(MapBack(10,false)==MapBackAction::Reject&&MapBack(0x88,true)==MapBackAction::Reject,"missing saved map and native transition lock reject blind toggling");
    const unsigned plugin=0x40000,block=0x41000;f.memory.Zero(plugin,0x240);f.memory.Zero(block,0x100);
    f.memory.Put(plugin+0x138,std::uint32_t(Fixture::Image+0x32C654));f.memory.Put(plugin+0x13C,block);f.memory.Put(plugin+0x140,block);
    f.memory.Put(plugin+0x148,40u);f.memory.Put(plugin+0x14C,10u);f.memory.Put(plugin+0x150,5u);f.memory.Put(block+8,10u);
    Check(MapEntry(Fixture::Image,plugin,block+0x10,f.Reader())&&MapEntry(Fixture::Image,plugin,block+0x24,f.Reader()),"saved map points to a real native five-word table entry");
    Check(!MapEntry(Fixture::Image,plugin,block+0x14,f.Reader())&&!MapEntry(Fixture::Image,plugin,block+0x38,f.Reader()),"unaligned or unused map entries reject before native restore");
}
void MapZoom(){
    Fixture f;using namespace NativeMenuNavigation;
    f.memory.Put(Fixture::Image+0x393DD0,0x33000u);f.memory.Zero(0x33000,0x100);f.memory.Put(0x33024,0x34000u);f.memory.Put(0x33028,0x35000u);
    const unsigned handle=0x40043,slot=(handle&0x3FFFF)*4,plugin=0x36000;
    f.memory.Put(0x34000+slot,0x40000u);f.memory.Put(0x35000+slot,plugin);f.memory.Zero(plugin,32);
    f.memory.Put(plugin,std::uint32_t(Fixture::Image+0x326900));f.memory.Put(plugin+4,Fixture::Root);
    Check(MapPlugin(Fixture::Image,handle,Fixture::Root,f.Reader())==plugin,"native Map handle generation and exact owning active root validate");
    f.memory.Put(plugin+4,Fixture::One);Check(!MapPlugin(Fixture::Image,handle,Fixture::Root,f.Reader()),"Map plugin from another active root cannot receive zoom");
    f.memory.Put(plugin+4,Fixture::Root);f.memory.Put(0x34000+slot,0x80000u);Check(!MapPlugin(Fixture::Image,handle,Fixture::Root,f.Reader()),"recycled Map handle generation rejects");
    f.memory.Put(0x34000+slot,0x40000u);f.memory.Put(plugin,0u);Check(!MapPlugin(Fixture::Image,handle,Fixture::Root,f.Reader()),"non-Map script plugin rejects raw button commands");
    Window window{Fixture::Manager,Fixture::Root,Fixture::One,plugin};f.Name(Fixture::One,"MapButton",1);
    f.memory.Put(plugin+0x224,std::uint8_t(8));
    Check(MapCode(window,ZoomIn,f.Reader())==1&&MapCode(window,ZoomOut,f.Reader())==2,"Map view zoom uses verified raw button1/2 press-release codes");
    Check(MapCode(window,Confirm,f.Reader())==Confirm,"A confirms native MapButton so its floor-picker command is not replaced by zoom");
    f.memory.Put(plugin+0x224,std::uint8_t(9));
    Check(MapCode(window,Confirm,f.Reader())==Confirm,"floor-picker MapButton retains native activation to close or change its floor list");
    Check(!MapCode(window,ZoomIn,f.Reader())&&!MapCode(window,ZoomOut,f.Reader()),"floor-picker triggers do not zoom or accidentally activate a floor button");
    f.memory.Put(plugin+0x224,std::uint8_t(10));
    Check(RootMatches(window,Fixture::Root|2u,f.Reader())&&!RootMatches(window,Fixture::Root,f.Reader()),
        "queued native Map commands bind Legend mode as well as the shared window root");
    Check(MapCode(window,Confirm,f.Reader())==RestoreMap&&!MapCode(window,ZoomIn,f.Reader()),
        "Legend MapButton A restores the saved map while an explicit zoom trigger does not activate it");
    Check(!MapCode(window,ZoomOut,f.Reader())&&!MapCode(window,PanUp,f.Reader()),"Legend cannot receive viewport zoom or pan gestures");
    f.memory.Put(plugin+0x224,std::uint8_t(0x88));Check(!MapCode(window,Confirm,f.Reader()),"native Map transition lock rejects viewport activation");
    f.memory.Put(plugin+0x224,std::uint8_t(8));
    window.focus=Fixture::Two;
    Check(MapCode(window,Confirm,f.Reader())==Confirm,"A selects the focused native Legend, exit or floor button");
    Check(MapCode(window,ZoomIn,f.Reader())==1,"explicit trigger zoom remains a viewport action when another Map button has focus");
    window.map=0;Check(!MapCode(window,ZoomIn,f.Reader())&&!MapCode(window,ZoomOut,f.Reader()),"raw zoom gestures cannot escape the active verified Map plugin");
}
std::uintptr_t abiThis=0;NativeMenuNavigation::MapViewRequest abiArguments{};bool abiCursor=true;
unsigned abiCommand=0;
bool abiHidden=false;
#if defined(__i386__)
__attribute__((noinline,thiscall))
#else
__attribute__((noinline))
#endif
void CursorAbi(void* object,bool hidden){abiThis=reinterpret_cast<std::uintptr_t>(object);abiHidden=hidden;}
#if defined(__i386__)
__attribute__((noinline,thiscall))
#else
__attribute__((noinline))
#endif
bool CommandAbi(void* object,unsigned command){abiThis=reinterpret_cast<std::uintptr_t>(object);abiCommand=command;return false;}
#if defined(__i386__)
__attribute__((noinline,thiscall))
#else
__attribute__((noinline))
#endif
void ViewAbi(void* object,float x,float y,float zoom,bool recenter){abiThis=reinterpret_cast<std::uintptr_t>(object);abiArguments={x,y,zoom};abiCursor=recenter;}
void MapZoomBoundsAndAbi(){
    using namespace NativeMenuNavigation;Window window{0,0,0,0x12345678};MapViewRequest request;
    MapViewState state{125.f,-65.f,10000.f,2000.f,51140.f};
    Check(ZoomRequest(window,1,state,request)&&request.zoom==5000.f&&request.x==125.f&&request.y==-65.f,"controller zoom halves native scale and preserves pan even without mouse-hover bit");
    Check(ZoomRequest(window,2,state,request)&&request.zoom==20000.f,"controller zoom out doubles native scale");
    state.zoom=2500;Check(ZoomRequest(window,1,state,request)&&request.zoom==2000,"zoom in clamps to native minimum");
    state.zoom=40000;Check(ZoomRequest(window,2,state,request)&&request.zoom==51140,"zoom out clamps to native maximum");
    state.minimum=0;Check(!ZoomRequest(window,1,state,request),"uninitialized native Map bounds reject");
    state.minimum=2000;state.x=INFINITY;Check(!ZoomRequest(window,1,state,request),"nonfinite native Map pan rejects");
    state.x=125;window.map=0;Check(!ZoomRequest(window,1,state,request),"view calls outside verified active Map reject");window.map=0x12345678;
    Check(ZoomRequest(window,2,state,request),"valid view request restores after rejection");
    state.zoom=10000;
    Check(PanRequest(window,PanUp,state,request)&&request.y==-865&&request.x==125&&request.zoom==10000,"Map pan up preserves zoom and moves the native view centre");
    Check(PanRequest(window,PanRight,state,request)&&request.x==925&&request.y==-65,"Map pan right preserves the other native view axis");
    Check(!PanRequest(window,Confirm,state,request),"non-pan commands cannot be interpreted as viewport movement");
    Check(ZoomRequest(window,2,state,request),"zoom fixture remains independent of pan requests");
#if defined(__i386__)
    std::uintptr_t before=0,after=0;__asm__ __volatile__("movl %%esp,%0":"=r"(before));
#endif
    InvokeMapView(&ViewAbi,window.map,request);
#if defined(__i386__)
    __asm__ __volatile__("movl %%esp,%0":"=r"(after));Check(before==after,"native Map thiscall RET16 restores the caller stack");
#endif
    Check(abiThis==window.map&&abiArguments.x==request.x&&abiArguments.y==request.y&&abiArguments.zoom==request.zoom&&!abiCursor,
          "native view ABI passes this/three floats and disables cursor recenter");
#if defined(__i386__)
    __asm__ __volatile__("movl %%esp,%0":"=r"(before));
#endif
    InvokeMapLegendBack(&CommandAbi,window.map);
#if defined(__i386__)
    __asm__ __volatile__("movl %%esp,%0":"=r"(after));Check(before==after,"native Legend command thiscall RET4 restores the stack");
#endif
    Check(abiThis==window.map&&abiCommand==2,"Legend Back calls actual native restore command2 on its owning Map plugin");
#if defined(__i386__)
    __asm__ __volatile__("movl %%esp,%0":"=r"(before));
#endif
    InvokeCursorVisibility(&CursorAbi,0x12340000,true);
#if defined(__i386__)
    __asm__ __volatile__("movl %%esp,%0":"=r"(after));Check(before==after,"native cursor visibility thiscall RET4 preserves stack");
#endif
    Check(abiThis==0x12340000&&abiHidden,"native cursor visibility receives exact manager and hidden boolean");
}
}
int main(){Windows();Selection();NestedScrollControls();RetailLoadPriorities();StableIntentAndMapBack();MapZoom();MapZoomBoundsAndAbi();std::printf("Native menu navigation: %u checks passed.\n",checks);}

#pragma once
#include "game/core/native_profile.hpp"
#include "native_briefing.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace NativeMenuNavigation {
constexpr unsigned Down=0x100,Up=0x101,Left=0x102,Right=0x103,Confirm=0x104,Back=0x105,TabPrevious=0x106,TabNext=0x107,ZoomIn=0x108,ZoomOut=0x109;
constexpr unsigned PanUp=0x10A,PanDown=0x10B,PanLeft=0x10C,PanRight=0x10D,RestoreMap=0x10E;
constexpr std::uintptr_t DispatchRva=0xB71F0,FocusRva=0xB7D60;
// The Options extension only sets this after verifying and installing its
// hook on this exact dispatcher. Other native signatures remain mandatory.
inline std::atomic<bool> optionsDispatchInstalled{false};
constexpr std::uint32_t WindowKind=0x10002E,ButtonKind=0x80100032,ScrollAreaKind=0x10003B;
bool Available(std::uintptr_t image);
// Engine thread only. The native dispatcher propagates keys through the
// current window's parents/plugins; Back returns from a child before closing
// its parent. No player/HUD is required by front-end or equipment windows.
bool Navigate(std::uintptr_t image,unsigned code,std::uint32_t expectedRoot=0);
void ForgetFocus();
// Game thread only: native cursor visibility follows controller focus until
// genuine mouse movement, without moving the cursor or writing focus fields.
void UpdateControllerOwnership(std::uintptr_t image,bool allow,bool gameplay=false,bool cinematic=false);
// Geometry guards resolve the exact native cursor, never a generic widget.
bool IsCursorGeometry(std::uintptr_t image,std::uintptr_t geometry);
bool ControllerCursorVisibilityChange();
void RestoreCursorVisibility(std::uintptr_t image,std::uintptr_t geometry);
inline unsigned NativeCode(unsigned code){return code==TabPrevious?Left:code==TabNext?Right:code;}
inline bool ValidCode(unsigned code){return code>=Down&&code<=PanRight;}

template<class Read>bool KindOf(std::uint32_t object,std::uint32_t kind,Read read){
    std::uint32_t info=0;std::array<std::uint32_t,32> seen{};
    if(!object||!read(object+0xC,info))return false;
    for(unsigned n=0;info&&n<seen.size();++n){
        for(unsigned i=0;i<n;++i)if(seen[i]==info)return false;
        seen[n]=info;std::uint32_t actual=0;
        if(!read(info+0x23,actual))return false;
        if(actual==kind)return true;
        if(!read(info+0xC,info))return false;
    }
    return false;
}
template<class Read>bool Owned(std::uint32_t widget,std::uint32_t root,Read read,bool structuralScroll=false){
    std::uint32_t geometry=0,rootGeometry=0;
    if(!widget||!root||!read(widget+8,geometry)||!read(root+8,rootGeometry)||!geometry||!rootGeometry)return false;
    std::array<std::uint32_t,16> seen{};
    for(unsigned depth=0;geometry&&depth<seen.size();++depth){
        std::uint32_t flags=0;
        if(!read(geometry+0x3C,flags))return false;
        if(flags&0x800){
            // LoadMenu's ScrollArea is deliberately noninteractive/hidden
            // while its independently enabled save-slot children are live.
            // A hidden row, root or ordinary ancestor still rejects focus.
            std::uint32_t ancestor=0;
            if((!depth&&!structuralScroll)||!read(geometry+0x54,ancestor)||!KindOf(ancestor,ScrollAreaKind,read))return false;
        }
        if(geometry==rootGeometry)return true;
        for(unsigned i=0;i<depth;++i)if(seen[i]==geometry)return false;
        seen[depth]=geometry;
        if(!read(geometry+0x50,geometry))return false;
    }
    return false;
}
// Matches GetActiveWindow4B8110 ->60D170 ->60E380. The linked table's
// active-node pointer at +20 determines the top; the physically last record
// may be an old hidden window and is not the active native window.
template<class Read>bool ActiveReference(std::uintptr_t image,std::uint32_t manager,Read read,std::uint32_t& reference){
    const auto table=manager+0xB0;std::uint32_t type=0,block=0,last=0,node=0,capacity=0,count=0,step=0;
    if(!read(table,type)||type!=NativeProfile::Address(image,0x32C90C)||!read(table+4,block)||!block||!read(table+8,last)||!last||!read(table+0x20,node)||node<4||
       !read(table+0x10,capacity)||!read(table+0x14,count)||!count||count>4096||
       !read(table+0x18,step)||step!=3||!capacity||capacity>384||capacity%step)return false;
    const auto address=node-4;std::array<std::uint32_t,128> seen{};
    for(unsigned n=0;block&&n<seen.size();++n){
        for(unsigned i=0;i<n;++i)if(seen[i]==block)return false;
        seen[n]=block;std::uint32_t used=capacity;
        if(block==last&&!read(block+8,used))return false;
        if(used>capacity||used%step)return false;
        if(address>=block+0x10&&address<block+0x10+used*4&&(address-block-0x10)%(step*4)==0)
            return read(address,reference)&&reference;
        if(block==last||!read(block+4,block))return false;
    }
    return false;
}
// 40D530 resolves ZHANDLE, unlike the geometry ZREF used by window globals.
template<class Read>std::uint32_t MapPlugin(std::uintptr_t image,std::uint32_t handle,std::uint32_t root,Read read){
    std::uint32_t pool=0,generations=0,objects=0,generation=0,object=0,table=0,owner=0;
    if(!handle||!read(NativeProfile::Address(image,0x393DD0),pool)||!read(pool+0x24,generations)||!read(pool+0x28,objects))return 0;
    const auto index=handle&0x3FFFFu;
    if(!read(generations+index*4,generation)||(generation>>18)!=(handle>>18)||!read(objects+index*4,object)||!object||
       !read(object,table)||table!=NativeProfile::Address(image,0x326900)||!read(object+4,owner)||owner!=root)return 0;
    return object;
}
struct Window {std::uint32_t manager=0,root=0,focus=0,map=0;};
template<class Read>bool RootMatches(const Window& window,std::uint32_t expected,Read read){
    if(!expected)return true;
    if(window.root!=(expected&~3u))return false;
    if(!window.map)return !(expected&3u);
    std::uint8_t flags=0;return read(window.map+0x224,flags)&&(flags&3u)==(expected&3u);
}
bool Snapshot(std::uintptr_t image,Window& window);
template<class Read>bool MapEntry(std::uintptr_t image,std::uint32_t plugin,std::uint32_t entry,Read read){
    std::uint32_t table=0,block=0,last=0,capacity=0,count=0,step=0;
    const auto at=plugin+0x138;
    if(!entry||!read(at,table)||table!=NativeProfile::Address(image,0x32C654)||!read(at+4,block)||!block||!read(at+8,last)||!last||
       !read(at+0x10,capacity)||!capacity||capacity>640||capacity%5||!read(at+0x14,count)||count>4096||
       !read(at+0x18,step)||step!=5)return false;
    std::array<std::uint32_t,128> seen{};
    for(unsigned n=0;block&&n<seen.size();++n){
        for(unsigned i=0;i<n;++i)if(seen[i]==block)return false;
        seen[n]=block;std::uint32_t used=capacity;
        if(block==last&&!read(block+8,used))return false;
        if(used>capacity||used%5)return false;
        if(entry>=block+0x10&&entry<block+0x10+used*4&&(entry-block-0x10)%20==0)return true;
        if(block==last||!read(block+4,block))return false;
    }
    return false;
}
template<class Read>bool MapButton(const Window& window,Read read){
    if(!window.map||!window.focus)return false;
    std::uint32_t address=0;std::array<char,10> name{};
    return read(window.focus+4,address)&&read(address,name)&&!std::memcmp(name.data(),"MapButton",10);
}
template<class Read>bool MapCanvas(const Window& window,Read read){
    std::uint8_t flags=0;return window.map&&read(window.map+0x224,flags)&&!(flags&0x83);
}
template<class Read>bool MapView(const Window& window,Read read){return MapButton(window,read)&&MapCanvas(window,read);}
template<class Read>unsigned MapCode(const Window& window,unsigned code,Read read){
    if(code>=PanUp&&code<=PanRight)return MapCanvas(window,read)?code:0;
    // Trigger zoom is a viewport action, separate from confirming a native
    // button. In particular MapButton's own command1 opens the floor picker;
    // replacing its confirmation with raw mouse button1 made floors unreachable.
    if(code==ZoomIn||code==ZoomOut)return MapCanvas(window,read)?(code==ZoomIn?1:2):0;
    if(code==Confirm&&MapButton(window,read)){
        std::uint8_t flags=0;if(!read(window.map+0x224,flags)||(flags&0x80))return 0;
        // The same native MapButton is the Legend's return control. Its
        // command2 restores the saved floor, rather than zooming the legend.
        if(flags&2)return RestoreMap;
    }
    return NativeCode(code);
}
struct MapViewState {float x=0,y=0,zoom=0,minimum=0,maximum=0;};
struct MapViewRequest {float x=0,y=0,zoom=0;};
inline bool ZoomRequest(const Window& window,unsigned rawCode,const MapViewState& state,MapViewRequest& output){
    if(!window.map||(rawCode!=1&&rawCode!=2)||!std::isfinite(state.x)||!std::isfinite(state.y)||
       !std::isfinite(state.zoom)||!std::isfinite(state.minimum)||!std::isfinite(state.maximum)||
       state.zoom<=0||state.minimum<=0||state.maximum<state.minimum)return false;
    output={state.x,state.y,std::clamp(rawCode==1?state.zoom*.5f:state.zoom*2.f,state.minimum,state.maximum)};
    return true;
}
inline bool PanRequest(const Window& window,unsigned code,const MapViewState& state,MapViewRequest& output){
    if(code<PanUp||code>PanRight||!ZoomRequest(window,1,state,output))return false;
    output={state.x,state.y,state.zoom};const float step=state.zoom*.08f;
    if(code==PanUp)output.y-=step;else if(code==PanDown)output.y+=step;
    else if(code==PanLeft)output.x-=step;else output.x+=step;
    return std::isfinite(output.x)&&std::isfinite(output.y);
}
#if defined(__i386__)
using MapViewMethod=void(__attribute__((thiscall))*)(void*,float,float,float,bool);
using MapCommandMethod=bool(__attribute__((thiscall))*)(void*,unsigned);
using CursorMethod=void(__attribute__((thiscall))*)(void*,bool);
#else
using MapViewMethod=void(*)(void*,float,float,float,bool);
using MapCommandMethod=bool(*)(void*,unsigned);
using CursorMethod=void(*)(void*,bool);
#endif
inline void InvokeMapView(MapViewMethod call,std::uintptr_t plugin,const MapViewRequest& request){
    call(reinterpret_cast<void*>(plugin),request.x,request.y,request.zoom,false);
}
inline void InvokeMapLegendBack(MapCommandMethod call,std::uintptr_t plugin){call(reinterpret_cast<void*>(plugin),2);}
inline void InvokeCursorVisibility(CursorMethod call,std::uintptr_t manager,bool hidden){call(reinterpret_cast<void*>(manager),hidden);}
template<class Read,class Resolve>bool Capture(std::uintptr_t image,Read read,Resolve resolve,Window& output){
    std::uint32_t engine=0,database=0,reference=0,unused=0,map=0,table=0;
    if(!read(NativeProfile::Address(image,0x393DDC),engine)||!read(engine+0xA5,database)||
       !NativeBriefing::ReferenceGlobals(database,read,reference,unused,false,&map))return false;
    Window next{};next.manager=resolve(database,reference);
    if(!next.manager||!read(next.manager,table)||table!=NativeProfile::Address(image,0x31CC18)||!ActiveReference(image,next.manager,read,reference))return false;
    next.root=resolve(database,reference);
    if(!KindOf(next.root,WindowKind,read)||!Owned(next.root,next.manager,read)||!read(next.manager+0x50,next.focus))return false;
    if(next.focus&&(!KindOf(next.focus,WindowKind,read)||!Owned(next.focus,next.root,read)))next.focus=0;
    if(next.focus&&KindOf(next.focus,ButtonKind,read)){
        std::uint8_t state=0;std::uint32_t owner=0;
        if(!read(next.focus+0x58,state)||(state&3)!=1||!read(next.focus+0x48,owner)||owner!=next.manager)next.focus=0;
    }
    next.map=MapPlugin(image,map,next.root,read);
    output=next;return true;
}
struct Control {std::uint32_t object=0,order=0;bool back=false;std::uint32_t parentControl=0;bool selectable=true;};
struct Controls {std::array<Control,128> values{};unsigned count=0;};
// A mouse hover may replace ZWindows' focus between controller samples.
// Remember only a focus that a controller command actually established, in
// this exact native window. Never guess the first control on Confirm.
struct FocusMemory {
    std::uint32_t manager=0,root=0,focus=0;
    std::uint32_t mouseX=0,mouseY=0;bool pointerValid=false;
    void Clear(){manager=root=focus=0;pointerValid=false;}
    void Remember(const Window& window){manager=window.manager;root=window.root;focus=window.focus;}
    void Remember(const Window& window,std::uint32_t x,std::uint32_t y){Remember(window);mouseX=x;mouseY=y;pointerValid=true;}
    bool PointerUnchanged(std::uint32_t x,std::uint32_t y)const{return pointerValid&&mouseX==x&&mouseY==y;}
    std::uint32_t Restore(const Window& window,const Controls& controls)const{
        if(manager!=window.manager||root!=window.root||!focus)return 0;
        for(unsigned i=0;i<controls.count;++i)if(controls.values[i].object==focus&&controls.values[i].selectable)return focus;
        return 0;
    }
};
inline bool SameReleaseTarget(const Window& before,const Window& after){
    return before.manager==after.manager&&before.root==after.root&&before.focus&&before.focus==after.focus;
}
enum class MapBackAction {CloseWindow,CloseFloors,RestoreMap,Reject};
inline MapBackAction MapBack(unsigned flags,bool savedMapValid){
    if(flags&0x80)return MapBackAction::Reject; // native transition lock
    if(flags&1)return MapBackAction::CloseFloors;
    if(flags&2)return savedMapValid?MapBackAction::RestoreMap:MapBackAction::Reject;
    return MapBackAction::CloseWindow;
}
inline bool BackName(const std::array<char,64>& name){
    unsigned at=0;while(at+1<name.size()&&name[at]>='0'&&name[at]<='9')++at;
    const auto* s=name.data()+at;
    return !std::strcmp(s,"Back")||!std::strcmp(s,"Cancel")||!std::strcmp(s,"Return");
}
template<class Read>bool Collect(std::uintptr_t image,const Window& window,Read read,Controls& output){
    struct Node{std::uint32_t object;unsigned depth;std::uint32_t parentControl;};std::array<Node,256> pending{};
    std::array<std::uint32_t,256> seen{};unsigned used=1,scanned=0;pending[0]={window.root,0,0};Controls next{};
    while(used){const auto node=pending[--used];if(node.depth>8||scanned==seen.size())return false;
        for(unsigned i=0;i<scanned;++i)if(seen[i]==node.object)return false;
        seen[scanned++]=node.object;std::uint32_t table=0;
        if(!read(node.object,table))return false;
        const bool button=KindOf(node.object,ButtonKind,read);
        if(button){
            const bool scroll=KindOf(node.object,ScrollAreaKind,read);
            // Structural scroll containers may carry0800 themselves. Their
            // actual enabled rows have separate visibility and state checks.
            if(!Owned(node.object,window.root,read,scroll))continue;
            std::uint8_t state=0;std::uint32_t owner=0,address=0,order=0;std::array<char,64> name{};
            if(!read(node.object+0x58,state)||!read(node.object+0x48,owner)||!read(node.object+0x54,order)||!read(node.object+4,address))return false;
            if(owner!=window.manager)continue;
            const bool selectable=(state&3)==1&&Owned(node.object,window.root,read);
            if(selectable||scroll){
                if(next.count==next.values.size())return false;
                // Names are optional for selection; Back fallback needs a
                // complete native identifier, never a localized caption.
                const bool named=read(address,name)&&std::memchr(name.data(),0,name.size());
                next.values[next.count++]={node.object,order,selectable&&named&&BackName(name),node.parentControl,selectable};
            }else continue;
        }
        // 80100032 is ZCONTROL, which also includes ZScrollArea (10003B).
        // Its Load/Save rows live below the control's ordinary window child
        // list. Treating every control as a leaf makes those rows unreachable.
        if(!KindOf(node.object,WindowKind,read)&&table!=NativeProfile::Address(image,0x31C3E0))continue;
        std::uint32_t count=0,geometry=0,parentGeometry=0;
        if(!read(node.object+0x3C,count)||count>256||!read(node.object+0x40,geometry)||!read(node.object+8,parentGeometry))return false;
        for(unsigned i=0;i<count;++i){std::uint32_t parent=0,child=0;
            if(!geometry||!read(geometry+0x50,parent)||parent!=parentGeometry||!read(geometry+0x54,child)||!child||used==pending.size())return false;
            pending[used++]={child,node.depth+1,button?node.object:node.parentControl};if(!read(geometry+0x60,geometry))return false;
        }
    }
    std::stable_sort(next.values.begin(),next.values.begin()+next.count,[](const auto& a,const auto& b){return a.order<b.order;});
    output=next;return true;
}
inline std::uint32_t NavigationTarget(const Controls& controls,unsigned index,bool forward,unsigned depth=0){
    if(index>=controls.count||depth>=8)return 0;
    if(controls.values[index].selectable)return controls.values[index].object;
    for(unsigned step=0;step<controls.count;++step){const auto at=forward?step:controls.count-1-step;
        if(controls.values[at].parentControl==controls.values[index].object){
            const auto child=NavigationTarget(controls,at,forward,depth+1);if(child)return child;
        }
    }
    return 0;
}
inline std::uint32_t ContainerEntry(const Controls& controls,std::uint32_t focus,unsigned code){
    if(!focus||(code!=Down&&code!=Up))return 0;
    const bool forward=code==Down;
    for(unsigned step=0;step<controls.count;++step){const auto at=forward?step:controls.count-1-step;
        if(controls.values[at].parentControl==focus){const auto child=NavigationTarget(controls,at,forward);if(child)return child;}
    }
    return 0;
}
inline std::uint32_t Fallback(const Controls& controls,std::uint32_t focus,unsigned code){
    if(code==Back){for(unsigned i=0;i<controls.count;++i)if(controls.values[i].back)return controls.values[i].object;return 0;}
    if(code==Confirm||code>=ZoomIn||!ValidCode(code)||!controls.count)return 0;
    unsigned index=controls.count;for(unsigned i=0;i<controls.count;++i)if(controls.values[i].object==focus)index=i;
    const bool forward=code==Down||code==Right||code==TabNext;
    if(index==controls.count){
        for(unsigned step=0;step<controls.count;++step){const auto at=forward?step:controls.count-1-step;
            if(!controls.values[at].parentControl){const auto target=NavigationTarget(controls,at,forward);if(target)return target;}
        }
        return 0;
    }
    const bool vertical=code==Down||code==Up;
    if(vertical){
        const auto child=ContainerEntry(controls,focus,code);
        if(child)return child; // entering the selected native scroll container
    }else if(controls.values[index].parentControl){
        // Horizontal/tab navigation leaves the row list for the containing
        // window's buttons. Row priorities are local to their own container.
        for(unsigned depth=0;depth<8&&controls.values[index].parentControl;++depth){
            unsigned parent=controls.count;
            for(unsigned i=0;i<controls.count;++i)if(controls.values[i].object==controls.values[index].parentControl)parent=i;
            if(parent==controls.count)break;
            index=parent;
        }
    }
    const auto parent=controls.values[index].parentControl;
    unsigned first=controls.count,last=controls.count,previous=controls.count,next=controls.count;
    for(unsigned i=0;i<controls.count;++i)if(controls.values[i].parentControl==parent&&NavigationTarget(controls,i,forward)){
        if(first==controls.count)first=i;
        last=i;if(i<index)previous=i;if(i>index&&next==controls.count)next=i;
    }
    const unsigned target=forward?(next!=controls.count?next:first):(previous!=controls.count?previous:last);
    return target<controls.count&&target!=index?NavigationTarget(controls,target,forward):0;
}
}

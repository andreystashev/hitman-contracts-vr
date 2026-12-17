#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "native_menu_navigation.hpp"
#include <cstdio>
static_assert(sizeof(void*)==4,"Native Contracts menus are x86");
namespace {
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T count=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&count)&&count==sizeof(value);}
auto Reader(){return [](std::uintptr_t at,auto& value){return Read(at,value);};}
bool Signatures(std::uintptr_t image){
    if(!NativeBriefing::CheckSignatures(image,Reader()))return false;
    const NativeBriefing::Signature expected[]={
        {NativeMenuNavigation::DispatchRva,16,{0x83,0xEC,0x14,0x8B,0x44,0x24,0x1C,0x53,0x8B,0x5C,0x24,0x1C,0x56,0x8B,0x74,0x24}},
        {0xB727B,3,{0xC2,0x10,0}},
        {0xB8110,16,{0x83,0xEC,0x0C,0x56,0x8D,0xB1,0xB0,0,0,0,0x33,0xC0,0x85,0xF6,0x74,0x18}},
        {0xB814A,5,{0x5E,0x83,0xC4,0x0C,0xC3}},
        {0x20E380,15,{0x8B,0x44,0x24,4,0x8B,0x10,0x85,0xD2,0x75,5,0x8B,0x51,0x20,0xEB,2}}
    };
    for(const auto& signature:expected){
        if(signature.rva==NativeMenuNavigation::DispatchRva&&NativeMenuNavigation::optionsDispatchInstalled.load())continue;
        if(!NativeProfile::Match(image,signature.rva,signature.bytes.data(),signature.count,Reader()))return false;
    }
    return true;
}
bool ReadWindow(std::uintptr_t image,NativeMenuNavigation::Window& window){
    using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    return NativeMenuNavigation::Capture(image,Reader(),[image](std::uint32_t database,std::uint32_t ref){return reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),ref);},window);
}
bool MapZoomSignatures(std::uintptr_t image){
    const std::array<unsigned char,11> prefix{{0x83,0xEC,0x38,0x53,0x55,0x56,0x8B,0xF1,0x8B,0x46,0x48}};
    const std::array<unsigned char,16> tail{{0x5F,0x89,0x96,8,2,0,0,0x5E,0x5D,0x5B,0x83,0xC4,0x38,0xC2,0x10,0}};
    return NativeProfile::Match(image,0x163DF0,prefix.data(),prefix.size())&&NativeProfile::Match(image,0x16408A,tail.data(),tail.size());
}
bool ChangeMapView(std::uintptr_t image,const NativeMenuNavigation::Window& window,unsigned rawCode){
    NativeMenuNavigation::MapViewState state{};NativeMenuNavigation::MapViewRequest request{};
    if(!window.map||!MapZoomSignatures(image)||!Read(window.map+0x194,state.x)||!Read(window.map+0x198,state.y)||
       !Read(window.map+0x208,state.zoom)||!Read(window.map+0x1C8,state.minimum)||!Read(window.map+0x1D4,state.maximum)||
       !(rawCode>=NativeMenuNavigation::PanUp?
           NativeMenuNavigation::PanRequest(window,rawCode,state,request):NativeMenuNavigation::ZoomRequest(window,rawCode,state,request)))return false;
    // Native563DF0 uses these three geometry references without null checks.
    using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    std::uint32_t engine=0,database=0;
    if(!Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0xA5,database))return false;
    for(const auto offset:{0x48u,0x54u,0x68u}){
        std::uint32_t reference=0,geometry=0;
        if(!Read(window.map+offset,reference)||!reference)return false;
        const auto entity=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
        if(!entity||!Read(entity+8,geometry)||!geometry)return false;
    }
    // 5623EE sets hover bit10 only after mouse viewport hit-testing. A
    // controller focus has no mouse hover; call the exact same bounded native
    // SetView used by563AE0/5639A0 and preserve its camera/zoom animation.
    // The final false argument avoids the native optional cursor recenter.
    NativeMenuNavigation::InvokeMapView(reinterpret_cast<NativeMenuNavigation::MapViewMethod>(NativeProfile::Address(image,0x163DF0)),window.map,request);
    return true;
}
void Focus(std::uintptr_t image,std::uint32_t manager,std::uint32_t target){
    using Method=void(__thiscall*)(void*,std::uint32_t);
    reinterpret_cast<Method>(NativeProfile::Address(image,NativeMenuNavigation::FocusRva))(reinterpret_cast<void*>(manager),target);
}
bool ScrollButtonRow(std::uintptr_t image,const NativeMenuNavigation::Controls& controls,std::uint32_t focus){
    std::uint32_t table=0;
    if(!Read(focus,table)||table!=NativeProfile::Address(image,0x325E38))return false;
    for(unsigned i=0;i<controls.count;++i){const auto& row=controls.values[i];
        if(row.object==focus&&row.selectable&&row.parentControl)
            return NativeMenuNavigation::KindOf(row.parentControl,NativeMenuNavigation::ScrollAreaKind,Reader());
    }
    return false;
}
bool LinkedLoadRowArrow(std::uintptr_t image,const NativeMenuNavigation::Window& window,unsigned code){
    if(code!=NativeMenuNavigation::Up&&code!=NativeMenuNavigation::Down)return false;
    std::uint32_t nameAddress=0,table=0,reference=0,engine=0,database=0;std::array<char,64> name{};
    if(!Read(window.root+4,nameAddress)||!Read(nameAddress,name)||std::memcmp(name.data(),"LoadMenu",9)||
       !Read(window.focus,table)||table!=NativeProfile::Address(image,0x325E38)||!Read(window.focus+4,nameAddress)||!Read(nameAddress,name)||
       std::memcmp(name.data(),"Slot",4))return false;
    unsigned at=name[4]==' '?5:4;
    if(name[at]<'0'||name[at]>'9')return false;
    while(at<name.size()&&name[at]>='0'&&name[at]<='9')++at;
    if(at==name.size()||name[at]||!Read(window.focus+(code==NativeMenuNavigation::Up?0x6C:0x70),reference)||!reference||
       !Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0xA5,database)||!database)return false;
    using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    const auto target=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
    std::uint8_t state=0;std::uint32_t owner=0,sourceGeometry=0,targetGeometry=0,sourceParent=0,targetParent=0,container=0;
    // Native4B9740 skips bit2 (disabled), but intentionally accepts hidden
    // state0 sentinel slots. They scroll data without remaining selectable.
    // Require the same live row container instead of treating a hidden
    // sentinel as an ordinary selectable/fallback row.
    return target&&target!=window.focus&&Read(target,table)&&table==NativeProfile::Address(image,0x325E38)&&
        Read(target+0x58,state)&&!(state&2)&&Read(target+0x48,owner)&&owner==window.manager&&
        Read(window.focus+8,sourceGeometry)&&sourceGeometry&&Read(target+8,targetGeometry)&&targetGeometry&&
        Read(sourceGeometry+0x50,sourceParent)&&sourceParent&&Read(targetGeometry+0x50,targetParent)&&sourceParent==targetParent&&
        Read(sourceParent+0x54,container)&&container&&NativeMenuNavigation::Owned(container,window.root,Reader(),
            NativeMenuNavigation::KindOf(container,NativeMenuNavigation::ScrollAreaKind,Reader()));
}
void Trace(const char* stage,unsigned code,const NativeMenuNavigation::Window& window,bool handled=false,std::uint32_t target=0,unsigned count=0,bool scrollRow=false){
    static FILE* file=[]()->FILE*{wchar_t path[32768]{};const auto length=GetEnvironmentVariableW(L"CONTRACTS_VR_MENU_TRACE",path,32768);
        return length&&length<32768?_wfopen(path,L"ab"):nullptr;}();
    if(!file)return;
    std::uint32_t raw=0;Read(window.manager+0x50,raw);
    std::fprintf(file,"{\"tick\":%lu,\"stage\":\"%s\",\"code\":%u,\"manager\":%u,\"root\":%u,\"focus\":%u,\"rawFocus\":%u,\"handled\":%s,\"target\":%u,\"count\":%u,\"scrollRow\":%s}\n",
        GetTickCount(),stage,code,window.manager,window.root,window.focus,raw,handled?"true":"false",target,count,scrollRow?"true":"false");
    std::fflush(file);
}
bool Tap(std::uintptr_t image,const NativeMenuNavigation::Window& window,unsigned code){
    using Dispatch=bool(__thiscall*)(void*,unsigned,unsigned,unsigned,std::uint32_t);
    auto call=reinterpret_cast<Dispatch>(NativeProfile::Address(image,NativeMenuNavigation::DispatchRva));
    const bool handled=call(reinterpret_cast<void*>(window.manager),4,code,0,window.focus);
    NativeMenuNavigation::Window after{};
    if(ReadWindow(image,after)&&NativeMenuNavigation::SameReleaseTarget(window,after)){
        Trace("release",code,after,handled,window.focus);
        call(reinterpret_cast<void*>(window.manager),0x10,code,0,window.focus);
    }else Trace("release_skipped",code,after,handled,window.focus);
    return handled;
}
NativeMenuNavigation::FocusMemory controllerFocus;
struct CursorOwnership {std::uintptr_t image=0;std::uint32_t manager=0,root=0,reference=0;bool previousHidden=false;} cursorOwnership;
struct CursorState {std::uint32_t manager=0,reference=0,geometry=0;bool hidden=false;};
bool controllerCursorChange=false;
bool CursorMethod(std::uintptr_t image){
    const std::array<unsigned char,12> expected{{0x56,0x8B,0xF1,0x8B,0x46,0x58,0x8B,0x0D,0xDC,0x3D,0x79,0}};
    const std::array<unsigned char,3> tail{{0xC2,4,0}};
    return NativeProfile::Match(image,0xB78D0,expected.data(),expected.size())&&NativeProfile::Match(image,0xB7908,tail.data(),tail.size());
}
void SetCursor(std::uintptr_t image,std::uint32_t manager,bool hidden){
    const bool previous=controllerCursorChange;controllerCursorChange=true;
    NativeMenuNavigation::InvokeCursorVisibility(reinterpret_cast<NativeMenuNavigation::CursorMethod>(NativeProfile::Address(image,0xB78D0)),manager,hidden);
    controllerCursorChange=previous;
}
bool CaptureCursor(std::uintptr_t image,CursorState& result){
    std::uint32_t engine=0,database=0,windows=0,unused=0,table=0;unsigned char hidden=0;
    if(!CursorMethod(image)||!Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0xA5,database)||
       !NativeBriefing::ReferenceGlobals(database,Reader(),windows,unused,false))return false;
    using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    const auto resolve=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0));
    CursorState next{};next.manager=resolve(reinterpret_cast<void*>(database),windows);
    if(!next.manager||!Read(next.manager,table)||table!=NativeProfile::Address(image,0x31CC18)||
       !Read(next.manager+0x58,next.reference)||!next.reference||!Read(next.manager+0x5E3,hidden)||hidden>1||
       !resolve(reinterpret_cast<void*>(database),next.reference))return false;
    // Native window cleanup can Show the entity directly without changing
    // the manager's cached boolean. Inspect the actual geometry visibility.
    const auto entity=resolve(reinterpret_cast<void*>(database),next.reference);std::uint32_t geometry=0,flags=0;
    if(!Read(entity+8,geometry)||!geometry||!Read(geometry+0x3C,flags))return false;
    next.geometry=geometry;next.hidden=hidden!=0&&(flags&0x800)!=0;result=next;return true;
}
void ReleaseCursor(){
    const auto old=cursorOwnership;cursorOwnership={};CursorState cursor{};NativeMenuNavigation::Window current{};
    // Closing Map hides its cursor through the native window cleanup. A
    // previous visible-menu snapshot is not authority to Show that cursor
    // again in gameplay (or in a different window using the same manager).
    if(old.manager&&old.root&&CaptureCursor(old.image,cursor)&&cursor.manager==old.manager&&cursor.reference==old.reference&&
       cursor.hidden&&ReadWindow(old.image,current)&&current.manager==old.manager&&current.root==old.root)
        SetCursor(old.image,old.manager,old.previousHidden);
}
void RememberFocus(const NativeMenuNavigation::Window& window){
    std::uint32_t x=0,y=0;
    if(Read(window.manager+0x64,x)&&Read(window.manager+0x68,y))controllerFocus.Remember(window,x,y);else controllerFocus.Clear();
}
bool BackFromMap(std::uintptr_t image,const NativeMenuNavigation::Window& window,bool& consumed){
    consumed=false;unsigned char flags=0;std::uint32_t saved=0;
    if(!window.map)return true;
    if(!Read(window.map+0x224,flags)||!Read(window.map+0x22E,saved))return false;
    bool savedValid=NativeMenuNavigation::MapEntry(image,window.map,saved,Reader());
    if(savedValid){
        using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
        std::uint32_t engine=0,database=0,reference=0,geometry=0;
        savedValid=Read(NativeProfile::Address(image,0x393DDC),engine)&&Read(engine+0xA5,database)&&database&&Read(saved+4,reference)&&reference;
        if(savedValid){const auto entity=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
            savedValid=entity&&Read(entity+8,geometry)&&geometry;}
    }
    const auto action=NativeMenuNavigation::MapBack(flags,savedValid);
    if(action==NativeMenuNavigation::MapBackAction::CloseWindow)return true;
    if(action==NativeMenuNavigation::MapBackAction::Reject)return false;
    const std::array<unsigned char,12> closePrefix{{0x83,0xEC,0x0C,0x57,0x8B,0xF9,0xF6,0x87,0x24,2,0,0}};
    const std::array<unsigned char,12> commandPrefix{{0x83,0xEC,0x0C,0x56,0x8B,0xF1,0x8A,0x86,0x24,2,0,0}};
    if(action==NativeMenuNavigation::MapBackAction::CloseFloors){
        const std::array<unsigned char,5> tail{{0x5F,0x83,0xC4,0x0C,0xC3}};
        if(!NativeProfile::Match(image,0x1636B0,closePrefix.data(),closePrefix.size())||!NativeProfile::Match(image,0x163785,tail.data(),tail.size()))return false;
        using Method=void(__thiscall*)(void*);
        reinterpret_cast<Method>(NativeProfile::Address(image,0x1636B0))(reinterpret_cast<void*>(window.map));
    }else{
        const std::array<unsigned char,7> tail{{0x5E,0x83,0xC4,0x0C,0xC2,4,0}};
        if(!NativeProfile::Match(image,0x163790,commandPrefix.data(),commandPrefix.size())||!NativeProfile::Match(image,0x16390E,tail.data(),tail.size()))return false;
        // Native command2 restores the actual saved floor and legend/camera
        // state through564760. Escape105 instead pops the entire Map window.
        NativeMenuNavigation::InvokeMapLegendBack(reinterpret_cast<NativeMenuNavigation::MapCommandMethod>(NativeProfile::Address(image,0x163790)),window.map);
    }
    consumed=true;return true;
}
}
bool NativeMenuNavigation::Available(std::uintptr_t image){Window window{};return Signatures(image)&&ReadWindow(image,window);}
void NativeMenuNavigation::ForgetFocus(){controllerFocus.Clear();}
bool NativeMenuNavigation::Snapshot(std::uintptr_t image,Window& window){
    if(!Signatures(image)||!ReadWindow(image,window)){controllerFocus.Clear();return false;}
    if(controllerFocus.manager!=window.manager||controllerFocus.root!=window.root)controllerFocus.Clear();
    return true;
}
bool NativeMenuNavigation::Navigate(std::uintptr_t image,unsigned code,std::uint32_t expectedRoot){
    if(!ValidCode(code)||!Signatures(image))return false;
    Window window{};if(!ReadWindow(image,window))return false;
    if(!RootMatches(window,expectedRoot,Reader()))return false;
    if(code==Back){bool consumed=false;if(!BackFromMap(image,window,consumed))return false;
        if(consumed){Window next{};if(ReadWindow(image,next))RememberFocus(next);else controllerFocus.Clear();return true;}}
    Controls controls{};const bool listed=Collect(image,window,Reader(),controls);
    Trace("begin",code,window,false,0,listed?controls.count:0);
    {
        std::uint32_t x=0,y=0;
        if(!Read(window.manager+0x64,x)||!Read(window.manager+0x68,y)||!controllerFocus.PointerUnchanged(x,y))controllerFocus.Clear();
        const auto intended=listed?controllerFocus.Restore(window,controls):0;
        if(intended&&intended!=window.focus){
            Focus(image,window.manager,intended);Window restored{};
            if(!ReadWindow(image,restored)){controllerFocus.Clear();return true;}
            const bool same=restored.manager==window.manager&&restored.root==window.root;
            window=restored;RememberFocus(window);
            if(!same)return true;
        }
    }
    const auto effective=MapCode(window,code,Reader());
    if(!effective)return false;
    if(effective==RestoreMap){bool consumed=false;const bool changed=BackFromMap(image,window,consumed)&&consumed;
        Window next{};if(changed&&ReadWindow(image,next))RememberFocus(next);return changed;}
    if(effective==1||effective==2||(effective>=PanUp&&effective<=PanRight)){
        const bool changed=ChangeMapView(image,window,effective);if(changed)RememberFocus(window);return changed;
    }
    if(!window.focus){
        const auto first=listed?Fallback(controls,0,code):0;
        if(!first)return false;
        Focus(image,window.manager,first);Window focused{};
        if(!ReadWindow(image,focused)){controllerFocus.Clear();return true;}
        const bool same=focused.manager==window.manager&&focused.root==window.root;
        window=focused;RememberFocus(window);
        if(!same)return true;
        // A navigation step first restores the native focus; it must not
        // jump two entries merely because the prior focus was stale.
        if(code!=Confirm&&code!=Back)return true;
    }
    if(listed){
        const auto child=ContainerEntry(controls,window.focus,code);
        if(child){
            Focus(image,window.manager,child);Window focused{};
            if(ReadWindow(image,focused))RememberFocus(focused);else controllerFocus.Clear();
            return true;
        }
    }
    // A native Load row can scroll its caption data through a sentinel and
    // return to the same recycled focus object. Its valid native neighbor is
    // an intentional graph edge, not a missing focus change to bridge.
    const bool linkedArrow=LinkedLoadRowArrow(image,window,effective);
    const auto original=window;const bool handled=Tap(image,window,effective);
    Window after{};if(!ReadWindow(image,after)){controllerFocus.Clear();return true;}
    Trace("after_tap",code,after,handled);
    RememberFocus(after);
    if(after.manager!=original.manager||after.root!=original.root||after.focus!=original.focus)return true;
    if(effective==Confirm||handled||linkedArrow)return true;
    bool scrollRow=false;
    if(listed&&!after.map&&ScrollButtonRow(image,controls,after.focus)){
        Controls current{};
        // A consumed native scroll callback may refresh slot visibility.
        // Never focus a row that it just disabled using the pre-Tap list.
        if(Collect(image,after,Reader(),current)){controls=current;scrollRow=ScrollButtonRow(image,controls,after.focus);}
    }
    // Preserve the established Objectives fallback order (rows,Details,Back).
    std::uint32_t target=scrollRow?Fallback(controls,after.focus,code):0;
    std::uint32_t table=0;
    if(!target&&code!=Back&&Read(after.root,table)&&table==NativeProfile::Address(image,0x31E918)){
        NativeBriefing::Window briefing{after.manager,after.root,after.focus};
        target=NativeBriefing::Fallback(briefing,NativeCode(code),image,Reader());
    }
    if(!target&&listed)target=Fallback(controls,after.focus,code);
    Trace("fallback",code,after,handled,target,controls.count,scrollRow);
    if(!target)return true;
    Focus(image,after.manager,target);
    Trace("after_focus",code,after,handled,target,controls.count,scrollRow);
    // Native focus notifications may immediately select another row/window
    // (for example a recycled scroll-list sentinel). Remember the actual
    // callback result, not the requested pointer, before the next command.
    Window focused{};
    if(!ReadWindow(image,focused)){controllerFocus.Clear();return true;}
    RememberFocus(focused);Trace("focus_result",code,focused,handled,target,controls.count,scrollRow);
    if(code==Back&&focused.manager==after.manager&&focused.root==after.root&&focused.focus==target)Tap(image,focused,Confirm);
    return true;
}
void NativeMenuNavigation::UpdateControllerOwnership(std::uintptr_t image,bool allow,bool gameplay,bool cinematic){
    if(!allow&&!gameplay&&!cinematic){controllerFocus.Clear();ReleaseCursor();return;}
    if((gameplay||cinematic)&&cursorOwnership.image==image&&cursorOwnership.manager&&!cursorOwnership.root){
        CursorState cursor{};
        if(CaptureCursor(image,cursor)&&cursor.manager==cursorOwnership.manager&&cursor.reference==cursorOwnership.reference){
            if(!cursor.hidden)SetCursor(image,cursorOwnership.manager,true);
            return;
        }
        cursorOwnership={};
    }
    if(cinematic){
        // A native window can remain underneath a playing movie. Never
        // restore that window's old visible cursor over the cinematic image.
        controllerFocus.Clear();cursorOwnership={};CursorState cursor{};
        if(CaptureCursor(image,cursor)){
            cursorOwnership={image,cursor.manager,0,cursor.reference,cursor.hidden};
            if(!cursor.hidden)SetCursor(image,cursor.manager,true);
        }
        return;
    }
    Window window{};std::uint32_t x=0,y=0,reference=0;
    const bool activeWindow=ReadWindow(image,window);
    if(gameplay&&!activeWindow){
        controllerFocus.Clear();ReleaseCursor();CursorState cursor{};
        if(CaptureCursor(image,cursor)){
            // This is the game's own resolved native cursor, never the
            // desktop pointer. No menu is open to inherit a visible cursor.
            cursorOwnership={image,cursor.manager,0,cursor.reference,cursor.hidden};
            if(!cursor.hidden)SetCursor(image,cursor.manager,true);
        }
        return;
    }
    if(!allow||!activeWindow||controllerFocus.manager!=window.manager||controllerFocus.root!=window.root||
       !Read(window.manager+0x64,x)||!Read(window.manager+0x68,y)||!controllerFocus.PointerUnchanged(x,y)){
        controllerFocus.Clear();ReleaseCursor();return;
    }
    if(cursorOwnership.manager==window.manager&&cursorOwnership.root==window.root){
        CursorState cursor{};
        if(CaptureCursor(image,cursor)&&cursor.manager==window.manager&&cursor.reference==cursorOwnership.reference&&!cursor.hidden)
            SetCursor(image,window.manager,true);
        return;
    }
    ReleaseCursor();unsigned char hidden=0;std::uint32_t engine=0,database=0;
    if(!CursorMethod(image)||!Read(window.manager+0x58,reference)||!reference||!Read(window.manager+0x5E3,hidden)||hidden>1||
       !Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0xA5,database))return;
    using Resolve=std::uint32_t(__thiscall*)(void*,std::uint32_t);
    if(!reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference))return;
    cursorOwnership={image,window.manager,window.root,reference,hidden!=0};SetCursor(image,window.manager,true);
}
bool NativeMenuNavigation::IsCursorGeometry(std::uintptr_t image,std::uintptr_t geometry){
    CursorState cursor{};return geometry&&CaptureCursor(image,cursor)&&geometry==cursor.geometry;
}
bool NativeMenuNavigation::ControllerCursorVisibilityChange(){return controllerCursorChange;}
void NativeMenuNavigation::RestoreCursorVisibility(std::uintptr_t image,std::uintptr_t geometry){
    CursorState cursor{};
    if(geometry&&CaptureCursor(image,cursor)&&geometry==cursor.geometry)SetCursor(image,cursor.manager,false);
}

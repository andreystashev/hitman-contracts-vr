#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include "game/hud/inventory_wheel.hpp"
#include "host/action_gesture.hpp"

// Independent small x86/x64 UI bridge. No changes to the stereo-frame ABI.
namespace NativeUIIPC {
constexpr std::uint32_t Magic=0x49554348,Version=7;
constexpr std::uint32_t Enabled=1,Cinematic=2;
constexpr std::uint32_t Scope=4,Binocular=8,Inventory=0x10,Map=0x20,MapModeMask=0x300;
constexpr std::uint32_t NativeWrist=0x400;
constexpr std::uint32_t RadialInventory=0x800;
constexpr std::uint32_t InventoryFocused=0x10000;
constexpr std::uint32_t ActionHints=0x20000;
constexpr std::uint32_t FullMenu=0x40000,CentredMenu=0x80000,Dialogue=0x100000;
constexpr std::uint32_t MainMenu=0x200000,MissionEquipment=0x400000,ResizedMenu=0x800000;
constexpr unsigned ActionRows=7,ActionCaptionLength=160;
struct Actions {
    std::uint32_t valid=0,open=0,serial=0,total=0,selected=0,first=0,count=0;
    wchar_t caption[ActionRows][ActionCaptionLength]{};
};
inline bool ValidActions(const Actions& a){
    if(!a.valid||!a.open||!a.serial||!a.total||a.total>128||a.selected>=a.total||
       !a.count||a.count>ActionRows||a.first+a.count>a.total||a.selected<a.first||a.selected>=a.first+a.count)return false;
    for(unsigned i=0;i<a.count;++i)if(!a.caption[i][0]||!std::wmemchr(a.caption[i],0,ActionCaptionLength))return false;
    return true;
}
enum class Command:std::uint32_t {None,Briefing,OpenBriefing,CloseBriefing,ActionPrevious,ActionNext,
    MenuUp,MenuDown,MenuLeft,MenuRight,MenuConfirm,MenuBack,MenuTabPrevious,MenuTabNext,MenuZoomIn,MenuZoomOut,
    MapPanUp,MapPanDown,MapPanLeft,MapPanRight,OpticExit,
    BriefingUp=MenuUp,BriefingDown=MenuDown,BriefingLeft=MenuLeft,BriefingRight=MenuRight,BriefingSelect=MenuConfirm};
inline int ActionDirection(Command command){
    return command==Command::ActionPrevious?-1:command==Command::ActionNext?1:0;
}
constexpr unsigned BriefingNavigationCode(Command command){
    switch(command){
    case Command::BriefingUp:return 0x101;
    case Command::BriefingDown:return 0x100;
    case Command::BriefingLeft:return 0x102;
    case Command::BriefingRight:return 0x103;
    case Command::BriefingSelect:return 0x104;
    default:return 0;
    }
}
constexpr unsigned MenuNavigationCode(Command command){
    if(const auto code=BriefingNavigationCode(command))return code;
    return command==Command::MenuBack?0x105:command==Command::MenuTabPrevious?0x106:
        command==Command::MenuTabNext?0x107:command==Command::MenuZoomIn?0x108:command==Command::MenuZoomOut?0x109:
        command==Command::MapPanUp?0x10A:command==Command::MapPanDown?0x10B:command==Command::MapPanLeft?0x10C:command==Command::MapPanRight?0x10D:0;
}
inline bool FreshCommand(std::uint32_t host,std::uint32_t hostTick,std::uint32_t commandTick,DWORD now){
    return host&&hostTick&&commandTick&&now-hostTick<=250&&now-commandTick<=250;
}
enum class BriefingAction {Reject,Keep,Toggle};
inline BriefingAction DecideBriefing(Command command,bool gameplay,bool briefing){
    if(!gameplay&&!briefing)return BriefingAction::Reject;
    if(command==Command::Briefing)return BriefingAction::Toggle; // Diagnostic/native toggle compatibility.
    if(command==Command::OpenBriefing)return briefing?BriefingAction::Keep:BriefingAction::Toggle;
    if(command==Command::CloseBriefing)return briefing?BriefingAction::Toggle:BriefingAction::Keep;
    return BriefingAction::Reject;
}
struct Ammunition {
    std::uint32_t valid=0,reference=0;
    std::int32_t magazine=0,reserve=-1; // -1 is the game's unavailable value.
};
inline bool ValidAmmo(const Ammunition& a){return a.valid&&a.reference&&a.magazine>=0&&a.magazine<=1000000&&a.reserve>=-1&&a.reserve<=1000000;}
inline bool WeaponBatch(unsigned index){return index<=42||(index>=45&&index<=47);}
struct Frame {
    std::uint32_t tick=0,enabled=0,gameplay=0,briefing=0,vitalsValid=0;
    std::int32_t health=0;
    float alarm=0;
    Actions actions{};
    Ammunition ammo[2]{};
    std::uint32_t menuRoot=0,menuFocus=0;
    InventoryWheel::View wheel{};
};
struct Shared {
    std::uint32_t magic=Magic,version=Version,bytes=sizeof(Shared),gamePid=0;
    volatile LONG sequence=0;
    Frame frame{};
    volatile LONG hostPid=0,hostTick=0,panelTick=0;
    volatile LONG actionPanelTick=0,actionPanelSerial=0,actionPanelSelected=0;
    volatile LONG command=0,commandTick=0,commandAck=0;
    volatile LONG commandRoot=0;
    volatile LONG actionGesture=0;
};
static_assert(sizeof(Actions)==2268&&sizeof(Ammunition)==16&&sizeof(Frame)==2336+sizeof(InventoryWheel::View)&&
    sizeof(Shared)==2400+sizeof(InventoryWheel::View),"Native UI wire layout");
inline bool Compatible(const Shared* s,DWORD pid){
    return s&&s->magic==Magic&&s->version==Version&&s->bytes==sizeof(Shared)&&s->gamePid==pid;
}
inline void PublishActionGesture(Shared* s,ActionGesture::Mode mode,DWORD now){
    const auto value=(now&~7u)|static_cast<DWORD>(mode);
    InterlockedExchange(&s->actionGesture,static_cast<LONG>(value));
}
inline ActionGesture::Mode ReadActionGesture(const Shared* s,DWORD now){
    if(!s)return ActionGesture::Mode::Native;
    const auto value=static_cast<DWORD>(InterlockedCompareExchange(const_cast<volatile LONG*>(&s->actionGesture),0,0));
    if(!value||now-(value&~7u)>ActionGesture::ReceiptMs+7u)return ActionGesture::Mode::Native;
    const auto mode=value&7u;
    return mode<=static_cast<DWORD>(ActionGesture::Mode::Cancel)?static_cast<ActionGesture::Mode>(mode):ActionGesture::Mode::Native;
}
// A configured wrist layer is not yet visible. The host acknowledges it only
// after submission; keep the native list until that exact list/selection has
// reached the compositor. Tracking loss and stalled hosts revoke the receipt.
inline bool ActionPanelVisible(const Shared* s,const Actions& live,DWORD now){
    if(!s||s->magic!=Magic||s->version!=Version||s->bytes!=sizeof(Shared)||!ValidActions(live))return false;
    auto read=[](const volatile LONG& value){return static_cast<DWORD>(InterlockedCompareExchange(const_cast<volatile LONG*>(&value),0,0));};
    const DWORD tick=read(s->actionPanelTick);
    if(!tick||now-tick>100)return false;
    const auto host=read(s->hostPid),hostTick=read(s->hostTick);
    const auto serial=read(s->actionPanelSerial),selected=read(s->actionPanelSelected);
    return FreshCommand(host,hostTick,tick,now)&&serial==live.serial&&selected==live.selected&&tick==read(s->actionPanelTick);
}
inline void Name(wchar_t* out,std::size_t count,DWORD pid){swprintf(out,count,L"Local\\ContractsVR-UI-%lu",pid);}
inline void Publish(Shared* s,const Frame& f){InterlockedIncrement(&s->sequence);MemoryBarrier();s->frame=f;MemoryBarrier();InterlockedIncrement(&s->sequence);}
inline bool Read(const Shared* s,Frame& f){
    if(!s||s->magic!=Magic||s->version!=Version||s->bytes!=sizeof(Shared))return false;
    for(unsigned retry=0;retry<3;++retry){const LONG before=InterlockedCompareExchange(const_cast<volatile LONG*>(&s->sequence),0,0);if(before&1)continue;
        MemoryBarrier();const auto copy=s->frame;MemoryBarrier();
        if(before==InterlockedCompareExchange(const_cast<volatile LONG*>(&s->sequence),0,0)){f=copy;return true;}}
    return false;
}
inline bool Fresh(const Frame& f,DWORD now){return f.tick&&now-f.tick<=250&&(f.enabled&Enabled);}
inline bool CinematicActive(const Frame& f,DWORD now){return Fresh(f,now)&&(f.enabled&Cinematic)&&!f.menuRoot;}
inline bool OpticActive(const Frame& f,DWORD now){return Fresh(f,now)&&(f.enabled&(Scope|Binocular))&&!f.menuRoot&&f.menuFocus;}
inline bool MenuAvailable(const Frame& f,DWORD now){return Fresh(f,now)&&f.menuRoot&&!CinematicActive(f,now);}
inline std::uint32_t MenuIdentity(const Frame& f){return f.menuRoot|((f.enabled&Map)?(f.enabled&MapModeMask)>>8:0);}
} // namespace NativeUIIPC

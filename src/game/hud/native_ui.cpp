#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "game/camera/native_camera_owned.hpp"
#include "game/interaction/native_action_journal.hpp"
#include "MinHook.h"
#include "native_ui.hpp"
#include "shared/ipc/native_ui_ipc.hpp"
#include "game/interaction/native_action_list.hpp"
#include "game/interaction/native_action_extension.hpp"
#include "native_briefing.hpp"
#include "native_menu_navigation.hpp"
#include "native_ui_data.hpp"
#include "game/camera/native_cinematic.hpp"
#include "game/weapons/native_scope.hpp"
#include "game/camera/native_posture.hpp"
#include "native_menu_state.hpp"
#include "game/camera/native_camera.hpp"
#include "game/character/native_hands.hpp"
#include "game/interaction/native_interactions.hpp"
#include "native_inventory_view.hpp"
#include "game/character/native_rig.hpp"
#include "native_wrist_hud.hpp"
#include "native_frontend_layout.hpp"
#include "game/core/native_vr_settings.hpp"
#include "game/interaction/native_visibility.hpp"
#include "native_aim_ui.hpp"
#include "game/core/vr_bridge.hpp"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <deque>

static_assert(sizeof(void*)==4,"Native Contracts UI is x86");
extern "C" {std::atomic<bool> NativeUIWristQueueInstalled{false};}
static_assert(sizeof(NativeUIWristQueueInstalled)==1,"HUD batch thunk reads the native wrist gate as a byte");
static_assert(NativeUIIPC::BriefingNavigationCode(NativeUIIPC::Command::BriefingUp)==NativeBriefing::Up&&
    NativeUIIPC::BriefingNavigationCode(NativeUIIPC::Command::BriefingDown)==NativeBriefing::Down&&
    NativeUIIPC::BriefingNavigationCode(NativeUIIPC::Command::BriefingLeft)==NativeBriefing::Left&&
    NativeUIIPC::BriefingNavigationCode(NativeUIIPC::Command::BriefingRight)==NativeBriefing::Right&&
    NativeUIIPC::BriefingNavigationCode(NativeUIIPC::Command::BriefingSelect)==NativeBriefing::Select,"IPC commands must use the verified native widget codes");
namespace {
NativeUI::Settings config{};
std::uintptr_t image=0;
HANDLE mapping=nullptr;
NativeUIIPC::Shared* shared=nullptr;
std::atomic<bool> initialized{false},installed{false},vitalsValid{false};
std::atomic<int> health{0};std::atomic<float> alarm{0};
std::atomic<std::uint64_t> samples{0},hiddenBatches{0},commands{0},rejected{0};
std::atomic<std::uintptr_t> currentHud{0},currentPlayer{0};
std::atomic<std::uintptr_t> currentActionDisplay{0};
std::atomic<bool> actionsInstalled{false},actionsValid{false};
std::atomic<bool> actionNavigationReady{false};
std::atomic<unsigned> actionCount{0},actionSelected{0};
std::atomic<std::uint64_t> actionSamples{0},hiddenActionDraws{0};
std::atomic<DWORD> sampleTick{0};
std::atomic<bool> ammoReady{false},weaponDrawInstalled{false};
bool cinematicReady=false;
std::atomic<std::uint64_t> ammoSamples{0},hiddenWeaponBatches{0},hiddenWeaponDraws{0};
std::atomic<std::uint64_t> pickupsPlaced{0},subtitlesPlaced{0},messagesPlaced{0};
template<class T>bool Read(std::uintptr_t at,T& out){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&n)&&n==sizeof(out);}
bool Match(std::uintptr_t rva,const unsigned char* bytes,std::size_t count){ return count<=64&&NativeProfile::Match(image,rva,bytes,count); }
using Resolve=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using Toggle=void(__thiscall*)(void*);
using ActionDraw=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t);
using TextEmit=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,unsigned);
ActionDraw originalActionDraw=nullptr;
ActionDraw originalWeaponDraw=nullptr;
ActionDraw originalTextDraw=nullptr;
TextEmit originalTextEmit=nullptr;

using namespace NativeWristHud;
using Enqueue=void*(__thiscall*)(void*,unsigned,const Sprites*,const Basis*,const Vec3*,unsigned,unsigned);
Enqueue originalEnqueue=nullptr;
struct PickupIconSlot {
    NativeReticle::Sprite sprite;
    Sprites header{};
};
constexpr unsigned SilhouetteBlend=12;
struct CutoutDraw {
    void* entry;
    const Sprites* sprites;
};
std::atomic<bool> equipmentCutout{false};
thread_local std::array<CutoutDraw,64> cutoutDraws{};
thread_local unsigned cutoutCount=0;
void CutOutPlate(void* entry,const Sprites* sprites){
    for(unsigned i=0;i<cutoutCount;++i)if(cutoutDraws[i].entry==entry){
        cutoutDraws[i].sprites=sprites;
        return;
    }
    if(cutoutCount==cutoutDraws.size())cutoutCount=0;
    cutoutDraws[cutoutCount++]={entry,sprites};
}
constexpr std::size_t EquipmentGlyphCapacity=96;
struct EquipmentGlyphs {
    std::uint32_t texture=0;
    unsigned blend=0,kind=0;
    Basis basis;
    Vec3 origin;
    std::array<NativeReticle::Sprite,EquipmentGlyphCapacity> glyphs;
    Sprites header{};
};
struct EquipmentText {
    std::array<EquipmentGlyphs,4> batches;
    unsigned count=0;
};
struct EquipmentSlot {
    PickupIconSlot icon;
    EquipmentText name,ammo;
};
constexpr unsigned EquipmentSlots=4;
constexpr unsigned WheelSlot=2, WheelContinuation=EquipmentSlots*2;
constexpr unsigned PickupSlot=3, PickupButtonCaption=WheelContinuation+1;
constexpr unsigned CaptionSlots=EquipmentSlots*2+4;
constexpr unsigned SubtitleRows=8;
using SubtitleLines=std::array<std::array<char,96>,SubtitleRows>;
struct CaptionArena {
    std::uintptr_t resources=0,scene=0,allocator=0,bins=0,begin=0;
    std::size_t bytes=0;
    bool operator==(const CaptionArena& other)const{
        return resources==other.resources&&scene==other.scene&&allocator==other.allocator&&
            bins==other.bins&&begin==other.begin&&bytes==other.bytes;
    }
    bool Contains(std::uintptr_t pointer,std::uint32_t count,std::size_t stride)const{
        if(!pointer)return true; // Native Clear skips absent streams.
        return count&&pointer>=begin&&pointer-begin<bytes&&count<=(bytes-(pointer-begin))/stride;
    }
};
// ZText's original font builder owns its atlas handles and sprite lists.
struct NativeCaption {
    alignas(4) std::array<unsigned char,0x12D> widget{};
    CaptionArena arena{};
    std::uintptr_t font=0;
    char value[96]{};
};
thread_local std::array<std::array<NativeCaption,CaptionSlots>,2> captions;
thread_local std::array<std::array<NativeCaption,SubtitleRows>,2> dialogueCaptions;
thread_local std::array<std::uintptr_t,0x160/sizeof(void*)> captionTable{};
struct ActionPlateSlot {
    std::array<NativeReticle::Sprite,5> cells;
    Sprites header{},selected{};
};
struct ActionCueSlot {
    PickupIconSlot button;
    EquipmentText title,buttonText;
};
struct VitalsSlot {
    std::array<NativeReticle::Sprite,2> cells;
    Sprites header{};
};
struct HudSubmission {
    EquipmentSlot equipment[EquipmentSlots];
    EquipmentText wheelContinuation;
    ActionPlateSlot plates[2];
    ActionCueSlot cue;
    std::array<VitalsSlot,4> vitals;
    PickupIconSlot pickupButton;
    EquipmentText pickupButtonText;
    std::array<EquipmentGlyphs,24> stockText;
    unsigned stockTextCount=0;
    std::array<EquipmentText,SubtitleRows> subtitleText;
    PickupIconSlot subtitlePlate;
};
thread_local std::array<HudSubmission,8> hudSubmissions;
thread_local unsigned nextHudSubmission=0;
struct WristPass {
    std::uintptr_t hud=0,buffer=0,action=0,weapon=0;
    std::uintptr_t subtitle=0,subtitleOutline=0,actionFooter=0,messageBackdrop=0;
    std::array<std::uintptr_t,2> messages{};
    std::array<std::uintptr_t,ActionRowCount> actionText{};
    HudSubmission* submission=nullptr;
    ActionPlateSlot* actionPlate=nullptr;
    unsigned actionRow=0,actionRows=0;
    bool actionsAbove=false,actionsBelow=false;
    Part widget=Part::None;
    unsigned actionTextBatch=Widget;
    bool messageBody=false;
    bool hideActions=false,compactAction=false,hideActionFooter=false,independentEquipment=false,replaceSubtitle=false;
    bool active[PartCount]{};
    bool hideVitals=false;
    Vec3 anchor[PartCount]{};
    DrawGroup groups[PartCount];
};
thread_local WristPass* wristPass=nullptr;
struct CuiSubtitleDraw {
    std::uintptr_t text=0,outline=0;
    std::uint64_t pair=0;
    unsigned eye=0;
};
thread_local CuiSubtitleDraw cuiSubtitleDraw;
thread_local EquipmentText* captionCapture=nullptr;
thread_local std::uintptr_t captionBuffer=0;
struct FrontendLayout {
    NativeFrontendLayout::Screen screen=NativeFrontendLayout::Screen::None;
    NativeFrontendLayout::Canvas canvas{};
    std::uint32_t root=0;
    float drawnListBottom=0.f;
    unsigned glyphBatches=0;
    bool scrollMenu=false,vrSettingsDrawn=false;
};
thread_local FrontendLayout frontendLayout;
struct OptionsMenu {
    std::uint32_t manager=0,root=0;
    std::array<Vec3,3> stockRows{};
    unsigned measured=0,selected=0,release=~0u;
    bool entryFocused=false,open=false;
};
thread_local OptionsMenu vrOptions;
using MenuDispatch=bool(__thiscall*)(void*,unsigned,unsigned,unsigned,std::uint32_t);
MenuDispatch originalOptionsDispatch=nullptr;
enum VRSettingsRow : unsigned {VRSettingsCrosshair,VRSettingsReload,VRSettingsBack};
enum VRSettingsCaption {SettingsEntry,SettingsTitle,CrosshairLabel,CrosshairValue,ReloadLabel,ReloadValue,SettingsBack,SettingsCaptionCount};
thread_local std::array<NativeCaption,SettingsCaptionCount> vrOptionCaptions;

bool MenuObjectNamed(std::uintptr_t object,const char* expected){
    std::uintptr_t name=0;
    std::array<char,32> value{};
    return Read(object+4,name)&&Read(name,value)&&std::memchr(value.data(),0,value.size())&&
        !std::strcmp(value.data(),expected);
}
float OptionRowSpacing(){
    return (vrOptions.measured&6)==6?
        std::clamp(vrOptions.stockRows[2].y-vrOptions.stockRows[1].y,15.f,42.f):24.f;
}
constexpr char OptionCursorCue[]="GUI_MainMenu_Cursor_01";
constexpr char OptionSelectCue[]="GUI_MainMenu_Select_01";
void PlayOptionsCue(std::uintptr_t manager,const char* sample,const char* alternate=nullptr){
    // Native menu handlers play their samples through the window manager's sound group.
    std::uintptr_t cues=0,table=0;
    const auto play=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0xB2220:0xB2210);
    constexpr unsigned char thunk[]={0xE9,0x6B,0,0,0};
    std::array<unsigned char,sizeof(thunk)> bytes{};
    if(Read(manager+0x1C4,cues)&&Read(cues,table)&&table==NativeProfile::Address(image,0x31C3AC)&&
       Read(play,bytes)&&!std::memcmp(bytes.data(),thunk,sizeof(thunk))){
        using Play=bool(__thiscall*)(void*,const char*);
        const auto call=reinterpret_cast<Play>(play);
        auto* group=reinterpret_cast<void*>(cues);
        if(!call(group,sample)&&alternate)call(group,alternate);
    }
}
bool OptionMenuPoint(void* manager,unsigned& row){
    float x=0,y=0;
    if(!(vrOptions.measured&4)||!Read(reinterpret_cast<std::uintptr_t>(manager)+0x5C,x)||
       !Read(reinterpret_cast<std::uintptr_t>(manager)+0x60,y)||!std::isfinite(x)||!std::isfinite(y))return false;
    const auto span=OptionRowSpacing();
    const auto& origin=vrOptions.stockRows[vrOptions.open&&(vrOptions.measured&1)?0:2];
    if(x<origin.x-10.f||x>origin.x+(vrOptions.open?250.f:170.f))return false;
    const auto baseline=origin.y+(vrOptions.open?0.f:span);
    const int index=static_cast<int>(std::floor((y-baseline+.35f*span)/span));
    if(index<0||index>static_cast<int>(vrOptions.open?VRSettingsBack:1))return false;
    row=static_cast<unsigned>(index);
    return true;
}
bool __fastcall OptionsDispatchHook(void* manager,void*,unsigned event,unsigned code,unsigned value,std::uint32_t focus){
    using namespace NativeMenuNavigation;
    if(vrOptions.root&&vrOptions.manager==reinterpret_cast<std::uintptr_t>(manager)&&
       (event==4||event==8||event==0x10)&&(vrOptions.measured&4)){
        Window window;
        if(Snapshot(image,window)&&window.root==vrOptions.root){
            const bool pressed=event==4;
            const bool repeat=event==8;
            const bool mouse=code==1;
            if(!pressed&&vrOptions.release==code){
                if(!repeat)vrOptions.release=~0u;
                return true;
            }
            if(vrOptions.open){
                if(code==Down||code==Up||code==Left||code==Right||code==Confirm||code==Back||mouse){
                    unsigned clicked=0;
                    if(mouse&&(!pressed||!OptionMenuPoint(manager,clicked)))return true;
                    if(mouse)vrOptions.selected=clicked;
                    if((code==Down||code==Up)&&(pressed||repeat)){
                        const auto advance=code==Down?1u:VRSettingsBack;
                        vrOptions.selected=(vrOptions.selected+advance)%(VRSettingsBack+1u);
                        PlayOptionsCue(window.manager,OptionCursorCue,"GUI_IngameMenu_Cursor_01");
                    }
                    if(pressed&&(code==Back||((code==Confirm||mouse)&&vrOptions.selected==VRSettingsBack))){
                        vrOptions.open=false;
                        vrOptions.entryFocused=true;
                        vrOptions.release=code;
                        PlayOptionsCue(window.manager,OptionSelectCue,"GUI_IngameMenu_Select_01");
                    }else if(pressed&&vrOptions.selected<VRSettingsBack&&
                             (code==Confirm||code==Left||code==Right||mouse)){
                        const bool reload=vrOptions.selected==VRSettingsReload;
                        const auto current=reload?ContractsVRSettings::PhysicalReload():ContractsVRSettings::Crosshair();
                        const auto enabled=code==Right||(code!=Left&&!current);
                        if(enabled!=current&&(reload?ContractsVRSettings::SetPhysicalReload(enabled):ContractsVRSettings::SetCrosshair(enabled))){
                            PlayOptionsCue(window.manager,"GUI_Menu_Slider_01",OptionSelectCue);
                        }
                    }
                    return true;
                }
            }else{
                unsigned clicked=0;
                if((pressed||repeat)&&code==Down&&!vrOptions.entryFocused&&MenuObjectNamed(window.focus,"2Controls")){
                    vrOptions.entryFocused=true;
                    PlayOptionsCue(window.manager,OptionCursorCue,"GUI_IngameMenu_Cursor_01");
                    return true;
                }
                if(pressed&&code==Up&&!vrOptions.entryFocused&&MenuObjectNamed(window.focus,"3Back")){
                    Controls controls;
                    if(Collect(image,window,[](auto at,auto& output){return Read(at,output);},controls))
                        for(unsigned i=0;i<controls.count;++i)
                            if(MenuObjectNamed(controls.values[i].object,"2Controls")){
                                using Focus=void(__thiscall*)(void*,std::uint32_t);
                                reinterpret_cast<Focus>(NativeProfile::Address(image,FocusRva))(manager,controls.values[i].object);
                                vrOptions.entryFocused=true;
                                return true;
                            }
                }
                if(pressed&&mouse&&OptionMenuPoint(manager,clicked)&&clicked==1){
                    Controls controls;
                    if(Collect(image,window,[](auto at,auto& output){return Read(at,output);},controls))
                        for(unsigned i=0;i<controls.count;++i)
                            if(MenuObjectNamed(controls.values[i].object,"3Back")){
                                vrOptions.entryFocused=false;
                                const auto target=controls.values[i].object;
                                const bool handled=originalOptionsDispatch(manager,event,Confirm,0,target);
                                if(Snapshot(image,window)&&window.root==vrOptions.root)
                                    originalOptionsDispatch(manager,0x10,Confirm,0,target);
                                return handled;
                            }
                }
                if(pressed&&((code==Confirm&&vrOptions.entryFocused)||(mouse&&OptionMenuPoint(manager,clicked)&&!clicked))){
                    vrOptions.open=true;vrOptions.selected=VRSettingsCrosshair;
                    vrOptions.release=code;
                    PlayOptionsCue(window.manager,OptionSelectCue,"GUI_IngameMenu_Select_01");
                    return true;
                }
                if(pressed&&vrOptions.entryFocused&&(code==Up||code==Down||code==Back||mouse)){
                    vrOptions.entryFocused=false;
                    if(code==Up){
                        PlayOptionsCue(window.manager,OptionCursorCue,"GUI_IngameMenu_Cursor_01");
                        return true;
                    }
                }
                if(vrOptions.entryFocused&&code==Down&&event!=4)return true;
            }
        }
    }
    return originalOptionsDispatch(manager,event,code,value,focus);
}
void InstallOptionsMenu(){
    constexpr unsigned char prefix[]{0x83,0xEC,0x14,0x8B,0x44,0x24,0x1C,0x53,0x8B,0x5C,0x24,0x1C,0x56,0x8B,0x74,0x24};
    if(!Match(NativeMenuNavigation::DispatchRva,prefix,sizeof(prefix)))return;
    auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,NativeMenuNavigation::DispatchRva));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&OptionsDispatchHook),reinterpret_cast<void**>(&originalOptionsDispatch))!=MH_OK)
        return;
    if(MH_EnableHook(target)==MH_OK)NativeMenuNavigation::optionsDispatchInstalled=true;
    else{MH_RemoveHook(target);originalOptionsDispatch=nullptr;}
}
using ScrollViewport=NativeFrontendLayout::Viewport;
using GetScrollViewport=ScrollViewport*(__thiscall*)(void*,ScrollViewport*);
GetScrollViewport originalScrollViewport=nullptr;
std::uintptr_t scrollViewportCaller=0;

ScrollViewport* __fastcall ScrollViewportHook(void* camera,void*,ScrollViewport* area){
    auto* result=originalScrollViewport(camera,area);
    if(result!=area||!area||!frontendLayout.scrollMenu||
       reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=scrollViewportCaller)return result;
    const auto object=reinterpret_cast<std::uintptr_t>(camera);
    std::uintptr_t table=0,name=0;
    std::array<char,18> label{};
    if(Read(object,table)&&table==NativeProfile::Address(image,0x312608)&&
       Read(object+4,name)&&Read(name,label)&&!std::memcmp(label.data(),"ScrollArea_Camera",label.size()))
        NativeFrontendLayout::ResizeViewport(frontendLayout.canvas,*area);
    return result;
}
void InstallScrollViewport(){
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto getter=image+(steam?0x378A0:0x37890);
    const auto caller=image+(steam?0x2BB4CD:0x2BB19D);
    constexpr unsigned char prefix[]={0x8B,0x91,0x6C,0x01,0,0,0x8B,0x44,0x24,4,0x89,0x10};
    constexpr unsigned char call[]={0xFF,0x90,0x58,1,0,0};
    std::array<unsigned char,sizeof(prefix)> actual{};
    std::array<unsigned char,sizeof(call)> site{};
    if(!Read(getter,actual)||std::memcmp(actual.data(),prefix,actual.size())||
       !Read(caller-sizeof(call),site)||std::memcmp(site.data(),call,site.size()))return;
    auto* entry=reinterpret_cast<void*>(getter);
    if(MH_CreateHook(entry,reinterpret_cast<void*>(&ScrollViewportHook),
                     reinterpret_cast<void**>(&originalScrollViewport))!=MH_OK)return;
    scrollViewportCaller=caller;
    if(MH_EnableHook(entry)!=MH_OK){MH_RemoveHook(entry);originalScrollViewport=nullptr;scrollViewportCaller=0;}
}
struct FrontendDraw {
    NativeFrontendLayout::Transform layout;
    std::uintptr_t buffer;
    unsigned minimumLight;
    bool blackSelection=false;
    unsigned textLight=0;
};
thread_local const FrontendDraw* frontendDraw=nullptr;
thread_local std::deque<EquipmentGlyphs> frontendGlyphs;

const Sprites* ExpandActionPlate(WristPass& pass,unsigned batch,const Sprites* sprites){
    if(!pass.actionPlate||!sprites||sprites->count!=3||!sprites->data)return sprites;
    auto& slot=pass.actionPlate[batch-49];
    std::copy_n(sprites->data,3,slot.cells.begin());
    const auto pitch=slot.cells[2].position.y-slot.cells[1].position.y;
    for(unsigned row=3;row<pass.actionRows;++row){
        slot.cells[row]=slot.cells[2];
        slot.cells[row].position.y+=static_cast<float>(row-2)*pitch;
    }
    if(batch==50){
        // The game's three-row mask updater otherwise leaves its last stock
        // highlight active when the selection is in an added VR row.
        constexpr float pitchV=11.f/128.f;
        for(unsigned row=0;row<pass.actionRows;++row){
            const bool selected=row==pass.actionRow;
            float v=selected?.171875f:.6015625f;
            if(row==0)v=pass.actionsBelow?(selected?.34375f:.515625f):(selected?.2578125f:.6875f);
            else if(row+1==pass.actionRows&&pass.actionsAbove)v=selected?.0859375f:.4296875f;
            slot.cells[row].v0=v;
            slot.cells[row].v1=v-pitchV;
        }
    }
    for(unsigned row=0;row<pass.actionRows;++row)slot.cells[row].color=0xEA000000u;
    slot.header={pass.actionRows,slot.cells.data()};
    slot.selected={1,slot.cells.data()+pass.actionRow};
    return &slot.header;
}
void* __fastcall EnqueueHook(void* buffer,void*,unsigned texture,const Sprites* sprites,
    const Basis* basis,const Vec3* position,unsigned blend,unsigned kind){
    auto* pass=wristPass;
    if(auto* text=captionCapture; text&&reinterpret_cast<std::uintptr_t>(buffer)==captionBuffer){
        if(sprites&&sprites->data&&sprites->count&&basis&&position&&text->count<text->batches.size()){
            auto& run=text->batches[text->count];
            if(sprites->count<=run.glyphs.size()){
                std::copy_n(sprites->data,sprites->count,run.glyphs.begin());
                run.header={sprites->count,run.glyphs.data()};
                run.texture=texture;run.blend=blend;run.kind=kind;run.basis=*basis;run.origin=*position;
                ++text->count;
            }
        }
        return nullptr;
    }
    if(frontendDraw&&reinterpret_cast<std::uintptr_t>(buffer)==frontendDraw->buffer&&basis&&position){
        Basis resized;
        Vec3 shifted;
        if(NativeFrontendLayout::Apply(frontendDraw->layout,*basis,*position,resized,shifted)){
            if((frontendDraw->minimumLight||frontendDraw->blackSelection||frontendDraw->textLight)&&
               sprites&&sprites->data&&sprites->count&&sprites->count<=EquipmentGlyphCapacity){
                // The native queue retains this batch through the menu pass.
                // Grow without moving the glyphs already submitted this pass.
                if(frontendLayout.glyphBatches==frontendGlyphs.size())frontendGlyphs.emplace_back();
                auto& entry=frontendGlyphs[frontendLayout.glyphBatches++];
                std::copy_n(sprites->data,sprites->count,entry.glyphs.begin());
                for(unsigned i=0;i<sprites->count;++i){
                    auto& color=entry.glyphs[i].color;
                    if(frontendDraw->blackSelection)color&=0xFF000000u;
                    else if(frontendDraw->textLight)color=(color&0xFF000000u)|0x010101u*frontendDraw->textLight;
                    else {
                        const auto light=std::max({color&0xFFu,(color>>8)&0xFFu,(color>>16)&0xFFu});
                        if(light<frontendDraw->minimumLight)color=(color&0xFF000000u)|0x010101u*frontendDraw->minimumLight;
                    }
                }
                entry.header={sprites->count,entry.glyphs.data()};
                sprites=&entry.header;
            }
            return originalEnqueue(buffer,texture,sprites,&resized,&shifted,blend,kind);
        }
    }
    if(!pass||reinterpret_cast<std::uintptr_t>(buffer)!=pass->buffer)
        return originalEnqueue(buffer,texture,sprites,basis,position,blend,kind);
    auto part=pass->widget;
    unsigned batch=Widget;
    if(part==Part::Actions)batch=pass->actionTextBatch;
    if(part==Part::Messages&&pass->messageBody)batch=MessageBody;
    if(part==Part::None&&reinterpret_cast<std::uintptr_t>(basis)==pass->hud+0xC28){
        // The 55 stock texture batches use their own inline position at +8.
        const auto offset=reinterpret_cast<std::uintptr_t>(position)-(pass->hud+0x2B8);
        if(offset<Widget*0x2C&&offset%0x2C==0){batch=offset/0x2C;part=Batch(batch);}
    }
    if(part==Part::Actions&&(pass->hideActions||pass->compactAction||
        (batch==48&&pass->hideActionFooter)))return nullptr;
    if((part==Part::Weapon&&pass->independentEquipment)||(part==Part::Vitals&&pass->hideVitals))return nullptr;
    const Sprites* actionLayout=nullptr;
    if(part==Part::Actions&&(batch==49||batch==50)){
        const auto* layout=ExpandActionPlate(*pass,batch,sprites);
        if(layout!=sprites){actionLayout=layout;sprites=&pass->actionPlate[batch-49].selected;}
        else if(pass->hideActionFooter)return nullptr;
    }
    // ZText's sprite list can be rebuilt by the engine before the queue drains.
    // Take a snapshot of relocated native text as well as the custom captions.
    if(pass->submission&&sprites&&sprites->data&&sprites->count&&
       ((part==Part::Actions&&batch>=ActionRowFirst&&batch<ActionRowFirst+ActionRowCount)||part==Part::Subtitles||part==Part::Messages)){
        auto& frame=*pass->submission;
        if(frame.stockTextCount<frame.stockText.size()&&sprites->count<=frame.stockText[0].glyphs.size()){
            auto& stored=frame.stockText[frame.stockTextCount++];
            std::copy_n(sprites->data,sprites->count,stored.glyphs.data());
            if(part==Part::Actions&&pass->actionPlate){
                const auto color=batch==ActionRowFirst+pass->actionRow?0x00ffffffu:0x00c9c9c9u;
                for(unsigned i=0;i<sprites->count;++i)stored.glyphs[i].color=(stored.glyphs[i].color&0xff000000u)|color;
            }
            stored.header={sprites->count,stored.glyphs.data()};
            sprites=&stored.header;
        }
    }
    auto* entry=originalEnqueue(buffer,texture,sprites,basis,position,blend,kind);
    if(!entry||part==Part::None||!pass->active[static_cast<unsigned>(part)])return entry;
    // 6E0A34 copies the matrix/position to entry+0x10's private block.
    // Only that block is edited. The native queue retains its original sprite
    // header, texture handle, blend mode and insertion order.
    auto* transform=*reinterpret_cast<Transform**>(static_cast<unsigned char*>(entry)+0x10);
    pass->groups[static_cast<unsigned>(part)].Add(transform,actionLayout?actionLayout:sprites,batch);
    return entry;
}
Toggle nativeActionPrevious=nullptr,nativeActionNext=nullptr;
using ActionCommit=NativeActionList::Entry*(__thiscall*)(void*);
using ActionAdd=void(__thiscall*)(void*,const NativeActionList::Entry*);
using ActionSelect=void(__thiscall*)(void*,const NativeActionList::Entry*);
using MapOpen=void(__thiscall*)(void*,int);
using CursorGeometryVisibility=void(__thiscall*)(void*,bool);
CursorGeometryVisibility originalCursorGeometryVisibility=nullptr;
std::uintptr_t forcedCursorGeometry=0;
void __fastcall CursorGeometryVisibilityHook(void* object,void*,bool hide){
    const auto geometry=reinterpret_cast<std::uintptr_t>(object);
    const bool controller=NativeMenuNavigation::ControllerCursorVisibilityChange();
    if(hide&&geometry==forcedCursorGeometry&&!controller)forcedCursorGeometry=0;
    // 617E00 is the final geometry Hide(bool) implementation. Unlike the
    // manager setter4B78D0 it also catches direct Show calls from window
    // cleanup. Only the currently resolved rWindows cursor is filtered.
    if(!hide&&VRBridge::Requested()&&VRBridge::Ready()&&NativeMenuNavigation::IsCursorGeometry(image,geometry)){
        // Controller focus release restores a native visible cursor too.
        // If VR suppresses that Show, remember it for the later VR-off path.
        forcedCursorGeometry=geometry;
        hide=true;
    }
    originalCursorGeometryVisibility(object,hide);
}
ActionCommit originalActionCommit=nullptr;
ActionAdd originalActionAdd=nullptr;
ActionSelect nativeActionSelect=nullptr;
Toggle nativeActionRefresh=nullptr,nativeBriefingToggle=nullptr;
Toggle originalActionInit=nullptr;
MapOpen nativeMapOpen=nullptr;
std::atomic<bool> actionExtensionsReady{false};
NativeActionExtension::Extension actionExtension;
NativeActionExtension::Pending pendingAction;
std::uintptr_t actionCancelOwner=0;
std::uintptr_t actionRestoreOwner=0;
std::uint32_t actionRestoreCommand=0;
std::uintptr_t inventoryActionOwner=0;
NativeActionList::Entry actionCancelEntry{};
std::atomic<std::uint64_t> actionExtensions{0},actionMaps{0},actionBriefings{0},actionExtensionRejected{0};
bool OwnObjects(std::uintptr_t& player,std::uintptr_t& hud,std::uintptr_t& osd);
template<class T>bool Write(std::uintptr_t at,const T& value){SIZE_T n=0;return at&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
constexpr std::uintptr_t HudLayout=0x1814C0;
Toggle originalHudLayout=nullptr;
using SaveReferenceReader=void*(__thiscall*)(void*,std::uint32_t*);
SaveReferenceReader readSavedReference=nullptr,originalSavedObject=nullptr;
std::uintptr_t ResolveLoadedObject(std::uintptr_t database,std::uint32_t reference){
    if(!database||!reference)return 0;
    if(!(reference&0x40000000u)){
        const auto resolve=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0));
        return resolve(reinterpret_cast<void*>(database),reference);
    }
    // The native tagged reference is an offset into the scene geometry pool.
    // Check both reads before allowing an offset restored from disk to be used.
    std::uintptr_t collection=0,pool=0,base=0,object=0;
    std::uint32_t flags=0;
    if(!Read(database+4,collection)||!Read(collection+0x14,pool)||!Read(pool+4,base)||!base)return 0;
    const auto offset=reference&0x3fffffffu;
    if(base>UINTPTR_MAX-offset-0x54u)return 0;
    const auto geometry=base+offset;
    return Read(geometry+0x3C,flags)&&!(flags&0x04000000u)&&Read(geometry+0x54,object)?object:0;
}
void* __fastcall ReadSavedObjectHook(void* stream,void*,std::uintptr_t* object){
    std::uint32_t reference=0;
    readSavedReference(stream,&reference);
    const auto db=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    if(object){*object=ResolveLoadedObject(db,reference);if(*object)NativeInteractions::ObserveSavedInventory();}
    return stream;
}
void __fastcall HudLayoutHook(void* object,void*){
    const auto layout=reinterpret_cast<std::uintptr_t>(object);
    unsigned char sceneLinked=0;
    LayoutReferences saved{};
    if(!Read(layout+0x7B,sceneLinked)||!sceneLinked||!Read(layout+0x56,saved)||!saved[0]){
        originalHudLayout(object);
        return;
    }
    const auto database=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    // The stock load callback repositions up to five linked UI objects.
    // Resolve can return null for a saved reference. Keep the live geometry
    // for this layout call and retain the deserialized references for later.
    const auto visible=VisibleLayout(saved,[&](std::uint32_t reference){
        const auto linked=ResolveLoadedObject(database,reference);
        std::uintptr_t geometry=0;
        return linked&&Read(linked+8,geometry)&&geometry;
    });
    const bool filtered=visible!=saved&&Write(layout+0x56,visible);
    originalHudLayout(object);
    if(filtered)Write(layout+0x56,saved);
}
void __fastcall ActionInitHook(void* object,void*){
    const auto display=reinterpret_cast<std::uintptr_t>(object);
    unsigned rows=0;
    std::uintptr_t table=0;
    if(Read(display,table)&&table==NativeProfile::Address(image,0x325668)&&Read(display+0x26F8,rows)&&rows==3)
        // The widget has five inline row pointers and positions. Let its
        // original initializer allocate its full complement of text rows.
        Write(display+0x26F8,5u);
    originalActionInit(object);
}
void InstallActionRows(){
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto method=image+(steam?0x14E620:0x14E610);
    const auto table=NativeProfile::Address(image,0x325668);
    std::uintptr_t init=0;
    constexpr unsigned char prefix[]={0x53,0x55,0x56,0x8B,0xF1,0x8B,0x88,0xA5,0,0,0,0x57,0xE8,0x49,0x93,0xED,0xFF};
    unsigned char bytes[sizeof(prefix)]{};
    if(!Read(table+0x5C,init)||init!=method||!Read(init+6,bytes)||std::memcmp(bytes,prefix,sizeof(bytes)))return;
    auto* target=reinterpret_cast<void*>(method);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&ActionInitHook),reinterpret_cast<void**>(&originalActionInit))==MH_OK)
        if(MH_EnableHook(target)!=MH_OK)MH_RemoveHook(target);
}
bool CancelSelection(std::uintptr_t display){
    NativeActionList::State state;NativeActionList::Entry selected{};
    return actionCancelOwner==display&&NativeActionExtension::Header(image,display,
        [](std::uintptr_t at,auto& value){return Read(at,value);},state)&&state.open&&state.selected<state.count&&
        Read(display+0x70+state.selected*sizeof(selected),selected)&&
        !std::memcmp(&selected,&actionCancelEntry,sizeof(selected));
}
bool LocalizedCancel(std::array<char,64>& text){
    // Exactly the native55ADC8 query: locale manager v0(group,key), RET8.
    const auto database=NativeReference::Database(image,[](std::uintptr_t at,auto& value){return Read(at,value);});
    std::uintptr_t locale=0,table=0,method=0;
    if(!database||!Read(database+0xAF4,locale)||
       !Read(locale,table)||table!=NativeProfile::Address(image,0x312318)||!Read(table,method)||method!=NativeProfile::Address(image,0x31E90))return false;
    using Lookup=const char*(__thiscall*)(void*,const char*,const char*);
    const auto* caption=reinterpret_cast<Lookup>(method)(reinterpret_cast<void*>(locale),
        reinterpret_cast<const char*>(NativeProfile::Address(image,0x36A82C)),reinterpret_cast<const char*>(NativeProfile::Address(image,0x36A844)));
    return Read(reinterpret_cast<std::uintptr_t>(caption),text)&&text[0]&&std::memchr(text.data(),0,text.size());
}
using DoorState=std::uintptr_t(__thiscall*)(void*,void*);
using CanPerformAction=bool(__thiscall*)(void*,void*);
using ExecuteAction=void(__thiscall*)(void*,std::uint32_t);
using PlayerAction=void(__thiscall*)(void*,void*);
DoorState nativeDoorState=nullptr;
CanPerformAction originalCanPerformAction=nullptr;
CanPerformAction verifiedCanPerformAction=nullptr;
ExecuteAction originalExecuteAction=nullptr;
PlayerAction originalPlayerAction=nullptr;

bool ActionKind(std::uintptr_t action,std::uint32_t& type){
    std::uintptr_t table=0;
    return action&&Read(action,table)&&table==NativeProfile::Address(image,0x31A310)&&Read(action+0x3C,type);
}
bool OpeningDoor(std::uint32_t type){return type==2||type==3;}
bool DoorAction(std::uint32_t type){return OpeningDoor(type)||type==10||type==11;}
void ObserveWorldAction(std::uintptr_t player,std::uintptr_t action,std::uint32_t reference,bool check){
    std::uint32_t kind=0;
    if(!ActionKind(action,kind)||(kind!=6&&kind!=0x12&&kind!=0x0F&&kind!=10))return;
    const auto canPerform=originalCanPerformAction?originalCanPerformAction:verifiedCanPerformAction;
    const bool allowed=!check||(canPerform&&canPerform(reinterpret_cast<void*>(action),reinterpret_cast<void*>(player)));
    if(allowed&&(check?(kind==6||kind==0x12):(kind==10||kind==0x0F)))
        NativeInteractions::ObserveScriptedItemAction(player);
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto now=GetTickCount();
    const auto& current=NativeCameraOwned::scriptedLever;
    const bool same=current.player==player&&current.action==action&&now-current.tick<100;
    const bool lever=allowed&&(same||NativeCameraOwned::StartScriptedLever(image,player,action,reference,read,now,config.unitsPerMetre));
    const bool scripted=allowed&&!lever&&(kind==6||kind==0x12)&&
        NativeCameraOwned::StartScriptedAction(player,reference,action,read,now);
    if(NativeActionJournal::enabled){
        NativeActionJournal::Event event;
        event.phase=check?"action.execute":"action.player";
        event.detail=allowed?"native action accepted":"native action rejected";
        event.player=player;event.object=action;event.jobType=kind;
        event.action=static_cast<unsigned>(lever?NativeCameraOwned::WorldAction::Lever:
            scripted?NativeCameraOwned::WorldAction::Scripted:NativeCameraOwned::WorldAction::None);
        std::uintptr_t caption=0;
        if(Read(action+0x63,caption))Read(caption,event.caption);
        event.caption[sizeof(event.caption)-1]=0;NativeActionJournal::Record(event);
    }
}
void __fastcall ExecuteActionHook(void* object,void*,std::uint32_t reference){
    if(VRBridge::Requested()&&VRBridge::Ready()){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        std::uintptr_t player=0,hud=0,osd=0;
        const auto database=NativeReference::Database(image,read);
        const auto resolve=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0));
        if(database&&resolve&&OwnObjects(player,hud,osd)&&resolve(reinterpret_cast<void*>(database),reference)==player)
            ObserveWorldAction(player,reinterpret_cast<std::uintptr_t>(object),reference,true);
    }
    originalExecuteAction(object,reference);
}
void __fastcall PlayerActionHook(void* object,void*,void* action){
    if(VRBridge::Requested()&&VRBridge::Ready()){
        std::uintptr_t player=0,hud=0,osd=0;
        std::uint32_t reference=0;
        if(OwnObjects(player,hud,osd)&&player==reinterpret_cast<std::uintptr_t>(object)&&
           Read(player+0xBBA,reference)&&reference)
            ObserveWorldAction(player,reinterpret_cast<std::uintptr_t>(action),reference,false);
    }
    originalPlayerAction(object,action);
}
void InstallWorldActionDispatch(){
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    const auto table=NativeProfile::Address(image,0x31A310);
    const auto execute=image+(steam?0x913A0:0x91390);
    const auto canPerform=image+(steam?0x90E60:0x90E50);
    constexpr unsigned char executePrefix[]={0x53,0x8B,0x5C,0x24,0x08,0x56,0x57,0x8B,0xF1};
    constexpr unsigned char checkPrefix[]={0x83,0xEC,0x18,0x56,0x8B,0xF1,0xF6,0x46,0x4A,0x05,0x57};
    unsigned char a[sizeof(executePrefix)]{},b[sizeof(checkPrefix)]{};
    std::uintptr_t method=0;
    if(!Read(table+0x7C,method)||method!=canPerform||!Read(canPerform,b)||std::memcmp(b,checkPrefix,sizeof(b))||
       !Read(table+0x84,method)||method!=execute||!Read(execute+5,a)||std::memcmp(a,executePrefix,sizeof(a)))return;
    verifiedCanPerformAction=reinterpret_cast<CanPerformAction>(canPerform);
    auto* target=reinterpret_cast<void*>(execute);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&ExecuteActionHook),reinterpret_cast<void**>(&originalExecuteAction))==MH_OK&&
       MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalExecuteAction=nullptr;}
    const auto perform=image+(steam?0x1262C0:0x1262B0);
    constexpr unsigned char playerPrefix[]={0x83,0xEC,0x50,0x53,0x55,0x56,0x8B,0x74,0x24,0x60,0x8B,0x46,0x3C,0x83,0xF8,0x11};
    unsigned char playerBytes[sizeof(playerPrefix)]{};
    if(Read(NativeProfile::Address(image,0x323D80)+0x358,method)&&method==perform&&
       Read(perform,playerBytes)&&!std::memcmp(playerBytes,playerPrefix,sizeof(playerBytes))){
        auto* entry=reinterpret_cast<void*>(perform);
        if(MH_CreateHook(entry,reinterpret_cast<void*>(&PlayerActionHook),reinterpret_cast<void**>(&originalPlayerAction))==MH_OK&&
           MH_EnableHook(entry)!=MH_OK){MH_RemoveHook(entry);originalPlayerAction=nullptr;}
    }
}
struct DoorComponents {
    std::uintptr_t owner=0,open=0,pick=0,peek=0;
};
bool ReadDoorComponents(std::uintptr_t player,std::uintptr_t action,std::uint32_t type,DoorComponents& parts){
    if(!nativeDoorState||!player||!DoorAction(type)||!Read(action+4,parts.owner)||!parts.owner)return false;
    // Same SingleDoor/MultiDoor lookup used by the native player. An aperture
    // is optional and both entries must belong to this exact door.
    const auto door=nativeDoorState(reinterpret_cast<void*>(player),reinterpret_cast<void*>(parts.owner));
    return door&&Read(door+0x3C,parts.open)&&Read(door+0x40,parts.pick)&&Read(door+0x44,parts.peek)&&
        (OpeningDoor(type)?parts.open:type==10?parts.pick:parts.peek)==action;
}
bool __fastcall CanPerformDoorHook(void* object,void*,void* actor){
    const auto player=reinterpret_cast<std::uintptr_t>(actor),action=reinterpret_cast<std::uintptr_t>(object);
    const bool vr=actionsInstalled&&config.actionsAtHand&&VRBridge::Requested()&&VRBridge::Ready();
    std::uint32_t command=0,actionKind=0;
    std::uintptr_t owned=0,hud=0,osd=0;
    if(vr&&ActionKind(action,actionKind)&&actionKind==0&&Read(action-4,command)&&
       (player==currentPlayer.load()||(OwnObjects(owned,hud,osd)&&owned==player))&&
       NativeInteractions::ReplacesPickup(command))return false;
    if(originalCanPerformAction(object,actor))return true;
    if(!vr)return false;
    std::uint32_t kind=0,flags=0;
    DoorComponents parts;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(!ActionKind(action,kind)||!DoorAction(kind)||
       !(NativePosture::Capture(image,player,read)&NativePosture::Valid)||
       !Read(player+0xBAE,flags)||(kind==11?(flags&0x20):!(flags&0x20))||
       !ReadDoorComponents(player,action,kind,parts)||!Write(player+0xBAE,flags^0x20u))return false;
    // Only retry the native eligibility query. All distance, lock, disabled
    // state and execution checks still run through the original action.
    const bool allowed=originalCanPerformAction(object,actor);
    Write(player+0xBAE,flags);
    return allowed;
}
bool DoorEntry(std::uintptr_t player,std::uintptr_t owner,std::uintptr_t action,std::uint32_t expected,
               std::uint32_t priority,NativeActionList::Entry& entry){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    NativeActionList::Entry candidate;
    std::uint32_t kind=0;
    std::uintptr_t parent=0,text=0;
    if(!ActionKind(action,kind)||(expected==2?!OpeningDoor(kind):kind!=expected)||!Read(action+4,parent)||parent!=owner||
       !Read(action-4,candidate.command)||NativeReference::ActionComponent(image,candidate.command,read)!=action||
       !Read(action+0x63,text)||!Read(text,candidate.caption)||!candidate.caption[0]||
       !std::memchr(candidate.caption,0,sizeof(candidate.caption))||
       !originalCanPerformAction||
       !CanPerformDoorHook(reinterpret_cast<void*>(action),nullptr,reinterpret_cast<void*>(player)))return false;
    candidate.extra=priority;entry=candidate;return true;
}
NativeActionExtension::DoorPolicy DoorActions(std::uintptr_t player,std::uintptr_t display,
                                              const NativeActionList::State& state){
    NativeActionExtension::DoorPolicy policy;
    using ContainerAction=NativeInteractions::ContainerAction;
    const auto container=NativeInteractions::AvailableContainerAction(player);
    if(container!=ContainerAction::None){
        const bool rifle=container==ContainerAction::UnpackRifle,pack=container==ContainerAction::PackRifle;
        policy.container.command=pack?NativeActionExtension::PackRifleId:
            rifle?NativeActionExtension::UnpackRifleId:NativeActionExtension::UnpackShotgunId;
        std::strcpy(policy.container.caption,pack?"Pack rifle":rifle?"Unpack rifle":"Take out shotgun");
        policy.container.extra=0x3E800000u;
    }
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const bool reverse=actionExtension.Owner()==display&&actionExtension.Ordered();
    for(unsigned i=0;i<state.count;++i){
        NativeActionList::Entry entry{};
        if(!Read(display+0x70+(reverse?state.count-1-i:i)*sizeof(entry),entry))break;
        if(!entry.command||NativeActionExtension::Reserved(entry.command))continue;
        const auto action=NativeReference::ActionComponent(image,entry.command,read);
        std::uint32_t type=0;
        if(!ActionKind(action,type)||!DoorAction(type))continue;
        auto& anchor=type==11?policy.peekEntry:policy.doorEntry;
        anchor=entry;
        DoorComponents parts;
        if(ReadDoorComponents(player,action,type,parts)){
            if(type==11){
                if(!DoorEntry(player,parts.owner,parts.pick,10,entry.extra,policy.doorEntry))
                    DoorEntry(player,parts.owner,parts.open,2,entry.extra,policy.doorEntry);
            }else DoorEntry(player,parts.owner,parts.peek,11,entry.extra,policy.peekEntry);
        }
        policy.door=policy.doorEntry.command;policy.peek=policy.peekEntry.command;
        break;
    }
    return policy;
}
bool ActionHintsEnabled(){
    return config.enabled&&config.actionsAtHand&&actionsInstalled&&actionExtensionsReady&&
        NativeUIWristQueueInstalled&&originalTextDraw;
}
ActionGesture::Mode CurrentActionGesture(){
    return ActionHintsEnabled()?NativeUIIPC::ReadActionGesture(shared,GetTickCount()):ActionGesture::Mode::Native;
}
bool PrimaryAction(std::uintptr_t display,const NativeActionList::State& state,std::uintptr_t player,
                   unsigned& index,NativeActionList::Entry& action){
    const auto door=DoorActions(player,display,state);
    if(state.hidden){
        if(!door.container.command)return false;
        index=state.count;action=door.container;return true;
    }
    const bool reverse=actionExtension.Owner()==display&&actionExtension.Ordered();
    bool found=false;
    for(unsigned i=0;i<state.count;++i){
        const auto row=reverse?state.count-1-i:i;
        NativeActionList::Entry entry{};
        if(!Read(display+0x70+row*sizeof(entry),entry))return false;
        if(!entry.command||NativeActionExtension::Reserved(entry.command)||NativeInteractions::ReplacesPickup(entry.command)||!entry.caption[0]||
           !std::memchr(entry.caption,0,sizeof(entry.caption)))continue;
        if(entry.command==door.Primary()){index=row;action=entry;return true;}
        if(!found){index=row;action=entry;found=true;}
        if(!door.Primary())break;
    }
    if(door.Primary()&&state.count<128){index=state.count;action=door.PrimaryEntry();return true;}
    if(!found&&door.container.command){index=state.count;action=door.container;return true;}
    return found;
}
bool SetActionViewport(std::uintptr_t display,const NativeActionList::State& state,unsigned selected,bool preserveWindow){
    unsigned rows=0,first=selected;
    if(selected>=state.count||!Read(display+0x26F8,rows)||rows<3||rows>5||
       (preserveWindow&&!Read(display+0x2678,first)))return false;
    first=NativeActionList::KeepSelectionVisible(state.count,rows,selected,first);
    const std::array<std::uint32_t,4> cursor={selected-first,first,selected,0};
    return Write(display+0x2674,cursor);
}
void MaintainActions(std::uintptr_t display,bool enabled,std::uintptr_t player=0){
    if(actionCancelOwner&&(!enabled||!CancelSelection(display)))actionCancelOwner=0;
    if(actionRestoreOwner!=display||!enabled){actionRestoreOwner=0;actionRestoreCommand=0;}
    auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    auto write=[](std::uintptr_t at,const auto& value){return Write(at,value);};
    const auto previous=actionExtension.Owner();
    // An old widget may retain its vtable bytes after level teardown. Losing
    // the current HUD/display identity revokes ownership; never write to or
    // invoke its native refresh through a previous-scene pointer.
    if(previous&&previous!=display)actionExtension.Forget();
    NativeActionList::State state;
    if(!enabled||!actionExtensionsReady||ActionGesture::Compact(CurrentActionGesture())||
       !NativeActionExtension::Header(image,display,read,state)||!state.open){
        actionRestoreOwner=0;actionRestoreCommand=0;
        if(actionExtension.Remove(image,read,write)&&nativeActionRefresh)
            if(NativeActionExtension::Header(image,display,read,state))nativeActionRefresh(reinterpret_cast<void*>(display));
        return;
    }
    std::array<char,64> cancel{};
    const bool wheel=NativeInteractions::WheelAvailable();
    if((!state.count||(wheel&&previous!=display))&&!LocalizedCancel(cancel)&&!state.count)return;
    const auto door=DoorActions(player,display,state);
    const auto change=actionExtension.Ensure(image,display,cancel.data(),read,write,wheel,door);
    if(change==NativeActionExtension::Change::Changed){
        if(NativeActionExtension::Header(image,display,read,state)){
            const auto count=NativeActionExtension::Tail(display,state,read);
            auto selected=state.selected;
            if(count&&actionRestoreOwner==display){
                for(unsigned n=count==3?0:state.count-count;n<state.count;++n){
                    NativeActionList::Entry entry;
                    if(Read(display+0x70+n*sizeof(entry),entry)&&entry.command==actionRestoreCommand){selected=n;break;}
                }
            }
            // The native direct selector scrolls the restored action to the
            // first row. Keep the current ordered rows until focus leaves them.
            if((count!=3||!SetActionViewport(display,state,selected,actionRestoreOwner==display))&&
               selected!=state.selected&&nativeActionSelect)
                nativeActionSelect(reinterpret_cast<void*>(display),reinterpret_cast<const NativeActionList::Entry*>(
                    display+0x70+selected*sizeof(NativeActionList::Entry)));
        }
        actionRestoreOwner=0;actionRestoreCommand=0;
        nativeActionRefresh(reinterpret_cast<void*>(display));++actionExtensions;
    }
}
bool RestoreOrderedActions(std::uintptr_t display){
    if(!actionExtension.Ordered()||actionExtension.Owner()!=display)return true;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto write=[](auto at,const auto& value){return Write(at,value);};
    NativeActionList::State state;
    if(NativeActionExtension::Header(image,display,read,state)&&state.open&&state.count>=4&&state.selected!=state.count-2){
        NativeActionList::Entry chosen;
        if(Read(display+0x70+state.selected*sizeof(chosen),chosen)){
            actionRestoreOwner=display;actionRestoreCommand=chosen.command;
        }
    }
    return actionExtension.BeforeMutation(image,display,read,write);
}
ActionAdd originalActionRemove=nullptr;
void __fastcall ActionRemoveHook(void* object,void*,const NativeActionList::Entry* entry){
    if(RestoreOrderedActions(reinterpret_cast<std::uintptr_t>(object)))originalActionRemove(object,entry);
}
void __fastcall ActionAddHook(void* object,void*,const NativeActionList::Entry* entry){
    const auto display=reinterpret_cast<std::uintptr_t>(object);
    if(entry&&entry->command&&!NativeActionExtension::Reserved(entry->command)){
        std::uintptr_t player=0,hud=0,osd=0,ownedDisplay=0;
        const bool ours=display==currentActionDisplay.load()||
            (OwnObjects(player,hud,osd)&&Read(hud+0xCA3,ownedDisplay)&&ownedDisplay==display);
        if(ours&&NativeInteractions::ReplacesPickup(entry->command))return;
    }
    if(actionExtension.Ordered()&&actionExtension.Owner()==display){
        if(RestoreOrderedActions(display))originalActionAdd(object,entry);
        return;
    }
    bool wasVirtual=false,keepCancel=actionExtensionsReady&&CancelSelection(display);
    if(actionCancelOwner==display&&!keepCancel)actionCancelOwner=0;
    if(actionExtensionsReady&&actionExtension.Owner()==display){
        NativeActionList::State before;
        if(NativeActionExtension::Header(image,display,[](std::uintptr_t at,auto& value){return Read(at,value);},before)){
            if(const auto tail=NativeActionExtension::Tail(display,before,[](std::uintptr_t at,auto& value){return Read(at,value);})){
                wasVirtual=NativeActionExtension::VirtualSelection(before,tail);
                NativeActionList::Entry selected;
                if(wasVirtual&&before.open&&Read(display+0x70+before.selected*sizeof(selected),selected)&&NativeActionExtension::Reserved(selected.command)){
                    actionRestoreOwner=display;actionRestoreCommand=selected.command;
                }
            }
        }
        // A changing world may add native choices while E is held. Return our
        // appended slots BEFORE the original collector checks its capacity128.
        // A virtual highlight becomes Cancel when the underlying list changes.
        actionExtension.PrepareCommit(image,display,
            [](std::uintptr_t at,auto& value){return Read(at,value);},
            [](std::uintptr_t at,const auto& value){return Write(at,value);});
        if(actionExtension.Owner()==display){
            NativeActionList::State state;
            if(NativeActionExtension::Header(image,display,[](std::uintptr_t at,auto& value){return Read(at,value);},state)&&
               NativeActionExtension::Tail(display,state,[](std::uintptr_t at,auto& value){return Read(at,value);})){++actionExtensionRejected;return;}
            actionExtension.Forget();
        }
        NativeActionList::State trimmed;NativeActionList::Entry cancel{};
        if(wasVirtual&&NativeActionExtension::Header(image,display,[](std::uintptr_t at,auto& value){return Read(at,value);},trimmed)&&
           trimmed.open&&trimmed.selected<trimmed.count&&Read(display+0x70+trimmed.selected*sizeof(cancel),cancel)&&NativeActionExtension::Cancel(cancel)){
            actionCancelOwner=display;actionCancelEntry=cancel;keepCancel=true;
        }
    }
    originalActionAdd(object,entry);
    if(keepCancel&&nativeActionSelect){
        bool retained=false;
        NativeActionList::State after;
        if(NativeActionExtension::Header(image,display,[](std::uintptr_t at,auto& value){return Read(at,value);},after)){
            for(unsigned n=after.count;n>0;--n){
                const auto at=display+0x70+(n-1)*sizeof(NativeActionList::Entry);NativeActionList::Entry cancel;
                if(Read(at,cancel)&&!std::memcmp(&cancel,&actionCancelEntry,sizeof(cancel))){
                    // Native insertion can move Cancel to another index. Use
                    // the stock Entry-based selector/scroll update rather
                    // than leave the old index pointing at a new world action.
                    nativeActionSelect(object,reinterpret_cast<const NativeActionList::Entry*>(at));retained=true;break;
                }
            }
        }
        // Keep the actual Cancel selected across an entire native collection
        // batch. Its second insertion can move it again before the next Tick.
        if(!retained)actionCancelOwner=0;
    }
}
NativeActionList::Entry* __fastcall ActionCommitHook(void* object,void*){
    const auto display=reinterpret_cast<std::uintptr_t>(object);
    if(actionCancelOwner==display)actionCancelOwner=0;
    const bool inventoryWasRebuilding=actionRestoreOwner==display&&
        actionRestoreCommand==NativeActionExtension::InventoryId&&!actionExtension.Ordered();
    if(actionRestoreOwner==display){actionRestoreOwner=0;actionRestoreCommand=0;}
    if(inventoryActionOwner==display){
        NativeInteractions::SetWheelPreview(0);
        inventoryActionOwner=0;
    }
    std::uintptr_t player=0,hud=0,osd=0,ownedDisplay=0;
    const bool own=actionExtensionsReady&&VRBridge::Requested()&&VRBridge::Ready()&&
        NativeCamera::InputContext()==VRIPC::kInputGame&&OwnObjects(player,hud,osd)&&
        Read(hud+0xCA3,ownedDisplay)&&ownedDisplay==display;
    const auto gesture=own?CurrentActionGesture():ActionGesture::Mode::Native;
    const bool compact=ActionGesture::Compact(gesture);
    NativeActionList::Entry primary{};
    bool commitPrimary=false;
    std::uint32_t containerCommand=0;
    unsigned temporaryCount=128;
    if(compact&&gesture!=ActionGesture::Mode::Cancel){
        NativeActionList::State state{};
        unsigned index=0;
        // The native E-up handler closes the display before asking it to commit.
        if(NativeActionExtension::Header(image,display,[](auto at,auto& value){return Read(at,value);},state)&&
           PrimaryAction(display,state,player,index,primary)){
            if(NativeActionExtension::Container(primary.command))containerCommand=primary.command;
            else if(index==state.count){
                if(Write(display+0x70+index*sizeof(primary),primary)&&Write(display+0x6C,state.count+1))
                    temporaryCount=state.count;
                else index=128;
            }
            if(!containerCommand)commitPrimary=index<128&&Write(display+0x267C,index);
        }
    }
    if(own&&!compact&&actionExtension.Ordered()&&actionExtension.Owner()==display){
        NativeActionList::State state;
        NativeActionList::Entry entry;
        if(NativeActionExtension::Header(image,display,[](auto at,auto& value){return Read(at,value);},state)&&
           state.selected<state.count&&Read(display+0x70+state.selected*sizeof(entry),entry)&&
           NativeActionExtension::Container(entry.command))containerCommand=entry.command;
    }
    const auto request=actionExtension.PrepareCommit(image,display,
        [](std::uintptr_t at,auto& value){return Read(at,value);},
        [](std::uintptr_t at,const auto& value){return Write(at,value);},&temporaryCount);
    auto* result=originalActionCommit(object);
    if(temporaryCount<128)Write(display+0x6C,temporaryCount);
    if(containerCommand){
        using ContainerAction=NativeInteractions::ContainerAction;
        const auto choice=containerCommand==NativeActionExtension::PackRifleId?ContainerAction::PackRifle:
            containerCommand==NativeActionExtension::UnpackRifleId?ContainerAction::UnpackRifle:ContainerAction::UnpackShotgun;
        NativeInteractions::RequestContainerAction(player,choice);
        return nullptr;
    }
    NativeActionList::Entry returned{};
    if(own&&result&&Read(reinterpret_cast<std::uintptr_t>(result),returned)&&NativeInteractions::ReplacesPickup(returned.command))
        return nullptr;
    if(own&&NativeActionJournal::enabled){
        NativeActionJournal::Event event;
        event.phase="action.menu";event.detail=compact?"quick selection":"expanded selection";
        event.player=player;event.flags=static_cast<unsigned>(gesture);
        NativeActionList::Entry selected{};
        if(result&&Read(reinterpret_cast<std::uintptr_t>(result),selected)){
            event.object=selected.command;std::memcpy(event.caption,selected.caption,sizeof(event.caption));
            event.caption[sizeof(event.caption)-1]=0;
        }
        NativeActionJournal::Record(event);
    }
    if(compact){
        if(!result||!Read(reinterpret_cast<std::uintptr_t>(result),returned))return nullptr;
        if(NativeActionExtension::Cancel(returned))return result;
        return commitPrimary&&returned.command==primary.command?result:nullptr;
    }
    if(result&&Read(reinterpret_cast<std::uintptr_t>(result),returned)&&
       (NativeActionExtension::Reserved(returned.command)||(inventoryWasRebuilding&&returned.command))){
        // A stale/partially rebuilt list must never send a private VR command
        // to the native action executor. Original commit already reset state.
        ++actionExtensionRejected;return nullptr;
    }
    if(request!=NativeActionExtension::Request::None){
        if(own&&result&&Read(reinterpret_cast<std::uintptr_t>(result),returned)&&NativeActionExtension::Cancel(returned)){
            if(request!=NativeActionExtension::Request::Inventory)pendingAction={request,player,osd,GetTickCount()};
        }else ++actionExtensionRejected;
    }
    return result;
}
void DispatchAction(std::uintptr_t player,std::uintptr_t osd,bool gameplay){
    if(pendingAction.request==NativeActionExtension::Request::None)return;
    if(!pendingAction.Valid(player,osd,GetTickCount())||!gameplay||NativeCamera::CinematicActive()||!VRBridge::Requested()||!VRBridge::Ready()){
        pendingAction.Clear();++actionExtensionRejected;return;
    }
    // Tick runs at completed-frame capture, after the CUI's native Cancel
    // handler returned and removed its temporary Cancel entry.
    const auto request=pendingAction.request;pendingAction.Clear();
    if(request==NativeActionExtension::Request::Map&&nativeMapOpen){nativeMapOpen(reinterpret_cast<void*>(osd),1);++actionMaps;}
    else if(request==NativeActionExtension::Request::Briefing&&nativeBriefingToggle){nativeBriefingToggle(reinterpret_cast<void*>(osd));++actionBriefings;}
}
bool Widen(const char* source,wchar_t* output,unsigned capacity){
    if(!source||!output||capacity<2)return false;
    // The native Text widget4B5870 copies this exact ActionDisplay caption.
    // Prefer valid UTF-8, then the game's Windows ANSI locale; no translation
    // keys or replacement labels are invented by the VR panel.
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,source,-1,output,static_cast<int>(capacity));
    if(!count)count=MultiByteToWideChar(CP_ACP,0,source,-1,output,static_cast<int>(capacity));
    return count>1&&count<=static_cast<int>(capacity);
}
bool CaptureActions(std::uintptr_t hud,NativeUIIPC::Actions& output){
    std::uintptr_t display=0;
    if(!config.actionsAtHand||!actionsInstalled||!Read(hud+0xCA3,display))return false;
    return NativeActionList::Capture(image,display,[](std::uintptr_t at,auto& value){return Read(at,value);},Widen,output);
}
bool NavigateActions(std::uintptr_t hud,NativeUIIPC::Command command){
    const int direction=NativeUIIPC::ActionDirection(command);
    std::uintptr_t display=0;
    if(!direction||!actionNavigationReady||hud!=currentHud.load()||ActionGesture::Compact(CurrentActionGesture())||
       NativeCamera::InputContext()!=VRIPC::kInputGame||!Read(hud+0xCA3,display))return false;
    const auto target=NativeActionList::NavigationTarget(image,display,direction,[](std::uintptr_t at,auto& value){return Read(at,value);});
    const auto call=direction<0?nativeActionPrevious:nativeActionNext;
    if(!target||!call)return false;
    call(reinterpret_cast<void*>(display));
    return true;
}
bool HideOwnedHud(std::uintptr_t hud){
    std::uintptr_t table=0;
    if(!hud||!VRBridge::Requested()||!VRBridge::Ready()||!Read(hud,table)||table!=NativeProfile::Address(image,0x328AB8))return false;
    // Visibility is a VR preference, not a lease on a replacement layer.
    // The wrist intentionally vanishes while lowered, and native animations
    // can change the active camera without relinquishing this player's HUD.
    if(hud==currentHud.load()&&currentPlayer.load())return true;
    std::uintptr_t player=0,owned=0,osd=0;
    return OwnObjects(player,owned,osd)&&hud==owned;
}
bool HideScreenActions(std::uintptr_t hud){
    if(!config.actionsAtHand||!HideOwnedHud(hud)||NativeCamera::InputContext()!=VRIPC::kInputGame||NativeCamera::CinematicActive())return false;
    if(NativeInventoryView::camera)return true;
    NativeUIIPC::Actions live{};
    return CaptureActions(hud,live)&&NativeUIIPC::ActionPanelVisible(shared,live,GetTickCount());
}
bool PrepareCaption(NativeCaption& caption,std::uintptr_t source,const char* value);
int OptionControl(std::uintptr_t widget){
    std::uintptr_t geometry=0,rootGeometry=0;
    if(!Read(widget+8,geometry)||!Read(vrOptions.root+8,rootGeometry))return -1;
    for(unsigned depth=0;geometry&&geometry!=rootGeometry&&depth<8;++depth){
        std::uintptr_t owner=0,parent=0;
        if(!Read(geometry+0x54,owner)||!Read(geometry+0x50,parent)||parent==geometry)return -1;
        if(MenuObjectNamed(owner,"0Graphics"))return 0;
        if(MenuObjectNamed(owner,"1Sound"))return 1;
        if(MenuObjectNamed(owner,"2Controls"))return 2;
        if(MenuObjectNamed(owner,"3Back"))return 3;
        geometry=parent;
    }
    return -1;
}
bool DrawOptionsMenu(std::uintptr_t source,std::uintptr_t buffer,std::uintptr_t camera,std::uintptr_t basis,
                     const Vec3& pixel,const char* widget,unsigned flags){
    if(!vrOptions.root||frontendLayout.root!=vrOptions.root)return false;
    const auto row=OptionControl(source);
    std::uintptr_t table=0;
    const bool headline=!std::strcmp(widget,"Headline");
    if(row<0&&!headline)return vrOptions.open&&!std::strcmp(widget,"SelectionBar");
    if(!Read(source,table)||table!=NativeProfile::Address(image,0x31C738))return vrOptions.open&&row>=0;
    const auto pitch=OptionRowSpacing();
    constexpr unsigned normalLight=163,focusedLight=255;
    const auto emit=[&](void* object,const Vec3& position,unsigned light){
        const auto layout=NativeFrontendLayout::Widget(frontendLayout.screen,frontendLayout.canvas,"Normal",position);
        const FrontendDraw draw{layout,buffer,0,false,light};
        const auto* previous=frontendDraw;
        frontendDraw=&draw;
        originalTextEmit(object,buffer,camera,basis,reinterpret_cast<std::uintptr_t>(&position),flags);
        frontendDraw=previous;
    };
    const auto paint=[&](VRSettingsCaption index,const char* text,float x,float y,bool focused){
        auto& caption=vrOptionCaptions[index];
        if(!PrepareCaption(caption,source,text))return false;
        emit(caption.widget.data(),{x,y,pixel.z},focused?focusedLight:normalLight);
        return true;
    };
    if(headline)return vrOptions.open&&paint(SettingsTitle,"VR Settings",pixel.x,pixel.y,true);
    if(row==3){
        if(!vrOptions.open)emit(reinterpret_cast<void*>(source),Add(pixel,{0,pitch,0}),vrOptions.entryFocused?normalLight:0);
        return true;
    }
    vrOptions.stockRows[row]=pixel;vrOptions.measured|=1u<<row;
    if(row!=2||frontendLayout.vrSettingsDrawn)return vrOptions.open;
    frontendLayout.vrSettingsDrawn=true;
    if(!vrOptions.open){
        paint(SettingsEntry,"VR Settings",pixel.x,pixel.y+pitch,vrOptions.entryFocused);
        if(vrOptions.entryFocused){
            emit(reinterpret_cast<void*>(source),pixel,normalLight);
            return true;
        }
        return false;
    }
    const auto first=(vrOptions.measured&1)?vrOptions.stockRows[0]:Vec3{pixel.x,pixel.y-2.f*pitch,pixel.z};
    const auto toggle=[&](VRSettingsRow option,VRSettingsCaption label,VRSettingsCaption value,const char* text,bool enabled){
        const auto y=first.y+option*pitch;
        const bool focused=vrOptions.selected==option;
        paint(label,text,first.x,y,focused);
        paint(value,enabled?"On":"Off",first.x+158.f,y,focused);
    };
    toggle(VRSettingsCrosshair,CrosshairLabel,CrosshairValue,"Crosshair",ContractsVRSettings::Crosshair());
    toggle(VRSettingsReload,ReloadLabel,ReloadValue,"Physical reload",ContractsVRSettings::PhysicalReload());
    paint(SettingsBack,"Back",first.x,first.y+VRSettingsBack*pitch,vrOptions.selected==VRSettingsBack);
    return true;
}
void __fastcall TextEmitHook(void* object,void*,std::uintptr_t buffer,std::uintptr_t camera,
                            std::uintptr_t basis,std::uintptr_t position,unsigned flags){
    const auto text=reinterpret_cast<std::uintptr_t>(object);
    if(text&&cuiSubtitleDraw.pair&&(text==cuiSubtitleDraw.text||text==cuiSubtitleDraw.outline)){
        const auto frame=NativeCamera::CurrentFrame();
        if(frame.cameraApplied&&frame.pair==cuiSubtitleDraw.pair&&frame.eye==cuiSubtitleDraw.eye)return;
    }
    if(frontendLayout.root){
        const auto read=[](auto at,auto& value){return Read(at,value);};
        const bool widget=NativeMenuNavigation::Owned(static_cast<std::uint32_t>(text),frontendLayout.root,read);
        std::uintptr_t geometry=0;
        const bool cursor=!widget&&Read(text+8,geometry)&&NativeMenuNavigation::IsCursorGeometry(image,geometry);
        std::array<char,48> name{};
        std::uintptr_t label=0;
        if(!cursor&&Read(text+4,label))Read(label,name);
        name.back()=0;
        bool version=false;
        if(!widget&&!cursor&&frontendLayout.screen==NativeFrontendLayout::Screen::Main&&!std::strcmp(name.data(),"Version")){
            std::uintptr_t wording=0;
            constexpr char versionLabel[]="Hitman Contracts Build";
            std::array<char,sizeof(versionLabel)-1> prefix{};
            version=Read(text+0xA1,wording)&&Read(wording,prefix)&&!std::memcmp(prefix.data(),versionLabel,prefix.size());
        }
        Vec3 pixel;
        if((widget||cursor||version)&&Read(position,pixel)&&Finite(pixel)){
            if(widget&&DrawOptionsMenu(text,buffer,camera,basis,pixel,name.data(),flags))return;
            const auto canvas=frontendLayout.canvas;
            const bool equipment=widget&&frontendLayout.screen==NativeFrontendLayout::Screen::Equipment;
            const bool row=equipment&&NativeFrontendLayout::ListPosition(canvas,name.data(),pixel);
            const bool footer=equipment&&!std::strcmp(name.data(),"Normal")&&NativeFrontendLayout::Footer(canvas,pixel);
            if(row)frontendLayout.drawnListBottom=std::max(frontendLayout.drawnListBottom,pixel.y+20.f);
            auto layout=NativeFrontendLayout::Widget(frontendLayout.screen,canvas,name.data(),pixel);
            if(cursor){
                // Native hit testing still uses the original screen coordinates.
                // Show its pointer at the relocated position without resizing it.
                const float x=pixel.x+layout.dx+(pixel.x-.5f*canvas.width)*(layout.x-1.f);
                const float y=pixel.y+layout.dy+(pixel.y-.5f*canvas.height)*(layout.y-1.f);
                layout={1.f,1.f,std::clamp(x,0.f,static_cast<float>(canvas.width))-pixel.x,
                                std::clamp(y,0.f,static_cast<float>(canvas.height))-pixel.y};
            }
            const bool selection=equipment&&!std::strcmp(name.data(),"SelectionBar");
            const FrontendDraw draw{layout,buffer,footer?163u:row?152u:0u,selection};
            const auto* previous=frontendDraw;
            frontendDraw=&draw;
            originalTextEmit(object,buffer,camera,basis,position,flags);
            frontendDraw=previous;
            return;
        }
    }
    originalTextEmit(object,buffer,camera,basis,position,flags);
}
void __fastcall TextDrawHook(void* object,void*,std::uintptr_t a,std::uintptr_t b,std::uintptr_t c,std::uintptr_t d){
    auto* pass=wristPass;
    const auto text=reinterpret_cast<std::uintptr_t>(object);
    if(pass&&pass->buffer==a&&pass->widget==Part::Actions){
        if(text==pass->actionFooter&&pass->hideActionFooter)return;
        const unsigned previous=pass->actionTextBatch;
        if(text==pass->actionFooter)pass->actionTextBatch=ActionFooter;
        else if(const auto row=std::find(pass->actionText.begin(),pass->actionText.end(),text);row!=pass->actionText.end())
            pass->actionTextBatch=ActionRowFirst+static_cast<unsigned>(row-pass->actionText.begin());
        originalTextDraw(object,a,b,c,d);
        pass->actionTextBatch=previous;
        return;
    }
    if(!pass||pass->buffer!=a||pass->widget!=Part::None){originalTextDraw(object,a,b,c,d);return;}
    if(text==pass->subtitle||text==pass->subtitleOutline){
        if(pass->replaceSubtitle)return;
        pass->widget=Part::Subtitles;
    }
    else if(text&&text==pass->messageBackdrop&&pass->active[static_cast<unsigned>(Part::Messages)])return;
    else if(text&&(text==pass->messages[0]||text==pass->messages[1])){
        pass->widget=Part::Messages;
        pass->messageBody=text==pass->messages[1];
    }
    originalTextDraw(object,a,b,c,d);
    pass->widget=Part::None;pass->messageBody=false;
}
void __fastcall ActionDrawHook(void* object,void*,std::uintptr_t a,std::uintptr_t b,std::uintptr_t c,std::uintptr_t d){
    if(NativeUIWristQueueInstalled){
        const auto part=wristPass?wristPass->widget:Part::None;
        if(wristPass&&wristPass->action==reinterpret_cast<std::uintptr_t>(object)){
            if(wristPass->hideActions||wristPass->compactAction)return;
            wristPass->widget=Part::Actions;
        }
        originalActionDraw(object,a,b,c,d);
        if(wristPass)wristPass->widget=part;
        return;
    }
    auto hud=currentHud.load();std::uintptr_t display=0;
    if(!hud){std::uintptr_t player=0,osd=0;OwnObjects(player,hud,osd);}
    // The native collector can replace its list after our completed-frame
    // sample. Resolve the live owned widget before its actual text draw.
    if(HideScreenActions(hud)&&Read(hud+0xCA3,display)&&display==reinterpret_cast<std::uintptr_t>(object)){++hiddenActionDraws;return;}
    originalActionDraw(object,a,b,c,d);
}
bool HideScreenWeapon(std::uintptr_t hud){
    return config.hideScreenWeapon&&HideOwnedHud(hud);
}
void __fastcall WeaponDrawHook(void* object,void*,std::uintptr_t a,std::uintptr_t b,std::uintptr_t c,std::uintptr_t d){
    if(NativeUIWristQueueInstalled){
        const auto part=wristPass?wristPass->widget:Part::None;
        if(wristPass&&wristPass->weapon==reinterpret_cast<std::uintptr_t>(object))wristPass->widget=Part::Weapon;
        originalWeaponDraw(object,a,b,c,d);
        if(wristPass)wristPass->widget=part;
        return;
    }
    auto hud=currentHud.load();std::uintptr_t widget=0,table=0;
    if(!hud){std::uintptr_t player=0,osd=0;OwnObjects(player,hud,osd);}
    if(HideScreenWeapon(hud)&&Read(hud+0xC8C,widget)&&widget==reinterpret_cast<std::uintptr_t>(object)&&
       Read(widget,table)&&table==NativeProfile::Address(image,0x328900)){++hiddenWeaponDraws;return;}
    originalWeaponDraw(object,a,b,c,d);
}
bool StockSprite(std::uintptr_t hud,unsigned index,NativeReticle::Sprite& sprite,std::uint32_t& texture){
    const auto address=hud+0x2B0+0x2C*index;
    std::uintptr_t header=0;
    unsigned capacity=0;
    Sprites stock{};
    return Read(address,header)&&Read(address+4,capacity)&&capacity&&capacity<=512&&Read(header,stock)&&
           Read(hud+0x1C+4*index,texture)&&texture&&
           Read(reinterpret_cast<std::uintptr_t>(stock.data),sprite)&&UsablePickupArt(sprite);
}
bool PrepareSilhouette(std::uintptr_t hud,unsigned batch,PickupIconSlot& slot,std::uint32_t& texture){
    if(!equipmentCutout||batch<3||batch>42||!StockSprite(hud,batch,slot.sprite,texture))return false;
    slot.sprite.color=0xFFFFFFFFu;
    slot.sprite.position={};
    slot.header={1,&slot.sprite};
    return true;
}
void __fastcall IgnoreCaptionGeometry(void*,void*){}
bool ReadCaptionArena(std::uintptr_t root,std::uintptr_t resources,CaptionArena& arena){
    std::uintptr_t database=0,renderer=0,rendererTable=0,allocatorTable=0,release=0,freeBlock=0;
    std::uint32_t shift=0,bucketCount=0;
    CaptionArena next;next.resources=resources;
    if(!Read(root+0xA5,database)||!Read(database+0xAD8,next.scene)||!next.scene||
       !Read(root+0x1719,renderer)||!Read(renderer,rendererTable)||
       (rendererTable!=NativeProfile::Address(image,0x32B110)&&rendererTable!=NativeProfile::Address(image,0x32B9A0))||
       !Read(renderer+0x9E,next.allocator)||!Read(next.allocator,allocatorTable)||
       !Read(allocatorTable+0x1C,release)||!Read(allocatorTable+0x28,freeBlock))return false;
    // Native ZText::Clear passes its streams through render+20h to this
    // arena's free method. Its first lookup indexes by (pointer-base)>>shift.
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    if(release!=image+(steam?0x2B3560:0x2B3230)||freeBlock!=image+(steam?0x2B36D0:0x2B33A0)||
       !Read(next.allocator+0x90,next.bins)||!next.bins||
       !Read(next.allocator+0x94,next.begin)||!next.begin||
       !Read(next.bins+0x3404,shift)||shift<4||shift>=31||
       !Read(next.bins+0x3408,bucketCount)||!bucketCount||bucketCount>256)return false;
    const auto span=static_cast<std::uint64_t>(bucketCount)<<shift;
    if(span>UINTPTR_MAX-next.begin)return false;
    next.bytes=static_cast<std::size_t>(span);
    arena=next;return true;
}
bool CaptionStreamsOwned(const NativeCaption& caption,const CaptionArena& arena){
    if(!(caption.arena==arena))return false;
    std::uintptr_t streams[3]{};
    std::uint32_t glyphs=0,groups=0;
    const auto* widget=caption.widget.data();
    std::memcpy(&streams[0],widget+0x30,sizeof(streams[0]));
    std::memcpy(&glyphs,widget+0x34,sizeof(glyphs));
    std::memcpy(&groups,widget+0x38,sizeof(groups));
    std::memcpy(&streams[1],widget+0x3C,2*sizeof(streams[0]));
    return arena.Contains(streams[0],glyphs,40)&&arena.Contains(streams[1],groups,4)&&arena.Contains(streams[2],groups,8);
}
bool PrepareCaption(NativeCaption& caption,std::uintptr_t source,const char* value){
    std::uintptr_t table=0,font=0,root=0,manager=0,render=0;
    CaptionArena arena;
    const auto plainText=NativeProfile::Address(image,0x31C738);
    const auto subtitleText=NativeProfile::Address(image,0x31D940);
    // The stock subtitle widget shares the ZText build/draw ABI. Use the
    // plain ZText table for private wrapped rows; keep its original font.
    if(!source||!value[0]||!Read(source,table)||(table!=plainText&&table!=subtitleText)||
       !Read(source+0x125,font)||!font||!Read(NativeProfile::Address(image,0x393DDC),root)||
       !Read(root+0x18AE,manager)||!Read(manager+0x18,render)||!render||!ReadCaptionArena(root,render,arena))return false;
    if(!captionTable[0]){
        const unsigned char buildSignature[]={0xB8,0x64,0x9C,0,0,0xE8};
        const unsigned char clearSignature[]={0x53,0x56,0x8B,0xF1,0x8B,0x46,0x30};
        std::array<unsigned char,sizeof(buildSignature)> build{};
        std::array<unsigned char,sizeof(clearSignature)> clear{};
        decltype(captionTable) methods{};
        if(!Read(plainText,methods)||!Read(methods[0x15C/4],build)||std::memcmp(build.data(),buildSignature,build.size())||
           !Read(methods[0x13C/4],clear)||std::memcmp(clear.data(),clearSignature,clear.size()))return false;
        // Rebuild normally updates the widget's scene geometry. Our private
        // text uses the same font and layout code and has no scene node.
        methods[0x138/4]=reinterpret_cast<std::uintptr_t>(&IgnoreCaptionGeometry);
        captionTable=methods;
    }
    auto& storage=caption.widget;
    const auto write=[&](unsigned offset,const auto& data){std::memcpy(storage.data()+offset,&data,sizeof(data));};
    std::uintptr_t geometry=0;
    if(!Read(source+8,geometry)||!geometry)return false;
    write(8,geometry); // DrawText reads the native transform; the builder never updates it.
    const bool live=CaptionStreamsOwned(caption,arena);
    if(live&&caption.font==font&&!std::strcmp(caption.value,value))return true;
    if(live){
        using Clear=void(__thiscall*)(void*);
        reinterpret_cast<Clear>(captionTable[0x13C/4])(storage.data());
    }
    storage.fill(0);
    caption.arena=arena;caption.font=font;
    std::strcpy(caption.value,value);
    write(0,captionTable.data());
    write(8,geometry);
    write(0x18,0xFFFFFFFFu);
    write(0x20,0x11u);
    write(0x24,0x80u);
    write(0x28,1.f);write(0x2C,1.f);
    write(0x94,static_cast<unsigned char>(10));
    write(0x95,static_cast<unsigned char>(255));
    write(0xA1,static_cast<const char*>(caption.value));
    write(0x125,font);
    write(0x129,64u);
    using Build=bool(__thiscall*)(void*);
    if(reinterpret_cast<Build>(captionTable[0x15C/4])(storage.data()))return true;
    caption.value[0]=0;
    return false;
}
template<class Add>
bool QueueNativeText(EquipmentText& rendered,NativeCaption& caption,std::uintptr_t source,std::uintptr_t buffer,
                     std::uintptr_t camera,float depth,const char* value,Add add,bool additive=false){
    if(!originalTextDraw||!PrepareCaption(caption,source,value))return false;
    const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
    const Vec3 origin{0,0,depth};
    rendered.count=0;
    auto* previous=captionCapture;
    const auto previousBuffer=captionBuffer;
    captionCapture=&rendered;captionBuffer=buffer;
    originalTextDraw(caption.widget.data(),buffer,camera,reinterpret_cast<std::uintptr_t>(&basis),reinterpret_cast<std::uintptr_t>(&origin));
    captionCapture=previous;captionBuffer=previousBuffer;
    if(!rendered.count)return false;
    for(unsigned i=0;i<rendered.count;++i){
        auto& run=rendered.batches[i];
        auto* entry=originalEnqueue(reinterpret_cast<void*>(buffer),run.texture,&run.header,&run.basis,&run.origin,additive?12u:run.blend,run.kind);
        if(entry)add(*reinterpret_cast<Transform**>(static_cast<unsigned char*>(entry)+0x10),run.header);
    }
    return true;
}
unsigned SplitSubtitle(const char* text,SubtitleLines& lines) {
    constexpr unsigned Columns=72;
    const auto whitespace=[](char value){return value==' '||value=='\t'||value=='\r'||value=='\n';};
    unsigned count=0;
    while(*text){
        while(whitespace(*text))++text;
        if(!*text)break;
        if(count==lines.size())return 0;
        const char* end=text;
        const char* space=nullptr;
        unsigned columns=0;
        const unsigned limit=count+1==lines.size()?static_cast<unsigned>(lines[0].size()-2):Columns;
        while(*end&&*end!='\r'&&*end!='\n'&&columns<limit&&end-text<static_cast<int>(lines[0].size()-2)){
            if(whitespace(*end))space=end;
            end+=IsDBCSLeadByteEx(CP_ACP,static_cast<unsigned char>(*end))&&end[1]?2:1;
            ++columns;
        }
        if(*end&&!whitespace(*end)&&space)end=space;
        if(*end==' '&&end-text>40&&std::strcspn(end+1,"\r\n")<13){
            // Give a short trailing fragment a few whole words of context.
            const char* earlier=end-8;
            while(earlier>text&&*earlier!=' ')--earlier;
            if(earlier>text)end=earlier;
        }
        auto& line=lines[count++];
        std::memcpy(line.data(),text,end-text);
        line[end-text]=0;
        text=end;
    }
    return count;
}

bool ReadSubtitleText(std::uintptr_t widget,std::array<char,512>& text) {
    std::uintptr_t value=0;
    return widget&&Read(widget+0xA1,value)&&Read(value,text)&&std::memchr(text.data(),0,text.size())&&text[0];
}
std::uintptr_t SubtitleCui(std::uintptr_t osd,std::uintptr_t hud) {
    struct Cached {std::uintptr_t osd=0,hud=0,scene=0,cui=0;DWORD sampled=0;};
    static thread_local Cached cache;
    const auto db=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    std::uintptr_t scene=0;
    if(!db||!Read(db+0xAD8,scene)||!scene)return 0;
    const DWORD now=GetTickCount();
    if(cache.osd!=osd||cache.hud!=hud||cache.scene!=scene||(!cache.cui&&now-cache.sampled>=250))
        cache={osd,hud,scene,NativeInventoryView::FindCui(db,image),now};
    return NativeInventoryView::Object(cache.cui,NativeInventoryView::CuiTable,image)?cache.cui:0;
}
bool DrawSubtitle(WristPass& pass,const NativeCamera::Frame& frame,std::uintptr_t camera,std::uintptr_t osd) {
    cuiSubtitleDraw={};
    unsigned char active=0,setting=0,osdFlags=0;
    std::uintptr_t source=0;
    std::array<char,512> native{};
    // ZHM3CUI routes conversations and sequences to its own ZText (+110).
    // Its active flag is set after checking the game's subtitle preference.
    const auto cui=SubtitleCui(osd,pass.hud);
    const bool osdText=cui&&Read(cui+0xCAB,osdFlags)&&(osdFlags&0x20)&&Read(cui+0x110,source)&&ReadSubtitleText(source,native);
    if(!osdText){
        source=pass.subtitle;
        if(!Read(pass.hud+0xC62,active)||active!=1||!Read(pass.hud+0xC63,setting)||setting!=1||
           !ReadSubtitleText(source,native))return false;
    }
    SubtitleLines lines{};
    const unsigned count=SplitSubtitle(native.data(),lines);
    if(!count)return false;
    auto& cache=dialogueCaptions[frame.eye];
    for(unsigned i=0;i<count;++i)if(!PrepareCaption(cache[i],source,lines[i].data()))return false;

    std::array<Group,SubtitleRows> rows{};
    float scale=std::numeric_limits<float>::infinity(),fontHeight=0.f,blockWidth=0.f,behind=0.f;
    for(unsigned i=0;i<count;++i){
        auto& row=rows[i];
        if(!QueueNativeText(pass.submission->subtitleText[i],cache[i],source,pass.buffer,camera,10.f,lines[i].data(),
            [&](Transform* transform,const Sprites& sprites){row.Add(transform,sprites);})||!row.count||row.failed)return false;
        fontHeight=std::max(fontHeight,row.glyphHeight);
        const float width=row.right-row.left;
        blockWidth=std::max(blockWidth,width);
        for(unsigned glyph=0;glyph<row.count;++glyph)behind=std::max(behind,row.entries[glyph]->origin.z);
        if(width>0.f)scale=std::min(scale,ScreenTextWidth(nullptr)/width);
    }
    if(fontHeight<=0.f)return false;
    scale=std::min(scale,ScreenGlyphHeight/fontHeight);
    // Position the entire block above the lower comfort margin and use the
    // same angular font size and line pitch for every wrapped line.
    auto anchor=pass.anchor[static_cast<unsigned>(Part::Subtitles)];
    const float pitch=fontHeight*scale*1.32f;
    for(unsigned i=0;i<count;++i){
        auto at=anchor;
        at.y+=(.5f*(count-1)-i)*pitch*anchor.z;
        rows[i].Place(at,config.unitsPerMetre,Part::Subtitles,nullptr,false,0.f,1.f,nullptr,scale);
    }
    auto& plate=pass.submission->subtitlePlate;
    std::uint32_t texture=0;
    if(StockSprite(pass.hud,50,plate.sprite,texture)){
        // Sample inside the stock action highlight so the entire block uses
        // the same native alpha blend and stays behind the wrapped glyphs.
        const float depth=behind+1.f;
        const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
        const Vec3 origin{anchor.x/anchor.z*depth,anchor.y/anchor.z*depth,depth};
        plate.sprite.position={};
        plate.sprite.u0=plate.sprite.u1=.5f*(plate.sprite.u0+plate.sprite.u1);
        plate.sprite.v0=plate.sprite.v1=.12890625f;
        plate.sprite.width=(blockWidth*scale+.040f)*depth;
        plate.sprite.height=(fontHeight*scale+(count-1)*pitch+.021f)*depth;
        plate.sprite.color=0xCC000000u;
        plate.header={1,&plate.sprite};
        originalEnqueue(reinterpret_cast<void*>(pass.buffer),texture,&plate.header,&basis,&origin,10,1);
    }
    if(osdText){
        std::uintptr_t outline=0;
        Read(cui+0x114,outline);
        // The CUI submits its stock corner text through the shared glyph emitter.
        // Skip those two widgets for this eye only after their replacement is queued.
        cuiSubtitleDraw={source,outline,frame.pair,frame.eye};
    }
    return true;
}

void DrawEquipmentText(EquipmentText& rendered,NativeCaption& caption,std::uintptr_t text,std::uintptr_t buffer,
                       std::uintptr_t camera,Vec3 anchor,float scaleDepth,const char* value,bool wheel=false){
    Group group;
    QueueNativeText(rendered,caption,text,buffer,camera,10.f,value,
                    [&](Transform* transform,const Sprites& sprites){group.Add(transform,sprites);});
    group.Place(anchor,config.unitsPerMetre,wheel?Part::WheelLabel:Part::EquipmentLabel,nullptr,false,scaleDepth);
}

void RestoreHiddenVitals(WristPass& pass){
    auto& group=pass.groups[static_cast<unsigned>(Part::Vitals)];
    int hp=0;
    float alarmPulseSpeed=0.f;
    // The stock alarm setter uses pulse speed to decide if the glow is active.
    const bool showHealth=!group.Has(53)&&Read(pass.hud+0xCB4,hp)&&hp>0&&hp<=100;
    const bool showAlarm=!group.Has(54)&&Read(pass.hud+0xCC4,alarmPulseSpeed)&&alarmPulseSpeed>.1f;
    const unsigned counts[]={1,1,showHealth?1u:0u,showAlarm?2u:0u};
    // The game updates the atlas cells even when its visibility setters zero
    // their counts. Keep private copies alive through this eye's native queue.
    for(unsigned i=0;i<pass.submission->vitals.size();++i){
        const unsigned batch=51+i,count=counts[i];
        if(!count||group.Has(batch))continue;
        const auto address=pass.hud+0x2B0+0x2C*batch;
        auto& slot=pass.submission->vitals[i];
        std::uint32_t texture=0;
        std::uintptr_t header=0;
        unsigned capacity=0;
        Sprites stock{};
        if(!Read(address,header)||!Read(address+4,capacity)||capacity<count||!Read(header,stock)||!stock.data||
           !Read(pass.hud+0x1C+4*batch,texture)||!texture)continue;
        unsigned cells=0;
        for(unsigned cell=0;cell<count;++cell){
            NativeReticle::Sprite sprite;
            if(!Read(reinterpret_cast<std::uintptr_t>(stock.data)+cell*sizeof(sprite),sprite)||!Finite(sprite.position))continue;
            // The alarm animation uses signed dimensions to flip its glow.
            auto bounds=sprite;
            bounds.width=std::abs(sprite.width);bounds.height=std::abs(sprite.height);
            if(UsablePickupArt(bounds))slot.cells[cells++]=sprite;
        }
        if(!cells)continue;
        slot.header={cells,slot.cells.data()};
        EnqueueHook(reinterpret_cast<void*>(pass.buffer),nullptr,texture,&slot.header,
            reinterpret_cast<const Basis*>(pass.hud+0xC28),reinterpret_cast<const Vec3*>(address+8),batch==51?10u:11u,1);
    }
}

Transform* QueueButtonPlate(WristPass& pass,PickupIconSlot& button){
    std::uint32_t texture=0;
    if(!StockSprite(pass.hud,50,button.sprite,texture))return nullptr;
    const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
    const Vec3 origin{0,0,10.f};
    button.sprite.position={};
    button.sprite.v0=.171875f;button.sprite.v1=.0859375f;
    button.sprite.width=button.sprite.height;
    button.sprite.color=0xEA000000u;
    button.header={1,&button.sprite};
    auto* entry=originalEnqueue(reinterpret_cast<void*>(pass.buffer),texture,&button.header,&basis,&origin,10,1);
    return entry?*reinterpret_cast<Transform**>(static_cast<unsigned char*>(entry)+0x10):nullptr;
}

void DrawActionCue(WristPass& pass,const NativeCamera::Frame& frame,std::uintptr_t camera,
                   const NativeActionList::Entry& action){
    auto& group=pass.groups[static_cast<unsigned>(Part::Actions)];
    if(pass.compactAction?!action.command:!group.Has(50))return;
    auto& cue=pass.submission->cue;
    auto& text=captions[frame.eye];
    const auto addText=[&](EquipmentText& draw,NativeCaption& caption,const char* value,unsigned batch){
        // ZText adds its stock depth of six to the supplied origin.
        QueueNativeText(draw,caption,pass.actionText[0],pass.buffer,camera,0.f,value,
                        [&](Transform* transform,const Sprites& sprites){group.Add(transform,&sprites,batch);},
                        batch==ActionButtonGlyph);
    };
    if(pass.compactAction)
        addText(cue.title,text[CaptionSlots-2],action.caption,ActionRowFirst);
    if(auto* transform=QueueButtonPlate(pass,cue.button))group.Add(transform,&cue.button.header,ActionButtonPlate);
    addText(cue.buttonText,text[CaptionSlots-1],"Y",ActionButtonGlyph);
}

// Break long localized names at an existing word boundary. Both lines
// keep the same centred stock font, with the ammunition on its own row.
std::array<char,64> SplitWheelCaption(const char* value,const char*& second) {
    std::array<char,64> first{};
    const auto length=std::min<std::size_t>(std::strlen(value),first.size()-1);
    std::size_t split=length;
    if(length>23){
        for(std::size_t i=4;i+4<length;++i)
            if(value[i]==' '&&(split==length||std::max(i,length-i)<std::max(split,length-split)))split=i;
    }
    std::memcpy(first.data(),value,split);
    second=split==length?nullptr:value+split+1;
    return first;
}
bool DrawEquipment(WristPass& pass,std::uintptr_t camera,std::uintptr_t text,
                   unsigned eye,unsigned slot,Vec3 anchor,const NativeInteractions::Equipment& item,int gripHand=-1){
    auto& draw=pass.submission->equipment[slot];
    const float units=config.unitsPerMetre;
    const bool pickup=slot==PickupSlot;
    const float scaleDepth=pickup?.90f*units:std::max(anchor.z,.58f*units);
    const float offset=anchor.z/scaleDepth*units;
    const bool wheel=slot==WheelSlot;
    float gripLeft=anchor.x/anchor.z,gripY=anchor.y/anchor.z;
    std::uint32_t texture=0;
    if(PrepareSilhouette(pass.hud,item.iconBatch,draw.icon,texture)){
        const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
        const Vec3 origin{0,0,10.f};
        if(auto* entry=originalEnqueue(reinterpret_cast<void*>(pass.buffer),texture,&draw.icon.header,&basis,&origin,SilhouetteBlend,1)){
            CutOutPlate(entry,&draw.icon.header);
            Group group;
            auto* transform=*reinterpret_cast<Transform**>(static_cast<unsigned char*>(entry)+0x10);
            group.Add(transform,draw.icon.header);
            const bool utility=!item.firearm;
            const Vec3 artOffset=wheel?Vec3{0,.012f*offset,0}:Vec3{(utility?-.055f:-.038f)*offset,0,0};
            const bool placed=group.Place(Add(anchor,artOffset),units,Part::EquipmentIcon,nullptr,false,scaleDepth,
                                         wheel?.70f:utility?1.65f:1.f);
            if(pickup&&placed){
                Group bounds;
                bounds.Add(transform,draw.icon.header);
                if(!bounds.failed){
                    gripLeft=bounds.left;
                    gripY=.5f*(bounds.top+bounds.bottom);
                }
            }
        }
    }
    auto& label=captions[eye];
    if(wheel){
        const char* second=nullptr;
        const auto first=SplitWheelCaption(item.caption,second);
        if(texture)anchor.y-=.010f*offset;
        DrawEquipmentText(draw.name,label[slot*2],text,pass.buffer,camera,anchor,scaleDepth,first.data(),true);
        if(second){
            anchor.y-=.016f*offset;
            DrawEquipmentText(pass.submission->wheelContinuation,label[WheelContinuation],text,pass.buffer,camera,anchor,scaleDepth,second,true);
        }
    }else{
        anchor.x+=.004f*offset;
        if(item.magazine>=0)anchor.y+=.0075f*offset;
        DrawEquipmentText(draw.name,label[slot*2],text,pass.buffer,camera,anchor,scaleDepth,item.caption);
    }
    if(item.magazine>=0){
        anchor.y-=(wheel?.017f:.015f)*offset;
        char counter[32]{};
        if(item.reserve>=0)std::snprintf(counter,sizeof(counter),"%d / %d",item.magazine,item.reserve);
        else std::snprintf(counter,sizeof(counter),"%d",item.magazine);
        DrawEquipmentText(draw.ammo,label[slot*2+1],text,pass.buffer,camera,anchor,scaleDepth,counter,wheel);
    }
    if(pickup&&(draw.name.count||texture)){
        Group plate,glyph;
        auto& button=pass.submission->pickupButton;
        const auto grip=gripHand==0?"L GRIP":gripHand==1?"R GRIP":"GRIP";
        QueueNativeText(pass.submission->pickupButtonText,label[PickupButtonCaption],text,pass.buffer,camera,0.f,grip,
                        [&](Transform* transform,const Sprites& sprites){glyph.Add(transform,sprites);},true);
        if(glyph.count&&!glyph.failed){
            if(auto* transform=QueueButtonPlate(pass,button))plate.Add(transform,button.header);
            PlacePickupBadge(plate,glyph,gripLeft,gripY,.015f*units/scaleDepth);
        }
    }
    return draw.name.count!=0||texture!=0;
}
bool OwnObjects(std::uintptr_t& player,std::uintptr_t& hud,std::uintptr_t& osd){
    std::uintptr_t data=0,table=0;std::uint32_t reference=0;
    if(!Read(NativeProfile::Address(image,0x393E04),data)||!Read(data+8,player)||!Read(player,table)||table!=NativeProfile::Address(image,0x323D80)||
       !Read(data+0x18,osd)||!Read(osd,table)||!NativeMenuState::KnownOsdVtableRva(table-image)||
       !Read(player+0xBE6,reference)||!reference)return false;
    const auto database=NativeReference::Database(image,[](std::uintptr_t at,auto& value){return Read(at,value);});
    if(!database)return false;
    hud=reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),reference);
    return Read(hud,table)&&table==NativeProfile::Address(image,0x328AB8);
}
}

extern "C" {
void* NativeUIBatchOriginal=nullptr;
void* NativeUIBatchSkip=nullptr;
void* NativeInventoryFactoryOriginal=nullptr;
__attribute__((naked)) void NativeInventoryFactoryHook(){
    // Stock actor inventory creation tests the template, but not its
    // CreateInstance result. Its caller already accepts a null inventory.
    __asm__ __volatile__(
        "testl %esi,%esi\n\t"
        "jnz 1f\n\t"
        "xorl %eax,%eax\n\tpopl %ebx\n\tpopl %edi\n\tpopl %esi\n\tret $4\n\t"
        "1: jmp *_NativeInventoryFactoryOriginal\n\t");
}

// At589278 ECX is the exact native texture index, ESI the owning HUD. The
// native loop immediately replaces EAX and flags, including its skipped path.
// No HUD counts/state are modified: desktop/menu draws retain original data.
unsigned __cdecl NativeUIShouldSkip(std::uintptr_t hud,unsigned index){
    if(NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(hud),index))return 1;
    if(NativeUIWristQueueInstalled)return 0;
    if(NativeUIIPC::WeaponBatch(index)&&HideScreenWeapon(hud)){++hiddenBatches;++hiddenWeaponBatches;return 1;}
    if(index>=48&&index<=50&&HideScreenActions(hud)){++hiddenBatches;return 1;}
    if(index<51||index>54||!config.hideScreenVitals||!HideOwnedHud(hud))return 0;
    ++hiddenBatches;return 1;
}
__attribute__((naked)) void NativeUIBatchHook(){
    // Native wrist groups use every original batch. Only the center reticle
    // still needs the full register-preserving suppression call.
    __asm__ __volatile__(
        "pushfl\n\tcmpb $0,_NativeUIWristQueueInstalled\n\tje 2f\n\tcmpl $43,%ecx\n\tjb 3f\n\tcmpl $44,%ecx\n\tja 3f\n\t"
        "2: pushal\n\tmovl %esp,%eax\n\tsubl $544,%esp\n\tandl $-16,%esp\n\tfxsave (%esp)\n\tmovl %eax,512(%esp)\n\tfninit\n\t"
        "subl $8,%esp\n\tpushl 24(%eax)\n\tpushl 4(%eax)\n\tcall _NativeUIShouldSkip\n\taddl $16,%esp\n\t"
        "movl 512(%esp),%edx\n\tmovl %eax,28(%edx)\n\tfxrstor (%esp)\n\tmovl %edx,%esp\n\tpopal\n\tpopfl\n\t"
        "testl %eax,%eax\n\tjnz 1f\n\tjmp *_NativeUIBatchOriginal\n\t1: jmp *_NativeUIBatchSkip\n\t"
        "3: popfl\n\tjmp *_NativeUIBatchOriginal\n\t");
}
}

namespace NativeUI {
void EnableEquipmentCutout(){equipmentCutout=true;}
bool ConsumeEquipmentCutout(std::uintptr_t entry){
    for(unsigned i=0;i<cutoutCount;++i){
        if(reinterpret_cast<std::uintptr_t>(cutoutDraws[i].entry)!=entry)continue;
        const auto marked=cutoutDraws[i];
        cutoutDraws[i]=cutoutDraws[--cutoutCount];
        const Sprites* current=nullptr;
        return Read(entry+0x1C,current)&&current==marked.sprites;
    }
    return false;
}
void DrawHud(HudDraw original,void* object,std::uintptr_t buffer,std::uintptr_t camera,std::uintptr_t matrix,
    std::uintptr_t position,const NativeCamera::Frame& frame,bool mainSpace){
    const auto hud=reinterpret_cast<std::uintptr_t>(object);
    NativeHands::VisualTargets hands;
    std::uintptr_t player=0,owned=0,osd=0;
    if(!NativeUIWristQueueInstalled||!config.enabled||!mainSpace||!frame.cameraApplied||
       !VRBridge::Requested()||!VRBridge::Ready()||!OwnObjects(player,owned,osd)||owned!=hud){
        original(object,buffer,camera,matrix,position);
        return;
    }

    const bool wristActive=!frame.actionView&&!NativeCamera::ActionViewActive()&&!NativeCamera::CinematicActive()&&
        NativeCamera::InputContext()==VRIPC::kInputGame&&NativeHands::GetVisualTargets(hands)&&hands.player==player;

    WristPass pass;
    pass.hud=hud;pass.buffer=buffer;
    pass.hideActionFooter=config.actionsAtHand&&NativeCamera::InputContext()==VRIPC::kInputGame;
    Read(hud+0xCA3,pass.action);
    NativeActionList::State action;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const bool validAction=wristActive&&pass.action&&NativeActionExtension::Header(image,pass.action,read,action);
    const auto actionGesture=wristActive?CurrentActionGesture():ActionGesture::Mode::Native;
    Hands::TrackingFrame tracking;
    constexpr unsigned touchY=0x200u;
    // The host preserves physical Y while disabling world interaction input
    // in the action list. Inventory enables interaction again for Grip.
    const bool showVitalsAndWeapon=wristActive&&((NativeHands::GetVisualTracking(tracking)&&
        (tracking.hands[0].buttons&touchY))||actionGesture==ActionGesture::Mode::Preview||
        (actionGesture==ActionGesture::Mode::Expanded&&validAction&&action.open));
    pass.independentEquipment=config.hideScreenWeapon;
    pass.hideVitals=config.hideScreenVitals&&!showVitalsAndWeapon;
    const bool stereo=frame.pair&&frame.eye<2;
    if(stereo){
        pass.submission=&hudSubmissions[nextHudSubmission++%hudSubmissions.size()];
        pass.submission->stockTextCount=0;
    }
    NativeInteractions::Equipment equipment[EquipmentSlots]{};
    Vec3 equipmentAnchor[EquipmentSlots]{};
    int pickupHand=-1;
    if(showVitalsAndWeapon&&config.ammoAtWeapon&&config.hideScreenWeapon&&stereo){
        for(unsigned hand=0;hand<2;++hand)if(hands.active[hand]&&NativeInteractions::ReadEquipment(player,static_cast<int>(hand),equipment[hand])){
            auto& anchor=equipmentAnchor[hand];
            anchor=Anchor(frame.eyePose,hands.headPose,hands.pose[hand],hand?.024f:-.024f,.207f,config.unitsPerMetre);
            if(anchor.z<.15f*config.unitsPerMetre)equipment[hand]={};
        }
    }
    pass.hideActions=wristActive&&NativeInventoryView::camera!=0;
    Read(hud+0xC8C,pass.weapon);
    const auto selected=NativeInventoryView::selection;
    if(pass.hideActions&&stereo&&NativeInventoryView::presentationValid&&
       NativeInteractions::ReadWheelEquipment(player,selected.reference,equipment[2])){
        const auto& palm=NativeInventoryView::presentationPalm;
        const auto offset=NativeInventoryView::WheelWorld(palm.basis,selected.position);
        const auto world=Add(palm.position,Scale(offset,NativeInventoryView::PreviewScale*config.unitsPerMetre));
        const auto delta=Subtract(world,frame.eyePose.position);
        const float units=config.unitsPerMetre;
        equipmentAnchor[WheelSlot]={Dot(delta,frame.eyePose.basis.right),
            Dot(delta,frame.eyePose.basis.up)-.031f*units,Dot(delta,frame.eyePose.basis.forward)};
        if(equipmentAnchor[2].z<.15f*units)equipment[2]={};
    }
    if(pass.action){Read(pass.action+0x64,pass.actionFooter);Read(pass.action+0x48,pass.actionText);}
    if(originalTextDraw){
        Read(hud+0xCD9,pass.subtitle);Read(hud+0xCDD,pass.subtitleOutline);
        // InfoDisplay draws a separate full-width backdrop between the title
        // and message. Its width would otherwise determine the text size.
        std::uintptr_t info=0,infoTable=0,draw=0;
        if(Read(hud+0xCE5,info)&&Read(info,infoTable)&&infoTable==NativeProfile::Address(image,0x3254D0)&&
           Read(infoTable+0xC8,draw)&&draw==NativeProfile::Address(image,0x14E090)){
            Read(info+0x48,pass.messages);
            Read(info+0x50,pass.messageBackdrop);
        }
        constexpr auto subtitles=static_cast<unsigned>(Part::Subtitles),messages=static_cast<unsigned>(Part::Messages);
        pass.active[subtitles]=pass.active[messages]=true;
        pass.anchor[subtitles]=SubtitleAnchor(frame.eyePose,frame.headCenter,frame.headCenterValid,config.unitsPerMetre);
        pass.anchor[messages]={0,.215f*config.unitsPerMetre,.90f*config.unitsPerMetre};
        NativeInteractions::PickupHint pickup;
        if(wristActive&&stereo&&!pass.hideActions&&NativeInteractions::ReadPickupHint(pickup)&&pickup.player==player){
            const CameraPose point{{},{pickup.position[0],pickup.position[1],pickup.position[2]}};
            auto& anchor=equipmentAnchor[PickupSlot];
            anchor=Anchor(frame.eyePose,hands.headPose,point,0.f,0.f,config.unitsPerMetre);
            anchor.y+=.072f*anchor.z;
            if(anchor.z>=.15f*config.unitsPerMetre){equipment[PickupSlot]=pickup.equipment;pickupHand=pickup.hand;}
        }
    }
    const auto configure=[&](Part part,unsigned hand,float across,float above,bool enabled){
        if(!wristActive||!enabled||!hands.active[hand])return;
        const unsigned i=static_cast<unsigned>(part);
        pass.anchor[i]=Anchor(frame.eyePose,hands.headPose,hands.freePose[hand],across,above,config.unitsPerMetre);
        pass.active[i]=true;
    };
    const auto actions=static_cast<unsigned>(Part::Actions);
    configure(Part::Actions,0,.027f,.120f,config.actionsAtHand&&actionsInstalled&&pass.action&&!pass.hideActions);
    bool drawActionCue=false;
    NativeActionList::Entry primary{};
    if(pass.active[actions]&&stereo){
        auto& anchor=pass.anchor[actions];
        anchor.z=std::max(anchor.z,.24f*config.unitsPerMetre);
        unsigned slots=0,first=0;
        if(validAction&&ActionHintsEnabled()){
            drawActionCue=true;
            pass.compactAction=!action.open||ActionGesture::Compact(actionGesture);
            if(pass.compactAction){
                unsigned index=0;
                PrimaryAction(pass.action,action,player,index,primary);
            }
        }
        if(validAction&&!pass.compactAction&&action.open&&
           Read(pass.action+0x26F8,slots)&&slots>=3&&slots<=5&&Read(pass.action+0x2678,first)&&
           first<action.count&&action.selected>=first&&action.selected-first<slots){
            pass.actionRow=action.selected-first;
            pass.actionRows=std::min(slots,action.count-first);
            pass.actionsAbove=first+pass.actionRows<action.count;pass.actionsBelow=first>0;
            pass.actionPlate=pass.submission->plates;
        }
    }
    // The quick cue and the expanded action list are drawn on separate frames.
    // Vitals that belong to the list appear with its first laid-out row.
    const auto vitals=static_cast<unsigned>(Part::Vitals);
    if(config.wristHUD&&config.hideScreenVitals&&pass.active[actions]&&stereo&&!pass.actionRows)
        pass.hideVitals=true;
    configure(Part::Vitals,0,-.087f,.120f,config.wristHUD&&config.hideScreenVitals&&!pass.hideVitals);
    auto& vitalsAnchor=pass.anchor[vitals];
    vitalsAnchor.z=std::max(vitalsAnchor.z,.24f*config.unitsPerMetre);
    auto* previous=wristPass;
    wristPass=&pass;
    if(stereo&&pass.active[static_cast<unsigned>(Part::Subtitles)]){
        pass.replaceSubtitle=DrawSubtitle(pass,frame,camera,osd);
        if(pass.replaceSubtitle)++subtitlesPlaced;
    }
    original(object,buffer,camera,matrix,position);
    if(stereo&&pass.active[vitals]){
        RestoreHiddenVitals(pass);
        auto& group=pass.groups[vitals];
        std::array<float,2> viewport;
        if(group.Has(54)&&Read(hud+0xC50,viewport))group.AlignAlarm(viewport[0],viewport[1]);
    }
    wristPass=previous;
    if(drawActionCue)DrawActionCue(pass,frame,camera,primary);
    if(stereo){
        // All locations use the stock action font, including the first draw before a weapon is equipped.
        for(unsigned slot=0;slot<EquipmentSlots;++slot)
            if(equipment[slot].reference&&DrawEquipment(pass,camera,pass.actionText[0],frame.eye,slot,equipmentAnchor[slot],equipment[slot],pickupHand)&&slot==PickupSlot)
                ++pickupsPlaced;
    }
    const auto* fov=frame.pair&&frame.eye<2?frame.fov:nullptr;
    const auto place=[&](Part part){
        const auto i=static_cast<unsigned>(part);
        return pass.active[i]&&pass.groups[i].Place(pass.anchor[i],config.unitsPerMetre,
            part,part==Part::Subtitles?nullptr:fov,pass.compactAction,
            part==Part::Actions&&pass.active[vitals]?&pass.groups[vitals]:nullptr);
    };
    place(Part::Actions);
    for(unsigned i=0;i<PartCount;++i)if(static_cast<Part>(i)!=Part::Actions&&place(static_cast<Part>(i))){
        switch(static_cast<Part>(i)){
        case Part::Subtitles:++subtitlesPlaced;break;
        case Part::Messages:++messagesPlaced;break;
        default:break;
        }
    }
}

bool Initialize(Settings settings,Log log){
    config=settings;
    if(initialized)return true;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    // Independently verified Contracts1.74: health int0..100 setter589400;
    // alarm smoothing float0..1 setter5895A0; both original HUD values.
    const unsigned char healthSignature[]={0x8B,0x44,0x24,4,0x85,0xC0,0x7D,0x0C,0xC7,0x81,0xB4,0x0C,0,0,0,0,0,0};
    const unsigned char alarmSignature[]={0xD9,0x81,0xB8,0x0C,0,0,0xD8,0x1D,0x5C,0x2F,0x71,0};
    const unsigned char briefingSignature[]={0x51,0xA1,0xDC,0x3D,0x79,0,0x56,0x8B,0xF1,0x8A,0x8E,0x9A,0x0B,0,0,0x84,0xC9,0x57,0x75,0x17};
    const unsigned char resolveSignature[]={0x8B,0x49,4,0xE9,0xC8,0x5B,0,0};
    if(!Match(0x189400,healthSignature,sizeof(healthSignature))||!Match(0x1895A0,alarmSignature,sizeof(alarmSignature))||
       !Match(0x111DD0,briefingSignature,sizeof(briefingSignature))||!Match(0x299A0,resolveSignature,sizeof(resolveSignature))){
        if(log)log("Native UI signatures differ; original HUD retained.");return false;
    }
    const unsigned char layoutSignature[]={0x83,0xEC,0x40,0x53,0x56,0x33,0xDB,0x57,0x8B,0xF1,0x33,0xC0,0x8D,0x64,0x24,0};
    if(Match(HudLayout,layoutSignature,sizeof(layoutSignature))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,HudLayout));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&HudLayoutHook),reinterpret_cast<void**>(&originalHudLayout))==MH_OK){
            if(MH_EnableHook(target)==MH_OK){if(log)log("Native save HUD layout checks loaded object references.");}
            else MH_RemoveHook(target);
        }
    }
    const unsigned char objectLoadSignature[]={0x51,0x56,0x8D,0x44,0x24,4,0x50,0x8B,0xF1,0xE8,0xF2,0xFB,0xFF,0xFF};
    const unsigned char referenceLoadSignature[]={0x56,0x8B,0xF1,0x8B,0x4C,0x24,8,0x8B,6,0x6A,4,0x51,0x8B,0xCE,0xFF,0x50,0x18};
    if(Match(0x34E90,objectLoadSignature,sizeof(objectLoadSignature))&&Match(0x34A90,referenceLoadSignature,sizeof(referenceLoadSignature))){
        readSavedReference=reinterpret_cast<SaveReferenceReader>(NativeProfile::Address(image,0x34A90));
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x34E90));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&ReadSavedObjectHook),reinterpret_cast<void**>(&originalSavedObject))==MH_OK){
            if(MH_EnableHook(target)==MH_OK){if(log)log("Native save object reader validates tagged scene geometry.");}
            else MH_RemoveHook(target);
        }
    }
    constexpr std::uintptr_t inventoryFactory=0x119AE5;
    const unsigned char factorySignature[]={0x8B,0x1E,0x6A,1,0x8B,0xCF,0xFF,0x52,0x1C};
    if(Match(inventoryFactory,factorySignature,sizeof(factorySignature))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,inventoryFactory));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&NativeInventoryFactoryHook),&NativeInventoryFactoryOriginal)==MH_OK){
            if(MH_EnableHook(target)==MH_OK){if(log)log("Native actor inventory checks failed instance creation.");}
            else MH_RemoveHook(target);
        }
    }
    wchar_t name[100];NativeUIIPC::Name(name,100,GetCurrentProcessId());
    mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(NativeUIIPC::Shared),name);
    if(!mapping)return false;
    shared=static_cast<NativeUIIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(NativeUIIPC::Shared)));
    if(!shared){CloseHandle(mapping);mapping=nullptr;return false;}
    *shared=NativeUIIPC::Shared{};shared->gamePid=GetCurrentProcessId();
    const unsigned char batchSignature[]={0x8B,0x45,0,0x83,0x38,0,0x74,0x33,0x83,0xF9,0x33,0x77,0x16};
    const unsigned char skipSignature[]={0x8B,0x4C,0x24,0x44,0x41,0x83,0xC3,4,0x83,0xC5,0x2C};
    // This final submit guard also handles reticles repopulated by native
    // layout after AimUI's entry hook, even with all replacement HUDs off.
    if(Match(0x189278,batchSignature,sizeof(batchSignature))&&Match(0x1892B3,skipSignature,sizeof(skipSignature))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x189278));NativeUIBatchSkip=reinterpret_cast<void*>(NativeProfile::Address(image,0x1892B3));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&NativeUIBatchHook),&NativeUIBatchOriginal)==MH_OK){
            if(MH_EnableHook(target)==MH_OK)installed=true;else MH_RemoveHook(target);
        }
    }
    initialized=true;
    const unsigned char cursorEntry[]={0x8A,0x44,0x24,4,0x56,0x8B,0xF1,0x84,0xC0,0x8B,0x46,0x3C,0x74,0x37};
    const unsigned char cursorEnd[]={0x5E,0xC2,4,0};
    bool cursorInstalled=false;
    if(Match(0x217E00,cursorEntry,sizeof(cursorEntry))&&Match(0x217E87,cursorEnd,sizeof(cursorEnd))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x217E00));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&CursorGeometryVisibilityHook),reinterpret_cast<void**>(&originalCursorGeometryVisibility))==MH_OK){
            if(MH_EnableHook(target)==MH_OK)cursorInstalled=true;
            else MH_RemoveHook(target);
        }
    }
    if(log)log(cursorInstalled?"Native cursor Show filtered before rendering while VR is active.":"Native cursor visibility signature/hook unavailable; frame polling retained.");
    cinematicReady=NativeCinematic::Signatures(image,[](std::uintptr_t at,auto& value){return Read(at,value);});
    if(log)log(cinematicReady?"Native cinematic detection ready; movie/cut-sequence Escape aliases retain original skip permissions.":"Native cinematic signatures differ; special movie controller routing unavailable.");
    const unsigned char magazineGetter[]={0x8B,0x81,0x83,0,0,0,0xC3};
    const unsigned char reserveFinder[]={0x56,0x57,0x8B,0xF9,0x8B,0x87,0x4B,4,0,0,0x85,0xC0,0x75,7};
    const unsigned char reserveFinderEnd[]={0xF6,0xD8,0x5F,0x1B,0xC0,0x23,0xC6,0x5E,0xC2,4,0};
    const unsigned char reserveGetter[]={0x8B,0x41,0x6F,0xC3};
    ammoReady=Match(0x76B70,magazineGetter,sizeof(magazineGetter))&&Match(0x811F0,reserveFinder,sizeof(reserveFinder))&&
        Match(0x8127C,reserveFinderEnd,sizeof(reserveFinderEnd))&&Match(0x78430,reserveGetter,sizeof(reserveGetter));
    const unsigned char weaponDraw[]={0x83,0xEC,0x24,0x53,0x56,0x8B,0xF1,0x8A,0x86,0xE6,0,0,0,0x84,0xC0,0x57};
    const unsigned char weaponDrawEnd[]={0x5F,0x5E,0x5B,0x83,0xC4,0x24,0xC2,0x10,0};
    if(config.hideScreenWeapon&&Match(0x1847A0,weaponDraw,sizeof(weaponDraw))&&Match(0x184816,weaponDrawEnd,sizeof(weaponDrawEnd))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x1847A0));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&WeaponDrawHook),reinterpret_cast<void**>(&originalWeaponDraw))==MH_OK){
            if(MH_EnableHook(target)==MH_OK)weaponDrawInstalled=true;else MH_RemoveHook(target);
        }
    }
    if(log)log(ammoReady?"Native per-hand ammunition getters ready; magazines and reserve use actual owned firearms.":"Native ammunition signatures differ; weapon ammo panels unavailable.");
    // Native ActionDisplay v100/v104, no stack arguments. These methods
    // preserve the game's selection/scroll/sound/update and never commit it.
    // Navigation remains available when only the hand-panel option is off.
    const unsigned char next[]={0x56,0x8B,0xF1,0x8B,0x46,0x6C,0x83,0xF8,2,0x72,0x45,0x8B,0x8E,0x7C,0x26,0,0,0x41};
    const unsigned char previous[]={0x56,0x8B,0xF1,0x83,0x7E,0x6C,2,0x72,0x47,0x8B,0x86,0x7C,0x26,0,0,0x85,0xC0,0x74,0x3D};
    const unsigned char nextEnd[]={0x89,0x96,0x7C,0x26,0,0,0x5E,0xFF,0xA0,0xB4,0,0,0};
    const unsigned char previousEnd[]={0x89,0x96,0x7C,0x26,0,0,0x5E,0xFF,0xA0,0xB4,0,0,0};
    if(Match(NativeActionList::NextRva,next,sizeof(next))&&Match(NativeActionList::PreviousRva,previous,sizeof(previous))&&
       Match(0x14EFE3,nextEnd,sizeof(nextEnd))&&Match(0x14F043,previousEnd,sizeof(previousEnd))){
        nativeActionNext=reinterpret_cast<Toggle>(NativeProfile::Address(image,NativeActionList::NextRva));
        nativeActionPrevious=reinterpret_cast<Toggle>(NativeProfile::Address(image,NativeActionList::PreviousRva));
        actionNavigationReady=true;
    }
    if(log)log(actionNavigationReady?"Native action selection ready; controller steps use original bounded list navigation, E release still commits.":"Native action navigation signatures differ; controller action steps are not applied.");
    // Retail CUI constructs localized Cancel with command0/priority0 and
    // passes the Entry* from ActionDisplay vE4 to its original Cancel handler.
    const unsigned char cancelBuild[]={0x6A,0x40,0x50,0x8D,0x84,0x24,0x20,1,0,0,0x50};
    const unsigned char cancelId[]={0xC7,0x84,0x24,0x14,1,0,0,0,0,0,0,0x8B,0x11};
    const unsigned char commitChoice[]={0x8B,0x81,0x7C,0x26,0,0,0x33,0xD2,0x89,0x91,0x7C,0x26,0,0};
    // Both installers validate the same original entry. Cache it before
    // MinHook replaces its first bytes for the native panel-choice detour.
    const bool commitVerified=Match(NativeActionExtension::CommitRva,commitChoice,sizeof(commitChoice));
    const unsigned char entryGetter[]={0x8B,0x44,0x24,4,0x39,0x41,0x6C,0x76,0x0A,0x8D,4,0xC0,0x8D,0x44,0xC1,0x70};
    const unsigned char refresh[]={0x83,0xEC,0x10,0x53,0x55,0x56,0x8B,0xF1,0x8A,0x8E,4,0x27,0,0};
    const unsigned char mapOpen[]={0x51,0x53,0x55,0x8B,0xE9,0x8A,0x85,0x98,0x0B,0,0,0x84,0xC0,0x56,0x57};
    const unsigned char mapEnd[]={0x5F,0x5E,0x5D,0x5B,0x59,0xC2,4,0};
    const unsigned char capacity[]={0x3D,0x80,0,0,0};
    const unsigned char addChoice[]={0x83,0xEC,0x4C,0x55,0x56,0x8B,0x74,0x24,0x58};
    const unsigned char addEnd[]={0x5E,0x5D,0x83,0xC4,0x4C,0xC2,4,0};
    const unsigned char selectChoice[]={0x53,0x55,0x56,0x8B,0xF1,0x8B,0x46,0x6C,0x57,0x33,0xFF,0x85,0xC0};
    const unsigned char selectEnd[]={0x8B,0x16,0x8B,0xCE,0xFF,0x92,0xB4,0,0,0,0x5F,0x5E,0x5D,0x5B,0xC2,4,0};
    const unsigned char localeConstructor[]={0x8B,0xC1,0xC7,0,0x18,0x23,0x71,0};
    const unsigned char localeLookup[]={0x8B,0x54,0x24,4,0x81,0xEC,0xC8,0,0,0};
    const unsigned char localeEnd[]={0x5F,0x5E,0x5B,0x81,0xC4,0xC8,0,0,0,0xC2,8,0};
    if(actionNavigationReady&&Match(0x15ADD6,cancelBuild,sizeof(cancelBuild))&&Match(0x15AE01,cancelId,sizeof(cancelId))&&
       commitVerified&&Match(0x14F3D0,entryGetter,sizeof(entryGetter))&&
       Match(NativeActionExtension::RefreshRva,refresh,sizeof(refresh))&&Match(NativeActionExtension::MapRva,mapOpen,sizeof(mapOpen))&&Match(0x11204B,mapEnd,sizeof(mapEnd))&&
       Match(0x14E971,capacity,sizeof(capacity))&&Match(0x14E940,addChoice,sizeof(addChoice))&&Match(0x14EA8B,addEnd,sizeof(addEnd))&&
       Match(0x14EC80,selectChoice,sizeof(selectChoice))&&Match(0x14ED44,selectEnd,sizeof(selectEnd))&&Match(0x31C10,localeConstructor,sizeof(localeConstructor))&&
       Match(0x31E90,localeLookup,sizeof(localeLookup))&&Match(0x31EF0,localeEnd,sizeof(localeEnd))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,NativeActionExtension::CommitRva));
        auto* addTarget=reinterpret_cast<void*>(NativeProfile::Address(image,0x14E940));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&ActionCommitHook),reinterpret_cast<void**>(&originalActionCommit))==MH_OK){
            if(MH_CreateHook(addTarget,reinterpret_cast<void*>(&ActionAddHook),reinterpret_cast<void**>(&originalActionAdd))==MH_OK&&
               MH_EnableHook(addTarget)==MH_OK&&MH_EnableHook(target)==MH_OK){
                nativeActionRefresh=reinterpret_cast<Toggle>(NativeProfile::Address(image,NativeActionExtension::RefreshRva));
                nativeActionSelect=reinterpret_cast<ActionSelect>(NativeProfile::Address(image,0x14EC80));
                nativeMapOpen=reinterpret_cast<MapOpen>(NativeProfile::Address(image,NativeActionExtension::MapRva));
                nativeBriefingToggle=reinterpret_cast<Toggle>(NativeProfile::Address(image,0x111DD0));actionExtensionsReady=true;
            }else{MH_RemoveHook(addTarget);MH_RemoveHook(target);}
        }
    }
    if(log)log(actionExtensionsReady?"Native E list: contextual actions, Inventory, Map and Mission briefing.":"Native E-list extension signatures differ; original actions and Cancel retained.");
    InstallWorldActionDispatch();
    if(config.actionsAtHand){
        const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
        const auto door=image+(steam?0x137C70:0x137C60);
        const auto canPerform=image+(steam?0x90E60:0x90E50);
        constexpr unsigned char doorPrefix[]={0x56,0x8B,0x74,0x24,0x08,0x68};
        constexpr unsigned char checkPrefix[]={0x83,0xEC,0x18,0x56,0x8B,0xF1,0xF6,0x46,0x4A,0x05,0x57};
        unsigned char doorBytes[sizeof(doorPrefix)]{},checkBytes[sizeof(checkPrefix)]{};
        std::uintptr_t method=0;
        if(Read(door,doorBytes)&&!std::memcmp(doorBytes,doorPrefix,sizeof(doorPrefix))&&
           Read(canPerform,checkBytes)&&!std::memcmp(checkBytes,checkPrefix,sizeof(checkPrefix))&&
           Read(NativeProfile::Address(image,0x31A310)+0x7C,method)&&method==canPerform){
            auto* target=reinterpret_cast<void*>(canPerform);
            nativeDoorState=reinterpret_cast<DoorState>(door);
            if(MH_CreateHook(target,reinterpret_cast<void*>(&CanPerformDoorHook),reinterpret_cast<void**>(&originalCanPerformAction))==MH_OK&&
               MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalCanPerformAction=nullptr;}
        }
        if(actionExtensionsReady&&NativeInteractions::WheelAvailable()){
            InstallActionRows();
            const auto remove=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x14EB00:0x14EAF0);
            constexpr unsigned char prefix[]={0x53,0x55,0x8B,0xD9,0x8B,0x43,0x6C,0x56,0x33,0xED,0x85,0xC0,0x57};
            unsigned char bytes[sizeof(prefix)]{};
            std::uintptr_t method=0;
            if(Read(NativeProfile::Address(image,0x325668)+0xE8,method)&&method==remove&&
               Read(remove,bytes)&&!std::memcmp(bytes,prefix,sizeof(bytes))){
                auto* target=reinterpret_cast<void*>(remove);
                if(MH_CreateHook(target,reinterpret_cast<void*>(&ActionRemoveHook),reinterpret_cast<void**>(&originalActionRemove))==MH_OK)
                    if(MH_EnableHook(target)!=MH_OK)MH_RemoveHook(target);
            }
        }
        const unsigned char draw[]={0x83,0xEC,0x30,0x53,0x55,0x56,0x8B,0xF1,0x8A,0x86,0x01,0x27,0,0,0x84,0xC0,0x57};
        const unsigned char drawEnd[]={0x5F,0x5E,0x5D,0x5B,0x83,0xC4,0x30,0xC2,0x10,0};
        const unsigned char caption[]={0x8B,0x41,0x6C,0x85,0xC0,0x74,0x15,0x8B,0x44,0x24,4,0x8D,4,0xC0,0x8D,0x44,0xC1,0x70};
        if(Match(0x14F500,draw,sizeof(draw))&&Match(0x14F5E0,drawEnd,sizeof(drawEnd))&&Match(0x14F3A0,caption,sizeof(caption))&&commitVerified){
            auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x14F500));
            if(MH_CreateHook(target,reinterpret_cast<void*>(&ActionDrawHook),reinterpret_cast<void**>(&originalActionDraw))==MH_OK){
                if(MH_EnableHook(target)==MH_OK)actionsInstalled=true;else MH_RemoveHook(target);
            }
        }
        if(log)log(actionsInstalled?"Native E actions: original captions and selection exported.":"Native action display signature/hook unavailable; original E list retained.");
    }
    const unsigned char enqueue[]={0x56,0x57,0x8B,0x7C,0x24,0x10,0x83,0x3F,0,0x75,7,0x5F,0x33,0xC0,0x5E,0xC2,
        0x18,0,0x8B,0x44,0x24,0x20,0x8B,0x54,0x24,0x1C,0x8B,0x49,0x0C,0x50,0x8B,0x44,0x24,0x10,0x52,0x50,
        0xE8,0x57,0xE1,0xFD,0xFF,0x8B,0xF0,0x85,0xF6,0x75,5,0x5F,0x5E,0xC2,0x18,0,
        0x8B,0x54,0x24,0x14,0x8B,0x4E,0x10,0xE8,0x20,0xCC,0xF3,0xFF};
    const unsigned char queueHeader[]={0x89,0x7E,0x1C,0x5F,0x8B,0xC6,0x5E,0xC2,0x18,0};
    if(config.nativeHudRender&&Match(0x2E0A00,enqueue,sizeof(enqueue))&&Match(0x2E0A5A,queueHeader,sizeof(queueHeader))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0x2E0A00));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&EnqueueHook),reinterpret_cast<void**>(&originalEnqueue))==MH_OK){
            if(MH_EnableHook(target)==MH_OK)NativeUIWristQueueInstalled=true;else MH_RemoveHook(target);
        }
    }
    if(log)log(NativeUIWristQueueInstalled?"Native wrist HUD: original weapon, vitals and action sprite groups use tracked hands.":"Native wrist HUD sprite hook unavailable; existing HUD path retained.");
    const unsigned char textDraw[]={0x8B,1,0x33,0xD2,0x8A,0x91,0x94,0,0,0,0x52,0x8B,0x54,0x24,0x14};
    if(NativeUIWristQueueInstalled&&Match(0xB4960,textDraw,sizeof(textDraw))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0xB4960));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&TextDrawHook),reinterpret_cast<void**>(&originalTextDraw))==MH_OK){
            if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalTextDraw=nullptr;}
        }
    }
    const unsigned char textEmit[]={0x83,0xEC,0x30,0x53,0x55,0x56,0x8B,0xF1,0x8B,0x46,0x40,0x85,0xC0,0x57};
    if(originalTextDraw&&Match(0xB47B0,textEmit,sizeof(textEmit))){
        auto* target=reinterpret_cast<void*>(NativeProfile::Address(image,0xB47B0));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&TextEmitHook),reinterpret_cast<void**>(&originalTextEmit))==MH_OK){
            if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalTextEmit=nullptr;}
        }
    }
    if(originalTextEmit&&NativeUIWristQueueInstalled){
        InstallScrollViewport();
        InstallOptionsMenu();
    }
    return true;
}
void Tick(unsigned width,unsigned height){
    if(!shared)return;
    NativeUIIPC::Frame frame{};frame.tick=GetTickCount();frame.enabled=VRBridge::Requested()&&VRBridge::Ready();
    std::uintptr_t player=0,hud=0,osd=0;
    const bool missionHud=frame.enabled&&OwnObjects(player,hud,osd);
    if(missionHud){
        unsigned char flags[6]{};int value=0;float tension=0;
        if(Read(osd+0xB97,flags)){
            const auto context=NativeMenuState::DecodeFlags(flags);frame.gameplay=context==VRIPC::kInputGame;frame.briefing=flags[3]==1;
            if(context==VRIPC::kInputInventory)frame.enabled|=NativeUIIPC::Inventory;
            if(context==VRIPC::kInputMap)frame.enabled|=NativeUIIPC::Map;
        }
        DispatchAction(player,osd,frame.gameplay!=0);
        if(Read(osd+0xB97,flags)){
            const auto context=NativeMenuState::DecodeFlags(flags);frame.gameplay=context==VRIPC::kInputGame;frame.briefing=flags[3]==1;
            frame.enabled&=~(NativeUIIPC::Inventory|NativeUIIPC::Map);
            if(context==VRIPC::kInputInventory)frame.enabled|=NativeUIIPC::Inventory;
            if(context==VRIPC::kInputMap)frame.enabled|=NativeUIIPC::Map;
        }
        std::uintptr_t actionDisplay=0;
        if(!Read(hud+0xCA3,actionDisplay))actionDisplay=0;
        if(frame.gameplay)frame.enabled|=NativePosture::Capture(image,player,[](std::uintptr_t at,auto& value){return Read(at,value);});
        if(frame.gameplay){
            const auto interaction=NativeInteractions::Snapshot();
            if(interaction.player==player&&interaction.bodyMask)frame.enabled|=NativePosture::Dragging;
        }
        MaintainActions(actionDisplay,frame.gameplay!=0,player);
        if(Read(hud+0xCB4,value)&&value>=0&&value<=100&&Read(hud+0xCB8,tension)&&std::isfinite(tension)&&tension>=-.02f&&tension<=1.02f){
            frame.vitalsValid=1;frame.health=value;frame.alarm=std::fmin(1.f,std::fmax(0.f,tension));
        }
        currentPlayer=player;currentHud=hud;health=frame.health;alarm=frame.alarm;++samples;
        if(frame.gameplay&&config.ammoAtWeapon&&ammoReady){
            const auto database=NativeReference::Database(image,[](std::uintptr_t at,auto& value){return Read(at,value);});
            if(database)for(unsigned side=0;side<2;++side){
                using Getter=int(__thiscall*)(void*);
                if(NativeUIData::CaptureAmmo(image,static_cast<std::uint32_t>(player),side,[](std::uintptr_t at,auto& value){return Read(at,value);},
                    [database](std::uint32_t ref){return static_cast<std::uint32_t>(reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(reinterpret_cast<void*>(database),ref));},
                    [](std::uint32_t own,std::uint32_t item){using Find=std::uintptr_t(__thiscall*)(void*,void*);return reinterpret_cast<Find>(NativeProfile::Address(image,0x811F0))(reinterpret_cast<void*>(own),reinterpret_cast<void*>(item));},
                    [](std::uintptr_t ammo){return reinterpret_cast<Getter>(NativeProfile::Address(image,0x78430))(reinterpret_cast<void*>(ammo));},frame.ammo[side]))++ammoSamples;
            }
        }
        std::uintptr_t display=0;
        if(frame.gameplay&&CaptureActions(hud,frame.actions)&&Read(hud+0xCA3,display)){
            currentActionDisplay=display;if(NativeUIIPC::ValidActions(frame.actions))++actionSamples;
        }else currentActionDisplay=0;
    }else{currentPlayer=0;currentHud=0;currentActionDisplay=0;MaintainActions(0,false);pendingAction.Clear();NativeCameraOwned::scriptedLever={};}
    // Front-end and mission-equipment windows exist before a player/HUD.
    // Their input belongs to the native window stack, including child Back.
    // Copy the immutable posted payload before clearing its occupied slot.
    // Otherwise the producer can publish a new root/tick between Exchange0
    // and this command's ownership check.
    const auto command=InterlockedCompareExchange(&shared->command,0,0);
    const auto tick=InterlockedCompareExchange(&shared->commandTick,0,0);
    const auto commandRoot=static_cast<std::uint32_t>(InterlockedCompareExchange(&shared->commandRoot,0,0));
    if(command&&InterlockedCompareExchange(&shared->command,0,command)==command){
        const auto host=InterlockedCompareExchange(&shared->hostTick,0,0);
        const auto kind=static_cast<NativeUIIPC::Command>(command);
        const auto action=NativeUIIPC::DecideBriefing(kind,frame.gameplay!=0,frame.briefing!=0);
        if(frame.enabled&&!NativeCamera::CinematicActive()&&NativeUIIPC::FreshCommand(static_cast<DWORD>(InterlockedCompareExchange(&shared->hostPid,0,0)),static_cast<DWORD>(host),static_cast<DWORD>(tick),GetTickCount())){
            if(kind==NativeUIIPC::Command::OpticExit){
                if(NativeScope::ExitPanel(commandRoot))++commands;else ++rejected;
            }else if(NativeUIIPC::ActionDirection(kind)){
                if(frame.gameplay&&hud&&NavigateActions(hud,kind)){
                    ++commands;frame.actions={};CaptureActions(hud,frame.actions);
                }else ++rejected;
            }else if(const auto code=NativeUIIPC::MenuNavigationCode(kind)){
                if(NativeMenuNavigation::Navigate(image,code,commandRoot))++commands;else ++rejected;
            }else if(osd&&action!=NativeUIIPC::BriefingAction::Reject){
                if(action==NativeUIIPC::BriefingAction::Toggle){reinterpret_cast<Toggle>(NativeProfile::Address(image,0x111DD0))(reinterpret_cast<void*>(osd));++commands;}
            }else ++rejected;
        }else ++rejected;
        InterlockedIncrement(&shared->commandAck);
    }
    NativeMenuNavigation::Window window{};
    NativeFrontendLayout::FooterFocus footer=NativeFrontendLayout::FooterFocus::None;
    bool scrollMenu=false;
    if(frame.enabled&&!frame.gameplay&&NativeMenuNavigation::Snapshot(image,window)){
        frame.menuRoot=window.root;frame.menuFocus=window.focus;
        const auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
        const auto is=[&](std::uint32_t kind){return NativeMenuNavigation::KindOf(window.root,kind,read);};
        constexpr std::uint32_t Options=0x5E,Controls=0x7B,Graphics=0x9A,Sound=0x9F;
        std::uintptr_t rootName=0;std::array<char,32> rootLabel{};
        const bool named=Read(window.root+4,rootName)&&Read(rootName,rootLabel)&&
                         std::memchr(rootLabel.data(),0,rootLabel.size());
        const bool mainMenu=!missionHud&&named&&
            (!std::strcmp(rootLabel.data(),"MainMenu")||!std::strcmp(rootLabel.data(),"ConfirmationDialog"));
        const bool missionSelector=!missionHud&&named&&!std::strcmp(rootLabel.data(),"MainWindow");
        const bool equipment=!missionHud&&named&&!std::strcmp(rootLabel.data(),"MainWin");
        const bool resized=originalTextEmit&&named&&(missionSelector||NativeFrontendLayout::StandardWindow(rootLabel.data()))&&
            (!missionHud||std::strcmp(rootLabel.data(),"ConfirmationDialog"));
        scrollMenu=resized&&(!std::strcmp(rootLabel.data(),"LoadMenu")||!std::strcmp(rootLabel.data(),"SaveMenu")||
                             !std::strcmp(rootLabel.data(),"CreditsMenu"));
        // The selector draws its own scaled foreground over a full-canvas
        // background. Keep it out of the fixed-pixel compositor crop.
        const bool centred=!missionSelector&&(missionHud||resized||mainMenu||is(Options)||is(Controls)||is(Graphics)||is(Sound));
        frame.enabled|=centred?NativeUIIPC::CentredMenu:NativeUIIPC::FullMenu;
        if(mainMenu)frame.enabled|=NativeUIIPC::MainMenu;
        if(resized)frame.enabled|=NativeUIIPC::ResizedMenu;
        if(equipment){
            frame.enabled|=NativeUIIPC::MissionEquipment;
            std::uintptr_t label=0;
            std::array<char,16> focus{};
            if(Read(window.focus+4,label)&&Read(label,focus)&&std::memchr(focus.data(),0,focus.size())){
                if(!std::strcmp(focus.data(),"Back"))footer=NativeFrontendLayout::FooterFocus::Back;
                if(!std::strcmp(focus.data(),"Accept"))footer=NativeFrontendLayout::FooterFocus::Accept;
            }
        }
    }
    if(window.map){unsigned char flags=0;if(Read(window.map+0x224,flags))frame.enabled|=NativeUIIPC::Map|((flags&3u)<<8);}
    if(frame.enabled&&!frame.menuRoot&&NativeScope::PanelActive()){
        frame.enabled=NativeUIIPC::Enabled|(NativeScope::Active()?NativeUIIPC::Scope:NativeUIIPC::Binocular);
        frame.gameplay=frame.briefing=0;frame.menuFocus=static_cast<std::uint32_t>(NativeScope::PanelEntity());
    }
    if(frame.enabled&&cinematicReady&&
       NativeCinematic::Capture(image,[](std::uintptr_t at,auto& value){return Read(at,value);})!=NativeCinematic::Kind::None){
        frame.enabled=NativeUIIPC::Enabled|NativeUIIPC::Cinematic;frame.gameplay=frame.briefing=0;
        frame.menuRoot=frame.menuFocus=0;frame.actions={};
    }
    if(frame.enabled&&missionHud&&!frame.gameplay&&frame.menuRoot)NativeInteractions::ObserveNativeMenu(player);
    if(originalOptionsDispatch&&frame.menuRoot==window.root&&window.root&&MenuObjectNamed(window.root,"OptionsMenu")){
        if(vrOptions.root!=window.root||vrOptions.manager!=window.manager)
            vrOptions={window.manager,window.root};
    }else vrOptions={};
    if(width&&height){
        frontendLayout.vrSettingsDrawn=false;
        using NativeFrontendLayout::Screen;
        const auto screen=frame.enabled&NativeUIIPC::MissionEquipment?Screen::Equipment:
            frame.enabled&(NativeUIIPC::MainMenu|NativeUIIPC::ResizedMenu)?Screen::Main:Screen::None;
        const float listBottom=frontendLayout.root==frame.menuRoot&&frontendLayout.canvas.width==width&&
            frontendLayout.canvas.height==height?frontendLayout.drawnListBottom:0.f;
        frontendLayout={screen,{width,height,listBottom,footer},screen==Screen::None?0u:frame.menuRoot,0.f,0u,scrollMenu};
    }else if(frame.gameplay||!frame.enabled)frontendLayout={};
    if(!frame.enabled||frame.gameplay)NativeMenuNavigation::ForgetFocus();
    NativeMenuNavigation::UpdateControllerOwnership(image,frame.menuRoot!=0,frame.enabled&&frame.gameplay,
        (frame.enabled&NativeUIIPC::Cinematic)!=0);
    if(!frame.enabled&&forcedCursorGeometry){
        const auto geometry=forcedCursorGeometry;forcedCursorGeometry=0;
        NativeMenuNavigation::RestoreCursorVisibility(image,geometry);
    }
    if(NativeUIWristQueueInstalled&&frame.enabled)frame.enabled|=NativeUIIPC::NativeWrist;
    if(frame.gameplay&&ActionHintsEnabled())frame.enabled|=NativeUIIPC::ActionHints;
    if(frame.gameplay&&NativeCamera::CurrentFrame().firstPersonDialog)frame.enabled|=NativeUIIPC::Dialogue;
    std::uintptr_t inventoryDisplay=0;
    if(frame.gameplay&&NativeInteractions::WheelAvailable()){
        frame.enabled|=NativeUIIPC::RadialInventory;
        frame.wheel=NativeInteractions::WheelView();
        std::uintptr_t display=0;
        NativeActionList::State state{};
        NativeActionList::Entry selected{};
        if(!ActionGesture::Compact(CurrentActionGesture())&&Read(hud+0xCA3,display)&&
           NativeActionExtension::Header(image,display,[](auto at,auto& value){return Read(at,value);},state)&&
           state.open&&!state.hidden&&state.selected<state.count&&
           Read(display+0x70+state.selected*sizeof(selected),selected)&&
           NativeActionExtension::IsChoice(selected,NativeActionExtension::Request::Inventory)){
            frame.enabled|=NativeUIIPC::InventoryFocused;
            inventoryDisplay=display;
        }
    }
    if(inventoryDisplay||inventoryActionOwner)NativeInteractions::SetWheelPreview(inventoryDisplay?player:0);
    inventoryActionOwner=inventoryDisplay;
    const bool actionOpen=frame.gameplay&&frame.actions.open&&!ActionGesture::Compact(CurrentActionGesture());
    NativeInteractions::ObserveActionMenu(actionOpen?player:0);
    actionsValid=NativeUIIPC::ValidActions(frame.actions);actionCount=frame.actions.total;actionSelected=frame.actions.selected;
    vitalsValid=frame.vitalsValid!=0;sampleTick=frame.tick;NativeUIIPC::Publish(shared,frame);
}
Stats Snapshot(){Stats out;out.initialized=initialized;out.installed=installed;out.vitalsValid=vitalsValid;out.health=health;out.alarm=alarm;out.samples=samples;out.hiddenBatches=hiddenBatches;out.commands=commands;out.rejected=rejected;out.hud=currentHud;
    out.actionExtensionsReady=actionExtensionsReady;out.actionExtensions=actionExtensions;out.actionMaps=actionMaps;out.actionBriefings=actionBriefings;out.actionExtensionRejected=actionExtensionRejected;
    out.actionsInstalled=actionsInstalled;out.actionsValid=actionsValid;out.actionCount=actionCount;out.actionSelected=actionSelected;out.actionSamples=actionSamples;out.hiddenActionDraws=hiddenActionDraws;
    out.ammoReady=ammoReady;out.weaponDrawInstalled=weaponDrawInstalled;out.ammoSamples=ammoSamples;out.hiddenWeaponBatches=hiddenWeaponBatches;out.hiddenWeaponDraws=hiddenWeaponDraws;
    out.pickupsPlaced=pickupsPlaced;out.subtitlesPlaced=subtitlesPlaced;out.messagesPlaced=messagesPlaced;
    NativeUIIPC::Frame frame{};if(NativeUIIPC::Read(shared,frame)&&NativeUIIPC::Fresh(frame,GetTickCount()))for(unsigned side=0;side<2;++side){out.ammoValid[side]=NativeUIIPC::ValidAmmo(frame.ammo[side]);out.magazine[side]=frame.ammo[side].magazine;out.reserve[side]=frame.ammo[side].reserve;}
    return out;}
}

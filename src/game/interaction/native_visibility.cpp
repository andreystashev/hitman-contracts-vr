#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_visibility.hpp"
#include "game/core/vr_bridge.hpp"
#include "game/camera/native_camera.hpp"
#include "game/character/native_body.hpp"
#include <atomic>
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts visibility hook requires x86");

namespace {
constexpr std::uintptr_t kWantHideRva=0x123AA0,kMirrorHideRva=0x123AD0;
constexpr std::uintptr_t kPrimitiveCallerRva=0x2BD7C8;
constexpr std::uintptr_t kCachedPrimitiveCallerRva=0x2DEADF;
constexpr std::uintptr_t kGameDataRva=0x393E04,kPlayerVtableRva=0x323D80;
// MSVC promotes the byte flag to a four-byte stack slot; the method RET 4
// consumes that slot. The native call at 0x6BD7C2 passes MOVZX's unsigned byte.
using WantHide=bool(__thiscall*)(void*,std::uint32_t);
WantHide originalWantHide=nullptr;
WantHide originalTieHide=nullptr;
std::uintptr_t image=0;
std::atomic<bool> enabled{false},installed{false},showBody{false};
std::atomic<std::uintptr_t> activePlayer{0},activeGeometry{0},lastCaller{0};
std::atomic<DWORD> activeTick{0},activeThread{0};
std::atomic<std::uint32_t> lastFlags{0};
std::atomic<std::uint64_t> calls{0},hidden{0},passthrough{0},rejected{0},shown{0};
std::atomic<std::uint64_t> tieShown{0};

template<class T> bool Read(std::uintptr_t at,T& value) {
    SIZE_T count=0;
    return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&count)&&count==sizeof(value);
}
bool Matching(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes) { return bytes<=64&&NativeProfile::Match(image,rva,expected,bytes); }
bool FirstPersonSequence() {
    const auto frame=NativeCamera::CurrentFrame();
    return frame.cameraApplied&&(frame.firstPersonDialog||frame.firstPersonAction);
}
bool CurrentPlayer(std::uintptr_t player,bool ownedWorldAction=false) {
    std::uintptr_t data=0,current=0,vtable=0;std::uint32_t mode=0;
    return player&&Read(NativeProfile::Address(image,kGameDataRva),data)&&Read(data+8,current)&&current==player&&
        Read(player,vtable)&&vtable==NativeProfile::Address(image,kPlayerVtableRva)&&Read(player+0x1413,mode)&&
        (mode==1||ownedWorldAction||FirstPersonSequence()||NativeCamera::DisguiseViewActive());
}
bool ActiveForCurrentThread(std::uintptr_t player) {
    const DWORD tick=activeTick.load(std::memory_order_acquire);
    return tick&&GetTickCount()-tick<=250&&activePlayer.load()==player&&
        activeThread.load()==GetCurrentThreadId();
}
bool __fastcall WantTieHideHook(void* object,void*,std::uint32_t flags) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool cached=caller==NativeProfile::Address(image,kCachedPrimitiveCallerRva);
    if(!showBody.load()||(!cached&&caller!=NativeProfile::Address(image,kPrimitiveCallerRva))||
       !VRBridge::Requested()||!VRBridge::Ready()||NativeCamera::MenuActive()||
       NativeCamera::CinematicActive()||NativeCamera::PanelActive()||
       (NativeCamera::ActionViewActive()&&!FirstPersonSequence()))return originalTieHide(object,flags);
    std::uintptr_t data=0,player=0,tie=0;
    if(Read(NativeProfile::Address(image,kGameDataRva),data)&&Read(data+8,player)&&CurrentPlayer(player)&&
       (cached||ActiveForCurrentThread(player))&&Read(player+0x1355,tie)&&tie==reinterpret_cast<std::uintptr_t>(object)&&
       NativeBody::DefaultSuit(player,[](auto at,auto& value){return Read(at,value);})) {
        ++tieShown;
        return false;
    }
    return originalTieHide(object,flags);
}
bool __fastcall WantHideHook(void* object,void*,std::uint32_t flags) {
    ++calls;
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    lastCaller=caller;lastFlags=flags;
    const auto player=reinterpret_cast<std::uintptr_t>(object);
    // This exact caller skips a normal view primitive when AL=true. The
    // separate +0x88 primitive policy (called at 0x6DEDA9) is untouched;
    // other callers of +0x84 retain the original first-person policy. The
    // camera owner must scope SetActive around copies of the actual main view.
    const bool assembly=NativeCamera::AssemblyViewActive();
    const bool cached=caller==NativeProfile::Address(image,kCachedPrimitiveCallerRva);
    // The primitive cache is built before this frame's camera pose. Ask the
    // live action who owns the skeleton at that call site so a pushed FPS
    // action selects the animated body on its first frame.
    const bool worldAction=cached&&NativeCamera::WorldActionOwnsBody(player);
    const bool viewActive=cached?NativeCamera::InputContext()==VRIPC::kInputGame:
        (ActiveForCurrentThread(player)||assembly);
    // Unpacking a sniper is an exact native action but leaves camera mode1.
    // Its side observer needs the world primitive; the generic FPS variant
    // cannot represent that animation. First-person sequences also show this
    // primitive and use the main-eye head filter. Mirrors use native slot+88.
    if(enabled.load()&&!NativeCamera::CinematicActive()&&!NativeCamera::PanelActive()&&
       (!NativeCamera::ActionViewActive()||assembly||worldAction||FirstPersonSequence())&&
       (caller==NativeProfile::Address(image,kPrimitiveCallerRva)||caller==NativeProfile::Address(image,kCachedPrimitiveCallerRva))&&viewActive&&
       VRBridge::Requested()&&VRBridge::Ready()) {
        if(CurrentPlayer(player,worldAction)) {
            if(showBody.load()&&(flags&1u)!=0) {++shown;return false;}
            ++hidden;
            return true; // Suppress the obsolete FPS variant (or legacy hidden-body mode).
        }
        ++rejected;
    }
    ++passthrough;
    return originalWantHide(object,flags);
}
} // namespace

namespace NativeVisibility {
bool Install(Settings settings,Log log) {
    showBody=settings.showPlayerMainView;
    enabled=settings.hidePlayerMainView||settings.showPlayerMainView;
    if(!enabled.load())return true;
    if(installed.load())return true;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char wantSignature[]={
        0x8A,0x81,0x33,0x14,0,0,0x84,0xC0,0x75,0x13,
        0x8A,0x81,0x34,0x14,0,0,0x84,0xC0,0x74,0x09,
        0x8A,0x44,0x24,0x04,0x24,0x01,0xC2,0x04,0,
        0x8A,0x44,0x24,0x04,0xF6,0xD0,0x24,0x01,0xC2,0x04,0};
    const unsigned char mirrorSignature[]={0x8A,0x44,0x24,0x04,0xF6,0xD0,0x24,0x01,0xC2,0x04,0};
    const unsigned char callerSignature[]={0x50,0x8B,0xCD,0xFF,0x92,0x84,0,0,0,0x84,0xC0,0x75,0x47};
    const unsigned char cachedCallerSignature[]={0x50,0x8B,0xCF,0xFF,0x92,0x84,0,0,0,0x84,0xC0,0x75,0x15};
    std::uintptr_t playerWant=0,playerMirror=0;
    if(!Matching(kWantHideRva,wantSignature,sizeof(wantSignature))||
       !Matching(kMirrorHideRva,mirrorSignature,sizeof(mirrorSignature))||
       !Matching(0x2BD7BF,callerSignature,sizeof(callerSignature))||
       !Matching(0x2DEAD6,cachedCallerSignature,sizeof(cachedCallerSignature))||
       !Read(NativeProfile::Address(image,kPlayerVtableRva+0x84),playerWant)||playerWant!=NativeProfile::Address(image,kWantHideRva)||
       !Read(NativeProfile::Address(image,kPlayerVtableRva+0x88),playerMirror)||playerMirror!=NativeProfile::Address(image,kMirrorHideRva)) {
        if(log)log("Player visibility signatures differ; original player visibility retained.");
        return false;
    }
    const auto target=reinterpret_cast<void*>(NativeProfile::Address(image,kWantHideRva));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&WantHideHook),reinterpret_cast<void**>(&originalWantHide))!=MH_OK) {
        if(log)log("Player main-view visibility hook creation failed.");
        return false;
    }
    if(MH_EnableHook(target)!=MH_OK) {
        MH_RemoveHook(target);
        if(log)log("Player main-view visibility hook activation failed.");
        return false;
    }
    installed=true;
    const auto tieTable=NativeProfile::Address(image,0x312938);
    const auto tieQuery=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x3B690:0x3B680);
    constexpr unsigned char tieSignature[]={0x8A,0x81,0xD1,0,0,0,0x84,0xC0,0x0F,0x95,0xC0,0xC2,0x04,0};
    unsigned char tieActual[sizeof(tieSignature)]{};
    std::uintptr_t tieWant=0;
    if(settings.showPlayerMainView&&Read(tieTable+0x84,tieWant)&&tieWant==tieQuery&&
       Read(tieQuery,tieActual)&&!std::memcmp(tieActual,tieSignature,sizeof(tieSignature))&&
       MH_CreateHook(reinterpret_cast<void*>(tieQuery),reinterpret_cast<void*>(&WantTieHideHook),
                     reinterpret_cast<void**>(&originalTieHide))==MH_OK) {
        if(MH_EnableHook(reinterpret_cast<void*>(tieQuery))!=MH_OK)MH_RemoveHook(reinterpret_cast<void*>(tieQuery));
        else if(log)log("Original suit ZTie visibility is enabled for the main VR view.");
    }
    if(log)log(showBody?"Native player world-primitive visibility override installed for the main VR view; obsolete FPS primitive hidden.":
                       "Player mesh hidden only for the verified main VR primitive caller; mirror policy unchanged.");
    return true;
}
void SetActive(std::uintptr_t player,bool active) {
    // Publish the timestamp last, so a render callback cannot accept half of a
    // newly published identity. The camera clears this at every frame boundary.
    activeTick.store(0,std::memory_order_release);
    if(!active||!player||!enabled.load()||!installed.load()) {
        activePlayer=0;activeGeometry=0;activeThread=0;
        return;
    }
    std::uintptr_t geometry=0;
    if(!Read(player+8,geometry))geometry=0;
    activePlayer=player;activeGeometry=geometry;activeThread=GetCurrentThreadId();
    activeTick.store(GetTickCount(),std::memory_order_release);
}
bool ActiveForDraw(std::uintptr_t player) {
    return enabled.load()&&installed.load()&&showBody.load()&&!NativeCamera::CinematicActive()&&
        (!NativeCamera::ActionViewActive()||FirstPersonSequence())&&ActiveForCurrentThread(player)&&
        VRBridge::Requested()&&VRBridge::Ready()&&!NativeCamera::MenuActive()&&CurrentPlayer(player);
}
std::uintptr_t CandidateGeometryForDraw() {
    if(!enabled.load()||!installed.load()||!showBody.load())return 0;
    const auto player=activePlayer.load();
    return player&&ActiveForCurrentThread(player)?activeGeometry.load():0;
}
Stats Snapshot() {
    Stats result;
    result.tieShown=tieShown;
    result.enabled=enabled.load();result.installed=installed.load();
    result.player=activePlayer.load();result.activeTick=activeTick.load();
    result.active=result.enabled&&result.installed&&result.player&&result.activeTick&&GetTickCount()-result.activeTick<=250;
    result.lastCaller=lastCaller.load();result.lastFlags=lastFlags.load();
    result.calls=calls.load();result.hidden=hidden.load();result.passthrough=passthrough.load();result.rejected=rejected.load();result.shown=shown.load();
    return result;
}
} // namespace NativeVisibility

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_aim_ui.hpp"
#include "game/camera/native_camera.hpp"
#include "game/core/vr_bridge.hpp"
#include "game/weapons/native_weapon.hpp"
#include "game/weapons/native_scope.hpp"
#include "native_reticle.hpp"
#include "native_ui.hpp"
#include <array>
#include <atomic>
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts crosshair hooks require x86");
namespace {
// Contracts retail 1.74 SHA256 51a17df3...859f09d, independently reversed.
// ZOnScreenDisplay constructor 587020 sets vtable728AB8. Its field list at
// 76CE00 names textures43/44 Crosshairs_Add/Crosshairs_Alpha. Native per-texture
// batches start at+2B0, stride2C: +A14 and+A40 are their draw-count pointers.
// 58A5D0 changes ONLY these two counts. 58A610 selects their sprite UVs;
// mode0 also sets both counts0. Both __thiscall setters consume one stack slot.
constexpr std::uintptr_t kVisibilityRva=0x18A5D0,kModeRva=0x18A610,kResolveRva=0x299A0;
constexpr std::uintptr_t kRenderRva=0x1890C0,kDrawSpritesRva=0x2E0A70,kDrawBufferVtableRva=0x33E4D0;
using Visibility=void(__thiscall*)(void*,std::uint32_t);
using Mode=void(__thiscall*)(void*,std::int32_t);
using Resolve=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
Visibility originalVisibility=nullptr;
Mode originalMode=nullptr;
using Render=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t);
Render originalRender=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false},enabled{false};
std::atomic<std::uint64_t> visibilityCalls{0},modeCalls{0},hidden{0},passthrough{0},rejected{0};
std::atomic<std::uintptr_t> lastHud{0};
std::atomic<bool> reticlesInstalled{false},crosshairs{false};
std::atomic<float> markerDistance{5.f},markerUnits{100.f};
std::atomic<std::uint64_t> renderCalls{0},nativeSprites{0},renderRejected{0};
std::atomic<std::uint64_t> projectionFromFov{0},skipNoFrame{0},skipNotOwned{0},skipNoAim{0},skipOffscreen{0};
std::atomic<std::uint64_t> originalBatchesCleared{0},skipDuplicate{0},skipWrongSpace{0},aimPairs{0};
std::atomic<unsigned> renderFrameFlags{0};
std::atomic<int> atlasMode{0};
std::atomic<float> projected[2][2]{};
struct Header {std::uint32_t count=0;NativeReticle::Sprite* data=nullptr;};
static_assert(sizeof(Header)==8,"Native sprite header ABI");
struct Slot {Header header[2]{};NativeReticle::Sprite sprites[2][2]{};};
// Native6E0A5A retains the header POINTER in a queued entry. Never enqueue
// stack-local sprites. Sixteen stereo pairs outlive native frame consumption.
thread_local std::array<std::array<Slot,2>,16> slots;
struct PairAim {std::uint64_t id=0;NativeWeapon::AimFrame frame{};bool valid=false;};
thread_local PairAim pairAim;
thread_local std::uint64_t submitted[2]{};
template<class T> bool Read(std::uintptr_t at,T& value) {
    SIZE_T count=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&count)&&count==sizeof(value);
}
bool Matching(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes) { return bytes<=64&&NativeProfile::Match(image,rva,expected,bytes); }
bool Hide(void* object) {
    if(!enabled||!VRBridge::Requested()||!VRBridge::Ready()||NativeScope::PanelActive())return false;
    const auto hud=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t data=0,player=0,vtable=0,engine=0,database=0,locator=0;
    std::uint32_t mode=0,reference=0;
    // player+BE6 is the exact ZOnScreenDisplay reference used by530D70 and
    //530FA0 before these calls. Do not affect another viewport's UI object.
    if(!Read(hud,vtable)||vtable!=NativeProfile::Address(image,0x328AB8)||
       !Read(NativeProfile::Address(image,0x393E04),data)||!Read(data+8,player)||
       !Read(player,vtable)||vtable!=NativeProfile::Address(image,0x323D80)||!Read(player+0x1413,mode)||mode>3||
       !Read(player+0xBE6,reference)||!reference||
       !Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0xA5,database)||!database||
       !Read(database+4,locator)||!locator||
       reinterpret_cast<Resolve>(NativeProfile::Address(image,kResolveRva))(reinterpret_cast<void*>(database),reference)!=hud) {
        ++rejected;return false;
    }
    lastHud=hud;return true;
}
void __fastcall VisibilityHook(void* object,void*,std::uint32_t visible) {
    ++visibilityCalls;
    if(Hide(object)){originalVisibility(object,0);++hidden;}
    else {originalVisibility(object,visible);++passthrough;}
}
void __fastcall ModeHook(void* object,void*,std::int32_t mode) {
    ++modeCalls;
    if(Hide(object)){
        // Native mode0 means its old centre crosshair is hidden while47 is
        // not aiming. Valid per-hand firearm rays still need their last real
        // atlas style; equipment/tracking gates decide whether to draw them.
        if(mode>=1&&mode<=8)atlasMode=mode;
        originalMode(object,0);++hidden;
    }
    else {originalMode(object,mode);++passthrough;}
}
void __fastcall RenderHook(void* object,void*,std::uintptr_t buffer,std::uintptr_t camera,std::uintptr_t matrix,std::uintptr_t position) {
    // Freeze the scene that owns THIS draw-list before the original HUD can
    // prepare any auxiliary camera. Its GPU projection is normally built
    // later, when the queued scene is consumed, so projectionApplied is not
    // an authorization gate for a CPU HUD callback.
    const auto frame=NativeCamera::CurrentFrame();
    const bool mainSpace=NativeCamera::IsMainSpace(camera);
    const bool owned=Hide(object);
    if(owned) {
        // Setters may run before another native HUD update repopulates these
        // persistent batches. Clear immediately before the actual submission
        // too; otherwise the original centre reticle and our hand reticles
        // can enter the same queued draw-list together.
        originalVisibility(object,0);++originalBatchesCleared;
    }
    NativeUI::DrawHud(originalRender,object,buffer,camera,matrix,position,frame,mainSpace);++renderCalls;
    renderFrameFlags=(frame.cameraApplied?1u:0u)|(frame.projectionApplied?2u:0u)|(frame.actionView?4u:0u);
    if(!enabled||!crosshairs)return;
    if(!frame.cameraApplied||frame.actionView||NativeCamera::ActionViewActive()||NativeCamera::CinematicActive()||
       NativeCamera::InputContext()!=VRIPC::kInputGame||frame.eye>1||!frame.pair){++skipNoFrame;return;}
    if(!owned){++skipNotOwned;return;}
    if(!mainSpace){++skipWrongSpace;return;}
    if(submitted[frame.eye]==frame.pair){++skipDuplicate;return;}
    float projection[16];
    if(frame.projectionApplied)std::memcpy(projection,frame.projection,sizeof(projection));
    // Only XY terms enter reticle placement. Those depend exclusively on the
    // exact same per-eye FOV already selected by our native pose hook; the
    // native near/far depth convention does not affect the projected centre.
    else if(NativeCameraMath::ApplyEyeProjection(projection,frame.fov,1.f,2.f,false))++projectionFromFov;
    else {++skipNoFrame;return;}
    std::uintptr_t table=0,draw=0;float pers=0,scaleY=0,depth=0;NativeCameraMath::Basis basis;
    const auto hud=reinterpret_cast<std::uintptr_t>(object);
    if(!Read(buffer,table)||table!=NativeProfile::Address(image,kDrawBufferVtableRva)||!Read(table+0x24,draw)||draw!=NativeProfile::Address(image,kDrawSpritesRva)||
       !Read(camera+0x108,pers)||!Read(camera+0x110,scaleY)||!Read(hud+0xC4C,depth)||
       !Read(hud+0xC28,basis)||!NativeCameraMath::ValidateBasis(basis)) {++renderRejected;return;}
    NativeWeapon::AimFrame liveAim;
    if(!NativeWeapon::SnapshotReticles(liveAim)){++skipNoAim;return;}
    if(pairAim.id!=frame.pair) {
        pairAim.id=frame.pair;pairAim.frame=liveAim;pairAim.valid=true;++aimPairs;
    }
    // Both eyes must aim at the SAME world endpoint, not two controller
    // samples taken on opposite sides of a game update. A replaced/dropped
    // weapon cannot borrow the previous eye's persistent batch.
    if(!pairAim.valid){++skipNoAim;return;}
    NativeWeapon::AimFrame aim=pairAim.frame;
    for(unsigned hand=0;hand<2;++hand)
        if(!liveAim.hand[hand].active||liveAim.hand[hand].weapon!=aim.hand[hand].weapon||
           liveAim.hand[hand].player!=aim.hand[hand].player)aim.hand[hand].active=false;
    auto& slot=slots[frame.pair%slots.size()][frame.eye];
    std::uint32_t textures[2]{};NativeReticle::Sprite source[2]{};
    for(unsigned layer=0;layer<2;++layer) {
        const unsigned index=43+layer;std::uintptr_t nativeHeader=0,data=0;
        if(!Read(hud+0x1C+index*4,textures[layer])||!textures[layer]||
           !Read(hud+0x2B0+index*0x2C,nativeHeader)||!nativeHeader||!Read(nativeHeader+4,data)||!data||
           !Read(data,source[layer])||!NativeReticle::Valid(source[layer])) {++renderRejected;return;}
        slot.header[layer]={0,slot.sprites[layer]};
    }
    for(unsigned hand=0;hand<2;++hand)if(aim.hand[hand].active) {
        NativeReticle::Sprite next[2];NativeCameraMath::Vec3 screen;
        bool okay=true;
        for(unsigned layer=0;layer<2;++layer) {
            const auto& ray=aim.hand[hand];
            const bool placed=ray.surfaceQueried&&ray.surfaceHit?
                NativeReticle::PlaceWorld(ray.surfacePoint,frame.eyePose,projection,markerUnits,depth,pers,scaleY,source[layer],atlasMode,next[layer],&screen):
                NativeReticle::Place(ray.muzzle,ray.direction,frame.eyePose,projection,markerUnits,markerDistance,depth,pers,scaleY,source[layer],atlasMode,next[layer],&screen);
            okay=okay&&placed;
        }
        if(!okay){++skipOffscreen;continue;}
        projected[hand][0]=screen.x;projected[hand][1]=screen.y;
        for(unsigned layer=0;layer<2;++layer)slot.sprites[layer][slot.header[layer].count++]=next[layer];
    }
    using Draw=void*(__thiscall*)(void*,std::uint32_t,Header*,const NativeCameraMath::Basis*,const NativeCameraMath::Vec3*,unsigned);
    const NativeCameraMath::Vec3 origin={0,0,depth};
    for(unsigned layer=0;layer<2;++layer)if(slot.header[layer].count) {
        if(reinterpret_cast<Draw>(draw)(reinterpret_cast<void*>(buffer),textures[layer],&slot.header[layer],&basis,&origin,layer?11u:12u))
            nativeSprites+=slot.header[layer].count;
        else ++renderRejected;
    }
    if(slot.header[0].count||slot.header[1].count)submitted[frame.eye]=frame.pair;
}
} // namespace

namespace NativeAimUI {
bool ShouldSkipNativeReticle(void* hud,unsigned textureIndex) {
    // 5890C0 can run pending HUD layout after RenderHook clears the two
    // crosshair counts. Setters/early clearing therefore cannot authorize
    // the eventual 589278 texture-loop submission. Gate that final stage,
    // where neither a shot nor a pending action/layout can resurrect them.
    return (textureIndex==43||textureIndex==44)&&Hide(hud);
}
bool Install(Settings settings,Log log) {
    enabled=settings.hideNativeCrosshair;
    if(installed)return true;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char visibility[]={0x8A,0x44,0x24,4,0x84,0xC0,0x74,0x1B,0x8B,0x81,0x14,0x0A,0,0,
        0xC7,0,1,0,0,0,0x8B,0x89,0x40,0x0A,0,0,0xC7,1,1,0,0,0,0xC2,4,0};
    const unsigned char mode[]={0x51,0x8B,0x44,0x24,8,0x3B,0x81,0x84,0x0C,0,0,0x0F,0x84,0x1D,1,0,0,
        0x85,0xC0,0x89,0x81,0x84,0x0C,0,0,0x0F,0x84,0xF7,0,0,0};
    const unsigned char hideMode[]={0x8B,0x91,0x14,0x0A,0,0,0xC7,2,0,0,0,0,
        0x8B,0x81,0x40,0x0A,0,0,0xC7,0,0,0,0,0,0x59,0xC2,4,0};
    const unsigned char playerCall[]={0x57,0x8B,0xC8,0xE8,0xCA,0x97,5,0};
    const unsigned char playerVisible[]={0x8B,0x81,0xE6,0x0B,0,0,0x8B,0x0D,0xDC,0x3D,0x79,0};
    const unsigned char resolve[]={0x8B,0x49,4,0xE9,0xC8,0x5B,0,0};
    const unsigned char renderSignature[]={0x83,0xEC,0x30,0x55,0x56,0x8B,0xF1,0x8A,0x86,0x69,0x0C,0,0};
    const unsigned char drawSprites[]={0x8B,0x54,0x24,0x14,0x8B,1,0x6A,1,0x52,0x8B,0x54,0x24,0x18,0x52,
        0x8B,0x54,0x24,0x18,0x52,0x8B,0x54,0x24,0x18,0x52,0x8B,0x54,0x24,0x18,0x52,0xFF,0x50,0x20,0xC2,0x14,0};
    const unsigned char enqueue[]={0x89,0x7E,0x1C,0x5F,0x8B,0xC6,0x5E,0xC2,0x18,0};
    const unsigned char proj3D[]={0xD9,0x81,8,1,0,0,0x8B,0x44,0x24,4,0xD8,0x70,8};
    // Retail D3D8 sprite consumer emits camera-space XYZ; it does NOT accept
    // preprojected NDC. Its later FVF152 draw uses the tracked GPU projection.
    const unsigned char spriteCentre[]={0xD9,2,0xD8,0x4B,0x18,0xD9,0x42,4,0xD8,0x4B,0x0C,0xD9,0x42,8,0xD8,0x0B};
    const unsigned char spriteOrigin[]={0xD9,1,0xD8,2,0xD9,0x41,4,0xD8,0x42,4,0xD9,0x41,8,0xD8,0x42,8};
    const unsigned char spriteFvf[]={0xB9,0x52,1,0,0,0x3B,0xC1};
    void* renderTarget=reinterpret_cast<void*>(NativeProfile::Address(image,kRenderRva));
    if(!Matching(kRenderRva,renderSignature,sizeof(renderSignature)))return false;
    if(!enabled){
        if(MH_CreateHook(renderTarget,reinterpret_cast<void*>(&RenderHook),reinterpret_cast<void**>(&originalRender))!=MH_OK)return false;
        if(MH_EnableHook(renderTarget)!=MH_OK){MH_RemoveHook(renderTarget);return false;}
        installed=true;
        return true;
    }
    if(!Matching(kVisibilityRva,visibility,sizeof(visibility))||!Matching(kModeRva,mode,sizeof(mode))||
       !Matching(0x18A726,hideMode,sizeof(hideMode))||!Matching(0x130E3E,playerCall,sizeof(playerCall))||
       !Matching(0x130FA0,playerVisible,sizeof(playerVisible))||!Matching(kResolveRva,resolve,sizeof(resolve))||
       !Matching(kDrawSpritesRva,drawSprites,sizeof(drawSprites))||
       !Matching(0x2E0A5A,enqueue,sizeof(enqueue))||!Matching(0x223BF0,proj3D,sizeof(proj3D))||
       !Matching(0x1D82DB,spriteCentre,sizeof(spriteCentre))||!Matching(0x1D8337,spriteOrigin,sizeof(spriteOrigin))||
       !Matching(0x1D8417,spriteFvf,sizeof(spriteFvf))) {
        if(log)log("Native crosshair signatures differ; original reticle retained.");return false;
    }
    void* visibilityTarget=reinterpret_cast<void*>(NativeProfile::Address(image,kVisibilityRva));
    void* modeTarget=reinterpret_cast<void*>(NativeProfile::Address(image,kModeRva));
    if(MH_CreateHook(visibilityTarget,reinterpret_cast<void*>(&VisibilityHook),reinterpret_cast<void**>(&originalVisibility))!=MH_OK)return false;
    if(MH_CreateHook(modeTarget,reinterpret_cast<void*>(&ModeHook),reinterpret_cast<void**>(&originalMode))!=MH_OK) {
        MH_RemoveHook(visibilityTarget);return false;
    }
    if(MH_CreateHook(renderTarget,reinterpret_cast<void*>(&RenderHook),reinterpret_cast<void**>(&originalRender))!=MH_OK) {
        MH_RemoveHook(visibilityTarget);MH_RemoveHook(modeTarget);return false;
    }
    if(MH_QueueEnableHook(visibilityTarget)!=MH_OK||MH_QueueEnableHook(modeTarget)!=MH_OK||
       MH_QueueEnableHook(renderTarget)!=MH_OK||MH_ApplyQueued()!=MH_OK) {
        MH_DisableHook(visibilityTarget);MH_DisableHook(modeTarget);
        MH_DisableHook(renderTarget);MH_RemoveHook(renderTarget);MH_RemoveHook(visibilityTarget);MH_RemoveHook(modeTarget);return false;
    }
    installed=true;reticlesInstalled=true;
    if(log)log("Native per-weapon HUD reticles: original Crosshairs_Add/Alpha atlas sprites rendered through verified DrawSprites; private persistent batches, original HUD retained.");
    return true;
}
Stats Snapshot() {
    Stats result;result.installed=installed;result.enabled=enabled;result.visibilityCalls=visibilityCalls;
    result.modeCalls=modeCalls;result.hidden=hidden;result.passthrough=passthrough;result.rejected=rejected;result.hud=lastHud;
    result.reticlesInstalled=reticlesInstalled;result.crosshairs=crosshairs;result.renderCalls=renderCalls;
    result.nativeSprites=nativeSprites;result.renderRejected=renderRejected;result.atlasMode=atlasMode;
    result.projectionFromFov=projectionFromFov;result.skipNoFrame=skipNoFrame;result.skipNotOwned=skipNotOwned;
    result.skipNoAim=skipNoAim;result.skipOffscreen=skipOffscreen;result.renderFrameFlags=renderFrameFlags;
    result.originalBatchesCleared=originalBatchesCleared;result.skipDuplicate=skipDuplicate;
    result.skipWrongSpace=skipWrongSpace;result.aimPairs=aimPairs;
    for(unsigned hand=0;hand<2;++hand)for(unsigned axis=0;axis<2;++axis)result.projected[hand][axis]=projected[hand][axis];
    return result;
}
void SetCrosshairs(bool value,float distance,float units) {
    crosshairs=value;markerDistance=std::isfinite(distance)&&distance>=.25f&&distance<=20.f?distance:5.f;
    markerUnits=std::isfinite(units)&&units>0&&units<=100000?units:100.f;
}
} // namespace NativeAimUI

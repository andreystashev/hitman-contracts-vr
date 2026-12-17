#pragma once
#include <atomic>
#include <cstring>
#include "d3d8_capture.hpp"
#include "native_stereo_npc_cadence.hpp"
#include "native_stereo_npc_pose.hpp"
#include "native_stereo_shadows.hpp"
#include "game/camera/native_camera.hpp"
#include "game/core/native_profile.hpp"
#include "MinHook.h"

namespace NativeD3D8Stereo {
// The native renderer consumes its view after FrameUpdate. Calling it
// again redraws the view without running FrameUpdate again.
inline constexpr std::uintptr_t SystemRva=0x393DDC, RendererTableRva=0x32B110;
using RenderView=void(__thiscall*)(void*);
inline std::uintptr_t image=0,viewReturn=0;
inline RenderView renderView=nullptr;
inline bool requirePresentableNativeWindow=false,keepLeftPresent=false;
inline std::atomic<bool> installed{false};
inline std::atomic<std::uint64_t> attempted{0},completed{0},suppressed{0},dropped{0};

enum class Pass {None,Left,Right};
struct RenderCycle {
    Pass pass=Pass::None;
    IDirect3DDevice8* device=nullptr;
    NativeCamera::RenderPair views{};
    DWORD tick=0;
    unsigned presents=0;
    bool leftGpu=false;
    bool leftCaptured=false,rightCaptured=false,rightPresented=false;
};
inline thread_local RenderCycle cycle;
inline thread_local NativeStereoNpcPose::Pair npcPoses;
using BuildPalette=void(__thiscall*)(void*,NativeStereoNpcPose::Bone*,std::uint32_t,void*);
using PreparePalette=void(__thiscall*)(void*,void*,NativeStereoNpcPose::Bone*,NativeStereoNpcPose::Interpolation*,void*);
inline BuildPalette buildPalette=nullptr;
inline PreparePalette preparePalette=nullptr;
inline std::uintptr_t paletteReturn=0,preparationReturn=0,actorBoneGetter=0;
struct PreparedPose {
    std::uintptr_t modifier=0;
    NativeStereoNpcPose::Preparation input{};
};
inline thread_local PreparedPose lastPreparation;

template<class T> bool Read(std::uintptr_t address,T& value){
    SIZE_T bytes=0;
    return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
}

inline NativeStereoNpcPose::Key NpcKey(std::uintptr_t modifier,std::uint32_t primitive,std::uintptr_t actor){
    std::uintptr_t data=0,player=0,actualModifier=0,geometry=0,owner=0,table=0,getBone=0,engine=0;
    NativeStereoNpcPose::Key key{actor,modifier,primitive};
    std::uint32_t actualPrimitive=0;
    if(!actor||!modifier||!Read(NativeProfile::Address(image,0x393E04),data)||!Read(data+8,player)||!player||actor==player||
       !Read(actor,table)||!Read(table+0x2B0,getBone)||getBone!=actorBoneGetter||
       !Read(actor+0x74,actualModifier)||actualModifier!=modifier||!Read(actor+8,geometry)||
       !Read(geometry+0x54,owner)||owner!=actor||!Read(geometry+0x68,actualPrimitive)||actualPrimitive!=primitive||
       !Read(modifier+0xD,key.bones)||!Read(NativeProfile::Address(image,SystemRva),engine)||!Read(engine+0x38,key.epoch))return {};
    return key;
}

inline void __fastcall PrepareNpcPalette(void* modifier,void*,void* source,NativeStereoNpcPose::Bone* bones,
                                        NativeStereoNpcPose::Interpolation* interpolation,void* descriptors){
    if(cycle.pass==Pass::None||reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=preparationReturn){
        preparePalette(modifier,source,bones,interpolation,descriptors);
        return;
    }
    const auto address=reinterpret_cast<std::uintptr_t>(modifier);
    const NativeStereoNpcPose::Preparation input{reinterpret_cast<std::uintptr_t>(bones),
        reinterpret_cast<std::uintptr_t>(interpolation)};
    if(cycle.pass==Pass::Right){
        const auto left=npcPoses.Prepared(address,input);
        if(left.Valid()&&left.Matches(NpcKey(address,left.primitive,left.actor))){
            // Preparing the same bone twice also updates its previous clip,
            // time and transform. The right draw no longer has the consumed
            // aiming channels and would restart the left's blend next frame.
            alignas(16) std::array<NativeStereoNpcPose::Interpolation,NativeStereoNpcPose::MaxBones> scratch;
            const auto size=left.bones*sizeof(scratch[0]);
            SIZE_T read=0;
            if(ReadProcessMemory(GetCurrentProcess(),interpolation,scratch.data(),size,&read)&&read==size){
                preparePalette(modifier,source,bones,scratch.data(),descriptors);
                return;
            }
        }
    }
    preparePalette(modifier,source,bones,interpolation,descriptors);
    if(cycle.pass==Pass::Left)lastPreparation={address,input};
}

inline void __fastcall BuildNpcPalette(void* modifier,void*,NativeStereoNpcPose::Bone* bones,std::uint32_t primitive,void* actor){
    const auto applyStock=[&]{buildPalette(modifier,bones,primitive,actor);};
    if(cycle.pass==Pass::None||!bones||reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=paletteReturn){
        applyStock();return;
    }
    const auto address=reinterpret_cast<std::uintptr_t>(modifier);
    const auto key=NpcKey(address,primitive,reinterpret_cast<std::uintptr_t>(actor));
    // The native blend builder consumes its pending state. Use the left-eye
    // palette before the stock right-eye world and shadow passes derive theirs.
    constexpr unsigned ShadowDistance=0x267;
    if(cycle.pass==Pass::Right&&npcPoses.Replay(key,[&](const auto* matrices,std::size_t size,float distance){
        SIZE_T written=0;
        if(!WriteProcessMemory(GetCurrentProcess(),bones,matrices,size,&written)||written!=size)return false;
        return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address+ShadowDistance),
            &distance,sizeof(distance),&written)&&written==sizeof(distance);
    }))return;

    applyStock();
    float distance=0.f;
    if(cycle.pass==Pass::Left&&key.Valid()&&Read(address+ShadowDistance,distance)){
        const auto& prepared=lastPreparation;
        const auto input=prepared.modifier==address&&prepared.input.bones==reinterpret_cast<std::uintptr_t>(bones)?
            prepared.input:NativeStereoNpcPose::Preparation{};
        npcPoses.Save(key,distance,[&](auto* matrices,std::size_t size){
            SIZE_T read=0;
            return ReadProcessMemory(GetCurrentProcess(),bones,matrices,size,&read)&&read==size;
        },input);
    }
}

inline void InstallNpcPreparation(bool steam){
    const auto entry=image+(steam?0x2AD8C0:0x2AD590);
    const auto after=image+(steam?0x2AFE70:0x2AFB40);
    constexpr unsigned char prefix[]{0x53,0x56,0x57,0x8b,0xf1,0xe8,0x56,0xce,0xff,0xff,0x84,0xc0,0x74,0x3e};
    constexpr unsigned char caller[]{0x8b,0xcf,0xe8,0x50,0xda,0xff,0xff};
    unsigned char livePrefix[sizeof(prefix)]{},liveCaller[sizeof(caller)]{};
    if(!Read(entry,livePrefix)||std::memcmp(livePrefix,prefix,sizeof(prefix))||
       !Read(after-7,liveCaller)||std::memcmp(liveCaller,caller,sizeof(caller)))return;
    auto* target=reinterpret_cast<void*>(entry);
    preparationReturn=after;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&PrepareNpcPalette),reinterpret_cast<void**>(&preparePalette))!=MH_OK)
        return;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);preparePalette=nullptr;}
}

inline void InstallNpcPose(bool steam){
    const auto entry=image+(steam?0x2ABA50:0x2AB720);
    const auto after=image+(steam?0x2AFE7E:0x2AFB4E);
    constexpr unsigned char steamPrefix[]{0xB8,0xD4,0x12,0,0,0xE8,0x86,0x10,0xF5,0xFF,0x53};
    constexpr unsigned char legacyPrefix[]{0xB8,0xD4,0x12,0,0,0xE8,0xE6,0x10,0xF5,0xFF,0x53};
    constexpr unsigned char caller[]{0xE8,0xD2,0xBB,0xFF,0xFF,0x8B,0x44,0x24,0x14};
    unsigned char livePrefix[sizeof(steamPrefix)]{},liveCaller[sizeof(caller)]{};
    if(!Read(entry,livePrefix)||std::memcmp(livePrefix,steam?steamPrefix:legacyPrefix,sizeof(livePrefix))||
       !Read(after-5,liveCaller)||std::memcmp(liveCaller,caller,sizeof(liveCaller)))return;
    auto* target=reinterpret_cast<void*>(entry);
    paletteReturn=after;
    actorBoneGetter=NativeProfile::Address(image,0x70490);
    if(!actorBoneGetter||MH_CreateHook(target,reinterpret_cast<void*>(&BuildNpcPalette),reinterpret_cast<void**>(&buildPalette))!=MH_OK)return;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);buildPalette=nullptr;return;}
    InstallNpcPreparation(steam);
}

inline D3D8Capture::DesktopPresent PresentNative(IDirect3DDevice8* device,bool hiddenSystemWindow){
    using D3D8Capture::DesktopPresent;
    if(cycle.pass==Pass::None||cycle.device!=device)return DesktopPresent::Native;
    ++cycle.presents;
    if(cycle.pass==Pass::Left&&cycle.presents==1&&NativeCamera::EyePublished(cycle.views,0)){
        cycle.leftCaptured=true;
        if(keepLeftPresent)return DesktopPresent::Native;
        ++suppressed;return DesktopPresent::Suppress;
    }
    if(cycle.pass==Pass::Right&&cycle.presents==2){
        cycle.rightCaptured=NativeCamera::EyePublished(cycle.views,1);
        if(hiddenSystemWindow&&cycle.rightCaptured)return DesktopPresent::CheckDevice;
    }
    return DesktopPresent::Native;
}
inline void PresentResult(IDirect3DDevice8* device,bool ok){
    if(cycle.pass==Pass::Left&&cycle.device==device&&cycle.presents==1&&!ok)cycle.leftCaptured=false;
    if(cycle.pass==Pass::Right&&cycle.device==device&&cycle.presents==2)cycle.rightPresented=ok;
}
inline DWORD CaptureTick(DWORD normal){
    if(cycle.pass==Pass::Left&&!cycle.presents)cycle.tick=normal;
    return cycle.pass==Pass::None||!cycle.tick?normal:cycle.tick;
}
inline int ReadEye(IDirect3DDevice8* device){
    if(cycle.device!=device)return -1;
    if(cycle.pass==Pass::Left&&!cycle.presents)return 0;
    if(cycle.pass==Pass::Right&&cycle.presents==1)return 1;
    return -1;
}
inline bool OwnedRenderer(void* self,IDirect3DDevice8*& device){
    std::uintptr_t system=0,window=0,table=0;
    const auto owner=reinterpret_cast<std::uintptr_t>(self);
    return Read(NativeProfile::Address(image,SystemRva),system)&&system&&Read(system+0x1719,window)&&window==owner&&
        Read(owner,table)&&table==NativeProfile::Address(image,RendererTableRva)&&
        Read(owner+NativeProfile::RendererField(0x1369),device)&&device;
}
inline IDirect3DDevice8* RendererDevice(){
    std::uintptr_t system=0,window=0;
    IDirect3DDevice8* device=nullptr;
    if(installed&&Read(NativeProfile::Address(image,SystemRva),system)&&system&&Read(system+0x1719,window)&&
       OwnedRenderer(reinterpret_cast<void*>(window),device))return device;
    return nullptr;
}
inline void __fastcall RenderHook(void* self,void*){
    if(cycle.pass!=Pass::None||reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=viewReturn){
        renderView(self);return;
    }
    IDirect3DDevice8* device=nullptr;
    NativeCamera::RenderPair views;
    if((requirePresentableNativeWindow&&!D3D8Capture::NativePairReady())||
       !NativeCamera::PrepareRenderPair(views)||!OwnedRenderer(self,device)){
        renderView(self);return;
    }
    cycle={Pass::Left,device,views};++attempted;
    if(buildPalette){npcPoses.Begin();lastPreparation={};}
    renderView(self);
    if(cycle.leftCaptured){
        if(cycle.presents==1){
            const auto replayFrame=NativeStereoNpcCadence::CaptureRenderFrame();
            cycle.pass=Pass::Right;
            NativeCamera::BeginRightEye(views);
            const NativeStereoShadows::RightEye shadows(views);
            renderView(self);
            NativeStereoNpcCadence::ObserveExtraRender(replayFrame);
        }
        if(cycle.rightCaptured&&cycle.rightPresented&&cycle.presents==2)++completed;else ++dropped;
        NativeCamera::EndRenderPair();
    }
    cycle={};
}
inline bool Install(bool requireNativeWindow=false,bool presentLeft=false){
    if(NativeProfile::Selected()==ContractsProfile::Id::Unsupported)return false;
    const bool steam=NativeProfile::Selected()==ContractsProfile::Id::Steam175;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto view=image+(steam?0x2CB060:0x2CAD30);
    viewReturn=image+(steam?0x2982F:0x2981F);
    const unsigned char legacyView[]{0xA1,0xDC,0x3D,0x79,0x00,0x53,0x56,0x8B,0xF1};
    const unsigned char steamView[]{0xA1,0x7C,0x45,0x79,0x00,0x53,0x56,0x8B,0xF1};
    const unsigned char call[]{0x8B,0x16,0x8B,0xCE,0xFF,0x92,0xC8,0x00,0x00,0x00,0x8B,0x76,0x08};
    unsigned char liveView[sizeof(legacyView)]{},liveCall[sizeof(call)]{};
    constexpr auto callerBytes=sizeof(call)-3; // Three bytes following the call verify its continuation.
    if(!Read(view,liveView)||std::memcmp(liveView,steam?steamView:legacyView,sizeof(liveView))||
       !Read(viewReturn-callerBytes,liveCall)||std::memcmp(liveCall,call,sizeof(liveCall)))return false;
    auto* target=reinterpret_cast<void*>(view);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&RenderHook),reinterpret_cast<void**>(&renderView))!=MH_OK)return false;
    requirePresentableNativeWindow=requireNativeWindow;
    keepLeftPresent=presentLeft;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    InstallNpcPose(steam);
    NativeStereoNpcCadence::Install(image,steam);
    NativeStereoShadows::Install(image,steam);
    D3D8Capture::SetPresentPolicy(PresentNative,PresentResult);
    installed=true;return true;
}
}

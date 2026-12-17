#pragma once

#include <cstdint>
#include <cstring>
#include "game/camera/native_camera.hpp"
#include "MinHook.h"

namespace NativeStereoShadows {
using NativeCameraMath::Vec3;
using CameraTransform=void(__thiscall*)(void*,void*,Vec3*);
inline CameraTransform cameraTransform=nullptr;
inline std::uintptr_t textureSpaceReturn=0;

struct RightEye {
    static inline thread_local std::uintptr_t camera=0;
    static inline thread_local Vec3 worldOrigin{};

    explicit RightEye(const NativeCamera::RenderPair& pair){
        camera=pair.camera;
        worldOrigin=NativeCameraMath::Subtract(pair.left.eyePose.position,pair.right.eyePose.position);
    }
    ~RightEye(){camera=0;}
    RightEye(const RightEye&)=delete;
    RightEye& operator=(const RightEye&)=delete;
};

inline void __fastcall Transform(void* camera,void*,void* basis,Vec3* point){
    // The projected shadow textures take camera-space vertex positions. The
    // right-eye world has moved, while the native camera still holds the left
    // eye. Map the world origin through that camera with the opposite offset.
    // Stock code uses the resulting origin to build both texture transforms.
    if(RightEye::camera&&reinterpret_cast<std::uintptr_t>(camera)==RightEye::camera&&
       reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==textureSpaceReturn&&
       point&&point->x==0.f&&point->y==0.f&&point->z==0.f){
        *point=RightEye::worldOrigin;
    }
    cameraTransform(camera,basis,point);
}

inline void Install(std::uintptr_t image,bool steam){
    constexpr unsigned char steamCamera[]{0x8B,0x49,0x08,0xE9,0x58,0x9D,0x1D,0x00};
    constexpr unsigned char legacyCamera[]{0x8B,0x49,0x08,0xE9,0x38,0x9A,0x1D,0x00};
    constexpr unsigned char steamCall[]{0xE8,0x00,0x46,0xE5,0xFF,0x8D,0x4C,0x24,0x60,0x51};
    constexpr unsigned char legacyCall[]{0xE8,0x60,0x45,0xE5,0xFF,0x8D,0x4C,0x24,0x60,0x51};
    auto* entry=reinterpret_cast<void*>(image+(steam?0x3EB50:0x3EB40));
    const auto call=image+(steam?0x1EA54B:0x1EA5DB);
    if(std::memcmp(entry,steam?steamCamera:legacyCamera,sizeof(steamCamera))||
       std::memcmp(reinterpret_cast<const void*>(call),steam?steamCall:legacyCall,sizeof(steamCall)))return;
    textureSpaceReturn=call+5;
    if(MH_CreateHook(entry,reinterpret_cast<void*>(&Transform),reinterpret_cast<void**>(&cameraTransform))!=MH_OK)return;
    if(MH_EnableHook(entry)!=MH_OK){MH_RemoveHook(entry);cameraTransform=nullptr;}
}
}

#pragma once
#include <cstdint>
#include "foreground_depth.hpp"

namespace NativeReload {struct WaltherParts;}
namespace NativeForegroundDepth {
struct Stats {
    bool enabled=false,nativeHook=false,drawHooks=false;
    std::uint64_t bodyDraws=0,itemDraws=0,itemReplayed=0;
    ForegroundDepth::Stats gpu{};
    std::uint64_t protectiveHoodDraws=0;
    std::uint64_t draggedDepthDraws=0,opaqueAmmoDraws=0,preservedCarriedComposites=0;
};
using Log=void(*)(const char*);
struct EquipmentCutout {
    bool (*consume)(std::uintptr_t)=nullptr;
    void (*ready)()=nullptr;
};
using HandleMotion=bool(*)(std::uintptr_t&,float&);
using WaltherMotion=bool(*)(NativeReload::WaltherParts&);
struct CarriedReferences {
    std::array<std::uint32_t,2> ammo{},dragged{};
};
using ReadCarried=void(*)(std::uintptr_t,CarriedReferences&);
bool Install(bool enabled,Log log,EquipmentCutout equipmentCutout={},HandleMotion handleMotion=nullptr,
             WaltherMotion waltherMotion=nullptr,ReadCarried readCarried=nullptr,bool protectiveHood=false);
// Probe device exposes the implementation used by the game's D3D8 renderer.
void AttachDeviceHooks(IDirect3DDevice8* device);
void Reset();
void Boundary();
IDirect3DSurface8* SceneDepth();
Stats Snapshot();
}

#pragma once
#include <cstdint>
namespace NativeCamera {struct Frame;}
namespace NativeUI {
struct Settings {bool enabled=true,wristHUD=true,hideScreenVitals=true,actionsAtHand=true,ammoAtWeapon=true,hideScreenWeapon=true;
    bool nativeHudRender=false;float unitsPerMetre=100.f;};
struct Stats {bool initialized=false,installed=false,vitalsValid=false;int health=0;float alarm=0;std::uint64_t samples=0,hiddenBatches=0,commands=0,rejected=0;std::uintptr_t hud=0;
    bool actionsInstalled=false,actionsValid=false;unsigned actionCount=0,actionSelected=0;std::uint64_t actionSamples=0,hiddenActionDraws=0;
    bool actionExtensionsReady=false;std::uint64_t actionExtensions=0,actionMaps=0,actionBriefings=0,actionExtensionRejected=0;
    bool ammoReady=false,weaponDrawInstalled=false,ammoValid[2]{};int magazine[2]{},reserve[2]{-1,-1};
    std::uint64_t ammoSamples=0,hiddenWeaponBatches=0,hiddenWeaponDraws=0;
    std::uint64_t pickupsPlaced=0,subtitlesPlaced=0,messagesPlaced=0;};
using Log=void(*)(const char*);
using HudDraw=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t);
// Initialize after MinHook. Tick belongs on the native render/game thread.
bool Initialize(Settings settings,Log log);
void EnableEquipmentCutout();
bool ConsumeEquipmentCutout(std::uintptr_t entry);
void DrawHud(HudDraw original,void* object,std::uintptr_t buffer,std::uintptr_t camera,std::uintptr_t matrix,
    std::uintptr_t position,const NativeCamera::Frame& frame,bool mainSpace);
void Tick(unsigned width=0,unsigned height=0);
Stats Snapshot();
}

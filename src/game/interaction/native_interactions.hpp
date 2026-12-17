#pragma once
#include <cstdint>
#include "shared/ipc/hands_ipc.hpp"
#include "game/core/native_perf.hpp"
#include "game/hud/inventory_wheel.hpp"
#include "native_interaction_history.hpp"

namespace NativeHandGeometry {struct AmmoBox;}
namespace NativeCameraMath {struct CameraPose;struct Vec3;}
namespace NativeHandContact {struct Shape;struct Bodies;}
namespace NativeHands {struct VisualTargets;}
namespace NativeInteractions {
struct Settings {
    bool enabled=true;
    bool bodyDragging=true;
    bool handContacts=true;
    bool throws=true;
    bool throwHits=true;
    bool toggleWeaponGrip=false;
    bool history=false;
    float unitsPerMetre=100.f;
    float grabRadiusMetres=.22f;
    float bodyGrabRadiusMetres=.30f;
    float maximumThrowMetresPerSecond=10.f;
    void (*holsterSound)(bool stored,unsigned hand)=nullptr;
    void (*inventorySound)(bool stored,bool firearm,unsigned hand)=nullptr;
};
struct Stats {
    bool enabled=false,installed=false,active=false;
    std::uintptr_t player=0;
    std::uint64_t updates=0,candidateScans=0,candidates=0,pickups[2]{},equips[2]{},drops[2]{},transfers=0;
    std::uint64_t bodyStarts=0,bodyStops=0,throws=0,rejected=0,rollbacks=0;
    std::uint64_t throwBodyHits=0,throwHeadHits=0,impactSounds=0,stockHits=0,fistHits=0;
    std::uint64_t meleeSounds=0,knockouts=0,tossAssistSteps=0;
    std::uint64_t surfaceReleases=0,witnessReports=0;
    std::uint64_t replacedPickupActions=0,swingSweeps=0,weaponSightBlocked=0;
    std::uint32_t held[2]{},heldAmmo[2]{},candidate[2]{},dragged=0,bodyMask=0,lastFailure=0;
    std::uint32_t heldBodies[2]{};
    bool armed[2]{},gripHeld[2]{};
    NativePerf::Sample scanTime{};
};
struct Equipment {
    std::uint32_t reference=0;
    unsigned iconBatch=0;
    int magazine=-1,capacity=0,reserve=-1;
    char caption[64]{};
    bool firearm=false;
};
struct PickupHint {
    std::uintptr_t player=0;
    std::uint32_t tick=0;
    float position[3]{};
    Equipment equipment;
    int hand=-1;
};
using Log=void(*)(const char*);
// Verified retail Contracts only. Does not install a second player-update
// hook. NativeWeapon calls Tick once from the existing game-thread updater.
bool Initialize(Settings settings,Log log);
bool Enabled();
// Controls already carry the host's focus/menu safety filters. Missing samples
// suppress grip edges; an existing native body drag is released cleanly. World
// items are real native inventory members before attaching to the chosen hand.
void Tick(std::uintptr_t player,const Hands::TrackingFrame* controls,bool allowInteraction);
// The physical reload distinguishes an available foregrip from a floor
// candidate, which only takes Grip outside a legitimate spare pocket.
struct GripPriority {unsigned foregrip=0,heldForegrip=0,floor=0;};
GripPriority PickupGripPriority(std::uintptr_t player,const NativeHands::VisualTargets& targets,
                               const Hands::TrackingFrame& controls);
// Rendering continues through menus that suspend the player's native updater.
void ObserveNativeMenu(std::uintptr_t player);
void ObserveScriptedItemAction(std::uintptr_t player);
void ObserveActionMenu(std::uintptr_t player);
enum class ContainerAction {None, UnpackRifle, UnpackShotgun, PackRifle};
ContainerAction AvailableContainerAction(std::uintptr_t player);
void RequestContainerAction(std::uintptr_t player,ContainerAction action);
bool PrepareFinisher(std::uintptr_t player,std::uintptr_t item);
// Game thread only. For a native inventory selection: equip one genuine owned
// independent hand-held item, preserving the other hand.
bool Equip(std::uintptr_t player,std::uint32_t itemReference,int hand);
// Create the native reserve entry only when returning rounds from a loaded firearm.
bool ReturnRoundsToNewReserve(std::uintptr_t player,std::uintptr_t weapon,int rounds);
bool WheelAvailable();
void ObserveSavedInventory();
// Shape of the original ammunition box currently carried by this hand.
bool AmmoGrip(std::uintptr_t player,unsigned hand,NativeHandGeometry::AmmoBox& box);
void FollowAmmoGrip(std::uintptr_t player,unsigned hand,const NativeCameraMath::CameraPose& wrist);
bool ContactAmmoOffsets(std::uintptr_t player,unsigned hand,NativeHandContact::Shape& shape);
void ContactBodies(std::uintptr_t player,NativeCameraMath::Vec3 reachOrigin,NativeHandContact::Bodies& bodies);
std::uint32_t ContactBodyToIgnore(std::uintptr_t player,unsigned side);
bool ContactItemBounds(std::uintptr_t item,NativeCameraMath::Vec3& centre,NativeCameraMath::Vec3& extent);
bool ContactOffsets(std::uintptr_t player,unsigned hand,std::uint32_t reference,NativeHandContact::Shape& shape,
                    const NativeCameraMath::CameraPose& wrist,const NativeCameraMath::CameraPose& head);
// Refresh the held action selection. Zero revokes it before the actor update.
void SetWheelPreview(std::uintptr_t player);
InventoryWheel::View WheelView();
bool ReadPickupHint(PickupHint& hint);
bool ReadEquipment(std::uintptr_t player,int hand,Equipment& equipment);
bool ReadWheelEquipment(std::uintptr_t player,std::uint32_t reference,Equipment& equipment);
bool ReplacesPickup(std::uint32_t command);
Stats Snapshot();
bool PopHistoryEvent(NativeInteractionHistory::Event& event);
std::uint64_t HistoryDropped();
} // namespace NativeInteractions

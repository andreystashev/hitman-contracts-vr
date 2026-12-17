#pragma once
#include "shared/ipc/hands_ipc.hpp"
#include "game/camera/native_camera_math.hpp"
#include "physical_reload.hpp"
#include <array>
#include <cstdint>
namespace NativeReload {
struct Stats {
    bool installed=false,factoryInstalled=false;
    bool physicalEnabled=false;
    std::uint64_t ejected[2]{},seated[2]{},racked[2]{},physicalRejected=0;
    std::uint64_t attempts[2]{},consumed[2]{},automatic[2]{};
    std::uint32_t pendingMask=0;
    std::int32_t magazine[2]{-1,-1},capacity[2]{-1,-1},reserve[2]{-1,-1};
    std::uint32_t state[2]{};
    std::uintptr_t animation[2]{};
    std::uint64_t observedActions[2]{},missingAnimationFrames[2]{};
    std::uint64_t animatedFactory[2]{},factoryRejected=0;
    struct Contacts {
        bool valid=false, coverOpen=false;
        unsigned phase=0;
        NativeCameraMath::Vec3 pocket{},receiver{},action{},palm{},actionForward{};
        NativeCameraMath::CameraPose socket{},spare{},gripMount{};
        NativeCameraMath::Vec3 reachablePalm{};
    } contacts[2]{};
    NativeCameraMath::CameraPose head{},controller[2]{};
};
using Log=void(*)(const char*);
using StopHand=void(*)(std::uintptr_t player,std::uintptr_t weapon,unsigned side);
using RenderedRoot=bool(*)(std::uintptr_t player,std::uintptr_t weapon,int side,NativeCameraMath::CameraPose&);
using PlayCue=void(*)(const PhysicalReload::Profile&,PhysicalReload::Cue,unsigned side);
using ReturnRounds=bool(*)(std::uintptr_t player,std::uintptr_t weapon,int rounds);
struct PhysicalPose {
    NativeCameraMath::CameraPose hand[2]{},head{};
    bool valid[2]{};
    bool suspendGestures=false;
    std::uint32_t reference=0;
    unsigned foregripMask=0,heldForegripMask=0,floorGripMask=0;
    std::uintptr_t scopedWeapon=0;
    NativeCameraMath::CameraPose scopedRoot{};
};
enum class Part { Ammo, Slide, Bolt, Pump, Cylinder, Hinge, Cover, UziMagazine };
enum class CartridgeModel : unsigned { Rifle, Pistol, Magnum, Slug };
struct ModelPart {
    NativeCameraMath::CameraPose pose{};
    Part part=Part::Ammo;
    PhysicalReload::Prop prop=PhysicalReload::Prop::PistolMagazine;
    CartridgeModel cartridge=CartridgeModel::Slug;
    NativeCameraMath::CameraPose wristLocal{};
    int wrist=-1;
};
struct PhysicalVisual {
    ModelPart parts[12]{};
    unsigned count=0;
    std::uintptr_t player=0;
};
bool Initialize(std::uintptr_t image,Log log);
bool ConfigurePhysical(float unitsPerMetre,Log log,PlayCue audio=nullptr,ReturnRounds returnRounds=nullptr);
bool PhysicalEnabled();
bool ButtonOnly();
enum class StockPolicy { Native, ButtonOnly, Inhibited };
using ReloadInhibited=bool(*)(std::uintptr_t player);
void SetStockInhibition(ReloadInhibited inhibited);
// Applies only to reload calls made within the tracked player's native update.
class StockReloadScope {
public:
    StockReloadScope(std::uintptr_t player,StockPolicy policy,ReloadInhibited inhibited=nullptr);
    ~StockReloadScope();
    StockReloadScope(const StockReloadScope&)=delete;
    StockReloadScope& operator=(const StockReloadScope&)=delete;
private:
    std::uintptr_t previousPlayer;
    StockPolicy previousPolicy;
    ReloadInhibited previousInhibited;
};
// Newly issued mission or cheat inventory only. Transfer reserve into the factory-empty weapon.
bool ChamberIssuedWeapon(std::uintptr_t player,std::uintptr_t weapon);
void TickPhysical(std::uintptr_t player,const Hands::TrackingFrame* raw,const PhysicalPose& pose,
                  bool gameplay,bool dragActive,StopHand stop,RenderedRoot root);
bool OwnsGrip(std::uintptr_t player,unsigned side);
bool SparePocketFocus(std::uintptr_t player,unsigned side);
bool PrefersGrip(std::uintptr_t player,std::uintptr_t weapon,unsigned side,
                 const NativeCameraMath::CameraPose& wrist);
struct MagazineHand {
    NativeCameraMath::CameraPose wrist{};
    PhysicalReload::MagazineShape shape{};
    float curl=0.f, units=100.f;
    bool guided=false, pinch=false;
};
MagazineHand SupportGrip(std::uintptr_t player,unsigned side);
bool RequestPhysical(std::uintptr_t player,std::uintptr_t item,bool eject);
void CancelPhysical();
PhysicalVisual PhysicalParts();
bool AugHandleMotion(std::uintptr_t& model,float& travel);
struct WaltherParts {
    std::uintptr_t geometry=0;
    float boltTravel=0.f;
    bool removeMagazine=false,carryMagazine=false;
    NativeCameraMath::CameraPose magazine{};
};
bool WaltherPartMotion(WaltherParts& parts);
std::array<std::uintptr_t,2> HiddenMagazines();
// Game-thread read-only native inventory query for an owned, idle firearm.
// Scope uses this before leaving its optic for the native fallback reload.
bool EmptyWithReserve(std::uintptr_t player,std::uintptr_t weapon);
// Do not detach an item while its native reload/chamber action still owns it.
bool CanChangeHands(std::uintptr_t player,std::uintptr_t weapon);
bool CanChangeUtilityHands(std::uintptr_t player);
// Includes queued/current native hand actions before their F8/F9 flags appear.
bool HandBusy(std::uintptr_t player,std::uintptr_t weapon,unsigned side);
// Native scope exits can request this before their asynchronous13F7 flag
// clears. No keyboard R or slot-bound native bit is left behind by Touch A.
bool RequestManual(std::uintptr_t player,std::uintptr_t weapon);
// Native player-update thread. A and X queue the right and left held items.
// The native fallback can also reload an empty magazine. Pending
// requests follow that item, and native actions run one at a time. Only the
// native manual-intent bit is set. During this dispatch only, the player factory
// uses the native actor's per-hand body animation instead of the FPS instant
// refill branch. Native clips, action updates and ammo transactions stay native.
void Tick(std::uintptr_t player,const Hands::TrackingFrame* raw,bool gameplay,StopHand stop);
Stats Status();
}

// Isolated x86 native adapter fixture. All engine RVAs resolve into an owned
// VirtualAlloc image with ABI-compatible mock leaves. No game is opened.
#include "game/interaction/native_interactions.cpp"
#include <cstdio>
#include <cstdlib>
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_NOT_INITIALIZED;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_INITIALIZED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_INITIALIZED;}
namespace FixtureVisual {NativeHands::VisualTargets targets;bool enabled=false;}
namespace NativeHands {bool GetVisualTargets(VisualTargets& out){if(!FixtureVisual::enabled)return false;out=FixtureVisual::targets;return true;}}
namespace NativeRig {bool VisualSnapshot(VisualFrame&){return false;}}
namespace FixtureContact {
bool hit=false,surface=false,border=false;
std::uint32_t reference=0;
std::uintptr_t draggedCover=0;
float coverHeight=1.e9f;
float muzzleContactZ=-INFINITY;
bool shoulderSight=false;
bool assaultSight=false;
std::array<std::array<bool,3>,2> assaultClear{};
bool observerFacing=true;
Vec3 lastSightFrom{},lastSightTo{};
}
namespace NativeReticleTrace {
bool ClearSight(std::uintptr_t,Vec3 from,Vec3 to){
    if(FixtureContact::assaultSight){
        FixtureContact::lastSightFrom=from;
        FixtureContact::lastSightTo=to;
        const unsigned observer=from.x>=120.f;
        const unsigned target=to.z<235.f?0:to.z<275.f?1:2;
        return FixtureContact::assaultClear[observer][target];
    }
    return FixtureContact::shoulderSight&&to.y>=FixtureContact::coverHeight;
}
SegmentResult TraceSight(std::uintptr_t,Vec3,Vec3 to){
    return to.y<FixtureContact::coverHeight?SegmentResult::Hit:SegmentResult::Clear;
}
SegmentResult TraceItem(std::uintptr_t,std::uintptr_t,Vec3 from,Vec3 to,Contact& result,std::uintptr_t secondExcluded){
    if(FixtureContact::draggedCover&&secondExcluded!=FixtureContact::draggedCover){
        result={Scale(Add(from,to),.5f),0};
        return SegmentResult::Hit;
    }
    if(FixtureContact::surface){
        if(from.y>=100.f&&to.y<=100.f&&from.y>to.y&&std::fabs(from.x-100.f)<50.f){
            result={{from.x,100.f,from.z},0,{0,1,0}};
            return SegmentResult::Hit;
        }
        if(FixtureContact::border&&from.y==to.y&&std::fabs(to.x-from.x)>1.f){
            result={to,0,{1,0,0}};
            return SegmentResult::Hit;
        }
        return SegmentResult::Clear;
    }
    if(to.z<FixtureContact::muzzleContactZ)return SegmentResult::Clear;
    result={to,FixtureContact::reference};
    return FixtureContact::hit?SegmentResult::Hit:SegmentResult::Clear;
}}
namespace FixtureScript {bool active=false;std::uint64_t frames=0;}
namespace NativeCamera {
bool ActionViewActive(){return false;}
bool CinematicActive(){return FixtureScript::active;}
std::uint64_t ScriptedFrames(){return FixtureScript::frames;}
LONG InputContext(){return VRIPC::kInputGame;}
}
namespace FixtureScope {std::uintptr_t weapon=0;}
namespace NativeScope {bool OwnsWeapon(std::uintptr_t,std::uintptr_t weapon){return weapon&&weapon==FixtureScope::weapon;}bool PanelActive(){return false;}}
namespace NativeTwoHand {Stats Snapshot(){return {};}}
namespace NativeMelee {bool AnimationOwnsArms(std::uintptr_t){return false;}}
namespace VRBridge {bool Requested(){return true;}bool Ready(){return true;}}
namespace FixtureTransfer {bool allow=true;unsigned stops=0;}
namespace FixtureReload {std::uintptr_t busyWeapon=0;}
namespace NativeReload {
bool PhysicalEnabled(){return false;}
bool ChamberIssuedWeapon(std::uintptr_t,std::uintptr_t){return false;}
bool CanChangeHands(std::uintptr_t,std::uintptr_t){return FixtureTransfer::allow;}
bool CanChangeUtilityHands(std::uintptr_t){return FixtureTransfer::allow;}
bool OwnsGrip(std::uintptr_t,unsigned){return false;}
bool SparePocketFocus(std::uintptr_t,unsigned){return false;}
bool HandBusy(std::uintptr_t,std::uintptr_t weapon,unsigned){return weapon&&weapon==FixtureReload::busyWeapon;}
}
namespace NativeWeapon {bool BeforeHandChange(std::uintptr_t player,std::uintptr_t item,unsigned hand){
    std::uint32_t ref=0;
    if(hand>1||!Read(player+(hand?0x3AC:0x344)+0x51,ref)||Resolve(ref)!=item)std::abort();
    if(!FixtureTransfer::allow)return false;
    ++FixtureTransfer::stops;return true;
}}
namespace Test {
int checks=0;std::uintptr_t player=0,item[4]{},inventory=0,block=0;std::uint32_t refs[4]={0x1001,0x1002,0x1003,0x1004};
std::uintptr_t ammoBlueprint=0,newAmmoItem=0;
int addCalls=0,attachCalls=0,slipCalls=0,dropCalls=0,stateCalls=0,unpins=0,velocityCalls=0,removeCalls=0;std::uintptr_t addThis=0;std::uint32_t addRef=0;bool merge=false,breakAttach=false,dragActionReady=true;VelocityPayload lastVelocity;
float weaponX=100.f;
unsigned strikesDelivered=0,witnessMessages=0,arbiterTargets=0,arbiterResponses=0,dropCues=0;
unsigned unarmedWitnessMessages=0,unarmedTargetNotices=0,unarmedArbiterTargets=0;
unsigned nativeStunCalls=0,nativeKnockoutActions=0;
unsigned nativeKnockoutStops=0;
unsigned physicsRemoved=0;
unsigned levelPickups=0;
NativeThrownHit::Damage lastStrikeMessage;
void Check(bool okay,const char* label){++checks;if(!okay){std::printf("FAIL %s\n",label);std::exit(1);}}
void __fastcall RemovePhysics(void* object,void*,const char* name){
    Check(!std::strcmp(name,"QRigidBody")&&std::find(std::begin(item),std::end(item),reinterpret_cast<std::uintptr_t>(object))!=std::end(item),"pickup trims only its stock rigid-body component");
    ++physicsRemoved;
}
template<class T>void Write(std::uintptr_t at,T value){std::memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));}
std::uint32_t Ref(std::uintptr_t object){if(object==player)return 0x4001;if(ammoBlueprint&&object==ammoBlueprint)return 0x4004;if(newAmmoItem&&object==newAmmoItem)return 0x4005;if(object==image+0x435000)return 0x5001;if(object==image+0x48E000)return 0x5004;for(int h=0;h<4;++h)if(item[h]==object)return refs[h];return 0;}
std::uintptr_t __fastcall ResolveMock(void*,void*,std::uint32_t ref){if(ref==0x4001)return player;if(ref==0x4004)return ammoBlueprint;if(ref==0x4005)return newAmmoItem;if(ref==0x5001)return image+0x435000;if(ref==0x5002)return image+0x480000;if(ref==0x5003)return image+0x481000;if(ref==0x5004)return image+0x48E000;if(ref==0x40000070u)return image+0x48B000;if(ref==0x6001)return image+0x4F2000;if(ref==0x2003)return image+0x430200;for(int h=0;h<4;++h)if(ref==refs[h])return item[h];for(int h=0;h<2;++h){if(ref==0x2001u+static_cast<unsigned>(h))return image+0x430000+h*0x100;if(ref==0x3001u+static_cast<unsigned>(h))return image+0x432000+h*0x100;}return 0;}
std::uint32_t __fastcall ReferenceMock(void*,void*,void* object){return Ref(reinterpret_cast<std::uintptr_t>(object));}
std::uintptr_t __fastcall AddMock(void* inventoryObject,void*,std::uint32_t ref){
 ++addCalls;addThis=reinterpret_cast<std::uintptr_t>(inventoryObject);addRef=ref;if(merge)return item[1];
 if(ref==0x4004&&ammoBlueprint){
    ref=0x4005;
    Write(newAmmoItem+0x50,std::uint32_t(0x4001));
    Write(newAmmoItem+0x6F,30u); // stock factory's default box size
 }
 const auto object=ResolveMock(nullptr,nullptr,ref);
 std::uint32_t count=0;Read(inventory+0x5C+0x14,count);Write(block+0x10+count*4,ref);Write(inventory+0x5C+0x14,count+1);Write(block+8,count+1);return object;
}
std::uint32_t __fastcall Owner(void*,void*,std::uint32_t,void*,bool);
std::uint32_t AttachSide(std::uintptr_t actor,std::uint32_t ref,int hand){++attachCalls;if(breakAttach)return 0;if(ref)Owner(reinterpret_cast<void*>(ResolveMock(nullptr,nullptr,ref)),nullptr,0x4001,nullptr,true);Write(actor+(hand?0x3AC:0x344)+0x51,ref);Write(actor+(hand?0x3AC:0x344)+0x55,static_cast<unsigned char>(ref?1:0));return 0;}
std::uint32_t __fastcall Left(void* actor,void*,std::uint32_t ref){return AttachSide(reinterpret_cast<std::uintptr_t>(actor),ref,0);}
std::uint32_t __fastcall Right(void* actor,void*,std::uint32_t ref){return AttachSide(reinterpret_cast<std::uintptr_t>(actor),ref,1);}
void SlipSide(std::uintptr_t actor,int hand){++slipCalls;Write(actor+(hand?0x3AC:0x344)+0x51,std::uint32_t(0));Write(actor+(hand?0x3AC:0x344)+0x55,static_cast<unsigned char>(0));}
int carriedAmmo=0;
bool acceptAmmo=true;
int __fastcall GetReserve(void*,void*,void*){return carriedAmmo;}
void __fastcall SetReserve(void*,void*,void*,int rounds){
    if(acceptAmmo)carriedAmmo=rounds;
    if(newAmmoItem&&Contains(player,0x4005))Write(newAmmoItem+0x6F,carriedAmmo);
}
std::uintptr_t __fastcall FindReserveMock(void*,void*,void*){
    return newAmmoItem&&Contains(player,0x4005)?newAmmoItem:0;
}
std::uintptr_t __fastcall BlueprintMock(void*,void*,unsigned){return ammoBlueprint;}
void __fastcall SlipLeft(void* actor,void*){SlipSide(reinterpret_cast<std::uintptr_t>(actor),0);}
void __fastcall SlipRight(void* actor,void*){SlipSide(reinterpret_cast<std::uintptr_t>(actor),1);}
bool __fastcall State(void* object,void*,unsigned state,void*){++stateCalls;Write(reinterpret_cast<std::uintptr_t>(object)+0x48,state);return true;}
void __fastcall ItemBounds(void*,void*,Vec3* center,Vec3* extent,bool){*center={};*extent={4.f,3.f,18.f};}
void __fastcall ResetReleasedBody(void*,void*){}
void __fastcall SetReleasedCenter(void* body,void*,const Vec3* center){
 Write(reinterpret_cast<std::uintptr_t>(body)+0x83,*center);
}
void __fastcall RemoveGoggles(void* actor,void*){
 Write(reinterpret_cast<std::uintptr_t>(actor)+0x1373,std::uint8_t(0));
}
void __fastcall Root(void*,void*,Basis* basis,Vec3* position){*basis={{0,0,1},{0,1,0},{1,0,0}};*position={weaponX,120,300};}
std::uint16_t __fastcall FindDamage(void*,void*,const char*,unsigned){return 17;}
std::uint16_t __fastcall FindWitness(void*,void*,const char* name,unsigned){
 if(!std::strcmp(name,"Msg_ObjectAdd"))return 24;
 if(!std::strcmp(name,"ReportNewTarget"))return 25;
 Check(!std::strcmp(name,"HelpRequest"),"request the original attack help event by name");
 return 23;
}
void __fastcall ObserveTestEye(void*,void*,Vec3* origin,Vec3* forward,void*,const Vec3*,bool){
 *origin={100.f,180.f,0.f};*forward={0.f,0.f,1.f};
}
void __fastcall ObserveAssaultEye(void*,void*,Vec3* origin,Vec3* forward,void* observer,const Vec3*,bool){
 *origin={observer==reinterpret_cast<void*>(image+0x481000)?140.f:100.f,160.f,0.f};
 *forward={0.f,0.f,FixtureContact::observerFacing?1.f:-1.f};
}
void __thiscall DisallowFixtureWeapon(void*,void*){}
void __fastcall BeginPermittedWeapons(void* list,void*,std::uintptr_t* iterator){
    iterator[0]=reinterpret_cast<std::uintptr_t>(list)+4;
}
std::uint32_t __fastcall NextPermittedWeapon(void*,void*,std::uintptr_t* iterator){
    std::uint32_t ref=0;
    Read(iterator[0],ref);
    iterator[0]=ref?iterator[0]+4:0;
    return ref;
}
std::uintptr_t __fastcall FindVision(void*,void*,const char* name,unsigned){
 Check(!std::strcmp(name,"TrackLinkObjects"),"use the active scene's native vision manager");
 return image+0x48A000;
}
void __fastcall ReceiveWitness(void* actor,void*,void* observer,std::uint16_t message,const void* payload){
 if(message==24){
    Check(reinterpret_cast<std::uintptr_t>(actor)==image+0x435000&&
          reinterpret_cast<std::uintptr_t>(observer)==image+0x48A000&&
          reinterpret_cast<std::uintptr_t>(payload)==0x5001,"KO registers a native sight target with the original by-value ZREF");
    Write(image+0x484050,NativeAssaultWitness::ObjectSlot{0x5001,0});
    return;
 }
 if(message==25){
    const auto* data=static_cast<const NativeAssaultWitness::TargetNotice*>(payload);
    if(reinterpret_cast<std::uintptr_t>(observer)==image+0x481000){
        Check(reinterpret_cast<std::uintptr_t>(actor)==image+0x48B000&&data->threat==0x4001&&data->threatSuit,
              "an unarmed eyewitness receives the real attacker identity");
        ++unarmedTargetNotices;
        return;
    }
    Check(reinterpret_cast<std::uintptr_t>(actor)==image+0x48B000&&
          reinterpret_cast<std::uintptr_t>(observer)==image+0x480000&&data->threat==0x4001&&data->threatSuit,
          "the arbiter identifies the actual attacker to the guard who saw the assault");
    ++arbiterResponses;return;
 }
 const auto* data=static_cast<const NativeAssaultWitness::HelpRequest*>(payload);
 if(message==23&&reinterpret_cast<std::uintptr_t>(observer)==image+0x481000){
    Check(reinterpret_cast<std::uintptr_t>(actor)==image+0x48B000&&data->kind==NativeAssaultWitness::HelpRequest::UnderAttack&&
          data->threat==0x4001&&data->threatSuit&&data->reporter==0x5001&&unarmedTargetNotices==unarmedWitnessMessages+1,
          "the unarmed eyewitness receives an attributed native help request after the target notice");
    ++unarmedWitnessMessages;
    return;
 }
 if(message==23&&reinterpret_cast<std::uintptr_t>(actor)==player&&
    reinterpret_cast<std::uintptr_t>(observer)==image+0x435000){
    Check(data->kind==NativeAssaultWitness::HelpRequest::UnderAttack&&data->threat==0x4001&&data->reporter==0x5001,
          "a deliberate bare-hand hit alerts its victim through the native message");
    return;
 }
 CameraPose person;
 const bool rooted=NativeBody::WorldRoot(currentPlayer,[](auto at,auto& value){return Read(at,value);},person);
 const auto expected=rooted?person.position:Vec3{100,130,300};
 Check(reinterpret_cast<std::uintptr_t>(actor)==image+0x435000&&reinterpret_cast<std::uintptr_t>(observer)==image+0x480000&&message==23&&
       data->kind==NativeAssaultWitness::HelpRequest::UnderAttack&&data->threat==0x4001&&data->reporter==0x5001&&
       data->threatSuit!=0&&DistanceSquared(data->position,expected)<.001f&&arbiterResponses==witnessMessages+1,
       "the witness receives the target notice first and the help request points to the attacker");
 ++witnessMessages;
}
void __thiscall ReadStockBody(void*,void* arguments){
 Write(ScriptCell(reinterpret_cast<std::uintptr_t>(arguments),0x10,0),0u);
}
void __fastcall AssignWitnessTarget(void* arbiter,void*,const NativeAssaultWitness::ArbiterTarget* target){
 if(target->witness==0x5003){
    Check(reinterpret_cast<std::uintptr_t>(arbiter)==image+0x48B000&&target->target==0x4001&&target->threatSuit,
          "an unarmed sole eyewitness identifies the attacker from the observed strike");
    ++unarmedArbiterTargets;
    return;
 }
 Check(reinterpret_cast<std::uintptr_t>(arbiter)==image+0x48B000&&target->witness==0x5002&&
       target->target==0x4001&&target->threatSuit!=0,
       "only a confirmed eyewitness registers the current attacker with the native guard arbiter");
 ++arbiterTargets;
}
std::uint32_t __fastcall FindDropCue(void*,void*,const char* name){
    return std::strcmp(name,"Drop_Gun_02")==0?42:0;
}
std::uint32_t __fastcall PlayDropCue(void* object,void*,const Vec3*,const Vec3* point,std::uint32_t sample,unsigned category,unsigned,unsigned){
    std::uint32_t owner=1;
    Check(reinterpret_cast<std::uintptr_t>(object)==item[0]&&Read(item[0]+0x50,owner)&&!owner&&
          sample==42&&category==6&&point->x>0.f,"native impact audio comes from the fallen gun at contact and uses Impact hearing");
    ++dropCues;
    return 1;
}
void __fastcall ReceiveDamage(void* actor,void*,void* victim,std::uint16_t message,const NativeThrownHit::Damage* data){
    Check(reinterpret_cast<std::uintptr_t>(actor)==player&&reinterpret_cast<std::uintptr_t>(victim)==image+0x435000&&message==17,
          "tracked contact sends the native strike message to the actor hit by COLI");
    ++strikesDelivered;lastStrikeMessage=*data;
}
void __fastcall NativeStunMock(void*,const char*){++nativeStunCalls;}
void __thiscall NativeKnockoutActionMock(void*){++nativeKnockoutActions;}
void __thiscall NativeKnockoutLookMock(void* object,std::uint32_t target){
    Write(reinterpret_cast<std::uintptr_t>(object)+0x50F,target);
}
void __thiscall NativeKnockoutFireStopMock(void* object){
    ++nativeKnockoutStops;
    Write(reinterpret_cast<std::uintptr_t>(object)+0x8B,0);
}
std::uintptr_t __thiscall NativeTrackMock(void*,std::uintptr_t,unsigned,unsigned,unsigned,unsigned){return 0x42u;}
void __fastcall SetRoot(void* object,void*,const Basis* basis,const Vec3* position){const auto at=*reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(object)+8);Write(at,*basis);Write(at+36,*position);}
void __fastcall DropMock(void*,void*,void* object,bool){
 ++dropCalls;const auto at=reinterpret_cast<std::uintptr_t>(object);Write(at+0x50,std::uint32_t(0));
 std::uint32_t count=0;Read(inventory+0x5C+0x14,count);
 for(std::uint32_t i=0;i<count;++i){std::uint32_t ref=0;Read(block+0x10+i*4,ref);if(ref==Ref(at)){for(auto j=i;j+1<count;++j){Read(block+0x10+(j+1)*4,ref);Write(block+0x10+j*4,ref);}--count;break;}}
 Write(inventory+0x5C+0x14,count);Write(block+8,count);
}
void __fastcall RemoveMock(void* inventoryObject,void*,std::uint32_t ref,bool remove){++removeCalls;Check(inventoryObject==reinterpret_cast<void*>(inventory)&&remove,"RemoveItem ABI owner/ref/remove-flag");const auto object=ResolveMock(nullptr,nullptr,ref);DropMock(nullptr,nullptr,reinterpret_cast<void*>(object),false);}
std::uint32_t __fastcall Owner(void* object,void*,std::uint32_t owner,void*,bool notify){
 const auto at=reinterpret_cast<std::uintptr_t>(object);std::uint32_t previous=0;Read(at+0x50,previous);
 if(notify&&owner!=previous){
  if(previous==0x4001)RemoveMock(reinterpret_cast<void*>(inventory),nullptr,Ref(at),true);
  if(owner==0x4001)AddMock(reinterpret_cast<void*>(inventory),nullptr,Ref(at));
 }
 Write(at+0x50,owner);return previous;
}
std::uintptr_t __fastcall Parent(void*,void*){return image+0x438000;}

bool __fastcall WakeBody(void*,void*,bool active,bool,bool reserved){
    Check(active&&!reserved,"VR grips wake actors from the per-body ragdoll pool");
    return true;
}
bool __fastcall PointBody(void* modifier,void*,Vec3* point,unsigned limb){
 *point={static_cast<float>(limb*3),100,reinterpret_cast<std::uintptr_t>(modifier)==image+0x48F000?48.f:0.f};return true;
}
bool __fastcall PinBody(void* ragdoll,void*,unsigned limb,const Vec3* point){
 const auto at=reinterpret_cast<std::uintptr_t>(ragdoll);
 Write(at+0x43+4*limb,1u);Write(at+0xC3+sizeof(Vec3)*limb,*point);return true;
}
void __fastcall UnpinBody(void* ragdoll,void*,unsigned limb){
 ++unpins;Write(reinterpret_cast<std::uintptr_t>(ragdoll)+0x43+4*limb,0u);
}
std::uintptr_t __fastcall Find(void* object,void*,const char* name){
 if(reinterpret_cast<std::uintptr_t>(object)==image+0x48A000&&std::strcmp(name,"CheckVisible")==0)return image+0x484000;
 const auto body=image+0x436000;Write(body+4,reinterpret_cast<std::uintptr_t>(object));return body;}
void __fastcall Velocity(void*,void*,const VelocityPayload* data){++velocityCalls;lastVelocity=*data;}
void __thiscall LevelPickup(void* actor,std::uint32_t level,std::uint16_t event,void* object){
 Check(reinterpret_cast<std::uintptr_t>(actor)==player&&level==0x5101&&event==0x42&&
       reinterpret_cast<std::uintptr_t>(object)==item[0],"the level receives the acquired item and native pickup event");
 ++levelPickups;
}

std::uintptr_t __fastcall Action(void*,void*,unsigned code){return code==9&&!dragActionReady?0:image+0x434000;}
void Stub(unsigned rva,const void* function){auto* code=reinterpret_cast<unsigned char*>(image+rva);code[0]=0xE9;const std::int32_t distance=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(function)-(image+rva+5));std::memcpy(code+1,&distance,4);}
const char* __fastcall PickupLocale(void*,void*,const char*,const char* key){
 static const char single[64]="Silverballer",pair[64]="Silverballer Dual";
 if(!std::strcmp(key,"Gun_Hardballer_01"))return single;
 return pair;
}
void __fastcall SelectIcon(void* hud,void*,const void* type){
 const auto address=reinterpret_cast<std::uintptr_t*>(hud);
 const auto first=reinterpret_cast<const void*>(image+0x430000),second=reinterpret_cast<const void*>(image+0x430100);
 const unsigned batch=type==first?13:type==second?20:0;
 if(!batch)return;
 Check(address[0xC98/4]==0,"stock pickup icon starts with a fresh selection");
 *reinterpret_cast<std::uint32_t*>(address[(0x2B0+0x2C*2)/4])=1;
 *reinterpret_cast<std::uint32_t*>(address[(0x2B0+0x2C*batch)/4])=1;
 address[0xC98/4]=batch;
}
void Setup(){
 image=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x500000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));Check(image!=0,"allocate isolated engine image");
 player=image+0x400000;inventory=image+0x410000;block=image+0x412000;item[0]=image+0x420000;item[1]=image+0x421000;
 Write(image+0x393E04,image+0x440000);Write(image+0x440008,player);Write(player,image+0x323D80);
 Write(image+0x393DDC,image+0x441000);Write(image+0x4410A5,image+0x442000);Write(image+0x442004,image+0x443000);
 Write(player+0x44B,inventory);Write(inventory,image+0x31B208);Write(inventory+4,player);
 Write(inventory+0x5C+4,block);Write(inventory+0x5C+8,block);Write(inventory+0x5C+0x10,std::uint32_t(4));Write(inventory+0x5C+0x18,std::uint32_t(1));
 for(int h=0;h<2;++h){
  const auto hand=player+(h?0x3AC:0x344);Write(hand,image+0x319178);Write(hand+0x56,std::uint32_t(h?21:17));
  Write(item[h],image+0x318280);Write(item[h]+12,image+0x433000);Write(item[h]+0x4C,std::uint32_t(0x2001+h));Write(item[h]+0xA0,std::uint32_t(0x3001+h));Write(item[h]+8,image+0x431000+h*0x100);
  const auto type=image+0x430000+h*0x100;
  Write(type,image+0x318800);Write(type+0x49,std::uint32_t(1));Write(type+0x4D,0u);
 }
 Write(image+0x433023,std::uint32_t(0x1007D2));Write(image+0x318280+0x200,image+0x73C20);Write(image+0x318280+0x1E0,image+0x77F80);
 Write(image+0x318800+0x210,image+0x729C0);
 Write(image+0x43404A,static_cast<unsigned char>(0));
 Stub(0x299A0,reinterpret_cast<void*>(&ResolveMock));Stub(0x29980,reinterpret_cast<void*>(&ReferenceMock));Stub(0xA13D0,reinterpret_cast<void*>(&AddMock));Stub(0xA1620,reinterpret_cast<void*>(&RemoveMock));Stub(0x73C20,reinterpret_cast<void*>(&Owner));Stub(0x40760,reinterpret_cast<void*>(&Parent));
 Stub(0x80B00,reinterpret_cast<void*>(&Left));Stub(0x80B20,reinterpret_cast<void*>(&Right));Stub(0x80E10,reinterpret_cast<void*>(&SlipLeft));Stub(0x80DF0,reinterpret_cast<void*>(&SlipRight));
 Stub(0x77F80,reinterpret_cast<void*>(&State));Stub(0x73820,reinterpret_cast<void*>(&Root));Stub(0x3EB90,reinterpret_cast<void*>(&SetRoot));Stub(0x83460,reinterpret_cast<void*>(&DropMock));Stub(0x3F530,reinterpret_cast<void*>(&Find));Stub(0xE64C0,reinterpret_cast<void*>(&Velocity));Stub(0x3EB70,reinterpret_cast<void*>(&Root));Stub(0x73EE0,reinterpret_cast<void*>(&Action));
 Write(image+0x435000+12,image+0x435800);Write(image+0x435823,std::uint32_t(0x2003E9));Write(image+0x435000+0x75D,static_cast<unsigned char>(0x10));Write(image+0x436000,image+0x320368);Write(image+0x436040,image+0x437000);
 bodyPhysics={reinterpret_cast<std::uintptr_t>(&WakeBody),reinterpret_cast<std::uintptr_t>(&PointBody),
              reinterpret_cast<std::uintptr_t>(&PinBody),reinterpret_cast<std::uintptr_t>(&UnpinBody)};
 Write(image+0x435000,image+0x435a00);Write(image+0x435c64,bodyPhysics.wake);
 Write(image+0x435074,image+0x473000);Write(image+0x47328b,image+0x474000);
 Write(image+0x474183,image+0x475000);
 installed=true;enabled=true;currentPlayer=player;
}
struct AssaultSightFixture {
    const std::uintptr_t root=image+0x482000,vision=image+0x484000;
    const std::uintptr_t eye=findWitnessEye;
    std::array<std::uintptr_t,3> savedGeometry{};
    std::uintptr_t savedRender=0;

    AssaultSightFixture(){
        findVisionObject=reinterpret_cast<std::uintptr_t>(&FindVision);
        findWitnessMessage=reinterpret_cast<std::uintptr_t>(&FindWitness);
        sendWitnessMessage=reinterpret_cast<std::uintptr_t>(&ReceiveWitness);
        findWitnessEye=reinterpret_cast<std::uintptr_t>(&ObserveAssaultEye);
        setArbiterTarget=reinterpret_cast<std::uintptr_t>(&AssignWitnessTarget);
        Write(Database()+0xAD8,root);
        sceneRoot=root;assaultArbiter=0;
        Write(root,image+0x483000);
        Write(image+0x483000+0x174,findVisionObject);
        Write(image+0x48A000,image+0x314240);
        Write(vision,image+0x31A6D8);
        static const char disguise[64]="Hitman";
        Write(player+0x58,reinterpret_cast<std::uintptr_t>(disguise));
        Write(vision+0x48,NativeAssaultWitness::ObjectSlot{0x4001,0});
        Write(vision+0x50,NativeAssaultWitness::ObjectSlot{0x5001,0});
        for(unsigned i=0;i<2;++i){
            const auto actor=image+0x480000+i*0x1000;
            const auto guardInfo=image+0x435900;
            Write(guardInfo+0x23,std::uint32_t(0x2007D0));
            Write(guardInfo+0xC,image+0x435800);
            Write(actor+12,i?image+0x435800:guardInfo);
            Write(actor+0x75E,static_cast<unsigned char>(0));
            if(!i)Write(actor+0x711,refs[0]);
            NativeAssaultWitness::Seer seer;
            seer.reference=0x5002+i;
            seer.range=1000.f;
            seer.horizontalCosine=.45f;
            seer.objects[0]=0x0F;
            Write(vision+0x688+i*sizeof(seer),seer);
            SetGeometry(actor,i+1,{100.f+40.f*i,0,0});
        }
        SetGeometry(player,0,{100,0,220});
        const auto render=image+0x4D3000,resources=image+0x4D4000;
        Read(image+0x441000+0x18AE,savedRender);
        Write(image+0x441000+0x18AE,render);
        Write(render+0x20,resources);
        Write(image+0x4D2068,0x100u);
        Write(resources+0x18C,0x200u);
        Write(resources+0x180,0x300u);
        Write(resources+0x217,std::uint8_t{0});
        Write(resources+0x324,Vec3{0,165,0});
        FixtureContact::assaultSight=true;
        FixtureContact::assaultClear={{{{true,true,true}},{{true,true,false}}}};
    }
    void SetGeometry(std::uintptr_t actor,unsigned slot,Vec3 position){
        const auto geometry=image+0x4D2000+slot*0x100;
        Read(actor+8,savedGeometry[slot]);
        Write(actor+8,geometry);
        Write(geometry,CameraPose{{{0,0,1},{0,1,0},{1,0,0}},position});
    }
    void End(){
        Write(player+8,savedGeometry[0]);
        for(unsigned i=0;i<2;++i)Write(image+0x480008+i*0x1000,savedGeometry[i+1]);
        Write(image+0x441000+0x18AE,savedRender);
        findWitnessEye=eye;
        FixtureContact::assaultSight=false;
    }
};
void SetUpAssaultArbiter(){
    const auto collection=image+0x48C000,storage=image+0x48D000,geometry=image+0x48E000;
    Write(Database()+4,collection);Write(collection+0x14,storage);
    Write(storage+4,geometry);Write(storage+0xC,std::uint32_t(0xE0));
    Write(image+0x48B000,image+0x316A40);Write(image+0x48B008,geometry+0x70);
    Write(image+0x48B018,image+0x48B800);
    Write(geometry+0x54,image+0x48B000); // Incorrect owner back-reference.
    Write(geometry+0x70+0x54,image+0x48B000);
}
void AssaultSightChecks(){
    settings.unitsPerMetre=100.f;
    AssaultSightFixture fixture;
    SetUpAssaultArbiter();
    const Vec3 launch{100,130,260},impact{100,130,300};
    const auto victim=Resolve(0x5001);
    const auto witnesses=[&](const NativeAssaultWitness::Seen* release=nullptr){
        return AssaultWitnesses(player,0x4001,0x5001,impact,release);
    };
    const auto only=[](const NativeAssaultWitness::Seen& seen,std::uint32_t observer){
        return seen.count==1&&seen.Has(observer);
    };
    Check(only(witnesses(),0x5002),"only the observer with clear sight of both attacker and strike identifies the attacker");
    const auto released=WitnessesOnRelease(player,launch);
    Check(released.count==2&&released.scene==fixture.root,"a clear sight line to both launcher and release records both observers");
    FixtureContact::assaultClear[0][0]=false;
    Check(witnesses().count==0,"stale positive visibility for the covered attacker cannot identify them");
    Check(only(witnesses(&released),0x5002),"a visible impact remains attributable to the launcher seen by the same observer");
    FixtureContact::assaultClear[0]={true,false,false};
    Check(only(WitnessesOnRelease(player,launch),0x5003),"a visible attacker and stale cache do not reveal a covered release");
    Check(witnesses(&released).count==0,"even a witnessed release requires fresh visibility of the impact");
    const auto unseen=witnesses();
    ReportWitnesses(player,victim,0x4001,0x5001,impact,unseen);
    Check(unseen.count==0&&arbiterTargets==0&&witnessMessages==0&&unarmedWitnessMessages==0,
          "an unseen strike neither dispatches help nor assigns the player to the arbiter");
    FixtureContact::assaultClear[1][2]=true;
    const auto liveWitness=witnesses();
    Check(only(liveWitness,0x5003),"an unobstructed unarmed observer can identify the attacker");
    ReportWitnesses(player,victim,0x4001,0x5001,impact,liveWitness);
    Check(arbiterTargets==0&&unarmedArbiterTargets==1&&unarmedTargetNotices==1&&unarmedWitnessMessages==1,
          "the sole eyewitness attributes the attack through the native arbiter and help request");
    FixtureContact::observerFacing=false;
    Check(witnesses().count==0&&WitnessesOnRelease(player,launch).count==0,"stale visibility cannot reveal a strike or release behind the observer");
    FixtureContact::observerFacing=true;
    VisionFrame vision;
    Check(ReadVision(vision)&&WitnessLooksAt(player,vision,vision.seers[0],Resolve(0x5002),{100,160,4})&&
          FixtureContact::lastSightTo.z>FixtureContact::lastSightFrom.z&&FixtureContact::lastSightTo.z<4.f,
          "a four-centimetre sight ray ends between the observer and target");
    Write(fixture.vision+0x50,NativeAssaultWitness::ObjectSlot{});
    downedTargets[0]={{0x5001,victim},fixture.root};
    originalIsDeadBody=&ReadStockBody;
    Write(victim+0x75E,std::uint8_t{8});
    UpdateDownedTargets(GetTickCount());
    NativeAssaultWitness::ObjectSlot discovered;
    Check(Read(fixture.vision+0x50,discovered)&&discovered.reference==0x5001&&unarmedArbiterTargets==1,
          "the downed actor enters ordinary body discovery without a new attacker assignment");
    fixture.End();
}
struct BladeBloodFixture {
    unsigned queries=0,draws=0,meterCalls=0;
    bool original=false,floor=true,wall=false;
    float meter=10.f;
} bloodFixture;
bool __fastcall TraceBlood(void* world,void*,NativeReticleTraceMath::Collision* ray,int reserved,int mask,int exclude,bool polygons,bool details){
    ++bloodFixture.queries;
    Check(reinterpret_cast<std::uintptr_t>(world)==image+0x4F0000&&reserved==0&&mask==1&&exclude==-1&&polygons&&!details,
          "splatter uses the original geometry-only collision ABI");
    if(ray->delta.y>=0.f){
        Check(ray->delta.x==350.f&&ray->origin.y==110.f,"first splatter test uses the genuine strike point and original stock range");
        return bloodFixture.original;
    }
    if(!bloodFixture.floor)return false;
    ray->fraction=ray->origin.y/-ray->delta.y;
    ray->point=Add(ray->origin,Scale(ray->delta,ray->fraction));
    const float floorTriangle[]{0,0,0,50,0,0,0,0,50};
    const float wallTriangle[]{0,0,0,0,50,0,0,0,50};
    std::memcpy(ray->triangle,bloodFixture.wall?wallTriangle:floorTriangle,sizeof(ray->triangle));
    return true;
}
void __fastcall LookupBlood(void* registry,void*,const char* key,std::uint32_t* result){
    Check(reinterpret_cast<std::uintptr_t>(registry)==Database()+0x2C59&&!std::strcmp(key,"rBloodSplatters"),
          "splatter texture comes from the current scene's stock database");
    *result=0x6001;
}
float __fastcall SpendBlood(void* victim,void*,float amount){
    ++bloodFixture.meterCalls;
    Check(reinterpret_cast<std::uintptr_t>(victim)==image+0x435000&&amount==30.f,"light splatter spends only the contact NPC's blood budget");
    return bloodFixture.meter;
}
void __fastcall DrawBlood(void* effect,void*,const NativeReticleTraceMath::Collision* ray,unsigned variant,float size,bool linger){
    ++bloodFixture.draws;
    std::uint32_t cursor=0;
    Check(reinterpret_cast<std::uintptr_t>(effect)==image+0x4F2000&&Read(image+0x4F2038,cursor)&&
          variant==2&&size==48.f&&!linger&&std::fabs(ray->point.y)<.001f&&ray->point.x>0.f&&ray->point.x<35.f,
          "small blood splatter places an original mesh near the cut with the actual floor geometry");
    Write(image+0x4F2038,cursor+1);
}
unsigned bladePainSounds=0;
std::uint32_t __fastcall BladePainVoice(void* actor,void*,const char* cue){
    Check(reinterpret_cast<std::uintptr_t>(actor)==image+0x435000&&!std::strcmp(cue,"Pain*"),
          "blade pain plays the NPC's verified sound-group slot");
    ++bladePainSounds;
    return 1;
}
void BladeBloodFeedback(){
    const auto world=image+0x4F0000,actor=image+0x435000,registry=Database()+0x2C59;
    const unsigned char setterBytes[]={0x8B,0x54,0x24,4,0x8B,0x81,0x27,5,0,0,0x89,0x91,0x27,5,0,0,0xC2,4,0};
    const auto table=image+0x435A00;
    std::memcpy(reinterpret_cast<void*>(image+0x65E40),setterBytes,sizeof(setterBytes));
    Write(table+0x494,image+0x65E40);
    playNpcImpact=reinterpret_cast<std::uintptr_t>(&BladePainVoice);
    Write(table+0x584,playNpcImpact);
    npcPainName=reinterpret_cast<std::uintptr_t>("Pain*");
    Write(actor+0x75D,static_cast<unsigned char>(0));
    Write(actor+0x527,std::uint32_t{1});
    BladeVictimReaction(actor,0x5001);
    std::uint32_t marker=0;
    Check(bladePainSounds==1&&Read(actor+0x527,marker)&&marker==1,
          "playing NPC pain leaves the native airborne spray enabled");
    Write(actor+0x527,std::uint32_t{2});
    Check(!RepairBladeReactionState(actor)&&Read(actor+0x527,marker)&&marker==2,
          "an unrelated native actor state survives stale blade repair");
    Write(actor+0x527,std::uint32_t(npcPainName));
    knockouts[0].victim={0x5001,actor};
    Check(!RepairBladeReactionState(actor)&&Read(actor+0x527,marker)&&marker==npcPainName,
          "a queued knockout will not have its blood state overwritten");
    knockouts[0]={};
    Check(RepairBladeReactionState(actor)&&Read(actor+0x527,marker)&&marker==1,
          "only the exact old pain resource written into a living NPC's spray state is repaired");
    playNpcImpact=npcPainName=0;
    Write(actor+0x75D,static_cast<unsigned char>(0x10));
    bladeBlood={reinterpret_cast<std::uintptr_t>(&DrawBlood),reinterpret_cast<std::uintptr_t>(&LookupBlood),
                reinterpret_cast<std::uintptr_t>(&SpendBlood)};
    settings.unitsPerMetre=100.f;
    Write(Database()+0xAD8,world);
    Write(world,world+0x1000);
    Write(world+0x11F4,image+0x55940);
    Stub(0x55940,reinterpret_cast<void*>(&TraceBlood));
    Write(registry,world+0x1800);
    Write(world+0x1888,bladeBlood.lookup);
    Write(world+0x200C,world+0x2900);
    Write(world+0x2923,std::uint32_t(0x2000F1));
    Write(world+0x2501,world+0x3000);
    Write(image+0x394C04,bladeBlood.amount);
    Write(image+0x441066,static_cast<unsigned char>(1));
    const auto emit=[&] { return StockBladeBlood(actor,{0,110.f,0},{1,0,0}); };
    Check(emit()&&bloodFixture.draws==1&&bloodFixture.queries==2&&bloodFixture.meterCalls==1,
          "a confirmed edge contact with no stock ray hit adds exactly one stock floor splatter");
    bloodFixture.original=true;
    Check(!emit()&&bloodFixture.queries==3&&bloodFixture.draws==1&&bloodFixture.meterCalls==1,
          "a successful stock ray prevents a second blood effect and charge");
    bloodFixture.original=false;
    bloodFixture.wall=true;
    Check(!emit()&&bloodFixture.draws==1&&bloodFixture.meterCalls==1,"a vertical triangle does not become a fallback floor splatter");
    bloodFixture.wall=false;
    bloodFixture.floor=false;
    Check(!emit()&&bloodFixture.draws==1&&bloodFixture.meterCalls==1,"missing nearby support avoids a floating blood splatter");
    bloodFixture.floor=true;
    bloodFixture.meter=0;
    Check(!emit()&&bloodFixture.draws==1&&bloodFixture.meterCalls==2,"an empty native blood budget yields no decal");
    const auto queries=bloodFixture.queries;
    Check(!StockBladeBlood(world,{0,110.f,0},{1,0,0})&&bloodFixture.queries==queries,"unrelated world geometry cannot emit blade blood");
    Write(image+0x441066,static_cast<unsigned char>(0));
    Check(!emit()&&bloodFixture.queries==queries&&bloodFixture.draws==1,"the native blood option suppresses every fallback effect");
    Write(Database()+0xAD8,std::uintptr_t(0));
    Write(image+0x394C04,std::uintptr_t(0));
    bladeBlood={};
}
void ClassDiscovery(){
    std::array<unsigned char,0x40> weapon{},baseClass{},actor{},foreign{},object1{},object2{};
    const auto at=[](auto& block){return reinterpret_cast<std::uintptr_t>(block.data());};
    Write(at(weapon)+0x23,std::uint32_t(0x999));
    Write(at(weapon)+0xC,at(baseClass));
    Write(at(baseClass)+0x23,std::uint32_t(0x1007D2));
    Write(at(actor)+0x23,std::uint32_t(0x2003E9));
    Write(at(foreign)+0x23,std::uint32_t(0x200002));
    Write(at(object1)+0xC,at(weapon));
    Write(at(object2)+0xC,at(weapon));
    unsigned reads=0;
    const auto read=[&](auto address,auto& target){++reads;return Read(address,target);};
    ScanClasses classes;
    Check(classes.Classify(at(object1),read)==ScanItem,"traversal sees a firearm through its base class");
    const auto seen=reads;
    Check(classes.Classify(at(object2),read)==ScanItem&&reads==seen+1,
          "instances sharing an engine class require one descriptor read per object");
    Write(at(object2)+0xC,at(foreign));
    Check(classes.Classify(at(object2),read)==0,"foreign world geometry is skipped");
    Write(at(object2)+0xC,at(actor));
    Check(classes.Classify(at(object2),read)==ScanActor,"reused entity address resolves its current actor class");
    Write(at(baseClass)+0xC,at(weapon));
    ScanClasses fresh;
    Check((fresh.Classify(at(object1),read)&ScanUnverified)&&Class(at(object1),0x1007D2,read),
          "unverified class tails preserve legacy checks that matched an earlier descriptor");
}
unsigned guardFirearmDrops=0,guardGunFinalizations=0,guardPickupEnables=0;
void __fastcall DropGuardFirearm(void* actor,void*,void* object){
    const auto gun=reinterpret_cast<std::uintptr_t>(object);
    const auto guard=reinterpret_cast<std::uintptr_t>(actor);
    const auto ref=Ref(gun);
    std::uint32_t hands[2]{};
    Check(guard==image+0x435000&&PlayerOwns(guard,ref,gun)&&HandReferences(guard,hands)&&
          hands[0]!=ref&&hands[1]!=ref,"guard drop takes the original gun only after the native hand slots release it");
    Write(gun+0x50,std::uint32_t{0});
    Write(image+0x43404A,static_cast<unsigned char>(1));
    ++guardFirearmDrops;
}
void __fastcall FinishGuardFirearmDrop(void*,void*,void*){++guardGunFinalizations;}
void __fastcall EnableGuardFirearmPickup(void*,void*,bool enable){
    Check(enable,"the dropped guard firearm resumes its original pickup action");
    Write(image+0x43404A,static_cast<unsigned char>(0));
    ++guardPickupEnables;
}
void GuardLoadoutFeedback(){
    const auto actor=image+0x435000,table=image+0x435A00,actorGeometry=image+0x4D0000;
    Write(actor+0x8,actorGeometry);
    Write(actorGeometry,Basis{{0,0,1},{0,1,0},{1,0,0}});
    Write(actorGeometry+0x24,Vec3{5,20,10});
    Write(image+0x435823,std::uint32_t{0x2007D0});
    guardDrop=reinterpret_cast<std::uintptr_t>(&DropGuardFirearm);
    guardFinishGunDrop=reinterpret_cast<std::uintptr_t>(&FinishGuardFirearmDrop);
    enablePickup=reinterpret_cast<std::uintptr_t>(&EnableGuardFirearmPickup);
    Write(table+0x414,guardDrop);
    for(int h=0;h<2;++h){
        const auto slot=actor+(h?0x3AC:0x344);
        Write(slot,image+0x319178);
        Write(slot+0x56,std::uint32_t(h?21:17));
        Write(slot+0x51,refs[0]);
        Write(slot+0x55,static_cast<unsigned char>(1));
    }
    Write(item[0]+0x50,std::uint32_t{0x5001});
    Write(actor+0x711,refs[0]);
    Write(actor+0x75E,static_cast<unsigned char>(0x70));
    ReleaseUnconsciousLoadout(actor);
    Check(!guardFirearmDrops&&!slipCalls,"a still-conscious guard keeps the issued firearm in hand");
    Write(actor+0x75E,static_cast<unsigned char>(0x78));
    ReleaseUnconsciousLoadout(actor);
    std::uint32_t hands[2]{},stored=0;
    Check(guardFirearmDrops==1&&guardGunFinalizations==1&&guardPickupEnables==1&&slipCalls==2&&
          HandReferences(actor,hands)&&!hands[0]&&!hands[1]&&Read(actor+0x711,stored)&&!stored&&WorldItem(item[0],true),
          "one held two-handed firearm detaches both grips and becomes a single pickable world item");
    ReleaseUnconsciousLoadout(actor);
    Check(guardFirearmDrops==1,"repeating the unconscious update cannot duplicate the released firearm");
    Write(item[0]+12,image+0x4D1000);
    Write(image+0x4D1023,std::uint32_t{0x1007D1});
    Write(item[0]+0x50,std::uint32_t{0x5001});
    Write(actor+0x395,refs[0]);
    Write(actor+0x399,static_cast<unsigned char>(1));
    Write(item[1]+0x50,std::uint32_t{0x5001});
    Write(actor+0x711,refs[1]);
    ReleaseUnconsciousLoadout(actor);
    Check(guardFirearmDrops==2&&guardGunFinalizations==1&&guardPickupEnables==2&&slipCalls==2&&
          HandReferences(actor,hands)&&hands[0]==refs[0]&&!hands[1]&&PlayerOwns(actor,refs[0],item[0])&&WorldItem(item[1],true),
          "a concealed firearm drops while an unrelated held item remains attached");
    guardDrop=guardFinishGunDrop=enablePickup=0;
    candidateCount=0;slipCalls=stateCalls=0;
    Write(item[0]+12,image+0x433000);
    Write(item[0]+0x50,std::uint32_t{0});
    Write(actor+0x8,std::uintptr_t{0});
    Write(actor+0x75E,static_cast<unsigned char>(0));
    Write(actor+0x395,std::uint32_t{0});
    Write(actor+0x399,static_cast<unsigned char>(0));
    Write(image+0x435823,std::uint32_t{0x2003E9});
}
void Logic(){
 const float tracking[9]{1,0,0,0,1,0,0,0,1};
 Check(NearFace(tracking,{0,1.7f,0},{.18f,1.66f,-.08f})&&
       !NearFace(tracking,{0,1.7f,0},{.18f,1.66f,.17f})&&
       !NearFace(tracking,{0,1.7f,0},{.18f,1.49f,-.04f}),"remove goggles from the side of the face outside the rear holster and chest");
 GripState state;
 Check(!Step(state,1,true,1,100).pressed,"initial held grip cannot grab");
 Check(!Step(state,1,true,0,110).pressed&&state.armed,"neutral arms");
 Check(Step(state,1,true,.65f,120).pressed,"press once");
 Check(!Step(state,1,true,.9f,130).pressed,"hold never repeats");
 Check(!Step(state,1,true,.4f,140).released,"hysteresis");
 Check(!Step(state,1,true,.25f,150).released&&!Step(state,1,true,1,161).released&&state.held,
       "one low sample cannot release the opposite weapon");
 Check(!Step(state,1,true,.25f,170).released&&!Step(state,1,true,.25f,170).released&&
       Step(state,1,true,.25f,194).released,"release requires distinct samples across the low-grip window");
 Step(state,1,true,.9f,200);
 Check(!Step(state,1,false,.9f,210).released&&state.confirmHeld&&!state.armed,"tracking loss invalidates pending intent");
 Check(!Step(state,1,true,0,220).released&&!state.held,"reacquiring tracking at neutral cannot drop the weapon");
 Step(state,1,true,1,230);Step(state,1,false,1,240);
 Check(!Step(state,1,true,1,250).pressed&&state.held,"reopening the wheel preserves a confirmed grip");
 Check(!Step(state,1,true,0,260).released&&Step(state,1,true,0,269).released,
       "full release commits on the next distinct sample without a fixed delay");
 Check(!Step(state,2,true,.9f,290).pressed,"player swap held blocked");
 Step(state,2,true,0,300);Check(!Step(state,2,true,NAN,310).pressed&&!state.armed,"NaN revokes arming");
 Motion motion;Track(motion,{0,0,0},1000,100);Track(motion,{10,0,0},1020,100);Vec3 velocity;Check(ReleaseVelocity(motion,1020,3,velocity)&&std::fabs(velocity.x-3)<.001f,"throw velocity actual metres clamped");Check(!ReleaseVelocity(motion,1121,3,velocity),"stale motion no impulse");Track(motion,{1000,0,0},1040,100);Check(!motion.valid,"recenter jump rejected");
 Check(Fresh(0x10,0xFFFFFFF0u)&&!Fresh(100,101),"tick wrap and future");
 Motion swing;Track(swing,{0,0,0},2000,100);Track(swing,{8,0,0},2020,100);
 Track(swing,{15,0,0},2040,100);Track(swing,{15,0,0},2060,100);
 Check(ReleaseVelocity(swing,2060,10,velocity)&&velocity.x>2.f,"recent wrist path preserves throw velocity when the last sample slows");
 Motion toss;Track(toss,{0,0,0},2100,1);Track(toss,{0,.08f,0},2120,1);
 Track(toss,{.01f,.14f,0},2140,1);Track(toss,{.01f,.11f,0},2155,1);
 Vec3 tossVelocity;
 Check(ReleaseVelocity(toss,2160,10,tossVelocity)&&tossVelocity.y>3.f&&tossVelocity.y<=5.4f,
       "an upward toss survives slight braking before release");
 Motion down;Track(down,{0,.16f,0},2200,1);Track(down,{0,.08f,0},2220,1);Track(down,{0,0,0},2240,1);
 Check(ReleaseVelocity(down,2240,10,tossVelocity)&&tossVelocity.y>=-.8f,"a downward grip release has a bounded launch speed");
 VelocityPayload spun;
 Check(ThrowPayload(CameraPose{},velocity,100,.018f,spun,{0,8,0})&&ValidateBasis(spun.oldMatrix)&&
      std::fabs(Dot(spun.oldMatrix.forward,spun.matrix.forward))<.999f,"native throw payload includes a valid previous rotation for spin");
 CameraPose reach;reach.basis.right={1,0,0};
 Check(ReachDistanceSquared({25,0,0},reach,16)<ReachDistanceSquared({-25,0,0},reach,16),"pointing hand extends only forward from the palm");
 const CameraPose pointingDown{{{1,0,0},{0,0,-1},{0,-1,0}},{0,130,0}};
 Check(FloorPickupScore({0,1,0},pointingDown,0,100)==129.f,"a standing hand can point directly at a grounded item");
 Check(std::isfinite(FloorPickupScore({26,1,0},pointingDown,0,100))&&
       !std::isfinite(FloorPickupScore({65,1,0},pointingDown,0,100)),"the relaxed hand cone selects a floor area with a bounded edge");
 Check(std::isfinite(FloorPickupScore({65,1,0},pointingDown,0,100,true))&&
       !std::isfinite(FloorPickupScore({90,1,0},pointingDown,0,100,true)),
       "grounded firearms have a wider pointing cone with a bounded edge");
 const CameraPose shelfRifle{{{0,0,1},{0,1,0},{1,0,0}},{5,180,12}};
 const Vec3 sidePalm{34,156,41},farPalm{34,148,41},rifleCentre{2,-1,8},rifleExtent{4,3,25};
 const auto nearSurface=ClosestOnPickupBounds(sidePalm,shelfRifle,rifleCentre,rifleExtent);
 const auto farSurface=ClosestOnPickupBounds(farPalm,shelfRifle,rifleCentre,rifleExtent);
 Check(nearSurface.x==11.f&&nearSurface.y==176.f&&nearSurface.z==41.f&&
       std::isfinite(RaisedFirearmScore(nearSurface,sidePalm,100))&&
       !std::isfinite(RaisedFirearmScore(farSurface,farPalm,100)),
       "raised firearms can be reached from the side or below based on their oriented bounds");
 Check(LimbReach({0,1,0},{0,132,0},{0,-1,0})<900.f&&LimbReach({0,1,0},{0,132,0},{1,0,0})<900.f&&
       LimbReach({65,1,0},{0,132,0},{0,-1,0})>900.f,
       "a grounded limb is reachable through the pointing cone or directly below the hand");
 CameraPose diagonal=pointingDown;diagonal.basis.right={0,-.67f,.742361f};
 Check(std::isfinite(FloorPickupScore({12,1,-12},diagonal,0,100)),
       "lowering the palm beside a grounded gun can select it outside the center of the pointing cone");
 Check(!std::isfinite(FloorPickupScore({0,40,0},pointingDown,0,100)),"items placed above the floor still require close reach");
 Check(!std::isfinite(FloorPickupScore({110,0,0},reach,0,100)),"a horizontal hand cannot select a distant floor item");
 Check(std::isfinite(FloorPickupScore({15,0,0},reach,0,100))&&
       !std::isfinite(FloorPickupScore({15,0,0},reach,0,100,false,true)),
       "direct palm contact still picks up a floor item without reserving Grip away from a pocket");
 auto highPalm=pointingDown;highPalm.position.y=175.f;
 Check(std::isfinite(FloorPickupScore({0,0,0},highPalm,0,100,true,true))&&
       !std::isfinite(FloorPickupScore({0,-1,0},highPalm,0,100,true,true))&&
       std::isfinite(FloorPickupScore({0,28,0},highPalm,0,100,true,true))&&
       !std::isfinite(FloorPickupScore({0,29,0},highPalm,0,100,true,true)),
       "the deliberate floor cone stops at 1.75 metres from the palm and 28 centimetres over the feet");
 Check(FloorPickupScore({0,10,0},pointingDown,0,100,true,true)<
       FloorPickupScore({25,20,0},pointingDown,0,100,true,true),
       "the closest point to the floor aim wins over a nearer lateral item");
 CameraPose standing{{{1,0,0},{0,1,0},{0,0,-1}},{0,118,0}};
 Check(std::isfinite(FloorPickupScore({0,3,-22},standing,0,100))&&
       !std::isfinite(FloorPickupScore({0,3,-70},standing,0,100)),
       "a standing wrist can pick up a nearby floor item under the hand without reaching across the room");
 Check(BodyReachScore({0,5,-27},standing.position,standing.basis.right,100)<900.f&&
       BodyReachScore({0,5,-70},standing.position,standing.basis.right,100)>900.f,
       "standing body grip reaches a nearby limb and still requires proximity to another limb");
 StrikeSample strike{{0,0,0},{0,0,1},{0,0,0},1000,0};
 Vec3 from;
 Check(!StrikeSegment(strike,{{.01f,0,0},{0,0,1},{1,0,0},1004,0},100,from)&&strike.tick==1000,
       "the swing window accumulates motion between high-rate controller samples");
 Check(StrikeSegment(strike,{{.04f,0,0},{0,0,1},{4,0,0},1012,0},100,from)&&from.x==0,
       "fast hand travel produces a swept fist path");
 Check(!StrikeSegment(strike,{{.041f,0,0},{0,0,1},{10,0,0},1032,0},100,from),
       "game-body motion alone does not strike");
 Check(!StrikeSegment(strike,{{.8f,0,0},{0,0,1},{80,0,0},1052,0},100,from),
       "tracking jumps cannot hit an actor");
 const StrikeSample weaponStart{{},{0,0,1},{},2000,1};
 const StrikeSample weaponTurn{{},{.6f,0,.8f},{200,0,0},2040,1};
 const StrikeSample weaponSweep{{.125f,0,0},{0,0,1},{15,0,0},2040,1};
 Check(WeaponSwingSpeed(weaponStart,weaponTurn)>3.f&&
       std::fabs(WeaponSwingSpeed(weaponStart,weaponSweep)-3.125f)<.001f,
       "tracked blade rotation and translation both contribute to the strike speed");
 Check(MeleeSwingStrength(1.4f,false,1.f)==3.f&&MeleeSwingStrength(3.1f,false,1.f)==9.f&&
       MeleeSwingStrength(5.f,false,1.f)==14.f&&MeleeSwingStrength(5.f,true,1.f)==8.f&&
       MeleeSwingStrength(5.f,false,.5f)==7.f,
       "light, glancing and armored contacts use less native slash damage");
 StrikeSample tap{{0,0,0},{0,0,1},{0,0,0},1200,0};
 Check(StrikeSegment(tap,{{.009f,0,0},{0,0,1},{.9f,0,0},1212,0},100,from,false,true)&&
       !FistKnockout(true,.75f,true)&&FistKnockout(true,.85f,true)&&
       !FistKnockout(false,.85f,true)&&FistKnockout(false,1.40f,true)&&
       !DeliberateFistStrike(3.f,false),
       "a light closed fist can knock out on the head, a body punch needs more speed and a palm stays a slap");
 FistStroke stroke{{.035f,0,0},{1,0,0},1500};
 Check(!FistStrokeReady(stroke,{.08f,0,0},1850)&&
       !FistStrokeReady(stroke,{.01f,0,0},1910)&&FistStrokeReady(stroke,{-.020f,0,0},1960),
       "stationary contact and follow-through cannot count twice; a short retraction allows a second try");
 const auto bodyHit=NativeThrownHit::MakeDamage({0,0,1},{10,20,30},0x1234);
 Check(bodyHit.type==2&&bodyHit.strength>0&&bodyHit.attacker==0x1234&&bodyHit.point.x==10&&bodyHit.direction.z==1,
       "thrown object fills the native buttstock-strike message from the first contact and its travel direction");
 unsigned validWindows=0;
 for(unsigned count=1;count<=InventoryWheel::Capacity+24;++count){
    for(unsigned selected=0;selected<count;++selected){
        const auto first=InventoryWheel::WindowFirst(selected,count);
        const auto visible=std::min(count,InventoryWheel::VisibleCapacity);
        const auto slot=(selected+count-first)%count;
        if(first<count&&slot==(count>visible?visible/2:selected))++validWindows;
    }
 }
 constexpr auto maxCatalog=InventoryWheel::Capacity+24;
 Check(validWindows==maxCatalog*(maxCatalog+1)/2&&
       InventoryWheel::Wrap(-1,74)==73&&InventoryWheel::Wrap(74,74)==0,
       "the selected item stays inside a ten-model window even beyond the native selector capacity");
 CameraPose blade{{{0,0,1},{0,1,0},{1,0,0}},{0,0,0}};
 Check(AimThrownBlade(blade,{0,0,1},{-1,0,0})&&blade.basis.forward.x<-.999f&&ValidatePose(blade),
       "a virtual knife starts with its model tip leading the controller release");
 Check(AimThrownBlade(blade,{0,0,1},{1,0,0})&&blade.basis.forward.x>.999f&&ValidatePose(blade),
       "reversed knife orientation remains a valid rigid basis");
 float projection[16]{},fov[]{1,1,1,1};
 const std::array<Vec3,3> identity{{{1,0,0},{0,1,0},{0,0,1}}};
 const Quat viewerTilt{.17364818f,0,0,.98480775f};
 const CameraPose stock{{Rotate(viewerTilt,{0,0,1}),Rotate(viewerTilt,{0,1,0}),{1,0,0}},{0,50,-140}};
 const auto stockPoint=[&](Vec3 p) {
    const auto d=Subtract(p,stock.position);
    return Vec3{Dot(d,stock.basis.right),Dot(d,stock.basis.up),Dot(d,stock.basis.forward)};
 };
 const auto ndc=[&](Vec3 p) {
    const auto q=stockPoint(p);
    const auto component=[&](unsigned i){return q.x*projection[i]+q.y*projection[4+i]+q.z*projection[8+i]+projection[12+i];};
    return Vec3{component(0)/component(3),component(1)/component(3),component(2)/component(3)};
 };
 projection[11]=1;
 Check(NativeInventoryView::Project(projection,fov,{-12,8,60},100,stock,identity),"tilted native camera accepts a physical wrist anchor");
 const auto centre=ndc({});
 Check(std::fabs(centre.x+.2f)<.001f&&std::fabs(centre.y-8.f/60.f)<.001f&&
       ndc({0,0,-20}).z>0.f&&ndc({0,0,-20}).z<ndc({0,0,20}).z&&ndc({0,0,20}).z<.0625f,
       "the actual tilted viewer origin lands on the palm and retains correct model depth");
 const auto first=NativeInventoryView::SlotPosition(0,6),quarter=NativeInventoryView::SlotPosition(1.5707963f,6);
 Check(first.y==0.f&&quarter.y==0.f&&std::fabs(Dot(first,first)-Dot(quarter,quarter))<1.f&&
       std::fabs(Dot(first,quarter))<.001f&&Dot(first,first)<35.f*35.f,"model centres sit in a compact palm-local plane");
 for(unsigned slot=0;slot<10;++slot){
    const auto p=NativeInventoryView::SlotPosition(NativeInventoryView::SlotPhase(slot,3,10),10);
    const auto opposite=NativeInventoryView::SlotPosition(NativeInventoryView::SlotPhase((slot+5)%10,3,10),10);
    Check(Dot(Add(p,opposite),Add(p,opposite))<.0001f,"ten evenly spaced models occupy the entire ring");
 }
 const Quat rotation{.18257418f,.36514836f,-.18257418f,.89442719f};
 const Basis model{Rotate(rotation,{0,0,1}),Rotate(rotation,{0,1,0}),Rotate(rotation,{1,0,0})};
 const Vec3 boundsCentre{2.f,18.f,-12.f};
 const auto modelPosition=NativeInventoryView::CentredModelPosition(quarter,model,boundsCentre);
 const auto centreError=Subtract(Add(modelPosition,NativeWeaponMath::Transform(model,boundsCentre)),quarter);
 Check(Dot(centreError,centreError)<.00001f,"the rotated mesh centre occupies the common plane even if its root is off-centre");
 const CameraPose wrist{{Rotate(rotation,{0,0,1}),Rotate(rotation,{0,1,0}),Rotate(rotation,{1,0,0})},{-15,-8,50}};
 const auto palm=NativeInventoryView::PalmFrame(wrist,100.f);
 const auto palmCentre=Add(wrist.position,Scale(wrist.basis.right,6.5f));
 const auto delta=Subtract(palm.position,palmCentre);
 const auto selectedAt=NativeInventoryView::SlotPosition(NativeInventoryView::SlotPhase(3,3,10),10);
 Check(Dot(palm.basis.forward,wrist.basis.right)<-.999f&&selectedAt.z>0.f,
       "stock lit front rotates toward the wearer without moving the selected ring slot");
 Check(DistanceSquared(delta,Scale(wrist.basis.forward,8.5f))<.00001f&&
       Dot(palm.basis.up,wrist.basis.forward)>.999f,"ring centre floats 8.5cm above the palm in wrist space");
 const CameraPose flipped{{Scale(wrist.basis.forward,-1.f),Scale(wrist.basis.up,-1.f),wrist.basis.right},wrist.position};
 const auto inverted=NativeInventoryView::PalmFrame(flipped,100.f);
 const Basis level{{0,0,1},{0,1,0},{1,0,0}};
 for(const auto& frame:{palm,inverted}) {
    const auto local=NativeInventoryView::KeepLevel(model,frame.basis,level);
    for(const auto& axes:{std::array<Vec3,2>{model.forward,local.forward},{model.up,local.up},{model.right,local.right}})
        Check(DistanceSquared(NativeInventoryView::WheelWorld(frame.basis,axes[1]),axes[0])<.00001f,
              "preview mesh axes stay fixed in world coordinates as the slot tilts with the wrist");
    Check(DistanceSquared(NativeInventoryView::WheelWorld(frame.basis,quarter),NativeInventoryView::WheelWorld(frame.basis,first))>1.f,
          "stable mesh axes retain the independent palm-space catalogue positions");
 }
 Check(DistanceSquared(Subtract(inverted.position,palmCentre),Scale(delta,-1.f))<.00001f&&
       Dot(inverted.basis.up,palm.basis.up)<-.999f,
       "inverting the hand carries the pivot and the plane together around the palm");
 Check(DistanceSquared(inverted.basis.forward,palm.basis.forward)<.00001f&&
       DistanceSquared(inverted.basis.right,Scale(palm.basis.right,-1.f))<.00001f,
       "the complete ring keeps its platter orientation through a wrist flip");
 const std::array<Vec3,3> axes{palm.basis.right,palm.basis.up,palm.basis.forward};
 projection[11]=1;
 Check(NativeInventoryView::Project(projection,fov,palm.position,100,stock,axes),"rotated palm can remap a tilted stock camera");
 for(Vec3 p:{Vec3{},first,quarter}){
    const auto world=Add(palm.position,Scale(Add(Scale(palm.basis.right,p.x),Scale(palm.basis.forward,p.z)),.215f));
    const auto screen=ndc(p);
    Check(std::fabs(screen.x-world.x/world.z)<.001f&&std::fabs(screen.y-world.y/world.z)<.001f,
          "the full wrist rotation acts around the real centre independent of the stock camera's tilt");
 }
}
void Native(){
 struct Cell {std::uint32_t ref,type;};
 Cell slots[]{{0,0},{refs[0],0},{refs[1],0}};
 const Cell* vector=slots;
 struct List {const Cell** vector;std::uint32_t first,count;} list{&vector,1,2};
 struct Args {std::uint32_t reserved[3];const List* list;} args{{},&list};
 const auto script=reinterpret_cast<std::uintptr_t>(&args);
 const auto first=ScriptCell(script,0x0C,0),second=ScriptCell(script,0x0C,1);
 Check(first==reinterpret_cast<std::uintptr_t>(&slots[1])&&second==reinterpret_cast<std::uintptr_t>(&slots[2])&&
       !ScriptCell(script,0x0C,2),"weapon visibility decodes native script argument offsets and refuses out-of-range observers");
 Hands::TrackingFrame face{};
 const float rotation[]{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f};
 std::copy_n(rotation,9,face.head.rotation);
 face.head.position[1]=1.7f;face.hands[0].pose.position[0]=-.18f;face.hands[0].pose.position[1]=1.66f;
 face.hands[0].pose.position[2]=-.10f;
 toggleNightvision=reinterpret_cast<std::uintptr_t>(&RemoveGoggles);
 Write(player+0x1373,std::uint8_t(1));Write(player+0x13F7,std::uint8_t(1));
 Check(!RemoveNightvision(player,0,face),"a grip near the face never toggles goggles through another active optic");
 Write(player+0x13F7,std::uint8_t(0));
 Check(RemoveNightvision(player,0,face)&&!RemoveNightvision(player,0,face),
       "a face grip with an empty hand calls the stock toggle once while goggles are worn");
 toggleNightvision=0;
 releaseBounds=reinterpret_cast<std::uintptr_t>(&ItemBounds);releaseBodyCenter=reinterpret_cast<std::uintptr_t>(&ResetReleasedBody);
 Write(image+0x318280+0x1D0,releaseBounds);
 FixtureContact::surface=true;
 CameraPose placement{{{0,0,1},{0,1,0},{1,0,0}},{100,102,300}};
 Check(SurfaceReleasePose(player,item[0],placement)&&placement.position.y>103.f&&
       placement.position.x==100.f&&placement.position.z==300.f,"release lifts a shallow overlap while keeping the item's horizontal pose above a table");
 placement.position.y=118.f;
 Check(SurfaceReleasePose(player,item[0],placement)&&placement.position.y==118.f,"release above a surface leaves a real fall gap");
 FixtureContact::border=true;
 Check(!SurfaceReleasePose(player,item[0],placement),"a solid border prevents restoring a pose across it");
 FixtureContact::border=false;placement.position.x=160.f;
 Check(!SurfaceReleasePose(player,item[0],placement),"missing support beyond a table edge does not snap the item to the table");
 FixtureContact::surface=false;
 std::array<unsigned char,0x90> bodyStorage{};
 std::array<unsigned char,0x40> systemStorage{};
 std::array<PhysicsParticle,4> savedSamples{};
 const auto bodyFixture=reinterpret_cast<std::uintptr_t>(bodyStorage.data());
 const auto systemFixture=reinterpret_cast<std::uintptr_t>(systemStorage.data());
 const auto particlesFixture=reinterpret_cast<std::uintptr_t>(savedSamples.data());
 const CameraPose swept{{{0,0,1},{0,1,0},{1,0,0}},{100,90,300}};
 const CameraPose released{{{1,0,0},{0,1,0},{0,0,-1}},{125,135,310}};
 std::array<PhysicsParticle,4> originalSamples{};
 for(unsigned i=0;i<originalSamples.size();++i){
    const Vec3 local{float(i),float(i*2),float(i*3)};
    originalSamples[i]={swept.position,Add(swept.position,local),swept.position,{},1.f};
 }
 Write(bodyFixture+0x83,swept.position);Write(systemFixture+0x39,4u);
 Write(systemFixture+0x1F,particlesFixture);Write(particlesFixture,originalSamples);
 releaseBodyCenter=reinterpret_cast<std::uintptr_t>(&SetReleasedCenter);
 releaseBodyOffset=reinterpret_cast<std::uintptr_t>(&ResetReleasedBody);
 Check(RestoreReleaseBody(item[0],bodyFixture,systemFixture,swept,released),
       "the VR pose replaces the native launch sweep after rigid-body creation");
 Vec3 movedCenter;
 CameraPose movedRoot;
 std::uintptr_t releasedGeometry=0;
 Check(Read(bodyFixture+0x83,movedCenter)&&DistanceSquared(movedCenter,released.position)<.001f&&
       Read(item[0]+8,releasedGeometry)&&Read(releasedGeometry,movedRoot)&&
       DistanceSquared(movedRoot.position,released.position)<.001f&&Dot(movedRoot.basis.forward,released.basis.forward)>.999f,
       "the native body pivot and visible item share the restored controller position");
 std::array<PhysicsParticle,4> moved{};
 bool rebased=Read(particlesFixture,moved);
 for(unsigned i=0;i<moved.size();++i){
    const auto local=Subtract(originalSamples[i].current,swept.position);
    const auto point=Add(released.position,NativeWeaponMath::Transform(released.basis,local));
    rebased&=DistanceSquared(moved[i].current,point)<.001f&&DistanceSquared(moved[i].previous,point)<.001f&&
             DistanceSquared(moved[i].collision,point)<.001f;
 }
 Check(rebased,"all current, previous and collision samples rotate together with the thrown item");
 moved.back().mass=.5f;
 Write(particlesFixture,moved);
 Check(!RestoreReleaseBody(item[0],bodyFixture,systemFixture,released,swept)&&Read(particlesFixture,originalSamples)&&
       !std::memcmp(moved.data(),originalSamples.data(),sizeof(originalSamples)),"an unfamiliar body leaves all original physics samples intact");
 releaseBounds=releaseBodyCenter=releaseBodyOffset=0;
 selectPickupIcon=reinterpret_cast<std::uintptr_t>(&SelectIcon);
 Check(PickupIconBatch(image+0x430000)==13&&PickupIconBatch(image+0x430100)==20&&PickupIconBatch(image+0x430200)==0,
       "stock selector resolves this item's type and unsupported types cannot inherit the previous icon");
 selectPickupIcon=0;
 NativeInventoryView::image=image;
 const auto weaponType=image+0x430000,locale=image+0x438100;
 static const char pairKey[64]="Gun_Hardballer_Dual_01";
 Write(weaponType+4,reinterpret_cast<std::uintptr_t>(pairKey));
 Write(Database()+0xAF4,locale);Write(locale,image+0x312318);Write(image+0x312318,image+0x31E90);
 Stub(0x31E90,reinterpret_cast<void*>(&PickupLocale));
 char caption[64]{};
 Check(NativeInventoryView::ItemCaption(Database(),weaponType,caption)&&!std::strcmp(caption,"Silverballer Dual"),
       "inventory retains the native caption for the paired prototype");
 Check(NativeInventoryView::ItemCaption(Database(),weaponType,caption,true)&&!std::strcmp(caption,"Silverballer"),
       "one-handed pickup uses the game's localized single-weapon name");
 NativeInventoryView::image=0;
 Write(image+0x431000+0x3C,std::uint32_t(0x03950080));
 Check(WorldItem(item[0],true),"native EnablePickup clears DISABLED bit: droppedgun remains pickable");
 Write(image+0x43404A,static_cast<unsigned char>(1));
 Check(!WorldItem(item[0],true)&&!EquipImpl(player,refs[0],0,true)&&addCalls==0,"native DisablePickup bit blocks pickup before inventory mutation");
 Write(image+0x43404A,static_cast<unsigned char>(0));
 Write(image+0x431000+0x3C,std::uint32_t(0x04000000));Check(!WorldItem(item[0],true),"native deleted object cannot be picked up");
 Write(image+0x431000+0x3C,std::uint32_t(0x800));Check(!WorldItem(item[0],true),"native hidden object cannot be picked up");
 Write(image+0x431000+0x3C,std::uint32_t(0));
 unsigned beforeStack=0,afterStack=0;__asm__ __volatile__("movl %%esp,%0":"=r"(beforeStack));
 const auto added=reinterpret_cast<AddFn>(image+0xA13D0)(reinterpret_cast<void*>(inventory),refs[0]);
 __asm__ __volatile__("movl %%esp,%0":"=r"(afterStack));
 std::uint32_t intermediateOwner=1;Read(item[0]+0x50,intermediateOwner);
 Check(beforeStack==afterStack&&addThis==inventory&&addRef==refs[0]&&added==item[0],"native AddItem exact this/ref/RET4 stack ABI");
 Check(Contains(player,refs[0])&&!intermediateOwner,"ordinary native AddItem registers membership before hand assigns owner");
 Write(inventory+0x5C+0x14,std::uint32_t(0));Write(block+8,std::uint32_t(0));addCalls=0;
 Check(Player(player),"real current-player guard fixture");Check(Inventory(player)==inventory,"inventory owner+vtable");Check(OneHandItem(item[0]),"onehand firearm with real template/projectile");
 const auto ammunition=item[0]+0x83;Write(ammunition,std::uint32_t(7));
 removeRigidBody=reinterpret_cast<std::uintptr_t>(&RemovePhysics);
 Check(EquipImpl(player,refs[0],0,true),"world pickup -> native Add -> left Attach");Check(addCalls==1&&attachCalls==1&&stateCalls==2,"SetOwner notification -> AddItem ONCE -> Attach exact lifecycle");
 Check(physicsRemoved==1,"pickup retires the previous flight after native ownership is confirmed");
 std::uint32_t registeredCount=0;Read(inventory+0x5C+0x14,registeredCount);Check(registeredCount==1,"pickup notification never duplicates native inventory reference");Check(Contains(player,refs[0])&&Owned(player,refs[0],item[0]),"native membership/owner confirmed");
 std::uint32_t ammo=0;Read(ammunition,ammo);Check(ammo==7,"pickup leaves own magazine intact");
 const auto attachBefore=attachCalls,slipBefore=slipCalls;
 FixtureTransfer::allow=false;
 Check(!EquipImpl(player,refs[0],1,false)&&attachCalls==attachBefore&&slipCalls==slipBefore,
       "running native hand action prevents transfer before any Slip/Attach mutation");
 FixtureTransfer::allow=true;
 Check(EquipImpl(player,refs[0],1,false)&&FixtureTransfer::stops==1,"native transfer stops original-hand burst before Slip/Attach");std::uint32_t held[2]{};HandReferences(player,held);Check(!held[0]&&held[1]==refs[0]&&slipCalls==1,"transfer no duplicate native reference");
 Write(item[1]+0x83,std::uint32_t(11));
 FixtureTransfer::allow=false;const auto beforePickupAdd=addCalls;
 Check(!EquipImpl(player,refs[1],0,true)&&addCalls==beforePickupAdd,
       "pending native hand action also blocks world pickup before ownership/inventory mutation");
 FixtureTransfer::allow=true;
 Check(EquipImpl(player,refs[1],0,true),"second distinct gun pickup preserves first right gun");
 HandReferences(player,held);Check(held[0]==refs[1]&&held[1]==refs[0]&&Contains(player,refs[0])&&Contains(player,refs[1]),"two DIFFERENT native refs/owners/inventory members coexist");
 const DWORD sample=GetTickCount();
 Track(motion[1],{0,0,0},sample-20,100);Track(motion[1],{10,0,0},sample,100);
 FixtureTransfer::allow=false;const auto beforeBusyDrop=slipCalls;
 Check(!Drop(player,1)&&slipCalls==beforeBusyDrop&&receipt[1].reference==refs[0]&&Owned(player,refs[0],item[0]),
       "pending native reload prevents drop and retains receipt without slipping its future item");
 FixtureTransfer::allow=true;
 ReleaseImpulse impulse;impulse.thrown=ReleaseVelocity(motion[1],GetTickCount(),settings.maximumThrowMetresPerSecond,impulse.velocity);
 Check(Drop(player,1,impulse),"native release -> inventory removal/world ownership");Check(dropCalls==1&&!Contains(player,refs[0])&&!receipt[1].reference,"drop ack real state");
 HandReferences(player,held);Check(held[0]==refs[1]&&!held[1]&&Owned(player,refs[1],item[1]),"drop one gun preserves other real gun");
 Write(image+0x44102C,.008f);
 ThrowUpdates(player,true);Check(velocityCalls==1&&stats.throws==1,"throw invokes real guarded QRigidBody ABI once");
 Check(std::fabs(lastVelocity.position.x-lastVelocity.oldPosition.x-impulse.velocity.x*settings.unitsPerMetre*.008f)<.01f,
       "throw previous particle position uses the live simulation step");
 ThrowUpdates(player,true);Check(velocityCalls==1,"throw impulse never repeats");
 Read(item[1]+0x83,ammo);Check(ammo==11,"other different gun keeps its own magazine");
 static const char sawedOff[48]="Gun_SawnOffShutgun_01";
 Write(image+0x430104,reinterpret_cast<std::uintptr_t>(sawedOff));Write(image+0x430149,2u);
 Check(Drop(player,0)&&EquipImpl(player,refs[0],1,true),"prepare the pistol alongside the single sawn-off");
 Check(EquipImpl(player,refs[1],0,true)&&HandReferences(player,held)&&held[0]==refs[1]&&held[1]==refs[0],
       "one sawn-off and one pistol equip independently despite the two-hand stock draw tag");
 twoHandDropCaller=image+0x13162B;
 Check(ProtectIndependentPair(player,twoHandDropCaller)&&!ProtectIndependentPair(player,twoHandDropCaller+1),
       "the stock two-hand cleanup alone preserves distinct tracked weapons");
 twoHandDropCaller=0;
 Write(image+0x43014D,1u);
 Check(!Stow(player,0)&&HandReferences(player,held)&&held[0]==refs[1],
       "a long gun cannot be stored as a compact inventory item");
 Check(Holster(player,0)&&ShoulderItem(0).reference==refs[1]&&HandReferences(player,held)&&
       !held[0]&&held[1]==refs[0]&&EquipFromWheel(player,refs[1],0)&&!ShoulderItem(0).reference,
       "long gun moves between its shoulder and the wheel without affecting the opposite hand");
 Write(image+0x43014D,0u);
 const auto beforeGripNoise=dropCalls;
 Hands::TrackingFrame dual{};dual.present=dual.mounted=true;
 dual.head.orientationValid=dual.head.positionValid=true;
 for(auto& hand:dual.hands){hand.inputValid=true;hand.grip=1.f;}
 gripState[0]=gripState[1]={player,false,true};
 const auto dualFrame=[&]{dual.head.tick=GetTickCount();for(auto& hand:dual.hands)hand.pose=dual.head;NativeInteractions::Tick(player,&dual,true);};
 dualFrame();dual.hands[1].grip=.1f;dualFrame();dual.hands[1].grip=1.f;dualFrame();
 Check(HandReferences(player,held)&&held[0]==refs[1]&&held[1]==refs[0]&&dropCalls==beforeGripNoise,
       "other hand's brief grip dip does not drop either held gun");
 Check(Holster(player,0)&&Holster(player,1)&&HandReferences(player,held)&&!held[0]&&!held[1]&&
       ShoulderItem(0).reference==refs[1]&&ShoulderItem(1).reference==refs[0]&&dropCalls==beforeGripNoise,
       "two side holsters store different native weapons without a world drop");
 Check(EquipImpl(player,ShoulderItem(1).reference,1,false)&&ShoulderItem(0).reference==refs[1]&&!ShoulderItem(1).reference&&
       EquipImpl(player,ShoulderItem(0).reference,0,false)&&!ShoulderItem(0).reference,
       "each holster remembers the exact item and clears its slot when that item is drawn");
 NativeHands::VisualTargets pocket;
 pocket.freePose[0].position={-8.f,-13.f,27.f};pocket.freePose[1].position={-8.f,-13.f,-27.f};
 Check(HolsterAt(pocket,0,-1)==0&&HolsterAt(pocket,1,-1)==1,"tracked palms reach the two head-relative holsters");
 std::swap(pocket.freePose[0],pocket.freePose[1]);
 Check(HolsterAt(pocket,0,0)==1&&HolsterAt(pocket,1,1)==0,"each crossed palm targets the opposite shoulder");
 auto inFront=pocket;
 inFront.freePose[0].position.x=12.f;
 Check(HolsterAt(inFront,0,1)<0,"the visor and chest side of the shoulder cannot stow or draw a weapon");
 Check(Drop(player,1),"pistol can be released independently of the shotgun");
 Write(image+0x430149,1u);
 Check(Drop(player,0)&&HandReferences(player,held)&&!held[0]&&!held[1]&&
       !Contains(player,refs[0])&&!Contains(player,refs[1]),"after releasing both guns neither native weapon-visibility slot has a gun");
 // Drive the actual interaction poll after a native acquisition/transfer.
 // Physical release must not perform the previous implicit world drop.
 settings.toggleWeaponGrip=true;
 Check(EquipImpl(player,refs[0],0,true),"toggle fixture picks up one real native item");
 FixtureVisual::enabled=true;FixtureVisual::targets.player=player;FixtureVisual::targets.tick=GetTickCount();
 FixtureVisual::targets.active[0]=FixtureVisual::targets.active[1]=true;
 Hands::TrackingFrame controls{};controls.present=controls.mounted=true;controls.head.tick=GetTickCount();
 controls.head.orientationValid=controls.head.positionValid=true;
 for(auto& hand:controls.hands){hand.inputValid=true;hand.pose=controls.head;}
 const auto frame=[&](bool active=true){
     FixtureVisual::targets.tick=controls.head.tick=GetTickCount();
     for(auto& hand:controls.hands)hand.pose.tick=controls.head.tick;
     NativeInteractions::Tick(player,&controls,active);
 };
 gripState[0]={player,false,true};const int beforeToggleDrop=dropCalls;
 frame();HandReferences(player,held);
 Check(held[0]==refs[0]&&dropCalls==beforeToggleDrop,"releasing pickup grip retains native hand/inventory ownership");
 Check(EquipImpl(player,refs[0],1,false),"toggle fixture transfers the exact item into the other hand");
 gripState[1]={player,false,true};frame();HandReferences(player,held);
 Check(!held[0]&&held[1]==refs[0]&&dropCalls==beforeToggleDrop,"releasing transfer grip cannot drop the weapon");
 frame(false);HandReferences(player,held);
 Check(held[1]==refs[0]&&dropCalls==beforeToggleDrop,"focus loss forgets grip intent without throwing owned inventory");
 frame();controls.hands[1].grip=1;frame();
 controls.hands[1].grip=0;frame();Sleep(35);frame();
 Check(dropCalls==beforeToggleDrop,"first grip after focus recovery safely reacquires a retained item");
 controls.hands[1].grip=1;frame();HandReferences(player,held);
 Check(!held[1]&&dropCalls==beforeToggleDrop+1,"next deliberate grip press releases the toggle exactly once");
 frame();Check(dropCalls==beforeToggleDrop+1,"held grip cannot repeatedly drop");
 settings.toggleWeaponGrip=false;
 controls.hands[1].grip=0.f;
 Check(EquipImpl(player,refs[0],0,true),"hold-grip fixture equips a real native item");
 gripState[0]={player,false,true};controls.hands[0].grip=0;
 frame(false);HandReferences(player,held);
 Check(held[0]==refs[0]&&receipt[0].reference==refs[0]&&dropCalls==beforeToggleDrop+1,"temporary input loss preserves world item ownership");
 FixtureTransfer::allow=false;
 frame();HandReferences(player,held);
 Check(held[0]==refs[0]&&!pendingDrop[0].reference,"tracked neutral after focus loss keeps the previous receipt");
 controls.hands[0].grip=1;frame();controls.hands[0].grip=0;frame();Sleep(35);frame();
 Check(held[0]==refs[0]&&pendingDrop[0].reference==refs[0],"deliberate release queues a drop while native reload owns the slot");
 FixtureTransfer::allow=true;
 frame();HandReferences(player,held);
 Check(!held[0]&&dropCalls==beforeToggleDrop+2,"default grip release drops only its owned firearm");
 Check(lastVelocity.position.x==lastVelocity.oldPosition.x&&lastVelocity.position.y==lastVelocity.oldPosition.y,
       "neutral release resets stock launch impulse");
 const auto beforeHandoffDrops=dropCalls;
 const auto beforeHandoffs=stats.transfers;
 FixtureVisual::targets.headPose.position={0,165,0};
 FixtureVisual::targets.pose[0].position={25,112,-5};
 FixtureVisual::targets.pose[1].position={25,112,5};
 for(unsigned h=0;h<2;++h)FixtureVisual::targets.freePose[h]=FixtureVisual::targets.pose[h];
 Check(EquipImpl(player,refs[0],0,true),"handoff fixture equips a single firearm");
 gripState[0]={player,false,true};gripState[1]={player,true};
 controls.hands[0].grip=1.f;controls.hands[1].grip=1.f;frame();
 Check(HandReferences(player,held)&&held[0]==refs[0]&&!held[1],
       "gripping beside a firearm waits for the owning hand to release");
 controls.hands[0].grip=0.f;frame();Sleep(35);frame();
 Check(HandReferences(player,held)&&!held[0]&&held[1]==refs[0]&&gripState[1].held&&dropCalls==beforeHandoffDrops,
       "releasing the left Grip transfers the exact firearm into a closed right hand without a world drop");
 controls.hands[0].grip=1.f;controls.hands[1].grip=0.f;frame();Sleep(35);frame();
 Check(HandReferences(player,held)&&held[0]==refs[0]&&!held[1]&&gripState[0].held&&
       dropCalls==beforeHandoffDrops&&stats.transfers==beforeHandoffs+2,
       "a receiving squeeze during the right-hand release transfers back without a second pickup");
 FixtureVisual::targets.pose[1].position={25,112,95};
 FixtureVisual::targets.freePose[1]=FixtureVisual::targets.pose[1];
 controls.hands[1].grip=1.f;frame();controls.hands[0].grip=0.f;frame();Sleep(35);frame();
 Check(HandReferences(player,held)&&!held[0]&&!held[1]&&dropCalls==beforeHandoffDrops+1,
       "a closed hand beyond reach does not intercept a normal weapon drop");
 FixtureVisual::targets={};FixtureVisual::targets.active[0]=FixtureVisual::targets.active[1]=true;
 FixtureVisual::targets.player=player;
 const auto beforeScopeDrops=dropCalls;
 Check(EquipImpl(player,refs[0],0,true)&&EquipImpl(player,refs[1],1,true),
       "scope fixture has a rifle and a separate tracked weapon");
 for(auto& hand:controls.hands)hand.grip=1.f;
 gripState[0]=gripState[1]={player,false,true};frame();
 FixtureScope::weapon=item[1];frame(false);
 controls.hands[0].grip=controls.hands[1].grip=0.f;frame(false);
 FixtureScope::weapon=0;frame();
 controls.hands[1].grip=1.f;frame();
 Check(HandReferences(player,held)&&held[0]==refs[0]&&held[1]==refs[1]&&dropCalls==beforeScopeDrops,
       "one low grip sample after leaving the optic keeps the rifle in hand");
 FixtureScope::weapon=item[1];frame(false);
 controls.hands[1].grip=0.f;frame(false);
 FixtureScope::weapon=0;controls.hands[1].inputValid=false;frame();
 Check(HandReferences(player,held)&&held[1]==refs[1]&&dropCalls==beforeScopeDrops,
       "leaving the optic without a controller sample keeps the rifle in hand");
 controls.hands[1].inputValid=true;frame();Sleep(35);frame();
 Check(HandReferences(player,held)&&held[0]==refs[0]&&!held[1]&&dropCalls==beforeScopeDrops+1,
       "leaving the optic with confirmed open Grip drops only the scoped rifle");

 const auto beforeDisguiseDrops=dropCalls;
 std::uintptr_t clothesAction[]{NativeProfile::Address(image,0x32442C),0,player};
 auto activeClothes=reinterpret_cast<std::uintptr_t>(clothesAction);
 Write(player+0x22D,reinterpret_cast<std::uintptr_t>(&activeClothes));
 controls.hands[0].grip=1.f;gripState[0]={player,false,true};frame();
 controls.hands[0].grip=0.f;frame();Sleep(35);frame();
 Check(HandReferences(player,held)&&held[0]==refs[0]&&dropCalls==beforeDisguiseDrops,
       "opening Grip during a first-person change of clothes waits for the native action");
 SlipSide(player,0);activeClothes=0;frame();
 Check(HandReferences(player,held)&&!held[0]&&ShoulderItem(0).reference==refs[0]&&
       Contains(player,refs[0])&&dropCalls==beforeDisguiseDrops,
       "changing clothes returns the exact released weapon to its shoulder");
 Write(player+0x22D,0u);
 Check(EquipFromWheel(player,refs[0],0)&&Drop(player,0),"clear the disguise fixture");

 const auto beforeMenuDrops=dropCalls;
 Write(image+0x43014D,1u);
 controls.hands[1].grip=1.f;
 Check(EquipImpl(player,refs[1],1,true),"native menu fixture starts with a long gun in hand");
 frame();NativeInteractions::ObserveNativeMenu(player);frame(false);
 controls.hands[1].grip=0.f;
 SlipSide(player,1);
 frame();Check(ShoulderItem(1).reference==refs[1]&&dropCalls==beforeMenuDrops&&Contains(player,refs[1]),
       "opening a native menu with a long gun and releasing grip returns it to the same shoulder");
 controls.hands[1].grip=1.f;
 Check(EquipFromWheel(player,refs[1],1),"draw the same shoulder gun from the wheel");
 frame();NativeInteractions::ObserveNativeMenu(player);frame(false);
 SlipSide(player,1);frame();
 Check(HandReferences(player,held)&&held[1]==refs[1]&&!ShoulderItem(1).reference&&dropCalls==beforeMenuDrops,
       "holding grip through a native menu restores the exact firearm");
 Check(Drop(player,1),"reset completed long-gun menu fixture");
 Check(EquipImpl(player,refs[1],1,true),"mission starts with a pre-equipped long gun");
 receipt[1]={};controls.hands[1].grip=0.f;
 const auto beforeStartDrops=dropCalls;
 frame();
 Check(ShoulderItem(1).reference==refs[1]&&HandReferences(player,held)&&!held[1]&&dropCalls==beforeStartDrops,
       "an inherited long gun goes to its shoulder on the first tracked frame with no grip");
 Check(EquipFromWheel(player,refs[1],1),"draw the inherited gun from its saved shoulder");
 controls.hands[1].grip=1.f;frame();
 NativeInteractions::ObserveActionMenu(player);frame();
 controls.hands[1].grip=0.f;frame();
 Check(HandReferences(player,held)&&held[1]==refs[1]&&dropCalls==beforeStartDrops,
       "releasing Grip while the action list is open waits for it to close");
 NativeInteractions::ObserveActionMenu(0);frame();
 Check(ShoulderItem(1).reference==refs[1]&&HandReferences(player,held)&&!held[1]&&dropCalls==beforeStartDrops,
       "closing the action list with neutral Grip returns the long gun to its shoulder");
 Check(EquipFromWheel(player,refs[1],1)&&Drop(player,1),"clear the inherited weapon fixture");
 Write(image+0x43014D,0u);
 const auto beforeScriptDrops=dropCalls;
 controls.hands[0].grip=1.f;controls.hands[1].grip=1.f;
 Check(EquipImpl(player,refs[0],0,true)&&EquipImpl(player,refs[1],1,true),"script starts with two tracked firearms");
 FixtureScript::active=true;frame(false);++FixtureScript::frames;
 controls.hands[0].grip=0.f;
 SlipSide(player,1); // a stock animation can clear the slot while ownership stays in inventory
 frame(false);FixtureScript::active=false;frame();
 Check(HandReferences(player,held)&&!held[0]&&held[1]==refs[1]&&
       ShoulderItem(0).reference==refs[0]&&dropCalls==beforeScriptDrops,
       "script release stows to the original shoulder while a held grip restores the exact other firearm");
 Check(EquipImpl(player,refs[0],0,false),"drawing the released weapon clears the remembered shoulder slot");
 controls.hands[0].grip=1.f;
 ++FixtureScript::frames;controls.hands[1].grip=0.f;frame();
 Check(ShoulderItem(1).reference==refs[1]&&dropCalls==beforeScriptDrops,
       "a rendered cinematic between updates cannot turn the resumed grip release into a world drop");
 Attach(player,refs[1],1);
 frame();
 Check(HandReferences(player,held)&&!held[1]&&ShoulderItem(1).reference==refs[1]&&dropCalls==beforeScriptDrops,
       "a delayed native redraw after an action returns the same weapon to its shoulder");
 Check(EquipFromWheel(player,refs[1],1),"draw the weapon intentionally after delayed restoration");
 controls.hands[1].grip=1.f;frame();
 Check(HandReferences(player,held)&&held[1]==refs[1]&&!ShoulderItem(1).reference,
       "a subsequent intentional inventory draw stays in hand");
 Check(Holster(player,1),"audio fixture has a real weapon stored in the right shoulder");
 static unsigned holsterHoverSounds=0,holsterTransferSounds=0;
 settings.holsterSound=[](bool transfer,unsigned slot){
     if(slot==1)++(transfer?holsterTransferSounds:holsterHoverSounds);
 };
 FixtureVisual::targets.freePose[0].position=FixtureVisual::targets.freePose[1].position={0,0,500.f};
 controls.hands[1].grip=0.f;gripState[1]={player};frame();
 controls.hands[1].grip=1.f;frame();
 FixtureVisual::targets.freePose[1]=pocket.freePose[0];frame();
 Check(holsterHoverSounds==0&&holsterTransferSounds==0&&HandReferences(player,held)&&!held[1],
       "an empty fist entering an occupied shoulder stays silent and does not draw");
 controls.hands[1].grip=0.f;frame();Sleep(35);frame();
 FixtureVisual::targets.freePose[1].position={0,0,500.f};frame();
 FixtureVisual::targets.freePose[1]=pocket.freePose[0];frame();
 Check(holsterHoverSounds==1&&holsterTransferSounds==0,"an open hand approaching the shoulder still hears the hover cue");
 controls.hands[1].grip=1.f;frame();
 Check(holsterTransferSounds==1&&HandReferences(player,held)&&held[1]==refs[1],
       "a new grip draws the weapon and plays the transfer cue");
 settings.holsterSound=nullptr;
 Check(Holster(player,1),"clear the intentionally redrawn bulky slot");
 Check(Stow(player,0),"clear the equipped slot after the cinematic fixture");
 DropMock(nullptr,nullptr,reinterpret_cast<void*>(item[0]),false);
 DropMock(nullptr,nullptr,reinterpret_cast<void*>(item[1]),false);
 ResetShoulders();
 static const char compactFixtureName[64]="Gun_SIG-220_01";
 Write(image+0x430104,reinterpret_cast<std::uintptr_t>(compactFixtureName));
 FixtureVisual::enabled=false;
 const Vec3 palm{43,100,0};
 Write(image+0x43404A,static_cast<unsigned char>(1));Check(!StartBody(player,0x5001,0,palm,1000),"disabled corpse does not get a physics pin");Write(image+0x43404A,static_cast<unsigned char>(0));
 dragActionReady=false;Check(!StartBody(player,0x5001,0,palm,1000),"stale drag flag without native body action is denied");dragActionReady=true;
 Check(EquipImpl(player,refs[0],1,true),"a held pistol may remain in the opposite hand during body grip");
 Check(StartBody(player,0x5001,0,palm,1000)&&bodyHolds[0].reference==0x5001&&bodyHolds[0].limb==14,
       "physical grip pins the nearest native hand or foot point");
 const auto start=bodyHolds[0].target;
 PullBody(player,0,{65,112,0},1020);
 std::uint32_t nativeDrag=0;Read(player+0x478,nativeDrag);
 Check(bodyHolds[0].target.x>start.x&&bodyHolds[0].target.y>start.y&&!nativeDrag&&OwnBodyPin(bodyHolds[0]),"grip follows the tracked palm through the ragdoll solver");
 PullBody(player,0,{240,165,0},1035);
 Check(OwnBodyPin(bodyHolds[0]),"walking away while grip is held keeps the pin with bounded tension");
 StopBody(player,0);Check(!BodyHeld()&&unpins==1,"release clears only the pinned limb");
 Check(StartBody(player,0x5001,0,palm,1050),"released body can immediately be regripped");
 Write(bodyHolds[0].ragdoll+0xC3+sizeof(Vec3)*bodyHolds[0].limb,Vec3{99,99,99});
 StopBody(player,0);Check(unpins==1,"a pin taken over by the native engine is left alone");
 Write(image+0x435000+0x75D,static_cast<unsigned char>(0));Check(!StartBody(player,0x5001,0,palm,1050),"awake bodies cannot be dragged");
 Check(Drop(player,1),"body grip preserves the other firearm's world drop lifecycle");
 Write(image+0x435000+0x75E,static_cast<unsigned char>(8));
 Check(StartBody(player,0x5001,0,{30,220,0},1200,{0,-1,0})&&
       StartBody(player,0x5001,1,{45,220,0},1210,{0,-1,0})&&bodyHolds[0].limb!=bodyHolds[1].limb,
       "both hands grab distinct limbs from standing even without the legacy drag action");
 Publish();Check(stats.bodyMask==3,"both physical grips publish the body drag state for walk-only movement");
 StopBody(player,0);
 Check(!bodyHolds[0].reference&&OwnBodyPin(bodyHolds[1]),"one grip release leaves the other limb pinned");
 Write(bodyHolds[1].ragdoll+0x43+4*bodyHolds[1].limb,0u);
 PullBody(player,1,{45,220,0},1225);
 Check(OwnBodyPin(bodyHolds[1]),"a rebuilt solver rebinds the same free point while its grip stays down");
 StopBody(player,1);
 const auto otherActor=image+0x48E000;
 Write(otherActor,image+0x435a00);Write(otherActor+12,image+0x435800);
 Write(otherActor+0x75E,static_cast<unsigned char>(8));
 Write(otherActor+0x74,image+0x48F000);Write(image+0x48F28B,image+0x490000);
 Write(image+0x490183,image+0x491000);
 Check(StartBody(player,0x5001,0,{38,118,0},1240),"first body has an independent left grip");
 FixtureContact::draggedCover=image+0x435000;
 Check(StartBody(player,0x5004,1,{38,118,48},1250)&&OwnBodyPin(bodyHolds[0])&&OwnBodyPin(bodyHolds[1])&&
       bodyHolds[0].solver!=bodyHolds[1].solver,
       "a body already dragged by the left hand cannot occlude a second body gripped by the right hand");
 StopBody(player,0);FixtureContact::draggedCover=0;
 Check(OwnBodyPin(bodyHolds[1]),"releasing the first body preserves the other actor's solver and pin");
 StopBody(player,1);
 BodyHold nativeBody;
 Check(BodyObjects(image+0x435000,nativeBody),"sleep fixture uses the verified corpse solver");
 const auto particles=image+0x476000;
 Write(nativeBody.solver+0x2D,16u);Write(nativeBody.solver+0x13,particles);
 std::array<PhysicsParticle,16> points{};
 points[10].current={20,3,18};points[10].previous={22,2,17};points[10].mass=.5f;
 Write(particles,points);
 BodyPreview sleeper;sleeper.actor=nativeBody.actor;
 SaveBodyPose(nativeBody,sleeper,1300);
 for(auto& point:points)point.current.x+=25.f;
 points[10].mass=.7f;Write(particles,points);
 Check(RestoreBodyPose(nativeBody,sleeper)&&Read(particles,points)&&points[10].current.z==18&&
       points[10].collision.x==20&&points[10].previous.x==20&&points[10].mass==.7f,
       "waking preserves the last world-space corpse pose, with zero inherited velocity and native mass");
 points[0].current.x=300;Write(particles,points);
 Check(!RestoreBodyPose(nativeBody,sleeper)&&Read(particles,points)&&points[0].current.x==300,
       "a distant native pose is never rewritten from a stale preview");
 Check(StartBody(player,0x5001,0,palm,1350),"hold corpse during the opposite-hand strike");
 Write(nativeBody.ragdoll+0x15,static_cast<unsigned char>(1));
 const auto pinned=bodyHolds[0].limb;
 points={};
 points[pinned].mass=points[5].mass=1.f;
 points[pinned].current=points[pinned].previous={120,110,10};
 points[5].current=points[5].previous={121,110,10};
 Write(particles,points);
 NativeReticleTrace::Contact carriedHit;
 bool carriedHead=false;
 Check(StrikeActorHull(player,{120,110,-12},{120,110,24},carriedHit,carriedHead)&&carriedHit.reference==0x5001,
       "the held ragdoll participates in melee even when it is outside the actor scan");
 Check(Impact(player,carriedHit,{0,0,1},HitKind::Blade),
       "a blade contact uses the downed-actor reaction while the body is held");
 Check(Read(particles,points)&&points[pinned].previous.z==10.f&&points[5].previous.z<10.f&&OwnBodyPin(bodyHolds[0]),
       "impact reaches a free particle and leaves the grip constraint intact");
 StopBody(player,0);
 Write(nativeBody.ragdoll+0x15,static_cast<unsigned char>(0));
 for(auto& point:points){
     point.current={110,106,0};point.previous={109,106,0};point.collision=point.current;
 }
 Write(particles,points);FixtureContact::surface=true;
 FixtureContact::surface=false;
 Write(image+0x435000+0x75E,static_cast<unsigned char>(0));
 Read(ammunition,ammo);Check(ammo==7,"drop leaves magazine intact");
 Write(item[0]+0x50,std::uint32_t(0));merge=true;const auto priorAttach=attachCalls;Check(!EquipImpl(player,refs[0],0,true)&&attachCalls==priorAttach,"native coalesced item never attached as stale ref");merge=false;
 Write(image+0x430049,std::uint32_t(2));const auto priorAdd=addCalls;Check(!EquipImpl(player,refs[0],0,true)&&addCalls==priorAdd,"dual aggregate/twohand weapon rejected before mutation");Write(image+0x430049,std::uint32_t(1));
 Write(item[0]+0x50,std::uint32_t(0));breakAttach=true;const int beforeRemove=removeCalls;
 Check(!EquipImpl(player,refs[0],0,true)&&removeCalls==beforeRemove+1&&!Contains(player,refs[0]),"failed pickup Attach rolls back native AddItem membership");
 Read(item[0]+0x50,intermediateOwner);Check(!intermediateOwner,"failed pickup stays world-owned after native rollback");breakAttach=false;
 Write(inventory+4,std::uintptr_t(0));Check(!EquipImpl(player,refs[0],0,false),"foreign inventory denied");Write(inventory+4,player);
 Write(item[0]+0x50,std::uint32_t(0x4001));Write(block+0x10,refs[0]);Write(inventory+0x5C+0x14,std::uint32_t(1));Write(block+8,std::uint32_t(1));breakAttach=true;Check(!EquipImpl(player,refs[0],0,false),"native failed attachment reported");Check(stats.rollbacks>0,"failure rollback counted");breakAttach=false;
 Check(EquipImpl(player,refs[0],0,false),"inventory stow fixture equips the owned instance");
 const auto dropsBeforeStow=dropCalls;
 Check(Stow(player,0)&&Owned(player,refs[0],item[0])&&dropCalls==dropsBeforeStow&&!receipt[0].reference,
       "stowing under an open wheel frees the hand and preserves native ownership without a world drop");
 Write(image+0x393DD0,image+0x446000);Write(image+0x446024,image+0x447000);Write(image+0x446028,image+0x447100);
 Write(image+0x447004,std::uint32_t(0x40001));Write(image+0x447104,image+0x434000);
 Write(image+0x434000,NativeProfile::Address(image,0x31A310));Write(image+0x434004,item[1]);
 Check(!NativeInteractions::ReplacesPickup(0x40001),"the native pickup remains available without a level event sender");
 sendLevelPickup=reinterpret_cast<std::uintptr_t>(&LevelPickup);
 Check(NativeInteractions::ReplacesPickup(0x40001)&&!NativeInteractions::ReplacesPickup(0x80001)&&stats.replacedPickupActions==1,
       "only a live native pickup token for a world firearm is removed from the action list");
 Write(player+0xBBE,std::uint32_t(0x5101));Write(player+0x11C4,std::uint16_t(0x42));
 NotifyLevelPickup(player,{refs[1],item[1]});
 Check(!levelPickups,"a world item does not trigger a mission pickup event before ownership changes");
 NotifyLevelPickup(player,{refs[0],item[0]});
 Check(levelPickups==1,"the owned item is reported to the level");
 Write(player+0xBBE,std::uint32_t(0));Write(player+0x11C4,std::uint16_t(0));
 Write(image+0x434000+0x3C,std::uint32_t(2));Write(image+0x434000+0xCF,std::uint32_t(0xE1484E3F));
 Check(!NativeInteractions::ReplacesPickup(0x40001),"the crash action's payload is never resolved as a pickup reference");
 sendLevelPickup=0;
 Write(image+0x434000+0x3C,std::uint32_t(0));
 Stub(0x25EE0,reinterpret_cast<void*>(&FindDamage));Stub(0x3FCA0,reinterpret_cast<void*>(&ReceiveDamage));
 Hands::Pose samplePose{};samplePose.rotation[8]=1.f;
 CameraPose swingWrist;
 FixtureContact::hit=true;FixtureContact::reference=0x5001;
 samplePose.tick=1100;Swing(player,0,samplePose,swingWrist,0,1100,true);
 samplePose.tick=1112;samplePose.position[0]=.04f;swingWrist.position.x=4.f;Swing(player,0,samplePose,swingWrist,0,1112,true);
 Check(stats.fistHits==1&&strikesDelivered==0,"a swept empty-hand contact skips rifle-butt damage");
 samplePose.tick=1124;samplePose.position[0]=.08f;swingWrist.position.x=8.f;Swing(player,0,samplePose,swingWrist,0,1124,true);
 Check(stats.fistHits==1&&strikesDelivered==0,"the same swing cannot register several contacts");
 samplePose.tick=1500;Swing(player,1,samplePose,swingWrist,refs[0],1500,true);
 samplePose.tick=1512;samplePose.position[0]=.12f;swingWrist.position.x=12.f;weaponX=104.f;Swing(player,1,samplePose,swingWrist,refs[0],1512,true);
 Check(stats.stockHits==1&&strikesDelivered==1&&lastStrikeMessage.strength==22.f,"the back of the gun uses the native stock-strike strength");
 FixtureContact::reference=0;weaponX=108.f;
 samplePose.tick=1900;Swing(player,1,samplePose,swingWrist,refs[0],1900,true);
 samplePose.tick=1912;samplePose.position[0]=.16f;swingWrist.position.x=16.f;weaponX=112.f;Swing(player,1,samplePose,swingWrist,refs[0],1912,true);
 Check(strikesDelivered==1,"a wall hit stops the strike before actor damage");
 const auto victim=Resolve(0x5001);
 std::uintptr_t originalVictimGeometry=0;
 Read(victim+8,originalVictimGeometry);
 const auto victimGeometry=image+0x48F000;
 Write(victim+8,victimGeometry);
 Write(victimGeometry,CameraPose{{{1,0,0},{0,1,0},{0,0,-1}},{75,4,290}});
 const auto sharpPoint=Vec3{100,130,300};
 Check(Impact(player,{sharpPoint,0x5001},{1,0,0},HitKind::Blade,true)&&
       strikesDelivered==2&&lastStrikeMessage.type==9&&lastStrikeMessage.strength==11.f&&
       lastStrikeMessage.attacker==Reference(player)&&ActorStrikeTarget(victim)&&
       DistanceSquared(lastStrikeMessage.point,{-10,126,25})<.001f&&
       DistanceSquared(lastStrikeMessage.direction,{0,0,1})<.001f,
       "blade contact delivers a victim-local slash without queuing a knockout");
 Write(victim+8,originalVictimGeometry);
 const auto alignment0=image+0x432000,alignment1=image+0x432100;
 Write(alignment0+8,image+0x432400);Write(alignment1+8,image+0x432500);
 Write(image+0x432424,Vec3{0,0,75});Write(image+0x432524,Vec3{});
 Write(item[0]+0x54,std::uint32_t(0x3002));
 FixtureContact::reference=0x5001;FixtureContact::muzzleContactZ=369.f;
 swingWrist.position={weaponX,120,300};
 samplePose.tick=2300;Swing(player,1,samplePose,swingWrist,refs[0],2300,true);
 samplePose.tick=2312;samplePose.position[0]+=.05f;weaponX+=5.f;swingWrist.position.x+=5.f;
 Swing(player,1,samplePose,swingWrist,refs[0],2312,true);
 Check(strikesDelivered==3&&lastStrikeMessage.point.z>=369.f,"a muzzle-only contact across the barrel delivers one native stock hit");
 FixtureContact::muzzleContactZ=-INFINITY;
 Write(item[0]+0x54,std::uint32_t(0));Write(alignment0+8,std::uintptr_t(0));Write(alignment1+8,std::uintptr_t(0));
 // The scene vision manager uses stock observer and target cache strides.
 AssaultSightFixture assaultSight;
 const auto witnessRoot=assaultSight.root,vision=assaultSight.vision;
 std::uintptr_t originalCollection=0;
 Read(Database()+4,originalCollection);
 SetUpAssaultArbiter();
 const auto launchSight=WitnessesOnRelease(player,{100,130,260});
 Check(launchSight.count==2&&launchSight.scene==witnessRoot,"capture only native seers of the attacker at a confirmed launch");
 FixtureContact::reference=0x5001;
 const NativeReticleTrace::Contact slap{{100,130,300},0x5001};
 const auto slapVictim=[&]{return Impact(player,slap,{1,0,0},HitKind::Fist,true,nullptr,0,{},1.9f,false);};
 std::uintptr_t aimTable=0;
 Read(victim,aimTable);
 Write(aimTable+0x3E4,image+0x848A0);
 Write(image+0x848A0,std::array<unsigned char,11>{0x81,0xC1,0xCB,0x02,0,0,0xE9,0x45,0xB2,0xFE,0xFF});
 Write(victim+0x711,refs[0]);
 Write(victim+0x2CB,static_cast<unsigned char>(1));
 Write(victim+0x304,Reference(player));
 fistLooks={};
 Check(slapVictim()&&!fistLooks[0].victim.reference,
       "an armed NPC aiming at the player ignores a slap without a flinch or queued warning");
 Write(victim+0x304,std::uint32_t(0x5002));
 Check(slapVictim()&&fistLooks[0].warn,
       "an armed NPC aiming elsewhere can still react to a slap");
 const auto focus=Reference(player);
 fistLooks[0].player=focus;
 Write(victim+0x50F,focus);
 Write(victim+0x304,focus);
 UpdateFistLooks(fistLooks[0].tick+220,false);
 std::uint32_t currentFocus=0;
 Check(!fistLooks[0].victim.reference&&Read(victim+0x50F,currentFocus)&&currentFocus==focus,
       "engaging the player before the queued warning discards it and preserves the native focus");
 Write(victim+0x50F,std::uint32_t(0));
 Write(victim+0x2CB,static_cast<unsigned char>(0));
 Check(slapVictim()&&fistLooks[0].warn,
       "a stale aim reference alone does not suppress an idle armed NPC's reaction");
 fistLooks={};
 Write(victim+0x2CB,static_cast<unsigned char>(1));
 Write(victim+0x711,std::uint32_t(0));
 Check(Impact(player,{{100,130,300},0x5001},{1,0,0},HitKind::Fist,true,nullptr,0,{},1.9f,false)&&
       fistLooks[0].warn&&witnessMessages==0&&arbiterTargets==0&&!knockouts[0].victim.reference,
       "a slap with guard witnesses may warn but cannot accuse the player or knock out a civilian");
 fistLooks={};
 Write(victim+0x2CB,static_cast<unsigned char>(0));
 Write(victim+0x304,std::uint32_t(0));
 Write(aimTable+0x3E4,std::uintptr_t(0));
 for(auto kind:{HitKind::Fist,HitKind::Stock,HitKind::Thrown}){
    Check(Impact(player,{{100,130,300},0x5001},{1,0,0},kind),
          "confirmed physical contact reaches the same witness dispatch");
 }
 const auto savedKnockouts=knockouts;
 Stub(0x13E970,reinterpret_cast<void*>(&NativeStunMock));
 unsigned char priorVictimState=0;
 Read(victim+0x75E,priorVictimState);
 Write(victim+0x75E,static_cast<unsigned char>(priorVictimState&~8));
 knockouts[0]={{0x5001,Resolve(0x5001)},5000,150.f};
 UpdateKnockouts(4999);
 Check(knockouts[0].victim.reference==0x5001,"a knockout started after the frame timestamp retains its native clip");
 knockouts[0].reaction=KnockoutReaction::Blunt;
 UpdateKnockouts(6149);
 Check(knockouts[0].victim.reference==0x5001&&!nativeStunCalls,"the face recoil keeps ownership until the native physics handoff");
 UpdateKnockouts(6150);
 Check(!knockouts[0].victim.reference&&nativeStunCalls==1,"after the recoil, the existing native stun transition runs once");
 const auto savedDownedTargets=downedTargets;
 downedTargets[0]={{0x5001,victim},witnessRoot};
 Write(victim+0x75E,static_cast<unsigned char>(priorVictimState|8));
 knockouts[0]={{0x5001,victim},7000,150.f,KnockoutReaction::Blunt};
 UpdateKnockouts(8150);
 Check(!knockouts[0].victim.reference&&nativeStunCalls==1,"a victim already down after a native event is not stunned again");
 Check(downedTargets[0].ownsRagdoll&&downedTargets[0].settling==8150,
       "a native unconscious flag still hands the blunt knockout pose to the tracked body");
 const auto savedGameThread=gameThread;
 const bool wasInstalled=installed.exchange(true),wasEnabled=enabled.exchange(true);
 gameThread=GetCurrentThreadId();
 originalKnockoutAction=&NativeKnockoutActionMock;
 originalKnockoutAnimate=&NativeTrackMock;
 originalKnockoutLook=&NativeKnockoutLookMock;
 unsigned char priorDragFlags=0;
 Read(victim+0x75D,priorDragFlags);
 Write(victim+0x75D,static_cast<unsigned char>(priorDragFlags&~0x20));
 const auto unchangedFocus=Read(victim+0x50F,currentFocus)?currentFocus:0u;
 KnockoutLookAt(reinterpret_cast<void*>(victim),nullptr,focus);
 Check(Read(victim+0x50F,currentFocus)&&currentFocus==unchangedFocus,
       "an unconscious guard cannot acquire a new native look target");
 KnockoutLookAt(reinterpret_cast<void*>(victim),nullptr,0);
 Check(Read(victim+0x50F,currentFocus)&&!currentFocus,"clearing a downed guard's native look target stays valid");
 Write(victim+0x75E,static_cast<unsigned char>(priorVictimState&~8));
 KnockoutLookAt(reinterpret_cast<void*>(victim),nullptr,focus);
 Check(Read(victim+0x50F,currentFocus)&&currentFocus==focus,"a recovered guard can acquire a new native look target");
 Write(victim+0x50F,unchangedFocus);
 Write(victim+0x75D,priorDragFlags);
 downedTargets=savedDownedTargets;
 knockouts[0]={{0x5001,victim},9000,150.f,KnockoutReaction::Blunt,image+0x490000};
 KnockoutLookAt(reinterpret_cast<void*>(victim),nullptr,focus);
 Check(Read(victim+0x50F,currentFocus)&&currentFocus==unchangedFocus,
       "an actor reeling from a knockout keeps its attention clear before falling");
 KnockoutAction(reinterpret_cast<void*>(victim),nullptr);
 Check(!nativeKnockoutActions,"a guard already reeling cannot queue a second reaction that requires a native animation track");
 std::array<char,96> competingClip{};
 std::memcpy(competingClip.data()+0x4C,"Stand_Relaxed",sizeof("Stand_Relaxed"));
 Check(KnockoutAnimate(reinterpret_cast<void*>(victim),nullptr,reinterpret_cast<std::uintptr_t>(competingClip.data()),0,0,0,0)==0x42u,
       "an ordinary engine caller still receives its native animation track during recoil");
 KnockoutAction(reinterpret_cast<void*>(Resolve(0x5002)),nullptr);
 Check(nativeKnockoutActions==1,"the same guard response still runs for an actor outside the knockout");
 std::uintptr_t savedTracks=0;
 unsigned savedCount=0;
 Read(victim+0x1C,savedTracks);Read(victim+0x20,savedCount);
 alignas(4) std::array<unsigned char,0x28> activeTracks{};
 const auto animation=reinterpret_cast<std::uintptr_t>(activeTracks.data());
 const auto renderedClip=image+0x491000;
 Write(victim+0x1C,animation);Write(victim+0x20,2u);
 Write(animation+0x14+2,std::uint8_t(1));
 Write(animation+0x14+0x10,renderedClip);
 knockouts[0].renderedBluntClip=renderedClip;
 knockouts[0].checkRecoilAt=9000+RecoilCheckDelay;
 Check(!BluntRecoilFrame(knockouts[0]),"scheduling a recoil at frame zero is not a visible reaction yet");
 Write(animation+0x14,std::uint16_t(12));
 Check(BluntRecoilFrame(knockouts[0])==12,"a playing recoil is detected across all the native actor's rendered tracks");
 UpdateKnockouts(9000+RecoilCheckDelay);
 Check(knockouts[0].victim.reference==0x5001&&!knockouts[0].fallbackRecoil&&nativeStunCalls==1,
       "an advancing recoil retains its normal animation before physics handoff");
 UpdateKnockouts(9000+2*RecoilCheckDelay);
 Check(!knockouts[0].victim.reference&&nativeStunCalls==2,
       "when recoil playback stops and fallback animation cannot start, transition without waiting on the stale frame");
 Write(victim+0x1C,savedTracks);Write(victim+0x20,savedCount);
 std::uint32_t savedOwner=0;
 std::uintptr_t weaponTable=0,savedStop=0;
 int savedBurst=0;
 Read(item[0]+0x50,savedOwner);Read(item[0]+0x8B,savedBurst);
 Read(item[0],weaponTable);Read(weaponTable+0x2C4,savedStop);
 std::array<unsigned char,0xC8> savedHands{};
 Read(victim+0x344,savedHands);
 for(unsigned side=0;side<2;++side){
    const auto slot=victim+(side?0x3AC:0x344);
    Write(slot,NativeProfile::Address(image,0x319178));Write(slot+0x56,side?21u:17u);
    Write(slot+0x55,std::uint8_t(1));Write(slot+0x51,refs[0]);
 }
 Stub(0x77070,reinterpret_cast<void*>(&NativeKnockoutFireStopMock));
 Write(weaponTable+0x2C4,NativeProfile::Address(image,0x77070));
 Write(item[0]+0x8B,3);Write(item[0]+0x50,std::uint32_t(0x5001));
 StopKnockoutFire({0x5001,victim});
 StopKnockoutFire({0x5001,victim});
 int burst=3;
 Check(nativeKnockoutStops==1&&Read(item[0]+0x8B,burst)&&burst==0,
       "the native stop cancels the active burst once for a gun shared by both hands");
 Write(item[0]+0x8B,savedBurst);Write(item[0]+0x50,savedOwner);Write(weaponTable+0x2C4,savedStop);
 Write(victim+0x344,savedHands);
 originalKnockoutAction=nullptr;
 originalKnockoutAnimate=nullptr;
 originalKnockoutLook=nullptr;
 gameThread=savedGameThread;
 installed=wasInstalled;enabled=wasEnabled;
 Write(victim+0x75E,priorVictimState);
 knockouts=savedKnockouts;
 Check(witnessMessages==3&&stats.witnessReports==3&&arbiterTargets==3&&arbiterResponses==3&&assaultArbiter==0x40000070u,
       "witnesses receive one native report for a fist, gun stock and thrown item; an occluded victim is not reported");
 FixtureContact::assaultClear[0][0]=false; // launch was seen, attacker has since moved behind cover
 Check(Impact(player,{{100,130,300},0x5001},{1,0,0},HitKind::Thrown,false,&launchSight)&&witnessMessages==4,
       "a visible impact remains attributable to the recorded thrower");
 // A blind release that hits the floor still makes an impact, but
 // cannot use the thrower's witness report even with bystanders in the scene.
 const auto sound=image+0x490000,table=image+0x33A150;
 dropAudio={reinterpret_cast<std::uintptr_t>(&PlayDropCue),reinterpret_cast<std::uintptr_t>(&FindDropCue),1};
 Write(image+0x441000+0x18AA,sound);Write(sound,table);
 Write(sound+0x4B32,std::uintptr_t(1));Write(sound+0x4B2A,std::uintptr_t(1));
 Write(table+0x6C,dropAudio.lookup);Write(table+0xE4,dropAudio.emit);
 std::uint32_t beforeSoundOwner=0;Read(item[0]+0x50,beforeSoundOwner);
 Write(item[0]+0x50,std::uint32_t(0));
 FixtureContact::reference=0;
 flights[0]={refs[0],2100,2100,item[0],{weaponX-4,120,300},true,true,true,{},0,false,{}};
 ObserveFlights(player,true,2112,.012f);
 ObserveFlights(player,true,2124,.012f);
 Check(dropCues==1&&stats.impactSounds==1&&witnessMessages==4&&arbiterTargets==4,
       "an unwitnessed throw hitting the world makes one impact sound without an assault accusation");
 Write(item[0]+0x50,beforeSoundOwner);
 dropAudio={};FixtureContact::reference=0x5001;
 auto pastScene=launchSight;pastScene.scene+=4;
 Check(Impact(player,{{100,130,300},0x5001},{1,0,0},HitKind::Thrown,false,&pastScene)&&witnessMessages==4&&arbiterTargets==4,
       "a throw ticket cannot report the attacker in a replacement scene");
 Check(Impact(player,{{100,130,300},0x5001},{1,0,0},HitKind::Fist)&&witnessMessages==4&&arbiterTargets==4&&arbiterResponses==4,
       "a fist hit with the player and victim seen by different NPCs creates no accusation");
 FixtureContact::assaultClear[1][2]=true;
 Check(Impact(player,{{100,130,300},0x5001},{1,0,0},HitKind::Fist)&&
       unarmedWitnessMessages==1&&unarmedTargetNotices==1&&unarmedArbiterTargets==1&&arbiterTargets==4,
       "the sole unarmed eyewitness who sees both actors receives an attributed assault report");
 FixtureContact::assaultClear[1][0]=false;
 Check(Impact(player,{{100,130,300},0x5001},{1,0,0},HitKind::Fist)&&unarmedWitnessMessages==1&&unarmedArbiterTargets==1,
       "an unarmed bystander who sees only the victim cannot identify the attacker");
 const auto unconscious=Resolve(0x5001);
 Write(vision+0x50,NativeAssaultWitness::ObjectSlot{});
 downedTargets[0]={{0x5001,unconscious},witnessRoot};
 originalIsDeadBody=&ReadStockBody;
 Write(unconscious+0x75E,static_cast<unsigned char>(8));
 UpdateDownedTargets(GetTickCount());
 NativeAssaultWitness::ObjectSlot bodySlot;
 Check(Read(vision+0x50,bodySlot)&&bodySlot.reference==0x5001,"unconscious actor is visible to later native body discovery");
 const auto arguments=image+0x48D100,input=arguments+0x40,output=arguments+0x60;
 const auto inputVector=arguments+0x80,outputVector=arguments+0x90,bodyValue=arguments+0xA0,result=arguments+0xB0;
 Write(arguments+0x0C,input);Write(arguments+0x10,output);
 Write(input,inputVector);Write(output,outputVector);
 Write(inputVector,bodyValue);Write(outputVector,result);Write(input+8,1u);Write(output+8,1u);
 Write(bodyValue,0x5001u);
 std::uint32_t isBody=0;
 IsDeadBodyHook(nullptr,nullptr,reinterpret_cast<void*>(arguments));
 Check(Read(result,isBody)&&isBody==1,"native discovery recognizes the KO as a body while it remains alive");
 Write(unconscious+0x75E,static_cast<unsigned char>(0));
 IsDeadBodyHook(nullptr,nullptr,reinterpret_cast<void*>(arguments));
 Check(Read(result,isBody)&&isBody==0,"an actor who regains consciousness immediately gets the stock result");
 downedTargets={};nextDownedUpdate=0;originalIsDeadBody=nullptr;
 assaultSight.End();
 findVisionObject=findWitnessMessage=sendWitnessMessage=setArbiterTarget=0;
 assaultArbiter=0;
 Write(Database()+4,originalCollection);
 FixtureContact::hit=false;
 Write(Database()+0xAD8,image+0x438000);
 const auto commonType=image+0x430000;
 Write(item[1]+0x4C,std::uint32_t(0x2001));
 Owner(reinterpret_cast<void*>(item[1]),nullptr,0x4001,nullptr,true);
 for(unsigned h=2;h<4;++h){
    item[h]=image+0x479000+(h-2)*0x1000;
    std::memcpy(reinterpret_cast<void*>(item[h]),reinterpret_cast<void*>(item[0]),0x100);
    Write(item[h]+0x50,std::uint32_t(0));
    Write(item[h]+0x83,h+5u);
    Write(item[h]+8,image+0x47B000+(h-2)*0x100);
 }
 Check(EquipImpl(player,refs[2],0,true)&&EquipImpl(player,refs[3],1,true),
       "two stored copies do not prevent picking up the third and fourth copies in the hands");
 std::vector<std::uint32_t> allowed;
 Check(InventoryFirearms(player,allowed)&&allowed.size()==2&&Owned(player,refs[2],item[2])&&Owned(player,refs[3],item[3]),
       "opening the wheel retains the two held copies and lists only the two stored copies");
 equipmentReserve=reinterpret_cast<std::uintptr_t>(&GetReserve);
 equipmentSetReserve=reinterpret_cast<std::uintptr_t>(&SetReserve);
 carriedAmmo=20;acceptAmmo=false;allowed.clear();
 Check(!StowFromWheel(player,1)&&HandReferences(player,held)&&held[1]==refs[3]&&
       carriedAmmo==20&&Owned(player,refs[3],item[3]),
       "a failed reserve update keeps the whole compact copy in the hand");
 acceptAmmo=true;allowed.clear();
 Check(StowFromWheel(player,1)&&carriedAmmo==28&&HandReferences(player,held)&&!held[1]&&held[0]==refs[2]&&
       !Contains(player,refs[3])&&Owned(player,refs[2],item[2]),
       "wheel deposit credits the full eight rounds immediately and keeps the third gun in hand");
 Check(Drop(player,0),"clear duplicate firearm fixture before testing garrote");
 const auto gunClass=image+0x47D000,ammoTypeClass=image+0x47D100,ammoItemClass=image+0x47D200;
 ammoBlueprint=image+0x47E000;newAmmoItem=image+0x47F000;
 Write(commonType,image+0x318800);Write(commonType+12,gunClass);Write(gunClass+0x23,0x1007D3u);
 Write(image+0x318800+0x244,image+0x754C0);
 Write(ammoBlueprint+12,ammoTypeClass);Write(ammoTypeClass+0x23,0x1007D5u);
 Write(newAmmoItem+12,ammoItemClass);Write(ammoItemClass+0x23,0x1007D8u);
 Stub(0x754C0,reinterpret_cast<void*>(&BlueprintMock));
 equipmentFindReserve=reinterpret_cast<std::uintptr_t>(&FindReserveMock);
 Check(EquipImpl(player,refs[3],1,true)&&Stow(player,1),"prepare a deposited weapon with no matching reserve object");
 allowed.clear();carriedAmmo=0;
 Check(InventoryFirearms(player,allowed,{0,refs[3]})&&allowed.size()==2&&Contains(player,0x4005)&&
       carriedAmmo==8&&!Contains(player,refs[3]),
       "the stock ammo blueprint starts the reserve with the deposited rounds instead of the default box size");
 DropMock(nullptr,nullptr,reinterpret_cast<void*>(newAmmoItem),false);
 carriedAmmo=0;acceptAmmo=false;
 Check(!NativeInteractions::ReturnRoundsToNewReserve(player,item[0],23)&&!Contains(player,0x4005)&&!carriedAmmo,
       "a rejected magazine credit removes the newly created stock reserve entry");
 acceptAmmo=true;
 Check(NativeInteractions::ReturnRoundsToNewReserve(player,item[0],23)&&Contains(player,0x4005)&&carriedAmmo==23,
       "ejecting a loaded range magazine credits only its returned rounds to the missing reserve");
 Check(!NativeInteractions::ReturnRoundsToNewReserve(player,item[0],23)&&carriedAmmo==23,
       "a second request cannot replace the existing reserve or duplicate the returned rounds");
 DropMock(nullptr,nullptr,reinterpret_cast<void*>(newAmmoItem),false);ammoBlueprint=newAmmoItem=0;carriedAmmo=8;
 equipmentFindReserve=0;
 const auto carryGeometry=image+0x47F800;
 Write(player+8,carryGeometry);
 Write(carryGeometry,CameraPose{{},{100,0,300}});
 const auto otherLongType=image+0x430100,compactType=image+0x430200;
 static const char anotherLong[64]="Rifle_Sniper_Enforcer_01", compactName[64]="Smg_UziMicro_01";
 Write(otherLongType+4,reinterpret_cast<std::uintptr_t>(anotherLong));
 Write(otherLongType+0x4D,1u);
 Write(compactType,image+0x318800);
 Write(compactType+4,reinterpret_cast<std::uintptr_t>(compactName));
 Write(compactType+0x49,1u);Write(compactType+0x4D,0u);
 Write(item[3]+0x4C,0x2002u);
 Write(commonType+0x4D,1u);
 ResetShoulders();
 Check(ReconcileShoulders(player)&&BulkyShoulderItem(0).reference==refs[0]&&BulkyShoulderItem(1).reference==refs[1],
       "native or saved inventory with two matching bulky guns assigns one exact gun to each shoulder");
 Check(EquipFromWheel(player,refs[1],0)&&BulkyShoulderItem(0).reference==refs[0]&&!BulkyShoulderItem(1).reference,
       "the wheel frees only the shoulder of the selected long gun independent of the grip hand");
 const int beforeReplacementAmmo=carriedAmmo;
 int originalCopyRounds=0;
 Read(item[1]+0x83,originalCopyRounds);
 constexpr int ammoInCopy=6000; // Stock training minigun load.
 Write(item[1]+0x83,ammoInCopy);
 acceptAmmo=false;
 Check(!Holster(player,0)&&BulkyShoulderItem(0).reference==refs[0]&&HandReferences(player,held)&&held[0]==refs[1]&&
       Owned(player,refs[1],item[1])&&carriedAmmo==beforeReplacementAmmo,
       "a failed same-model reserve credit preserves both the stored gun and incoming gun in hand");
 acceptAmmo=true;
 Check(Holster(player,0)&&BulkyShoulderItem(0).reference==refs[0]&&!BulkyShoulderItem(1).reference&&
       !Contains(player,refs[1])&&carriedAmmo==beforeReplacementAmmo+ammoInCopy,
       "depositing another same-model gun in that shoulder preserves the first exact gun and credits all incoming rounds");
 Write(item[1]+0x83,originalCopyRounds);
 Check(EquipImpl(player,refs[2],0,true)&&StowFromWheel(player,0)&&BulkyShoulderItem(0).reference==refs[0]&&
       BulkyShoulderItem(1).reference==refs[2],"returning an additional long gun via the wheel prefers the other free shoulder");
 Owner(reinterpret_cast<void*>(item[3]),nullptr,0x4001,nullptr,true);
 Check(ReconcileShoulders(player)&&BulkyShoulderItem(0).reference==refs[0]&&BulkyShoulderItem(1).reference==refs[2]&&
       WorldItem(item[3],true)&&!Contains(player,refs[3]),"native inventory overflow returns to the world without clearing either assigned shoulder");
 Check(EquipImpl(player,refs[3],1,true),"two occupied shoulders still allow a third long gun in the hand");
 allowed.clear();
 Check(InventoryFirearms(player,allowed)&&allowed.size()==2&&
       std::find(allowed.begin(),allowed.end(),refs[0])!=allowed.end()&&
       std::find(allowed.begin(),allowed.end(),refs[2])!=allowed.end(),
       "the wheel lists the two shoulder copies and excludes the third hand-held long gun");
 Write(item[1]+0x4C,0x2003u);
 Check(EquipImpl(player,refs[1],0,true)&&Holster(player,0,1)&&ShoulderItem(1).reference==refs[1]&&
       BulkyShoulderItem(1).reference==refs[2]&&!ExposedShoulderItem(item[1]),
       "a concealable SMG occupies quick access above the bulky gun without being a bulky gun itself");
 const auto beforeShoulderDrops=dropCalls-removeCalls;
 Check(Holster(player,1)&&BulkyShoulderItem(1).reference==refs[3]&&BulkyShoulderItem(0).reference==refs[0]&&
       WorldItem(item[2],true)&&!Contains(player,refs[2])&&dropCalls-removeCalls==beforeShoulderDrops+1,
       "a different bulky model drops the exact prior gun on the selected side without disturbing the other shoulder");
 Check(EquipFromWheel(player,refs[3],1)&&!BulkyShoulderItem(1).reference&&ShoulderItem(1).reference==refs[1]&&Drop(player,1)&&
       EquipImpl(player,ShoulderItem(1).reference,1,false)&&EquipFromWheel(player,refs[0],0)&&
       HandReferences(player,held)&&held[0]==refs[0]&&held[1]==refs[1],
       "drawing the bulky item through the wheel preserves the smaller stored item for direct shoulder access");
 Write(commonType+0x4D,0u);
 Write(item[1]+0x4C,0x2001u);
 Check(Stow(player,0)&&Stow(player,1),"clear the long-gun fixture before testing the garrote");
 const auto containerClass=image+0x47FA00,containerTypeClass=image+0x47FB00;
 static const char caseName[64]="Item_Suitcase_Sniper_01";
 Write(item[3],image+0x318C28);Write(item[3]+12,containerClass);Write(item[3]+0x4C,0x2003u);
 Write(compactType+4,reinterpret_cast<std::uintptr_t>(caseName));Write(compactType+12,containerTypeClass);
 Write(containerClass+0x23,0x1007DAu);Write(containerTypeClass+0x23,0x1007D9u);
 Write(image+0x318C28+0x200,image+0x79000);Write(image+0x318C28+0x1E0,image+0x79810);
 Stub(0x79000,reinterpret_cast<void*>(&Owner));Stub(0x79810,reinterpret_cast<void*>(&State));
 const auto previouslyGeneric=genericItemsReady;genericItemsReady=true;
 Owner(reinterpret_cast<void*>(item[3]),nullptr,0x4001,nullptr,true);
 Check(ContainerUse(item[3])==NativeInteractions::ContainerAction::UnpackRifle&&ShoulderRequired(item[3])&&
       !ExposedShoulderItem(item[3])&&EquipImpl(player,refs[3],1,false)&&Holster(player,1)&&
       BulkyShoulderItem(1).reference==refs[3],"the real-case path stores the container as a silent bulky object");
 Check(EquipFromWheel(player,refs[3],1)&&!BulkyShoulderItem(1).reference&&
       HandReferences(player,held)&&held[1]==refs[3]&&Drop(player,1),"the wheel equips the case itself and leaves unpacking as a separate action");
 genericItemsReady=previouslyGeneric;
 Check(EquipFromWheel(player,refs[0],1),"draw the concealed sight-test weapon");
 VisionFrame cover;
 cover.seers[0].reference=0x5002;
 cover.seers[0].range=1000.f;
 cover.seers[0].horizontalCosine=.45f;
 findWitnessEye=reinterpret_cast<std::uintptr_t>(&ObserveTestEye);
 FixtureVisual::enabled=true;
 FixtureVisual::targets.player=player;FixtureVisual::targets.tick=GetTickCount();
 FixtureVisual::targets.active[1]=true;
 FixtureVisual::targets.pose[1]={{},{100.f,100.f,300.f}};
 FixtureContact::coverHeight=140.f;
 Check(UnseenWeapon(player,0x5002,cover),
       "a visible head above cover cannot expose a pistol held below the cover line");
 findVisionObject=reinterpret_cast<std::uintptr_t>(&FindVision);
 Write(Database()+0xAD8,witnessRoot);
 cover.objects[0]={0x4001u,0};cover.seers[0].objects[0]=3;
 Write(vision+0x48,cover.objects);Write(vision+0x688,cover.seers);
 wheelDraw[1]=0; // Y closed with Grip still held; final destination is undecided.
 originalWeaponAllowed=&DisallowFixtureWeapon;
 const auto queryAllowed=[&]{
    std::uint32_t cell[2]{};
    std::uintptr_t vector=reinterpret_cast<std::uintptr_t>(cell);
    std::uintptr_t list[]{reinterpret_cast<std::uintptr_t>(&vector),0,1};
    std::uintptr_t call[]{0,0,0,0,reinterpret_cast<std::uintptr_t>(list)};
    WeaponAllowedHook(nullptr,nullptr,call);
    return cell[0]!=0;
 };
 Check(queryAllowed(),"the one-shot script permission check treats the covered tracked pistol as empty hands");
 FixtureVisual::targets.pose[1].position.y=172.f;
 Check(!UnseenWeapon(player,0x5002,cover),"raising the tracked pistol over the same cover exposes it to the guard");
 Check(!queryAllowed(),"the script preserves a restricted pistol when the witness actually has a sight line");
 originalWeaponAllowed=nullptr;
 const auto guardGeometry=image+0x47E000;
 Write(image+0x480008,guardGeometry);
 Write(guardGeometry,CameraPose{{},{100.f,0.f,0.f}});
 Write(image+0x480687,static_cast<unsigned char>(8));
 cover.component=vision;
 cover.scene=witnessRoot;
 cover.sampled=1;
 const ShoulderWeapons visibleCarry{{{{refs[2],item[2]},4},{{refs[3],item[3]},3}}};
 FixtureContact::shoulderSight=true;
 Check(MostVisibleShoulder(visibleCarry,ShoulderSight(player,visibleCarry,&cover,0x5002))==4,
       "the observer sees the highest category of both exposed shoulders with its normal sight cone");
 Check(!ShoulderSight(player,visibleCarry,&cover,0x5003),"an observer with no matching native sight row gains no weapon sight");
 FixtureContact::coverHeight=1000.f;
 ++cover.sampled;
 Check(!ShoulderSight(player,visibleCarry,&cover,0x5002),"geometry blocking both shoulder points prevents a carry report");
 FixtureContact::coverHeight=140.f;
 Write(image+0x480687,static_cast<unsigned char>(0));
 ++cover.sampled;
 Check(!ShoulderSight(player,visibleCarry,&cover,0x5002),"an observer disabled by the native sight flag gains no shoulder report");
 FixtureContact::shoulderSight=false;FixtureContact::coverHeight=140.f;
 Write(image+0x480008,std::uintptr_t(0));
 const auto permissions=image+0x47E200,permissionMethods=image+0x32A800;
 Stub(0x1F5000,reinterpret_cast<void*>(&BeginPermittedWeapons));
 Stub(0x1F5020,reinterpret_cast<void*>(&NextPermittedWeapon));
 Write(player+0x1359,permissions);Write(permissions,permissionMethods);
 Write(permissionMethods+0x48,image+0x1F5000);Write(permissionMethods+0x58,image+0x1F5020);
 Write(permissions+4,0x2002u);Write(permissions+8,0x2001u);
 std::uintptr_t firearmMethods=0,oldGetter=0;
 Read(item[0],firearmMethods);Read(firearmMethods+0x268,oldGetter);
 Write(firearmMethods+0x268,image+0x74C00);Write(item[0]+0xEC,Resolve(0x2001));
 constexpr unsigned char readPermission[]={0x8B,0x81,0xEC,0,0,0,0xC3};
 std::memcpy(reinterpret_cast<void*>(image+0x74C00),readPermission,sizeof(readPermission));
 Check(OutfitPermitsShoulder(player,item[0]),"the second matching native disguise permission applies to the shoulder firearm");
 Write(permissions+8,0u);
 Check(!OutfitPermitsShoulder(player,item[0]),"a different weapon on the disguise list cannot authorize the shoulder firearm");
 Write(player+0x1359,std::uintptr_t(0));
 Write(firearmMethods+0x268,oldGetter);Write(item[0]+0xEC,std::uintptr_t(0));
 Check(Holster(player,1)&&ShoulderItem(1).reference==refs[0]&&!receipt[1].reference,
       "holstering after closing Y clears the held item and stores the same pistol");
 Check(EquipImpl(player,ShoulderItem(1).reference,1,false),"redraw the pistol through the right shoulder");
 FixtureVisual::targets.pose[1].position.y=100.f;
 Check(queryAllowed()&&HandReferences(player,held)&&held[1]==refs[0],
       "concealment applies to an unseen shoulder draw while the native hand still owns the pistol");
 Check(Drop(player,1)&&!receipt[1].reference,"world release clears the genuine shoulder-drawn item");
 Check(EquipImpl(player,refs[0],1,true),"recover the dropped pistol for a separate inventory return");
 Check(Stow(player,1)&&!UnseenWeapon(player,0x5002,cover)&&HandReferences(player,held)&&!held[0]&&!held[1],
       "sight classification of the returned gun leaves both genuine native weapon slots empty");
 FixtureVisual::enabled=false;findWitnessEye=0;FixtureContact::coverHeight=1.e9f;
 findVisionObject=0;Write(Database()+0xAD8,image+0x438000);
 equipmentReserve=equipmentSetReserve=equipmentFindReserve=0;
 const auto wireType=image+0x430100;
 const auto utilityClass=image+0x47C000;
 static const char wireName[64]="CC_FiberWire_01";
 Write(item[1]+12,utilityClass);Write(utilityClass+0x23,std::uint32_t(0x1007D1));
 Write(item[1]+0x4C,std::uint32_t(0x2002));
 Write(wireType+4,reinterpret_cast<std::uintptr_t>(wireName));Write(wireType+0x49,2u);
 Write(image+0x318280+0x1F8,image+0x74220);genericItemsReady=true;
 Check(FirearmType(item[0])==commonType&&Garrote(item[1])&&EquipImpl(player,refs[0],1,false)&&
       EquipImpl(player,refs[1],0,false)&&HandReferences(player,held)&&held[0]==refs[1]&&held[1]==refs[0],
       "two-handed garrote and pistol coexist in their independent grip slots");
 lastInputTick=GetTickCount();
 Check(!NativeInteractions::PrepareFinisher(player,item[1])&&HandReferences(player,held)&&
       held[0]==refs[1]&&held[1]==refs[0]&&!ShoulderItem(1).reference,
       "native preparation rejects a left wire and preserves the right firearm and both hand slots");
 static const char knifeName[64]="CC_Knife_Kitchen_01";
 Write(wireType+4,reinterpret_cast<std::uintptr_t>(knifeName));
 Write(wireType+0x49,1u);
 Check(!NativeInteractions::PrepareFinisher(player,item[1])&&HandReferences(player,held)&&
       held[0]==refs[1]&&held[1]==refs[0],
       "a left knife also stays in its grip during a native preparation request");
 Check(Holster(player,0)&&Holster(player,1)&&EquipImpl(player,refs[0],0,false)&&EquipImpl(player,refs[1],1,false),
       "swap the held pistol and tool using their ordinary shoulder slots");
 Check(!NativeInteractions::PrepareFinisher(player,item[1])&&HandReferences(player,held)&&
       held[0]==refs[0]&&held[1]==refs[1],
       "a right knife without a paired victim stays idle and leaves the left grip alone");
 Write(wireType+4,reinterpret_cast<std::uintptr_t>(wireName));
 Write(wireType+0x49,2u);
 Check(NativeInteractions::PrepareFinisher(player,item[1])&&HandReferences(player,held)&&
       !held[0]&&held[1]==refs[1]&&ShoulderItem(0).reference==refs[0],
       "the right wire still makes room for its supporting hand");
 Check(Holster(player,1)&&EquipImpl(player,refs[1],0,false),"draw the left tool for cross-body holster tests");
 controls.hands[0].grip=1.f;
 ResetShoulders();
 Check(EquipImpl(player,refs[0],1,false)&&Holster(player,1),"prepare the occupied right holster before moving the garrote");
 settings.history=true;
 SampleHistory(player,image+0x438000,GetTickCount());
 Check(Holster(player,0)&&ShoulderItem(0).reference==refs[1]&&ShoulderItem(1).reference==refs[0]&&
       HandReferences(player,held)&&!held[0]&&!held[1],"the left shoulder stores the utility without disturbing the other gun");
 Check(EquipImpl(player,ShoulderItem(0).reference,1,false)&&Holster(player,1,1)&&
       ShoulderItem(1).reference==refs[1]&&Contains(player,refs[1])&&HandReferences(player,held)&&!held[1],
       "a utility can take quick access ahead of a previously stored firearm");
 Check(EquipImpl(player,ShoulderItem(1).reference,0,false)&&ShoulderItem(1).reference==refs[0]&&
       HandReferences(player,held)&&held[0]==refs[1],"left Grip can draw from the right shoulder and recover the previous item");
 Check(Holster(player,0,1)&&ShoulderItem(1).reference==refs[1]&&holsters[1].size()==2,
       "returning with the opposite hand puts the utility back over the firearm");
 Check(EquipFromWheel(player,refs[0],1)&&ShoulderItem(1).reference==refs[1]&&holsters[1].size()==1&&
       Holster(player,1,0)&&ShoulderItem(0).reference==refs[0]&&holsters[1].size()==1,
       "withdrawing a prior item through the wheel and reassigning it leaves no duplicate shoulder shortcut");
 NativeInteractionHistory::Event log{};
 bool loggedLeft=false,loggedRight=false;
 while(NativeInteractions::PopHistoryEvent(log)){
     if(std::strcmp(log.name,"holster.store")||log.item!=refs[1])continue;
     if(log.hand==0&&log.code==0)loggedLeft=log.state.holsters[0]==refs[1]&&!log.state.hands[0]&&
         !std::strcmp(log.label,wireName);
     if(log.hand==1)loggedRight=log.state.holsters[1]==refs[1]&&!log.state.hands[1]&&log.code==1;
 }
 Check(loggedLeft&&loggedRight,"the timeline captures both shoulders and their actual committed native hand slots");
 settings.history=false;
 Write(inventory+0x5C+0x18,std::uint32_t(2));Check(!Contains(player,refs[0]),"corrupt REFTAB stride rejected");Write(inventory+0x5C+0x18,std::uint32_t(1));
 Write(inventory+0x5C+8,block+0x100);Write(inventory+0x5C+0x14,std::uint32_t(8));Write(block+4,block);Write(block+0x10,std::uint32_t(0));Check(!Contains(player,0x9999),"cyclic native inventory denied");
 Write(image+0x442004,std::uint32_t(0));
 Check(!Database()&&!Resolve(refs[0])&&!Reference(item[0]),"interaction Resolve/Reference never enter a destroyed scene reference collection");
 const auto beforeTeardownDrag=unpins;bodyHolds[0].reference=0x5001;
 Write(player+0x478,bodyHolds[0].reference);Write(player+0x47C,std::uint32_t(0x800));StopBody(player,0);
 Check(!Player(player)&&unpins==beforeTeardownDrag&&!BodyHeld(),
       "released collection revokes native drag dispatch even while old player and drag flags remain readable");
 VirtualFree(reinterpret_cast<void*>(image),0,MEM_RELEASE);
}
void WeaponVisibilityChecks(){
 settings.unitsPerMetre=100.f;
 gameThread=GetCurrentThreadId();
 AssaultSightFixture fixture;
 findWitnessEye=reinterpret_cast<std::uintptr_t>(&ObserveTestEye);
 FixtureVisual::enabled=true;
 FixtureVisual::targets.player=player;
 FixtureVisual::targets.tick=GetTickCount();
 FixtureVisual::targets.active[1]=true;
 FixtureVisual::targets.pose[1]={{},{100.f,100.f,300.f}};
 FixtureContact::coverHeight=140.f;
 const auto hand=player+0x3AC;
 Write(hand+0x51,refs[0]);
 Write(hand+0x55,std::uint8_t{1});
 receipt[1]={refs[0],item[0]};
 originalWeaponAllowed=&DisallowFixtureWeapon;
 originalRawWeapon=&DisallowFixtureWeapon;
 const auto query=[](auto hook,std::uint32_t native){
    std::uint32_t input[]{0x4001,0},output[]{native,0};
    std::uintptr_t valuesIn=reinterpret_cast<std::uintptr_t>(input),valuesOut=reinterpret_cast<std::uintptr_t>(output);
    std::uintptr_t listIn[]{reinterpret_cast<std::uintptr_t>(&valuesIn),0,1},listOut[]{reinterpret_cast<std::uintptr_t>(&valuesOut),0,1};
    std::uintptr_t call[]{0,0,0,reinterpret_cast<std::uintptr_t>(listIn),reinterpret_cast<std::uintptr_t>(listOut)};
    hook(nullptr,nullptr,call);
    return output[0];
 };
 const auto allowed=[&]{return query(&WeaponAllowedHook,0);};
 const auto type=[&]{return query(&RawWeaponHook,2);};
 Check(allowed()==1&&type()==0,"covered tracked pistol starts with concealed script answers");
 const auto ownsPistol=[&]{
    std::uint32_t held[2]{};
    return HandReferences(player,held)&&held[1]==refs[0];
 };
 FixtureReload::busyWeapon=item[0];
 Check(allowed()==1&&type()==0&&ownsPistol(),
       "a covered physical reload conceals the pistol from observers while keeping it live for native actions");
 FixtureTransfer::allow=false;
 Check(allowed()==1&&type()==0&&ownsPistol(),
       "an authored reload retains its real hand even when the pistol remains covered");
 FixtureTransfer::allow=true;
 FixtureVisual::targets.pose[1].position.y=172.f;
 Check(allowed()==0&&type()==2&&ownsPistol(),
       "a visible reloading pistol keeps the native script answers and live hand");
 FixtureReload::busyWeapon=0;
 FixtureVisual::targets.pose[1].position.y=100.f;
 Write(item[0]+0x8B,std::uint32_t{1});
 Check(ownsPistol(),"a queued native round retains its live hand");
 Write(item[0]+0x8B,std::uint32_t{0});
 Write(item[0]+0xFA,std::uint8_t{1});
 Check(allowed()==0&&type()==2&&ownsPistol(),
       "an actively firing pistol keeps the stock script answers and live hand through cover");
}
} // namespace Test
int main(int argc,char** argv){
 if(argc==2&&!std::strcmp(argv[1],"--assault-sight")){
    Test::Setup();
    Test::AssaultSightChecks();
 }else if(argc==2&&!std::strcmp(argv[1],"--weapon-visibility")){
    Test::Setup();
    Test::WeaponVisibilityChecks();
 }else{
    Test::ClassDiscovery();Test::Logic();Test::Setup();Test::BladeBloodFeedback();Test::GuardLoadoutFeedback();Test::Native();
 }
 std::printf("Native interactions: %d checks passed\n",Test::checks);
}

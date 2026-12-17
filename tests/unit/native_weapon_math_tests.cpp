#include "game/weapons/native_weapon_math.hpp"
#include "game/character/native_hands_math.hpp"
#include "game/weapons/native_weapon_trace.hpp"
#include "game/weapons/native_weapon.hpp"
#include <cstdio>
#include <cstring>
#include <limits>

using namespace NativeCameraMath;
namespace {
unsigned checks=0,failures=0;
void Check(bool condition,const char* label) {++checks;if(!condition){++failures;std::fprintf(stderr,"FAIL: %s\n",label);}}
bool Near(Vec3 a,Vec3 b) {return std::fabs(a.x-b.x)<.002f&&std::fabs(a.y-b.y)<.002f&&std::fabs(a.z-b.z)<.002f;}
struct Memory {
    unsigned char bytes[4096]{};
    template<class T>void Put(std::uintptr_t at,T value){std::memcpy(bytes+at,&value,sizeof(value));}
    template<class T>bool Read(std::uintptr_t at,T& value) const {
        if(!at||at>sizeof(bytes)||sizeof(value)>sizeof(bytes)-at)return false;
        std::memcpy(&value,bytes+at,sizeof(value));return true;
    }
};
void TestDyingReloadGate(){
    constexpr std::uintptr_t player=0x100;
    Memory m;
    const auto dying=[&]{return NativeWeaponMath::DeadOrDying(player,[&](auto at,auto& value){return m.Read(at,value);});};
    m.Put(player+0x47C,0x80000u);
    Check(!dying(),"unrelated actor-state bits do not inhibit reload");
    m.Put(player+0xE59,std::uint8_t{1});
    Check(dying(),"native near-death state inhibits reload even before camera or time-scale change");
    m.Put(player+0xE59,std::uint8_t{0});
    Check(!dying(),"native recovery immediately gives reload back");
    m.Put(player+0x47C,0x40000u);
    Check(dying(),"terminal native death inhibits reload after the dying byte clears");
}
void TestMuzzle() {
    CameraPose root;root.position={100,200,300};Vec3 result;
    Check(NativeWeaponMath::MuzzlePoint(root,{10,20,30},result)&&Near(result,{130,220,290}),"native reversed X/Z matrix maps muzzle local position");
    root.basis={{0,0,-1},{0,1,0},{-1,0,0}};
    Check(NativeWeaponMath::MuzzlePoint(root,{10,20,30},result)&&Near(result,{90,220,270}),"rotated native root maps muzzle independently of hand yaw");
    const Vec3 previous=result;
    root.basis.up={0,0,0};
    Check(!NativeWeaponMath::MuzzlePoint(root,{},result)&&Near(result,previous),"corrupt root cannot overwrite muzzle");
    root={};
    Check(!NativeWeaponMath::MuzzlePoint(root,{1001,0,0},result),"invalid authored align rejected");
    root.position.x=std::numeric_limits<float>::quiet_NaN();
    Check(!NativeWeaponMath::MuzzlePoint(root,{},result),"nonfinite native root rejected");
}
void TestStunGunGrip(){
    using namespace NativeWeaponMath;
    const CameraPose stock{{{0,0,1},{0,1,0},{1,0,0}},{34.f,146.f,-38.f}};
    const CameraPose socket{{{0,.42262f,.90631f},{-1,0,0},{0,.90631f,-.42262f}},{2.26f,.7982f,-7.6036f}};
    for(int hand=0;hand<2;++hand){
        const float side=hand?1.f:-1.f;
        const float upright[]={1,0,0,0,1,0,0,0,1};
        const float rolled[]={0,1,0,-1,0,0,0,0,1};
        for(const auto* rotation:{upright,rolled}){
            CameraPose fitted,wrist;
            Check(NativeHandsMath::ControllerTarget(stock,stock.position,{},rotation,{.35f*side,-.19f,-.35f},{},
                hand,100.f,.95f,wrist)&&StunGunGrip(socket,wrist,hand,100.f,fitted),"measured handle fits the tracked palm");
            const auto palm=Add(wrist.position,Transform(wrist.basis,{7.8f,0,1.9f}));
            const auto thumb=Scale(wrist.basis.up,side);
            const auto expected=Add(Scale(thumb,.90631f),Scale(wrist.basis.forward,.42262f));
            Check(Near(Add(fitted.position,Transform(fitted.basis,StunGunHandle)),palm)&&Near(fitted.basis.up,expected),
                "the upright stun tool preserves the tilt in either hand and follows wrist roll");
            for(const auto electrode:StunGunElectrodes)
                Check(Dot(Transform(fitted.basis,Subtract(electrode,StunGunHandle)),thumb)>10.f,
                      "both contact tips follow the thumb side of the grip");
        }
    }
    CameraPose fitted;
    Check(!StunGunGrip(socket,stock,-1,100.f,fitted),"unknown hand cannot supply an anatomical grip");
    StunTrigger left,right;
    Check(!left.Update(3,true,1.f,1000)&&!left.Update(3,true,0.f,1020)&&left.Update(3,true,.60f,1040),
          "a held trigger cannot energize a newly equipped tool before release");
    Check(left.Update(3,true,.41f,1060)&&!right.Update(4,true,0.f,1060)&&!left.Update(3,true,.20f,1080),
          "trigger hysteresis stops a discharge on release without affecting the opposite hand");
    Check(right.Update(4,true,1.f,1080)&&!right.Update(4,false,1.f,1090)&&!right.Update(4,true,1.f,1100),
          "tracking loss cancels the burst and requires a new physical trigger pull");
}
void TestFlowerBoxGrip(){
    using namespace NativeWeaponMath;
    CameraPose fitted;
    const CameraPose head{{{0,-1,0},{0,0,1},{1,0,0}},{0,170,0}};
    for(const float side:{-1.f,1.f}){
        const CameraPose wrist{{{0,0,-side},{0,1,0},{-side,0,0}},{20.f*side,105,-36}};
        Check(FlowerBoxGrip(wrist,head,100.f,fitted),"a lowered head can see the box in either hand");
        const auto radial=Subtract(wrist.position,head.position);
        Check(Dot(fitted.basis.forward,{radial.x,0,radial.z})>40.f&&Near(fitted.basis.up,{0,1,0}),
              "the long box faces away from the player's chest even with the palm turned inward");
        const auto palm=Add(wrist.position,Scale(wrist.basis.right,5.9f));
        Check(Near(Add(fitted.position,Transform(fitted.basis,{0,-8.f,-41.f})),palm),
              "the underside of the box rests on the tracked palm");
    }
}
void TestOpiumPipeGrip() {
    using namespace NativeWeaponMath;
    constexpr float cosine=.866025404f;
    const CameraPose authored{{{0,.5f,cosine},{-1,0,0},{0,cosine,-.5f}},{-1.34f,-10.11f,-50.35f}};
    const CameraPose root{{{0,0,-1},{0,1,0},{-1,0,0}},{30,160,20}};
    CameraPose held;
    Check(OpiumPipeGrip(root,authored,held),"the retail opium pipe fits a rotated hand");
    const auto wrist=Add(root.position,Transform(root.basis,authored.position));
    const auto stem=Add(held.position,Transform(held.basis,{.37f,-.74f,authored.position.z}));
    Check(Near(wrist,stem),"the center of the pipe stem reaches the original wrist mount");
    Check(Near(held.basis.forward,Transform(root.basis,authored.basis.forward)),"the pipe follows the forward axis of the hand mount");
}
void TestRay() {
    const float identity[9]={1,0,0,0,1,0,0,0,1};
    const CameraPose base{{{.6f,0,.8f},{0,1,0},{.8f,0,-.6f}},{100,180,250}};
    for(int hand=0;hand<2;++hand) {
        CameraPose wrist;
        Check(NativeHandsMath::ControllerTarget(base,base.position,{},identity,{.2f,-.4f,-.5f},{},hand,100,1.25f,wrist),"controller wrist target valid");
        const Vec3 muzzle=Add(wrist.position,Scale(base.basis.forward,30));
        Vec3 point,ray;
        Check(NativeWeaponMath::ControllerAim(wrist,muzzle,10000,150,point,&ray),"controller aim from actual muzzle accepted");
        Check(Near(ray,base.basis.forward),"both native wrist finger axes give controller forward");
        Check(Near(point,Add(muzzle,Scale(base.basis.forward,10000))),"world aim point starts at native muzzle");
        const Vec3 previous=point;
        Check(!NativeWeaponMath::ControllerAim(wrist,Add(wrist.position,{151,0,0}),10000,150,point)&&Near(point,previous),"unrelated/remote weapon muzzle rejected without modifying aim");
    }
    const float yawRight[9]={0,0,-1,0,1,0,1,0,0};CameraPose yawWrist;
    Check(NativeHandsMath::ControllerTarget(base,base.position,{},yawRight,{.2f,-.4f,-.5f},{},1,100,1.25f,yawWrist),"independently yawed physical controller valid");
    Vec3 yawPoint,yawRay;
    Check(NativeWeaponMath::ControllerAim(yawWrist,yawWrist.position,10000,150,yawPoint,&yawRay)&&
          Near(yawRay,Scale(base.basis.right,-1)),"weapon ray follows physical wrist yaw independent of camera heading");
    CameraPose wrist;Vec3 point{1,2,3};
    Check(!NativeWeaponMath::ControllerAim(wrist,{},0,150,point),"zero aim range rejected");
    Check(!NativeWeaponMath::ControllerAim(wrist,{},10000,-1,point),"negative maximum reach rejected");
    wrist.basis.right.x=std::numeric_limits<float>::infinity();
    Check(!NativeWeaponMath::ControllerAim(wrist,{},10000,150,point),"nonfinite tracking axis rejected");
    Check(Near(point,{1,2,3}),"failure leaves caller target intact");
}
void TestClass() {
    Memory m;
    const auto read=[&](std::uintptr_t at,auto& out){return m.Read(at,out);};
    m.Put<std::uintptr_t>(0x20+0xC,0x100);
    m.Put<std::uint32_t>(0x100+0x23,0x1007D2);
    Check(NativeWeaponMath::WeaponClass(0x20,read),"exact native weapon class accepted");
    m.Put<std::uint32_t>(0x100+0x23,0x123456);
    m.Put<std::uintptr_t>(0x100+0xC,0x200);
    m.Put<std::uint32_t>(0x200+0x23,0x1007D2);
    Check(NativeWeaponMath::WeaponClass(0x20,read),"derived firearm accepted through native ancestry");
    m.Put<std::uint32_t>(0x200+0x23,0x987654);
    Check(!NativeWeaponMath::WeaponClass(0x20,read),"nonweapon cannot become managed through held item alone");
    m.Put<std::uintptr_t>(0x200+0xC,0x100);
    Check(!NativeWeaponMath::WeaponClass(0x20,read),"cyclic class ancestry rejected");
    m.Put<std::uintptr_t>(0x100+0xC,0xFFFF);
    Check(!NativeWeaponMath::WeaponClass(0x20,read),"unreadable class parent rejected");
    Check(!NativeWeaponMath::WeaponClass(0,read),"null item rejected");
}
void TestAge() {
    Check(NativeWeaponMath::Fresh(1000,1000),"current tracking accepted");
    Check(NativeWeaponMath::Fresh(1100,1000),"last permitted tracking tick accepted");
    Check(!NativeWeaponMath::Fresh(1101,1000),"stale tracking rejected");
    Check(!NativeWeaponMath::Fresh(999,1000),"future tracking rejected");
    Check(NativeWeaponMath::Fresh(5,0xFFFFFFFEu),"tick-count wrap preserves freshness");
    Check(!NativeWeaponMath::Fresh(105,0xFFFFFFFEu),"tick-count wrap preserves timeout");
}
void TestHandSelection() {
    Memory m;constexpr std::uintptr_t player=0x20,vt=0x719178,leftItem=0x900,rightItem=0x980;
    const auto read=[&](std::uintptr_t at,auto& out){return m.Read(at,out);};
    const auto resolve=[](std::uint32_t ref)->std::uintptr_t{return ref==0x111?leftItem:ref==0x222?rightItem:0;};
    const auto select=[&](std::uintptr_t item){return NativeWeaponMath::OwnedHand(player,item,vt,read,resolve);};
    for(int side=0;side<2;++side) {
        const auto hand=player+(side?0x3AC:0x344);
        m.Put<std::uintptr_t>(hand,vt);m.Put<std::uint32_t>(hand+0x56,side?21:17);
        m.Put<unsigned char>(hand+0x55,1);m.Put<std::uint32_t>(hand+0x51,side?0x222:0x111);
    }
    Check(select(leftItem)==0,"dual left item selects actual left wrist");
    Check(!NativeWeaponMath::SharedWeaponRay(player,leftItem,player,rightItem),"two different actual dual-wield entities retain their own reticles even when gun model/template matches");
    Check(NativeWeaponMath::SharedWeaponRay(player,rightItem,player,rightItem),"one shared two-handed weapon identity cannot publish two reticles");
    Check(!NativeWeaponMath::SharedWeaponRay(player,rightItem,player+1,rightItem)&&
        !NativeWeaponMath::SharedWeaponRay(player,0,player,0),"foreign players or absent weapons cannot be treated as shared equipped firearm");
    Check(select(rightItem)==1,"dual right item selects actual right wrist");
    Check(select(0xA00)==-1,"NPC or holstered firearm cannot select either player wrist");
    m.Put<unsigned char>(player+0x344+0x55,0);
    Check(select(leftItem)==-1&&select(rightItem)==1,"inactive left slot cannot interrupt right firearm");
    m.Put<unsigned char>(player+0x344+0x55,1);
    m.Put<std::uint32_t>(player+0x344+0x56,21);
    Check(select(leftItem)==-1,"left slot must have native left bone17");
    m.Put<std::uint32_t>(player+0x344+0x56,17);
    m.Put<std::uintptr_t>(player+0x3AC,0xDEADBEEF);
    Check(select(rightItem)==-1&&select(leftItem)==0,"invalid right ZIKHAND vtable cannot redirect left");
    m.Put<std::uintptr_t>(player+0x3AC,vt);
    m.Put<std::uint32_t>(player+0x344+0x51,0x222);
    Check(select(rightItem)==1,"shared two-handed item has deterministic right-hand ownership");
    Check(select(leftItem)==-1,"equipment switch invalidates old firearm identity");
    m.Put<std::uint32_t>(player+0x3AC+0x51,0x999);
    Check(select(rightItem)==0,"valid remaining slot owns item when right reference no longer resolves");
    Check(NativeWeaponMath::OwnedHand(0,rightItem,vt,read,resolve)==-1,"missing player rejected");
    Check(select(0)==-1,"missing item rejected");
}
void TestEquippedHardballerFixture() {
    // VM_READ snapshot of an equipped Hardballer Dual, PID 23416. Entity
    // names independently identify +A0 PosBox_MuzzleExit, +A4 CartridgeEject,
    // +A8 MuzzleSmoke. The controller was yawed/pitched/rolled, not identity.
    CameraPose fireRoot{{{-.630517443f,.258819088f,-.731751670f},
                         {.296047958f,.951688135f,.081518970f},
                         {-.717498031f,.165234448f,.676678783f}},
                        {4599.891331f,396.338525f,-153.594834f}};
    CameraPose wrist{{{.716718734f,-.167731255f,-.676890428f},
                       {.297929778f,.951251268f,.079742980f},
                       {-.630517474f,.258819103f,-.731751720f}},
                      {4611.030265f,397.959015f,-138.919068f}};
    const Vec3 exit{.000939f,15.30105877f,13.69756222f};
    const Vec3 smoke{.000938f,15.30105877f,20.55895233f};
    const Vec3 eject{2.12169003f,16.37876511f,-5.43753481f};
    Vec3 muzzle,cartridge,point,ray;
    Check(NativeWeaponMath::MuzzlePoint(fireRoot,exit,muzzle)&&Near(muzzle,{4595.783953f,414.445707f,-162.370086f}),"equipped A0 muzzle reproduces independently reconstructed native coordinates");
    Check(NativeWeaponMath::MuzzlePoint(fireRoot,eject,cartridge)&&Dot(Subtract(cartridge,muzzle),Subtract(cartridge,muzzle))>19.f*19.f,"A4 cartridge align is materially different from physical muzzle");
    Vec3 barrel=NativeWeaponMath::Transform(fireRoot.basis,Subtract(smoke,exit));
    barrel=Scale(barrel,1.f/std::sqrt(Dot(barrel,barrel)));
    Check(Dot(barrel,wrist.basis.right)>.999999f,"visible barrel axis agrees with actual wrist under full 3-axis controller rotation");
    Check(NativeWeaponMath::ControllerAim(wrist,muzzle,10000,150,point,&ray)&&Dot(ray,barrel)>.999999f,"controller ballistic ray agrees with physical barrel independent of native target");
}
void TestRendererAttachment() {
    using namespace NativeWeaponMath;
    // Independent VM_READ evidence from actual rendered Hardballer/Hammer/
    // Slide caches in grip-render-proof-7364.json. Child local poses have
    // been removed from those final cache matrices, not inferred from this
    // helper. Left includes its authored (0,-6.5,-3) attachment; right is 0.
    const CameraPose main{{{0,0,1},{-1,0,0},{0,1,0}},{2.20637703f,6.03621292f,-17.3428936f}};
    const CameraPose left{{{.628663878f,.607281513f,-.485789508f},
                          {-.324234868f,.772462098f,.546053674f},
                          {-.706862196f,.185774533f,-.682520645f}},
                         {-8.05196368f,177.5342134f,-303.0738156f}};
    const CameraPose right{{{.627407146f,.624350032f,-.465346729f},
                           {-.571189555f,.775167606f,.26992269f},
                           {-.529247703f,-.096449599f,-.84296755f}},
                          {-30.94914091f,188.11487643f,-323.81751206f}};
    CameraPose attachment{{{0,0,1},{0,1,0},{1,0,0}},{0,-6.5f,-3}},result;
    const Vec3 exit{.000939f,15.30105877f,13.69756222f};Vec3 muzzle;
    Check(RendererMatchedRoot(left,main,attachment,result)&&
          Near(result.position,{-14.53256263f,176.91991467f,-306.05278875f}),
          "left firing root reproduces actual rendered primitive cache including authored attachment");
    Check(MuzzlePoint(result,exit,muzzle)&&Near(muzzle,{-10.88320082f,197.05785285f,-304.35236268f}),
          "left projectile origin and beam match visible muzzle rather than parallel ray seven centimetres away");
    Check(Near(result.basis.forward,left.basis.forward)&&Near(result.basis.up,left.basis.up),
          "translation-only native left attachment preserves visible barrel orientation");
    attachment.position={};
    Check(RendererMatchedRoot(right,main,attachment,result)&&Near(result.position,right.position)&&
          Near(result.basis.right,right.basis.right),"right identity attachment preserves original native firing root");
    Check(MuzzlePoint(result,exit,muzzle)&&Near(muzzle,{-31.09549836f,208.52773356f,-326.0623499f}),
          "right muzzle reproduces independently read visible primitive cache");

    // A genuinely rotated attachment is not handled by adding a world-space
    // offset: its pivot is the authored PosBox_Hand, before hand correction.
    const CameraPose bone{{{0,0,1},{0,1,0},{1,0,0}},{11,22,33}};
    CameraPose uncorrected;uncorrected.basis=Inverse(main.basis);
    uncorrected.position=Subtract(bone.position,Transform(uncorrected.basis,main.position));
    attachment={{{0,-1,0},{0,0,1},{1,0,0}},{5,6,7}};
    Check(RendererMatchedRoot(uncorrected,main,attachment,result),"rotated attachment with nonidentity hand align accepted");
    Vec3 contact;
    Check(MuzzlePoint(result,main.position,contact)&&Near(contact,{16,28,40}),
          "rotated attachment keeps authored grip marker at its exact renderer pivot");
    const Vec3 alongX=Transform(result.basis,Transform(main.basis,{1,0,0}));
    const Vec3 alongZ=Transform(result.basis,Transform(main.basis,{0,0,1}));
    Check(Near(alongX,{1,0,0})&&Near(alongZ,{0,-1,0}),
          "attachment orientation is composed before inverse hand align");
    const Basis delta=Compose(Inverse(uncorrected.basis),result.basis);
    Check(Near(Transform(delta,{0,0,1}),{0,-1,0}),"tracked barrel direction receives same renderer orientation delta");
    CameraPose currentWrist;
    Check(AttachmentWrist(result,main,attachment,currentWrist)&&Near(currentWrist.position,bone.position)&&
          Near(currentWrist.basis.forward,bone.basis.forward)&&Near(currentWrist.basis.right,bone.basis.right),
          "left correction recovers the current native draw's wrist with no cached pose");
    const Vec3 movement{-3,8,19};
    auto moving=result;moving.position=Add(result.position,movement);
    Check(AttachmentWrist(moving,main,attachment,currentWrist)&&Near(currentWrist.position,Add(bone.position,movement)),
          "left weapon follows the same native draw as the wrist after a quick movement");
    CameraPose support;
    Check(MinigunSupport(moving,support)&&Near(support.position,Add(moving.position,Transform(moving.basis,{-9.2f,26.35f,-28.3f}))),
          "minigun support uses the same authored handle when the rendered barrel moves");
    const CameraPose saved=result;
    attachment.position={1001,0,0};
    Check(!RendererMatchedRoot(uncorrected,main,attachment,result)&&
          Near(result.position,saved.position),"corrupt attachment displacement rejects without changing caller root");
    attachment.position={};attachment.basis.up={};
    Check(!RendererMatchedRoot(uncorrected,main,attachment,result),"corrupt attachment basis rejected");
    attachment=bone;CameraPose badMain=main;badMain.position.x=std::numeric_limits<float>::quiet_NaN();
    Check(!RendererMatchedRoot(uncorrected,badMain,attachment,result),"nonfinite authored hand align rejected");
}
void TestLeftSocket() {
    using namespace NativeWeaponMath;
    const CameraPose main{{{0,0,1},{-1,0,0},{0,1,0}},{2.20637703f,6.03621292f,-17.3428936f}};
    const Basis rightBind{{-.00262416131f,.999996484f,-.000000009134f},
                          {.999996543f,.00262414408f,-.000000000995f},
                          {.000000006577f,-.000000009726f,.99999994f}};
    const Basis leftRootBasis{{1,0,0},{0,-.999996543f,-.0026241564f},{0,-.00262415223f,.999996773f}};
    CameraPose wrist{{{0,0,1},{0,1,0},{1,0,0}},{100,200,300}};
    CameraPose rendered{leftRootBasis,Add(wrist.position,{14.3426808f,6.02471786f,4.30867572f})},result;
    const auto savedWrist=wrist,savedRendered=rendered;
    Check(NormalizeLeftSocket(rendered,wrist,rightBind,main,20,result)&&
          Near(Subtract(result.position,wrist.position),{17.3428925f,6.03040222f,2.22220911f}),
          "left-only Hardballer derives exact mirrored fitting right socket without an equipped right item");
    Check(Near(Subtract(result.position,rendered.position),{3.00021174f,.00568436f,-2.08646661f}),
          "left correction includes hand-align asymmetry rather than blindly removing seven-centimetre attachment");
    Check(!std::memcmp(&result.basis,&rendered.basis,sizeof(Basis)),"normalization preserves native left weapon orientation bit for bit");
    Check(!std::memcmp(&wrist,&savedWrist,sizeof(wrist))&&!std::memcmp(&rendered,&savedRendered,sizeof(rendered)),
          "normalization leaves original wrist and caller render root unchanged");
    CameraPose hypotheticalRight{Compose(Inverse(main.basis),Inverse(rightBind)),{}};
    hypotheticalRight.position=Scale(Transform(hypotheticalRight.basis,main.position),-1);
    Check(Near({hypotheticalRight.position.x,-hypotheticalRight.position.y,hypotheticalRight.position.z},
               Subtract(result.position,wrist.position)),"left position mirrors exact authored right grip socket");
    const auto savedRight=hypotheticalRight;
    Vec3 nativeMarker;
    Check(MuzzlePoint(result,main.position,nativeMarker)&&
          Near(Subtract(nativeMarker,wrist.position),{-.000001f,-.011365f,4.41276f}),
          "left PosBox_Hand marker reflects authored lateral asymmetry rather than pretending to be palm centre");
    Check(!std::memcmp(&hypotheticalRight,&savedRight,sizeof(savedRight)),"right socket and weapon remain untouched");

    // Rotate/translate the whole actual wrist: the local correction must
    // follow it, while its physical controller pose remains the same input.
    CameraPose rotated{{{.6f,0,.8f},{0,1,0},{.8f,0,-.6f}},{-400,82,9200}};
    CameraPose rotatedRoot{Compose(leftRootBasis,rotated.basis),
        Add(rotated.position,Transform(rotated.basis,{14.3426808f,6.02471786f,4.30867572f}))},rotatedResult;
    Check(NormalizeLeftSocket(rotatedRoot,rotated,rightBind,main,20,rotatedResult)&&
          Near(rotatedResult.position,Add(rotated.position,Transform(rotated.basis,{17.3428925f,6.03040222f,2.22220911f}))),
          "left socket correction follows actual wrist rotation and large world translation");
    Check(!std::memcmp(&rotatedResult.basis,&rotatedRoot.basis,sizeof(Basis)),"rotated left gun retains exact native orientation");
    const CameraPose previous=result;
    Check(!NormalizeLeftSocket(rendered,wrist,rightBind,main,1,result)&&Near(result.position,previous.position),
          "out-of-range root adjustment rejects without changing output");
    Basis invalid=rightBind;invalid.up={};
    Check(!NormalizeLeftSocket(rendered,wrist,invalid,main,20,result),"corrupt right bind cannot normalize a left firearm");
}
void TestShotDiagnostics() {
    using namespace NativeWeaponTrace;
    Ledger ledger;
    ledger.Begin(0x1000,1,0x2000,0x3000);
    ledger.Begin(0x1100,1,0x2000,0x3000); // Same shotgun/shot, second pellet.
    bool continued=true;
    Check(ledger.Impact(0x1000,1,0x2000,0x3000,continued)&&!continued,
          "first collision of a native projectile is not called penetration");
    Check(ledger.Impact(0x1100,1,0x2000,0x3000,continued)&&!continued,
          "two independent pellets do not create a false penetration diagnosis");
    Check(ledger.Impact(0x1000,1,0x2000,0x3000,continued)&&continued,
          "second actual collision of same native projectile proves continued trace");
    Check(!ledger.Impact(0x1000,2,0x2000,0x3000,continued)&&
          !ledger.Impact(0x1000,1,0x2200,0x3000,continued)&&
          !ledger.Impact(0x1000,1,0x2000,0x3300,continued),
          "old shot serial or changed native player/weapon cannot contaminate diagnostic");
    ledger.Forget(0x1000);
    Check(!ledger.Find(0x1000)&&!ledger.Impact(0x1000,1,0x2000,0x3000,continued),
          "NPC reuse of pooled bullet drops old VR diagnostic ownership");
    ledger.Begin(0x1100,3,0x2000,0x3100);
    Check(ledger.Impact(0x1100,3,0x2000,0x3100,continued)&&!continued,
          "reused projectile starts a clean new native shot with no prior hit history");
    for(unsigned i=0;i<200;++i)ledger.Begin(0x10000+i,10+i,0x2000,0x3000);
    Check(!ledger.Find(0x10000)&&ledger.Find(0x10000+199),"diagnostic ledger remains bounded while retaining newest projectiles");
    float origin=-1,angle=-1;
    Check(RayErrors({10,20,30},{0,0,1},{10,20,30},{0,0,1},origin,angle)&&origin==0.f&&angle==0.f,
          "matching actual native ray reports zero source and direction error");
    constexpr float radians=.25f*3.14159265358979323846f/180.f;
    Check(RayErrors({10,20,30},{0,0,1},{10,20,30},{std::sin(radians),0,std::cos(radians)},origin,angle)&&
          origin==0.f&&std::fabs(angle-.25f)<.01f,"native dispersion is measured separately from a relocated muzzle");
    Check(RayErrors({10,20,30},{0,0,1},{13,24,30},{0,0,1},origin,angle)&&std::fabs(origin-5.f)<.001f&&angle==0.f,
          "parallel rays five units apart expose origin mismatch independently of spread");
    const float previousOrigin=origin,previousAngle=angle;
    Check(!RayErrors({},{0,0,0},{},{0,0,1},origin,angle)&&origin==previousOrigin&&angle==previousAngle,
          "invalid native direction leaves prior diagnostic values intact");
}
void TestCancelledShotAmmo() {
    using Action=NativeWeaponMath::AmmoPreservation;
    std::int32_t credit=-99;
    Check(NativeWeaponMath::PreserveRejectedShot(true,true,7,credit)==Action::Compensate&&credit==8,
          "cancelled native-updater shot receives one credit before unconditional debit");
    --credit;Check(credit==7,"native post-call debit leaves cancelled-shot ammunition unchanged");
    Check(NativeWeaponMath::PreserveRejectedShot(true,true,0,credit)==Action::Compensate&&--credit==0,
          "cancelled zero-ammo attempt cannot underflow native ammunition");
    credit=20;
    Check(NativeWeaponMath::PreserveRejectedShot(false,true,7,credit)==Action::NotRequired&&credit==20,
          "other FireRound callers never receive free ammunition");
    Check(NativeWeaponMath::PreserveRejectedShot(true,false,7,credit)==Action::NotRequired&&credit==20,
          "native infinite-ammo path never receives compensation");
    Check(NativeWeaponMath::PreserveRejectedShot(true,true,-1,credit)==Action::Invalid&&credit==20,
          "corrupt negative ammunition is never written");
    Check(NativeWeaponMath::PreserveRejectedShot(true,true,0x7fffffff,credit)==Action::Invalid,
          "corrupt/overflow ammunition is never incremented");
    std::int32_t ammo[2]={7,7};unsigned actualShots=0,cancelled=0;
    // Two native dual-fire clicks with opposite hands transiently stale.
    for(unsigned click=0;click<2;++click)for(unsigned hand=0;hand<2;++hand) {
        if(hand==click){++actualShots;--ammo[hand];}
        else {
            Check(NativeWeaponMath::PreserveRejectedShot(true,true,ammo[hand],credit)==Action::Compensate,
                  "each rejected dual shot independently qualifies for exact-caller compensation");
            ammo[hand]=credit;--ammo[hand];++cancelled;
        }
    }
    Check(actualShots==2&&cancelled==2&&ammo[0]==6&&ammo[1]==6,
          "two actual dual shots consume exactly two cartridges even across tracking loss");
}
void TestDurableTraceQueue() {
    using NativeWeapon::TraceEvent;
    NativeWeaponTrace::EventQueue<TraceEvent,256> queue;
    TraceEvent event;event.shot.serial=999;
    Check(!queue.Pop(event)&&event.shot.serial==999,"empty trace queue preserves caller output");
    for(unsigned serial=1;serial<=257;++serial) {
        TraceEvent next;next.kind=TraceEvent::Kind::Shot;next.shot.serial=serial;
        std::snprintf(next.shot.weaponName,sizeof(next.shot.weaponName),"gun-%u",serial);
        queue.Push(next);
        next.shot.serial=0;next.shot.weaponName[0]='\0';
    }
    Check(queue.Dropped()==1,"bounded256 trace queue explicitly counts oldest-event eviction");
    bool order=true,names=true;
    for(unsigned serial=2;serial<=257;++serial) {
        order=queue.Pop(event)&&event.shot.serial==serial&&order;
        char name[64];std::snprintf(name,sizeof(name),"gun-%u",serial);
        names=std::strcmp(name,event.shot.weaponName)==0&&names;
    }
    Check(order&&names&&!queue.Pop(event),"overflow retains FIFO order and immutable owned weapon-name snapshots");
    NativeWeaponTrace::Records<NativeWeapon::ShotTrace,64> records;
    NativeWeapon::ShotTrace first;first.serial=10;first.hand=0;
    NativeWeapon::ShotTrace second;second.serial=11;second.hand=1;
    records.Begin(first);records.Begin(second);
    auto* old=records.Find(10);old->hitCount=1;old->lastHit.position={1,2,3};
    queue.Push({TraceEvent::Kind::Impact,100,*old});
    ++old->hitCount;old->lastHit.position={4,5,6};old->penetrated=true;
    queue.Push({TraceEvent::Kind::Impact,110,*old});
    Check(records.Find(11)->hitCount==0&&queue.Pop(event)&&event.shot.serial==10&&
          event.shot.hand==0&&event.shot.hitCount==1&&Near(event.shot.lastHit.position,{1,2,3})&&!event.shot.penetrated,
          "older projectile impact survives a newer shot and retains its own event snapshot");
    Check(queue.Pop(event)&&event.shot.serial==10&&event.shot.hitCount==2&&event.shot.penetrated&&
          Near(event.shot.lastHit.position,{4,5,6}),"multiple impacts retain serial and distinct cumulative snapshots");
    for(unsigned serial=12;serial<76;++serial){NativeWeapon::ShotTrace shot;shot.serial=serial;records.Begin(shot);}
    Check(!records.Find(10)&&records.Find(75),"shot history is bounded and retires old serials without aliasing them");
    NativeWeaponTrace::Ledger ledger;
    ledger.Begin(100,5,200,300);ledger.Begin(101,5,200,300);
    ledger.Find(100)->ray={true,{1,2,3},{0,0,1},{},.1f,0,0,0};
    ledger.Find(101)->ray={true,{4,5,6},{1,0,0},{},.2f,0,0,0};
    Check(Near(ledger.Find(100)->ray.muzzle,{1,2,3})&&Near(ledger.Find(101)->ray.direction,{1,0,0})&&
          ledger.Find(100)->ray.precision==.1f,"pellets preserve independent initial native rays through later impacts");
    ledger.Begin(100,6,200,300);
    Check(!ledger.Find(100)->ray.valid,"pooled projectile reuse clears its previous captured ray");
}
void TestIndependentTriggerGates() {
    using namespace NativeWeaponMath;
    Check(!TriggerHeld(0.f)&&!TriggerHeld(.54999f)&&TriggerHeld(.55f)&&TriggerHeld(1.f),
          "corresponding trigger uses the exact 0.55 held threshold");
    Check(!ValidTrigger(-.01f)&&!ValidTrigger(1.01f)&&!ValidTrigger(std::numeric_limits<float>::quiet_NaN())&&
          !TriggerHeld(std::numeric_limits<float>::infinity()),"invalid trigger values cannot authorize a shot");
    const float states[4][2]={{0,1},{1,0},{1,1},{0,0}};
    for(const auto& triggers:states) {
        std::int32_t ammo[2]={7,7};unsigned starts=0,shots=0,gatedStarts=0,gatedShots=0;
        for(unsigned hand=0;hand<2;++hand) {
            if(TriggerHeld(triggers[hand]))++starts;
            else ++gatedStarts; // No native Start, no ammunition credit/write.
        }
        Check(ammo[0]==7&&ammo[1]==7,"held or gated Start never changes ammunition");
        // A previously queued dual animation can still call both native guns.
        // Only the corresponding held trigger may create its projectile.
        for(unsigned hand=0;hand<2;++hand) {
            if(TriggerHeld(triggers[hand]))++shots;
            else {
                std::int32_t credit=0;
                Check(PreserveRejectedShot(true,true,ammo[hand],credit)==AmmoPreservation::Compensate,
                      "queued unpressed-hand shot preserves its own ammunition");
                ammo[hand]=credit;++gatedShots;
            }
            --ammo[hand]; // Exact native updater's post-FireRound debit.
        }
        Check(shots==starts&&gatedShots==gatedStarts&&starts+gatedStarts==2,
              "independent trigger gates do not create shots in the other hand");
        Check(ammo[0]==7-static_cast<int>(TriggerHeld(triggers[0]))&&
              ammo[1]==7-static_cast<int>(TriggerHeld(triggers[1])),
              "only the physically pressed hand spends ammunition");
    }
    Check(TriggerHeld(1.f)&&!Fresh(1101,1000),"pressed trigger never overrides raw-sample freshness");
}
void TestPublishedAimLifecycle() {
    using NativeWeaponMath::AimAvailable;
    Check(AimAvailable(1050,1000,0x1000,0x1000,0x2000,true,true,true,true),
          "fresh equipped same-player muzzle ray is available to renderer");
    Check(!AimAvailable(1101,1000,0x1000,0x1000,0x2000,true,true,true,true),
          "renderer cannot retain stale weapon ray");
    Check(!AimAvailable(999,1000,0x1000,0x1000,0x2000,true,true,true,true),
          "future-dated weapon ray is unavailable");
    Check(!AimAvailable(1050,1000,0,0x1000,0x2000,true,true,true,true),
          "menu or tracking-owner clear hides both weapon rays");
    Check(!AimAvailable(1050,1000,0x3000,0x1000,0x2000,true,true,true,true),
          "level/player replacement cannot inherit the previous actor's ray");
    Check(!AimAvailable(1050,1000,0x1000,0x1000,0,true,true,true,true),
          "ray without validated weapon identity is unavailable");
    Check(!AimAvailable(1050,1000,0x1000,0x1000,0x2000,false,true,true,true),
          "ownership invalidation hides published ray");
    Check(!AimAvailable(1050,1000,0x1000,0x1000,0x2000,true,false,true,true),
          "lost physical hand tracking hides its ray");
    Check(!AimAvailable(1050,1000,0x1000,0x1000,0x2000,true,true,false,true),
          "unavailable native wrist hides its ray");
    Check(!AimAvailable(1050,1000,0x1000,0x1000,0x2000,true,true,true,false),
          "unequipped native hand cannot keep its old muzzle ray");
}
void TestDirectFireLifecycle() {
    using namespace NativeWeaponMath;
    DirectFireState state;
    auto step=[&](bool input,bool pressed,bool ready=true,bool busy=false,std::uintptr_t item=0x2000) {
        return DirectFireStep(state,0x1000,item,input,pressed,ready,busy);
    };
    Check(!step(true,true).start&&!state.armed,"held trigger on first direct-frame does not shoot");
    Check(!step(true,false).start&&state.armed,"fresh neutral arms direct firearm");
    Check(step(true,true).start&&state.running,"physical trigger edge directly starts native gun");
    bool repeated=false;
    for(unsigned frame=0;frame<20;++frame)repeated=repeated||step(true,true).start;
    Check(!repeated,"held trigger never restarts semiautomatic native burst each update");
    auto plan=step(true,false);
    Check(plan.stopPlayer==0x1000&&plan.stopWeapon==0x2000&&!state.running&&state.armed,
          "physical release stops the exact old native firearm");
    Check(step(true,true).start,"next physical press can fire the same gun again");
    plan=step(false,true);
    Check(plan.stopWeapon==0x2000&&!state.armed&&!state.running,"focus/menu/tracking loss immediately stops and disarms");
    Check(!step(true,true).start&&!state.armed,"returning while trigger held cannot fire automatically");
    step(true,false);
    Check(step(true,true).start,"neutral after focus return restores reliable next press");
    plan=step(true,true,true,true);
    Check(plan.stopWeapon==0x2000&&!state.armed,"reload/scripted ownership stops active controller burst");
    Check(!step(true,true).start,"reload completion cannot fire a still-held trigger");
    step(true,false);step(true,true);
    plan=step(true,true,true,false,0x3000);
    Check(plan.stopWeapon==0x2000&&!plan.start&&state.weapon==0x3000&&!state.armed,
          "weapon switch stops old identity and cannot inherit its trigger press");
    step(true,false,true,false,0x3000);
    Check(step(true,true,true,false,0x3000).start,"new firearm starts after its own neutral and physical press");
    step(true,false,true,false,0x3000);
    Check(!step(true,true,false,false,0x3000).start&&state.armed&&!state.running,
          "valid physical press waits for native wrist without consuming its edge");
    Check(step(true,true,true,false,0x3000).start,"pending press starts when corresponding wrist becomes ready");
    plan=step(true,true,true,false,0);
    Check(plan.stopWeapon==0x3000&&!state.running&&!state.armed,"unequip stops old controller-owned firearm");
    DirectFireState dual[2];
    for(unsigned hand=0;hand<2;++hand)DirectFireStep(dual[hand],0x1000,0x2000+hand,true,false,true,false);
    auto right=DirectFireStep(dual[1],0x1000,0x2001,true,true,true,false);
    auto left=DirectFireStep(dual[0],0x1000,0x2000,true,false,true,false);
    Check(right.start&&!left.start,"right physical trigger starts only right gun");
    left=DirectFireStep(dual[0],0x1000,0x2000,true,true,true,false);
    right=DirectFireStep(dual[1],0x1000,0x2001,true,true,true,false);
    Check(left.start&&!right.start&&dual[0].running&&dual[1].running,
          "left trigger starts while right remains held without any shared mouse edge");
    right=DirectFireStep(dual[1],0x1000,0x2001,true,false,true,false);
    left=DirectFireStep(dual[0],0x1000,0x2000,true,true,true,false);
    Check(right.stopWeapon==0x2001&&!left.stopWeapon&&dual[0].running,
          "releasing right cannot stop left native burst");
    Check(SuppressGlobalFireStop(true,true,true,false,true,true),"only common mouse-release stop is suppressed during owned physical hold");
    Check(!SuppressGlobalFireStop(false,true,true,false,true,true),"scripted native Stop always retains precedence");
    Check(!SuppressGlobalFireStop(true,true,true,true,true,true),"reload Stop cannot be suppressed");
    Check(!SuppressGlobalFireStop(true,true,true,false,false,true),"tracking loss cannot keep suppressing native Stop");
    Check(!SuppressGlobalFireStop(true,true,false,false,true,true),"menu Stop cannot be suppressed");
    Check(!SuppressGlobalFireStop(true,true,true,false,true,false),"physical release cannot suppress native Stop");
}
}
int main(){TestDyingReloadGate();TestMuzzle();TestOpiumPipeGrip();TestStunGunGrip();TestFlowerBoxGrip();TestRay();TestClass();TestAge();TestHandSelection();TestEquippedHardballerFixture();TestRendererAttachment();TestLeftSocket();TestShotDiagnostics();TestDurableTraceQueue();TestCancelledShotAmmo();TestIndependentTriggerGates();TestPublishedAimLifecycle();TestDirectFireLifecycle();std::printf("%u native weapon checks, %u failures\n",checks,failures);return failures?1:0;}

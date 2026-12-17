#include "game/character/native_rig_fingers.hpp"
#include <array>
#include <cstdlib>
#include <limits>
using namespace NativeCameraMath;
using NativeRigMath::Bone;
namespace {
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Near(Vec3 a,Vec3 b){return std::sqrt(Dot(Subtract(a,b),Subtract(a,b)))<.003f;}
struct Fixture {
    static constexpr unsigned count=72;
    std::array<Bone,count> bones;
    std::array<NativeRigFingers::Definition,count> definitions{};
    std::array<std::uint8_t,0x60> lookup;
    Fixture(unsigned side) {
        lookup.fill(0xff);
        const Basis identity{{0,0,1},{0,1,0},{1,0,0}};
        for(auto& bone:bones)bone={identity,{0,0,0}};
        const unsigned wrist=side?48:29,firstId=side?0x1F:0x2E;
        lookup[side?0x15:0x11]=static_cast<std::uint8_t>(wrist);
        std::snprintf(definitions[wrist].name,20,"%s_HAND",side?"RIGHT":"LEFT");
        bones[wrist].position={12,110,-30};
        // Actual captured native thumb/index/middle/ring/pinky base points,
        // in centimetres from wrist, rather than a palm centred on its joint.
        const Vec3 bases[5]={{3.51985f,-3.21264f,1.34241f},{10.10844f,-2.98941f,-.31973f},
            {10.45223f,-.55901f,-.08448f},{9.85419f,2.04418f,.10594f},{8.99283f,3.78887f,.42474f}};
        for(unsigned finger=0;finger<5;++finger)for(unsigned segment=0;segment<3;++segment) {
            const unsigned index=wrist+1+finger*3+segment;
            lookup[firstId+finger*3+segment]=static_cast<std::uint8_t>(index);
            definitions[index].parent=segment?index-1:wrist;
            std::snprintf(definitions[index].name,20,"%s_FINGER_%u%s",side?"RIGHT":"LEFT",finger,segment==0?"":segment==1?"_1":"_2");
            Vec3 point=bases[finger];if(side)point.y=-point.y;
            point=Add(point,{3.f*segment,0,float(segment)});
            bones[index].position=Add(bones[wrist].position,point);
        }
    }
};
}
int main() {
    const Quat q{.18257418f,.36514836f,-.18257418f,.89442719f};
    const CameraPose root{{Rotate(q,{0,0,1}),Rotate(q,{0,1,0}),Rotate(q,{1,0,0})},{6500,40,-8000}};
    CameraPose output[5][3];
    for(unsigned side=0;side<2;++side) {
        Fixture fixture(side);const unsigned wrist=side?48:29;
        Check(NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),72,wrist,side,output),"all named native finger chains captured");
        for(unsigned finger=0;finger<5;++finger)for(unsigned segment=0;segment<3;++segment) {
            const unsigned index=wrist+1+finger*3+segment;
            const auto local=NativeRigMath::ToModel(root,output[finger][segment]);
            Check(Near(local.position,fixture.bones[index].position),"world pose preserves exact native finger geometry through rotated actor root");
            Check(Near(local.basis.right,fixture.bones[index].basis.right),"distal finger axis is preserved for fingertip continuation");
        }
        const auto wristWorld=NativeRigMath::ToWorld(root,fixture.bones[wrist]);
        const Vec3 knuckle=NativeRigMath::Inverse(wristWorld.basis,Subtract(output[1][0].position,wristWorld.position));
        Check(std::fabs(knuckle.x-10.10844f)<.003f,"native index base remains ten centimetres ahead of wrist, not four");
        auto wrapped=fixture.bones;
        std::array<std::uint32_t,Fixture::count> parents{};
        for(unsigned i=0;i<Fixture::count;++i)parents[i]=fixture.definitions[i].parent;
        const auto magazine=PhysicalReload::DefaultShape(PhysicalReload::Prop::BoxMagazine);
        Check(NativeRigFingers::WrapMagazine(wrapped.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
            Fixture::count,wrist,side,100.f,magazine,1.f),"verified native chains wrap around a box magazine in either hand");
        for(unsigned finger=0;finger<5;++finger){
            const auto base=wrist+1+finger*3;
            Check(Near(wrapped[base].position,fixture.bones[base].position),"wrap preserves each native knuckle pivot");
            for(unsigned segment=0;segment<2;++segment){
                const auto index=base+segment;
                const auto length=[&](const auto& bones){return NativeArmMath::Length(Subtract(bones[index+1].position,bones[index].position));};
                Check(std::abs(length(wrapped)-length(fixture.bones))<.001f,"wrap rotates without stretching native phalanges");
            }
            Check(wrapped[base+2].position.z>fixture.bones[base+2].position.z,"distal joint closes toward the carried mesh");
        }
        for(const auto box:{NativeHandGeometry::AmmoBox{{.0452f,.0177f,.02825f}},
                            NativeHandGeometry::AmmoBox{{.09667f,.010865f,.02143f}}}){
            const auto mount=NativeHandGeometry::AmmoMount(box,100.f);
            Check(ValidatePose(mount)&&std::abs(mount.position.z-100.f*box.extent.y-2.4f)<.001f,
                  "the wide SMG pack and .45 carton rest on their thin axis clear of the palm");
            auto held=fixture.bones;
            Check(NativeRigFingers::WrapAmmo(held.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
                Fixture::count,wrist,side,100.f,box),"stock cartons use the ammo grip with native finger lengths");
            const auto world=NativeRigMath::ToWorld(root,held[wrist]);
            CameraPose fingers[5][3];
            NativeHandGeometry::Shape shape;
            Check(NativeRigFingers::Capture(root,held.data(),fixture.definitions.data(),fixture.lookup.data(),Fixture::count,wrist,side,fingers)&&
                  NativeHandGeometry::FromNative(side,world,fingers,100.f,shape),"the ammo hold uses the same joints as the visible glove");
            const auto centre=NativeHandGeometry::AmmoCentre(box);
            for(const auto& finger:shape.finger)for(unsigned seg=0;seg<3;++seg)for(unsigned i=0;i<=12;++i){
                const auto point=Subtract(PhysicalReload::Blend(finger.joint[seg],finger.joint[seg+1],i/12.f),centre);
                const Vec3 gap{std::max(0.f,std::abs(point.x)-box.extent.x),std::max(0.f,std::abs(point.y)-box.extent.z),
                    std::max(0.f,std::abs(point.z)-box.extent.y)};
                Check(NativeArmMath::Length(gap)>=.75f*finger.radius,
                      "the centerline stays outside the carton with room for glove padding");
            }
        }
        Check(NativeRigFingers::PoseFreeHand(wrapped.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
            Fixture::count,wrist,side,0.f,0.f),"a free hand reopens from an already curled native pose");
        const auto open=wrapped;
        Check(NativeRigFingers::PoseFreeHand(wrapped.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
            Fixture::count,wrist,side,1.f,0.f),"grip closes the free hand");
        const auto index=wrist+1+3, middle=wrist+1+6;
        for(unsigned segment=0;segment<3;++segment)
            Check(Near(open[index+segment].position,wrapped[index+segment].position)&&
                  Near(open[index+segment].basis.right,wrapped[index+segment].basis.right),
                  "grip retains the relaxed index while the other fingers close");
        auto halfPress=fixture.bones,fullPress=fixture.bones;
        Check(NativeRigFingers::PoseTrigger(halfPress.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
            Fixture::count,wrist,side,.5f)&&NativeRigFingers::PoseTrigger(fullPress.data(),parents.data(),fixture.definitions.data(),
            fixture.lookup.data(),Fixture::count,wrist,side,1.f),"an authored gun grip accepts analog trigger flexion in either hand");
        Check(fullPress[index+2].position.z>halfPress[index+2].position.z&&
              halfPress[index+2].position.z>fixture.bones[index+2].position.z&&
              Near(fullPress[index].position,fixture.bones[index].position)&&
              Near(fullPress[middle+2].position,fixture.bones[middle+2].position),
              "only the index curls and its pivot and the other fingers keep the authored grip");
        Check(open[middle+2].position.x>wrapped[middle+2].position.x+4.f&&
              Near(open[middle].position,wrapped[middle].position),"closing the hand retains knuckle placement");
        Check(NativeRigFingers::PoseFreeHand(wrapped.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
            Fixture::count,wrist,side,0.f,1.f)&&Near(open[middle+2].position,wrapped[middle+2].position)&&
            !Near(open[index+2].position,wrapped[index+2].position),"only the index finger reacts to an isolated trigger input");
        Check(NativeRigFingers::PoseFreeHand(wrapped.data(),parents.data(),fixture.definitions.data(),fixture.lookup.data(),
            Fixture::count,wrist,side,0.f,0.f)&&Near(open[index+2].position,wrapped[index+2].position),
            "releasing the controls returns to the same open pose");
        const auto before=output[0][0];
        fixture.definitions[wrist+2].parent=wrist;
        Check(!NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),72,wrist,side,output)&&Near(before.position,output[0][0].position),"wrong finger parent rejects atomically");
        fixture=Fixture(side);fixture.definitions[wrist+1].name[0]='X';
        Check(!NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),72,wrist,side,output),"lookup ID alone cannot authorize another bone name");
        fixture=Fixture(side);fixture.definitions[wrist].name[0]='X';
        Check(!NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),72,wrist,side,output),"non-hand primitive cannot masquerade as wrist");
        fixture=Fixture(side);fixture.lookup[side?0x1F:0x2E]=0xff;
        Check(!NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),72,wrist,side,output),"missing finger lookup rejected");
        fixture=Fixture(side);fixture.bones[wrist+15].position.x=std::numeric_limits<float>::quiet_NaN();
        for(auto& finger:output)for(auto& joint:finger)joint.position={-100,-200,-300};
        CameraPose sentinel[5][3];std::memcpy(sentinel,output,sizeof(output));
        Check(!NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),72,wrist,side,output)&&!std::memcmp(sentinel,output,sizeof(output)),"invalid final digit cannot partially publish other fingers");
        fixture=Fixture(side);
        Check(!NativeRigFingers::Capture(root,fixture.bones.data(),fixture.definitions.data(),fixture.lookup.data(),wrist+15,wrist,side,output),"last finger count boundary checked before reading pose");
    }
    std::printf("Native finger publication: %u checks passed.\n",checks);
}

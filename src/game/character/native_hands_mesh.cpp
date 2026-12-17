#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d8.h>
#include "native_hands_mesh.hpp"
#include "native_hands.hpp"
#include "native_rig.hpp"
#include "game/weapons/native_weapon.hpp"
#include "game/weapons/native_reload.hpp"
#include "native_hand_geometry.hpp"
#include "game/weapons/native_shotgun_shell.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using namespace NativeCameraMath;
struct Vertex {float x,y,z;DWORD color;};
struct ShellVertex {Vec3 point; DWORD color; float u,v;};
enum AmmoTexture : unsigned { Shotgun, Centerfire, MagnumSlug, MicroUzi, AmmoTextureCount };
IDirect3DTexture8* shellTextures[AmmoTextureCount]{};
IDirect3DDevice8* shellDevice=nullptr;

void ClearShellTexture(){
    for(auto*& texture:shellTextures){if(texture)texture->Release();texture=nullptr;}
    shellDevice=nullptr;
}
bool BindShellTexture(IDirect3DDevice8* device,unsigned kind,const unsigned char* source){
    if(shellDevice!=device)ClearShellTexture();
    auto*& shellTexture=shellTextures[kind];
    if(!shellTexture){
        const bool dxt5=kind==MagnumSlug;
        const unsigned width=kind==MicroUzi?NativeShotgunShell::UziClip::Width:dxt5?64:32;
        const unsigned height=kind==MicroUzi?NativeShotgunShell::UziClip::Height:dxt5?128:32;
        if(FAILED(device->CreateTexture(width,height,1,0,D3DFMT_X8R8G8B8,D3DPOOL_MANAGED,&shellTexture)))return false;
        D3DLOCKED_RECT locked{};
        if(FAILED(shellTexture->LockRect(0,&locked,nullptr,0))){ClearShellTexture();return false;}
        const auto pixels=NativeShotgunShell::OpaqueTexture(source,width,height,dxt5);
        for(unsigned row=0;row<height;++row)
            std::memcpy(static_cast<unsigned char*>(locked.pBits)+row*locked.Pitch,pixels.data()+row*width,width*sizeof(pixels[0]));
        if(FAILED(shellTexture->UnlockRect(0))){ClearShellTexture();return false;}
        shellDevice=device;
    }
    return SUCCEEDED(device->SetTexture(0,shellTexture));
}
struct RenderScope {
    IDirect3DDevice8* device;
    IDirect3DSurface8* target=nullptr,*depth=nullptr,*backbuffer=nullptr;
    D3DVIEWPORT8 viewport{};
    DWORD state=0;
    bool saved=false,rebound=false,ownScene=false;
    bool Restore() {
        if(!saved)return true;
        bool okay=SUCCEEDED(device->ApplyStateBlock(state));
        // Render targets/depth surfaces are not part of a D3D8 state block.
        if(rebound&&FAILED(device->SetRenderTarget(target,depth)))okay=false;
        // SetRenderTarget can itself reset the viewport, so restore it last.
        if(FAILED(device->SetViewport(&viewport)))okay=false;
        if(FAILED(device->DeleteStateBlock(state)))okay=false;
        if(ownScene&&FAILED(device->EndScene()))okay=false;
        saved=false;return okay;
    }
    ~RenderScope() {
        Restore();
        if(target)target->Release();if(depth)depth->Release();if(backbuffer)backbuffer->Release();
    }
};
std::atomic<std::uint64_t> frames{0},handCount{0},failures{0},noDepth{0},rayCount{0};
std::atomic<std::uint64_t> nativeFingerHands{0},fallbackHands{0};
constexpr float pi=3.14159265358979323846f;
struct Builder {
    const CameraPose& eye;
    const CameraPose& wrist;
    float units;
    std::vector<Vertex>& vertices;
    Vec3 CameraPoint(Vec3 local) const {
        const Vec3 world=Add(wrist.position,Scale(Add(Add(Scale(wrist.basis.right,local.x),
             Scale(wrist.basis.up,local.y)),Scale(wrist.basis.forward,local.z)),units));
        const Vec3 relative=Subtract(world,eye.position);
        return {Dot(relative,eye.basis.right),Dot(relative,eye.basis.up),Dot(relative,eye.basis.forward)};
    }
    Vec3 HandPoint(Vec3 world) const {
        const Vec3 relative=Scale(Subtract(world,wrist.position),1.f/units);
        return {Dot(relative,wrist.basis.right),Dot(relative,wrist.basis.up),Dot(relative,wrist.basis.forward)};
    }
    void Triangle(Vec3 a,Vec3 b,Vec3 c,DWORD color) {
        // Simple directional shading gives glove/finger volume without
        // touching the game's lights or materials.
        const Vec3 normal=Cross(Subtract(b,a),Subtract(c,a));
        const float length=std::sqrt(Dot(normal,normal));
        float shade=.72f;
        if(length>1e-9f)shade=.55f+.45f*std::fabs(Dot(Scale(normal,1.f/length),{.3f,.65f,.7f}));
        const auto channel=[&](int shift){return static_cast<DWORD>(((color>>shift)&255)*shade);};
        const DWORD shaded=0xff000000|(channel(16)<<16)|(channel(8)<<8)|channel(0);
        for(Vec3 local:{a,b,c}){const auto point=CameraPoint(local);vertices.push_back({point.x,point.y,point.z,shaded});}
    }
    void Ring(float x,float yRadius,float zRadius,float nextX,float nextY,float nextZ,DWORD color) {
        constexpr unsigned sides=12;
        for(unsigned i=0;i<sides;++i) {
            const float a=2*pi*i/sides,b=2*pi*(i+1)/sides;
            const Vec3 p0{x,std::cos(a)*yRadius,std::sin(a)*zRadius};
            const Vec3 p1{x,std::cos(b)*yRadius,std::sin(b)*zRadius};
            const Vec3 q0{nextX,std::cos(a)*nextY,std::sin(a)*nextZ};
            const Vec3 q1{nextX,std::cos(b)*nextY,std::sin(b)*nextZ};
            Triangle(p0,p1,q0,color);Triangle(p1,q1,q0,color);
        }
    }
    void Capsule(Vec3 from,Vec3 to,float radius,DWORD color) {
        Vec3 axis=Subtract(to,from);const float length=std::sqrt(Dot(axis,axis));
        if(length<.001f)return;
        axis=Scale(axis,1.f/length);
        Vec3 side=Cross(axis,std::fabs(axis.z)<.8f?Vec3{0,0,1}:Vec3{0,1,0});
        side=Scale(side,1.f/std::sqrt(Dot(side,side)));const Vec3 up=Cross(axis,side);
        constexpr unsigned sides=8,rings=6;
        Vec3 previous[sides]{};
        for(unsigned ring=0;ring<rings;++ring) {
            // Rounded caps and a straight centre, rather than screen discs.
            const float t=ring/static_cast<float>(rings-1);
            const float axial=t*length;
            const float cap=ring==0||ring==rings-1?.1f:(ring==1||ring==rings-2?.85f:1.f);
            Vec3 current[sides];
            for(unsigned i=0;i<sides;++i) {
                const float angle=2*pi*i/sides;
                current[i]=Add(Add(from,Scale(axis,axial)),Add(Scale(side,std::cos(angle)*radius*cap),Scale(up,std::sin(angle)*radius*cap)));
            }
            if(ring)for(unsigned i=0;i<sides;++i) {
                const unsigned j=(i+1)%sides;
                Triangle(previous[i],previous[j],current[i],color);
                Triangle(previous[j],current[j],current[i],color);
            }
            std::memcpy(previous,current,sizeof(previous));
        }
    }
    void Finger(const NativeHandGeometry::Finger& finger,DWORD color) {
        // A single skin passes through the native joint centres. Separate
        // capped phalanges/spheres leave bead-shaped joints when curled.
        constexpr unsigned steps=3,rings=3*steps+3,sides=12;
        const auto unit=[](Vec3 value,Vec3 fallback) {
            const float length=std::sqrt(Dot(value,value));
            return length>1e-6f?Scale(value,1.f/length):fallback;
        };
        Vec3 direction[3];float length[3];
        for(unsigned i=0;i<3;++i) {
            const auto segment=Subtract(finger.joint[i+1],finger.joint[i]);
            length[i]=std::sqrt(Dot(segment,segment));direction[i]=unit(segment,{1,0,0});
        }
        const Vec3 slope[4]={Scale(direction[0],length[0]),
            Scale(unit(Add(direction[0],direction[1]),direction[1]),std::min(length[0],length[1])*.8f),
            Scale(unit(Add(direction[1],direction[2]),direction[2]),std::min(length[1],length[2])*.8f),
            Scale(direction[2],length[2])};
        const float radius=finger.radius;
        Vec3 centre[rings],tangent[rings];float widths[rings];
        centre[0]=Subtract(finger.joint[0],Scale(direction[0],radius*.55f));tangent[0]=direction[0];widths[0]=.95f;
        constexpr float jointWidth[4]={1.f,.94f,.8f,.65f};
        unsigned ringIndex=1;
        for(unsigned segment=0;segment<3;++segment)for(unsigned sample=0;sample<steps;++sample) {
            const float t=sample/static_cast<float>(steps),t2=t*t,t3=t2*t;
            const auto a=finger.joint[segment],b=finger.joint[segment+1],m=slope[segment],n=slope[segment+1];
            // Cubic interpolation passes through every native joint while
            // rounding the skin between them, rather than using hard mitres.
            centre[ringIndex]=Add(Add(Scale(a,2*t3-3*t2+1),Scale(m,t3-2*t2+t)),
                                  Add(Scale(b,-2*t3+3*t2),Scale(n,t3-t2)));
            tangent[ringIndex]=unit(Add(Add(Scale(a,6*t2-6*t),Scale(m,3*t2-4*t+1)),
                                       Add(Scale(b,-6*t2+6*t),Scale(n,3*t2-2*t))),direction[segment]);
            widths[ringIndex++]=jointWidth[segment]*(1-t)+jointWidth[segment+1]*t;
        }
        centre[ringIndex]=finger.joint[3];tangent[ringIndex]=direction[2];widths[ringIndex++]=.65f;
        centre[ringIndex]=Add(finger.joint[3],Scale(direction[2],radius*.3f));
        tangent[ringIndex]=direction[2];widths[ringIndex]=.4f;
        Vec3 surface[rings][sides];
        Vec3 side=unit(Cross(tangent[0],std::fabs(tangent[0].z)<.8f?Vec3{0,0,1}:Vec3{0,1,0}),{0,1,0});
        for(unsigned ring=0;ring<rings;++ring) {
            // Project the previous side into the new cross-section. This
            // transports its orientation through bends without sudden rolls.
            const Vec3 projected=Subtract(side,Scale(tangent[ring],Dot(side,tangent[ring])));
            side=unit(projected,unit(Cross(tangent[ring],std::fabs(tangent[ring].z)<.8f?Vec3{0,0,1}:Vec3{0,1,0}),{0,1,0}));
            const Vec3 up=Cross(tangent[ring],side);
            for(unsigned i=0;i<sides;++i) {
                const float angle=2*pi*i/sides;
                surface[ring][i]=Add(centre[ring],Scale(Add(Scale(side,std::cos(angle)),Scale(up,std::sin(angle))),radius*widths[ring]));
            }
        }
        for(unsigned ring=0;ring+1<rings;++ring)for(unsigned i=0;i<sides;++i) {
            const unsigned j=(i+1)%sides;
            Triangle(surface[ring][i],surface[ring][j],surface[ring+1][i],color);
            Triangle(surface[ring][j],surface[ring+1][j],surface[ring+1][i],color);
        }
        const Vec3 tip=Add(finger.joint[3],Scale(direction[2],radius*.65f));
        for(unsigned i=0;i<sides;++i)Triangle(surface[rings-1][i],surface[rings-1][(i+1)%sides],tip,color);
    }
    bool Hand(unsigned hand,float grip,float trigger,const NativeRig::ArmPose* native,
              const NativeReload::MagazineHand& magazine,bool& usedNative) {
        NativeHandGeometry::Shape shape;
        const bool actual=native&&native->holding&&native->fingersValid&&
            NativeHandGeometry::FromNative(hand,wrist,native->fingers,units,shape);
        if(!actual){
            const bool built=magazine.curl>0.f?NativeHandGeometry::WrapMagazine(hand,magazine.shape,magazine.curl,shape,magazine.pinch):
                NativeHandGeometry::Fallback(hand,grip,trigger,shape);
            if(!built)return false;
        }
        usedNative=actual;
        const DWORD glove=0xff686868,cuff=0xff293139;
        Ring(-.04f,.027f,.015f,-.012f,.025f,.013f,cuff);
        for(unsigned ring=0;ring+1<NativeHandGeometry::PalmRings;++ring)
            for(unsigned i=0;i<NativeHandGeometry::RingSides;++i) {
                const unsigned j=(i+1)%NativeHandGeometry::RingSides;
                Triangle(shape.palm[ring][i],shape.palm[ring][j],shape.palm[ring+1][i],glove);
                Triangle(shape.palm[ring][j],shape.palm[ring+1][j],shape.palm[ring+1][i],glove);
            }
        for(unsigned i=0;i<NativeHandGeometry::RingSides;++i)
            Triangle(shape.palmFront,shape.palm[NativeHandGeometry::PalmRings-1][i],
                     shape.palm[NativeHandGeometry::PalmRings-1][(i+1)%NativeHandGeometry::RingSides],glove);
        for(const auto& finger:shape.finger)Finger(finger,glove);
        return true;
    }
    void Arm(Vec3 shoulder,Vec3 elbow) {
        // Use the same solved native joints as the skin palette and shadow.
        // Sleeves extend continuously from the shoulder through the elbow
        // into the glove cuff; they never interpolate directly from the head.
        const Vec3 localShoulder=HandPoint(shoulder),localElbow=HandPoint(elbow);
        Capsule(localShoulder,localElbow,.045f,0xff293139);
        Capsule(localElbow,{0,0,0},.035f,0xff333d46);
    }
    void Box(Vec3 low,Vec3 high,DWORD color) {
        const Vec3 corners[]={{low.x,low.y,low.z},{high.x,low.y,low.z},{low.x,high.y,low.z},{high.x,high.y,low.z},
            {low.x,low.y,high.z},{high.x,low.y,high.z},{low.x,high.y,high.z},{high.x,high.y,high.z}};
        constexpr unsigned faces[][4]={{0,2,3,1},{4,5,7,6},{0,1,5,4},{2,6,7,3},{0,4,6,2},{1,3,7,5}};
        for(const auto& q:faces){
            Triangle(corners[q[0]],corners[q[1]],corners[q[2]],color);
            Triangle(corners[q[0]],corners[q[2]],corners[q[3]],color);
        }
    }
    void ReloadPart(const NativeReload::ModelPart& part) {
        using NativeReload::Part;
        using PhysicalReload::Prop;
        constexpr DWORD steel=0xff555b61,dark=0xff343a3e,base=0xff272d32;
        if(part.part!=Part::Ammo){
            switch(part.part){
            case Part::Slide: Box({-.014f,-.008f,-.032f},{.014f,.012f,.043f},steel);break;
            case Part::Bolt: Box({-.012f,-.008f,-.047f},{.012f,.012f,.051f},dark);
                Capsule({0,.004f,-.019f},{.042f,.004f,-.019f},.009f,steel);break;
            case Part::Pump: Box({-.027f,-.016f,-.064f},{.027f,.016f,.064f},base);
                for(int i=-2;i<=2;++i)Box({-.028f,-.017f,i*.023f},{.028f,.017f,i*.023f+.007f},dark);
                break;
            case Part::Cylinder:
                Capsule({0,-.018f,-.041f},{0,-.018f,.007f},.023f,steel);
                Box({-.034f,-.022f,-.033f},{-.011f,.002f,.018f},dark);break;
            case Part::Hinge:
                Capsule({-.015f,0,.012f},{-.015f,0,.104f},.012f,steel);
                Capsule({.015f,0,.012f},{.015f,0,.104f},.012f,steel);break;
            case Part::Cover:
                Box({-.028f,0,-.052f},{.028f,.008f,.077f},steel);
                Box({-.032f,-.007f,-.047f},{.032f,0,.070f},dark);break;
            case Part::Ammo:case Part::UziMagazine:break;
            }
            return;
        }
        switch(part.prop){
        case Prop::PistolMagazine:
            Box({-.011f,-.041f,-.019f},{.011f,.039f,.019f},steel);
            Box({-.014f,-.048f,-.023f},{.014f,-.040f,.023f},base);
            break;
        case Prop::CurvedMagazine:
            Box({-.015f,-.020f,-.032f},{.015f,.056f,.026f},dark);
            Box({-.015f,-.068f,-.023f},{.015f,-.011f,.033f},dark);
            Box({-.016f,-.093f,-.009f},{.016f,-.063f,.041f},steel);
            break;
        case Prop::BoxMagazine:
            Box({-.018f,-.067f,-.035f},{.018f,.046f,.035f},dark);
            Box({-.020f,-.074f,-.038f},{.020f,-.065f,.038f},steel);
            for(int i=-1;i<=1;++i)Box({-.019f,-.052f,i*.019f},{.019f,.029f,i*.019f+.004f},base);
            break;
        case Prop::NarrowMagazine:
            Box({-.012f,-.068f,-.019f},{.012f,.063f,.019f},steel);
            Box({-.015f,-.075f,-.023f},{.015f,-.067f,.023f},base);
            break;
        case Prop::BeltBox:
            Box({-.047f,-.068f,-.050f},{.047f,.035f,.050f},0xff4c4d37);
            Box({-.050f,.028f,-.053f},{.050f,.039f,.053f},dark);
            Box({-.048f,-.052f,-.015f},{.048f,.035f,.013f},0xff69694f);
            break;
        case Prop::Cartridge:
        case Prop::Shell:break;
        }
    }
};
void AppendUziClip(const NativeShotgunShell::UziClip& asset,const Builder& builder,std::vector<ShellVertex>& output){
    const auto vertex=[&](unsigned index){
        const auto& native=asset.vertices[index];
        return ShellVertex{builder.CameraPoint(Scale(native.point,1.f/builder.units)),0xffd0d0d0u,native.u,native.v};
    };
    for(unsigned i=2;i<asset.strip.size();++i){
        const auto a=asset.strip[i-2],b=asset.strip[i-1],c=asset.strip[i];
        if(a==b||a==c||b==c)continue;
        output.push_back(vertex(i%2?b:a));
        output.push_back(vertex(i%2?a:b));
        output.push_back(vertex(c));
    }
}
void AppendShell(const NativeShotgunShell::Asset& asset,const Builder& builder,std::vector<ShellVertex>& output){
    if(!asset.valid)return;
    constexpr float metresPerUnit=.01f;
    const auto vertex=[&](unsigned index){
        const auto& native=asset.vertices[index];
        const auto& axes=builder.wrist.basis;
        const auto normal=Add(Add(Scale(axes.right,native.normal.z),Scale(axes.up,native.normal.y)),
            Scale(axes.forward,-native.normal.x));
        const auto light=static_cast<unsigned>(149.f+85.f*std::clamp(Dot(normal,{-.34f,.88f,.33f}),0.f,1.f));
        const Vec3 point{native.point.z,native.point.y,-native.point.x-3.f};
        return ShellVertex{builder.CameraPoint(Scale(point,metresPerUnit)),0xff000000u|light*0x10101u,native.u,native.v};
    };
    for(unsigned i=2;i<asset.strip.size();++i){
        const auto a=asset.strip[i-2],b=asset.strip[i-1],c=asset.strip[i];
        // Select one of the two disconnected copies of the same shell.
        if(a==b||a==c||b==c||asset.vertices[a].point.z<-1.3f||
           asset.vertices[b].point.z<-1.3f||asset.vertices[c].point.z<-1.3f)continue;
        output.push_back(vertex(i%2?b:a));
        output.push_back(vertex(i%2?a:b));
        output.push_back(vertex(c));
    }
}
void AppendCartridge(const NativeShotgunShell::CartridgeMesh& mesh,NativeReload::CartridgeModel kind,
                     const Builder& builder,std::vector<ShellVertex>& output){
    using NativeReload::CartridgeModel;
    const bool magnum=kind==CartridgeModel::Magnum;
    // Scale the original ejected cartridge meshes for the close-up view.
    const float base=magnum?.75f:kind==CartridgeModel::Pistol?1.50f:.362f;
    const float width=magnum?.0064f:kind==CartridgeModel::Pistol?.0044f:.01f;
    const float length=magnum?.0047f:kind==CartridgeModel::Pistol?.0054f:.01f;
    const auto vertex=[&](unsigned index){
        const auto& native=mesh.vertices[index];
        const auto& axes=builder.wrist.basis;
        const auto normal=Add(Add(Scale(axes.right,native.normal.z),Scale(axes.up,native.normal.y)),
            Scale(axes.forward,-native.normal.x));
        const auto light=static_cast<unsigned>(149.f+85.f*std::clamp(Dot(normal,{-.34f,.88f,.33f}),0.f,1.f));
        const Vec3 point{native.point.z*width,native.point.y*width,(base-native.point.x)*length-.020f};
        return ShellVertex{builder.CameraPoint(point),0xff000000u|light*0x10101u,native.u,native.v};
    };
    for(unsigned i=2;i<mesh.count;++i){
        const auto a=mesh.strip[i-2],b=mesh.strip[i-1],c=mesh.strip[i];
        if(a==b||a==c||b==c)continue;
        output.push_back(vertex(i%2?b:a));
        output.push_back(vertex(i%2?a:b));
        output.push_back(vertex(c));
    }
}
void AppendSlug(const NativeShotgunShell::SlugAsset& asset,const Builder& builder,std::vector<ShellVertex>& output){
    if(!asset.valid)return;
    const auto vertex=[&](unsigned index){
        const auto& native=asset.vertices[index];
        const auto& axes=builder.wrist.basis;
        const auto normal=Add(Add(Scale(axes.right,-native.normal.x),Scale(axes.up,native.normal.y)),
            Scale(axes.forward,-native.normal.z));
        const auto light=static_cast<unsigned>(149.f+85.f*std::clamp(Dot(normal,{-.34f,.88f,.33f}),0.f,1.f));
        const Vec3 point{(-1.466f-native.point.x)*.01f,(native.point.y-.480f)*.01f,
            (2.78f-native.point.z)*.01f-.020f};
        return ShellVertex{builder.CameraPoint(point),0xff000000u|light*0x10101u,native.u,native.v};
    };
    for(unsigned i=2;i<asset.strip.size();++i){
        const auto a=asset.strip[i-2],b=asset.strip[i-1],c=asset.strip[i];
        if(a==b||a==c||b==c||a>=asset.vertices.size()||b>=asset.vertices.size()||c>=asset.vertices.size())continue;
        output.push_back(vertex(i%2?b:a));
        output.push_back(vertex(i%2?a:b));
        output.push_back(vertex(c));
    }
}
} // namespace

namespace NativeHandsMesh {
bool Draw(IDirect3DDevice8* device,const CameraPose& eye,const float projection[16],float unitsPerMetre,bool aimRays,float aimRayLengthMetres,bool drawHands,
          bool crosshairs,float crosshairDistanceMetres,IDirect3DSurface8* sceneDepth) {
    (void)crosshairDistanceMetres; // NativeAimUI owns the original atlas reticles.
    if(!device||!projection||!ValidatePose(eye)||!std::isfinite(unitsPerMetre)||unitsPerMetre<=0)return false;
    if(std::fabs(projection[11]-1.f)>.001f||std::fabs(projection[15])>.001f)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return false;
    NativeHands::VisualTargets tracked;
    const bool trackedValid=NativeHands::GetVisualTargets(tracked);
    NativeRig::VisualFrame rig;
    const bool rigValid=trackedValid&&NativeRig::VisualSnapshot(rig)&&rig.player==tracked.player;
    NativeWeapon::AimFrame aim;
    const bool aimValid=aimRays&&!crosshairs&&NativeWeapon::SnapshotTargets(aim);
    std::vector<Vertex> vertices;vertices.reserve(6000);
    unsigned count=0,rays=0,nativeCount=0,fallbackCount=0;
    for(int hand=0;hand<2;++hand)if(drawHands&&trackedValid&&tracked.active[hand]&&ValidatePose(tracked.pose[hand])) {
        const bool attached=rigValid&&rig.arm[hand].active&&ValidatePose(rig.arm[hand].wrist);
        const auto magazine=NativeReload::SupportGrip(tracked.player,hand);
        const auto& pose=attached?rig.arm[hand].wrist:magazine.guided?magazine.wrist:tracked.pose[hand];
        Builder builder{eye,pose,unitsPerMetre,vertices};
        if(drawHands&&attached)builder.Arm(rig.arm[hand].shoulder,rig.arm[hand].elbow);
        const float grip=attached&&rig.arm[hand].holding?std::max(.9f,tracked.grip[hand]):tracked.grip[hand];
        bool usedNative=false;
        if(drawHands&&builder.Hand(hand,grip,tracked.trigger[hand],attached?&rig.arm[hand]:nullptr,magazine,usedNative)) {
            ++count;if(usedNative)++nativeCount;else ++fallbackCount;
        }
    }
    for(unsigned hand=0;hand<2;++hand)if(aimValid&&aim.hand[hand].active&&
        (!trackedValid||aim.hand[hand].player==tracked.player)) {
        const auto& ray=aim.hand[hand];
        if(aimRays&&!crosshairs&&std::isfinite(aimRayLengthMetres)&&aimRayLengthMetres>.05f) {
            // Actual native muzzle/direction in world space. The scene's
            // depth buffer occludes the beam; this is a direction aid, not
            // a collision-query hit marker or a flat HUD reticle.
            const Vec3 start=Add(ray.muzzle,Scale(ray.direction,.02f*unitsPerMetre));
            const Vec3 end=Add(ray.muzzle,Scale(ray.direction,aimRayLengthMetres*unitsPerMetre));
            Builder builder{eye,eye,unitsPerMetre,vertices};
            builder.Capsule(builder.HandPoint(start),builder.HandPoint(end),.0015f,hand==0?0xff76ff99:0xffff7070);++rays;
        }
    }
    const unsigned char* ammoSource[AmmoTextureCount]{};
    std::vector<ShellVertex> ammoVertices[AmmoTextureCount];
    const auto reload=NativeReload::PhysicalParts();
    for(unsigned index=0;index<reload.count;++index){
        const auto& part=reload.parts[index];
        auto pose=part.pose;
        if(part.wrist>=0&&rigValid&&reload.player==rig.player&&rig.arm[part.wrist].active&&
           ValidatePose(rig.arm[part.wrist].wrist)){
            pose=PhysicalReload::World(rig.arm[part.wrist].wrist,part.wristLocal);
        }
        Builder builder{eye,pose,unitsPerMetre,vertices};
        if(part.part==NativeReload::Part::UziMagazine){
            const auto& stock=NativeShotgunShell::StockUziClip();
            if(stock.valid){
                ammoSource[MicroUzi]=stock.texture.data();
                AppendUziClip(stock,builder,ammoVertices[MicroUzi]);
            }
        }else if(part.part==NativeReload::Part::Ammo&&part.prop==PhysicalReload::Prop::Shell){
            const auto& stock=NativeShotgunShell::Stock();
            ammoSource[Shotgun]=stock.texture.data();
            AppendShell(stock,builder,ammoVertices[Shotgun]);
        }else if(part.part==NativeReload::Part::Ammo&&part.prop==PhysicalReload::Prop::Cartridge){
            if(part.cartridge==NativeReload::CartridgeModel::Slug){
                const auto& stock=NativeShotgunShell::StockSlug();
                ammoSource[MagnumSlug]=stock.texture.data();
                AppendSlug(stock,builder,ammoVertices[MagnumSlug]);
            }else if(const auto& stock=NativeShotgunShell::StockCartridges();stock.valid){
                ammoSource[Centerfire]=stock.texture.data();
                AppendCartridge(stock.meshes[static_cast<unsigned>(part.cartridge)],part.cartridge,builder,ammoVertices[Centerfire]);
            }
        }else builder.ReloadPart(part);
    }
    if(vertices.empty()&&std::all_of(std::begin(ammoVertices),std::end(ammoVertices),
        [](const auto& batch){return batch.empty();}))return false;
    RenderScope scope{device};
    device->GetDepthStencilSurface(&scope.depth);
    auto* occlusion=sceneDepth?sceneDepth:scope.depth;
    if(!occlusion){++noDepth;return false;}
    if(FAILED(device->GetRenderTarget(&scope.target))||!scope.target||
       FAILED(device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&scope.backbuffer))||!scope.backbuffer) {++failures;return false;}
    D3DSURFACE_DESC targetDescription{},depthDescription{};
    if(FAILED(scope.backbuffer->GetDesc(&targetDescription))||
       FAILED(device->GetViewport(&scope.viewport))||!targetDescription.Width||!targetDescription.Height){++failures;return false;}
    const bool compatibleDepth=SUCCEEDED(occlusion->GetDesc(&depthDescription))&&
        targetDescription.Width==depthDescription.Width&&targetDescription.Height==depthDescription.Height&&
        targetDescription.MultiSampleType==depthDescription.MultiSampleType;
    if(!compatibleDepth){++noDepth;return false;}
    if(FAILED(device->CreateStateBlock(D3DSBT_ALL,&scope.state))){++failures;return false;}
    scope.saved=true;scope.ownScene=SUCCEEDED(device->BeginScene());
    if(scope.target!=scope.backbuffer||scope.depth!=occlusion) {
        scope.rebound=true;
        if(FAILED(device->SetRenderTarget(scope.backbuffer,occlusion))){++failures;return false;}
    }
    const D3DVIEWPORT8 fullViewport{0,0,targetDescription.Width,targetDescription.Height,0.f,1.f};
    device->SetViewport(&fullViewport);
    D3DMATRIX identity{};identity._11=identity._22=identity._33=identity._44=1.f;
    D3DMATRIX proj;std::memcpy(&proj,projection,sizeof(proj));
    device->SetTransform(D3DTS_WORLD,&identity);device->SetTransform(D3DTS_VIEW,&identity);device->SetTransform(D3DTS_PROJECTION,&proj);
    device->SetVertexShader(D3DFVF_XYZ|D3DFVF_DIFFUSE);device->SetPixelShader(0);
    device->SetTexture(0,nullptr);device->SetTexture(1,nullptr);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
    device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_DISABLE);
    device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
    device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_FOGENABLE,FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE);
    // Props and any fallback hand mesh share the game's depth and can
    // occlude each other regardless of their triangle submission order.
    device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_STENCILENABLE,FALSE);device->SetRenderState(D3DRS_SPECULARENABLE,FALSE);
    device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);device->SetRenderState(D3DRS_CLIPPING,TRUE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE,0xf);
    device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE);device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE);
    device->SetRenderState(D3DRS_CLIPPLANEENABLE,0);device->SetRenderState(D3DRS_ZBIAS,0);
    HRESULT result=S_OK;
    if(!vertices.empty())result=device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,static_cast<UINT>(vertices.size()/3),vertices.data(),sizeof(Vertex));
    for(unsigned kind=0;kind<AmmoTextureCount&&SUCCEEDED(result);++kind){
        const auto& shells=ammoVertices[kind];
        if(shells.empty()||!BindShellTexture(device,kind,ammoSource[kind]))continue;
        device->SetVertexShader(D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX1);
        device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
        device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
        device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
        device->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0);
        device->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE);
        device->SetTextureStageState(0,D3DTSS_MINFILTER,D3DTEXF_LINEAR);
        device->SetTextureStageState(0,D3DTSS_MAGFILTER,D3DTEXF_LINEAR);
        if(kind==MicroUzi){
            device->SetTextureStageState(0,D3DTSS_ADDRESSU,D3DTADDRESS_WRAP);
            device->SetTextureStageState(0,D3DTSS_ADDRESSV,D3DTADDRESS_WRAP);
        }
        result=device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,static_cast<UINT>(shells.size()/3),shells.data(),sizeof(ShellVertex));
    }
    const bool restored=scope.Restore();
    if(FAILED(result)||!restored){++failures;return false;}
    ++frames;handCount+=count;rayCount+=rays;nativeFingerHands+=nativeCount;fallbackHands+=fallbackCount;return true;
}
bool PrepareStockShell(){return NativeShotgunShell::Stock().valid;}
bool PrepareStockCartridges(){
    const auto& cartridges=NativeShotgunShell::StockCartridges();
    const auto& slug=NativeShotgunShell::StockSlug();
    return cartridges.valid&&slug.valid;
}
void Reset(){ClearShellTexture();}
Stats Snapshot(){return {frames.load(),handCount.load(),failures.load(),noDepth.load(),rayCount.load(),nativeFingerHands.load(),fallbackHands.load(),0};}
} // namespace NativeHandsMesh

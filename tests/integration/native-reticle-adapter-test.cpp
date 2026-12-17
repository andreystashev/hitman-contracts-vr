// Actual production HUD adapter, fake native objects/calls. No game or input.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
namespace Fixture {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID out,SIZE_T n,SIZE_T* got){
    const auto item=memory.find(reinterpret_cast<std::uintptr_t>(at));
    if(item==memory.end()||item->second.size()!=n){if(got)*got=0;return FALSE;}
    std::memcpy(out,item->second.data(),n);if(got)*got=n;return TRUE;
}
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);memory[at]={p,p+sizeof(value)};}
}
#define ReadProcessMemory Fixture::Read
#include "game/hud/native_aim_ui.cpp"
#undef ReadProcessMemory
extern "C" {
void* NativeReticleTransform=nullptr;
// Same registers used by retail5D82DB..832F; preserve caller EBX.
__attribute__((naked)) void __fastcall NativeReticleCentre(NativeCameraMath::Vec3*,const NativeCameraMath::Vec3*,const NativeCameraMath::Basis*){
    __asm__ __volatile__("pushl %ebx\n\tmovl 8(%esp),%ebx\n\tcall *_NativeReticleTransform\n\tpopl %ebx\n\tret $4\n\t");
}
}
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_QueueEnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_ApplyQueued(){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_DisableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
NativeCamera::Frame frame{};NativeWeapon::AimFrame aim{};bool available=true,ready=true,action=false,cinematic=false,scope=false,mainSpace=true,clearFrameInOriginal=false;
unsigned originalRenders=0,clears=0,draws=0;std::uint32_t textures[32]{},blends[32]{};Header* queued[32]{};
int nativeMode=-1;
NativeCameraMath::Vec3 origins[32]{};
constexpr std::uintptr_t Hud=0x1000,Player=0x2000,Buffer=0x3000,Camera=0x4000;
std::uintptr_t __thiscall Resolve(void*,std::uint32_t){return Hud;}
void __thiscall Visibility(void* object,std::uint32_t visible){if(object!=reinterpret_cast<void*>(Hud)||visible)std::abort();++clears;}
void __thiscall Mode(void* object,std::int32_t value){if(object!=reinterpret_cast<void*>(Hud))std::abort();nativeMode=value;}
void __thiscall Render(void* object,std::uintptr_t a,std::uintptr_t b,std::uintptr_t c,std::uintptr_t d){
    if(object!=reinterpret_cast<void*>(Hud)||a!=Buffer||b!=Camera||c!=7||d!=9)std::abort();++originalRenders;
    if(clearFrameInOriginal)frame={};
}
void* __thiscall Draw(void* object,std::uint32_t texture,Header* header,const NativeCameraMath::Basis* basis,const NativeCameraMath::Vec3* origin,unsigned blend){
    if(object!=reinterpret_cast<void*>(Buffer)||!NativeCameraMath::ValidateBasis(*basis)||draws>=32)std::abort();
    textures[draws]=texture;blends[draws]=blend;queued[draws]=header;origins[draws]=*origin;++draws;return object;
}
unsigned checks=0;
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void Call(){RenderHook(reinterpret_cast<void*>(Hud),nullptr,Buffer,Camera,7,9);}
}
namespace NativeCamera {Frame CurrentFrame(){return Fixture::frame;}long InputContext(){return VRIPC::kInputGame;}bool ActionViewActive(){return Fixture::action;}bool CinematicActive(){return Fixture::cinematic;}bool IsMainSpace(std::uintptr_t space){return Fixture::mainSpace&&space==Fixture::Camera;}}
namespace NativeUI {
void DrawHud(HudDraw draw,void* object,std::uintptr_t buffer,std::uintptr_t camera,std::uintptr_t matrix,
    std::uintptr_t position,const NativeCamera::Frame&,bool){draw(object,buffer,camera,matrix,position);}
}
namespace NativeScope {bool Active(){return Fixture::scope;}bool PanelActive(){return Fixture::scope;}}
namespace NativeWeapon {bool SnapshotTargets(AimFrame& output){output=Fixture::aim;return Fixture::available;}bool SnapshotReticles(AimFrame& output){return SnapshotTargets(output);}}
namespace VRBridge {bool Requested(){return true;}bool Ready(){return Fixture::ready;}}
int main(){
    using namespace Fixture;using namespace NativeCameraMath;
    // The adapter intentionally calls two verified image-relative functions.
    // Reserve an independent synthetic image for BOTH thunks. Deriving its
    // base from Fixture::Resolve made the second thunk collide with ASLR DLLs
    // or the process heap and made an otherwise deterministic test flaky.
    void* allocation=VirtualAlloc(nullptr,0x400000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    Check(allocation!=nullptr,"OS selects an unused private synthetic image for native-call thunks");
    image=reinterpret_cast<std::uintptr_t>(allocation);
    const auto jump=[&](std::uintptr_t at,std::uintptr_t function){
        auto* thunk=reinterpret_cast<unsigned char*>(at);thunk[0]=0xE9;
        const std::int32_t delta=static_cast<std::int32_t>(function-at-5);std::memcpy(thunk+1,&delta,4);
        FlushInstructionCache(GetCurrentProcess(),thunk,5);
    };
    const auto target=image+kDrawSpritesRva;
    jump(image+kResolveRva,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));
    jump(target,reinterpret_cast<std::uintptr_t>(&Fixture::Draw));
    enabled=true;originalRender=&Fixture::Render;originalVisibility=&Fixture::Visibility;originalMode=&Fixture::Mode;
    Put(image+0x393E04,std::uintptr_t(0x5000));Put(std::uintptr_t(0x5008),Player);
    Put(Player,image+0x323D80);Put(Player+0x1413,std::uint32_t(1));Put(Player+0xBE6,std::uint32_t(99));
    Put(Hud,image+0x328AB8);Put(image+0x393DDC,std::uintptr_t(0x6000));Put(std::uintptr_t(0x60A5),std::uintptr_t(0x7000));
    Put(std::uintptr_t(0x7004),std::uintptr_t(0x8000));Put(Buffer,image+kDrawBufferVtableRva);Put(image+kDrawBufferVtableRva+0x24,target);
    Put(Camera+0x108,.6f);Put(Camera+0x110,1.1f);Put(Hud+0xC4C,10.f);
    const Basis basis={{0,0,1},{0,1,0},{1,0,0}};Put(Hud+0xC28,basis);
    // Exact independently captured PID4848 native sprite fields. Constructing
    // this with our Atlas helper previously masked a reversed V-field ABI.
    const float captured[]={0,0,0,.25f,.5f,0,.5f,.519199967f,.692266643f};
    NativeReticle::Sprite source;std::memcpy(&source,captured,sizeof(captured));source.color=0xffffffff;
    Check(NativeReticle::Valid(source),"live native source sprite layout is accepted without rewriting its original UVs");
    for(unsigned layer=0;layer<2;++layer){const unsigned index=43+layer;const std::uintptr_t header=0x9000+layer*0x100,data=header+0x40;
        Put(Hud+0x1C+index*4,std::uint32_t(0x123400+layer));Put(Hud+0x2B0+index*0x2C,header);Put(header+4,data);Put(data,source);}
    frame.cameraApplied=frame.projectionApplied=true;frame.pair=1;frame.eye=0;frame.eyePose.basis=basis;
    const float fov[]={1,1,1,1};ApplyEyeProjection(frame.projection,fov,5,30000,false);
    for(unsigned hand=0;hand<2;++hand){aim.hand[hand].active=true;aim.hand[hand].player=Player;aim.hand[hand].weapon=100+hand;aim.hand[hand].muzzle={hand?25.f:-25.f,0,20};aim.hand[hand].direction={0,0,1};}
    atlasMode=3;NativeAimUI::SetCrosshairs(true,5,100);Call();
    Check(originalRenders==1&&draws==2,"actual HUD hook preserves original call/arguments and enqueues the two original texture layers");
    Check(textures[0]==0x123400&&textures[1]==0x123401&&blends[0]==12&&blends[1]==11,"native texture references and additive/alpha blend modes are exact");
    Check(queued[0]->count==2&&queued[1]->count==2,"both native gun sprites share one durable batch per texture");
    const auto saved=queued[0]->data[0];
    Check(saved.u0==.5f&&saved.u1==.75f&&saved.v0==0&&saved.v1==.5f,"captured native mode selects original atlas icon rather than stale mode0 UVs");
    Check(saved.width==source.width&&saved.height==source.height&&saved.color==source.color,"private copy preserves native icon shape/colour");
    Check(queued[0]->data[0].position.x<queued[0]->data[1].position.x&&origins[0].z==10,"native renderer gets independently projected per-weapon centres on the real HUD plane");
    Check(!std::memcmp(memory[0x9040].data(),&source,sizeof(source)),"original SpriteData/UVs are not modified globally");
    Call();Check(draws==2&&NativeAimUI::Snapshot().skipDuplicate==1&&clears==2,
        "a repeated native HUD callback cannot enqueue the same persistent reticle batch twice, but still clears original centre batches");
    frame.eye=1;frame.eyePose.position.x=6.4f;aim.hand[0].muzzle.x-=50;
    Call();Check(draws==4&&queued[2]->data[0].position.x<saved.position.x&&
        std::fabs(queued[2]->data[0].position.x-(saved.position.x-6.4f/520*10))<1e-5f,
        "second eye uses frozen stereo-pair world aim despite a controller update between native HUD callbacks");
    aim.hand[0].muzzle.x+=50;frame.eye=0;frame.eyePose.position.x=0;
    frame.pair=2;Call();
    Check(!std::memcmp(&queued[0]->data[0],&saved,sizeof(saved)),"queued header/sprites remain alive after hook returns and following stereo pair is prepared");
    NativeAimUI::SetCrosshairs(false);Call();Check(draws==6&&originalRenders==5,"hot Crosshairs0 disables new native sprites without suppressing original HUD render");
    Check(NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),43)&&
          NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),44)&&
          !NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),42)&&
          !NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),45),
        "final native submission rejects only original centre43/44 even with custom crosshairs disabled");
    action=true;cinematic=true;
    Check(NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),43),
        "action/cinematic HUD rebuild cannot resurrect a centre reticle over the native animation");
    action=false;cinematic=false;
    scope=true;
    Check(!NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),43)&&
          !NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),44),
        "the final submission gate preserves the actual native optical panel reticle");
    scope=false;ready=false;
    Check(!NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),43),
        "final reticle suppression yields to the desktop when the VR session is unavailable");
    ready=true;Put(Player+0xBE6,std::uint32_t(0));
    Check(!NativeAimUI::ShouldSkipNativeReticle(reinterpret_cast<void*>(Hud),43),
        "final reticle suppression validates the exact owned HUD reference");
    Put(Player+0xBE6,std::uint32_t(99));
    NativeAimUI::SetCrosshairs(true);frame.actionView=true;Call();Check(draws==6,"authored action/keyhole frames cannot acquire gun reticles");frame.actionView=false;
    available=false;Call();Check(draws==6,"stale/absent native aim snapshot cannot draw retained reticles");available=true;
    aim.hand[0].active=false;frame.pair=3;Call();Check(draws==8&&queued[6]->count==1&&queued[7]->count==1,"unequipped left weapon removes only its own native icon");
    frame.projectionApplied=false;
    const float cpuFov[]={1.2f,.8f,1.1f,.9f};std::memcpy(frame.fov,cpuFov,sizeof(cpuFov));
    ++frame.pair;Call();Check(draws==10&&NativeAimUI::Snapshot().projectionFromFov==1,
        "CPU HUD draw-list stage uses the current eye FOV before the GPU projection hook runs");
    float gpuProjection[16];ApplyEyeProjection(gpuProjection,cpuFov,5,30000,false);
    NativeReticle::Sprite expected;
    Check(NativeReticle::Place(aim.hand[1].muzzle,aim.hand[1].direction,frame.eyePose,gpuProjection,100,5,10,.6f,1.1f,source,3,expected)&&
          std::fabs(expected.position.x-queued[8]->data[0].position.x)<1e-6f&&
          std::fabs(expected.position.y-queued[8]->data[0].position.y)<1e-6f,
          "early asymmetric-FOV placement matches the later exact GPU XY projection");
    ++frame.pair;const auto coherent=frame;clearFrameInOriginal=true;Call();clearFrameInOriginal=false;
    Check(draws==12,"HUD auxiliary camera preparation cannot replace the owning scene captured before originalRender");
    const auto missingBefore=NativeAimUI::Snapshot().skipNoFrame;
    Call();Check(draws==12&&NativeAimUI::Snapshot().skipNoFrame==missingBefore+1,
        "a genuinely absent native camera cannot authorize retained reticles");
    frame=coherent;++frame.pair;frame.fov[0]=0;Call();Check(draws==12&&NativeAimUI::Snapshot().skipNoFrame==missingBefore+2,
        "missing GPU projection with invalid current FOV fails closed");
    frame=coherent;frame.pair+=2;aim.hand[1].direction={0,0,-1};Call();
    Check(draws==12&&NativeAimUI::Snapshot().skipOffscreen==1,
        "aim behind the current eye does not reuse the previous visible sprite");
    aim.hand[1].direction={0,0,1};mainSpace=false;++frame.pair;Call();
    Check(draws==12&&NativeAimUI::Snapshot().skipWrongSpace==1,"auxiliary CameraSpace cannot queue reticles into the main tracked stereo view");
    mainSpace=true;scope=true;const auto clearsBefore=clears;++frame.pair;Call();
    Check(draws==12&&clears==clearsBefore,"native scope retains its own optical HUD and cannot acquire doubled hand crosshairs");
    scope=false;frame=coherent;frame.pair=1000;frame.eye=0;frame.eyePose.position={-3.2f,0,0};frame.projectionApplied=true;
    ApplyEyeProjection(frame.projection,fov,5,30000,false);
    auto& surface=aim.hand[1];surface.surfaceQueried=surface.surfaceHit=true;surface.surfacePoint={25,0,100};
    const auto wallPoint=surface.surfacePoint;const unsigned wallFirst=draws;Call();
    NativeReticle::Sprite wallLeft,wallRight;
    Check(draws==wallFirst+2&&NativeReticle::PlaceWorld(wallPoint,frame.eyePose,frame.projection,100,10,.6f,1.1f,source,3,wallLeft)&&
        std::fabs(queued[wallFirst]->data[0].position.x-wallLeft.position.x)<1e-6f,
        "actual HUD adapter places native surface hit at1m instead of configured5m");
    frame.eye=1;frame.eyePose.position.x=3.2f;surface.surfacePoint.x+=300;Call();
    Check(draws==wallFirst+4&&NativeReticle::PlaceWorld(wallPoint,frame.eyePose,frame.projection,100,10,.6f,1.1f,source,3,wallRight)&&
        std::fabs(queued[wallFirst+2]->data[0].position.x-wallRight.position.x)<1e-6f,
        "opposite eye freezes the SAME native surface despite a later query/controller update");
    Check(std::fabs((queued[wallFirst]->data[0].position.x-queued[wallFirst+2]->data[0].position.x)-6.4f/100*10)<1e-5f,
        "actual queued native sprites have1m binocular disparity matching the queried wall");
    ++frame.pair;frame.eye=0;frame.eyePose.position.x=0;surface.surfaceHit=false;
    surface.surfacePoint.x=std::numeric_limits<float>::quiet_NaN();const unsigned missFirst=draws;Call();
    NativeReticle::Sprite fallback;
    Check(draws==missFirst+2&&NativeReticle::Place(surface.muzzle,surface.direction,frame.eyePose,frame.projection,100,5,10,.6f,1.1f,source,3,fallback)&&
        std::fabs(queued[missFirst]->data[0].position.x-fallback.position.x)<1e-6f,
        "native MISS ignores poisoned hit point and keeps configured5m direction fallback");
    // Native scripted actions use modes0/2/3 too. A preference of Crosshairs0
    // must suppress the genuine native setter and late render batches, not
    // merely omit our added hand markers in ordinary mode1.
    NativeAimUI::SetCrosshairs(false);action=true;frame.actionView=false;
    const auto actionDraws=draws;
    for(unsigned mode:{0u,1u,2u,3u}){
        Put(Player+0x1413,mode);const auto hiddenBefore=clears;
        VisibilityHook(reinterpret_cast<void*>(Hud),nullptr,1);
        ModeHook(reinterpret_cast<void*>(Hud),nullptr,4);
        ++frame.pair;Call();
        Check(nativeMode==0&&clears==hiddenBefore+2&&draws==actionDraws,
            "native finisher/vault/disguise camera modes retain Crosshairs0 in setters and late HUD submission");
    }
    NativeAimUI::SetCrosshairs(true);Put(Player+0x1413,1u);++frame.pair;Call();
    Check(draws==actionDraws,"live native action state vetoes private reticles even before frame.actionView is published");
    action=false;cinematic=true;++frame.pair;Call();
    Check(draws==actionDraws,"a cinematic starting after the pose hook cannot draw stale tracked reticles over the movie");
    cinematic=false;
    scope=true;nativeMode=-1;ModeHook(reinterpret_cast<void*>(Hud),nullptr,4);
    Check(nativeMode==4,"actual optical panel keeps its native scope atlas instead of hiding the genuine lens reticle");
    scope=false;action=false;
    // Independently captured retail native GPU SpriteData transform, not an
    // inverse of the production placement helper. The native path emits XYZ
    // (FVF0x152), then D3D applies its existing per-eye projection afterward.
    const unsigned char gpuCentre[]={
        0xD9,0x02,0xD8,0x4B,0x18,0xD9,0x42,0x04,0xD8,0x4B,0x0C,0xD9,0x42,0x08,0xD8,0x0B,
        0xD9,0xC9,0xDE,0xC2,0xD9,0x02,0xD8,0x4B,0x1C,0xD9,0xC9,0xDE,0xC2,0xD9,0x42,0x04,
        0xD8,0x4B,0x10,0xD9,0x42,0x08,0xD8,0x4B,0x04,0xD9,0xC9,0xDE,0xC2,0xD9,0x02,0xD8,
        0x4B,0x20,0xD9,0xC9,0xDE,0xC2,0xD9,0x42,0x04,0xD8,0x4B,0x14,0xD9,0x42,0x08,0xD8,
        0x4B,0x08,0xD9,0xC9,0xDE,0xC2,0xD9,0xCB,0xD9,0xC9,0xDE,0xC3,0xD9,0x19,0xD9,0x59,
        0x04,0xD9,0x59,0x08,0xC3};
    const unsigned char gpuOrigin[]={0xD9,0x01,0xD8,0x02,0xD9,0x41,0x04,0xD8,0x42,0x04,0xD9,0x41,
        0x08,0xD8,0x42,0x08,0xD9,0xCA,0xD9,0x19,0xD9,0x59,0x04,0xD9,0x59,0x08,0xC3};
    NativeReticleTransform=reinterpret_cast<void*>(image+0x21000);
    std::memcpy(NativeReticleTransform,gpuCentre,sizeof(gpuCentre));
    auto* addOrigin=reinterpret_cast<void*>(image+0x22000);std::memcpy(addOrigin,gpuOrigin,sizeof(gpuOrigin));
    FlushInstructionCache(GetCurrentProcess(),NativeReticleTransform,sizeof(gpuCentre));FlushInstructionCache(GetCurrentProcess(),addOrigin,sizeof(gpuOrigin));
    const auto nativeOrigin=reinterpret_cast<void(__fastcall*)(Vec3*,const Vec3*)>(addOrigin);
    const float actualFov[2][4]={{1.510f,1.180f,1.311f,1.406f},{1.180f,1.510f,1.311f,1.406f}};
    for(unsigned guns=1;guns<=2;++guns){
        frame=coherent;frame.pair=2000+guns;frame.projectionApplied=false;frame.eyePose.basis=basis;
        for(unsigned side=0;side<2;++side){aim.hand[side].active=side==1||guns==2;aim.hand[side].weapon=100+side;
            aim.hand[side].surfaceQueried=aim.hand[side].surfaceHit=true;aim.hand[side].surfacePoint={side?25.f:-25.f,8,1586};}
        for(unsigned eye=0;eye<2;++eye){frame.eye=eye;frame.eyePose.position={eye?3.2f:-3.2f,0,0};std::memcpy(frame.fov,actualFov[eye],sizeof(frame.fov));
            const auto first=draws;Call();Check(draws==first+2&&queued[first]->count==guns&&queued[first+1]->count==guns,
                "real asymmetric FOV has one native centre per actual gun in each layer and eye");
            float gpu[16];ApplyEyeProjection(gpu,actualFov[eye],5,30000,false);
            for(unsigned i=0;i<guns;++i){const unsigned side=guns==1?1:i;Vec3 centre;
                NativeReticleCentre(&centre,&queued[first]->data[i].position,&basis);nativeOrigin(&centre,&origins[first]);
                const Vec3 relative=Subtract(aim.hand[side].surfacePoint,frame.eyePose.position);
                const float actualX=centre.x*gpu[0]/centre.z+gpu[8],actualY=centre.y*gpu[5]/centre.z+gpu[9];
                const float wantX=relative.x*gpu[0]/relative.z+gpu[8],wantY=relative.y*gpu[5]/relative.z+gpu[9];
                Check(std::fabs(actualX-wantX)<1e-6f&&std::fabs(actualY-wantY)<1e-6f,
                    "ACTUAL native GPU SpriteData machine transform plus asymmetric clip matrix hits exactly the shared surface");
                Check(!std::memcmp(&queued[first]->data[i].position,&queued[first+1]->data[i].position,sizeof(Vec3)),
                    "additive and alpha texture layers occupy exactly one shared centre");
            }
        }
    }
    // Independent Steam175 fixture: use actual constructor/vtable values,
    // rather than constructing them through the production address mapper.
    // The former broad late-rdata+10 rule selected73E4E0 instead of73E4E8
    // and rejected every equipped gun before SnapshotReticles was called.
    Check(NativeProfile::Select(ContractsProfile::Id::Steam175),"select production Steam profile");
    memory.clear();draws=0;clearFrameInOriginal=false;available=ready=mainSpace=true;action=cinematic=scope=false;
    jump(image+0x299B0,reinterpret_cast<std::uintptr_t>(&Fixture::Resolve));
    jump(image+0x2E0EF0,reinterpret_cast<std::uintptr_t>(&Fixture::Draw));
    Put(image+0x3945A4,std::uintptr_t(0x5000));Put(std::uintptr_t(0x5008),Player);
    Put(Player,image+0x323D80);Put(Player+0x1413,std::uint32_t(1));Put(Player+0xBE6,std::uint32_t(99));
    Put(Hud,image+0x328AB8);Put(image+0x39457C,std::uintptr_t(0x6000));Put(std::uintptr_t(0x60A5),std::uintptr_t(0x7000));
    Put(std::uintptr_t(0x7004),std::uintptr_t(0x8000));
    Put(Buffer,image+0x33E4E8);Put(image+0x33E4E8+0x24,image+0x2E0EF0);
    Put(Camera+0x108,.6f);Put(Camera+0x110,1.1f);Put(Hud+0xC4C,10.f);Put(Hud+0xC28,basis);
    for(unsigned layer=0;layer<2;++layer){const unsigned index=43+layer;const std::uintptr_t header=0x9000+layer*0x100,data=header+0x40;
        Put(Hud+0x1C+index*4,std::uint32_t(0x123400+layer));Put(Hud+0x2B0+index*0x2C,header);Put(header+4,data);Put(data,source);}
    frame=coherent;frame.pair=3000;frame.eye=0;frame.cameraApplied=frame.projectionApplied=true;
    ApplyEyeProjection(frame.projection,fov,5,30000,false);aim.hand[0].active=false;aim.hand[1].active=true;
    NativeAimUI::SetCrosshairs(true);const auto steamRejected=NativeAimUI::Snapshot().renderRejected;Call();
    Check(draws==2&&queued[0]->count==1&&queued[1]->count==1&&NativeAimUI::Snapshot().renderRejected==steamRejected,
        "actual production Steam HUD accepts its independently captured table and queues both enabled firearm layers");
    NativeAimUI::SetCrosshairs(false);++frame.pair;Call();
    Check(draws==2,"Steam Crosshairs0 hides markers while retaining the native HUD suppression");
    NativeAimUI::SetCrosshairs(true);Put(Buffer,image+0x33E4E0);++frame.pair;Call();
    Check(draws==2&&NativeAimUI::Snapshot().renderRejected==steamRejected+1,"wrong former Steam table remains rejected");
    Put(Buffer,image+0x33E4E8);atlasMode=0;++frame.pair;Call();
    Check(draws==4&&queued[2]->count==1&&queued[3]->count==1&&
         queued[2]->data[0].u0==source.u0&&queued[2]->data[0].v0==source.v0,
        "an equipped tracked firearm renders original sprites without a prior native mode callback");
    NativeProfile::Select(ContractsProfile::Id::Legacy174);
    VirtualFree(allocation,0,MEM_RELEASE);
    std::printf("Actual native reticle adapter x86: %u checks passed; no game/input.\n",checks);
}

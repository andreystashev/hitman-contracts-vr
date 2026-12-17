#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include "native_head_skin.hpp"
#include "native_head_skin_math.hpp"
#include "native_head_skin_torso.hpp"
#include "native_head_skin_pair.hpp"
#include "native_head_skin_view.hpp"
#include "game/camera/native_camera.hpp"
#include "game/interaction/native_visibility.hpp"
#include "native_body.hpp"
#include "native_rig.hpp"
#include "game/core/native_perf.hpp"
#include <array>
#include <atomic>
#include <cstring>

static_assert(sizeof(void*)==4,"Contracts head skin hook requires x86");
extern "C" {
void* NativeHeadSkinTrampoline=nullptr;
std::uintptr_t NativeHeadSkinGpuReturns[3]{};
std::atomic<std::uint32_t> NativeHeadSkinFastPasses{0};
void* __cdecl NativeHeadSkinFilter(const std::uint32_t* saved);
}
static_assert(sizeof(NativeHeadSkinFastPasses)==4,"palette thunk increments the fast-pass counter directly");
namespace {
using namespace NativeCameraMath;
using NativeHeadSkinMath::Matrix;
constexpr std::uintptr_t kPaletteRva=0x2BA4F0;
constexpr std::uintptr_t kGpuCallers[]={0x1D593C,0x1D62B4,0x1D6D62};
std::uintptr_t image=0;
std::uintptr_t deviceAddress=0,engineAddress=0,playerAddress=0,alphaPassField=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},applied{0},headMatrices{0},rejected{0},passthrough{0};
std::atomic<std::uint64_t> torsoFrames{0},leanFrames{0};
std::atomic<std::uint64_t> stereoCorrections{0};
std::atomic<std::uint64_t> ownerSkips{0},shadowPasses{0},renderStateReads{0},renderStateFailed{0};
std::atomic<std::uint64_t> metadataBuilds{0},metadataHits{0};
std::atomic<std::uint64_t> viewSkips{0},rendererSkips{0},targetSkips{0};
std::atomic<unsigned> colorWriteMask{0};
std::atomic<float> torsoAngle{0};
std::atomic<std::uint64_t> eyeCacheSamples{0},eyeCacheMismatches{0};
std::atomic<float> eyeCacheDeltaX{0},eyeCacheDeltaY{0},eyeCacheDeltaZ{0},maximumEyeCacheDelta{0},eyeNeckDistance{0};
bool uprightTorso=false;
float skinUnits=100.f;
std::atomic<std::uintptr_t> lastOwner{0},lastCaller{0},lastPalette{0};
std::atomic<std::uintptr_t> lastTarget{0},lastSceneTarget{0},lastBackbuffer{0};
std::atomic<unsigned> lastEye{0};
thread_local std::array<Matrix,NativeHeadSkinMath::MaximumBones> scratch;
thread_local NativeHeadSkinPair::Correction pairCorrection;
struct Metadata {
    std::uintptr_t resources=0,primitive=0;
    std::uint32_t definitionOffset=0,lookupOffset=0;
    unsigned count=0,head=0,neck=0,upper=0,hidden=0;
    unsigned spine=NativeHeadSkinMath::MaximumBones,leftEye=NativeHeadSkinMath::MaximumBones,rightEye=NativeHeadSkinMath::MaximumBones;
    std::array<NativeHeadSkinMath::Definition,NativeHeadSkinMath::MaximumBones> definitions{};
    bool mask[NativeHeadSkinMath::MaximumBones]{};
};
thread_local Metadata metadata;
bool ReadBytes(std::uintptr_t at,void* output,std::size_t count) {
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),output,count,&got)&&got==count;
}
template<class T> bool Read(std::uintptr_t at,T& output){return ReadBytes(at,&output,sizeof(output));}
bool Matching(std::uintptr_t rva,const unsigned char* expected,std::size_t count) { return count<=32&&NativeProfile::Match(image,rva,expected,count); }
void CacheAddresses(){
    for(unsigned i=0;i<std::size(kGpuCallers);++i)NativeHeadSkinGpuReturns[i]=NativeProfile::Address(image,kGpuCallers[i]);
    deviceAddress=NativeProfile::Address(image,0x3A1BE4);
    engineAddress=NativeProfile::Address(image,0x393DDC);
    playerAddress=NativeProfile::Address(image,0x393E04);
    alphaPassField=NativeProfile::RendererField(0x1292);
}
bool GpuCall(std::uintptr_t rva) {
    unsigned char instruction[5];std::int32_t displacement=0;
    if(!ReadBytes(NativeProfile::Address(image,rva-5),instruction,sizeof(instruction))||instruction[0]!=0xE8)return false;
    std::memcpy(&displacement,instruction+1,4);
    return NativeProfile::Address(image,rva)+displacement==NativeProfile::Address(image,kPaletteRva);
}
bool ReleaseSurface(std::uintptr_t surface) {
    std::uintptr_t table=0,method=0;
    if(!surface||!Read(surface,table)||!Read(table+8,method)||!method)return false;
    using Release=ULONG(WINAPI*)(void*);reinterpret_cast<Release>(method)(reinterpret_cast<void*>(surface));return true;
}
bool ColorPass(std::uintptr_t engine,std::uintptr_t renderer) {
    std::uintptr_t device=0,table=0,getState=0,getTarget=0,getBack=0;
    if(!Read(deviceAddress,device)||!device||!Read(device,table)||!table||!Read(table+0xCC,getState)||!getState||
       !Read(table+0x80,getTarget)||!getTarget||!Read(table+0x40,getBack)||!getBack) {++renderStateFailed;return false;}
    using GetState=HRESULT(WINAPI*)(void*,DWORD,DWORD*);DWORD mask=0;++renderStateReads;
    if(FAILED(reinterpret_cast<GetState>(getState)(reinterpret_cast<void*>(device),168,&mask))){++renderStateFailed;return false;}
    colorWriteMask=mask;if((mask&7u)==0){++shadowPasses;return false;}
    // RGB also occurs in auxiliary textures, but the actual main scene itself
    // renders offscreen for Contracts' native postprocessing. Admit only the
    // native5E5220 selected scene surface or the real swap-chain backbuffer.
    using GetTarget=HRESULT(WINAPI*)(void*,void**);using GetBack=HRESULT(WINAPI*)(void*,UINT,DWORD,void**);
    void* target=nullptr;void* back=nullptr;
    const bool gotTarget=SUCCEEDED(reinterpret_cast<GetTarget>(getTarget)(reinterpret_cast<void*>(device),&target))&&target;
    std::uintptr_t scene=0;
    const bool sceneKnown=NativeHeadSkinView::SceneTargetFromEngine(engine,renderer,[](auto at,auto& value){return Read(at,value);},scene);
    lastTarget=reinterpret_cast<std::uintptr_t>(target);lastSceneTarget=scene;
    const bool sceneTarget=gotTarget&&sceneKnown&&reinterpret_cast<std::uintptr_t>(target)==scene;
    // The verified offscreen color target already identifies this draw.
    // Query and release the swap-chain surface only for the other RGB draws.
    const bool needBack=gotTarget&&!sceneTarget;
    const bool gotBack=needBack&&SUCCEEDED(reinterpret_cast<GetBack>(getBack)(reinterpret_cast<void*>(device),0,0,&back))&&back;
    if(needBack)lastBackbuffer=reinterpret_cast<std::uintptr_t>(back);
    bool okay=sceneTarget||(gotBack&&target==back);
    if(target)okay=ReleaseSurface(reinterpret_cast<std::uintptr_t>(target))&&okay;
    if(back)okay=ReleaseSurface(reinterpret_cast<std::uintptr_t>(back))&&okay;
    if(!gotTarget||(needBack&&!gotBack))++renderStateFailed;
    else if(!okay)++targetSkips;
    return okay;
}
enum class ViewKind { Unknown, Eye, Auxiliary };
ViewKind MaterialView(const std::uint32_t* saved,std::uintptr_t callerRva,const NativeCamera::Frame& frame,
                      std::uintptr_t& engine,std::uintptr_t& renderer) {
    NativeHeadSkinView::Draw draw;std::uintptr_t main=0;std::uint8_t alphaPass=0;CameraPose view;
    if(!NativeHeadSkinView::Extract(saved,callerRva,[](auto at,auto& value){return Read(at,value);},draw)||
       !Read(engineAddress,engine)||!engine||!Read(engine+0x1719,main)||draw.renderer!=main||
       !Read(draw.renderer+alphaPassField,alphaPass)||alphaPass){++rendererSkips;return ViewKind::Unknown;}
    if(!Read(draw.view,view)){++viewSkips;return ViewKind::Unknown;}
    renderer=draw.renderer;
    if(NativeHeadSkinView::Matches(view,frame.eyePose))return ViewKind::Eye;
    ++viewSkips;
    if(ValidatePose(view,.05f))return ViewKind::Auxiliary;
    // Mirror views can have opposite handedness.
    view.basis.right=Scale(view.basis.right,-1.f);
    return ValidatePose(view,.05f)?ViewKind::Auxiliary:ViewKind::Unknown;
}
bool ReadMetadata(std::uintptr_t resources,std::uint32_t primitive,unsigned count,
                  std::uint32_t definitionOffset,std::uint32_t lookupOffset) {
    if(metadata.resources==resources&&metadata.primitive==primitive&&metadata.count==count&&
       metadata.definitionOffset==definitionOffset&&metadata.lookupOffset==lookupOffset) {++metadataHits;return true;}
    Metadata next;next.resources=resources;next.primitive=primitive;next.count=count;
    next.definitionOffset=definitionOffset;next.lookupOffset=lookupOffset;
    std::uint8_t head=0xff,neck=0xff,upper=0xff;
    if(!Read(resources+lookupOffset+0x17,head)||!Read(resources+lookupOffset+0x16,neck)||
       !Read(resources+lookupOffset+0x0C,upper)||
       !ReadBytes(resources+definitionOffset,next.definitions.data(),count*sizeof(next.definitions[0]))||
       !NativeHeadSkinMath::NearHeadMask(next.definitions.data(),count,head,neck,next.mask)||
       neck>=count||upper>=count)return false;
    next.head=head;next.neck=neck;next.upper=upper;
    std::uint8_t spine=0xff;
    if(Read(resources+lookupOffset+0x0B,spine)&&spine<count)next.spine=spine;
    std::uint8_t left=0xff,right=0xff;
    if(Read(resources+lookupOffset+0x48,left)&&Read(resources+lookupOffset+0x46,right)&&left<count&&right<count&&left!=right&&
       next.definitions[left].parent==head&&next.definitions[right].parent==head&&
       !std::memcmp(next.definitions[left].name,"LEFT_EYE",9)&&!std::memcmp(next.definitions[right].name,"RIGHT_EYE",10)){
        next.leftEye=left;next.rightEye=right;
    }
    for(unsigned i=0;i<count;++i)if(next.mask[i])++next.hidden;
    metadata=next;++metadataBuilds;return true;
}
struct PlayerPalette {
    std::uintptr_t player=0,base=0,bones=0;
    unsigned count=0;
};
bool CurrentPalette(std::uintptr_t cache,const Matrix* native,PlayerPalette& source,bool mainEye) {
    std::uintptr_t data=0,owner=0,block=0;
    std::uint8_t count=0;
    if(!Read(playerAddress,data)||!data||!Read(data+8,source.player)||!source.player||
       (mainEye&&!NativeVisibility::ActiveForDraw(source.player))||!Read(source.player+8,source.base)||!source.base||
       (!mainEye&&source.base!=NativeRig::ReflectionGeometry())||
       !Read(cache+0x38,owner)||owner!=source.base||!Read(cache+0x3F,count)||!count||count>NativeHeadSkinMath::MaximumBones||
       !Read(cache+0x48,block)||!block||
       reinterpret_cast<std::uintptr_t>(native)!=block+0x90+count*sizeof(Matrix))return false;
    source.bones=block+0x90;source.count=count;
    return true;
}
bool CopyHead(std::uintptr_t engine,std::uintptr_t cache,Matrix* native,const PlayerPalette& source,const NativeCamera::Frame& frame,
              unsigned& hidden,bool protectiveSuit) {
    const auto [player,base,bones,count]=source;
    std::uintptr_t render=0,resources=0;
    std::uint32_t primitive=0,definitionOffset=0,lookupOffset=0;
    if(!Read(engine+0x18AE,render)||!render||
       !Read(render+0x20,resources)||!resources||!Read(base+0x68,primitive)||!primitive||
       !Read(resources+primitive+0x88,definitionOffset)||!definitionOffset||
       !Read(resources+primitive+0x8C,lookupOffset)||!lookupOffset)return false;
    CameraPose posedHead,posedNeck;Vec3 target;
    if(!ReadMetadata(resources,primitive,count,definitionOffset,lookupOffset)||
       !ReadBytes(reinterpret_cast<std::uintptr_t>(native),scratch.data(),count*sizeof(Matrix)))return false;
    const auto head=metadata.head,neck=metadata.neck,upper=metadata.upper;
    const auto* definitions=metadata.definitions.data();
    if(!Read(bones+head*sizeof(CameraPose),posedHead)||
       !Read(bones+neck*sizeof(CameraPose),posedNeck)||
       !NativeHeadSkinMath::NeckTarget(definitions,count,head,neck,posedHead,posedNeck,target))return false;
    // Read-only evidence of late skeletal updates: camera selection precedes
    // this GPU draw, which can rebuild the animation cache in between. These
    // metrics compare the true monocular camera centre (without SDK IPD)
    // with this draw's named eye bones; they never move body or camera.
    CameraPose root;
    const bool eyeModelKnown=frame.headCenterValid&&
        NativeBody::WorldRoot(player,[](auto at,auto& value){return Read(at,value);},root);
    if(eyeModelKnown&&metadata.leftEye<count&&metadata.rightEye<count){
        Vec3 left,right;
        if(Read(bones+metadata.leftEye*sizeof(CameraPose)+0x24,left)&&
           Read(bones+metadata.rightEye*sizeof(CameraPose)+0x24,right)&&Finite(left)&&Finite(right)){
            const Vec3 nativeEyes=Add(root.position,NativeBody::Transform(root.basis,Scale(Add(left,right),.5f)));
            const Vec3 delta=Scale(Subtract(nativeEyes,frame.headCenter),.01f);
            const Vec3 neckWorld=Add(root.position,NativeBody::Transform(root.basis,target));
            const auto neckDelta=Subtract(neckWorld,frame.headCenter);
            const float length=std::sqrt(Dot(delta,delta));
            if(Finite(delta)&&std::isfinite(length)){
                ++eyeCacheSamples;if(length>.03f)++eyeCacheMismatches;
                eyeCacheDeltaX=delta.x;eyeCacheDeltaY=delta.y;eyeCacheDeltaZ=delta.z;
                maximumEyeCacheDelta=std::max(maximumEyeCacheDelta.load(),length);
                eyeNeckDistance=std::sqrt(Dot(neckDelta,neckDelta))*.01f;
            }
        }
    }
    // Authored poses can bring neck-weighted triangles inside the eye camera.
    const bool sequence=frame.firstPersonDialog||frame.firstPersonAction;
    const float collar=sequence?0.f:NativeHeadSkinMath::NeckVisibility(-frame.eyePose.basis.forward.y);
    const float sideways=eyeModelKnown?NativeRigMath::Inverse(root.basis,frame.bodyLean).x:0.f;
    CameraPose posedSpine;
    const auto spine=metadata.spine;
    // ZTie animates in a separate mesh. Preserve its jacket pose while the
    // camera peeks so the cloth and tie share the same native coordinates.
    if(!sequence&&std::fabs(sideways)>.004f*skinUnits&&spine<count&&
       !NativeBody::DefaultSuit(player,[](auto at,auto& value){return Read(at,value);})&&
       Read(bones+spine*sizeof(CameraPose),posedSpine)){
        const Matrix savedUpper=scratch[upper],savedNeck=scratch[neck];
        float angle=0;
        const bool upright=!protectiveSuit&&uprightTorso&&collar==0.f&&
            NativeHeadSkinTorso::Upright(scratch.data(),count,definitions,upper,neck,target,angle);
        if(NativeHeadSkinTorso::LeanSideways(scratch.data(),count,definitions,spine,upper,neck,posedSpine.position,target,
            sideways,skinUnits)){
            ++leanFrames;
            if(upright){++torsoFrames;torsoAngle=angle;}
            // Preserve tracked wrists and the skeleton sampled by the next camera frame.
            if(!protectiveSuit&&!NativeHeadSkinMath::CopyWithoutHead(scratch.data(),count,metadata.mask,target,scratch.data(),
                hidden,neck,collar))return false;
            return true;
        }
        scratch[upper]=savedUpper;scratch[neck]=savedNeck;
    }
    if(protectiveSuit)return false;
    const NativeHeadSkinPair::Key correctionKey={frame.pair,player,cache,bones,primitive,count,upper,neck,target,collar,sequence};
    if(pairCorrection.Apply(correctionKey,scratch.data())) {
        hidden=metadata.hidden;
        if(pairCorrection.torso){++torsoFrames;torsoAngle=pairCorrection.angle;}
        ++stereoCorrections;
    } else {
        if(!NativeHeadSkinMath::CopyWithoutHead(scratch.data(),count,metadata.mask,target,scratch.data(),hidden,neck,collar))return false;
        float angle=0;
        const bool corrected=!sequence&&uprightTorso&&collar==0.f&&
            NativeHeadSkinTorso::Upright(scratch.data(),count,definitions,upper,neck,target,angle);
        if(corrected) {
            ++torsoFrames;torsoAngle=angle;
        }
        pairCorrection.Capture(correctionKey,scratch.data(),metadata.mask,corrected,angle);
    }
    lastOwner=player;lastPalette=reinterpret_cast<std::uintptr_t>(native);lastEye=frame.eye;
    return true;
}
// This leaf has a stricter ABI than an ordinary __thiscall function. Native
// 6BA510 keeps its cache in EDX across this call; the original changes EAX,
// ECX and flags only. Run the trampoline first, then preserve its complete
// post-call state around the C++ filter, replacing only the EAX return value.
__attribute__((naked)) Matrix* __fastcall PaletteHook(void*,void*) {
    __asm__ __volatile__(
        "pushl %ecx\n\t" // retain cache before native ECX becomes count * 48
        "call *_NativeHeadSkinTrampoline\n\t"
        "pushfl\n\t"
        "pushl %ecx\n\t"
        "movl 12(%esp),%ecx\n\t" // original caller, after saved ECX, flags and retained cache
        "cmpl _NativeHeadSkinGpuReturns,%ecx\n\t"
        "je 1f\n\t"
        "cmpl _NativeHeadSkinGpuReturns+4,%ecx\n\t"
        "je 1f\n\t"
        "cmpl _NativeHeadSkinGpuReturns+8,%ecx\n\t"
        "je 1f\n\t"
        "lock incl _NativeHeadSkinFastPasses\n\t"
        "popl %ecx\n\t"
        "popfl\n\t"
        "leal 4(%esp),%esp\n\t"
        "ret\n\t"
        "1: popl %ecx\n\t"
        "pushal\n\t"
        "movl %esp,%eax\n\t"
        "subl $544,%esp\n\t"
        "andl $-16,%esp\n\t"
        "fxsave (%esp)\n\t"
        "movl %eax,512(%esp)\n\t"
        "fninit\n\t"
        "subl $12,%esp\n\t"
        "pushl %eax\n\t"
        "call _NativeHeadSkinFilter\n\t"
        "addl $16,%esp\n\t"
        "movl 512(%esp),%edx\n\t"
        "movl %eax,28(%edx)\n\t"
        "fxrstor (%esp)\n\t"
        "movl 512(%esp),%esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "leal 4(%esp),%esp\n\t" // discard retained cache without changing flags
        "ret\n\t");
}
} // namespace
extern "C" void* __cdecl NativeHeadSkinFilter(const std::uint32_t* saved) {
    NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::HeadSkin));
    ++calls;
    // PUSHAD: EDI, ESI, EBP, ESP, EBX, EDX, ECX, EAX; then native flags,
    // retained entry cache ECX, and the ORIGINAL native caller return address.
    auto* native=reinterpret_cast<Matrix*>(saved[7]);
    const auto object=static_cast<std::uintptr_t>(saved[9]);
    const auto caller=static_cast<std::uintptr_t>(saved[10]);
    std::uintptr_t callerRva=0;
    for(unsigned i=0;i<std::size(kGpuCallers);++i)if(caller==NativeHeadSkinGpuReturns[i]){callerRva=kGpuCallers[i];break;}
    if(!callerRva||!native){++passthrough;return native;}
    // Most getter calls belong to NPCs, weapons or other caches. Reject them
    // with one owner read before locks, D3D state queries or outfit metadata.
    const auto primary=NativeVisibility::CandidateGeometryForDraw();
    const auto candidate=primary?primary:NativeRig::ReflectionGeometry();
    std::uintptr_t owner=0;
    if(!candidate||!Read(object+0x38,owner)||owner!=candidate){++ownerSkips;++passthrough;return native;}
    const auto frame=NativeCamera::CurrentFrame();
    if(!frame.cameraApplied||!frame.projectionApplied||(frame.actionView&&!frame.firstPersonDialog&&!frame.firstPersonAction)||
       NativeCamera::PanelActive()){++passthrough;return native;}
    std::uintptr_t engine=0,renderer=0;
    const auto view=MaterialView(saved,callerRva,frame,engine,renderer);
    if(view==ViewKind::Unknown||(view==ViewKind::Eye&&(!primary||!ColorPass(engine,renderer)))){++passthrough;return native;}
    PlayerPalette source;
    if(!CurrentPalette(object,native,source,view==ViewKind::Eye)){++rejected;return native;}
    if(view==ViewKind::Auxiliary){
        if(ReadBytes(reinterpret_cast<std::uintptr_t>(native),scratch.data(),source.count*sizeof(Matrix))&&
           NativeRig::ApplyReflectionPalette(source.player,source.bones,source.count,scratch.data()))return scratch.data();
        ++passthrough;return native;
    }
    // The 52-bone protective suit uses the original neck and torso matrices.
    // Its first-person mask is removed by the verified D3D8 index draws.
    const bool protectiveSuit=source.count==52&&NativeBody::ProtectiveHood(source.player,[](auto at,auto& value){return Read(at,value);});
    if(protectiveSuit&&std::hypot(frame.bodyLean.x,frame.bodyLean.z)<=.004f*skinUnits){
        ++passthrough;return native;
    }
    lastCaller=caller;
    unsigned hidden=0;
    if(!CopyHead(engine,object,native,source,frame,hidden,protectiveSuit)){++rejected;return native;}
    ++applied;headMatrices+=hidden;return scratch.data();
}
namespace NativeHeadSkin {
bool Install(bool enabled,Log log,bool correctTorso,float unitsPerMetre) {
    if(installed)return true;
    if(!enabled)return true;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));uprightTorso=correctTorso;skinUnits=unitsPerMetre;
    const unsigned char signature[]={0xE8,0xDB,0xFF,0xFF,0xFF,0x0F,0xB6,0x49,0x3F,0x8D,0x0C,0x49,0xC1,0xE1,4,3,0xC1,0xC3};
    const unsigned char shadowColor[]={0x8B,0x86,0x69,0x13,0,0,0x8B,0x10,0x6A,8,0x68,0xA8,0,0,0,0x50,0xFF,0x92,0xC8,0,0,0};
    const unsigned char frame1[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0xB8,0x88,0x20,0,0};
    const unsigned char frame2[]={0x81,0xEC,0xCC,1,0,0,0x53,0x8B,0x9C,0x24,0xDC,1,0,0};
    const unsigned char frame3[]={0x53,0x8B,0xDC,0x83,0xEC,8,0x83,0xE4,0xF0,0x83,0xC4,4,0x55,0x8B,0x6B,4};
    const unsigned char sceneSelect[]={0xA1,0xDC,0x3D,0x79,0,0x8A,0x50,0x5D,0x84,0xD2,0x74,0x10,0x81,0x78,0x5E,0,0,0x80,0xBF,0x74,7};
    const unsigned char sceneTargets[]={0x8B,0x81,0xEE,0x13,0,0,0xC3,0x8B,0x81,0xE6,0x13,0,0,0xC3};
    bool verified=Matching(kPaletteRva,signature,sizeof(signature))&&Matching(0x1E7770,shadowColor,sizeof(shadowColor))&&
        Matching(0x1D57B0,frame1,sizeof(frame1))&&Matching(0x1D60C0,frame2,sizeof(frame2))&&Matching(0x1D6B90,frame3,sizeof(frame3))&&
        Matching(0x1E5220,sceneSelect,sizeof(sceneSelect))&&Matching(0x1E5235,sceneTargets,sizeof(sceneTargets));
    for(auto rva:kGpuCallers)verified=verified&&GpuCall(rva);
    if(!verified){if(log)log("Native head skin signatures differ; original palettes retained.");return false;}
    CacheAddresses();
    void* target=reinterpret_cast<void*>(NativeProfile::Address(image,kPaletteRva));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&PaletteHook),&NativeHeadSkinTrampoline)!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    installed=true;if(log)log("Native textured body: main-eye face mask clears the near plane and releases native collar skin as the player looks down. Auxiliary views retain the full head.");
    return true;
}
Stats Snapshot() {
    const auto fastPasses=NativeHeadSkinFastPasses.load(std::memory_order_relaxed);
    Stats result;result.installed=installed;result.calls=calls+fastPasses;result.applied=applied;result.headMatrices=headMatrices;
    result.rejected=rejected;result.passthrough=passthrough+fastPasses;result.lastOwner=lastOwner;result.lastCaller=lastCaller;
    result.lastPalette=lastPalette;result.lastEye=lastEye;result.torsoFrames=torsoFrames;result.torsoAngle=torsoAngle;
    result.leanFrames=leanFrames;
    result.stereoCorrections=stereoCorrections;result.ownerSkips=ownerSkips;result.shadowPasses=shadowPasses;
    result.renderStateReads=renderStateReads;result.renderStateFailed=renderStateFailed;
    result.metadataBuilds=metadataBuilds;result.metadataHits=metadataHits;result.colorWriteMask=colorWriteMask;
    result.viewSkips=viewSkips;result.rendererSkips=rendererSkips;result.targetSkips=targetSkips;
    result.lastTarget=lastTarget;result.lastSceneTarget=lastSceneTarget;result.lastBackbuffer=lastBackbuffer;
    result.eyeCacheSamples=eyeCacheSamples;result.eyeCacheMismatches=eyeCacheMismatches;
    result.eyeCacheDeltaMetres[0]=eyeCacheDeltaX;result.eyeCacheDeltaMetres[1]=eyeCacheDeltaY;result.eyeCacheDeltaMetres[2]=eyeCacheDeltaZ;
    result.maximumEyeCacheDeltaMetres=maximumEyeCacheDelta;result.eyeNeckDistanceMetres=eyeNeckDistance;return result;
}
} // namespace NativeHeadSkin

// Actual production filter with synthetic native objects and a standard
// IDirect3DDevice8 GetRenderState stub. No game, input or GPU is opened.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <vector>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace Fixture {
std::map<std::uintptr_t,std::vector<unsigned char>> memory;
unsigned reads=0,definitionReads=0;
constexpr std::uintptr_t Definitions=0x150000;
BOOL WINAPI Read(HANDLE,LPCVOID at,LPVOID output,SIZE_T bytes,SIZE_T* got) {
    ++reads;const auto address=reinterpret_cast<std::uintptr_t>(at);
    if(address==Definitions)++definitionReads;
    auto item=memory.upper_bound(address);
    if(item==memory.begin()){if(got)*got=0;return FALSE;}--item;
    const auto offset=address-item->first;
    if(offset>item->second.size()||bytes>item->second.size()-offset){if(got)*got=0;return FALSE;}
    std::memcpy(output,item->second.data()+offset,bytes);if(got)*got=bytes;return TRUE;
}
template<class T>void Put(std::uintptr_t at,const T& value) {
    const auto* first=reinterpret_cast<const unsigned char*>(&value);memory[at]={first,first+sizeof(value)};
}
}
#define ReadProcessMemory Fixture::Read
#include "game/character/native_head_skin.cpp"
#undef ReadProcessMemory
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID,LPVOID,LPVOID*){return MH_ERROR_UNSUPPORTED_FUNCTION;}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_ERROR_NOT_CREATED;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_ERROR_NOT_CREATED;}
namespace Fixture {
constexpr std::uintptr_t Player=0x1000,Base=0x2000,Cache=0x3000,Block=0x4000;
constexpr std::uintptr_t Engine=0x5000,Render=0x7000,Resources=0x100000;
constexpr std::uintptr_t Primitive=0x20000,Lookup=0x160000,Device=0x9000,Table=0xA000;
constexpr std::uintptr_t Renderer=0xE000,View=0xF000,Surface=0xD000,Surface2=0xD200,Surface3=0xD300,SurfaceTable=0xD100;
constexpr unsigned Count=8;
constexpr std::uintptr_t Palette=Block+0x90+Count*sizeof(Matrix);
bool active=true,restoreArms=false;unsigned frameReads=0,stateCalls=0,checks=0;
DWORD mask=7;HRESULT stateResult=S_OK;std::uintptr_t currentSurface=Surface;unsigned released=0,backCalls=0;bool panel=false;
NativeCamera::Frame frame{};
std::uintptr_t candidate=Base;
HRESULT WINAPI State(void* object,DWORD key,DWORD* output) {
    if(object!=reinterpret_cast<void*>(Device)||key!=168||!output)std::abort();
    ++stateCalls;*output=mask;return stateResult;
}
HRESULT WINAPI Target(void*,void** out){*out=reinterpret_cast<void*>(currentSurface);return S_OK;}
HRESULT WINAPI Back(void*,UINT,DWORD,void** out){++backCalls;*out=reinterpret_cast<void*>(Surface);return S_OK;}
ULONG WINAPI Release(void*){++released;return 1;}
void Check(bool okay,const char* label){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
void* Call(std::uintptr_t cache=Cache,unsigned slot=1) {
    std::uint32_t saved[11]{};saved[4]=Renderer;saved[7]=Palette;saved[9]=cache;saved[10]=NativeHeadSkinGpuReturns[slot];
    if(slot==0){saved[1]=Renderer;saved[2]=0x11000;Put(std::uintptr_t(0x1100C),View);}
    else if(slot==2){saved[1]=Renderer;saved[4]=0x12000;Put(std::uintptr_t(0x1200C),View);}
    else Put(reinterpret_cast<std::uintptr_t>(saved)+44+0x1E4,View);
    return NativeHeadSkinFilter(saved);
}
}
namespace NativeVisibility {
bool ActiveForDraw(std::uintptr_t player){return Fixture::active&&player==Fixture::Player;}
std::uintptr_t CandidateGeometryForDraw(){return Fixture::candidate;}
}
namespace NativeCamera {Frame CurrentFrame(){++Fixture::frameReads;return Fixture::frame;}bool PanelActive(){return Fixture::panel;}}
namespace NativeRig {
std::uintptr_t ReflectionGeometry(){return Fixture::restoreArms?Fixture::Base:0;}
bool ApplyReflectionPalette(std::uintptr_t player,std::uintptr_t bones,unsigned count,NativeHeadSkinMath::Matrix* palette){
    if(!Fixture::restoreArms||player!=Fixture::Player||bones!=Fixture::Block+0x90||count!=Fixture::Count)return false;
    palette[1].values[3]+=23.f;return true;
}
}
int main() {
    using namespace Fixture;
    image=0x400000;
    CacheAddresses();
    Put(image+0x393E04,std::uintptr_t(0xB000));Put(std::uintptr_t(0xB008),Player);
    Put(Player+8,Base);Put(Cache+0x38,Base);Put(Cache+0x3F,std::uint8_t(Count));Put(Cache+0x48,Block);
    Put(image+0x393DDC,Engine);Put(Engine+0x18AE,Render);Put(Render+0x20,Resources);Put(Engine+0x1719,Renderer);Put(Renderer+0x1292,std::uint8_t(0));
    Put(Engine+0x5D,std::uint8_t(0));Put(Renderer+0x13E6,Surface2);Put(Renderer+0x13EE,Surface3);
    Put(Base+0x68,std::uint32_t(Primitive));Put(Resources+Primitive+0x88,std::uint32_t(Definitions-Resources));
    Put(Resources+Primitive+0x8C,std::uint32_t(Lookup-Resources));
    std::array<unsigned char,0x49> lookup{};lookup[0x0B]=2;lookup[0xC]=3;lookup[0x16]=4;lookup[0x17]=5;lookup[0x48]=6;lookup[0x46]=7;Put(Lookup,lookup);
    std::array<NativeHeadSkinMath::Definition,Count> definitions{};
    for(unsigned i=1;i<Count;++i)definitions[i].parent=i-1;
    std::memcpy(definitions[2].name,"SPINE",6);std::memcpy(definitions[3].name,"SPINE_1",8);std::memcpy(definitions[4].name,"NECK",5);
    std::memcpy(definitions[5].name,"HEAD",5);Put(Definitions,definitions);
    definitions[6].parent=definitions[7].parent=5;
    std::memcpy(definitions[6].name,"LEFT_EYE",9);std::memcpy(definitions[7].name,"RIGHT_EYE",10);Put(Definitions,definitions);
    std::array<Matrix,Count> palette;
    for(auto& value:palette)value={{1,0,0,0,0,1,0,0,0,0,1,0}};
    Put(Palette,palette);
    CameraPose neck;neck.basis={{0,0,1},{0,1,0},{1,0,0}};neck.position={0,150,0};
    CameraPose head=neck;head.position.y=166;
    Put(Block+0x90+4*sizeof(CameraPose),neck);Put(Block+0x90+5*sizeof(CameraPose),head);
    Put(image+0x3A1BE4,Device);Put(Device,Table);Put(Table+0xCC,reinterpret_cast<std::uintptr_t>(&State));
    Put(Table+0x80,reinterpret_cast<std::uintptr_t>(&Target));Put(Table+0x40,reinterpret_cast<std::uintptr_t>(&Back));
    Put(Surface,SurfaceTable);Put(Surface2,SurfaceTable);Put(Surface3,SurfaceTable);Put(SurfaceTable+8,reinterpret_cast<std::uintptr_t>(&Release));
    frame.cameraApplied=frame.projectionApplied=true;frame.pair=42;frame.eye=0;
    frame.eyePose.basis={{0,0,1},{0,1,0},{1,0,0}};frame.eyePose.position={0,166,0};
    CameraPose view=frame.eyePose;view.position.y=-166;Put(View,view);

    Put(std::uintptr_t(0xC038),std::uintptr_t(0xD000));const unsigned beforeReads=reads;
    Check(Call(0xC000)==reinterpret_cast<void*>(Palette),"NPC palette remains the exact original pointer");
    Check(reads==beforeReads+1&&frameReads==0&&stateCalls==0&&definitionReads==0,
        "NPC rejection uses only one owner read before frame locks, D3D state or full definitions");
    candidate=0;const unsigned noScopeReads=reads;Call();candidate=Base;
    Check(reads==noScopeReads&&stateCalls==0,"missing main-view geometry rejects before any native read");

    for(DWORD shadow:{8u,0u}) {
        mask=shadow;
        Check(Call()==reinterpret_cast<void*>(Palette),"alpha-only shadow/depth pass returns untouched native palette");
    }
    Check(shadowPasses==2&&definitionReads==0&&applied==0,"shadow passes do not build or capture collapsed-head corrections");
    mask=7;const auto* visible=static_cast<const Matrix*>(Call());
    Check(visible!=reinterpret_cast<void*>(Palette)&&applied==1,"RGB main-view pass receives a private palette");
    Check(visible[5].values[3]==0&&visible[5].values[7]==150&&visible[5].values[11]==0,
        "only visible first-person head collapses at the posed neck");
    Check(visible[4].values[7]==150&&visible[4].values[0]==0&&visible[4].values[5]==0,
        "direct NECK skin collapses with face so mixed neck/head skin cannot survive as near-plane wedges");
    Check(!std::memcmp(memory[Palette].data(),palette.data(),sizeof(palette)),"original native palette remains byte-identical for later shadow rendering");
    for(unsigned i=0;i<3;++i)Check(!std::memcmp(&visible[i],&palette[i],sizeof(Matrix)),"lower body and unrelated bones are preserved exactly");
    Check(metadataBuilds==1&&definitionReads==1,"immutable outfit hierarchy is read and checked once");
    const Matrix firstHead=visible[5];palette[2].values[3]=12;Put(Palette,palette);
    frame.eye=1;mask=15;visible=static_cast<const Matrix*>(Call());
    Check(visible&&visible!=reinterpret_cast<void*>(Palette)&&!std::memcmp(&visible[5],&firstHead,sizeof(Matrix)),
        "both eyes share the same private head correction even when native animation advances");
    Check(visible[2].values[3]==12,"pair correction leaves current native non-head geometry live");
    Check(metadataBuilds==1&&metadataHits==1&&definitionReads==1,"second draw reuses validated immutable definitions without full RPM");
    mask=8;Check(Call()==reinterpret_cast<void*>(Palette),"shadow after a visible draw cannot inherit its scratch pointer");
    const auto appliedBefore=applied.load();stateResult=E_FAIL;mask=7;
    Check(Call()==reinterpret_cast<void*>(Palette)&&applied==appliedBefore&&renderStateFailed==1,
        "failed D3D pass query fails closed to the complete native palette");
    stateResult=S_OK;
    const auto beforeAux=applied.load();const auto beforeAuxState=stateCalls;
    auto reflected=view;reflected.position.x=50;Put(View,reflected);
    Check(Call()==reinterpret_cast<void*>(Palette)&&applied==beforeAux&&stateCalls==beforeAuxState,
        "mirror/auxiliary material camera cannot inherit a stale main-view RGB authorization");
    reflected=view;reflected.basis.right.x=-1;Put(View,reflected);
    Check(Call()==reinterpret_cast<void*>(Palette),"reflected camera handedness returns complete original head");
    restoreArms=true;
    candidate=0;
    const auto* mirror=static_cast<const Matrix*>(Call());
    candidate=Base;
    Check(mirror!=reinterpret_cast<void*>(Palette)&&mirror[1].values[3]==23.f&&mirror[5].values[5]==1.f&&
        !std::memcmp(memory[Palette].data(),palette.data(),sizeof(palette)),
        "a reflected camera can draw the live fitted arms with no primary eye in scope");
    reflected.basis.up={};Put(View,reflected);
    Check(Call()==reinterpret_cast<void*>(Palette),"invalid auxiliary transform cannot request an arm palette");
    Put(View,view);
    visible=static_cast<const Matrix*>(Call());
    Check(visible[1].values[3]==0.f&&visible[5].values[5]==0.f,"the eye still uses tracked arms and its head cut");
    restoreArms=false;
    Put(Engine+0x1719,std::uintptr_t(Renderer+128));Check(Call()==reinterpret_cast<void*>(Palette),"separate shadow renderer returns complete original palette even with identical camera");Put(Engine+0x1719,Renderer);
    Put(Renderer+0x1292,std::uint8_t(1));Check(Call()==reinterpret_cast<void*>(Palette),"native shadow/alpha renderer flag bypasses cut before D3D state query");Put(Renderer+0x1292,std::uint8_t(0));
    const auto priorBackCalls=backCalls;
    currentSurface=Surface2;Check(Call()!=reinterpret_cast<void*>(Palette)&&lastTarget==Surface2&&lastSceneTarget==Surface2&&lastBackbuffer==Surface,
        "real native main offscreen scene color surface receives head cut before postprocessing/present");
    Check(backCalls==priorBackCalls,"a verified offscreen scene draw makes no swap-chain backbuffer query");
    currentSurface=Surface3;Check(Call()==reinterpret_cast<void*>(Palette)&&targetSkips==1,
        "different RGB shadow/reflection texture with matching camera still receives original head");
    Put(Engine+0x5D,std::uint8_t(1));Put(Engine+0x5E,std::uint32_t(0x3F800000));
    Check(Call()!=reinterpret_cast<void*>(Palette)&&lastSceneTarget==Surface3,"native effect selector admits only its actual alternate main scene surface");
    currentSurface=Surface2;Check(Call()==reinterpret_cast<void*>(Palette),"inactive ordinary scene texture is not mistaken for active effect target");
    Put(Engine+0x5E,std::uint32_t(0xBF800000));Check(Call()!=reinterpret_cast<void*>(Palette),"native minus-one effect sentinel selects ordinary scene exactly as5E5220");
    Put(Engine+0x5D,std::uint8_t(0));currentSurface=Surface;
    Check(released>=2,"render-target and backbuffer COM references are always released");
    panel=true;const auto beforePanel=stateCalls;Check(Call()==reinterpret_cast<void*>(Palette)&&stateCalls==beforePanel,"native optic panel does not cut body geometry");panel=false;
    neck.position.y=156;head.position.y=172;Put(Block+0x90+4*sizeof(CameraPose),neck);Put(Block+0x90+5*sizeof(CameraPose),head);
    palette[4].values[7]=6;Put(Palette,palette);visible=static_cast<const Matrix*>(Call());
    Check(visible[5].values[7]==156&&visible[4].values[7]==156,
        "running native neck motion updates direct NECK and HEAD collapse together in the same draw");
    const float mixed=.5f*visible[5].values[7]+.5f*(155*visible[4].values[5]+visible[4].values[7]);
    Check(mixed==156,"mixed HEAD/NECK face points become the same single posed-neck point despite6cm running translation");
    neck.position.y=150;head.position.y=166;Put(Block+0x90+4*sizeof(CameraPose),neck);Put(Block+0x90+5*sizeof(CameraPose),head);palette[4].values[7]=0;Put(Palette,palette);
    frame.actionView=true;const auto stateBefore=stateCalls;
    Check(Call()==reinterpret_cast<void*>(Palette)&&stateCalls==stateBefore,"authored action camera never requests D3D correction state");
    frame.actionView=false;active=false;
    Check(Call()==reinterpret_cast<void*>(Palette),"a stale camera candidate cannot bypass strict current-player scope");
    active=true;uprightTorso=false;frame.pair=43;
    palette[3]={{1,0,0,2,0,.98f,-.2f,3,0,.2f,.98f,4}};Put(Palette,palette);
    visible=static_cast<const Matrix*>(Call());
    for(unsigned i=0;i<4;++i)Check(!std::memcmp(&visible[i],&palette[i],sizeof(Matrix)),
        "native-torso mode preserves the entire SPINE/neck/clothing palette byte for byte");
    Check(visible[5].values[7]==150,"preserving textured torso does not reintroduce the first-person head");
    const auto point=[](const Matrix& m,Vec3 p){return Add(NativeHeadSkinTorso::Transform(m,p),{m.values[3],m.values[7],m.values[11]});};
    // Original WORLD part2 captured from the standard72-bone47 asset: the
    // central front/tie point is pure SPINE_1; lower front cloth blends SPINE
    // and SPINE_1. Neither belongs to the HEAD descendant hierarchy.
    const Vec3 tie={1.49836957f,127.33776093f,-15.94149876f};
    const auto oldTie=point(palette[3],tie),newTie=point(visible[3],tie);
    Check(!std::memcmp(&oldTie,&newTie,sizeof(Vec3)),"captured original central tie geometry retains its exact native posed position");
    const Vec3 cloth={-4.21455288f,118.32518005f,-16.4881134f};
    const auto oldCloth=Scale(Add(point(palette[2],cloth),point(palette[3],cloth)),.5f);
    const auto newCloth=Scale(Add(point(visible[2],cloth),point(visible[3],cloth)),.5f);
    Check(!std::memcmp(&oldCloth,&newCloth,sizeof(Vec3)),"captured mixed-SPINE front cloth cannot be stretched by head-only filtering");
    for(unsigned slot:{0u,2u})Check(Call(Cache,slot)!=reinterpret_cast<void*>(Palette),"all three verified material caller layouts admit the actual main RGB view");
    Put(Base,frame.eyePose.basis);Put(Base+0x24,Vec3{});Put(Base+0x50,std::uintptr_t(0));
    CameraPose leftEye=head,rightEye=head;leftEye.position={-3.2f,166,-38};rightEye.position={3.2f,166,-38};
    Put(Block+0x90+6*sizeof(CameraPose),leftEye);Put(Block+0x90+7*sizeof(CameraPose),rightEye);
    frame.headCenterValid=true;frame.headCenter={0,166,-38};frame.eyePose.position={3.2f,166,-38};
    view.position={-3.2f,-166,38};Put(View,view);
    visible=static_cast<const Matrix*>(Call());
    auto measured=NativeHeadSkin::Snapshot();
    Check(measured.eyeCacheSamples==1&&!measured.eyeCacheMismatches&&measured.maximumEyeCacheDeltaMetres<.00001f,
        "actual palette diagnostic compares the named live eye midpoint with camera centre without confusing32mm SDK IPD for skeletal lag");
    leftEye.position.y=rightEye.position.y=172;Put(Block+0x90+6*sizeof(CameraPose),leftEye);Put(Block+0x90+7*sizeof(CameraPose),rightEye);
    head.position.y=172;neck.position.y=156;Put(Block+0x90+4*sizeof(CameraPose),neck);Put(Block+0x90+5*sizeof(CameraPose),head);
    visible=static_cast<const Matrix*>(Call());measured=NativeHeadSkin::Snapshot();
    Check(measured.eyeCacheSamples==2&&measured.eyeCacheMismatches==1&&std::fabs(measured.eyeCacheDeltaMetres[1]-.06f)<.00001f,
        "a skeletal cache rebuilt6cm above camera selection is reported as actual current-draw eye drift");
    Check(!std::memcmp(&visible[3],&palette[3],sizeof(Matrix))&&!std::memcmp(memory[Palette].data(),palette.data(),sizeof(palette)),
        "eye-cache diagnostics cannot change textured SPINE/clothing or the original GPU palette");
    const auto distance=Subtract(neck.position,frame.headCenter);
    Check(std::fabs(measured.eyeNeckDistanceMetres-std::sqrt(Dot(distance,distance))*.01f)<.00001f,
        "reported anatomical neck clearance uses the current pose and actual camera centre");
    frame.headCenterValid=false;Call();Check(NativeHeadSkin::Snapshot().eyeCacheSamples==2,
        "missing current monocular camera reference cannot manufacture cache-drift evidence");
    frame.headCenterValid=true;frame.headCenter.z=-8.f;
    frame.eyePose.position.z=-8.f;view.position.z=8.f;Put(View,view);
    visible=static_cast<const Matrix*>(Call());
    Check(!std::memcmp(visible,palette.data(),4*sizeof(Matrix))&&visible[5].values[7]==neck.position.y,
        "downward near view retains the authored coat and retains the first-person face mask");
    visible=static_cast<const Matrix*>(Call());
    Check(!std::memcmp(visible,palette.data(),4*sizeof(Matrix))&&
        !std::memcmp(memory[Palette].data(),palette.data(),sizeof(palette)),
        "stereo reuse preserves the original clothing palette");
    frame.eyePose.basis={{0,-1,0},{0,0,1},{1,0,0}};
    view.basis=NativeHeadSkinView::Inverse(frame.eyePose.basis);
    view.position=Scale(NativeHeadSkinView::Transform(view.basis,frame.eyePose.position),-1.f);
    Put(View,view);
    palette[4].values[11]=-3.4f;
    Put(Palette,palette);
    visible=static_cast<const Matrix*>(Call());
    Check(!std::memcmp(&visible[4],&palette[4],sizeof(Matrix))&&visible[5].values[7]==neck.position.y,
          "steep view keeps the authored collar and only collapses the facial bones, even within a previous stereo pair");
    Check(NativeHeadSkinMath::NeckVisibility(.28f)==0.f&&NativeHeadSkinMath::NeckVisibility(.57f)==1.f&&
          NativeHeadSkinMath::NeckVisibility(.42f)>.4f&&NativeHeadSkinMath::NeckVisibility(.42f)<.6f,
          "neck weights return smoothly between level and downward viewing");
    frame.actionView=frame.firstPersonDialog=true;uprightTorso=true;
    const auto beforeDialogTorso=torsoFrames.load();
    visible=static_cast<const Matrix*>(Call());
    Check(visible!=reinterpret_cast<void*>(Palette)&&visible[4].values[0]==0.f&&visible[5].values[5]==0.f&&
          !std::memcmp(visible,palette.data(),4*sizeof(Matrix))&&torsoFrames==beforeDialogTorso,
          "dialog eye always removes the near neck and head without touching native torso animation");
    frame.eye=0;visible=static_cast<const Matrix*>(Call());
    Check(visible[4].values[0]==0.f&&visible[5].values[5]==0.f,"both dialog eyes share the head and neck cut");
    reflected=view;reflected.basis.right=Scale(reflected.basis.right,-1.f);Put(View,reflected);
    Check(Call()==reinterpret_cast<void*>(Palette)&&!std::memcmp(memory[Palette].data(),palette.data(),sizeof(palette)),
          "dialog reflections retain the animated head and the native palette");
    Put(View,view);
    frame.actionView=frame.firstPersonDialog=false;
    frame.bodyLean={16,0,0};
    uprightTorso=false;
    auto posedSpine=neck;posedSpine.position.y=110;
    Put(Block+0x90+2*sizeof(CameraPose),posedSpine);
    const auto beforeLean=leanFrames.load();
    visible=static_cast<const Matrix*>(Call());
    Check(leanFrames==beforeLean+1&&std::memcmp(&visible[3],&palette[3],sizeof(Matrix)),
          "an ordinary outfit has a bounded side roll in the main view");
    constexpr std::uintptr_t outfit=0x170000,outfitName=0x172000;
    Put(Player+0x1351,outfit);Put(outfit+4,outfitName);Put(outfitName,std::array<char,8>{'H','i','t','m','a','n','2','\0'});
    visible=static_cast<const Matrix*>(Call());
    Check(leanFrames==beforeLean+1&&!std::memcmp(&visible[2],&palette[2],3*sizeof(Matrix))&&visible[5].values[5]==0.f,
          "the default jacket keeps its native pose under the independent tie while peeking");
    Check(NativeProfile::Select(ContractsProfile::Id::Steam175),"Steam renderer profile selected");
    CacheAddresses();
    Put(engineAddress,Engine);Put(playerAddress,std::uintptr_t(0xB000));Put(deviceAddress,Device);
    Put(Renderer+0x1296,std::uint8_t(0));Put(Renderer+0x13EA,Surface2);
    frame.bodyLean={};currentSurface=Surface2;
    for(unsigned slot:{0u,1u,2u}){
        const auto* steam=static_cast<const Matrix*>(Call(Cache,slot));
        Check(steam!=reinterpret_cast<void*>(Palette)&&lastSceneTarget==Surface2&&steam[5].values[7]==neck.position.y,
              "Steam cached call sites and shifted renderer fields preserve the main scene head cut");
    }
    Put(Renderer+0x1296,std::uint8_t(1));
    Check(Call()==reinterpret_cast<void*>(Palette),"Steam shifted alpha-pass flag preserves the entire native head");
    std::printf("Actual native head skin render-pass adapter: %u checks passed; no game/input/GPU.\n",checks);
}

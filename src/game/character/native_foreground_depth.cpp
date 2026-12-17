#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "native_foreground_depth.hpp"
#include "game/weapons/native_reload.hpp"
#include "native_foreground_owned.hpp"
#include "game/core/native_profile.hpp"
#include "game/core/native_reference.hpp"
#include "game/camera/native_camera.hpp"
#include "native_head_skin_view.hpp"
#include "native_body.hpp"
#include "native_protective_hood.hpp"
#include "game/interaction/native_visibility.hpp"
#include "game/weapons/native_scope.hpp"
#include "game/core/native_perf.hpp"
#include "game/weapons/native_optic_owned.hpp"
#include "optic_overlay_depth.hpp"
#include "game/core/vr_bridge.hpp"
#include "MinHook.h"

static_assert(sizeof(void*)==4,"Contracts foreground adapter requires x86");
namespace {
constexpr std::uintptr_t kDispatch=0x2BB810,kResolve=0x299A0;
constexpr std::uintptr_t kData=0x393E04,kPlayerVtable=0x323D80;
// DrawPrimitive return inside the D3D8 compositor quad shared by the two
// native postprocessing paths. Paired against both executable profiles.
constexpr std::uintptr_t kCompositeQuad174=0x1DBAF2,kCompositeQuad175=0x1DBC52;
// Exact material manager layout in both audited executables.
constexpr unsigned kManagerRenderer=131181,kManagerView=131817;
using Dispatch=std::uintptr_t(__thiscall*)(void*,std::uintptr_t,std::uintptr_t);
using DP=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,D3DPRIMITIVETYPE,UINT,UINT);
using DIP=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,D3DPRIMITIVETYPE,UINT,UINT,UINT,UINT);
using DPUP=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,D3DPRIMITIVETYPE,UINT,const void*,UINT);
using DIPUP=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,D3DPRIMITIVETYPE,UINT,UINT,UINT,const void*,D3DFORMAT,const void*,UINT);
Dispatch originalDispatch=nullptr;DP dp=nullptr;DIP dip=nullptr;DPUP dpup=nullptr;DIPUP dipup=nullptr;
std::uintptr_t image=0;
std::atomic<bool> enabled{false},nativeHook{false},drawHooks{false};
bool protectiveHoodEnabled=false;
NativeForegroundDepth::EquipmentCutout equipmentCutout;
NativeForegroundDepth::HandleMotion handleMotion=nullptr;
NativeForegroundDepth::WaltherMotion waltherMotion=nullptr;
NativeForegroundDepth::ReadCarried readCarried=nullptr;
thread_local NativeReload::WaltherParts walther;
thread_local bool drawWalther=false;
thread_local std::array<std::uintptr_t,2> hiddenMagazines{};
thread_local bool drawHiddenMagazine=false;
std::atomic<std::uint64_t> bodyDraws{0},itemDraws{0},itemReplayed{0};
std::atomic<std::uint64_t> protectiveHoodDraws{0};
std::atomic<std::uint64_t> draggedDepthDraws{0},opaqueAmmoDraws{0},preservedCarriedComposites{0};
NativeForegroundDepth::Log logger=nullptr;
ForegroundDepth::Repair repair;
thread_local unsigned owned=0;
thread_local bool insideDraw=false,rootsReady=false;
thread_local bool cuttingOutEquipment=false;
thread_local std::uintptr_t sceneColor=0;
thread_local ForegroundDepth::Ref<IDirect3DSurface8> sceneDepth;
struct CarriedScene {
    IDirect3DSurface8* color=nullptr;
    std::uint64_t pair=0;
    unsigned eye=0;
};
thread_local CarriedScene carriedScene;
thread_local ForegroundDepth::Ref<IDirect3DSurface8> carriedDepth;
thread_local NativeForegroundOwned::Roots roots;
thread_local NativeForegroundOwned::Cache ownership;
thread_local bool handleSampled=false,drawHandle=false;
thread_local std::uintptr_t handleModel=0;
thread_local float handleTravel=0.f;

// SteyrPara's receiver has an independent connected island for the handle
// inside a shared textured strip. Preserve the native indices and material.
struct AugVertex {NativeCameraMath::Vec3 position,normal;std::uint32_t diffuse;float u,v;};
static_assert(sizeof(AugVertex)==36,"native textured position/normal/colour/UV layout");
constexpr unsigned kAugVertices=657,kAugStripPrimitives=1190,kHandleFirst=106,kHandleEnd=160;
struct AugMesh {
    ForegroundDepth::Ref<IDirect3DVertexBuffer8> replacement;
    IDirect3DDevice8* device=nullptr;
    std::uintptr_t source=0;
    float travel=0.f;
};
thread_local AugMesh augMesh;
struct HoodDraw {
    std::uintptr_t geometry=0,target=0;
    bool helmet=false;
};
struct HoodMesh {
    ForegroundDepth::Ref<IDirect3DIndexBuffer8> indices;
    ForegroundDepth::Ref<IDirect3DVertexBuffer8> vertices;
    IDirect3DDevice8* device=nullptr;
    std::uintptr_t resources=0;
    std::uint32_t primitive=0;
    void Reset(){indices.Reset();vertices.Reset();device=nullptr;}
};
thread_local HoodDraw hoodDraw;
thread_local HoodMesh hoodMesh;
thread_local std::uintptr_t hoodPlayer=0,hoodGeometry=0,helmetRoot=0;
thread_local std::array<std::uintptr_t,2> flowerBoxes;
thread_local IDirect3DDevice8* liveDrawDevice=nullptr;
thread_local bool drawFlowerBox=false;
struct PropMaterialState {
    ForegroundDepth::Ref<IDirect3DDevice8> device;
    DWORD token=0;
    bool valid=false;

    ~PropMaterialState(){Reset();}
    bool Capture(IDirect3DDevice8* next){
        if(device.p!=next){Reset();device.Retain(next);}
        if(valid)return SUCCEEDED(next->CaptureStateBlock(token));
        valid=SUCCEEDED(next->CreateStateBlock(D3DSBT_PIXELSTATE,&token));
        return valid;
    }
    void Restore(){device.p->ApplyStateBlock(token);}
    void Reset(){
        if(valid)device.p->DeleteStateBlock(token);
        valid=false;token=0;device.Reset();
    }
};
thread_local PropMaterialState propMaterial;

template<class T>bool Read(std::uintptr_t at,T& value){
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);
}
std::uintptr_t Resolve(std::uint32_t reference){
    const auto database=reference?NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);}):0;
    if(!database)return 0;
    using Function=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
    return reinterpret_cast<Function>(NativeProfile::Address(image,kResolve))(reinterpret_cast<void*>(database),reference);
}
std::uintptr_t DrawGeometry(std::uintptr_t entry){
    std::uintptr_t node=0,cache=0,geometry=0;
    return entry&&Read(entry+0x18,node)&&Read(node+8,cache)&&Read(cache+0x38,geometry)?geometry:0;
}
template<class Words>bool SuitPacket(std::uintptr_t resources,std::uint32_t primitive,unsigned vertices,
                                     Words& words,std::uint32_t& next){
    const auto packet=resources+primitive;
    std::uint8_t format=0,flags=0;
    std::uint16_t count=0;
    std::uint32_t offset=0,length=0;
    return primitive&&Read(packet,format)&&format==0x81&&Read(packet+0x2E,flags)&&(flags&3u)==3u&&
        Read(packet+0xE,count)&&count==vertices&&Read(packet+8,next)&&next!=primitive&&
        Read(packet+0x34,offset)&&offset&&Read(packet+0x38,length)&&length==words.size()&&
        Read(resources+offset,words);
}
template<class Buffer,class Data>bool UploadHoodBuffer(Buffer* buffer,const Data& source){
    BYTE* bytes=nullptr;
    if(!buffer||FAILED(buffer->Lock(0,sizeof(source),&bytes,0)))return false;
    if(bytes)std::memcpy(bytes,source.data(),sizeof(source));
    return SUCCEEDED(buffer->Unlock())&&bytes;
}
bool CreateHoodMesh(IDirect3DDevice8* device,std::uintptr_t resources,std::uint32_t primitive){
    using namespace NativeProtectiveHood;
    std::uint32_t visor=0,body=0,next=0,vertexOffset=0;
    VisorWords visorWords;
    BodyWords bodyWords;
    BodyVerticesWithSeals vertices;
    BodyIndices indices;
    SIZE_T readBytes=0;
    constexpr SIZE_T originalBytes=BodyVertices*sizeof(Vertex);
    if(!Read(resources+primitive+8,visor)||!SuitPacket(resources,visor,VisorVertices,visorWords,body)||
       !VisorMatches(visorWords)||!SuitPacket(resources,body,BodyVertices,bodyWords,next)||
       !Read(resources+body+0x14,vertexOffset)||!vertexOffset||
       !ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(resources+vertexOffset),
           vertices.data(),originalBytes,&readBytes)||readBytes!=originalBytes||
       !BuildSealedBody(bodyWords,vertices,indices))return false;
    return SUCCEEDED(device->CreateVertexBuffer(sizeof(vertices),D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,hoodMesh.vertices.Put()))&&
        UploadHoodBuffer(hoodMesh.vertices.p,vertices)&&
        SUCCEEDED(device->CreateIndexBuffer(sizeof(indices),D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,hoodMesh.indices.Put()))&&
        UploadHoodBuffer(hoodMesh.indices.p,indices);
}
bool PrepareHoodMesh(IDirect3DDevice8* device,std::uintptr_t geometry){
    std::uintptr_t engine=0,renderer=0,resources=0;
    std::uint32_t primitive=0;
    if(!Read(NativeProfile::Address(image,0x393DDC),engine)||!engine||
       !Read(engine+0x18AE,renderer)||!renderer||!Read(renderer+0x20,resources)||!resources||
       !Read(geometry+0x68,primitive)||!primitive)return false;
    if(device==hoodMesh.device&&resources==hoodMesh.resources&&primitive==hoodMesh.primitive)
        return hoodMesh.indices.p&&hoodMesh.vertices.p;
    hoodMesh.Reset();
    hoodMesh.device=device;hoodMesh.resources=resources;hoodMesh.primitive=primitive;
    if(CreateHoodMesh(device,resources,primitive))return true;
    hoodMesh.indices.Reset();hoodMesh.vertices.Reset();
    return false;
}
bool HoodColorPass(IDirect3DDevice8* device){
    DWORD mask=0;
    ForegroundDepth::Ref<IDirect3DSurface8> target;
    if(FAILED(device->GetRenderState(D3DRS_COLORWRITEENABLE,&mask))||!(mask&7u)||
       FAILED(device->GetRenderTarget(target.Put()))||!target.p)return false;
    if(reinterpret_cast<std::uintptr_t>(target.p)==hoodDraw.target)return true;
    ForegroundDepth::Ref<IDirect3DSurface8> back;
    return SUCCEEDED(device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put()))&&target.p==back.p;
}
std::uintptr_t StaticVertices(std::uintptr_t geometry,unsigned batchVertices,unsigned batchPrimitives){
    std::uintptr_t engine=0,renderer=0,resources=0;
    std::uint32_t primitive=0;
    if(!Read(NativeProfile::Address(image,0x393DDC),engine)||!Read(engine+0x18AE,renderer)||
       !Read(renderer+0x20,resources)||!resources||!Read(geometry+0x68,primitive))return 0;
    for(unsigned i=0;i<16&&primitive;++i){
        const auto packet=resources+primitive;
        std::uint32_t format=0,vertices=0,indices=0,next=0;
        std::uint16_t count=0;
        if(!Read(packet,format)||format!=0x181||!Read(packet+8,next)||next==primitive||
           !Read(packet+0xE,count)||!Read(packet+0x38,indices))return 0;
        if(count==batchVertices&&indices==batchPrimitives+4&&Read(packet+0x14,vertices)&&vertices)
            return resources+vertices;
        primitive=next;
    }
    return 0;
}
bool PrepareAugVertices(IDirect3DDevice8* device){
    const auto source=StaticVertices(handleModel,kAugVertices,kAugStripPrimitives);
    if(!source)return false;
    if(augMesh.replacement.p&&augMesh.device==device&&augMesh.source==source&&augMesh.travel==handleTravel)return true;
    std::array<AugVertex,kAugVertices> vertices;
    if(!Read(source,vertices))return false;
    for(unsigned i=kHandleFirst;i<kHandleEnd;++i){
        auto& p=vertices[i].position;
        if(!NativeCameraMath::Finite(p)||p.x< -4.40f||p.x> -1.39f||p.y<3.97f||p.y>6.12f||p.z<17.21f||p.z>19.82f)return false;
        p.z-=handleTravel;
    }
    constexpr DWORD fvf=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1;
    if(augMesh.device!=device||!augMesh.replacement.p){
        if(FAILED(device->CreateVertexBuffer(sizeof(vertices),D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,
            fvf,D3DPOOL_DEFAULT,augMesh.replacement.Put())))return false;
        augMesh.device=device;
    }
    BYTE* data=nullptr;
    if(FAILED(augMesh.replacement.p->Lock(0,sizeof(vertices),&data,D3DLOCK_DISCARD)))return false;
    std::memcpy(data,vertices.data(),sizeof(vertices));
    if(FAILED(augMesh.replacement.p->Unlock()))return false;
    augMesh.source=source;augMesh.travel=handleTravel;
    return true;
}
bool PrepareWaltherVertices(IDirect3DDevice8* device,unsigned count,unsigned strips){
    // A magazine can span two independent material batches. The indices
    // refer to welded components of the installed native receiver model.
    unsigned first=0,end=0;
    const bool bolt=count==124&&strips==150&&walther.boltTravel>0.f;
    if(bolt){first=76;end=124;}
    else if(walther.removeMagazine&&count==440&&strips==570){first=400;end=416;}
    else if(walther.removeMagazine&&count==44&&strips==74){first=36;end=44;}
    else return false;
    const auto source=StaticVertices(walther.geometry,count,strips);
    if(!source)return false;
    std::array<AugVertex,440> vertices;
    const auto bytes=count*sizeof(AugVertex);
    SIZE_T copied=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(source),vertices.data(),bytes,&copied)||copied!=bytes)return false;
    const NativeCameraMath::Vec3 collapsed=vertices[first].position;
    const auto transform=[](NativeCameraMath::Basis basis,NativeCameraMath::Vec3 p){
        using namespace NativeCameraMath;
        return Add(Add(Scale(basis.right,p.x),Scale(basis.up,p.y)),Scale(basis.forward,p.z));
    };
    for(unsigned i=first;i<end;++i){
        auto& vertex=vertices[i];auto& p=vertex.position;
        if(!NativeCameraMath::Finite(p)||p.x< -8.f||p.x>2.2f||p.z< -8.f||p.z>2.2f||
           (bolt?(p.y< -59.5f||p.y> -52.f):(p.y< -66.8f||p.y> -58.f)))return false;
        if(bolt)p.y-=walther.boltTravel;
        else if(walther.carryMagazine){
            p=NativeCameraMath::Add(walther.magazine.position,transform(walther.magazine.basis,p));
            vertex.normal=transform(walther.magazine.basis,vertex.normal);
        }else p=collapsed;
    }
    // Reuse the same default-pool storage as the AUG. DISCARD keeps already
    // queued draws valid when the second magazine material uses it.
    constexpr DWORD fvf=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1;
    if(augMesh.device!=device||!augMesh.replacement.p){
        if(FAILED(device->CreateVertexBuffer(sizeof(AugVertex)*kAugVertices,D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,
            fvf,D3DPOOL_DEFAULT,augMesh.replacement.Put())))return false;
        augMesh.device=device;
    }
    BYTE* data=nullptr;
    if(FAILED(augMesh.replacement.p->Lock(0,bytes,&data,D3DLOCK_DISCARD)))return false;
    if(!data){augMesh.replacement.p->Unlock();return false;}
    std::memcpy(data,vertices.data(),bytes);
    augMesh.source=0;
    return SUCCEEDED(augMesh.replacement.p->Unlock());
}
void CollectHoodOwner(std::uintptr_t player){
    hoodPlayer=hoodGeometry=helmetRoot=0;
    const auto read=[](auto at,auto& value){return Read(at,value);};
    std::uintptr_t geometry=0,owner=0;
    if(protectiveHoodEnabled&&Read(player+8,geometry)&&Read(geometry+0x54,owner)&&owner==player){
        hoodPlayer=player;
        if(NativeBody::ProtectiveHood(player,read))hoodGeometry=geometry;
        // Native ChangeClothes stores a separate garment reference at
        // +14CF before attaching its geometry to the player's skeleton.
        std::uint32_t garment=0;
        if(NativeBody::RescueHelmet(player,read)||(Read(player+0x14CF,garment)&&garment))
            helmetRoot=geometry;
    }
}
void CollectRoots(){
    rootsReady=true;roots={};flowerBoxes={};
    std::uintptr_t data=0,player=0,vtable=0;std::uint32_t mode=0;
    if(!Read(NativeProfile::Address(image,kData),data)||!data||!Read(data+8,player)||!player||
       !Read(player,vtable)||vtable!=NativeProfile::Address(image,kPlayerVtable))return;
    CollectHoodOwner(player);
    const auto read=[](auto at,auto& value){return Read(at,value);};
    for(unsigned side=0;side<flowerBoxes.size();++side){
        const auto hand=player+(side?0x3AC:0x344);
        std::uint32_t reference=0,owner=0;
        std::uintptr_t table=0,geometry=0,entity=0;
        if(!Read(hand+0x51,reference))continue;
        const auto item=Resolve(reference);
        if(Read(item,table)&&table==NativeProfile::Address(image,0x317D88)&&
           NativeReference::ItemTemplateIs(item,"Item_FlowerBox_01",read,Resolve)&&
           Read(item+0x50,owner)&&Resolve(owner)==player&&Read(item+8,geometry)&&
           Read(geometry+0x54,entity)&&entity==item)flowerBoxes[side]=geometry;
    }
    if(!enabled.load())return;
    if(Read(player+0x1413,mode)&&mode==1)roots.Collect(player,read,Resolve);
    // A carried box is a scene pickup, including when the native renderer
    // submits the textured child in its world/alpha material pass.
    if(readCarried){
        NativeForegroundDepth::CarriedReferences references{};
        readCarried(player,references);
        for(unsigned side=0;side<roots.ammo.size();++side){
            const auto reference=references.ammo[side];
            const auto box=reference?Resolve(reference):0;
            std::uint32_t owner=0;
            std::uintptr_t geometry=0,entity=0;
            if(box&&Read(box+0x50,owner)&&Resolve(owner)==player&&Read(box+8,geometry)&&
               Read(geometry+0x54,entity)&&entity==box)roots.ammo[side]=geometry;
            const auto actor=Resolve(references.dragged[side]);
            if(actor&&actor!=player&&Read(actor+8,geometry)&&Read(geometry+0x54,entity)&&entity==actor)
                roots.dragged[side]=geometry;
        }
    }
    // The native sniper camera switches the player to mode 2.
    if(NativeScope::Active()){
        const auto scope=NativeScope::Snapshot();
        roots.optic=NativeOpticOwned::Scope(image,player,scope.controller,read,Resolve);
    }
}
bool HeldFlowerPart(std::uintptr_t geometry){
    if(!flowerBoxes[0]&&!flowerBoxes[1])return false;
    for(unsigned depth=0;depth<16&&geometry;++depth){
        if(geometry==flowerBoxes[0]||geometry==flowerBoxes[1])return true;
        if(!Read(geometry+0x50,geometry))return false;
    }
    return false;
}
unsigned OwnedScope(void* manager,std::uintptr_t entry){
    if((!enabled.load()&&!protectiveHoodEnabled)||!drawHooks.load()||!VRBridge::Requested()||!VRBridge::Ready())return 0;
    const auto geometry=DrawGeometry(entry);
    if(!geometry)return 0;
    if(!rootsReady)CollectRoots();
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto kind=enabled.load()?ownership.Classify(roots,geometry,read):0u;
    drawFlowerBox=(kind==2||!enabled.load())&&HeldFlowerPart(geometry);
    const bool helmet=NativeProtectiveHood::FireHelmetPart(geometry,helmetRoot,read,kind==2);
    const bool hoodCandidate=geometry==hoodGeometry||helmet;
    if(!kind&&!hoodCandidate)return 0;
    // This exact native scope-model instance is camera-owned, including its
    // depth/mask passes. Never replay it into the player's world-depth repair.
    if(kind==3)return NativeScope::Active()&&!NativeCamera::MenuActive()&&
        !NativeCamera::CinematicActive()?3:0;
    const auto frame=NativeCamera::CurrentFrame();NativeCameraMath::CameraPose view;
    std::uintptr_t renderer=0,target=0;const auto at=reinterpret_cast<std::uintptr_t>(manager);
    if(!frame.cameraApplied||!frame.projectionApplied||
       (frame.actionView&&!frame.firstPersonDialog&&!frame.firstPersonAction)||NativeCamera::PanelActive()||
       NativeCamera::MenuActive()||NativeCamera::CinematicActive()||
       !Read(at+kManagerView,view)||!NativeHeadSkinView::Matches(view,frame.eyePose)||
       !Read(at+kManagerRenderer,renderer)||!NativeHeadSkinView::SceneTarget(image,renderer,read,target))return 0;
    if(hoodCandidate&&NativeVisibility::ActiveForDraw(hoodPlayer))hoodDraw={geometry,target,helmet};
    if(frame.actionView||!kind)return 0;
    sceneColor=target;return kind;
}
std::uintptr_t __fastcall DispatchHook(void* manager,void*,std::uintptr_t entry,std::uintptr_t options){
    const auto previousHood=hoodDraw;hoodDraw={};
    const bool previousFlower=drawFlowerBox;drawFlowerBox=false;
    const auto previous=owned;owned=OwnedScope(manager,entry);
    const bool previousCutout=cuttingOutEquipment;
    const bool previousHandle=drawHandle,previousWalther=drawWalther,previousMagazine=drawHiddenMagazine;
    cuttingOutEquipment=equipmentCutout.consume&&drawHooks.load()&&equipmentCutout.consume(entry);
    if(!handleSampled){
        handleSampled=true;
        if(!handleMotion||!handleMotion(handleModel,handleTravel))handleModel=0;
        if(!waltherMotion||!waltherMotion(walther))walther={};
        hiddenMagazines=NativeReload::HiddenMagazines();
    }
    const auto model=handleModel||walther.geometry||hiddenMagazines[0]||hiddenMagazines[1]?DrawGeometry(entry):0;
    drawHandle=handleModel&&model==handleModel;
    drawWalther=walther.geometry&&model==walther.geometry;
    // The native material queue has already captured its active bit, so
    // changing BaseGeom's visibility during pose submission cannot remove
    // this old draw. Skip only the detached magazine's exact cached geometry.
    drawHiddenMagazine=model&&(model==hiddenMagazines[0]||model==hiddenMagazines[1]);
    // This held prop's original material leaves GPU state behind that
    // washes out the subsequent world composite. Keep its textured draw
    // and restore only the pixel state. The next material reuses the
    // current model and vertex state to draw the rest of the package.
    const bool saved=drawFlowerBox&&!previousFlower&&liveDrawDevice&&propMaterial.Capture(liveDrawDevice);
    const auto result=originalDispatch(manager,entry,options);
    if(saved)propMaterial.Restore();
    drawFlowerBox=previousFlower;
    drawHandle=previousHandle;drawWalther=previousWalther;drawHiddenMagazine=previousMagazine;cuttingOutEquipment=previousCutout;
    hoodDraw=previousHood;owned=previous;return result;
}
template<class Draw>HRESULT DrawEquipmentCutout(IDirect3DDevice8* device,Draw draw){
    // The stock equipment textures bake their plate at alpha 0x42.
    constexpr D3DRENDERSTATETYPE states[]={D3DRS_ALPHATESTENABLE,D3DRS_ALPHAFUNC,D3DRS_ALPHAREF};
    constexpr DWORD cutout[]={TRUE,D3DCMP_GREATER,0x50};
    DWORD saved[3]{};
    for(unsigned i=0;i<3;++i)if(FAILED(device->GetRenderState(states[i],&saved[i])))return draw();
    for(unsigned i=0;i<3;++i)if(FAILED(device->SetRenderState(states[i],cutout[i]))){
        for(unsigned n=0;n<i;++n)device->SetRenderState(states[n],saved[n]);
        return draw();
    }
    DWORD colorOp=0,colorArg=0;
    const bool brighten=SUCCEEDED(device->GetTextureStageState(0,D3DTSS_COLOROP,&colorOp))&&
        colorOp==D3DTOP_MODULATE&&SUCCEEDED(device->GetTextureStageState(0,D3DTSS_COLORARG1,&colorArg))&&
        colorArg==D3DTA_TEXTURE&&SUCCEEDED(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE2X));
    const auto result=draw();
    if(brighten)device->SetTextureStageState(0,D3DTSS_COLOROP,colorOp);
    for(unsigned i=0;i<3;++i)device->SetRenderState(states[i],saved[i]);
    return result;
}
template<bool RestoreVertexBindings=false,class Draw>HRESULT DrawHook(IDirect3DDevice8* device,unsigned primitives,Draw draw){
    if(drawHiddenMagazine)return D3D_OK;
    if(cuttingOutEquipment)return DrawEquipmentCutout(device,draw);
    if(insideDraw||!enabled.load()||!drawHooks.load())return draw();
    insideDraw=true;
    if(owned==3){
        const auto result=OpticOverlayDepth::DrawCall(device,draw);
        insideDraw=false;return result;
    }
    auto* expected=reinterpret_cast<IDirect3DSurface8*>(sceneColor);
    // Only native fullscreen effect quads are shader candidates. No shader
    // reads, state queries or CPU texture transfers on ordinary world draws.
    if(primitives==2&&expected)repair.Observe(device,expected);
    const bool carried=roots.dragged[0]||roots.dragged[1]||roots.ammo[0]||roots.ammo[1];
    const bool depthCandidate=owned==4||owned==5||(owned==1&&carried);
    DWORD mask=0;
    bool writeDepth=false,carriedCandidate=false;
    ForegroundDepth::Ref<IDirect3DSurface8> depth;
    if(depthCandidate&&expected&&SUCCEEDED(device->GetRenderState(D3DRS_COLORWRITEENABLE,&mask))&&(mask&7u)==7u){
        ForegroundDepth::Ref<IDirect3DSurface8> target,back;
        const bool color=SUCCEEDED(device->GetRenderTarget(target.Put()))&&target.p&&
            (target.p==expected||(SUCCEEDED(device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put()))&&target.p==back.p));
        writeDepth=color&&SUCCEEDED(device->GetDepthStencilSurface(depth.Put()))&&depth.p;
        if(writeDepth&&!sceneDepth.p&&target.p==expected)sceneDepth.Retain(depth.p);
        carriedCandidate=writeDepth&&owned>=4&&target.p==expected;
    }
    HRESULT result;
    if(writeDepth){
        result=ForegroundDepth::DrawCarriedGeometry(device,mask,owned==4,draw);
        if(SUCCEEDED(result)){
            if(carriedCandidate){
                const auto frame=NativeCamera::CurrentFrame();
                carriedScene={expected,frame.pair,frame.eye};
                if(carriedDepth.p!=depth.p)carriedDepth.Retain(depth.p);
            }
            if(owned==5)++draggedDepthDraws;
            if(owned==4)++opaqueAmmoDraws;
        }
    }else if(owned&&expected&&owned<4){
        if(!sceneDepth.p){
            ForegroundDepth::Ref<IDirect3DSurface8> target;
            if(SUCCEEDED(device->GetRenderTarget(target.Put()))&&target.p==expected)
                device->GetDepthStencilSurface(sceneDepth.Put());
        }
        result=sceneDepth.p?ForegroundDepth::DrawWithWorldDepth(device,draw):draw();
    }else result=draw();
    if(SUCCEEDED(result)&&owned&&owned<5&&expected){
        if(owned==1)++bodyDraws;else ++itemDraws;
        NativePerf::Measure measure(NativePerf::StageMetric(NativePerf::Stage::ForegroundRepair));
        if(repair.Replay(device,expected,draw,RestoreVertexBindings)&&owned!=1)++itemReplayed;
    }
    insideDraw=false;return result;
}
std::uintptr_t CompositeQuadCaller(ContractsProfile::Id profile){
    switch(profile){
        case ContractsProfile::Id::Legacy174:return kCompositeQuad174;
        case ContractsProfile::Id::Steam175:return kCompositeQuad175;
        default:return 0;
    }
}
HRESULT STDMETHODCALLTYPE DPCall(IDirect3DDevice8* d,D3DPRIMITIVETYPE t,UINT first,UINT n){
    if(hoodDraw.helmet&&!insideDraw&&HoodColorPass(d)){++protectiveHoodDraws;return D3D_OK;}
    const auto draw=[&]{return dp(d,t,first,n);};
    if(carriedScene.color&&carriedDepth.p&&!owned&&!insideDraw&&!cuttingOutEquipment&&image&&
       t==D3DPT_TRIANGLESTRIP&&!first&&n==2){
        const auto rva=CompositeQuadCaller(NativeProfile::Selected());
        DWORD comparison=0;
        if(rva&&reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==image+rva&&
           SUCCEEDED(d->GetRenderState(D3DRS_ZFUNC,&comparison))&&comparison==D3DCMP_GREATER){
            const auto frame=NativeCamera::CurrentFrame();
            // The native fullscreen z=.95 quad replaces nearer scene depth
            // just before the skinned arms. Its RGB pass still uses its stock
            // comparison and blend. Keep scene Z for both hands.
            if(carriedScene.pair==frame.pair&&carriedScene.eye==frame.eye&&
               frame.cameraApplied&&frame.projectionApplied&&!frame.actionView){
                bool preserved=false;
                const auto result=ForegroundDepth::DrawColorPreservingDepth(d,carriedScene.color,carriedDepth.p,draw,&preserved);
                if(preserved)++preservedCarriedComposites;
                return result;
            }
        }
    }
    return DrawHook(d,n,draw);
}
HRESULT STDMETHODCALLTYPE DIPCall(IDirect3DDevice8* d,D3DPRIMITIVETYPE t,UINT min,UINT vertices,UINT first,UINT n){
    liveDrawDevice=d;
    if(hoodDraw.helmet&&!insideDraw&&HoodColorPass(d)){++protectiveHoodDraws;return D3D_OK;}
    const auto draw=[&]{return dip(d,t,min,vertices,first,n);};
    using namespace NativeProtectiveHood;
    const bool visor=vertices==VisorVertices&&n==VisorPrimitives;
    const bool suitBody=vertices==BodyVertices&&n==BodyPrimitives;
    if(hoodDraw.geometry&&!insideDraw&&!min&&t==D3DPT_TRIANGLESTRIP&&(visor||suitBody)&&HoodColorPass(d)&&
       PrepareHoodMesh(d,hoodDraw.geometry)){
        if(visor){++protectiveHoodDraws;return D3D_OK;}
        ForegroundDepth::Ref<IDirect3DVertexBuffer8> stream;
        ForegroundDepth::Ref<IDirect3DIndexBuffer8> original;
        UINT stride=0,base=0;
        if(SUCCEEDED(d->GetStreamSource(0,stream.Put(),&stride))&&stream.p&&stride==sizeof(Vertex)&&
           SUCCEEDED(d->GetIndices(original.Put(),&base))&&original.p&&
           SUCCEEDED(d->SetStreamSource(0,hoodMesh.vertices.p,stride))){
            const bool bound=SUCCEEDED(d->SetIndices(hoodMesh.indices.p,0));
            const auto result=bound?DrawHook(d,SealedTriangles,[&]{return dip(d,D3DPT_TRIANGLELIST,0,SealedVertices,0,SealedTriangles);}):
                D3DERR_INVALIDCALL;
            if(bound)d->SetIndices(original.p,base);
            d->SetStreamSource(0,stream.p,stride);
            if(SUCCEEDED(result)){++protectiveHoodDraws;return result;}
        }
    }
    const bool aug=drawHandle&&vertices==kAugVertices&&n==kAugStripPrimitives;
    const bool wa=drawWalther&&((walther.removeMagazine&&((vertices==440&&n==570)||(vertices==44&&n==74)))||
                                (walther.boltTravel>0.f&&vertices==124&&n==150));
    if((!aug&&!wa)||t!=D3DPT_TRIANGLESTRIP||min)return DrawHook(d,n,draw);
    ForegroundDepth::Ref<IDirect3DVertexBuffer8> stream;
    ForegroundDepth::Ref<IDirect3DIndexBuffer8> indices;
    UINT stride=0,base=0;DWORD fvf=0;
    if(FAILED(d->GetVertexShader(&fvf))||fvf!=(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1)||
       FAILED(d->GetStreamSource(0,stream.Put(),&stride))||!stream.p||stride!=sizeof(AugVertex)||
       FAILED(d->GetIndices(indices.Put(),&base))||!indices.p||!(aug?PrepareAugVertices(d):PrepareWaltherVertices(d,vertices,n))||
       FAILED(d->SetStreamSource(0,augMesh.replacement.p,stride)))return DrawHook(d,n,draw);
    const bool bound=SUCCEEDED(d->SetIndices(indices.p,0));
    const auto result=bound?DrawHook(d,n,draw):D3DERR_INVALIDCALL;
    if(bound)d->SetIndices(indices.p,base);
    d->SetStreamSource(0,stream.p,stride);
    return SUCCEEDED(result)?result:DrawHook(d,n,draw);
}
HRESULT STDMETHODCALLTYPE DPUPCall(IDirect3DDevice8* d,D3DPRIMITIVETYPE t,UINT n,const void* vertices,UINT stride){return DrawHook<true>(d,n,[&]{return dpup(d,t,n,vertices,stride);});}
HRESULT STDMETHODCALLTYPE DIPUPCall(IDirect3DDevice8* d,D3DPRIMITIVETYPE t,UINT min,UINT vertices,UINT n,const void* indices,D3DFORMAT format,const void* data,UINT stride){return DrawHook<true>(d,n,[&]{return dipup(d,t,min,vertices,n,indices,format,data,stride);});}
}
namespace NativeForegroundDepth {
bool Install(bool requested,Log log,EquipmentCutout hud,HandleMotion motion,WaltherMotion receiver,ReadCarried carried,bool protectiveHood){
    enabled=requested;equipmentCutout=hud;handleMotion=motion;waltherMotion=receiver;readCarried=carried;logger=log;
    protectiveHoodEnabled=protectiveHood;
    if((!requested&&!hud.consume&&!motion&&!receiver&&!protectiveHood)||nativeHook.load())return true;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char signature[]={0x8B,0x54,0x24,4,0x8B,0x42,8,0x85,0xC0,0x74,0x21,0x8B,0x40,0x18,0x85,0xC0,0x74,0x1A,0x56,0x8B,0x30,0x57,0x8B,0xB9};
    if(!NativeProfile::Match(image,kDispatch,signature,sizeof(signature))){
        if(log)log("Foreground depth: native dispatcher signature differs; repair disabled.");enabled=false;return false;}
    const auto target=reinterpret_cast<void*>(NativeProfile::Address(image,kDispatch));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&DispatchHook),reinterpret_cast<void**>(&originalDispatch))!=MH_OK){enabled=false;return false;}
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);enabled=false;return false;}
    nativeHook=true;return true;
}
void AttachDeviceHooks(IDirect3DDevice8* device){
    if((!enabled.load()&&!equipmentCutout.consume&&!handleMotion&&!waltherMotion&&!protectiveHoodEnabled)||
       !nativeHook.load()||drawHooks.load()||!device)return;
    auto** table=*reinterpret_cast<void***>(device);void* targets[4]{};unsigned created=0;
    void* detours[]={reinterpret_cast<void*>(&DPCall),reinterpret_cast<void*>(&DIPCall),reinterpret_cast<void*>(&DPUPCall),reinterpret_cast<void*>(&DIPUPCall)};
    void** originals[]={reinterpret_cast<void**>(&dp),reinterpret_cast<void**>(&dip),reinterpret_cast<void**>(&dpup),reinterpret_cast<void**>(&dipup)};
    bool ok=true;
    for(unsigned i=0;i<4;++i){targets[i]=table[70+i];if(MH_CreateHook(targets[i],detours[i],originals[i])!=MH_OK){ok=false;break;}++created;}
    if(ok)for(unsigned i=0;i<4;++i)if(MH_EnableHook(targets[i])!=MH_OK){ok=false;break;}
    if(!ok){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}enabled=false;}
    drawHooks=ok;
    if(ok&&equipmentCutout.ready)equipmentCutout.ready();
    if(logger){
        if(!ok)logger("Native D3D8 draw hooks unavailable.");
        else if(enabled.load())logger("Foreground depth GPU repair installed for owned body/items; owned sniper overlay depth isolated; native fog remains active.");
        else logger("Equipment HUD cutout installed.");
    }
}
void Boundary(){owned=0;sceneColor=0;sceneDepth.Reset();rootsReady=false;flowerBoxes={};ownership.Clear();repair.Boundary();
    carriedScene={};carriedDepth.Reset();
    hiddenMagazines={};drawHiddenMagazine=false;
    handleSampled=drawHandle=drawWalther=false;handleModel=0;walther={};hoodDraw={};hoodPlayer=hoodGeometry=helmetRoot=0;}
IDirect3DSurface8* SceneDepth(){return sceneDepth.p;}
void Reset(){repair.Reset();augMesh.replacement.Reset();augMesh.source=0;
    hoodMesh.Reset();propMaterial.Reset();liveDrawDevice=nullptr;Boundary();}
Stats Snapshot(){return {enabled.load(),nativeHook.load(),drawHooks.load(),bodyDraws.load(),itemDraws.load(),
    itemReplayed.load(),repair.Snapshot(),protectiveHoodDraws.load(),draggedDepthDraws.load(),opaqueAmmoDraws.load(),
    preservedCarriedComposites.load()};}
}

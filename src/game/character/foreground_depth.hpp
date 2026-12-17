#pragma once
#include <windows.h>
#include <d3d8.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>

// Contracts' screen-space effects sample a separate scene-depth image. Owned
// first-person geometry is absent from that image. Replay only verified opaque
// foreground geometry into its near-depth coverage, using the current scene Z
// buffer. All work stays on the GPU; native scene colors/effects are unchanged.
namespace ForegroundDepth {
template<class Draw> HRESULT DrawWithWorldDepth(IDirect3DDevice8* device,Draw draw){
    DWORD depth=0,comparison=0;
    if(FAILED(device->GetRenderState(D3DRS_ZENABLE,&depth))||
       FAILED(device->GetRenderState(D3DRS_ZFUNC,&comparison))||
       (depth&&comparison!=D3DCMP_ALWAYS))return draw();
    if(!depth&&FAILED(device->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE)))return draw();
    const bool changed=SUCCEEDED(device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
    if(!changed&&!depth)device->SetRenderState(D3DRS_ZENABLE,depth);
    const auto result=draw();
    if(changed){
        device->SetRenderState(D3DRS_ZFUNC,comparison);
        if(!depth)device->SetRenderState(D3DRS_ZENABLE,depth);
    }
    return result;
}
// Exact native meshes share the live eye's depth, in either draw order.
// Alpha-tested actor materials keep their original coverage.
template<class Draw> HRESULT DrawCarriedGeometry(IDirect3DDevice8* device,DWORD mask,bool ammo,Draw draw){
    struct Setting{D3DRENDERSTATETYPE state;DWORD value,old=0;};
    Setting states[]{
        {D3DRS_ZENABLE,D3DZB_TRUE},{D3DRS_ZFUNC,D3DCMP_LESSEQUAL},{D3DRS_ZWRITEENABLE,TRUE},
        {D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_ALPHABLENDENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE}};
    const unsigned count=ammo?std::size(states):3u;
    for(unsigned i=0;i<count;++i)if(FAILED(device->GetRenderState(states[i].state,&states[i].old)))return draw();
    unsigned applied=0;
    for(;applied<count;++applied){
        auto& s=states[applied];
        if(s.value!=s.old&&FAILED(device->SetRenderState(s.state,s.value)))break;
    }
    DWORD shader=0,op=0,arg=0,factor=0;
    const bool fixedAmmo=applied==count&&ammo&&SUCCEEDED(device->GetPixelShader(&shader))&&!shader&&
        SUCCEEDED(device->GetRenderState(D3DRS_TEXTUREFACTOR,&factor))&&
        SUCCEEDED(device->GetTextureStageState(0,D3DTSS_ALPHAOP,&op))&&
        SUCCEEDED(device->GetTextureStageState(0,D3DTSS_ALPHAARG1,&arg));
    // Keep the stock RGB atlas, including its underside. Supply full alpha
    // to the fixed function combiner even where the atlas has empty alpha.
    if(fixedAmmo){
        device->SetRenderState(D3DRS_TEXTUREFACTOR,factor|0xff000000u);
        device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TFACTOR);
        device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
        device->SetRenderState(D3DRS_COLORWRITEENABLE,mask|D3DCOLORWRITEENABLE_ALPHA);
    }
    const auto result=draw();
    if(fixedAmmo){
        device->SetRenderState(D3DRS_COLORWRITEENABLE,mask);
        device->SetTextureStageState(0,D3DTSS_ALPHAOP,op);
        device->SetTextureStageState(0,D3DTSS_ALPHAARG1,arg);
        device->SetRenderState(D3DRS_TEXTUREFACTOR,factor);
    }
    while(applied){
        auto& s=states[--applied];
        if(s.value!=s.old)device->SetRenderState(s.state,s.old);
    }
    return result;
}
template<class T> struct Ref {
    T* p=nullptr;
    Ref()=default;Ref(const Ref&)=delete;Ref& operator=(const Ref&)=delete;
    ~Ref(){Reset();}
    T** Put(){Reset();return &p;}
    void Reset(){if(p){p->Release();p=nullptr;}}
    void Retain(T* value){if(value)value->AddRef();Reset();p=value;}
};
template<class Draw> HRESULT DrawColorPreservingDepth(IDirect3DDevice8* device,IDirect3DSurface8* expectedColor,
                                                     IDirect3DSurface8* expectedDepth,Draw draw,bool* preserved=nullptr){
    constexpr DWORD quad=D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1;
    DWORD enabled=0,write=0,comparison=0,vertex=0,pixel=0;
    if(!expectedColor||!expectedDepth||
       FAILED(device->GetRenderState(D3DRS_ZENABLE,&enabled))||enabled!=D3DZB_TRUE||
       FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE,&write))||!write||
       FAILED(device->GetRenderState(D3DRS_ZFUNC,&comparison))||comparison!=D3DCMP_GREATER||
       FAILED(device->GetVertexShader(&vertex))||vertex!=quad||
       FAILED(device->GetPixelShader(&pixel))||pixel)return draw();
    Ref<IDirect3DSurface8> target,depth;
    if(FAILED(device->GetRenderTarget(target.Put()))||target.p!=expectedColor||
       FAILED(device->GetDepthStencilSurface(depth.Put()))||depth.p!=expectedDepth||
       FAILED(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE)))return draw();
    const auto result=draw();
    device->SetRenderState(D3DRS_ZWRITEENABLE,write);
    if(preserved)*preserved=SUCCEEDED(result);
    return result;
}
inline bool DepthShaderCode(const DWORD* words,std::size_t count){
    // Native ps_1_1: RGB from t0, effect alpha from the scene-depth lookup.
    constexpr DWORD expected[]={0xffff0101,0x42,0xb00f0000,0x42,0xb00f0001,
        0x46,0xb00f0002,0xb0e40001,0x1,0x80070000,0xb0e40000,
        0x40000001,0x80080000,0xb0aa0002,0xffff};
    if(!words||!count)return false;
    std::size_t matched=0;
    for(std::size_t i=0;i<count;){
        const DWORD value=words[i++];
        if((value&0xffff)==0xfffe){const auto comment=std::size_t((value>>16)&0x7fff);
            if(comment>count-i)return false;i+=comment;continue;}
        if(matched>=std::size(expected)||value!=expected[matched++])return false;
    }
    return matched==std::size(expected);
}
struct Stats {std::uint64_t learned=0,replayed=0,skipped=0,failures=0;};
class Repair {
    Ref<IDirect3DDevice8> device;
    Ref<IDirect3DSurface8> depthImage,colorImage;
    DWORD shader=0,state=0;
    unsigned textures=0;
    std::uint64_t generation=1,effectGeneration=0;
    std::atomic<std::uint64_t> learned{0},replayed{0},skipped{0},failures{0};
    bool Bind(IDirect3DDevice8* next){
        if(!next)return false;
        if(device.p!=next){Reset();device.Retain(next);}
        return true;
    }
    static bool SameSize(const D3DSURFACE_DESC& a,const D3DSURFACE_DESC& b){
        return a.Width==b.Width&&a.Height==b.Height&&a.MultiSampleType==b.MultiSampleType;
    }
    static bool Color(const D3DSURFACE_DESC& desc){
        return (desc.Format==D3DFMT_A8R8G8B8||desc.Format==D3DFMT_X8R8G8B8)&&
            desc.Width>=16&&desc.Height>=16&&desc.MultiSampleType==D3DMULTISAMPLE_NONE;
    }
public:
    Repair()=default;Repair(const Repair&)=delete;Repair& operator=(const Repair&)=delete;
    ~Repair(){Reset();}
    void Reset(){
        if(device.p){if(shader)device.p->DeletePixelShader(shader);if(state)device.p->DeleteStateBlock(state);}
        shader=state=0;textures=0;depthImage.Reset();colorImage.Reset();device.Reset();effectGeneration=0;
    }
    void Boundary(){++generation;if(!generation)++generation;effectGeneration=0;}
    Stats Snapshot()const{return {learned.load(),replayed.load(),skipped.load(),failures.load()};}
    bool Observe(IDirect3DDevice8* next,IDirect3DSurface8* expectedColor){
        if(!expectedColor||!Bind(next))return false;
        DWORD active=0,size=0;
        if(FAILED(next->GetPixelShader(&active))||!active||
           FAILED(next->GetPixelShaderFunction(active,nullptr,&size))||!size||size%4||size>4096)return false;
        std::array<DWORD,1024> code{};
        if(FAILED(next->GetPixelShaderFunction(active,code.data(),&size))||size>sizeof(code)||!DepthShaderCode(code.data(),size/4))return false;
        Ref<IDirect3DSurface8> target,surface;Ref<IDirect3DBaseTexture8> texture;
        if(FAILED(next->GetRenderTarget(target.Put()))||target.p!=expectedColor||
           FAILED(next->GetTexture(1,texture.Put()))||!texture.p||texture.p->GetType()!=D3DRTYPE_TEXTURE||
           FAILED(static_cast<IDirect3DTexture8*>(texture.p)->GetSurfaceLevel(0,surface.Put()))||
           !surface.p||surface.p==target.p)return false;
        D3DSURFACE_DESC a{},b{};
        if(FAILED(target.p->GetDesc(&a))||FAILED(surface.p->GetDesc(&b))||!Color(a)||!Color(b)||
           !SameSize(a,b)||!(b.Usage&D3DUSAGE_RENDERTARGET))return false;
        if(depthImage.p!=surface.p||colorImage.p!=target.p){
            depthImage.Retain(surface.p);colorImage.Retain(target.p);++learned;
        }
        effectGeneration=generation;return true;
    }
    template<class Draw>bool Replay(IDirect3DDevice8* next,IDirect3DSurface8* expectedColor,Draw draw,bool restoreVertexBindings=false){
        if(!expectedColor||!Bind(next)||!depthImage.p||colorImage.p!=expectedColor||effectGeneration==generation){++skipped;return false;}
        const auto value=[&](D3DRENDERSTATETYPE key,DWORD& output){return SUCCEEDED(next->GetRenderState(key,&output));};
        DWORD z=0,zFunction=0,blend=0,source=0,destination=0,alphaTest=0,stencil=0,mask=0;
        if(!value(D3DRS_ZENABLE,z)||!value(D3DRS_ALPHABLENDENABLE,blend)||
           !value(D3DRS_SRCBLEND,source)||!value(D3DRS_DESTBLEND,destination)||
           !value(D3DRS_ZFUNC,zFunction)||!value(D3DRS_ALPHATESTENABLE,alphaTest)||!value(D3DRS_STENCILENABLE,stencil)||
           !value(D3DRS_COLORWRITEENABLE,mask)||z!=D3DZB_TRUE||alphaTest||stencil||(mask&7)!=7||
           (zFunction!=D3DCMP_LESS&&zFunction!=D3DCMP_LESSEQUAL)||
           (blend&&(source!=D3DBLEND_ONE||destination!=D3DBLEND_ZERO))){++skipped;return false;}
        Ref<IDirect3DSurface8> target,depth;D3DSURFACE_DESC a{},b{},c{};D3DVIEWPORT8 viewport{};DWORD originalShader=0;
        if(FAILED(next->GetRenderTarget(target.Put()))||target.p!=expectedColor||
           FAILED(next->GetDepthStencilSurface(depth.Put()))||!depth.p||
           FAILED(target.p->GetDesc(&a))||FAILED(depthImage.p->GetDesc(&b))||FAILED(depth.p->GetDesc(&c))||
           !Color(a)||!SameSize(a,b)||!SameSize(a,c)||FAILED(next->GetViewport(&viewport))||
           FAILED(next->GetPixelShader(&originalShader))){++skipped;return false;}
        if(!shader){constexpr DWORD code[]={0xffff0101,1,0x800f0000,0xa0e40000,0xffff};
            if(FAILED(next->CreatePixelShader(code,&shader))){++failures;return false;}}
        if(!textures){
            D3DCAPS8 caps{};
            if(FAILED(next->GetDeviceCaps(&caps))){++failures;return false;}
            textures=std::min<unsigned>(caps.MaxSimultaneousTextures,8);
        }
        struct StateChange {D3DRENDERSTATETYPE key;DWORD desired,previous;};
        StateChange settings[]={
            {D3DRS_COLORWRITEENABLE,15,mask},{D3DRS_FOGENABLE,FALSE,0},{D3DRS_ZWRITEENABLE,FALSE,0},
            {D3DRS_ZFUNC,D3DCMP_LESSEQUAL,zFunction},{D3DRS_ALPHABLENDENABLE,FALSE,blend}};
        std::array<Ref<IDirect3DBaseTexture8>,8> bindings;
        float previousColor[4]{};
        // Buffered draws retain the input bindings. Save only the states
        // modified by this replay. UP draws or unavailable getters still use
        // the full state block because UP changes stream and index bindings.
        bool fullState=restoreVertexBindings||!value(D3DRS_FOGENABLE,settings[1].previous)||
            !value(D3DRS_ZWRITEENABLE,settings[2].previous)||
            FAILED(next->GetPixelShaderConstant(0,previousColor,1));
        for(unsigned i=0;i<textures&&!fullState;++i)
            fullState=FAILED(next->GetTexture(i,bindings[i].Put()));
        if(fullState){
            if(!state){if(FAILED(next->CreateStateBlock(D3DSBT_ALL,&state))){++failures;return false;}}
            else if(FAILED(next->CaptureStateBlock(state))){++failures;return false;}
        }

        // Detach the depth image from the samplers before binding it as a
        // target. State blocks do not retain the render/depth target pair.
        HRESULT result=S_OK;
        for(unsigned i=0;i<textures&&SUCCEEDED(result);++i)
            if(fullState||bindings[i].p)result=next->SetTexture(i,nullptr);
        if(SUCCEEDED(result))result=next->SetRenderTarget(depthImage.p,depth.p);
        if(SUCCEEDED(result))result=next->SetViewport(&viewport);
        if(SUCCEEDED(result))result=next->SetPixelShader(shader);
        const float nearColor[4]{};
        if(SUCCEEDED(result))result=next->SetPixelShaderConstant(0,nearColor,1);
        for(const auto& setting:settings)
            if(SUCCEEDED(result)&&(fullState||setting.previous!=setting.desired))
                result=next->SetRenderState(setting.key,setting.desired);
        if(SUCCEEDED(result))result=draw();

        bool restored=SUCCEEDED(next->SetRenderTarget(target.p,depth.p));
        if(fullState)restored=SUCCEEDED(next->ApplyStateBlock(state))&&restored;
        // d3d8to9 restores D3D9 state blocks but keeps its D3D8 shader handle
        // separately. Restore through the public setter in either path.
        restored=SUCCEEDED(next->SetPixelShader(originalShader))&&restored;
        if(!fullState){
            restored=SUCCEEDED(next->SetPixelShaderConstant(0,previousColor,1))&&restored;
            for(const auto& setting:settings)
                if(setting.previous!=setting.desired)
                    restored=SUCCEEDED(next->SetRenderState(setting.key,setting.previous))&&restored;
            for(unsigned i=0;i<textures;++i)
                if(bindings[i].p)restored=SUCCEEDED(next->SetTexture(i,bindings[i].p))&&restored;
        }
        restored=SUCCEEDED(next->SetViewport(&viewport))&&restored;
        if(FAILED(result)||!restored){++failures;return false;}
        ++replayed;return true;
    }
};
}

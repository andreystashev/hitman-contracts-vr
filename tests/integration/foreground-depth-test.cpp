// Actual D3D8 foreground/effect pixels and state restoration, without a game
// or headset. Run each renderer in a separate x86 process.
#include "game/character/foreground_depth.hpp"
#include "game/character/optic_overlay_depth.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using ForegroundDepth::Ref;
namespace {
constexpr DWORD fogCode[]={0xffff0101,0x42,0xb00f0000,0x42,0xb00f0001,
    0x46,0xb00f0002,0xb0e40001,0x1,0x80070000,0xb0e40000,0x40000001,0x80080000,0xb0aa0002,0xffff};
struct Vertex {float x,y,z,rhw;DWORD color;};
struct EffectVertex {float x,y,z,rhw;DWORD color;float u,v,u1,v1;};
struct Scene {
    IDirect3DDevice8* device;
    Ref<IDirect3DTexture8> color,encodedDepth,fog,lut;
    Ref<IDirect3DSurface8> target,depthTarget,z;
    DWORD shader=0;unsigned width,height;
    Scene(IDirect3DDevice8* d,unsigned w,unsigned h):device(d),width(w),height(h){
        for(auto* image:{&color,&encodedDepth})assert(SUCCEEDED(d->CreateTexture(w,h,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,image->Put())));
        assert(SUCCEEDED(color.p->GetSurfaceLevel(0,target.Put())));assert(SUCCEEDED(encodedDepth.p->GetSurfaceLevel(0,depthTarget.Put())));
        assert(SUCCEEDED(d->CreateDepthStencilSurface(w,h,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,z.Put())));
        assert(SUCCEEDED(d->CreateTexture(2,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,fog.Put())));
        assert(SUCCEEDED(d->CreateTexture(2,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,lut.Put())));
        D3DLOCKED_RECT lock{};assert(SUCCEEDED(fog.p->LockRect(0,&lock,nullptr,0)));auto* pixels=static_cast<DWORD*>(lock.pBits);pixels[0]=pixels[1]=0xff2040c0;fog.p->UnlockRect(0);
        assert(SUCCEEDED(lut.p->LockRect(0,&lock,nullptr,0)));pixels=static_cast<DWORD*>(lock.pBits);pixels[0]=0;pixels[1]=0xffffffff;lut.p->UnlockRect(0);
        assert(SUCCEEDED(d->CreatePixelShader(fogCode,&shader)));
    }
    ~Scene(){if(shader)device->DeletePixelShader(shader);}
    void Bind(){assert(SUCCEEDED(device->SetRenderTarget(target.p,z.p)));D3DVIEWPORT8 vp{0,0,width,height,0,1};assert(SUCCEEDED(device->SetViewport(&vp)));}
    void Clear(){
        for(unsigned stage=0;stage<4;++stage)device->SetTexture(stage,nullptr);
        assert(SUCCEEDED(device->SetRenderTarget(depthTarget.p,z.p)));assert(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xffffffff,1,0)));
        Bind();assert(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff00c040,1,0)));
        device->SetVertexShader(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);device->SetPixelShader(0);
        device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
        device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
        device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
        device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_FOGENABLE,FALSE);
        device->SetRenderState(D3DRS_ZENABLE,TRUE);device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);device->SetRenderState(D3DRS_STENCILENABLE,FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE,7);
    }
    HRESULT Quad(float left,float top,float right,float bottom,float depth,DWORD colorValue){
        const Vertex vertices[]={{left,top,depth,1,colorValue},{right,top,depth,1,colorValue},{left,bottom,depth,1,colorValue},{right,bottom,depth,1,colorValue}};
        return device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(Vertex));
    }
    void EffectState(){
        device->SetPixelShader(shader);device->SetVertexShader(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX2);
        device->SetTexture(0,fog.p);device->SetTexture(1,encodedDepth.p);device->SetTexture(2,lut.p);
        for(unsigned stage=0;stage<3;++stage){device->SetTextureStageState(stage,D3DTSS_ADDRESSU,D3DTADDRESS_CLAMP);device->SetTextureStageState(stage,D3DTSS_ADDRESSV,D3DTADDRESS_CLAMP);
            device->SetTextureStageState(stage,D3DTSS_MINFILTER,D3DTEXF_POINT);device->SetTextureStageState(stage,D3DTSS_MAGFILTER,D3DTEXF_POINT);device->SetTextureStageState(stage,D3DTSS_MIPFILTER,D3DTEXF_NONE);}
        device->SetRenderState(D3DRS_ZENABLE,FALSE);device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
    }
    void Effect(){EffectState();const float right=float(width)-.5f,bottom=float(height)-.5f;
        const EffectVertex vertices[]={{-.5f,-.5f,0,1,0xffffffff,0,0,0,0},{right,-.5f,0,1,0xffffffff,1,0,1,0},
            {-.5f,bottom,0,1,0xffffffff,0,1,0,1},{right,bottom,0,1,0xffffffff,1,1,1,1}};
        assert(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(EffectVertex))));}
    DWORD Pixel(IDirect3DSurface8* source,unsigned x,unsigned y,DWORD mask=0xffffff){
        Ref<IDirect3DSurface8> image;assert(SUCCEEDED(device->CreateImageSurface(width,height,D3DFMT_A8R8G8B8,image.Put())));
        assert(SUCCEEDED(device->CopyRects(source,nullptr,0,image.p,nullptr)));D3DLOCKED_RECT locked{};assert(SUCCEEDED(image.p->LockRect(&locked,nullptr,D3DLOCK_READONLY)));
        DWORD value=0;std::memcpy(&value,static_cast<const unsigned char*>(locked.pBits)+y*locked.Pitch+x*4,4);image.p->UnlockRect();return value&mask;
    }
};
void CheckCarried(IDirect3DDevice8* d,unsigned width,unsigned height){
    Scene scene(d,width,height);
    const auto body=[&]{return scene.Quad(width*.3f,0,width*.7f,float(height),.4f,0xffae8632);};
    const auto arm=[&]{return scene.Quad(0,height*.35f,float(width),height*.65f,.6f,0xff7092b0);};
    for(const bool bodyFirst:{false,true}){
        assert(SUCCEEDED(d->BeginScene()));scene.Clear();
        assert(SUCCEEDED(scene.Quad(0,0,width*.2f,float(height),.2f,0xff234034)));
        d->SetRenderState(D3DRS_ZENABLE,FALSE);d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
        for(bool actor:{bodyFirst,!bodyFirst})
            assert(SUCCEEDED(ForegroundDepth::DrawCarriedGeometry(d,7,false,[&]{return actor?body():arm();})));
        const auto pack=[&]{return scene.Quad(width*.4f,height*.4f,width*.6f,height*.6f,.3f,0x00c26a28);};
        assert(SUCCEEDED(ForegroundDepth::DrawCarriedGeometry(d,7,true,pack)));
        DWORD value=1;
        assert(SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE,&value))&&value==FALSE);
        assert(SUCCEEDED(d->GetRenderState(D3DRS_ZWRITEENABLE,&value))&&value==FALSE);
        assert(SUCCEEDED(d->GetRenderState(D3DRS_COLORWRITEENABLE,&value))&&value==7);
        assert(SUCCEEDED(d->GetTextureStageState(0,D3DTSS_ALPHAARG1,&value))&&value==D3DTA_DIFFUSE);
        assert(SUCCEEDED(d->EndScene()));
        assert(scene.Pixel(scene.target.p,width/2,height/2,0xffffffff)==0xffc26a28);
        assert(scene.Pixel(scene.target.p,width*2/3,height/2)==0xae8632);
        assert(scene.Pixel(scene.target.p,width*3/4,height/2)==0x7092b0);
        assert(scene.Pixel(scene.target.p,width/8,height/2)==0x234034);
    }
    Ref<IDirect3DSurface8> back;
    assert(SUCCEEDED(d->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put())));
    assert(SUCCEEDED(d->SetRenderTarget(back.p,nullptr)));
}
void CheckForegroundComposite(IDirect3DDevice8* d,unsigned width,unsigned height){
    Scene scene(d,width,height);
    struct CompositeVertex {Vertex vertex;float u,v;};
    constexpr DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1;
    constexpr float reset=.95f;
    constexpr DWORD tint=0xff080000;
    const CompositeVertex vertices[]={
        {{0,0,reset,1,tint},0,0},{{float(width),0,reset,1,tint},1,0},
        {{0,float(height),reset,1,tint},0,1},{{float(width),float(height),reset,1,tint},1,1}};
    Ref<IDirect3DVertexBuffer8> stream;
    assert(SUCCEEDED(d->CreateVertexBuffer(sizeof(vertices),D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,stream.Put())));
    BYTE* data=nullptr;
    assert(SUCCEEDED(stream.p->Lock(0,sizeof(vertices),&data,0)));
    std::memcpy(data,vertices,sizeof(vertices));assert(SUCCEEDED(stream.p->Unlock()));
    for(bool preserve:{false,true}){
        assert(SUCCEEDED(d->BeginScene()));scene.Clear();
        assert(SUCCEEDED(scene.Quad(width*.125f,0,width*.375f,float(height),.35f,0xffae8632)));
        assert(SUCCEEDED(scene.Quad(width*.5f,0,width*.75f,float(height),.45f,0xffc26a28)));
        assert(SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_GREATER)));
        assert(SUCCEEDED(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE)));
        assert(SUCCEEDED(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE)));
        assert(SUCCEEDED(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE)));
        assert(SUCCEEDED(d->SetStreamSource(0,stream.p,sizeof(CompositeVertex))));
        assert(SUCCEEDED(d->SetVertexShader(fvf)));
        const auto composite=[&]{
            DWORD write=99;
            assert(SUCCEEDED(d->GetRenderState(D3DRS_ZWRITEENABLE,&write))&&write==!preserve);
            return d->DrawPrimitive(D3DPT_TRIANGLESTRIP,0,2);
        };
        auto* expected=preserve?scene.target.p:scene.depthTarget.p;
        assert(SUCCEEDED(ForegroundDepth::DrawColorPreservingDepth(d,expected,scene.z.p,composite)));
        DWORD write=0;
        assert(SUCCEEDED(d->GetRenderState(D3DRS_ZWRITEENABLE,&write))&&write==TRUE);
        assert(SUCCEEDED(d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE)));
        assert(SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL)));
        assert(SUCCEEDED(d->SetVertexShader(D3DFVF_XYZRHW|D3DFVF_DIFFUSE)));
        assert(SUCCEEDED(scene.Quad(0,height*.125f,float(width),height*.375f,.6f,0xff7092b0)));
        assert(SUCCEEDED(scene.Quad(0,height*.625f,float(width),height*.875f,.25f,0xffbe6320)));
        assert(SUCCEEDED(d->EndScene()));
        // The stock composite adds its color in both cases. The farther hand
        // is occluded by actor and box only when their scene depth survives.
        assert(scene.Pixel(scene.target.p,width/4,height/2)==0xb68632);
        assert(scene.Pixel(scene.target.p,width*5/8,height/2)==0xca6a28);
        assert(scene.Pixel(scene.target.p,width/4,height/4)==(preserve?0xb68632:0x7092b0));
        assert(scene.Pixel(scene.target.p,width*5/8,height/4)==(preserve?0xca6a28:0x7092b0));
        assert(scene.Pixel(scene.target.p,width*7/8,height/4)==0x7092b0);
        assert(scene.Pixel(scene.target.p,width/4,height*3/4)==0xbe6320);
        assert(scene.Pixel(scene.target.p,width*5/8,height*3/4)==0xbe6320);
    }
    Ref<IDirect3DSurface8> back;
    assert(SUCCEEDED(d->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put())));
    assert(SUCCEEDED(d->SetRenderTarget(back.p,nullptr)));
}
void CheckOptic(IDirect3DDevice8* d,unsigned width,unsigned height){
    Scene scene(d,width,height);assert(SUCCEEDED(d->BeginScene()));scene.Clear();
    assert(SUCCEEDED(scene.Quad(0,0,float(width),float(height),.1f,0xff00c040)));
    const auto reticle=[&]{return scene.Quad(float(width)/4,float(height)/4,float(width)*.75f,float(height)*.75f,.8f,0xffe02010);};
    assert(SUCCEEDED(reticle()));assert(SUCCEEDED(d->EndScene()));
    assert(scene.Pixel(scene.target.p,width/2,height/2)==0x00c040);
    assert(SUCCEEDED(d->BeginScene()));assert(SUCCEEDED(OpticOverlayDepth::DrawCall(d,reticle)));
    DWORD z=0,write=0;d->GetRenderState(D3DRS_ZENABLE,&z);d->GetRenderState(D3DRS_ZWRITEENABLE,&write);assert(z==TRUE&&write==TRUE);
    assert(OpticOverlayDepth::DrawCall(d,[]{return E_FAIL;})==E_FAIL);
    d->GetRenderState(D3DRS_ZENABLE,&z);d->GetRenderState(D3DRS_ZWRITEENABLE,&write);assert(z==TRUE&&write==TRUE);
    assert(SUCCEEDED(scene.Quad(0,0,float(width),float(height),.9f,0xff1020e0)));
    assert(SUCCEEDED(d->EndScene()));assert(scene.Pixel(scene.target.p,width/2,height/2)==0xe02010);
    assert(scene.Pixel(scene.target.p,width/8,height/8)==0x00c040);
    Ref<IDirect3DSurface8> back;assert(SUCCEEDED(d->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put())));assert(SUCCEEDED(d->SetRenderTarget(back.p,nullptr)));
}
void CheckScene(IDirect3DDevice8* d,unsigned width,unsigned height){
    ForegroundDepth::Repair repair;Scene scene(d,width,height);
    assert(SUCCEEDED(d->BeginScene()));scene.Bind();scene.EffectState();assert(repair.Observe(d,scene.target.p));
    assert(SUCCEEDED(d->EndScene()));repair.Boundary();
    enum class Pass { Disabled, Buffered, UserMemory };
    for(const auto pass:{Pass::Disabled,Pass::Buffered,Pass::UserMemory}){
        const bool enabled=pass!=Pass::Disabled;
        const bool buffered=pass==Pass::Buffered;
        assert(SUCCEEDED(d->BeginScene()));scene.Clear();
        assert(SUCCEEDED(scene.Quad(0,0,float(width)/2,float(height),.1f,0xff00c040)));
        const float left=float(width)/4,top=float(height)/4,right=left*3,bottom=top*3;
        constexpr DWORD red=0xffe02010;
        Ref<IDirect3DVertexBuffer8> vertices;
        if(buffered){
            const Vertex quad[]={{left,top,.4f,1,red},{right,top,.4f,1,red},
                                 {left,bottom,.4f,1,red},{right,bottom,.4f,1,red}};
            assert(SUCCEEDED(d->CreateVertexBuffer(sizeof(quad),D3DUSAGE_WRITEONLY,
                              D3DFVF_XYZRHW|D3DFVF_DIFFUSE,D3DPOOL_DEFAULT,vertices.Put())));
            BYTE* data=nullptr;
            assert(SUCCEEDED(vertices.p->Lock(0,sizeof(quad),&data,0)));
            std::memcpy(data,quad,sizeof(quad));
            assert(SUCCEEDED(vertices.p->Unlock()));
            assert(SUCCEEDED(d->SetStreamSource(0,vertices.p,sizeof(Vertex))));
        }
        const auto draw=[&]{return buffered?d->DrawPrimitive(D3DPT_TRIANGLESTRIP,0,2):
            scene.Quad(left,top,right,bottom,.4f,red);};
        assert(SUCCEEDED(draw()));
        const float constants[4]={.125f,.25f,.5f,.75f};d->SetPixelShaderConstant(0,constants,1);
        d->SetTexture(1,scene.encodedDepth.p); // The repair must also avoid RT/sampler feedback.
        if(enabled){assert(repair.Replay(d,scene.target.p,draw,!buffered));DWORD value=0;d->GetRenderState(D3DRS_ZWRITEENABLE,&value);assert(value==TRUE);
            d->GetRenderState(D3DRS_COLORWRITEENABLE,&value);assert(value==7);d->GetPixelShader(&value);assert(value==0);
            float restored[4]{};d->GetPixelShaderConstant(0,restored,1);assert(!std::memcmp(restored,constants,sizeof(constants)));
            Ref<IDirect3DBaseTexture8> texture;d->GetTexture(1,texture.Put());assert(texture.p==scene.encodedDepth.p);
            Ref<IDirect3DSurface8> target,depth;d->GetRenderTarget(target.Put());d->GetDepthStencilSurface(depth.Put());assert(target.p==scene.target.p&&depth.p==scene.z.p);
            if(buffered){
                Ref<IDirect3DVertexBuffer8> binding;UINT stride=0;
                assert(SUCCEEDED(d->GetStreamSource(0,binding.Put(),&stride)));
                assert(binding.p==vertices.p&&stride==sizeof(Vertex));
            }
        }
        scene.Effect();assert(SUCCEEDED(d->EndScene()));
        const auto visible=scene.Pixel(scene.target.p,width*5/8,height/2);
        assert(visible==(enabled?0xe02010:0x2040c0)); // Owned foreground remains opaque; native effect is otherwise active.
        assert(scene.Pixel(scene.target.p,width/8,height/2)==0x2040c0);
        assert(scene.Pixel(scene.depthTarget.p,width*3/8,height/2)==0xffffff); // Main Z occludes the hidden half of the foreground.
        assert(scene.Pixel(scene.depthTarget.p,width*5/8,height/2)==(enabled?0:0xffffff));
        repair.Boundary();
    }
    assert(SUCCEEDED(d->BeginScene()));scene.Clear();
    assert(SUCCEEDED(scene.Quad(0,0,float(width)/2,float(height),.1f,0xff00c040)));
    assert(SUCCEEDED(d->SetRenderState(D3DRS_ZENABLE,FALSE)));
    assert(SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_ALWAYS)));
    assert(SUCCEEDED(ForegroundDepth::DrawWithWorldDepth(d,[&]{
        return scene.Quad(0,0,float(width),float(height),.4f,0xffe02010);
    })));
    DWORD originalDepth=1,originalComparison=0;
    assert(SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE,&originalDepth))&&originalDepth==FALSE);
    assert(SUCCEEDED(d->GetRenderState(D3DRS_ZFUNC,&originalComparison))&&originalComparison==D3DCMP_ALWAYS);
    assert(SUCCEEDED(d->EndScene()));
    assert(scene.Pixel(scene.target.p,width/4,height/2)==0x00c040);
    assert(scene.Pixel(scene.target.p,width*3/4,height/2)==0xe02010);
    assert(SUCCEEDED(d->BeginScene()));scene.Clear();d->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE);
    assert(!repair.Replay(d,scene.target.p,[&]{std::abort();return S_OK;}));d->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    assert(!repair.Replay(d,scene.target.p,[&]{std::abort();return S_OK;}));assert(SUCCEEDED(d->EndScene()));
    assert(SUCCEEDED(d->BeginScene()));scene.Clear();
    const D3DVIEWPORT8 partial{2,4,width-6,height-8,0,1};
    assert(SUCCEEDED(d->SetViewport(&partial)));
    assert(SUCCEEDED(d->SetRenderState(D3DRS_FOGENABLE,TRUE)));
    assert(SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESS)));
    assert(SUCCEEDED(d->SetTexture(1,scene.encodedDepth.p)));
    assert(!repair.Replay(d,scene.target.p,[]{return E_FAIL;}));
    DWORD restoredFog=0,restoredZ=0;
    D3DVIEWPORT8 restoredViewport{};
    Ref<IDirect3DBaseTexture8> returnedSampler;
    assert(SUCCEEDED(d->GetTexture(1,returnedSampler.Put()))&&returnedSampler.p==scene.encodedDepth.p);
    assert(SUCCEEDED(d->GetViewport(&restoredViewport))&&!std::memcmp(&partial,&restoredViewport,sizeof(partial)));
    assert(SUCCEEDED(d->GetRenderState(D3DRS_FOGENABLE,&restoredFog))&&restoredFog==TRUE);
    assert(SUCCEEDED(d->GetRenderState(D3DRS_ZFUNC,&restoredZ))&&restoredZ==D3DCMP_LESS);
    assert(SUCCEEDED(d->EndScene()));
    const auto stats=repair.Snapshot();assert(stats.learned==1&&stats.replayed==2&&stats.failures==1);
    repair.Reset();for(unsigned stage=0;stage<4;++stage)d->SetTexture(stage,nullptr);d->SetPixelShader(0);
    Ref<IDirect3DSurface8> back;assert(SUCCEEDED(d->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put())));assert(SUCCEEDED(d->SetRenderTarget(back.p,nullptr)));
}
}
int wmain(int argc,wchar_t** argv){
    assert(argc==2);wchar_t fullPath[32768]{};assert(GetFullPathNameW(argv[1],32768,fullPath,nullptr));std::wstring path=fullPath;
    const auto slash=path.find_last_of(L"\\/");assert(slash!=std::wstring::npos);
    assert(SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS));assert(AddDllDirectory(path.substr(0,slash).c_str()));
    const auto library=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);assert(library);
    using Create=IDirect3D8*(WINAPI*)(UINT);const auto create=reinterpret_cast<Create>(GetProcAddress(library,"Direct3DCreate8"));assert(create);
    Ref<IDirect3D8> api;api.p=create(D3D_SDK_VERSION);assert(api.p);
    const auto window=CreateWindowExW(0,L"STATIC",L"Contracts foreground depth test",WS_POPUP,0,0,96,80,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);assert(window);
    D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.hDeviceWindow=window;p.BackBufferWidth=64;p.BackBufferHeight=64;p.BackBufferFormat=D3DFMT_X8R8G8B8;p.SwapEffect=D3DSWAPEFFECT_DISCARD;
    Ref<IDirect3DDevice8> device;const auto result=api.p->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&p,device.Put());
    if(FAILED(result)){std::fprintf(stderr,"Foreground fixture CreateDevice failed: %08lx\n",result);return 1;}
    CheckScene(device.p,64,64);CheckOptic(device.p,64,64);CheckCarried(device.p,64,64);CheckForegroundComposite(device.p,64,64);
    p.BackBufferWidth=96;p.BackBufferHeight=80;assert(SUCCEEDED(device.p->Reset(&p)));
    CheckScene(device.p,96,80);CheckOptic(device.p,96,80);CheckCarried(device.p,96,80);CheckForegroundComposite(device.p,96,80);
    device.Reset();api.Reset();DestroyWindow(window);FreeLibrary(library);
    std::puts("Foreground depth GPU: native effects, scope, corpse/hand draw orders, opaque ammo, state restoration and Reset/resize passed.");
}

#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include "shared/ipc/gpu_frame_ipc.hpp"
#include "gpu_frame_objects.hpp"
#include <algorithm>
#include <iterator>

namespace ContractsGPU {
// All D3D calls run on the compositor thread. WGL is never used by this x64
// consumer. Shared textures are only sampled while it owns keyed mutex key 1.
struct Consumer {
    struct Image {
        Object<ID3D11Texture2D> texture;Object<ID3D11RenderTargetView> target;
        unsigned width=0,height=0;
    } output[2][3];
    struct Input {
        Object<ID3D11Texture2D> texture;Object<IDXGIKeyedMutex> mutex;
        Object<ID3D11ShaderResourceView> view;
        std::uint64_t handle=0;
    } input[SlotCount];
    HANDLE mapping=nullptr;Shared* shared=nullptr;DWORD pid=0,nextPoll=0;LONG owner=0;
    std::uint32_t generation=0;LUID adapter{};bool adapterKnown=false,failed=false;
    Object<ID3D11DeviceContext> deferred;
    Object<ID3D11VertexShader> vertex;Object<ID3D11PixelShader> pixel;
    Object<ID3D11Texture1D> gamma;Object<ID3D11ShaderResourceView> gammaView;
    std::uint8_t lastGamma[3][256]{};
    bool gammaUploaded=false;
    Object<ID3D11RasterizerState> raster;Object<ID3D11DepthStencilState> depth;
    std::uint64_t copies=0,failures=0;
    ~Consumer(){Close();}
    void Close(){
        if(shared){Guard guard(shared);if(guard&&Atomic(shared->consumerPid)==owner){InterlockedExchange(&shared->consumerEnabled,0);InterlockedExchange(&shared->consumerPid,0);}}
        if(shared)UnmapViewOfFile(shared);shared=nullptr;
        if(mapping)CloseHandle(mapping);mapping=nullptr;
    }
    bool Tick(DWORD gamePid,ID3D11Device* device){
        if(!adapterKnown){
            Object<IDXGIDevice> dxgi;Object<IDXGIAdapter> selected;DXGI_ADAPTER_DESC desc{};
            if(FAILED(device->QueryInterface(__uuidof(IDXGIDevice),reinterpret_cast<void**>(dxgi.Put())))||
               FAILED(dxgi->GetAdapter(selected.Put()))||FAILED(selected->GetDesc(&desc)))return false;
            adapter=desc.AdapterLuid;adapterKnown=true;
        }
        if(!shared){
            const auto now=GetTickCount();if(nextPoll&&static_cast<LONG>(now-nextPoll)<0)return false;nextPoll=now+250;
            wchar_t name[100];Name(name,100,gamePid);mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);if(!mapping)return false;
            shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
            if(!Compatible(shared,gamePid)){Close();return false;}
            pid=gamePid;owner=static_cast<LONG>(GetCurrentProcessId());
        }
        if(Atomic(shared->consumerPid)==owner){
            InterlockedExchange(&shared->consumerTick,static_cast<LONG>(GetTickCount()));
            InterlockedExchange(&shared->consumerEnabled,failed?0:1);return !failed;
        }
        Guard guard(shared);if(!guard)return false;
        const auto other=Atomic(shared->consumerPid);
        if(other&&other!=owner&&GetTickCount()-DWORD(Atomic(shared->consumerTick))<1000)return false;
        shared->consumerAdapter=adapter;InterlockedExchange(&shared->consumerPid,owner);
        InterlockedExchange(&shared->consumerTick,static_cast<LONG>(GetTickCount()));
        InterlockedExchange(&shared->consumerEnabled,failed?0:1);return !failed;
    }
    bool Fail(){failed=true;++failures;if(shared)InterlockedExchange(&shared->consumerEnabled,0);return false;}
    bool Shaders(ID3D11Device* device){
        if(vertex.p)return true;
        // An integer Load implements the exact 8-bit LUT used by CPU capture;
        // no texture filtering, sRGB conversion or gamma approximation.
        static const char vs[]="float4 main(uint id:SV_VertexID):SV_POSITION { return float4(id==2?3:-1,id==1?3:-1,0,1); }";
        static const char ps[]=
            "Texture2D<float4> image:register(t0); Texture1D<float4> lut:register(t1);"
            "float4 main(float4 p:SV_POSITION):SV_TARGET { float4 c=image.Load(int3(p.xy,0));"
            "return float4(lut.Load(int2((int)round(saturate(c.r)*255),0)).r,"
            "lut.Load(int2((int)round(saturate(c.g)*255),0)).g,"
            "lut.Load(int2((int)round(saturate(c.b)*255),0)).b,1); }";
        HMODULE compiler=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!compiler)return false;
        using Compile=HRESULT(WINAPI*)(LPCVOID,SIZE_T,LPCSTR,const D3D_SHADER_MACRO*,ID3DInclude*,LPCSTR,LPCSTR,UINT,UINT,ID3DBlob**,ID3DBlob**);
        const auto compile=reinterpret_cast<Compile>(GetProcAddress(compiler,"D3DCompile"));
        bool ok=false;
        {Object<ID3DBlob> v,p,error;
            HRESULT hr=compile?compile(vs,sizeof(vs)-1,nullptr,nullptr,nullptr,"main","vs_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,v.Put(),error.Put()):E_FAIL;
            if(SUCCEEDED(hr))hr=compile(ps,sizeof(ps)-1,nullptr,nullptr,nullptr,"main","ps_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,p.Put(),error.Put());
            if(SUCCEEDED(hr))hr=device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,vertex.Put());
            if(SUCCEEDED(hr))hr=device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,pixel.Put());
            ok=SUCCEEDED(hr);
        }
        FreeLibrary(compiler);if(!ok){vertex.Reset();return false;}
        D3D11_TEXTURE1D_DESC desc{};desc.Width=256;desc.MipLevels=desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr=device->CreateTexture1D(&desc,nullptr,gamma.Put());
        if(SUCCEEDED(hr))hr=device->CreateShaderResourceView(gamma.p,nullptr,gammaView.Put());
        D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
        if(SUCCEEDED(hr))hr=device->CreateRasterizerState(&rd,raster.Put());
        D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=FALSE;
        if(SUCCEEDED(hr))hr=device->CreateDepthStencilState(&dd,depth.Put());
        if(SUCCEEDED(hr))hr=device->CreateDeferredContext(0,deferred.Put());
        if(FAILED(hr)){vertex.Reset();return false;}return true;
    }
    bool OpenInput(ID3D11Device* device,unsigned index,const Slot& slot){
        auto& in=input[index];if(in.texture.p&&in.handle==slot.handle)return true;
        in=Input{};
        HRESULT hr=device->OpenSharedResource(reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(slot.handle)),
            __uuidof(ID3D11Texture2D),reinterpret_cast<void**>(in.texture.Put()));
        if(SUCCEEDED(hr))hr=in.texture->QueryInterface(__uuidof(IDXGIKeyedMutex),reinterpret_cast<void**>(in.mutex.Put()));
        if(SUCCEEDED(hr))hr=device->CreateShaderResourceView(in.texture.p,nullptr,in.view.Put());
        if(FAILED(hr))return false;
        D3D11_TEXTURE2D_DESC desc{};in.texture->GetDesc(&desc);
        if(desc.Width!=shared->width||desc.Height!=shared->height||desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM||
           desc.MipLevels!=1||desc.ArraySize!=1||desc.SampleDesc.Count!=1||!(desc.MiscFlags&D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX))return false;
        in.handle=slot.handle;return true;
    }
    bool Transform(ID3D11Device* device,ID3D11DeviceContext* context,unsigned index,Image& out,const Slot& slot){
        if(!Shaders(device))return false;
        if(!out.texture.p||out.width!=shared->width||out.height!=shared->height){
            out=Image{};D3D11_TEXTURE2D_DESC desc{};input[index].texture->GetDesc(&desc);desc.MiscFlags=0;
            if(FAILED(device->CreateTexture2D(&desc,nullptr,out.texture.Put()))||
               FAILED(device->CreateRenderTargetView(out.texture.p,nullptr,out.target.Put())))return false;
            out.width=desc.Width;out.height=desc.Height;
        }
        if(!gammaUploaded||std::memcmp(lastGamma,slot.gamma,sizeof(lastGamma))){
            std::uint8_t lut[256][4];
            for(unsigned i=0;i<256;++i){for(unsigned c=0;c<3;++c)lut[i][c]=slot.gamma[c][i];lut[i][3]=255;}
            context->UpdateSubresource(gamma.p,0,nullptr,lut,sizeof(lut),0);
            std::memcpy(lastGamma,slot.gamma,sizeof(lastGamma));gammaUploaded=true;
        }
        deferred->ClearState();deferred->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        deferred->VSSetShader(vertex.p,nullptr,0);deferred->PSSetShader(pixel.p,nullptr,0);
        ID3D11ShaderResourceView* views[]={input[index].view.p,gammaView.p};deferred->PSSetShaderResources(0,2,views);
        deferred->OMSetRenderTargets(1,&out.target.p,nullptr);deferred->OMSetDepthStencilState(depth.p,0);
        deferred->RSSetState(raster.p);D3D11_VIEWPORT viewport{0,0,float(out.width),float(out.height),0,1};
        deferred->RSSetViewports(1,&viewport);deferred->Draw(3,0);
        Object<ID3D11CommandList> list;if(FAILED(deferred->FinishCommandList(FALSE,list.Put())))return false;
        // Preserve the runtime/UI immediate context state across this pass.
        context->ExecuteCommandList(list.p,TRUE);return true;
    }
    bool Read(unsigned eye,ID3D11Device* device,ID3D11DeviceContext* context,DWORD minimumTick,
              VRIPC::EyeMetadata& metadata,Object<ID3D11Texture2D>& texture,
              ID3D11Texture2D* preserve=nullptr,ID3D11Texture2D* presented=nullptr){
        if(!shared||failed||eye>1)return false;
        Guard guard(shared);if(!guard||Atomic(shared->consumerPid)!=owner||!Atomic(shared->consumerEnabled))return false;
        if(!shared->generation)return false;
        if(!SameAdapter(adapter,shared->adapter)||shared->format!=DXGI_FORMAT_B8G8R8A8_UNORM)return Fail();
        if(generation!=shared->generation){for(auto& in:input)in=Input{};generation=shared->generation;}
        unsigned selected=SlotCount;
        for(unsigned i=eye*2;i<eye*2+2;++i){const auto& s=shared->slots[i];
            if(s.state==Ready&&(selected==SlotCount||s.metadata.frameId>shared->slots[selected].metadata.frameId))selected=i;
        }
        auto& images=output[eye];
        auto* destination=std::find_if(std::begin(images),std::end(images),[&](const auto& image){
            return !image.texture.p||(image.texture.p!=preserve&&image.texture.p!=presented);
        });
        if(destination==std::end(images))return false;
        bool read=false;
        // Consume older ready slots too; otherwise a dropped pair can fill
        // the producer ring permanently. Never wait for a GPU mutex.
        for(unsigned i=eye*2;i<eye*2+2;++i){auto& s=shared->slots[i];if(s.state!=Ready)continue;
            std::size_t bytes=0;
            if(s.generation!=generation||s.eye!=eye||!s.handle||s.metadata.poseValid!=VRIPC::kSceneFrame||
               !VRIPC::ImageBytes(s.metadata.width,s.metadata.height,s.metadata.stride,bytes)||
               s.metadata.width!=shared->width||s.metadata.height!=shared->height)return Fail();
            if(!OpenInput(device,i,s))return Fail();
            const HRESULT acquired=input[i].mutex->AcquireSync(1,0);
            if(acquired==static_cast<HRESULT>(WAIT_TIMEOUT))continue;
            if(acquired!=S_OK)return Fail();
            const bool wanted=i==selected&&s.cpuEpoch==static_cast<std::uint32_t>(Atomic(shared->cpuEpoch[eye]))&&
                static_cast<LONG>(s.metadata.tick-minimumTick)>=0;
            bool ok=true;
            if(wanted){
                ok=Transform(device,context,i,*destination,s);
                if(ok)context->Flush();
            }
            const auto released=input[i].mutex->ReleaseSync(0);s.state=Free;
            if(!ok||released!=S_OK)return Fail();
            if(wanted&&s.cpuEpoch==static_cast<std::uint32_t>(Atomic(shared->cpuEpoch[eye]))){
                metadata=s.metadata;texture.Retain(destination->texture.p);++copies;read=true;
            }
        }
        return read;
    }
};
// Both production swapchain uploads and the headless fixture use this exact
// operation. Formats must be in the BGRA8 family (typeless/sRGB is allowed).
inline bool CopyTo(ID3D11DeviceContext* context,ID3D11Texture2D* destination,ID3D11Texture2D* source){
    if(!context||!destination||!source)return false;
    D3D11_TEXTURE2D_DESC a{},b{};destination->GetDesc(&a);source->GetDesc(&b);
    const auto bgra=[](DXGI_FORMAT f){return f==DXGI_FORMAT_B8G8R8A8_UNORM||f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB||f==DXGI_FORMAT_B8G8R8A8_TYPELESS;};
    if(a.Width!=b.Width||a.Height!=b.Height||a.MipLevels!=1||b.MipLevels!=1||a.ArraySize!=1||b.ArraySize!=1||
       a.SampleDesc.Count!=1||b.SampleDesc.Count!=1||!bgra(a.Format)||!bgra(b.Format))return false;
    context->CopyResource(destination,source);return true;
}
}

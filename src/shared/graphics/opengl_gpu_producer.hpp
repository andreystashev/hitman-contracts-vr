#pragma once
#include <d3d11.h>
#include <dxgi.h>
#include <GL/gl.h>
#include <memory>
#include <vector>
#include "shared/ipc/gpu_frame_ipc.hpp"
#include "gpu_frame_objects.hpp"

namespace ContractsGPU {
enum class Result { Fallback,Busy,Published };
struct GLProducer {
    using Gen=void(APIENTRY*)(GLsizei,GLuint*);
    using Delete=void(APIENTRY*)(GLsizei,const GLuint*);
    using Bind=void(APIENTRY*)(GLenum,GLuint);
    using Attach=void(APIENTRY*)(GLenum,GLenum,GLenum,GLuint);
    using Check=GLenum(APIENTRY*)(GLenum);
    using Blit=void(APIENTRY*)(GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLbitfield,GLenum);
    using Open=HANDLE(WINAPI*)(void*);
    using Close=BOOL(WINAPI*)(HANDLE);
    using Register=HANDLE(WINAPI*)(HANDLE,void*,GLuint,GLenum,GLenum);
    using Unregister=BOOL(WINAPI*)(HANDLE,HANDLE);
    using Lock=BOOL(WINAPI*)(HANDLE,GLint,HANDLE*);
    template<class T> static bool Resolve(T& fn,const char* name){
        const auto p=wglGetProcAddress(name);const auto value=reinterpret_cast<std::uintptr_t>(p);
        if(!p||value<=3||value==~std::uintptr_t(0))return false;fn=reinterpret_cast<T>(p);return true;
    }
    struct Generation {
        HGLRC owner=nullptr;HANDLE interop=nullptr,objects[SlotCount]{};
        GLuint fbo[SlotCount]{},rbo[SlotCount]{};
        Object<ID3D11Device> device;Object<ID3D11DeviceContext> context;
        Object<ID3D11Texture2D> local[SlotCount],shared[SlotCount];
        Object<IDXGIKeyedMutex> mutex[SlotCount];
        HANDLE handles[SlotCount]{};
        Gen genFbo=nullptr,genRbo=nullptr;Delete deleteFbo=nullptr,deleteRbo=nullptr;
        Bind bind=nullptr;Attach attach=nullptr;Check check=nullptr;Blit blit=nullptr;
        Open open=nullptr;Close close=nullptr;Register reg=nullptr;Unregister unreg=nullptr;
        Lock lock=nullptr,unlock=nullptr;
        unsigned width=0,height=0;
        ~Generation(){
            // Destroy on the owning GL thread/context, before its window is
            // destroyed. A lost context's registrations are retained by the
            // process-lifetime producer, never deleted in a new GL namespace.
            if(owner==wglGetCurrentContext()){
                for(auto object:objects)if(object&&unreg)unreg(interop,object);
                if(deleteFbo)deleteFbo(SlotCount,fbo);if(deleteRbo)deleteRbo(SlotCount,rbo);
                if(interop&&close)close(interop);
            }
        }
    };
    HANDLE mapping=nullptr;Shared* shared=nullptr;
    std::unique_ptr<Generation> active;
    std::vector<std::unique_ptr<Generation>> lostContexts;
    HGLRC rejected=nullptr;unsigned rejectedWidth=0,rejectedHeight=0;LONG host=0;
    std::uint32_t generation=0;DWORD busySince[2]{},lastBusy[2]{};bool pending[2]{};
    const char* reason="disabled";
    std::uint64_t copies=0,busy=0,failures=0;
    ~GLProducer(){active.reset();if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);}
    bool OpenMapping(){
        if(shared)return true;
        wchar_t name[100];Name(name,100,GetCurrentProcessId());
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
        if(!mapping||GetLastError()==ERROR_ALREADY_EXISTS){if(mapping)CloseHandle(mapping);mapping=nullptr;reason="gpu_mapping_unavailable";return false;}
        shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(!shared){CloseHandle(mapping);mapping=nullptr;reason="gpu_mapping_failed";return false;}
        std::memset(shared,0,sizeof(*shared));shared->version=Version;shared->bytes=sizeof(Shared);shared->gamePid=GetCurrentProcessId();
        MemoryBarrier();shared->magic=Magic;return true;
    }
    void CPU(unsigned eye){if(shared&&eye<2)InterlockedIncrement(&shared->cpuEpoch[eye]);}
    void Reset(){ // caller holds the side-channel gate
        shared->generation=0;for(auto& slot:shared->slots)slot.state=Free;
        if(active&&active->owner!=wglGetCurrentContext())lostContexts.push_back(std::move(active));
        else active.reset();
        pending[0]=pending[1]=false;rejected=nullptr;
    }
    bool Create(unsigned width,unsigned height){
        auto g=std::make_unique<Generation>();g->owner=wglGetCurrentContext();g->width=width;g->height=height;
        using Extensions=const char*(WINAPI*)(HDC);Extensions extensions=nullptr;
        if(!Resolve(extensions,"wglGetExtensionsStringARB")||!extensions(wglGetCurrentDC())||
           !std::strstr(extensions(wglGetCurrentDC()),"WGL_NV_DX_interop2")||
           !Resolve(g->open,"wglDXOpenDeviceNV")||!Resolve(g->close,"wglDXCloseDeviceNV")||
           !Resolve(g->reg,"wglDXRegisterObjectNV")||!Resolve(g->unreg,"wglDXUnregisterObjectNV")||
           !Resolve(g->lock,"wglDXLockObjectsNV")||!Resolve(g->unlock,"wglDXUnlockObjectsNV")||
           !Resolve(g->genFbo,"glGenFramebuffers")||!Resolve(g->genRbo,"glGenRenderbuffers")||
           !Resolve(g->deleteFbo,"glDeleteFramebuffers")||!Resolve(g->deleteRbo,"glDeleteRenderbuffers")||
           !Resolve(g->bind,"glBindFramebuffer")||!Resolve(g->attach,"glFramebufferRenderbuffer")||
           !Resolve(g->check,"glCheckFramebufferStatus")||!Resolve(g->blit,"glBlitFramebuffer")){
            reason="wgl_dx_interop2_unavailable";return false;
        }
        Object<IDXGIFactory1> factory;Object<IDXGIAdapter1> selected;
        HRESULT hr=CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(factory.Put()));
        if(SUCCEEDED(hr))for(unsigned i=0;;++i){
            Object<IDXGIAdapter1> adapter;if(factory->EnumAdapters1(i,adapter.Put())!=S_OK)break;
            DXGI_ADAPTER_DESC1 desc{};if(SUCCEEDED(adapter->GetDesc1(&desc))&&SameAdapter(desc.AdapterLuid,shared->consumerAdapter)){selected=std::move(adapter);break;}
        }
        if(!selected.p){reason="headset_adapter_unavailable";return false;}
        hr=D3D11CreateDevice(selected.p,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,g->device.Put(),nullptr,g->context.Put());
        if(FAILED(hr)){reason="gpu_device_creation_failed";return false;}
        g->interop=g->open(g->device.p);if(!g->interop){reason="gl_and_headset_adapter_incompatible";return false;}
        g->genFbo(SlotCount,g->fbo);g->genRbo(SlotCount,g->rbo);
        D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        for(unsigned i=0;i<SlotCount;++i){
            desc.MiscFlags=0;hr=g->device->CreateTexture2D(&desc,nullptr,g->local[i].Put());
            if(SUCCEEDED(hr)){desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;hr=g->device->CreateTexture2D(&desc,nullptr,g->shared[i].Put());}
            Object<IDXGIResource> resource;
            if(SUCCEEDED(hr))hr=g->shared[i]->QueryInterface(__uuidof(IDXGIResource),reinterpret_cast<void**>(resource.Put()));
            if(SUCCEEDED(hr))hr=resource->GetSharedHandle(&g->handles[i]);
            if(SUCCEEDED(hr))hr=g->shared[i]->QueryInterface(__uuidof(IDXGIKeyedMutex),reinterpret_cast<void**>(g->mutex[i].Put()));
            if(FAILED(hr)){reason="gpu_texture_creation_failed";return false;}
            // Private interop targets avoid mixing WGL ownership and DXGI
            // keyed mutex ownership on the same resource.
            g->objects[i]=g->reg(g->interop,g->local[i].p,g->rbo[i],0x8D41,0x0002); // RENDERBUFFER, WRITE_DISCARD
            if(!g->objects[i]){reason="gpu_gl_registration_failed";return false;}
        }
        active=std::move(g);if(!++generation)++generation;
        shared->generation=generation;shared->width=width;shared->height=height;
        shared->format=DXGI_FORMAT_B8G8R8A8_UNORM;shared->adapter=shared->consumerAdapter;
        for(auto& slot:shared->slots)slot.state=Free;
        return true;
    }
    Result Try(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t (&gamma)[3][256]){
        std::size_t bytes=0;
        if(eye>1||metadata.poseValid!=VRIPC::kSceneFrame||!metadata.frameId||
           !VRIPC::ImageBytes(metadata.width,metadata.height,metadata.stride,bytes)||!wglGetCurrentContext())return Result::Fallback;
        if(!OpenMapping())return Result::Fallback;
        Guard guard(shared);if(!guard){
            // Contention with a live host is ordinary backpressure, not a
            // reason to stall on glReadPixels. A dead gate owner cannot keep
            // us dropping forever because its heartbeat expires.
            if(Atomic(shared->consumerEnabled)&&Atomic(shared->consumerPid)&&GetTickCount()-DWORD(Atomic(shared->consumerTick))<1000){
                ++busy;reason="gpu_channel_busy";return Result::Busy;
            }
            reason="gpu_channel_stale_cpu_fallback";return Result::Fallback;
        }
        if(!Atomic(shared->consumerEnabled)||!Atomic(shared->consumerPid)||GetTickCount()-DWORD(Atomic(shared->consumerTick))>=1000){
            pending[0]=pending[1]=false;reason="gpu_consumer_unavailable";return Result::Fallback;
        }
        const auto pid=Atomic(shared->consumerPid);
        if(host!=pid||(active&&(active->owner!=wglGetCurrentContext()||active->width!=metadata.width||active->height!=metadata.height||!SameAdapter(shared->adapter,shared->consumerAdapter)))){
            Reset();host=pid;
        }
        if(rejected==wglGetCurrentContext()&&rejectedWidth==metadata.width&&rejectedHeight==metadata.height)return Result::Fallback;
        if(!active&&!Create(metadata.width,metadata.height)){
            rejected=wglGetCurrentContext();rejectedWidth=metadata.width;rejectedHeight=metadata.height;++failures;return Result::Fallback;
        }
        auto& g=*active;unsigned index=SlotCount;
        for(unsigned i=eye*2;i<eye*2+2;++i)if(shared->slots[i].state==Free){index=i;break;}
        if(index==SlotCount){
            ++busy;const auto now=GetTickCount();if(!pending[eye]||now-lastBusy[eye]>500){pending[eye]=true;busySince[eye]=now;}
            lastBusy[eye]=now;reason="gpu_ring_busy";
            if(now-busySince[eye]<2000)return Result::Busy;
            rejected=wglGetCurrentContext();rejectedWidth=metadata.width;rejectedHeight=metadata.height;reason="gpu_ring_stalled_cpu_fallback";return Result::Fallback;
        }
        pending[eye]=false;
        const auto reject=[&](const char* message){reason=message;++failures;rejected=wglGetCurrentContext();rejectedWidth=metadata.width;rejectedHeight=metadata.height;return Result::Fallback;};
        // WAIT_TIMEOUT/WAIT_ABANDONED are positive HRESULTs, not success.
        if(g.mutex[index]->AcquireSync(0,0)!=S_OK)return reject("gpu_producer_mutex_failed");
        if(!g.lock(g.interop,1,&g.objects[index])){g.mutex[index]->ReleaseSync(0);return reject("gpu_gl_lock_failed");}
        GLint readFbo=0,drawFbo=0,readBuffer=0,drawBuffer=0;
        glGetIntegerv(0x8CAA,&readFbo);glGetIntegerv(0x8CA6,&drawFbo);
        glGetIntegerv(GL_READ_BUFFER,&readBuffer);glGetIntegerv(GL_DRAW_BUFFER,&drawBuffer);
        const auto scissor=glIsEnabled(GL_SCISSOR_TEST);glDisable(GL_SCISSOR_TEST);
        g.bind(0x8CA9,g.fbo[index]);glDrawBuffer(0x8CE0);g.attach(0x8CA9,0x8CE0,0x8D41,g.rbo[index]);
        const bool complete=g.check(0x8CA9)==0x8CD5;
        // GL origin is lower-left; reverse rows during this GPU blit.
        if(complete)g.blit(0,0,metadata.width,metadata.height,0,metadata.height,metadata.width,0,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        g.bind(0x8CA8,readFbo);g.bind(0x8CA9,drawFbo);glReadBuffer(readBuffer);glDrawBuffer(drawBuffer);
        if(scissor)glEnable(GL_SCISSOR_TEST);
        if(!g.unlock(g.interop,1,&g.objects[index])){g.mutex[index]->ReleaseSync(0);return reject("gpu_gl_unlock_failed");}
        if(!complete){g.mutex[index]->ReleaseSync(0);return reject("gpu_gl_framebuffer_incomplete");}
        g.context->CopyResource(g.shared[index].p,g.local[index].p);g.context->Flush();
        if(g.mutex[index]->ReleaseSync(1)!=S_OK)return reject("gpu_producer_release_failed");
        auto& slot=shared->slots[index];slot.generation=generation;slot.eye=eye;
        slot.cpuEpoch=static_cast<std::uint32_t>(Atomic(shared->cpuEpoch[eye]));
        slot.handle=reinterpret_cast<std::uintptr_t>(g.handles[index]);slot.metadata=metadata;
        std::memcpy(slot.gamma,gamma,sizeof(slot.gamma));MemoryBarrier();slot.state=Ready;
        ++copies;reason="gpu_shared_d3d11";return Result::Published;
    }
};
}

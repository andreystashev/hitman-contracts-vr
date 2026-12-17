#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d8.h>
// The D3D8 header declares this type without DXGI's SDK guard.
#define D3DCOLORVALUE_DEFINED
#include <d3d11.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "game/render/contracts_dxvk_capture.hpp"
#include "shared/graphics/dxvk_frame_consumer.hpp"
#include "shared/graphics/gpu_frame_objects.hpp"

namespace {
using ContractsGPU::Object;
void Check(bool ok,const char* stage){
    if(ok)return;
    const auto stats=DxvkGPU::Snapshot();
    std::fprintf(stderr,"DXVK bridge fixture failed: %s (%s)\n",stage,stats.reason);
    std::exit(1);
}
using Metadata=VRIPC::EyeMetadata;
constexpr D3DCOLOR Colors[]{0x154c9add,0x80dab345};

using Reference=std::vector<std::uint32_t>;
void ReadNativeReference(IDirect3DDevice8* device,unsigned width,unsigned height,Reference& reference){
    using ContractsGPU::Object;
    Object<IDirect3DSurface8> back,image;
    D3DSURFACE_DESC desc{};
    Check(SUCCEEDED(device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put()))&&SUCCEEDED(back->GetDesc(&desc))&&
        desc.Width==width&&desc.Height==height,"get the reference native backbuffer");
    Check(SUCCEEDED(device->CreateImageSurface(desc.Width,desc.Height,desc.Format,image.Put()))&&
          SUCCEEDED(device->CopyRects(back.p,nullptr,0,image.p,nullptr)),"read the reference through the D3D8 CPU path");
    D3DLOCKED_RECT lock{};
    Check(SUCCEEDED(image->LockRect(&lock,nullptr,D3DLOCK_READONLY)),"map the D3D8 reference");
    reference.resize(std::size_t(width)*height);
    for(unsigned y=0;y<height;++y)
        std::memcpy(reference.data()+y*width,static_cast<const std::uint8_t*>(lock.pBits)+y*lock.Pitch,width*4);
    image->UnlockRect();
}

bool QueuePair(IDirect3DDevice8* device,ContractsDxvk::Consumer& consumer,unsigned width,unsigned height,
               unsigned pair,Reference (&reference)[2]){
    for(unsigned eye=0;eye<2;++eye){
        bool queued=false;
        const auto until=GetTickCount()+3000;
        do {
            Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,Colors[eye],1,0)),"draw distinctive eye color");
            for(unsigned row=0;row<8;++row)for(unsigned column=0;column<8;++column){
                const D3DRECT rect{LONG(column*width/8),LONG(row*height/8),
                                   LONG((column+1)*width/8),LONG((row+1)*height/8)};
                const D3DCOLOR color=Colors[eye]+column*33149+row*81149;
                Check(SUCCEEDED(device->Clear(1,&rect,D3DCLEAR_TARGET,color,1,0)),"draw spatial eye color pattern");
            }
            Metadata meta{};
            meta.frameId=2*pair+eye;meta.poseValid=VRIPC::kSceneFrame;meta.tick=GetTickCount();
            meta.headOrientation[3]=1;for(auto& fov:meta.fov)fov=1;
            const auto result=DxvkGPU::Try(reinterpret_cast<IUnknown*>(device),eye,meta);
            queued=result==D3D8GPU::Result::Published;
            if(queued)ReadNativeReference(device,width,height,reference[eye]);
            Check(SUCCEEDED(device->Present(nullptr,nullptr,nullptr,nullptr)),"submit native DXVK GPU commands");
            if(!queued){
                consumer.Tick();
                if(!std::strcmp(consumer.reason,"shared9_incompatible_texture_layout"))return false;
                Sleep(1);
            }
        }while(!queued&&static_cast<LONG>(GetTickCount()-until)<0);
        Check(queued,"queue a hardware D3D8 backbuffer through the verified DXVK bridge");
    }
    return true;
}
bool ReadPair(ContractsDxvk::Consumer& consumer,Metadata (&meta)[2],ID3D11Texture2D* (&images)[2]){
    const DWORD minimum[2]{};
    ID3D11Texture2D* const retained[2]{};
    return consumer.ReadLatestPair(minimum,meta,images,retained,retained);
}
void CheckPixels(ID3D11Device* d3d,ID3D11DeviceContext* context,ID3D11Texture2D* texture,unsigned width,
                 unsigned height,const Reference& reference){
    D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
    Check(desc.Width==width&&desc.Height==height,"retain the scene image dimensions");
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
    Object<ID3D11Texture2D> readback;
    Check(SUCCEEDED(d3d->CreateTexture2D(&desc,nullptr,readback.Put())),"allocate test-only readback");
    context->CopyResource(readback.p,texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    Check(SUCCEEDED(context->Map(readback.p,0,D3D11_MAP_READ,0,&mapped)),"map test-only readback");
    for(unsigned y=0;y<desc.Height;++y)for(unsigned x=0;x<desc.Width;++x){
        std::uint32_t pixel=0;
        const auto* row=static_cast<const std::uint8_t*>(mapped.pData)+y*mapped.RowPitch;
        std::memcpy(&pixel,row+x*4,4);
        const auto expected=reference[std::size_t(y)*width+x]|0xff000000u;
        if(pixel!=expected){
            std::fprintf(stderr,"pixel %u,%u got %08x expected %08x\n",x,y,
                         static_cast<unsigned>(pixel),static_cast<unsigned>(expected));
            Check(false,"GPU transfer preserves RGB and makes scene alpha opaque");
        }
    }
    context->Unmap(readback.p,0);
}
}

int wmain(int argc,wchar_t** argv){
    Check(argc==2,"expected the pinned D3D8 DXVK module path");
    const auto renderer=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    using Create=IDirect3D8*(WINAPI*)(UINT);
    const auto create=renderer?reinterpret_cast<Create>(GetProcAddress(renderer,"Direct3DCreate8")):nullptr;
    Check(create!=nullptr,"load the pinned DXVK wrapper");
    const auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=instance;cls.lpszClassName=L"ContractsDxvkGpuFixture";
    Check(RegisterClassW(&cls)!=0,"register the hidden fixture window");
    const auto window=CreateWindowExW(0,cls.lpszClassName,L"",WS_OVERLAPPED,0,0,128,96,nullptr,nullptr,instance,nullptr);
    Check(window!=nullptr,"create the hidden fixture window");
    Object<IDirect3D8> api;api.p=create(D3D_SDK_VERSION);
    Check(api.p!=nullptr,"create the DXVK D3D8 factory");
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow=window;pp.BackBufferWidth=128;pp.BackBufferHeight=96;pp.BackBufferFormat=D3DFMT_UNKNOWN;
    Object<IDirect3DDevice8> device;
    Check(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,device.Put())),"create the hardware D3D8 device");
    Object<ID3D11Device> d3d11;
    Object<ID3D11DeviceContext> context;
    Check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     nullptr,0,D3D11_SDK_VERSION,d3d11.Put(),nullptr,context.Put())),
          "create the host's hardware D3D11 device");
    Check(DxvkGPU::Configure(true),"qualify both pinned modules and create the DXVK mapping");
    ContractsDxvk::Consumer consumer;
    Check(consumer.Open(GetCurrentProcessId(),d3d11.p,context.p,true),"open the host-owned GPU transport");
    constexpr unsigned sizes[][2]{{128,96},{1280,960},{3840,2160}};
    unsigned pair=0;
    for(const auto& size:sizes){
        const auto width=size[0],height=size[1];
        if(pair){
            DxvkGPU::Reset();
            pp.BackBufferWidth=width;pp.BackBufferHeight=height;
            Check(SUCCEEDED(device->Reset(&pp)),"reset the imported surfaces at a new resolution");
        }
        for(unsigned phase=0;phase<3;++phase){
            ++pair;
            Reference reference[2];
            const auto ready=DxvkGPU::Snapshot().ready;
            Metadata meta[2]{};ID3D11Texture2D* images[2]{};
            if(!QueuePair(device.p,consumer,width,height,pair,reference)){
                Check(phase==0&&DxvkGPU::Snapshot().ready==ready&&!ReadPair(consumer,meta,images),
                      "reject a different tiled layout before publishing scene frames");
                std::printf("DXVK bridge %ux%u: shared layout rejected, CPU fallback kept.\n",width,height);
                break;
            }
            if(phase==1)DxvkGPU::CpuPublished(3);
            const auto until=GetTickCount()+3000;
            while(DxvkGPU::Snapshot().ready<ready+2&&static_cast<LONG>(GetTickCount()-until)<0){DxvkGPU::Poll();Sleep(1);}
            Check(DxvkGPU::Snapshot().ready>=ready+2,"finish both D3D9 GPU writes");
            if(phase==1){Check(!ReadPair(consumer,meta,images),"CPU publication invalidates previously queued GPU eyes");continue;}
            Check(ReadPair(consumer,meta,images)&&meta[0].frameId==2*pair&&meta[1].frameId==2*pair+1,
                  "accept only the complete current stereo pair");
            for(unsigned eye=0;eye<2;++eye){
                Check((reference[eye][0]&0x00ffffffu)==(Colors[eye]&0x00ffffffu),"reference has the expected distinctive eye colors");
                CheckPixels(d3d11.p,context.p,images[eye],width,height,reference[eye]);
            }
            if(phase==2)
                std::printf("DXVK bridge %ux%u: both eye images match the D3D8 reference, with opaque alpha.\n",width,height);
        }
    }
    DxvkGPU::Reset();device.Reset();api.Reset();DestroyWindow(window);
    std::puts("DXVK hardware bridge: layout qualification, exact stereo, reset and CPU fallback fixtures passed.");
}

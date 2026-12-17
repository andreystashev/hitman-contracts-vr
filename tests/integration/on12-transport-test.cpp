// Real x86 D3D8 renderer -> production GPU producer -> x64 host reader.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <string>
#include "shared/ipc/vr_ipc.hpp"
#include "shared/ipc/on12_frame_ipc.hpp"
struct Control {volatile LONG ready,stage,ack,failed,finish;};
void Name(wchar_t* out,DWORD pid){swprintf(out,100,L"Local\\ContractsVR-On12-Fixture-%lu",pid);}
DWORD Color(unsigned stage,unsigned area){return 0x2b000000u|((stage*31+area*53)%256<<16)|((stage*17+area*41)%256<<8)|((stage*47+area*29)%256);}

#ifdef _WIN64
#define wmain UnusedProductionHostEntry
#include "host/contracts_vr_host.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 2;const DWORD pid=wcstoul(argv[1],nullptr,10);wchar_t name[100];Name(name,pid);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);if(!mapping)return 3;
    auto* control=static_cast<Control*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));
    assert(control);ContractsGPU::Object<ID3D11Device> device;ContractsGPU::Object<ID3D11DeviceContext> context;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,context.Put())));
    HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,pid);assert(parent);
    ContractsOn12::Consumer consumer;CapturedEye eyes[2];unsigned checked=0;const DWORD begin=GetTickCount();
    InterlockedExchange(&control->ready,1);
    while(!control->finish&&WaitForSingleObject(parent,0)==WAIT_TIMEOUT&&GetTickCount()-begin<20000){
        consumer.Poll(pid,device.p,context.p);const unsigned stage=static_cast<unsigned>(control->stage);
        if(stage==7&&checked!=7&&consumer.shared){consumer.RequestCPU("fixture_requests_cpu");checked=7;InterlockedExchange(&control->ack,7);}
        if(!stage||stage==7||stage==checked){Sleep(1);continue;}
        const unsigned eye=stage&1;
        if(!ReadEyeOn12(consumer,eyes[eye],eye,begin,pid,device.p,context.p)){Sleep(1);continue;}
        if(eyes[eye].metadata.frameId!=stage+1)continue;
        const auto& meta=eyes[eye].metadata;
        assert(eyes[eye].on12Transport&&eyes[eye].pixels.empty()&&eyes[eye].readScratch.empty());
        D3D11_TEXTURE2D_DESC desc{};eyes[eye].gpuTexture->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;
        ContractsGPU::Object<ID3D11Texture2D> target,staging;
        auto targetDesc=desc;targetDesc.Usage=D3D11_USAGE_DEFAULT;targetDesc.CPUAccessFlags=0;targetDesc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;
        assert(SUCCEEDED(device->CreateTexture2D(&targetDesc,nullptr,target.Put())));
        assert(ContractsGPU::CopyTo(context.p,target.p,eyes[eye].gpuTexture.p));
        assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,staging.Put())));
        context->CopyResource(staging.p,target.p);D3D11_MAPPED_SUBRESOURCE mapped{};
        assert(SUCCEEDED(context->Map(staging.p,0,D3D11_MAP_READ,0,&mapped)));
        for(unsigned y=0;y<meta.height;++y)for(unsigned x=0;x<meta.width;++x){
            const unsigned area=y<meta.height/4?1:(y>=meta.height/2&&x>=meta.width/2?2:0);
            DWORD pixel=0;std::memcpy(&pixel,static_cast<unsigned char*>(mapped.pData)+y*mapped.RowPitch+x*4,4);
            if(pixel!=(Color(stage,area)|0xff000000u)){
                std::fprintf(stderr,"Pixel mismatch stage=%u xy=%u,%u actual=%08lx expected=%08lx\n",stage,x,y,pixel,Color(stage,area)|0xff000000u);
                InterlockedExchange(&control->failed,1);return 5;
            }
        }
        context->Unmap(staging.p,0);checked=stage;InterlockedExchange(&control->ack,stage);
    }
    const bool ok=checked==8&&!control->failed;UnmapViewOfFile(control);CloseHandle(mapping);CloseHandle(parent);return ok?0:6;
}
#else
#include <d3d8.h>
#include "MinHook.h"
#include "game/render/d3d8_capture.hpp"
#include "game/render/contracts_on12_capture.hpp"
#include "game/render/d3d8_capture.cpp"
Control* control=nullptr;
bool CPU(const std::uint8_t*,bool,std::uint32_t,std::uint32_t,std::uint32_t,std::uint64_t,std::uint32_t,void*){D3D8GPU::CpuPublished(3);return true;}
bool GPU(IDirect3DDevice8* device,void*){
    const unsigned stage=static_cast<unsigned>(control->stage);if(!stage||stage==7)return false;
    VRIPC::EyeMetadata meta{};meta.frameId=stage+1;meta.tick=GetTickCount();meta.poseValid=VRIPC::kSceneFrame;
    meta.headOrientation[3]=1;for(float& f:meta.fov)f=1;
    return D3D8GPU::Try(reinterpret_cast<IUnknown*>(device),stage&1,meta)!=D3D8GPU::Result::Fallback;
}
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 2;assert(MH_Initialize()==MH_OK);wchar_t name[100];Name(name,GetCurrentProcessId());
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name);assert(mapping);
    control=static_cast<Control*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(control);
    // Kill the fixture host on any producer failure, including assertions.
    HANDLE job=CreateJobObjectW(nullptr,nullptr);assert(job);JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;assert(SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limit,sizeof(limit)));
    std::wstring line=L"\""+std::wstring(argv[1])+L"\" "+std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    assert(CreateProcessW(argv[1],line.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,nullptr,&startup,&child));
    assert(AssignProcessToJobObject(job,child.hProcess));ResumeThread(child.hThread);CloseHandle(child.hThread);
    D3D8GPU::Configure(true);D3D8Capture::SetGPUCallbacks(GPU,D3D8GPU::Reset);
    assert(D3D8Capture::Install(CPU,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,argv[2]));D3D8Capture::SetEnabled(true);
    HMODULE renderer=LoadLibraryW(argv[2]);assert(renderer);
    assert(GetProcAddress(renderer,"ContractsOn12RendererVersion"));
    auto create=reinterpret_cast<IDirect3D8*(WINAPI*)(UINT)>(GetProcAddress(renderer,"Direct3DCreate8"));assert(create);
    IDirect3D8* d3d=create(D3D_SDK_VERSION);assert(d3d);
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"ContractsOn12Fixture";
    assert(RegisterClassW(&wc));HWND window=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPED,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
    D3DPRESENT_PARAMETERS parameters{};parameters.Windowed=TRUE;parameters.hDeviceWindow=window;parameters.SwapEffect=D3DSWAPEFFECT_DISCARD;
    parameters.BackBufferWidth=96;parameters.BackBufferHeight=80;parameters.BackBufferFormat=D3DFMT_A8R8G8B8;
    IDirect3DDevice8* device=nullptr;
    assert(SUCCEEDED(d3d->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&parameters,&device)));
    const auto draw=[&](unsigned stage){
        assert(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,Color(stage,0),1,0)));
        D3DRECT top{0,0,static_cast<LONG>(parameters.BackBufferWidth),static_cast<LONG>(parameters.BackBufferHeight/4)};
        D3DRECT bottom{static_cast<LONG>(parameters.BackBufferWidth/2),static_cast<LONG>(parameters.BackBufferHeight/2),static_cast<LONG>(parameters.BackBufferWidth),static_cast<LONG>(parameters.BackBufferHeight)};
        assert(SUCCEEDED(device->Clear(1,&top,D3DCLEAR_TARGET,Color(stage,1),1,0)));
        assert(SUCCEEDED(device->Clear(1,&bottom,D3DCLEAR_TARGET,Color(stage,2),1,0)));
        assert(SUCCEEDED(device->Present(nullptr,nullptr,nullptr,nullptr)));
    };
    for(unsigned stage: {1u,2u,3u,4u,5u,6u,7u,8u}){
        if(stage==3){parameters.BackBufferWidth=128;parameters.BackBufferHeight=96;assert(SUCCEEDED(device->Reset(&parameters)));}
        if(stage==5){InterlockedExchange(&control->stage,0);D3D8GPU::Configure(false);const auto before=D3D8Capture::Snapshot().captured;
            for(unsigned i=0;i<5;++i)draw(0);assert(D3D8Capture::Snapshot().captured>=before+5);D3D8GPU::Configure(true);}
        InterlockedExchange(&control->stage,stage);const DWORD start=GetTickCount();
        if(stage==7){
            while(control->ack!=7&&GetTickCount()-start<5000){draw(7);Sleep(1);}assert(control->ack==7);
            const auto before=D3D8Capture::Snapshot().captured;for(unsigned i=0;i<5;++i)draw(7);
            assert(D3D8Capture::Snapshot().captured>=before+5);assert(SUCCEEDED(device->Reset(&parameters)));continue;
        }
        while(control->ack!=static_cast<LONG>(stage)&&!control->failed&&GetTickCount()-start<5000){draw(stage);Sleep(1);}
        assert(!control->failed&&control->ack==static_cast<LONG>(stage));
    }
    const auto state=D3D8GPU::Snapshot();assert(state.deviceOn12&&state.presentationInterval==D3DPRESENT_INTERVAL_IMMEDIATE&&state.copies>=7&&!state.failures);
    const auto before=D3D8Capture::Snapshot().captured;for(unsigned i=0;i<8;++i)draw(8);
    assert(D3D8Capture::Snapshot().captured==before); // No CPU capture after GPU acceptance.
    InterlockedExchange(&control->finish,1);assert(WaitForSingleObject(child.hProcess,5000)==WAIT_OBJECT_0);
    DWORD code=1;assert(GetExitCodeProcess(child.hProcess,&code)&&code==0);CloseHandle(child.hProcess);CloseHandle(job);
    D3D8Capture::SetEnabled(false);device->Release();d3d->Release();DestroyWindow(window);MH_Uninitialize();
    std::puts("On12 x86 D3D8 -> x64 production host: exact RGB/opaque alpha/orientation, both eyes, GPU swapchain copy, resize/Reset, CPU transitions, consumer-requested fallback/recovery, zero steady-state CPU readbacks; IMMEDIATE verified.");
    UnmapViewOfFile(control);CloseHandle(mapping);return 0;
}
#endif

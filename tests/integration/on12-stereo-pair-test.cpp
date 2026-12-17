// Real x86 GPU producer -> production x64 host. No headset or game process.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
struct Control {volatile LONG ready=0,stage=0,ack=0,finish=0;};
void Name(wchar_t* name,DWORD pid){swprintf(name,100,L"Local\\ContractsVR-Pair-Fixture-%lu",pid);}
DWORD Color(unsigned frame,unsigned area){return 0x21000000u|((frame*31+area*71)%256<<16)|((frame*17+area*53)%256<<8)|((frame*47+area*29)%256);}

#ifdef _WIN64
#define wmain UnusedHostEntry
#include "host/contracts_vr_host.cpp"
#undef wmain
void Pixels(ID3D11Device* device,ID3D11DeviceContext* context,const CapturedEye& eye){
    D3D11_TEXTURE2D_DESC d{};eye.gpuTexture->GetDesc(&d);
    d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=d.MiscFlags=0;
    ContractsGPU::Object<ID3D11Texture2D> staging;assert(SUCCEEDED(device->CreateTexture2D(&d,nullptr,staging.Put())));
    context->CopyResource(staging.p,eye.gpuTexture.p);D3D11_MAPPED_SUBRESOURCE m{};
    assert(SUCCEEDED(context->Map(staging.p,0,D3D11_MAP_READ,0,&m)));
    for(unsigned y=0;y<d.Height;++y)for(unsigned x=0;x<d.Width;++x){
        DWORD pixel=0;std::memcpy(&pixel,static_cast<const unsigned char*>(m.pData)+y*m.RowPitch+x*4,4);
        assert(pixel==(Color(static_cast<unsigned>(eye.metadata.frameId),y<d.Height/2?0:1)|0xff000000));
    }
    context->Unmap(staging.p,0);
}
int wmain(int argc,wchar_t** argv){
    assert(argc==2);const auto pid=wcstoul(argv[1],nullptr,10);wchar_t name[100];Name(name,pid);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(mapping);
    auto* c=static_cast<Control*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(c);
    ContractsGPU::Object<ID3D11Device> device;ContractsGPU::Object<ID3D11DeviceContext> context;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,context.Put())));
    ContractsOn12::Consumer consumer;CapturedEye eyes[2];const auto start=GetTickCount();unsigned checked=0;
    InterlockedExchange(&c->ready,1);
    while(!c->finish&&GetTickCount()-start<30000){
        consumer.Poll(pid,device.p,context.p);const auto stage=static_cast<unsigned>(c->stage);
        if(!stage||stage==checked){Sleep(1);continue;}
        if(stage==3||stage==5){
            const LONG sequence[2]={eyes[0].sequence,eyes[1].sequence};
            for(unsigned i=0;i<50;++i)assert(!ReadEyesOn12(consumer,eyes,start,pid,device.p,context.p));
            assert(eyes[0].sequence==sequence[0]&&eyes[1].sequence==sequence[1]);
            Pixels(device.p,context.p,eyes[0]);Pixels(device.p,context.p,eyes[1]);
        }else{
            // Producer publication is asynchronous. Wait for the fixture's
            // deliberately queued batch before asserting which ready pair is
            // newest; normal production polling itself remains nonblocking.
            std::uint64_t lastValue=0;
            for(const auto& slot:consumer.shared->slots)lastValue=std::max(lastValue,slot.value);
            const auto gpuDeadline=GetTickCount()+3000;
            while(consumer.ready->GetCompletedValue()<lastValue&&static_cast<LONG>(gpuDeadline-GetTickCount())>0)Sleep(1);
            const unsigned frame=stage==1?20:stage==2?22:stage==4?24:stage==6?28:stage==7?32:2;
            const auto deadline=GetTickCount()+3000;bool read=false;
            while(!(read=ReadEyesOn12(consumer,eyes,start,pid,device.p,context.p))&&static_cast<LONG>(deadline-GetTickCount())>0)Sleep(1);
            if(!read||eyes[0].metadata.frameId!=frame||eyes[1].metadata.frameId!=frame+1)
                std::fprintf(stderr,"Pair stage %u: read=%u frames=%llu/%llu expected=%u/%u reason=%s\n",stage,unsigned(read),static_cast<unsigned long long>(eyes[0].metadata.frameId),static_cast<unsigned long long>(eyes[1].metadata.frameId),frame,frame+1,consumer.reason);
            assert(read&&eyes[0].metadata.frameId==frame&&eyes[1].metadata.frameId==frame+1);
            assert(eyes[0].on12Transport&&eyes[1].on12Transport&&eyes[0].pixels.empty()&&eyes[1].pixels.empty());
            Pixels(device.p,context.p,eyes[0]);Pixels(device.p,context.p,eyes[1]);
            const LONG sequence[2]={eyes[0].sequence,eyes[1].sequence};
            // Older complete pairs left in the ring must not roll back output.
            assert(!ReadEyesOn12(consumer,eyes,start,pid,device.p,context.p));
            assert(eyes[0].sequence==sequence[0]&&eyes[1].sequence==sequence[1]);
        }
        checked=stage;InterlockedExchange(&c->ack,stage);
    }
    assert(checked==8&&eyes[0].metadata.width==96&&eyes[0].on12PairReads==6);
    UnmapViewOfFile(c);CloseHandle(mapping);return 0;
}
#else
#include "shared/graphics/on12_frame_producer.hpp"
extern IDirect3D9* WINAPI ContractsDirect3DCreate9On12(UINT);
int wmain(int argc,wchar_t** argv){
    using namespace ContractsOn12;assert(argc==2);wchar_t name[100];Name(name,GetCurrentProcessId());
    Handle mapping;mapping.p=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name);assert(mapping.p);
    auto* c=static_cast<Control*>(MapViewOfFile(mapping.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(c);
    Handle job;job.p=CreateJobObjectW(nullptr,nullptr);assert(job.p);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    assert(SetInformationJobObject(job.p,JobObjectExtendedLimitInformation,&limit,sizeof(limit)));
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    auto command=L"\""+std::wstring(argv[1])+L"\" "+std::to_wstring(GetCurrentProcessId());
    assert(CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,nullptr,&startup,&child));
    assert(AssignProcessToJobObject(job.p,child.hProcess));ResumeThread(child.hThread);CloseHandle(child.hThread);
    Producer producer;assert(producer.Open(GetCurrentProcessId()));
    Object<IDirect3D9> api;api.p=ContractsDirect3DCreate9On12(D3D_SDK_VERSION);assert(api.p);
    HWND window=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,64,48,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);assert(window);
    D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.hDeviceWindow=window;p.SwapEffect=D3DSWAPEFFECT_DISCARD;
    p.BackBufferWidth=64;p.BackBufferHeight=48;p.BackBufferFormat=D3DFMT_A8R8G8B8;p.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    Object<IDirect3DDevice9> device;assert(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&p,device.Put())));
    Object<IDirect3DSurface9> back;assert(SUCCEEDED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put())));
    const auto publish=[&](unsigned frame){
        assert(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,Color(frame,0),1,0)));
        D3DRECT lower{0,static_cast<LONG>(p.BackBufferHeight/2),static_cast<LONG>(p.BackBufferWidth),static_cast<LONG>(p.BackBufferHeight)};
        assert(SUCCEEDED(device->Clear(1,&lower,D3DCLEAR_TARGET,Color(frame,1),1,0)));
        VRIPC::EyeMetadata meta{};meta.width=p.BackBufferWidth;meta.height=p.BackBufferHeight;meta.stride=meta.width*4;
        meta.frameId=frame;meta.tick=GetTickCount();meta.poseValid=VRIPC::kSceneFrame;meta.headOrientation[3]=1;for(auto& f:meta.fov)f=1;
        const auto start=GetTickCount();PublishResult result;unsigned slot=0;
        do{result=producer.Try(device.p,back.p,1u<<(frame&1),meta,static_cast<unsigned>(Atomic(producer.shared->cpuEpoch[frame&1])),slot);
            if(result!=PublishResult::Published)Sleep(1);
        }while(result!=PublishResult::Published&&GetTickCount()-start<3000);
        assert(result==PublishResult::Published);
    };
    const auto consume=[&](unsigned stage){
        InterlockedExchange(&c->stage,stage);const auto start=GetTickCount();
        while(c->ack!=static_cast<LONG>(stage)&&GetTickCount()-start<4000)Sleep(1);
        assert(c->ack==static_cast<LONG>(stage));
    };
    publish(20);publish(21);publish(22);consume(1); // newest left is not the newest complete pair
    publish(23);consume(2);
    publish(24);consume(3); // half a pair cannot replace either committed eye
    publish(25);consume(4);
    publish(26);publish(27);InterlockedIncrement(&producer.shared->cpuEpoch[0]);InterlockedIncrement(&producer.shared->cpuEpoch[1]);consume(5);
    publish(28);publish(29);consume(6);
    publish(30);publish(31);publish(32);publish(33);publish(34);consume(7);
    // Ring is full and left is ahead: retain L32/R33, not ancient L30/R31.
    producer.Invalidate();back.Reset();p.BackBufferWidth=96;assert(SUCCEEDED(device->Reset(&p)));
    assert(SUCCEEDED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put())));
    publish(2);publish(3);consume(8); // new generation may restart source numbering
    InterlockedExchange(&c->finish,1);assert(WaitForSingleObject(child.hProcess,4000)==WAIT_OBJECT_0);
    DWORD code=1;assert(GetExitCodeProcess(child.hProcess,&code)&&code==0);CloseHandle(child.hProcess);
    assert(!producer.failures);DestroyWindow(window);UnmapViewOfFile(c);
    std::puts("On12 coherent stereo: real x86/x64 GPU pixels/alpha/orientation, latest complete pair with a newer unmatched eye, atomic host commit, no rollback/repeat, CPU epoch invalidation, resize/Reset and source numbering restart passed.");
    return 0;
}
#endif

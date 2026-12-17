// Actual x86 VRBridge publisher -> production x64 CPU pair collector/D3D11.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "shared/ipc/vr_ipc.hpp"
struct Control {volatile LONG ready=0,stage=0,ack=0,finish=0;DWORD tick=0;};
void ControlName(wchar_t* name,DWORD pid){swprintf(name,100,L"Local\\ContractsVR-CPU-Pair-%lu",pid);}
DWORD Color(unsigned frame,unsigned area){return 0x24000000u|((frame*31+area*71)%256<<16)|((frame*17+area*53)%256<<8)|((frame*47+area*29)%256);}

#ifdef _WIN64
#define wmain UnusedHostEntry
#include "host/contracts_vr_host.cpp"
#undef wmain
void Pixels(ID3D11Device* device,ID3D11DeviceContext* context,const CapturedEye& eye){
    const auto verify=[&](const unsigned char* data,unsigned stride){
        for(unsigned y=0;y<eye.metadata.height;++y)for(unsigned x=0;x<eye.metadata.width;++x){
            DWORD pixel=0;std::memcpy(&pixel,data+y*stride+x*4,4);
            assert(pixel==(Color(static_cast<unsigned>(eye.metadata.frameId),y<eye.metadata.height/2?0:1)|0xff000000));
        }
    };
    if(!eye.gpuTexture.p){verify(eye.pixels.data(),eye.metadata.stride);return;}
    D3D11_TEXTURE2D_DESC d{};eye.gpuTexture->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=d.MiscFlags=0;
    ContractsGPU::Object<ID3D11Texture2D> staging;assert(SUCCEEDED(device->CreateTexture2D(&d,nullptr,staging.Put())));
    context->CopyResource(staging.p,eye.gpuTexture.p);D3D11_MAPPED_SUBRESOURCE m{};
    assert(SUCCEEDED(context->Map(staging.p,0,D3D11_MAP_READ,0,&m)));
    verify(static_cast<const unsigned char*>(m.pData),m.RowPitch);context->Unmap(staging.p,0);
}
int wmain(int argc,wchar_t** argv){
    assert(argc==2);const DWORD pid=wcstoul(argv[1],nullptr,10);wchar_t name[100];ControlName(name,pid);
    HANDLE map=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(map);
    auto* c=static_cast<Control*>(MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(c);
    VRIPC::MappingName(name,100,pid);HANDLE frames=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(frames);
    auto* shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(frames,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));assert(shared);
    ContractsGPU::Object<ID3D11Device> device;ContractsGPU::Object<ID3D11DeviceContext> context;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,context.Put())));
    CPUFrameCollector collector;CapturedEye eyes[2];const DWORD start=GetTickCount();c->tick=start;
    InterlockedExchange(&shared->hostHeartbeatTick,GetTickCount());
    InterlockedExchange(&c->ready,1);unsigned checked=0;
    while(!c->finish&&GetTickCount()-start<30000){
        InterlockedExchange(&shared->hostHeartbeatTick,GetTickCount());const unsigned stage=static_cast<unsigned>(c->stage);
        if(!stage||stage==checked){Sleep(1);continue;}
        const LONG sequence[2]={eyes[0].sequence,eyes[1].sequence};bool changed[2]{};
        collector.Read(*shared,eyes,changed,start,device.p,context.p);
        const bool pending=stage==2||stage==3||stage==6||stage==9||stage==13;
        if(pending){
            assert(!changed[0]&&!changed[1]&&eyes[0].sequence==sequence[0]&&eyes[1].sequence==sequence[1]);
        }else{
            const unsigned frame=stage==1?20:stage==4?22:stage==5?24:stage==7?26:stage==8?1000:stage==10?30:stage==11?32:stage==12?34:36;
            assert(changed[0]&&changed[1]&&eyes[0].metadata.frameId==frame&&eyes[1].metadata.frameId==(stage==8?frame:frame+1));
            if(stage==8||stage==11)assert(!eyes[0].gpuTexture.p&&!eyes[1].gpuTexture.p);
            else assert(eyes[0].gpuTexture.p&&eyes[1].gpuTexture.p);
        }
        Pixels(device.p,context.p,eyes[0]);Pixels(device.p,context.p,eyes[1]);
        // Re-polling does not re-submit or roll back a retained source pair.
        bool again[2]{};collector.Read(*shared,eyes,again,start,device.p,context.p);assert(!again[0]&&!again[1]);
        checked=stage;InterlockedExchange(&c->ack,stage);
    }
    assert(checked==14&&eyes[0].cpuPairReads==7&&eyes[0].metadata.width==128);
    UnmapViewOfFile(shared);CloseHandle(frames);UnmapViewOfFile(c);CloseHandle(map);return 0;
}
#else
#include "game/core/vr_bridge.cpp"
int wmain(int argc,wchar_t** argv){
    assert(argc==2);const DWORD pid=GetCurrentProcessId();wchar_t name[100];ControlName(name,pid);
    HANDLE map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name);assert(map);
    auto* c=static_cast<Control*>(MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(c);
    VRBridge::SetDirectUploadEnabled(true);assert(VRBridge::OpenMapping());VRBridge::requested=true;
    auto* shared=VRBridge::mapping.load();InterlockedExchange(&shared->hostReady,1);InterlockedExchange(&shared->captureEnabled,1);
    auto& left=VRBridge::producer.Eye(0);auto& right=VRBridge::producer.Eye(1);
    HANDLE job=CreateJobObjectW(nullptr,nullptr);assert(job);JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;assert(SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)));
    auto command=L"\""+std::wstring(argv[1])+L"\" "+std::to_wstring(pid);STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    assert(CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,nullptr,&startup,&child));
    assert(AssignProcessToJobObject(job,child.hProcess));ResumeThread(child.hThread);CloseHandle(child.hThread);
    const auto until=[&](auto test){const auto start=GetTickCount();while(!test()){assert(GetTickCount()-start<5000);Sleep(1);}};
    until([&]{return c->ready!=0;});unsigned width=96,height=64;
    const auto publish=[&](unsigned eye,unsigned frame,unsigned kind=VRIPC::kSceneFrame){
        VRIPC::EyeMetadata m{};m.width=width;m.height=height;m.stride=width*4;m.frameId=frame;m.tick=c->tick;m.poseValid=kind;
        m.headOrientation[3]=1;for(auto& f:m.fov)f=1;
        std::vector<unsigned char> pixels(std::size_t(width)*height*4);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const DWORD color=Color(frame,y<height/2?0:1);std::memcpy(pixels.data()+std::size_t(y)*m.stride+x*4,&color,4);}
        assert(VRBridge::Publish(eye,m,pixels.data(),m.stride,true));
    };
    const auto consume=[&](unsigned stage){InterlockedExchange(&c->stage,stage);until([&]{return c->ack==static_cast<LONG>(stage);});};
    publish(0,20);publish(1,21);consume(1);
    publish(0,22);consume(2);publish(0,24);consume(3);
    publish(1,23);consume(4);publish(1,25);consume(5);
    publish(0,26);consume(6);publish(0,28);publish(1,27);consume(7);
    publish(0,1000,VRIPC::kScopeFrame);publish(1,1000,VRIPC::kScopeFrame);consume(8);
    publish(0,30);consume(9);publish(1,31);consume(10);
    left.uploadFeatures=right.uploadFeatures=0;
    publish(0,32);publish(1,33);consume(11);
    left.uploadFeatures=right.uploadFeatures=VRIPC::kDirectUploadLease;
    width=128;height=96;publish(0,34);publish(1,35);consume(12);
    publish(0,36);publish(1,37);InterlockedIncrement(&right.sequence);consume(13);
    InterlockedIncrement(&right.sequence);consume(14);
    InterlockedExchange(&c->finish,1);assert(WaitForSingleObject(child.hProcess,5000)==WAIT_OBJECT_0);
    DWORD code=1;assert(GetExitCodeProcess(child.hProcess,&code)&&code==0);CloseHandle(child.hProcess);CloseHandle(job);
    VRBridge::mapping=nullptr;VRBridge::producer.Close();UnmapViewOfFile(c);CloseHandle(map);
    std::puts("CPU stereo x86->x64: exact GPU/CPU pixels, protected committed texture, latest complete pair despite newer left, no replay, scope barrier, old publisher/recovery, resize and odd publication passed; IPCv8 unchanged.");return 0;
}
#endif

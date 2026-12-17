// Original system D3D8 / DXVK -> production bridge -> actual x64 host reader.
// Private hidden devices only; never modifies or launches an installed game.
#if defined(_WIN64)
#define wmain ContractsHostTestEntry
#include "host/contracts_vr_host.cpp"
#undef wmain
#else
#include "game/core/vr_bridge.cpp"
#include "game/render/d3d8_capture.cpp"
#endif
#include <cassert>
#include <string>
#include <vector>

namespace DirectUploadTest {
struct Control {volatile LONG command,ack;std::uint32_t width,height,serial,kind;};
static_assert(sizeof(Control)==24,"x86/x64 test control ABI");
void Name(wchar_t* name,DWORD pid){swprintf(name,100,L"Local\\ContractsVR-DirectTest-%lu",pid);}
template<class P> void Until(P ready){const auto start=GetTickCount();while(!ready()){assert(GetTickCount()-start<20000);Sleep(1);}}
std::uint32_t Color(unsigned quadrant,unsigned serial){
    constexpr std::uint32_t values[]={0x00314b97,0x007b35c1,0x00129762,0x00d48e19};
    return (values[quadrant]^(serial*0x00010307u&0x003f3f3f))|0xff000000u;
}
void Verify(const unsigned char* pixels,unsigned pitch,const Control& control){
    for(unsigned y=0;y<control.height;++y)for(unsigned x=0;x<control.width;++x){
        std::uint32_t actual=0;std::memcpy(&actual,pixels+std::size_t(y)*pitch+x*4,4);
        assert(actual==Color((x>=control.width/2?1:0)+(y>=control.height/2?2:0),control.serial));
    }
}
#if defined(_WIN64)
void VerifyGPU(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* image,const Control& control){
    D3D11_TEXTURE2D_DESC desc{};image->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ContractsGPU::Object<ID3D11Texture2D> stage;assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,stage.Put())));
    context->CopyResource(stage.p,image);D3D11_MAPPED_SUBRESOURCE map{};assert(SUCCEEDED(context->Map(stage.p,0,D3D11_MAP_READ,0,&map)));
    Verify(static_cast<const unsigned char*>(map.pData),map.RowPitch,control);context->Unmap(stage.p,0);
}
void ReaderCheck(VRIPC::SharedFrames* shared,ID3D11Device* device,ID3D11DeviceContext* context,Control& control){
    for(unsigned side=0;side<2;++side){
        auto& frame=shared->eyes[side];CapturedEye legacy,direct;
        assert(ReadEye(frame,legacy,0));Verify(legacy.pixels.data(),legacy.metadata.stride,control);
        assert(ReadEyeDirect(frame,direct,0,device,context));assert(!direct.gpuTransport&&direct.gpuTexture.p);
        assert(direct.pixels.empty()&&direct.readScratch.empty()&&direct.directUploadCalls==1);
        assert(direct.directUploadBytes==std::uint64_t(control.width)*control.height*4);
        VerifyGPU(device,context,direct.gpuTexture.p,control);
        assert(!ReadEyeDirect(frame,direct,0,device,context)); // no repeated upload
        assert(!ReadEyeDirect(frame,legacy,GetTickCount()+1000,device,context));
        {VRIPC::UploadLease held(frame,-1);assert(held);CapturedEye blocked;assert(!ReadEyeDirect(frame,blocked,0,device,context));}
        const auto features=frame.uploadFeatures;frame.uploadFeatures=0;CapturedEye oldProducer;
        assert(!ReadEyeDirect(frame,oldProducer,0,device,context));assert(ReadEye(frame,oldProducer,0));frame.uploadFeatures=features;
        InterlockedIncrement(&frame.sequence);CapturedEye incomplete;assert(!ReadEyeDirect(frame,incomplete,0,device,context));InterlockedIncrement(&frame.sequence);
        const auto kind=frame.metadata.poseValid;frame.metadata.poseValid=VRIPC::kScopeFrame;CapturedEye scope;
        assert(!ReadEyeDirect(frame,scope,0,device,context)&&ReadEye(frame,scope,0));frame.metadata.poseValid=kind;
        D3D11_TEXTURE2D_DESC desc{};direct.gpuTexture->GetDesc(&desc);desc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;
        ContractsGPU::Object<ID3D11Texture2D> target;assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,target.Put())));
        assert(ContractsGPU::CopyTo(context,target.p,direct.gpuTexture.p));
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        ContractsGPU::Object<ID3D11Texture2D> sample;assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,sample.Put())));
        context->CopyResource(sample.p,target.p);VerifyGPU(device,context,sample.p,control);
    }
}
void Benchmark(VRIPC::SharedFrames* shared,ID3D11Device* device,ID3D11DeviceContext* context,Control& control){
    auto& frame=shared->eyes[0];CapturedEye legacy,direct;
    assert(ReadEye(frame,legacy,0)&&ReadEyeDirect(frame,direct,0,device,context));
    D3D11_TEXTURE2D_DESC desc{};direct.gpuTexture->GetDesc(&desc);
    ContractsGPU::Object<ID3D11Texture2D> target;assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,target.Put())));
    constexpr unsigned Count=64;std::uint64_t oldUs=0,newUs=0;
    for(unsigned round=0;round<4;++round)for(unsigned mode=0;mode<2;++mode){
        const auto begin=FrameMetrics::Counter();
        for(unsigned i=0;i<Count;++i){
            if(mode==0){legacy.cpuSequence=0;assert(ReadEye(frame,legacy,0));context->UpdateSubresource(target.p,0,nullptr,legacy.pixels.data(),legacy.metadata.stride,0);}
            else {direct.cpuSequence=0;assert(ReadEyeDirect(frame,direct,0,device,context));assert(ContractsGPU::CopyTo(context,target.p,direct.gpuTexture.p));}
        }
        const auto elapsed=FrameMetrics::Microseconds(begin);if(mode) newUs+=elapsed;else oldUs+=elapsed;
    }
    std::printf("Direct IPC upload microbenchmark %ux%u: legacy %.3f ms/image, direct %.3f ms/image (host enqueue wall time, no headset/FPS claim).\n",
        control.width,control.height,oldUs/(4.*Count*1000),newUs/(4.*Count*1000));std::fflush(stdout);
}
int Main(int argc,wchar_t** argv){
    assert(argc==2);const DWORD pid=wcstoul(argv[1],nullptr,10);wchar_t name[100];Name(name,pid);
    const auto controlMap=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(controlMap);
    auto* control=static_cast<Control*>(MapViewOfFile(controlMap,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(control);
    VRIPC::MappingName(name,100,pid);const auto mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(mapping);
    auto* shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));assert(VRIPC::Compatible(shared,pid));
    ContractsGPU::Object<ID3D11Device> device;ContractsGPU::Object<ID3D11DeviceContext> context;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,context.Put())));
    InterlockedExchange(&control->ack,1);const auto started=GetTickCount();
    while(GetTickCount()-started<90000){
        InterlockedExchange(&shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
        const auto command=InterlockedCompareExchange(&control->command,0,0);
        if(command==2)break;
        if(command==1){ReaderCheck(shared,device.p,context.p,*control);InterlockedExchange(&control->command,0);InterlockedIncrement(&control->ack);}
        if(command==3){Benchmark(shared,device.p,context.p,*control);InterlockedExchange(&control->command,0);InterlockedIncrement(&control->ack);}
        if(command==4){VRIPC::UploadLease lease(shared->eyes[0],static_cast<LONG>(GetCurrentProcessId()));assert(lease);
            InterlockedIncrement(&control->ack);Until([&]{return InterlockedCompareExchange(&control->command,0,0)==0;});}
        Sleep(1);
    }
    UnmapViewOfFile(shared);CloseHandle(mapping);UnmapViewOfFile(control);CloseHandle(controlMap);return 0;
}
#else
Control* control=nullptr;unsigned accepted=0;
bool Frame(const std::uint8_t* pixels,bool opaque,std::uint32_t w,std::uint32_t h,std::uint32_t stride,std::uint64_t id,std::uint32_t tick,void*){
    assert(w==control->width&&h==control->height&&opaque&&id);
    VRIPC::EyeMetadata metadata{};metadata.width=w;metadata.height=h;metadata.stride=w*4;
    metadata.tick=tick;metadata.poseValid=control->kind;metadata.headOrientation[3]=1;for(float& f:metadata.fov)f=1;
    for(unsigned eye=0;eye<2;++eye){metadata.frameId=std::uint64_t(control->serial)*2+eye;assert(VRBridge::Publish(eye,metadata,pixels,stride,opaque));}
    ++accepted;return true;
}
int Main(int argc,wchar_t** argv){
    assert(argc==3||argc==4);const bool lockable=argc==4;const DWORD pid=GetCurrentProcessId();wchar_t name[100];Name(name,pid);
    auto controlMap=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name);assert(controlMap);
    control=static_cast<Control*>(MapViewOfFile(controlMap,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(control);std::memset(control,0,sizeof(*control));
    control->width=640;control->height=480;control->serial=1;control->kind=VRIPC::kSceneFrame;
    VRBridge::SetDirectUploadEnabled(true);assert(VRBridge::OpenMapping());auto* shared=VRBridge::mapping.load();VRBridge::requested=true;
    auto& left=VRBridge::producer.Eye(0);auto& right=VRBridge::producer.Eye(1);
    InterlockedExchange(&shared->hostReady,1);InterlockedExchange(&shared->captureEnabled,1);
    assert(left.uploadFeatures==VRIPC::kDirectUploadLease&&right.uploadFeatures==VRIPC::kDirectUploadLease);
    wchar_t command[2048];swprintf(command,2048,L"\"%ls\" %lu",argv[1],pid);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
    // Keep the child's stdout for the benchmark report, without opening a window.
    startup.dwFlags=STARTF_USESTDHANDLES;startup.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);startup.hStdError=GetStdHandle(STD_ERROR_HANDLE);startup.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    const auto job=CreateJobObjectW(nullptr,nullptr);assert(job);JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    assert(SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)));
    assert(CreateProcessW(argv[1],command,nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process));CloseHandle(process.hThread);
    assert(AssignProcessToJobObject(job,process.hProcess));
    Until([&]{return control->ack==1;});
    const auto send=[&](LONG cmd){const auto ack=control->ack;InterlockedExchange(&control->command,cmd);Until([&]{return control->ack>ack;});};
    std::wstring backend=argv[2];const auto slash=backend.find_last_of(L"\\/");assert(slash!=std::wstring::npos);
    assert(SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS));assert(AddDllDirectory(backend.substr(0,slash).c_str()));
    auto module=LoadLibraryExW(backend.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);assert(module);
    auto create=reinterpret_cast<IDirect3D8*(WINAPI*)(UINT)>(GetProcAddress(module,"Direct3DCreate8"));assert(create);auto* api=create(D3D_SDK_VERSION);assert(api);
    WNDCLASSW klass{};klass.hInstance=GetModuleHandleW(nullptr);klass.lpfnWndProc=DefWindowProcW;klass.lpszClassName=L"ContractsDirectD3D8Test";assert(RegisterClassW(&klass));
    auto window=CreateWindowW(klass.lpszClassName,L"",WS_POPUP,0,0,1600,1200,nullptr,nullptr,klass.hInstance,nullptr);assert(window&&!IsWindowVisible(window));
    const auto parameters=[&]{D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.hDeviceWindow=window;p.SwapEffect=D3DSWAPEFFECT_DISCARD;p.BackBufferCount=1;
        p.BackBufferWidth=control->width;p.BackBufferHeight=control->height;p.BackBufferFormat=D3DFMT_X8R8G8B8;p.Flags=lockable?D3DPRESENTFLAG_LOCKABLE_BACKBUFFER:0;return p;};
    IDirect3DDevice8* device=nullptr;auto pp=parameters();
    const auto created=api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&pp,&device);
    if(FAILED(created)){D3DDISPLAYMODE mode{};const auto display=api->GetAdapterDisplayMode(0,&mode);
        std::fprintf(stderr,"Private native D3D8 CreateDevice failed: HRESULT=0x%08lx; display=0x%08lx %ux%u format=%u; backend=%ls\n",static_cast<unsigned long>(created),static_cast<unsigned long>(display),mode.Width,mode.Height,static_cast<unsigned>(mode.Format),backend.c_str());}
    assert(SUCCEEDED(created));
    assert(MH_Initialize()==MH_OK);assert(D3D8Capture::Install(Frame,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,backend.c_str()));D3D8Capture::SetEnabled(true);
    const auto render=[&]{
        const LONG w=control->width,h=control->height;const D3DRECT rects[]={{0,0,w/2,h/2},{w/2,0,w,h/2},{0,h/2,w/2,h},{w/2,h/2,w,h}};
        assert(SUCCEEDED(device->BeginScene()));for(unsigned q=0;q<4;++q)assert(SUCCEEDED(device->Clear(1,rects+q,D3DCLEAR_TARGET,Color(q,control->serial)&0xffffff,1,0)));
        assert(SUCCEEDED(device->EndScene()));assert(SUCCEEDED(device->Present(nullptr,nullptr,nullptr,nullptr)));send(1);
    };
    // Even a lockable native backbuffer must use the compatible path by
    // default; a successful lock alone did not establish mission stability.
    render();const auto defaultReadback=D3D8Capture::Snapshot();
    assert(defaultReadback.systemMemoryReadbacks==1&&!defaultReadback.directBackbufferReadbacks&&!defaultReadback.directBackbufferRejected);
    D3D8Capture::SetDirectReadbackPolicy(-1);
    ++control->serial;render();control->kind=VRIPC::kUiFrame;++control->serial;render();
    control->kind=VRIPC::kSceneFrame;control->width=1600;control->height=1200;pp=parameters();assert(SUCCEEDED(device->Reset(&pp)));++control->serial;render();send(3);
    // A leased eye must not be overwritten by production Publish.
    send(4);const auto sequence=left.sequence;const auto metadata=left.metadata;
    std::uint32_t dummy=0;assert(!VRBridge::Publish(0,metadata,reinterpret_cast<const unsigned char*>(&dummy),metadata.stride,false));
    assert(left.sequence==sequence);InterlockedExchange(&control->command,0);
    Until([&]{return InterlockedCompareExchange(&left.uploadLease,0,0)==0;});
    InterlockedExchange(&control->command,2);assert(WaitForSingleObject(process.hProcess,20000)==WAIT_OBJECT_0);DWORD exitCode=1;GetExitCodeProcess(process.hProcess,&exitCode);assert(exitCode==0);CloseHandle(process.hProcess);
    const auto stats=D3D8Capture::Snapshot();assert(stats.failures==0&&accepted==4);
    assert(stats.directBackbufferReadbacks+stats.systemMemoryReadbacks==4);
    if(stats.systemD3D8&&lockable)assert(stats.directBackbufferReadbacks==3&&stats.systemMemoryReadbacks==1);
    else assert(!stats.directBackbufferReadbacks&&stats.systemMemoryReadbacks==4);
    if(stats.systemD3D8&&!lockable)assert(stats.directBackbufferRejected==2); // initial device, then Reset
    std::printf("D3D8 backend -> x86 production Publish -> x64 direct GPU upload: %u frames, exact pixels/alpha/orientation; scene/panel, Reset, old producer, odd sequence and leased writer checks passed. Backend: %ls\n",accepted,backend.c_str());
    D3D8Capture::SetEnabled(false);device->Release();api->Release();DestroyWindow(window);
    VRBridge::mapping=nullptr;VRBridge::producer.Close();UnmapViewOfFile(control);CloseHandle(controlMap);CloseHandle(job);return 0;
}
#endif
}
int wmain(int argc,wchar_t** argv){return DirectUploadTest::Main(argc,argv);}

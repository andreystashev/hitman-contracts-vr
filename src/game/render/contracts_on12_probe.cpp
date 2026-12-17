// Headset-independent prerequisite check. Runs before any game DLL is replaced.
// Exercises the production sharing path; its one-pixel CPU read is diagnostic only.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "shared/graphics/on12_frame_producer.hpp"
#include "shared/graphics/on12_frame_consumer.hpp"
#include <cstdio>

extern IDirect3D9* WINAPI ContractsDirect3DCreate9On12(UINT);
namespace {
int Fail(const char* stage) {
    std::fprintf(stderr,"On12 unavailable: %s. Select Original, or update Windows/graphics drivers.\n",stage);
    return 1;
}
struct Window {
    HWND value=nullptr;
    ~Window(){if(value)DestroyWindow(value);}
};
}
int wmain(){
    using namespace ContractsOn12;
    wchar_t system[MAX_PATH]{};
    if(!GetSystemDirectoryW(system,MAX_PATH))return Fail("system directory");
    const auto d3dx=std::wstring(system)+L"\\d3dx9_43.dll";
    HMODULE library=LoadLibraryExW(d3dx.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!library)return Fail("Microsoft x86 D3DX9_43 missing (install the DirectX End-User Runtime)");
    FreeLibrary(library);
    Object<IDirect3D9> api;api.p=ContractsDirect3DCreate9On12(D3D_SDK_VERSION);
    if(!api.p)return Fail("Microsoft Direct3DCreate9On12");
    Window window;window.value=CreateWindowExW(0,L"STATIC",L"Contracts On12 check",WS_POPUP,0,0,32,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!window.value)return Fail("test window");
    D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.hDeviceWindow=window.value;
    p.BackBufferWidth=p.BackBufferHeight=32;p.BackBufferFormat=D3DFMT_A8R8G8B8;
    p.SwapEffect=D3DSWAPEFFECT_DISCARD;p.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    Object<IDirect3DDevice9> source;
    if(FAILED(api->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window.value,D3DCREATE_HARDWARE_VERTEXPROCESSING,&p,source.Put())))return Fail("hardware On12 device");
    Object<Device9On12> bridge;
    if(FAILED(source->QueryInterface(iid9on12,reinterpret_cast<void**>(bridge.Put()))))return Fail("D3D9On12 resource interop");
    Object<ID3D12Device> device12;
    if(FAILED(bridge->GetD3D12Device(__uuidof(ID3D12Device),reinterpret_cast<void**>(device12.Put()))))return Fail("D3D12 device");
    const auto luid=device12->GetAdapterLuid();
    Object<IDXGIFactory1> factory;Object<IDXGIAdapter1> adapter;
    if(FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(factory.Put()))))return Fail("DXGI factory");
    DXGI_ADAPTER_DESC1 description{};bool found=false;
    for(UINT i=0;SUCCEEDED(factory->EnumAdapters1(i,adapter.Put()));++i){
        if(SUCCEEDED(adapter->GetDesc1(&description))&&SameAdapter(luid,description.AdapterLuid)){found=true;break;}
    }
    if(!found)return Fail("matching adapter");
    Object<ID3D11Device> device;Object<ID3D11DeviceContext> context;
    if(FAILED(D3D11CreateDevice(adapter.p,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,context.Put())))return Fail("D3D11 host device");
    Producer producer;Consumer consumer;
    if(!producer.Open(GetCurrentProcessId())||!consumer.Open(GetCurrentProcessId(),device.p,context.p,true))return Fail(consumer.reason);
    Object<IDirect3DSurface9> back;
    if(FAILED(source->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put()))||
       FAILED(source->Clear(0,nullptr,D3DCLEAR_TARGET,0xff359bc1,1,0)))return Fail("test image");
    VRIPC::EyeMetadata meta{};meta.width=meta.height=32;meta.stride=128;
    meta.tick=GetTickCount();meta.frameId=1;meta.poseValid=VRIPC::kSceneFrame;
    unsigned slot=0;producer.Try(source.p,back.p,1,meta,0,slot);consumer.Tick();
    if(producer.Try(source.p,back.p,1,meta,0,slot)!=PublishResult::Published)return Fail(producer.reason);
    ID3D11Texture2D* image=nullptr;VRIPC::EyeMetadata received{};
    const auto start=GetTickCount();
    while(!consumer.ReadLatest(0,0,received,image)&&GetTickCount()-start<3000)Sleep(1);
    if(!image)return Fail(consumer.reason);
    D3D11_TEXTURE2D_DESC desc{};image->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;
    Object<ID3D11Texture2D> staging;
    if(FAILED(device->CreateTexture2D(&desc,nullptr,staging.Put())))return Fail("test readback texture");
    context->CopyResource(staging.p,image);D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(context->Map(staging.p,0,D3D11_MAP_READ,0,&mapped)))return Fail("test image completion");
    DWORD pixel=0;std::memcpy(&pixel,mapped.pData,4);context->Unmap(staging.p,0);
    if(pixel!=0xff359bc1)return Fail("shared image contents");
    std::printf("On12 prerequisites passed: vendor=%04x device=%04x, D3D12 sharing, D3D11 fences and exact image.\n",description.VendorId,description.DeviceId);
    std::puts("The game and VR compositor must use this same GPU. This check does not validate a headset or every mission effect.");
    return 0;
}

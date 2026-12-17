#define WIN32_LEAN_AND_MEAN
#include "contracts_dxvk_capture.hpp"
#include "shared/graphics/dxvk_frame_producer.hpp"
#include "launcher/profile.hpp"
#include <atomic>

namespace {
ContractsDxvk::Producer producer;
SRWLOCK gate=SRWLOCK_INIT;
std::atomic<bool> enabled{false};
HMODULE dxvk8=nullptr,dxvk9=nullptr;
bool checkedModules=false;
IUnknown* knownSource=nullptr;
IDirect3DDevice9* knownDevice=nullptr;

bool VerifiedModule(HMODULE module,const char* expected){
    if(!module)return false;
    wchar_t path[32768]{};
    char digest[65]{};
    const auto length=GetModuleFileNameW(module,path,static_cast<DWORD>(std::size(path)));
    return length&&length<std::size(path)&&HashFile(path,digest)&&std::strcmp(digest,expected)==0;
}

bool ModuleOwns(HMODULE module,const void* address){
    if(!address)return false;
    HMODULE owner=nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(address),&owner)&&owner==module;
}

bool Read(const void* address,void* output,std::size_t size){
    SIZE_T copied=0;
    return address&&ReadProcessMemory(GetCurrentProcess(),address,output,size,&copied)&&copied==size;
}

bool VerifiedModules(){
    if(!checkedModules){
        checkedModules=true;
        const auto d3d8=GetModuleHandleW(L"d3d8.dll"),d3d9=GetModuleHandleW(L"d3d9.dll");
        if(VerifiedModule(d3d8,"9152ba43386e756790a66f61cdcee01b3287d156d4161c7456d816faa82fc364")&&
           VerifiedModule(d3d9,"265888c31ca78dffa290c39cb7e50bfb02762590e41927906e46fb32f01497fa")){
            dxvk8=d3d8;dxvk9=d3d9;
        }
    }
    return dxvk8&&dxvk9;
}

IDirect3DDevice9* VerifiedDevice(IUnknown* source){
    if(!dxvk8)return nullptr;
    // The bundled x86 DXVK 3.1.1 D3D8 GetCreationParameters thunk
    // reads its wrapped D3D9 device from +0x0c and forwards to slot 9.
    // Confirm that exact thunk before reading the contained COM pointer.
    struct Wrapped {void** table;std::uint32_t reserved[2];IDirect3DDevice9* device;};
    static_assert(sizeof(void*)==4&&offsetof(Wrapped,device)==0x0c,"pinned x86 DXVK wrapper");
    Wrapped wrapper{};
    if(!Read(source,&wrapper,sizeof(wrapper))||!wrapper.device)return nullptr;
    if(source==knownSource&&wrapper.device==knownDevice)return knownDevice;
    if(!ModuleOwns(dxvk8,wrapper.table))return nullptr;
    void* method=nullptr;
    const auto* expected=reinterpret_cast<const unsigned char*>(dxvk8)+0x1630;
    constexpr unsigned char thunk[]{0x8b,0x44,0x24,0x04,0x8b,0x40,0x0c,0x8b,0x10,0x89,0x44,0x24,0x04,0xff,0x62,0x24};
    unsigned char code[sizeof(thunk)]{};
    if(!Read(wrapper.table+9,&method,sizeof(method))||method!=expected||
       !Read(expected,code,sizeof(code))||std::memcmp(code,thunk,sizeof(code)))return nullptr;
    void** backendTable=nullptr;
    void* methods[19]{};
    const auto* backendBase=reinterpret_cast<const unsigned char*>(dxvk9);
    if(!Read(wrapper.device,&backendTable,sizeof(backendTable))||
       reinterpret_cast<const unsigned char*>(backendTable)!=backendBase+0x69d7b0||
       !Read(backendTable,methods,sizeof(methods))||!methods[0]||
       methods[9]!=backendBase+0x7450||methods[18]!=backendBase+0x39b90)return nullptr;
    using Creation=HRESULT(STDMETHODCALLTYPE*)(IUnknown*,D3DDEVICE_CREATION_PARAMETERS*);
    D3DDEVICE_CREATION_PARAMETERS outer{},inner{};
    if(FAILED(reinterpret_cast<Creation>(method)(source,&outer))||FAILED(wrapper.device->GetCreationParameters(&inner))||
       std::memcmp(&outer,&inner,sizeof(inner)))return nullptr;
    knownSource=source;knownDevice=wrapper.device;
    return knownDevice;
}
}

namespace DxvkGPU {
bool Configure(bool value){
    const bool ready=value&&VerifiedModules()&&producer.Open();
    enabled=ready;
    return ready;
}

void Reset(){
    if(!enabled)return;
    AcquireSRWLockExclusive(&gate);
    producer.Invalidate();knownSource=nullptr;knownDevice=nullptr;
    ReleaseSRWLockExclusive(&gate);
}

void CpuPublished(unsigned mask){
    if(!enabled)return;
    for(unsigned eye=0;eye<2;++eye)if(mask&(1u<<eye))
        InterlockedIncrement(&producer.section->shared->source.cpuEpoch[eye]);
}

void Poll(){
    if(!enabled)return;
    AcquireSRWLockExclusive(&gate);producer.Poll();ReleaseSRWLockExclusive(&gate);
}

D3D8GPU::Result Try(IUnknown* source,unsigned eye,VRIPC::EyeMetadata& metadata){
    using Result=D3D8GPU::Result;
    if(!enabled||eye>1||!source)return Result::Fallback;
    AcquireSRWLockExclusive(&gate);
    const auto result=[&](){
        auto* device=VerifiedDevice(source);
        if(!device){producer.reason="unverified_dxvk_d3d8_device";return Result::Fallback;}
        ContractsGPU::Object<IDirect3DSurface9> back;
        D3DSURFACE_DESC desc{};
        if(FAILED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put()))||FAILED(back->GetDesc(&desc))||
           !ContractsDxvk::ValidSize(desc.Width,desc.Height)||
           (desc.Format!=D3DFMT_A8R8G8B8&&desc.Format!=D3DFMT_X8R8G8B8)){
            producer.reason="dxvk_backbuffer_unavailable";return Result::Fallback;
        }
        metadata.width=desc.Width;metadata.height=desc.Height;metadata.stride=desc.Width*4;
        const auto epoch=static_cast<unsigned>(ContractsDxvk::Load(producer.section->shared->source.cpuEpoch[eye]));
        unsigned slot=0;
        const auto queued=producer.Try(device,back.p,1u<<eye,metadata,epoch,slot);
        return queued>0?Result::Published:queued==0?Result::Busy:Result::Fallback;
    }();
    ReleaseSRWLockExclusive(&gate);
    return result;
}

Stats Snapshot(){
    AcquireSRWLockShared(&gate);
    const Stats stats{enabled.load(),knownDevice!=nullptr,producer.copies,producer.ready,producer.busy,producer.failures,producer.reason};
    ReleaseSRWLockShared(&gate);
    return stats;
}
}

#define WIN32_LEAN_AND_MEAN
#include "contracts_on12_capture.hpp"
#include "shared/graphics/on12_frame_producer.hpp"
#include <atomic>

namespace {
ContractsOn12::Producer producer;
SRWLOCK gate=SRWLOCK_INIT;
std::atomic<bool> enabled{false};
bool deviceOn12=false;
std::uint32_t presentationInterval=0;
std::uint32_t multisampleType=0;
IDirect3DDevice9* known=nullptr;
ContractsOn12::Object<IDirect3DSurface9> resolved;
D3DSURFACE_DESC resolveDesc{};
}
namespace D3D8GPU {
void Configure(bool value){
    if(value&&!producer.Open(GetCurrentProcessId()))value=false;
    enabled=value;
}
void CpuPublished(unsigned mask){
    if(!enabled||!producer.shared)return;
    for(unsigned eye=0;eye<2;++eye)if(mask&(1u<<eye))InterlockedIncrement(&producer.shared->cpuEpoch[eye]);
}
void Reset(){
    AcquireSRWLockExclusive(&gate);resolved.Reset();resolveDesc={};producer.Invalidate();known=nullptr;deviceOn12=false;ReleaseSRWLockExclusive(&gate);
}
Result Try(IUnknown* source,unsigned eye,VRIPC::EyeMetadata& metadata){
    if(!enabled||!source||eye>1)return Result::Fallback;
    AcquireSRWLockExclusive(&gate);
    const auto run=[&](){
        ContractsOn12::Object<IDirect3DDevice9> device;
        if(FAILED(source->QueryInterface(__uuidof(IDirect3DDevice9),reinterpret_cast<void**>(device.Put())))){
            producer.reason="source_has_no_d3d9_bridge";return Result::Fallback;
        }
        if(known!=device.p){
            resolved.Reset();resolveDesc={};
            ContractsOn12::Object<Device9On12> bridge;
            deviceOn12=SUCCEEDED(device->QueryInterface(iid9on12,reinterpret_cast<void**>(bridge.Put())));
            known=device.p;
        }
        if(!deviceOn12){producer.reason="source_is_not_d3d9on12";return Result::Fallback;}
        ContractsOn12::Object<IDirect3DSwapChain9> swap;
        D3DPRESENT_PARAMETERS parameters{};
        if(SUCCEEDED(device->GetSwapChain(0,swap.Put()))&&SUCCEEDED(swap->GetPresentParameters(&parameters)))
            presentationInterval=parameters.PresentationInterval;
        ContractsOn12::Object<IDirect3DSurface9> back;
        D3DSURFACE_DESC desc{};
        if(FAILED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put()))||FAILED(back->GetDesc(&desc))){
            producer.reason="backbuffer_unavailable";return Result::Fallback;
        }
        auto* source=back.p;
        multisampleType=desc.MultiSampleType;
        if(desc.MultiSampleType!=D3DMULTISAMPLE_NONE&&desc.Format==D3DFMT_A8R8G8B8){
            if(resolveDesc.Width!=desc.Width||resolveDesc.Height!=desc.Height||resolveDesc.Format!=desc.Format){
                resolved.Reset();resolveDesc=desc;
                device->CreateRenderTarget(desc.Width,desc.Height,desc.Format,D3DMULTISAMPLE_NONE,0,FALSE,resolved.Put(),nullptr);
            }
            if(!resolved.p||FAILED(device->StretchRect(back.p,nullptr,resolved.p,nullptr,D3DTEXF_NONE))){
                producer.reason="multisample_resolve_failed";return Result::Fallback;
            }
            source=resolved.p;
        }
        metadata.width=desc.Width;metadata.height=desc.Height;metadata.stride=desc.Width*4;
        const auto epoch=ContractsOn12::Atomic(producer.shared->cpuEpoch[eye]);unsigned slot=0;
        const auto result=producer.Try(device.p,source,1u<<eye,metadata,static_cast<unsigned>(epoch),slot);
        return result==ContractsOn12::PublishResult::Published?Result::Published:
            result==ContractsOn12::PublishResult::Busy?Result::Busy:Result::Fallback;
    };
    const auto result=run();ReleaseSRWLockExclusive(&gate);return result;
}
Stats Snapshot(){
    AcquireSRWLockShared(&gate);
    Stats result{enabled.load(),deviceOn12,producer.copies,producer.busy,producer.failures,presentationInterval,multisampleType,producer.reason};
    ReleaseSRWLockShared(&gate);return result;
}
}

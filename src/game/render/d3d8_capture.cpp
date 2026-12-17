#include "gpu_buffer_profile.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d8.h>
#include <atomic>
#include <cstring>
#include <vector>
#include <string>
#include "MinHook.h"
#include "d3d8_capture.hpp"
#include "shared/graphics/frame_copy.hpp"
#include "swap_control.hpp"
#include "game/core/native_thread_cpu.hpp"
#include "launcher/contracts_startup_diagnostics.hpp"
#include "shared/frame_trace.hpp"

namespace {
// IDirect3DDevice8 vtable slots (IUnknown first):
// Reset=14, Present=15, SetTransform=37,
// SetVertexShaderConstant=79.
constexpr unsigned kResetSlot=14,kPresentSlot=15,kSetTransformSlot=37,
                   kSetConstantSlot=79;
constexpr unsigned kMaxShaderConstants=96;

using DevicePresent=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,const RECT*,const RECT*,HWND,const RGNDATA*);
using DeviceReset=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,D3DPRESENT_PARAMETERS*);
using DeviceSetTransform=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,D3DTRANSFORMSTATETYPE,const D3DMATRIX*);
using DeviceSetConstant=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*,DWORD,const void*,DWORD);

D3D8Capture::FrameCallback callback=nullptr;
D3D8Capture::FrameBoundaryCallback boundaryCallback=nullptr;
D3D8Capture::BeforeCaptureCallback beforeCaptureCallback=nullptr;
D3D8Capture::GPUFrameCallback gpuFrameCallback=nullptr;
void (*gpuResetCallback)()=nullptr;
void (*gpuIdleCallback)()=nullptr;
void (*deviceAttachCallback)(IDirect3DDevice8*)=nullptr;
void (*deviceResetCallback)()=nullptr;
void* callbackUser=nullptr;
D3D8Capture::TransformCallback transformCallback=nullptr;
void* transformUser=nullptr;
D3D8Capture::ConstantCallback constantCallback=nullptr;
void* constantUser=nullptr;
DevicePresent originalPresent=nullptr;
DeviceReset originalReset=nullptr;
DeviceSetTransform originalSetTransform=nullptr;
DeviceSetConstant originalSetConstant=nullptr;
std::atomic<bool> installed{false},enabled{false};
std::atomic<std::uint64_t> presents{0},captured{0},callbackDrops{0},failures{0};
std::atomic<std::int32_t> lastCaptureResult{S_OK},lastPresentResult{S_OK},installResult{S_OK};
std::atomic<std::uint32_t> lastWidth{0},lastHeight{0},lastFormatCode{0};
std::atomic<std::uint32_t> lastMultisampleType{0};
SRWLOCK resourceLock=SRWLOCK_INIT;
IDirect3DSurface8* systemSurface=nullptr;
IDirect3DSurface8* pairTarget=nullptr;
IDirect3DSurface8* pairImage=nullptr;
IDirect3DSurface8* resolveTarget=nullptr;
IDirect3DDevice8* resolveOwner=nullptr;
D3DSURFACE_DESC resolveDesc{};
IDirect3DDevice8* pairOwner=nullptr;
D3DSURFACE_DESC pairDesc{};
bool leftQueued=false;
bool pendingReadback=false;
D3D8Capture::PairTransfer requestedTransfer=D3D8Capture::PairTransfer::Staged;
D3D8Capture::PairTransfer pairTransfer=D3D8Capture::PairTransfer::Staged;
std::atomic<std::uint64_t> pairReadbacks{0},pairReadbackFailures{0};
std::atomic<std::uint64_t> deferredPairReadbacks{0},lockablePairReadbacks{0};
std::atomic<std::uint64_t> hiddenPresentsSkipped{0},nativeWindowRestores{0};
std::atomic<HWND> nativeRenderWindow{nullptr};
std::atomic<bool> nativePairRejected{false};
int (*pairEye)(IDirect3DDevice8*)=nullptr;
bool (*onLeftQueued)(std::uint32_t)=nullptr;
bool (*onRightQueued)(unsigned,unsigned,bool)=nullptr;
D3D8Capture::PairPixels pairPublish=nullptr;
IDirect3DDevice8* systemDevice=nullptr;
IDirect3DDevice8* directDevice=nullptr;
bool directRejected=false,systemD3D8=false;
// Some native D3D8 drivers accept a direct lock but show intermittent corrupt
// frames in gameplay. A successful LockRect is not a compatibility guarantee.
// Keep this optimization opt-in until those scenes have been validated.
std::atomic<int> directReadbackPolicy{0};
std::atomic<std::uint64_t> directBackbufferReadbacks{0},systemMemoryReadbacks{0},directBackbufferRejected{0};
D3DSURFACE_DESC systemDesc{};
std::vector<std::uint8_t> pixels; // 16-bit format conversion scratch
thread_local bool insidePresent=false;
NativePerf::Metric captureTime,readbackTime,callbackTime,presentTime,frameInterval;
NativePerf::Metric beforeCaptureTime,boundaryTime,gameTime;
NativePerf::Metric gameCpuTime;
std::atomic<std::uint64_t> gameCpuReadFailures{0},gameCpuInvalidIntervals{0},resetEpoch{0};
std::atomic<std::uint32_t> deviceBehaviorFlags{0},deviceAdapterOrdinal{0},deviceType{0};
std::atomic<bool> deviceParametersKnown{false};
thread_local std::uint64_t previousPresent=0,previousFrameEnd=0;
thread_local NativeThreadCPU::Stamp previousFrameCpu;
thread_local IDirect3DDevice8* timingDevice=nullptr;
thread_local std::uint64_t timingResetEpoch=0;
using GetContext=HGLRC(WINAPI*)();
using GetGLDC=HDC(WINAPI*)();
using GetProc=PROC(WINAPI*)(LPCSTR);
using GetInterval=int(WINAPI*)();
using SetInterval=BOOL(WINAPI*)(int);
using Extensions=const char*(WINAPI*)(HDC);
GetContext getGLContext=nullptr;
GetGLDC getGLDC=nullptr;
GetProc getGLProc=nullptr;
std::atomic<bool> disableVSync{false},wineBackend{false},swapControlAvailable{false};
std::atomic<std::int32_t> swapIntervalBefore{-2},swapIntervalAfter{-2};
std::atomic<std::uint64_t> swapIntervalChanges{0},swapIntervalRestores{0},swapIntervalFailures{0};
thread_local SwapControl::Policy swapPolicy;
thread_local HGLRC swapContext=nullptr;
thread_local GetInterval getSwapInterval=nullptr;
thread_local SetInterval setSwapInterval=nullptr;
thread_local IDirect3DDevice8* swapDevice=nullptr;
thread_local HWND swapWindow=nullptr;

NativeThreadCPU::Stamp ThreadCpu(){
    FILETIME created{},exited{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user)){
        ++gameCpuReadFailures;return {};
    }
    const auto ticks=[](const FILETIME& value){return (std::uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
    return {ticks(kernel),ticks(user),true};
}

bool ValidGLProc(PROC value){
    const auto at=reinterpret_cast<std::uintptr_t>(value);
    return at>3&&at!=~std::uintptr_t(0);
}
bool Extension(const char* extensions,const char* name){
    if(!extensions)return false;
    const auto length=std::strlen(name);
    for(const char* at=extensions;(at=std::strstr(at,name));at+=length)
        if((at==extensions||at[-1]==' ')&&(at[length]==' '||!at[length]))return true;
    return false;
}
bool ImportsWine(HMODULE module){
    if(!module)return false;
    const auto* base=reinterpret_cast<const std::uint8_t*>(module);
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<0||dos->e_lfanew>0x1000)return false;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    if(nt->Signature!=IMAGE_NT_SIGNATURE||nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC)return false;
    const auto size=nt->OptionalHeader.SizeOfImage;
    const auto directory=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!directory.VirtualAddress||directory.VirtualAddress>=size||directory.Size>size-directory.VirtualAddress)return false;
    const auto* imports=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base+directory.VirtualAddress);
    const auto count=directory.Size/sizeof(*imports);
    constexpr char name[]="wined3d.dll";
    for(unsigned n=0;n<count&&n<256&&imports[n].Name;++n){
        const auto at=imports[n].Name;
        if(at<size&&sizeof(name)<=size-at&&!_strnicmp(reinterpret_cast<const char*>(base+at),name,sizeof(name)))return true;
    }
    return false;
}
void UpdateSwapControl(IDirect3DDevice8* device,bool forceRestore=false){
    if(!device)return;
    if(swapDevice!=device){
        deviceParametersKnown=false;deviceBehaviorFlags=0;deviceAdapterOrdinal=0;deviceType=0;
        D3DDEVICE_CREATION_PARAMETERS parameters{};
        swapDevice=device;const bool known=SUCCEEDED(device->GetCreationParameters(&parameters));
        swapWindow=known?parameters.hFocusWindow:nullptr;
        DWORD process=0;
        if(!swapWindow||!GetWindowThreadProcessId(swapWindow,&process)||process!=GetCurrentProcessId())swapWindow=nullptr;
        if(swapWindow){deviceBehaviorFlags=parameters.BehaviorFlags;deviceAdapterOrdinal=parameters.AdapterOrdinal;
            deviceType=static_cast<std::uint32_t>(parameters.DeviceType);deviceParametersKnown=true;}
    }
    // Creation metadata is valid for every D3D8 backend. Only WineD3D's
    // current WGL context uses the scoped swap-interval policy below.
    if(!wineBackend||!getGLContext||!getGLDC||!getGLProc)return;
    const auto context=getGLContext();const auto dc=getGLDC();
    if(!context||!dc)return;
    // The extension affects its current DC's window, not every context/process.
    // Never bind a context or modify an unrelated probe/overlay window.
    const auto window=WindowFromDC(dc);
    if(!swapWindow||window!=swapWindow)return;
    if(context!=swapContext){
        swapContext=context;getSwapInterval=nullptr;setSwapInterval=nullptr;
        const auto ext=getGLProc("wglGetExtensionsStringARB");
        const auto get=getGLProc("wglGetSwapIntervalEXT"),set=getGLProc("wglSwapIntervalEXT");
        if(ValidGLProc(ext)&&ValidGLProc(get)&&ValidGLProc(set)&&
           Extension(reinterpret_cast<Extensions>(ext)(dc),"WGL_EXT_swap_control")){
            getSwapInterval=reinterpret_cast<GetInterval>(get);setSwapInterval=reinterpret_cast<SetInterval>(set);
        }
    }
    if(!getSwapInterval||!setSwapInterval)return;
    swapControlAvailable=true;
    const auto interval=getSwapInterval();std::int32_t unseen=-2;
    swapIntervalBefore.compare_exchange_strong(unseen,interval);
    const auto changed=swapPolicy.Step(reinterpret_cast<std::uintptr_t>(window),true,
        !forceRestore&&enabled.load()&&disableVSync.load(),interval,[](int value){return setSwapInterval(value)!=FALSE;});
    if(changed==SwapControl::Change::Applied)++swapIntervalChanges;
    else if(changed==SwapControl::Change::Restored)++swapIntervalRestores;
    else if(changed==SwapControl::Change::Failed)++swapIntervalFailures;
    swapIntervalAfter=changed==SwapControl::Change::None?interval:getSwapInterval();
}

template<class T> void Release(T*& resource) {
    if(resource){resource->Release();resource=nullptr;}
}
void ResetResolve(){
    Release(resolveTarget);resolveOwner=nullptr;resolveDesc={};
}
// A multisampled swap surface needs a full-size resolve before packing it
// into half of the stereo atlas or copying it to system memory.
IDirect3DSurface8* ResolveBackbuffer(IDirect3DDevice8* device,IDirect3DSurface8* back,const D3DSURFACE_DESC& desc){
    if(desc.MultiSampleType==D3DMULTISAMPLE_NONE)return back;
    if(resolveOwner!=device||resolveDesc.Width!=desc.Width||resolveDesc.Height!=desc.Height||resolveDesc.Format!=desc.Format){
        ResetResolve();resolveOwner=device;resolveDesc=desc;
        device->CreateRenderTarget(desc.Width,desc.Height,desc.Format,D3DMULTISAMPLE_NONE,FALSE,&resolveTarget);
    }
    if(resolveTarget&&SUCCEEDED(device->CopyRects(back,nullptr,0,resolveTarget,nullptr)))return resolveTarget;
    Release(resolveTarget);
    return nullptr;
}
void ResetPair(){
    Release(pairTarget);Release(pairImage);pairOwner=nullptr;pairDesc={};leftQueued=pendingReadback=false;
}
bool PublishPairPixels(IDirect3DSurface8* surface,bool deferred) {
    NativePerf::Measure readback(readbackTime);
    D3DLOCKED_RECT lock{};
    const auto hr=GPUBufferProfile::Timed(GPUBufferProfile::PixelMap,[&](){return surface->LockRect(&lock,nullptr,D3DLOCK_READONLY);});
    if(FAILED(hr))return false;
    readback.Finish();
    const auto& desc=pairDesc;
    const bool valid=lock.pBits&&lock.Pitch>0&&FrameCopy::ValidLayout(desc.Width*2,desc.Height,static_cast<unsigned>(lock.Pitch));
    if(valid){
        ++pairReadbacks;captured+=2;
        if(deferred)++deferredPairReadbacks;
        if(surface==pairTarget)++lockablePairReadbacks;
        lastFormatCode=desc.Format;lastWidth=desc.Width;lastHeight=desc.Height;
        lastMultisampleType=desc.MultiSampleType;
        NativePerf::Measure publishTime(callbackTime);
        const auto* data=static_cast<const std::uint8_t*>(lock.pBits);
        if(!pairPublish(data,data+desc.Width*4,lock.Pitch,deferred))++callbackDrops;
    }
    surface->UnlockRect();
    return valid;
}
bool CreatePairSurfaces(IDirect3DDevice8* device,const D3DSURFACE_DESC& desc) {
    using D3D8Capture::PairTransfer;
    pairTransfer=requestedTransfer;
    if(pairTransfer==PairTransfer::Automatic){
        wchar_t dxvk[2]{};
        const bool dxvkLaunch=GetEnvironmentVariableW(L"CONTRACTS_VR_DXVK",dxvk,2)==1&&dxvk[0]==L'1';
        pairTransfer=systemD3D8?PairTransfer::Lockable:dxvkLaunch?PairTransfer::Deferred:PairTransfer::Staged;
    }
    if(pairTransfer==PairTransfer::Lockable){
        if(SUCCEEDED(device->CreateRenderTarget(desc.Width*2,desc.Height,desc.Format,D3DMULTISAMPLE_NONE,TRUE,&pairTarget)))return true;
        pairTransfer=PairTransfer::Staged;
    }
    return SUCCEEDED(device->CreateRenderTarget(desc.Width*2,desc.Height,desc.Format,D3DMULTISAMPLE_NONE,FALSE,&pairTarget))&&
        SUCCEEDED(device->CreateImageSurface(desc.Width*2,desc.Height,desc.Format,&pairImage));
}
// Both eyes render into the native backbuffer. Pack the completed eyes on the
// GPU, then synchronize only once to map the packed image.
bool CapturePair(IDirect3DDevice8* device,int eye){
    using D3D8Capture::PairTransfer;
    if(eye<0){leftQueued=pendingReadback=false;return false;}
    if(eye==0)leftQueued=false;
    else if(!leftQueued)return false;
    NativePerf::Measure measure(captureTime);
    const auto tick=GetTickCount();
    IDirect3DSurface8* back=nullptr;
    D3DSURFACE_DESC desc{};
    HRESULT hr=device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&back);
    if(SUCCEEDED(hr))hr=back->GetDesc(&desc);
    if(FAILED(hr)||!desc.Width||desc.Width>4096||!desc.Height||desc.Height>8192||
       (desc.Format!=D3DFMT_A8R8G8B8&&desc.Format!=D3DFMT_X8R8G8B8)){
        if(systemD3D8)nativePairRejected=true;
        Release(back);
        const bool drop=leftQueued;ResetPair();
        if(drop)++pairReadbackFailures;
        return drop;
    }
    if(pairOwner!=device||pairDesc.Width!=desc.Width||pairDesc.Height!=desc.Height||pairDesc.Format!=desc.Format){
        ResetPair();pairOwner=device;pairDesc=desc;
        if(eye==1){Release(back);++pairReadbackFailures;return true;}
        if(!CreatePairSurfaces(device,desc)){
            if(systemD3D8)nativePairRejected=true;
            Release(pairTarget);Release(pairImage);++pairReadbackFailures;
        }
    }
    if(!pairTarget||(pairTransfer!=PairTransfer::Lockable&&!pairImage)){Release(back);return false;}
    const LONG width=static_cast<LONG>(desc.Width),height=static_cast<LONG>(desc.Height);
    const RECT src{0,0,width,height};
    const POINT dst{eye*width,0};
    const auto resolved=ResolveBackbuffer(device,back,desc);
    hr=resolved?device->CopyRects(resolved,&src,1,pairTarget,&dst):D3DERR_INVALIDCALL;
    Release(back);
    if(eye==0){
        if(FAILED(hr)){
            if(systemD3D8)nativePairRejected=true;
            Release(pairTarget);Release(pairImage);pendingReadback=false;++pairReadbackFailures;return false;
        }
        leftQueued=onLeftQueued(tick);
        if(pendingReadback&&leftQueued&&!PublishPairPixels(pairImage,true)){
            pairTransfer=PairTransfer::Staged;
            ++pairReadbackFailures;
        }
        pendingReadback=false;
        return leftQueued;
    }
    leftQueued=false;
    if(SUCCEEDED(hr)){
        if(pairTransfer==PairTransfer::Lockable){
            if(!onRightQueued(desc.Width,desc.Height,false))return true;
            if(PublishPairPixels(pairTarget,false))return true;
            pairTransfer=PairTransfer::Staged;
            hr=device->CreateImageSurface(desc.Width*2,desc.Height,desc.Format,&pairImage);
        }
        if(SUCCEEDED(hr)){
            NativePerf::Measure readback(readbackTime);
            hr=GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){return device->CopyRects(pairTarget,nullptr,0,pairImage,nullptr);});
        }
        if(SUCCEEDED(hr)){
            const bool deferred=pairTransfer==PairTransfer::Deferred;
            if(!onRightQueued(desc.Width,desc.Height,deferred))return true;
            if(deferred){
                // Give the driver the desktop Present and the next left
                // view to run the transfer before asking to map its pixels.
                pendingReadback=true;
                return true;
            }
            if(PublishPairPixels(pairImage,false))return true;
        }
    }
    if(systemD3D8)nativePairRejected=true;
    ++pairReadbackFailures;
    Release(pairTarget);Release(pairImage);
    return true;
}

bool Convertible(D3DFORMAT format) {
    return format==D3DFMT_A8R8G8B8||format==D3DFMT_X8R8G8B8||
           format==D3DFMT_R5G6B5||format==D3DFMT_X1R5G5B5||format==D3DFMT_A1R5G5B5;
}

// Expand one 16-bit row into tightly packed BGRA bytes with opaque alpha.
void ExpandRow16(std::uint8_t* output,const std::uint8_t* input,std::uint32_t width,
                 unsigned bitsRed,unsigned bitsGreen,unsigned bitsBlue) {
    const unsigned shiftGreen=bitsBlue,shiftRed=bitsBlue+bitsGreen;
    const unsigned scaleRed=8-bitsRed,scaleGreen=8-bitsGreen,scaleBlue=8-bitsBlue;
    for(std::uint32_t x=0;x<width;++x){
        std::uint16_t pixel;std::memcpy(&pixel,input+x*2,2);
        const unsigned red=(pixel>>shiftRed)&((1u<<bitsRed)-1u);
        const unsigned green=(pixel>>shiftGreen)&((1u<<bitsGreen)-1u);
        const unsigned blue=pixel&((1u<<bitsBlue)-1u);
        std::uint8_t* out=output+x*4;
        out[0]=static_cast<std::uint8_t>((blue<<scaleBlue)|(blue>>(2*scaleBlue)));
        out[1]=static_cast<std::uint8_t>((green<<scaleGreen)|(green>>(2*scaleGreen)));
        out[2]=static_cast<std::uint8_t>((red<<scaleRed)|(red>>(2*scaleRed)));
        out[3]=255;
    }
}

HRESULT Capture(IDirect3DDevice8* device) {
    NativePerf::Measure captureMeasure(captureTime);
    const DWORD captureTick=GetTickCount(); // include readback in source-frame age
    IDirect3DSurface8* backbuffer=nullptr;
    HRESULT result=device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&backbuffer);
    if(FAILED(result))return result;
    D3DSURFACE_DESC description{};
    result=backbuffer->GetDesc(&description);
    if(SUCCEEDED(result)) {
        lastFormatCode=static_cast<std::uint32_t>(description.Format);
        lastMultisampleType=description.MultiSampleType;
        if(!Convertible(description.Format))result=E_NOTIMPL;
    }
    if(FAILED(result)){Release(backbuffer);return result;}
    if(directDevice!=device){directDevice=device;directRejected=false;}
    D3DLOCKED_RECT lock{};IDirect3DSurface8* lockedSurface=nullptr;
    NativePerf::Measure readbackMeasure(readbackTime);
    const int policy=directReadbackPolicy.load(std::memory_order_relaxed);
    if(!directRejected&&(policy>0||(policy<0&&systemD3D8))){
        const auto direct=GPUBufferProfile::Timed(GPUBufferProfile::PixelMap,[&](){return backbuffer->LockRect(&lock,nullptr,D3DLOCK_READONLY);});
        if(SUCCEEDED(direct)){
            if(lock.Pitch>0&&FrameCopy::ValidLayout(description.Width,description.Height,static_cast<unsigned>(lock.Pitch))){
                lockedSurface=backbuffer;++directBackbufferReadbacks;
            }else backbuffer->UnlockRect();
        }
        if(!lockedSurface){directRejected=true;++directBackbufferRejected;}
    }
    // D3D8 has no GetRenderTargetData; CopyRects into a cached system-memory
    // image surface of the identical format is the supported readback path.
    if(!lockedSurface&&(!systemSurface||systemDevice!=device||systemDesc.Width!=description.Width||
       systemDesc.Height!=description.Height||systemDesc.Format!=description.Format)) {
        Release(systemSurface);Release(systemDevice);systemDesc=D3DSURFACE_DESC{};
        result=device->CreateImageSurface(description.Width,description.Height,
                                          description.Format,&systemSurface);
        if(SUCCEEDED(result)){
            result=systemSurface->GetDesc(&systemDesc);
            if(SUCCEEDED(result)){systemDevice=device;systemDevice->AddRef();}
            else Release(systemSurface);
        }
    }
    if(!lockedSurface){
        if(SUCCEEDED(result))result=GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){
            const auto resolved=ResolveBackbuffer(device,backbuffer,description);
            return device->CopyRects(resolved?resolved:backbuffer,nullptr,0,systemSurface,nullptr);
        });
        Release(backbuffer);
        if(FAILED(result))return result;
        result=GPUBufferProfile::Timed(GPUBufferProfile::PixelMap,[&](){return systemSurface->LockRect(&lock,nullptr,D3DLOCK_READONLY);});
        if(FAILED(result))return result;
        lockedSurface=systemSurface;++systemMemoryReadbacks;
    }
    readbackMeasure.Finish();
    const std::uint32_t width=description.Width,height=description.Height;
    const auto frameId=captured.fetch_add(1)+1;
    const bool accepted=[&]() {
        NativePerf::Measure callbackMeasure(callbackTime);
        if(description.Format==D3DFMT_A8R8G8B8||description.Format==D3DFMT_X8R8G8B8)
            return callback(static_cast<const std::uint8_t*>(lock.pBits),true,width,height,
                            static_cast<std::uint32_t>(lock.Pitch),frameId,
                            captureTick,callbackUser);
        const std::size_t row=std::size_t(width)*4;
        pixels.resize(row*height);
        const bool sixBitGreen=description.Format==D3DFMT_R5G6B5;
        for(std::uint32_t y=0;y<height;++y)
            ExpandRow16(pixels.data()+y*row,
                        static_cast<const std::uint8_t*>(lock.pBits)+std::size_t(y)*lock.Pitch,
                        width,5,sixBitGreen?6:5,5);
        return callback(pixels.data(),false,width,height,static_cast<std::uint32_t>(row),
                        frameId,captureTick,callbackUser);
    }();
    if(!accepted)++callbackDrops;
    lockedSurface->UnlockRect();Release(backbuffer);
    lastWidth=width;lastHeight=height;
    return S_OK;
}
}

namespace D3D8Capture {
void SetGPUCallbacks(GPUFrameCallback frame,void (*reset)(),void (*idle)()) {
    gpuFrameCallback=frame;gpuResetCallback=reset;gpuIdleCallback=idle;
}
bool IsSystemD3D8(){return systemD3D8;}
bool NativePairReady(){
    const auto window=nativeRenderWindow.load();
    return !nativePairRejected.load()&&window&&IsWindowVisible(window)&&!IsIconic(window);
}
void UpdateNativeWindow(bool streaming){
    if(!systemD3D8)return;
    static HWND reopened=nullptr;
    static int previousState=SW_HIDE;
    static DWORD lastCheck=0;
    const auto target=nativeRenderWindow.load();
    const auto owned=[](HWND window){
        DWORD process=0;
        return window&&GetWindowThreadProcessId(window,&process)&&process==GetCurrentProcessId();
    };
    if(reopened&&(!streaming||reopened!=target||GetForegroundWindow()==reopened)){
        if(owned(reopened)&&GetForegroundWindow()!=reopened&&IsWindowVisible(reopened)&&!IsIconic(reopened))
            ShowWindowAsync(reopened,previousState);
        reopened=nullptr;
    }
    if(!streaming||!target)return;
    const DWORD now=GetTickCount();
    if(DWORD(now-lastCheck)<250)return;
    lastCheck=now;
    if(!owned(target))return;
    const bool visible=IsWindowVisible(target),minimized=IsIconic(target);
    if(visible&&!minimized)return;
    RECT dimensions{};
    if(minimized){
        WINDOWPLACEMENT placement{};
        placement.length=sizeof(placement);
        if(!GetWindowPlacement(target,&placement))return;
        dimensions=placement.rcNormalPosition;
    }else if(!GetClientRect(target,&dimensions))return;
    if(dimensions.right-dimensions.left<320||dimensions.bottom-dimensions.top<200)return;
    // Native D3D8 can exhaust the game's address space when it continuously
    // presents a hidden window. Keep its source presentable without taking
    // desktop focus. This runs on the worker, outside the device hook.
    if(ShowWindowAsync(target,minimized?SW_SHOWNOACTIVATE:SW_SHOWNA)){
        if(reopened!=target)previousState=visible?SW_SHOWMINNOACTIVE:SW_HIDE;
        reopened=target;
        ++nativeWindowRestores;
    }
}
static PresentPolicy presentPolicy=nullptr;
static void (*presentResult)(IDirect3DDevice8*,bool)=nullptr;
void SetPresentPolicy(PresentPolicy present,void (*result)(IDirect3DDevice8*,bool)){
    presentPolicy=present;presentResult=result;
}
void SetPairReadback(int (*eye)(IDirect3DDevice8*),bool (*left)(std::uint32_t),
                     bool (*right)(unsigned,unsigned,bool),PairPixels publish,PairTransfer transfer){
    pairEye=eye;onLeftQueued=left;onRightQueued=right;pairPublish=publish;requestedTransfer=transfer;
}
void SetDeviceCallbacks(void (*attach)(IDirect3DDevice8*),void (*reset)()) {deviceAttachCallback=attach;deviceResetCallback=reset;}

HRESULT STDMETHODCALLTYPE SetConstantHook(IDirect3DDevice8* device,DWORD registerIndex,
                                          const void* data,DWORD constantCount) {
    if(constantCallback&&data&&constantCount>=4&&constantCount<=kMaxShaderConstants) {
        float rows[kMaxShaderConstants*4];
        std::memcpy(rows,data,constantCount*16);
        if(constantCallback(rows,static_cast<unsigned>(constantCount),constantUser))
            return originalSetConstant(device,registerIndex,rows,constantCount);
    }
    return originalSetConstant(device,registerIndex,data,constantCount);
}

HRESULT STDMETHODCALLTYPE SetTransformHook(IDirect3DDevice8* device,D3DTRANSFORMSTATETYPE state,const D3DMATRIX* matrix) {
    // Glacier never uses D3DTS_VIEW (identity) and concatenates the camera
    // elsewhere; WORLD (256) is forwarded so the module can steer it too.
    if(transformCallback&&matrix&&(state==D3DTS_VIEW||state==D3DTS_PROJECTION||state==D3DTS_WORLD)) {
        const int kind=state==D3DTS_VIEW?0:state==D3DTS_PROJECTION?1:2;
        D3DMATRIX modified=*matrix;
        if(transformCallback(kind,reinterpret_cast<float*>(&modified),transformUser))
            return originalSetTransform(device,state,&modified);
    }
    return originalSetTransform(device,state,matrix);
}

HRESULT STDMETHODCALLTYPE PresentHook(IDirect3DDevice8* device,const RECT* source,const RECT* dest,
                                      HWND window,const RGNDATA* dirty) {
    if(insidePresent)return GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalPresent(device,source,dest,window,dirty);});
    insidePresent=true;
    GPUBufferProfile::DeviceFrame<8,IDirect3DDevice8,IDirect3DVertexBuffer8,IDirect3DIndexBuffer8>(device,D3DPOOL_DEFAULT,D3DFMT_INDEX16);
    const auto epoch=resetEpoch.load(std::memory_order_relaxed);
    if(timingDevice!=device||timingResetEpoch!=epoch){
        timingDevice=device;timingResetEpoch=epoch;
        previousPresent=previousFrameEnd=0;previousFrameCpu={};
        if(systemD3D8){
            nativePairRejected=false;
            D3DDEVICE_CREATION_PARAMETERS parameters{};
            const HWND focus=SUCCEEDED(device->GetCreationParameters(&parameters))?parameters.hFocusWindow:nullptr;
            nativeRenderWindow=focus?GetAncestor(focus,GA_ROOT):nullptr;
        }
    }
    const auto now=NativePerf::Now();
    FrameTrace::Frame trace{};
    const bool tracing=FrameTrace::enabled.load(std::memory_order_relaxed);
    const auto captureBefore=tracing?captureTime.Snapshot().totalUs:0,readbackBefore=tracing?readbackTime.Snapshot().totalUs:0,
        callbackBefore=tracing?callbackTime.Snapshot().totalUs:0,beforeBefore=tracing?beforeCaptureTime.Snapshot().totalUs:0;
    if(tracing){trace.tick=GetTickCount();trace.intervalUs=previousPresent?NativePerf::Microseconds(now-previousPresent):0;
        trace.gameUs=previousFrameEnd?NativePerf::Microseconds(now-previousFrameEnd):0;}
    const auto cpu=ThreadCpu();
    if(previousPresent&&now>=previousPresent)frameInterval.Add(NativePerf::Microseconds(now-previousPresent));
    if(previousFrameEnd&&now>=previousFrameEnd){
        gameTime.Add(NativePerf::Microseconds(now-previousFrameEnd));
        std::uint64_t us=0;
        if(NativeThreadCPU::Delta(previousFrameCpu,cpu,us)){gameCpuTime.Add(us);trace.gameCpuUs=us;}
        else ++gameCpuInvalidIntervals;
    }
    previousPresent=now;
    // Read before Present: discard swap effects may leave the backbuffer
    // undefined after the blit.
    HRESULT captureResult;
    std::uint64_t gpuFallbackUs=0;
    if(enabled.load()&&callback) {
        GPUBufferProfile::Scope bufferCapture(GPUBufferProfile::Capture);
        AcquireSRWLockExclusive(&resourceLock);
        if(beforeCaptureCallback){NativePerf::Measure measure(beforeCaptureTime);beforeCaptureCallback(device,callbackUser);}
        bool gpuHandled=false;
        if(gpuFrameCallback){const auto begin=NativePerf::Now();gpuHandled=gpuFrameCallback(device,callbackUser);
            if(gpuHandled)captureTime.Add(NativePerf::Microseconds(NativePerf::Now()-begin));
            else if(tracing)gpuFallbackUs=NativePerf::Microseconds(NativePerf::Now()-begin);}
        const bool pairHandled=!gpuHandled&&pairEye&&CapturePair(device,pairEye(device));
        captureResult=(gpuHandled||pairHandled)?S_OK:Capture(device);
        lastCaptureResult=captureResult;
        if(FAILED(captureResult))++failures;
        ReleaseSRWLockExclusive(&resourceLock);
    }else{
        leftQueued=pendingReadback=false;
        if(gpuIdleCallback){
            AcquireSRWLockExclusive(&resourceLock);
            gpuIdleCallback();
            ReleaseSRWLockExclusive(&resourceLock);
        }
    }
    HRESULT result=S_OK;
    std::uint64_t nativePresentUs=0;
    bool hiddenSystemWindow=false;
    if(presentPolicy&&systemD3D8){
        D3DDEVICE_CREATION_PARAMETERS params{};
        HWND desktop=window;
        if(!desktop&&SUCCEEDED(device->GetCreationParameters(&params)))desktop=params.hFocusWindow;
        hiddenSystemWindow=desktop&&(!IsWindowVisible(desktop)||IsIconic(desktop));
    }
    const auto disposition=presentPolicy?presentPolicy(device,hiddenSystemWindow):DesktopPresent::Native;
    if(disposition!=DesktopPresent::Suppress)++presents;
    if(disposition==DesktopPresent::CheckDevice&&SUCCEEDED(device->TestCooperativeLevel())){
        // A hidden system D3D8 window can block the render thread in Present
        // even after both eyes have reached VR IPC. Once visible, or if the
        // device is lost, the game takes its original presentation path.
        ++hiddenPresentsSkipped;
        if(presentResult)presentResult(device,true);
    } else if(disposition!=DesktopPresent::Suppress){
        UpdateSwapControl(device);
        const auto start=NativePerf::Now();
        result=GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalPresent(device,source,dest,window,dirty);});
        nativePresentUs=NativePerf::Microseconds(NativePerf::Now()-start);
        presentTime.Add(nativePresentUs);
        if(presentResult)presentResult(device,SUCCEEDED(result));
    }
    if(boundaryCallback){NativePerf::Measure measure(boundaryTime);boundaryCallback(callbackUser);}
    if(tracing){trace.intervalUs=previousFrameEnd?NativePerf::Microseconds(NativePerf::Now()-previousFrameEnd):0;
        trace.captureUs=captureTime.Snapshot().totalUs-captureBefore+gpuFallbackUs;trace.readbackUs=readbackTime.Snapshot().totalUs-readbackBefore;
        trace.callbackUs=callbackTime.Snapshot().totalUs-callbackBefore;trace.beforeCaptureUs=beforeCaptureTime.Snapshot().totalUs-beforeBefore;
        trace.presentUs=nativePresentUs;trace.boundaryUs=boundaryCallback?boundaryTime.Snapshot().lastUs:0;FrameTrace::Publish(trace);}
    lastPresentResult=result;
    insidePresent=false;
    previousFrameCpu=ThreadCpu();
    previousFrameEnd=NativePerf::Now();
    return result; // a failed readback never breaks the game
}

HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice8* device,D3DPRESENT_PARAMETERS* parameters) {
    GPUBufferProfile::ResetDevices();
    resetEpoch.fetch_add(1,std::memory_order_relaxed);
    deviceParametersKnown=false;
    UpdateSwapControl(device,true);
    swapDevice=nullptr;swapContext=nullptr;getSwapInterval=nullptr;setSwapInterval=nullptr;
    // Drop the cached image surface with the device's swapchain state so a
    // resolution change recreates it at the new format.
    AcquireSRWLockExclusive(&resourceLock);
    if(gpuResetCallback)gpuResetCallback();
    if(deviceResetCallback)deviceResetCallback();
    directDevice=nullptr;directRejected=false;
    Release(systemSurface);Release(systemDevice);systemDesc=D3DSURFACE_DESC{};
    ResetPair();
    ResetResolve();
    ReleaseSRWLockExclusive(&resourceLock);
    return originalReset(device,parameters);
}

bool Install(FrameCallback onFrame,void* user,FrameBoundaryCallback onBoundary,
             TransformCallback onTransform,void* onTransformUser,
             ConstantCallback onConstants,void* onConstantUser,const wchar_t* d3d8Path,BeforeCaptureCallback beforeCapture,
             IDirect3DDevice8* existingDevice) {
    if(installed.load())return true;
    if(!onFrame){installResult=E_INVALIDARG;return false;}
    beforeCaptureCallback=beforeCapture;
    installResult=S_OK;
    ContractsStartupDiagnostics::Stage("capture.load");
    HMODULE module=d3d8Path?nullptr:GetModuleHandleW(L"d3d8.dll");
    if(!module) {
        module=LoadLibraryExW(d3d8Path?d3d8Path:L"d3d8.dll",nullptr,
                              d3d8Path?LOAD_WITH_ALTERED_SEARCH_PATH:0);
        if(!module){installResult=HRESULT_FROM_WIN32(GetLastError());return false;}
    }
    const auto create8=reinterpret_cast<IDirect3D8*(WINAPI*)(UINT)>(
        GetProcAddress(module,"Direct3DCreate8"));
    if(!create8){installResult=E_FAIL;return false;}
    wchar_t modulePath[MAX_PATH]{},windowsPath[MAX_PATH]{};
    if(GetModuleFileNameW(module,modulePath,MAX_PATH)&&GetSystemWindowsDirectoryW(windowsPath,MAX_PATH)){
        const auto base=std::wstring(windowsPath);
        systemD3D8=_wcsicmp(modulePath,(base+L"\\System32\\d3d8.dll").c_str())==0||
                   _wcsicmp(modulePath,(base+L"\\SysWOW64\\d3d8.dll").c_str())==0;
    }
    const wchar_t* className=L"ContractsVRD3D8Probe";
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=instance;wc.lpszClassName=className;
    bool registered=false;
    HWND window=nullptr;
    if(!existingDevice){
        registered=RegisterClassW(&wc)!=0;
        if(!registered&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){installResult=HRESULT_FROM_WIN32(GetLastError());return false;}
        window=CreateWindowExW(0,className,L"",WS_OVERLAPPED,0,0,16,16,nullptr,nullptr,instance,nullptr);
    }
    IDirect3D8* d3d=nullptr;
    IDirect3DDevice8* device=existingDevice;
    if(device)device->AddRef();
    HRESULT result=(window||device)?S_OK:HRESULT_FROM_WIN32(GetLastError());
    ContractsStartupDiagnostics::Stage("capture.create-api");
    if(!device&&SUCCEEDED(result))d3d=create8(D3D_SDK_VERSION);
    if(d3d) {
        D3DDISPLAYMODE mode{};
        ContractsStartupDiagnostics::Stage("capture.display-mode");
        result=d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT,&mode);
        if(SUCCEEDED(result)) {
            D3DPRESENT_PARAMETERS pp{};
            pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
            pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=16;
            pp.BackBufferFormat=mode.Format;
            ContractsStartupDiagnostics::Stage("capture.create-hal");
            result=d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,
                                     D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,
                                     &pp,&device);
            if(FAILED(result)){
                ContractsStartupDiagnostics::Result(static_cast<DWORD>(result));
                ContractsStartupDiagnostics::Stage("capture.create-ref");
                result=d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_REF,window,
                                         D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,
                                         &pp,&device);
            }
        }
    } else if(!device&&SUCCEEDED(result))result=E_FAIL;
    const auto wine=GetModuleHandleW(L"wined3d.dll"),gl=GetModuleHandleW(L"opengl32.dll");
    wineBackend=ImportsWine(module)&&wine&&GetProcAddress(wine,"wined3d_device_present")&&GetProcAddress(wine,"wined3d_swapchain_present");
    if(wineBackend&&gl){
        getGLContext=reinterpret_cast<GetContext>(GetProcAddress(gl,"wglGetCurrentContext"));
        getGLDC=reinterpret_cast<GetGLDC>(GetProcAddress(gl,"wglGetCurrentDC"));
        getGLProc=reinterpret_cast<GetProc>(GetProcAddress(gl,"wglGetProcAddress"));
    }
    void* targets[4]{};
    bool created[4]{},queued[4]{};
    const bool wanted[]={true,true,onTransform!=nullptr,onConstants!=nullptr};
    if(SUCCEEDED(result)&&device) {
        ContractsStartupDiagnostics::Stage("capture.hooks");
        auto** deviceTable=*reinterpret_cast<void***>(device);
        if(deviceAttachCallback)deviceAttachCallback(device);
        targets[0]=deviceTable[kPresentSlot];targets[1]=deviceTable[kResetSlot];
        targets[2]=deviceTable[kSetTransformSlot];targets[3]=deviceTable[kSetConstantSlot];
        void* detours[4]={reinterpret_cast<void*>(&PresentHook),reinterpret_cast<void*>(&ResetHook),
            reinterpret_cast<void*>(&SetTransformHook),reinterpret_cast<void*>(&SetConstantHook)};
        void** originals[4]={reinterpret_cast<void**>(&originalPresent),reinterpret_cast<void**>(&originalReset),
            reinterpret_cast<void**>(&originalSetTransform),reinterpret_cast<void**>(&originalSetConstant)};
        for(int i=0;i<4;++i) {
            if(!wanted[i])continue;
            MH_STATUS status=MH_CreateHook(targets[i],detours[i],originals[i]);
            if(status!=MH_OK){result=E_FAIL;installResult=static_cast<std::int32_t>(status);break;}
            created[i]=true;
        }
        if(SUCCEEDED(result)) {
            callback=onFrame;callbackUser=user;boundaryCallback=onBoundary;
            transformCallback=onTransform;transformUser=onTransformUser;
            constantCallback=onConstants;constantUser=onConstantUser;
            for(int i=0;i<4;++i) {
                if(!wanted[i])continue;
                MH_STATUS status=MH_QueueEnableHook(targets[i]);
                if(status!=MH_OK){result=E_FAIL;installResult=static_cast<std::int32_t>(status);break;}
                queued[i]=true;
            }
            if(SUCCEEDED(result)) {
                MH_STATUS status=MH_ApplyQueued();
                if(status!=MH_OK){result=E_FAIL;installResult=static_cast<std::int32_t>(status);}
            }
        }
        if(FAILED(result)) {
            for(int i=0;i<4;++i) {
                if(created[i]){if(queued[i])MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
            }
            callback=nullptr;callbackUser=nullptr;boundaryCallback=nullptr;
            transformCallback=nullptr;transformUser=nullptr;
            constantCallback=nullptr;constantUser=nullptr;
        }
    }
    ContractsStartupDiagnostics::Stage("capture.release");
    Release(device);Release(d3d);
    if(window)DestroyWindow(window);
    if(registered)UnregisterClassW(className,instance);
    if(FAILED(result)){if(installResult.load()==S_OK)installResult=result;return false;}
    installResult=S_OK;installed=true;
    ContractsStartupDiagnostics::Stage("capture.ready");
    return true;
}

void SetEnabled(bool value) {enabled=value&&installed.load();}
void SetDisableVSync(bool value){disableVSync=value;}
void SetDirectReadbackPolicy(int value){directReadbackPolicy=value>0?1:value<0?-1:0;}

Stats Snapshot() {
    Stats stats{};
    stats.installed=installed.load();
    stats.enabled=enabled.load();
    stats.presentHook=originalPresent!=nullptr;
    stats.resetHook=originalReset!=nullptr;
    stats.transformHook=originalSetTransform!=nullptr;
    stats.constantHook=originalSetConstant!=nullptr;
    stats.presents=presents.load();
    stats.captured=captured.load();
    stats.callbackDrops=callbackDrops.load();
    stats.failures=failures.load();
    stats.width=lastWidth.load();
    stats.height=lastHeight.load();
    stats.multisampleType=lastMultisampleType.load();
    stats.lastCaptureResult=lastCaptureResult.load();
    stats.lastPresentResult=lastPresentResult.load();
    stats.installResult=installResult.load();
    stats.formatCode=lastFormatCode.load();
    stats.captureTime=captureTime.Snapshot();stats.readbackTime=readbackTime.Snapshot();
    stats.pairReadbacks=pairReadbacks.load();stats.pairReadbackFailures=pairReadbackFailures.load();
    stats.deferredPairReadbacks=deferredPairReadbacks.load();stats.lockablePairReadbacks=lockablePairReadbacks.load();
    stats.hiddenPresentsSkipped=hiddenPresentsSkipped.load();
    stats.nativeWindowRestores=nativeWindowRestores.load();
    stats.callbackTime=callbackTime.Snapshot();stats.presentTime=presentTime.Snapshot();stats.frameInterval=frameInterval.Snapshot();
    stats.beforeCaptureTime=beforeCaptureTime.Snapshot();stats.boundaryTime=boundaryTime.Snapshot();stats.gameTime=gameTime.Snapshot();
    stats.gameCpuTime=gameCpuTime.Snapshot();stats.gameCpuReadFailures=gameCpuReadFailures;stats.gameCpuInvalidIntervals=gameCpuInvalidIntervals;
    stats.deviceBehaviorFlags=deviceBehaviorFlags;stats.deviceAdapterOrdinal=deviceAdapterOrdinal;stats.deviceType=deviceType;
    stats.deviceParametersKnown=deviceParametersKnown;
    stats.directBackbufferReadbacks=directBackbufferReadbacks;stats.systemMemoryReadbacks=systemMemoryReadbacks;
    stats.directBackbufferRejected=directBackbufferRejected;stats.systemD3D8=systemD3D8;
    stats.wineBackend=wineBackend;stats.swapControlAvailable=swapControlAvailable;
    stats.swapIntervalBefore=swapIntervalBefore;stats.swapIntervalAfter=swapIntervalAfter;
    stats.swapIntervalChanges=swapIntervalChanges;stats.swapIntervalRestores=swapIntervalRestores;stats.swapIntervalFailures=swapIntervalFailures;
    return stats;
}
}

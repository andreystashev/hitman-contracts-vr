#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d8.h>
#include <atomic>
#include "contracts_wgc_capture.hpp"

namespace ContractsWgc {
namespace {
using ContractsOn12::Object;

struct PhysicalCoordinates {
    using SetDpi=HANDLE(WINAPI*)(HANDLE);
    static inline const auto set=reinterpret_cast<SetDpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetThreadDpiAwarenessContext"));
    HANDLE previous=set?set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2):nullptr;
    ~PhysicalCoordinates(){if(previous)set(previous);}
};
struct EyeWindow {
    HWND window=nullptr;
    Object<IDirect3DSwapChain8> chain;
    Object<IDirect3DSurface8> buffer;
    void Close(){
        buffer.Reset();
        chain.Reset();
        if(window){
            if(GetWindowThreadProcessId(window,nullptr)==GetCurrentThreadId())DestroyWindow(window);
            else PostMessageW(window,WM_CLOSE,0,0);
        }
        window=nullptr;
    }
};

LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCHITTEST)return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(message==WM_NCDESTROY)RemovePropW(window,WindowGeneration);
    return DefWindowProcW(window,message,w,l);
}

Mapping mapping;
EyeWindow eyes[2];
Object<IDirect3DSurface8> stamp;
IDirect3DDevice8* owner=nullptr;
HWND focus=nullptr;
RECT screen{};
WindowOffer offer{};
Frame frame{};
D3DFORMAT format=D3DFMT_UNKNOWN;
unsigned generation=0,serial=0;
DWORD offeredAt=0,lastScene=0,displayCheck=0,retryAt=0;
constexpr DWORD InitialRetryMs=2000, SceneResumeMs=8000;
constexpr unsigned MaximumFailedAttempts=3;
unsigned failedAttempts=0;
bool preferPacked=true,packedWindow=false;
std::atomic<bool> active{false};
std::atomic<Fault> lastFault{Fault::Inactive};
std::atomic<HRESULT> lastResult{S_OK};
std::atomic<std::uint64_t> submitted{0},failed{0},fallbacks{0};

void Stop(){
    if(active.exchange(false))++fallbacks;
    if(offer.generation&&mapping.view)Write(mapping.view->windows,WindowOffer{});
    frame={};
    offer={};
    for(auto& eye:eyes)eye.Close();
    stamp.Reset();
    owner=nullptr;
    focus=nullptr;
    packedWindow=false;
}
bool Fail(Fault fault,HRESULT result){
    lastFault=fault;
    lastResult=result;
    ++failed;
    const bool trySeparate=packedWindow;
    Stop();
    if(trySeparate){
        // A driver or compositor can reject a wide swap chain even when its
        // dimensions fit the monitor. Retry with two ordinary eye windows.
        preferPacked=false;
        retryAt=0;
        return false;
    }
    // Compositor timeouts and unavailable swap chains both fall back
    // after a bounded number of consecutive attempts.
    if(failedAttempts<MaximumFailedAttempts){
        retryAt=GetTickCount()+(InitialRetryMs<<failedAttempts);
        ++failedAttempts;
    }
    return false;
}
bool Check(HRESULT hr,Fault fault){return SUCCEEDED(hr)||Fail(fault,hr);}

bool MonitorRect(RECT& rect){
    MONITORINFO monitor{};
    monitor.cbSize=sizeof(monitor);
    if(!GetMonitorInfoW(MonitorFromWindow(focus,MONITOR_DEFAULTTOPRIMARY),&monitor))return false;
    rect=monitor.rcMonitor;
    return true;
}
bool Fits(const RECT& rect,unsigned width,unsigned height){
    return rect.right>rect.left&&rect.bottom>rect.top&&width<=unsigned(rect.right-rect.left)&&
        height<=unsigned(rect.bottom-rect.top);
}

bool Open(IDirect3DDevice8* device,const D3DSURFACE_DESC& desc,DWORD now){
    Stop();
    if(!ValidSize(desc.Width,desc.Height)||(desc.Format!=D3DFMT_A8R8G8B8&&desc.Format!=D3DFMT_X8R8G8B8))
        return Fail(Fault::Backbuffer,E_INVALIDARG);
    D3DDEVICE_CREATION_PARAMETERS params{};
    if(SUCCEEDED(device->GetCreationParameters(&params)))focus=params.hFocusWindow;
    if(!MonitorRect(screen)||!Fits(screen,desc.Width,desc.Height))return Fail(Fault::Display,E_INVALIDARG);
    const auto pid=GetCurrentProcessId();
    const auto birth=ProcessCreation(GetCurrentProcess());
    if(!mapping.Open(pid,birth,true))return Fail(Fault::Window,E_FAIL);
    if(!++generation)++generation;
    const auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc=WindowProc;
    wc.hInstance=instance;
    wc.lpszClassName=WindowClass;
    if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)
        return Fail(Fault::Window,HRESULT_FROM_WIN32(GetLastError()));

    WindowOffer next{generation,desc.Width,desc.Height,{}};
    const bool packed=preferPacked&&Fits(screen,desc.Width*2,desc.Height);
    packedWindow=packed;
    const unsigned width=packed?desc.Width*2:desc.Width;
    for(unsigned side=0;side<(packed?1u:2u);++side){
        auto& eye=eyes[side];
        eye.window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,WindowClass,
            packed?L"Contracts VR - stereo capture":side?L"Contracts VR - right eye":L"Contracts VR - left eye",
            WS_POPUP|WS_VISIBLE,screen.left,screen.top,width,desc.Height,nullptr,nullptr,instance,nullptr);
        if(!eye.window||!SetPropW(eye.window,WindowGeneration,reinterpret_cast<HANDLE>(std::uintptr_t(generation)))||
           !SetWindowPos(eye.window,HWND_BOTTOM,screen.left,screen.top,width,desc.Height,SWP_NOACTIVATE)||
           !IsWindowVisible(eye.window))return Fail(Fault::Window,E_FAIL);
        next.handles[side]=reinterpret_cast<std::uintptr_t>(eye.window);

        D3DPRESENT_PARAMETERS swap{};
        swap.Windowed=TRUE;
        swap.hDeviceWindow=eye.window;
        swap.SwapEffect=D3DSWAPEFFECT_DISCARD;
        swap.BackBufferWidth=width;
        swap.BackBufferHeight=desc.Height;
        swap.BackBufferFormat=desc.Format;
        if(!Check(device->CreateAdditionalSwapChain(&swap,eye.chain.Put()),Fault::Swapchain)||
           !Check(eye.chain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,eye.buffer.Put()),Fault::Swapchain))
            return false;
    }
    if(packed)next.handles[1]=next.handles[0];
    if(!Check(device->CreateImageSurface(MarkerWidth,1,desc.Format,stamp.Put()),Fault::Swapchain))return false;
    owner=device;
    format=desc.Format;
    offeredAt=displayCheck=now;
    offer=next;
    lastFault=Fault::None;
    lastResult=S_OK;
    Write(mapping.view->windows,offer);
    return true;
}

bool ReceiverAlive(DWORD now){
    Receiver reply{};
    const bool replied=Read(mapping.view->receiver,reply)&&reply.generation==offer.generation;
    if(replied&&reply.fault!=Fault::None)return Fail(reply.fault,reply.result);
    const bool receiving=replied&&reply.tick&&DWORD(now-reply.tick)<=MaxAgeMs;
    if(receiving)failedAttempts=0;
    if(active.exchange(receiving)&&!receiving)++fallbacks;
    const auto since=replied&&reply.tick?reply.tick:offeredAt;
    return DWORD(now-since)<=StartupMs||Fail(Fault::ConsumerTimeout,HRESULT_FROM_WIN32(WAIT_TIMEOUT));
}

bool TagEye(unsigned side){
    D3DLOCKED_RECT locked{};
    if(!Check(stamp->LockRect(&locked,nullptr,0),Fault::Marker))return false;
    if(!locked.pBits||locked.Pitch<LONG(MarkerWidth*4)){
        stamp->UnlockRect();
        return Fail(Fault::Marker,E_FAIL);
    }
    auto* bits=static_cast<std::uint32_t*>(locked.pBits);
    for(unsigned x=0;x<MarkerWidth;++x)bits[x]=MarkerPixel(frame.serial,offer.generation,side,x);
    const HRESULT unlock=stamp->UnlockRect();
    if(!Check(unlock,Fault::Marker))return false;
    const RECT one{0,0,MarkerWidth,1};
    const RECT sources[MarkerCount]{one,one};
    const POINT offsets[MarkerCount]{
        {LONG(MarkerX(offer.width,0)),LONG(MarkerY(offer.height,0))},
        {LONG(MarkerX(offer.width,1)),LONG(MarkerY(offer.height,1))}
    };
    return Check(owner->CopyRects(stamp.p,sources,MarkerCount,eyes[side].buffer.p,offsets),Fault::Marker);
}
}

bool Capture(IDirect3DDevice8* device,unsigned eye,const VRIPC::EyeMetadata& metadata){
    const DWORD now=GetTickCount();
    if(eye==0){
        frame={};
        if(failedAttempts>=MaximumFailedAttempts)return false;
        if(retryAt&&static_cast<LONG>(now-retryAt)<0)return false;
    }else if(!owner||!frame.eyes[0].frameId||metadata.frameId!=frame.eyes[0].frameId+1)return false;
    PhysicalCoordinates coordinates;
    Object<IDirect3DSurface8> back;
    D3DSURFACE_DESC desc{};
    if(!Check(device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.Put()),Fault::Backbuffer)||
       !Check(back->GetDesc(&desc),Fault::Backbuffer))return false;
    const bool changed=device!=owner||desc.Width!=offer.width||desc.Height!=offer.height||desc.Format!=format;
    if(changed&&(eye!=0||!Open(device,desc,now)))return false;
    if(eye==0&&DWORD(now-displayCheck)>=500){
        RECT current{};
        displayCheck=now;
        if(!MonitorRect(current)||!EqualRect(&current,&screen))return Fail(Fault::Display,E_INVALIDARG);
    }
    if(eye==0&&!ReceiverAlive(now))return false;
    lastScene=now;

    if(Packed(offer)){
        const RECT source{0,0,LONG(desc.Width),LONG(desc.Height)};
        const POINT target{LONG(EyeX(offer,eye)),0};
        if(!Check(device->CopyRects(back.p,&source,1,eyes[0].buffer.p,&target),Fault::Copy))return false;
    }else if(!Check(device->CopyRects(back.p,nullptr,0,eyes[eye].buffer.p,nullptr),Fault::Copy))return false;
    auto& view=frame.eyes[eye];
    view=metadata;
    if(eye!=0)view.tick=frame.eyes[0].tick;
    view.width=desc.Width;
    view.height=desc.Height;
    view.stride=desc.Width*4;
    if(eye==0)return true;

    if(!++serial)++serial;
    frame.serial=serial;
    frame.generation=offer.generation;
    if(!PairMetadata(frame,offer))return Fail(Fault::Marker,E_INVALIDARG);
    if(!TagEye(0)||(!Packed(offer)&&!TagEye(1)))return false;
    Write(mapping.view->frames[frame.serial%SlotCount],frame);
    for(unsigned side=0;side<WindowCount(offer);++side)
        if(!Check(eyes[side].chain->Present(nullptr,nullptr,nullptr,nullptr),Fault::Present))return false;
    ++submitted;
    frame={};
    return true;
}
bool Streaming(){return active.load();}
void MarkGameplay(){lastScene=GetTickCount();}
void Idle(){
    const auto idleFor=DWORD(GetTickCount()-lastScene);
    if(idleFor<=900)return;
    if(owner)Stop();
    if(idleFor>=SceneResumeMs){
        retryAt=0;
        failedAttempts=0;
        preferPacked=true;
    }
}
void Reset(){
    Stop();
    retryAt=0;
    failedAttempts=0;
    preferPacked=true;
}
ProducerStats ProducerSnapshot(){
    return {submitted.load(),failed.load(),fallbacks.load(),active.load(),lastFault.load(),lastResult.load()};
}
}

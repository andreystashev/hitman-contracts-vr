// Process-only DirectSound routing. Installed as dsound.dll beside the game;
// without the launcher's child environment this is a stock system forwarder.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTSOUND_VERSION 0x0800
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include <objbase.h>
#include <cwchar>
#include <cstring>
#include <iterator>

static_assert(sizeof(void*)==4,"Contracts audio proxy is an x86 game component");
namespace {
struct Api {
    decltype(&DirectSoundCreate) create=nullptr;
    decltype(&DirectSoundEnumerateA) enumerateA=nullptr;
    decltype(&DirectSoundEnumerateW) enumerateW=nullptr;
    HRESULT(WINAPI* canUnload)()=nullptr;
    HRESULT(WINAPI* getClass)(REFCLSID,REFIID,LPVOID*)=nullptr;
    decltype(&DirectSoundCaptureCreate) captureCreate=nullptr;
    decltype(&DirectSoundCaptureEnumerateA) captureEnumerateA=nullptr;
    decltype(&DirectSoundCaptureEnumerateW) captureEnumerateW=nullptr;
    decltype(&GetDeviceID) deviceId=nullptr;
    decltype(&DirectSoundFullDuplexCreate) fullDuplex=nullptr;
    decltype(&DirectSoundCreate8) create8=nullptr;
    decltype(&DirectSoundCaptureCreate8) captureCreate8=nullptr;
};
Api api;
INIT_ONCE once=INIT_ONCE_STATIC_INIT;
HMODULE self=nullptr,systemModule=nullptr;
GUID selected{};
bool overrideOutput=false,invalidOutput=false,available=false;
decltype(&DirectSoundCreate) originalEaxCreate=nullptr;
decltype(&DirectSoundCreate8) originalEaxCreate8=nullptr;
HRESULT WINAPI EaxCreate(LPCGUID,LPDIRECTSOUND*,LPUNKNOWN);
HRESULT WINAPI EaxCreate8(LPCGUID,LPDIRECTSOUND8*,LPUNKNOWN);
bool Range(DWORD at,SIZE_T bytes,DWORD size){return at<size&&bytes<=size-at;}
void RouteEaxImports(HMODULE image){
    // The supported EXE imports EAX.dll ordinal6. EAX creates DirectSound via
    // COM then calls Initialize, bypassing the ordinary dsound Create exports.
    // Substitute only that importing EXE's EAX5/6 function pointers, so the
    // original EAX code receives the chosen GUID before its first Initialize.
    // This runs in process attach: no DLL loads, COM calls, threads or waits.
    const auto* base=reinterpret_cast<const BYTE*>(image);if(!base)return;
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<static_cast<LONG>(sizeof(*dos))||dos->e_lfanew>1024*1024)return;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    if(nt->Signature!=IMAGE_NT_SIGNATURE||nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC)return;
    const DWORD size=nt->OptionalHeader.SizeOfImage;const auto& directory=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!Range(directory.VirtualAddress,sizeof(IMAGE_IMPORT_DESCRIPTOR),size))return;
    for(DWORD at=directory.VirtualAddress;Range(at,sizeof(IMAGE_IMPORT_DESCRIPTOR),size);at+=sizeof(IMAGE_IMPORT_DESCRIPTOR)){
        const auto* import=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base+at);if(!import->Name)break;
        if(!Range(import->Name,8,size)||_strnicmp(reinterpret_cast<const char*>(base+import->Name),"eax.dll",8))continue;
        if(!import->OriginalFirstThunk||!import->FirstThunk)continue;
        for(unsigned n=0;;++n){
            const auto lookup=import->OriginalFirstThunk+n*sizeof(IMAGE_THUNK_DATA32),slot=import->FirstThunk+n*sizeof(IMAGE_THUNK_DATA32);
            if(!Range(lookup,sizeof(IMAGE_THUNK_DATA32),size)||!Range(slot,sizeof(IMAGE_THUNK_DATA32),size))break;
            const auto value=reinterpret_cast<const IMAGE_THUNK_DATA32*>(base+lookup)->u1.Ordinal;if(!value)break;
            unsigned ordinal=0;
            if(IMAGE_SNAP_BY_ORDINAL32(value))ordinal=IMAGE_ORDINAL32(value);
            else if(Range(value,28,size)){
                const auto* name=reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base+value)->Name;
                if(!std::strcmp(name,"EAXDirectSoundCreate"))ordinal=5;
                else if(!std::strcmp(name,"EAXDirectSoundCreate8"))ordinal=6;
            }
            if(ordinal!=5&&ordinal!=6)continue;
            auto** pointer=reinterpret_cast<void**>(const_cast<BYTE*>(base)+slot);
            void* replacement=ordinal==5?reinterpret_cast<void*>(&EaxCreate):reinterpret_cast<void*>(&EaxCreate8);
            if(!*pointer||*pointer==replacement)continue;
            DWORD old=0;if(!VirtualProtect(pointer,sizeof(*pointer),PAGE_READWRITE,&old))continue;
            if(ordinal==5)originalEaxCreate=reinterpret_cast<decltype(originalEaxCreate)>(*pointer);
            else originalEaxCreate8=reinterpret_cast<decltype(originalEaxCreate8)>(*pointer);
            InterlockedExchangePointer(pointer,replacement);DWORD ignored=0;VirtualProtect(pointer,sizeof(*pointer),old,&ignored);
        }
    }
}
template<class T>bool Resolve(const char* name,T& out){out=reinterpret_cast<T>(GetProcAddress(systemModule,name));return out!=nullptr;}
BOOL CALLBACK Load(PINIT_ONCE,PVOID,PVOID*){
    // A bare LoadLibrary("dsound.dll") would return this proxy again. Use an
    // absolute SystemDirectory path, with native WOW64 redirection for x86.
    wchar_t path[32768]{};const UINT count=GetSystemDirectoryW(path,static_cast<UINT>(std::size(path)));
    if(!count||count>=std::size(path)-12)return TRUE;
    if(path[count-1]!=L'\\')std::wcscat(path,L"\\");std::wcscat(path,L"dsound.dll");
    systemModule=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!systemModule||systemModule==self)return TRUE;
    available=Resolve("DirectSoundCreate",api.create)&&Resolve("DirectSoundEnumerateA",api.enumerateA)&&
        Resolve("DirectSoundEnumerateW",api.enumerateW)&&Resolve("DllCanUnloadNow",api.canUnload)&&
        Resolve("DllGetClassObject",api.getClass)&&Resolve("DirectSoundCaptureCreate",api.captureCreate)&&
        Resolve("DirectSoundCaptureEnumerateA",api.captureEnumerateA)&&Resolve("DirectSoundCaptureEnumerateW",api.captureEnumerateW)&&
        Resolve("GetDeviceID",api.deviceId)&&Resolve("DirectSoundFullDuplexCreate",api.fullDuplex)&&
        Resolve("DirectSoundCreate8",api.create8)&&Resolve("DirectSoundCaptureCreate8",api.captureCreate8);
    wchar_t value[128]{};const DWORD length=GetEnvironmentVariableW(L"CONTRACTS_VR_AUDIO_GUID",value,static_cast<DWORD>(std::size(value)));
    if(length){
        invalidOutput=length>=std::size(value)||FAILED(CLSIDFromString(value,&selected));
        overrideOutput=!invalidOutput;
    }
    return TRUE;
}
bool Ready(){InitOnceExecuteOnce(&once,Load,nullptr,nullptr);return available;}
LPCGUID Playback(LPCGUID original){return overrideOutput?&selected:original;}
HRESULT WINAPI EaxCreate(LPCGUID device,LPDIRECTSOUND* output,LPUNKNOWN outer){
    if(!Ready()||!originalEaxCreate)return DSERR_NODRIVER;if(invalidOutput)return DSERR_INVALIDPARAM;
    return originalEaxCreate(Playback(device),output,outer);
}
HRESULT WINAPI EaxCreate8(LPCGUID device,LPDIRECTSOUND8* output,LPUNKNOWN outer){
    if(!Ready()||!originalEaxCreate8)return DSERR_NODRIVER;if(invalidOutput)return DSERR_INVALIDPARAM;
    return originalEaxCreate8(Playback(device),output,outer);
}
}
extern "C" HRESULT WINAPI Proxy_DirectSoundCreate(LPCGUID device,LPDIRECTSOUND* output,LPUNKNOWN outer){
    if(!Ready())return DSERR_NODRIVER;if(invalidOutput)return DSERR_INVALIDPARAM;
    return api.create(Playback(device),output,outer);
}
extern "C" HRESULT WINAPI Proxy_DirectSoundEnumerateA(LPDSENUMCALLBACKA callback,LPVOID context){return Ready()?api.enumerateA(callback,context):DSERR_NODRIVER;}
extern "C" HRESULT WINAPI Proxy_DirectSoundEnumerateW(LPDSENUMCALLBACKW callback,LPVOID context){return Ready()?api.enumerateW(callback,context):DSERR_NODRIVER;}
extern "C" HRESULT WINAPI Proxy_DllCanUnloadNow(){return Ready()?api.canUnload():S_FALSE;}
extern "C" HRESULT WINAPI Proxy_DllGetClassObject(REFCLSID cls,REFIID iid,LPVOID* output){return Ready()?api.getClass(cls,iid,output):CLASS_E_CLASSNOTAVAILABLE;}
extern "C" HRESULT WINAPI Proxy_DirectSoundCaptureCreate(LPCGUID device,LPDIRECTSOUNDCAPTURE* output,LPUNKNOWN outer){return Ready()?api.captureCreate(device,output,outer):DSERR_NODRIVER;}
extern "C" HRESULT WINAPI Proxy_DirectSoundCaptureEnumerateA(LPDSENUMCALLBACKA callback,LPVOID context){return Ready()?api.captureEnumerateA(callback,context):DSERR_NODRIVER;}
extern "C" HRESULT WINAPI Proxy_DirectSoundCaptureEnumerateW(LPDSENUMCALLBACKW callback,LPVOID context){return Ready()?api.captureEnumerateW(callback,context):DSERR_NODRIVER;}
extern "C" HRESULT WINAPI Proxy_GetDeviceID(LPCGUID source,LPGUID destination){return Ready()?api.deviceId(source,destination):DSERR_NODRIVER;}
extern "C" HRESULT WINAPI Proxy_DirectSoundFullDuplexCreate(LPCGUID capture,LPCGUID render,LPCDSCBUFFERDESC captureDesc,
        LPCDSBUFFERDESC renderDesc,HWND window,DWORD level,LPDIRECTSOUNDFULLDUPLEX* duplex,
        LPDIRECTSOUNDCAPTUREBUFFER8* captureBuffer,LPDIRECTSOUNDBUFFER8* renderBuffer,LPUNKNOWN outer){
    if(!Ready())return DSERR_NODRIVER;if(invalidOutput)return DSERR_INVALIDPARAM;
    return api.fullDuplex(capture,Playback(render),captureDesc,renderDesc,window,level,duplex,captureBuffer,renderBuffer,outer);
}
extern "C" HRESULT WINAPI Proxy_DirectSoundCreate8(LPCGUID device,LPDIRECTSOUND8* output,LPUNKNOWN outer){
    if(!Ready())return DSERR_NODRIVER;if(invalidOutput)return DSERR_INVALIDPARAM;
    return api.create8(Playback(device),output,outer);
}
extern "C" HRESULT WINAPI Proxy_DirectSoundCaptureCreate8(LPCGUID device,LPDIRECTSOUNDCAPTURE8* output,LPUNKNOWN outer){return Ready()?api.captureCreate8(device,output,outer):DSERR_NODRIVER;}
BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID){if(reason==DLL_PROCESS_ATTACH){
    self=module;DisableThreadLibraryCalls(module);
    wchar_t requested[2]{};if(GetEnvironmentVariableW(L"CONTRACTS_VR_AUDIO_GUID",requested,2))RouteEaxImports(GetModuleHandleW(nullptr));
}return TRUE;}

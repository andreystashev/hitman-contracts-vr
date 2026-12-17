// Private x86 forwarding and silent DirectSound/EAX routing fixture. Never
// launches the game or writes Windows device/default/application preferences.
#include "launcher/contracts_audio_proxy.cpp"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <cstdio>
#include <string>
#include <vector>
#include <cstring>
#ifdef CONTRACTS_AUDIO_STARTUP_FIXTURE
extern "C" __declspec(dllimport) HRESULT WINAPI EAXDirectSoundCreate8(LPCGUID,LPDIRECTSOUND8*,LPUNKNOWN);
#endif

namespace {
unsigned checks=0;
void Check(bool value){++checks;if(!value){std::fprintf(stderr,"Audio proxy check %u FAILED\n",checks);ExitProcess(99);}}
bool Equal(REFGUID a,REFGUID b){return !std::memcmp(&a,&b,sizeof(a));}
GUID seenRender{},seenCapture{};
unsigned fakeCalls=0;
constexpr HRESULT Marker=E_ACCESSDENIED;
#ifdef CONTRACTS_AUDIO_STARTUP_FIXTURE
BOOL CALLBACK StopEnumerating(LPGUID,LPCSTR,LPCSTR,LPVOID){return FALSE;}
#endif
HRESULT WINAPI FakeCreate(LPCGUID device,LPDIRECTSOUND*,LPUNKNOWN){++fakeCalls;seenRender=device?*device:GUID{};return Marker;}
HRESULT WINAPI FakeCreate8(LPCGUID device,LPDIRECTSOUND8*,LPUNKNOWN){++fakeCalls;seenRender=device?*device:GUID{};return Marker;}
HRESULT WINAPI FakeCapture(LPCGUID device,LPDIRECTSOUNDCAPTURE*,LPUNKNOWN){++fakeCalls;seenCapture=device?*device:GUID{};return Marker;}
HRESULT WINAPI FakeCapture8(LPCGUID device,LPDIRECTSOUNDCAPTURE8*,LPUNKNOWN){++fakeCalls;seenCapture=device?*device:GUID{};return Marker;}
HRESULT WINAPI FakeDuplex(LPCGUID capture,LPCGUID render,LPCDSCBUFFERDESC,LPCDSBUFFERDESC,HWND,DWORD,
        LPDIRECTSOUNDFULLDUPLEX*,LPDIRECTSOUNDCAPTUREBUFFER8*,LPDIRECTSOUNDBUFFER8*,LPUNKNOWN){
    ++fakeCalls;seenCapture=capture?*capture:GUID{};seenRender=render?*render:GUID{};return Marker;
}
void Forwarding(){
    Check(Ready());const auto original=api;const auto priorSelected=selected;const bool priorOverride=overrideOutput,priorInvalid=invalidOutput;
    api.create=FakeCreate;api.create8=FakeCreate8;api.captureCreate=FakeCapture;api.captureCreate8=FakeCapture8;api.fullDuplex=FakeDuplex;
    GUID render{0x11223344,0x5566,0x7788,{1,2,3,4,5,6,7,8}},capture{7,8,9,{8,7,6,5,4,3,2,1}};
    selected={0xaabbccdd,0x1234,0x5678,{9,8,7,6,5,4,3,2}};overrideOutput=true;invalidOutput=false;
    Check(Proxy_DirectSoundCreate(&render,nullptr,nullptr)==Marker&&Equal(seenRender,selected));
    Check(Proxy_DirectSoundCreate8(nullptr,nullptr,nullptr)==Marker&&Equal(seenRender,selected));
    Check(Proxy_DirectSoundCaptureCreate(&capture,nullptr,nullptr)==Marker&&Equal(seenCapture,capture));
    Check(Proxy_DirectSoundCaptureCreate8(&capture,nullptr,nullptr)==Marker&&Equal(seenCapture,capture));
    Check(Proxy_DirectSoundFullDuplexCreate(&capture,&render,nullptr,nullptr,nullptr,0,nullptr,nullptr,nullptr,nullptr)==Marker&&Equal(seenCapture,capture)&&Equal(seenRender,selected));
    overrideOutput=false;
    Check(Proxy_DirectSoundCreate(&render,nullptr,nullptr)==Marker&&Equal(seenRender,render));
    Check(Proxy_DirectSoundCreate8(nullptr,nullptr,nullptr)==Marker&&Equal(seenRender,GUID{}));
    invalidOutput=true;const auto before=fakeCalls;
    Check(Proxy_DirectSoundCreate(nullptr,nullptr,nullptr)==DSERR_INVALIDPARAM&&fakeCalls==before);
    Check(Proxy_DirectSoundCreate8(nullptr,nullptr,nullptr)==DSERR_INVALIDPARAM&&fakeCalls==before);
    Check(Proxy_DirectSoundFullDuplexCreate(&capture,&render,nullptr,nullptr,nullptr,0,nullptr,nullptr,nullptr,nullptr)==DSERR_INVALIDPARAM&&fakeCalls==before);
    Check(Proxy_DirectSoundCaptureCreate(&capture,nullptr,nullptr)==Marker&&Equal(seenCapture,capture));
    api=original;selected=priorSelected;overrideOutput=priorOverride;invalidOutput=priorInvalid;
}
std::wstring Property(IMMDevice* device,const PROPERTYKEY& key){IPropertyStore* store=nullptr;std::wstring result;
    if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&store))){PROPVARIANT value{};if(SUCCEEDED(store->GetValue(key,&value))&&value.vt==VT_LPWSTR&&value.pwszVal)result=value.pwszVal;PropVariantClear(&value);store->Release();}return result;}
constexpr PROPERTYKEY EndpointGuid{{0x1da5d803,0xd492,0x4edd,{0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},4};
struct Endpoint{std::wstring id,guid;};
std::vector<Endpoint> Endpoints(std::wstring& defaultId){
    IMMDeviceEnumerator* enumerator=nullptr;Check(SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&enumerator))));
    IMMDevice* primary=nullptr;if(SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender,eMultimedia,&primary))){LPWSTR id=nullptr;if(SUCCEEDED(primary->GetId(&id))){defaultId=id;CoTaskMemFree(id);}primary->Release();}
    IMMDeviceCollection* devices=nullptr;Check(SUCCEEDED(enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&devices)));UINT count=0;devices->GetCount(&count);std::vector<Endpoint> result;
    for(UINT i=0;i<count;++i){IMMDevice* device=nullptr;LPWSTR id=nullptr;if(SUCCEEDED(devices->Item(i,&device))){if(SUCCEEDED(device->GetId(&id))){result.push_back({id,Property(device,EndpointGuid)});CoTaskMemFree(id);}device->Release();}}
    devices->Release();enumerator->Release();return result;
}
bool ObservedOn(const std::wstring& expected){
    IMMDeviceEnumerator* enumerator=nullptr;if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&enumerator))))return false;
    IMMDevice* device=nullptr;IAudioSessionManager2* manager=nullptr;IAudioSessionEnumerator* sessions=nullptr;bool found=false;
    if(SUCCEEDED(enumerator->GetDevice(expected.c_str(),&device))&&SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(&manager)))&&SUCCEEDED(manager->GetSessionEnumerator(&sessions))){
        int count=0;sessions->GetCount(&count);for(int i=0;i<count;++i){IAudioSessionControl* base=nullptr;IAudioSessionControl2* control=nullptr;
            if(SUCCEEDED(sessions->GetSession(i,&base))){if(SUCCEEDED(base->QueryInterface(__uuidof(IAudioSessionControl2),reinterpret_cast<void**>(&control)))){DWORD pid=0;AudioSessionState state=AudioSessionStateExpired;
                if(control->GetProcessId(&pid)==S_OK&&pid==GetCurrentProcessId()&&SUCCEEDED(control->GetState(&state))&&state==AudioSessionStateActive)found=true;control->Release();}base->Release();}}}
    if(sessions)sessions->Release();if(manager)manager->Release();if(device)device->Release();enumerator->Release();return found;
}
int Child(const wchar_t* proxy,const wchar_t* mode,const wchar_t* endpoint,const wchar_t* eaxPath){
    _wfreopen((std::wstring(proxy)+L"."+mode+L".log").c_str(),L"wb",stderr);
    Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    HMODULE module=LoadLibraryW(proxy);Check(module!=nullptr);
    const char* exports[]={"DirectSoundCreate","DirectSoundEnumerateA","DirectSoundEnumerateW","DllCanUnloadNow","DllGetClassObject","DirectSoundCaptureCreate","DirectSoundCaptureEnumerateA","DirectSoundCaptureEnumerateW","GetDeviceID","DirectSoundFullDuplexCreate","DirectSoundCreate8","DirectSoundCaptureCreate8"};
    for(unsigned i=0;i<std::size(exports);++i)Check(GetProcAddress(module,exports[i])==GetProcAddress(module,MAKEINTRESOURCEA(i+1)));
    using Create8=HRESULT(WINAPI*)(LPCGUID,LPDIRECTSOUND8*,LPUNKNOWN);auto create=reinterpret_cast<Create8>(GetProcAddress(module,"DirectSoundCreate8"));HMODULE eax=nullptr;
    if(!std::wcscmp(mode,L"eax")){eax=LoadLibraryW(eaxPath);Check(eax!=nullptr);create=reinterpret_cast<Create8>(GetProcAddress(eax,MAKEINTRESOURCEA(6)));Check(create!=nullptr);}
#ifdef CONTRACTS_AUDIO_STARTUP_FIXTURE
    if(!std::wcscmp(mode,L"startup"))create=&EAXDirectSoundCreate8;
#endif
    IDirectSound8* sound=nullptr;const auto hr=create(nullptr,&sound,nullptr);
    if(!std::wcscmp(mode,L"invalid")){Check(hr==DSERR_INVALIDPARAM&&!sound);FreeLibrary(module);CoUninitialize();return 0;}
    if(FAILED(hr)){std::fprintf(stderr,"Real silent DirectSoundCreate8 failed: %08lx\n",static_cast<unsigned long>(hr));return 12;}
    HWND window=CreateWindowExW(0,L"STATIC",L"Private silent audio fixture",WS_POPUP,0,0,32,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);Check(window!=nullptr);
    Check(SUCCEEDED(sound->SetCooperativeLevel(window,DSSCL_NORMAL)));
    WAVEFORMATEX format{WAVE_FORMAT_PCM,2,48000,192000,4,16,0};DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwFlags=DSBCAPS_GLOBALFOCUS|DSBCAPS_CTRLVOLUME;desc.dwBufferBytes=19200;desc.lpwfxFormat=&format;
    IDirectSoundBuffer* buffer=nullptr;Check(SUCCEEDED(sound->CreateSoundBuffer(&desc,&buffer,nullptr)));Check(SUCCEEDED(buffer->SetVolume(DSBVOLUME_MIN)));
    void* a=nullptr;void* b=nullptr;DWORD na=0,nb=0;Check(SUCCEEDED(buffer->Lock(0,desc.dwBufferBytes,&a,&na,&b,&nb,0)));if(a)std::memset(a,0,na);if(b)std::memset(b,0,nb);Check(SUCCEEDED(buffer->Unlock(a,na,b,nb)));
    Check(SUCCEEDED(buffer->Play(0,0,DSBPLAY_LOOPING)));bool observed=false;for(unsigned i=0;i<20&&!observed;++i){Sleep(50);observed=ObservedOn(endpoint);}
    buffer->Stop();buffer->Release();sound->Release();DestroyWindow(window);
    Check(observed);std::wprintf(L"Actual silent %ls session matched endpoint %ls\n",mode,endpoint);
#ifdef CONTRACTS_AUDIO_STARTUP_FIXTURE
    // Force an ordinal2 import without invoking it before EAX6. Thus only the
    // proxy's process-attach IAT routing can affect the first EAX Initialize.
    DirectSoundEnumerateA(StopEnumerating,nullptr);
#endif
    if(eax)FreeLibrary(eax);FreeLibrary(module);CoUninitialize();return 0;
}
std::wstring Quote(const std::wstring& value){std::wstring out=L"\"";unsigned slashes=0;for(const auto c:value){if(c==L'\\'){++slashes;continue;}if(c==L'\"'){out.append(slashes*2+1,L'\\');out+=c;}else{out.append(slashes,L'\\');out+=c;}slashes=0;}out.append(slashes*2,L'\\');out+=L'\"';return out;}
std::vector<wchar_t> Environment(const std::wstring& guid){std::wstring block;LPWCH original=GetEnvironmentStringsW();Check(original!=nullptr);
    for(const wchar_t* p=original;*p;p+=std::wcslen(p)+1){const wchar_t key[]=L"CONTRACTS_VR_AUDIO_GUID=";if(_wcsnicmp(p,key,std::size(key)-1)){block+=p;block+=L'\0';}}
    FreeEnvironmentStringsW(original);if(!guid.empty()){block+=L"CONTRACTS_VR_AUDIO_GUID="+guid;block+=L'\0';}block+=L'\0';return {block.begin(),block.end()};}
void Run(const std::wstring& executable,const std::wstring& proxy,const wchar_t* mode,const Endpoint& endpoint,const std::wstring& eax,const std::wstring& guid){
    auto command=Quote(executable)+L" --child "+Quote(proxy)+L" "+mode+L" "+Quote(endpoint.id)+L" "+Quote(eax);auto env=Environment(guid);
    STARTUPINFOW start{};start.cb=sizeof(start);PROCESS_INFORMATION process{};Check(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW,env.data(),nullptr,&start,&process)!=FALSE);
    const auto waited=WaitForSingleObject(process.hProcess,15000);if(waited!=WAIT_OBJECT_0)TerminateProcess(process.hProcess,98);DWORD code=98;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hThread);CloseHandle(process.hProcess);
    const auto log=proxy+L"."+mode+L".log";
    if(code){std::fprintf(stderr,"Private child mode failed (%ls): %lu\n",mode,code);FILE* file=_wfopen(log.c_str(),L"rb");if(file){char bytes[2048]{};const auto size=std::fread(bytes,1,sizeof(bytes)-1,file);std::fclose(file);std::fwrite(bytes,1,size,stderr);}}
    Check(waited==WAIT_OBJECT_0&&code==0);Check(DeleteFileW(log.c_str())!=FALSE);std::wprintf(L"Private silent %ls routing verified.\n",mode);
}
}
int wmain(int argc,wchar_t** argv){
    if(argc==6&&!std::wcscmp(argv[1],L"--child"))return Child(argv[2],argv[3],argv[4],argv[5]);
    if(argc<2||argc>4){std::fprintf(stderr,"Usage: contracts-audio-proxy-test PROXY_DLL [GAME_EAX_DLL STARTUP_FIXTURE_EXE]\n");return 2;}
    Forwarding();Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));std::wstring defaultId;const auto devices=Endpoints(defaultId);Check(!devices.empty());
    Endpoint primary{},target{};for(const auto& device:devices){if(device.id==defaultId)primary=device;else if(target.id.empty()&&!device.guid.empty())target=device;}Check(!primary.id.empty());if(target.id.empty())target=primary;
    wchar_t executable[32768]{},source[32768]{},temporary[32768]{};Check(GetModuleFileNameW(nullptr,executable,32768)!=0);Check(GetFullPathNameW(argv[1],32768,source,nullptr)!=0);Check(GetTempPathW(32768,temporary)!=0);
    const auto folder=std::wstring(temporary)+L"Contracts-audio-proxy-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount());Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE);
    const auto proxy=folder+L"\\dsound.dll";Check(CopyFileW(source,proxy.c_str(),TRUE)!=FALSE);const std::wstring eax=argc>=3?argv[2]:L"";
    Run(executable,proxy,L"default",primary,eax,L"");Run(executable,proxy,L"selected",target,eax,target.guid);Run(executable,proxy,L"invalid",primary,eax,L"not-a-guid");
    if(!eax.empty()){
        Check(argc==4);const auto localEax=folder+L"\\eax.dll",startup=folder+L"\\startup-fixture.exe";
        Check(CopyFileW(eax.c_str(),localEax.c_str(),TRUE)!=FALSE);Check(CopyFileW(argv[3],startup.c_str(),TRUE)!=FALSE);
        Run(startup,proxy,L"startup",target,localEax,target.guid);
        Check(DeleteFileW(startup.c_str())!=FALSE);Check(DeleteFileW(localEax.c_str())!=FALSE);
    }
    Check(DeleteFileW(proxy.c_str())!=FALSE);Check(RemoveDirectoryW(folder.c_str())!=FALSE);CoUninitialize();
    std::printf("Contracts audio proxy: %u parent checks plus real child forwarding/routing checks passed; silent render only, no game/default/policy/microphone changes.\n",checks);return 0;
}

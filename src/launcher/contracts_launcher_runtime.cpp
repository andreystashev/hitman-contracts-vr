#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "contracts_launcher_runtime.hpp"
#include "profile.hpp"
#include "meta_runtime.hpp"
#include "contracts_connection.hpp"
#include "contracts_steamvr_audio.hpp"
#include "contracts_audio_endpoint_names.hpp"
#include "contracts_game_options.hpp"
#ifdef CONTRACTS_WITH_META_SDK
#define OVR_CAPI_NO_UTILS
#include "OVR_CAPI.h"
#endif
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <map>
#include <sstream>

namespace ContractsLauncherRuntime {
namespace {
std::atomic<bool> busy{false};
template<class T> void Release(T*& object){if(object)object->Release();object=nullptr;}
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE handle=nullptr):value(handle){}
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    explicit operator bool()const{return value&&value!=INVALID_HANDLE_VALUE;}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
};
struct Com {
    HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Com(){if(SUCCEEDED(result))CoUninitialize();}
    bool Available()const{return SUCCEEDED(result)||result==RPC_E_CHANGED_MODE;}
};
std::wstring Lower(std::wstring value){for(auto& c:value)c=std::towlower(c);return value;}
std::wstring Join(const std::wstring& folder,const std::wstring& file){return folder+(folder.empty()||folder.back()==L'\\'||folder.back()==L'/'?L"":L"\\")+file;}
std::wstring Parent(const std::wstring& path){const auto at=path.find_last_of(L"\\/");return at==std::wstring::npos?L"":path.substr(0,at);}
bool File(const std::wstring& path){const auto attributes=GetFileAttributesW(path.c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);}
std::wstring Full(const std::wstring& path){wchar_t result[32768]{};const auto count=GetFullPathNameW(path.c_str(),32768,result,nullptr);return count&&count<32768?std::wstring(result,count):std::wstring{};}
std::wstring WinError(DWORD error=GetLastError()){
    wchar_t* text=nullptr;const auto n=FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,error,MAKELANGID(LANG_ENGLISH,SUBLANG_ENGLISH_US),reinterpret_cast<wchar_t*>(&text),0,nullptr);
    std::wstring result=n&&text?std::wstring(text,n):L"Error code "+std::to_wstring(error);if(text)LocalFree(text);
    while(!result.empty()&&(result.back()==L'\r'||result.back()==L'\n'||result.back()==L' '))result.pop_back();return result;
}
std::string Utf8(const std::wstring& value){
    const auto bytes=WideCharToMultiByte(CP_UTF8,0,value.data(),static_cast<int>(value.size()),nullptr,0,nullptr,nullptr);
    std::string result(bytes,0);if(bytes)WideCharToMultiByte(CP_UTF8,0,value.data(),static_cast<int>(value.size()),result.data(),bytes,nullptr,nullptr);return result;
}
std::string Json(const std::wstring& text){
    std::string result="\"";char escaped[8]{};
    for(const auto c:text){if(c==L'"'||c==L'\\'){result+='\\';result+=static_cast<char>(c);}else if(c>=32&&c<127)result+=static_cast<char>(c);
        else{std::snprintf(escaped,sizeof(escaped),"\\u%04x",static_cast<unsigned>(c));result+=escaped;}}
    return result+'"';
}
bool ReadBytes(const std::wstring& path,std::string& bytes){
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));if(!file)return false;
    LARGE_INTEGER size{};if(!GetFileSizeEx(file.value,&size)||size.QuadPart<0||size.QuadPart>1024*1024)return false;
    bytes.resize(static_cast<std::size_t>(size.QuadPart));DWORD got=0;return bytes.empty()||(ReadFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&got,nullptr)&&got==bytes.size());
}
bool WriteAtomic(const std::wstring& path,const void* bytes,DWORD count){
    const auto temporary=path+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    bool okay=false;DWORD error=0;
    {Handle file(CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));DWORD wrote=0;
        okay=file&&WriteFile(file.value,bytes,count,&wrote,nullptr)&&wrote==count&&FlushFileBuffers(file.value);error=GetLastError();}
    if(okay){okay=MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;error=GetLastError();}
    if(!okay){DeleteFileW(temporary.c_str());SetLastError(error);}return okay;
}
void Log(const std::wstring& package,const std::wstring& text){
    const auto bytes="["+std::to_string(GetTickCount())+"] "+Utf8(text)+"\r\n";
    Handle file(CreateFileW(Join(package,L"ContractsVRLauncher.log").c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));DWORD wrote=0;
    if(file)WriteFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&wrote,nullptr);
}
bool NormalGame(const std::wstring& requested,std::wstring& game,std::wstring& error,const ContractsProfile::Profile** selected=nullptr){
    if(selected)*selected=nullptr;
    if(requested.empty()||requested.find_first_of(L"\r\n\"")!=std::wstring::npos){error=L"Select the game folder or HitmanContracts.exe.";return false;}
    auto path=requested;const auto attributes=GetFileAttributesW(path.c_str());if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))path=Join(path,L"HitmanContracts.exe");
    game=Full(path);const auto name=game.substr(game.find_last_of(L"\\/")+1);
    if(game.empty()||!Detail::Equal(name,L"HitmanContracts.exe")||!File(game)){error=L"HitmanContracts.exe was not found at this path.";return false;}
    char digest[65]{};if(!HashFile(game.c_str(),digest)){error=L"Could not read HitmanContracts.exe to verify its version.";return false;}
    const auto* profile=ContractsProfile::Identify(digest);
    if(!profile){error=L"This version of HitmanContracts.exe is not supported. The game file was not changed.";return false;}
    if(selected)*selected=profile;return true;
}
std::vector<std::wstring> Processes(){
    std::vector<std::wstring> names;Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(snapshot&&Process32FirstW(snapshot.value,&entry))do{names.emplace_back(Lower(entry.szExeFile));}while(Process32NextW(snapshot.value,&entry));return names;
}
bool Guard(std::wstring& error){
    for(const auto& name:Processes())if(name==L"hitmancontracts.exe"||name==L"contractsvrhost.exe"||name==L"contractsopenxrhost.exe"){
        error=L"Contracts or its VR host is already running. Close the current game before starting again.";return false;}
    Handle legacy(OpenMutexW(SYNCHRONIZE,FALSE,L"Hitboy"));const auto code=legacy?ERROR_SUCCESS:GetLastError();
    if(legacy||code==ERROR_ACCESS_DENIED){error=L"Another classic Hitman game is already running. Close Blood Money or Silent Assassin first.";return false;}return true;
}
std::wstring Property(IMMDevice* device,const PROPERTYKEY& key){
    IPropertyStore* store=nullptr;std::wstring result;if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&store))){PROPVARIANT value{};
        if(SUCCEEDED(store->GetValue(key,&value))&&value.vt==VT_LPWSTR&&value.pwszVal)result=value.pwszVal;
        PropVariantClear(&value);store->Release();}return result;
}
std::vector<Endpoint> Enumerate(IMMDeviceEnumerator* enumerator){
    std::vector<Endpoint> result;if(!enumerator)return result;IMMDevice* primary=nullptr;std::wstring defaultId;
    if(SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender,eMultimedia,&primary))){LPWSTR id=nullptr;if(SUCCEEDED(primary->GetId(&id))){defaultId=id;CoTaskMemFree(id);}primary->Release();}
    IMMDeviceCollection* collection=nullptr;if(FAILED(enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&collection)))return result;
    UINT count=0;collection->GetCount(&count);
    constexpr PROPERTYKEY endpointGuid{{0x1da5d803,0xd492,0x4edd,{0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},4};
    for(UINT i=0;i<count;++i){IMMDevice* device=nullptr;if(FAILED(collection->Item(i,&device)))continue;LPWSTR id=nullptr;
        if(SUCCEEDED(device->GetId(&id))){Endpoint value;value.id=id;CoTaskMemFree(id);value.name=Property(device,PKEY_Device_FriendlyName);value.guid=Property(device,endpointGuid);value.isDefault=Detail::Equal(value.id,defaultId);result.push_back(std::move(value));}device->Release();}
    collection->Release();return result;
}
struct RuntimeStatus {bool ready=false;std::wstring message,audioGuid,runtimeName;ContractsConnection::Choice connection{ContractsConnection::Mode::Meta,{}};};
RuntimeStatus Runtime(){
#ifdef CONTRACTS_WITH_META_SDK
    RuntimeStatus out;const auto loaded=MetaRuntime::Load();HMODULE module=loaded.module;
    if(!module){out.message=L"Meta runtime was not found. Install Meta Quest Link and connect your headset.";return out;}
    const auto initialize=reinterpret_cast<decltype(&ovr_Initialize)>(GetProcAddress(module,"ovr_Initialize"));
    const auto shutdown=reinterpret_cast<decltype(&ovr_Shutdown)>(GetProcAddress(module,"ovr_Shutdown"));
    const auto create=reinterpret_cast<decltype(&ovr_Create)>(GetProcAddress(module,"ovr_Create"));
    const auto destroy=reinterpret_cast<decltype(&ovr_Destroy)>(GetProcAddress(module,"ovr_Destroy"));
    const auto status=reinterpret_cast<decltype(&ovr_GetSessionStatus)>(GetProcAddress(module,"ovr_GetSessionStatus"));
    const auto description=reinterpret_cast<decltype(&ovr_GetHmdDesc)>(GetProcAddress(module,"ovr_GetHmdDesc"));
    using AudioGuid=ovrResult(OVR_CDECL*)(wchar_t*);const auto audio=reinterpret_cast<AudioGuid>(GetProcAddress(module,"ovr_GetAudioDeviceOutGuidStr"));
    if(!initialize||!shutdown||!create||!destroy||!status||!description){out.message=L"The installed Meta runtime is missing required LibOVR functions.";FreeLibrary(module);return out;}
    ovrInitParams params{};params.Flags=ovrInit_RequestVersion;params.RequestedMinorVersion=OVR_MINOR_VERSION;params.ConnectionTimeoutMS=2000;
    const auto initialized=initialize(&params);ovrSession session=nullptr;
    if(OVR_FAILURE(initialized)){out.message=L"Meta runtime is not responding. Connect through Quest Link / Air Link and retry.";FreeLibrary(module);return out;}
    ovrGraphicsLuid luid{};const auto created=create(&session,&luid);
    if(OVR_SUCCESS(created)&&session){struct Storage{ovrSessionStatus value;unsigned char reserve[128];} storage{};
        if(OVR_SUCCESS(status(session,&storage.value))&&storage.value.HmdPresent){const auto hmd=description(session);wchar_t title[128]{};MultiByteToWideChar(CP_UTF8,0,hmd.ProductName,-1,title,128);
            out.ready=true;out.message=L"Headset available: "+std::wstring(title)+L". "+(storage.value.HmdMounted?L"Headset is worn.":L"You can put on the headset after launch.");
            wchar_t endpoint[128]{};if(audio&&OVR_SUCCESS(audio(endpoint))&&!endpoint[127])out.audioGuid=endpoint;
        }else out.message=L"Runtime is available, but the headset is disconnected. Open Quest Link / Air Link in your headset and retry.";
        destroy(session);
    }else out.message=L"Could not open the VR session. Connect to your PC through Quest Link / Air Link.";
    shutdown();FreeLibrary(module);return out;
#else
    RuntimeStatus out;
    out.message=L"This build uses OpenXR. Select the Meta Quest Link OpenXR runtime to connect.";
    return out;
#endif
}

// Child-only playback selection; no Windows audio preferences are modified.
struct AudioProxy {
    std::wstring target,state,game;std::string installedHash;bool managed=false;
    ~AudioProxy(){Cleanup();}
    bool Known(const std::string& current,const std::string& packaged)const{
        if(current==packaged)return true;
        wchar_t value[32768]{};GetPrivateProfileStringW(L"AudioProxy",L"GameExe",L"",value,32768,state.c_str());
        if(!Detail::Equal(value,game))return false;
        GetPrivateProfileStringW(L"AudioProxy",L"InstalledSha256",L"",value,32768,state.c_str());const auto old=Utf8(value);
        GetPrivateProfileStringW(L"AudioProxy",L"PreviousManagedSha256",L"",value,32768,state.c_str());
        return current==old||current==Utf8(value);
    }
    bool Install(const std::wstring& package,const std::wstring& executable,std::wstring& error){
        game=executable;target=Join(Parent(game),L"dsound.dll");state=Join(Parent(game),L".contracts-vr-audio-proxy.ini");
        const auto source=Join(package,L"ContractsVRAudio.dll");char packageHash[65]{};
        if(!HashFile(source.c_str(),packageHash)){error=L"ContractsVRAudio.dll is missing. Restore the complete VR package.";return false;}
        std::string previous;
        if(File(target)){
            if(GetFileAttributesW(target.c_str())&FILE_ATTRIBUTE_REPARSE_POINT){error=L"The game's dsound.dll is a link. A regular verified file is required.";return false;}
            char current[65]{};if(!HashFile(target.c_str(),current)||!Known(current,packageHash)){
                error=L"Another dsound.dll is installed in the game folder. Remove the conflicting audio mod before starting VR.";return false;}
            previous=current;
        }
        installedHash=packageHash;const auto wideHash=std::wstring(installedHash.begin(),installedHash.end());const auto widePrevious=std::wstring(previous.begin(),previous.end());
        const auto document=L"\xFEFF[AudioProxy]\r\nGameExe="+game+L"\r\nInstalledSha256="+wideHash+L"\r\nPreviousManagedSha256="+widePrevious+L"\r\n";
        if(!WriteAtomic(state,document.data(),static_cast<DWORD>(document.size()*sizeof(wchar_t)))){error=L"Could not save audio module ownership information. Game files were not changed.";return false;}
        if(!CopyFileW(source.c_str(),target.c_str(),FALSE)){error=L"Could not install the temporary audio module: "+WinError();return false;}
        char actual[65]{};if(!HashFile(target.c_str(),actual)||installedHash!=actual){error=L"Audio module checksum verification failed.";return false;}
        managed=true;return true;
    }
    void Cleanup(){
        if(!managed||target.empty())return;char current[65]{};
        // Unknown replacements are never removed. A locked leftover is inert
        // when the child-only environment variable is absent.
        if(HashFile(target.c_str(),current)&&installedHash==current&&DeleteFileW(target.c_str()))DeleteFileW(state.c_str());
        managed=false;
    }
};
struct Status {
    std::wstring package,phase=L"starting",message,audioMode,endpoint,name,requested;bool dxvk=true,openGL=false,on12=false,originalWgc=false;
    DWORD gamePid=0;bool applied=false,verified=false,matches=false,disableVSync=true;
    void Write(){
        std::string text="{\"version\":1,\"launcherPid\":"+std::to_string(GetCurrentProcessId())+",\"gamePid\":"+std::to_string(gamePid)+",\"updatedTick\":"+std::to_string(GetTickCount());
        text+=",\"phase\":"+Json(phase)+",\"message\":"+Json(message)+",\"audioMode\":"+Json(audioMode)+",\"audioEndpointId\":"+Json(endpoint)+",\"audioEndpointName\":"+Json(name)+",\"audioRequestedEndpointId\":"+Json(requested);
        text+=std::string(",\"audioRouteApplied\":")+(applied?"true":"false")+",\"audioRouteVerified\":"+(verified?"true":"false")+",\"audioRouteMatchesRequest\":"+(matches?"true":"false")+",\"audioDefaultResolved\":"+(Detail::Equal(audioMode,L"default")&&verified?"true":"false")+
            ",\"renderer\":"+Json(on12?L"on12":openGL?L"opengl":dxvk?L"dxvk":originalWgc?L"original-wgc":L"original")+",\"gameResolution\":\"automatic\",\"disableVSync\":"+(disableVSync?"true":"false")+"}\n";
        WriteAtomic(Join(package,L"ContractsVRLauncher-status.json"),text.data(),static_cast<DWORD>(text.size()));
    }
};
void ObserveAudio(IMMDeviceEnumerator* enumerator,DWORD pid,Status& status){
    const auto endpoints=Enumerate(enumerator);int actual=-1;bool ambiguous=false;
    for(unsigned n=0;n<endpoints.size();++n){IMMDevice* device=nullptr;IAudioSessionManager2* manager=nullptr;IAudioSessionEnumerator* sessions=nullptr;
        if(SUCCEEDED(enumerator->GetDevice(endpoints[n].id.c_str(),&device))&&SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(&manager)))&&SUCCEEDED(manager->GetSessionEnumerator(&sessions))){
            int count=0;sessions->GetCount(&count);for(int i=0;i<count;++i){IAudioSessionControl* base=nullptr;IAudioSessionControl2* control=nullptr;
                if(SUCCEEDED(sessions->GetSession(i,&base))&&SUCCEEDED(base->QueryInterface(__uuidof(IAudioSessionControl2),reinterpret_cast<void**>(&control)))){
                    DWORD owner=0;AudioSessionState activity=AudioSessionStateExpired;
                    if(control->GetProcessId(&owner)==S_OK&&owner==pid&&SUCCEEDED(control->GetState(&activity))&&activity==AudioSessionStateActive){if(actual>=0&&actual!=static_cast<int>(n))ambiguous=true;actual=static_cast<int>(n);}}
                Release(control);Release(base);}}
        Release(sessions);Release(manager);Release(device);}
    status.verified=actual>=0&&!ambiguous;
    if(status.verified){status.endpoint=endpoints[static_cast<unsigned>(actual)].id;status.name=endpoints[static_cast<unsigned>(actual)].name;status.matches=status.requested.empty()||Detail::Equal(status.endpoint,status.requested);}
}
bool Helper(const std::wstring& executable,const std::wstring& arguments,const std::wstring& directory,const std::wstring& logPath,std::wstring& error){
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    Handle log(CreateFileW(logPath.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESHOWWINDOW;start.wShowWindow=SW_HIDE;
    if(log&&input){start.dwFlags|=STARTF_USESTDHANDLES;start.hStdOutput=start.hStdError=log.value;start.hStdInput=input.value;}
    PROCESS_INFORMATION process{};auto command=Detail::Quote(executable)+L" "+arguments;
    // A launcher started from PowerShell 7 may inherit its incompatible module
    // search path. Let Windows PowerShell initialize its own defaults instead.
    // Change only the child environment, never the user's global settings.
    std::vector<wchar_t> helperEnvironment;
    if(Lower(executable).size()>=14&&Lower(executable).compare(executable.size()-14,14,L"powershell.exe")==0){
        auto* block=GetEnvironmentStringsW();
        if(!block){error=WinError();return false;}
        for(auto* entry=block;*entry;entry+=std::wcslen(entry)+1){
            if(_wcsnicmp(entry,L"PSModulePath=",13)==0)continue;
            helperEnvironment.insert(helperEnvironment.end(),entry,entry+std::wcslen(entry)+1);
        }
        FreeEnvironmentStringsW(block);helperEnvironment.push_back(0);
    }
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,log?TRUE:FALSE,
        CREATE_NO_WINDOW|(helperEnvironment.empty()?0:CREATE_UNICODE_ENVIRONMENT),helperEnvironment.empty()?nullptr:helperEnvironment.data(),directory.c_str(),&start,&process)){error=WinError();return false;}
    Handle child(process.hProcess),thread(process.hThread);const auto wait=WaitForSingleObject(child.value,60000);
    if(wait!=WAIT_OBJECT_0){TerminateProcess(child.value,ERROR_TIMEOUT);WaitForSingleObject(child.value,5000);error=L"The helper process did not respond within 60 seconds. See ContractsVRLauncher.log.";return false;}
    DWORD code=0;if(!GetExitCodeProcess(child.value,&code)||code){error=L"The helper process exited with code "+std::to_wstring(code)+L". See ContractsVRLauncher.log.";return false;}return true;
}
bool Renderer(const std::wstring& package,const std::wstring& game,bool dxvk,bool on12,std::wstring& error,bool originalWgc=false){
    const auto folder=Parent(game);
    if(on12){
        const auto probe=Join(package,L"renderer-on12-x86\\CheckOn12.exe");
        if(!File(probe)){error=L"The On12 compatibility checker is missing. Rebuild or extract the complete package.";return false;}
        if(!Helper(probe,L"",package,Join(package,L"ContractsVRLauncher.log"),error)){
            error=L"On12 is unavailable on this system. The game renderer was left unchanged. Select Original; see ContractsVRLauncher.log for the failed prerequisite.";return false;
        }
    }
    const auto script=Join(package,L"tools-read\\contracts-renderer-trial.ps1");if(!File(script)){error=L"The verified renderer installer is missing from the package.";return false;}
    wchar_t system[32768]{};if(!GetSystemDirectoryW(system,32768)){error=WinError();return false;}
    const auto powershell=Join(system,L"WindowsPowerShell\\v1.0\\powershell.exe");
    const auto on12Script=Join(package,L"tools-read\\contracts-on12-renderer.ps1");
    const auto on12Arguments=L"-NoProfile -ExecutionPolicy Bypass -File "+Detail::Quote(on12Script)+L" -Action ";
    const auto on12Target=L" -GameDirectory "+Detail::Quote(folder)+L" -BundleDirectory "+Detail::Quote(Join(package,L"renderer-on12-x86"));
    if(File(on12Script)&&!Helper(powershell,on12Arguments+L"Restore"+on12Target,package,Join(package,L"ContractsVRLauncher.log"),error))return false;
    if(on12&&!File(on12Script)){error=L"The D3D9On12 renderer package is missing.";return false;}
    const auto arguments=L"-NoProfile -ExecutionPolicy Bypass -File "+Detail::Quote(script)+L" -Action "+(dxvk&&!on12?L"Enable":originalWgc?L"System":L"Original")+L" -GameDirectory "+Detail::Quote(folder)+L" -BundleDirectory "+Detail::Quote(Join(package,L"renderer-dxvk-x86"));
    if(!Helper(powershell,arguments,package,Join(package,L"ContractsVRLauncher.log"),error))return false;
    return !on12||Helper(powershell,on12Arguments+L"Enable"+on12Target,package,Join(package,L"ContractsVRLauncher.log"),error);
}
bool NativeGraphics(const std::wstring& game,bool openGL,std::wstring& error){
    namespace Config=ContractsGameOptions::Detail;
    const auto ini=Join(Parent(game),L"HitmanContracts.ini");Config::Text text;
    if(!Config::Read(ini,text,error))return false;
    const auto entries=Config::Find(text.value,L"DrawDll");
    if(entries.size()>1){error=L"Duplicate DrawDll settings in HitmanContracts.ini. Keep one renderer setting.";return false;}
    // Preserve the ordinary D3D path unless switching back from native OpenGL.
    if(!openGL&&(entries.empty()||!Config::Same(entries[0].content,L"RenderOpenGL.dll")))return true;
    const std::wstring renderer=openGL?L"RenderOpenGL.dll":L"RenderD3D.dll";
    if(entries.size()==1&&Config::Same(entries[0].content,renderer))return true;
    const auto original=text.bytes;Config::Patch(text,L"DrawDll",&renderer);std::string bytes;
    if(!Config::Encode(text,bytes,error))return false;
    std::string current;if(!ReadBytes(ini,current)||current!=original){error=L"Game settings changed during renderer selection. Try again.";return false;}
    const auto backup=ini+L".contracts-vr-original.bak";
    if(!File(backup)&&!CopyFileW(ini.c_str(),backup.c_str(),TRUE)){error=L"Could not back up the original game settings.";return false;}
    if(!WriteAtomic(ini,bytes.data(),static_cast<DWORD>(bytes.size()))){error=L"Could not save the selected native renderer: "+WinError();return false;}
    return true;
}
bool GameWindow(const std::wstring& game,std::wstring& error,bool forceWindowed=false){
    char gameDigest[65]{};const auto* profile=HashFile(game.c_str(),gameDigest)?ContractsProfile::Identify(gameDigest):nullptr;
    const bool windowed=forceWindowed||(profile&&profile->id==ContractsProfile::Id::Steam175);
    if(!windowed)return true;
    const auto ini=Join(Parent(game),L"HitmanContracts.ini");std::string text;if(!ReadBytes(ini,text)){error=L"Could not read HitmanContracts.ini. Other settings were not changed.";return false;}
    if(text.find('\0')!=std::string::npos||(text.size()>1&&((static_cast<unsigned char>(text[0])==0xff&&static_cast<unsigned char>(text[1])==0xfe)||(static_cast<unsigned char>(text[0])==0xfe&&static_cast<unsigned char>(text[1])==0xff)))){error=L"Unsupported HitmanContracts.ini encoding. The file was not changed.";return false;}
    const auto before=text;const std::string eol=text.find("\r\n")!=std::string::npos?"\r\n":"\n";
    struct Slot{std::size_t at=std::string::npos,end=0,value=0,valueEnd=0;unsigned count=0;};
    const auto find=[&](const char* wanted){Slot slot;const auto length=std::strlen(wanted);
        for(std::size_t at=0;at<text.size();){const auto last=text.find('\n',at);auto stop=last==std::string::npos?text.size():last;
            if(stop>at&&text[stop-1]=='\r')--stop;auto first=at;while(first<stop&&(text[first]==' '||text[first]=='\t'))++first;
            if(stop-first>=length){std::string token=text.substr(first,length);for(auto& c:token)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if(token==wanted&&(first+length==stop||text[first+length]==' '||text[first+length]=='\t')){
                    ++slot.count;slot.at=first;slot.end=stop;slot.value=first+length;
                    while(slot.value<stop&&(text[slot.value]==' '||text[slot.value]=='\t'))++slot.value;
                    slot.valueEnd=slot.value;while(slot.valueEnd<stop&&text[slot.valueEnd]!=' '&&text[slot.valueEnd]!='\t'&&text[slot.valueEnd]!=';'&&text[slot.valueEnd]!='#')++slot.valueEnd;
                }}
            if(last==std::string::npos)break;at=last+1;
        }return slot;};
    const auto window=find("window");
    if(window.count>1){error=L"HitmanContracts.ini contains duplicate Window settings. Keep one before starting VR.";return false;}
    struct Edit{std::size_t at,length;std::string value;};std::vector<Edit> edits;std::vector<std::string> append;
    if(window.at==std::string::npos)append.emplace_back("Window 1");
    else if(text.substr(window.value,window.valueEnd-window.value)!="1"){
        auto value=std::string("1");if(window.value==window.valueEnd&&window.value<window.end)value+=' ';
        if(window.value==window.at+std::strlen("window"))value.insert(value.begin(),' ');
        edits.push_back({window.value,window.valueEnd-window.value,value});
    }
    std::sort(edits.begin(),edits.end(),[](const auto& a,const auto& b){return a.at>b.at;});
    for(const auto& edit:edits)text.replace(edit.at,edit.length,edit.value);
    for(const auto& line:append){if(!text.empty()&&text.back()!='\n')text+=eol;text+=line+eol;}
    if(text==before)return true;
    const auto original=ini+L".contracts-vr-original.bak";
    if(!File(original)&&!CopyFileW(ini.c_str(),original.c_str(),TRUE)){error=L"Could not back up the original HitmanContracts.ini. The file was not changed.";return false;}
    if(!WriteAtomic(ini,text.data(),static_cast<DWORD>(text.size()))){error=L"Could not enable windowed mode: "+WinError();return false;}return true;
}
bool GameOptions(const std::wstring& game,const LaunchSettings& settings,std::wstring& error){
    if(settings.cheats < -1 || settings.cheats > 1 || settings.missionSelect < -1 || settings.missionSelect > 1){error=L"Invalid saved game options. Open settings and choose the intended options.";return false;}
    if(settings.cheats==-1&&settings.missionSelect==-1&&settings.gameResolution.empty())return true;
    ContractsGameOptions::State desired;if(!ContractsGameOptions::Read(game,desired,error))return false;
    if(settings.cheats>=0)desired.cheats=settings.cheats!=0;
    if(settings.missionSelect>=0)desired.missionSelect=settings.missionSelect!=0;
    return ContractsGameOptions::Apply(game,desired,error,settings.gameResolution);
}
constexpr bool RetainDxvkPipelines(UINT setting,ContractsProfile::Id edition) {
    return setting==1||(setting==UINT(-1)&&edition==ContractsProfile::Id::Legacy174);
}
constexpr unsigned DxvkFrameLimit(int setting,ContractsProfile::Id edition){
    // Steam submits two eye images per stereo pair. Pace uncapped presents
    // to keep the DXVK shared-texture queue from backing up on busy scenes.
    return setting>=0?static_cast<unsigned>(setting):edition==ContractsProfile::Id::Steam175?180u:0u;
}
struct Environment {
    struct Compare {bool operator()(const std::wstring& a,const std::wstring& b)const{return _wcsicmp(a.c_str(),b.c_str())<0;}};
    std::vector<wchar_t> bytes;
    explicit Environment(const std::wstring& game,bool disableVSync,const std::wstring& audioGuid,const ContractsConnection::Choice& connection={ContractsConnection::Mode::Meta,{}},bool dxvk=true,bool openGL=false,bool originalWgc=false,bool keepDxvkPipelines=false,unsigned dxvkFrameLimit=0){
        std::map<std::wstring,std::wstring,Compare> values;auto* source=GetEnvironmentStringsW();if(source){for(auto* at=source;*at;at+=std::wcslen(at)+1){const std::wstring item=at;const auto split=item.find(L'=',item[0]==L'='?1:0);if(split!=std::wstring::npos)values[item.substr(0,split)]=item.substr(split+1);}FreeEnvironmentStringsW(source);}
        if(dxvk){values[L"DXVK_CONFIG_FILE"]=Join(Parent(game),L"dxvk.conf");
        const auto logs=Join(Parent(game),L".contracts-vr-renderer-backup\\trial-logs");values[L"DXVK_LOG_PATH"]=logs;
        // DXVK reads this after the verified file. Keep the child override
        // short:3.1.1 drops environment values >=MAX_PATH, and inherited
        // per-EXE sections could otherwise swallow the VSync option.
        values[L"DXVK_CONFIG"]=disableVSync?L"d3d9.presentInterval = 0":L"d3d9.presentInterval = 1";
        if(keepDxvkPipelines)values[L"DXVK_CONFIG"]+=L"; dxvk.trackPipelineLifetime = False";
        if(disableVSync&&dxvkFrameLimit)values[L"DXVK_CONFIG"]+=L"; d3d9.maxFrameRate = "+std::to_wstring(dxvkFrameLimit);
        }else {values.erase(L"DXVK_CONFIG");values.erase(L"DXVK_CONFIG_FILE");values.erase(L"DXVK_LOG_PATH");}
        values[L"CONTRACTS_VR_CAPTURE"]=openGL?L"opengl":L"d3d8";
        values[L"CONTRACTS_VR_DXVK"]=dxvk?L"1":L"0";
        values[L"CONTRACTS_VR_D3D8_WGC"]=originalWgc&&!dxvk&&!openGL?L"1":L"0";
        values[L"CONTRACTS_VR_BACKEND"]=ContractsConnection::IsOpenXR(connection.mode)?L"OpenXR":L"Meta";
        values[L"CONTRACTS_VR_DISABLE_VSYNC"]=disableVSync?L"1":L"0";
        values.erase(L"XR_RUNTIME_JSON");if(ContractsConnection::IsOpenXR(connection.mode)&&!connection.runtimeJson.empty())values[L"XR_RUNTIME_JSON"]=connection.runtimeJson;
        values.erase(L"CONTRACTS_VR_AUDIO_GUID");
        if(!audioGuid.empty())values[L"CONTRACTS_VR_AUDIO_GUID"]=audioGuid;
        for(const auto& item:values){const auto line=item.first+L"="+item.second;bytes.insert(bytes.end(),line.begin(),line.end());bytes.push_back(0);}bytes.push_back(0);
    }
};
bool ProbeReport(const std::wstring& text,RuntimeStatus& out){
    ContractsConnection::Detail::Json token{text};token.Space();if(token.at==text.size()||text[token.at++]!=L'{')return false;
    std::map<std::wstring,bool> seen;bool ready=false,hasReady=false;
    for(;;){token.Space();if(token.at==text.size())return false;if(text[token.at]==L'}'){++token.at;break;}
        std::wstring key;if(!token.String(key)||seen[key])return false;seen[key]=true;token.Space();if(token.at==text.size()||text[token.at++]!=L':')return false;token.Space();
        if(key==L"ready"){hasReady=true;if(text.compare(token.at,4,L"true")==0){ready=true;token.at+=4;}else if(text.compare(token.at,5,L"false")==0){ready=false;token.at+=5;}else return false;}
        else if(key==L"runtimeName"||key==L"audioGuid"||key==L"message"){std::wstring value;if(!token.String(value))return false;if(key==L"runtimeName")out.runtimeName=value;else if(key==L"audioGuid")out.audioGuid=value;else out.message=value;}
        else if(!token.Value(0))return false;
        token.Space();if(token.at==text.size())return false;if(text[token.at]==L'}'){++token.at;break;}if(text[token.at++]!=L',')return false;token.Space();if(token.at==text.size()||text[token.at]==L'}')return false;
    }
    token.Space();if(token.at!=text.size()||!hasReady)return false;out.ready=ready;return true;
}
// The check host owns its OpenXR instance. Its per-process runtime override is
// identical to the eventual game's override; no registry/default runtime edit.
RuntimeStatus ProbeOpenXR(const std::wstring& package,const ContractsConnection::Choice& choice){
    RuntimeStatus out;out.connection=choice;
    const auto host=Join(package,L"ContractsOpenXRHost.exe");
    if(!File(host)||!File(Join(package,L"openxr_loader.dll"))){out.message=L"The OpenXR host or loader is missing. Restore the complete VR package.";return out;}
    wchar_t temporary[32768]{},reportPath[32768]{};
    if(!GetTempPathW(32768,temporary)||!GetTempFileNameW(temporary,L"cxr",0,reportPath)){out.message=L"Could not prepare the headset check report.";return out;}
    struct RemoveReport{const wchar_t* path;~RemoveReport(){DeleteFileW(path);}} remove{reportPath};
    const auto logPath=Join(package,L"ContractsVRLauncher.log");
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};Handle log(CreateFileW(logPath.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESHOWWINDOW;start.wShowWindow=SW_HIDE;
    if(log&&input){start.dwFlags|=STARTF_USESTDHANDLES;start.hStdOutput=start.hStdError=log.value;start.hStdInput=input.value;}
    PROCESS_INFORMATION process{};auto command=Detail::Quote(host)+L" --check --probe-status "+Detail::Quote(reportPath);
    Environment environment(L"C:\\OpenXR-probe\\HitmanContracts.exe",true,L"",choice);
    if(!CreateProcessW(host.c_str(),command.data(),nullptr,nullptr,log?TRUE:FALSE,CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,environment.bytes.data(),package.c_str(),&start,&process)){
        out.message=L"Could not start the OpenXR headset check: "+WinError();return out;}
    Handle child(process.hProcess),thread(process.hThread);
    if(WaitForSingleObject(child.value,15000)!=WAIT_OBJECT_0){TerminateProcess(child.value,ERROR_TIMEOUT);WaitForSingleObject(child.value,5000);out.message=L"The OpenXR runtime did not respond to the headset check. Start its PC software and retry.";return out;}
    DWORD code=0;GetExitCodeProcess(child.value,&code);
    std::string bytes;std::wstring text;
    if(!ReadBytes(reportPath,bytes)||!ContractsConnection::Detail::Decode(bytes,text)){out.message=L"The OpenXR host did not return a valid headset check report. See ContractsVRLauncher.log.";return out;}
    if(!ProbeReport(text,out)){out.ready=false;out.message=L"The OpenXR host returned a malformed headset check report.";return out;}out.ready=out.ready&&!code;
    if(out.message.empty())out.message=out.ready?L"OpenXR headset is available.":L"The selected OpenXR runtime could not find a connected headset. Start its PC software and retry.";
    const auto name=Lower(out.runtimeName);
    if(out.ready&&choice.mode==ContractsConnection::Mode::VDXR&&name.find(L"virtualdesktop")==std::wstring::npos&&name.find(L"virtual desktop")==std::wstring::npos&&name.find(L"vdxr")==std::wstring::npos){out.ready=false;out.message=L"The chosen JSON loaded a different runtime. Select Virtual Desktop's 64-bit VDXR manifest.";}
    if(out.ready&&choice.mode==ContractsConnection::Mode::SteamVR&&name.find(L"steamvr")==std::wstring::npos){out.ready=false;out.message=L"The chosen JSON loaded a different runtime. Select SteamVR's steamxr_win64.json.";}
    if(out.ready&&out.audioGuid.empty()&&name.find(L"steamvr")!=std::wstring::npos){
        const auto audio=ContractsSteamVRAudio::ReadInstalled(choice.runtimeJson);out.audioGuid=audio.endpoint;
    }
    return out;
}
RuntimeStatus SelectedRuntime(const std::wstring& package,const LaunchSettings& settings){
    const auto requested=ContractsConnection::Parse(settings.connection);RuntimeStatus meta;
    if(requested==ContractsConnection::Mode::Meta||requested==ContractsConnection::Mode::Auto){if(File(Join(package,L"ContractsVRHost.exe")))meta=Runtime();else meta.message=L"The native Meta host is unavailable. Select Auto or an OpenXR connection profile.";}
    ContractsConnection::Choice choice;std::wstring error;
    if(!ContractsConnection::Resolve(requested,settings.runtimeJson,meta.ready,choice,error)){RuntimeStatus out;out.message=error;if(requested==ContractsConnection::Mode::Auto&&!meta.message.empty())out.message=meta.message+L"\r\n"+error;return out;}
    if(choice.mode==ContractsConnection::Mode::Meta){meta.connection=choice;meta.runtimeName=L"Meta";return meta;}
    return ProbeOpenXR(package,choice);
}

}

namespace Detail {
bool Equal(const std::wstring& a,const std::wstring& b){return _wcsicmp(a.c_str(),b.c_str())==0;}
std::wstring Quote(const std::wstring& value){
    std::wstring result=L"\"";unsigned slashes=0;
    for(const auto c:value){if(c==L'\\'){++slashes;continue;}if(c==L'"'){result.append(slashes*2+1,L'\\');result+=c;}else{result.append(slashes,L'\\');result+=c;}slashes=0;}
    result.append(slashes*2,L'\\');return result+L"\"";
}
LaunchSettings Automatic(const LaunchSettings& settings){
    auto value=settings;value.audioDevice=L"auto";if(value.on12)value.openGL=false;if(value.openGL||value.on12)value.dxvk=false;
    const auto mode=ContractsConnection::Parse(value.connection);if(mode!=ContractsConnection::Mode::Invalid)value.connection=ContractsConnection::Name(mode);
    value.renderWidth=0;value.renderHeight=0;value.disableVSync=true;return value;
}
int SelectAudio(const std::vector<Endpoint>& devices,const std::wstring& runtimeGuid,std::wstring& error){
    return SelectAudioForProfile(devices,runtimeGuid,L"OpenXR",L"",error);
}
int SelectAudioForProfile(const std::vector<Endpoint>& devices,const std::wstring& runtimeGuid,const std::wstring& profile,const std::wstring& runtimeName,std::wstring& error){
    error.clear();
    if(!runtimeGuid.empty()){
        bool microphone=false;
        for(unsigned i=0;i<devices.size();++i)if(Equal(devices[i].guid,runtimeGuid)||Equal(devices[i].id,runtimeGuid)){
            if(!ContractsAudioEndpointNames::SteamMicrophone(devices[i].name))return static_cast<int>(i);
            microphone=true;break;
        }
        if(!microphone){error=L"The selected VR runtime's audio device is not active. Reconnect the headset and retry.";return -1;}
        // A Steam Streaming microphone can appear in Windows' render list.
        // Even when returned by a runtime hint, never route game audio to it;
        // fall back to a recognized playback endpoint or report ambiguity.
    }
    const auto runtime=Lower(runtimeName);auto mode=ContractsConnection::Parse(profile);
    if(mode==ContractsConnection::Mode::Auto||mode==ContractsConnection::Mode::OpenXR){
        if(runtime.find(L"virtualdesktop")!=std::wstring::npos||runtime.find(L"virtual desktop")!=std::wstring::npos||runtime.find(L"vdxr")!=std::wstring::npos)mode=ContractsConnection::Mode::VDXR;
        else if(runtime.find(L"oculus")!=std::wstring::npos||runtime.find(L"meta")!=std::wstring::npos)mode=ContractsConnection::Mode::Meta;
        else if(runtime.find(L"steamvr")!=std::wstring::npos)mode=ContractsConnection::Mode::SteamVR;
    }
    using Family=ContractsAudioEndpointNames::Family;
    int selected=-1,defaultHeadset=-1;unsigned matches=0,defaults=0;
    for(unsigned i=0;i<devices.size();++i){const auto family=ContractsAudioEndpointNames::Classify(devices[i].name);
        const bool accepts=family!=Family::Unknown&&
            (mode==ContractsConnection::Mode::Meta?family==Family::Meta:
             mode==ContractsConnection::Mode::VDXR?family==Family::VDXR:true);
        if(!accepts)continue;selected=static_cast<int>(i);++matches;
        if(devices[i].isDefault){defaultHeadset=static_cast<int>(i);++defaults;}
    }
    if(matches>1){if(defaults==1)return defaultHeadset;
        error=L"More than one headset audio device is active and this runtime did not identify one. Disconnect unused headset audio outputs and retry.";return -1;}
    if(selected<0)error=L"The selected connection's headset audio output is unavailable. Connect its PC session and check headset audio before retrying.";return selected;
}

}

std::vector<Endpoint> AudioDevices(){Com com;if(!com.Available())return {};IMMDeviceEnumerator* enumerator=nullptr;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&enumerator))))return {};
    auto result=Enumerate(enumerator);enumerator->Release();return result;
}
bool Busy(){return busy.load();}
std::wstring ResolutionDescription(const LaunchSettings& settings){
    if(!settings.gameResolution.empty()){
        unsigned width=0,height=0;
        if(!ContractsGameOptions::ParseResolution(settings.gameResolution,width,height))return L"Invalid GameResolution in launcher.ini.";
        return L"VR launch resolution: "+std::to_wstring(width)+L" x "+std::to_wstring(height)+L".";
    }
    const auto trim=[](const std::wstring& value){const auto begin=value.find_first_not_of(L" \t\r\n");return begin==std::wstring::npos?std::wstring{}:value.substr(begin,value.find_last_not_of(L" \t\r\n")-begin+1);};
    auto game=Full(settings.gameExe);const auto attributes=GetFileAttributesW(game.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))game=Join(game,L"HitmanContracts.exe");
    if(game.empty())return L"Game resolution: select the game executable first.";
    const auto ini=Join(Parent(game),L"HitmanContracts.ini");std::string bytes;
    if(!ReadBytes(ini,bytes))return L"Game resolution: HitmanContracts.ini is missing or unreadable. The launcher does not choose a desktop resolution.";
    std::wstring text;if(!ContractsConnection::Detail::Decode(bytes,text))return L"Game resolution: HitmanContracts.ini cannot be decoded. No resolution change will be made.";
    unsigned count=0,width=0,height=0;bool valid=false,windowed=false;
    for(std::size_t at=0;at<text.size();){const auto end=text.find(L'\n',at);const auto line=trim(text.substr(at,end==std::wstring::npos?std::wstring::npos:end-at));at=end==std::wstring::npos?text.size():end+1;
        if(line.empty()||line[0]==L';'||line[0]==L'#')continue;
        const auto stop=line.find_first_of(L" \t=");const auto key=Lower(line.substr(0,stop));if(stop==std::wstring::npos)continue;
        auto value=trim(line.substr(stop+1));
        if(!value.empty()&&value[0]==L'=')value=trim(value.substr(1));
        if(key==L"window")windowed=value==L"1"||value.find(L"1 ")==0||value.find(L"1\t")==0;
        if(key!=L"resolution")continue;++count;
        const auto comment=value.find_first_of(L";#");if(comment!=std::wstring::npos)value=trim(value.substr(0,comment));
        std::wistringstream input(value);wchar_t separator=0;std::wstring extra;
        valid=static_cast<bool>(input>>width>>separator>>height)&&!static_cast<bool>(input>>extra)&&(separator==L'x'||separator==L'X')&&width>0&&height>0&&width<=65536&&height<=65536;
    }
    std::wstring result;
    if(count>1)result=L"Game resolution: duplicate Resolution lines in HitmanContracts.ini; remove the ambiguity in the game configuration.";
    else if(count&&valid)result=L"Game resolution: "+std::to_wstring(width)+L" x "+std::to_wstring(height)+L" (HitmanContracts.ini).";
    else if(count)result=L"Game resolution: custom Resolution value in HitmanContracts.ini (preserved).";
    else result=L"Game resolution: selected by the game (no Resolution override in HitmanContracts.ini).";
    if(windowed)result+=L" Windowed mode.";
    result+=L" No launcher resolution override.";
    // A 32-bit legacy game may see a per-user copy while this manifested x64
    // launcher reads the physical file. Never merge or delete that copy.
    if(ini.size()>3&&ini[1]==L':'&&ini[2]==L'\\'){
        wchar_t local[32768]{};const auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
        if(n&&n<32768&&File(Join(Join(local,L"VirtualStore"),ini.substr(3))))
            result+=L" A per-user VirtualStore HitmanContracts.ini also exists; different privilege levels may read different settings. Use the same Windows account and launch without administrator mode.";
    }
    return result;
}
Inspection Inspect(const std::wstring& packageFolder,const LaunchSettings& requested){
    const auto settings=Detail::Automatic(requested);
    Inspection result;std::wstring game,error;const auto package=Full(packageFolder);const ContractsProfile::Profile* profile=nullptr;
    unsigned width=0,height=0;
    if(!settings.gameResolution.empty()&&!ContractsGameOptions::ParseResolution(settings.gameResolution,width,height)){
        result.report=L"Invalid GameResolution in launcher.ini. Use a value such as 3840x2160.";return result;
    }
    if(settings.cheats < -1 || settings.cheats > 1 || settings.missionSelect < -1 || settings.missionSelect > 1){result.report=L"Invalid saved game options. Open settings and choose the intended options.";return result;}
    if(!NormalGame(settings.gameExe,game,error,&profile)){result.report=error;return result;}
    if(ContractsConnection::Parse(settings.connection)==ContractsConnection::Mode::Invalid){result.report=L"Select an available headset connection profile.";return result;}
    if(settings.dxvk){
        const auto bundle=Join(package,L"renderer-dxvk-x86");
        if(!File(Join(bundle,L"d3d8.dll"))||!File(Join(bundle,L"d3d9.dll"))||!File(Join(bundle,L"dxvk.conf"))){
            result.report=L"This package is missing the DXVK renderer files. Extract a package that includes DXVK, or select Original in Modifiers.";
            return result;
        }
    }
    if(!File(Join(package,L"ContractsVR.dll"))||!File(Join(package,L"LaunchVR.exe"))){result.report=L"The VR package is incomplete. Keep this launcher beside ContractsVR.dll and LaunchVR.exe.";return result;}
    if(!Guard(error)){result.report=error;return result;}
    const std::wstring profileName(profile->name,profile->name+std::strlen(profile->name));
    const auto runtime=SelectedRuntime(package,settings);result.report=profileName+L": supported game build.\r\n"+runtime.message;
    if(!runtime.ready)return result;
    const auto devices=AudioDevices();const auto selected=Detail::SelectAudioForProfile(devices,runtime.audioGuid,ContractsConnection::Name(runtime.connection.mode),runtime.runtimeName,error);
    if(selected<0){result.report+=L"\r\n"+error;return result;}
    result.report+=L"\r\nHeadset audio is available.";
    GUID device{};if(devices[static_cast<unsigned>(selected)].guid.empty()||FAILED(CLSIDFromString(devices[static_cast<unsigned>(selected)].guid.c_str(),&device))){result.report+=L"\r\nThe headset audio device does not provide a DirectSound GUID. Reconnect the headset and retry.";return result;}
    if(!File(Join(package,L"ContractsVRAudio.dll"))){result.report+=L"\r\nContractsVRAudio.dll is missing. Restore the complete VR package.";return result;}
    result.report+=L"\r\n"+ResolutionDescription(settings)+L"\r\nAudio is routed to the headset automatically.";
    result.report+=settings.on12?L"\r\nD3D9On12 (DirectX 12) selected. GPU image sharing and immediate game presentation are requested.":settings.openGL?L"\r\nExperimental native OpenGL: both eyes from one game frame. Full post-filter and mirrors are unavailable; first-person body, held weapons, head masking and aiming overlays remain incomplete.":settings.dxvk?L"\r\nDXVK selected; game VSync is disabled.":settings.originalWgc?L"\r\nSystem DirectX 8 with Windows Graphics Capture selected. The game image must fit on the desktop monitor for window capture.":L"\r\nOriginal / previous renderer selected. Windowed presentation may still be paced by Windows or the driver.";
    result.ready=true;return result;
}
bool Start(const std::wstring& packageFolder,const LaunchSettings& requested,std::wstring& error,Progress progress){
    const auto settings=Detail::Automatic(requested);
    error.clear();bool expected=false;if(!busy.compare_exchange_strong(expected,true)){error=L"A launch is already in progress.";return false;}
    struct BusyReset {~BusyReset(){busy=false;}} reset;
    Handle mutex(CreateMutexW(nullptr,FALSE,L"Local\\ContractsVRLauncher-Start"));
    if(!mutex){error=L"Could not acquire the launch lock: "+WinError();return false;}
    const auto acquired=WaitForSingleObject(mutex.value,0);if(acquired!=WAIT_OBJECT_0&&acquired!=WAIT_ABANDONED){error=L"Another Contracts launcher is already starting the game.";return false;}
    struct Unlock {HANDLE value;~Unlock(){ReleaseMutex(value);}} unlock{mutex.value};
    const auto package=Full(packageFolder);Status status;status.package=package;status.audioMode=Lower(settings.audioDevice);status.disableVSync=settings.disableVSync;status.dxvk=settings.dxvk;status.openGL=settings.openGL;status.on12=settings.on12;status.originalWgc=settings.originalWgc;
    auto report=[&](const std::wstring& text){status.message=text;status.Write();Log(package,text);if(progress)progress(text);};
    report(L"Checking the game, headset and audio...");report(ResolutionDescription(settings));report(settings.on12?L"Renderer requested: D3D9On12 (DirectX 12, GPU sharing, VSync off).":settings.openGL?L"Renderer requested: native OpenGL stereo replay (experimental).":settings.dxvk?L"Renderer requested: DXVK (VSync off).":settings.originalWgc?L"Renderer requested: system DirectX 8 with Windows Graphics Capture.":L"Renderer requested: original / previous (compatibility).");const auto inspected=Inspect(package,settings);
    if(!inspected.ready){error=inspected.report;status.phase=L"error";report(error);return false;}
    const ContractsProfile::Profile* profile=nullptr;
    std::wstring game;if(!NormalGame(settings.gameExe,game,error,&profile)||!Guard(error))return false;
    Com com;if(!com.Available()){error=L"Could not access Windows audio devices.";return false;}
    IMMDeviceEnumerator* enumerator=nullptr;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&enumerator)))){error=L"Could not enumerate audio output devices.";return false;}
    struct EnumeratorRelease{IMMDeviceEnumerator*& value;~EnumeratorRelease(){Release(value);}} enumeratorRelease{enumerator};
    const auto runtime=SelectedRuntime(package,settings);const auto devices=Enumerate(enumerator);const auto selected=Detail::SelectAudioForProfile(devices,runtime.audioGuid,ContractsConnection::Name(runtime.connection.mode),runtime.runtimeName,error);
    if(!runtime.ready||selected<0){if(error.empty())error=runtime.message;status.phase=L"error";report(error);return false;}
    const auto endpoint=devices[static_cast<unsigned>(selected)];status.endpoint=endpoint.id;
    status.requested=endpoint.id;status.name=endpoint.name;
    report(L"Preparing the renderer and game settings...");
    if((!settings.openGL&&!Renderer(package,game,settings.dxvk,settings.on12,error,settings.originalWgc))||!NativeGraphics(game,settings.openGL,error)||!GameWindow(game,error,settings.originalWgc)||!GameOptions(game,settings,error)){status.phase=L"error";report(error);return false;}
    if(!Guard(error)){status.phase=L"error";report(error);return false;}
    AudioProxy proxy;
    if(!proxy.Install(package,game,error)){status.phase=L"error";report(error);return false;}
    const auto vrSettings=Join(package,L"vr.ini");
    const auto pipelineSetting=GetPrivateProfileIntW(L"VR",L"DXVKKeepPipelines",-1,vrSettings.c_str());
    const bool keepDxvkPipelines=RetainDxvkPipelines(pipelineSetting,profile->id);
    const auto dxvkFrameLimit=DxvkFrameLimit(static_cast<int>(GetPrivateProfileIntW(L"VR",L"DXVKMaxFrameRate",-1,vrSettings.c_str())),profile->id);
    auto command=Detail::Quote(game);Environment environment(game,settings.disableVSync,endpoint.guid,runtime.connection,
        settings.dxvk&&!settings.openGL,settings.openGL,settings.originalWgc,keepDxvkPipelines,dxvkFrameLimit);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
    report(L"Starting Hitman: Contracts...");
    if(!CreateProcessW(game.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT,environment.bytes.data(),Parent(game).c_str(),&startup,&process)){
        error=L"Could not start the game: "+WinError();status.phase=L"error";report(error);return false;}
    Handle child(process.hProcess),thread(process.hThread);status.gamePid=process.dwProcessId;
    auto abortSuspended=[&]{TerminateProcess(child.value,ERROR_CANCELLED);WaitForSingleObject(child.value,5000);status.phase=L"error";status.gamePid=0;report(error);};
    status.applied=true;status.Write();
    if(ResumeThread(thread.value)==static_cast<DWORD>(-1)){error=L"Could not resume game startup: "+WinError();abortSuspended();return false;}
    WaitForInputIdle(child.value,15000);Sleep(2000);
    bool injected=false;
    if(WaitForSingleObject(child.value,0)==WAIT_TIMEOUT){report(L"Loading the VR mod...");injected=Helper(Join(package,L"LaunchVR.exe"),L"--attach "+std::to_wstring(process.dwProcessId),Parent(game),Join(package,L"ContractsVRLauncher.log"),error);}
    else error=L"The game exited before the VR mod could load. See the Windows application error log.";
    status.phase=injected?L"running":L"running_error";
    report(injected?L"The game is running. Waiting for headset audio confirmation.":error+L" Close the game normally before retrying.");
    DWORD lastAudio=0;std::wstring announcedEndpoint,announcedName;
    while(WaitForSingleObject(child.value,500)==WAIT_TIMEOUT){
        const auto now=GetTickCount();
        if(!lastAudio||now-lastAudio>=2000){
            ObserveAudio(enumerator,process.dwProcessId,status);lastAudio=now;
            if(status.verified&&(announcedEndpoint!=status.endpoint||announcedName!=status.name)){
                announcedEndpoint=status.endpoint;announcedName=status.name;
                const std::wstring audio=status.matches?L"Headset audio verified.":L"Game audio is active on a different output than the headset.";
                report(injected?audio:error+L"\r\n"+audio);
            }
        }
        status.Write();
    }
    DWORD code=0;GetExitCodeProcess(child.value,&code);proxy.Cleanup();status.phase=code||!injected?L"error":L"stopped";status.gamePid=0;status.verified=false;
    if(!injected){report(error);return false;}
    if(code){error=L"The game exited with code "+std::to_wstring(code)+L". Diagnostic logs were saved.";report(error);return false;}
    report(L"The game has closed. Headset audio routing has ended.");return true;
}
}

// LaunchVR.exe (x86): starts Hitman Contracts and injects ContractsVR.dll,
// following the Blood Money launcher's process lifecycle and checks.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cwchar>
#include <string>
#include "profile.hpp"
#include "launcher_native_profile.hpp"

namespace {
enum class ExistingModule { Missing, SamePath, OtherPath, Unavailable };

bool Running(HANDLE process) {
    return process&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;
}

bool RegularFile(const std::wstring& path) {
    const DWORD attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring NormalizePath(std::wstring path) {
    for(wchar_t& c:path)if(c==L'/')c=L'\\';
    if(path.compare(0,4,L"\\\\?\\")==0)path.erase(0,4);
    return path;
}

bool SamePath(const std::wstring& a,const std::wstring& b) {
    const auto first=NormalizePath(a),second=NormalizePath(b);
    return _wcsicmp(first.c_str(),second.c_str())==0;
}

DWORD ParsePid(const wchar_t* argument) {
    if(!argument||!argument[0]||argument[0]<L'0'||argument[0]>L'9')return 0;
    wchar_t* end=nullptr;errno=0;
    const unsigned long value=wcstoul(argument,&end,10);
    return !errno&&end!=argument&&!*end&&value>0&&value<=ULONG_MAX?static_cast<DWORD>(value):0;
}

ExistingModule InspectModule(DWORD pid,const std::wstring& expected) {
    const auto normalized=NormalizePath(expected);
    const wchar_t* name=wcsrchr(normalized.c_str(),L'\\');
    if(!name)return ExistingModule::Unavailable;
    ++name;
    HANDLE snapshot=INVALID_HANDLE_VALUE;
    for(int attempt=0;attempt<8;++attempt) {
        snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
        if(snapshot!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;
        Sleep(1);
    }
    if(snapshot==INVALID_HANDLE_VALUE)return ExistingModule::Unavailable;
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);
    ExistingModule result=ExistingModule::Missing;
    if(Module32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szModule,name)==0) {
            result=SamePath(entry.szExePath,expected)?ExistingModule::SamePath:ExistingModule::OtherPath;
            if(result==ExistingModule::OtherPath)break;
        }
    }while(Module32NextW(snapshot,&entry));
    else result=ExistingModule::Unavailable;
    CloseHandle(snapshot);return result;
}

bool RemoteLoad(HANDLE process,const wchar_t* path) {
    const SIZE_T size=(wcslen(path)+1)*sizeof(wchar_t);
    void* remote=VirtualAllocEx(process,nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!remote)return false;
    SIZE_T written=0;
    if(!WriteProcessMemory(process,remote,path,size,&written)||written!=size) {
        VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;
    }
    const auto load=reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW"));
    HANDLE thread=load?CreateRemoteThread(process,nullptr,0,load,remote,0,nullptr):nullptr;
    if(!thread){VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;}
    const DWORD wait=WaitForSingleObject(thread,15000);DWORD result=0;
    if(wait==WAIT_OBJECT_0) {
        GetExitCodeThread(thread,&result);
        VirtualFreeEx(process,remote,0,MEM_RELEASE);
    }
    CloseHandle(thread);return wait==WAIT_OBJECT_0&&result!=0;
}

struct Package {
    std::wstring folder,module;
};

bool FindPackage(Package& package) {
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    wchar_t* tail=wcsrchr(path,L'\\');
    if(!length||length>=MAX_PATH||!tail) {
        std::puts("Cannot resolve the launcher's directory.");return false;
    }
    package.folder.assign(path,static_cast<size_t>(tail-path+1));
    package.module=package.folder+L"ContractsVR.dll";
    if(!RegularFile(package.module)) {
        std::wprintf(L"Required file is missing beside the launcher: %ls\n",package.module.c_str());return false;
    }
    return true;
}

bool LoadPackage(HANDLE process,DWORD pid,const Package& package,bool allowNewLoad=true) {
    // Retain the exact process we validated. Never treat an exited launcher
    // stub or a newly spawned Steam PID as the same child/audio environment.
    if(!Running(process)){
        std::puts("The selected game process exited before VR injection. No other process was attached.");return false;
    }
    const ExistingModule module=InspectModule(pid,package.module);
    if(module==ExistingModule::OtherPath) {
        std::puts("A ContractsVR.dll from another folder is already loaded. Restart the game using this launcher to avoid duplicate hooks.");return false;
    }
    if(module==ExistingModule::Unavailable) {
        std::puts("Cannot inspect the game's loaded modules. No DLL loaded.");return false;
    }
    if(module==ExistingModule::Missing&&!allowNewLoad) {
        std::puts("The previously loaded VR module disappeared. Run the launcher again to validate native code before loading it.");return false;
    }
    if(module==ExistingModule::Missing&&!RemoteLoad(process,package.module.c_str())) {
        std::puts("ContractsVR.dll loading failed or timed out. Check ContractsVR.log.");return false;
    }
    if(!Running(process)){
        std::puts("The game exited while the VR module was loading. No replacement PID was attached.");return false;
    }
    return true;
}

std::uintptr_t MainImage(DWORD pid,const std::wstring& expected){
    HANDLE snapshot=INVALID_HANDLE_VALUE;
    for(unsigned attempt=0;attempt<8;++attempt){
        snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
        if(snapshot!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;
        Sleep(1);
    }
    if(snapshot==INVALID_HANDLE_VALUE)return 0;
    MODULEENTRY32W module{};module.dwSize=sizeof(module);std::uintptr_t image=0;
    if(Module32FirstW(snapshot,&module))do{
        if(SamePath(module.szExePath,expected)){image=reinterpret_cast<std::uintptr_t>(module.modBaseAddr);break;}
    }while(Module32NextW(snapshot,&module));
    CloseHandle(snapshot);return image;
}
const ContractsProfile::Profile* ProcessProfile(HANDLE process,std::uintptr_t& image) {
    image=0;if(!Running(process)){std::puts("The selected game process has exited. No other process was attached.");return nullptr;}
    wchar_t exe[MAX_PATH]{};DWORD length=MAX_PATH;char digest[65]{};
    if(QueryFullProcessImageNameW(process,0,exe,&length)&&HashFile(exe,digest)){
        if(const auto* profile=ContractsProfile::Identify(digest)){
            image=MainImage(GetProcessId(process),exe);
            if(image)return profile;
            std::puts("Cannot identify the selected game's mapped executable. No DLL loaded.");return nullptr;
        }
    }
    std::printf("Unsupported process EXE. SHA256: %s\nNo DLLs loaded.\n",digest);return nullptr;
}
bool NativeProcess(HANDLE process,const ContractsProfile::Profile& profile,std::uintptr_t image) {
    const char* failed=nullptr;
    const auto read=[&](std::uintptr_t at,void* data,std::size_t bytes){SIZE_T got=0;
        return ReadProcessMemory(process,reinterpret_cast<void*>(at),data,bytes,&got)&&got==bytes;};
    if(ContractsProfile::NativeCompatible(profile.id,image,read,&failed)){
        std::printf("Verified mapped native profile: %s.\n",profile.name);return true;
    }
    std::printf("The mapped %s engine layout differs at %s; no DLL loaded.\n",profile.name,failed?failed:"unknown");return false;
}
bool SupportedProcess(HANDLE process) {
    std::uintptr_t image=0;const auto* profile=ProcessProfile(process,image);
    return profile&&NativeProcess(process,*profile,image);
}
template<class Inspect,class CheckNative,class Load>
bool AttachVerifiedModule(Inspect inspect,CheckNative checkNative,Load load) {
    const auto module=inspect();
    if(module==ExistingModule::OtherPath){
        std::puts("A ContractsVR.dll from another folder is already loaded. Restart the game using this launcher to avoid duplicate hooks.");return false;
    }
    if(module==ExistingModule::Unavailable){
        std::puts("Cannot inspect the game's loaded modules. No DLL loaded.");return false;
    }
    // Our installed hooks replace these native anchors. Reusing the exact
    // loaded module needs no new DLL load; a disappearance must fail closed.
    if(module==ExistingModule::SamePath)return load(false);
    return checkNative()&&load(true);
}
bool AttachPackage(HANDLE process,DWORD pid,const Package& package) {
    std::uintptr_t image=0;const auto* profile=ProcessProfile(process,image);
    if(!profile)return false;
    return AttachVerifiedModule([&]{return InspectModule(pid,package.module);},
        [&]{return NativeProcess(process,*profile,image);},
        [&](bool allowNewLoad){return LoadPackage(process,pid,package,allowNewLoad);});
}

void PrintReady() {
    std::puts("ContractsVR.dll loaded. Check ContractsVR-status.json beside this launcher.");
    std::puts("F9 toggles Meta headset output. VR starts automatically when AutoStart=1 in vr.ini.");
}

int SelfTest() {
    const bool ok=ParsePid(L"42")==42&&ParsePid(L"0")==0&&ParsePid(L"-1")==0&&
        ParsePid(L"+42")==0&&ParsePid(L"42junk")==0&&ParsePid(L"4294967296")==0&&
        SamePath(L"C:\\VR\\ContractsVR.dll",L"c:/vr/contractsvr.dll")&&
        SamePath(L"\\\\?\\C:\\VR\\ContractsVR.dll",L"C:\\VR\\ContractsVR.dll")&&
        !SamePath(L"C:\\old\\ContractsVR.dll",L"C:\\VR\\ContractsVR.dll");
    std::puts(ok?"Launcher PID/path tests passed; no game or VR runtime opened.":"Launcher PID/path tests failed.");
    return ok?0:12;
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc==2&&wcscmp(argv[1],L"--self-test")==0)return SelfTest();
    if(argc==2&&(wcscmp(argv[1],L"--help")==0||wcscmp(argv[1],L"-h")==0)) {
        std::puts("Usage: LaunchVR.exe [--attach PID | --self-test] \"<game-folder>\\HitmanContracts.exe\"\nThe DLL loads only when the game EXE hash matches the supported build.");return 0;
    }
    if(argc==2&&wcscmp(argv[1],L"--check-vr")==0) {
        std::puts("Use ContractsVRHost.exe --check for the headset check.");return 0;
    }
    Package package{};
    if(argc==3&&wcscmp(argv[1],L"--attach")==0) {
        const DWORD pid=ParsePid(argv[2]);
        if(!pid){std::puts("--attach requires a positive numeric process ID.");return 1;}
        if(!FindPackage(package))return 3;
        HANDLE process=OpenProcess(SYNCHRONIZE|PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ,FALSE,pid);
        if(!process){std::printf("OpenProcess failed: %lu\n",GetLastError());return 1;}
        const bool ok=AttachPackage(process,pid,package);CloseHandle(process);
        if(ok)PrintReady();
        return ok?0:7;
    }
    if(argc!=2){std::puts("Use LaunchVR.exe --help for launch options.");return 1;}
    wchar_t exe[MAX_PATH]{};
    const DWORD length=GetFullPathNameW(argv[1],MAX_PATH,exe,nullptr);
    if(!length||length>=MAX_PATH)return 1;
    char digest[65]{};
    if(!HashFile(exe,digest)||!ContractsProfile::Identify(digest)) {
        std::printf("Unsupported EXE. SHA256: %s\nNo game launched or patched.\n",digest);return 2;
    }
    if(!FindPackage(package))return 3;
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(snapshot==INVALID_HANDLE_VALUE){std::puts("Cannot inspect running processes.");return 8;}
    bool running=false;
    if(Process32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szExeFile,L"HitmanContracts.exe")==0){running=true;break;}
    }while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);
    if(running){std::puts("Hitman Contracts is already running. Close it before launching this package, or use --attach PID for the same build.");return 8;}
    HANDLE legacyMutex=OpenMutexW(SYNCHRONIZE,FALSE,L"Hitboy");
    const DWORD mutexError=legacyMutex?ERROR_SUCCESS:GetLastError();
    if(legacyMutex)CloseHandle(legacyMutex);
    if(legacyMutex||mutexError==ERROR_ACCESS_DENIED){
        std::puts("Another Hitman game is using the shared legacy Hitboy instance name. Close Blood Money or Hitman 2 before launching Contracts VR.");return 9;
    }
    wchar_t dir[MAX_PATH]{};wcscpy(dir,exe);wchar_t* tail=wcsrchr(dir,L'\\');
    if(!tail)return 1;*tail=0;
    std::wstring command=L"\""+std::wstring(exe)+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,0,nullptr,dir,&si,&pi)) {
        std::printf("CreateProcess failed: %lu\n",GetLastError());return 4;
    }
    CloseHandle(pi.hThread);WaitForInputIdle(pi.hProcess,15000);
    Sleep(2000); // let the game finish early single-threaded startup first
    if(!Running(pi.hProcess)){
        CloseHandle(pi.hProcess);std::puts("The game exited during startup; no replacement Steam process was attached. See the game/Steam startup error.");return 10;
    }
    if(!SupportedProcess(pi.hProcess)){CloseHandle(pi.hProcess);return 2;}
    const bool ok=LoadPackage(pi.hProcess,pi.dwProcessId,package);CloseHandle(pi.hProcess);
    if(!ok)return 7;
    PrintReady();return 0;
}

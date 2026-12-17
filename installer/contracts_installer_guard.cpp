#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <cwchar>
#include <string>

// Installer preflight only. Never injects, changes input, or closes a process.
static std::wstring Full(const std::wstring& path) {
    wchar_t output[32768]{};
    const DWORD size=GetFullPathNameW(path.c_str(),32768,output,nullptr);
    if(!size||size>=32768)return {};
    std::wstring value(output,size);
    for(auto& ch:value)if(ch==L'/')ch=L'\\';
    while(value.size()>3&&value.back()==L'\\')value.pop_back();
    return value;
}
static bool Under(const std::wstring& path,const std::wstring& folder) {
    return path.size()>folder.size()&&_wcsnicmp(path.c_str(),folder.c_str(),folder.size())==0&&path[folder.size()]==L'\\';
}
static bool Relevant(const wchar_t* name) {
    for(const wchar_t* candidate:{L"HitmanContracts.exe",L"ContractsVR.exe",L"ContractsVRHost.exe",L"ContractsOpenXRHost.exe",L"LaunchVR.exe",L"ContractsVRSetupGuard.exe"})
        if(_wcsicmp(name,candidate)==0)return true;
    return false;
}
static int Check(const wchar_t* requested) {
    const std::wstring input=requested;
    if(input.size()<3||input.find_first_of(L"\r\n\"")!=std::wstring::npos||
       !((input[1]==L':'&&(input[2]==L'\\'||input[2]==L'/'))||input.substr(0,2)==L"\\\\"))return 5;
    const auto folder=Full(input);if(folder.empty())return 5;
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return 5;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);int result=0;
    if(!Process32FirstW(snapshot,&entry)){CloseHandle(snapshot);return 5;}
    do {
        if(entry.th32ProcessID==GetCurrentProcessId()||!Relevant(entry.szExeFile))continue;
        const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ProcessID);
        if(!process){if(GetLastError()!=ERROR_INVALID_PARAMETER)result=5;continue;}
        wchar_t image[32768]{};DWORD length=32768;
        if(!QueryFullProcessImageNameW(process,0,image,&length)) {
            if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
            CloseHandle(process);continue;
        }
        const auto path=Full(image);
        if(path.empty()){CloseHandle(process);result=5;continue;}
        if(Under(path,folder)){CloseHandle(process);result=4;break;}
        if(_wcsicmp(entry.szExeFile,L"HitmanContracts.exe")==0) {
            HANDLE modules=INVALID_HANDLE_VALUE;
            for(int attempt=0;attempt<8;++attempt) {
                modules=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,entry.th32ProcessID);
                if(modules!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;
                Sleep(1);
            }
            if(modules==INVALID_HANDLE_VALUE){if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;}
            else {
                MODULEENTRY32W module{};module.dwSize=sizeof(module);
                if(!Module32FirstW(modules,&module)){if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;}
                else {
                    do {
                        const auto modulePath=Full(module.szExePath);
                        if(modulePath.empty()){result=5;continue;}
                        if(Under(modulePath,folder)){result=4;break;}
                    }while(Module32NextW(modules,&module));
                    if(result!=4&&GetLastError()!=ERROR_NO_MORE_FILES&&WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
                }
                CloseHandle(modules);
            }
        }
        CloseHandle(process);if(result==4)break;
    }while(Process32NextW(snapshot,&entry));
    if(result!=4&&GetLastError()!=ERROR_NO_MORE_FILES)result=5;
    CloseHandle(snapshot);return result;
}
int wmain(int count,wchar_t** arguments) {
    if(count==3&&std::wcscmp(arguments[1],L"--check-install-path")==0)return Check(arguments[2]);
    // Isolated smoke fixtures use an event instead of terminating a test process.
    if(count==3&&std::wcscmp(arguments[1],L"--hold-test-event")==0) {
        const HANDLE event=OpenEventW(SYNCHRONIZE,FALSE,arguments[2]);if(!event)return 5;
        const DWORD result=WaitForSingleObject(event,300000);CloseHandle(event);
        return result==WAIT_OBJECT_0?0:5;
    }
    return 5;
}

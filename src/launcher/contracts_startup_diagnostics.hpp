#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cwchar>

// A small, local technical journal. No dumps, absolute addresses, paths,
// command lines, account names or exception strings are written. The observer
// always continues exception dispatch; a first-chance event is not proof of a
// crash. Use a separate handle so a fault while the normal log is locked does
// not deadlock the game's exception handler.
namespace ContractsStartupDiagnostics {
inline HANDLE journal=INVALID_HANDLE_VALUE;
inline PVOID observer=nullptr;
inline SRWLOCK journalLock=SRWLOCK_INIT;
inline std::atomic<const char*> stage{"startup"};
inline std::atomic<unsigned> exceptions{0};
using ProcessMemory=BOOL(WINAPI*)(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
using MappedName=DWORD(WINAPI*)(HANDLE,LPVOID,LPWSTR,DWORD);
inline ProcessMemory processMemory=nullptr;
inline MappedName mappedName=nullptr;

inline const char* Module(const wchar_t* path){
    if(!path)return "unknown";
    const wchar_t* name=path;for(const auto* p=path;*p;++p)if(*p==L'\\'||*p==L'/')name=p+1;
    struct Entry{const wchar_t* wide;const char* narrow;};
    constexpr Entry names[]={
        {L"HitmanContracts.exe","HitmanContracts.exe"},{L"ContractsVR.dll","ContractsVR.dll"},
        {L"ContractsVRAudio.dll","ContractsVRAudio.dll"},{L"d3d8.dll","d3d8.dll"},
        {L"d3d9.dll","d3d9.dll"},{L"wined3d.dll","wined3d.dll"},{L"vulkan-1.dll","vulkan-1.dll"},
        {L"ntdll.dll","ntdll.dll"},{L"kernelbase.dll","kernelbase.dll"},{L"kernel32.dll","kernel32.dll"},
        {L"nvoglv32.dll","nvoglv32.dll"},{L"nvwgf2um.dll","nvwgf2um.dll"},{L"nvd3dum.dll","nvd3dum.dll"},
        {L"nv-vk32.dll","nv-vk32.dll"},{L"amdvlk32.dll","amdvlk32.dll"},{L"atidxx32.dll","atidxx32.dll"},
        {L"igc32.dll","igc32.dll"},{L"igdumdim32.dll","igdumdim32.dll"}};
    for(const auto& entry:names)if(!_wcsicmp(name,entry.wide))return entry.narrow;
    return "other-module";
}
struct AddressSpace {
    std::uint64_t availableMiB=0,privateMiB=0;
};
inline AddressSpace ReadAddressSpace(){
    MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);GlobalMemoryStatusEx(&memory);
    PROCESS_MEMORY_COUNTERS_EX process{};process.cb=sizeof(process);
    if(processMemory)processMemory(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&process),sizeof(process));
    return {memory.ullAvailVirtual>>20,process.PrivateUsage>>20};
}
inline void Record(const char* event,DWORD code=0,unsigned operation=0,const void* instruction=nullptr){
    if(journal==INVALID_HANDLE_VALUE||!TryAcquireSRWLockExclusive(&journalLock))return;
    const DWORD savedError=GetLastError();
    MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);GlobalMemoryStatusEx(&memory);
    PROCESS_MEMORY_COUNTERS_EX process{};process.cb=sizeof(process);
    if(processMemory)processMemory(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&process),sizeof(process));
    MEMORY_BASIC_INFORMATION region{};std::uintptr_t rva=0;const char* module="unknown";
    if(instruction&&VirtualQuery(instruction,&region,sizeof(region))&&region.Type==MEM_IMAGE){
        rva=reinterpret_cast<std::uintptr_t>(instruction)-reinterpret_cast<std::uintptr_t>(region.AllocationBase);
        wchar_t name[1024]{};
        if(mappedName&&mappedName(GetCurrentProcess(),region.AllocationBase,name,1023))module=Module(name);
    }
    char line[768]{};
    const int count=std::snprintf(line,sizeof(line),
        "{\"event\":\"%s\",\"stage\":\"%s\",\"tick\":%lu,\"code\":\"0x%08lx\",\"operation\":%u,\"module\":\"%s\",\"rva\":%llu,"
        "\"availablePhysicalMiB\":%llu,\"availableCommitMiB\":%llu,\"availableVirtualMiB\":%llu,\"privateMiB\":%llu}\n",
        event,stage.load(),GetTickCount(),code,operation,module,static_cast<unsigned long long>(rva),
        memory.ullAvailPhys>>20,memory.ullAvailPageFile>>20,memory.ullAvailVirtual>>20,
        static_cast<unsigned long long>(process.PrivateUsage)>>20);
    if(count>0&&count<static_cast<int>(sizeof(line))){DWORD wrote=0;WriteFile(journal,line,static_cast<DWORD>(count),&wrote,nullptr);FlushFileBuffers(journal);}
    ReleaseSRWLockExclusive(&journalLock);SetLastError(savedError);
}
inline LONG CALLBACK Observe(EXCEPTION_POINTERS* info){
    if(!info||!info->ExceptionRecord)return EXCEPTION_CONTINUE_SEARCH;
    const auto& fault=*info->ExceptionRecord;
    if(fault.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION&&fault.ExceptionCode!=EXCEPTION_ILLEGAL_INSTRUCTION&&
       fault.ExceptionCode!=EXCEPTION_INT_DIVIDE_BY_ZERO&&fault.ExceptionCode!=0xc0000017u)return EXCEPTION_CONTINUE_SEARCH;
    if(exceptions.fetch_add(1)<8)Record("exception-observed",fault.ExceptionCode,
        fault.ExceptionCode==EXCEPTION_ACCESS_VIOLATION&&fault.NumberParameters?static_cast<unsigned>(fault.ExceptionInformation[0]):0,
        fault.ExceptionAddress);
    return EXCEPTION_CONTINUE_SEARCH;
}
inline bool Initialize(const wchar_t* path){
    if(journal!=INVALID_HANDLE_VALUE)return true;
    const auto kernel=GetModuleHandleW(L"kernel32.dll");
    processMemory=reinterpret_cast<ProcessMemory>(GetProcAddress(kernel,"K32GetProcessMemoryInfo"));
    mappedName=reinterpret_cast<MappedName>(GetProcAddress(kernel,"K32GetMappedFileNameW"));
    journal=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(journal==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};if(GetFileSizeEx(journal,&size)&&size.QuadPart>1024*1024){CloseHandle(journal);
        journal=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);}
    if(journal==INVALID_HANDLE_VALUE)return false;
    observer=AddVectoredExceptionHandler(0,Observe);Record("session");return true;
}
inline void Stage(const char* value){stage=value;Record("stage");}
inline void Result(DWORD value){Record("result",value);}
inline void Shutdown(){if(observer){RemoveVectoredExceptionHandler(observer);observer=nullptr;}if(journal!=INVALID_HANDLE_VALUE){CloseHandle(journal);journal=INVALID_HANDLE_VALUE;}}
}

#include "launcher/contracts_connection.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks=0;std::vector<std::wstring> files,folders;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
void Directory(const std::wstring& path){Check(CreateDirectoryW(path.c_str(),nullptr)!=FALSE,"create isolated discovery directory");folders.push_back(path);}
void Write(const std::wstring& path,const std::string& text){HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);Check(file!=INVALID_HANDLE_VALUE,"open private fixture");DWORD n=0;Check(WriteFile(file,text.data(),static_cast<DWORD>(text.size()),&n,nullptr)&&n==text.size(),"write private fixture");Check(CloseHandle(file)!=FALSE,"close fixture");bool known=false;for(const auto& old:files)known|=old==path;if(!known)files.push_back(path);}
std::string UTF8(const std::wstring& text){const auto n=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);std::string value(n,'\0');if(n)WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),value.data(),n,nullptr,nullptr);return value;}
std::string Quote(const std::wstring& text){std::string result="\"";for(const auto c:UTF8(text)){if(c=='\\'||c=='"')result+='\\';result+=c;}return result+'"';}
void PE(const std::wstring& path,bool x64=true){IMAGE_DOS_HEADER dos{};dos.e_magic=IMAGE_DOS_SIGNATURE;dos.e_lfanew=128;IMAGE_NT_HEADERS64 nt{};nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=x64?IMAGE_FILE_MACHINE_AMD64:IMAGE_FILE_MACHINE_I386;nt.OptionalHeader.Magic=x64?IMAGE_NT_OPTIONAL_HDR64_MAGIC:IMAGE_NT_OPTIONAL_HDR32_MAGIC;std::string value(128+sizeof(nt),'\0');std::memcpy(value.data(),&dos,sizeof(dos));std::memcpy(value.data()+128,&nt,sizeof(nt));Write(path,value);}
void Runtime(const std::wstring& folder,const std::wstring& name){PE(folder+L"\\runtime.dll");Write(folder+L"\\"+name,"{\"file_format_version\":\"1.0.0\",\"runtime\":{\"library_path\":\"runtime.dll\"}}");}
}
int main(){
    using namespace ContractsConnection;
    wchar_t temp[32768]{};Check(GetTempPathW(32768,temp)!=0,"temporary fixture parent");const auto folder=std::wstring(temp)+L"Contracts-connections-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount());Directory(folder);
    for(auto mode:Modes)Check(Parse(Name(mode))==mode&&std::wcslen(Label(mode))>3,"five canonical profiles parse and have real UI labels");
    Check(Parse(L"META-LINK")==Mode::Meta&&Parse(L"vdxr")==Mode::VDXR,"legacy and case-insensitive profile values");Check(Parse(L"garbage")==Mode::Invalid&&Parse(L"")==Mode::Invalid,"unknown profiles never silently select Meta");
    Runtime(folder,L"runtime.json");const auto manifest=folder+L"\\runtime.json",library=folder+L"\\runtime.dll";std::wstring error;
    Check(ValidateRuntime(manifest,error),"valid x64 runtime manifest accepted without loading its DLL");
    Check(!ValidateRuntime(L"runtime.json",error)&&!error.empty(),"relative manifest rejected");PE(library,false);Check(!ValidateRuntime(manifest,error),"x86 runtime rejected by x64 host policy");PE(library);
    for(const std::string invalid:{"{\"runtime\":{\"library_path\":\"runtime.dll\"},}","{\"runtime\":{\"library_path\":false}}","{\"runtime\":{\"library_path\":\"runtime.dll\",\"library_path\":\"runtime.dll\"}}","{\"runtime\":{\"library_path\":\"missing.dll\"}}","{\"runtime\":{\"library_path\":\"runtime.dll\"}} trailing"}){Write(manifest,invalid);Check(!ValidateRuntime(manifest,error),"malformed/ambiguous/missing runtime rejected");}
    Runtime(folder,L"runtime.json");
    Choice choice;Check(Resolve(Mode::Meta,L"",false,choice,error)&&choice.mode==Mode::Meta,"explicit Meta remains Meta and reports its own readiness separately");
    Check(Resolve(Mode::Auto,L"",true,choice,error)&&choice.mode==Mode::Meta,"Auto prefers a working Meta headset");
    for(auto mode:{Mode::VDXR,Mode::SteamVR,Mode::OpenXR})Check(Resolve(mode,manifest,true,choice,error)&&choice.mode==mode&&choice.runtimeJson==manifest,"explicit runtime never falls back to a working Meta session");
    Check(!Resolve(Mode::VDXR,manifest+L"\nInjected",false,choice,error),"runtime path injection fails before process creation");Check(!Resolve(Mode::Invalid,manifest,true,choice,error),"invalid mode cannot inherit a usable runtime");
    const auto program=folder+L"\\Program Files",streamer=program+L"\\Virtual Desktop Streamer",openxr=streamer+L"\\OpenXR";Directory(program);Directory(streamer);Directory(openxr);Runtime(openxr,L"virtualdesktop-openxr.json");
    DiscoverySources sources;sources.programFolders={program};Check(DiscoverRuntime(Mode::VDXR,sources)==openxr+L"\\virtualdesktop-openxr.json","VDXR is discovered in installed Streamer path with no Meta files");
    const auto steam=folder+L"\\Steam",apps=steam+L"\\steamapps",second=folder+L"\\Other Library",secondApps=second+L"\\steamapps",common=secondApps+L"\\common",steamvr=common+L"\\SteamVR";
    for(const auto& path:{steam,apps,second,secondApps,common,steamvr})Directory(path);Runtime(steamvr,L"steamxr_win64.json");
    Write(apps+L"\\libraryfolders.vdf","\"libraryfolders\" {\"1\" {\"path\" "+Quote(second)+"}}\n");sources.steamRoots={steam};
    Check(DiscoverRuntime(Mode::SteamVR,sources)==steamvr+L"\\steamxr_win64.json","SteamVR discovery follows additional Steam libraries");
    wchar_t oldRuntime[32768]{};const auto oldLength=GetEnvironmentVariableW(L"XR_RUNTIME_JSON",oldRuntime,32768);Check(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",(openxr+L"\\virtualdesktop-openxr.json").c_str())!=FALSE,"private inherited stale override");
    sources.activeRuntime=manifest;Check(DiscoverRuntime(Mode::OpenXR,sources)==manifest,"blank explicit OpenXR selection follows ActiveRuntime and ignores inherited unrelated valid JSON");
    sources.activeRuntime.clear();Check(DiscoverRuntime(Mode::OpenXR,sources).empty(),"missing system runtime does not silently load inherited override");
    Check(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",oldLength?oldRuntime:nullptr)!=FALSE,"restore process environment");
    for(auto at=files.rbegin();at!=files.rend();++at)Check(DeleteFileW(at->c_str())!=FALSE,"remove private fixture file");for(auto at=folders.rbegin();at!=folders.rend();++at)Check(RemoveDirectoryW(at->c_str())!=FALSE,"remove empty private fixture directory");
    std::printf("Contracts connection profiles: %u checks passed; isolated x64 manifests, VDXR/Steam libraries, stale override and explicit routing.\n",checks);
}

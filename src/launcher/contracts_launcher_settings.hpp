#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <cstring>
#include <string>
#include <vector>
#include "contracts_connection.hpp"
#include "contracts_game_discovery.hpp"

namespace ContractsLauncherSettings {
struct File {std::wstring name,text;std::string bytes;bool existed=false;enum class Encoding{Utf8,Utf8Bom,Utf16,Ansi} encoding=Encoding::Utf8;};
inline std::wstring DefaultGameExe(){
    return ContractsGameDiscovery::Discover();
}
struct State {
    std::wstring folder,gameExe=DefaultGameExe(),connection=L"auto",runtimeJson,audioDevice=L"auto",gameResolution;
    bool dxvk=false,originalWgc=false,openGL=false,allowExperimentalOpenGL=false,on12=false,allowExperimentalOn12=false;unsigned renderWidth=0,renderHeight=0;
    int cheats=-1,missionSelect=-1; // -1 follows the actual game INI; 0/1 are explicit saved intents.
    std::array<File,2> files{};
    bool loaded=false;
};
inline std::wstring Path(const std::wstring& folder,const std::wstring& name){return folder+(folder.empty()||folder.back()==L'\\'?L"":L"\\")+name;}
inline std::wstring Trim(std::wstring value){const auto first=value.find_first_not_of(L" \t\r\n");if(first==std::wstring::npos)return {};return value.substr(first,value.find_last_not_of(L" \t\r\n")-first+1);}
inline bool Same(const std::wstring& a,const std::wstring& b){return _wcsicmp(a.c_str(),b.c_str())==0;}
inline bool Bytes(HANDLE file,std::string& bytes){LARGE_INTEGER size{};if(!GetFileSizeEx(file,&size)||size.QuadPart<0||size.QuadPart>4*1024*1024)return false;bytes.resize(static_cast<size_t>(size.QuadPart));DWORD got=0;return !size.QuadPart||(ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&got,nullptr)&&got==bytes.size());}
inline bool Decode(File& file){
    const auto& bytes=file.bytes;
    if(bytes.size()>=2&&static_cast<unsigned char>(bytes[0])==0xff&&static_cast<unsigned char>(bytes[1])==0xfe){
        if(bytes.size()%2)return false;file.encoding=File::Encoding::Utf16;
        file.text.resize((bytes.size()-2)/2);if(!file.text.empty())std::memcpy(file.text.data(),bytes.data()+2,bytes.size()-2);return true;
    }
    size_t offset=0;file.encoding=File::Encoding::Utf8;
    if(bytes.size()>=3&&bytes.compare(0,3,"\xef\xbb\xbf")==0){offset=3;file.encoding=File::Encoding::Utf8Bom;}
    if(bytes.size()==offset){file.text.clear();return true;}
    UINT page=CP_UTF8;int count=MultiByteToWideChar(page,MB_ERR_INVALID_CHARS,bytes.data()+offset,static_cast<int>(bytes.size()-offset),nullptr,0);
    if(!count){page=CP_ACP;file.encoding=File::Encoding::Ansi;count=MultiByteToWideChar(page,0,bytes.data()+offset,static_cast<int>(bytes.size()-offset),nullptr,0);}
    if(!count)return false;file.text.resize(count);return MultiByteToWideChar(page,0,bytes.data()+offset,static_cast<int>(bytes.size()-offset),file.text.data(),count)==count;
}
inline bool Encode(const File& file,std::string& bytes){
    if(file.encoding==File::Encoding::Utf16){bytes="\xff\xfe";bytes.append(reinterpret_cast<const char*>(file.text.data()),file.text.size()*sizeof(wchar_t));return true;}
    const UINT page=file.encoding==File::Encoding::Ansi?CP_ACP:CP_UTF8;
    if(file.text.empty()){bytes.clear();return true;}
    BOOL replaced=FALSE;BOOL* defaultCharacter=page==CP_ACP?&replaced:nullptr;
    const int count=WideCharToMultiByte(page,0,file.text.data(),static_cast<int>(file.text.size()),nullptr,0,nullptr,defaultCharacter);
    if(count<=0||replaced)return false;bytes.resize(count);
    if(WideCharToMultiByte(page,0,file.text.data(),static_cast<int>(file.text.size()),bytes.data(),count,nullptr,defaultCharacter)!=count||replaced)return false;
    if(file.encoding==File::Encoding::Utf8Bom)bytes.insert(0,"\xef\xbb\xbf");return true;
}
inline std::wstring Read(const File& file,const std::wstring& section,const std::wstring& key,const std::wstring& fallback){
    bool inside=false;
    for(size_t at=0;at<file.text.size();){const auto end=file.text.find(L'\n',at);auto line=Trim(file.text.substr(at,end==std::wstring::npos?std::wstring::npos:end-at));at=end==std::wstring::npos?file.text.size():end+1;
        if(line.empty()||line[0]==L';'||line[0]==L'#')continue;
        if(line.front()==L'['&&line.find(L']')!=std::wstring::npos){if(inside)return fallback;inside=Same(Trim(line.substr(1,line.find(L']')-1)),section);continue;}
        const auto equal=line.find(L'=');if(inside&&equal!=std::wstring::npos&&Same(Trim(line.substr(0,equal)),key)){auto value=Trim(line.substr(equal+1));if(value.size()>1&&value.front()==L'"'&&value.back()==L'"')value=value.substr(1,value.size()-2);return value;}
    }return fallback;
}
inline int Integer(const File& file,const wchar_t* section,const wchar_t* key,int fallback){const auto text=Read(file,section,key,L"");wchar_t* end=nullptr;const long value=std::wcstol(text.c_str(),&end,10);return !text.empty()&&end!=text.c_str()&&value>=-1000000&&value<=1000000?static_cast<int>(value):fallback;}
inline bool Scalar(const std::wstring& value){return value.find_first_of(L"\r\n\0",0,3)==std::wstring::npos;}
inline void Patch(File& file,const std::wstring& section,const std::wstring& key,const std::wstring& value){
    const auto newline=file.text.find(L"\r\n")!=std::wstring::npos?L"\r\n":L"\n";bool inside=false;size_t insert=file.text.size();
    for(size_t at=0;at<file.text.size();){const auto end=file.text.find(L'\n',at);const auto length=end==std::wstring::npos?file.text.size()-at:end-at;auto line=Trim(file.text.substr(at,length));
        if(!line.empty()&&line.front()==L'['&&line.find(L']')!=std::wstring::npos){if(inside){insert=at;break;}inside=Same(Trim(line.substr(1,line.find(L']')-1)),section);}
        else if(inside){const auto equal=file.text.find(L'=',at);if(equal<at+length&&Same(Trim(file.text.substr(at,equal-at)),key)){
                size_t contentEnd=at+length;if(contentEnd>at&&file.text[contentEnd-1]==L'\r')--contentEnd;
                file.text.replace(equal+1,contentEnd-equal-1,value);return;
            }}
        at=end==std::wstring::npos?file.text.size():end+1;
    }
    std::wstring addition=key+L"="+value+newline;
    if(inside){if(insert&&file.text[insert-1]!=L'\n')addition=newline+addition;file.text.insert(insert,addition);}
    else {if(!file.text.empty()&&file.text.back()!=L'\n')file.text+=newline;file.text+=L"["+section+L"]"+newline+addition;}
}
inline bool Load(const std::wstring& folder,State& state,std::wstring& error){
    State next;next.folder=folder;const wchar_t* names[]={L"vr.ini",L"launcher.ini"};
    for(size_t i=0;i<next.files.size();++i){auto& file=next.files[i];file.name=names[i];HANDLE handle=CreateFileW(Path(folder,file.name).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        if(handle==INVALID_HANDLE_VALUE){if(GetLastError()!=ERROR_FILE_NOT_FOUND){error=L"Could not read "+file.name;return false;}if(i==0){error=L"Missing from the launcher folder: "+file.name;return false;}file.encoding=File::Encoding::Utf16;continue;}
        file.existed=true;const bool okay=Bytes(handle,file.bytes);CloseHandle(handle);if(!okay||!Decode(file)){error=L"Invalid or oversized file: "+file.name;return false;}
    }
    const auto& preferences=next.files[1];
    next.gameExe=Read(preferences,L"Launcher",L"GameExe",next.gameExe);
    next.gameResolution=Read(preferences,L"Launcher",L"GameResolution",L"");
    if(next.gameExe.empty())next.gameExe=DefaultGameExe();
    if(Same(Read(preferences,L"Launcher",L"GameOptionsExe",L""),next.gameExe)){
        next.cheats=Integer(preferences,L"Launcher",L"GameCheats",-1);
        next.missionSelect=Integer(preferences,L"Launcher",L"GameMissionSelect",-1);
        if(next.cheats < -1 || next.cheats > 1 || next.missionSelect < -1 || next.missionSelect > 1){error=L"Invalid saved game options. Reopen settings and select the intended options.";return false;}
    }
    const auto connection=Read(preferences,L"Launcher",L"Connection",Read(next.files[0],L"VR",L"Backend",L"Auto"));
    const auto mode=ContractsConnection::Parse(connection);
    if(mode==ContractsConnection::Mode::Invalid){error=L"An unknown connection profile is configured. Choose a supported profile.";return false;}
    next.connection=ContractsConnection::Name(mode);
    next.runtimeJson=Read(next.files[0],L"VR",L"OpenXRRuntimeJson",L"");
    // Resolution belongs to the game; audio belongs to the selected HMD.
    next.audioDevice=L"auto";
    const auto bundle=Path(folder,L"renderer-on12-x86\\d3d8.dll");
    const auto probe=Path(folder,L"renderer-on12-x86\\CheckOn12.exe");
    const bool bundledOn12=GetFileAttributesW(bundle.c_str())!=INVALID_FILE_ATTRIBUTES&&
        GetFileAttributesW(probe.c_str())!=INVALID_FILE_ATTRIBUTES;
    next.allowExperimentalOn12=Integer(preferences,L"Launcher",L"ExperimentalOn12",bundledOn12?1:0)==1;
    const auto renderer=Read(preferences,L"Launcher",L"Renderer",next.allowExperimentalOn12?L"on12":L"original");
    if(!Same(renderer,L"dxvk")&&!Same(renderer,L"original")&&!Same(renderer,L"original-wgc")&&!Same(renderer,L"wined3d")&&!Same(renderer,L"legacy")&&!Same(renderer,L"opengl")&&!Same(renderer,L"on12")){error=L"Unknown renderer. Choose a renderer in settings.";return false;}
    next.allowExperimentalOpenGL=Integer(preferences,L"Launcher",L"ExperimentalOpenGL",0)==1;
    next.dxvk=Same(renderer,L"dxvk");next.originalWgc=Same(renderer,L"original-wgc");next.openGL=next.allowExperimentalOpenGL&&Same(renderer,L"opengl");
    next.on12=next.allowExperimentalOn12&&Same(renderer,L"on12");
    next.renderWidth=0;next.renderHeight=0;
    next.loaded=true;state=next;error.clear();return true;
}
inline bool Save(State& state,std::wstring& error){
    if(!state.loaded){error=L"Settings have not been loaded yet.";return false;}
    if(!Scalar(state.gameExe)||state.gameExe.empty()){error=L"Invalid game path.";return false;}
    if(state.cheats < -1 || state.cheats > 1 || state.missionSelect < -1 || state.missionSelect > 1){error=L"Invalid game options.";return false;}
    const auto mode=ContractsConnection::Parse(state.connection);
    if(mode==ContractsConnection::Mode::Invalid){error=L"Select an available headset connection profile.";return false;}
    auto runtimeJson=state.runtimeJson;
    if(!ContractsConnection::IsOpenXR(mode))runtimeJson.clear();
    else if(runtimeJson.empty()&&mode!=ContractsConnection::Mode::OpenXR)runtimeJson=ContractsConnection::DiscoverRuntime(mode);
    if(ContractsConnection::IsOpenXR(mode)&&mode!=ContractsConnection::Mode::OpenXR&&runtimeJson.empty()){error=L"The selected runtime was not found. Install its PC software or select its 64-bit JSON manifest.";return false;}
    if(!runtimeJson.empty()&&!ContractsConnection::ValidateRuntime(runtimeJson,error))return false;
    auto files=state.files;
    auto& preferences=files[1];
    Patch(preferences,L"Launcher",L"GameExe",state.gameExe);Patch(preferences,L"Launcher",L"Connection",ContractsConnection::Name(mode));
    Patch(preferences,L"Launcher",L"GameOptionsExe",state.gameExe);
    Patch(preferences,L"Launcher",L"GameCheats",std::to_wstring(state.cheats));Patch(preferences,L"Launcher",L"GameMissionSelect",std::to_wstring(state.missionSelect));
    Patch(files[0],L"VR",L"Backend",mode==ContractsConnection::Mode::Meta?L"Meta":mode==ContractsConnection::Mode::Auto?L"Auto":L"OpenXR");
    Patch(files[0],L"VR",L"OpenXRRuntimeJson",runtimeJson);Patch(preferences,L"Launcher",L"AudioDevice",L"auto");
    Patch(preferences,L"Launcher",L"Renderer",state.on12?L"on12":state.openGL?L"opengl":state.dxvk?L"dxvk":state.originalWgc?L"original-wgc":L"original");
    Patch(preferences,L"Launcher",L"Width",L"0");Patch(preferences,L"Launcher",L"Height",L"0");
    std::array<std::string,2> bytes{};std::array<HANDLE,2> handles{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE};std::array<bool,2> created{};
    auto release=[&]{for(auto& handle:handles)if(handle!=INVALID_HANDLE_VALUE){CloseHandle(handle);handle=INVALID_HANDLE_VALUE;}};
    for(size_t i=0;i<files.size();++i){if(!Encode(files[i],bytes[i])){error=L"Could not save text using the encoding of "+files[i].name;release();return false;}if(bytes[i]==state.files[i].bytes&&state.files[i].existed)continue;
        handles[i]=CreateFileW(Path(state.folder,files[i].name).c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,nullptr,state.files[i].existed?OPEN_EXISTING:CREATE_NEW,0,nullptr);
        if(handles[i]==INVALID_HANDLE_VALUE){error=L"Could not open for writing: "+files[i].name;release();return false;}created[i]=!state.files[i].existed;
        std::string current;if(!Bytes(handles[i],current)||current!=state.files[i].bytes){error=L"File "+files[i].name+L" was edited by another application. Close and reopen settings.";release();for(size_t j=0;j<files.size();++j)if(created[j])DeleteFileW(Path(state.folder,files[j].name).c_str());return false;}
    }
    auto write=[](HANDLE handle,const std::string& data){LARGE_INTEGER zero{};DWORD wrote=0;return SetFilePointerEx(handle,zero,nullptr,FILE_BEGIN)&&WriteFile(handle,data.data(),static_cast<DWORD>(data.size()),&wrote,nullptr)&&wrote==data.size()&&SetEndOfFile(handle)&&FlushFileBuffers(handle);};
    for(size_t i=0;i<files.size();++i)if(handles[i]!=INVALID_HANDLE_VALUE&&!write(handles[i],bytes[i])){
        for(size_t j=0;j<=i;++j)if(handles[j]!=INVALID_HANDLE_VALUE&&!created[j])write(handles[j],state.files[j].bytes);
        error=L"Could not write "+files[i].name+L". Check permissions and available disk space.";release();for(size_t j=0;j<files.size();++j)if(created[j])DeleteFileW(Path(state.folder,files[j].name).c_str());return false;
    }
    release();return Load(state.folder,state,error);
}
}

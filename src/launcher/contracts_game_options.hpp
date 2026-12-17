#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

// Native game configuration, not executable patches. Steam 1.75 reads
// EnableCheats at414D86 and EnableConsole at414EB6 by KEY PRESENCE; writing
// either key with value0 still enables it. DefaultScene is read at414DFB.
// The original Scenes/AllLevels/LevelMenu.ZIP contains the mission selector.
namespace ContractsGameOptions {
namespace Detail {
inline bool Same(const std::wstring& a,const std::wstring& b){return _wcsicmp(a.c_str(),b.c_str())==0;}
inline std::wstring Parent(const std::wstring& path){const auto i=path.find_last_of(L"\\/");return i==std::wstring::npos?L"":path.substr(0,i);}
inline std::wstring Join(const std::wstring& folder,const wchar_t* name){return folder+(folder.empty()||folder.back()==L'\\'?L"":L"\\")+name;}
inline bool Fail(std::wstring& error,const wchar_t* message){error=message;return false;}
inline bool File(const std::wstring& path){const auto a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_DIRECTORY);}
inline bool Regular(const std::wstring& path){const auto a=GetFileAttributesW(path.c_str());return a==INVALID_FILE_ATTRIBUTES||!(a&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));}
inline std::wstring Trim(const std::wstring& value){const auto i=value.find_first_not_of(L" \t\r\n");return i==std::wstring::npos?L"":value.substr(i,value.find_last_not_of(L" \t\r\n")-i+1);}
struct Text {std::wstring value;std::string bytes;enum Encoding {Utf8,Utf8Bom,Utf16,Ansi} encoding=Utf8;};
inline bool Read(const std::wstring& path,Text& text,std::wstring& error){
    const auto f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return Fail(error,L"Could not read HitmanContracts.ini. Select the game folder and check permissions.");
    LARGE_INTEGER size{};DWORD got=0;const bool sized=GetFileSizeEx(f,&size)&&size.QuadPart>=0&&size.QuadPart<=1024*1024;
    if(sized)text.bytes.resize(static_cast<std::size_t>(size.QuadPart));
    const bool okay=sized&&(text.bytes.empty()||(ReadFile(f,text.bytes.data(),static_cast<DWORD>(text.bytes.size()),&got,nullptr)&&got==text.bytes.size()));CloseHandle(f);
    if(!okay)return Fail(error,L"Game options could not read the complete configuration (maximum1MiB).");
    if(text.bytes.compare(0,2,"\xff\xfe")==0){
        if(text.bytes.size()%2)return Fail(error,L"Invalid UTF-16 game configuration. The file was not changed.");
        text.encoding=Text::Utf16;text.value.resize((text.bytes.size()-2)/2);if(!text.value.empty())std::memcpy(text.value.data(),text.bytes.data()+2,text.bytes.size()-2);
    }else{
        if(text.bytes.compare(0,2,"\xfe\xff")==0)return Fail(error,L"UTF-16 big-endian configuration is not supported. The file was not changed.");
        const std::size_t start=text.bytes.compare(0,3,"\xef\xbb\xbf")==0?3:0;text.encoding=start?Text::Utf8Bom:Text::Utf8;
        if(text.bytes.size()>start){
            UINT page=CP_UTF8;int count=MultiByteToWideChar(page,MB_ERR_INVALID_CHARS,text.bytes.data()+start,static_cast<int>(text.bytes.size()-start),nullptr,0);
            if(!count){page=CP_ACP;text.encoding=Text::Ansi;count=MultiByteToWideChar(page,0,text.bytes.data()+start,static_cast<int>(text.bytes.size()-start),nullptr,0);}
            if(!count)return Fail(error,L"Invalid game configuration text. The file was not changed.");
            text.value.resize(static_cast<std::size_t>(count));MultiByteToWideChar(page,0,text.bytes.data()+start,static_cast<int>(text.bytes.size()-start),text.value.data(),count);
        }
    }
    return text.value.find(L'\0')==std::wstring::npos||Fail(error,L"Game configuration contains an embedded NUL. The file was not changed.");
}
inline bool Encode(const Text& text,std::string& bytes,std::wstring& error){
    if(text.encoding==Text::Utf16){bytes="\xff\xfe";bytes.append(reinterpret_cast<const char*>(text.value.data()),text.value.size()*sizeof(wchar_t));return true;}
    const UINT page=text.encoding==Text::Ansi?CP_ACP:CP_UTF8;BOOL replaced=FALSE;auto* fallback=page==CP_ACP?&replaced:nullptr;
    const int count=WideCharToMultiByte(page,0,text.value.data(),static_cast<int>(text.value.size()),nullptr,0,nullptr,fallback);
    if((!count&&!text.value.empty())||replaced)return Fail(error,L"Could not preserve the game's configuration encoding.");
    bytes.resize(static_cast<std::size_t>(count));if(count)WideCharToMultiByte(page,0,text.value.data(),static_cast<int>(text.value.size()),bytes.data(),count,nullptr,fallback);
    if(text.encoding==Text::Utf8Bom)bytes.insert(0,"\xef\xbb\xbf");return !replaced||Fail(error,L"Could not preserve the game's configuration encoding.");
}
struct Line {std::size_t begin=0,end=0,value=0,valueEnd=0;std::wstring content;};
inline std::vector<Line> Find(const std::wstring& text,const wchar_t* key){
    std::vector<Line> result;const auto length=std::wcslen(key);
    for(std::size_t at=0;at<text.size();){const auto newline=text.find(L'\n',at);const auto end=newline==std::wstring::npos?text.size():newline+1;auto stop=newline==std::wstring::npos?text.size():newline;
        if(stop>at&&text[stop-1]==L'\r')--stop;auto first=at;while(first<stop&&(text[first]==L' '||text[first]==L'\t'))++first;
        if(first+length<=stop&&Same(text.substr(first,length),key)&&(first+length==stop||text[first+length]==L' '||text[first+length]==L'\t'||text[first+length]==L'=')){
            auto value=first+length;while(value<stop&&(text[value]==L' '||text[value]==L'\t'))++value;if(value<stop&&text[value]==L'=')++value;
            while(value<stop&&(text[value]==L' '||text[value]==L'\t'))++value;auto valueEnd=stop;
            if(value<stop&&text[value]==L'"'){const auto quote=text.find(L'"',value+1);if(quote<stop)valueEnd=quote+1;}
            else for(auto c=value;c<stop;++c)if((text[c]==L';'||text[c]==L'#')&&(c==value||text[c-1]==L' '||text[c-1]==L'\t')){valueEnd=c;break;}
            while(valueEnd>value&&(text[valueEnd-1]==L' '||text[valueEnd-1]==L'\t'))--valueEnd;
            auto content=text.substr(value,valueEnd-value);if(content.size()>=2&&content.front()==L'"'&&content.back()==L'"')content=content.substr(1,content.size()-2);
            result.push_back({at,end,value,valueEnd,content});
        }at=end;
    }return result;
}
inline bool Mission(const std::wstring& scene){auto value=scene;std::replace(value.begin(),value.end(),L'/',L'\\');return Same(value,L"AllLevels\\LevelMenu.gms");}
inline void Patch(Text& text,const wchar_t* key,const std::wstring* value){
    const auto lines=Find(text.value,key);const auto eol=text.value.find(L"\r\n")!=std::wstring::npos?L"\r\n":L"\n";
    if(lines.empty()){if(value){if(!text.value.empty()&&text.value.back()!=L'\n')text.value+=eol;text.value+=std::wstring(key)+(Same(key,L"DefaultScene")?L"=":L" ")+*value+eol;}return;}
    for(std::size_t i=lines.size();i-->0;){const auto& line=lines[i];if(!value||i)text.value.erase(line.begin,line.end-line.begin);
        else {auto replacement=*value;
            if(line.value>line.begin&&text.value[line.value-1]!=L' '&&text.value[line.value-1]!=L'\t'&&text.value[line.value-1]!=L'=')replacement.insert(0,Same(key,L"DefaultScene")?L"=":L" ");
            if(line.value==line.valueEnd&&line.value<line.end&&text.value[line.value]!=L'\r'&&text.value[line.value]!=L'\n')replacement+=L" ";text.value.replace(line.value,line.valueEnd-line.value,replacement);}}
}
inline bool Atomic(const std::wstring& path,const std::string& bytes,std::wstring& error){
    if(!Regular(path))return Fail(error,L"A game-options configuration path is a link or directory. The file was not changed.");
    static volatile LONG serial=0;const auto temp=path+L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(InterlockedIncrement(&serial))+L".tmp";
    const auto file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return Fail(error,L"Could not prepare game options. Check folder permissions and disk space.");
    DWORD wrote=0;bool okay=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&wrote,nullptr)&&wrote==bytes.size()&&FlushFileBuffers(file);CloseHandle(file);
    if(okay)okay=MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if(!okay){DeleteFileW(temp.c_str());return Fail(error,L"Could not save game options. Check folder permissions and disk space.");}return true;
}
}
inline bool ParseResolution(const std::wstring& value,unsigned& width,unsigned& height){
    const auto separator=value.find_first_of(L"xX");
    if(separator==std::wstring::npos)return false;
    const auto dimension=[](const std::wstring& text,unsigned& pixels){
        if(text.empty()||text.size()>4||text.find_first_not_of(L"0123456789")!=std::wstring::npos)return false;
        pixels=static_cast<unsigned>(std::wcstoul(text.c_str(),nullptr,10));
        return pixels>=320&&pixels<=8192;
    };
    return dimension(Detail::Trim(value.substr(0,separator)),width)&&dimension(Detail::Trim(value.substr(separator+1)),height);
}
struct State {
    bool cheats=false,missionSelect=false;
    bool originalCheats=false,originalMissionSelect=false,loaded=false;
    std::wstring gameExe,scene;
};
inline bool Read(const std::wstring& gameExe,State& state,std::wstring& error){
    error.clear();State next;Detail::Text text;if(!Detail::Read(Detail::Join(Detail::Parent(gameExe),L"HitmanContracts.ini"),text,error))return false;
    const auto scenes=Detail::Find(text.value,L"DefaultScene");if(scenes.size()>1)return Detail::Fail(error,L"HitmanContracts.ini contains duplicate DefaultScene settings. Keep one before changing startup options.");
    next.scene=scenes.empty()?L"":scenes.front().content;next.cheats=!Detail::Find(text.value,L"EnableCheats").empty();next.missionSelect=Detail::Mission(next.scene);
    next.originalCheats=next.cheats;next.originalMissionSelect=next.missionSelect;next.loaded=true;next.gameExe=gameExe;state=next;return true;
}
inline bool Apply(const std::wstring& gameExe,const State& desired,std::wstring& error,const std::wstring& resolution={}){
    error.clear();if(!desired.loaded||!Detail::Same(gameExe,desired.gameExe))return Detail::Fail(error,L"Reload game options after selecting another game folder.");
    const bool cheatsChanged=desired.cheats!=desired.originalCheats,sceneChanged=desired.missionSelect!=desired.originalMissionSelect;
    if(!cheatsChanged&&!sceneChanged&&resolution.empty())return true;
    unsigned width=0,height=0;
    if(!resolution.empty()&&!ParseResolution(resolution,width,height))return Detail::Fail(error,L"Invalid GameResolution in launcher.ini. Use a value such as 3840x2160.");
    const auto folder=Detail::Parent(gameExe),ini=Detail::Join(folder,L"HitmanContracts.ini"),savedScene=ini+L".contracts-vr-startup-scene.txt";
    if(!Detail::Regular(ini))return Detail::Fail(error,L"HitmanContracts.ini is a link. The file was not changed.");
    State current;if(!Read(gameExe,current,error))return false;
    if((cheatsChanged&&current.cheats!=desired.originalCheats)||(sceneChanged&&!Detail::Same(current.scene,desired.scene)))return Detail::Fail(error,L"The game's startup options changed outside this window. Reload settings before saving.");
    Detail::Text text;if(!Detail::Read(ini,text,error))return false;const auto original=text.bytes;
    if(!resolution.empty()){
        const auto entries=Detail::Find(text.value,L"Resolution");
        if(entries.size()>1)return Detail::Fail(error,L"Duplicate Resolution settings in HitmanContracts.ini. Keep one before starting VR.");
        const auto size=std::to_wstring(width)+L"x"+std::to_wstring(height);
        Detail::Patch(text,L"Resolution",&size);
    }
    if(cheatsChanged){const std::wstring on=L"1";Detail::Patch(text,L"EnableCheats",desired.cheats?&on:nullptr);Detail::Patch(text,L"EnableConsole",desired.cheats?&on:nullptr);}
    if(sceneChanged){
        std::wstring target=L"AllLevels\\Logos.gms";
        if(desired.missionSelect){
            if(!Detail::File(Detail::Join(folder,L"Scenes\\AllLevels\\LevelMenu.ZIP"))&&!Detail::File(Detail::Join(folder,L"Scenes\\AllLevels\\LevelMenu.gms")))return Detail::Fail(error,L"The original mission-selector scene is missing. Verify the game files in Steam.");
            Detail::Text previous;previous.encoding=Detail::Text::Utf8;previous.value=current.scene;std::string bytes;if(!Detail::Encode(previous,bytes,error)||!Detail::Atomic(savedScene,bytes,error))return false;
            target=L"AllLevels\\LevelMenu.gms";
        }else if(Detail::File(savedScene)){
            Detail::Text previous;if(!Detail::Read(savedScene,previous,error))return false;const auto scene=Detail::Trim(previous.value);
            if(scene.size()>4096||scene.find_first_of(L"\r\n\0\"",0,4)!=std::wstring::npos)return Detail::Fail(error,L"The saved original startup scene is invalid. The game configuration was not changed.");
            if(!scene.empty()&&!Detail::Mission(scene))target=scene;
        }
        if(target.find_first_of(L" \t")!=std::wstring::npos)target=L"\""+target+L"\"";Detail::Patch(text,L"DefaultScene",&target);
    }
    std::string bytes;if(!Detail::Encode(text,bytes,error))return false;if(bytes==original)return true;
    const auto backup=ini+L".contracts-vr-options.bak";if(!Detail::File(backup)&&!CopyFileW(ini.c_str(),backup.c_str(),TRUE))return Detail::Fail(error,L"Could not back up HitmanContracts.ini. The file was not changed.");
    // Recheck after preparing the backup; preserve concurrent edits rather
    // than overwriting a game/other editor's newly written configuration.
    Detail::Text before;if(!Detail::Read(ini,before,error)||before.bytes!=original)return Detail::Fail(error,L"HitmanContracts.ini changed while saving. Reload settings and retry.");
    return Detail::Atomic(ini,bytes,error);
}
}

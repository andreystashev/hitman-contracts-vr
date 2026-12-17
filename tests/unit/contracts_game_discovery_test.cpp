#include "launcher/contracts_game_discovery.hpp"
#include "launcher/contracts_launcher_runtime.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks=0;std::vector<std::wstring> files,folders;
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void Directory(const std::wstring& path){Check(CreateDirectoryW(path.c_str(),nullptr)!=FALSE,"create isolated discovery directory");folders.push_back(path);}
std::string Utf8(const std::wstring& text){const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);std::string out(n,'\0');WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),n,nullptr,nullptr);return out;}
std::string Quote(const std::wstring& text){std::string out="\"";for(char c:Utf8(text)){if(c=='\\'||c=='"')out+='\\';out+=c;}return out+'"';}
void Write(const std::wstring& path,const std::string& value){const auto file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);Check(file!=INVALID_HANDLE_VALUE,"create isolated file");DWORD count=0;Check(WriteFile(file,value.data(),static_cast<DWORD>(value.size()),&count,nullptr)&&count==value.size(),"write complete isolated discovery fixture");CloseHandle(file);if(std::find(files.begin(),files.end(),path)==files.end())files.push_back(path);}
}
int main(){
    using namespace ContractsGameDiscovery;namespace D=ContractsGameDiscovery::Detail;
    Check(ContractsLauncherRuntime::LaunchSettings{}.gameExe.empty(),"runtime requires explicit game selection instead of a fixed personal drive");
    D::Node parsed;Check(D::Parse(L"// path in a comment is ignored\n\"libraryfolders\" {\"0\" { \"path\" \"C:\\\\Steam\" } \"1\" {\"path\" \"Z:\\\\Other Games\\\\\x0418\x0433\x0440\x044b\"} }",parsed),"parse modern VDF with escaped paths and Unicode");
    auto libraries=D::Libraries(parsed);Check(libraries.size()==2&&libraries[0]==L"C:\\Steam"&&libraries[1]==L"Z:\\Other Games\\\x0418\x0433\x0440\x044b","arbitrary drive letters and Unicode library folders are read from configuration");
    parsed={};Check(D::Parse(L"\"LibraryFolders\" { \"1\" \"Y:\\Steam Games\" \"TimeNextStatsReport\" \"0\" }",parsed),"legacy library format with single backslashes remains readable");
    libraries=D::Libraries(parsed);Check(libraries.size()==1&&libraries[0]==L"Y:\\Steam Games","legacy numeric library entry is supported without treating metadata as a path");
    for(const auto* invalid:{L"\"libraryfolders\" {\"0\" {\"path\" \"relative\"}}",L"\"libraryfolders\" {\"0\" {\"path\" \"C:\\\\One\" \"path\" \"D:\\\\Two\"}}"}){parsed={};Check(D::Parse(invalid,parsed)&&D::Libraries(parsed).empty(),"relative or ambiguous library paths never become game candidates");}
    for(const auto* invalid:{L"\"libraryfolders\" {",L"\"libraryfolders\" {\"0\" \"unterminated}",L"\"libraryfolders\" {\"0\"}"}){parsed={};Check(!D::Parse(invalid,parsed),"malformed VDF fails safely");}
    for(const auto* name:{L"..",L"..\\outside",L"C:\\Other",L"trailing.",L"folder/child",L"name\nline"})Check(!D::SingleFolder(name),"app manifest cannot escape its common game folder");
    Check(D::SingleFolder(L"Hitman Contracts \x0418\x0433\x0440\x044b"),"manifest installation name may contain spaces and Unicode");
    Check(Discover(Sources{}).empty(),"no installed sources returns blank instead of a made-up game path");
    wchar_t temp[32768]{};Check(GetTempPathW(32768,temp)!=0,"temporary fixture parent");const auto parent=std::wstring(temp)+L"Contracts Game Discovery "+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount());Directory(parent);
    const auto steam=parent+L"\\Steam Root",second=parent+L"\\Other Library \x0418\x0433\x0440\x044b";Directory(steam);Directory(steam+L"\\steamapps");Directory(second);Directory(second+L"\\steamapps");Directory(second+L"\\steamapps\\common");
    const auto gameFolder=second+L"\\steamapps\\common\\Custom Contracts \x0418\x0433\x0440\x044b",game=gameFolder+L"\\HitmanContracts.exe",manifest=second+L"\\steamapps\\appmanifest_247430.acf",libraryFile=steam+L"\\steamapps\\libraryfolders.vdf";Directory(gameFolder);Write(game,"private fixture; never executed");
    Write(libraryFile,"\"libraryfolders\" {\"0\" {\"path\" "+Quote(steam)+"} \"1\" {\"path\" "+Quote(second)+"}}\n");
    Write(manifest,"\"AppState\" {\"appid\" \"247430\" \"installdir\" "+Quote(L"Custom Contracts \x0418\x0433\x0440\x044b")+"}\n");
    Sources sources;sources.steamRoots={steam};Check(Discover(sources)==game,"actual additional-library manifest discovers its non-default game directory");
    sources.steamRoots={steam,steam};Check(Discover(sources)==game,"duplicate Steam roots are harmless");
    sources.steamRoots.clear();sources.installedFolders={parent+L"\\Missing",gameFolder};Check(Discover(sources)==game,"registry-style installation locations are checked for a real executable");
    sources.installedFolders.clear();sources.steamRoots={second};Check(Discover(sources)==game,"the primary Steam library is searched without libraryfolders.vdf");
    Write(manifest,"\"AppState\" {\"appid\" \"247431\" \"installdir\" "+Quote(L"Custom Contracts \x0418\x0433\x0440\x044b")+"}");Check(Discover(sources).empty(),"a manifest belonging to another game is rejected");
    Write(manifest,"\"AppState\" {\"appid\" \"247430\" \"installdir\" \"..\\\\outside\"}");Check(Discover(sources).empty(),"a traversal installdir is rejected before any candidate lookup");
    Write(manifest,"\"AppState\" {\"appid\" \"247430\" \"installdir\" "+Quote(L"Custom Contracts \x0418\x0433\x0440\x044b")+"}");Check(DeleteFileW(game.c_str())!=FALSE,"remove only known private executable fixture");
    Check(Discover(sources).empty(),"stale manifest without an installed executable returns blank");
    for(auto p=files.rbegin();p!=files.rend();++p)if(D::File(*p))Check(DeleteFileW(p->c_str())!=FALSE,"remove enumerated isolated files");for(auto p=folders.rbegin();p!=folders.rend();++p)Check(RemoveDirectoryW(p->c_str())!=FALSE,"remove only empty isolated fixture directories");
    std::printf("Contracts installed-game discovery: %u checks passed; registry-source fixtures, modern/legacy Steam libraries, arbitrary drives, Unicode, manifests and missing games.\n",checks);
}

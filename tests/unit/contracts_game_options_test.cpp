#include "launcher/contracts_game_options.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks=0;
std::wstring folder,game,ini;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void Write(const std::wstring& path,const std::string& bytes){const auto file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);Check(file!=INVALID_HANDLE_VALUE,"create isolated fixture file");DWORD n=0;Check(WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)&&n==bytes.size(),"write complete fixture bytes");CloseHandle(file);}
std::string ReadBytes(const std::wstring& path){ContractsGameOptions::Detail::Text text;std::wstring error;Check(ContractsGameOptions::Detail::Read(path,text,error),"read isolated file");return text.bytes;}
ContractsGameOptions::State Read(){ContractsGameOptions::State state;std::wstring error;Check(ContractsGameOptions::Read(game,state,error)&&state.loaded&&error.empty(),"read native game options");return state;}
void Apply(const ContractsGameOptions::State& state){std::wstring error;Check(ContractsGameOptions::Apply(game,state,error)&&error.empty(),"apply isolated game options");}
std::string Utf16(const std::wstring& text){std::string bytes="\xff\xfe";bytes.append(reinterpret_cast<const char*>(text.data()),text.size()*2);return bytes;}
}
int main(){
    using namespace ContractsGameOptions;
    wchar_t temp[32768]{};Check(GetTempPathW(32768,temp)!=0,"temporary parent");folder=std::wstring(temp)+L"Contracts-Game-Options-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount());
    Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE,"private fixture directory");game=folder+L"\\HitmanContracts.exe";ini=folder+L"\\HitmanContracts.ini";
    Check(CreateDirectoryW((folder+L"\\Scenes").c_str(),nullptr)!=FALSE&&CreateDirectoryW((folder+L"\\Scenes\\AllLevels").c_str(),nullptr)!=FALSE,"private original-scene fixture directories");
    const auto scene=folder+L"\\Scenes\\AllLevels\\LevelMenu.ZIP";Write(scene,"fixture-only");Write(game,"never executed");
    const std::string original="; keep heading\r\nDefaultScene=MainMenu.gms ; custom startup\r\nResolution 1920x1080\r\nUnknownKeep 77\r\n;EnableCheats 1\r\nEnableConsole 0\r\n";
    Write(ini,original);auto state=Read();Check(!state.cheats&&!state.missionSelect,"console alone does not mean native cheats are enabled");Apply(state);Check(ReadBytes(ini)==original,"unchanged options preserve all bytes including custom startup and independent console");
    state.cheats=true;Apply(state);auto output=ReadBytes(ini);Check(output.find("EnableCheats 1\r\n")!=std::string::npos&&output.find("EnableConsole 1\r\n")!=std::string::npos,"cheats checkbox enables both original native presence options");
    Check(output.find("DefaultScene=MainMenu.gms ; custom startup")!=std::string::npos&&output.find("UnknownKeep 77")!=std::string::npos,"cheats do not change custom scene or unknown graphics settings");
    Check(ReadBytes(ini+L".contracts-vr-options.bak")==original,"immutable backup preserves the entire pre-change configuration");
    Write(ini,"DefaultScene=AllLevels/Logos.gms\nEnableCheats 0\nEnableConsole 0\nEnableCheats 1 ; duplicate\n# EnableConsole 1\n");
    state=Read();Check(state.cheats,"EnableCheats0 is ON because native code tests key presence");state.cheats=false;Apply(state);output=ReadBytes(ini);
    Detail::Text decoded;std::wstring error;Check(Detail::Read(ini,decoded,error)&&Detail::Find(decoded.value,L"EnableCheats").empty()&&Detail::Find(decoded.value,L"EnableConsole").empty(),"OFF removes every real key rather than writing an ineffective zero");
    Check(output.find("# EnableConsole 1")!=std::string::npos&&output.find("DefaultScene=AllLevels/Logos.gms")!=std::string::npos,"commented examples and scene remain intact while disabling cheats");
    Write(ini,"DefaultScene=MainMenu.gms ; keep comment\nResolution 2560x1440\n");state=Read();state.missionSelect=true;Apply(state);output=ReadBytes(ini);
    Check(output.find("DefaultScene=AllLevels\\LevelMenu.gms ; keep comment")!=std::string::npos&&output.find("Resolution 2560x1440")!=std::string::npos,"native selector replaces only startup scene and retains inline comments");
    Check(!Read().cheats&&Read().missionSelect,"mission selector requires no cheat flags or save modifications");
    state=Read();state.missionSelect=false;Apply(state);Check(ReadBytes(ini)=="DefaultScene=MainMenu.gms ; keep comment\nResolution 2560x1440\n","turning selector off restores previous custom startup after a fresh settings read");
    Check(DeleteFileW((ini+L".contracts-vr-startup-scene.txt").c_str())!=FALSE,"remove only known fixture metadata");
    Write(ini,"DefaultScene=AllLevels\\LevelMenu.gms\n");state=Read();state.missionSelect=false;Apply(state);Check(ReadBytes(ini)=="DefaultScene=AllLevels\\Logos.gms\n","unmanaged pre-existing selector can return to the original logos path");
    const auto unicode=Utf16(L"; \x041f\x0440\x0438\x043c\x0435\x0440\r\nDefaultScene=AllLevels\\Logos.gms\r\nEnableConsole\r\nWindow 1\r\n");Write(ini,unicode);state=Read();state.cheats=true;state.missionSelect=true;Apply(state);Check(Detail::Read(ini,decoded,error)&&decoded.encoding==Detail::Text::Utf16&&decoded.value.find(L"; \x041f\x0440\x0438\x043c\x0435\x0440\r\n")!=std::wstring::npos,"UTF-16 BOM and Unicode comments are retained");
    Check(decoded.value.find(L"EnableConsole 1\r\n")!=std::wstring::npos,"presence-only key gets a valid separator when enabled");
    state=Read();const auto before=ReadBytes(ini);state.cheats=false;std::wstring different=game+L"other";Check(!Apply(different,state,error)&&ReadBytes(ini)==before,"changing selected game path requires reloading actual options");
    state=Read();state.missionSelect=false;Write(ini,Utf16(L"DefaultScene=AnotherCustom.gms\r\nEnableCheats 1\r\n"));const auto concurrent=ReadBytes(ini);Check(!Apply(game,state,error)&&ReadBytes(ini)==concurrent,"external startup edits are rejected without being overwritten");
    Write(ini,"DefaultScene=AllLevels/Logos.gms\nDefaultScene=MainMenu.gms\n");Check(!Read(game,state,error),"ambiguous duplicate startup scene is rejected");
    Write(ini,"DefaultScene=AllLevels/Logos.gms\n");state=Read();state.missionSelect=true;Check(DeleteFileW(scene.c_str())!=FALSE,"remove known private selector asset fixture");const auto missing=ReadBytes(ini);Check(!Apply(game,state,error)&&ReadBytes(ini)==missing,"missing selector asset fails without changing game options");
    Write(ini,"Resolution 640x480 ; current mode\r\nSubtitles 1\r\n");state=Read();
    Check(Apply(game,state,error,L"3840x2160")&&ReadBytes(ini)=="Resolution 3840x2160 ; current mode\r\nSubtitles 1\r\n",
          "an explicit launch resolution repairs a native fallback and preserves other settings");
    Check(!Apply(game,state,error,L"0x2160"),"invalid startup dimensions cannot replace the game INI");
    const auto gameBefore=ReadBytes(game);Check(gameBefore=="never executed","game executable is never modified");
    for(const auto& file:{ini,game,ini+L".contracts-vr-options.bak",ini+L".contracts-vr-startup-scene.txt"})if(Detail::File(file))Check(DeleteFileW(file.c_str())!=FALSE,"delete only enumerated private fixture files");
    Check(RemoveDirectoryW((folder+L"\\Scenes\\AllLevels").c_str())!=FALSE&&RemoveDirectoryW((folder+L"\\Scenes").c_str())!=FALSE&&RemoveDirectoryW(folder.c_str())!=FALSE,"remove empty private fixture directories");
    std::printf("Contracts native game options: %u checks passed; presence-aware cheats, original mission selector, custom startup restore, Unicode and concurrent edits.\n",checks);
}

#include "launcher/contracts_launcher_settings.hpp"
#include "game/core/native_vr_settings.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Put(const std::wstring& path,const std::string& data){HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);if(file==INVALID_HANDLE_VALUE)return false;DWORD wrote=0;const bool okay=WriteFile(file,data.data(),static_cast<DWORD>(data.size()),&wrote,nullptr)&&wrote==data.size();CloseHandle(file);return okay;}
std::string Get(const std::wstring& path){HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(file==INVALID_HANDLE_VALUE)return {};std::string result;ContractsLauncherSettings::Bytes(file,result);CloseHandle(file);return result;}
}
int main(){
    using namespace ContractsLauncherSettings;
    wchar_t temporary[MAX_PATH]{};Check(GetTempPathW(MAX_PATH,temporary)!=0,"temp folder");
    const auto folder=std::wstring(temporary)+L"contracts-launcher-settings-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount());
    Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE,"private fixture folder");
    const std::string vr="; keep comment\r\n[VR]\r\nWorldUnitsPerMetre=123\r\nRenderFovPercent=118\r\nUnknownCamera=42\r\n[Controls] ; section note\r\nRightStickTurnPercent=250 ; user speed\r\n[UI]\r\nActionsAtHand=1\r\n[Weapon]\r\nUnknownWeapon=keep\r\n";
    const std::string mod="[HUD]\r\nCrosshairs=0\r\nUnknownHUD=still here\r\n[UI]\r\nWristControlHints=1\r\n";
    Check(Put(Path(folder,L"vr.ini"),vr),"vr fixture");Check(Put(Path(folder,L"mod.ini"),mod),"mod fixture");
    State state;std::wstring error;Check(Load(folder,state,error),"load defaults");
    Check(state.renderWidth==0&&state.renderHeight==0,"keep native resolution default");
    Check(!state.dxvk&&!state.openGL&&!state.on12,"unloaded settings never select an optional backend");
    Check(state.cheats==-1&&state.missionSelect==-1,"native game options follow actual game INI by default");
    state.gameExe=L"D:\\\u0418\u0433\u0440\u044b\\Hitman Contracts\\HitmanContracts.exe";state.connection=L"Meta";state.audioDevice=L"{endpoint-guid}";
    state.renderWidth=3840;state.renderHeight=2160;state.dxvk=false;
    Check(Save(state,error),"save supported preferences");
    const auto after=Get(Path(folder,L"vr.ini"));Check(after.find("WorldUnitsPerMetre=123")!=std::string::npos,"unchanged inverse scale preserves exact native units");
    Check(after.find("RightStickTurnPercent=250 ; user speed")!=std::string::npos,"hidden numeric preference and comment preserved");
    Check(after.find("[Controls] ; section note")!=std::string::npos,"section header comment preserved");Check(GetPrivateProfileIntW(L"Controls",L"RightStickTurnPercent",0,Path(folder,L"vr.ini").c_str())==250,"actual native INI reader sees unchanged controls");
    Check(after.find("UnknownCamera=42")!=std::string::npos&&after.find("; keep comment")!=std::string::npos,"unknown native values/comments preserved");
    Check(Get(Path(folder,L"mod.ini"))==mod,"launcher preferences leave the mod INI byte-for-byte intact");
    Check(Get(Path(folder,L"launcher.ini")).compare(0,2,"\xff\xfe")==0,"new launcher preferences are Unicode Win32 INI");
    State loaded;Check(Load(folder,loaded,error),"reload written preferences");Check(loaded.gameExe==state.gameExe,"Unicode game path roundtrip");
    Check(loaded.connection==L"Meta"&&loaded.audioDevice==L"auto","chosen Meta profile preserved and audio automatic");
    loaded.cheats=1;loaded.missionSelect=0;Check(Save(loaded,error),"explicit native game option intents saved");
    Check(loaded.cheats==1&&loaded.missionSelect==0,"native game option intents roundtrip independently");
    loaded.cheats=2;Check(!Save(loaded,error),"invalid native game option rejected");Check(Load(folder,loaded,error)&&loaded.cheats==1,"invalid option cannot change saved intent");
    wchar_t nativePath[1024]{};GetPrivateProfileStringW(L"Launcher",L"GameExe",L"",nativePath,1024,Path(folder,L"launcher.ini").c_str());Check(std::wstring(nativePath)==state.gameExe,"independent Win32 INI API reads Unicode launcher preferences");
    Check(loaded.renderWidth==0&&loaded.renderHeight==0&&!loaded.dxvk,"stale 4K preference ignored; selected compatibility renderer preserved");
    loaded.connection=L"Auto";Check(Save(loaded,error),"automatic profile save");Check(loaded.connection==L"Auto","connection profile roundtrip");
    const auto runtimeLibrary=Path(folder,L"runtime.dll"),runtimeManifest=Path(folder,L"runtime.json");
    IMAGE_DOS_HEADER dos{};dos.e_magic=IMAGE_DOS_SIGNATURE;dos.e_lfanew=128;IMAGE_NT_HEADERS64 nt{};nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;nt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    std::string runtimeBytes(128+sizeof(nt),'\0');std::memcpy(runtimeBytes.data(),&dos,sizeof(dos));std::memcpy(runtimeBytes.data()+128,&nt,sizeof(nt));
    Check(Put(runtimeLibrary,runtimeBytes)&&Put(runtimeManifest,"{\"runtime\":{\"library_path\":\"runtime.dll\"}}"),"private x64 runtime manifest fixture");
    for(const wchar_t* profile:{L"VDXR",L"SteamVR",L"OpenXR"}){
        loaded.connection=profile;loaded.runtimeJson=runtimeManifest;Check(Save(loaded,error),"save explicit OpenXR connection without Meta software");
        Check(loaded.connection==profile&&loaded.runtimeJson==runtimeManifest,"explicit connection and Unicode manifest roundtrip");
        wchar_t configured[1024]{};GetPrivateProfileStringW(L"VR",L"Backend",L"",configured,1024,Path(folder,L"vr.ini").c_str());
        Check(std::wstring(configured)==L"OpenXR","independent game INI reader sees actual OpenXR backend");
    }
    loaded.connection=L"Meta";Check(Save(loaded,error)&&loaded.runtimeJson.empty(),"Meta clears stale per-process OpenXR override");
    loaded.connection=L"OpenXR";Check(Save(loaded,error)&&loaded.runtimeJson.empty(),"generic OpenXR may use the active runtime with empty custom manifest");
    loaded.connection=L"Auto";Check(Save(loaded,error),"restore automatic profile after OpenXR persistence tests");
    loaded.connection=L"OpenXR";loaded.runtimeJson=runtimeManifest+L"\r\nInjected=1";Check(!Save(loaded,error),"manifest INI injection is rejected");Check(Load(folder,loaded,error),"recover unchanged connection after rejected save");
    const auto before=Get(Path(folder,L"vr.ini"));
    Check(Load(folder,loaded,error),"reload for external editor test");loaded.connection=L"Meta";
    Check(Put(Path(folder,L"vr.ini"),before+"\r\nExternalEdit=1\r\n"),"simulate external edit");
    Check(!Save(loaded,error),"stale settings snapshot rejected");Check(Get(Path(folder,L"vr.ini")).find("ExternalEdit=1")!=std::string::npos,"external edit remains intact");
    Check(Load(folder,loaded,error),"reload externally edited snapshot");loaded.gameExe=L"D:\\game.exe\r\nInjected=1";Check(!Save(loaded,error),"INI injection in game path rejected");
    Check(Load(folder,loaded,error),"reload before no-op save");const auto nativeBefore=Get(Path(folder,L"vr.ini"));Check(Save(loaded,error),"no-op save succeeds");Check(Get(Path(folder,L"vr.ini"))==nativeBefore,"no-op save does not normalize unrelated native settings");
    loaded.gameExe=L"D:\\Game #old\\HitmanContracts.exe";Check(Save(loaded,error),"path containing hash saved");loaded.gameExe=L"D:\\Game new\\HitmanContracts.exe";Check(Save(loaded,error),"replace path containing hash");Check(loaded.gameExe==L"D:\\Game new\\HitmanContracts.exe","old path suffix is never retained as an inline comment");
    const std::string legacy="; old launcher comment\r\n[Launcher]\r\nGameExe=D:\\Old\\HitmanContracts.exe\r\nConnection=meta-link\r\nAudioDevice={old-speakers}\r\nRenderer=original\r\nWidth=3840\r\nHeight=2160\r\nUnknownPreference=keep\r\n";
    Check(Put(Path(folder,L"launcher.ini"),legacy),"old launcher settings fixture");Check(Load(folder,loaded,error),"old launcher settings load");
    Check(loaded.gameExe==L"D:\\Old\\HitmanContracts.exe","old game path remains available");
    Check(loaded.connection==L"Meta"&&loaded.audioDevice==L"auto"&&!loaded.dxvk&&!loaded.renderWidth&&!loaded.renderHeight,"legacy Meta profile and original renderer preserved; stale resolution ignored");
    Check(Save(loaded,error),"migrate old launcher settings");const auto migrated=Get(Path(folder,L"launcher.ini"));
    Check(migrated.find("AudioDevice=auto")!=std::string::npos&&migrated.find("Renderer=original")!=std::string::npos&&migrated.find("Width=0")!=std::string::npos&&migrated.find("Height=0")!=std::string::npos,"old manual choices normalized on disk");
    Check(migrated.find("UnknownPreference=keep")!=std::string::npos&&migrated.find("; old launcher comment")!=std::string::npos,"legacy unknown preferences/comments preserved");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nGameExe=D:\\Other\\HitmanContracts.exe\nGameOptionsExe=D:\\Prior\\HitmanContracts.exe\nGameCheats=1\nGameMissionSelect=1\n"),"stale game binding fixture");
    Check(Load(folder,loaded,error)&&loaded.cheats==-1&&loaded.missionSelect==-1,"pending options from another game directory never transfer to the selected game");
    loaded.dxvk=true;Check(Save(loaded,error)&&loaded.dxvk,"DXVK selection roundtrip");
    loaded.dxvk=false;Check(Save(loaded,error)&&!loaded.dxvk,"original renderer selection roundtrip");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=opengl\n"),"old OpenGL preference fixture");
    Check(Load(folder,loaded,error)&&!loaded.openGL&&!loaded.dxvk,"old OpenGL preference falls back to original");
    Check(Save(loaded,error)&&Get(Path(folder,L"launcher.ini")).find("Renderer=original")!=std::string::npos,"old OpenGL preference is migrated on save");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=opengl\nExperimentalOpenGL=1\n"),"explicit OpenGL preview fixture");
    Check(Load(folder,loaded,error)&&loaded.allowExperimentalOpenGL&&loaded.openGL&&!loaded.dxvk,"preview opt-in enables native OpenGL");
    Check(Save(loaded,error)&&Load(folder,loaded,error)&&loaded.openGL,"preview renderer survives settings save/reload");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=on12\n"),"On12 without opt-in fixture");
    Check(Load(folder,loaded,error)&&!loaded.on12&&!loaded.dxvk,"On12 stays gated outside preview packages");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nExperimentalOn12=1\n"),"On12-capable default fixture");
    Check(Load(folder,loaded,error)&&loaded.on12&&!loaded.dxvk&&!loaded.openGL,"On12-capable package defaults to D3D9On12");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=original\nExperimentalOn12=1\n"),"explicit compatibility choice fixture");
    Check(Load(folder,loaded,error)&&!loaded.on12&&!loaded.dxvk,"saved Original choice is retained with an On12 bundle");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=on12\nExperimentalOn12=1\n"),"On12 preview fixture");
    Check(Load(folder,loaded,error)&&loaded.allowExperimentalOn12&&loaded.on12&&!loaded.openGL&&!loaded.dxvk,"explicit On12 renderer selected");
    Check(Save(loaded,error)&&Load(folder,loaded,error)&&loaded.on12,"On12 selection survives save/reload");
    loaded.on12=false;Check(Save(loaded,error)&&!loaded.on12&&!loaded.dxvk,"Original remains selectable after On12");
    for(const auto* renderer:{"wined3d","legacy","WineD3D"}){
        Check(Put(Path(folder,L"launcher.ini"),std::string("[Launcher]\nRenderer=")+renderer+"\n"),"historic renderer alias fixture");
        Check(Load(folder,loaded,error)&&!loaded.dxvk,"historic renderer alias opens settings and selects compatibility renderer");
        Check(Save(loaded,error)&&!loaded.dxvk,"historic renderer alias safely migrates to original");
        Check(Get(Path(folder,L"launcher.ini")).find("Renderer=original")!=std::string::npos,"historic renderer alias is normalized on save");
    }
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=original-wgc\n"),"system D3D8 WGC preference fixture");
    Check(Load(folder,loaded,error)&&loaded.originalWgc&&!loaded.dxvk&&!loaded.openGL&&!loaded.on12,"WGC mode selects native game rendering");
    Check(Save(loaded,error)&&loaded.originalWgc,"WGC mode survives saving and reopening");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=UnknownRenderer\n"),"unknown renderer fixture");Check(!Load(folder,loaded,error),"unknown renderer cannot silently become DXVK");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nConnection=UnknownRuntime\n"),"unknown profile fixture");Check(!Load(folder,loaded,error),"unknown profile cannot silently become Meta or Auto");
    Check(Put(Path(folder,L"launcher.ini"),"[Launcher]\nRenderer=dxvk\n")&&Load(folder,loaded,error),"renderer fixture before editing in game");
    loaded.gameExe=L"D:\\Game\\HitmanContracts.exe";loaded.cheats=0;loaded.missionSelect=1;
    Check(Save(loaded,error),"persist original game-start options through the launcher");
    ContractsVRSettings::Initialize(folder.c_str());
    Check(!ContractsVRSettings::Crosshair()&&ContractsVRSettings::SetCrosshair(true)&&ContractsVRSettings::Crosshair(),
        "the game menu loads and saves the current crosshair preference");
    Check(ContractsVRSettings::PhysicalReload()&&ContractsVRSettings::SetPhysicalReload(false)&&!ContractsVRSettings::PhysicalReload(),
        "physical reload defaults on and the game menu switches to button reload immediately");
    Check(GetPrivateProfileIntW(L"Weapon",L"PhysicalReload",1,Path(folder,L"vr.ini").c_str())==0&&
          Get(Path(folder,L"vr.ini")).find("UnknownWeapon=keep")!=std::string::npos,
        "the game menu persists button reload using the compatible native INI key without losing other weapon values");
    Check(Load(folder,loaded,error)&&loaded.cheats==0&&loaded.missionSelect==1&&loaded.dxvk,
        "editing the crosshair and reload preferences preserves all launcher preferences");
    loaded.originalWgc=true;loaded.dxvk=false;
    loaded.cheats=1;loaded.missionSelect=0;
    Check(Save(loaded,error)&&loaded.cheats==1&&loaded.missionSelect==0&&loaded.originalWgc,
        "the launcher applies the selected renderer and both game options");
    ContractsVRSettings::Initialize(folder.c_str());
    Check(ContractsVRSettings::Crosshair()&&ContractsVRSettings::SetCrosshair(false),
        "editing launcher preferences preserves the crosshair saved by the game");
    Check(!ContractsVRSettings::PhysicalReload()&&ContractsVRSettings::SetPhysicalReload(true)&&ContractsVRSettings::PhysicalReload(),
        "button reload survives reopening and launcher preferences, and the game can re-enable physical reload");
    ContractsVRSettings::Initialize(folder.c_str());
    Check(ContractsVRSettings::PhysicalReload(),"the re-enabled physical reload preference survives reopening");
    DeleteFileW(runtimeLibrary.c_str());DeleteFileW(runtimeManifest.c_str());
    DeleteFileW(Path(folder,L"vr.ini").c_str());DeleteFileW(Path(folder,L"mod.ini").c_str());DeleteFileW(Path(folder,L"launcher.ini").c_str());RemoveDirectoryW(folder.c_str());
    std::printf("Contracts launcher settings: %u checks passed; private INIs only.\n",checks);return 0;
}

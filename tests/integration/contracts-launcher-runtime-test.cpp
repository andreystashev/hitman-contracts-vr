// Runs the production backend helpers against private fixtures. No game,
// headset, audio Set/default-device API or renderer switch is called.
#include "launcher/contracts_launcher_runtime.cpp"
#include <shellapi.h>
#include <audioclient.h>
#include <cassert>

namespace {
unsigned checks=0;
void Check(bool okay){++checks;if(!okay)std::fprintf(stderr,"Backend fixture check %u failed.\n",checks);assert(okay);}
void Quotes(){
    for(const auto& value:{std::wstring(L""),std::wstring(L"D:\\Hitman Contracts\\"),std::wstring(L"quote\"here"),std::wstring(L"trailing\\\\"),std::wstring(L"\u041a\u0438\u0440\u0438\u043b\u043b\u0438\u0446\u0430")}){
        const auto command=L"dummy "+ContractsLauncherRuntime::Detail::Quote(value);int count=0;auto** values=CommandLineToArgvW(command.c_str(),&count);
        Check(values&&count==2&&values[1]==value);if(values)LocalFree(values);
    }
}
void Selection(){
    using namespace ContractsLauncherRuntime;std::wstring error;
    std::vector<Endpoint> devices{{L"desktop",L"Monitor",L"monitor-guid",true},{L"hmd",L"Oculus Headphones",L"hmd-guid",false}};
    Check(Detail::SelectAudio(devices,L"HMD-GUID",error)==1);
    Check(Detail::SelectAudio(devices,L"",error)==1);
    Check(Detail::SelectAudio(devices,L"hmd",error)==1);
    devices.push_back({L"vd",L"Virtual Desktop Audio",L"vd-guid",false});
    Check(Detail::SelectAudio(devices,L"",error)<0&&!error.empty());
    Check(Detail::SelectAudio(devices,L"vd-guid",error)==2);
    Check(Detail::SelectAudio({},L"",error)<0);
    Check(Detail::SelectAudio({devices[0]},L"",error)<0); // Never silently use monitor/default audio.
    Check(Detail::SelectAudio({{L"id",L"Unknown headphones",L"runtime-exact",false}},L"runtime-exact",error)==0);
    LaunchSettings stale;stale.gameExe=L"D:\\Custom\\HitmanContracts.exe";stale.connection=L"meta-link";
    stale.audioDevice=L"desktop";stale.dxvk=false;stale.renderWidth=1600;stale.renderHeight=1200;stale.disableVSync=false;
    const auto automatic=Detail::Automatic(stale);
    Check(automatic.gameExe==stale.gameExe&&automatic.connection==L"Meta");
    Check(automatic.audioDevice==L"auto"&&!automatic.dxvk&&automatic.renderWidth==0&&automatic.renderHeight==0);
    Check(automatic.disableVSync);Check(stale.audioDevice==L"desktop"&&!stale.dxvk&&stale.renderWidth==1600);
}
void ProfileAudio(){
    using namespace ContractsLauncherRuntime;std::wstring error;
    std::vector<Endpoint> devices{{L"monitor",L"Monitor",L"monitor-guid",true},{L"meta",L"Oculus Headphones",L"meta-guid",false},{L"vd",L"Virtual Desktop Audio",L"vd-guid",false},{L"index",L"Index HMD",L"index-guid",false}};
    Check(Detail::SelectAudioForProfile(devices,L"",L"Meta",L"Meta",error)==1);
    Check(Detail::SelectAudioForProfile(devices,L"",L"VDXR",L"VirtualDesktop",error)==2);
    Check(Detail::SelectAudioForProfile(devices,L"",L"OpenXR",L"VirtualDesktop",error)==2);
    Check(Detail::SelectAudioForProfile(devices,L"index-guid",L"SteamVR",L"SteamVR",error)==3);
    Check(Detail::SelectAudioForProfile(devices,L"not-active",L"VDXR",L"VirtualDesktop",error)<0&&!error.empty());
    Check(Detail::SelectAudioForProfile(devices,L"",L"SteamVR",L"SteamVR",error)<0&&!error.empty());
    Check(Detail::SelectAudioForProfile({devices[0]},L"",L"SteamVR",L"SteamVR",error)<0);
    Check(Detail::SelectAudioForProfile({devices[3]},L"",L"SteamVR",L"SteamVR",error)==0);
    Check(Detail::SelectAudioForProfile({devices[1]},L"",L"SteamVR",L"SteamVR",error)==0); // Quest Link through SteamVR.
    Check(Detail::SelectAudioForProfile({devices[2]},L"",L"SteamVR",L"SteamVR",error)==0); // VD streaming to SteamVR.
    devices.push_back({L"vd2",L"Virtual Desktop Audio duplicate",L"vd2-guid",false});
    Check(Detail::SelectAudioForProfile(devices,L"",L"VDXR",L"VirtualDesktop",error)<0);
    std::vector<Endpoint> steam{{L"desktop",L"Monitor",L"desktop-guid",true},
        {L"microphone",L"Steam Streaming Microphone",L"mic-guid",false},
        {L"headset",L"Speakers (Steam Streaming Speakers)",L"speakers-guid",false}};
    Check(Detail::SelectAudioForProfile(steam,L"",L"SteamVR",L"SteamVR/OpenXR",error)==2);
    Check(Detail::SelectAudioForProfile(steam,L"",L"OpenXR",L"SteamVR/OpenXR",error)==2);
    Check(Detail::SelectAudioForProfile(steam,L"mic-guid",L"SteamVR",L"SteamVR/OpenXR",error)==2);
    Check(Detail::SelectAudioForProfile({steam[1]},L"mic-guid",L"SteamVR",L"SteamVR/OpenXR",error)<0);
    Check(Detail::SelectAudioForProfile({steam[1]},L"",L"SteamVR",L"SteamVR",error)<0);
    auto russian=steam[1];russian.name=L"STEAM STREAMING \x041c\x0418\x041a\x0420\x041e\x0424\x041e\x041d";
    Check(Detail::SelectAudioForProfile({russian},L"",L"SteamVR",L"SteamVR",error)<0);
    steam.push_back({L"vd",L"Virtual Desktop Audio",L"vd-guid",false});
    steam.push_back({L"index",L"Index HMD",L"index-guid",false});
    Check(Detail::SelectAudioForProfile(steam,L"",L"SteamVR",L"SteamVR",error)<0&&!error.empty());
    steam[0].isDefault=false;steam[2].isDefault=true;
    Check(Detail::SelectAudioForProfile(steam,L"",L"SteamVR",L"SteamVR",error)==2);
    Check(Detail::SelectAudioForProfile(steam,L"index-guid",L"SteamVR",L"SteamVR",error)==4);
    steam[4].isDefault=true;
    Check(Detail::SelectAudioForProfile(steam,L"",L"SteamVR",L"SteamVR",error)<0&&!error.empty());
    RuntimeStatus report;Check(ProbeReport(L"{\"ready\":true,\"runtimeName\":\"VirtualDesktop\",\"audioGuid\":\"guid\",\"message\":\"Ready\",\"error\":0}",report)&&report.ready&&report.runtimeName==L"VirtualDesktop"&&report.audioGuid==L"guid");
    Check(!ProbeReport(L"{\"ready\":true,\"ready\":false}",report));Check(!ProbeReport(L"{\"ready\":true,}",report));Check(!ProbeReport(L"{\"ready\":true} trailing",report));
}
void ProxyOwnership(){
    using namespace ContractsLauncherRuntime;
    wchar_t temporary[32768]{};Check(GetTempPathW(32768,temporary)!=0);
    const auto folder=Join(temporary,L"Contracts-proxy-fixture-"+std::to_wstring(GetCurrentProcessId()));
    const auto package=Join(folder,L"Package"),game=Join(folder,L"Game");
    Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE);Check(CreateDirectoryW(package.c_str(),nullptr)!=FALSE);Check(CreateDirectoryW(game.c_str(),nullptr)!=FALSE);
    const auto source=Join(package,L"ContractsVRAudio.dll"),target=Join(game,L"dsound.dll"),state=Join(game,L".contracts-vr-audio-proxy.ini");
    const std::string first="private proxy fixture v1",second="private proxy fixture v2",foreign="another audio mod";
    std::wstring error;Check(WriteAtomic(source,first.data(),static_cast<DWORD>(first.size())));
    AudioProxy proxy;
    Check(proxy.Install(package,Join(game,L"HitmanContracts.exe"),error));Check(File(target));
    proxy.Cleanup();Check(!File(target)&&!File(state));
    Check(WriteAtomic(target,foreign.data(),static_cast<DWORD>(foreign.size())));
    Check(!proxy.Install(package,Join(game,L"HitmanContracts.exe"),error)&&!error.empty());
    std::string bytes;Check(ReadBytes(target,bytes)&&bytes==foreign);Check(DeleteFileW(target.c_str())!=FALSE);
    Check(proxy.Install(package,Join(game,L"HitmanContracts.exe"),error));
    proxy.managed=false; // Simulate a parent crash, retaining only known state.
    Check(WriteAtomic(source,second.data(),static_cast<DWORD>(second.size())));
    Check(proxy.Install(package,Join(game,L"HitmanContracts.exe"),error));Check(ReadBytes(target,bytes)&&bytes==second);
    Check(WriteAtomic(target,foreign.data(),static_cast<DWORD>(foreign.size())));proxy.Cleanup();Check(ReadBytes(target,bytes)&&bytes==foreign);
    Check(DeleteFileW(target.c_str())!=FALSE);Check(DeleteFileW(state.c_str())!=FALSE);Check(DeleteFileW(source.c_str())!=FALSE);
    Check(RemoveDirectoryW(package.c_str())!=FALSE);Check(RemoveDirectoryW(game.c_str())!=FALSE);Check(RemoveDirectoryW(folder.c_str())!=FALSE);
}
void ChildEnvironment(){
    using namespace ContractsLauncherRuntime;
    wchar_t oldConfig[32768]{};const auto oldLength=GetEnvironmentVariableW(L"DXVK_CONFIG",oldConfig,32768);
    Check(SetEnvironmentVariableW(L"DXVK_CONFIG",L"dxvk.maxFrameRate = 144;d3d9.presentInterval = 4")!=FALSE);
    Environment configured(L"D:\\Game\\HitmanContracts.exe",true,L"{GUID}");
    bool found=false;for(auto* at=configured.bytes.data();*at;at+=std::wcslen(at)+1)if(std::wstring(at)==L"CONTRACTS_VR_AUDIO_GUID={GUID}")found=true;Check(found);
    const auto value=[](const Environment& environment,const wchar_t* key){const auto prefix=std::wstring(key)+L"=";
        for(auto* at=environment.bytes.data();*at;at+=std::wcslen(at)+1)if(std::wstring(at).find(prefix)==0)return std::wstring(at+prefix.size());return std::wstring{};};
    Check(value(configured,L"DXVK_CONFIG")==L"d3d9.presentInterval = 0");
    Check(value(configured,L"CONTRACTS_VR_DXVK")==L"1");
    Check(value(configured,L"DXVK_CONFIG_FILE")==L"D:\\Game\\dxvk.conf");
    const ContractsConnection::Choice connection{ContractsConnection::Mode::Meta,{}};
    Environment keepPipelines(L"D:\\Game\\HitmanContracts.exe",true,L"",connection,true,false,false,true);
    Check(value(keepPipelines,L"DXVK_CONFIG")==L"d3d9.presentInterval = 0; dxvk.trackPipelineLifetime = False");
    Environment keepWithOriginal(L"D:\\Game\\HitmanContracts.exe",true,L"",connection,false,false,false,true);
    Check(value(keepWithOriginal,L"DXVK_CONFIG").empty());
    using GameEdition=ContractsProfile::Id;
    Check(RetainDxvkPipelines(UINT(-1),GameEdition::Legacy174));
    Check(!RetainDxvkPipelines(UINT(-1),GameEdition::Steam175));
    Check(!RetainDxvkPipelines(0,GameEdition::Legacy174));
    Check(RetainDxvkPipelines(1,GameEdition::Steam175));
    Check(DxvkFrameLimit(-1,GameEdition::Steam175)==180&&DxvkFrameLimit(-1,GameEdition::Legacy174)==0);
    Check(DxvkFrameLimit(0,GameEdition::Steam175)==0&&DxvkFrameLimit(240,GameEdition::Steam175)==240);
    Environment paced(L"D:\\Game\\HitmanContracts.exe",true,L"",connection,true,false,false,false,180);
    Environment pacedVsync(L"D:\\Game\\HitmanContracts.exe",false,L"",connection,true,false,false,false,180);
    Environment pacedOriginal(L"D:\\Game\\HitmanContracts.exe",true,L"",connection,false,false,false,false,180);
    Check(value(paced,L"DXVK_CONFIG")==L"d3d9.presentInterval = 0; d3d9.maxFrameRate = 180");
    Check(value(pacedVsync,L"DXVK_CONFIG")==L"d3d9.presentInterval = 1"&&value(pacedOriginal,L"DXVK_CONFIG").empty());
    Environment defaults(L"D:\\Game\\HitmanContracts.exe",false,L"");
    bool leaked=false;for(auto* at=defaults.bytes.data();*at;at+=std::wcslen(at)+1)if(std::wstring(at).find(L"CONTRACTS_VR_AUDIO_GUID=")==0)leaked=true;Check(!leaked);
    Check(value(defaults,L"DXVK_CONFIG")==L"d3d9.presentInterval = 1");
    Environment gl(L"D:\\Game\\HitmanContracts.exe",true,L"",{ContractsConnection::Mode::Meta,{}},false,true);
    Check(value(gl,L"CONTRACTS_VR_CAPTURE")==L"opengl"&&value(gl,L"DXVK_CONFIG").empty());
    Check(value(defaults,L"CONTRACTS_VR_CAPTURE")==L"d3d8");
    Environment original(L"D:\\Game\\HitmanContracts.exe",true,L"{GUID}",{ContractsConnection::Mode::Meta,{}},false);
    Check(value(original,L"DXVK_CONFIG").empty()&&value(original,L"DXVK_CONFIG_FILE").empty()&&value(original,L"DXVK_LOG_PATH").empty());
    Check(value(original,L"CONTRACTS_VR_DXVK")==L"0");
    Environment capture(L"D:\\Game\\HitmanContracts.exe",true,L"",{ContractsConnection::Mode::Meta,{}},false,false,true);
    Check(value(capture,L"CONTRACTS_VR_CAPTURE")==L"d3d8"&&value(capture,L"CONTRACTS_VR_D3D8_WGC")==L"1");
    Check(value(original,L"CONTRACTS_VR_D3D8_WGC")==L"0"&&value(configured,L"CONTRACTS_VR_D3D8_WGC")==L"0");
    Check(value(original,L"CONTRACTS_VR_AUDIO_GUID")==L"{GUID}"&&value(original,L"CONTRACTS_VR_BACKEND")==L"Meta");
    wchar_t unchanged[256]{};Check(GetEnvironmentVariableW(L"DXVK_CONFIG",unchanged,256)&&std::wstring(unchanged)==L"dxvk.maxFrameRate = 144;d3d9.presentInterval = 4");
    // A section for another EXE and an inherited value beyond DXVK's
    // MAX_PATH limit must not defeat either state of the VSync checkbox.
    const auto inherited=std::wstring(L"[Other.exe];d3d9.presentInterval = 4;unused=")+std::wstring(300,L'x');
    Check(SetEnvironmentVariableW(L"DXVK_CONFIG",inherited.c_str())!=FALSE);
    Environment sectionOff(L"D:\\Game\\HitmanContracts.exe",true,L"{GUID}"),sectionOn(L"D:\\Game\\HitmanContracts.exe",false,L"{GUID}");
    Check(value(sectionOff,L"DXVK_CONFIG")==L"d3d9.presentInterval = 0");Check(value(sectionOn,L"DXVK_CONFIG")==L"d3d9.presentInterval = 1");
    wchar_t longUnchanged[512]{};Check(GetEnvironmentVariableW(L"DXVK_CONFIG",longUnchanged,512)&&std::wstring(longUnchanged)==inherited);
    wchar_t oldRuntime[32768]{};const DWORD oldRuntimeLength=GetEnvironmentVariableW(L"XR_RUNTIME_JSON",oldRuntime,32768);
    Check(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",L"C:\\Stale\\runtime.json")!=FALSE);
    const ContractsConnection::Choice vdxr{ContractsConnection::Mode::VDXR,L"D:\\Virtual Desktop\\runtime.json"};
    Environment vd(L"D:\\Game\\HitmanContracts.exe",true,L"{VD-GUID}",vdxr);
    Check(value(vd,L"CONTRACTS_VR_BACKEND")==L"OpenXR"&&value(vd,L"XR_RUNTIME_JSON")==vdxr.runtimeJson);
    Check(value(vd,L"CONTRACTS_VR_AUDIO_GUID")==L"{VD-GUID}");
    Environment meta(L"D:\\Game\\HitmanContracts.exe",true,L"{META-GUID}",{ContractsConnection::Mode::Meta,{}});
    Check(value(meta,L"CONTRACTS_VR_BACKEND")==L"Meta"&&value(meta,L"XR_RUNTIME_JSON").empty());
    Environment system(L"D:\\Game\\HitmanContracts.exe",true,L"{XR-GUID}",{ContractsConnection::Mode::OpenXR,{}});
    Check(value(system,L"CONTRACTS_VR_BACKEND")==L"OpenXR"&&value(system,L"XR_RUNTIME_JSON").empty());
    wchar_t parentRuntime[512]{};Check(GetEnvironmentVariableW(L"XR_RUNTIME_JSON",parentRuntime,512)&&std::wstring(parentRuntime)==L"C:\\Stale\\runtime.json");
    Check(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",oldRuntimeLength?oldRuntime:nullptr)!=FALSE);
    Check(SetEnvironmentVariableW(L"DXVK_CONFIG",oldLength?oldConfig:nullptr)!=FALSE);
}
void OpenXRProcessProbe(){
    using namespace ContractsLauncherRuntime;
    wchar_t temporary[32768]{},self[32768]{};Check(GetTempPathW(32768,temporary)!=0&&GetModuleFileNameW(nullptr,self,32768)!=0);
    const auto folder=Join(temporary,L"Contracts-OpenXR-probe-fixture-"+std::to_wstring(GetCurrentProcessId()));
    Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE);
    const auto host=Join(folder,L"ContractsOpenXRHost.exe"),loader=Join(folder,L"openxr_loader.dll"),manifest=Join(folder,L"runtime.json"),library=Join(folder,L"runtime.dll");
    Check(CopyFileW(self,host.c_str(),TRUE)!=FALSE);const std::string dummy="private fixture; never loaded";Check(WriteAtomic(loader,dummy.data(),static_cast<DWORD>(dummy.size())));
    IMAGE_DOS_HEADER dos{};dos.e_magic=IMAGE_DOS_SIGNATURE;dos.e_lfanew=128;IMAGE_NT_HEADERS64 nt{};nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;nt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    std::string pe(128+sizeof(nt),'\0');std::memcpy(pe.data(),&dos,sizeof(dos));std::memcpy(pe.data()+128,&nt,sizeof(nt));Check(WriteAtomic(library,pe.data(),static_cast<DWORD>(pe.size())));
    const std::string json="{\"runtime\":{\"library_path\":\"runtime.dll\"}}";Check(WriteAtomic(manifest,json.data(),static_cast<DWORD>(json.size())));
    const auto prior=ContractsConnection::Detail::Environment(L"CONTRACTS_TEST_PROBE_EXPECTED_JSON");Check(SetEnvironmentVariableW(L"CONTRACTS_TEST_PROBE_EXPECTED_JSON",manifest.c_str())!=FALSE);
    Check(!File(Join(folder,L"ContractsVRHost.exe"))); // Explicit OpenXR never requires Meta's host.
    LaunchSettings settings;settings.connection=L"VDXR";settings.runtimeJson=manifest;const auto selected=SelectedRuntime(folder,settings);
    Check(selected.ready&&selected.runtimeName==L"VirtualDesktop"&&selected.connection.mode==ContractsConnection::Mode::VDXR&&selected.connection.runtimeJson==manifest);
    Check(selected.audioGuid==L"{fixture-audio-guid}");
    settings.connection=L"SteamVR";const auto mismatched=SelectedRuntime(folder,settings);Check(!mismatched.ready&&mismatched.message.find(L"different runtime")!=std::wstring::npos);
    settings.connection=L"OpenXR";const auto generic=SelectedRuntime(folder,settings);Check(generic.ready&&generic.connection.mode==ContractsConnection::Mode::OpenXR);
    Check(ContractsConnection::Detail::Environment(L"CONTRACTS_VR_BACKEND").empty());
    Check(SetEnvironmentVariableW(L"CONTRACTS_TEST_PROBE_EXPECTED_JSON",prior.empty()?nullptr:prior.c_str())!=FALSE);
    for(const auto& path:{host,loader,manifest,library,Join(folder,L"ContractsVRLauncher.log")})Check(DeleteFileW(path.c_str())!=FALSE);
    Check(RemoveDirectoryW(folder.c_str())!=FALSE);
}
void FreshSteamRenderer(const std::wstring& installed){
    using namespace ContractsLauncherRuntime;
    Check(File(installed));
    wchar_t temporary[32768]{};Check(GetTempPathW(32768,temporary)!=0);
    const auto folder=Join(temporary,L"Contracts-native-Steam-fixture-"+std::to_wstring(GetCurrentProcessId()));
    Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE);const auto game=Join(folder,L"HitmanContracts.exe");
    Check(CopyFileW(installed.c_str(),game.c_str(),TRUE)!=FALSE);
    std::wstring error;
    LaunchSettings renderer;renderer.gameExe=game;renderer.dxvk=false;renderer.originalWgc=true;
    const auto wgc=Inspect(folder,renderer);
    Check(!wgc.ready&&wgc.report.find(L"VR package is incomplete")!=std::wstring::npos);
    renderer.originalWgc=false;renderer.dxvk=true;
    const auto dxvk=Inspect(folder,renderer);
    Check(!dxvk.ready&&dxvk.report.find(L"missing the DXVK renderer files")!=std::wstring::npos);
    Check(!File(Join(folder,L"d3d8.dll"))&&!File(Join(folder,L"d3d9.dll"))&&!File(Join(folder,L"dxvk.conf")));
    Check(GetFileAttributesW(Join(folder,L".contracts-vr-renderer-backup").c_str())==INVALID_FILE_ATTRIBUTES);
    const auto ini=Join(folder,L"HitmanContracts.ini"),backup=ini+L".contracts-vr-original.bak";
    const std::string fresh="DefaultScene=AllLevels\\Logos.gms\r\nSoundDll SoundEngine.dll\r\nUnknownKeep 77\r\n";
    Check(WriteAtomic(ini,fresh.data(),static_cast<DWORD>(fresh.size())));Check(GameWindow(game,error));
    std::string content;Check(ReadBytes(ini,content)&&content==fresh+"Window 1\r\n");
    Check(ReadBytes(backup,content)&&content==fresh);
    LaunchSettings display;display.gameExe=game;Check(ResolutionDescription(display).find(L"no Resolution override")!=std::wstring::npos);
    Check(GameOptions(game,display,error));Check(ReadBytes(ini,content)&&content==fresh+"Window 1\r\n");
    display.cheats=1;Check(GameOptions(game,display,error));
    Check(ReadBytes(ini,content)&&content.find("EnableCheats 1")!=std::string::npos&&content.find("EnableConsole 1")!=std::string::npos);
    display.cheats=0;Check(GameOptions(game,display,error));
    Check(ReadBytes(ini,content)&&content==fresh+"Window 1\r\n");
    display.cheats=-1;display.missionSelect=1;Check(!GameOptions(game,display,error)); // Scene absent in this fixture: clear failure, no write.
    Check(ReadBytes(ini,content)&&content==fresh+"Window 1\r\n");
    display.missionSelect=-1;display.cheats=2;Check(!GameOptions(game,display,error));display.cheats=-1;
    const std::string custom="Resolution 1024x768\r\n  Window 0 ; user note\r\nOtherKeep 88\r\n";
    Check(WriteAtomic(ini,custom.data(),static_cast<DWORD>(custom.size())));Check(GameWindow(game,error));
    Check(ReadBytes(ini,content)&&content=="Resolution 1024x768\r\n  Window 1 ; user note\r\nOtherKeep 88\r\n");
    Check(ReadBytes(backup,content)&&content==fresh);
    Check(ResolutionDescription(display).find(L"1024 x 768")!=std::wstring::npos);
    Check(ResolutionDescription(display).find(L"Windowed mode")!=std::wstring::npos);
    const std::string missingResolution="Window 0\nUnknownKeep 99\n";
    Check(WriteAtomic(ini,missingResolution.data(),static_cast<DWORD>(missingResolution.size())));Check(GameWindow(game,error));
    Check(ReadBytes(ini,content)&&content=="Window 1\nUnknownKeep 99\n");
    const std::string duplicateWindow="Window 0\nWindow 1\n";
    Check(WriteAtomic(ini,duplicateWindow.data(),static_cast<DWORD>(duplicateWindow.size())));Check(!GameWindow(game,error));
    Check(ReadBytes(ini,content)&&content==duplicateWindow);
    const std::string duplicateResolution="Resolution 1024x768\nResolution 1600x1200\n";
    Check(WriteAtomic(ini,duplicateResolution.data(),static_cast<DWORD>(duplicateResolution.size())));Check(GameWindow(game,error));
    Check(ReadBytes(ini,content)&&content==duplicateResolution+"Window 1\n");
    Check(ResolutionDescription(display).find(L"duplicate Resolution")!=std::wstring::npos);
    for(const auto& resolution:{"3840x2160","5120x1440","2160x3840","7680x4320","custom-mod-value"}){
        const auto original=std::string("; widescreen mod keep\r\nResolution ")+resolution+" ; untouched\r\nWindow 0\r\nCustomFov 93\r\n";
        Check(WriteAtomic(ini,original.data(),static_cast<DWORD>(original.size())));Check(GameWindow(game,error));
        auto expected=original;expected.replace(expected.find("Window 0"),8,"Window 1");
        Check(ReadBytes(ini,content)&&content==expected);Check(ReadBytes(backup,content)&&content==fresh);
    }
    const std::string resolutionSummary="Resolution 3840x2160 ; explicit user override\r\nWindow 1\r\n";
    Check(WriteAtomic(ini,resolutionSummary.data(),static_cast<DWORD>(resolutionSummary.size())));
    const auto beforeDescription=resolutionSummary;Check(ResolutionDescription(display).find(L"3840 x 2160")!=std::wstring::npos);
    Check(ReadBytes(ini,content)&&content==beforeDescription); // Reading cannot change the game configuration.
    const auto localBefore=ContractsConnection::Detail::Environment(L"LOCALAPPDATA");
    const auto virtualRoot=Join(folder,L"VirtualUser"),virtualCopy=Join(Join(virtualRoot,L"VirtualStore"),ini.substr(3));
    std::wstring createPath=Parent(virtualCopy);for(size_t at=3;at<=createPath.size();++at)if(at==createPath.size()||createPath[at]==L'\\')CreateDirectoryW(createPath.substr(0,at).c_str(),nullptr);
    const std::string otherResolution="Resolution 1024x768\n";Check(WriteAtomic(virtualCopy,otherResolution.data(),static_cast<DWORD>(otherResolution.size())));
    Check(SetEnvironmentVariableW(L"LOCALAPPDATA",virtualRoot.c_str())!=FALSE);
    Check(ResolutionDescription(display).find(L"VirtualStore")!=std::wstring::npos);
    Check(ReadBytes(virtualCopy,content)&&content==otherResolution);
    Check(SetEnvironmentVariableW(L"LOCALAPPDATA",localBefore.empty()?nullptr:localBefore.c_str())!=FALSE);
    Check(DeleteFileW(virtualCopy.c_str())!=FALSE);
    while(createPath.size()>=virtualRoot.size()){Check(RemoveDirectoryW(createPath.c_str())!=FALSE);if(createPath==virtualRoot)break;createPath=Parent(createPath);}
    const std::string missingValue="Window\n";
    Check(WriteAtomic(ini,missingValue.data(),static_cast<DWORD>(missingValue.size())));Check(GameWindow(game,error));
    Check(ReadBytes(ini,content)&&content=="Window 1\n");
    const std::wstring legacy=L"D:\\Hitman Contracts\\HitmanContracts.exe";
    if(File(legacy)){
        Check(CopyFileW(legacy.c_str(),game.c_str(),FALSE)!=FALSE);
        const std::string legacyDisplay="Resolution 1024x768\nWindow 0\nLegacyKeep 55\n";
        Check(WriteAtomic(ini,legacyDisplay.data(),static_cast<DWORD>(legacyDisplay.size())));Check(GameWindow(game,error));
        Check(ReadBytes(ini,content)&&content==legacyDisplay);
    }
    const std::string nativeConfig="DrawDll RenderD3D.dll ; retain comment\r\nResolution 1600x1200\r\n";
    Check(WriteAtomic(ini,nativeConfig.data(),static_cast<DWORD>(nativeConfig.size())));
    Check(NativeGraphics(game,true,error));Check(ReadBytes(ini,content)&&content=="DrawDll RenderOpenGL.dll ; retain comment\r\nResolution 1600x1200\r\n");
    Check(NativeGraphics(game,true,error));Check(NativeGraphics(game,false,error));Check(ReadBytes(ini,content)&&content==nativeConfig);
    const std::string duplicate="DrawDll RenderD3D.dll\nDrawDll RenderOpenGL.dll\n";
    Check(WriteAtomic(ini,duplicate.data(),static_cast<DWORD>(duplicate.size())));Check(!NativeGraphics(game,true,error));Check(ReadBytes(ini,content)&&content==duplicate);
    Check(ReadBytes(backup,content)&&content==fresh);Check(DeleteFileW(ini.c_str())!=FALSE);Check(DeleteFileW(backup.c_str())!=FALSE);
    Check(DeleteFileW((ini+L".contracts-vr-options.bak").c_str())!=FALSE);
    Check(DeleteFileW(game.c_str())!=FALSE);Check(RemoveDirectoryW(folder.c_str())!=FALSE);
}
}
int wmain(int argc,wchar_t** argv){
    // Used only in a private package fixture to prove a failed prerequisite
    // returns before any renderer installer is invoked.
    wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);
    if(ContractsLauncherRuntime::Parent(self).find(L"RejectedOn12")!=std::wstring::npos){std::fputs("Rejected prerequisite fixture\n",stderr);return 37;}
    if(argc==5&&!std::wcscmp(argv[1],L"--renderer")){
        std::wstring error;
        const bool okay=ContractsLauncherRuntime::Renderer(argv[2],argv[3],!std::wcscmp(argv[4],L"dxvk"),!std::wcscmp(argv[4],L"on12"),error);
        if(!okay)std::fwprintf(stderr,L"%ls\n",error.c_str());return okay?0:1;
    }
    if(argc==4&&!std::wcscmp(argv[1],L"--check")&&!std::wcscmp(argv[2],L"--probe-status")){
        using namespace ContractsLauncherRuntime;
        const bool ready=ContractsConnection::Detail::Environment(L"CONTRACTS_VR_BACKEND")==L"OpenXR"&&
            ContractsConnection::Detail::Environment(L"XR_RUNTIME_JSON")==ContractsConnection::Detail::Environment(L"CONTRACTS_TEST_PROBE_EXPECTED_JSON");
        const std::string report=std::string("{\"ready\":")+(ready?"true":"false")+",\"runtimeName\":\"VirtualDesktop\",\"audioGuid\":\"{fixture-audio-guid}\",\"message\":\"Private host probe fixture\",\"error\":0}";
        return WriteAtomic(argv[3],report.data(),static_cast<DWORD>(report.size()))&&ready?0:3;
    }
    Quotes();Selection();ProfileAudio();ProxyOwnership();ChildEnvironment();OpenXRProcessProbe();
    if(argc==3&&!std::wcscmp(argv[1],L"--steam-fixture"))FreshSteamRenderer(argv[2]);
    const auto devices=ContractsLauncherRuntime::AudioDevices();std::printf("Read-only render endpoint enumeration: %zu devices.\n",devices.size());
    std::printf("Contracts launcher backend: %u checks passed; private INI/proxy fixtures and read-only endpoint queries only.\n",checks);return 0;
}

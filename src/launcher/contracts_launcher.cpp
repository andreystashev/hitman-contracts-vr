// Standalone settings/start window. The existing x86 LaunchVR.exe remains the
// sole injector; the backend owns connection/audio/process supervision.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "contracts_launcher_settings.hpp"
#include "contracts_launcher_runtime.hpp"
#include "contracts_launcher_theme.hpp"
#include "contracts_game_options.hpp"

namespace {
namespace Settings=ContractsLauncherSettings;
namespace Runtime=ContractsLauncherRuntime;
namespace Theme=ContractsLauncherTheme;
constexpr wchar_t WindowClass[]=L"HitmanContractsVRLauncher-r13";
std::wstring PackageWindowClass(std::wstring folder){
    std::replace(folder.begin(),folder.end(),L'/',L'\\');
    if(!folder.empty())CharLowerBuffW(folder.data(),static_cast<DWORD>(folder.size()));
    std::uint64_t hash=14695981039346656037ull;
    for(wchar_t character:folder){
        hash^=static_cast<std::uint16_t>(character);
        hash*=1099511628211ull;
    }
    wchar_t suffix[17]{};
    std::swprintf(suffix,std::size(suffix),L"%016llx",static_cast<unsigned long long>(hash));
    return std::wstring(WindowClass)+L"-"+suffix;
}
constexpr UINT ProgressMessage=WM_APP+20,FinishedMessage=WM_APP+21,DiagnosticsFinished=WM_APP+22;
enum : int {ConnectionPage=210,ModifiersPage=211,SupportPage=212,Profile=300,GamePath=301,BrowseGame=302,RuntimeJson=306,BrowseRuntime=307,Check=304,Status=305,Renderer=308,Diagnostics=309,GameCheats=310,GameMissionSelect=311,Start=320,Save=IDOK,Cancel=IDCANCEL};
struct Editor {
    std::wstring folder;Settings::State settings;
    std::vector<HWND> editable;
    std::vector<HWND> connectionControls,modifierControls,supportControls;
    HWND window=nullptr,status=nullptr,gamePath=nullptr,profile=nullptr,runtimeJson=nullptr,renderer=nullptr,resolution=nullptr,cheats=nullptr,missionSelect=nullptr;
    std::wstring optionsPath;ContractsGameOptions::State gameOptions;bool gameOptionsValid=false;
    bool connectionPage=true;
    HFONT font=nullptr,titleFont=nullptr,smallFont=nullptr;
    HBRUSH background=nullptr,surface=nullptr,input=nullptr;
    HANDLE worker=nullptr,diagnosticsWorker=nullptr;bool busy=false,playing=false,smoke=false;
    int scale=100;unsigned smokeChecks=0;
};
struct Job {HWND window=nullptr;std::wstring folder,outputFolder;Runtime::LaunchSettings settings;bool launch=false;};
struct Result {bool okay=false,launch=false;std::wstring text;};
int Unit(const Editor& editor,int value){return MulDiv(value,editor.scale,100);}
std::wstring Text(HWND control){std::wstring value(static_cast<size_t>(GetWindowTextLengthW(control))+1,L'\0');value.resize(GetWindowTextW(control,value.data(),static_cast<int>(value.size())));return value;}
void SetStatus(Editor& editor,const std::wstring& text){SetWindowTextW(editor.status,text.c_str());SendMessageW(editor.status,EM_SETSEL,0,0);}
HWND Control(Editor& editor,const wchar_t* type,const wchar_t* label,DWORD style,int id,int x,int y,int width,int height){
    HWND window=CreateWindowExW(0,type,label,WS_CHILD|WS_VISIBLE|style,Unit(editor,x),Unit(editor,y),Unit(editor,width),Unit(editor,height),editor.window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(window,WM_SETFONT,reinterpret_cast<WPARAM>(editor.font),FALSE);
    if(_wcsicmp(type,L"BUTTON")==0)Theme::StyleButton(window,editor.scale,Theme::Background);
    return window;
}
HWND Label(Editor& editor,const wchar_t* text,int x,int y,int width,int height){return Control(editor,L"STATIC",text,SS_LEFT,0,x,y,width,height);}
void RefreshGameOptions(Editor& editor){
    if(!editor.cheats||!editor.missionSelect)return;
    auto game=Settings::Trim(Text(editor.gamePath));const auto attributes=GetFileAttributesW(game.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))game=Settings::Path(game,L"HitmanContracts.exe");
    if(!editor.optionsPath.empty()&&!Settings::Same(editor.optionsPath,game)){editor.settings.cheats=-1;editor.settings.missionSelect=-1;}
    editor.optionsPath=game;std::wstring error;editor.gameOptionsValid=ContractsGameOptions::Read(game,editor.gameOptions,error);
    SendMessageW(editor.cheats,BM_SETCHECK,(editor.settings.cheats<0?editor.gameOptionsValid&&editor.gameOptions.cheats:editor.settings.cheats!=0)?BST_CHECKED:BST_UNCHECKED,0);
    SendMessageW(editor.missionSelect,BM_SETCHECK,(editor.settings.missionSelect<0?editor.gameOptionsValid&&editor.gameOptions.missionSelect:editor.settings.missionSelect!=0)?BST_CHECKED:BST_UNCHECKED,0);
    EnableWindow(editor.cheats,!editor.busy&&editor.gameOptionsValid);EnableWindow(editor.missionSelect,!editor.busy&&editor.gameOptionsValid);
    Runtime::LaunchSettings settings;settings.gameExe=game;settings.gameResolution=editor.settings.gameResolution;
    const auto description=Runtime::ResolutionDescription(settings);
    const auto compact=description.substr(0,description.find(L" No launcher resolution override."));
    SetWindowTextW(editor.resolution,(compact+L"\r\nAudio is routed to the headset automatically.").c_str());
    if(!editor.busy)SetStatus(editor,description+L"\r\nCheck headset is optional. Save & play starts the mod.");
}
void Populate(Editor& editor){
    SetWindowTextW(editor.gamePath,editor.settings.gameExe.c_str());
    unsigned index=0;for(unsigned n=0;n<ContractsConnection::Modes.size();++n)if(editor.settings.connection==ContractsConnection::Name(ContractsConnection::Modes[n]))index=n;
    SendMessageW(editor.profile,CB_SETCURSEL,index,0);
    SetWindowTextW(editor.runtimeJson,editor.settings.runtimeJson.c_str());
    SendMessageW(editor.renderer,CB_SETCURSEL,editor.settings.on12?(editor.settings.allowExperimentalOpenGL?4:3):editor.settings.openGL?3:editor.settings.originalWgc?2:editor.settings.dxvk?1:0,0);
    RefreshGameOptions(editor);
    KillTimer(editor.window,8);
}
bool Gather(Editor& editor,std::wstring& error){
    // The game can save its crosshair preference while this window is open.
    Settings::State updated;
    if(!Settings::Load(editor.folder,updated,error))return false;
    updated.gameExe=Settings::Trim(Text(editor.gamePath));
    const auto attributes=GetFileAttributesW(updated.gameExe.c_str());if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))updated.gameExe=Settings::Path(updated.gameExe,L"HitmanContracts.exe");
    if(updated.gameExe.empty()){error=L"Select HitmanContracts.exe.";return false;}
    if(!Settings::Same(updated.gameExe,editor.optionsPath)){RefreshGameOptions(editor);updated.cheats=editor.settings.cheats;updated.missionSelect=editor.settings.missionSelect;}
    const auto index=SendMessageW(editor.profile,CB_GETCURSEL,0,0);if(index<0||static_cast<unsigned>(index)>=ContractsConnection::Modes.size()){error=L"Select a headset connection profile.";return false;}
    const auto mode=ContractsConnection::Modes[static_cast<unsigned>(index)];updated.connection=ContractsConnection::Name(mode);
    updated.runtimeJson=ContractsConnection::IsOpenXR(mode)?Settings::Trim(Text(editor.runtimeJson)):L"";
    const auto rendererIndex=SendMessageW(editor.renderer,CB_GETCURSEL,0,0);
    updated.audioDevice=L"auto";updated.dxvk=rendererIndex==1;updated.originalWgc=rendererIndex==2;updated.openGL=updated.allowExperimentalOpenGL&&rendererIndex==3;
    updated.on12=updated.allowExperimentalOn12&&rendererIndex==(updated.allowExperimentalOpenGL?4:3);updated.renderWidth=0;updated.renderHeight=0;
    if(editor.gameOptionsValid){
        const bool cheats=SendMessageW(editor.cheats,BM_GETCHECK,0,0)==BST_CHECKED,missions=SendMessageW(editor.missionSelect,BM_GETCHECK,0,0)==BST_CHECKED;
        updated.cheats=updated.cheats<0&&cheats==editor.gameOptions.cheats?-1:cheats?1:0;
        updated.missionSelect=updated.missionSelect<0&&missions==editor.gameOptions.missionSelect?-1:missions?1:0;
    }
    editor.settings=updated;return true;
}
Runtime::LaunchSettings LaunchValues(const Editor& editor){Runtime::LaunchSettings result;result.gameExe=editor.settings.gameExe;result.connection=editor.settings.connection;result.runtimeJson=editor.settings.runtimeJson;result.gameResolution=editor.settings.gameResolution;result.dxvk=editor.settings.dxvk;result.originalWgc=editor.settings.originalWgc;result.openGL=editor.settings.openGL;result.on12=editor.settings.on12;result.cheats=editor.settings.cheats;result.missionSelect=editor.settings.missionSelect;return result;}
void ProfileAvailability(Editor& editor){
    const auto index=SendMessageW(editor.profile,CB_GETCURSEL,0,0);const bool available=!editor.busy&&index>=0&&static_cast<unsigned>(index)<ContractsConnection::Modes.size()&&ContractsConnection::IsOpenXR(ContractsConnection::Modes[static_cast<unsigned>(index)]);
    EnableWindow(editor.runtimeJson,available);EnableWindow(GetDlgItem(editor.window,BrowseRuntime),available);
}
void Page(Editor& editor,int page){
    editor.connectionPage=page==ConnectionPage;CheckRadioButton(editor.window,ConnectionPage,SupportPage,page);
    for(const auto control:editor.connectionControls)ShowWindow(control,page==ConnectionPage?SW_SHOW:SW_HIDE);
    for(const auto control:editor.modifierControls)ShowWindow(control,page==ModifiersPage?SW_SHOW:SW_HIDE);
    for(const auto control:editor.supportControls)ShowWindow(control,page==SupportPage?SW_SHOW:SW_HIDE);
    SetWindowTextW(GetDlgItem(editor.window,Save),page==ConnectionPage?L"Save connection":page==ModifiersPage?L"Save modifiers":L"Save settings");
    RedrawWindow(editor.window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
bool SaveSettings(Editor& editor){
    std::wstring error;if(!Gather(editor,error)||!Settings::Save(editor.settings,error)){MessageBoxW(editor.window,error.c_str(),L"Contracts VR settings",MB_OK|MB_ICONERROR);return false;}
    SetStatus(editor,L"Settings saved. Changes apply the next time you start the game.");return true;
}
void Busy(Editor& editor,bool value,bool playing){
    editor.busy=value;editor.playing=value&&playing;for(const auto control:editor.editable)EnableWindow(control,!value);
    for(const int id:{Start,Save,Check,BrowseGame})EnableWindow(GetDlgItem(editor.window,id),!value);ProfileAvailability(editor);
    EnableWindow(editor.cheats,!value&&editor.gameOptionsValid);EnableWindow(editor.missionSelect,!value&&editor.gameOptionsValid);
}
DWORD WINAPI CollectDiagnostics(void* data){
    std::unique_ptr<Job> job(static_cast<Job*>(data));auto result=std::make_unique<Result>();
    wchar_t system[32768]{};GetSystemDirectoryW(system,static_cast<UINT>(std::size(system)));
    const auto powershell=std::wstring(system)+L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    const auto script=Settings::Path(job->folder,L"scripts\\collect-contracts-diagnostics.ps1");
    auto command=Runtime::Detail::Quote(powershell)+L" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+Runtime::Detail::Quote(script)+
        L" -ModDirectory "+Runtime::Detail::Quote(job->folder)+L" -OutputDirectory "+Runtime::Detail::Quote(job->outputFolder);
    if(!job->settings.gameExe.empty())command+=L" -GameExe "+Runtime::Detail::Quote(job->settings.gameExe);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
    if(GetFileAttributesW(script.c_str())==INVALID_FILE_ATTRIBUTES)result->text=L"The diagnostic collector is missing. Reinstall the complete mod package.";
    else if(!CreateProcessW(powershell.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,job->folder.c_str(),&startup,&process))result->text=L"Could not start the local diagnostic collector.";
    else {CloseHandle(process.hThread);const DWORD waited=WaitForSingleObject(process.hProcess,120000);DWORD code=1;
        if(waited==WAIT_TIMEOUT){TerminateProcess(process.hProcess,ERROR_TIMEOUT);WaitForSingleObject(process.hProcess,5000);}
        else if(waited==WAIT_OBJECT_0)GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);
        result->okay=code==0;result->text=result->okay?L"Technical report saved locally in:\r\n"+job->outputFolder+L"\r\nNothing was uploaded. Review the ZIP before sharing it.":waited==WAIT_TIMEOUT?L"The diagnostic collector timed out and was stopped. The game was left running. A partial report folder may remain in the selected location.":L"Could not create the report. Try another writable output folder.";}
    if(!PostMessageW(job->window,DiagnosticsFinished,0,reinterpret_cast<LPARAM>(result.get())))return 0;result.release();return 0;
}
void BeginDiagnostics(Editor& editor){
    if(editor.diagnosticsWorker)return;
    // The report uses the path currently shown; it never saves settings or
    // changes an active launch. The user explicitly chooses a local folder.
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    BROWSEINFOW browse{};browse.hwndOwner=editor.window;browse.lpszTitle=L"Save a technical report locally (nothing is uploaded)";browse.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;
    auto* selected=SHBrowseForFolderW(&browse);wchar_t destination[MAX_PATH]{};
    const bool okay=selected&&SHGetPathFromIDListW(selected,destination);if(selected)CoTaskMemFree(selected);if(SUCCEEDED(initialized))CoUninitialize();if(!okay)return;
    auto job=std::make_unique<Job>();job->window=editor.window;job->folder=editor.folder;job->outputFolder=destination;job->settings.gameExe=Settings::Trim(Text(editor.gamePath));
    const auto attributes=GetFileAttributesW(job->settings.gameExe.c_str());if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))job->settings.gameExe=Settings::Path(job->settings.gameExe,L"HitmanContracts.exe");
    editor.diagnosticsWorker=CreateThread(nullptr,0,CollectDiagnostics,job.get(),0,nullptr);
    if(!editor.diagnosticsWorker){SetStatus(editor,L"Could not start the diagnostic collector.");return;}job.release();EnableWindow(GetDlgItem(editor.window,Diagnostics),FALSE);SetStatus(editor,L"Creating a local technical report. No game files or personal identifiers are collected...");
}
DWORD WINAPI Worker(void* data){
    std::unique_ptr<Job> job(static_cast<Job*>(data));auto result=std::make_unique<Result>();result->launch=job->launch;
    if(job->launch){
        result->okay=Runtime::Start(job->folder,job->settings,result->text,[window=job->window](const std::wstring& text){auto* copy=new std::wstring(text);if(!PostMessageW(window,ProgressMessage,0,reinterpret_cast<LPARAM>(copy)))delete copy;});
        if(result->okay)result->text=L"The game has closed. You can start it again.";
    }else {const auto inspection=Runtime::Inspect(job->folder,job->settings);result->okay=inspection.ready;result->text=inspection.report;}
    if(!PostMessageW(job->window,FinishedMessage,0,reinterpret_cast<LPARAM>(result.get())))return 0;result.release();return 0;
}
void Begin(Editor& editor,bool launch){
    std::wstring error;if(!Gather(editor,error)){MessageBoxW(editor.window,error.c_str(),L"Contracts VR",MB_OK|MB_ICONERROR);return;}
    if(launch&&!Settings::Save(editor.settings,error)){MessageBoxW(editor.window,error.c_str(),L"Contracts VR",MB_OK|MB_ICONERROR);return;}
    auto job=std::make_unique<Job>();job->window=editor.window;job->folder=editor.folder;job->settings=LaunchValues(editor);job->launch=launch;
    Page(editor,ConnectionPage);Busy(editor,true,launch);SetStatus(editor,launch?L"Checking the connection and starting the game...":L"Checking the game, headset and audio...");
    editor.worker=CreateThread(nullptr,0,Worker,job.get(),0,nullptr);
    if(!editor.worker){Busy(editor,false,false);SetStatus(editor,L"Could not start the check or launch.");return;}job.release();if(launch&&!editor.smoke)ShowWindow(editor.window,SW_MINIMIZE);
}
void Browse(Editor& editor){wchar_t path[32768]{};const auto current=Text(editor.gamePath);std::wcsncpy(path,current.c_str(),std::size(path)-1);OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=editor.window;dialog.lpstrFilter=L"Hitman: Contracts\0HitmanContracts.exe\0Applications\0*.exe\0\0";dialog.lpstrFile=path;dialog.nMaxFile=static_cast<DWORD>(std::size(path));dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;dialog.lpstrTitle=L"Select HitmanContracts.exe";if(GetOpenFileNameW(&dialog))SetWindowTextW(editor.gamePath,path);}
void CreateControls(Editor& editor){
    const auto title=Label(editor,L"HITMAN: CONTRACTS",24,22,790,40);SendMessageW(title,WM_SETFONT,reinterpret_cast<WPARAM>(editor.titleFont),0);
    Label(editor,L"Changes apply the next time you start the mod. Current package values are shown.",24,68,790,42);
    Control(editor,L"BUTTON",L"Connection & game",WS_TABSTOP|WS_GROUP|BS_AUTORADIOBUTTON|BS_PUSHLIKE,ConnectionPage,24,127,250,34);
    Control(editor,L"BUTTON",L"Modifiers",WS_TABSTOP|BS_AUTORADIOBUTTON|BS_PUSHLIKE,ModifiersPage,284,127,208,34);
    Control(editor,L"BUTTON",L"Support",WS_TABSTOP|BS_AUTORADIOBUTTON|BS_PUSHLIKE,SupportPage,502,127,208,34);
    const auto connection=[&](HWND control){editor.connectionControls.push_back(control);return control;};
    connection(Label(editor,L"How is your headset connected?",24,184,790,24));
    editor.profile=connection(Control(editor,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL,Profile,24,213,790,180));
    for(const auto mode:ContractsConnection::Modes)SendMessageW(editor.profile,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(ContractsConnection::Label(mode)));editor.editable.push_back(editor.profile);
    connection(Label(editor,L"Connect through Link / Air Link, Virtual Desktop Streamer, or SteamVR before playing.",24,252,790,30));
    connection(Label(editor,L"OpenXR runtime JSON (optional; detected automatically)",24,290,790,24));
    editor.runtimeJson=connection(Control(editor,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,RuntimeJson,24,318,640,30));editor.editable.push_back(editor.runtimeJson);
    connection(Control(editor,L"BUTTON",L"Browse...",WS_TABSTOP|BS_PUSHBUTTON,BrowseRuntime,684,318,132,30));
    connection(Label(editor,L"Game executable or game folder",24,366,790,24));
    editor.gamePath=connection(Control(editor,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,GamePath,24,394,640,30));editor.editable.push_back(editor.gamePath);
    connection(Control(editor,L"BUTTON",L"Browse...",WS_TABSTOP|BS_PUSHBUTTON,BrowseGame,684,394,132,30));
    connection(Control(editor,L"BUTTON",L"Check headset (no game launch)",WS_TABSTOP|BS_PUSHBUTTON,Check,24,445,390,34));
    editor.status=connection(Control(editor,L"EDIT",L"Check is optional and does not launch the game. Save & play starts the mod.",ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,Status,24,505,790,90));
    editor.cheats=Control(editor,L"BUTTON",L"Enable cheats and console",WS_TABSTOP|BS_AUTOCHECKBOX,GameCheats,24,184,790,28);editor.modifierControls.push_back(editor.cheats);editor.editable.push_back(editor.cheats);
    editor.modifierControls.push_back(Label(editor,L"Use the game's native cheat commands. Applies on the next mod launch.",51,214,740,24));
    editor.missionSelect=Control(editor,L"BUTTON",L"Start with the mission selector",WS_TABSTOP|BS_AUTOCHECKBOX,GameMissionSelect,24,247,790,28);editor.modifierControls.push_back(editor.missionSelect);editor.editable.push_back(editor.missionSelect);
    editor.modifierControls.push_back(Label(editor,L"Open the original level selection scene instead of the startup sequence.",51,277,740,24));
    editor.modifierControls.push_back(Label(editor,L"Game renderer",24,320,790,24));
    editor.renderer=Control(editor,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL,Renderer,24,350,790,120);editor.editable.push_back(editor.renderer);editor.modifierControls.push_back(editor.renderer);
    SendMessageW(editor.renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Original (DirectX 8)"));
    SendMessageW(editor.renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"DXVK (Vulkan)"));
    SendMessageW(editor.renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Original (DirectX 8 + Windows Graphics Capture)"));
    if(editor.settings.allowExperimentalOpenGL)SendMessageW(editor.renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Native OpenGL (experimental stereo / optional GPU transport)"));
    if(editor.settings.allowExperimentalOn12)SendMessageW(editor.renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"D3D9On12 (DirectX 12)"));
    editor.modifierControls.push_back(Label(editor,editor.settings.allowExperimentalOn12?
        L"DXVK and D3D9On12 can share scene frames on the GPU. Windows Graphics Capture requires native DirectX 8. Restart after changing renderer.":editor.settings.allowExperimentalOpenGL?
        L"OpenGL preview: post-filter, mirrors, body and aiming overlays remain incomplete. Restart after changing renderer.":
        L"Windows Graphics Capture uses native DirectX 8. Restart after changing renderer.",24,390,790,42));
    const auto support=[&](HWND control){editor.supportControls.push_back(control);return control;};
    support(Label(editor,L"Create a support report after a startup failure or a visual problem.",24,198,790,46));
    support(Label(editor,L"The ZIP contains selected technical fields: mod and game build, Windows / GPU driver versions, connection type, render settings, memory totals, startup stages and fault codes.",24,259,790,78));
    support(Label(editor,L"It excludes names, local paths, device identifiers, raw logs / settings, saves, recordings and memory dumps. Nothing is uploaded automatically. You choose the output folder and whether to share the report.",24,355,790,98));
    support(Control(editor,L"BUTTON",L"Create support report...",WS_TABSTOP|BS_PUSHBUTTON,Diagnostics,24,474,390,36));
    support(Label(editor,L"Startup details are logged locally on each launch. An observed exception may be handled by the game; the report does not label every exception as a crash.",24,532,790,62));
    editor.resolution=Label(editor,L"The game controls its resolution. Audio is routed to the headset automatically.",24,623,790,46);
    Control(editor,L"BUTTON",L"Save & play",WS_TABSTOP|WS_GROUP|BS_PUSHBUTTON,Start,24,682,368,34);
    Control(editor,L"BUTTON",L"Save",WS_TABSTOP|BS_DEFPUSHBUTTON,Save,412,682,264,34);
    Control(editor,L"BUTTON",L"Cancel",WS_TABSTOP|BS_PUSHBUTTON,Cancel,688,682,128,34);
    Populate(editor);ProfileAvailability(editor);Page(editor,ConnectionPage);
}
LRESULT CALLBACK WindowProcedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam){
    auto* editor=reinterpret_cast<Editor*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){editor=static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);editor->window=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(editor));}
    if(!editor)return DefWindowProcW(window,message,wparam,lparam);
    if(message==WM_CREATE){CreateControls(*editor);if(editor->smoke)SetTimer(window,7,50,nullptr);return 0;}
    if(message==WM_PAINT){PAINTSTRUCT paint{};const auto dc=BeginPaint(window,&paint);RECT client{};GetClientRect(window,&client);Theme::DrawBackground(dc,client);EndPaint(window,&paint);return 0;}
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT||message==WM_CTLCOLORLISTBOX){const auto dc=reinterpret_cast<HDC>(wparam);SetTextColor(dc,Theme::Text);const bool field=message!=WM_CTLCOLORSTATIC||reinterpret_cast<HWND>(lparam)==editor->status;SetBkColor(dc,field?Theme::Input:Theme::Background);return reinterpret_cast<LRESULT>(field?editor->input:editor->background);}
    if(message==WM_DRAWITEM&&Theme::HandleDrawItem(reinterpret_cast<const DRAWITEMSTRUCT*>(lparam),editor->font))return TRUE;
    if(message==WM_MEASUREITEM){auto* measure=reinterpret_cast<MEASUREITEMSTRUCT*>(lparam);if(measure&&measure->CtlType==ODT_COMBOBOX){measure->itemHeight=static_cast<UINT>(Unit(*editor,25));return TRUE;}}
    if(message==WM_COMMAND){const int command=LOWORD(wparam),notification=HIWORD(wparam);
        if(command==Profile&&notification==CBN_SELCHANGE){SetWindowTextW(editor->runtimeJson,L"");ProfileAvailability(*editor);return 0;}
        if(command==GamePath&&notification==EN_CHANGE&&!editor->busy){SetTimer(window,8,350,nullptr);return 0;}
        if(command==ConnectionPage||command==ModifiersPage||command==SupportPage){Page(*editor,command);return 0;}
        if(command==Diagnostics){BeginDiagnostics(*editor);return 0;}
        if(editor->busy)return 0;
        if(command==Cancel){SendMessageW(window,WM_CLOSE,0,0);return 0;}
        if(command==BrowseGame){Browse(*editor);return 0;}
        if(command==BrowseRuntime){wchar_t path[32768]{};const auto value=Text(editor->runtimeJson);std::wcsncpy(path,value.c_str(),std::size(path)-1);OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=window;dialog.lpstrFilter=L"OpenXR runtime JSON\0*.json\0\0";dialog.lpstrFile=path;dialog.nMaxFile=static_cast<DWORD>(std::size(path));dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;dialog.lpstrTitle=L"Select a 64-bit OpenXR runtime manifest";if(GetOpenFileNameW(&dialog))SetWindowTextW(editor->runtimeJson,path);return 0;}
        if(command==Save){SaveSettings(*editor);return 0;}if(command==Start||command==Check){Begin(*editor,command==Start);return 0;}
    }
    if(message==ProgressMessage){std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lparam));SetStatus(*editor,*text);return 0;}
    if(message==FinishedMessage){std::unique_ptr<Result> result(reinterpret_cast<Result*>(lparam));if(editor->worker){CloseHandle(editor->worker);editor->worker=nullptr;}Busy(*editor,false,false);SetStatus(*editor,result->text);if(result->launch){ShowWindow(window,SW_RESTORE);SetForegroundWindow(window);if(!result->okay)MessageBoxW(window,result->text.c_str(),L"Starting Contracts VR",MB_OK|MB_ICONERROR);}return 0;}
    if(message==DiagnosticsFinished){std::unique_ptr<Result> result(reinterpret_cast<Result*>(lparam));if(editor->diagnosticsWorker){CloseHandle(editor->diagnosticsWorker);editor->diagnosticsWorker=nullptr;}EnableWindow(GetDlgItem(window,Diagnostics),TRUE);SetStatus(*editor,result->text);MessageBoxW(window,result->text.c_str(),L"Local support report",MB_OK|(result->okay?MB_ICONINFORMATION:MB_ICONERROR));return 0;}
    if(message==WM_TIMER&&wparam==8){KillTimer(window,8);if(!editor->busy)RefreshGameOptions(*editor);return 0;}
    if(message==WM_TIMER&&wparam==7&&editor->smoke){
        KillTimer(window,7);bool okay=editor->gamePath&&IsWindowVisible(GetDlgItem(window,Start));
        okay=okay&&editor->profile&&IsWindowVisible(editor->profile)&&SendMessageW(editor->profile,CB_GETCOUNT,0,0)==5;
        SetWindowTextW(editor->runtimeJson,L"stale-runtime.json");SendMessageW(editor->profile,CB_SETCURSEL,3,0);
        SendMessageW(window,WM_COMMAND,MAKEWPARAM(Profile,CBN_SELCHANGE),reinterpret_cast<LPARAM>(editor->profile));
        okay=okay&&Text(editor->runtimeJson).empty();
        Page(*editor,ModifiersPage);
        okay=okay&&!GetDlgItem(window,100)&&IsWindowVisible(editor->cheats)&&IsWindowVisible(editor->missionSelect)&&
            IsWindowVisible(editor->renderer);
        okay=okay&&!IsWindowVisible(editor->profile)&&!GetDlgItem(window,223)&&!GetDlgItem(window,224);
        // Exercise a deterministic UI baseline without requiring the user's
        // saved renderer to be Original. Smoke never saves these control changes.
        SendMessageW(editor->renderer,CB_SETCURSEL,0,0);
        std::wstring error;okay=okay&&Gather(*editor,error)&&!editor->busy&&editor->settings.audioDevice==L"auto"&&!editor->settings.dxvk&&!editor->settings.renderWidth&&!editor->settings.renderHeight;
        if(editor->gameOptionsValid){const auto pending=editor->settings.cheats;SendMessageW(editor->cheats,BM_SETCHECK,editor->gameOptions.cheats?BST_UNCHECKED:BST_CHECKED,0);
            okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).cheats==(editor->gameOptions.cheats?0:1);editor->settings.cheats=pending;RefreshGameOptions(*editor);}
        okay=okay&&SendMessageW(editor->renderer,CB_GETCOUNT,0,0)==(3+(editor->settings.allowExperimentalOpenGL?1:0)+(editor->settings.allowExperimentalOn12?1:0))&&!LaunchValues(*editor).openGL;
        SendMessageW(editor->renderer,CB_SETCURSEL,1,0);okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).dxvk&&!LaunchValues(*editor).openGL;
        SendMessageW(editor->renderer,CB_SETCURSEL,2,0);okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).originalWgc&&!LaunchValues(*editor).dxvk;
        if(editor->settings.allowExperimentalOpenGL){SendMessageW(editor->renderer,CB_SETCURSEL,3,0);okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).openGL&&!LaunchValues(*editor).dxvk;}
        if(editor->settings.allowExperimentalOn12){SendMessageW(editor->renderer,CB_SETCURSEL,editor->settings.allowExperimentalOpenGL?4:3,0);okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).on12&&!LaunchValues(*editor).dxvk&&!LaunchValues(*editor).openGL;}
        SendMessageW(editor->renderer,CB_SETCURSEL,0,0);
        Page(*editor,SupportPage);okay=okay&&IsWindowVisible(GetDlgItem(window,Diagnostics))&&!IsWindowVisible(editor->renderer);
        Busy(*editor,true,true);okay=okay&&IsWindowEnabled(GetDlgItem(window,Diagnostics))&&IsWindowEnabled(GetDlgItem(window,SupportPage));Busy(*editor,false,false);
        Page(*editor,ConnectionPage);SendMessageW(editor->profile,CB_SETCURSEL,1,0);
        okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).connection==L"Meta"&&LaunchValues(*editor).disableVSync;
        SendMessageW(editor->profile,CB_SETCURSEL,2,0);ProfileAvailability(*editor);okay=okay&&IsWindowEnabled(editor->runtimeJson)&&Gather(*editor,error)&&LaunchValues(*editor).connection==L"VDXR";
        SendMessageW(editor->profile,CB_SETCURSEL,3,0);okay=okay&&Gather(*editor,error)&&LaunchValues(*editor).connection==L"SteamVR";
        editor->smokeChecks=okay?1:0;DestroyWindow(window);return 0;
    }
    if(message==WM_CLOSE){if(editor->busy||editor->diagnosticsWorker){ShowWindow(window,SW_MINIMIZE);return 0;}DestroyWindow(window);return 0;}
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wparam,lparam);
}
int Show(HINSTANCE instance,const std::wstring& folder,const std::wstring& windowClass,bool smoke){
    Editor editor;editor.folder=folder;editor.smoke=smoke;std::wstring error;
    if(!Settings::Load(folder,editor.settings,error)){if(!smoke)MessageBoxW(nullptr,error.c_str(),L"Contracts VR",MB_OK|MB_ICONERROR);return 2;}
    RECT work{};if(!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0))work={0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    editor.scale=std::max(55,static_cast<int>(std::min<LONG>(100,std::min((work.right-work.left-24)*100/840,(work.bottom-work.top-60)*100/744))));
    editor.font=CreateFontW(-Unit(editor,16),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    editor.titleFont=CreateFontW(-Unit(editor,27),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    editor.smallFont=CreateFontW(-Unit(editor,13),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    editor.background=CreateSolidBrush(Theme::Background);editor.surface=CreateSolidBrush(Theme::Surface);editor.input=CreateSolidBrush(Theme::Input);
    WNDCLASSW type{};type.lpfnWndProc=WindowProcedure;type.hInstance=instance;type.lpszClassName=windowClass.c_str();type.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    if(!RegisterClassW(&type)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return 2;
    constexpr DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;RECT bounds{0,0,Unit(editor,840),Unit(editor,744)};AdjustWindowRect(&bounds,style,FALSE);
    const int width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    const auto last=folder.find_last_of(L"\\/");
    const auto parent=last!=std::wstring::npos&&last?folder.find_last_of(L"\\/",last-1):std::wstring::npos;
    const std::wstring title=L"Hitman: Contracts VR - "+folder.substr(parent==std::wstring::npos?0:parent+1);
    HWND window=CreateWindowExW(WS_EX_CONTROLPARENT,windowClass.c_str(),title.c_str(),style,work.left+(work.right-work.left-width)/2,work.top+(work.bottom-work.top-height)/2,width,height,nullptr,nullptr,instance,&editor);
    if(!window)return 2;Theme::StyleWindow(window);ShowWindow(window,smoke?SW_SHOWNOACTIVATE:SW_SHOW);UpdateWindow(window);
    MSG message{};BOOL next=0;while((next=GetMessageW(&message,nullptr,0,0))>0){if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}}
    if(editor.font)DeleteObject(editor.font);if(editor.titleFont)DeleteObject(editor.titleFont);if(editor.smallFont)DeleteObject(editor.smallFont);
    if(editor.background)DeleteObject(editor.background);if(editor.surface)DeleteObject(editor.surface);if(editor.input)DeleteObject(editor.input);
    if(smoke){std::printf("Contracts launcher UI smoke: %s; connection profiles, renderer selection, privacy report available during play; no launch/settings writes.\n",editor.smokeChecks?"passed":"FAILED");return editor.smokeChecks?0:3;}
    return next<0?2:0;
}
std::wstring PackageFolder(){wchar_t path[32768]{};const DWORD count=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));if(!count||count>=std::size(path))return {};std::wstring folder(path,count);const auto slash=folder.find_last_of(L"\\/");return slash==std::wstring::npos?L"":folder.substr(0,slash);}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,wchar_t*,int){
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
    int count=0;wchar_t** arguments=CommandLineToArgvW(GetCommandLineW(),&count);bool smoke=false;
    for(int i=1;i<count;++i)if(std::wcscmp(arguments[i],L"--ui-smoke")==0)smoke=true;
    LocalFree(arguments);
    const auto folder=PackageFolder();
    const auto windowClass=PackageWindowClass(folder);
    const auto mutexName=L"Local\\"+windowClass;
    HANDLE mutex=smoke?nullptr:CreateMutexW(nullptr,FALSE,mutexName.c_str());
    if(mutex&&GetLastError()==ERROR_ALREADY_EXISTS){
        if(const auto existing=FindWindowW(windowClass.c_str(),nullptr)){ShowWindow(existing,SW_RESTORE);SetForegroundWindow(existing);}
        CloseHandle(mutex);return 0;
    }
    const int result=Show(instance,folder,windowClass,smoke);if(mutex)CloseHandle(mutex);return result;
}

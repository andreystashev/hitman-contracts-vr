// Exercises the production settings worker through a private message-only
// window. It never opens a game/window, headset, audio route or user input.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <memory>
#include <atomic>
#include <filesystem>
namespace Fixture {
enum class Mode { Real, CreateFailure, Timeout, ExitFailure };
Mode mode=Mode::Real;
unsigned createCalls=0,waitCalls=0,terminateCalls=0;
HANDLE diagnosticProcess=nullptr;
std::atomic<HANDLE> ownedRealProcess{nullptr};
std::wstring command;
BOOL WINAPI Create(LPCWSTR,LPWSTR,LPSECURITY_ATTRIBUTES,LPSECURITY_ATTRIBUTES,BOOL,DWORD,LPVOID,LPCWSTR,LPSTARTUPINFOW,LPPROCESS_INFORMATION);
DWORD WINAPI Wait(HANDLE,DWORD);
BOOL WINAPI ExitCode(HANDLE,LPDWORD);
BOOL WINAPI Terminate(HANDLE,UINT);
}
#define CreateProcessW Fixture::Create
#define WaitForSingleObject Fixture::Wait
#define GetExitCodeProcess Fixture::ExitCode
#define TerminateProcess Fixture::Terminate
#define wWinMain ContractsLauncherUnusedEntry
#include "launcher/contracts_launcher.cpp"
#undef wWinMain
#undef TerminateProcess
#undef GetExitCodeProcess
#undef WaitForSingleObject
#undef CreateProcessW
namespace Fixture {
std::atomic<unsigned> checks{0};
std::unique_ptr<Result> delivered;
void Expect(bool value,const char* label){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
BOOL WINAPI Create(LPCWSTR app,LPWSTR args,LPSECURITY_ATTRIBUTES processAttributes,LPSECURITY_ATTRIBUTES threadAttributes,BOOL inherit,DWORD flags,LPVOID environment,LPCWSTR directory,LPSTARTUPINFOW startup,LPPROCESS_INFORMATION process){
    ++createCalls;command=args?args:L"";
    Expect(app&&std::wstring(app).find(L"WindowsPowerShell\\v1.0\\powershell.exe")!=std::wstring::npos,"worker only starts system PowerShell, never the supplied fake game");
    Expect((flags&CREATE_NO_WINDOW)!=0&&!inherit,"diagnostics has no console window and inherits no handles");
    if(mode==Mode::CreateFailure){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    if(mode==Mode::Real){
        const BOOL okay=::CreateProcessW(app,args,processAttributes,threadAttributes,inherit,flags,environment,directory,startup,process);
        if(okay){HANDLE retained=nullptr;Expect(DuplicateHandle(GetCurrentProcess(),process->hProcess,GetCurrentProcess(),&retained,PROCESS_TERMINATE|SYNCHRONIZE,FALSE,0)!=FALSE,"test retains only its own helper for emergency cleanup");ownedRealProcess=retained;diagnosticProcess=process->hProcess;}
        return okay;
    }
    process->hProcess=CreateEventW(nullptr,TRUE,FALSE,nullptr);process->hThread=CreateEventW(nullptr,TRUE,FALSE,nullptr);diagnosticProcess=process->hProcess;
    Expect(process->hProcess&&process->hThread,"private fake process uses closeable event handles");return TRUE;
}
DWORD WINAPI Wait(HANDLE process,DWORD milliseconds){
    ++waitCalls;Expect(process==diagnosticProcess,"worker waits only for its diagnostic child");
    if(mode==Mode::Real)return ::WaitForSingleObject(process,milliseconds);
    if(mode==Mode::Timeout&&waitCalls==1){Expect(milliseconds==120000,"hung collection has a finite two-minute deadline");return WAIT_TIMEOUT;}
    if(mode==Mode::Timeout)Expect(milliseconds==5000,"timeout cleanup wait is bounded");
    return WAIT_OBJECT_0;
}
BOOL WINAPI ExitCode(HANDLE process,LPDWORD code){
    Expect(process==diagnosticProcess,"worker reads only its diagnostic child exit code");
    if(mode==Mode::Real)return ::GetExitCodeProcess(process,code);
    *code=mode==Mode::ExitFailure?1:0;return TRUE;
}
BOOL WINAPI Terminate(HANDLE process,UINT code){
    ++terminateCalls;Expect(mode==Mode::Timeout&&process==diagnosticProcess&&code==ERROR_TIMEOUT,"timeout can stop only the owned diagnostic helper");return TRUE;
}
LRESULT CALLBACK Sink(HWND window,UINT message,WPARAM wparam,LPARAM lparam){
    if(message==DiagnosticsFinished){delivered.reset(reinterpret_cast<Result*>(lparam));return 0;}
    return DefWindowProcW(window,message,wparam,lparam);
}
void Write(const std::wstring& path,const std::string& bytes){
    FILE* file=_wfopen(path.c_str(),L"wb");Expect(file!=nullptr,"private fixture file opens");Expect(std::fwrite(bytes.data(),1,bytes.size(),file)==bytes.size(),"private fixture file writes");Expect(std::fclose(file)==0,"private fixture file closes");
}
std::string Read(const std::wstring& path){FILE* file=_wfopen(path.c_str(),L"rb");Expect(file!=nullptr,"private fixture file can be read");std::string bytes;char buffer[2048]{};size_t count=0;while((count=std::fread(buffer,1,sizeof(buffer),file)))bytes.append(buffer,count);std::fclose(file);return bytes;}
void Collect(HWND window,const std::wstring& package,const std::wstring& output,const std::wstring& game,Mode selected){
    mode=selected;createCalls=waitCalls=terminateCalls=0;delivered.reset();diagnosticProcess=nullptr;
    auto job=std::make_unique<Job>();job->window=window;job->folder=package;job->outputFolder=output;job->settings.gameExe=game;
    HANDLE worker=CreateThread(nullptr,0,CollectDiagnostics,job.release(),0,nullptr);Expect(worker!=nullptr,"production diagnostic worker starts on a background thread");
    const ULONGLONG deadline=GetTickCount64()+45000;
    while(!delivered&&GetTickCount64()<deadline){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}if(!delivered)MsgWaitForMultipleObjects(0,nullptr,FALSE,50,QS_ALLINPUT);}
    if(!delivered&&ownedRealProcess.load()){::TerminateProcess(ownedRealProcess.load(),ERROR_TIMEOUT);::WaitForSingleObject(ownedRealProcess.load(),5000);}
    Expect(delivered!=nullptr,"actual worker delivers completion without the settings window or modal dialogs");
    Expect(::WaitForSingleObject(worker,5000)==WAIT_OBJECT_0,"completed worker releases its job and exits");CloseHandle(worker);
    if(const auto retained=ownedRealProcess.exchange(nullptr))CloseHandle(retained);
}
}
int main(){
    using namespace Fixture;
    wchar_t sourcePath[32768]{},current[32768]{};const std::wstring source=L"" __FILE__;
    Expect(GetFullPathNameW(source.c_str(),32768,sourcePath,nullptr)!=0,"source path resolves");
    const auto root=std::filesystem::path(sourcePath).parent_path().parent_path().parent_path().wstring();
    const auto cache=root+L"\\.cache-build";CreateDirectoryW(cache.c_str(),nullptr);
    const auto folder=cache+L"\\launcher-diagnostics-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    const auto package=folder+L"\\mod with spaces",scripts=package+L"\\scripts",output=folder+L"\\report output",gameFolder=folder+L"\\game with spaces",game=gameFolder+L"\\HitmanContracts.exe";
    for(const auto& path:{folder,package,scripts,output,gameFolder})Expect(CreateDirectoryW(path.c_str(),nullptr)!=FALSE,"creates a private ignored fixture folder");
    Write(package+L"\\ContractsVR.exe","private mod fixture, never executed");Write(game,"private game fixture, never executed");
    const std::string originalIni="[Launcher]\r\nConnection=VDXR\r\nGameExe=C:\\not-selected\\HitmanContracts.exe\r\n";
    Write(package+L"\\launcher.ini",originalIni);Write(gameFolder+L"\\HitmanContracts.ini","Resolution 1920x1080\r\nWindow 1\r\n");
    const auto script=scripts+L"\\collect-contracts-diagnostics.ps1";
    Expect(CopyFileW((root+L"\\scripts\\collect-contracts-diagnostics.ps1").c_str(),script.c_str(),TRUE)!=FALSE,"uses the production privacy collector in a package path containing spaces");
    WNDCLASSW type{};type.lpfnWndProc=Sink;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"ContractsDiagnosticsPrivateTestSink";
    Expect(RegisterClassW(&type)!=0,"registers only a private message sink");
    HWND window=CreateWindowExW(0,type.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,type.hInstance,nullptr);Expect(window!=nullptr,"completion sink is a message-only window");
    Expect(GetCurrentDirectoryW(32768,current)!=0,"captures working directory");
    Collect(window,package,output,game,Mode::Real);
    Expect(delivered->okay&&delivered->text.find(L"Nothing was uploaded")!=std::wstring::npos,"actual worker reports successful local-only collection");
    Expect(createCalls==1&&waitCalls==1&&terminateCalls==0,"successful report uses one helper without process termination");
    WIN32_FIND_DATAW found{};HANDLE search=FindFirstFileW((output+L"\\*.zip").c_str(),&found);Expect(search!=INVALID_HANDLE_VALUE,"actual PowerShell invocation creates a support ZIP");if(search!=INVALID_HANDLE_VALUE)FindClose(search);
    HANDLE report=FindFirstFileW((output+L"\\ContractsVR-Diagnostics-*").c_str(),&found);Expect(report!=INVALID_HANDLE_VALUE,"report directory exists");
    std::wstring reportFolder;do{if(found.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){reportFolder=output+L"\\"+found.cFileName;break;}}while(FindNextFileW(report,&found));if(report!=INVALID_HANDLE_VALUE)FindClose(report);
    const auto settings=Read(reportFolder+L"\\settings.json");Expect(settings.find("1920")!=std::string::npos&&settings.find("1080")!=std::string::npos,"unsaved selected game override reaches collector despite a different saved GameExe");
    Expect(Read(package+L"\\launcher.ini")==originalIni&&Read(game)=="private game fixture, never executed","collection does not save settings or modify/execute game fixture");
    Collect(window,package,output,game,Mode::CreateFailure);Expect(!delivered->okay&&createCalls==1&&!waitCalls&&!terminateCalls,"helper creation failure completes cleanly without waiting or stopping a process");
    Collect(window,package,output,game,Mode::ExitFailure);Expect(!delivered->okay&&createCalls==1&&waitCalls==1&&!terminateCalls,"collector failure cannot be reported as successful or terminate the game");
    Collect(window,package,output,game,Mode::Timeout);Expect(!delivered->okay&&delivered->text.find(L"timed out")!=std::wstring::npos&&waitCalls==2&&terminateCalls==1,"hung helper is bounded and timeout explicitly leaves the game running");
    Expect(DeleteFileW(script.c_str())!=FALSE,"removes only the private fixture collector script");
    Collect(window,package,output,game,Mode::CreateFailure);Expect(!delivered->okay&&createCalls==0&&!waitCalls&&!terminateCalls,"missing package collector fails before any process starts");
    wchar_t after[32768]{};GetCurrentDirectoryW(32768,after);Expect(std::wstring(current)==after,"diagnostics leaves launcher working directory unchanged");
    Expect(DestroyWindow(window)!=FALSE,"private completion sink is destroyed");UnregisterClassW(type.lpszClassName,type.hInstance);
    std::printf("Launcher diagnostics integration: %u checks passed; real local collector, safe failure/timeout branches, no game/headset/input.\n",checks.load());
}

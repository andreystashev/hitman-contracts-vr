#include "launcher/contracts_startup_diagnostics.hpp"
#include <cassert>
#include <cstring>
#include <string>
namespace D=ContractsStartupDiagnostics;
namespace {
unsigned checks=0,handled=0;
void Check(bool value){++checks;assert(value);}
LONG CALLBACK Recover(EXCEPTION_POINTERS* info){if(info->ExceptionRecord->ExceptionCode==EXCEPTION_ACCESS_VIOLATION){++handled;return EXCEPTION_CONTINUE_EXECUTION;}return EXCEPTION_CONTINUE_SEARCH;}
}
int main(){
    Check(!std::strcmp(D::Module(L"C:\\Users\\PRIVATE-CANARY\\nvwgf2um.dll"),"nvwgf2um.dll"));
    Check(!std::strcmp(D::Module(L"C:\\PRIVATE-CANARY.dll"),"other-module"));
    Check(!std::strcmp(D::Module(L"C:\\Users\\PRIVATE-CANARY\\D3D8.DLL"),"d3d8.dll"));
    wchar_t temporary[MAX_PATH]{},file[MAX_PATH]{};Check(GetTempPathW(MAX_PATH,temporary)!=0);Check(GetTempFileNameW(temporary,L"csd",0,file)!=0);
    Check(D::Initialize(file));Check(D::observer!=nullptr);auto* recovery=AddVectoredExceptionHandler(0,Recover);Check(recovery!=nullptr);
    D::Stage("capture.create-hal");D::Result(0x8876017cu);
    for(unsigned n=0;n<10;++n){const ULONG_PTR details[]={1,0x12345678};RaiseException(EXCEPTION_ACCESS_VIOLATION,0,2,details);}
    Check(handled==10);Check(D::exceptions==10);RemoveVectoredExceptionHandler(recovery);D::Shutdown();
    FILE* input=_wfopen(file,L"rb");Check(input!=nullptr);std::string text;char buffer[1024]{};size_t bytes=0;while((bytes=std::fread(buffer,1,sizeof(buffer),input)))text.append(buffer,bytes);std::fclose(input);Check(DeleteFileW(file)!=FALSE);
    Check(text.find("capture.create-hal")!=std::string::npos);Check(text.find("0x8876017c")!=std::string::npos);
    Check(text.find("0xc0000005")!=std::string::npos);Check(text.find("availableVirtualMiB")!=std::string::npos);
    Check(text.find("12345678")==std::string::npos);Check(text.find("PRIVATE-CANARY")==std::string::npos);
    unsigned events=0;size_t at=0;while((at=text.find("exception-observed",at))!=std::string::npos){++events;++at;}Check(events==8);
    EXCEPTION_RECORD ignored{};ignored.ExceptionCode=EXCEPTION_BREAKPOINT;EXCEPTION_POINTERS p{&ignored,nullptr};Check(D::Observe(&p)==EXCEPTION_CONTINUE_SEARCH);Check(D::Observe(nullptr)==EXCEPTION_CONTINUE_SEARCH);
    std::printf("Startup diagnostic observer: %u checks passed; exception dispatch retained, bounded technical journal.\n",checks);
}

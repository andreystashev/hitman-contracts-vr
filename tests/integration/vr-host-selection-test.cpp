// Actual bridge initialization, without starting a game, compositor or IPC.
#include "game/core/vr_bridge.cpp"
#include <cstdio>
#include <cstdlib>
#include <string>
namespace {
unsigned checks=0;
void Check(bool okay,const char* name){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",name);std::exit(1);}}
}
int main(){
    using namespace VRHostSelection;
    wchar_t saved[32768]{};const auto count=GetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",saved,32768);
    Check(count<32768,"environment snapshot fits");
    const auto restore=[&]{SetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",count?saved:nullptr);};
    Check(Parse(nullptr)==Backend::Meta&&Parse(L"")==Backend::Meta,"direct legacy launch keeps Meta compatibility");
    Check(Parse(L"OPENXR")==Backend::OpenXR&&Parse(L"meta")==Backend::Meta,"backend parsing ignores case");
    Check(Parse(L"VDXR")==Backend::Invalid&&Parse(L"Auto")==Backend::Invalid,"unresolved profile cannot silently pick another compositor");
    Check(SetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",nullptr)!=FALSE,"clear private test environment");
    VRBridge::Initialize(L"C:\\VR test\\",nullptr);
    Check(std::wstring(VRBridge::hostPath)==L"C:\\VR test\\ContractsVRHost.exe","actual bridge retains Meta host for legacy initialization");
    Check(SetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",L"OpenXR")!=FALSE,"set explicit OpenXR child choice");
    VRBridge::Initialize(L"C:\\VR test\\",nullptr);
    Check(std::wstring(VRBridge::hostPath)==L"C:\\VR test\\ContractsOpenXRHost.exe","actual bridge selects the separate OpenXR host");
    SetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",L"Unexpected");VRBridge::Initialize(L"C:\\VR test\\",nullptr);
    Check(!VRBridge::hostPath[0]&&!VRBridge::Start()&&VRBridge::bridgeError==ERROR_INVALID_PARAMETER,"invalid compositor fails before IPC allocation or process creation");
    const std::wstring oversized(100,L'x');SetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",oversized.c_str());
    VRBridge::Initialize(L"C:\\VR test\\",nullptr);Check(!VRBridge::hostPath[0],"truncated environment never authorizes a host");
    restore();std::printf("Actual bridge backend selection: %u checks passed; no game/headset/process started.\n",checks);
}

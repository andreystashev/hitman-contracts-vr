#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>

// The launcher resolves the connection profile before starting its own game.
// The game passes the selected child environment to its compositor unchanged.
// No machine-wide OpenXR registration or runtime fallback is performed here.
namespace VRHostSelection {
enum class Backend { Meta, OpenXR, Invalid };
inline Backend Parse(const wchar_t* value) {
    if(!value||!*value||!_wcsicmp(value,L"Meta"))return Backend::Meta;
    if(!_wcsicmp(value,L"OpenXR"))return Backend::OpenXR;
    return Backend::Invalid;
}
inline Backend Environment() {
    wchar_t value[32]{};
    const DWORD size=GetEnvironmentVariableW(L"CONTRACTS_VR_BACKEND",value,32);
    return size>=32?Backend::Invalid:Parse(value);
}
inline const wchar_t* Executable(Backend backend) {
    switch(backend){
    case Backend::Meta:return L"ContractsVRHost.exe";
    case Backend::OpenXR:return L"ContractsOpenXRHost.exe";
    default:return nullptr;
    }
}
}

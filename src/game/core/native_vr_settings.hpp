#pragma once

#include <windows.h>
#include <atomic>
#include <string>

namespace ContractsVRSettings {
namespace Detail {
inline std::wstring modFile,vrFile;
inline std::atomic<bool> crosshair{false};
inline std::atomic<bool> physicalReload{true};
}

inline void Initialize(const wchar_t* folder){
    Detail::modFile=folder;
    if(!Detail::modFile.empty()&&Detail::modFile.back()!=L'\\'&&Detail::modFile.back()!=L'/')Detail::modFile+=L'\\';
    Detail::vrFile=Detail::modFile+L"vr.ini";
    Detail::modFile+=L"mod.ini";
    Detail::crosshair=GetPrivateProfileIntW(L"HUD",L"Crosshairs",0,Detail::modFile.c_str())!=0;
    Detail::physicalReload=GetPrivateProfileIntW(L"Weapon",L"PhysicalReload",1,Detail::vrFile.c_str())!=0;
}

inline bool Crosshair(){return Detail::crosshair.load();}
inline bool PhysicalReload(){return Detail::physicalReload.load();}

inline bool SetCrosshair(bool enabled){
    if(Detail::modFile.empty()||
       !WritePrivateProfileStringW(L"HUD",L"Crosshairs",enabled?L"1":L"0",Detail::modFile.c_str()))return false;
    Detail::crosshair=enabled;
    return true;
}
inline bool SetPhysicalReload(bool enabled){
    if(Detail::vrFile.empty()||
       !WritePrivateProfileStringW(L"Weapon",L"PhysicalReload",enabled?L"1":L"0",Detail::vrFile.c_str()))return false;
    Detail::physicalReload=enabled;
    return true;
}
}

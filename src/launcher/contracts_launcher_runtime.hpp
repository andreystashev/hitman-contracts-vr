#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace ContractsLauncherRuntime {
struct Endpoint {
    std::wstring id,name,guid;
    bool isDefault=false;
};
struct LaunchSettings {
    std::wstring gameExe; // Explicit selection from settings; never a developer-machine path.
    std::wstring connection=L"Auto"; // Auto, Meta, VDXR, SteamVR or OpenXR.
    std::wstring runtimeJson; // Optional x64 OpenXR manifest; only child environment changes.
    std::wstring audioDevice=L"auto"; // Legacy INI field; launches always route to the headset.
    std::wstring gameResolution; // Optional saved native startup resolution, for example 3840x2160.
    bool dxvk=true;
    unsigned renderWidth=0,renderHeight=0; // Legacy fields.
    bool disableVSync=true;
    bool openGL=false; // Experimental native OpenGL draw replay, independent of the headset backend.
    bool on12=false; // Explicit D3D8 -> Microsoft D3D9On12 GPU preview.
    bool originalWgc=false; // System D3D8 with Windows Graphics Capture.
    int cheats=-1,missionSelect=-1; // -1 leaves the corresponding native game setting alone.
};
struct Inspection {bool ready=false;std::wstring report;};
using Progress=std::function<void(const std::wstring&)>;
// All functions initialize/release COM on their calling thread. Inspect is
// read-only; Start is a blocking worker, supervises only its own game process,
// and ends the child-only audio selection after it exits. Windows audio
// preferences and the system default endpoint are never modified.
std::vector<Endpoint> AudioDevices();
Inspection Inspect(const std::wstring& packageFolder,const LaunchSettings& settings);
bool Start(const std::wstring& packageFolder,const LaunchSettings& settings,std::wstring& error,Progress progress={});
bool Busy();
// Read-only; describes the selected game INI and any UAC VirtualStore conflict.
std::wstring ResolutionDescription(const LaunchSettings& settings);

namespace Detail {
bool Equal(const std::wstring& a,const std::wstring& b);
std::wstring Quote(const std::wstring& value);
LaunchSettings Automatic(const LaunchSettings& settings);
int SelectAudio(const std::vector<Endpoint>& devices,const std::wstring& runtimeGuid,std::wstring& error);
int SelectAudioForProfile(const std::vector<Endpoint>& devices,const std::wstring& runtimeGuid,const std::wstring& profile,const std::wstring& runtimeName,std::wstring& error);
}
}

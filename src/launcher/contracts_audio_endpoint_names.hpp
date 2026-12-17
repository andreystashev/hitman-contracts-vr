#pragma once
#include <cwctype>
#include <string>

// Friendly-name matching is a fallback only. Exact runtime endpoint IDs still
// take priority. Steam Link exposes its playback output as Steam Streaming
// Speakers; Windows may also expose its virtual microphone in render devices.
namespace ContractsAudioEndpointNames {
enum class Family { Unknown,Meta,VDXR,SteamVR };
inline std::wstring Fold(std::wstring name){
    for(auto& c:name){
        if(c>=wchar_t(0x0410)&&c<=wchar_t(0x042f))c=wchar_t(c+0x20);
        else c=std::towlower(c);
    }
    return name;
}
inline bool SteamMicrophone(const std::wstring& name){
    const auto lower=Fold(name);
    return lower.find(L"steam streaming")!=std::wstring::npos&&
        (lower.find(L"microphone")!=std::wstring::npos||lower.find(L"\x043c\x0438\x043a\x0440\x043e\x0444\x043e\x043d")!=std::wstring::npos);
}
inline Family Classify(std::wstring name){
    if(SteamMicrophone(name))return Family::Unknown;
    name=Fold(name);
    const auto has=[&](const wchar_t* text){return name.find(text)!=std::wstring::npos;};
    if(has(L"oculus")||has(L"meta quest"))return Family::Meta;
    if(has(L"virtual desktop")||has(L"virtualdesktop"))return Family::VDXR;
    for(const auto* token:{L"steam streaming",L"steamvr",L"index hmd",L"valve index",L"htc vive",L"vive pro",L"vive cosmos",L"hp reverb",L"mixed reality",L"pimax",L"bigscreen",L"varjo",L"pico"})
        if(has(token))return Family::SteamVR;
    return Family::Unknown;
}
}

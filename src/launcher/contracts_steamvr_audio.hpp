#pragma once
#include "contracts_connection.hpp"
// Functions are resolved explicitly; the upstream header must not emit import-library references.
#ifndef OPENVR_BUILD_STATIC
#define OPENVR_BUILD_STATIC
#define CONTRACTS_OPENVR_HEADER_STATIC
#endif
#include "openvr.h"
#ifdef CONTRACTS_OPENVR_HEADER_STATIC
#undef OPENVR_BUILD_STATIC
#undef CONTRACTS_OPENVR_HEADER_STATIC
#endif
#include <array>

// A Background OpenVR client reads the existing SteamVR HMD audio property.
// It never becomes a scene application, starts SteamVR, submits images, changes
// audio policy or takes ownership from the OpenXR compositor.
namespace ContractsSteamVRAudio {
struct Api {
    decltype(&vr::VR_InitInternal2) initialize=nullptr;
    decltype(&vr::VR_ShutdownInternal) shutdown=nullptr;
    decltype(&vr::VR_GetGenericInterface) getInterface=nullptr;
};
struct Result {std::wstring endpoint,error;};
inline Result Read(const Api& api){
    Result out;if(!api.initialize||!api.shutdown||!api.getInterface){out.error=L"Installed SteamVR audio query exports are unavailable.";return out;}
    vr::EVRInitError error=vr::VRInitError_None;
    api.initialize(&error,vr::VRApplication_Background,nullptr);
    if(error!=vr::VRInitError_None){out.error=L"SteamVR background audio query is unavailable. Start SteamVR before retrying.";return out;}
    struct Shutdown {const Api& api;~Shutdown(){api.shutdown();}} shutdown{api};
    auto* system=static_cast<vr::IVRSystem*>(api.getInterface(vr::IVRSystem_Version,&error));
    if(!system||error!=vr::VRInitError_None){out.error=L"The installed SteamVR IVRSystem interface cannot report headset audio.";return out;}
    std::array<char,2048> value{};vr::ETrackedPropertyError property=vr::TrackedProp_Success;
    const auto count=system->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,vr::Prop_Audio_DefaultPlaybackDeviceId_String,value.data(),static_cast<std::uint32_t>(value.size()),&property);
    if(property!=vr::TrackedProp_Success||count<2||count>value.size()||value[count-1]!=0||std::memchr(value.data(),0,count-1)){
        out.error=L"SteamVR did not identify its HMD playback device.";return out;}
    const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(count-1),nullptr,0);
    if(!size){out.error=L"SteamVR returned an invalid headset audio identifier.";return out;}
    out.endpoint.resize(static_cast<std::size_t>(size));
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(count-1),out.endpoint.data(),size)!=size){out.endpoint.clear();out.error=L"SteamVR returned an invalid headset audio identifier.";}
    return out;
}
inline Result ReadInstalled(const std::wstring& manifest){
    Result out;
    if(!ContractsConnection::AbsolutePath(manifest)){out.error=L"SteamVR runtime manifest path is unavailable.";return out;}
    const auto library=ContractsConnection::Detail::Join(ContractsConnection::Detail::Parent(manifest),L"bin\\win64\\openvr_api.dll");
    // Validate architecture before asking Windows to load the user's runtime.
    ContractsConnection::Detail::Handle file(CreateFileW(library.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    IMAGE_DOS_HEADER dos{};DWORD count=0;IMAGE_NT_HEADERS64 nt{};LARGE_INTEGER offset{};
    if(!file||!ReadFile(file.value,&dos,sizeof(dos),&count,nullptr)||count!=sizeof(dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<64||dos.e_lfanew>4*1024*1024){out.error=L"Installed SteamVR 64-bit OpenVR library is unavailable.";return out;}
    offset.QuadPart=dos.e_lfanew;
    if(!SetFilePointerEx(file.value,offset,nullptr,FILE_BEGIN)||!ReadFile(file.value,&nt,sizeof(nt),&count,nullptr)||count!=sizeof(nt)||nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC){out.error=L"Installed SteamVR OpenVR library is not x64.";return out;}
    const auto module=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module){out.error=L"Could not load installed SteamVR's audio query interface.";return out;}
    struct Module {HMODULE value;~Module(){FreeLibrary(value);}} owned{module};
    Api api;api.initialize=reinterpret_cast<decltype(api.initialize)>(GetProcAddress(module,"VR_InitInternal2"));api.shutdown=reinterpret_cast<decltype(api.shutdown)>(GetProcAddress(module,"VR_ShutdownInternal"));api.getInterface=reinterpret_cast<decltype(api.getInterface)>(GetProcAddress(module,"VR_GetGenericInterface"));
    return Read(api);
}
}

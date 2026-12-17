// Compiled only into the explicitly selected, BSD-licensed d3d8to9 renderer.
#define WIN32_LEAN_AND_MEAN
#include "shared/graphics/d3d9_on12_api.hpp"
#include <string>
extern "C" __declspec(dllexport) DWORD WINAPI ContractsOn12RendererVersion(){return 1;}

IDirect3D9 *WINAPI ContractsDirect3DCreate9On12(UINT sdk) {
    wchar_t path[MAX_PATH]{};
    if(!GetSystemDirectoryW(path,MAX_PATH))return nullptr;
    const auto file=std::wstring(path)+L"\\d3d9.dll";
    static HMODULE library=LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!library)return nullptr;
    using Create=IDirect3D9*(WINAPI*)(UINT,Args9On12*,UINT);
    const auto create=reinterpret_cast<Create>(GetProcAddress(library,"Direct3DCreate9On12"));
    Args9On12 args{};args.enable=TRUE;
    return create?create(sdk,&args,1):nullptr;
}

void ContractsOn12Presentation(D3DPRESENT_PARAMETERS& parameters) {
    wchar_t value[8]{};
    // Scoped to the child game, never a global driver/display preference.
    // 0 keeps the engine's request; the preview defaults to immediate output.
    const DWORD length=GetEnvironmentVariableW(L"CONTRACTS_VR_DISABLE_VSYNC",value,8);
    if(!length||value[0]!=L'0')parameters.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
}

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <d3d8.h>
struct Vertex {float x,y,z,w;DWORD color;float u,v;};
int wmain(int argc,wchar_t** argv){
    assert(argc==2);HMODULE module=LoadLibraryW(argv[1]);assert(module);
    const auto create=reinterpret_cast<IDirect3D8*(WINAPI*)(UINT)>(GetProcAddress(module,"Direct3DCreate8"));assert(create);
    auto* api=create(D3D_SDK_VERSION);assert(api);
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"ContractsStreamTest";assert(RegisterClassW(&wc));
    HWND window=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPED,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
    D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.hDeviceWindow=window;p.SwapEffect=D3DSWAPEFFECT_DISCARD;p.BackBufferWidth=p.BackBufferHeight=64;p.BackBufferFormat=D3DFMT_A8R8G8B8;
    IDirect3DDevice8* device=nullptr;assert(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&p,&device)));
    IDirect3DVertexBuffer8* buffer=nullptr;constexpr DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1;
    assert(SUCCEEDED(device->CreateVertexBuffer(112,D3DUSAGE_DYNAMIC,fvf,D3DPOOL_DEFAULT,&buffer)));
    D3DVERTEXBUFFER_DESC desc{};assert(SUCCEEDED(buffer->GetDesc(&desc))&&desc.Size==112&&desc.Usage==D3DUSAGE_DYNAMIC&&desc.Pool==D3DPOOL_DEFAULT);
    Vertex vertices[]={{0,0,.5f,1,0xffff0000,0,0},{64,0,.5f,1,0xffff0000,1,0},{0,64,.5f,1,0xffff0000,0,1},{64,64,.5f,1,0xffff0000,1,1}};
    BYTE* memory=nullptr;assert(SUCCEEDED(buffer->Lock(0,0,&memory,D3DLOCK_DISCARD)));std::memcpy(memory,vertices,112);assert(SUCCEEDED(buffer->Unlock()));
    IDirect3DSurface8* back=nullptr;assert(SUCCEEDED(device->GetRenderTarget(&back)));
    IDirect3DSurface8* targets[3]{};for(auto& t:targets)assert(SUCCEEDED(device->CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,FALSE,&t)));
    device->SetRenderState(D3DRS_ZENABLE,FALSE);device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
    assert(SUCCEEDED(device->SetVertexShader(fvf)));assert(SUCCEEDED(device->SetStreamSource(0,buffer,sizeof(Vertex))));
    const auto draw=[&](unsigned index){assert(SUCCEEDED(device->SetRenderTarget(targets[index],nullptr)));assert(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff000000,1,0)));
        assert(SUCCEEDED(device->BeginScene()));assert(SUCCEEDED(device->DrawPrimitive(D3DPT_TRIANGLESTRIP,0,2)));assert(SUCCEEDED(device->EndScene()));};
    draw(0);
    // Queue red, then explicitly discard and write green while red can
    // still be in flight. Driver renaming must keep red intact.
    for(auto& v:vertices)v.color=0xff00ff00;
    assert(SUCCEEDED(buffer->Lock(0,0,&memory,D3DLOCK_DISCARD)));std::memcpy(memory,vertices,112);assert(SUCCEEDED(buffer->Unlock()));draw(1);
    // An ordinary partial lock must retain positions/UVs and other vertices.
    for(unsigned i=0;i<4;++i){const DWORD blue=0xff0000ff;assert(SUCCEEDED(buffer->Lock(i*sizeof(Vertex)+16,4,&memory,0)));std::memcpy(memory,&blue,4);assert(SUCCEEDED(buffer->Unlock()));vertices[i].color=blue;}
    assert(SUCCEEDED(buffer->Lock(0,0,&memory,D3DLOCK_READONLY)));assert(!std::memcmp(memory,vertices,112));assert(SUCCEEDED(buffer->Unlock()));draw(2);
    IDirect3DSurface8* staging=nullptr;assert(SUCCEEDED(device->CreateImageSurface(64,64,D3DFMT_A8R8G8B8,&staging)));
    for(unsigned i=0;i<3;++i){assert(SUCCEEDED(device->CopyRects(targets[i],nullptr,0,staging,nullptr)));D3DLOCKED_RECT lock{};assert(SUCCEEDED(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY)));
        for(unsigned y=1;y<63;++y)for(unsigned x=1;x<63;++x){DWORD pixel=0;std::memcpy(&pixel,static_cast<BYTE*>(lock.pBits)+y*lock.Pitch+x*4,4);assert(pixel==(i==0?0xffff0000u:i==1?0xff00ff00u:0xff0000ffu));}assert(SUCCEEDED(staging->UnlockRect()));}
    assert(SUCCEEDED(device->SetRenderTarget(back,nullptr)));staging->Release();for(auto* t:targets)t->Release();back->Release();buffer->Release();
    assert(SUCCEEDED(device->Reset(&p)));device->Release();api->Release();DestroyWindow(window);
    std::puts("Actual On12 dynamic quad: exact queued red/green/blue GPU images with explicit DISCARD, partial writes retain position/UV, readonly bytes, original descriptor and Reset passed.");return 0;
}

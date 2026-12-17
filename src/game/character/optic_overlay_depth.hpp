#pragma once
#include <d3d8.h>

namespace OpticOverlayDepth {
// Scope-model materials share the world's depth buffer. Treat that owned
// camera overlay as an overlay, without changing its texture, blend or fog.
template<class Draw>HRESULT DrawCall(IDirect3DDevice8* device,Draw draw,float verticalScale=1.f){
    DWORD z=0,write=0;
    if(!device||FAILED(device->GetRenderState(D3DRS_ZENABLE,&z))||
       FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE,&write)))return draw();
    if(z&&FAILED(device->SetRenderState(D3DRS_ZENABLE,FALSE)))return draw();
    if(write&&FAILED(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE))){
        if(z)device->SetRenderState(D3DRS_ZENABLE,z);
        return draw();
    }
    D3DMATRIX projection{};
    bool scaled=false;
    if(verticalScale!=1.f&&SUCCEEDED(device->GetTransform(D3DTS_PROJECTION,&projection))){
        auto adjusted=projection;
        for(auto& row:adjusted.m)row[1]*=verticalScale;
        scaled=SUCCEEDED(device->SetTransform(D3DTS_PROJECTION,&adjusted));
    }
    const auto result=draw();
    if(scaled)device->SetTransform(D3DTS_PROJECTION,&projection);
    if(write)device->SetRenderState(D3DRS_ZWRITEENABLE,write);
    if(z)device->SetRenderState(D3DRS_ZENABLE,z);
    return result;
}
}

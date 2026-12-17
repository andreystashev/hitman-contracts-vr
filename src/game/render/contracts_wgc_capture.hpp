#pragma once
#include "shared/ipc/wgc_frame_ipc.hpp"

struct IDirect3DDevice8;

namespace ContractsWgc {
struct ProducerStats {
    std::uint64_t submitted=0,failed=0,fallbacks=0;
    bool active=false;
    Fault fault=Fault::Inactive;
    HRESULT result=S_OK;
};
bool Capture(IDirect3DDevice8* device,unsigned eye,const VRIPC::EyeMetadata& metadata);
bool Streaming();
void MarkGameplay();
void Idle();
void Reset();
ProducerStats ProducerSnapshot();
}

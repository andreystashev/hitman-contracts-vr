#pragma once
#include "contracts_on12_capture.hpp"

namespace DxvkGPU {
bool Configure(bool enabled);
void Reset();
void CpuPublished(unsigned mask);
void Poll();
D3D8GPU::Result Try(IUnknown* source,unsigned eye,VRIPC::EyeMetadata& metadata);

struct Stats {
    bool enabled=false,deviceVerified=false;
    std::uint64_t queued=0,ready=0,busy=0,failures=0;
    const char* reason="disabled";
};
Stats Snapshot();
}

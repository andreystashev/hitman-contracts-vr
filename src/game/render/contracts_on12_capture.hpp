#pragma once
#include "shared/ipc/vr_ipc.hpp"
struct IUnknown;
namespace D3D8GPU {
enum class Result { Fallback, Busy, Published };
struct Stats {
    bool enabled=false,deviceOn12=false;
    std::uint64_t copies=0,busy=0,failures=0;
    std::uint32_t presentationInterval=0;
    std::uint32_t multisampleType=0;
    const char* reason="disabled";
};
void Configure(bool enabled);
Result Try(IUnknown* device,unsigned eye,VRIPC::EyeMetadata& metadata);
void CpuPublished(unsigned mask);
void Reset();
Stats Snapshot();
}

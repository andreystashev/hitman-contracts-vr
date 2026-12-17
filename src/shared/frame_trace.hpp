#pragma once
#include <atomic>
#include <cstdint>
namespace FrameTrace {
// Opt-in SPSC diagnostics. The render thread only writes bounded memory; the
// worker drains it to disk. No file I/O or locks are added to presentation.
struct Frame {
    std::uint32_t tick=0;
    std::uint64_t intervalUs=0,gameUs=0,gameCpuUs=0,captureUs=0,readbackUs=0,
        callbackUs=0,presentUs=0,beforeCaptureUs=0,boundaryUs=0;
};
inline std::atomic<bool> enabled{false};
inline std::atomic<unsigned> written{0},read{0};
inline std::atomic<std::uint64_t> dropped{0};
inline constexpr unsigned Capacity=4096;
inline Frame queue[Capacity];
inline void Publish(const Frame& frame){
    const auto head=written.load(std::memory_order_relaxed);
    if(head-read.load(std::memory_order_acquire)>=Capacity){++dropped;return;}
    queue[head%Capacity]=frame;written.store(head+1,std::memory_order_release);
}
inline bool Read(Frame& frame){
    const auto tail=read.load(std::memory_order_relaxed);if(tail==written.load(std::memory_order_acquire))return false;
    frame=queue[tail%Capacity];read.store(tail+1,std::memory_order_release);return true;
}
}

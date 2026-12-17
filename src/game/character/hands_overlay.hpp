#pragma once
#include "shared/ipc/hands_ipc.hpp"
#include <cstdint>

// Game-side consumer of the host's 6DOF hand channel (stage A of
// HANDS-6DOF-PLAN-RU.md): reads the freshest controller poses at the frame
// boundary and stamps hand markers into the captured BGRA frame before it is
// published to the headset. OnBoundary/Stamp run on the game's render thread;
// the worker thread only retries the mapping open.
namespace HandsOverlay {

struct Status {
    bool connected;                 // consumer mapping opened
    bool hostAlive;                 // producer heartbeat within 5 s
    bool leftFresh, rightFresh;     // pose valid and younger than 100 ms
    std::uint64_t stamped;          // frames with at least one marker
};

// Worker thread: (re)opens the shared mapping if the host has not created it
// yet (it appears after the host's Source::Open, i.e. after F9).
void Tick();

// Render thread, from the frame boundary callback: seqlock-read the latest
// tracking frame. A torn read keeps the previous sample.
void OnBoundary();

// Projects both hands with the same camera delta the transform hook applied
// to this frame and stamps small disc markers. `delta` is the row-major
// T(-p)*R matrix from BuildCameraDelta for this eye (row-vector convention,
// so u = (v,1)*delta); `fov` are the per-eye tangents the projection hook
// installed for this frame (left,right,up,down). Tracking space maps onto the
// old game camera frame as (x,y,-z)*unitsPerMetre, matching the lean term.
// Returns true when at least one marker was stamped.
bool Stamp(std::uint8_t* bgra, std::uint32_t width, std::uint32_t height,
           std::uint32_t stride, const float delta[16], const float fov[4],
           float unitsPerMetre, float minDepthUnits);

Status Snapshot();

} // namespace HandsOverlay

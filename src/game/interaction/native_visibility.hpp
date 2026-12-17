#pragma once
#include <cstdint>

namespace NativeVisibility {
struct Settings {
    bool hidePlayerMainView=true;
    bool showPlayerMainView=true;
};
struct Stats {
    bool enabled=false,installed=false,active=false;
    std::uintptr_t player=0,lastCaller=0;
    std::uint32_t activeTick=0,lastFlags=0;
    std::uint64_t calls=0,hidden=0,passthrough=0,rejected=0,shown=0;
    std::uint64_t tieShown=0;
};
using Log=void(*)(const char*);
// Renderer-independent CPU visibility policy. Both the native OpenGL manager
// and D3D manager use this same WantViewPrimHide consumer before GPU drawing.
// MinHook must already be initialized; the separate mirror policy is untouched.
bool Install(Settings settings,Log log);
// Camera/render thread: activate only after applying the main VR camera.
// Also clear before copying any other view's camera, and reactivate on a main
// camera copy, so an auxiliary view in the same frame cannot inherit it.
// Clear at each frame boundary and on menus, tracking loss or camera changes.
// Visibility runs before projection construction, so projectionApplied is
// deliberately not required. This does not change any player mesh flags.
void SetActive(std::uintptr_t player,bool active);
// Strict main camera scope for native skin draws; never the cached-list fallback.
bool ActiveForDraw(std::uintptr_t player);
// Cheap rejection only: camera-published geometry for the current render
// thread. A matching cache must still pass ActiveForDraw before correction.
std::uintptr_t CandidateGeometryForDraw();
Stats Snapshot();
} // namespace NativeVisibility

#pragma once
#include <cstdint>
namespace NativeBillboards {
using Log=void(*)(const char*);
struct Stats {
 bool installed=false,enabled=false;
 std::uint64_t calls=0,applied=0,rejected=0,passthrough=0;
 std::uintptr_t lastOwner=0,lastCaller=0;
};
// Only native Moon/Cloud ZGEOM billboard resets in the tracked main view.
// No geometry, authored transforms, view position, sky spheres or particles
// are changed. Game units are the same scale used by NativeCamera.
bool Install(bool enabled,Log log,float unitsPerMetre=100.f);
Stats Snapshot();
}

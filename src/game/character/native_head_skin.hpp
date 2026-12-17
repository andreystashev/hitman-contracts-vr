#pragma once
#include <cstdint>
namespace NativeHeadSkin {
struct Stats {
    bool installed=false;
    std::uint64_t calls=0,applied=0,headMatrices=0,rejected=0,passthrough=0;
    std::uint64_t torsoFrames=0,leanFrames=0;
    std::uint64_t stereoCorrections=0;
    std::uint64_t ownerSkips=0,shadowPasses=0,renderStateReads=0,renderStateFailed=0;
    std::uint64_t metadataBuilds=0,metadataHits=0;
    std::uint64_t viewSkips=0,rendererSkips=0,targetSkips=0;
    unsigned colorWriteMask=0;
    float torsoAngle=0;
    std::uint64_t eyeCacheSamples=0,eyeCacheMismatches=0;
    float eyeCacheDeltaMetres[3]{},maximumEyeCacheDeltaMetres=0,eyeNeckDistanceMetres=0;
    std::uintptr_t lastOwner=0,lastCaller=0,lastPalette=0;
    std::uintptr_t lastTarget=0,lastSceneTarget=0,lastBackbuffer=0;
    unsigned lastEye=0;
};
using Log=void(*)(const char*);
// Copies only palettes fetched by the three verified D3D skinned draw paths
// in the scoped main VR view. HEAD descendants and direct NECK skin collapse
// at posed NECK, eliminating mixed skin triangles crossing the eye near plane.
// Physical lean bends only the first-person torso palette. Arms, original
// bones and attachments retain their native poses. Depth passes and auxiliary
// cameras retain the complete original head and native palette.
bool Install(bool enabled,Log log,bool uprightTorso=false,float unitsPerMetre=100.f);
Stats Snapshot();
} // namespace NativeHeadSkin

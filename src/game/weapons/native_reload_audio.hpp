#pragma once
#include "physical_reload_profiles.hpp"
#include <cstdint>

namespace NativeReloadAudio {
bool Initialize();
void Play(const PhysicalReload::Profile& profile,PhysicalReload::Cue cue,unsigned side);
void PlayEmpty(unsigned side);
void PlayHolster(bool stored,unsigned side);
void PlayInventory(bool stored,bool firearm,unsigned side);
std::uint64_t Played();
void Shutdown();
}

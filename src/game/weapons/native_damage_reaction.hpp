#pragma once
#include <cstdint>

namespace NativeDamageReaction {
using Log=void(*)(const char*);
struct Stats {
    bool installed=false;
    std::uint64_t calls=0,suppressed=0,passthrough=0;
    std::uintptr_t lastPlayer=0,lastClip=0;
};
// Only the final, nonfatal ZHITMAN2 damage-reaction animation dispatch is
// suppressed. Health, pain sounds, notifications, cooldowns, death and native
// action state execute in the original damage function before this boundary.
bool Install(bool enabled,Log log);
Stats Snapshot();
}

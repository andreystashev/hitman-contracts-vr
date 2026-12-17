#pragma once
#include <array>
#include <cstdint>

// WGL_EXT_swap_control belongs to the current window. Never activate a foreign
// context to change/restore it; retain a bounded lease until its window returns.
namespace SwapControl {
enum class Change {None,Applied,Restored,Failed};
class Policy {
    struct Lease {std::uintptr_t window=0;int original=0;};
    std::array<Lease,8> leases{};
public:
    template<class Set>Change Step(std::uintptr_t window,bool owned,bool disable,int interval,Set set){
        if(!window||!owned||interval<0)return Change::None;
        Lease* lease=nullptr;Lease* free=nullptr;
        for(auto& item:leases){if(item.window==window)lease=&item;else if(!item.window&&!free)free=&item;}
        if(disable){
            if(!interval)return Change::None;
            if(!lease&&!free)return Change::None;
            if(!set(0))return Change::Failed;
            if(!lease){free->window=window;free->original=interval;}
            return Change::Applied;
        }
        if(!lease)return Change::None;
        // Another owner changed the interval after us. Preserve its choice.
        if(interval){*lease={};return Change::None;}
        if(!set(lease->original))return Change::Failed;
        *lease={};return Change::Restored;
    }
};
}

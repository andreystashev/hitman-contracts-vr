#pragma once
#include "shared/ipc/hands_ipc.hpp"

// Rendering consumes one coherent source sample per stereo pair. Native
// trigger/action polling remains independent and always reads latest raw IPC.
namespace NativeHandsPair {
struct Sample {
    Hands::TrackingFrame frame{};
    std::uintptr_t player=0;
    std::uint64_t pair=0;
    std::uint32_t recenter=0;
    bool valid=false;
    void Reset(){*this={};}
    bool Select(std::uintptr_t owner,std::uint32_t zero,std::uint64_t id,const Hands::TrackingFrame& live,
                DWORD now,Hands::TrackingFrame& output) {
        if(!owner||!live.present||!live.mounted||!Hands::Fresh(live.head,now)){Reset();return false;}
        if(!id||!valid||player!=owner||recenter!=zero||pair!=id||!Hands::Fresh(frame.head,now)) {
            frame=live;player=owner;recenter=zero;pair=id;valid=id!=0;
        } else {
            // Explicit loss supersedes a frozen visual pose immediately.
            // Do not revive it later in this same pair or extend any ticks.
            for(unsigned h=0;h<2;++h)if(!Hands::Fresh(live.hands[h].pose,now)) {
                frame.hands[h].pose.orientationValid=false;frame.hands[h].pose.positionValid=false;
                frame.hands[h].inputValid=false;
            }
        }
        output=frame;return true;
    }
};
}

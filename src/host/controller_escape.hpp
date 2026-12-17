#pragma once
#include <cstdint>

namespace ControllerEscape {
struct Output {bool escape=false,shift=false;};
// Retail CheatMenu is Shift+Escape. Separate both edges by more than one
// native frame rather than relying on SendInput order within a host poll.
class State {
public:
    Output Step(bool requested,bool shiftWanted,bool shiftDown,std::uint32_t now,std::uint32_t context){
        if(previousShift_&&!shiftDown){shiftReleased_=now;shiftReleaseValid_=true;}
        previousShift_=shiftDown;
        if(!requested)blocked_=false;
        const bool edge=requested&&!previousRequest_;previousRequest_=requested;
        if((pending_||pulse_)&&context!=context_){pending_=pulse_=false;blocked_=requested;}
        const bool recentShift=shiftReleaseValid_&&now-shiftReleased_<40;
        if(edge&&!blocked_&&(shiftDown||shiftWanted||recentShift)){
            pending_=true;pulse_=false;started_=now;due_=now+40;context_=context;
        }
        if(pending_){
            if(now-started_>250){pending_=false;blocked_=requested;}
            else if(!shiftDown&&!recentShift&&static_cast<std::int32_t>(now-due_)>=0){pending_=false;pulse_=true;pulseTick_=now;}
        }
        if(pulse_&&now-pulseTick_>=60)pulse_=false;
        const bool escape=!blocked_&&!pending_&&(pulse_||requested);
        if(previousEscape_&&!escape){escapeReleased_=now;escapeReleaseValid_=true;}
        previousEscape_=escape;
        const bool afterEscape=escapeReleaseValid_&&now-escapeReleased_<40;
        return {escape,shiftWanted&&!pending_&&!escape&&!afterEscape};
    }
    void Reset(){*this={};}
private:
    bool previousShift_=false,previousRequest_=false,previousEscape_=false;
    bool shiftReleaseValid_=false,escapeReleaseValid_=false,pending_=false,pulse_=false,blocked_=false;
    std::uint32_t shiftReleased_=0,escapeReleased_=0,started_=0,due_=0,pulseTick_=0,context_=0;
};
}

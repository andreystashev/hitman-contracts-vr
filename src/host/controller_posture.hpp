#pragma once
#include <cstdint>

namespace ControllerPosture {
// Native Sneak is a tap alias (Space); Crouch is a hold alias (Control).
// A short B enters sneak, a450ms hold latches crouch, and the next B clears
// either posture. Native observations keep tap toggles coherent after focus
// changes or a genuine keyboard/script posture change.
class State {
    enum class Pulse {Idle,Down,Gap};
    Pulse pulse=Pulse::Idle;
    bool down=false,consumed=false,crouch=false,sneak=false,awaiting=false;
    unsigned queued=0;
    std::uint32_t since=0,pulseSince=0,requested=0;
    void Toggle(std::uint32_t now){sneak=!sneak;awaiting=true;requested=now;if(queued<4)++queued;}
public:
    struct Output {bool sneakTap=false,crouchHold=false,preventsRun=false;};
    Output Step(bool pressed,std::uint32_t now,bool valid=false,bool nativeSneak=false,bool nativeCrouch=false){
        if(valid){
            if(!awaiting||nativeSneak==sneak||now-requested>=700){sneak=nativeSneak;awaiting=false;}
        }
        if(pressed&&!down){
            since=now;consumed=false;
            if(crouch||sneak||(valid&&nativeCrouch)){
                crouch=false;if(sneak)Toggle(now);consumed=true;
            }
        }
        if(pressed&&!consumed&&now-since>=450){crouch=true;consumed=true;}
        if(!pressed&&down&&!consumed){
            // A slow polling interval may cross the hold deadline at release.
            if(now-since>=450)crouch=true;else Toggle(now);
        }
        down=pressed;
        if(!pressed)consumed=false;
        if(pulse==Pulse::Down&&now-pulseSince>=80){pulse=Pulse::Gap;pulseSince=now;}
        else if(pulse==Pulse::Gap&&now-pulseSince>=50)pulse=Pulse::Idle;
        if(pulse==Pulse::Idle&&queued){--queued;pulse=Pulse::Down;pulseSince=now;}
        // A posture gesture takes priority over running immediately, before
        // the native observer has acknowledged its key edge. The bounded
        // acknowledgement window also works without a native UI channel.
        const bool pending=awaiting&&now-requested<700;
        return {pulse==Pulse::Down,crouch,pressed||sneak||crouch||pending||
            pulse!=Pulse::Idle||queued!=0||(valid&&nativeCrouch)};
    }
    // Native menus release held keys; keep deliberate crouch preference but
    // discard incomplete gestures/tap pulses. A focus reset clears everything.
    void CancelPress(){down=consumed=awaiting=false;pulse=Pulse::Idle;queued=0;}
    bool CrouchHeld()const{return crouch;}
    void Reset(){*this={};}
};

// Short X holsters/draws; only a deliberate650ms hold drops the native item.
class ItemGesture {
    bool down=false,consumed=false;
    std::uint32_t since=0;
public:
    struct Output {bool drop=false,holster=false;};
    Output Step(bool pressed,std::uint32_t now){
        Output out;
        if(pressed&&!down){since=now;consumed=false;}
        if(pressed&&!consumed&&now-since>=650){out.drop=true;consumed=true;}
        if(!pressed&&down&&!consumed){if(now-since>=650)out.drop=true;else out.holster=true;}
        down=pressed;if(!pressed)consumed=false;return out;
    }
    void Reset(){*this={};}
};
}

#pragma once
#include <cstdint>

namespace ActionGesture {
enum class Mode : std::uint32_t { Native, Preview, Expanded, Tap, Cancel };
constexpr std::uint32_t HoldMs=235, MinimumKeyMs=55, ReceiptMs=150;
inline bool Compact(Mode mode){return mode==Mode::Preview||mode==Mode::Tap||mode==Mode::Cancel;}

struct Output {bool key=false,expanded=false;Mode mode=Mode::Native;};
class State {
    bool held=false,expanded=false;
    std::uint32_t started=0,released=0;
    Mode tail=Mode::Native;
public:
    Output Update(bool down,std::uint32_t now){
        if(down){
            if(!held){held=true;expanded=false;started=now;tail=Mode::Native;}
            if(now-started>=HoldMs)expanded=true;
            return {true,expanded,expanded?Mode::Expanded:Mode::Preview};
        }
        if(held){
            held=false;released=now;
            tail=expanded?Mode::Expanded:Mode::Tap;
        }
        if(tail!=Mode::Native&&now-released<ReceiptMs)
            return {tail==Mode::Tap&&now-started<MinimumKeyMs,false,tail};
        return {};
    }
    void Reset(){*this={};}
};
}

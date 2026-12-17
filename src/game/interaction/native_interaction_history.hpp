#pragma once
#include <array>
#include <cstdint>

namespace NativeInteractionHistory {
// Only native reference numbers and copied game labels cross to the writer.
// Both arrays and the masks use left, then right.
struct State {
    std::uint32_t scene=0,player=0,selected=0,wheelCount=0;
    std::array<std::uint32_t,2> hands{},managed{},holsters{};
    unsigned activeMask=0,gripMask=0,validMask=0;
    std::uint32_t suspect=0,reporter=0;
    int alarmPercent=-1;
    bool wheel=false;
};
struct Event {
    const char* name="";
    const char* detail="";
    std::uint32_t sequence=0,tick=0,item=0,subject=0,observer=0;
    int hand=-1,code=0,result=0;
    char label[64]{},outfit[64]{};
    State state;
};
}

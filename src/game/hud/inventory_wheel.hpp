#pragma once

#include <cmath>
#include <cstdint>
#include <cwchar>

namespace InventoryWheel {
constexpr unsigned Capacity=50, VisibleCapacity=10, CaptionLength=36;
struct Item {
    std::uint32_t reference=0;
    wchar_t caption[CaptionLength]{};
};
struct View {
    std::uint32_t open=0,count=0,selected=0;
    Item items[Capacity]{};
};
static_assert(sizeof(View)==12+Capacity*(4+CaptionLength*2),"Inventory wheel x86/x64 layout");

inline bool Valid(const View& view) {
    return view.open&&view.count&&view.count<=Capacity&&view.selected<view.count&&
        view.items[view.selected].reference&&std::wmemchr(view.items[view.selected].caption,0,CaptionLength);
}

inline unsigned Wrap(int index,unsigned count) {
    if(!count)return 0;
    const auto length=static_cast<int>(count);
    const auto wrapped=index%length;
    return static_cast<unsigned>(wrapped<0?wrapped+length:wrapped);
}

inline unsigned WindowFirst(unsigned selected,unsigned count) {
    return count>VisibleCapacity?Wrap(static_cast<int>(selected)-static_cast<int>(VisibleCapacity/2),count):0;
}
struct Scroll {
    bool armed=false;
    void Reset(){armed=false;}
    int Update(float x,float y) {
        if(!std::isfinite(x)||!std::isfinite(y)){Reset();return 0;}
        if(std::hypot(x,y)<.34f)armed=true;
        if(!armed||std::fabs(x)<.62f||std::fabs(x)<std::fabs(y))return 0;
        armed=false;
        return x>0.f?1:-1;
    }
};
}

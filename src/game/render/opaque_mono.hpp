#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace OpaqueMono {
struct Rect {unsigned x=0,y=0,width=0,height=0;};
inline Rect Fit(unsigned width,unsigned height,float viewAspect,float imageAspect){
    if(!width||!height||!std::isfinite(viewAspect)||!std::isfinite(imageAspect)||viewAspect<=0||imageAspect<=0)return {};
    Rect r{0,0,width,height};
    if(imageAspect>viewAspect)r.height=std::max(1u,static_cast<unsigned>(height*viewAspect/imageAspect));
    else r.width=std::max(1u,static_cast<unsigned>(width*imageAspect/viewAspect));
    r.x=(width-r.width)/2;r.y=(height-r.height)/2;return r;
}
// One native camera image, opaque through the entire eye FOV. Letterboxing
// preserves its aspect ratio; even native alpha0 pixels become opaque.
inline bool Compose(const unsigned char* source,unsigned width,unsigned height,unsigned stride,float viewAspect,std::vector<std::uint32_t>& output){
    const auto rect=Fit(width,height,viewAspect,static_cast<float>(width)/std::max(1u,height));
    if(!source||stride<width*4||!rect.width||!rect.height)return false;
    output.assign(static_cast<std::size_t>(width)*height,0xff000000u);
    for(unsigned y=0;y<rect.height;++y){
        const auto* row=source+static_cast<std::size_t>(y)*height/rect.height*stride;
        for(unsigned x=0;x<rect.width;++x){const auto* pixel=row+static_cast<std::size_t>(x)*width/rect.width*4;
            output[(y+rect.y)*width+x+rect.x]=0xff000000u|(std::uint32_t(pixel[2])<<16)|(std::uint32_t(pixel[1])<<8)|pixel[0];}
    }
    return true;
}
}

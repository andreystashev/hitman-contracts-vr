#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
namespace NativeOpticMask {
// The original keyhole overlay leaves narrow uncovered horizontal strips.
// Fill only its outer bands; retain the central native aperture unchanged.
inline void Edges(std::uint8_t* pixels,unsigned width,unsigned height,unsigned rows){
    if(!pixels||!width||!height)return;
    rows=std::min(rows,height/4);
    auto* words=reinterpret_cast<std::uint32_t*>(pixels);
    std::fill_n(words,static_cast<std::size_t>(width)*rows,0xff000000u);
    std::fill_n(words+static_cast<std::size_t>(width)*(height-rows),static_cast<std::size_t>(width)*rows,0xff000000u);
}
}

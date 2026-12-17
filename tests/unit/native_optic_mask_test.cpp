#include "game/weapons/native_optic_mask.hpp"
#include <array>
#include <cstdio>
int main(){
    std::array<std::uint32_t,160> pixels;pixels.fill(0xffabcdef);
    NativeOpticMask::Edges(reinterpret_cast<std::uint8_t*>(pixels.data()),10,16,2);
    for(unsigned y=0;y<16;++y)for(unsigned x=0;x<10;++x)
        if(pixels[y*10+x]!=(y<2||y>=14?0xff000000u:0xffabcdefu))return 1;
    NativeOpticMask::Edges(nullptr,10,16,2);
    NativeOpticMask::Edges(reinterpret_cast<std::uint8_t*>(pixels.data()),10,16,1000);
    for(unsigned y=4;y<12;++y)for(unsigned x=0;x<10;++x)if(pixels[y*10+x]!=0xffabcdefu)return 1;
    std::puts("Native optic aperture edges: central image preserved; opaque bounded outer rows passed.");
}

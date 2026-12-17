#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <limits>
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#endif

namespace FrameCopy {
inline bool ValidLayout(std::uint32_t width,std::uint32_t height,std::size_t stride) {
    if(!width||!height)return false;
    const std::size_t row=std::size_t(width)*4;
    if(row/4!=width)return false; // multiplication overflow on a 32-bit producer
    return stride>=row&&stride<=std::numeric_limits<std::size_t>::max()/height;
}
// Source is borrowed and never mutated. Destination is tightly packed BGRA8.
// Normalize undefined X8/transparent A8 alpha while publishing, rather than
// materializing an extra full image in the capture module.
inline bool BGRA(std::uint8_t* dest,const std::uint8_t* source,
                 std::uint32_t width,std::uint32_t height,std::size_t stride,bool forceOpaque) {
    if(!dest||!source||!ValidLayout(width,height,stride))return false;
    const std::size_t row=std::size_t(width)*4;
    if(!forceOpaque&&stride==row){std::memcpy(dest,source,row*height);return true;}
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    // Full-resolution shared images can fill the render thread's cache.
    // Stream aligned large writes and publish them only after the store fence.
    if(forceOpaque&&row*height>=8u*1024u*1024u&&((reinterpret_cast<std::uintptr_t>(dest)|row)&15u)==0){
        const auto opaque=_mm_set1_epi32(~0x00ffffff);
        for(std::uint32_t y=0;y<height;++y){
            auto* out=reinterpret_cast<__m128i*>(dest+std::size_t(y)*row);
            const auto* in=reinterpret_cast<const __m128i*>(source+std::size_t(y)*stride);
            for(std::size_t x=0;x<row/sizeof(__m128i);++x){
                _mm_stream_si128(out+x,_mm_or_si128(_mm_loadu_si128(in+x),opaque));
            }
        }
        _mm_sfence();
        return true;
    }
#endif
    for(std::uint32_t y=0;y<height;++y){
        auto* out=dest+std::size_t(y)*row;
        const auto* in=source+std::size_t(y)*stride;
        if(!forceOpaque){std::memcpy(out,in,row);continue;}
        for(std::uint32_t x=0;x<width;++x){
            const auto offset=std::size_t(x)*4;
            std::uint32_t pixel;std::memcpy(&pixel,in+offset,4);
            pixel|=0xff000000u;std::memcpy(out+offset,&pixel,4);
        }
    }
    return true;
}
}

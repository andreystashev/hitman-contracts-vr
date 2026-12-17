#pragma once
#include "wrist_control_hints.hpp"
#include "wrist_ui_canvas.hpp"

namespace WristControlHints {
inline WristUICanvas::Image Draw(const Lines& lines){
    WristUICanvas::Image out;if(!lines.count||lines.count>6)return out;
    out.width=Width;out.height=Height(lines);out.pixels.resize(out.width*out.height);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=static_cast<LONG>(out.width);
    info.bmiHeader.biHeight=-static_cast<LONG>(out.height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* data=nullptr;HDC dc=CreateCompatibleDC(nullptr);HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    if(!dc||!bitmap||!data){if(bitmap)DeleteObject(bitmap);if(dc)DeleteDC(dc);out.pixels.clear();return out;}
    const auto previousBitmap=SelectObject(dc,bitmap);
    std::memset(data,0,out.pixels.size()*sizeof(std::uint32_t));
    HFONT font=CreateFontW(-27,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Bahnschrift SemiCondensed");
    const auto previousFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
    for(unsigned row=0;row<lines.count;++row){
        RECT area{static_cast<LONG>(Margin),static_cast<LONG>(Margin+row*RowHeight),static_cast<LONG>(Width-Margin),static_cast<LONG>(Margin+(row+1)*RowHeight)};
        DrawTextW(dc,lines.text[row],-1,&area,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
    GdiFlush();WristUICanvas::Finalize(out,static_cast<const std::uint32_t*>(data));
    SelectObject(dc,previousFont);DeleteObject(font);SelectObject(dc,previousBitmap);DeleteObject(bitmap);DeleteDC(dc);return out;
}
}

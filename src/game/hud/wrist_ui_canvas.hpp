#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "shared/ipc/native_ui_ipc.hpp"
#include "wrist_menu.hpp"

// Shared raster path for the compositor and an HMD-free BMP review fixture.
// Native values are shown only while their validated snapshot is fresh.
namespace WristUICanvas {
constexpr unsigned Width=480,HudWidth=192,MenuHeight=240,HudHeight=72;
constexpr unsigned StatusGap=20,StatusWidth=170,StatusHeight=144,ActionRowHeight=44;
inline bool AlarmLit(const NativeUIIPC::Frame& state){return state.vitalsValid&&state.alarm>.025f&&(state.tick/300)%2==0;}
inline unsigned CanvasWidth(const NativeUIIPC::Frame& state,bool menu,bool showActions=true){return menu?Width:
    showActions&&NativeUIIPC::ValidActions(state.actions)?Width+StatusGap+StatusWidth:HudWidth;}
inline unsigned Height(const NativeUIIPC::Frame& state,bool menu,bool showActions=true){return menu?MenuHeight:
    showActions&&NativeUIIPC::ValidActions(state.actions)?std::max(StatusHeight,16+state.actions.count*ActionRowHeight):HudHeight;}
struct Image {unsigned width=0,height=0;std::vector<std::uint32_t> pixels;};
// GDI paints white antialiased coverage on black. LibOVR quads require
// premultiplied alpha: keep that coverage in RGB and add only a thin dark
// contour to alpha, leaving all empty space completely transparent.
inline void Finalize(Image& image,const std::uint32_t* source){
    for(unsigned y=0;y<image.height;++y)for(unsigned x=0;x<image.width;++x){
        const auto index=y*image.width+x;
        const unsigned coverage=std::max({(source[index]>>16)&255,(source[index]>>8)&255,source[index]&255});
        unsigned edge=0;
        for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
            const int px=static_cast<int>(x)+dx,py=static_cast<int>(y)+dy;
            if(px>=0&&py>=0&&px<static_cast<int>(image.width)&&py<static_cast<int>(image.height)){
                const auto pixel=source[static_cast<unsigned>(py)*image.width+static_cast<unsigned>(px)];
                edge=std::max(edge,std::max({(pixel>>16)&255,(pixel>>8)&255,pixel&255}));
            }
        }
        const unsigned alpha=coverage+(edge*190/255)*(255-coverage)/255;
        image.pixels[index]=(alpha<<24)|(coverage<<16)|(coverage<<8)|coverage;
    }
}
inline Image Draw(const NativeUIIPC::Frame& state,bool menu,unsigned selected,bool showActions=true){
    const bool actions=!menu&&showActions&&NativeUIIPC::ValidActions(state.actions);
    Image out;out.width=CanvasWidth(state,menu,showActions);out.height=Height(state,menu,showActions);
    out.pixels.resize(out.width*out.height);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=static_cast<LONG>(out.width);
    info.bmiHeader.biHeight=-static_cast<LONG>(out.height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* data=nullptr;HDC dc=CreateCompatibleDC(nullptr);HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    if(!dc||!bitmap||!data){if(bitmap)DeleteObject(bitmap);if(dc)DeleteDC(dc);out.pixels.clear();return out;}
    const auto oldBitmap=SelectObject(dc,bitmap);
    auto box=[&](int x,int y,int w,int h,COLORREF color){RECT r{x,y,x+w,y+h};HBRUSH brush=CreateSolidBrush(color);FillRect(dc,&r,brush);DeleteObject(brush);};
    auto text=[&](int x,int y,const wchar_t* value,int size,COLORREF color,bool spaced=false){
        HFONT font=CreateFontW(-size,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Bahnschrift SemiCondensed");
        const auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);
        const int previous=SetTextCharacterExtra(dc,spaced?3:0);
        TextOutW(dc,x,y,value,static_cast<int>(wcslen(value)));
        SetTextCharacterExtra(dc,previous);SelectObject(dc,old);DeleteObject(font);
    };
    const COLORREF light=RGB(255,255,255);
    box(0,0,static_cast<int>(out.width),static_cast<int>(out.height),RGB(0,0,0));
    wchar_t value[64]{};
    if(!menu&&!actions){
        if(state.vitalsValid)swprintf(value,64,L"HP %d",state.health);else wcscpy(value,L"HP \u2014");
        text(12,8,value,26,light);
        if(state.vitalsValid)box(12,47,132*std::clamp(state.health,0,100)/100,2,light);
        if(AlarmLit(state))text(164,8,L"!",26,light);
    }
    if(actions){
        for(unsigned row=0;row<state.actions.count;++row){const int y=8+static_cast<int>(row)*ActionRowHeight;
            const bool current=state.actions.first+row==state.actions.selected;
            if(current)text(4,y,L"›",26,light);
            HFONT font=CreateFontW(-23,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Bahnschrift SemiCondensed");
            const auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,light);
            RECT bounds{27,y,static_cast<LONG>(Width)-8,y+static_cast<LONG>(ActionRowHeight)-2};
            DrawTextW(dc,state.actions.caption[row],-1,&bounds,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS|DT_NOPREFIX);
            SelectObject(dc,old);DeleteObject(font);
        }
        // Only the information needed during held-Y actions: health and
        // the two native magazine/reserve counts. No opaque card or footer.
        constexpr int status=Width+StatusGap;
        if(state.vitalsValid)swprintf(value,64,L"HP %d",state.health);else wcscpy(value,L"HP \u2014");
        text(status+8,8,value,23,light);
        if(state.vitalsValid)box(status+8,43,(StatusWidth-16)*std::clamp(state.health,0,100)/100,2,light);
        if(AlarmLit(state))text(status+145,8,L"!",23,light);
        for(unsigned side=0;side<2;++side){
            const int y=62+static_cast<int>(side)*36;
            text(status+8,y,side?L"R":L"L",22,light);
            const auto& ammo=state.ammo[side];
            if(!NativeUIIPC::ValidAmmo(ammo))wcscpy(value,L"\u2014");
            else if(ammo.reserve<0)swprintf(value,64,L"%d / \u2014",ammo.magazine);
            else swprintf(value,64,L"%d / %d",ammo.magazine,ammo.reserve);
            text(status+36,y,value,22,light);
        }
    }else if(menu){
        for(unsigned row=0;row<WristMenu::Count;++row){const int y=8+static_cast<int>(row)*44;
            if(row==selected)text(4,y,L"›",26,light);
            text(27,y,WristMenu::Label(row),24,light);
        }
    }
    GdiFlush();const auto* source=static_cast<const std::uint32_t*>(data);
    Finalize(out,source);
    SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);return out;
}
inline Image DrawAmmo(const NativeUIIPC::Ammunition& ammo){
    Image out;if(!NativeUIIPC::ValidAmmo(ammo))return out;
    out.width=256;out.height=96;out.pixels.resize(out.width*out.height);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=256;info.bmiHeader.biHeight=-96;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* data=nullptr;HDC dc=CreateCompatibleDC(nullptr);HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    if(!dc||!bitmap||!data){if(bitmap)DeleteObject(bitmap);if(dc)DeleteDC(dc);out.pixels.clear();return out;}
    const auto oldBitmap=SelectObject(dc,bitmap);RECT rect{0,0,256,96};
    HBRUSH bg=CreateSolidBrush(RGB(0,0,0));FillRect(dc,&rect,bg);DeleteObject(bg);
    HFONT font=CreateFontW(-43,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Bahnschrift SemiCondensed");
    const auto oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
    wchar_t value[64];if(ammo.reserve>=0)swprintf(value,64,L"%d / %d",ammo.magazine,ammo.reserve);else swprintf(value,64,L"%d / \u2014",ammo.magazine);
    DrawTextW(dc,value,-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);GdiFlush();
    const auto* source=static_cast<const std::uint32_t*>(data);
    Finalize(out,source);
    SelectObject(dc,oldFont);DeleteObject(font);SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);return out;
}
inline bool Save(const Image& image,const wchar_t* path){
    if(image.pixels.size()!=image.width*image.height)return false;
    BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+static_cast<DWORD>(image.pixels.size()*4);
    BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=static_cast<LONG>(image.width);info.biHeight=-static_cast<LONG>(image.height);
    info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
    FILE* output=_wfopen(path,L"wb");if(!output)return false;
    const bool okay=std::fwrite(&file,sizeof(file),1,output)==1&&std::fwrite(&info,sizeof(info),1,output)==1&&std::fwrite(image.pixels.data(),4,image.pixels.size(),output)==image.pixels.size();
    std::fclose(output);return okay;
}
}

#pragma once

#include "game/camera/native_camera_math.hpp"
#include <algorithm>
#include <cstring>

namespace NativeFrontendLayout {
using namespace NativeCameraMath;
enum class Screen {None, Main, Equipment};
enum class FooterFocus {None, Back, Accept};
struct Canvas {
    unsigned width=0,height=0;
    float listBottom=0.f;
    FooterFocus footer=FooterFocus::None;
};
struct Transform {
    float x=1.f,y=1.f,dx=0.f,dy=0.f; // scale about screen centre, then offset in pixels
};

inline bool StandardWindow(const char* name) {
    if(!name)return false;
    for(const auto* window:{"MainMenu","ConfirmationDialog","OptionsMenu","GraphicsMenu","GraphicsMenu1","GraphicsMenu2",
                            "SoundMenu","ControlsMenu","ButtonMenu","LoadMenu","SaveMenu","DeleteMenu","NewGameMenu",
                            "DifficultyMenu","LoadDifficultyMenu","SaveErrorDialog","CreditsMenu"})
        if(!std::strcmp(name,window))return true;
    return false;
}

struct Viewport {float x,y,width,height;};
inline float MainScale(Canvas canvas) {
    return std::clamp(std::min(canvas.width/1480.f,canvas.height/760.f),.70f,3.f);
}
inline bool ResizeViewport(Canvas canvas,Viewport& area) {
    if(!std::isfinite(area.x)||!std::isfinite(area.y)||!std::isfinite(area.width)||!std::isfinite(area.height)||
       area.x<0.f||area.y<0.f||area.width<=0.f||area.height<=0.f||
       area.width>.6f||area.height>.5f||area.x+area.width>1.f||area.y+area.height>1.f)return false;
    const float scale=MainScale(canvas);
    const Viewport next{.5f+(area.x-.5f)*scale,.5f+(area.y-.5f)*scale,area.width*scale,area.height*scale};
    if(next.x<0.f||next.y<0.f||next.x+next.width>1.f||next.y+next.height>1.f)return false;
    area=next;
    return true;
}

inline bool Footer(Canvas canvas,Vec3 pixel) {
    return pixel.y>canvas.height-100.f&&(pixel.x<160.f||pixel.x>canvas.width-160.f);
}
inline bool ListPosition(Canvas canvas,const char* name,Vec3 pixel) {
    return name&&name[0]&&(name[1]=='#'||!std::strcmp(name,"Normal"))&&
        pixel.x>=.5f*canvas.width&&pixel.y>=22.f&&!Footer(canvas,pixel);
}
inline Transform Widget(Screen screen,Canvas canvas,const char* name,Vec3 pixel) {
    const float w=static_cast<float>(canvas.width),h=static_cast<float>(canvas.height);
    if(screen==Screen::None||w<640||h<400||!Finite(pixel))return {};
    const auto is=[&](const char* key){return name&&!std::strcmp(name,key);};
    if(screen==Screen::Main) {
        // Scroll areas render local glyphs to their own surface. The parent
        // sprite places that surface in the menu and receives the resize.
        if((is("Normal")||is("ScrollText"))&&pixel.x==0.f&&pixel.z==0.f)return {};
        const float scale=MainScale(canvas);
        return {scale,scale};
    }

    const float scale=std::clamp(std::min(w/1710.f,h/935.f),.60f,2.8f);
    const float top=.143f*h,bottom=.797f*h;
    const float typeScale=1.14f*scale;
    const auto vertical=[&](float rate,float from,float to){
        return to-.5f*h+(.5f*h-from)*rate;
    };
    if(is("SelectionBar")&&pixel.y>h-100.f&&canvas.footer!=FooterFocus::None){
        // Both native footer bars span 592 pixels. Fit the stock strip to
        // a single relocated button, using its actual focused control.
        const bool back=canvas.footer==FooterFocus::Back;
        const float width=.138f*w/592.f;
        const float center=(back?.245f:.755f)*w+(back?42.f:-43.f)*typeScale;
        return {width,typeScale,center-.069f*w-w*.5f+(w*.5f-pixel.x)*width,vertical(typeScale,h-50.f,.831f*h)};
    }
    if(Footer(canvas,pixel)){
        const float from=pixel.x<w*.5f?36.f:w-40.f;
        const float to=pixel.x<w*.5f?.245f*w:.755f*w;
        return {typeScale,typeScale,to-w*.5f+(w*.5f-from)*typeScale,vertical(typeScale,h-50.f,.831f*h)};
    }
    if(is("EquipmentBacklight")||is("EquipmentBorder")||is("SpecItemBacklight")||is("SpecItemBorder")){
        const float rate=(bottom-top)/(h-89.f);
        return {scale,rate,0.f,vertical(rate,34.f,top)};
    }
    if(is("ImageBackground")){
        const float rate=.325f*h/(h*2.f/3.f-76.f);
        return {scale,rate,0.f,vertical(rate,56.f,.23f*h)};
    }
    if(is("DetailsBackground")){
        const float rate=.208f*h/(h/3.f-87.f);
        return {scale,rate,0.f,vertical(rate,h*2.f/3.f+32.67f,.567f*h)};
    }
    if(is("MultiLineText"))
        return {typeScale,typeScale,(scale-typeScale)*(pixel.x-w*.5f),vertical(typeScale,h*2.f/3.f-3.f,.558f*h)};
    if(is("SpecTitle"))
        return {scale,scale,0.f,vertical(scale,34.f,top)};
    const float rows=std::min(1.48f*scale,(bottom-top-18.f)/std::max(24.f,canvas.listBottom-34.f));
    const float font=std::min(typeScale,.94f*rows);
    if(is("SelectionBar")){
        // Stock places the list strip six pixels below the text widget.
        // Share the row's anchor and glyph scale, including on a dense list.
        const float row=pixel.y-6.f;
        return {scale,font,0.f,vertical(rows,34.f,top)+(rows-font)*(row-h*.5f)-4.f*font};
    }
    if(ListPosition(canvas,name,pixel)){
        // Keep the stock spacing between row anchors independent of the
        // glyph size, preserving the font's proportions in long inventories.
        return {font,font,(scale-font)*(pixel.x-w*.5f),
                vertical(rows,34.f,top)+(rows-font)*(pixel.y-h*.5f)};
    }
    return {scale,rows,0.f,vertical(rows,34.f,top)};
}

inline bool Apply(const Transform& layout,const Basis& native,Vec3 origin,Basis& basis,Vec3& position) {
    // The native menu sprite billboards are already in camera space,
    // with their own depth and one projected pixel per basis unit.
    if(!Finite(origin)||origin.z<=1.f||!Finite(native.right)||!Finite(native.up)||
       native.right.x<=0.f||native.up.y<=0.f||
       std::fabs(native.right.y)+std::fabs(native.right.z)>.02f*native.right.x||
       std::fabs(native.up.x)+std::fabs(native.up.z)>.02f*native.up.y)return false;
    position={origin.x*layout.x+native.right.x*layout.dx,
              origin.y*layout.y-native.up.y*layout.dy,origin.z};
    basis={native.forward,Scale(native.up,layout.y),Scale(native.right,layout.x)};
    return Finite(position);
}
}

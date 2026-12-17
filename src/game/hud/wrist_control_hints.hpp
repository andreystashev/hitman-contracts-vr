#pragma once
#include "shared/ipc/hands_ipc.hpp"
#include "shared/ipc/native_ui_ipc.hpp"
#include <cmath>

namespace WristControlHints {
constexpr unsigned Width=640,RowHeight=36,Margin=8;
constexpr float PhysicalWidth=.30f;
struct Lines {const wchar_t* text[6]{};unsigned count=0,key=0;};
inline bool ReadEnabled(const wchar_t* modIni){return GetPrivateProfileIntW(L"UI",L"WristControlHints",0,modIni)!=0;}
inline Lines Describe(unsigned side,bool firearm,bool anyFirearm,bool nativeGrip){
    Lines out;if(side>1)return out;
    out.key=1+(side<<3)+(firearm?4u:0u)+(anyFirearm?2u:0u)+(nativeGrip?1u:0u);
    if(!side){
        if(firearm)out.text[out.count++]=L"Trigger - fire left weapon";
        out.text[out.count++]=L"Hold Y - actions / inventory";
        out.text[out.count++]=L"X - holster / hold - drop";
        out.text[out.count++]=L"Stick - move / click - sprint";
        out.text[out.count++]=nativeGrip?L"Grip - grab / hold - support weapon":L"Hold grip - sprint";
    }else{
        out.text[out.count++]=firearm?L"Trigger - fire":L"Trigger - use weapon";
        if(anyFirearm)out.text[out.count++]=L"A - reload";
        out.text[out.count++]=L"B - sneak / hold - crouch";
        out.text[out.count++]=L"Stick - turn";
        out.text[out.count++]=L"Hold stick click - recenter";
        if(nativeGrip)out.text[out.count++]=L"Grip - grab / drag body";
    }
    return out;
}
inline unsigned Height(const Lines& lines){return lines.count?Margin*2+RowHeight*lines.count:0;}
inline bool FiniteBasis(const float* matrix){
    for(unsigned i=0;i<9;++i)if(!std::isfinite(matrix[i]))return false;
    for(unsigned row=0;row<3;++row){float length=0;
        for(unsigned axis=0;axis<3;++axis)length+=matrix[row*3+axis]*matrix[row*3+axis];
        if(length<.9f||length>1.1f)return false;
    }
    return true;
}
// Explicit controls are readable without a palm gesture, but cannot remain
// floating behind the viewer or after either tracking stream has expired.
inline bool Wanted(const NativeUIIPC::Frame& state,const Hands::TrackingFrame& tracking,unsigned side,
                   DWORD now,bool active,bool enabled,bool actionsHeld){
    if(side>1||!active||!enabled||actionsHeld||!NativeUIIPC::Fresh(state,now)||!state.gameplay||state.menuRoot||state.briefing||
       (state.enabled&(NativeUIIPC::NativeWrist|NativeUIIPC::Cinematic|NativeUIIPC::Scope|NativeUIIPC::Binocular))||NativeUIIPC::ValidActions(state.actions)||
       !tracking.present||!tracking.mounted||!tracking.hands[side].inputValid||
       !Hands::Fresh(tracking.head,now)||!Hands::Fresh(tracking.hands[side].pose,now)||!FiniteBasis(tracking.head.rotation))return false;
    const auto& head=tracking.head;const auto& hand=tracking.hands[side].pose;
    const float dx=hand.position[0]-head.position[0],dy=hand.position[1]-head.position[1],dz=hand.position[2]-head.position[2];
    const float distance=dx*dx+dy*dy+dz*dz;
    const float forward=-(dx*head.rotation[6]+dy*head.rotation[7]+dz*head.rotation[8]);
    return std::isfinite(distance)&&distance>=.0225f&&distance<=2.25f&&std::isfinite(forward)&&forward>.04f;
}
inline bool Anchor(const Hands::TrackingFrame& tracking,unsigned side,const Lines& lines,float position[3]){
    if(side>1||!lines.count||lines.count>6||!FiniteBasis(tracking.head.rotation))return false;
    const auto& head=tracking.head;const auto& hand=tracking.hands[side].pose;
    const float below=.06f+PhysicalWidth*Height(lines)/Width*.5f;
    for(unsigned axis=0;axis<3;++axis){
        position[axis]=hand.position[axis]+head.rotation[axis]*(side?.025f:-.025f)-head.rotation[3+axis]*below;
        if(!std::isfinite(position[axis]))return false;
    }
    return true;
}
}

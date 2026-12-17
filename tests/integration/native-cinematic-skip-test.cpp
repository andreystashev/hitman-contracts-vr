// ROOT-INVOKED INPUT TEST: reads the existing UI channel without writing it;
// requires verified cinematic metadata plus foreground PID, then sends only
// the Escape pulse produced by the real production controller mapper for A.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "shared/ipc/native_ui_ipc.hpp"
#include "host/controller_input.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
bool ReadOnly(const NativeUIIPC::Shared* shared,NativeUIIPC::Frame& output){
    if(!shared||shared->magic!=NativeUIIPC::Magic||shared->version!=3||shared->bytes!=sizeof(*shared))return false;
    for(unsigned retry=0;retry<10;++retry){
        const LONG before=shared->sequence;if(before&1){SwitchToThread();continue;}
        MemoryBarrier();const auto copy=shared->frame;MemoryBarrier();
        if(before==shared->sequence){output=copy;return true;}
    }
    return false;
}
bool Foreground(DWORD expected){DWORD actual=0;GetWindowThreadProcessId(GetForegroundWindow(),&actual);return actual==expected;}
bool OnlyEscape(const ControllerInput::Output& output){
    for(unsigned key=0;key<output.keys.size();++key)if(output.keys[key]!=(key==ControllerInput::Escape))return false;
    return !output.leftMouse&&!output.rightMouse&&!output.recenter&&!output.fire[0]&&!output.fire[1]&&
        !output.actionList&&!output.actionStep&&!output.briefingStep&&!output.briefingConfirm&&!output.briefingBack&&
        !output.menuStep&&!output.menuTab&&!output.menuZoom&&!output.menuConfirm&&!output.menuBack&&!output.handMenuOpen&&
        output.handMenuCommand==WristMenu::Command::None&&!output.wheel&&output.mouseX==0&&output.mouseY==0;
}
UINT Escape(bool down){INPUT input{};input.type=INPUT_KEYBOARD;input.ki.wScan=1;
    input.ki.dwFlags=KEYEVENTF_SCANCODE|(down?0:KEYEVENTF_KEYUP);return SendInput(1,&input,sizeof(input));}
}
int wmain(int argc,wchar_t** argv){
    if(argc!=2){std::fprintf(stderr,"Usage: native-cinematic-skip-test.exe GAME_PID (sends guarded Escape; root only)\n");return 1;}
    wchar_t* end=nullptr;const auto parsed=std::wcstoul(argv[1],&end,10);const DWORD pid=static_cast<DWORD>(parsed);
    if(!pid||!end||*end||!Foreground(pid)){std::fprintf(stderr,"Refusing input: invalid PID or game is not foreground.\n");return 2;}
    wchar_t name[100];NativeUIIPC::Name(name,100,pid);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
    if(!mapping){std::fprintf(stderr,"Existing UI channel unavailable (%lu).\n",GetLastError());return 3;}
    const auto* shared=static_cast<const NativeUIIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,0));
    if(!shared){CloseHandle(mapping);return 3;}
    NativeUIIPC::Frame before{};const DWORD now=GetTickCount();int result=0;
    if(!ReadOnly(shared,before)||shared->gamePid!=pid||!NativeUIIPC::CinematicActive(before,now)||
       before.gameplay||before.briefing||before.enabled!=(NativeUIIPC::Enabled|NativeUIIPC::Cinematic)){
        std::fprintf(stderr,"Refusing input: requires fresh UIv3 cinematic flags3, no active native window/gameplay/briefing. flags=%u root=%u age=%lu\n",
            before.enabled,before.menuRoot,now-before.tick);result=4;
    }else{
        ControllerInput::Mapper mapper;ControllerInput::Settings settings;settings.nativeMenus=true;settings.handMenu=true;settings.immersiveGrip=true;
        ControllerInput::Input input{};mapper.Step(input,settings,ControllerInput::Context::Cinematic,now);
        input.buttons=ControllerInput::A;
        const auto output=mapper.Step(input,settings,ControllerInput::Context::Cinematic,now+17);
        const bool exact=OnlyEscape(output);
        const auto released=mapper.Step(input,settings,ControllerInput::Context::Cinematic,now+137);
        NativeUIIPC::Frame checked{};
        if(!exact||released.keys[ControllerInput::Escape]||!Foreground(pid)||!ReadOnly(shared,checked)||
           !NativeUIIPC::CinematicActive(checked,GetTickCount())||checked.gameplay||checked.briefing){
            std::fprintf(stderr,"Refusing input: mapper output or final cinematic/focus check failed.\n");result=5;
        }else{
            const DWORD downTick=GetTickCount();const UINT down=Escape(true);
            // Always release this exact scan, including if focus changes or
            // the game finishes its movie during the pulse. No other inputs.
            Sleep(120);const UINT up=Escape(false);const DWORD hold=GetTickCount()-downTick;
            NativeUIIPC::Frame after{};const bool afterRead=ReadOnly(shared,after);
            std::printf("{\"pid\":%lu,\"uiVersion\":3,\"sourceFlags\":%u,\"sourceAgeMs\":%lu,\"menuRoot\":%u,"
                "\"mapperContext\":\"Cinematic\",\"virtualButton\":\"A\",\"onlyEscape\":true,\"inputGrips\":[0,0],"
                "\"scan\":1,\"downEvents\":%u,\"upEvents\":%u,\"holdMs\":%lu,\"ipcWrites\":0,"
                "\"afterRead\":%s,\"afterFlags\":%u,\"afterGameplay\":%u}\n",
                pid,before.enabled,now-before.tick,before.menuRoot,down,up,hold,afterRead?"true":"false",after.enabled,after.gameplay);
            if(down!=1||up!=1)result=6;
        }
    }
    UnmapViewOfFile(shared);CloseHandle(mapping);return result;
}

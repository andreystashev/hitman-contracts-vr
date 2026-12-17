// Actual production SendKey with both Win32 boundaries intercepted. This
// fixture never calls the OS SendInput, creates a host session, or opens a game.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

UINT WINAPI KeyboardTestMapVirtualKeyW(UINT,UINT);
UINT WINAPI KeyboardTestSendInput(UINT,LPINPUT,int);
#define MapVirtualKeyW KeyboardTestMapVirtualKeyW
#define SendInput KeyboardTestSendInput
#define wmain IgnoredKeyboardHostMain
#include "host/contracts_vr_host.cpp"
#undef wmain
#undef SendInput
#undef MapVirtualKeyW

namespace {
UINT testScan=0,testResult=1,mapCalls=0,inputCalls=0,lastVirtualKey=0,lastMapType=0;
UINT lastInputCount=0;int lastInputBytes=0;INPUT emitted{};
unsigned checks=0;
void Check(bool okay,const char* message){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
void ResetCapture(UINT scan,UINT result=1){
    testScan=scan;testResult=result;mapCalls=inputCalls=lastVirtualKey=lastMapType=lastInputCount=0;
    lastInputBytes=0;emitted={};
}
void Verify(WORD vk,UINT scan,bool down,DWORD expectedFlags,bool success=true){
    ResetCapture(scan,success?1u:0u);
    Check(SendKey(vk,down)==success,"actual SendKey propagates the intercepted SendInput result");
    Check(mapCalls==1&&lastVirtualKey==vk&&lastMapType==MAPVK_VK_TO_VSC_EX,"actual mapper asks for VK_TO_VSC_EX exactly once");
    Check(inputCalls==1&&lastInputCount==1&&lastInputBytes==sizeof(INPUT),"one complete keyboard INPUT is emitted");
    Check(emitted.type==INPUT_KEYBOARD,"event remains keyboard input");
    Check(emitted.ki.wVk==(scan?0:vk)&&emitted.ki.wScan==(scan&0xff),"scancode route masks prefix and clears VK; missing scan retains VK fallback");
    Check(emitted.ki.dwFlags==expectedFlags,"native event contains precisely the required extended/scan/up flags");
    Check(emitted.ki.time==0&&emitted.ki.dwExtraInfo==0,"unused keyboard event fields remain initialized");
}
}
UINT WINAPI KeyboardTestMapVirtualKeyW(UINT vk,UINT type){
    ++mapCalls;lastVirtualKey=vk;lastMapType=type;return testScan;
}
UINT WINAPI KeyboardTestSendInput(UINT count,LPINPUT input,int bytes){
    ++inputCalls;lastInputCount=count;lastInputBytes=bytes;
    if(count==1&&input&&bytes==sizeof(INPUT))std::memcpy(&emitted,input,sizeof(emitted));
    return testResult;
}
int main(){
    struct Navigation{WORD vk;UINT scan;};
    constexpr Navigation keys[]={{VK_PRIOR,0x49},{VK_NEXT,0x51},{VK_END,0x4f},{VK_HOME,0x47},
        {VK_LEFT,0x4b},{VK_UP,0x48},{VK_RIGHT,0x4d},{VK_DOWN,0x50},{VK_INSERT,0x52},{VK_DELETE,0x53}};
    for(const auto& key:keys)for(bool prefix:{false,true})for(bool down:{false,true}) {
        // Bare scans reproduce installed Russian-layout navigation results;
        // explicit E0 scans reproduce layouts which supply the full prefix.
        Verify(key.vk,key.scan|(prefix?0xe000u:0u),down,
            KEYEVENTF_SCANCODE|KEYEVENTF_EXTENDEDKEY|(down?0u:KEYEVENTF_KEYUP));
    }
    for(bool down:{false,true}) {
        Verify('E',0x12,down,KEYEVENTF_SCANCODE|(down?0u:KEYEVENTF_KEYUP));
        Verify(VK_RETURN,0x1c,down,KEYEVENTF_SCANCODE|(down?0u:KEYEVENTF_KEYUP));
        Verify(VK_RCONTROL,0xe01d,down,KEYEVENTF_SCANCODE|KEYEVENTF_EXTENDEDKEY|(down?0u:KEYEVENTF_KEYUP));
        Verify('E',0,down,down?0u:KEYEVENTF_KEYUP);
        Verify(VK_UP,0x48,down,KEYEVENTF_SCANCODE|KEYEVENTF_EXTENDEDKEY|(down?0u:KEYEVENTF_KEYUP),false);
    }
    std::printf("Actual host keyboard emission: %u checks passed; RU bare scans/E0 navigation, E, ordinary Enter, key-up and failure; zero real input.\n",checks);
}

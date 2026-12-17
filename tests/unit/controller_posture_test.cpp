#include "host/controller_posture.hpp"
#include "game/camera/native_posture.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
namespace {
unsigned checks=0;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void Gestures(){
    ControllerPosture::State s;
    Check(!s.Step(false,100).sneakTap,"neutral does not toggle native posture");
    const auto waiting=s.Step(true,120);
    Check(!waiting.sneakTap&&waiting.preventsRun&&!s.Step(true,400).crouchHold,"posture press stops running while waiting for the hold threshold");
    Check(s.Step(false,410).sneakTap,"short release enters native sneak");
    Check(!s.Step(false,491).sneakTap,"native tap releases after80ms");
    s.Step(false,550,true,true,false);
    Check(s.Step(true,600,true,true,false).sneakTap,"next B clears observed sneak immediately");
    Check(!s.Step(true,1100,true,false,false).crouchHold,"holding clear cannot switch into crouch");
    s.Step(false,1200,true,false,false);
    s.Step(true,1300,true,false,false);
    Check(s.Step(true,1750,true,false,false).crouchHold,"450ms B starts real Control hold");
    Check(s.Step(false,1770,true,false,true).crouchHold,"crouch remains latched after B release");
    Check(!s.Step(true,1800,true,false,true).crouchHold,"next B releases crouch");
    s.Step(false,1900,true,false,false);s.Step(true,2000);
    Check(s.Step(false,2500).crouchHold,"release after missed deadline still means long hold");
    s.CancelPress();Check(s.Step(false,2600).crouchHold,"menu cancels partial gesture while preserving crouch intent");
    s.Reset();Check(!s.Step(false,2700).crouchHold,"focus reset releases latched Control");
    Check(s.Step(true,2800,true,true,false).sneakTap,"native observation restores sneak knowledge after focus reset");
    s.Reset();s.Step(true,0xfffffff0u);Check(s.Step(true,0x1b2u).crouchHold,"hold deadline survives DWORD wrap");
    s.Reset();s.Step(true,10);s.Step(false,30);s.Step(true,50,true,false,false);
    Check(!s.Step(false,111).sneakTap,"rapid double B contains a real key-up gap");
    Check(s.Step(false,162).sneakTap,"queued clear gets its own native Space edge");
    ControllerPosture::ItemGesture item;
    Check(!item.Step(true,100).drop,"X press waits before deciding holster versus drop");
    Check(item.Step(false,200).holster,"short X release holsters instead of dropping");
    item.Step(true,300);Check(item.Step(true,950).drop,"650ms X requests deliberate native drop");
    const auto held=item.Step(true,1800),released=item.Step(false,1900);
    Check(!held.drop&&!held.holster&&!released.drop&&!released.holster,"held drop neither repeats nor holsters on release");
    item.Step(true,2000);item.Reset();const auto cancelled=item.Step(false,2700);
    Check(!cancelled.drop&&!cancelled.holster,"context loss cancels both unfinished X outcomes");
    for(const auto duration:{649u,650u,651u}){
        item.Reset();item.Step(true,100);const auto edge=item.Step(false,100+duration);
        Check(edge.holster==(duration<650)&&edge.drop==(duration>=650),"X release keeps the exact650ms tap/hold boundary across a polling gap");
    }
    item.Reset();item.Step(true,0xfffffff0u);const auto wrap=item.Step(false,0x27au);
    Check(wrap.drop&&!wrap.holster,"deliberate drop deadline survives the DWORD wrap");
    s.Reset();s.Step(true,100);s.Step(false,117);s.Step(true,300);s.Step(false,317);
    s.Step(false,2000);s.Step(false,2081);
    Check(!s.Step(false,2132).preventsRun,"missing native acknowledgement cannot block a cleared posture after queued key edges finish");
}
void NativeObservations(){
    std::map<std::uintptr_t,std::uint32_t> m{{0x793E04,0x1000},{0x1008,0x2000},{0x2000,0x723D80},{0x247C,0x100},{0x2BAE,0}};
    const auto read=[&](std::uintptr_t at,std::uint32_t& out){const auto it=m.find(at);if(it==m.end())return false;out=it->second;return true;};
    Check(NativePosture::Capture(0x400000,0x2000,read)==NativePosture::Valid,"ordinary stance publishes valid neutral state");
    m[0x247C]|=0x400;Check((NativePosture::Capture(0x400000,0x2000,read)&NativePosture::Sneaking)!=0,"actual533430 actorbit supplies sneak state");
    m[0x2BAE]=0x20;Check((NativePosture::Capture(0x400000,0x2000,read)&NativePosture::Crouching)!=0,"actual5333E0 movementbit supplies crouch state");
    m[0x247C]|=0x800;m[0x2478]=47;
    Check((NativePosture::Capture(0x400000,0x2000,read)&NativePosture::Dragging)!=0,"native body reference and drag flag publish active dragging");
    m[0x2478]=0;Check(!(NativePosture::Capture(0x400000,0x2000,read)&NativePosture::Dragging),"drag flags without an actual body reference cannot invent a drag");
    m[0x247C]&=~0x1800u;m[0x2478]=47;
    Check(!(NativePosture::Capture(0x400000,0x2000,read)&NativePosture::Dragging),"unrelated actor reference without drag flags is not dragging");
    m[0x247C]|=0x1000;m.erase(0x2478);
    Check(!NativePosture::Capture(0x400000,0x2000,read),"unreadable active drag reference rejects the native posture snapshot");
    Check(!NativePosture::Capture(0x400000,0x2100,read),"foreign actor cannot publish posture metadata");
    m[0x2000]=0x723D84;Check(!NativePosture::Capture(0x400000,0x2000,read),"wrong native player class is rejected");
}
}
int main(){Gestures();NativeObservations();std::printf("Controller/native posture: %u checks passed.\n",checks);}

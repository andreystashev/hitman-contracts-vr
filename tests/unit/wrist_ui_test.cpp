#include "host/controller_input.hpp"
#include "shared/ipc/native_ui_ipc.hpp"
#include <cstdio>
#include <cstdlib>
namespace {
unsigned checks=0;
void Check(bool condition,const char* label){++checks;if(!condition){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
struct Fixture {
    ControllerInput::Mapper mapper;ControllerInput::Settings settings;ControllerInput::Input input;
    std::uint32_t now=100;
    Fixture(){settings.movementHeadRelative=false;settings.handMenu=true;Step();}
    ControllerInput::Output Step(ControllerInput::Context context=ControllerInput::Context::Game,bool active=true){return mapper.Step(input,settings,context,now+=17,active);}
};
void NativePause(){
    for(const auto context:{ControllerInput::Context::Game,ControllerInput::Context::Actions}){
        Fixture f;f.Step(context);f.input.rightTrigger=f.input.leftTrigger=1;
        f.input.leftY=1;f.input.rightX=1;
        f.input.buttons=ControllerInput::Menu|ControllerInput::A|ControllerInput::B|ControllerInput::Y;
        auto out=f.Step(context);
        Check(out.keys[ControllerInput::Escape]&&!out.handMenuOpen&&out.handMenuCommand==WristMenu::Command::None,
              "Menu always opens native pause even with the legacy hand-menu setting enabled");
        Check(!out.fire[0]&&!out.fire[1]&&!out.keys['R']&&!out.keys['W']&&!out.keys['G']&&!out.keys[ControllerInput::Space]&&!out.keys[ControllerInput::Control]&&!out.mouseX,
              "native pause edge consumes concurrent reload/fire/crouch/drop/movement");
        f.now+=80;out=f.Step(context);Check(!out.keys[ControllerInput::Escape]&&!out.handMenuOpen,"held Menu cannot repeat pause or create a custom menu");
        f.input={};f.Step(context);f.input.buttons=ControllerInput::Menu;
        Check(f.Step(context).keys[ControllerInput::Escape],"fresh Menu after neutral opens native pause again");
    }
    Fixture f;f.Step(ControllerInput::Context::Game,false);f.input.buttons=ControllerInput::Menu;
    Check(!f.Step().keys[ControllerInput::Escape],"focus recovery with held Menu requires neutral");
    f.input={};f.Step();f.input.buttons=ControllerInput::Menu;
    Check(f.Step().keys[ControllerInput::Escape],"neutral rearms native pause after focus recovery");
    Fixture native;native.Step(ControllerInput::Context::Briefing);native.input.buttons=ControllerInput::B;
    const auto out=native.Step(ControllerInput::Context::Briefing);
    Check(out.briefingBack&&!out.keys[ControllerInput::Escape],"briefing retains native Back without opening pause");
}
void WireFreshness(){
    NativeUIIPC::Shared wire;wire.gamePid=47;NativeUIIPC::Frame source{};source.tick=0xfffffff0;source.enabled=source.gameplay=source.vitalsValid=1;source.health=73;source.alarm=.29f;
    NativeUIIPC::Publish(&wire,source);NativeUIIPC::Frame read{};Check(NativeUIIPC::Read(&wire,read)&&read.health==73&&read.alarm==source.alarm,"independent bridge preserves genuine HUD values");
    source.ammo[0]={1,0x40002147,3,98};source.ammo[1]={1,0x40002148,6,98};source.menuRoot=0x21234560;source.menuFocus=0x21234600;
    source.wheel.open=1;source.wheel.count=2;source.wheel.selected=1;
    source.wheel.items[0].reference=0x40002147;source.wheel.items[1].reference=0x40002148;
    std::wcscpy(source.wheel.items[1].caption,L"Silverballer [R]");
    NativeUIIPC::Publish(&wire,source);
    Check(NativeUIIPC::Read(&wire,read)&&read.ammo[0].magazine==3&&read.ammo[1].magazine==6&&read.ammo[0].reserve==98&&
        read.menuRoot==source.menuRoot&&read.menuFocus==source.menuFocus,"bridge preserves independent magazines and exact native menu intent identifiers");
    Check(InventoryWheel::Valid(read.wheel)&&read.wheel.items[read.wheel.selected].reference==0x40002148&&
        !std::wcscmp(read.wheel.items[read.wheel.selected].caption,L"Silverballer [R]"),"wheel publishes the exact independent item reference and hand label");
    InventoryWheel::Scroll scroll;
    Check(scroll.Update(-.9f,0)==0&&scroll.Update(0,0)==0&&scroll.Update(-.9f,0)==-1&&
        scroll.Update(-.9f,0)==0&&scroll.Update(0,.85f)==0&&scroll.Update(.9f,0)==0&&
        scroll.Update(0,0)==0&&scroll.Update(.9f,0)==1&&InventoryWheel::Wrap(-1,7)==6,
        "wheel wraps around and selects one item per deflection after true neutral");
    scroll.Reset();
    Check(scroll.Update(.9f,0)==0&&scroll.Update(0,0)==0&&scroll.Update(.9f,0)==1,
          "opening the wheel or recovering tracking cannot pick an item from a held stick");
    Check(NativeUIIPC::Fresh(read,0xEA)&&!NativeUIIPC::Fresh(read,0xEB),"native UI data expires at250ms even across tick wrap");
    InterlockedIncrement(&wire.sequence);read.health=9;Check(!NativeUIIPC::Read(&wire,read)&&read.health==9,"overlapping producer cannot expose a partial HUD snapshot or replace prior read");
    InterlockedIncrement(&wire.sequence);wire.version++;Check(!NativeUIIPC::Read(&wire,read),"wrong UI wire version is rejected without changing stereo ABI");
    Check(sizeof(NativeUIIPC::Shared)==6212&&offsetof(NativeUIIPC::Shared,frame)==20&&offsetof(NativeUIIPC::Shared,command)==6192,
        "explicit fixed action and inventory wheel layout stays identical x86/x64");
    NativeUIIPC::PublishActionGesture(&wire,ActionGesture::Mode::Tap,0xfffffff9u);
    Check(NativeUIIPC::ReadActionGesture(&wire,10)==ActionGesture::Mode::Tap&&
          NativeUIIPC::ReadActionGesture(&wire,160)==ActionGesture::Mode::Native,
          "a tap receipt survives tick wrap and expires if its input producer stops");
}
void BriefingIntentRace(){
    using namespace NativeUIIPC;
    Check(DecideBriefing(Command::OpenBriefing,true,false)==BriefingAction::Toggle,"wrist menu opens a closed native briefing");
    Check(DecideBriefing(Command::OpenBriefing,false,true)==BriefingAction::Keep,"duplicate open intent cannot close an already opened briefing");
    Check(DecideBriefing(Command::CloseBriefing,false,true)==BriefingAction::Toggle,"B closes an opened native briefing");
    Check(DecideBriefing(Command::CloseBriefing,true,false)==BriefingAction::Keep,"stale briefing B after native closure cannot reopen objectives");
    Check(DecideBriefing(Command::Briefing,true,false)==BriefingAction::Toggle&&DecideBriefing(Command::Briefing,false,true)==BriefingAction::Toggle,"diagnostic toggle retains native open-close compatibility");
    for(const auto command:{Command::OpenBriefing,Command::CloseBriefing,Command::Briefing})
        Check(DecideBriefing(command,false,false)==BriefingAction::Reject,"briefing request never escapes a native map/pause/inventory context");
    Check(DecideBriefing(static_cast<Command>(99),true,false)==BriefingAction::Reject,"unknown UI command is rejected");
}
}
int main(){NativePause();WireFreshness();BriefingIntentRace();std::printf("Wrist UI: %u checks passed.\n",checks);}

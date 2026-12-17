#include "host/controller_input.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ControllerInput;
namespace {
unsigned checks=0;
void Check(bool okay,const char* label){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
struct Fixture {
    Mapper mapper;Settings settings;Input in;
    Fixture(){settings.movementHeadRelative=false;}
    Output Step(std::uint32_t tick,Context context=Context::Game,bool active=true){return mapper.Step(in,settings,context,tick,active);}
};
void IndependentFire() {
    for(unsigned first=0;first<2;++first) {
        Fixture f;f.Step(100);
        auto& a=first==0?f.in.leftTrigger:f.in.rightTrigger;
        auto& b=first==0?f.in.rightTrigger:f.in.leftTrigger;
        a=1;auto out=f.Step(117);
        Check(out.fire[first]&&!out.fire[1-first]&&!out.leftMouse&&!out.rightMouse,"single trigger drives only its native hand and no global mouse fire");
        b=1;out=f.Step(134);
        Check(out.fire[0]&&out.fire[1],"second trigger starts immediately without releasing first hand");
        Check(f.Step(135).fire[first],"both triggers have no forty millisecond interruption");
        a=0;out=f.Step(151);
        Check(!out.fire[first]&&out.fire[1-first],"releasing either hand preserves the other hand's fire");
        b=0;out=f.Step(168);Check(!out.fire[0]&&!out.fire[1],"both released triggers stop native fire");
    }
}
void ReloadCrouchSprintAndGripAliases() {
    Fixture f;f.Step(100);f.in.buttons=A;auto out=f.Step(117);
    Check(out.keys['R']&&!out.keys['E']&&!out.keys[Enter],"game A reloads without an action or menu confirmation");
    Check(!f.Step(178).keys['R'],"held reload generates one complete pulse");
    f.in.buttons=0;f.Step(195);f.in.buttons=B;out=f.Step(212);
    Check(!out.keys[Space]&&!out.keys[Control]&&!out.keys['R']&&!out.keys[Escape],"game B initially waits to distinguish sneak tap from crouch hold");
    Check(!f.Step(273).keys[Space],"holding B below450ms cannot toggle sneak");
    f.in.buttons=0;Check(f.Step(290).keys[Space],"short B release pulses actual native Sneak alias");
    f.in.buttons=B;Check(f.Step(307).keys[Space],"quick second B clear preserves first native tap until its bounded release");
    Fixture run;run.Step(380);run.in.buttons=LThumb;Check(run.Step(397).keys[Shift],"left thumb click enables sprint from a neutral posture");
    run.in.buttons=0;Check(run.Step(414).keys[Shift],"sprint remains enabled after click release");
    run.in.buttons=LThumb;Check(!run.Step(431).keys[Shift],"second left thumb click disables sprint");
    run.in.buttons=0;run.in.leftGrip=1;Check(run.Step(448).keys[Shift],"existing left grip run alias is retained");
    run.in.leftGrip=0;run.in.rightGrip=1;out=run.Step(465);
    Check(out.keys['E']&&out.actionList,"existing right grip E action alias is retained");
    run.in={};out=run.Step(482);Check(!out.keys['E']&&!out.keys[Shift],"release of grip aliases relinquishes their native actions");
    run.in.buttons=X|Y;out=run.Step(499);Check(!out.keys['M']&&!out.rightMouse,"map and briefing have no gameplay face-button binding");
}
void NativeReloadOwnership(){
    for(const auto context:{Context::Game,Context::Optic})for(bool native:{false,true}){
        Fixture f;f.settings.nativeReload=native;f.in.opticalRifle=true;f.Step(100,context);
        f.in.buttons=A;const auto out=f.Step(117,context);
        Check(out.keys['R']==!native,"A emits keyboard R only when the native exact-item reload capability is absent in game and optic");
        Check(f.in.buttons==A&&!out.keys['E']&&!out.keys[Enter]&&!out.leftMouse&&!out.rightMouse,
              "native reload routing preserves raw A and cannot become confirmation or mouse input");
        Check(!f.Step(180,context).keys['R'],"held A never repeats a native or fallback keyboard reload");
        f.in.buttons=0;f.Step(200,context);f.in.buttons=A;
        Check(f.Step(217,context).keys['R']==!native,"fresh A retains the selected reload backend after neutral");
    }
    for(const auto context:{Context::Game,Context::Optic}){
        Fixture f;f.in.opticalRifle=true;f.Step(100,context);f.in.buttons=A;
        Check(f.Step(117,context).keys['R'],"legacy reload pulse starts before native backend takes ownership");
        f.settings.nativeReload=true;Check(!f.Step(125,context).keys['R'],"native capability immediately stops a pending fallback R pulse");
        f.settings.nativeReload=false;Check(!f.Step(133,context).keys['R']&&!f.Step(250,context).keys['R'],
              "losing native capability cannot turn a held A into another reload");
        f.in.buttons=0;f.Step(270,context);f.in.buttons=A;
        Check(f.Step(287,context).keys['R'],"a fresh press rearms fallback after native capability disappears");
    }
    Fixture binocular;binocular.settings.nativeReload=true;binocular.Step(100,Context::Optic);binocular.in.buttons=A;
    Check(!binocular.Step(117,Context::Optic).keys['R'],"binocular A remains outside firearm reload routing");
}
void ImmersiveGrips(){
    Fixture f;f.settings.immersiveGrip=true;f.Step(100);f.in.leftGrip=f.in.rightGrip=1;
    auto out=f.Step(117);Check(!out.keys['E']&&!out.keys[Shift]&&!out.actionList,"native hand grips cannot also open E actions or start sprint");
    f.in.buttons=Y;out=f.Step(134);Check(out.keys['E']&&out.actionList,"immersive grips preserve explicit Y native action list");
    f.in={};f.Step(200);f.in.buttons=LThumb;out=f.Step(217);Check(out.keys[Shift],"immersive grips preserve left thumb sprint toggle");
    f.in={};f.Step(300);f.in.buttons=X;out=f.Step(317);Check(!out.keys['G']&&!out.keys['Q'],"immersive X emits no native item shortcut");
    f.in.buttons=0;Check(!f.Step(350).keys['Q'],"immersive X release leaves holstering to Grip");
    f.in={};f.Step(400,Context::Inventory);f.in.leftGrip=f.in.rightGrip=1;out=f.Step(417,Context::Inventory);
    Check(!out.keys['E']&&!out.keys[Shift]&&!out.leftMouse&&!out.rightMouse,"native hand grips cannot double-confirm or close inventory");
}
void SprintPostureAndDragging(){
    Fixture sneak;sneak.Step(100);sneak.in.buttons=LThumb;
    Check(sneak.Step(117).keys[Shift],"sprint starts before the posture-cancellation scenario");
    sneak.in.buttons=B;auto out=sneak.Step(134);
    Check(!out.keys[Shift]&&!out.keys[Space],"B cancels sprint on press before its tap/hold meaning is known");
    sneak.in.buttons=0;out=sneak.Step(151);
    Check(out.keys[Space]&&!out.keys[Shift],"native sneak tap never overlaps held sprint Shift");
    sneak.in.postureValid=true;sneak.in.sneaking=true;sneak.Step(168);
    sneak.in.sneaking=false;sneak.Step(300);out=sneak.Step(400);
    Check(!out.keys[Shift],"leaving sneak does not restore the old sprint latch");
    sneak.in.buttons=LThumb;Check(sneak.Step(417).keys[Shift],"a fresh sprint press rearms only after neutral stance");

    Fixture crouch;crouch.Step(100);crouch.in.buttons=LThumb;crouch.Step(117);
    crouch.in.buttons=B;crouch.Step(134);out=crouch.Step(584);
    Check(out.keys[Control]&&!out.keys[Shift],"latched crouch cannot retain native run Shift");
    crouch.in.buttons=0;out=crouch.Step(601);
    Check(out.keys[Control]&&!out.keys[Shift],"released B keeps crouch latched with sprint cancelled");
    crouch.in.buttons=LThumb;Check(!crouch.Step(618).keys[Shift],"sprint press during crouch is consumed");
    crouch.in.buttons=B|LThumb;out=crouch.Step(635);
    Check(!out.keys[Control]&&!out.keys[Shift],"clearing crouch cannot turn held sprint back on");
    crouch.in.buttons=LThumb;Check(!crouch.Step(652).keys[Shift],"held sprint stays blocked after crouch clears");
    crouch.in.buttons=0;crouch.Step(669);crouch.in.buttons=LThumb;
    Check(crouch.Step(686).keys[Shift],"physical neutral permits a new sprint request after crouch");

    for(bool observedCrouch:{false,true}){
        Fixture native;native.Step(100);native.in.buttons=LThumb;native.Step(117);
        native.in.postureValid=true;native.in.crouching=observedCrouch;native.in.sneaking=!observedCrouch;
        Check(!native.Step(134).keys[Shift],"native keyboard/script posture cancels the controller's run latch");
        native.in.crouching=native.in.sneaking=false;
        Check(!native.Step(151).keys[Shift],"held sprint cannot rearm after an observed posture ends");
        native.in.buttons=0;native.Step(168);native.in.buttons=LThumb;
        Check(native.Step(185).keys[Shift],"fresh sprint works after native posture and physical button release");
    }
    for(const auto context:{Context::Game,Context::Actions}){
        Fixture drag;drag.Step(100);drag.in.buttons=LThumb;drag.Step(117);
        drag.in.buttons=0;drag.Step(134);drag.in.dragging=true;
        Check(!drag.Step(151,context).keys[Shift],"native body drag cancels sprint even while action context owns input");
        drag.in.buttons=LThumb;Check(!drag.Step(168,context).keys[Shift],"sprint cannot be enabled while dragging a body");
        drag.in.dragging=false;Check(!drag.Step(185).keys[Shift],"ending drag does not restore latched or held sprint");
        drag.in.buttons=0;drag.Step(202);drag.in.buttons=LThumb;
        Check(drag.Step(219).keys[Shift],"a released/repressed sprint button works after body drag ends");
    }
    Fixture grip;grip.Step(100);grip.in.leftGrip=1;Check(grip.Step(117).keys[Shift],"legacy grip run starts normally");
    grip.in.postureValid=true;grip.in.crouching=true;
    Check(!grip.Step(134).keys[Shift],"native posture cancels the held legacy run grip too");
    grip.in.crouching=false;Check(!grip.Step(151).keys[Shift],"held legacy grip must return to neutral after posture cancellation");
    grip.in.leftGrip=0;grip.Step(168);grip.in.leftGrip=1;
    Check(grip.Step(185).keys[Shift],"legacy grip run rearms after physical release");
    for(bool right:{false,true})for(const auto context:{Context::Game,Context::Actions}){
        Fixture grab;grab.settings.immersiveGrip=true;grab.Step(100);grab.in.buttons=LThumb;
        Check(grab.Step(117).keys[Shift],"immersive grab race fixture starts with actual latched run");
        grab.in.buttons=0;grab.Step(134);
        (right?grab.in.rightGrip:grab.in.leftGrip)=1;
        Check(!grab.Step(151,context).keys[Shift]&&!grab.in.dragging,
              "fresh immersive grip cancels run before native dragging state has been published");
        grab.in={};grab.Step(168,context);
        Check(!grab.Step(185).keys[Shift],"release or context return cannot restore run cancelled by native grab intent");
        grab.in.buttons=LThumb;Check(grab.Step(202).keys[Shift],"new deliberate sprint press works after the grab edge");
        grab.in.buttons=0;grab.Step(219);grab.in.buttons=LThumb;
        (right?grab.in.rightGrip:grab.in.leftGrip)=1;
        Check(!grab.Step(236).keys[Shift],"simultaneous grab and sprint press cannot rearm run on the same sample");
        Check(!grab.Step(253).keys[Shift],"held sprint is consumed until physical release after simultaneous grab");
    }
}
void UnifiedNativeMenus(){
    for(const auto context:{Context::Menu,Context::Briefing,Context::Map})for(bool right:{false,true}){
        Fixture f;f.settings.nativeMenus=true;f.settings.menuMouse=true;f.Step(100,context);
        (right?f.in.rightY:f.in.leftY)=1;auto out=f.Step(117,context);
        const bool pan=context==Context::Map&&!right;
        Check((pan?out.menuPan==-2&&!out.menuStep:out.menuStep==-2&&!out.menuPan)&&!out.keys['W']&&!out.keys[Up]&&!out.mouseX&&!out.mouseY,"Map LS pans and other menu sticks navigate without cursor or keyboard aliases");
        const auto held=f.Step(134,context),repeat=f.Step(467,context);
        Check(pan?(!held.menuPan&&repeat.menuPan==-2):(!held.menuStep&&!repeat.menuStep),"map view pan repeats while list focus waits for neutral");
        if(!pan){
            (right?f.in.rightY:f.in.leftY)=.42f;
            Check(!f.Step(480,context).menuStep,"releasing past the press threshold without reaching neutral keeps the list latched");
            (right?f.in.rightY:f.in.leftY)=-1;
            Check(!f.Step(493,context).menuStep,"changing direction without centering cannot skip another item");
            f.in={};f.Step(505,context);(right?f.in.rightY:f.in.leftY)=-1;
            Check(f.Step(520,context).menuStep==2,"centering permits exactly one new item step");
        }
        f.in={};f.Step(550,context);f.in.buttons=A;out=f.Step(567,context);
        Check(out.menuConfirm&&!out.menuZoom&&!out.menuBack&&!out.keys[Enter]&&!out.leftMouse,"native window A activates the selected button including Map, without a zoom or duplicate click");
        out=f.Step(584,context);Check(!out.menuConfirm&&!out.menuZoom,"held native confirmation never repeats");
        out=f.Step(1000,context);Check(!out.menuConfirm&&!out.menuZoom,"long held native confirmation does not repeat");
        f.in={};f.Step(1050,context);f.in.buttons=B;out=f.Step(1067,context);
        Check(out.menuBack&&!out.keys[Escape]&&!out.keys['M']&&!out.rightMouse,"native B sends Back for the active child window instead of closing the entire overlay");
        f.in={};f.Step(1150,context);f.in.buttons=X;out=f.Step(1167,context);
        Check(out.menuTab==1&&!out.keys[Right]&&!out.keys['E'],"X advances a native tab without invoking game actions");
        f.in={};f.Step(1250,context);f.in.buttons=Y;out=f.Step(1267,context);
        Check(out.menuTab==-1&&!out.keys['G'],"Y selects previous native tab without dropping a weapon");
        f.in={};f.Step(1350,context);f.in.buttons=A|B|X;f.in.rightX=1;out=f.Step(1367,context);
        Check(out.menuBack&&!out.menuConfirm&&!out.menuStep&&!out.menuTab,"Back takes precedence over simultaneous select/tab/navigation");
        out=f.Step(1384,Context::Game);Check(!out.fire[1]&&!out.keys['R']&&!out.keys['E']&&!out.mouseX,"held menu input remains blocked on mission return");
    }
    Fixture inventory;inventory.settings.nativeMenus=true;inventory.Step(100,Context::Inventory);inventory.in.buttons=A;
    auto out=inventory.Step(117,Context::Inventory);Check(out.leftMouse&&!out.menuConfirm,"gameplay quick inventory keeps its verified native equip click");
}
void NativeMapZoom(){
    Fixture f;f.settings.nativeMenus=true;f.Step(100,Context::Map);f.in.leftTrigger=1;auto out=f.Step(117,Context::Map);
    Check(out.menuZoom==-1&&!out.menuConfirm&&!out.leftMouse&&!out.rightMouse&&!out.fire[0],"Map LT emits one native zoom-out command with no mouse/fire leakage");
    out=f.Step(500,Context::Map);Check(!out.menuZoom,"held Map LT cannot repeatedly zoom out");
    f.in={};f.Step(550,Context::Map);f.in.rightTrigger=1;out=f.Step(567,Context::Map);
    Check(out.menuZoom==1&&!out.menuConfirm&&!out.leftMouse&&!out.fire[1],"Map RT emits native zoom-in/selected-control command without mouse/fire leakage");
    f.in.buttons=B;out=f.Step(584,Context::Map);Check(out.menuBack&&!out.menuZoom,"Map Back overrides held zoom");
    out=f.Step(601,Context::Game);Check(!out.fire[1],"held Map zoom trigger cannot become a game shot");
    f.in={};f.Step(650,Context::Briefing);f.in.leftTrigger=1;out=f.Step(667,Context::Briefing);
    Check(!out.menuZoom,"LT cannot zoom outside Map");
    Fixture a;a.settings.nativeMenus=true;a.Step(100,Context::Map);a.in.buttons=A;out=a.Step(117,Context::Map);
    Check(out.menuConfirm&&!out.menuZoom,"Map A activates Map/floor controls rather than replacing their native action with zoom");
    a.in.rightTrigger=1;out=a.Step(134,Context::Map);
    Check(!out.menuConfirm&&out.menuZoom==1,"RT can zoom independently while A remains held without repeating native confirm");
    a.in.buttons=0;out=a.Step(151,Context::Map);Check(!out.menuZoom&&!out.menuConfirm,"held RT does not repeat after releasing A");
    a.in={};a.Step(168,Context::Map);a.in.buttons=A;a.in.rightTrigger=1;out=a.Step(185,Context::Map);
    Check(out.menuConfirm&&!out.menuZoom,"simultaneous fresh A and RT prefers exactly the native selected-button action");
    Fixture floors;floors.settings.nativeMenus=true;floors.in.nativeUiState=0x100;
    floors.Step(100,Context::Map);floors.in.leftY=-1;out=floors.Step(117,Context::Map);
    Check(out.menuStep==2&&!out.menuPan,"left stick selects real floor rows while the native floor picker is open");
    floors.in={};floors.in.nativeUiState=0x100;floors.Step(134,Context::Map);
    floors.in.rightY=1;out=floors.Step(151,Context::Map);
    Check(out.menuStep==-2&&!out.menuPan,"right stick also selects real floor rows independently of map panning");
}
void NativeUiIdentity(){
    Fixture f;f.Step(100,Context::Menu);f.in.buttons=A;
    Check(f.Step(117,Context::Menu).keys[Enter],"fallback menu begins one explicit Enter pulse");
    f.settings.nativeMenus=true;f.in.nativeUiRoot=47;
    auto out=f.Step(134,Context::Menu);
    Check(!out.menuConfirm&&!out.keys[Enter],"native UI becoming available cannot confirm twice from a held fallback button");
    f.in.buttons=0;f.Step(151,Context::Menu);f.in.buttons=A;
    Check(f.Step(168,Context::Menu).menuConfirm,"fresh native confirmation resumes after neutral in the same window");
    f.in.nativeUiRoot=48;out=f.Step(185,Context::Menu);
    Check(!out.menuConfirm&&!out.menuBack,"new child window re-arms held buttons despite unchanged Menu context");
    f.in.buttons=0;f.in.rightY=-1;f.Step(202,Context::Menu);f.in.nativeUiRoot=49;
    Check(!f.Step(219,Context::Menu).menuStep,"stick held across native root changes cannot auto-select the new menu");
    f.in.rightY=0;f.Step(236,Context::Menu);f.in.rightY=-1;
    Check(f.Step(253,Context::Menu).menuStep==2,"root-change navigation resumes only after stick neutral");
    Fixture map;map.settings.nativeMenus=true;map.in.nativeUiRoot=123;map.Step(100,Context::Map);map.in.leftX=1;
    out=map.Step(117,Context::Map);Check(out.menuPan==1&&!out.menuStep,"Map LS moves only the native viewport");
    map.in.nativeUiState=0x200;out=map.Step(134,Context::Map);
    Check(!out.menuPan&&!out.menuStep,"Legend mode change blocks the still-held map pan stick");
    map.in.leftX=0;map.Step(151,Context::Map);map.in.rightX=1;
    out=map.Step(168,Context::Map);Check(out.menuStep==1&&!out.menuPan,"Map RS selects buttons independently of viewport pan");
}
void OpticalControls(){
    for(bool rifle:{false,true}){
        Fixture f;f.in.opticalRifle=rifle;f.in.nativeUiRoot=0x1234;f.Step(100,Context::Optic);
        f.in.rightY=1;f.in.leftY=1;f.in.rightTrigger=1;auto out=f.Step(117,Context::Optic);
        Check(out.wheel==1&&!out.menuStep&&!out.menuPan&&!out.keys['W']&&!out.leftMouse&&!out.rightMouse,
            "optical RS up uses verified native wheel zoom without map, walking or inventory clicks");
        Check(out.fire[1]==rifle&&!out.fire[0],"only a verified scoped firearm retains right trigger fire; binoculars never fire");
        f.in.rightY=0;f.Step(134,Context::Optic);f.in.rightY=-1;out=f.Step(151,Context::Optic);
        Check(out.wheel==-1,"optical RS down uses native zoom-out alias");
        f.in.buttons=B|Menu;out=f.Step(168,Context::Optic);
        Check(out.opticExit&&!out.keys[Escape]&&!out.rightMouse&&!out.handMenuOpen&&!out.fire[1]&&!out.wheel,
            "optical Back routes one exact native panel exit instead of pause or inventory");
        Check(!f.Step(185,Context::Optic).opticExit,"held optical Back cannot repeatedly toggle or reopen the view");
        out=f.Step(202,Context::Game);Check(!out.fire[1]&&!out.keys[Escape],"held optical trigger/Back cannot leak on return to gameplay");
    }
}
void ThumbInventoryAndRecenter() {
    Fixture f;f.Step(100);f.in.buttons=RThumb;auto out=f.Step(117);
    Check(!out.rightMouse&&!out.recenter,"right thumb press waits to distinguish inventory tap from hold");
    Check(!f.Step(766).recenter,"recenter does not fire before650ms");
    f.in.buttons=0;out=f.Step(766);Check(out.rightMouse&&!out.recenter,"short right thumb release opens quick inventory");
    f.Step(840);f.in.buttons=RThumb;f.Step(857);out=f.Step(1507);
    Check(out.recenter&&!out.rightMouse,"650ms right thumb hold recenters without opening inventory");
    Check(!f.Step(1600).recenter,"held recenter is emitted once");
    f.in.buttons=0;out=f.Step(1617);Check(!out.rightMouse&&!out.recenter,"long-hold release never becomes inventory");
    f.in.buttons=LThumb|RThumb;out=f.Step(1700);Check(!out.recenter&&out.keys[Shift],"two stick clicks no longer activate an immediate recenter chord");
    Fixture wrap;wrap.Step(0xffffff00u);wrap.in.buttons=RThumb;wrap.Step(0xfffffff0u);
    Check(!wrap.Step(0x279u).recenter,"right thumb hold remains below650ms across tick wrap");
    Check(wrap.Step(0x27au).recenter,"right thumb hold reaches650ms across tick wrap");
    wrap.in.buttons=0;Check(!wrap.Step(0x290u).rightMouse,"wrapped long release also suppresses inventory");
    for(const auto duration:{649u,650u,651u,4000u}) {
        Fixture gap;gap.Step(100);gap.in.buttons=RThumb;gap.Step(117);gap.Step(217);
        gap.in.buttons=0;out=gap.Step(117+duration);
        Check(duration<650?out.rightMouse&&!out.recenter:out.recenter&&!out.rightMouse,
              "release after a polling gap preserves the exact inventory/recenter boundary");
        out=gap.Step(217+duration);
        Check(!out.recenter&&!out.rightMouse,"release after a polling gap completes one gesture only");
    }
    Fixture wrapGap;wrapGap.Step(0xffffff00u);wrapGap.in.buttons=RThumb;wrapGap.Step(0xfffffff0u);
    wrapGap.in.buttons=0;out=wrapGap.Step(0x27au);
    Check(out.recenter&&!out.rightMouse,"release at650ms after a polling gap handles tick wrap");
    out=wrapGap.Step(0x2deu);Check(!out.recenter&&!out.rightMouse,"wrapped release recenter is emitted once");
}
void NativeDropButton() {
    Fixture f;f.Step(100);f.in.buttons=X;auto out=f.Step(117);
    Check(!out.keys['G']&&!out.keys['Q']&&!out.keys['M']&&!out.rightMouse&&!out.keys[Escape],"game X press waits without drop/holster/map/inventory/pause");
    Check(!f.Step(178).keys['G'],"holding X below650ms cannot drop weapons");
    f.in={};out=f.Step(195);Check(out.keys['Q']&&!out.keys['G'],"short X release holsters without dropping the native item");
    f.in.buttons=Y|X;out=f.Step(212);Check(!out.keys['G']&&!out.keys['Q'],"held action-list Y suppresses item gestures");
    f.in.buttons=X;out=f.Step(229);Check(!out.keys['G']&&!out.keys['Q'],"held X cannot leak an item gesture after action-list release");
    f.in={};f.Step(300,Context::Menu);f.in.buttons=X;Check(!f.Step(317,Context::Menu).keys['G'],"menu X never drops a weapon");
    Fixture drop;drop.Step(100);drop.in.buttons=X;drop.in.rightTrigger=1;
    Check(!drop.Step(117).fire[1],"item gesture suppresses held firearm trigger");
    out=drop.Step(767);Check(out.keys['G']&&!out.keys['Q']&&!out.fire[1],"long X invokes native drop without also holstering");
    drop.in.buttons=0;out=drop.Step(790);Check(out.keys['G']&&!out.keys['Q'],"deliberate drop pulse survives X release without holster");
    out=drop.Step(900);Check(!out.keys['Q']&&!out.keys['G'],"native drop releases after one bounded pulse");
    Fixture immersive;immersive.settings.immersiveGrip=true;immersive.settings.nativeReload=true;
    immersive.Step(100);immersive.in.buttons=X;immersive.in.rightTrigger=1;
    Check(immersive.Step(117).fire[1]&&!immersive.Step(800).keys['G'],"left reload leaves independent right firing enabled");
    immersive.in.buttons=0;
    Check(!immersive.Step(817).keys['Q'],"left reload cannot pulse the old holster key");
}
void ActionListLifecycle() {
    Fixture f;f.Step(100);f.in.buttons=Y;f.in.rightY=1;f.in.leftY=1;f.in.rightTrigger=1;
    auto out=f.Step(117);Check(out.keys['E']&&out.actionList&&out.actionStep==1&&!out.keys['W']&&!out.keys['S'],"Y holds native E and stick emits one upward action command without duplicate keyboard selection");
    Check(!out.keys['D']&&!out.fire[1]&&out.mouseX==0&&out.mouseY==0,"action list suppresses walking, turning, and fire");
    out=f.Step(134,Context::Actions);Check(out.keys['E']&&out.actionStep==0,"Game to native Actions context preserves held E without duplicate selection commands");
    Check(f.Step(151,Context::Game).keys['E'],"native Actions to Game context cannot drop held Y/E");
    Check(!f.Step(467).actionStep,"held action stick cannot repeat the selection");
    f.in.rightY=-1;f.in.leftY=0;Check(!f.Step(484).actionStep,"opposite stick direction must first pass through neutral");
    f.in.rightY=0;f.in.rightX=.5f;f.Step(488);
    f.in.rightY=-1;f.in.rightX=0;Check(!f.Step(491).actionStep,"sideways deflection does not count as neutral for the action list");
    f.in.rightY=0;f.Step(494);f.in.rightY=-1;
    Check(f.Step(497).actionStep==-1,"one fresh deflection after neutral selects the lower action");
    f.in.buttons=Y|A|B;out=f.Step(501);Check(!out.keys['R']&&!out.keys[Space],"action-list face buttons cannot leak reload or crouch");
    f.in.buttons=A|B;f.in.rightY=f.in.leftY=0;out=f.Step(518);
    Check(!out.keys['E']&&!out.actionList&&!out.fire[1]&&!out.keys['R']&&!out.keys[Space],"release Y commits once and held list buttons/fire remain blocked");
    f.in={};f.Step(600);f.in.rightTrigger=1;Check(f.Step(617).fire[1],"fresh trigger after list release rearms its hand");
    f.in.buttons=Y;f.Step(634);f.in.buttons=Y|Menu;out=f.Step(651);
    Check(out.keys[Escape]&&!out.keys['E']&&!out.fire[1],"Menu pauses from a held action list and relinquishes E/fire");
    Fixture crouch;
    crouch.Step(100);crouch.in.buttons=B;crouch.Step(117);
    Check(crouch.Step(600).keys[Control],"holding B latches native crouch");
    crouch.in.buttons=Y;out=crouch.Step(620);
    Check(out.keys['E']&&out.keys[Control],"opening actions keeps an established crouch");
    crouch.in.buttons=0;out=crouch.Step(640);
    Check(!out.keys['E']&&out.keys[Control],"committing a crouched action retains native crouch");
}
void NativeMenusAndInventory() {
    Fixture f;f.Step(100,Context::Menu);f.in.leftY=.8f;auto out=f.Step(117,Context::Menu);
    Check(out.keys['W']&&!out.keys[Up]&&!out.mouseX&&!out.mouseY,"menu stick selects native WASD entries without a cursor");
    Check(!f.Step(178,Context::Menu).keys['W'],"menu direction releases its initial pulse");
    Check(!f.Step(467,Context::Menu).keys['W'],"holding a menu deflection sends no later key pulse");
    f.in={};f.Step(550,Context::Menu);f.in.rightX=1;out=f.Step(567,Context::Menu);
    Check(out.keys['D']&&out.mouseX==0,"right stick can select menu entries without turning the camera");
    f.in={};f.Step(650,Context::Menu);f.in.buttons=A;out=f.Step(667,Context::Menu);
    Check(out.keys[Enter]&&!out.keys['R']&&!out.leftMouse,"menu A confirms once using Enter");
    f.in={};f.Step(750,Context::Menu);f.in.buttons=B;Check(f.Step(767,Context::Menu).keys[Escape],"menu B navigates back");
    f.in={};f.Step(850,Context::Menu);f.in.buttons=X;Check(f.Step(867,Context::Menu).keys[Right],"equipment X retains native next-screen selection");
    f.in={};f.Step(950,Context::Game);f.in.buttons=RThumb;f.Step(967);f.in.buttons=0;Check(f.Step(1000).rightMouse,"inventory opens on a short right thumb tap");
    f.Step(1017,Context::Inventory);f.in.rightX=-1;out=f.Step(1034,Context::Inventory);
    Check(out.keys['A']&&!out.wheel&&!out.mouseX&&!out.fire[0]&&!out.fire[1],"inventory right stick selects weapons by verified native A/D without aiming or firing");
    f.in={};f.Step(1100,Context::Inventory);f.in.buttons=A;out=f.Step(1117,Context::Inventory);
    Check(out.leftMouse&&!out.keys[Enter]&&!out.keys['R'],"inventory A retains native equip confirmation");
    f.in={};f.Step(1200,Context::Inventory);f.in.rightTrigger=1;Check(f.Step(1217,Context::Inventory).leftMouse,"inventory RT also confirms normally");
    f.in={};f.Step(1300,Context::Inventory);f.in.buttons=B;out=f.Step(1317,Context::Inventory);
    Check(out.keys['T']&&!out.rightMouse&&!out.keys[Escape]&&!out.keys[Space],"inventory B closes with native IS_CloseSelection2 without mouse input");
    f.in={};f.Step(1400,Context::Inventory);f.in.buttons=RThumb;f.Step(1417,Context::Inventory);f.in.buttons=0;
    Check(f.Step(1450,Context::Inventory).keys['T'],"another short right thumb tap closes inventory through its native keyboard alias");
    f.in={};f.settings.inventoryWheel=true;f.Step(1460,Context::Inventory);f.in.rightX=1;
    out=f.Step(1477,Context::Inventory);Check(out.wheel==-1&&!out.keys['D'],"optional inventory wheel compatibility mode emits one native detent");
    Check(!f.Step(1827,Context::Inventory).wheel,"holding a compatibility inventory deflection sends no repeated wheel detent");
    f.in={};f.Step(1900,Context::Menu);f.settings.menuMouse=true;f.in.rightX=1;f.in.rightY=1;f.in.rightTrigger=1;
    out=f.Step(1917,Context::Menu);Check(out.mouseX>0&&out.mouseY<0&&out.leftMouse,"explicit optional menu cursor mode remains available");
}
void FocusAndContextSafety() {
    Fixture f;f.Step(100);f.in.leftTrigger=f.in.rightTrigger=1;f.in.buttons=A|Y;f.in.leftY=1;f.Step(117);
    auto out=f.Step(134,Context::Menu);Check(!out.keys[Enter]&&!out.leftMouse&&!out.fire[0]&&!out.fire[1],"held game buttons cannot confirm when a menu opens");
    out=f.Step(151);Check(!out.keys['R']&&!out.keys['E']&&!out.keys['W']&&!out.fire[0]&&!out.fire[1],"held menu controls cannot act when returning to the mission");
    f.in={};f.Step(168);f.in.leftTrigger=1;Check(f.Step(185).fire[0],"released controls rearm independently");
    out=f.Step(202,Context::Game,false);Check(!out.fire[0]&&!out.keys[Shift],"focus loss releases native fire and keyboard actions");
    Check(!f.Step(219).fire[0],"held trigger is blocked when focus returns");
    f.in.leftTrigger=0;f.Step(236);f.in.rightTrigger=1;Check(f.Step(253).fire[1],"other released hand can rearm after focus recovery");
    f.in.buttons=Menu;out=f.Step(270);Check(out.keys[Escape]&&!out.fire[1],"pause request immediately suppresses held native fire");
    out=f.Step(287,Context::Menu);Check(!out.keys[Escape],"held pause cannot immediately dismiss the newly opened menu");
    out=f.Step(304,Context::Suspended);Check(!out.leftMouse&&!out.rightMouse&&!out.fire[0]&&!out.fire[1],"loading resets all outputs");
}
void NativeBriefingNavigation() {
    for(bool cursor:{false,true})for(bool rightStick:{false,true}) {
        Fixture f;f.settings.menuWasd=true;f.settings.menuMouse=cursor;
        f.Step(100,Context::Briefing);
        (rightStick?f.in.rightY:f.in.leftY)=1;
        auto out=f.Step(117,Context::Briefing);
        Check(out.briefingStep==-2&&!out.keys[Up]&&!out.keys['W']&&out.mouseX==0&&out.mouseY==0,
              "either briefing stick uses one native Up focus command without keyboard/cursor input");
        Check(!f.Step(178,Context::Briefing).briefingStep&&!f.Step(467,Context::Briefing).briefingStep,
              "briefing focus emits no further navigation while the stick stays held");
        f.in={};f.Step(550,Context::Briefing);
        (rightStick?f.in.rightX:f.in.leftX)=1;out=f.Step(567,Context::Briefing);
        Check(out.briefingStep==1&&!out.keys[Right]&&!out.keys['D']&&!out.leftMouse&&!out.fire[0]&&!out.fire[1],
              "briefing horizontal selection never becomes walking, clicking or native fire");
        f.in={};f.Step(650,Context::Briefing);f.in.buttons=A;
        out=f.Step(667,Context::Briefing);Check(out.briefingConfirm&&!out.keys[Enter],"briefing A confirms focused native widget without a duplicate Enter");
        Check(!f.Step(684,Context::Briefing).briefingConfirm&&!f.Step(1200,Context::Briefing).briefingConfirm,"held briefing confirmation never repeats native activation");
        f.in={};f.Step(1250,Context::Briefing);f.in.rightTrigger=1;
        out=f.Step(1267,Context::Briefing);
        Check(out.briefingConfirm&&!out.keys[Enter]&&!out.leftMouse&&!out.fire[1],"briefing trigger confirms without cursor movement, duplicate keys or firearm intent");
        out=f.Step(1284,Context::Game);
        Check(!out.fire[1]&&!out.keys['R'],"held briefing confirmation cannot fire or reload on mission return");
        f.in={};f.Step(1350);f.in.rightTrigger=1;
        Check(f.Step(1367).fire[1],"briefing return rearms fire only after physical neutral");
    }
}
void ActionReleaseStickNeutral() {
    for(bool grip:{false,true})for(bool rightStick:{false,true})for(bool delayedContext:{false,true}) {
        Fixture f;f.Step(100);
        if(grip)f.in.rightGrip=1;else f.in.buttons=Y;
        (rightStick?f.in.rightY:f.in.leftY)=1;
        auto out=f.Step(117);
        Check(out.actionList&&out.keys['E']&&out.actionStep==1&&!out.keys['W'],"either action-list control permits either stick to select native actions without keyboard edges");
        if(grip)f.in.rightGrip=0;else f.in.buttons=0;
        out=f.Step(134,delayedContext?Context::Actions:Context::Game);
        Check(!out.keys['E']&&!out.keys['W']&&!out.keys['S']&&!out.keys['A']&&!out.keys['D']&&out.actionStep==0&&out.mouseX==0&&out.mouseY==0,
              "action release commits E without held-stick walking or another selection during deferred native context");
        out=f.Step(151,Context::Game);
        Check(!out.keys['W']&&!out.keys['D']&&out.mouseX==0&&out.mouseY==0,
              "held selection stick remains blocked after native action context settles");
        f.in={};f.Step(200);
        (rightStick?f.in.rightX:f.in.leftY)=1;out=f.Step(217);
        Check(rightStick?out.mouseX>0:out.keys['W'],"physical neutral rearms the selection stick for normal movement/turning");
    }
}
void HeadRelativeMovement() {
    Fixture f;f.settings.movementHeadRelative=true;f.Step(100);f.in.leftY=1;f.in.rightTrigger=1;auto out=f.Step(117);
    Check(!out.keys['W']&&!out.keys['D']&&out.fire[1],"missing native heading suppresses movement while preserving fire");
    f.in.movementYawValid=true;out=f.Step(134);Check(out.keys['W']&&!out.keys['D'],"zero relative heading preserves forward walking");
    f.in.movementYaw=1.5707963268f;out=f.Step(151);Check(out.keys['D']&&!out.keys['W'],"ninety degree right heading maps forward to native right");
    f.in.movementYaw=-1.5707963268f;out=f.Step(168);Check(out.keys['A']&&!out.keys['W'],"ninety degree left heading maps forward to native left");
    f.in.movementYaw=3.1415926536f;Check(f.Step(185).keys['S'],"looking behind maps forward to native backward");
    f.in.movementYaw=.7853981634f;out=f.Step(202);Check(out.keys['W']&&out.keys['D'],"diagonal view preserves diagonal walking");
    f.in.movementYaw=INFINITY;out=f.Step(219);Check(!out.keys['W']&&!out.keys['D'],"nonfinite heading cannot steer movement");
    f.in={};f.Step(236);f.in.rightX=1;f.in.rightY=1;out=f.Step(253);
    Check(out.mouseX>0&&out.mouseY==0,"game right stick turns body without head pitch by default");
    f.settings.rightStickPitch=true;Check(f.Step(270).mouseY<0,"optional stick pitch retains native mouse direction");
}
void AutomaticBodyHeading() {
    Fixture f;f.Step(100);f.in.movementYawValid=true;f.in.bodyTurn=.2f;
    auto out=f.Step(117);Check(out.mouseX>0,"positive fresh native body heading error turns body right");
    f.in.bodyTurn=-.2f;Check(f.Step(134).mouseX<0,"negative native body heading error turns body left");
    f.in.bodyTurn=.2f;f.in.rightX=-1;Check(f.Step(151).mouseX<0,"manual right stick overrides opposite automatic turn");
    f.in.rightX=0;f.in.movementYawValid=false;Check(f.Step(168).mouseX==0,"expired movement sample cannot continue automatic body following");
    f.in.movementYawValid=true;f.in.buttons=Y;Check(f.Step(185).mouseX==0,"held action list suppresses automatic body turning");
    f.in={};f.Step(202,Context::Inventory);f.in.movementYawValid=true;f.in.bodyTurn=1;
    Check(f.Step(219,Context::Inventory).mouseX==0,"inventory selection cannot automatically turn body");
    Check(f.Step(236,Context::Game,false).mouseX==0,"focus loss suppresses automatic body following");
    Fixture fast;fast.Step(100);fast.in.movementYawValid=true;fast.in.bodyTurn=3.14159265f;
    const auto behind=fast.Step(117);
    Check(behind.mouseX>14.f,"looking behind requests prompt body catch-up beyond the old slow cap");
    fast.in.bodyTurn=.04f;const auto settled=fast.Step(134);
    Check(settled.mouseX>0&&settled.mouseX<behind.mouseX*.1f,"body catch-up slows near head alignment");
    fast.in.bodyTurn=-3.14159265f;
    Check(std::fabs(fast.Step(151).mouseX+behind.mouseX)<.0001f,"large left and right turns have equal bounded speeds");
    Check(BodyFollowSpeed(INFINITY)==0&&BodyFollowSpeed(.2f,INFINITY)==0,"invalid catch-up input cannot send mouse motion");
    Fixture stick;stick.Step(100);stick.in.rightX=1;
    const float faster=stick.Step(117).mouseX;
    stick.settings.rightStickTurnScale=1;
    Check(std::fabs(stick.Step(134).mouseX*2.5f-faster)<.0001f,"default gameplay right-stick turns2.5 times faster with independent adjustment");
    stick.settings.menuMouse=true;stick.in={};stick.Step(200,Context::Menu);stick.in.rightX=1;
    const float menuSpeed=stick.Step(217,Context::Menu).mouseX;
    stick.settings.rightStickTurnScale=5;
    Check(std::fabs(stick.Step(234,Context::Menu).mouseX-menuSpeed)<.0001f,"gameplay turn multiplier cannot change menu cursor speed");
}
void CinematicSkip(){
    for(unsigned control=0;control<4;++control){
        Fixture f;f.settings.nativeMenus=true;f.settings.handMenu=true;f.Step(100,Context::Cinematic);
        if(control==0)f.in.buttons=A;else if(control==1)f.in.buttons=B;else if(control==2)f.in.buttons=Menu;else f.in.rightTrigger=1;
        auto out=f.Step(117,Context::Cinematic);
        Check(out.keys[Escape]&&!out.keys[Enter]&&!out.menuBack&&!out.menuConfirm&&!out.briefingBack&&!out.handMenuOpen,
            "movie A/RT/B/Menu uses only native Escape rather than an absent menu or wrist panel");
        Check(!out.fire[0]&&!out.fire[1]&&!out.leftMouse&&!out.rightMouse&&!out.keys['R']&&!out.keys[Space],
            "movie skip never fires, reloads, crouches or clicks through to underlying gameplay");
        Check(f.Step(234,Context::Cinematic).keys[Escape]&&!f.Step(237,Context::Cinematic).keys[Escape],
            "skip pulse lasts120ms for movie polling and releases even while controller remains held");
        Check(!f.Step(900,Context::Cinematic).keys[Escape],"holding skip cannot repeatedly cancel consecutive movies");
        out=f.Step(917,Context::Game);
        Check(!out.fire[1]&&!out.keys['R']&&!out.keys[Space]&&!out.keys[Escape],"movie exit consumes held skip until physical neutral");
        f.in={};f.Step(934);f.in.rightTrigger=1;Check(f.Step(951).fire[1],"neutral after movie restores normal independent native firing");
    }
    Fixture entering;entering.in.buttons=A;entering.in.rightTrigger=1;
    Check(!entering.Step(100,Context::Cinematic).keys[Escape],"buttons already held when movie starts cannot immediately skip it");
    entering.in={};entering.Step(117,Context::Cinematic);entering.in.buttons=A;
    Check(entering.Step(134,Context::Cinematic).keys[Escape],"fresh press after movie-entry neutral requests native skip");
    Check(!entering.Step(151,Context::Cinematic,false).keys[Escape],"focus loss immediately releases a pending movie skip");
    Fixture sticks;sticks.Step(100,Context::Cinematic);sticks.in.leftY=1;sticks.in.rightX=1;sticks.in.buttons=X|Y;sticks.in.leftTrigger=sticks.in.leftGrip=sticks.in.rightGrip=1;
    const auto out=sticks.Step(117,Context::Cinematic);
    Check(!out.keys[Escape]&&!out.keys['W']&&!out.keys['E']&&!out.keys[Shift]&&!out.menuStep&&!out.menuTab&&out.mouseX==0&&out.mouseY==0,
        "unmapped cinematic controls cannot walk, run, operate items or move a hidden menu cursor");
}
void RadialInventoryControls(){
    Fixture f;f.settings.immersiveGrip=true;f.settings.radialInventory=true;f.Step(100);
    f.in.buttons=RThumb;f.Step(117);f.in.buttons=0;
    const auto tap=f.Step(134);
    Check(!tap.actionList&&!tap.rightMouse&&!tap.recenter,"right-stick click leaves inventory ownership with the Y action list");
    f.in.buttons=Y;f.in.rightY=1;
    auto out=f.Step(151);
    Check(out.actionList&&out.keys['E']&&out.actionStep==1,"hold Y and vertical stick select the inventory action");
    f.settings.radialOpen=true;
    f.in.rightX=1;f.in.rightY=.2f;f.in.rightTrigger=1;f.in.leftGrip=1;
    out=f.Step(168,Context::Actions);
    Check(out.keys['E']&&out.actionList&&!out.actionStep&&!out.mouseX&&!out.fire[1],
        "horizontal carousel motion leaves the action open without turning, changing the action, or firing");
    f.in.rightX=0;f.in.rightY=-1;
    Check(!f.Step(178,Context::Actions).actionStep,"moving across the inventory stick boundary does not retrigger the action list");
    f.in.rightY=0;f.Step(182,Context::Actions);f.in.rightY=-1;out=f.Step(185,Context::Actions);
    Check(out.keys['E']&&out.actionStep==-1,"vertical stick moves the action highlight away from inventory");
    f.in.buttons=0;out=f.Step(202,Context::Actions);
    Check(!out.keys['E']&&!out.actionList&&!out.actionStep&&!out.keys['Q']&&!out.keys['G']&&!out.fire[1],
        "release Y ends the held inventory without any confirmation, item gesture, or late navigation");
    f.settings.radialOpen=false;
    const auto closed=f.Step(219);
    Check(!closed.fire[1]&&closed.mouseX==0,"wheel release requires neutral before turning or firing");
    f.in={};f.Step(236);f.in.buttons=RThumb;f.Step(253);
    Check(f.Step(903).recenter,"long right stick click still recenters");
    f.in.buttons=0;Check(!f.Step(920).rightMouse,"recenter release does not open the wheel");
}
void ActionTapHold(){
    using ActionGesture::Mode;
    Fixture tap;tap.settings.actionTapHold=true;tap.Step(100);
    tap.in.buttons=Y;tap.in.rightY=1;
    auto out=tap.Step(117);
    Check(out.keys['E']&&!out.actionList&&!out.actionStep&&out.actionGesture==Mode::Preview,
          "Y press gives the game an E edge while showing only the contextual prompt");
    tap.in.buttons=0;out=tap.Step(134,Context::Actions);
    Check(out.keys['E']&&!out.actionStep&&out.actionGesture==Mode::Tap,
          "a very short tap keeps E visible to the native input poll");
    out=tap.Step(172,Context::Actions);
    Check(!out.keys['E']&&!out.actionList&&!out.actionStep&&out.actionGesture==Mode::Tap,
          "tap releases E once with a receipt for the default action");
    Check(tap.Step(285).actionGesture==Mode::Native,"a completed tap stops owning later native keyboard presses");

    Fixture hold;hold.settings.actionTapHold=true;hold.Step(100);
    hold.in.buttons=Y;hold.Step(117);
    out=hold.Step(117+ActionGesture::HoldMs-1,Context::Actions);
    Check(out.keys['E']&&!out.actionList&&out.actionGesture==Mode::Preview,"the list stays compact up to the hold threshold");
    hold.in.rightY=1;out=hold.Step(117+ActionGesture::HoldMs,Context::Actions);
    Check(out.keys['E']&&out.actionList&&out.actionStep==1&&out.actionGesture==Mode::Expanded,
          "after the hold threshold the stick can select in the full action menu");
    hold.in.buttons=0;out=hold.Step(370,Context::Actions);
    Check(!out.keys['E']&&!out.actionList&&!out.actionStep&&out.actionGesture==Mode::Expanded,
          "release of a hold confirms the selected row and stops navigation");
    hold.in={};hold.Step(550);hold.in.buttons=Y;hold.Step(567);
    hold.in.buttons=Y|Menu;out=hold.Step(584);
    Check(!out.keys['E']&&out.keys[Escape]&&out.actionGesture==Mode::Cancel,
          "pausing during a Y gesture releases E without executing a world action");
}
}
int main(){IndependentFire();ReloadCrouchSprintAndGripAliases();NativeReloadOwnership();ImmersiveGrips();SprintPostureAndDragging();UnifiedNativeMenus();NativeMapZoom();NativeUiIdentity();OpticalControls();ThumbInventoryAndRecenter();NativeDropButton();ActionListLifecycle();ActionReleaseStickNeutral();NativeMenusAndInventory();NativeBriefingNavigation();FocusAndContextSafety();HeadRelativeMovement();AutomaticBodyHeading();CinematicSkip();RadialInventoryControls();ActionTapHold();std::printf("Controller mapping: %u checks passed.\n",checks);return 0;}

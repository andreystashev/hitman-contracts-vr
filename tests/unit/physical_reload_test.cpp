#include "game/weapons/physical_reload.hpp"
#include <cstdlib>
#include <cstdio>

using namespace PhysicalReload;

namespace {
unsigned checks=0;
void Check(bool value,const char* description) {
    ++checks;
    if(value)return;
    std::fprintf(stderr,"FAIL: %s\n",description);
    std::exit(1);
}
struct Fixture {
    Reload reload;
    Input in;
    Ammo ammo{5,11,7,true};
    Fixture() {
        in.hand.valid=true;
        in.receiver.basis=in.slide.basis=in.pocket.basis={{0,0,1},{0,1,0},{1,0,0}};
        in.pocket.position={-20,-30,0};
        in.slide.position={0,10,1};
    }
    Event Step(unsigned delta=16) {
        in.now+=delta;
        const auto event=reload.Step(in,ammo);
        in.hand.pressed=in.hand.released=in.eject=false;
        return event;
    }
    Event Eject(){in.eject=true;return Step();}
    void Grip(CameraPose at){in.hand.palm=at;in.hand.pressed=true;Step();}
    void LetGo(){in.hand.released=true;Step();}
    CameraPose AtReceiver(Vec3 offset={0,-3,0},float tilt=0.f) const {
        auto part=in.receiver;
        part.position=Add(part.position,Transform(part.basis,offset));
        part.basis=SwingHinge(part.basis,part.basis.right,tilt);
        auto palm=WristForSpare(part,SpareMount(in));
        palm.position=Add(palm.position,Scale(palm.basis.right,PalmAhead*in.units));
        return palm;
    }
    void CarryToReceiver(){in.hand.palm=AtReceiver();Step();}
    void Pull(float travel){
        in.hand.palm=in.slide;
        in.hand.palm.position=Subtract(in.slide.position,Scale(in.slide.basis.forward,travel*in.units));
        Step();
    }
};
void FullCycle(bool mirror,bool liveChamber){
    Fixture f;
    if(mirror){f.in.pocket.position.x=-f.in.pocket.position.x;f.in.support=1;}
    if(!liveChamber){f.ammo.loaded=0;f.ammo.chamber=false;}
    f.in.hand.palm=f.in.pocket;
    Check(!f.reload.PocketSpare(f.in,f.ammo),"a seated magazine leaves the pocket's Grip available");
    Check(f.Eject()==Event::Eject&&!f.reload.inserted&&f.ammo.loaded==(liveChamber?1:0),"eject retains only previously chambered ammo");
    const int reserve=liveChamber?15:11;
    Check(f.Eject()==Event::None&&f.ammo.reserve==reserve,"ejected rounds return to reserve exactly once");
    auto beltHeight=f.in.pocket;beltHeight.position.y-=.44f*f.in.units;
    f.in.hand.palm=beltHeight;
    Check(f.reload.PocketSpare(f.in,f.ammo)==7,"the new spare can be offered near the belt on either side");
    f.in.supportUnavailable=true;
    f.Grip(beltHeight);
    Check(f.reload.phase==Phase::Idle&&!f.reload.PocketSpare(f.in,f.ammo),
          "an exact foregrip or deliberate floor focus reserves Grip without consuming a spare");
    f.in.supportUnavailable=false;
    f.Grip(beltHeight);
    Check(f.reload.phase==Phase::Carry&&f.reload.OwnsGrip(),"free hand picks up spare at either pocket");
    f.CarryToReceiver();
    Check(f.reload.phase==Phase::Latched&&f.reload.OwnsGrip()&&f.ammo.reserve==reserve,"alignment latches without consuming inventory");
    f.LetGo();
    Check(f.reload.phase==Phase::Seating&&!f.reload.OwnsGrip()&&!f.reload.inserted,"release starts final seating");
    Check(f.Step(215)==Event::Seat&&f.reload.inserted&&f.ammo.reserve==reserve-7,"full seating debits one spare");
    Check(f.ammo.loaded==7+(liveChamber?1:0)&&f.ammo.chamber==liveChamber,"insertion keeps existing chamber state");
    f.Grip(f.in.slide);
    f.Pull(.015f);
    f.LetGo();
    Check(f.Step(85)==Event::None&&f.ammo.chamber==liveChamber,"short slide movement leaves the chamber alone");
    f.Grip(f.in.slide);
    f.Pull(.042f);
    Check(f.reload.BlocksFire()&&f.reload.travel>.03f,"slide follows the controller while grabbed");
    f.LetGo();
    Check(f.Step(85)==Event::Chamber&&f.ammo.loaded==7&&f.ammo.chamber,"full cycle ejects any old round and chambers one from the new magazine");
}
void SingleRoundFeed(Feed feed){
    Fixture f;
    f.in.feed=feed;
    f.ammo={0,4,4,false};
    if(HasCover(feed)){
        Check(f.Eject()==Event::Open&&f.reload.coverOpen&&f.reload.BlocksFire(),"opening an authored loading action blocks firing");
        Check(f.ammo.reserve==4,"opening a cylinder or break action cannot spend ammunition");
    }else Check(f.Eject()==Event::None&&!f.reload.coverOpen,"tube launcher retains its magazine during loading");
    for(int index=0;index<2;++index){
        f.in.prop=feed==Feed::Cylinder?Prop::Cartridge:Prop::Shell;
        auto offCentre=f.in.pocket;
        offCentre.position.x+=10.f;
        f.Grip(offCentre);
        const auto grasp=World(offCentre,LooseRoundMount(f.in.support,f.in.prop,f.in.units));
        Check(Near(f.reload.magazine.position,grasp.position,.01f),"round starts in the grasp even at the edge of the pocket volume");
        if(feed!=Feed::Tube){
            auto front=f.in.receiver;
            front.position=Add(front.position,Scale(front.basis.forward,.055f*f.in.units));
            Check(!RoundContact(f.in,front),"a loose round cannot feed the front of a cylinder or break action");
        }
        f.CarryToReceiver();
        Check(f.reload.phase==Phase::Latched&&f.reload.OwnsGrip(),"loose round locks into the guide until grip opens");
        f.LetGo();
        Check(f.Step(175)==Event::Seat&&f.ammo.loaded==index+1&&f.ammo.reserve==3-index,
            "a fixed feed consumes exactly one round per successful insertion");
    }
    Check(!f.ammo.chamber,"loading the fixed feed does not independently chamber");
    if(HasCover(feed)){
        f.Grip(f.in.slide);f.in.hand.released=true;
        Check(f.Step()==Event::Close&&!f.reload.coverOpen&&f.ammo.chamber,"free hand closes an open action and acknowledges its readiness");
    }else{
        f.Grip(f.in.slide);f.Pull(.04f);f.LetGo();
        Check(f.Step(85)==Event::Chamber&&f.ammo.chamber&&f.ammo.loaded==2,
            "pump cycles the first loaded round without deducting a second reserve round");
    }
}
void MagnumChambers(){
    Fixture f;
    f.in.feed=Feed::Cylinder;
    f.in.prop=Prop::Cartridge;
    f.in.roundsPerGrip=2;
    f.ammo={0,5,5,false};
    const CameraPose bind{{{0,0,1},{0,1,0},{1,0,0}},{-.08f,15.34f,-.86f}};
    const auto drum=SwingPart(bind,{-2.3f,10.8f,-6.7f},{0,0,1},.94f);
    f.in.receiver=Magnum500RearFace(drum);
    Check(f.Eject()==Event::Open,"Magnum opens before loading the five stock chambers");
    constexpr Vec3 centres[]={{0,.18f,-8.95f},{1.51f,-.97f,-8.95f},{.92f,-2.77f,-8.95f},
        {-.92f,-2.77f,-8.95f},{-1.51f,-.97f,-8.95f}};
    for(int loaded:{0,2,4}){
        f.Grip(f.in.pocket);
        const int count=std::min(2,5-loaded);
        Check(f.reload.spareRounds==count,"Magnum loads pairs and ends with a single round");
        for(int n=0;n<count;++n)f.in.roundDestination[n]=Magnum500RoundOffset(loaded+n,f.in.units);
        f.CarryToReceiver();f.LetGo();
        Check(f.reload.phase==Phase::Seating,"Magnum releases its aligned rounds into the open drum");
        f.in.now+=400;
        for(int n=0;n<count;++n){
            const auto cartridge=f.reload.RoundPose(f.in,n);
            const auto rear=Add(cartridge.position,Scale(cartridge.basis.forward,-.020f*f.in.units));
            Check(Near(Local(drum,{cartridge.basis,rear}).position,centres[loaded+n],.01f),
                "each cartridge base sits in its measured rear opening after the drum rotates");
        }
        Check(f.Step()==Event::Seat&&f.ammo.loaded==loaded+count,"Magnum credits each chamber exactly once");
    }
}
}

int main(){
    FullCycle(false,false);
    FullCycle(true,true);
    SingleRoundFeed(Feed::Tube);
    SingleRoundFeed(Feed::Cylinder);
    SingleRoundFeed(Feed::Break);
    MagnumChambers();
    Fixture cylinder;
    cylinder.in.feed=Feed::Cylinder;
    cylinder.in.roundsPerGrip=2;
    cylinder.ammo={4,10,5,true};
    Check(cylinder.Eject()==Event::Open&&cylinder.ammo.loaded==4&&cylinder.ammo.reserve==10&&
          !cylinder.ammo.chamber&&cylinder.reload.BlocksFire(),
        "opening the cylinder keeps four live rounds in place and locks firing");
    cylinder.Grip(cylinder.in.pocket);
    Check(cylinder.reload.spareRounds==1,"only the empty chamber takes a spare round");
    cylinder.CarryToReceiver();cylinder.LetGo();
    Check(cylinder.Step(185)==Event::Seat&&cylinder.ammo.loaded==5&&cylinder.ammo.reserve==9,
        "topping up consumes one round from reserve");
    Check(cylinder.Eject()==Event::Close&&cylinder.ammo.chamber&&!cylinder.reload.BlocksFire(),
        "closing the cylinder makes its retained rounds ready");
    Fixture belt;
    belt.in.feed=Feed::Belt;
    const int beltRounds=belt.ammo.loaded+belt.ammo.reserve;
    Check(belt.Eject()==Event::Eject&&belt.reload.coverOpen&&!belt.reload.inserted&&belt.reload.BlocksFire()&&
          !belt.ammo.chamber&&belt.ammo.loaded==0&&belt.ammo.reserve==beltRounds,
          "opening and ejecting the belt returns every round without leaving a phantom round in the chamber");
    belt.Grip(belt.in.pocket);belt.CarryToReceiver();belt.LetGo();
    Check(belt.Step(215)==Event::Seat&&belt.reload.coverOpen&&belt.reload.BlocksFire(),"a seated pack leaves the open cover blocking fire");
    Check(belt.Eject()==Event::Close&&belt.reload.inserted&&!belt.reload.coverOpen,"second action closes the belt feed without discarding the installed pack");
    for(const auto& profile:Profiles)Check(FindProfile(profile.name)==&profile,"every stock firearm family maps to a profile");
    for(const char* alias:{"Gun_Hardballer_Silenced_Dual_01","Gun_500Magnum_PICKUP","Smg_RugerMP9 _01","Rifle_Sniper_PGM_Silenced_01","Rifle_AK47_Silenced_01"})
        Check(FindProfile(alias)!=nullptr,"authored variants map to their family");
    Check(FindProfile("Rifle_Shotgun_01")->feed==Feed::Break&&FindProfile("Rifle_Spas12_01")->feed==Feed::Tube,
          "the stock side-by-side opens while the SPAS uses a tube and a pump");
    const auto* spasProfile=FindProfile("Rifle_Spas12_01");
    Fixture spas;
    spas.in.feed=spasProfile->feed;
    spas.in.prop=spasProfile->prop;
    spas.in.opensTube=spasProfile->automaticCycle;
    spas.in.roundsPerGrip=spasProfile->roundsPerGrip;
    spas.ammo={0,3,8,false};
    spas.Grip(spas.in.pocket);
    Check(!spas.reload.OwnsGrip()&&spas.ammo.reserve==3,"a closed SPAS fore-end leaves pocket Grip free");
    Check(spas.Eject()==Event::Open&&spas.reload.BlocksFire(),"SPAS reload button opens the action and locks firing");
    spas.in.hand.palm=spas.in.pocket;spas.in.hand.pressed=true;
    Check(spas.Step()==Event::TakeSpare&&spas.reload.spareRounds==2&&spas.ammo.reserve==3,"SPAS pocket grab signals two shells without crediting them early");
    spas.CarryToReceiver();spas.LetGo();
    Check(spas.Step(185)==Event::None&&spas.reload.SeatProgress(spas.in)==1.f&&spas.ammo.reserve==3,
          "the second shell continues its insertion after the first one reaches the port");
    Check(spas.Step(150)==Event::Seat&&spas.ammo.loaded==2&&spas.ammo.reserve==1,"one release seats exactly two shells");
    spas.Grip(spas.in.pocket);
    Check(spas.reload.spareRounds==1,"a partial pocket supplies its last shell");
    spas.CarryToReceiver();spas.LetGo();
    Check(spas.Step(180)==Event::Seat&&spas.ammo.loaded==3&&spas.ammo.reserve==0,"the last shell seats for its exact count");
    Check(spas.Eject()==Event::Close&&spas.ammo.chamber&&!spas.reload.BlocksFire(),"closing the SPAS makes the tube ready");
    spas.ammo={7,5,8,true};
    Check(spas.Eject()==Event::Open,"a loaded SPAS can open for topping up");
    spas.Grip(spas.in.pocket);
    Check(spas.reload.spareRounds==1,"the chamber is included in the eight-round tube limit");
    spas.CarryToReceiver();spas.LetGo();
    Check(spas.Step(180)==Event::Seat&&spas.ammo.loaded==8&&spas.ammo.reserve==4,"the SPAS stops at eight total rounds");
    spas.Grip(spas.in.pocket);
    Check(!spas.reload.OwnsGrip(),"a full SPAS does not claim spare shells");
    const Basis receiver{{0,0,1},{0,1,0},{1,0,0}};
    const Basis authored{{0,0,-1},{0,-1,0},{1,0,0}};
    const auto tilted=SwingHinge(authored,receiver.right,.68f);
    Check(ValidateBasis(tilted)&&Dot(Scale(tilted.forward,-1),receiver.up)<-.5f,
          "hinge turns the rendered barrel down even with a reversed authored part axis");
    Check(!FindProfile("CC_BoltGun_01")&&!FindProfile("Rifle_AK4777"),"non-firearms and unrelated templates remain outside the catalogue");
    Fixture f;
    f.Eject();
    f.in.supportUnavailable=true;
    f.Grip(f.in.pocket);
    Check(f.reload.phase==Phase::Idle,"occupied support hand cannot grab a spare");
    f.in.supportUnavailable=false;
    f.Grip(f.in.pocket);
    f.in.hand.palm=f.AtReceiver();
    auto& backward=f.in.hand.palm.basis;
    backward.forward=Scale(backward.forward,-1);
    backward.right=Scale(backward.right,-1);
    f.Step();
    Check(f.reload.phase==Phase::Carry,"opposite insertion orientation cannot latch");
    f.in.hand.palm=f.AtReceiver({14,-3,0});
    Check(f.Step()==Event::None&&f.reload.phase==Phase::Carry,"magazine beyond the side of the capture region cannot latch");
    f.in.hand.palm=f.AtReceiver({0,3,0});
    Check(f.Step()==Event::None&&f.reload.phase==Phase::Carry,"overlapping magazine cannot latch from above the entry");
    f.in.hand.palm=f.AtReceiver({0,-3,0},3.14159265f);
    Check(f.Step()==Event::Latch&&f.reload.OwnsGrip(),"an inverted spare directly at the entrance can align and pin the hand");
    Check(f.Step(50)==Event::None&&ValidatePose(f.reload.magazine),"the guided 180-degree adjustment has a continuous valid orientation");
    f.CarryToReceiver();
    f.in.hand.palm.position.x+=30;
    f.Step();
    Check(f.reload.phase==Phase::Carry,"pulling away before release cancels the latch");
    f.LetGo();
    Check(f.ammo.reserve==15&&!f.reload.inserted,"dropping an unseated spare does not debit reserve");
    f.Grip(f.in.pocket);
    f.CarryToReceiver();
    f.in.hand.palm=f.AtReceiver({18,-3,0});
    f.LetGo();
    Check(f.reload.phase==Phase::Idle&&f.ammo.reserve==15,"release outside the guide cancels even on the same sample");
    f.Grip(f.in.pocket);
    f.CarryToReceiver();
    f.LetGo();
    f.in.hand.valid=false;
    Check(f.Step(250)==Event::None&&!f.reload.inserted&&f.ammo.reserve==15,"tracking loss during seating does not commit");
    f.in.hand.valid=true;
    f.Grip(f.in.slide);
    f.Pull(.041f);
    f.LetGo();
    Check(f.Step(85)==Event::Chamber&&!f.ammo.chamber&&f.ammo.loaded==0,"slide can clear an old chamber without a magazine");

    Fixture dry;
    dry.ammo={0,2,7,false};
    dry.Eject();
    dry.Grip(dry.in.pocket);
    dry.CarryToReceiver();
    dry.LetGo();
    Check(dry.Step(215)==Event::Seat&&dry.ammo.loaded==2&&dry.ammo.reserve==0,"partial reserve can seat exactly once");
    dry.Eject();
    Check(dry.ammo.reserve==2&&!dry.ammo.loaded,"ejecting a partial magazine restores the last rounds");

    Fixture guide;
    guide.in.shape=DefaultShape(Prop::CurvedMagazine);
    guide.Eject();
    auto nearPocket=guide.in.pocket;
    nearPocket.position=Add(nearPocket.position,{-11,-29,12});
    guide.Grip(nearPocket);
    Check(guide.reload.phase==Phase::Carry,"pressing Grip low and forward within the pouch volume acquires a spare");
    const auto wrist=GripWrist(guide.reload.magazine,guide.in.shape,0,guide.in.units);
    Check(Near(Add(wrist.position,Scale(wrist.basis.right,PalmAhead*guide.in.units)),nearPocket.position,.001f),
          "grab uses a fixed wrist mount even at the edge of the pocket volume");
    guide.in.hand.palm=guide.AtReceiver({6,-9,3},.54f);
    Check(guide.Step()==Event::Latch&&guide.ammo.reserve==15,"an angled spare beside the entrance latches without a manual insertion");
    guide.Step(110);
    const auto aligned=Local(guide.in.receiver,guide.reload.magazine);
    Check(Near(aligned.position,{0,-4.4f,0},.001f),"guide aligns the spare at the entrance and leaves the final travel for release");
    guide.LetGo();
    guide.in.receiver.position={5,2,-9};
    guide.in.receiver.basis={{1,0,0},{0,0,1},{0,1,0}};
    Check(guide.Step(80)==Event::None&&guide.ammo.reserve==15,"moving weapon cannot commit before final travel");
    const auto advancing=Local(guide.in.receiver,guide.reload.magazine);
    Check(std::abs(advancing.position.x)<.001f&&std::abs(advancing.position.z)<.001f&&advancing.position.y>-4.4f&&advancing.position.y<0,
          "seating tracks the moving gun along the actual guide axis");
    Check(guide.Step(85)==Event::Seat&&Near(guide.reload.magazine.position,guide.in.receiver.position,.001f)&&guide.ammo.reserve==8,
          "only the exact seated pose commits the magazine");
    Fixture direct;
    direct.Eject();
    auto distant=direct.in.pocket;
    distant.position.y-=55.f;
    direct.Grip(distant);
    Check(direct.reload.phase==Phase::Idle,"free-hand grip below the pouch volume cannot acquire a spare");
    direct.Grip(direct.in.pocket);
    direct.in.hand.palm=direct.AtReceiver({-5,-10,3},.40f);
    direct.LetGo();
    Check(direct.reload.phase==Phase::Seating&&direct.ammo.reserve==15,"contact on the release sample starts alignment without a second squeeze");
    Check(direct.Step(Reload::GuideMs)==Event::None&&direct.ammo.reserve==15,"finishing alignment alone does not spend ammunition");
    Check(direct.Step(165)==Event::Seat&&direct.ammo.reserve==8,"release beside the receiver seats once at its native anchor");
    Fixture reach;
    reach.Eject();reach.Grip(reach.in.pocket);
    reach.in.hand.palm=reach.AtReceiver();
    reach.in.reachablePalm=reach.AtReceiver({-11,-3,0});
    reach.in.limitedReach=true;
    Check(reach.Step()==Event::None&&reach.reload.phase==Phase::Carry&&Near(reach.reload.magazine.position,{-11,-3,0},.001f),
          "a controller beyond anatomical reach keeps the spare at the visible hand and cannot latch remotely");

    Edge edge;
    Hand press;
    edge.Update(true,1,press);
    Check(!press.pressed,"holding grip on reconnect cannot acquire a new gesture");
    edge.Update(true,0,press);
    edge.Update(true,.8f,press);
    Check(press.pressed,"press fires after a neutral sample");
    edge.Update(true,.4f,press);
    Check(!press.pressed&&!press.released,"grip hysteresis keeps a latch while easing pressure");
    edge.Update(false,0,press);
    Check(!press.valid&&!press.released,"invalid samples cannot synthesize a release");
    std::printf("Physical reload: %u checks passed\n",checks);
}

// Compile the actual consumer implementation into this isolated fixture. No
// game is opened and no engine hook can be installed: NativeRig is stubbed out.
#include "game/character/native_hands.cpp"
#include <array>
#include <cstdio>

namespace NativeRig {
bool Install(bool,Log){return false;}
void Suspend(){}
bool VisualSnapshot(VisualFrame&){return false;}
Stats Snapshot(){return {};}
}
namespace NativeTwoHand {
unsigned suspends=0;
void Constrain(std::uintptr_t,const Hands::TrackingFrame&,NativeHands::VisualTargets&){}
void Suspend(){++suspends;}
}

// This fixture covers the IPC consumer with no game environment.
namespace NativeReticleTrace {
bool CanConstrainHands(){return false;}
bool ConstrainHands(std::uintptr_t,const NativeHandContact::Hand (&)[2],bool,float,
                    NativeHandContact::Result&,const NativeHandContact::Bodies*){return false;}
}
namespace NativeReload {MagazineHand SupportGrip(std::uintptr_t,unsigned){return {};}}
namespace NativeWeapon {
bool ContactOffsets(std::uintptr_t,unsigned,std::uint32_t,NativeHandContact::Shape&){return false;}
bool MinigunSupport(std::uintptr_t,unsigned,const NativeCameraMath::CameraPose&,NativeCameraMath::CameraPose&){return false;}
}
namespace NativeInteractions {
Stats Snapshot(){return {};}
void ContactBodies(std::uintptr_t,NativeCameraMath::Vec3,NativeHandContact::Bodies&){}
std::uint32_t ContactBodyToIgnore(std::uintptr_t,unsigned){return 0;}
bool ContactAmmoOffsets(std::uintptr_t,unsigned,NativeHandContact::Shape&){return false;}
bool ContactOffsets(std::uintptr_t,unsigned,std::uint32_t,NativeHandContact::Shape&,
                    const NativeCameraMath::CameraPose&,const NativeCameraMath::CameraPose&){return false;}
}

int main() {
    int failures=0;
    const auto check=[&](bool value,const char* text){if(!value){++failures;std::printf("FAIL: %s\n",text);}};
    auto* producer=HandsIPC::CreateProducer(GetCurrentProcessId());
    if(!producer){std::printf("FAIL: could not create isolated IPC fixture\n");return 1;}
    Hands::TrackingFrame frame;
    frame.present=true;frame.mounted=true;frame.tick=GetTickCount();
    frame.head.orientationValid=true;frame.head.positionValid=true;frame.head.tick=frame.tick;
    frame.hands[0].visualTrigger=176;frame.hands[0].visualGrip=240;
    HandsIPC::PublishFrame(producer,frame);
    InterlockedExchange(&producer->connected,0);
    InterlockedExchange(&producer->consumerHeartbeatTick,0);
    Hands::TrackingFrame received;
    check(Sample(received),"consumer reads initial sample before producer acknowledges connection");
    check(InterlockedCompareExchange(&producer->consumerHeartbeatTick,0,0)!=0,"initial consumer announces heartbeat");
    check(received.present&&received.mounted,"consumer receives actual published payload");
    check(received.hands[0].visualTrigger==176&&received.hands[0].visualGrip==240&&
          received.hands[0].trigger==0&&received.hands[0].grip==0&&!received.hands[0].inputValid,
          "visual fingers can move while the action input is suppressed");
    const auto race=[&](auto&& test) {
        const LONG sequence=InterlockedCompareExchange(&producer->sequence,0,0);
        InterlockedExchange(&producer->sequence,sequence|1);
        test();
        InterlockedExchange(&producer->sequence,sequence);
    };
    race([&]{
        check(Sample(received),"transient producer seqlock write retains last fresh accepted head");
        check(received.head.tick==frame.head.tick,"cached payload preserves original sensor tick");
        Sleep(110);
        check(!Sample(received),"cached frame expires during continued producer write");
    });
    frame.head.tick=GetTickCount();HandsIPC::PublishFrame(producer,frame);
    check(Sample(received),"fresh producer frame resumes after expired cache");
    frame.mounted=false;HandsIPC::PublishFrame(producer,frame);
    check(!Sample(received),"explicit unmounted payload immediately revokes accepted pose");
    race([&]{check(!Sample(received),"seqlock race cannot resurrect pose after explicit unmount");});
    frame.mounted=true;frame.head.tick=GetTickCount();HandsIPC::PublishFrame(producer,frame);
    check(Sample(received),"valid remounted frame resumes tracking");
    const LONG host=InterlockedCompareExchange(&producer->hostPid,0,0);
    race([&]{
        InterlockedExchange(&producer->hostPid,host+1);
        check(!Sample(received),"another host cannot inherit previous writer cached pose");
        InterlockedExchange(&producer->hostPid,host);
    });
    frame.head.tick=GetTickCount();HandsIPC::PublishFrame(producer,frame);
    check(Sample(received),"original writer resumes with an actual complete frame");
    // Body heading uses raw input, independently of whether a controller has
    // a tracked 6DOF pose. It must still obey the producer/frame lifecycle.
    installed=true;
    frame.tick=frame.head.tick=GetTickCount();frame.hands[1].inputValid=true;
    frame.hands[1].stick[0]=.65f;HandsIPC::PublishFrame(producer,frame);
    float rightStick=0;
    check(NativeHands::ReadRightStick(rightStick)&&std::fabs(rightStick-.65f)<.001f,"fresh manual right stick is available without a controller pose");
    installed=false;
    check(NativeHands::ReadRightStick(rightStick)&&std::fabs(rightStick-.65f)<.001f,"manual turning priority survives disabled visible hands");
    installed=true;
    frame.hands[1].inputValid=false;HandsIPC::PublishFrame(producer,frame);
    check(!NativeHands::ReadRightStick(rightStick)&&rightStick==0,"invalid input cannot keep manual turning latched");
    frame.hands[1].inputValid=true;frame.tick=GetTickCount()-101;HandsIPC::PublishFrame(producer,frame);
    check(!NativeHands::ReadRightStick(rightStick)&&rightStick==0,"old input frame cannot suspend body follow indefinitely");
    frame.tick=frame.head.tick=GetTickCount();HandsIPC::PublishFrame(producer,frame);
    check(NativeHands::ReadRightStick(rightStick),"fresh input resumes after stale input");
    InterlockedExchange(&producer->shutdown,1);
    check(!Sample(received),"producer shutdown suppresses controller input immediately");
    check(!shared&&!connected.load()&&!hostAlive.load(),"shutdown detaches orphanable consumer view and clears connection status");
    check(!NativeHands::ReadRightStick(rightStick)&&rightStick==0,"producer shutdown clears manual turn input");
    InterlockedExchange(&producer->shutdown,0);
    openAttempt=GetTickCount()-1000; // isolated clock advance, no sleep needed
    race([&]{check(!Sample(received),"post-shutdown torn frame cannot reuse pre-shutdown cache");});
    InterlockedExchange(&producer->heartbeatTick,static_cast<LONG>(GetTickCount()-HandsIPC::ConsumerTimeoutMs-1));
    check(!Sample(received),"silent producer is rejected");
    check(!shared&&!connected.load(),"five-second silent producer releases the old mapped view");
    openAttempt=GetTickCount()-1000;
    frame.head.tick=GetTickCount()-101;HandsIPC::PublishFrame(producer,frame);
    check(!Sample(received),"stale head sample is rejected despite producer heartbeat");
    frame.head.tick=GetTickCount();frame.mounted=false;HandsIPC::PublishFrame(producer,frame);
    check(!Sample(received),"unmounted headset suppresses hands");
    owner=0x1234;const auto supportSuspends=NativeTwoHand::suspends;
    NativeHands::Suspend(true);
    check(owner==0x1234&&NativeTwoHand::suspends==supportSuspends,
          "owned optical view hides the rig without dropping the same player's support toggle");
    NativeHands::VisualTargets hidden;
    check(!NativeHands::GetVisualTargets(hidden),"retained optical support never leaves visible stale hand targets");
    NativeHands::Suspend();
    check(owner==0&&NativeTwoHand::suspends==supportSuspends+1,
          "ordinary suspension clears both player ownership and the foregrip intent");
    UnmapViewOfFile(producer);
    if(shared)UnmapViewOfFile(shared);
    std::printf("Native hands IPC: %s\n",failures?"FAILED":"passed");
    return failures?1:0;
}

// Actual NativeHands consumer + separate Windows producer processes. No game,
// input, headset runtime or engine hooks. Process exit genuinely destroys the
// named section while the consumer deliberately retains its old mapped view.
#include "game/character/native_hands.cpp"
#include <cstdio>
#include <string>
#include <cwchar>
namespace NativeRig {
bool Install(bool,Log){return false;}
void Suspend(){}
bool VisualSnapshot(VisualFrame&){return false;}
Stats Snapshot(){return {};}
}
namespace NativeTwoHand {
void Constrain(std::uintptr_t,const Hands::TrackingFrame&,NativeHands::VisualTargets&){}
void Suspend(){}
}
namespace NativeReticleTrace {
bool testingContact=false;
unsigned contactQueries=0;
bool historyUsed=false;
bool CanConstrainHands(){return testingContact;}
bool ConstrainHands(std::uintptr_t,const NativeHandContact::Hand (&hands)[2],bool,float,
                    NativeHandContact::Result& result,const NativeHandContact::Bodies*){
    ++contactQueries;historyUsed=hands[1].hasPrevious;
    result.offset[1].z=-1.f;
    return true;
}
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
                    const NativeCameraMath::CameraPose&,const NativeCameraMath::CameraPose&){return false;}}
namespace {
unsigned checks=0,failures=0;
void Check(bool value,const char* message){++checks;if(!value){++failures;std::printf("FAIL: %s\n",message);}}
std::wstring EventName(DWORD parent,unsigned serial,const wchar_t* kind) {
    return L"Local\\ContractsHandsReconnect-"+std::to_wstring(parent)+L"-"+std::to_wstring(serial)+L"-"+kind;
}
int Producer(DWORD parent,unsigned serial,float marker,bool abrupt) {
    const HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,EventName(parent,serial,L"ready").c_str());
    const HANDLE stop=OpenEventW(SYNCHRONIZE,FALSE,EventName(parent,serial,L"stop").c_str());
    auto* channel=HandsIPC::CreateProducer(parent);
    if(!ready||!stop||!channel)return 10;
    InterlockedExchange(&channel->shutdown,0);
    const DWORD start=GetTickCount();bool announced=false;
    while(GetTickCount()-start<15000&&WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        Hands::TrackingFrame next;next.present=next.mounted=true;next.tick=next.head.tick=GetTickCount();
        next.head.orientationValid=next.head.positionValid=true;
        next.head.position[0]=marker;next.hands[1].inputValid=true;next.hands[1].stick[0]=marker;
        HandsIPC::PublishFrame(channel,next);
        const LONG consumer=InterlockedCompareExchange(&channel->consumerHeartbeatTick,0,0);
        InterlockedExchange(&channel->connected,consumer&&GetTickCount()-static_cast<DWORD>(consumer)<=5000?1:0);
        if(!announced){SetEvent(ready);announced=true;}Sleep(5);
    }
    if(abrupt)ExitProcess(0); // no shutdown marker: exercise the silent-host path
    InterlockedExchange(&channel->shutdown,1);InterlockedExchange(&channel->hostPid,0);
    UnmapViewOfFile(channel);CloseHandle(ready);CloseHandle(stop);return 0;
}
struct Child {
    HANDLE ready=nullptr,stop=nullptr;PROCESS_INFORMATION process{};
    bool Start(unsigned serial,float marker,bool abrupt) {
        const DWORD parent=GetCurrentProcessId();
        ready=CreateEventW(nullptr,TRUE,FALSE,EventName(parent,serial,L"ready").c_str());
        stop=CreateEventW(nullptr,TRUE,FALSE,EventName(parent,serial,L"stop").c_str());
        wchar_t executable[MAX_PATH];GetModuleFileNameW(nullptr,executable,MAX_PATH);
        std::wstring command=L"\""+std::wstring(executable)+L"\" --producer "+std::to_wstring(parent)+L" "+
            std::to_wstring(serial)+L" "+std::to_wstring(marker)+L" "+(abrupt?L"1":L"0");
        STARTUPINFOW startup{};startup.cb=sizeof(startup);
        return ready&&stop&&CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)&&
            WaitForSingleObject(ready,3000)==WAIT_OBJECT_0;
    }
    void Stop(){if(stop)SetEvent(stop);if(process.hProcess)WaitForSingleObject(process.hProcess,3000);}
    ~Child(){Stop();if(process.hThread)CloseHandle(process.hThread);if(process.hProcess)CloseHandle(process.hProcess);if(ready)CloseHandle(ready);if(stop)CloseHandle(stop);}
};
bool SectionNameGone() {
    auto* probe=HandsIPC::OpenConsumer(GetCurrentProcessId());
    if(probe)UnmapViewOfFile(probe);
    return probe==nullptr;
}
void ContactFollowsNativeFrame(){
    using namespace NativeReticleTrace;
    testingContact=true;
    NativeHands::VisualTargets raw;
    raw.player=1;raw.active[1]=true;raw.tick=101;
    CameraPose base{};
    auto frame=raw;
    ApplyWorldContact(base,99,5,frame);
    Check(contactQueries==1&&frame.pose[1].position.z==-1.f,"initial eye gets the verified wall correction");
    frame=raw;ApplyWorldContact(base,99,5,frame);
    Check(contactQueries==1,"matching camera calls reuse the same native contact");
    frame=raw;frame.pose[1].position.z=5.f;base.position.z=5.f;
    ApplyWorldContact(base,99,5,frame);
    Check(contactQueries==2&&historyUsed&&frame.pose[1].position.z==4.f,
        "the second eye recasts when its native body advances in the same pair and Windows tick");
    frame=raw;ApplyWorldContact(base,99,6,frame);
    Check(contactQueries==3&&!historyUsed,"recenter cannot reuse the previous physical contact history");
    testingContact=false;contactFrame={};
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc==6&&std::wcscmp(argv[1],L"--producer")==0)
        return Producer(std::wcstoul(argv[2],nullptr,10),std::wcstoul(argv[3],nullptr,10),std::wcstof(argv[4],nullptr),std::wcstoul(argv[5],nullptr,10)!=0);
    if(argc!=1)return 2;
    ContactFollowsNativeFrame();
    Child first,second,third;Hands::TrackingFrame received;
    if(!first.Start(1,.25f,false)){std::puts("FAIL: first isolated child producer failed");return 1;}
    Check(Sample(received)&&received.head.position[0]==.25f,"actual consumer receives first child producer");
    auto* orphan=shared;
    first.Stop();
    Check(SectionNameGone(),"producer exit removes section name although consumer still holds its old view");
    if(!second.Start(2,.75f,true)){std::puts("FAIL: second isolated child producer failed");return 1;}
    Check(shared==orphan,"consumer still points to original unnamed section before sampling");
    Check(!Sample(received)&&shared==nullptr&&!connected.load()&&!hostAlive.load(),"shutdown detaches original view before new producer is sampled");
    const DWORD attempted=openAttempt;
    Check(!Sample(received)&&shared==nullptr&&openAttempt==attempted,"reconnect backoff prevents immediate repeated opens");
    Sleep(1010);
    Check(Sample(received)&&received.head.position[0]==.75f,"one-second retry maps second producer's genuinely new section");
    Sleep(20);
    Check(InterlockedCompareExchange(&shared->connected,0,0)==1,"replacement producer receives consumer heartbeat in new channel");
    second.Stop();
    Check(SectionNameGone(),"abrupt second producer exit leaves another unnamed consumer view");
    if(!third.Start(3,-.5f,false)){std::puts("FAIL: third isolated child producer failed");return 1;}
    Sleep(120);
    Check(!Sample(received)&&shared!=nullptr,"brief host silence revokes old tracking but does not churn mappings");
    Sleep(HandsIPC::ConsumerTimeoutMs);
    Check(!Sample(received)&&shared==nullptr&&!connected.load(),"five-second silent-host timeout detaches old view even without shutdown marker");
    Sleep(1010);
    Check(Sample(received)&&received.head.position[0]==-.5f,"third producer tracking resumes after actual abrupt restart");
    float right=0;
    Check(NativeHands::ReadRightStick(right)&&right==-.5f,"manual body-turn priority reads replacement host's fresh raw stick");
    third.Stop();Sample(received);
    Check(shared==nullptr&&!haveCachedFrame&&cachedHost==0,"final producer shutdown clears view and previous host cached pose");
    if(shared){UnmapViewOfFile(shared);shared=nullptr;}
    std::printf("Native hands actual producer restart: %u checks, %u failures.\n",checks,failures);
    return failures?1:0;
}

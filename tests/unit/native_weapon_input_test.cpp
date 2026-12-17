// Actual weapon reader and separate producer processes; no game, headset,
// engine calls or global input. Restart replaces the named section itself.
#include "game/weapons/native_weapon_input.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
namespace {
unsigned checks=0,failures=0;
void Check(bool value,const char* text){++checks;if(!value){++failures;std::printf("FAIL: %s\n",text);}}
std::wstring Name(DWORD parent,unsigned serial,const wchar_t* kind){
    return L"Local\\ContractsWeaponInputTest-"+std::to_wstring(parent)+L"-"+std::to_wstring(serial)+L"-"+kind;
}
int Producer(DWORD parent,unsigned serial,float marker,unsigned exitKind){
    HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,Name(parent,serial,L"ready").c_str());
    HANDLE stop=OpenEventW(SYNCHRONIZE,FALSE,Name(parent,serial,L"stop").c_str());
    auto* channel=HandsIPC::CreateProducer(parent);
    if(!ready||!stop||!channel)return 2;
    const DWORD start=GetTickCount();
    while(WaitForSingleObject(stop,0)==WAIT_TIMEOUT&&GetTickCount()-start<10000){
        Hands::TrackingFrame frame{};frame.present=frame.mounted=true;
        frame.tick=frame.head.tick=GetTickCount();frame.head.orientationValid=frame.head.positionValid=true;
        frame.head.position[0]=marker;
        for(unsigned side=0;side<2;++side){frame.hands[side].inputValid=true;
            frame.hands[side].pose.orientationValid=frame.hands[side].pose.positionValid=true;
            frame.hands[side].pose.tick=frame.tick;frame.hands[side].trigger=side?marker:1.f-marker;}
        HandsIPC::PublishFrame(channel,frame);SetEvent(ready);Sleep(5);
    }
    if(exitKind==1)ExitProcess(0); // no shutdown or ownership release
    if(!exitKind)InterlockedExchange(&channel->shutdown,1);
    InterlockedExchange(&channel->hostPid,0);
    UnmapViewOfFile(channel);CloseHandle(ready);CloseHandle(stop);return 0;
}
struct Child {
    HANDLE ready=nullptr,stop=nullptr;PROCESS_INFORMATION process{};
    bool Start(unsigned serial,float marker,unsigned exitKind){
        const DWORD parent=GetCurrentProcessId();
        ready=CreateEventW(nullptr,TRUE,FALSE,Name(parent,serial,L"ready").c_str());
        stop=CreateEventW(nullptr,TRUE,FALSE,Name(parent,serial,L"stop").c_str());
        wchar_t executable[MAX_PATH];GetModuleFileNameW(nullptr,executable,MAX_PATH);
        std::wstring command=L"\""+std::wstring(executable)+L"\" --producer "+std::to_wstring(parent)+L" "+
            std::to_wstring(serial)+L" "+std::to_wstring(marker)+L" "+std::to_wstring(exitKind);
        STARTUPINFOW startup{};startup.cb=sizeof(startup);
        return ready&&stop&&CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
            nullptr,nullptr,&startup,&process)&&WaitForSingleObject(ready,3000)==WAIT_OBJECT_0;
    }
    void Stop(){if(stop)SetEvent(stop);if(process.hProcess)WaitForSingleObject(process.hProcess,3000);}
    ~Child(){Stop();if(process.hThread)CloseHandle(process.hThread);if(process.hProcess)CloseHandle(process.hProcess);
        if(ready)CloseHandle(ready);if(stop)CloseHandle(stop);}
};
bool NameGone(){auto* probe=HandsIPC::OpenConsumer(GetCurrentProcessId());if(probe)UnmapViewOfFile(probe);return !probe;}
}
int main(int argc,char** argv){
    if(argc==6&&!std::strcmp(argv[1],"--producer"))
        return Producer(static_cast<DWORD>(std::strtoul(argv[2],nullptr,10)),static_cast<unsigned>(std::strtoul(argv[3],nullptr,10)),
            std::strtof(argv[4],nullptr),static_cast<unsigned>(std::strtoul(argv[5],nullptr,10)));
    if(argc!=1)return 2;
    NativeWeaponInput::Reader reader;Hands::TrackingFrame received;
    Child first,second,third,fourth;
    if(!first.Start(1,.25f,0)){std::puts("FAIL: first isolated writer");return 1;}
    Check(reader.Sample(received)&&received.hands[0].trigger==.75f&&received.hands[1].trigger==.25f,
          "actual weapon reader receives separate left and right trigger intent");
    first.Stop();Check(NameGone(),"stopped host removes its section name while weapon reader retains old view");
    if(!second.Start(2,.75f,1)){std::puts("FAIL: replacement writer");return 1;}
    received.tick=42;
    Check(!reader.Sample(received)&&received.tick==42,"shutdown rejects old section without exposing cached fire intent");
    Check(!reader.Sample(received),"reconnect backs off instead of repeatedly reopening every weapon update");
    Sleep(1010);
    Check(reader.Sample(received)&&received.head.position[0]==.75f&&received.hands[1].trigger==.75f,
          "weapon reader reconnects to replacement host's genuinely new section");
    auto* orphan=HandsIPC::OpenConsumer(GetCurrentProcessId());Check(orphan!=nullptr,"fixture retains replacement consumer view");
    second.Stop();Check(NameGone(),"abrupt host exit also removes its name despite retained views");
    if(!third.Start(3,.5f,2)){if(orphan)UnmapViewOfFile(orphan);std::puts("FAIL: third writer");return 1;}
    Sleep(110);
    Check(!reader.Sample(received),"expired cached trigger cannot survive abrupt producer loss");
    // Advance only the orphan's timestamp; the replacement continues publishing
    // genuine fresh frames. This exercises timeout without a five-second sleep.
    if(orphan){InterlockedExchange(&orphan->heartbeatTick,static_cast<LONG>(GetTickCount()-HandsIPC::ConsumerTimeoutMs-1));
        Check(!reader.Sample(received),"silent-host timeout detaches the orphaned weapon section");UnmapViewOfFile(orphan);}
    Sleep(1010);
    Check(reader.Sample(received)&&received.head.position[0]==.5f,
          "timeout recovery maps third host rather than staying on stale trigger memory");
    third.Stop();Check(NameGone(),"owner release without shutdown marker removes its original section");
    if(!fourth.Start(4,.9f,0)){std::puts("FAIL: fourth writer");return 1;}
    Check(!reader.Sample(received),"zero owner detaches a released channel even with a recent heartbeat");
    Sleep(1010);
    Check(reader.Sample(received)&&received.head.position[0]==.9f,
          "released-owner recovery resumes only fourth host's new intent");
    fourth.Stop();Check(!reader.Sample(received),"final shutdown immediately suppresses both trigger levels");
    std::printf("Native weapon input restart: %u checks, %u failures; no game/input.\n",checks,failures);
    return failures?1:0;
}

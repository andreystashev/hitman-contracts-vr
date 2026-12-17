// Private recorder integration producer. Uses the production ABI and its own
// process mapping only; never opens the game, sends input or changes settings.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "shared/ipc/vr_ipc.hpp"
#include "shared/ipc/recording_ipc.hpp"
#include <cstdio>
#include <cstdint>
#include <cstdlib>

namespace {
static_assert(sizeof(VRIPC::EyeFrame)==268435584,"Recorder EyeFrame wire size changed");
static_assert(sizeof(VRIPC::SharedFrames)==536871360,"Recorder mapping wire size changed");
static_assert(offsetof(VRIPC::EyeFrame,pixels)==96,"Recorder pixel offset changed");

void Publish(VRIPC::SharedFrames& shared,unsigned kind,unsigned width,unsigned height,
             unsigned char blue,unsigned char green,unsigned char red,std::uint64_t id){
    static std::size_t committed[2]{};unsigned side=0;
    for(auto& eye:shared.eyes){
        std::size_t bytes=0;
        if(!VRIPC::ImageBytes(width,height,width*4,bytes)||!VRIPC::CommitEyePixels(eye,bytes,committed[side++]))std::abort();
        if(!(eye.sequence&1))InterlockedIncrement(&eye.sequence);
        eye.metadata={};
        auto& meta=eye.metadata;
        meta.width=width;meta.height=height;meta.stride=width*4;
        meta.tick=GetTickCount();meta.frameId=id;meta.poseValid=kind;
        meta.headOrientation[3]=1;
        meta.fov[0]=1.25f;meta.fov[1]=.75f;meta.fov[2]=1;meta.fov[3]=1;
        for(std::size_t at=0;at<static_cast<std::size_t>(width)*height*4;at+=4){
            eye.pixels[at]=blue;eye.pixels[at+1]=green;eye.pixels[at+2]=red;eye.pixels[at+3]=255;
        }
        MemoryBarrier();InterlockedIncrement(&eye.sequence);
    }
}
bool Touch(const wchar_t* path){
    FILE* file=_wfopen(path,L"wb");
    if(!file)return false;
    std::fputs("ready",file);return std::fclose(file)==0;
}
struct Mirror {
    HANDLE mapping=nullptr;
    RecordingIPC::Shared* shared=nullptr;
    DWORD previous=0;
    std::uint64_t frameId=0;
    unsigned kind=VRIPC::kSceneFrame;
    bool nextMission=false,enabled=false,publish=true;
    ~Mirror(){if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);}
    void Tick(){
        if(!enabled)return;
        if(!shared){
            wchar_t name[100]{};RecordingIPC::MappingName(name,100,GetCurrentProcessId());
            mapping=OpenFileMappingW(FILE_MAP_READ|FILE_MAP_WRITE,FALSE,name);
            if(!mapping)return;
            shared=static_cast<RecordingIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(*shared)));
            if(!shared){CloseHandle(mapping);mapping=nullptr;return;}
        }
        RecordingIPC::Request request{};const DWORD now=GetTickCount();
        if(!RecordingIPC::Compatible(shared,GetCurrentProcessId())||
           !RecordingIPC::ReadRequest(shared,request)||!RecordingIPC::Valid(request,now)||
           !publish||!RecordingIPC::Due(now,previous,request.fps))return;
        auto& response=shared->response;
        if(!(response.sequence&1))InterlockedIncrement(&response.sequence);
        response.hostPid=GetCurrentProcessId();response.tick=now;response.error=0;
        response.sourceKind=kind;
        if(kind!=VRIPC::kSceneFrame){
            response.width=response.height=response.stride=0;
            response.frameId=response.submitId=0;
            MemoryBarrier();InterlockedIncrement(&response.sequence);previous=now;
            return;
        }
        response.width=request.width;response.height=request.height;
        response.stride=request.width*4;response.frameId=++frameId;response.submitId=frameId;
        // Like the production mirror, this is already a rectilinear 16:9
        // canvas; no native eye-tangent crop may be applied a second time.
        for(float& tangent:response.fov)tangent=0;
        for(std::size_t at=0;at<static_cast<std::size_t>(response.stride)*response.height;at+=4){
            shared->pixels[at]=220;shared->pixels[at+1]=nextMission?15:180;
            shared->pixels[at+2]=nextMission?220:15;shared->pixels[at+3]=255;
        }
        // This visible white rectangle exists only in the composited source.
        // Raw game-eye recording cannot reproduce it, even on the same frame.
        for(unsigned y=request.height*5/6;y<request.height*5/6+request.height*2/27;++y)
            for(unsigned x=request.width/24;x<request.width/24+request.width/8;++x){
                auto* pixel=shared->pixels+static_cast<std::size_t>(y)*response.stride+x*4;
                pixel[0]=pixel[1]=pixel[2]=pixel[3]=255;
            }
        MemoryBarrier();InterlockedIncrement(&response.sequence);previous=now;
    }
    void Wait(DWORD duration){
        const auto until=GetTickCount64()+duration;
        while(GetTickCount64()<until){Tick();Sleep(10);}
    }
    void Odd(){
        publish=false;
        if(shared&&!(shared->response.sequence&1))InterlockedIncrement(&shared->response.sequence);
    }
    void Invalid(){
        if(!shared)return;
        auto& response=shared->response;
        if(!(response.sequence&1))InterlockedIncrement(&response.sequence);
        response.width=RecordingIPC::MaximumWidth+1;
        response.tick=GetTickCount();MemoryBarrier();InterlockedIncrement(&response.sequence);
    }
};
}

int wmain(int argc,wchar_t** argv){
    if(argc!=3&&(argc!=4||std::wcscmp(argv[3],L"--mirror"))){
        std::fprintf(stderr,"Usage: recorder-ipc-fixture.exe READY_FILE GO_FILE [--mirror]\n");return 2;
    }
    Mirror mirror;mirror.enabled=argc==4;
    wchar_t name[100]{};VRIPC::MappingName(name,100,GetCurrentProcessId());
    HANDLE mapping=nullptr;VRIPC::SharedFrames* shared=nullptr;
    if(!VRIPC::CreateMapping(name,GetCurrentProcessId(),mapping,shared))return 3;
    shared->captureEnabled=1;shared->inputContext=VRIPC::kInputGame;
    if(!mirror.enabled)Publish(*shared,VRIPC::kSceneFrame,1600,1200,15,15,220,1);
    int result=0;
    if(!Touch(argv[1]))result=5;
    const auto deadline=GetTickCount64()+15000;
    while(!result&&GetFileAttributesW(argv[2])==INVALID_FILE_ATTRIBUTES){
        if(GetTickCount64()>deadline){result=6;break;}
        mirror.Tick();Sleep(10);
    }
    if(!result){
        mirror.Wait(600);mirror.kind=VRIPC::kUiFrame;
        shared->inputContext=VRIPC::kInputMenu;
        Publish(*shared,VRIPC::kUiFrame,800,600,15,220,15,2);mirror.Wait(600);
        Publish(*shared,VRIPC::kContextFrame,1024,768,220,15,15,3);mirror.Wait(600);
        mirror.kind=VRIPC::kScopeFrame;
        Publish(*shared,VRIPC::kScopeFrame,640,480,15,220,220,4);mirror.Wait(600);
        // F9/host shutdown and an unfinished native loading frame are not
        // process exit. The recorder must retain its timeline for >2 seconds.
        shared->shutdown=1;
        if(mirror.enabled){
            // GPU scenes can leave a third-person startup panel in the CPU slot.
            // Publish the scene mode before creating the stale CPU panel.
            mirror.kind=VRIPC::kSceneFrame;mirror.Wait(100);
            Publish(*shared,VRIPC::kUiFrame,1600,1200,15,15,220,5);
            mirror.publish=true;mirror.Wait(600);mirror.Odd();mirror.Wait(1100);
            mirror.Invalid();mirror.Wait(1200);
        }else{
            for(auto& eye:shared->eyes)InterlockedIncrement(&eye.sequence);
            mirror.Wait(2300);
        }
        shared->shutdown=0;shared->inputContext=VRIPC::kInputGame;
        if(!mirror.enabled)Publish(*shared,VRIPC::kSceneFrame,1600,1200,220,15,220,6);
        mirror.nextMission=true;mirror.publish=true;mirror.Wait(800);
        std::printf("Production Contracts ABI: header=%zu eye=%zu mapping=%zu; scene/menu/context/scope/load/resume published.\n",
                    offsetof(VRIPC::SharedFrames,eyes),sizeof(VRIPC::EyeFrame),sizeof(VRIPC::SharedFrames));
    }
    UnmapViewOfFile(shared);CloseHandle(mapping);return result;
}

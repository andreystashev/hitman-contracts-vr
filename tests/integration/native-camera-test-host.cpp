// Synthetic IPC producer/reader for native-camera smoke tests. This program
// never connects to a headset, injects input, or changes the game process.
// Copy it as ContractsVRHost.exe ONLY into a dedicated generated test package.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include "shared/ipc/vr_ipc.hpp"
#include "shared/ipc/hands_ipc.hpp"

static_assert(sizeof(void*)==8,"Build this test host for x64.");

namespace {
LONG Read(volatile LONG& value){return InterlockedCompareExchange(&value,0,0);}
struct Quat {float x=0,y=0,z=0,w=1;};
struct Vec3 {float x=0,y=0,z=0;};
Quat Multiply(Quat a,Quat b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
        a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
        a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
        a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
Vec3 Rotate(Quat q,Vec3 v) {
    const Quat r=Multiply(Multiply(q,{v.x,v.y,v.z,0}),{-q.x,-q.y,-q.z,q.w});
    return {r.x,r.y,r.z};
}
struct Command {
    float yaw=0,pitch=0,roll=0,x=0,y=1.7f,z=0;
    Quat Orientation() const {
        constexpr float halfRadians=3.14159265358979323846f/360.f;
        const float a=yaw*halfRadians,b=pitch*halfRadians,c=roll*halfRadians;
        return Multiply(Multiply({0,std::sin(a),0,std::cos(a)},
            {std::sin(b),0,0,std::cos(b)}),{0,0,std::sin(c),std::cos(c)});
    }
};
struct Captured {
    LONG sequence=0;
    VRIPC::EyeMetadata meta{};
    std::vector<std::uint8_t> pixels,scratch;
    std::uint64_t reads=0,rejected=0,scenes=0,ui=0,scopes=0;
};
struct State {
    DWORD gamePid=0,startTick=GetTickCount(),connectedTick=0;
    std::wstring folder;
    HANDLE game=nullptr,mapping=nullptr;
    VRIPC::SharedFrames* shared=nullptr;
    HandsIPC::SharedTracking* hands=nullptr;
    // Presence at startup enables hands. Empty/invalid contents use the last
    // valid poses; six numbers are absolute Lxyz Rxyz in tracking metres.
    Vec3 handPositions[2]{{-.22f,1.35f,-.45f},{.22f,1.35f,-.45f}};
    Vec3 handAngles[2]{}; // optional yaw/pitch/roll degrees after six position values
    float handTriggers[2]{}; // optional final left/right trigger values
    float handGrips[2]{}; // optional values16/17 for native interaction fixtures
    float rightButtons=0; // optional value18: raw LibOVR right-hand button mask
    float rightStickX=0; // optional 15th value marks deliberate manual turning
    std::uint64_t handsPublished=0,handCommandUpdates=0;
    bool handsRequested=false;
    Captured eyes[2];
    std::uint64_t pairs=0,bmpPairs=0,panelSaves=0,panelSavedId=0,writeFailures=0,commandUpdates=0,recenters=0;
    unsigned panelSavedKind=0;
    std::uint64_t pairedIds[2]{},savedIds[2]{};
    DWORD lastSave=0,lastPanelSave=0;
    Command command{};
    Quat originInverse{},publishedOrientation{};
    Vec3 originXZ{},publishedPosition{0,1.7f,0};
    bool connected=false;
    int error=0;
    ~State() {
        if(hands) {
            HandsIPC::PublishFrame(hands,{});
            InterlockedExchange(&hands->connected,0);
            InterlockedExchange(&hands->shutdown,1);
            InterlockedExchange(&hands->heartbeatTick,0);
            InterlockedCompareExchange(&hands->hostPid,0,static_cast<LONG>(GetCurrentProcessId()));
            UnmapViewOfFile(hands);
        }
        if(connected&&shared) {
            InterlockedExchange(&shared->trackingTick,0);
            InterlockedExchange(&shared->hostReady,0);
            InterlockedExchange(&shared->hostVisible,0);
            InterlockedExchange(&shared->hostHmdPresent,0);
            InterlockedExchange(&shared->captureEnabled,0);
        }
        if(shared)UnmapViewOfFile(shared);
        if(mapping)CloseHandle(mapping);
        if(game)CloseHandle(game);
    }
    bool Open() {
        game=OpenProcess(SYNCHRONIZE,FALSE,gamePid);
        if(!game){error=static_cast<int>(GetLastError());return false;}
        wchar_t name[100];VRIPC::MappingName(name,100,gamePid);
        const DWORD deadline=GetTickCount()+15000;
        do {
            mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
            if(mapping)break;
            if(WaitForSingleObject(game,0)!=WAIT_TIMEOUT)break;
            Sleep(20);
        }while(static_cast<LONG>(deadline-GetTickCount())>0);
        if(!mapping){error=static_cast<int>(GetLastError());return false;}
        shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapping,
            FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
        if(!shared){error=static_cast<int>(GetLastError());return false;}
        if(shared->magic!=VRIPC::kMagic||shared->version!=VRIPC::kVersion||
           shared->bytes!=sizeof(VRIPC::SharedFrames)||shared->gamePid!=gamePid) {
            error=-92001;return false;
        }
        // A live real host must not share this mapping with the test producer.
        if(Read(shared->hostReady)&&GetTickCount()-static_cast<DWORD>(Read(shared->hostHeartbeatTick))<3000) {
            error=-92002;return false;
        }
        const DWORD handsFile=GetFileAttributesW((folder+L"test-hands.txt").c_str());
        handsRequested=handsFile!=INVALID_FILE_ATTRIBUTES&&(handsFile&FILE_ATTRIBUTE_DIRECTORY)==0;
        if(handsRequested) {
            hands=HandsIPC::CreateProducer(gamePid);
            if(!hands){error=-92003;return false;}
            if(!HandsIPC::Compatible(*hands,gamePid)){error=-92004;return false;}
            InterlockedExchange(&hands->shutdown,0);
            InterlockedExchange(&hands->connected,0);
            InterlockedExchange(&hands->error,0);
            hands->errorText[0]='\0';
            ReadHandsCommand();
        }
        connected=true;connectedTick=GetTickCount();
        InterlockedExchange(&shared->hostReady,0);
        InterlockedExchange(&shared->hostError,0);
        InterlockedExchange(&shared->hostSubmittedFrames,0);
        InterlockedExchange(&shared->trackingTick,0);
        InterlockedExchange(&shared->trackingSequence,0);
        // Keep existing recenter requests: the first loop acknowledges them.
        for(unsigned e=0;e<2;++e) {
            shared->eyeOffset[e][0]=e?.032f:-.032f;
            shared->eyeOffset[e][1]=shared->eyeOffset[e][2]=0;
            for(float& tangent:shared->eyeFov[e])tangent=1.f;
            shared->recommendedWidth[e]=shared->recommendedHeight[e]=1200;
        }
        // Optional real-runtime FOV fixture: L(left,right,up,down), then R.
        // Symmetric synthetic optics previously concealed an off-axis HUD bug.
        if(FILE* fovFile=_wfopen((folder+L"test-fov.txt").c_str(),L"r")){
            float fov[8]{};
            const int count=std::fscanf(fovFile,"%f %f %f %f %f %f %f %f",&fov[0],&fov[1],&fov[2],&fov[3],&fov[4],&fov[5],&fov[6],&fov[7]);
            std::fclose(fovFile);
            bool valid=count==8;for(float value:fov)valid=valid&&std::isfinite(value)&&value>.1f&&value<5.f;
            if(valid)for(unsigned e=0;e<2;++e)for(unsigned axis=0;axis<4;++axis)shared->eyeFov[e][axis]=fov[e*4+axis];
        }
        PublishTracking();
        InterlockedExchange(&shared->captureEnabled,1);
        InterlockedExchange(&shared->hostVisible,1);
        InterlockedExchange(&shared->hostHmdPresent,1);
        InterlockedExchange(&shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
        MemoryBarrier();InterlockedExchange(&shared->hostReady,1);
        return true;
    }
    void ReadCommand() {
        FILE* file=_wfopen((folder+L"test-head-pose.txt").c_str(),L"rb");
        if(!file)return;
        Command next{};
        const int count=std::fscanf(file,"%f %f %f %f %f %f",
            &next.yaw,&next.pitch,&next.roll,&next.x,&next.y,&next.z);
        std::fclose(file);
        const float values[]={next.yaw,next.pitch,next.roll,next.x,next.y,next.z};
        if(count!=6)return;
        for(unsigned i=0;i<6;++i)
            if(!std::isfinite(values[i])||std::fabs(values[i])>(i<3?36000.f:100.f))return;
        if(std::memcmp(&command,&next,sizeof(next))!=0){command=next;++commandUpdates;}
    }
    void ReadHandsCommand() {
        if(!handsRequested)return;
        FILE* file=_wfopen((folder+L"test-hands.txt").c_str(),L"rb");
        if(!file)return;
        Vec3 next[2],angles[2]{};float triggers[2]{},stick=0,grips[2]{},buttons=0;
        const int count=std::fscanf(file,"%f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f",
            &next[0].x,&next[0].y,&next[0].z,&next[1].x,&next[1].y,&next[1].z,
            &angles[0].x,&angles[0].y,&angles[0].z,&angles[1].x,&angles[1].y,&angles[1].z,&triggers[0],&triggers[1],&stick,&grips[0],&grips[1],&buttons);
        std::fclose(file);
        if(count!=6&&count!=12&&count!=14&&count!=15&&count!=17&&count!=18)return;
        for(const auto& point:next)
            for(float value:{point.x,point.y,point.z})
                if(!std::isfinite(value)||std::fabs(value)>100.f)return;
        for(const auto& angle:angles)
            for(float value:{angle.x,angle.y,angle.z})
                if(!std::isfinite(value)||std::fabs(value)>36000.f)return;
        for(float value:triggers)if(!std::isfinite(value)||value<0.f||value>1.f)return;
        for(float value:grips)if(!std::isfinite(value)||value<0.f||value>1.f)return;
        if(!std::isfinite(stick)||stick< -1.f||stick>1.f)return;
        if(!std::isfinite(buttons)||buttons<0.f||buttons>15.f||std::floor(buttons)!=buttons)return;
        if(std::memcmp(handPositions,next,sizeof(next))!=0||std::memcmp(handAngles,angles,sizeof(angles))!=0||
           std::memcmp(handTriggers,triggers,sizeof(triggers))!=0||std::memcmp(handGrips,grips,sizeof(grips))!=0||rightStickX!=stick||rightButtons!=buttons) {
            std::memcpy(handPositions,next,sizeof(next));std::memcpy(handAngles,angles,sizeof(angles));
            std::memcpy(handTriggers,triggers,sizeof(triggers));rightStickX=stick;++handCommandUpdates;
            std::memcpy(handGrips,grips,sizeof(grips));
            rightButtons=buttons;
        }
    }
    void PublishHands(DWORD now) {
        if(!hands)return;
        Hands::TrackingFrame frame;
        frame.present=frame.mounted=true;frame.tick=now;
        const auto pose=[&](Hands::Pose& out,Quat orientation,Vec3 position) {
            const float q[]{orientation.x,orientation.y,orientation.z,orientation.w};
            Hands::RotationFromQuat(q,out.rotation);
            out.position[0]=position.x;out.position[1]=position.y;out.position[2]=position.z;
            out.tick=now;out.sensorTime=GetTickCount64()*.001;
            out.orientationValid=out.positionValid=true;
        };
        pose(frame.head,publishedOrientation,publishedPosition);
        for(unsigned side=0;side<2;++side) {
            const auto& point=handPositions[side];
            const Vec3 position=Rotate(originInverse,{point.x-originXZ.x,point.y,point.z-originXZ.z});
            Command rotation;rotation.yaw=handAngles[side].x;rotation.pitch=handAngles[side].y;rotation.roll=handAngles[side].z;
            pose(frame.hands[side].pose,Multiply(originInverse,rotation.Orientation()),position);
            frame.hands[side].trigger=handTriggers[side];
            frame.hands[side].grip=handGrips[side];
            frame.hands[side].stick[0]=side==Hands::Right?rightStickX:0.f;
            if(GetFileAttributesW((folder+L"test-hands-invalid.txt").c_str())!=INVALID_FILE_ATTRIBUTES)
                frame.hands[side].pose.orientationValid=frame.hands[side].pose.positionValid=false;
            frame.hands[side].inputValid=true;
            frame.hands[side].buttons=side==Hands::Right?static_cast<std::uint32_t>(rightButtons):0;
        }
        const LONG consumer=Read(hands->consumerHeartbeatTick);
        const bool alive=consumer!=0&&now-static_cast<DWORD>(consumer)<=HandsIPC::ConsumerTimeoutMs;
        InterlockedExchange(&hands->connected,alive?1:0);
        HandsIPC::PublishFrame(hands,frame);++handsPublished;
    }
    void PublishTracking() {
        if(Read(shared->recenterRequest)) {
            // Floor-level recenter: remove current yaw and horizontal offset,
            // preserving the absolute standing height and current pitch/roll.
            InterlockedExchange(&shared->trackingTick,0);
            const float angle=-command.yaw*3.14159265358979323846f/360.f;
            originInverse={0,std::sin(angle),0,std::cos(angle)};
            originXZ={command.x,0,command.z};
            InterlockedExchange(&shared->recenterRequest,0);
            InterlockedIncrement(&shared->recenterAck);++recenters;
        }
        publishedOrientation=Multiply(originInverse,command.Orientation());
        publishedPosition=Rotate(originInverse,{command.x-originXZ.x,command.y,command.z-originXZ.z});
        InterlockedIncrement(&shared->trackingSequence);
        const float q[]={publishedOrientation.x,publishedOrientation.y,publishedOrientation.z,publishedOrientation.w};
        const float p[]={publishedPosition.x,publishedPosition.y,publishedPosition.z};
        std::memcpy(shared->trackingOrientation,q,sizeof(q));
        std::memcpy(shared->trackingPosition,p,sizeof(p));
        MemoryBarrier();
        const DWORD now=GetTickCount();
        InterlockedExchange(&shared->trackingTick,static_cast<LONG>(now));
        InterlockedIncrement(&shared->trackingSequence);
        PublishHands(now);
    }
};

bool Valid(const VRIPC::EyeMetadata& m) {
    if(m.width<16||m.height<16||m.width>VRIPC::kMaxWidth||m.height>VRIPC::kMaxHeight||
        m.stride!=m.width*4||!m.frameId)return false;
    if(m.poseValid==VRIPC::kUiFrame||m.poseValid==VRIPC::kContextFrame||m.poseValid==VRIPC::kScopeFrame)return true;
    if(m.poseValid!=VRIPC::kSceneFrame)return false;
    double squared=0;
    for(float n:m.headOrientation){if(!std::isfinite(n))return false;squared+=double(n)*n;}
    if(squared<.9||squared>1.1)return false;
    for(float n:m.headPosition)if(!std::isfinite(n))return false;
    for(float n:m.fov)if(!std::isfinite(n)||n<=.01f||n>10.f)return false;
    return true;
}
bool ReadEye(const VRIPC::EyeFrame& shared,Captured& eye,DWORD minimumTick) {
    auto* seq=const_cast<volatile LONG*>(&shared.sequence);
    const LONG before=Read(*seq);
    if(!before||(before&1)||before==eye.sequence)return false;
    VRIPC::EyeMetadata meta{};std::memcpy(&meta,&shared.metadata,sizeof(meta));
    if(!Valid(meta)||static_cast<LONG>(meta.tick-minimumTick)<0){++eye.rejected;return false;}
    const std::size_t bytes=static_cast<std::size_t>(meta.stride)*meta.height;
    eye.scratch.resize(bytes);std::memcpy(eye.scratch.data(),shared.pixels,bytes);
    MemoryBarrier();
    if(Read(*seq)!=before){++eye.rejected;return false;}
    eye.pixels.swap(eye.scratch);eye.sequence=before;eye.meta=meta;++eye.reads;
    if(meta.poseValid==VRIPC::kSceneFrame)++eye.scenes;else ++eye.ui;
    if(meta.poseValid==VRIPC::kScopeFrame)++eye.scopes;
    return true;
}
bool PairAvailable(const State& state,DWORD now) {
    const auto& a=state.eyes[0].meta;const auto& b=state.eyes[1].meta;
    const DWORD gap=static_cast<LONG>(a.tick-b.tick)>=0?a.tick-b.tick:b.tick-a.tick;
    if(a.poseValid!=VRIPC::kSceneFrame||b.poseValid!=VRIPC::kSceneFrame||
        a.width!=b.width||a.height!=b.height||now-a.tick>1000||now-b.tick>1000||
        (a.frameId&1)!=0||(b.frameId&1)!=1||a.frameId/2!=b.frameId/2||gap>100||
        a.frameId==state.pairedIds[0]||b.frameId==state.pairedIds[1])return false;
    // Native scene IDs encode pair*2+eye. Also verify the head pose is shared
    // across both eye images instead of accepting a pair with torn metadata.
    double dot=0;
    for(unsigned i=0;i<4;++i)dot+=double(a.headOrientation[i])*b.headOrientation[i];
    if(std::fabs(dot)<.99999)return false;
    for(unsigned i=0;i<3;++i)if(std::fabs(a.headPosition[i]-b.headPosition[i])>.0001f)return false;
    return true;
}
bool SaveBmp(const std::wstring& path,const Captured& eye) {
    static_assert(sizeof(BITMAPFILEHEADER)==14,"Unexpected BMP file header.");
    BITMAPFILEHEADER file{};BITMAPINFOHEADER info{};
    const auto bytes=static_cast<DWORD>(eye.pixels.size());
    file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(info);file.bfSize=file.bfOffBits+bytes;
    info.biSize=sizeof(info);info.biWidth=static_cast<LONG>(eye.meta.width);
    info.biHeight=-static_cast<LONG>(eye.meta.height); // incoming BGRA is top-down
    info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;info.biSizeImage=bytes;
    const auto temporary=path+L".tmp";
    FILE* out=_wfopen(temporary.c_str(),L"wb");if(!out)return false;
    bool ok=std::fwrite(&file,1,sizeof(file),out)==sizeof(file)&&
        std::fwrite(&info,1,sizeof(info),out)==sizeof(info)&&
        std::fwrite(eye.pixels.data(),1,bytes,out)==bytes;
    if(std::fclose(out)!=0)ok=false;
    return ok&&MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)!=0;
}
void WriteEye(FILE* file,const Captured& eye,std::uint64_t savedId) {
    const auto& m=eye.meta;
    std::fprintf(file,"{\"sequence\":%ld,\"reads\":%llu,\"rejectedReads\":%llu,"
        "\"sceneFrames\":%llu,\"otherFrames\":%llu,\"scopeFrames\":%llu,\"frameId\":%llu,\"savedFrameId\":%llu,"
        "\"width\":%u,\"height\":%u,\"tick\":%u,\"poseValid\":%u,"
        "\"headOrientation\":[%.7g,%.7g,%.7g,%.7g],\"headPosition\":[%.7g,%.7g,%.7g],"
        "\"fov\":[%.7g,%.7g,%.7g,%.7g]}",eye.sequence,eye.reads,eye.rejected,
        eye.scenes,eye.ui,eye.scopes,m.frameId,savedId,m.width,m.height,m.tick,m.poseValid,
        m.headOrientation[0],m.headOrientation[1],m.headOrientation[2],m.headOrientation[3],
        m.headPosition[0],m.headPosition[1],m.headPosition[2],m.fov[0],m.fov[1],m.fov[2],m.fov[3]);
}
void WriteStatus(const State& s,const char* phase) {
    const auto final=s.folder+L"test-host-status.json",temporary=final+L".tmp";
    FILE* out=_wfopen(temporary.c_str(),L"wb");if(!out)return;
    const auto& c=s.command;const auto& q=s.publishedOrientation;const auto& p=s.publishedPosition;
    std::fprintf(out,"{\n\"syntheticTestHost\":true,\"realHeadsetConnected\":false,"
        "\"ipcVersion\":%u,\"ipcBytes\":%zu,\"gamePid\":%lu,\"hostPid\":%lu,"
        "\"phase\":\"%s\",\"error\":%d,\"elapsedMs\":%lu,\"connected\":%s,"
        "\"scenePairsObserved\":%llu,\"bmpPairsSaved\":%llu,\"panelBmpsSaved\":%llu,"
        "\"panelSavedFrameId\":%llu,\"panelSavedKind\":%u,\"bmpWriteFailures\":%llu,"
        "\"commandUpdates\":%llu,\"recenters\":%llu,\"inputContext\":%ld,"
        "\"command\":[%.7g,%.7g,%.7g,%.7g,%.7g,%.7g],"
        "\"publishedOrientation\":[%.7g,%.7g,%.7g,%.7g],\"publishedPosition\":[%.7g,%.7g,%.7g],"
        "\"handsEnabled\":%s,\"handsConnected\":%s,\"handsPublished\":%llu,\"handCommandUpdates\":%llu,"
        "\"handPositions\":[[%.7g,%.7g,%.7g],[%.7g,%.7g,%.7g]],\"rightStickX\":%.7g,\"left\":",
        VRIPC::kVersion,sizeof(VRIPC::SharedFrames),s.gamePid,GetCurrentProcessId(),
        phase,s.error,GetTickCount()-s.startTick,s.connected?"true":"false",s.pairs,s.bmpPairs,
        s.panelSaves,s.panelSavedId,s.panelSavedKind,s.writeFailures,s.commandUpdates,s.recenters,s.connected?Read(s.shared->inputContext):0,
        c.yaw,c.pitch,c.roll,c.x,c.y,c.z,q.x,q.y,q.z,q.w,p.x,p.y,p.z,
        s.handsRequested?"true":"false",s.hands&&Read(s.hands->connected)?"true":"false",
        s.handsPublished,s.handCommandUpdates,
        s.handPositions[0].x,s.handPositions[0].y,s.handPositions[0].z,
        s.handPositions[1].x,s.handPositions[1].y,s.handPositions[1].z,s.rightStickX);
    WriteEye(out,s.eyes[0],s.savedIds[0]);std::fprintf(out,",\n\"right\":");
    WriteEye(out,s.eyes[1],s.savedIds[1]);std::fprintf(out,"\n}\n");
    if(std::fclose(out)==0)MoveFileExW(temporary.c_str(),final.c_str(),MOVEFILE_REPLACE_EXISTING);
}
}

int wmain(int argc,wchar_t** argv) {
    State state;unsigned seconds=1800;
    for(int i=1;i<argc;++i) {
        if(std::wcscmp(argv[i],L"--pid")==0&&i+1<argc)state.gamePid=std::wcstoul(argv[++i],nullptr,10);
        else if(std::wcscmp(argv[i],L"--seconds")==0&&i+1<argc)seconds=std::wcstoul(argv[++i],nullptr,10);
        else {std::fwprintf(stderr,L"Usage: NativeCameraTestHost.exe --pid PID [--seconds 1800]\n");return 2;}
    }
    if(!state.gamePid||seconds<1||seconds>3600){std::fwprintf(stderr,L"Invalid PID or duration.\n");return 2;}
    wchar_t executable[32768]{};
    const DWORD length=GetModuleFileNameW(nullptr,executable,static_cast<DWORD>(std::size(executable)));
    if(!length||length>=std::size(executable)){std::fwprintf(stderr,L"Cannot resolve test package path.\n");return 3;}
    state.folder.assign(executable,length);
    state.folder.resize(state.folder.find_last_of(L"\\/")+1);
    state.ReadCommand();WriteStatus(state,"connecting");
    if(!state.Open()) {
        WriteStatus(state,"connection_error");
        std::fwprintf(stderr,L"Synthetic test host cannot connect; error %d.\n",state.error);return 4;
    }
    WriteStatus(state,"running");
    DWORD lastCommand=0,lastStatus=0;
    const char* phase="time_limit";
    while(GetTickCount()-state.startTick<seconds*1000u) {
        const DWORD now=GetTickCount();
        if(WaitForSingleObject(state.game,0)!=WAIT_TIMEOUT){phase="game_exited";break;}
        if(Read(state.shared->shutdown)){phase="shutdown_requested";break;}
        if(!Read(state.shared->captureEnabled)){phase="capture_disabled";break;}
        if(!lastCommand||now-lastCommand>=50){state.ReadCommand();state.ReadHandsCommand();lastCommand=now;}
        state.PublishTracking();
        InterlockedExchange(&state.shared->hostHeartbeatTick,static_cast<LONG>(now));
        ReadEye(state.shared->eyes[0],state.eyes[0],state.connectedTick);
        ReadEye(state.shared->eyes[1],state.eyes[1],state.connectedTick);
        if(!state.lastPanelSave||now-state.lastPanelSave>=750) {
            const Captured* panel=nullptr;
            for(const auto& candidate:state.eyes) {
                const auto& m=candidate.meta;
                if((m.poseValid==VRIPC::kUiFrame||m.poseValid==VRIPC::kContextFrame||m.poseValid==VRIPC::kScopeFrame)&&
                    now-m.tick<=1000&&m.frameId!=state.panelSavedId&&
                    (!panel||m.frameId>panel->meta.frameId))panel=&candidate;
            }
            if(panel) {
                if(SaveBmp(state.folder+L"test-panel-latest.bmp",*panel)) {
                    ++state.panelSaves;state.panelSavedId=panel->meta.frameId;state.panelSavedKind=panel->meta.poseValid;
                } else ++state.writeFailures;
                state.lastPanelSave=now;
                state.PublishTracking();
                InterlockedExchange(&state.shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
            }
        }
        if(PairAvailable(state,now)) {
            ++state.pairs;
            for(unsigned e=0;e<2;++e)state.pairedIds[e]=state.eyes[e].meta.frameId;
            InterlockedExchange(&state.shared->hostSubmittedFrames,static_cast<LONG>(state.pairs));
            if(!state.lastSave||now-state.lastSave>=750) {
                const bool left=SaveBmp(state.folder+L"test-left-latest.bmp",state.eyes[0]);
                // Keep the tracking heartbeat fresh even on a slow output disk.
                state.PublishTracking();InterlockedExchange(&state.shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
                const bool right=SaveBmp(state.folder+L"test-right-latest.bmp",state.eyes[1]);
                if(left)state.savedIds[0]=state.eyes[0].meta.frameId;
                if(right)state.savedIds[1]=state.eyes[1].meta.frameId;
                if(left&&right)++state.bmpPairs;else ++state.writeFailures;
                state.lastSave=now;
            }
        }
        if(!lastStatus||now-lastStatus>=500){WriteStatus(state,"running");lastStatus=now;}
        Sleep(5);
    }
    WriteStatus(state,phase);
    return state.error?5:0;
}

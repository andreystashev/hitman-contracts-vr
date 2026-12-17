// Actual host gates plus successful D3D11 WARP upload/commit/readback. Only
// private textures and anonymous mappings; no game, runtime, window or input.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
UINT WINAPI WristFixtureSendInput(UINT,LPINPUT,int);
#define SendInput WristFixtureSendInput
#define wmain ContractsHostUnusedEntry
#include "host/contracts_vr_host.cpp"
#undef wmain
#undef SendInput
#include <cstdlib>
namespace {
unsigned checks=0,createCalls=0,inputCalls=0;
void Check(bool value,const char* label){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
ovrResult Failure(ovrSession,IUnknown*,const ovrTextureSwapChainDesc*,ovrTextureSwapChain*){++createCalls;return ovrError_RuntimeException;}
void WireCompatibility(){
    for(unsigned kind=0;kind<6;++kind){
        HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(NativeUIIPC::Shared),nullptr);
        Check(mapping!=nullptr,"fixture allocates only its own anonymous UI mapping");
        auto* observer=static_cast<NativeUIIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(NativeUIIPC::Shared)));
        auto* host=static_cast<NativeUIIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(NativeUIIPC::Shared)));
        Check(observer&&host,"fixture maps its private UI object twice");
        *observer=NativeUIIPC::Shared{};observer->gamePid=47;observer->hostPid=123;observer->hostTick=456;
        if(kind==0)observer->version=1;
        if(kind==1)observer->version=2;
        if(kind==2)observer->magic=0;
        if(kind==3)observer->bytes=84;
        if(kind==4)observer->gamePid=48;
        Source source;source.pid=47;source.uiMapping=mapping;source.ui=host;
        source.ReadUI(1000);
        if(kind<5)Check(!source.ui&&!source.uiMapping&&observer->hostPid==123&&observer->hostTick==456,"old/incompatible UI mapping is closed before any heartbeat or command writes");
        else{
            Check(source.ui==host&&observer->hostPid==static_cast<LONG>(GetCurrentProcessId())&&observer->hostTick==1000,"matching UI header permits producer heartbeat");
            UnmapViewOfFile(host);CloseHandle(mapping);source.ui=nullptr;source.uiMapping=nullptr;
        }
        UnmapViewOfFile(observer);
    }
}
void NavigationRouting(){
    NativeUIIPC::Shared wire;wire.gamePid=47;wire.frame.tick=1000;wire.frame.enabled=wire.frame.gameplay=1;
    Source source;source.pid=47;source.ui=&wire;source.uiFrame=wire.frame;
    Check(source.ActionStep(1,1000)&&wire.command==static_cast<LONG>(NativeUIIPC::Command::ActionNext),"actual host routes next action step through native UI command instead of W/S");
    Check(!source.ActionStep(-1,1001)&&wire.command==static_cast<LONG>(NativeUIIPC::Command::ActionNext),"pending intent is not overwritten by another navigation poll");
    wire.command=0;source.uiFrame.gameplay=0;
    Check(!source.ActionStep(1,1002)&&!wire.command,"menu context cannot emit world action steps");
    source.uiFrame.briefing=1;
    Check(source.BriefingNavigate(-2,false,1003)&&wire.command==static_cast<LONG>(NativeUIIPC::Command::BriefingUp),"actual host routes Briefing up to its native widget command");
    wire.command=0;
    Check(source.BriefingNavigate(0,true,1004)&&wire.command==static_cast<LONG>(NativeUIIPC::Command::BriefingSelect),"Briefing confirmation uses native selection rather than a global Enter click");
    wire.command=0;source.uiFrame.tick=1;
    Check(!source.BriefingNavigate(1,false,1004)&&!wire.command,"expired native UI state cannot emit navigation commands");
    source.ui=nullptr;
}
void MenuCommandQueue(){
    using C=NativeUIIPC::Command;
    NativeUIIPC::Shared wire;wire.gamePid=47;wire.frame.tick=1000;wire.frame.enabled=1;wire.frame.menuRoot=0x12345678;
    // Deliberately neither gameplay nor briefing: the real main menu must
    // use its active native window rather than fail the old Briefing gate.
    Source source;source.pid=47;source.ui=&wire;source.uiFrame=wire.frame;
    Check(source.MenuNavigate(2,false,false,0,1000)&&wire.command==static_cast<LONG>(C::MenuDown),
        "main/no-Briefing menu receives actual native menu navigation");
    wire.command=static_cast<LONG>(C::MenuDown);wire.commandTick=999;
    Check(source.MenuNavigate(0,false,true,0,1001)&&source.pendingMenuCommand==C::MenuBack&&wire.commandTick==999,
        "single Back edge queues behind a busy game-thread mailbox without overwriting its prior intent");
    source.MenuNavigate(-2,false,false,0,1002);source.MenuNavigate(0,true,false,0,1003);
    Check(source.pendingMenuCommand==C::MenuBack&&source.pendingMenuTick==1001,
        "direction repeats and Confirm cannot demote queued Back or refresh its age");
    wire.command=0;source.PumpMenuCommand(1004);
    Check(wire.command==static_cast<LONG>(C::MenuBack)&&wire.commandTick==1004&&source.pendingMenuCommand==C::None,
        "queued single Back reaches native window as soon as mailbox becomes free");
    wire.command=0;source.PumpMenuCommand(1005);
    Check(!wire.command,"consumed single Back cannot be replayed by another host poll");
    wire.command=static_cast<LONG>(C::MenuDown);
    source.MenuNavigate(2,false,false,0,1010);
    source.MenuNavigate(0,true,false,0,1011);
    source.MenuNavigate(-2,false,false,0,1012);
    Check(source.pendingMenuCommand==C::MenuConfirm&&source.pendingMenuTick==1011,
        "Confirm replaces a queued focus step and survives later lower-priority steps");
    source.MenuNavigate(0,true,true,1,1013);
    Check(source.pendingMenuCommand==C::MenuBack,"Back takes priority over simultaneous Confirm/tab and previously queued Confirm");
    source.CancelMenuCommands();
    Check(source.pendingMenuCommand==C::None&&!source.pendingMenuTick&&wire.command==static_cast<LONG>(C::MenuDown),
        "cancel clears only host-owned pending intent and preserves the already posted native command");
    const struct{int step,tab;C command;} routes[]={
        {-2,0,C::MenuUp},{2,0,C::MenuDown},{-1,0,C::MenuLeft},{1,0,C::MenuRight},
        {0,-1,C::MenuTabPrevious},{0,1,C::MenuTabNext}};
    for(const auto& route:routes){wire.command=0;
        Check(source.MenuNavigate(route.step,false,false,route.tab,1020)&&wire.command==static_cast<LONG>(route.command),
            "actual menu router preserves native direction/tab command codes");}
    wire.command=0;Check(!source.MenuNavigate(0,false,false,0,1021)&&!wire.command,"neutral menu state cannot invent an event");
    wire.command=static_cast<LONG>(C::MenuDown);source.MenuNavigate(0,false,true,0,1030);
    source.uiFrame.tick=1301;source.PumpMenuCommand(1301);
    Check(source.pendingMenuCommand==C::None&&wire.command==static_cast<LONG>(C::MenuDown),
        "expired queued event is dropped even when current native UI heartbeat is fresh");
    source.uiFrame.tick=1400;source.MenuNavigate(0,false,true,0,1400);source.uiFrame.tick=1;source.PumpMenuCommand(1401);
    Check(source.pendingMenuCommand==C::None&&!source.MenuNavigate(2,false,false,0,1401),
        "stale native UI cancels pending Back and rejects new menu navigation");
    source.uiFrame.tick=1500;source.MenuNavigate(0,false,true,0,1500);wire.version=1;source.PumpMenuCommand(1501);
    Check(source.pendingMenuCommand==C::None,"changed/incompatible wire header revokes pending native menu intent");
    wire.version=NativeUIIPC::Version;wire.command=0;source.uiFrame.tick=1600;source.uiFrame.menuRoot=0x12345678;
    source.MenuNavigate(0,true,false,0,1600);
    Check(wire.command==static_cast<LONG>(C::MenuConfirm)&&static_cast<std::uint32_t>(wire.commandRoot)==0x12345678,
        "native confirmation carries the exact native window that the controller selected");
    wire.command=static_cast<LONG>(C::MenuDown);source.MenuNavigate(0,true,false,0,1601);source.uiFrame.menuRoot=0x23456789;
    wire.command=0;source.PumpMenuCommand(1602);
    Check(source.pendingMenuCommand==C::None&&!wire.command,"queued Confirm cannot select Back in a different newly opened native window");
    source.ui=nullptr;
}
ovrResult InspectOpaqueSubmit(ovrSession,long long,const ovrViewScaleDesc* scale,const ovrLayerHeader* const* layers,unsigned count){
    Check(count==1&&layers[0]->Type==ovrLayerType_EyeFov&&(layers[0]->Flags&ovrLayerFlag_HeadLocked),
        "scope/keyhole submits one full-eye headlocked layer, without finite or world-space quads");
    const auto* eye=reinterpret_cast<const ovrLayerEyeFov*>(layers[0]);
    Check(eye->ColorTexture[0]&&eye->ColorTexture[0]==eye->ColorTexture[1],"both eyes show the exact same native mono source");
    Check(eye->RenderPose[0].Orientation.w==1&&eye->RenderPose[1].Orientation.w==1&&
        !eye->RenderPose[0].Position.x&&!eye->RenderPose[1].Position.x&&!scale->HmdToEyeOffset[0].x&&!scale->HmdToEyeOffset[1].x,
        "opaque optical view has no scene reprojection pose or binocular image separation");
    return ovrSuccess;
}
void OpaqueNativeViews(){
    VRIPC::EyeMetadata metadata{};metadata.width=16;metadata.height=16;metadata.stride=64;metadata.frameId=1;metadata.poseValid=VRIPC::kScopeFrame;
    Check(ValidMetadata(metadata,false)&&!ValidMetadata(metadata,true),"scope kind3 accepts fresh mono metadata without inventing scene tracking");
    std::vector<unsigned char> pixels(8*4*4,0);for(unsigned n=0;n<32;++n){pixels[n*4]=20;pixels[n*4+1]=40;pixels[n*4+2]=80;}
    std::vector<std::uint32_t> output;
    Check(OpaqueMono::Compose(pixels.data(),8,4,32,1.f,output)&&output.size()==32,"full-eye source compositor preserves native aspect");
    bool opaque=true;for(auto pixel:output)opaque&=(pixel>>24)==255;
    Check(opaque&&output[0]==0xff000000&&output[31]==0xff000000&&output[8]==0xff502814,
        "top/bottom margins are black and even alpha0 native texels are opaque");
    Check(!OpaqueMono::Compose(pixels.data(),8,4,31,1.f,output),"short source rows reject before composition");
    Renderer renderer;renderer.chains[0]=reinterpret_cast<ovrTextureSwapChain>(std::uintptr_t(47));renderer.width=640;renderer.height=480;
    renderer.hmd.DefaultEyeFov[0]={1.f,1.2f,1.1f,.9f};renderer.hmd.DefaultEyeFov[1]={1.f,1.2f,.9f,1.1f};
    renderer.wristVisible=true;renderer.ammoPanel[0].visible=true;renderer.ammoPanel[1].visible=true;
    renderer.eyeDescription[0].HmdToEyeOffset.x=-.032f;renderer.eyeDescription[1].HmdToEyeOffset.x=.032f;
    Check(renderer.ConfigureOpaqueMono()&&!renderer.wristVisible&&renderer.layer.Fov[0].LeftTan==renderer.layer.Fov[1].RightTan&&
        renderer.layer.Fov[0].UpTan==renderer.layer.Fov[0].DownTan,"opaque view covers asymmetric headset FOV while keeping its optical centre straight ahead");
    renderer.submit=&InspectOpaqueSubmit;Check(renderer.SubmitStereo(0),"actual host submits opaque scope through EyeFov path");
    renderer.chains[0]=nullptr;
}
void FilteredNativeHands(){
    auto* shared=static_cast<VRIPC::SharedFrames*>(VirtualAlloc(nullptr,sizeof(VRIPC::SharedFrames),MEM_RESERVE,PAGE_READWRITE));
    Check(shared&&VRIPC::CommitHeaders(shared),"fixture reserves its private channel and commits only metadata without opening a game mapping");
    HandsIPC::SharedTracking wire{};Source source;source.pid=47;source.shared=shared;source.hands=&wire;
    source.lastHands.tick=1000;source.lastHands.present=source.lastHands.mounted=true;
    source.lastHands.head.tick=1000;source.lastHands.head.position[1]=1.65f;
    source.lastHands.head.orientationValid=source.lastHands.head.positionValid=true;
    for(unsigned hand=0;hand<2;++hand){auto& h=source.lastHands.hands[hand];
        h.pose.tick=1000;h.pose.orientationValid=h.pose.positionValid=h.inputValid=true;
        h.pose.position[0]=hand?.25f:-.25f;h.pose.position[1]=1.2f;h.pose.position[2]=-.4f;
        h.pose.rotation[0]=h.pose.rotation[4]=h.pose.rotation[8]=1;
        h.pose.sensorTime=123.5;h.grip=.8f;h.trigger=.9f;h.buttons=hand?1u:0u;h.stick[0]=.3f;
    }
    const auto original=source.lastHands;
    {
        Controls controls;controls.nativeReload=true;
        for(bool optic:{false,true})for(bool native:{false,true}){
            const auto tick=GetTickCount();
            source.uiFrame={};source.uiFrame.tick=tick;source.uiFrame.enabled=NativeUIIPC::Enabled|(optic?NativeUIIPC::Scope:0u);
            source.uiFrame.gameplay=optic?0u:1u;source.uiFrame.menuFocus=optic?0x12340000u:0u;
            shared->inputContext=VRIPC::kInputGame|VRIPC::kInputNativeInteractions|(native?VRIPC::kInputNativeReload:0);
            const auto settings=ControllerMappingSettings(controls,source,tick);
            Check(settings.nativeReload==native&&settings.immersiveGrip,
                  "actual host settings derive native reload independently from the published capability bits, preserving legacy fallback");
            ControllerInput::Mapper mapper;ControllerInput::Input sample;sample.opticalRifle=optic;
            const auto context=optic?ControllerInput::Context::Optic:ControllerInput::Context::Game;
            mapper.Step(sample,settings,context,tick);sample.buttons=ControllerInput::A;
            Check(mapper.Step(sample,settings,context,tick+17).keys['R']==!native,
                  "actual host capability-to-mapper pipeline cannot duplicate raw A with keyboard R in gameplay or optics");
            source.uiInputActive=true;source.menuOpen=false;source.fireInputTick=GetTickCount();source.PublishFilteredHands();
            Hands::TrackingFrame handed;
            Check(HandsIPC::ReadFrame(&wire,handed)&&handed.hands[1].inputValid&&(handed.hands[1].buttons&ovrButton_A),
                  "actual host filtered IPC retains right Touch A for native reload while keyboard R is suppressed");
        }
        source.uiFrame={};
    }
    const auto publish=[&](LONG context,bool active,bool menu,bool allowed){
        shared->inputContext=context;source.uiInputActive=active;source.menuOpen=menu;
        source.fireAllowed[0]=source.fireAllowed[1]=true;source.fireInputTick=GetTickCount();
        source.PublishFilteredHands();Hands::TrackingFrame frame;
        Check(HandsIPC::ReadFrame(&wire,frame),"filtered controller sample passes the real hands seqlock transport");
        for(unsigned hand=0;hand<2;++hand){const auto& output=frame.hands[hand];const auto& raw=original.hands[hand];
            Check(output.grip==(allowed?raw.grip:0)&&output.inputValid==(allowed&&active&&!menu?raw.inputValid:false),
                "pause/focus disables raw A and hand input even without native grip capability; poses stay tracked");
            Check(!std::memcmp(&output.pose,&raw.pose,sizeof(raw.pose)),"filtered input never changes 6DOF pose/rotation/tick/sensor validity");
            Check(output.trigger==raw.trigger&&output.buttons==raw.buttons&&output.stick[0]==raw.stick[0],
                "grip ownership filter preserves independent fire gate and raw button/stick data");
        }
        Check(!std::memcmp(&frame.head,&original.head,sizeof(frame.head))&&frame.tick==original.tick&&frame.present==original.present&&frame.mounted==original.mounted,
            "head tracking/presence and original sensor timestamp remain unchanged");
        Check(!std::memcmp(&source.lastHands,&original,sizeof(original)),"publishing filtered input cannot mutate stored raw controller tracking");
    };
    publish(VRIPC::kInputGame|VRIPC::kInputNativeInteractions,true,false,true);
    publish(VRIPC::kInputGame|VRIPC::kInputNativeInteractions|0x200,true,false,true);
    for(LONG context:{VRIPC::kInputMenu,VRIPC::kInputInventory,VRIPC::kInputMap,VRIPC::kInputSuspended,VRIPC::kInputUnknown})
        publish(context|VRIPC::kInputNativeInteractions,true,false,false);
    publish(VRIPC::kInputGame|VRIPC::kInputNativeInteractions,true,true,false);
    publish(VRIPC::kInputGame|VRIPC::kInputNativeInteractions,false,false,false);
    publish(VRIPC::kInputMenu,false,true,true); // No grip capability: preserve grip data but block pause-time input.
    source.uiFrame={};shared->inputContext=VRIPC::kInputGame|VRIPC::kInputNativeReload;
    source.uiInputActive=true;source.menuOpen=false;source.fireInputTick=GetTickCount();
    for(bool physical:{false,true}){
        source.actionsHeld=!physical;source.lastHands=original;
        if(physical)source.lastHands.hands[0].buttons=ovrButton_Y;
        source.PublishFilteredHands();Hands::TrackingFrame listInput;
        Check(HandsIPC::ReadFrame(&wire,listInput)&&!listInput.hands[0].inputValid&&!listInput.hands[1].inputValid&&
              !listInput.hands[0].trigger&&!listInput.hands[1].trigger&&(listInput.hands[1].buttons&ovrButton_A),
              "held actions or the first raw Y sample blocks world A/fire before mapper/context updates, even without native grip capability");
        Check(!std::memcmp(&listInput.head,&original.head,sizeof(original.head))&&
              !std::memcmp(&listInput.hands[0].pose,&original.hands[0].pose,sizeof(original.hands[0].pose)),
              "action-list input filtering preserves actual head/controller tracking bytes");
    }
    source.actionsHeld=true;source.lastHands=original;
    source.uiFrame.tick=GetTickCount();
    source.uiFrame.enabled=NativeUIIPC::Enabled|NativeUIIPC::RadialInventory|NativeUIIPC::InventoryFocused;
    source.PublishFilteredHands();Hands::TrackingFrame wheelHands;
    Check(HandsIPC::ReadFrame(&wire,wheelHands)&&wheelHands.hands[0].inputValid&&wheelHands.hands[1].inputValid&&
          wheelHands.hands[0].grip==original.hands[0].grip&&wheelHands.hands[1].stick[0]==original.hands[1].stick[0]&&
          !wheelHands.hands[0].trigger&&!wheelHands.hands[1].trigger&&!(wheelHands.hands[1].buttons&ovrButton_A),
          "highlighted inventory receives Grip and stick input while held Y suppresses firing and reload");
    source.actionsHeld=false;source.lastHands=original;
    source.uiFrame.tick=GetTickCount();source.uiFrame.enabled=NativeUIIPC::Enabled|NativeUIIPC::Cinematic;
    shared->inputContext=VRIPC::kInputGame|VRIPC::kInputNativeInteractions;
    source.uiInputActive=true;source.menuOpen=false;source.fireInputTick=GetTickCount();source.PublishFilteredHands();
    Hands::TrackingFrame movieHands;
    Check(HandsIPC::ReadFrame(&wire,movieHands)&&!movieHands.hands[0].trigger&&!movieHands.hands[1].trigger&&
        !movieHands.hands[0].grip&&!movieHands.hands[1].grip&&!movieHands.hands[0].inputValid&&!movieHands.hands[1].inputValid,
        "actual cinematic flag3 suppresses independent fire and native interactions despite stale gameplay context");
    Check(!std::memcmp(&movieHands.head,&original.head,sizeof(original.head))&&
        !std::memcmp(&movieHands.hands[0].pose,&original.hands[0].pose,sizeof(original.hands[0].pose)),
        "cinematic filtering preserves the original HMD/controller pose and sensor timestamps");
    source.uiFrame={};
    source.uiFrame.tick=GetTickCount();source.uiFrame.enabled=NativeUIIPC::Enabled|NativeUIIPC::Scope;source.uiFrame.menuFocus=0x12340000;
    source.fireInputTick=GetTickCount();source.PublishFilteredHands();Hands::TrackingFrame scopeHands;
    Check(HandsIPC::ReadFrame(&wire,scopeHands)&&scopeHands.hands[1].inputValid&&scopeHands.hands[1].trigger==original.hands[1].trigger&&
        scopeHands.hands[0].grip==original.hands[0].grip&&scopeHands.hands[1].grip==original.hands[1].grip,
        "owned rifle preserves physical grip levels while native optical gate blocks world grabs");
    source.uiFrame.enabled=NativeUIIPC::Enabled|NativeUIIPC::Binocular;source.PublishFilteredHands();
    Check(HandsIPC::ReadFrame(&wire,scopeHands)&&scopeHands.hands[0].grip==original.hands[0].grip&&scopeHands.hands[1].grip==original.hands[1].grip,
        "binocular exit cannot turn held physical grips into new press edges");
    source.uiFrame.enabled=NativeUIIPC::Enabled|NativeUIIPC::Scope;source.uiInputActive=false;source.PublishFilteredHands();
    Check(HandsIPC::ReadFrame(&wire,scopeHands)&&!scopeHands.hands[0].grip&&!scopeHands.hands[0].inputValid,
        "focus suspension also revokes optical support grip");
    source.uiInputActive=true;
    source.uiFrame={};
    source.fireInputTick=GetTickCount()-101;source.PublishFilteredHands();Hands::TrackingFrame expiredFire;
    Check(HandsIPC::ReadFrame(&wire,expiredFire)&&!expiredFire.hands[0].trigger&&!expiredFire.hands[1].trigger&&
        expiredFire.hands[0].pose.tick==original.hands[0].pose.tick,
        "expired fire permission releases triggers without refreshing old controller pose timestamps");
    // Invoke the actual focus/visibility suspend branch. Input is intercepted
    // above, and inactive renderer/status cannot create runtime/focus actions.
    NativeUIIPC::Shared ui;ui.gamePid=47;ui.frame.tick=GetTickCount();ui.frame.enabled=1;
    source.ui=&ui;source.uiFrame=ui.frame;ui.command=static_cast<LONG>(NativeUIIPC::Command::MenuDown);
    source.MenuNavigate(0,false,true,0,GetTickCount());
    shared->inputContext=VRIPC::kInputGame|VRIPC::kInputNativeInteractions;
    source.uiInputActive=true;source.menuOpen=false;source.fireAllowed[0]=source.fireAllowed[1]=true;
    source.fireInputTick=GetTickCount();source.PublishFilteredHands();
    {Renderer renderer;Controls controls;controls.enabled=false;ovrSessionStatus status{};TouchInput input;
        input.Poll(renderer,controls,GetTickCount(),source,ControllerInput::Context::Suspended,status);
        Check(source.pendingMenuCommand==NativeUIIPC::Command::None&&!source.uiInputActive&&!source.menuOpen,
            "actual suspend cancels native menu queue and releases focus/wrist-menu ownership");
        Hands::TrackingFrame released;Check(HandsIPC::ReadFrame(&wire,released),"suspend publishes a complete release frame");
        Check(!released.hands[0].grip&&!released.hands[1].grip&&!released.hands[0].inputValid&&!released.hands[1].inputValid,
            "focus suspension releases native grips immediately rather than waiting for next tracking poll");
        Check(!released.hands[0].trigger&&!released.hands[1].trigger,"focus suspension releases both independent firearm levels");
        source.uiInputActive=true;source.lastHands=original;source.PublishFilteredHands();
        source.fireAllowed[0]=source.fireAllowed[1]=false;
        input.Poll(renderer,controls,GetTickCount(),source,ControllerInput::Context::Suspended,status);
        Check(HandsIPC::ReadFrame(&wire,released)&&!released.hands[0].grip&&!released.hands[0].inputValid,
            "suspend republishes grip release even when both triggers were already released");
    }
    Check(inputCalls==0,"actual inactive host path sent no keyboard/mouse/focus input");
    source.ui=nullptr;source.shared=nullptr;source.hands=nullptr;VirtualFree(shared,0,MEM_RELEASE);
}
struct PrivateChain {
    ID3D11Texture2D* texture[2]{};
    unsigned current=0,commits=0;int lastCommitted=-1;
};
PrivateChain* privateChain=nullptr;
unsigned successCreates=0,successDestroys=0,successSubmits=0;
bool expectStatusQuad=false;
ovrResult CreatePrivateChain(ovrSession session,IUnknown* supplied,const ovrTextureSwapChainDesc* desc,ovrTextureSwapChain* output){
    Check(session&&supplied&&desc&&output&&!privateChain,"actual host requests a private swapchain on its supplied WARP device");
    Check(desc->Type==ovrTexture_2D&&desc->Format==OVR_FORMAT_B8G8R8A8_UNORM_SRGB&&desc->Width==670&&desc->Height>=144,
        "successful action/status chain includes the whole sidebar and native rows");
    ID3D11Device* device=nullptr;
    Check(SUCCEEDED(supplied->QueryInterface(__uuidof(ID3D11Device),reinterpret_cast<void**>(&device))),"fake OVR leaf receives a real D3D11 device interface");
    auto* chain=new PrivateChain;
    D3D11_TEXTURE2D_DESC texture{};texture.Width=static_cast<UINT>(desc->Width);texture.Height=static_cast<UINT>(desc->Height);
    texture.ArraySize=texture.MipLevels=1;texture.Format=DXGI_FORMAT_B8G8R8A8_UNORM;texture.SampleDesc.Count=1;
    texture.Usage=D3D11_USAGE_DEFAULT;texture.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    for(auto& resource:chain->texture)Check(SUCCEEDED(device->CreateTexture2D(&texture,nullptr,&resource)),"private OVR chain exposes real renderable WARP texture buffers");
    device->Release();privateChain=chain;*output=reinterpret_cast<ovrTextureSwapChain>(chain);++successCreates;return ovrSuccess;
}
PrivateChain* Chain(ovrTextureSwapChain chain){Check(chain&&reinterpret_cast<PrivateChain*>(chain)==privateChain,"host uses the exact chain returned by its OVR allocation leaf");return privateChain;}
ovrResult PrivateLength(ovrSession,ovrTextureSwapChain chain,int* length){Chain(chain);*length=2;return ovrSuccess;}
ovrResult PrivateIndex(ovrSession,ovrTextureSwapChain chain,int* index){*index=static_cast<int>(Chain(chain)->current);return ovrSuccess;}
ovrResult PrivateBuffer(ovrSession,ovrTextureSwapChain chain,int index,IID iid,void** output){
    auto* value=Chain(chain);Check(index>=0&&index<2,"actual host acquires each real swapchain texture within bounds");
    Check(SUCCEEDED(value->texture[index]->QueryInterface(iid,output)),"swapchain buffer leaf supplies the requested real ID3D11Texture2D with normal COM ownership");return ovrSuccess;
}
ovrResult PrivateCommit(ovrSession,ovrTextureSwapChain chain){auto* value=Chain(chain);value->lastCommitted=static_cast<int>(value->current);value->current^=1;++value->commits;return ovrSuccess;}
void PrivateDestroy(ovrSession,ovrTextureSwapChain chain){auto* value=Chain(chain);for(auto& texture:value->texture)texture->Release();delete value;privateChain=nullptr;++successDestroys;}
ovrResult SubmitPrivateLayers(ovrSession,long long,const ovrViewScaleDesc*,const ovrLayerHeader* const* layers,unsigned count){
    Check(count==(expectStatusQuad?2u:1u)&&layers[0]->Type==ovrLayerType_EyeFov,
        "actual SubmitStereo includes held-Y status quad only while it is visible");
    if(expectStatusQuad){const auto* quad=reinterpret_cast<const ovrLayerQuad*>(layers[1]);
        Check(quad->Header.Type==ovrLayerType_Quad&&!(quad->Header.Flags&ovrLayerFlag_HeadLocked)&&
              quad->ColorTexture==reinterpret_cast<ovrTextureSwapChain>(privateChain)&&privateChain->lastCommitted>=0,
            "actual submitted status quad references a committed private texture and its computed left-hand world pose");}
    ++successSubmits;return ovrSuccess;
}
std::vector<std::uint32_t> ReadCommitted(Renderer& renderer){
    Check(privateChain&&privateChain->lastCommitted>=0,"readback inspects a buffer actually committed by UpdateWrist");
    auto* source=privateChain->texture[privateChain->lastCommitted];D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
    ID3D11Texture2D* staging=nullptr;
    Check(SUCCEEDED(renderer.device->CreateTexture2D(&desc,nullptr,&staging)),"private staging texture permits GPU readback without a window or runtime");
    renderer.context->CopyResource(staging,source);D3D11_MAPPED_SUBRESOURCE mapped{};
    Check(SUCCEEDED(renderer.context->Map(staging,0,D3D11_MAP_READ,0,&mapped)),"WARP completes actual UpdateSubresource upload before CPU inspection");
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(desc.Width)*desc.Height);
    for(unsigned row=0;row<desc.Height;++row)std::memcpy(pixels.data()+row*desc.Width,static_cast<const unsigned char*>(mapped.pData)+row*mapped.RowPitch,desc.Width*4);
    renderer.context->Unmap(staging,0);staging->Release();return pixels;
}
bool Changed(const std::vector<std::uint32_t>& before,const std::vector<std::uint32_t>& after,unsigned width,unsigned x,unsigned y,unsigned w,unsigned h){
    for(unsigned row=y;row<y+h;++row)for(unsigned column=x;column<x+w;++column)if(before[row*width+column]!=after[row*width+column])return true;
    return false;
}
bool Near(float actual,float expected){return std::fabs(actual-expected)<.00001f;}
void SuccessfulActionStatusLayer(){
    Renderer renderer;D3D_FEATURE_LEVEL feature{};
    Check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,
          D3D11_SDK_VERSION,&renderer.device,&feature,&renderer.context)),"fixture creates only a headless D3D11 WARP software device");
    renderer.session=reinterpret_cast<ovrSession>(std::uintptr_t(47));renderer.createChain=&CreatePrivateChain;
    renderer.chainLength=&PrivateLength;renderer.chainIndex=&PrivateIndex;renderer.chainBuffer=&PrivateBuffer;
    renderer.commitChain=&PrivateCommit;renderer.destroyChain=&PrivateDestroy;renderer.submit=&SubmitPrivateLayers;
    renderer.layer.Header.Type=ovrLayerType_EyeFov;
    NativeUIIPC::Frame frame{};frame.tick=2000;frame.enabled=frame.gameplay=frame.vitalsValid=1;frame.health=100;
    auto& actions=frame.actions;actions.valid=actions.open=actions.serial=actions.total=actions.count=1;std::wcscpy(actions.caption[0],L"Open door");
    frame.ammo[0]={1,0x111,12,32};frame.ammo[1]={1,0x222,6,24};
    Hands::TrackingFrame tracking{};tracking.present=tracking.mounted=true;tracking.head.tick=2000;
    tracking.head.orientationValid=tracking.head.positionValid=true;tracking.head.position[0]=1.25f;tracking.head.position[1]=1.70f;tracking.head.position[2]=-2.f;
    auto& hand=tracking.hands[0].pose;hand.orientationValid=hand.positionValid=true;hand.tick=2000;
    hand.position[0]=1.f;hand.position[1]=1.25f;hand.position[2]=-2.4f;
    const float identity[4]={0,0,0,1};
    Check(!renderer.UpdateWrist(frame,false,0,tracking,identity,2000)&&!privateChain&&!renderer.wristVisible,"successful graphics path still allocates no passive status while Y is released");
    Check(renderer.UpdateWrist(frame,true,0,tracking,identity,2000)&&renderer.wristVisible&&renderer.wristAvailable&&renderer.wristShowsActions,
        "held Y produces an uploaded visible action/status panel at the tracked left hand");
    Check(successCreates==1&&privateChain->commits==1&&privateChain->lastCommitted==0&&renderer.uiTextures.size()==2,
        "actual host acquires both texture buffers, uploads current index and commits the initial status image");
    const auto pose=renderer.wristLayer.QuadPoseCenter;
    Check(Near(pose.Position.x,1.f)&&Near(pose.Position.y,1.39f)&&Near(pose.Position.z,-2.4f)&&pose.Orientation.w==1,
        "action/status follows the left controller with only a14cm upward offset");
    Check(renderer.wristLayer.Viewport.Size.w==670&&renderer.wristLayer.Viewport.Size.h>=144&&Near(renderer.wristLayer.QuadSize.x,.40f),
        "actual layer geometry covers uploaded actions plus full health/alarm/ammunition sidebar");
    expectStatusQuad=true;Check(renderer.SubmitStereo(123.5),"held-Y status travels through the actual stereo submission function");
    auto initial=ReadCommitted(renderer);constexpr unsigned status=500;
    Check(initial[44*renderer.uiWidth+status+140]==0xffffffffu,"readback contains a white native100percent health bar");
    unsigned transparent=0,white=0;bool premultiplied=true,monochrome=true;
    for(auto pixel:initial){const unsigned a=pixel>>24,r=(pixel>>16)&255,g=(pixel>>8)&255,b=pixel&255;
        transparent+=pixel==0;white+=pixel==0xffffffffu;premultiplied&=r<=a&&g<=a&&b<=a;monochrome&=r==g&&g==b;}
    Check(transparent>initial.size()*9/10&&initial[0]==0&&initial.back()==0&&white>100,
        "committed action/status texture has clear empty space and real white glyphs instead of opaque card panes");
    Check(premultiplied&&monochrome,"uploaded white antialiasing and thin dark contours obey LibOVR premultiplied alpha");
    hand.tick=2001;hand.position[0]=.8f;hand.position[1]=1.2f;hand.position[2]=-2.3f;
    frame.tick=tracking.head.tick=2001;
    Check(renderer.UpdateWrist(frame,true,0,tracking,identity,2001)&&Near(renderer.wristLayer.QuadPoseCenter.Position.x,.8f)&&
        Near(renderer.wristLayer.QuadPoseCenter.Position.y,1.34f)&&Near(renderer.wristLayer.QuadPoseCenter.Position.z,-2.3f)&&privateChain->commits==1,
        "moving only the left hand moves the existing panel without needless texture upload or a palm gesture");
    const float yaw[4]={0,.707106781f,0,.707106781f};tracking.head.position[0]=2;tracking.head.position[1]=1.75f;tracking.head.position[2]=-1;
    frame.tick=tracking.head.tick=2002;
    tracking.hands[1].pose.position[0]=100;
    Check(renderer.UpdateWrist(frame,true,0,tracking,yaw,2002)&&Near(renderer.wristLayer.QuadPoseCenter.Position.x,.8f)&&
        Near(renderer.wristLayer.QuadPoseCenter.Position.y,1.34f)&&Near(renderer.wristLayer.QuadPoseCenter.Position.z,-2.3f)&&
        Near(renderer.wristLayer.QuadPoseCenter.Orientation.y,yaw[1])&&privateChain->commits==1,
        "moving HMD and right hand leaves the left-hand anchor in place while text turns toward the viewer");
    frame.health=25;frame.tick=tracking.head.tick=2010;
    Check(renderer.UpdateWrist(frame,true,0,tracking,yaw,2010)&&privateChain->commits==2&&privateChain->lastCommitted==1,
        "health change uploads and commits next actual swapchain buffer immediately");
    auto health=ReadCommitted(renderer);
    Check(health[44*renderer.uiWidth+status+140]==0&&!Changed(initial,health,renderer.uiWidth,0,0,480,renderer.uiHeight),
        "GPU readback shows independently expected shorter health bar while native action pixels remain unchanged");
    frame.ammo[0].magazine=3;frame.tick=tracking.head.tick=2011;renderer.UpdateWrist(frame,true,0,tracking,yaw,2011);auto left=ReadCommitted(renderer);
    Check(privateChain->commits==3&&Changed(health,left,renderer.uiWidth,status+36,62,134,32)&&!Changed(health,left,renderer.uiWidth,status+36,98,134,32),
        "left magazine update reaches committed status pixels without altering the right magazine row");
    frame.ammo[1].magazine=1;frame.tick=tracking.head.tick=2012;renderer.UpdateWrist(frame,true,0,tracking,yaw,2012);auto right=ReadCommitted(renderer);
    Check(privateChain->commits==4&&Changed(left,right,renderer.uiWidth,status+36,98,134,32)&&!Changed(left,right,renderer.uiWidth,status+36,62,134,32),
        "right magazine update independently reaches committed status pixels without altering the left row");
    frame.alarm=.8f;frame.tick=tracking.head.tick=2013;renderer.UpdateWrist(frame,true,0,tracking,yaw,2013);auto alarm=ReadCommitted(renderer);
    Check(privateChain->commits==5&&Changed(right,alarm,renderer.uiWidth,status+140,8,30,30),
        "native alarm transition uploads a compact white warning to the committed GPU texture");
    Check(!renderer.UpdateWrist(frame,false,0,tracking,yaw,2014)&&!renderer.wristVisible&&!renderer.wristAvailable&&!renderer.wristShowsActions&&privateChain->commits==5,
        "releasing Y immediately removes actions and status even while game still reports the old open action list");
    expectStatusQuad=false;Check(renderer.SubmitStereo(123.6),"actual submission contains no released-X status quad");
    frame.tick=tracking.head.tick=2015;Check(renderer.UpdateWrist(frame,true,0,tracking,yaw,2015),"a fresh held Y can reuse the existing successful private chain");
    frame.gameplay=0;frame.menuRoot=0x12345678;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,yaw,2015)&&!renderer.wristVisible&&!renderer.wristAvailable&&!renderer.wristShowsActions,
        "native pause/menu transition clears the previously successful visible action/status layer");
    Check(renderer.SubmitStereo(123.7),"actual paused submission contains no stale action/status quad");
    frame.gameplay=1;frame.menuRoot=0;frame.actions.valid=0;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,yaw,2015)&&!renderer.wristVisible,"held Y without valid native actions cannot display passive health or ammo");
    frame.actions.valid=1;frame.vitalsValid=0;
    Check(renderer.UpdateWrist(frame,true,0,tracking,yaw,2015)&&privateChain->commits==6,
        "loss of native vitals validity immediately invalidates cached status even if its numeric health has not changed");
    auto invalid=ReadCommitted(renderer);
    Check(invalid[44*renderer.uiWidth+status+12]==0,"invalid native health clears its previously filled bar");
    hand.positionValid=false;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,yaw,2015)&&!renderer.wristVisible,
        "lost left-controller tracking hides the layer instead of attaching it to the headset or stale position");
    hand.positionValid=true;hand.tick=1900;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,yaw,2015)&&!renderer.wristVisible,"expired left-controller pose hides held-Y panel");
    frame.tick=2315;hand.tick=2315;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,yaw,2315)&&!renderer.wristVisible,"fresh UI with expired HMD tracking cannot leave the successful layer floating");
    renderer.CloseWrist();Check(!privateChain&&successDestroys==successCreates&&successSubmits==3,"host closes every private swapchain and texture acquisition without entering any headset runtime");
    Check(!inputCalls&&!renderer.module&&!renderer.initialized,"successful WARP renderer sends no game input and never loads or initializes LibOVR");
}
}
UINT WINAPI WristFixtureSendInput(UINT,LPINPUT,int){++inputCalls;return 1;}
int main(){
    const auto submittedAt=FrameMetrics::Counter();
    Check(!FrameSubmissionDue(false,submittedAt,5'000'000),"Meta retains timer pacing for a recently submitted, unchanged source");
    Check(FrameSubmissionDue(false,submittedAt,0),"Meta submits retained frames at its interval");
    Check(FrameSubmissionDue(false,0,5'000'000)&&FrameSubmissionDue(true,submittedAt,5'000'000),
        "Meta submits immediately for its first frame or an updated source");
    WireCompatibility();NavigationRouting();MenuCommandQueue();FilteredNativeHands();OpaqueNativeViews();SuccessfulActionStatusLayer();
    Renderer renderer;renderer.createChain=&Failure;
    NativeUIIPC::Frame frame{};frame.tick=100;frame.enabled=frame.gameplay=frame.vitalsValid=1;frame.health=100;
    Hands::TrackingFrame tracking{};tracking.present=tracking.mounted=true;
    tracking.head.tick=100;tracking.head.orientationValid=tracking.head.positionValid=true;
    tracking.head.position[1]=1.65f;
    const float quat[4]={0,0,0,1};
    Check(!renderer.UpdateWrist(frame,false,0,tracking,quat,100)&&createCalls==0&&!renderer.wristVisible,
          "no held Y means no passive panel, wrist gesture or UI allocation");
    auto& actions=frame.actions;actions.valid=actions.open=actions.serial=actions.total=actions.count=1;
    std::wcscpy(actions.caption[0],L"Cancel");
    Check(!renderer.UpdateWrist(frame,true,0,tracking,quat,100)&&createCalls==0,
          "untracked left controller cannot allocate an unrelated headset-anchored panel");
    tracking.hands[0].pose.tick=100;tracking.hands[0].pose.orientationValid=tracking.hands[0].pose.positionValid=true;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,quat,100)&&createCalls==1&&!renderer.wristVisible,
          "held-Y action panel reaches real swapchain allocation at a tracked left controller");
    tracking.hands[0].pose.position[1]=.5f;tracking.hands[0].pose.position[2]=1;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,quat,101)&&createCalls==2,
          "held Y does not require a raised-hand or palm-facing gesture");
    Check(!renderer.UpdateWrist(frame,false,0,tracking,quat,101)&&createCalls==2&&!renderer.wristVisible,
          "releasing Y hides status immediately even before native list closure arrives");
    frame.gameplay=0;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,quat,101)&&createCalls==2,"native pause/map/briefing cannot show an action-status overlay");
    frame.gameplay=1;tracking.head.tick=1;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,quat,102)&&createCalls==2,"lost head tracking never leaves a floating action/status panel");
    tracking.head.tick=252;
    Check(!renderer.UpdateWrist(frame,true,0,tracking,quat,352)&&createCalls==2,"stale action data cannot allocate or display a stale panel");
    Check(WristUICanvas::CanvasWidth(frame,false)==WristUICanvas::Width+WristUICanvas::StatusGap+WristUICanvas::StatusWidth&&
          WristUICanvas::Height(frame,false)>=WristUICanvas::StatusHeight,
          "one-row native action list leaves a separate status column with room for health/alarm and both magazines");
    std::printf("Wrist host layer: %u checks passed.\n",checks);
}

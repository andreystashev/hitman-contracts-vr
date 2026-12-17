// Production OpenXR compositor with a private fake XR runtime and real WARP
// textures. Never creates a real XR instance, session, game or input event.
#ifdef __clang__
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#endif
#define CONTRACTS_OPENXR_HOST
#define wmain ContractsOpenXRUnusedMain
#include "host/contracts_vr_host.cpp"
#undef wmain
#include <map>
#include <deque>
#include <cstdlib>
#include <limits>

namespace XRFixture {
using namespace ContractsOpenXR;
unsigned checks=0,waits=0,begins=0,ends=0,actualLayers=0,locateViews=0,profiles=0;
unsigned poseQueries=0;XrResult syncResult=XR_SUCCESS;
bool render=true,viewsValid=true,waited=false,begun=false;
bool aimActive[2]={true,true},aimOrientationValid[2]={true,true},gripPositionValid[2]={true,true},invalidAim[2]={false,false},invalidGripPosition[2]={false,false},invalidGripOrientation=false;
XrQuaternionf aimOrientation[2]={{0,0,0,1},{0,0,0,1}};
unsigned destroyedGrip=0,destroyedAim=0;
XrSpaceLocationFlags locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
XrTime now=1000000000;XrPosef head=Identity();
float fovScale=1;std::string calls;std::deque<XrSessionState> events;
std::vector<XrCompositionLayerProjectionView> lastProjection;
std::vector<XrCompositionLayerQuad> lastQuads;
XrSpace projectionSpace=XR_NULL_HANDLE;std::vector<XrReferenceSpaceCreateInfo> references;
std::map<XrSwapchain,ID3D11Texture2D*> images;std::map<XrSwapchain,int> imageState;
std::uintptr_t handle=100;std::map<std::string,XrPath> paths;
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
template<class T>T Handle(){return reinterpret_cast<T>(++handle);}
XrResult XRAPI_PTR CreateSession(XrInstance,const XrSessionCreateInfo* create,XrSession* output){
    Check(create&&create->next&&static_cast<const XrGraphicsBindingD3D11KHR*>(create->next)->device!=nullptr,"OpenXR session uses the exact supplied D3D11 device");
    *output=Handle<XrSession>();return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySession(XrSession){return XR_SUCCESS;}
XrResult XRAPI_PTR DestroyInstance(XrInstance){return XR_SUCCESS;}
XrResult XRAPI_PTR Spaces(XrSession,unsigned capacity,unsigned* count,XrReferenceSpaceType* output){*count=2;if(capacity){output[0]=XR_REFERENCE_SPACE_TYPE_STAGE;output[1]=XR_REFERENCE_SPACE_TYPE_VIEW;}return XR_SUCCESS;}
XrResult XRAPI_PTR Reference(XrSession,const XrReferenceSpaceCreateInfo* create,XrSpace* output){references.push_back(*create);*output=Handle<XrSpace>();return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySpace(XrSpace space){for(unsigned hand=0;hand<2;++hand){if(space==state.actions.spaces[hand])++destroyedGrip;if(space==state.actions.aimSpaces[hand])++destroyedAim;}return XR_SUCCESS;}
XrResult XRAPI_PTR Formats(XrSession,unsigned capacity,unsigned* count,std::int64_t* output){*count=2;if(capacity){output[0]=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;output[1]=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;}return XR_SUCCESS;}
XrResult XRAPI_PTR Path(XrInstance,const char* name,XrPath* output){auto& path=paths[name];if(!path)path=++handle;*output=path;return XR_SUCCESS;}
XrResult XRAPI_PTR ActionSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet* output){*output=Handle<XrActionSet>();return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySet(XrActionSet){return XR_SUCCESS;}
XrResult XRAPI_PTR Action(XrActionSet,const XrActionCreateInfo*,XrAction* output){*output=Handle<XrAction>();return XR_SUCCESS;}
XrResult XRAPI_PTR ActionSpace(XrSession,const XrActionSpaceCreateInfo*,XrSpace* output){*output=Handle<XrSpace>();return XR_SUCCESS;}
XrResult XRAPI_PTR Suggest(XrInstance,const XrInteractionProfileSuggestedBinding* info){++profiles;Check(info->countSuggestedBindings>=10,"controller profile contains pose, trigger, grip and menu/stick actions");
    for(unsigned hand=0;hand<2;++hand){const std::string prefix=hand?"/user/hand/right":"/user/hand/left";
        for(const auto& expected:std::array<std::pair<XrAction,const char*>,2>{{{state.actions.pose,"/input/grip/pose"},{state.actions.aimPose,"/input/aim/pose"}}}){
            const auto found=paths.find(prefix+expected.second);bool bound=false;
            if(found!=paths.end())for(unsigned i=0;i<info->countSuggestedBindings;++i)if(info->suggestedBindings[i].action==expected.first&&info->suggestedBindings[i].binding==found->second)bound=true;
            Check(bound,"each supported interaction profile binds the correct hand's grip and aim actions");}}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Attach(XrSession,const XrSessionActionSetsAttachInfo*){return XR_SUCCESS;}
XrResult XRAPI_PTR Poll(XrInstance,XrEventDataBuffer* output){if(events.empty())return XR_EVENT_UNAVAILABLE;
    auto* value=reinterpret_cast<XrEventDataSessionStateChanged*>(output);*value={XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};value->session=state.session;value->state=events.front();events.pop_front();return XR_SUCCESS;}
XrResult XRAPI_PTR BeginSession(XrSession,const XrSessionBeginInfo*){calls+='S';return XR_SUCCESS;}
XrResult XRAPI_PTR EndSession(XrSession){calls+='s';return XR_SUCCESS;}
XrResult XRAPI_PTR Wait(XrSession,const XrFrameWaitInfo*,XrFrameState* output){Check(!waited&&!begun,"xrWaitFrame never overlaps an unfinished frame");calls+='W';++waits;waited=true;
    now+=16666667;output->predictedDisplayTime=now;output->predictedDisplayPeriod=16666667;output->shouldRender=render?XR_TRUE:XR_FALSE;return XR_SUCCESS;}
XrResult XRAPI_PTR Begin(XrSession,const XrFrameBeginInfo*){Check(waited&&!begun,"every xrBeginFrame follows exactly one wait");calls+='B';++begins;waited=false;begun=true;return XR_SUCCESS;}
XrResult XRAPI_PTR End(XrSession,const XrFrameEndInfo* info){Check(begun&&!waited,"every xrEndFrame matches an open frame");calls+='E';++ends;begun=false;
    Check(info->displayTime==now&&info->environmentBlendMode==XR_ENVIRONMENT_BLEND_MODE_OPAQUE,"end frame retains exact predicted display time and opaque blend mode");
    lastProjection.clear();lastQuads.clear();projectionSpace=XR_NULL_HANDLE;actualLayers=info->layerCount;
    for(unsigned n=0;n<info->layerCount;++n){if(info->layers[n]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION){
            const auto* layer=reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[n]);projectionSpace=layer->space;
            lastProjection.assign(layer->views,layer->views+layer->viewCount);}
        else if(info->layers[n]->type==XR_TYPE_COMPOSITION_LAYER_QUAD)lastQuads.push_back(*reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[n]));}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Locate(XrSpace space,XrSpace,XrTime time,XrSpaceLocation* output){Check(time==now,"tracking uses the current predicted OpenXR time");output->locationFlags=locationFlags;
    output->pose=head;for(unsigned hand=0;hand<2;++hand){
        if(space==state.actions.spaces[hand]){output->locationFlags=(gripPositionValid[hand]?XR_SPACE_LOCATION_POSITION_VALID_BIT:0)|
                (invalidGripOrientation?0:XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
            output->pose.position={invalidGripPosition[hand]?std::numeric_limits<float>::quiet_NaN():(hand?.28f:-.28f),1.65f,-.8f};
            output->pose.orientation=invalidGripOrientation?XrQuaternionf{std::numeric_limits<float>::quiet_NaN(),0,0,0}:XrQuaternionf{.70710678f,0,0,.70710678f};}
        if(space==state.actions.aimSpaces[hand]){output->locationFlags=aimOrientationValid[hand]?XR_SPACE_LOCATION_ORIENTATION_VALID_BIT:0;
            output->pose.orientation=aimOrientation[hand];if(invalidAim[hand])output->pose.orientation.w=std::numeric_limits<float>::quiet_NaN();
            output->pose.position={std::numeric_limits<float>::quiet_NaN(),99,98};}}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Views(XrSession,const XrViewLocateInfo* info,XrViewState* output,unsigned capacity,unsigned* count,XrView* views){++locateViews;
    Check(info->displayTime==now&&info->space==state.world&&capacity==2,"runtime eye calibration uses predicted views in the shared world origin");
    *count=2;output->viewStateFlags=viewsValid?(XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT):0;
    for(unsigned eye=0;eye<2;++eye){views[eye]={XR_TYPE_VIEW};views[eye].pose=Compose(head,{{0,0,0,1},{eye?.032f:-.032f,0,0}});
        const XrQuaternionf cant={0,eye?.015f:-.015f,0,std::sqrt(1-.015f*.015f)};
        views[eye].pose.orientation=Multiply(head.orientation,cant);
        views[eye].fov={std::atan(-(eye?1.1f:1.4f)*fovScale),std::atan((eye?1.4f:1.1f)*fovScale),std::atan(1.25f*fovScale),std::atan(-1.05f*fovScale)};}
    return XR_SUCCESS;}
XrResult XRAPI_PTR Sync(XrSession,const XrActionsSyncInfo*){return syncResult;}
XrResult XRAPI_PTR PoseState(XrSession,const XrActionStateGetInfo* info,XrActionStatePose* output){
    ++poseQueries;
    const unsigned hand=info->subactionPath==state.actions.hands[1]?1:0;
    output->isActive=(info->action!=state.actions.aimPose||aimActive[hand])?XR_TRUE:XR_FALSE;return XR_SUCCESS;}
XrResult XRAPI_PTR FloatState(XrSession,const XrActionStateGetInfo* info,XrActionStateFloat* output){output->isActive=XR_TRUE;
    output->currentState=info->action==state.actions.trigger?.7f:.6f;return XR_SUCCESS;}
XrResult XRAPI_PTR BoolState(XrSession,const XrActionStateGetInfo* info,XrActionStateBoolean* output){output->isActive=XR_TRUE;
    output->currentState=info->action==state.actions.primary||info->action==state.actions.click;return XR_SUCCESS;}
XrResult XRAPI_PTR VectorState(XrSession,const XrActionStateGetInfo*,XrActionStateVector2f* output){output->isActive=XR_TRUE;output->currentState={.2f,-.3f};return XR_SUCCESS;}
XrResult XRAPI_PTR Swapchain(XrSession,const XrSwapchainCreateInfo* info,XrSwapchain* output){D3D11_TEXTURE2D_DESC desc{};desc.Width=info->width;desc.Height=info->height;
    desc.MipLevels=desc.ArraySize=1;desc.Format=static_cast<DXGI_FORMAT>(info->format);desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* texture=nullptr;if(FAILED(state.device->CreateTexture2D(&desc,nullptr,&texture)))return XR_ERROR_RUNTIME_FAILURE;
    *output=Handle<XrSwapchain>();images[*output]=texture;imageState[*output]=0;return XR_SUCCESS;}
XrResult XRAPI_PTR DestroySwapchain(XrSwapchain chain){auto found=images.find(chain);if(found!=images.end()){ContractsOpenXR::Release(found->second);images.erase(found);}imageState.erase(chain);return XR_SUCCESS;}
XrResult XRAPI_PTR SwapchainImages(XrSwapchain chain,unsigned capacity,unsigned* count,XrSwapchainImageBaseHeader* output){*count=1;
    if(capacity)reinterpret_cast<XrSwapchainImageD3D11KHR*>(output)->texture=images[chain];return XR_SUCCESS;}
XrResult XRAPI_PTR Acquire(XrSwapchain chain,const XrSwapchainImageAcquireInfo*,unsigned* index){Check(imageState[chain]==0,"OpenXR image acquired only once");imageState[chain]=1;calls+='A';*index=0;return XR_SUCCESS;}
XrResult XRAPI_PTR WaitImage(XrSwapchain chain,const XrSwapchainImageWaitInfo* info){Check(imageState[chain]==1&&info->timeout==XR_INFINITE_DURATION,"OpenXR image is waited before any GPU write");imageState[chain]=2;calls+='I';return XR_SUCCESS;}
XrResult XRAPI_PTR ReleaseImage(XrSwapchain chain,const XrSwapchainImageReleaseInfo*){Check(imageState[chain]==2,"OpenXR release follows acquire and wait");imageState[chain]=0;calls+='R';return XR_SUCCESS;}
void ConfigureApi(){auto& api=state.api;
    api.CreateSession=&CreateSession;api.DestroySession=&DestroySession;api.DestroyInstance=&DestroyInstance;api.EnumerateReferenceSpaces=&Spaces;
    api.CreateReferenceSpace=&Reference;api.DestroySpace=&DestroySpace;api.EnumerateSwapchainFormats=&Formats;api.StringToPath=&Path;
    api.CreateActionSet=&ActionSet;api.DestroyActionSet=&DestroySet;api.CreateAction=&Action;api.CreateActionSpace=&ActionSpace;
    api.SuggestInteractionProfileBindings=&Suggest;api.AttachSessionActionSets=&Attach;api.PollEvent=&Poll;api.BeginSession=&BeginSession;api.EndSession=&EndSession;
    api.WaitFrame=&Wait;api.BeginFrame=&Begin;api.EndFrame=&End;api.LocateSpace=&Locate;api.LocateViews=&Views;
    api.SyncActions=&Sync;api.GetActionStatePose=&PoseState;api.GetActionStateFloat=&FloatState;api.GetActionStateBoolean=&BoolState;api.GetActionStateVector2f=&VectorState;
    api.CreateSwapchain=&Swapchain;api.DestroySwapchain=&DestroySwapchain;api.EnumerateSwapchainImages=&SwapchainImages;
    api.AcquireSwapchainImage=&Acquire;api.WaitSwapchainImage=&WaitImage;api.ReleaseSwapchainImage=&ReleaseImage;}
void Bind(Renderer& renderer){renderer.session=reinterpret_cast<ovrSession>(&state);renderer.getHmd=&Hmd;renderer.getEye=&Eye;renderer.getSize=&Size;
    renderer.getStatus=&Status;renderer.getTracking=&Tracking;renderer.getDisplayTime=&DisplayTime;renderer.getTime=&Time;
    renderer.getInput=&Input;renderer.recenter=&Recenter;renderer.lastError=&ErrorInfo;renderer.createChain=&CreateChain;
    renderer.chainLength=&ChainLength;renderer.chainIndex=&ChainIndex;renderer.chainBuffer=&ChainBuffer;
    renderer.commitChain=&CommitChain;renderer.destroyChain=&DestroyChain;renderer.submit=&Submit;
    renderer.device=state.device;renderer.device->AddRef();renderer.context=state.context;renderer.context->AddRef();}
std::vector<unsigned char> Read(ID3D11Texture2D* texture){D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;
    ID3D11Texture2D* staging=nullptr;Check(SUCCEEDED(state.device->CreateTexture2D(&desc,nullptr,&staging)),"create isolated readback texture");
    state.context->CopyResource(staging,texture);D3D11_MAPPED_SUBRESOURCE mapped{};
    Check(SUCCEEDED(state.context->Map(staging,0,D3D11_MAP_READ,0,&mapped)),"read back actual composed WARP pixels");
    std::vector<unsigned char> out(std::size_t(desc.Width)*desc.Height*4);
    for(unsigned y=0;y<desc.Height;++y)std::memcpy(out.data()+std::size_t(y)*desc.Width*4,static_cast<const unsigned char*>(mapped.pData)+std::size_t(y)*mapped.RowPitch,desc.Width*4);
    state.context->Unmap(staging,0);ContractsOpenXR::Release(staging);return out;}
unsigned White(const std::vector<unsigned char>& image){unsigned count=0;for(std::size_t p=0;p+3<image.size();p+=4)if(image[p]>180&&image[p+1]>180&&image[p+2]>180)++count;return count;}

void FrameDiagnostics(){
    using Stage=HostFrameDiagnostics::Stage;
    using Event=HostFrameDiagnostics::SceneEvent;
    HostFrameDiagnostics diagnostics(true);
    Check(!diagnostics.SlowStage(Stage::FrameWait,100,349)&&diagnostics.SlowStage(Stage::FrameWait,100,350),
          "host diagnostics ignores normal pacing and records stalls starting at 250 ms");
    Check(!diagnostics.SlowStage(Stage::FrameWait,1300,1600)&&diagnostics.SlowStage(Stage::SharedImages,1300,1600)&&
          diagnostics.SlowStage(Stage::FrameWait,2049,2350),"host stall reports are throttled per stage");
    VRIPC::EyeMetadata eye{};eye.frameId=5;eye.tick=990;
    Check(diagnostics.ObserveScene(1000,true,&eye).event==Event::None&&
          !diagnostics.SlowStage(Stage::FrameWait,1001,1241)&&
          diagnostics.ObserveScene(1249,true,&eye).event==Event::None,"repeated submissions do not count as new scene images");
    const auto stalled=diagnostics.ObserveScene(1250,true,nullptr);
    Check(stalled.event==Event::Stalled&&stalled.elapsed==250&&stalled.polls==2&&stalled.peak[0]==240&&
          diagnostics.ObserveScene(1500,true,&eye).event==Event::None,
          "one scene stall includes missed polls and sub-threshold stage timing");
    diagnostics.SlowStage(Stage::SharedImages,1500,1540);
    ++eye.frameId;eye.tick=1590;
    const auto recovered=diagnostics.ObserveScene(1600,true,&eye);
    Check(recovered.event==Event::Resumed&&recovered.elapsed==600&&recovered.polls==3&&recovered.peak[1]==40,
          "the next fresh pair closes the stall with progress through recovery");
    Check(diagnostics.ObserveScene(1700,false,nullptr).event==Event::None&&
          diagnostics.ObserveScene(5000,true,nullptr).event==Event::None,"pause menus and a scene awaiting its first pair do not log a stall");
    eye.tick=0xffffff80u;
    Check(diagnostics.ObserveScene(0xffffffa0u,true,&eye).event==Event::None&&
          diagnostics.ObserveScene(0x9au,true,&eye).event==Event::Stalled,"scene diagnostics handles a wrapping Windows tick counter");
    HostFrameDiagnostics disabled(false);
    Check(!disabled.StartStage()&&!disabled.SlowStage(Stage::Submit,1,500)&&
          disabled.ObserveScene(600,true,&eye).event==Event::None,"disabled performance diagnostics leave timing idle");

    ContractsOn12::Shared ring{};
    const auto publish=[&](unsigned i,unsigned serial,unsigned generation,unsigned epoch,unsigned fence){
        auto& slot=ring.slots[i];slot.state=ContractsOn12::Ready;slot.generation=generation;
        slot.transportEpoch=epoch;slot.value=fence;slot.metadata.frameId=serial;
        slot.metadata.tick=100+serial;slot.metadata.poseValid=VRIPC::kSceneFrame;
    };
    ring.cpuEpoch[1]=1;
    publish(0,80,7,0,100);publish(1,82,7,0,104);
    publish(2,81,7,1,101);publish(3,83,7,0,105);
    const auto progress=On12Progress(ring,7,101);
    Check(progress.published[0]==82&&progress.tick[0]==182&&progress.completed[0]==80&&
          progress.published[1]==81&&progress.completed[1]==81,
          "On12 stall diagnostics distinguish published frames from fence-complete frames in the current epoch");
}
}
int main(){
    using namespace XRFixture;using namespace ContractsOpenXR;
    FrameDiagnostics();
    ConfigureApi();state.instance=Handle<XrInstance>();state.system=1;head.position.y=1.7f;
    ID3D11Device* device=nullptr;ID3D11DeviceContext* context=nullptr;D3D_FEATURE_LEVEL level{};
    Check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,&level,&context)),"create private WARP device without a headset");
    Check(state.Attach(device),"production adapter creates its session, spaces and all action bindings through fake OpenXR");ContractsOpenXR::Release(device);ContractsOpenXR::Release(context);
    Check(profiles==5&&references.size()==3&&references[0].referenceSpaceType==XR_REFERENCE_SPACE_TYPE_STAGE&&references[2].referenceSpaceType==XR_REFERENCE_SPACE_TYPE_VIEW,
        "Quest/Index/Vive/WMR/HP profiles and common floor/head reference spaces are retained");
    {
        Renderer renderer;Bind(renderer);Source source;
        wchar_t mappingName[100];std::swprintf(mappingName,100,L"Local\\ContractsOpenXR-Test-%lu",GetCurrentProcessId());
        Check(VRIPC::CreateMapping(mappingName,GetCurrentProcessId(),source.mapping,source.shared),"private IPC8 headers reserve without a game");
        source.pid=GetCurrentProcessId();InterlockedExchange(&source.shared->inputContext,VRIPC::kInputGame|VRIPC::kInputNativeInteractions);
        ovrSessionStatus status{};source.PublishConfiguration(renderer);Check(!source.shared->hostReady,"no default symmetric IPD/FOV may authorize game capture");
        Check(!FrameSubmissionDue(true,100,11),"OpenXR cannot submit before a runtime frame begins");
        events={XR_SESSION_STATE_READY,XR_SESSION_STATE_FOCUSED};viewsValid=false;
        Check(renderer.Status(status)&&!Configured(),"running OpenXR session waits for valid tracked stereo views");source.PublishConfiguration(renderer);
        Check(!source.shared->hostReady&&waits==1&&begins==1&&ends==0,"startup needs no captured IPC image to begin its XR frame");
        Check(FinishIdle()&&ends==1&&actualLayers==0,"startup without game images still ends an empty OpenXR frame");
        viewsValid=true;Check(renderer.Status(status)&&Configured(),"valid predicted views complete initial stereo calibration");source.PublishConfiguration(renderer);
        Check(source.shared->hostReady&&std::fabs(source.shared->eyeOffset[1][0]-source.shared->eyeOffset[0][0]-.064f)<1e-5f&&source.shared->eyeFov[0][0]!=source.shared->eyeFov[0][1],
            "actual common host publishes measured 64mm IPD and asymmetric canted-view FOV");
        float configuration[14]{};std::memcpy(configuration,source.shared->eyeOffset,sizeof(source.shared->eyeOffset));std::memcpy(configuration+6,source.shared->eyeFov,sizeof(source.shared->eyeFov));
        const unsigned viewQueries=locateViews;head.position.x=.4f;head.orientation={0,.2f,0,std::sqrt(.96f)};fovScale=2;
        Check(renderer.Status(status)&&Configured(),"head motion retains calibrated frame readiness");source.PublishConfiguration(renderer);
        Check(locateViews==viewQueries&&!std::memcmp(configuration,source.shared->eyeOffset,sizeof(source.shared->eyeOffset))&&
            !std::memcmp(configuration+6,source.shared->eyeFov,sizeof(source.shared->eyeFov)),"session configuration stays immutable across head motion and runtime FOV drift");
        source.shared->recommendedWidth[0]=777;source.PublishConfiguration(renderer);Check(source.shared->recommendedWidth[0]==777,"ready IPC eye calibration is not rewritten without a sequence boundary");
        head=Identity();head.position.y=1.7f;Check(renderer.Status(status),"sample neutral recording pose");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.lastHands.head.orientationValid&&source.lastHands.hands[0].inputValid&&source.lastHands.hands[1].inputValid&&
            source.lastHands.hands[0].trigger==.7f&&source.lastHands.hands[1].stick[1]==-.3f,"actual common host receives head/hand poses and equivalent Touch-style input");
        Check(source.lastHands.hands[0].visualTrigger==179&&source.lastHands.hands[1].visualTrigger==179,
            "the common host preserves the physical trigger position separately from action state");
        Check(std::fabs(source.lastHands.hands[0].pose.rotation[4]-1)<1e-5f&&std::fabs(source.lastHands.hands[0].pose.rotation[5])<1e-5f,
            "a 90-degree grip pitch does not tilt a level pointing hand when aim orientation is level");
        aimOrientation[0]={0,.70710678f,0,.70710678f};aimOrientation[1]={0,-.70710678f,0,.70710678f};
        Check(renderer.Status(status),"sample independent predicted pointing poses for both hands");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.lastHands.hands[0].pose.position[0]==-.28f&&source.lastHands.hands[1].pose.position[0]==.28f&&
            std::fabs(source.lastHands.hands[0].pose.rotation[2]+1)<1e-5f&&std::fabs(source.lastHands.hands[1].pose.rotation[2]-1)<1e-5f,
            "host publishes each grip position with its own aim orientation, independent of grip pitch and unused aim position");
        Check(source.lastHands.head.rotation[0]==1&&source.lastHands.head.rotation[4]==1&&source.lastHands.head.rotation[8]==1,
            "controller aim conversion does not alter head orientation");
        invalidGripOrientation=true;Check(renderer.Status(status),"sample valid grip positions with unavailable grip orientations");
        Check(state.tracking.HandStatusFlags[0]&&state.tracking.HandStatusFlags[1],"unused grip orientations cannot invalidate otherwise valid pointing poses");
        invalidGripOrientation=false;
        aimActive[0]=false;Check(renderer.Status(status),"sample with the left aim action inactive");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(!source.lastHands.hands[0].pose.orientationValid&&!source.lastHands.hands[0].inputValid&&source.lastHands.hands[1].inputValid,
            "missing left aim invalidates only the affected hand instead of publishing a wrongly oriented or stale pose");
        aimActive[0]=true;aimOrientationValid[1]=false;Check(renderer.Status(status),"sample with right aim orientation unavailable");source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        Check(source.lastHands.hands[0].inputValid&&!source.lastHands.hands[1].pose.orientationValid&&!source.lastHands.hands[1].inputValid,
            "missing right aim orientation does not contaminate left controller tracking");
        aimOrientationValid[1]=true;invalidAim[0]=true;Check(renderer.Status(status),"sample a non-finite aim quaternion");
        Check(!state.tracking.HandStatusFlags[0]&&state.tracking.HandStatusFlags[1]&&!(state.input.ControllerType&ovrControllerType_LTouch),
            "invalid aim quaternion cannot become tracked or drive left-hand controls");
        invalidAim[0]=false;gripPositionValid[1]=false;Check(renderer.Status(status),"sample an unavailable right grip position");
        Check(state.tracking.HandStatusFlags[0]&&!state.tracking.HandStatusFlags[1],"missing grip position invalidates only its own hand");
        gripPositionValid[1]=true;invalidGripPosition[0]=true;Check(renderer.Status(status),"sample a non-finite grip position marked valid by the runtime");
        Check(!state.tracking.HandStatusFlags[0]&&state.tracking.HandStatusFlags[1],"non-finite grip position cannot become a tracked hand");
        invalidGripPosition[0]=false;aimOrientation[0]=aimOrientation[1]={0,0,0,1};
        Check(renderer.Status(status),"restore neutral aim before downstream compositor tests");
        Check(renderer.EnsureChains(64,64),"common renderer creates both production OpenXR-backed eye chains");
        auto* left=reinterpret_cast<Chain*>(renderer.chains[0]);
        std::vector<unsigned char> pattern(64*64*4);
        for(std::size_t i=0;i<pattern.size();++i)pattern[i]=static_cast<unsigned char>((i/23+i*19)%256);
        Check(left->copyCompatible[0]&&renderer.Upload(0,pattern.data(),64*4)&&Read(images[left->handle])==pattern,
            "same-format XR transfer keeps all BGRA color and alpha bytes at their original texels");
        std::vector<unsigned char> blue(64*64*4);for(std::size_t i=0;i<blue.size();i+=4){blue[i]=255;blue[i+3]=255;}
        D3D11_TEXTURE2D_DESC sourceDesc{};sourceDesc.Width=sourceDesc.Height=64;
        sourceDesc.MipLevels=sourceDesc.ArraySize=sourceDesc.SampleDesc.Count=1;
        sourceDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        D3D11_SUBRESOURCE_DATA blueSource{blue.data(),64*4,0};
        ID3D11Texture2D* gpuSource=nullptr;
        Check(SUCCEEDED(state.device->CreateTexture2D(&sourceDesc,&blueSource,&gpuSource)),"allocate a host-owned eye texture");
        Check(renderer.UploadGPU(0,gpuSource,true)&&renderer.PresentedSource(0)==gpuSource&&renderer.xrDirectCopies==1&&
              Read(images[left->handle])==blue&&Read(left->texture)==pattern,
            "direct GPU upload copies once into the runtime image and pins the source for a later recorder");
        ContractsOpenXR::Release(gpuSource);
        Check(renderer.Upload(1,blue.data(),64*4),"conventional CPU upload still writes the other eye");
        Check(calls.find("AIRAIR")!=std::string::npos,"each uploaded eye follows the exact acquire-wait-release order");
        const auto nativeBlue=Read(images[left->handle]);
        Check(nativeBlue[0]>250&&nativeBlue[1]<3&&nativeBlue[2]<3,"GPU copy preserves BGRA colour in the XR-owned image");
        const auto previousFormat=state.format;state.format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        ovrTextureSwapChainDesc rgbaDesc{};rgbaDesc.Width=rgbaDesc.Height=16;ovrTextureSwapChain rgbaChain=nullptr;
        Check(OVR_SUCCESS(CreateChain(renderer.session,renderer.device,&rgbaDesc,&rgbaChain)),"runtime offering RGBA swapchains can use the same BGRA capture input");
        auto* rgba=reinterpret_cast<Chain*>(rgbaChain);std::vector<unsigned char> red(16*16*4);
        for(std::size_t i=0;i<red.size();i+=4){red[i+2]=255;red[i+3]=255;}state.context->UpdateSubresource(rgba->texture,0,nullptr,red.data(),16*4,0);
        Check(!rgba->copyCompatible[0]&&OVR_SUCCESS(CommitChain(renderer.session,rgbaChain)),"RGBA runtime image commits with a real GPU colour-format conversion");
        const auto converted=Read(images[rgba->handle]);Check(converted[0]>250&&converted[1]<3&&converted[2]<3,"RGBA runtime receives red without exchanging red/blue channels");
        DestroyChain(renderer.session,rgbaChain);state.format=previousFormat;
        for(unsigned eye=0;eye<2;++eye){renderer.layer.Fov[eye]=renderer.hmd.DefaultEyeFov[eye];
            const auto& offset=renderer.eyeDescription[eye].HmdToEyeOffset;renderer.layer.RenderPose[eye]=Pose(Compose(head,{{0,0,0,1},{offset.x,offset.y,offset.z}}));}
        MirrorDesc mirrorDesc{OVR_FORMAT_B8G8R8A8_UNORM_SRGB,160,90,0,2|0x40};ovrMirrorTexture mirror=nullptr;
        Check(OVR_SUCCESS(CreateMirror(renderer.session,renderer.device,&mirrorDesc,&mirror)),"OpenXR provides the existing complete-mirror ABI without LibOVR exports");
        Check(renderer.SubmitStereo(now*1e-9)&&renderer.submitted==1&&lastProjection.size()==2&&projectionSpace==state.world,
            "normal stereo submits two exact captured world poses in an OpenXR projection layer");
        Check(std::fabs(lastProjection[0].pose.position.x-renderer.layer.RenderPose[0].Position.x)<1e-6f&&
            std::fabs(lastProjection[0].fov.angleLeft+std::atan(renderer.layer.Fov[0].LeftTan))<1e-6f,"submission does not substitute newly sampled eye poses or symmetric FOV");
        auto baseline=Read(reinterpret_cast<Mirror*>(mirror)->texture);Check(White(baseline)==0&&baseline[(45*160+80)*4]>250,"rectilinear mirror starts with the complete blue world, without lens distortion");
        Check(!renderer.PresentedSource(0)&&Read(left->texture)==blue,
            "recording begun on a held direct frame populates the mirror once and releases the pinned source");
        const auto oldAcquires=std::count(calls.begin(),calls.end(),'A');Check(renderer.Status(status)&&renderer.SubmitStereo(0),"committed source layers can be held through an unchanged game frame");
        Check(std::count(calls.begin(),calls.end(),'A')==oldAcquires,"held layers reuse durable source textures without writing released OpenXR images");
        // The common loop used to throttle an already XR-paced frame with a
        // millisecond timer. A short tick interval, especially while waiting
        // for the other captured eye, then sent ZERO layers in FinishIdle.
        // Run its actual submission decision with unchanged durable images.
        for(DWORD interval:{22u,13u,11u,8u})for(DWORD elapsed:{0u,1u,7u}){
            Check(renderer.Status(status),"begin next runtime-paced frame with unchanged game captures");
            const bool due=FrameSubmissionDue(false,elapsed,interval);
            if(due)Check(renderer.SubmitStereo(0),"shared loop resubmits the last coherent stereo pair");
            Check(FinishIdle()&&actualLayers==1&&lastProjection.size()==2,
                "no empty black frame when rounded source cadence is below the Meta timer threshold");
            Check(!FrameSubmissionDue(false,100,interval),"closed OpenXR frame cannot submit twice");
        }
        Check(std::count(calls.begin(),calls.end(),'A')==oldAcquires,"all timer-edge holds preserve committed XR image ownership");
        NativeUIIPC::Frame ui{};ui.tick=GetTickCount();ui.enabled=ui.gameplay=ui.vitalsValid=1;ui.health=83;ui.actions.valid=ui.actions.open=1;ui.actions.serial=1;
        ui.actions.total=ui.actions.count=2;std::wcscpy(ui.actions.caption[0],L"Open door");std::wcscpy(ui.actions.caption[1],L"Cancel");
        source.lastTrackingPoll=0;source.PublishTracking(renderer,status);ui.tick=GetTickCount();
        Check(renderer.UpdateWrist(ui,true,0,source.lastHands,source.lastHeadQuat,ui.tick),"original Contracts held-Y HUD builds and uploads through the OpenXR adapter");
        Check(renderer.Status(status)&&renderer.SubmitStereo(0)&&lastQuads.size()==1,"held-Y menu is included as a real OpenXR world-space quad");
        NativeUIIPC::Shared panelReceipt{};panelReceipt.gamePid=source.pid;source.ui=&panelReceipt;source.uiInputActive=true;
        source.PanelSubmitted(renderer,true,GetTickCount());
        Check(panelReceipt.actionPanelTick&&panelReceipt.actionPanelSerial==LONG(ui.actions.serial),
            "native action suppression receives an acknowledgement only after real wrist submission");
        render=false;
        Check(renderer.Status(status)&&renderer.SubmitStereo(0)&&!renderer.wristSubmitted,
            "runtime shouldRender=false cannot count an unsubmitted wrist layer as visible");
        source.PanelSubmitted(renderer,true,GetTickCount());
        Check(!panelReceipt.actionPanelTick&&!panelReceipt.panelTick,
            "an empty OpenXR frame clears the native menu suppression receipt");
        render=true;
        Check(renderer.Status(status)&&renderer.SubmitStereo(0),"restore actual wrist submission after runtime render suppression");
        Check(lastQuads[0].space==state.world&&lastQuads[0].layerFlags==XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,"HUD keeps premultiplied alpha and world anchoring");
        Check(White(Read(reinterpret_cast<Mirror*>(mirror)->texture))>5,"actual mirror GPU pixels include the custom action/HUD text");
        const auto wristChain=renderer.uiChain;const auto wristHandle=reinterpret_cast<Chain*>(wristChain)->handle;
        const auto chainCount=state.chains.size();
        for(unsigned rows:{7u,1u,4u,2u}){
            ui.actions.total=ui.actions.count=rows;++ui.actions.serial;ui.actions.selected=0;
            for(unsigned row=0;row<rows;++row)std::swprintf(ui.actions.caption[row],NativeUIIPC::ActionCaptionLength,L"Action %u",row);
            ui.tick=GetTickCount();source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
            Check(renderer.UpdateWrist(ui,true,0,source.lastHands,source.lastHeadQuat,ui.tick)&&
                renderer.uiChain==wristChain&&reinterpret_cast<Chain*>(renderer.uiChain)->handle==wristHandle&&state.chains.size()==chainCount,
                "growing/shrinking the held list reuses the same maximum-capacity runtime swapchain");
            Check(renderer.wristLayer.Viewport.Size.h==int(WristUICanvas::Height(ui,false,true))&&
                renderer.uiHeight>=unsigned(renderer.wristLayer.Viewport.Size.h),
                "cached wrist image exposes just the current rows at their original physical text scale");
            Check(renderer.Status(status)&&renderer.SubmitStereo(0)&&White(Read(images[wristHandle]))>5,
                "partial rectangle upload renders real wrist text while the runtime allocation stays unchanged");
        }
        source.ui=nullptr;
        renderer.wristVisible=false;ui.actions={};ui.tick=GetTickCount();source.lastTrackingPoll=0;source.PublishTracking(renderer,status);
        renderer.wristControlHints=true;
        renderer.UpdateControlHints(ui,source.lastHands,source.lastHeadQuat,ui.tick,true,false,true);
        Check(renderer.controlHints[0].visible&&renderer.controlHints[1].visible,"both original controller-help panels upload through OpenXR");
        Check(renderer.Status(status)&&renderer.SubmitStereo(0)&&lastQuads.size()==2,"OpenXR composition contains both visible controller-help quads");
        Check(White(Read(reinterpret_cast<Mirror*>(mirror)->texture))>5,"rectilinear recording also contains controller-help text");
        // Exercise the original nonblocking recording IPC adapter, not only
        // the mirror callbacks. Its output includes our help layers.
        wchar_t recordName[100];RecordingIPC::MappingName(recordName,100,GetCurrentProcessId());
        HANDLE recordMap=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(RecordingIPC::Shared),recordName);
        auto* record=static_cast<RecordingIPC::Shared*>(MapViewOfFile(recordMap,FILE_MAP_ALL_ACCESS,0,0,sizeof(RecordingIPC::Shared)));
        Check(recordMap&&record,"create private recorder-demand channel");std::memset(record,0,sizeof(*record));
        record->magic=RecordingIPC::Magic;record->version=RecordingIPC::Version;record->bytes=sizeof(*record);record->gamePid=GetCurrentProcessId();
        record->request.recorderPid=GetCurrentProcessId();record->request.width=160;record->request.height=90;record->request.fps=60;record->request.sequence=2;
        {
            RecordingMirror::Capture capture(GetCurrentProcessId());
            bool captured=false;for(unsigned n=0;n<50&&!captured;++n){record->request.heartbeatTick=GetTickCount();
                Check(renderer.Status(status)&&renderer.SubmitStereo(0),"normal host submits while the isolated recorder requests frames");
                capture.Tick(nullptr,renderer.session,renderer.device,renderer.context,GetTickCount(),VRIPC::kSceneFrame,renderer.submitted,true);
                if(record->response.frameId>=2){std::vector<unsigned char> pixels(record->pixels,record->pixels+160*90*4);captured=White(pixels)>5;}
                if(!captured)Sleep(2);}
            Check(captured&&record->response.error==0&&record->response.width==160&&record->response.height==90,
                "production recorder publishes complete composited OpenXR pixels including help panels");
            static constexpr unsigned width=3840,height=2160;
            auto tick=GetTickCount();record->request.heartbeatTick=tick;
            capture.Tick(nullptr,renderer.session,renderer.device,renderer.context,tick,VRIPC::kUiFrame,renderer.submitted,false);
            Check(record->response.sourceKind==VRIPC::kUiFrame&&!record->response.width,"switching to a native panel invalidates the last scene image");
            tick=GetTickCount();record->request.heartbeatTick=tick;
            capture.Tick(nullptr,renderer.session,renderer.device,renderer.context,tick,VRIPC::kSceneFrame,renderer.submitted,false);
            Check(record->response.sourceKind==VRIPC::kSceneFrame&&!record->response.width,
                "the host announces scene mode before the first completed GPU mirror readback");
            InterlockedIncrement(&record->request.sequence);
            record->request.width=width;record->request.height=height;
            InterlockedIncrement(&record->request.sequence);
            captured=false;
            for(unsigned n=0;n<50&&!captured;++n){
                record->request.heartbeatTick=GetTickCount();
                Check(renderer.Status(status)&&renderer.SubmitStereo(0),"normal host submits while the isolated recorder requests UHD frames");
                capture.Tick(nullptr,renderer.session,renderer.device,renderer.context,GetTickCount(),VRIPC::kSceneFrame,renderer.submitted,true);
                if(record->response.width==width&&record->response.height==height&&record->response.stride==width*4){
                    const std::vector<unsigned char> pixels(record->pixels,record->pixels+RecordingIPC::MaximumBytes);
                    const auto centre=(std::size_t(height/2)*width+width/2)*4;
                    captured=pixels[centre]>250&&White(pixels)>5;
                }
                if(!captured)Sleep(2);
            }
            Check(captured&&record->response.error==0,"production recording publishes a complete 3840x2160 BGRA frame with HUD layers");
        }
        UnmapViewOfFile(record);CloseHandle(recordMap);
        renderer.HideControlHints();Check(renderer.Status(status)&&renderer.ConfigureOpaqueMono(),"native scope mode retains its head-locked mono policy");
        Check(renderer.SubmitStereo(0)&&lastQuads.empty()&&projectionSpace==state.view&&lastProjection[0].pose.orientation.w==1,
            "scope submits a head-locked projection without unrelated hand overlays");
        renderer.wristVisible=true;source.ui=&panelReceipt;
        Check(renderer.Status(status)&&renderer.SubmitStereo(0)&&!renderer.wristSubmitted,
            "a head-locked scope never acknowledges an excluded wrist layer even if its visibility flag is set");
        source.PanelSubmitted(renderer,true,GetTickCount());
        Check(!panelReceipt.actionPanelTick,"native action fallback remains available when scope projection excludes the wrist");
        source.ui=nullptr;renderer.wristVisible=false;
        Check(renderer.Status(status)&&renderer.SubmitQuad(0)&&lastQuads.size()==1&&lastQuads[0].space==state.view,
            "native menus/cutscenes preserve the head-locked virtual-screen path");
        Check(renderer.EnsureChains(64,48),"native4:3 screen dimensions rebuild both source chains");
        std::vector<unsigned char> menuPixels(64*48*4);
        for(unsigned y=0;y<48;++y)for(unsigned x=0;x<64;++x){auto* pixel=menuPixels.data()+(y*64+x)*4;
            pixel[3]=255;if(y<2)pixel[2]=255;else if(y>=46)pixel[1]=255;else pixel[0]=255;}
        Check(renderer.Upload(0,menuPixels.data(),64*4)&&renderer.Status(status)&&renderer.SubmitQuad(0),"actual4:3 native screen is uploaded and submitted with the complete mirror");
        const auto menuMirror=Read(reinterpret_cast<Mirror*>(mirror)->texture);unsigned top=0,bottom=0;
        for(unsigned y=0;y<90;++y)for(unsigned x=0;x<160;++x){const auto* pixel=menuMirror.data()+(y*160+x)*4;
            if(y<20&&pixel[2]>200&&pixel[0]<40&&pixel[1]<40)++top;
            if(y>70&&pixel[1]>200&&pixel[0]<40&&pixel[2]<40)++bottom;}
        Check(top>50&&bottom>50,"rectilinear native4:3 recording retains thin top/bottom edge rows with letterboxing instead of cropping");
        DestroyMirror(renderer.session,mirror);
        Check(renderer.EnsureChains(1280,960)&&renderer.ConfigurePanel(true)&&renderer.quad.Viewport.Pos.x==80&&
            renderer.quad.Viewport.Pos.y==60&&renderer.quad.Viewport.Size.w==1120&&renderer.quad.Viewport.Size.h==840,
            "native menu at 1280 has the centred pixel canvas");
        const auto menuSize=renderer.quad.QuadSize;
        Check(renderer.ConfigurePanel(false)&&renderer.quad.Viewport.Size.w==1280&&
            renderer.quad.Viewport.Size.h==960,"switching away from a menu restores the same-size full capture");
        Check(renderer.EnsureChains(3840,2160)&&renderer.ConfigurePanel(true)&&renderer.quad.Viewport.Pos.x==1360&&
            renderer.quad.Viewport.Pos.y==660&&renderer.quad.Viewport.Size.w==1120&&renderer.quad.Viewport.Size.h==840&&
            renderer.quad.QuadSize.x==menuSize.x&&renderer.quad.QuadSize.y==menuSize.y,
            "4K menus use the same canvas and angular size as 1280x960");
        MenuReading reading;
        ControllerInput::Input menuInput;
        NativeUIIPC::Frame equipment;
        equipment.enabled=NativeUIIPC::Enabled|NativeUIIPC::FullMenu;equipment.menuRoot=3;equipment.tick=1000;
        menuInput.leftGrip=.80f;
        reading.Update(equipment,menuInput,1000);
        Check(reading.active&&reading.vertical==0.f,"optional reading starts at the top of a full document");
        menuInput.rightX=1.f;menuInput.rightY=-1.f;menuInput.leftX=-.75f;
        reading.Update(equipment,menuInput,1040);
        Check(reading.horizontal>.5f&&reading.vertical>0.f&&menuInput.rightX==0.f&&menuInput.rightY==0.f&&
            menuInput.leftX==-.75f,"the right stick scrolls the readable panel and the left still selects native entries");
        menuInput.leftGrip=0;menuInput.rightX=.8f;
        reading.Update(equipment,menuInput,1050);
        Check(!reading.active&&menuInput.rightX==.8f,"grip release returns the full document and right-stick selection");
        reading.Update(equipment,menuInput,1500);
        Check(!reading.active&&!reading.root,"an expired screen cannot retain zoom or its input mapping");
        equipment.enabled|=NativeUIIPC::MissionEquipment;
        equipment.tick=1500;menuInput={};menuInput.leftGrip=1.f;menuInput.rightX=.9f;
        reading.Update(equipment,menuInput,1500);
        Check(!reading.active&&menuInput.rightX==.9f,
              "mission equipment leaves the right stick available to the native menu");
        Check(ConfigureMenuPanel(renderer,equipment,reading,1500)&&
              renderer.quad.Viewport.Size.w==3840&&renderer.quad.Viewport.Size.h==2160&&
              renderer.quad.Viewport.Pos.x==0&&renderer.quad.Viewport.Pos.y==0,
              "the inventory preserves the entire original screen including edge controls in a 4K frame");
        equipment.menuFocus=0x55;
        reading.Update(equipment,menuInput,1510);
        Check(!ConfigureMenuPanel(renderer,equipment,reading,1510),"changing inventory focus keeps the same composition");
        NativeUIIPC::Frame frontend=equipment;
        frontend.enabled=NativeUIIPC::Enabled|NativeUIIPC::CentredMenu|NativeUIIPC::MainMenu;
        Check(!ConfigureMenuPanel(renderer,frontend,reading,1510)&&
              renderer.quad.Viewport.Size.w==3840&&renderer.quad.Viewport.Pos.x==0,
              "the game-side menu layout preserves the full main menu panorama");
        frontend.menuRoot+=4;
        Check(!ConfigureMenuPanel(renderer,frontend,reading,1510),"quit confirmation retains the main menu composition");
        frontend.enabled=NativeUIIPC::Enabled|NativeUIIPC::CentredMenu|NativeUIIPC::ResizedMenu;
        Check(!ConfigureMenuPanel(renderer,frontend,reading,1510)&&renderer.quad.Viewport.Size.w==3840,
              "a resized Load or Options menu still presents the original background at full size");
        renderer.ConfigurePanel(true);
        std::vector<unsigned char> menu4k(3840u*2160u*4u);
        Check(renderer.Upload(0,menu4k.data(),3840*4)&&renderer.Status(status)&&renderer.SubmitQuad(0)&&
            lastQuads.size()==1&&lastQuads[0].subImage.imageRect.offset.x==1360&&
            lastQuads[0].subImage.imageRect.extent.width==1120,
            "OpenXR receives the native menu subimage without an intermediate copy");
        const auto submitted=renderer.submitted;render=false;Check(renderer.Status(status)&&renderer.SubmitQuad(0)&&renderer.submitted==submitted&&actualLayers==0,
            "shouldRender=false ends an empty XR frame without claiming a game-image submission");render=true;
        events.push_back(XR_SESSION_STATE_VISIBLE);Check(renderer.Status(status),"focus loss retains a valid visible session");
        ovrInputState input{};Check(OVR_SUCCESS(Input(renderer.session,ovrControllerType_Touch,&input))&&!input.ControllerType&&!input.Buttons&&input.IndexTrigger[0]==0,
            "focus loss clears controller inputs rather than retaining held triggers/buttons");
        events.push_back(XR_SESSION_STATE_FOCUSED);Check(renderer.Status(status),"focus returns without replacing the XR session");
        const auto beforeUnfocusedQueries=poseQueries;syncResult=XR_SESSION_NOT_FOCUSED;
        Check(renderer.Status(status),"positive OpenXR not-focused result keeps the rendering session alive");
        ovrInputState transient{};
        Check(OVR_SUCCESS(Input(renderer.session,ovrControllerType_Touch,&transient))&&!transient.ControllerType&&!transient.Buttons&&transient.IndexTrigger[0]==0&&
              !state.tracking.HandStatusFlags[0]&&!state.tracking.HandStatusFlags[1]&&poseQueries==beforeUnfocusedQueries,
              "transient not-focused sync clears hands and buttons without querying stale action values");
        Check(state.tracking.StatusFlags&ovrStatus_OrientationTracked,"head rendering survives transient input-focus loss");
        syncResult=XR_SUCCESS;Check(renderer.Status(status)&&state.input.ControllerType==ovrControllerType_Touch,
              "controller input resumes on the first successful synchronized frame");
        const auto invalidWorld=state.world;const auto invalidReferenceCount=references.size();const auto oldAck=source.shared->recenterAck;
        locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;source.shared->recenterRequest=1;source.lastTrackingPoll=0;
        source.PublishTracking(renderer,status);
        Check(state.world==invalidWorld&&references.size()==invalidReferenceCount&&source.shared->recenterAck==oldAck&&source.shared->recenterRequest==1,
            "position-invalid recenter cannot replace the origin or acknowledge a new camera calibration");
        locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;source.lastTrackingPoll=0;
        source.PublishTracking(renderer,status);
        Check(source.shared->recenterRequest==0&&source.shared->recenterAck==oldAck+1&&renderer.error==0,
            "restored tracking retries and acknowledges recenter without retaining a transient recenter error");
        head.position={.7f,1.7f,-.4f};head.orientation={0,std::sin(.3f),0,std::cos(.3f)};
        const auto originalWorld=state.world;Check(state.Recenter()&&state.world!=originalWorld&&!Configured(),"recenter invalidates the shared calibration boundary until a fresh sample");
        Check(std::fabs(references.back().poseInReferenceSpace.position.x-.7f)<1e-6f&&std::fabs(references.back().poseInReferenceSpace.position.z+.4f)<1e-6f&&
            references.back().poseInReferenceSpace.position.y==0,"recenter changes common yaw/XZ origin without detaching floor-relative head/hands");
        source.PublishConfiguration(renderer);Check(!source.shared->hostReady,"recenter cannot leave old eye readiness published");
        Check(renderer.Status(status)&&Configured(),"fresh head tracking reauthorizes the frozen session calibration after recenter");source.PublishConfiguration(renderer);
        Check(source.shared->hostReady&&!std::memcmp(configuration+6,source.shared->eyeFov,sizeof(source.shared->eyeFov)),"recenter republishes the same coherent asymmetric eye calibration");
        events.push_back(XR_SESSION_STATE_STOPPING);Check(renderer.Status(status)&&!state.running&&!Configured()&&!begun,"STOPPING ends its open frame and session without stale readiness");
        source.PublishConfiguration(renderer);Check(!source.shared->hostReady,"stopped OpenXR session cannot authorize game capture");
        Check(JsonString(L"quote\" slash\\ line\n \x041f")=='"'+std::string("quote\\\" slash\\\\ line\\u000a \\u041f")+'"',"probe JSON escapes quotes, slashes, controls and Unicode safely");
    }
    Check(waits==begins&&begins==ends,"all production wait/begin/end frames remain balanced through startup, rendering, focus, recenter and stop");
    state.Close();Check(images.empty(),"all fake XR swapchain image textures are released after the common renderer closes");
    Check(destroyedGrip==2&&destroyedAim==2,"grip and aim action spaces for both controllers are destroyed on shutdown");
    std::printf("Contracts OpenXR common host: %u checks passed; fake XR plus real WARP upload/composition/recording, no headset/game/input.\n",checks);
}

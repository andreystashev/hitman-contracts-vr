// Real host upload/commit/submit with private WARP textures. No game, input,
// window, game mapping or headset runtime is opened by this fixture.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
UINT WINAPI HintsFixtureSendInput(UINT,LPINPUT,int);
#define SendInput HintsFixtureSendInput
#define wmain ContractsHostUnusedEntry
#include "host/contracts_vr_host.cpp"
#undef wmain
#undef SendInput
#include <cstdlib>
#include <limits>

namespace {
unsigned checks=0,creates=0,destroys=0,commits=0,inputCalls=0,expectedLayers=3;
struct Chain {ID3D11Texture2D* texture[2]{};unsigned current=0,last=2;};
std::vector<Chain*> chains;
void Check(bool value,const char* label){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
bool Near(float a,float b){return std::fabs(a-b)<.00001f;}
Chain* Get(ovrTextureSwapChain value){
    auto* chain=reinterpret_cast<Chain*>(value);
    Check(std::find(chains.begin(),chains.end(),chain)!=chains.end(),"host retains exact private OVR texture ownership");return chain;
}
ovrResult Create(ovrSession,IUnknown* supplied,const ovrTextureSwapChainDesc* desc,ovrTextureSwapChain* output){
    Check(desc&&output&&desc->Type==ovrTexture_2D&&desc->Width==640&&desc->Height>=160&&desc->Height<=232,
        "hint quads allocate compact text-sized BGRA textures");
    ID3D11Device* device=nullptr;Check(SUCCEEDED(supplied->QueryInterface(__uuidof(ID3D11Device),reinterpret_cast<void**>(&device))),"swapchain receives actual D3D11 WARP device");
    D3D11_TEXTURE2D_DESC texture{};texture.Width=static_cast<unsigned>(desc->Width);texture.Height=static_cast<unsigned>(desc->Height);
    texture.ArraySize=texture.MipLevels=texture.SampleDesc.Count=1;texture.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.Usage=D3D11_USAGE_DEFAULT;texture.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    auto* chain=new Chain;for(auto& resource:chain->texture)Check(SUCCEEDED(device->CreateTexture2D(&texture,nullptr,&resource)),"hint texture uses real GPU allocation");
    device->Release();chains.push_back(chain);*output=reinterpret_cast<ovrTextureSwapChain>(chain);++creates;return ovrSuccess;
}
ovrResult Length(ovrSession,ovrTextureSwapChain chain,int* out){Get(chain);*out=2;return ovrSuccess;}
ovrResult Index(ovrSession,ovrTextureSwapChain chain,int* out){*out=static_cast<int>(Get(chain)->current);return ovrSuccess;}
ovrResult Buffer(ovrSession,ovrTextureSwapChain chain,int index,IID iid,void** out){
    Check(index>=0&&index<2,"texture buffer index stays within chain");
    Check(SUCCEEDED(Get(chain)->texture[index]->QueryInterface(iid,out)),"normal COM ownership exposes hint texture");return ovrSuccess;
}
ovrResult Commit(ovrSession,ovrTextureSwapChain chain){auto* c=Get(chain);c->last=c->current;c->current^=1;++commits;return ovrSuccess;}
void Destroy(ovrSession,ovrTextureSwapChain chain){auto* c=Get(chain);for(auto* texture:c->texture)texture->Release();
    chains.erase(std::find(chains.begin(),chains.end(),c));delete c;++destroys;}
ovrResult Submit(ovrSession,long long,const ovrViewScaleDesc*,const ovrLayerHeader* const* layers,unsigned count){
    Check(count==expectedLayers,"actual host submission includes only requested scene and overlay layers");
    if(count==3){
        for(unsigned side=0;side<2;++side){const auto* q=reinterpret_cast<const ovrLayerQuad*>(layers[side+1]);
            Check(q->Header.Type==ovrLayerType_Quad&&!(q->Header.Flags&ovrLayerFlag_HeadLocked)&&q->Viewport.Size.w==640&&Get(q->ColorTexture)->last<2,
                "both hand hints submit their own committed world-space text quad");}
        const auto* l=reinterpret_cast<const ovrLayerQuad*>(layers[1]);const auto* r=reinterpret_cast<const ovrLayerQuad*>(layers[2]);
        Check(l->ColorTexture!=r->ColorTexture&&l->QuadPoseCenter.Position.x<r->QuadPoseCenter.Position.x,"each hand retains an independent texture and physical anchor");
    }
    return ovrSuccess;
}
std::vector<std::uint32_t> ReadPixels(Renderer& renderer,unsigned side){
    auto* chain=Get(renderer.controlHints[side].chain);Check(chain->last<2,"readback inspects the actually committed hint buffer");
    auto* source=chain->texture[chain->last];D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
    ID3D11Texture2D* staging=nullptr;Check(SUCCEEDED(renderer.device->CreateTexture2D(&desc,nullptr,&staging)),"private CPU staging allocation succeeds");
    renderer.context->CopyResource(staging,source);D3D11_MAPPED_SUBRESOURCE mapped{};
    Check(SUCCEEDED(renderer.context->Map(staging,0,D3D11_MAP_READ,0,&mapped)),"readback waits only for its private WARP texture");
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(desc.Width)*desc.Height);
    for(unsigned row=0;row<desc.Height;++row)std::memcpy(pixels.data()+row*desc.Width,static_cast<const unsigned char*>(mapped.pData)+row*mapped.RowPitch,desc.Width*4);
    renderer.context->Unmap(staging,0);staging->Release();return pixels;
}
void Configuration(){
    wchar_t folder[MAX_PATH]{},file[MAX_PATH]{};Check(GetTempPathW(MAX_PATH,folder)&&GetTempFileNameW(folder,L"CVH",0,file),"INI fixture creates only its private empty file");
    Check(!WristControlHints::ReadEnabled(file),"missing mod.ini UI option leaves the legacy labels off");
    Check(WritePrivateProfileStringW(L"UI",L"WristControlHints",L"0",file)&&!WristControlHints::ReadEnabled(file),"mod.ini UI toggle disables actual host option");
    Check(WritePrivateProfileStringW(L"UI",L"WristControlHints",L"1",file)&&WristControlHints::ReadEnabled(file),"mod.ini UI toggle re-enables actual host option");
    Check(DeleteFileW(file),"private settings fixture is removed");
}
bool Contains(const WristControlHints::Lines& lines,const wchar_t* text){for(unsigned row=0;row<lines.count;++row)if(std::wcsstr(lines.text[row],text))return true;return false;}
void Labels(){
    const auto empty=WristControlHints::Describe(0,false,false,false);
    Check(!Contains(empty,L"fire")&&Contains(empty,L"Hold Y")&&Contains(empty,L"X - holster")&&Contains(empty,L"click - sprint"),"empty left hand shows the action, item and sprint gestures");
    const auto right=WristControlHints::Describe(1,true,true,true);
    Check(Contains(right,L"A - reload")&&Contains(right,L"B - sneak / hold - crouch")&&Contains(right,L"Stick - turn")&&Contains(right,L"recenter"),"right controls match native mapper tap/hold semantics");
    Check(Contains(WristControlHints::Describe(0,true,true,true),L"fire left")&&!Contains(WristControlHints::Describe(1,false,false,true),L"reload"),"firearm hints follow actual native per-hand ammunition validity");
    bool english=true;for(unsigned side=0;side<2;++side){const auto lines=WristControlHints::Describe(side,true,true,true);
        for(unsigned row=0;row<lines.count;++row)for(auto* c=lines.text[row];*c;++c)english=english&&*c>=32&&*c<127;}
    Check(english,"all displayed hand help is English ASCII");
    Check(!WristControlHints::Describe(2,true,true,true).count,"invalid hand cannot produce hint rows");
}
void Rendering(){
    Renderer renderer;D3D_FEATURE_LEVEL feature{};
    Check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&renderer.device,&feature,&renderer.context)),"fixture creates headless software D3D11 renderer");
    renderer.session=reinterpret_cast<ovrSession>(std::uintptr_t(47));renderer.createChain=&Create;renderer.chainLength=&Length;
    renderer.chainIndex=&Index;renderer.chainBuffer=&Buffer;renderer.commitChain=&Commit;renderer.destroyChain=&Destroy;renderer.submit=&Submit;
    renderer.layer.Header.Type=ovrLayerType_EyeFov;
    NativeUIIPC::Frame frame{};frame.tick=1000;frame.enabled=NativeUIIPC::Enabled;frame.gameplay=1;
    Hands::TrackingFrame tracking{};tracking.present=tracking.mounted=true;
    tracking.head.tick=1000;tracking.head.orientationValid=tracking.head.positionValid=true;tracking.head.position[1]=1.7f;
    tracking.head.rotation[0]=tracking.head.rotation[4]=tracking.head.rotation[8]=1;
    for(unsigned side=0;side<2;++side){auto& h=tracking.hands[side];h.inputValid=true;h.pose=tracking.head;
        h.pose.position[0]=side?.23f:-.23f;h.pose.position[1]=1.25f;h.pose.position[2]=-.4f;}
    const float identity[4]={0,0,0,1};
    auto update=[&](bool active=true,bool actions=false,bool grip=true,DWORD now=1000){renderer.UpdateControlHints(frame,tracking,identity,now,active,actions,grip);};
    renderer.wristControlHints=false;update();Check(!creates&&!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"disabled setting prevents textures and both submitted hand hints");
    renderer.wristControlHints=true;update();
    Check(creates==2&&commits==2&&renderer.controlHints[0].visible&&renderer.controlHints[1].visible,"actual host uploads and commits separate left and right hints");
    for(unsigned side=0;side<2;++side){auto pixels=ReadPixels(renderer,side);unsigned clear=0,white=0;bool mono=true,premultiplied=true;
        for(auto px:pixels){const auto a=px>>24,r=(px>>16)&255,g=(px>>8)&255,b=px&255;clear+=px==0;white+=px==0xffffffffu;mono&=r==g&&g==b;premultiplied&=r<=a&&g<=a&&b<=a;}
        Check(clear>pixels.size()*3/4&&white>100&&mono&&premultiplied,"real committed hint pixels contain white text, clear space and valid premultiplied alpha");
        Check(Near(renderer.controlHints[side].layer.QuadSize.x,.30f)&&renderer.controlHints[side].layer.QuadPoseCenter.Position.y<1.19f,"compact hints sit below their physical hand instead of covering the held item");
    }
    Check(renderer.SubmitStereo(123),"both actual hint layers reach stereo submit");
    const auto rightPose=renderer.controlHints[1].layer.QuadPoseCenter.Position;const auto leftPose=renderer.controlHints[0].layer.QuadPoseCenter.Position;
    tracking.hands[0].pose.position[0]-=.1f;update();
    Check(Near(renderer.controlHints[0].layer.QuadPoseCenter.Position.x,leftPose.x-.1f)&&Near(renderer.controlHints[1].layer.QuadPoseCenter.Position.x,rightPose.x)&&commits==2,"left-only motion moves only its own quad and reuses cached GPU text");
    frame.ammo[0]={1,0x1234,7,12};update();
    Check(creates==4&&destroys==2&&commits==4&&renderer.controlHints[0].height==196&&renderer.controlHints[1].height==232,"equipping a left gun refreshes left fire and shared reload hints with correctly sized textures");
    update(false);Check(!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"focus loss immediately hides both hints");
    expectedLayers=1;Check(renderer.SubmitStereo(124),"hidden hints are removed from actual scene layer list");
    update();Check(renderer.controlHints[0].visible&&renderer.controlHints[1].visible,"focus recovery reuses fresh hand anchors");
    for(unsigned mode=0;mode<8;++mode){auto saved=frame;
        if(mode==0)frame.menuRoot=0x1234;
        if(mode==1)frame.briefing=1;
        if(mode==2)frame.enabled|=NativeUIIPC::Cinematic;
        if(mode==3)frame.enabled|=NativeUIIPC::Scope;
        if(mode==4)frame.enabled|=NativeUIIPC::Binocular;
        if(mode==5)frame.gameplay=0;
        if(mode==6){auto& a=frame.actions;a.valid=a.open=a.serial=a.total=a.count=1;std::wcscpy(a.caption[0],L"Cancel");}
        if(mode==7)frame.enabled|=NativeUIIPC::NativeWrist;
        update();Check(!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"native HUD, menu, animation, optical or action context removes existing hints");
        Check(renderer.SubmitStereo(125),"suppressed context submits no stale hint layer");frame=saved;
    }
    update(true,true);Check(!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"first raw held-Y sample hides hints before native action acknowledgement");
    tracking.hands[0].pose.positionValid=false;update();Check(!renderer.controlHints[0].visible&&renderer.controlHints[1].visible,"lost left tracking hides only that hand");
    tracking.hands[0].pose.positionValid=true;tracking.hands[0].pose.tick=899;update();Check(!renderer.controlHints[0].visible&&renderer.controlHints[1].visible,"expired left tracking cannot leave a floating hint");
    tracking.hands[0].pose.tick=1000;tracking.head.positionValid=false;update();Check(!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"lost HMD tracking hides both hand hints");
    tracking.head.positionValid=true;tracking.hands[0].pose.position[2]=.4f;update();Check(!renderer.controlHints[0].visible&&renderer.controlHints[1].visible,"a controller behind the viewer does not show a backwards floating label");
    tracking.hands[0].pose.position[2]=-.4f;tracking.hands[1].pose.position[0]=std::numeric_limits<float>::quiet_NaN();update();
    Check(renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"nonfinite controller coordinates cannot reach a compositor quad");
    tracking.hands[1].pose.position[0]=.23f;update(true,false,true,1251);Check(!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible,"stale UI and poses hide both labels during capture stalls");
    update();renderer.wristVisible=true;renderer.ammoPanel[0].visible=renderer.ammoPanel[1].visible=true;
    expectedLayers=6;Check(renderer.SubmitStereo(126),"maximum scene/status/ammo/two-hint layer list fits without overwriting its stack");
    renderer.wristVisible=false;renderer.HideAmmo();renderer.layer.Header.Flags=ovrLayerFlag_HeadLocked;
    expectedLayers=1;Check(renderer.SubmitStereo(127),"headlocked optic submission cannot include world-space hand hints");
    renderer.layer.Header.Flags=0;renderer.wristControlHints=false;update();
    Check(!renderer.controlHints[0].visible&&!renderer.controlHints[1].visible&&commits==4,"turning off hints hides already allocated layers without redraws");
    renderer.CloseControlHints();Check(chains.empty()&&creates==destroys,"all private hint swapchains and COM buffers are released");
    Check(!inputCalls&&!renderer.module&&!renderer.initialized,"fixture never sends input or initializes a headset runtime");
}
}
UINT WINAPI HintsFixtureSendInput(UINT,LPINPUT,int){++inputCalls;return 1;}
int main(){Configuration();Labels();Rendering();std::printf("Wrist control hints host: %u checks passed.\n",checks);}

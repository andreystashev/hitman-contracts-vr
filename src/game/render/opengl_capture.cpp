#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include "opengl_capture.hpp"
#include "opengl_stereo_math.hpp"
#include "swap_control.hpp"
#include "shared/graphics/opengl_gpu_producer.hpp"
#include <atomic>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <vector>
#include <limits>
#include <new>
#include <optional>

namespace OpenGLCapture {
namespace {
constexpr GLenum FBO=0x8D40,FBOBinding=0x8CA6,RBO=0x8D41,RBOBinding=0x8CA7;
constexpr GLenum DrawFramebuffer=0x8CA9;
constexpr GLenum Color=0x8CE0,DepthStencil=0x821A,Complete=0x8CD5;
using Gen=void(APIENTRY*)(GLsizei,GLuint*);
using Delete=void(APIENTRY*)(GLsizei,const GLuint*);
using Bind=void(APIENTRY*)(GLenum,GLuint);
using Storage=void(APIENTRY*)(GLenum,GLenum,GLsizei,GLsizei);
using Attach=void(APIENTRY*)(GLenum,GLenum,GLenum,GLuint);
using Check=GLenum(APIENTRY*)(GLenum);
Gen genFbo=nullptr,genRbo=nullptr;
Delete deleteFbo=nullptr,deleteRbo=nullptr;
Bind bindFbo=nullptr,bindRbo=nullptr;
Storage storage=nullptr;Attach attach=nullptr;Check check=nullptr;
Prepare prepare=nullptr;Publish publish=nullptr;Boundary boundary=nullptr;Log logger=nullptr;
std::atomic<bool> installed{false},enabled{false},hasContext{false},hasFbo{false};
std::atomic<bool> disableVSync{true};
std::atomic<bool> gpuEnabled{false};
bool (*gpuReady)()=nullptr;
// Lives as long as the injected DLL/process. Never call WGL/D3D destructors
// from DllMain or delete registrations belonging to a lost game context.
ContractsGPU::GLProducer& GPU(){static auto* value=new ContractsGPU::GLProducer;return *value;}
std::atomic<std::uint64_t> gpuCopies{0},gpuBusy{0},gpuFailures{0};
std::atomic<std::uint64_t> cpuReadbacks{0};
std::atomic<const char*> gpuReason{"disabled"};
using GetInterval=int(WINAPI*)();using SetInterval=BOOL(WINAPI*)(int);
GetInterval getInterval=nullptr;SetInterval setInterval=nullptr;
SwapControl::Policy swapPolicy;
std::atomic<std::uint64_t> presents{0},draws{0},replayed{0},pairs{0},panels{0},rejected{0},failures{0};
std::atomic<std::uint64_t> worldDraws{0},screenDraws{0},panelOverrides{0};
std::atomic<std::uint64_t> rasterDraws{0},frontPanels{0},emptyPanelsSkipped{0},originalDraws{0};
NativePerf::Metric captureTime,readbackTime,pixelTransformTime,callbackTime,replayTime,presentTime,frameInterval,gameTime,originalDrawTime;
std::uint64_t previousPresent=0,previousFrameEnd=0,panelSerial=0;
std::uint64_t captureReadTicks=0,captureTransformTicks=0,captureCallbackTicks=0;
struct Accumulate {
    std::uint64_t& total;std::uint64_t start=NativePerf::Now();
    explicit Accumulate(std::uint64_t& value):total(value){}
    ~Accumulate(){total+=NativePerf::Now()-start;}
};
struct CaptureSample {
    std::uint64_t start=NativePerf::Now();
    CaptureSample(){captureReadTicks=captureTransformTicks=captureCallbackTicks=0;}
    ~CaptureSample(){
        captureTime.Add(NativePerf::Microseconds(NativePerf::Now()-start));
        readbackTime.Add(NativePerf::Microseconds(captureReadTicks));
        pixelTransformTime.Add(NativePerf::Microseconds(captureTransformTicks));
        callbackTime.Add(NativePerf::Microseconds(captureCallbackTicks));
    }
};
bool SendFrame(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* data){
    Accumulate measure(captureCallbackTicks);return publish(eye,metadata,data);
}
std::atomic<bool> gammaLoaded{false};
OpenGLStereoMath::Gamma gamma;
SRWLOCK gammaLock=SRWLOCK_INIT;
std::atomic<unsigned> width{0},height{0};
HGLRC context=nullptr;DWORD renderThread=0;
GLuint framebuffers[2]{},colors[2]{},depths[2]{};
unsigned targetWidth=0,targetHeight=0;
View view{};bool viewReady=false,sceneDrawn=false,frameFailed=false;
GLuint immediateList=0;bool recording=false;
std::vector<std::uint8_t> raw,pixels;
// A native loading/movie update can draw GL_FRONT and flush without swapping.
// Track what received actual content rather than whichever draw buffer the
// game restores before presentation. Clear-only loading iterations retain the
// last complete XR panel instead of alternating it with an empty backbuffer.
struct Content {bool drawn=false,raster=false,fullRaster=false,world=false;};
Content frontContent{},backContent{};
GLenum lastContentBuffer=GL_BACK;

unsigned BufferMask(GLenum buffer){
    switch(buffer){
    case GL_FRONT:case GL_FRONT_LEFT:case GL_FRONT_RIGHT:return 1;
    case GL_BACK:case GL_BACK_LEFT:case GL_BACK_RIGHT:return 2;
    case GL_FRONT_AND_BACK:return 3;
    default:return 0;
    }
}

template<class T> bool Resolve(T& fn,const char* name) {
    const auto p=wglGetProcAddress(name);const auto value=reinterpret_cast<std::uintptr_t>(p);
    if(!p||value<=3||value==~std::uintptr_t(0))return false;
    fn=reinterpret_cast<T>(p);return true;
}
// All state touched by capture is restored on the same current context.
struct Scope {
    GLint framebuffer=0,renderbuffer=0,matrixMode=0;
    Scope() {
        glGetIntegerv(FBOBinding,&framebuffer);glGetIntegerv(RBOBinding,&renderbuffer);
        glGetIntegerv(GL_MATRIX_MODE,&matrixMode);
        glPushAttrib(GL_ALL_ATTRIB_BITS);glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
        glMatrixMode(GL_PROJECTION);glPushMatrix();glMatrixMode(GL_MODELVIEW);glPushMatrix();
    }
    ~Scope() {
        glMatrixMode(GL_MODELVIEW);glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();
        bindFbo(FBO,framebuffer);bindRbo(RBO,renderbuffer);
        glPopClientAttrib();glPopAttrib();glMatrixMode(matrixMode);
    }
};
// Indexed draws only change the owned draw target and eye matrices. Protect
// current vertex attributes, which a draw using arrays may leave unspecified.
// The read target, pixel-store state and matrix stacks stay untouched.
struct IndexedReplayState {
    const float* projection;
    const float* modelview;
    GLint matrixMode=GL_MODELVIEW;
    IndexedReplayState(const float* p,const float* mv):projection(p),modelview(mv) {
        if(projection)glGetIntegerv(GL_MATRIX_MODE,&matrixMode);
        glPushAttrib(GL_CURRENT_BIT);
    }
    ~IndexedReplayState(){
        if(projection){
            glMatrixMode(GL_PROJECTION);glLoadMatrixf(projection);
            glMatrixMode(GL_MODELVIEW);glLoadMatrixf(modelview);
            glMatrixMode(matrixMode);
        }
        bindFbo(DrawFramebuffer,0);
        glPopAttrib();
    }
};
bool Context() {
    const auto current=wglGetCurrentContext();if(!current)return false;
    if(current==context)return GetCurrentThreadId()==renderThread;
    // Context names are not portable. Never delete old-context names in a new
    // namespace. The driver frees them with the old game context.
    context=current;renderThread=GetCurrentThreadId();hasContext=true;hasFbo=false;
    if(!gammaLoaded){
        std::uint16_t ramp[3][256]{};
        if(GetDeviceGammaRamp(wglGetCurrentDC(),ramp)){
            AcquireSRWLockExclusive(&gammaLock);gamma.Set(&ramp[0][0]);gammaLoaded=true;ReleaseSRWLockExclusive(&gammaLock);
        }
    }
    getInterval=nullptr;setInterval=nullptr;
    Resolve(getInterval,"wglGetSwapIntervalEXT");Resolve(setInterval,"wglSwapIntervalEXT");
    std::memset(framebuffers,0,sizeof(framebuffers));std::memset(colors,0,sizeof(colors));std::memset(depths,0,sizeof(depths));
    targetWidth=targetHeight=0;viewReady=sceneDrawn=recording=false;immediateList=0;
    frontContent={};backContent={};previousPresent=previousFrameEnd=0;
    const bool ok=Resolve(genFbo,"glGenFramebuffers")&&Resolve(deleteFbo,"glDeleteFramebuffers")&&
        Resolve(bindFbo,"glBindFramebuffer")&&Resolve(genRbo,"glGenRenderbuffers")&&
        Resolve(deleteRbo,"glDeleteRenderbuffers")&&Resolve(bindRbo,"glBindRenderbuffer")&&
        Resolve(storage,"glRenderbufferStorage")&&Resolve(attach,"glFramebufferRenderbuffer")&&Resolve(check,"glCheckFramebufferStatus");
    if(logger){char message[256];std::snprintf(message,sizeof(message),"Native OpenGL context: %s; FBO entry points %s.",glGetString(GL_VERSION),ok?"available":"unavailable");logger(message);}
    if(!ok){bindFbo=nullptr;return false;}return true;
}
bool Targets(unsigned w,unsigned h) {
    if(!w||!h||w>VRIPC::kMaxWidth||h>VRIPC::kMaxHeight)return false;
    if(targetWidth==w&&targetHeight==h&&hasFbo)return true;
    GLint maximum=0;glGetIntegerv(0x84E8,&maximum);
    if(w>static_cast<unsigned>(maximum)||h>static_cast<unsigned>(maximum)){++failures;return false;}
    // CPU scratch is allocated lazily by Read, never just to create GPU eyes.
    Scope saved;
    deleteFbo(2,framebuffers);deleteRbo(2,colors);deleteRbo(2,depths);
    hasFbo=false;targetWidth=targetHeight=0;
    genFbo(2,framebuffers);genRbo(2,colors);genRbo(2,depths);
    for(unsigned eye=0;eye<2;++eye) {
        bindFbo(FBO,framebuffers[eye]);bindRbo(RBO,colors[eye]);storage(RBO,0x8058,w,h);
        attach(FBO,Color,RBO,colors[eye]);bindRbo(RBO,depths[eye]);storage(RBO,0x88F0,w,h);
        attach(FBO,DepthStencil,RBO,depths[eye]);
        glDrawBuffer(Color);glReadBuffer(Color);
        if(check(FBO)!=Complete){++failures;return false;}
        glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_TRUE);glStencilMask(~0u);
        glClearColor(0,0,0,1);glClearDepth(1);glClearStencil(0);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
    }
    targetWidth=w;targetHeight=h;width=w;height=h;hasFbo=true;
    return true;
}
bool DefaultTarget() {GLint current=0;glGetIntegerv(FBOBinding,&current);return current==0;}
bool Ready() {return enabled&&Context()&&bindFbo&&DefaultTarget();}
bool FullViewport(unsigned* w=nullptr,unsigned* h=nullptr,bool countRejected=true) {
    GLint viewport[4]{};glGetIntegerv(GL_VIEWPORT,viewport);
    // Reduced viewports belong to shadow/mirror passes, not the main camera.
    const auto dc=wglGetCurrentDC();RECT client{};
    if(!GetClientRect(WindowFromDC(dc),&client)||viewport[0]||viewport[1]||viewport[2]!=client.right||viewport[3]!=client.bottom){if(countRejected)++rejected;return false;}
    if(w)*w=viewport[2];if(h)*h=viewport[3];return true;
}
void ContentDrawn(bool raster=false,bool fullRaster=false){
    if(!Ready())return;
    // Native world geometry still belongs to the gameplay frame when camera
    // preparation fails. Replay's sceneDrawn flag alone cannot prove this.
    GLint buffer=GL_BACK;glGetIntegerv(GL_DRAW_BUFFER,&buffer);
    const auto mask=BufferMask(buffer);
    bool world=false;
    const bool needsWorld=(mask&1&&!frontContent.world)||(mask&2&&!backContent.world);
    if(needsWorld&&!raster&&glIsEnabled(GL_DEPTH_TEST)&&FullViewport(nullptr,nullptr,false)){
        float projection[16];glGetFloatv(GL_PROJECTION_MATRIX,projection);
        world=OpenGLStereoMath::Classify(projection,true)==OpenGLStereoMath::Pass::World;
    }
    for(auto* content:{(mask&1)?&frontContent:nullptr,(mask&2)?&backContent:nullptr})if(content){
        content->drawn=true;content->raster|=raster;content->fullRaster|=fullRaster;content->world|=world;
    }
    if(mask)lastContentBuffer=(mask&2)?GL_BACK:GL_FRONT;
}
bool FullRaster(GLsizei w,GLsizei h){
    RECT client{};
    if(!GetClientRect(WindowFromDC(wglGetCurrentDC()),&client)||client.right<=0||client.bottom<=0)return false;
    GLfloat position[4]{},zoomX=0,zoomY=0;
    glGetFloatv(GL_CURRENT_RASTER_POSITION,position);glGetFloatv(GL_ZOOM_X,&zoomX);glGetFloatv(GL_ZOOM_Y,&zoomY);
    const float endX=position[0]+w*zoomX,endY=position[1]+h*zoomY;
    if(!std::isfinite(position[0])||!std::isfinite(position[1])||!std::isfinite(endX)||!std::isfinite(endY))return false;
    constexpr float epsilon=.001f;
    if(std::fmin(position[0],endX)>epsilon||std::fmin(position[1],endY)>epsilon||
        std::fmax(position[0],endX)<client.right-epsilon||std::fmax(position[1],endY)<client.bottom-epsilon)return false;
    if(glIsEnabled(GL_SCISSOR_TEST)){
        GLint box[4]{};glGetIntegerv(GL_SCISSOR_BOX,box);
        if(box[0]>0||box[1]>0||double(box[0])+box[2]<client.right||double(box[1])+box[3]<client.bottom)return false;
    }
    return true;
}
bool RasterPanel(const Content& content){return !sceneDrawn&&!content.world&&content.fullRaster;}
bool PrepareScene() {
    unsigned w=0,h=0;if(!FullViewport(&w,&h))return false;
    if(viewReady)return view.scene&&!frameFailed;
    View next{};if(!prepare(next)||!next.scene)return false;
    if(!Targets(w,h)){frameFailed=true;return false;}
    view=next;viewReady=true;return true;
}
template<bool Indexed=false,class Draw> void Replay(Draw draw) {
    if(!Ready())return;
    NativePerf::Measure replayMeasure(replayTime);
    float projection[16],modelview[16];glGetFloatv(GL_PROJECTION_MATRIX,projection);
    if(!PrepareScene())return;
    const auto pass=OpenGLStereoMath::Classify(projection,glIsEnabled(GL_DEPTH_TEST)==GL_TRUE);
    const bool world=pass==OpenGLStereoMath::Pass::World;
    if(!Indexed||world)glGetFloatv(GL_MODELVIEW_MATRIX,modelview);
    std::optional<Scope> saved;
    std::optional<IndexedReplayState> indexedState;
    if constexpr(Indexed)indexedState.emplace(world?projection:nullptr,world?modelview:nullptr);
    else saved.emplace();
    const float farPlane=std::fabs(projection[10]+1.f)<1e-6f?std::numeric_limits<float>::infinity():projection[14]/(projection[10]+1.f);
    static bool projectionLogged=false;
    if(!projectionLogged&&logger){projectionLogged=true;char message[256];
        std::snprintf(message,sizeof(message),"OpenGL projection: x=%g y=%g z=%g w=%g depth=%g far=%g.",
            projection[0],projection[5],projection[10],projection[11],projection[14],farPlane);logger(message);}
    for(unsigned eye=0;eye<2;++eye) {
        if constexpr(Indexed)bindFbo(DrawFramebuffer,framebuffers[eye]);
        else {bindFbo(FBO,framebuffers[eye]);glDrawBuffer(Color);glReadBuffer(Color);}
        if(world){
            float p[16];if(!OpenGLStereoMath::Projection(p,view.eyes[eye].fov,view.nearUnits,farPlane)){frameFailed=true;++rejected;return;}
            const float ySign=projection[5]<0?-1.f:1.f;p[5]*=ySign;
            glMatrixMode(GL_PROJECTION);glLoadMatrixf(p);
            glMatrixMode(GL_MODELVIEW);glLoadIdentity();
            glTranslatef(-view.offsets[eye][0]*view.unitsPerMetre,-ySign*view.offsets[eye][1]*view.unitsPerMetre,-view.offsets[eye][2]*view.unitsPerMetre);
            glMultMatrixf(modelview);
        } else if constexpr(!Indexed) {
            // Fades, screen sprites and 2D compositing retain the projection
            // and raster placement supplied by the game. No fake IPD on glare.
            glMatrixMode(GL_PROJECTION);glLoadMatrixf(projection);
            glMatrixMode(GL_MODELVIEW);glLoadMatrixf(modelview);
        }
        draw();++replayed;
    }
    if(pass==OpenGLStereoMath::Pass::World)++worldDraws;else ++screenDraws;
    sceneDrawn=true;
}
void APIENTRY DrawElements(GLenum mode,GLsizei count,GLenum type,const void* indices) {
    ++draws;++originalDraws;
    {NativePerf::Measure measure(originalDrawTime);glDrawElements(mode,count,type,indices);}
    if(count>0)ContentDrawn();
    Replay<true>([&](){glDrawElements(mode,count,type,indices);});
}
void APIENTRY Begin(GLenum mode) {
    // A display list copies immediate-mode vertices, colors and UVs. Client
    // pointers are never retained across calls or game updates.
    if(Ready()) {
        if(PrepareScene()) {
            if(!immediateList)immediateList=glGenLists(1);
            if(immediateList){glNewList(immediateList,GL_COMPILE_AND_EXECUTE);recording=true;}
        }
    }
    glBegin(mode);
}
void APIENTRY End() {
    glEnd();++originalDraws;ContentDrawn();if(!recording)return;
    glEndList();recording=false;Replay([](){glCallList(immediateList);});
}
void APIENTRY Clear(GLbitfield mask) {
    glClear(mask);
    unsigned w=0,h=0;
    if(!Ready()||!FullViewport(&w,&h)||!Targets(w,h))return;
    if((mask&GL_COLOR_BUFFER_BIT)&&!glIsEnabled(GL_SCISSOR_TEST)){
        GLint buffer=GL_BACK;glGetIntegerv(GL_DRAW_BUFFER,&buffer);
        const auto buffers=BufferMask(buffer);
        if(buffers&1)frontContent={};if(buffers&2)backContent={};
    }
    Scope saved;
    for(unsigned eye=0;eye<2;++eye){bindFbo(FBO,framebuffers[eye]);glDrawBuffer(Color);glClear(mask);}
}
bool Read(unsigned w,unsigned h) {
    try{raw.resize(std::size_t(w)*h*4);pixels.resize(raw.size());}
    catch(const std::bad_alloc&){++failures;return false;}
    glPixelStorei(GL_PACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ROW_LENGTH,0);glPixelStorei(GL_PACK_SKIP_ROWS,0);glPixelStorei(GL_PACK_SKIP_PIXELS,0);
    glPixelStorei(GL_PACK_SWAP_BYTES,GL_FALSE);glPixelStorei(GL_PACK_LSB_FIRST,GL_FALSE);
    {Accumulate measure(captureReadTicks);++cpuReadbacks;glReadPixels(0,0,w,h,0x80E1,GL_UNSIGNED_BYTE,raw.data());}
    Accumulate transform(captureTransformTicks);
    if(!OpenGLStereoMath::FlipBGRA(pixels.data(),raw.data(),w,h))return false;
    AcquireSRWLockShared(&gammaLock);gamma.Apply(pixels.data(),std::size_t(w)*h);ReleaseSRWLockShared(&gammaLock);
    return true;
}
bool Panel(const View& completed,HDC dc,GLenum buffer){
    CaptureSample measure;
    RECT client{};
    if(!GetClientRect(WindowFromDC(dc),&client)||client.right<=0||client.bottom<=0||client.right>8192||client.bottom>8192)return false;
    bindFbo(FBO,0);glReadBuffer(buffer);
    GPU().CPU(0);GPU().CPU(1);
    if(!Read(client.right,client.bottom))return false;
    auto metadata=completed.eyes[0];metadata.width=client.right;metadata.height=client.bottom;metadata.stride=metadata.width*4;
    metadata.frameId=++panelSerial;
    const bool left=SendFrame(0,metadata,pixels.data());const bool right=SendFrame(1,metadata,pixels.data());
    if(left&&right){++panels;return true;}++failures;return false;
}
void FrameStart(std::uint64_t now=NativePerf::Now()){
    if(previousPresent&&now>=previousPresent)frameInterval.Add(NativePerf::Microseconds(now-previousPresent));
    if(previousFrameEnd&&now>=previousFrameEnd)gameTime.Add(NativePerf::Microseconds(now-previousFrameEnd));
    previousPresent=now;
}
void FrameEnd(){
    viewReady=sceneDrawn=frameFailed=false;frontContent={};backContent={};
    if(boundary)boundary();previousFrameEnd=NativePerf::Now();
}
void APIENTRY DrawPixels(GLsizei w,GLsizei h,GLenum format,GLenum type,const void* data){
    {NativePerf::Measure measure(originalDrawTime);glDrawPixels(w,h,format,type,data);}
    if(w<=0||h<=0||!Ready())return;
    GLboolean valid=GL_FALSE;glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID,&valid);
    if(valid){++rasterDraws;ContentDrawn(true,FullRaster(w,h));}
}
void APIENTRY Flush(){
    const auto start=NativePerf::Now();glFlush();const auto nativeTicks=NativePerf::Now()-start;
    // Read only an explicitly authorized native panel, and only after real
    // front-buffer raster content. Helper readback flushes are not frames.
    if(!Ready()||!frontContent.drawn||!frontContent.raster)return;
    View completed{};if(!prepare(completed)||completed.scene)return;
    if(completed.rasterOnly&&!RasterPanel(frontContent))return;
    bool published=false;++presents;FrameStart(start);
    {Scope saved;published=Panel(completed,wglGetCurrentDC(),GL_FRONT);}
    presentTime.Add(NativePerf::Microseconds(nativeTicks));
    if(published)++frontPanels;FrameEnd();
}
BOOL WINAPI GammaRamp(HDC dc,void* ramp) {
    if(ramp){
        AcquireSRWLockExclusive(&gammaLock);gamma.Set(static_cast<const std::uint16_t*>(ramp));gammaLoaded=true;ReleaseSRWLockExclusive(&gammaLock);
    }
    return SetDeviceGammaRamp(dc,ramp);
}
BOOL WINAPI Swap(HDC dc) {
    ++presents;
    FrameStart();
    if(Context()&&wglGetCurrentDC()==dc&&getInterval&&setInterval)
        swapPolicy.Step(reinterpret_cast<std::uintptr_t>(WindowFromDC(dc)),true,enabled&&disableVSync,getInterval(),
            [](int interval){return setInterval(interval)!=FALSE;});
    if(Ready()) {
        Scope saved;
        // Cinema/menu ownership may change after the first perspective draw.
        // The completed native panel takes priority over cached scene draws.
        View completed{};const bool current=prepare(completed);
        if(current&&completed.scene&&sceneDrawn&&viewReady&&!frameFailed) {
            CaptureSample measure;
            bool ok=true;
            for(unsigned eye=0;eye<2;++eye) {
                bindFbo(FBO,framebuffers[eye]);glReadBuffer(Color);
                auto metadata=view.eyes[eye];metadata.width=targetWidth;metadata.height=targetHeight;metadata.stride=targetWidth*4;
                if(gpuEnabled&&gpuReady&&gpuReady()){
                    OpenGLStereoMath::Gamma currentGamma;
                    AcquireSRWLockShared(&gammaLock);currentGamma=gamma;ReleaseSRWLockShared(&gammaLock);
                    const auto result=GPU().Try(eye,metadata,currentGamma.lut);
                    gpuCopies=GPU().copies;gpuBusy=GPU().busy;gpuFailures=GPU().failures;gpuReason=GPU().reason;
                    if(result==ContractsGPU::Result::Published){ok=SendFrame(eye,metadata,nullptr)&&ok;continue;}
                    if(result==ContractsGPU::Result::Busy){ok=false;continue;}
                } else gpuReason=gpuEnabled?"waiting_for_vr_host":"disabled";
                GPU().CPU(eye);
                if(!Read(targetWidth,targetHeight)){ok=false;break;}
                ok=SendFrame(eye,metadata,pixels.data())&&ok;
            }
            if(ok)++pairs;else ++failures;
        } else {
            if(current&&!completed.scene&&(frontContent.drawn||backContent.drawn)) {
                const auto buffer=(lastContentBuffer==GL_FRONT&&frontContent.drawn)||!backContent.drawn?GL_FRONT:GL_BACK;
                const auto& content=buffer==GL_FRONT?frontContent:backContent;
                if(!completed.rasterOnly||RasterPanel(content)){
                    if(sceneDrawn)++panelOverrides;
                    Panel(completed,dc,buffer);
                } else ++emptyPanelsSkipped;
            } else if(current&&!completed.scene){
                ++emptyPanelsSkipped;
            } else if(!sceneDrawn)++rejected;
        }
    }
    BOOL result=FALSE;{NativePerf::Measure measure(presentTime);result=SwapBuffers(dc);}
    FrameEnd();return result;
}
struct Patch {void** slot;void* before;void* after;};
bool Write(const Patch& patch,bool restore=false) {
    DWORD previous=0;if(!VirtualProtect(patch.slot,sizeof(void*),PAGE_READWRITE,&previous))return false;
    InterlockedExchangePointer(patch.slot,restore?patch.before:patch.after);
    DWORD ignored=0;VirtualProtect(patch.slot,sizeof(void*),previous,&ignored);return true;
}
}
bool Install(Prepare p,Publish sink,Boundary b,Log log) {
    if(installed||!p||!sink||!b)return false;
    const auto base=reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
    const auto dos=reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    auto imports=reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base+nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    std::vector<Patch> patches;unsigned required=0;
    for(;imports->Name;++imports) {
        const auto module=reinterpret_cast<const char*>(base+imports->Name);
        if(_stricmp(module,"OPENGL32.dll")&&_stricmp(module,"GDI32.dll"))continue;
        if(!imports->OriginalFirstThunk)return false;
        auto names=reinterpret_cast<IMAGE_THUNK_DATA*>(base+imports->OriginalFirstThunk);
        auto slots=reinterpret_cast<IMAGE_THUNK_DATA*>(base+imports->FirstThunk);
        for(;names->u1.AddressOfData;++names,++slots) {
            if(IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))continue;
            const auto name=reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base+names->u1.AddressOfData)->Name;
            void* hook=nullptr;
            if(!std::strcmp(name,"glDrawElements")){hook=reinterpret_cast<void*>(&DrawElements);required|=1;}
            if(!std::strcmp(name,"glBegin")){hook=reinterpret_cast<void*>(&Begin);required|=2;}
            if(!std::strcmp(name,"glEnd")){hook=reinterpret_cast<void*>(&End);required|=4;}
            if(!std::strcmp(name,"glClear")){hook=reinterpret_cast<void*>(&Clear);required|=8;}
            if(!std::strcmp(name,"SwapBuffers")){hook=reinterpret_cast<void*>(&Swap);required|=16;}
            if(!std::strcmp(name,"SetDeviceGammaRamp"))hook=reinterpret_cast<void*>(&GammaRamp);
            if(!std::strcmp(name,"glDrawPixels"))hook=reinterpret_cast<void*>(&DrawPixels);
            if(!std::strcmp(name,"glFlush"))hook=reinterpret_cast<void*>(&Flush);
            if(hook){auto slot=reinterpret_cast<void**>(&slots->u1.Function);patches.push_back({slot,*slot,hook});}
        }
    }
    if(required!=31)return false;
    prepare=p;publish=sink;boundary=b;logger=log;
    unsigned done=0;
    for(;done<patches.size();++done)if(!Write(patches[done]))break;
    if(done!=patches.size()){while(done)Write(patches[--done],true);return false;}
    installed=true;return true;
}
void SetEnabled(bool value){enabled=value;}
void SetDisableVSync(bool value){disableVSync=value;}
void SetGPUEnabled(bool value){gpuEnabled=value;}
void SetGPUReady(bool(*value)()){gpuReady=value;}
Stats Snapshot() {
    Stats s;s.installed=installed;s.enabled=enabled;s.context=hasContext;s.framebuffers=hasFbo;
    s.presents=presents;s.draws=draws;s.replayed=replayed;s.pairs=pairs;s.panels=panels;s.rejected=rejected;s.failures=failures;
    s.worldDraws=worldDraws;s.screenDraws=screenDraws;s.panelOverrides=panelOverrides;s.gammaLoaded=gammaLoaded;
    s.rasterDraws=rasterDraws;s.frontPanels=frontPanels;s.emptyPanelsSkipped=emptyPanelsSkipped;s.originalDraws=originalDraws;
    s.captureTime=captureTime.Snapshot();s.readbackTime=readbackTime.Snapshot();s.callbackTime=callbackTime.Snapshot();
    s.pixelTransformTime=pixelTransformTime.Snapshot();
    s.replayTime=replayTime.Snapshot();s.presentTime=presentTime.Snapshot();
    s.frameInterval=frameInterval.Snapshot();s.gameTime=gameTime.Snapshot();s.originalDrawTime=originalDrawTime.Snapshot();
    s.gpuRequested=gpuEnabled;s.gpuCopies=gpuCopies;s.gpuBusy=gpuBusy;s.gpuFailures=gpuFailures;s.gpuReason=gpuReason;
    s.cpuReadbacks=cpuReadbacks;
    s.width=width;s.height=height;return s;
}
}

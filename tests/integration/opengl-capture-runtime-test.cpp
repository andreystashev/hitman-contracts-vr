#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include "game/render/opengl_capture.hpp"
#include "game/render/opengl_stereo_math.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cstring>
#include "opengl-gpu-test-control.hpp"

namespace {
bool scene=true,rasterOnly=false;unsigned published=0,boundaries=0;std::uint64_t pairId=10;
unsigned gpuPublished=0;
VRIPC::EyeMetadata metadata[2]{};std::vector<unsigned char> images[2];
bool Prepare(OpenGLCapture::View& view) {
    view.scene=scene;view.rasterOnly=rasterOnly;view.nearUnits=1;
    for(unsigned eye=0;eye<2;++eye) {
        view.offsets[eye][0]=eye?.032f:-.032f;
        auto& m=view.eyes[eye];m.poseValid=scene?VRIPC::kSceneFrame:VRIPC::kUiFrame;
        m.frameId=pairId*2+eye;m.headOrientation[3]=1;m.tick=1234;
        for(float& side:m.fov)side=1;
    }
    return true;
}
bool Publish(unsigned eye,const VRIPC::EyeMetadata& m,const unsigned char* pixels) {
    ++published;metadata[eye]=m;if(pixels)images[eye].assign(pixels,pixels+std::size_t(m.stride)*m.height);else ++gpuPublished;return true;
}
void Boundary(){++boundaries;}
void Log(const char* message){std::puts(message);}
double RedCenter(unsigned eye) {
    double sum=0,count=0;const auto& m=metadata[eye];
    for(unsigned y=0;y<m.height;++y)for(unsigned x=0;x<m.width;++x) {
        const auto pixel=images[eye].data()+y*m.stride+x*4;
        if(pixel[2]>200&&pixel[1]<20&&pixel[0]<20){sum+=x;++count;}
    }
    assert(count>30);return sum/count;
}
double YellowCenter(unsigned eye){
    double sum=0,count=0;const auto& m=metadata[eye];
    for(unsigned y=0;y<m.height;++y)for(unsigned x=0;x<m.width;++x){
        const auto* p=images[eye].data()+y*m.stride+x*4;
        if(p[2]>250&&p[1]>250&&p[0]<20){sum+=x;++count;}
    }
    assert(count>20);return sum/count;
}
void ScreenSprite(){
    // Native screen-space glare can retain a perspective matrix. Giving it
    // an eye translation would move it tens of pixels relative to the frame.
    glDisable(GL_DEPTH_TEST);glColor4f(1,1,0,1);
    glBegin(GL_QUADS);glVertex3f(6,5,-10);glVertex3f(8,5,-10);glVertex3f(8,7,-10);glVertex3f(6,7,-10);glEnd();
}
void Fade(){
    glMatrixMode(GL_PROJECTION);glLoadIdentity();glOrtho(-1,1,-1,1,-1,1);
    glMatrixMode(GL_MODELVIEW);glLoadIdentity();glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);glColor4f(0,1,0,.5f);
    glBegin(GL_QUADS);glVertex3f(-1,-1,0);glVertex3f(1,-1,0);glVertex3f(1,1,0);glVertex3f(-1,1,0);glEnd();
    glDisable(GL_BLEND);
}
void Raster(unsigned w,unsigned h,unsigned char r,unsigned char g,unsigned char b,
    float x=-1,float y=-1,float zoomX=1,float zoomY=1){
    std::vector<unsigned char> rgba(std::size_t(w)*h*4);
    for(std::size_t i=0;i<rgba.size();i+=4){rgba[i]=r;rgba[i+1]=g;rgba[i+2]=b;rgba[i+3]=255;}
    glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDisable(GL_TEXTURE_2D);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    glPixelZoom(zoomX,zoomY);glRasterPos2f(x,y);glDrawPixels(w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
}
void Draw(unsigned w,unsigned h,bool inverted=false) {
    glViewport(0,0,w,h);glDisable(GL_SCISSOR_TEST);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);
    glClearColor(.05f,.1f,.15f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    float p[16];const float fov[]={1,1,1,1};assert(OpenGLStereoMath::Projection(p,fov,1,inverted?INFINITY:1000));if(inverted)p[5]=-p[5];
    glMatrixMode(GL_PROJECTION);glLoadMatrixf(p);glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    const float vertices[]={-25,-20,-100,25,-20,-100,0,30,-100};const unsigned short indices[]={0,1,2};
    glEnableClientState(GL_VERTEX_ARRAY);glVertexPointer(3,GL_FLOAT,0,vertices);glColor3f(1,0,0);
    glPixelStorei(GL_PACK_ALIGNMENT,8);glReadBuffer(GL_FRONT);glMatrixMode(GL_TEXTURE);
    glDrawElements(GL_TRIANGLES,3,GL_UNSIGNED_SHORT,indices);
    GLint alignment=0,read=0,mode=0;
    glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);assert(alignment==8);
    glGetIntegerv(GL_READ_BUFFER,&read);assert(read==GL_FRONT);
    glGetIntegerv(GL_MATRIX_MODE,&mode);assert(mode==GL_TEXTURE);
    glReadBuffer(GL_BACK);glMatrixMode(GL_MODELVIEW);
    float after[16];glGetFloatv(GL_PROJECTION_MATRIX,after);assert(!std::memcmp(after,p,sizeof(p)));
    // A later, larger blue triangle is behind the red surface in both eyes.
    const float behind[]={-50,-40,-200,50,-40,-200,0,60,-200};glVertexPointer(3,GL_FLOAT,0,behind);glColor3f(0,0,1);
    glDrawElements(GL_TRIANGLES,3,GL_UNSIGNED_SHORT,indices);
    glDisableClientState(GL_VERTEX_ARRAY);
    glColor3f(0,1,0);glBegin(GL_TRIANGLES);glVertex3f(45,35,-100);glVertex3f(65,35,-100);glVertex3f(55,55,-100);glEnd();
    assert(glGetError()==GL_NO_ERROR);
}
}
int main(int argc,char** argv) {
    assert(argc==2||argc==3);
    const auto instance=GetModuleHandleW(nullptr);WNDCLASSW klass{};klass.hInstance=instance;klass.lpfnWndProc=DefWindowProcW;klass.lpszClassName=L"ContractsGLTest";klass.style=CS_OWNDC;
    assert(RegisterClassW(&klass));
    const auto window=CreateWindowW(klass.lpszClassName,L"Contracts OpenGL test",WS_POPUP,0,0,320,240,nullptr,nullptr,instance,nullptr);assert(window);
    const auto dc=GetDC(window);PIXELFORMATDESCRIPTOR format{};format.nSize=sizeof(format);format.nVersion=1;
    format.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;format.iPixelType=PFD_TYPE_RGBA;format.cColorBits=32;format.cDepthBits=24;format.cStencilBits=8;
    const int index=ChoosePixelFormat(dc,&format);assert(index&&SetPixelFormat(dc,index,&format));
    auto context=wglCreateContext(dc);assert(context&&wglMakeCurrent(dc,context));
    const auto dll=LoadLibraryA(argv[1]);assert(dll);
    const auto install=reinterpret_cast<decltype(&OpenGLCapture::Install)>(GetProcAddress(dll,"GLInstall"));
    const auto enable=reinterpret_cast<decltype(&OpenGLCapture::SetEnabled)>(GetProcAddress(dll,"GLEnable"));
    const auto readStats=reinterpret_cast<void(*)(OpenGLCapture::Stats*)>(GetProcAddress(dll,"GLStats"));
    auto stats=[&](){OpenGLCapture::Stats result;readStats(&result);return result;};
    assert(install&&enable&&readStats&&install(Prepare,Publish,Boundary,Log));enable(true);
    Draw(320,240);assert(SwapBuffers(dc));assert(published==2&&boundaries==1);
    assert(metadata[0].frameId==20&&metadata[1].frameId==21&&metadata[0].tick==metadata[1].tick);
    assert(metadata[0].width==320&&metadata[1].height==240);
    assert(RedCenter(0)>RedCenter(1)+5);assert(stats().pairs==1&&stats().replayed==6);
    GLint alignment=0;glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);assert(alignment==8);assert(glGetError()==GL_NO_ERROR);
    // Fresh color/depth on the next game frame; resize reallocates both eyes.
    ++pairId;assert(SetWindowPos(window,nullptr,0,0,400,300,SWP_NOMOVE|SWP_NOZORDER));
    Draw(400,300);assert(SwapBuffers(dc));assert(published==4&&metadata[0].width==400&&stats().pairs==2);
    scene=false;Raster(400,300,0,0,255);assert(SwapBuffers(dc));
    assert(published==6&&metadata[0].poseValid==VRIPC::kUiFrame&&images[0]==images[1]&&images[0][0]>250);
    enable(false);glClear(GL_COLOR_BUFFER_BIT);assert(SwapBuffers(dc));assert(published==6);
    enable(true);scene=true;
    assert(wglMakeCurrent(nullptr,nullptr)&&wglDeleteContext(context));context=wglCreateContext(dc);assert(context&&wglMakeCurrent(dc,context));
    Draw(400,300,true);assert(SwapBuffers(dc));
    double greenY=0,greenCount=0;for(unsigned y=0;y<300;++y)for(unsigned x=0;x<400;++x){const auto* pixel=images[0].data()+(y*400+x)*4;if(pixel[1]>200&&pixel[0]<20&&pixel[2]<20){greenY+=y;++greenCount;}}
    assert(greenCount>20&&greenY/greenCount>150);
    assert(stats().pairs==3&&published==8&&glGetError()==GL_NO_ERROR);
    ++pairId;Draw(400,300);ScreenSprite();assert(SwapBuffers(dc));assert(published==10);
    assert(std::fabs(YellowCenter(0)-YellowCenter(1))<.1&&stats().screenDraws>=1);
    const auto backgroundGreen=images[0][1];
    ++pairId;Draw(400,300);Fade();assert(SwapBuffers(dc));assert(published==12);
    assert(images[0][1]>backgroundGreen&&images[0][1]==images[1][1]&&stats().screenDraws>=2);
    // A cutscene starts after perspective world draws during this same frame.
    // It must replace the cached eye view at presentation, including its kind.
    Draw(400,300);scene=false;assert(SwapBuffers(dc));assert(published==14);
    assert(metadata[0].poseValid==VRIPC::kUiFrame&&images[0]==images[1]&&stats().panelOverrides==1);
    scene=true;++pairId;Draw(400,300);assert(SwapBuffers(dc));assert(published==16&&metadata[0].poseValid==VRIPC::kSceneFrame);
    // Native video/loading raster updates can target FRONT, restore BACK and
    // call Flush without SwapBuffers. Capture actual content, not BACK clear.
    scene=false;glDrawBuffer(GL_FRONT);Raster(400,300,0,0,255);
    glDrawBuffer(GL_BACK);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glFlush();
    assert(published==18&&metadata[0].poseValid==VRIPC::kUiFrame&&images[0]==images[1]&&images[0][0]>250);
    assert(stats().frontPanels==1&&stats().rasterDraws>=2);
    const auto video=images[0];const auto videoId=metadata[0].frameId;
    assert(SwapBuffers(dc));assert(published==18&&images[0]==video&&metadata[0].frameId==videoId&&stats().emptyPanelsSkipped>=1);
    // Another front-only movie frame must get a fresh nonzero frame ID.
    glDrawBuffer(GL_FRONT);Raster(400,300,255,0,0);glFlush();glDrawBuffer(GL_BACK);
    assert(published==20&&metadata[0].frameId>videoId&&images[0][2]>250&&stats().frontPanels==2);
    glClear(GL_COLOR_BUFFER_BIT);assert(SwapBuffers(dc));assert(published==20);
    scene=true;++pairId;Draw(400,300);assert(SwapBuffers(dc));assert(published==22&&metadata[0].poseValid==VRIPC::kSceneFrame);
    // A loading transition may have a gameplay OSD but no camera yet. Its
    // explicit raster-only lease cannot promote ordinary untracked geometry.
    scene=false;rasterOnly=true;Draw(400,300);assert(SwapBuffers(dc));assert(published==22);
    Raster(400,300,0,0,255);assert(SwapBuffers(dc));assert(published==24&&metadata[0].poseValid==VRIPC::kUiFrame);
    scene=true;rasterOnly=false;++pairId;Draw(400,300);
    scene=false;rasterOnly=true;Raster(400,300,255,0,0);assert(SwapBuffers(dc));assert(published==24);
    glDrawBuffer(GL_FRONT);Raster(400,300,0,0,255);glFlush();glDrawBuffer(GL_BACK);assert(published==26);
    scene=true;rasterOnly=false;++pairId;Draw(400,300);assert(SwapBuffers(dc));assert(published==28);
    // A missing camera can prevent replay while the native gameplay world is
    // still drawn. Neither a tiny overlay nor a full raster may claim it.
    scene=false;rasterOnly=true;
    const auto retained=images[0];const auto retainedId=metadata[0].frameId;const auto beforeFallback=published;
    Draw(400,300);Raster(1,1,0,0,255);assert(SwapBuffers(dc));assert(published==beforeFallback);
    Draw(400,300);Raster(400,300,0,0,255);assert(SwapBuffers(dc));assert(published==beforeFallback);
    // Raster-only ownership requires coverage of the whole client, including
    // raster position, pixel zoom and scissor. Retain the last complete eyes.
    glClear(GL_COLOR_BUFFER_BIT);Raster(1,1,0,0,255);assert(SwapBuffers(dc));assert(published==beforeFallback);
    Raster(400,300,0,0,255,-.5f,-1);assert(SwapBuffers(dc));assert(published==beforeFallback);
    Raster(400,300,0,0,255,-1,-1,.5f,.5f);assert(SwapBuffers(dc));assert(published==beforeFallback);
    glEnable(GL_SCISSOR_TEST);glScissor(0,0,200,150);Raster(400,300,0,0,255);
    assert(SwapBuffers(dc));glDisable(GL_SCISSOR_TEST);assert(published==beforeFallback);
    assert(images[0]==retained&&metadata[0].frameId==retainedId);
    Raster(200,150,0,0,255,-1,-1,2,2);assert(SwapBuffers(dc));
    assert(published==beforeFallback+2&&images[0]==images[1]&&images[0][0]>250);
    Raster(400,300,255,0,0,1,1,-1,-1);assert(SwapBuffers(dc));
    assert(published==beforeFallback+4&&images[0][2]>250);
    // The same ownership guard applies to FRONT+Flush with no SwapBuffers.
    glDrawBuffer(GL_FRONT);Draw(400,300);Raster(400,300,0,0,255);glFlush();assert(published==beforeFallback+4);
    glClear(GL_COLOR_BUFFER_BIT);Raster(1,1,0,0,255);glFlush();assert(published==beforeFallback+4);
    Raster(400,300,0,0,255);glFlush();assert(published==beforeFallback+6);
    glDrawBuffer(GL_BACK);assert(SwapBuffers(dc));assert(published==beforeFallback+6);
    // Explicit menu/cinema ownership still accepts letterbox raster panels.
    rasterOnly=false;glDrawBuffer(GL_FRONT);Raster(400,150,0,255,0);glFlush();glDrawBuffer(GL_BACK);
    assert(published==beforeFallback+8&&metadata[0].poseValid==VRIPC::kUiFrame);
    assert(glGetError()==GL_NO_ERROR);
    const auto metrics=stats();
    assert(metrics.captureTime.count==metrics.pairs+metrics.panels&&metrics.readbackTime.count==metrics.captureTime.count&&metrics.callbackTime.count==metrics.captureTime.count&&metrics.pixelTransformTime.count==metrics.captureTime.count);
    assert(metrics.presentTime.count==metrics.presents&&metrics.replayTime.count>0&&metrics.frameInterval.count>0&&metrics.gameTime.count>0&&metrics.originalDraws>0);
    if(argc==3){
        const auto gpu=reinterpret_cast<void(*)(bool)>(GetProcAddress(dll,"GLGPU"));assert(gpu);
        wchar_t name[100];ContractsGPUTest::Name(name,GetCurrentProcessId());
        HANDLE controlMap=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(ContractsGPUTest::Control),name);assert(controlMap);
        auto* control=static_cast<ContractsGPUTest::Control*>(MapViewOfFile(controlMap,FILE_MAP_ALL_ACCESS,0,0,sizeof(ContractsGPUTest::Control)));assert(control);
        std::memset(control,0,sizeof(*control));control->width=400;control->height=300;control->reference=1;
        scene=true;rasterOnly=false;++pairId;Draw(400,300);assert(SwapBuffers(dc));
        for(unsigned eye=0;eye<2;++eye)std::memcpy(control->pixels[eye],images[eye].data(),images[eye].size());
        gpu(true);++pairId;Draw(400,300);assert(SwapBuffers(dc)); // create optional side channel; CPU fallback without a host
        ContractsGPU::Name(name,100,GetCurrentProcessId());HANDLE gpuMap=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(gpuMap);
        auto* side=static_cast<ContractsGPU::Shared*>(MapViewOfFile(gpuMap,FILE_MAP_ALL_ACCESS,0,0,sizeof(ContractsGPU::Shared)));assert(side);
        wchar_t consumer[MAX_PATH];assert(MultiByteToWideChar(CP_ACP,0,argv[2],-1,consumer,MAX_PATH));
        wchar_t command[2048];swprintf(command,2048,L"\"%ls\" %lu",consumer,GetCurrentProcessId());
        STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
        assert(CreateProcessW(consumer,command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process));CloseHandle(process.hThread);
        ContractsGPUTest::Until([&]{return ContractsGPU::Atomic(side->consumerEnabled)!=0;});
        const auto reads=stats().cpuReadbacks;
        ++pairId;control->pair=pairId;Draw(400,300);assert(SwapBuffers(dc));
        assert(gpuPublished==2&&stats().gpuCopies==2&&stats().cpuReadbacks==reads&&glGetError()==GL_NO_ERROR);
        InterlockedExchange(&control->command,1);ContractsGPUTest::Until([&]{return ContractsGPU::Atomic(control->ack)==1;});
        // The native menu immediately switches back to CPU capture.
        scene=false;Raster(400,300,0,0,255);assert(SwapBuffers(dc));assert(stats().cpuReadbacks>reads&&metadata[0].poseValid==VRIPC::kUiFrame);
        InterlockedExchange(&control->command,3);ContractsGPUTest::Until([&]{return ContractsGPU::Atomic(control->done)!=0;});
        assert(WaitForSingleObject(process.hProcess,15000)==WAIT_OBJECT_0);DWORD code=1;GetExitCodeProcess(process.hProcess,&code);assert(code==0);CloseHandle(process.hProcess);
        gpu(false);UnmapViewOfFile(side);CloseHandle(gpuMap);UnmapViewOfFile(control);CloseHandle(controlMap);
        std::puts("Integrated OpenGL replay -> x64 GPU consumer: both eyes match CPU reference byte-for-byte; zero scene readbacks; menu CPU fallback passed.");
    }
    assert(wglMakeCurrent(nullptr,nullptr)&&wglDeleteContext(context));ReleaseDC(window,dc);DestroyWindow(window);
    std::puts("OpenGL real-context replay: stereo/depth/state, raster movie FRONT+Flush, raster ownership/zoom/scissor, clear-only loading retention, screen/fade/cinematic transitions, resize and timing passed.");
}

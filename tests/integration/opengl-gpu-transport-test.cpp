#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "shared/graphics/gpu_frame_consumer.hpp"
#include "opengl-gpu-test-control.hpp"
#if !defined(_WIN64)
#include "shared/graphics/opengl_gpu_producer.hpp"
#endif

using namespace ContractsGPU;
using ContractsGPUTest::Control;
using ContractsGPUTest::Until;
constexpr LONG PauseHeartbeat=4;
static void TestName(wchar_t* name,DWORD pid){ContractsGPUTest::Name(name,pid);}
static unsigned char Channel(unsigned x,unsigned y,unsigned c){return static_cast<unsigned char>(x*13+y*7+c*61);}
static unsigned char Gamma(unsigned c,unsigned i){return static_cast<unsigned char>((i*(c*2+1)+c*37)^0x5a);}
#if defined(_WIN64)
void Check(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* texture,const VRIPC::EyeMetadata& meta,Control& control,unsigned eye){
    assert(meta.width==control.width&&meta.height==control.height&&meta.frameId==control.pair*2+eye);
    D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);desc.BindFlags=desc.MiscFlags=0;
    desc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;
    Object<ID3D11Texture2D> destination,read;
    assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,destination.Put())));
    assert(CopyTo(context,destination.p,texture));
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,read.Put())));
    context->CopyResource(read.p,destination.p);D3D11_MAPPED_SUBRESOURCE mapped{};
    assert(SUCCEEDED(context->Map(read.p,0,D3D11_MAP_READ,0,&mapped)));
    for(unsigned y=0;y<meta.height;++y)for(unsigned x=0;x<meta.width;++x){
        const auto* pixel=static_cast<const unsigned char*>(mapped.pData)+y*mapped.RowPitch+x*4;
        const unsigned sourceY=meta.height-y-1;
        const unsigned char expected[]={Gamma(2,Channel(x,sourceY,2)),Gamma(1,Channel(x,sourceY,1)),Gamma(0,Channel(x,sourceY,0)),255};
        const auto* reference=control.reference?control.pixels[eye]+(y*meta.width+x)*4:expected;
        if(std::memcmp(pixel,reference,4)){
            std::fprintf(stderr,"Pixel mismatch eye=%u frame=%llu at %u,%u: BGRA=%u,%u,%u,%u expected=%u,%u,%u,%u\n",eye,
                static_cast<unsigned long long>(meta.frameId),x,y,pixel[0],pixel[1],pixel[2],pixel[3],reference[0],reference[1],reference[2],reference[3]);
            std::abort();
        }
    }
    context->Unmap(read.p,0);
}
int wmain(int argc,wchar_t** argv){
    assert(argc==2);const DWORD pid=std::wcstoul(argv[1],nullptr,10);wchar_t name[100];TestName(name,pid);
    const auto handle=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);assert(handle);
    auto* control=static_cast<Control*>(MapViewOfFile(handle,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(control);
    Object<ID3D11Device> device;Object<ID3D11DeviceContext> context;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,context.Put())));
    Consumer consumer;bool accepted[2]{};std::uint64_t pair=0;const auto started=GetTickCount();
    while(Atomic(control->command)!=3){
        assert(GetTickCount()-started<40000);
        const auto command=Atomic(control->command);
        if(command==PauseHeartbeat){
            InterlockedIncrement(&control->ack);
            Until([&]{return Atomic(control->command)!=PauseHeartbeat;});
            continue;
        }
        consumer.Tick(pid,device.p);
        if(command==1){
            if(pair!=control->pair){pair=control->pair;accepted[0]=accepted[1]=false;}
            for(unsigned eye=0;eye<2;++eye){VRIPC::EyeMetadata meta{};Object<ID3D11Texture2D> image;
                if(consumer.Read(eye,device.p,context.p,0,meta,image)){Check(device.p,context.p,image.p,meta,*control,eye);accepted[eye]=true;}
            }
            if(accepted[0]&&accepted[1]){InterlockedExchange(&control->command,0);InterlockedIncrement(&control->ack);}
        } else if(command==2){
            for(unsigned eye=0;eye<2;++eye){VRIPC::EyeMetadata meta{};Object<ID3D11Texture2D> image;assert(!consumer.Read(eye,device.p,context.p,0,meta,image));}
            bool free=false;{Guard guard(consumer.shared);if(guard){free=true;for(auto& slot:consumer.shared->slots)free&=slot.state==Free;}}
            if(free){InterlockedExchange(&control->command,0);InterlockedIncrement(&control->ack);}
        }
        assert(!consumer.failed);Sleep(1);
    }
    std::printf("x64 production GPU consumer: %llu images, full BGRA/gamma/flip/alpha comparisons passed.\n",static_cast<unsigned long long>(consumer.copies));
    InterlockedExchange(&control->done,1);UnmapViewOfFile(control);CloseHandle(handle);return 0;
}
#else
int wmain(int argc,wchar_t** argv){
    assert(argc==2);
    WNDCLASSW klass{};klass.hInstance=GetModuleHandleW(nullptr);klass.lpfnWndProc=DefWindowProcW;klass.lpszClassName=L"ContractsGPUFixture";klass.style=CS_OWNDC;
    assert(RegisterClassW(&klass));const auto window=CreateWindowW(klass.lpszClassName,L"GPU fixture",WS_POPUP,0,0,128,96,nullptr,nullptr,klass.hInstance,nullptr);assert(window);
    const auto dc=GetDC(window);PIXELFORMATDESCRIPTOR pf{};pf.nSize=sizeof(pf);pf.nVersion=1;
    pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;pf.iPixelType=PFD_TYPE_RGBA;pf.cColorBits=32;
    assert(SetPixelFormat(dc,ChoosePixelFormat(dc,&pf),&pf));const auto gl=wglCreateContext(dc);assert(gl&&wglMakeCurrent(dc,gl));
    using Gen=GLProducer::Gen;using Bind=GLProducer::Bind;using Storage=void(APIENTRY*)(GLenum,GLenum,GLsizei,GLsizei);
    Gen genFbo=nullptr,genRbo=nullptr;Bind bindFbo=nullptr,bindRbo=nullptr;Storage storage=nullptr;GLProducer::Attach attach=nullptr;
    assert(GLProducer::Resolve(genFbo,"glGenFramebuffers")&&GLProducer::Resolve(genRbo,"glGenRenderbuffers")&&
        GLProducer::Resolve(bindFbo,"glBindFramebuffer")&&GLProducer::Resolve(bindRbo,"glBindRenderbuffer")&&
        GLProducer::Resolve(storage,"glRenderbufferStorage")&&GLProducer::Resolve(attach,"glFramebufferRenderbuffer"));
    GLuint fbo=0,rbo=0;genFbo(1,&fbo);genRbo(1,&rbo);bindFbo(0x8D40,fbo);bindRbo(0x8D41,rbo);
    std::uint8_t gamma[3][256];for(unsigned c=0;c<3;++c)for(unsigned i=0;i<256;++i)gamma[c][i]=Gamma(c,i);
    wchar_t name[100];TestName(name,GetCurrentProcessId());const auto mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name);assert(mapping);
    auto* control=static_cast<Control*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control)));assert(control);std::memset(control,0,sizeof(*control));
    {
        GLProducer producer;
        const auto draw=[&](unsigned w,unsigned h){
            storage(0x8D41,0x8058,w,h);attach(0x8D40,0x8CE0,0x8D41,rbo);glDrawBuffer(0x8CE0);glReadBuffer(0x8CE0);
            glViewport(0,0,w,h);glDisable(GL_SCISSOR_TEST);glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDisable(GL_DITHER);
            glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();glRasterPos2f(-1,-1);
            std::vector<unsigned char> pixels(std::size_t(w)*h*4);
            for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)for(unsigned c=0;c<4;++c)pixels[(y*w+x)*4+c]=Channel(x,y,c);
            glDrawPixels(w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());assert(glGetError()==GL_NO_ERROR);
        };
        const auto meta=[&](unsigned eye){VRIPC::EyeMetadata m{};m.width=control->width;m.height=control->height;m.stride=m.width*4;
            m.tick=GetTickCount();m.frameId=control->pair*2+eye;m.poseValid=VRIPC::kSceneFrame;m.headOrientation[3]=1;for(float& v:m.fov)v=1;return m;};
        control->width=64;control->height=48;control->pair=10;draw(control->width,control->height);
        assert(producer.Try(0,meta(0),gamma)==Result::Fallback); // no GPU-capable host
        wchar_t command[2048];swprintf(command,2048,L"\"%ls\" %lu",argv[1],GetCurrentProcessId());
        STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
        assert(CreateProcessW(argv[1],command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process));CloseHandle(process.hThread);
        Until([&]{return Atomic(producer.shared->consumerEnabled)!=0;});
        const auto publish=[&](unsigned eye){Result r=Result::Fallback;Until([&]{r=producer.Try(eye,meta(eye),gamma);return r==Result::Published||producer.failures;});
            if(r!=Result::Published)std::fprintf(stderr,"GPU producer rejected: %s\n",producer.reason);assert(r==Result::Published);assert(glGetError()==GL_NO_ERROR);};
        const auto compare=[&]{const auto ack=Atomic(control->ack);InterlockedExchange(&control->command,1);Until([&]{return Atomic(control->ack)>ack;});};
        const auto pauseHeartbeat=[&]{
            const auto ack=Atomic(control->ack);
            InterlockedExchange(&control->command,PauseHeartbeat);
            Until([&]{return Atomic(control->ack)>ack;});
        };
        publish(0);publish(1);compare();
        // Skip repeated/nonexistent images, fill the two slots per eye, and
        // invalidate queued GPU images when the CPU path publishes a panel.
        ++control->pair;publish(0);publish(1);++control->pair;publish(0);publish(1);
        assert(producer.Try(0,meta(0),gamma)==Result::Busy);
        assert(producer.Try(1,meta(1),gamma)==Result::Busy);
        producer.CPU(0);producer.CPU(1);
        {const auto ack=Atomic(control->ack);InterlockedExchange(&control->command,2);Until([&]{return Atomic(control->ack)>ack;});}
        ++control->pair;publish(0);publish(1);compare();
        // Resize resources; the consumer must reopen the new generation.
        control->width=96;control->height=64;++control->pair;draw(control->width,control->height);
        publish(0);publish(1);compare();
        {Guard guard(producer.shared);assert(guard);assert(producer.Try(0,meta(0),gamma)==Result::Busy);
            pauseHeartbeat();
            const auto heartbeat=Atomic(producer.shared->consumerTick);
            InterlockedExchange(&producer.shared->consumerTick,static_cast<LONG>(GetTickCount()-2000));
            assert(producer.Try(0,meta(0),gamma)==Result::Fallback);
            InterlockedExchange(&producer.shared->consumerTick,heartbeat);
            InterlockedExchange(&control->command,0);
        }
        // Continuous backpressure must eventually restore CPU capture even
        // when the host still publishes a heartbeat but never drains slots.
        ++control->pair;publish(0);publish(1);++control->pair;publish(0);publish(1);
        const auto stallStart=GetTickCount();Result stalled=Result::Busy;
        Until([&]{stalled=producer.Try(0,meta(0),gamma);assert(stalled!=Result::Published);Sleep(20);return stalled==Result::Fallback;});
        assert(GetTickCount()-stallStart>=1900&&std::strcmp(producer.reason,"gpu_ring_stalled_cpu_fallback")==0);
        producer.CPU(0);producer.CPU(1);
        {const auto ack=Atomic(control->ack);InterlockedExchange(&control->command,2);Until([&]{return Atomic(control->ack)>ack;});}
        control->width=80;++control->pair;draw(control->width,control->height);publish(0);publish(1);compare();
        // A stopped/crashed GPU consumer must immediately permit CPU capture.
        pauseHeartbeat();
        InterlockedExchange(&producer.shared->consumerEnabled,0);assert(producer.Try(0,meta(0),gamma)==Result::Fallback);
        InterlockedExchange(&control->command,3);Until([&]{return Atomic(control->done)!=0;});
        assert(WaitForSingleObject(process.hProcess,15000)==WAIT_OBJECT_0);DWORD code=1;GetExitCodeProcess(process.hProcess,&code);assert(code==0);CloseHandle(process.hProcess);
        std::printf("x86 WGL producer: %llu GPU copies; ring busy, CPU epochs, resize, gate contention and missing host fallback passed.\n",static_cast<unsigned long long>(producer.copies));
    }
    UnmapViewOfFile(control);CloseHandle(mapping);wglMakeCurrent(nullptr,nullptr);wglDeleteContext(gl);ReleaseDC(window,dc);DestroyWindow(window);return 0;
}
#endif

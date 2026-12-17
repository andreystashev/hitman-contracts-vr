#include "game/render/opengl_capture.hpp"
extern "C" __declspec(dllexport) bool GLInstall(OpenGLCapture::Prepare p,OpenGLCapture::Publish s,OpenGLCapture::Boundary b,OpenGLCapture::Log l) {
    return OpenGLCapture::Install(p,s,b,l);
}
extern "C" __declspec(dllexport) void GLEnable(bool enabled){OpenGLCapture::SetEnabled(enabled);}
extern "C" __declspec(dllexport) void GLStats(OpenGLCapture::Stats* result){*result=OpenGLCapture::Snapshot();}
extern "C" __declspec(dllexport) void GLGPU(bool enabled){OpenGLCapture::SetGPUReady(+[](){return true;});OpenGLCapture::SetGPUEnabled(enabled);}

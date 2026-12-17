#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
#include <cstdint>

// Keep gait from moving the viewer inside the model. Body/root motion and
// real headset movement are applied separately by the stereo camera.
namespace NativeCameraRunningBob {
using namespace NativeCameraMath;
inline bool Running(std::uint32_t flags){return (flags&0x6160u)&&!(flags&0x10000u);}
struct Sample {
    std::uintptr_t player=0,primitive=0;
    std::uint32_t tick=0,stance=0;
    Vec3 root{},eyes{};
    float units=100;
    bool eligible=false,running=false;
};
struct Filter {
    Sample last{};Vec3 eyes{};bool valid=false,active=false,moving=false;
    std::uint32_t lastMotion=0;
    std::uint64_t frames=0,resets=0;
    void Reset(){if(valid)++resets;valid=active=moving=false;}
    Vec3 Apply(const Sample& s,float milliseconds,float maximumMetres){
        active=false;
        if(!s.player||!s.primitive||!Finite(s.root)||!Finite(s.eyes)||
           !std::isfinite(s.units)||s.units<=0||!std::isfinite(milliseconds)||!std::isfinite(maximumMetres)||
           milliseconds<=0||maximumMetres<=0||!s.eligible){Reset();return {};}
        const auto elapsed=s.tick-last.tick;
        const auto travel=Subtract(s.root,last.root);
        const auto local=Subtract(s.eyes,last.eyes);
        // Gait is sampled in native body space, independently of VR recenter.
        const bool reset=!valid||s.player!=last.player||s.primitive!=last.primitive||
            s.stance!=last.stance||elapsed>120||
            Dot(travel,travel)>.60f*.60f*s.units*s.units||
            Dot(local,local)>.27f*.27f*s.units*s.units;
        if(reset){
            if(valid)++resets;
            eyes=s.eyes;moving=s.running;lastMotion=s.tick;
        }else if(elapsed){
            const bool displaced=s.running||std::hypot(travel.x,travel.z)>.00012f*elapsed*s.units;
            if(displaced)lastMotion=s.tick;
            // Keep filtering through planted steps, while letting an entry
            // pose settle as the animation returns to a normal gait.
            moving=displaced||(moving&&s.tick-lastMotion<180);
            const float dt=static_cast<float>(elapsed);
            const float response=std::clamp(milliseconds,1.f,300.f)*(moving?4.f:1.f);
            eyes=Add(eyes,Scale(Subtract(s.eyes,eyes),dt/(response+dt)));
        }
        const auto proposed=Subtract(eyes,s.eyes);
        const float limit=std::min(maximumMetres,.12f)*s.units;
        const float lateral=std::min(limit,.025f*s.units);
        // Fore/aft follows the live eye. Filtering that axis could stay
        // behind the collar for an entire run after an authored action.
        Vec3 correction{std::clamp(proposed.x,-lateral,lateral),std::clamp(proposed.y,-limit,limit),0.f};
        active=Dot(correction,correction)>.00001f;
        if(active)++frames;
        last=s;valid=true;return correction;
    }
};
}

#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace NativePerf {
struct Sample {std::uint64_t count=0,totalUs=0,maximumUs=0,lastUs=0,slow=0;};
inline std::uint64_t Now(){LARGE_INTEGER value{};QueryPerformanceCounter(&value);return static_cast<std::uint64_t>(value.QuadPart);}
inline std::uint64_t Microseconds(std::uint64_t ticks){
    static const auto frequency=[](){LARGE_INTEGER value{};QueryPerformanceFrequency(&value);return static_cast<std::uint64_t>(value.QuadPart);}();
    return frequency?ticks*1000000/frequency:0;
}
class Metric {
    std::atomic<std::uint64_t> count{0},total{0},maximum{0},last{0},slow{0};
public:
    void Add(std::uint64_t us){
        last=us;total.fetch_add(us,std::memory_order_relaxed);count.fetch_add(1,std::memory_order_relaxed);
        if(us>=16000)slow.fetch_add(1,std::memory_order_relaxed);
        auto old=maximum.load(std::memory_order_relaxed);
        while(old<us&&!maximum.compare_exchange_weak(old,us,std::memory_order_relaxed)){}
    }
    Sample Snapshot()const{return {count.load(),total.load(),maximum.load(),last.load(),slow.load()};}
};
// Inclusive CPU scopes in the game's thread, excluding the original native
// rig/weapon update. Camera includes hand tracking and its support calculations;
// these scopes overlap and must not be summed as disjoint frame components.
enum class Stage : unsigned { Camera,Hands,ArmIK,HeadSkin,WeaponControl,ReloadControl,Interactions,ScopeControl,ForegroundRepair,Count };
inline constexpr unsigned StageCount=static_cast<unsigned>(Stage::Count);
inline const char* StageName(Stage stage){
    constexpr const char* names[]={"camera","handTracking","armIK","headSkin","weaponControl","reloadControl","interactions","scopeControl","foregroundRepair"};
    return names[static_cast<unsigned>(stage)];
}
inline Metric& StageMetric(Stage stage){
    static Metric metrics[StageCount];return metrics[static_cast<unsigned>(stage)];
}
class Measure {
    Metric& metric;std::uint64_t start=Now();bool pending=true;
public:
    explicit Measure(Metric& value):metric(value){}
    void Finish(){if(pending){metric.Add(Microseconds(Now()-start));pending=false;}}
    ~Measure(){Finish();}
};
}

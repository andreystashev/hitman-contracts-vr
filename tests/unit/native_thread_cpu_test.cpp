#include "game/core/native_thread_cpu.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
namespace {
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
}
int main(){
    using NativeThreadCPU::Delta;using NativeThreadCPU::Stamp;
    std::uint64_t us=123;
    Check(!Delta({},Stamp{10,20,true},us)&&us==123,"first/failing start cannot manufacture a CPU sample");
    Check(!Delta(Stamp{10,20,true},{},us)&&us==123,"failed end cannot reuse a stale CPU stamp");
    Check(!Delta(Stamp{10,20,true},Stamp{9,30,true},us),"kernel counter reset rejects the whole interval");
    Check(!Delta(Stamp{10,20,true},Stamp{20,19,true},us),"user counter reset rejects the whole interval");
    Check(Delta(Stamp{10,20,true},Stamp{10,20,true},us)&&us==0,"coarse zero delta remains distinguishable from unavailable CPU timing");
    Check(Delta(Stamp{10,20,true},Stamp{105,125,true},us)&&us==20,"kernel and user time are both included with 100 ns remainder preserved");
    Check(Delta(Stamp{10,20,true},Stamp{11,29,true},us)&&us==1,"sub-microsecond parts combine before truncation");
    const auto maximum=std::numeric_limits<std::uint64_t>::max();
    Check(Delta(Stamp{0,0,true},Stamp{maximum,maximum,true},us)&&us==maximum/10*2+1,"large separate counters cannot overflow the sum in 100 ns units");
    Stamp prior{};Check(!Delta(prior,Stamp{1,2,true},us),"reset baseline discards a cross-device or reset interval");
    prior=Stamp{1,2,true};Check(Delta(prior,Stamp{21,32,true},us)&&us==5,"fresh device/thread baseline resumes timing coherently");
    std::printf("Native render-thread CPU delta: %u checks passed.\n",checks);
}

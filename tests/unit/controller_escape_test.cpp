#include "host/controller_escape.hpp"
#include <cstdio>
#include <cstdlib>
namespace {unsigned checks=0;void Check(bool v,const char* label){++checks;if(!v){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}}
int main(){
    ControllerEscape::State s;
    auto out=s.Step(false,true,true,100,1);Check(out.shift&&!out.escape,"normal sprint remains unchanged without Escape intent");
    out=s.Step(true,false,true,117,1);Check(!out.shift&&!out.escape,"Escape while sprinting first releases Shift without same-poll chord");
    out=s.Step(true,false,false,134,1);Check(!out.escape&&!out.shift,"observed Shift release starts a real native polling separation");
    Check(!s.Step(true,false,false,173,1).escape,"Escape is withheld before40ms of released Shift");
    out=s.Step(false,false,false,174,1);Check(out.escape&&!out.shift,"short original intent survives delay and emits Escape only after release gap");
    Check(s.Step(false,true,false,233,1).escape&&!s.Step(false,true,false,234,1).shift,"deferred Escape completes60ms and prevents immediate Shift restoration");
    Check(!s.Step(false,true,false,273,1).shift&&s.Step(false,true,false,274,1).shift,"sprint resumes only40ms after Escape release");
    s.Reset();out=s.Step(true,false,false,100,1);Check(out.escape&&!out.shift,"unmodified Escape has no unnecessary delay");
    s.Reset();s.Step(true,false,true,100,1);out=s.Step(false,false,false,120,2);
    Check(!out.escape&&!s.Step(false,false,false,200,2).escape,"native UI context change cancels a deferred old Escape");
    s.Reset();s.Step(true,false,true,100,1);s.Reset();Check(!s.Step(false,false,false,200,1).escape,"focus/session reset cancels pending input");
    s.Reset();s.Step(false,true,true,0xffffffd0u,1);s.Step(true,false,true,0xffffffe0u,1);s.Step(true,false,false,0xfffffff0u,1);
    Check(!s.Step(false,false,false,0x17u,1).escape&&s.Step(false,false,false,0x18u,1).escape,"Shift release separation remains correct across tick wrap");
    std::printf("Controller Escape separation: %u checks passed.\n",checks);
}

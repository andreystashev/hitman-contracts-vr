#include "game/render/swap_control.hpp"
#include <cstdio>
#include <cstdlib>
namespace {
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
}
int main(){
    using SwapControl::Change;
    SwapControl::Policy policy;int interval=1;unsigned writes=0;
    const auto set=[&](int value){interval=value;++writes;return true;};
    Check(policy.Step(47,false,true,interval,set)==Change::None&&interval==1&&!writes,"foreign context never changes its window interval");
    Check(policy.Step(0,true,true,interval,set)==Change::None&&!writes,"missing current window cannot create a lease");
    Check(policy.Step(47,true,false,interval,set)==Change::None&&!writes,"observation alone leaves desktop interval unchanged");
    Check(policy.Step(47,true,true,interval,set)==Change::Applied&&interval==0&&writes==1,"owned active VR window disables its original interval");
    Check(policy.Step(47,true,true,interval,set)==Change::None&&writes==1,"steady state does not repeat the setter");
    Check(policy.Step(48,true,false,0,set)==Change::None&&writes==1,"another current window cannot restore a foreign lease");
    Check(policy.Step(47,false,false,interval,set)==Change::None&&writes==1,"context ownership remains mandatory for restoration");
    Check(policy.Step(47,true,false,interval,set)==Change::Restored&&interval==1&&writes==2,"VR disable restores the exact previous window interval");
    Check(policy.Step(47,true,false,interval,set)==Change::None&&writes==2,"completed restoration cannot run twice");
    interval=2;policy.Step(47,true,true,interval,set);
    Check(policy.Step(47,true,false,interval,set)==Change::Restored&&interval==2,"restoration preserves nondefault original intervals");
    interval=0;Check(policy.Step(47,true,true,interval,set)==Change::None,"already asynchronous window needs no mutation");
    interval=1;Check(policy.Step(47,true,false,interval,set)==Change::None&&interval==1,"already asynchronous observation never creates a stale restore lease");
    Check(policy.Step(47,true,true,interval,[](int){return false;})==Change::Failed&&interval==1,"failed disable leaves the native interval and no lease");
    Check(policy.Step(47,true,false,0,set)==Change::None,"failed disable cannot manufacture a restoration");
    policy.Step(47,true,true,interval,set);interval=3;
    Check(policy.Step(47,true,false,interval,set)==Change::None&&interval==3,"external interval change is preserved on release");
    interval=1;policy.Step(47,true,true,interval,set);
    Check(policy.Step(47,true,false,interval,[](int){return false;})==Change::Failed,"failed restore retains its bounded lease");
    Check(policy.Step(47,true,false,interval,set)==Change::Restored&&interval==1,"restore can retry on a later owned render frame");
    Check(policy.Step(47,true,true,-1,set)==Change::None,"invalid driver interval cannot trigger a write");
    SwapControl::Policy bounded;
    for(unsigned n=1;n<=8;++n)Check(bounded.Step(n,true,true,static_cast<int>(n),[](int){return true;})==Change::Applied,"bounded policy retains each real window's independent original interval");
    Check(bounded.Step(9,true,true,1,[](int){return true;})==Change::None,"full lease table never overwrites an unrestored window");
    int restored=0;Check(bounded.Step(4,true,false,0,[&](int value){restored=value;return true;})==Change::Restored&&restored==4,"returning context restores its own original interval");
    Check(bounded.Step(9,true,true,1,[](int){return true;})==Change::Applied,"restored slot can safely track a later window");
    std::printf("Swap control: %u checks passed.\n",checks);
}

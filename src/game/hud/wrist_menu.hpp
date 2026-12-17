#pragma once
#include <cstdint>
#include <cmath>

namespace WristMenu {
enum class Command {None,Resume,Inventory,Map,Briefing,Pause,Recenter};
constexpr unsigned Count=4;
inline Command RowCommand(unsigned row){
    constexpr Command commands[]={Command::Resume,Command::Inventory,Command::Pause,Command::Recenter};
    return row<Count?commands[row]:Command::None;
}
inline const wchar_t* Label(unsigned row){
    constexpr const wchar_t* labels[]={L"Resume",L"Inventory",L"Pause",L"Recenter"};
    return row<Count?labels[row]:L"";
}
struct Input {bool menu=false,back=false,confirm=false;float y=0;};
struct Result {bool consumed=false,open=false;unsigned selected=0;Command command=Command::None;};
class State {
public:
    Result Step(Input in,bool allowed,std::uint32_t now){
        Result out{};
        if(!allowed){out.consumed=open_;Reset();menu_=in.menu;confirm_=in.confirm;back_=in.back;return out;}
        const bool menuEdge=in.menu&&!menu_;
        if(!open_&&menuEdge){open_=true;selected_=0;armed_=false;direction_=0;out.consumed=true;}
        else if(open_){
            out.consumed=true;
            if(!in.menu&&!in.confirm&&!in.back&&std::fabs(in.y)<.35f)armed_=true;
            if(armed_){
                const int direction=in.y>.55f?-1:in.y<-.55f?1:0;
                if(direction&&(direction!=direction_||static_cast<std::int32_t>(now-repeat_)>=0)){
                    selected_=(selected_+Count+direction)%Count;repeat_=now+(direction!=direction_?350:160);
                }
                direction_=direction;
                if(menuEdge||(in.back&&!back_)){open_=false;out.command=Command::Resume;}
                else if(in.confirm&&!confirm_){open_=false;out.command=RowCommand(selected_);}
            }
        }
        menu_=in.menu;confirm_=in.confirm;back_=in.back;
        out.open=open_;out.selected=selected_;return out;
    }
    void Reset(){open_=armed_=menu_=confirm_=back_=false;selected_=0;direction_=0;repeat_=0;}
private:
    bool open_=false,armed_=false,menu_=false,confirm_=false,back_=false;
    unsigned selected_=0;int direction_=0;std::uint32_t repeat_=0;
};
} // namespace WristMenu

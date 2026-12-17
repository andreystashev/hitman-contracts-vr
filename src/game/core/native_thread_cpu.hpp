#pragma once
#include <cstdint>

namespace NativeThreadCPU {
// GetThreadTimes uses 100 ns units and can advance in coarse scheduler quanta.
// Average many frames; a zero per-frame CPU delta does not imply zero work.
struct Stamp {std::uint64_t kernel=0,user=0;bool valid=false;};
inline bool Delta(const Stamp& begin,const Stamp& end,std::uint64_t& microseconds){
    if(!begin.valid||!end.valid||end.kernel<begin.kernel||end.user<begin.user)return false;
    const auto kernel=end.kernel-begin.kernel,user=end.user-begin.user;
    // Convert separately so summing two valid counters cannot overflow.
    microseconds=kernel/10+user/10+(kernel%10+user%10)/10;return true;
}
}

#pragma once
#include "shared/ipc/hands_ipc.hpp"

// Raw game-thread weapon intent must reconnect independently of the rendered
// hand pair. A producer restart can replace the named section while an old
// consumer view still points to its now-unnamed backing memory.
namespace NativeWeaponInput {
class Reader {
public:
    Reader()=default;
    Reader(const Reader&)=delete;
    Reader& operator=(const Reader&)=delete;
    ~Reader(){if(shared_)UnmapViewOfFile(shared_);}

    bool Sample(Hands::TrackingFrame& output) {
        const DWORD now=GetTickCount();
        if(!shared_&&(!openAttempt_||now-openAttempt_>=1000)) {
            openAttempt_=now;shared_=HandsIPC::OpenConsumer(GetCurrentProcessId());
        }
        if(!shared_)return false;
        const LONG host=InterlockedCompareExchange(&shared_->hostPid,0,0);
        const DWORD heartbeat=static_cast<DWORD>(InterlockedCompareExchange(&shared_->heartbeatTick,0,0));
        const DWORD heartbeatNow=GetTickCount();
        if(host<=0||InterlockedCompareExchange(&shared_->shutdown,0,0)||
           static_cast<LONG>(heartbeatNow-heartbeat)>static_cast<LONG>(HandsIPC::ConsumerTimeoutMs)) {
            Detach(heartbeatNow);return false;
        }
        if(static_cast<LONG>(heartbeatNow-heartbeat)<0){ClearCache();return false;}
        if(host_!=host){ClearCache();host_=host;}
        Hands::TrackingFrame candidate;
        const bool read=HandsIPC::ReadFrame(shared_,candidate);
        const LONG afterHost=InterlockedCompareExchange(&shared_->hostPid,0,0);
        if(afterHost<=0||InterlockedCompareExchange(&shared_->shutdown,0,0)) {
            Detach(GetTickCount());return false;
        }
        if(afterHost!=host){ClearCache();return false;}
        const DWORD sampleNow=GetTickCount();
        if(read) {
            // Explicit invalid tracking revokes the last sample. Only a torn
            // read may reuse it, and retains its original expiration time.
            cached_=candidate.present&&candidate.mounted&&Hands::Fresh(candidate.head,sampleNow);
            if(!cached_)return false;
            frame_=candidate;
        } else if(!cached_||!Hands::Fresh(frame_.head,sampleNow)) {
            ClearCache();return false;
        }
        output=frame_;return true;
    }
private:
    void ClearCache(){cached_=false;host_=0;frame_={};}
    void Detach(DWORD now){UnmapViewOfFile(shared_);shared_=nullptr;ClearCache();openAttempt_=now;}
    HandsIPC::SharedTracking* shared_=nullptr;
    Hands::TrackingFrame frame_{};
    LONG host_=0;
    DWORD openAttempt_=0;
    bool cached_=false;
};
} // namespace NativeWeaponInput

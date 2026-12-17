#pragma once
#include <windows.h>
#include <atomic>
#include "game/weapons/native_weapon_trace.hpp"

namespace NativeActionJournal {
struct Event {
    const char* phase="";
    const char* detail="";
    DWORD tick=0;
    std::uint32_t player=0,object=0,job=0,jobType=0,jobTable=0,clip=0;
    std::uint32_t source=0,sourceTable=0,render=0,movement=0;
    unsigned action=0,mode=0,force=0,lease=0,animation=0,script=0,eye=0,flags=0;
    std::uint64_t pair=0;
    NativeCameraMath::Vec3 native{},eyes{},tracked{};
    char caption[64]{};
};
inline std::atomic<bool> enabled{false};
inline SRWLOCK lock=SRWLOCK_INIT;
inline NativeWeaponTrace::EventQueue<Event,2048> queue;
inline void Record(Event event){
    if(!enabled.load(std::memory_order_relaxed))return;
    event.tick=GetTickCount();
    AcquireSRWLockExclusive(&lock);
    queue.Push(event);
    ReleaseSRWLockExclusive(&lock);
}
inline bool Pop(Event& event){
    AcquireSRWLockExclusive(&lock);
    const bool next=queue.Pop(event);
    ReleaseSRWLockExclusive(&lock);
    return next;
}
inline std::uint64_t Dropped(){
    AcquireSRWLockShared(&lock);
    const auto count=queue.Dropped();
    ReleaseSRWLockShared(&lock);
    return count;
}
}

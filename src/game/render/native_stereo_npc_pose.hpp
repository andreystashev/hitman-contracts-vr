#pragma once
#include "game/camera/native_camera_math.hpp"
#include <array>
#include <cmath>
#include <cstdint>

namespace NativeStereoNpcPose {
using Bone=NativeCameraMath::CameraPose;
using Interpolation=std::array<std::uint32_t,9>;
inline constexpr unsigned MaxBones=128;
inline constexpr unsigned MaxActors=64;
static_assert(sizeof(Bone)==48,"Native cumulative bone stride");
static_assert(sizeof(Interpolation)==36,"Native bone interpolation stride");

class ActorCadence {
    unsigned highBit=0,previousPhase=0;
    bool started=false;

public:
    unsigned Frame(unsigned renderFrame,unsigned nativePhase,bool updatePending){
        // The stock actor update already advances a separate modulo-eight
        // phase once per simulation tick. Retain that phase's parity and
        // extend it to the modulo-sixteen period used by the two weapon and
        // guard checks. The guard check can run before the first actor update.
        if(!started){
            highBit=renderFrame&8;
            started=true;
        }else if(nativePhase<previousPhase){
            highBit^=8;
        }
        previousPhase=nativePhase;
        return ((highBit|nativePhase)+static_cast<unsigned>(updatePending))&15;
    }
};

struct Key {
    std::uintptr_t actor=0,modifier=0;
    std::uint32_t primitive=0,epoch=0;
    unsigned bones=0;

    bool Valid() const {return actor&&modifier&&primitive&&bones>0&&bones<=MaxBones;}
    bool Matches(const Key& other) const {
        return actor==other.actor&&modifier==other.modifier&&primitive==other.primitive&&
            epoch==other.epoch&&bones==other.bones;
    }
};

struct Preparation {
    std::uintptr_t bones=0,interpolation=0;

    bool Matches(Preparation other) const {
        return bones&&interpolation&&bones==other.bones&&interpolation==other.interpolation;
    }
};

class Pair {
    struct Entry {
        Key key;
        Preparation preparation;
        float shadowDistance;
        Bone palette[MaxBones];
    };
    std::array<Entry,MaxActors> entries;
    unsigned count=0;

public:
    void Begin(){count=0;}

    template<class Read> bool Save(Key key,float distance,Read read,Preparation preparation={}){
        if(!key.Valid()||!std::isfinite(distance)||distance<0.f)return false;
        for(unsigned i=0;i<count;++i)if(entries[i].key.Matches(key))return true;
        if(count==entries.size())return false;
        auto& entry=entries[count];
        if(!read(entry.palette,key.bones*sizeof(Bone)))return false;
        entry.key=key;
        entry.preparation=preparation;
        entry.shadowDistance=distance;
        ++count;
        return true;
    }

    Key Prepared(std::uintptr_t modifier,Preparation input) const {
        for(unsigned i=0;i<count;++i){
            const auto& entry=entries[i];
            if(entry.key.modifier==modifier&&entry.preparation.Matches(input))return entry.key;
        }
        return {};
    }

    template<class Write> bool Replay(Key key,Write write) const {
        if(!key.Valid())return false;
        for(unsigned i=0;i<count;++i){
            const auto& entry=entries[i];
            if(entry.key.Matches(key))return write(entry.palette,key.bones*sizeof(Bone),entry.shadowDistance);
        }
        return false;
    }
};
}

#pragma once
#include "native_head_skin_math.hpp"
#include <array>

namespace NativeHeadSkinPair {
using namespace NativeHeadSkinMath;
struct Key {
    std::uint64_t pair=0;
    std::uintptr_t player=0,cache=0,allocation=0,primitive=0;
    unsigned count=0,upper=0,neck=0;
    Vec3 target{};
    float neckVisibility=0.f;
    bool firstPersonDialog=false;
    bool operator==(const Key& other)const {
        return pair==other.pair&&player==other.player&&cache==other.cache&&allocation==other.allocation&&
            primitive==other.primitive&&count==other.count&&upper==other.upper&&neck==other.neck&&
            neckVisibility==other.neckVisibility&&firstPersonDialog==other.firstPersonDialog&&
            target.x==other.target.x&&target.y==other.target.y&&target.z==other.target.z;
    }
};
// A correction can be shared only while the actual posed neck is identical.
// Running advances native NECK between eyes; keeping an old HEAD collapse
// while its NECK-weighted collar moves creates stretched mixed triangles.
// Only the private HEAD/torso correction is shared by matching draws. Native
// arm, finger, attachment and leg matrices always remain the engine's data.
// A costume/cache allocation change cannot reuse a previous correction.
struct Correction {
    Key key{};
    bool valid=false,torso=false;
    float angle=0;
    std::array<Matrix,MaximumBones> matrices{};
    std::array<bool,MaximumBones> selected{};
    bool Apply(const Key& current,Matrix* output)const {
        if(!valid||!(current==key)||!output)return false;
        for(unsigned i=0;i<key.count;++i)for(float value:output[i].values)if(!std::isfinite(value))return false;
        for(unsigned i=0;i<key.count;++i)if(selected[i])output[i]=matrices[i];
        return true;
    }
    bool Capture(const Key& current,const Matrix* input,const bool* headMask,bool upright,float tilt) {
        if(!current.pair||!current.player||!current.cache||!current.allocation||!current.primitive||
           !current.count||current.count>MaximumBones||!input||!headMask||
           (upright&&(current.upper>=current.count||current.neck>=current.count))||!std::isfinite(tilt))return false;
        for(unsigned i=0;i<current.count;++i)for(float value:input[i].values)if(!std::isfinite(value))return false;
        key=current;torso=upright;angle=tilt;
        for(unsigned i=0;i<current.count;++i) {
            selected[i]=headMask[i]||(upright&&(i==current.upper||i==current.neck));
            if(selected[i])matrices[i]=input[i];
        }
        valid=true;return true;
    }
};
}

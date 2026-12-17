#include "game/character/native_head_skin_pair.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace NativeHeadSkinPair;
namespace {unsigned checks=0;void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}}
int main(){
    std::array<Matrix,72> left{},right{};bool mask[MaximumBones]{};
    for(unsigned i=0;i<72;++i){left[i].values[3]=float(i);right[i].values[3]=100.f+float(i);}
    for(unsigned i=5;i<26;++i)mask[i]=true;
    Key key={7,1,2,3,4,72,3,4};Correction correction;
    Check(correction.Capture(key,left.data(),mask,true,.3f),"first eye captures private torso/head correction");
    const auto nativeRight=right;
    Check(correction.Apply(key,right.data()),"right eye reuses same stereo pair correction after native animation advances");
    for(unsigned i=0;i<72;++i)Check(!std::memcmp(&right[i],i>=3&&i<26?&left[i]:&nativeRight[i],sizeof(Matrix)),
        "only head/torso stay frozen; actual rig hands, fingers, attachments and legs retain current native pose");
    for(unsigned field=0;field<9;++field){auto changed=key;
        switch(field){case 0:++changed.pair;break;case 1:++changed.player;break;case 2:++changed.cache;break;case 3:++changed.allocation;break;
        case 4:++changed.primitive;break;case 5:--changed.count;break;case 6:++changed.upper;break;case 7:++changed.neck;break;default:changed.target.y+=6;break;}
        Check(!correction.Apply(changed,right.data()),"owner/pair/costume/cache/hierarchy changes cannot reuse a stale stereo correction");
    }
    Check(!Correction{}.Apply(key,right.data()),"uninitialized pair cannot expose old data");
    auto corrupt=nativeRight;corrupt[30].values[0]=std::numeric_limits<float>::quiet_NaN();const auto unchanged=corrupt;
    Check(!correction.Apply(key,corrupt.data())&&!std::memcmp(corrupt.data(),unchanged.data(),sizeof(corrupt)),
        "nonfinite native arm palette rejects a cached correction without partially changing skin data");
    auto invalid=key;invalid.pair=0;
    Check(!correction.Capture(invalid,left.data(),mask,true,.3f),"missing pair identity cannot freeze private matrices");
    std::printf("Native head/torso stereo correction: %u checks passed.\n",checks);
}

#pragma once
#include "game/character/native_head_skin_math.hpp"
#include <array>
#include <cstring>

namespace NativeAimPoseChannels {
using Definition=NativeHeadSkinMath::Definition;
constexpr unsigned MaximumBones=128,DescriptorBytes=29;
struct Descriptor {unsigned char bytes[DescriptorBytes]{};};
static_assert(sizeof(Descriptor)==29,"Retail local animation descriptor stride");
inline bool Named(const Definition& definition,const char* name){
    const auto length=std::strlen(name)+1;
    return length<=sizeof(definition.name)&&!std::memcmp(definition.name,name,length);
}
inline bool Descendant(unsigned bone,unsigned ancestor,const Definition* definitions){
    while(bone>ancestor)bone=definitions[bone].parent;return bone==ancestor;
}
// The aim overlay authors the complete two-handed weapon grip. Retain each
// CLAVICLE subtree, not only UPPER_ARM: changing one clavicle independently
// would change the authored foregrip offset between the two wrists. Both
// branches share the verified NECK parent, so restoring its body channel
// moves the entire grip by one common rigid transform.
inline bool BodyMask(const Definition* definitions,unsigned count,const unsigned char* lookup,
                     std::array<bool,MaximumBones>& output){
    if(!definitions||!lookup||count<8||count>MaximumBones)return false;
    for(unsigned bone=1;bone<count;++bone)if(definitions[bone].parent>=bone)return false;
    const unsigned head=lookup[0x17],neck=lookup[0x16];
    if(head>=count||neck>=head||!neck||definitions[head].parent!=neck||
       !Named(definitions[head],"HEAD")||!Named(definitions[neck],"NECK"))return false;
    const unsigned left=lookup[0xE],right=lookup[0x12];
    if(!left||!right||left>=count||right>=count||left==right||
       !Named(definitions[left],"LEFT_CLAVICLE")||!Named(definitions[right],"RIGHT_CLAVICLE")||
       definitions[left].parent!=neck||definitions[right].parent!=neck)return false;
    const unsigned roots[]={left,right};
    const char* forearms[]={"LEFT_FOREARM","RIGHT_FOREARM"};
    const char* hands[]={"LEFT_HAND","RIGHT_HAND"};
    for(unsigned side=0;side<2;++side){
        const unsigned upper=lookup[side?0x13:0xF],lower=lookup[side?0x14:0x10],wrist=lookup[side?0x15:0x11];
        if(upper>=count||lower>=count||wrist>=count||definitions[upper].parent!=roots[side]||
           !Named(definitions[upper],side?"RIGHT_UPPER_ARM":"LEFT_UPPER_ARM")||
           definitions[lower].parent!=upper||definitions[wrist].parent!=lower||
           !Named(definitions[lower],forearms[side])||!Named(definitions[wrist],hands[side]))return false;
    }
    if(Descendant(head,left,definitions)||Descendant(head,right,definitions))return false;
    std::array<bool,MaximumBones> next{};
    for(unsigned bone=0;bone<count;++bone)
        next[bone]=!Descendant(bone,left,definitions)&&!Descendant(bone,right,definitions);
    output=next;return true;
}
inline unsigned Restore(const Descriptor* before,Descriptor* after,unsigned count,const bool* body){
    if(!before||!after||!body||!count||count>MaximumBones)return 0;
    unsigned restored=0;
    for(unsigned bone=0;bone<count;++bone)if(body[bone]){after[bone]=before[bone];++restored;}
    return restored;
}
}

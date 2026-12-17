#pragma once
#include "native_profile.hpp"
#include <cstdint>

namespace NativeReference {

// The database wrapper outlives its reference collection during level teardown.
// Both native 4299A0 Resolve and 429980 Reference immediately dereference +4;
// a non-null database alone does not authorize either native call.
template<class Read> std::uintptr_t Database(std::uintptr_t image,Read read) {
    std::uint32_t engine=0,database=0,collection=0;
    return image&&read(NativeProfile::Address(image,0x393DDC),engine)&&engine&&
        read(engine+0xA5,database)&&database&&read(database+4,collection)&&collection?database:0;
}

template<class Read> std::uintptr_t ActionComponent(std::uintptr_t image,std::uint32_t command,Read read) {
    const auto index=command&0x3FFFFu;
    std::uintptr_t pool=0,versions=0,objects=0,action=0;
    std::uint32_t version=0;
    return command&&read(NativeProfile::Address(image,0x393DD0),pool)&&pool&&
        read(pool+0x24,versions)&&versions&&read(pool+0x28,objects)&&objects&&
        read(versions+4*index,version)&&version>>18==command>>18&&read(objects+4*index,action)?action:0;
}

template<class Read,class Resolve>
bool ItemTemplateIs(std::uintptr_t item,const char* expected,Read read,Resolve resolve) {
    std::uint32_t reference=0;
    std::uintptr_t name=0;
    char value[48]{};
    return item&&read(item+0x4C,reference)&&reference&&read(resolve(reference)+4,name)&&name&&
        read(name,value)&&std::memchr(value,0,sizeof(value))&&!std::strcmp(value,expected);
}

template<class Point,class Read,class Resolve>
bool ItemAlignmentPoint(std::uintptr_t item,unsigned offset,Point& point,Read read,Resolve resolve) {
    std::uint32_t reference=0;
    std::uintptr_t geometry=0;
    if(!read(item+offset,reference)||!reference)return false;
    const auto alignment=resolve(reference);
    return alignment&&read(alignment+8,geometry)&&geometry&&read(geometry+0x24,point);
}

} // namespace NativeReference

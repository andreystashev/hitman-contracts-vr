#pragma once
#include "game/core/native_profile.hpp"
#include "shared/ipc/native_ui_ipc.hpp"
#include "native_menu_navigation.hpp"

namespace NativeUIData {
template<class Read,class Resolve,class FindAmmo,class CountAmmo>
bool CaptureAmmo(std::uintptr_t image,std::uint32_t player,unsigned side,Read read,Resolve resolve,FindAmmo findAmmo,CountAmmo countAmmo,NativeUIIPC::Ammunition& output){
    if(side>1||!player)return false;
    const auto hand=player+(side?0x3AC:0x344);
    std::uint32_t table=0,bone=0,reference=0,owner=0,method=0,typeRef=0,projectile=0,inventory=0;unsigned char active=0;
    if(!read(player,table)||table!=NativeProfile::Address(image,0x323D80)||!read(table+0x478,method)||method!=NativeProfile::Address(image,0x811F0)||
       !read(player+0x44B,inventory)||!inventory||!read(inventory,table)||table!=NativeProfile::Address(image,0x31B208)||
       !read(inventory+4,owner)||owner!=player||!read(table+0x7C,method)||method!=NativeProfile::Address(image,0xA1180)||
       !read(hand,table)||table!=NativeProfile::Address(image,0x319178)||!read(hand+0x56,bone)||bone!=(side?21u:17u)||
       !read(hand+0x55,active)||!active||!read(hand+0x51,reference)||!reference)return false;
    const auto item=resolve(reference);
    if(!item||!NativeMenuNavigation::KindOf(item,0x1007D2,read)||!read(item+0xA0,projectile)||!projectile||
       !read(item+0x50,owner)||resolve(owner)!=player||
       !read(item,table)||!read(table+0x274,method)||method!=NativeProfile::Address(image,0x76B70)||
       !read(table+0x268,method)||method!=NativeProfile::Address(image,0x75B50)||
       !read(table+0x1F8,method)||method!=NativeProfile::Address(image,0x74220)||!read(item+0x4C,typeRef))return false;
    // 476B80 is MAGAZINE CAPACITY, not spare ammunition. The native reload
    // path532AC0 uses player.v478/4811F0 to find the matching inventory
    // AmmoItem, then AmmoItem.v230/478430 reads its actual remaining count.
    const auto type=resolve(typeRef);
    if(!type||!NativeMenuNavigation::KindOf(type,0x1007D3,read)||!read(type,table)||
       !read(table+0x228,method)||method!=NativeProfile::Address(image,0x75490)||!read(table+0x244,method)||method!=NativeProfile::Address(image,0x754C0))return false;
    NativeUIIPC::Ammunition next{};next.reference=reference;
    if(!read(item+0x83,next.magazine)||next.magazine<0||next.magazine>1000000)return false;
    const auto ammo=findAmmo(player,item);next.reserve=0;
    if(ammo){
        if(!NativeMenuNavigation::KindOf(ammo,0x1007D8,read)||!read(ammo+0x50,owner)||resolve(owner)!=player||
           !read(ammo,table)||!read(table+0x230,method)||method!=NativeProfile::Address(image,0x78430))return false;
        next.reserve=countAmmo(ammo);
        if(next.reserve<0)return false;
    }
    next.valid=1;
    if(!NativeUIIPC::ValidAmmo(next))return false;
    output=next;return true;
}
}

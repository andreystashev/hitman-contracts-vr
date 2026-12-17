#include "game/weapons/native_optic_owned.hpp"
#include <map>
#include <cassert>
#include <cstdio>
#include <type_traits>
int main(){
 for(const auto profile:{ContractsProfile::Id::Legacy174,ContractsProfile::Id::Steam175}){
  NativeProfile::Select(profile);constexpr std::uintptr_t image=0x400000,player=0x10000,controller=0x20000,source=0x30000,sniper=0x40000,model=0x50000,geometry=0x60000;
  std::map<std::uintptr_t,std::uint32_t> m;
  m[player+0x13f7]=1;m[player+0x140e]=0;m[player+0xbca]=1;m[controller]=NativeProfile::Address(image,0x320ce8);m[controller+4]=source;m[controller+0x14e]=player;m[controller+0x122]=1;m[controller+0x17d]=1;m[controller+0x5c]=sniper;m[sniper]=NativeProfile::Address(image,0x320d68);m[sniper+0x1be]=source;m[sniper+0x1db]=2;m[model+8]=geometry;m[geometry+0x54]=model;
  const auto valid=m;const auto read=[&](auto at,auto& v){const auto i=m.find(at);if(i==m.end())return false;v=static_cast<std::remove_reference_t<decltype(v)>>(i->second);return true;};
  const auto resolve=[](std::uint32_t r)->std::uintptr_t{return r==1?source:r==2?model:0;};
  const auto root=[&]{return NativeOpticOwned::Scope(image,player,controller,read,resolve);};assert(root()==geometry);
  for(const auto at:{player+0x13f7,player+0xbca,controller,controller+4,controller+0x14e,controller+0x17d,controller+0x5c,sniper,sniper+0x1be,sniper+0x1db,model+8,geometry+0x54}){m=valid;m[at]=0;assert(root()==0);}
  m=valid;m[controller+0x122]=2;assert(!root());m=valid;m[player+0x140e]=1;assert(!root());m=valid;m[controller+0x14e]=player+4;assert(!root());
  m=valid;m[sniper+0x1db]=0;m[sniper+0x1df]=2;assert(!root()); // Shutter is not a substitute for the scope model.
  m=valid;m.erase(geometry+0x54);assert(!root());assert(!NativeOpticOwned::Scope(image,0,controller,read,resolve));
 }
 std::puts("Native optic ownership: both retail profiles, reciprocal camera/player/model identities, inactive/binocular/keyhole/foreign/stale/shutter rejection passed.");
}

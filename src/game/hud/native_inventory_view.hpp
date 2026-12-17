#pragma once

#include "inventory_wheel.hpp"
#include "native_briefing.hpp"
#include "game/camera/native_camera_math.hpp"
#include "game/core/native_reference.hpp"
#include "game/weapons/native_weapon_math.hpp"
#include <algorithm>
#include <array>
#include <vector>

namespace NativeInventoryView {
// The CUI owns the stock selector, its private ItemViewer scene, and the
// camera for its cloned item models. Gameplay and the normal inventory UI
// keep their own state. Only open the selector portion of the original flow.
constexpr std::uintptr_t Build=0x15D500, Show=0x16A050, Hide=0x16A450;
constexpr std::uintptr_t DestroyModels=0x16A3C0, ResetRows=0x16B850;
constexpr std::uintptr_t AnimateModels=0x16A970;
constexpr std::uintptr_t AddRow=0x16B750, Next=0x16B9E0, Previous=0x16BA60;
constexpr std::uintptr_t CuiTable=0x326610, SelectorTable=0x326FA8;
inline std::uintptr_t image=0, database=0, cui=0, selector=0, camera=0;
inline bool ready=false;
using Bounds=bool(*)(std::uintptr_t,NativeCameraMath::Vec3&,NativeCameraMath::Vec3&);
inline Bounds readBounds=nullptr;
using Record=std::array<unsigned char,0x58>;
inline std::vector<Record> catalog,overflow;
inline unsigned windowFirst=0;
inline float scrollOffset=0.f;
inline DWORD scrollTick=0;
struct PreviewCentre {
    std::uintptr_t geometry=0;
    NativeCameraMath::Vec3 local{};
    float scale=1.f;
    float lift=0.f;
    bool binoculars=false, modified=false;
    std::uintptr_t model=0;
    NativeCameraMath::CameraPose native{};
};
struct Selection {
    std::uint32_t reference=0;
    NativeCameraMath::Vec3 position{};
};
inline Selection selection{};
inline NativeCameraMath::CameraPose presentationPalm{};
inline NativeCameraMath::Basis presentationFloor{};
inline bool presentationValid=false,floorValid=false;
inline std::uintptr_t setModelFrame=0;
constexpr float PreviewScale=.00215f;
inline std::array<PreviewCentre,InventoryWheel::VisibleCapacity> previewCentres{};
constexpr float FullTurn=6.283185307f;
template<class T> bool Read(std::uintptr_t at,T& value) {
    SIZE_T bytes=0;
    return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
}
template<class T> bool Write(std::uintptr_t at,const T& value) {
    SIZE_T bytes=0;
    return at&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
}
inline bool Object(std::uintptr_t at,std::uintptr_t table,std::uintptr_t module=image) {
    std::uintptr_t actual=0;
    const auto expected=module?NativeProfile::Address(module,table):0;
    return expected&&Read(at,actual)&&actual==expected;
}
inline bool Install(std::uintptr_t module,Bounds modelBounds) {
    image=module;readBounds=modelBounds;
    constexpr NativeBriefing::Signature signatures[]{
        {Build,14,{0x6A,0xFF,0x68,0x81,0x5E,0x70,0,0x64,0xA1,0,0,0,0,0x50}},
        {Show,14,{0x51,0x56,0x8B,0xF1,0x8B,0x86,0xD8,0,0,0,0x85,0xC0,0x0F,0x84}},
        {Hide,15,{0x53,0x8B,0x5C,0x24,8,0x55,0x56,0x8B,0xF1,0x8B,0x4E,4,0x84,0xDB,0x0F}},
        {AnimateModels,14,{0x83,0xEC,0x6C,0x53,0x56,0x8B,0xF1,0x8A,0x86,0xE4,0x12,0,0,0x84}},
        {DestroyModels,11,{0x56,0x8B,0xF1,0x8B,0x86,0x84,0,0,0,0x85,0xC0}},
        {ResetRows,14,{0x33,0xC0,0x89,0x81,0xD8,0,0,0,0x89,0x81,0xC4,0,0,0}},
        {AddRow,15,{0x83,0xEC,0x5C,0x55,0x8B,0xE9,0x8B,0x85,0xD8,0,0,0,0x57,0xBF,0x32}},
        {Next,13,{0x56,0x8B,0xF1,0x8A,0x86,0xE4,0x12,0,0,0x84,0xC0,0x74,0x6B}},
        {Previous,13,{0x56,0x8B,0xF1,0x8A,0x86,0xE4,0x12,0,0,0x84,0xC0,0x74,0x6B}},
    };
    for(const auto& signature:signatures)
        if(!NativeProfile::Match(image,signature.rva,signature.bytes.data(),signature.count))return false;
    // ItemViewer itself uses this geometry pose wrapper in AnimateModels.
    const auto pose=image+(NativeProfile::Selected()==ContractsProfile::Id::Steam175?0x3EBD0:0x3EBC0);
    unsigned char entry[8]{};
    std::int32_t displacement=0;
    if(Read(pose,entry)&&!std::memcmp(entry,"\x8B\x49\x08\xE9",4)){
        std::memcpy(&displacement,entry+4,4);
        const auto implementation=pose+sizeof(entry)+displacement;
        unsigned char signature[13]{};
        if(implementation>=image+0x200000&&implementation<image+0x240000&&
           Read(implementation,signature)&&!std::memcmp(signature,"\x8B\x44\x24\x08\x53\x55\x8B\x6C\x24\x0C\x56\x8B\xD9",13))
            setModelFrame=pose;
    }
    ready=true;
    return true;
}

inline std::uintptr_t FindCui(std::uintptr_t db,std::uintptr_t module=image) {
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto resolver=module?NativeProfile::Address(module,0x299A0):0;
    std::uint32_t ref=0,windows=0,briefing=0;
    if(!resolver||!NativeBriefing::ReferenceGlobals(db,read,windows,briefing,false,nullptr,&ref)||!ref)return 0;
    using Resolve=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
    const auto owner=reinterpret_cast<Resolve>(resolver)(reinterpret_cast<void*>(db),ref);
    std::uintptr_t list=0,table=0,block=0,last=0,pool=0,versions=0,objects=0;
    std::uint32_t capacity=0,total=0;
    if(!Read(owner+0x10,list)||!Read(list+8,table)||!Read(table+4,block)||!Read(table+8,last)||
       !Read(table+0x10,capacity)||!Read(table+0x14,total)||!capacity||capacity>256||!total||total>4096||
       !Read(NativeProfile::Address(module,0x393DD0),pool)||!Read(pool+0x24,versions)||!Read(pool+0x28,objects))return 0;
    for(unsigned blocks=0,seen=0;block&&blocks<128;++blocks) {
        std::uint32_t count=capacity;
        if(block==last&&!Read(block+8,count))return 0;
        if(count>capacity||count>total-seen)return 0;
        for(unsigned i=0;i<count;++i) {
            std::uint32_t token=0,generation=0;
            std::uintptr_t component=0,componentOwner=0;
            if(!Read(block+0x10+4*i,token)||!token)continue;
            const auto slot=token&0x3FFFFu;
            if(Read(versions+4*slot,generation)&&(generation>>18)==(token>>18)&&Read(objects+4*slot,component)&&
               Object(component,CuiTable,module)&&Read(component+4,componentOwner)&&componentOwner==owner)return component;
        }
        seen+=count;
        if(block==last||!Read(block+4,block))break;
    }
    return 0;
}

using Method=void(__thiscall*)(void*);
inline void Call(std::uintptr_t object,std::uintptr_t method) {
    reinterpret_cast<Method>(NativeProfile::Address(image,method))(reinterpret_cast<void*>(object));
}
inline bool Owned() {
    const auto current=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    std::uintptr_t currentSelector=0;
    return selector&&current&&current==database&&Object(cui,CuiTable)&&
        Read(cui+0xBE4,currentSelector)&&currentSelector==selector&&Object(selector,SelectorTable);
}
inline void ClearModels() {
    using Hidden=void(__thiscall*)(void*,bool);
    reinterpret_cast<Hidden>(NativeProfile::Address(image,Hide))(reinterpret_cast<void*>(selector),true);
    Call(selector,DestroyModels);
    Call(selector,ResetRows);
    previewCentres={};selection={};
}
inline void Close() {
    if(Owned())ClearModels();
    selector=camera=cui=database=0;
    catalog.clear();overflow.clear();windowFirst=0;selection={};
}
inline bool Open() {
    if(!ready||selector)return false;
    const auto db=NativeReference::Database(image,[](auto at,auto& value){return Read(at,value);});
    const auto component=FindCui(db);
    std::uintptr_t plugin=0,root=0,view=0;
    unsigned char active=0,flags=0;
    if(!Read(component+0xCAA,flags)||(flags&2)||!Read(component+0xBE4,plugin)||!Object(plugin,SelectorTable)||
       !Read(plugin+0x84,root)||!root||!Read(plugin+0x88,view)||!view||!Read(plugin+0x12E4,active)||active)return false;
    database=db;cui=component;selector=plugin;camera=view;
    Call(cui,Build);
    return true;
}

struct Row {std::uint32_t ref=0;char caption[64]{};float priority=0;};
static_assert(sizeof(Row)==0x48,"Native inventory sort entry");
inline std::uint32_t Reference(const Record& row){
    std::uint32_t reference=0;std::memcpy(&reference,row.data(),sizeof(reference));return reference;
}

inline bool ItemCaption(std::uintptr_t db,std::uintptr_t type,char (&caption)[64],bool singlePickup=false) {
    std::uintptr_t locale=0,table=0,method=0,name=0;
    if(!Read(type+4,name)||!name||!Read(db+0xAF4,locale)||!Object(locale,0x312318)||
       !Read(locale,table)||!Read(table,method)||method!=NativeProfile::Address(image,0x31E90))return false;
    using Lookup=const char*(__thiscall*)(void*,const char*,const char*);
    const auto lookup=[&](const char* key){
        const auto* text=reinterpret_cast<Lookup>(method)(reinterpret_cast<void*>(locale),
            reinterpret_cast<const char*>(NativeProfile::Address(image,0x35E1B4)),key);
        return Read(reinterpret_cast<std::uintptr_t>(text),caption)&&caption[0]&&std::memchr(caption,0,sizeof(caption));
    };
    if(singlePickup){
        // The stock pickup prototype used for split pistols can still carry
        // a paired caption. Look up the game's own single-weapon name.
        char key[64]{};
        if(Read(name,key)) {
            if(const auto* end=static_cast<const char*>(std::memchr(key,0,sizeof(key)))) {
                const auto length=static_cast<std::size_t>(end-key);
                for(const char* suffix:{"_PICKUP","_Dual_01","_Dual"}) {
                    const auto size=std::strlen(suffix);
                    if(length<size||std::strcmp(end-size,suffix))continue;
                    std::memcpy(key+length-size,"_01",4);
                    if(lookup(key)&&std::strcmp(caption,key))return true;
                    break;
                }
            }
        }
    }
    return lookup(reinterpret_cast<const char*>(name));
}

inline void AddMissing(std::uint32_t reference,std::uintptr_t type) {
    unsigned count=0;
    if(!reference||!Read(selector+0xD8,count)||count>InventoryWheel::Capacity)return;
    for(unsigned i=0;i<count;++i){
        std::uint32_t existing=0;
        if(!Read(selector+0xDC+0x58*i,existing)||existing==reference)return;
    }
    Row row{};row.ref=reference;
    if(!ItemCaption(database,type,row.caption))return;
    if(count==InventoryWheel::Capacity){
        if(std::any_of(overflow.begin(),overflow.end(),[&](const auto& entry){return Reference(entry)==reference;}))return;
        Record record{};
        std::memcpy(record.data(),&row,sizeof(row));
        overflow.push_back(record);
        return;
    }
    using Insert=void(__thiscall*)(void*,const Row*);
    reinterpret_cast<Insert>(NativeProfile::Address(image,AddRow))(reinterpret_cast<void*>(selector),&row);
}

template<class Resolve,class Caption,class Visible>
bool FilterHeld(const std::array<std::uint32_t,4>& excluded,Resolve resolve,Caption caption,Visible visible){
    // Preserve the stock order up to the selector's native cap and retain
    // additional owned items separately. Only the active ten need clones.
    unsigned count=0;
    if(!Read(selector+0xD8,count)||count>InventoryWheel::Capacity)return false;
    std::array<std::uintptr_t,4> excludedObjects{};
    for(unsigned i=0;i<excluded.size();++i)if(excluded[i])excludedObjects[i]=resolve(excluded[i]);
    std::vector<std::uintptr_t> objects;
    objects.reserve(count+overflow.size());
    catalog.clear();
    catalog.reserve(count+overflow.size());
    const auto add=[&](Record row){
        const auto reference=Reference(row);
        if(!reference||std::find(excluded.begin(),excluded.end(),reference)!=excluded.end())return;
        const auto object=resolve(reference);
        if(!object||!visible(reference,object)||std::find(excludedObjects.begin(),excludedObjects.end(),object)!=excludedObjects.end()||
           std::find(objects.begin(),objects.end(),object)!=objects.end())return;
        char name[64]{};
        if(caption(object,name))std::memcpy(row.data()+4,name,sizeof(name));
        objects.push_back(object);
        catalog.push_back(row);
    };
    for(unsigned i=0;i<count;++i){
        Record row;
        if(!Read(selector+0xDC+i*sizeof(row),row))return false;
        add(row);
    }
    for(const auto& row:overflow)add(row);
    overflow.clear();
    return true;
}
inline bool ShowWindow(unsigned selected) {
    const unsigned total=static_cast<unsigned>(catalog.size());
    const unsigned visible=std::min(total,InventoryWheel::VisibleCapacity);
    windowFirst=total>visible?InventoryWheel::WindowFirst(selected,total):0;
    for(unsigned i=0;i<visible;++i)
        if(!Write(selector+0xDC+i*sizeof(Record),catalog[(windowFirst+i)%total]))return false;
    if(!Write(selector+0xD8,visible))return false;
    if(!visible)return true;
    const auto reference=Reference(catalog[selected]);
    if(!Write(selector+0xD4,reference))return false;
    Call(selector,Show);
    return true;
}
inline bool ShowModels(std::uint32_t selected=0) {
    unsigned index=0;
    if(selected){
        const auto found=std::find_if(catalog.begin(),catalog.end(),[&](const auto& row){return Reference(row)==selected;});
        if(found!=catalog.end())index=static_cast<unsigned>(found-catalog.begin());
    }
    scrollOffset=0.f;
    scrollTick=GetTickCount();
    return ShowWindow(index);
}

inline bool Snapshot(InventoryWheel::View& output) {
    if(!Owned())return false;
    unsigned count=0,selected=0;
    if(!Read(selector+0xD8,count)||!Read(selector+0xC4,selected)||count>50||(count&&selected>=count))return false;
    InventoryWheel::View result{};result.open=1;
    for(unsigned i=0;i<count;++i) {
        Row row{};
        if(!Read(selector+0xDC+0x58*i,row))return false;
        if(!row.ref)continue;
        if(result.count>=InventoryWheel::Capacity)return false;
        auto& entry=result.items[result.count];
        entry.reference=row.ref;
        if(const auto* end=static_cast<const char*>(std::memchr(row.caption,0,sizeof(row.caption)))) {
            const auto length=std::min<std::size_t>(end-row.caption,InventoryWheel::CaptionLength-1);
            MultiByteToWideChar(CP_ACP,0,row.caption,static_cast<int>(length),entry.caption,InventoryWheel::CaptionLength-1);
        }
        if(i==selected)result.selected=result.count;
        ++result.count;
    }
    output=result;
    return true;
}
inline bool ModelGeometry(std::uintptr_t model,std::uintptr_t& geometry) {
    std::uintptr_t owner=0;
    return model&&Read(model+8,geometry)&&geometry&&Read(geometry+0x54,owner)&&owner==model;
}

inline NativeCameraMath::Vec3 SlotPosition(float phase,unsigned count) {
    if(count<2)return {};
    const float radius=std::clamp(10.f+3.1f*count,17.f,43.f);
    return {std::cos(phase)*radius,0.f,std::sin(phase)*radius};
}

inline float SlotPhase(unsigned slot,unsigned selected,unsigned count) {
    return (static_cast<float>(slot)-selected)*FullTurn/count+FullTurn*.25f;
}

inline NativeCameraMath::Vec3 CentredModelPosition(NativeCameraMath::Vec3 slot,
        const NativeCameraMath::Basis& basis,NativeCameraMath::Vec3 local) {
    using namespace NativeCameraMath;
    const auto offset=Add(Add(Scale(basis.right,local.x),Scale(basis.up,local.y)),Scale(basis.forward,local.z));
    return Finite(offset)&&Dot(offset,offset)<200.f*200.f?Subtract(slot,offset):slot;
}

inline NativeCameraMath::Vec3 WheelWorld(const NativeCameraMath::Basis& basis,NativeCameraMath::Vec3 local) {
    using namespace NativeCameraMath;
    return Add(Add(Scale(basis.right,local.x),Scale(basis.up,local.y)),Scale(basis.forward,local.z));
}
inline NativeCameraMath::Basis KeepLevel(const NativeCameraMath::Basis& model,const NativeCameraMath::Basis& palm,
                                       const NativeCameraMath::Basis& level) {
    using namespace NativeCameraMath;
    const auto axis=[&](Vec3 value) {
        const auto world=WheelWorld(level,value);
        return Vec3{Dot(world,palm.right),Dot(world,palm.up),Dot(world,palm.forward)};
    };
    return {axis(model.forward),axis(model.up),axis(model.right)};
}

using SetModelPose=void(__thiscall*)(void*,const NativeCameraMath::Basis*,const NativeCameraMath::Vec3*);
inline void RestorePreviewPoses(unsigned count) {
    if(!setModelFrame)return;
    for(unsigned i=0;i<count;++i){
        auto& centre=previewCentres[i];
        std::uintptr_t model=0,geometry=0;
        const auto row=selector+0x128+0x58*i;
        if(centre.modified&&Read(row,model)&&model==centre.model&&ModelGeometry(model,geometry)&&geometry==centre.geometry)
            reinterpret_cast<SetModelPose>(setModelFrame)(reinterpret_cast<void*>(model),&centre.native.basis,&centre.native.position);
        centre.modified=false;
    }
}
inline void LayoutModels(unsigned count,unsigned selected,float liftBlend) {
    using NativeCameraMath::Vec3;
    using namespace NativeCameraMath;
    using SetPosition=void(__thiscall*)(void*,const Vec3*);
    selection={};
    for(unsigned i=0;i<count;++i){
        const auto row=selector+0x128+0x58*i;
        std::uintptr_t model=0,geometry=0,table=0,set=0;
        if(!Read(row,model)||!ModelGeometry(model,geometry)||
           !Read(model,table)||!Read(table+0x38,set)||set<image+0x1000||set>=image+0x300000)continue;
        CameraPose native;
        const bool haveBasis=Read(geometry,native)&&Finite(native.position)&&Finite(native.basis.right)&&
            Finite(native.basis.up)&&Finite(native.basis.forward);
        auto basis=native.basis;
        const float scale=haveBasis?std::sqrt(Dot(basis.right,basis.right)):0.f;
        auto& centre=previewCentres[i];
        if(centre.geometry!=geometry){
            Vec3 local,extent;
            // The binocular display clone can be larger than the other gear
            // and far from its own origin. Center and size its visible bounds.
            const bool bounded=readBounds&&readBounds(model,local,extent);
            std::uint32_t reference=0;
            Read(selector+0xDC+i*0x58,reference);
            const auto resolve=[&](std::uint32_t ref){
                using Resolve=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
                return ref&&database?reinterpret_cast<Resolve>(NativeProfile::Address(image,0x299A0))(
                    reinterpret_cast<void*>(database),ref):0;
            };
            const auto item=resolve(reference);
            const auto read=[](auto at,auto& value){return Read(at,value);};
            const bool binoculars=NativeReference::ItemTemplateIs(item,"Item_Binoculars_01",read,resolve);
            const float radius=bounded?std::max({extent.x,extent.y,extent.z}):0.f;
            float preview=binoculars&&radius>0.f?std::min(scale,12.f/radius):scale;
            if(NativeWeaponMath::WeaponClass(item,read))preview*=.75f;
            centre={geometry,bounded?local:Vec3{},preview,0.f,binoculars};
        }
        centre.lift+=((i==selected?15.f:0.f)-centre.lift)*liftBlend;
        if(centre.binoculars&&i!=selected)centre.lift=0.f;
        const auto base=SlotPosition(SlotPhase(i,selected,count)+scrollOffset,count);
        const auto slot=Add(base,{0.f,centre.lift,0.f});
        const float desired=centre.scale*(i==selected?1.25f:1.f);
        const bool level=presentationValid&&floorValid;
        if(setModelFrame&&desired>.05f&&desired<4.f&&scale>.05f&&scale<4.f&&(level||std::fabs(desired-scale)>.001f)){
            const auto ratio=desired/scale;
            basis={Scale(basis.forward,ratio),Scale(basis.up,ratio),Scale(basis.right,ratio)};
            if(level)basis=KeepLevel(basis,presentationPalm.basis,presentationFloor);
            const auto position=CentredModelPosition(slot,basis,centre.local);
            centre.native=native;centre.model=model;centre.modified=true;
            reinterpret_cast<SetModelPose>(setModelFrame)(reinterpret_cast<void*>(model),&basis,&position);
        }else{
            const auto position=haveBasis?CentredModelPosition(slot,basis,centre.local):slot;
            reinterpret_cast<SetPosition>(set)(reinterpret_cast<void*>(model),&position);
        }
        if(i==selected){
            Read(selector+0xDC+i*0x58,selection.reference);
            selection.position=base;
        }
    }
}
inline bool Step(int direction) {
    if(!Owned())return false;
    unsigned count=0,selected=0;
    if(!Read(selector+0xD8,count)||count>InventoryWheel::VisibleCapacity)return false;
    if(!count)return true;
    if(!Read(selector+0xC4,selected)||selected>=count)return false;
    // Feed the native animator its own pose on the next step. Only the
    // render-facing clone receives the inverse palm rotation.
    RestorePreviewPoses(count);
    const DWORD now=GetTickCount();
    const float elapsed=static_cast<float>(now-scrollTick);
    scrollOffset*=std::exp(-elapsed/55.f);
    scrollTick=now;
    if(direction&&count>1){
        const unsigned previous=windowFirst+selected;
        // Leave a neighbour beyond the selected model in the scroll direction.
        // Shift the window at its edge, reusing the same catalogue order.
        const bool atEdge=direction>0?selected+2>=count:selected<=1;
        if(catalog.size()>count&&atEdge){
            const auto next=InventoryWheel::Wrap(static_cast<int>(windowFirst+selected)+direction,static_cast<unsigned>(catalog.size()));
            ClearModels();
            if(!ShowWindow(next))return false;
        }else Call(selector,direction>0?Next:Previous);
        if(!Read(selector+0xC4,selected)||selected>=count)return false;
        if(windowFirst+selected!=previous)
            scrollOffset=std::remainder(scrollOffset+direction*FullTurn/count,FullTurn);
    }
    Call(selector,AnimateModels);
    LayoutModels(count,selected,1.f-std::exp(-elapsed/55.f));
    return true;
}

inline NativeCameraMath::CameraPose PalmFrame(const NativeCameraMath::CameraPose& wrist,float units) {
    using namespace NativeCameraMath;
    // Move from wrist to palm along the fingers, then above the palm along
    // its own normal. The pivot and the plane share the same wrist frame.
    const Vec3 offset=Add(Scale(wrist.basis.right,.065f),Scale(wrist.basis.forward,.085f));
    return {{Scale(wrist.basis.right,-1.f),wrist.basis.forward,Scale(wrist.basis.up,-1.f)},
            Add(wrist.position,Scale(offset,units))};
}

inline void FollowPalm(const NativeCameraMath::CameraPose& wrist,const NativeCameraMath::CameraPose& head,float units) {
    using namespace NativeCameraMath;
    presentationValid=ValidatePose(wrist,.05f)&&ValidatePose(head,.05f)&&std::isfinite(units)&&units>0.f;
    if(!presentationValid)return;
    presentationPalm=PalmFrame(wrist,units);
    if(floorValid||!camera)return;
    auto forward=Scale(head.basis.forward,-1.f);forward.y=0.f;
    const float length=std::hypot(forward.x,forward.z);
    if(length>.05f){
        forward=Scale(forward,1.f/length);
        constexpr Vec3 up{0,1,0};
        presentationFloor={forward,up,Cross(up,forward)};
        floorValid=true;
    }
}
inline void ResetPresentation(){presentationValid=floorValid=false;}

inline bool Project(float* output,const float fov[4],NativeCameraMath::Vec3 anchor,float units,
        const NativeCameraMath::CameraPose& stock,const std::array<NativeCameraMath::Vec3,3>& axes) {
    using namespace NativeCameraMath;
    if(!output||std::fabs(output[11]-1.f)>.01f||!Finite(anchor)||!std::isfinite(units)||units<=0.f||
       anchor.z<.12f*units||anchor.z>1.8f*units||!ValidatePose(stock,.05f)||
       Dot(stock.position,stock.position)>500.f*500.f||!ValidateBasis({axes[2],axes[1],axes[0]},.05f))return false;
    float lens[16]{};
    if(!ApplyEyeProjection(lens,fov,.04f*units,2.8f*units,false))return false;
    // Native vertices already passed through the ItemViewer camera. Undo its
    // full pose so the scene's actual origin is the pivot in each eye.
    const auto map=[&](Vec3 point){
        return Add(Add(Scale(axes[0],point.x),Scale(axes[1],point.y)),Scale(axes[2],point.z));
    };
    const float scale=PreviewScale*units;
    const auto origin=Add(anchor,Scale(map(stock.position),scale));
    const Vec3 directions[]={stock.basis.right,stock.basis.up,stock.basis.forward};
    for(unsigned row=0;row<3;++row){
        const auto basis=map(directions[row]);
        for(unsigned col=0;col<4;++col)
            output[row*4+col]=scale*(basis.x*lens[col]+basis.y*lens[4+col]+basis.z*lens[8+col]);
    }
    for(unsigned col=0;col<4;++col)
        output[12+col]=lens[12+col]+origin.x*lens[col]+origin.y*lens[4+col]+origin.z*lens[8+col];
    // The selector moves into the live world backbuffer in VR. Reserve
    // a near depth range for the preview while keeping its own depth test
    // between parts of a model and between overlapping items.
    for(unsigned row=0;row<4;++row)
        output[row*4+2]*=.0625f;
    return true;
}
} // namespace NativeInventoryView

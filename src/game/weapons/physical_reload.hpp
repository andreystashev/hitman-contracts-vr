#pragma once
#include "native_weapon_math.hpp"
#include "game/character/native_arm_math.hpp"
#include "physical_reload_profiles.hpp"
#include <algorithm>

namespace PhysicalReload {
using namespace NativeCameraMath;
using NativeWeaponMath::Compose;
using NativeWeaponMath::Inverse;
using NativeWeaponMath::Transform;
constexpr float PalmAhead=.065f;

// All distances are virtual interaction tolerances. Part poses come from
// the rendered item and its model anchors.
struct Ammo {
    int loaded=0, reserve=0, capacity=0;
    bool chamber=false;
};
enum class Phase { Idle, Carry, Latched, Seating, Slide, Returning, Closing };
enum class Event { None, Eject, Seat, Chamber, Open, Close, Latch, Back, Forward, TakeSpare };
struct Hand {
    bool valid=false, pressed=false, released=false;
    CameraPose palm{};
};
struct MagazineShape {
    Vec3 grasp{}; // Mesh grip centre in the seated frame, in metres.
    float halfWidth=.012f, halfLength=.020f, top=.039f, tipZ=0.f;
};
inline MagazineShape DefaultShape(Prop prop) {
    switch(prop) {
    case Prop::CurvedMagazine:return {{0,-.024f,.004f},.015f,.031f,.056f};
    case Prop::BoxMagazine:return {{0,-.021f,0},.018f,.035f,.046f};
    case Prop::NarrowMagazine:return {{0,-.010f,0},.012f,.019f,.063f};
    case Prop::BeltBox:return {{0,-.016f,0},.047f,.050f,.039f};
    default:return {};
    }
}
struct Input {
    Hand hand{};
    bool eject=false, supportUnavailable=false;
    float units=100;
    std::uint32_t now=0;
    CameraPose pocket{}, receiver{}, slide{}, reachablePalm{};
    Feed feed=Feed::Magazine;
    Prop prop=Prop::PistolMagazine;
    MagazineShape shape{};
    unsigned support=0;
    unsigned roundsPerGrip=1;
    bool readyOnInsert=false, limitedReach=false, actionOnly=false, opensTube=false, handCyclesAction=true, wristAction=false;
    Vec3 roundDestination[2]{};
    float actionRadius=.092f;
    float actionTravel=.046f,actionBack=.055f,actionFront=.045f;
};
inline CameraPose Local(const CameraPose& parent,const CameraPose& world) {
    const auto basis=Inverse(parent.basis);
    return {Compose(world.basis,basis),Transform(basis,Subtract(world.position,parent.position))};
}
inline CameraPose World(const CameraPose& parent,const CameraPose& local) {
    return {Compose(local.basis,parent.basis),Add(parent.position,Transform(parent.basis,local.position))};
}
inline bool Near(Vec3 a,Vec3 b,float distance) {
    const auto delta=Subtract(a,b);
    return Dot(delta,delta)<=distance*distance;
}
inline bool ReachesPocket(const Input& input) {
    const auto reaches=[&](Vec3 point){
        const auto delta=Subtract(point,input.pocket.position);
        // A capsule beside the body leaves room to grab higher or lower
        // than the displayed spare without moving its visual anchor.
        const float height=std::clamp(delta.y,-.26f*input.units,.16f*input.units);
        const Vec3 fromAxis{delta.x,delta.y-height,delta.z};
        const float radius=.24f*input.units;
        return Dot(fromAxis,fromAxis)<=radius*radius;
    };
    return reaches(input.hand.palm.position)||
        reaches(Subtract(input.hand.palm.position,Scale(input.hand.palm.basis.right,PalmAhead*input.units)));
}
inline bool ReachesAction(const Input& input) {
    const auto& action=input.slide;
    const auto reaches=[&](Vec3 point){
        const auto gap=Subtract(point,action.position);
        const float along=std::clamp(Dot(gap,action.basis.forward),-input.actionBack*input.units,input.actionFront*input.units);
        return Near(point,Add(action.position,Scale(action.basis.forward,along)),input.actionRadius*input.units);
    };
    return reaches(input.hand.palm.position)||
        reaches(Subtract(input.hand.palm.position,Scale(input.hand.palm.basis.right,PalmAhead*input.units)));
}
inline void WidenBoltReachForChambering(Input& input){
    input.actionRadius=std::max(input.actionRadius,.125f);
    input.actionBack=std::max(input.actionBack,.07f);
    input.actionFront=std::max(input.actionFront,.055f);
}
inline bool GripsActionHandle(const Input& input,bool needsChamber=false){
    if(!input.hand.valid||!input.handCyclesAction)return false;
    // The long fallback envelope makes a rack forgiving with no competing
    // grip. When the foregrip also accepts the hand, require actual contact
    // near the projecting handle, or a reach along it when a round needs chambering.
    if(needsChamber)return ReachesAction(input);
    const float reach=std::min(input.actionRadius,.078f)*input.units;
    const auto& palm=input.hand.palm;
    const auto wrist=Subtract(palm.position,Scale(palm.basis.right,PalmAhead*input.units));
    return Near(palm.position,input.slide.position,reach)||Near(wrist,input.slide.position,reach);
}
inline Vec3 Blend(Vec3 a,Vec3 b,float t){return Add(a,Scale(Subtract(b,a),t));}
inline Basis SwingHinge(Basis part,Vec3 right,float radians){
    const float cosine=std::cos(radians),sine=std::sin(radians);
    const auto rotate=[&](Vec3 axis){
        return Add(Add(Scale(axis,cosine),Scale(Cross(right,axis),sine)),Scale(right,Dot(right,axis)*(1.f-cosine)));
    };
    return {rotate(part.forward),rotate(part.up),rotate(part.right)};
}
inline CameraPose Interpolate(const CameraPose& a,const CameraPose& b,float t) {
    if(t<=0.f)return a;
    if(t>=1.f)return b;
    // Follow the shortest turn of the feed axis, then align the twist.
    // Basis-vector interpolation collapses halfway through a 180-degree turn.
    Vec3 axis;
    if(!NativeArmMath::Unit(Cross(a.basis.forward,b.basis.forward),axis))axis=a.basis.up;
    const float angle=std::acos(std::clamp(Dot(a.basis.forward,b.basis.forward),-1.f,1.f));
    const auto aligned=SwingHinge(a.basis,axis,angle);
    const float roll=std::atan2(Dot(Cross(aligned.up,b.basis.up),b.basis.forward),Dot(aligned.up,b.basis.up));
    const auto lead=SwingHinge(a.basis,axis,angle*t);
    return {SwingHinge(lead,lead.forward,roll*t),Blend(a.position,b.position,t)};
}
inline Vec3 GripCentre(const MagazineShape& shape) {
    return {.135f-shape.halfLength,0,.014f+shape.halfWidth};
}
inline CameraPose GripMount(const MagazineShape& shape,unsigned support,float units) {
    // Native wrist X follows the fingers and Z faces the palm. The top of
    // the magazine points to the thumb in either hand.
    const float thumb=support?1.f:-1.f;
    CameraPose mount{{{1,0,0},{0,thumb,0},{0,0,-thumb}},Scale(GripCentre(shape),units)};
    mount.position=Subtract(mount.position,Transform(mount.basis,Scale(shape.grasp,units)));
    return mount;
}
inline CameraPose LooseRoundMount(unsigned support,Prop prop,float units) {
    const float thumb=support?1.f:-1.f;
    const Vec3 nose{.48f,.8772685f*thumb,0};
    const Vec3 palm{0,0,1};
    return {{nose,palm,Cross(palm,nose)},
            Scale({(prop==Prop::Shell?.112f:.118f)-PalmAhead,.023f*thumb,.043f},units)};
}
inline CameraPose SpareMount(const Input& input){
    if(Detachable(input.feed))return GripMount(input.shape,input.support,input.units);
    auto mount=LooseRoundMount(input.support,input.prop,input.units);
    mount.position.x+=PalmAhead*input.units;
    return mount;
}
inline CameraPose WristForSpare(const CameraPose& spare,const CameraPose& mount){
    const auto inverse=Inverse(mount.basis);
    return World(spare,{inverse,Transform(inverse,Scale(mount.position,-1.f))});
}
inline bool RoundContact(const Input& in,const CameraPose& round) {
    if(!Near(round.position,in.receiver.position,.075f*in.units))return false;
    const auto local=Local(in.receiver,round);
    return in.feed==Feed::Tube||local.position.z<=.021f*in.units;
}
inline CameraPose GripWrist(const CameraPose& magazine,const MagazineShape& shape,unsigned support,float units) {
    return WristForSpare(magazine,GripMount(shape,support,units));
}
inline bool Guides(const Input& in,const CameraPose& magazine,bool latched) {
    const auto local=Local(in.receiver,magazine);
    const auto centre=local.position;
    const float units=in.units;
    // The inner zone measures the body of the spare. At this distance the
    // guide can correct its orientation, even with the controller inverted.
    if(centre.y<=.023f*units&&Near(centre,{0,-.037f*units,0},.063f*units))return true;
    const Vec3 lead=Scale({in.shape.grasp.x,in.shape.top,in.shape.tipZ},in.units);
    const auto tip=Subtract(Add(local.position,Transform(local.basis,lead)),lead);
    const float across=tip.x/((latched?.143f:.092f)*in.units);
    const float length=tip.z/((latched?.165f:.110f)*in.units);
    return across*across+length*length<=1.f&&
        tip.y>=(latched?-.21f:-.14f)*in.units&&tip.y<=(latched?.048f:.021f)*in.units&&
        std::abs(local.position.x)<=(latched?.175f:.128f)*in.units&&
        std::abs(local.position.z)<=(latched?.193f:.147f)*in.units&&
        local.position.y<=(latched?.045f:.023f)*in.units&&
        local.basis.up.y>(latched?.22f:.43f)&&local.basis.forward.z>(latched?.08f:.27f);
}
inline CameraPose SwingPart(const CameraPose& part,Vec3 pivot,Vec3 axis,float radians){
    const auto rotation=SwingHinge({{0,0,1},{0,1,0},{1,0,0}},axis,radians);
    return {SwingHinge(part.basis,axis,radians),Add(pivot,Transform(rotation,Subtract(part.position,pivot)))};
}
inline CameraPose Magnum500RearFace(const CameraPose& cylinder) {
    return World(cylinder,{{{0,0,1},{0,1,0},{1,0,0}},{0,-1.45f,-8.83f}});
}
inline Vec3 Magnum500RoundOffset(unsigned chamber,float units) {
    // Centres sampled from material 425 on the stock cylinder's rear face.
    constexpr Vec3 holes[]={{0,1.63f,0},{1.51f,.48f,0},{.92f,-1.32f,0},{-.92f,-1.32f,0},{-1.51f,.48f,0}};
    auto offset=holes[std::min(chamber,static_cast<unsigned>(Magnum500Chambers-1))];
    offset.z=.020f*units-.12f;
    return offset;
}
inline float Smooth(float t) {
    t=std::clamp(t,0.f,1.f);
    return t*t*(3.f-2.f*t);
}

struct Reload {
    static constexpr std::uint32_t GuideMs=105;
    static constexpr float MagazineSeatMs=165.f;
    bool inserted=true, pulled=false, coverOpen=false;
    Phase phase=Phase::Idle;
    std::uint32_t started=0, coverChanged=0, finishGuide=0;
    CameraPose handOffset{}, magazine{}, dockStart{};
    Vec3 slideStart{};
    float travel=0, returnTravel=0, latchDepth=0;
    int spareRounds=0;

    bool OwnsGrip() const {
        return phase==Phase::Carry||phase==Phase::Latched||phase==Phase::Slide||phase==Phase::Closing;
    }
    bool CompletingReleasedMotion() const { return phase==Phase::Seating||phase==Phase::Returning; }
    void CancelGesture() {
        phase=Phase::Idle;
        pulled=false;
        travel=0;
        spareRounds=0;
    }
    bool BlocksFire() const { return coverOpen||phase==Phase::Slide||phase==Phase::Returning||phase==Phase::Closing; }
    bool MagazineVisible() const {
        return phase==Phase::Carry||phase==Phase::Latched||phase==Phase::Seating;
    }
    float SeatProgress(const Input& in,unsigned round=0) const {
        const auto elapsed=in.now-started;
        const float duration=Detachable(in.feed)?MagazineSeatMs:125.f;
        return elapsed<finishGuide?0.f:Smooth(float(elapsed-finishGuide)/duration-static_cast<float>(round));
    }
    CameraPose GuideOffset(Feed feed) const {
        const Vec3 offset=Detachable(feed)||feed==Feed::Tube?Vec3{0,latchDepth,0}:Vec3{0,0,latchDepth};
        return {{{0,0,1},{0,1,0},{1,0,0}},offset};
    }
    CameraPose RoundPose(const Input& in,unsigned index)const {
        const auto offset=in.roundDestination[index];
        const auto spread=spareRounds>1?
            Vec3{(index?1.f:-1.f)*(in.prop==Prop::Shell?.0125f:.0080f)*in.units,0,0}:Vec3{};
        if(phase==Phase::Carry)return World(magazine,CameraPose{{{0,0,1},{0,1,0},{1,0,0}},spread});
        if(phase==Phase::Latched||in.now-started<finishGuide){
            const float amount=phase==Phase::Latched?Smooth(float(in.now-started)/float(GuideMs)):
                Smooth(float(in.now-started)/std::max(1.f,static_cast<float>(finishGuide)));
            auto pose=magazine;
            pose.position=Add(pose.position,Blend(Transform(magazine.basis,spread),Transform(in.receiver.basis,offset),amount));
            return pose;
        }
        auto pose=Interpolate(World(in.receiver,GuideOffset(in.feed)),in.receiver,SeatProgress(in,index));
        pose.position=Add(pose.position,Transform(in.receiver.basis,offset));
        return pose;
    }
    void StartSeating(const Input& in,std::uint32_t alignTime){
        dockStart=Local(in.receiver,magazine);
        finishGuide=alignTime;
        phase=Phase::Seating;
        started=in.now;
    }
    int SpareCount(const Input& in,const Ammo& ammo) const {
        if(ammo.reserve<=0)return 0;
        if(Detachable(in.feed))return !inserted&&(in.feed!=Feed::Belt||coverOpen)?std::min(ammo.capacity,ammo.reserve):0;
        if(!coverOpen&&(in.feed!=Feed::Tube||in.opensTube))return 0;
        const int room=ammo.capacity-ammo.loaded;
        return std::max(0,std::min({room,ammo.reserve,static_cast<int>(in.roundsPerGrip)}));
    }
    int PocketSpare(const Input& in,const Ammo& ammo) const {
        return phase==Phase::Idle&&in.hand.valid&&!in.actionOnly&&!in.supportUnavailable&&ReachesPocket(in)?
            SpareCount(in,ammo):0;
    }
    float CoverAmount(std::uint32_t now) const {
        if(!coverChanged)return coverOpen?1.f:0.f;
        const float t=Smooth(float(now-coverChanged)/135.f);
        return coverOpen?t:1.f-t;
    }
    Event SetCover(const Input& in,Ammo& ammo,bool open) {
        CancelGesture();
        coverOpen=open;coverChanged=in.now;
        if(in.feed==Feed::Cylinder){
            ammo.chamber=!open&&ammo.loaded>0;
        }else if(in.feed==Feed::Break){
            if(open&&in.eject){
                ammo.reserve+=ammo.loaded;
                ammo.loaded=0;
                ammo.chamber=false;
            }else if(!open)ammo.chamber=ammo.loaded>0;
        }
        if(in.opensTube&&!open)ammo.chamber=ammo.loaded>0;
        return open?Event::Open:Event::Close;
    }

    Event Step(const Input& in,Ammo& ammo) {
        if(in.eject&&in.feed==Feed::Break&&phase!=Phase::Seating)return SetCover(in,ammo,!coverOpen);
        if(!in.hand.valid) {
            CancelGesture();
            return Event::None;
        }
        const float units=in.units;
        const bool detachable=Detachable(in.feed);
        const bool hasCover=HasCover(in.feed)||in.opensTube;
        const auto& hand=in.hand.palm;
        auto actionHand=hand;
        if(in.wristAction)actionHand.position=Subtract(hand.position,Scale(hand.basis.right,PalmAhead*units));
        const auto& carryHand=in.limitedReach?in.reachablePalm:hand;
        switch(phase) {
        case Phase::Idle:
            if(in.eject&&hasCover&&coverOpen)return SetCover(in,ammo,false);
            if(in.eject&&detachable&&inserted) {
                const int chambered=ammo.chamber&&in.feed!=Feed::Belt?1:0;
                ammo.reserve+=ammo.loaded-chambered;
                ammo.loaded=chambered;
                ammo.chamber=chambered!=0;
                inserted=false;
                if(hasCover){coverOpen=true;coverChanged=in.now;}
                return Event::Eject;
            }
            if(in.eject&&hasCover)return SetCover(in,ammo,!coverOpen);
            if(!in.hand.pressed||in.supportUnavailable) return Event::None;
            if((spareRounds=PocketSpare(in,ammo))>0) {
                handOffset=SpareMount(in);
                // The captured prop is wrist-local. Interaction palm poses
                // add the short reach offset for pocket and contact tests.
                handOffset.position.x-=PalmAhead*units;
                magazine=World(carryHand,handOffset);
                phase=Phase::Carry;
                return Event::TakeSpare;
            } else if(in.handCyclesAction&&ReachesAction(in)) {
                if(coverOpen)phase=Phase::Closing;
                else if(in.feed==Feed::Cylinder||in.feed==Feed::Break)return SetCover(in,ammo,true);
                else {
                    slideStart=Local(in.slide,actionHand).position;
                    phase=Phase::Slide;
                    pulled=false;
                }
            }
            break;
        case Phase::Carry: {
            magazine=World(carryHand,handOffset);
            const bool contact=detachable?Guides(in,magazine,false):RoundContact(in,magazine);
            if(in.hand.released&&!contact){
                CancelGesture();
                break;
            }
            if(contact) {
                dockStart=Local(in.receiver,magazine);
                latchDepth=detachable?-.044f*units:std::clamp(in.feed==Feed::Tube?dockStart.position.y:dockStart.position.z,-.055f*units,0.f);
                phase=Phase::Latched;
                started=in.now;
                if(in.hand.released)StartSeating(in,GuideMs);
                return Event::Latch;
            }
            break;
        }
        case Phase::Latched: {
            const auto elapsed=in.now-started;
            const float t=Smooth(float(elapsed)/float(GuideMs));
            const auto held=World(carryHand,handOffset);
            const auto offset=Local(in.receiver,held).position;
            const bool inGuide=detachable?std::abs(offset.x)<.17f*units&&std::abs(offset.z)<.19f*units&&
                offset.y>-.22f*units&&offset.y<.06f*units:Near(held.position,in.receiver.position,.19f*units);
            if(!inGuide){
                if(in.hand.released)CancelGesture();
                else{phase=Phase::Carry;magazine=held;}
                break;
            }
            const auto guide=GuideOffset(in.feed);
            magazine=World(in.receiver,Interpolate(dockStart,guide,t));
            if(in.hand.released) {
                StartSeating(in,std::min(GuideMs-std::min(elapsed,GuideMs),45u));
            }
            break;
        }
        case Phase::Seating: {
            if(in.now-started<finishGuide){
                magazine=World(in.receiver,Interpolate(dockStart,GuideOffset(in.feed),Smooth(float(in.now-started)/float(finishGuide))));
                break;
            }
            const float t=SeatProgress(in);
            magazine=Interpolate(World(in.receiver,GuideOffset(in.feed)),in.receiver,t);
            const unsigned last=detachable?0:static_cast<unsigned>(std::max(0,spareRounds-1));
            if(SeatProgress(in,last)<1.f)break;
            const int spare=std::min(spareRounds,SpareCount(in,ammo));
            CancelGesture();
            if(spare<=0) break;
            ammo.reserve-=spare;
            if(detachable){
                ammo.loaded=spare+(ammo.chamber?1:0);
                inserted=true;
                if(in.readyOnInsert){ammo.chamber=true;coverOpen=false;coverChanged=in.now;}
            }else ammo.loaded+=spare;
            return Event::Seat;
        }
        case Phase::Slide: {
            const auto point=Local(in.slide,actionHand).position;
            if(!in.hand.released&&
               (std::abs(point.x-slideStart.x)>.15f*units||std::abs(point.y-slideStart.y)>.15f*units)) {
                CancelGesture();
                break;
            }
            if(!in.hand.released)
                travel=std::clamp((slideStart.z-point.z)/units,0.f,in.actionTravel);
            const bool back=!pulled&&travel>=in.actionTravel*.61f;
            pulled|=back;
            if(in.hand.released||(pulled&&travel<=.006f)) {
                returnTravel=travel;
                phase=Phase::Returning;
                started=in.now;
                if(pulled)return Event::Forward;
            }
            if(back)return Event::Back;
            break;
        }
        case Phase::Returning: {
            const float t=Smooth(float(in.now-started)/85.f);
            travel=returnTravel*(1.f-t);
            if(t<1.f) break;
            const bool cycle=pulled;
            CancelGesture();
            if(!cycle) break;
            if(ammo.chamber&&ammo.loaded>0) --ammo.loaded;
            ammo.chamber=(!detachable||inserted)&&ammo.loaded>0;
            return Event::Chamber;
        }
        case Phase::Closing:
            if(in.hand.released)return SetCover(in,ammo,false);
            if(!Near(hand.position,in.slide.position,.20f*units))CancelGesture();
            break;
        }
        return Event::None;
    }
};

struct Edge {
    bool armed=false, down=false;
    void Update(bool valid,float amount,Hand& hand) {
        hand.pressed=hand.released=false;
        hand.valid=valid&&std::isfinite(amount)&&amount>=0.f&&amount<=1.f;
        if(!hand.valid) { *this={}; return; }
        const bool next=down?amount>.25f:amount>=.65f;
        hand.pressed=next&&!down&&armed;
        hand.released=!next&&down&&armed;
        if(amount<=.25f) armed=true;
        down=next;
    }
};
} // namespace PhysicalReload

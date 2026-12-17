#pragma once
#include "game/weapons/native_weapon_math.hpp"
#include <array>
#include <cstdint>
#include <limits>

namespace NativeHandContact {
using namespace NativeCameraMath;
inline constexpr CameraPose LocalWrist{{{0,0,1},{0,1,0},{1,0,0}},{}};

struct Shape {
    Vec3 end[8]{};
    unsigned count=0;
    float radiusMetres=.025f;
    bool firearm=false;
    void Push(Vec3 point){if(count<std::size(end))end[count++]=point;}
    void AddBounds(const CameraPose& model,Vec3 centre,Vec3 extent){
        const Vec3 axes[]{{extent.x,0,0},{0,extent.y,0},{0,0,extent.z}};
        for(const auto axis:axes)for(const float sign:{-1.f,1.f})
            Push(Add(model.position,NativeWeaponMath::Transform(model.basis,Add(centre,Scale(axis,.88f*sign)))));
    }
};
struct Hand {
    CameraPose wrist{},previous{};
    Vec3 shoulder{},backward{},previousOffset{},previousBodyOffset{},previousTarget{},bodyTravel{};
    Shape item{};
    float grip=0.f,elapsedSeconds=0.f;
    std::uint32_t ignoredBody=0,carriedItem=0;
    bool active=false,hasPrevious=false,sameItem=false,unresolved=false,moving=false,softPalm=true;
};
struct Hit {
    Vec3 point{},normal{};
    bool hit=false;
};
struct Result {
    Vec3 offset[2]{},bodyOffset[2]{};
    unsigned palmMask=0,itemMask=0,unresolvedMask=0;
};

struct Capsule {
    Vec3 a{},b{};
    float radius=0.f;
    std::uint32_t reference=0;
};
inline Vec3 AxisPoint(Vec3 p,const Capsule& shape) {
    const auto axis=Subtract(shape.b,shape.a);
    const auto length2=Dot(axis,axis);
    return length2>.0001f?Add(shape.a,Scale(axis,std::clamp(Dot(Subtract(p,shape.a),axis)/length2,0.f,1.f))):shape.a;
}
// Exact entry to the cylinder or either rounded cap. A point already inside
// can move out along the outward normal, as it can with native world geometry.
inline float Enter(Vec3 from,Vec3 to,const Capsule& shape,Hit& hit) {
    constexpr float miss=std::numeric_limits<float>::infinity();
    const auto delta=Subtract(to,from);
    const auto axisPoint=AxisPoint(from,shape);
    const auto radial=Subtract(from,axisPoint);
    const float r2=shape.radius*shape.radius,radial2=Dot(radial,radial);
    const auto normalized=[](Vec3 v,Vec3 fallback){
        const auto len=Dot(v,v);
        return len>1.e-6f?Scale(v,1.f/std::sqrt(len)):fallback;
    };
    if(radial2<r2){
        const auto normal=normalized(radial,normalized(Scale(delta,-1.f),{0,1,0}));
        if(Dot(delta,normal)>=0.f)return miss;
        hit={Add(axisPoint,Scale(normal,shape.radius)),normal,true};
        return 0.f;
    }
    const auto root=[&](Vec3 start,Vec3 step){
        const float a=Dot(step,step),b=Dot(start,step),c=Dot(start,start)-r2;
        const auto discriminant=b*b-a*c;
        if(a<.000001f||b>=0.f||discriminant<0.f)return miss;
        const float t=(-b-std::sqrt(discriminant))/a;
        return t>=0.f&&t<=1.f?t:miss;
    };
    float best=std::min(root(Subtract(from,shape.a),delta),root(Subtract(from,shape.b),delta));
    const auto axis=Subtract(shape.b,shape.a);
    const float axisLength2=Dot(axis,axis);
    if(axisLength2>.0001f){
        const auto start=Subtract(from,shape.a);
        const float phase=Dot(start,axis)/axisLength2,step=Dot(delta,axis)/axisLength2;
        const float t=root(Subtract(start,Scale(axis,phase)),Subtract(delta,Scale(axis,step)));
        const float at=phase+t*step;
        if(t<best&&at>=0.f&&at<=1.f)best=t;
    }
    if(!std::isfinite(best))return miss;
    const auto point=Add(from,Scale(delta,best));
    hit={point,normalized(Subtract(point,AxisPoint(point,shape)),{0,1,0}),true};
    return best;
}

struct Bodies {
    std::array<Capsule,112> parts{};
    unsigned count=0;
    void Add(std::uint32_t reference,Vec3 a,Vec3 b,float radius){
        if(reference&&Finite(a)&&Finite(b)&&radius>0.f&&count<parts.size())parts[count++]={a,b,radius,reference};
    }
    void Trace(Vec3 from,Vec3 to,std::uint32_t ignored,float nearest,Hit& hit)const{
        const Vec3 low{std::min(from.x,to.x),std::min(from.y,to.y),std::min(from.z,to.z)};
        const Vec3 high{std::max(from.x,to.x),std::max(from.y,to.y),std::max(from.z,to.z)};
        for(unsigned i=0;i<count;++i){
            const auto& part=parts[i];
            const auto a=part.a,b=part.b;const float r=part.radius;
            if(part.reference==ignored||std::min(a.x,b.x)-r>high.x||std::max(a.x,b.x)+r<low.x||
               std::min(a.y,b.y)-r>high.y||std::max(a.y,b.y)+r<low.y||
               std::min(a.z,b.z)-r>high.z||std::max(a.z,b.z)+r<low.z)continue;
            Hit other;
            const auto at=Enter(from,to,part,other);
            if(at<nearest){nearest=at;hit=other;}
        }
    }
};

// Recover a previous contact gradually when a ray clears a trim edge or
// misses for one sample. A deliberate pull away from the surface consumes
// this offset directly, so a retreat never fights the tracked controller.
inline Vec3 RecoverOffset(const Hand& hand,float units,bool wristClear=false){
    if(!hand.hasPrevious||(hand.item.firearm&&!hand.sameItem))return {};
    const auto offset=hand.previousOffset;
    const float length=std::sqrt(Dot(offset,offset));
    if(!std::isfinite(length)||length<.0008f*units)return {};
    const auto outward=Scale(offset,1.f/length);
    const auto motion=Subtract(hand.wrist.position,hand.previousTarget);
    // Once the near-side sweep clears, let locomotion consume some of
    // the old retraction as the player passes an edge of a doorway.
    const float passage=wristClear?std::max(0.f,-Dot(hand.bodyTravel,outward)):0.f;
    const float remaining=std::max(0.f,length-std::max(0.f,Dot(motion,outward))-passage);
    const float dt=std::clamp(hand.elapsedSeconds,0.f,.05f);
    const float release=hand.item.firearm?
        std::min(remaining*(1.f-std::exp(-dt/.043f)),1.75f*units*dt):
        std::min(remaining*(1.f-std::exp(-dt/.025f)),2.5f*units*dt);
    return Scale(outward,remaining-release);
}
inline Vec3 UnverifiedOffset(const Hand& hand,float units){
    // Bridge an unavailable query with the last local correction.
    // Always follow current tracking and locomotion while the query recovers.
    return RecoverOffset(hand,units,true);
}

struct Reach {
    float units;
    Vec3 Limit(Vec3 offset) const {
        // This limit belongs to the obstacle correction, independently of
        // where the other wrist is. A player running sideways can put both
        // controllers at the same lateral coordinate next to a wall.
        const float size=std::hypot(offset.x,offset.z),maximum=1.25f*units;
        const float horizontal=size>maximum?maximum/size:1.f;
        return {offset.x*horizontal,std::clamp(offset.y,-.55f*units,.55f*units),offset.z*horizontal};
    }
};

inline float Length(Vec3 v){return std::sqrt(Dot(v,v));}
inline Vec3 SoftBodyOffset(const Hand& hand,Vec3 wrist,const Bodies& bodies,float units){
    if(!hand.active||!hand.softPalm||hand.item.count||hand.ignoredBody)return {};
    const auto reach=Scale(hand.wrist.basis.right,(.14f-.04f*std::clamp(hand.grip,0.f,1.f))*units);
    const auto tip=Add(wrist,reach);
    Hit hit;
    bodies.Trace(wrist,tip,0,1.f,hit);
    Vec3 target{};
    if(hit.hit){
        const float depth=std::max(0.f,Dot(Subtract(hit.point,tip),hit.normal));
        target=Scale(hit.normal,std::min(.032f*units,.38f*depth));
    }
    const float dt=std::clamp(hand.elapsedSeconds,0.f,.05f);
    const float weight=hand.hasPrevious?1.f-std::exp(-dt/.032f):1.f;
    return Add(hand.previousBodyOffset,Scale(Subtract(target,hand.previousBodyOffset),weight));
}
inline bool SweepFromHistory(const Hand& hand,float units){
    // Keep the sweep while crossing an edge. If the controller comes
    // to rest past a jamb, let the current shape and verified transition
    // finish retracting instead of repeatedly colliding with its old side.
    constexpr float maxFreeOffset=.032f;
    return hand.hasPrevious&&!hand.unresolved&&(hand.moving||
        Dot(hand.previousOffset,hand.previousOffset)<maxFreeOffset*maxFreeOffset*units*units);
}

template<class Trace>
bool Separate(Vec3 from,Vec3 to,float margin,Trace& trace,const Reach& reach,Vec3& offset,bool& blocked,bool& unresolved,
              float cushion=0.f,const Hand* history=nullptr,Vec3 backward={},bool anchored=false) {
    const auto delta=Subtract(to,from);
    const float length=std::sqrt(Dot(delta,delta));
    if(length<.02f)return true;
    const auto direction=Scale(delta,1.f/length);
    Hit hit;
    if(!trace(from,Add(to,Scale(direction,margin+cushion)),hit))return false;
    if(!hit.hit)return true;
    const auto normalLength=Dot(hit.normal,hit.normal);
    if(!Finite(hit.point)||!std::isfinite(normalLength))return false;
    auto normal=normalLength>.5f?Scale(hit.normal,1.f/std::sqrt(normalLength)):Scale(direction,-1.f);
    const float approach=Dot(normal,direction);
    if(approach>0.f)normal=Scale(normal,-1.f);
    // When locomotion carries the shoulder past a jamb, the previous
    // frame's swept surface can be behind the current arm. End that
    // contact here and let the current wrist and weapon probes take over.
    if(history&&std::fabs(normal.y)<.55f&&
       Dot(Subtract(history->shoulder,hit.point),normal)<-.045f*reach.units&&
       (Dot(history->bodyTravel,normal)<-.001f*reach.units||
        Dot(Subtract(to,hit.point),normal)<-.025f*reach.units))return true;
    // A sweep from the corrected wrist can keep striking the same trim
    // after the current shoulder path has gone around it. Once both raw
    // samples have crossed, let the current shape and bounded recovery
    // guide the hand. The first crossing still gets a swept test.
    if(history&&Dot(history->previousOffset,normal)>.018f*reach.units&&
       Dot(Subtract(Subtract(from,history->previousOffset),hit.point),normal)<-.015f*reach.units&&
       Dot(Subtract(to,hit.point),normal)<-.015f*reach.units)return true;
    const float applied=Dot(offset,normal);
    const float rawPenetration=margin-Dot(Subtract(to,hit.point),normal)+applied;
    float required=rawPenetration;
    // Work from the requested pose so the same contact cannot accumulate
    // the soft margin again on every frame or each probe touching the face.
    if(cushion>0.f&&std::fabs(rawPenetration)<cushion){
        const float blend=rawPenetration+cushion;
        required=blend*blend/(4.f*cushion);
    }
    const float penetration=required-applied;
    if(penetration>.0001f){
        auto retreat=Scale(normal,penetration);
        const float alignment=Dot(normal,backward);
        if(std::fabs(normal.y)<.55f&&alignment>.68f){
            // On a facing wall, take up the lost reach by folding the arm
            // back. The plane still gets the full required clearance.
            retreat=Scale(backward,penetration/alignment);
        }else if(!history&&std::fabs(normal.y)<.55f&&Dot(backward,backward)>.5f){
            // The end can cross from the front face to a thin side face
            // without appreciable controller movement. Try bringing the
            // pose back around that edge before using the side normal.
            const float along=margin-Dot(Subtract(to,hit.point),backward);
            const float maximum=std::min(along+.12f*reach.units,1.5f*penetration+.025f*reach.units);
            if(along>.008f*reach.units&&along<=maximum){
                const auto clearAt=[&](float distance,bool& clear){
                    const auto shift=Scale(backward,distance);
                    const auto end=Add(to,shift);
                    const auto start=anchored?from:Add(from,shift);
                    const auto path=Subtract(end,start);
                    const float span=Length(path);
                    Hit edge;
                    if(span>.02f&&!trace(start,Add(end,Scale(path,margin/span)),edge))return false;
                    clear=!edge.hit;
                    return true;
                };
                bool clear=false;
                if(!clearAt(along,clear))return false;
                if(clear)retreat=Scale(backward,along);
                else{
                    if(!clearAt(maximum,clear))return false;
                    if(clear){
                        float low=along,high=maximum;
                        for(unsigned n=0;n<3;++n){
                            const float middle=.5f*(low+high);
                            if(!clearAt(middle,clear))return false;
                            if(clear)high=middle;
                            else low=middle;
                        }
                        retreat=Scale(backward,high);
                    }
                }
            }
        }
        const auto wanted=Add(offset,retreat);
        offset=reach.Limit(wanted);
        blocked=true;
        unresolved=unresolved||Length(Subtract(offset,wanted))>.006f*reach.units;
    }
    return true;
}

template<class Trace>
bool Solve(const Hand (&hands)[2],bool coupled,float units,Trace trace,Result& result) {
    if(!std::isfinite(units)||units<=0)return false;
    Result next;
    coupled=coupled&&hands[0].active&&hands[1].active;
    const Reach reach{units};
    Vec3 recovery[2]{};
    unsigned sweepMask=0;
    const unsigned first=hands[1].item.firearm?1u:0u;
    for(unsigned side=0;side<2;++side){
        const auto& hand=hands[side];
        if(!hand.active)continue;
        if(!ValidatePose(hand.wrist,.05f)||!Finite(hand.shoulder)||
           !std::isfinite(hand.grip)||hand.item.count>std::size(hand.item.end))return false;
    }
    // Certify the wrist on the player's side of a surface first. A
    // controller can already be beyond a thin wall when it points a
    // gun into it, so a muzzle ray starting there is not a reliable test.
    for(const unsigned side:{1u,0u}){
        const auto& hand=hands[side];
        if(!hand.active)continue;
        const auto backward=hand.softPalm&&!hand.item.count&&!coupled?Vec3{}:hand.backward;
        auto& offset=next.offset[side];
        const auto wrist=[&]{return Add(hand.wrist.position,offset);};
        const auto ray=[&](Vec3 a,Vec3 b,Hit& hit){return trace(side,a,b,hit);};
        bool palm=false,swept=false,unresolved=false;
        if(!Separate(hand.shoulder,wrist(),.031f*units,ray,reach,offset,palm,unresolved,0.f,nullptr,backward,true))return false;
        if(SweepFromHistory(hand,units)&&
           !Separate(hand.previous.position,wrist(),.031f*units,ray,reach,offset,swept,unresolved,0.f,&hand,backward))return false;
        if(swept)sweepMask|=1u<<side;
        palm|=swept;
        if(palm)next.palmMask|=1u<<side;
        if(unresolved)next.unresolvedMask|=1u<<side;
        if(coupled)next.offset[1-side]=offset;
    }
    for(unsigned side=0;side<2;++side)if(!(next.palmMask&(coupled?3u:1u<<side))){
        recovery[side]=reach.Limit(RecoverOffset(hands[side],units,true));
        next.offset[side]=recovery[side];
    }
    if(coupled&&!next.palmMask){
        const auto shared=hands[first].item.firearm?recovery[first]:Scale(Add(recovery[0],recovery[1]),.5f);
        next.offset[0]=next.offset[1]=shared;
    }
    const auto constrain=[&](unsigned side,bool swept){
        const auto& hand=hands[side];
        if(!hand.active)return true;
        const auto backward=hand.softPalm&&!hand.item.count&&!coupled?Vec3{}:hand.backward;
        auto& offset=next.offset[side];
        const auto wrist=[&]{return Add(hand.wrist.position,offset);};
        const auto ray=[&](Vec3 a,Vec3 b,Hit& hit){return trace(side,a,b,hit);};
        bool palm=false,item=false,unresolved=false;
        const float cushion=swept&&hand.hasPrevious?.016f*units:0.f;
        const float fingers=std::clamp(hand.grip,0.f,1.f);
        const auto& basis=hand.wrist.basis;
        const float fingerLength=(.145f-.055f*fingers)*units;
        const auto fingertip=[&]{return Add(wrist(),Scale(basis.right,fingerLength));};
        if(swept&&SweepFromHistory(hand,units)){
            const auto previousTip=Add(hand.previous.position,Scale(hand.previous.basis.right,fingerLength));
            const auto travel=Subtract(fingertip(),previousTip);
            bool blocked=false;
            if(Dot(travel,travel)>.025f*.025f*units*units&&
               !Separate(previousTip,fingertip(),.023f*units,ray,reach,offset,blocked,unresolved,0.f,&hand,backward))return false;
            if(blocked)sweepMask|=1u<<side;
            palm|=blocked;
        }
        if(!Separate(wrist(),fingertip(),.023f*units,ray,reach,offset,palm,unresolved,cushion,nullptr,backward))return false;
        // Check small edges against an independent palm. A rigid weapon
        // already has its own local bounds, so avoid redundant finger rays
        // that can turn a trim edge into a correction of both wrists.
        if(!coupled&&!hand.item.firearm){
            const auto centre=Add(wrist(),Scale(basis.right,.055f*units));
            for(const auto flank:{basis.up,Scale(basis.up,-1.f),basis.forward,Scale(basis.forward,-1.f)})
                if(!Separate(centre,Add(centre,Scale(flank,.032f*units)),.012f*units,ray,reach,offset,palm,unresolved,cushion*.5f,nullptr,backward))return false;
        }
        for(unsigned n=0;n<hand.item.count;++n){
            const auto local=hand.item.end[n];
            if(!Finite(local)||Dot(local,local)>4.f*units*units)continue;
            const auto relative=NativeWeaponMath::Transform(basis,local);
            if(!Separate(wrist(),Add(wrist(),relative),hand.item.radiusMetres*units,ray,reach,offset,item,unresolved,cushion,nullptr,backward))return false;
        }
        if(palm)next.palmMask|=1u<<side;
        if(item)next.itemMask|=1u<<side;
        if(unresolved)next.unresolvedMask|=1u<<side;
        if(coupled)next.offset[1-side]=offset;
        return true;
    };
    if(!constrain(1,true)||!constrain(0,true))return false;
    // A second plane can shift a corrected hand or the coupled grip.
    if((next.palmMask||next.itemMask)&&(!constrain(1,false)||!constrain(0,false)))return false;
    const auto clearPose=[&](unsigned side,Vec3 offset,bool& clear){
        const auto& hand=hands[side];
        const auto wrist=Add(hand.wrist.position,offset);
        const auto& basis=hand.wrist.basis;
        const auto segment=[&](Vec3 a,Vec3 b,float margin){
            const auto travel=Subtract(b,a);
            const float distance=Length(travel);
            if(!clear||distance<.02f)return true;
            Hit surface;
            if(!trace(side,a,Add(b,Scale(travel,margin/distance)),surface))return false;
            clear=!surface.hit;
            return true;
        };
        const float fingerLength=(.145f-.055f*std::clamp(hand.grip,0.f,1.f))*units;
        if(!segment(hand.shoulder,wrist,.018f*units)||
           !segment(wrist,Add(wrist,Scale(basis.right,fingerLength)),.018f*units))return false;
        if(!coupled&&!hand.item.firearm){
            const auto centre=Add(wrist,Scale(basis.right,.055f*units));
            for(const auto flank:{basis.up,Scale(basis.up,-1.f),basis.forward,Scale(basis.forward,-1.f)})
                if(!segment(centre,Add(centre,Scale(flank,.032f*units)),.008f*units))return false;
        }
        for(unsigned n=0;n<hand.item.count;++n){
            const auto point=hand.item.end[n];
            if(!Finite(point)||Dot(point,point)>4.f*units*units)continue;
            if(!segment(wrist,Add(wrist,NativeWeaponMath::Transform(basis,point)),hand.item.radiusMetres*.75f*units))return false;
        }
        return true;
    };
    const auto settle=[&](unsigned side,unsigned mask){
        if(!((next.palmMask|next.itemMask)&mask))return true;
        const auto& hand=hands[side];
        if(!hand.hasPrevious||!hand.sameItem||hand.unresolved||
           (coupled&&(!hands[1-side].hasPrevious||!hands[1-side].sameItem||hands[1-side].unresolved)))return true;
        const auto goal=next.offset[side];
        const auto change=Subtract(goal,hand.previousOffset);
        const float step=(.004f+(hand.item.firearm?1.55f:2.f)*std::clamp(hand.elapsedSeconds,0.f,.017f))*units;
        const float shift=Length(change);
        if(shift<=step)return true;
        // Carry the previous correction with locomotion. Current shoulder
        // and grip probes still verify clearance from the new body position.
        const auto carried=Subtract(Add(hand.previous.position,hand.bodyTravel),hand.wrist.position);
        const auto delta=Subtract(goal,carried);
        const float distance=Length(delta);
        if(distance<=step)return true;
        const auto direct=Add(carried,Scale(delta,step/distance));
        const float back=Dot(delta,hand.backward);
        const auto retreat=Add(carried,Scale(hand.backward,std::clamp(back,0.f,step)));
        // Preserve the player's lateral hand movement whenever the new
        // pose still fits. Use the carried wrist at a newly obstructed face.
        const auto follow=Add(hand.previousOffset,Scale(change,step/shift));
        const auto safe=[&](Vec3 offset,bool& accepted){
            accepted=false;
            if(Length(Subtract(reach.Limit(offset),offset))>.001f*units)return true;
            bool clear=true;
            for(unsigned h=0;h<2;++h)if(mask&(1u<<h))
                if(!clearPose(h,offset,clear))return false;
            if(!clear)return true;
            for(unsigned h=0;h<2;++h)if(mask&(1u<<h))next.offset[h]=offset;
            accepted=true;return true;
        };
        bool accepted=false;
        if(!(sweepMask&mask)){
            if(!safe(follow,accepted))return false;
            if(accepted)return true;
        }
        if(hand.item.firearm){
            // A tiny contact normal flip can demand a large side shift.
            // Try taking up that error along the old firing line first,
            // but keep the exact requested orientation and both grips.
            const auto oldForward=hand.previous.basis.right;
            auto rear=Scale(oldForward,-1.f);
            rear.y=0.f;
            const auto span=Length(rear);
            if(span>.5f){
                const auto easeBack=Add(hand.previousOffset,Scale(rear,step/span));
                if(!safe(easeBack,accepted))return false;
                if(accepted)return true;
            }
        }
        for(const auto offset:{direct,retreat,carried}){
            if(!safe(offset,accepted))return false;
            if(accepted)return true;
        }
        // A rotating palm can catch an adjacent face even at the carried
        // wrist. Make room along the previous retraction so the correction
        // can move between faces without a jump.
        const float retraction=Length(hand.previousOffset);
        if(!coupled&&hand.softPalm&&!hand.item.count&&retraction>.005f*units){
            for(const float fraction:{.25f,.6f,1.f}){
                const auto outward=Add(carried,Scale(hand.previousOffset,step*fraction/retraction));
                if(!safe(outward,accepted))return false;
                if(accepted)return true;
            }
        }
        return true;
    };
    if(coupled){
        if(!settle(first,3u))return false;
    }else for(unsigned side=0;side<2;++side)
        if(hands[side].active&&!settle(side,1u<<side))return false;
    result=next;
    return true;
}
} // namespace NativeHandContact

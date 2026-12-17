#pragma once

#include "native_reticle.hpp"
#include <algorithm>
#include <array>
#include <limits>

namespace NativeWristHud {
using namespace NativeCameraMath;

enum class Part { Vitals, Weapon, Actions, Subtitles, Messages, EquipmentLabel, EquipmentIcon, WheelLabel, None };
constexpr unsigned PartCount=static_cast<unsigned>(Part::None);

inline Part Batch(unsigned index) {
    if (index >= 51 && index <= 54) return Part::Vitals;
    if (index >= 48 && index <= 50) return Part::Actions;
    if (index <= 42 || (index >= 45 && index <= 47)) return Part::Weapon;
    return Part::None;
}

// The native queue owns and copies this transform. Its header and sprite data
// remain owned by the original widget until the renderer consumes the entry.
struct Transform {
    Basis basis;
    Vec3 origin;
};
static_assert(sizeof(Transform) == 0x30 && offsetof(Transform, origin) == 0x24);

struct Sprites {
    std::uint32_t count;
    const NativeReticle::Sprite* data;
};

inline constexpr float ActionRowHeight=.0095f;
inline constexpr float ScreenGlyphHeight=ActionRowHeight/.60f;
inline float ScreenTextWidth(const float* fov) {
    return fov&&ValidFov(fov)?std::min(1.12f,.82f*(fov[0]+fov[1])):1.12f;
}
inline Vec3 SubtitleAnchor(const CameraPose& eye,Vec3 headCentre,bool haveHeadCentre,float units){
    // Every eye projects the same head-relative plane, including when the
    // runtime gives the two eyes different optical centres.
    Vec3 anchor{0.f,-.504f*units,1.8f*units};
    if(haveHeadCentre){
        const auto centre=Subtract(headCentre,eye.position);
        anchor=Add(anchor,{Dot(centre,eye.basis.right),Dot(centre,eye.basis.up),Dot(centre,eye.basis.forward)});
    }
    return anchor;
}
struct Group {
    std::array<Transform*, 64> entries;
    float glyphHeight=0.f;
    unsigned count = 0;
    bool failed = false;
    float left = std::numeric_limits<float>::infinity(), right = -left;
    float bottom = left, top = right;

    void Add(Transform* transform, const Sprites& sprites) {
        if (failed) return;
        if (!transform || !sprites.data || !sprites.count || sprites.count > 512 || count == entries.size()) {
            failed = true;
            return;
        }
        const auto& [basis, origin] = *transform;
        if (!Finite(origin) || origin.z < 1.f || !Finite(basis.right) || !Finite(basis.up) || !Finite(basis.forward)) {
            failed = true;
            return;
        }
        const float widthScale = std::sqrt(Dot(basis.right, basis.right));
        const float heightScale = std::sqrt(Dot(basis.up, basis.up));
        for (unsigned n = 0; n < sprites.count; ++n) {
            const auto& sprite = sprites.data[n];
            const auto center = AddOffset(basis, origin, sprite.position);
            if (!Finite(center) || center.z < 1.f || !std::isfinite(sprite.width) || !std::isfinite(sprite.height)) {
                failed = true;
                return;
            }
            const float halfWidth = .5f * std::abs(sprite.width) * widthScale / center.z;
            const float halfHeight = .5f * std::abs(sprite.height) * heightScale / center.z;
            glyphHeight=std::max(glyphHeight,2.f*halfHeight);
            left = std::min(left, center.x / center.z - halfWidth);
            right = std::max(right, center.x / center.z + halfWidth);
            bottom = std::min(bottom, center.y / center.z - halfHeight);
            top = std::max(top, center.y / center.z + halfHeight);
        }
        entries[count++] = transform;
    }

    bool Place(Vec3 anchor, float units, Part part, const float* fov=nullptr, bool compactAction=false,
               float equipmentDepth=0.f,float iconScale=1.f,const Group* focal=nullptr,float subtitleScale=0.f) const {
        const float width = right - left, height = top - bottom;
        if (failed || !count || !Finite(anchor) || !std::isfinite(units) || units <= 0 || anchor.z < .15f * units ||
            !std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0) return false;
        const bool screenText=part==Part::Subtitles||part==Part::Messages;
        const bool label = part == Part::EquipmentLabel;
        const bool icon = part == Part::EquipmentIcon;
        const bool wheelLabel=part==Part::WheelLabel;
        const bool equipment = part == Part::Vitals || part == Part::Weapon || label || icon || wheelLabel;
        const bool subtitles=part==Part::Subtitles;
        const float maxWidth = screenText?ScreenTextWidth(fov):part == Part::Vitals ? .052f : part == Part::Weapon ? .112f : icon ? .072f : label ? .108f :
            wheelLabel?.183f:part==Part::Actions?(compactAction?.116f:.150f):.245f;
        const bool textFrustum=screenText&&fov&&ValidFov(fov);
        const float textHeight=textFrustum?std::min(.23f,.60f*(fov[2]+fov[3])):.23f;
        const float maxHeight = label ? .0095f : wheelLabel?.013f:icon ? .034f : equipment ? .042f : screenText ? textHeight : part==Part::Actions?.082f:.072f;
        const float fitting = std::min(maxWidth / width, maxHeight / height);
        // Screen text bounds are angular, so a source viewport resize does not
        // alter the comfortable text size or move the baseline out of view.
        // Native sprite metrics can depend on the render resolution. Fit
        // equipment to the same physical bounds at every render size.
        float x = anchor.x / anchor.z, y = anchor.y / anchor.z;
        const float scaleDepth=(icon||label||wheelLabel)?std::max(equipmentDepth,.58f*units):anchor.z;
        float scale = units * (equipment||part==Part::Actions ? fitting : std::min(fitting,1.65f)) / scaleDepth;
        if(icon)scale*=iconScale;
        if(screenText&&glyphHeight>0.f){
            scale=std::min(fitting,subtitles&&subtitleScale>0.f?subtitleScale:ScreenGlyphHeight/glyphHeight);
        }
        const bool fixedRow=focal&&focal->count&&!focal->failed&&focal->top>focal->bottom;
        const float centerX=fixedRow?focal->left:label?left:.5f*(left+right);
        const float centerY=fixedRow?(compactAction?.5f*(focal->top+focal->bottom):focal->top):.5f*(bottom+top);
        if(fixedRow)scale=ActionRowHeight*units/(anchor.z*(focal->top-focal->bottom));
        if((part==Part::Actions||part==Part::Vitals)&&fov&&ValidFov(fov)){
            constexpr float margin=.04f;
            scale=std::min({scale,.99f*(fov[0]+fov[1]-2.f*margin)/width,.99f*(fov[2]+fov[3]-2.f*margin)/height});
            const float leftExtent=(centerX-left)*scale, rightExtent=(right-centerX)*scale;
            const float bottomExtent=(centerY-bottom)*scale, topExtent=(top-centerY)*scale;
            const float minX=-fov[0]+margin+leftExtent, maxX=fov[1]-margin-rightExtent;
            const float minY=-fov[3]+margin+bottomExtent, maxY=fov[2]-margin-topExtent;
            x=std::clamp(x,minX,maxX);
            y=std::clamp(y,minY,maxY);
        }
        if(textFrustum){
            const float opticalX=.5f*(fov[1]-fov[0]);
            x=std::clamp(0.f,opticalX-.18f,opticalX+.18f);
            const float halfHeight=.5f*height*scale;
            y=std::clamp(y,-.68f*fov[3]+halfHeight,.67f*fov[2]-halfHeight);
        }
        for (unsigned n = 0; n < count; ++n) {
            auto& [basis, origin] = *entries[n];
            // Keep the authored overlay depths. Reproject each eye's wrist
            // position onto those layers so nearby walls and weapons cannot
            // cover the HUD, and stock glyphs stay in front of their plates.
            origin.x = x * origin.z + (origin.x - centerX * origin.z) * scale;
            origin.y = y * origin.z + (origin.y - centerY * origin.z) * scale;
            basis = {Scale(basis.forward, scale), Scale(basis.up, scale), Scale(basis.right, scale)};
        }
        return true;
    }

private:
    static Vec3 AddOffset(const Basis& basis, Vec3 origin, Vec3 position) {
        using NativeCameraMath::Add;
        return Add(origin, Add(Scale(basis.right, position.x),
                   Add(Scale(basis.up, position.y), Scale(basis.forward, position.z))));
    }
};

inline bool PlacePickupBadge(const Group& plate,const Group& glyph,float itemLeft,float y,float angularHeight){
    if(glyph.failed||!glyph.count||!std::isfinite(itemLeft)||!std::isfinite(y)||angularHeight<=0.f)return false;
    const float width=2.05f*angularHeight;
    const float x=itemLeft-width*.5f-angularHeight*.32f;
    const auto fit=[&](const Group& group,float sx,float sy){
        const float cx=.5f*(group.left+group.right),cy=.5f*(group.top+group.bottom);
        for(unsigned i=0;i<group.count;++i){
            auto& [basis,origin]=*group.entries[i];
            origin.x=x*origin.z+(origin.x-cx*origin.z)*sx;
            origin.y=y*origin.z+(origin.y-cy*origin.z)*sy;
            for(auto* axis:{&basis.forward,&basis.up,&basis.right}){
                axis->x*=sx;axis->y*=sy;
            }
        }
    };
    const float gw=glyph.right-glyph.left,gh=glyph.top-glyph.bottom;
    if(gw<=0.f||gh<=0.f)return false;
    if(plate.count&&!plate.failed&&plate.right>plate.left&&plate.top>plate.bottom)
        fit(plate,width/(plate.right-plate.left),angularHeight/(plate.top-plate.bottom));
    const float scale=std::min(.78f*width/gw,.60f*angularHeight/gh);
    fit(glyph,scale,scale);
    return true;
}

constexpr unsigned Widget = 55;
constexpr unsigned MessageBody = Widget + 1;
constexpr unsigned ActionFooter = Widget + 2;
constexpr unsigned ActionRowFirst = Widget + 3, ActionRowCount = 5;
constexpr unsigned ActionButtonPlate=ActionRowFirst+ActionRowCount, ActionButtonGlyph=ActionButtonPlate+1;

using LayoutReferences=std::array<std::uint32_t,5>;
template<class HasGeometry> LayoutReferences VisibleLayout(const LayoutReferences& saved,HasGeometry hasGeometry) {
    LayoutReferences visible{};
    unsigned count=0;
    for(const auto reference:saved){
        if(!reference)break;
        if(hasGeometry(reference))visible[count++]=reference;
    }
    return visible;
}

inline bool UsablePickupArt(const NativeReticle::Sprite& sprite) {
    const auto unit = [](float v) { return v >= 0.f && v <= 1.f; };
    return unit(sprite.u0) && unit(sprite.u1) && unit(sprite.v0) && unit(sprite.v1) &&
        sprite.u0 != sprite.u1 && sprite.v0 != sprite.v1 && sprite.width > 0.f && sprite.width < 20.f &&
        sprite.height > 0.f && sprite.height < 20.f;
}

// Native layout caches can disagree on the current screen scale. Bring the
// original plates and their cached content into one canvas before positioning.
struct DrawGroup {
    struct Entry {
        Transform* queued;
        const Sprites* sprites;
        Transform layout;
        unsigned batch;
    };
    std::array<Entry, 64> entries;
    unsigned count = 0;
    bool failed = false;

    void Add(Transform* queued, const Sprites* sprites, unsigned batch) {
        if (!queued || !sprites || !sprites->count || !sprites->data || count == entries.size()) {
            failed = true;
            return;
        }
        entries[count++] = {queued, sprites, *queued, batch};
    }

    bool Has(unsigned batch) const { return Find(batch)!=nullptr; }

    void AlignAlarm(float viewportWidth,float viewportHeight){
        const auto* backdrop=Find(51);
        if(!backdrop)backdrop=Find(52);
        if(!backdrop||!(viewportWidth>78.f&&viewportHeight>132.f))return;
        const auto& anchor=backdrop->layout.origin;
        const Vec3 health{anchor.x/anchor.z,anchor.y/anchor.z,0};
        // Health caches its projection at (31, height-50). Alarm rebuilds
        // at (39, height-66) with the current camera projection each draw.
        // Express both in the cached projection while keeping the alarm cells.
        const float halfWidth=.5f*viewportWidth,halfHeight=.5f*viewportHeight;
        const float pixelX=health.x/(31.f-halfWidth),pixelY=health.y/(50.f-halfHeight);
        const Vec3 target{health.x+8.f*pixelX,health.y+16.f*pixelY,0};
        for(unsigned i=0;i<count;++i){
            auto& entry=entries[i];
            if(entry.batch!=54)continue;
            const auto& origin=entry.layout.origin;
            const Vec3 alarm{origin.x/origin.z,origin.y/origin.z,0};
            const float xScale=pixelX*(39.f-halfWidth)/alarm.x,yScale=pixelY*(66.f-halfHeight)/alarm.y;
            if(UsableScale(xScale)&&UsableScale(yScale))Align(entry.layout,alarm,target,xScale,yScale);
        }
    }

    bool Place(Vec3 anchor, float units, Part part, const float* fov=nullptr, bool compactAction=false,
               DrawGroup* vitals=nullptr) {
        if (failed || !count) return false;
        Group focal;
        if (part == Part::Actions) {
            AlignActionPlates();
            std::array<Group,ActionRowCount> rows{};
            for(unsigned i=0;i<count;++i){
                const auto& entry=entries[i];
                if(entry.batch>=ActionRowFirst&&entry.batch<ActionRowFirst+ActionRowCount)
                    rows[entry.batch-ActionRowFirst].Add(&entries[i].layout,*entry.sprites);
            }
            for(const auto& row:rows)if(!row.failed&&row.count&&row.top>focal.top)focal=row;
            if(!focal.failed&&focal.count&&focal.top>focal.bottom){
                if(const auto* plate=Find(50)){
                    auto layout=plate->layout;
                    Group bands;
                    bands.Add(&layout,*plate->sprites);
                    if(!bands.failed&&bands.count){
                        focal.bottom+=bands.top-focal.top;
                        focal.top=bands.top;
                    }
                }
                AlignActionButton(focal,compactAction);
            }
        }
        if (part == Part::Weapon) AlignWeaponArt();

        Group group;
        for (unsigned i = 0; i < count; ++i) {
            auto& entry=entries[i];
            group.Add(&entry.layout,*entry.sprites);
            if(part==Part::Messages&&entry.batch==MessageBody)focal.Add(&entry.layout,*entry.sprites);
        }
        if(part==Part::Messages&&!focal.failed&&focal.glyphHeight>0.f)
            group.glyphHeight=focal.glyphHeight;
        const bool joined=part==Part::Actions&&vitals&&vitals->JoinVitals(group,focal);
        if (!group.Place(anchor, units, part, fov, compactAction,0.f,1.f,part==Part::Actions?&focal:nullptr)) return false;
        for (unsigned i = 0; i < count; ++i) *entries[i].queued = entries[i].layout;
        if(joined){
            for(unsigned i=0;i<vitals->count;++i)*vitals->entries[i].queued=vitals->entries[i].layout;
            vitals->count=0;
        }
        return true;
    }

private:
    const Entry* Find(unsigned batch) const {
        for (unsigned i = 0; i < count; ++i) if (entries[i].batch == batch) return &entries[i];
        return nullptr;
    }

    static void Align(Transform& t, Vec3 from, Vec3 to, float xScale, float yScale) {
        t.origin.x = (to.x - from.x * xScale) * t.origin.z + t.origin.x * xScale;
        t.origin.y = (to.y - from.y * yScale) * t.origin.z + t.origin.y * yScale;
        for (auto* axis : {&t.basis.right, &t.basis.up, &t.basis.forward}) {
            axis->x *= xScale;
            axis->y *= yScale;
        }
    }

    static bool UsableScale(float scale) { return std::isfinite(scale) && scale >= .2f && scale <= 5.f; }

    bool JoinVitals(Group& actions,const Group& row){
        if(failed||!count||actions.failed||actions.count+count>actions.entries.size()||row.failed||!row.count)return false;
        Group vitals;
        for(unsigned i=0;i<count;++i)vitals.Add(&entries[i].layout,*entries[i].sprites);
        const float height=vitals.top-vitals.bottom, line=row.top-row.bottom;
        if(vitals.failed||height<=0.f||line<=0.f)return false;
        const float scale=3.7f*line/height;
        for(unsigned i=0;i<count;++i){
            auto& entry=entries[i];
            Align(entry.layout,{vitals.right,vitals.top,0},{actions.left-.55f*line,row.top,0},scale,scale);
        }
        for(unsigned i=0;i<count;++i)actions.Add(&entries[i].layout,*entries[i].sprites);
        return true;
    }

    void AlignActionPlates() {
        const auto* plate = Find(50); // ActionDisplay_Alpha, one cell per row.
        if (!plate) return;
        bool rowText=false;
        for(unsigned row=0;row<ActionRowCount;++row)rowText=rowText||Find(ActionRowFirst+row);
        if(!rowText){
            const auto* text=Find(Widget);
            if(!text)return;
            const auto& [plateBasis, plateOrigin] = plate->layout;
            const auto& [textBasis, textOrigin] = text->layout;
            const auto& cell = plate->sprites->data[0];
            const auto& glyph = text->sprites->data[0];
            const float platePitch = cell.height * plateBasis.up.y / plateOrigin.z;
            const float fontPitch = 11.f * textBasis.up.y / textOrigin.z;
            const float scale = fontPitch / platePitch;
            if (!UsableScale(scale)) return;
            const Vec3 from{(plateOrigin.x + cell.position.x * plateBasis.right.x) / plateOrigin.z,
                            (plateOrigin.y + cell.position.y * plateBasis.up.y) / plateOrigin.z, 0};
            const Vec3 to{textOrigin.x / textOrigin.z,
                          (textOrigin.y + glyph.position.y * textBasis.up.y) / textOrigin.z, 0};
            for (unsigned i = 0; i < count; ++i)
                if (entries[i].batch >= 48 && entries[i].batch <= 50) Align(entries[i].layout, from, to, scale, scale);
        }
        for(unsigned row=0;row<std::min(plate->sprites->count,ActionRowCount);++row){
            Group line,band;
            auto layout=plate->layout;
            band.Add(&layout,{1,plate->sprites->data+row});
            for(unsigned i=0;i<count;++i)if(entries[i].batch==ActionRowFirst+row)
                line.Add(&entries[i].layout,*entries[i].sprites);
            if(line.failed||band.failed||!line.count||!band.count)continue;
            const float left=band.left+.05f*(band.right-band.left);
            const float centerY=.5f*(band.bottom+band.top);
            const float factor=std::min(.90f*(band.right-band.left)/std::max(.00001f,line.right-line.left),
                .72f*(band.top-band.bottom)/std::max(.00001f,line.top-line.bottom));
            for(unsigned i=0;i<count;++i)if(entries[i].batch==ActionRowFirst+row)
                Align(entries[i].layout,{line.left,.5f*(line.bottom+line.top),0},{left,centerY,0},factor,factor);
        }
        Group footerTitle, footerPlate;
        for (unsigned i = 0; i < count; ++i) {
            auto& entry = entries[i];
            if (entry.batch == ActionFooter) footerTitle.Add(&entry.layout, *entry.sprites);
            if (entry.batch == 48) footerPlate.Add(&entry.layout, *entry.sprites);
        }
        if (footerTitle.failed || footerPlate.failed || !footerTitle.count || !footerPlate.count) return;
        const float inset = footerPlate.left + .05f * (footerPlate.right - footerPlate.left);
        const float factor=std::min(.90f*(footerPlate.right-footerPlate.left)/std::max(.00001f,footerTitle.right-footerTitle.left),
            .64f*(footerPlate.top-footerPlate.bottom)/std::max(.00001f,footerTitle.top-footerTitle.bottom));
        for (unsigned i = 0; i < count; ++i) if (entries[i].batch == ActionFooter)
            Align(entries[i].layout,{footerTitle.left,.5f*(footerTitle.bottom+footerTitle.top),0},
                {inset,.5f*(footerPlate.bottom+footerPlate.top),0},factor,factor);
    }

    void AlignActionButton(const Group& row,bool compactAction){
        if(row.failed||!row.count)return;
        Group button,glyph;
        for(unsigned i=0;i<count;++i){
            auto& entry=entries[i];
            if(entry.batch==ActionButtonPlate)button.Add(&entry.layout,*entry.sprites);
            if(entry.batch==ActionButtonGlyph)glyph.Add(&entry.layout,*entry.sprites);
        }
        const float size=1.36f*(row.top-row.bottom);
        const float glyphSize=std::max(glyph.right-glyph.left,glyph.top-glyph.bottom);
        if(size<=0||!glyph.count||glyph.failed||glyphSize<=0)return;
        const float centre=compactAction?.5f*(row.top+row.bottom):row.top-.5f*size;
        const Vec3 target{row.left-1.85f*size,centre,0};
        for(unsigned i=0;i<count;++i){
            auto& entry=entries[i];
            if(entry.batch==ActionButtonPlate&&button.count&&!button.failed&&
               button.right>button.left&&button.top>button.bottom)
                Align(entry.layout,{.5f*(button.left+button.right),.5f*(button.top+button.bottom),0},
                      target,size/(button.right-button.left),size/(button.top-button.bottom));
            if(entry.batch==ActionButtonGlyph){
                const float scale=.62f*size/glyphSize;
                Align(entry.layout,{.5f*(glyph.left+glyph.right),.5f*(glyph.top+glyph.bottom),0},target,scale,scale);
            }
        }
    }

    void AlignWeaponArt() {
        const auto* art = Find(2); // Weaponbacklight, 128 by 32 authored pixels.
        const auto* loaded = Find(0);
        const auto* ammo = loaded ? loaded : Find(1); // Both ammo strips use 48 by 6 pixel cells.
        if (!art || !ammo) return;
        const auto& artSprite = art->sprites->data[0];
        const auto& ammoSprite = ammo->sprites->data[0];
        const auto& artOrigin = art->layout.origin;
        const auto& ammoOrigin = ammo->layout.origin;
        const float ammoPixelX = ammoSprite.width / (48.f * ammoOrigin.z);
        const float ammoPixelY = ammoSprite.height / (6.f * ammoOrigin.z);
        const float xScale = ammoPixelX * 128.f * artOrigin.z / artSprite.width;
        const float yScale = ammoPixelY * 32.f * artOrigin.z / artSprite.height;
        if (!UsableScale(xScale) || !UsableScale(yScale)) return;
        const Vec3 from{artOrigin.x / artOrigin.z, artOrigin.y / artOrigin.z, 0};
        // When the magazine is empty, the second strip's origin is one row lower.
        const Vec3 to{ammoOrigin.x / ammoOrigin.z - 87.f * ammoPixelX,
                      ammoOrigin.y / ammoOrigin.z + (loaded ? 13.f : 19.f) * ammoPixelY, 0};
        for (unsigned i = 0; i < count; ++i) {
            const unsigned batch = entries[i].batch;
            if (batch >= 2 && batch < Widget) Align(entries[i].layout, from, to, xScale, yScale);
        }

        // The native caliber/reserve glyphs sit inside the bottom band of
        // WeaponBackground_Add. Their cached line position can lag the band.
        const auto* band = Find(47);
        const auto* text = Find(Widget);
        if (!band || !text) return;
        const auto& [bandBasis, bandOrigin] = band->layout;
        const auto& [textBasis, textOrigin] = text->layout;
        const float bandY = (bandOrigin.y + band->sprites->data[0].position.y * bandBasis.up.y) / bandOrigin.z;
        const float glyphY = (textOrigin.y + text->sprites->data[0].position.y * textBasis.up.y) / textOrigin.z;
        for (unsigned i = 0; i < count; ++i) if (entries[i].batch == Widget)
            Align(entries[i].layout, {0,glyphY,0}, {0,bandY,0}, 1, 1);
    }
};

// Face the viewer and position the HUD relative to the same world wrist for
// both eyes. Use the centered head's axes so the panel has no IPD-dependent drift.
inline Vec3 Anchor(const CameraPose& eye, const CameraPose& head, const CameraPose& wrist,
                   float across, float above, float units) {
    const auto position = Add(wrist.position, Scale(Add(Scale(head.basis.right, across),
                                                       Scale(head.basis.up, above)), units));
    const auto relative = Subtract(position, eye.position);
    return {Dot(relative, eye.basis.right), Dot(relative, eye.basis.up), Dot(relative, eye.basis.forward)};
}
}

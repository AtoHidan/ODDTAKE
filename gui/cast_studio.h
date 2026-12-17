#pragma once

// Cast's view geometry and asset painting. Shared navigation is owned by the
// workspace shell; this helper does not create controls or mutate app data.
#include "workspace_chrome.h"
#include "gallery.h"

namespace oddtake::caststudio {
using namespace Gdiplus;
struct Geometry {
    static constexpr int fxGraphHeight=85;
    int x=workspace_chrome::contentX,y=workspace_chrome::contentY,w{},right{},bottom{},hero{},saved{},transport{},panels{};
    int genW{},fxX{},fxW{},genHeader{},fieldLabels{},fieldTop{},promptLabel{},promptTop{},
        deliveryHead{},deliveryLabel{},deliveryValue{},deliveryTracks{},actions{},fxGraph{},fxRows{},fxStep{};
    struct VoiceRow {int name,words,preset;};
    VoiceRow voiceRow()const{
        const int room=genW-26,preset=146,name=room/4;
        return {name,room-name-preset-20,preset};
    }
    static Geometry make(int W,int H){
        Geometry v;
        v.right=W-18;v.w=v.right-v.x;v.bottom=H-18;
        const int extra=std::min(86,std::max(0,H-744));
        v.hero=214+extra*3/5;v.saved=v.y+v.hero+10;
        v.transport=v.saved+46;v.panels=v.transport+91;
        v.genW=(v.w-14)*57/100;
        v.fxX=v.x+v.genW+14;v.fxW=v.right-v.fxX;
        v.genHeader=v.panels+9;
        v.fieldLabels=v.panels+48;
        v.fieldTop=v.panels+65;
        v.promptLabel=v.panels+99;
        v.promptTop=v.panels+116;
        v.deliveryHead=v.panels+170;
        v.deliveryLabel=v.panels+192;
        v.deliveryValue=v.panels+209;
        v.deliveryTracks=v.panels+226;
        v.actions=v.bottom-43;
        v.fxGraph=v.panels+47;
        v.fxRows=v.fxGraph+fxGraphHeight+5;v.fxStep=24+(v.actions-v.panels>272?3:0);
        return v;
    }
};

inline std::unique_ptr<Bitmap> heroArt(int actor) {
    // Approved references are optional local project assets, never generated
    // or fetched in the UI. The caller falls back to the currently loaded still.
    if(actor<0||actor>1)return {};
    const auto relative=actor==1?
        gallery::fs::path(L"runs/approved-cast/Mara - current Side B reference.png"):
        gallery::fs::path(L"runs/model-research/Record Shop - cast plate.png");
    for(const auto& root:gallery::projectRoots()){
        const auto candidate=root/relative;
        std::error_code ec;
        if(!gallery::fs::is_regular_file(candidate,ec))continue;
        auto art=std::make_unique<Bitmap>(candidate.c_str());
        if(art->GetLastStatus()==Ok&&art->GetWidth()>0&&art->GetHeight()>0)return art;
    }
    return {};
}

inline void hero(Graphics& g,RectF bounds,Bitmap* art,int actor,bool approved,float scale) {
    studio_chrome::panel(g,bounds,studio_chrome::surface,0,scale,4);
    if(art){
        const auto saved=g.Save();
        const float split=bounds.X+bounds.Width*.45f,end=bounds.GetRight(),y=bounds.Y,bottom=bounds.GetBottom();
        PointF points[]={{split+bounds.Width*.085f,y},{end,y},{end,bottom},{split,bottom}};
        GraphicsPath cropPath;cropPath.AddPolygon(points,4);g.SetClip(&cropPath,CombineModeIntersect);
        const float sw=float(art->GetWidth()),sh=float(art->GetHeight()),dw=end-split,dh=bounds.Height;
        float windowW=approved&&actor==0?sw*.48f:sw;
        const float shownW=std::min(windowW,sh*dw/dh);
        const float shownH=std::min(sh,windowW*dh/dw);
        const float focus=approved&&actor==1?.68f:approved&&actor==0?.4f:.51f;
        const float sx=std::clamp(windowW*focus-shownW*.5f,0.f,windowW-shownW);
        const float sy=std::clamp(sh*.41f-shownH*.46f,0.f,sh-shownH);
        g.DrawImage(art,RectF(split,y,dw,dh),sx,sy,shownW,shownH,UnitPixel);
        LinearGradientBrush shade(PointF(split,y),PointF(split+dw*.46f,y),
                                  Color(studio_chrome::surface),Color(workspace_palette::translucent(studio_chrome::surface,0)));
        g.FillRectangle(&shade,RectF(split,y,dw*.46f,dh));
        g.Restore(saved);
    }
    studio_chrome::outline(g,bounds,4,studio_chrome::hairline(scale),studio_chrome::edge);
}

inline void play(Graphics& g,RectF r,bool running,studio_chrome::State state,float scale) {
    auto tone=studio_chrome::colors(studio_chrome::Role::primary,state);
    studio_chrome::panel(g,r,tone.fill,tone.line,scale,4);
    if(state.focused&&state.enabled){
        auto inset=r;inset.Inflate(-2.f,-2.f);
        studio_chrome::outline(g,inset,3.f,studio_chrome::hairline(scale),studio_chrome::detail);
    }
    const auto name=running?L"Stop":L"Play loop";
    auto family=studio_chrome::text_family();
    const auto ink=SolidBrush(tone.text);
    GraphicsPath path;
    StringFormat format(StringFormat::GenericTypographic());
    path.AddString(name,-1,family.get(),FontStyleRegular,15.f,PointF(0,0),&format);
    RectF glyph;path.GetBounds(&glyph);
    const float icon=9.f,gap=8.f;
    const auto cx=r.X+r.Width*.5f,cy=r.Y+r.Height*.5f;
    const auto left=cx-(icon+gap+glyph.Width)*.5f;
    Matrix move(1,0,0,1,left+icon+gap-glyph.X,cy-glyph.Height*.5f-glyph.Y);
    path.Transform(&move);g.FillPath(&ink,&path);
    if(running)g.FillRectangle(&ink,RectF(left+.5f,cy-4.f,8.f,8.f));
    else{
        // Compute optical rather than bounding-box centre; text is placed by
        // actual path ink above, not the font line-height.
        PointF triangle[]={{left+1,cy-4.5f},{left+1,cy+4.5f},{left+9,cy}};
        g.FillPolygon(&ink,triangle,3);
    }
}

class Wave {
    std::array<int,128> peaks{};
    uint64_t stamp=0;
    bool valid=false;
public:
    void draw(Graphics& g,RectF r,std::span<const short> pcm,uint64_t revision){
        if(pcm.empty())return;
        if(!valid||stamp!=revision){
            stamp=revision;valid=true;
            for(std::size_t k=0;k<peaks.size();++k){
                const auto lo=k*pcm.size()/peaks.size(),hi=(k+1)*pcm.size()/peaks.size();
                const auto stride=std::max<std::size_t>(1,(hi-lo)/128);
                int maxSample=0;
                for(auto at=lo;at<hi;at+=stride)maxSample=std::max(maxSample,std::abs(int(pcm[at])));
                peaks[k]=maxSample;
            }
        }
        const float step=r.Width/float(peaks.size()),cy=r.Y+r.Height*.5f;
        SolidBrush ink(studio_chrome::detail);
        for(std::size_t i=0;i<peaks.size();++i){
            const auto peak=std::max(1.f,std::sqrt(float(peaks[i])/32768.f)*r.Height*.58f);
            g.FillRectangle(&ink,RectF(r.X+float(i)*step,cy-peak,std::clamp(step*.53f,.8f,2.f),2*peak));
        }
    }
};
} // namespace oddtake::caststudio

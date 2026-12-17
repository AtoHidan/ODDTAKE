#pragma once

// Pointer edits share the owner's preview parameter snapshot and native
// sliders. The response is the full filter chain; handles are controls, not
// draggable samples of that net response.
#include "voice_eq_ui.h"
#include <optional>

namespace oddtake::voiceeq::ui {
class Graph {
    RectF bounds{};
    float scale=1;
    bool enabled=false;
    int hot=-1,selected=-1;
    struct Drag {int band,origin,initial,pixelsPerStep; bool wasDry;};
    std::optional<Drag> drag;

    float left() const {return bounds.X+25;}
    float right() const {return bounds.GetRight()-10;}
    float top() const {return bounds.Y+6;}
    float bottom() const {return bounds.GetBottom()-15;}
    float x(double hz) const {return left()+(right()-left())*float(std::log(hz/55)/std::log(10000./55));}
    float y(double db) const {return top()+(bottom()-top())*float((10-std::clamp(db,-15.0,10.0))/25);}
    static int& value(Settings& s,int band) {
        switch(band){case 0:return s.lowCut;case 1:return s.bass;case 2:return s.presence;default:return s.air;}
    }
    int axis(POINT q,int band) const {return band?int(q.y):int(q.x);}
public:
    void layout(RectF r,float displayScale,bool allow){
        bounds=r;scale=displayScale;enabled=allow;
    }
    void hide(HWND owner){
        finish(owner);hot=selected=-1;enabled=false;
    }
    int held() const {return drag?drag->band:-1;}
    // Drawing and picking use the exact same fixed filter frequencies.
    PointF center(int band,const Settings& p) const {
        switch(band){
        case 0:return {x(p.lowCut?lowCutFrequency(p.lowCut):minLowCutHz),bottom()+8};
        case 1:return {x(bassHz),y(p.bass)};
        case 2:return {x(presenceHz),y(p.presence)};
        default:return {x(airHz),y(p.air)};
        }
    }
    int hit(POINT client,const Settings& p) const {
        if(!enabled)return -1;
        const PointF pointer(float(client.x)/scale,float(client.y)/scale);
        if(!bounds.Contains(pointer))return -1;
        float limit=11.f*11.f;int nearest=-1;
        for(int band=0;band<4;++band){
            const auto pt=center(band,p);
            const float dx=pt.X-pointer.X,dy=pt.Y-pointer.Y,distance=dx*dx+dy*dy;
            if(distance<=limit){limit=distance;nearest=band;}
        }
        return nearest;
    }
    bool over(int band) {const auto prior=hot;hot=band;return prior!=band;}
    void deselect() {selected=-1;}
    std::wstring caption(const live::Parameters& p) const {
        const int band=drag?drag->band:hot>=0?hot:selected;
        if(!enabled||band<0)return L"Drag the points to adjust EQ";
        return std::wstring(labels[std::size_t(band)])+L"  /  "+
            Controls::valueText(std::size_t(band),Controls::values(p)[std::size_t(band)]);
    }
    bool begin(HWND owner,POINT pointer,const live::Parameters& p) {
        const int band=hit(pointer,p.eq);
        if(band<0)return false;
        selected=hot=band;
        SetFocus(owner);SetCapture(owner);
        if(GetCapture()==owner){
            const int step=std::max(2,int(std::lround((band?3.f:2.f)*scale)));
            drag=Drag{band,axis(pointer,band),Controls::values(p)[std::size_t(band)],step,p.eq.bypass};
        }
        return true;
    }
    bool edit(POINT pointer,live::Parameters& p) const {
        if(!drag)return false;
        const auto d=*drag;
        // Full pixel steps relative to mouse-down; selecting anywhere in the
        // hit target never jumps to a new frequency or gain.
        const int travel=(axis(pointer,d.band)-d.origin)*(d.band?-1:1);
        const int delta=travel/d.pixelsPerStep;
        const int n=d.band?std::clamp(d.initial+delta,minDb,maxDb):
            (!d.initial&&delta<=0?0:std::clamp((d.initial?d.initial:minLowCutHz-1)+delta,minLowCutHz,maxLowCutHz));
        auto& current=value(p.eq,d.band);
        if(current==n)return false;
        current=n;p.eq.bypass=false;
        return true;
    }
    bool restore(live::Parameters& p) const {
        if(!drag)return false;
        auto& current=value(p.eq,drag->band);
        if(current==drag->initial&&p.eq.bypass==drag->wasDry)return false;
        current=drag->initial;p.eq.bypass=drag->wasDry;
        return true;
    }
    bool finish(HWND owner,bool release=true) {
        if(!drag)return false;
        drag.reset();
        if(release&&GetCapture()==owner)ReleaseCapture();
        return true;
    }
    void draw(Graphics& g,const live::Parameters& p) const {
        studio_chrome::panel(g,bounds,studio_chrome::surface,studio_chrome::edge,scale,3);
        Pen grid(Color(studio_chrome::edge),studio_chrome::hairline(scale)*.72f),
            zero(Color(studio_chrome::edgeHot),studio_chrome::hairline(scale)),
            curve(Color(p.eq.bypass?studio_chrome::muted:studio_chrome::accent),1.5f);
        const studio_chrome::SupportingTextFamily supportingText;
        Font label(supportingText.get(),10,FontStyleRegular,UnitPixel);
        SolidBrush ink(studio_chrome::muted);
        for(double gain:{10,0,-10}){
            g.DrawLine(gain==0?&zero:&grid,left(),y(gain),right(),y(gain));
            const auto str=(gain>0?L"+":L"")+std::to_wstring(int(gain));
            g.DrawString(str.c_str(),-1,&label,PointF(bounds.X+3,y(gain)-5),&ink);
        }
        using Tick=std::pair<double,const wchar_t*>;
        for(const auto& [hz,s]:std::array<Tick,4>{{{250,L"250"},{1000,L"1k"},{3000,L"3k"},{8500,L"8.5k"}}}){
            const auto pos=x(hz);g.DrawLine(&grid,pos,top(),pos,bottom());
            g.DrawString(s,-1,&label,PointF(pos-8,bottom()+1),&ink);
        }
        const Response response(p.eq);
        std::array<PointF,110> trace{};
        for(std::size_t i=0;i<trace.size();++i){
            const double hz=55*std::pow(10000./55,double(i)/double(trace.size()-1));
            trace[i]={x(hz),y(response.db(hz))};
        }
        g.DrawLines(&curve,trace.data(),int(trace.size()));
        for(int band=0;band<4;++band){
            const auto pt=center(band,p.eq);
            const bool focus=enabled&&(band==held()||band==hot||band==selected);
            const bool dim=!enabled||p.eq.bypass||(band==0&&!p.eq.lowCut);
            const DWORD edge=dim?studio_chrome::muted:studio_chrome::accent;
            Pen line(Color(edge),focus?1.7f:1.35f);
            SolidBrush fill(focus?edge:studio_chrome::surface);
            if(!band){
                Pen guide(Color(studio_chrome::edgeHot),studio_chrome::hairline(scale));
                g.DrawLine(&guide,pt.X,top(),pt.X,pt.Y-5.f);
                const std::array<PointF,4> marker{{{pt.X,pt.Y-5.f},{pt.X+5.f,pt.Y},
                                                   {pt.X,pt.Y+5.f},{pt.X-5.f,pt.Y}}};
                g.FillPolygon(&fill,marker.data(),int(marker.size()));
                g.DrawPolygon(&line,marker.data(),int(marker.size()));
            }else{
                g.FillEllipse(&fill,pt.X-5.f,pt.Y-5.f,10.f,10.f);
                g.DrawEllipse(&line,pt.X-5.f,pt.Y-5.f,10.f,10.f);
            }
        }
    }
};
}

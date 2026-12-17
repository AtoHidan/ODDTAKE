#pragma once
#include "workspace_palette.h"

// Flat, device-aware shell controls. Hit boxes belong to the owning view;
// painting never changes which pixels register a click.
namespace studio_chrome {
using namespace Gdiplus;
namespace paint=workspace_palette;
inline constexpr DWORD canvas=paint::canvas,header=canvas,rail=canvas,
    surface=paint::panel,raised=paint::raised,edge=paint::edge,edgeHot=paint::edgeHot,
    ink=paint::ink,muted=paint::muted,quiet=paint::quiet,accent=paint::primary,
    accentInk=paint::onPrimary,generateInk=accentInk,selection=paint::selection,
    selectedEdge=paint::selectedEdge,detail=paint::detail,field=paint::field;

inline constexpr DWORD shellCanvas=canvas,shellRail=surface,shellEdge=edge,
    shellSelected=selection,shellHover=paint::hover,shellText=ink,
    shellMuted=muted,shellQuiet=quiet;

enum class Role{primary,secondary,utility};
struct State{bool enabled=true,hot=false,pressed=false,focused=false,selected=false;};
struct Ink{DWORD fill,line,text;};
inline Ink colors(Role role,State s){
    if(!s.enabled)return {paint::inset,edge,quiet};
    if(role==Role::primary){
        if(s.pressed)return {paint::primaryPressed,selectedEdge,accentInk};
        if(s.hot)return {paint::primaryHot,selectedEdge,accentInk};
        return {accent,selectedEdge,accentInk};
    }
    if(s.selected)return {selection,selectedEdge,ink};
    if(s.pressed)return {paint::pressed,selectedEdge,ink};
    if(s.hot)return {paint::hover,edgeHot,ink};
    if(role==Role::utility)return {surface,edge,muted};
    return {raised,edge,ink};
}
inline void rounded(GraphicsPath& path,const RectF& r,float radius){
    const auto d=std::min({radius*2.f,r.Width,r.Height});
    if(d<=1.f){path.AddRectangle(r);return;}
    const auto x=r.X,y=r.Y,right=r.GetRight(),bottom=r.GetBottom();
    path.AddArc(x,y,d,d,180,90);
    path.AddArc(right-d,y,d,d,270,90);
    path.AddArc(right-d,bottom-d,d,d,0,90);
    path.AddArc(x,bottom-d,d,d,90,90);
    path.CloseFigure();
}
inline void outline(Graphics& g,RectF r,float radius,float stroke,DWORD color){
    r.Inflate(-stroke*.5f,-stroke*.5f);
    if(r.Width<=0||r.Height<=0)return;
    GraphicsPath path;rounded(path,r,radius);
    Pen pen(Color(color),stroke);
    g.DrawPath(&pen,&path);
}
inline float hairline(float scale){return 1.f/std::max(.45f,scale);}
inline void panel(Graphics& g,const RectF& r,DWORD fill,DWORD line,float scale,float radius=6.f){
    GraphicsPath path;rounded(path,r,radius);
    SolidBrush paint(fill);g.FillPath(&paint,&path);
    if(line)outline(g,r,radius,hairline(scale),line);
}
inline std::unique_ptr<FontFamily> text_family(){
    // Segoe UI Semibold is part of Windows. The standard family is a fallback
    // on offline/custom installations rather than a font download.
    auto semibold=std::make_unique<FontFamily>(L"Segoe UI Semibold");
    if(semibold->GetLastStatus()==Ok&&semibold->IsStyleAvailable(FontStyleRegular))return semibold;
    return std::make_unique<FontFamily>(L"Segoe UI");
}
// Small explanatory copy. Navigation labels, display type, controls and
// editable text deliberately keep their own fonts.
struct SupportingTextFamily {
    explicit SupportingTextFamily(const wchar_t* preferredName=L"Corbel"):
        preferred(preferredName),fallback(L"Segoe UI"){}
    const FontFamily* get()const{
        if(preferred.GetLastStatus()==Ok&&preferred.IsStyleAvailable(FontStyleRegular))return &preferred;
        if(fallback.GetLastStatus()==Ok&&fallback.IsStyleAvailable(FontStyleRegular))return &fallback;
        return FontFamily::GenericSansSerif();
    }
private:
    FontFamily preferred,fallback;
};
struct TextFit{float size,advance,padding;bool fitted;};
inline TextFit text_fit(Graphics& g,const FontFamily& family,const std::wstring& text,float width,float padding,
                        float wanted=16.f,float minimum=11.f){
    auto format=StringFormat::GenericTypographic()->Clone();
    std::unique_ptr<StringFormat> layout(format);
    layout->SetFormatFlags(layout->GetFormatFlags()|StringFormatFlagsNoWrap|StringFormatFlagsMeasureTrailingSpaces);
    const auto available=std::max(1.f,width-2.f*padding);
    for(float size=wanted;size>=minimum-.01f;size-=.25f){
        Font font(&family,size,FontStyleRegular,UnitPixel);
        RectF metrics;
        g.MeasureString(text.c_str(),-1,&font,PointF(0,0),layout.get(),&metrics);
        if(metrics.Width<=available)return {size,metrics.Width,padding,true};
        if(size<minimum+.24f)return {size,metrics.Width,padding,false};
    }
    return {minimum,0.f,padding,false};
}
inline TextFit centered(Graphics& g,const RectF& r,const std::wstring& text,DWORD color,
                        float padding,float size=16.f,float minimum=11.f){
    auto family=text_family();
    const auto fit=text_fit(g,*family,text,r.Width,padding,size,minimum);
    Font font(family.get(),fit.size,FontStyleRegular,UnitPixel);
    StringFormat layout(StringFormat::GenericTypographic());
    layout.SetFormatFlags(layout.GetFormatFlags()|StringFormatFlagsNoWrap|StringFormatFlagsLineLimit);
    layout.SetAlignment(StringAlignmentCenter);
    layout.SetLineAlignment(StringAlignmentCenter);
    layout.SetTrimming(StringTrimmingEllipsisCharacter);
    const RectF content(r.X+padding,r.Y+1.f,std::max(1.f,r.Width-2.f*padding),r.Height-2.f);
    SolidBrush brush(color);g.DrawString(text.c_str(),-1,&font,content,&layout,&brush);
    return fit;
}
inline TextFit button(Graphics& g,const RectF& r,const std::wstring& title,Role role,State s,float scale){
    const auto tone=colors(role,s);
    panel(g,r,tone.fill,tone.line,scale,5.f);
    if(s.focused&&s.enabled){
        auto inner=r;inner.Inflate(-2.2f,-2.2f);
        outline(g,inner,3.8f,std::max(1.1f,hairline(scale)),role==Role::primary?accentInk:paint::focus);
    }
    const auto padding=role==Role::utility?5.5f:12.f;
    return centered(g,r,title,tone.text,padding,16.f,11.5f);
}
inline void badge(Graphics& g,const RectF& r,const std::wstring& title,bool selected,float scale){
    panel(g,r,selected?selection:surface,selected?selectedEdge:edge,scale,4.f);
    (void)centered(g,r,title,selected?accent:muted,7.f,11.f,10.f);
}
}

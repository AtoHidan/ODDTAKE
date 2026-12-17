#pragma once

// Shared dimensions of the native Production Desk. Screen-specific panes
// own their content rect and, in Cast, the rail below railContentStart.
namespace workspace_chrome {
using namespace Gdiplus;
using namespace studio_chrome;
inline constexpr int minWidth=1470,minHeight=941,railWidth=216,captionButtonWidth=53,
    inset=18,contentX=237,contentY=64;
// The same lower edge bounds the visible bar, buttons and draggable band.
inline constexpr int titlebarDividerY=51,captionHeight=titlebarDividerY;
inline constexpr float captionGlyphSize=15.25f;
inline constexpr int railEntryX=18,railEntryWidth=180,railEntryHeight=40;
inline constexpr int railY(int index,int height){return index==5?height-67:index==6?height-112:107+index*46;}

inline void line(Graphics& g,float x,float y,float end,float last,DWORD color,float scale) {
    Pen p(Color(color),hairline(scale));
    g.DrawLine(&p,x,y,end,last);
}
inline void type(Graphics& g,const RectF& area,const std::wstring& message,float size,DWORD color,
                 bool bold=false,bool wrap=false) {
    Font f(bold?L"Bahnschrift SemiCondensed":L"Segoe UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel);
    Font fallback(L"Segoe UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel);
    StringFormat format(StringFormat::GenericTypographic());
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    format.SetFormatFlags(format.GetFormatFlags()|StringFormatFlagsLineLimit|(wrap?0:StringFormatFlagsNoWrap));
    SolidBrush fill(color);
    g.DrawString(message.c_str(),-1,f.GetLastStatus()==Ok?&f:&fallback,area,&format,&fill);
}

enum class RailMark{production,folder,cast,dialogue};
inline void railIcon(Graphics& g,RailMark icon,float x,float y,DWORD color,float scale){
    Pen pen(Color(color),std::max(1.34f,hairline(scale)));
    pen.SetLineJoin(LineJoinRound);pen.SetStartCap(LineCapRound);pen.SetEndCap(LineCapRound);
    if(icon==RailMark::production){
        g.DrawRectangle(&pen,x+1.f,y+3.f,16.f,13.f);
        g.DrawLine(&pen,x+1.f,y+7.f,x+17.f,y+7.f);
        g.DrawLine(&pen,x+5.f,y+3.f,x+5.f,y+7.f);
        g.DrawLine(&pen,x+11.f,y+3.f,x+11.f,y+7.f);
        const PointF play[]={{x+7,y+9},{x+12,y+11.5f},{x+7,y+14},{x+7,y+9}};
        g.DrawLines(&pen,play,int(std::size(play)));
    }else if(icon==RailMark::folder){
        const PointF p[]={{x+1,y+4},{x+7,y+4},{x+9,y+6},{x+17,y+6},{x+17,y+16},{x+1,y+16},{x+1,y+4}};
        g.DrawLines(&pen,p,int(std::size(p)));
    }else if(icon==RailMark::cast){
        g.DrawEllipse(&pen,x+6.f,y+2.f,6.f,6.f);
        g.DrawArc(&pen,x+2.f,y+10.f,14.f,12.f,180,180);
    }else{
        const PointF p[]={{x+2,y+3},{x+16,y+3},{x+16,y+13},{x+9,y+13},{x+5,y+16},{x+5,y+13},{x+2,y+13},{x+2,y+3}};
        g.DrawLines(&pen,p,int(std::size(p)));
        g.DrawLine(&pen,x+6.f,y+7.f,x+12.f,y+7.f);
        g.DrawLine(&pen,x+6.f,y+9.5f,x+10.f,y+9.5f);
    }
}
inline void railEntry(Graphics& g,const RectF& area,const std::wstring& title,RailMark icon,State state,float scale){
    if(state.selected||state.hot||state.pressed)panel(g,area,
        state.selected?selection:(state.pressed?surface:field),
        state.selected?selectedEdge:(state.hot?edgeHot:0),scale,8.f);
    if(state.focused&&state.enabled)outline(g,area,5.f,std::max(1.1f,hairline(scale)),accent);
    const auto iconColor=state.selected?detail:state.enabled?ink:quiet;
    railIcon(g,icon,area.X+12.f,area.Y+(area.Height-18.f)*.5f,iconColor,scale);
    Font f(L"Segoe UI Semibold",16.f,FontStyleRegular,UnitPixel);
    StringFormat format(StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags()|StringFormatFlagsNoWrap|StringFormatFlagsLineLimit);
    format.SetLineAlignment(StringAlignmentCenter);
    SolidBrush fill(state.selected||state.hot?ink:state.enabled?muted:quiet);
    g.DrawString(title.c_str(),-1,&f,RectF(area.X+38.f,area.Y,area.Width-45.f,area.Height),&format,&fill);
}

inline void stage(Graphics& g,const RectF& area,Bitmap* art,float scale) {
    panel(g,area,surface,0,scale,6.f);
    const auto state=g.Save();
    GraphicsPath clip;rounded(clip,area,6.f);g.SetClip(&clip,CombineModeIntersect);
    const auto right=area.GetRight();
    if(art&&art->GetWidth()>0&&art->GetHeight()>0){
        const auto sw=float(art->GetWidth()),sh=float(art->GetHeight());
        const RectF bay(right-area.Width*.60f,area.Y,area.Width*.60f,area.Height);
        const float cropW=std::min(sw,sh*bay.Width/bay.Height),cropH=std::min(sh,sw*bay.Height/bay.Width);
        g.DrawImage(art,bay,(sw-cropW)*.5f,(sh-cropH)*.43f,cropW,cropH,UnitPixel);
        // Same deep-charcoal editorial cut as the approved Cast reference.
        const PointF cover[]={{area.X,area.Y},{right-area.Width*.55f,area.Y},
                              {right-area.Width*.66f,area.GetBottom()},{area.X,area.GetBottom()}};
        SolidBrush charcoal(surface);
        g.FillPolygon(&charcoal,cover,4);
    }else{
        const RectF bay(right-area.Width*.32f-40.f,area.Y+36.f,area.Width*.32f,area.Height-72.f);
        const RectF back(bay.X+12.f,bay.Y+12.f,bay.Width,bay.Height);
        outline(g,back,2.f,hairline(scale),edge);
        outline(g,bay,2.f,hairline(scale),edgeHot);
        const auto cx=bay.X+bay.Width*.5f,cy=bay.Y+bay.Height*.5f;
        for(const bool r:{false,true})for(const bool b:{false,true}){
            const auto x=r?bay.GetRight():bay.X,y=b?bay.GetBottom():bay.Y;
            line(g,x,y,x+(r?-17.f:17.f),y,selectedEdge,scale);
            line(g,x,y,x,y+(b?-17.f:17.f),selectedEdge,scale);
        }
        line(g,cx-7.f,cy,cx+7.f,cy,workspace_palette::edgeHot,scale);
        line(g,cx,cy-7.f,cx,cy+7.f,workspace_palette::edgeHot,scale);
    }
    g.Restore(state);outline(g,area,6.f,hairline(scale),edge);
}
}

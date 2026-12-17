#pragma once

// Inline EQ widgets for the Cast screen. They submit parameters only; the
// existing streaming transport owns playback and never sees UI hit actions.
#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>
#include <gdiplus.h>
#include "voice_live_eq.h"
#include "studio_chrome.h"

namespace oddtake::voiceeq::ui {
namespace theme=workspace_palette;
using namespace Gdiplus;
inline constexpr int originalButton=810, eqButton=811, resetButton=812, lowCutButton=813;
inline constexpr std::array<const wchar_t*,5> labels{L"Low cut",L"Bass",L"Presence",L"Air",L"Preview level"};
inline constexpr DWORD surface=theme::panel;

class Controls {
    std::array<HWND,9> controls{};
    HWND owner{};
    IAccPropServices* names{};
    bool bypass=false, enabled=false, lowCutOn=false;
    float scale=1;
    inline static constexpr GUID accessibleName{0x608d3df8,0x8128,0x4aa7,{0xa4,0x28,0xf5,0x5e,0x49,0x26,0x72,0x91}};

    static void fill(HDC dc,RECT area,COLORREF color){
        SetDCBrushColor(dc,color);
        FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void placeWidget(HWND h,int x,int y,int w,int height,bool available=true) const {
        RECT current{};GetWindowRect(h,&current);
        POINT corner{current.left,current.top};ScreenToClient(owner,&corner);
        const int xx=int(float(x)*scale), yy=int(float(y)*scale);
        const int ww=std::max(1,int(float(w)*scale)),hh=std::max(1,int(float(height)*scale));
        if(corner.x!=xx||corner.y!=yy||current.right-current.left!=ww||current.bottom-current.top!=hh)
            SetWindowPos(h,nullptr,xx,yy,ww,hh,SWP_NOACTIVATE|SWP_NOZORDER);
        if(bool(IsWindowEnabled(h))!=(enabled&&available))EnableWindow(h,enabled&&available);
        if(!IsWindowVisible(h))ShowWindow(h,SW_SHOWNA);
    }
public:
    bool create(HWND parent,HINSTANCE instance){
        owner=parent;
        const INITCOMMONCONTROLSEX init{sizeof(init),ICC_BAR_CLASSES};
        if(!InitCommonControlsEx(&init))return false;
        CoCreateInstance(__uuidof(CAccPropServices),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&names));
        for(std::size_t n=0;n<controls.size();++n){
            const auto idx=static_cast<int>(n);
            const bool slider=n<labels.size();
            const auto name=slider?labels[n]:n==5?L"Original":n==6?L"EQ":n==7?L"Reset EQ":L"Enable low cut";
            const DWORD flags=WS_CHILD|WS_TABSTOP|(slider?TBS_HORZ|TBS_NOTICKS:BS_OWNERDRAW);
            const auto id=slider?0:originalButton+idx-5;
            const auto h=CreateWindowExW(0,slider?TRACKBAR_CLASSW:L"BUTTON",name,flags,0,0,0,0,parent,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
            if(!h)return false;
            controls[n]=h;
            if(names)names->SetHwndPropStr(h,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,accessibleName,name);
            if(slider){
                SendMessageW(h,TBM_SETRANGEMIN,FALSE,n==4?live::minLevel:n?minDb:minLowCutHz);
                SendMessageW(h,TBM_SETRANGEMAX,FALSE,n==4?live::maxLevel:n?maxDb:maxLowCutHz);
                SendMessageW(h,TBM_SETLINESIZE,0,1);
                SendMessageW(h,TBM_SETPAGESIZE,0,n==4?3:1);
            }
        }
        return true;
    }
    void release(){
        if(!names)return;
        for(auto h:controls)if(IsWindow(h))
            names->ClearHwndProps(h,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,&accessibleName,1);
        names->Release();names=nullptr;
    }
    const auto& group() const {return controls;}
    HWND track(std::size_t i) const{return controls[i];}
    HWND mode(int id) const{return controls.at(std::size_t(id-originalButton+5));}
    bool owns(HWND h)const{return h&&std::find(controls.begin(),controls.begin()+5,h)!=controls.begin()+5;}
    static bool isButton(int id){return id>=originalButton&&id<=lowCutButton;}
    void hide(){for(auto h:controls)if(h)ShowWindow(h,SW_HIDE);}
    static std::array<int,5> values(const live::Parameters& p){
        return {p.eq.lowCut,p.eq.bass,p.eq.presence,p.eq.air,p.level};
    }
    static std::wstring valueText(std::size_t i,int n){
        if(!i){const int v=lowCutFrequency(n);
            return v?std::to_wstring(v)+L" Hz":L"Off";}
        if(i==4&&n<=live::minLevel)return L"Mute";
        return (n>0?L"+":L"")+std::to_wstring(n)+L" dB";
    }
    void place(int trackLeft,int rowsY,int trackWidth,int rowStep,int modeLeft,int headerY,int resetX,int resetY,
               float newScale,bool allow,const live::Parameters& p){
        scale=newScale;enabled=allow;const bool changedMode=bypass!=p.eq.bypass;bypass=p.eq.bypass;
        const bool changedCut=lowCutOn!=(p.eq.lowCut!=0);lowCutOn=p.eq.lowCut!=0;
        auto v=values(p);v[0]=lowCutOn?v[0]:minLowCutHz;
        for(std::size_t i=0;i<5;++i){
            const auto h=track(i);
            if(int(SendMessageW(h,TBM_GETPOS,0,0))!=v[i])
                SendMessageW(h,TBM_SETPOS,TRUE,v[i]);
            placeWidget(h,trackLeft,rowsY+int(i)*rowStep,trackWidth,19,i!=0||lowCutOn);
            if(changedMode)InvalidateRect(h,nullptr,FALSE);
        }
        placeWidget(controls[5],modeLeft,headerY,66,29);
        placeWidget(controls[6],modeLeft+67,headerY,38,29);
        placeWidget(controls[7],resetX,resetY,80,27);
        placeWidget(controls[8],trackLeft-72,rowsY,67,19);
        if(changedCut){
            const auto name=lowCutOn?L"Disable low cut":L"Enable low cut";
            SetWindowTextW(controls[8],name);
            if(names)names->SetHwndPropStr(controls[8],static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,accessibleName,name);
            InvalidateRect(controls[8],nullptr,FALSE);
        }
        if(changedMode)for(std::size_t i=5;i<7;++i)InvalidateRect(controls[i],nullptr,FALSE);
    }
    bool slide(HWND sender,live::Parameters& p) const {
        int* into[]={&p.eq.lowCut,&p.eq.bass,&p.eq.presence,&p.eq.air,&p.level};
        for(std::size_t i=0;i<labels.size();++i)if(controls[i]==sender){
            const auto v=int(SendMessageW(sender,TBM_GETPOS,0,0));
            if(*into[i]==v)return false;
            *into[i]=v;
            // Adjusting a band is an instruction to hear it. A click/release
            // with no movement and the shared output level are not.
            if(i+1<labels.size())p.eq.bypass=false;
            return true;
        }
        return false;
    }
    static const wchar_t* guide(const live::Parameters& p){
        return p.eq.bypass?L"Original is dry. Move a band to hear EQ.":L"Preview only. The WAV stays unchanged.";
    }
    static void choose(int id,live::Parameters& p){
        if(id==resetButton){p.eq={};return;}
        if(id==lowCutButton){p.eq.lowCut=p.eq.lowCut?0:minLowCutHz;p.eq.bypass=false;return;}
        if(id==originalButton||id==eqButton)p.eq.bypass=id==originalButton;
    }
    LRESULT paint(const NMCUSTOMDRAW& item)const{
        if(item.dwDrawStage!=CDDS_PREPAINT)return CDRF_DODEFAULT;
        const auto h=item.hdr.hwndFrom;
        RECT client{},channel{},thumb{};
        GetClientRect(h,&client);
        SendMessageW(h,TBM_GETCHANNELRECT,0,LPARAM(&channel));
        SendMessageW(h,TBM_GETTHUMBRECT,0,LPARAM(&thumb));
        fill(item.hdc,client,theme::native(surface));
        const int left=channel.left,right=channel.right,y=(thumb.top+thumb.bottom)/2;
        const int at=(thumb.left+thumb.right)/2;
        int neutral=h==controls[0]?left:h==controls[4]?left+(right-left)*(-live::minLevel)/(live::maxLevel-live::minLevel):(left+right)/2;
        const COLORREF color=!IsWindowEnabled(h)||(bypass&&h!=controls[4])?theme::native(theme::edgeHot):theme::native(theme::primary);
        fill(item.hdc,{left,y-1,right,y+2},theme::native(theme::track));
        fill(item.hdc,{neutral,y-4,neutral+1,y+5},theme::native(theme::selectedEdge));
        if(abs(at-neutral)>1)fill(item.hdc,{std::min(neutral,at),y-1,std::max(neutral,at),y+2},color);
        const auto oldPen=SelectObject(item.hdc,GetStockObject(NULL_PEN));
        const auto oldBrush=SelectObject(item.hdc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(item.hdc,!IsWindowEnabled(h)?theme::native(theme::track):abs(at-neutral)<=1?theme::native(theme::ink):color);
        const auto radius=std::max(3,int(4*scale));
        Ellipse(item.hdc,at-radius,y-radius,at+radius+1,y+radius+1);
        SelectObject(item.hdc,oldBrush);SelectObject(item.hdc,oldPen);
        if(GetFocus()==h){auto focus=client;InflateRect(&focus,-1,-1);DrawFocusRect(item.hdc,&focus);}
        return CDRF_SKIPDEFAULT;
    }
    void drawButton(const DRAWITEMSTRUCT& d)const{
        RECT r=d.rcItem;
        const auto id=int(d.CtlID);
        const bool selected=id==lowCutButton?lowCutOn:id==(bypass?originalButton:eqButton);
        const bool pressed=(d.itemState&ODS_SELECTED)!=0;
        const bool focused=(d.itemState&ODS_FOCUS)!=0;
        const auto title=id==originalButton?L"Original":id==eqButton?L"EQ":id==resetButton?L"Reset EQ":L"Low cut";
        Graphics g(d.hDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const RectF area(float(r.left),float(r.top),float(r.right-r.left),float(r.bottom-r.top));
        const auto ink=studio_chrome::colors(studio_chrome::Role::utility,
                                             {(d.itemState&ODS_DISABLED)==0,false,pressed,focused,selected});
        studio_chrome::panel(g,area,ink.fill,ink.line,1,3*scale);
        if(focused)studio_chrome::outline(g,area,3*scale,1,theme::focus);
        studio_chrome::centered(g,area,title,ink.text,4*scale,(id==lowCutButton?11:13)*scale,10*scale);
    }
};

} // namespace oddtake::voiceeq::ui

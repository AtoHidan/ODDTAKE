#pragma once
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <algorithm>
#include <string>
#include <vector>
#include "studio_chrome.h"

namespace studio_popup {
using namespace Gdiplus;
struct Item { UINT id{}; std::wstring name; bool enabled=true,checked=false,divider=false; };
inline std::vector<Item> menuItems(HMENU menu){
    std::vector<Item> result;
    bool divider=false;
    const int count=GetMenuItemCount(menu);
    for(int i=0;i<count;++i){
        MENUITEMINFOW info{};info.cbSize=sizeof(info);
        info.fMask=MIIM_FTYPE|MIIM_STATE|MIIM_ID|MIIM_STRING;
        if(!GetMenuItemInfoW(menu,UINT(i),TRUE,&info))continue;
        if(info.fType&MFT_SEPARATOR){divider=true;continue;}
        std::wstring label(size_t(info.cch)+1,L'\0');
        info.dwTypeData=label.data();info.cch=UINT(label.size());
        if(!GetMenuItemInfoW(menu,UINT(i),TRUE,&info))continue;
        label.resize(info.cch);
        for(size_t at=0;(at=label.find(L"&&",at))!=std::wstring::npos;++at)label.erase(at,1);
        result.push_back({info.wID,std::move(label),bool(info.wID)&&!(info.fState&MFS_DISABLED),
                          bool(info.fState&MFS_CHECKED),divider});
        divider=false;
    }
    return result;
}
struct Geometry{RECT rect{};int pad{},head{},foot{},row{},count{};float scale{};};
inline Geometry geometry(RECT anchor,RECT work,UINT dpi,int count,int wide){
    const float s=std::clamp(float(dpi)/96.f,.75f,2.5f);
    const int roomW=std::max(80L,work.right-work.left-16),roomH=std::max(95L,work.bottom-work.top-16);
    Geometry g{{},int(8*s),int(40*s),int(29*s),int(38*s),0,s};
    g.count=std::max(1,std::min({count,8,(roomH-g.head-g.foot)/g.row}));
    const int width=std::min(roomW,std::max(int(275*s),wide)),height=g.head+g.count*g.row+g.foot;
    const auto x=std::clamp(anchor.left,work.left+8,std::max(work.left+8,work.right-8-width));
    LONG y=anchor.bottom+5;
    if(y+height>work.bottom-8)y=anchor.top-5-height;
    y=std::clamp(y,work.top+8,std::max(work.top+8,work.bottom-8-height));
    g.rect={x,y,x+width,y+height};
    return g;
}

#if defined(ODDTAKE_TEST_PRODUCTION_START)
inline void (*afterOpen)(HWND,HWND)=nullptr;
#endif
class Popup {
    const std::vector<Item>& rows_;
    std::wstring title_;
    const Geometry g_;
    HWND win_{},list_{};
    bool done_=false,closing_=false,ignoreOpeningUp_=true;
    int selected_=-1,hover_=-1,pressed_=-1;
    UINT result_=0;
    HBRUSH bg_{};
    static constexpr DWORD panel=workspace_palette::inset,edge=workspace_palette::controlEdge,
        ink=workspace_palette::ink,muted=workspace_palette::muted,accent=workspace_palette::detail;
    int px(float n)const{return int(n*g_.scale+.5f);}
    int width()const{return g_.rect.right-g_.rect.left;}
    int height()const{return g_.rect.bottom-g_.rect.top;}
    bool scrollable()const{return int(rows_.size())>g_.count;}
    int top()const{return list_?std::max(0,int(SendMessageW(list_,LB_GETTOPINDEX,0,0))):0;}
    void refresh(){
        if(list_)InvalidateRect(list_,nullptr,FALSE);
        if(win_)InvalidateRect(win_,nullptr,FALSE);
    }
    bool enabled(int i)const{return i>=0&&i<int(rows_.size())&&rows_[size_t(i)].enabled;}
    int next(int from,int step)const{
        for(auto i=from+step;i>=0&&i<int(rows_.size());i+=step)if(enabled(i))return i;
        return -1;
    }
    void aim(int i){
        if(!enabled(i))return;
        selected_=i;hover_=-1;
        SendMessageW(list_,LB_SETCURSEL,WPARAM(i),0);
        refresh();
    }
    void scroll(int value){
        SendMessageW(list_,LB_SETTOPINDEX,WPARAM(std::clamp(value,0,std::max(0,int(rows_.size())-g_.count))),0);
        hover_=pressed_=-1;refresh();
    }
    void close(UINT id=0){if(!done_){done_=true;result_=id;}}
    void choose(int i){if(enabled(i))close(rows_[size_t(i)].id);}
    int hit(LPARAM l)const{
        RECT r{};GetClientRect(list_,&r);
        const POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if(!PtInRect(&r,p))return -1;
        const int i=top()+p.y/g_.row;
        return i>=0&&i<int(rows_.size())?i:-1;
    }
    void text(Graphics& graphics,const std::wstring& label,const RectF& area,int size,DWORD color,
              bool strong=false)const{
        Font font(L"Segoe UI",float(px(float(size))),strong?FontStyleBold:FontStyleRegular,UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(StringFormatFlagsNoWrap|StringFormatFlagsLineLimit);
        format.SetLineAlignment(StringAlignmentCenter);
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush brush(color);graphics.DrawString(label.c_str(),-1,&font,area,&format,&brush);
    }
    void paint(HDC dc)const{
        Graphics graphics(dc);graphics.SetSmoothingMode(SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        graphics.Clear(Color(panel));
        const int w=width(),h=height(),p=g_.pad;
        studio_chrome::outline(graphics,RectF(0.f,0.f,float(w),float(h)),float(px(12)),1.f,edge);
        text(graphics,title_,RectF(float(p+px(8)),0.f,float(w-2*p-px(16)),float(g_.head)),13,accent,true);
        Pen line(Color(edge),1.f);
        graphics.DrawLine(&line,p,g_.head-1,w-p,g_.head-1);
        graphics.DrawLine(&line,p,h-g_.foot,w-p,h-g_.foot);
        text(graphics,L"\u2191 \u2193  Navigate      Enter  Select      Esc  Close",
            RectF(float(p+px(8)),float(h-g_.foot),float(w-2*p-px(16)),float(g_.foot)),11,muted);
        if(scrollable()){
            const float units=float(g_.count*g_.row),factor=units/float(rows_.size());
            const RectF track(float(w-p-1),float(g_.head+3),float(px(3)),units-6.f);
            const RectF thumb(track.X,track.Y+factor*float(top())*.98f,track.Width,
                              std::min(track.Height,std::max(float(px(12)),factor*float(g_.count)-6.f)));
            studio_chrome::panel(graphics,track,workspace_palette::track,0,g_.scale,2);
            studio_chrome::panel(graphics,thumb,workspace_palette::selectedEdge,0,g_.scale,2);
        }
    }
    void drawRow(const DRAWITEMSTRUCT& d)const{
        if(d.itemID>=rows_.size())return;
        const auto& item=rows_[d.itemID];const bool active=item.enabled&&(int(d.itemID)==(hover_>=0?hover_:selected_));
        const auto& r=d.rcItem; const int x=r.left,y=r.top,w=r.right-x,h=r.bottom-y;
        FillRect(d.hDC,&r,bg_);
        Graphics graphics(d.hDC);graphics.SetSmoothingMode(SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        if(active||item.checked)studio_chrome::panel(graphics,
            RectF(float(x+2),float(y+3),float(w-4),float(h-6)),active?workspace_palette::selection:workspace_palette::field,
            active?workspace_palette::selectedEdge:0,g_.scale,float(px(7)));
        if(item.divider){
            Pen separator(Color(edge),1.f);graphics.DrawLine(&separator,x+px(8),y+1,x+w-px(8),y+1);
        }
        if(item.checked){
            Pen tick(Color(accent),float(px(2)));tick.SetStartCap(LineCapRound);tick.SetEndCap(LineCapRound);
            const int mid=y+h/2;
            Point points[]={{x+px(10),mid},{x+px(14),mid+px(4)},{x+px(21),mid-px(4)}};
            graphics.DrawLines(&tick,points,3);
        }
        text(graphics,item.name,RectF(float(x+px(31)),float(y),float(w-px(42)),float(h)),
            14,item.enabled?ink:muted,item.checked);
    }
    bool key(WPARAM w){
        if(w==VK_ESCAPE||w==VK_TAB){close();return true;}
        if(w==VK_RETURN||w==VK_SPACE){choose(selected_);return true;}
        int item=-1;
        switch(w){
        case VK_UP:item=next(selected_<0?int(rows_.size()):selected_,-1);break;
        case VK_DOWN:item=next(selected_,1);break;
        case VK_HOME:item=next(-1,1);break;
        case VK_END:item=next(int(rows_.size()),-1);break;
        case VK_PRIOR:item=next(std::max(-1,selected_-g_.count-1),1);break;
        case VK_NEXT:item=next(std::min(int(rows_.size()),selected_+g_.count+1),-1);break;
        default:return false;
        }
        aim(item);return true;
    }
    static LRESULT CALLBACK listProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data){
        auto& self=*reinterpret_cast<Popup*>(data);
        switch(msg){
        case WM_GETDLGCODE:return DLGC_WANTALLKEYS|DLGC_WANTARROWS|DLGC_WANTCHARS;
        case WM_KEYDOWN:if(self.key(w))return 0;break;
        case WM_SYSKEYDOWN:if(w==VK_UP||w==VK_F4){self.close();return 0;}break;
        case WM_CHAR:
            if(w>=32&&w<0xffff){
                const int start=std::max(-1,self.selected_),count=int(self.rows_.size());
                for(int offset=1;offset<=count;++offset){
                    const int i=(start+offset)%count;
                    const auto& row=self.rows_[size_t(i)];
                    const wchar_t letter=wchar_t(w);
                    if(row.enabled&&!row.name.empty()&&CompareStringOrdinal(&letter,1,row.name.c_str(),1,TRUE)==CSTR_EQUAL){self.aim(i);break;}
                }
            }
            return 0;
        case WM_MOUSEMOVE:{
            const int over=self.hit(l);
            const int hover=self.enabled(over)?over:-1;
            if(hover!=self.hover_){self.hover_=hover;self.refresh();}
            return 0;
        }
        case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:{
            self.ignoreOpeningUp_=false;
            const int i=self.hit(l);self.pressed_=self.enabled(i)?i:-1;
            if(i<0){
                POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(h,&p);
                if(!PtInRect(&self.g_.rect,p))self.close();
                else if(p.x>self.g_.rect.right-self.g_.pad-6)
                    self.scroll((p.y-self.g_.rect.top-self.g_.head)*int(self.rows_.size())/
                                std::max(1,self.g_.count*self.g_.row));
            }
            return 0;
        }
        case WM_LBUTTONUP:{
            if(!self.ignoreOpeningUp_&&self.pressed_>=0&&self.pressed_==self.hit(l))self.choose(self.pressed_);
            self.ignoreOpeningUp_=false;self.pressed_=-1;return 0;
        }
        case WM_RBUTTONDOWN:self.close();return 0;
        case WM_MOUSEWHEEL:{
            const int delta=GET_WHEEL_DELTA_WPARAM(w);
            if(delta)self.scroll(self.top()-(delta>0?1:-1)*std::max(1,abs(delta)/WHEEL_DELTA)*2);
            return 0;
        }
        case WM_CAPTURECHANGED:if(!self.closing_&&HWND(l)!=h)self.close();break;
        case WM_NCDESTROY:RemoveWindowSubclass(h,listProc,id);break;
        }
        return DefSubclassProc(h,msg,w,l);
    }
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l){
        if(msg==WM_NCCREATE)SetWindowLongPtrW(h,GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        auto* self=reinterpret_cast<Popup*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if(!self)return DefWindowProcW(h,msg,w,l);
        switch(msg){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);self->paint(dc);EndPaint(h,&ps);return 0;}
        case WM_PRINTCLIENT:self->paint(HDC(w));return 0;
        case WM_CTLCOLORLISTBOX:return LRESULT(self->bg_);
        case WM_DRAWITEM:{const auto& d=*reinterpret_cast<DRAWITEMSTRUCT*>(l);self->drawRow(d);return TRUE;}
        case WM_MEASUREITEM:reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight=UINT(self->g_.row);return TRUE;
        case WM_ACTIVATE:if(LOWORD(w)==WA_INACTIVE&&!self->closing_)self->close();return 0;
        case WM_CANCELMODE:case WM_CLOSE:self->close();return 0;
        default:return DefWindowProcW(h,msg,w,l);
        }
    }

    Popup(const std::vector<Item>& rows,std::wstring title,Geometry g):rows_(rows),title_(std::move(title)),g_(g){}
public:
    static UINT run(HWND owner,RECT anchor,const std::wstring& title,const std::vector<Item>& rows){
        if(rows.empty()||rows.size()>512||!IsWindow(owner))return 0;
        static bool showing=false;
        if(showing)return 0;
        struct Guard{bool& flag;~Guard(){flag=false;}} guard{showing};
        showing=true;
        const auto instance=GetModuleHandleW(nullptr);
        const wchar_t* name=L"OddtakeStudioPopup";
        WNDCLASSW cls{};cls.style=CS_DROPSHADOW;cls.lpfnWndProc=proc;cls.hInstance=instance;
        cls.lpszClassName=name;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return 0;
        MONITORINFO m{sizeof(m)};GetMonitorInfoW(MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST),&m);
        const auto dpi=GetDpiForWindow(owner);
        size_t longest=0;
        for(const auto& item:rows)longest=std::max(longest,item.name.size());
        const int wide=int(std::clamp<size_t>(longest*8+72,290,564)*float(dpi?dpi:96)/96.f);
        Popup popup(rows,title,geometry(anchor,m.rcWork,dpi?dpi:96,int(rows.size()),wide));
        const auto& g=popup.g_;
        popup.bg_=CreateSolidBrush(workspace_palette::native(panel));
        if(!popup.bg_)return 0;
        const auto prior=GetFocus();
        popup.win_=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,name,title.c_str(),WS_POPUP,
            g.rect.left,g.rect.top,popup.width(),popup.height(),owner,nullptr,instance,&popup);
        if(popup.win_){
            popup.list_=CreateWindowExW(0,L"LISTBOX",nullptr,WS_CHILD|WS_VISIBLE|LBS_OWNERDRAWFIXED|
                LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT|LBS_NOTIFY,g.pad,g.head,
                popup.width()-2*g.pad-(popup.scrollable()?7:0),g.count*g.row,
                popup.win_,nullptr,instance,nullptr);
            if(popup.list_&&SetWindowSubclass(popup.list_,listProc,1,reinterpret_cast<DWORD_PTR>(&popup))){
                SendMessageW(popup.list_,LB_SETITEMHEIGHT,0,g.row);
                for(const auto& row:rows)SendMessageW(popup.list_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(row.name.c_str()));
                auto region=CreateRoundRectRgn(0,0,popup.width()+1,popup.height()+1,popup.px(13),popup.px(13));
                if(region&&!SetWindowRgn(popup.win_,region,FALSE))DeleteObject(region);
                for(int i=0;i<int(rows.size());++i)if(rows[size_t(i)].checked&&popup.enabled(i)){popup.aim(i);break;}
                if(popup.selected_<0)popup.aim(popup.next(-1,1));
                ShowWindow(popup.win_,SW_SHOW);
                SetFocus(popup.list_);SetCapture(popup.list_);
                UpdateWindow(popup.win_);UpdateWindow(popup.list_);
#if defined(ODDTAKE_TEST_PRODUCTION_START)
                if(afterOpen)afterOpen(popup.win_,popup.list_);
#endif
                MSG msg{};
                while(!popup.done_&&IsWindow(popup.win_)&&IsWindow(owner)){
                    const auto got=GetMessageW(&msg,nullptr,0,0);
                    if(got<=0){if(!got)PostQuitMessage(int(msg.wParam));break;}
                    if(msg.hwnd==owner&&msg.message==WM_CLOSE){popup.close();PostMessageW(owner,WM_CLOSE,msg.wParam,msg.lParam);break;}
                    TranslateMessage(&msg);DispatchMessageW(&msg);
                }
            }
            popup.closing_=true;
            if(popup.list_&&GetCapture()==popup.list_)ReleaseCapture();
            DestroyWindow(popup.win_);
            if(prior&&IsWindow(prior)&&IsWindowVisible(prior))SetFocus(prior);
        }
        DeleteObject(popup.bg_);
        return popup.result_;
    }
};
}

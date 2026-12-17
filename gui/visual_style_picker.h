#pragma once

// A native, accessible five-row picker for the existing Production style field.
#include "visual_style.h"
#include "visual_style_preview.h"
#include <commctrl.h>
#include <windowsx.h>
#include <cmath>

namespace visual_style::picker {
namespace ui=studio_chrome;
using namespace Gdiplus;
inline constexpr UINT dismissed=WM_APP+137;
inline constexpr UINT listId=9301;
inline constexpr int shown=5;
struct Row {
    UINT command{};
    unsigned number{};
    std::wstring name,group,details;
    std::string id;
};
inline std::vector<Row> items(std::string_view selected,std::span<const backend::CustomStyle> custom={},bool allowNew=false){
    std::vector<Row> rows;
    auto append=[&](size_t index){
        const auto& look=choices()[index];
        rows.push_back({first+UINT(index),look.atlas_number,widen(look.label),
            look.atlas_number?widen(look.group):originalsHeading,widen(look.subject),std::string(look.id)});
    };
    for(size_t n=0;n<choices().size();++n)if(choices()[n].atlas_number)append(n);
    for(size_t n=0;n<choices().size();++n)if(!choices()[n].atlas_number)append(n);
    for(size_t n=0;n<custom.size();++n)
        rows.push_back({customFirst+UINT(n),0,widen(custom[n].name),customHeading,widen(custom[n].direction),custom[n].id});
    if(allowNew)rows.push_back({newStyle,0,L"New custom style\u2026",L"Custom styles",L"",{}});
    if(std::any_of(custom.begin(),custom.end(),[&](const auto& look){return look.id==selected;}))
        rows.push_back({savePreview,0,L"Save preview for selected style\u2026",L"Custom styles",L"",{}});
    return rows;
}
struct Geometry {
    static constexpr int listX=17,listY=102,listW=239,row=39,trackX=261,previewX=284;
    static constexpr float height=378.f;
    float scale=1,logicalW=650;
    int width=650,heightPx=378,rowPx=39;
    RECT screen{};
};
inline Geometry geometry(RECT anchor,RECT work,UINT dpi){
    Geometry result;
    constexpr int gap=8;
    const int availableW=(std::max)(1,int(work.right-work.left)-2*gap);
    const int availableH=(std::max)(1,int(work.bottom-work.top)-2*gap);
    result.scale=(std::min)({float((std::max)(72u,dpi))/96.f,float(availableW)/585.f,float(availableH)/Geometry::height});
    result.logicalW=(std::min)(650.f,float(availableW)/result.scale);
    result.width=int(result.logicalW*result.scale);
    result.heightPx=int(Geometry::height*result.scale);
    result.rowPx=(std::max)(1,int(float(Geometry::row)*result.scale));
    const int x=(std::clamp)(int(anchor.right)-result.width,int(work.left)+gap,
                             (std::max)(int(work.left)+gap,int(work.right)-gap-result.width));
    auto y=int(anchor.bottom)+gap;
    if(y+result.heightPx>work.bottom-gap)y=int(anchor.top)-gap-result.heightPx;
    y=(std::clamp)(y,int(work.top)+gap,(std::max)(int(work.top)+gap,int(work.bottom)-gap-result.heightPx));
    result.screen={x,y,x+result.width,y+result.heightPx};
    return result;
}
class Popup {
    HWND owner_{},window_{},list_{};
    HBRUSH listBrush_{};
    Geometry bounds_{};
    std::vector<Row> rows_;
    std::string selected_;
    std::wstring selectedName_,project_;
    std::filesystem::path projectFolder_;
    preview::Sheets sheets_;
    std::unique_ptr<Bitmap> image_;
    int preview_=-1,keyboard_=-1,hover_=-1,pressed_=-1,wheelDelta_=0;
    bool tracking_=false,dragging_=false,closing_=false;
    int dragOffset_=0;
    static constexpr auto className=L"OddtakeDeepSeaVisualStyle";
    int px(float x)const{return int(std::round(x*bounds_.scale));}
    int top()const{return list_?(std::max)(0,int(SendMessageW(list_,LB_GETTOPINDEX,0,0))):0;}
    int maxTop()const{return (std::max)(0,int(rows_.size())-shown);}
    int hit(LPARAM l)const{
        const int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
        if(x<0||y<0||x>=px(Geometry::listW)||y>=bounds_.rowPx*shown)return -1;
        const int i=top()+y/bounds_.rowPx;
        return i>=0&&i<int(rows_.size())?i:-1;
    }
    void refresh(){
        if(window_)InvalidateRect(window_,nullptr,FALSE);
        if(list_)InvalidateRect(list_,nullptr,FALSE);
    }
    void scrollTo(int next){
        if(!list_)return;
        next=(std::clamp)(next,0,maxTop());
        if(next==top())return;
        hover_=-1;pressed_=-1;
        SendMessageW(list_,LB_SETTOPINDEX,WPARAM(next),0);refresh();
    }
    void previewAt(int row){
        if(row<0||row>=int(rows_.size())||row==preview_||rows_[size_t(row)].id.empty())return;
        preview_=row;
        const auto& key=rows_[size_t(row)].id;
        try{
            image_=backend::custom_style_id(key)?preview::custom(projectFolder_,project_,key):sheets_.lookup(key);
        }catch(...){image_.reset();}
    }
    void aim(int row,bool reveal){
        if(row<0||row>=int(rows_.size()))return;
        keyboard_=row;hover_=-1;
        const int before=top();
        const int desired=reveal?(row<before?row:row>=before+shown?row-shown+1:before):before;
        SendMessageW(list_,LB_SETCURSEL,WPARAM(row),0);
        scrollTo(desired);
        previewAt(row);refresh();
    }
    void choose(int row){
        if(row>=0&&row<int(rows_.size()))close(true,rows_[size_t(row)].command);
    }
    void wheel(int delta){
        wheelDelta_+=delta;
        const int notches=wheelDelta_/WHEEL_DELTA;
        if(!notches)return;
        wheelDelta_%=WHEEL_DELTA;
        scrollTo(top()-notches);
    }
    RECT scrollTrack()const{
        return {px(Geometry::trackX),px(Geometry::listY+2),px(Geometry::trackX+9),px(Geometry::listY)+bounds_.rowPx*shown-2};
    }
    RECT thumb()const{
        auto track=scrollTrack();
        const int extent=track.bottom-track.top;
        const int high=(std::max)(px(25),extent*shown/(std::max)(shown,int(rows_.size())));
        const int from=int(track.top)+(maxTop()?((extent-high)*top()+maxTop()/2)/maxTop():0);
        return {track.left+1,from,track.right-1,from+high};
    }
    void dragTo(int y){
        const auto track=scrollTrack(),slider=thumb();
        const int available=(track.bottom-track.top)-(slider.bottom-slider.top);
        if(available>0)scrollTo(((std::clamp)(y-dragOffset_-int(track.top),0,available)*maxTop()+available/2)/available);
    }
    static void glyphText(Graphics& g,RectF rect,std::wstring_view value,const Font& font,DWORD color,
                          int align,bool wrap,bool supporting=false){
        if(value.empty()||rect.Width<1||rect.Height<1)return;
        StringFormat fmt(StringFormat::GenericTypographic());
        fmt.SetFormatFlags(StringFormatFlagsLineLimit|(wrap?0:StringFormatFlagsNoWrap));
        fmt.SetAlignment(StringAlignment(align));
        fmt.SetLineAlignment(wrap?StringAlignmentNear:StringAlignmentCenter);
        fmt.SetTrimming(supporting?StringTrimmingEllipsisWord:StringTrimmingEllipsisCharacter);
        SolidBrush ink(color);
        g.DrawString(value.data(),int(value.size()),&font,rect,&fmt,&ink);
    }
    static void type(Graphics& g,RectF rect,std::wstring_view value,float size,DWORD color,bool strong=false,int align=0){
        Font font(strong?L"Segoe UI Semibold":L"Segoe UI",size,FontStyleRegular,UnitPixel);
        glyphText(g,rect,value,font,color,align,false);
    }
    static void support(Graphics& g,RectF rect,std::wstring_view value,float size,DWORD color,int align=0,bool wrap=false){
        const ui::SupportingTextFamily supporting;
        const auto* family=supporting.get();
        const auto weight=family->IsStyleAvailable(FontStyleBold)?FontStyleBold:FontStyleRegular;
        Font font(family,size,weight,UnitPixel);
        glyphText(g,rect,value,font,color,align,wrap,true);
    }
    static void line(Graphics& g,float x,float y,float end,float y2,DWORD color,float width=1.f){
        Pen pen(Color(color),width);g.DrawLine(&pen,x,y,end,y2);
    }
    void paintList(const DRAWITEMSTRUCT& item)const{
        Graphics g(item.hDC);
        const auto rc=item.rcItem;
        SolidBrush bg(ui::surface);
        g.FillRectangle(&bg,int(rc.left),int(rc.top),int(rc.right-rc.left),int(rc.bottom-rc.top));
        if(item.itemID>=rows_.size())return;
        const auto i=int(item.itemID);
        const auto& row=rows_[item.itemID];
        g.TranslateTransform(float(rc.left),float(rc.top));
        g.ScaleTransform(bounds_.scale,bounds_.scale);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const float h=float(rc.bottom-rc.top)/bounds_.scale;
        const float w=float(rc.right-rc.left)/bounds_.scale;
        const bool current=!row.id.empty()&&row.id==selected_;
        const bool hot=hover_==i||(hover_<0&&keyboard_==i);
        if(hot||current)ui::panel(g,RectF(3,2,w-6,h-4),hot?ui::raised:ui::selection,
                                       current?ui::selectedEdge:ui::edgeHot,bounds_.scale,5);
        else if(i!=top()&&i>0&&row.group!=rows_[size_t(i-1)].group)line(g,9,0,w-10,0,ui::edge);
        if(row.number){
            const auto code=(row.number<10?L"0":L"")+std::to_wstring(row.number);
            support(g,RectF(11,0,26,h),code,12,hot?ui::detail:ui::quiet);
        }else if(row.id.empty()){
            type(g,RectF(11,0,26,h),row.command==newStyle?L"+":L"\u21b3",14,ui::detail,true);
        }else support(g,RectF(12,0,24,h),backend::custom_style_id(row.id)?L"C":L"O",11,ui::quiet);
        type(g,RectF(44,0,w-70,h),row.name,14,ui::ink,current||hot);
        if(current){
            line(g,w-23,h*.53f,w-19,h*.65f,ui::detail,1.8f);
            line(g,w-19,h*.65f,w-12,h*.43f,ui::detail,1.8f);
        }
    }
    void paint(HDC dc)const{
        Bitmap buffer(bounds_.width,bounds_.heightPx,PixelFormat32bppPARGB);
        {Graphics canvas(&buffer);draw(canvas);}
        Graphics out(dc);out.DrawImage(&buffer,0,0,bounds_.width,bounds_.heightPx);
    }
    void draw(Graphics& g)const{
        g.Clear(Color(ui::canvas));g.ScaleTransform(bounds_.scale,bounds_.scale);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        const float w=bounds_.logicalW,h=Geometry::height,divider=Geometry::previewX-10.f;
        const auto dp=bounds_.scale;
        ui::outline(g,RectF(.5f,.5f,w-1,h-1),8,ui::hairline(dp),ui::edgeHot);
        type(g,RectF(17,12,220,32),L"Visual style",24,ui::ink,true);
        support(g,RectF(18,45,245,19),L"ART DIRECTION ATLAS",11,ui::detail);
        ui::panel(g,RectF(w-188,22,131,25),ui::surface,ui::edge,dp,5);
        support(g,RectF(w-185,22,125,25),std::to_wstring(choices().size())+L" built-in looks",12,ui::muted,1);
        ui::panel(g,RectF(w-45,17,29,30),ui::surface,ui::edge,dp,6);
        type(g,RectF(w-45,16,29,30),L"\u00d7",19,ui::ink,false,1);
        line(g,14,72,w-14,72,ui::edge);
        line(g,divider,82,divider,330,ui::edge);
        const auto start=top();
        const int groupRow=keyboard_>=start&&keyboard_<start+shown?keyboard_:start;
        if(groupRow<int(rows_.size()))support(g,RectF(18,79,243,21),rows_[size_t(groupRow)].group,12,ui::muted);
        const float end=float(px(Geometry::listY)+bounds_.rowPx*shown)/dp;
        ui::panel(g,RectF(Geometry::listX-1,Geometry::listY-1,Geometry::listW+2,end-Geometry::listY+2),
                  ui::surface,ui::edge,dp,6);
        if(maxTop()){
            const auto t=scrollTrack(),s=thumb();
            auto rect=[&](RECT r){return RectF(float(r.left)/dp,float(r.top)/dp,float(r.right-r.left)/dp,float(r.bottom-r.top)/dp);};
            ui::panel(g,rect(t),ui::surface,0,dp,4);
            ui::panel(g,rect(s),dragging_?ui::detail:ui::edgeHot,0,dp,4);
        }
        auto range=std::to_wstring(start+1)+L"\u2013"+std::to_wstring((std::min)(start+shown,int(rows_.size())))+
                   L" of "+std::to_wstring(rows_.size());
        support(g,RectF(19,end+6,234,19),range,11,ui::quiet);
        const float x=Geometry::previewX,pw=w-x-17;
        const float imageH=(std::min)(177.f,pw/1.76f);
        support(g,RectF(x,80,pw,20),L"STYLE REFERENCE  /  ILLUSTRATIVE",11,ui::detail);
        const RectF picture(x,105,pw,imageH);
        ui::panel(g,picture,ui::surface,ui::edge,dp,6);
        if(image_){
            const float iw=float(image_->GetWidth()),ih=float(image_->GetHeight());
            const float s=(std::min)((pw-2)/iw,(imageH-2)/ih);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.DrawImage(image_.get(),RectF(x+(pw-iw*s)*.5f,picture.Y+(imageH-ih*s)*.5f,iw*s,ih*s));
        }else support(g,picture,L"No preview yet",13,ui::muted,1);
        if(preview_>=0&&preview_<int(rows_.size())){
            const auto& row=rows_[size_t(preview_)];
            const float after=picture.GetBottom()+5;
            type(g,RectF(x,after,pw,25),row.name,18,ui::ink,true);
            support(g,RectF(x,after+25,pw,30),row.details,12,ui::muted,0,true);
        }
        line(g,14,343,w-14,343,ui::edge);
        support(g,RectF(18,346,w*.51f,26),L"Current  /  "+selectedName_,12,ui::muted);
        support(g,RectF(w*.47f,346,w*.53f-16,26),L"\u2191 \u2193  Browse     Enter  Choose     Esc  Close",11,ui::quiet,2);
    }
    static LRESULT CALLBACK listProc(HWND child,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR ref){
        auto& self=*reinterpret_cast<Popup*>(ref);
        switch(msg){
        case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
        case WM_KEYDOWN:{
            const auto n=int(self.rows_.size());
            const auto i=self.hover_>=0?self.hover_:
                self.keyboard_<self.top()||self.keyboard_>=self.top()+shown?self.top():self.keyboard_;
            switch(w){
            case VK_ESCAPE:case VK_TAB:self.close(true);return 0;
            case VK_PRIOR:case VK_UP:self.aim((std::max)(0,i-1),true);return 0;
            case VK_NEXT:case VK_DOWN:self.aim((std::min)(n-1,i+1),true);return 0;
            case VK_HOME:self.aim(0,true);return 0;
            case VK_END:self.aim(n-1,true);return 0;
            case VK_RETURN:case VK_SPACE:
                if(!(l&(1<<30)))self.choose(i);
                return 0;
            }
            break;
        }
        case WM_MOUSEMOVE:{
            if(!self.tracking_){
                TRACKMOUSEEVENT event{sizeof(TRACKMOUSEEVENT),TME_LEAVE,child,0};
                self.tracking_=TrackMouseEvent(&event)!=FALSE;
            }
            const auto i=self.hit(l);
            if(i!=self.hover_){
                self.hover_=i;
                if(i>=0){
                    self.keyboard_=i;
                    SendMessageW(child,LB_SETCURSEL,WPARAM(i),0);
                    self.previewAt(i);
                }
                self.refresh();
            }
            return 0;
        }
        case WM_MOUSELEAVE:self.tracking_=false;self.hover_=-1;self.refresh();return 0;
        case WM_MOUSEWHEEL:self.wheel(GET_WHEEL_DELTA_WPARAM(w));return 0;
        case WM_LBUTTONDOWN:self.pressed_=self.hit(l);SetCapture(child);return 0;
        case WM_LBUTTONUP:{
            const int pos=self.hit(l),held=std::exchange(self.pressed_,-1);
            if(GetCapture()==child)ReleaseCapture();
            if(pos>=0&&pos==held)self.choose(pos);
            return 0;
        }
        case WM_LBUTTONDBLCLK:return 0;
        case WM_CAPTURECHANGED:self.pressed_=-1;return 0;
        case WM_NCDESTROY:RemoveWindowSubclass(child,listProc,1);break;
        }
        return DefSubclassProc(child,msg,w,l);
    }
    static LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM w,LPARAM l){
        if(msg==WM_NCCREATE){
            const auto* create=reinterpret_cast<CREATESTRUCT*>(l);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        const auto self=reinterpret_cast<Popup*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(!self)return DefWindowProcW(window,msg,w,l);
        switch(msg){
        case WM_PAINT:{
            PAINTSTRUCT ps{};
            const auto dc=BeginPaint(window,&ps);self->paint(dc);EndPaint(window,&ps);return 0;
        }
        case WM_PRINTCLIENT:self->paint(HDC(w));return 0;
        case WM_ERASEBKGND:return 1;
        case WM_MEASUREITEM:{
            auto& measure=*reinterpret_cast<MEASUREITEMSTRUCT*>(l);
            if(measure.CtlID==listId){measure.itemHeight=UINT(self->bounds_.rowPx);return TRUE;}
            break;
        }
        case WM_DRAWITEM:{
            const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(l);
            if(item.CtlID==listId){self->paintList(item);return TRUE;}
            break;
        }
        case WM_CTLCOLORLISTBOX:{
            const auto dc=HDC(w);
            SetBkColor(dc,workspace_palette::native(ui::surface));SetTextColor(dc,workspace_palette::native(ui::ink));
            return LRESULT(self->listBrush_);
        }
        case WM_COMMAND:
            if(HIWORD(w)==LBN_SELCHANGE&&HWND(l)==self->list_){
                self->aim(int(SendMessageW(self->list_,LB_GETCURSEL,0,0)),false);
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if(LOWORD(w)==WA_INACTIVE&&IsWindowVisible(window)&&!self->closing_)self->close(false);
            return 0;
        case WM_CLOSE:self->close(true);return 0;
        case WM_MOUSEWHEEL:self->wheel(GET_WHEEL_DELTA_WPARAM(w));return 0;
        case WM_LBUTTONDOWN:{
            const POINT pos{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            const int x=self->px(self->bounds_.logicalW);
            const RECT closeButton{x-self->px(45),self->px(16),x-self->px(15),self->px(48)};
            if(PtInRect(&closeButton,pos)){self->close(true);return 0;}
            const auto track=self->scrollTrack(),slider=self->thumb();
            if(PtInRect(&track,pos)&&self->maxTop()){
                if(PtInRect(&slider,pos)){
                    self->dragging_=true;self->dragOffset_=int(pos.y-slider.top);
                    SetCapture(window);self->refresh();
                }else self->scrollTo(self->top()+(pos.y>slider.bottom?1:-1));
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if(self->dragging_)self->dragTo(GET_Y_LPARAM(l));
            return 0;
        case WM_LBUTTONUP:
            if(self->dragging_&&GetCapture()==window)ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            self->dragging_=false;self->refresh();return 0;
        case WM_NCDESTROY:
            self->window_=nullptr;self->list_=nullptr;
            if(self->listBrush_){DeleteObject(self->listBrush_);self->listBrush_=nullptr;}
            return DefWindowProcW(window,msg,w,l);
        }
        return DefWindowProcW(window,msg,w,l);
    }
public:
    Popup()=default;
    Popup(const Popup&)=delete;
    Popup& operator=(const Popup&)=delete;
    ~Popup(){close(false);}
    HWND view()const{return window_;}
    HWND list()const{return list_;}
    int firstVisible()const{return top();}
    const Geometry& layout()const{return bounds_;}
    std::string_view highlighted()const{
        return preview_>=0&&preview_<int(rows_.size())?std::string_view(rows_[size_t(preview_)].id):std::string_view{};
    }
    bool hasImage()const{return bool(image_);}
    void close(bool restore,UINT chosen=0){
        if(!window_||closing_)return;
        closing_=true;
        const auto owner=owner_;
        DestroyWindow(window_);
        image_.reset();sheets_.clear();
        closing_=false;
        if((restore||chosen)&&IsWindow(owner))SendMessageW(owner,dismissed,chosen,0);
    }
    bool open(HWND owner,RECT field,UINT dpi,std::vector<Row> rows,std::string selected,std::wstring selectedName,
              std::filesystem::path folder={},std::wstring project={}){
        close(false);
        if(rows.empty())return false;
        rows_=std::move(rows);selected_=std::move(selected);selectedName_=std::move(selectedName);
        projectFolder_=std::move(folder);project_=std::move(project);owner_=owner;
        preview_=keyboard_=hover_=pressed_=-1;wheelDelta_=0;dragging_=tracking_=false;
        MONITORINFO info{};info.cbSize=sizeof(info);
        if(!GetMonitorInfoW(MonitorFromRect(&field,MONITOR_DEFAULTTONEAREST),&info))return false;
        bounds_=geometry(field,info.rcWork,dpi);
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=proc;cls.style=CS_DROPSHADOW;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpszClassName=className;
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        listBrush_=CreateSolidBrush(workspace_palette::native(ui::surface));
        window_=CreateWindowExW(WS_EX_TOOLWINDOW,className,L"Visual style",WS_POPUP|WS_CLIPCHILDREN,
            bounds_.screen.left,bounds_.screen.top,bounds_.width,bounds_.heightPx,owner,nullptr,instance,this);
        if(!window_){
            if(listBrush_){DeleteObject(listBrush_);listBrush_=nullptr;}
            return false;
        }
        if(const auto rounded=CreateRoundRectRgn(0,0,bounds_.width+1,bounds_.heightPx+1,px(14),px(14));rounded){
            if(!SetWindowRgn(window_,rounded,FALSE))DeleteObject(rounded);
        }
        list_=CreateWindowExW(0,L"LISTBOX",L"Visual style choices",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LBS_NOTIFY|
            LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,px(Geometry::listX),px(Geometry::listY),px(Geometry::listW),
            bounds_.rowPx*shown,window_,HMENU(INT_PTR(listId)),instance,nullptr);
        if(!list_||!SetWindowSubclass(list_,listProc,1,DWORD_PTR(this))){close(false);return false;}
        SendMessageW(list_,LB_SETITEMHEIGHT,0,bounds_.rowPx);
        int current=-1;
        for(size_t n=0;n<rows_.size();++n){
            const auto& row=rows_[n];
            const auto label=(row.number?std::to_wstring(row.number)+L" ":std::wstring{})+row.name;
            if(SendMessageW(list_,LB_ADDSTRING,0,LPARAM(label.c_str()))<0){close(false);return false;}
            if(!row.id.empty()&&row.id==selected_)current=int(n);
        }
        const bool startAtlas=selected_==backend::default_style;
        const int initial=current>=0&&!startAtlas?current:0;
        aim(initial,true);
        ShowWindow(window_,SW_SHOW);
        if(window_){SetFocus(list_);UpdateWindow(window_);}
        return window_!=nullptr;
    }
};
}

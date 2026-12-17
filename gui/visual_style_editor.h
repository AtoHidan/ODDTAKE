#pragma once

// Two native text controls shown only while creating a reusable visual style.
#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>
#include <array>
#include <cmath>

namespace visual_style {
inline constexpr wchar_t example[]=L"Angular low-poly figures, sun-baked colors, hard midday shadows and simple painted textures. No grain or blur.";
class Editor {
    HWND owner{};
    std::array<HWND,2> fields{};
    HFONT font{};
    int height=0;
    bool requestFocus=false;
    IAccPropServices* names{};
    static constexpr UINT_PTR keyId=0x5a31;
    static constexpr GUID accessibleName{0x608d3df8,0x8128,0x4aa7,{0xa4,0x28,0xf5,0x5e,0x49,0x26,0x72,0x91}};
    static LRESULT CALLBACK keys(HWND h,UINT msg,WPARAM key,LPARAM data,UINT_PTR,DWORD_PTR context){
        auto& self=*reinterpret_cast<Editor*>(context);
        if(msg==WM_KEYDOWN){
            if(key==VK_TAB){SetFocus(self.field(h==self.fields[0]?1:0));return 0;}
            if(key==VK_ESCAPE||key==VK_F6){
                PostMessageW(self.owner,WM_KEYDOWN,key,data);return 0;
            }
        }
        if(msg==WM_CHAR&&(key==VK_TAB||key==VK_ESCAPE||key==VK_RETURN))return 0;
        if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,keys,keyId);
        return DefSubclassProc(h,msg,key,data);
    }
public:
    bool create(HWND parent,HINSTANCE instance){
        owner=parent;
        CoCreateInstance(__uuidof(CAccPropServices),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&names));
        for(size_t n=0;n<fields.size();++n){
            fields[n]=CreateWindowExW(0,L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|
                (n?ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL:ES_AUTOHSCROLL),
                0,0,0,0,parent,nullptr,instance,nullptr);
            if(!fields[n]||!SetWindowSubclass(fields[n],keys,keyId,reinterpret_cast<DWORD_PTR>(this)))return false;
            SendMessageW(fields[n],EM_SETLIMITTEXT,n?600:48,0);
            if(names)names->SetHwndPropStr(fields[n],static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,
                                         accessibleName,n?L"Describe the visual style":L"Visual style name");
        }
        return true;
    }
    void release(){
        if(names){
            for(auto h:fields)if(IsWindow(h))
                names->ClearHwndProps(h,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,&accessibleName,1);
            names->Release();names=nullptr;
        }
        if(font){DeleteObject(font);font=nullptr;}
    }
    HWND field(size_t i)const{return fields[i];}
    bool owns(HWND h)const{return h&&(h==fields[0]||h==fields[1]);}
    bool visible()const{return IsWindowVisible(fields[0])!=FALSE;}
    void begin(){
        for(auto h:fields)SetWindowTextW(h,L"");
        requestFocus=true;
    }
    void hide(){
        for(auto h:fields)if(IsWindowVisible(h))ShowWindow(h,SW_HIDE);
    }
    void place(int x,int y,int w,int directionY,int directionH,float scale){
        const int next=std::max(11,int(std::lround(16*scale)));
        if(next!=height){
            const auto prior=font;
            font=CreateFontW(-next,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
            if(font){
                for(auto h:fields)SendMessageW(h,WM_SETFONT,WPARAM(font),FALSE);
                if(prior)DeleteObject(prior);
                height=next;
            }else font=prior;
        }
        for(size_t n=0;n<fields.size();++n){
            const auto h=fields[n];
            RECT r{};GetWindowRect(h,&r);
            POINT at{r.left,r.top};ScreenToClient(owner,&at);
            const int px=int(x*scale),py=int((n?directionY:y)*scale);
            const int pw=int(w*scale),ph=int((n?directionH:24)*scale);
            if(at.x!=px||at.y!=py||r.right-r.left!=pw||r.bottom-r.top!=ph)
                SetWindowPos(h,nullptr,px,py,pw,ph,SWP_NOACTIVATE|SWP_NOZORDER);
            if(!IsWindowVisible(h))ShowWindow(h,SW_SHOWNA);
        }
        if(requestFocus){requestFocus=false;SetFocus(fields[0]);}
    }
};
}

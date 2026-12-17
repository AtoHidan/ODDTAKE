#pragma once

// The provider accepts directions as prose, never TTS tags or a cue ID in
// the transcript. The first 13 entries mirror canonical src/delivery.py cues.
#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>
#include <array>
#include <algorithm>
#include <string>
#include <string_view>
#include "studio_popup.h"

namespace voice::line_presets {
namespace paint=workspace_palette;
struct Preset{std::wstring_view id;const wchar_t* name;std::wstring_view direction;};
inline constexpr std::array canonical{
    Preset{L"neutral",L"Neutral",L""},
    Preset{L"whisper",L"Whisper",L"Actually whisper, quietly and breath-led, keeping every word intelligible."},
    Preset{L"scream",L"Scream",L"Use a real projected shout with clear words, without clipping or changing the speaker."},
    Preset{L"sceptical",L"Skeptical",L"Question the claim with a small change of emphasis; don't exaggerate."},
    Preset{L"scared",L"Scared",L"Let fear briefly affect breath and timing, without caricature."},
    Preset{L"deadpan",L"Deadpan",L"Play it straight and understated; let the line land without a presenter voice."},
    Preset{L"awkward",L"Awkward",L"Sound socially uncomfortable, with a small natural hesitation, not a stutter."},
    Preset{L"nervous",L"Nervous",L"Let mild nerves affect the pacing and breath, while keeping speech clear."},
    Preset{L"annoyed",L"Annoyed",L"Let irritation sharpen the emphasis without turning the line into a yell."},
    Preset{L"relieved",L"Relieved",L"Let the tension drop and the voice ease, like a small breath of relief."},
    Preset{L"excited",L"Excited",L"Sound energized and interested with lively emphasis, not forced loudness."},
    Preset{L"sincere",L"Sincere",L"Speak directly and warmly, without sarcasm or a speech-making cadence."},
    Preset{L"confused",L"Confused",L"Sound genuinely puzzled; let emphasis reveal what doesn't make sense."}
};
inline constexpr std::array extras{
    Preset{L"flirtatious",L"Flirtatious (voiced)",L"Speak with warm, playful teasing and a light smile. Stay clearly voiced; don't whisper."},
    Preset{L"quiet-confidence",L"Quiet confidence",L"Sound calm and certain at conversational volume, without a growl or dramatic pause."},
    Preset{L"urgent",L"Urgent (no shout)",L"Let urgency quicken the delivery slightly while keeping words clear and never shouting."}
};
inline constexpr std::array levels{L"Subtle",L"Natural",L"Strong"};
inline constexpr std::array<std::wstring_view,3> strength{
    L"Keep the intention restrained, without changing the speaking mode.",
    L"Only as expressive as this line calls for.",
    L"Make the intention unmistakable, without distorting the words."
};
inline constexpr int optionCount=int(canonical.size()+extras.size()),natural=1;
struct Choice{int cue=0,intensity=natural;bool operator==(const Choice&)const=default;};
inline const Preset& option(int i){
    i=std::clamp(i,0,optionCount-1);
    return i<int(canonical.size())?canonical[std::size_t(i)]:extras[std::size_t(i)-canonical.size()];
}
inline std::wstring append(std::wstring text,Choice value){
    if(value.cue<=0||value.cue>=optionCount)return text; // Neutral keeps prior bytes exactly.
    text+=L" Line delivery overrides conflicting wording: ";
    text+=option(value.cue).direction;
    text+=L' ';
    text+=strength[std::size_t(std::clamp(value.intensity,0,2))];
    return text;
}

inline constexpr int cueId=816,intensityId=817;
class Controls {
    std::array<HWND,2> combo{};
    HFONT font{};
    IAccPropServices* names{};
    std::array<RECT,2> last{};
    int fontSize{};
    inline static constexpr GUID accessibleName{0x608d3df8,0x8128,0x4aa7,{0xa4,0x28,0xf5,0x5e,0x49,0x26,0x72,0x91}};
    static int index(HWND h,int fallback){
        const auto n=SendMessageW(h,CB_GETCURSEL,0,0);return n==CB_ERR?fallback:int(n);
    }
    void placeAt(std::size_t i,int x,int y,int w,int h,float scale,bool allow){
        auto handle=combo[i];
        const RECT at{int(float(x)*scale),int(float(y)*scale),int(float(w)*scale),int(float(h)*scale)};
        const auto& prior=last[i];
        if(at.left!=prior.left||at.top!=prior.top||at.right!=prior.right||at.bottom!=prior.bottom){
            SetWindowPos(handle,nullptr,at.left,at.top,at.right,at.bottom+int(280*scale),
                         SWP_NOZORDER|SWP_NOACTIVATE);
            SendMessageW(handle,CB_SETITEMHEIGHT,WPARAM(-1),std::max(12L,at.bottom-6));
            SendMessageW(handle,CB_SETITEMHEIGHT,0,std::max(16,int(23*scale)));
            SendMessageW(handle,CB_SETDROPPEDWIDTH,int(float(i?112:183)*scale),0);
            last[i]=at;
        }
        if(bool(IsWindowEnabled(handle))!=allow)EnableWindow(handle,allow);
        if(!IsWindowVisible(handle))ShowWindow(handle,SW_SHOWNA);
    }
    static void rect(HDC dc,RECT r,COLORREF color){
        SetDCBrushColor(dc,color);
        FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void closed(HWND h,HDC dc)const{
        RECT r{};GetClientRect(h,&r);
        const bool active=IsWindowEnabled(h)!=FALSE,focused=GetFocus()==h;
        const auto id=GetDlgCtrlID(h);
        const auto choice=value();
        const auto title=id==cueId?option(choice.cue).name:levels[std::size_t(choice.intensity)];
        rect(dc,r,active?paint::native(paint::field):paint::native(paint::inset));
        SetDCBrushColor(dc,focused?paint::native(paint::focus):paint::native(paint::controlEdge));
        FrameRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        const auto prior=font?SelectObject(dc,font):nullptr;
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,active?paint::native(paint::ink):paint::native(paint::quiet));
        const int arrowW=std::max(15,int(r.bottom)*4/5);
        RECT field{r.left+6,r.top,r.right-arrowW-2,r.bottom};
        DrawTextW(dc,title,-1,&field,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER);
        if(prior)SelectObject(dc,prior);
        const float cx=float(r.right-arrowW/2),cy=float(r.bottom-r.top)/2.f;
        const auto priorPen=SelectObject(dc,GetStockObject(DC_PEN));
        SetDCPenColor(dc,active?paint::native(paint::muted):paint::native(paint::quiet));
        MoveToEx(dc,LONG(cx-3),LONG(cy-1),nullptr);
        LineTo(dc,LONG(cx),LONG(cy+2));
        LineTo(dc,LONG(cx+4),LONG(cy-1));
        SelectObject(dc,priorPen);
    }
    void open(HWND h){
        if(!IsWindowEnabled(h)||GetCapture()==h)return;
        SetFocus(h);
        const bool cue=GetDlgCtrlID(h)==cueId;
        const int chosen=index(h,0);
        std::vector<studio_popup::Item> rows;
        for(int i=0;i<(cue?optionCount:3);++i)
            rows.push_back({UINT(i+1),cue?option(i).name:levels[size_t(i)],true,i==chosen,false});
        RECT anchor{};GetWindowRect(h,&anchor);
        const HWND owner=GetParent(h);
        const auto id=GetDlgCtrlID(h);
        const UINT result=studio_popup::Popup::run(owner,anchor,cue?L"Line delivery":L"Delivery intensity",rows);
        if(!result||!IsWindow(h)||!IsWindowEnabled(h)||int(result-1)==chosen)return;
        SendMessageW(h,CB_SETCURSEL,WPARAM(result-1),0);
        SendMessageW(owner,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),LPARAM(h));
    }
    static LRESULT CALLBACK chrome(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR key,DWORD_PTR data){
        auto& self=*reinterpret_cast<Controls*>(data);
        if(msg==WM_LBUTTONDOWN||(msg==CB_SHOWDROPDOWN&&w)||
           (msg==WM_KEYDOWN&&(w==VK_F4||w==VK_SPACE||w==VK_RETURN))||
           (msg==WM_SYSKEYDOWN&&(w==VK_DOWN||w==VK_UP))){
            if(!(l&(1<<30))||msg==WM_LBUTTONDOWN||msg==CB_SHOWDROPDOWN)self.open(h);
            return TRUE;
        }
        if(msg==WM_PAINT){PAINTSTRUCT paint{};const auto dc=BeginPaint(h,&paint);self.closed(h,dc);EndPaint(h,&paint);return 0;}
        if(msg==WM_PRINTCLIENT){self.closed(h,HDC(w));return 0;}
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,chrome,key);
        const auto result=DefSubclassProc(h,msg,w,l);
        if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS||msg==WM_ENABLE||msg==CB_SETCURSEL)
            InvalidateRect(h,nullptr,FALSE);
        return result;
    }
public:
    bool create(HWND h,HINSTANCE instance){
        CoCreateInstance(__uuidof(CAccPropServices),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&names));
        for(std::size_t i=0;i<combo.size();++i){
            const auto id=i?intensityId:cueId;
            const auto handle=CreateWindowExW(0,L"COMBOBOX",nullptr,
                WS_CHILD|WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_HASSTRINGS|CBS_OWNERDRAWFIXED,
                0,0,20,20,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
            if(!handle||!SetWindowSubclass(handle,chrome,2,reinterpret_cast<DWORD_PTR>(this)))return false;
            combo[i]=handle;
            if(names)names->SetHwndPropStr(handle,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,accessibleName,
                i?L"Line delivery intensity":L"Line delivery preset");
            for(int j=0;j<(i?3:optionCount);++j)
                if(SendMessageW(handle,CB_ADDSTRING,0,LPARAM(i?levels[std::size_t(j)]:option(j).name))<0)return false;
        }
        set({});
        return true;
    }
    const auto& group() const{return combo;}
    HWND pick(int id) const{return combo[id==cueId?0u:1u];}
    static bool id(int n){return n==cueId||n==intensityId;}
    Choice value()const{
        const int c=std::clamp(index(combo[0],0),0,optionCount-1);
        return {c,c?std::clamp(index(combo[1],natural),0,2):natural};
    }
    void set(Choice state){
        const int c=std::clamp(state.cue,0,optionCount-1);
        SendMessageW(combo[0],CB_SETCURSEL,WPARAM(c),0);
        SendMessageW(combo[1],CB_SETCURSEL,WPARAM(c?std::clamp(state.intensity,0,2):natural),0);
    }
    void newPreset(){SendMessageW(combo[1],CB_SETCURSEL,natural,0);}
    void hide(){
        for(auto h:combo)if(h){SendMessageW(h,CB_SHOWDROPDOWN,FALSE,0);ShowWindow(h,SW_HIDE);}
    }
    bool ownsList(HWND h)const{
        for(auto c:combo)if(c){
            COMBOBOXINFO info{};info.cbSize=sizeof(info);
            if(GetComboBoxInfo(c,&info)&&h==info.hwndList)return true;
        }
        return false;
    }
    void place(int cx,int cy,int cw,int ix,int iy,int iw,float scale,bool allow){
        const int px=std::max(11,int(13*scale));
        if(px!=fontSize){
            auto next=CreateFontW(-px,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
            if(next){
                for(auto h:combo)SendMessageW(h,WM_SETFONT,WPARAM(next),FALSE);
                if(font)DeleteObject(font);
                font=next;fontSize=px;last={};
            }
        }
        placeAt(0,cx,cy,cw,29,scale,allow);
        if(value().cue)placeAt(1,ix,iy,iw,24,scale,allow);
        else if(IsWindowVisible(combo[1])){
            SendMessageW(combo[1],CB_SHOWDROPDOWN,FALSE,0);ShowWindow(combo[1],SW_HIDE);
        }
    }
    bool draw(const DRAWITEMSTRUCT& d)const{
        if(d.CtlType!=ODT_COMBOBOX||!id(int(d.CtlID)))return false;
        const bool current=(d.itemState&ODS_COMBOBOXEDIT)!=0;
        const bool selected=(d.itemState&ODS_SELECTED)!=0;
        const bool disabled=(d.itemState&ODS_DISABLED)!=0;
        const auto extra=d.CtlID==cueId&&d.itemID>=canonical.size()&&d.itemID<UINT(optionCount);
        const auto bg=selected?paint::native(paint::selection):paint::native(paint::inset);
        const auto color=disabled?paint::native(paint::quiet):(extra&&!current?paint::native(paint::focus):paint::native(paint::ink));
        rect(d.hDC,d.rcItem,bg);
        const auto resolved=d.itemID==UINT(-1)?(d.CtlID==cueId?0:natural):int(d.itemID);
        const auto title=d.CtlID==cueId?option(resolved).name:levels[std::size_t(std::clamp(resolved,0,2))];
        const auto prior=font?SelectObject(d.hDC,font):nullptr;
        SetBkMode(d.hDC,TRANSPARENT);SetTextColor(d.hDC,color);
        auto r=d.rcItem;r.left+=7;r.right-=4;
        DrawTextW(d.hDC,title,-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER);
        if(prior)SelectObject(d.hDC,prior);
        if(d.itemState&ODS_FOCUS){auto focus=d.rcItem;InflateRect(&focus,-1,-1);DrawFocusRect(d.hDC,&focus);}
        return true;
    }
    void release(){
        if(names){
            for(auto h:combo)if(IsWindow(h))
                names->ClearHwndProps(h,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,&accessibleName,1);
            names->Release();names=nullptr;
        }
        if(font){DeleteObject(font);font=nullptr;}
    }
};
}

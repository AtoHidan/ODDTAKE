#pragma once

// Native Voice Designer controls. Values are delivery directions for the
// existing prose-only provider, not pitch, gain, or time-stretch settings.
#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include "workspace_palette.h"

namespace voice::delivery {
namespace theme=workspace_palette;
inline constexpr int minimum=-2, maximum=2;
using Values=std::array<int,4>;
struct Direction {const wchar_t* name; const wchar_t* instruction;};
struct Axis {const wchar_t* name; std::array<Direction,5> steps;};
inline constexpr std::array<Axis,4> axes{{
    {L"Softness", {{{L"Very direct",L"Sound distinctly direct, not louder."},
                   {L"More direct",L"Sound a little more direct."}, {L"Neutral",L""},
                   {L"Softer",L"Speak with a gentler touch, without whispering."},
                   {L"Very soft",L"Speak gently with soft vocal edges, but stay clearly voiced."}}}},
    {L"Vocal depth", {{{L"Very bright",L"Use distinctly light, bright resonance."},
                      {L"Brighter",L"Use slightly brighter resonance."}, {L"Neutral",L""},
                      {L"Deeper",L"Use a little more chest resonance."},
                      {L"Very deep",L"Use rich, deep resonance without forcing the register."}}}},
    {L"Pace", {{{L"Unhurried",L"Speak with an unhurried conversational cadence; don't drag syllables."},
               {L"A little slower",L"Take the words slightly more slowly."}, {L"Neutral",L""},
               {L"A little quicker",L"Move through the words a little more quickly."},
               {L"Brisk",L"Speak briskly, keeping the words distinct."}}}},
    {L"Steadiness", {{{L"More expressive",L"Let natural inflection move freely without adding a tremble."},
                    {L"Looser",L"Allow a little more natural variation in inflection."}, {L"Neutral",L""},
                    {L"Steadier",L"Keep the voicing a little steadier, with natural inflection."},
                    {L"Grounded",L"Keep the tone steady and composed, without tremble or a flat delivery."}}}}
}};
inline const Direction& direction(size_t axis,int position){
    return axes[axis].steps[size_t(std::clamp(position,minimum,maximum)-minimum)];
}
inline std::wstring description(std::wstring_view base,const Values& positions){
    if(positions==Values{})return std::wstring(base);
    // Keep the user's description intact. An adjustment overrides only the
    // corresponding default direction, without sending controls as spoken text.
    std::wstring composed(base);
    if(!base.empty())composed+=L" ";
    composed+=L"For this audition:";
    for(size_t axis=0;axis<axes.size();++axis)if(positions[axis]){
        composed+=L' ';
        composed+=direction(axis,positions[axis]).instruction;
    }
    return composed;
}

class Controls {
    std::array<HWND,axes.size()> tracks{};
    std::array<HWND,3> fields{};
    std::array<HWND,9> adjuncts{};
    std::array<HWND,2> presets{};
    HWND owner{};
    IAccPropServices* names{};
    bool visible{};
    inline static constexpr UINT_PTR keySubclass=1;
    // PROPID_ACC_NAME from the Windows SDK's oleacc.h. Use an inline value
    // because this annotation property is not exported by the import library.
    inline static constexpr GUID accessibleName{0x608d3df8,0x8128,0x4aa7,{0xa4,0x28,0xf5,0x5e,0x49,0x26,0x72,0x91}};

    static LRESULT CALLBACK keys(HWND h,UINT msg,WPARAM key,LPARAM data,UINT_PTR,DWORD_PTR context){
        auto& self=*reinterpret_cast<Controls*>(context);
        if(msg==WM_CHAR&&self.visible&&(key==VK_TAB||key==VK_ESCAPE))return 0;
        if(msg==WM_KEYDOWN&&self.visible){
            if(key==VK_F6){PostMessageW(self.owner,WM_KEYDOWN,key,data);return 0;}
            if(key==VK_TAB){
                std::array<HWND,3+axes.size()+9+2> order{};
                order[0]=self.fields[0];order[1]=self.fields[2];order[2]=self.presets[0];
                order[3]=self.presets[1];order[4]=self.fields[1];
                std::copy(self.tracks.begin(),self.tracks.end(),order.begin()+5);
                std::copy(self.adjuncts.begin(),self.adjuncts.end(),order.begin()+5+self.tracks.size());
                const int start=int(std::find(order.begin(),order.end(),h)-order.begin());
                if(start<int(order.size())){
                    const int step=GetKeyState(VK_SHIFT)<0?-1:1;
                    const int count=int(order.size());
                    for(int i=1;i<count;++i){
                        const auto next=order[size_t((start+i*step+count)%count)];
                        if(IsWindowVisible(next)&&IsWindowEnabled(next)){
                            SetFocus(next);return 0;
                        }
                    }
                }
            }else if(key==VK_ESCAPE){
                if(std::find(self.presets.begin(),self.presets.end(),h)!=self.presets.end()&&
                   SendMessageW(h,CB_GETDROPPEDSTATE,0,0))return DefSubclassProc(h,msg,key,data);
                PostMessageW(self.owner,WM_KEYDOWN,key,data);return 0;
            }
        }
        if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS)InvalidateRect(h,nullptr,FALSE);
        if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,keys,keySubclass);
        return DefSubclassProc(h,msg,key,data);
    }
    static void fill(HDC dc,RECT area,COLORREF color){
        SetDCBrushColor(dc,color);
        FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
public:
    bool create(HWND parent,HINSTANCE instance,const std::array<HWND,3>& editors){
        owner=parent;fields=editors;
        const INITCOMMONCONTROLSEX init{sizeof(init),ICC_BAR_CLASSES};
        if(!InitCommonControlsEx(&init))return false;
        // The labels are painted separately; name actual controls for Windows
        // accessibility instead of relying on the order of native siblings.
        CoCreateInstance(__uuidof(CAccPropServices),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&names));
        for(size_t i=0;i<axes.size();++i){
            auto& track=tracks[i];
            track=CreateWindowExW(0,TRACKBAR_CLASSW,axes[i].name,WS_CHILD|WS_TABSTOP|TBS_HORZ|TBS_NOTICKS,
                                  0,0,0,0,parent,nullptr,instance,nullptr);
            if(!track||!SetWindowSubclass(track,keys,keySubclass,reinterpret_cast<DWORD_PTR>(this)))return false;
            if(names)names->SetHwndPropStr(track,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,accessibleName,axes[i].name);
            SendMessageW(track,TBM_SETRANGEMIN,FALSE,minimum);
            SendMessageW(track,TBM_SETRANGEMAX,FALSE,maximum);
            SendMessageW(track,TBM_SETPAGESIZE,0,1);
        }
        for(const auto edit:fields)if(!SetWindowSubclass(edit,keys,keySubclass,reinterpret_cast<DWORD_PTR>(this)))return false;
        return true;
    }
    bool attach(const std::array<HWND,9>& next){
        // Sidebar EQ navigation starts with the low-cut on/off control, then
        // its frequency track and the remaining controls in visual row order.
        std::rotate_copy(next.begin(),next.end()-1,next.end(),adjuncts.begin());
        for(auto h:adjuncts)if(!h||!SetWindowSubclass(h,keys,keySubclass,reinterpret_cast<DWORD_PTR>(this)))return false;
        return true;
    }
    bool attachPresets(const std::array<HWND,2>& next){
        presets=next;
        for(auto h:presets)if(!h||!SetWindowSubclass(h,keys,keySubclass,reinterpret_cast<DWORD_PTR>(this)))return false;
        return true;
    }
    void release(){
        if(!names)return;
        for(const auto track:tracks)if(IsWindow(track))
            names->ClearHwndProps(track,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,&accessibleName,1);
        names->Release();names=nullptr;
    }
    HWND track(size_t index)const{return tracks[index];}
    bool owns(HWND child)const{return child&&std::find(tracks.begin(),tracks.end(),child)!=tracks.end();}
    Values values()const{
        Values current{};
        for(size_t i=0;i<axes.size();++i) if(tracks[i])
            current[i]=int(SendMessageW(tracks[i],TBM_GETPOS,0,0));
        return current;
    }
    void reset(){for(const auto track:tracks)SendMessageW(track,TBM_SETPOS,TRUE,0);}
    void hide(){visible=false;for(const auto track:tracks)ShowWindow(track,SW_HIDE);}
    void place(int x,int y,int width,float scale,bool enabled){
        visible=true;
        const int column=width/int(axes.size());
        for(size_t i=0;i<axes.size();++i){
            const auto track=tracks[i];
            const int left=int(float(x+int(i)*column)*scale),top=int(float(y)*scale);
            const int w=int(float(column-28)*scale),h=int(22*scale);
            RECT current{};GetWindowRect(track,&current);
            POINT at{current.left,current.top};ScreenToClient(owner,&at);
            if(at.x!=left||at.y!=top||current.right-current.left!=w||current.bottom-current.top!=h)
                SetWindowPos(track,nullptr,left,top,w,h,SWP_NOACTIVATE|SWP_NOZORDER);
            if(bool(IsWindowEnabled(track))!=enabled)EnableWindow(track,enabled);
            if(!IsWindowVisible(track))ShowWindow(track,SW_SHOWNA);
        }
    }
    LRESULT paint(const NMCUSTOMDRAW& item)const{
        if(item.dwDrawStage!=CDDS_PREPAINT)return CDRF_DODEFAULT;
        const auto track=item.hdr.hwndFrom;
        RECT client{},channel{},thumb{};
        GetClientRect(track,&client);
        SendMessageW(track,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channel));
        SendMessageW(track,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
        fill(item.hdc,client,theme::native(theme::panel));
        const int left=channel.left,right=channel.right;
        const int center=(left+right)/2, horizontal=(thumb.left+thumb.right)/2;
        const int y=(thumb.top+thumb.bottom)/2;
        const bool enabled=IsWindowEnabled(track)!=FALSE;
        const bool neutral=SendMessageW(track,TBM_GETPOS,0,0)==0;
        const auto accent=enabled?theme::native(theme::primary):theme::native(theme::edgeHot);
        fill(item.hdc,{left,y-1,right,y+2},enabled?theme::native(theme::track):theme::native(theme::edge));
        if(!neutral)fill(item.hdc,{std::min(center,horizontal),y-1,std::max(center,horizontal),y+2},accent);
        fill(item.hdc,{center,y-4,center+1,y+5},theme::native(theme::selectedEdge));
        const auto oldPen=SelectObject(item.hdc,GetStockObject(NULL_PEN));
        const auto oldBrush=SelectObject(item.hdc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(item.hdc,neutral?(enabled?theme::native(theme::ink):theme::native(theme::edgeHot)):accent);
        Ellipse(item.hdc,horizontal-5,y-5,horizontal+6,y+6);
        SelectObject(item.hdc,oldBrush);SelectObject(item.hdc,oldPen);
        if(GetFocus()==track){
            auto focus=client;InflateRect(&focus,-1,-1);DrawFocusRect(item.hdc,&focus);
        }
        return CDRF_SKIPDEFAULT;
    }
};
}

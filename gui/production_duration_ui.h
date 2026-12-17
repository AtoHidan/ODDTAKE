#pragma once

// Target length is planning intent. This module has no writer, trim, padding,
// render, save or audio API.
#include "../native/scene-preparation/production_duration.h"
#include <commctrl.h>

namespace production_duration_ui {
namespace native=oddtake::scene_preparation;
namespace budget=native::duration;
namespace a=oddtake::assets::detail;
namespace fs=std::filesystem;
using Time=native::U64;
using Target=std::optional<budget::Planned>;
struct Timing {Time frames=0,fps=0;};
struct Preset{Time seconds;const wchar_t* text;};
inline constexpr std::array presets{
    Preset{0,L"Use worksheet length"},Preset{3,L"3 seconds"},Preset{15,L"15 seconds"},
    Preset{30,L"30 seconds"},Preset{60,L"1 minute"},Preset{300,L"5 minutes"}
};
inline constexpr UINT first=1, custom=60;
inline std::wstring time(Time seconds){
    if(seconds<60)return std::to_wstring(seconds)+L" sec";
    if(seconds%60==0)return std::to_wstring(seconds/60)+L" min";
    return std::to_wstring(seconds/60)+L":"+(seconds%60<10?L"0":L"")+std::to_wstring(seconds%60);
}
inline std::wstring title(const Target& target,bool detached=false){
    return target?time(target->seconds):(detached?L"No target":L"Worksheet");
}
inline bool apply(UINT command,Target& target){
    if(command<first||std::size_t(command-first)>=presets.size())return false;
    const auto seconds=presets[command-first].seconds;
    target=seconds?Target(budget::plan(seconds)):std::nullopt;
    return true;
}
inline HMENU menu(const Target& target,bool detached=false){
    const auto popup=CreatePopupMenu();
    if(!popup)return nullptr;
    auto fail=[&]()->HMENU{DestroyMenu(popup);return nullptr;};
    bool stock=false;
    for(std::size_t i=0;i<presets.size();++i){
        const auto& item=presets[i];
        const bool current=item.seconds==(target?target->seconds:0);
        stock|=current;
        if(!AppendMenuW(popup,MF_STRING|(current?MF_CHECKED:0),first+i,detached&&!item.seconds?L"No target":item.text))return fail();
    }
    if(!AppendMenuW(popup,MF_SEPARATOR,0,nullptr)||
       !AppendMenuW(popup,MF_STRING|(!stock?MF_CHECKED:0),custom,L"Custom length…"))return fail();
    return popup;
}
inline Timing authored(const fs::path& directory,const std::wstring& projectId,const std::string& worksheet){
    const a::Project project(directory);
    if(project.id!=projectId)a::fail("The worksheet no longer belongs to the active project");
    const auto folder=project.root/L"assets";
    const auto pinned=a::pin_directory(folder);
    const auto rows=a::records(project,folder/L"catalog.json",false);
    const auto& row=native::select(rows,{},&worksheet,L".json");
    const auto file=native::read_selected(project,row,256*1024);
    const auto doc=native::worksheet_json(file);
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-worksheet"||doc.GetNamedNumber(L"version",0)!=1)
        a::fail("Choose a production worksheet to inspect its authored duration");
    native::Prepared checked;
    native::parse_format(doc,checked);
    return {checked.frames,checked.fps};
}
inline std::wstring actual(Timing locked){
    wchar_t result[70]{};
    swprintf_s(result,L"%.3f s  (%llu frames at %llu fps)",double(locked.frames)/double(locked.fps),
               static_cast<unsigned long long>(locked.frames),static_cast<unsigned long long>(locked.fps));
    return result;
}
inline std::wstring budgetNote(const budget::Planned& target){
    if(target.needs_scene_boundaries)
        return L"New plans need at least "+std::to_wstring(target.minimum_prepared_scenes)+
               L" authored scenes; not a single take.";
    if(target.scope==budget::Scope::single_scene)
        return L"A new plan needs at least "+std::to_wstring(target.minimum_native_takes)+L" native takes.";
    return L"Planning target for a new scene, not render readiness.";
}
inline std::wstring worksheetNote(const Target& target,const std::optional<Timing>& locked){
    if(!locked)return target?budgetNote(*target):L"The source worksheet keeps its authored timing.";
    const auto authoredText=L"Worksheet: "+actual(*locked)+L".";
    if(!target)return authoredText;
    const auto check=budget::compare(target->seconds,locked->frames,locked->fps);
    return authoredText+(check.matches?L" Matches target.":L" Differs from target; timing stays unchanged.");
}

class Editor {
    HWND owner{},field_{};
    HFONT font{};
    int height=0;
    int confirm=0,cancel=0;
    bool requestFocus=false;
    static constexpr UINT_PTR keyId=0x5a34;
    static LRESULT CALLBACK keys(HWND h,UINT msg,WPARAM key,LPARAM data,UINT_PTR,DWORD_PTR context){
        auto& self=*reinterpret_cast<Editor*>(context);
        if(msg==WM_KEYDOWN){
            if(key==VK_RETURN||key==VK_ESCAPE){
                PostMessageW(self.owner,WM_COMMAND,MAKEWPARAM(key==VK_RETURN?self.confirm:self.cancel,0),LPARAM(h));
                return 0;
            }
            if(key==VK_F6){PostMessageW(self.owner,WM_KEYDOWN,key,data);return 0;}
        }
        if(msg==WM_CHAR&&(key==VK_RETURN||key==VK_ESCAPE||key==VK_TAB))return 0;
        if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,keys,keyId);
        return DefSubclassProc(h,msg,key,data);
    }
public:
    bool create(HWND h,HINSTANCE instance,int applyAction,int cancelAction){
        owner=h;confirm=applyAction;cancel=cancelAction;
        field_=CreateWindowExW(0,L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,owner,nullptr,instance,nullptr);
        if(!field_||!SetWindowSubclass(field_,keys,keyId,reinterpret_cast<DWORD_PTR>(this)))return false;
        SendMessageW(field_,EM_SETLIMITTEXT,19,0);
        SendMessageW(field_,EM_SETCUEBANNER,TRUE,LPARAM(L"e.g. 2:30"));
        return true;
    }
    HWND field()const{return field_;}
    void begin(const Target& target){
        SetWindowTextW(field_,target?std::to_wstring(target->seconds).c_str():L"");
        requestFocus=true;
    }
    void hide(){if(IsWindowVisible(field_))ShowWindow(field_,SW_HIDE);}
    void release(){if(font){DeleteObject(font);font=nullptr;}}
    void place(int x,int y,int w,float scale){
        const int next=std::max(11,int(std::lround(16*scale)));
        if(next!=height){
            const auto prior=font;
            font=CreateFontW(-next,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
            if(font){SendMessageW(field_,WM_SETFONT,WPARAM(font),FALSE);if(prior)DeleteObject(prior);height=next;}
            else font=prior;
        }
        RECT r{};GetWindowRect(field_,&r);
        POINT at{r.left,r.top};ScreenToClient(owner,&at);
        const int xx=int(x*scale),yy=int(y*scale),ww=int(w*scale),hh=int(23*scale);
        if(at.x!=xx||at.y!=yy||r.right-r.left!=ww||r.bottom-r.top!=hh)
            SetWindowPos(field_,nullptr,xx,yy,ww,hh,SWP_NOACTIVATE|SWP_NOZORDER);
        if(!IsWindowVisible(field_))ShowWindow(field_,SW_SHOWNA);
        if(requestFocus){requestFocus=false;SetFocus(field_);SendMessageW(field_,EM_SETSEL,0,-1);}
    }
};
}

#pragma once
#include "dialogue_script.h"
#include "workspace_palette.h"
#include <dwmapi.h>

namespace rough_draft_feedback {
using std::wstring;

inline wstring title(wstring supplied,const wchar_t* fallback=L"Latest generated draft"){
    if(!dialogue_script::plain_view_text(supplied,240)||
       !dialogue_brief::measure(dialogue_brief::normalize(supplied)).valid||
       supplied.find_first_of(L"\u202a\u202b\u202c\u202d\u202e\u2066\u2067\u2068\u2069")!=wstring::npos)
        return fallback;
    for(auto& c:supplied)if(dialogue_brief::spaces.find(c)!=std::wstring_view::npos)c=L' ';
    supplied=dialogue_script::strip(supplied);
    return supplied.empty()?wstring(fallback):supplied;
}
inline wstring crlf(std::wstring_view text){
    wstring out;
    out.reserve(text.size());
    for(size_t n=0;n<text.size();++n){
        if(text[n]==L'\r'||text[n]==L'\n'){
            if(text[n]==L'\r'&&n+1<text.size()&&text[n+1]==L'\n')++n;
            out+=L"\r\n";
        }else out+=text[n];
    }
    return out;
}
struct Feedback {
    wstring title;
    wstring notes;
    wstring text(std::wstring_view original,bool matches)const{
        auto out=L"Draft: "+title+L"\r\nThis feedback is for this draft, not your staged script.\r\n\r\n";
        out+=notes;
        if(!matches)out+=L"\r\n\r\nOriginal dialogue (your current edits are unchanged)\r\n"+wstring(original);
        return crlf(out);
    }
};
inline Feedback fromWriter(const dialogue_script::Result& result){
    Feedback feedback{title(result.title)};
    const auto body=dialogue_script::strip(result.body);
    feedback.notes=L"Writer feedback (whole draft unless a line is named)\r\n";
    feedback.notes+=body.empty()?L"No specific reason was provided by the writer.":body;
    if(result.data&&result.data.HasKey(L"shots")){
        const auto shots=result.data.TryLookup(L"shots");
        using winrt::Windows::Data::Json::JsonValueType;
        if(shots&&shots.ValueType()==JsonValueType::Array){
            const auto rows=shots.GetArray();
            for(unsigned i=0;i<rows.Size();++i){
                const auto shot=rows.GetObjectAt(i);
                const auto framing=shot.TryLookup(L"framing"),action=shot.TryLookup(L"action");
                if(!framing||framing.ValueType()!=JsonValueType::String||framing.GetString()!=L"final_action"||
                   !action||action.ValueType()!=JsonValueType::String)continue;
                const auto ending=dialogue_script::strip(action.GetString());
                if(dialogue_script::plain_view_text(ending,4000)&&!ending.empty())
                    feedback.notes+=L"\r\n\r\nEnding in this draft\r\n"+ending;
            }
        }
    }
    return feedback;
}
inline Feedback fromAuto(std::wstring_view warning){
    return {L"Draft from Auto Produce",L"Draft feedback\r\n"+wstring(warning)};
}

namespace dialog {
// Use real Win32 controls for scrolling, text selection, and a standard Tab order.
// No resource file or new executable gets loaded.
constexpr int detailsId=1690,labelId=1691;
struct State {
    const wstring& message;
    bool openDraft;
    const wchar_t* caption=L"Draft feedback";
    const wchar_t* prompt=L"Feedback for this draft";
    const wchar_t* accept=L"&Open draft";
    const wchar_t* cancel=L"&Close";
    bool editable=false;
    wstring replacement;
    HWND details{},label{},open{},close{};
    HBRUSH bg{},field{};
    HFONT font{};
    int px(int n,HWND win)const{return MulDiv(n,int(GetDpiForWindow(win)),96);}
    void layout(HWND win)const{
        RECT r{};GetClientRect(win,&r);
        const int edge=px(16,win),buttonH=px(30,win),buttonW=px(106,win);
        const int closeX=r.right-edge-buttonW,rowY=r.bottom-edge-buttonH,editY=edge+px(25,win);
        MoveWindow(label,edge,edge,r.right-2*edge,px(22,win),TRUE);
        MoveWindow(details,edge,editY,r.right-2*edge,std::max(1,rowY-editY-edge),TRUE);
        if(open)MoveWindow(open,closeX-buttonW-px(8,win),rowY,buttonW,buttonH,TRUE);
        MoveWindow(close,closeX,rowY,buttonW,buttonH,TRUE);
    }
    ~State(){
        if(font)DeleteObject(font);
        if(field)DeleteObject(field);
        if(bg)DeleteObject(bg);
    }
};
inline INT_PTR CALLBACK procedure(HWND win,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_INITDIALOG){
        auto& state=*reinterpret_cast<State*>(l);
        SetWindowLongPtrW(win,DWLP_USER,l);
        SetWindowTextW(win,state.caption);
        BOOL dark=TRUE;DwmSetWindowAttribute(win,20,&dark,sizeof dark);
        state.bg=CreateSolidBrush(workspace_palette::native(workspace_palette::inset));
        state.field=CreateSolidBrush(workspace_palette::native(workspace_palette::field));
        state.font=CreateFontW(-state.px(16,win),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                               0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        const auto module=GetModuleHandleW(nullptr);
        const auto control=[&](DWORD ex,const wchar_t* cls,const wchar_t* label,DWORD style,int id){
            return CreateWindowExW(ex,cls,label,WS_CHILD|WS_VISIBLE|style,0,0,0,0,win,
                                   reinterpret_cast<HMENU>(INT_PTR(id)),module,nullptr);
        };
        state.label=control(0,L"STATIC",state.prompt,0,labelId);
        state.details=control(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_TABSTOP|WS_VSCROLL|
                              ES_MULTILINE|ES_AUTOVSCROLL|ES_NOHIDESEL|(state.editable?ES_WANTRETURN:ES_READONLY),detailsId);
        if(state.openDraft)state.open=control(0,L"BUTTON",state.accept,WS_TABSTOP|BS_PUSHBUTTON,IDOK);
        state.close=control(0,L"BUTTON",state.cancel,WS_TABSTOP|BS_DEFPUSHBUTTON,IDCANCEL);
        if(!state.label||!state.details||!state.close||(state.openDraft&&!state.open)){
            EndDialog(win,0);return TRUE;
        }
        for(const auto item:{state.label,state.details,state.open,state.close})
            if(item)SendMessageW(item,WM_SETFONT,WPARAM(state.font?state.font:GetStockObject(DEFAULT_GUI_FONT)),FALSE);
        MONITORINFO monitor{sizeof monitor};
        RECT now{};GetWindowRect(win,&now);
        if(GetMonitorInfoW(MonitorFromWindow(win,MONITOR_DEFAULTTONEAREST),&monitor)){
            const auto& work=monitor.rcWork;
            const int ww=std::min(now.right-now.left,work.right-work.left-16);
            const int hh=std::min(now.bottom-now.top,work.bottom-work.top-16);
            const auto x=std::clamp(now.left,work.left+8,work.right-8-ww);
            const auto y=std::clamp(now.top,work.top+8,work.bottom-8-hh);
            SetWindowPos(win,nullptr,x,y,ww,hh,SWP_NOZORDER|SWP_NOACTIVATE);
        }
        state.layout(win);
        SendMessageW(state.details,EM_SETLIMITTEXT,0,0);
        SetWindowTextW(state.details,state.message.c_str());
        SendMessageW(state.details,EM_SETSEL,0,state.editable?-1:0);
        SendMessageW(win,DM_SETDEFID,IDCANCEL,0);
        SetFocus(state.details);
        return FALSE;
    }
    const auto state=reinterpret_cast<State*>(GetWindowLongPtrW(win,DWLP_USER));
    if(!state)return FALSE;
    switch(msg){
    case WM_CTLCOLORDLG:return reinterpret_cast<INT_PTR>(state->bg);
    case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:{
        const bool edit=HWND(l)==state->details;
        SetTextColor(HDC(w),workspace_palette::native(workspace_palette::ink));
        SetBkColor(HDC(w),workspace_palette::native(edit?workspace_palette::field:workspace_palette::inset));
        return reinterpret_cast<INT_PTR>(edit?state->field:state->bg);
    }
    case WM_SIZE:if(state->details)state->layout(win);return TRUE;
    case WM_GETMINMAXINFO:{
        auto mm=reinterpret_cast<MINMAXINFO*>(l);
        mm->ptMinTrackSize={state->px(300,win),state->px(220,win)};return TRUE;
    }
    case WM_COMMAND:
        if(LOWORD(w)==IDCANCEL||LOWORD(w)==IDOK){
            if(LOWORD(w)==IDOK&&state->editable){
                const int size=GetWindowTextLengthW(state->details);
                wstring value(size>0&&size<=500?size_t(size)+1:1,L'\0');
                value.resize(GetWindowTextW(state->details,value.data(),int(value.size())));
                if(value.empty()||!dialogue_brief::measure(value).valid||
                   value.find_first_of(L"\r\n\t\u0085\u2028\u2029")!=wstring::npos||
                   dialogue_brief::trimmed(value).empty()){
                    SetWindowTextW(state->label,L"Enter one line of dialogue (1–500 characters).");
                    SetFocus(state->details);return TRUE;
                }
                state->replacement=std::move(value);
            }
            EndDialog(win,LOWORD(w)==IDOK&&state->openDraft?IDOK:IDCANCEL);return TRUE;
        }break;
    case WM_CLOSE:EndDialog(win,IDCANCEL);return TRUE;
    }
    return FALSE;
}
inline INT_PTR show(HWND owner,State& state){
    struct alignas(DWORD) Template { DLGTEMPLATE wnd; WORD menu,cls,caption; };
    static_assert(offsetof(Template,menu)==sizeof(DLGTEMPLATE));
    Template layout{};
    layout.wnd.style=WS_POPUP|WS_VISIBLE|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|DS_MODALFRAME|DS_CENTER;
    layout.wnd.cx=345;layout.wnd.cy=220;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.wnd,owner,procedure,
                                   reinterpret_cast<LPARAM>(&state));
}
}
inline bool view(HWND owner,const wstring& message,bool openDraft){
    dialog::State state{message,openDraft};
    const auto result=dialog::show(owner,state);
    if(result==-1)MessageBoxW(owner,message.c_str(),state.caption,MB_OK|MB_ICONINFORMATION);
    return result==IDOK;
}
inline std::optional<wstring> editLine(HWND owner,const wstring& initial,const wstring& caption){
    dialog::State state{initial,true,caption.c_str(),L"Spoken words only",L"&Save line",L"&Cancel",true};
    if(dialog::show(owner,state)!=IDOK)return {};
    return state.replacement;
}
inline bool compareLine(HWND owner,const wstring& message,const wstring& caption){
    dialog::State state{message,true,caption.c_str(),L"Compare the original and the suggested line",L"&Use rewrite",L"&Keep original"};
    const auto result=dialog::show(owner,state);
    if(result==-1)MessageBoxW(owner,message.c_str(),state.caption,MB_OK|MB_ICONINFORMATION);
    return result==IDOK;
}
}

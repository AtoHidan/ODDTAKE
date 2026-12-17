#pragma once
#include "production_review.h"
#include "production_auto.h"
#include "workspace_palette.h"

namespace script_voice {
using namespace winrt::Windows::Data::Json;
namespace a=oddtake::assets::detail;
namespace n=oddtake::scene_preparation;
using n::draft::VoiceCue;
using n::draft::VoiceCues;
using std::wstring;
using std::to_wstring;

// Text estimates and frame numbers never enter the speech clock.
inline wstring seconds(int ms){
    auto fraction=to_wstring(ms%1000+1000).substr(1);
    while(fraction.size()>1&&fraction.back()==L'0')fraction.pop_back();
    return to_wstring(ms/1000)+L"."+fraction;
}
inline bool parse(std::wstring_view text,std::optional<int>& result){
    text=dialogue_brief::trimmed(text);
    result.reset();
    if(text.empty())return true; // Automatic
    int seconds=0,fraction=0,place=100;
    bool decimal=false,digit=false;
    for(const auto ch:text){
        if(!decimal&&(ch==L'.'||ch==L',')){decimal=true;continue;}
        if(ch<L'0'||ch>L'9')return false;
        digit=true;
        if(!decimal){
            seconds=seconds*10+int(ch-L'0');
            if(seconds>=86400)return false;
        }else{
            if(!place)return false;
            fraction+=place*int(ch-L'0');place/=10;
        }
    }
    if(!digit||(decimal&&place==100))return false;
    result=seconds*1000+fraction;
    return true;
}
inline void attach(JsonObject doc,const VoiceCues& edits){
    if(doc.HasKey(L"voice_cues"))doc.Remove(L"voice_cues");
    if(edits.empty())return;
    const auto turns=doc.GetNamedArray(L"turns");
    if(turns.Size()!=edits.size())a::fail("Voice times no longer match this script. Check the dialogue lines.");
    JsonArray rows;
    for(unsigned i=0;i<turns.Size();++i){
        JsonObject row;
        n::set_number(row,L"turn_index",i+1);
        row.SetNamedValue(L"speaker_id",turns.GetObjectAt(i).GetNamedValue(L"speaker_id"));
        row.SetNamedValue(L"start_ms",edits[i].start_ms?JsonValue::CreateNumberValue(*edits[i].start_ms):JsonValue::CreateNullValue());
        if(!edits[i].coverage.empty())a::json_string(row,L"coverage",edits[i].coverage);
        rows.Append(row);
    }
    JsonObject plan;
    n::set_number(plan,L"version",1);
    plan.SetNamedValue(L"turns",rows);
    doc.SetNamedValue(L"voice_cues",plan);
}
// Reopen only an intact, project-owned stage. Reconstruct the writer's
// checked anchors from the pinned file, not from stale editor estimates.
inline dialogue_script::Result reopen(const production_review::Draft& source){
    const auto pin=a::pin_chain(source.directory);
    const auto metadata=a::read_file(source.directory/L"draft.json",true);
    if(a::digest(metadata,a::length(metadata))!=source.metadataHash)a::fail("The staged script changed. Reopen this project.");
    const auto saved=n::film::checked_json(metadata,1024*1024,"Invalid saved stage.");
    const auto notes=a::read_file(source.directory/L"visual-notes.json",true);
    if(a::length(notes)>1024*1024||a::digest(notes,a::length(notes))!=winrt::to_string(saved.GetNamedString(L"initial_visual_notes_sha256")))
        a::fail("The staged visual notes changed. Reopen this project.");
    const auto anchors=n::film::checked_json(notes,1024*1024,"Invalid saved shot notes.").GetNamedArray(L"anchors");
    const auto bindings=saved.GetNamedArray(L"initial_turn_bindings");
    if(bindings.Size()!=source.lines.size())a::fail("The staged line count changed.");
    JsonObject result;
    n::set_number(result,L"version",2);
    a::json_string(result,L"status",L"draft");
    result.SetNamedValue(L"approved",JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"issues",JsonArray{});
    result.SetNamedValue(L"shots",anchors);
    for(auto key:{L"project_id",L"cast",L"title",L"requested_seconds",L"estimated_seconds",L"estimated_timing",L"scene_brief"})
        if(saved.HasKey(key))result.SetNamedValue(key,saved.GetNamedValue(key));
    JsonArray turns;
    for(unsigned i=0;i<bindings.Size();++i){
        const auto& line=source.lines[i];
        const auto pos=line.find(L": ");
        if(pos==wstring::npos)a::fail("Cannot read the staged speaker.");
        JsonObject turn;
        a::json_string(turn,L"speaker",line.substr(0,pos));
        a::json_string(turn,L"say",line.substr(pos+2));
        turn.SetNamedValue(L"speaker_id",bindings.GetObjectAt(i).GetNamedValue(L"speaker_id"));
        turns.Append(turn);
    }
    result.SetNamedValue(L"turns",turns);
    return {dialogue_script::Status::draft,source.title,L"",result};
}

struct Recorded { int startMs{},durationMs{}; };
// All numbers here describe the last confirmed recording. Never let a
// different speaker, stale index or previous script supply a time estimate.
inline std::optional<Recorded> measured(const production_auto::retake::Index& review,size_t index){
    if(!review.editable()||index>=review.lines.size())return {};
    const auto pin=a::pin_chain(review.base);
    const auto receipt=a::read_file(review.base/L"retake-index.json",true);
    if(a::length(receipt)>1024*1024||a::digest(receipt,a::length(receipt))!=review.hash)return {};
    const auto shots=a::json(receipt,1024*1024,"Cannot verify this take's timing.").GetNamedArray(L"shots");
    for(const auto& item:shots){
        const auto shot=item.GetObject();
        if(shot.GetNamedNumber(L"line_number",0)!=double(index+1)||!shot.HasKey(L"cue"))continue;
        const auto actor=shot.GetNamedString(L"actor_id",L"");
        if(std::none_of(review.editorCast.begin(),review.editorCast.end(),[&](const auto& member){
            return a::equal(member.first,actor)&&member.second==review.lineSpeakers[index];
        }))return {};
        const auto cue=shot.GetNamedObject(L"cue");
        const auto start=cue.GetNamedNumber(L"start_sample"),count=cue.GetNamedNumber(L"sample_count");
        if(cue.GetNamedNumber(L"sample_rate")!=24000||!(start>=0&&count>0&&start+count<=86400.*24000)||
           std::floor(start)!=start||std::floor(count)!=count)return {};
        return Recorded{int(std::lround(start/24)),int(std::lround(count/24))};
    }
    return {};
}

namespace dialog {
constexpr int startId=3321,earlierId=3322,laterId=3323,automaticId=3324,coverageId=3325,rangeId=3326,infoId=3327;
constexpr const wchar_t* labels[]={L"Use the scene plan",L"Speaker's face in view",L"Speaker from behind",
    L"Over the speaker's shoulder",L"Listener reaction",L"Off-camera voice",L"Unclear mouth visibility",L"Object or setting"};
static_assert(std::size(labels)==std::size(n::draft::coverage_keys));
struct Form {
    wstring title,line;
    VoiceCue value;
    std::optional<Recorded> recorded;
    int previous=-1,following=86400000;
    HFONT font{};
    HBRUSH bg{},field{};
    bool read(HWND win,std::optional<int>& ms){
        wchar_t text[64]{};
        if(GetWindowTextLengthW(GetDlgItem(win,startId))>=int(std::size(text)))return false;
        GetDlgItemTextW(win,startId,text,int(std::size(text)));
        return parse(text,ms);
    }
    void update(HWND win){
        std::optional<int> ms;
        const auto valid=read(win,ms);
        const auto ok=valid&&(!ms||(*ms>previous&&*ms<following));
        auto detail=wstring(L"End follows the full recording. Nothing is sped up or cut.");
        if(!valid)detail=L"Use seconds, e.g. 2.5, or clear the box for Auto.";
        else if(!ok)detail=L"Start after the previous line and before the next, or use Auto.";
        else if(recorded){
            detail=L"Last take: "+seconds(recorded->durationMs)+L" s. ";
            if(ms)detail+=L"At this start, it ends at "+seconds(*ms+recorded->durationMs)+L" s.";
            else detail+=L"Started at "+seconds(recorded->startMs)+L" s.";
        }
        SetDlgItemTextW(win,rangeId,detail.c_str());
        EnableWindow(GetDlgItem(win,IDOK),ok);
        const auto selected=SendDlgItemMessageW(win,coverageId,CB_GETCURSEL,0,0);
        const bool ref=selected>=0&&selected<int(std::size(labels))&&n::draft::needs_frame(n::draft::coverage_keys[selected]);
        SetDlgItemTextW(win,infoId,ref?L"Choose a matching 512 × 288 frame in Auto Produce before previewing.":
            L"Stage the script to save. Preview setup checks the recording fits.");
    }
    ~Form(){if(font)DeleteObject(font);if(bg)DeleteObject(bg);if(field)DeleteObject(field);}
};
inline INT_PTR CALLBACK procedure(HWND win,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_INITDIALOG){
        auto& f=*reinterpret_cast<Form*>(l);
        SetWindowLongPtrW(win,DWLP_USER,l);
        SetWindowTextW(win,f.title.c_str());
        BOOL dark=TRUE;DwmSetWindowAttribute(win,20,&dark,sizeof dark);
        const auto dpi=GetDpiForWindow(win);
        const auto px=[&](int n){return MulDiv(n,int(dpi),96);};
        RECT frame{0,0,px(490),px(326)},owner{};
        AdjustWindowRectExForDpi(&frame,GetWindowLongW(win,GWL_STYLE),FALSE,GetWindowLongW(win,GWL_EXSTYLE),dpi);
        GetWindowRect(GetWindow(win,GW_OWNER),&owner);
        const auto width=frame.right-frame.left,height=frame.bottom-frame.top;
        SetWindowPos(win,nullptr,(owner.left+owner.right-width)/2,(owner.top+owner.bottom-height)/2,width,height,SWP_NOZORDER);
        f.bg=CreateSolidBrush(workspace_palette::native(workspace_palette::inset));
        f.field=CreateSolidBrush(workspace_palette::native(workspace_palette::field));
        f.font=CreateFontW(-px(16),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        bool valid=true;
        const auto make=[&](const wchar_t* cls,int id,const wchar_t* text,int x,int y,int widthPx,int heightPx,DWORD style){
            const auto h=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(widthPx),px(heightPx),win,
                reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
            if(!h)valid=false;
            SendMessageW(h,WM_SETFONT,WPARAM(f.font),FALSE);
            return h;
        };
        make(L"STATIC",0,f.line.c_str(),18,14,454,25,SS_NOPREFIX|SS_ENDELLIPSIS);
        make(L"STATIC",0,L"Voice &start in film (seconds)",18,47,454,21,0);
        const auto start=make(L"EDIT",startId,L"",18,72,136,28,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);
        make(L"BUTTON",earlierId,L"−0.1 s",162,72,78,28,WS_TABSTOP);
        make(L"BUTTON",laterId,L"+0.1 s",246,72,78,28,WS_TABSTOP);
        make(L"BUTTON",automaticId,L"&Auto",332,72,140,28,WS_TABSTOP);
        make(L"STATIC",rangeId,L"",18,106,454,39,SS_NOPREFIX);
        make(L"STATIC",0,L"&Camera view",18,148,454,21,0);
        const auto list=make(L"COMBOBOX",coverageId,L"",18,172,454,250,WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);
        make(L"STATIC",infoId,L"",18,213,454,48,SS_NOPREFIX);
        make(L"BUTTON",IDOK,L"&Apply",256,277,104,32,WS_TABSTOP|BS_DEFPUSHBUTTON);
        make(L"BUTTON",IDCANCEL,L"Cancel",368,277,104,32,WS_TABSTOP);
        if(!valid){EndDialog(win,IDCANCEL);return TRUE;}
        int selected=0;
        for(int i=0;i<int(std::size(labels));++i){
            SendMessageW(list,CB_ADDSTRING,0,LPARAM(labels[i]));
            if(f.value.coverage==n::draft::coverage_keys[i])selected=i;
        }
        SendMessageW(list,CB_SETCURSEL,selected,0);
        SendMessageW(start,EM_SETCUEBANNER,TRUE,LPARAM(L"Auto"));
        if(f.value.start_ms)SetWindowTextW(start,seconds(*f.value.start_ms).c_str());
        f.update(win);SetFocus(start);SendMessageW(start,EM_SETSEL,0,-1);
        return FALSE;
    }
    const auto f=reinterpret_cast<Form*>(GetWindowLongPtrW(win,DWLP_USER));
    if(!f)return FALSE;
    if(msg==WM_CTLCOLORDLG)return INT_PTR(f->bg);
    if(msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLOREDIT){
        const bool edit=msg==WM_CTLCOLOREDIT;
        SetTextColor(HDC(w),workspace_palette::native(workspace_palette::ink));
        SetBkColor(HDC(w),workspace_palette::native(edit?workspace_palette::field:workspace_palette::inset));
        return INT_PTR(edit?f->field:f->bg);
    }
    if(msg==WM_CLOSE){EndDialog(win,IDCANCEL);return TRUE;}
    if(msg!=WM_COMMAND)return FALSE;
    switch(LOWORD(w)){
    case IDCANCEL:EndDialog(win,IDCANCEL);return TRUE;
    case IDOK:{
        std::optional<int> ms;
        if(!f->read(win,ms)||(ms&&(*ms<=f->previous||*ms>=f->following)))return TRUE;
        const auto mode=SendDlgItemMessageW(win,coverageId,CB_GETCURSEL,0,0);
        if(mode<0||mode>=int(std::size(labels)))return TRUE;
        f->value={ms,wstring(n::draft::coverage_keys[mode])};
        EndDialog(win,IDOK);return TRUE;
    }
    case earlierId:case laterId:case automaticId:{
        if(HIWORD(w)!=BN_CLICKED)return FALSE;
        std::optional<int> ms;
        if(LOWORD(w)==automaticId)SetDlgItemTextW(win,startId,L"");
        else if(f->read(win,ms)&&(ms||f->recorded)){
            const auto now=ms?*ms:f->recorded->startMs;
            const auto next=now+(LOWORD(w)==laterId?100:-100);
            if(next>=0&&next<86400000)SetDlgItemTextW(win,startId,seconds(next).c_str());
        }else SetDlgItemTextW(win,rangeId,L"Enter a start time before nudging this line.");
        return TRUE;
    }
    case startId:case coverageId:
        if(HIWORD(w)==EN_CHANGE||HIWORD(w)==CBN_SELCHANGE)f->update(win);
        return TRUE;
    }
    return FALSE;
}
inline bool edit(HWND owner,Form& form){
    struct alignas(DWORD) Template { DLGTEMPLATE wnd; WORD menu,cls,caption; };
    static_assert(offsetof(Template,menu)==sizeof(DLGTEMPLATE));
    Template layout{};
    layout.wnd.style=WS_POPUP|WS_VISIBLE|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    layout.wnd.cx=267;layout.wnd.cy=195;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.wnd,owner,procedure,LPARAM(&form))==IDOK;
}
}
}

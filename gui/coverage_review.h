#pragma once
#include "script_voice_timing.h"

// Approval is per explicit still and pinned stage, never inferred from a
// filename, a style thumbnail, a previous take or a camera label.
namespace coverage_review {
namespace fs=std::filesystem;
namespace n=oddtake::scene_preparation;
namespace a=oddtake::assets::detail;
using namespace winrt::Windows::Data::Json;
using std::wstring;
using Bytes=std::vector<unsigned char>;
using Stage=production_auto::StagedDraft;
inline wstring canonical(wstring id){
    for(auto& c:id)if(c>=L'A'&&c<=L'F')c+=L'a'-L'A';
    return id;
}
inline fs::path choose(HWND owner,const wstring& title){
    wchar_t result[32768]{};
    OPENFILENAMEW dialog{sizeof dialog};
    dialog.hwndOwner=owner;dialog.lpstrFilter=L"PNG reference (512 x 288)\0*.png\0";
    dialog.lpstrTitle=title.c_str();dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path{};
}
inline Bytes png(const fs::path& input){
    const auto path=a::local_path(input,false);
    const auto pins=a::pin_chain(path.parent_path());
    const auto file=a::read_file(path);
    const auto size=a::length(file);
    if(size<33||size>1024*1024)a::fail("Use a single 512 x 288 PNG up to 1 MB.");
    Bytes data(static_cast<size_t>(size));a::read_exact(file,data);
    constexpr unsigned char header[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,2,0,0,0,1,32};
    if(!std::equal(std::begin(header),std::end(header),data.begin()))
        a::fail("Choose a 512 x 288 PNG. No frame was cropped or resized.");
    return data;
}
inline constexpr std::wstring_view orientations[]={L"front",L"three_quarter_left",L"three_quarter_right"};
inline constexpr const wchar_t* orientation_labels[]={L"Front",L"Three-quarter facing left",L"Three-quarter facing right"};
constexpr int angleId=34;
inline bool knownOrientation(std::wstring_view angle){
    return std::find(std::begin(orientations),std::end(orientations),angle)!=std::end(orientations);
}
inline INT_PTR show(HWND owner,DLGPROC procedure,LPARAM data){
    struct alignas(DWORD) Template { DLGTEMPLATE wnd;WORD menu,cls,caption; };
    Template layout{};
    layout.wnd.style=WS_POPUP|WS_VISIBLE|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    layout.wnd.cx=267;layout.wnd.cy=195;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.wnd,owner,procedure,data);
}
inline void position(HWND win,int ww,int hh){
    RECT r{0,0,ww,hh},owner{};
    AdjustWindowRectExForDpi(&r,GetWindowLongW(win,GWL_STYLE),FALSE,GetWindowLongW(win,GWL_EXSTYLE),GetDpiForWindow(win));
    GetWindowRect(GetWindow(win,GW_OWNER),&owner);
    const auto width=r.right-r.left,height=r.bottom-r.top;
    SetWindowPos(win,nullptr,(owner.left+owner.right-width)/2,(owner.top+owner.bottom-height)/2,width,height,SWP_NOZORDER);
}
inline HWND item(HWND win,const wchar_t* type,const wchar_t* text,int x,int y,int ww,int hh,DWORD style,int id){
    auto h=CreateWindowExW(0,type,text,WS_CHILD|WS_VISIBLE|style,x,y,ww,hh,win,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
    if(h)SendMessageW(h,WM_SETFONT,WPARAM(GetStockObject(DEFAULT_GUI_FONT)),0);
    return h;
}
struct Review {
    wstring title,reason,orientation;
    bool visible=false;
    HBITMAP image{};
    ~Review(){if(image)DeleteObject(image);}
};
inline INT_PTR CALLBACK procedure(HWND win,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_INITDIALOG){
        const auto& state=*reinterpret_cast<Review*>(l);
        SetWindowLongPtrW(win,DWLP_USER,l);
        SetWindowTextW(win,state.title.c_str());
        position(win,544,state.visible?490:448);
        auto photo=item(win,L"STATIC",L"",16,16,512,288,SS_BITMAP,32);
        const auto y=state.visible?438:398;
        if(!photo||!item(win,L"STATIC",state.reason.c_str(),16,316,512,74,SS_NOPREFIX,33)||
           !item(win,L"BUTTON",L"&Use this frame",260,y,138,32,WS_TABSTOP|BS_PUSHBUTTON,IDOK)||
           !item(win,L"BUTTON",L"&Cancel",408,y,120,32,WS_TABSTOP|BS_DEFPUSHBUTTON,IDCANCEL)){
            EndDialog(win,IDCANCEL);return TRUE;
        }
        if(state.visible){
            item(win,L"STATIC",L"Speaker &angle",16,403,116,22,SS_LEFT,0);
            auto combo=item(win,L"COMBOBOX",L"",134,396,394,132,WS_TABSTOP|CBS_DROPDOWNLIST,angleId);
            if(!combo){EndDialog(win,IDCANCEL);return TRUE;}
            const bool fixed=!state.orientation.empty();
            for(size_t i=0;i<std::size(orientations);++i){
                SendMessageW(combo,CB_ADDSTRING,0,LPARAM(orientation_labels[i]));
                if(fixed&&state.orientation==orientations[i])SendMessageW(combo,CB_SETCURSEL,i,0);
            }
            EnableWindow(combo,!fixed);
            EnableWindow(GetDlgItem(win,IDOK),fixed);
        }
        SendMessageW(photo,STM_SETIMAGE,IMAGE_BITMAP,LPARAM(state.image));
        if(!SendMessageW(photo,STM_GETIMAGE,IMAGE_BITMAP,0)){EndDialog(win,IDCANCEL);return TRUE;}
        SendMessageW(win,DM_SETDEFID,IDCANCEL,0);SetFocus(GetDlgItem(win,IDCANCEL));return FALSE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(w)==IDCANCEL)){EndDialog(win,IDCANCEL);return TRUE;}
    if(msg!=WM_COMMAND)return FALSE;
    auto* state=reinterpret_cast<Review*>(GetWindowLongPtrW(win,DWLP_USER));
    if(!state)return FALSE;
    if(LOWORD(w)==angleId&&HIWORD(w)==CBN_SELCHANGE){
        EnableWindow(GetDlgItem(win,IDOK),SendDlgItemMessageW(win,angleId,CB_GETCURSEL,0,0)!=CB_ERR);return TRUE;
    }
    if(LOWORD(w)==IDOK){
        if(state->visible){
            const auto idx=SendDlgItemMessageW(win,angleId,CB_GETCURSEL,0,0);
            if(idx<0||idx>=int(std::size(orientations)))return TRUE;
            if(state->orientation.empty())state->orientation=orientations[idx];
            else if(state->orientation!=orientations[idx])return TRUE;
        }
        EndDialog(win,IDOK);return TRUE;
    }
    return FALSE;
}
inline void makeImage(Review& state,const Bytes& data){
    winrt::com_ptr<IStream> stream;
    ULONG written=0;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,stream.put()))||
       FAILED(stream->Write(data.data(),ULONG(data.size()),&written))||written!=data.size()||
       FAILED(stream->Seek({},STREAM_SEEK_SET,nullptr)))a::fail("Cannot read the selected frame.");
    Gdiplus::Bitmap image(stream.get());
    if(image.GetLastStatus()!=Gdiplus::Ok||image.GetWidth()!=512||image.GetHeight()!=288||
       image.GetHBITMAP(Gdiplus::Color(255,24,24,24),&state.image)!=Gdiplus::Ok)
        a::fail("Cannot preview the selected reference.");
}
inline bool confirm(HWND owner,const wstring& title,const wstring& reason,const Bytes& data){
    Review state{title,reason};makeImage(state,data);
    return show(owner,procedure,LPARAM(&state))==IDOK;
}
inline std::optional<wstring> confirmVisible(HWND owner,const wstring& title,const wstring& reason,const Bytes& data,const wstring& prior){
    Review state{title,reason,prior,true};makeImage(state,data);
    if(show(owner,procedure,LPARAM(&state))!=IDOK)return {};
    return state.orientation;
}

using Lines=std::vector<std::pair<unsigned,wstring>>;
struct LineSelection {const Lines& options;std::set<unsigned> selected;};
inline INT_PTR CALLBACK chooseVisibleProcedure(HWND win,UINT msg,WPARAM w,LPARAM l){
    constexpr int listId=35;
    if(msg==WM_INITDIALOG){
        const auto state=reinterpret_cast<LineSelection*>(l);
        SetWindowLongPtrW(win,DWLP_USER,l);
        SetWindowTextW(win,L"Optional scene frames");
        position(win,486,286);
        item(win,L"STATIC",L"Select any lines that should use a custom frame with the speaker in view.\r\nUnselected lines use their standard Cast portraits.",16,16,454,44,SS_NOPREFIX,0);
        const auto list=item(win,L"LISTBOX",L"",16,68,454,142,WS_BORDER|WS_VSCROLL|WS_TABSTOP|LBS_MULTIPLESEL|LBS_NOINTEGRALHEIGHT,listId);
        if(!list||!item(win,L"BUTTON",L"&Continue",244,234,106,32,WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK)||
           !item(win,L"BUTTON",L"&Cancel",362,234,108,32,WS_TABSTOP,IDCANCEL)){
            EndDialog(win,IDCANCEL);return TRUE;
        }
        for(const auto& [turn,label]:state->options)
            if(SendMessageW(list,LB_ADDSTRING,0,LPARAM(label.c_str()))<0){EndDialog(win,IDCANCEL);return TRUE;}
        SetFocus(list);return FALSE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(w)==IDCANCEL)){EndDialog(win,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND&&LOWORD(w)==IDOK){
        const auto state=reinterpret_cast<LineSelection*>(GetWindowLongPtrW(win,DWLP_USER));
        if(!state)return FALSE;
        for(size_t i=0;i<state->options.size();++i)
            if(SendDlgItemMessageW(win,listId,LB_GETSEL,i,0)>0)state->selected.insert(state->options[i].first);
        EndDialog(win,IDOK);return TRUE;
    }
    return FALSE;
}
using SelectVisible=std::function<std::optional<std::set<unsigned>>(const Lines&)>;
using ConfirmVisible=std::function<std::optional<wstring>(const wstring&,const wstring&,const Bytes&,const wstring&)>;
inline std::optional<std::set<unsigned>> chooseVisible(HWND owner,const Lines& options){
    LineSelection selection{options};
    if(show(owner,chooseVisibleProcedure,LPARAM(&selection))!=IDOK)return {};
    return selection.selected;
}
struct Approval {
    Stage staged;
    std::string hash;
    bool matches(const std::optional<Stage>& chosen)const{return chosen&&*chosen==staged&&a::valid_hash(hash);}
    bool intact(const fs::path& project)const{
        try{
            const auto dir=project/L"production-drafts"/staged.id/L"coverage";
            const auto pins=a::pin_chain(dir);
            const auto file=a::read_file(dir/L"index.json",true);
            const auto bytes=a::length(file);
            return bytes&&bytes<=32*1024&&a::digest(file,bytes)==hash;
        }catch(...){return false;}
    }
};
template<class Choose,class Confirm>
std::optional<Approval> approve(const fs::path& project,const wstring& owner,const Stage& stage,
                                const std::array<fs::path,2>& sheets,Choose pick,Confirm review,
                                const SelectVisible& selectVisible={},const ConfirmVisible& visibleReview={}){
    const auto directory=project/L"production-drafts"/stage.id;
    if(!stage.canReviewFrames()||production_auto::readStagedDraft(project,owner,directory)!=stage)
        a::fail("Reopen the original staged script before choosing frames.");
    const auto parents=a::pin_chain(directory);
    const auto file=a::read_file(directory/L"draft.json",true);
    if(a::digest(file,a::length(file))!=stage.metadataHash)a::fail("The staged script changed.");
    const auto meta=n::film::checked_json(file,256*1024,"Invalid staged script.");
    const auto bindings=meta.GetNamedArray(L"initial_turn_bindings");
    const auto cues=n::draft::voice_cues(meta,bindings);
    JsonObject cast;
    for(size_t actor=0;actor<2;++actor){
        const auto folder=project/L"cast-library"/stage.cast[actor];
        if(sheets[actor].parent_path()!=folder)a::fail("Choose the original Cast sheets.");
        const auto chain=a::pin_chain(folder);
        const auto sheet=a::read_file(sheets[actor]);
        const auto bytes=a::length(sheet);
        if(!bytes||bytes>32*1024*1024)a::fail("Check the selected character sheets.");
        n::set_text(cast,canonical(stage.cast[actor]).c_str(),a::digest(sheet,bytes));
    }
    const auto destination=directory/L"coverage";
    const bool existing=a::path_exists(destination);
    std::optional<a::Handle> coveragePin;
    std::set<unsigned> visibleTurns;
    std::map<unsigned,wstring> existingAngle;
    const auto label=[&](unsigned i){
        const auto speaker=bindings.GetObjectAt(i).GetNamedString(L"speaker_id");
        const auto actor=speaker==stage.cast[0]?0:1;
        return L"Line "+std::to_wstring(i+1)+L"  /  "+
            wstring(meta.GetNamedArray(L"cast").GetObjectAt(actor).GetNamedString(L"name"));
    };
    const auto visible=[&](unsigned i){return cues[i].coverage.empty()||cues[i].coverage==L"visible";};
    if(existing){
        coveragePin.emplace(a::pin_directory(destination));
        const auto old=a::read_file(destination/L"index.json",true);
        const auto rows=n::film::checked_json(old,32*1024,"Cannot read the approved frame set.").GetNamedArray(L"shots");
        if(rows.Size()>cues.size())a::fail("The frame set contains extra shots. Stage a fresh copy first.");
        for(const auto& value:rows){
            const auto row=value.GetObject();
            if(row.GetNamedString(L"coverage")!=L"visible")continue;
            const auto turn=n::integer(row.GetNamedNumber(L"turn_index"),1,cues.size(),"The frame set has an invalid line number.");
            const auto angle=wstring(row.GetNamedString(L"orientation"));
            if(!visible(unsigned(turn)-1)||!knownOrientation(angle)||!visibleTurns.insert(unsigned(turn)).second)
                a::fail("This frame no longer matches an eligible visible speaker. Stage a fresh copy first.");
            existingAngle.emplace(unsigned(turn),angle);
        }
    }else if(stage.optionalVisibleFrames&&selectVisible&&visibleReview){
        Lines options;
        for(unsigned i=0;i<cues.size();++i)if(visible(i))options.emplace_back(i+1,label(i));
        const auto selection=selectVisible(options);
        if(!selection)return {};
        visibleTurns=*selection;
        for(auto turn:visibleTurns)if(!turn||turn>cues.size()||!visible(turn-1))
            a::fail("Choose an eligible visible speaker line.");
    }
    if(!visibleTurns.empty()&&!visibleReview)a::fail("Review the visible speaker frame and angle first.");
    JsonObject receipt;JsonArray shots;
    n::set_number(receipt,L"version",1);receipt.SetNamedValue(L"staged_draft",stage.json());
    std::vector<std::pair<wstring,Bytes>> frames;
    for(unsigned i=0;i<cues.size();++i){
        const bool customVisible=visibleTurns.contains(i+1);
        const auto mode=customVisible?wstring(L"visible"):cues[i].coverage;
        if(!customVisible&&!n::draft::needs_frame(mode))continue;
        const auto number=std::to_wstring(i+1);
        const auto leaf=wstring(L"shot-")+(i<9?L"0":L"")+number+L".png";
        const auto speaker=wstring(bindings.GetObjectAt(i).GetNamedString(L"speaker_id"));
        const auto title=label(i)+L"  /  512 x 288";
        const auto path=existing?destination/leaf:pick(title);
        if(path.empty())return {};
        auto data=png(path);
        const auto direction=mode==L"over_shoulder"?L"Show the back of the speaker and the listener's face.":
            mode==L"back"?L"Show the speaker from behind, with no visible mouth.":
            mode==L"insert"?L"Show the object or setting, without visible faces.":L"Keep the speaker outside the frame, with no visible faces.";
        std::optional<wstring> angle;
        if(customVisible){
            auto basis=existingAngle.find(i+1);
            angle=visibleReview(title,L"Check that the speaking actor's full mouth is visible. Pick the angle that matches this frame. No video starts now.",
                data,basis==existingAngle.end()?wstring{}:basis->second);
            if(!angle)return {};
            if(!knownOrientation(*angle)||(basis!=existingAngle.end()&&basis->second!=*angle))
                a::fail("Choose the shown speaker's front or three-quarter view.");
        }else if(!review(title,wstring(direction)+L"\r\nConfirm the cast and framing. The approved still will guide this shot. No video starts now.",data))return {};
        JsonObject row;n::set_number(row,L"turn_index",i+1);
        a::json_string(row,L"speaker_id",canonical(speaker));a::json_string(row,L"coverage",mode);
        n::set_text(row,L"frame_sha256",n::digest(data));row.SetNamedValue(L"reviewed",JsonValue::CreateBooleanValue(true));
        row.SetNamedValue(L"cast",cast);
        if(angle)a::json_string(row,L"orientation",*angle);
        shots.Append(row);
        frames.emplace_back(leaf,std::move(data));
    }
    if(frames.empty())return {};
    receipt.SetNamedValue(L"shots",shots);
    auto serialized=n::bytes(receipt);
    if(existing){
        const auto old=a::read_file(destination/L"index.json",true);
        if(a::length(old)!=serialized.size()||a::digest(old,a::length(old))!=n::digest(serialized))
            a::fail("These saved frames or Cast no longer match. Stage a fresh copy first.");
    }else{
        // Publish only after every image was explicitly reviewed. Never replace an existing set.
        const auto tmp=directory/(L".frames-"+a::token());
        if(!fs::create_directory(tmp))a::fail("Could not save this set of frames.");
        try{
            auto pin=a::pin_directory(tmp);
            for(auto& [leaf,data]:frames)(void)n::publish_file(tmp,leaf.c_str(),data);
            (void)n::publish_file(tmp,L"index.json",serialized);
            pin.reset();
            if(!MoveFileExW(tmp.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH))a::fail("A saved frame set already exists.");
        }catch(...){
            for(const auto& frame:frames)DeleteFileW((tmp/frame.first).c_str());
            DeleteFileW((tmp/L"index.json").c_str());RemoveDirectoryW(tmp.c_str());throw;
        }
    }
    return Approval{stage,n::digest(serialized)};
}
}

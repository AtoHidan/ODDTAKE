#pragma once
#include "coverage_review.h"
#include <shellapi.h>

namespace production_references {
namespace a=oddtake::assets::detail;
namespace fs=std::filesystem;
namespace n=oddtake::scene_preparation;
using namespace winrt::Windows::Data::Json;
using Stage=production_auto::StagedDraft;
using Picture=production_auto::PictureReference;
using std::wstring;
inline constexpr wchar_t filename[]=L"production-media-references.json";
inline constexpr wchar_t picture_kind[]=L"Picture reference",video_kind[]=L"Video reference";
struct Pin {
    Picture media;
    wstring draft;
    std::string script,metadata;
    bool matches(const Stage& s)const{return draft==s.id&&script==s.scriptHash&&metadata==s.metadataHash;}
    bool operator==(const Pin&)const=default;
};
struct Store {
    std::string picture,clip;
    std::optional<Pin> use;
    bool operator==(const Store&)const=default;
};
inline std::string hash(const JsonObject& d,const wchar_t* key){
    const auto s=winrt::to_string(d.GetNamedString(key,L""));
    if(!s.empty()&&!a::valid_hash(s))a::fail("The saved reference checksum is invalid.");
    return s;
}
inline Store load(const a::Project& p){
    const auto path=p.root/filename;
    if(!a::path_exists(path))return {};
    const auto file=a::read_file(path,true);
    const auto d=n::film::checked_json(file,8192,"The saved media references are unreadable.");
    if(d.GetNamedNumber(L"version",0)!=1||d.GetNamedString(L"project_id",L"")!=p.id||
       !d.HasKey(L"picture_sha256")||!d.HasKey(L"clip_sha256")||d.Size()!=(d.HasKey(L"use_picture")?5:4))a::fail("The saved media references do not match this project.");
    Store out{hash(d,L"picture_sha256"),hash(d,L"clip_sha256")};
    if(d.HasKey(L"use_picture")){
        const auto use=d.GetNamedObject(L"use_picture");
        Pin item{{out.picture,wstring(use.GetNamedString(L"angle",L""))},wstring(use.GetNamedString(L"draft",L"")),
            hash(use,L"script"),hash(use,L"metadata")};
        if(use.Size()!=4||!item.media.valid()||!a::guid(item.draft)||item.script.empty()||item.metadata.empty())
            a::fail("Review the saved picture again for this script.");
        out.use=std::move(item);
    }
    return out;
}
inline void save(const a::Project& p,const Store& prior,const Store& value){
    const auto pin=a::pin_chain(p.root);
    a::Handle lock(CreateFileW(a::native(p.root/L"production-media-references.lock").c_str(),GENERIC_READ,0,nullptr,
                               OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!lock)a::fail("References are being edited in another window. Reopen References to try again.");
    a::inspect(lock,false,true);
    if(load(p)!=prior)a::fail("References changed in another window. Reopen References to try again.");
    JsonObject d;
    d.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
    a::json_string(d,L"project_id",p.id);
    n::set_text(d,L"picture_sha256",value.picture);
    n::set_text(d,L"clip_sha256",value.clip);
    if(value.use){
        JsonObject use;
        a::json_string(use,L"angle",value.use->media.angle);
        a::json_string(use,L"draft",value.use->draft);
        n::set_text(use,L"script",value.use->script);
        n::set_text(use,L"metadata",value.use->metadata);
        d.SetNamedValue(L"use_picture",use);
    }
    const auto data=winrt::to_string(d.Stringify());
    a::headroom(p.root,0);
    a::Temp pending(p.root);
    a::write_exact(pending.file,{reinterpret_cast<const unsigned char*>(data.data()),data.size()});
    const auto target=p.root/filename;
    const bool replace=a::path_exists(target);if(replace){auto open=a::read_file(target,true,true);}
    pending.promote(target,replace);
}
inline oddtake::assets::AssetRecord asset(const a::Project&p,const std::string& sha,const wchar_t* kind,bool verify=true){
    const auto list=oddtake::assets::list_assets(p.root);
    for(const auto& found:list){
        if(found.sha256!=sha||found.kind!=kind)continue;
        if(verify){
            const auto dirs=a::pin_chain((p.root/found.stored_path).parent_path());
            const auto input=a::read_file(p.root/found.stored_path,true);
            const auto size=a::length(input);
            if(size!=found.bytes||a::digest(input,size)!=sha)a::fail("The selected reference changed. Import the original again.");
        }
        return found;
    }
    a::fail("The selected reference is missing from this project's Assets.");
}
inline wstring speaker(const a::Project& p,const Stage& staged){
    const auto folder=p.root/L"production-drafts"/staged.id;
    if(production_auto::readStagedDraft(p.root,p.id,folder)!=staged||staged.requiresFrames)
        a::fail("Choose and review shot frames for this script instead.");
    const auto file=a::read_file(folder/L"draft.json",true);
    if(a::digest(file,a::length(file))!=staged.metadataHash)a::fail("The staged script changed.");
    const auto doc=n::film::checked_json(file,256*1024,"Could not verify the exact staged draft.");
    const auto source=n::recordings::open(p,staged.id);
    const auto& first=source.turns.at(0);
    if(doc.HasKey(L"voice_cues")){
        const auto cues=n::draft::voice_cues(doc,doc.GetNamedArray(L"initial_turn_bindings"));
        const auto& mode=cues.at(0).coverage;
        if(!mode.empty()&&mode!=L"visible")a::fail("The first shot must show its speaker to use this picture.");
    }
    return source.actors.at(first.actor).name;
}
inline std::optional<Picture> request(const fs::path& project,const std::optional<Stage>& stage,bool coverage){
    const a::Project p(project);
    const auto selected=load(p);
    if(!selected.use)return {};
    if(!stage||!selected.use->matches(*stage))
        a::fail("Review the picture for this script or turn it off in Production References.");
    if(coverage)a::fail("Choose either the first-shot picture or approved shot frames in Production References.");
    (void)speaker(p,*stage);
    (void)asset(p,selected.picture,picture_kind);
    return selected.use->media;
}
inline wstring status(const a::Project& p,const Store& selected,bool picture){
    const auto& sha=picture?selected.picture:selected.clip;
    if(sha.empty())return L"No file selected";
    try{return asset(p,sha,picture?picture_kind:video_kind,false).name;}
    catch(...){return L"Saved file is missing. Import it again.";}
}
inline fs::path choose(HWND owner,bool picture){
    wchar_t answer[32768]{};
    OPENFILENAMEW d{sizeof d};
    d.hwndOwner=owner;
    d.lpstrFilter=picture?L"PNG or JPEG (*.png;*.jpg;*.jpeg)\0*.png;*.jpg;*.jpeg\0":
        L"MP4 video (*.mp4)\0*.mp4\0";
    d.lpstrTitle=picture?L"Import a starting picture":L"Import a video for review";
    d.lpstrFile=answer;d.nMaxFile=DWORD(std::size(answer));
    d.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT;
    if(!GetOpenFileNameW(&d))return {};
    return answer;
}
inline void fit_preview(coverage_review::Review& state,const fs::path& path){
    const auto dirs=a::pin_chain(path.parent_path());
    const auto file=a::read_file(path,true);const auto size=a::length(file);
    if(!size||size>12ull*1024*1024)a::fail("Choose a picture up to 12 MiB.");
    std::vector<unsigned char> data(static_cast<size_t>(size));a::read_exact(file,data);
    winrt::com_ptr<IStream> stream;ULONG bytes=0;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,stream.put()))||
       FAILED(stream->Write(data.data(),ULONG(data.size()),&bytes))||bytes!=data.size()||
       FAILED(stream->Seek({},STREAM_SEEK_SET,nullptr)))a::fail("Could not open the picture.");
    Gdiplus::Bitmap original(stream.get());
    const unsigned w=original.GetWidth(),h=original.GetHeight();
    if(original.GetLastStatus()!=Gdiplus::Ok||!w||!h||w>4096||h>4096)
        a::fail("Choose a readable PNG or JPEG up to 4096 pixels per side.");
    const auto orientation=original.GetPropertyItemSize(0x0112);
    if(orientation){
        std::vector<unsigned char> raw(orientation);
        auto* exif=reinterpret_cast<Gdiplus::PropertyItem*>(raw.data());
        if(original.GetPropertyItem(0x0112,orientation,exif)!=Gdiplus::Ok||exif->length<2||
           !exif->value||*static_cast<const unsigned short*>(exif->value)!=1)
            a::fail("Save this picture upright first, then import it again.");
    }
    const bool wide=w*288>=h*512;
    const auto fw=wide?512u:(std::max)(1u,(w*288+h/2)/h);
    const auto fh=wide?(std::max)(1u,(h*512+w/2)/w):288u;
    Gdiplus::Bitmap canvas(512,288,PixelFormat32bppARGB);
    Gdiplus::Graphics draw(&canvas);
    draw.Clear(Gdiplus::Color(255,0,0,0));
    draw.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    if(draw.DrawImage(&original,INT((512-fw)/2),INT((288-fh)/2),INT(fw),INT(fh))!=Gdiplus::Ok||
       canvas.GetHBITMAP(Gdiplus::Color(255,0,0,0),&state.image)!=Gdiplus::Ok)
        a::fail("Could not display this picture.");
}
inline std::optional<wstring> approve(HWND owner,const fs::path& path,const wstring& name){
    coverage_review::Review review{L"Use for shot 1?",
        L"Shot 1: keep "+name+L"'s face and mouth in view. Choose their angle. Fits inside 512 x 288 without cropping or stretching. No video starts now.",
        {},true};
    fit_preview(review,path);
    if(coverage_review::show(owner,coverage_review::procedure,LPARAM(&review))!=IDOK)return {};
    return review.orientation;
}
enum Control { pictureText=110,clipText,pictureImport,clipImport,pictureUse,pictureOff,clipOpen,pictureClear,clipClear,dialogState,pictureRoute };
struct Form {
    a::Project project;
    Store selected;
    std::optional<Stage> stage;
    bool otherFrames=false,changed=false;
    wstring who,issue;
    std::function<fs::path(HWND,bool)> picker=choose;
    std::function<std::optional<wstring>(HWND,const fs::path&,const wstring&)> reviewer=approve;
    std::function<void(HWND,const fs::path&)> openVideo=[](HWND win,const fs::path& p){
        if(INT_PTR(ShellExecuteW(win,L"open",p.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            a::fail("No Windows player could open that video.");
    };
    void update(Store next){
        save(project,selected,next);
        selected=std::move(next);changed=true;
    }
    void refresh(HWND win)const{
        using namespace coverage_review;
        SetDlgItemTextW(win,pictureText,status(project,selected,true).c_str());
        SetDlgItemTextW(win,clipText,status(project,selected,false).c_str());
        const bool candidate=!selected.picture.empty()&&!who.empty()&&!otherFrames;
        EnableWindow(GetDlgItem(win,pictureUse),candidate);
        EnableWindow(GetDlgItem(win,pictureOff),bool(selected.use));
        EnableWindow(GetDlgItem(win,pictureClear),!selected.picture.empty());
        EnableWindow(GetDlgItem(win,clipOpen),!selected.clip.empty());
        EnableWindow(GetDlgItem(win,clipClear),!selected.clip.empty());
        const wstring route=selected.use?
            (stage&&selected.use->matches(*stage)&&!otherFrames?L"Selected for shot 1 only. Other shots are unchanged.":
             L"Needs review for this script. Review it again or turn it off before previewing."):
            otherFrames?L"Shot frames are already selected. Clear those first to use a shot 1 picture.":
            who.empty()?L"Review and stage a script with its first speaker visible to use a picture.":
            L"Stored for this project. Nothing uses it until you choose Use for shot 1.";
        SetDlgItemTextW(win,pictureRoute,route.c_str());
        SetDlgItemTextW(win,dialogState,issue.c_str());
    }
};
#if defined(ODDTAKE_TEST_PRODUCTION_REFERENCES)
inline std::function<void(HWND,Form&)> testDialog;
#endif
inline INT_PTR CALLBACK dialog(HWND win,UINT msg,WPARAM w,LPARAM l){
    using namespace coverage_review;
    if(msg==WM_INITDIALOG){
        auto& f=*reinterpret_cast<Form*>(l);
        SetWindowLongPtrW(win,DWLP_USER,l);
        SetWindowTextW(win,L"Production References");
        position(win,550,352);
        const auto btn=[&](const wchar_t* t,int x,int y,int ww,int id){return item(win,L"BUTTON",t,x,y,ww,30,WS_TABSTOP|BS_PUSHBUTTON,id);};
        item(win,L"STATIC",L"Picture for shot 1",18,16,500,20,SS_NOPREFIX,0);
        item(win,L"STATIC",L"",18,40,514,23,SS_ENDELLIPSIS|SS_NOPREFIX,pictureText);
        btn(L"&Import picture",18,67,126,pictureImport);
        btn(L"&Use for shot 1",154,67,130,pictureUse);
        btn(L"Turn picture &off",294,67,126,pictureOff);
        btn(L"Clear picture",430,67,102,pictureClear);
        item(win,L"STATIC",L"",18,106,514,38,SS_NOPREFIX,pictureRoute);
        item(win,L"STATIC",L"Video reference (review only)",18,153,514,22,SS_NOPREFIX,0);
        item(win,L"STATIC",L"",18,177,514,22,SS_ENDELLIPSIS|SS_NOPREFIX,clipText);
        btn(L"Import &video",18,204,126,clipImport);
        btn(L"&Open video",154,204,130,clipOpen);
        btn(L"C&lear video",294,204,126,clipClear);
        item(win,L"STATIC",L"Opens in your player. This video does not guide motion or change the render.",18,245,514,34,SS_NOPREFIX,0);
        item(win,L"STATIC",L"",18,286,394,52,SS_NOPREFIX,dialogState);
        btn(L"&Done",430,299,102,IDCANCEL);
        f.refresh(win);
#if defined(ODDTAKE_TEST_PRODUCTION_REFERENCES)
        if(testDialog)testDialog(win,f);
#endif
        SetFocus(GetDlgItem(win,pictureImport));return FALSE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(w)==IDCANCEL)){EndDialog(win,IDCANCEL);return TRUE;}
    if(msg!=WM_COMMAND)return FALSE;
    auto* f=reinterpret_cast<Form*>(GetWindowLongPtrW(win,DWLP_USER));
    if(!f)return FALSE;
    try{
        const auto id=LOWORD(w);
        auto next=f->selected;
        if(id==pictureImport||id==clipImport){
            const bool pic=id==pictureImport;
            const auto file=f->picker(win,pic);
            if(file.empty())return TRUE;
            using oddtake::assets::AssetKind;
            if(pic){coverage_review::Review check;fit_preview(check,file);}
            const auto result=oddtake::assets::import_asset(f->project.root,file,pic?AssetKind::picture_reference:AssetKind::video_reference);
            if(pic){
                coverage_review::Review check;fit_preview(check,f->project.root/result.asset.stored_path);
                if(next.picture!=result.asset.sha256)next.use.reset();
                next.picture=result.asset.sha256;
            }else next.clip=result.asset.sha256;
            f->update(std::move(next));
            f->issue=pic?L"Picture stored in this project's Assets.":L"Video stored for review. No render will use it.";
        }else if(id==pictureUse){
            if(f->who.empty()||f->otherFrames||!f->stage)a::fail("Stage an eligible scene before choosing a first-shot picture.");
            const auto file=asset(f->project,next.picture,picture_kind);
            const auto angle=f->reviewer(win,f->project.root/file.stored_path,f->who);
            if(!angle)return TRUE;
            if(!coverage_review::knownOrientation(*angle)||speaker(f->project,*f->stage)!=f->who)
                a::fail("The staged shot changed. Review it again.");
            (void)asset(f->project,next.picture,picture_kind);
            next.use=Pin{{next.picture,*angle},f->stage->id,f->stage->scriptHash,f->stage->metadataHash};
            f->update(std::move(next));f->issue=L"Picture selected for shot 1. Preview scenes when ready.";
        }else if(id==pictureOff||id==pictureClear||id==clipClear){
            if(id==clipClear)next.clip.clear();
            else {next.use.reset();if(id==pictureClear)next.picture.clear();}
            f->update(std::move(next));f->issue=L"Selection updated. Imported files and existing previews were kept.";
        }else if(id==clipOpen){
            const auto file=asset(f->project,next.clip,video_kind);
            f->openVideo(win,f->project.root/file.stored_path);f->issue.clear();
        }else return FALSE;
    }catch(const std::exception& e){f->issue=wstring(winrt::to_hstring(e.what()));}
    catch(...){f->issue=L"Could not safely open or save that reference.";}
    f->refresh(win);return TRUE;
}
inline bool show(HWND owner,const fs::path& folder,const std::optional<Stage>& stage,bool coverage){
    a::Project p(folder);
    auto current=load(p);
    Form form{std::move(p),std::move(current),stage,coverage};
    if(stage&&!coverage)try{form.who=speaker(form.project,*stage);}catch(...){}
    coverage_review::show(owner,dialog,LPARAM(&form));
    return form.changed;
}
}


#pragma once

#include "dialogue_script.h"
#include "project_assets.h"
#include <map>

// Retakes are children of an immutable completed film, not a resubmitted
// production form. Never source command lines or executable paths from JSON.
namespace production_auto::retake {
namespace fs=std::filesystem;
namespace a=oddtake::assets::detail;
using namespace winrt::Windows::Data::Json;
using std::wstring;

struct Shot {
    wstring id,actor,warning;
    int number{},start{};
    fs::path preview;
    std::string previewHash;
    bool needsRetake=false,qualityConfirmed=false; // old saved flag; now advisory
    wstring diagnostic;
    bool previewPresent=true;
    bool qualityNote()const{return needsRetake||!warning.empty();}
    wstring label()const{
        const int seconds=start/24;
        return L"Shot "+std::to_wstring(number)+L"   /   "+
            std::to_wstring(seconds/60)+L":"+(seconds%60<10?L"0":L"")+
            std::to_wstring(seconds%60)+L"   /   "+actor+(qualityNote()?L"  (Motion note)":L"");
    }
};
struct StagedPin {
    wstring id;
    std::string scriptHash,metadataHash;
};
inline std::uint64_t written(const a::Handle& file){
    FILETIME time{};
    if(!GetFileTime(file.get(),nullptr,nullptr,&time))a::fail("Could not verify the saved file time.");
    return (std::uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;
}
struct Index {
    fs::path project,base;
    wstring owner;
    std::string hash;
    std::vector<Shot> shots;
    std::vector<wstring> lines;
    std::optional<StagedPin> stagedScript;
    std::uint64_t scriptWritten=0;
    bool partial=false;
    int expectedShots=0;
    wstring previewWarning,scriptWarning,directionWarning;
    std::map<int,wstring> shotFailures;
    std::vector<std::pair<wstring,wstring>> editorCast; // ID, display name
    std::vector<wstring> lineSpeakers;
    bool editable()const{return editorCast.size()==2&&lineSpeakers.size()==lines.size()&&!lines.empty();}
    wstring speaker(size_t line)const{
        if(line<lineSpeakers.size())return lineSpeakers[line];
        for(const auto& shot:shots)if(size_t(shot.number)==line+1)return shot.actor;
        return {};
    }
};
struct Candidate {
    fs::path folder;
    std::string hash;
    wstring warning;
    bool allowed=false,qualityReview=false;
    wstring diagnostic;
};

// Both the shot menu and the worker are bound to these exact bytes. A job
// from an old app version without a verified index is still playable.
inline fs::path scopedPath(const fs::path& project,const fs::path& rel){
    if(rel.empty()||rel.has_root_path()||rel.begin()->native()!=L"automatic-production")
        a::fail("A saved file is outside the production folder.");
    return a::local_path(project/rel,true);
}
inline Index readIndex(const fs::path& project,const wstring& owner,const fs::path& base){
    if(!voice::validId(owner)||!a::equal(project.filename().native(),owner)||
       !voice::validId(base.filename().native())||
       base.parent_path()!=project/L"automatic-production")
        a::fail("Choose a completed film in this project.");
    const a::Project marker(project);
    if(!a::equal(marker.id,owner))a::fail("The project was replaced. Reopen this film.");
    const auto pins=a::pin_chain(a::local_path(base,true));
    const auto file=a::read_file(base/L"retake-index.json",true);
    const auto doc=a::json(file,1024*1024,"This film's shot list is unreadable.");
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-auto-retake-index"||
       doc.GetNamedNumber(L"version",0)!=1||doc.GetNamedNumber(L"fps",0)!=24||
       !a::equal(doc.GetNamedString(L"project_id",L""),owner)||
       !a::equal(doc.GetNamedString(L"job_id",L""),base.filename().native()))
        a::fail("This shot list belongs to a different film.");
    const auto rows=doc.GetNamedArray(L"shots");
    Index out{};
    out.project=project;out.base=base;out.owner=owner;out.hash=a::digest(file,a::length(file));
    out.partial=doc.GetNamedBoolean(L"partial",false);
    const double expected=out.partial?doc.GetNamedNumber(L"expected_shots"):rows.Size();
    const double total=doc.GetNamedNumber(L"frames");
    if(!(expected>=1&&expected<=99)||expected!=int(expected)||rows.Size()>expected||
       !(total>=0&&total<=99*24000)||total!=int(total))
        a::fail("This review has no supported shot plan.");
    out.expectedShots=int(expected);
    out.previewWarning=wstring(doc.GetNamedString(L"preview_warning",L"")).substr(0,320);
    out.scriptWarning=wstring(doc.GetNamedString(L"script_warning",L"")).substr(0,320);
    out.directionWarning=wstring(doc.GetNamedString(L"direction_warning",L"")).substr(0,320);
    if(doc.HasKey(L"staged_draft")){
        const auto source=doc.GetNamedObject(L"staged_draft");
        StagedPin pin{wstring(source.GetNamedString(L"draft_id")),
                      winrt::to_string(source.GetNamedString(L"script_sha256")),
                      winrt::to_string(source.GetNamedString(L"metadata_sha256"))};
        if(!voice::validId(pin.id)||!a::valid_hash(pin.scriptHash)||!a::valid_hash(pin.metadataHash))
            a::fail("This review's staged script could not be verified.");
        out.stagedScript=std::move(pin);
    }
    int frame=0,previous=0;
    for(const auto& item:rows){
        const auto row=item.GetObject();
        const double number=row.GetNamedNumber(L"number");
        if(!(number>previous&&number<=expected)||number!=int(number)||(!out.partial&&number!=previous+1))
            a::fail("The review contains an invalid shot number.");
        const int n=int(number);
        const auto id=wstring(n<10?L"shot-0":L"shot-")+std::to_wstring(n);
        const auto actor=wstring(row.GetNamedString(L"actor"));
        const double keep=row.GetNamedNumber(L"keep_frames"),start=row.GetNamedNumber(L"start_frame");
        if(row.GetNamedNumber(L"line_number",number)!=number||row.GetNamedString(L"shot_id")!=id||
           !(start>=frame&&start<=total)||start!=int(start)||(!out.partial&&start!=frame)||
           !(keep>=1&&keep<=24000)||keep!=int(keep)||start+keep>total||!a::clean_name(actor,160))
            a::fail("The shot list has inconsistent timing or speakers.");
        const fs::path path(wstring(row.GetNamedString(L"preview_path")));
        const auto hash=winrt::to_string(row.GetNamedString(L"preview_sha256"));
        if(path.extension()!=L".mp4"||!a::valid_hash(hash))
            a::fail("A saved shot's preview is missing.");
        const auto preview=scopedPath(project,path);
        if(out.partial&&preview!=base/id/L"preview.mp4"&&preview!=base/(id+L"-retry")/L"preview.mp4")
            a::fail("A saved partial preview is outside this shot's folder.");
        auto warning=wstring(row.GetNamedString(L"warning",L"")).substr(0,240);
        if(warning==L"No usable speech motion was verified. Retake this shot before Produce."||
           warning==L"The shot failed visual motion or contrast review.")
            warning=L"Automatic review left a motion note. Watch the take and decide.";
        out.shots.push_back({id,actor,warning,n,int(start),path,hash,row.GetNamedBoolean(L"needs_retake",false),
                             row.GetNamedBoolean(L"quality_confirmed",false),
                             wstring(row.GetNamedString(L"diagnostic_note",L"")).substr(0,160)});
        // Cheap availability check at discovery, never hash media during paint.
        try{
            const auto paths=a::pin_chain(preview.parent_path());
            const auto size=a::length(a::read_file(preview,true));
            out.shots.back().previewPresent=size>0&&size<=1024ull*1024*1024;
        }catch(...){out.shots.back().previewPresent=false;}
        previous=n;frame=int(start+keep);
    }
    if(!out.partial&&total!=frame)a::fail("The scene's timing changed.");
    // Optional operational report. No queued shot is called a failure just
    // because the job stopped. Bad advisory metadata cannot hide valid media.
    if(out.partial&&doc.HasKey(L"shot_failures")){
        try{
            const auto failures=doc.GetNamedArray(L"shot_failures");
            if(failures.Size()<=size_t(out.expectedShots)){
                for(const auto& item:failures){
                    const auto row=item.GetObject();
                    const auto num=row.GetNamedNumber(L"number",0.0);
                    const auto reason=row.GetNamedString(L"reason",L"");
                    if(num>=1&&num<=out.expectedShots&&num==int(num)&&a::clean_name(reason,240)&&
                       std::none_of(out.shots.begin(),out.shots.end(),[&](const auto& shot){return shot.number==int(num);}))
                        out.shotFailures.try_emplace(int(num),reason.c_str());
                }
            }
        }catch(...){out.shotFailures.clear();}
    }
    const auto script=doc.GetNamedObject(L"script");
    const auto scriptPath=scopedPath(project,fs::path(wstring(script.GetNamedString(L"path"))));
    if(scriptPath.filename()!=L"script.json"||(out.partial&&scriptPath!=base/L"script.json"))
        a::fail("The saved script is unavailable in this review.");
    const auto scriptPin=a::pin_chain(scriptPath.parent_path());
    const auto scriptFile=a::read_file(scriptPath,true);
    out.scriptWritten=written(scriptFile);
    const auto scriptDoc=a::json(scriptFile,1024*1024,"The saved script is unreadable.");
    if(a::digest(scriptFile,a::length(scriptFile))!=winrt::to_string(script.GetNamedString(L"sha256")))
        a::fail("The script no longer matches these previews.");
    const auto lines=scriptDoc.GetNamedArray(L"lines");
    if(lines.Size()!=expected)a::fail("The saved script does not match the scene.");
    for(const auto& line:lines){
        auto words=wstring(line.GetString());
        if(!a::clean_name(words,500))a::fail("The saved script includes an unreadable line.");
        out.lines.push_back(std::move(words));
    }
    if(scriptDoc.HasKey(L"editor_cast")&&scriptDoc.HasKey(L"editor_speakers")){
        const auto roster=scriptDoc.GetNamedArray(L"editor_cast"),speakers=scriptDoc.GetNamedArray(L"editor_speakers");
        if(roster.Size()!=2||speakers.Size()!=lines.Size())a::fail("The saved script's Cast is incomplete.");
        auto pair=[](const JsonObject& item){
            return std::pair{wstring(item.GetNamedString(L"id")),wstring(item.GetNamedString(L"name"))};
        };
        for(const auto& role:roster){
            auto person=pair(role.GetObject());
            if(!voice::validId(person.first)||!a::clean_name(person.second,48)||person.second.find(L':')!=wstring::npos||
               std::any_of(out.editorCast.begin(),out.editorCast.end(),[&](const auto& other){
                   return a::equal(other.first,person.first)||a::equal(other.second,person.second);}))
                a::fail("The saved script has an invalid Cast.");
            out.editorCast.push_back(std::move(person));
        }
        for(const auto& value:speakers){
            const auto person=pair(value.GetObject());
            if(std::find(out.editorCast.begin(),out.editorCast.end(),person)==out.editorCast.end())
                a::fail("A saved line is missing its selected speaker.");
            out.lineSpeakers.push_back(person.second);
        }
        for(const auto& shot:out.shots)if(shot.actor!=out.lineSpeakers[size_t(shot.number-1)])
            a::fail("A preview does not match its saved speaker.");
    }
    return out;
}

enum class ShotState {ready,needsReview,notRendered,failed,missing};
inline const wchar_t* shotStateText(ShotState state){
    switch(state){
    case ShotState::ready:return L"Playable";
    case ShotState::needsReview:return L"Needs review";
    case ShotState::notRendered:return L"Not rendered yet";
    case ShotState::failed:return L"Render failed";
    case ShotState::missing:return L"Preview unavailable";
    }
    return L"";
}
struct Session {
    Index index;
    size_t selected=0;
    Candidate take;
    bool previewed=false;

    int missingSlot=0,browsePage=-1;
    std::map<int,wstring> unavailable;
    const Shot* atNumber(int number)const{
        const auto row=std::find_if(index.shots.begin(),index.shots.end(),
            [&](const auto& item){return item.number==number;});
        return row==index.shots.end()?nullptr:&*row;
    }
    int selectedNumber()const{
        if(missingSlot)return missingSlot;
        return selected<index.shots.size()?index.shots[selected].number:1;
    }
    void selectNumber(int number){
        if(number<1||number>index.expectedShots)return;
        if(const auto row=atNumber(number)){
            selected=size_t(row-index.shots.data());missingSlot=0;
        }else missingSlot=number;
        browsePage=-1;
    }
    int browseStart(int pageSize)const{
        return 1+pageSize*(browsePage<0?(selectedNumber()-1)/pageSize:browsePage);
    }
    ShotState shotState(int number)const{
        if(const auto row=atNumber(number)){
            if(!row->previewPresent||unavailable.count(number))return ShotState::missing;
            return row->qualityNote()&&!row->qualityConfirmed?ShotState::needsReview:ShotState::ready;
        }
        return index.shotFailures.count(number)?ShotState::failed:ShotState::notRendered;
    }
    wstring shotReason(int number)const{
        if(const auto row=atNumber(number)){
            if(const auto it=unavailable.find(number);it!=unavailable.end())return it->second;
            if(!row->previewPresent)return L"The saved preview file is missing or unreadable.";
            if(shotState(number)==ShotState::needsReview)
                return row->warning.empty()?L"Automatic review flagged this playable take. Watch it and decide.":row->warning;
        }
        if(const auto it=index.shotFailures.find(number);it!=index.shotFailures.end())return it->second;
        if(!atNumber(number))return L"No preview was made for this shot.";
        return {};
    }
    size_t playableCount()const{
        return size_t(std::count_if(index.shots.begin(),index.shots.end(),
            [&](const auto& shot){return shot.previewPresent&&!unavailable.count(shot.number);}));
    }
    bool hasAnyPreview()const{return playableCount()!=0;}
    bool available()const{
        return !missingSlot&&selected<index.shots.size()&&index.shots[selected].previewPresent&&
            !unavailable.count(index.shots[selected].number);
    }
    bool reviewable()const{return !index.lines.empty();}
    bool pending()const{return !take.folder.empty();}
    std::vector<wstring> qualityNotes()const{
        std::vector<wstring> result;
        for(const auto& shot:index.shots)if(shot.qualityNote()&&!shot.qualityConfirmed)result.push_back(shot.id);
        return result;
    }
    bool mayApprove()const{return pending()&&take.allowed&&previewed;}
    void keep(){take={};previewed=false;}
    void reset(){keep();index={};selected=0;missingSlot=0;browsePage=-1;unavailable.clear();}
    // The caller must pass the freshly validated Index from this action's
    // discovery, rather than trusting the copy already displayed in the UI.
    void attachDiscovered(std::optional<Index> next){
        if(!next){reset();return;}
        if(index.base!=next->base||index.hash!=next->hash||index.owner!=next->owner){
            reset();index=std::move(*next);
            const auto first=std::find_if(index.shots.begin(),index.shots.end(),[](const auto& row){return row.previewPresent;});
            if(first!=index.shots.end())selected=size_t(first-index.shots.begin());
        }else{
            for(size_t n=0;n<index.shots.size();++n)index.shots[n].previewPresent=next->shots[n].previewPresent;
            unavailable.clear();
        }
    }
    void attach(const fs::path& project,const wstring& owner,const fs::path& review){
        if(review.empty()){reset();return;}
        try{attachDiscovered(readIndex(project,owner,review));}
        catch(...){reset();}
    }
    const Shot& shot()const{
        if(!available())a::fail("Choose an available shot first.");
        return index.shots[selected];
    }
    void requireCurrent(const fs::path& project,const wstring& owner,const fs::path& latest)const{
        if(!available()||index.project!=project||index.owner!=owner||latest!=index.base||
           readIndex(project,owner,index.base).hash!=index.hash)
            a::fail("The current review changed. Open it again before continuing.");
    }

    void requireDiscovered(const fs::path& project,const wstring& owner,const std::optional<Index>& fresh)const{
        if(!available()||index.project!=project||index.owner!=owner||!fresh||
           fresh->project!=project||fresh->owner!=owner||fresh->base!=index.base||fresh->hash!=index.hash)
            a::fail("The current review changed. Open it again before continuing.");
    }

    // Open only the selected, pinned preview, never the entire cast cut.
    fs::path currentShot()const{
        const auto path=scopedPath(index.project,shot().preview);
        const auto pins=a::pin_chain(path.parent_path());
        const auto file=a::read_file(path,true);
        const auto size=a::length(file);
        if(!size||size>1024ull*1024*1024||a::digest(file,size)!=shot().previewHash)
            a::fail("The saved shot preview is unavailable.");
        return path;
    }
    Candidate readCandidate(const fs::path& folder,bool verifyPreview)const{
        if(!available()||!voice::validId(folder.filename().native())||
           folder.parent_path()!=index.base.parent_path()||folder==index.base)
            a::fail("No replacement is available for this film.");
        const auto pins=a::pin_chain(a::local_path(folder,true));
        const auto file=a::read_file(folder/L"candidate.json",true);
        const auto doc=a::json(file,1024*1024,"The replacement receipt is unreadable.");
        const auto previewHash=winrt::to_string(doc.GetNamedString(L"preview_sha256"));
        if(doc.GetNamedString(L"schema",L"")!=L"oddtake-auto-retake-candidate"||
           doc.GetNamedNumber(L"version",0)!=1||!a::equal(doc.GetNamedString(L"project_id",L""),index.owner)||
           !a::equal(doc.GetNamedString(L"base_job_id",L""),index.base.filename().native())||
           !a::equal(doc.GetNamedString(L"candidate_id",L""),folder.filename().native())||
           doc.GetNamedString(L"shot_id",L"")!=shot().id||
           winrt::to_string(doc.GetNamedString(L"base_index_sha256",L""))!=index.hash||
           !a::valid_hash(previewHash))
            a::fail("The replacement is not for this shot and film.");
        const auto media=a::read_file(folder/L"candidate.mp4",true);
        const auto size=a::length(media);
        if(!size||size>256ull*1024*1024||(verifyPreview&&a::digest(media,size)!=previewHash))
            a::fail("The replacement preview is missing or changed.");
        auto warning=wstring(doc.GetNamedString(L"warning",L"")).substr(0,240);
        const auto quality=doc.GetNamedObject(L"speech_motion").GetNamedString(L"status",L"");
        const bool note=quality==L"camera_only"||quality==L"static_picture"||
                        quality==L"motion_qc_failed"||quality==L"unassessed";
        // Earlier receipts used false for artistic warnings only. Accept
        // those exact, fully playable receipts through the same review click.
        (void)doc.GetNamedBoolean(L"can_approve"); // missing/invalid is not reviewable
        const bool allowed=note||(quality==L"local_motion"&&doc.GetNamedBoolean(L"can_approve"));
        if(note&&(!doc.GetNamedBoolean(L"can_approve")||warning.empty()))
            warning=L"Automatic motion review flagged this playable take. Watch it and decide.";
        if(!allowed&&warning.empty())warning=L"This take has no verified playback receipt.";
        return {folder,a::digest(file,a::length(file)),warning,allowed,note,
                wstring(doc.GetNamedString(L"diagnostic_note",L"")).substr(0,160)};
    }
    void receive(const fs::path& folder){
        keep();take=readCandidate(folder,false);
    }
    fs::path checkedPreview()const{
        if(!pending()||readCandidate(take.folder,true).hash!=take.hash)
            a::fail("The replacement changed. Keep the current shot and try again.");
        return take.folder/L"candidate.mp4";
    }
    JsonObject request(bool approve,bool produce=false,bool confirmedNotes=false)const{
        if(index.partial)a::fail("This review is incomplete. Only the available shots can be played.");
        if(produce&&playableCount()!=size_t(index.expectedShots))a::fail("Produce needs all previews to be available.");
        if(produce&&!index.scriptWarning.empty())a::fail("Edit and preview the script before producing the final film.");
        const auto notes=produce?qualityNotes():std::vector<wstring>{};
        if(!notes.empty()&&!confirmedNotes)a::fail("Review the motion notes and confirm keeping these shots.");
        if(approve&&!produce){
            if(!mayApprove())a::fail("Preview and review the new take before using it.");
            (void)checkedPreview();
        }else if(pending())a::fail("Use the new take or keep the current shot first.");
        JsonObject doc;
        voice::jsonString(doc,L"action",produce?L"export":approve?L"approve":L"generate");
        voice::jsonString(doc,L"project_dir",index.project.native());
        voice::jsonString(doc,L"job_dir",index.base.native());
        voice::jsonString(doc,L"index_sha256",a::widen_ascii(index.hash));
        if(!produce)voice::jsonString(doc,L"shot_id",shot().id);
        else if(!notes.empty()){
            JsonArray accepted;
            for(const auto& id:notes)accepted.Append(JsonValue::CreateStringValue(id));
            doc.SetNamedValue(L"quality_review_shots",accepted);
        }
        if(approve&&!produce){
            voice::jsonString(doc,L"candidate_dir",take.folder.native());
            voice::jsonString(doc,L"candidate_sha256",a::widen_ascii(take.hash));
            if(take.qualityReview)doc.SetNamedValue(L"accept_quality",JsonValue::CreateBooleanValue(true));
        }
        return doc;
    }
};
}

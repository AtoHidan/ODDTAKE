#pragma once

#include "dialogue_script.h"
#include "scene_types.h"
#include "auto_retake.h"
#include "../native/scene-preparation/dialogue_recordings.h"

namespace production_auto {
namespace fs=std::filesystem;
using namespace winrt::Windows::Data::Json;

struct StagedDraft {
    std::wstring id,title;
    std::array<std::wstring,2> cast;
    std::string scriptHash,metadataHash;
    std::uint64_t published=0;
    bool requiresFrames=false,optionalVisibleFrames=false;
    bool canReviewFrames()const{return requiresFrames||optionalVisibleFrames;}
    bool operator==(const StagedDraft&)const=default;
    bool valid()const{
        return voice::validId(id)&&retake::a::valid_hash(scriptHash)&&retake::a::valid_hash(metadataHash);
    }
    JsonObject json()const{
        JsonObject doc;
        voice::jsonString(doc,L"draft_id",id);
        voice::jsonString(doc,L"script_sha256",winrt::to_hstring(scriptHash).c_str());
        voice::jsonString(doc,L"metadata_sha256",winrt::to_hstring(metadataHash).c_str());
        return doc;
    }
};
inline StagedDraft readStagedDraft(const fs::path& folder,const std::wstring& owner,const fs::path& staged){
    namespace n=oddtake::scene_preparation;
    namespace a=retake::a;
    const a::Project project(folder);
    const auto id=staged.filename().native();
    if(!voice::validId(id)||project.id!=owner||staged!=project.root/n::draft::directory/id)
        a::fail("Choose the staged draft in this project.");
    const auto parents=a::pin_chain(staged);
    const auto metadata=a::read_file(staged/n::draft::draft_name,true);
    const auto doc=n::film::checked_json(metadata,n::recordings::source_limit,"Invalid staged script receipt.");
    const auto relative=std::wstring(n::draft::directory)+L"/"+id;
    if(doc.GetNamedString(L"script_path",L"")!=relative+L"/dialogue.txt"||
       doc.GetNamedString(L"metadata_path",L"")!=relative+L"/draft.json")
        a::fail("The staged script's receipt does not match this folder.");
    const auto source=n::recordings::open(project,id);
    if(!source.named||source.actors.size()!=2||source.turns.empty()||source.turns.size()>24)
        a::fail("Preview scenes uses a named draft with 2 characters and 1-24 spoken lines.");
    if(winrt::to_string(doc.GetNamedString(L"initial_script_sha256",L""))!=source.hash)
        a::fail("Stage this script again to use your edits.");
    bool requiresFrames=false,optionalVisibleFrames=false;
    if(doc.HasKey(L"voice_cues")){
        for(const auto& cue:n::draft::voice_cues(doc,doc.GetNamedArray(L"initial_turn_bindings"))){
            if(n::draft::needs_frame(cue.coverage))requiresFrames=true;
            if(cue.coverage.empty()||cue.coverage==L"visible")optionalVisibleFrames=true;
        }
    }
    return {id,source.title,{source.actors[0].id,source.actors[1].id},
            source.hash,a::digest(metadata,a::length(metadata)),retake::written(metadata),requiresFrames,optionalVisibleFrames};
}
struct PictureReference {
    std::string sha;
    std::wstring angle;
    bool operator==(const PictureReference&)const=default;
    bool valid()const{
        return retake::a::valid_hash(sha)&&(angle==L"front"||angle==L"three_quarter_left"||angle==L"three_quarter_right");
    }
};
struct Request {
    fs::path project;
    std::wstring projectId,premise;
    std::array<std::wstring,2> cast;
    std::string style;
    std::optional<StagedDraft> staged;
    scene_types::Selection sceneTypes{};
    std::wstring stagedScenePremise;
    std::string coverageHash;
    std::optional<PictureReference> reference;
    bool ready()const{
        if(reference&&(!staged||!coverageHash.empty()||!reference->valid()))return false;
        if(staged&&staged->requiresFrames&&coverageHash.empty())return false;
        if(!coverageHash.empty()&&(!staged||!staged->canReviewFrames()||!retake::a::valid_hash(coverageHash)))return false;
        return projects::local(project)&&voice::validId(projectId)&&voice::validId(cast[0])&&
            voice::validId(cast[1])&&_wcsicmp(cast[0].c_str(),cast[1].c_str())!=0&&
            premise.size()<=500&&stagedScenePremise.size()<=500&&!style.empty()&&(!staged||(staged->valid()&&staged->cast==cast));
    }
    JsonObject json()const{
        JsonArray actors;
        for(const auto& id:cast)actors.Append(JsonValue::CreateStringValue(id));
        JsonObject doc;
        voice::jsonString(doc,L"project_dir",project.native());
        voice::jsonString(doc,L"project_id",projectId);
        voice::jsonString(doc,L"premise",premise);
        doc.SetNamedValue(L"cast",actors);
        voice::jsonString(doc,L"style",std::wstring(winrt::to_hstring(style)));
        if(sceneTypes.count()||sceneTypes.explicitlyChosen()){
            JsonArray types;
            for(int i=0;i<scene_types::optionCount;++i)if(sceneTypes.selected(i))
                types.Append(JsonValue::CreateStringValue(scene_types::options[i].id));
            doc.SetNamedValue(L"scene_types",types);
        }
        if(staged){
            doc.SetNamedValue(L"staged_draft",staged->json());
            if(!coverageHash.empty())voice::jsonString(doc,L"coverage_sha256",winrt::to_hstring(coverageHash).c_str());
            if(reference){
                JsonObject refs;
                refs.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
                voice::jsonString(refs,L"picture_sha256",winrt::to_hstring(reference->sha).c_str());
                voice::jsonString(refs,L"picture_orientation",reference->angle);
                voice::jsonString(refs,L"picture_fit",L"contain");
                doc.SetNamedValue(L"media_references",refs);
            }
            if(!stagedScenePremise.empty())voice::jsonString(doc,L"scene_premise",stagedScenePremise);
        }
        return doc;
    }
};

inline std::wstring displayStatus(const JsonObject& doc){
    auto message=std::wstring(doc.GetNamedString(L"message",L""));
    if(message.empty())message=std::wstring(doc.GetNamedString(L"status",L""));
    if(message.size()>300)message.resize(300);
    return message;
}

inline fs::path completedFilm(const fs::path& directory){
    if(directory.empty()||!cast::ordinary(directory,true))return {};
    const auto film=directory/L"film.mp4",progress=directory/L"progress.json",receipt=directory/L"receipt.json";
    if(!cast::ordinary(film,false)||!cast::ordinary(progress,false)||!cast::ordinary(receipt,false))return {};
    try{
        if(fs::file_size(film)>0&&fs::file_size(receipt)>0&&fs::file_size(progress)<=65536&&
           voice::readJson(progress).GetNamedString(L"status",L"")==L"complete")return film;
    }catch(...){}
    return {};
}

inline fs::path completedReview(const fs::path& directory,bool duringWork=false){
    if(directory.empty()||!cast::ordinary(directory,true))return {};
    const auto index=directory/L"retake-index.json",progress=directory/L"progress.json";
    if(!cast::ordinary(index,false)||!cast::ordinary(progress,false))return {};
    try{
        const auto size=fs::file_size(index);
        if(size&&size<=1024*1024&&fs::file_size(progress)<=65536){
            const auto state=voice::readJson(progress).GetNamedString(L"status",L"");
            if(state==L"review_ready"||state==L"review_partial"||(duringWork&&state==L"working"))return index;
        }
    }catch(...){}
    return {};
}
template<typename Ready,typename Valid>
inline fs::path latestJob(const fs::path& project,Ready ready,Valid valid){
    const auto parent=project/L"automatic-production";
    if(!projects::local(project)||!cast::ordinary(parent,true))return {};
    std::error_code error;
    std::vector<std::pair<fs::file_time_type,fs::path>> artifacts;
    for(fs::directory_iterator entry(parent,error),end;!error&&entry!=end;entry.increment(error)){
        const auto directory=entry->path();
        if(!voice::validId(directory.filename().native()))continue;
        const auto artifact=ready(directory);
        if(artifact.empty())continue;
        std::error_code timeError;
        const auto time=fs::last_write_time(artifact,timeError);
        if(!timeError)artifacts.emplace_back(time,artifact);
    }
    std::sort(artifacts.rbegin(),artifacts.rend());
    for(const auto& [time,artifact]:artifacts){
        (void)time;
        if(valid(artifact))return artifact;
    }
    return {};
}

inline fs::path latestFilm(const fs::path& project){
    return latestJob(project,completedFilm,[](const fs::path&){return true;});
}
// Return the validated bytes' parsed index to the caller that needs it now.
// Path-only callers keep the same verification; no snapshot is cached here.
inline std::optional<retake::Index> latestReviewIndex(const fs::path& project,const std::wstring& owner){
    std::optional<retake::Index> result;
    (void)latestJob(project,[](const fs::path& ready){return completedReview(ready);},[&](const fs::path& artifact){
        try{
            result=retake::readIndex(project,owner,artifact.parent_path());
            return true;
        }catch(...){return false;}
    });
    return result;
}
inline fs::path latestReview(const fs::path& project){
    const auto checked=latestReviewIndex(project,project.filename().native());
    return checked?checked->base:fs::path{};
}
// A newer incomplete preview remains the default. Browse the earlier full
// review only; unlike latestReview(), this never grants worker authority.
inline std::optional<retake::Index> previousCompleteReviewIndex(const fs::path& project,
        const std::wstring& owner,const fs::path& incomplete){
    if(incomplete.parent_path()!=project/L"automatic-production")return {};
    const auto current=completedReview(incomplete);
    std::error_code error;
    if(current.empty())return {};
    const auto cutoff=fs::last_write_time(current,error);
    if(error)return {};
    std::optional<retake::Index> result;
    (void)latestJob(project,[](const fs::path& candidate){return completedReview(candidate);},
        [&](const fs::path& artifact){
            std::error_code stampError;
            const auto stamp=fs::last_write_time(artifact,stampError);
            if(stampError||std::pair{stamp,artifact}>=std::pair{cutoff,current})return false;
            try{
                if(voice::readJson(artifact.parent_path()/L"progress.json").GetNamedString(L"status",L"")!=L"review_ready")
                    return false;
                auto checked=retake::readIndex(project,owner,artifact.parent_path());
                if(checked.partial)return false;
                result=std::move(checked);
                return true;
            }catch(...){return false;}
        });
    return result;
}
inline fs::path previousCompleteReview(const fs::path& project,const fs::path& incomplete){
    const auto checked=previousCompleteReviewIndex(project,project.filename().native(),incomplete);
    return checked?checked->base:fs::path{};
}

enum class Task { prepare, generate, approve, produce };

class Worker {
    HANDLE process=nullptr,job=nullptr;
    fs::path scratch,directory;
    bool delivered=false,cancelling=false;
    Task task=Task::prepare;
    void release(){
        if(job){CloseHandle(job);job=nullptr;}
        if(process){CloseHandle(process);process=nullptr;}
        if(!scratch.empty()){
            std::error_code error;
            fs::remove(scratch/L"request.json",error);
            fs::remove(scratch,error);
            scratch.clear();
        }
    }
public:
    std::wstring owner,message;
    ~Worker(){release();}
    bool running()const{return process!=nullptr;}
    fs::path jobFolder()const{
        if(!directory.empty()&&cast::ordinary(directory.parent_path(),true)&&cast::ordinary(directory,true))return directory;
        return {};
    }
    fs::path film()const{
        if(delivered&&task==Task::produce)return completedFilm(jobFolder());
        return {};
    }
    fs::path draftDuringWork()const{
        if(running()&&task==Task::prepare)return completedReview(jobFolder(),true).parent_path();
        return {};
    }
    fs::path review()const{
        if(delivered&&(task==Task::prepare||task==Task::approve))return completedReview(jobFolder()).parent_path();
        return {};
    }
    void start(const dialogue_script::Runtime& runtime,const Request& request){
        if(running()||!runtime.ready()||!request.ready())throw std::runtime_error("Select two different characters and a visual style.");
        launch(runtime,request.project,request.projectId,request.json(),Task::prepare);
    }
    void startRetake(const dialogue_script::Runtime& runtime,const fs::path& project,const std::wstring& projectId,
                     const retake::Session& state,Task operation,bool confirmedNotes=false){
        if(running()||!runtime.ready())throw std::runtime_error("Wait for the current local job to finish.");
        if(operation==Task::prepare)throw std::runtime_error("Choose a review action first.");
        state.requireCurrent(project,projectId,latestReview(project));
        launch(runtime,project,projectId,state.request(operation==Task::approve,operation==Task::produce,confirmedNotes),operation);
    }
    bool retaking()const{return task==Task::generate;}
    bool producing()const{return task==Task::produce;}
    bool approving()const{return task==Task::approve;}
    bool reviewing()const{return task==Task::generate&&delivered;}
    bool canCancel()const{return running()&&task==Task::generate&&!cancelling;}
    // Only the private generation job can be cancelled. Its partial output
    // stays isolated. Never interrupt publication of an approved revision.
    void cancelRetake(){
        if(!canCancel()||WaitForSingleObject(process,0)!=WAIT_TIMEOUT)return;
        if(!job||!TerminateJobObject(job,ERROR_CANCELLED)){
            message=L"Could not cancel this retake. Waiting for the worker.";
            return;
        }
        cancelling=true;
        message=L"Cancelling retake...";
    }
private:
    void launch(const dialogue_script::Runtime& runtime,const fs::path& project,const std::wstring& projectId,
                const JsonObject& payload,Task next){
        const auto parent=project/L"automatic-production";
        fs::create_directory(parent);
        if(!cast::ordinary(parent,true))throw std::runtime_error("The automatic production folder is unavailable.");
        const auto token=voice::tag();
        directory=parent/token;
        if(fs::exists(directory))throw std::runtime_error("Could not reserve a new production folder.");
        const auto temp=fs::temp_directory_path()/(L"oddtake-auto-"+token);
        if(!fs::create_directory(temp))throw std::runtime_error("Could not stage automatic production request.");
        scratch=temp;owner=projectId;delivered=false;cancelling=false;task=next;
        try{
            const auto input=scratch/L"request.json";
            voice::writeJson(input,payload);
            auto args=voice::argument(runtime.python.native())+L" -B "+voice::argument(runtime.studio.native())+
                (task==Task::prepare?L" --auto-produce ":L" --auto-retake ")+voice::argument(input.native())+L" "+voice::argument(directory.native());
            job=CreateJobObjectW(nullptr,nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!job||!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
                throw std::runtime_error("Could not create an automatic production job.");
            STARTUPINFOW start{};start.cb=sizeof(start);
            PROCESS_INFORMATION child{};
            auto env=model_roles::jobEnvironment(runtime.writerChoice);
            if(!CreateProcessW(runtime.python.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT,
                               env.empty()?nullptr:env.data(),runtime.checkout.c_str(),&start,&child))
                throw std::runtime_error("Could not launch automatic production.");
            process=child.hProcess;
            const bool resumed=AssignProcessToJobObject(job,process)&&ResumeThread(child.hThread)!=DWORD(-1);
            CloseHandle(child.hThread);
            if(!resumed){TerminateProcess(process,1);throw std::runtime_error("Could not start automatic production.");}
            message=approving()?L"Saving shot selection.":retaking()?L"Starting one shot retake.":
                producing()?L"Producing final film.":L"Preparing individual shot previews.";
        }catch(...){release();throw;}
    }
public:
    void poll(){
        if(!running())return;
        const auto wait=WaitForSingleObject(process,0);
        if(cancelling){
            if(wait==WAIT_OBJECT_0){
                message=L"Retake cancelled. The original film is unchanged.";
                release();
            }
            return;
        }
        std::wstring status;
        try{
            const auto path=directory/L"progress.json";
            if(cast::ordinary(path,false)&&fs::file_size(path)<=65536){
                const auto doc=voice::readJson(path);
                status=std::wstring(doc.GetNamedString(L"status",L""));
                if(const auto text=displayStatus(doc);!text.empty())message=text;
            }
        }catch(...){}
        if(wait==WAIT_TIMEOUT)return;
        DWORD code=DWORD(-1);
        if(wait==WAIT_OBJECT_0)GetExitCodeProcess(process,&code);
        const bool finishedPartial=task==Task::prepare&&status==L"review_partial"&&!completedReview(jobFolder()).empty();
        delivered=finishedPartial||(code==0&&(task==Task::generate
            ?status==L"review"&&!jobFolder().empty()&&cast::ordinary(directory/L"candidate.json",false)
            :producing()?!completedFilm(jobFolder()).empty():status==L"review_ready"&&!completedReview(jobFolder()).empty()));
        if(delivered){
            if(reviewing()){if(message.empty())message=L"Preview the replacement before choosing a take.";}
            else if(producing()){if(message.empty())message=L"Final film ready.";}
            else if(finishedPartial){
                if(message.empty()||message==L"review_partial")message=L"Only the verified completed previews are available.";
            }else if(message.empty()||message==L"review_ready")message=L"Individual shot previews are ready.";
        }
        else if(status!=L"failed"&&status!=L"blocked"&&status!=L"error")
            message=retaking()?L"The retake stopped before it was ready. The original film is unchanged.":
                L"The job stopped before its results were ready. Existing previews and exports are unchanged.";
        release();
    }
};
}

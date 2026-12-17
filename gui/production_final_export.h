#pragma once

// Publish only an explicitly reviewed, pinned, completed project queue.
// The same native finalizer is used by the CLI; this adapter never generates motion.
#include "production_draft_preview.h"

namespace production_desk::final_export {
namespace dp=draft_preview;
namespace a=oddtake::assets::detail;
namespace n=oddtake::scene_preparation;
using namespace winrt::Windows::Data::Json;

struct Source {
    dp::Source queue;
    fs::path reviews;
    std::string reviewHash; // Set on Check and required again for Export.
};
enum class State { blocked,checked,published };
struct Result {
    Source source;
    State state=State::blocked;
    fs::path media;
    std::string sha;
    std::wstring note;
};

inline fs::path selected_json(const a::Project& project,const fs::path& selection) {
    auto path=a::local_path(selection,false);
    const auto relative=path.lexically_relative(project.root);
    if(relative.empty()||relative.is_absolute()||relative.begin()->native()==L".."||
       !a::equal(path.extension().native(),L".json"))
        a::fail("Select a JSON file inside the active project.");
    return path;
}
inline dp::Source saved_queue(const fs::path& directory,const scene_ui::Report& scene,
                              const bridge::BindingFile& inputs,const fs::path& selection) {
    const a::Project project(directory);
    if(!a::equal(project.id,scene.project)||inputs.project!=scene.project||inputs.package!=scene.package)
        a::fail("Choose the prepared scene and its reviewed inputs in the active project.");
    const auto path=selected_json(project,selection);
    const auto relative=path.lexically_relative(project.root).generic_wstring();
    if(!creation::safeReceipt(relative))
        a::fail("Choose the saved production-jobs/<job>/job.json receipt.");
    const auto parents=a::pin_chain(path.parent_path());
    const auto file=a::read_file(path,true);
    const auto doc=n::film::checked_json(file,1024*1024,"Invalid saved queue receipt.");
    return {directory,inputs.file,scene.project,bridge::packageId(scene),relative,
            scene.receiptHash,inputs.hash,dp::digest_field(doc,L"settings_sha256")};
}
struct Pinned {
    dp::Pinned base;
    fs::path reviews;
    std::vector<a::Handle> parents;
    a::Handle review;
    std::string reviewHash;
    explicit Pinned(const Source& source):
        base(source.queue),reviews(selected_json(base.project,source.reviews)),
        parents(a::pin_chain(reviews.parent_path())),review(a::read_file(reviews,true)) {
        const auto doc=n::film::checked_json(review,256*1024,"Invalid final-review JSON.");
        if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-final-review"||
           doc.GetNamedNumber(L"version",0)!=1||
           dp::digest_field(doc,L"job_sha256")!=base.jobHash||
           dp::digest_field(doc,L"bindings_sha256")!=source.queue.bindingsHash||
           dp::digest_field(doc,L"settings_sha256")!=source.queue.settingsHash||
           dp::digest_field(doc,L"provenance_sha256")!=source.queue.sceneHash)
            a::fail("A preview is not a final review. Select the reviewed shots and audio record for this exact queue.");
        reviewHash=a::digest(review,a::length(review));
        if(!source.reviewHash.empty()&&reviewHash!=source.reviewHash)
            a::fail("The final review changed after checking. Check the exact file again.");
    }
};
inline bridge::Runtime endpoint(){
    auto runtime=bridge::runtime();
    if(runtime.ready()){
        runtime.entry=runtime.root/L"src"/L"finalize_video.py";
        if(!bridge::regular(runtime.entry)||
           !bridge::regular(runtime.root/L"temp"/L"native-dialogue-assembly"/L"Release"/L"dialogue-assembly.exe"))
            runtime.problem=L"Native final export is not installed with this copy of ODDTAKE.";
    }
    return runtime;
}
inline std::wstring arguments(const bridge::Runtime& command,const Source& source,
                              const Pinned& input,bool publish){
    if(publish&&source.reviewHash.empty())
        a::fail("Check this exact final review before exporting an MP4.");
    return voice::argument(command.python.native())+L" -B -u "+voice::argument(command.entry.native())+
        (publish?L" --publish ":L" --check ")+voice::argument(input.base.project.root.native())+L" "+
        voice::argument(source.queue.package)+L" --receipt-sha256 "+voice::argument(creation::wide(source.queue.sceneHash))+
        L" --job "+voice::argument(input.base.job.native())+L" --job-sha256 "+voice::argument(creation::wide(input.base.jobHash))+
        L" --bindings "+voice::argument(input.base.bindingsFile.native())+
        L" --bindings-sha256 "+voice::argument(creation::wide(source.queue.bindingsHash))+
        L" --reviews "+voice::argument(input.reviews.native())+
        L" --reviews-sha256 "+voice::argument(creation::wide(input.reviewHash));
}
inline void verified_media(const fs::path& path,const std::string& sha){
    const auto parents=a::pin_chain(path.parent_path());
    const auto file=a::read_file(path,true);
    const auto size=a::length(file);
    if(!size||size>1536ull*1024*1024||a::digest(file,size)!=sha)
        a::fail("The exported MP4 is missing or changed since verification.");
}
inline Result verify(Source source,const Pinned& input,const JsonObject& doc,DWORD code,bool publish){
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-reviewed-final-result"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedString(L"package_id",L"")!=source.queue.package||
       dp::digest_field(doc,L"provenance_sha256")!=source.queue.sceneHash||
       dp::digest_field(doc,L"job_sha256")!=input.base.jobHash||
       dp::digest_field(doc,L"bindings_sha256")!=source.queue.bindingsHash||
       dp::digest_field(doc,L"reviews_sha256")!=input.reviewHash)
        a::fail("The finalizer did not return this exact queue and review.");
    source.reviewHash=input.reviewHash;
    Result result;result.source=std::move(source);
    const auto status=doc.GetNamedString(L"status",L"");
    const auto committed=doc.GetNamedBoolean(L"final_published");
    if(code){
        if(committed||!((code==2&&status==L"invalid")||(code==3&&status==L"held")))
            a::fail("Unexpected local final export result.");
        result.note=creation::field(doc,L"message",600);
        if(result.note.empty())result.note=L"Final export is blocked. No MP4 was published.";
        return result;
    }
    if(doc.GetNamedString(L"project_id",L"")!=result.source.queue.project||
       doc.GetNamedString(L"job_id",L"")!=input.base.jobId||
       n::integer(doc.GetNamedNumber(L"frames"),1,43200,"Invalid final frame count")!=input.base.frames||
       doc.GetNamedObject(L"output").GetNamedNumber(L"fps")!=double(input.base.fps))
        a::fail("The finalizer reported a different project, edit, or cadence.");
    if(!publish){
        if(committed||status!=L"checked"||!doc.GetNamedBoolean(L"awaiting_explicit_publish",false)||
           doc.HasKey(L"project_path"))
            a::fail("Checking must not publish a video.");
        result.state=State::checked;result.note=L"Final review checked. Export to write a new local MP4.";
        return result;
    }
    const auto relative=L"production-jobs/"+input.base.jobId+L"/Final video.mp4";
    if(!committed||status!=L"published"||doc.GetNamedString(L"project_path",L"")!=relative)
        a::fail("No verified project-local final MP4 was confirmed.");
    result.sha=dp::digest_field(doc,L"sha256");
    result.media=input.base.job.parent_path()/L"Final video.mp4";
    verified_media(result.media,result.sha);
    result.state=State::published;
    result.note=L"Final video.mp4 saved to this project's review folder.";
    return result;
}
inline bool open(HWND owner,const Result& out){
    if(out.state!=State::published)return false;
    const auto& source=out.source.queue;
    const a::Project project(source.directory);
    if(!a::equal(project.id,source.project)||!creation::safeReceipt(source.jobReceipt))
        a::fail("Open the finished video from its active project.");
    const auto job=(project.root/fs::path(source.jobReceipt)).make_preferred();
    const auto expected=job.parent_path()/L"Final video.mp4";
    if(out.media!=expected)a::fail("Refusing to open an unrelated MP4.");
    verified_media(expected,out.sha);
    return dp::default_player(owner,expected);
}
class Worker {
    std::future<Result> pending;
public:
    bool running()const{return pending.valid();}
    void start(Source source,bool publish){
        if(running())a::fail("A final export check is already running.");
        if(publish&&source.reviewHash.empty())a::fail("Check this exact final review first.");
        pending=std::async(std::launch::async,[source=std::move(source),publish]{
            Result out;out.source=source;
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                try{
                    const Pinned pinned(source);
                    const auto runtime=endpoint();
                    if(!runtime.ready())throw std::runtime_error(winrt::to_string(winrt::hstring(runtime.problem)));
                    DWORD code=DWORD(-1);
                    const auto payload=dp::run_json(runtime,arguments(runtime,source,pinned,publish),code,1260000,
                        "Final export timed out. Check the project review folder before retrying.");
                    return verify(source,pinned,payload,code,publish);
                }catch(const winrt::hresult_error& e){out.note=std::wstring(e.message()).substr(0,320);}
                catch(const std::exception& e){out.note=scene_ui::problem(e);}
            }catch(...){out.note=L"Could not verify this final export.";}
            return out;
        });
    }
    std::optional<Result> poll(){
        if(!running()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return {};
        return pending.get();
    }
};
}
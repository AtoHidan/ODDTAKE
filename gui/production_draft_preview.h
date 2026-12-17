#pragma once

// Draft MP4 generation is separate from the model queue and final export.
// This adapter accepts only the completed, verified job selected in Production.
#include "production_create_bridge.h"
#include <shellapi.h>
#pragma comment(lib,"shell32.lib")

namespace production_desk::draft_preview {
namespace a=oddtake::assets::detail;
namespace n=oddtake::scene_preparation;
using namespace winrt::Windows::Data::Json;
struct Source {
    fs::path directory,bindingsFile;
    std::wstring project,package,jobReceipt;
    std::string sceneHash,bindingsHash,settingsHash;
};
inline Source from_queue(const creation::Spec& spec,const creation::Event& event){
    if(event.state!=creation::Event::State::needsReview||!creation::safeReceipt(event.jobReceipt))
        a::fail("Finish the draft shot queue before generating a preview.");
    return {spec.directory,spec.bindings.file,spec.scene.project,bridge::packageId(spec.scene),event.jobReceipt,
            spec.scene.receiptHash,spec.bindings.hash,spec.settingsHash};
}
inline bool exact_id(std::wstring_view id){
    return id.size()==32&&id.find_first_not_of(L"0123456789abcdef")==std::wstring_view::npos;
}
inline std::string digest_field(const JsonObject& doc,const wchar_t* name){
    auto hash=winrt::to_string(doc.GetNamedString(name,L""));
    if(!a::valid_hash(hash))a::fail("The draft preview receipt is missing an exact content hash.");
    return hash;
}
inline fs::path checked_job(const a::Project& project,const Source& source){
    if(!a::equal(project.id,source.project)||!creation::safeReceipt(source.jobReceipt))
        a::fail("Choose the original queue in the active project.");
    auto path=project.root/fs::path(source.jobReceipt);
    return path.make_preferred();
}
inline fs::path checked_bindings(const a::Project& project,const Source& source){
    const auto path=a::local_path(source.bindingsFile,false);
    const auto relative=path.lexically_relative(project.root);
    if(relative.empty()||relative.is_absolute()||relative.begin()->native()==L".."||
       !a::equal(path.extension().native(),L".json"))
        a::fail("Choose the original project-local reviewed inputs.");
    return path;
}
struct Pinned {
    a::Project project;
    fs::path job,bindingsFile;
    std::vector<a::Handle> jobParents,bindingsParents;
    a::Handle jobFile,bindings;
    std::string jobHash;
    std::wstring jobId;
    uint64_t frames=0,width=0,height=0,fps=0;
    explicit Pinned(const Source& source):
        project(source.directory),job(checked_job(project,source)),
        bindingsFile(checked_bindings(project,source)),jobParents(a::pin_chain(job.parent_path())),
        bindingsParents(a::pin_chain(bindingsFile.parent_path())),jobFile(a::read_file(job,true)),
        bindings(a::read_file(bindingsFile,true)){
        const auto relative=bindingsFile.lexically_relative(project.root);
        if(!a::equal(project.id,source.project)||!a::guid(source.package)||!creation::safeReceipt(source.jobReceipt)||
           !a::valid_hash(source.sceneHash)||!a::valid_hash(source.settingsHash)||!a::valid_hash(source.bindingsHash)||
           relative.empty()||relative.is_absolute()||relative.begin()->native()==L"..")
            a::fail("Choose the original queue and reviewed inputs in the active project.");
        if(a::length(jobFile)>1024*1024||a::length(bindings)>64*1024)
            a::fail("The queue receipt or reviewed inputs are oversized.");
        jobHash=a::digest(jobFile,a::length(jobFile));
        if(a::digest(bindings,a::length(bindings))!=source.bindingsHash)
            a::fail("The reviewed inputs changed since this queue was created.");
        const auto doc=n::film::checked_json(jobFile,1024*1024,"Invalid completed draft queue receipt");
        jobId=std::wstring(doc.GetNamedString(L"job_id",L""));
        if(doc.GetNamedString(L"schema",L"")!=L"oddtake-create-video-job"||doc.GetNamedNumber(L"version",0)!=1||
           doc.GetNamedString(L"status",L"")!=L"needs_review"||doc.GetNamedBoolean(L"final_published",true)||
           doc.GetNamedBoolean(L"ready_to_assemble",true)||doc.GetNamedString(L"project_id",L"")!=source.project||
           doc.GetNamedString(L"package_id",L"")!=source.package||!exact_id(jobId)||
           source.jobReceipt!=L"production-jobs/"+jobId+L"/job.json"||
           digest_field(doc,L"provenance_sha256")!=source.sceneHash||
           digest_field(doc,L"bindings_sha256")!=source.bindingsHash||
           digest_field(doc,L"settings_sha256")!=source.settingsHash)
            a::fail("Only the original completed draft queue can create this preview.");
        const auto out=doc.GetNamedObject(L"output");
        frames=n::integer(out.GetNamedNumber(L"locked_frames"),1,43200,"Invalid draft frame count");
        width=n::integer(out.GetNamedNumber(L"width"),256,1280,"Invalid draft raster");
        height=n::integer(out.GetNamedNumber(L"height"),256,1280,"Invalid draft raster");
        fps=n::integer(out.GetNamedNumber(L"fps"),24,24,"Invalid draft frame rate");
    }
};
struct Result {
    Source source;
    fs::path media,receipt;
    std::string mediaHash,receiptHash;
    std::wstring notice;
    uint64_t frames=0,fps=0,width=0,height=0;
    bool ready()const{return notice.empty()&&!media.empty()&&!receipt.empty();}
};
inline bridge::Runtime endpoint(){
    auto runtime=bridge::runtime();
    if(runtime.ready()){
        runtime.entry=runtime.root/L"src"/L"draft_preview.py";
        if(!bridge::regular(runtime.entry))runtime.problem=L"The draft preview builder is not installed.";
    }
    return runtime;
}
inline JsonObject run_json(const bridge::Runtime& command,std::wstring args,DWORD& code,
                           DWORD timeout,const char* timeoutMessage){
    if(!command.ready())throw std::runtime_error(winrt::to_string(winrt::hstring(command.problem)));
    const bridge::Scratch scratch;
    const auto reply=scratch.root/L"result.json",log=scratch.root/L"check.stderr";
    {
        a::Handle job(CreateJobObjectW(nullptr,nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lifetime{};
        lifetime.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job||!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&lifetime,sizeof(lifetime)))
            a::fail("Could not create a local local media job.");
        SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
        a::Handle output(CreateFileW(reply.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle errors(CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle consoleIn(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,
                                         FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!output||!errors||!consoleIn)a::fail("Could not capture the local media result.");
        std::array only{consoleIn.get(),output.get(),errors.get()};
        creation::InheritedHandles inheritOnly(only);
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=consoleIn.get();si.StartupInfo.hStdOutput=output.get();si.StartupInfo.hStdError=errors.get();
        si.lpAttributeList=inheritOnly.get();
        PROCESS_INFORMATION proc{};
        if(!CreateProcessW(command.python.c_str(),args.data(),nullptr,nullptr,TRUE,
            CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,nullptr,command.root.c_str(),&si.StartupInfo,&proc))
            a::fail("Could not launch the local local media worker.");
        a::Handle child(proc.hProcess),thread(proc.hThread);
        if(!AssignProcessToJobObject(job.get(),child.get())||ResumeThread(thread.get())==DWORD(-1)){
            TerminateProcess(child.get(),1);a::fail("Could not start the local local media job.");
        }
        if(WaitForSingleObject(child.get(),timeout)!=WAIT_OBJECT_0){
            TerminateJobObject(job.get(),1);WaitForSingleObject(child.get(),3000);
            a::fail(timeoutMessage);
        }
        if(!GetExitCodeProcess(child.get(),&code))a::fail("Could not read the local media worker status.");
    }
    return n::film::checked_json(a::read_file(reply,true),1024*1024,"Invalid local media result");
}
inline JsonObject run(const bridge::Runtime& command,const Source& source,const Pinned& input,DWORD& code){
    auto args=voice::argument(command.python.native())+L" -B -u "+voice::argument(command.entry.native())+
        L" --generate "+voice::argument(input.project.root.native())+L" "+voice::argument(source.package)+
        L" --receipt-sha256 "+voice::argument(creation::wide(source.sceneHash))+
        L" --job "+voice::argument(input.job.native())+L" --job-sha256 "+voice::argument(creation::wide(input.jobHash))+
        L" --bindings "+voice::argument(input.bindingsFile.native())+
        L" --bindings-sha256 "+voice::argument(creation::wide(source.bindingsHash));
    return run_json(command,std::move(args),code,300000,"Draft preview timed out. The original queue was not replaced.");
}
inline Result verify(const Source& source,const Pinned& input,const JsonObject& doc,DWORD code){
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-draft-preview"||doc.GetNamedNumber(L"version",0)!=1||
       !doc.GetNamedBoolean(L"unapproved",false)||doc.GetNamedBoolean(L"lip_sync_reviewed",true)||
       doc.GetNamedBoolean(L"final_published",true)||doc.GetNamedString(L"package_id",L"")!=source.package||
       digest_field(doc,L"provenance_sha256")!=source.sceneHash||digest_field(doc,L"job_sha256")!=input.jobHash||
       digest_field(doc,L"bindings_sha256")!=source.bindingsHash)
        a::fail("Could not verify this job’s unapproved preview receipt.");
    const auto status=doc.GetNamedString(L"status",L"");
    Result result;result.source=source;
    if(code!=0){
        if(!((code==2&&status==L"invalid")||(code==4&&status==L"failed")))
            a::fail("Unexpected local draft preview error.");
        result.notice=creation::field(doc,L"message",600);
        if(result.notice.empty())result.notice=L"The draft preview could not be built.";
        return result;
    }
    const auto id=std::wstring(doc.GetNamedString(L"preview_id",L""));
    const auto relative=L"production-jobs/"+input.jobId+L"/draft-previews/"+id;
    if(status!=L"ready"||doc.GetNamedString(L"project_id",L"")!=source.project||
       doc.GetNamedString(L"job_id",L"")!=input.jobId||digest_field(doc,L"settings_sha256")!=source.settingsHash||!exact_id(id)||
       doc.GetNamedString(L"preview_path",L"")!=relative+L"/Draft preview.mp4"||
       doc.GetNamedString(L"preview_receipt",L"")!=relative+L"/preview.json"||
       n::integer(doc.GetNamedNumber(L"frames"),1,43200,"Invalid preview frame count")!=input.frames||
       n::integer(doc.GetNamedNumber(L"width"),256,1280,"Invalid preview width")!=input.width||
       n::integer(doc.GetNamedNumber(L"height"),256,1280,"Invalid preview height")!=input.height||
       n::integer(doc.GetNamedNumber(L"fps"),24,24,"Invalid preview frame rate")!=input.fps)
        a::fail("The preview does not match the queue’s frame count and project.");
    auto folder=input.project.root/fs::path(relative);folder.make_preferred();
    const auto pinned=a::pin_chain(folder);
    const auto media=folder/L"Draft preview.mp4",receipt=folder/L"preview.json";
    const auto file=a::read_file(media,true),record=a::read_file(receipt,true);
    const auto length=a::length(file);
    const auto expected=digest_field(doc,L"preview_sha256");
    if(!length||length>256*1024*1024||a::digest(file,length)!=expected)
        a::fail("The preview MP4 is missing or does not match its receipt.");
    if(n::film::checked_json(record,1024*1024,"Invalid preview.json").Stringify()!=doc.Stringify())
        a::fail("The saved preview receipt did not match the generated MP4.");
    result.media=media;result.receipt=receipt;result.mediaHash=expected;
    result.receiptHash=a::digest(record,a::length(record));
    result.frames=input.frames;result.fps=input.fps;result.width=input.width;result.height=input.height;
    return result;
}
inline bool default_player(HWND owner,const fs::path& media){
    return reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",media.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
}
using Player=bool(*)(HWND,const fs::path&);
inline bool open(HWND owner,const Result& preview,Player player=default_player){
    if(!preview.ready())return false;
    const a::Project project(preview.source.directory);
    if(project.id!=preview.source.project)a::fail("This preview is not from the selected project.");
    const auto root=project.root/L"production-jobs";
    const auto relative=preview.media.lexically_relative(root);
    if(relative.empty()||relative.is_absolute()||relative.begin()->native()==L".."||
       preview.media.filename()!=L"Draft preview.mp4"||preview.receipt!=preview.media.parent_path()/L"preview.json")
        a::fail("This preview does not point to the selected project’s own MP4.");
    const auto pin=a::pin_chain(preview.media.parent_path());
    const auto media=a::read_file(preview.media,true),receipt=a::read_file(preview.receipt,true);
    if(a::length(media)>256*1024*1024||a::length(receipt)>1024*1024||
       a::digest(media,a::length(media))!=preview.mediaHash||a::digest(receipt,a::length(receipt))!=preview.receiptHash)
        a::fail("This draft MP4 or its receipt changed. Generate a verified copy again.");
    return player(owner,preview.media);
}
class Worker {
    std::future<Result> pending;
public:
    bool running()const{return pending.valid();}
    void start(Source source){
        if(running())a::fail("A preview is already building.");
        pending=std::async(std::launch::async,[source=std::move(source)]{
            Result out;out.source=source;
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                try{
                    const Pinned pins(source);
                    DWORD code=DWORD(-1);
                    const auto doc=run(endpoint(),source,pins,code);
                    return verify(source,pins,doc,code);
                }catch(const winrt::hresult_error& e){out.notice=std::wstring(e.message()).substr(0,320);}
                catch(const std::exception& e){out.notice=scene_ui::problem(e);}
            }catch(...){out.notice=L"Could not verify this draft preview. The original queue was not changed.";}
            return out;
        });
    }
    std::optional<Result> poll(){
        if(!running()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return {};
        return pending.get();
    }
};
}

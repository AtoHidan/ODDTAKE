#pragma once
#include "production_draft_preview.h"

namespace production_desk::timing_preview {
namespace a=oddtake::assets::detail;
namespace f=oddtake::scene_preparation::film;
namespace dp=production_desk::draft_preview;
struct Result {
    fs::path directory,media;
    scene_ui::Report source;
    std::wstring notice;
    std::string hash;
    bool ready()const{return !media.empty()&&!hash.empty();}
};
inline Result build(const fs::path& directory,const scene_ui::Report& source){
    const a::Project project(directory);
    if(project.id!=source.project||!source.ready()||!a::valid_hash(source.receiptHash))
        a::fail("Prepare the selected scene first.");
    const auto command=bridge::runtime();
    if(!command.ready())throw std::runtime_error(winrt::to_string(command.problem));
    const auto entry=command.root/L"src"/L"production_timing_preview.py";
    if(!bridge::regular(entry))a::fail("The timing preview builder is not installed.");
    const bridge::Scratch work;
    const auto reply=work.root/L"result.json";
    const auto log=work.root/L"check.stderr";
    auto args=voice::argument(command.python.native())+L" -B -u "+voice::argument(entry.native())+
        L" --generate "+voice::argument(project.root.native())+L" "+voice::argument(bridge::packageId(source))+
        L" --receipt-sha256 "+voice::argument(creation::wide(source.receiptHash));
    DWORD code=DWORD(-1);
    {
        a::Handle job(CreateJobObjectW(nullptr,nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lifetime{};
        lifetime.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job||!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&lifetime,sizeof(lifetime)))
            a::fail("Could not create a local timing preview job.");
        SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
        a::Handle output(CreateFileW(reply.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle errors(CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!output||!errors||!input)a::fail("Could not capture the timing preview receipt.");
        std::array only{input.get(),output.get(),errors.get()};
        creation::InheritedHandles inheritOnly(only);
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=input.get();si.StartupInfo.hStdOutput=output.get();si.StartupInfo.hStdError=errors.get();
        si.lpAttributeList=inheritOnly.get();
        PROCESS_INFORMATION proc{};
        if(!CreateProcessW(command.python.c_str(),args.data(),nullptr,nullptr,TRUE,
            CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,nullptr,command.root.c_str(),&si.StartupInfo,&proc))
            a::fail("Could not launch the local timing preview builder.");
        a::Handle child(proc.hProcess),thread(proc.hThread);
        if(!AssignProcessToJobObject(job.get(),child.get())||ResumeThread(thread.get())==DWORD(-1)){
            TerminateProcess(child.get(),1);a::fail("Could not start the local timing preview.");
        }
        if(WaitForSingleObject(child.get(),220000)!=WAIT_OBJECT_0){
            TerminateJobObject(job.get(),1);WaitForSingleObject(child.get(),3000);
            a::fail("The timing preview timed out.");
        }
        if(!GetExitCodeProcess(child.get(),&code))a::fail("Could not verify the local timing preview result.");
    }
    const auto doc=f::checked_json(a::read_file(reply,true),1024*1024,"Invalid timing preview response.");
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-timing-preview"||doc.GetNamedNumber(L"version",0)!=1)
        a::fail("Unexpected timing preview response.");
    if(code!=0){
        auto message=creation::field(doc,L"message",400);
        return {directory,{},source,message.empty()?L"Could not build the timing preview.":message,{}};
    }
    const auto id=std::wstring(doc.GetNamedString(L"preview_id",L""));
    const auto relative=L"timing-previews/"+id+L"/Timing preview - no generated picture.mp4";
    if(doc.GetNamedString(L"status",L"")!=L"timing_preview_ready"||!dp::exact_id(id)||
       doc.GetNamedString(L"project_id",L"")!=source.project||
       doc.GetNamedString(L"package_id",L"")!=bridge::packageId(source)||
       dp::digest_field(doc,L"provenance_sha256")!=source.receiptHash||
       !doc.GetNamedBoolean(L"unapproved",false)||doc.GetNamedBoolean(L"final_published",true)||
       doc.GetNamedBoolean(L"visual_media_qualified",true)||doc.GetNamedBoolean(L"ready_to_assemble",true)||
       doc.GetNamedBoolean(L"render_started",true)||doc.GetNamedString(L"preview_path",L"")!=relative||
       doc.GetNamedNumber(L"frames",0)!=double(source.frames)||doc.GetNamedNumber(L"fps",0)!=24)
        a::fail("The result does not match the currently prepared scene.");
    auto media=project.root/fs::path(relative);media.make_preferred();
    const auto pin=a::pin_chain(media.parent_path());
    const auto file=a::read_file(media,true);
    const auto size=a::length(file);
    const auto hash=dp::digest_field(doc,L"preview_sha256");
    if(!size||size>32*1024*1024||a::digest(file,size)!=hash)a::fail("The timing preview MP4 is missing or changed.");
    return {directory,media,source,{},hash};
}
inline bool open(HWND owner,const Result& out){
    if(!out.ready())return false;
    const auto pin=a::pin_chain(out.media.parent_path());
    const auto file=a::read_file(out.media,true);
    if(a::length(file)>32*1024*1024||a::digest(file,a::length(file))!=out.hash)
        a::fail("The timing preview changed. Create a verified copy again.");
    return dp::default_player(owner,out.media);
}
class Worker {
    std::future<Result> pending;
public:
    bool running()const{return pending.valid();}
    void start(fs::path directory,scene_ui::Report source){
        if(running())a::fail("A timing preview is already running.");
        pending=std::async(std::launch::async,[directory=std::move(directory),source=std::move(source)]{
            Result out{directory,{},source,L"Could not build the timing preview.",{}};
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                try{return build(directory,source);}
                catch(const std::exception& e){out.notice=scene_ui::problem(e);}
            }catch(...){}
            return out;
        });
    }
    std::optional<Result> poll(){
        if(!running()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return {};
        return pending.get();
    }
};
}

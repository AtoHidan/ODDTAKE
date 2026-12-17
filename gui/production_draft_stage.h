#pragma once

// A saved text draft is not a render job or a prepared scene. This boundary
// launches only the native stage-draft command after the caller chooses a
// workspace. The exact local source and project remain pinned through staging.
#include "production_create_bridge.h"
#include "dialogue_brief.h"

namespace production_draft_stage {
namespace fs=std::filesystem;
namespace a=oddtake::assets::detail;
namespace n=oddtake::scene_preparation;
using namespace winrt::Windows::Data::Json;
struct Source {fs::path file;std::string hash;};
struct Target {fs::path root;std::wstring id,name;};
struct Result {
    Target target;
    Source source;
    fs::path directory;
    std::wstring issue;
    bool ready()const{return issue.empty()&&!directory.empty();}
};
inline fs::path choose(HWND owner,const fs::path& initial){
    wchar_t result[32768]{};
    OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=owner;
    dialog.lpstrFilter=L"Saved Dialogue draft (*.json)\0*.json\0";
    dialog.lpstrTitle=L"Stage a saved, unapproved Dialogue draft";
    dialog.lpstrInitialDir=initial.c_str();dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path{};
}
inline fs::path worker_path(){
    wchar_t path[32768]{};
    const auto size=GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
    if(!size||size>=std::size(path))a::fail("Cannot locate the native draft staging tool.");
    const auto bin=fs::path(std::wstring_view(path,size)).parent_path(),gui=bin.parent_path();
    if(!a::equal(bin.filename().native(),L"bin")||!a::equal(gui.filename().native(),L"gui"))
        a::fail("Open ODDTAKE from its installed gui/bin folder.");
    return production_scene_worker::from_root(gui.parent_path());
}
class Scratch {
public:
    fs::path root=fs::temp_directory_path()/(L"oddtake-stage-draft-"+a::token());
    Scratch(){if(!fs::create_directory(root))a::fail("Could not stage the local draft request.");}
    ~Scratch(){
        for(auto leaf:{L"result.json",L"error.txt"}) DeleteFileW((root/leaf).c_str());
        RemoveDirectoryW(root.c_str());
    }
};
inline JsonObject run(const fs::path& exe,const fs::path& project,const fs::path& input) {
    const Scratch scratch;
    const auto reply=scratch.root/L"result.json",error=scratch.root/L"error.txt";
    DWORD code=DWORD(-1);
    {
        a::Handle job(CreateJobObjectW(nullptr,nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lifetime{};
        lifetime.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job||!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&lifetime,sizeof(lifetime)))
            a::fail("Could not create the local staging job.");
        SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
        a::Handle output(CreateFileW(reply.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle log(CreateFileW(error.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle stdinNull(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!output||!log||!stdinNull)a::fail("Could not capture the staging result.");
        std::array only{stdinNull.get(),output.get(),log.get()};
        production_desk::creation::InheritedHandles handles(only);
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=stdinNull.get();si.StartupInfo.hStdOutput=output.get();si.StartupInfo.hStdError=log.get();
        si.lpAttributeList=handles.get();
        PROCESS_INFORMATION proc{};
        auto args=voice::argument(exe.native())+L" stage-draft "+voice::argument(project.native())+
                  L" "+voice::argument(input.native());
        if(!CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,TRUE,
                           CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,
                           nullptr,scratch.root.c_str(),&si.StartupInfo,&proc))
            a::fail("Could not launch the native draft staging tool.");
        a::Handle child(proc.hProcess),thread(proc.hThread);
        if(!AssignProcessToJobObject(job.get(),child.get())||ResumeThread(thread.get())==DWORD(-1)){
            TerminateProcess(child.get(),1);a::fail("Could not start the native draft staging tool.");
        }
        if(WaitForSingleObject(child.get(),15000)!=WAIT_OBJECT_0){
            TerminateJobObject(job.get(),1);WaitForSingleObject(child.get(),2000);
            a::fail("Staging timed out. Check the project's draft folder before retrying.");
        }
        if(!GetExitCodeProcess(child.get(),&code))a::fail("Could not verify the native draft staging result.");
    }
    if(code!=0){
        std::wstring reason;
        try{
            const auto response=a::read_file(error,true);
            reason=dialogue_brief::normalize(a::text(response,8192)).substr(0,240);
        }catch(...){}
        if(reason.empty())a::fail("The native tool did not stage this draft. Check that the selected file is a saved Dialogue draft.");
        throw std::runtime_error(winrt::to_string(winrt::hstring(reason)));
    }
    return n::film::checked_json(a::read_file(reply,true),1024*1024,"Invalid draft staging result");
}
inline Result stage(const Target& target,const Source& source){
    const a::Project project(target.root);
    if(project.id!=target.id)a::fail("The selected project's identity changed. Choose it again.");
    const auto saved=a::local_path(source.file,false);
    if(!a::equal(saved.extension().native(),L".json"))a::fail("Choose a saved Dialogue draft JSON.");
    const auto sourceParents=a::pin_chain(saved.parent_path());
    const auto pinned=a::read_file(saved,true);
    const auto size=a::length(pinned);
    if(!size||size>1024*1024)a::fail("The saved Dialogue draft is empty or too large.");
    const auto hash=a::digest(pinned,size);
    if(!source.hash.empty()&&hash!=source.hash)a::fail("The saved draft changed. Save a new copy or select the revised file explicitly.");
    const auto exe=worker_path();
    if(!production_desk::bridge::regular(exe))a::fail("The native draft staging tool is not installed.");
    const auto toolParents=a::pin_chain(exe.parent_path());
    const auto tool=a::read_file(exe);
    const auto doc=run(exe,project.root,saved);
    const auto id=std::wstring(doc.GetNamedString(L"draft_id",L""));
    const auto relative=L"production-drafts/"+id;
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-draft"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedString(L"status",L"")!=L"draft-staged"||doc.GetNamedBoolean(L"approved",true)||
       doc.GetNamedBoolean(L"ready",true)||doc.GetNamedString(L"project_id",L"")!=target.id||
       !voice::validId(id)||doc.GetNamedString(L"draft_path",L"")!=relative||
       doc.GetNamedString(L"script_path",L"")!=relative+L"/dialogue.txt"||
       doc.GetNamedString(L"visual_notes_path",L"")!=relative+L"/visual-notes.json"||
       doc.GetNamedString(L"metadata_path",L"")!=relative+L"/draft.json"||
       winrt::to_string(doc.GetNamedString(L"source_sha256",L""))!=hash)
        a::fail("Could not verify the new draft's receipt. Check the selected project before retrying.");
    const auto directory=project.root/L"production-drafts"/id;
    const auto files=a::pin_chain(directory);
    for(const auto& [name,key]:{std::pair{L"dialogue.txt",L"initial_script_sha256"},
                                std::pair{L"visual-notes.json",L"initial_visual_notes_sha256"}}){
        const auto output=a::read_file(directory/name,true);
        const auto bytes=a::length(output);
        if(!bytes||bytes>1024*1024||a::digest(output,bytes)!=winrt::to_string(doc.GetNamedString(key,L"")))
            a::fail("Could not verify the new draft files. Check the selected project before retrying.");
    }
    const auto metadata=a::read_file(directory/L"draft.json",true);
    const auto receipt=n::film::checked_json(metadata,1024*1024,"Invalid Production draft record");
    if(receipt.Stringify()!=doc.Stringify())a::fail("The recorded draft does not match the staging receipt.");
    return {target,{saved,hash},directory,{}};
}
class Worker {
    std::future<Result> pending;
public:
    bool running()const{return pending.valid();}
    void start(Target target,Source source){
        if(running())a::fail("A saved draft is already being staged.");
        pending=std::async(std::launch::async,[target=std::move(target),source=std::move(source)]{
            Result out{target,source,{},{}};
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                try{return stage(target,source);}
                catch(const std::exception& e){out.issue=scene_ui::problem(e);}
                catch(const winrt::hresult_error& e){out.issue=std::wstring(e.message()).substr(0,280);}
            }catch(...){out.issue=L"Could not verify draft staging. Your saved source was not changed.";}
            return out;
        });
    }
    std::optional<Result> poll(){
        if(!running()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return {};
        return pending.get();
    }
};
}
